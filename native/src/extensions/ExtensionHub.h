#pragma once

#include "extensions/ExtensionLayer.h"
#include "extensions/ExtensionServer.h"

#include <QElapsedTimer>
#include <QHash>
#include <QJsonObject>
#include <QMutex>
#include <QObject>
#include <QTimer>
#include <QWebSocketServer>

#include <array>
#include <atomic>
#include <chrono>
#include <map>
#include <optional>

class QWebSocket;

// The part of ExtensionServer that lives on the extension thread. Except for publish() and takeChanges(),
// every method must be called on that thread.
class ExtensionHub : public QObject
{
    Q_OBJECT

public:
    ExtensionHub();
    ~ExtensionHub() override;
    Q_DISABLE_COPY_MOVE(ExtensionHub)

    quint16 listen(QString *error); // returns the port, 0 on failure
    void addExtension(const QString &token, const ExtensionManifest &manifest, ExtensionPermissions allowed,
                      const QJsonObject &settings);
    void removeExtension(const QString &id);
    void setSettings(const QString &id, const QJsonObject &settings);
    void sendAction(const QString &id, const QString &key);
    void setHeartbeat(std::chrono::milliseconds every, std::chrono::milliseconds patience);
    void setLanguage(const QString &code) { m_language = code; }
    void setState(const ExtensionServer::AppState &state);
    void answer(quint64 ticket, const ExtensionAnswer &answer); // to requested()
    // Asks every extension to exit and closes the port.
    void shutDown();

    // Thread-safe. Only the newest pose is kept, so a busy hub never builds a backlog.
    void publish(PoseStage stage, const HumanoidRig &rig, const Expressions &expressions,
                 const std::array<bool, kGateCount> &tracked, double timeSeconds, const std::optional<QVector3D> &headOffset);
    // Thread-safe. What extensions asked for since the last call, by extension id. Only the newest of each
    // kind is kept.
    std::map<QString, ExtensionChange> takeChanges();

signals:
    void bodyModeRequested(BodyMode mode);
    void handTrackingRequested(bool on);
    void calibrateRequested();
    void connectedChanged(const QString &id, bool connected);
    void unresponsive(const QString &id);
    void statusReported(const QString &id, ExtensionStatus level, const QString &text);
    void guideOffered(const QString &id, const ExtensionGuide &guide);
    // Something only the GUI thread can do. It must be answered with the same ticket.
    void requested(quint64 ticket, const QString &id, const QString &name, const QJsonObject &arguments);

private:
    struct Extension
    {
        ExtensionManifest manifest;
        ExtensionPermissions allowed;
        QJsonObject settings;
        QWebSocket *socket = nullptr; // while connected
    };
    struct Client
    {
        QString token; // empty until hello
        int rate = 0;  // poses a second, 0 = not subscribed
        PoseStage stage = PoseStage::Tracked;
        double nextPose = 0.0;    // when the next one is due, on the clock of publish()
        qint64 rateWindowMs = 0;  // incoming messages are counted per second
        int messagesInWindow = 0;
        qint64 lastHeardMs = 0;   // any message, or the answer to a ping
        std::optional<qint64> lastActionMs = std::nullopt; // when the user pressed one of its buttons
        int waiting = 0;          // requests without an answer yet
    };
    struct Snapshot
    {
        HumanoidRig rig;
        Expressions expressions;
        std::array<bool, kGateCount> tracked{};
        double time = 0.0;
        std::optional<QVector3D> headOffset = std::nullopt;
    };
    // A refused message: goes back to the sender as an "error".
    struct Refusal { const char *code; QString message; };
    struct Request { QWebSocket *socket; QJsonValue id; };

    void onNewConnection();
    void onMessage(QWebSocket *socket, const QString &text);
    void onDisconnected(QWebSocket *socket);
    // These throw Refusal.
    void handle(QWebSocket *socket, Client &client, const QString &type, const QJsonObject &message);
    void hello(QWebSocket *socket, Client &client, const QJsonObject &message);
    void subscribe(Client &client, const QJsonObject &message);
    void command(const QJsonObject &message);
    void reportStatus(const QString &id, const QJsonObject &message);
    void setPose(const QString &id, const QJsonObject &message);
    void setExpressions(const QString &id, const QJsonObject &message);
    void request(QWebSocket *socket, Client &client, const QString &extension, const QJsonObject &message);
    void offerGuide(const Client &client, const QString &extension, const QJsonObject &message);

    static BodyOverride readOffset(const QJsonObject &message);
    template <typename Value>
    static ExtensionOverride<Value> readOverride(const QJsonObject &message);

    bool withinRate(QWebSocket *socket, Client &client);
    void sendPending();
    void checkHeartbeats();
    Extension *find(const QString &id);
    void countSubscribers();
    void change(const QString &id, const ExtensionChange &change);
    static void send(QWebSocket *socket, const QJsonObject &message);
    static void refuseAndClose(QWebSocket *socket, const Refusal &refusal);
    static void dismiss(QWebSocket *socket); // "shutdown", then closes
    static void sendError(QWebSocket *socket, const Refusal &refusal, const QJsonValue &id = QJsonValue::Undefined);

    QWebSocketServer m_server;
    QElapsedTimer m_clock;
    QTimer m_heartbeat;
    std::chrono::milliseconds m_heartbeatPatience;
    std::map<QWebSocket *, Client> m_clients;
    QHash<QString, Extension> m_extensions; // by token
    std::map<quint64, Request> m_requests;  // waiting for an answer, by ticket
    quint64 m_lastTicket = 0;
    QString m_language = QStringLiteral("en");
    ExtensionServer::AppState m_state;

    std::array<std::atomic<int>, kPoseStageCount> m_subscribers{}; // written here, read by publish()
    QMutex m_mutex; // guards m_pending
    std::array<std::optional<Snapshot>, kPoseStageCount> m_pending;
    std::atomic_bool m_sendQueued = false;

    QMutex m_changesMutex; // guards m_changes
    std::map<QString, ExtensionChange> m_changes;
};
