#include "app/Diagnostics.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QLoggingCategory>
#include <QMutex>
#include <QStandardPaths>
#include <QSysInfo>

#include <array>
#include <atomic>
#include <csignal>
#include <cwchar>
#include <string>

#include <windows.h>
// After windows.h, which it depends on.
#include <dbghelp.h>

namespace {

constexpr qint64 kMaxLogBytes = 1024 * 1024;
constexpr int kKeepCrashReports = 5;
constexpr ULONG kCrashStackBytes = 64 * 1024; // lets the handler run after a stack overflow

QMutex g_logMutex;
QFile *g_logFile = nullptr; // lives until the process ends: messages can arrive during shutdown
QtMessageHandler g_previousHandler = nullptr;

std::wstring g_crashDirectory; // prepared up front: a crashed process should not have to build it
std::atomic<bool> g_dumpWritten = false;

void writeDump(EXCEPTION_POINTERS *exception)
{
    if (g_dumpWritten.exchange(true))
        return;
    SYSTEMTIME now;
    GetLocalTime(&now);
    std::array<wchar_t, 1024> path{};
    const int length = std::swprintf(path.data(), path.size(), L"%ls\\VMagicAllBody-%04d%02d%02d-%02d%02d%02d-%lu.dmp",
                                     g_crashDirectory.c_str(), now.wYear, now.wMonth, now.wDay, now.wHour, now.wMinute,
                                     now.wSecond, GetCurrentProcessId());
    if (length <= 0)
        return;
    const HANDLE file = CreateFileW(path.data(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE)
        return;
    MINIDUMP_EXCEPTION_INFORMATION info{GetCurrentThreadId(), exception, FALSE};
    const auto type = static_cast<MINIDUMP_TYPE>(MiniDumpNormal | MiniDumpWithThreadInfo | MiniDumpWithUnloadedModules);
    MiniDumpWriteDump(GetCurrentProcess(), GetCurrentProcessId(), file, type, exception ? &info : nullptr, nullptr, nullptr);
    CloseHandle(file);
}

LONG WINAPI onUnhandledException(EXCEPTION_POINTERS *exception)
{
    writeDump(exception);
    return EXCEPTION_CONTINUE_SEARCH; // Windows then ends the process as usual
}

// std::terminate (an uncaught C++ exception) ends in abort(), which skips the exception filter.
void onAbort(int)
{
    writeDump(nullptr);
}

const char *levelName(QtMsgType type)
{
    switch (type) {
    case QtDebugMsg:
        return "debug";
    case QtInfoMsg:
        return "info";
    case QtWarningMsg:
        return "warning";
    case QtCriticalMsg:
        return "error";
    case QtFatalMsg:
        return "fatal";
    }
    return "?";
}

void onMessage(QtMsgType type, const QMessageLogContext &context, const QString &message)
{
    {
        const QMutexLocker lock(&g_logMutex);
        if (g_logFile) {
            const QString line = QStringLiteral("%1 [%2] %3: %4\n")
                                     .arg(QDateTime::currentDateTime().toString(Qt::ISODateWithMs),
                                          QLatin1String(levelName(type)),
                                          QLatin1String(context.category ? context.category : "default"), message);
            g_logFile->write(line.toUtf8());
            g_logFile->flush(); // a crash must not lose the last lines
        }
    }
    if (type == QtFatalMsg)
        writeDump(nullptr);
    if (g_previousHandler)
        g_previousHandler(type, context, message);
}

} // namespace

QString Diagnostics::dataDirectory()
{
    return QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation) + QStringLiteral("/VMagicAllBody");
}

QString Diagnostics::logDirectory()
{
    return dataDirectory() + QStringLiteral("/logs");
}

QString Diagnostics::crashDirectory()
{
    return dataDirectory() + QStringLiteral("/crashes");
}

void Diagnostics::startLog()
{
    if (g_logFile)
        return;
    const QString path = logDirectory() + QStringLiteral("/VMagicAllBody.log");
    if (!QDir().mkpath(logDirectory())) {
        qWarning("No log file: cannot create %s", qPrintable(QDir::toNativeSeparators(logDirectory())));
        return;
    }
    if (QFileInfo(path).size() > kMaxLogBytes) {
        const QString old = logDirectory() + QStringLiteral("/VMagicAllBody.old.log");
        QFile::remove(old);
        QFile::rename(path, old);
    }
    auto *file = new QFile(path);
    if (!file->open(QIODevice::WriteOnly | QIODevice::Append | QIODevice::Text)) {
        qWarning("No log file: %s", qPrintable(file->errorString()));
        delete file;
        return;
    }
    {
        const QMutexLocker lock(&g_logMutex);
        g_logFile = file;
    }
    g_previousHandler = qInstallMessageHandler(onMessage);
    qInfo("VMagic All Body %s started on %s (%s), Qt %s", qPrintable(QCoreApplication::applicationVersion()),
          qPrintable(QSysInfo::prettyProductName()), qPrintable(QSysInfo::kernelVersion()), qVersion());
}

void Diagnostics::installCrashHandler()
{
    QDir directory(crashDirectory());
    if (!directory.mkpath(QStringLiteral("."))) {
        qWarning("No crash reports: cannot create %s", qPrintable(QDir::toNativeSeparators(crashDirectory())));
        return;
    }
    const QStringList reports = directory.entryList({QStringLiteral("*.dmp")}, QDir::Files, QDir::Time); // newest first
    for (qsizetype i = kKeepCrashReports; i < reports.size(); ++i)
        directory.remove(reports.at(i));

    g_crashDirectory = QDir::toNativeSeparators(crashDirectory()).toStdWString();
    ULONG stackBytes = kCrashStackBytes;
    SetThreadStackGuarantee(&stackBytes);
    SetUnhandledExceptionFilter(onUnhandledException);
    std::signal(SIGABRT, onAbort);
}
