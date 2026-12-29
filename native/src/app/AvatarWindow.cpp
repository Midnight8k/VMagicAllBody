#include "app/AvatarWindow.h"

#include "app/Accessibility.h"
#include "app/AvatarView.h"
#include "avatar/AvatarRenderer.h"
#include "avatar/VrmAvatar.h"

#include <QContextMenuEvent>
#include <QGuiApplication>
#include <QKeyEvent>
#include <QMenu>
#include <QMouseEvent>
#include <QOffscreenSurface>
#include <QOpenGLContext>
#include <QOpenGLExtraFunctions>
#include <QOpenGLFramebufferObject>
#include <QPainter>
#include <QScreen>
#include <QSettings>
#include <QWheelEvent>
#include <QWindow>

#include <algorithm>
#include <functional>
#include <cmath>

namespace {

const QString kGeometryKey = QStringLiteral("avatarWindow/geometry");
const QString kOnTopKey = QStringLiteral("avatarWindow/alwaysOnTop");
const QString kBackdropKey = QStringLiteral("avatarWindow/solidBackdrop");
const QSize kDefaultSize(420, 760);
constexpr int kMinSide = 160;
constexpr float kZoomPerWheelStep = 0.9f;
constexpr float kResizePerWheelStep = 1.1f;
constexpr float kMinZoom = 0.25f;
constexpr float kMaxZoom = 4.0f;
constexpr float kYawStepDeg = 15.0f;
constexpr int kWheelStep = 120;
constexpr int kMsaaSamples = 4;
constexpr int kKeyMove = 20; // pixels per Ctrl+arrow
constexpr int kScreenMarginDivisor = 20; // default position: 5% of the screen width from the right edge

} // namespace

AvatarWindow::AvatarWindow(QWidget *parent)
    : QWidget(parent, Qt::Window | Qt::FramelessWindowHint)
{
    const QSettings settings;
    m_solidBackdrop = settings.value(kBackdropKey, false).toBool();
    setAttribute(Qt::WA_TranslucentBackground, !m_solidBackdrop);
    setWindowTitle(tr("VMagic All Body avatar"));
    setMinimumSize(kMinSide, kMinSide);
    Accessibility::setPicture(this, windowTitle(),
                              tr("Arrow keys turn the view, plus and minus zoom, Home resets it. Ctrl with the arrow keys moves the "
                                 "window, Ctrl with plus or minus resizes it. The menu key opens the options, Escape goes back to "
                                 "the main window."));
    // Fall back to the default spot if nothing was saved or the saved monitor is gone.
    const bool restored = restoreGeometry(settings.value(kGeometryKey).toByteArray());
    if (!restored || !QGuiApplication::screenAt(geometry().center())) {
        resize(kDefaultSize);
        if (const QScreen *screen = QGuiApplication::primaryScreen()) {
            const QRect area = screen->availableGeometry();
            move(area.right() - width() - area.width() / kScreenMarginDivisor, area.bottom() - height());
        }
    }
    setWindowFlag(Qt::WindowStaysOnTopHint, settings.value(kOnTopKey, true).toBool());
}

AvatarWindow::~AvatarWindow()
{
    releaseGl();
}

void AvatarWindow::releaseGl()
{
    if (!m_context)
        return;
    if (m_context->makeCurrent(m_surface.get())) {
        if (m_renderer)
            m_renderer->clearAvatar();
        m_renderer.reset();
        m_fbo.reset();
        m_context->doneCurrent();
    }
    m_renderer.reset();
    m_fbo.reset();
    m_context.reset();
    m_surface.reset();
}

bool AvatarWindow::ensureGl()
{
    if (m_context)
        return true;
    if (!m_glError.isEmpty()) {
        // Already failed once: report again so the caller can react (e.g. bring the avatar back).
        emit renderFailed(m_glError);
        return false;
    }
    auto context = std::make_unique<QOpenGLContext>();
    context->setFormat(QSurfaceFormat::defaultFormat());
    auto surface = std::make_unique<QOffscreenSurface>();
    surface->setFormat(context->format());
    surface->create();
    QString error;
    if (!context->create() || !context->makeCurrent(surface.get())) {
        error = tr("cannot create an OpenGL 3.3 context");
    } else {
        auto renderer = std::make_unique<AvatarRenderer>();
        if (renderer->initialize(&error)) {
            m_renderer = std::move(renderer);
            m_uploadPending = m_avatar != nullptr;
        }
        context->doneCurrent();
    }
    if (!m_renderer) {
        m_glError = tr("The transparent avatar window cannot render: %1").arg(error);
        emit renderFailed(m_glError);
        return false;
    }
    m_context = std::move(context);
    m_surface = std::move(surface);
    return true;
}

void AvatarWindow::setAvatar(std::unique_ptr<VrmAvatar> avatar)
{
    if (m_renderer && m_context->makeCurrent(m_surface.get())) {
        m_renderer->clearAvatar();
        m_context->doneCurrent();
    }
    m_avatar = std::move(avatar);
    m_uploadPending = m_avatar != nullptr;
}

std::unique_ptr<VrmAvatar> AvatarWindow::takeAvatar()
{
    if (m_renderer && m_context->makeCurrent(m_surface.get())) {
        m_renderer->clearAvatar();
        m_context->doneCurrent();
    }
    m_uploadPending = false;
    m_frame = QImage();
    update();
    std::unique_ptr<VrmAvatar> avatar = std::move(m_avatar);
    return avatar;
}

void AvatarWindow::updatePose(const HumanoidRig &rig, const Expressions &expressions, float seated, float dt)
{
    m_seated = seated;
    if (!m_avatar)
        return;
    m_avatar->update(rig, expressions, dt);
    if (isVisible())
        renderFrame();
}

void AvatarWindow::renderFrame()
{
    if (!ensureGl() || !m_context->makeCurrent(m_surface.get()))
        return;
    const qreal dpr = devicePixelRatioF();
    const QSize pixels(std::max(1, static_cast<int>(width() * dpr)), std::max(1, static_cast<int>(height() * dpr)));
    if (!m_fbo || m_fbo->size() != pixels) {
        QOpenGLFramebufferObjectFormat format;
        format.setAttachment(QOpenGLFramebufferObject::CombinedDepthStencil);
        format.setSamples(kMsaaSamples);
        m_fbo = std::make_unique<QOpenGLFramebufferObject>(pixels, format);
    }
    m_fbo->bind();
    auto *f = m_context->extraFunctions();
    f->glViewport(0, 0, pixels.width(), pixels.height());
    if (m_solidBackdrop) // opaque chroma-key colour for OBS
        f->glClearColor(m_backdropColour.redF(), m_backdropColour.greenF(), m_backdropColour.blueF(), 1.0f);
    else // fully transparent: the desktop shows through
        f->glClearColor(0.0f, 0.0f, 0.0f, 0.0f);
    f->glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    if (m_uploadPending) {
        m_renderer->setAvatar(m_avatar.get());
        m_uploadPending = false;
    }
    m_renderer->render(avatarCamera(*m_avatar, m_seated, m_camera, pixels));
    // Blending writes premultiplied colour over the transparent clear, which is what toImage() reports.
    m_frame = m_fbo->toImage();
    m_frame.setDevicePixelRatio(dpr);
    m_fbo->release();
    m_context->doneCurrent();
    update();
}

void AvatarWindow::paintEvent(QPaintEvent *)
{
    QPainter painter(this);
    painter.setCompositionMode(QPainter::CompositionMode_Source);
    painter.fillRect(rect(), m_solidBackdrop ? m_backdropColour : QColor(Qt::transparent));
    if (!m_frame.isNull())
        painter.drawImage(QPoint(0, 0), m_frame);
}

void AvatarWindow::mousePressEvent(QMouseEvent *event)
{
    if (event->button() == Qt::LeftButton && windowHandle())
        windowHandle()->startSystemMove();
}

void AvatarWindow::mouseDoubleClickEvent(QMouseEvent *)
{
    resetView();
}

void AvatarWindow::wheelEvent(QWheelEvent *event)
{
    // Windows may deliver Shift+wheel as horizontal scrolling; accept either axis.
    const QPoint delta = event->angleDelta();
    const float steps = static_cast<float>(delta.y() != 0 ? delta.y() : delta.x()) / kWheelStep;
    if (event->modifiers() & Qt::ControlModifier) {
        resizeBy(std::pow(kResizePerWheelStep, steps));
    } else if (event->modifiers() & Qt::ShiftModifier) {
        m_camera.yawDeg += steps * kYawStepDeg; // turn the view around the avatar
    } else {
        m_camera.zoom = std::clamp(m_camera.zoom * std::pow(kZoomPerWheelStep, steps), kMinZoom, kMaxZoom);
    }
    renderFrame();
}

void AvatarWindow::resizeBy(float factor)
{
    // Around the bottom centre, so the avatar keeps standing in the same spot.
    const QSize newSize(std::max(kMinSide, static_cast<int>(width() * factor)), std::max(kMinSide, static_cast<int>(height() * factor)));
    const QPoint bottomCentre(x() + width() / 2, y() + height());
    setGeometry(bottomCentre.x() - newSize.width() / 2, bottomCentre.y() - newSize.height(), newSize.width(), newSize.height());
}

void AvatarWindow::contextMenuEvent(QContextMenuEvent *event)
{
    QMenu menu(this);
    // React to each action's triggered() signal rather than exec()'s return value: exec() returns nothing
    // when an item is activated through accessibility (screen readers, voice control, UI Automation).
    // The choice runs after the menu has closed, because some choices recreate this window.
    std::function<void()> chosen;
    auto onTriggered = [&menu, &chosen](QAction *action, std::function<void()> run) {
        connect(action, &QAction::triggered, &menu, [&menu, &chosen, run = std::move(run)] {
            chosen = run;
            menu.close();
        });
    };

    QAction *onTop = menu.addAction(tr("Always on top"));
    onTop->setCheckable(true);
    onTop->setChecked(alwaysOnTop());
    onTriggered(onTop, [this, onTopNow = !onTop->isChecked()] { setAlwaysOnTop(onTopNow); });
    onTriggered(menu.addAction(tr("Reset view")), [this] { resetView(); });

    QMenu *backdrop = menu.addMenu(tr("Background"));
    QAction *transparent = backdrop->addAction(tr("Transparent (desktop, click-through)"));
    QAction *solid = backdrop->addAction(tr("Solid colour (for OBS capture)"));
    transparent->setCheckable(true);
    solid->setCheckable(true);
    transparent->setChecked(!m_solidBackdrop);
    solid->setChecked(m_solidBackdrop);
    onTriggered(transparent, [this] { setSolidBackdrop(false); });
    onTriggered(solid, [this] { setSolidBackdrop(true); });
    menu.addSeparator();

    // The text after the tab is only a hint: Ctrl+B / Ctrl+H are application shortcuts owned by the main window.
    QAction *seated = menu.addAction(tr("Seated (upper body only)") + QLatin1Char('\t') + tr("Ctrl+B"));
    seated->setCheckable(true);
    seated->setChecked(m_bodyMode == BodyMode::Seated);
    const BodyMode otherMode = m_bodyMode == BodyMode::Seated ? BodyMode::FullBody : BodyMode::Seated;
    onTriggered(seated, [this, otherMode] { emit bodyModeRequested(otherMode); });
    QAction *hands = menu.addAction(tr("Track hands (seated)") + QLatin1Char('\t') + tr("Ctrl+H"));
    hands->setCheckable(true);
    hands->setChecked(m_seatedHands);
    hands->setEnabled(m_bodyMode == BodyMode::Seated);
    onTriggered(hands, [this, handsNow = !m_seatedHands] { emit seatedHandsRequested(handsNow); });
    menu.addSeparator();
    onTriggered(menu.addAction(tr("Back to main window")), [this] { emit returnRequested(); });

    menu.exec(event->globalPos());
    if (chosen)
        chosen();
}

void AvatarWindow::keyPressEvent(QKeyEvent *event)
{
    const int key = event->key();
    if (key == Qt::Key_Escape) {
        emit returnRequested();
        return;
    }
    if (event->modifiers() & Qt::ControlModifier) {
        if (key == Qt::Key_Left || key == Qt::Key_Right)
            move(x() + (key == Qt::Key_Left ? -kKeyMove : kKeyMove), y());
        else if (key == Qt::Key_Up || key == Qt::Key_Down)
            move(x(), y() + (key == Qt::Key_Up ? -kKeyMove : kKeyMove));
        else if (key == Qt::Key_Plus || key == Qt::Key_Equal)
            resizeBy(kResizePerWheelStep);
        else if (key == Qt::Key_Minus)
            resizeBy(1.0f / kResizePerWheelStep);
        else
            QWidget::keyPressEvent(event);
        return;
    }
    if (m_avatar && moveCameraByKey(m_camera, key, m_avatar->height()))
        renderFrame();
    else
        QWidget::keyPressEvent(event);
}

void AvatarWindow::closeEvent(QCloseEvent *event)
{
    // Alt+F4 and taskbar close mean "put the avatar back", not "lose it".
    event->ignore();
    emit returnRequested();
}

void AvatarWindow::hideEvent(QHideEvent *event)
{
    QSettings().setValue(kGeometryKey, saveGeometry());
    QWidget::hideEvent(event);
}

void AvatarWindow::setSolidBackdrop(bool solid)
{
    if (solid == m_solidBackdrop)
        return;
    m_solidBackdrop = solid;
    QSettings().setValue(kBackdropKey, solid);
    // Switching between a layered (per-pixel alpha) and a normal window needs a new native window.
    const bool wasVisible = isVisible();
    const QRect frame = geometry();
    if (wasVisible)
        hide();
    setAttribute(Qt::WA_TranslucentBackground, !solid);
    // Windows makes the window layered when its surface has an alpha channel, which is fixed when the
    // native window is created; destroy it so show() creates a new one from the attribute above.
    // (setWindowFlags() with unchanged flags would not recreate it.)
    destroy();
    setGeometry(frame);
    if (wasVisible) {
        show();
        renderFrame();
    }
}

void AvatarWindow::setBackdropColour(const QColor &colour)
{
    m_backdropColour = colour;
    if (m_solidBackdrop && isVisible())
        renderFrame();
}

void AvatarWindow::setAlwaysOnTop(bool on)
{
    QSettings().setValue(kOnTopKey, on);
    const bool wasVisible = isVisible();
    setWindowFlag(Qt::WindowStaysOnTopHint, on);
    if (wasVisible)
        show(); // changing window flags hides the window
}

void AvatarWindow::setCamera(const CameraControl &camera)
{
    if (!m_avatar)
        return;
    m_camera = withinReach(camera, m_avatar->height());
    renderFrame();
}

void AvatarWindow::resetView()
{
    m_camera = CameraControl{};
    renderFrame();
}
