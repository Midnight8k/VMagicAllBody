#include "solver/AvatarSolver.h"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <numeric>

namespace {

constexpr float kVisibilityOk = 0.5f;
constexpr float kLegVisibilityOk = 0.6f;
// Hysteresis: a part needs the full visibility threshold to start tracking, but only this fraction of
// it to keep tracking. Without it, joints hovering around the threshold (elbows at the image edge)
// switch between tracked and held every few frames, which shows as freezes and flicks.
constexpr float kStayTrackedFraction = 0.6f;
constexpr float kArmsDownDegrees = 70.0f;
constexpr float kRestElbowBendDegrees = 10.0f;
// Seated hands-on-lap rest: upper arm down and slightly forward, forearm forward, angled down and in.
constexpr float kLapUpperArmForwardDegrees = 20.0f;
constexpr float kLapForearmDownDegrees = 30.0f;
constexpr float kLapForearmInwardDegrees = 10.0f;
constexpr float kMaxRootSideways = 1.5f;
constexpr float kMaxRootVertical = 1.0f;

// Seated mode: the camera usually cuts off at the chest, so elbows are often just outside the image.
// MediaPipe still estimates them well from the shoulder and wrist, so accept a lower visibility there
// (and for the wrist too while the hand model tracks that hand).
constexpr float kSeatedLimbVisibility = 0.2f;
// Seated leg pose: thighs forward and level, shins slightly forward of vertical.
constexpr float kSeatedHipDegrees = 90.0f;
constexpr float kSeatedKneeDegrees = 80.0f;
constexpr float kPostureBlendPerSecond = 2.5f; // standing <-> seated transition takes about 0.4 s
// Seated shoulders (collarbones): a shoulder rising this many metres over this lever raises the collarbone.
constexpr float kShoulderLeverMetres = 0.15f;
constexpr float kShoulderDeadZoneMetres = 0.02f; // smaller shoulder moves (noise, nodding) are ignored
// Loose clothing makes the tracked shoulders wander by a centimetre or two while the person sits still. So
// the shoulder height is filtered hard, and the shown height holds still until the filtered one has moved
// clearly away from it; then it follows until it has caught up, and holds again.
constexpr float kShoulderCutoffScale = 0.5f;
constexpr float kMaxShoulderRaiseDegrees = 30.0f;
constexpr float kMaxShoulderDropDegrees = 10.0f;
// Seated lean. Leaning toward the camera makes the face look bigger. The distance to the camera follows
// from the face's size (outer eye corners about 9 cm apart, seen through a typical webcam's field of
// view of about 65 degrees); the change from the resting distance tilts the spine and chest forward or
// back about the hips, as leaning in a chair does.
constexpr float kEyeCornerSpanMetres = 0.09f;
constexpr float kCameraFocalPerWidth = 0.78f; // focal length over image width
// The point the head turns about, from between the eyes (metres, head axes): turning or nodding the head
// hardly moves it, so it tells where the head is.
const QVector3D kHeadPivot(0.0f, -0.06f, -0.09f);
constexpr float kHeadOffsetBeta = 15.0f; // per m/s: steady while the head is still, quick as soon as it moves
constexpr float kLeanLeverMetres = 0.6f;      // hips to eyes, sitting
constexpr float kLeanDeadZoneMetres = 0.015f; // smaller moves (noise, small head moves) are ignored
constexpr float kMaxLeanForwardDegrees = 30.0f;
constexpr float kMaxLeanBackDegrees = 15.0f;
constexpr float kLeanSpineShare = 0.5f; // the rest goes into the chest
constexpr float kLeanCutoffScale = 0.5f; // filtered harder than the head: a steady, unhurried lean
constexpr float kLeanBeta = 2.0f;        // per m/s: opens up for a real lean, hardly for landmark noise
constexpr float kLeanReturnPerSecond = 1.5f; // without a face, the lean eases back to upright

// Limb twist: the bend plane only fixes the upper bone's twist once the joint is clearly bent
// (sine of the bend angle between these bounds), otherwise the plane is too noisy to trust.
constexpr float kPoleBendStart = 0.15f;
constexpr float kPoleBendFull = 0.45f;

// Smoothing slider (0 = responsive, 1 = smooth) maps to these One Euro / easing ranges.
// Tuned with the --jitter benchmark: the minimum cutoff scales geometrically (so the slider's middle,
// 1.7 Hz, is perceptually in the middle), and beta stays low, because a high beta lets landmark noise
// itself open the filter up.
constexpr float kMinCutoffResponsive = 5.0f;
constexpr float kMinCutoffSmooth = 0.6f;
constexpr float kBetaResponsive = 6.0f;
constexpr float kBetaSmooth = 2.0f;
// Body landmarks are the noisiest, so even the responsive end filters them clearly; the same speed term over
// the whole slider keeps a moving arm from trailing behind.
constexpr float kPoseCutoffResponsive = 2.5f;
constexpr float kPoseCutoffSmooth = 0.6f;
constexpr float kPoseBeta = 4.0f;
constexpr float kHeadCutoffScale = 0.6f; // steady while the head is still...
constexpr float kHeadBetaScale = 1.5f;   // ...and quick as soon as it turns
constexpr float kHandBetaScale = 2.0f; // finger landmarks move fast relative to their size
constexpr float kSlowSignalBetaScale = 0.3f; // root translation
// Rate (1/s) of each of the two easing stages between solved and shown pose, see tick().
constexpr float kFollowResponsive = 60.0f;
constexpr float kFollowSmooth = 30.0f;
constexpr float kExpressionFollow = 25.0f;
// Idle layer: eyes roll down while closed (VMagicMirror EyeDownMotionController; degrees of gaze, which
// the model's look-at range map scales) and breathing amplitudes (degrees at full inhale).
constexpr float kEyeDownWhenClosedDegrees = 20.0f;
constexpr float kEyeDownStart = 0.5f; // eyes closed less than this keep looking where they look
constexpr float kBreathSpineDegrees = 0.5f;
constexpr float kBreathChestDegrees = 1.0f;
// Quiet breathing hardly moves the shoulders (it happens in the chest and belly): a fraction of a degree
// per normal breath, plus a clear rise on the part of a breath deeper than a normal one (a sigh).
constexpr float kBreathShoulderDegrees = 0.3f;
constexpr float kBreathDeepShoulderDegrees = 0.7f;
constexpr float kBreathNormalDepth = 1.1f; // IdleAnimator's deepest normal breath
constexpr float kBreathDeepDepth = 1.8f;   // ...and its deep breath
// Shoulder posture. A VRM's rest collarbones look slumped once the arms hang down, so they sit a little
// raised; and as an arm goes above shoulder height the collarbone rises with it, as real shoulders do
// (roughly a third of the arm's elevation beyond horizontal goes into the collarbone).
constexpr float kShoulderRestLiftDegrees = 5.0f;
constexpr float kShoulderRhythm = 0.3f;
constexpr float kShoulderRhythmStartDegrees = 90.0f; // arm elevation from hanging: 90 = horizontal
constexpr float kShoulderMaxLiftDegrees = 25.0f;

// Flick reduction.
// A landmark jumping further than this in one frame is held back a frame until the next confirms it
// (PointFilter). Pose world landmarks are in metres around the hips (noise about 1-2 cm per frame);
// hand world landmarks are in metres around the hand (noise a few mm).
constexpr float kPoseSpikeMetres = 0.05f;
constexpr float kHandSpikeMetres = 0.015f;
// When the hand model misses a hand for up to this long, the wrist and fingers keep their last
// hand-model pose instead of switching to the rough pose-based estimate and restarting the filter.
constexpr double kHandHoldSeconds = 0.3;
// The same for a pose or face missed for a few frames: carrying on from the last filtered values, instead of
// starting again from a raw one, avoids a jump when it returns.
constexpr double kPoseHoldSeconds = 0.3;
constexpr double kFaceHoldSeconds = 0.3;
constexpr float kHipsBlendPerSecond = 3.0f; // torso follows / stops following the hips as they come and go
constexpr float kGateOffWeight = 0.01f;

// Face-mesh expression ratios (mouth opening / mouth width, mouth width / face width) and the ranges
// mapped onto VRM expression weights. Blinks and gaze: see EyeTracker.
constexpr float kBlinkLinkThreshold = 0.3f;
constexpr float kBlinkLinkThresholdGlasses = 0.7f;
constexpr float kMouthOpenMin = 0.08f;
constexpr float kMouthOpenMax = 0.5f;
constexpr float kOhOpenMin = 0.15f;
constexpr float kPuckerWidth = 0.36f;
constexpr float kPuckerRange = 0.07f;
constexpr float kOhWidth = 0.39f;
constexpr float kOhWidthRange = 0.05f;
constexpr float kSmileWidthMin = 0.42f;
constexpr float kSmileWidthMax = 0.50f;
constexpr float kRoundedMouthDampsAa = 0.6f;
constexpr float kMinRatioDenominator = 1.0e-3f;
// Eyebrows. Height = mean height of the brow points above the line through the four eye corners,
// measured along the face's own up direction (forehead minus chin) and divided by the eye spacing, so it
// does not change with head rotation, distance to the camera or blinking. Raise and frown are measured as
// the change from the user's resting height: +-deviation maps onto 0..1.
constexpr std::array<int, 10> kRightBrowPoints = {70, 63, 105, 66, 107, 46, 53, 52, 65, 55}; // subject's right: upper, lower edge
constexpr std::array<int, 10> kLeftBrowPoints = {300, 293, 334, 296, 336, 276, 283, 282, 295, 285};
constexpr float kBrowCutoffScale = 0.5f; // eyebrows are filtered harder than the head: slower, steadier
// ...and without the One Euro speed term: landmark noise reads as fast movement and would open the filter
// for a few frames at a time (one eyebrow twitching), while eyebrow movements are slow enough not to need it.
constexpr float kBrowBeta = 0.0f;
constexpr float kBrowUpStart = 0.07f;
constexpr float kBrowUpFull = 0.25f;
constexpr float kBrowDownStart = 0.05f;
constexpr float kBrowDownFull = 0.14f;
constexpr float kBrowLinkThreshold = 0.12f;  // closer deviations than this move both eyebrows together
constexpr float kBrowHoldBlink = 0.5f;       // eyes closed further than this: hold the eyebrows
constexpr float kBrowSettledDeviation = 0.08f; // the resting height follows small deviations quickly...
constexpr float kBrowRefFollowSeconds = 20.0f;
constexpr float kBrowRefFollowSlowSeconds = 120.0f; // ...and held expressions only very slowly
constexpr float kMaxBrowStrength = 2.0f;
// Face blendshapes (MediaPipe's 52 ARKit-style scores), measured from the user's relaxed face: a score is
// rescaled so the relaxed value maps to 0 (some faces rest with a slight smile or frown).
constexpr float kBlendRefMax = 0.5f; // a relaxed score above this is not a resting face: capped
// Filters: the mouth moves fast with speech; happy and sad are held expressions and filtered harder. No
// speed term: noise in the scores would open the filter (see kBrowBeta).
constexpr float kMouthBlendCutoffScale = 1.5f;
constexpr float kMoodBlendCutoffScale = 0.5f;
// Happy: the smile (mouth corners up and back), both sides.
constexpr float kHappyStart = 0.25f;
constexpr float kHappyFull = 0.7f;
// Sad: mouth corners down, helped by the inner eyebrows rising; a smile cancels it.
constexpr float kSadInnerBrowShare = 0.4f;
constexpr float kSadStart = 0.15f;
constexpr float kSadFull = 0.45f;
// Speech pulls the corners of the mouth about: while the voice is heard, a smile or a sad mouth has to be
// this much clearer.
constexpr float kTalkingHappyMargin = 0.15f;
constexpr float kTalkingSadMargin = 0.1f;
constexpr float kTalkingInPerSecond = 8.0f;
constexpr float kTalkingOutPerSecond = 1.5f; // bridges the pauses between words
constexpr float kMinExpressionStrength = 0.5f;
constexpr float kMaxExpressionStrength = 2.0f;
// Mouth: open = jaw open; O = rounded (funnel) and open; U = pursed lips (pucker), mostly closed;
// E = lips stretched wide and slightly open.
constexpr float kJawOpenStart = 0.06f;
constexpr float kJawOpenFull = 0.5f;
constexpr float kFunnelStart = 0.1f;
constexpr float kFunnelFull = 0.45f;
constexpr float kOhJawStart = 0.04f;
constexpr float kOhJawFull = 0.35f;
constexpr float kPuckerStart = 0.25f;
constexpr float kPuckerFull = 0.7f;
constexpr float kPuckerJawCloseStart = 0.25f; // a wide-open jaw is not a U
constexpr float kPuckerJawCloseFull = 0.55f;
constexpr float kStretchStart = 0.2f;
constexpr float kStretchFull = 0.55f;
constexpr float kEeJawStart = 0.03f;
constexpr float kEeJawFull = 0.2f;
constexpr float kGazeFollow = 30.0f;         // eye movements are quick (1/s)
constexpr float kGazeBlendPerSecond = 4.0f;  // tracked <-> idle eye motion

const QVector3D kLeft(1.0f, 0.0f, 0.0f);
const QVector3D kUp(0.0f, 1.0f, 0.0f);
const QVector3D kForward(0.0f, 0.0f, 1.0f);

struct SideBones
{
    int shoulder, elbow, wrist, pinky, index, hip, knee, ankle, footIndex;
    Bone upperArm, lowerArm, hand, upperLeg, lowerLeg, foot;
    GatePart arm, handGate, fingers, leg;
};

const SideBones kSides[2] = {
    {PoseIndex::LeftShoulder, PoseIndex::LeftElbow, PoseIndex::LeftWrist, PoseIndex::LeftPinky, PoseIndex::LeftIndex,
     PoseIndex::LeftHip, PoseIndex::LeftKnee, PoseIndex::LeftAnkle, PoseIndex::LeftFootIndex,
     Bone::LeftUpperArm, Bone::LeftLowerArm, Bone::LeftHand, Bone::LeftUpperLeg, Bone::LeftLowerLeg, Bone::LeftFoot,
     GatePart::LeftArm, GatePart::LeftHand, GatePart::LeftFingers, GatePart::LeftLeg},
    {PoseIndex::RightShoulder, PoseIndex::RightElbow, PoseIndex::RightWrist, PoseIndex::RightPinky, PoseIndex::RightIndex,
     PoseIndex::RightHip, PoseIndex::RightKnee, PoseIndex::RightAnkle, PoseIndex::RightFootIndex,
     Bone::RightUpperArm, Bone::RightLowerArm, Bone::RightHand, Bone::RightUpperLeg, Bone::RightLowerLeg, Bone::RightFoot,
     GatePart::RightArm, GatePart::RightHand, GatePart::RightFingers, GatePart::RightLeg},
};

// Finger chains: first bone of each finger (3 consecutive bones) and the 4 hand landmarks along it.
struct FingerDef { Bone leftFirst; std::array<int, 4> landmarks; };
const FingerDef kFingers[5] = {
    {Bone::LeftThumbProximal, {1, 2, 3, 4}},
    {Bone::LeftIndexProximal, {5, 6, 7, 8}},
    {Bone::LeftMiddleProximal, {9, 10, 11, 12}},
    {Bone::LeftRingProximal, {13, 14, 15, 16}},
    {Bone::LeftLittleProximal, {17, 18, 19, 20}},
};
constexpr int kLeftToRightFinger = boneIndex(Bone::RightThumbProximal) - boneIndex(Bone::LeftThumbProximal);

int mirroredPoseIndex(int i)
{
    if (i >= 1 && i <= 6)
        return i <= 3 ? i + 3 : i - 3; // eyes
    if (i >= 7)
        return (i % 2 == 1) ? i + 1 : i - 1; // left (odd) <-> right (even) pairs from 7 upward
    return i;
}

QVector3D toCanonical(const QVector3D &p, bool mirror)
{
    return {mirror ? -p.x() : p.x(), -p.y(), -p.z()};
}

QQuaternion basisQuat(const QVector3D &a, const QVector3D &b)
{
    const QVector3D x = a.normalized();
    QVector3D y = b - x * QVector3D::dotProduct(b, x);
    if (y.lengthSquared() < 1.0e-10f)
        return QQuaternion::rotationTo(kLeft, x);
    y.normalize();
    return QQuaternion::fromAxes(x, y, QVector3D::crossProduct(x, y));
}

float smoothstep(float e0, float e1, float x)
{
    const float t = std::clamp((x - e0) / (e1 - e0), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

float remap(float v, float a, float b) { return std::clamp((v - a) / (b - a), 0.0f, 1.0f); }

QVector3D mid(const QVector3D &a, const QVector3D &b) { return (a + b) * 0.5f; }

float lerp(float a, float b, float t) { return a + (b - a) * t; }

} // namespace

// ------------------------------------------------------------------ TrackingGate
float TrackingGate::update(bool ok, float dt)
{
    if (ok) {
        ++m_count;
        m_lost = 0.0f;
        if (m_count >= kEnterFrames)
            m_active = true;
    } else {
        m_count = 0;
        m_lost += dt;
        if (m_lost > kHoldSeconds)
            m_active = false;
    }
    const float target = m_active ? 1.0f : 0.0f;
    const float speed = target > m_weight ? kFadeInPerSecond : kFadeOutPerSecond;
    const float diff = target - m_weight;
    m_weight += std::copysign(std::min(std::abs(diff), speed * dt), diff);
    return m_weight;
}

// ------------------------------------------------------------------ AvatarSolver
AvatarSolver::AvatarSolver(HumanoidRig &rig)
    : m_rig(rig)
{
    m_rig.resetPose();
    auto pos = [&](Bone b) { return m_rig.worldPosition(b); };
    auto dirTo = [&](Bone from, Bone to) { return (pos(to) - pos(from)).normalized(); };

    for (int s = 0; s < 2; ++s) {
        const SideBones &sb = kSides[s];
        const Bone middle = s == 0 ? Bone::LeftMiddleProximal : Bone::RightMiddleProximal;
        const Bone indexP = s == 0 ? Bone::LeftIndexProximal : Bone::RightIndexProximal;
        const Bone littleP = s == 0 ? Bone::LeftLittleProximal : Bone::RightLittleProximal;
        const Bone toes = s == 0 ? Bone::LeftToes : Bone::RightToes;

        state(sb.upperArm).restDir = dirTo(sb.upperArm, sb.lowerArm);
        state(sb.lowerArm).restDir = dirTo(sb.lowerArm, sb.hand);
        state(sb.hand).restDir = dirTo(sb.hand, middle);
        state(sb.hand).restSide = dirTo(littleP, indexP);
        state(sb.upperLeg).restDir = dirTo(sb.upperLeg, sb.lowerLeg);
        state(sb.lowerLeg).restDir = dirTo(sb.lowerLeg, sb.foot);
        state(sb.foot).restDir = dirTo(sb.foot, toes);

        // Elbows flex forward from a T-pose, knees backward.
        const QVector3D ua = *state(sb.upperArm).restDir;
        state(sb.upperArm).restNormal = QVector3D::crossProduct(ua, kForward).normalized();
        const QVector3D ul = *state(sb.upperLeg).restDir;
        state(sb.upperLeg).restNormal = QVector3D::crossProduct(ul, -kForward).normalized();

        // Rest pose when an arm is not tracked: arms down, elbows slightly bent forward.
        const QQuaternion armDown = QQuaternion::fromAxisAndAngle(QVector3D::crossProduct(ua, -kUp).normalized(), kArmsDownDegrees);
        state(sb.upperArm).fallback = armDown;
        const QVector3D la = *state(sb.lowerArm).restDir;
        state(sb.lowerArm).fallback = QQuaternion::fromAxisAndAngle(QVector3D::crossProduct(la, kForward).normalized(), kRestElbowBendDegrees);
        m_standUpperArm[static_cast<size_t>(s)] = state(sb.upperArm).fallback;
        m_standLowerArm[static_cast<size_t>(s)] = state(sb.lowerArm).fallback;
        // Lap rest, built as world rotations (the rest pose is identity) and turned into locals.
        const float side = ua.x() > 0.0f ? 1.0f : -1.0f; // +1 for the avatar's left arm
        const QQuaternion upperWorld = QQuaternion::fromAxisAndAngle(kLeft, -kLapUpperArmForwardDegrees) * armDown;
        const QVector3D forearm = QQuaternion::fromAxisAndAngle(kUp, -side * kLapForearmInwardDegrees)
                                      .rotatedVector(QQuaternion::fromAxisAndAngle(kLeft, kLapForearmDownDegrees).rotatedVector(kForward));
        const QQuaternion lowerWorld = QQuaternion::rotationTo(la, forearm);
        m_lapUpperArm[static_cast<size_t>(s)] = upperWorld;
        m_lapLowerArm[static_cast<size_t>(s)] = upperWorld.inverted() * lowerWorld;

        for (const auto &f : kFingers) {
            const int first = boneIndex(f.leftFirst) + (s == 0 ? 0 : kLeftToRightFinger);
            for (int k = 0; k < 3; ++k) {
                const Bone b = static_cast<Bone>(first + k);
                state(b).restDir = k < 2 ? dirTo(b, static_cast<Bone>(first + k + 1))
                                         : (pos(b) - pos(static_cast<Bone>(first + k - 1))).normalized();
            }
        }
    }

    m_poseFilter.setSpikeThreshold(kPoseSpikeMetres);
    for (auto &f : m_handFilters)
        f.setSpikeThreshold(kHandSpikeMetres);
    m_restHipsBasisInv = basisQuat(pos(Bone::LeftUpperLeg) - pos(Bone::RightUpperLeg), kUp).inverted();
    m_restChestBasisInv = basisQuat(pos(Bone::LeftUpperArm) - pos(Bone::RightUpperArm), kUp).inverted();
    m_restHips = m_rig.hipsPosition();
    m_hipsTarget = m_hipsEased = m_hipsCurrent = m_restHips;
    m_restFootMin = std::min({pos(Bone::LeftFoot).y(), pos(Bone::RightFoot).y(), pos(Bone::LeftToes).y(), pos(Bone::RightToes).y()});

    for (auto &b : m_bones)
        b.target = b.eased = b.current = b.fallback;
    for (int i = 0; i < kBoneCount; ++i)
        m_rig.setLocalRotation(static_cast<Bone>(i), m_bones[static_cast<size_t>(i)].current);
    setSmoothing(0.5f);
}

void AvatarSolver::setSmoothing(float amount)
{
    amount = std::clamp(amount, 0.0f, 1.0f);
    const float minCutoff = kMinCutoffResponsive * std::pow(kMinCutoffSmooth / kMinCutoffResponsive, amount);
    const float beta = lerp(kBetaResponsive, kBetaSmooth, amount);
    m_poseFilter.setParams(kPoseCutoffResponsive * std::pow(kPoseCutoffSmooth / kPoseCutoffResponsive, amount), kPoseBeta);
    for (auto &f : m_handFilters)
        f.setParams(minCutoff, beta * kHandBetaScale);
    for (auto &f : m_headFilter)
        f.setParams(minCutoff * kHeadCutoffScale, beta * kHeadBetaScale);
    for (auto &f : m_rootFilter)
        f.setParams(minCutoff, beta * kSlowSignalBetaScale);
    for (auto &f : m_shoulderFilter) // no speed term: landmark noise would open the filter up
        f.setParams(minCutoff * kShoulderCutoffScale, 0.0f);
    m_leanFilter.setParams(minCutoff * kLeanCutoffScale, kLeanBeta);
    for (auto &f : m_headOffsetFilter)
        f.setParams(minCutoff * kHeadCutoffScale, kHeadOffsetBeta);
    for (auto &f : m_browFilter)
        f.setParams(minCutoff * kBrowCutoffScale, kBrowBeta);
    m_eyes.setSmoothing(minCutoff);
    for (int i = 0; i < kFaceBlendshapeCount; ++i) {
        const bool mouth = i == FaceBlend::JawOpen || i == FaceBlend::MouthFunnel || i == FaceBlend::MouthPucker
                           || i == FaceBlend::MouthStretchLeft || i == FaceBlend::MouthStretchRight;
        m_blendFilter[static_cast<size_t>(i)].setParams(minCutoff * (mouth ? kMouthBlendCutoffScale : kMoodBlendCutoffScale), 0.0f);
    }
    m_rotFollow = lerp(kFollowResponsive, kFollowSmooth, amount);
}

bool AvatarSolver::calibrate()
{
    resetRootReference();
    // Re-measure the seated shoulders' resting height from the next second of tracking.
    resetShoulders();
    // ...and the seated resting distance from the camera (lean).
    m_leanRef.reset();
    m_leanRefSum = 0.0f;
    m_leanRefFrames = 0;
    // ...and the head's resting place.
    m_headRef.reset();
    m_headRefSum = {};
    m_headRefFrames = 0;
    m_headOffset.reset();
    // Re-measure the resting eyebrow height too.
    m_browRef.reset();
    m_browRefSum = {0.0f, 0.0f};
    m_browRefFrames = 0;
    m_browLevel = {0.0f, 0.0f};
    // ...and the eyes: how far they open and where they rest while looking at the screen.
    m_eyes.recalibrate();
    // ...and the relaxed face's expression scores.
    m_blendRef.reset();
    m_blendRefSum.fill(0.0f);
    m_blendRefFrames = 0;
    if (!m_headQ)
        return false;
    m_headNeutral = *m_headQ;
    return true;
}

void AvatarSolver::resetRootReference()
{
    m_rootRef.reset();
}

float AvatarSolver::visibilityNeeded(GatePart part, float threshold) const
{
    return m_gates[static_cast<size_t>(part)].active() ? threshold * kStayTrackedFraction : threshold;
}

QQuaternion AvatarSolver::parentWorld(Bone b) const
{
    const auto p = m_rig.parent(b);
    return p ? m_rig.worldRotation(*p) : QQuaternion();
}

std::optional<QQuaternion> AvatarSolver::aim(Bone b, const QVector3D &dir, const QVector3D &pole, float poleWeight) const
{
    const BoneState &st = m_bones[static_cast<size_t>(b)];
    if (!st.restDir || dir.lengthSquared() < 1.0e-10f)
        return std::nullopt;
    const QQuaternion parent = parentWorld(b);
    const QVector3D a0 = parent.rotatedVector(*st.restDir);
    const QVector3D d = dir.normalized();
    QQuaternion q = QQuaternion::rotationTo(a0, d) * parent;
    if (poleWeight > 0.0f && st.restNormal && pole.lengthSquared() > 1.0e-10f) {
        const QVector3D n0 = parent.rotatedVector(*st.restNormal);
        const QQuaternion qp = basisQuat(d, pole) * basisQuat(a0, n0).inverted() * parent;
        q = QQuaternion::slerp(q, qp, poleWeight);
    }
    return parent.inverted() * q;
}

std::optional<QQuaternion> AvatarSolver::alignBasis(Bone b, const QVector3D &forward, const QVector3D &side) const
{
    const BoneState &st = m_bones[static_cast<size_t>(b)];
    if (!st.restDir || !st.restSide)
        return std::nullopt;
    const QQuaternion parent = parentWorld(b);
    const QVector3D a0 = parent.rotatedVector(*st.restDir);
    const QVector3D b0 = parent.rotatedVector(*st.restSide);
    const QQuaternion q = basisQuat(forward, side) * basisQuat(a0, b0).inverted() * parent;
    return parent.inverted() * q;
}

QQuaternion AvatarSolver::fromWorldDelta(Bone b, const QQuaternion &delta) const
{
    // Rest world rotation is identity for every bone of the normalized rig.
    return parentWorld(b).inverted() * delta;
}

void AvatarSolver::set(Bone b, const std::optional<QQuaternion> &local, float weight)
{
    BoneState &st = state(b);
    if (local) {
        st.solved = *local;
        st.hasSolved = true;
    }
    QQuaternion out = st.fallback;
    if (st.hasSolved && weight > 0.0f)
        out = QQuaternion::slerp(st.fallback, st.solved, weight);
    m_rig.setLocalRotation(b, out);
}

void AvatarSolver::solve(const TrackingFrame *frame, float dt, const SolverOptions &options)
{
    dt = std::clamp(dt, 1.0e-3f, 0.25f);
    m_time += dt;

    // Work in target state so parent/child solves are consistent; current state is restored below.
    for (int i = 0; i < kBoneCount; ++i)
        m_rig.setLocalRotation(static_cast<Bone>(i), m_bones[static_cast<size_t>(i)].target);
    m_rig.setHipsPosition(m_hipsTarget);

    std::array<QVector3D, PoseIndex::Count> m{};
    std::array<float, PoseIndex::Count> vis{};
    const bool hasPose = frame && frame->pose;
    if (hasPose) {
        m_poseSeen = m_time;
        for (int i = 0; i < PoseIndex::Count; ++i) {
            const int src = options.mirror ? mirroredPoseIndex(i) : i;
            m[static_cast<size_t>(i)] = toCanonical(m_poseFilter.filter(src, frame->pose->world[static_cast<size_t>(src)], m_time), options.mirror);
            vis[static_cast<size_t>(i)] = frame->pose->image[static_cast<size_t>(src)].visibility;
        }
    } else if (m_time - m_poseSeen > kPoseHoldSeconds) {
        m_poseFilter.reset();
    }
    const QVector3D *M = hasPose ? m.data() : nullptr;
    const float *V = hasPose ? vis.data() : nullptr;

    const float seatedTarget = options.bodyMode == BodyMode::Seated ? 1.0f : 0.0f;
    const float seatedStep = kPostureBlendPerSecond * dt;
    m_seated += std::clamp(seatedTarget - m_seated, -seatedStep, seatedStep);

    const float torsoNeed = visibilityNeeded(GatePart::Torso, kVisibilityOk);
    const bool torsoOk = V && V[PoseIndex::LeftShoulder] > torsoNeed && V[PoseIndex::RightShoulder] > torsoNeed;
    updateHipsSeen(V, options, dt);
    solveTorso(M, V, options, dt);
    solveLean(frame, options, dt);
    solveShoulders(M, V, options, dt); // before the arms, which hang from the collarbones
    solveArms(frame, M, V, options, dt);
    solveHands(frame, M, V, options, dt);
    solveLegs(M, V, options, dt);
    solveHead(frame, options, dt);
    solveRoot(frame, M, torsoOk, options);

    for (int i = 0; i < kBoneCount; ++i) {
        auto &st = m_bones[static_cast<size_t>(i)];
        st.target = m_rig.localRotation(static_cast<Bone>(i));
        m_rig.setLocalRotation(static_cast<Bone>(i), st.current);
    }
    m_rig.setHipsPosition(m_hipsCurrent);
}

void AvatarSolver::updateHipsSeen(const float *vis, const SolverOptions &options, float dt)
{
    // Hips at the bottom edge of the image hover around the threshold: hysteresis keeps the torso and the
    // root from switching between "follows the hips" and "upright" every few frames, and the change itself
    // is eased.
    if (options.bodyMode != BodyMode::FullBody) {
        m_hipsSeen = false;
    } else if (vis) {
        const float need = m_hipsSeen ? kVisibilityOk * kStayTrackedFraction : kVisibilityOk;
        m_hipsSeen = vis[PoseIndex::LeftHip] > need && vis[PoseIndex::RightHip] > need;
    }
    const float step = kHipsBlendPerSecond * dt;
    m_hipsWeight += std::clamp((m_hipsSeen ? 1.0f : 0.0f) - m_hipsWeight, -step, step);
}

void AvatarSolver::solveTorso(const QVector3D *m, const float *vis, const SolverOptions &options, float dt)
{
    const float need = visibilityNeeded(GatePart::Torso, kVisibilityOk);
    const bool ok = vis && vis[PoseIndex::LeftShoulder] > need && vis[PoseIndex::RightShoulder] > need;
    // Seated: the torso is not tracked. Hips, spine and chest stay upright on the chair, so landmark
    // noise (and MediaPipe's guesses for the hidden hips) never shakes the whole upper body. Only the
    // shoulders move (solveShoulders). The weight follows the standing <-> seated transition.
    const float w = gate(GatePart::Torso).update(ok, dt) * (1.0f - m_seated);
    if (!ok) {
        for (Bone b : {Bone::Hips, Bone::Spine, Bone::Chest})
            set(b, std::nullopt, w);
        return;
    }
    const QVector3D shoulders = mid(m[PoseIndex::LeftShoulder], m[PoseIndex::RightShoulder]);
    const QVector3D hips = mid(m[PoseIndex::LeftHip], m[PoseIndex::RightHip]);
    const QVector3D up = kUp * (1.0f - m_hipsWeight) + (shoulders - hips).normalized() * m_hipsWeight;
    const QQuaternion chest = basisQuat(m[PoseIndex::LeftShoulder] - m[PoseIndex::RightShoulder], up) * m_restChestBasisInv;
    const QQuaternion hipsRot = QQuaternion::slerp(
        QQuaternion(), basisQuat(m[PoseIndex::LeftHip] - m[PoseIndex::RightHip], up) * m_restHipsBasisInv, m_hipsWeight);
    set(Bone::Hips, fromWorldDelta(Bone::Hips, hipsRot), w);
    set(Bone::Spine, fromWorldDelta(Bone::Spine, QQuaternion::slerp(hipsRot, chest, 0.5f)), w);
    set(Bone::Chest, fromWorldDelta(Bone::Chest, chest), w);
}

void AvatarSolver::solveLean(const TrackingFrame *frame, const SolverOptions &options, float dt)
{
    // Seated only. The torso stays untracked (see solveTorso); the lean comes from the face's apparent
    // size instead, which is steady and does not need the hips, hidden below the desk.
    const bool seated = options.bodyMode == BodyMode::Seated;
    if (!seated) {
        m_leanRef.reset();
        m_leanRefSum = 0.0f;
        m_leanRefFrames = 0;
    }
    bool measured = false;
    if (seated && options.seatedLean && options.face && frame && frame->face && frame->width > 0) {
        const auto &pts = frame->face->points;
        // Distance between the outer eye corners in 3D (the mesh's z is in pixels too), so turning or
        // tilting the head does not change it; as a fraction of the image width.
        const float span = pts[33].distanceToPoint(pts[263]) / static_cast<float>(frame->width);
        if (span > kMinRatioDenominator) {
            const float distance = kCameraFocalPerWidth * kEyeCornerSpanMetres / span;
            if (!m_leanRef) {
                m_leanRefSum += distance;
                if (++m_leanRefFrames >= kLeanRefFrames)
                    m_leanRef = m_leanRefSum / static_cast<float>(m_leanRefFrames);
            }
            if (m_leanRef) {
                // Filtered in metres, before the dead zone: noise on either side of it averages out.
                const float closer = m_leanFilter.filter(*m_leanRef - distance, m_time);
                const float lean = std::copysign(std::max(0.0f, std::abs(closer) - kLeanDeadZoneMetres), closer);
                float deg = std::asin(std::clamp(lean / kLeanLeverMetres, -1.0f, 1.0f)) * 180.0f / std::numbers::pi_v<float>;
                deg = std::clamp(deg, -kMaxLeanBackDegrees, kMaxLeanForwardDegrees);
                m_leanDegrees.follow(deg, dt);
                measured = true;
            }
        }
    }
    if (!measured) // short face dropouts barely move it; a lost face eases the avatar upright
        m_leanDegrees.reset(m_leanDegrees.value() * std::exp(-kLeanReturnPerSecond * dt));

    // Lean about the hips: half in the spine, half in the chest (a gentle curve), on top of the pose
    // solveTorso set. Head, collarbones and tracked arms are solved after this in world terms, so they
    // keep where they are tracked; untracked arms are kept still in solveArms.
    const float deg = m_leanDegrees.value() * m_seated;
    m_leanQ = QQuaternion::fromAxisAndAngle(kLeft, deg);
    if (std::abs(deg) < 1.0e-4f)
        return;
    auto rotateWorld = [this](Bone b, const QQuaternion &q) {
        m_rig.setLocalRotation(b, parentWorld(b).inverted() * q * m_rig.worldRotation(b));
    };
    rotateWorld(Bone::Spine, QQuaternion::fromAxisAndAngle(kLeft, deg * kLeanSpineShare));
    rotateWorld(Bone::Chest, QQuaternion::fromAxisAndAngle(kLeft, deg * (1.0f - kLeanSpineShare)));
}

void AvatarSolver::resetShoulders()
{
    m_shoulderRef.reset();
    m_shoulderRefSum = {0.0f, 0.0f};
    m_shoulderRefFrames = 0;
    for (auto &f : m_shoulderFilter)
        f.reset();
    for (auto &shown : m_shoulderShown)
        shown.reset();
}

void AvatarSolver::solveShoulders(const QVector3D *m, const float *vis, const SolverOptions &options, float dt)
{
    // Seated only: the collarbones follow the person's shoulders while the torso stays still.
    // Each shoulder's height is measured against the ears (the head is the steadiest reference above
    // the desk) and compared with a reference averaged over the first second of seated tracking.
    // Each shoulder has a small dead zone, so landmark noise and nodding (which moves the ears, the
    // reference) leave the collarbones still.
    if (options.bodyMode != BodyMode::Seated)
        resetShoulders();
    const float torso = gateWeight(GatePart::Torso);
    const float need = visibilityNeeded(GatePart::Torso, kVisibilityOk);
    const bool ok = vis && options.bodyMode == BodyMode::Seated && vis[PoseIndex::LeftShoulder] > need
                    && vis[PoseIndex::RightShoulder] > need && vis[PoseIndex::LeftEar] > kVisibilityOk
                    && vis[PoseIndex::RightEar] > kVisibilityOk;
    const float w = torso * m_seated;
    std::array<std::optional<QQuaternion>, 2> local = {std::nullopt, std::nullopt};
    if (ok) {
        const float earY = mid(m[PoseIndex::LeftEar], m[PoseIndex::RightEar]).y();
        const std::array<float, 2> height = {m[PoseIndex::LeftShoulder].y() - earY, m[PoseIndex::RightShoulder].y() - earY};
        if (!m_shoulderRef) {
            m_shoulderRefSum[0] += height[0];
            m_shoulderRefSum[1] += height[1];
            if (++m_shoulderRefFrames >= kShoulderRefFrames)
                m_shoulderRef = std::array<float, 2>{m_shoulderRefSum[0] / static_cast<float>(m_shoulderRefFrames),
                                                     m_shoulderRefSum[1] / static_cast<float>(m_shoulderRefFrames)};
        }
        if (m_shoulderRef) {
            for (int s = 0; s < 2; ++s) {
                const auto i = static_cast<size_t>(s);
                const float moved = m_shoulderFilter[i].filter(height[i] - (*m_shoulderRef)[i], m_time);
                const float d = m_shoulderShown[i].follow(moved, dt);
                const float rise = std::copysign(std::max(0.0f, std::abs(d) - kShoulderDeadZoneMetres), d);
                float deg = std::atan2(rise, kShoulderLeverMetres) * 180.0f / std::numbers::pi_v<float>;
                deg = std::clamp(deg, -kMaxShoulderDropDegrees, kMaxShoulderRaiseDegrees);
                // Left collarbone points to +X, right to -X: raising turns them about +Z / -Z. They lean
                // with the chest.
                const QQuaternion world = m_leanQ * QQuaternion::fromAxisAndAngle(kForward, s == 0 ? deg : -deg);
                local[i] = fromWorldDelta(s == 0 ? Bone::LeftShoulder : Bone::RightShoulder, world);
            }
        }
    }
    set(Bone::LeftShoulder, local[0], w);
    set(Bone::RightShoulder, local[1], w);
}

void AvatarSolver::solveLimb(Bone upper, Bone lower, const QVector3D &root, const QVector3D &joint, const QVector3D &end,
                             float weight)
{
    const QVector3D u = joint - root;
    const QVector3D l = end - joint;
    const QVector3D pole = QVector3D::crossProduct(u, l);
    const float bendSine = pole.length() / (u.length() * l.length() + 1.0e-9f);
    const float poleWeight = smoothstep(kPoleBendStart, kPoleBendFull, bendSine);
    set(upper, aim(upper, u, pole, poleWeight), weight);
    set(lower, aim(lower, l), weight);
}

bool AvatarSolver::armsTracked(const SolverOptions &options)
{
    return options.bodyMode == BodyMode::FullBody || (options.seatedHands && options.hands);
}

void AvatarSolver::solveArms(const TrackingFrame *frame, const QVector3D *m, const float *vis, const SolverOptions &options,
                             float dt)
{
    const bool seated = options.bodyMode == BodyMode::Seated;
    const bool armsWanted = armsTracked(options);
    const float minElbowVisibility = seated ? kSeatedLimbVisibility : kVisibilityOk;
    for (int s = 0; s < 2; ++s) {
        const SideBones &sb = kSides[s];
        // Untracked arms hang at the sides when standing and rest on the lap when seated.
        state(sb.upperArm).fallback = QQuaternion::slerp(m_standUpperArm[static_cast<size_t>(s)], m_lapUpperArm[static_cast<size_t>(s)], m_seated);
        state(sb.lowerArm).fallback = QQuaternion::slerp(m_standLowerArm[static_cast<size_t>(s)], m_lapLowerArm[static_cast<size_t>(s)], m_seated);
        // Resting on the lap, an untracked arm keeps its direction when the upper body leans and when the
        // collarbone moves: seated collarbones are tracked, and a jumpy shoulder (loose clothing) would
        // otherwise swing the whole arm.
        const QQuaternion chest = parentWorld(s == 0 ? Bone::LeftShoulder : Bone::RightShoulder);
        state(sb.upperArm).fallback = parentWorld(sb.upperArm).inverted() * m_leanQ.inverted() * chest * state(sb.upperArm).fallback;
        // Seated: a hand the hand model is tracking is certainly in view, so the pose's (less sure) wrist
        // estimate is good enough to aim the forearm at it.
        const BodySide person = (s == 0) != options.mirror ? BodySide::Left : BodySide::Right;
        const bool handTracked = seated && options.hands && frame
                                 && (person == BodySide::Left ? frame->leftHand : frame->rightHand).has_value();
        const float minWristVisibility = handTracked ? kSeatedLimbVisibility : kVisibilityOk;
        const bool ok = armsWanted && vis && vis[sb.shoulder] > visibilityNeeded(sb.arm, kVisibilityOk)
                        && vis[sb.elbow] > visibilityNeeded(sb.arm, minElbowVisibility)
                        && vis[sb.wrist] > visibilityNeeded(sb.arm, minWristVisibility);
        const float w = gate(sb.arm).update(ok, dt);
        // A brief dip in visibility while the arm is still engaged (within the gate's hold time) keeps
        // following the pose's estimate: freezing for that frame and then jumping reads as a flick.
        const bool coast = armsWanted && !ok && vis && gate(sb.arm).active();
        if (!ok && !coast) {
            set(sb.upperArm, std::nullopt, w);
            set(sb.lowerArm, std::nullopt, w);
            continue;
        }
        solveLimb(sb.upperArm, sb.lowerArm, m[sb.shoulder], m[sb.elbow], m[sb.wrist], w);
    }
}

void AvatarSolver::solveHands(const TrackingFrame *frame, const QVector3D *m, const float *vis, const SolverOptions &options, float dt)
{
    const bool mirror = options.mirror;
    const bool handsWanted = armsTracked(options);
    for (int s = 0; s < 2; ++s) {
        const SideBones &sb = kSides[s];
        // Avatar side s is driven by the person's same side, or the opposite one in mirror mode.
        const BodySide person = (s == 0) != mirror ? BodySide::Left : BodySide::Right;
        const std::optional<HandResult> *src = nullptr;
        if (options.hands && handsWanted && frame)
            src = person == BodySide::Left ? &frame->leftHand : &frame->rightHand;
        PointFilter &filt = m_handFilters[static_cast<size_t>(s)];

        std::array<QVector3D, kHandLandmarkCount> h{};
        const bool hasHand = src && src->has_value();
        // A hand that vanished only a moment ago (a missed frame) keeps its last pose and filter state.
        const bool briefDropout = handsWanted && !hasHand && m_handSource[static_cast<size_t>(s)] == person
                                  && m_time - m_handSeen[static_cast<size_t>(s)] < kHandHoldSeconds;
        if (hasHand) {
            if (m_handSource[static_cast<size_t>(s)] != person)
                filt.reset();
            m_handSource[static_cast<size_t>(s)] = person;
            m_handSeen[static_cast<size_t>(s)] = m_time;
            for (int i = 0; i < kHandLandmarkCount; ++i)
                h[static_cast<size_t>(i)] = toCanonical(filt.filter(i, (*src)->world[static_cast<size_t>(i)], m_time), mirror);
        } else if (!briefDropout) {
            filt.reset();
            m_handSource[static_cast<size_t>(s)].reset();
        }

        const float handNeed = visibilityNeeded(sb.handGate, kVisibilityOk);
        const bool poseHandOk = handsWanted && vis && vis[sb.wrist] > handNeed && vis[sb.index] > handNeed
                                && vis[sb.pinky] > handNeed;
        const float wh = gate(sb.handGate).update(hasHand || briefDropout || poseHandOk, dt);
        std::optional<QQuaternion> local = std::nullopt; // nullopt keeps the last solved rotation
        if (hasHand)
            local = alignBasis(sb.hand, h[9] - h[0], h[5] - h[17]);
        else if (poseHandOk && !briefDropout)
            local = alignBasis(sb.hand, mid(m[sb.index], m[sb.pinky]) - m[sb.wrist], m[sb.index] - m[sb.pinky]);
        set(sb.hand, local, wh);

        const float wf = gate(sb.fingers).update(hasHand || briefDropout, dt);
        for (const auto &f : kFingers) {
            const int first = boneIndex(f.leftFirst) + (s == 0 ? 0 : kLeftToRightFinger);
            for (int k = 0; k < 3; ++k) {
                const Bone b = static_cast<Bone>(first + k);
                std::optional<QQuaternion> l = std::nullopt;
                if (hasHand)
                    l = aim(b, h[static_cast<size_t>(f.landmarks[static_cast<size_t>(k + 1)])] - h[static_cast<size_t>(f.landmarks[static_cast<size_t>(k)])]);
                set(b, l, wf);
            }
        }
    }
}

void AvatarSolver::solveLegs(const QVector3D *m, const float *vis, const SolverOptions &options, float dt)
{
    // Untracked legs hold a pose in world space instead of inheriting the hips' lean or twist, so the feet
    // stay under the body and on the floor: straight down when standing, thighs forward when seated.
    const QQuaternion seatedThigh = QQuaternion::fromAxisAndAngle(kLeft, -kSeatedHipDegrees * m_seated);
    const QQuaternion seatedKnee = QQuaternion::fromAxisAndAngle(kLeft, kSeatedKneeDegrees * m_seated);
    for (const auto &sb : kSides) {
        const float legNeed = visibilityNeeded(sb.leg, kLegVisibilityOk);
        const bool ok = options.legs && options.bodyMode == BodyMode::FullBody && vis && vis[sb.hip] > legNeed
                        && vis[sb.knee] > legNeed && vis[sb.ankle] > legNeed;
        const float w = gate(sb.leg).update(ok, dt);
        state(sb.upperLeg).fallback = parentWorld(sb.upperLeg).inverted() * seatedThigh;
        state(sb.lowerLeg).fallback = seatedKnee;
        if (!ok) {
            for (Bone b : {sb.upperLeg, sb.lowerLeg, sb.foot})
                set(b, std::nullopt, w);
            continue;
        }
        solveLimb(sb.upperLeg, sb.lowerLeg, m[sb.hip], m[sb.knee], m[sb.ankle], w);
        const bool footOk = vis[sb.footIndex] > kVisibilityOk;
        set(sb.foot, footOk ? aim(sb.foot, m[sb.footIndex] - m[sb.ankle]) : std::nullopt, w);
    }
}

void AvatarSolver::solveHead(const TrackingFrame *frame, const SolverOptions &options, float dt)
{
    const bool mirror = options.mirror;
    const bool ok = options.face && frame && frame->face;
    // A face missed for a few frames keeps its last pose, expression and filter state.
    const bool briefDropout = !ok && options.face && m_time - m_faceSeen < kFaceHoldSeconds;
    const float w = gate(GatePart::Head).update(ok || briefDropout, dt);
    if (!ok) {
        set(Bone::Neck, std::nullopt, w);
        set(Bone::Head, std::nullopt, w);
        if (briefDropout)
            return;
        // Forget the last head pose so calibrate() never uses a stale one and a new face starts fresh.
        m_headQ.reset();
        for (auto &f : m_headFilter)
            f.reset();
        for (auto &f : m_headOffsetFilter)
            f.reset();
        m_headOffset.reset();
        for (auto &f : m_browFilter)
            f.reset();
        m_browLevel = {0.0f, 0.0f};
        for (auto &f : m_blendFilter)
            f.reset();
        m_eyes.faceLost();
        m_gazeTracked = false;
        if (w < kGateOffWeight)
            m_exprTarget = {};
        return;
    }
    m_faceSeen = m_time;
    const auto &pts = frame->face->points;
    auto p = [&](int i) { return toCanonical(pts[static_cast<size_t>(i)], mirror); };
    // Face mesh: 33 = subject's right eye outer corner, 263 = left; 10 = forehead, 152 = chin.
    const QVector3D left = mirror ? p(33) - p(263) : p(263) - p(33);
    QQuaternion q = basisQuat(left, p(10) - p(152));

    if (m_headQ && QQuaternion::dotProduct(*m_headQ, q) < 0.0f)
        q = -q;
    const float c[4] = {m_headFilter[0].filter(q.scalar(), m_time), m_headFilter[1].filter(q.x(), m_time),
                        m_headFilter[2].filter(q.y(), m_time), m_headFilter[3].filter(q.z(), m_time)};
    q = QQuaternion(c[0], c[1], c[2], c[3]).normalized();
    m_headQ = q;
    solveHeadOffset(*frame, q, options);
    const QQuaternion head = q * m_headNeutral.inverted();
    set(Bone::Neck, fromWorldDelta(Bone::Neck, QQuaternion::slerp(parentWorld(Bone::Neck), head, 0.5f)), w);
    set(Bone::Head, fromWorldDelta(Bone::Head, head), w);

    // Expressions from mesh geometry (ratios are rotation/scale invariant).
    auto dist = [&](int a, int b) { return pts[static_cast<size_t>(a)].distanceToPoint(pts[static_cast<size_t>(b)]); };
    m_eyes.setGlasses(options.glasses);
    auto [blinkSubjectR, blinkSubjectL] = m_eyes.closure(pts, dt);
    // Similar eyes blink together; clearly different ones (a wink) stay independent. Together they shut
    // when either is shut, while a half-closed reading of only one eye (usually noise) counts for less.
    // Behind glasses one eye is misread more often, so a wink has to be clearer.
    if (std::abs(blinkSubjectL - blinkSubjectR) < (options.glasses ? kBlinkLinkThresholdGlasses : kBlinkLinkThreshold)) {
        const float most = std::max(blinkSubjectL, blinkSubjectR);
        blinkSubjectL = blinkSubjectR = lerp(0.5f * (blinkSubjectL + blinkSubjectR), most, most * most);
    }
    const float mouthOpen = dist(13, 14) / std::max(dist(61, 291), kMinRatioDenominator);
    const float mouthWidth = dist(61, 291) / std::max(dist(234, 454), kMinRatioDenominator);
    Expressions e;
    e.blinkLeft = mirror ? blinkSubjectR : blinkSubjectL;
    e.blinkRight = mirror ? blinkSubjectL : blinkSubjectR;
    e.ou = remap(kPuckerWidth - mouthWidth, 0.0f, kPuckerRange);
    e.oh = remap(mouthOpen, kOhOpenMin, kMouthOpenMax) * remap(kOhWidth - mouthWidth, 0.0f, kOhWidthRange);
    e.aa = remap(mouthOpen, kMouthOpenMin, kMouthOpenMax) * (1.0f - kRoundedMouthDampsAa * std::max(e.ou, e.oh));
    e.happy = options.happy ? remap(mouthWidth, kSmileWidthMin, kSmileWidthMax) : 0.0f;
    if (frame->face->blendshapes)
        solveBlendshapes(*frame->face->blendshapes, options, e);
    // Eye gaze: held through blinks (the closed lids hide the irises).
    const auto gaze = options.eyes ? m_eyes.gaze(pts, dt, m_time) : std::nullopt;
    m_gazeTracked = gaze.has_value();
    if (!options.eyes)
        m_eyes.resetGaze();
    if (gaze) {
        e.lookYaw = mirror ? -gaze->x() : gaze->x();
        e.lookPitch = gaze->y();
    }
    if (options.eyebrows) {
        const auto level = solveBrows(pts, std::max(blinkSubjectL, blinkSubjectR) > kBrowHoldBlink, dt);
        // The happy and sad expressions have their own eyebrow shapes; tracked eyebrows give way to them.
        const float scale = std::clamp(options.eyebrowStrength, 0.0f, kMaxBrowStrength) * (1.0f - std::max(e.happy, e.sad));
        auto up = [&](int s) { return std::min(1.0f, remap(level[static_cast<size_t>(s)], kBrowUpStart, kBrowUpFull) * scale); };
        auto down = [&](int s) { return std::min(1.0f, remap(-level[static_cast<size_t>(s)], kBrowDownStart, kBrowDownFull) * scale); };
        const int avatarLeft = mirror ? 0 : 1; // subject side shown on the avatar's left
        e.browUpLeft = up(avatarLeft);
        e.browUpRight = up(1 - avatarLeft);
        e.browDownLeft = down(avatarLeft);
        e.browDownRight = down(1 - avatarLeft);
    }
    m_exprTarget = e;
}

void AvatarSolver::solveHeadOffset(const TrackingFrame &frame, const QQuaternion &headRotation, const SolverOptions &options)
{
    const auto &pts = frame.face->points;
    const float span = pts[33].distanceToPoint(pts[263]);
    if (frame.width <= 0 || span / static_cast<float>(frame.width) <= kMinRatioDenominator)
        return;
    const float metresPerPixel = kEyeCornerSpanMetres / span; // at the face's distance
    const QVector3D centre(static_cast<float>(frame.width) * 0.5f, static_cast<float>(frame.height) * 0.5f, 0.0f);
    QVector3D eyes = toCanonical((pts[33] + pts[263]) * 0.5f - centre, options.mirror) * metresPerPixel;
    eyes.setZ(-kCameraFocalPerWidth * static_cast<float>(frame.width) * metresPerPixel);
    const QVector3D place = eyes + headRotation.rotatedVector(kHeadPivot);
    if (!m_headRef) {
        m_headRefSum += place;
        if (++m_headRefFrames < kHeadRefFrames)
            return;
        m_headRef = m_headRefSum / static_cast<float>(m_headRefFrames);
    }
    const QVector3D moved = place - *m_headRef;
    m_headOffset = QVector3D(m_headOffsetFilter[0].filter(moved.x(), m_time), m_headOffsetFilter[1].filter(moved.y(), m_time),
                             m_headOffsetFilter[2].filter(moved.z(), m_time));
}

void AvatarSolver::solveRoot(const TrackingFrame *frame, const QVector3D *m, bool torsoOk, const SolverOptions &options)
{
    if (!options.moveRoot)
        m_rootSideways = m_rootVertical = 0.0f;
    if (options.moveRoot && frame && frame->pose && torsoOk) {
        const auto &img = frame->pose->image;
        const float W = static_cast<float>(std::max(frame->width, 1));
        const float H = static_cast<float>(std::max(frame->height, 1));
        // Seated mode always follows the shoulders: the hips are hidden or guessed.
        const int a = m_hipsSeen ? PoseIndex::LeftHip : PoseIndex::LeftShoulder;
        const int b = m_hipsSeen ? PoseIndex::RightHip : PoseIndex::RightShoulder;
        const float cx = (img[static_cast<size_t>(a)].x + img[static_cast<size_t>(b)].x) * 0.5f * W;
        const float cy = (img[static_cast<size_t>(a)].y + img[static_cast<size_t>(b)].y) * 0.5f * H;
        const auto &ls = img[PoseIndex::LeftShoulder];
        const auto &rs = img[PoseIndex::RightShoulder];
        const float shoulderPx = std::hypot((ls.x - rs.x) * W, (ls.y - rs.y) * H);
        const float metresPerPx = m[PoseIndex::LeftShoulder].distanceToPoint(m[PoseIndex::RightShoulder]) / std::max(shoulderPx, 1.0f);
        const float side = options.mirror ? -1.0f : 1.0f;
        if (!m_rootRef) {
            m_rootRef = RootRef{cx, cy, a};
            for (auto &f : m_rootFilter)
                f.reset();
        } else if (m_rootRef->anchor != a && metresPerPx > 0.0f) {
            // Hips came into view or left it: measure from the other anchor, but stay where the avatar is.
            m_rootRef = RootRef{cx - side * m_rootSideways / metresPerPx, cy + m_rootVertical / metresPerPx, a};
        }
        const float dx = std::clamp((cx - m_rootRef->cx) * metresPerPx * side, -kMaxRootSideways, kMaxRootSideways);
        const float dy = std::clamp(-(cy - m_rootRef->cy) * metresPerPx, -kMaxRootVertical, kMaxRootVertical);
        m_rootSideways = m_rootFilter[0].filter(dx, m_time);
        m_rootVertical = m_rootFilter[1].filter(dy, m_time);
    }
    // Lost: stays for a moment, then eases back to the centre with the torso. Seated: the avatar sits still
    // on its chair instead of swaying with the shoulders.
    const float shown = gateWeight(GatePart::Torso) * (1.0f - m_seated);
    const float dx = m_rootSideways * shown;
    const float dy = m_rootVertical * shown;
    QVector3D target = m_restHips + kLeft * dx;
    if (options.ground) {
        // Feet stay planted: the hips' height comes only from the solved legs (crouching lowers the
        // body), never from where the person sits in the camera image, which would make it float.
        m_rig.setHipsPosition(target);
        const float minY = std::min({m_rig.worldPosition(Bone::LeftFoot).y(), m_rig.worldPosition(Bone::RightFoot).y(),
                                     m_rig.worldPosition(Bone::LeftToes).y(), m_rig.worldPosition(Bone::RightToes).y()});
        target += kUp * (m_restFootMin - minY);
    } else {
        target += kUp * dy;
    }
    m_hipsTarget = target;
}

void AvatarSolver::solveBlendshapes(const std::array<float, kFaceBlendshapeCount> &scores, const SolverOptions &options,
                                    Expressions &e)
{
    if (!m_blendRef) {
        for (size_t i = 0; i < scores.size(); ++i)
            m_blendRefSum[i] += scores[i];
        if (++m_blendRefFrames >= kBlendRefFrames) {
            std::array<float, kFaceBlendshapeCount> ref{};
            for (size_t i = 0; i < ref.size(); ++i)
                ref[i] = std::min(kBlendRefMax, m_blendRefSum[i] / static_cast<float>(m_blendRefFrames));
            m_blendRef = ref;
        }
    }
    // Filtered score above the relaxed face's, rescaled to 0..1. While the relaxed face is still being
    // measured, the raw scores are used.
    std::array<float, kFaceBlendshapeCount> s{};
    for (size_t i = 0; i < s.size(); ++i) {
        const float v = m_blendFilter[i].filter(scores[i], m_time);
        const float ref = m_blendRef ? (*m_blendRef)[i] : 0.0f;
        s[i] = std::clamp((v - ref) / (1.0f - ref), 0.0f, 1.0f);
    }
    auto both = [&](int left, int right) { return 0.5f * (s[static_cast<size_t>(left)] + s[static_cast<size_t>(right)]); };
    auto at = [&](int i) { return s[static_cast<size_t>(i)]; };

    const float strength = std::clamp(options.expressionStrength, kMinExpressionStrength, kMaxExpressionStrength);
    const float smile = both(FaceBlend::MouthSmileLeft, FaceBlend::MouthSmileRight);
    e.happy = options.happy ? remap(smile * strength - kTalkingHappyMargin * m_talking, kHappyStart, kHappyFull) : 0.0f;
    const float frown = both(FaceBlend::MouthFrownLeft, FaceBlend::MouthFrownRight);
    const float sadness = (frown + kSadInnerBrowShare * at(FaceBlend::BrowInnerUp)) * strength;
    e.sad = options.sad ? remap(sadness - kTalkingSadMargin * m_talking, kSadStart, kSadFull) * (1.0f - remap(smile, kHappyStart, kHappyFull)) : 0.0f;

    const float jaw = at(FaceBlend::JawOpen);
    const float funnel = remap(at(FaceBlend::MouthFunnel), kFunnelStart, kFunnelFull);
    const float pucker = remap(at(FaceBlend::MouthPucker), kPuckerStart, kPuckerFull);
    const float stretch = remap(both(FaceBlend::MouthStretchLeft, FaceBlend::MouthStretchRight), kStretchStart, kStretchFull);
    const float round = std::max(funnel, pucker);
    e.oh = funnel * remap(jaw, kOhJawStart, kOhJawFull);
    e.ou = pucker * (1.0f - remap(jaw, kPuckerJawCloseStart, kPuckerJawCloseFull)) * (1.0f - funnel * 0.5f);
    e.ee = stretch * remap(jaw, kEeJawStart, kEeJawFull) * (1.0f - round);
    e.aa = remap(jaw, kJawOpenStart, kJawOpenFull) * (1.0f - kRoundedMouthDampsAa * std::max({e.ou, e.oh, e.ee}));
    e.ih = 0.0f; // the camera cannot tell I from E; the voice can (lip sync)
}

std::array<float, 2> AvatarSolver::solveBrows(const std::array<QVector3D, kFaceLandmarkCount> &pts, bool eyesClosed, float dt)
{
    auto at = [&](int i) { return pts[static_cast<size_t>(i)]; };
    const float eyeSpacing = std::max(at(33).distanceToPoint(at(263)), kMinRatioDenominator);
    // Eye line through the four corners; "up" is the forehead-chin direction made square to it. Image y
    // points down, so up is negated below to make raised eyebrows positive.
    const QVector3D centre = (at(33) + at(133) + at(362) + at(263)) * 0.25f;
    const QVector3D axis = (at(263) + at(362) - at(33) - at(133)).normalized();
    QVector3D faceUp = at(10) - at(152);
    faceUp = (faceUp - axis * QVector3D::dotProduct(faceUp, axis)).normalized();
    auto height = [&](const std::array<int, 10> &brow) {
        float sum = 0.0f;
        for (int i : brow)
            sum += QVector3D::dotProduct(at(i) - centre, faceUp);
        return sum / static_cast<float>(brow.size()) / eyeSpacing;
    };
    const std::array<float, 2> h = {height(kRightBrowPoints), height(kLeftBrowPoints)};
    // Closing the eyes pulls the eyebrows down a little and the eyelid points with them: hold the last
    // value (and the resting height) until the eyes open again.
    if (eyesClosed)
        return m_browLevel;
    if (!m_browRef) {
        for (size_t s = 0; s < 2; ++s)
            m_browRefSum[s] += h[s];
        if (++m_browRefFrames >= kBrowRefFrames)
            m_browRef = std::array<float, 2>{m_browRefSum[0] / static_cast<float>(m_browRefFrames),
                                             m_browRefSum[1] / static_cast<float>(m_browRefFrames)};
        return m_browLevel;
    }
    for (size_t s = 0; s < 2; ++s) {
        float &ref = (*m_browRef)[s];
        const float deviation = h[s] / std::max(ref, kMinRatioDenominator) - 1.0f;
        const float follow = std::abs(deviation) < kBrowSettledDeviation ? kBrowRefFollowSeconds : kBrowRefFollowSlowSeconds;
        ref += (h[s] - ref) * std::min(1.0f, dt / follow);
        m_browLevel[s] = m_browFilter[s].filter(deviation, m_time);
    }
    // Nearly equal eyebrows move together (halves the noise); clearly different ones stay independent.
    if (std::abs(m_browLevel[0] - m_browLevel[1]) < kBrowLinkThreshold)
        m_browLevel[0] = m_browLevel[1] = 0.5f * (m_browLevel[0] + m_browLevel[1]);
    return m_browLevel;
}

Expressions AvatarSolver::mouthWithVoice(const Expressions &camera) const
{
    if (!m_voice || !m_voice->speaking)
        return camera;
    // Speaking: the voice picks the vowel; the mouth opens as far as the louder of voice and camera,
    // so it moves with your words even when the camera misses the mouth (turned head, hand in front).
    Expressions e = camera;
    const float cameraOpen = std::max({camera.aa, camera.ih, camera.ou, camera.ee, camera.oh});
    const float open = std::max(m_voice->level, cameraOpen);
    std::array<float, VowelCount> share = m_voice->vowels;
    if (std::accumulate(share.begin(), share.end(), 0.0f) <= 0.0f)
        share = {1.0f, 0.0f, 0.0f, 0.0f, 0.0f}; // no vowel measured yet: plain open mouth
    e.aa = open * share[VowelA];
    e.ih = open * share[VowelI];
    e.ou = open * share[VowelU];
    e.ee = open * share[VowelE];
    e.oh = open * share[VowelO];
    return e;
}

void AvatarSolver::tick(float dt)
{
    dt = std::clamp(dt, 0.0f, 0.25f);
    // Two easing stages in a row: targets arrive at the camera's rate, and a single stage would start and
    // stop with every one of them (30 fps judder at 60 fps). The second makes the speed continuous as well.
    const float a = 1.0f - std::exp(-dt * m_rotFollow);
    for (int i = 0; i < kBoneCount; ++i) {
        auto &st = m_bones[static_cast<size_t>(i)];
        st.eased = QQuaternion::slerp(st.eased, st.target, a);
        st.current = QQuaternion::slerp(st.current, st.eased, a);
        m_rig.setLocalRotation(static_cast<Bone>(i), st.current);
    }
    m_hipsEased += (m_hipsTarget - m_hipsEased) * a;
    m_hipsCurrent += (m_hipsEased - m_hipsCurrent) * a;
    m_rig.setHipsPosition(m_hipsCurrent);
    applyShoulderPosture();

    const bool speaking = m_voice && m_voice->speaking;
    m_talking = std::clamp(m_talking + dt * (speaking ? kTalkingInPerSecond : -kTalkingOutPerSecond), 0.0f, 1.0f);
    const Expressions target = mouthWithVoice(m_exprTarget);
    const float ea = 1.0f - std::exp(-dt * kExpressionFollow);
    auto ease = [ea](float &cur, float value) { cur += (value - cur) * ea; };
    ease(m_exprCurrent.blinkLeft, target.blinkLeft);
    ease(m_exprCurrent.blinkRight, target.blinkRight);
    ease(m_exprCurrent.aa, target.aa);
    ease(m_exprCurrent.ih, target.ih);
    ease(m_exprCurrent.ou, target.ou);
    ease(m_exprCurrent.ee, target.ee);
    ease(m_exprCurrent.oh, target.oh);
    ease(m_exprCurrent.happy, target.happy);
    ease(m_exprCurrent.sad, target.sad);
    // Tracked gaze: eyes move quickly; the blend with the idle eye motion fades in and out.
    const float ga = 1.0f - std::exp(-dt * kGazeFollow);
    m_exprCurrent.lookYaw += (target.lookYaw - m_exprCurrent.lookYaw) * ga;
    m_exprCurrent.lookPitch += (target.lookPitch - m_exprCurrent.lookPitch) * ga;
    const float gazeStep = kGazeBlendPerSecond * dt;
    m_gazeWeight = std::clamp(m_gazeWeight + (m_gazeTracked ? gazeStep : -gazeStep), 0.0f, 1.0f);
    ease(m_exprCurrent.browUpLeft, target.browUpLeft);
    ease(m_exprCurrent.browUpRight, target.browUpRight);
    ease(m_exprCurrent.browDownLeft, target.browDownLeft);
    ease(m_exprCurrent.browDownRight, target.browDownRight);
    applyIdle(dt);
}

void AvatarSolver::applyShoulderPosture()
{
    // Like the idle layer, this goes on the rig after easing and is rebuilt every tick from the eased
    // pose, so it never feeds back into tracking.
    const Bone shoulders[2] = {Bone::LeftShoulder, Bone::RightShoulder};
    const Bone arms[2] = {Bone::LeftUpperArm, Bone::RightUpperArm};
    for (int s = 0; s < 2; ++s) {
        // Rest pose is a T-pose: the left arm points to +X, the right to -X.
        const QVector3D dir = m_rig.worldRotation(arms[s]).rotatedVector(s == 0 ? kLeft : -kLeft);
        const float elevation = std::acos(std::clamp(-dir.y(), -1.0f, 1.0f)) * 180.0f / std::numbers::pi_v<float>;
        const float lift = std::min(kShoulderMaxLiftDegrees,
                                    kShoulderRestLiftDegrees + kShoulderRhythm * std::max(0.0f, elevation - kShoulderRhythmStartDegrees));
        const QQuaternion armParent = parentWorld(arms[s]);
        m_rig.setLocalRotation(shoulders[s], m_rig.localRotation(shoulders[s]) * QQuaternion::fromAxisAndAngle(kForward, s == 0 ? lift : -lift));
        m_rig.setLocalRotation(arms[s], parentWorld(arms[s]).inverted() * armParent * m_rig.localRotation(arms[s]));
    }
}

void AvatarSolver::applyIdle(float dt)
{
    // The rig now holds the tracked pose; the idle layer goes on top of it and into m_exprOut only.
    // solve() starts again from the tracked targets, so none of this feeds back into tracking.
    IdleInputs in;
    in.faceWeight = gateWeight(GatePart::Head);
    in.headWorld = m_rig.worldRotation(Bone::Head);
    in.speaking = m_voice && m_voice->speaking;
    m_idle.update(dt, in, m_idleOptions);
    const IdleOutput &o = m_idle.output();

    m_exprOut = m_exprCurrent;
    // Automatic blinks only add to the tracked ones: a real blink is never hidden.
    m_exprOut.blinkLeft = std::max(m_exprOut.blinkLeft, o.blink);
    m_exprOut.blinkRight = std::max(m_exprOut.blinkRight, o.blink);
    // Tracked gaze replaces the idle eye motion (random movements, eye contact) while the eyes are tracked.
    m_exprOut.lookYaw = o.eyeYaw + (m_exprCurrent.lookYaw - o.eyeYaw) * m_gazeWeight;
    m_exprOut.lookPitch = o.eyePitch + (m_exprCurrent.lookPitch - o.eyePitch) * m_gazeWeight;
    if (m_idleOptions.eyeMotion || m_idleOptions.lookAtViewer)
        m_exprOut.lookPitch -= kEyeDownWhenClosedDegrees * remap(std::max(m_exprOut.blinkLeft, m_exprOut.blinkRight), kEyeDownStart, 1.0f);

    // Head drift while the face is not tracked, split evenly over neck and head.
    const QQuaternion half = QQuaternion::slerp(QQuaternion(), o.head, 0.5f);
    for (Bone b : {Bone::Neck, Bone::Head})
        m_rig.setLocalRotation(b, m_rig.localRotation(b) * half);

    // Breathing: on the in-breath the chest lifts and opens (spine and chest lean back a little) and the
    // shoulders rise a little; clearly on a deep breath. The neck and upper arms take the opposite rotation, so the head keeps looking where it
    // looked and the arms keep their direction (tracked or resting): they only ride along with the chest.
    if (o.breath > 0.0f) {
        const QQuaternion neckParent = parentWorld(Bone::Neck);
        const QQuaternion armParent[2] = {parentWorld(Bone::LeftUpperArm), parentWorld(Bone::RightUpperArm)};
        m_rig.setLocalRotation(Bone::Spine, m_rig.localRotation(Bone::Spine) * QQuaternion::fromAxisAndAngle(kLeft, -kBreathSpineDegrees * o.breath));
        m_rig.setLocalRotation(Bone::Chest, m_rig.localRotation(Bone::Chest) * QQuaternion::fromAxisAndAngle(kLeft, -kBreathChestDegrees * o.breath));
        const float deep = std::clamp((o.breath - kBreathNormalDepth) / (kBreathDeepDepth - kBreathNormalDepth), 0.0f, 1.0f);
        const float rise = kBreathShoulderDegrees * o.breath + kBreathDeepShoulderDegrees * deep;
        m_rig.setLocalRotation(Bone::LeftShoulder, m_rig.localRotation(Bone::LeftShoulder) * QQuaternion::fromAxisAndAngle(kForward, rise));
        m_rig.setLocalRotation(Bone::RightShoulder, m_rig.localRotation(Bone::RightShoulder) * QQuaternion::fromAxisAndAngle(kForward, -rise));
        m_rig.setLocalRotation(Bone::Neck, parentWorld(Bone::Neck).inverted() * neckParent * m_rig.localRotation(Bone::Neck));
        const Bone arms[2] = {Bone::LeftUpperArm, Bone::RightUpperArm};
        for (int s = 0; s < 2; ++s)
            m_rig.setLocalRotation(arms[s], parentWorld(arms[s]).inverted() * armParent[s] * m_rig.localRotation(arms[s]));
    }
}
