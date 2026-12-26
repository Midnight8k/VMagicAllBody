#pragma once

#include "solver/AvatarSolver.h"

#include <QList>
#include <QObject>
#include <QString>
#include <QStringList>

class QWebSocket;
class QWebSocketServer;

// Local control channel for the Stream Deck plugin (and any other tool): a WebSocket server on
// 127.0.0.1 only. Clients send JSON commands; every client is told the app's state when it connects
// and whenever the state changes.
//
// Commands (client -> app):
//   {"command": "setBodyMode", "value": "fullBody" | "seated" | "toggle"}
//   {"command": "setHandTracking", "value": true | false | "toggle"}   (Seated mode's hand tracking)
//   {"command": "calibrate"}
//   {"command": "getState"}
// State (app -> client):
//   {"event": "state", "app": "VMagicAllBody", "protocol": 1, "bodyMode": "seated",
//    "handTracking": true, "camera": "running" | "starting" | "stopped"}
// Errors: {"event": "error", "message": "..."}
class RemoteControl : public QObject
{
    Q_OBJECT

public:
    static constexpr quint16 kDefaultPort = 39590;
    static constexpr int kProtocolVersion = 1;

    struct State
    {
        BodyMode bodyMode = BodyMode::FullBody;
        bool handTracking = true;
        QString camera = QStringLiteral("stopped");
        bool operator==(const State &) const = default;
    };

    explicit RemoteControl(QObject *parent = nullptr);
    ~RemoteControl() override;
    Q_DISABLE_COPY_MOVE(RemoteControl)

    // Starts listening on 127.0.0.1:port. Returns false and fills `error` if the port is taken.
    bool listen(quint16 port, QString *error);
    // Tells every client about the new state (only when it changed).
    void setState(const State &state);

    // Origins a client may connect from: none (native tools), file pages and localhost pages. Web pages
    // from anywhere else are refused, so a website open in a browser cannot drive the app.
    static bool originAllowed(const QString &origin);

signals:
    void bodyModeRequested(BodyMode mode);
    void handTrackingRequested(bool on);
    void calibrateRequested();

private:
    void onNewConnection();
    void onMessage(QWebSocket *client, const QString &text);
    void send(QWebSocket *client, const QString &text);
    QString stateMessage() const;

    QWebSocketServer *m_server = nullptr;
    QList<QWebSocket *> m_clients;
    QStringList m_seenOrigins;
    State m_state;
};
