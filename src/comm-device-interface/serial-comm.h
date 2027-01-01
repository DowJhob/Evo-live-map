#ifndef SERIAL_COMM_H
#define SERIAL_COMM_H

#include <QDebug>
#include <QSerialPort>
#include <QSerialPortInfo>
#include <QElapsedTimer>
#include "src/libs/ftdi.h"
#include "comm-device-interface.h"

//#include "pollhelper.h"

class serial_comm: public comm_device_interface
{
    Q_OBJECT
public:
    serial_comm(QObject *parent, QString portName);
    virtual ~serial_comm();
    bool open();
    bool close();
    bool info();
    bool five_baud_init();
    bool setProgLine();
    QByteArray read(uint lenght);
    void write( int lenght );

private:
    QSerialPort _s_port;
    //ftdi *_ftdi;

    char in_buf[4096];
    char out_buf[4096];
    void low_baud_sender(uint baudRate, byte value);
    int readBlocking(char *dst, int len, int timeoutMs);   // waits for data; returns bytes actually read
    static int ioTimeoutMs(int len) { return 500 + 6 * len; } // the jcsbanks ECU handler streams far slower than line rate
    int echoMode = -1;          // -1 unknown, 0 adapter does not echo (OpenPort 1.3), 1 adapter echoes
    QByteArray pending;         // reply bytes that arrived while we were checking for echo

    bool ISO9141();
    bool ISO15765();
    bool ISO14230();

    void getDevList();

};

#endif // SERIAL_COMM_H
