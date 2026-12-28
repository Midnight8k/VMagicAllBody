#include "tracking/FaceTracker.h"

#include "tracking/LandmarkStage.h"

#include <QFileInfo>

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>

namespace {

// face_landmarker.task: face_landmarks_detector (478 points with irises)
constexpr int kInputSize = 256;
constexpr float kPresenceThreshold = 0.5f;
constexpr int kMaxCropSamples = 3;
constexpr std::array<int, 2> kOutputs{0, 1}; // landmarks, face flag (logit)
// face_blendshapes_graph.cc: the blendshape model reads these 146 mesh points, as image pixels (x, y).
constexpr std::array<int, 146> kBlendshapePoints = {
    0,   1,   4,   5,   6,   7,   8,   10,  13,  14,  17,  21,  33,  37,  39,  40,  46,  52,  53,  54,  55,  58,
    61,  63,  65,  66,  67,  70,  78,  80,  81,  82,  84,  87,  88,  91,  93,  95,  103, 105, 107, 109, 127, 132,
    133, 136, 144, 145, 146, 148, 149, 150, 152, 153, 154, 155, 157, 158, 159, 160, 161, 162, 163, 168, 172, 173,
    176, 178, 181, 185, 191, 195, 197, 234, 246, 249, 251, 263, 267, 269, 270, 276, 282, 283, 284, 285, 288, 291,
    293, 295, 296, 297, 300, 308, 310, 311, 312, 314, 317, 318, 321, 323, 324, 332, 334, 336, 338, 356, 361, 362,
    365, 373, 374, 375, 377, 378, 379, 380, 381, 382, 384, 385, 386, 387, 388, 389, 390, 397, 398, 400, 402, 405,
    409, 415, 454, 466, 468, 469, 470, 471, 472, 473, 474, 475, 476, 477};
constexpr std::array<int, 1> kBlendshapeOutputs{0};
// face_landmark_landmarks_to_roi.pbtxt
constexpr int kRotStart = 33;  // subject's right eye, outer corner
constexpr int kRotEnd = 263;   // subject's left eye, outer corner
constexpr float kTrackRoiScale = 1.5f;
// Seeding from pose face keypoints (0..10). Holistic uses 3.0 plus a face re-detector; without the
// re-detector we go straight to the landmark model, which expects ~1.5x a face box. The keypoint box
// spans ear to ear, roughly one face width.
constexpr int kPoseFaceLast = 10;
constexpr float kPoseRoiScale = 1.7f;
constexpr float kPoseVisibility = 0.5f;

Roi boxRoi(float minX, float minY, float maxX, float maxY, float rotation, int width, int height, float scale)
{
    const Roi roi{(minX + maxX) / 2.0f / width, (minY + maxY) / 2.0f / height, (maxX - minX) / width,
                  (maxY - minY) / height, rotation};
    return transformRoi(roi, width, height, scale, scale, 0.0f, 0.0f, true);
}

} // namespace

FaceTracker::FaceTracker(InferenceContext &context, const QString &landmarkPath, const QString &blendshapePath,
                         ExecutionDevice device)
    : m_model(context.load(landmarkPath, device))
{
    // A tiny model (146 points in, 52 scores out): one CPU thread runs it in well under a millisecond.
    if (!blendshapePath.isEmpty() && QFileInfo::exists(blendshapePath))
        m_blendshapes = context.load(blendshapePath, ExecutionDevice::Cpu, 1);
}

std::optional<FaceResult> FaceTracker::process(const RgbView &image, const PoseResult *pose, QString *error)
{
    const int W = image.width;
    const int H = image.height;
    if (!m_roi) {
        if (!pose)
            return std::nullopt;
        const auto &nose = pose->image[PoseIndex::Nose];
        const auto &re = pose->image[PoseIndex::RightEye];
        const auto &le = pose->image[PoseIndex::LeftEye];
        if (nose.visibility < kPoseVisibility || re.visibility < kPoseVisibility || le.visibility < kPoseVisibility)
            return std::nullopt;
        float minX = std::numeric_limits<float>::max(), minY = minX;
        float maxX = std::numeric_limits<float>::lowest(), maxY = maxX;
        for (int i = 0; i <= kPoseFaceLast; ++i) {
            const auto &lm = pose->image[static_cast<size_t>(i)];
            minX = std::min(minX, lm.x * W);
            maxX = std::max(maxX, lm.x * W);
            minY = std::min(minY, lm.y * H);
            maxY = std::max(maxY, lm.y * H);
        }
        const float rotation = rotationFromPoints(re.x * W, re.y * H, le.x * W, le.y * H, 0.0f);
        m_roi = boxRoi(minX, minY, maxX, maxY, rotation, W, H, kPoseRoiScale);
    }

    const Roi roi = *m_roi;
    // A face larger than the model's input is shrunk: average the pixels, or the eyelids and irises jitter.
    const float shrink = roi.width * static_cast<float>(W) / static_cast<float>(kInputSize);
    const int samples = std::clamp(static_cast<int>(std::lround(shrink)), 1, kMaxCropSamples);
    if (!runOnRoi(*m_model, image, roi, kInputSize, kOutputs, m_input, m_outputs, error, samples)) {
        m_roi.reset();
        return std::nullopt;
    }
    const auto &raw = m_outputs[0];
    const float presence = m_outputs[1].empty() ? 0.0f : sigmoid(m_outputs[1][0]);
    if (raw.size() < static_cast<size_t>(kFaceLandmarkCount) * 3 || presence < kPresenceThreshold) {
        m_roi.reset();
        return std::nullopt;
    }

    FaceResult result;
    result.score = presence;
    float minX = std::numeric_limits<float>::max(), minY = minX;
    float maxX = std::numeric_limits<float>::lowest(), maxY = maxX;
    for (int i = 0; i < kFaceLandmarkCount; ++i) {
        const Landmark lm = projectLandmark(roi, raw.data() + static_cast<size_t>(i) * 3, kInputSize, W, H);
        const float x = lm.x * W;
        const float y = lm.y * H;
        result.points[static_cast<size_t>(i)] = QVector3D(x, y, lm.z * W);
        minX = std::min(minX, x);
        maxX = std::max(maxX, x);
        minY = std::min(minY, y);
        maxY = std::max(maxY, y);
    }
    if (m_blendshapes) {
        m_blendInput.resize(kBlendshapePoints.size() * 2);
        for (size_t i = 0; i < kBlendshapePoints.size(); ++i) {
            const QVector3D &p = result.points[static_cast<size_t>(kBlendshapePoints[i])];
            m_blendInput[i * 2] = p.x();
            m_blendInput[i * 2 + 1] = p.y();
        }
        QString blendError;
        if (m_blendshapes->run(m_blendInput, kBlendshapeOutputs, m_blendOutputs, &blendError)
            && m_blendOutputs[0].size() >= static_cast<size_t>(kFaceBlendshapeCount)) {
            std::array<float, kFaceBlendshapeCount> scores{};
            for (int i = 0; i < kFaceBlendshapeCount; ++i)
                scores[static_cast<size_t>(i)] = std::clamp(m_blendOutputs[0][static_cast<size_t>(i)], 0.0f, 1.0f);
            result.blendshapes = scores;
        } else if (error && !blendError.isEmpty()) {
            *error = QStringLiteral("blendshapes: ") + blendError;
        }
    }
    const QVector3D &a = result.points[kRotStart];
    const QVector3D &b = result.points[kRotEnd];
    const float rotation = rotationFromPoints(a.x(), a.y(), b.x(), b.y(), 0.0f);
    m_roi = boxRoi(minX, minY, maxX, maxY, rotation, W, H, kTrackRoiScale);
    return result;
}
