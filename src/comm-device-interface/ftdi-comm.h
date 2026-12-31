#ifndef FTDI_COMM_H
#define FTDI_COMM_H

#include <QDebug>
#include <QTimer>
#include <QElapsedTimer>
#include "src/libs/ftdi.h"
#include "comm-device-interface.h"

//#include "pollhelper.h"

class FTDI_comm: public comm_device_interface
{
    Q_OBJECT
public:
    FTDI_comm(QObject *parent, QString dllName = nullptr, QString DeviceDesc = "", QString DeviceUniqueID = "");
    virtual ~FTDI_comm();
    bool open();
    bool close();
    bool info();
    bool five_baud_init();
    bool setProgLine();
    QByteArray read(uint lenght);
    void write( int lenght );

private:
    ftdi *_ftdi;

    char in_buf[4096];
    char out_buf[4096];
    void low_baud_sender(uint baudRate, byte value);
    int readBlocking(char *dst, int len, int timeoutMs);   // waits for data; returns bytes actually read
    static int ioTimeoutMs(int len) { return 500 + 6 * len; } // the jcsbanks ECU handler streams far slower than line rate
    int echoMode = -1;          // -1 unknown, 0 adapter does not echo, 1 adapter echoes
    QByteArray pending;         // reply bytes that arrived while we were checking for echo

    bool ISO9141();
    bool ISO15765();
    bool ISO14230();

    void getDevList();

};

#endif // FTDI_COMM_H
