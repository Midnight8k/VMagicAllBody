#pragma once

#include "audio/VoiceAnalyzer.h"
#include "solver/IdleAnimator.h"
#include "solver/EyeTracker.h"
#include "solver/HumanoidRig.h"
#include "solver/OneEuro.h"
#include "tracking/TrackingTypes.h"

#include <QQuaternion>
#include <QVector3D>

#include <array>
#include <optional>

// FullBody tracks everything the camera sees. Seated is for sitting at a desk with the camera on the
// upper chest: legs and hips are never tracked, the avatar sits, and only the upper body, hands and face move.
enum class BodyMode {
    FullBody,
    Seated,
};

struct SolverOptions
{
    BodyMode bodyMode = BodyMode::FullBody;
    bool mirror = true;
    bool hands = true; // hands and fingers; in Seated mode, false also rests the arms (like seatedHands)
    bool face = true;
    bool legs = true;
    bool moveRoot = true;
    bool ground = true;
    // Seated mode only: false stops tracking the arms and hands, which rest on the lap instead.
    bool seatedHands = true;
    // Seated mode only: leaning toward the camera or back in the chair tilts the avatar's upper body.
    bool seatedLean = true;
    // Eyebrow raise and frown from the face mesh, relative to the user's own resting eyebrow height.
    bool eyebrows = true;
    float eyebrowStrength = 1.0f; // 0..2: how far a given eyebrow movement moves the avatar's eyebrows
    // Happy and sad faces from the face blendshapes, relative to the user's own relaxed face.
    bool happy = true;
    bool sad = true;
    float expressionStrength = 1.0f; // 0.5..2: how easily a smile or a sad face shows on the avatar
    // Eye gaze from the irises, relative to where the user's eyes rest (looking at the screen).
    bool eyes = true;
    // The user wears glasses: blinks and gaze allow for lens reflections and frames.
    bool glasses = false;
};

enum class GatePart {
    Torso,
    Head,
    LeftArm,
    RightArm,
    LeftHand,
    RightHand,
    LeftFingers,
    RightFingers,
    LeftLeg,
    RightLeg,
    Count,
};
constexpr int kGateCount = static_cast<int>(GatePart::Count);

// VRM preset expression weights in [0,1].
struct Expressions
{
    float blinkLeft = 0.0f;
    float blinkRight = 0.0f;
    float aa = 0.0f;
    float ih = 0.0f;
    float ou = 0.0f;
    float ee = 0.0f;
    float oh = 0.0f;
    float happy = 0.0f;
    float sad = 0.0f;
    // Eyebrows of the avatar's left and right side: raised, and lowered (frown).
    float browUpLeft = 0.0f;
    float browUpRight = 0.0f;
    float browDownLeft = 0.0f;
    float browDownRight = 0.0f;
    // Gaze of both eyes in degrees, relative to the head: + = toward the avatar's left / up.
    float lookYaw = 0.0f;
    float lookPitch = 0.0f;
};

// Confidence gate (VMagicMirror idea): engage after N good frames, hold briefly on loss, then fade out.
class TrackingGate
{
public:
    float update(bool ok, float dt);
    float weight() const { return m_weight; }
    bool active() const { return m_active; }

private:
    static constexpr int kEnterFrames = 3;
    static constexpr float kHoldSeconds = 0.25f;
    static constexpr float kFadeInPerSecond = 5.0f;
    static constexpr float kFadeOutPerSecond = 2.5f;
    int m_count = 0;
    float m_lost = 1.0e9f;
    bool m_active = false;
    float m_weight = 0.0f;
};

// Retargets tracker output onto HumanoidRig (C++ port of web/src/solver.js).
// Conventions: canonical space +X = avatar's left, +Y up, +Z toward the camera; MediaPipe
// (x right, y down, z away) maps to canonical as (x, -y, -z). Mirror mode negates x and swaps sides.
class AvatarSolver
{
public:
    explicit AvatarSolver(HumanoidRig &rig);

    // frame == nullptr means "no tracking"; parts fade to their rest pose.
    void solve(const TrackingFrame *frame, float dt, const SolverOptions &options);
    // Call once per render tick: eases the rig toward the last solved target.
    void tick(float dt);

    // Takes the current head pose as "looking straight ahead" (only while a face is tracked), re-centres
    // the root and re-measures the seated shoulders' and the eyebrows' resting height. Returns false if no face is tracked,
    // so the head neutral was kept.
    bool calibrate();
    // Re-centres the root (sideways/vertical movement) on the next tracked frame.
    void resetRootReference();
    void setSmoothing(float amount);
    // Seated with the hands not tracked, the arms are not tracked either: they rest on the lap.
    static bool armsTracked(const SolverOptions &options);
    // Microphone lip sync for the next ticks (std::nullopt when no microphone is used). While the voice
    // is speaking it picks the mouth shape, and the mouth opens as far as the louder of voice and camera;
    // otherwise the camera alone drives the mouth.
    void setVoice(const std::optional<VoiceState> &voice) { m_voice = voice; }
    float gateWeight(GatePart part) const { return m_gates[static_cast<size_t>(part)].weight(); }
    // 0 = standing, 1 = seated; eases between the two when the body mode changes.
    float seatedAmount() const { return m_seated; }
    // How far the head has moved from its resting place (metres, avatar axes): where it is, not how it is
    // turned. Measured like the lean, from the face's place and size in the image, against the average of the
    // first second. The avatar does not use it; extensions can. Empty without a face, or while measuring.
    std::optional<QVector3D> headOffset() const { return m_headOffset; }
    // Final expressions: tracked (and voice) values with the idle layer (auto blinks, gaze) on top.
    const Expressions &expressions() const { return m_exprOut; }
    // Idle animation (all off by default). Applied in tick() after the tracked pose, never fed back
    // into tracking: blinks only add to camera blinks, the head drifts only while it is not tracked,
    // breathing adds about a degree.
    void setIdleOptions(const IdleOptions &options) { m_idleOptions = options; }
    void setIdleSeed(unsigned seed) { m_idle = IdleAnimator(seed); } // deterministic tests

private:
    struct BoneState
    {
        std::optional<QVector3D> restDir = std::nullopt;
        std::optional<QVector3D> restNormal = std::nullopt;
        std::optional<QVector3D> restSide = std::nullopt;
        QQuaternion fallback;
        QQuaternion solved;
        bool hasSolved = false;
        QQuaternion target;
        QQuaternion eased; // between target and current, see tick()
        QQuaternion current;
    };

    BoneState &state(Bone b) { return m_bones[static_cast<size_t>(b)]; }
    TrackingGate &gate(GatePart p) { return m_gates[static_cast<size_t>(p)]; }
    // Visibility a part's landmarks need: the full threshold to start tracking, less to keep tracking.
    float visibilityNeeded(GatePart part, float threshold) const;
    QQuaternion parentWorld(Bone b) const;
    std::optional<QQuaternion> aim(Bone b, const QVector3D &dir, const QVector3D &pole = {}, float poleWeight = 0.0f) const;
    std::optional<QQuaternion> alignBasis(Bone b, const QVector3D &forward, const QVector3D &side) const;
    QQuaternion fromWorldDelta(Bone b, const QQuaternion &delta) const;
    void set(Bone b, const std::optional<QQuaternion> &local, float weight);
    Expressions mouthWithVoice(const Expressions &camera) const;
    void applyIdle(float dt);
    // Collarbones slightly raised, and rising further with an arm above shoulder height; the arms keep
    // their direction.
    void applyShoulderPosture();

    // Two-segment limb (arm or leg): aims the upper bone with a bend-plane twist, then the lower bone.
    void solveLimb(Bone upper, Bone lower, const QVector3D &root, const QVector3D &joint, const QVector3D &end, float weight);
    void updateHipsSeen(const float *vis, const SolverOptions &options, float dt);
    void solveTorso(const QVector3D *m, const float *vis, const SolverOptions &options, float dt);
    // Seated: forward / back lean of the spine and chest, from how close the face is to the camera.
    void solveLean(const TrackingFrame *frame, const SolverOptions &options, float dt);
    void solveShoulders(const QVector3D *m, const float *vis, const SolverOptions &options, float dt);
    void resetShoulders(); // forgets the resting height: it is measured again
    void solveArms(const TrackingFrame *frame, const QVector3D *m, const float *vis, const SolverOptions &options, float dt);
    void solveHands(const TrackingFrame *frame, const QVector3D *m, const float *vis, const SolverOptions &options, float dt);
    void solveLegs(const QVector3D *m, const float *vis, const SolverOptions &options, float dt);
    void solveHead(const TrackingFrame *frame, const SolverOptions &options, float dt);
    void solveHeadOffset(const TrackingFrame &frame, const QQuaternion &headRotation, const SolverOptions &options);
    // Happy, sad and the mouth shapes from the blendshape model's scores (overrides the mesh-geometry
    // estimates in `e`, which stay as the fallback when the model is not available).
    void solveBlendshapes(const std::array<float, kFaceBlendshapeCount> &scores, const SolverOptions &options, Expressions &e);
    // Eyebrow raise (> 0) or frown (< 0) per subject side (0 = right, 1 = left), from the face mesh.
    std::array<float, 2> solveBrows(const std::array<QVector3D, kFaceLandmarkCount> &pts, bool eyesClosed, float dt);
    void solveRoot(const TrackingFrame *frame, const QVector3D *m, bool torsoOk, const SolverOptions &options);

    HumanoidRig &m_rig;
    std::array<BoneState, kBoneCount> m_bones{};
    std::array<TrackingGate, kGateCount> m_gates{};

    QQuaternion m_restChestBasisInv;
    QQuaternion m_restHipsBasisInv;
    QVector3D m_restHips;
    float m_restFootMin = 0.0f;
    QVector3D m_hipsTarget;
    QVector3D m_hipsEased;
    QVector3D m_hipsCurrent;

    PointFilter m_poseFilter = PointFilter(PoseIndex::Count);
    std::array<PointFilter, 2> m_handFilters = {PointFilter(kHandLandmarkCount), PointFilter(kHandLandmarkCount)};
    std::array<std::optional<BodySide>, 2> m_handSource = {std::nullopt, std::nullopt};
    // Filter clock time each avatar hand last had hand-model landmarks (for riding out short dropouts).
    std::array<double, 2> m_handSeen = {-1.0e9, -1.0e9};
    // ...and when the pose and the face were last seen: their filters also ride out short dropouts.
    double m_poseSeen = -1.0e9;
    double m_faceSeen = -1.0e9;
    // Full body: whether the hips are in view (with hysteresis), and how far the torso follows them (eased).
    bool m_hipsSeen = false;
    float m_hipsWeight = 0.0f;
    std::array<OneEuro, 4> m_headFilter{};
    std::array<OneEuro, 2> m_rootFilter{};
    // Seated shoulders: resting height of each shoulder below the ears, averaged over the first frames.
    static constexpr int kShoulderRefFrames = 30;
    std::optional<std::array<float, 2>> m_shoulderRef = std::nullopt;
    std::array<float, 2> m_shoulderRefSum = {0.0f, 0.0f};
    int m_shoulderRefFrames = 0;
    std::array<OneEuro, 2> m_shoulderFilter{};
    // Height above resting the avatar shows (metres), held still until the shoulder clearly moves.
    static constexpr float kShoulderHoldMetres = 0.015f;
    static constexpr float kShoulderSettledMetres = 0.003f;
    static constexpr float kShoulderFollowPerSecond = 6.0f;
    static constexpr SettledValue kShoulderRest{kShoulderHoldMetres, kShoulderSettledMetres, kShoulderFollowPerSecond};
    std::array<SettledValue, 2> m_shoulderShown = {kShoulderRest, kShoulderRest};
    // Seated lean: resting distance from the camera (metres, from the face's size), averaged over the
    // first second of seated face tracking; the lean shown (degrees, forward > 0), held still until the
    // person clearly moves; and the world rotation it gave the chest this frame.
    static constexpr int kLeanRefFrames = 30;
    std::optional<float> m_leanRef = std::nullopt;
    float m_leanRefSum = 0.0f;
    int m_leanRefFrames = 0;
    OneEuro m_leanFilter;
    static constexpr float kLeanHoldDegrees = 1.0f;
    static constexpr float kLeanSettledDegrees = 0.2f;
    static constexpr float kLeanFollowPerSecond = 6.0f;
    SettledValue m_leanDegrees{kLeanHoldDegrees, kLeanSettledDegrees, kLeanFollowPerSecond};
    QQuaternion m_leanQ;
    static constexpr int kHeadRefFrames = 30;
    std::optional<QVector3D> m_headRef = std::nullopt; // the head's resting place, from the camera
    QVector3D m_headRefSum;
    int m_headRefFrames = 0;
    std::array<OneEuro, 3> m_headOffsetFilter{};
    std::optional<QVector3D> m_headOffset = std::nullopt;
    // Eyebrows, per subject side (0 = right, 1 = left): resting height (eyebrow above the eye-corner line,
    // over the eye spacing), averaged over the first second of face tracking and then followed slowly;
    // and the filtered deviation from it, held while the eyes are closed.
    static constexpr int kBrowRefFrames = 30;
    std::optional<std::array<float, 2>> m_browRef = std::nullopt;
    std::array<float, 2> m_browRefSum = {0.0f, 0.0f};
    int m_browRefFrames = 0;
    std::array<OneEuro, 2> m_browFilter{};
    // Face blendshapes: the relaxed face's scores (averaged over the first second of face tracking; some
    // faces rest with a slight smile or frown) and one filter per score.
    static constexpr int kBlendRefFrames = 30;
    std::optional<std::array<float, kFaceBlendshapeCount>> m_blendRef = std::nullopt;
    std::array<float, kFaceBlendshapeCount> m_blendRefSum{};
    int m_blendRefFrames = 0;
    std::array<OneEuro, kFaceBlendshapeCount> m_blendFilter{};
    // Blinks and gaze, measured against the user's own eyes; and how far the tracked gaze replaces the
    // idle eye motion (eased).
    EyeTracker m_eyes;
    bool m_gazeTracked = false;
    float m_gazeWeight = 0.0f;
    std::array<float, 2> m_browLevel = {0.0f, 0.0f};
    // Filtered head rotation of the last frame with a tracked face; reset when the face is lost.
    std::optional<QQuaternion> m_headQ = std::nullopt;
    QQuaternion m_headNeutral;
    struct RootRef { float cx; float cy; int anchor; };
    std::optional<RootRef> m_rootRef = std::nullopt;
    float m_rootSideways = 0.0f; // metres from the reference, last tracked
    float m_rootVertical = 0.0f;

    Expressions m_exprTarget;
    std::optional<VoiceState> m_voice = std::nullopt;
    float m_talking = 0.0f; // 0..1, eased: the microphone hears speech
    Expressions m_exprOut;
    IdleOptions m_idleOptions;
    IdleAnimator m_idle = IdleAnimator(std::random_device{}());
    Expressions m_exprCurrent;
    float m_rotFollow = 25.0f;
    float m_seated = 0.0f;
    // Untracked arm poses per avatar side: hanging at the sides (standing) and resting on the lap (seated).
    std::array<QQuaternion, 2> m_standUpperArm{};
    std::array<QQuaternion, 2> m_standLowerArm{};
    std::array<QQuaternion, 2> m_lapUpperArm{};
    std::array<QQuaternion, 2> m_lapLowerArm{};
    double m_time = 0.0; // filter clock; double so it stays precise over long sessions
};
