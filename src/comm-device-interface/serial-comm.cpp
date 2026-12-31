#include "serial-comm.h"
#include <QCoreApplication>
#include <QRegularExpression>

serial_comm::serial_comm(QObject *parent, QString portName) :  comm_device_interface(parent)
{
    _s_port.setPortName(portName);
    //_ftdi = new ftdi(QCoreApplication::applicationDirPath() + "\\ftd2xx.dll");
    p_in_buff = in_buf;
    p_out_buff = out_buf;
    //qDebug() << "OP13" << DeviceUniqueID;
    //info();
}

serial_comm::~serial_comm()
{
    //delete _ftdi;
}

bool serial_comm::info()
{
    QSerialPortInfo info{_s_port.portName()};



    QString _info = "SerialNumber: " + info.serialNumber() +
            "  Description: " + info.description();
    qDebug() << "info: " << _info;
    //emit Log(info);

    return true;
}

bool serial_comm::open()
{
    this->protocol = protocol;
    //this->baudRate = baudRate;

    p_in_buff = in_buf;
    p_out_buff = out_buf;

    // The startup device list passes the Windows friendly name ("OpenPort 1.3 ... (COM3)");
    // QSerialPort needs only "COM3".
    {
        QRegularExpressionMatchIterator it = QRegularExpression("COM\\d+").globalMatch(_s_port.portName());
        QString com;
        while (it.hasNext())
            com = it.next().captured(0);
        if (!com.isEmpty() && com != _s_port.portName())
            _s_port.setPortName(com);
    }

    _s_port.setBaudRate(baudRate, QSerialPort::AllDirections);
    _s_port.setDataBits(QSerialPort::Data8);
    _s_port.setParity(QSerialPort::NoParity);
    _s_port.setStopBits(QSerialPort::OneStop);
    _s_port.setFlowControl(QSerialPort::NoFlowControl);

    if ( _s_port.open(QIODevice::ReadWrite))
    {
        _s_port.clear();
        qDebug() << "serial_comm Openened";
        //emit Log(" FT_Open status " + QString::number(s));
        return true;
    }
    //emit Log(" FT_Open failed status " + QString::number(s));
    //qDebug() << " FT_Open failed" << s << QString::fromLatin1( _ftdi->getLastError());
    qDebug() << "serial_comm open failed:" << _s_port.portName() << _s_port.errorString();
    return false;
}

bool serial_comm::close()
{
    _s_port.close();
    //qDebug() << "OP13::close" << s;
    return true;
}

bool serial_comm::five_baud_init()
{
    qDebug() << "Five baud init";
    _s_port.clear();
    low_baud_sender(5, 0x00);                                 //5 baud, 0x00 ecu addr, 0x05 TCU?
    _s_port.clear(QSerialPort::Input);                        // drop bytes produced by the break toggling itself

    // MUT init reply is 3 bytes: 0x55 sync + 2 key bytes (Evo: 55 EF 85).
    // A leading 0x00 can be left over from the break signal; skip it if present.
    int got = readBlocking(in_buf, 3, 2500);
    if (got >= 1 && (uchar)in_buf[0] == 0x00)
    {
        memmove(in_buf, in_buf + 1, got - 1);
        got--;
        got += readBlocking(in_buf + got, 3 - got, 500);
    }
    QByteArray a( in_buf, got );

    QString aa = a.toHex(':');

    qDebug() << "FT_five_baud_ response size" << a.size() << "response" << aa;
    //emit Log("FT_five_baud_ response size " + QString::number(a.size())  + " / response " + aa);

    if (a.size() < 3 || (uchar)a.at(0) != 0x55)
    {
        qDebug() << "FT five_baud failed";
        //emit Log("FT_ five_baud failed: ");
        return false;
    }



    qDebug() << "FT_five_baud_OK" << aa;
    //emit Log("FT_five_baud_OK: " + aa);
    return true;
}

bool serial_comm::setProgLine()
{
return true;
}

QByteArray serial_comm::read(uint lenght)
{
    if (lenght > sizeof(in_buf))
        lenght = sizeof(in_buf);
    int got = readBlocking(in_buf, (int)lenght, ioTimeoutMs((int)lenght));
    if (got < (int)lenght)
    {
        qDebug() << "serial_comm::read timeout: wanted" << lenght << "got" << got;
        memset(in_buf + got, 0, lenght - got);   // callers index the buffer without bounds checks
    }
    QByteArray a = QByteArray( (char*)in_buf, lenght);
    //    qDebug() << "Readed bytes " << a.toHex(':') << Reads << endl;
    return a;
}

void serial_comm::write(int lenght)
{
    if (lenght <= 0)
        return;
    if (lenght > (int)sizeof(out_buf))
        lenght = sizeof(out_buf);
    _s_port.write(p_out_buff, lenght);
    _s_port.waitForBytesWritten(writeTimeout);
    // K-line is half duplex: every byte we send comes back as echo. Consume exactly that many bytes.
    int echo = readBlocking(in_buf, lenght, ioTimeoutMs(lenght));
    if (echo < lenght)
        qDebug() << "serial_comm::write echo short: sent" << lenght << "echo" << echo;
    //qDebug() << "Echo readed bytes " << QByteArray(p_in_buff, lenght).toHex(':') << Reads << endl;
}

void serial_comm::low_baud_sender(uint baudRate, byte value)
{
    byte p;
    uint t = 1000/baudRate;

    _s_port.setBreakEnabled(true);
    Sleep(t);    //старт бит
    for (int i = 0; i <= 7; i++)
    {
        p = value; //??
        p = p & 0x01;
        if (p == 1)
        {
            _s_port.setBreakEnabled(false);  //1
            Sleep(t);
        }
        else
        {
            _s_port.setBreakEnabled(true);   //0
            Sleep(t);
        }
        value = value >> 1;
    }
    _s_port.setBreakEnabled(false);
}

bool serial_comm::ISO9141()
{
    return true;
}

bool serial_comm::ISO15765()
{
    return true;
}

bool serial_comm::ISO14230()
{
    return true;
}

int serial_comm::readBlocking(char *dst, int len, int timeoutMs)
{
    int got = 0;
    QElapsedTimer t;
    t.start();
    while (got < len)
    {
        if (_s_port.bytesAvailable() <= 0)
        {
            int left = timeoutMs - (int)t.elapsed();
            if (left <= 0 || !_s_port.waitForReadyRead(left))
                break;
        }
        qint64 n = _s_port.read(dst + got, len - got);
        if (n < 0)
            break;
        got += (int)n;
    }
    return got;
}
