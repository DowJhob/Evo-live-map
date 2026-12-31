#include "coreserver.h"

#include <QJsonDocument>
#include <QMutex>
#include <QMutexLocker>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QDomDocument>
#include <QCoreApplication>
#include <algorithm>
#include <iostream>
#include <string>
#include <cstdio>

static QMutex g_outMutex;
static QString g_romId;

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
    fwrite(b.constData(), 1, size_t(b.size()), stdout);
    fflush(stdout);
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
            d.baudRate = 62500;
            ctrl->setSelectedECUcommDevice(d);
            qInfo().noquote() << "Adapter selected:" << devLabel(d);
        }
    }
    else if (cmd == "setModel")
    {
        const ecuModelType t = ecuModelType(m.value("id").toInt());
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
            if (!ECU->connectDMA(true))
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
        const double value = m.value("value").toDouble();
        const int offset = decl->swapxy ? col * Y + row : row * X + col;
        offsetMemory buff(&decl->rom_scaling, float(value));
        buff.addr = decl->addr + quint64(offset) * quint64(decl->rom_scaling.getElementSize());
        QMetaObject::invokeMethod(ECU, [this, buff]() { ECU->updateRAM(buff); }, Qt::QueuedConnection);
        send(QJsonObject{ { "type", "cellWritten" }, { "map", mi }, { "row", row }, { "col", col }, { "value", value } });
    }
    else if (cmd == "resetRam")
    {
        if (!connected)
            return;
        // Everything that talks to the ECU runs on the ECU thread, so the live poll never overlaps a map read.
        QMetaObject::invokeMethod(ECU, [this]() {
            ECU->stopLog();
            ECU->RAMreset();
            QVector<Map*> order;
            const QJsonArray items = readMaps(&order);
            CoreServer::send(QJsonObject{ { "type", "maps" }, { "items", items }, { "mut", mutNames() }, { "reset", true } });
            ECU->startLog();
            qInfo().noquote() << "RAM maps reset to the ROM values.";
        }, Qt::QueuedConnection);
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
        return;
    QVector<Map*> order;
    const QJsonArray items = readMaps(&order);
    maps = order;
    send(QJsonObject{ { "type", "maps" }, { "items", items }, { "mut", mutNames() } });
    QMetaObject::invokeMethod(ECU, [this]() { ECU->startLog(); }, Qt::QueuedConnection);
}

void CoreServer::onLive(QVector<float> v)
{
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    if (now - lastLiveMs < 40)                    // at most 25 updates a second to the UI
        return;
    lastLiveMs = now;
    QJsonArray a;
    for (float f : v)
        a.append(double(f));
    send(QJsonObject{ { "type", "live" }, { "v", a } });
}
