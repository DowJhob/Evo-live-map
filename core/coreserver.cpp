#include "coreserver.h"

#include <QJsonDocument>
#include <QMutex>
#include <QThread>
#include <QMutexLocker>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QDomDocument>
#include <QCoreApplication>
#include <QStandardPaths>
#include <QFileInfo>
#include <QtEndian>
#include <algorithm>
#include <cmath>
#include <limits>
#include <iostream>
#include <string>
#include <cstdio>

static QMutex g_outMutex;
static QString g_romId;
static std::function<void(const QByteArray &)> g_sink;

// ---------------------------------------------------------------- stdin

void StdinReader::run()
{
    std::string line;
    while (std::getline(std::cin, line))
        emit lineRead(QString::fromStdString(line));
    emit closed();
}

// ---------------------------------------------------------------- output

void CoreServer::send(const QJsonObject &o)
{
    const QByteArray b = QJsonDocument(o).toJson(QJsonDocument::Compact) + '\n';
    QMutexLocker lock(&g_outMutex);
    if (g_sink)
    {
        g_sink(b);
        return;
    }
    fwrite(b.constData(), 1, size_t(b.size()), stdout);
    fflush(stdout);
}

void CoreServer::setSink(std::function<void(const QByteArray &)> sink)
{
    QMutexLocker lock(&g_outMutex);
    g_sink = sink;
}

void CoreServer::setRomId(const QString &id)
{
    QMutexLocker lock(&g_outMutex);
    g_romId = id;
}

static QString romId()
{
    QMutexLocker lock(&g_outMutex);
    return g_romId;
}

static QString devLabel(const device &d)
{
    if (!d.PortName.trimmed().isEmpty())
        return d.PortName.trimmed();
    return d.DeviceDesc.trimmed();
}

static QString devType(deviceType t)
{
    switch (t)
    {
    case deviceType::SERIAL: return "serial";
    case deviceType::FTDI:   return "ftdi";
    case deviceType::J2534:  return "j2534";
    case deviceType::OP20:   return "op20";
    default:                 return "unknown";
    }
}

// ---------------------------------------------------------------- server

CoreServer::CoreServer(ecu *e, commDevicesController *c, QObject *parent)
    : QObject(parent), ECU(e), ctrl(c)
{
    connect(ECU, &ecu::ecuConnected, this, &CoreServer::onConnected, Qt::QueuedConnection);
    connect(ECU, &ecu::logReady, this, &CoreServer::onLive, Qt::QueuedConnection);

    // The protocol list comes from the ECU thread; send it from there (send() is thread-safe).
    connect(ECU, &ecu::sigAvailECU_Protos, ECU, [](QMap<DMA_ProtoType, QString> *protos) {
        QJsonArray items;
        for (auto it = protos->constBegin(); it != protos->constEnd(); ++it)
            items.append(QJsonObject{ { "id", int(it.key()) }, { "name", it.value() } });
        CoreServer::send(QJsonObject{ { "type", "protos" }, { "items", items } });
    }, Qt::DirectConnection);

    connect(&scanTimer, &QTimer::timeout, this, &CoreServer::scanDevices);
    scanTimer.start(1500);

    wb = new WidebandReader;
    connect(wb, &WidebandReader::reading, this, [this](double afr, double lambda, int status, const QString &text) {
        wbAfr = afr;
        wbLambda = lambda;
        wbStatus = status;
        wbText = text;
        wbLastMs = QDateTime::currentMSecsSinceEpoch();
        sendWideband(false);
    }, Qt::QueuedConnection);
    connect(wb, &WidebandReader::state, this, [this](const QString &s, const QString &text) {
        wbState = s;
        wbStateText = text;
        if (s == "error" || s == "nodata")
            qWarning().noquote() << "Wideband: " + text;
        else if (s == "running")
            qInfo().noquote() << "Wideband: " + text;
        sendWideband(true);
    }, Qt::QueuedConnection);
    // The OpenPort 2.0 jack belongs to the adapter object the ECU connection uses.
    connect(ctrl, &commDevicesController::sigCreatedECU_DevComm, this, [this](comm_device_interface *dev) {
        ecuDev = dev;
        if (wbSource == "op20")
            startWideband();
    });
}

void CoreServer::handleLine(const QString &line)
{
    const QJsonObject m = QJsonDocument::fromJson(line.toUtf8()).object();
    const QString cmd = m.value("cmd").toString();

    if (cmd == "hello")
    {
        QJsonArray models;
        auto *am = ECU->getAvailModels();
        for (auto it = am->constBegin(); it != am->constEnd(); ++it)
            models.append(QJsonObject{ { "id", int(it.key()) }, { "name", it.value() } });
        send(QJsonObject{ { "type", "hello" }, { "version", QString(GIT_VERSION) }, { "models", models } });
        devicesKey.clear();
        scanDevices();
        sendStatus();
    }
    else if (cmd == "selectDevice")
    {
        const int i = m.value("index").toInt(-1);
        if (i >= 0 && i < devices.size() && !connected)
        {
            device d = devices[i];
            d.baudRate = kBaud ? kBaud : 15625;
            if (wbSource == "op20")             // the jack belongs to the adapter being replaced
                QMetaObject::invokeMethod(wb, [this]() { wb->stop(); }, Qt::BlockingQueuedConnection);
            ctrl->setSelectedECUcommDevice(d);
            qInfo().noquote() << "Adapter selected:" << devLabel(d);
        }
    }
    else if (cmd == "setBaud")
    {
        const int b = m.value("baud").toInt(0);
        kBaud = (b == 15625 || b == 62500) ? uint(b) : 0;
    }
    else if (cmd == "setModel")
    {
        const ecuModelType t = ecuModelType(m.value("id").toInt());
        currentModel = int(t);
        QMetaObject::invokeMethod(ECU, [this, t]() { ECU->setECUmodelType(t); }, Qt::QueuedConnection);
    }
    else if (cmd == "setProto")
    {
        const DMA_ProtoType t = DMA_ProtoType(m.value("id").toInt());
        QMetaObject::invokeMethod(ECU, [this, t]() { ECU->setDMAproto(t); }, Qt::QueuedConnection);
    }
    else if (cmd == "connect")
    {
        QMetaObject::invokeMethod(ECU, [this]() {
            // Evo 7/8/9 ROMs answer the MUT wake-up at their own K-line speed: the factory speed is 15625,
            // some Tephra / DMA ROMs are set to 62500. Auto tries 15625 first, then 62500.
            const bool kline = currentModel != int(ecuModelType::EVO_X_ECU_Model);
            QList<uint> rates;
            if (!kline)
                rates << 0;
            else if (kBaud)
                rates << kBaud;
            else
                rates << 15625 << 62500;
            bool ok = false;
            for (int k = 0; k < rates.size() && !ok; k++)
            {
                if (k > 0)
                {
                    qInfo().noquote() << QString("Trying again at %1 baud...").arg(rates[k]);
                    QThread::msleep(3000);          // let the ECU drop the half-open session first
                }
                if (rates[k])
                    ECU->setLineBaud(rates[k]);
                ok = ECU->connectDMA(true);
                if (ok && kline)
                    qInfo().noquote() << QString("K-line speed: %1 baud.").arg(rates[k]);
            }
            if (!ok)
                CoreServer::send(QJsonObject{ { "type", "status" }, { "connected", false }, { "failed", true }, { "romId", romId() } });
        }, Qt::QueuedConnection);
    }
    else if (cmd == "disconnect")
    {
        QMetaObject::invokeMethod(ECU, [this]() { ECU->connectDMA(false); }, Qt::QueuedConnection);
    }
    else if (cmd == "writeCell")
    {
        const int mi = m.value("map").toInt(-1);
        if (!connected || mi < 0 || mi >= maps.size())
            return;
        Map *decl = maps[mi];
        const int X = qMax(1, decl->X_axis.elements);
        const int Y = qMax(1, decl->Y_axis.elements);
        const int row = m.value("row").toInt(-1);
        const int col = m.value("col").toInt(-1);
        if (row < 0 || row >= Y || col < 0 || col >= X)
            return;
        const double value = m.value("value").toDouble(std::numeric_limits<double>::quiet_NaN());
        const Scaling &sc = decl->rom_scaling;
        auto refuse = [&](const QString &why) {
            qWarning().noquote() << why;
            send(QJsonObject{ { "type", "cellWritten" }, { "map", mi }, { "row", row }, { "col", col }, { "ok", false } });
        };
        if (!std::isfinite(value))
            return refuse("Not written: the value is not a number.");
        if (sc.max > sc.min && (value < sc.min || value > sc.max))
            return refuse(QString("Not written: %1 is outside %2 to %3 for %4.").arg(value).arg(sc.min).arg(sc.max).arg(decl->Name));
        const int offset = decl->swapxy ? col * Y + row : row * X + col;
        offsetMemory buff(&decl->rom_scaling, float(value));
        if (buff.isEmpty())
            return refuse(QString("Not written: %1 can't be stored in %2 (outside its storage range).").arg(value).arg(decl->Name));
        buff.addr = decl->addr + quint64(offset) * quint64(decl->rom_scaling.getElementSize());
        // The value the ECU will hold after rounding to the storage type.
        offsetMemory enc = buff;
        const double stored = double(enc.toFloat(&decl->rom_scaling));
        // The write runs on the ECU thread, is gated and read back there; the UI only shows it once confirmed.
        QMetaObject::invokeMethod(ECU, [this, buff, mi, row, col, stored]() {
            const bool ok = ECU->updateRAM(buff);
            CoreServer::send(QJsonObject{ { "type", "cellWritten" }, { "map", mi }, { "row", row }, { "col", col },
                                          { "ok", ok }, { "value", stored } });
        }, Qt::QueuedConnection);
    }
    else if (cmd == "resetRam")
    {
        if (!connected)
            return;
        // Everything that talks to the ECU runs on the ECU thread, so the live poll never overlaps a map read.
        QMetaObject::invokeMethod(ECU, [this]() {
            ECU->stopLog();
            ECU->RAMreset();
            QThread::msleep(300);             // give the ECU time to copy the ROM maps back into RAM
            QVector<Map*> order;
            const QJsonArray items = readMaps(&order);
            ECU->startLog();
            QMetaObject::invokeMethod(this, [this, order, items]() {
                maps = order;
                send(QJsonObject{ { "type", "maps" }, { "items", items }, { "mut", mutNames() }, { "reset", true } });
                qInfo().noquote() << "RAM maps reset to the ROM values.";
            }, Qt::QueuedConnection);
        }, Qt::QueuedConnection);
    }
    else if (cmd == "loggerStart")
        startLogging(m.value("dir").toString());
    else if (cmd == "loggerStop")
        stopLogging();
    else if (cmd == "loggerGet")
        sendLogger();
    else if (cmd == "logFiles")
        sendLogChannels();
    else if (cmd == "logLoad")
    {
        QStringList files;
        for (const QJsonValue &v : m.value("files").toArray())
            if (!v.toString().isEmpty())
                files << v.toString();
        loadEvo(files);
    }
    else if (cmd == "logSelect")
    {
        if (logging)
        {
            qWarning().noquote() << "Stop the log before changing the channels.";
            sendLogChannels();
            return;
        }
        evoSelected.clear();
        for (const QJsonValue &v : m.value("refs").toArray())
            if (evo.indexOf(v.toString()) >= 0 && !evoSelected.contains(v.toString(), Qt::CaseInsensitive))
                evoSelected << v.toString();
        evoOrder = evo.order(evoSelected);
        updateEvoLoop();
        sendLogChannels();
    }
    else if (cmd == "wbPorts")
        sendWbPorts();
    else if (cmd == "wbStart")
    {
        wbSource = m.value("source").toString();
        wbPort = m.value("port").toString();
        wbProto = m.value("proto").toString("aem");
        startWideband();
    }
    else if (cmd == "wbStop")
    {
        wbSource = "off";
        startWideband();
    }
    else if (cmd == "logMonitor")
    {
        evoMonitor = m.value("on").toBool();
        updateEvoLoop();
    }
    else if (cmd.startsWith("patcher"))
        handlePatcher(cmd, m);
}

// ---------------------------------------------------------------- patcher

void CoreServer::handlePatcher(const QString &cmd, const QJsonObject &m)
{
    QString err;
    if (cmd == "patcherLoad")
    {
        const QString xml = m.value("xml").toString();
        const QString rom = m.value("rom").toString();
        if (!xml.isEmpty())
        {
            if (!patcher.loadXml(xml, &err))
                qWarning().noquote() << err;
            else if (!err.isEmpty())
                qWarning().noquote() << err;
            else
                qInfo().noquote() << QString("Patcher: %1 patches in %2").arg(patcher.patches.size()).arg(QFileInfo(xml).fileName());
            err.clear();
        }
        if (!rom.isEmpty())
        {
            if (!patcher.loadRom(rom, &err))
                qWarning().noquote() << err;
            else
                qInfo().noquote() << QString("Patcher: ROM %1 loaded (%2 bytes)").arg(QFileInfo(rom).fileName()).arg(patcher.rom.size());
        }
    }
    else if (cmd == "patcherApply" || cmd == "patcherUndo")
    {
        const bool toPatched = cmd == "patcherApply";
        const bool force = m.value("force").toBool();
        for (const QJsonValue &n : m.value("names").toArray())
        {
            err.clear();
            if (!patcher.apply(n.toString(), toPatched, force, &err))
                qWarning().noquote() << err;
            else
                qInfo().noquote() << (toPatched ? "Patch applied (not saved yet): " : "Patch undone (not saved yet): ") + n.toString();
        }
    }
    else if (cmd == "patcherSave")
    {
        QString path = m.value("path").toString();
        if (path.isEmpty())
            path = patcher.romPath;
        if (path.isEmpty())
            qWarning().noquote() << "Open a ROM file first.";
        else if (!patcher.save(path, &err))
            qWarning().noquote() << err;
        else
            qInfo().noquote() << "ROM saved: " + QDir::toNativeSeparators(path);
    }
    else if (cmd == "patcherRevert")
    {
        patcher.revert();
        qInfo().noquote() << "Unsaved patch changes discarded.";
    }
    send(patcher.toJson());
}

// ---------------------------------------------------------------- logger

static QString csvField(const QString &s)
{
    if (s.contains(',') || s.contains('"'))
        return '"' + QString(s).replace("\"", "\"\"") + '"';
    return s;
}

static QString csvNum(double d)
{
    if (!std::isfinite(d))
        return QString();
    return QString::number(d, 'g', 7);
}

void CoreServer::startLogging(const QString &dirIn)
{
    if (logging)
        return;
    if (!connected)
    {
        qWarning().noquote() << "Connect to the ECU before starting a log.";
        sendLogger();
        return;
    }
    const QString dir = dirIn.isEmpty()
        ? QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation) + "/Evo Live Map/Logs"
        : dirIn;
    QDir().mkpath(dir);
    const QString id = romId().isEmpty() ? QString("ECU") : romId().toUpper();
    const QString name = QString("EvoLiveMap_%1_%2.csv").arg(id, QDateTime::currentDateTime().toString("yyyy-MM-dd_HH-mm-ss"));
    logFile.setFileName(QDir(dir).filePath(name));
    if (!logFile.open(QIODevice::WriteOnly | QIODevice::Text | QIODevice::Truncate))
    {
        qWarning().noquote() << "Cannot create the log file " + QDir::toNativeSeparators(logFile.fileName());
        sendLogger();
        return;
    }
    logColumns.clear();
    evoLogCols.clear();
    evoLogging = false;
    for (int i = 0; i < evo.channels.size(); i++)
            if (evoUsable(i) && evoSelected.contains(evo.channels[i].ref, Qt::CaseInsensitive))
            {
                evoLogCols << i;
                logColumns << evo.channels[i].ref;
            }
    evoLogging = !evoLogCols.isEmpty();
    if (!evoLogging)
    {
        logColumns.clear();
        logNames = mutNames();          // RAM MUT block; columns named at the first sample
    }
    logWb = wbSource != "off";
    logHeader = false;
    logRows = 0;
    logSeconds = 0;
    logStartMs = QDateTime::currentMSecsSinceEpoch();
    lastLoggerMsg = 0;
    logging = true;
    qInfo().noquote() << QString("Logging %1%2 to %3")
                             .arg(evoLogging ? QString("%1 EvoScan channels").arg(evoLogCols.size()) : QString("the live RAM values"),
                                  logWb ? QString(" and the wideband") : QString(),
                                  QDir::toNativeSeparators(logFile.fileName()));
    updateEvoLoop();
    sendLogger();
}

// EvoScan's CSV layout, so EvoScan and log viewers that read EvoScan logs can open the file.
void CoreServer::writeCsvRow(const QVector<double> &vals)
{
    const QDateTime now = QDateTime::currentDateTime();
    if (!logHeader)
    {
        QStringList h{ "LogID", "LogEntryDate", "LogEntryTime", "LogEntrySeconds" };
        for (const QString &c : qAsConst(logColumns))
            h << csvField(c);
        if (logWb)
            h << "WideBandAF" << "WideBandLambda";      // EvoScan's name for a serial wideband column
        logFile.write(h.join(',').toUtf8() + '\n');
        logHeader = true;
    }
    logSeconds = (now.toMSecsSinceEpoch() - logStartMs) / 1000.0;
    QStringList row{ QString::number(logRows + 1), now.toString("yyyy-MM-dd"), now.toString("HH:mm:ss.zzz"),
                     QString::number(logSeconds, 'f', 3) };
    for (double d : vals)
        row << csvNum(d);
    if (logWb)
    {
        // Latest reading, held until a newer one arrives; empty when stale or not a valid lambda.
        const bool fresh = wbLastMs > 0 && now.toMSecsSinceEpoch() - wbLastMs < 1000 && wbStatus == 0;
        row << csvNum(fresh ? wbAfr : qQNaN()) << csvNum(fresh ? wbLambda : qQNaN());
    }
    logFile.write(row.join(',').toUtf8() + '\n');
    logRows++;
}

void CoreServer::writeLogRow(const QVector<float> &v)
{
    if (!logHeader && logColumns.isEmpty())
        for (int i = 0; i < v.size(); i++)
            logColumns << logNames.value(QString::number(i)).toString(QString("MUT %1").arg(i));
    QVector<double> d;
    d.reserve(v.size());
    for (float f : v)
        d << double(f);
    writeCsvRow(d);
}

void CoreServer::logProgress(qint64 now)
{
    if (now - lastLoggerMsg >= 1000)        // progress once a second
    {
        lastLoggerMsg = now;
        logFile.flush();
        sendLogger();
    }
}

void CoreServer::stopLogging()
{
    if (!logging)
        return;
    logging = false;
    logFile.close();
    qInfo().noquote() << QString("Log saved: %1 (%2 rows, %3 s)").arg(QDir::toNativeSeparators(logFile.fileName())).arg(logRows).arg(logSeconds, 0, 'f', 1);
    updateEvoLoop();
    sendLogger();
}

void CoreServer::sendLogger()
{
    send(QJsonObject{ { "type", "logger" }, { "recording", logging },
                      { "path", logFile.fileName().isEmpty() ? QString() : QDir::toNativeSeparators(logFile.fileName()) },
                      { "rows", logRows }, { "seconds", logSeconds },
                      { "mode", evoLogging ? "evoscan" : "ram" }, { "columns", logColumns.size() + (logWb ? 2 : 0) },
                      { "wideband", logWb },
                      { "hz", std::round(evoHz * 10) / 10 } });
}

// ---------------------------------------------------------------- wideband

void CoreServer::startWideband()
{
    QMetaObject::invokeMethod(wb, [this]() { wb->stop(); }, Qt::BlockingQueuedConnection);
    wbAfr = wbLambda = qQNaN();
    wbStatus = -1;
    wbText.clear();
    wbLastMs = 0;
    if (wbSource == "serial")
    {
        if (wbPort.isEmpty())
        {
            wbState = "error";
            wbStateText = "Choose the COM port of the wideband controller.";
            sendWideband(true);
            return;
        }
        const QString port = wbPort, proto = wbProto;
        QMetaObject::invokeMethod(wb, [this, port, proto]() { wb->startSerial(port, proto); }, Qt::QueuedConnection);
    }
    else if (wbSource == "op20")
    {
        OP20 *op = dynamic_cast<OP20 *>(ecuDev.data());
        if (!op)
        {
            wbState = "error";
            wbStateText = "The OpenPort 2.0 jack needs an OpenPort 2.0 as the selected adapter (Connect & Setup, step 1).";
            sendWideband(true);
            return;
        }
        QMetaObject::invokeMethod(wb, [this, op]() { wb->startOp20(op); }, Qt::QueuedConnection);
    }
    else
    {
        wbState = "stopped";
        wbStateText.clear();
        sendWideband(true);
    }
}

void CoreServer::sendWideband(bool force)
{
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    if (!force && now - lastWbMsg < 100)          // 10 updates a second to the UI
        return;
    lastWbMsg = now;
    const bool fresh = wbLastMs > 0 && now - wbLastMs < 1500;
    send(QJsonObject{ { "type", "wideband" }, { "source", wbSource }, { "proto", wbProto }, { "port", wbPort },
                      { "state", wbState }, { "text", wbStateText }, { "fresh", fresh },
                      { "afr", std::isfinite(wbAfr) ? QJsonValue(wbAfr) : QJsonValue() },
                      { "lambda", std::isfinite(wbLambda) ? QJsonValue(wbLambda) : QJsonValue() },
                      { "status", wbStatus }, { "statusText", wbText } });
}

void CoreServer::sendWbPorts()
{
    send(QJsonObject{ { "type", "wbPorts" }, { "items", WidebandReader::serialPorts() },
                      { "op20", dynamic_cast<OP20 *>(ecuDev.data()) != nullptr } });
}

bool CoreServer::evoUsable(int i) const
{
    const EvoScanChannel &c = evo.channels[i];
    return c.byAddr ? connected : mutTable != 0;
}

// ---------------------------------------------------------------- EvoScan channels

quint32 CoreServer::mutTableFor(const QString &id)
{
    // 1. <live name="MUT_TABLE" address="3EE84"/> in the definition file
    const QString dir = QCoreApplication::applicationDirPath() + "/xml/";
    if (!id.isEmpty())
        for (const QString &f : QDir(dir).entryList(QStringList() << (id + "*.xml"), QDir::Files))
        {
            QFile file(dir + f);
            if (!file.open(QIODevice::ReadOnly))
                continue;
            QDomDocument doc;
            if (!doc.setContent(&file))
                continue;
            const QDomNodeList l = doc.elementsByTagName("live");
            for (int i = 0; i < l.size(); i++)
            {
                const QDomElement e = l.at(i).toElement();
                if (e.attribute("name").compare("MUT_TABLE", Qt::CaseInsensitive) != 0)
                    continue;
                bool ok = false;
                const quint32 a = e.attribute("address").toUInt(&ok, 16);
                if (ok && a)
                    return a;
            }
        }
    // 2. Evo 9 8859x715 ROMs (stock, Tephra v7, FreeFuel): "MUT Table" at 0x3EE84 in the ECUFlash definitions
    const QString u = id.toUpper();
    if (u.size() == 8 && u.startsWith("8859") && u.endsWith("715"))
        return 0x3EE84;
    return 0;
}

void CoreServer::prepareMutTable()
{
    mutTable = 0;
    mutPtrs.clear();
    evoDirect = false;
    if (currentModel == int(ecuModelType::EVO_X_ECU_Model))
    {
        qInfo().noquote() << "Evo X: EvoScan Mode23 channels are read by address over CAN; no MUT table is needed.";
        sendLogChannels();
        updateEvoLoop();
        return;
    }
    const QString id = romId();
    const quint32 table = mutTableFor(id);
    if (!table)
    {
        qWarning().noquote() << QString("EvoScan channels: the MUT table address for ROM %1 is not known, so only the live RAM values can be logged. "
                                        "Add <live name=\"MUT_TABLE\" address=\"...\"/> (the \"MUT Table\" address from the ECUFlash definition) to %1-elm.xml.").arg(id);
        sendLogChannels();
        return;
    }
    QMetaObject::invokeMethod(ECU, [this, table]() {
        QVector<quint32> ptrs;
        if (ECU->selectedDMAproto)
        {
            const QByteArray a = ECU->selectedDMAproto->directDMAread(table, 256 * 4);
            if (a.size() == 256 * 4)
                for (int i = 0; i < 256; i++)
                    ptrs << qFromBigEndian<quint32>(a.constData() + i * 4);
        }
        QMetaObject::invokeMethod(this, [this, table, ptrs]() {
            int good = 0;
            for (quint32 p : ptrs)
                if ((p >> 16) == 0xFFFF || p < 0x100000)
                    good++;
            if (ptrs.size() == 256 && good >= 200)
            {
                mutTable = table;
                mutPtrs = ptrs;
                qInfo().noquote() << QString("MUT table found at 0x%1: EvoScan channels are read straight from ECU memory.").arg(QString::number(table, 16).toUpper());
            }
            else
                qWarning().noquote() << QString("EvoScan channels: no MUT table at 0x%1 in this ROM (%2 of 256 entries look like addresses). Only the live RAM values can be logged.")
                                            .arg(QString::number(table, 16).toUpper()).arg(good);
            sendLogChannels();
            updateEvoLoop();
        }, Qt::QueuedConnection);
    }, Qt::QueuedConnection);
}

void CoreServer::loadEvo(const QStringList &files)
{
    QString msgs;
    evo.load(files, &msgs);
    for (const QString &l : msgs.split('\n', Qt::SkipEmptyParts))
        qWarning().noquote() << l;
    if (!evo.channels.isEmpty())
    {
        QStringList names;
        for (const QString &f : qAsConst(evo.files))
            names << QFileInfo(f).fileName();
        qInfo().noquote() << QString("EvoScan: %1 channels from %2").arg(evo.channels.size()).arg(names.join(", "));
    }
    QStringList keep;
    for (const QString &r : qAsConst(evoSelected))
        if (evo.indexOf(r) >= 0)
            keep << r;
    evoSelected = keep;
    evoOrder = evo.order(evoSelected);
    updateEvoLoop();
    sendLogChannels();
}

void CoreServer::sendLogChannels()
{
    QJsonArray found;
    for (const QString &f : EvoScanSet::findFiles())
        found.append(f);
    QJsonArray loaded;
    for (const QString &f : qAsConst(evo.files))
        loaded.append(QDir::toNativeSeparators(f));
    QJsonArray items;
    for (const EvoScanChannel &c : qAsConst(evo.channels))
    {
        const int i = int(&c - evo.channels.constData());
        QJsonObject o{ { "ref", c.ref }, { "name", c.display }, { "unit", c.unit },
                       { "id", c.byAddr ? QString("23%1").arg(c.addr, 6, 16, QChar('0')).toUpper()
                                        : QString("%1").arg(c.mutId, 2, 16, QChar('0')).toUpper() },
                       { "kind", c.byAddr ? "mode23" : "mut" }, { "ok", evoUsable(i) },
                       { "eval", c.eval }, { "notes", c.notes.left(400) }, { "file", c.file },
                       { "def", c.defaultOn }, { "on", evoSelected.contains(c.ref, Qt::CaseInsensitive) } };
        if (c.byAddr)
            o["addr"] = QString::number(c.addr, 16).toUpper();
        else if (c.mutId >= 0 && c.mutId < mutPtrs.size())
            o["addr"] = QString::number(mutPtrs[c.mutId], 16).toUpper();
        items.append(o);
    }
    QJsonArray skipped;
    for (const QString &s : qAsConst(evo.skipped))
        skipped.append(s);
    send(QJsonObject{ { "type", "logChannels" }, { "found", found }, { "files", loaded }, { "items", items }, { "skipped", skipped },
                      { "mutTable", mutTable ? QString::number(mutTable, 16).toUpper() : QString() },
                      { "direct", evoDirect }, { "connected", connected },
                      { "evox", currentModel == int(ecuModelType::EVO_X_ECU_Model) } });
}

void CoreServer::updateEvoLoop()
{
    const int gen = ++evoGen;             // any running loop stops at its next step
    evoHz = 0;
    lastEvoMs = 0;
    evoSpans.clear();
    if (!connected || evoOrder.isEmpty() || !(evoMonitor || (logging && evoLogging)))
        return;
    EvoPlan p;
    p.table = mutTable;
    p.ptrs = mutPtrs;
    p.direct = evoDirect;
    QVector<QPair<quint32, int>> items;
    for (int i : qAsConst(evoOrder))
    {
        const EvoScanChannel &c = evo.channels[i];
        if (c.byAddr)
            items << qMakePair(c.addr, c.size);
        else if (mutTable)
            p.ids << c.mutId;
    }
    // Mode23 items: neighbouring addresses share one read.
    std::sort(items.begin(), items.end());
    for (const auto &it : qAsConst(items))
    {
        if (!p.aspans.isEmpty() && it.first <= p.aspans.last().first + quint32(p.aspans.last().second) + 16)
        {
            const quint32 end = qMax(p.aspans.last().first + quint32(p.aspans.last().second), it.first + quint32(it.second));
            p.aspans.last().second = int(end - p.aspans.last().first);
        }
        else
            p.aspans.append(it);
    }
    if (p.ids.isEmpty() && p.aspans.isEmpty())
        return;
    evoSpans = p.aspans;
    std::sort(p.ids.begin(), p.ids.end());
    p.ids.erase(std::unique(p.ids.begin(), p.ids.end()), p.ids.end());
    // Neighbouring IDs share one indirect read: an unused ID in between costs one byte.
    for (int id : qAsConst(p.ids))
    {
        if (!p.runs.isEmpty() && id - (p.runs.last().first + p.runs.last().second) <= 12)
            p.runs.last().second = id - p.runs.last().first + 1;
        else
            p.runs.append(qMakePair(id, 1));
    }
    // Fallback: neighbouring RAM addresses share one direct read.
    QVector<quint32> addrs;
    for (int id : qAsConst(p.ids))
        addrs << p.ptrs.value(id);
    std::sort(addrs.begin(), addrs.end());
    addrs.erase(std::unique(addrs.begin(), addrs.end()), addrs.end());
    for (quint32 a : qAsConst(addrs))
    {
        if (!p.spans.isEmpty() && a >= p.spans.last().first + quint32(p.spans.last().second)
            && a - (p.spans.last().first + quint32(p.spans.last().second)) <= 32)
            p.spans.last().second = int(a - p.spans.last().first + 1);
        else
            p.spans.append(qMakePair(a, 1));
    }
    QMetaObject::invokeMethod(ECU, [this, gen, p]() { evoStep(gen, p); }, Qt::QueuedConnection);
}

// Runs on the ECU thread, between the live-map polls (same thread, so they never overlap).
void CoreServer::evoStep(int gen, EvoPlan p)
{
    if (gen != evoGen.load() || !ECU->selectedDMAproto)
        return;
    DMA_proto *dma = ECU->selectedDMAproto;
    QByteArray raw(256, '\0');
    bool ok = true;
    if (!p.ids.isEmpty() && !p.direct)
    {
        for (const auto &r : qAsConst(p.runs))
        {
            const QByteArray a = dma->indirectDMAread(p.table + quint32(r.first) * 4, r.second);
            if (a.size() != r.second)
            {
                ok = false;
                break;
            }
            raw.replace(r.first, r.second, a);
        }
        if (ok && !p.checked)
        {
            // Once: compare with direct reads of the same addresses. Live values move a little between the
            // two reads, so most (not all) bytes must match.
            p.checked = true;
            int n = 0, same = 0;
            for (const auto &s : qAsConst(p.spans))
            {
                const QByteArray a = dma->directDMAread(s.first, s.second);
                if (a.size() != s.second)
                    continue;
                for (int id : qAsConst(p.ids))
                {
                    const quint32 addr = p.ptrs.value(id);
                    if (addr >= s.first && addr < s.first + quint32(s.second))
                    {
                        n++;
                        if (raw[id] == a[int(addr - s.first)])
                            same++;
                    }
                }
            }
            if (n >= 4 && same * 10 < n * 6)
                ok = false;
            else
                QMetaObject::invokeMethod(this, [n, same]() {
                    qInfo().noquote() << QString("EvoScan channels: indirect DMA reads checked (%1 of %2 match direct reads).").arg(same).arg(n);
                }, Qt::QueuedConnection);
        }
        if (!ok)
        {
            p.direct = true;
            ok = true;
            QMetaObject::invokeMethod(this, [this]() {
                evoDirect = true;
                qWarning().noquote() << "EvoScan channels: the indirect DMA read did not answer as expected; using direct reads instead (a little slower).";
            }, Qt::QueuedConnection);
        }
    }
    if (!p.ids.isEmpty() && p.direct)
    {
        for (const auto &s : qAsConst(p.spans))
        {
            const QByteArray a = dma->directDMAread(s.first, s.second);
            if (a.size() != s.second)
            {
                ok = false;
                break;
            }
            for (int id : qAsConst(p.ids))
            {
                const quint32 addr = p.ptrs.value(id);
                if (addr >= s.first && addr < s.first + quint32(s.second))
                    raw[id] = a[int(addr - s.first)];
            }
        }
    }
    QVector<QByteArray> adata;
    for (int k = 0; ok && k < p.aspans.size(); k++)
    {
        const QByteArray a = dma->directDMAread(p.aspans[k].first, p.aspans[k].second);
        if (a.size() != p.aspans[k].second)
            ok = false;
        adata << a;
    }
    if (ok)
    {
        const qint64 t = QDateTime::currentMSecsSinceEpoch();
        QMetaObject::invokeMethod(this, [this, raw, adata, t, gen]() {
            if (gen == evoGen.load())
                onEvoSample(raw, adata, t);
        }, Qt::QueuedConnection);
    }
    QTimer::singleShot(ok ? 2 : 500, ECU, [this, gen, p]() { evoStep(gen, p); });
}

void CoreServer::onEvoSample(const QByteArray &raw, const QVector<QByteArray> &adata, qint64 t)
{
    if (lastEvoMs > 0 && t > lastEvoMs)
    {
        const double inst = 1000.0 / double(t - lastEvoMs);
        evoHz = evoHz > 0 ? evoHz * 0.85 + inst * 0.15 : inst;
    }
    lastEvoMs = t;
    QJSValue v = evo.js.newObject();
    QVector<double> vals(evo.channels.size(), std::numeric_limits<double>::quiet_NaN());
    for (int i : qAsConst(evoOrder))
    {
        const EvoScanChannel &c = evo.channels[i];
        double x = qQNaN();
        if (c.byAddr)
        {
            // Big-endian, unsigned, ResponseBytes long, from whichever span holds it.
            for (int k = 0; k < evoSpans.size() && k < adata.size(); k++)
            {
                const quint32 s = evoSpans[k].first;
                if (c.addr >= s && c.addr + quint32(c.size) <= s + quint32(adata[k].size()))
                {
                    quint32 u = 0;
                    for (int b = 0; b < c.size; b++)
                        u = (u << 8) | quint8(adata[k].at(int(c.addr - s) + b));
                    x = double(u);
                    break;
                }
            }
        }
        else if (mutTable && c.mutId >= 0 && c.mutId < raw.size())
            x = double(quint8(raw.at(c.mutId)));
        const double d = std::isfinite(x) ? evo.value(i, x, v) : qQNaN();
        vals[i] = d;
        v.setProperty(c.ref, d);
    }
    if (logging && evoLogging)
    {
        QVector<double> row;
        row.reserve(evoLogCols.size());
        for (int i : qAsConst(evoLogCols))
            row << vals[i];
        writeCsvRow(row);
        logProgress(t);
    }
    if (t - lastValuesMsg >= 100)           // 10 updates a second to the UI
    {
        lastValuesMsg = t;
        QJsonObject o;
        for (int i : qAsConst(evoOrder))
            o[evo.channels[i].ref] = std::isfinite(vals[i]) ? QJsonValue(vals[i]) : QJsonValue();
        send(QJsonObject{ { "type", "logValues" }, { "v", o }, { "hz", std::round(evoHz * 10) / 10 } });
    }
}

void CoreServer::scanDevices()
{
    QList<device> found;
    QStringList seen;
    for (auto classGUID : subscribeInterfaces)
    {
        HDEVINFO h = SetupDiGetClassDevs(&classGUID, nullptr, nullptr, DIGCF_PRESENT | DIGCF_DEVICEINTERFACE);
        if (h == INVALID_HANDLE_VALUE)
            continue;
        SP_DEVINFO_DATA di;
        ZeroMemory(&di, sizeof(di));
        di.cbSize = sizeof(di);
        for (DWORD i = 0; SetupDiEnumDeviceInfo(h, i, &di); i++)
        {
            device dev = getDevProp(h, di);
            dev.direction = dir::arrive;
            checkType(&dev);
            if (dev.type == deviceType::undef)
                continue;
            const QString id = dev.DeviceUniqueID + "|" + devType(dev.type);
            if (seen.contains(id))
                continue;
            seen << id;
            found.append(dev);
        }
        SetupDiDestroyDeviceInfoList(h);
    }
    const QString key = seen.join(";");
    if (key == devicesKey)
        return;
    devicesKey = key;
    devices = found;
    sendDevices();
}

void CoreServer::sendDevices()
{
    QJsonArray items;
    for (int i = 0; i < devices.size(); i++)
        items.append(QJsonObject{ { "index", i }, { "label", devLabel(devices[i]) }, { "kind", devType(devices[i].type) },
                                  { "id", devices[i].DeviceUniqueID } });
    send(QJsonObject{ { "type", "devices" }, { "items", items } });
}

void CoreServer::sendStatus()
{
    send(QJsonObject{ { "type", "status" }, { "connected", connected }, { "romId", romId() } });
}

QJsonArray CoreServer::readMaps(QVector<Map*> *order)
{
    QList<Map*> list = ECU->ecuDef.RAMtables.values();
    std::sort(list.begin(), list.end(), [](Map *a, Map *b) {
        return a->Category == b->Category ? a->Name < b->Name : a->Category < b->Category;
    });

    QJsonArray items;
    for (Map *decl : qAsConst(list))
    {
        if (decl->addr == 0)                      // patch tables, not maps
            continue;
        decl->elements = decl->X_axis.elements * decl->Y_axis.elements;
        mapDefinition *d = ECU->getMap(decl);
        if (!d)                                   // did not arrive in full: left out (getMap says why)
            continue;
        const int X = qMax(1, decl->X_axis.elements);
        const int Y = qMax(1, decl->Y_axis.elements);

        const QVector<float> raw = d->Map.fromMemoryA(&decl->rom_scaling, decl->getMapSize());
        QJsonArray xs, ys, cells;
        if (decl->X_axis.addr != 0 && !d->X_axis.isEmpty())
            for (float f : d->X_axis.fromMemoryA(&decl->X_axis.rom_scaling, X)) xs.append(double(f));
        else
            for (int i = 0; i < X; i++) xs.append(i);
        if (decl->Y_axis.addr != 0 && !d->Y_axis.isEmpty())
            for (float f : d->Y_axis.fromMemoryA(&decl->Y_axis.rom_scaling, Y)) ys.append(double(f));
        else
            for (int i = 0; i < Y; i++) ys.append(i);
        for (int y = 0; y < Y; y++)
            for (int x = 0; x < X; x++)
            {
                const int idx = decl->swapxy ? x * Y + y : y * X + x;
                cells.append(idx < raw.size() ? double(raw[idx]) : 0.0);
            }

        QJsonObject o;
        o["index"] = items.size();
        o["name"] = decl->Name;
        o["category"] = decl->Category;
        o["addr"] = QString::number(decl->addr, 16).toUpper();
        o["rows"] = Y;
        o["cols"] = X;
        o["x"] = xs;
        o["y"] = ys;
        o["cells"] = cells;
        o["format"] = decl->rom_scaling.format;
        o["xFormat"] = decl->X_axis.rom_scaling.format;
        o["yFormat"] = decl->Y_axis.rom_scaling.format;
        o["xName"] = decl->X_axis.Name;
        o["yName"] = decl->Y_axis.Name;
        o["min"] = decl->rom_scaling.min;
        o["max"] = decl->rom_scaling.max;
        o["inc"] = double(decl->rom_scaling.increment);
        o["xMut"] = decl->X_axis.ram_mut_number;
        o["yMut"] = decl->Y_axis.ram_mut_number;
        items.append(o);
        if (order)
            order->append(decl);
        delete d;
    }
    return items;
}

QJsonObject CoreServer::mutNames()
{
    // Names of the live (RAM MUT) values, from the definition file's <ram_mut> entries
    QJsonObject names;
    const QString id = romId();
    if (id.isEmpty())
        return names;
    const QString dir = QCoreApplication::applicationDirPath() + "/xml/";
    const QStringList files = QDir(dir).entryList(QStringList() << (id + "*.xml"), QDir::Files);
    for (const QString &f : files)
    {
        QFile file(dir + f);
        if (!file.open(QIODevice::ReadOnly))
            continue;
        QDomDocument doc;
        if (!doc.setContent(&file))
            continue;
        const QDomNodeList l = doc.elementsByTagName("ram_mut");
        for (int i = 0; i < l.size(); i++)
        {
            const QDomElement e = l.at(i).toElement();
            names[QString::number(e.attribute("number").toInt(nullptr, 0))] = e.attribute("name");
        }
        if (!names.isEmpty())
            break;
    }
    return names;
}

void CoreServer::onConnected(bool state)
{
    connected = state;
    maps.clear();
    sendStatus();
    if (!state)
    {
        stopLogging();
        mutTable = 0;
        mutPtrs.clear();
        updateEvoLoop();
        sendLogChannels();
        return;
    }
    // Map reads talk to the ECU, so they run on the ECU thread like every other ECU access.
    QMetaObject::invokeMethod(ECU, [this]() {
        QVector<Map*> order;
        const QJsonArray items = readMaps(&order);
        ECU->startLog();
        QMetaObject::invokeMethod(this, [this, order, items]() {
            if (!connected)
                return;
            maps = order;
            send(QJsonObject{ { "type", "maps" }, { "items", items }, { "mut", mutNames() } });
            prepareMutTable();
        }, Qt::QueuedConnection);
    }, Qt::QueuedConnection);
}

void CoreServer::onLive(QVector<float> v)
{
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    if (logging && !evoLogging)
    {
        writeLogRow(v);
        logProgress(now);
    }
    if (now - lastLiveMs < 40)                    // at most 25 updates a second to the UI
        return;
    lastLiveMs = now;
    QJsonArray a;
    for (float f : v)
        a.append(double(f));
    send(QJsonObject{ { "type", "live" }, { "v", a } });
}
