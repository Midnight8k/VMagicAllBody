#include "extensions/ExtensionProcess.h"

#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QProcessEnvironment>

#include <algorithm>
#include <vector>

#include <windows.h>

namespace {

constexpr qint64 kMaxLogBytes = 1024 * 1024;
constexpr UINT kEndedByApp = 1; // exit code

} // namespace

// Created together with the program, not joined afterwards: that way nothing it starts can be left out.
class ExtensionProcess::Job
{
public:
    Job()
        : m_handle(CreateJobObjectW(nullptr, nullptr))
    {
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
        limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
        SIZE_T size = 0;
        InitializeProcThreadAttributeList(nullptr, 1, 0, &size);
        m_attributes.resize(size);
        m_startup.StartupInfo.cb = sizeof(m_startup);
        m_startup.lpAttributeList = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(m_attributes.data());
        m_valid = m_handle && SetInformationJobObject(m_handle, JobObjectExtendedLimitInformation, &limits, sizeof(limits))
                  && InitializeProcThreadAttributeList(m_startup.lpAttributeList, 1, 0, &size);
        if (m_valid) {
            m_hasAttributes = true;
            m_valid = UpdateProcThreadAttribute(m_startup.lpAttributeList, 0, PROC_THREAD_ATTRIBUTE_JOB_LIST, &m_handle,
                                                sizeof(m_handle), nullptr, nullptr);
        }
    }
    ~Job()
    {
        if (m_hasAttributes)
            DeleteProcThreadAttributeList(m_startup.lpAttributeList);
        if (m_handle)
            CloseHandle(m_handle); // the last handle: ends what is still running
    }
    Q_DISABLE_COPY_MOVE(Job)

    bool isValid() const { return m_valid; }
    void adopt(QProcess::CreateProcessArguments *arguments)
    {
        const DWORD size = m_startup.StartupInfo.cb;
        m_startup.StartupInfo = *arguments->startupInfo;
        m_startup.StartupInfo.cb = size;
        arguments->startupInfo = &m_startup.StartupInfo;
        arguments->flags |= EXTENDED_STARTUPINFO_PRESENT | CREATE_NO_WINDOW;
    }
    void end() { TerminateJobObject(m_handle, kEndedByApp); }

private:
    HANDLE m_handle = nullptr;
    STARTUPINFOEXW m_startup{};
    std::vector<char> m_attributes;
    bool m_hasAttributes = false;
    bool m_valid = false;
};

// What the program prints. Starts anew when full, keeping the previous part.
class ExtensionProcess::Log
{
public:
    Log(const QString &path, const QString &oldPath)
        : m_file(path)
        , m_oldPath(oldPath)
    {
        if (!QDir().mkpath(QFileInfo(path).path()) || !m_file.open(QIODevice::WriteOnly | QIODevice::Append))
            qWarning("No log for the extension: cannot write %s", qPrintable(path));
        m_size = m_file.size();
    }
    void write(QByteArrayView text)
    {
        while (m_file.isOpen() && !text.isEmpty()) {
            const qsizetype room = static_cast<qsizetype>(std::max<qint64>(0, kMaxLogBytes - m_size));
            const QByteArrayView part = text.first(std::min(room, text.size()));
            if (!part.isEmpty() && m_file.write(part.data(), part.size()) != part.size())
                m_file.close(); // a full disk, for one
            m_size += part.size();
            text = text.sliced(part.size());
            if (!text.isEmpty() && m_file.isOpen())
                startAnew();
        }
        if (m_file.isOpen())
            m_file.flush();
    }
    void note(const QString &text)
    {
        write(QStringLiteral("--- %1 %2\r\n").arg(QDateTime::currentDateTime().toString(Qt::ISODate), text).toUtf8());
    }

private:
    void startAnew()
    {
        m_file.close();
        QFile::remove(m_oldPath);
        QFile::copy(m_file.fileName(), m_oldPath);
        if (!m_file.open(QIODevice::WriteOnly | QIODevice::Truncate))
            return;
        m_size = 0;
    }

    QFile m_file;
    qint64 m_size = 0;
    const QString m_oldPath;
};

ExtensionProcess::ExtensionProcess() = default;

ExtensionProcess::~ExtensionProcess()
{
    if (m_process) {
        m_process->disconnect(this);
        end();
        m_process->waitForFinished();
    }
}

void ExtensionProcess::start(const Start &start)
{
    if (m_process)
        qFatal("the extension's program is running already");
    m_log = std::make_unique<Log>(start.logFile, start.oldLogFile);
    m_log->note(QStringLiteral("starting %1").arg(QDir::toNativeSeparators(start.program)));
    m_job = std::make_unique<Job>();
    if (!m_job->isValid()) {
        finish(0, qt_error_string());
        return;
    }
    m_process = std::make_unique<QProcess>();
    QProcessEnvironment environment = QProcessEnvironment::systemEnvironment();
    for (auto it = start.environment.cbegin(); it != start.environment.cend(); ++it)
        environment.insert(it.key(), it.value());
    m_process->setProcessEnvironment(environment);
    m_process->setWorkingDirectory(start.folder);
    m_process->setProcessChannelMode(QProcess::MergedChannels);
    m_process->setStandardInputFile(QProcess::nullDevice());
    m_process->setCreateProcessArgumentsModifier([this](QProcess::CreateProcessArguments *arguments) { m_job->adopt(arguments); });
    connect(m_process.get(), &QProcess::readyRead, this, [this] { m_log->write(m_process->readAll()); });
    connect(m_process.get(), &QProcess::finished, this, [this](int exitCode) { finish(exitCode, QString()); });
    connect(m_process.get(), &QProcess::errorOccurred, this, [this](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart)
            finish(0, m_process->errorString());
    });
    // Without this, Windows shows a message box of its own for a damaged program. This thread would then handle
    // other events until somebody closes it, such as the deletion of this very object.
    DWORD errorMode = 0;
    SetThreadErrorMode(SEM_FAILCRITICALERRORS | SEM_NOOPENFILEERRORBOX, &errorMode);
    m_process->start(QDir::toNativeSeparators(start.program), start.arguments);
    SetThreadErrorMode(errorMode, nullptr);
}

void ExtensionProcess::finish(int exitCode, const QString &error)
{
    if (m_process) {
        m_process->disconnect(this); // one end is enough
        m_log->write(m_process->readAll());
        m_process.release()->deleteLater(); // it is the one calling
    }
    m_log->note(error.isEmpty() ? QStringLiteral("ended with code %1").arg(exitCode) : QStringLiteral("could not start: %1").arg(error));
    m_log.reset();
    m_job.reset(); // anything the program left behind ends with it
    emit ended(exitCode, error);
}

void ExtensionProcess::end()
{
    if (m_job)
        m_job->end(); // finished() follows
}

void ExtensionProcess::endAfter(QDeadlineTimer deadline)
{
    if (!m_process)
        return;
    if (!m_process->waitForFinished(static_cast<int>(deadline.remainingTime())) && m_process) {
        end();
        m_process->waitForFinished();
    }
}
