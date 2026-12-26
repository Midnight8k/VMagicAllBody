#include "app/SkeletonView.h"

#include "app/Accessibility.h"
#include "app/Theme.h"

#include <QKeyEvent>
#include <QMatrix4x4>
#include <QMouseEvent>
#include <QPainter>
#include <QVector4D>
#include <QWheelEvent>

#include <algorithm>
#include <cmath>
#include <optional>

namespace {

constexpr float kTargetHeight = 1.0f;
constexpr float kFovDeg = 35.0f;
constexpr float kGridHalfExtent = 1.5f;
constexpr float kGridStep = 0.25f;
constexpr float kMaxPitch = 80.0f;
constexpr float kMinDistance = 1.0f;
constexpr float kMaxDistance = 10.0f;
constexpr float kZoomStep = 0.9f;
constexpr float kKeyTurnDeg = 10.0f;

QColor boneColor(Bone b, const ThemeTokens &t)
{
    switch (rigSide(b)) {
    case RigSide::Left:
        return t.boneLeft;
    case RigSide::Right:
        return t.boneRight;
    case RigSide::Centre:
        break;
    }
    return t.boneCentre;
}

} // namespace

SkeletonView::SkeletonView(const HumanoidRig &rig, QWidget *parent)
    : QWidget(parent)
    , m_rig(rig)
{
    setMouseTracking(false);
    setAutoFillBackground(false);
    setFocusPolicy(Qt::TabFocus);
    Accessibility::setPicture(this, tr("Tracking skeleton"),
                              tr("Arrow keys turn the view, plus and minus zoom, Home resets it."));
}

void SkeletonView::paintEvent(QPaintEvent *)
{
    const ThemeTokens &t = Theme::instance().tokens();
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.fillRect(rect(), t.viewportBackground);

    QMatrix4x4 view;
    view.translate(0.0f, 0.0f, -m_distance);
    view.rotate(m_pitchDeg, 1.0f, 0.0f, 0.0f);
    view.rotate(m_yawDeg, 0.0f, 1.0f, 0.0f);
    view.translate(0.0f, -kTargetHeight, 0.0f);
    QMatrix4x4 proj;
    proj.perspective(kFovDeg, static_cast<float>(width()) / std::max(1, height()), 0.05f, 50.0f);
    const QMatrix4x4 mvp = proj * view;

    auto project = [&](const QVector3D &p) -> std::optional<QPointF> {
        const QVector4D c = mvp * QVector4D(p, 1.0f);
        if (c.w() <= 0.01f)
            return std::nullopt;
        return QPointF((c.x() / c.w() * 0.5f + 0.5f) * width(), (0.5f - c.y() / c.w() * 0.5f) * height());
    };
    auto line = [&](const QVector3D &a, const QVector3D &b) {
        const auto pa = project(a);
        const auto pb = project(b);
        if (pa && pb)
            painter.drawLine(*pa, *pb);
    };

    painter.setPen(QPen(t.viewportGrid, 1.0));
    for (float v = -kGridHalfExtent; v <= kGridHalfExtent + 1e-4f; v += kGridStep) {
        line({v, 0.0f, -kGridHalfExtent}, {v, 0.0f, kGridHalfExtent});
        line({-kGridHalfExtent, 0.0f, v}, {kGridHalfExtent, 0.0f, v});
    }

    for (int i = 0; i < kBoneCount; ++i) {
        const Bone b = static_cast<Bone>(i);
        const auto parent = m_rig.parent(b);
        if (!parent)
            continue;
        const bool finger = b >= Bone::LeftThumbProximal;
        painter.setPen(QPen(boneColor(b, t), finger ? 2.0 : 4.0, Qt::SolidLine, Qt::RoundCap));
        line(m_rig.worldPosition(*parent), m_rig.worldPosition(b));
    }
    // Head marker: a short segment from the head joint along the head's local up and forward axes.
    const QVector3D head = m_rig.worldPosition(Bone::Head);
    const QQuaternion headRot = m_rig.worldRotation(Bone::Head);
    painter.setPen(QPen(t.boneCentre, 4.0, Qt::SolidLine, Qt::RoundCap));
    line(head, head + headRot.rotatedVector({0.0f, 0.16f, 0.0f}));
    painter.setPen(QPen(t.faceDirection, 3.0, Qt::SolidLine, Qt::RoundCap));
    line(head + headRot.rotatedVector({0.0f, 0.08f, 0.0f}), head + headRot.rotatedVector({0.0f, 0.08f, 0.12f}));

    painter.setPen(t.viewportText);
    painter.drawText(rect().adjusted(8, 0, -8, -6), Qt::AlignBottom | Qt::AlignLeft | Qt::TextWordWrap,
                     tr("Drag to orbit, scroll to zoom. Green = face direction."));
}

void SkeletonView::mousePressEvent(QMouseEvent *event)
{
    m_lastMouse = event->position();
}

void SkeletonView::mouseMoveEvent(QMouseEvent *event)
{
    if (!(event->buttons() & Qt::LeftButton))
        return;
    const QPointF delta = event->position() - m_lastMouse;
    m_lastMouse = event->position();
    m_yawDeg += static_cast<float>(delta.x()) * 0.4f;
    m_pitchDeg = std::clamp(m_pitchDeg + static_cast<float>(delta.y()) * 0.4f, -kMaxPitch, kMaxPitch);
    update();
}

void SkeletonView::wheelEvent(QWheelEvent *event)
{
    const float steps = static_cast<float>(event->angleDelta().y()) / 120.0f;
    m_distance = std::clamp(m_distance * std::pow(kZoomStep, steps), kMinDistance, kMaxDistance);
    update();
}

void SkeletonView::keyPressEvent(QKeyEvent *event)
{
    switch (event->modifiers() & Qt::ControlModifier ? 0 : event->key()) {
    case Qt::Key_Left:
        m_yawDeg -= kKeyTurnDeg;
        break;
    case Qt::Key_Right:
        m_yawDeg += kKeyTurnDeg;
        break;
    case Qt::Key_Up:
        m_pitchDeg = std::max(m_pitchDeg - kKeyTurnDeg, -kMaxPitch);
        break;
    case Qt::Key_Down:
        m_pitchDeg = std::min(m_pitchDeg + kKeyTurnDeg, kMaxPitch);
        break;
    case Qt::Key_Plus:
    case Qt::Key_Equal: // plus without Shift on many keyboards
        m_distance = std::max(m_distance * kZoomStep, kMinDistance);
        break;
    case Qt::Key_Minus:
        m_distance = std::min(m_distance / kZoomStep, kMaxDistance);
        break;
    case Qt::Key_Home:
        m_yawDeg = kDefaultYawDeg;
        m_pitchDeg = kDefaultPitchDeg;
        m_distance = kDefaultDistance;
        break;
    default:
        QWidget::keyPressEvent(event);
        return;
    }
    update();
}
