#include "evoXcan.h"
#include "evoxframes.h"

#include <QElapsedTimer>
#include <cstring>
#include <QThread>
#include <vector>

evoXcan::evoXcan(comm_device_interface *p_devComm) : DMA_proto(p_devComm)
{
    name = "Evo X over CAN (Mode23 / TephraX live tune)";
    type = DMA_ProtoType::tephraX;
}

evoXcan::~evoXcan()
{
    if (pollTimer)
        pollTimer->stop();
}

bool evoXcan::connect_()
{
    jc = dynamic_cast<j2534_comm *>(p_devComm);
    if (!jc)
    {
        qWarning().noquote() << "The Evo X talks over CAN: choose an OpenPort 2.0 (or another J2534 adapter). The OpenPort 1.3 cannot do CAN.";
        return false;
    }
    if (!p_devComm->open())
    {
        qWarning().noquote() << "Could not open the J2534 adapter: " + jc->j2534->lastErrorString();
        return false;
    }
    PassThru *pt = jc->j2534;
    if (pt->PassThruConnect(jc->devID, Protocol::ISO15765, PassThru::ConnectFlags(), 500000, &jc->chanID) != PassThru::NoError)
    {
        qWarning().noquote() << "Could not open the CAN channel (ISO 15765, 500 kbit/s): " + pt->lastErrorString();
        p_devComm->close();
        return false;
    }
    // Flow control filter: we send on 7E0, the ECU answers on 7E8.
    Message mask(Protocol::ISO15765), pattern(Protocol::ISO15765), flow(Protocol::ISO15765);
    for (Message *m : { &mask, &pattern, &flow })
    {
        m->m_txFlags = Message::OutISO15765FramePad;
        m->m_dataSize = 4;
    }
    const uint8_t maskId[4] = { 0xFF, 0xFF, 0xFF, 0xFF }, rx[4] = { 0, 0, 0x07, 0xE8 }, tx[4] = { 0, 0, 0x07, 0xE0 };
    memcpy(mask.m_data, maskId, 4);
    memcpy(pattern.m_data, rx, 4);
    memcpy(flow.m_data, tx, 4);
    unsigned long filterId = 0;
    if (pt->PassThruStartMsgFilter(jc->chanID, PassThru::FlowControlFilter, &mask, &pattern, &flow, &filterId) != PassThru::NoError)
    {
        qWarning().noquote() << "Could not set the CAN filter: " + pt->lastErrorString();
        p_devComm->close();
        return false;
    }
    pt->PassThruIoctl(jc->chanID, PassThru::CLEAR_RX_BUFFER, nullptr, nullptr);
    jc->tx_msg.setProtocolId(Protocol::ISO15765);
    jc->rx_msg.setProtocolId(Protocol::ISO15765);
    online = true;
    warnedRead = warnedWrite = false;
    qInfo().noquote() << "CAN channel open (ISO 15765, 500 kbit/s, ECU 7E0/7E8).";
    return true;
}

bool evoXcan::disconnect_()
{
    stopLog();
    online = false;
    return DMA_proto::disconnect_();
}

bool evoXcan::transact(const std::vector<uint8_t> &req, uint8_t sid, QByteArray *payload, int timeoutMs)
{
    if (!online || !jc)
        return false;
    PassThru *pt = jc->j2534;
    Message tx(Protocol::ISO15765);
    tx.m_txFlags = Message::OutISO15765FramePad;
    tx.m_dataSize = req.size();
    memcpy(tx.m_data, req.data(), req.size());
    static thread_local Message rx;
    // Transmit echoes and first-frame indications are not replies.
    const ulong skip = ulong(Message::InTxMsgType) | ulong(Message::InStartOfMessage) | ulong(Message::InTxIndication);
    for (int attempt = 0; attempt < 3; attempt++)
    {
        unsigned long n = 1;
        if (pt->PassThruWriteMsgs(jc->chanID, &tx, &n, 200) != PassThru::NoError)
            continue;
        QElapsedTimer t;
        t.start();
        while (t.elapsed() < timeoutMs)
        {
            unsigned long m = 1;
            const PassThru::Status s = pt->PassThruReadMsgs(jc->chanID, &rx, &m, 20);
            if (s != PassThru::NoError || m == 0)
            {
                if (s == PassThru::Timeout || s == PassThru::BufferEmpty || s == PassThru::NoError)
                    continue;
                return false;                                   // adapter gone
            }
            if (rx.m_rxStatus & skip)
                continue;
            uint8_t nrc = 0;
            switch (evox::classify(reinterpret_cast<const uint8_t *>(rx.m_data), rx.m_dataSize, sid, &nrc))
            {
            case evox::Reply::Positive:
                if (payload)
                    *payload = QByteArray(rx.m_data + 5, int(rx.m_dataSize) - 5);
                return true;
            case evox::Reply::Pending:
                t.restart();
                break;
            case evox::Reply::Negative:
                if (sid == 0x23 && !warnedRead)
                {
                    warnedRead = true;
                    qWarning().noquote() << QString("The ECU refused a memory read (Mode 23): %1.").arg(evox::nrcText(nrc));
                }
                if (sid == 0x3D && !warnedWrite)
                {
                    warnedWrite = true;
                    qWarning().noquote() << QString("The ECU refused a RAM write (Mode 3D): %1. Live map editing needs a live-tune ROM such as TephraX.").arg(evox::nrcText(nrc));
                }
                return false;
            case evox::Reply::Other:
                break;
            }
        }
    }
    return false;
}

QByteArray evoXcan::indirectDMAread(quint32, int)
{
    return QByteArray();
}

QByteArray evoXcan::directDMAread(quint32 addr, int len)
{
    QByteArray out;
    while (out.size() < len)
    {
        const int n = qMin(evox::maxChunk, len - out.size());
        QByteArray part;
        if (!transact(evox::readRequest(addr + quint32(out.size()), n), 0x23, &part, 500) || part.size() < n)
            return QByteArray();
        out.append(part.left(n));
    }
    return out;
}

void evoXcan::directDMAwrite(quint32 addr, char *buf, int lenght)
{
    int done = 0;
    while (done < lenght)
    {
        const int n = qMin(evox::maxChunk, lenght - done);
        if (!transact(evox::writeRequest(addr + quint32(done), reinterpret_cast<const uint8_t *>(buf + done), n), 0x3D, nullptr, 800))
            return;
        done += n;
    }
}

void evoXcan::setLogRate(int freqRate)
{
    if (freqRate > 0)
        pollMs = qMax(5, 1000 / freqRate);
}

void evoXcan::RAMreset(quint32 var1, quint16 var2)
{
    char b[2] = { char(var2 >> 8), char(var2 & 0xFF) };
    directDMAwrite(var1, b, 2);
}

void evoXcan::updateRAM(offsetMemory memory)
{
    directDMAwrite(quint32(memory.addr), memory.data(), memory.size());
}

void evoXcan::startLog(ramMUT *_ramMut)
{
    DMA_proto::startLog(_ramMut);
    startLog();
}

void evoXcan::startLog()
{
    if (!pollTimer)
    {
        pollTimer = new QTimer(this);
        pollTimer->setSingleShot(true);
        connect(pollTimer, &QTimer::timeout, this, &evoXcan::poll);
    }
    pollTimer->start(pollMs);
}

void evoXcan::stopLog()
{
    if (pollTimer)
        pollTimer->stop();
}

void evoXcan::poll()
{
    if (online && ramMut && ramMut->byteSize > 0)
    {
        const offsetMemory a = directDMAread(ramMut->addr, ramMut->byteSize);
        if (a.size() == ramMut->byteSize)
        {
            offsetMemory m = a;
            for (int i = 0; i < ramMut->size(); i++)
                ramMut->scaledValue[i] = m.toFloatOffset(&(*ramMut)[i].scaling, ramMut->at(i).offset);
            emit logReady(ramMut->scaledValue);
        }
    }
    if (online)
        pollTimer->start(pollMs);
}
