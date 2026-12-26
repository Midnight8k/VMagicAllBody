#include "solver/EyeTracker.h"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace {

// Face mesh points: subject's right eye, left eye.
constexpr std::array<int, 2> kOuterCorner = {33, 263};
constexpr std::array<int, 2> kInnerCorner = {133, 362};
// Facing points of the upper and lower lid, at three places across each eye: one point caught on a glasses
// frame or an eyelash then counts for a third.
struct LidPair { int upper, lower; };
constexpr std::array<std::array<LidPair, 3>, 2> kLids = {{{{{160, 144}, {159, 145}, {158, 153}}},
                                                          {{{387, 373}, {386, 374}, {385, 380}}}}};
constexpr std::array<int, 2> kIrisCentre = {468, 473}; // followed by its four edge points
constexpr int kForehead = 10;
constexpr int kChin = 152;
constexpr float kMinDenominator = 1.0e-3f;
constexpr float kRadToDeg = 180.0f / std::numbers::pi_v<float>;

// --- Eyelids. Opening ratio = lid distance / eye width: about 0.22-0.32 for most open eyes, down to about
// 0.12 for small ones. It is divided by the user's own open-eye ratio.
constexpr float kMinOpenRatio = 0.10f;  // below this an eye is not open, however small it is
constexpr size_t kFirstOpenFrames = 5;  // frames before the first estimate of the open eye
constexpr float kOpenPercentile = 0.7f; // of the first second: ignores a blink in it
// Following the open eye afterwards. Slow, so that a squint or raised brows do not become the new normal.
constexpr float kOpenSettledBand = 0.2f;
constexpr float kOpenFollowSeconds = 15.0f;
constexpr float kOpenFollowWideSeconds = 5.0f;
constexpr float kOpenFollowNarrowSeconds = 60.0f;
constexpr float kOpenWrong = 1.5f; // opens this much further: the estimate was wrong (e.g. eyes shut at the start)
constexpr float kOpenCorrectSeconds = 0.3f;
constexpr float kOpenLearnMin = 0.6f; // narrower than this is closing, not an open eye
// Fractions of the open eye: fully open from here up, fully closed from the closed fraction down.
// In between, the closure eases in and out (smoothstep), so a slightly narrowed eye still looks open.
constexpr float kOpenFraction = 0.78f;
constexpr float kOpenFractionGlasses = 0.85f;
constexpr float kClosedFraction = 0.45f;
constexpr float kClosedFractionGlasses = 0.60f;
constexpr float kClosedFractionMin = 0.35f;
constexpr float kClosedFractionMax = 0.55f;
constexpr float kClosedFractionMaxGlasses = 0.72f;
constexpr float kOpenClosedGap = 0.15f;
// A blink: both eyes dip below the start and are back above the end within this time. Its deepest point,
// plus a margin, is what "closed" looks like for this user and camera.
constexpr float kDipStart = 0.75f;
constexpr float kDipEnd = 0.85f;
constexpr float kDipMaxSeconds = 0.5f;
constexpr float kDipMargin = 0.15f;
// A deep blink is certain evidence; a shallow dip may be a squint, so it moves the estimate much less.
constexpr float kDipLearnDeeper = 0.35f;
constexpr float kDipLearnShallower = 0.1f;
constexpr float kDipDeepEnough = 0.60f; // shallower than this is not a blink
constexpr float kDipDeepEnoughGlasses = 0.72f;
// The resting lid heights follow the eyes slowly while the lower lid is near its rest, very slowly otherwise.
constexpr float kLidSettledBand = 0.15f; // of the open eye
constexpr float kLidFollowSeconds = 15.0f;
constexpr float kLidFollowRaisedSeconds = 120.0f;
// The upper lid follows the eye down: allowed for, so that looking down does not read as closing.
constexpr float kLidDropPerDegree = 0.012f;
constexpr float kMaxLidDrop = 0.3f;

// --- Gaze. Turning an eye by an angle moves the iris by eyeball radius * sin(angle). Irises are 11.7 mm
// wide in nearly everyone, so the iris itself is the ruler: eye widths differ too much between people.
constexpr float kIrisOverEyeballRadius = 11.7f / 12.0f;
constexpr float kMinIrisSize = 0.33f; // iris / eye width, plausible range
constexpr float kMaxIrisSize = 0.55f;
constexpr float kMaxYawDegrees = 30.0f;
constexpr float kMaxPitchDegrees = 20.0f;
// An eye closed further than this counts less, down to not at all: the lid covers the iris.
constexpr float kHiddenStart = 0.3f;
constexpr float kHiddenFull = 0.7f;
constexpr float kMinVisible = 0.25f;
// Both eyes turn together. When they disagree by more than this, one is misread (often a reflection on a
// lens), and the one closer to the last gaze is trusted.
constexpr float kDisagreeDegrees = 8.0f;
constexpr float kDisagreeDegreesGlasses = 5.0f;
constexpr float kDisagreeScale = 3.0f;
constexpr float kCutoffScale = 0.5f; // filtered harder than the head: iris points are small
constexpr float kCutoffScaleGlasses = 0.35f;
// Eye movements: a change beyond the noise, confirmed by the next frame, is followed at once.
constexpr float kMoveDegrees = 4.0f;
constexpr float kMoveDegreesGlasses = 5.0f;
constexpr float kMoveNoise = 3.5f;
constexpr float kConfirmDegrees = 3.0f;
constexpr float kConfirmNoise = 2.5f;
constexpr int kMaxPendingFrames = 4;
constexpr float kMinNoiseDegrees = 0.5f;
constexpr float kMaxNoiseDegrees = 8.0f;
constexpr float kNoiseFollow = 0.05f;
constexpr float kMeanStepPerNoise = 1.77f; // mean 2D distance between two samples with unit noise
// Fixations: the shown gaze stays put while the filtered gaze is within this of it, settling slowly.
constexpr float kFixationDegrees = 3.0f;
constexpr float kSettlePerSecond = 2.0f;
constexpr float kMoveSeconds = 0.4f;
// The resting gaze follows slowly while the eyes are near it: posture and glasses slip over a session.
constexpr float kRestBandDegrees = 5.0f;
constexpr float kRestFollowSeconds = 45.0f;

float remap(float v, float a, float b) { return std::clamp((v - a) / (b - a), 0.0f, 1.0f); }

float percentile(std::vector<float> v, float p)
{
    const auto k = static_cast<std::ptrdiff_t>(p * static_cast<float>(v.size() - 1));
    std::nth_element(v.begin(), v.begin() + k, v.end());
    return v[static_cast<size_t>(k)];
}

const QVector3D &at(const EyeTracker::FacePoints &pts, int i) { return pts[static_cast<size_t>(i)]; }

float eyeWidth(const EyeTracker::FacePoints &pts, size_t s)
{
    return std::max(at(pts, kOuterCorner[s]).distanceToPoint(at(pts, kInnerCorner[s])), kMinDenominator);
}

// Face axes in the image: toward the subject's left, and up (chin to forehead) made square to it.
struct FaceAxes { QVector3D left, up; };
FaceAxes faceAxes(const EyeTracker::FacePoints &pts)
{
    const QVector3D left = (at(pts, kOuterCorner[1]) - at(pts, kOuterCorner[0])).normalized();
    const QVector3D up = at(pts, kForehead) - at(pts, kChin);
    return {left, (up - left * QVector3D::dotProduct(up, left)).normalized()};
}

} // namespace

float EyeTracker::Median3::filter(float x)
{
    if (m_count == 0)
        m_last.fill(x);
    m_last = {m_last[1], m_last[2], x};
    m_count = 1;
    return std::max(std::min(m_last[0], m_last[1]), std::min(std::max(m_last[0], m_last[1]), m_last[2]));
}

void EyeTracker::setSmoothing(float minCutoff)
{
    m_minCutoff = minCutoff;
    for (auto &f : m_filter) // no speed term: landmark noise would open the filter up
        f.setParams(minCutoff * (m_glasses ? kCutoffScaleGlasses : kCutoffScale), 0.0f);
}

void EyeTracker::setGlasses(bool on)
{
    if (on == m_glasses)
        return;
    m_glasses = on;
    setSmoothing(m_minCutoff);
    recalibrate();
}

void EyeTracker::recalibrate()
{
    for (auto &samples : m_openSamples)
        samples.clear();
    for (auto &samples : m_lidSamples)
        samples.clear();
    m_lidRest = {std::nullopt, std::nullopt};
    m_open = {0.0f, 0.0f};
    m_closedFraction = 0.0f;
    for (auto &samples : m_restSamples)
        samples.clear();
    m_irisSizeSamples.clear();
    m_rest.reset();
    faceLost();
}

void EyeTracker::faceLost()
{
    m_dipping = false;
    m_closure = {0.0f, 0.0f};
    for (auto &m : m_ratioMedian)
        m.reset();
    resetGaze();
}

void EyeTracker::resetGaze()
{
    m_previous.reset();
    m_filtered.reset();
    m_pending.reset();
    m_pendingFrames = 0;
    m_shown.reset();
    m_moveTime = 0.0f;
    for (auto &f : m_filter)
        f.reset();
    for (auto &m : m_gazeMedian)
        m.reset();
}

std::array<float, 2> EyeTracker::closure(const FacePoints &pts, float dt)
{
    std::array<float, 2> ratio = measureOpening(pts, dt);
    if (m_glasses) {
        for (size_t s = 0; s < 2; ++s)
            ratio[s] = m_ratioMedian[s].filter(ratio[s]);
    }
    learnOpening(ratio, dt);
    if (m_open[0] <= 0.0f) // the first few frames ever: nothing to compare with yet
        return m_closure;

    const float down = m_shown ? std::max(0.0f, -m_shown->y()) : 0.0f;
    const float lid = 1.0f - std::min(kMaxLidDrop, down * kLidDropPerDegree);
    const std::array<float, 2> openness = {ratio[0] / m_open[0], ratio[1] / m_open[1]};
    learnBlinkDepth(0.5f * (openness[0] + openness[1]), dt);
    const float closed = m_closedFraction > 0.0f ? m_closedFraction : (m_glasses ? kClosedFractionGlasses : kClosedFraction);
    // Only the open end moves with the gaze: shut is shut wherever the eyes look.
    const float open = std::max((m_glasses ? kOpenFractionGlasses : kOpenFraction) * lid, closed + kOpenClosedGap);
    for (size_t s = 0; s < 2; ++s) {
        const float shut = 1.0f - remap(openness[s], closed, open);
        m_closure[s] = shut * shut * (3.0f - 2.0f * shut);
    }
    return m_closure;
}

std::array<float, 2> EyeTracker::measureOpening(const FacePoints &pts, float dt)
{
    const QVector3D up = faceAxes(pts).up;
    std::array<float, 2> opening{};
    for (size_t s = 0; s < 2; ++s) {
        const QVector3D corners = (at(pts, kOuterCorner[s]) + at(pts, kInnerCorner[s])) * 0.5f;
        LidHeights now;
        for (const LidPair &lid : kLids[s]) {
            opening[s] += at(pts, lid.upper).distanceToPoint(at(pts, lid.lower));
            now.upper += QVector3D::dotProduct(at(pts, lid.upper) - corners, up);
            now.lower += QVector3D::dotProduct(at(pts, lid.lower) - corners, up);
        }
        const float scale = 1.0f / (static_cast<float>(kLids[s].size()) * eyeWidth(pts, s));
        opening[s] *= scale;
        now.upper *= scale;
        now.lower *= scale;

        if (!m_lidRest[s]) {
            auto &samples = m_lidSamples[s];
            samples.push_back(now);
            if (samples.size() >= kRefFrames) { // medians: a blink in this second does not shift them
                std::vector<float> upper, lower;
                for (const LidHeights &h : samples) {
                    upper.push_back(h.upper);
                    lower.push_back(h.lower);
                }
                m_lidRest[s] = LidHeights{percentile(upper, 0.5f), percentile(lower, 0.5f)};
                samples.clear();
            }
            continue;
        }
        LidHeights &rest = *m_lidRest[s];
        const float raised = now.lower - rest.lower;
        const float dropped = std::max(0.0f, rest.upper - now.upper);
        // Give back the lower lid's share only as far as it exceeds the upper lid's, and never more than the
        // eye really narrowed: shut is shut, and both lids shifting together (a nod) is no squint.
        const float narrowed = std::max(0.0f, raised + rest.upper - now.upper);
        if (dropped < kLidSettledBand * m_open[s]) { // not while blinking or looking down
            const float seconds = std::abs(raised) < kLidSettledBand * m_open[s] ? kLidFollowSeconds : kLidFollowRaisedSeconds;
            const float a = std::min(1.0f, dt / seconds);
            rest.upper += (now.upper - rest.upper) * a;
            rest.lower += (now.lower - rest.lower) * a;
        }
        opening[s] += std::clamp(raised - dropped, 0.0f, narrowed);
    }
    return opening;
}

void EyeTracker::learnOpening(const std::array<float, 2> &ratio, float dt)
{
    for (size_t s = 0; s < 2; ++s) {
        auto &samples = m_openSamples[s];
        if (samples.size() < kRefFrames) {
            samples.push_back(ratio[s]);
            if (samples.size() >= kFirstOpenFrames)
                m_open[s] = std::max(kMinOpenRatio, percentile(samples, kOpenPercentile));
            continue;
        }
        const float relative = ratio[s] / m_open[s];
        float seconds = 0.0f;
        if (relative > kOpenWrong)
            seconds = kOpenCorrectSeconds;
        else if (relative > 1.0f + kOpenSettledBand)
            seconds = kOpenFollowWideSeconds;
        else if (relative > 1.0f - kOpenSettledBand)
            seconds = kOpenFollowSeconds;
        else if (relative > kOpenLearnMin)
            seconds = kOpenFollowNarrowSeconds;
        else
            continue;
        m_open[s] = std::max(kMinOpenRatio, m_open[s] + (ratio[s] - m_open[s]) * std::min(1.0f, dt / seconds));
    }
}

void EyeTracker::learnBlinkDepth(float openness, float dt)
{
    if (!m_dipping) {
        if (openness < kDipStart && m_openSamples[0].size() >= kRefFrames) {
            m_dipping = true;
            m_dipMin = openness;
            m_dipSeconds = 0.0f;
        }
        return;
    }
    m_dipMin = std::min(m_dipMin, openness);
    m_dipSeconds += dt;
    if (openness < kDipEnd)
        return;
    m_dipping = false;
    if (m_dipSeconds > kDipMaxSeconds || m_dipMin > (m_glasses ? kDipDeepEnoughGlasses : kDipDeepEnough))
        return; // a squint or a look down, not a blink
    const float start = m_glasses ? kClosedFractionGlasses : kClosedFraction;
    const float seen = std::clamp(m_dipMin + kDipMargin * (1.0f - m_dipMin), kClosedFractionMin,
                                  m_glasses ? kClosedFractionMaxGlasses : kClosedFractionMax);
    const float current = m_closedFraction > 0.0f ? m_closedFraction : start;
    m_closedFraction = current + (seen - current) * (seen < current ? kDipLearnDeeper : kDipLearnShallower);
}

bool EyeTracker::learnRestingGaze(const std::array<QVector2D, 2> &iris, float irisSize)
{
    // Only with both eyes well open: the lids hide or push the irises otherwise.
    if (std::max(m_closure[0], m_closure[1]) > kHiddenStart)
        return false;
    for (size_t s = 0; s < 2; ++s)
        m_restSamples[s].push_back(iris[s]);
    m_irisSizeSamples.push_back(irisSize);
    if (m_irisSizeSamples.size() < kRefFrames)
        return false;

    // Medians: a glance away or a reflection during this second does not shift them.
    m_offsetToSine = kIrisOverEyeballRadius / std::clamp(percentile(m_irisSizeSamples, 0.5f), kMinIrisSize, kMaxIrisSize);
    std::array<QVector2D, 2> rest;
    for (size_t s = 0; s < 2; ++s) {
        std::vector<float> x, y;
        for (const QVector2D &v : m_restSamples[s]) {
            x.push_back(v.x());
            y.push_back(v.y());
        }
        rest[s] = QVector2D(percentile(x, 0.5f), percentile(y, 0.5f));
    }
    m_rest = rest;
    std::vector<float> steps;
    for (size_t i = 1; i < kRefFrames; ++i) {
        const QVector2D step = (m_restSamples[0][i] + m_restSamples[1][i] - m_restSamples[0][i - 1] - m_restSamples[1][i - 1]) * 0.5f;
        steps.push_back(step.length() * m_offsetToSine * kRadToDeg);
    }
    m_noise = std::clamp(percentile(steps, 0.5f) / kMeanStepPerNoise, kMinNoiseDegrees, kMaxNoiseDegrees);
    return true;
}

std::optional<QVector2D> EyeTracker::fuseEyes(const std::array<QVector2D, 2> &degrees) const
{
    std::array<float, 2> weight = {1.0f - remap(m_closure[0], kHiddenStart, kHiddenFull),
                                   1.0f - remap(m_closure[1], kHiddenStart, kHiddenFull)};
    if (std::max(weight[0], weight[1]) < kMinVisible)
        return std::nullopt;
    const float disagree = m_glasses ? kDisagreeDegreesGlasses : kDisagreeDegrees;
    if (m_filtered && (degrees[0] - degrees[1]).length() > std::max(disagree, kMoveNoise * m_noise)) {
        for (size_t s = 0; s < 2; ++s) {
            const float d = (degrees[s] - *m_filtered).length() / kDisagreeScale;
            weight[s] /= 1.0f + d * d;
        }
    }
    return (degrees[0] * weight[0] + degrees[1] * weight[1]) / (weight[0] + weight[1]);
}

std::optional<QVector2D> EyeTracker::filterGaze(const QVector2D &measured, double time)
{
    if (m_previous) {
        const float step = std::min((measured - *m_previous).length() / kMeanStepPerNoise, 3.0f * m_noise);
        m_noise = std::clamp(m_noise + (step - m_noise) * kNoiseFollow, kMinNoiseDegrees, kMaxNoiseDegrees);
    }
    m_previous = measured;

    QVector2D next = measured;
    const float move = std::max(m_glasses ? kMoveDegreesGlasses : kMoveDegrees, kMoveNoise * m_noise);
    if (m_filtered && (measured - *m_filtered).length() > move) {
        const float confirm = std::max(kConfirmDegrees, kConfirmNoise * m_noise);
        const bool confirmed = m_pending && (measured - *m_pending).length() < confirm;
        if (!confirmed && ++m_pendingFrames < kMaxPendingFrames) {
            m_pending = measured;
            return std::nullopt;
        }
        if (confirmed)
            next = (measured + *m_pending) * 0.5f;
        for (auto &f : m_filter)
            f.reset();
        m_moveTime = kMoveSeconds;
    }
    m_pending.reset();
    m_pendingFrames = 0;
    m_filtered = QVector2D(m_filter[0].filter(next.x(), time), m_filter[1].filter(next.y(), time));
    return m_filtered;
}

std::optional<QVector2D> EyeTracker::gaze(const FacePoints &pts, float dt, double time)
{
    const auto [axis, up] = faceAxes(pts);
    std::array<QVector2D, 2> iris;
    float irisSize = 0.0f;
    for (size_t s = 0; s < 2; ++s) {
        const float width = eyeWidth(pts, s);
        const int centre = kIrisCentre[s];
        const QVector3D d = at(pts, centre) - (at(pts, kOuterCorner[s]) + at(pts, kInnerCorner[s])) * 0.5f;
        iris[s] = QVector2D(QVector3D::dotProduct(d, axis), QVector3D::dotProduct(d, up)) / width;
        // Edge points 1 and 3 are the iris's two sides (2 and 4 its top and bottom, often under the lids).
        irisSize += 0.5f * at(pts, centre + 1).distanceToPoint(at(pts, centre + 3)) / width;
    }
    if (!m_rest && !learnRestingGaze(iris, irisSize))
        return std::nullopt;

    std::array<QVector2D, 2> degrees;
    for (size_t s = 0; s < 2; ++s) {
        const QVector2D sine = (iris[s] - (*m_rest)[s]) * m_offsetToSine;
        degrees[s] = QVector2D(std::asin(std::clamp(sine.x(), -1.0f, 1.0f)), std::asin(std::clamp(sine.y(), -1.0f, 1.0f))) * kRadToDeg;
    }
    auto measured = fuseEyes(degrees);
    if (!measured) { // both irises hidden: hold, and start afresh when the eyes open
        m_pending.reset();
        m_pendingFrames = 0;
        m_previous.reset();
        for (auto &m : m_gazeMedian)
            m.reset();
        return m_shown;
    }
    if (m_glasses)
        measured = QVector2D(m_gazeMedian[0].filter(measured->x()), m_gazeMedian[1].filter(measured->y()));

    if (const auto filtered = filterGaze(*measured, time)) {
        const QVector2D target(std::clamp(filtered->x(), -kMaxYawDegrees, kMaxYawDegrees),
                               std::clamp(filtered->y(), -kMaxPitchDegrees, kMaxPitchDegrees));
        if (m_shown && (target - *m_shown).length() > kFixationDegrees)
            m_moveTime = kMoveSeconds;
        if (!m_shown || m_moveTime > 0.0f)
            m_shown = target;
        else
            *m_shown += (target - *m_shown) * std::min(1.0f, dt * kSettlePerSecond);
        m_moveTime -= dt;
        if (target.length() < kRestBandDegrees && std::max(m_closure[0], m_closure[1]) < kHiddenStart) {
            for (size_t s = 0; s < 2; ++s)
                (*m_rest)[s] += (iris[s] - (*m_rest)[s]) * std::min(1.0f, dt / kRestFollowSeconds);
        }
    }
    return m_shown;
}
