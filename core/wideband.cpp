#include "wideband.h"

#include <QSerialPort>
#include <QSerialPortInfo>
#include <QDateTime>
#include <QJsonObject>

#include "src/comm-device-interface/op20.h"

#include <vector>

WidebandReader::WidebandReader()
{
    moveToThread(&th);
    th.start();
}

WidebandReader::~WidebandReader()
{
    QMetaObject::invokeMethod(this, [this]() { stop(); }, Qt::BlockingQueuedConnection);
    th.quit();
    th.wait(3000);
}

QJsonArray WidebandReader::serialPorts()
{
    QJsonArray a;
    for (const QSerialPortInfo &i : QSerialPortInfo::availablePorts())
    {
        QString label = i.portName();
        if (!i.description().isEmpty())
            label += " · " + i.description();
        a.append(QJsonObject{ { "port", i.portName() }, { "label", label } });
    }
    return a;
}

void WidebandReader::armWatchdog()
{
    lastData = QDateTime::currentMSecsSinceEpoch();
    noData = false;
    if (!watch)
    {
        watch = new QTimer(this);
        watch->setInterval(1000);
        connect(watch, &QTimer::timeout, this, [this]() {
            const bool stale = QDateTime::currentMSecsSinceEpoch() - lastData > 2500;
            if (stale && !noData)
            {
                noData = true;
                emit state("nodata", QString("No data from %1. Check the wiring, that the controller is powered, and the protocol.").arg(what));
            }
        });
    }
    watch->start();
}

void WidebandReader::startSerial(const QString &name, const QString &proto)
{
    stop();
    if (proto == "innovate")
        parser.reset(new InnovateParser);
    else if (proto == "plx")
        parser.reset(new PlxParser);
    else
        parser.reset(new AemParser);
    what = QString("%1 (%2)").arg(name, parser->name());
    port = new QSerialPort(this);
    port->setPortName(name);
    port->setBaudRate(parser->baud());
    port->setDataBits(QSerialPort::Data8);
    port->setParity(QSerialPort::NoParity);
    port->setStopBits(QSerialPort::OneStop);
    port->setFlowControl(QSerialPort::NoFlowControl);
    if (!port->open(QIODevice::ReadOnly))
    {
        const QString err = port->errorString();
        delete port;
        port = nullptr;
        emit state("error", QString("Cannot open %1: %2").arg(name, err));
        return;
    }
    connect(port, &QSerialPort::readyRead, this, [this]() { if (port) feed(port->readAll()); });
    armWatchdog();
    emit state("running", QString("Reading %1 at %2 baud").arg(what).arg(parser->baud()));
}

// The OpenPort 2.0's 2.5 mm jack is a receive-only RS-232 input on J2534 channel ISO9141_INNO (19200 baud).
// It shares the device handle with the ECU connection: OP20::open/close skip PassThruOpen/Close while
// WBinUse is set, and we only close the device here when the ECU side is not using it.
void WidebandReader::startOp20(OP20 *dev)
{
    stop();
    if (!dev)
    {
        emit state("error", "The OpenPort 2.0 wideband jack is only available when an OpenPort 2.0 is the selected adapter.");
        return;
    }
    PassThru *pt = dev->j2534;
    if (!dev->inUse && !dev->WBinUse)
    {
        const PassThru::Status s = pt->PassThruOpen(QByteArray(), &dev->devID);
        if (s != PassThru::NoError && s != PassThru::DeviceInUse)
        {
            emit state("error", "Could not open the OpenPort 2.0: " + pt->lastErrorString());
            return;
        }
    }
    unsigned long chan = 0;
    if (pt->PassThruConnect(dev->devID, Protocol::ISO9141_INNO, ConnectFlag::ISO9141NoChecksum, 19200, &chan) != PassThru::NoError)
    {
        emit state("error", "Could not open the OpenPort 2.0 wideband input: " + pt->lastErrorString());
        if (!dev->inUse)
            pt->PassThruClose(dev->devID);
        return;
    }
    // J2534 channels receive nothing without a filter: pass everything.
    Message mask(Protocol::ISO9141_INNO), pattern(Protocol::ISO9141_INNO);
    mask.m_dataSize = pattern.m_dataSize = 1;
    mask.m_data[0] = pattern.m_data[0] = 0;
    unsigned long filterId = 0;
    if (pt->PassThruStartMsgFilter(chan, PassThru::PassFilter, &mask, &pattern, nullptr, &filterId) != PassThru::NoError)
    {
        emit state("error", "Could not set up the OpenPort 2.0 wideband input: " + pt->lastErrorString());
        pt->PassThruDisconnect(chan);
        if (!dev->inUse)
            pt->PassThruClose(dev->devID);
        return;
    }
    dev->WBinUse = true;
    dev->chanID_INNO = chan;
    op20 = dev;
    op20Chan = chan;
    parser.reset(new InnovateParser);
    what = "the OpenPort 2.0 jack (Innovate)";
    if (!op20Poll)
    {
        op20Poll = new QTimer(this);
        op20Poll->setInterval(20);
        connect(op20Poll, &QTimer::timeout, this, &WidebandReader::pollOp20);
    }
    op20Poll->start();
    armWatchdog();
    emit state("running", "Reading the OpenPort 2.0 jack (Innovate MTS, 19200 baud)");
}

void WidebandReader::pollOp20()
{
    if (!op20 || !op20Chan)
        return;
    static thread_local std::vector<Message> msgs(16);
    unsigned long n = msgs.size();
    const PassThru::Status s = op20->j2534->PassThruReadMsgs(op20Chan, msgs.data(), &n, 0);
    if (s != PassThru::NoError && s != PassThru::BufferEmpty && s != PassThru::Timeout)
        return;
    QByteArray a;
    for (unsigned long i = 0; i < n && i < msgs.size(); i++)
        if (msgs[i].m_dataSize > 0 && msgs[i].m_dataSize <= Message::maxSize)
            a.append(msgs[i].m_data, int(msgs[i].m_dataSize));
    feed(a);
}

void WidebandReader::stop()
{
    const bool was = port || op20Chan;
    if (watch)
        watch->stop();
    if (port)
    {
        port->close();
        delete port;
        port = nullptr;
    }
    if (op20Poll)
        op20Poll->stop();
    if (op20 && op20Chan)
    {
        op20->j2534->PassThruDisconnect(op20Chan);
        op20->chanID_INNO = 0;
        op20->WBinUse = false;
        if (!op20->inUse)
            op20->j2534->PassThruClose(op20->devID);
    }
    op20 = nullptr;
    op20Chan = 0;
    parser.reset();
    if (was)
        emit state("stopped", "Wideband input stopped.");
}

void WidebandReader::feed(const QByteArray &a)
{
    if (!parser || a.isEmpty())
        return;
    std::vector<WbReading> out;
    parser->feed(reinterpret_cast<const uint8_t *>(a.constData()), size_t(a.size()), out);
    if (out.empty())
        return;
    lastData = QDateTime::currentMSecsSinceEpoch();
    if (noData)
    {
        noData = false;
        emit state("running", QString("Reading %1").arg(what));
    }
    const WbReading &r = out.back();       // newest reading
    emit reading(r.afr, r.lambda, r.status, QString::fromStdString(r.text));
}
