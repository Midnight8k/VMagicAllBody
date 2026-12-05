#pragma once

#include "avatar/VrmAvatar.h"

#include <QMatrix4x4>
#include <QOpenGLBuffer>
#include <QOpenGLExtraFunctions>
#include <QOpenGLShaderProgram>
#include <QOpenGLTexture>
#include <QOpenGLVertexArrayObject>
#include <QSize>
#include <QVector3D>

#include <map>
#include <memory>
#include <utility>
#include <vector>

struct RenderCamera
{
    QMatrix4x4 view;
    QMatrix4x4 projection;
    QVector3D position;
    QSize viewport;
};

// Orbit camera around (0, targetY, 0), looking at the avatar's front (+Z) from `distance` metres.
RenderCamera orbitCamera(float targetY, float distance, float yawDeg, float pitchDeg, const QSize &viewport);

// User adjustments on top of the default framing (all zero / one = default front view).
struct CameraControl
{
    float yawDeg = 0.0f;
    float pitchDeg = 0.0f;
    float panY = 0.0f; // metres up from the default target
    float zoom = 1.0f; // multiplies the default distance
};

// Default camera in front of the avatar: the whole body when standing (seated = 0), the torso from the
// waist up when seated (seated = 1), blended in between. It follows the avatar's hip height, so it
// moves down with the avatar as it sits.
RenderCamera avatarCamera(const VrmAvatar &avatar, float seated, const CameraControl &control, const QSize &viewport);

// Draws a VrmAvatar with OpenGL 3.3. Every method must be called with the owning context current.
class AvatarRenderer : protected QOpenGLExtraFunctions
{
public:
    AvatarRenderer();
    ~AvatarRenderer();
    AvatarRenderer(const AvatarRenderer &) = delete;
    AvatarRenderer &operator=(const AvatarRenderer &) = delete;

    bool initialize(QString *error);
    // Uploads meshes and textures. `avatar` must outlive the renderer or be replaced/cleared first.
    void setAvatar(const VrmAvatar *avatar);
    void clearAvatar();
    void render(const RenderCamera &camera);

private:
    struct GpuPrimitive
    {
        std::unique_ptr<QOpenGLVertexArrayObject> vao;
        QOpenGLBuffer position = QOpenGLBuffer(QOpenGLBuffer::VertexBuffer);
        QOpenGLBuffer normal = QOpenGLBuffer(QOpenGLBuffer::VertexBuffer);
        QOpenGLBuffer uv = QOpenGLBuffer(QOpenGLBuffer::VertexBuffer);
        QOpenGLBuffer joints = QOpenGLBuffer(QOpenGLBuffer::VertexBuffer);
        QOpenGLBuffer weights = QOpenGLBuffer(QOpenGLBuffer::VertexBuffer);
        QOpenGLBuffer index = QOpenGLBuffer(QOpenGLBuffer::IndexBuffer);
        int indexCount = 0;
        int mesh = -1;
        int primitive = -1;
        bool skinned = false;
        std::vector<float> uploadedWeights; // morph weights currently in the buffers
    };
    struct DrawItem
    {
        int node = -1;
        int skin = -1;
        int material = -1;
        GpuPrimitive *gpu = nullptr;
    };
    enum class Pass { Surface, Outline, };

    void uploadPrimitive(GpuPrimitive &gpu, const gltf::Primitive &prim);
    void updateMorphs(GpuPrimitive &gpu, const gltf::Primitive &prim, const std::vector<float> &weights);
    QOpenGLTexture *texture(int textureIndex, bool srgb);
    void bindTexture(int unit, const char *sampler, const char *flag, const char *st, const gltf::TextureRef &ref, bool srgb);
    void draw(const DrawItem &item, const RenderCamera &camera, Pass pass);

    QOpenGLShaderProgram m_program;
    GLuint m_jointUbo = 0;
    const VrmAvatar *m_avatar = nullptr;
    std::vector<std::unique_ptr<GpuPrimitive>> m_primitives;
    std::vector<DrawItem> m_opaque;
    std::vector<DrawItem> m_blend;
    std::map<std::pair<int, bool>, std::unique_ptr<QOpenGLTexture>> m_textures;
    std::vector<float> m_jointScratch; // reused joint-matrix upload buffer
    int m_uploadedSkin = -2;
    bool m_initialized = false;
};
