#include "tracking/PalmDetector.h"

#include "tracking/LandmarkStage.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>

namespace {

// palm_detection_cpu.pbtxt (full model): SSD anchors, decoding and non-maximum suppression.
constexpr int kInputSize = 192;
constexpr int kNumBoxes = 2016;
constexpr int kNumCoords = 18; // box (cx, cy, w, h) + 7 keypoints (x, y)
constexpr int kNumKeypoints = 7;
constexpr std::array<int, 4> kStrides{8, 16, 16, 16};
constexpr float kScoreClip = 100.0f;
constexpr float kMinScore = 0.5f;
constexpr float kNmsIou = 0.3f;
constexpr size_t kMaxPalms = 4;
// palm_detection_detection_to_roi.pbtxt: rotate so wrist (0) -> middle finger knuckle (2) points up,
// move half a box toward the fingers and enlarge to cover the whole hand.
constexpr int kWristKeypoint = 0;
constexpr int kMiddleKnuckleKeypoint = 2;
constexpr float kRoiScale = 2.6f;
constexpr float kRoiShiftY = -0.5f;

constexpr std::array<int, 2> kOutputs{0, 1}; // regressors, classificators

std::vector<QPointF> generateAnchors()
{
    std::vector<QPointF> anchors;
    anchors.reserve(kNumBoxes);
    size_t layer = 0;
    while (layer < kStrides.size()) {
        size_t last = layer;
        int perCell = 0;
        while (last < kStrides.size() && kStrides[last] == kStrides[layer]) {
            perCell += 2; // aspect ratio 1.0 + interpolated scale, fixed anchor size
            ++last;
        }
        const int fm = static_cast<int>(std::ceil(static_cast<float>(kInputSize) / static_cast<float>(kStrides[layer])));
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

struct Palm
{
    float score = 0.0f;
    float cx = 0.0f, cy = 0.0f, w = 0.0f, h = 0.0f; // letterbox-normalized
    std::array<QPointF, kNumKeypoints> keypoints{};
};

float iou(const Palm &a, const Palm &b)
{
    const float ix = std::max(0.0f, std::min(a.cx + a.w / 2, b.cx + b.w / 2) - std::max(a.cx - a.w / 2, b.cx - b.w / 2));
    const float iy = std::max(0.0f, std::min(a.cy + a.h / 2, b.cy + b.h / 2) - std::max(a.cy - a.h / 2, b.cy - b.h / 2));
    const float inter = ix * iy;
    const float uni = a.w * a.h + b.w * b.h - inter;
    return uni > 0.0f ? inter / uni : 0.0f;
}

// Weighted NMS: every cluster of overlapping boxes becomes one score-weighted average, strongest first.
std::vector<Palm> weightedNms(std::vector<Palm> candidates)
{
    std::sort(candidates.begin(), candidates.end(), [](const Palm &a, const Palm &b) { return a.score > b.score; });
    std::vector<Palm> result;
    std::vector<bool> used(candidates.size(), false);
    for (size_t i = 0; i < candidates.size() && result.size() < kMaxPalms; ++i) {
        if (used[i])
            continue;
        const Palm &top = candidates[i];
        Palm merged;
        merged.score = top.score;
        float total = 0.0f;
        for (size_t j = i; j < candidates.size(); ++j) {
            if (used[j] || iou(top, candidates[j]) <= kNmsIou)
                continue;
            used[j] = true;
            const Palm &d = candidates[j];
            total += d.score;
            merged.cx += d.cx * d.score;
            merged.cy += d.cy * d.score;
            merged.w += d.w * d.score;
            merged.h += d.h * d.score;
            for (int k = 0; k < kNumKeypoints; ++k)
                merged.keypoints[static_cast<size_t>(k)] += d.keypoints[static_cast<size_t>(k)] * d.score;
        }
        if (total <= 0.0f)
            continue;
        merged.cx /= total;
        merged.cy /= total;
        merged.w /= total;
        merged.h /= total;
        for (auto &kp : merged.keypoints)
            kp /= total;
        result.push_back(merged);
    }
    return result;
}

} // namespace

PalmDetector::PalmDetector(InferenceContext &context, const QString &path, ExecutionDevice device)
    : m_model(context.load(path, device))
    , m_anchors(generateAnchors())
{
}

std::vector<Roi> PalmDetector::detect(const RgbView &image, QString *error)
{
    const Roi frame = letterboxRoi(image.width, image.height);
    m_input.resize(static_cast<size_t>(kInputSize) * kInputSize * 3);
    cropToTensor(image, frame, kInputSize, TensorRange::ZeroToOne, m_input.data());
    if (!m_model->run(m_input, kOutputs, m_outputs, error))
        return {};
    const auto &boxes = m_outputs[0];
    const auto &scores = m_outputs[1];
    if (boxes.size() != static_cast<size_t>(kNumBoxes) * kNumCoords || scores.size() != static_cast<size_t>(kNumBoxes)
        || m_anchors.size() != static_cast<size_t>(kNumBoxes)) {
        if (error)
            *error = QStringLiteral("unexpected palm detector output shape");
        return {};
    }

    std::vector<Palm> candidates;
    for (int i = 0; i < kNumBoxes; ++i) {
        const float score = sigmoid(std::clamp(scores[static_cast<size_t>(i)], -kScoreClip, kScoreClip));
        if (score < kMinScore)
            continue;
        const float *r = boxes.data() + static_cast<size_t>(i) * kNumCoords;
        const QPointF &anchor = m_anchors[static_cast<size_t>(i)];
        Palm p;
        p.score = score;
        p.cx = r[0] / kInputSize + static_cast<float>(anchor.x());
        p.cy = r[1] / kInputSize + static_cast<float>(anchor.y());
        p.w = r[2] / kInputSize;
        p.h = r[3] / kInputSize;
        for (int k = 0; k < kNumKeypoints; ++k)
            p.keypoints[static_cast<size_t>(k)] = QPointF(r[4 + 2 * k] / kInputSize + anchor.x(), r[5 + 2 * k] / kInputSize + anchor.y());
        candidates.push_back(p);
    }

    std::vector<Roi> rois;
    for (const Palm &p : weightedNms(std::move(candidates))) {
        // Letterbox-normalized -> image pixels.
        auto toPx = [&](double u, double v) {
            const QPointF n = projectToImage(frame, static_cast<float>(u), static_cast<float>(v), image.width, image.height);
            return QPointF(n.x() * image.width, n.y() * image.height);
        };
        const QPointF centre = toPx(p.cx, p.cy);
        const QPointF wrist = toPx(p.keypoints[kWristKeypoint].x(), p.keypoints[kWristKeypoint].y());
        const QPointF knuckle = toPx(p.keypoints[kMiddleKnuckleKeypoint].x(), p.keypoints[kMiddleKnuckleKeypoint].y());
        const float boxW = p.w * frame.width; // fractions of the image width / height
        const float boxH = p.h * frame.height;
        const float rotation = rotationFromPoints(static_cast<float>(wrist.x()), static_cast<float>(wrist.y()),
                                                  static_cast<float>(knuckle.x()), static_cast<float>(knuckle.y()),
                                                  std::numbers::pi_v<float> / 2.0f);
        const Roi box{static_cast<float>(centre.x()) / image.width, static_cast<float>(centre.y()) / image.height, boxW, boxH,
                      rotation};
        rois.push_back(transformRoi(box, image.width, image.height, kRoiScale, kRoiScale, 0.0f, kRoiShiftY, true));
    }
    return rois;
}
