#ifndef WIDEBAND_H
#define WIDEBAND_H

// Wideband controller input for the logger and the AFR readout, on its own thread.
//   serial: AEM (9600), Innovate MTS (19200) or PLX iMFD (19200) on a COM port
//   op20:   Innovate MTS on the OpenPort 2.0's 2.5 mm jack (receive-only, 19200)
// Readings come out as AFR (the controller's own scale) and lambda.

#include <QObject>
#include <QThread>
#include <QTimer>
#include <QPointer>
#include <QJsonArray>
#include <memory>

#include "wbparsers.h"

class QSerialPort;
#include "src/comm-device-interface/op20.h"

class WidebandReader : public QObject
{
    Q_OBJECT
public:
    WidebandReader();
    ~WidebandReader();

    static QJsonArray serialPorts();     // [{ port, label }]

public slots:
    void startSerial(const QString &port, const QString &proto);   // proto: aem | innovate | plx
    void startOp20(OP20 *dev);                                     // Innovate MTS over the OpenPort 2.0 jack
    void stop();

signals:
    void reading(double afr, double lambda, int status, const QString &text);
    void state(const QString &state, const QString &text);        // running | nodata | error | stopped

private:
    QThread th;
    QSerialPort *port = nullptr;
    QPointer<OP20> op20;
    unsigned long op20Chan = 0;
    QTimer *op20Poll = nullptr;
    void pollOp20();
    std::unique_ptr<WbParser> parser;
    QTimer *watch = nullptr;
    qint64 lastData = 0;
    bool noData = false;
    QString what;                        // "COM5 (AEM)" for messages
    void feed(const QByteArray &a);
    void armWatchdog();
};

#endif // WIDEBAND_H
