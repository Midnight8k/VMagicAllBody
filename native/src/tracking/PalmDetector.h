#pragma once

#include "tracking/ImageCrop.h"
#include "tracking/InferenceContext.h"

#include <QPointF>

#include <memory>
#include <vector>

// MediaPipe palm detector (palm_detection_full, the BlazePalm SSD). It finds hands anywhere in the image
// without the body pose, which Seated mode uses to pick hands up quickly when they come into view.
// Each detection is returned as the hand-landmark crop MediaPipe derives from it
// (palm_detection_detection_to_roi.pbtxt), strongest first.
class PalmDetector
{
public:
    // Throws std::runtime_error (from InferenceContext::load) if the model cannot be loaded.
    PalmDetector(InferenceContext &context, const QString &path, ExecutionDevice device);

    std::vector<Roi> detect(const RgbView &image, QString *error);
    ExecutionDevice device() const { return m_model->device(); }

private:
    std::unique_ptr<OnnxModel> m_model;
    std::vector<QPointF> m_anchors;
    std::vector<float> m_input;
    std::vector<std::vector<float>> m_outputs;
};
