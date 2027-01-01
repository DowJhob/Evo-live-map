#include "ftdi-comm.h"
#include <QCoreApplication>

FTDI_comm::FTDI_comm(QObject *parent, QString dllName, QString DeviceDesc, QString DeviceUniqueID) :  comm_device_interface(parent, dllName, DeviceDesc, DeviceUniqueID)
{
    _ftdi = new ftdi(QCoreApplication::applicationDirPath() + "\\ftd2xx.dll");
    p_in_buff = in_buf;
    p_out_buff = out_buf;
    //qDebug() << "OP13" << DeviceUniqueID;
    //info();
}

FTDI_comm::~FTDI_comm()
{
    delete _ftdi;
}

bool FTDI_comm::info()
{
    DWORD numDevs =  1;
    FT_DEVICE_LIST_INFO_NODE *devInfo;
    if (_ftdi->FT_Open(0, &_ftdi->ftHandle) == FT_OK)
    {
        //   error_out = "FT_Open OK";
        // FT_Open OK, use ftHandle to access device

        // create the device information list
        _ftdi->ftStatus = _ftdi->FT_CreateDeviceInfoList(&numDevs);
        if (_ftdi->ftStatus == FT_OK) {
            //         qDebug() << "Number of devices is" << numDevs;
        }

        // allocate storage for list based on numDevs
        devInfo = (FT_DEVICE_LIST_INFO_NODE*)malloc(sizeof(FT_DEVICE_LIST_INFO_NODE)*numDevs);
        // get the device information list
        _ftdi->ftStatus = _ftdi->FT_GetDeviceInfoList(devInfo,&numDevs);
        // qDebug() << "ftStatus: " << _ftdi->ftStatus;
        if (_ftdi->ftStatus == FT_OK)
        {
            for (uint i = 0; i < numDevs; i++) {
                QString info = //"Dev: " + QString::number( i ) +
                        "  SerialNumber: " + QString::fromLatin1( devInfo[i].SerialNumber) +
                        "  Description: " + QString::fromLatin1(devInfo[i].Description);
                // qDebug() << "info: " << info;
                //emit Log(info);
            }
        }
    }
    close();
    return true;
}

bool FTDI_comm::open()
{
    this->protocol = protocol;
    //this->baudRate = baudRate;

    p_in_buff = in_buf;
    p_out_buff = out_buf;

    ulong s;
    _ftdi->ftHandle=0;
    if ( (s = _ftdi->FT_Open(0, &_ftdi->ftHandle) == FT_OK))
    {
        //   error_out = "FT_Open OK";
        // FT_Open OK, use ftHandle to access device
        s = _ftdi->ftStatus = _ftdi->FT_ResetDevice(_ftdi->ftHandle);
        s = _ftdi->ftStatus = _ftdi->FT_Purge(_ftdi->ftHandle, FT_PURGE_RX | FT_PURGE_TX);
        s = _ftdi->ftStatus = _ftdi->FT_SetTimeouts(_ftdi->ftHandle, 2000, 2500);
        s = _ftdi->ftStatus = _ftdi->FT_SetLatencyTimer(_ftdi->ftHandle, 1);
        s = _ftdi->ftStatus = _ftdi->FT_SetBaudRate(_ftdi->ftHandle, baudRate);
        echoMode = -1;
        pending.clear();
        qDebug() << "FT_Open/configure status" << s;
        qInfo().noquote() << "Adapter opened (USB, FTDI driver)";
        //emit Log(" FT_Open status " + QString::number(s));
        return true;
    }
    //emit Log(" FT_Open failed status " + QString::number(s));
    qDebug() << "FT_Open failed" << s << QString::fromLatin1( _ftdi->getLastError());
    qWarning().noquote() << "Could not open the adapter. Check the USB cable and that no other program (EvoScan, ECUFlash) is using it.";



    return false;
}

bool FTDI_comm::close()
{
    ulong s = _ftdi->FT_Close( _ftdi->ftHandle);
    qDebug() << "OP13::close" << s;
    qInfo().noquote() << "Adapter closed";
    return true;
}

bool FTDI_comm::five_baud_init()
{
    qInfo().noquote() << "Waking up the ECU (5-baud init)...";
    _ftdi->FT_Purge(_ftdi->ftHandle, FT_PURGE_RX);
    pending.clear();
    low_baud_sender(5, 0x00);                                 //5 baud, 0x00 ecu addr, 0x05 TCU?
    _ftdi->FT_Purge(_ftdi->ftHandle, FT_PURGE_RX);            // drop bytes produced by the break toggling itself

    // MUT init reply is 3 bytes: 0x55 sync + 2 key bytes (Evo: 55 EF 85). Skip a leftover 0x00 if present.
    int got = readBlocking(in_buf, 3, 2500);
    if (got >= 1 && (uchar)in_buf[0] == 0x00)
    {
        memmove(in_buf, in_buf + 1, got - 1);
        got--;
        got += readBlocking(in_buf + got, 3 - got, 500);
    }
    QByteArray a( in_buf, got );

    QString aa = a.toHex(':');

    qDebug() << "five_baud reply size" << a.size() << "bytes:" << aa;
    //emit Log("FT_five_baud_ response size " + QString::number(a.size())  + " / response " + aa);

    if (a.size() < 3 || (uchar)a.at(0) != 0x55)
    {
        if (a.isEmpty())
            qWarning().noquote() << "The ECU did not answer the wake-up. Check the ignition is ON and the OBD cable is fully seated.";
        else                                      // bytes arrived but no 0x55 sync: the ECU talks at another speed
            qWarning().noquote() << QString("The ECU answered the wake-up, but not at %1 baud (reply %2). Its K-line speed is different (15625 or 62500).").arg(baudRate).arg(aa);
        //emit Log("FT_ five_baud failed: ");
        return false;
    }



    qInfo().noquote() << QString("ECU answered the wake-up (%1)").arg(aa);
    //emit Log("FT_five_baud_OK: " + aa);
    return true;
}

bool FTDI_comm::setProgLine()
{

    return true;
}

QByteArray FTDI_comm::read(uint lenght)
{
    const bool clipped = lenght > sizeof(in_buf);
    if (clipped)
        lenght = sizeof(in_buf);
    int got = readBlocking(in_buf, (int)lenght, ioTimeoutMs((int)lenght));
    lastReadOk = !clipped && got >= (int)lenght;
    if (got < (int)lenght)
    {
        qWarning().noquote() << QString("ECU reply timed out: expected %1 bytes, received %2").arg(lenght).arg(got);
        memset(in_buf + got, 0, lenght - got);   // callers index the buffer without bounds checks
    }
    return QByteArray( (char*)in_buf, lenght);
}

void FTDI_comm::write(int lenght)
{
    if (lenght <= 0)
        return;
    if (lenght > (int)sizeof(out_buf))
        lenght = sizeof(out_buf);

    // Responses only follow a complete command, so anything still buffered now is stale.
    pending.clear();
    _ftdi->FT_Purge(_ftdi->ftHandle, FT_PURGE_RX);

    ulong written = 0;
    _ftdi->FT_Write(_ftdi->ftHandle, p_out_buff, lenght, &written );

    if (echoMode == 0)
        return;                                   // adapter does not echo

    // Some K-line adapters echo what we send. Detect it instead of assuming it:
    // a real echo arrives quickly and matches the bytes we sent.
    char echo[sizeof(out_buf)];
    int got = readBlocking(echo, lenght, 60);
    if (got == lenght && memcmp(echo, p_out_buff, lenght) == 0)
    {
        if (echoMode < 0)
            qDebug() << "Adapter echo: yes (auto-detected)";
        echoMode = 1;
        return;
    }
    if (echoMode < 0)
    {
        echoMode = 0;
        qDebug() << "Adapter echo: no (auto-detected)";
    }
    if (got > 0)
        pending = QByteArray(echo, got);          // not an echo: keep it as reply data
}

int FTDI_comm::readBlocking(char *dst, int len, int timeoutMs)
{
    int got = 0;
    if (!pending.isEmpty() && len > 0)
    {
        got = qMin(len, pending.size());
        memcpy(dst, pending.constData(), got);
        pending.remove(0, got);
    }
    QElapsedTimer t;
    t.start();
    while (got < len)
    {
        DWORD queued = 0;
        if (_ftdi->FT_GetQueueStatus(_ftdi->ftHandle, &queued) != FT_OK)
            break;
        if (queued > 0)
        {
            DWORD want = qMin<DWORD>(queued, (DWORD)(len - got));
            DWORD n = 0;
            if (_ftdi->FT_Read(_ftdi->ftHandle, dst + got, want, &n) != FT_OK)
                break;
            got += (int)n;
            continue;
        }
        if (t.elapsed() >= timeoutMs)
            break;
        QThread::usleep(500);
    }
    return got;
}

void FTDI_comm::low_baud_sender(uint baudRate, byte value)
{
    byte p;
    uint t = 1000/baudRate;
    _ftdi->ftStatus = _ftdi->FT_SetBreakOn(_ftdi->ftHandle);
    Sleep(t);    //старт бит
    for (int i = 0; i <= 7; i++)
    {
        p = value; //??
        p = p & 0x01;
        if (p == 1)
        {
            _ftdi->ftStatus = _ftdi->FT_SetBreakOff(_ftdi->ftHandle);  //1
            Sleep(t);
        }
        else
        {
            _ftdi->ftStatus = _ftdi->FT_SetBreakOn(_ftdi->ftHandle);   //0
            Sleep(t);
        }
        value = value >> 1;
    }
    _ftdi->ftStatus = _ftdi->FT_SetBreakOff(_ftdi->ftHandle);
}

bool FTDI_comm::ISO9141()
{
    return true;
}

bool FTDI_comm::ISO15765()
{
    return true;
}

bool FTDI_comm::ISO14230()
{
    return true;
}

void FTDI_comm::getDevList()
{

    FT_DEVICE_LIST_INFO_NODE *devInfo;
    DWORD numDevs =  1;
    // create the device information list
    _ftdi->ftStatus = _ftdi->FT_CreateDeviceInfoList(&numDevs);
    //if (_ftdi->ftStatus == FT_OK) {
    //printf("Number of devices is %d\n",numDevs);
    //}

    // allocate storage for list based on numDevs
    devInfo = (FT_DEVICE_LIST_INFO_NODE*)malloc(sizeof(FT_DEVICE_LIST_INFO_NODE)*numDevs);
    // get the device information list
    _ftdi->ftStatus = _ftdi->FT_GetDeviceInfoList(devInfo,&numDevs);
    qDebug() << "ftStatus: " << _ftdi->ftStatus;



}
