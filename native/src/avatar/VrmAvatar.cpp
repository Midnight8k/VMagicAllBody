#include "avatar/VrmAvatar.h"

#include "avatar/SpringBones.h"

#include <QCoreApplication>
#include <QJsonArray>
#include <QMatrix3x3>

#include <algorithm>
#include <cmath>
#include <map>
#include <utility>

namespace {

constexpr float kHeadTopAboveHeadBone = 0.18f; // metres from the head joint to the top of the head
constexpr float kFullMorphWeight = 1.0f;
constexpr float kBinaryThreshold = 0.5f;
constexpr float kVrm0WeightScale = 0.01f;   // VRM 0.x bind weights are 0..100
constexpr float kVrm0OutlineScale = 0.01f;  // VRM 0.x outline width is in centimetres / percent
constexpr float kPlainMaterialShade = 0.6f; // plain glTF materials: shade = 60% of the lit colour
// MToon 1.0 giEqualizationFactor (0..1) mapped to how much flat ambient light the surface receives.
constexpr float kGiEqualizationToIndirect = 0.9f;

QQuaternion rotationOf(const QMatrix4x4 &m)
{
    QMatrix3x3 r;
    for (int c = 0; c < 3; ++c) {
        const QVector3D axis = m.column(c).toVector3D().normalized();
        r(0, c) = axis.x();
        r(1, c) = axis.y();
        r(2, c) = axis.z();
    }
    return QQuaternion::fromRotationMatrix(r).normalized();
}

float srgbToLinear(float c)
{
    return c <= 0.04045f ? c / 12.92f : std::pow((c + 0.055f) / 1.055f, 2.4f);
}

QVector4D colour(const QJsonValue &v, bool fromSrgb, const QVector4D &fallback)
{
    const QJsonArray a = v.toArray();
    if (a.size() < 3)
        return fallback;
    QVector4D c(static_cast<float>(a[0].toDouble()), static_cast<float>(a[1].toDouble()), static_cast<float>(a[2].toDouble()),
                a.size() > 3 ? static_cast<float>(a[3].toDouble()) : 1.0f);
    if (fromSrgb)
        c = QVector4D(srgbToLinear(c.x()), srgbToLinear(c.y()), srgbToLinear(c.z()), c.w());
    return c;
}

QString lowerFirst(QString s)
{
    if (!s.isEmpty())
        s[0] = s[0].toLower();
    return s;
}

// Humanoid bone name in the VRM file for one of our (Unity-named) bones.
QString vrmBoneName(Bone bone, VrmVersion version)
{
    QString name = HumanoidRig::unityName(bone);
    if (version == VrmVersion::V1) { // VRM 1.0 renamed the thumb chain
        name.replace(QLatin1String("ThumbProximal"), QLatin1String("ThumbMetacarpal"));
        name.replace(QLatin1String("ThumbIntermediate"), QLatin1String("ThumbProximal"));
    }
    return lowerFirst(name);
}

} // namespace

// ----------------------------------------------------------------- NodePose
QMatrix4x4 NodePose::local(int node) const
{
    const auto i = static_cast<size_t>(node);
    QMatrix4x4 m;
    m.translate(translation[i]);
    m.rotate(rotation[i]);
    m.scale(scale[i]);
    return m;
}

void NodePose::updateWorld(const gltf::Model &model)
{
    world.resize(model.nodes.size());
    std::vector<int> stack(model.roots.rbegin(), model.roots.rend());
    std::vector<bool> visited(model.nodes.size(), false);
    while (!stack.empty()) {
        const int n = stack.back();
        stack.pop_back();
        if (n < 0 || n >= static_cast<int>(model.nodes.size()) || visited[static_cast<size_t>(n)])
            continue;
        visited[static_cast<size_t>(n)] = true;
        const int parent = model.nodes[static_cast<size_t>(n)].parent;
        world[static_cast<size_t>(n)] = parent >= 0 ? world[static_cast<size_t>(parent)] * local(n) : local(n);
        const auto &children = model.nodes[static_cast<size_t>(n)].children;
        for (auto it = children.rbegin(); it != children.rend(); ++it)
            stack.push_back(*it);
    }
}

// ----------------------------------------------------------------- VrmAvatar
VrmAvatar::VrmAvatar() = default;
VrmAvatar::~VrmAvatar() = default;

QString VrmAvatar::description() const
{
    const QString title = m_title.isEmpty() ? QCoreApplication::translate("VrmAvatar", "Untitled avatar") : m_title;
    const QString version = m_version == VrmVersion::V0 ? QStringLiteral("VRM 0.x") : QStringLiteral("VRM 1.0");
    return m_author.isEmpty() ? QStringLiteral("%1 (%2)").arg(title, version)
                              : QCoreApplication::translate("VrmAvatar", "%1 by %2 (%3)").arg(title, m_author, version);
}

std::unique_ptr<VrmAvatar> VrmAvatar::load(const QString &path, QString *error)
{
    std::unique_ptr<VrmAvatar> avatar(new VrmAvatar);
    if (!avatar->m_model.load(path, error) || !avatar->parseVrm(error))
        return nullptr;
    return avatar;
}

bool VrmAvatar::parseVrm(QString *error)
{
    const QJsonObject ext = m_model.json[QStringLiteral("extensions")].toObject();
    QJsonObject vrm;
    if (ext.contains(QStringLiteral("VRMC_vrm"))) {
        m_version = VrmVersion::V1;
        vrm = ext[QStringLiteral("VRMC_vrm")].toObject();
    } else if (ext.contains(QStringLiteral("VRM"))) {
        m_version = VrmVersion::V0;
        vrm = ext[QStringLiteral("VRM")].toObject();
    } else {
        if (error)
            *error = QCoreApplication::translate("VrmAvatar", "this glTF file has no VRM extension");
        return false;
    }
    for (const gltf::Skin &skin : m_model.skins) {
        if (skin.joints.size() > static_cast<size_t>(kMaxJointsPerSkin)) {
            if (error)
                *error = QCoreApplication::translate("VrmAvatar", "a skin uses %1 joints; at most %2 are supported").arg(skin.joints.size()).arg(kMaxJointsPerSkin);
            return false;
        }
    }

    // Rest pose
    const size_t n = m_model.nodes.size();
    m_rest.translation.resize(n);
    m_rest.rotation.resize(n);
    m_rest.scale.resize(n);
    for (size_t i = 0; i < n; ++i) {
        m_rest.translation[i] = m_model.nodes[i].translation;
        m_rest.rotation[i] = m_model.nodes[i].rotation;
        m_rest.scale[i] = m_model.nodes[i].scale;
    }
    m_rest.updateWorld(m_model);
    m_pose = m_rest;

    // Meta
    const QJsonObject meta = vrm[QStringLiteral("meta")].toObject();
    if (m_version == VrmVersion::V0) {
        m_title = meta[QStringLiteral("title")].toString();
        m_author = meta[QStringLiteral("author")].toString();
    } else {
        m_title = meta[QStringLiteral("name")].toString();
        m_author = meta[QStringLiteral("authors")].toArray().first().toString();
    }

    // Humanoid
    std::map<QString, int> nodeByBone;
    const QJsonObject humanoid = vrm[QStringLiteral("humanoid")].toObject();
    if (m_version == VrmVersion::V0) {
        for (const QJsonValue &v : humanoid[QStringLiteral("humanBones")].toArray())
            nodeByBone[v.toObject()[QStringLiteral("bone")].toString()] = v.toObject()[QStringLiteral("node")].toInt(-1);
    } else {
        const QJsonObject bones = humanoid[QStringLiteral("humanBones")].toObject();
        for (auto it = bones.begin(); it != bones.end(); ++it)
            nodeByBone[it.key()] = it.value().toObject()[QStringLiteral("node")].toInt(-1);
    }
    for (int i = 0; i < kBoneCount; ++i) {
        const auto it = nodeByBone.find(vrmBoneName(static_cast<Bone>(i), m_version));
        if (it == nodeByBone.end() || it->second < 0 || it->second >= static_cast<int>(n))
            continue;
        HumanBone &hb = m_human[static_cast<size_t>(i)];
        hb.node = it->second;
        hb.restLocal = m_rest.rotation[static_cast<size_t>(hb.node)];
        const int parent = m_model.nodes[static_cast<size_t>(hb.node)].parent;
        hb.parentWorldRest = parent >= 0 ? rotationOf(m_rest.world[static_cast<size_t>(parent)]) : QQuaternion();
    }
    // Eye bones are optional humanoid bones, outside the normalized rig.
    for (int side = 0; side < 2; ++side) {
        const auto it = nodeByBone.find(side == 0 ? QStringLiteral("leftEye") : QStringLiteral("rightEye"));
        if (it == nodeByBone.end() || it->second < 0 || it->second >= static_cast<int>(n))
            continue;
        HumanBone &eye = m_eyes[static_cast<size_t>(side)];
        eye.node = it->second;
        eye.restLocal = m_rest.rotation[static_cast<size_t>(eye.node)];
        const int parent = m_model.nodes[static_cast<size_t>(eye.node)].parent;
        eye.parentWorldRest = parent >= 0 ? rotationOf(m_rest.world[static_cast<size_t>(parent)]) : QQuaternion();
    }
    const HumanBone &hips = m_human[static_cast<size_t>(boneIndex(Bone::Hips))];
    if (hips.node < 0) {
        if (error)
            *error = QCoreApplication::translate("VrmAvatar", "the VRM has no hips bone");
        return false;
    }

    const HumanoidRig rig;
    m_rigRestHips = rig.hipsPosition();
    const int hipsParent = m_model.nodes[static_cast<size_t>(hips.node)].parent;
    m_hipsParentRestInverse = hipsParent >= 0 ? m_rest.world[static_cast<size_t>(hipsParent)].inverted() : QMatrix4x4();
    const float modelHipsY = m_rest.world[static_cast<size_t>(hips.node)].column(3).y();
    m_hipsScale = modelHipsY > 0.1f ? modelHipsY / m_rigRestHips.y() : 1.0f;
    m_hipsNode = hips.node;
    m_restHipsHeight = modelHipsY;
    const HumanBone &head = m_human[static_cast<size_t>(boneIndex(Bone::Head))];
    if (head.node >= 0)
        m_height = m_rest.world[static_cast<size_t>(head.node)].column(3).y() + kHeadTopAboveHeadBone;

    if (m_version == VrmVersion::V0)
        m_root.rotate(180.0f, 0.0f, 1.0f, 0.0f); // VRM 0.x faces -Z

    parseMaterials(vrm);
    parseExpressions(vrm);
    parseBrows(vrm);
    splitHappy();
    parseLookAt(vrm);

    m_morphWeights.resize(m_model.meshes.size());
    for (size_t i = 0; i < m_model.meshes.size(); ++i) {
        size_t targets = 0;
        for (const auto &p : m_model.meshes[i].primitives)
            targets = std::max(targets, p.targets.size());
        m_morphWeights[i].assign(targets, 0.0f);
    }

    parseConstraints();
    m_springs = std::make_unique<SpringBones>();
    if (m_version == VrmVersion::V0)
        m_springs->build(m_model, vrm, true, m_rest);
    else
        m_springs->build(m_model, ext[QStringLiteral("VRMC_springBone")].toObject(), false, m_rest);

    m_world.resize(n);
    for (size_t i = 0; i < n; ++i)
        m_world[i] = m_root * m_rest.world[i];
    return true;
}

void VrmAvatar::parseConstraints()
{
    const QJsonArray nodes = m_model.json[QStringLiteral("nodes")].toArray();
    const int count = static_cast<int>(m_model.nodes.size());
    auto axisFromName = [](const QString &name) -> QVector3D {
        const float sign = name.startsWith(QLatin1String("Negative")) ? -1.0f : 1.0f;
        if (name.endsWith(QLatin1Char('Y')))
            return {0.0f, sign, 0.0f};
        if (name.endsWith(QLatin1Char('Z')))
            return {0.0f, 0.0f, sign};
        return {sign, 0.0f, 0.0f};
    };
    for (int i = 0; i < nodes.size() && i < count; ++i) {
        const QJsonObject c = nodes[i].toObject()[QStringLiteral("extensions")].toObject()[QStringLiteral("VRMC_node_constraint")]
                                  .toObject()[QStringLiteral("constraint")].toObject();
        if (c.isEmpty())
            continue;
        NodeConstraint nc;
        nc.destination = i;
        QJsonObject body;
        if (c.contains(QStringLiteral("roll"))) {
            nc.type = NodeConstraint::Type::Roll;
            body = c[QStringLiteral("roll")].toObject();
            nc.axis = axisFromName(body[QStringLiteral("rollAxis")].toString());
        } else if (c.contains(QStringLiteral("aim"))) {
            nc.type = NodeConstraint::Type::Aim;
            body = c[QStringLiteral("aim")].toObject();
            nc.axis = axisFromName(body[QStringLiteral("aimAxis")].toString());
        } else if (c.contains(QStringLiteral("rotation"))) {
            nc.type = NodeConstraint::Type::Rotation;
            body = c[QStringLiteral("rotation")].toObject();
        } else {
            continue;
        }
        nc.source = body[QStringLiteral("source")].toInt(-1);
        nc.weight = static_cast<float>(body[QStringLiteral("weight")].toDouble(1.0));
        if (nc.source >= 0 && nc.source < count && nc.source != i)
            m_constraints.push_back(nc);
    }
}

void VrmAvatar::applyConstraints()
{
    // VRMC_node_constraint 1.0 formulas. Roll/rotation only read local rotations; world matrices are
    // refreshed lazily before an aim constraint and once at the end.
    bool worldDirty = false;
    for (const NodeConstraint &c : m_constraints) {
        const auto dst = static_cast<size_t>(c.destination);
        const auto src = static_cast<size_t>(c.source);
        const QQuaternion dstRest = m_rest.rotation[dst];
        QQuaternion target = dstRest;
        switch (c.type) {
        case NodeConstraint::Type::Rotation: {
            const QQuaternion delta = m_rest.rotation[src].inverted() * m_pose.rotation[src];
            target = dstRest * delta;
            break;
        }
        case NodeConstraint::Type::Roll: {
            const QQuaternion srcRest = m_rest.rotation[src];
            const QQuaternion delta = srcRest.inverted() * m_pose.rotation[src];
            const QQuaternion deltaInParent = srcRest * delta * srcRest.inverted();
            const QQuaternion deltaInDst = dstRest.inverted() * deltaInParent * dstRest;
            const QVector3D to = deltaInDst.rotatedVector(c.axis);
            const QQuaternion swing = QQuaternion::rotationTo(c.axis, to);
            target = dstRest * swing.inverted() * deltaInDst; // keep only the twist about the roll axis
            break;
        }
        case NodeConstraint::Type::Aim: {
            // Aim reads world positions, so earlier constraints must be reflected in them first.
            if (worldDirty) {
                m_pose.updateWorld(m_model);
                worldDirty = false;
            }
            const int parent = m_model.nodes[dst].parent;
            const QQuaternion parentWorld = parent >= 0 ? rotationOf(m_pose.world[static_cast<size_t>(parent)]) : QQuaternion();
            const QVector3D from = (parentWorld * dstRest).rotatedVector(c.axis);
            const QVector3D to = (m_pose.world[src].column(3) - m_pose.world[dst].column(3)).toVector3D();
            if (to.lengthSquared() < 1.0e-12f)
                continue;
            const QQuaternion fromTo = QQuaternion::rotationTo(from, to.normalized());
            target = parentWorld.inverted() * fromTo * parentWorld * dstRest;
            break;
        }
        }
        m_pose.rotation[dst] = QQuaternion::slerp(dstRest, target, std::clamp(c.weight, 0.0f, 1.0f));
        worldDirty = true;
    }
    if (worldDirty)
        m_pose.updateWorld(m_model);
}

void VrmAvatar::parseMaterials(const QJsonObject &vrm)
{
    // VRM 0.x keeps MToon parameters in materialProperties, matched to glTF materials by name.
    std::map<QString, QJsonObject> v0Props;
    if (m_version == VrmVersion::V0) {
        for (const QJsonValue &v : vrm[QStringLiteral("materialProperties")].toArray())
            v0Props[v.toObject()[QStringLiteral("name")].toString()] = v.toObject();
    }
    const int textureCount = static_cast<int>(m_model.textures.size());
    auto validTex = [textureCount](gltf::TextureRef r) {
        if (r.texture >= textureCount)
            r.texture = -1;
        return r;
    };

    for (const gltf::Material &g : m_model.materials) {
        MToonMaterial m;
        m.litColor = g.baseColor;
        m.litTexture = g.baseColorTexture;
        m.emissive = g.emissive;
        m.emissiveTexture = g.emissiveTexture;
        m.alphaMode = g.alphaMode;
        m.alphaCutoff = g.alphaCutoff;
        m.cull = g.doubleSided ? CullMode::Off : CullMode::Back;
        m.zWrite = g.alphaMode != gltf::AlphaMode::Blend;
        m.shading = g.extensions.contains(QStringLiteral("KHR_materials_unlit")) ? ShadingModel::Unlit : ShadingModel::MToon1;
        m.shadeColor = m.litColor.toVector3D() * kPlainMaterialShade;

        if (m_version == VrmVersion::V0) {
            const auto it = v0Props.find(g.name);
            if (it != v0Props.end()) {
                const QJsonObject p = it->second;
                const QString shader = p[QStringLiteral("shader")].toString();
                const QJsonObject fl = p[QStringLiteral("floatProperties")].toObject();
                const QJsonObject vec = p[QStringLiteral("vectorProperties")].toObject();
                const QJsonObject tex = p[QStringLiteral("textureProperties")].toObject();
                auto f = [&fl](const char *k, double d) { return static_cast<float>(fl[QLatin1String(k)].toDouble(d)); };
                auto texRef = [&](const char *k, const char *stKey) {
                    gltf::TextureRef r;
                    r.texture = tex[QLatin1String(k)].toInt(-1);
                    const QJsonArray st = vec[QLatin1String(stKey)].toArray();
                    if (st.size() == 4) {
                        r.offset = QVector2D(static_cast<float>(st[0].toDouble()), static_cast<float>(st[1].toDouble()));
                        r.scale = QVector2D(static_cast<float>(st[2].toDouble()), static_cast<float>(st[3].toDouble()));
                    }
                    return validTex(r);
                };
                m.renderQueue = p[QStringLiteral("renderQueue")].toInt(0);
                if (shader == QLatin1String("VRM/MToon")) {
                    m.shading = ShadingModel::MToon0;
                    m.litColor = colour(vec[QStringLiteral("_Color")], true, {1, 1, 1, 1});
                    m.litTexture = texRef("_MainTex", "_MainTex");
                    m.shadeColor = colour(vec[QStringLiteral("_ShadeColor")], true, {0.97f, 0.81f, 0.86f, 1}).toVector3D();
                    m.shadeTexture = texRef("_ShadeTexture", "_MainTex");
                    m.shadingShift = f("_ShadeShift", 0.0);
                    m.shadingToony = f("_ShadeToony", 0.9);
                    m.emissive = colour(vec[QStringLiteral("_EmissionColor")], true, {0, 0, 0, 1}).toVector3D();
                    m.emissiveTexture = texRef("_EmissionMap", "_MainTex");
                    m.rimColor = colour(vec[QStringLiteral("_RimColor")], true, {0, 0, 0, 1}).toVector3D();
                    m.rimFresnelPower = f("_RimFresnelPower", 1.0);
                    m.rimLift = f("_RimLift", 0.0);
                    m.rimLightingMix = f("_RimLightingMix", 0.0);
                    const int outlineMode = static_cast<int>(f("_OutlineWidthMode", 0.0));
                    m.outlineMode = outlineMode == 1 ? OutlineMode::World : outlineMode == 2 ? OutlineMode::Screen : OutlineMode::None;
                    m.outlineWidth = f("_OutlineWidth", 0.0) * kVrm0OutlineScale;
                    m.outlineWidthTexture = texRef("_OutlineWidthTexture", "_MainTex");
                    m.outlineColor = colour(vec[QStringLiteral("_OutlineColor")], true, {0, 0, 0, 1}).toVector3D();
                    m.outlineLightingMix = f("_OutlineColorMode", 0.0) > 0.5f ? f("_OutlineLightingMix", 1.0) : 0.0f;
                    m.indirectLight = f("_IndirectLightIntensity", 0.1);
                    const int blend = static_cast<int>(f("_BlendMode", 0.0));
                    m.alphaMode = blend == 1 ? gltf::AlphaMode::Mask : blend >= 2 ? gltf::AlphaMode::Blend : gltf::AlphaMode::Opaque;
                    m.alphaCutoff = f("_Cutoff", 0.5);
                    m.zWrite = blend != 2;
                    const int cull = static_cast<int>(f("_CullMode", 2.0));
                    m.cull = cull == 0 ? CullMode::Off : cull == 1 ? CullMode::Front : CullMode::Back;
                } else if (shader.startsWith(QLatin1String("VRM/Unlit"))) {
                    m.shading = ShadingModel::Unlit;
                    m.litColor = colour(vec[QStringLiteral("_Color")], true, {1, 1, 1, 1});
                    m.litTexture = texRef("_MainTex", "_MainTex");
                    if (shader.contains(QLatin1String("Cutout")))
                        m.alphaMode = gltf::AlphaMode::Mask;
                    else if (shader.contains(QLatin1String("Transparent")))
                        m.alphaMode = gltf::AlphaMode::Blend;
                }
            }
        } else if (g.extensions.contains(QStringLiteral("VRMC_materials_mtoon"))) {
            const QJsonObject t = g.extensions[QStringLiteral("VRMC_materials_mtoon")].toObject();
            auto f = [&t](const char *k, double d) { return static_cast<float>(t[QLatin1String(k)].toDouble(d)); };
            m.shading = ShadingModel::MToon1;
            m.shadeColor = colour(t[QStringLiteral("shadeColorFactor")], false, {0, 0, 0, 1}).toVector3D();
            m.shadeTexture = validTex(gltf::parseTextureRef(t[QStringLiteral("shadeMultiplyTexture")].toObject()));
            m.shadingShift = f("shadingShiftFactor", 0.0);
            m.shadingToony = f("shadingToonyFactor", 0.9);
            m.rimColor = colour(t[QStringLiteral("parametricRimColorFactor")], false, {0, 0, 0, 1}).toVector3D();
            m.rimFresnelPower = f("parametricRimFresnelPowerFactor", 5.0);
            m.rimLift = f("parametricRimLiftFactor", 0.0);
            m.rimLightingMix = f("rimLightingMixFactor", 1.0);
            const QString mode = t[QStringLiteral("outlineWidthMode")].toString();
            m.outlineMode = mode == QLatin1String("worldCoordinates")    ? OutlineMode::World
                            : mode == QLatin1String("screenCoordinates") ? OutlineMode::Screen
                                                                         : OutlineMode::None;
            m.outlineWidth = f("outlineWidthFactor", 0.0);
            m.outlineWidthTexture = validTex(gltf::parseTextureRef(t[QStringLiteral("outlineWidthMultiplyTexture")].toObject()));
            m.outlineColor = colour(t[QStringLiteral("outlineColorFactor")], false, {0, 0, 0, 1}).toVector3D();
            m.outlineLightingMix = f("outlineLightingMixFactor", 1.0);
            m.renderQueue = t[QStringLiteral("renderQueueOffsetNumber")].toInt(0);
            if (g.alphaMode == gltf::AlphaMode::Blend)
                m.zWrite = t[QStringLiteral("transparentWithZWrite")].toBool(false);
            m.indirectLight = 1.0f - f("giEqualizationFactor", 0.9) * kGiEqualizationToIndirect;
        }
        m.litTexture = validTex(m.litTexture);
        m.emissiveTexture = validTex(m.emissiveTexture);
        m_materials.push_back(m);
    }
}

void VrmAvatar::parseExpressions(const QJsonObject &vrm)
{
    auto addBind = [this](Expression &e, int mesh, int morph, float weight) {
        if (mesh < 0 || mesh >= static_cast<int>(m_model.meshes.size()) || morph < 0)
            return;
        bool exists = false;
        for (const auto &p : m_model.meshes[static_cast<size_t>(mesh)].primitives)
            exists = exists || morph < static_cast<int>(p.targets.size());
        if (exists)
            e.binds.push_back({mesh, morph, weight});
    };
    Expression blink;
    if (m_version == VrmVersion::V0) {
        const std::map<QString, int> slotByName = {{QStringLiteral("blink_l"), BlinkLeft}, {QStringLiteral("blink_r"), BlinkRight},
                                              {QStringLiteral("a"), Aa}, {QStringLiteral("i"), Ih},
                                              {QStringLiteral("u"), Ou}, {QStringLiteral("e"), Ee},
                                              {QStringLiteral("o"), Oh}, {QStringLiteral("joy"), Happy},
                                              {QStringLiteral("sorrow"), Sad},
                                              {QStringLiteral("lookleft"), LookLeft}, {QStringLiteral("lookright"), LookRight},
                                              {QStringLiteral("lookup"), LookUp}, {QStringLiteral("lookdown"), LookDown}};
        for (const QJsonValue &gv : vrm[QStringLiteral("blendShapeMaster")].toObject()[QStringLiteral("blendShapeGroups")].toArray()) {
            const QJsonObject g = gv.toObject();
            const QString preset = g[QStringLiteral("presetName")].toString();
            Expression *target = preset == QLatin1String("blink") ? &blink : nullptr;
            if (const auto it = slotByName.find(preset); it != slotByName.end())
                target = &m_expressions[static_cast<size_t>(it->second)];
            if (!target)
                continue;
            target->binary = g[QStringLiteral("isBinary")].toBool(false);
            for (const QJsonValue &bv : g[QStringLiteral("binds")].toArray()) {
                const QJsonObject b = bv.toObject();
                addBind(*target, b[QStringLiteral("mesh")].toInt(-1), b[QStringLiteral("index")].toInt(-1),
                        static_cast<float>(b[QStringLiteral("weight")].toDouble(100.0)) * kVrm0WeightScale);
            }
        }
    } else {
        const std::map<QString, int> slotByName = {{QStringLiteral("blinkLeft"), BlinkLeft}, {QStringLiteral("blinkRight"), BlinkRight},
                                              {QStringLiteral("aa"), Aa}, {QStringLiteral("ih"), Ih},
                                              {QStringLiteral("ou"), Ou}, {QStringLiteral("ee"), Ee},
                                              {QStringLiteral("oh"), Oh}, {QStringLiteral("happy"), Happy},
                                              {QStringLiteral("sad"), Sad},
                                              {QStringLiteral("lookLeft"), LookLeft}, {QStringLiteral("lookRight"), LookRight},
                                              {QStringLiteral("lookUp"), LookUp}, {QStringLiteral("lookDown"), LookDown}};
        const QJsonObject preset = vrm[QStringLiteral("expressions")].toObject()[QStringLiteral("preset")].toObject();
        for (auto it = preset.begin(); it != preset.end(); ++it) {
            Expression *target = it.key() == QLatin1String("blink") ? &blink : nullptr;
            if (const auto s = slotByName.find(it.key()); s != slotByName.end())
                target = &m_expressions[static_cast<size_t>(s->second)];
            if (!target)
                continue;
            const QJsonObject e = it.value().toObject();
            target->binary = e[QStringLiteral("isBinary")].toBool(false);
            for (const QJsonValue &bv : e[QStringLiteral("morphTargetBinds")].toArray()) {
                const QJsonObject b = bv.toObject();
                const int node = b[QStringLiteral("node")].toInt(-1);
                if (node < 0 || node >= static_cast<int>(m_model.nodes.size()))
                    continue;
                addBind(*target, m_model.nodes[static_cast<size_t>(node)].mesh, b[QStringLiteral("index")].toInt(-1),
                        static_cast<float>(b[QStringLiteral("weight")].toDouble(1.0)));
            }
        }
    }
    // Models with only a combined blink: drive it from both eyes.
    m_combinedBlink = m_expressions[BlinkLeft].binds.empty() && m_expressions[BlinkRight].binds.empty();
    for (int slot : {BlinkLeft, BlinkRight}) {
        if (m_expressions[static_cast<size_t>(slot)].binds.empty())
            m_expressions[static_cast<size_t>(slot)] = blink;
    }
}

void VrmAvatar::parseBrows(const QJsonObject &vrm)
{
    auto addBind = [this](Expression &e, int mesh, int morph, float weight) {
        if (mesh < 0 || mesh >= static_cast<int>(m_model.meshes.size()) || morph < 0)
            return;
        for (const auto &p : m_model.meshes[static_cast<size_t>(mesh)].primitives) {
            if (morph < static_cast<int>(p.targets.size())) {
                e.binds.push_back({mesh, morph, weight});
                return;
            }
        }
    };
    // Perfect Sync: ARKit names as custom expressions ("BrowDownLeft", "browDown_L", ...).
    const std::map<QString, int> slotByName = {
        {QStringLiteral("browouterupleft"), BrowUpLeft}, {QStringLiteral("browouterupl"), BrowUpLeft},
        {QStringLiteral("browouterupright"), BrowUpRight}, {QStringLiteral("browouterupr"), BrowUpRight},
        {QStringLiteral("browdownleft"), BrowDownLeft}, {QStringLiteral("browdownl"), BrowDownLeft},
        {QStringLiteral("browdownright"), BrowDownRight}, {QStringLiteral("browdownr"), BrowDownRight},
        {QStringLiteral("browinnerup"), BrowInnerUp}};
    auto slotFor = [&](QString name) -> Expression * {
        name = name.toLower().remove(QLatin1Char('_')).remove(QLatin1Char(' '));
        const auto it = slotByName.find(name);
        if (it == slotByName.end())
            return nullptr;
        Expression *e = &m_expressions[static_cast<size_t>(it->second)];
        return e->binds.empty() ? e : nullptr; // first expression with that name wins
    };
    if (m_version == VrmVersion::V0) {
        for (const QJsonValue &gv : vrm[QStringLiteral("blendShapeMaster")].toObject()[QStringLiteral("blendShapeGroups")].toArray()) {
            const QJsonObject g = gv.toObject();
            Expression *target = slotFor(g[QStringLiteral("name")].toString());
            if (!target)
                continue;
            target->binary = g[QStringLiteral("isBinary")].toBool(false);
            for (const QJsonValue &bv : g[QStringLiteral("binds")].toArray()) {
                const QJsonObject b = bv.toObject();
                addBind(*target, b[QStringLiteral("mesh")].toInt(-1), b[QStringLiteral("index")].toInt(-1),
                        static_cast<float>(b[QStringLiteral("weight")].toDouble(100.0)) * kVrm0WeightScale);
            }
        }
    } else {
        const QJsonObject custom = vrm[QStringLiteral("expressions")].toObject()[QStringLiteral("custom")].toObject();
        for (auto it = custom.begin(); it != custom.end(); ++it) {
            Expression *target = slotFor(it.key());
            if (!target)
                continue;
            const QJsonObject e = it.value().toObject();
            target->binary = e[QStringLiteral("isBinary")].toBool(false);
            for (const QJsonValue &bv : e[QStringLiteral("morphTargetBinds")].toArray()) {
                const QJsonObject b = bv.toObject();
                const int node = b[QStringLiteral("node")].toInt(-1);
                if (node < 0 || node >= static_cast<int>(m_model.nodes.size()))
                    continue;
                addBind(*target, m_model.nodes[static_cast<size_t>(node)].mesh, b[QStringLiteral("index")].toInt(-1),
                        static_cast<float>(b[QStringLiteral("weight")].toDouble(1.0)));
            }
        }
    }
    for (int slot = BrowUpLeft; slot <= BrowInnerUp; ++slot) {
        if (!m_expressions[static_cast<size_t>(slot)].binds.empty())
            return;
    }
    // VRoid: eyebrow morph targets on the face mesh, named in the glTF mesh's extras.targetNames
    // ("Fcl_BRW_Surprised" raises both eyebrows, "Fcl_BRW_Angry" lowers and frowns; VRM 1.0 exports may
    // prefix them, e.g. "Face_Blendshape.Fcl_BRW_Angry").
    for (int mesh = 0; mesh < static_cast<int>(m_model.meshes.size()); ++mesh) {
        const QStringList names = morphNames(mesh);
        for (int k = 0; k < names.size(); ++k) {
            const QString &name = names[k];
            if (name.endsWith(QLatin1String("Fcl_BRW_Surprised"), Qt::CaseInsensitive))
                addBind(m_expressions[BrowUp], mesh, k, kFullMorphWeight);
            else if (name.endsWith(QLatin1String("Fcl_BRW_Angry"), Qt::CaseInsensitive))
                addBind(m_expressions[BrowDown], mesh, k, kFullMorphWeight);
        }
    }
}

QStringList VrmAvatar::morphNames(int mesh) const
{
    const QJsonObject m = m_model.json[QStringLiteral("meshes")].toArray().at(mesh).toObject();
    QJsonArray names = m[QStringLiteral("extras")].toObject()[QStringLiteral("targetNames")].toArray();
    if (names.isEmpty()) // some exporters put them on the primitives
        names = m[QStringLiteral("primitives")].toArray().at(0).toObject()[QStringLiteral("extras")].toObject()[QStringLiteral("targetNames")].toArray();
    QStringList result;
    result.reserve(names.size());
    for (const QJsonValue &name : std::as_const(names))
        result << name.toString();
    return result;
}

void VrmAvatar::splitHappy()
{
    // Fcl_ALL_Joy is exactly Fcl_BRW_Joy + Fcl_EYE_Joy + Fcl_MTH_Joy.
    const QLatin1String whole("Fcl_ALL_Joy");
    std::vector<ExpressionBind> face, eyes;
    for (const ExpressionBind &b : m_expressions[Happy].binds) {
        const QStringList names = morphNames(b.mesh);
        const QString name = names.value(b.morph);
        if (!name.endsWith(whole, Qt::CaseInsensitive)) {
            face.push_back(b);
            continue;
        }
        const QString prefix = name.chopped(whole.size());
        auto part = [&](QLatin1String suffix) { return static_cast<int>(names.indexOf(prefix + suffix, 0, Qt::CaseInsensitive)); };
        const int brows = part(QLatin1String("Fcl_BRW_Joy"));
        const int lids = part(QLatin1String("Fcl_EYE_Joy"));
        const int mouth = part(QLatin1String("Fcl_MTH_Joy"));
        const auto &primitives = m_model.meshes[static_cast<size_t>(b.mesh)].primitives;
        const bool usable = brows >= 0 && lids >= 0 && mouth >= 0 && std::ranges::any_of(primitives, [&](const auto &p) {
            return std::max({brows, lids, mouth}) < static_cast<int>(p.targets.size());
        });
        if (!usable) { // parts removed on export: the happy face stays as it is
            face.push_back(b);
            continue;
        }
        face.push_back({b.mesh, brows, b.weight});
        face.push_back({b.mesh, mouth, b.weight});
        eyes.push_back({b.mesh, lids, b.weight});
    }
    m_expressions[Happy].binds = std::move(face);
    m_expressions[HappyEyes].binds = std::move(eyes);
}

QString VrmAvatar::browDescription() const
{
    for (int slot = BrowUpLeft; slot <= BrowInnerUp; ++slot) {
        if (!m_expressions[static_cast<size_t>(slot)].binds.empty())
            return QStringLiteral("Perfect Sync, each side");
    }
    if (!m_expressions[BrowUp].binds.empty() || !m_expressions[BrowDown].binds.empty())
        return QStringLiteral("VRoid shapes, both sides together");
    return QStringLiteral("none");
}

void VrmAvatar::update(const HumanoidRig &rig, const Expressions &e, float dt)
{
    m_pose.translation = m_rest.translation;
    m_pose.rotation = m_rest.rotation;
    m_pose.scale = m_rest.scale;

    // Normalized local rotation -> raw bone (three-vrm VRMHumanoidRig formula).
    const bool v0 = m_version == VrmVersion::V0;
    for (int i = 0; i < kBoneCount; ++i) {
        const HumanBone &hb = m_human[static_cast<size_t>(i)];
        if (hb.node < 0)
            continue;
        QQuaternion q = rig.localRotation(static_cast<Bone>(i));
        if (v0) // canonical space faces +Z; VRM 0.x model space faces -Z (180 degrees about Y)
            q = QQuaternion(q.scalar(), -q.x(), q.y(), -q.z());
        m_pose.rotation[static_cast<size_t>(hb.node)] = hb.parentWorldRest.inverted() * q * hb.parentWorldRest * hb.restLocal;
    }
    const int hips = m_human[static_cast<size_t>(boneIndex(Bone::Hips))].node;
    QVector3D delta = (rig.hipsPosition() - m_rigRestHips) * m_hipsScale;
    m_hipsShiftY = rig.hipsShift().y() * m_hipsScale;
    if (v0)
        delta = QVector3D(-delta.x(), delta.y(), -delta.z());
    m_pose.translation[static_cast<size_t>(hips)] = m_rest.translation[static_cast<size_t>(hips)] + m_hipsParentRestInverse.mapVector(delta);
    std::array<float, SlotCount> values{};
    // Eyes closed while happy become VRoid's smiling closed eyes; the two shapes share the closing, so the
    // lids never close twice over.
    if (happyKeepsEyesOpen())
        values[HappyEyes] = e.happy * std::min(e.blinkLeft, e.blinkRight);
    values[BlinkLeft] = e.blinkLeft - values[HappyEyes];
    values[BlinkRight] = e.blinkRight - values[HappyEyes];
    if (m_combinedBlink) // both sides hold the same shape and would add up
        values[BlinkLeft] = 0.5f * (values[BlinkLeft] + std::exchange(values[BlinkRight], 0.0f));
    values[Aa] = e.aa;
    values[Ih] = e.ih;
    values[Ou] = e.ou;
    values[Ee] = e.ee;
    values[Oh] = e.oh;
    values[Happy] = e.happy;
    values[Sad] = e.sad;
    values[BrowUpLeft] = e.browUpLeft;
    values[BrowUpRight] = e.browUpRight;
    values[BrowDownLeft] = e.browDownLeft;
    values[BrowDownRight] = e.browDownRight;
    values[BrowInnerUp] = 0.5f * (e.browUpLeft + e.browUpRight);
    // Both-sides shapes follow the eyebrow that moves more (a one-sided raise still shows).
    values[BrowUp] = std::max(e.browUpLeft, e.browUpRight);
    values[BrowDown] = std::max(e.browDownLeft, e.browDownRight);
    applyGaze(e.lookYaw, e.lookPitch, values);

    m_pose.updateWorld(m_model);
    applyConstraints();
    m_springs->update(m_pose, dt);
    m_pose.updateWorld(m_model);
    for (size_t i = 0; i < m_world.size(); ++i)
        m_world[i] = m_root * m_pose.world[i];

    // Expressions -> morph target weights.
    for (size_t mesh = 0; mesh < m_morphWeights.size(); ++mesh) {
        auto &w = m_morphWeights[mesh];
        const auto &defaults = m_model.meshes[mesh].defaultWeights;
        for (size_t k = 0; k < w.size(); ++k)
            w[k] = k < defaults.size() ? defaults[k] : 0.0f;
    }
    for (int slot = 0; slot < SlotCount; ++slot) {
        const Expression &ex = m_expressions[static_cast<size_t>(slot)];
        float v = values[static_cast<size_t>(slot)];
        if (ex.binary)
            v = v > kBinaryThreshold ? kFullMorphWeight : 0.0f;
        if (v <= 0.0f)
            continue;
        for (const ExpressionBind &b : ex.binds) {
            float &w = m_morphWeights[static_cast<size_t>(b.mesh)][static_cast<size_t>(b.morph)];
            w = std::min(kFullMorphWeight, w + v * b.weight);
        }
    }
}

float VrmAvatar::hipsHeight() const
{
    if (m_hipsNode < 0 || static_cast<size_t>(m_hipsNode) >= m_world.size())
        return m_restHipsHeight;
    return m_world[static_cast<size_t>(m_hipsNode)].column(3).y() - m_hipsShiftY;
}

void VrmAvatar::parseLookAt(const QJsonObject &vrm)
{
    // VRM 1.0: VRMC_vrm.lookAt {type, rangeMap*{inputMaxValue, outputScale}}.
    // VRM 0.x: VRM.firstPerson {lookAtTypeName, lookAt*{xRange, yRange}}.
    const bool v0 = m_version == VrmVersion::V0;
    const QJsonObject lookAt = v0 ? vrm[QStringLiteral("firstPerson")].toObject() : vrm[QStringLiteral("lookAt")].toObject();
    const QString type = lookAt[v0 ? QStringLiteral("lookAtTypeName") : QStringLiteral("type")].toString();
    m_lookAtExpressions = type.compare(QLatin1String("expression"), Qt::CaseInsensitive) == 0
                          || type.compare(QLatin1String("BlendShape"), Qt::CaseInsensitive) == 0;
    // Without eye bones, expressions are the only way to move the eyes.
    if (m_eyes[0].node < 0 && m_eyes[1].node < 0)
        m_lookAtExpressions = true;
    const float defaultOutput = m_lookAtExpressions ? 1.0f : 10.0f;
    auto range = [&](const char *v1Key, const char *v0Key) {
        const QJsonObject r = lookAt[QLatin1String(v0 ? v0Key : v1Key)].toObject();
        LookAtRange out;
        out.inputMax = static_cast<float>(r[QLatin1String(v0 ? "xRange" : "inputMaxValue")].toDouble(90.0));
        out.output = static_cast<float>(r[QLatin1String(v0 ? "yRange" : "outputScale")].toDouble(defaultOutput));
        return out;
    };
    m_lookHorizontalInner = range("rangeMapHorizontalInner", "lookAtHorizontalInner");
    m_lookHorizontalOuter = range("rangeMapHorizontalOuter", "lookAtHorizontalOuter");
    m_lookVerticalDown = range("rangeMapVerticalDown", "lookAtVerticalDown");
    m_lookVerticalUp = range("rangeMapVerticalUp", "lookAtVerticalUp");
}

void VrmAvatar::applyGaze(float yaw, float pitch, std::array<float, SlotCount> &values)
{
    if (yaw == 0.0f && pitch == 0.0f)
        return;
    if (m_lookAtExpressions) {
        values[yaw > 0.0f ? LookLeft : LookRight] = std::min(kFullMorphWeight, m_lookHorizontalOuter.map(yaw));
        values[pitch > 0.0f ? LookUp : LookDown] =
            std::min(kFullMorphWeight, (pitch > 0.0f ? m_lookVerticalUp : m_lookVerticalDown).map(pitch));
        return;
    }
    // Bone look-at: looking toward the avatar's left turns the left eye outward and the right eye inward.
    const bool v0 = m_version == VrmVersion::V0;
    const float up = pitch > 0.0f ? m_lookVerticalUp.map(pitch) : -m_lookVerticalDown.map(pitch);
    for (int side = 0; side < 2; ++side) {
        const HumanBone &eye = m_eyes[static_cast<size_t>(side)];
        if (eye.node < 0)
            continue;
        const bool outward = (side == 0) == (yaw > 0.0f);
        const float turn = std::copysign((outward ? m_lookHorizontalOuter : m_lookHorizontalInner).map(yaw), yaw);
        // Normalized local rotation: yaw about +Y (toward +X, the avatar's left), up = about -X.
        QQuaternion q = QQuaternion::fromAxisAndAngle(0.0f, 1.0f, 0.0f, turn) * QQuaternion::fromAxisAndAngle(1.0f, 0.0f, 0.0f, -up);
        if (v0)
            q = QQuaternion(q.scalar(), -q.x(), q.y(), -q.z());
        m_pose.rotation[static_cast<size_t>(eye.node)] = eye.parentWorldRest.inverted() * q * eye.parentWorldRest * eye.restLocal;
    }
}

QString VrmAvatar::lookAtDescription() const
{
    if (!m_lookAtExpressions)
        return QStringLiteral("eye bones");
    for (int slot : {LookLeft, LookRight, LookUp, LookDown}) {
        if (!m_expressions[static_cast<size_t>(slot)].binds.empty())
            return QStringLiteral("look expressions");
    }
    return QStringLiteral("none");
}
