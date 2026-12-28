#pragma once

#include "solver/AvatarSolver.h"
#include "solver/HumanoidRig.h"

#include <QQuaternion>
#include <QString>
#include <QStringList>
#include <QVector3D>

#include <array>
#include <optional>
#include <utility>
#include <vector>

// A field of Expressions by the name it has in the extension protocol.
struct ExpressionField
{
    const char *name;
    float Expressions::*member;
    float limit = 1.0f;  // the largest value
    bool angle = false;  // degrees in both directions, not 0 to `limit`
};
constexpr float kMaxGazeDegrees = 45.0f;
constexpr ExpressionField kExpressionFields[] = {
    {"blinkLeft", &Expressions::blinkLeft},
    {"blinkRight", &Expressions::blinkRight},
    {"aa", &Expressions::aa},
    {"ih", &Expressions::ih},
    {"ou", &Expressions::ou},
    {"ee", &Expressions::ee},
    {"oh", &Expressions::oh},
    {"happy", &Expressions::happy},
    {"sad", &Expressions::sad},
    {"browUpLeft", &Expressions::browUpLeft},
    {"browUpRight", &Expressions::browUpRight},
    {"browDownLeft", &Expressions::browDownLeft},
    {"browDownRight", &Expressions::browDownRight},
    {"lookYaw", &Expressions::lookYaw, kMaxGazeDegrees, true},
    {"lookPitch", &Expressions::lookPitch, kMaxGazeDegrees, true},
};
constexpr int kExpressionCount = static_cast<int>(std::size(kExpressionFields));

enum class BlendMode {
    Replace, // moves from the tracked value to the given one
    Add,     // puts the given one on top of the tracked value
};

// What an extension asks for with one message. An empty one lets go.
template <typename Value>
struct ExtensionOverride
{
    BlendMode mode = BlendMode::Replace;
    float weight = 1.0f;      // 0 to 1
    float holdSeconds = 0.5f; // how long it lasts without a new message
    std::vector<std::pair<int, Value>> values;
};
using PoseOverride = ExtensionOverride<QQuaternion>; // by bone; unit quaternions
using ExpressionOverride = ExtensionOverride<float>; // by index in kExpressionFields
using BodyOverride = ExtensionOverride<QVector3D>;   // index 0: how far the whole body moves, in metres
constexpr float kMaxBodyOffset = 0.2f;               // metres along each axis

struct ExtensionChange
{
    std::optional<PoseOverride> pose;
    std::optional<ExpressionOverride> expressions = std::nullopt;
    std::optional<BodyOverride> body = std::nullopt;

    static ExtensionChange release() { return {PoseOverride{}, ExpressionOverride{}, BodyOverride{}}; }
};

// Blends what extensions ask for into the tracked pose (docs/extensions-design.md, section 6). What they
// set eases in, follows the newest message smoothly, and fades out by itself once they stop sending.
class ExtensionLayer
{
public:
    // Extensions apply from the last to the first, so the first one wins. Those not listed come before all.
    void setOrder(const QStringList &ids);
    // Replaces what this extension asked for before.
    void change(const QString &id, const ExtensionChange &change);
    // Once per tick, after AvatarSolver::tick(), which writes every bone anew.
    // `seated` (AvatarSolver::seatedAmount()): only a seated body moves as a whole, as standing feet would slide.
    void apply(HumanoidRig &rig, Expressions &expressions, float dt, float seated = 0.0f);
    bool isIdle() const { return m_sources.empty(); } // nothing is changed at the moment

private:
    // Follows a target in two easing stages, like the bones in AvatarSolver::tick().
    template <typename Value>
    struct Eased
    {
        Value target{};
        Value stage{};
        Value current{};
        void jumpTo(const Value &value) { target = stage = current = value; }
        void follow(float amount);
    };
    template <typename Value>
    struct Track
    {
        Eased<Value> value;
        Eased<float> weight;
        float presence = 0.0f; // 0 to 1: how far it has faded in
        bool held = false;
    };
    // The bones, or the expressions, of one extension. Each blend mode has tracks of its own, so changing
    // the mode fades from one to the other.
    template <typename Value, size_t Count>
    struct Channel
    {
        std::array<std::array<Track<Value>, Count>, 2> tracks;
        float holdSeconds = 0.0f;

        void change(const ExtensionOverride<Value> &change);
        bool advance(float dt); // false once nothing is left of it
        template <typename Blend>
        void blend(Blend blend) const; // (index, mode, value, weight) for each track with an effect
    };
    struct Source
    {
        QString id;
        Channel<QQuaternion, kBoneCount> pose;
        Channel<float, kExpressionCount> expressions;
        Channel<QVector3D, 1> body;
    };

    void sort();

    QStringList m_order;
    std::vector<Source> m_sources; // in the order to apply them
};
