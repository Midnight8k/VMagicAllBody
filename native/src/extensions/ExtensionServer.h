#pragma once

#include "app/RemoteControl.h"
#include "extensions/ExtensionGuide.h"
#include "extensions/ExtensionLayer.h"
#include "extensions/ExtensionManifest.h"
#include "solver/AvatarSolver.h"
#include "solver/HumanoidRig.h"

#include <QJsonObject>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QThread>

#include <array>
#include <chrono>
#include <functional>
#include <optional>

class ExtensionHub;

// The pose before any extension changed it, and as the avatar shows it.
enum class PoseStage { Tracked, Final, };
constexpr int kPoseStageCount = 2;

enum class ExtensionStatus { Ok, Warning, Error, };

// What came of a "request" of an extension that may manage the app.
struct ExtensionAnswer
{
    QJsonObject result;
    QString problem = QString();    // why it was not done, in English; empty: it was
    const char *code = "failed";    // of the problem, as in PROTOCOL.md
};

// The channel between the app and its extensions (docs/extensions-design.md, section 5): a WebSocket server
// on 127.0.0.1, on a free port. An extension proves who it is with the token from addExtension(), and gets
// only what its permissions allow.
//
// This class belongs to the GUI thread. Sockets and JSON are handled on a thread of their own, so extensions
// never hold up tracking or drawing.
class ExtensionServer : public QObject
{
    Q_OBJECT

public:
    using AppState = RemoteControl::State;

    explicit ExtensionServer(QObject *parent = nullptr);
    ~ExtensionServer() override;
    Q_DISABLE_COPY_MOVE(ExtensionServer)

    // Opens the port; does nothing if it is open already. Until then the app does not listen at all.
    bool start(QString *error);
    // "ws://127.0.0.1:<port>", empty before start().
    QString url() const;

    // Lets the extension connect, with these permissions, and returns its new token. An extension with the
    // same id is removed first: its connection closes and its old token stops working. `settings` are the
    // values of its own settings; `token` is only for giving an extension the token it had before.
    QString addExtension(const ExtensionManifest &manifest, ExtensionPermissions allowed, const QJsonObject &settings,
                         const QString &token = QString());
    QString addExtension(const ExtensionManifest &manifest, ExtensionPermissions allowed)
    {
        return addExtension(manifest, allowed, manifest.defaultSettings());
    }
    void removeExtension(const QString &id);
    // The user changed a setting of the extension, or pressed one of its buttons.
    void setSettings(const QString &id, const QJsonObject &settings);
    void sendAction(const QString &id, const QString &key);
    // How often extensions are asked whether they are still there, and how long they may take to answer.
    void setHeartbeat(std::chrono::milliseconds every, std::chrono::milliseconds patience);

    void setLanguage(const QString &code);
    // Tells every connected extension, when something changed.
    void setState(const AppState &state);
    // Called every tick. Costs next to nothing while no extension is subscribed to `stage`. `headOffset` is
    // AvatarSolver::headOffset().
    void publish(PoseStage stage, const HumanoidRig &rig, const Expressions &expressions,
                 const std::array<bool, kGateCount> &tracked, double timeSeconds, const std::optional<QVector3D> &headOffset = std::nullopt);
    // Called every tick between the two stages: blends in what extensions ask for (see ExtensionLayer::apply()).
    void applyOverrides(HumanoidRig &rig, Expressions &expressions, float dt, float seated = 0.0f);
    // Whose wish counts when two extensions move the same thing: that of the one named first.
    void setOrder(const QStringList &ids) { m_layer.setOrder(ids); }
    // Carries out the requests of extensions that may manage the app, on the GUI thread.
    using RequestHandler = std::function<ExtensionAnswer(const QString &id, const QString &name, const QJsonObject &arguments)>;
    void setRequestHandler(RequestHandler handler) { m_requestHandler = std::move(handler); }

signals:
    // It is connected but has not answered for too long. Nothing is done about it here.
    void unresponsive(const QString &id);

    // Requests from extensions that may control the app.
    void bodyModeRequested(BodyMode mode);
    void handTrackingRequested(bool on);
    void calibrateRequested();

    void connectedChanged(const QString &id, bool connected);
    // The extension's own words, up to 120 characters: show them as plain text.
    void statusReported(const QString &id, ExtensionStatus level, const QString &text);
    // Instructions to show, soon after the user pressed one of the extension's buttons. Its own words too.
    void guideOffered(const QString &id, const ExtensionGuide &guide);

private:
    void onRequest(quint64 ticket, const QString &id, const QString &name, const QJsonObject &arguments);

    QThread m_thread;
    ExtensionHub *m_hub = nullptr; // owned by m_thread (deleteLater on finish)
    quint16 m_port = 0;
    ExtensionLayer m_layer;
    RequestHandler m_requestHandler;
};
