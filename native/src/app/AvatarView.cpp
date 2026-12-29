#include "app/AvatarView.h"

#include "app/Accessibility.h"
#include "avatar/AvatarRenderer.h"
#include "avatar/VrmAvatar.h"

#include <QKeyEvent>
#include <QMouseEvent>
#include <QOpenGLContext>
#include <QOpenGLExtraFunctions>
#include <QWheelEvent>

#include <algorithm>
#include <cmath>

namespace {

constexpr float kOrbitDegreesPerPixel = 0.4f;
constexpr float kPanPerPixel = 0.002f; // fraction of the avatar height per pixel at the default zoom
constexpr float kZoomPerWheelStep = 0.9f;
constexpr float kMinZoom = 0.15f;
constexpr float kMaxZoom = 4.0f;
constexpr float kMaxPitch = 80.0f;
constexpr int kWheelStep = 120;
constexpr float kKeyTurnDeg = 10.0f;
constexpr float kKeyPan = 0.05f; // fraction of the avatar height
constexpr float kDefaultAvatarHeight = 1.6f;
constexpr float kMaxPan = 1.0f; // of the avatar height, for withinReach()

} // namespace

bool moveCameraByKey(CameraControl &camera, int key, float avatarHeight)
{
    switch (key) {
    case Qt::Key_Left:
        camera.yawDeg -= kKeyTurnDeg;
        return true;
    case Qt::Key_Right:
        camera.yawDeg += kKeyTurnDeg;
        return true;
    case Qt::Key_Up:
        camera.pitchDeg = std::max(camera.pitchDeg - kKeyTurnDeg, -kMaxPitch);
        return true;
    case Qt::Key_Down:
        camera.pitchDeg = std::min(camera.pitchDeg + kKeyTurnDeg, kMaxPitch);
        return true;
    case Qt::Key_Plus:
    case Qt::Key_Equal: // plus without Shift on many keyboards
        camera.zoom = std::max(camera.zoom * kZoomPerWheelStep, kMinZoom);
        return true;
    case Qt::Key_Minus:
        camera.zoom = std::min(camera.zoom / kZoomPerWheelStep, kMaxZoom);
        return true;
    case Qt::Key_PageUp:
        camera.panY += kKeyPan * avatarHeight * camera.zoom;
        return true;
    case Qt::Key_PageDown:
        camera.panY -= kKeyPan * avatarHeight * camera.zoom;
        return true;
    case Qt::Key_Home:
        camera = CameraControl{};
        return true;
    default:
        return false;
    }
}

CameraControl withinReach(CameraControl camera, float avatarHeight)
{
    camera.yawDeg = std::remainder(camera.yawDeg, 360.0f);
    camera.pitchDeg = std::clamp(camera.pitchDeg, -kMaxPitch, kMaxPitch);
    camera.zoom = std::clamp(camera.zoom, kMinZoom, kMaxZoom);
    camera.panY = std::clamp(camera.panY, -kMaxPan * avatarHeight, kMaxPan * avatarHeight);
    return camera;
}

AvatarView::AvatarView(QWidget *parent)
    : QOpenGLWidget(parent)
{
    setMinimumSize(320, 160);
    setFocusPolicy(Qt::TabFocus);
    Accessibility::setPicture(this, tr("Avatar"),
                              tr("Arrow keys turn the view, plus and minus zoom, Page Up and Page Down move it, Home resets it."));
}

AvatarView::~AvatarView()
{
    if (m_renderer) {
        makeCurrent();
        releaseGl();
        doneCurrent();
    }
}

void AvatarView::releaseGl()
{
    if (m_renderer) {
        m_renderer->clearAvatar();
        m_renderer.reset();
    }
    m_uploadPending = m_avatar != nullptr; // re-upload if a new context appears
}

void AvatarView::detachRenderer()
{
    // The renderer holds GPU copies of the current avatar; drop them with the context current.
    if (m_renderer) {
        makeCurrent();
        m_renderer->clearAvatar();
        doneCurrent();
    }
}

void AvatarView::setAvatar(std::unique_ptr<VrmAvatar> avatar)
{
    detachRenderer();
    m_avatar = std::move(avatar);
    m_uploadPending = m_avatar != nullptr;
    resetCamera();
    update();
}

std::unique_ptr<VrmAvatar> AvatarView::takeAvatar()
{
    detachRenderer();
    m_uploadPending = false;
    std::unique_ptr<VrmAvatar> avatar = std::move(m_avatar);
    update();
    return avatar;
}

void AvatarView::updatePose(const HumanoidRig &rig, const Expressions &expressions, float seated, float dt)
{
    m_seated = seated;
    if (!m_avatar)
        return;
    m_avatar->update(rig, expressions, dt);
    update();
}

void AvatarView::setBackgroundColor(const QColor &colour)
{
    m_background = colour;
    update();
}

void AvatarView::resetCamera()
{
    m_camera = CameraControl{};
    update();
}

void AvatarView::setCamera(const CameraControl &camera)
{
    m_camera = withinReach(camera, m_avatar ? m_avatar->height() : kDefaultAvatarHeight);
    update();
}

void AvatarView::initializeGL()
{
    connect(context(), &QOpenGLContext::aboutToBeDestroyed, this, [this] {
        makeCurrent();
        releaseGl();
        doneCurrent();
    });
    auto renderer = std::make_unique<AvatarRenderer>();
    QString error;
    if (!renderer->initialize(&error)) {
        emit renderFailed(tr("Could not start the avatar renderer: %1").arg(error));
        return;
    }
    m_renderer = std::move(renderer);
    m_uploadPending = m_avatar != nullptr;
}

void AvatarView::paintGL()
{
    auto *f = context()->extraFunctions();
    f->glClearColor(m_background.redF(), m_background.greenF(), m_background.blueF(), 1.0f);
    f->glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    if (!m_renderer || !m_avatar)
        return;
    if (m_uploadPending) {
        m_renderer->setAvatar(m_avatar.get());
        m_uploadPending = false;
    }
    const qreal dpr = devicePixelRatioF();
    const QSize viewport(static_cast<int>(width() * dpr), static_cast<int>(height() * dpr));
    m_renderer->render(avatarCamera(*m_avatar, m_seated, m_camera, viewport));
}

void AvatarView::mousePressEvent(QMouseEvent *event)
{
    m_lastMouse = event->position();
}

void AvatarView::mouseMoveEvent(QMouseEvent *event)
{
    const QPointF delta = event->position() - m_lastMouse;
    m_lastMouse = event->position();
    if (event->buttons() & Qt::LeftButton) {
        m_camera.yawDeg += static_cast<float>(delta.x()) * kOrbitDegreesPerPixel;
        m_camera.pitchDeg = std::clamp(m_camera.pitchDeg + static_cast<float>(delta.y()) * kOrbitDegreesPerPixel, -kMaxPitch, kMaxPitch);
    } else if (event->buttons() & Qt::RightButton) {
        const float h = m_avatar ? m_avatar->height() : kDefaultAvatarHeight;
        m_camera.panY += static_cast<float>(delta.y()) * kPanPerPixel * h * m_camera.zoom;
    } else {
        return;
    }
    update();
}

void AvatarView::wheelEvent(QWheelEvent *event)
{
    const float steps = static_cast<float>(event->angleDelta().y()) / kWheelStep;
    m_camera.zoom = std::clamp(m_camera.zoom * std::pow(kZoomPerWheelStep, steps), kMinZoom, kMaxZoom);
    update();
}

void AvatarView::keyPressEvent(QKeyEvent *event)
{
    if (event->modifiers() & Qt::ControlModifier
        || !moveCameraByKey(m_camera, event->key(), m_avatar ? m_avatar->height() : kDefaultAvatarHeight)) {
        QOpenGLWidget::keyPressEvent(event);
        return;
    }
    update();
}

void AvatarView::mouseDoubleClickEvent(QMouseEvent *)
{
    resetCamera();
}
