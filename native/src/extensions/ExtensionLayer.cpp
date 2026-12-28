#include "extensions/ExtensionLayer.h"

#include <algorithm>
#include <cmath>
#include <type_traits>

namespace {

constexpr float kFadeInSeconds = 0.10f;
constexpr float kFadeOutSeconds = 0.25f;
constexpr float kFollow = 45.0f; // 1/s, per stage: that of AvatarSolver at the default smoothing
constexpr float kMaxStep = 0.25f; // seconds, as in AvatarSolver::tick()

float mix(float from, float to, float amount) { return from + (to - from) * amount; }
QVector3D mix(const QVector3D &from, const QVector3D &to, float amount) { return from + (to - from) * amount; }
QQuaternion mix(const QQuaternion &from, const QQuaternion &to, float amount) { return QQuaternion::slerp(from, to, amount); }

// Starts and ends without a jerk.
float smooth(float t) { return t * t * (3.0f - 2.0f * t); }

} // namespace

template <typename Value>
void ExtensionLayer::Eased<Value>::follow(float amount)
{
    stage = mix(stage, target, amount);
    current = mix(current, stage, amount);
}

template <typename Value, size_t Count>
void ExtensionLayer::Channel<Value, Count>::change(const ExtensionOverride<Value> &change)
{
    for (auto &mode : tracks) {
        for (Track<Value> &track : mode)
            track.held = false;
    }
    holdSeconds = change.holdSeconds;
    for (const auto &[index, value] : change.values) {
        Track<Value> &track = tracks[static_cast<size_t>(change.mode)][static_cast<size_t>(index)];
        track.held = true;
        if (track.presence > 0.0f) {
            track.value.target = value;
            track.weight.target = change.weight;
        } else { // fading in is all the easing it needs
            track.value.jumpTo(value);
            track.weight.jumpTo(change.weight);
        }
    }
}

template <typename Value, size_t Count>
bool ExtensionLayer::Channel<Value, Count>::advance(float dt)
{
    holdSeconds -= dt;
    const float amount = 1.0f - std::exp(-dt * kFollow);
    bool present = false;
    for (auto &mode : tracks) {
        for (Track<Value> &track : mode) {
            if (holdSeconds <= 0.0f)
                track.held = false;
            if (!track.held && track.presence <= 0.0f)
                continue;
            track.presence = std::clamp(track.presence + (track.held ? dt / kFadeInSeconds : -dt / kFadeOutSeconds), 0.0f, 1.0f);
            track.value.follow(amount);
            track.weight.follow(amount);
            present = present || track.held || track.presence > 0.0f;
        }
    }
    return present;
}

template <typename Value, size_t Count>
template <typename Blend>
void ExtensionLayer::Channel<Value, Count>::blend(Blend blend) const
{
    for (BlendMode mode : {BlendMode::Replace, BlendMode::Add}) {
        const auto &list = tracks[static_cast<size_t>(mode)];
        for (size_t i = 0; i < Count; ++i) {
            if (list[i].presence > 0.0f)
                blend(i, mode, list[i].value.current, list[i].weight.current * smooth(list[i].presence));
        }
    }
}

void ExtensionLayer::setOrder(const QStringList &ids)
{
    m_order = ids;
    sort();
}

void ExtensionLayer::sort()
{
    // Not listed: one that was just removed, and fades out.
    const auto place = [this](const Source &source) {
        const qsizetype index = m_order.indexOf(source.id);
        return index < 0 ? m_order.size() : index;
    };
    std::stable_sort(m_sources.begin(), m_sources.end(), [&](const Source &a, const Source &b) { return place(a) > place(b); });
}

void ExtensionLayer::change(const QString &id, const ExtensionChange &change)
{
    auto source = std::find_if(m_sources.begin(), m_sources.end(), [&](const Source &s) { return s.id == id; });
    if (source == m_sources.end()) {
        const bool sets = (change.pose && !change.pose->values.empty()) || (change.expressions && !change.expressions->values.empty())
                          || (change.body && !change.body->values.empty());
        if (!sets)
            return;
        m_sources.emplace_back().id = id;
        sort();
        source = std::find_if(m_sources.begin(), m_sources.end(), [&](const Source &s) { return s.id == id; });
    }
    if (change.pose)
        source->pose.change(*change.pose);
    if (change.expressions)
        source->expressions.change(*change.expressions);
    if (change.body)
        source->body.change(*change.body);
}

void ExtensionLayer::apply(HumanoidRig &rig, Expressions &expressions, float dt, float seated)
{
    if (m_sources.empty())
        return;
    dt = std::clamp(dt, 0.0f, kMaxStep);
    std::erase_if(m_sources, [dt](Source &source) {
        const bool pose = source.pose.advance(dt);
        const bool face = source.expressions.advance(dt);
        const bool body = source.body.advance(dt);
        return !pose && !face && !body;
    });
    for (const Source &source : m_sources) {
        source.body.blend([&rig, seated](size_t, BlendMode, const QVector3D &value, float weight) { rig.shiftHips(value * weight * seated); });
        source.pose.blend([&rig](size_t index, BlendMode mode, const QQuaternion &value, float weight) {
            const Bone bone = static_cast<Bone>(index);
            const QQuaternion tracked = rig.localRotation(bone);
            const QQuaternion result = mode == BlendMode::Add ? tracked * QQuaternion::slerp(QQuaternion(), value, weight)
                                                              : QQuaternion::slerp(tracked, value, weight);
            rig.setLocalRotation(bone, result.normalized());
        });
        source.expressions.blend([&expressions](size_t index, BlendMode mode, float value, float weight) {
            const ExpressionField &field = kExpressionFields[index];
            float &shown = expressions.*field.member;
            shown = mode == BlendMode::Add ? shown + value * weight : mix(shown, value, weight);
            shown = std::clamp(shown, field.angle ? -field.limit : 0.0f, field.limit);
        });
    }
}
