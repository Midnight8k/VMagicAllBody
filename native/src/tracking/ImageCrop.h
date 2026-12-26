#pragma once

#include <QPointF>

#include <cstdint>

// Rotated region of interest, MediaPipe NormalizedRect semantics:
// centre and size normalized to the image, rotation in radians (clockwise in image space).
struct Roi
{
    float cx = 0.5f;
    float cy = 0.5f;
    float width = 1.0f;
    float height = 1.0f;
    float rotation = 0.0f;
};

// View onto tightly or loosely packed 8-bit RGB pixels (3 bytes per pixel).
struct RgbView
{
    const std::uint8_t *data = nullptr;
    int width = 0;
    int height = 0;
    qsizetype stride = 0;
};

enum class TensorRange { ZeroToOne, MinusOneToOne };

float normalizeRadians(float angle);

// Rotation that brings the vector (x0,y0)->(x1,y1) (pixels, y down) to targetAngle.
float rotationFromPoints(float x0, float y0, float x1, float y1, float targetAngle);

// MediaPipe RectTransformationCalculator: shift (in the rect's rotated frame), square_long, scale.
Roi transformRoi(Roi roi, int imageWidth, int imageHeight, float scaleX, float scaleY,
                 float shiftX, float shiftY, bool squareLong);

// Square ROI covering the whole image (letterboxed), used for full-frame detection.
Roi letterboxRoi(int imageWidth, int imageHeight);

// Samples the ROI into a size x size x 3 float tensor (NHWC, RGB) with bilinear filtering.
// Pixels outside the image are black. `samples` > 1 averages samples x samples points per output pixel,
// for crops that shrink the image: small details (eyelids, irises, glasses frames) then flicker less.
void cropToTensor(const RgbView &image, const Roi &roi, int size, TensorRange range, float *out, int samples = 1);

// Maps a point given in crop-normalized coordinates ([0,1] across the ROI) to image-normalized coordinates.
QPointF projectToImage(const Roi &roi, float u, float v, int imageWidth, int imageHeight);

// Rotates a metric (x,y) vector from the ROI frame back into the image frame.
QPointF rotateFromRoi(const Roi &roi, float x, float y);
