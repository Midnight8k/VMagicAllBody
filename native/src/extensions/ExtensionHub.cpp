#include "extensions/ExtensionHub.h"

#include <QCoreApplication>
#include <QHostAddress>
#include <QJsonArray>
#include <QJsonDocument>
#include <QMutexLocker>
#include <QTimer>
#include <QWebSocket>
#include <QWebSocketCorsAuthenticator>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <iterator>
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
constexpr int kMaxWaitingRequests = 16;       // of one extension
constexpr qint64 kGuidePatienceMs = 30'000;   // after a button of the extension was pressed
constexpr qsizetype kMaxQuoted = 40; // of a wrong value, repeated in an error
constexpr int kMinHoldMs = 50;
constexpr int kMaxHoldMs = 5000;
constexpr int kDefaultHoldMs = 500;
constexpr double kMinRotationLength = 1.0e-3; // shorter ones have no direction to speak of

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
    const Extension *extension = find(id);
    if (!extension || !extension->socket)
        return;
    if (const auto client = m_clients.find(extension->socket); client != m_clients.end())
        client->second.lastActionMs = m_clock.elapsed();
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
        change(id, ExtensionChange::release());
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
    std::erase_if(m_requests, [socket](const auto &entry) { return entry.second.socket == socket; });
    socket->deleteLater();
    countSubscribers();
    if (const auto extension = m_extensions.find(token); extension != m_extensions.end() && extension->socket == socket) {
        extension->socket = nullptr;
        change(extension->manifest.id, ExtensionChange::release()); // nothing it did stays behind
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
        if (!id.isUndefined() && type != QLatin1String("request")) // that one is answered when it is done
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
    for (const ExpressionField &field : kExpressionFields)
        expressions.append(QLatin1String(field.name));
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
    } else if (type == QLatin1String("request")) {
        need(ExtensionPermission::AppManage);
        request(socket, client, extension->manifest.id, message);
    } else if (type == QLatin1String("status")) {
        reportStatus(extension->manifest.id, message);
    } else if (type == QLatin1String("guide")) {
        offerGuide(client, extension->manifest.id, message);
    } else if (type == QLatin1String("setPose")) {
        need(ExtensionPermission::PoseWrite);
        setPose(extension->manifest.id, message);
    } else if (type == QLatin1String("setExpressions")) {
        need(ExtensionPermission::PoseWrite);
        setExpressions(extension->manifest.id, message);
    } else if (type == QLatin1String("release")) {
        need(ExtensionPermission::PoseWrite);
        change(extension->manifest.id, ExtensionChange::release());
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

// Only as an answer to the user: an extension cannot open windows whenever it likes.
void ExtensionHub::offerGuide(const Client &client, const QString &extension, const QJsonObject &message)
{
    if (!client.lastActionMs || m_clock.elapsed() - *client.lastActionMs > kGuidePatienceMs)
        throw Refusal{"not_asked", QStringLiteral("a guide can be shown only within %1 seconds after the user pressed one of your buttons").arg(kGuidePatienceMs / 1000)};
    QString error;
    const auto guide = ExtensionGuide::parse(message, &error);
    if (!guide)
        throw Refusal{"bad_value", error};
    emit guideOffered(extension, *guide);
}

void ExtensionHub::request(QWebSocket *socket, Client &client, const QString &extension, const QJsonObject &message)
{
    const QJsonValue id = message.value(QLatin1String("id"));
    if (!id.isDouble() && !id.isString())
        throw Refusal{"bad_value", QStringLiteral("a request needs an \"id\", as it is answered later")};
    const QJsonValue arguments = message.value(QLatin1String("arguments"));
    if (!arguments.isUndefined() && !arguments.isObject())
        throw Refusal{"bad_value", QStringLiteral("\"arguments\" must be an object")};
    if (client.waiting >= kMaxWaitingRequests)
        throw Refusal{"rate_limited", QStringLiteral("more than %1 requests are waiting for their answers").arg(kMaxWaitingRequests)};
    ++client.waiting;
    m_requests.emplace(++m_lastTicket, Request{socket, id});
    emit requested(m_lastTicket, extension, message.value(QLatin1String("name")).toString(), arguments.toObject());
}

void ExtensionHub::answer(quint64 ticket, const ExtensionAnswer &answer)
{
    const auto it = m_requests.find(ticket);
    if (it == m_requests.end())
        return; // the extension is gone
    const Request request = it->second;
    m_requests.erase(it);
    if (const auto client = m_clients.find(request.socket); client != m_clients.end())
        --client->second.waiting;
    if (answer.problem.isEmpty())
        send(request.socket, {{"type", "result"}, {"id", request.id}, {"result", answer.result}});
    else
        sendError(request.socket, {answer.code, answer.problem}, request.id);
}

// ------------------------------------------------------------------ moving the avatar

void ExtensionHub::change(const QString &id, const ExtensionChange &change)
{
    const QMutexLocker lock(&m_changesMutex);
    ExtensionChange &waiting = m_changes[id];
    if (change.pose)
        waiting.pose = change.pose;
    if (change.expressions)
        waiting.expressions = change.expressions;
    if (change.body)
        waiting.body = change.body;
}

std::map<QString, ExtensionChange> ExtensionHub::takeChanges()
{
    const QMutexLocker lock(&m_changesMutex);
    return std::exchange(m_changes, {});
}

// "mode", "weight" and "holdMs", which setPose and setExpressions have in common.
template <typename Value>
ExtensionOverride<Value> ExtensionHub::readOverride(const QJsonObject &message)
{
    ExtensionOverride<Value> result;
    const QString mode = message.value(QLatin1String("mode")).toString(QStringLiteral("replace"));
    if (mode == QLatin1String("add"))
        result.mode = BlendMode::Add;
    else if (mode != QLatin1String("replace"))
        throw Refusal{"bad_value", QStringLiteral("\"mode\" must be \"replace\" or \"add\"")};
    const QJsonValue weight = message.value(QLatin1String("weight"));
    if (!weight.isUndefined()) {
        if (!weight.isDouble() || !(weight.toDouble() >= 0.0 && weight.toDouble() <= 1.0))
            throw Refusal{"bad_value", QStringLiteral("\"weight\" must be a number from 0 to 1")};
        result.weight = static_cast<float>(weight.toDouble());
    }
    const QJsonValue hold = message.value(QLatin1String("holdMs"));
    const double holdMs = hold.isUndefined() ? kDefaultHoldMs : hold.toDouble(-1.0);
    if (!(holdMs >= kMinHoldMs && holdMs <= kMaxHoldMs))
        throw Refusal{"bad_value", QStringLiteral("\"holdMs\" must be a number from %1 to %2").arg(kMinHoldMs).arg(kMaxHoldMs)};
    result.holdSeconds = static_cast<float>(holdMs / 1000.0);
    return result;
}

// setPose's "offset". Without one, an earlier one is let go of, like bones that are left out.
BodyOverride ExtensionHub::readOffset(const QJsonObject &message)
{
    BodyOverride result = readOverride<QVector3D>(message);
    result.mode = BlendMode::Add; // there is nothing to replace
    const QJsonValue offset = message.value(QLatin1String("offset"));
    if (offset.isUndefined())
        return result;
    const QJsonArray numbers = offset.toArray();
    QVector3D metres;
    for (int i = 0; i < 3; ++i) {
        const double value = numbers.at(i).toDouble(std::nan(""));
        if (numbers.size() != 3 || !std::isfinite(value))
            throw Refusal{"bad_value", QStringLiteral("\"offset\" must be metres [x, y, z]")};
        metres[i] = static_cast<float>(std::clamp(value, -static_cast<double>(kMaxBodyOffset), static_cast<double>(kMaxBodyOffset)));
    }
    result.values.emplace_back(0, metres);
    return result;
}

void ExtensionHub::setPose(const QString &id, const QJsonObject &message)
{
    static const QHash<QString, int> kBones = [] {
        QHash<QString, int> bones;
        for (int i = 0; i < kBoneCount; ++i)
            bones.insert(HumanoidRig::unityName(static_cast<Bone>(i)), i);
        return bones;
    }();
    PoseOverride pose = readOverride<QQuaternion>(message);
    if (!message.value(QLatin1String("bones")).isObject())
        throw Refusal{"bad_value", QStringLiteral("\"bones\" must be an object of rotations by bone name")};
    const QJsonObject bones = message.value(QLatin1String("bones")).toObject();
    for (auto it = bones.begin(); it != bones.end(); ++it) {
        const int bone = kBones.value(it.key(), -1);
        if (bone < 0)
            throw Refusal{"bad_value", QStringLiteral("there is no bone \"%1\"").arg(it.key().left(kMaxQuoted))};
        if (bone == boneIndex(Bone::Hips)) // the feet would leave the ground
            throw Refusal{"bad_value", QStringLiteral("\"Hips\" cannot be turned; turn the Spine and the legs, or use \"offset\"")};
        const QJsonArray numbers = it.value().toArray();
        std::array<double, 4> q{};
        double squares = 0.0;
        bool good = numbers.size() == 4;
        for (int i = 0; good && i < 4; ++i) {
            good = numbers.at(i).isDouble();
            q[static_cast<size_t>(i)] = numbers.at(i).toDouble();
            squares += q[static_cast<size_t>(i)] * q[static_cast<size_t>(i)];
        }
        const double length = std::sqrt(squares);
        if (!good || !std::isfinite(length) || length < kMinRotationLength)
            throw Refusal{"bad_value", QStringLiteral("\"%1\" must be a rotation [x, y, z, w]").arg(it.key())};
        pose.values.emplace_back(bone, QQuaternion(static_cast<float>(q[3] / length), static_cast<float>(q[0] / length),
                                                   static_cast<float>(q[1] / length), static_cast<float>(q[2] / length)));
    }
    change(id, {pose, std::nullopt, readOffset(message)});
}

void ExtensionHub::setExpressions(const QString &id, const QJsonObject &message)
{
    ExpressionOverride expressions = readOverride<float>(message);
    if (!message.value(QLatin1String("values")).isObject())
        throw Refusal{"bad_value", QStringLiteral("\"values\" must be an object of numbers by expression name")};
    const QJsonObject values = message.value(QLatin1String("values")).toObject();
    for (auto it = values.begin(); it != values.end(); ++it) {
        const auto field = std::find_if(std::begin(kExpressionFields), std::end(kExpressionFields),
                                        [&](const ExpressionField &f) { return it.key() == QLatin1String(f.name); });
        if (field == std::end(kExpressionFields))
            throw Refusal{"bad_value", QStringLiteral("there is no expression \"%1\"").arg(it.key().left(kMaxQuoted))};
        const double value = it.value().toDouble(std::nan(""));
        if (!std::isfinite(value))
            throw Refusal{"bad_value", QStringLiteral("\"%1\" must be a number").arg(it.key())};
        // "add" may also take away from what is tracked.
        const double lowest = field->angle || expressions.mode == BlendMode::Add ? -field->limit : 0.0;
        expressions.values.emplace_back(static_cast<int>(field - std::begin(kExpressionFields)),
                                        static_cast<float>(std::clamp(value, lowest, static_cast<double>(field->limit))));
    }
    change(id, {std::nullopt, expressions});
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
                           const std::array<bool, kGateCount> &tracked, double timeSeconds, const std::optional<QVector3D> &headOffset)
{
    const auto index = static_cast<size_t>(stage);
    if (m_subscribers[index] == 0)
        return;
    {
        const QMutexLocker lock(&m_mutex);
        m_pending[index] = Snapshot{rig, expressions, tracked, timeSeconds, headOffset};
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
                for (const ExpressionField &field : kExpressionFields)
                    expressions.insert(QLatin1String(field.name), rounded(pose.expressions.*field.member));
                QJsonObject tracking;
                for (size_t part = 0; part < pose.tracked.size(); ++part)
                    tracking.insert(QLatin1String(kPartNames[part]), pose.tracked[part]);
                const QVector3D hips = pose.rig.hipsPosition();
                const QVector3D head = pose.headOffset.value_or(QVector3D());
                text = toText({{"type", "pose"},
                               {"stage", i == static_cast<size_t>(PoseStage::Final) ? "final" : "tracked"},
                               {"time", std::round(pose.time * 1.0e3) / 1.0e3},
                               {"tracking", tracking},
                               {"hips", QJsonArray{rounded(hips.x()), rounded(hips.y()), rounded(hips.z())}},
                               {"headOffset", pose.headOffset ? QJsonValue(QJsonArray{rounded(head.x()), rounded(head.y()), rounded(head.z())}) : QJsonValue()},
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
