#pragma once

#include "tracking/ImageCrop.h"
#include "tracking/InferenceContext.h"
#include "tracking/TrackingTypes.h"

#include <QString>
#include <QVector3D>

#include <span>
#include <vector>

// Steps shared by every ROI-based landmark model (pose, hand, face).

float sigmoid(float x);

// Crops `roi` into a size x size RGB tensor in [0,1] and runs `model`, keeping the requested outputs.
// `samples`: see cropToTensor.
bool runOnRoi(OnnxModel &model, const RgbView &image, const Roi &roi, int size, std::span<const int> outputIndices,
              std::vector<float> &input, std::vector<std::vector<float>> &outputs, QString *error, int samples = 1);

// Maps a landmark given in model-input pixels (x, y, z) back to image-normalized coordinates.
// z is returned in the same scale as x (fraction of image width).
Landmark projectLandmark(const Roi &roi, const float *xyz, int inputSize, int imageWidth, int imageHeight);

// Rotates a metric world landmark (x, y, z) from the ROI frame back into the camera frame.
QVector3D worldFromRoi(const Roi &roi, const float *xyz);
