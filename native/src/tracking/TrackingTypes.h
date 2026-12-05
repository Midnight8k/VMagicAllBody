#pragma once

#include <QMetaType>
#include <QString>
#include <QVector3D>

#include <array>
#include <optional>

// Image landmark: x, y normalized to [0,1] of the full camera image; z in the same scale as x.
struct Landmark
{
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;
    float visibility = 1.0f;
};

namespace PoseIndex {
enum : int {
    Nose = 0,
    LeftEye = 2,
    RightEye = 5,
    LeftEar = 7,
    RightEar = 8,
    LeftShoulder = 11,
    RightShoulder = 12,
    LeftElbow = 13,
    RightElbow = 14,
    LeftWrist = 15,
    RightWrist = 16,
    LeftPinky = 17,
    RightPinky = 18,
    LeftIndex = 19,
    RightIndex = 20,
    LeftHip = 23,
    RightHip = 24,
    LeftKnee = 25,
    RightKnee = 26,
    LeftAnkle = 27,
    RightAnkle = 28,
    LeftHeel = 29,
    RightHeel = 30,
    LeftFootIndex = 31,
    RightFootIndex = 32,
    Count = 33,
};
}

constexpr int kHandLandmarkCount = 21;
// Face mesh with irises: 468 mesh points, then 468-472 the subject's right iris (centre first) and
// 473-477 the left iris.
constexpr int kFaceLandmarkCount = 478;

// MediaPipe face blendshapes (ARKit-style names; Left / Right are the subject's own sides), in the
// order the blendshape model outputs them.
namespace FaceBlend {
enum : int {
    Neutral, BrowDownLeft, BrowDownRight, BrowInnerUp, BrowOuterUpLeft, BrowOuterUpRight, CheekPuff,
    CheekSquintLeft, CheekSquintRight, EyeBlinkLeft, EyeBlinkRight, EyeLookDownLeft, EyeLookDownRight,
    EyeLookInLeft, EyeLookInRight, EyeLookOutLeft, EyeLookOutRight, EyeLookUpLeft, EyeLookUpRight,
    EyeSquintLeft, EyeSquintRight, EyeWideLeft, EyeWideRight, JawForward, JawLeft, JawOpen, JawRight,
    MouthClose, MouthDimpleLeft, MouthDimpleRight, MouthFrownLeft, MouthFrownRight, MouthFunnel, MouthLeft,
    MouthLowerDownLeft, MouthLowerDownRight, MouthPressLeft, MouthPressRight, MouthPucker, MouthRight,
    MouthRollLower, MouthRollUpper, MouthShrugLower, MouthShrugUpper, MouthSmileLeft, MouthSmileRight,
    MouthStretchLeft, MouthStretchRight, MouthUpperUpLeft, MouthUpperUpRight, NoseSneerLeft, NoseSneerRight,
    Count,
};
}
constexpr int kFaceBlendshapeCount = FaceBlend::Count;

struct PoseResult
{
    std::array<Landmark, PoseIndex::Count> image{};
    // Metric 3D landmarks (metres), origin at the hip centre; x right, y down, z away from camera.
    std::array<QVector3D, PoseIndex::Count> world{};
    float score = 0.0f;
};

struct HandResult
{
    std::array<Landmark, kHandLandmarkCount> image{};
    // Metric 3D landmarks (metres) around the hand centre; same axes as PoseResult::world.
    std::array<QVector3D, kHandLandmarkCount> world{};
    float score = 0.0f;
    // Landmark model's handedness: probability that this is the person's right hand, for an image that
    // is not mirrored (as the camera delivers it). Measured: about 0.96 for right hands, 0.02 for left.
    float rightHandedness = 0.5f;
};

struct FaceResult
{
    // Camera-image pixels: x right, y down, z away from camera (same pixel scale as x).
    std::array<QVector3D, kFaceLandmarkCount> points{};
    // Expression scores in [0,1] from the blendshape model (indexed by FaceBlend), when it ran.
    std::optional<std::array<float, kFaceBlendshapeCount>> blendshapes = std::nullopt;
    float score = 0.0f;
};

enum class BodySide { Left, Right };

struct StageTimings
{
    float poseMs = 0.0f;
    float handsMs = 0.0f;
    float faceMs = 0.0f;
    float totalMs = 0.0f;
};

// Everything the tracker produced for one camera frame. Hands are keyed by the *person's* side.
struct TrackingFrame
{
    qint64 frameIndex = 0;
    int width = 0;
    int height = 0;
    std::optional<PoseResult> pose = std::nullopt;
    std::optional<HandResult> leftHand = std::nullopt;
    std::optional<HandResult> rightHand = std::nullopt;
    std::optional<FaceResult> face = std::nullopt;
    StageTimings timings;
    // Inference failures in this frame (empty when every stage ran), e.g. "pose: <ONNX Runtime message>".
    QString error;
};

Q_DECLARE_METATYPE(TrackingFrame)
