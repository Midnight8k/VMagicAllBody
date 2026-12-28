#pragma once

#include "avatar/GltfModel.h"
#include "solver/AvatarSolver.h"
#include "solver/HumanoidRig.h"

#include <QMatrix4x4>
#include <QString>
#include <QStringList>

#include <algorithm>
#include <array>
#include <cmath>
#include <memory>
#include <vector>

class SpringBones;

// Joint matrices per skin the renderer can hold (one std140 UBO of mat4).
constexpr int kMaxJointsPerSkin = 256;

enum class VrmVersion { V0, V1, };
enum class OutlineMode { None, World, Screen, };
enum class CullMode { Off, Front, Back, };
enum class ShadingModel { MToon0, MToon1, Unlit, };

// Material parameters normalised from VRM 0.x materialProperties or VRMC_materials_mtoon.
// Colours are linear.
struct MToonMaterial
{
    ShadingModel shading = ShadingModel::MToon1;
    QVector4D litColor = {1.0f, 1.0f, 1.0f, 1.0f};
    gltf::TextureRef litTexture;
    QVector3D shadeColor = {0.0f, 0.0f, 0.0f};
    gltf::TextureRef shadeTexture;
    float shadingShift = 0.0f;
    float shadingToony = 0.9f;
    QVector3D emissive = {0.0f, 0.0f, 0.0f};
    gltf::TextureRef emissiveTexture;
    QVector3D rimColor = {0.0f, 0.0f, 0.0f};
    float rimFresnelPower = 5.0f;
    float rimLift = 0.0f;
    float rimLightingMix = 1.0f;
    OutlineMode outlineMode = OutlineMode::None;
    float outlineWidth = 0.0f; // metres (world) or fraction of screen height (screen)
    gltf::TextureRef outlineWidthTexture;
    QVector3D outlineColor = {0.0f, 0.0f, 0.0f};
    float outlineLightingMix = 1.0f;
    gltf::AlphaMode alphaMode = gltf::AlphaMode::Opaque;
    float alphaCutoff = 0.5f;
    CullMode cull = CullMode::Back;
    bool zWrite = true;
    int renderQueue = 0;
    float indirectLight = 0.1f; // how much ambient light reaches the surface
};

// Live node transforms. World matrices are in model space (without the avatar's root transform).
struct NodePose
{
    std::vector<QVector3D> translation;
    std::vector<QQuaternion> rotation;
    std::vector<QVector3D> scale;
    std::vector<QMatrix4x4> world;

    void updateWorld(const gltf::Model &model);
    QMatrix4x4 local(int node) const;
};

class VrmAvatar
{
public:
    ~VrmAvatar();
    // Loads a .vrm (0.x or 1.0). Returns nullptr and sets `error` on failure.
    static std::unique_ptr<VrmAvatar> load(const QString &path, QString *error);

    VrmVersion version() const { return m_version; }
    QString title() const { return m_title; }
    QString author() const { return m_author; }
    // "Title by Author (VRM 0.x)" for display.
    QString description() const;
    const gltf::Model &model() const { return m_model; }
    const std::vector<MToonMaterial> &materials() const { return m_materials; }

    // Places the avatar at the origin facing +Z (VRM 0.x models face -Z and are turned around).
    QMatrix4x4 rootTransform() const { return m_root; }
    float height() const { return m_height; }
    // How the eyes are moved: "eye bones", "look expressions" or "none" (no eye bones or expressions).
    QString lookAtDescription() const;
    // How the eyebrows are moved: "Perfect Sync, each side", "VRoid shapes, both sides together" or
    // "none" (the model has no eyebrow shapes).
    QString browDescription() const;
    // Whether the model has the happy (VRM 0.x "joy") and sad ("sorrow") expressions.
    bool hasHappy() const { return !m_expressions[Happy].binds.empty(); }
    // Whether the happy expression leaves the eyelids to the tracked blinks (see splitHappy()).
    bool happyKeepsEyesOpen() const { return !m_expressions[HappyEyes].binds.empty(); }
    bool hasSad() const { return !m_expressions[Sad].binds.empty(); }
    // Height of the hips joint above the floor in the rest pose, and in the current pose without
    // HumanoidRig::hipsShift(): what the camera is aimed by.
    float restHipsHeight() const { return m_restHipsHeight; }
    float hipsHeight() const;

    // Applies the normalized rig pose and expressions, then simulates spring bones for `dt` seconds.
    void update(const HumanoidRig &rig, const Expressions &expressions, float dt);

    // World matrices including the root transform, valid after update().
    const std::vector<QMatrix4x4> &worldMatrices() const { return m_world; }
    const std::vector<float> &morphWeights(int mesh) const { return m_morphWeights[static_cast<size_t>(mesh)]; }

private:
    VrmAvatar();

    // BrowUpLeft..BrowInnerUp: Perfect Sync (ARKit-named) eyebrow expressions, one side each.
    // HappyEyes: the smiling closed eyes of VRoid's happy face, see splitHappy().
    // BrowUp/BrowDown: VRoid eyebrow morph targets (Fcl_BRW_Surprised/Angry), both sides together; only
    // used when the model has no Perfect Sync eyebrows.
    enum ExpressionSlot : int {
        BlinkLeft, BlinkRight, Aa, Ih, Ou, Ee, Oh, Happy, LookLeft, LookRight, LookUp, LookDown,
        BrowUpLeft, BrowUpRight, BrowDownLeft, BrowDownRight, BrowInnerUp, BrowUp, BrowDown, Sad, HappyEyes,
        SlotCount,
    };
    // VRM look-at range map: gaze angles up to inputMax (degrees) map linearly onto 0..output
    // (eye bone degrees, or expression weight for expression-based look-at).
    struct LookAtRange
    {
        float inputMax = 90.0f;
        float output = 10.0f;
        float map(float degrees) const { return inputMax > 0.0f ? std::min(std::abs(degrees), inputMax) / inputMax * output : 0.0f; }
    };
    struct ExpressionBind { int mesh; int morph; float weight; };
    struct Expression { std::vector<ExpressionBind> binds; bool binary = false; };
    struct HumanBone
    {
        int node = -1;
        QQuaternion restLocal;
        QQuaternion parentWorldRest; // rest world rotation of the raw parent (model space)
    };
    // VRMC_node_constraint (VRM 1.0): twist/aim helper bones driven by another node.
    struct NodeConstraint
    {
        enum class Type { Roll, Aim, Rotation, };
        Type type = Type::Rotation;
        int destination = -1;
        int source = -1;
        QVector3D axis = {1.0f, 0.0f, 0.0f};
        float weight = 1.0f;
    };

    bool parseVrm(QString *error);
    void parseMaterials(const QJsonObject &vrm0);
    void parseExpressions(const QJsonObject &ext);
    void parseBrows(const QJsonObject &vrm);
    // VRoid's happy face (Fcl_ALL_Joy) shuts the eyes. Replaces it with its own eyebrow and mouth parts and
    // moves the eyes to HappyEyes, so that the avatar's eyes close only when the user's do.
    void splitHappy();
    // Morph target names of a mesh (glTF extras.targetNames), empty when the file has none.
    QStringList morphNames(int mesh) const;
    void parseConstraints();
    void parseLookAt(const QJsonObject &vrm);
    void applyGaze(float yaw, float pitch, std::array<float, SlotCount> &values);
    void applyConstraints();

    gltf::Model m_model;
    VrmVersion m_version = VrmVersion::V1;
    QString m_title;
    QString m_author;
    std::vector<MToonMaterial> m_materials;
    std::array<HumanBone, kBoneCount> m_human{};
    std::array<HumanBone, 2> m_eyes{}; // VRM leftEye, rightEye (optional humanoid bones)
    bool m_lookAtExpressions = false;  // look-at drives LookLeft/Right/Up/Down instead of the eye bones
    LookAtRange m_lookHorizontalInner;
    LookAtRange m_lookHorizontalOuter;
    LookAtRange m_lookVerticalDown;
    LookAtRange m_lookVerticalUp;
    std::array<Expression, SlotCount> m_expressions{};
    bool m_combinedBlink = false; // one blink shape for both eyes
    std::vector<NodeConstraint> m_constraints;
    NodePose m_rest;
    NodePose m_pose;
    std::vector<QMatrix4x4> m_world;
    std::vector<std::vector<float>> m_morphWeights;
    std::unique_ptr<SpringBones> m_springs;
    QMatrix4x4 m_root;
    QMatrix4x4 m_hipsParentRestInverse;
    float m_hipsScale = 1.0f; // model hips height / rig hips height
    float m_height = 1.6f;
    float m_restHipsHeight = 0.8f;
    float m_hipsShiftY = 0.0f; // metres, of the current pose
    int m_hipsNode = -1;
    QVector3D m_rigRestHips;
};
