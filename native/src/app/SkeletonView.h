#pragma once

#include "solver/HumanoidRig.h"

#include <QPointF>
#include <QWidget>

// Lightweight 3D preview of the solved rig (orbit with left-drag, zoom with the wheel).
// Phase 2 replaces this with a VRM renderer.
class SkeletonView : public QWidget
{
    Q_OBJECT

public:
    explicit SkeletonView(const HumanoidRig &rig, QWidget *parent = nullptr);

    QSize minimumSizeHint() const override { return {320, 320}; }

protected:
    void paintEvent(QPaintEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void wheelEvent(QWheelEvent *event) override;

private:
    const HumanoidRig &m_rig;
    float m_yawDeg = 0.0f;
    float m_pitchDeg = 8.0f;
    float m_distance = 3.6f;
    QPointF m_lastMouse;
};
