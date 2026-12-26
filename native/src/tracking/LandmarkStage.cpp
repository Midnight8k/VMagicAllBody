#include "tracking/LandmarkStage.h"

#include <cmath>

float sigmoid(float x)
{
    return 1.0f / (1.0f + std::exp(-x));
}

bool runOnRoi(OnnxModel &model, const RgbView &image, const Roi &roi, int size, std::span<const int> outputIndices,
              std::vector<float> &input, std::vector<std::vector<float>> &outputs, QString *error, int samples)
{
    input.resize(static_cast<size_t>(size) * static_cast<size_t>(size) * 3);
    cropToTensor(image, roi, size, TensorRange::ZeroToOne, input.data(), samples);
    return model.run(input, outputIndices, outputs, error);
}

Landmark projectLandmark(const Roi &roi, const float *xyz, int inputSize, int imageWidth, int imageHeight)
{
    const float inv = 1.0f / static_cast<float>(inputSize);
    const QPointF p = projectToImage(roi, xyz[0] * inv, xyz[1] * inv, imageWidth, imageHeight);
    Landmark lm;
    lm.x = static_cast<float>(p.x());
    lm.y = static_cast<float>(p.y());
    lm.z = xyz[2] * inv * roi.width;
    return lm;
}

QVector3D worldFromRoi(const Roi &roi, const float *xyz)
{
    const QPointF xy = rotateFromRoi(roi, xyz[0], xyz[1]);
    return {static_cast<float>(xy.x()), static_cast<float>(xy.y()), xyz[2]};
}
