#include "app/RemoteControl.h"

#include <QHostAddress>
#include <QJsonDocument>
#include <QJsonObject>
#include <QUrl>
#include <QWebSocket>
#include <QWebSocketCorsAuthenticator>
#include <QWebSocketServer>

namespace {

// Limits that keep a misbehaving local client from using memory or sockets without bound. Commands
// are tiny, and a Stream Deck plugin plus a few test or automation tools never need more clients.
constexpr qint64 kMaxMessageBytes = 4096;
constexpr int kMaxClients = 8;
constexpr qsizetype kMaxLoggedOrigins = 10;
constexpr qsizetype kMaxLoggedOriginLength = 100;

QString bodyModeName(BodyMode mode)
{
    return mode == BodyMode::Seated ? QStringLiteral("seated") : QStringLiteral("fullBody");
}

} // namespace

RemoteControl::RemoteControl(QObject *parent)
    : QObject(parent)
    , m_server(new QWebSocketServer(QStringLiteral("VMagicAllBody"), QWebSocketServer::NonSecureMode, this))
{
    m_server->setMaxPendingConnections(kMaxClients);
    // Browsers send an Origin header with every WebSocket handshake; refuse websites (see originAllowed).
    connect(m_server, &QWebSocketServer::originAuthenticationRequired, this,
            [this](QWebSocketCorsAuthenticator *auth) {
                const QString origin = auth->origin();
                auth->setAllowed(originAllowed(origin));
                // Shows in the log what the Stream Deck software sends, once per origin.
                if (m_seenOrigins.size() < kMaxLoggedOrigins && !m_seenOrigins.contains(origin)) {
                    m_seenOrigins.append(origin);
                    qInfo("Remote control: %s a client with origin \"%s\"", auth->allowed() ? "accepted" : "refused",
                          qPrintable(origin.left(kMaxLoggedOriginLength)));
                }
            });
    connect(m_server, &QWebSocketServer::newConnection, this, &RemoteControl::onNewConnection);
}

RemoteControl::~RemoteControl() = default;

bool RemoteControl::listen(quint16 port, QString *error)
{
    // 127.0.0.1 only: other machines on the network can never reach the control channel.
    if (m_server->listen(QHostAddress::LocalHost, port))
        return true;
    if (error)
        *error = m_server->errorString();
    return false;
}

bool RemoteControl::originAllowed(const QString &origin)
{
    // Allowed: no origin (a native client such as Node, Python or the Stream Deck software), and "null"
    // or a file: URL (a local HTML page such as the Stream Deck plugin itself).
    if (origin.isEmpty() || origin == QLatin1String("null") || origin.startsWith(QLatin1String("file:"), Qt::CaseInsensitive))
        return true;
    const QUrl url(origin);
    if (url.scheme() != QLatin1String("http") && url.scheme() != QLatin1String("https"))
        return true; // app-internal schemes (e.g. an embedded browser's own pages), never a website
    const QString host = url.host();
    return host == QLatin1String("localhost") || host == QLatin1String("127.0.0.1") || host == QLatin1String("::1");
}

void RemoteControl::onNewConnection()
{
    while (QWebSocket *client = m_server->nextPendingConnection()) {
        if (m_clients.size() >= kMaxClients) {
            client->close(QWebSocketProtocol::CloseCodeTooMuchData, QStringLiteral("too many clients"));
            client->deleteLater();
            continue;
        }
        // Each client is owned by this object and removed when it disconnects.
        client->setParent(this);
        client->setMaxAllowedIncomingMessageSize(kMaxMessageBytes);
        client->setMaxAllowedIncomingFrameSize(kMaxMessageBytes);
        m_clients.append(client);
        connect(client, &QWebSocket::textMessageReceived, this, [this, client](const QString &text) { onMessage(client, text); });
        connect(client, &QWebSocket::disconnected, this, [this, client] {
            m_clients.removeAll(client);
            client->deleteLater();
        });
        // A new client learns the current state at once, so a Stream Deck key is right from the start.
        send(client, stateMessage());
    }
}

void RemoteControl::onMessage(QWebSocket *client, const QString &text)
{
    const QJsonObject message = QJsonDocument::fromJson(text.toUtf8()).object();
    const QString command = message.value(QStringLiteral("command")).toString();
    const QJsonValue value = message.value(QStringLiteral("value"));
    auto fail = [&](const QString &why) {
        send(client, QString::fromUtf8(QJsonDocument(QJsonObject{{"event", "error"}, {"message", why}}).toJson(QJsonDocument::Compact)));
    };
    // Each command only emits a request; MainWindow carries it out exactly as if its own control had
    // been used, and the resulting change comes back through setState() to every client. "toggle" is
    // resolved here against the last published state.
    if (command == QLatin1String("setBodyMode")) {
        const QString v = value.toString();
        if (v == QLatin1String("seated"))
            emit bodyModeRequested(BodyMode::Seated);
        else if (v == QLatin1String("fullBody"))
            emit bodyModeRequested(BodyMode::FullBody);
        else if (v == QLatin1String("toggle"))
            emit bodyModeRequested(m_state.bodyMode == BodyMode::Seated ? BodyMode::FullBody : BodyMode::Seated);
        else
            return fail(QStringLiteral("setBodyMode needs \"fullBody\", \"seated\" or \"toggle\""));
    } else if (command == QLatin1String("setHandTracking")) {
        if (value.isBool())
            emit handTrackingRequested(value.toBool());
        else if (value.toString() == QLatin1String("toggle"))
            emit handTrackingRequested(!m_state.handTracking);
        else
            return fail(QStringLiteral("setHandTracking needs true, false or \"toggle\""));
    } else if (command == QLatin1String("calibrate")) {
        emit calibrateRequested();
    } else if (command == QLatin1String("getState")) {
        send(client, stateMessage());
    } else {
        fail(QStringLiteral("unknown command \"%1\"").arg(command.left(40)));
    }
}

void RemoteControl::setState(const State &state)
{
    // MainWindow publishes on every related change; only real changes reach the clients.
    if (state == m_state)
        return;
    m_state = state;
    const QString message = stateMessage();
    for (QWebSocket *client : std::as_const(m_clients))
        send(client, message);
}

void RemoteControl::send(QWebSocket *client, const QString &text)
{
    client->sendTextMessage(text);
}

QString RemoteControl::stateMessage() const
{
    const QJsonObject state{{"event", "state"},
                            {"app", "VMagicAllBody"},
                            {"protocol", kProtocolVersion},
                            {"bodyMode", bodyModeName(m_state.bodyMode)},
                            {"handTracking", m_state.handTracking},
                            {"camera", m_state.camera}};
    return QString::fromUtf8(QJsonDocument(state).toJson(QJsonDocument::Compact));
}
