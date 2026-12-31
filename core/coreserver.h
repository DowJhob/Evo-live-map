#ifndef CORESERVER_H
#define CORESERVER_H

// livemap-core talks to the Tauri web UI with one JSON object per line:
// commands arrive on stdin, events (devices, status, maps, live values, log) go to stdout.

#include <QObject>
#include <QThread>
#include <QTimer>
#include <QVector>
#include <QList>
#include <QJsonObject>
#include <QJsonArray>
#include <QFile>
#include <functional>

#include "src/ecu/ecu.h"
#include "src/commDevicesController.h"
#include "src/filterHelper.h"
#include "patchset.h"

class StdinReader : public QThread
{
    Q_OBJECT
protected:
    void run() override;
signals:
    void lineRead(QString line);
    void closed();
};

class CoreServer : public QObject
{
    Q_OBJECT
public:
    CoreServer(ecu *e, commDevicesController *c, QObject *parent = nullptr);

    static void send(const QJsonObject &o);      // thread-safe
    static void setRomId(const QString &id);
    // Optional in-process receiver (the Qt Quick UI); without it, events go to stdout.
    static void setSink(std::function<void(const QByteArray &)> sink);

public slots:
    void handleLine(const QString &line);

private slots:
    void scanDevices();
    void onConnected(bool state);
    void onLive(QVector<float> v);

private:
    ecu *ECU;
    commDevicesController *ctrl;
    QList<device> devices;
    QString devicesKey;
    QVector<Map*> maps;
    QTimer scanTimer;
    qint64 lastLiveMs = 0;
    bool connected = false;

    // Logger: every live sample to a CSV file
    QFile logFile;
    bool logging = false;
    bool logHeader = false;
    qint64 logStartMs = 0;
    qint64 lastLoggerMsg = 0;
    double logSeconds = 0;
    int logRows = 0;
    QJsonObject logNames;
    void startLogging(const QString &dir);
    void stopLogging();
    void writeLogRow(const QVector<float> &v);
    void sendLogger();

    // Patcher: bloblist patches applied to a ROM file
    PatchSet patcher;
    void handlePatcher(const QString &cmd, const QJsonObject &m);

    void sendDevices();
    void sendStatus();
    QJsonArray readMaps(QVector<Map*> *order);   // reads every RAM map from the ECU
    QJsonObject mutNames();
};

#endif // CORESERVER_H
