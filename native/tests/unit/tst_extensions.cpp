// Extensions: manifests and the channel (tokens, permissions, limits, poses).
#include "TestSupport.h"

#include "app/Theme.h"
#include "extensions/ExtensionManifest.h"
#include "extensions/ExtensionServer.h"

#include <QDeadlineTimer>
#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QSignalSpy>
#include <QTcpSocket>
#include <QWebSocket>

using namespace TestSupport;

namespace {

const QVersionNumber kApp(1, 2, 0);

QJsonObject goodManifest()
{
    return {{"manifest", 1},
            {"id", "com.example.wave"},
            {"name", "Wave"},
            {"version", "1.0.0"},
            {"author", "Example"},
            {"description", QJsonObject{{"en", "Waves."}, {"pt_BR", "Acena."}, {"fr", "Salue."}}},
            {"api", 1},
            {"minAppVersion", "1.2.0"},
            {"run", QJsonObject{{"program", "bin/wave.exe"}, {"arguments", QJsonArray{"--quiet"}}}},
            {"permissions", QJsonArray{"pose.read", "app.control"}},
            {"settings",
             QJsonArray{QJsonObject{{"key", "hand"}, {"type", "choice"}, {"label", "Hand"}, {"default", "right"},
                                    {"options", QJsonArray{QJsonObject{{"value", "left"}, {"label", "Left"}},
                                                           QJsonObject{{"value", "right"}, {"label", "Right"}}}}},
                        QJsonObject{{"key", "speed"}, {"type", "number"}, {"label", "Speed"}, {"min", 0.5}, {"max", 2}, {"step", 0.1}, {"default", 1}},
                        QJsonObject{{"key", "loop"}, {"type", "toggle"}, {"label", "Loop"}, {"default", true}},
                        QJsonObject{{"key", "greeting"}, {"type", "text"}, {"label", "Greeting"}, {"default", ""}},
                        QJsonObject{{"key", "test"}, {"type", "action"}, {"label", "Wave now"}}}}};
}

QByteArray bytes(const QJsonObject &object) { return QJsonDocument(object).toJson(); }

ExtensionManifest manifest(const char *id = "com.example.wave", const QJsonArray &permissions = {"pose.read", "app.control"})
{
    QJsonObject json = goodManifest();
    json["id"] = id;
    json["permissions"] = permissions;
    return ExtensionManifest::parse(bytes(json), QStringLiteral("en"), kApp, nullptr).value();
}

// An extension program: keeps what the app told it.
struct Extension
{
    QWebSocket socket;
    QList<QJsonObject> received;

    explicit Extension(const QString &url, const QString &origin = QString())
        : socket(origin)
    {
        QObject::connect(&socket, &QWebSocket::textMessageReceived, &socket,
                         [this](const QString &text) { received.append(QJsonDocument::fromJson(text.toUtf8()).object()); });
        socket.open(QUrl(url));
    }
    void send(const QJsonObject &message) { socket.sendTextMessage(QString::fromUtf8(QJsonDocument(message).toJson(QJsonDocument::Compact))); }
    // Connects and greets; false if the app does not say welcome.
    bool greet(const QString &token)
    {
        if (!QTest::qWaitFor([this] { return socket.state() == QAbstractSocket::ConnectedState; }))
            return false;
        send({{"type", "hello"}, {"api", 1}, {"token", token}});
        return QTest::qWaitFor([this] { return !received.isEmpty(); }) && received.last()["type"].toString() == QLatin1String("welcome");
    }
    QList<QJsonObject> all(const char *type) const
    {
        QList<QJsonObject> list;
        for (const QJsonObject &m : received) {
            if (m["type"].toString() == QLatin1String(type))
                list.append(m);
        }
        return list;
    }
    // Sends a request and returns the answer to it.
    QJsonObject ask(QJsonObject message)
    {
        const int id = ++m_lastId;
        message["id"] = id;
        send(message);
        QJsonObject answer;
        (void)QTest::qWaitFor([&] {
            for (const QJsonObject &m : std::as_const(received)) {
                if (m["id"].toInt() == id)
                    answer = m;
            }
            return !answer.isEmpty();
        });
        return answer;
    }
    QString codeFor(const QJsonObject &message)
    {
        const QJsonObject answer = ask(message);
        return answer["type"].toString() == QLatin1String("ok") ? QStringLiteral("ok") : answer["code"].toString();
    }
    bool closed() const { return socket.state() == QAbstractSocket::UnconnectedState; }

private:
    int m_lastId = 0;
};

} // namespace

class ExtensionsTest : public QObject
{
    Q_OBJECT

private slots:
    void initTestCase() { Theme::instance().install(*qApp); }

    void readsAManifest();
    void picksTheLanguage();
    void refusesBadManifests_data();
    void refusesBadManifests();
    void loadsFromAFolder();
    void knowsSafePaths();

    void listensOnlyWhenStarted();
    void welcomes();
    void refusesStrangers();
    void refusesWebPages();
    void allowsOneConnectionPerToken();
    void replacesAndRemoves();
    void enforcesPermissions();
    void carriesOutCommands();
    void tellsTheState();
    void reportsStatus();
    void sendsPoses();
    void keepsToTheRate();
    void limitsMessages();
    void skipsPosesForASlowReader();
    void saysGoodbye();


private:
    QTemporaryDir m_dir;
    QString writeFolder(const QString &name, const QJsonObject &json)
    {
        const QString folder = m_dir.filePath(name);
        QDir().mkpath(folder);
        QFile file(folder + QStringLiteral("/manifest.json"));
        if (!file.open(QIODevice::WriteOnly))
            qFatal("cannot write %s", qPrintable(file.fileName()));
        file.write(bytes(json));
        return folder;
    }
};

// ------------------------------------------------------------------ manifests

void ExtensionsTest::readsAManifest()
{
    QString error;
    const auto m = ExtensionManifest::parse(bytes(goodManifest()), QStringLiteral("en"), kApp, &error);
    QVERIFY2(m, qPrintable(error));
    QCOMPARE(m->id, QStringLiteral("com.example.wave"));
    QCOMPARE(m->version, QVersionNumber(1, 0, 0));
    QCOMPARE(m->program, QStringLiteral("bin/wave.exe"));
    QCOMPARE(m->arguments, QStringList{QStringLiteral("--quiet")});
    QCOMPARE(m->permissions, ExtensionPermissions(ExtensionPermission::PoseRead | ExtensionPermission::AppControl));
    QCOMPARE(m->settings.size(), 5);
    QCOMPARE(m->settings[0].options.size(), 2);
    QCOMPARE(m->settings[1].maximum, 2.0);
    QCOMPARE(m->defaultSettings(), (QJsonObject{{"hand", "right"}, {"speed", 1}, {"loop", true}, {"greeting", ""}}));
    // Permissions and settings are optional.
    QJsonObject small = goodManifest();
    small.remove("permissions");
    small.remove("settings");
    const auto s = ExtensionManifest::parse(bytes(small), QStringLiteral("en"), kApp, &error);
    QVERIFY2(s, qPrintable(error));
    QVERIFY(!s->permissions);
}

void ExtensionsTest::picksTheLanguage()
{
    const auto description = [](const char *language) {
        return ExtensionManifest::parse(bytes(goodManifest()), QString::fromLatin1(language), kApp, nullptr)->description;
    };
    QCOMPARE(description("pt_BR"), QStringLiteral("Acena."));
    QCOMPARE(description("fr"), QStringLiteral("Salue."));
    QCOMPARE(description("fr_CA"), QStringLiteral("Salue."));
    QCOMPARE(description("ja"), QStringLiteral("Waves."));
}

void ExtensionsTest::refusesBadManifests_data()
{
    QTest::addColumn<QByteArray>("json");
    QTest::addColumn<QString>("message");
    const auto row = [](const char *name, const QVariantList &path, const QJsonValue &value, const char *message) {
        QJsonObject json = goodManifest();
        setJson(json, path, value);
        QTest::newRow(name) << bytes(json) << QString::fromLatin1(message);
    };
    QTest::newRow("not json") << QByteArray("{oops") << QStringLiteral("not valid JSON");
    QTest::newRow("a list") << QByteArray("[1]") << QStringLiteral("must be a JSON object");
    QTest::newRow("huge") << QByteArray(300 * 1024, ' ') << QStringLiteral("larger than 256 KB");
    row("other format", {"manifest"}, 2, "\"manifest\" must be 1");
    row("newer app", {"minAppVersion"}, "1.3.0", "needs VMagic All Body 1.3.0 or newer");
    row("newer protocol", {"api"}, 2, "needs a newer VMagic All Body");
    row("no protocol", {"api"}, 0, "\"api\"");
    for (const char *id : {"wave", "Com.Example", "com.example/..", "..", "com..wave", "com.example.", "com.-wave", "com.wave ", ""})
        row(qPrintable(QStringLiteral("id %1").arg(QLatin1String(id))), {"id"}, id, "\"id\" must be");
    row("long id", {"id"}, "com." + QString(80, QLatin1Char('a')), "\"id\" must be");
    row("device first", {"id"}, "con.example", "keeps for itself");
    row("device later", {"id"}, "example.lpt1.x", "keeps for itself");
    row("no name", {"name"}, "  ", "\"name\"");
    row("long name", {"name"}, QString(61, QLatin1Char('x')), "\"name\"");
    row("bad version", {"version"}, "1.0", "\"version\"");
    row("no English", {"description"}, QJsonObject{{"fr", "Salue."}}, "\"en\"");
    row("script address", {"homepage"}, "javascript:alert(1)", "\"homepage\"");
    row("file address", {"homepage"}, "file:///C:/x", "\"homepage\"");
    row("icon outside", {"icon"}, "../icon.png", "\"icon\"");
    row("no program", {"run"}, QJsonObject(), "\"program\"");
    row("batch file", {"run", "program"}, "wave.bat", "must be an .exe");
    row("program outside", {"run", "program"}, "../../Windows/System32/cmd.exe", "inside the extension");
    row("absolute program", {"run", "program"}, "C:/Windows/System32/cmd.exe", "inside the extension");
    row("bad argument", {"run", "arguments", 0}, 5, "\"arguments\"");
    row("unknown permission", {"permissions", 0}, "camera", "unknown permission \"camera\"");
    row("permissions not a list", {"permissions"}, "pose.read", "must be a list");
    row("bad key", {"settings", 0, "key"}, "1st", "setting 1: \"key\"");
    row("same key", {"settings", 1, "key"}, "hand", "two settings have the key \"hand\"");
    row("unknown type", {"settings", 0, "type"}, "colour", "setting 1: \"type\"");
    row("default not an option", {"settings", 0, "default"}, "both", "one of the options");
    row("same option", {"settings", 0, "options", 1, "value"}, "left", "appears twice");
    row("no options", {"settings", 0, "options"}, QJsonArray(), "\"options\"");
    row("range upside down", {"settings", 1, "min"}, 3, "setting 2: a number needs");
    row("no step", {"settings", 1, "step"}, "x", "\"step\" must be a number");
    row("toggle default", {"settings", 2, "default"}, "yes", "true or false");
    row("text default", {"settings", 3, "default"}, 1, "must be a text");
}

void ExtensionsTest::refusesBadManifests()
{
    QFETCH(QByteArray, json);
    QFETCH(QString, message);
    QString error;
    QVERIFY(!ExtensionManifest::parse(json, QStringLiteral("en"), kApp, &error));
    QVERIFY2(error.contains(message), qPrintable(error));
    QVERIFY(!ExtensionManifest::parse(json, QStringLiteral("en"), kApp, nullptr));
}

void ExtensionsTest::loadsFromAFolder()
{
    QString error;
    QVERIFY(ExtensionManifest::load(writeFolder(QStringLiteral("good"), goodManifest()), QStringLiteral("en"), kApp, &error));
    QVERIFY(!ExtensionManifest::load(m_dir.filePath(QStringLiteral("nothing")), QStringLiteral("en"), kApp, &error));
    QVERIFY(error.startsWith(QLatin1String("manifest.json: ")));
}

void ExtensionsTest::knowsSafePaths()
{
    for (const char *path : {"a.exe", "bin/a.exe", "a b/c-d_e.png", ".hidden/x", "console/x"})
        QVERIFY2(isSafeRelativePath(QString::fromLatin1(path)), path);
    for (const char *path : {"", "/a", "a/", "a//b", "../a", "a/../b", ".", "a/.", "C:/a", "a:b", "a\\b", "\\\\server\\a", "nul", "a/CON.txt",
                             "a./b", "a /b", "a\nb", "a?b", "a*"})
        QVERIFY2(!isSafeRelativePath(QString::fromLatin1(path)), path);
}

// ------------------------------------------------------------------ the channel

void ExtensionsTest::listensOnlyWhenStarted()
{
    ExtensionServer server;
    QVERIFY(server.url().isEmpty());
    QString error;
    QVERIFY2(server.start(&error), qPrintable(error));
    const QString url = server.url();
    QVERIFY(url.startsWith(QLatin1String("ws://127.0.0.1:")));
    QVERIFY(server.start(nullptr)); // already open: the same port
    QCOMPARE(server.url(), url);
    ExtensionServer other; // two copies of the app do not get in each other's way
    QVERIFY(other.start(nullptr));
    QVERIFY(other.url() != url);
}

void ExtensionsTest::welcomes()
{
    ExtensionServer server;
    QVERIFY(server.start(nullptr));
    server.setLanguage(QStringLiteral("fr"));
    // Less is allowed than the manifest asks for, and something that it does not ask for.
    const QString token = server.addExtension(manifest(), ExtensionPermission::PoseRead | ExtensionPermission::PoseWrite);
    QCOMPARE(token.size(), 64);
    QSignalSpy connected(&server, &ExtensionServer::connectedChanged);
    Extension extension(server.url());
    QVERIFY(extension.greet(token));
    const QJsonObject welcome = extension.received.first();
    QCOMPARE(welcome["extension"].toString(), QStringLiteral("com.example.wave"));
    QCOMPARE(welcome["app"].toString(), QStringLiteral("9.8.7"));
    QCOMPARE(welcome["language"].toString(), QStringLiteral("fr"));
    QCOMPARE(welcome["permissions"].toArray(), QJsonArray{"pose.read"}); // what both agree on
    QCOMPARE(welcome["settings"].toObject()["hand"].toString(), QStringLiteral("right"));
    QCOMPARE(welcome["bones"].toArray().size(), kBoneCount);
    QCOMPARE(welcome["expressions"].toArray().size(), 15);
    QCOMPARE(welcome["state"].toObject()["bodyMode"].toString(), QStringLiteral("fullBody"));
    QTRY_COMPARE(connected.size(), 1);
    QCOMPARE(connected[0][1].toBool(), true);
    extension.socket.close();
    QTRY_COMPARE(connected.size(), 2);
    QCOMPARE(connected[1][1].toBool(), false);
}

void ExtensionsTest::refusesStrangers()
{
    ExtensionServer server;
    QVERIFY(server.start(nullptr));
    const QString token = server.addExtension(manifest(), ExtensionPermission::PoseRead);
    const std::vector<std::pair<QJsonObject, const char *>> wrong = {
        {{{"type", "hello"}, {"api", 1}, {"token", QString(64, QLatin1Char('0'))}}, "bad_token"},
        {{{"type", "hello"}, {"api", 1}}, "bad_token"},
        {{{"type", "hello"}, {"api", 2}, {"token", token}}, "unsupported_api"},
        {{{"type", "subscribe"}, {"rate", 60}}, "hello_required"},
        {{}, "bad_message"}};
    for (const auto &[message, code] : wrong) {
        Extension stranger(server.url());
        QTRY_COMPARE(stranger.socket.state(), QAbstractSocket::ConnectedState);
        stranger.send(message);
        QTRY_VERIFY(stranger.closed());
        QCOMPARE(stranger.received.size(), 1);
        QCOMPARE(stranger.received[0]["code"].toString(), QLatin1String(code));
    }
    // Someone who says nothing is shown out as well.
    Extension silent(server.url());
    QTRY_COMPARE(silent.socket.state(), QAbstractSocket::ConnectedState);
    QTRY_VERIFY_WITH_TIMEOUT(silent.closed(), 8000);
    QCOMPARE(silent.received.last()["code"].toString(), QStringLiteral("hello_required"));
}

void ExtensionsTest::refusesWebPages()
{
    ExtensionServer server;
    QVERIFY(server.start(nullptr));
    for (const char *origin : {"https://example.com", "null", "http://localhost", "file://"}) {
        Extension page(server.url(), QString::fromLatin1(origin));
        QSignalSpy refused(&page.socket, &QWebSocket::errorOccurred);
        QSignalSpy connected(&page.socket, &QWebSocket::connected);
        QTRY_VERIFY2(!refused.isEmpty(), origin);
        QVERIFY2(connected.isEmpty(), origin);
    }
}

void ExtensionsTest::allowsOneConnectionPerToken()
{
    ExtensionServer server;
    QVERIFY(server.start(nullptr));
    const QString token = server.addExtension(manifest(), ExtensionPermission::PoseRead);
    Extension first(server.url());
    QVERIFY(first.greet(token));
    Extension second(server.url());
    QVERIFY(!second.greet(token));
    QCOMPARE(second.received.last()["code"].toString(), QStringLiteral("already_connected"));
    QTRY_VERIFY(second.closed());
    QVERIFY(!first.closed());
    // Reconnecting after leaving works.
    QSignalSpy connected(&server, &ExtensionServer::connectedChanged);
    first.socket.close();
    QTRY_COMPARE(connected.size(), 1);
    Extension again(server.url());
    QVERIFY(again.greet(token));
}

void ExtensionsTest::replacesAndRemoves()
{
    ExtensionServer server;
    QVERIFY(server.start(nullptr));
    const QString token = server.addExtension(manifest(), ExtensionPermission::PoseRead);
    const QString otherToken = server.addExtension(manifest("com.example.other"), ExtensionPermission::PoseRead);
    Extension extension(server.url()), other(server.url());
    QVERIFY(extension.greet(token) && other.greet(otherToken));
    const QString newToken = server.addExtension(manifest(), ExtensionPermission::PoseRead);
    QVERIFY(newToken != token);
    QTRY_VERIFY(extension.closed());
    QCOMPARE(extension.received.last()["type"].toString(), QStringLiteral("shutdown"));
    Extension late(server.url());
    QVERIFY(!late.greet(token));
    Extension updated(server.url());
    QVERIFY(updated.greet(newToken));
    server.removeExtension(QStringLiteral("com.example.wave"));
    QTRY_VERIFY(updated.closed());
    server.removeExtension(QStringLiteral("com.example.unknown"));
    QCOMPARE(other.codeFor({{"type", "subscribe"}, {"rate", 0}}), QStringLiteral("ok"));
}

void ExtensionsTest::enforcesPermissions()
{
    ExtensionServer server;
    QVERIFY(server.start(nullptr));
    QSignalSpy calibrate(&server, &ExtensionServer::calibrateRequested);
    const QJsonObject subscribe{{"type", "subscribe"}, {"rate", 60}};
    const QJsonObject command{{"type", "command"}, {"name", "calibrate"}};
    const QJsonObject setPose{{"type", "setPose"}, {"bones", QJsonObject()}};

    Extension nothing(server.url());
    QVERIFY(nothing.greet(server.addExtension(manifest("a.none", {}), {})));
    for (const QJsonObject &message : {subscribe, command, setPose})
        QCOMPARE(nothing.codeFor(message), QStringLiteral("permission_denied"));
    QCOMPARE(nothing.codeFor({{"type", "status"}, {"level", "ok"}, {"text", "Hi"}}), QStringLiteral("ok"));

    Extension reader(server.url());
    QVERIFY(reader.greet(server.addExtension(manifest("a.reader", {"pose.read"}), ExtensionPermission::PoseRead)));
    QCOMPARE(reader.codeFor(subscribe), QStringLiteral("ok"));
    QCOMPARE(reader.codeFor(command), QStringLiteral("permission_denied"));
    QCOMPARE(reader.codeFor(setPose), QStringLiteral("permission_denied"));

    Extension writer(server.url());
    QVERIFY(writer.greet(server.addExtension(manifest("a.writer", {"pose.write"}), ExtensionPermission::PoseWrite)));
    QCOMPARE(writer.codeFor(subscribe), QStringLiteral("permission_denied"));
    QCOMPARE(writer.codeFor(setPose), QStringLiteral("not_available")); // step 3 of the design

    QVERIFY(calibrate.isEmpty());
}

void ExtensionsTest::carriesOutCommands()
{
    ExtensionServer server;
    QVERIFY(server.start(nullptr));
    QList<BodyMode> modes;
    QList<bool> hands;
    connect(&server, &ExtensionServer::bodyModeRequested, this, [&](BodyMode mode) { modes << mode; });
    connect(&server, &ExtensionServer::handTrackingRequested, this, [&](bool on) { hands << on; });
    QSignalSpy calibrate(&server, &ExtensionServer::calibrateRequested);
    Extension extension(server.url());
    QVERIFY(extension.greet(server.addExtension(manifest(), ExtensionPermission::AppControl)));
    const auto command = [&](const char *name, const QJsonValue &value) {
        return extension.codeFor({{"type", "command"}, {"name", name}, {"value", value}});
    };
    for (const char *mode : {"seated", "fullBody", "toggle"})
        QCOMPARE(command("setBodyMode", mode), QStringLiteral("ok"));
    QTRY_COMPARE(modes, (QList<BodyMode>{BodyMode::Seated, BodyMode::FullBody, BodyMode::Seated}));
    QCOMPARE(command("setHandTracking", true), QStringLiteral("ok"));
    QCOMPARE(command("setHandTracking", "toggle"), QStringLiteral("ok"));
    QTRY_COMPARE(hands, (QList<bool>{true, false}));
    QCOMPARE(command("calibrate", {}), QStringLiteral("ok"));
    QTRY_COMPARE(calibrate.size(), 1);

    QCOMPARE(command("setBodyMode", "flying"), QStringLiteral("bad_value"));
    QCOMPARE(command("setHandTracking", 3), QStringLiteral("bad_value"));
    QCOMPARE(command("dance", {}), QStringLiteral("bad_value"));
    QCOMPARE(extension.codeFor({{"type", "dance"}}), QStringLiteral("unknown_type"));
    QCOMPARE(extension.codeFor({{"type", "hello"}}), QStringLiteral("bad_message"));
    QCOMPARE(extension.codeFor({{"kind", "x"}}), QStringLiteral("bad_message"));
    const qsizetype before = extension.received.size();
    extension.socket.sendTextMessage(QStringLiteral("not json"));
    QTRY_COMPARE(extension.received.size(), before + 1);
    QVERIFY(!extension.received.last().contains("id"));
}

void ExtensionsTest::tellsTheState()
{
    ExtensionServer server;
    QVERIFY(server.start(nullptr));
    Extension extension(server.url());
    QVERIFY(extension.greet(server.addExtension(manifest("a.none", {}), {}))); // needs no permission
    ExtensionServer::AppState state;
    server.setState(state); // nothing changed: nothing to say
    state.bodyMode = BodyMode::Seated;
    state.camera = QStringLiteral("running");
    server.setState(state);
    QTRY_COMPARE(extension.received.size(), 2);
    const QJsonObject told = extension.received.last()["state"].toObject();
    QCOMPARE(told, (QJsonObject{{"bodyMode", "seated"}, {"handTracking", true}, {"camera", "running"}}));
}

void ExtensionsTest::reportsStatus()
{
    ExtensionServer server;
    QVERIFY(server.start(nullptr));
    QList<std::pair<ExtensionStatus, QString>> reports;
    connect(&server, &ExtensionServer::statusReported, this,
            [&](const QString &, ExtensionStatus level, const QString &text) { reports.append({level, text}); });
    Extension extension(server.url());
    QVERIFY(extension.greet(server.addExtension(manifest(), {})));
    const auto status = [&](const char *level, const QString &text) {
        return extension.codeFor({{"type", "status"}, {"level", level}, {"text", text}});
    };
    QCOMPARE(status("ok", QStringLiteral("Two\nlines")), QStringLiteral("ok"));
    QCOMPARE(status("warning", QStringLiteral("Hm")), QStringLiteral("ok"));
    QCOMPARE(status("error", QStringLiteral("Oh")), QStringLiteral("ok"));
    QCOMPARE(status("great", QStringLiteral("x")), QStringLiteral("bad_value"));
    QCOMPARE(status("ok", QString(121, QLatin1Char('x'))), QStringLiteral("bad_value"));
    QTRY_COMPARE(reports.size(), 3);
    QCOMPARE(reports[0].second, QStringLiteral("Two lines"));
    QCOMPARE(reports[1].first, ExtensionStatus::Warning);
    QCOMPARE(reports[2].first, ExtensionStatus::Error);
}

void ExtensionsTest::sendsPoses()
{
    ExtensionServer server;
    QVERIFY(server.start(nullptr));
    HumanoidRig rig;
    rig.setLocalRotation(Bone::Head, QQuaternion::fromAxisAndAngle(0, 1, 0, 90));
    Expressions expressions;
    expressions.happy = 0.123456f;
    std::array<bool, kGateCount> tracked{};
    tracked[static_cast<size_t>(GatePart::LeftArm)] = true;

    Extension before(server.url()), after(server.url());
    QVERIFY(before.greet(server.addExtension(manifest("a.before"), ExtensionPermission::PoseRead)));
    QVERIFY(after.greet(server.addExtension(manifest("a.after"), ExtensionPermission::PoseRead)));
    server.publish(PoseStage::Tracked, rig, expressions, tracked, 1.0); // nobody asked yet
    for (const QJsonValue &rate : {QJsonValue(61), QJsonValue(-1), QJsonValue(1.5), QJsonValue("fast"), QJsonValue()})
        QCOMPARE(before.codeFor({{"type", "subscribe"}, {"rate", rate}}), QStringLiteral("bad_value"));
    QCOMPARE(before.codeFor({{"type", "subscribe"}, {"rate", 60}, {"stage", "raw"}}), QStringLiteral("bad_value"));
    QCOMPARE(before.codeFor({{"type", "subscribe"}, {"rate", 60}}), QStringLiteral("ok"));
    QCOMPARE(after.codeFor({{"type", "subscribe"}, {"rate", 60}, {"stage", "final"}}), QStringLiteral("ok"));

    server.publish(PoseStage::Tracked, rig, expressions, tracked, 2.0);
    QTRY_COMPARE(before.all("pose").size(), 1);
    rig.setLocalRotation(Bone::Head, QQuaternion());
    server.publish(PoseStage::Final, rig, expressions, tracked, 2.0);
    QTRY_COMPARE(after.all("pose").size(), 1);
    QCOMPARE(before.all("pose").size(), 1);

    const QJsonObject pose = before.all("pose").first();
    QCOMPARE(pose["stage"].toString(), QStringLiteral("tracked"));
    QCOMPARE(pose["time"].toDouble(), 2.0);
    QCOMPARE(pose["bones"].toObject().size(), kBoneCount);
    QCOMPARE(pose["bones"].toObject()["Head"].toArray(), (QJsonArray{0, 0.7071, 0, 0.7071}));
    QCOMPARE(pose["expressions"].toObject()["happy"].toDouble(), 0.1235);
    QCOMPARE(pose["hips"].toArray()[1].toDouble(), 0.95);
    QCOMPARE(pose["tracking"].toObject()["LeftArm"].toBool(), true);
    QCOMPARE(pose["tracking"].toObject()["RightArm"].toBool(true), false);
    QCOMPARE(after.all("pose").first()["bones"].toObject()["Head"].toArray(), (QJsonArray{0, 0, 0, 1}));

    QCOMPARE(before.codeFor({{"type", "subscribe"}, {"rate", 0}}), QStringLiteral("ok"));
    server.publish(PoseStage::Tracked, rig, expressions, tracked, 3.0);
    QTest::qWait(50);
    QCOMPARE(before.all("pose").size(), 1);
}

void ExtensionsTest::keepsToTheRate()
{
    ExtensionServer server;
    QVERIFY(server.start(nullptr));
    Extension fast(server.url()), slow(server.url());
    QVERIFY(fast.greet(server.addExtension(manifest("a.fast"), ExtensionPermission::PoseRead)));
    QVERIFY(slow.greet(server.addExtension(manifest("a.slow"), ExtensionPermission::PoseRead)));
    QCOMPARE(fast.codeFor({{"type", "subscribe"}, {"rate", 60}}), QStringLiteral("ok"));
    QCOMPARE(slow.codeFor({{"type", "subscribe"}, {"rate", 10}}), QStringLiteral("ok"));
    // Two seconds of the app's clock, one tick every 16 ms; each is delivered before the next.
    for (int tick = 0; tick < 125; ++tick) {
        const double time = 100.0 + tick * 0.016;
        const qsizetype had = fast.received.size() + slow.received.size();
        server.publish(PoseStage::Tracked, HumanoidRig(), Expressions(), {}, time);
        (void)QTest::qWaitFor([&] { return fast.received.size() + slow.received.size() > had; }, 20);
    }
    QTRY_COMPARE_GE(fast.all("pose").size(), 119);
    QCOMPARE_LE(fast.all("pose").size(), 121);
    QCOMPARE_GE(slow.all("pose").size(), 19);
    QCOMPARE_LE(slow.all("pose").size(), 21);
}

void ExtensionsTest::limitsMessages()
{
    ExtensionServer server;
    QVERIFY(server.start(nullptr));
    QSignalSpy reports(&server, &ExtensionServer::statusReported);
    Extension extension(server.url());
    QVERIFY(extension.greet(server.addExtension(manifest(), {})));
    QTest::qWait(1100); // a fresh second: hello counts too
    for (int i = 0; i < 300; ++i)
        extension.send({{"type", "status"}, {"level", "ok"}, {"text", "x"}});
    QTRY_COMPARE(extension.all("error").size(), 1);
    QCOMPARE(extension.all("error").first()["code"].toString(), QStringLiteral("rate_limited"));
    QTRY_COMPARE(reports.size(), 120);
    QTest::qWait(1100); // the next second counts anew
    QCOMPARE(extension.codeFor({{"type", "status"}, {"level", "ok"}, {"text", "y"}}), QStringLiteral("ok"));

    extension.socket.sendTextMessage(QString(65 * 1024, QLatin1Char('x')));
    QTRY_VERIFY(extension.closed());
    QCOMPARE(extension.received.last()["code"].toString(), QStringLiteral("message_too_large"));
}

void ExtensionsTest::skipsPosesForASlowReader()
{
    ExtensionServer server;
    QVERIFY(server.start(nullptr));
    const QString token = server.addExtension(manifest(), ExtensionPermission::PoseRead);
    // A program that says hello, subscribes, and never reads again: a plain socket with a tiny buffer.
    QTcpSocket socket;
    socket.setReadBufferSize(1024);
    const QUrl url(server.url());
    socket.connectToHost(url.host(), static_cast<quint16>(url.port()));
    QTRY_COMPARE(socket.state(), QAbstractSocket::ConnectedState);
    socket.write("GET / HTTP/1.1\r\nHost: 127.0.0.1\r\nUpgrade: websocket\r\nConnection: Upgrade\r\n"
                 "Sec-WebSocket-Key: dGhlIHNhbXBsZSBub25jZQ==\r\nSec-WebSocket-Version: 13\r\n\r\n");
    QTRY_VERIFY(socket.bytesAvailable() > 0);
    const auto frame = [&](const QJsonObject &message) { // one masked text frame, with a mask of zeros
        const QByteArray payload = QJsonDocument(message).toJson(QJsonDocument::Compact);
        QVERIFY(payload.size() < 126); // the length fits in the second byte
        QByteArray data("\x81", 1);
        data.append(static_cast<char>(0x80 | payload.size()));
        socket.write(data.append(4, '\0').append(payload));
    };
    QSignalSpy connected(&server, &ExtensionServer::connectedChanged);
    frame({{"type", "hello"}, {"api", 1}, {"token", token}});
    QTRY_COMPARE(connected.size(), 1);
    frame({{"type", "subscribe"}, {"rate", 60}});

    // 40 seconds of poses are about 7 MB. All of them would sit in memory without the limit.
    Extension reader(server.url());
    QVERIFY(reader.greet(server.addExtension(manifest("a.reader"), ExtensionPermission::PoseRead)));
    QCOMPARE(reader.codeFor({{"type", "subscribe"}, {"rate", 60}}), QStringLiteral("ok"));
    constexpr int kPoses = 2400;
    for (int i = 0; i < kPoses; ++i) {
        const qsizetype had = reader.received.size();
        server.publish(PoseStage::Tracked, HumanoidRig(), Expressions(), {}, 1.0 + i / 60.0);
        // The other one is not held up. (Without qWaitFor(), which sleeps 10 ms between two looks.)
        for (const QDeadlineTimer deadline(5000); reader.received.size() == had && !deadline.hasExpired();)
            QCoreApplication::processEvents();
        QVERIFY(reader.received.size() > had);
    }
    // Now it reads everything that was kept for it.
    socket.setReadBufferSize(0);
    qint64 total = 0;
    qint64 last = -1;
    while (total != last) {
        last = total;
        QTest::qWait(200);
        total += socket.readAll().size();
    }
    const qint64 whole = kPoses * static_cast<qint64>(QJsonDocument(reader.received.last()).toJson(QJsonDocument::Compact).size());
    QVERIFY2(total < whole / 2, qPrintable(QStringLiteral("%1 of %2 bytes were kept").arg(total).arg(whole)));
    QVERIFY(total > 0);
}

void ExtensionsTest::saysGoodbye()
{
    auto server = std::make_unique<ExtensionServer>();
    QVERIFY(server->start(nullptr));
    const QString url = server->url();
    Extension extension(url);
    QVERIFY(extension.greet(server->addExtension(manifest(), {})));
    server.reset();
    QTRY_VERIFY(extension.closed());
    QCOMPARE(extension.received.last()["type"].toString(), QStringLiteral("shutdown"));
    Extension late(url);
    QSignalSpy refused(&late.socket, &QWebSocket::errorOccurred);
    QTRY_VERIFY(!refused.isEmpty());
}

VMAB_TEST_MAIN(ExtensionsTest)
#include "tst_extensions.moc"
