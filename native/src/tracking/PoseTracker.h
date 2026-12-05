#pragma once

#include "tracking/ImageCrop.h"
#include "tracking/InferenceContext.h"
#include "tracking/TrackingTypes.h"

#include <QPointF>

#include <memory>
#include <optional>
#include <vector>

// BlazePose: SSD person detector (only when not tracking) + 33-point landmark model with ROI tracking.
class PoseTracker
{
public:
    PoseTracker(InferenceContext &context, const QString &detectorPath, const QString &landmarkPath,
                ExecutionDevice device);

    std::optional<PoseResult> process(const RgbView &image, QString *error);
    void reset() { m_roi.reset(); }
    // CPU if either model had to fall back from DirectML.
    ExecutionDevice device() const
    {
        return m_detector->device() == ExecutionDevice::Cpu ? ExecutionDevice::Cpu : m_landmarks->device();
    }

private:
    std::optional<Roi> detect(const RgbView &image, QString *error);

    std::unique_ptr<OnnxModel> m_detector;
    std::unique_ptr<OnnxModel> m_landmarks;
    std::vector<QPointF> m_anchors;
    std::optional<Roi> m_roi = std::nullopt;
    std::vector<float> m_input;
    std::vector<std::vector<float>> m_outputs;
};
