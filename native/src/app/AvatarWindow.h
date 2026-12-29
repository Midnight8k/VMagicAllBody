#pragma once

#include "avatar/AvatarRenderer.h"
#include "solver/AvatarSolver.h"
#include "solver/HumanoidRig.h"

#include <QColor>
#include <QImage>
#include <QSize>
#include <QWidget>

#include <memory>

class QOffscreenSurface;
class QOpenGLContext;
class QOpenGLFramebufferObject;
class VrmAvatar;

// Frameless, per-pixel transparent desktop window showing only the avatar ("desktop mascot").
// The avatar is rendered offscreen and composited as an ARGB image, so fully transparent pixels let
// mouse clicks through to the windows behind. Drag the avatar to move the window, scroll to zoom,
// Ctrl+scroll to resize, double-click to reset the view, right-click for options. With the keyboard:
// moveCameraByKey() for the view, Ctrl+arrows to move the window, Ctrl+plus/minus to resize it, the menu key
// for options, Esc to go back to the main window.
class AvatarWindow : public QWidget
{
    Q_OBJECT

public:
    explicit AvatarWindow(QWidget *parent = nullptr);
    ~AvatarWindow() override;
    Q_DISABLE_COPY_MOVE(AvatarWindow)

    void setAvatar(std::unique_ptr<VrmAvatar> avatar);
    std::unique_ptr<VrmAvatar> takeAvatar();
    bool hasAvatar() const { return m_avatar != nullptr; }
    // Current body mode, shown as a checkable item in the context menu.
    void setBodyMode(BodyMode mode) { m_bodyMode = mode; }
    // Whether seated hand tracking is on, shown as a checkable item in the context menu.
    void setSeatedHands(bool on) { m_seatedHands = on; }
    // Solid backdrop: an opaque window filled with `colour` behind the avatar, so OBS Window Capture
    // (which cannot keep a layered window's transparency) can remove it with a Chroma Key filter.
    // Transparent (the default) is the click-through desktop mascot. The choice is remembered.
    void setSolidBackdrop(bool solid);
    bool solidBackdrop() const { return m_solidBackdrop; }
    void setBackdropColour(const QColor &colour);
    void setAlwaysOnTop(bool on); // remembered
    bool alwaysOnTop() const { return windowFlags().testFlag(Qt::WindowStaysOnTopHint); }
    CameraControl camera() const { return m_camera; }
    void setCamera(const CameraControl &camera);
    void resetView();
    QImage picture() const { return m_frame; } // the last one drawn; see-through unless the backdrop is solid

    // Advances the avatar and renders a new frame.
    // `seated` (0..1, from AvatarSolver::seatedAmount) picks the whole-body or the torso framing.
    void updatePose(const HumanoidRig &rig, const Expressions &expressions, float seated, float dt);

signals:
    // The user closed the window or chose "Back to main window".
    void returnRequested();
    // The user picked a body mode from the context menu.
    void bodyModeRequested(BodyMode mode);
    // The user switched seated hand tracking from the context menu.
    void seatedHandsRequested(bool on);
    void renderFailed(const QString &message);

protected:
    void paintEvent(QPaintEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseDoubleClickEvent(QMouseEvent *event) override;
    void wheelEvent(QWheelEvent *event) override;
    void contextMenuEvent(QContextMenuEvent *event) override;
    void keyPressEvent(QKeyEvent *event) override;
    void closeEvent(QCloseEvent *event) override;
    void hideEvent(QHideEvent *event) override;

private:
    bool ensureGl();
    void renderFrame();
    void releaseGl();
    void resizeBy(float factor); // around the bottom centre

    std::unique_ptr<VrmAvatar> m_avatar;
    std::unique_ptr<QOpenGLContext> m_context;
    std::unique_ptr<QOffscreenSurface> m_surface;
    std::unique_ptr<QOpenGLFramebufferObject> m_fbo;
    std::unique_ptr<AvatarRenderer> m_renderer;
    bool m_uploadPending = false;
    QString m_glError; // set once if OpenGL could not be initialised
    QImage m_frame;
    CameraControl m_camera;
    float m_seated = 0.0f;
    BodyMode m_bodyMode = BodyMode::FullBody;
    bool m_seatedHands = true;
    bool m_solidBackdrop = false;
    QColor m_backdropColour = QColor(0, 177, 64); // replaced by the main window's background colour
};
