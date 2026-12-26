// The program of the extensions that tst_extension_install installs. Without arguments it behaves; each
// argument makes it misbehave in one way.
#include <QCoreApplication>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QThread>
#include <QUrl>
#include <QWebSocket>

#include <chrono>
#include <cstdio>

namespace {

void append(const QString &name, const QByteArray &line)
{
    QFile file(qEnvironmentVariable("VMAB_EXTENSION_DATA") + QLatin1Char('/') + name);
    if (file.open(QIODevice::WriteOnly | QIODevice::Append))
        file.write(line + '\n');
}

} // namespace

int main(int argc, char *argv[])
{
    const QCoreApplication app(argc, argv);
    const QStringList arguments = QCoreApplication::arguments().mid(1);
    append(QStringLiteral("starts.txt"), QByteArray::number(QCoreApplication::applicationPid()));
    if (arguments.contains(QLatin1String("--print"))) {
        const QByteArray line(1023, 'x');
        for (int i = 0; i < 1500; ++i)
            std::printf("%s\n", line.constData());
        std::puts("the last line");
        std::fflush(stdout);
    }
    if (arguments.contains(QLatin1String("--child"))) {
        qint64 pid = 0;
        QProcess::startDetached(QCoreApplication::applicationFilePath(), {QStringLiteral("--silent")}, QString(), &pid);
    }
    if (arguments.contains(QLatin1String("--exit")))
        return 7;
    if (arguments.contains(QLatin1String("--silent")))
        return QCoreApplication::exec();

    QWebSocket socket;
    const auto send = [&socket](const QJsonObject &message) {
        socket.sendTextMessage(QString::fromUtf8(QJsonDocument(message).toJson(QJsonDocument::Compact)));
    };
    const auto report = [&send](const QString &text) { send({{"type", "status"}, {"level", "ok"}, {"text", text}}); };
    QObject::connect(&socket, &QWebSocket::connected, &socket,
                     [&] { send({{"type", "hello"}, {"api", 1}, {"token", qEnvironmentVariable("VMAB_EXTENSION_TOKEN")}}); });
    QObject::connect(&socket, &QWebSocket::textMessageReceived, &socket, [&](const QString &text) {
        const QJsonObject message = QJsonDocument::fromJson(text.toUtf8()).object();
        const QString type = message["type"].toString();
        if (type == QLatin1String("welcome") || type == QLatin1String("settings")) {
            report(QStringLiteral("speed %1").arg(message["settings"].toObject()["speed"].toDouble()));
            if (arguments.contains(QLatin1String("--hang"))) {
                socket.flush();
                QThread::sleep(std::chrono::hours(1));
            }
        } else if (type == QLatin1String("action")) {
            report(QStringLiteral("pressed %1").arg(message["key"].toString()));
        } else if (type == QLatin1String("shutdown") && !arguments.contains(QLatin1String("--deaf"))) {
            append(QStringLiteral("goodbye.txt"), "bye");
            QCoreApplication::quit();
        }
    });
    socket.open(QUrl(qEnvironmentVariable("VMAB_EXTENSION_URL")));
    return QCoreApplication::exec();
}
