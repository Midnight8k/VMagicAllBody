// The avatar: reading glTF/VRM files, posing the avatar, spring bones and drawing it.
#include "TestSupport.h"

#include "avatar/AvatarRenderer.h"
#include "avatar/GltfModel.h"
#include "avatar/VrmAvatar.h"

#include <QOffscreenSurface>
#include <QOpenGLContext>
#include <QOpenGLFramebufferObject>
#include <QOpenGLFunctions>

#include <cmath>

using namespace TestSupport;

namespace {

using Change = std::function<void(Glb &)>;

QVector3D positionOf(const QMatrix4x4 &m) { return m.column(3).toVector3D(); }
QVector3D nodePosition(const VrmAvatar &avatar, int node) { return positionOf(avatar.worldMatrices()[static_cast<size_t>(node)]); }

// Direction of a node's local axis in the world.
QVector3D nodeAxis(const VrmAvatar &avatar, int node, const QVector3D &axis)
{
    return avatar.worldMatrices()[static_cast<size_t>(node)].mapVector(axis).normalized();
}

QQuaternion about(const QVector3D &axis, float degrees) { return QQuaternion::fromAxisAndAngle(axis, degrees); }

// A model with a single triangle, for tests of the reader itself.
Glb triangle()
{
    Glb glb;
    const int position = glb.floats({0, 0, 0, 1, 0, 0, 0, 1, 0}, "VEC3");
    glb.json["meshes"] = QJsonArray{QJsonObject{{"name", "Tri"}, {"primitives", QJsonArray{QJsonObject{{"attributes", QJsonObject{{"POSITION", position}}}}}}}};
    glb.json["nodes"] = QJsonArray{QJsonObject{{"mesh", 0}}};
    return glb;
}

} // namespace

Q_DECLARE_METATYPE(Change)

class AvatarTest : public QObject
{
    Q_OBJECT

private slots:
    void readsEveryNumberFormat();
    void readsNodeMatrix();
    void readsMaterialsAndTextures();
    void rejectsFilesThatAreNotGlb_data();
    void rejectsFilesThatAreNotGlb();
    void rejectsBrokenModels_data();
    void rejectsBrokenModels();

    void loadsBothVersions_data() { versions(); }
    void loadsBothVersions();
    void rejectsUnusableAvatars();
    void followsTheRig_data() { versions(); }
    void followsTheRig();
    void showsExpressions_data() { versions(); }
    void showsExpressions();
    void happyFaceLeavesTheEyesOpen();
    void combinedAndBinaryBlinks_data() { versions(); }
    void combinedAndBinaryBlinks();
    void eyeBonesFollowTheGaze_data() { versions(); }
    void eyeBonesFollowTheGaze();
    void lookExpressionsFollowTheGaze_data() { versions(); }
    void lookExpressionsFollowTheGaze();
    void eyebrowKinds();
    void constraintsDriveHelperBones();
    void constraintAxes();
    void materialsFromVrm0();
    void materialsFromVrm1();
    void hairSwingsAndSettles_data() { versions(); }
    void hairSwingsAndSettles();
    void hairStaysOutOfColliders();
    void loadsTheSampleAvatar();

    void cameraFramesTheAvatar();
    void drawsEveryMaterial_data() { versions(); }
    void drawsEveryMaterial();
    void drawsMorphsAndSkins();
    void drawsPrimitivesWithoutOptionalData();

private:
    static void versions()
    {
        QTest::addColumn<bool>("vrm0");
        QTest::newRow("VRM 0.x") << true;
        QTest::newRow("VRM 1.0") << false;
    }
    std::unique_ptr<VrmAvatar> load(const Glb &glb)
    {
        QString error;
        std::unique_ptr<VrmAvatar> avatar = VrmAvatar::load(glb.save(m_dir, QStringLiteral("avatar.vrm")), &error);
        if (!avatar)
            qWarning("%s", qPrintable(error));
        return avatar;
    }
    QString loadError(const Glb &glb)
    {
        QString error;
        return VrmAvatar::load(glb.save(m_dir, QStringLiteral("broken.vrm")), &error) ? QStringLiteral("(loaded)") : error;
    }
    static float weight(const VrmAvatar &avatar, const char *name) { return avatar.morphWeights(0)[static_cast<size_t>(morph(name))]; }
    QImage draw(const VrmAvatar &avatar, const RenderCamera &camera);

    QTemporaryDir m_dir;
};

// ------------------------------------------------------------------ glTF reader

void AvatarTest::readsEveryNumberFormat()
{
    Glb glb;
    // Positions 16 bytes apart, with a sparse change to the last one.
    const int position = glb.accessor(rawBytes(std::vector<float>{0, 0, 0, 9, 1, 0, 0, 9, 0, 1, 0, 9}), 5126, 3, "VEC3", false, 16);
    const int sparseIndex = glb.view(rawBytes(std::vector<quint8>{2}));
    const int sparseValue = glb.view(rawBytes(std::vector<float>{5, 6, 7}));
    QJsonObject changed = glb.accessors[position].toObject();
    changed["sparse"] = QJsonObject{{"count", 1}, {"indices", QJsonObject{{"bufferView", sparseIndex}, {"componentType", 5121}}},
                                    {"values", QJsonObject{{"bufferView", sparseValue}}}};
    glb.accessors[position] = changed;
    const int uv = glb.accessor(rawBytes(std::vector<quint16>{0, 65535, 65535, 0, 0, 0}), 5123, 3, "VEC2", true);
    const int joints = glb.accessor(rawBytes(std::vector<quint16>{1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12}), 5123, 3, "VEC4");
    const int weights = glb.accessor(rawBytes(std::vector<quint8>{255, 0, 0, 0, 0, 255, 0, 0, 51, 204, 0, 0}), 5121, 3, "VEC4", true);
    const int normal = glb.accessor(rawBytes(std::vector<qint16>{0, 0, 32767, 0, 0, 0, -32768, 0, 0, 0, 32767, 0}), 5122, 3, "VEC3", true, 8);
    const int byteTarget = glb.accessor(rawBytes(std::vector<qint8>{127, 0, 0, 0, -127, 0, 0, 0, 0, 0, 64, 0}), 5120, 3, "VEC3", true, 4);
    const int wide = glb.accessor(rawBytes(std::vector<quint32>{2, 1, 0}), 5125, 3, "SCALAR");
    const int narrow = glb.accessor(rawBytes(std::vector<quint8>{0, 1, 2}), 5121, 3, "SCALAR");
    const QJsonObject attributes{{"POSITION", position}, {"NORMAL", normal}, {"TEXCOORD_0", uv}, {"JOINTS_0", joints}, {"WEIGHTS_0", weights}};
    glb.json["meshes"] = QJsonArray{QJsonObject{
        {"weights", QJsonArray{0.25}},
        {"primitives", QJsonArray{QJsonObject{{"attributes", attributes}, {"indices", wide}, {"targets", QJsonArray{QJsonObject{{"POSITION", byteTarget}}}}},
                                  QJsonObject{{"attributes", QJsonObject{{"POSITION", position}}}, {"indices", narrow}},
                                  QJsonObject{{"attributes", QJsonObject{{"POSITION", position}}}, {"mode", 1}}, // lines: left out
                                  QJsonObject{{"attributes", QJsonObject{{"NORMAL", normal}}}}}}}}; // no positions: left out
    gltf::Model model;
    QString error;
    QVERIFY2(model.load(glb.save(m_dir, QStringLiteral("formats.glb")), &error), qPrintable(error));
    QCOMPARE(model.meshes.size(), 1u);
    QCOMPARE(model.meshes[0].defaultWeights, std::vector<float>{0.25f});
    QCOMPARE(model.meshes[0].primitives.size(), 2u);
    const gltf::Primitive &p = model.meshes[0].primitives[0];
    QCOMPARE(p.position[1], QVector3D(1, 0, 0));
    QCOMPARE(p.position[2], QVector3D(5, 6, 7));
    QCOMPARE(p.uv0[0], QVector2D(0, 1));
    QCOMPARE(p.joints[2][3], quint16(12));
    QCOMPARE(p.weights[2], QVector4D(0.2f, 0.8f, 0, 0));
    QCOMPARE(p.normal[0], QVector3D(0, 0, 1));
    QCOMPARE(p.normal[1].z(), -1.0f); // clamped, as glTF asks
    QCOMPARE(p.indices, (std::vector<quint32>{2, 1, 0}));
    QCOMPARE(p.targets[0].position[0].x(), 1.0f);
    QCOMPARE(model.meshes[0].primitives[1].indices, (std::vector<quint32>{0, 1, 2}));
}

void AvatarTest::readsNodeMatrix()
{
    QMatrix4x4 expected;
    expected.translate(1, 2, 3);
    expected.rotate(30.0f, 0, 1, 0);
    expected.scale(2, 3, 4);
    QJsonArray columns;
    for (int i = 0; i < 16; ++i)
        columns.append(expected.constData()[i]);
    Glb glb = triangle();
    glb.json["nodes"] = QJsonArray{QJsonObject{{"matrix", columns}}, QJsonObject{{"rotation", QJsonArray{0, 1, 0, 0}}, {"scale", QJsonArray{2, 2, 2}}}};
    gltf::Model model;
    QVERIFY(model.load(glb.save(m_dir, QStringLiteral("matrix.glb")), nullptr));
    const QMatrix4x4 local = model.nodes[0].localMatrix();
    for (int i = 0; i < 16; ++i)
        QVERIFY(std::abs(local.constData()[i] - expected.constData()[i]) < 1.0e-4f);
    QCOMPARE(model.nodes[1].rotation, QQuaternion(0, 0, 1, 0));
    QCOMPARE(model.roots, (std::vector<int>{0, 1})); // no scene in the file: every node without a parent
}

void AvatarTest::readsMaterialsAndTextures()
{
    Glb glb = testVrm(false);
    setJson(glb.json, {"images", 1}, QJsonObject{{"bufferView", glb.view("not an image")}});
    setJson(glb.json, {"materials", 3, "normalTexture"}, QJsonObject{{"index", 42}}); // no such texture
    gltf::Model model;
    QTest::ignoreMessage(QtWarningMsg, "glTF: 1 embedded image(s) could not be decoded and will render untextured");
    QVERIFY(model.load(glb.save(m_dir, QStringLiteral("materials.glb")), nullptr));
    QCOMPARE(model.images[0].size(), QSize(4, 4));
    QVERIFY(model.images[1].isNull());
    QVERIFY(!model.textures[0].repeatS);
    QVERIFY(model.textures[0].repeatT);
    QCOMPARE(model.materials[0].emissiveTexture.scale, QVector2D(2, 2));
    QCOMPARE(model.materials[0].emissiveTexture.offset, QVector2D(0.5f, 0));
    QCOMPARE(model.materials[1].alphaMode, gltf::AlphaMode::Mask);
    QCOMPARE(model.materials[1].alphaCutoff, 0.4f);
    QCOMPARE(model.materials[2].alphaMode, gltf::AlphaMode::Blend);
    QVERIFY(!model.materials[3].normalTexture.valid());
}

void AvatarTest::rejectsFilesThatAreNotGlb_data()
{
    QTest::addColumn<QByteArray>("content");
    QTest::addColumn<QString>("message");
    const QByteArray good = triangle().bytes();
    QTest::newRow("too small") << QByteArray("glTF") << "too small";
    QTest::newRow("another format") << QByteArray(64, 'x') << "not a binary glTF";
    QByteArray old = good;
    old[4] = 1;
    QTest::newRow("glTF 1") << old << "only glTF 2.0";
    QTest::newRow("cut off") << good.chopped(8) << "truncated";
    QByteArray garbled = good;
    garbled[20] = '?';
    QTest::newRow("broken JSON") << garbled << "invalid glTF JSON";
}

void AvatarTest::rejectsFilesThatAreNotGlb()
{
    QFETCH(QByteArray, content);
    QFETCH(QString, message);
    const QString path = m_dir.filePath(QStringLiteral("bad.glb"));
    QFile file(path);
    QVERIFY(file.open(QIODevice::WriteOnly));
    file.write(content);
    file.close();
    QString error;
    QVERIFY(!gltf::Model().load(path, &error));
    QVERIFY2(error.contains(message), qPrintable(error));
    QVERIFY(!gltf::Model().load(m_dir.filePath(QStringLiteral("missing.glb")), &error));
    QVERIFY2(error.contains(QLatin1String("cannot open")), qPrintable(error));
}

void AvatarTest::rejectsBrokenModels_data()
{
    QTest::addColumn<Change>("change");
    QTest::addColumn<QString>("message");
    auto row = [](const char *name, const Change &change, const char *message) { QTest::newRow(name) << change << message; };
    auto accessor = [](const char *key, const QJsonValue &value) {
        return Change([key, value](Glb &g) {
            QJsonObject a = g.accessors[0].toObject();
            a[QLatin1String(key)] = value;
            g.accessors[0] = a;
        });
    };
    auto view = [](const char *key, const QJsonValue &value) {
        return Change([key, value](Glb &g) {
            QJsonObject v = g.views[0].toObject();
            v[QLatin1String(key)] = value;
            g.views[0] = v;
        });
    };
    auto json = [](const QVariantList &path, const QJsonValue &value) { return Change([=](Glb &g) { setJson(g.json, path, value); }); };
    auto attribute = [](const char *name, const std::vector<float> &values, const char *type) {
        return Change([=](Glb &g) { setJson(g.json, {"meshes", 0, "primitives", 0, "attributes", QString::fromLatin1(name)}, g.floats(values, type)); });
    };
    row("component type", accessor("componentType", 5130), "unsupported accessor component type");
    row("element type", accessor("type", "MAT3"), "unsupported accessor type");
    row("negative count", accessor("count", -1), "invalid count");
    row("too many elements", accessor("count", 4), "reads past its bufferView");
    row("no such view", accessor("bufferView", 7), "bufferView 7 out of range");
    row("another buffer", view("buffer", 1), "only the GLB binary buffer");
    row("view too long", view("byteLength", 1000), "exceeds the binary chunk");
    row("no such accessor", json({"meshes", 0, "primitives", 0, "attributes", "POSITION"}, 9), "accessor 9 out of range");
    row("index past the vertices", [](Glb &g) { setJson(g.json, {"meshes", 0, "primitives", 0, "indices"}, g.indices({0, 1, 3})); }, "past its vertex count");
    row("float indices", [](Glb &g) { setJson(g.json, {"meshes", 0, "primitives", 0, "indices"}, g.floats({0, 1, 2}, "SCALAR")); }, "unsupported index type");
    row("too many indices", [](Glb &g) {
        setJson(g.json, {"meshes", 0, "primitives", 0, "indices"}, g.accessor(rawBytes(std::vector<quint16>{0, 1, 2}), 5123, 30, "SCALAR"));
    }, "index accessor 1 is out of bounds");
    row("normals missing", attribute("NORMAL", {0, 0, 1}, "VEC3"), "attribute size mismatch");
    row("morph target size", [](Glb &g) {
        setJson(g.json, {"meshes", 0, "primitives", 0, "targets", 0, "POSITION"}, g.floats({0, 0, 1}, "VEC3"));
    }, "morph target size mismatch");
    auto sparse = [accessor](int count, int index) {
        return Change([=](Glb &g) {
            const int indices = g.view(rawBytes(std::vector<quint16>{static_cast<quint16>(index)}));
            const int values = g.view(rawBytes(std::vector<float>{1, 2, 3}));
            accessor("sparse", QJsonObject{{"count", count}, {"indices", QJsonObject{{"bufferView", indices}, {"componentType", 5123}}},
                                           {"values", QJsonObject{{"bufferView", values}}}})(g);
        });
    };
    row("sparse too long", sparse(5, 0), "sparse accessor out of bounds");
    row("sparse index", sparse(1, 3), "sparse index out of range");
    row("node is its own child", json({"nodes", 0, "children"}, QJsonArray{5}), "invalid node hierarchy");
    row("node mesh", json({"nodes", 0, "mesh"}, 3), "mesh index 3 out of range");
    row("node skin", json({"nodes", 0, "skin"}, 1), "skin index 1 out of range");
    row("skin joint", json({"skins", 0, "joints"}, QJsonArray{-1}), "joint index");
    row("material", json({"meshes", 0, "primitives", 0, "material"}, 2), "material index 2 out of range");
    row("texture image", json({"textures", 0, "source"}, 4), "image index 4 out of range");
}

void AvatarTest::rejectsBrokenModels()
{
    QFETCH(Change, change);
    QFETCH(QString, message);
    Glb glb = triangle();
    QVERIFY(gltf::Model().load(glb.save(m_dir, QStringLiteral("good.glb")), nullptr));
    change(glb);
    QString error;
    QVERIFY(!gltf::Model().load(glb.save(m_dir, QStringLiteral("bad.glb")), &error));
    QVERIFY2(error.contains(message), qPrintable(error));
}

// ------------------------------------------------------------------ avatar

void AvatarTest::loadsBothVersions()
{
    QFETCH(bool, vrm0);
    Glb glb = testVrm(vrm0);
    std::unique_ptr<VrmAvatar> avatar = load(glb);
    QVERIFY(avatar);
    QCOMPARE(avatar->version(), vrm0 ? VrmVersion::V0 : VrmVersion::V1);
    QCOMPARE(avatar->title(), QStringLiteral("Test Avatar"));
    QCOMPARE(avatar->author(), QStringLiteral("Tester"));
    QCOMPARE(avatar->description(), vrm0 ? QStringLiteral("Test Avatar by Tester (VRM 0.x)") : QStringLiteral("Test Avatar by Tester (VRM 1.0)"));
    QVERIFY(avatar->hasHappy() && avatar->hasSad() && avatar->happyKeepsEyesOpen());
    const HumanoidRig rig;
    QVERIFY(std::abs(avatar->restHipsHeight() - rig.hipsPosition().y()) < 1.0e-4f);
    QVERIFY(avatar->height() > rig.worldPosition(Bone::Head).y());

    setJson(glb.json, {"extensions", vrm0 ? "VRM" : "VRMC_vrm", "meta"}, QJsonObject());
    avatar = load(glb);
    QCOMPARE(avatar->description(), vrm0 ? QStringLiteral("Untitled avatar (VRM 0.x)") : QStringLiteral("Untitled avatar (VRM 1.0)"));
}

void AvatarTest::rejectsUnusableAvatars()
{
    QVERIFY(loadError(triangle()).contains(QLatin1String("no VRM extension")));
    Glb noHips = testVrm(false);
    setJson(noHips.json, {"extensions", "VRMC_vrm", "humanoid", "humanBones", "hips", "node"}, 9999);
    QVERIFY(loadError(noHips).contains(QLatin1String("no hips bone")));
    Glb manyJoints = testVrm(false);
    QJsonArray joints;
    for (int i = 0; i <= kMaxJointsPerSkin; ++i)
        joints.append(0);
    setJson(manyJoints.json, {"skins", 0}, QJsonObject{{"joints", joints}});
    QVERIFY(loadError(manyJoints).contains(QLatin1String("257 joints")));
}

void AvatarTest::followsTheRig()
{
    QFETCH(bool, vrm0);
    const std::unique_ptr<VrmAvatar> avatar = load(testVrm(vrm0));
    HumanoidRig rig;
    rig.setLocalRotation(Bone::Hips, about({0, 1, 0}, 25));
    rig.setLocalRotation(Bone::Chest, about({1, 0, 0}, 15));
    rig.setLocalRotation(Bone::LeftUpperArm, about({0, 0, 1}, 40));
    rig.setLocalRotation(Bone::RightLowerArm, about({0, 1, 0}, 80));
    rig.setLocalRotation(Bone::LeftUpperLeg, about({1, 0, 0}, -60));
    rig.setLocalRotation(Bone::LeftThumbProximal, about({0, 1, 0}, 30));
    rig.setHipsPosition(rig.hipsPosition() + QVector3D(0.2f, -0.1f, 0.3f));
    avatar->update(rig, Expressions(), 0.0f);
    // Same proportions, so every joint must be exactly where the rig has it, whichever way the file faces.
    for (int i = 0; i < kBoneCount; ++i) {
        const float distance = (nodePosition(*avatar, i) - rig.worldPosition(static_cast<Bone>(i))).length();
        QVERIFY2(distance < 1.0e-3f, qPrintable(QStringLiteral("%1 is %2 m off").arg(HumanoidRig::unityName(static_cast<Bone>(i))).arg(distance)));
    }
    QVERIFY(std::abs(avatar->hipsHeight() - rig.hipsPosition().y()) < 1.0e-3f);
    // Moved by an extension, the body moves in the picture: the camera stays.
    const float aimedAt = avatar->hipsHeight();
    rig.shiftHips({0.0f, 0.05f, 0.0f});
    avatar->update(rig, Expressions(), 0.0f);
    QVERIFY(std::abs(avatar->hipsHeight() - aimedAt) < 1.0e-4f);
}

void AvatarTest::showsExpressions()
{
    QFETCH(bool, vrm0);
    const std::unique_ptr<VrmAvatar> avatar = load(testVrm(vrm0));
    const HumanoidRig rig;
    const std::vector<std::pair<float Expressions::*, const char *>> direct = {
        {&Expressions::blinkLeft, "blinkL"}, {&Expressions::blinkRight, "blinkR"}, {&Expressions::aa, "aa"}, {&Expressions::ih, "ih"},
        {&Expressions::ou, "ou"}, {&Expressions::ee, "ee"}, {&Expressions::oh, "oh"}, {&Expressions::sad, "sad"},
        {&Expressions::browUpLeft, "browUpL"}, {&Expressions::browUpRight, "browUpR"}, {&Expressions::browDownLeft, "browDownL"},
        {&Expressions::browDownRight, "browDownR"}};
    for (const auto &[field, name] : direct) {
        Expressions e;
        e.*field = 0.6f;
        avatar->update(rig, e, 0.0f);
        for (const QString &other : testMorphs()) {
            float expected = other == QLatin1String(name) ? 0.6f : 0.0f;
            if (other == QLatin1String("browInner") && QLatin1String(name).startsWith(QLatin1String("browUp")))
                expected = 0.3f; // the inner eyebrows follow both sides
            QVERIFY2(std::abs(weight(*avatar, qPrintable(other)) - expected) < 1.0e-5f, name);
        }
    }
    avatar->update(rig, Expressions(), 0.0f);
    for (float w : avatar->morphWeights(0))
        QCOMPARE(w, 0.0f);
}

void AvatarTest::happyFaceLeavesTheEyesOpen()
{
    const HumanoidRig rig;
    Expressions happy;
    happy.happy = 1.0f;
    const std::unique_ptr<VrmAvatar> avatar = load(testVrm(false));
    avatar->update(rig, happy, 0.0f);
    QCOMPARE(weight(*avatar, "Fcl_ALL_Joy"), 0.0f);
    QCOMPARE(weight(*avatar, "Fcl_BRW_Joy"), 1.0f);
    QCOMPARE(weight(*avatar, "Fcl_MTH_Joy"), 1.0f);
    QCOMPARE(weight(*avatar, "Fcl_EYE_Joy"), 0.0f);
    happy.blinkLeft = happy.blinkRight = 1.0f; // now the user closes them
    avatar->update(rig, happy, 0.0f);
    QCOMPARE(weight(*avatar, "Fcl_EYE_Joy"), 1.0f);
    QCOMPARE(weight(*avatar, "blinkL"), 0.0f);

    // Without the separate parts the happy face is used whole.
    Glb whole = testVrm(false);
    setJson(whole.json, {"meshes", 0, "extras", "targetNames", morph("Fcl_EYE_Joy")}, "removed");
    const std::unique_ptr<VrmAvatar> plain = load(whole);
    QVERIFY(!plain->happyKeepsEyesOpen());
    plain->update(rig, happy, 0.0f);
    QCOMPARE(weight(*plain, "Fcl_ALL_Joy"), 1.0f);
}

void AvatarTest::combinedAndBinaryBlinks()
{
    QFETCH(bool, vrm0);
    Glb glb = testVrm(vrm0);
    // One blink for both eyes, which is either on or off.
    if (vrm0) {
        const QJsonObject bind{{"mesh", 0}, {"index", morph("blinkL")}, {"weight", 100}};
        const QJsonObject wrong{{"mesh", 5}, {"index", 0}};
        setJson(glb.json, {"extensions", "VRM", "blendShapeMaster", "blendShapeGroups"},
                QJsonArray{QJsonObject{{"presetName", "blink"}, {"isBinary", true}, {"binds", QJsonArray{bind, wrong}}}});
    } else {
        const QJsonObject bind{{"node", BodyNode}, {"index", morph("blinkL")}, {"weight", 1}};
        const QJsonObject wrong{{"node", 999}, {"index", 0}};
        const QJsonObject blink{{"isBinary", true}, {"morphTargetBinds", QJsonArray{bind, wrong}}};
        setJson(glb.json, {"extensions", "VRMC_vrm", "expressions"}, QJsonObject{{"preset", QJsonObject{{"blink", blink}, {"surprised", blink}}}});
    }
    const std::unique_ptr<VrmAvatar> avatar = load(glb);
    const HumanoidRig rig;
    Expressions wink;
    wink.blinkLeft = 0.9f;
    avatar->update(rig, wink, 0.0f);
    QCOMPARE(weight(*avatar, "blinkL"), 0.0f); // one eye is not enough to close both
    wink.blinkRight = 0.9f;
    avatar->update(rig, wink, 0.0f);
    QCOMPARE(weight(*avatar, "blinkL"), 1.0f);
    QVERIFY(!avatar->hasHappy() && !avatar->hasSad());
}

void AvatarTest::eyeBonesFollowTheGaze()
{
    QFETCH(bool, vrm0);
    const std::unique_ptr<VrmAvatar> avatar = load(testVrm(vrm0));
    QCOMPARE(avatar->lookAtDescription(), QStringLiteral("eye bones"));
    const HumanoidRig rig;
    Expressions look;
    look.lookYaw = 45.0f; // half of the input range, so half of the output range: 5 degrees
    look.lookPitch = 45.0f;
    avatar->update(rig, look, 0.0f);
    const QVector3D forward = vrm0 ? QVector3D(0, 0, -1) : QVector3D(0, 0, 1);
    for (int eye : {LeftEyeNode, RightEyeNode}) {
        const QVector3D gaze = nodeAxis(*avatar, eye, forward);
        QVERIFY(std::abs(qRadiansToDegrees(std::atan2(gaze.x(), gaze.z())) - 5.0f) < 0.1f); // toward the avatar's left (+X)
        QVERIFY(std::abs(qRadiansToDegrees(std::asin(gaze.y())) - 5.0f) < 0.1f);
    }
    look.lookYaw = -90.0f;
    look.lookPitch = -90.0f;
    avatar->update(rig, look, 0.0f);
    const QVector3D gaze = nodeAxis(*avatar, LeftEyeNode, forward);
    QVERIFY(gaze.x() < -0.1f && gaze.y() < -0.1f);
}

void AvatarTest::lookExpressionsFollowTheGaze()
{
    QFETCH(bool, vrm0);
    Glb glb = testVrm(vrm0);
    if (vrm0)
        setJson(glb.json, {"extensions", "VRM", "firstPerson"}, QJsonObject{{"lookAtTypeName", "BlendShape"}});
    else
        setJson(glb.json, {"extensions", "VRMC_vrm", "lookAt"}, QJsonObject{{"type", "expression"}});
    const std::unique_ptr<VrmAvatar> avatar = load(glb);
    QCOMPARE(avatar->lookAtDescription(), QStringLiteral("look expressions"));
    Expressions look;
    look.lookYaw = 45.0f;
    look.lookPitch = -90.0f;
    avatar->update(HumanoidRig(), look, 0.0f);
    QCOMPARE(weight(*avatar, "lookLeft"), 0.5f);
    QCOMPARE(weight(*avatar, "lookRight"), 0.0f);
    QCOMPARE(weight(*avatar, "lookDown"), 1.0f);

    if (vrm0)
        setJson(glb.json, {"extensions", "VRM", "blendShapeMaster"}, QJsonObject());
    else
        setJson(glb.json, {"extensions", "VRMC_vrm", "expressions"}, QJsonObject());
    QCOMPARE(load(glb)->lookAtDescription(), QStringLiteral("none"));
}

void AvatarTest::eyebrowKinds()
{
    Glb glb = testVrm(false);
    QVERIFY(load(glb)->browDescription().startsWith(QLatin1String("Perfect Sync")));
    // VRoid: no eyebrow expressions, but known morph target names (here on the primitive, as some exporters do).
    setJson(glb.json, {"extensions", "VRMC_vrm", "expressions", "custom"}, QJsonObject());
    QCOMPARE(load(glb)->browDescription(), QStringLiteral("none"));
    QJsonArray names = glb.json["meshes"].toArray()[0].toObject()["extras"].toObject()["targetNames"].toArray();
    names[0] = "Face.M_F00_Fcl_BRW_Surprised";
    names[1] = "Fcl_BRW_Angry";
    setJson(glb.json, {"meshes", 0, "extras"}, QJsonObject());
    setJson(glb.json, {"meshes", 0, "primitives", 0, "extras", "targetNames"}, names);
    const std::unique_ptr<VrmAvatar> vroid = load(glb);
    QVERIFY(vroid->browDescription().startsWith(QLatin1String("VRoid")));
    Expressions e;
    e.browUpLeft = 0.7f;
    e.browDownRight = 0.4f;
    vroid->update(HumanoidRig(), e, 0.0f);
    QCOMPARE(vroid->morphWeights(0)[0], 0.7f);
    QCOMPARE(vroid->morphWeights(0)[1], 0.4f);
}

void AvatarTest::constraintsDriveHelperBones()
{
    const std::unique_ptr<VrmAvatar> avatar = load(testVrm(false));
    HumanoidRig rig;
    rig.setLocalRotation(Bone::LeftLowerArm, about({0, 1, 0}, -50) * about({1, 0, 0}, 60)); // bent and twisted
    rig.setLocalRotation(Bone::Head, about({0, 1, 0}, 40));
    avatar->update(rig, Expressions(), 0.0f);
    // Roll: only the twist about X is copied, so the X axis stays and Y turns with the twist.
    QVERIFY(nodeAxis(*avatar, RollNode, {1, 0, 0}).x() > 0.999f);
    const QVector3D rolled = nodeAxis(*avatar, RollNode, {0, 1, 0});
    QVERIFY(std::abs(qRadiansToDegrees(std::atan2(rolled.z(), rolled.y())) - 60.0f) < 1.0f);
    // Aim: +Z points at the left hand.
    const QVector3D toHand = (nodePosition(*avatar, boneIndex(Bone::LeftHand)) - nodePosition(*avatar, AimNode)).normalized();
    QVERIFY(QVector3D::dotProduct(nodeAxis(*avatar, AimNode, {0, 0, 1}), toHand) > 0.999f);
    // Rotation with weight 0.5: half of the head's turn.
    const QVector3D copied = nodeAxis(*avatar, CopyNode, {0, 0, 1});
    QVERIFY(std::abs(qRadiansToDegrees(std::atan2(copied.x(), copied.z())) - 20.0f) < 0.5f);
}

void AvatarTest::constraintAxes()
{
    Glb glb = testVrm(false);
    const QVariantList roll{"nodes", RollNode, "extensions", "VRMC_node_constraint", "constraint"};
    const QVariantList aim{"nodes", AimNode, "extensions", "VRMC_node_constraint", "constraint"};
    const QVariantList copy{"nodes", CopyNode, "extensions", "VRMC_node_constraint", "constraint"};
    setJson(glb.json, roll, QJsonObject{{"roll", QJsonObject{{"source", boneIndex(Bone::LeftLowerArm)}, {"rollAxis", "Y"}}}});
    setJson(glb.json, aim, QJsonObject{{"aim", QJsonObject{{"source", boneIndex(Bone::LeftHand)}, {"aimAxis", "NegativeX"}}}});
    setJson(glb.json, copy, QJsonObject{{"rotation", QJsonObject{{"source", CopyNode}}}}); // itself: ignored
    setJson(glb.json, {"nodes", LeftEyeNode, "extensions", "VRMC_node_constraint", "constraint"}, QJsonObject{{"other", QJsonObject()}});
    const std::unique_ptr<VrmAvatar> avatar = load(glb);
    HumanoidRig rig;
    rig.setLocalRotation(Bone::LeftLowerArm, about({0, 1, 0}, 30));
    rig.setLocalRotation(Bone::Head, about({0, 1, 0}, 40));
    avatar->update(rig, Expressions(), 0.0f);
    QVERIFY(std::abs(nodeAxis(*avatar, RollNode, {1, 0, 0}).x() - std::cos(qDegreesToRadians(30.0f))) < 1.0e-3f);
    const QVector3D toHand = (nodePosition(*avatar, boneIndex(Bone::LeftHand)) - nodePosition(*avatar, AimNode)).normalized();
    QVERIFY(QVector3D::dotProduct(nodeAxis(*avatar, AimNode, {-1, 0, 0}), toHand) > 0.999f);
    QVERIFY(nodeAxis(*avatar, CopyNode, {0, 0, 1}).z() > 0.999f);
}

void AvatarTest::materialsFromVrm0()
{
    const std::unique_ptr<VrmAvatar> avatar = load(testVrm(true));
    QCOMPARE(avatar->materials().size(), 4u);
    const MToonMaterial &toon = avatar->materials()[0];
    QCOMPARE(toon.shading, ShadingModel::MToon0);
    QCOMPARE(toon.litColor, QVector4D(1, 0, 0, 1));
    QVERIFY(std::abs(toon.shadeColor.x() - 0.214f) < 1.0e-3f); // 0.5 in sRGB is 0.214 in linear light
    QCOMPARE(toon.litTexture.texture, 0);
    QCOMPARE(toon.litTexture.offset, QVector2D(0.25f, 0.5f));
    QCOMPARE(toon.litTexture.scale, QVector2D(2, 3));
    QCOMPARE(toon.outlineWidthTexture.texture, -1); // the file names a texture it does not have
    QCOMPARE(toon.outlineMode, OutlineMode::World);
    QCOMPARE(toon.outlineWidth, 0.005f);
    QCOMPARE(toon.outlineLightingMix, 0.4f);
    QCOMPARE(toon.cull, CullMode::Off);
    QCOMPARE(avatar->materials()[1].shading, ShadingModel::Unlit);
    QCOMPARE(avatar->materials()[1].alphaMode, gltf::AlphaMode::Mask);
    QCOMPARE(avatar->materials()[2].alphaMode, gltf::AlphaMode::Blend);
    QCOMPARE(avatar->materials()[3].shading, ShadingModel::MToon1);
}

void AvatarTest::materialsFromVrm1()
{
    const std::unique_ptr<VrmAvatar> avatar = load(testVrm(false));
    const MToonMaterial &toon = avatar->materials()[0];
    QCOMPARE(toon.shading, ShadingModel::MToon1);
    QCOMPARE(toon.shadeColor, QVector3D(0.5f, 0, 0)); // already linear
    QCOMPARE(toon.shadeTexture.texture, 0);
    QCOMPARE(toon.outlineMode, OutlineMode::World);
    QCOMPARE(toon.rimColor, QVector3D(0, 0, 1));
    QVERIFY(std::abs(toon.indirectLight - 0.1f) < 1.0e-5f);
    QCOMPARE(avatar->materials()[1].shading, ShadingModel::Unlit);
    const MToonMaterial &glass = avatar->materials()[2];
    QCOMPARE(glass.outlineMode, OutlineMode::Screen);
    QVERIFY(glass.zWrite);
    QCOMPARE(glass.renderQueue, 3);
    QCOMPARE(avatar->materials()[3].cull, CullMode::Off);
}

void AvatarTest::hairSwingsAndSettles()
{
    QFETCH(bool, vrm0);
    const std::unique_ptr<VrmAvatar> avatar = load(testVrm(vrm0));
    HumanoidRig rig;
    constexpr float kFrame = 1.0f / 60.0f;
    auto tip = [&] { return nodePosition(*avatar, Hair3Node); };
    for (int i = 0; i < 300; ++i)
        avatar->update(rig, Expressions(), kFrame);
    const QVector3D settled = tip();
    QVERIFY(settled.y() < nodePosition(*avatar, Hair1Node).y() - 0.005f); // gravity pulls it below straight back
    avatar->update(rig, Expressions(), kFrame);
    QVERIFY((tip() - settled).length() < 1.0e-4f);

    // The head jumps sideways: the root follows at once, the tip lags behind, then catches up.
    rig.setHipsPosition(rig.hipsPosition() + QVector3D(0.05f, 0, 0));
    avatar->update(rig, Expressions(), kFrame);
    const float rootMoved = 0.05f;
    QVERIFY(tip().x() - settled.x() < rootMoved * 0.9f);
    for (int i = 0; i < 300; ++i)
        avatar->update(rig, Expressions(), kFrame);
    QVERIFY(std::abs(tip().x() - settled.x() - rootMoved) < 2.0e-3f);
    // The strands keep their length whatever happens, also after a long pause between frames.
    avatar->update(rig, Expressions(), 5.0f);
    QVERIFY(std::abs((nodePosition(*avatar, Hair2Node) - nodePosition(*avatar, Hair1Node)).length() - 0.1f) < 1.0e-3f);
}

void AvatarTest::hairStaysOutOfColliders()
{
    // A capsule through the place where the hair would hang.
    Glb glb = testVrm(false);
    const QVector3D strand(0.0f, 0.15f, -0.2f); // the first joint's tail, relative to the head
    const QJsonObject capsule{{"offset", QJsonArray{-0.2, strand.y() - 0.02, strand.z()}}, {"tail", QJsonArray{0.2, strand.y() - 0.02, strand.z()}}, {"radius", 0.05}};
    setJson(glb.json, {"extensions", "VRMC_springBone", "colliders", 1, "shape", "capsule"}, capsule);
    const std::unique_ptr<VrmAvatar> avatar = load(glb);
    const HumanoidRig rig;
    for (int i = 0; i < 200; ++i)
        avatar->update(rig, Expressions(), 1.0f / 60.0f);
    const QVector3D fromAxis = nodePosition(*avatar, Hair2Node) - (rig.worldPosition(Bone::Head) + strand - QVector3D(0, 0.02f, 0));
    QVERIFY2(std::hypot(fromAxis.y(), fromAxis.z()) > 0.05f, qPrintable(QString::number(std::hypot(fromAxis.y(), fromAxis.z()))));
}

void AvatarTest::loadsTheSampleAvatar()
{
    QString error;
    const std::unique_ptr<VrmAvatar> avatar = VrmAvatar::load(dataFile(QStringLiteral("VRM1_Constraint_Twist_Sample.vrm")), &error);
    QVERIFY2(avatar, qPrintable(error));
    QCOMPARE(avatar->version(), VrmVersion::V1);
    QVERIFY(avatar->height() > 1.0f && avatar->height() < 2.5f);
    avatar->update(HumanoidRig(), Expressions(), 1.0f / 60.0f);
    const QImage image = draw(*avatar, avatarCamera(*avatar, 0.0f, CameraControl(), QSize(200, 200)));
    QVERIFY(image.pixelColor(100, 100) != QColor(Qt::black));
}

// ------------------------------------------------------------------ drawing

QImage AvatarTest::draw(const VrmAvatar &avatar, const RenderCamera &camera)
{
    QOpenGLContext context;
    context.setFormat(QSurfaceFormat::defaultFormat());
    QOffscreenSurface surface;
    surface.setFormat(context.format());
    surface.create();
    if (!context.create() || !context.makeCurrent(&surface))
        qFatal("no OpenGL 3.3");
    QImage image;
    {
        QOpenGLFramebufferObject target(camera.viewport, QOpenGLFramebufferObject::CombinedDepthStencil);
        target.bind();
        AvatarRenderer renderer;
        QString error;
        if (!renderer.initialize(&error))
            qFatal("%s", qPrintable(error));
        QOpenGLFunctions *gl = context.functions();
        gl->glViewport(0, 0, camera.viewport.width(), camera.viewport.height());
        gl->glClearColor(0, 0, 0, 1);
        gl->glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        renderer.render(camera); // nothing to draw yet
        renderer.setAvatar(nullptr);
        renderer.setAvatar(&avatar);
        renderer.render(camera);
        image = target.toImage().convertToFormat(QImage::Format_RGB32);
    }
    context.doneCurrent();
    return image;
}

namespace {

// Pixel that shows a point of the world.
QPoint pixelOf(const RenderCamera &camera, const QVector3D &world)
{
    const QVector3D p = (camera.projection * camera.view).map(world);
    return {static_cast<int>((p.x() * 0.5f + 0.5f) * camera.viewport.width()), static_cast<int>((0.5f - p.y() * 0.5f) * camera.viewport.height())};
}

QVector3D squareCentre(int material) { return {0.0f, 0.35f + 0.35f * static_cast<float>(material), 0.0f}; }

} // namespace

void AvatarTest::cameraFramesTheAvatar()
{
    const std::unique_ptr<VrmAvatar> avatar = load(testVrm(false));
    const QSize size(300, 300);
    const QRect view(QPoint(0, 0), size);
    const RenderCamera standing = avatarCamera(*avatar, 0.0f, CameraControl(), size);
    QVERIFY(view.contains(pixelOf(standing, {0, 0, 0})));
    QVERIFY(view.contains(pixelOf(standing, {0, avatar->height(), 0})));
    // Seated: the head stays in view, the knees do not.
    const RenderCamera seated = avatarCamera(*avatar, 1.0f, CameraControl(), size);
    QVERIFY(view.contains(pixelOf(seated, {0, avatar->height(), 0})));
    QVERIFY(!view.contains(pixelOf(seated, {0, avatar->restHipsHeight() * 0.5f, 0})));
    CameraControl closer;
    closer.zoom = 0.5f;
    closer.yawDeg = 90.0f;
    const RenderCamera side = avatarCamera(*avatar, 0.0f, closer, size);
    QVERIFY(std::abs(side.position.z()) < 0.01f);
    QVERIFY(std::abs(std::abs(side.position.x()) - standing.position.z() * 0.5f) < 0.01f);
}

void AvatarTest::drawsEveryMaterial()
{
    QFETCH(bool, vrm0);
    const std::unique_ptr<VrmAvatar> avatar = load(testVrm(vrm0));
    avatar->update(HumanoidRig(), Expressions(), 0.0f);
    const RenderCamera camera = avatarCamera(*avatar, 0.0f, CameraControl(), QSize(400, 400));
    const QImage image = draw(*avatar, camera);
    auto at = [&](int material) { return image.pixelColor(pixelOf(camera, squareCentre(material))); };
    const QColor toon = at(0), cutout = at(1), glass = at(2), plain = at(3);
    QVERIFY(toon.red() > 100 && toon.green() < 60);
    QVERIFY(cutout.green() > 200 && cutout.red() < 30);
    if (vrm0)
        QVERIFY(glass.green() > 100); // its colour comes from the VRM material
    else
        QVERIFY(glass.blue() > 50 && glass.blue() < 250); // half transparent over black
    QVERIFY(plain.red() > 150 && plain.green() > 150 && plain.blue() > 150);
    QCOMPARE(image.pixelColor(5, 5), QColor(Qt::black));
}

void AvatarTest::drawsMorphsAndSkins()
{
    Glb glb = testVrm(false);
    // The "aa" shape moves the body 1 m to the avatar's left.
    const int aside = glb.floats({1, 0, 0, 1, 0, 0, 1, 0, 0, 1, 0, 0}, "VEC3");
    for (int p = 0; p < 4; ++p)
        setJson(glb.json, {"meshes", 0, "primitives", p, "targets", morph("aa")}, QJsonObject{{"POSITION", aside}});
    const std::unique_ptr<VrmAvatar> avatar = load(glb);
    const RenderCamera camera = avatarCamera(*avatar, 0.0f, CameraControl(), QSize(400, 400));
    const QPoint home = pixelOf(camera, squareCentre(3));
    const QPoint shifted = pixelOf(camera, squareCentre(3) + QVector3D(0.5f, 0, 0));
    HumanoidRig rig;
    Expressions talking;
    talking.aa = 0.5f;
    avatar->update(rig, talking, 0.0f);
    QImage image = draw(*avatar, camera);
    QCOMPARE(image.pixelColor(home), QColor(Qt::black));
    QVERIFY(image.pixelColor(shifted).red() > 100);
    // The same move by the skeleton.
    rig.setHipsPosition(rig.hipsPosition() + QVector3D(0.5f, 0, 0));
    avatar->update(rig, Expressions(), 0.0f);
    image = draw(*avatar, camera);
    QCOMPARE(image.pixelColor(home), QColor(Qt::black));
    QVERIFY(image.pixelColor(shifted).red() > 100);
}

void AvatarTest::drawsPrimitivesWithoutOptionalData()
{
    // No normals, texture coordinates, skin or material: still visible.
    Glb glb = testVrm(false);
    const QJsonObject first = glb.json["meshes"].toArray()[0].toObject()["primitives"].toArray()[3].toObject();
    const QJsonObject bare{{"attributes", QJsonObject{{"POSITION", first["attributes"].toObject()["POSITION"]}}}, {"indices", first["indices"]}, {"targets", first["targets"]}};
    setJson(glb.json, {"meshes", 0, "primitives"}, QJsonArray{bare});
    QJsonArray nodes = glb.json["nodes"].toArray();
    nodes[BodyNode] = QJsonObject{{"mesh", 0}};
    glb.json["nodes"] = nodes;
    const std::unique_ptr<VrmAvatar> avatar = load(glb);
    QVERIFY(avatar);
    Expressions blink;
    blink.blinkLeft = 1.0f;
    avatar->update(HumanoidRig(), blink, 0.0f);
    const RenderCamera camera = avatarCamera(*avatar, 0.0f, CameraControl(), QSize(300, 300));
    QVERIFY(draw(*avatar, camera).pixelColor(pixelOf(camera, squareCentre(3))) != QColor(Qt::black));
}

VMAB_TEST_MAIN(AvatarTest)
#include "tst_avatar.moc"
