#include "tracking/TrackingPipeline.h"

#include <QCoreApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QFileInfo>
#include <QRectF>
#include <QStringList>

#include <algorithm>
#include <array>
#include <cmath>

namespace {

QString poseModelFile(PoseModel model)
{
    switch (model) {
    case PoseModel::Lite:
        return QStringLiteral("pose_landmarks_lite.onnx");
    case PoseModel::Heavy:
        return QStringLiteral("pose_landmarks_heavy.onnx");
    case PoseModel::Full:
        break;
    }
    return QStringLiteral("pose_landmarks_full.onnx");
}

// Seated-mode hand checks. Handedness comes from the hand landmark model (HandResult::rightHandedness).
constexpr float kMinTrackHandedness = 0.15f;   // a track this sure it shows the *other* hand is dropped
constexpr float kMinAcquireHandedness = 0.75f; // a palm is only given to a side this confidently
constexpr float kDuplicateWrists = 0.5f;       // two tracks with wrists closer than this (in hand sizes) are one hand
constexpr float kPalmOverlapMargin = 0.25f;    // a palm inside a tracked hand's box (+25%) is that hand
constexpr float kPoseWristVisibility = 0.5f;
constexpr float kPoseWristMatch = 1.5f;        // a pose wrist within this many hand sizes names the side

float sideConfidence(const HandResult &hand, BodySide side)
{
    return side == BodySide::Right ? hand.rightHandedness : 1.0f - hand.rightHandedness;
}

// Bounding box of the landmarks in image pixels.
QRectF handBounds(const HandResult &hand, int width, int height)
{
    float minX = 1.0e9f;
    float minY = 1.0e9f;
    float maxX = -1.0e9f;
    float maxY = -1.0e9f;
    for (const Landmark &l : hand.image) {
        minX = std::min(minX, l.x * static_cast<float>(width));
        maxX = std::max(maxX, l.x * static_cast<float>(width));
        minY = std::min(minY, l.y * static_cast<float>(height));
        maxY = std::max(maxY, l.y * static_cast<float>(height));
    }
    return QRectF(QPointF(minX, minY), QPointF(maxX, maxY));
}

// Which side a newly found hand belongs to. The nearest visible pose wrist decides, as in MediaPipe
// Holistic: the pose knows the body's left and right well, while the hand model's handedness is unsure
// on small or edge-on hands. Without a pose wrist nearby, a confident handedness decides.
std::optional<BodySide> sideForHand(const HandResult &hand, const PoseResult *pose, int width, int height)
{
    const QRectF box = handBounds(hand, width, height);
    const double size = std::max(box.width(), box.height());
    std::optional<BodySide> nearest = std::nullopt;
    double nearestDistance = kPoseWristMatch * size;
    if (pose) {
        for (BodySide side : {BodySide::Left, BodySide::Right}) {
            const Landmark &w = pose->image[side == BodySide::Left ? PoseIndex::LeftWrist : PoseIndex::RightWrist];
            if (w.visibility < kPoseWristVisibility)
                continue;
            const double d = std::hypot((w.x - hand.image[0].x) * width, (w.y - hand.image[0].y) * height);
            if (d < nearestDistance) {
                nearestDistance = d;
                nearest = side;
            }
        }
    }
    if (nearest)
        return nearest;
    if (sideConfidence(hand, BodySide::Right) >= kMinAcquireHandedness)
        return BodySide::Right;
    if (sideConfidence(hand, BodySide::Left) >= kMinAcquireHandedness)
        return BodySide::Left;
    return std::nullopt;
}

float elapsedMs(const QElapsedTimer &timer) { return static_cast<float>(timer.nsecsElapsed()) / 1.0e6f; }

void collect(QStringList &errors, const char *stage, const QString &error)
{
    if (!error.isEmpty())
        errors << QStringLiteral("%1: %2").arg(QLatin1String(stage), error);
}

} // namespace

TrackingPipeline::TrackingPipeline(const QString &modelDir, PoseModel poseModel, ExecutionDevice device)
{
    const QDir dir(modelDir);
    m_pose = std::make_unique<PoseTracker>(m_context, dir.filePath(QStringLiteral("pose_detector.onnx")),
                                           dir.filePath(poseModelFile(poseModel)), device);
    const QString hand = dir.filePath(QStringLiteral("hand_landmarks.onnx"));
    m_leftHand = std::make_unique<HandTracker>(m_context, hand, device, BodySide::Left);
    m_rightHand = std::make_unique<HandTracker>(m_context, hand, device, BodySide::Right);
    const QString palm = dir.filePath(QStringLiteral("palm_detector.onnx"));
    if (QFileInfo::exists(palm)) // optional: Seated mode falls back to pose-seeded hands without it
        m_palm = std::make_unique<PalmDetector>(m_context, palm, device);
    m_face = std::make_unique<FaceTracker>(m_context, dir.filePath(QStringLiteral("face_landmarks.onnx")),
                                           dir.filePath(QStringLiteral("face_blendshapes.onnx")), device);
}

QString TrackingPipeline::defaultModelDirectory()
{
    return QDir(QCoreApplication::applicationDirPath()).filePath(QStringLiteral("models"));
}

ExecutionDevice TrackingPipeline::device() const
{
    const bool allGpu = m_pose->device() == ExecutionDevice::DirectML && m_leftHand->device() == ExecutionDevice::DirectML
                        && m_rightHand->device() == ExecutionDevice::DirectML && m_face->device() == ExecutionDevice::DirectML
                        && (!m_palm || m_palm->device() == ExecutionDevice::DirectML);
    return allGpu ? ExecutionDevice::DirectML : ExecutionDevice::Cpu;
}

TrackingFrame TrackingPipeline::process(const QImage &image, const PipelineOptions &options, qint64 frameIndex)
{
    Q_ASSERT(image.format() == QImage::Format_RGB888);
    TrackingFrame frame;
    frame.frameIndex = frameIndex;
    frame.width = image.width();
    frame.height = image.height();
    const RgbView view{image.constBits(), image.width(), image.height(), image.bytesPerLine()};

    QElapsedTimer total;
    total.start();
    QElapsedTimer stage;
    QStringList errors;
    QString error;

    stage.start();
    frame.pose = m_pose->process(view, &error);
    collect(errors, "pose", std::exchange(error, QString()));
    frame.timings.poseMs = elapsedMs(stage);
    const PoseResult *pose = frame.pose ? &*frame.pose : nullptr;

    if (options.hands) {
        stage.restart();
        m_leftHand->setPoseResync(!options.seatedHands);
        m_rightHand->setPoseResync(!options.seatedHands);
        frame.leftHand = m_leftHand->process(view, pose, &error);
        collect(errors, "left hand", std::exchange(error, QString()));
        frame.rightHand = m_rightHand->process(view, pose, &error);
        collect(errors, "right hand", std::exchange(error, QString()));
        if (options.seatedHands) {
            checkSeatedHands(view, frame, &error);
            collect(errors, "palm detector", std::exchange(error, QString()));
        }
        frame.timings.handsMs = elapsedMs(stage);
    } else {
        m_leftHand->reset();
        m_rightHand->reset();
    }

    if (options.face) {
        stage.restart();
        frame.face = m_face->process(view, pose, &error);
        collect(errors, "face", std::exchange(error, QString()));
        frame.timings.faceMs = elapsedMs(stage);
    } else {
        m_face->reset();
    }

    frame.timings.totalMs = elapsedMs(total);
    frame.error = errors.join(QStringLiteral("; "));
    return frame;
}

void TrackingPipeline::checkSeatedHands(const RgbView &view, TrackingFrame &frame, QString *error)
{
    struct Side
    {
        BodySide side;
        std::optional<HandResult> &hand;
        HandTracker &tracker;
    };
    std::array<Side, 2> sides{Side{BodySide::Left, frame.leftHand, *m_leftHand},
                              Side{BodySide::Right, frame.rightHand, *m_rightHand}};

    const PoseResult *pose = frame.pose ? &*frame.pose : nullptr;

    // 1. A track that is clearly the other hand (e.g. it slid over when the hands crossed) is dropped,
    //    unless the pose puts it at this side's wrist (edge-on hands can fool the handedness).
    for (Side &s : sides) {
        if (s.hand && sideConfidence(*s.hand, s.side) < kMinTrackHandedness
            && sideForHand(*s.hand, pose, view.width, view.height) != s.side) {
            s.hand.reset();
            s.tracker.reset();
        }
    }
    // 2. Both sides following the same hand: keep the side the pose (or else the handedness) names.
    if (frame.leftHand && frame.rightHand) {
        const QRectF box = handBounds(*frame.leftHand, view.width, view.height);
        const auto size = static_cast<float>(std::max(box.width(), box.height()));
        const float dx = (frame.leftHand->image[0].x - frame.rightHand->image[0].x) * static_cast<float>(view.width);
        const float dy = (frame.leftHand->image[0].y - frame.rightHand->image[0].y) * static_cast<float>(view.height);
        if (std::hypot(dx, dy) < kDuplicateWrists * size) {
            const std::optional<BodySide> owner = sideForHand(*frame.leftHand, pose, view.width, view.height);
            const bool dropLeft = owner ? *owner == BodySide::Right
                                        : sideConfidence(*frame.leftHand, BodySide::Left)
                                              < sideConfidence(*frame.rightHand, BodySide::Right);
            Side &loser = dropLeft ? sides[0] : sides[1];
            loser.hand.reset();
            loser.tracker.reset();
        }
    }
    // 3. Missing hands: look for palms anywhere in the image and give each new one to its side
    //    (see sideForHand), if that side is free.
    if (!m_palm || (frame.leftHand && frame.rightHand))
        return;
    for (const Roi &roi : m_palm->detect(view, error)) {
        if (frame.leftHand && frame.rightHand)
            break;
        const QPointF centre(roi.cx * view.width, roi.cy * view.height);
        bool known = false;
        for (const Side &s : sides) {
            if (!s.hand)
                continue;
            const QRectF box = handBounds(*s.hand, view.width, view.height);
            const qreal mx = box.width() * kPalmOverlapMargin;
            const qreal my = box.height() * kPalmOverlapMargin;
            known = known || box.adjusted(-mx, -my, mx, my).contains(centre);
        }
        if (known)
            continue;
        std::optional<HandResult> hand = m_leftHand->probe(view, roi, error); // either tracker's model will do
        if (!hand)
            continue;
        const std::optional<BodySide> side = sideForHand(*hand, pose, view.width, view.height);
        if (!side)
            continue;
        Side &s = *side == BodySide::Left ? sides[0] : sides[1];
        if (!s.hand && sideConfidence(*hand, s.side) >= kMinTrackHandedness) {
            s.tracker.adopt(*hand, view.width, view.height);
            s.hand = std::move(hand);
        }
    }
}
