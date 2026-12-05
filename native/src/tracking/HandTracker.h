#pragma once

#include "tracking/ImageCrop.h"
#include "tracking/InferenceContext.h"
#include "tracking/TrackingTypes.h"

#include <memory>
#include <optional>
#include <vector>

// 21-point hand landmarks for one side of the body. The crop comes from the pose's wrist/index/pinky
// (MediaPipe Holistic style, so handedness is always known) and then follows the hand's own landmarks.
// Seated mode can also hand it a crop found by the palm detector (probe() + adopt()).
class HandTracker
{
public:
    HandTracker(InferenceContext &context, const QString &landmarkPath, ExecutionDevice device, BodySide side);

    std::optional<HandResult> process(const RgbView &image, const PoseResult *pose, QString *error);
    // Runs the landmark model on `roi` without changing the tracking state.
    std::optional<HandResult> probe(const RgbView &image, const Roi &roi, QString *error);
    // Continues tracking from `hand` (e.g. one found by probe()) on the next frame.
    void adopt(const HandResult &hand, int imageWidth, int imageHeight);
    // When on (the default), a track that drifts far from the pose's wrist is re-seeded from the pose.
    // Seated mode turns it off: close to the camera the hand model is more precise than the pose's wrist,
    // and wrong-hand tracks are caught by handedness instead.
    void setPoseResync(bool on) { m_poseResync = on; }
    void reset() { m_roi.reset(); }
    bool isTracking() const { return m_roi.has_value(); }
    ExecutionDevice device() const { return m_model->device(); }

private:
    std::optional<Roi> roiFromPose(const PoseResult &pose, int width, int height) const;

    std::unique_ptr<OnnxModel> m_model;
    BodySide m_side;
    std::optional<Roi> m_roi = std::nullopt;
    QPointF m_lastWrist;
    bool m_poseResync = true;
    std::vector<float> m_input;
    std::vector<std::vector<float>> m_outputs;
};
