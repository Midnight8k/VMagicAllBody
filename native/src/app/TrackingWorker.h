#pragma once

#include "tracking/TrackingPipeline.h"
#include "tracking/TrackingTypes.h"

#include <QImage>
#include <QMutex>
#include <QObject>
#include <QVideoFrame>

#include <atomic>
#include <memory>

// Extra correction on top of the frame's own orientation metadata, for cameras that deliver
// upside-down images without saying so (or that are mounted upside down).
enum class ImageCorrection {
    None,
    Rotate180,
    FlipVertical,
};

// Applies the frame's rotation/mirror metadata (QVideoFrame::toImage() handles bottom-up scanlines
// but not these) and then the user's correction.
QImage orientedImage(const QVideoFrame &frame, ImageCorrection correction);

// Lives on a dedicated QThread. Frames are handed over with submitFrame() from any thread; only the
// most recent unprocessed frame is kept, so inference never builds a backlog.
class TrackingWorker : public QObject
{
    Q_OBJECT

public:
    explicit TrackingWorker(QString modelDir, QObject *parent = nullptr);
    ~TrackingWorker() override;
    Q_DISABLE_COPY_MOVE(TrackingWorker)

    // Thread-safe.
    void submitFrame(const QVideoFrame &frame);

public slots:
    // Must be invoked on the worker thread (queued).
    void loadModels(PoseModel poseModel, ExecutionDevice device);
    void setOptions(PipelineOptions options);
    void setImageCorrection(ImageCorrection correction);

signals:
    void modelsLoaded(const QString &deviceDescription);
    void modelLoadFailed(const QString &message);
    // `preview` is a downscaled copy of the processed frame, so overlays line up with the results.
    // Per-stage inference failures are in TrackingFrame::error.
    void frameProcessed(const QImage &preview, const TrackingFrame &frame);

private:
    void processPending();

    const QString m_modelDir;
    std::unique_ptr<TrackingPipeline> m_pipeline;
    PipelineOptions m_options;
    ImageCorrection m_correction = ImageCorrection::None;
    qint64 m_frameIndex = 0;

    QMutex m_mutex; // guards m_pendingFrame
    QVideoFrame m_pendingFrame;
    std::atomic_bool m_processQueued = false;
};
