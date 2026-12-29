// The AI control extension from the store: installed and started like any other, then used over MCP as Claude
// Code and Codex do (HTTP) and as the Claude app does (its own copy of the program, on standard input).
#include "TestSupport.h"

#include "app/Theme.h"
#include "extensions/ExtensionManager.h"
#include "extensions/ExtensionPackage.h"
#include "extensions/ExtensionServer.h"
#include "extensions/StoreDialog.h"

#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QNetworkAccessManager>
#include <QNetworkProxy>
#include <QNetworkReply>
#include <QProcess>
#include <QRegularExpression>
#include <QSettings>
#include <QSignalSpy>
#include <QTcpServer>
#include <QUrl>

#include <algorithm>
#include <functional>
#include <optional>
#include <utility>

using namespace TestSupport;

namespace {

const QString kId = QStringLiteral("com.vmagicallbody.mcp-server");
constexpr const char *kModern = "2026-07-28";
constexpr const char *kEarlier = "2025-06-18";
constexpr int kAnswerMs = 20'000;

quint16 freePort()
{
    QTcpServer server;
    server.listen(QHostAddress::LocalHost);
    return server.serverPort();
}

struct Reply
{
    int status = 0;
    QJsonObject json;
    QByteArray challenge;

    QJsonObject result() const { return json["result"].toObject(); }
    int error() const { return json["error"].toObject()["code"].toInt(); }
    QJsonObject content(int index = 0) const { return result()["content"].toArray().at(index).toObject(); }
    QString text() const { return content()["text"].toString(); }
    QJsonObject answer() const { return QJsonDocument::fromJson(text().toUtf8()).object(); } // of a tool
    bool failed() const { return result()["isError"].toBool(); }
};

using Headers = QList<std::pair<QByteArray, QByteArray>>;

QJsonObject rpc(const char *method, const QJsonObject &params = {}, const QJsonValue &id = 1)
{
    return {{"jsonrpc", "2.0"}, {"id", id}, {"method", method}, {"params", params}};
}

QByteArray compact(const QJsonObject &object) { return QJsonDocument(object).toJson(QJsonDocument::Compact); }

} // namespace

class McpServerTest : public QObject
{
    Q_OBJECT

private slots:
    void initTestCase();
    void cleanupTestCase();

    void needsAKey();
    void showsHowToSetItUp();
    void letsOnlyTheKeyIn();
    void speaksTheEarlierProtocol();
    void speaksTheNewProtocol();
    void refusesWhatItDoesNotKnow_data();
    void refusesWhatItDoesNotKnow();
    void toolsAreDescribed();
    void passesRequestsOn();
    void returnsPictures();
    void waitsForTheCamera();
    void readsThePose();
    void posesTheAvatar();
    void animatesTheAvatar();
    void refusesBadPoses_data();
    void refusesBadPoses();
    void worksForTheClaudeApp();
    void theOldKeyStopsWorking();
    void movesToAnotherPort();
    void saysWhenThePortIsTaken();
    void bridgeWithoutTheApp();

private:
    struct Asked { QString name; QJsonObject arguments; };

    Reply post(const QByteArray &body, const Headers &headers, const QByteArray &verb = "POST", const char *path = "/mcp");
    Headers withKey(const Headers &more = {}) const
    {
        Headers all{{"Authorization", "Bearer " + m_key.toUtf8()}};
        return all + more;
    }
    Reply call(const char *tool, const QJsonObject &arguments = {})
    {
        return post(compact(rpc("tools/call", {{"name", tool}, {"arguments", arguments}})), withKey({{"MCP-Protocol-Version", kEarlier}}));
    }
    // Presses a button on the extension's card and returns the guide that it shows.
    std::optional<ExtensionGuide> press(const char *button);
    const ExtensionManager::Info &info() const { return *m_manager->find(kId); }
    // Runs the app's clock until the avatar's pose is as `arrived` wants it.
    bool moves(const std::function<bool(const HumanoidRig &, const Expressions &)> &arrived);

    QTemporaryDir m_dir;
    std::unique_ptr<ExtensionServer> m_server;
    std::unique_ptr<ExtensionManager> m_manager;
    QNetworkAccessManager m_network;
    quint16 m_port = 0;
    QString m_key;
    QList<Asked> m_asked;
    std::function<ExtensionAnswer(const QString &, const QJsonObject &)> m_answer;
};

void McpServerTest::initTestCase()
{
    m_network.setProxy(QNetworkProxy::NoProxy);
    m_server = std::make_unique<ExtensionServer>();
    m_server->setRequestHandler([this](const QString &id, const QString &name, const QJsonObject &arguments) -> ExtensionAnswer {
        if (id != kId)
            return {{}, QStringLiteral("who is this?")};
        m_asked.append({name, arguments});
        return m_answer ? m_answer(name, arguments) : ExtensionAnswer{{{"echo", name}}};
    });
    m_manager = std::make_unique<ExtensionManager>(
        *m_server, QStringLiteral("en"),
        ExtensionManager::Folders{m_dir.filePath("programs"), m_dir.filePath("data"), m_dir.filePath("logs")});
    m_manager->start(ExtensionManager::Launch::Start);

    QString error;
    auto package = ExtensionPackage::open(StoreDialog::standardFolder() + QStringLiteral("/mcp-server.vmabext"), QStringLiteral("en"),
                                          QVersionNumber(0, 4, 0), &error);
    QVERIFY2(package, qPrintable(error));
    const ExtensionPermissions all = ExtensionPermission::PoseRead | ExtensionPermission::PoseWrite | ExtensionPermission::AppManage;
    QCOMPARE(package->manifest().permissions, all);
    QVERIFY(!package->icon().isNull());
    QSignalSpy installed(m_manager.get(), &ExtensionManager::installed);
    m_manager->install(std::move(package));
    QVERIFY(installed.wait(kAnswerMs));
    QVERIFY2(installed.first().at(1).toString().isEmpty(), qPrintable(installed.first().at(1).toString()));
    m_port = freePort(); // the usual one may be in use by the user's own app
    m_manager->setSetting(kId, QStringLiteral("port"), m_port);
    QTRY_VERIFY_WITH_TIMEOUT(info().report.contains(QLatin1String("Generate key")), kAnswerMs);
}

void McpServerTest::cleanupTestCase()
{
    m_manager.reset();
    m_server.reset();
}

Reply McpServerTest::post(const QByteArray &body, const Headers &headers, const QByteArray &verb, const char *path)
{
    QNetworkRequest request(QUrl(QStringLiteral("http://127.0.0.1:%1%2").arg(m_port).arg(QLatin1String(path))));
    request.setTransferTimeout(kAnswerMs);
    request.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");
    request.setRawHeader("Accept", "application/json, text/event-stream");
    for (const auto &[name, value] : headers)
        request.setRawHeader(name, value);
    const std::unique_ptr<QNetworkReply> reply(m_network.sendCustomRequest(request, verb, body));
    if (!QTest::qWaitFor([&] { return reply->isFinished(); }, kAnswerMs))
        return {};
    return {reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt(), QJsonDocument::fromJson(reply->readAll()).object(),
            reply->rawHeader("WWW-Authenticate")};
}

std::optional<ExtensionGuide> McpServerTest::press(const char *button)
{
    std::optional<ExtensionGuide> guide;
    const auto connection = connect(m_server.get(), &ExtensionServer::guideOffered, this,
                                    [&](const QString &, const ExtensionGuide &offered) { guide = offered; });
    m_manager->pressAction(kId, QLatin1String(button));
    (void)QTest::qWaitFor([&] { return guide.has_value(); }, kAnswerMs);
    disconnect(connection);
    return guide;
}

bool McpServerTest::moves(const std::function<bool(const HumanoidRig &, const Expressions &)> &arrived)
{
    return QTest::qWaitFor([&] {
        HumanoidRig rig;
        Expressions expressions;
        m_server->applyOverrides(rig, expressions, 1.0f / 60.0f);
        return arrived(rig, expressions);
    }, 5000);
}

// ------------------------------------------------------------------ the key

void McpServerTest::needsAKey()
{
    QCOMPARE(info().level, ExtensionStatus::Warning);
    for (const Headers &headers : {Headers{}, Headers{{"Authorization", "Bearer "}}, Headers{{"Authorization", "Bearer null"}}})
        QCOMPARE(post(compact(rpc("ping")), headers).status, 401);
}

void McpServerTest::showsHowToSetItUp()
{
    const auto guide = press("generateKey");
    QVERIFY(guide);
    m_key = guide->secret;
    QVERIFY(QRegularExpression(QStringLiteral("^vmab_[0-9a-f]{64}$")).match(m_key).hasMatch());
    QTRY_VERIFY(info().report.contains(QString::number(m_port)));
    QCOMPARE(info().level, ExtensionStatus::Ok);

    const QString url = QStringLiteral("http://127.0.0.1:%1/mcp").arg(m_port);
    QStringList titles;
    for (const ExtensionGuide::Page &page : guide->pages) {
        titles << page.title;
        const auto complete = [&](const ExtensionGuide::Step &step) { return step.code.contains(m_key) && step.code.contains(url); };
        if (page.title != guide->pages.last().title)
            QVERIFY2(std::ranges::any_of(page.steps, complete), qPrintable(page.title));
        for (const ExtensionGuide::Step &step : page.steps)
            QVERIFY(!guide->hidden(step.code).contains(m_key));
    }
    QCOMPARE(titles, (QStringList{"Claude Code", "Claude app: Code", "Claude Desktop", "Codex", "Other programs"}));
    // Without the command claude, the first page leads to the second. What that says to put after the first { of
    // the settings file leaves the file whole.
    QVERIFY(guide->pages[0].steps[0].text.contains(titles[1]));
    QString settings = QStringLiteral("{\n  \"numStartups\": 3,\n  \"projects\": { \"C:/a\": { \"mcpServers\": {} } }\n}\n");
    settings.insert(1, guide->pages[1].steps[1].code);
    const QJsonObject merged = QJsonDocument::fromJson(settings.toUtf8()).object();
    QCOMPARE(merged.keys(), (QStringList{"mcpServers", "numStartups", "projects"}));
    const QJsonObject server = merged["mcpServers"].toObject()["vmagicallbody"].toObject();
    QCOMPARE(server["type"].toString(), QStringLiteral("http"));
    QCOMPARE(server["url"].toString(), url);
    QCOMPARE(server["headers"].toObject()["Authorization"].toString(), QStringLiteral("Bearer ") + m_key);
    // The other button shows the same key again. It is saved, but not so that it can be read.
    QCOMPARE(press("setup")->secret, m_key);
    QFile saved(m_dir.filePath("data/") + kId + QStringLiteral("/key.bin"));
    QVERIFY(saved.open(QIODevice::ReadOnly));
    QVERIFY(!saved.readAll().contains(m_key.toUtf8()));
}

void McpServerTest::letsOnlyTheKeyIn()
{
    const QByteArray ping = compact(rpc("ping"));
    QCOMPARE(post(ping, withKey()).status, 200);
    const Reply none = post(ping, {});
    QCOMPARE(none.status, 401);
    QCOMPARE(none.challenge, "Bearer");
    QCOMPARE(post(ping, {{"Authorization", "Bearer " + m_key.toUtf8() + "0"}}).status, 401);
    QCOMPARE(post(ping, {{"Authorization", "Basic " + m_key.toUtf8()}}).status, 401);
    for (const char *origin : {"https://example.com", "null", "http://localhost"}) // web pages, even with the key
        QCOMPARE(post(ping, withKey({{"Origin", origin}})).status, 403);
    QCOMPARE(post(ping, withKey({{"Host", "example.com"}})).status, 403);
    QCOMPARE(post(ping, withKey(), "POST", "/").status, 404);
    QCOMPARE(post({}, withKey(), "GET").status, 405);
    QCOMPARE(post({}, withKey(), "DELETE").status, 405);
}

// ------------------------------------------------------------------ the protocol

void McpServerTest::speaksTheEarlierProtocol()
{
    const auto greet = [this](const char *version) {
        return post(compact(rpc("initialize", {{"protocolVersion", version}, {"capabilities", QJsonObject()},
                                               {"clientInfo", QJsonObject{{"name", "test"}, {"version", "1"}}}})), withKey());
    };
    const QJsonObject hello = greet(kEarlier).result();
    QCOMPARE(hello["protocolVersion"].toString(), QLatin1String(kEarlier));
    QCOMPARE(hello["serverInfo"].toObject()["name"].toString(), QStringLiteral("vmagicallbody"));
    QVERIFY(hello["capabilities"].toObject().contains("tools"));
    QVERIFY(hello["instructions"].toString().contains(QLatin1String("T-pose")));
    QCOMPARE(greet("1999-01-01").result()["protocolVersion"].toString(), QStringLiteral("2025-11-25"));

    const Reply noted = post(R"({"jsonrpc":"2.0","method":"notifications/initialized"})", withKey());
    QCOMPARE(noted.status, 202);
    QVERIFY(noted.json.isEmpty());
    const Reply list = post(compact(rpc("tools/list", {}, "a")), withKey({{"MCP-Protocol-Version", kEarlier}}));
    QCOMPARE(list.json["id"].toString(), QStringLiteral("a"));
    QVERIFY(list.result()["tools"].toArray().size() > 10);
    QVERIFY(!list.result().contains("resultType"));
}

void McpServerTest::speaksTheNewProtocol()
{
    const QJsonObject meta{{"io.modelcontextprotocol/protocolVersion", kModern}, {"io.modelcontextprotocol/clientCapabilities", QJsonObject()}};
    const auto headers = [this](const char *method, const Headers &more = {}) {
        return withKey(Headers{{"MCP-Protocol-Version", kModern}, {"Mcp-Method", method}} + more);
    };
    const QJsonObject found = post(compact(rpc("server/discover", {{"_meta", meta}})), headers("server/discover")).result();
    QVERIFY(found["supportedVersions"].toArray().contains(kModern));
    QCOMPARE(found["resultType"].toString(), QStringLiteral("complete"));
    QVERIFY(found["ttlMs"].toInt() > 0);
    const QJsonObject list = post(compact(rpc("tools/list", {{"_meta", meta}})), headers("tools/list")).result();
    QVERIFY(list["tools"].toArray().size() > 10);
    QCOMPARE(list["cacheScope"].toString(), QStringLiteral("public"));

    const QByteArray status = compact(rpc("tools/call", {{"_meta", meta}, {"name", "get_status"}}));
    const Reply called = post(status, headers("tools/call", {{"Mcp-Name", "get_status"}}));
    QCOMPARE(called.answer()["echo"].toString(), QStringLiteral("getStatus"));
    QCOMPARE(called.result()["resultType"].toString(), QStringLiteral("complete"));
    // The headers must say the same as the message.
    QCOMPARE(post(status, headers("tools/call", {{"Mcp-Name", "reset"}})).error(), -32020);
    QCOMPARE(post(status, headers("tools/list")).error(), -32020);
    // This version has no "initialize".
    const Reply gone = post(compact(rpc("initialize", {{"_meta", meta}})), headers("initialize"));
    QCOMPARE(gone.status, 404);
    QCOMPARE(gone.error(), -32601);
}

void McpServerTest::refusesWhatItDoesNotKnow_data()
{
    QTest::addColumn<QByteArray>("body");
    QTest::addColumn<QByteArray>("version");
    QTest::addColumn<int>("status");
    QTest::addColumn<int>("code");
    QTest::newRow("not json") << QByteArray("{oops") << QByteArray() << 400 << -32700;
    QTest::newRow("nothing") << QByteArray() << QByteArray() << 400 << -32600;
    QTest::newRow("several at once") << QByteArray(R"([{"jsonrpc":"2.0","id":1,"method":"ping"}])") << QByteArray() << 400 << -32600;
    QTest::newRow("not JSON-RPC") << QByteArray(R"({"id":1,"method":"ping"})") << QByteArray() << 400 << -32600;
    QTest::newRow("no method") << QByteArray(R"({"jsonrpc":"2.0","id":1})") << QByteArray() << 400 << -32600;
    QTest::newRow("odd id") << QByteArray(R"({"jsonrpc":"2.0","id":[1],"method":"ping"})") << QByteArray() << 400 << -32600;
    QTest::newRow("odd params") << QByteArray(R"({"jsonrpc":"2.0","id":1,"method":"ping","params":[1]})") << QByteArray() << 400 << -32602;
    QTest::newRow("unknown method") << compact(rpc("resources/list")) << QByteArray() << 200 << -32601;
    QTest::newRow("unknown tool") << compact(rpc("tools/call", {{"name", "format_disk"}})) << QByteArray() << 200 << -32602;
    QTest::newRow("odd arguments") << compact(rpc("tools/call", {{"name", "get_status"}, {"arguments", 5}})) << QByteArray() << 200 << -32602;
    QTest::newRow("unknown version") << compact(rpc("ping")) << QByteArray("2030-01-01") << 400 << -32022;
    QTest::newRow("version without its fields") << compact(rpc("tools/list")) << QByteArray(kModern) << 400 << -32602;
}

void McpServerTest::refusesWhatItDoesNotKnow()
{
    QFETCH(const QByteArray, body);
    QFETCH(const QByteArray, version);
    const Reply reply = post(body, version.isEmpty() ? withKey() : withKey({{"MCP-Protocol-Version", version}}));
    QTEST(reply.status, "status");
    QTEST(reply.error(), "code");
}

void McpServerTest::toolsAreDescribed()
{
    const QJsonArray tools = post(compact(rpc("tools/list")), withKey()).result()["tools"].toArray();
    const std::function<bool(const QJsonValue &)> complete = [&](const QJsonValue &value) { // nothing left to fill in
        if (value.isArray())
            return std::ranges::all_of(value.toArray(), complete);
        const QJsonObject object = value.toObject();
        return !object.contains("use") && std::ranges::all_of(object, complete);
    };
    QStringList names;
    for (const QJsonValue &tool : tools) {
        const QString name = tool["name"].toString();
        QVERIFY2(!names.contains(name), qPrintable(name));
        names << name;
        QVERIFY2(!tool["title"].toString().isEmpty() && tool["description"].toString().size() > 20, qPrintable(name));
        QCOMPARE(tool["inputSchema"]["type"].toString(), QStringLiteral("object"));
        for (const char *hint : {"readOnlyHint", "destructiveHint", "openWorldHint"}) // without one, clients assume the worst
            QVERIFY2(tool["annotations"].toObject().contains(QLatin1String(hint)), qPrintable(name));
        const QJsonObject parameters = tool["inputSchema"]["properties"].toObject();
        for (auto it = parameters.begin(); it != parameters.end(); ++it)
            QVERIFY2(!it.value().toObject()["description"].toString().isEmpty(), qPrintable(name + QLatin1Char('.') + it.key()));
        QVERIFY2(complete(tool), qPrintable(name));
        // Each one is really there: an unknown one would be answered with "There is no tool".
        if (name != QLatin1String("get_pose")) // needs the app's clock
            QVERIFY2(!call(name.toUtf8()).text().startsWith(QLatin1String("There is no tool")), qPrintable(name));
    }
}

// ------------------------------------------------------------------ the tools

void McpServerTest::passesRequestsOn()
{
    m_asked.clear();
    QCOMPARE(call("set_view", {{"turn", 30}, {"zoom", 150.5}}).answer()["echo"].toString(), QStringLiteral("setView"));
    QCOMPARE(m_asked.last().arguments, (QJsonObject{{"turn", 30}, {"zoom", 150.5}}));
    call("change_settings", {{"settings", QJsonObject{{"face.happy", true}, {"appearance.font", "Ünï"}}}});
    QCOMPARE(m_asked.last().name, QStringLiteral("setSettings"));
    QCOMPARE(m_asked.last().arguments["values"].toObject(), (QJsonObject{{"face.happy", true}, {"appearance.font", "Ünï"}}));

    m_answer = [](const QString &, const QJsonObject &) -> ExtensionAnswer {
        return {{{"settings", QJsonArray{QJsonObject{{"key", "face.happy"}}, QJsonObject{{"key", "idle.breathing"}}}}}};
    };
    const auto reset = qScopeGuard([this] { m_answer = {}; });
    QCOMPARE(call("get_settings").answer()["settings"].toArray().size(), 2);
    QCOMPARE(call("get_settings", {{"group", "idle"}}).answer()["settings"].toArray().size(), 1);
    QVERIFY(call("get_settings", {{"group", "nose"}}).failed());

    m_answer = [](const QString &, const QJsonObject &) -> ExtensionAnswer { return {{}, QStringLiteral("no avatar is open")}; };
    const Reply refused = call("set_view", {{"turn", 1}});
    QVERIFY(refused.failed());
    QCOMPARE(refused.text(), QStringLiteral("VMagic All Body says: no avatar is open"));
}

void McpServerTest::returnsPictures()
{
    m_answer = [](const QString &, const QJsonObject &) -> ExtensionAnswer { return {{{"png", "AAEC"}, {"width", 3}, {"height", 4}}}; };
    const auto reset = qScopeGuard([this] { m_answer = {}; });
    const Reply picture = call("take_picture", {{"size", 100}});
    QCOMPARE(picture.content(), (QJsonObject{{"type", "image"}, {"data", "AAEC"}, {"mimeType", "image/png"}}));
    QVERIFY(picture.content(1)["text"].toString().contains(QLatin1String("3 x 4")));
}

void McpServerTest::waitsForTheCamera()
{
    int polls = 0;
    m_answer = [&polls](const QString &name, const QJsonObject &) -> ExtensionAnswer {
        polls += name == QLatin1String("getStatus") ? 1 : 0;
        return {{{"camera", QJsonObject{{"state", polls < 3 ? "starting" : "running"}}}, {"problems", QJsonArray()}, {"more", 1}}};
    };
    const auto reset = qScopeGuard([this] { m_answer = {}; });
    const QJsonObject camera = call("set_camera", {{"on", true}}).answer();
    QCOMPARE(camera["camera"]["state"].toString(), QStringLiteral("running"));
    QCOMPARE(polls, 3);
    QVERIFY(!camera.contains("more"));
}

void McpServerTest::readsThePose()
{
    HumanoidRig rig;
    rig.setLocalRotation(Bone::Head, QQuaternion::fromAxisAndAngle(0, 1, 0, 25));
    Expressions expressions;
    expressions.happy = 0.5f;
    QTimer clock; // the app sends poses while someone wants them
    double time = 0.0;
    connect(&clock, &QTimer::timeout, this, [&] {
        time += 0.016;
        for (const PoseStage stage : {PoseStage::Tracked, PoseStage::Final})
            m_server->publish(stage, rig, expressions, std::array<bool, kGateCount>{}, time);
    });
    clock.start(16);
    const QJsonObject pose = call("get_pose").answer();
    QCOMPARE(pose["stage"].toString(), QStringLiteral("final"));
    QCOMPARE(pose["bones"]["Head"].toArray(), (QJsonArray{0, 25, 0}));
    QCOMPARE(pose["expressions"]["happy"].toDouble(), 0.5);
    QVERIFY(!pose["bones"].toObject().contains("LeftIndexProximal") && pose["bones"].toObject().contains("LeftHand"));
    const QJsonObject tracked = call("get_pose", {{"stage", "tracked"}, {"fingers", true}}).answer();
    QCOMPARE(tracked["stage"].toString(), QStringLiteral("tracked"));
    QCOMPARE(tracked["bones"].toObject().size(), 52);
    QVERIFY(call("get_pose", {{"stage", "asleep"}}).failed());
}

void McpServerTest::posesTheAvatar()
{
    const Reply posed = call("set_pose", {{"bones", QJsonObject{{"RightUpperArm", QJsonArray{0, 0, 70}}, {"Head", QJsonArray{10, 20, 30}}}},
                                          {"expressions", QJsonObject{{"happy", 1}}}, {"seconds", 1.5}});
    QVERIFY2(!posed.failed(), qPrintable(posed.text()));
    // X first, then Y, then Z, about the axes of the parent.
    const QQuaternion head = QQuaternion::fromAxisAndAngle(0, 0, 1, 30) * QQuaternion::fromAxisAndAngle(0, 1, 0, 20) * QQuaternion::fromAxisAndAngle(1, 0, 0, 10);
    const QQuaternion arm = QQuaternion::fromAxisAndAngle(0, 0, 1, 70);
    const auto near = [](const QQuaternion &a, const QQuaternion &b) { return std::abs(QQuaternion::dotProduct(a, b)) > 0.9999f; };
    QVERIFY(moves([&](const HumanoidRig &rig, const Expressions &e) {
        return near(rig.localRotation(Bone::Head), head) && near(rig.localRotation(Bone::RightUpperArm), arm) && e.happy > 0.99f;
    }));
    // It ends by itself.
    QVERIFY(moves([&](const HumanoidRig &rig, const Expressions &e) { return near(rig.localRotation(Bone::Head), {}) && e.happy < 0.01f; }));
    // Or when it is told to.
    call("set_pose", {{"bones", QJsonObject{{"Neck", QJsonArray{0, 0, 40}}}}, {"seconds", 600}});
    QVERIFY(moves([&](const HumanoidRig &rig, const Expressions &) { return !near(rig.localRotation(Bone::Neck), {}); }));
    QVERIFY(!call("release_pose").failed());
    QVERIFY(moves([&](const HumanoidRig &rig, const Expressions &) { return near(rig.localRotation(Bone::Neck), {}); }));
}

void McpServerTest::animatesTheAvatar()
{
    const auto frame = [](double at, double degrees) {
        return QJsonObject{{"at", at}, {"bones", QJsonObject{{"LeftLowerArm", QJsonArray{0, 0, degrees}}}}};
    };
    const Reply played = call("play_animation", {{"keyframes", QJsonArray{frame(0, 0), frame(0.4, 80), frame(0.8, 0)}}, {"loops", 2}});
    QVERIFY2(!played.failed(), qPrintable(played.text()));
    QCOMPARE(played.answer()["seconds"].toDouble(), 1.6);
    const auto bent = [](const HumanoidRig &rig, const Expressions &) { return rig.localRotation(Bone::LeftLowerArm).z() > 0.45f; };
    const auto straight = [](const HumanoidRig &rig, const Expressions &) { return rig.localRotation(Bone::LeftLowerArm).z() < 0.2f; };
    QVERIFY(moves(bent) && moves(straight) && moves(bent) && moves(straight));
}

void McpServerTest::refusesBadPoses_data()
{
    QTest::addColumn<QByteArray>("tool");
    QTest::addColumn<QByteArray>("arguments");
    QTest::addColumn<QString>("says");
    const auto row = [](const char *name, const char *tool, const char *arguments, const char *says) {
        QTest::newRow(name) << QByteArray(tool) << QByteArray(arguments) << QString::fromLatin1(says);
    };
    row("nothing", "set_pose", R"({})", "at least one");
    row("unknown bone", "set_pose", R"({"bones":{"Tail":[0,0,0]}})", "RightUpperArm");
    row("hips", "set_pose", R"({"bones":{"Hips":[0,0,0]}})", "offset");
    row("two angles", "set_pose", R"({"bones":{"Head":[0,0]}})", "degrees");
    row("angles of text", "set_pose", R"({"bones":{"Head":["a",0,0]}})", "degrees");
    row("bones as a list", "set_pose", R"({"bones":[1]})", "must be an object");
    row("unknown expression", "set_pose", R"({"expressions":{"smug":1}})", "browUpLeft");
    row("expression of text", "set_pose", R"({"expressions":{"happy":"very"}})", "a number");
    row("too long", "set_pose", R"({"bones":{"Head":[0,0,0]},"seconds":601})", "from 0.1 to 600");
    row("odd mode", "set_pose", R"({"bones":{"Head":[0,0,0]},"mode":"mix"})", "replace");
    row("odd weight", "set_pose", R"({"bones":{"Head":[0,0,0]},"weight":2})", "from 0 to 1");
    row("odd offset", "set_pose", R"({"offset":[0,1]})", "metres");
    row("one keyframe", "play_animation", R"({"keyframes":[{"at":0}]})", "2 to 200");
    row("late start", "play_animation", R"({"keyframes":[{"at":1},{"at":2}]})", "must be 0 in the first");
    row("backwards", "play_animation", R"({"keyframes":[{"at":0},{"at":2},{"at":1}]})", "grow");
    row("no time", "play_animation", R"({"keyframes":[{"at":0},{}]})", "keyframe 2");
    row("half a loop", "play_animation", R"({"keyframes":[{"at":0},{"at":1}],"loops":1.5})", "whole number");
}

void McpServerTest::refusesBadPoses()
{
    QFETCH(const QByteArray, tool);
    QFETCH(const QByteArray, arguments);
    QFETCH(const QString, says);
    const Reply refused = call(tool, QJsonDocument::fromJson(arguments).object());
    QVERIFY(refused.failed());
    QVERIFY2(refused.text().contains(says), qPrintable(refused.text()));
}

// ------------------------------------------------------------------ the Claude app

namespace {

// The program as the settings file in the guide starts it.
struct Bridge
{
    QProcess process;

    explicit Bridge(const ExtensionGuide &guide)
    {
        const QString config = guide.pages.value(2).steps.value(1).code;
        const QJsonObject server = QJsonDocument::fromJson(config.toUtf8()).object()["mcpServers"].toObject()["vmagicallbody"].toObject();
        QProcessEnvironment environment = QProcessEnvironment::systemEnvironment();
        const QJsonObject variables = server["env"].toObject();
        for (auto it = variables.begin(); it != variables.end(); ++it)
            environment.insert(it.key(), it.value().toString());
        process.setProcessEnvironment(environment);
        process.start(server["command"].toString(), server["args"].toVariant().toStringList());
    }
    ~Bridge()
    {
        process.closeWriteChannel();
        if (!process.waitForFinished(5000))
            process.kill();
        process.waitForFinished();
    }
    Reply ask(const QJsonObject &message)
    {
        process.write(compact(message) + '\n');
        if (!QTest::qWaitFor([this] { return process.canReadLine(); }, kAnswerMs))
            qWarning("no answer: state %d, code %d, unsent %lld, %s%s", int(process.state()), process.exitCode(), process.bytesToWrite(), process.readAllStandardOutput().constData(), process.readAllStandardError().constData());
        return {200, QJsonDocument::fromJson(process.readLine()).object(), {}};
    }
};

} // namespace

void McpServerTest::worksForTheClaudeApp()
{
    Bridge bridge(*press("setup"));
    QVERIFY(bridge.process.waitForStarted());
    QVERIFY(!bridge.process.program().startsWith(m_dir.filePath("programs"))); // or it would stop updates
    const Reply hello = bridge.ask(rpc("initialize", {{"protocolVersion", kEarlier}}));
    QCOMPARE(hello.result()["protocolVersion"].toString(), QLatin1String(kEarlier));
    bridge.process.write("{\"jsonrpc\":\"2.0\",\"method\":\"notifications/initialized\"}\n"); // no answer
    QVERIFY(bridge.ask(rpc("tools/list")).result()["tools"].toArray().size() > 10);
    m_asked.clear();
    const Reply called = bridge.ask(rpc("tools/call", {{"name", "open_avatar"}, {"arguments", QJsonObject{{"path", "C:/Ünï.vrm"}}}}, 7));
    QCOMPARE(called.json["id"].toInt(), 7);
    QCOMPARE(called.answer()["echo"].toString(), QStringLiteral("openAvatar"));
    QCOMPARE(m_asked.last().arguments["path"].toString(), QStringLiteral("C:/Ünï.vrm"));
    bridge.process.closeWriteChannel();
    QVERIFY(bridge.process.waitForFinished(5000)); // as the Claude app ends it
    QCOMPARE(bridge.process.exitCode(), 0);
}

void McpServerTest::theOldKeyStopsWorking()
{
    Bridge before(*press("setup"));
    const Headers old = withKey();
    m_key = press("generateKey")->secret;
    QCOMPARE(post(compact(rpc("ping")), old).status, 401);
    QCOMPARE(post(compact(rpc("ping")), withKey()).status, 200);
    const Reply refused = before.ask(rpc("tools/call", {{"name", "get_status"}}));
    QVERIFY(refused.failed() && refused.text().contains(QLatin1String("no longer valid")));
}

void McpServerTest::movesToAnotherPort()
{
    const quint16 before = std::exchange(m_port, freePort());
    m_manager->setSetting(kId, QStringLiteral("port"), m_port);
    QTRY_VERIFY(info().report.contains(QString::number(m_port)));
    QCOMPARE(post(compact(rpc("ping")), withKey()).status, 200);
    const quint16 now = std::exchange(m_port, before);
    QCOMPARE(post(compact(rpc("ping")), withKey()).status, 0); // nobody is there any more
    m_port = now;
}

void McpServerTest::saysWhenThePortIsTaken()
{
    QTcpServer other;
    QVERIFY(other.listen(QHostAddress::LocalHost));
    const quint16 taken = other.serverPort();
    m_manager->setSetting(kId, QStringLiteral("port"), taken);
    QTRY_COMPARE(info().level, ExtensionStatus::Error);
    QVERIFY(info().report.contains(QString::number(taken)));
    other.close(); // it tries again by itself
    QTRY_COMPARE_WITH_TIMEOUT(info().level, ExtensionStatus::Ok, 10'000);
    m_port = taken;
    QCOMPARE(post(compact(rpc("ping")), withKey()).status, 200);
}

void McpServerTest::bridgeWithoutTheApp()
{
    const auto guide = press("setup");
    m_manager->setOn(kId, false);
    QTRY_COMPARE_WITH_TIMEOUT(info().state, ExtensionManager::State::Off, kAnswerMs);
    Bridge bridge(*guide);
    QVERIFY(!bridge.ask(rpc("tools/list")).result()["tools"].toArray().isEmpty());
    const Reply refused = bridge.ask(rpc("tools/call", {{"name", "get_status"}}));
    QVERIFY(refused.failed());
    QVERIFY(refused.text().contains(QLatin1String("not running")));
    // The key is still there afterwards.
    m_manager->setOn(kId, true);
    QTRY_VERIFY_WITH_TIMEOUT(info().connected && info().level == ExtensionStatus::Ok, kAnswerMs);
    QCOMPARE(post(compact(rpc("ping")), withKey()).status, 200);
}

VMAB_TEST_MAIN(McpServerTest)
#include "tst_mcp_server.moc"
