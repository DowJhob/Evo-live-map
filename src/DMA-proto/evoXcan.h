#ifndef EVOXCAN_H
#define EVOXCAN_H

// Evo X / Ralliart ECU over CAN (ISO 15765, 500 kbit/s) through a J2534 adapter such as the OpenPort 2.0.
//   reads:  Mode 0x23 ReadMemoryByAddress  (the ROM must have Mode23 enabled, e.g. the Mode23 edit or RAX)
//   writes: Mode 0x3D WriteMemoryByAddress (needs a live-tune ROM, e.g. TephraX)
// The live block <live name="RAM_MUT"> is read as one plain block of RAM (no pointer table on the Evo X).

#include <QObject>
#include <QTimer>

#include "DMA-proto.h"
#include "src/comm-device-interface/j2534-comm.h"

class evoXcan : public DMA_proto
{
    Q_OBJECT
public:
    explicit evoXcan(comm_device_interface *p_devComm);
    ~evoXcan();

    bool connect_() override;
    bool disconnect_() override;

    QByteArray indirectDMAread(quint32 addr, int lenght) override;   // not available on the Evo X: empty
    QByteArray directDMAread(quint32 addr, int len) override;
    void setLogRate(int freqRate) override;
    void RAMreset(quint32 var1, quint16 var2) override;
    void updateRAM(offsetMemory memory) override;

public slots:
    void directDMAwrite(quint32 addr, char *buf, int lenght) override;
    void startLog(ramMUT *_ramMut) override;
    void startLog() override;
    void stopLog() override;

private:
    j2534_comm *jc = nullptr;
    bool online = false;
    QTimer *pollTimer = nullptr;
    int pollMs = 20;
    bool warnedRead = false;
    bool warnedWrite = false;

    // Sends one request and waits for its reply; returns the reply payload after the service byte.
    bool transact(const std::vector<uint8_t> &req, uint8_t sid, QByteArray *payload, int timeoutMs);
    void poll();
};

#endif // EVOXCAN_H
