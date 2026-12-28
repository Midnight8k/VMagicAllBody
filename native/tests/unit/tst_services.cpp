// Everything without a window: VMC output, the Stream Deck channel, one copy at a time, the log, languages,
// the microphone reader and the voice analysis around it.
#include "TestSupport.h"

#include "app/Diagnostics.h"
#include "app/Language.h"
#include "app/RemoteControl.h"
#include "app/SingleInstance.h"
#include "audio/MicrophoneInput.h"
#include "output/VmcSender.h"

#include <QAudioFormat>
#include <QBuffer>
#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QLocalSocket>
#include <QNetworkDatagram>
#include <QSettings>
#include <QSignalSpy>
#include <QTcpServer>
#include <QThread>
#include <QTranslator>
#include <QUdpSocket>
#include <QWebSocket>
#include <QtEndian>

#include <cmath>
#include <map>

using namespace TestSupport;
using namespace std::chrono_literals;

namespace {

struct OscMessage
{
    QString text; // first string argument
    std::vector<float> floats;
    int integer = 0;
};

QByteArray takeString(const QByteArray &data, qsizetype &at)
{
    const QByteArray text(data.constData() + at);
    at += (text.size() / 4 + 1) * 4;
    return text;
}

// Unpacks one OSC bundle into its messages by address.
void readBundle(const QByteArray &data, std::multimap<QByteArray, OscMessage> &out)
{
    QVERIFY(data.startsWith(QByteArray("#bundle\0", 8)));
    qsizetype at = 16;
    while (at < data.size()) {
        const qint32 size = qFromBigEndian<qint32>(data.constData() + at);
        const QByteArray message = data.mid(at + 4, size);
        at += 4 + size;
        qsizetype p = 0;
        const QByteArray address = takeString(message, p);
        const QByteArray tags = takeString(message, p);
        OscMessage m;
        for (char tag : tags.mid(1)) {
            if (tag == 's') {
                m.text = QString::fromUtf8(takeString(message, p));
                continue;
            }
            const quint32 bits = qFromBigEndian<quint32>(message.constData() + p);
            p += 4;
            if (tag == 'i')
                m.integer = static_cast<int>(bits);
            else
                m.floats.push_back(std::bit_cast<float>(bits));
        }
        out.emplace(address, m);
    }
}

quint16 freePort()
{
    QTcpServer server;
    server.listen(QHostAddress::LocalHost);
    return server.serverPort();
}

QAudioFormat audioFormat(QAudioFormat::SampleFormat sample, int channels, int rate)
{
    QAudioFormat format;
    format.setSampleFormat(sample);
    format.setChannelCount(channels);
    format.setSampleRate(rate);
    return format;
}

} // namespace

class ServicesTest : public QObject
{
    Q_OBJECT

private slots:
    void vmcChecksTheTarget();
    void vmcSendsThePose();
    void vmcReportsFailureOnce();

    void remoteAnswersCommands();
    void remoteTellsEveryClient();
    void remoteLimitsClients();
    void remoteRefusesWebsites();
    void remoteReportsABusyPort();

    void secondCopyHandsOver();
    void takingOverWaits();
    void silentCopyGivesNoAnswer();
    void ignoresBadRequests();

    void writesAndRotatesTheLog();
    void keepsTheNewestCrashReports();

    void picksTheLanguage();
    void translates();

    void microphoneReadsEveryFormat_data();
    void microphoneReadsEveryFormat();
    void microphoneRefusesNoDevice();
    void voiceSensitivity();
    void vowelCapture();
};

// ------------------------------------------------------------------ VMC

void ServicesTest::vmcChecksTheTarget()
{
    VmcSender sender;
    QString error;
    QVERIFY(sender.setTarget(QStringLiteral(" LocalHost "), 39539, &error));
    QVERIFY(sender.setTarget(QStringLiteral("192.168.1.20"), 1, &error));
    QVERIFY(sender.setTarget(QStringLiteral("::1"), 1, &error));
    QVERIFY(!sender.setTarget(QStringLiteral("my-pc"), 39539, &error));
    QVERIFY(error.contains(QLatin1String("my-pc")));
    QVERIFY(!sender.setTarget(QStringLiteral("127.0.0.1"), 0, &error));
    QVERIFY(error.contains(QLatin1String("65535")));
}

void ServicesTest::vmcSendsThePose()
{
    QUdpSocket receiver;
    QVERIFY(receiver.bind(QHostAddress::LocalHost));
    VmcSender sender;
    QVERIFY(sender.setTarget(QStringLiteral("127.0.0.1"), receiver.localPort(), nullptr));
    HumanoidRig rig;
    rig.setLocalRotation(Bone::Head, QQuaternion::fromAxisAndAngle(0, 1, 0, 90));
    Expressions face;
    face.happy = 0.75f;
    face.browUpLeft = 1.0f;
    face.lookYaw = 20.0f;
    sender.send(rig, face, 12.5f);

    std::multimap<QByteArray, OscMessage> messages;
    auto complete = [&] {
        while (receiver.hasPendingDatagrams()) {
            const QByteArray data = receiver.receiveDatagram().data();
            if (data.size() > 1400)
                return false;
            readBundle(data, messages);
        }
        return messages.contains("/VMC/Ext/Blend/Apply");
    };
    QTRY_VERIFY(complete());
    QCOMPARE(messages.find("/VMC/Ext/OK")->second.integer, 1);
    QCOMPARE(messages.find("/VMC/Ext/T")->second.floats, std::vector<float>{12.5f});
    QCOMPARE(messages.count("/VMC/Ext/Bone/Pos"), static_cast<size_t>(kBoneCount) + 2); // and two eyes
    std::map<QString, std::vector<float>> bones;
    std::map<QString, float> blends;
    for (auto [it, end] = messages.equal_range("/VMC/Ext/Bone/Pos"); it != end; ++it)
        bones[it->second.text] = it->second.floats;
    for (auto [it, end] = messages.equal_range("/VMC/Ext/Blend/Val"); it != end; ++it)
        blends[it->second.text] = it->second.floats.at(0);
    // Unity is left-handed: x is mirrored, so a turn about +Y becomes one about -Y.
    const std::vector<float> &head = bones.at(QStringLiteral("Head"));
    QVERIFY(std::abs(head[4] + std::sqrt(0.5f)) < 1.0e-4f && std::abs(head[6] - std::sqrt(0.5f)) < 1.0e-4f);
    QVERIFY(std::abs(bones.at(QStringLiteral("Hips"))[1] - rig.hipsPosition().y()) < 1.0e-5f);
    QVERIFY(bones.at(QStringLiteral("LeftEye"))[4] < 0.0f);
    QCOMPARE(blends.at(QStringLiteral("Joy")), 0.75f);
    QCOMPARE(blends.at(QStringLiteral("BrowInnerUp")), 0.5f);
    QCOMPARE(blends.at(QStringLiteral("Blink_L")), 0.0f);
}

void ServicesTest::vmcReportsFailureOnce()
{
    VmcSender sender;
    QSignalSpy failed(&sender, &VmcSender::sendFailed);
    QSignalSpy recovered(&sender, &VmcSender::sendRecovered);
    QVERIFY(sender.setTarget(QStringLiteral("0.0.0.0"), 39539, nullptr)); // nothing can be sent there
    for (int i = 0; i < 3; ++i)
        sender.send(HumanoidRig(), Expressions(), 0.0f);
    QCOMPARE(failed.size(), 1);
    QUdpSocket receiver;
    QVERIFY(receiver.bind(QHostAddress::LocalHost));
    QVERIFY(sender.setTarget(QStringLiteral("127.0.0.1"), receiver.localPort(), nullptr));
    sender.send(HumanoidRig(), Expressions(), 0.0f);
    QCOMPARE(recovered.size(), 1);
}

// ------------------------------------------------------------------ Stream Deck channel

namespace {

// A connected client that keeps what the app told it.
struct Client
{
    QWebSocket socket;
    QList<QJsonObject> received;

    explicit Client(quint16 port)
    {
        QObject::connect(&socket, &QWebSocket::textMessageReceived, &socket,
                         [this](const QString &text) { received.append(QJsonDocument::fromJson(text.toUtf8()).object()); });
        socket.open(QUrl(QStringLiteral("ws://127.0.0.1:%1").arg(port)));
    }
    void send(const char *json) { socket.sendTextMessage(QString::fromUtf8(json)); }
    QString lastEvent() const { return received.isEmpty() ? QString() : received.last()["event"].toString(); }
};

} // namespace

void ServicesTest::remoteAnswersCommands()
{
    RemoteControl remote;
    const quint16 port = freePort();
    QString error;
    QVERIFY2(remote.listen(port, &error), qPrintable(error));
    QList<BodyMode> modes;
    QList<bool> hands;
    connect(&remote, &RemoteControl::bodyModeRequested, this, [&](BodyMode mode) { modes << mode; });
    connect(&remote, &RemoteControl::handTrackingRequested, this, [&](bool on) { hands << on; });
    QSignalSpy calibrate(&remote, &RemoteControl::calibrateRequested);
    Client client(port);
    QTRY_COMPARE(client.received.size(), 1);
    QCOMPARE(client.received[0]["app"].toString(), QStringLiteral("VMagicAllBody"));
    QCOMPARE(client.received[0]["bodyMode"].toString(), QStringLiteral("fullBody"));
    QCOMPARE(client.received[0]["camera"].toString(), QStringLiteral("stopped"));

    client.send(R"({"command":"setBodyMode","value":"seated"})");
    client.send(R"({"command":"setBodyMode","value":"fullBody"})");
    client.send(R"({"command":"setBodyMode","value":"toggle"})");
    QTRY_COMPARE(modes, (QList<BodyMode>{BodyMode::Seated, BodyMode::FullBody, BodyMode::Seated}));
    client.send(R"({"command":"setHandTracking","value":true})");
    client.send(R"({"command":"setHandTracking","value":"toggle"})");
    QTRY_COMPARE(hands, (QList<bool>{true, false}));
    client.send(R"({"command":"calibrate"})");
    QTRY_COMPARE(calibrate.size(), 1);
    client.send(R"({"command":"getState"})");
    QTRY_COMPARE(client.received.size(), 2);

    const std::vector<std::pair<const char *, const char *>> wrong = {
        {R"({"command":"setBodyMode","value":"flying"})", "setBodyMode needs"},
        {R"({"command":"setHandTracking","value":3})", "setHandTracking needs"},
        {R"({"command":"dance"})", "unknown command \"dance\""},
        {"not json", "unknown command"}};
    for (const auto &[text, message] : wrong) {
        const qsizetype before = client.received.size();
        client.send(text);
        QTRY_COMPARE(client.received.size(), before + 1);
        QCOMPARE(client.lastEvent(), QStringLiteral("error"));
        QVERIFY(client.received.last()["message"].toString().contains(QLatin1String(message)));
    }
}

void ServicesTest::remoteTellsEveryClient()
{
    RemoteControl remote;
    const quint16 port = freePort();
    QVERIFY(remote.listen(port, nullptr));
    Client one(port), two(port);
    QTRY_VERIFY(one.received.size() == 1 && two.received.size() == 1);
    RemoteControl::State state;
    remote.setState(state); // nothing changed: nothing to say
    state.bodyMode = BodyMode::Seated;
    state.handTracking = false;
    state.camera = QStringLiteral("running");
    remote.setState(state);
    QTRY_VERIFY(one.received.size() == 2 && two.received.size() == 2);
    QCOMPARE(two.received[1]["bodyMode"].toString(), QStringLiteral("seated"));
    QCOMPARE(two.received[1]["handTracking"].toBool(true), false);
    QCOMPARE(two.received[1]["camera"].toString(), QStringLiteral("running"));
    one.socket.close();
    QTRY_COMPARE(one.socket.state(), QAbstractSocket::UnconnectedState);
    remote.setState(RemoteControl::State());
    QTRY_COMPARE(two.received.size(), 3);
    QCOMPARE(one.received.size(), 2);
}

void ServicesTest::remoteLimitsClients()
{
    RemoteControl remote;
    const quint16 port = freePort();
    QVERIFY(remote.listen(port, nullptr));
    std::vector<std::unique_ptr<Client>> clients;
    for (int i = 0; i < 8; ++i) {
        clients.push_back(std::make_unique<Client>(port));
        QTRY_COMPARE(clients.back()->received.size(), 1);
    }
    Client extra(port);
    QSignalSpy closed(&extra.socket, &QWebSocket::disconnected);
    QTRY_COMPARE(closed.size(), 1);
    QVERIFY(extra.received.isEmpty());
}

void ServicesTest::remoteRefusesWebsites()
{
    for (const char *origin : {"", "null", "file:///C:/plugin/index.html", "http://localhost:8080", "https://127.0.0.1", "http://[::1]:80", "app://ui"})
        QVERIFY2(RemoteControl::originAllowed(QString::fromLatin1(origin)), origin);
    for (const char *origin : {"https://example.com", "http://localhost.example.com", "http://127.0.0.1.example.com"})
        QVERIFY2(!RemoteControl::originAllowed(QString::fromLatin1(origin)), origin);
    RemoteControl remote;
    const quint16 port = freePort();
    QVERIFY(remote.listen(port, nullptr));
    QWebSocket website(QStringLiteral("https://example.com"));
    QSignalSpy connected(&website, &QWebSocket::connected);
    QSignalSpy refused(&website, &QWebSocket::errorOccurred);
    website.open(QUrl(QStringLiteral("ws://127.0.0.1:%1").arg(port)));
    QTRY_VERIFY(!refused.isEmpty());
    QVERIFY(connected.isEmpty());
}

void ServicesTest::remoteReportsABusyPort()
{
    QTcpServer other;
    QVERIFY(other.listen(QHostAddress::LocalHost));
    RemoteControl remote;
    QString error;
    QVERIFY(!remote.listen(other.serverPort(), &error));
    QVERIFY(!error.isEmpty());
}

// ------------------------------------------------------------------ one copy at a time

namespace {

QString uniqueName() { return QStringLiteral("VMagicAllBodyTest-%1-%2").arg(QCoreApplication::applicationPid()).arg(QDateTime::currentMSecsSinceEpoch()); }

// Starts a second copy on its own thread, as another process would be.
SingleInstance::Outcome startSecond(const QString &name, const QJsonObject &request, bool takeOver, std::chrono::milliseconds patience)
{
    SingleInstance::Outcome outcome = SingleInstance::Outcome::First;
    const std::unique_ptr<QThread> thread(QThread::create([&] {
        SingleInstance second(name);
        outcome = second.start(request, takeOver, patience);
    }));
    thread->start();
    while (!thread->wait(10))
        QCoreApplication::processEvents();
    return outcome;
}

} // namespace

void ServicesTest::secondCopyHandsOver()
{
    const QString name = uniqueName();
    SingleInstance first(name);
    QCOMPARE(first.start({}, false, 0ms), SingleInstance::Outcome::First);
    first.listen();
    QSignalSpy requested(&first, &SingleInstance::requested);
    const QJsonObject request{{"avatar", "C:/avatars/ä.vrm"}, {"popOut", true}};
    QCOMPARE(startSecond(name, request, false, 5s), SingleInstance::Outcome::HandedOver);
    QTRY_COMPARE(requested.size(), 1);
    QCOMPARE(requested[0][0].toJsonObject(), request);
}

void ServicesTest::takingOverWaits()
{
    const QString name = uniqueName();
    auto first = std::make_unique<SingleInstance>(name);
    first->joinOthers();
    first->joinOthers(); // harmless
    QTimer::singleShot(300, this, [&] { first.reset(); });
    QCOMPARE(startSecond(name, {}, true, 5s), SingleInstance::Outcome::First);
    QVERIFY(!first);
}

void ServicesTest::silentCopyGivesNoAnswer()
{
    const QString name = uniqueName();
    SingleInstance first(name);
    QCOMPARE(first.start({}, false, 0ms), SingleInstance::Outcome::First); // but it never listens
    QCOMPARE(startSecond(name, {}, false, 200ms), SingleInstance::Outcome::NoAnswer);
}

void ServicesTest::ignoresBadRequests()
{
    const QString name = uniqueName();
    SingleInstance first(name);
    first.listen();
    QSignalSpy requested(&first, &SingleInstance::requested);
    const QDir pipes(QStringLiteral("//./pipe/"));
    const QStringList found = pipes.entryList({name + QStringLiteral("-*")}, QDir::AllEntries | QDir::System);
    QCOMPARE(found.size(), 1);
    QLocalSocket client;
    client.connectToServer(found[0]);
    QVERIFY(client.waitForConnected(2000));
    client.write(QByteArray(100 * 1024, 'x')); // far too long, and no end
    QTRY_COMPARE(client.state(), QLocalSocket::UnconnectedState);
    QCOMPARE(requested.size(), 0);
}

// ------------------------------------------------------------------ log

void ServicesTest::writesAndRotatesTheLog()
{
    QDir(Diagnostics::dataDirectory()).removeRecursively();
    QVERIFY(QDir().mkpath(Diagnostics::logDirectory()));
    const QString path = Diagnostics::logDirectory() + QStringLiteral("/VMagicAllBody.log");
    {
        QFile big(path);
        QVERIFY(big.open(QIODevice::WriteOnly));
        big.write(QByteArray(1024 * 1024 + 1, 'o'));
    }
    Diagnostics::startLog();
    Diagnostics::startLog(); // once is enough
    qDebug("a detail");
    qWarning("a warning");
    qCritical("an error");
    qInstallMessageHandler(nullptr);
    QFile log(path);
    QVERIFY(log.open(QIODevice::ReadOnly));
    const QByteArray text = log.readAll();
    QVERIFY(text.contains("[info] default: VMagic All Body 9.8.7 started on"));
    QCOMPARE(text.count("started on"), 1);
    QVERIFY(text.contains("[debug] default: a detail"));
    QVERIFY(text.contains("[warning] default: a warning"));
    QVERIFY(text.contains("[error] default: an error"));
    QCOMPARE(QFileInfo(Diagnostics::logDirectory() + QStringLiteral("/VMagicAllBody.old.log")).size(), 1024 * 1024 + 1);
}

void ServicesTest::keepsTheNewestCrashReports()
{
    QDir crashes(Diagnostics::crashDirectory());
    QVERIFY(crashes.mkpath(QStringLiteral(".")));
    const QDateTime now = QDateTime::currentDateTimeUtc();
    for (int i = 0; i < 8; ++i) {
        QFile report(crashes.filePath(QStringLiteral("report%1.dmp").arg(i)));
        QVERIFY(report.open(QIODevice::WriteOnly));
        report.write("x");
        QVERIFY(report.setFileTime(now.addDays(-i), QFileDevice::FileModificationTime));
    }
    Diagnostics::installCrashHandler();
    QCOMPARE(crashes.entryList({QStringLiteral("*.dmp")}, QDir::Files, QDir::Name),
             (QStringList{"report0.dmp", "report1.dmp", "report2.dmp", "report3.dmp", "report4.dmp"}));
    QVERIFY(QDir(Diagnostics::dataDirectory()).exists());
}

// ------------------------------------------------------------------ languages

void ServicesTest::picksTheLanguage()
{
    QCOMPARE(resolveUiLanguage(QStringLiteral("pt-PT")), QStringLiteral("pt_BR"));
    QCOMPARE(resolveUiLanguage(QStringLiteral("es_MX")), QStringLiteral("es"));
    QCOMPARE(resolveUiLanguage(QStringLiteral("zh-Hans-CN")), QStringLiteral("zh_CN"));
    QCOMPARE(resolveUiLanguage(QStringLiteral("zh-SG")), QStringLiteral("zh_CN"));
    QCOMPARE(resolveUiLanguage(QStringLiteral("zh_TW")), QStringLiteral("zh_CN")); // the only Chinese
    saveUiLanguage(QStringLiteral("ja"));
    QCOMPARE(savedUiLanguage(), QStringLiteral("ja"));
    QCOMPARE(resolveUiLanguage(QString()), QStringLiteral("ja"));
    QCOMPARE(resolveUiLanguage(QStringLiteral("fr")), QStringLiteral("fr")); // the option wins
    QSettings().setValue(QStringLiteral("general/language"), QStringLiteral("xx"));
    QCOMPARE(savedUiLanguage(), QString());
    saveUiLanguage(QString());
    QVERIFY(!QSettings().contains(QStringLiteral("general/language")));
    const QString system = resolveUiLanguage(QString());
    QVERIFY(std::ranges::any_of(uiLanguages(), [&](const UiLanguage &l) { return system == QLatin1String(l.code); }));
}

void ServicesTest::translates()
{
    const QLocale before;
    installUiTranslators(*qApp, QStringLiteral("en"));
    installUiTranslators(*qApp, QStringLiteral("xx"));
    QCOMPARE(QCoreApplication::translate("MainWindow", "Start camera"), QStringLiteral("Start camera"));
    installUiTranslators(*qApp, QStringLiteral("fr"));
    QVERIFY(QCoreApplication::translate("MainWindow", "Start camera") != QStringLiteral("Start camera"));
    for (QTranslator *t : qApp->findChildren<QTranslator *>())
        delete t;
    QLocale::setDefault(before);
    QCOMPARE(QCoreApplication::translate("MainWindow", "Start camera"), QStringLiteral("Start camera"));
}

// ------------------------------------------------------------------ microphone

void ServicesTest::microphoneReadsEveryFormat_data()
{
    QTest::addColumn<int>("sample");
    QTest::addColumn<int>("channels");
    QTest::newRow("float mono") << static_cast<int>(QAudioFormat::Float) << 1;
    QTest::newRow("16 bit stereo") << static_cast<int>(QAudioFormat::Int16) << 2;
}

void ServicesTest::microphoneReadsEveryFormat()
{
    QFETCH(int, sample);
    QFETCH(int, channels);
    constexpr int kRate = 48000;
    const std::vector<float> voice = vowel(750, 1250, 130, kRate, 1.0f);
    QByteArray data;
    for (float v : voice) {
        for (int c = 0; c < channels; ++c) {
            if (sample == QAudioFormat::Float)
                data.append(reinterpret_cast<const char *>(&v), sizeof(v));
            else {
                const auto s = static_cast<qint16>(v * 32767.0f);
                data.append(reinterpret_cast<const char *>(&s), sizeof(s));
            }
        }
    }
    FakeMicrophone stream;
    MicrophoneInput mic;
    QVERIFY(!mic.isRunning());
    mic.setSensitivity(0.5f);
    mic.startFrom(&stream, audioFormat(static_cast<QAudioFormat::SampleFormat>(sample), channels, kRate));
    QVERIFY(mic.isRunning());
    stream.play(QByteArray(channels * 4800 * (sample == QAudioFormat::Float ? 4 : 2), '\0'));
    // Pieces that end in the middle of a sample.
    for (qsizetype at = 0; at < data.size(); at += 1001)
        stream.play(data.mid(at, 1001));
    QVERIFY(mic.voice().speaking);
    QVERIFY(std::abs(mic.voice().pitchHz - 130.0f) < 8.0f);
    const auto &vowels = mic.voice().vowels;
    QCOMPARE(std::distance(vowels.begin(), std::ranges::max_element(vowels)), static_cast<ptrdiff_t>(VowelA));
    mic.stop();
    QVERIFY(!mic.isRunning());
    QVERIFY(!mic.voice().speaking);
    stream.play(data); // nobody listens any more
    QVERIFY(!mic.voice().speaking);
}

void ServicesTest::microphoneRefusesNoDevice()
{
    MicrophoneInput mic;
    QString error;
    QVERIFY(!mic.start(QAudioDevice(), &error));
    QVERIFY(error.contains(QLatin1String("no microphone")));
    QVERIFY(!mic.isRunning());
}

void ServicesTest::voiceSensitivity()
{
    // The same quiet voice over some room noise: heard only when the sensitivity is high.
    auto heard = [](float sensitivity) {
        VoiceAnalyzer analyzer;
        analyzer.setSensitivity(sensitivity);
        std::vector<float> noise(VoiceAnalyzer::kRate);
        quint32 seed = 1;
        for (float &v : noise)
            v = (static_cast<float>((seed = seed * 1664525u + 1013904223u) >> 16) / 65536.0f - 0.5f) * 0.004f;
        analyzer.push(noise, VoiceAnalyzer::kRate);
        std::vector<float> quiet = vowel(750, 1250, 130, VoiceAnalyzer::kRate, 0.5f, 0.02f);
        for (size_t i = 0; i < quiet.size(); ++i)
            quiet[i] += noise[i];
        analyzer.push(quiet, VoiceAnalyzer::kRate);
        return analyzer.state().level;
    };
    QVERIFY(heard(1.0f) > heard(0.0f));
}

void ServicesTest::vowelCapture()
{
    VoiceAnalyzer analyzer;
    analyzer.beginCapture();
    QVERIFY(!analyzer.endCapture()); // nothing was said
    analyzer.beginCapture();
    analyzer.push(vowel(300, 2300, 130, 16000, 1.0f), 16000);
    QVERIFY(analyzer.capturedFrames() > 50);
    const std::optional<VoiceAnalyzer::Envelope> captured = analyzer.endCapture();
    QVERIFY(captured);
    VoiceAnalyzer::VowelSet same = {};
    same.fill(*captured);
    int a = -1, b = -1;
    QVERIFY(VoiceAnalyzer::closestPair(same, &a, &b) > 0.999f);
    QVERIFY(a != b);
    analyzer.setPersonalVowels(same);
    QVERIFY(analyzer.hasPersonalVowels());
    analyzer.reset();
    QVERIFY(analyzer.hasPersonalVowels());
}

VMAB_TEST_MAIN(ServicesTest)
#include "tst_services.moc"
