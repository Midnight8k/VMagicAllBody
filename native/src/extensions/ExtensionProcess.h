#pragma once

#include <QDeadlineTimer>
#include <QFile>
#include <QMap>
#include <QObject>
#include <QProcess>
#include <QString>
#include <QStringList>

#include <memory>

// One extension's program, run by ExtensionManager. It lives on a thread of its own together with the other
// ones, so that a program that prints without end, or a slow virus scan of it, never holds up the app.
//
// The program and everything it starts belong to one Windows job object, which ends them all when the app
// closes or crashes.
class ExtensionProcess : public QObject
{
    Q_OBJECT

public:
    struct Start
    {
        QString program; // absolute paths
        QStringList arguments;
        QString folder;
        QMap<QString, QString> environment; // added to the app's own
        QString logFile;
        QString oldLogFile; // where the log goes once it is full
    };

    ExtensionProcess();
    ~ExtensionProcess() override;
    Q_DISABLE_COPY_MOVE(ExtensionProcess)

    // Ends with exactly one ended(), whether or not the program could be started.
    void start(const Start &start);
    // Ends the program at once, along with whatever it started.
    void end();
    // Lets it exit by itself until the deadline, then ends it.
    void endAfter(QDeadlineTimer deadline);

signals:
    // `error` is empty if the program ran.
    void ended(int exitCode, const QString &error);

private:
    class Job;
    class Log;

    void finish(int exitCode, const QString &error);

    std::unique_ptr<Job> m_job; // while the program runs
    std::unique_ptr<Log> m_log;
    std::unique_ptr<QProcess> m_process;
};
