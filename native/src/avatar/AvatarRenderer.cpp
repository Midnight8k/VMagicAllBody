#include "avatar/AvatarRenderer.h"

#include <QDebug>
#include <QFile>

#include <algorithm>
#include <cmath>

namespace {

constexpr int kMaxJoints = kMaxJointsPerSkin; // must match u_joints[] in mtoon.vert
constexpr GLsizeiptr kJointUboBytes = kMaxJoints * 16 * sizeof(float);
constexpr float kMorphEpsilon = 1.0e-4f;
constexpr float kMaxAnisotropy = 8.0f;
// Key light from the upper front (the camera side), plus soft ambient.
const QVector3D kLightDir = QVector3D(0.35f, 0.65f, 1.0f).normalized();
const QVector3D kLightColor(1.0f, 1.0f, 1.0f);
const QVector3D kAmbient(1.0f, 1.0f, 1.0f);

enum Attribute : GLuint { Position = 0, Normal = 1, Uv = 2, Joints = 3, Weights = 4, };
enum TextureUnit : int { LitUnit = 0, ShadeUnit = 1, EmissiveUnit = 2, OutlineWidthUnit = 3, };

QString readResource(const QString &path)
{
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly))
        return {};
    return QString::fromUtf8(f.readAll());
}

QVector4D textureST(const gltf::TextureRef &ref)
{
    return {ref.offset.x(), ref.offset.y(), ref.scale.x(), ref.scale.y()};
}

int alphaModeIndex(gltf::AlphaMode mode)
{
    switch (mode) {
    case gltf::AlphaMode::Mask:
        return 1;
    case gltf::AlphaMode::Blend:
        return 2;
    case gltf::AlphaMode::Opaque:
        break;
    }
    return 0;
}

int shadingIndex(ShadingModel s)
{
    switch (s) {
    case ShadingModel::MToon0:
        return 0;
    case ShadingModel::Unlit:
        return 2;
    case ShadingModel::MToon1:
        break;
    }
    return 1;
}

constexpr float kFovDeg = 30.0f;
constexpr float kNearPlane = 0.05f;
constexpr float kFarPlane = 100.0f;

} // namespace

RenderCamera orbitCamera(float targetY, float distance, float yawDeg, float pitchDeg, const QSize &viewport)
{
    RenderCamera cam;
    cam.viewport = viewport;
    cam.view.translate(0.0f, 0.0f, -distance);
    cam.view.rotate(pitchDeg, 1.0f, 0.0f, 0.0f);
    cam.view.rotate(yawDeg, 0.0f, 1.0f, 0.0f);
    cam.view.translate(0.0f, -targetY, 0.0f);
    cam.projection.perspective(kFovDeg, static_cast<float>(viewport.width()) / std::max(1, viewport.height()), kNearPlane, kFarPlane);
    cam.position = cam.view.inverted().map(QVector3D(0.0f, 0.0f, 0.0f));
    return cam;
}

RenderCamera avatarCamera(const VrmAvatar &avatar, float seated, const CameraControl &control, const QSize &viewport)
{
    constexpr float kStandingTargetFraction = 0.5f; // look at the middle of the body
    constexpr float kStandingDistanceToHeight = 2.1f; // fits a standing avatar with the 30 degree lens
    // Seated torso framing, as fractions of the avatar height: the bottom edge sits just above the
    // hips (hiding the thighs), the top edge leaves a little room above the head, and the view is
    // wide enough for the shoulders and the arms at the sides.
    constexpr float kSeatedBottomAboveHips = 0.03f;
    constexpr float kSeatedHeadroom = 0.06f;
    constexpr float kSeatedTorsoWidth = 0.42f;
    constexpr float kSeatedMargin = 1.05f;
    constexpr float kDegToRad = 3.14159265358979f / 180.0f;

    const float h = avatar.height();
    const float s = std::clamp(seated, 0.0f, 1.0f);
    const float standTarget = h * kStandingTargetFraction;
    const float standDistance = h * kStandingDistanceToHeight;

    const float hips = avatar.hipsHeight();
    const float bottom = hips + h * kSeatedBottomAboveHips;
    const float top = hips + (h - avatar.restHipsHeight()) + h * kSeatedHeadroom;
    const float tanHalfV = std::tan(kFovDeg * 0.5f * kDegToRad);
    const float aspect = static_cast<float>(std::max(1, viewport.width())) / static_cast<float>(std::max(1, viewport.height()));
    const float seatDistance = kSeatedMargin * std::max((top - bottom) * 0.5f / tanHalfV,
                                                        h * kSeatedTorsoWidth * 0.5f / (tanHalfV * aspect));
    const float seatTarget = (top + bottom) * 0.5f;

    const float target = standTarget + (seatTarget - standTarget) * s + control.panY;
    const float distance = (standDistance + (seatDistance - standDistance) * s) * control.zoom;
    return orbitCamera(target, distance, control.yawDeg, control.pitchDeg, viewport);
}

AvatarRenderer::AvatarRenderer() = default;

AvatarRenderer::~AvatarRenderer()
{
    // GL objects must be released with the context current; owners call clearAvatar() first.
    if (m_initialized && QOpenGLContext::currentContext()) {
        clearAvatar();
        if (m_jointUbo)
            glDeleteBuffers(1, &m_jointUbo);
    }
}

bool AvatarRenderer::initialize(QString *error)
{
    initializeOpenGLFunctions();
    const QString vs = readResource(QStringLiteral(":/shaders/mtoon.vert"));
    const QString fs = readResource(QStringLiteral(":/shaders/mtoon.frag"));
    if (!m_program.addShaderFromSourceCode(QOpenGLShader::Vertex, vs)
        || !m_program.addShaderFromSourceCode(QOpenGLShader::Fragment, fs) || !m_program.link()) {
        if (error)
            *error = m_program.log();
        return false;
    }
    const GLuint block = glGetUniformBlockIndex(m_program.programId(), "Joints");
    if (block != GL_INVALID_INDEX)
        glUniformBlockBinding(m_program.programId(), block, 0);
    glGenBuffers(1, &m_jointUbo);
    glBindBuffer(GL_UNIFORM_BUFFER, m_jointUbo);
    glBufferData(GL_UNIFORM_BUFFER, kJointUboBytes, nullptr, GL_DYNAMIC_DRAW);
    glBindBuffer(GL_UNIFORM_BUFFER, 0);
    m_initialized = true;
    return true;
}

void AvatarRenderer::clearAvatar()
{
    m_opaque.clear();
    m_blend.clear();
    m_primitives.clear(); // QOpenGLBuffer / VAO destructors free GL objects (context is current)
    m_textures.clear();
    m_avatar = nullptr;
}

void AvatarRenderer::setAvatar(const VrmAvatar *avatar)
{
    clearAvatar();
    m_avatar = avatar;
    if (!avatar)
        return;
    const gltf::Model &model = avatar->model();
    // One GPU primitive per (mesh, primitive); nodes that share a mesh share the buffers.
    std::vector<std::vector<GpuPrimitive *>> byMesh(model.meshes.size());
    for (size_t mi = 0; mi < model.meshes.size(); ++mi) {
        const auto &mesh = model.meshes[mi];
        for (size_t pi = 0; pi < mesh.primitives.size(); ++pi) {
            auto gpu = std::make_unique<GpuPrimitive>();
            gpu->mesh = static_cast<int>(mi);
            gpu->primitive = static_cast<int>(pi);
            uploadPrimitive(*gpu, mesh.primitives[pi]);
            byMesh[mi].push_back(gpu.get());
            m_primitives.push_back(std::move(gpu));
        }
    }
    for (size_t ni = 0; ni < model.nodes.size(); ++ni) {
        const auto &node = model.nodes[ni];
        if (node.mesh < 0)
            continue;
        for (GpuPrimitive *gpu : byMesh[static_cast<size_t>(node.mesh)]) {
            DrawItem item;
            item.node = static_cast<int>(ni);
            item.skin = node.skin;
            item.material = model.meshes[static_cast<size_t>(node.mesh)].primitives[static_cast<size_t>(gpu->primitive)].material;
            item.gpu = gpu;
            const bool blend = item.material >= 0
                               && avatar->materials()[static_cast<size_t>(item.material)].alphaMode == gltf::AlphaMode::Blend;
            (blend ? m_blend : m_opaque).push_back(item);
        }
    }
    const auto &mats = avatar->materials();
    std::stable_sort(m_blend.begin(), m_blend.end(), [&mats](const DrawItem &a, const DrawItem &b) {
        return mats[static_cast<size_t>(a.material)].renderQueue < mats[static_cast<size_t>(b.material)].renderQueue;
    });
}

void AvatarRenderer::uploadPrimitive(GpuPrimitive &gpu, const gltf::Primitive &prim)
{
    const auto n = static_cast<int>(prim.position.size());
    const bool morphs = !prim.targets.empty();
    gpu.vao = std::make_unique<QOpenGLVertexArrayObject>();
    gpu.vao->create();
    gpu.vao->bind();

    auto attribute = [this](QOpenGLBuffer &buffer, GLuint location, int components, const void *data, int bytes,
                            QOpenGLBuffer::UsagePattern usage) {
        buffer.create();
        buffer.setUsagePattern(usage);
        buffer.bind();
        buffer.allocate(data, bytes);
        glEnableVertexAttribArray(location);
        glVertexAttribPointer(location, components, GL_FLOAT, GL_FALSE, 0, nullptr);
    };
    const auto usage = morphs ? QOpenGLBuffer::DynamicDraw : QOpenGLBuffer::StaticDraw;
    attribute(gpu.position, Position, 3, prim.position.data(), n * 12, usage);
    std::vector<QVector3D> normals = prim.normal;
    if (normals.empty())
        normals.assign(static_cast<size_t>(n), QVector3D(0.0f, 1.0f, 0.0f));
    attribute(gpu.normal, Normal, 3, normals.data(), n * 12, usage);
    std::vector<QVector2D> uvs = prim.uv0;
    if (uvs.empty())
        uvs.assign(static_cast<size_t>(n), QVector2D());
    attribute(gpu.uv, Uv, 2, uvs.data(), n * 8, QOpenGLBuffer::StaticDraw);

    gpu.skinned = !prim.joints.empty();
    if (gpu.skinned) {
        std::vector<float> joints(static_cast<size_t>(n) * 4);
        for (int i = 0; i < n; ++i)
            for (int k = 0; k < 4; ++k)
                joints[static_cast<size_t>(i) * 4 + k] = std::min<float>(prim.joints[static_cast<size_t>(i)][static_cast<size_t>(k)], kMaxJoints - 1);
        attribute(gpu.joints, Joints, 4, joints.data(), n * 16, QOpenGLBuffer::StaticDraw);
        attribute(gpu.weights, Weights, 4, prim.weights.data(), n * 16, QOpenGLBuffer::StaticDraw);
    } else {
        glDisableVertexAttribArray(Joints);
        glDisableVertexAttribArray(Weights);
        glVertexAttrib4f(Weights, 0.0f, 0.0f, 0.0f, 0.0f);
    }

    gpu.index.create();
    gpu.index.bind();
    gpu.index.allocate(prim.indices.data(), static_cast<int>(prim.indices.size() * sizeof(quint32)));
    gpu.indexCount = static_cast<int>(prim.indices.size());
    gpu.vao->release();
    gpu.uploadedWeights.assign(prim.targets.size(), 0.0f);
}

void AvatarRenderer::updateMorphs(GpuPrimitive &gpu, const gltf::Primitive &prim, const std::vector<float> &weights)
{
    if (prim.targets.empty())
        return;
    bool changed = false;
    for (size_t k = 0; k < gpu.uploadedWeights.size(); ++k) {
        const float w = k < weights.size() ? weights[k] : 0.0f;
        changed = changed || std::abs(w - gpu.uploadedWeights[k]) > kMorphEpsilon;
    }
    if (!changed)
        return;
    std::vector<QVector3D> pos = prim.position;
    std::vector<QVector3D> nrm = prim.normal.empty() ? std::vector<QVector3D>(pos.size(), QVector3D(0, 1, 0)) : prim.normal;
    for (size_t k = 0; k < prim.targets.size(); ++k) {
        const float w = k < weights.size() ? weights[k] : 0.0f;
        gpu.uploadedWeights[k] = w;
        if (w <= kMorphEpsilon)
            continue;
        const auto &t = prim.targets[k];
        for (size_t i = 0; i < t.position.size(); ++i)
            pos[i] += t.position[i] * w;
        for (size_t i = 0; i < t.normal.size(); ++i)
            nrm[i] += t.normal[i] * w;
    }
    gpu.position.bind();
    gpu.position.write(0, pos.data(), static_cast<int>(pos.size() * 12));
    gpu.normal.bind();
    gpu.normal.write(0, nrm.data(), static_cast<int>(nrm.size() * 12));
}

QOpenGLTexture *AvatarRenderer::texture(int textureIndex, bool srgb)
{
    const gltf::Model &model = m_avatar->model();
    if (textureIndex < 0 || textureIndex >= static_cast<int>(model.textures.size()))
        return nullptr;
    const auto key = std::make_pair(textureIndex, srgb);
    if (const auto it = m_textures.find(key); it != m_textures.end())
        return it->second.get();
    const gltf::Texture &t = model.textures[static_cast<size_t>(textureIndex)];
    QOpenGLTexture *result = nullptr;
    if (t.image >= 0 && !model.images[static_cast<size_t>(t.image)].isNull()) {
        const QImage &img = model.images[static_cast<size_t>(t.image)]; // RGBA8888, rows top to bottom
        auto tex = std::make_unique<QOpenGLTexture>(QOpenGLTexture::Target2D);
        tex->setFormat(srgb ? QOpenGLTexture::SRGB8_Alpha8 : QOpenGLTexture::RGBA8_UNorm);
        tex->setSize(img.width(), img.height());
        tex->setMipLevels(tex->maximumMipLevels());
        tex->allocateStorage(QOpenGLTexture::RGBA, QOpenGLTexture::UInt8);
        // Uploaded without flipping: glTF UV (0,0) is the image's top-left, which is row 0 here.
        tex->setData(QOpenGLTexture::RGBA, QOpenGLTexture::UInt8, img.constBits());
        tex->generateMipMaps();
        tex->setMinMagFilters(QOpenGLTexture::LinearMipMapLinear, QOpenGLTexture::Linear);
        tex->setMaximumAnisotropy(kMaxAnisotropy);
        tex->setWrapMode(QOpenGLTexture::DirectionS, t.repeatS ? QOpenGLTexture::Repeat : QOpenGLTexture::ClampToEdge);
        tex->setWrapMode(QOpenGLTexture::DirectionT, t.repeatT ? QOpenGLTexture::Repeat : QOpenGLTexture::ClampToEdge);
        result = tex.get();
        m_textures[key] = std::move(tex);
    } else {
        m_textures[key] = nullptr;
    }
    return result;
}

void AvatarRenderer::bindTexture(int unit, const char *sampler, const char *flag, const char *st,
                                 const gltf::TextureRef &ref, bool srgb)
{
    QOpenGLTexture *tex = ref.valid() ? texture(ref.texture, srgb) : nullptr;
    m_program.setUniformValue(flag, tex != nullptr);
    if (!tex)
        return;
    tex->bind(static_cast<GLuint>(unit));
    m_program.setUniformValue(sampler, unit);
    m_program.setUniformValue(st, textureST(ref));
}

void AvatarRenderer::draw(const DrawItem &item, const RenderCamera &camera, Pass pass)
{
    static const MToonMaterial kDefault;
    const MToonMaterial &mat = item.material >= 0 ? m_avatar->materials()[static_cast<size_t>(item.material)] : kDefault;
    const bool outline = pass == Pass::Outline;
    if (outline && (mat.outlineMode == OutlineMode::None || mat.outlineWidth <= 0.0f))
        return;

    const auto &world = m_avatar->worldMatrices();
    const bool skinned = item.skin >= 0 && item.gpu->skinned;
    if (skinned && item.skin != m_uploadedSkin) {
        const gltf::Skin &skin = m_avatar->model().skins[static_cast<size_t>(item.skin)];
        const size_t count = std::min<size_t>(skin.joints.size(), kMaxJoints); // VrmAvatar rejects larger skins
        m_jointScratch.resize(count * 16);
        for (size_t j = 0; j < count; ++j) {
            const int node = skin.joints[j];
            const QMatrix4x4 m = (node >= 0 ? world[static_cast<size_t>(node)] : QMatrix4x4()) * skin.inverseBind[j];
            std::copy(m.constData(), m.constData() + 16, m_jointScratch.begin() + static_cast<std::ptrdiff_t>(j * 16));
        }
        glBindBuffer(GL_UNIFORM_BUFFER, m_jointUbo);
        glBufferSubData(GL_UNIFORM_BUFFER, 0, static_cast<GLsizeiptr>(m_jointScratch.size() * sizeof(float)), m_jointScratch.data());
        m_uploadedSkin = item.skin;
    }
    m_program.setUniformValue("u_skinned", skinned);
    m_program.setUniformValue("u_model", world[static_cast<size_t>(item.node)]);

    // Material
    m_program.setUniformValue("u_shading", shadingIndex(mat.shading));
    m_program.setUniformValue("u_litColor", mat.litColor);
    bindTexture(LitUnit, "u_litTex", "u_hasLitTex", "u_litST", mat.litTexture, true);
    m_program.setUniformValue("u_shadeColor", mat.shadeColor);
    bindTexture(ShadeUnit, "u_shadeTex", "u_hasShadeTex", "u_shadeST", mat.shadeTexture, true);
    m_program.setUniformValue("u_shadingShift", mat.shadingShift);
    m_program.setUniformValue("u_shadingToony", mat.shadingToony);
    m_program.setUniformValue("u_emissive", mat.emissive);
    bindTexture(EmissiveUnit, "u_emissiveTex", "u_hasEmissiveTex", "u_emissiveST", mat.emissiveTexture, true);
    m_program.setUniformValue("u_rimColor", mat.rimColor);
    m_program.setUniformValue("u_rimPower", mat.rimFresnelPower);
    m_program.setUniformValue("u_rimLift", mat.rimLift);
    m_program.setUniformValue("u_rimLightingMix", mat.rimLightingMix);
    m_program.setUniformValue("u_alphaMode", alphaModeIndex(mat.alphaMode));
    m_program.setUniformValue("u_alphaCutoff", mat.alphaCutoff);
    m_program.setUniformValue("u_indirect", mat.indirectLight);
    m_program.setUniformValue("u_outline", outline);
    m_program.setUniformValue("u_outlineMode", mat.outlineMode == OutlineMode::Screen ? 2 : 1);
    m_program.setUniformValue("u_outlineWidth", mat.outlineWidth);
    m_program.setUniformValue("u_outlineColor", mat.outlineColor);
    m_program.setUniformValue("u_outlineLightingMix", mat.outlineLightingMix);
    bindTexture(OutlineWidthUnit, "u_outlineWidthTex", "u_hasOutlineWidthTex", "u_outlineWidthST", mat.outlineWidthTexture, false);

    // Fixed-function state
    const CullMode cull = outline ? CullMode::Front : mat.cull;
    if (cull == CullMode::Off) {
        glDisable(GL_CULL_FACE);
    } else {
        glEnable(GL_CULL_FACE);
        glCullFace(cull == CullMode::Front ? GL_FRONT : GL_BACK);
    }
    const bool blend = mat.alphaMode == gltf::AlphaMode::Blend && !outline;
    if (blend) {
        glEnable(GL_BLEND);
        glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
    } else {
        glDisable(GL_BLEND);
    }
    glDepthMask(blend ? (mat.zWrite ? GL_TRUE : GL_FALSE) : GL_TRUE);

    item.gpu->vao->bind();
    glDrawElements(GL_TRIANGLES, item.gpu->indexCount, GL_UNSIGNED_INT, nullptr);
    item.gpu->vao->release();
}

void AvatarRenderer::render(const RenderCamera &camera)
{
    if (!m_initialized || !m_avatar)
        return;
    const gltf::Model &model = m_avatar->model();
    for (auto &gpu : m_primitives)
        updateMorphs(*gpu, model.meshes[static_cast<size_t>(gpu->mesh)].primitives[static_cast<size_t>(gpu->primitive)],
                     m_avatar->morphWeights(gpu->mesh));

    glEnable(GL_DEPTH_TEST);
    glDepthFunc(GL_LEQUAL);
    m_program.bind();
    m_program.setUniformValue("u_viewProj", camera.projection * camera.view);
    m_program.setUniformValue("u_view", camera.view);
    m_program.setUniformValue("u_cameraPos", camera.position);
    m_program.setUniformValue("u_lightDir", kLightDir);
    m_program.setUniformValue("u_lightColor", kLightColor);
    m_program.setUniformValue("u_ambient", kAmbient);
    m_program.setUniformValue("u_aspect", static_cast<float>(camera.viewport.width()) / std::max(1, camera.viewport.height()));
    glBindBufferBase(GL_UNIFORM_BUFFER, 0, m_jointUbo);
    m_uploadedSkin = -2;

    for (const DrawItem &item : m_opaque)
        draw(item, camera, Pass::Surface);
    for (const DrawItem &item : m_opaque)
        draw(item, camera, Pass::Outline);
    for (const DrawItem &item : m_blend)
        draw(item, camera, Pass::Outline);
    for (const DrawItem &item : m_blend)
        draw(item, camera, Pass::Surface);

    m_program.release();
    glDisable(GL_BLEND);
    glDisable(GL_CULL_FACE);
    glDepthMask(GL_TRUE);
}
