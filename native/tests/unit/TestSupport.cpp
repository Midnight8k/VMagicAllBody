#include "TestSupport.h"

#include "audio/MicrophoneInput.h"

#include <QBuffer>
#include <QDir>
#include <QEvent>
#include <QFileInfo>
#include <QFile>
#include <QJsonDocument>
#include <QLabel>
#include <QSettings>
#include <QStandardPaths>
#include <QSurfaceFormat>
#include <QtEndian>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <map>
#include <numbers>

namespace TestSupport {

namespace {

// Every window is laid out and painted as usual, but never put on the user's screen.
class OffScreen : public QObject
{
public:
    bool eventFilter(QObject *watched, QEvent *event) override
    {
        if (event->type() == QEvent::Polish || event->type() == QEvent::WinIdChange) {
            if (auto *widget = qobject_cast<QWidget *>(watched); widget && widget->isWindow())
                widget->setAttribute(Qt::WA_DontShowOnScreen);
        }
        return QObject::eventFilter(watched, event);
    }
};

void append32(QByteArray &out, quint32 value)
{
    const quint32 le = qToLittleEndian(value);
    out.append(reinterpret_cast<const char *>(&le), sizeof(le));
}

QJsonValue replaced(const QJsonValue &at, const QVariantList &path, qsizetype depth, const QJsonValue &value)
{
    if (depth == path.size())
        return value;
    const QVariant &key = path[depth];
    if (key.typeId() == QMetaType::Int) {
        QJsonArray array = at.toArray();
        const int i = key.toInt();
        while (array.size() <= i)
            array.append(QJsonValue());
        array[i] = replaced(array[i], path, depth + 1, value);
        return array;
    }
    QJsonObject object = at.toObject();
    object[key.toString()] = replaced(object[key.toString()], path, depth + 1, value);
    return object;
}

QJsonArray json(const QVector3D &v) { return {v.x(), v.y(), v.z()}; }

// VRM 1.0 names of the humanoid bones; 0.x differs in the thumbs only.
QString vrmBone(int bone, bool vrm0)
{
    QString name = HumanoidRig::unityName(static_cast<Bone>(bone));
    if (!vrm0) {
        name.replace(QLatin1String("ThumbProximal"), QLatin1String("ThumbMetacarpal"));
        name.replace(QLatin1String("ThumbIntermediate"), QLatin1String("ThumbProximal"));
    }
    name[0] = name[0].toLower();
    return name;
}

const std::vector<std::pair<const char *, const char *>> kPresets0 = {
    {"blink_l", "blinkL"}, {"blink_r", "blinkR"}, {"a", "aa"}, {"i", "ih"}, {"u", "ou"}, {"e", "ee"}, {"o", "oh"},
    {"joy", "Fcl_ALL_Joy"}, {"sorrow", "sad"}, {"lookleft", "lookLeft"}, {"lookright", "lookRight"},
    {"lookup", "lookUp"}, {"lookdown", "lookDown"}};
const std::vector<std::pair<const char *, const char *>> kPresets1 = {
    {"blinkLeft", "blinkL"}, {"blinkRight", "blinkR"}, {"aa", "aa"}, {"ih", "ih"}, {"ou", "ou"}, {"ee", "ee"}, {"oh", "oh"},
    {"happy", "Fcl_ALL_Joy"}, {"sad", "sad"}, {"lookLeft", "lookLeft"}, {"lookRight", "lookRight"},
    {"lookUp", "lookUp"}, {"lookDown", "lookDown"}};
const std::vector<std::pair<const char *, const char *>> kBrows = {
    {"BrowOuterUpLeft", "browUpL"}, {"BrowOuterUpRight", "browUpR"}, {"browDown_L", "browDownL"},
    {"browDown_R", "browDownR"}, {"BrowInnerUp", "browInner"}};

QJsonObject vrm0Extension()
{
    QJsonArray bones;
    for (int i = 0; i < kBoneCount; ++i)
        bones.append(QJsonObject{{"bone", vrmBone(i, true)}, {"node", i}});
    bones.append(QJsonObject{{"bone", "leftEye"}, {"node", LeftEyeNode}});
    bones.append(QJsonObject{{"bone", "rightEye"}, {"node", RightEyeNode}});
    QJsonArray groups;
    auto group = [&](const char *name, const char *preset, const char *target) {
        groups.append(QJsonObject{{"name", name}, {"presetName", preset}, {"isBinary", false},
                                  {"binds", QJsonArray{QJsonObject{{"mesh", 0}, {"index", morph(target)}, {"weight", 100}}}}});
    };
    for (const auto &[preset, target] : kPresets0)
        group(preset, preset, target);
    for (const auto &[name, target] : kBrows)
        group(name, "unknown", target);
    const QJsonObject down{{"x", 0}, {"y", -1}, {"z", 0}};
    const QJsonObject range{{"xRange", 90}, {"yRange", 10}};
    const QJsonObject material{
        {"name", "toon"}, {"shader", "VRM/MToon"}, {"renderQueue", 2000},
        {"floatProperties", QJsonObject{{"_ShadeShift", -0.2}, {"_ShadeToony", 0.8}, {"_OutlineWidthMode", 1}, {"_OutlineWidth", 0.5},
                                        {"_OutlineColorMode", 1}, {"_OutlineLightingMix", 0.4}, {"_CullMode", 0}, {"_BlendMode", 0}}},
        {"vectorProperties", QJsonObject{{"_Color", QJsonArray{1, 0, 0, 1}}, {"_ShadeColor", QJsonArray{0.5, 0, 0, 1}},
                                         {"_MainTex", QJsonArray{0.25, 0.5, 2, 3}}, {"_RimColor", QJsonArray{0, 0, 1, 1}}}},
        {"textureProperties", QJsonObject{{"_MainTex", 0}, {"_ShadeTexture", 0}, {"_OutlineWidthTexture", 99}}}};
    auto unlit = [](const char *name, const char *shader) {
        return QJsonObject{{"name", name}, {"shader", shader}, {"vectorProperties", QJsonObject{{"_Color", QJsonArray{0, 1, 0, 1}}}}};
    };
    return {{"meta", QJsonObject{{"title", "Test Avatar"}, {"author", "Tester"}}},
            {"humanoid", QJsonObject{{"humanBones", bones}}},
            {"firstPerson", QJsonObject{{"lookAtTypeName", "Bone"}, {"lookAtHorizontalInner", range}, {"lookAtHorizontalOuter", range},
                                        {"lookAtVerticalDown", range}, {"lookAtVerticalUp", range}}},
            {"blendShapeMaster", QJsonObject{{"blendShapeGroups", groups}}},
            {"materialProperties", QJsonArray{material, unlit("cutout", "VRM/UnlitCutout"), unlit("glass", "VRM/UnlitTransparent"),
                                              QJsonObject{{"name", "plain"}, {"shader", "VRM_USE_GLTFSHADER"}}}},
            {"secondaryAnimation",
             QJsonObject{{"colliderGroups", QJsonArray{QJsonObject{{"node", boneIndex(Bone::Head)},
                                                                   {"colliders", QJsonArray{QJsonObject{{"offset", QJsonObject{{"x", 0}, {"y", 0}, {"z", 0}}}, {"radius", 0.05}}}}}}},
                         {"boneGroups", QJsonArray{QJsonObject{{"stiffiness", 0.5}, {"gravityPower", 0.2}, {"gravityDir", down}, {"dragForce", 0.4},
                                                               {"hitRadius", 0.01}, {"bones", QJsonArray{Hair1Node}}, {"colliderGroups", QJsonArray{0}}}}}}}};
}

QJsonObject vrm1Extension()
{
    QJsonObject bones;
    for (int i = 0; i < kBoneCount; ++i)
        bones[vrmBone(i, false)] = QJsonObject{{"node", i}};
    bones["leftEye"] = QJsonObject{{"node", LeftEyeNode}};
    bones["rightEye"] = QJsonObject{{"node", RightEyeNode}};
    auto expression = [](const char *target) {
        return QJsonObject{{"isBinary", false}, {"morphTargetBinds", QJsonArray{QJsonObject{{"node", BodyNode}, {"index", morph(target)}, {"weight", 1.0}}}}};
    };
    QJsonObject presets, custom;
    for (const auto &[preset, target] : kPresets1)
        presets[QLatin1String(preset)] = expression(target);
    for (const auto &[name, target] : kBrows)
        custom[QLatin1String(name)] = expression(target);
    const QJsonObject range{{"inputMaxValue", 90}, {"outputScale", 10}};
    return {{"specVersion", "1.0"},
            {"meta", QJsonObject{{"name", "Test Avatar"}, {"authors", QJsonArray{"Tester"}}}},
            {"humanoid", QJsonObject{{"humanBones", bones}}},
            {"lookAt", QJsonObject{{"type", "bone"}, {"rangeMapHorizontalInner", range}, {"rangeMapHorizontalOuter", range},
                                   {"rangeMapVerticalDown", range}, {"rangeMapVerticalUp", range}}},
            {"expressions", QJsonObject{{"preset", presets}, {"custom", custom}}}};
}

QJsonObject springExtension()
{
    auto joint = [](int node) {
        return QJsonObject{{"node", node}, {"stiffness", 0.5}, {"gravityPower", 0.2}, {"gravityDir", QJsonArray{0, -1, 0}}, {"dragForce", 0.4}, {"hitRadius", 0.01}};
    };
    return {{"colliders", QJsonArray{QJsonObject{{"node", boneIndex(Bone::Head)}, {"shape", QJsonObject{{"sphere", QJsonObject{{"offset", QJsonArray{0, 0, 0}}, {"radius", 0.05}}}}}},
                                     QJsonObject{{"node", boneIndex(Bone::Head)}, {"shape", QJsonObject{{"capsule", QJsonObject{{"offset", QJsonArray{0, 0, 0}}, {"tail", QJsonArray{0, 0.1, 0}}, {"radius", 0.05}}}}}}}},
            {"colliderGroups", QJsonArray{QJsonObject{{"colliders", QJsonArray{0, 1}}}}},
            {"springs", QJsonArray{QJsonObject{{"joints", QJsonArray{joint(Hair1Node), joint(Hair2Node), joint(Hair3Node)}}, {"colliderGroups", QJsonArray{0}}}}}};
}

QJsonArray materials(bool vrm0)
{
    const QJsonObject texture{{"index", 0}};
    const QJsonObject emissive{{"index", 0}, {"extensions", QJsonObject{{"KHR_texture_transform", QJsonObject{{"offset", QJsonArray{0.5, 0}}, {"scale", QJsonArray{2, 2}}}}}}};
    QJsonObject toon{{"name", "toon"}, {"doubleSided", true}, {"emissiveFactor", QJsonArray{0, 0, 0}}, {"emissiveTexture", emissive},
                     {"pbrMetallicRoughness", QJsonObject{{"baseColorFactor", QJsonArray{1, 0, 0, 1}}, {"baseColorTexture", texture}}}};
    QJsonObject cutout{{"name", "cutout"}, {"doubleSided", true}, {"alphaMode", "MASK"}, {"alphaCutoff", 0.4},
                       {"pbrMetallicRoughness", QJsonObject{{"baseColorFactor", QJsonArray{0, 1, 0, 1}}}}};
    QJsonObject glass{{"name", "glass"}, {"doubleSided", true}, {"alphaMode", "BLEND"},
                      {"pbrMetallicRoughness", QJsonObject{{"baseColorFactor", QJsonArray{0, 0, 1, 0.5}}}}};
    const QJsonObject plain{{"name", "plain"}, {"doubleSided", true},
                            {"pbrMetallicRoughness", QJsonObject{{"baseColorFactor", QJsonArray{1, 1, 1, 1}}}}};
    if (!vrm0) {
        toon["extensions"] = QJsonObject{{"VRMC_materials_mtoon",
                                          QJsonObject{{"shadeColorFactor", QJsonArray{0.5, 0, 0}}, {"shadeMultiplyTexture", texture}, {"shadingShiftFactor", -0.2},
                                                      {"shadingToonyFactor", 0.8}, {"parametricRimColorFactor", QJsonArray{0, 0, 1}}, {"outlineWidthMode", "worldCoordinates"},
                                                      {"outlineWidthFactor", 0.005}, {"outlineLightingMixFactor", 0.4}, {"giEqualizationFactor", 1.0}}}};
        cutout["extensions"] = QJsonObject{{"KHR_materials_unlit", QJsonObject()}};
        glass["extensions"] = QJsonObject{{"VRMC_materials_mtoon", QJsonObject{{"transparentWithZWrite", true}, {"renderQueueOffsetNumber", 3}, {"outlineWidthMode", "screenCoordinates"}, {"outlineWidthFactor", 0.01}}}};
    }
    return {toon, cutout, glass, plain};
}

} // namespace

Environment::Environment(int &argc, char **argv)
{
    QSurfaceFormat format; // as in main.cpp
    format.setVersion(3, 3);
    format.setProfile(QSurfaceFormat::CoreProfile);
    format.setDepthBufferSize(24);
    format.setStencilBufferSize(8);
    format.setSamples(4);
    QSurfaceFormat::setDefaultFormat(format);
    QCoreApplication::setAttribute(Qt::AA_DontUseNativeDialogs); // so that a test can answer them

    QStandardPaths::setTestModeEnabled(true);
    QSettings::setDefaultFormat(QSettings::IniFormat);
    for (QSettings::Scope scope : {QSettings::UserScope, QSettings::SystemScope})
        QSettings::setPath(QSettings::IniFormat, scope, m_settings.path());
    m_app = std::make_unique<QApplication>(argc, argv);
    QApplication::setOrganizationName(QStringLiteral("VMagicAllBodyTests"));
    QApplication::setApplicationName(QFileInfo(QCoreApplication::applicationFilePath()).baseName());
    QApplication::setApplicationVersion(QStringLiteral("9.8.7"));
    QApplication::setQuitOnLastWindowClosed(false);
    qRegisterMetaType<TrackingFrame>();
    m_offScreen = std::make_unique<OffScreen>();
    m_app->installEventFilter(m_offScreen.get());
}

Environment::~Environment() = default;

QString dataFile(const QString &name)
{
    return QDir(QStringLiteral(VMAB_TEST_DATA)).absoluteFilePath(name);
}

int Glb::view(const QByteArray &data, int stride)
{
    while (bin.size() % 4 != 0)
        bin.append('\0');
    QJsonObject v{{"buffer", 0}, {"byteOffset", bin.size()}, {"byteLength", data.size()}};
    if (stride > 0)
        v["byteStride"] = stride;
    views.append(v);
    bin.append(data);
    return static_cast<int>(views.size()) - 1;
}

int Glb::accessor(const QByteArray &data, int componentType, int count, const char *type, bool normalized, int stride)
{
    accessors.append(QJsonObject{{"bufferView", view(data, stride)}, {"componentType", componentType}, {"count", count},
                                 {"type", type}, {"normalized", normalized}});
    return static_cast<int>(accessors.size()) - 1;
}

int Glb::floats(const std::vector<float> &values, const char *type)
{
    static const std::map<QByteArray, int> sizes = {{"SCALAR", 1}, {"VEC2", 2}, {"VEC3", 3}, {"VEC4", 4}, {"MAT4", 16}};
    return accessor(rawBytes(values), 5126, static_cast<int>(values.size()) / sizes.at(type), type);
}

int Glb::indices(const std::vector<quint16> &values)
{
    return accessor(rawBytes(values), 5123, static_cast<int>(values.size()), "SCALAR");
}

int Glb::image(const QImage &image)
{
    QByteArray png;
    QBuffer buffer(&png);
    buffer.open(QIODevice::WriteOnly);
    image.save(&buffer, "PNG");
    return view(png);
}

QByteArray Glb::bytes() const
{
    QJsonObject root = json;
    root["asset"] = QJsonObject{{"version", "2.0"}};
    root["buffers"] = QJsonArray{QJsonObject{{"byteLength", bin.size()}}};
    root["bufferViews"] = views;
    root["accessors"] = accessors;
    QByteArray text = QJsonDocument(root).toJson(QJsonDocument::Compact);
    text.append(QByteArray((4 - text.size() % 4) % 4, ' '));
    const QByteArray data = bin + QByteArray((4 - bin.size() % 4) % 4, '\0');
    QByteArray out;
    append32(out, 0x46546C67); // "glTF"
    append32(out, 2);
    append32(out, static_cast<quint32>(12 + 8 + text.size() + 8 + data.size()));
    append32(out, static_cast<quint32>(text.size()));
    append32(out, 0x4E4F534A); // "JSON"
    out += text;
    append32(out, static_cast<quint32>(data.size()));
    append32(out, 0x004E4942); // "BIN"
    return out + data;
}

QString Glb::save(const QTemporaryDir &dir, const QString &name) const
{
    const QString path = dir.filePath(name);
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly) || file.write(bytes()) < 0)
        qFatal("cannot write %s", qPrintable(path));
    return path;
}

void setJson(QJsonObject &root, const QVariantList &path, const QJsonValue &value)
{
    root = replaced(root, path, 0, value).toObject();
}

QStringList testMorphs()
{
    return {"blinkL", "blinkR", "aa", "ih", "ou", "ee", "oh", "Fcl_ALL_Joy", "Fcl_BRW_Joy", "Fcl_EYE_Joy", "Fcl_MTH_Joy", "sad",
            "lookLeft", "lookRight", "lookUp", "lookDown", "browUpL", "browUpR", "browDownL", "browDownR", "browInner"};
}

int morph(const char *name)
{
    return static_cast<int>(testMorphs().indexOf(QLatin1String(name)));
}

Glb testVrm(bool vrm0)
{
    Glb glb;
    const HumanoidRig rig;
    // VRM 0.x avatars face -Z.
    auto facing = [vrm0](const QVector3D &v) { return vrm0 ? QVector3D(-v.x(), v.y(), -v.z()) : v; };

    std::vector<QVector3D> translation(CopyNode + 1);
    std::vector<QJsonArray> children(CopyNode + 1);
    std::vector<float> inverseBind;
    for (int i = 0; i < kBoneCount; ++i) {
        const Bone bone = static_cast<Bone>(i);
        const QVector3D world = facing(rig.worldPosition(bone));
        const std::optional<Bone> parent = rig.parent(bone);
        translation[static_cast<size_t>(i)] = parent ? world - facing(rig.worldPosition(*parent)) : world;
        if (parent)
            children[static_cast<size_t>(boneIndex(*parent))].append(i);
        for (float value : {1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, -world.x(), -world.y(), -world.z(), 1.0f})
            inverseBind.push_back(value);
    }
    auto extra = [&](int node, Bone parent, const QVector3D &offset) {
        translation[static_cast<size_t>(node)] = facing(offset);
        children[static_cast<size_t>(boneIndex(parent))].append(node);
    };
    extra(LeftEyeNode, Bone::Head, {0.03f, 0.07f, 0.04f});
    extra(RightEyeNode, Bone::Head, {-0.03f, 0.07f, 0.04f});
    extra(Hair1Node, Bone::Head, {0.0f, 0.15f, -0.1f});
    translation[Hair2Node] = translation[Hair3Node] = facing({0.0f, 0.0f, -0.1f}); // sticks out backwards
    children[Hair1Node].append(Hair2Node);
    children[Hair2Node].append(Hair3Node);
    extra(RollNode, Bone::LeftUpperArm, {0.05f, 0.0f, 0.0f});
    extra(AimNode, Bone::Chest, {0.0f, 0.0f, 0.2f});
    extra(CopyNode, Bone::Chest, {0.0f, 0.2f, 0.2f});

    QJsonArray nodes;
    for (size_t i = 0; i < translation.size(); ++i) {
        QJsonObject node{{"name", QStringLiteral("node%1").arg(i)}, {"translation", json(translation[i])}};
        if (!children[i].isEmpty())
            node["children"] = children[i];
        nodes.append(node);
    }
    glb.json["nodes"] = nodes;
    setJson(glb.json, {"nodes", BodyNode, "mesh"}, 0);
    setJson(glb.json, {"nodes", BodyNode, "skin"}, 0);

    // The body: one 0.3 x 0.3 m square per material, stacked from the feet up, following the hips.
    const int blankTexture = [&] {
        QImage white(4, 4, QImage::Format_RGBA8888);
        white.fill(Qt::white);
        return glb.image(white);
    }();
    glb.json["images"] = QJsonArray{QJsonObject{{"bufferView", blankTexture}, {"mimeType", "image/png"}}};
    glb.json["samplers"] = QJsonArray{QJsonObject{{"wrapS", 33071}, {"wrapT", 10497}}};
    glb.json["textures"] = QJsonArray{QJsonObject{{"source", 0}, {"sampler", 0}}};
    glb.json["materials"] = materials(vrm0);
    const float front = vrm0 ? -1.0f : 1.0f;
    const int normals = glb.floats({0, 0, front, 0, 0, front, 0, 0, front, 0, 0, front}, "VEC3");
    const int uv = glb.floats({0, 1, 1, 1, 1, 0, 0, 0}, "VEC2");
    const int joints = glb.accessor(rawBytes(std::vector<quint8>(16, 0)), 5121, 4, "VEC4");
    const int weights = glb.floats({1, 0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0}, "VEC4");
    const int triangles = glb.indices({0, 1, 2, 0, 2, 3});
    const int shift = glb.floats({0, 0, 0.1f * front, 0, 0, 0.1f * front, 0, 0, 0.1f * front, 0, 0, 0.1f * front}, "VEC3");
    const int turn = glb.floats(std::vector<float>(12, 0.0f), "VEC3");
    QJsonArray targets;
    QJsonArray names;
    for (const QString &name : testMorphs()) {
        targets.append(QJsonObject{{"POSITION", shift}, {"NORMAL", turn}});
        names.append(name);
    }
    QJsonArray primitives;
    for (int i = 0; i < 4; ++i) {
        const float bottom = 0.2f + 0.35f * static_cast<float>(i);
        const float top = bottom + 0.3f;
        const float half = 0.15f * front;
        const int position = glb.floats({-half, bottom, 0, half, bottom, 0, half, top, 0, -half, top, 0}, "VEC3");
        primitives.append(QJsonObject{{"attributes", QJsonObject{{"POSITION", position}, {"NORMAL", normals}, {"TEXCOORD_0", uv}, {"JOINTS_0", joints}, {"WEIGHTS_0", weights}}},
                                      {"indices", triangles}, {"material", i}, {"targets", targets}});
    }
    glb.json["meshes"] = QJsonArray{QJsonObject{{"name", "Body"}, {"primitives", primitives}, {"extras", QJsonObject{{"targetNames", names}}}}};
    QJsonArray skinJoints;
    for (int i = 0; i < kBoneCount; ++i)
        skinJoints.append(i);
    glb.json["skins"] = QJsonArray{QJsonObject{{"joints", skinJoints}, {"inverseBindMatrices", glb.floats(inverseBind, "MAT4")}}};
    glb.json["scenes"] = QJsonArray{QJsonObject{{"nodes", QJsonArray{boneIndex(Bone::Hips), BodyNode}}}};
    glb.json["scene"] = 0;

    if (vrm0) {
        glb.json["extensions"] = QJsonObject{{"VRM", vrm0Extension()}};
    } else {
        glb.json["extensions"] = QJsonObject{{"VRMC_vrm", vrm1Extension()}, {"VRMC_springBone", springExtension()}};
        auto constrain = [&](int node, const char *kind, const QJsonObject &body) {
            setJson(glb.json, {"nodes", node, "extensions", "VRMC_node_constraint", "constraint", QString::fromLatin1(kind)}, body);
        };
        constrain(RollNode, "roll", {{"source", boneIndex(Bone::LeftLowerArm)}, {"rollAxis", "X"}, {"weight", 1.0}});
        constrain(AimNode, "aim", {{"source", boneIndex(Bone::LeftHand)}, {"aimAxis", "PositiveZ"}, {"weight", 1.0}});
        constrain(CopyNode, "rotation", {{"source", boneIndex(Bone::Head)}, {"weight", 0.5}});
    }
    return glb;
}

TrackingFrame standingPerson()
{
    const HumanoidRig rig;
    const std::map<int, Bone> bones = {
        {PoseIndex::LeftShoulder, Bone::LeftUpperArm}, {PoseIndex::RightShoulder, Bone::RightUpperArm},
        {PoseIndex::LeftElbow, Bone::LeftLowerArm},    {PoseIndex::RightElbow, Bone::RightLowerArm},
        {PoseIndex::LeftWrist, Bone::LeftHand},        {PoseIndex::RightWrist, Bone::RightHand},
        {PoseIndex::LeftPinky, Bone::LeftLittleProximal}, {PoseIndex::RightPinky, Bone::RightLittleProximal},
        {PoseIndex::LeftIndex, Bone::LeftIndexProximal},  {PoseIndex::RightIndex, Bone::RightIndexProximal},
        {PoseIndex::LeftHip, Bone::LeftUpperLeg},      {PoseIndex::RightHip, Bone::RightUpperLeg},
        {PoseIndex::LeftKnee, Bone::LeftLowerLeg},     {PoseIndex::RightKnee, Bone::RightLowerLeg},
        {PoseIndex::LeftAnkle, Bone::LeftFoot},        {PoseIndex::RightAnkle, Bone::RightFoot},
        {PoseIndex::LeftHeel, Bone::LeftFoot},         {PoseIndex::RightHeel, Bone::RightFoot},
        {PoseIndex::LeftFootIndex, Bone::LeftToes},    {PoseIndex::RightFootIndex, Bone::RightToes}};
    const QVector3D hips = (rig.worldPosition(Bone::LeftUpperLeg) + rig.worldPosition(Bone::RightUpperLeg)) * 0.5f;
    TrackingFrame frame;
    frame.width = 1280;
    frame.height = 720;
    PoseResult pose;
    pose.score = 1.0f;
    for (int i = 0; i < PoseIndex::Count; ++i) {
        const auto it = bones.find(i);
        const QVector3D p = it != bones.end() ? rig.worldPosition(it->second) : rig.worldPosition(Bone::Head) + QVector3D(0.0f, 0.05f, 0.1f);
        const QVector3D local = p - hips;
        pose.world[static_cast<size_t>(i)] = {local.x(), -local.y(), -local.z()};
        pose.image[static_cast<size_t>(i)] = {0.5f + p.x() * 0.25f, 0.95f - p.y() * 0.45f, 0.0f, 1.0f};
    }
    frame.pose = pose;
    HandResult hand;
    hand.score = 1.0f;
    for (int i = 0; i < kHandLandmarkCount; ++i) {
        const float along = 0.02f * static_cast<float>(i % 4 + 1);
        const float across = 0.02f * static_cast<float>(i / 4);
        hand.image[static_cast<size_t>(i)] = {0.7f + along, 0.4f + across, 0.0f, 1.0f};
        hand.world[static_cast<size_t>(i)] = {along, across, 0.0f};
    }
    frame.leftHand = hand;
    frame.rightHand = hand;
    FaceResult face;
    face.score = 1.0f;
    for (int i = 0; i < kFaceLandmarkCount; ++i) {
        const float angle = 0.1f * static_cast<float>(i);
        face.points[static_cast<size_t>(i)] = {640.0f + 60.0f * std::cos(angle), 200.0f + 80.0f * std::sin(angle), 0.0f};
    }
    frame.face = face;
    frame.timings = {10.0f, 5.0f, 2.5f, 17.5f};
    return frame;
}

void turnUpsideDown(TrackingFrame &frame)
{
    for (Landmark &l : frame.pose->image)
        l.y = 1.0f - l.y;
}

std::vector<float> vowel(float f1, float f2, float pitch, int rate, float seconds, float peak)
{
    const float r = static_cast<float>(rate);
    std::vector<float> x(static_cast<size_t>(seconds * r), 0.0f);
    for (size_t i = 0; i < x.size(); i += static_cast<size_t>(r / pitch))
        x[i] = 1.0f;
    const std::array<std::pair<float, float>, 4> formants{{{f1, 80.0f}, {f2, 100.0f}, {2600.0f, 150.0f}, {3500.0f, 200.0f}}};
    for (const auto &[frequency, bandwidth] : formants) {
        const float decay = std::exp(-std::numbers::pi_v<float> * bandwidth / r);
        const float a1 = 2.0f * decay * std::cos(2.0f * std::numbers::pi_v<float> * frequency / r);
        float y1 = 0.0f, y2 = 0.0f;
        for (float &v : x) {
            const float y = (1.0f - decay) * v + a1 * y1 - decay * decay * y2;
            y2 = y1;
            y1 = v = y;
        }
    }
    float loudest = 1.0e-9f;
    for (float v : x)
        loudest = std::max(loudest, std::abs(v));
    for (float &v : x)
        v *= peak / loudest;
    return x;
}

QAudioFormat voiceFormat()
{
    QAudioFormat format;
    format.setSampleFormat(QAudioFormat::Float);
    format.setChannelCount(1);
    format.setSampleRate(16000);
    return format;
}

FakeMicrophone::FakeMicrophone()
{
    open(QIODevice::ReadOnly | QIODevice::Unbuffered);
}

void FakeMicrophone::play(const QByteArray &data)
{
    m_data += data;
    emit readyRead();
}

qint64 FakeMicrophone::bytesAvailable() const
{
    return m_data.size() + QIODevice::bytesAvailable();
}

qint64 FakeMicrophone::readData(char *out, qint64 size)
{
    const qint64 n = std::min<qint64>(size, m_data.size());
    std::memcpy(out, m_data.constData(), static_cast<size_t>(n));
    m_data.remove(0, n);
    return n;
}

qint64 FakeMicrophone::writeData(const char *, qint64)
{
    return -1;
}

Singer::Singer(MicrophoneInput &mic, QWidget &dialog, bool alwaysA, QObject *parent)
    : QObject(parent)
    , m_mic(mic)
    , m_dialog(dialog)
{
    const std::map<QString, std::pair<float, float>> formants = {
        {"A", {750, 1250}}, {"I", {300, 2300}}, {"U", {320, 1100}}, {"E", {500, 1900}}, {"O", {480, 850}}};
    const int rate = voiceFormat().sampleRate();
    const QByteArray pause = rawBytes(std::vector<float>(static_cast<size_t>(rate / 2), 0.0f));
    for (const auto &[letter, own] : formants) {
        const auto &[f1, f2] = alwaysA ? formants.at("A") : own;
        m_sounds[letter] = pause + rawBytes(vowel(f1, f2, 130, rate, 1.5f));
    }
    mic.startFrom(&m_stream, voiceFormat());
    connect(&m_timer, &QTimer::timeout, this, &Singer::sing);
    m_timer.start(10);
}

Singer::~Singer()
{
    m_mic.stop();
}

void Singer::sing()
{
    const QList<QLabel *> labels = m_dialog.findChildren<QLabel *>();
    if (std::ranges::none_of(labels, [](const QLabel *l) { return l->text() == QStringLiteral("Listening…"); }))
        return;
    for (const QLabel *label : labels) {
        const auto it = m_sounds.find(label->text());
        if (it != m_sounds.end() && it->first != m_sung) {
            m_sung = it->first;
            m_stream.play(it->second);
        }
    }
}

} // namespace TestSupport
