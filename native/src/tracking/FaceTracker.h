#pragma once

#include "tracking/ImageCrop.h"
#include "tracking/InferenceContext.h"
#include "tracking/TrackingTypes.h"

#include <memory>
#include <optional>
#include <vector>

// 478-point face mesh (with irises) and its 52 expression blendshapes. Crop seeded from the pose's face
// keypoints, then tracked from its own landmarks.
class FaceTracker
{
public:
    // `blendshapePath` may be empty or missing: the mesh is then tracked without blendshapes.
    FaceTracker(InferenceContext &context, const QString &landmarkPath, const QString &blendshapePath, ExecutionDevice device);

    std::optional<FaceResult> process(const RgbView &image, const PoseResult *pose, QString *error);
    void reset() { m_roi.reset(); }
    ExecutionDevice device() const { return m_model->device(); }

private:
    std::unique_ptr<OnnxModel> m_model;
    std::unique_ptr<OnnxModel> m_blendshapes;
    std::vector<float> m_blendInput;
    std::vector<std::vector<float>> m_blendOutputs;
    std::optional<Roi> m_roi = std::nullopt;
    std::vector<float> m_input;
    std::vector<std::vector<float>> m_outputs;
};
