#include "extensions/ExtensionServer.h"

#include "extensions/ExtensionHub.h"

#include <QRandomGenerator>

#include <array>

namespace {

// 256 random bits from the operating system.
QString newToken()
{
    std::array<quint32, 8> words{};
    QRandomGenerator::system()->fillRange(words.data(), static_cast<qsizetype>(words.size()));
    return QString::fromLatin1(QByteArray(reinterpret_cast<const char *>(words.data()), sizeof(words)).toHex());
}

} // namespace

ExtensionServer::ExtensionServer(QObject *parent)
    : QObject(parent)
    , m_hub(new ExtensionHub)
{
    qRegisterMetaType<ExtensionStatus>();
    m_hub->moveToThread(&m_thread);
    connect(&m_thread, &QThread::finished, m_hub, &QObject::deleteLater);
    connect(m_hub, &ExtensionHub::bodyModeRequested, this, &ExtensionServer::bodyModeRequested);
    connect(m_hub, &ExtensionHub::handTrackingRequested, this, &ExtensionServer::handTrackingRequested);
    connect(m_hub, &ExtensionHub::calibrateRequested, this, &ExtensionServer::calibrateRequested);
    connect(m_hub, &ExtensionHub::connectedChanged, this, &ExtensionServer::connectedChanged);
    connect(m_hub, &ExtensionHub::unresponsive, this, &ExtensionServer::unresponsive);
    connect(m_hub, &ExtensionHub::statusReported, this, &ExtensionServer::statusReported);
    connect(m_hub, &ExtensionHub::guideOffered, this, &ExtensionServer::guideOffered);
    connect(m_hub, &ExtensionHub::requested, this, &ExtensionServer::onRequest);
    m_thread.setObjectName(QStringLiteral("extensions"));
    m_thread.start();
}

ExtensionServer::~ExtensionServer()
{
    QMetaObject::invokeMethod(m_hub, &ExtensionHub::shutDown, Qt::BlockingQueuedConnection);
    m_thread.quit();
    m_thread.wait();
}

bool ExtensionServer::start(QString *error)
{
    if (m_port != 0)
        return true;
    QMetaObject::invokeMethod(m_hub, [this, error] { m_port = m_hub->listen(error); }, Qt::BlockingQueuedConnection);
    return m_port != 0;
}

QString ExtensionServer::url() const
{
    return m_port == 0 ? QString() : QStringLiteral("ws://127.0.0.1:%1").arg(m_port);
}

QString ExtensionServer::addExtension(const ExtensionManifest &manifest, ExtensionPermissions allowed, const QJsonObject &settings,
                                      const QString &token)
{
    const QString used = token.isEmpty() ? newToken() : token;
    QMetaObject::invokeMethod(m_hub, [hub = m_hub, used, manifest, allowed, settings] { hub->addExtension(used, manifest, allowed, settings); });
    return used;
}

void ExtensionServer::setSettings(const QString &id, const QJsonObject &settings)
{
    QMetaObject::invokeMethod(m_hub, [hub = m_hub, id, settings] { hub->setSettings(id, settings); });
}

void ExtensionServer::sendAction(const QString &id, const QString &key)
{
    QMetaObject::invokeMethod(m_hub, [hub = m_hub, id, key] { hub->sendAction(id, key); });
}

void ExtensionServer::setHeartbeat(std::chrono::milliseconds every, std::chrono::milliseconds patience)
{
    QMetaObject::invokeMethod(m_hub, [hub = m_hub, every, patience] { hub->setHeartbeat(every, patience); });
}

void ExtensionServer::removeExtension(const QString &id)
{
    QMetaObject::invokeMethod(m_hub, [hub = m_hub, id] { hub->removeExtension(id); });
}

void ExtensionServer::onRequest(quint64 ticket, const QString &id, const QString &name, const QJsonObject &arguments)
{
    const ExtensionAnswer answer = m_requestHandler ? m_requestHandler(id, name, arguments)
                                                    : ExtensionAnswer{{}, QStringLiteral("the app cannot do this now")};
    QMetaObject::invokeMethod(m_hub, [hub = m_hub, ticket, answer] { hub->answer(ticket, answer); });
}

void ExtensionServer::setLanguage(const QString &code)
{
    QMetaObject::invokeMethod(m_hub, [hub = m_hub, code] { hub->setLanguage(code); });
}

void ExtensionServer::setState(const AppState &state)
{
    QMetaObject::invokeMethod(m_hub, [hub = m_hub, state] { hub->setState(state); });
}

void ExtensionServer::publish(PoseStage stage, const HumanoidRig &rig, const Expressions &expressions,
                              const std::array<bool, kGateCount> &tracked, double timeSeconds, const std::optional<QVector3D> &headOffset)
{
    m_hub->publish(stage, rig, expressions, tracked, timeSeconds, headOffset);
}

void ExtensionServer::applyOverrides(HumanoidRig &rig, Expressions &expressions, float dt, float seated)
{
    for (const auto &[id, change] : m_hub->takeChanges())
        m_layer.change(id, change);
    m_layer.apply(rig, expressions, dt, seated);
}
