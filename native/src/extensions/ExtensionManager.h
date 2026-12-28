#pragma once

#include "app/ThemeLook.h"
#include "extensions/ExtensionManifest.h"
#include "extensions/ExtensionServer.h"

#include <QElapsedTimer>
#include <QJsonObject>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QThread>

#include <array>
#include <atomic>
#include <chrono>
#include <functional>
#include <map>
#include <memory>

class ExtensionPackage;
class ExtensionProcess;
class QTimer;

// The installed extensions: where they are, what the user allowed them, and whether their programs run
// (docs/extensions-design.md, section 4). It never asks the user anything; that is the page's job, which
// passes on what was approved.
class ExtensionManager : public QObject
{
    Q_OBJECT

public:
    enum class State {
        Broken,        // cannot be used, see Info::problem
        NotApproved,   // its folder is there, but the user never allowed it
        Off,
        Starting,      // no hello yet
        Running,
        Restarting,    // it exited and gets another try soon
        Stopping,
        StoppedWorking, // exited too often
        DidNotStart,    // see Info::problem
        TooMany,        // kMaxRunning others are running
    };

    struct Info
    {
        QString id;
        ExtensionManifest manifest; // empty if Broken
        QString folder;
        QList<ThemeLook> themes; // of a package with themes: it has no program, so it is always Off
        ExtensionPermissions allowed;
        QJsonObject settings;
        bool developer = false; // loaded from the author's own folder until the app closes
        State state = State::Off;
        QString problem;        // in English or from Windows
        bool connected = false;
        ExtensionStatus level = ExtensionStatus::Ok; // the extension's own words about itself
        QString report;

        // What its switch shows. A failed extension is off until the user switches it on again.
        bool isOn() const
        {
            return state == State::Starting || state == State::Running || state == State::Restarting;
        }
    };

    struct Folders
    {
        QString programs;
        QString data;
        QString logs;
        static Folders standard();
    };

    struct Timing
    {
        std::chrono::milliseconds helloPatience{30'000};
        std::chrono::milliseconds stopPatience{2'000};
        std::array<std::chrono::milliseconds, 3> restartDelays{std::chrono::milliseconds{1'000}, std::chrono::milliseconds{5'000},
                                                                std::chrono::milliseconds{15'000}};
        std::chrono::milliseconds stableAfter{60'000}; // running this long forgives earlier exits
    };

    static constexpr int kMaxRunning = 16;

    // `language` is the interface language. Nothing is read or started before start().
    ExtensionManager(ExtensionServer &server, QString language, Folders folders, QObject *parent = nullptr);
    ~ExtensionManager() override;
    Q_DISABLE_COPY_MOVE(ExtensionManager)
    void setTiming(const Timing &timing) { m_timing = timing; } // for the tests

    // Reads what is installed and, unless told otherwise, starts what is switched on. Only one copy of the
    // app may do this at a time.
    enum class Launch { Start, KeepOff, };
    void start(Launch launch);
    bool isStarted() const { return m_started; }
    // Has every program exit, and ends those that take too long. Must be called before the server goes.
    void shutDown();

    // In the order to show them. Where two extensions move the same part of the avatar, the first one wins.
    QStringList ids() const;
    const Info *find(const QString &id) const;
    // The themes of all packages that the user allowed, and of those loaded from an author's folder.
    QList<ThemeLook> themes() const;
    // The same before there is a manager, so that the window opens in the right look.
    static QList<ThemeLook> installedThemes(const Folders &folders, const QString &language);
    QString logFile(const QString &id) const;
    QString dataFolder(const QString &id) const;

    void setOn(const QString &id, bool on); // remembered
    void approve(const QString &id);        // everything its manifest asks for, and switches it on
    enum class Direction { Up, Down, };
    void move(const QString &id, Direction direction); // by one place in ids(); remembered
    void setSetting(const QString &id, const QString &key, const QJsonValue &value);
    void pressAction(const QString &id, const QString &key);

    // Unpacks and starts what the user approved, replacing an installed version. Ends with installed().
    void install(std::unique_ptr<ExtensionPackage> package);
    bool isInstalling() const { return m_unpacking != nullptr || m_swapping; }
    enum class OwnFiles { Keep, Delete, };
    void remove(const QString &id, OwnFiles files); // or unloads it, if it was loaded from a folder

    // Developer tools: runs an extension from the folder it is in. False if one with its id is installed.
    bool load(const QString &folder, const ExtensionManifest &manifest);
    QString token(const QString &id) const; // of a loaded one; works until the app closes

signals:
    void listChanged();                // added, removed, replaced or moved
    void changed(const QString &id);   // its state, settings or report
    void installed(const QString &name, const QString &error); // no error: it worked
    void removeFailed(const QString &name, const QString &error);

private:
    struct Entry;

    void readInstalled();
    void announceList();
    void addInstalled(const QString &id);
    void clearLeftovers();
    void run(Entry &entry);
    void stop(Entry &entry, std::function<void()> then = {});
    void setState(Entry &entry, State state, const QString &problem = QString());
    void onEnded(const QString &id, int exitCode, const QString &error);
    void onConnected(const QString &id, bool connected);
    void onUnresponsive(const QString &id);
    void wait(Entry &entry, std::chrono::milliseconds delay, void (ExtensionManager::*then)(Entry &));
    void onNoHello(Entry &entry);
    void onStopTooSlow(Entry &entry);
    void endProgram(Entry &entry);
    void openToDeveloper(Entry &entry);
    void swapIn(const QString &unpacked, const ExtensionManifest &manifest, int triesLeft);
    void bringBack(const QString &id);
    void finishRemove(const QString &id, OwnFiles files, int triesLeft);
    Entry *entryOf(const QString &id);
    QString programFolder(const QString &id) const;

    ExtensionServer &m_server;
    const QString m_language;
    const Folders m_folders;
    Timing m_timing;
    QThread m_thread; // of the ExtensionProcess objects
    std::map<QString, std::unique_ptr<Entry>> m_entries; // by id
    QStringList m_order; // as the user arranged them; the others follow by name
    bool m_started = false;
    bool m_shutDown = false;
    bool m_swapping = false;
    std::unique_ptr<QThread> m_unpacking;
    std::atomic_bool m_cancelled = false;
};
