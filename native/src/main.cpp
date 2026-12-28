#include "app/Diagnostics.h"
#include "app/Language.h"
#include "app/MainWindow.h"
#include "app/SelfTest.h"
#include "app/SingleInstance.h"
#include "app/Theme.h"
#include "extensions/ExtensionManager.h"
#include "tracking/TrackingPipeline.h"
#include "tracking/TrackingTypes.h"

#include <QApplication>
#include <QCommandLineParser>
#include <QFileInfo>
#include <QIcon>
#include <QJsonObject>
#include <QMessageBox>
#include <QSurfaceFormat>
#include <QTimer>
#include <QTextStream>

#include <chrono>
#include <cstdio>

#include <io.h>
#include <windows.h>

namespace {

using namespace std::chrono_literals;
constexpr auto kOtherCopyPatience = 8s; // for a copy that is still starting or closing

bool isOpen(std::FILE *stream)
{
    const int descriptor = _fileno(stream);
    return descriptor >= 0 && GetFileType(reinterpret_cast<HANDLE>(_get_osfhandle(descriptor))) != FILE_TYPE_UNKNOWN;
}

// Windowed apps start without a terminal. When started from one with options (--selftest, --help…),
// print there. Output that is piped or redirected already has somewhere to go and is left alone.
void attachParentConsole()
{
    const bool outOpen = isOpen(stdout);
    const bool errOpen = isOpen(stderr);
    if ((outOpen && errOpen) || !AttachConsole(ATTACH_PARENT_PROCESS))
        return;
    std::FILE *reopened = nullptr;
    if (!outOpen)
        freopen_s(&reopened, "CONOUT$", "w", stdout);
    if (!errOpen)
        freopen_s(&reopened, "CONOUT$", "w", stderr);
}

} // namespace

int main(int argc, char *argv[])
{
    if (argc > 1)
        attachParentConsole();

    // The avatar renderer needs OpenGL 3.3 core; must be set before the application object exists.
    QSurfaceFormat format;
    format.setVersion(3, 3);
    format.setProfile(QSurfaceFormat::CoreProfile);
    format.setDepthBufferSize(24);
    format.setStencilBufferSize(8);
    format.setSamples(4);
    QSurfaceFormat::setDefaultFormat(format);

    QApplication app(argc, argv);
    QApplication::setOrganizationName(QStringLiteral("VMagicAllBody"));
    QApplication::setApplicationName(QStringLiteral("VMagicAllBody"));
    QApplication::setApplicationVersion(QStringLiteral(VMAB_VERSION));
    // Every window (main, desktop avatar, dialogs) inherits this icon; Qt picks the closest size.
    QIcon icon;
    for (int size : {16, 32, 48, 256})
        icon.addFile(QStringLiteral(":/icons/app_icon_%1.png").arg(size), QSize(size, size));
    QApplication::setWindowIcon(icon);
    qRegisterMetaType<TrackingFrame>();

    QCommandLineParser parser;
    parser.setApplicationDescription(QStringLiteral("Full-body webcam tracking for VRM avatars"));
    parser.addHelpOption();
    parser.addVersionOption();
    const QCommandLineOption selfTest(QStringLiteral("selftest"), QStringLiteral("Run solver self-test and exit."));
    const QCommandLineOption jitter(QStringLiteral("jitter"), QStringLiteral("Run the solver jitter benchmark and exit."));
    const QCommandLineOption imageTest(QStringLiteral("image"), QStringLiteral("Track a still image, print JSON and exit."),
                                       QStringLiteral("path"));
    const QCommandLineOption frames(QStringLiteral("frames"), QStringLiteral("Frames to run for --image (default 5)."),
                                    QStringLiteral("n"), QStringLiteral("5"));
    const QCommandLineOption seatedOption(QStringLiteral("seated"),
                                          QStringLiteral("Track --image with Seated mode's hand tracking (palm detector)."));
    const QCommandLineOption cpu(QStringLiteral("cpu"), QStringLiteral("Use the CPU instead of DirectML for --image."));
    const QCommandLineOption probeMics(QStringLiteral("probe-mics"),
                                       QStringLiteral("Open each microphone for one second, print its level and exit."));
    const QCommandLineOption voiceFile(QStringLiteral("voice"), QStringLiteral("Run lip-sync analysis over a WAV file and exit."),
                                       QStringLiteral("wav"));
    const QCommandLineOption calibrateWav(QStringLiteral("calibrate"),
                                          QStringLiteral("For --voice: WAV with a, i, u, e, o (separated by pauses) to calibrate with."),
                                          QStringLiteral("wav"));
    const QCommandLineOption probeCameras(QStringLiteral("probe-cameras"),
                                          QStringLiteral("Print each camera's frame format/orientation metadata and exit."));
    const QCommandLineOption renderVrm(QStringLiteral("render"), QStringLiteral("Render a VRM offscreen to --out and exit."),
                                       QStringLiteral("vrm"));
    const QCommandLineOption renderOut(QStringLiteral("out"), QStringLiteral("PNG path for --render."), QStringLiteral("png"),
                                       QStringLiteral("render.png"));
    const QCommandLineOption renderPose(QStringLiteral("pose"), QStringLiteral("Pose for --render: rest, test, look, seated or swing."),
                                        QStringLiteral("name"), QStringLiteral("rest"));
    const QCommandLineOption avatarOption(QStringLiteral("avatar"),
                                          QStringLiteral("Open this .vrm at start-up without remembering it."), QStringLiteral("vrm"));
    const QCommandLineOption popOutOption(QStringLiteral("pop-out"),
                                          QStringLiteral("Start with the avatar in the transparent desktop window."));
    const QCommandLineOption languageOption(QStringLiteral("language"),
                                            QStringLiteral("Show the interface in this language for this run only "
                                                           "(en, pt_BR, es, fr, ja, zh_CN); the saved choice is unchanged."),
                                            QStringLiteral("code"));
    const QCommandLineOption newInstance(QStringLiteral("new-instance"),
                                         QStringLiteral("Open another copy even if the app is already running."));
    const QCommandLineOption afterRestart(QStringLiteral("after-restart"),
                                          QStringLiteral("Wait for the running copy to close, then start (used by Restart now)."));
    const QCommandLineOption crashTest(QStringLiteral("crash-test"),
                                       QStringLiteral("Crash on purpose, to check that a crash report is written."));
    const QCommandLineOption installOption(QStringLiteral("install-extension"),
                                           QStringLiteral("Ask whether to install this extension (.vmabext)."), QStringLiteral("file"));
    const QCommandLineOption checkOption(QStringLiteral("check-extension"),
                                         QStringLiteral("Check an extension package (.vmabext) as when installing it, and exit."),
                                         QStringLiteral("file"));
    const QCommandLineOption noExtensions(QStringLiteral("no-extensions"),
                                          QStringLiteral("Start without running any extension, for troubleshooting."));
    parser.addOptions({newInstance, installOption, checkOption, noExtensions, afterRestart, crashTest, selfTest, jitter, imageTest, frames, seatedOption, cpu, probeCameras, probeMics, voiceFile, calibrateWav, renderVrm, renderOut, renderPose, avatarOption, popOutOption, languageOption});
    parser.process(app);
    installUiTranslators(app, resolveUiLanguage(parser.value(languageOption)));
    // Fluent 2 look (light/dark follows Windows unless chosen in the app), see app/Theme.h.
    // After the language, which picks the font for Chinese and Japanese.
    Theme::instance().install(app);

    QTextStream out(stdout);
    if (parser.isSet(selfTest))
        return runSolverSelfTest(out);
    if (parser.isSet(jitter))
        return runJitterBenchmark(out);
    if (parser.isSet(renderVrm))
        return runRenderTest(parser.value(renderVrm), parser.value(renderOut), parser.value(renderPose), out);
    if (parser.isSet(probeMics))
        return runMicrophoneProbe(out);
    if (parser.isSet(voiceFile))
        return runVoiceFile(parser.value(voiceFile), parser.value(calibrateWav), out);
    if (parser.isSet(probeCameras))
        return runCameraProbe(out);
    if (parser.isSet(checkOption))
        return runExtensionCheck(parser.value(checkOption), out);
    if (parser.isSet(imageTest)) {
        bool ok = false;
        const int n = parser.value(frames).toInt(&ok);
        if (!ok || n < 1 || n > 1000) {
            out << "--frames must be between 1 and 1000\n";
            return 2;
        }
        return runImageTest(parser.value(imageTest), n, parser.isSet(cpu) ? ExecutionDevice::Cpu : ExecutionDevice::DirectML,
                            TrackingPipeline::defaultModelDirectory(), parser.isSet(seatedOption), out);
    }

    SingleInstance instance;
    if (parser.isSet(newInstance) || parser.isSet(crashTest)) {
        instance.joinOthers();
    } else {
        QJsonObject request;
        if (parser.isSet(avatarOption))
            request.insert(QStringLiteral("avatar"), QFileInfo(parser.value(avatarOption)).absoluteFilePath());
        if (parser.isSet(installOption))
            request.insert(QStringLiteral("installExtension"), QFileInfo(parser.value(installOption)).absoluteFilePath());
        request.insert(QStringLiteral("popOut"), parser.isSet(popOutOption));
        switch (instance.start(request, parser.isSet(afterRestart), kOtherCopyPatience)) {
        case SingleInstance::Outcome::First:
            break;
        case SingleInstance::Outcome::HandedOver:
            return 0;
        case SingleInstance::Outcome::NoAnswer:
            QMessageBox::warning(nullptr, QCoreApplication::translate("main", "VMagic All Body"),
                                 QCoreApplication::translate("main", "VMagic All Body is already running but does not "
                                                                     "respond. Close it in Task Manager, then try again."));
            return 1;
        }
    }

    Diagnostics::startLog();
    Diagnostics::installCrashHandler();
    if (parser.isSet(crashTest)) {
        qInfo("Crashing on purpose (--crash-test)");
        RaiseException(EXCEPTION_ACCESS_VIOLATION, EXCEPTION_NONCONTINUABLE, 0, nullptr);
    }

    // Before the window, so that it opens in the look that the user chose.
    Theme::instance().setLooks(ExtensionManager::installedThemes(ExtensionManager::Folders::standard(), currentUiLanguage()));
    MainWindow window;
    window.show();
    QObject::connect(&instance, &SingleInstance::requested, &window, [&window](const QJsonObject &request) {
        window.bringToFront();
        const QString avatar = request.value(QStringLiteral("avatar")).toString();
        if (!avatar.isEmpty())
            window.openAvatar(avatar, MainWindow::RememberAvatar::No);
        if (request.value(QStringLiteral("popOut")).toBool())
            window.showAvatarOnDesktop();
        const QString extension = request.value(QStringLiteral("installExtension")).toString();
        if (!extension.isEmpty()) // queued: the answer to the other copy must not wait for the user's
            QTimer::singleShot(0, &window, [&window, extension] { window.installExtension(extension); });
    });
    if (!parser.isSet(newInstance)) {
        instance.listen();
        window.startExtensions(!parser.isSet(noExtensions)); // a second copy would run each of them twice
    }
    if (parser.isSet(installOption))
        QTimer::singleShot(0, &window, [&] { window.installExtension(parser.value(installOption)); });
    if (parser.isSet(avatarOption))
        window.openAvatar(parser.value(avatarOption), MainWindow::RememberAvatar::No);
    if (parser.isSet(popOutOption)) // after any saved avatar has reopened (queued at start-up)
        QTimer::singleShot(0, &window, [&window] { window.showAvatarOnDesktop(); });
    return app.exec();
}
