#include "tracking/PoseTracker.h"

#include "tracking/LandmarkStage.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>

namespace {

// pose_detection_cpu.pbtxt
constexpr int kDetectorSize = 224;
constexpr int kNumBoxes = 2254;
constexpr int kNumCoords = 12;
constexpr int kNumKeypoints = 4;
constexpr float kScoreClip = 100.0f;
constexpr float kMinScore = 0.5f;
constexpr float kNmsIou = 0.3f;
// pose_landmark_by_roi_cpu.pbtxt
constexpr int kLandmarkSize = 256;
constexpr int kLandmarkCount = 39; // 33 pose + 2 auxiliary (ROI) + 4 unused
constexpr int kAuxCenter = 33;
constexpr int kAuxScale = 34;
constexpr float kPresenceThreshold = 0.5f;
// pose_detection_to_roi.pbtxt / pose_landmarks_to_roi.pbtxt
constexpr float kRoiScale = 1.25f;

constexpr std::array<int, 2> kDetectorOutputs{0, 1};   // regressors, classificators
constexpr std::array<int, 3> kLandmarkOutputs{0, 1, 4}; // landmarks, pose flag, world landmarks

// SsdAnchorsCalculator with the pose detector options (fixed anchor size, 2 anchors per layer).
std::vector<QPointF> generateAnchors()
{
    constexpr std::array<int, 5> strides{8, 16, 32, 32, 32};
    std::vector<QPointF> anchors;
    anchors.reserve(kNumBoxes);
    size_t layer = 0;
    while (layer < strides.size()) {
        size_t last = layer;
        int perCell = 0;
        while (last < strides.size() && strides[last] == strides[layer]) {
            perCell += 2; // aspect ratio 1.0 + interpolated scale
            ++last;
        }
        const int fm = static_cast<int>(std::ceil(static_cast<float>(kDetectorSize) / static_cast<float>(strides[layer])));
        for (int y = 0; y < fm; ++y) {
            for (int x = 0; x < fm; ++x) {
                for (int k = 0; k < perCell; ++k)
                    anchors.emplace_back((x + 0.5) / fm, (y + 0.5) / fm);
            }
        }
        layer = last;
    }
    return anchors;
}

struct Detection
{
    float score = 0.0f;
    float cx = 0.0f, cy = 0.0f, w = 0.0f, h = 0.0f;
    std::array<QPointF, kNumKeypoints> keypoints{};
};

float iou(const Detection &a, const Detection &b)
{
    const float ix = std::max(0.0f, std::min(a.cx + a.w / 2, b.cx + b.w / 2) - std::max(a.cx - a.w / 2, b.cx - b.w / 2));
    const float iy = std::max(0.0f, std::min(a.cy + a.h / 2, b.cy + b.h / 2) - std::max(a.cy - a.h / 2, b.cy - b.h / 2));
    const float inter = ix * iy;
    const float uni = a.w * a.h + b.w * b.h - inter;
    return uni > 0.0f ? inter / uni : 0.0f;
}

Roi alignedRoi(QPointF centerPx, QPointF scalePx, int width, int height)
{
    const float size = 2.0f * static_cast<float>(std::hypot(scalePx.x() - centerPx.x(), scalePx.y() - centerPx.y()));
    const float rotation = rotationFromPoints(static_cast<float>(centerPx.x()), static_cast<float>(centerPx.y()),
                                              static_cast<float>(scalePx.x()), static_cast<float>(scalePx.y()),
                                              std::numbers::pi_v<float> / 2.0f);
    const Roi roi{static_cast<float>(centerPx.x()) / width, static_cast<float>(centerPx.y()) / height,
                  size / width, size / height, rotation};
    return transformRoi(roi, width, height, kRoiScale, kRoiScale, 0.0f, 0.0f, true);
}

} // namespace

PoseTracker::PoseTracker(InferenceContext &context, const QString &detectorPath, const QString &landmarkPath,
                         ExecutionDevice device)
    : m_detector(context.load(detectorPath, device))
    , m_landmarks(context.load(landmarkPath, device))
    , m_anchors(generateAnchors())
{
}

std::optional<Roi> PoseTracker::detect(const RgbView &image, QString *error)
{
    const Roi frame = letterboxRoi(image.width, image.height);
    m_input.resize(static_cast<size_t>(kDetectorSize) * kDetectorSize * 3);
    cropToTensor(image, frame, kDetectorSize, TensorRange::MinusOneToOne, m_input.data());
    if (!m_detector->run(m_input, kDetectorOutputs, m_outputs, error))
        return std::nullopt;
    const auto &boxes = m_outputs[0];
    const auto &scores = m_outputs[1];
    if (boxes.size() != static_cast<size_t>(kNumBoxes) * kNumCoords || scores.size() != static_cast<size_t>(kNumBoxes)
        || m_anchors.size() != static_cast<size_t>(kNumBoxes)) {
        if (error)
            *error = QStringLiteral("unexpected pose detector output shape");
        return std::nullopt;
    }

    std::vector<Detection> candidates;
    for (int i = 0; i < kNumBoxes; ++i) {
        const float score = sigmoid(std::clamp(scores[static_cast<size_t>(i)], -kScoreClip, kScoreClip));
        if (score < kMinScore)
            continue;
        const float *r = boxes.data() + static_cast<size_t>(i) * kNumCoords;
        const QPointF &anchor = m_anchors[static_cast<size_t>(i)];
        Detection d;
        d.score = score;
        d.cx = r[0] / kDetectorSize + static_cast<float>(anchor.x());
        d.cy = r[1] / kDetectorSize + static_cast<float>(anchor.y());
        d.w = r[2] / kDetectorSize;
        d.h = r[3] / kDetectorSize;
        for (int k = 0; k < kNumKeypoints; ++k)
            d.keypoints[static_cast<size_t>(k)] = QPointF(r[4 + 2 * k] / kDetectorSize + anchor.x(),
                                                          r[5 + 2 * k] / kDetectorSize + anchor.y());
        candidates.push_back(d);
    }
    if (candidates.empty())
        return std::nullopt;

    // Weighted NMS, keeping only the strongest cluster (single-person tracking).
    const auto best = std::max_element(candidates.begin(), candidates.end(),
                                       [](const Detection &a, const Detection &b) { return a.score < b.score; });
    const Detection top = *best;
    float total = 0.0f;
    std::array<QPointF, kNumKeypoints> keypoints{};
    for (const auto &d : candidates) {
        if (iou(top, d) <= kNmsIou)
            continue;
        total += d.score;
        for (int k = 0; k < kNumKeypoints; ++k)
            keypoints[static_cast<size_t>(k)] += d.keypoints[static_cast<size_t>(k)] * d.score;
    }
    for (auto &kp : keypoints)
        kp /= total;

    const QPointF center = projectToImage(frame, static_cast<float>(keypoints[0].x()), static_cast<float>(keypoints[0].y()),
                                          image.width, image.height);
    const QPointF scale = projectToImage(frame, static_cast<float>(keypoints[1].x()), static_cast<float>(keypoints[1].y()),
                                         image.width, image.height);
    return alignedRoi(QPointF(center.x() * image.width, center.y() * image.height),
                      QPointF(scale.x() * image.width, scale.y() * image.height), image.width, image.height);
}

std::optional<PoseResult> PoseTracker::process(const RgbView &image, QString *error)
{
    if (!m_roi) {
        m_roi = detect(image, error);
        if (!m_roi)
            return std::nullopt;
    }
    const Roi roi = *m_roi;
    if (!runOnRoi(*m_landmarks, image, roi, kLandmarkSize, kLandmarkOutputs, m_input, m_outputs, error)) {
        m_roi.reset();
        return std::nullopt;
    }
    const auto &raw = m_outputs[0];
    const auto &world = m_outputs[2];
    const float presence = m_outputs[1].empty() ? 0.0f : m_outputs[1][0];
    if (raw.size() < static_cast<size_t>(kLandmarkCount) * 5 || world.size() < static_cast<size_t>(kLandmarkCount) * 3
        || presence < kPresenceThreshold) {
        m_roi.reset();
        return std::nullopt;
    }

    PoseResult result;
    result.score = presence;
    std::array<QPointF, 2> aux{};
    for (int i = 0; i < kLandmarkCount; ++i) {
        const float *p = raw.data() + static_cast<size_t>(i) * 5;
        Landmark lm = projectLandmark(roi, p, kLandmarkSize, image.width, image.height);
        if (i < PoseIndex::Count) {
            lm.visibility = sigmoid(p[3]);
            result.image[static_cast<size_t>(i)] = lm;
            result.world[static_cast<size_t>(i)] = worldFromRoi(roi, world.data() + static_cast<size_t>(i) * 3);
        } else if (i == kAuxCenter || i == kAuxScale) {
            aux[static_cast<size_t>(i - kAuxCenter)] = QPointF(lm.x * image.width, lm.y * image.height);
        }
    }
    m_roi = alignedRoi(aux[0], aux[1], image.width, image.height);
    return result;
}
