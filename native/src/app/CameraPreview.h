#pragma once

#include "tracking/TrackingTypes.h"

#include <QImage>
#include <QWidget>

// Shows the last processed camera frame with the detected landmarks drawn on top.
class CameraPreview : public QWidget
{
    Q_OBJECT

public:
    explicit CameraPreview(QWidget *parent = nullptr);

    void setFrame(const QImage &image, const TrackingFrame &frame);
    void setMirrored(bool mirrored);
    // Hides the pose's arm lines while the arms are not tracked: they would jump around without meaning anything.
    void setArmsShown(bool shown);
    void clear();

    QSize sizeHint() const override { return {320, 180}; }
    bool hasHeightForWidth() const override { return true; }
    int heightForWidth(int width) const override { return width * 9 / 16; }

protected:
    void paintEvent(QPaintEvent *event) override;

private:
    QImage m_image;
    TrackingFrame m_frame;
    bool m_mirrored = true;
    bool m_armsShown = true;
};
