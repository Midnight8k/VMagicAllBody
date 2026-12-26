#include "app/SingleInstance.h"

#include <QDeadlineTimer>
#include <QJsonDocument>
#include <QLocalServer>
#include <QLocalSocket>
#include <QThread>
#include <QTimer>

#include <windows.h>

namespace {

using namespace std::chrono_literals;

constexpr int kConnectMs = 500;
constexpr int kAnswerMs = 1500;
constexpr auto kRetryInterval = 100ms;
constexpr auto kClientTimeout = 3s;
constexpr qsizetype kMaxRequestBytes = 64 * 1024;
const QByteArray kAccepted = QByteArrayLiteral("ok\n");

} // namespace

SingleInstance::SingleInstance(const QString &name, QObject *parent)
    : QObject(parent)
    , m_name(name)
{
}

SingleInstance::~SingleInstance()
{
    if (m_mutex)
        CloseHandle(m_mutex);
}

// Pipe names are shared by all Windows sessions, the mutex is not: add the session to the name.
QString SingleInstance::serverName() const
{
    DWORD session = 0;
    ProcessIdToSessionId(GetCurrentProcessId(), &session);
    return QStringLiteral("%1-%2").arg(m_name).arg(session);
}

// Also named in installer/VMagicAllBody.iss (AppMutex), so that Setup asks to close the app first.
std::wstring SingleInstance::mutexName() const
{
    return m_name.toStdWString() + L".SingleInstance";
}

bool SingleInstance::claim()
{
    const HANDLE mutex = CreateMutexW(nullptr, FALSE, mutexName().c_str());
    if (mutex && GetLastError() == ERROR_ALREADY_EXISTS) {
        CloseHandle(mutex);
        return false;
    }
    if (!mutex && GetLastError() == ERROR_ACCESS_DENIED)
        return false; // a copy running as administrator holds it
    m_mutex = mutex;
    return true;
}

void SingleInstance::joinOthers()
{
    if (!m_mutex)
        m_mutex = CreateMutexW(nullptr, FALSE, mutexName().c_str());
}

SingleInstance::Outcome SingleInstance::start(const QJsonObject &request, bool takeOver, std::chrono::milliseconds patience)
{
    const QDeadlineTimer deadline(patience);
    do {
        if (claim())
            return Outcome::First;
        if (!takeOver && handOver(request))
            return Outcome::HandedOver;
        QThread::sleep(kRetryInterval);
    } while (!deadline.hasExpired());
    return Outcome::NoAnswer;
}

bool SingleInstance::handOver(const QJsonObject &request) const
{
    QLocalSocket socket;
    socket.connectToServer(serverName());
    if (!socket.waitForConnected(kConnectMs))
        return false;
    // Windows only lets the process the user just started pass on the right to come to the front.
    AllowSetForegroundWindow(ASFW_ANY);
    socket.write(QJsonDocument(request).toJson(QJsonDocument::Compact) + '\n');
    QByteArray reply;
    const QDeadlineTimer deadline(kAnswerMs);
    while (!reply.endsWith('\n') && !deadline.hasExpired()) {
        if (!socket.waitForReadyRead(static_cast<int>(deadline.remainingTime())))
            break;
        reply += socket.readAll();
    }
    return reply == kAccepted;
}

void SingleInstance::listen()
{
    m_server = new QLocalServer(this);
    m_server->setSocketOptions(QLocalServer::UserAccessOption);
    connect(m_server, &QLocalServer::newConnection, this, &SingleInstance::answer);
    if (!m_server->listen(serverName()))
        qWarning("Starting the app twice will not bring it forward: %s", qPrintable(m_server->errorString()));
}

void SingleInstance::answer()
{
    while (QLocalSocket *client = m_server->nextPendingConnection()) {
        connect(client, &QLocalSocket::disconnected, client, &QObject::deleteLater);
        QTimer::singleShot(kClientTimeout, client, &QLocalSocket::abort);
        const auto read = [this, client] {
            if (client->bytesAvailable() > kMaxRequestBytes) {
                client->abort();
                return;
            }
            if (!client->canReadLine())
                return;
            const QJsonDocument request = QJsonDocument::fromJson(client->readLine());
            client->write(kAccepted);
            client->disconnectFromServer(); // after the answer has been sent
            emit requested(request.object());
        };
        connect(client, &QLocalSocket::readyRead, this, read);
        read(); // the request may already be here
    }
}
