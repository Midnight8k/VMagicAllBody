#pragma once

#include "solver/HumanoidRig.h"

#include <QPointF>
#include <QWidget>

// Lightweight 3D preview of the solved rig (orbit with left-drag or the arrow keys, zoom with the
// wheel or plus and minus).
// Phase 2 replaces this with a VRM renderer.
class SkeletonView : public QWidget
{
    Q_OBJECT

public:
    explicit SkeletonView(const HumanoidRig &rig, QWidget *parent = nullptr);

    QSize minimumSizeHint() const override { return {320, 160}; }

protected:
    void paintEvent(QPaintEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void wheelEvent(QWheelEvent *event) override;
    void keyPressEvent(QKeyEvent *event) override;

private:
    const HumanoidRig &m_rig;
    static constexpr float kDefaultYawDeg = 0.0f;
    static constexpr float kDefaultPitchDeg = 8.0f;
    static constexpr float kDefaultDistance = 3.6f;
    float m_yawDeg = kDefaultYawDeg;
    float m_pitchDeg = kDefaultPitchDeg;
    float m_distance = kDefaultDistance;
    QPointF m_lastMouse;
};
