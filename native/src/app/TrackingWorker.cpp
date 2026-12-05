#include "app/TrackingWorker.h"

#include <QMutexLocker>
#include <QTransform>
#include <QVideoFrameFormat>

#include <stdexcept>

namespace {
constexpr int kPreviewWidth = 640;
constexpr int kFullTurnDegrees = 360;
}

QImage orientedImage(const QVideoFrame &frame, ImageCorrection correction)
{
    QImage image = frame.toImage();
    if (image.isNull())
        return image;

    // Presentation transform = surface-format transform combined with the per-frame one.
    const QVideoFrameFormat format = frame.surfaceFormat();
    const int degrees = (static_cast<int>(format.rotation()) + static_cast<int>(frame.rotation())) % kFullTurnDegrees;
    const bool mirrored = format.isMirrored() != frame.mirrored();
    if (degrees != 0)
        image = image.transformed(QTransform().rotate(degrees));
    if (mirrored)
        image = image.flipped(Qt::Horizontal);

    switch (correction) {
    case ImageCorrection::Rotate180:
        image = image.flipped(Qt::Horizontal | Qt::Vertical);
        break;
    case ImageCorrection::FlipVertical:
        image = image.flipped(Qt::Vertical);
        break;
    case ImageCorrection::None:
        break;
    }
    return image;
}

TrackingWorker::TrackingWorker(QString modelDir, QObject *parent)
    : QObject(parent)
    , m_modelDir(std::move(modelDir))
{
}

TrackingWorker::~TrackingWorker() = default;

void TrackingWorker::submitFrame(const QVideoFrame &frame)
{
    {
        const QMutexLocker lock(&m_mutex);
        m_pendingFrame = frame;
    }
    if (!m_processQueued.exchange(true))
        QMetaObject::invokeMethod(this, &TrackingWorker::processPending, Qt::QueuedConnection);
}

void TrackingWorker::loadModels(PoseModel poseModel, ExecutionDevice device)
{
    m_pipeline.reset();
    try {
        m_pipeline = std::make_unique<TrackingPipeline>(m_modelDir, poseModel, device);
        emit modelsLoaded(m_pipeline->device() == ExecutionDevice::DirectML ? tr("GPU (DirectML)")
                                                                           : tr("CPU (or partial GPU fallback)"));
    } catch (const std::exception &e) {
        emit modelLoadFailed(QString::fromUtf8(e.what()));
    }
}

void TrackingWorker::setOptions(PipelineOptions options)
{
    m_options = options;
}

void TrackingWorker::setImageCorrection(ImageCorrection correction)
{
    m_correction = correction;
}

void TrackingWorker::processPending()
{
    // Clear the flag *before* taking the frame: a frame submitted after this point always schedules
    // another run (at worst that run finds nothing new), so no frame can be stranded.
    m_processQueued = false;
    QVideoFrame frame;
    {
        const QMutexLocker lock(&m_mutex);
        frame = std::exchange(m_pendingFrame, QVideoFrame());
    }
    if (!m_pipeline || !frame.isValid())
        return;

    QImage image = orientedImage(frame, m_correction);
    if (image.isNull())
        return;
    if (image.format() != QImage::Format_RGB888)
        image = image.convertToFormat(QImage::Format_RGB888);

    const TrackingFrame result = m_pipeline->process(image, m_options, ++m_frameIndex);
    const QImage preview = image.width() > kPreviewWidth
                               ? image.scaledToWidth(kPreviewWidth, Qt::SmoothTransformation)
                               : image;
    emit frameProcessed(preview, result);
}
