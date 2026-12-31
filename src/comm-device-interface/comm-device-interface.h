#ifndef COMM_DEVICE_INTERFACE_H
#define COMM_DEVICE_INTERFACE_H

#include <QThread>
#include <QDebug>

#include "src/types.h"

class comm_device_interface : public QObject
{
    Q_OBJECT
public:
    QString dllName;
    QString DeviceUniqueID;
    QString DeviceDesc;
    char* p_in_buff;
    char* p_out_buff;

    Protocol protocol;
    ConnectFlag ConnectFlag;
    unsigned int  baudRate = 0;

    unsigned long _readTimeout = 2000;
    unsigned long writeTimeout = 2000;

    // false when the last read() did not get every byte it asked for (the rest is zero padding):
    // callers must not use that data.
    bool lastReadOk = true;

    explicit comm_device_interface(QObject *parent, QString dllName = nullptr, QString DeviceDesc = "", QString DeviceUniqueID = "");
    virtual ~comm_device_interface();

    virtual bool open() = 0;
    virtual bool close() = 0;
    virtual bool info() = 0;

    virtual bool five_baud_init() = 0;

    virtual bool setProgLine() = 0;

//public slots:
    virtual QByteArray read(uint readTimeout = 0) = 0;
    virtual void write(int lenght ) = 0;

    bool connect(Protocol protocol);
    void setBaudRate(uint BaudRate);

    uint getBaudRate();

    virtual bool ISO9141() = 0;
    virtual bool ISO15765() = 0;
    virtual bool ISO14230() = 0;

//private slots:

private:

//signals:
    //void readyInterface(bool);
    //void readyRead(QByteArray);

    //void Log(QString);
};

typedef comm_device_interface* p_comm_device_interface;

Q_DECLARE_METATYPE( comm_device_interface* )

#endif // COMM_DEVICE_INTERFACE_H
