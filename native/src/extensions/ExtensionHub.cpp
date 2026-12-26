#include "extensions/ExtensionHub.h"

#include <QCoreApplication>
#include <QHostAddress>
#include <QJsonArray>
#include <QJsonDocument>
#include <QMutexLocker>
#include <QTimer>
#include <QWebSocket>
#include <QWebSocketCorsAuthenticator>

#include <chrono>
#include <cmath>
#include <utility>

namespace {

using namespace std::chrono_literals;

constexpr qsizetype kMaxMessageBytes = 64 * 1024;
// Qt's own limit is only a last resort, far above ours: QWebSocket goes on reading the rest of a message that
// exceeds it as if it were new ones, which blocks the thread for seconds and uses up the window handles of
// the whole app (Qt 6.10.3).
constexpr quint64 kQtMessageLimit = 16 * 1024 * 1024;
constexpr int kMaxMessagesPerSecond = 120;
constexpr qint64 kRateWindowMs = 1000;
constexpr qint64 kMaxUnsentBytes = 256 * 1024; // an extension this far behind misses poses until it catches up
constexpr size_t kMaxClients = 32;
constexpr auto kHelloPatience = 5s;
constexpr auto kHeartbeat = 5s;
constexpr auto kHeartbeatPatience = 15s;
constexpr int kMaxPoseRate = 60;
// A pose may leave this much early (seconds): the app's 16 ms ticks do not line up with 60 a second.
constexpr double kPoseTolerance = 0.002;
constexpr qsizetype kMaxStatusText = 120;
constexpr qsizetype kMaxQuoted = 40; // of a wrong value, repeated in an error

constexpr std::pair<const char *, float Expressions::*> kExpressions[] = {
    {"blinkLeft", &Expressions::blinkLeft},         {"blinkRight", &Expressions::blinkRight},
    {"aa", &Expressions::aa},                       {"ih", &Expressions::ih},
    {"ou", &Expressions::ou},                       {"ee", &Expressions::ee},
    {"oh", &Expressions::oh},                       {"happy", &Expressions::happy},
    {"sad", &Expressions::sad},                     {"browUpLeft", &Expressions::browUpLeft},
    {"browUpRight", &Expressions::browUpRight},     {"browDownLeft", &Expressions::browDownLeft},
    {"browDownRight", &Expressions::browDownRight}, {"lookYaw", &Expressions::lookYaw},
    {"lookPitch", &Expressions::lookPitch},
};

// In GatePart order.
constexpr const char *kPartNames[] = {"Torso",     "Head",       "LeftArm",     "RightArm", "LeftHand",
                                      "RightHand", "LeftFingers", "RightFingers", "LeftLeg",  "RightLeg"};
static_assert(std::size(kPartNames) == kGateCount);

// Four decimals: 0.01 degrees or 0.1 mm, and a third of the text that every digit would take.
double rounded(float value)
{
    return std::round(static_cast<double>(value) * 1.0e4) / 1.0e4;
}

QString toText(const QJsonObject &message)
{
    return QString::fromUtf8(QJsonDocument(message).toJson(QJsonDocument::Compact));
}

QJsonObject stateJson(const ExtensionServer::AppState &state)
{
    return {{"bodyMode", state.bodyMode == BodyMode::Seated ? "seated" : "fullBody"},
            {"handTracking", state.handTracking},
            {"camera", state.camera}};
}

} // namespace

ExtensionHub::ExtensionHub()
    : m_server(QStringLiteral("VMagicAllBody"), QWebSocketServer::NonSecureMode, this)
    , m_heartbeat(this) // so that it moves to the extension thread along with this object
    , m_heartbeatPatience(kHeartbeatPatience)
{
    m_clock.start();
    m_heartbeat.setInterval(kHeartbeat);
    connect(&m_heartbeat, &QTimer::timeout, this, &ExtensionHub::checkHeartbeats);
    m_server.setMaxPendingConnections(static_cast<int>(kMaxClients));
    // Browsers name the page's origin with every connection; programs do not. No web page gets in, not even
    // as far as the token.
    connect(&m_server, &QWebSocketServer::originAuthenticationRequired, this,
            [](QWebSocketCorsAuthenticator *auth) { auth->setAllowed(auth->origin().isEmpty()); });
    connect(&m_server, &QWebSocketServer::newConnection, this, &ExtensionHub::onNewConnection);
}

ExtensionHub::~ExtensionHub() = default;

quint16 ExtensionHub::listen(QString *error)
{
    if (!m_server.listen(QHostAddress::LocalHost, 0)) {
        if (error)
            *error = m_server.errorString();
        return 0;
    }
    m_heartbeat.start();
    return m_server.serverPort();
}

void ExtensionHub::shutDown()
{
    m_heartbeat.stop();
    m_server.close();
    for (const auto &[socket, client] : m_clients)
        dismiss(socket);
}

void ExtensionHub::addExtension(const QString &token, const ExtensionManifest &manifest, ExtensionPermissions allowed,
                                const QJsonObject &settings)
{
    removeExtension(manifest.id);
    // Never more than the manifest asks for, whatever was approved before.
    m_extensions.insert(token, {manifest, allowed & manifest.permissions, settings, nullptr});
}

ExtensionHub::Extension *ExtensionHub::find(const QString &id)
{
    for (Extension &extension : m_extensions) {
        if (extension.manifest.id == id)
            return &extension;
    }
    return nullptr;
}

void ExtensionHub::setSettings(const QString &id, const QJsonObject &settings)
{
    if (Extension *extension = find(id)) {
        extension->settings = settings;
        if (extension->socket)
            send(extension->socket, {{"type", "settings"}, {"settings", settings}});
    }
}

void ExtensionHub::sendAction(const QString &id, const QString &key)
{
    if (const Extension *extension = find(id); extension && extension->socket)
        send(extension->socket, {{"type", "action"}, {"key", key}});
}

void ExtensionHub::setHeartbeat(std::chrono::milliseconds every, std::chrono::milliseconds patience)
{
    m_heartbeat.setInterval(every);
    m_heartbeatPatience = patience;
}

void ExtensionHub::checkHeartbeats()
{
    const qint64 now = m_clock.elapsed();
    for (auto &[socket, client] : m_clients) {
        if (client.token.isEmpty() || !socket->isValid())
            continue;
        if (now - client.lastHeardMs > m_heartbeatPatience.count()) {
            client.lastHeardMs = now; // says so again only after as long again
            if (const auto extension = m_extensions.constFind(client.token); extension != m_extensions.constEnd())
                emit unresponsive(extension->manifest.id);
        }
        socket->ping(); // any WebSocket library answers by itself
    }
}

void ExtensionHub::removeExtension(const QString &id)
{
    for (auto it = m_extensions.begin(); it != m_extensions.end(); ++it) {
        if (it->manifest.id != id)
            continue;
        if (it->socket)
            dismiss(it->socket);
        m_extensions.erase(it);
        return;
    }
}

void ExtensionHub::setState(const ExtensionServer::AppState &state)
{
    if (state == m_state)
        return;
    m_state = state;
    for (const Extension &extension : std::as_const(m_extensions)) {
        if (extension.socket)
            send(extension.socket, {{"type", "state"}, {"state", stateJson(m_state)}});
    }
}

// ------------------------------------------------------------------ connections

void ExtensionHub::onNewConnection()
{
    while (QWebSocket *socket = m_server.nextPendingConnection()) {
        if (m_clients.size() >= kMaxClients) {
            socket->close(QWebSocketProtocol::CloseCodeTooMuchData, QStringLiteral("too many connections"));
            socket->deleteLater();
            continue;
        }
        socket->setParent(this);
        socket->setMaxAllowedIncomingMessageSize(kQtMessageLimit);
        socket->setMaxAllowedIncomingFrameSize(kQtMessageLimit);
        m_clients.try_emplace(socket);
        connect(socket, &QWebSocket::textMessageReceived, this, [this, socket](const QString &text) { onMessage(socket, text); });
        connect(socket, &QWebSocket::pong, this, [this, socket] {
            if (const auto it = m_clients.find(socket); it != m_clients.end())
                it->second.lastHeardMs = m_clock.elapsed();
        });
        // Queued, so that a connection never disappears in the middle of a loop or message that uses it.
        connect(socket, &QWebSocket::disconnected, this, [this, socket] { onDisconnected(socket); }, Qt::QueuedConnection);
        QTimer::singleShot(kHelloPatience, socket, [this, socket] {
            const auto it = m_clients.find(socket);
            if (it != m_clients.end() && it->second.token.isEmpty())
                refuseAndClose(socket, {"hello_required", QStringLiteral("no hello within 5 seconds")});
        });
    }
}

void ExtensionHub::onDisconnected(QWebSocket *socket)
{
    const auto it = m_clients.find(socket);
    if (it == m_clients.end())
        return;
    const QString token = it->second.token;
    m_clients.erase(it);
    socket->deleteLater();
    countSubscribers();
    if (const auto extension = m_extensions.find(token); extension != m_extensions.end() && extension->socket == socket) {
        extension->socket = nullptr;
        emit connectedChanged(extension->manifest.id, false);
    }
}

void ExtensionHub::onMessage(QWebSocket *socket, const QString &text)
{
    const auto it = m_clients.find(socket);
    if (it == m_clients.end() || !socket->isValid())
        return;
    it->second.lastHeardMs = m_clock.elapsed();
    if (!withinRate(socket, it->second))
        return;
    Client &client = it->second;
    const QByteArray data = text.toUtf8();
    if (data.size() > kMaxMessageBytes) {
        refuseAndClose(socket, {"message_too_large", QStringLiteral("a message may have up to %1 KB").arg(kMaxMessageBytes / 1024)});
        return;
    }
    const QJsonObject message = QJsonDocument::fromJson(data).object();
    const QString type = message.value(QLatin1String("type")).toString();
    QJsonValue id = message.value(QLatin1String("id"));
    if (!id.isString() && !id.isDouble())
        id = QJsonValue::Undefined;
    try {
        if (type.isEmpty())
            throw Refusal{"bad_message", QStringLiteral("a message must be a JSON object with a \"type\"")};
        if (client.token.isEmpty()) {
            hello(socket, client, message);
            return;
        }
        handle(socket, client, type, message);
        if (!id.isUndefined())
            send(socket, {{"type", "ok"}, {"id", id}});
    } catch (const Refusal &refusal) {
        if (client.token.isEmpty())
            refuseAndClose(socket, refusal);
        else
            sendError(socket, refusal, id);
    }
}

bool ExtensionHub::withinRate(QWebSocket *socket, Client &client)
{
    const qint64 now = m_clock.elapsed();
    if (now - client.rateWindowMs >= kRateWindowMs) {
        client.rateWindowMs = now;
        client.messagesInWindow = 0;
    }
    if (++client.messagesInWindow <= kMaxMessagesPerSecond)
        return true;
    if (client.messagesInWindow == kMaxMessagesPerSecond + 1) { // once per window, not once per message
        qWarning("Extension %s sends more than %d messages a second; the rest is ignored",
                 qPrintable(m_extensions.value(client.token).manifest.id), kMaxMessagesPerSecond);
        sendError(socket, {"rate_limited", QStringLiteral("more than %1 messages a second; the rest is ignored").arg(kMaxMessagesPerSecond)});
    }
    return false;
}

// ------------------------------------------------------------------ messages from extensions

void ExtensionHub::hello(QWebSocket *socket, Client &client, const QJsonObject &message)
{
    if (message.value(QLatin1String("type")).toString() != QLatin1String("hello"))
        throw Refusal{"hello_required", QStringLiteral("the first message must be \"hello\"")};
    const int api = message.value(QLatin1String("api")).toInt();
    if (api < 1 || api > ExtensionManifest::kApiVersion)
        throw Refusal{"unsupported_api", QStringLiteral("this app speaks \"api\" %1").arg(ExtensionManifest::kApiVersion)};
    const QString token = message.value(QLatin1String("token")).toString();
    const auto it = m_extensions.find(token);
    if (it == m_extensions.end())
        throw Refusal{"bad_token", QStringLiteral("the token is wrong or no longer valid")};
    if (it->socket)
        throw Refusal{"already_connected", QStringLiteral("this extension is already connected")};
    it->socket = socket;
    client.token = token;

    QJsonArray permissions;
    for (ExtensionPermission permission : allPermissions()) {
        if (it->allowed.testFlag(permission))
            permissions.append(permissionName(permission));
    }
    QJsonArray bones;
    for (int i = 0; i < kBoneCount; ++i)
        bones.append(HumanoidRig::unityName(static_cast<Bone>(i)));
    QJsonArray expressions;
    for (const auto &entry : kExpressions)
        expressions.append(QLatin1String(entry.first));
    send(socket, {{"type", "welcome"},
                  {"api", api},
                  {"app", QCoreApplication::applicationVersion()},
                  {"extension", it->manifest.id},
                  {"permissions", permissions},
                  {"language", m_language},
                  {"settings", it->settings},
                  {"bones", bones},
                  {"expressions", expressions},
                  {"state", stateJson(m_state)}});
    emit connectedChanged(it->manifest.id, true);
}

void ExtensionHub::handle(QWebSocket *socket, Client &client, const QString &type, const QJsonObject &message)
{
    Q_UNUSED(socket)
    const auto extension = m_extensions.constFind(client.token);
    if (extension == m_extensions.constEnd())
        throw Refusal{"bad_token", QStringLiteral("the token is no longer valid")}; // removed; the connection is closing
    const auto need = [&](ExtensionPermission permission) {
        if (!extension->allowed.testFlag(permission))
            throw Refusal{"permission_denied", QStringLiteral("\"%1\" needs the permission %2").arg(type, permissionName(permission))};
    };
    if (type == QLatin1String("subscribe")) {
        need(ExtensionPermission::PoseRead);
        subscribe(client, message);
    } else if (type == QLatin1String("command")) {
        need(ExtensionPermission::AppControl);
        command(message);
    } else if (type == QLatin1String("status")) {
        reportStatus(extension->manifest.id, message);
    } else if (type == QLatin1String("setPose") || type == QLatin1String("setExpressions") || type == QLatin1String("release")) {
        need(ExtensionPermission::PoseWrite);
        throw Refusal{"not_available", QStringLiteral("this version of the app cannot do \"%1\" yet").arg(type)};
    } else if (type == QLatin1String("hello")) {
        throw Refusal{"bad_message", QStringLiteral("\"hello\" was already said")};
    } else {
        throw Refusal{"unknown_type", QStringLiteral("unknown type \"%1\"").arg(type.left(kMaxQuoted))};
    }
}

void ExtensionHub::subscribe(Client &client, const QJsonObject &message)
{
    const QString stage = message.value(QLatin1String("stage")).toString(QStringLiteral("tracked"));
    if (stage != QLatin1String("tracked") && stage != QLatin1String("final"))
        throw Refusal{"bad_value", QStringLiteral("\"stage\" must be \"tracked\" or \"final\"")};
    const int rate = message.value(QLatin1String("rate")).toInt(-1);
    if (rate < 0 || rate > kMaxPoseRate)
        throw Refusal{"bad_value", QStringLiteral("\"rate\" must be a whole number from 0 to %1").arg(kMaxPoseRate)};
    client.stage = stage == QLatin1String("final") ? PoseStage::Final : PoseStage::Tracked;
    client.rate = rate;
    client.nextPose = 0.0;
    countSubscribers();
}

void ExtensionHub::command(const QJsonObject &message)
{
    // MainWindow carries these out as if its own controls had been used, and the new state comes back
    // through setState(). "toggle" is resolved against the last state, as in RemoteControl.
    const QString name = message.value(QLatin1String("name")).toString();
    const QJsonValue value = message.value(QLatin1String("value"));
    const bool toggle = value.toString() == QLatin1String("toggle");
    if (name == QLatin1String("setBodyMode")) {
        const bool seated = value.toString() == QLatin1String("seated");
        if (!toggle && !seated && value.toString() != QLatin1String("fullBody"))
            throw Refusal{"bad_value", QStringLiteral("setBodyMode needs \"fullBody\", \"seated\" or \"toggle\"")};
        const bool sit = toggle ? m_state.bodyMode != BodyMode::Seated : seated;
        emit bodyModeRequested(sit ? BodyMode::Seated : BodyMode::FullBody);
    } else if (name == QLatin1String("setHandTracking")) {
        if (!toggle && !value.isBool())
            throw Refusal{"bad_value", QStringLiteral("setHandTracking needs true, false or \"toggle\"")};
        emit handTrackingRequested(toggle ? !m_state.handTracking : value.toBool());
    } else if (name == QLatin1String("calibrate")) {
        emit calibrateRequested();
    } else {
        throw Refusal{"bad_value", QStringLiteral("unknown command \"%1\"").arg(name.left(kMaxQuoted))};
    }
}

void ExtensionHub::reportStatus(const QString &id, const QJsonObject &message)
{
    const QString level = message.value(QLatin1String("level")).toString();
    ExtensionStatus status = ExtensionStatus::Ok;
    if (level == QLatin1String("warning"))
        status = ExtensionStatus::Warning;
    else if (level == QLatin1String("error"))
        status = ExtensionStatus::Error;
    else if (level != QLatin1String("ok"))
        throw Refusal{"bad_value", QStringLiteral("\"level\" must be \"ok\", \"warning\" or \"error\"")};
    const QString text = message.value(QLatin1String("text")).toString().simplified(); // one line
    if (text.size() > kMaxStatusText)
        throw Refusal{"bad_value", QStringLiteral("\"text\" is longer than %1 characters").arg(kMaxStatusText)};
    emit statusReported(id, status, text);
}

// ------------------------------------------------------------------ poses

void ExtensionHub::countSubscribers()
{
    std::array<int, kPoseStageCount> counts{};
    for (const auto &[socket, client] : m_clients) {
        if (client.rate > 0)
            ++counts[static_cast<size_t>(client.stage)];
    }
    for (size_t i = 0; i < counts.size(); ++i)
        m_subscribers[i] = counts[i];
}

void ExtensionHub::publish(PoseStage stage, const HumanoidRig &rig, const Expressions &expressions,
                           const std::array<bool, kGateCount> &tracked, double timeSeconds)
{
    const auto index = static_cast<size_t>(stage);
    if (m_subscribers[index] == 0)
        return;
    {
        const QMutexLocker lock(&m_mutex);
        m_pending[index] = Snapshot{rig, expressions, tracked, timeSeconds};
    }
    if (!m_sendQueued.exchange(true))
        QMetaObject::invokeMethod(this, &ExtensionHub::sendPending, Qt::QueuedConnection);
}

void ExtensionHub::sendPending()
{
    // Cleared before taking the poses, so one that is published from here on always queues another run.
    m_sendQueued = false;
    std::array<std::optional<Snapshot>, kPoseStageCount> snapshots;
    {
        const QMutexLocker lock(&m_mutex);
        std::swap(snapshots, m_pending);
    }
    for (size_t i = 0; i < snapshots.size(); ++i) {
        if (!snapshots[i])
            continue;
        const Snapshot &pose = *snapshots[i];
        QString text; // built for the first subscriber that is due, then shared
        for (auto &[socket, client] : m_clients) {
            if (client.rate == 0 || static_cast<size_t>(client.stage) != i || pose.time + kPoseTolerance < client.nextPose)
                continue;
            const double period = 1.0 / client.rate;
            client.nextPose += period;
            if (client.nextPose < pose.time) // the first one, or poses came more slowly than asked for
                client.nextPose = pose.time + period;
            if (socket->bytesToWrite() > kMaxUnsentBytes)
                continue;
            if (text.isEmpty()) {
                QJsonObject bones;
                for (int b = 0; b < kBoneCount; ++b) {
                    const QQuaternion q = pose.rig.localRotation(static_cast<Bone>(b));
                    bones.insert(HumanoidRig::unityName(static_cast<Bone>(b)),
                                 QJsonArray{rounded(q.x()), rounded(q.y()), rounded(q.z()), rounded(q.scalar())});
                }
                QJsonObject expressions;
                for (const auto &[name, member] : kExpressions)
                    expressions.insert(QLatin1String(name), rounded(pose.expressions.*member));
                QJsonObject tracking;
                for (size_t part = 0; part < pose.tracked.size(); ++part)
                    tracking.insert(QLatin1String(kPartNames[part]), pose.tracked[part]);
                const QVector3D hips = pose.rig.hipsPosition();
                text = toText({{"type", "pose"},
                               {"stage", i == static_cast<size_t>(PoseStage::Final) ? "final" : "tracked"},
                               {"time", std::round(pose.time * 1.0e3) / 1.0e3},
                               {"tracking", tracking},
                               {"hips", QJsonArray{rounded(hips.x()), rounded(hips.y()), rounded(hips.z())}},
                               {"bones", bones},
                               {"expressions", expressions}});
            }
            socket->sendTextMessage(text);
        }
    }
}

// ------------------------------------------------------------------ messages to extensions

void ExtensionHub::send(QWebSocket *socket, const QJsonObject &message)
{
    socket->sendTextMessage(toText(message));
}

void ExtensionHub::sendError(QWebSocket *socket, const Refusal &refusal, const QJsonValue &id)
{
    QJsonObject message{{"type", "error"}, {"code", refusal.code}, {"message", refusal.message}};
    if (!id.isUndefined())
        message.insert(QLatin1String("id"), id);
    send(socket, message);
}

void ExtensionHub::refuseAndClose(QWebSocket *socket, const Refusal &refusal)
{
    sendError(socket, refusal);
    socket->close(QWebSocketProtocol::CloseCodePolicyViolated, QString::fromLatin1(refusal.code));
}

void ExtensionHub::dismiss(QWebSocket *socket)
{
    send(socket, {{"type", "shutdown"}});
    socket->close(QWebSocketProtocol::CloseCodeGoingAway);
    socket->flush();
}
