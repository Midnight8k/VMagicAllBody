#include "app/SelfTest.h"

#include "app/Language.h"

#include "avatar/AvatarRenderer.h"
#include "avatar/VrmAvatar.h"
#include "audio/MicrophoneInput.h"
#include "audio/VoiceAnalyzer.h"
#include "solver/AvatarSolver.h"
#include "solver/HumanoidRig.h"
#include "tracking/TrackingPipeline.h"

#include <QAudioDevice>
#include <QCamera>
#include <QFile>
#include <QElapsedTimer>
#include <QOffscreenSurface>
#include <QTranslator>
#include <QOpenGLContext>
#include <QOpenGLExtraFunctions>
#include <QOpenGLFramebufferObject>
#include <QCameraDevice>
#include <QEventLoop>
#include <QImage>
#include <QMediaCaptureSession>
#include <QMediaDevices>
#include <QTimer>
#include <QVideoFrame>
#include <QVideoFrameFormat>
#include <QVideoSink>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

#include <cmath>
#include <functional>
#include <map>
#include <memory>
#include <numbers>
#include <random>
#include <vector>

namespace {

using Positions = std::map<Bone, QVector3D>; // canonical positions relative to the hip centre

const std::map<int, Bone> kPoseBones = {
    {11, Bone::LeftUpperArm}, {12, Bone::RightUpperArm}, {13, Bone::LeftLowerArm}, {14, Bone::RightLowerArm},
    {15, Bone::LeftHand}, {16, Bone::RightHand}, {17, Bone::LeftLittleProximal}, {18, Bone::RightLittleProximal},
    {19, Bone::LeftIndexProximal}, {20, Bone::RightIndexProximal}, {21, Bone::LeftThumbIntermediate},
    {22, Bone::RightThumbIntermediate}, {23, Bone::LeftUpperLeg}, {24, Bone::RightUpperLeg},
    {25, Bone::LeftLowerLeg}, {26, Bone::RightLowerLeg}, {27, Bone::LeftFoot}, {28, Bone::RightFoot},
    {31, Bone::LeftToes}, {32, Bone::RightToes},
};

QVector3D toMediaPipe(const QVector3D &c) { return {c.x(), -c.y(), -c.z()}; }
Landmark toImage(const QVector3D &c) { return {0.5f + c.x() * 0.25f, 0.55f - c.y() * 0.25f, 0.0f, 1.0f}; }

Positions captureRest()
{
    const HumanoidRig rig;
    const QVector3D hipCentre = (rig.worldPosition(Bone::LeftUpperLeg) + rig.worldPosition(Bone::RightUpperLeg)) * 0.5f;
    Positions p;
    for (int i = 0; i < kBoneCount; ++i)
        p[static_cast<Bone>(i)] = rig.worldPosition(static_cast<Bone>(i)) - hipCentre;
    return p;
}

HandResult buildHand(const Positions &p, bool left)
{
    const int offset = left ? 0 : boneIndex(Bone::RightThumbProximal) - boneIndex(Bone::LeftThumbProximal);
    auto at = [&](Bone b) { return p.at(static_cast<Bone>(boneIndex(b) + offset)); };
    const QVector3D wrist = p.at(left ? Bone::LeftHand : Bone::RightHand);
    HandResult h;
    h.score = 1.0f;
    std::array<QVector3D, kHandLandmarkCount> pts{};
    pts[0] = wrist;
    const Bone firsts[5] = {Bone::LeftThumbProximal, Bone::LeftIndexProximal, Bone::LeftMiddleProximal,
                            Bone::LeftRingProximal, Bone::LeftLittleProximal};
    for (int f = 0; f < 5; ++f) {
        const QVector3D a = at(firsts[f]);
        const QVector3D b = at(static_cast<Bone>(boneIndex(firsts[f]) + 1));
        const QVector3D c = at(static_cast<Bone>(boneIndex(firsts[f]) + 2));
        pts[static_cast<size_t>(1 + f * 4)] = a;
        pts[static_cast<size_t>(2 + f * 4)] = b;
        pts[static_cast<size_t>(3 + f * 4)] = c;
        pts[static_cast<size_t>(4 + f * 4)] = c + (c - b) * 0.8f;
    }
    for (int i = 0; i < kHandLandmarkCount; ++i) {
        h.world[static_cast<size_t>(i)] = toMediaPipe(pts[static_cast<size_t>(i)] - wrist);
        h.image[static_cast<size_t>(i)] = toImage(pts[static_cast<size_t>(i)]);
    }
    return h;
}

// Builds the face mesh points the solver reads, in camera pixels, for a head rotated by `headRot`.
// `scale` > 1 is a face closer to the camera (scale 1 is about 1 m away).
FaceResult buildFace(const QQuaternion &headRot, float scale = 1.0f)
{
    FaceResult f;
    f.score = 1.0f;
    const std::map<int, QVector3D> canon = {
        {33, {-0.045f, 0.0f, 0.0f}}, {133, {-0.015f, 0.0f, 0.0f}}, {159, {-0.03f, 0.008f, 0.0f}}, {145, {-0.03f, -0.008f, 0.0f}},
        {263, {0.045f, 0.0f, 0.0f}}, {362, {0.015f, 0.0f, 0.0f}}, {386, {0.03f, 0.008f, 0.0f}}, {374, {0.03f, -0.008f, 0.0f}},
        {10, {0.0f, 0.09f, 0.0f}}, {152, {0.0f, -0.11f, 0.0f}}, {13, {0.0f, -0.06f, 0.0f}}, {14, {0.0f, -0.062f, 0.0f}},
        {61, {-0.025f, -0.06f, 0.0f}}, {291, {0.025f, -0.06f, 0.0f}}, {234, {-0.07f, 0.0f, -0.03f}}, {454, {0.07f, 0.0f, -0.03f}},
        // Eyebrows (upper and lower edge, outer to inner), about 2 cm above the eye corners.
        {70, {-0.052f, 0.018f, 0.0f}}, {63, {-0.045f, 0.023f, 0.003f}}, {105, {-0.035f, 0.024f, 0.005f}},
        {66, {-0.025f, 0.024f, 0.006f}}, {107, {-0.013f, 0.021f, 0.006f}}, {46, {-0.05f, 0.013f, 0.0f}},
        {53, {-0.044f, 0.016f, 0.003f}}, {52, {-0.034f, 0.017f, 0.005f}}, {65, {-0.024f, 0.017f, 0.006f}},
        {55, {-0.014f, 0.015f, 0.006f}},
        {300, {0.052f, 0.018f, 0.0f}}, {293, {0.045f, 0.023f, 0.003f}}, {334, {0.035f, 0.024f, 0.005f}},
        {296, {0.025f, 0.024f, 0.006f}}, {336, {0.013f, 0.021f, 0.006f}}, {276, {0.05f, 0.013f, 0.0f}},
        {283, {0.044f, 0.016f, 0.003f}}, {282, {0.034f, 0.017f, 0.005f}}, {295, {0.024f, 0.017f, 0.006f}},
        {285, {0.014f, 0.015f, 0.006f}},
        // Iris centres, looking straight ahead (subject's right eye, then left).
        {468, {-0.03f, 0.0f, 0.0f}}, {473, {0.03f, 0.0f, 0.0f}},
    };
    for (const auto &[i, c] : canon) {
        const QVector3D r = headRot.rotatedVector(c) * 1000.0f * scale; // metres -> pixels-ish
        f.points[static_cast<size_t>(i)] = QVector3D(640.0f + r.x(), 360.0f - r.y(), -r.z());
    }
    return f;
}

struct FrameOptions
{
    float legVisibility = 1.0f; // < 0.5 simulates legs out of frame (desk setup)
    float imageShiftY = 0.0f;   // moves the whole person up (-) / down (+) in the camera image
    float elbowVisibility = 1.0f; // < 0.5 simulates elbows just below the bottom of the image
    float imageShiftX = 0.0f;     // moves the whole person sideways in the camera image
};

TrackingFrame buildFrame(const Positions &p, std::optional<QQuaternion> headRot = std::nullopt, FrameOptions fo = {})
{
    TrackingFrame frame;
    frame.width = 1280;
    frame.height = 720;
    PoseResult pose;
    pose.score = 1.0f;
    const QVector3D nose = p.at(Bone::Head) + QVector3D(0.0f, 0.05f, 0.1f);
    for (int i = 0; i < PoseIndex::Count; ++i) {
        QVector3D c = nose;
        if (auto it = kPoseBones.find(i); it != kPoseBones.end())
            c = p.at(it->second);
        if (i == 29 || i == 30)
            c = p.at(i == 29 ? Bone::LeftFoot : Bone::RightFoot) + QVector3D(0.0f, -0.07f, -0.04f);
        pose.world[static_cast<size_t>(i)] = toMediaPipe(c);
        pose.image[static_cast<size_t>(i)] = toImage(c);
        pose.image[static_cast<size_t>(i)].x += fo.imageShiftX;
        pose.image[static_cast<size_t>(i)].y += fo.imageShiftY;
        if (i >= PoseIndex::LeftKnee)
            pose.image[static_cast<size_t>(i)].visibility = fo.legVisibility;
        if (i == PoseIndex::LeftElbow || i == PoseIndex::RightElbow)
            pose.image[static_cast<size_t>(i)].visibility = fo.elbowVisibility;
    }
    frame.pose = pose;
    frame.leftHand = buildHand(p, true);
    frame.rightHand = buildHand(p, false);
    if (headRot)
        frame.face = buildFace(*headRot);
    return frame;
}

struct Harness
{
    HumanoidRig rig;
    AvatarSolver solver = AvatarSolver(rig);

    void run(const TrackingFrame &frame, bool mirror, BodyMode mode = BodyMode::FullBody)
    {
        SolverOptions o;
        o.mirror = mirror;
        o.bodyMode = mode;
        for (int i = 0; i < 30; ++i)
            solver.solve(&frame, 1.0f / 30.0f, o);
        solver.tick(10.0f);
    }
    QVector3D dir(Bone from, Bone to) const { return (rig.worldPosition(to) - rig.worldPosition(from)).normalized(); }
};

void shiftFingers(Positions &p, bool left, const QVector3D &delta)
{
    const int first = boneIndex(left ? Bone::LeftThumbProximal : Bone::RightThumbProximal);
    for (int i = first; i < first + 15; ++i)
        p[static_cast<Bone>(i)] += delta;
}

// ---------------------------------------------------------------- jitter benchmark
// A slow, smooth motion (forearm swinging, head turning) tracked through realistic MediaPipe-like noise:
// per-frame landmark noise, occasional one-frame glitches, visibility hovering around the gate
// threshold and one-frame hand dropouts. Measures how much of that noise reaches the avatar.
// ---------------------------------------------------------------- voice (lip sync) helpers
// Formant synthesis: a pulse train at `pitch` through resonators at F1, F2 and two fixed higher formants.
std::vector<float> synthVowel(float f1, float f2, float pitch, int rate, float seconds, float peak)
{
    const auto n = static_cast<size_t>(seconds * static_cast<float>(rate));
    std::vector<float> x(n, 0.0f);
    const auto period = static_cast<size_t>(static_cast<float>(rate) / pitch);
    for (size_t i = 0; i < n; i += period)
        x[i] = 1.0f;
    const std::array<std::pair<float, float>, 4> formants{{{f1, 80.0f}, {f2, 100.0f}, {2600.0f, 150.0f}, {3500.0f, 200.0f}}};
    for (const auto &[f, bw] : formants) {
        const float r = std::exp(-std::numbers::pi_v<float> * bw / static_cast<float>(rate));
        const float a1 = 2.0f * r * std::cos(2.0f * std::numbers::pi_v<float> * f / static_cast<float>(rate));
        const float a2 = -r * r;
        float y1 = 0.0f, y2 = 0.0f;
        for (float &v : x) {
            const float y = (1.0f - r) * v + a1 * y1 + a2 * y2;
            y2 = y1;
            y1 = y;
            v = y;
        }
    }
    float maxAbs = 1.0e-9f;
    for (float v : x)
        maxAbs = std::max(maxAbs, std::abs(v));
    for (float &v : x)
        v *= peak / maxAbs;
    return x;
}

std::vector<float> whiteNoise(int rate, float seconds, float rms, std::mt19937 &rng)
{
    std::normal_distribution<float> g(0.0f, rms);
    std::vector<float> x(static_cast<size_t>(seconds * static_cast<float>(rate)));
    for (float &v : x)
        v = g(rng);
    return x;
}

// Feeds `x` in 10 ms chunks; returns the fraction of chunks after which the analyzer reported speech.
float feed(VoiceAnalyzer &a, const std::vector<float> &x, int rate)
{
    const size_t chunk = static_cast<size_t>(rate / 100);
    int speaking = 0, chunks = 0;
    for (size_t i = 0; i + chunk <= x.size(); i += chunk) {
        a.push(std::span<const float>(x.data() + i, chunk), rate);
        speaking += a.state().speaking ? 1 : 0;
        ++chunks;
    }
    return chunks ? static_cast<float>(speaking) / static_cast<float>(chunks) : 0.0f;
}

struct JitterStats
{
    float flicksPerMinute = 0.0f; // render ticks where a bone jumps far more than the true motion
    float extraMotion = 0.0f;     // output path length / true path length (1 = no added shake)
    float lagDegrees = 0.0f;      // mean angle between output and truth
};

struct JitterReport
{
    JitterStats forearm, hand, finger, head;
};

QVector3D rotateAbout(const QVector3D &p, const QVector3D &pivot, const QQuaternion &q)
{
    return pivot + q.rotatedVector(p - pivot);
}

float angleDeg(const QVector3D &a, const QVector3D &b)
{
    const float c = std::clamp(QVector3D::dotProduct(a.normalized(), b.normalized()), -1.0f, 1.0f);
    return std::acos(c) * 180.0f / std::numbers::pi_v<float>;
}

JitterReport simulateJitter(BodyMode mode, float smoothing, float swingHz = 0.3f)
{
    constexpr float kTrackHz = 30.0f;
    constexpr int kTicksPerFrame = 2; // 60 Hz render
    constexpr float kSeconds = 30.0f;
    constexpr float kWarmup = 1.0f;
    constexpr float kPoseNoise = 0.010f;  // metres, x/y
    constexpr float kDepthNoise = 0.020f; // metres, z is noisier
    constexpr float kHandNoise = 0.002f;  // metres, hand world landmarks
    constexpr float kFaceNoisePx = 1.5f;
    constexpr float kGlitchChance = 0.03f; // per frame: one arm landmark jumps
    constexpr float kGlitchSize = 0.08f;
    constexpr float kHandDropChance = 0.05f;
    constexpr float kFlickMinDeg = 6.0f;
    constexpr float kFlickRatio = 3.0f;

    std::mt19937 rng(42);
    std::normal_distribution<float> gauss(0.0f, 1.0f);
    std::uniform_real_distribution<float> uni(0.0f, 1.0f);

    HumanoidRig rig;
    AvatarSolver solver(rig);
    solver.setSmoothing(smoothing);
    SolverOptions options;
    options.mirror = false;
    options.bodyMode = mode;
    const Positions rest = captureRest();
    const QVector3D up(0, 1, 0);

    struct Track { QVector3D prevOut, prevTrue; bool has = false; float path = 0, truePath = 0, err = 0; int flicks = 0, n = 0; };
    Track forearm, hand, finger, head;
    auto record = [&](Track &t, const QVector3D &out, const QVector3D &truth) {
        if (t.has) {
            const float d = angleDeg(out, t.prevOut);
            const float dt = angleDeg(truth, t.prevTrue);
            t.path += d;
            t.truePath += dt;
            t.err += angleDeg(out, truth);
            t.flicks += d > std::max(kFlickMinDeg, kFlickRatio * dt) ? 1 : 0;
            ++t.n;
        }
        t.prevOut = out;
        t.prevTrue = truth;
        t.has = true;
    };

    const int frames = static_cast<int>(kSeconds * kTrackHz);
    const float dt = 1.0f / kTrackHz;
    for (int f = 0; f < frames; ++f) {
        const float t = static_cast<float>(f) * dt;
        // Truth: forearm swings 0..60 degrees forward at swingHz; hand + fingers follow; head turns +-15 deg.
        const float swing = 30.0f + 30.0f * std::sin(2.0f * std::numbers::pi_v<float> * swingHz * t);
        const QQuaternion fq = QQuaternion::fromAxisAndAngle(up, -swing);
        Positions p = rest;
        const QVector3D elbow = rest.at(Bone::LeftLowerArm);
        p[Bone::LeftHand] = rotateAbout(rest.at(Bone::LeftHand), elbow, fq);
        for (int i = boneIndex(Bone::LeftThumbProximal); i <= boneIndex(Bone::LeftLittleDistal); ++i)
            p[static_cast<Bone>(i)] = rotateAbout(rest.at(static_cast<Bone>(i)), elbow, fq);
        const QQuaternion headQ = QQuaternion::fromAxisAndAngle(up, 15.0f * std::sin(2.0f * std::numbers::pi_v<float> * 0.2f * t));

        TrackingFrame frame = buildFrame(p, headQ);
        for (int i = 0; i < PoseIndex::Count; ++i) {
            QVector3D &w = frame.pose->world[static_cast<size_t>(i)];
            w += QVector3D(gauss(rng) * kPoseNoise, gauss(rng) * kPoseNoise, gauss(rng) * kDepthNoise);
        }
        if (uni(rng) < kGlitchChance) {
            const int victim = uni(rng) < 0.5f ? PoseIndex::LeftElbow : PoseIndex::LeftWrist;
            frame.pose->world[static_cast<size_t>(victim)] += QVector3D(gauss(rng), gauss(rng), gauss(rng)).normalized() * kGlitchSize;
        }
        // Elbow half out of view: visibility hovers around the gate thresholds.
        const float elbowVis = mode == BodyMode::Seated ? 0.25f : 0.55f;
        frame.pose->image[PoseIndex::LeftElbow].visibility = std::clamp(elbowVis + 0.12f * gauss(rng), 0.0f, 1.0f);
        for (auto &w : frame.leftHand->world)
            w += QVector3D(gauss(rng), gauss(rng), gauss(rng)) * kHandNoise;
        if (uni(rng) < kHandDropChance)
            frame.leftHand.reset();
        for (auto &pt : frame.face->points)
            pt += QVector3D(gauss(rng), gauss(rng), 0.0f) * kFaceNoisePx;

        solver.solve(&frame, dt, options);
        for (int k = 0; k < kTicksPerFrame; ++k) {
            solver.tick(dt / kTicksPerFrame);
            if (t < kWarmup)
                continue;
            const float s = (static_cast<float>(k) + 1.0f) / kTicksPerFrame; // truth at this tick
            const float swingNow = 30.0f + 30.0f * std::sin(2.0f * std::numbers::pi_v<float> * swingHz * (t + s * dt));
            const QQuaternion fqNow = QQuaternion::fromAxisAndAngle(up, -swingNow);
            auto outDir = [&](Bone a, Bone b) { return rig.worldPosition(b) - rig.worldPosition(a); };
            auto trueDir = [&](Bone a, Bone b) { return fqNow.rotatedVector(rest.at(b) - rest.at(a)); };
            record(forearm, outDir(Bone::LeftLowerArm, Bone::LeftHand), trueDir(Bone::LeftLowerArm, Bone::LeftHand));
            record(hand, rig.worldRotation(Bone::LeftHand).rotatedVector(QVector3D(0, 0, 1)), fqNow.rotatedVector(QVector3D(0, 0, 1)));
            record(finger, outDir(Bone::LeftIndexProximal, Bone::LeftIndexIntermediate),
                   trueDir(Bone::LeftIndexProximal, Bone::LeftIndexIntermediate));
            const QQuaternion headNow = QQuaternion::fromAxisAndAngle(up, 15.0f * std::sin(2.0f * std::numbers::pi_v<float> * 0.2f * (t + s * dt)));
            record(head, rig.worldRotation(Bone::Head).rotatedVector(QVector3D(0, 0, 1)), headNow.rotatedVector(QVector3D(0, 0, 1)));
        }
    }
    const float minutes = (kSeconds - kWarmup) / 60.0f;
    auto stats = [&](const Track &t) {
        return JitterStats{static_cast<float>(t.flicks) / minutes, t.truePath > 0 ? t.path / t.truePath : 0.0f,
                           t.n ? t.err / static_cast<float>(t.n) : 0.0f};
    };
    return {stats(forearm), stats(hand), stats(finger), stats(head)};
}


} // namespace

int runSolverSelfTest(QTextStream &out)
{
    int passed = 0;
    int total = 0;
    auto check = [&](const QString &name, bool ok, const QString &detail) {
        ++total;
        passed += ok ? 1 : 0;
        out << (ok ? "PASS  " : "FAIL  ") << name << "\n      " << detail << "\n";
    };
    const Positions rest = captureRest();
    const QVector3D fwd(0, 0, 1), up(0, 1, 0), left(1, 0, 0);

    // 1. Rest pose in -> rest pose out: every bone points as at rest (world rotation), except the
    //    collarbones, which keep their resting lift (shoulder posture, 5 degrees).
    for (bool mirror : {false, true}) {
        Harness h;
        h.run(buildFrame(rest), mirror);
        float worst = 0.0f, collarbones = 0.0f;
        QString worstName;
        for (int i = 0; i < kBoneCount; ++i) {
            const Bone b = static_cast<Bone>(i);
            const float deg = 2.0f * std::acos(std::min(1.0f, std::abs(h.rig.worldRotation(b).scalar())))
                              * 180.0f / std::numbers::pi_v<float>;
            if (b == Bone::LeftShoulder || b == Bone::RightShoulder) {
                collarbones = std::max(collarbones, deg);
            } else if (deg > worst) {
                worst = deg;
                worstName = HumanoidRig::unityName(b);
            }
        }
        check(QStringLiteral("rest pose stays at rest (mirror %1)").arg(mirror ? "on" : "off"),
              worst < 3.0f && collarbones > 4.0f && collarbones < 6.0f,
              QStringLiteral("max %1 deg on %2; collarbones lifted %3 deg").arg(worst, 0, 'f', 2).arg(worstName).arg(collarbones, 0, 'f', 2));
    }

    // 2. Person's left forearm points at the camera.
    {
        Positions p = rest;
        const float len = (rest.at(Bone::LeftHand) - rest.at(Bone::LeftLowerArm)).length();
        p[Bone::LeftHand] = rest.at(Bone::LeftLowerArm) + QVector3D(0, 0, len);
        shiftFingers(p, true, p[Bone::LeftHand] - rest.at(Bone::LeftHand));
        for (bool mirror : {false, true}) {
            Harness h;
            h.run(buildFrame(p), mirror);
            const bool l = !mirror;
            const float d = QVector3D::dotProduct(h.dir(l ? Bone::LeftLowerArm : Bone::RightLowerArm, l ? Bone::LeftHand : Bone::RightHand), fwd);
            const float o = QVector3D::dotProduct(h.dir(l ? Bone::RightLowerArm : Bone::LeftLowerArm, l ? Bone::RightHand : Bone::LeftHand), fwd);
            check(QStringLiteral("forearm forward drives avatar %1 arm (mirror %2)").arg(l ? "left" : "right", mirror ? "on" : "off"),
                  d > 0.95f && std::abs(o) < 0.2f, QStringLiteral("driven=%1 other=%2").arg(d, 0, 'f', 3).arg(o, 0, 'f', 3));
            const float side = QVector3D::dotProduct(h.dir(l ? Bone::LeftUpperArm : Bone::RightUpperArm, l ? Bone::LeftLowerArm : Bone::RightLowerArm),
                                                     l ? left : -left);
            check(QStringLiteral("  upper arm stays sideways"), side > 0.95f, QStringLiteral("dot=%1").arg(side, 0, 'f', 3));
        }
    }

    // 3. Left knee bent 45 degrees backward, feet kept on the floor.
    {
        Positions p = rest;
        const float shin = (rest.at(Bone::LeftFoot) - rest.at(Bone::LeftLowerLeg)).length();
        const QVector3D foot = rest.at(Bone::LeftLowerLeg) + QVector3D(0, -shin, -shin) * std::numbers::sqrt2_v<float> * 0.5f;
        p[Bone::LeftToes] += foot - rest.at(Bone::LeftFoot);
        p[Bone::LeftFoot] = foot;
        Harness h;
        h.run(buildFrame(p), false);
        const float d = QVector3D::dotProduct(h.dir(Bone::LeftLowerLeg, Bone::LeftFoot), fwd);
        check(QStringLiteral("knee bends backward 45 deg"), std::abs(d + std::numbers::sqrt2_v<float> * 0.5f) < 0.02f,
              QStringLiteral("shin dot(fwd)=%1 (expect -0.707)").arg(d, 0, 'f', 3));
        const float minY = std::min({h.rig.worldPosition(Bone::LeftFoot).y(), h.rig.worldPosition(Bone::RightFoot).y(),
                                     h.rig.worldPosition(Bone::LeftToes).y(), h.rig.worldPosition(Bone::RightToes).y()});
        const HumanoidRig restRig;
        const float restMin = std::min({restRig.worldPosition(Bone::LeftFoot).y(), restRig.worldPosition(Bone::RightFoot).y(),
                                        restRig.worldPosition(Bone::LeftToes).y(), restRig.worldPosition(Bone::RightToes).y()});
        check(QStringLiteral("  grounding keeps lowest foot on floor"), std::abs(minY - restMin) < 0.01f,
              QStringLiteral("error %1 cm").arg((minY - restMin) * 100.0f, 0, 'f', 2));
    }

    // 4. Left index finger curled toward the palm.
    {
        Positions p = rest;
        const QVector3D a = rest.at(Bone::LeftIndexProximal);
        const float l1 = (rest.at(Bone::LeftIndexIntermediate) - a).length();
        const float l2 = (rest.at(Bone::LeftIndexDistal) - rest.at(Bone::LeftIndexIntermediate)).length();
        p[Bone::LeftIndexIntermediate] = a + QVector3D(0, -l1, 0);
        p[Bone::LeftIndexDistal] = p[Bone::LeftIndexIntermediate] + QVector3D(0, -l2, 0);
        Harness h;
        h.run(buildFrame(p), false);
        const float d = QVector3D::dotProduct(h.dir(Bone::LeftIndexProximal, Bone::LeftIndexIntermediate), up);
        check(QStringLiteral("index finger curls toward palm"), d < -0.9f, QStringLiteral("dot(up)=%1").arg(d, 0, 'f', 3));
    }

    // 5. Head turned 30 degrees to the subject's left.
    {
        const QQuaternion turn = QQuaternion::fromAxisAndAngle(up, 30.0f);
        for (bool mirror : {false, true}) {
            Harness h;
            h.run(buildFrame(rest, turn), mirror);
            const QVector3D headFwd = h.rig.worldRotation(Bone::Head).rotatedVector(fwd);
            const float sideways = QVector3D::dotProduct(headFwd, left);
            const bool ok = mirror ? sideways < -0.4f : sideways > 0.4f;
            check(QStringLiteral("head turn follows subject (mirror %1)").arg(mirror ? "on" : "off"), ok,
                  QStringLiteral("head forward dot(avatar left)=%1").arg(sideways, 0, 'f', 3));
        }
    }

    const HumanoidRig restRig;
    const float restFootMin = std::min({restRig.worldPosition(Bone::LeftFoot).y(), restRig.worldPosition(Bone::RightFoot).y(),
                                        restRig.worldPosition(Bone::LeftToes).y(), restRig.worldPosition(Bone::RightToes).y()});
    auto footMin = [](const HumanoidRig &rig) {
        return std::min({rig.worldPosition(Bone::LeftFoot).y(), rig.worldPosition(Bone::RightFoot).y(),
                         rig.worldPosition(Bone::LeftToes).y(), rig.worldPosition(Bone::RightToes).y()});
    };

    // 6. Desk setup: legs out of frame, upper body leaning 20 degrees forward.
    {
        Positions p = rest;
        const QVector3D hipCentre = (rest.at(Bone::LeftUpperLeg) + rest.at(Bone::RightUpperLeg)) * 0.5f;
        const QQuaternion lean = QQuaternion::fromAxisAndAngle(left, 20.0f);
        for (auto &[bone, pos] : p) {
            const bool lowerBody = bone == Bone::Hips || (bone >= Bone::LeftUpperLeg && bone <= Bone::RightToes);
            if (!lowerBody)
                pos = hipCentre + lean.rotatedVector(pos - hipCentre);
        }
        Harness h;
        h.run(buildFrame(p, std::nullopt, FrameOptions{0.1f, 0.0f}), false);
        const float err = footMin(h.rig) - restFootMin;
        const float shin = QVector3D::dotProduct(h.dir(Bone::LeftUpperLeg, Bone::LeftLowerLeg), -up);
        const float chestFwd = QVector3D::dotProduct(h.rig.worldRotation(Bone::Chest).rotatedVector(up), fwd);
        check(QStringLiteral("legs hidden + leaning: feet stay on floor, legs vertical"),
              std::abs(err) < 0.01f && shin > 0.99f && chestFwd > 0.25f,
              QStringLiteral("foot error %1 cm, leg dot(down)=%2, chest lean=%3")
                  .arg(err * 100.0f, 0, 'f', 2).arg(shin, 0, 'f', 3).arg(chestFwd, 0, 'f', 3));
    }

    // 7. Person moves up in the camera image (camera tilt / standing on tiptoe): no floating.
    {
        Harness h;
        h.run(buildFrame(rest), false);
        h.run(buildFrame(rest, std::nullopt, FrameOptions{1.0f, -0.15f}), false);
        const float err = footMin(h.rig) - restFootMin;
        check(QStringLiteral("moving up in the image keeps feet on floor"), std::abs(err) < 0.01f,
              QStringLiteral("foot error %1 cm").arg(err * 100.0f, 0, 'f', 2));
    }

    auto hipsTurnDeg = [](const HumanoidRig &rig) {
        return 2.0f * std::acos(std::min(1.0f, std::abs(rig.worldRotation(Bone::Hips).scalar()))) * 180.0f
               / std::numbers::pi_v<float>;
    };

    // 8. Seated mode while the camera still sees standing legs: the legs are ignored and the avatar sits,
    //    with its feet on the floor.
    {
        Harness h;
        h.run(buildFrame(rest), false, BodyMode::Seated);
        const float thighFwd = QVector3D::dotProduct(h.dir(Bone::LeftUpperLeg, Bone::LeftLowerLeg), fwd);
        const float shinDown = QVector3D::dotProduct(h.dir(Bone::RightLowerLeg, Bone::RightFoot), -up);
        const float err = footMin(h.rig) - restFootMin;
        const float drop = restRig.hipsPosition().y() - h.rig.hipsPosition().y();
        check(QStringLiteral("seated: avatar sits with feet on the floor"),
              thighFwd > 0.95f && shinDown > 0.95f && std::abs(err) < 0.01f && drop > 0.2f,
              QStringLiteral("thigh dot(fwd)=%1, shin dot(down)=%2, foot error %3 cm, hips lowered %4 cm")
                  .arg(thighFwd, 0, 'f', 3).arg(shinDown, 0, 'f', 3).arg(err * 100.0f, 0, 'f', 2).arg(drop * 100.0f, 0, 'f', 1));
    }

    // 9. Desk framing: hips hidden behind the desk (MediaPipe guesses them twisted 40 degrees), legs out of
    //    frame, elbows just below the image. The pelvis must ignore the guess; the arms must still track.
    {
        Positions p = rest;
        const QVector3D hipCentre = (rest.at(Bone::LeftUpperLeg) + rest.at(Bone::RightUpperLeg)) * 0.5f;
        const QQuaternion twist = QQuaternion::fromAxisAndAngle(up, 40.0f);
        for (Bone b : {Bone::LeftUpperLeg, Bone::RightUpperLeg})
            p[b] = hipCentre + twist.rotatedVector(rest.at(b) - hipCentre);
        const float len = (rest.at(Bone::LeftHand) - rest.at(Bone::LeftLowerArm)).length();
        p[Bone::LeftHand] = rest.at(Bone::LeftLowerArm) + QVector3D(0, 0, len);
        shiftFingers(p, true, p[Bone::LeftHand] - rest.at(Bone::LeftHand));
        const TrackingFrame frame = buildFrame(p, std::nullopt, FrameOptions{0.1f, 0.0f, 0.3f});
        Harness seated;
        seated.run(frame, false, BodyMode::Seated);
        const float hipsDeg = hipsTurnDeg(seated.rig);
        const float forearm = QVector3D::dotProduct(seated.dir(Bone::LeftLowerArm, Bone::LeftHand), fwd);
        check(QStringLiteral("seated desk framing: pelvis ignores guessed hips, arms still tracked"),
              hipsDeg < 3.0f && forearm > 0.95f,
              QStringLiteral("hips turned %1 deg, forearm dot(fwd)=%2").arg(hipsDeg, 0, 'f', 2).arg(forearm, 0, 'f', 3));
        Harness standing;
        standing.run(frame, false, BodyMode::FullBody);
        const float standingDeg = hipsTurnDeg(standing.rig);
        check(QStringLiteral("  full body mode still follows the hips"), standingDeg > 30.0f,
              QStringLiteral("hips turned %1 deg").arg(standingDeg, 0, 'f', 1));
    }

    // 10. Seated, leaning toward the desk and twisting: the torso stays upright, the arms still follow.
    {
        Positions p = rest;
        const QVector3D hipCentre = (rest.at(Bone::LeftUpperLeg) + rest.at(Bone::RightUpperLeg)) * 0.5f;
        const QQuaternion move = QQuaternion::fromAxisAndAngle(up, 25.0f) * QQuaternion::fromAxisAndAngle(left, 20.0f);
        for (auto &[bone, pos] : p) {
            const bool lowerBody = bone == Bone::Hips || (bone >= Bone::LeftUpperLeg && bone <= Bone::RightToes);
            if (!lowerBody)
                pos = hipCentre + move.rotatedVector(pos - hipCentre);
        }
        Harness h;
        h.run(buildFrame(p, std::nullopt, FrameOptions{0.1f, 0.0f, 1.0f}), false, BodyMode::Seated);
        auto turnDeg = [&](Bone b) {
            return 2.0f * std::acos(std::min(1.0f, std::abs(h.rig.worldRotation(b).scalar()))) * 180.0f / std::numbers::pi_v<float>;
        };
        const float chestDeg = turnDeg(Bone::Chest);
        const float spineDeg = turnDeg(Bone::Spine);
        const QVector3D trueArm = move.rotatedVector(rest.at(Bone::LeftLowerArm) - rest.at(Bone::LeftUpperArm));
        const float arm = QVector3D::dotProduct(h.dir(Bone::LeftUpperArm, Bone::LeftLowerArm), trueArm.normalized());
        check(QStringLiteral("seated: leaning and twisting leave the torso upright, arms still follow"),
              chestDeg < 2.0f && spineDeg < 2.0f && hipsTurnDeg(h.rig) < 2.0f && arm > 0.97f,
              QStringLiteral("chest %1 deg, spine %2 deg, hips %3 deg, upper arm vs truth %4")
                  .arg(chestDeg, 0, 'f', 2).arg(spineDeg, 0, 'f', 2).arg(hipsTurnDeg(h.rig), 0, 'f', 2).arg(arm, 0, 'f', 3));
    }

    // 10b. Seated shoulders: a shrug raises both collarbones, a tilt only one; small common moves
    //      (like the ears dropping when you nod) are ignored. The avatar does not sway sideways.
    {
        auto raised = [&](float leftRise, float rightRise) {
            Positions p = rest;
            auto lift = [&](bool leftSide, float dy) {
                const int first = boneIndex(leftSide ? Bone::LeftUpperArm : Bone::RightUpperArm);
                for (int i = first; i <= first + 2; ++i)
                    p[static_cast<Bone>(i)] += QVector3D(0, dy, 0);
                shiftFingers(p, leftSide, QVector3D(0, dy, 0));
            };
            lift(true, leftRise);
            lift(false, rightRise);
            return buildFrame(p, std::nullopt, FrameOptions{0.1f, 0.0f, 1.0f});
        };
        auto collarboneRise = [](const HumanoidRig &rig, bool leftSide) {
            const Bone c = leftSide ? Bone::LeftShoulder : Bone::RightShoulder;
            const Bone a = leftSide ? Bone::LeftUpperArm : Bone::RightUpperArm;
            const QVector3D d = (rig.worldPosition(a) - rig.worldPosition(c)).normalized();
            return std::asin(std::clamp(d.y(), -1.0f, 1.0f)) * 180.0f / std::numbers::pi_v<float>;
        };
        auto measure = [&](float l, float r) {
            Harness h;
            h.run(raised(0.0f, 0.0f), false, BodyMode::Seated); // first second: resting shoulder height
            h.run(raised(l, r), false, BodyMode::Seated);
            return std::array<float, 2>{collarboneRise(h.rig, true), collarboneRise(h.rig, false)};
        };
        // Relative to sitting still (the collarbones' resting lift is posture, not tracking).
        const auto still = measure(0.0f, 0.0f);
        auto relative = [&](std::array<float, 2> v) { return std::array<float, 2>{v[0] - still[0], v[1] - still[1]}; };
        const auto shrug = relative(measure(0.06f, 0.06f));
        const auto tilt = relative(measure(0.05f, 0.0f));
        const auto nod = relative(measure(-0.015f, -0.015f));
        check(QStringLiteral("seated shoulders: shrug raises both, tilt raises one, small moves ignored"),
              shrug[0] > 10.0f && shrug[1] > 10.0f && tilt[0] > 8.0f && std::abs(tilt[1]) < 3.0f
                  && std::abs(nod[0]) < 1.0f && std::abs(nod[1]) < 1.0f,
              QStringLiteral("shrug L %1 R %2 deg, tilt L %3 R %4 deg, small move L %5 R %6 deg")
                  .arg(shrug[0], 0, 'f', 1).arg(shrug[1], 0, 'f', 1).arg(tilt[0], 0, 'f', 1).arg(tilt[1], 0, 'f', 1)
                  .arg(nod[0], 0, 'f', 1).arg(nod[1], 0, 'f', 1));

        auto sway = [&](BodyMode mode) {
            Harness h;
            h.run(buildFrame(rest), false, mode);
            const float x0 = h.rig.hipsPosition().x();
            h.run(buildFrame(rest, std::nullopt, FrameOptions{1.0f, 0.0f, 1.0f, 0.1f}), false, mode);
            return std::abs(h.rig.hipsPosition().x() - x0);
        };
        const float seatedSway = sway(BodyMode::Seated);
        const float standingSway = sway(BodyMode::FullBody);
        check(QStringLiteral("  seated avatar stays on its chair (full body still moves)"), seatedSway < 0.01f && standingSway > 0.05f,
              QStringLiteral("sideways move: seated %1 cm, full body %2 cm").arg(seatedSway * 100.0f, 0, 'f', 2).arg(standingSway * 100.0f, 0, 'f', 1));
    }

    // 10c. Seated lean: coming closer to the camera leans the avatar forward, moving back leans it back,
    //      small moves and head turns do nothing. The head keeps its tracked direction, untracked arms
    //      stay on the lap, and Full body mode, the switch and a lost face leave the torso upright.
    {
        auto chestPitch = [](const HumanoidRig &rig) { // forward > 0
            const QVector3D u = rig.worldRotation(Bone::Chest).rotatedVector(QVector3D(0, 1, 0));
            return std::atan2(u.z(), u.y()) * 180.0f / std::numbers::pi_v<float>;
        };
        struct Lean { float chest; float headMove; float armMove; };
        auto lean = [&](float scale, QQuaternion turn, BodyMode mode, bool on, bool hands) {
            // On the heap: a Release build inlines these lambdas into this (large) function's stack frame.
            auto h = std::make_unique<Harness>();
            HumanoidRig &rig = h->rig;
            AvatarSolver &solver = h->solver;
            SolverOptions o;
            o.mirror = false;
            o.bodyMode = mode;
            o.seatedLean = on;
            o.seatedHands = hands;
            auto run = [&](float faceScale, QQuaternion q) {
                TrackingFrame f = buildFrame(rest, QQuaternion(), FrameOptions{0.1f, 0.0f, 1.0f});
                f.face = buildFace(q, faceScale);
                for (int i = 0; i < 30; ++i)
                    solver.solve(&f, 1.0f / 30.0f, o);
                solver.tick(10.0f);
            };
            run(1.0f, QQuaternion()); // first second: resting distance
            const QVector3D head0 = rig.worldRotation(Bone::Head).rotatedVector(QVector3D(0, 0, 1));
            const QVector3D arm0 = (rig.worldPosition(Bone::LeftLowerArm) - rig.worldPosition(Bone::LeftUpperArm)).normalized();
            run(scale, turn);
            const QVector3D head1 = rig.worldRotation(Bone::Head).rotatedVector(QVector3D(0, 0, 1));
            const QVector3D arm1 = (rig.worldPosition(Bone::LeftLowerArm) - rig.worldPosition(Bone::LeftUpperArm)).normalized();
            auto angle = [](QVector3D a, QVector3D b) {
                return std::acos(std::clamp(QVector3D::dotProduct(a, b), -1.0f, 1.0f)) * 180.0f / std::numbers::pi_v<float>;
            };
            return Lean{chestPitch(rig), angle(head0, head1), angle(arm0, arm1)};
        };
        const QQuaternion still;
        const Lean forward = lean(1.0f / 0.85f, still, BodyMode::Seated, true, true);   // 15 cm closer
        const Lean back = lean(1.0f / 1.1f, still, BodyMode::Seated, true, true);       // 10 cm further
        const Lean small = lean(1.0f / 0.99f, still, BodyMode::Seated, true, true);     // 1 cm closer
        const Lean turned = lean(1.0f, QQuaternion::fromAxisAndAngle(0, 1, 0, 30.0f), BodyMode::Seated, true, true);
        const Lean nodded = lean(1.0f, QQuaternion::fromAxisAndAngle(1, 0, 0, 20.0f), BodyMode::Seated, true, true);
        const Lean lap = lean(1.0f / 0.85f, still, BodyMode::Seated, true, false);       // arms resting, untracked
        const Lean off = lean(1.0f / 0.85f, still, BodyMode::Seated, false, true);
        const Lean full = lean(1.0f / 0.85f, still, BodyMode::FullBody, true, true);
        const Lean upright = lean(1.0f, still, BodyMode::Seated, true, true);
        check(QStringLiteral("seated lean: closer leans forward, further leans back, small moves and head turns ignored"),
              forward.chest - upright.chest > 9.0f && forward.chest - upright.chest < 16.0f
                  && back.chest - upright.chest < -5.0f && back.chest - upright.chest > -11.0f
                  && std::abs(small.chest - upright.chest) < 0.3f && std::abs(turned.chest - upright.chest) < 0.3f
                  && std::abs(nodded.chest - upright.chest) < 0.3f,
              QStringLiteral("chest pitch vs sitting still: 15 cm closer %1 deg, 10 cm back %2 deg, 1 cm %3, head turned 30 deg %4, nod 20 deg %5")
                  .arg(forward.chest - upright.chest, 0, 'f', 1).arg(back.chest - upright.chest, 0, 'f', 1)
                  .arg(small.chest - upright.chest, 0, 'f', 2).arg(turned.chest - upright.chest, 0, 'f', 2)
                  .arg(nodded.chest - upright.chest, 0, 'f', 2));
        check(QStringLiteral("  lean keeps the head's direction and resting arms; off in Full body and when switched off"),
              forward.headMove < 0.5f && lap.armMove < 0.5f && std::abs(lap.chest - forward.chest) < 0.5f
                  && std::abs(off.chest - upright.chest) < 0.3f && std::abs(full.chest - lean(1.0f, still, BodyMode::FullBody, true, true).chest) < 0.3f,
              QStringLiteral("head turned %1 deg, resting arm turned %2 deg; switched off %3 deg, full body %4 deg")
                  .arg(forward.headMove, 0, 'f', 2).arg(lap.armMove, 0, 'f', 2).arg(off.chest - upright.chest, 0, 'f', 2)
                  .arg(full.chest - lean(1.0f, still, BodyMode::FullBody, true, true).chest, 0, 'f', 2));
    }

    // 11. Seated, hand raised close to the camera: the pose is unsure of the wrist (visibility 0.3) but the
    //     hand model tracks the hand, so the arm still follows. Standing mode keeps its stricter rule.
    {
        Positions p = rest;
        const float len = (rest.at(Bone::LeftHand) - rest.at(Bone::LeftLowerArm)).length();
        p[Bone::LeftHand] = rest.at(Bone::LeftLowerArm) + QVector3D(0, 0, len);
        shiftFingers(p, true, p[Bone::LeftHand] - rest.at(Bone::LeftHand));
        TrackingFrame frame = buildFrame(p, std::nullopt, FrameOptions{0.1f, 0.0f, 1.0f});
        frame.pose->image[PoseIndex::LeftWrist].visibility = 0.3f;
        // Angle between the avatar's forearm and the person's (pointing at the camera): ~0 when tracked;
        // large when the arm is at rest (hanging when standing, on the lap when seated).
        auto offTruth = [&](const TrackingFrame &f, BodyMode mode) {
            Harness h;
            h.run(f, false, mode);
            return angleDeg(h.dir(Bone::LeftLowerArm, Bone::LeftHand), fwd);
        };
        const float seatedWithHand = offTruth(frame, BodyMode::Seated);
        const float standingWithHand = offTruth(frame, BodyMode::FullBody);
        TrackingFrame noHand = frame;
        noHand.leftHand.reset();
        const float seatedNoHand = offTruth(noHand, BodyMode::Seated);
        check(QStringLiteral("seated: unsure wrist + tracked hand still moves the arm"),
              seatedWithHand < 5.0f && seatedNoHand > 20.0f && standingWithHand > 20.0f,
              QStringLiteral("forearm off the person's by: seated+hand %1 deg, seated no hand %2 deg, full body %3 deg")
                  .arg(seatedWithHand, 0, 'f', 1).arg(seatedNoHand, 0, 'f', 1).arg(standingWithHand, 0, 'f', 1));
    }

    // 12. Switching back to full body in real time: the avatar stands up and the legs track again.
    {
        Harness h;
        h.run(buildFrame(rest), false, BodyMode::Seated);
        h.run(buildFrame(rest), false, BodyMode::FullBody);
        const float legDown = QVector3D::dotProduct(h.dir(Bone::LeftUpperLeg, Bone::LeftLowerLeg), -up);
        const float err = footMin(h.rig) - restFootMin;
        const float hipsErr = h.rig.hipsPosition().distanceToPoint(restRig.hipsPosition());
        check(QStringLiteral("switching back to full body stands the avatar up"),
              legDown > 0.99f && std::abs(err) < 0.01f && hipsErr < 0.01f,
              QStringLiteral("leg dot(down)=%1, foot error %2 cm, hips off by %3 cm")
                  .arg(legDown, 0, 'f', 3).arg(err * 100.0f, 0, 'f', 2).arg(hipsErr * 100.0f, 0, 'f', 2));
    }

    // 13. Glitch rejection: a one-frame jump is ignored, a jump that stays is accepted one frame later.
    {
        PointFilter filter(1);
        filter.setParams(1000.0f, 0.0f); // no smoothing, to see the glitch logic alone
        filter.setSpikeThreshold(0.05f);
        double t = 0.0;
        auto step = [&](const QVector3D &p) { t += 1.0 / 30.0; return filter.filter(0, p, t); };
        step({0, 0, 0});
        const QVector3D glitch = step({0.2f, 0, 0});
        const QVector3D after = step({0, 0, 0});
        step({0.2f, 0, 0}); // a real move: held for one frame...
        const QVector3D confirmed = step({0.2f, 0, 0}); // ...then followed
        check(QStringLiteral("one-frame glitch is ignored, a real jump follows a frame later"),
              glitch.length() < 1.0e-4f && after.length() < 1.0e-3f && confirmed.x() > 0.19f,
              QStringLiteral("glitch out %1 m, next %2 m, confirmed jump %3 m")
                  .arg(glitch.x(), 0, 'f', 3).arg(after.x(), 0, 'f', 3).arg(confirmed.x(), 0, 'f', 3));
    }

    // 14. Noise regression (jitter benchmark at the default smoothing): no flicks, limited shake.
    for (BodyMode mode : {BodyMode::FullBody, BodyMode::Seated}) {
        const JitterReport r = simulateJitter(mode, 0.5f);
        const float flicks = r.forearm.flicksPerMinute + r.hand.flicksPerMinute + r.finger.flicksPerMinute;
        const float shake = std::max({r.forearm.extraMotion, r.hand.extraMotion, r.finger.extraMotion});
        check(QStringLiteral("noisy tracking stays smooth (%1)").arg(mode == BodyMode::Seated ? "seated" : "full body"),
              flicks == 0.0f && shake < 1.6f,
              QStringLiteral("flicks/min %1, worst shake %2 (forearm %3, hand %4, finger %5)")
                  .arg(flicks, 0, 'f', 1).arg(shake, 0, 'f', 2).arg(r.forearm.extraMotion, 0, 'f', 2)
                  .arg(r.hand.extraMotion, 0, 'f', 2).arg(r.finger.extraMotion, 0, 'f', 2));
    }

    // 15. Microphone lip sync: synthetic vowels are recognised at low and high pitch and at 16 and 48 kHz.
    {
        const char *names = "aiueo";
        const std::array<std::pair<float, float>, VowelCount> formantsHz{{
            {750.0f, 1250.0f}, {320.0f, 2300.0f}, {350.0f, 1400.0f}, {500.0f, 1900.0f}, {500.0f, 850.0f}}};
        std::mt19937 rng(7);
        QString detail;
        bool allOk = true;
        for (int rate : {16000, 48000}) {
            for (const auto &[pitch, scale] : {std::pair{120.0f, 1.0f}, std::pair{210.0f, 1.15f}}) {
                for (int v = 0; v < VowelCount; ++v) {
                    VoiceAnalyzer a;
                    feed(a, whiteNoise(rate, 1.0f, 3.0e-4f, rng), rate); // quiet room
                    const auto &[f1, f2] = formantsHz[static_cast<size_t>(v)];
                    feed(a, synthVowel(f1 * scale, f2 * scale, pitch, rate, 0.6f, 0.3f), rate);
                    const auto &w = a.state().vowels;
                    const auto best = static_cast<int>(std::max_element(w.begin(), w.end()) - w.begin());
                    const bool ok = a.state().speaking && best == v && a.state().level > 0.3f;
                    allOk = allOk && ok;
                    if (!ok)
                        detail += QStringLiteral("%1 Hz/%2 Hz '%3' -> '%4' (F1 %5 F2 %6, pitch %7); ")
                                      .arg(rate).arg(pitch).arg(QLatin1Char(names[v])).arg(QLatin1Char(names[best]))
                                      .arg(a.state().formant1Hz, 0, 'f', 0).arg(a.state().formant2Hz, 0, 'f', 0)
                                      .arg(a.state().pitchHz, 0, 'f', 0);
                }
            }
        }
        check(QStringLiteral("voice: a/i/u/e/o recognised (2 pitches, 16 and 48 kHz)"), allOk,
              detail.isEmpty() ? QStringLiteral("20 of 20 vowels right") : detail);
    }

    // 16. Microphone lip sync ignores steady room noise and keyboard-like clicks.
    {
        std::mt19937 rng(11);
        VoiceAnalyzer fan;
        feed(fan, whiteNoise(48000, 1.0f, 3.0e-4f, rng), 48000);
        const float fanSpeech = feed(fan, whiteNoise(48000, 4.0f, 0.01f, rng), 48000); // a fan switching on
        VoiceAnalyzer keys;
        feed(keys, whiteNoise(48000, 1.0f, 3.0e-4f, rng), 48000);
        std::vector<float> clicks = whiteNoise(48000, 3.0f, 3.0e-4f, rng);
        std::normal_distribution<float> g(0.0f, 0.3f);
        for (size_t start = 0; start + 400 < clicks.size(); start += 48000 * 15 / 100) // a key every 150 ms
            for (size_t i = 0; i < 400; ++i) // 8 ms decaying click
                clicks[start + i] += g(rng) * std::exp(-static_cast<float>(i) / 80.0f);
        const float clickSpeech = feed(keys, clicks, 48000);
        check(QStringLiteral("voice: steady noise and typing do not move the mouth"), fanSpeech < 0.05f && clickSpeech == 0.0f,
              QStringLiteral("time counted as speech: fan %1%, typing %2%").arg(fanSpeech * 100.0f, 0, 'f', 1).arg(clickSpeech * 100.0f, 0, 'f', 1));
    }

    // 17. Camera + voice mixing: talking opens the mouth with the voice's vowel even when the camera sees
    //     it closed; silent mouth movement still comes from the camera.
    {
        VoiceState talking;
        talking.speaking = true;
        talking.level = 0.8f;
        talking.vowels = {0.0f, 1.0f, 0.0f, 0.0f, 0.0f}; // "i"
        Harness h;
        h.run(buildFrame(rest, QQuaternion()), false); // face tracked, mouth closed
        h.solver.setVoice(talking);
        for (int i = 0; i < 30; ++i)
            h.solver.tick(1.0f / 60.0f);
        const Expressions withVoice = h.solver.expressions();

        Harness silent;
        TrackingFrame open = buildFrame(rest, QQuaternion());
        // Open the camera mouth: lower lip (14) 30 px down -> aa from the face mesh.
        open.face->points[14] += QVector3D(0.0f, 30.0f, 0.0f);
        silent.run(open, false);
        silent.solver.setVoice(VoiceState{}); // microphone on, nobody talking
        for (int i = 0; i < 30; ++i)
            silent.solver.tick(1.0f / 60.0f);
        const Expressions cameraOnly = silent.solver.expressions();
        check(QStringLiteral("voice + camera: talking drives the mouth, silence leaves it to the camera"),
              withVoice.ih > 0.7f && withVoice.aa < 0.05f && cameraOnly.aa > 0.3f && cameraOnly.ih < 0.01f,
              QStringLiteral("talking 'i': ih %1 aa %2; silent with open mouth: aa %3 ih %4")
                  .arg(withVoice.ih, 0, 'f', 2).arg(withVoice.aa, 0, 'f', 2).arg(cameraOnly.aa, 0, 'f', 2).arg(cameraOnly.ih, 0, 'f', 2));
    }

    // 18. Vowel calibration: an unusual voice (formants 40% above adult, 260 Hz) is learned from one
    //     recording of each vowel, then fresh vowels from that voice (other pitch, formants 3% off) are
    //     recognised. The personal vowels survive the microphone restarting.
    {
        const std::array<std::pair<float, float>, VowelCount> formantsHz{{
            {750.0f, 1250.0f}, {320.0f, 2300.0f}, {350.0f, 1400.0f}, {500.0f, 1900.0f}, {500.0f, 850.0f}}};
        constexpr float kVoiceScale = 1.4f;
        std::mt19937 rng(23);
        auto recognised = [&](VoiceAnalyzer &a, float pitch, float drift) {
            int right = 0;
            for (int v = 0; v < VowelCount; ++v) {
                a.reset();
                feed(a, whiteNoise(48000, 0.5f, 3.0e-4f, rng), 48000);
                const auto &[f1, f2] = formantsHz[static_cast<size_t>(v)];
                feed(a, synthVowel(f1 * kVoiceScale * drift, f2 * kVoiceScale * drift, pitch, 48000, 0.6f, 0.3f), 48000);
                const auto &w = a.state().vowels;
                right += std::max_element(w.begin(), w.end()) - w.begin() == v ? 1 : 0;
            }
            return right;
        };
        VoiceAnalyzer analyzer;
        const int builtIn = recognised(analyzer, 245.0f, 1.03f);
        VoiceAnalyzer::VowelSet vowels{};
        bool captured = true;
        for (int v = 0; v < VowelCount; ++v) {
            analyzer.reset();
            feed(analyzer, whiteNoise(48000, 0.5f, 3.0e-4f, rng), 48000);
            analyzer.beginCapture();
            const auto &[f1, f2] = formantsHz[static_cast<size_t>(v)];
            feed(analyzer, synthVowel(f1 * kVoiceScale, f2 * kVoiceScale, 260.0f, 48000, 1.2f, 0.3f), 48000);
            const auto shape = analyzer.endCapture();
            captured = captured && shape.has_value();
            if (shape)
                vowels[static_cast<size_t>(v)] = *shape;
        }
        analyzer.setPersonalVowels(vowels);
        const int calibrated = recognised(analyzer, 245.0f, 1.03f); // recognised() resets: personal vowels must stay
        check(QStringLiteral("vowel calibration learns an unusual voice"), captured && calibrated == VowelCount
                  && analyzer.hasPersonalVowels(),
              QStringLiteral("fresh vowels right: built-in %1 of 5, calibrated %2 of 5").arg(builtIn).arg(calibrated));
    }

    // 19. Seated hand tracking stop/start: stopped, the arms leave the tracked pose and rest on the lap
    //     (hands in front of the hips, below the chest); started again, they follow; Full body ignores it.
    {
        Positions p = rest;
        const float len = (rest.at(Bone::LeftHand) - rest.at(Bone::LeftLowerArm)).length();
        p[Bone::LeftHand] = rest.at(Bone::LeftLowerArm) + QVector3D(0, 0, len); // forearm pointing at the camera
        shiftFingers(p, true, p[Bone::LeftHand] - rest.at(Bone::LeftHand));
        const TrackingFrame frame = buildFrame(p, std::nullopt, FrameOptions{0.1f, 0.0f, 1.0f});
        auto runWith = [&](HumanoidRig &rig, AvatarSolver &solver, BodyMode mode, bool hands) {
            SolverOptions o;
            o.mirror = false;
            o.bodyMode = mode;
            o.seatedHands = hands;
            for (int i = 0; i < 60; ++i) { // 2 s: long enough for the hold and fade to finish
                solver.solve(&frame, 1.0f / 30.0f, o);
                solver.tick(1.0f / 30.0f);
            }
            solver.tick(10.0f);
            (void)rig;
        };
        Harness h;
        runWith(h.rig, h.solver, BodyMode::Seated, false);
        const QVector3D hand = h.rig.worldPosition(Bone::LeftHand);
        const QVector3D shoulder = h.rig.worldPosition(Bone::LeftUpperArm);
        const QVector3D hips = h.rig.hipsPosition();
        const float stoppedForearm = QVector3D::dotProduct(h.dir(Bone::LeftLowerArm, Bone::LeftHand), fwd);
        const bool onLap = hand.y() < shoulder.y() - 0.25f && hand.y() > hips.y() - 0.05f && hand.z() > hips.z() + 0.1f;
        runWith(h.rig, h.solver, BodyMode::Seated, true);
        const float restarted = QVector3D::dotProduct(h.dir(Bone::LeftLowerArm, Bone::LeftHand), fwd);
        Harness standing;
        runWith(standing.rig, standing.solver, BodyMode::FullBody, false);
        const float standingForearm = QVector3D::dotProduct(standing.dir(Bone::LeftLowerArm, Bone::LeftHand), fwd);
        check(QStringLiteral("seated hand tracking stops (hands on lap) and starts again"),
              onLap && restarted > 0.95f && standingForearm > 0.95f,
              QStringLiteral("stopped: hand %1 cm below shoulder, %2 cm above hips, %3 cm in front (forearm dot fwd %4); "
                             "restarted forearm %5; full body forearm %6")
                  .arg((shoulder.y() - hand.y()) * 100.0f, 0, 'f', 0).arg((hand.y() - hips.y()) * 100.0f, 0, 'f', 0)
                  .arg((hand.z() - hips.z()) * 100.0f, 0, 'f', 0).arg(stoppedForearm, 0, 'f', 2)
                  .arg(restarted, 0, 'f', 3).arg(standingForearm, 0, 'f', 3));
    }

    // 20. Idle animation (VMagicMirror-style), checked on the animator itself with a fixed seed.
    {
        constexpr float kDt = 1.0f / 60.0f;
        IdleOptions all;
        all.autoBlink = all.reactiveBlinks = all.eyeMotion = all.idleHead = all.breathing = true;
        auto run = [&](IdleAnimator &a, const IdleInputs &in, const IdleOptions &o, float seconds, auto &&each) {
            for (int i = 0; i < static_cast<int>(seconds / kDt); ++i) {
                a.update(kDt, in, o);
                each(a.output());
            }
        };
        // Auto blinks every 3-12 s (20% doubled) while not tracked; none while tracked unless asked.
        IdleAnimator lost(1);
        IdleInputs notTracked;
        float maxBlink = 0.0f;
        run(lost, notTracked, all, 120.0f, [&](const IdleOutput &o) { maxBlink = std::max(maxBlink, o.blink); });
        const int blinks = lost.blinksStarted();
        IdleAnimator tracked(1);
        IdleInputs faceTracked;
        faceTracked.faceWeight = 1.0f;
        float trackedBlink = 0.0f;
        run(tracked, faceTracked, all, 60.0f, [&](const IdleOutput &o) { trackedBlink = std::max(trackedBlink, o.blink); });
        IdleOptions alsoTracked = all;
        alsoTracked.autoBlinkWhileTracked = true;
        IdleAnimator trackedToo(1);
        float trackedTooBlink = 0.0f;
        run(trackedToo, faceTracked, alsoTracked, 60.0f, [&](const IdleOutput &o) { trackedTooBlink = std::max(trackedTooBlink, o.blink); });
        check(QStringLiteral("idle: auto-blinks when not tracked, not while tracked (unless asked)"),
              blinks >= 10 && blinks <= 45 && maxBlink > 0.99f && trackedBlink == 0.0f && trackedTooBlink > 0.99f,
              QStringLiteral("%1 blinks in 120 s (fully closed: %2); tracked: max %3; tracked + option: max %4")
                  .arg(blinks).arg(maxBlink > 0.99f ? "yes" : "no").arg(trackedBlink, 0, 'f', 2).arg(trackedTooBlink, 0, 'f', 2));

        // Reactive blink: a fast 40-degree head turn blinks at once (the first regular blink is >= 3 s away).
        auto reactive = [&](bool enabled) {
            IdleAnimator a(2);
            IdleOptions o = all;
            o.reactiveBlinks = enabled;
            IdleInputs in;
            for (int i = 0; i < 6; ++i)
                a.update(kDt, in, o);
            in.headWorld = QQuaternion::fromAxisAndAngle(up, 40.0f);
            for (int i = 0; i < 6; ++i)
                a.update(kDt, in, o);
            return a.blinksStarted();
        };
        check(QStringLiteral("idle: a fast head turn triggers a blink"), reactive(true) == 1 && reactive(false) == 0,
              QStringLiteral("blinks after the turn: reactive on %1, off %2").arg(reactive(true)).arg(reactive(false)));

        // Eyes: small random movements within the jitter range; eye contact counters a head turn.
        IdleAnimator eyes(3);
        float minYaw = 1e9f, maxYaw = -1e9f, maxPitch = 0.0f;
        run(eyes, faceTracked, all, 20.0f, [&](const IdleOutput &o) {
            minYaw = std::min(minYaw, o.eyeYaw);
            maxYaw = std::max(maxYaw, o.eyeYaw);
            maxPitch = std::max(maxPitch, std::abs(o.eyePitch));
        });
        IdleOptions contact;
        contact.lookAtViewer = true;
        IdleAnimator look(4);
        IdleInputs turned = faceTracked;
        turned.headWorld = QQuaternion::fromAxisAndAngle(up, 20.0f); // head turned toward the avatar's left
        look.update(kDt, turned, contact);
        const float counter = look.output().eyeYaw;
        turned.headWorld = QQuaternion::fromAxisAndAngle(up, 60.0f);
        look.update(kDt, turned, contact);
        const float limited = look.output().eyeYaw;
        check(QStringLiteral("idle: eye movements stay small; eyes keep eye contact up to 25 degrees"),
              maxYaw - minYaw > 5.0f && maxYaw <= 17.6f && minYaw >= -17.6f && maxPitch <= 10.6f
                  && std::abs(counter + 20.0f) < 0.5f && std::abs(limited + 25.0f) < 0.5f,
              QStringLiteral("eye yaw %1..%2, |pitch| <= %3; head turned 20 -> eyes %4, 60 -> eyes %5 deg")
                  .arg(minYaw, 0, 'f', 1).arg(maxYaw, 0, 'f', 1).arg(maxPitch, 0, 'f', 1).arg(counter, 0, 'f', 1).arg(limited, 0, 'f', 1));

        // Head drift only without face tracking, within VMagicMirror's +-8 / +-3 degrees.
        auto headRange = [&](float faceWeight) {
            IdleAnimator a(5);
            IdleInputs in;
            in.faceWeight = faceWeight;
            float yaw = 0.0f, pitch = 0.0f;
            run(a, in, all, 30.0f, [&](const IdleOutput &o) {
                const QVector3D f = o.head.rotatedVector(fwd);
                yaw = std::max(yaw, std::abs(std::atan2(f.x(), f.z())) * 180.0f / std::numbers::pi_v<float>);
                pitch = std::max(pitch, std::abs(std::asin(std::clamp(f.y(), -1.0f, 1.0f))) * 180.0f / std::numbers::pi_v<float>);
            });
            return std::pair{yaw, pitch};
        };
        const auto [lostYaw, lostPitch] = headRange(0.0f);
        const auto [heldYaw, heldPitch] = headRange(1.0f);
        check(QStringLiteral("idle: head drifts gently only while the face is not tracked"),
              lostYaw > 1.0f && lostYaw < 9.5f && lostPitch < 4.0f && heldYaw < 0.01f && heldPitch < 0.01f,
              QStringLiteral("not tracked: up to %1 deg yaw, %2 deg pitch; tracked: %3 / %4 deg")
                  .arg(lostYaw, 0, 'f', 1).arg(lostPitch, 0, 'f', 1).arg(heldYaw, 0, 'f', 2).arg(heldPitch, 0, 'f', 2));
    }

    // 20b. Breathing: 13-18 breaths a minute that differ in length, in-breaths shorter than out-breaths,
    //      an occasional deep breath, no motion when switched off, and a smooth start when switched on.
    {
        constexpr float kDt = 1.0f / 60.0f;
        IdleOptions breathe;
        breathe.breathing = true;
        IdleAnimator lungs(6);
        IdleInputs quiet;
        float prev = lungs.output().breath, maxBreath = 0.0f, maxStep = 0.0f;
        int rising = 0, falling = 0, lastCount = lungs.breathsStarted();
        float since = 0.0f, shortest = 1e9f, longest = 0.0f;
        for (int i = 0; i < static_cast<int>(180.0f / kDt); ++i) {
            lungs.update(kDt, quiet, breathe);
            const float b = lungs.output().breath;
            rising += b > prev + 1.0e-6f ? 1 : 0;
            falling += b < prev - 1.0e-6f ? 1 : 0;
            maxStep = std::max(maxStep, std::abs(b - prev));
            maxBreath = std::max(maxBreath, b);
            prev = b;
            since += kDt;
            if (lungs.breathsStarted() != lastCount) {
                if (lastCount > 1) { // skip the randomly started first breath
                    shortest = std::min(shortest, since);
                    longest = std::max(longest, since);
                }
                lastCount = lungs.breathsStarted();
                since = 0.0f;
            }
        }
        const float perMinute = static_cast<float>(lungs.breathsStarted() - 1) / 3.0f;
        IdleAnimator still(6);
        float offMax = 0.0f;
        for (int i = 0; i < 600; ++i) {
            still.update(kDt, quiet, IdleOptions{});
            offMax = std::max(offMax, still.output().breath);
        }
        check(QStringLiteral("idle: breathing varies like real breathing, with deep breaths"),
              perMinute >= 13.0f && perMinute <= 18.0f && longest - shortest > 0.5f && rising < falling
                  && lungs.deepBreaths() >= 2 && maxBreath > 1.6f && maxStep < 0.05f && offMax == 0.0f,
              QStringLiteral("%1 breaths/min, %2-%3 s each; rising %4 / falling %5 frames; %6 deep breaths in 3 min (peak %7); "
                             "largest step per frame %8; switched off: %9")
                  .arg(perMinute, 0, 'f', 1).arg(shortest, 0, 'f', 1).arg(longest, 0, 'f', 1).arg(rising).arg(falling)
                  .arg(lungs.deepBreaths()).arg(maxBreath, 0, 'f', 2).arg(maxStep, 0, 'f', 3).arg(offMax, 0, 'f', 2));
    }

    // 20c. Nobody in view, breathing on: the chest moves with every breath, the shoulders only a fraction
    //      of a degree on normal breaths and about a degree on a deep breath.
    {
        HumanoidRig rig;
        AvatarSolver solver(rig);
        IdleOptions o;
        o.breathing = true;
        solver.setIdleOptions(o);
        solver.setIdleSeed(6);
        HumanoidRig stillRig; // same posture, no idle animation
        AvatarSolver stillSolver(stillRig);
        stillSolver.tick(1.0f / 60.0f);
        const QQuaternion shoulder0 = stillRig.localRotation(Bone::LeftShoulder);
        const QQuaternion chest0 = stillRig.localRotation(Bone::Chest);
        auto angle = [](const QQuaternion &a, const QQuaternion &b) {
            const QQuaternion d = a.conjugated() * b;
            return 2.0f * std::atan2(d.vector().length(), std::abs(d.scalar())) * 180.0f / std::numbers::pi_v<float>;
        };
        float chestMax = 0.0f, shoulderQuiet = 0.0f, shoulderAll = 0.0f;
        for (int i = 0; i < 120 * 60; ++i) {
            solver.tick(1.0f / 60.0f);
            const float sh = angle(shoulder0, rig.localRotation(Bone::LeftShoulder));
            chestMax = std::max(chestMax, angle(chest0, rig.localRotation(Bone::Chest)));
            if (i < 25 * 60) // the first deep breath comes after 30 s at the earliest
                shoulderQuiet = std::max(shoulderQuiet, sh);
            shoulderAll = std::max(shoulderAll, sh);
        }
        check(QStringLiteral("idle: nobody in view, breathing moves the chest, the shoulders only slightly"),
              chestMax > 0.8f && shoulderQuiet > 0.1f && shoulderQuiet < 0.4f && shoulderAll > 0.9f && shoulderAll <= 1.3f,
              QStringLiteral("chest up to %1 deg; shoulders on normal breaths %2 deg, on deep breaths up to %3 deg")
                  .arg(chestMax, 0, 'f', 2).arg(shoulderQuiet, 0, 'f', 3).arg(shoulderAll, 0, 'f', 2));
    }

    // 20d. Expressions from the face blendshapes: a smile shows happy, mouth corners down (with the inner
    //      eyebrows up) show sad, and the jaw, rounded lips, pursed lips and stretched lips give A, O, U and
    //      E. All are measured from the relaxed face, so a face that rests with a slight smile does not look
    //      happy. Score noise leaves the face still; the switches and the sensitivity slider work.
    {
        using Scores = std::array<float, kFaceBlendshapeCount>;
        auto frameWith = [&](const Scores &sc) {
            TrackingFrame f = buildFrame(rest, QQuaternion());
            f.face->blendshapes = sc;
            return f;
        };
        auto with = [](Scores sc, std::initializer_list<std::pair<int, float>> values) {
            for (const auto &[i, v] : values)
                sc[static_cast<size_t>(i)] = v;
            return sc;
        };
        auto shown = [&](const Scores &relaxed, const Scores &face, SolverOptions o) {
            auto h = std::make_unique<Harness>();
            o.mirror = false;
            const TrackingFrame r = frameWith(relaxed);
            for (int i = 0; i < 45; ++i) // first second: the relaxed face
                h->solver.solve(&r, 1.0f / 30.0f, o);
            const TrackingFrame f = frameWith(face);
            for (int i = 0; i < 30; ++i)
                h->solver.solve(&f, 1.0f / 30.0f, o);
            h->solver.tick(10.0f);
            return h->solver.expressions();
        };
        Scores relaxed{};
        relaxed[FaceBlend::MouthSmileLeft] = relaxed[FaceBlend::MouthSmileRight] = 0.05f;
        relaxed[FaceBlend::JawOpen] = 0.03f;
        const SolverOptions o;
        auto smileOf = [&](float v) { return with(relaxed, {{FaceBlend::MouthSmileLeft, v}, {FaceBlend::MouthSmileRight, v}}); };
        const Expressions still = shown(relaxed, relaxed, o);
        const Expressions smile = shown(relaxed, smileOf(0.9f), o);
        const Expressions sad = shown(relaxed, with(relaxed, {{FaceBlend::MouthFrownLeft, 0.4f}, {FaceBlend::MouthFrownRight, 0.4f},
                                                              {FaceBlend::BrowInnerUp, 0.5f}}), o);
        auto moodMax = [](const Expressions &e) { return std::max(e.happy, e.sad); };
        auto mouthMax = [](const Expressions &e) { return std::max({e.aa, e.ih, e.ou, e.ee, e.oh}); };
        check(QStringLiteral("expressions: smile shows happy, a sad face shows sad, a relaxed face neither"),
              smile.happy > 0.9f && smile.sad < 0.05f && sad.sad > 0.9f && sad.happy < 0.05f && moodMax(still) < 0.05f
                  && mouthMax(still) < 0.05f && sad.browUpLeft < 0.05f,
              QStringLiteral("smile: happy %1 sad %2; sad face: sad %3 happy %4; relaxed: %5 / mouth %6")
                  .arg(smile.happy, 0, 'f', 2).arg(smile.sad, 0, 'f', 2).arg(sad.sad, 0, 'f', 2).arg(sad.happy, 0, 'f', 2)
                  .arg(moodMax(still), 0, 'f', 2).arg(mouthMax(still), 0, 'f', 2));

        const Expressions open = shown(relaxed, with(relaxed, {{FaceBlend::JawOpen, 0.6f}}), o);
        const Expressions round = shown(relaxed, with(relaxed, {{FaceBlend::JawOpen, 0.3f}, {FaceBlend::MouthFunnel, 0.6f}}), o);
        const Expressions pursed = shown(relaxed, with(relaxed, {{FaceBlend::MouthPucker, 0.8f}}), o);
        const Expressions wide = shown(relaxed, with(relaxed, {{FaceBlend::JawOpen, 0.15f}, {FaceBlend::MouthStretchLeft, 0.5f},
                                                               {FaceBlend::MouthStretchRight, 0.5f}}), o);
        check(QStringLiteral("  mouth: open jaw is A, rounded lips O, pursed lips U, stretched lips E"),
              open.aa > 0.9f && std::max({open.ou, open.oh, open.ee}) < 0.05f && round.oh > 0.6f && round.oh > 2.0f * round.aa
                  && pursed.ou > 0.9f && pursed.aa < 0.05f && wide.ee > 0.35f && wide.ee > 2.0f * wide.aa,
              QStringLiteral("open: A %1; rounded: O %2 A %3; pursed: U %4 A %5; stretched: E %6 A %7")
                  .arg(open.aa, 0, 'f', 2).arg(round.oh, 0, 'f', 2).arg(round.aa, 0, 'f', 2).arg(pursed.ou, 0, 'f', 2)
                  .arg(pursed.aa, 0, 'f', 2).arg(wide.ee, 0, 'f', 2).arg(wide.aa, 0, 'f', 2));

        // A face that rests with a slight smile: its relaxed smile is the zero point.
        const Scores smiley = smileOf(0.35f);
        const Expressions restingSmile = shown(smiley, smiley, o);
        const Expressions bigSmile = shown(smiley, smileOf(0.95f), o);
        SolverOptions off;
        off.happy = off.sad = false;
        const Expressions offSmile = shown(relaxed, smileOf(0.9f), off);
        const Expressions offSad = shown(relaxed, with(relaxed, {{FaceBlend::MouthFrownLeft, 0.4f}, {FaceBlend::MouthFrownRight, 0.4f}}), off);
        SolverOptions weak, strong;
        weak.expressionStrength = 0.5f;
        strong.expressionStrength = 2.0f;
        const float smallWeak = shown(relaxed, smileOf(0.5f), weak).happy;
        const float smallNormal = shown(relaxed, smileOf(0.5f), o).happy;
        const float smallStrong = shown(relaxed, smileOf(0.5f), strong).happy;
        check(QStringLiteral("  expressions: a resting smile is not happy; switches and sensitivity work"),
              restingSmile.happy < 0.05f && bigSmile.happy > 0.8f && offSmile.happy == 0.0f && offSad.sad == 0.0f
                  && offSmile.aa < 0.05f && smallWeak < 0.05f && smallNormal > 0.3f && smallNormal < 0.7f && smallStrong > 0.9f,
              QStringLiteral("resting smile: happy %1, big smile %2; switched off: happy %3 sad %4; small smile at low / normal / "
                             "high sensitivity: %5 / %6 / %7")
                  .arg(restingSmile.happy, 0, 'f', 2).arg(bigSmile.happy, 0, 'f', 2).arg(offSmile.happy, 0, 'f', 2)
                  .arg(offSad.sad, 0, 'f', 2).arg(smallWeak, 0, 'f', 2).arg(smallNormal, 0, 'f', 2).arg(smallStrong, 0, 'f', 2));

        // Score noise (0.05 per score and frame, about what 1.5 px of landmark noise gives) on a relaxed
        // face for 10 s: no expression and no mouth movement shows.
        auto h = std::make_unique<Harness>();
        SolverOptions noisyOptions;
        noisyOptions.mirror = false;
        std::mt19937 scoreRng(5);
        std::normal_distribution<float> scoreNoise(0.0f, 0.05f);
        auto noisyFrame = [&]() {
            Scores sc = relaxed;
            for (float &v : sc)
                v = std::clamp(v + scoreNoise(scoreRng), 0.0f, 1.0f);
            return frameWith(sc);
        };
        for (int i = 0; i < 45; ++i) {
            const TrackingFrame f = noisyFrame();
            h->solver.solve(&f, 1.0f / 30.0f, noisyOptions);
        }
        float noisyMood = 0.0f, noisyMouth = 0.0f;
        for (int i = 0; i < 300; ++i) {
            const TrackingFrame f = noisyFrame();
            h->solver.solve(&f, 1.0f / 30.0f, noisyOptions);
            h->solver.tick(1.0f / 30.0f);
            noisyMood = std::max(noisyMood, moodMax(h->solver.expressions()));
            noisyMouth = std::max(noisyMouth, mouthMax(h->solver.expressions()));
        }
        check(QStringLiteral("  expressions: score noise leaves a relaxed face still"), noisyMood < 0.05f && noisyMouth < 0.1f,
              QStringLiteral("10 s of noise: happy/sad up to %1, mouth up to %2").arg(noisyMood, 0, 'f', 3).arg(noisyMouth, 0, 'f', 3));
    }

    // 20e. Eye gaze from the irises: looking sideways or up turns the avatar's eyes the same way (mirrored
    //      when mirroring), relative to the head and to where the eyes rest; held through blinks; back to
    //      the idle eye motion when the face is lost or the switch is off; steady under landmark noise.
    {
        // Moves both irises by (dx, dy) image pixels; the synthetic eyes are 30 px wide.
        auto looking = [&](QQuaternion head, float dx, float dy) {
            TrackingFrame f = buildFrame(rest, head);
            for (int i : {468, 473})
                f.face->points[static_cast<size_t>(i)] += QVector3D(dx, dy, 0.0f);
            return f;
        };
        auto gaze = [&](const TrackingFrame &relaxed, const TrackingFrame &shown, bool mirror, bool eyes = true) {
            auto h = std::make_unique<Harness>();
            SolverOptions o;
            o.mirror = mirror;
            o.eyes = eyes;
            for (int i = 0; i < 45; ++i) // first second: where the eyes rest
                h->solver.solve(&relaxed, 1.0f / 30.0f, o);
            for (int i = 0; i < 30; ++i)
                h->solver.solve(&shown, 1.0f / 30.0f, o);
            h->solver.tick(10.0f);
            const Expressions e = h->solver.expressions();
            return QVector2D(e.lookYaw, e.lookPitch);
        };
        // 15 degrees: the iris moves 12 mm * sin(15 deg) = 3.1 mm, 3.24 px on these 30-px eyes (29 mm in life).
        const float px15 = 30.0f * std::sin(15.0f * std::numbers::pi_v<float> / 180.0f) / 2.4f;
        const TrackingFrame ahead = looking(QQuaternion(), 0.0f, 0.0f);
        const QVector2D left = gaze(ahead, looking(QQuaternion(), px15, 0.0f), false);
        const QVector2D leftMirrored = gaze(ahead, looking(QQuaternion(), px15, 0.0f), true);
        const QVector2D up = gaze(ahead, looking(QQuaternion(), 0.0f, -px15), false);
        const QQuaternion turned = QQuaternion::fromAxisAndAngle(0, 1, 0, 25.0f) * QQuaternion::fromAxisAndAngle(1, 0, 0, 10.0f);
        const QVector2D headTurned = gaze(ahead, looking(turned, 0.0f, 0.0f), false);
        // Irises that rest off-centre (as most do): that resting position is straight ahead.
        const QVector2D offCentre = gaze(looking(QQuaternion(), 2.0f, 1.0f), looking(QQuaternion(), 2.0f, 1.0f), false);
        const QVector2D offCentreLook = gaze(looking(QQuaternion(), 2.0f, 1.0f), looking(QQuaternion(), 2.0f + px15, 1.0f), false);
        check(QStringLiteral("eyes: looking sideways or up turns the avatar's eyes, relative to head and resting position"),
              std::abs(left.x() - 15.0f) < 2.0f && std::abs(left.y()) < 1.0f && std::abs(leftMirrored.x() + 15.0f) < 2.0f
                  && std::abs(up.y() - 15.0f) < 2.0f && std::abs(up.x()) < 1.0f && headTurned.length() < 1.5f
                  && offCentre.length() < 0.5f && std::abs(offCentreLook.x() - 15.0f) < 2.0f,
              QStringLiteral("15 deg sideways: yaw %1 (mirrored %2), pitch %3; 15 deg up: pitch %4; head turned: %5 deg; "
                             "off-centre resting irises: %6 deg, then %7 deg")
                  .arg(left.x(), 0, 'f', 1).arg(leftMirrored.x(), 0, 'f', 1).arg(left.y(), 0, 'f', 1).arg(up.y(), 0, 'f', 1)
                  .arg(headTurned.length(), 0, 'f', 2).arg(offCentre.length(), 0, 'f', 2).arg(offCentreLook.x(), 0, 'f', 1));

        // Blink: the closed lids hide the irises (their points jump), the gaze holds. Face lost or the switch
        // off: back to the idle eye motion (off here, so straight ahead).
        auto h = std::make_unique<Harness>();
        SolverOptions o;
        o.mirror = false;
        for (int i = 0; i < 45; ++i)
            h->solver.solve(&ahead, 1.0f / 30.0f, o);
        const TrackingFrame lookLeft = looking(QQuaternion(), px15, 0.0f);
        for (int i = 0; i < 30; ++i)
            h->solver.solve(&lookLeft, 1.0f / 30.0f, o);
        h->solver.tick(10.0f);
        TrackingFrame blink = looking(QQuaternion(), -3.0f * px15, 4.0f);
        blink.face->points[159] = blink.face->points[145];
        blink.face->points[386] = blink.face->points[374];
        for (int i = 0; i < 6; ++i) {
            h->solver.solve(&blink, 1.0f / 30.0f, o);
            h->solver.tick(1.0f / 30.0f);
        }
        const float duringBlink = h->solver.expressions().lookYaw;
        TrackingFrame noFace = buildFrame(rest);
        for (int i = 0; i < 60; ++i) {
            h->solver.solve(&noFace, 1.0f / 30.0f, o);
            h->solver.tick(1.0f / 30.0f);
        }
        const float faceLost = h->solver.expressions().lookYaw;
        const QVector2D off = gaze(ahead, lookLeft, false, false);
        check(QStringLiteral("  eyes: held through blinks; idle eye motion when the face is lost or the switch is off"),
              std::abs(duringBlink - 15.0f) < 2.0f && std::abs(faceLost) < 0.5f && off.length() < 0.01f,
              QStringLiteral("during a blink %1 deg; 2 s after the face is lost %2 deg; switched off %3 deg")
                  .arg(duringBlink, 0, 'f', 1).arg(faceLost, 0, 'f', 2).arg(off.length(), 0, 'f', 2));

        // Landmark noise on every face point for 10 s, eyes looking ahead: the gaze holds still between
        // occasional small corrections, like fixations.
        auto noisyRun = [&](float sigma, int &moves) {
            auto n = std::make_unique<Harness>();
            std::mt19937 rng(9);
            std::normal_distribution<float> noise(0.0f, sigma);
            auto jitter = [&]() {
                TrackingFrame f = ahead;
                for (auto &pt : f.face->points)
                    pt += QVector3D(noise(rng), noise(rng), 0.0f);
                return f;
            };
            for (int i = 0; i < 45; ++i) {
                const TrackingFrame f = jitter();
                n->solver.solve(&f, 1.0f / 30.0f, o);
                n->solver.tick(1.0f / 30.0f);
            }
            float worst = 0.0f;
            QVector2D last(n->solver.expressions().lookYaw, n->solver.expressions().lookPitch);
            moves = 0;
            for (int i = 0; i < 300; ++i) {
                const TrackingFrame f = jitter();
                n->solver.solve(&f, 1.0f / 30.0f, o);
                n->solver.tick(1.0f / 30.0f);
                const QVector2D g(n->solver.expressions().lookYaw, n->solver.expressions().lookPitch);
                worst = std::max(worst, g.length());
                moves += (g - last).length() > 1.0f ? 1 : 0;
                last = g;
            }
            return worst;
        };
        int movesHalf = 0, movesFull = 0;
        const float noiseHalf = noisyRun(0.75f, movesHalf);
        const float noiseFull = noisyRun(1.5f, movesFull);
        check(QStringLiteral("  eyes: steady under landmark noise"), noiseHalf < 4.0f && movesHalf <= 10,
              QStringLiteral("10 s looking ahead with 0.75 px noise: within %1 deg, %2 jumps; with 1.5 px: within %3 deg, %4 jumps")
                  .arg(noiseHalf, 0, 'f', 1).arg(movesHalf).arg(noiseFull, 0, 'f', 1).arg(movesFull));
    }

    // 20f. Interface languages: Windows language names map onto the supported languages, and every
    //      translation is compiled in, loads, and translates the interface (Qt's own dialogs too).
    {
        const bool mapped = resolveUiLanguage(QStringLiteral("pt-PT")) == QLatin1String("pt_BR")
                            && resolveUiLanguage(QStringLiteral("pt_BR")) == QLatin1String("pt_BR")
                            && resolveUiLanguage(QStringLiteral("es-MX")) == QLatin1String("es")
                            && resolveUiLanguage(QStringLiteral("fr_CA")) == QLatin1String("fr")
                            && resolveUiLanguage(QStringLiteral("ja-JP")) == QLatin1String("ja")
                            && resolveUiLanguage(QStringLiteral("en-GB")) == QLatin1String("en");
        QStringList loaded;
        bool allLoad = true;
        for (const UiLanguage &language : uiLanguages()) {
            const QString code = QString::fromLatin1(language.code);
            if (code == QLatin1String("en"))
                continue;
            QTranslator app, qt;
            const bool ok = app.load(QStringLiteral(":/i18n/vmagicallbody_%1.qm").arg(code))
                            && qt.load(QStringLiteral(":/i18n/qtbase_%1.qm").arg(code));
            const QString start = app.translate("MainWindow", "Start camera");
            const QString calibrate = app.translate("VowelCalibrationDialog", "Calibrate vowels");
            const QString untitled = app.translate("VrmAvatar", "Untitled avatar");
            const bool translated = ok && !start.isEmpty() && start != QLatin1String("Start camera") && !calibrate.isEmpty()
                                    && !untitled.isEmpty() && !qt.translate("QPlatformTheme", "Cancel").isEmpty();
            allLoad = allLoad && translated;
            loaded << QStringLiteral("%1 \"%2\"").arg(code, start);
        }
        check(QStringLiteral("languages: Windows names map, every translation loads and translates"), mapped && allLoad,
              QStringLiteral("mapping %1; %2").arg(mapped ? QStringLiteral("ok") : QStringLiteral("WRONG"), loaded.join(QStringLiteral(", "))));
    }

    // 21. Idle animation never changes what is tracked: with the face tracked (eyes closed by the
    //     camera), over 6 s of breathing, every bone outside the chest and shoulders points exactly where
    //     it does with idle animation off (the neck and arms take the opposite of the breathing motion),
    //     and the tracked blink still comes through.
    {
        TrackingFrame frame = buildFrame(rest, QQuaternion::fromAxisAndAngle(up, 15.0f));
        frame.face->points[159] = frame.face->points[145]; // both eyes shut
        frame.face->points[386] = frame.face->points[374];
        auto setUp = [&](Harness &h, bool idleOn) {
            IdleOptions o;
            if (idleOn)
                o.autoBlink = o.autoBlinkWhileTracked = o.reactiveBlinks = o.eyeMotion = o.lookAtViewer = o.idleHead = o.breathing = true;
            h.solver.setIdleOptions(o);
            h.solver.setIdleSeed(7);
            h.run(frame, false);
        };
        Harness hOff, hOn;
        setUp(hOff, false);
        setUp(hOn, true);
        float worstTracked = 0.0f, worstBreath = 0.0f;
        QString worstName;
        for (int t = 0; t < 360; ++t) {
            hOff.solver.tick(1.0f / 60.0f);
            hOn.solver.tick(1.0f / 60.0f);
            for (int i = 0; i < kBoneCount; ++i) {
                const Bone b = static_cast<Bone>(i);
                // Angle of the difference rotation; atan2 stays exact for nearly equal rotations, where
                // acos(dot) turns float rounding into a tenth of a degree.
                const QQuaternion d = hOff.rig.worldRotation(b).conjugated() * hOn.rig.worldRotation(b);
                const float deg = 2.0f * std::atan2(d.vector().length(), std::abs(d.scalar())) * 180.0f / std::numbers::pi_v<float>;
                const bool breathingBone = b == Bone::Spine || b == Bone::Chest || b == Bone::UpperChest
                                           || b == Bone::LeftShoulder || b == Bone::RightShoulder;
                if (!breathingBone && deg > worstTracked)
                    worstName = HumanoidRig::unityName(b);
                (breathingBone ? worstBreath : worstTracked) = std::max(breathingBone ? worstBreath : worstTracked, deg);
            }
        }
        const Expressions eOff = hOff.solver.expressions();
        const Expressions eOn = hOn.solver.expressions();
        check(QStringLiteral("idle animation leaves tracked bones and blinks untouched"),
              worstTracked < 0.05f && worstBreath > 0.5f && worstBreath <= 3.5f && eOn.blinkLeft >= eOff.blinkLeft - 1.0e-4f
                  && eOff.blinkLeft > 0.9f,
              QStringLiteral("largest change over 6 s: tracked bones %1 deg (%5), chest and shoulders %2 deg; camera blink %3 -> with idle %4")
                  .arg(worstTracked, 0, 'f', 3).arg(worstBreath, 0, 'f', 2).arg(eOff.blinkLeft, 0, 'f', 2).arg(eOn.blinkLeft, 0, 'f', 2).arg(worstName));
    }

    // 22. Eyebrows: raise and frown are measured against the resting height learned in the first second,
    //     per side; head turns, blinks and an open mouth do not move them; the switch and strength work.
    {
        const std::array<int, 10> subjectRightBrow = {70, 63, 105, 66, 107, 46, 53, 52, 65, 55};
        const std::array<int, 10> subjectLeftBrow = {300, 293, 334, 296, 336, 276, 283, 282, 295, 285};
        const QQuaternion turned = QQuaternion::fromAxisAndAngle(up, 25.0f) * QQuaternion::fromAxisAndAngle(1.0f, 0.0f, 0.0f, 15.0f);
        auto face = [&](const QQuaternion &head, float rightMm, float leftMm) {
            TrackingFrame f = buildFrame(rest, head);
            // Move the brows along the head's own up axis (image y points down; 1 mm = 1 px here).
            const QVector3D headUp = head.rotatedVector(QVector3D(0.0f, 1.0f, 0.0f));
            const QVector3D imageUp(headUp.x(), -headUp.y(), -headUp.z());
            for (int i : subjectRightBrow)
                f.face->points[static_cast<size_t>(i)] += imageUp * rightMm;
            for (int i : subjectLeftBrow)
                f.face->points[static_cast<size_t>(i)] += imageUp * leftMm;
            return f;
        };
        struct BrowRun { Harness h; SolverOptions o; };
        auto start = [&](BrowRun &r) {
            r.o.mirror = false;
            const TrackingFrame neutral = face(QQuaternion(), 0.0f, 0.0f);
            for (int i = 0; i < 45; ++i) // learns the resting height (first second), then holds still
                r.h.solver.solve(&neutral, 1.0f / 30.0f, r.o);
        };
        auto show = [&](BrowRun &r, const TrackingFrame &f) {
            for (int i = 0; i < 30; ++i)
                r.h.solver.solve(&f, 1.0f / 30.0f, r.o);
            r.h.solver.tick(10.0f);
            return r.h.solver.expressions();
        };
        BrowRun a;
        start(a);
        const Expressions raised = show(a, face(QQuaternion(), 6.0f, 6.0f));
        const Expressions frown = show(a, face(QQuaternion(), -2.5f, -2.5f));
        const Expressions back = show(a, face(QQuaternion(), 0.0f, 0.0f));
        check(QStringLiteral("eyebrows: raise and frown follow the resting height"),
              raised.browUpLeft > 0.9f && raised.browUpRight > 0.9f && raised.browDownLeft < 0.01f
                  && frown.browDownLeft > 0.7f && frown.browDownRight > 0.7f && frown.browUpLeft < 0.01f
                  && back.browUpLeft < 0.05f && back.browDownLeft < 0.05f,
              QStringLiteral("raised 6 mm: up %1/%2; lowered 2.5 mm: down %3/%4; relaxed again: up %5 down %6")
                  .arg(raised.browUpLeft, 0, 'f', 2).arg(raised.browUpRight, 0, 'f', 2).arg(frown.browDownLeft, 0, 'f', 2)
                  .arg(frown.browDownRight, 0, 'f', 2).arg(back.browUpLeft, 0, 'f', 2).arg(back.browDownLeft, 0, 'f', 2));

        // Relaxed eyebrows with the head turned 25 degrees and tilted 15, eyes shut (with the brows pulled
        // down 2 mm by the closing lids), or the mouth wide open: the eyebrows stay still.
        BrowRun b;
        start(b);
        auto worst = [](const Expressions &e) { return std::max({e.browUpLeft, e.browUpRight, e.browDownLeft, e.browDownRight}); };
        const float turnedMove = worst(show(b, face(turned, 0.0f, 0.0f)));
        TrackingFrame shut = face(QQuaternion(), -2.0f, -2.0f);
        shut.face->points[159] = shut.face->points[145];
        shut.face->points[386] = shut.face->points[374];
        const float blinkMove = worst(show(b, shut));
        TrackingFrame open = face(QQuaternion(), 0.0f, 0.0f);
        open.face->points[14] += QVector3D(0.0f, 30.0f, 0.0f);
        const float mouthMove = worst(show(b, open));
        check(QStringLiteral("eyebrows: still through head turns, blinks and talking"),
              turnedMove < 0.05f && blinkMove < 0.05f && mouthMove < 0.05f,
              QStringLiteral("largest eyebrow weight: head turned %1, eyes shut %2, mouth open %3")
                  .arg(turnedMove, 0, 'f', 3).arg(blinkMove, 0, 'f', 3).arg(mouthMove, 0, 'f', 3));

        // One eyebrow (the subject's left = the avatar's left, unmirrored); mirrored it goes to the other
        // side. Half strength, and switched off.
        BrowRun c;
        start(c);
        const Expressions one = show(c, face(QQuaternion(), 0.0f, 6.0f));
        BrowRun m;
        m.o.mirror = true;
        {
            const TrackingFrame neutral = face(QQuaternion(), 0.0f, 0.0f);
            for (int i = 0; i < 45; ++i)
                m.h.solver.solve(&neutral, 1.0f / 30.0f, m.o);
        }
        const Expressions mirrored = show(m, face(QQuaternion(), 0.0f, 6.0f));
        BrowRun half;
        half.o.eyebrowStrength = 0.5f;
        start(half);
        half.o.eyebrowStrength = 0.5f;
        const Expressions halfRaise = show(half, face(QQuaternion(), 3.0f, 3.0f));
        BrowRun off;
        start(off);
        off.o.eyebrows = false;
        const float offMove = worst(show(off, face(QQuaternion(), 6.0f, 6.0f)));
        // Landmark noise (1.5 px per point, as in the jitter benchmark) on a relaxed face for 10 s, with 12
        // different noise sequences: the eyebrows stay still, while a real 5 mm raise under the same noise
        // still comes through.
        float noiseMax = 0.0f;
        float noisyRaise = 1.0f;
        constexpr unsigned kNoiseSeeds = 12;
        for (unsigned seed = 1; seed <= kNoiseSeeds; ++seed) {
            auto noisy = std::make_unique<BrowRun>(); // on the heap: this function's frame is large
            std::mt19937 browRng(seed);
            std::normal_distribution<float> browNoise(0.0f, 1.5f);
            auto jitter = [&](TrackingFrame f) {
                for (auto &pt : f.face->points)
                    pt += QVector3D(browNoise(browRng), browNoise(browRng), 0.0f);
                return f;
            };
            noisy->o.mirror = false;
            for (int i = 0; i < 45; ++i) {
                const TrackingFrame f = jitter(face(QQuaternion(), 0.0f, 0.0f));
                noisy->h.solver.solve(&f, 1.0f / 30.0f, noisy->o);
            }
            for (int i = 0; i < 300; ++i) {
                const TrackingFrame f = jitter(face(QQuaternion(), 0.0f, 0.0f));
                noisy->h.solver.solve(&f, 1.0f / 30.0f, noisy->o);
                noisy->h.solver.tick(1.0f / 30.0f);
                noiseMax = std::max(noiseMax, worst(noisy->h.solver.expressions()));
            }
            for (int i = 0; i < 30; ++i) {
                const TrackingFrame f = jitter(face(QQuaternion(), 5.0f, 5.0f));
                noisy->h.solver.solve(&f, 1.0f / 30.0f, noisy->o);
                noisy->h.solver.tick(1.0f / 30.0f);
            }
            noisyRaise = std::min(noisyRaise, noisy->h.solver.expressions().browUpLeft);
        }
        check(QStringLiteral("eyebrows: landmark noise does not make them twitch"),
              noiseMax < 0.1f && noisyRaise > 0.6f,
              QStringLiteral("relaxed face, 10 s of noise, %3 noise sequences: largest weight %1; 5 mm raise with noise: at least %2")
                  .arg(noiseMax, 0, 'f', 2).arg(noisyRaise, 0, 'f', 2).arg(kNoiseSeeds));

        check(QStringLiteral("eyebrows: each side, mirroring, strength and the switch"),
              one.browUpLeft > 0.9f && one.browUpRight < 0.05f && mirrored.browUpRight > 0.9f && mirrored.browUpLeft < 0.05f
                  && halfRaise.browUpLeft > 0.15f && halfRaise.browUpLeft < 0.4f && offMove == 0.0f,
              QStringLiteral("left raised: L %1 R %2; mirrored: L %3 R %4; 3 mm at half strength: %5; switched off: %6")
                  .arg(one.browUpLeft, 0, 'f', 2).arg(one.browUpRight, 0, 'f', 2).arg(mirrored.browUpLeft, 0, 'f', 2)
                  .arg(mirrored.browUpRight, 0, 'f', 2).arg(halfRaise.browUpLeft, 0, 'f', 2).arg(offMove, 0, 'f', 2));
    }

    out << passed << "/" << total << " passed\n";
    out.flush();
    return passed == total ? 0 : 1;
}

int runRenderTest(const QString &vrmPath, const QString &outPath, const QString &pose, QTextStream &out)
{
    constexpr int kSize = 900;
    QElapsedTimer timer;
    timer.start();
    QString error;
    const std::unique_ptr<VrmAvatar> avatar = VrmAvatar::load(vrmPath, &error);
    if (!avatar) {
        out << "load failed: " << error << "\n";
        return 2;
    }
    const qint64 loadMs = timer.elapsed();

    HumanoidRig rig;
    Expressions expressions;
    // "face": rest pose with the close torso camera, to compare against "look".
    if (pose == QLatin1String("look")) {
        // Eyes turned toward the avatar's left and a little up: checks eye bones / look-at expressions.
        constexpr float kLookYaw = 25.0f;
        constexpr float kLookPitch = 10.0f;
        expressions.lookYaw = kLookYaw;
        expressions.lookPitch = kLookPitch;
    }
    // "browsup" / "browsdown": the face close up with the eyebrows fully raised / lowered.
    if (pose == QLatin1String("browsup"))
        expressions.browUpLeft = expressions.browUpRight = 1.0f;
    if (pose == QLatin1String("browsdown"))
        expressions.browDownLeft = expressions.browDownRight = 1.0f;
    if (pose == QLatin1String("happy"))
        expressions.happy = 1.0f;
    if (pose == QLatin1String("sad"))
        expressions.sad = 1.0f;
    if (pose == QLatin1String("gaze")) {
        // The solver's tracked gaze for irises moved 15 degrees toward the subject's left and 10 up.
        TrackingFrame relaxed = buildFrame(captureRest(), QQuaternion());
        TrackingFrame shown = relaxed;
        for (int i : {468, 473})
            shown.face->points[static_cast<size_t>(i)] += QVector3D(3.24f, -2.17f, 0.0f);
        Harness h;
        h.run(relaxed, false);
        h.run(shown, false);
        expressions.lookYaw = h.solver.expressions().lookYaw;
        expressions.lookPitch = h.solver.expressions().lookPitch;
    }
    if (pose == QLatin1String("test")) {
        rig.setLocalRotation(Bone::LeftUpperArm, QQuaternion::fromAxisAndAngle(0.0f, 0.0f, -1.0f, 70.0f));
        rig.setLocalRotation(Bone::RightUpperArm, QQuaternion::fromAxisAndAngle(0.0f, 0.0f, 1.0f, 70.0f));
        // Right forearm swings forward 90 degrees at the elbow (in the upper arm's frame).
        rig.setLocalRotation(Bone::RightLowerArm, QQuaternion::fromAxisAndAngle(0.0f, 1.0f, 0.0f, 90.0f));
        rig.setLocalRotation(Bone::Head, QQuaternion::fromAxisAndAngle(0.0f, 1.0f, 0.0f, 20.0f));
        expressions.happy = 1.0f;
        expressions.aa = 0.5f;
    }
    if (pose == QLatin1String("seated")) {
        // The solver's seated pose for a person sitting still with the arms out of view (resting at the
        // sides), as the live app produces it.
        TrackingFrame frame = buildFrame(captureRest());
        for (int i = PoseIndex::LeftElbow; i < PoseIndex::LeftHip; ++i) // elbows, wrists, fingers
            frame.pose->image[static_cast<size_t>(i)].visibility = 0.0f;
        frame.leftHand.reset();
        frame.rightHand.reset();
        Harness h;
        h.run(frame, false, BodyMode::Seated);
        for (int i = 0; i < kBoneCount; ++i)
            rig.setLocalRotation(static_cast<Bone>(i), h.rig.localRotation(static_cast<Bone>(i)));
        rig.setHipsPosition(h.rig.hipsPosition());
    }
    if (pose == QLatin1String("leanforward") || pose == QLatin1String("leanback") || pose == QLatin1String("leanstill")) {
        // The solver's seated pose for a person leaning 15 cm toward the camera, 10 cm back, or sitting still.
        TrackingFrame frame = buildFrame(captureRest(), QQuaternion());
        for (int i = PoseIndex::LeftElbow; i < PoseIndex::LeftHip; ++i)
            frame.pose->image[static_cast<size_t>(i)].visibility = 0.0f;
        frame.leftHand.reset();
        frame.rightHand.reset();
        Harness h;
        h.run(frame, false, BodyMode::Seated);
        const float scale = pose == QLatin1String("leanforward") ? 1.0f / 0.85f : pose == QLatin1String("leanback") ? 1.0f / 1.1f : 1.0f;
        frame.face = buildFace(QQuaternion(), scale);
        h.run(frame, false, BodyMode::Seated);
        for (int i = 0; i < kBoneCount; ++i)
            rig.setLocalRotation(static_cast<Bone>(i), h.rig.localRotation(static_cast<Bone>(i)));
        rig.setHipsPosition(h.rig.hipsPosition());
    }
    if (pose == QLatin1String("armsup")) {
        // The solver's pose for a person with the left arm raised high and the right arm hanging down:
        // shows the collarbones' resting lift and their rise with the raised arm.
        Positions p = captureRest();
        auto swingArm = [&](bool leftSide, float degrees) {
            const Bone upper = leftSide ? Bone::LeftUpperArm : Bone::RightUpperArm;
            const QVector3D pivot = p.at(upper);
            const QQuaternion q = QQuaternion::fromAxisAndAngle(0.0f, 0.0f, 1.0f, leftSide ? degrees : -degrees);
            const int first = boneIndex(upper);
            for (int i = first + 1; i <= first + 2; ++i)
                p[static_cast<Bone>(i)] = pivot + q.rotatedVector(p.at(static_cast<Bone>(i)) - pivot);
            const int finger = boneIndex(leftSide ? Bone::LeftThumbProximal : Bone::RightThumbProximal);
            for (int i = finger; i < finger + 15; ++i)
                p[static_cast<Bone>(i)] = pivot + q.rotatedVector(p.at(static_cast<Bone>(i)) - pivot);
        };
        swingArm(true, 70.0f);   // 20 degrees short of straight up
        swingArm(false, -80.0f); // hanging
        Harness h;
        h.run(buildFrame(p), false);
        for (int i = 0; i < kBoneCount; ++i)
            rig.setLocalRotation(static_cast<Bone>(i), h.rig.localRotation(static_cast<Bone>(i)));
        rig.setHipsPosition(h.rig.hipsPosition());
    }
    if (pose == QLatin1String("swing")) {
        // Twist the hips back and forth for 3 s at 60 Hz, then stop mid-swing: hair and clothes
        // should trail the motion and every transform must stay finite.
        constexpr int kFrames = 180;
        constexpr float kDt = 1.0f / 60.0f;
        constexpr float kYawAmplitude = 35.0f;
        constexpr float kAngularFrequency = 4.0f;
        rig.setLocalRotation(Bone::LeftUpperArm, QQuaternion::fromAxisAndAngle(0.0f, 0.0f, -1.0f, 70.0f));
        rig.setLocalRotation(Bone::RightUpperArm, QQuaternion::fromAxisAndAngle(0.0f, 0.0f, 1.0f, 70.0f));
        for (int i = 0; i < kFrames; ++i) {
            const float yaw = kYawAmplitude * std::sin(static_cast<float>(i) * kDt * kAngularFrequency);
            rig.setLocalRotation(Bone::Hips, QQuaternion::fromAxisAndAngle(0.0f, 1.0f, 0.0f, yaw));
            avatar->update(rig, expressions, kDt);
        }
        bool finite = true;
        for (const QMatrix4x4 &m : avatar->worldMatrices())
            for (int k = 0; k < 16; ++k)
                finite = finite && std::isfinite(m.constData()[k]);
        out << "spring simulation after " << kFrames << " frames: " << (finite ? "all transforms finite" : "NON-FINITE TRANSFORMS") << "\n";
        if (!finite)
            return 6;
    } else {
        avatar->update(rig, expressions, 0.0f);
    }

    QSurfaceFormat format;
    format.setVersion(3, 3);
    format.setProfile(QSurfaceFormat::CoreProfile);
    format.setDepthBufferSize(24);
    QOpenGLContext context;
    context.setFormat(format);
    QOffscreenSurface surface;
    surface.setFormat(format);
    surface.create();
    if (!context.create() || !context.makeCurrent(&surface)) {
        out << "cannot create an OpenGL 3.3 context\n";
        return 3;
    }
    QOpenGLFramebufferObjectFormat fboFormat;
    fboFormat.setAttachment(QOpenGLFramebufferObject::CombinedDepthStencil);
    fboFormat.setSamples(4);
    int result = 0;
    {
        QOpenGLFramebufferObject fbo(kSize, kSize, fboFormat);
        fbo.bind();
        AvatarRenderer renderer;
        if (!renderer.initialize(&error)) {
            out << "shader error: " << error << "\n";
            result = 4;
        } else {
            renderer.setAvatar(avatar.get());
            auto *f = context.extraFunctions();
            f->glViewport(0, 0, kSize, kSize);
            f->glClearColor(0.11f, 0.12f, 0.14f, 1.0f);
            f->glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
            CameraControl view;
            if (pose.startsWith(QLatin1String("lean")))
                view.yawDeg = 75.0f; // from the side, to see the lean
            renderer.render(avatarCamera(*avatar, pose == QLatin1String("seated") || pose == QLatin1String("look") || pose == QLatin1String("face")
                                                          || pose.startsWith(QLatin1String("brows")) || pose.startsWith(QLatin1String("lean"))
                                                          || pose == QLatin1String("happy") || pose == QLatin1String("sad") || pose == QLatin1String("gaze") ? 1.0f : 0.0f,
                                         view, QSize(kSize, kSize)));
            renderer.clearAvatar();
            const QImage image = fbo.toImage();
            if (!image.save(outPath)) {
                out << "cannot write " << outPath << "\n";
                result = 5;
            }
        }
        fbo.release();
    }
    context.doneCurrent();
    out << "rendered " << avatar->title() << " (VRM " << (avatar->version() == VrmVersion::V0 ? "0.x" : "1.0") << ", look-at: "
        << avatar->lookAtDescription() << ", eyebrows: " << avatar->browDescription() << ", happy: "
        << (avatar->hasHappy() ? "yes" : "no") << ", sad: " << (avatar->hasSad() ? "yes" : "no") << ", "
        << avatar->model().nodes.size() << " nodes, " << avatar->materials().size() << " materials) load "
        << loadMs << " ms -> " << outPath << "\n";
    out.flush();
    return result;
}

int runCameraProbe(QTextStream &out)
{
    constexpr int kProbeTimeoutMs = 5000;
    const auto inputs = QMediaDevices::videoInputs();
    if (inputs.isEmpty()) {
        out << "no cameras found\n";
        return 1;
    }
    for (const QCameraDevice &device : inputs) {
        QCamera camera(device);
        QMediaCaptureSession session;
        QVideoSink sink;
        session.setCamera(&camera);
        session.setVideoSink(&sink);
        QEventLoop loop;
        QVideoFrame first;
        QObject::connect(&sink, &QVideoSink::videoFrameChanged, &loop, [&](const QVideoFrame &f) {
            if (f.isValid() && !first.isValid()) {
                first = f;
                loop.quit();
            }
        });
        QTimer::singleShot(kProbeTimeoutMs, &loop, &QEventLoop::quit);
        camera.start();
        loop.exec();
        camera.stop();

        out << device.description() << ": ";
        if (!first.isValid()) {
            out << "no frame within " << kProbeTimeoutMs << " ms\n";
            continue;
        }
        const QVideoFrameFormat fmt = first.surfaceFormat();
        out << first.width() << "x" << first.height()
            << " pixelFormat=" << QVideoFrameFormat::pixelFormatToString(fmt.pixelFormat())
            << " scanLines=" << (fmt.scanLineDirection() == QVideoFrameFormat::BottomToTop ? "BottomToTop" : "TopToBottom")
            << " formatRotation=" << static_cast<int>(fmt.rotation()) << " formatMirrored=" << fmt.isMirrored()
            << " frameRotation=" << static_cast<int>(first.rotation()) << " frameMirrored=" << first.mirrored() << "\n";
        out.flush();
    }
    return 0;
}

int runImageTest(const QString &imagePath, int frames, ExecutionDevice device, const QString &modelDir, bool seated,
                 QTextStream &out)
{
    QImage image(imagePath);
    if (image.isNull()) {
        out << "cannot read image " << imagePath << "\n";
        return 2;
    }
    image = image.convertToFormat(QImage::Format_RGB888);
    try {
        TrackingPipeline pipeline(modelDir, PoseModel::Full, device);
        TrackingFrame frame;
        StageTimings sum;
        for (int i = 0; i < frames; ++i) {
            PipelineOptions options;
            options.seatedHands = seated;
            frame = pipeline.process(image, options, i + 1);
            if (i > 0) { // skip warm-up
                sum.poseMs += frame.timings.poseMs;
                sum.handsMs += frame.timings.handsMs;
                sum.faceMs += frame.timings.faceMs;
            }
        }
        const float n = static_cast<float>(std::max(1, frames - 1));
        QJsonObject root;
        root[QStringLiteral("device")] = pipeline.device() == ExecutionDevice::DirectML ? "DirectML" : "CPU";
        root[QStringLiteral("size")] = QJsonArray{frame.width, frame.height};
        root[QStringLiteral("timingsMs")] = QJsonObject{{"pose", sum.poseMs / n}, {"hands", sum.handsMs / n}, {"face", sum.faceMs / n}};
        if (frame.pose) {
            QJsonArray img, world;
            for (int i = 0; i < PoseIndex::Count; ++i) {
                const auto &l = frame.pose->image[static_cast<size_t>(i)];
                img.append(QJsonArray{l.x, l.y, l.z, l.visibility});
                const auto &w = frame.pose->world[static_cast<size_t>(i)];
                world.append(QJsonArray{w.x(), w.y(), w.z()});
            }
            root[QStringLiteral("pose")] = QJsonObject{{"score", frame.pose->score}, {"image", img}, {"world", world}};
        }
        auto hand = [](const std::optional<HandResult> &h) -> QJsonValue {
            if (!h)
                return QJsonValue::Null;
            QJsonArray img;
            for (const auto &l : h->image)
                img.append(QJsonArray{l.x, l.y, l.z});
            return QJsonObject{{"score", h->score}, {"rightHandedness", h->rightHandedness}, {"image", img}};
        };
        root[QStringLiteral("leftHand")] = hand(frame.leftHand);
        root[QStringLiteral("rightHand")] = hand(frame.rightHand);
        if (frame.face) {
            QJsonArray pts;
            for (int i : {1, 33, 263, 10, 152, 13, 14, 61, 291})
                pts.append(QJsonArray{i, frame.face->points[static_cast<size_t>(i)].x() / frame.width,
                                      frame.face->points[static_cast<size_t>(i)].y() / frame.height});
            QJsonObject face{{"score", frame.face->score}, {"points", pts}};
            if (frame.face->blendshapes) {
                QJsonArray scores;
                for (float v : *frame.face->blendshapes)
                    scores.append(v);
                face[QStringLiteral("blendshapes")] = scores;
            }
            root[QStringLiteral("face")] = face;
        }
        if (!frame.error.isEmpty())
            root[QStringLiteral("error")] = frame.error;
        out << QJsonDocument(root).toJson(QJsonDocument::Compact) << "\n";
        out.flush();
        return frame.pose ? 0 : 1;
    } catch (const std::exception &e) {
        out << "pipeline error: " << e.what() << "\n";
        return 3;
    }
}

int runJitterBenchmark(QTextStream &out)
{
    out << "Jitter benchmark: 30 s of slow motion with MediaPipe-like noise (30 fps tracking, 60 fps render)\n"
        << "  flicks/min = sudden jumps the true motion does not have; shake = output path / true path (1.00 = none);\n"
        << "  lag = mean angle from the true pose\n\n";
    for (BodyMode mode : {BodyMode::FullBody, BodyMode::Seated}) {
        for (float smoothing : {0.0f, 0.5f, 1.0f}) {
            const JitterReport r = simulateJitter(mode, smoothing);
            out << (mode == BodyMode::Seated ? "Seated" : "Full body") << ", smoothing " << smoothing << "\n";
            auto row = [&](const char *name, const JitterStats &s) {
                out << QStringLiteral("  %1 flicks/min %2  shake %3  lag %4 deg\n")
                           .arg(QLatin1String(name), -8)
                           .arg(s.flicksPerMinute, 6, 'f', 1)
                           .arg(s.extraMotion, 5, 'f', 2)
                           .arg(s.lagDegrees, 5, 'f', 1);
            };
            row("forearm", r.forearm);
            row("hand", r.hand);
            row("finger", r.finger);
            row("head", r.head);
            const JitterReport fast = simulateJitter(mode, smoothing, 1.5f);
            out << QStringLiteral("  fast arm swing (1.5 Hz) lag %1 deg").arg(fast.forearm.lagDegrees, 0, 'f', 1) << "\n";
        }
    }
    out.flush();
    return 0;
}

namespace {

// Minimal RIFF/WAVE reader: 16-bit PCM, any rate and channel count, mixed to mono.
bool readWav(const QString &wavPath, std::vector<float> &mono, int &rate, int &channels, QTextStream &out)
{
    QFile file(wavPath);
    if (!file.open(QIODevice::ReadOnly)) {
        out << "cannot open " << wavPath << "\n";
        return false;
    }
    const QByteArray wav = file.readAll();
    auto u16 = [&](qsizetype o) { return static_cast<int>(static_cast<quint8>(wav[o]) | (static_cast<quint8>(wav[o + 1]) << 8)); };
    auto u32 = [&](qsizetype o) { return static_cast<qint64>(u16(o)) | (static_cast<qint64>(u16(o + 2)) << 16); };
    if (wav.size() < 12 || !wav.startsWith("RIFF") || wav.mid(8, 4) != "WAVE") {
        out << "not a WAV file\n";
        return false;
    }
    channels = 0;
    rate = 0;
    int bits = 0;
    qsizetype dataStart = -1, dataSize = 0;
    for (qsizetype o = 12; o + 8 <= wav.size();) {
        const QByteArray id = wav.mid(o, 4);
        const qint64 size = u32(o + 4);
        if (id == "fmt " && o + 24 <= wav.size()) {
            channels = u16(o + 10);
            rate = static_cast<int>(u32(o + 12));
            bits = u16(o + 22);
        } else if (id == "data") {
            dataStart = o + 8;
            dataSize = std::min<qsizetype>(size, wav.size() - dataStart);
            break;
        }
        o += 8 + size + (size & 1);
    }
    if (dataStart < 0 || bits != 16 || channels < 1 || rate <= 0) {
        out << "only 16-bit PCM WAV files are supported\n";
        return false;
    }
    const qsizetype frames = dataSize / (2 * channels);
    mono.assign(static_cast<size_t>(frames), 0.0f);
    for (qsizetype f = 0; f < frames; ++f) {
        float sum = 0.0f;
        for (int c = 0; c < channels; ++c)
            sum += static_cast<float>(static_cast<qint16>(u16(dataStart + (f * channels + c) * 2))) / 32768.0f;
        mono[static_cast<size_t>(f)] = sum / static_cast<float>(channels);
    }
    return true;
}

} // namespace

int runVoiceFile(const QString &wavPath, const QString &calibrationWav, QTextStream &out)
{
    std::vector<float> mono;
    int rate = 0, channels = 0;
    if (!readWav(wavPath, mono, rate, channels, out))
        return 2;
    const qsizetype frames = static_cast<qsizetype>(mono.size());
    out << wavPath << ": " << rate << " Hz, " << channels << " channel(s), " << QString::number(static_cast<double>(frames) / rate, 'f', 2) << " s\n";

    // Print one line per stretch of speech: start, length, mouth level and the dominant vowel.
    VoiceAnalyzer analyzer;
    if (!calibrationWav.isEmpty()) {
        std::vector<float> calib;
        int calibRate = 0, calibChannels = 0;
        if (!readWav(calibrationWav, calib, calibRate, calibChannels, out))
            return 2;
        VoiceAnalyzer calibrator;
        VoiceAnalyzer::VowelSet vowels{};
        int found = 0;
        bool wasSpeaking = false;
        const size_t step = static_cast<size_t>(calibRate / 100);
        for (size_t i = 0; i + step <= calib.size() && found < VowelCount; i += step) {
            calibrator.push(std::span<const float>(calib.data() + i, step), calibRate);
            const bool speaking = calibrator.state().speaking;
            if (speaking && !wasSpeaking)
                calibrator.beginCapture();
            if (!speaking && wasSpeaking) {
                const int heard = calibrator.capturedFrames();
                const auto shape = calibrator.endCapture();
                out << "  calibration speech " << QString::number(static_cast<double>(i) / calibRate, 'f', 2) << " s: "
                    << heard << " voiced frames" << (shape ? "" : " (too few, skipped)") << '\n';
                if (shape)
                    vowels[static_cast<size_t>(found++)] = *shape;
            }
            wasSpeaking = speaking;
        }
        if (found < VowelCount) {
            out << "calibration file: found " << found << " of 5 vowels\n";
            return 2;
        }
        int a = 0, b = 0;
        const float alike = VoiceAnalyzer::closestPair(vowels, &a, &b);
        out << "calibrated from " << calibrationWav << " (most alike pair: " << "aiueo"[a] << "/" << "aiueo"[b]
            << ", correlation " << QString::number(alike, 'f', 2) << ")\n";
        analyzer.setPersonalVowels(vowels);
    }
    const char *names = "aiueo";
    const size_t chunk = static_cast<size_t>(rate / 100);
    bool wasSpeaking = false;
    double start = 0.0;
    std::array<float, VowelCount> sum{};
    float levelSum = 0.0f;
    int n = 0;
    std::vector<float> f1s, f2s;
    auto flush = [&](double end) {
        const auto best = static_cast<int>(std::max_element(sum.begin(), sum.end()) - sum.begin());
        QString shares;
        for (int v = 0; v < VowelCount; ++v)
            shares += QStringLiteral("%1 %2  ").arg(QLatin1Char(names[v])).arg(n ? sum[static_cast<size_t>(v)] / static_cast<float>(n) : 0.0f, 0, 'f', 2);
        auto median = [](std::vector<float> v) {
            if (v.empty())
                return 0.0f;
            std::nth_element(v.begin(), v.begin() + static_cast<std::ptrdiff_t>(v.size() / 2), v.end());
            return v[v.size() / 2];
        };
        out << QStringLiteral("  %1-%2 s  speech, level %3, mostly '%4'   (%5)  median F1 %6 F2 %7 Hz\n")
                   .arg(start, 5, 'f', 2).arg(end, 5, 'f', 2).arg(n ? levelSum / static_cast<float>(n) : 0.0f, 0, 'f', 2)
                   .arg(QLatin1Char(names[best])).arg(shares.trimmed()).arg(median(f1s), 0, 'f', 0).arg(median(f2s), 0, 'f', 0);
    };
    for (size_t i = 0; i + chunk <= mono.size(); i += chunk) {
        analyzer.push(std::span<const float>(mono.data() + i, chunk), rate);
        const VoiceState &s = analyzer.state();
        const double t = static_cast<double>(i + chunk) / rate;
        if (s.speaking && !wasSpeaking) {
            start = t;
            sum = {};
            levelSum = 0.0f;
            n = 0;
            f1s.clear();
            f2s.clear();
        }
        if (s.speaking) {
            for (int v = 0; v < VowelCount; ++v)
                sum[static_cast<size_t>(v)] += s.vowels[static_cast<size_t>(v)] * s.level;
            levelSum += s.level;
            ++n;
            if (s.formant1Hz > 0.0f && (f1s.empty() || f1s.back() != s.formant1Hz || f2s.back() != s.formant2Hz)) {
                f1s.push_back(s.formant1Hz);
                f2s.push_back(s.formant2Hz);
            }
        }
        if (!s.speaking && wasSpeaking)
            flush(t);
        wasSpeaking = s.speaking;
    }
    if (wasSpeaking)
        flush(static_cast<double>(mono.size()) / rate);
    out.flush();
    return 0;
}

int runMicrophoneProbe(QTextStream &out)
{
    // Opens each microphone for one second and reports its format and level. Nothing is recorded or stored.
    const QList<QAudioDevice> inputs = QMediaDevices::audioInputs();
    if (inputs.isEmpty()) {
        out << "no microphones found\n";
        return 1;
    }
    const QByteArray defaultId = QMediaDevices::defaultAudioInput().id();
    int opened = 0;
    for (const QAudioDevice &device : inputs) {
        MicrophoneInput mic;
        QString error;
        out << (device.id() == defaultId ? "* " : "  ") << device.description() << ": ";
        if (!mic.start(device, &error)) {
            out << "FAILED (" << error << ")\n";
            continue;
        }
        float peakDb = -120.0f;
        QEventLoop loop;
        QTimer sample;
        QObject::connect(&sample, &QTimer::timeout, &loop, [&] { peakDb = std::max(peakDb, mic.voice().loudnessDb); });
        sample.start(20);
        QTimer::singleShot(1000, &loop, &QEventLoop::quit);
        loop.exec();
        ++opened;
        out << "opened, loudest 25 ms in 1 s: " << QString::number(peakDb, 'f', 1) << " dBFS, room noise "
            << QString::number(mic.voice().noiseFloorDb, 'f', 1) << " dBFS\n";
        out.flush();
    }
    return opened > 0 ? 0 : 1;
}
