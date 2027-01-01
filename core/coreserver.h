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
#include "evoscanlog.h"
#include "wideband.h"

#include <QPointer>
#include <QtNumeric>

#include <atomic>
#include <QPair>

// One pass of EvoScan channel reads, run on the ECU thread.
struct EvoPlan
{
    quint32 table = 0;                    // ROM MUT table (array of 4-byte addresses)
    QVector<quint32> ptrs;                // its 256 entries, read at connect
    QVector<int> ids;                     // MUT IDs to read
    QVector<QPair<int, int>> runs;        // indirect reads: first MUT ID, count
    QVector<QPair<quint32, int>> spans;   // direct reads (fallback): address, bytes
    QVector<QPair<quint32, int>> aspans;  // Mode23 address reads (Evo X): start, bytes
    bool direct = false;
    bool checked = false;
};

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
    void writeCsvRow(const QVector<double> &vals);
    void logProgress(qint64 now);
    void sendLogger();
    QStringList logColumns;

    // EvoScan channels: MUT-II IDs from EvoScan's XML files, read from ECU memory over DMA
    // through the ROM's MUT table, scaled with EvoScan's own formulas.
    EvoScanSet evo;
    QStringList evoSelected;
    QVector<int> evoOrder;                // channels to compute, dependencies first
    QVector<int> evoLogCols;              // channels in the CSV
    quint32 mutTable = 0;
    QVector<quint32> mutPtrs;
    bool evoMonitor = false;              // Logger tab is open: keep values coming for the charts
    bool evoLogging = false;              // the current log uses EvoScan channels
    bool evoDirect = false;               // indirect reads failed once: use direct reads
    std::atomic<int> evoGen{ 0 };
    qint64 lastEvoMs = 0;
    qint64 lastValuesMsg = 0;
    double evoHz = 0;
    void loadEvo(const QStringList &files);
    void sendLogChannels();
    quint32 mutTableFor(const QString &id);
    void prepareMutTable();
    void updateEvoLoop();
    void evoStep(int gen, EvoPlan p);     // ECU thread
    void onEvoSample(const QByteArray &raw, const QVector<QByteArray> &adata, qint64 t);
    QVector<QPair<quint32, int>> evoSpans;  // address spans of the running loop
    int currentModel = 0;
    uint kBaud = 0;                         // K-line speed: 0 = auto (15625, then 62500)
    bool evoUsable(int i) const;            // MUT channels need the MUT table; Mode23 channels a connection

    // Wideband input: a serial controller or the OpenPort 2.0 jack
    WidebandReader *wb = nullptr;
    QString wbSource = "off";               // off | serial | op20 (the ECU rear-O2 wideband is a plain channel)
    QString wbPort;
    QString wbProto = "aem";
    QPointer<comm_device_interface> ecuDev;
    double wbAfr = qQNaN();
    double wbLambda = qQNaN();
    int wbStatus = -1;
    QString wbText;
    QString wbState = "stopped";
    QString wbStateText;
    qint64 wbLastMs = 0;
    qint64 lastWbMsg = 0;
    bool logWb = false;
    void startWideband();
    void sendWideband(bool force);
    void sendWbPorts();

    // Patcher: bloblist patches applied to a ROM file
    PatchSet patcher;
    void handlePatcher(const QString &cmd, const QJsonObject &m);

    void sendDevices();
    void sendStatus();
    QJsonArray readMaps(QVector<Map*> *order);   // reads every RAM map from the ECU
    QJsonObject mutNames();
};

#endif // CORESERVER_H
