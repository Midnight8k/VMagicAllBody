#include "tracking/ImageCrop.h"

#include <algorithm>
#include <cmath>
#include <numbers>

float normalizeRadians(float angle)
{
    constexpr float twoPi = 2.0f * std::numbers::pi_v<float>;
    return angle - twoPi * std::floor((angle + std::numbers::pi_v<float>) / twoPi);
}

float rotationFromPoints(float x0, float y0, float x1, float y1, float targetAngle)
{
    return normalizeRadians(targetAngle - std::atan2(-(y1 - y0), x1 - x0));
}

Roi transformRoi(Roi roi, int imageWidth, int imageHeight, float scaleX, float scaleY,
                 float shiftX, float shiftY, bool squareLong)
{
    const float w = static_cast<float>(imageWidth);
    const float h = static_cast<float>(imageHeight);
    if (roi.rotation == 0.0f) {
        roi.cx += roi.width * shiftX;
        roi.cy += roi.height * shiftY;
    } else {
        const float c = std::cos(roi.rotation);
        const float s = std::sin(roi.rotation);
        const float xShift = (w * roi.width * shiftX * c - h * roi.height * shiftY * s) / w;
        const float yShift = (w * roi.width * shiftX * s + h * roi.height * shiftY * c) / h;
        roi.cx += xShift;
        roi.cy += yShift;
    }
    if (squareLong) {
        const float longSide = std::max(roi.width * w, roi.height * h);
        roi.width = longSide / w;
        roi.height = longSide / h;
    }
    roi.width *= scaleX;
    roi.height *= scaleY;
    return roi;
}

Roi letterboxRoi(int imageWidth, int imageHeight)
{
    const float side = static_cast<float>(std::max(imageWidth, imageHeight));
    return Roi{0.5f, 0.5f, side / static_cast<float>(imageWidth), side / static_cast<float>(imageHeight), 0.0f};
}

void cropToTensor(const RgbView &image, const Roi &roi, int size, TensorRange range, float *out)
{
    const float wPx = roi.width * static_cast<float>(image.width);
    const float hPx = roi.height * static_cast<float>(image.height);
    const float cxPx = roi.cx * static_cast<float>(image.width);
    const float cyPx = roi.cy * static_cast<float>(image.height);
    const float c = std::cos(roi.rotation);
    const float s = std::sin(roi.rotation);
    const float scale = range == TensorRange::ZeroToOne ? 1.0f / 255.0f : 2.0f / 255.0f;
    const float offset = range == TensorRange::ZeroToOne ? 0.0f : -1.0f;
    const float inv = 1.0f / static_cast<float>(size);

    auto pixel = [&image](int x, int y, int ch) -> float {
        if (x < 0 || y < 0 || x >= image.width || y >= image.height)
            return 0.0f;
        return static_cast<float>(image.data[y * image.stride + x * 3 + ch]);
    };

    for (int v = 0; v < size; ++v) {
        const float b = (static_cast<float>(v) + 0.5f) * inv - 0.5f;
        for (int u = 0; u < size; ++u) {
            const float a = (static_cast<float>(u) + 0.5f) * inv - 0.5f;
            const float dx = a * wPx;
            const float dy = b * hPx;
            // Sample position in pixel-centre coordinates.
            const float x = cxPx + dx * c - dy * s - 0.5f;
            const float y = cyPx + dx * s + dy * c - 0.5f;
            const int x0 = static_cast<int>(std::floor(x));
            const int y0 = static_cast<int>(std::floor(y));
            const float fx = x - static_cast<float>(x0);
            const float fy = y - static_cast<float>(y0);
            float *dst = out + (static_cast<qsizetype>(v) * size + u) * 3;
            for (int ch = 0; ch < 3; ++ch) {
                const float top = pixel(x0, y0, ch) * (1.0f - fx) + pixel(x0 + 1, y0, ch) * fx;
                const float bottom = pixel(x0, y0 + 1, ch) * (1.0f - fx) + pixel(x0 + 1, y0 + 1, ch) * fx;
                dst[ch] = (top * (1.0f - fy) + bottom * fy) * scale + offset;
            }
        }
    }
}

QPointF projectToImage(const Roi &roi, float u, float v, int imageWidth, int imageHeight)
{
    const float w = static_cast<float>(imageWidth);
    const float h = static_cast<float>(imageHeight);
    const float a = (u - 0.5f) * roi.width * w;
    const float b = (v - 0.5f) * roi.height * h;
    const float c = std::cos(roi.rotation);
    const float s = std::sin(roi.rotation);
    const float x = roi.cx * w + a * c - b * s;
    const float y = roi.cy * h + a * s + b * c;
    return {x / w, y / h};
}

QPointF rotateFromRoi(const Roi &roi, float x, float y)
{
    const float c = std::cos(roi.rotation);
    const float s = std::sin(roi.rotation);
    return {x * c - y * s, x * s + y * c};
}
