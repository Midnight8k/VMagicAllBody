#pragma once

#include "avatar/AvatarRenderer.h"
#include "solver/AvatarSolver.h"
#include "solver/HumanoidRig.h"

#include <QColor>
#include <QOpenGLWidget>
#include <QPointF>

#include <memory>


// Moves the camera like the mouse does: arrow keys turn it around the avatar, plus and minus zoom, Page Up and
// Page Down move it up and down, Home resets it. Returns false for any other key.
bool moveCameraByKey(CameraControl &camera, int key, float avatarHeight);
// The same camera within what the mouse and the keys can reach.
CameraControl withinReach(CameraControl camera, float avatarHeight);

// Renders the user's VRM driven by the solved rig. Left-drag orbits, right-drag moves the view up
// and down, the wheel zooms; for the keyboard see moveCameraByKey().
class AvatarView : public QOpenGLWidget
{
    Q_OBJECT

public:
    explicit AvatarView(QWidget *parent = nullptr);
    ~AvatarView() override;
    Q_DISABLE_COPY_MOVE(AvatarView)

    // Takes ownership; GPU upload happens on the next paint.
    void setAvatar(std::unique_ptr<VrmAvatar> avatar);
    // Hands the avatar to another view (e.g. the pop-out window); this view becomes empty.
    std::unique_ptr<VrmAvatar> takeAvatar();
    bool hasAvatar() const { return m_avatar != nullptr; }

    // `seated` (0..1, from AvatarSolver::seatedAmount) picks the whole-body or the torso framing.
    void updatePose(const HumanoidRig &rig, const Expressions &expressions, float seated, float dt);
    void setBackgroundColor(const QColor &colour);
    QColor backgroundColor() const { return m_background; }
    void resetCamera();
    CameraControl camera() const { return m_camera; }
    void setCamera(const CameraControl &camera);

signals:
    void renderFailed(const QString &message);

protected:
    void initializeGL() override;
    void paintGL() override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void wheelEvent(QWheelEvent *event) override;
    void mouseDoubleClickEvent(QMouseEvent *event) override;
    void keyPressEvent(QKeyEvent *event) override;

private:
    void releaseGl();
    void detachRenderer();

    std::unique_ptr<VrmAvatar> m_avatar;
    std::unique_ptr<AvatarRenderer> m_renderer;
    bool m_uploadPending = false;
    QColor m_background = QColor(27, 29, 34);
    CameraControl m_camera;
    float m_seated = 0.0f;
    QPointF m_lastMouse;
};
