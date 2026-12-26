#pragma once

#include "solver/HumanoidRig.h"
#include "tracking/TrackingTypes.h"

#include <QApplication>
#include <QAudioFormat>
#include <QByteArray>
#include <QImage>
#include <QIODevice>
#include <QJsonArray>
#include <QJsonObject>
#include <QString>
#include <QStringList>
#include <QTemporaryDir>
#include <QTest>
#include <QTimer>
#include <QWidget>

#include <functional>
#include <map>
#include <memory>
#include <vector>

class MicrophoneInput;

// Shared by the unit tests.
namespace TestSupport {

// Application set-up for a test program: the app's OpenGL format, settings in a temporary folder (never the
// user's own), and windows that render without appearing on the screen.
class Environment
{
public:
    Environment(int &argc, char **argv);
    ~Environment();
    Q_DISABLE_COPY_MOVE(Environment)

    QApplication &app() { return *m_app; }

private:
    QTemporaryDir m_settings;
    std::unique_ptr<QApplication> m_app;
    std::unique_ptr<QObject> m_offScreen;
};

QString dataFile(const QString &name); // a file of tests/data

// Runs `action` on the next visible top-level widget of type T (a dialog or menu that is about to block in
// exec()). The test fails if none shows up.
template <typename T>
void whenShown(std::function<void(T *)> action, int triesLeft = 200)
{
    QTimer::singleShot(10, qApp, [action = std::move(action), triesLeft] {
        for (QWidget *w : QApplication::topLevelWidgets()) {
            if (auto *match = qobject_cast<T *>(w); match && match->isVisible()) {
                action(match);
                return;
            }
        }
        if (triesLeft > 0)
            whenShown<T>(action, triesLeft - 1);
        else
            QTest::qFail("the expected window did not open", __FILE__, __LINE__);
    });
}

// Puts together a binary glTF file (.glb / .vrm).
class Glb
{
public:
    QJsonObject json; // everything but buffers, bufferViews and accessors

    int view(const QByteArray &data, int stride = 0);
    int accessor(const QByteArray &data, int componentType, int count, const char *type, bool normalized = false, int stride = 0);
    int floats(const std::vector<float> &values, const char *type);
    int indices(const std::vector<quint16> &values);
    int image(const QImage &image); // a PNG in a buffer view

    QJsonArray views;
    QJsonArray accessors;
    QByteArray bin;

    QByteArray bytes() const;
    // Writes the file and returns its path.
    QString save(const QTemporaryDir &dir, const QString &name) const;
};

// Replaces one value deep inside a JSON object: set(root, {"meshes", 0, "name"}, "x").
void setJson(QJsonObject &root, const QVariantList &path, const QJsonValue &value);

template <typename T>
QByteArray rawBytes(const std::vector<T> &values)
{
    return {reinterpret_cast<const char *>(values.data()), static_cast<qsizetype>(values.size() * sizeof(T))};
}

// Nodes of testVrm() after the humanoid bones (which are nodes 0..kBoneCount-1, in Bone order).
enum TestNode : int {
    LeftEyeNode = kBoneCount, RightEyeNode, BodyNode, Hair1Node, Hair2Node, Hair3Node, RollNode, AimNode, CopyNode,
};
// Morph targets of testVrm(), in order.
QStringList testMorphs();
int morph(const char *name);

// A complete little avatar with the built-in rig's proportions: every humanoid bone, eye bones, a skinned
// body of one quad per material, all expressions, a hair chain with colliders and (VRM 1.0) constraints.
Glb testVrm(bool vrm0);

// Someone standing in front of the camera in the rig's rest pose, fully visible.
TrackingFrame standingPerson();
void turnUpsideDown(TrackingFrame &frame);

// A steady sung vowel with formants f1 and f2.
std::vector<float> vowel(float f1, float f2, float pitch, int rate, float seconds, float peak = 0.3f);

QAudioFormat voiceFormat(); // of the samples made by vowel()

// Plays sound into a MicrophoneInput (startFrom()) as if it came from a real one.
class FakeMicrophone : public QIODevice
{
public:
    FakeMicrophone();
    void play(const QByteArray &data);
    bool isSequential() const override { return true; }
    qint64 bytesAvailable() const override;

protected:
    qint64 readData(char *out, qint64 size) override;
    qint64 writeData(const char *data, qint64 size) override;

private:
    QByteArray m_data;
};

// Someone who follows the vowel dialog: holds each vowel that it asks for, then pauses for breath. With
// `alwaysA` they say "ah" every time.
class Singer : public QObject
{
public:
    Singer(MicrophoneInput &mic, QWidget &dialog, bool alwaysA = false, QObject *parent = nullptr);
    ~Singer() override;

private:
    void sing();

    MicrophoneInput &m_mic;
    QWidget &m_dialog;
    FakeMicrophone m_stream;
    std::map<QString, QByteArray> m_sounds;
    QString m_sung;
    QTimer m_timer;
};

} // namespace TestSupport

#define VMAB_TEST_MAIN(TestClass)                                                                                      \
    int main(int argc, char *argv[])                                                                                   \
    {                                                                                                                  \
        TestSupport::Environment environment(argc, argv);                                                              \
        TestClass test;                                                                                                \
        return QTest::qExec(&test, argc, argv);                                                                        \
    }
