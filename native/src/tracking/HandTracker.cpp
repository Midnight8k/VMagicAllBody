#include "tracking/HandTracker.h"

#include "tracking/LandmarkStage.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <numbers>

namespace {

// hand_landmark_cpu.pbtxt
constexpr int kInputSize = 224;
constexpr float kPresenceThreshold = 0.5f;
constexpr std::array<int, 4> kOutputs{0, 1, 2, 3}; // landmarks, hand flag, handedness, world landmarks
// hand_landmarks_from_pose_to_recrop_roi.pbtxt
constexpr float kPoseRoiScale = 2.7f;
constexpr float kPoseRoiShiftY = -0.1f;
constexpr float kPoseVisibility = 0.5f;
// Below this wrist-to-knuckle box size (pixels) the hand is too small to track meaningfully.
constexpr float kMinPoseHandBoxPx = 4.0f;
// hand_landmark_landmarks_to_roi.pbtxt / hand_landmarks_to_rect_calculator.cc
constexpr float kTrackRoiScale = 2.0f;
constexpr float kTrackRoiShiftY = -0.1f;
constexpr std::array<int, 12> kRoiSubset{0, 1, 2, 3, 5, 6, 9, 10, 13, 14, 17, 18};
// If the tracked wrist drifts this far (in ROI widths) from the pose wrist, re-seed from the pose.
constexpr float kMaxWristDrift = 0.6f;

constexpr float kHalfPi = std::numbers::pi_v<float> / 2.0f;

Roi roiFromLandmarks(const std::array<Landmark, kHandLandmarkCount> &lm, int width, int height)
{
    auto px = [&](int i) { return QPointF(lm[static_cast<size_t>(i)].x * width, lm[static_cast<size_t>(i)].y * height); };
    const QPointF wrist = px(0);
    const QPointF mid = ((px(5) + px(13)) / 2.0 + px(9)) / 2.0;
    const float rotation = rotationFromPoints(static_cast<float>(wrist.x()), static_cast<float>(wrist.y()),
                                              static_cast<float>(mid.x()), static_cast<float>(mid.y()), kHalfPi);
    const float c = std::cos(-rotation);
    const float s = std::sin(-rotation);
    float minX = std::numeric_limits<float>::max(), minY = minX;
    float maxX = std::numeric_limits<float>::lowest(), maxY = maxX;
    for (int i : kRoiSubset) {
        const QPointF p = px(i);
        const float rx = static_cast<float>(p.x()) * c - static_cast<float>(p.y()) * s;
        const float ry = static_cast<float>(p.x()) * s + static_cast<float>(p.y()) * c;
        minX = std::min(minX, rx);
        maxX = std::max(maxX, rx);
        minY = std::min(minY, ry);
        maxY = std::max(maxY, ry);
    }
    const float rcx = (minX + maxX) / 2.0f;
    const float rcy = (minY + maxY) / 2.0f;
    const float cr = std::cos(rotation);
    const float sr = std::sin(rotation);
    const float cx = rcx * cr - rcy * sr;
    const float cy = rcx * sr + rcy * cr;
    const Roi roi{cx / width, cy / height, (maxX - minX) / width, (maxY - minY) / height, rotation};
    return transformRoi(roi, width, height, kTrackRoiScale, kTrackRoiScale, 0.0f, kTrackRoiShiftY, true);
}

} // namespace

HandTracker::HandTracker(InferenceContext &context, const QString &landmarkPath, ExecutionDevice device, BodySide side)
    : m_model(context.load(landmarkPath, device))
    , m_side(side)
{
}

std::optional<Roi> HandTracker::roiFromPose(const PoseResult &pose, int width, int height) const
{
    const bool left = m_side == BodySide::Left;
    const auto &w = pose.image[left ? PoseIndex::LeftWrist : PoseIndex::RightWrist];
    const auto &p = pose.image[left ? PoseIndex::LeftPinky : PoseIndex::RightPinky];
    const auto &i = pose.image[left ? PoseIndex::LeftIndex : PoseIndex::RightIndex];
    if (w.visibility < kPoseVisibility)
        return std::nullopt;
    const float xw = w.x * width, yw = w.y * height;
    const float xm = (2.0f * i.x + p.x) / 3.0f * width;
    const float ym = (2.0f * i.y + p.y) / 3.0f * height;
    const float box = 2.0f * std::hypot(xm - xw, ym - yw);
    if (box < kMinPoseHandBoxPx)
        return std::nullopt;
    const Roi roi{xm / width, ym / height, box / width, box / height, rotationFromPoints(xw, yw, xm, ym, kHalfPi)};
    return transformRoi(roi, width, height, kPoseRoiScale, kPoseRoiScale, 0.0f, kPoseRoiShiftY, true);
}

std::optional<HandResult> HandTracker::probe(const RgbView &image, const Roi &roi, QString *error)
{
    if (!runOnRoi(*m_model, image, roi, kInputSize, kOutputs, m_input, m_outputs, error))
        return std::nullopt;
    const auto &raw = m_outputs[0];
    const auto &world = m_outputs[3];
    const float presence = m_outputs[1].empty() ? 0.0f : m_outputs[1][0];
    if (raw.size() < static_cast<size_t>(kHandLandmarkCount) * 3 || world.size() < static_cast<size_t>(kHandLandmarkCount) * 3
        || presence < kPresenceThreshold)
        return std::nullopt;

    HandResult result;
    result.score = presence;
    result.rightHandedness = m_outputs[2].empty() ? 0.5f : m_outputs[2][0];
    for (int i = 0; i < kHandLandmarkCount; ++i) {
        const auto idx = static_cast<size_t>(i) * 3;
        result.image[static_cast<size_t>(i)] = projectLandmark(roi, raw.data() + idx, kInputSize, image.width, image.height);
        result.world[static_cast<size_t>(i)] = worldFromRoi(roi, world.data() + idx);
    }
    return result;
}

void HandTracker::adopt(const HandResult &hand, int imageWidth, int imageHeight)
{
    m_lastWrist = QPointF(hand.image[0].x, hand.image[0].y);
    m_roi = roiFromLandmarks(hand.image, imageWidth, imageHeight);
}

std::optional<HandResult> HandTracker::process(const RgbView &image, const PoseResult *pose, QString *error)
{
    std::optional<Roi> poseRoi = pose ? roiFromPose(*pose, image.width, image.height) : std::nullopt;
    Roi roi;
    if (m_roi) {
        roi = *m_roi;
        if (m_poseResync && poseRoi && pose) {
            const auto &w = pose->image[m_side == BodySide::Left ? PoseIndex::LeftWrist : PoseIndex::RightWrist];
            const float drift = static_cast<float>(std::hypot(w.x - m_lastWrist.x(), (w.y - m_lastWrist.y())
                                                              * image.height / static_cast<float>(image.width)));
            if (drift > kMaxWristDrift * roi.width)
                roi = *poseRoi;
        }
    } else if (poseRoi) {
        roi = *poseRoi;
    } else {
        return std::nullopt;
    }

    std::optional<HandResult> result = probe(image, roi, error);
    if (result)
        adopt(*result, image.width, image.height);
    else
        m_roi.reset();
    return result;
}
