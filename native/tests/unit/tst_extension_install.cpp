// Installing and running extensions: packages (hostile ones too), the manager with real programs, and the page.
#include "TestSupport.h"

#include "app/SelfTest.h"
#include "app/Theme.h"
#include "app/ToggleSwitch.h"
#include "extensions/ExtensionManager.h"
#include "extensions/ExtensionPackage.h"
#include "extensions/ExtensionServer.h"
#include "extensions/ExtensionsPage.h"
#include "extensions/GuideDialog.h"

#include <QClipboard>
#include <QComboBox>
#include <QDesktopServices>
#include <QDir>
#include <QDoubleSpinBox>
#include <QFile>
#include <QJsonDocument>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QProcess>
#include <QPushButton>
#include <QScrollArea>
#include <QSettings>
#include <QSignalSpy>
#include <QTabBar>
#include <QUrl>

#include <chrono>

#include <windows.h>

using namespace TestSupport;
using namespace std::chrono_literals;
using State = ExtensionManager::State;

namespace {

const QVersionNumber kApp(9, 8, 7); // as TestSupport::Environment says
const QString kId = QStringLiteral("com.example.probe");

// ---- zip files, with every field open to lies

struct ZipEntry
{
    QByteArray name;
    QByteArray data;
    bool deflated = false;
    quint32 attributes = 0;
    quint16 flags = 0;
    qint64 claimedSize = -1; // unpacked
    bool wrongChecksum = false;
};

quint32 crc32(const QByteArray &data)
{
    quint32 crc = 0xffffffff;
    for (const char c : data) {
        crc ^= static_cast<quint8>(c);
        for (int bit = 0; bit < 8; ++bit)
            crc = (crc >> 1) ^ ((crc & 1) ? 0xedb88320 : 0);
    }
    return ~crc;
}

template <typename... T>
QByteArray little(T... values)
{
    QByteArray out;
    (out.append(reinterpret_cast<const char *>(&values), sizeof(values)), ...);
    return out;
}

QByteArray zip(const QList<ZipEntry> &entries)
{
    QByteArray out;
    QByteArray directory;
    for (const ZipEntry &e : entries) {
        // qCompress() adds a size and the zlib header and checksum around the raw data that a zip has.
        const QByteArray packed = e.deflated ? qCompress(e.data).mid(6).chopped(4) : e.data;
        const quint32 crc = crc32(e.data) ^ (e.wrongChecksum ? 1u : 0u);
        const auto size = static_cast<quint32>(e.claimedSize >= 0 ? e.claimedSize : e.data.size());
        const auto method = static_cast<quint16>(e.deflated ? 8 : 0);
        const QByteArray common = little(e.flags, method, quint16(0), quint16(0x21), crc, static_cast<quint32>(packed.size()), size,
                                         static_cast<quint16>(e.name.size()), quint16(0));
        const auto offset = static_cast<quint32>(out.size());
        out += little(quint32(0x04034b50), quint16(20)) + common + e.name + packed;
        directory += little(quint32(0x02014b50), quint16(20), quint16(20)) + common
                     + little(quint16(0), quint16(0), quint16(0), e.attributes, offset) + e.name;
    }
    const auto count = static_cast<quint16>(entries.size());
    return out + directory + little(quint32(0x06054b50), quint16(0), quint16(0), count, count, static_cast<quint32>(directory.size()),
                                    static_cast<quint32>(out.size()), quint16(0));
}

// ---- the probe as an extension

QJsonObject probeManifest(const QJsonArray &arguments = {}, const char *version = "1.0.0")
{
    return {{"manifest", 1},
            {"id", kId},
            {"name", "Probe"},
            {"version", version},
            {"author", "Tests"},
            {"description", "For the tests."},
            {"api", 1},
            {"minAppVersion", "0.2.0"},
            {"run", QJsonObject{{"program", "bin/probe.exe"}, {"arguments", arguments}}},
            {"permissions", QJsonArray{"pose.read"}},
            {"settings", QJsonArray{QJsonObject{{"key", "speed"}, {"type", "number"}, {"label", "Speed"}, {"min", 0.5}, {"max", 2}, {"step", 0.25}, {"default", 1}},
                                    QJsonObject{{"key", "hand"}, {"type", "choice"}, {"label", "Hand"}, {"default", "right"},
                                                {"options", QJsonArray{QJsonObject{{"value", "left"}, {"label", "Left"}},
                                                                       QJsonObject{{"value", "right"}, {"label", "Right"}}}}},
                                    QJsonObject{{"key", "loop"}, {"type", "toggle"}, {"label", "Loop & repeat"}, {"default", true}},
                                    QJsonObject{{"key", "greeting"}, {"type", "text"}, {"label", "Greeting"}, {"default", "hi"}},
                                    QJsonObject{{"key", "test"}, {"type", "action"}, {"label", "Wave now"}}}}};
}

QByteArray toBytes(const QJsonObject &object) { return QJsonDocument(object).toJson(); }

QByteArray readAll(const QString &path)
{
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}

void writeAll(const QString &path, const QByteArray &data)
{
    QDir().mkpath(QFileInfo(path).path());
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly) || file.write(data) != data.size())
        qFatal("cannot write %s", qPrintable(path));
}

QByteArray probeProgram()
{
    static const QByteArray program = readAll(QCoreApplication::applicationDirPath() + QStringLiteral("/extension_probe.exe"));
    if (program.isEmpty())
        qFatal("extension_probe.exe is missing");
    return program;
}

QList<ZipEntry> probeFiles(const QJsonObject &manifest)
{
    return {{"manifest.json", toBytes(manifest), true}, {"bin/", {}}, {"bin/probe.exe", probeProgram(), true}};
}

bool isRunning(qint64 pid)
{
    const HANDLE process = OpenProcess(SYNCHRONIZE, FALSE, static_cast<DWORD>(pid));
    if (!process)
        return false;
    const bool running = WaitForSingleObject(process, 0) == WAIT_TIMEOUT;
    CloseHandle(process);
    return running;
}

ExtensionManager::Timing quick()
{
    ExtensionManager::Timing timing;
    timing.helloPatience = 8s;
    timing.restartDelays = {50ms, 100ms, 150ms};
    return timing;
}

// A folder for the extensions, with a server and a manager as in the app.
struct App
{
    QTemporaryDir dir;
    ExtensionManager::Folders folders{dir.filePath("programs"), dir.filePath("data"), dir.filePath("logs")};
    std::unique_ptr<ExtensionServer> server;
    std::unique_ptr<ExtensionManager> manager;

    App()
    {
        QSettings().remove(QStringLiteral("extensions"));
        open();
    }
    void open(ExtensionManager::Launch launch = ExtensionManager::Launch::Start)
    {
        create();
        manager->start(launch);
    }
    void create()
    {
        close();
        server = std::make_unique<ExtensionServer>();
        manager = std::make_unique<ExtensionManager>(*server, QStringLiteral("en"), folders);
        manager->setTiming(quick());
    }
    void close()
    {
        manager.reset();
        server.reset();
    }
    QString package(const QJsonObject &manifest, const char *name = "probe.vmabext") const
    {
        const QString path = dir.filePath(QLatin1String(name));
        writeAll(path, zip(probeFiles(manifest)));
        return path;
    }
    // Returns the error, empty if it worked.
    QString install(const QJsonObject &manifest) const
    {
        QString error;
        auto opened = ExtensionPackage::open(package(manifest), QStringLiteral("en"), kApp, &error);
        if (!opened)
            return error;
        QSignalSpy done(manager.get(), &ExtensionManager::installed);
        manager->install(std::move(opened));
        if (!done.wait(20'000))
            return QStringLiteral("nothing happened");
        return done.first().at(1).toString();
    }
    const ExtensionManager::Info *info(const QString &id = kId) const { return manager->find(id); }
    bool reaches(State state, int milliseconds = 15'000, const QString &id = kId) const
    {
        const bool reached = QTest::qWaitFor([&] { return info(id) && info(id)->state == state; }, milliseconds);
        if (!reached)
            qWarning("state is %d, not %d", info(id) ? int(info(id)->state) : -1, int(state));
        return reached;
    }
    QList<qint64> starts(const QString &id = kId) const
    {
        QList<qint64> pids;
        const QList<QByteArray> lines = readAll(folders.data + QLatin1Char('/') + id + QStringLiteral("/starts.txt")).split('\n');
        for (const QByteArray &line : lines) {
            if (!line.trimmed().isEmpty())
                pids.append(line.trimmed().toLongLong());
        }
        return pids;
    }
    QString file(const char *name) const { return folders.data + QLatin1Char('/') + kId + QLatin1Char('/') + QLatin1String(name); }
    QString folder() const { return folders.programs + QLatin1Char('/') + kId; }
};

#define VERIFY_INSTALLED(app, manifest)                                                                                \
    do {                                                                                                               \
        const QString installError = (app).install(manifest);                                                          \
        QVERIFY2(installError.isEmpty(), qPrintable(installError));                                                    \
    } while (false)

} // namespace

class ExtensionInstallTest : public QObject
{
    Q_OBJECT

private slots:
    void initTestCase();
    void cleanupTestCase();

    void unpacks();
    void keepsTheDownloadMark();
    void refusesBadPackages_data();
    void refusesBadPackages();
    void refusesWhileUnpacking_data();
    void refusesWhileUnpacking();
    void holdsThePackage();

    void installsRunsAndRemoves();
    void passesSettingsAndActions();
    void remembersAcrossStarts();
    void updates();
    void bringsTheOldVersionBack();
    void keepsLinksWhenRemoving();
    void needsApproval();
    void approvalDoesNotGrow();
    void approvalGoesWithTheFolder();
    void showsBrokenOnes();
    void keepsTheOrder();
    void checksPackages();
    void finishesInterruptedWork();

    void restartsThenGivesUp();
    void endsWhatSaysNoHello();
    void endsWhatHangs();
    void endsWhatDoesNotStop();
    void endsChildrenToo();
    void reportsWhatCannotStart();
    void keepsTheLogShort();
    void switchesQuickly();
    void runsSixteenAtMost();
    void closesTogether();
    void nothingOutlivesTheApp();

    void loadsFolders();
    void pageInstalls();
    void pageUpdates();
    void pageApproves();
    void pageMoves();
    void pageRemoves();
    void pageHasSettings();
    void pageShowsGuides();
    void guideFitsLargeText();
    void pageShowsProblems();
    void pageOfASecondCopy();
    void pageLoadsFolders();
    void pageStaysNarrow();

public slots:
    void openedUrl(const QUrl &url) { m_openedUrls.append(url); }

private:
    QTemporaryDir m_dir;
    QList<QUrl> m_openedUrls;
};

void ExtensionInstallTest::initTestCase()
{
    SetErrorMode(0); // as for an app started from Explorer; shells may turn the error boxes of Windows off
    Theme::instance().install(*qApp);
    QDesktopServices::setUrlHandler(QStringLiteral("file"), this, "openedUrl");
}

void ExtensionInstallTest::cleanupTestCase()
{
    QDesktopServices::unsetUrlHandler(QStringLiteral("file"));
}

// ------------------------------------------------------------------ packages

void ExtensionInstallTest::unpacks()
{
    const QByteArray large(300'000, 'z');
    QList<ZipEntry> files = probeFiles(probeManifest());
    files += {{"stored.txt", "abc"}, {"data/large.bin", large, true}, {"empty/", {}}, {"\xc3\xa9t\xc3\xa9.txt", "utf-8", false, 0, 0x800}, {"nothing.txt", {}}};
    const QString path = m_dir.filePath("good.vmabext");
    writeAll(path, zip(files));
    QString error;
    const auto package = ExtensionPackage::open(path, QStringLiteral("en"), kApp, &error);
    QVERIFY2(package, qPrintable(error));
    QCOMPARE(package->manifest().id, kId);
    const QString folder = m_dir.filePath("good");
    QVERIFY(!QFileInfo::exists(folder));
    QVERIFY2(package->unpack(folder, false, &error), qPrintable(error));
    QCOMPARE(readAll(folder + "/bin/probe.exe"), probeProgram());
    QCOMPARE(readAll(folder + "/stored.txt"), QByteArray("abc"));
    QCOMPARE(readAll(folder + "/data/large.bin"), large);
    QCOMPARE(readAll(folder + QStringLiteral("/été.txt")), QByteArray("utf-8"));
    QVERIFY(QFileInfo(folder + "/empty").isDir());
    QCOMPARE(QFileInfo(folder + "/nothing.txt").size(), 0);
    QVERIFY(!QFileInfo::exists(folder + "/bin/probe.exe:Zone.Identifier"));
    QVERIFY(!package->unpack(folder, false, &error)); // never into a folder that is there
}

void ExtensionInstallTest::keepsTheDownloadMark()
{
    const QByteArray mark = "[ZoneTransfer]\r\nZoneId=3\r\n";
    const QString path = m_dir.filePath("marked.vmabext");
    writeAll(path, zip(probeFiles(probeManifest())));
    writeAll(path + ":Zone.Identifier", mark);
    QString error;
    const auto package = ExtensionPackage::open(path, QStringLiteral("en"), kApp, &error);
    QVERIFY2(package && package->unpack(m_dir.filePath("marked"), false, &error), qPrintable(error));
    QCOMPARE(readAll(m_dir.filePath("marked/bin/probe.exe:Zone.Identifier")), mark);
    QCOMPARE(readAll(m_dir.filePath("marked/manifest.json:Zone.Identifier")), QByteArray());
}

void ExtensionInstallTest::refusesBadPackages_data()
{
    QTest::addColumn<QByteArray>("data");
    QTest::addColumn<QString>("why");
    const auto with = [](const QList<ZipEntry> &more) { return zip(probeFiles(probeManifest()) + more); };
    const auto named = [&](const char *name) { return with({{name, "x"}}); };
    const auto manifest = [](const char *key, const QJsonValue &value) {
        QJsonObject json = probeManifest();
        json[QLatin1String(key)] = value;
        return zip(probeFiles(json));
    };
    QTest::newRow("empty file") << QByteArray() << "zip file";
    QTest::newRow("not a zip") << QByteArray(5000, 'x') << "zip file";
    QTest::newRow("cut off") << with({}).chopped(30) << "zip file";
    QTest::newRow("no files") << zip({}) << "manifest.json";
    QTest::newRow("no manifest") << zip({{"bin/probe.exe", "x"}}) << "no manifest.json";
    QTest::newRow("manifest in a folder") << zip({{"probe/manifest.json", toBytes(probeManifest())}}) << "no manifest.json";
    QTest::newRow("huge manifest") << zip({{"manifest.json", QByteArray(300 * 1024, ' '), true}}) << "larger than 256 KB";
    QTest::newRow("bad manifest") << manifest("id", "nodots") << "\"id\"";
    QTest::newRow("newer app") << manifest("minAppVersion", "10.0.0") << "10.0.0 or newer";
    QTest::newRow("missing program") << zip({{"manifest.json", toBytes(probeManifest())}}) << "not in the package";
    QTest::newRow("missing icon") << manifest("icon", "icon.png") << "\"icon.png\"";
    QTest::newRow("parent folder") << named("../evil.exe") << "unsafe name";
    QTest::newRow("hidden parent folder") << named("bin/../../evil.exe") << "unsafe name";
    QTest::newRow("absolute") << named("/evil.exe") << "unsafe name";
    QTest::newRow("drive") << named("C:/evil.exe") << "unsafe name";
    QTest::newRow("stream") << named("bin/probe.exe:evil") << "unsafe name";
    QTest::newRow("backslash") << named("..\\evil.exe") << "unsafe name";
    QTest::newRow("device") << named("bin/con.txt") << "unsafe name";
    QTest::newRow("dot at the end") << named("bin/probe.exe.") << "unsafe name";
    QTest::newRow("space at the end") << named("bin /x") << "unsafe name";
    QTest::newRow("no name") << named("") << "unsafe name";
    QTest::newRow("long name") << with({{QByteArray(600, 'n'), "x"}}) << "too long";
    QTest::newRow("not UTF-8") << named("caf\xe9.txt") << "UTF-8";
    QTest::newRow("link") << with({{"link", "C:/Windows", false, 0120777u << 16}}) << "is a link";
    QTest::newRow("junction") << with({{"link", "x", false, FILE_ATTRIBUTE_REPARSE_POINT}}) << "is a link";
    QTest::newRow("encrypted") << with({{"secret", "x", false, 0, 1}}) << "encrypted";
    QTest::newRow("twice") << with({{"BIN/Probe.exe", "x"}}) << "twice";
    QTest::newRow("file and folder") << with({{"bin", "x"}}) << "same name";
    QTest::newRow("too many files") << with({{"1", "x"}, {"2", "x"}, {"3", "x"}, {"4", "x"}, {"5", "x"}, {"6", "x"}, {"7", "x"}, {"8", "x"}}) << "more than 10 files";
    QTest::newRow("too large") << with({{"large", QByteArray(3 * 1024 * 1024, 'x'), true}}) << "more than 2 MB";
    QTest::newRow("too large as a file") << with({{"large", QByteArray(1200 * 1024, 'x')}}) << "larger than 1 MB";
}

void ExtensionInstallTest::refusesBadPackages()
{
    QFETCH(QByteArray, data);
    QFETCH(QString, why);
    const QString path = m_dir.filePath("bad.vmabext");
    writeAll(path, data);
    QString error;
    const ExtensionPackage::Limits limits{1024 * 1024, 2 * 1024 * 1024, 10};
    QVERIFY(!ExtensionPackage::open(path, QStringLiteral("en"), kApp, &error, limits));
    QVERIFY2(error.contains(why), qPrintable(error));
}

void ExtensionInstallTest::refusesWhileUnpacking_data()
{
    QTest::addColumn<QByteArray>("data");
    QTest::addColumn<bool>("cancelled");
    const auto with = [](const ZipEntry &more) { return zip(probeFiles(probeManifest()) + QList{more}); };
    // Opening believes the size that the zip claims; what really comes out must not.
    QTest::newRow("larger than it says") << with({"bomb", QByteArray(3 * 1024 * 1024, 'x'), true, 0, 0, 10}) << false;
    QTest::newRow("smaller than it says") << with({"short", "abc", true, 0, 0, 1000}) << false;
    QTest::newRow("wrong checksum") << with({"damaged", "abc", true, 0, 0, -1, true}) << false;
    QTest::newRow("cancelled") << with({"fine", "abc"}) << true;
}

void ExtensionInstallTest::refusesWhileUnpacking()
{
    QFETCH(QByteArray, data);
    QFETCH(bool, cancelled);
    const QString path = m_dir.filePath("liar.vmabext");
    writeAll(path, data);
    QString error;
    const auto package = ExtensionPackage::open(path, QStringLiteral("en"), kApp, &error, {1024 * 1024, 2 * 1024 * 1024, 10});
    if (!package) // refused even earlier is fine
        return;
    const QTemporaryDir target;
    const std::atomic_bool stop = cancelled;
    QVERIFY(!package->unpack(target.filePath("out"), stop, &error));
    QVERIFY(!error.isEmpty());
    qint64 written = 0;
    for (const QFileInfo &file : QDir(target.filePath("out")).entryInfoList(QDir::Files))
        written += file.size();
    QVERIFY2(written <= 2 * 1024 * 1024, qPrintable(QString::number(written)));
}

// What the user approved cannot be swapped for something else before it is unpacked.
void ExtensionInstallTest::holdsThePackage()
{
    const QString path = m_dir.filePath("held.vmabext");
    writeAll(path, zip(probeFiles(probeManifest())));
    auto package = ExtensionPackage::open(path, QStringLiteral("en"), kApp, nullptr);
    QVERIFY(package);
    QFile file(path);
    QVERIFY(!file.open(QIODevice::ReadWrite));
    QVERIFY(!QFile::remove(path));
    package.reset();
    QVERIFY(QFile::remove(path));
}

// ------------------------------------------------------------------ the manager

void ExtensionInstallTest::installsRunsAndRemoves()
{
    App app;
    QVERIFY(app.server->url().isEmpty()); // nothing installed, nothing listens
    VERIFY_INSTALLED(app, probeManifest());
    QVERIFY(app.reaches(State::Running));
    QVERIFY(app.info()->isOn() && app.info()->connected);
    QTRY_COMPARE(app.info()->report, QStringLiteral("speed 1"));
    QCOMPARE(app.info()->allowed, ExtensionPermissions(ExtensionPermission::PoseRead));
    QCOMPARE(QDir(app.folders.programs).entryList(QDir::Dirs | QDir::Hidden | QDir::NoDotAndDotDot), QStringList{kId});
    const qint64 pid = app.starts().value(0);
    QVERIFY(isRunning(pid));

    app.manager->setOn(kId, false);
    QCOMPARE(app.info()->state, State::Stopping);
    QVERIFY(app.reaches(State::Off));
    QVERIFY(!isRunning(pid));
    QCOMPARE(readAll(app.file("goodbye.txt")), QByteArray("bye\n")); // it was asked, not killed
    app.manager->setOn(kId, true);
    QVERIFY(app.reaches(State::Running));
    QCOMPARE(app.starts().size(), 2);

    app.manager->remove(kId, ExtensionManager::OwnFiles::Keep);
    QTRY_VERIFY(!app.info());
    QVERIFY(!isRunning(app.starts().value(1)));
    QVERIFY(!QFileInfo::exists(app.folder()));
    QVERIFY(QFileInfo::exists(app.file("starts.txt")));
    QVERIFY(!QSettings().contains(QStringLiteral("extensions/%1/approved").arg(kId)));

    VERIFY_INSTALLED(app, probeManifest());
    app.manager->remove(kId, ExtensionManager::OwnFiles::Delete);
    QTRY_VERIFY(!app.info());
    QTRY_VERIFY(!QFileInfo::exists(app.file("")));
    QTRY_VERIFY(QDir(app.folders.programs).isEmpty(QDir::AllEntries | QDir::Hidden | QDir::NoDotAndDotDot));
}

void ExtensionInstallTest::passesSettingsAndActions()
{
    App app;
    VERIFY_INSTALLED(app, probeManifest());
    QVERIFY(app.reaches(State::Running));
    app.manager->setSetting(kId, QStringLiteral("speed"), 1.5);
    QTRY_COMPARE(app.info()->report, QStringLiteral("speed 1.5"));
    app.manager->pressAction(kId, QStringLiteral("test"));
    QTRY_COMPARE(app.info()->report, QStringLiteral("pressed test"));
    app.manager->setSetting(kId, QStringLiteral("speed"), 99); // out of its range
    QCOMPARE(app.info()->settings["speed"].toDouble(), 1.0);
    app.manager->setSetting(kId, QStringLiteral("unknown"), 1);
    QVERIFY(!app.info()->settings.contains("unknown"));
}

void ExtensionInstallTest::remembersAcrossStarts()
{
    App app;
    VERIFY_INSTALLED(app, probeManifest());
    app.manager->setSetting(kId, QStringLiteral("speed"), 1.5);
    app.open();
    QVERIFY(app.reaches(State::Running));
    QTRY_COMPARE(app.info()->report, QStringLiteral("speed 1.5"));

    app.open(ExtensionManager::Launch::KeepOff); // --no-extensions
    QCOMPARE(app.info()->state, State::Off);
    app.open(); // which changed nothing for the next time
    QVERIFY(app.reaches(State::Running));
    app.manager->setOn(kId, false);
    app.open();
    QCOMPARE(app.info()->state, State::Off);
}

void ExtensionInstallTest::updates()
{
    App app;
    VERIFY_INSTALLED(app, probeManifest());
    QVERIFY(app.reaches(State::Running));
    app.manager->setSetting(kId, QStringLiteral("speed"), 1.5);
    app.manager->setSetting(kId, QStringLiteral("hand"), QStringLiteral("left"));
    const qint64 oldPid = app.starts().value(0);

    QJsonObject next = probeManifest({}, "2.0.0");
    next["permissions"] = QJsonArray{"app.control"};
    QJsonArray settings = next["settings"].toArray();
    settings[1] = QJsonObject{{"key", "hand"}, {"type", "toggle"}, {"label", "Hand"}, {"default", true}}; // no longer a choice
    next["settings"] = settings;
    VERIFY_INSTALLED(app, next);
    QVERIFY(app.reaches(State::Running));
    QVERIFY(!isRunning(oldPid));
    QCOMPARE(app.info()->manifest.version, QVersionNumber(2, 0, 0));
    QCOMPARE(app.info()->allowed, ExtensionPermissions(ExtensionPermission::AppControl));
    QCOMPARE(app.info()->settings["speed"].toDouble(), 1.5);
    QCOMPARE(app.info()->settings["hand"], QJsonValue(true));
    QCOMPARE(app.starts().size(), 2); // its own files are still there

    // One that was off stays off.
    app.manager->setOn(kId, false);
    VERIFY_INSTALLED(app, probeManifest({}, "3.0.0"));
    QCOMPARE(app.info()->state, State::Off);
    QCOMPARE(app.info()->manifest.version, QVersionNumber(3, 0, 0));
    QTRY_COMPARE(QDir(app.folders.programs).entryList(QDir::Dirs | QDir::Hidden | QDir::NoDotAndDotDot), QStringList{kId});
}

void ExtensionInstallTest::bringsTheOldVersionBack()
{
    App app;
    VERIFY_INSTALLED(app, probeManifest());
    QVERIFY(app.reaches(State::Running));
    // Some other program has a file of it open, so the folder cannot be moved.
    QFile held(app.folder() + QStringLiteral("/manifest.json"));
    QVERIFY(held.open(QIODevice::ReadOnly));
    QVERIFY(app.install(probeManifest({}, "2.0.0")).contains(QLatin1String("cannot write to")));
    QCOMPARE(app.info()->manifest.version, QVersionNumber(1, 0, 0));
    QVERIFY(app.reaches(State::Running));
    held.close();
    VERIFY_INSTALLED(app, probeManifest({}, "2.0.0"));
    QCOMPARE(app.info()->manifest.version, QVersionNumber(2, 0, 0));
}

void ExtensionInstallTest::keepsLinksWhenRemoving()
{
    App app;
    VERIFY_INSTALLED(app, probeManifest());
    QVERIFY(app.reaches(State::Running));
    // A link that the extension made to a folder of the user's.
    const QString precious = m_dir.filePath("precious");
    writeAll(precious + QStringLiteral("/photo.txt"), "do not delete");
    QCOMPARE(QProcess::execute(QStringLiteral("cmd"), {QStringLiteral("/c"), QStringLiteral("mklink"), QStringLiteral("/J"),
                                                      QDir::toNativeSeparators(app.file("link")), QDir::toNativeSeparators(precious)}), 0);
    QVERIFY(QFileInfo::exists(app.file("link/photo.txt")));
    app.manager->remove(kId, ExtensionManager::OwnFiles::Delete);
    QTRY_VERIFY(!app.info());
    QTRY_VERIFY(!QFileInfo::exists(app.file("")));
    QCOMPARE(readAll(precious + QStringLiteral("/photo.txt")), QByteArray("do not delete"));
}

void ExtensionInstallTest::needsApproval()
{
    App app;
    writeAll(app.folder() + QStringLiteral("/manifest.json"), toBytes(probeManifest())); // copied in by hand
    writeAll(app.folder() + QStringLiteral("/bin/probe.exe"), probeProgram());
    app.open();
    QCOMPARE(app.info()->state, State::NotApproved);
    app.manager->setOn(kId, true);
    QCOMPARE(app.info()->state, State::NotApproved);
    QVERIFY(app.server->url().isEmpty());
    app.manager->approve(kId);
    QVERIFY(app.reaches(State::Running));
}

void ExtensionInstallTest::approvalDoesNotGrow()
{
    App app;
    VERIFY_INSTALLED(app, probeManifest());
    app.close();
    QJsonObject greedy = probeManifest();
    greedy["permissions"] = QJsonArray{"pose.read", "pose.write", "app.control"};
    writeAll(app.folder() + QStringLiteral("/manifest.json"), toBytes(greedy));
    app.open();
    QCOMPARE(app.info()->allowed, ExtensionPermissions(ExtensionPermission::PoseRead));
}

void ExtensionInstallTest::approvalGoesWithTheFolder()
{
    App app;
    VERIFY_INSTALLED(app, probeManifest());
    app.close();
    const QString elsewhere = app.dir.filePath("elsewhere");
    QVERIFY(QDir().rename(app.folder(), elsewhere));
    app.open();
    QVERIFY(!app.info());
    app.close();
    QVERIFY(QDir().rename(elsewhere, app.folder()));
    app.open();
    QCOMPARE(app.info()->state, State::NotApproved);
}

void ExtensionInstallTest::showsBrokenOnes()
{
    App app;
    writeAll(app.folders.programs + QStringLiteral("/com.example.other/manifest.json"), toBytes(probeManifest()));
    writeAll(app.folder() + QStringLiteral("/manifest.json"), "{");
    app.open();
    const QStringList ids{QStringLiteral("com.example.other"), kId};
    QCOMPARE(app.manager->ids(), ids);
    for (const QString &id : ids) {
        QCOMPARE(app.info(id)->state, State::Broken);
        QVERIFY(app.info(id)->problem.contains(QLatin1String("manifest.json")));
        app.manager->setOn(id, true);
        QCOMPARE(app.info(id)->state, State::Broken);
        app.manager->remove(id, ExtensionManager::OwnFiles::Keep);
        QTRY_VERIFY(!app.info(id));
    }
}

void ExtensionInstallTest::keepsTheOrder()
{
    using Direction = ExtensionManager::Direction;
    App app;
    const auto add = [&](const char *id, const char *name) {
        QJsonObject manifest = probeManifest();
        manifest["id"] = id;
        manifest["name"] = name;
        return app.install(manifest);
    };
    QVERIFY(add("a.first", "Cat").isEmpty() && add("a.second", "Ant").isEmpty() && add("a.third", "Bee").isEmpty());
    const QString ant = QStringLiteral("a.second"), bee = QStringLiteral("a.third"), cat = QStringLiteral("a.first");
    QCOMPARE(app.manager->ids(), (QStringList{ant, bee, cat})); // by name at first
    app.manager->move(cat, Direction::Up);
    app.manager->move(cat, Direction::Up);
    app.manager->move(cat, Direction::Up); // at the top already
    app.manager->move(bee, Direction::Down);
    app.manager->move(QStringLiteral("a.unknown"), Direction::Down);
    QCOMPARE(app.manager->ids(), (QStringList{cat, ant, bee}));
    app.open(ExtensionManager::Launch::KeepOff);
    QCOMPARE(app.manager->ids(), (QStringList{cat, ant, bee}));
    app.manager->remove(cat, ExtensionManager::OwnFiles::Keep);
    QTRY_VERIFY(!app.info(cat));
    QVERIFY(add("a.first", "Cat").isEmpty()); // back again: as new, below the others
    QVERIFY(add("a.fourth", "Aardvark").isEmpty());
    QCOMPARE(app.manager->ids(), (QStringList{ant, bee, QStringLiteral("a.fourth"), cat}));
}

// --check-extension, which authors use before they hand out a package.
void ExtensionInstallTest::checksPackages()
{
    const App app;
    QString text;
    QTextStream out(&text);
    QCOMPARE(runExtensionCheck(app.package(probeManifest()), out), 0);
    QVERIFY2(text.contains(kId) && text.contains(QLatin1String("permissions: pose.read")), qPrintable(text));
    text.clear();
    QJsonObject manifest = probeManifest();
    manifest.remove("author");
    QCOMPARE(runExtensionCheck(app.package(manifest), out), 1);
    QVERIFY2(text.contains(QLatin1String("\"author\"")), qPrintable(text));
}

void ExtensionInstallTest::finishesInterruptedWork()
{
    App app;
    VERIFY_INSTALLED(app, probeManifest());
    app.close();
    const QDir programs(app.folders.programs);
    // Closed after the old version stepped aside, with the new one still in its temporary folder.
    QVERIFY(QDir().rename(app.folder(), programs.filePath(QStringLiteral(".old-") + kId)));
    writeAll(programs.filePath(".new-1/manifest.json"), "{}");
    writeAll(programs.filePath(".removed-1/manifest.json"), "{}");
    writeAll(programs.filePath(".old-com.example.other/manifest.json"), "{}");
    writeAll(programs.filePath("com.example.other/manifest.json"), "{}");
    app.open();
    QVERIFY(app.reaches(State::Running));
    const QStringList left{QStringLiteral("com.example.other"), kId};
    QTRY_COMPARE(programs.entryList(QDir::Dirs | QDir::Hidden | QDir::NoDotAndDotDot), left);
}

// ------------------------------------------------------------------ programs that misbehave

void ExtensionInstallTest::restartsThenGivesUp()
{
    App app;
    VERIFY_INSTALLED(app, probeManifest({"--exit"}));
    QVERIFY(app.reaches(State::StoppedWorking));
    QCOMPARE(app.starts().size(), 4); // and three more tries
    QVERIFY(!app.info()->isOn());
    QVERIFY(readAll(app.manager->logFile(kId)).contains("ended with code 7"));
    app.manager->setOn(kId, true);
    QVERIFY(app.info()->isOn());
    QVERIFY(app.reaches(State::StoppedWorking));
    QCOMPARE(app.starts().size(), 8);

    // Exits long apart are forgiven.
    ExtensionManager::Timing timing = quick();
    timing.stableAfter = 0ms;
    app.manager->setTiming(timing);
    app.manager->setOn(kId, true);
    QTRY_VERIFY_WITH_TIMEOUT(app.starts().size() >= 14, 15'000);
    app.manager->setOn(kId, false); // also while it waits for the next try
    QVERIFY(app.reaches(State::Off));
    const qsizetype starts = app.starts().size();
    QTest::qWait(400);
    QCOMPARE(app.starts().size(), starts);
}

void ExtensionInstallTest::endsWhatSaysNoHello()
{
    App app;
    ExtensionManager::Timing timing = quick();
    timing.helloPatience = 1500ms;
    app.manager->setTiming(timing);
    VERIFY_INSTALLED(app, probeManifest({"--silent"}));
    QCOMPARE(app.info()->state, State::Starting);
    QVERIFY(app.reaches(State::DidNotStart));
    QTRY_VERIFY(!app.starts().isEmpty() && !isRunning(app.starts().first()));
    QTest::qWait(300);
    QCOMPARE(app.info()->state, State::DidNotStart); // not tried again
    QCOMPARE(app.starts().size(), 1);
}

void ExtensionInstallTest::endsWhatHangs()
{
    App app;
    app.server->setHeartbeat(100ms, 1000ms);
    VERIFY_INSTALLED(app, probeManifest({"--hang"}));
    QTRY_COMPARE_WITH_TIMEOUT(app.starts().size(), 2, 15'000); // ended and started again
    QVERIFY(!isRunning(app.starts().first()));
    // One that answers is left alone.
    VERIFY_INSTALLED(app, probeManifest());
    QVERIFY(app.reaches(State::Running));
    const qsizetype starts = app.starts().size();
    QTest::qWait(2000);
    QCOMPARE(app.info()->state, State::Running);
    QCOMPARE(app.starts().size(), starts);
}

void ExtensionInstallTest::endsWhatDoesNotStop()
{
    App app;
    ExtensionManager::Timing timing = quick();
    timing.stopPatience = 700ms;
    app.manager->setTiming(timing);
    VERIFY_INSTALLED(app, probeManifest({"--deaf"}));
    QVERIFY(app.reaches(State::Running));
    const qint64 pid = app.starts().first();
    app.manager->setOn(kId, false);
    QTest::qWait(300);
    QCOMPARE(app.info()->state, State::Stopping);
    QVERIFY(isRunning(pid));
    QVERIFY(app.reaches(State::Off));
    QVERIFY(!isRunning(pid));
}

void ExtensionInstallTest::endsChildrenToo()
{
    App app;
    VERIFY_INSTALLED(app, probeManifest({"--child"}));
    QTRY_COMPARE(app.starts().size(), 2);
    QVERIFY(app.reaches(State::Running));
    const QList<qint64> pids = app.starts();
    QVERIFY(isRunning(pids[0]) && isRunning(pids[1]));
    app.manager->setOn(kId, false);
    QVERIFY(app.reaches(State::Off));
    QTRY_VERIFY(!isRunning(pids[0]) && !isRunning(pids[1]));
}

void ExtensionInstallTest::reportsWhatCannotStart()
{
    App app;
    VERIFY_INSTALLED(app, probeManifest());
    app.close();
    writeAll(app.folder() + QStringLiteral("/bin/probe.exe"), "not a program");
    app.open();
    QVERIFY(app.reaches(State::DidNotStart));
    QVERIFY(!app.info()->problem.isEmpty());
    QVERIFY(QFile::remove(app.folder() + QStringLiteral("/bin/probe.exe")));
    app.manager->setOn(kId, true);
    QVERIFY(app.info()->isOn());
    QVERIFY(app.reaches(State::DidNotStart));
}

void ExtensionInstallTest::keepsTheLogShort()
{
    App app;
    VERIFY_INSTALLED(app, probeManifest({"--print"})); // 1.5 MB
    QVERIFY(app.reaches(State::Running));
    const QString log = app.manager->logFile(kId);
    QTRY_VERIFY(readAll(log).contains("the last line"));
    const QString old = log.chopped(4) + QStringLiteral("_old.log");
    QVERIFY(QFileInfo(log).size() <= 1024 * 1024);
    QVERIFY(QFileInfo(old).size() <= 1024 * 1024 && QFileInfo(old).size() > 900 * 1024);
}

void ExtensionInstallTest::switchesQuickly()
{
    App app;
    VERIFY_INSTALLED(app, probeManifest());
    QVERIFY(app.reaches(State::Running));
    for (int i = 0; i < 5; ++i) {
        app.manager->setOn(kId, false);
        app.manager->setOn(kId, true);
    }
    QVERIFY(app.reaches(State::Running));
    app.manager->setOn(kId, false);
    app.manager->setOn(kId, true);
    app.manager->setOn(kId, false);
    QVERIFY(app.reaches(State::Off));
    QTest::qWait(300);
    QCOMPARE(app.info()->state, State::Off);
    const QList<qint64> pids = app.starts();
    for (qint64 pid : pids)
        QVERIFY(!isRunning(pid));
}

void ExtensionInstallTest::runsSixteenAtMost()
{
    App app;
    app.close();
    QStringList ids;
    for (int i = 0; i <= ExtensionManager::kMaxRunning; ++i) {
        ids.append(QStringLiteral("com.example.probe%1").arg(i, 2, 10, QLatin1Char('0')));
        QJsonObject manifest = probeManifest({"--silent"});
        manifest["id"] = ids.last();
        writeAll(app.folders.programs + QLatin1Char('/') + ids.last() + QStringLiteral("/manifest.json"), toBytes(manifest));
        writeAll(app.folders.programs + QLatin1Char('/') + ids.last() + QStringLiteral("/bin/probe.exe"), probeProgram());
        QSettings().setValue(QStringLiteral("extensions/%1/approved").arg(ids.last()), QString());
    }
    app.open();
    QCOMPARE(app.info(ids.last())->state, State::TooMany);
    QCOMPARE(app.info(ids[0])->state, State::Starting);
    app.manager->setOn(ids[0], false);
    QVERIFY(app.reaches(State::Off, 15'000, ids[0]));
    app.manager->setOn(ids.last(), true);
    QCOMPARE(app.info(ids.last())->state, State::Starting);
}

// Closing the app takes about as long as the slowest extension may, not the sum of all.
void ExtensionInstallTest::closesTogether()
{
    App app;
    QList<qint64> pids;
    for (int i = 0; i < 4; ++i) {
        QJsonObject manifest = probeManifest({i == 0 ? "--fine" : "--deaf"});
        manifest["id"] = QStringLiteral("com.example.probe%1").arg(i);
        VERIFY_INSTALLED(app, manifest);
    }
    for (int i = 0; i < 4; ++i) {
        const QString id = QStringLiteral("com.example.probe%1").arg(i);
        QVERIFY(app.reaches(State::Running, 15'000, id));
        pids += app.starts(id);
    }
    QCOMPARE(pids.size(), 4);
    QElapsedTimer timer;
    timer.start();
    app.close();
    const qint64 taken = timer.elapsed();
    QVERIFY2(taken >= 1900 && taken < 3500, qPrintable(QString::number(taken)));
    for (qint64 pid : std::as_const(pids))
        QVERIFY(!isRunning(pid));
    QVERIFY(QFileInfo::exists(app.folders.data + QStringLiteral("/com.example.probe0/goodbye.txt")));
}

// This program again, as an app that is then ended without a chance to clean up.
void ExtensionInstallTest::nothingOutlivesTheApp()
{
    App app;
    VERIFY_INSTALLED(app, probeManifest({"--child"}));
    app.close();
    (void)QFile::remove(app.file("starts.txt")); // if it got that far
    QProcess host;
    host.start(QCoreApplication::applicationFilePath(), {QStringLiteral("--host"), app.dir.path()});
    QVERIFY(host.waitForStarted());
    QTRY_COMPARE_WITH_TIMEOUT(app.starts().size(), 2, 15'000);
    const QList<qint64> pids = app.starts();
    QVERIFY(isRunning(pids[0]) && isRunning(pids[1]));
    host.kill(); // TerminateProcess
    QVERIFY(host.waitForFinished());
    QTRY_VERIFY(!isRunning(pids[0]) && !isRunning(pids[1]));
}

// ------------------------------------------------------------------ developer tools

void ExtensionInstallTest::loadsFolders()
{
    App app;
    const QString folder = app.dir.filePath("mine");
    writeAll(folder + QStringLiteral("/manifest.json"), toBytes(probeManifest()));
    const auto manifest = ExtensionManifest::load(folder, QStringLiteral("en"), kApp, nullptr);
    QVERIFY(app.manager->load(folder, *manifest));
    QCOMPARE(app.info()->state, State::Off); // there is no program: it is run by hand
    QVERIFY(!app.manager->token(kId).isEmpty() && !app.server->url().isEmpty());

    writeAll(folder + QStringLiteral("/bin/probe.exe"), probeProgram());
    QVERIFY(app.manager->load(folder, *manifest)); // again
    QVERIFY(app.reaches(State::Running));
    const QString token = app.manager->token(kId);
    app.manager->setOn(kId, false);
    QVERIFY(app.reaches(State::Off));
    QCOMPARE(app.manager->token(kId), token); // for running it by hand now

    QProcess byHand;
    QProcessEnvironment environment = QProcessEnvironment::systemEnvironment();
    environment.insert(QStringLiteral("VMAB_EXTENSION_URL"), app.server->url());
    environment.insert(QStringLiteral("VMAB_EXTENSION_TOKEN"), token);
    environment.insert(QStringLiteral("VMAB_EXTENSION_DATA"), app.manager->dataFolder(kId));
    byHand.setProcessEnvironment(environment);
    byHand.start(folder + QStringLiteral("/bin/probe.exe"), QStringList());
    QTRY_VERIFY(app.info()->connected);
    QCOMPARE(app.info()->state, State::Off);

    app.manager->remove(kId, ExtensionManager::OwnFiles::Delete);
    QTRY_VERIFY(!app.info());
    QVERIFY(byHand.waitForFinished()); // told to exit
    QVERIFY(QFileInfo::exists(folder + QStringLiteral("/manifest.json"))); // the author's folder is not touched
    QVERIFY(!QSettings().contains(QStringLiteral("extensions/%1/approved").arg(kId)));

    VERIFY_INSTALLED(app, probeManifest());
    QVERIFY(!app.manager->load(folder, *manifest));
}

// ------------------------------------------------------------------ the page

namespace {

void answer(const QString &button, QString *asked = nullptr, bool tick = false)
{
    whenShown<QMessageBox>([=](QMessageBox *box) {
        if (asked)
            *asked = box->text();
        QCOMPARE(box->textFormat(), Qt::PlainText);
        if (button != QLatin1String("OK"))
            QCOMPARE(box->defaultButton(), box->button(QMessageBox::Cancel));
        if (tick)
            box->checkBox()->click();
        for (QAbstractButton *b : box->buttons()) {
            if (b->text() == button) {
                b->click();
                return;
            }
        }
        box->reject();
        QTest::qFail("no such button", __FILE__, __LINE__);
    });
}

bool shows(const QWidget &page, const QString &text)
{
    for (const QLabel *label : page.findChildren<QLabel *>()) {
        if (label->isVisibleTo(&page) && label->text() == text)
            return true;
    }
    return false;
}

template <typename T>
T *control(const QWidget &page, const QString &text)
{
    T *found = nullptr;
    const auto appears = [&] {
        for (T *b : page.findChildren<T *>()) {
            if (b->isVisibleTo(&page) && (b->accessibleName() == text || b->property("text").toString() == text))
                found = b;
        }
        return found != nullptr;
    };
    QCoreApplication::processEvents(); // new cards appear with the next events, which may bring newer ones still
    if (QTest::qWaitFor(appears, 1000))
        return found;
    qFatal("no \"%s\"", qPrintable(text));
    std::abort(); // qFatal() does not return, but the compiler does not know
}

QPushButton *button(const QWidget &page, const char *text) { return control<QPushButton>(page, QString::fromUtf8(text)); }

} // namespace

void ExtensionInstallTest::pageInstalls()
{
    App app;
    ExtensionsPage page(*app.manager, *app.server, QStringLiteral("en"));
    page.show();
    QString asked;
    writeAll(m_dir.filePath("bad.vmabext"), "x");
    answer(QStringLiteral("OK"), &asked);
    page.installFile(m_dir.filePath("bad.vmabext"));
    QVERIFY(asked.contains(QLatin1String("not a valid extension")) && asked.contains(QLatin1String("bad.vmabext")));

    QJsonObject json = probeManifest();
    json["name"] = "<b>Probe & co</b>";
    const QString file = app.package(json);
    answer(QStringLiteral("Cancel"), &asked);
    page.installFile(file);
    QVERIFY(asked.startsWith(QLatin1String("Install \"<b>Probe & co</b>\" 1.0.0 by Tests?")));
    QVERIFY(asked.contains(QStringLiteral("•  See your movements and facial expressions")));
    QVERIFY(!asked.contains(QLatin1String("Switch body mode")));
    QVERIFY(asked.contains(QLatin1String("can do anything on your PC")));
    QTest::qWait(100);
    QVERIFY(!app.info());

    // A second file waits until the first is done.
    json["id"] = "com.example.second";
    json["name"] = "Second";
    const QString second = app.package(json, "second.vmabext");
    answer(QStringLiteral("Install"));
    page.installFile(file);
    QVERIFY(shows(page, QStringLiteral("Installing…")));
    QVERIFY(!button(page, "Install extension…")->isEnabled());
    answer(QStringLiteral("Install"), &asked);
    page.installFile(second);
    QTRY_VERIFY(app.info(QStringLiteral("com.example.second")));
    QVERIFY(asked.contains(QLatin1String("Second")));
    QTRY_VERIFY(app.info() && app.info()->connected);
    auto *onSwitch = control<ToggleSwitch>(page, QStringLiteral("<b>Probe && co</b> 1.0.0"));
    QVERIFY(onSwitch->isChecked());
    QTRY_VERIFY(shows(page, QStringLiteral("● speed 1")));
    QTRY_VERIFY(button(page, "Install extension…")->isEnabled());
    onSwitch->click();
    QTRY_VERIFY(shows(page, QStringLiteral("○ Off")));
    QVERIFY(!onSwitch->isChecked());
    for (const QLabel *label : page.findChildren<QLabel *>())
        QCOMPARE(label->textFormat(), Qt::PlainText);
}

void ExtensionInstallTest::pageUpdates()
{
    App app;
    ExtensionsPage page(*app.manager, *app.server, QStringLiteral("en"));
    VERIFY_INSTALLED(app, probeManifest());
    QJsonObject json = probeManifest({}, "2.0.0");
    json["author"] = "Somebody Else";
    json["permissions"] = QJsonArray{"pose.read", "app.control"};
    QString asked;
    answer(QStringLiteral("Replace"), &asked);
    page.installFile(app.package(json));
    QVERIFY(asked.startsWith(QLatin1String("Replace \"Probe\" 1.0.0 by Tests with \"Probe\" 2.0.0 by Somebody Else?")));
    QVERIFY(asked.contains(QStringLiteral("•  See your movements")));
    QVERIFY(asked.contains(QStringLiteral("•  New: Switch body mode")));
    QTRY_COMPARE(app.info()->manifest.version, QVersionNumber(2, 0, 0));
}

void ExtensionInstallTest::pageApproves()
{
    App app;
    app.close();
    writeAll(app.folder() + QStringLiteral("/manifest.json"), toBytes(probeManifest()));
    writeAll(app.folder() + QStringLiteral("/bin/probe.exe"), probeProgram());
    app.open();
    ExtensionsPage page(*app.manager, *app.server, QStringLiteral("en"));
    QVERIFY(shows(page, QStringLiteral("⚠ Not allowed yet")));
    QVERIFY(!control<ToggleSwitch>(page, QStringLiteral("Probe 1.0.0"))->isEnabled());
    answer(QStringLiteral("Cancel"));
    button(page, "Allow…")->click();
    QCOMPARE(app.info()->state, State::NotApproved);
    answer(QStringLiteral("Allow"));
    button(page, "Allow…")->click();
    QVERIFY(app.reaches(State::Running));
    QVERIFY(control<ToggleSwitch>(page, QStringLiteral("Probe 1.0.0"))->isEnabled());
}

void ExtensionInstallTest::pageMoves()
{
    App app;
    ExtensionsPage page(*app.manager, *app.server, QStringLiteral("en"));
    page.show();
    for (const char *name : {"Ant", "Bee", "Cat"}) {
        QJsonObject manifest = probeManifest();
        manifest["id"] = QStringLiteral("a.") + QString::fromLatin1(name).toLower();
        manifest["name"] = name;
        VERIFY_INSTALLED(app, manifest);
    }
    QTRY_VERIFY(app.manager->ids().size() == 3);
    button(page, "Details of Bee")->click(); // the only one open
    QVERIFY(button(page, "Move up")->isEnabled() && button(page, "Move down")->isEnabled());
    button(page, "Move up")->click();
    QCOMPARE(app.manager->ids(), (QStringList{QStringLiteral("a.bee"), QStringLiteral("a.ant"), QStringLiteral("a.cat")}));
    QVERIFY(!button(page, "Move up")->isEnabled()); // the details are still open, at the top now
    QCOMPARE(page.focusWidget(), button(page, "Move down")); // for the keyboard
    button(page, "Move down")->click();
    QCOMPARE(page.focusWidget(), button(page, "Move down"));
    button(page, "Move down")->click();
    QCOMPARE(app.manager->ids().last(), QStringLiteral("a.bee"));
    QVERIFY(!button(page, "Move down")->isEnabled());
}

void ExtensionInstallTest::pageRemoves()
{
    App app;
    ExtensionsPage page(*app.manager, *app.server, QStringLiteral("en"));
    VERIFY_INSTALLED(app, probeManifest());
    QVERIFY(app.reaches(State::Running));
    button(page, "Details of Probe")->click();
    m_openedUrls.clear();
    button(page, "Open log")->click();
    QCOMPARE(m_openedUrls, QList{QUrl::fromLocalFile(app.manager->logFile(kId))});
    answer(QStringLiteral("Cancel"));
    button(page, "Remove…")->click();
    QCOMPARE(app.info()->state, State::Running);
    answer(QStringLiteral("Remove"), nullptr, true);
    button(page, "Remove…")->click();
    QTRY_VERIFY(!app.info());
    QTRY_VERIFY(!QFileInfo::exists(app.file("")));
    QVERIFY(!shows(page, QStringLiteral("by Tests")));
}

void ExtensionInstallTest::pageHasSettings()
{
    App app;
    ExtensionsPage page(*app.manager, *app.server, QStringLiteral("en"));
    page.show();
    VERIFY_INSTALLED(app, probeManifest());
    QVERIFY(app.reaches(State::Running));
    button(page, "Details of Probe")->click();
    auto *speed = control<QDoubleSpinBox>(page, QStringLiteral("Speed"));
    QCOMPARE(speed->decimals(), 2);
    speed->stepUp();
    QTRY_VERIFY(shows(page, QStringLiteral("● speed 1.25")));
    control<QComboBox>(page, QStringLiteral("Hand"))->setCurrentIndex(0);
    control<ToggleSwitch>(page, QStringLiteral("Loop && repeat"))->click();
    auto *greeting = control<QLineEdit>(page, QStringLiteral("Greeting"));
    greeting->setText(QStringLiteral("hello"));
    QTest::keyClick(greeting, Qt::Key_Return);
    const QJsonObject expected{{"speed", 1.25}, {"hand", "left"}, {"loop", false}, {"greeting", "hello"}};
    QCOMPARE(app.info()->settings, expected);
    button(page, "Wave now")->click();
    QTRY_VERIFY(shows(page, QStringLiteral("● pressed test")));
    // The details stay open, with the saved values, when the list is built again.
    ExtensionsPage next(*app.manager, *app.server, QStringLiteral("en"));
    button(next, "Details of Probe")->click();
    QCOMPARE(control<QDoubleSpinBox>(next, QStringLiteral("Speed"))->value(), 1.25);
    QCOMPARE(control<QComboBox>(next, QStringLiteral("Hand"))->currentText(), QStringLiteral("Left"));
    QCOMPARE(control<QLineEdit>(next, QStringLiteral("Greeting"))->text(), QStringLiteral("hello"));
}

namespace {

ExtensionGuide guideWith(const QString &secret)
{
    return {QStringLiteral("Connect"), QStringLiteral("With this key, others get in."), secret,
            {{QStringLiteral("R&D"), {{QStringLiteral("Run <b>this</b>"), QStringLiteral("add --key ") + secret}, {QStringLiteral("Wait"), QString()}}},
             {QStringLiteral("Other"), {{QStringLiteral("Address"), QString(300, QLatin1Char('W'))}}}}};
}

} // namespace

void ExtensionInstallTest::pageShowsGuides()
{
    App app;
    ExtensionsPage page(*app.manager, *app.server, QStringLiteral("en"));
    page.show();
    VERIFY_INSTALLED(app, probeManifest());
    const QString secret = QStringLiteral("secret-0123");
    emit app.server->guideOffered(QStringLiteral("com.example.gone"), guideWith(secret));
    QVERIFY(page.findChildren<GuideDialog *>().isEmpty());
    emit app.server->guideOffered(kId, guideWith(secret));
    auto *dialog = page.findChild<GuideDialog *>();
    QVERIFY(dialog && dialog->isVisible() && !dialog->isModal());
    QCOMPARE(dialog->windowTitle(), QStringLiteral("Connect"));
    QVERIFY(shows(*dialog, QStringLiteral("From the extension Probe")));
    QVERIFY(shows(*dialog, QStringLiteral("1. Run <b>this</b>"))); // as written, not as HTML

    // The key is hidden until the user wants to see it, but copied all the same.
    const QPlainTextEdit *code = nullptr; // of the page in front
    for (const QPlainTextEdit *box : dialog->findChildren<QPlainTextEdit *>())
        code = box->isVisible() ? box : code;
    QVERIFY(code);
    QVERIFY(!code->toPlainText().contains(secret));
    button(*dialog, "Copy")->click();
    QCOMPARE(QGuiApplication::clipboard()->text(), QStringLiteral("add --key ") + secret);
    QVERIFY(button(*dialog, "Copied"));
    auto *show = control<ToggleSwitch>(*dialog, QStringLiteral("Show the key"));
    show->click();
    QCOMPARE(code->toPlainText(), QStringLiteral("add --key ") + secret);
    show->click();
    QVERIFY(!code->toPlainText().contains(secret));

    auto *tabs = dialog->findChild<QTabBar *>();
    QCOMPARE(tabs->count(), 2);
    tabs->setCurrentIndex(1);
    QVERIFY(!code->isVisible());
    // A newer guide takes the place of the older one, whose key may no longer work.
    emit app.server->guideOffered(kId, guideWith(QStringLiteral("another-key")));
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    QCOMPARE(page.findChildren<GuideDialog *>().size(), 1);
}

void ExtensionInstallTest::guideFitsLargeText()
{
    const auto usual = qScopeGuard([] { Theme::instance().setTextSizePreference(0); });
    Theme::instance().setTextSizePreference(Theme::kMaxTextSize);
    GuideDialog dialog(guideWith(QStringLiteral("secret-0123")), QStringLiteral("Probe"));
    dialog.show();
    dialog.resize(dialog.minimumSizeHint().expandedTo({480, 480}));
    dialog.findChild<QTabBar *>()->setCurrentIndex(1);
    QCoreApplication::processEvents();
    for (const QScrollArea *scroll : dialog.findChildren<QScrollArea *>())
        QVERIFY(!scroll->isVisible() || scroll->widget()->width() <= scroll->viewport()->width());
    for (const QPlainTextEdit *code : dialog.findChildren<QPlainTextEdit *>()) { // every line of it is seen
        if (code->isVisible())
            QVERIFY(code->document()->size().height() > 1 && code->height() > 2 * code->fontMetrics().height());
    }
}

void ExtensionInstallTest::pageShowsProblems()
{
    App app;
    ExtensionsPage page(*app.manager, *app.server, QStringLiteral("en"));
    VERIFY_INSTALLED(app, probeManifest({"--exit"}));
    QTRY_VERIFY(shows(page, QStringLiteral("⚠ Stopped; starting again…")));
    QTRY_VERIFY_WITH_TIMEOUT(shows(page, QStringLiteral("⚠ Stopped working")), 15'000);
    QVERIFY(!control<ToggleSwitch>(page, QStringLiteral("Probe 1.0.0"))->isChecked());

    QFile held(app.folder() + QStringLiteral("/manifest.json")); // so that it can be neither replaced nor removed
    QVERIFY(held.open(QIODevice::ReadOnly));
    QString asked;
    answer(QStringLiteral("Replace"));
    page.installFile(app.package(probeManifest({}, "2.0.0")));
    whenShown<QMessageBox>([&asked](QMessageBox *box) { asked = box->text(); box->accept(); }, 1000);
    QTRY_VERIFY_WITH_TIMEOUT(asked.startsWith(QLatin1String("Probe could not be installed.")), 12'000);
    whenShown<QMessageBox>([&asked](QMessageBox *box) { asked = box->text(); box->accept(); }, 1000);
    app.manager->remove(kId, ExtensionManager::OwnFiles::Keep);
    QTRY_VERIFY_WITH_TIMEOUT(asked.startsWith(QLatin1String("Probe could not be removed.")), 12'000);
    held.close();
    app.manager->remove(kId, ExtensionManager::OwnFiles::Keep); // the switch is not stuck
    QTRY_VERIFY(!app.info());
}

// Opened with --new-instance: the first copy has the extensions.
void ExtensionInstallTest::pageOfASecondCopy()
{
    App app;
    app.create(); // not started
    ExtensionsPage page(*app.manager, *app.server, QStringLiteral("en"));
    QVERIFY(!button(page, "Install extension…")->isEnabled());
    QString asked;
    answer(QStringLiteral("OK"), &asked);
    page.installFile(app.package(probeManifest()));
    QVERIFY(asked.contains(QLatin1String("second copy")));
    QVERIFY(!QFileInfo::exists(app.folders.programs));
}

void ExtensionInstallTest::pageLoadsFolders()
{
    App app;
    ExtensionsPage page(*app.manager, *app.server, QStringLiteral("en"));
    page.show();
    auto *developer = control<ToggleSwitch>(page, QStringLiteral("Developer tools"));
    QVERIFY(!developer->isChecked());
    developer->click();
    QVERIFY(button(page, "Load folder…")->isVisible());
    ExtensionsPage next(*app.manager, *app.server, QStringLiteral("en")); // remembered
    QVERIFY(control<ToggleSwitch>(next, QStringLiteral("Developer tools"))->isChecked());

    QString asked;
    answer(QStringLiteral("OK"), &asked);
    QVERIFY(!page.loadFolder(m_dir.path()));
    QVERIFY(asked.contains(QLatin1String("manifest.json")));
    const QString folder = app.dir.filePath("mine");
    QJsonObject json = probeManifest();
    json["permissions"] = QJsonArray();
    writeAll(folder + QStringLiteral("/manifest.json"), toBytes(json));
    answer(QStringLiteral("Cancel"));
    QVERIFY(!page.loadFolder(folder));
    QVERIFY(app.server->url().isEmpty()); // nothing was approved, so nothing listens
    answer(QStringLiteral("Allow"), &asked);
    QVERIFY(page.loadFolder(folder));
    QVERIFY(asked.contains(QLatin1String("Nothing beyond")));
    QVERIFY(button(page, "Copy connection details")->isVisible()); // the details are open
    // Not through the clipboard, which is the user's own.
    const QString copied = page.connectionDetails(kId);
    QVERIFY(copied.contains(QStringLiteral("$env:VMAB_EXTENSION_URL = '%1'").arg(app.server->url())));
    QVERIFY(copied.contains(QStringLiteral("$env:VMAB_EXTENSION_TOKEN = '%1'").arg(app.manager->token(kId))));
    button(page, "Unload")->click();
    QVERIFY(!app.info());

    VERIFY_INSTALLED(app, probeManifest());
    answer(QStringLiteral("Allow"));
    // Then a second box says why not.
    QTimer::singleShot(300, this, [&asked] { answer(QStringLiteral("OK"), &asked); });
    QVERIFY(!page.loadFolder(folder));
    QVERIFY(asked.contains(QLatin1String("is installed already")));
}

// The settings panel does not scroll sideways, so an extension must not be able to widen the page.
void ExtensionInstallTest::pageStaysNarrow()
{
    App app;
    ExtensionsPage page(*app.manager, *app.server, QStringLiteral("en"));
    page.show();
    control<ToggleSwitch>(page, QStringLiteral("Developer tools"))->setChecked(true);
    QJsonObject json = probeManifest();
    json["name"] = QString(40, QLatin1Char('W'));
    json["author"] = QString(40, QLatin1Char('W'));
    json["description"] = QString(150, QLatin1Char('W'));
    const QString label(80, QLatin1Char('W'));
    json["settings"] = QJsonArray{
        QJsonObject{{"key", "a"}, {"type", "toggle"}, {"label", label}, {"default", true}},
        QJsonObject{{"key", "b"}, {"type", "action"}, {"label", label}},
        QJsonObject{{"key", "c"}, {"type", "number"}, {"label", label}, {"min", -1e300}, {"max", 1e300}, {"step", 1e-9}, {"default", 0}},
        QJsonObject{{"key", "d"}, {"type", "choice"}, {"label", label}, {"default", "x"}, {"options", QJsonArray{QJsonObject{{"value", "x"}, {"label", label}}}}},
        QJsonObject{{"key", "e"}, {"type", "text"}, {"label", label}, {"default", label}}};
    writeAll(app.dir.filePath("wide/manifest.json"), toBytes(json));
    answer(QStringLiteral("Allow"));
    QVERIFY(page.loadFolder(app.dir.filePath("wide")));
    QCoreApplication::processEvents();
    QVERIFY2(page.minimumSizeHint().width() <= 300, qPrintable(QString::number(page.minimumSizeHint().width())));
}

int main(int argc, char *argv[])
{
    TestSupport::Environment environment(argc, argv);
    if (argc == 3 && qstrcmp(argv[1], "--host") == 0) { // see nothingOutlivesTheApp()
        const QString base = QString::fromLocal8Bit(argv[2]);
        QSettings().setValue(QStringLiteral("extensions/%1/approved").arg(kId), QStringLiteral("pose.read"));
        ExtensionServer server;
        ExtensionManager manager(server, QStringLiteral("en"),
                                 {base + QStringLiteral("/programs"), base + QStringLiteral("/data"), base + QStringLiteral("/logs")});
        manager.start(ExtensionManager::Launch::Start);
        return QCoreApplication::exec();
    }
    ExtensionInstallTest test;
    return QTest::qExec(&test, argc, argv);
}
#include "tst_extension_install.moc"
