#include "app/Language.h"
#include "app/MainWindow.h"
#include "app/SelfTest.h"
#include "app/Theme.h"
#include "tracking/TrackingPipeline.h"
#include "tracking/TrackingTypes.h"

#include <QApplication>
#include <QCommandLineParser>
#include <QIcon>
#include <QSurfaceFormat>
#include <QTimer>
#include <QTextStream>

#include <cstdio>

int main(int argc, char *argv[])
{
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
    QApplication::setApplicationVersion(QStringLiteral("0.1.0"));
    // Every window (main, desktop avatar, dialogs) inherits this icon; Qt picks the closest size.
    QIcon icon;
    for (int size : {16, 32, 48, 256})
        icon.addFile(QStringLiteral(":/icons/app_icon_%1.png").arg(size), QSize(size, size));
    QApplication::setWindowIcon(icon);
    // Fluent 2 look (light/dark follows Windows), see app/Theme.h.
    Theme::instance().install(app);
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
                                                           "(en, pt_BR, es, fr, ja); the saved choice is unchanged."),
                                            QStringLiteral("code"));
    parser.addOptions({selfTest, jitter, imageTest, frames, seatedOption, cpu, probeCameras, probeMics, voiceFile, calibrateWav, renderVrm, renderOut, renderPose, avatarOption, popOutOption, languageOption});
    parser.process(app);
    installUiTranslators(app, resolveUiLanguage(parser.value(languageOption)));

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

    MainWindow window;
    window.show();
    if (parser.isSet(avatarOption))
        window.openAvatar(parser.value(avatarOption), MainWindow::RememberAvatar::No);
    if (parser.isSet(popOutOption)) // after any saved avatar has reopened (queued at start-up)
        QTimer::singleShot(0, &window, [&window] { window.showAvatarOnDesktop(); });
    return app.exec();
}
