#pragma once

#include <QJsonObject>
#include <QObject>
#include <QString>

#include <chrono>
#include <string>

class QLocalServer;

// Keeps one copy of the app running per Windows session: two would fight over the camera and the
// Stream Deck port. Starting the app again brings the running window forward instead.
class SingleInstance : public QObject
{
    Q_OBJECT

public:
    enum class Outcome {
        First,       // this process is the only one: carry on starting
        HandedOver,  // the running copy took the request: exit
        NoAnswer,    // another copy is running but does not respond
    };

    // Copies find each other by `name`; the unit tests use their own, to leave a running app alone.
    explicit SingleInstance(const QString &name = QStringLiteral("VMagicAllBody"), QObject *parent = nullptr);
    ~SingleInstance() override;
    Q_DISABLE_COPY_MOVE(SingleInstance)

    // Becomes the first instance, or passes request to the running one. While that one is closing
    // (or, with takeOver, always) it waits for it to go instead.
    Outcome start(const QJsonObject &request, bool takeOver, std::chrono::milliseconds patience);
    // Marks the app as running (the installer looks for this) without insisting on being the only copy.
    void joinOthers();
    // First instance only: start answering later copies.
    void listen();

signals:
    void requested(const QJsonObject &request);

private:
    bool claim();
    bool handOver(const QJsonObject &request) const;
    QString serverName() const;
    std::wstring mutexName() const;
    void answer();

    const QString m_name;
    void *m_mutex = nullptr; // a Win32 HANDLE
    QLocalServer *m_server = nullptr;
};
