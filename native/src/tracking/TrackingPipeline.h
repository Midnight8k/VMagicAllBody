#pragma once

#include "tracking/FaceTracker.h"
#include "tracking/HandTracker.h"
#include "tracking/InferenceContext.h"
#include "tracking/PalmDetector.h"
#include "tracking/PoseTracker.h"
#include "tracking/TrackingTypes.h"

#include <QImage>
#include <QString>

#include <memory>

enum class PoseModel { Lite, Full, Heavy };

struct PipelineOptions
{
    bool hands = true;
    bool face = true;
    // Seated mode: find hands with the palm detector as well as from the pose, check each hand's
    // handedness, and trust the hand model's own track over the pose's wrist.
    bool seatedHands = false;
};

// Runs pose -> hands -> face on one frame. Not thread-safe; owned by the tracking thread.
class TrackingPipeline
{
public:
    // Throws std::runtime_error if a model cannot be loaded.
    TrackingPipeline(const QString &modelDir, PoseModel poseModel, ExecutionDevice device);

    // `image` must be QImage::Format_RGB888. Stage failures are reported in TrackingFrame::error.
    TrackingFrame process(const QImage &image, const PipelineOptions &options, qint64 frameIndex);

    // DirectML only if every model runs on it; CPU if any model fell back.
    ExecutionDevice device() const;

    // "<application dir>/models", where the build copies the ONNX files.
    static QString defaultModelDirectory();

private:
    void checkSeatedHands(const RgbView &view, TrackingFrame &frame, QString *error);

    InferenceContext m_context;
    std::unique_ptr<PoseTracker> m_pose;
    std::unique_ptr<HandTracker> m_leftHand;
    std::unique_ptr<HandTracker> m_rightHand;
    std::unique_ptr<PalmDetector> m_palm; // null if palm_detector.onnx is missing (older model folder)
    std::unique_ptr<FaceTracker> m_face;
};
