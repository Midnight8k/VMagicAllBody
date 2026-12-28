#include "extensions/ExtensionManager.h"

#include "app/Diagnostics.h"
#include "extensions/ExtensionPackage.h"
#include "extensions/ExtensionProcess.h"
#include "extensions/ThemeFile.h"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QJsonDocument>
#include <QSettings>
#include <QThreadPool>
#include <QTimer>
#include <QUuid>

#include <algorithm>
#include <filesystem>
#include <utility>

namespace {

using namespace std::chrono_literals;

// Ids never start with a dot, so these names cannot belong to an extension.
const QString kUnpackedPrefix = QStringLiteral(".new-");
const QString kReplacedPrefix = QStringLiteral(".old-"); // followed by the id: brought back if the new version is missing
const QString kRemovedPrefix = QStringLiteral(".removed-");
// A virus scanner may still be reading a program that just ended or was just written.
constexpr int kRenameTries = 25;
constexpr auto kRenamePause = 200ms;

const QString kGroup = QStringLiteral("extensions");
const QString kApproved = QStringLiteral("approved");
const QString kEnabled = QStringLiteral("enabled");
const QString kSettings = QStringLiteral("settings");
const QString kOrderKey = QStringLiteral("extensions/order"); // a list; not an id, as those have a dot

QString key(const QString &id, const QString &name)
{
    return kGroup + QLatin1Char('/') + id + QLatin1Char('/') + name;
}

QVersionNumber appVersion()
{
    return QVersionNumber::fromString(QCoreApplication::applicationVersion());
}

QString uniqueName(const QString &prefix)
{
    return prefix + QUuid::createUuid().toString(QUuid::WithoutBraces);
}

QString toNames(ExtensionPermissions permissions)
{
    QStringList names;
    for (ExtensionPermission permission : allPermissions()) {
        if (permissions.testFlag(permission))
            names.append(permissionName(permission));
    }
    return names.join(QLatin1Char(' '));
}

ExtensionPermissions fromNames(const QString &names)
{
    const QStringList list = names.split(QLatin1Char(' '));
    ExtensionPermissions permissions;
    for (ExtensionPermission permission : allPermissions())
        permissions.setFlag(permission, list.contains(permissionName(permission)));
    return permissions;
}

// Unlike QDir::removeRecursively(), this does not follow links that an extension left in its folder to
// delete what they lead to.
void deleteTree(const QString &path)
{
    std::error_code error;
    std::filesystem::remove_all(std::filesystem::path(path.toStdWString()), error);
    if (error)
        qWarning("Cannot delete %s: %s", qPrintable(QDir::toNativeSeparators(path)), error.message().c_str());
}

void discard(const QString &path) // on another thread; what is left over goes at the next start
{
    if (QFileInfo::exists(path))
        QThreadPool::globalInstance()->start([path] { deleteTree(path); });
}

} // namespace

struct ExtensionManager::Entry
{
    Info info;
    QString token;
    ExtensionProcess *process = nullptr; // lives on m_thread
    bool alive = false;                  // the program was started and has not ended
    int restarts = 0;
    QElapsedTimer started;
    std::unique_ptr<QTimer> timer;       // for whatever its state is waiting for
    std::function<void()> afterStop;
    bool leaving = false; // being replaced or removed: its switch does nothing

    ~Entry()
    {
        if (process)
            process->deleteLater();
    }
};

ExtensionManager::Folders ExtensionManager::Folders::standard()
{
    const QString base = Diagnostics::dataDirectory();
    return {base + QStringLiteral("/extensions"), base + QStringLiteral("/extension-data"),
            Diagnostics::logDirectory() + QStringLiteral("/extensions")};
}

ExtensionManager::ExtensionManager(ExtensionServer &server, QString language, Folders folders, QObject *parent)
    : QObject(parent)
    , m_server(server)
    , m_language(std::move(language))
    , m_folders(std::move(folders))
{
    connect(&m_server, &ExtensionServer::connectedChanged, this, &ExtensionManager::onConnected);
    connect(&m_server, &ExtensionServer::unresponsive, this, &ExtensionManager::onUnresponsive);
    connect(&m_server, &ExtensionServer::statusReported, this, [this](const QString &id, ExtensionStatus level, const QString &text) {
        Entry *entry = entryOf(id);
        if (!entry || !entry->info.connected)
            return;
        entry->info.level = level;
        entry->info.report = text;
        emit changed(id);
    });
    m_thread.setObjectName(QStringLiteral("extension programs"));
    m_thread.start();
}

ExtensionManager::~ExtensionManager()
{
    shutDown();
}

void ExtensionManager::shutDown()
{
    if (std::exchange(m_shutDown, true))
        return;
    disconnect(&m_server, nullptr, this, nullptr);
    m_cancelled = true;
    if (m_unpacking) {
        m_unpacking->disconnect(this);
        m_unpacking->wait();
        m_unpacking.reset();
    }
    const QDeadlineTimer deadline(m_timing.stopPatience);
    QList<ExtensionProcess *> polite;
    for (const auto &[id, entry] : m_entries) {
        entry->timer.reset();
        if (!entry->alive)
            continue;
        entry->process->disconnect(this);
        if (entry->info.connected || entry->info.state == State::Stopping)
            polite.append(entry->process);
        else // cannot be told
            QMetaObject::invokeMethod(entry->process, &ExtensionProcess::end);
        m_server.removeExtension(id);
    }
    for (ExtensionProcess *process : std::as_const(polite)) // each waits out what the ones before it left of the time
        QMetaObject::invokeMethod(process, [process, deadline] { process->endAfter(deadline); }, Qt::BlockingQueuedConnection);
    m_entries.clear(); // the rest of the programs end as their objects go
    m_thread.quit();
    m_thread.wait();
}

// ------------------------------------------------------------------ the installed list

void ExtensionManager::start(Launch launch)
{
    if (m_started)
        return;
    m_started = true;
    m_order = QSettings().value(kOrderKey).toStringList();
    clearLeftovers();
    readInstalled();
    announceList();
    if (launch == Launch::KeepOff)
        return;
    for (const auto &[id, entry] : m_entries) {
        if (entry->info.state == State::Off && QSettings().value(key(id, kEnabled), true).toBool())
            run(*entry);
    }
}

// The app was closed or ended in the middle of installing or removing something.
void ExtensionManager::clearLeftovers()
{
    const QDir programs(m_folders.programs);
    const QStringList names = programs.entryList(QDir::Dirs | QDir::Hidden | QDir::NoDotAndDotDot);
    for (const QString &name : names) {
        const QString path = programs.filePath(name);
        if (name.startsWith(kReplacedPrefix)) {
            const QString id = name.mid(kReplacedPrefix.size());
            if (names.contains(id) || !QDir().rename(path, programFolder(id)))
                discard(path);
        } else if (name.startsWith(kUnpackedPrefix) || name.startsWith(kRemovedPrefix)) {
            discard(path);
        }
    }
}

void ExtensionManager::readInstalled()
{
    const QStringList names = QDir(m_folders.programs).entryList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name);
    for (const QString &name : names) {
        if (!name.startsWith(QLatin1Char('.')))
            addInstalled(name);
    }
    // What is no longer there loses its approval, so that something else cannot take its place unnoticed.
    QSettings settings;
    settings.beginGroup(kGroup);
    const QStringList known = settings.childGroups();
    for (const QString &id : known) {
        if (!names.contains(id)) {
            settings.remove(id + QLatin1Char('/') + kApproved);
            settings.remove(id + QLatin1Char('/') + kEnabled);
        }
    }
}

void ExtensionManager::addInstalled(const QString &id)
{
    auto entry = std::make_unique<Entry>();
    Info &info = entry->info;
    info.id = id;
    info.folder = programFolder(id);
    const auto manifest = ExtensionManifest::load(info.folder, m_language, appVersion(), &info.problem);
    if (manifest && manifest->id != id)
        info.problem = QStringLiteral("manifest.json: \"id\" is not the name of the folder");
    if (manifest && info.problem.isEmpty()) {
        if (const auto themes = ThemeFile::readAll(*manifest, ThemeFile::folderReader(info.folder), m_language, &info.problem))
            info.themes = *themes;
    }
    if (!info.problem.isEmpty()) {
        info.state = State::Broken;
    } else {
        info.manifest = *manifest;
        const QSettings settings;
        const QVariant approved = settings.value(key(id, kApproved));
        info.state = approved.isValid() ? State::Off : State::NotApproved;
        // Permissions that a changed manifest adds are not included.
        info.allowed = fromNames(approved.toString()) & manifest->permissions;
        info.settings = manifest->checkedSettings(
            QJsonDocument::fromJson(settings.value(key(id, kSettings)).toString().toUtf8()).object());
    }
    m_entries[id] = std::move(entry);
}

QStringList ExtensionManager::ids() const
{
    QStringList list;
    for (const auto &entry : m_entries)
        list.append(entry.first);
    std::sort(list.begin(), list.end(), [this](const QString &a, const QString &b) {
        const auto place = [this](const QString &id) {
            const qsizetype index = m_order.indexOf(id);
            return index < 0 ? m_order.size() : index;
        };
        if (place(a) != place(b))
            return place(a) < place(b);
        const int order = QString::localeAwareCompare(find(a)->manifest.name, find(b)->manifest.name);
        return order != 0 ? order < 0 : a < b;
    });
    return list;
}

void ExtensionManager::announceList()
{
    m_server.setOrder(ids());
    emit listChanged();
}

void ExtensionManager::move(const QString &id, Direction direction)
{
    QStringList list = ids();
    const qsizetype from = list.indexOf(id);
    const qsizetype to = from + (direction == Direction::Up ? -1 : 1);
    if (from < 0 || to < 0 || to >= list.size())
        return;
    list.move(from, to);
    m_order = list;
    QSettings().setValue(kOrderKey, m_order);
    announceList();
}

QList<ThemeLook> ExtensionManager::themes() const
{
    QList<ThemeLook> list;
    for (const QString &id : ids()) {
        if (const Info *info = find(id); info->state != State::NotApproved)
            list += info->themes;
    }
    return list;
}

QList<ThemeLook> ExtensionManager::installedThemes(const Folders &folders, const QString &language)
{
    QList<ThemeLook> list;
    const QDir programs(folders.programs);
    for (const QString &id : programs.entryList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name)) {
        if (!QSettings().contains(key(id, kApproved)))
            continue;
        const QString folder = programs.filePath(id);
        const auto manifest = ExtensionManifest::load(folder, language, appVersion(), nullptr);
        if (manifest && manifest->id == id)
            list += ThemeFile::readAll(*manifest, ThemeFile::folderReader(folder), language, nullptr).value_or(QList<ThemeLook>());
    }
    return list;
}

const ExtensionManager::Info *ExtensionManager::find(const QString &id) const
{
    const auto it = m_entries.find(id);
    return it == m_entries.end() ? nullptr : &it->second->info;
}

ExtensionManager::Entry *ExtensionManager::entryOf(const QString &id)
{
    const auto it = m_entries.find(id);
    return it == m_entries.end() ? nullptr : it->second.get();
}

QString ExtensionManager::programFolder(const QString &id) const
{
    return m_folders.programs + QLatin1Char('/') + id;
}

QString ExtensionManager::dataFolder(const QString &id) const
{
    return m_folders.data + QLatin1Char('/') + id;
}

QString ExtensionManager::logFile(const QString &id) const
{
    return m_folders.logs + QLatin1Char('/') + id + QStringLiteral(".log");
}

QString ExtensionManager::token(const QString &id) const
{
    const auto it = m_entries.find(id);
    return it == m_entries.end() ? QString() : it->second->token;
}

// ------------------------------------------------------------------ what the user does

void ExtensionManager::setOn(const QString &id, bool on)
{
    Entry *entry = entryOf(id);
    if (!entry || entry->leaving || entry->info.state == State::Broken || entry->info.state == State::NotApproved)
        return;
    if (!entry->info.developer)
        QSettings().setValue(key(id, kEnabled), on);
    entry->restarts = 0;
    if (!on) {
        stop(*entry);
    } else if (entry->alive && !entry->info.isOn()) {
        stop(*entry, [this, entry] { run(*entry); }); // as soon as the last one is gone
    } else if (!entry->info.isOn()) {
        run(*entry);
    }
}

void ExtensionManager::approve(const QString &id)
{
    Entry *entry = entryOf(id);
    if (!entry || entry->leaving || entry->info.state != State::NotApproved)
        return;
    entry->info.allowed = entry->info.manifest.permissions;
    entry->info.state = State::Off;
    QSettings().setValue(key(id, kApproved), toNames(entry->info.allowed));
    if (!entry->info.manifest.hasProgram()) {
        announceList(); // there are more themes to choose from
        return;
    }
    setOn(id, true);
}

void ExtensionManager::setSetting(const QString &id, const QString &settingKey, const QJsonValue &value)
{
    Entry *entry = entryOf(id);
    if (!entry || entry->info.settings.value(settingKey) == value)
        return;
    QJsonObject settings = entry->info.settings;
    settings.insert(settingKey, value);
    entry->info.settings = entry->info.manifest.checkedSettings(settings);
    if (!entry->info.developer)
        QSettings().setValue(key(id, kSettings), QString::fromUtf8(QJsonDocument(entry->info.settings).toJson(QJsonDocument::Compact)));
    m_server.setSettings(id, entry->info.settings);
    emit changed(id);
}

void ExtensionManager::pressAction(const QString &id, const QString &settingKey)
{
    m_server.sendAction(id, settingKey);
}

// ------------------------------------------------------------------ running

void ExtensionManager::setState(Entry &entry, State state, const QString &problem)
{
    entry.info.state = state;
    entry.info.problem = problem;
    emit changed(entry.info.id);
}

void ExtensionManager::wait(Entry &entry, std::chrono::milliseconds delay, void (ExtensionManager::*then)(Entry &))
{
    entry.timer = std::make_unique<QTimer>();
    entry.timer->setSingleShot(true);
    connect(entry.timer.get(), &QTimer::timeout, this, [this, &entry, then] {
        entry.timer.release()->deleteLater(); // it is the one calling
        (this->*then)(entry);
    });
    entry.timer->start(delay);
}

void ExtensionManager::run(Entry &entry)
{
    Info &info = entry.info;
    entry.timer.reset();
    if (!info.manifest.hasProgram())
        return;
    const auto running = std::count_if(m_entries.cbegin(), m_entries.cend(), [](const auto &e) { return e.second->alive; });
    if (running >= kMaxRunning) {
        setState(entry, State::TooMany);
        return;
    }
    QString error;
    if (!m_server.start(&error)) {
        setState(entry, State::DidNotStart, error);
        return;
    }
    const QString data = dataFolder(info.id);
    if (!QDir().mkpath(data)) {
        setState(entry, State::DidNotStart, QStringLiteral("cannot create %1").arg(QDir::toNativeSeparators(data)));
        return;
    }
    entry.token = m_server.addExtension(info.manifest, info.allowed, info.settings, info.developer ? entry.token : QString());
    if (!entry.process) {
        entry.process = new ExtensionProcess;
        entry.process->moveToThread(&m_thread);
        connect(entry.process, &ExtensionProcess::ended, this,
                [this, id = info.id](int exitCode, const QString &problem) { onEnded(id, exitCode, problem); });
    }
    entry.alive = true;
    entry.started.start();
    const QString log = logFile(info.id);
    const ExtensionProcess::Start start{
        info.folder + QLatin1Char('/') + info.manifest.program,
        info.manifest.arguments,
        info.folder,
        {{QStringLiteral("VMAB_EXTENSION_URL"), m_server.url()},
         {QStringLiteral("VMAB_EXTENSION_TOKEN"), entry.token},
         {QStringLiteral("VMAB_EXTENSION_DATA"), QDir::toNativeSeparators(data)},
         {QStringLiteral("VMAB_LANGUAGE"), m_language}},
        log,
        log.chopped(4) + QStringLiteral("_old.log"), // no id has a "_", so this cannot be another one's log
    };
    QMetaObject::invokeMethod(entry.process, [process = entry.process, start] { process->start(start); });
    setState(entry, State::Starting);
    wait(entry, m_timing.helloPatience, &ExtensionManager::onNoHello);
}

// Ends it whatever it is doing; ended() follows.
void ExtensionManager::endProgram(Entry &entry)
{
    QMetaObject::invokeMethod(entry.process, &ExtensionProcess::end);
}

void ExtensionManager::stop(Entry &entry, std::function<void()> then)
{
    entry.afterStop = std::move(then);
    if (!entry.alive) {
        entry.timer.reset();
        setState(entry, State::Off);
        if (const auto next = std::exchange(entry.afterStop, {}))
            next();
        return;
    }
    if (entry.info.state == State::Stopping)
        return;
    const bool canBeTold = entry.info.connected;
    m_server.removeExtension(entry.info.id); // sends "shutdown"
    entry.info.connected = false;
    entry.info.report.clear();
    setState(entry, State::Stopping);
    if (canBeTold) {
        wait(entry, m_timing.stopPatience, &ExtensionManager::onStopTooSlow);
    } else {
        entry.timer.reset();
        endProgram(entry);
    }
}

void ExtensionManager::onStopTooSlow(Entry &entry)
{
    endProgram(entry);
}

void ExtensionManager::onNoHello(Entry &entry)
{
    qWarning("Extension %s said no hello in %lld s; ending it", qPrintable(entry.info.id),
             static_cast<long long>(std::chrono::duration_cast<std::chrono::seconds>(m_timing.helloPatience).count()));
    m_server.removeExtension(entry.info.id);
    setState(entry, State::DidNotStart);
    endProgram(entry);
}

void ExtensionManager::onUnresponsive(const QString &id)
{
    Entry *entry = entryOf(id);
    // The author's own may be standing at a breakpoint.
    if (!entry || !entry->alive || entry->info.developer || entry->info.state != State::Running)
        return;
    qWarning("Extension %s does not answer; ending it", qPrintable(id));
    endProgram(*entry);
}

void ExtensionManager::onConnected(const QString &id, bool connected)
{
    Entry *entry = entryOf(id);
    if (!entry || entry->info.state == State::Stopping || entry->info.state == State::DidNotStart)
        return;
    entry->info.connected = connected;
    entry->info.level = ExtensionStatus::Ok; // what an earlier connection reported no longer holds
    entry->info.report.clear();
    if (connected && entry->info.state == State::Starting) {
        entry->timer.reset();
        entry->info.state = State::Running;
    }
    emit changed(id);
}

void ExtensionManager::onEnded(const QString &id, int exitCode, const QString &error)
{
    Entry *entry = entryOf(id);
    if (!entry)
        return;
    const State before = entry->info.state;
    entry->alive = false;
    entry->timer.reset();
    entry->info.connected = false;
    entry->info.report.clear();
    m_server.removeExtension(id); // its token ends with it
    openToDeveloper(*entry);
    if (before == State::Stopping) {
        setState(*entry, State::Off);
        if (const auto next = std::exchange(entry->afterStop, {}))
            next(); // may delete the entry
        return;
    }
    if (before == State::DidNotStart)
        return;
    if (!error.isEmpty()) {
        qWarning("Extension %s could not start: %s", qPrintable(id), qPrintable(error));
        setState(*entry, State::DidNotStart, error);
        return;
    }
    if (entry->started.durationElapsed() >= m_timing.stableAfter)
        entry->restarts = 0;
    qWarning("Extension %s exited by itself (code %d)", qPrintable(id), exitCode);
    if (static_cast<size_t>(entry->restarts) >= m_timing.restartDelays.size()) {
        setState(*entry, State::StoppedWorking);
        return;
    }
    const auto delay = m_timing.restartDelays[static_cast<size_t>(entry->restarts++)];
    setState(*entry, State::Restarting);
    wait(*entry, delay, &ExtensionManager::run);
}

// ------------------------------------------------------------------ installing and removing

void ExtensionManager::install(std::unique_ptr<ExtensionPackage> package)
{
    Q_ASSERT(m_started && !isInstalling());
    const ExtensionManifest manifest = package->manifest();
    const auto held = std::make_shared<std::unique_ptr<ExtensionPackage>>(std::move(package));
    const QString unpacked = m_folders.programs + QLatin1Char('/') + uniqueName(kUnpackedPrefix);
    const auto error = std::make_shared<QString>();
    m_cancelled = false;
    m_unpacking.reset(QThread::create([this, held, unpacked, error] {
        if (!(*held)->unpack(unpacked, m_cancelled, error.get()))
            deleteTree(unpacked);
        held->reset(); // the user may do with the file as they like again
    }));
    connect(m_unpacking.get(), &QThread::finished, this, [this, manifest, unpacked, error] {
        m_unpacking.release()->deleteLater();
        if (!error->isEmpty()) {
            emit installed(manifest.name, *error);
            return;
        }
        m_swapping = true;
        auto next = [this, unpacked, manifest] { swapIn(unpacked, manifest, kRenameTries); };
        if (Entry *old = entryOf(manifest.id)) {
            old->leaving = true;
            stop(*old, next);
        } else {
            next();
        }
    });
    m_unpacking->start();
}

// The old version steps aside, the new one takes its place; if that fails the old one comes back.
void ExtensionManager::swapIn(const QString &unpacked, const ExtensionManifest &manifest, int triesLeft)
{
    const QString &id = manifest.id;
    const QString folder = programFolder(id);
    const QString replaced = m_folders.programs + QLatin1Char('/') + kReplacedPrefix + id;
    const bool hadEntry = entryOf(id) != nullptr;
    const bool hadFolder = QFileInfo::exists(folder);
    deleteTree(replaced); // from an earlier update, if it could not be deleted then
    bool done = !hadFolder || QDir().rename(folder, replaced);
    if (done && !QDir().rename(unpacked, folder)) {
        done = false;
        if (hadFolder && !QDir().rename(replaced, folder))
            qWarning("Cannot bring back the earlier version of %s; it returns at the next start", qPrintable(id));
    }
    if (!done && triesLeft > 0) {
        QTimer::singleShot(kRenamePause, this, [=, this] { swapIn(unpacked, manifest, triesLeft - 1); });
        return;
    }
    m_swapping = false;
    if (!done) {
        discard(unpacked);
        if (hadEntry)
            bringBack(id);
        emit installed(manifest.name, QStringLiteral("cannot write to %1").arg(QDir::toNativeSeparators(folder)));
        return;
    }
    discard(replaced);
    {
        QSettings settings;
        settings.setValue(key(id, kApproved), toNames(manifest.permissions));
        // An update leaves the switch as it was; something new is on.
        if (!hadFolder || !settings.contains(key(id, kEnabled)))
            settings.setValue(key(id, kEnabled), true);
    }
    bringBack(id);
    emit installed(manifest.name, QString());
}

// Lists what is in the folder now, and starts it if it is switched on.
void ExtensionManager::bringBack(const QString &id)
{
    if (Entry *entry = entryOf(id); entry && entry->info.developer && !QFileInfo::exists(programFolder(id))) {
        entry->leaving = false; // it was only loaded, and still is
        return;
    }
    m_server.removeExtension(id);
    m_entries.erase(id);
    addInstalled(id);
    announceList();
    if (Entry *entry = entryOf(id); entry->info.state == State::Off && QSettings().value(key(id, kEnabled), true).toBool())
        run(*entry);
}

void ExtensionManager::remove(const QString &id, OwnFiles files)
{
    Entry *entry = entryOf(id);
    if (!entry || entry->leaving)
        return;
    entry->leaving = true;
    if (entry->info.developer) {
        stop(*entry, [this, id] {
            m_server.removeExtension(id);
            m_entries.erase(id);
            announceList();
        });
        return;
    }
    stop(*entry, [this, id, files] { finishRemove(id, files, kRenameTries); });
}

void ExtensionManager::finishRemove(const QString &id, OwnFiles files, int triesLeft)
{
    const Entry *entry = entryOf(id);
    if (!entry)
        return;
    const QString folder = programFolder(id);
    const QString aside = m_folders.programs + QLatin1Char('/') + uniqueName(kRemovedPrefix);
    if (QFileInfo::exists(folder) && !QDir().rename(folder, aside)) {
        if (triesLeft > 0) {
            QTimer::singleShot(kRenamePause, this, [=, this] { finishRemove(id, files, triesLeft - 1); });
            return;
        }
        const QString name = entry->info.manifest.name.isEmpty() ? id : entry->info.manifest.name;
        QSettings().setValue(key(id, kEnabled), false);
        bringBack(id);
        emit removeFailed(name, QStringLiteral("cannot delete %1").arg(QDir::toNativeSeparators(folder)));
        return;
    }
    discard(aside);
    if (files == OwnFiles::Delete) {
        discard(dataFolder(id));
        QFile::remove(logFile(id));
        QFile::remove(logFile(id).chopped(4) + QStringLiteral("_old.log"));
    }
    QSettings().remove(kGroup + QLatin1Char('/') + id);
    if (m_order.removeAll(id) > 0)
        QSettings().setValue(kOrderKey, m_order);
    m_entries.erase(id);
    announceList();
}

// ------------------------------------------------------------------ developer tools

bool ExtensionManager::load(const QString &folder, const ExtensionManifest &manifest)
{
    if (Entry *entry = entryOf(manifest.id)) {
        if (!entry->info.developer)
            return false;
        if (entry->leaving)
            return true;
        entry->leaving = true;
        // Loaded before: replaced, with a new token.
        stop(*entry, [this, folder, manifest] {
            m_server.removeExtension(manifest.id);
            m_entries.erase(manifest.id);
            load(folder, manifest);
        });
        return true;
    }
    auto added = std::make_unique<Entry>();
    Entry &entry = *added;
    entry.info.id = manifest.id;
    entry.info.manifest = manifest;
    entry.info.folder = folder;
    entry.info.allowed = manifest.permissions;
    entry.info.settings = manifest.defaultSettings();
    entry.info.developer = true;
    entry.info.themes = ThemeFile::readAll(manifest, ThemeFile::folderReader(folder), m_language, nullptr).value_or(QList<ThemeLook>());
    m_entries[manifest.id] = std::move(added);
    if (!manifest.hasProgram()) {
        announceList();
        return true;
    }
    QString error;
    if (m_server.start(&error)) {
        openToDeveloper(entry);
    } else {
        entry.info.state = State::DidNotStart;
        entry.info.problem = error;
    }
    announceList();
    // A program that is run by hand, such as a script, need not be there.
    if (QFileInfo::exists(folder + QLatin1Char('/') + manifest.program))
        run(entry);
    return true;
}

// While the app does not run it, the author may, with the same token until the app closes.
void ExtensionManager::openToDeveloper(Entry &entry)
{
    if (entry.info.developer)
        entry.token = m_server.addExtension(entry.info.manifest, entry.info.allowed, entry.info.settings, entry.token);
}
