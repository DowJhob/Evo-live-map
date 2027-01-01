// livemap-core entry point: no window, talks to the Tauri UI over stdin/stdout.

#include <QApplication>
#include <QJsonObject>
#include <QElapsedTimer>
#include <cstdio>
#include <cstdlib>
#include <io.h>
#include <fcntl.h>

#include "coreserver.h"

QElapsedTimer t;          // referenced by the shared map code

static void messageHandler(QtMsgType type, const QMessageLogContext &context, const QString &msg)
{
    Q_UNUSED(context);
    static const QString romTag = "ECU identified: ROM ID ";
    if (msg.startsWith(romTag))
        CoreServer::setRomId(msg.mid(romTag.size()).trimmed());
    const QString level = type == QtDebugMsg ? "debug" : (type == QtInfoMsg ? "info" : "warn");
    CoreServer::send(QJsonObject{ { "type", "log" }, { "level", level }, { "text", msg } });
}

int main(int argc, char *argv[])
{
    _setmode(_fileno(stdout), _O_BINARY);
    _setmode(_fileno(stdin), _O_BINARY);

    QApplication app(argc, argv);
    qRegisterMetaType<QVector<float>>("QVector<float>");
    qInstallMessageHandler(messageHandler);

    ecu *ECU = new ecu();
    commDevicesController ctrl(ECU);
    CoreServer server(ECU, &ctrl);

    StdinReader reader;
    QObject::connect(&reader, &StdinReader::lineRead, &server, &CoreServer::handleLine, Qt::QueuedConnection);
    QObject::connect(&reader, &StdinReader::closed, &app, &QCoreApplication::quit, Qt::QueuedConnection);
    reader.start();

    CoreServer::send(QJsonObject{ { "type", "ready" }, { "version", QString(GIT_VERSION) } });
    const int rc = app.exec();
    fflush(stdout);
    _exit(rc);              // the stdin reader may still be blocked in getline
}
