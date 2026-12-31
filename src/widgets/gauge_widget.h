#ifndef GAUGE_WIDGET_H
#define GAUGE_WIDGET_H

#include "qtoolbar.h"
#include <QObject>
#include <QWidget>
#include <QGridLayout>
#include <QLabel>
#include <QLCDNumber>
#include <QMenu>
#include <QContextMenuEvent>
#include <QActionGroup>
#include <QVector>
#include <QString>

#include <src/ecu/ecu-definition.h>

class gaugeWidget:public QToolBar
{
    Q_OBJECT
public:
    // uint offset;
    // Scaling *scaling;
    gaugeWidget(QString name, uint DigitNum = 4, QWidget* parent = nullptr);
    ~gaugeWidget();

protected:
    virtual void contextMenuEvent(QContextMenuEvent* pe);

public slots:
    void display(QString in);               // value from a USB wideband (ignored while the ECU wideband is in use)
    void onEcuLog(QVector<float> values);   // live values read from the ECU over DMA
    void ecuConnected(bool state);

signals:
    void ecuWidebandChanged(bool active);   // true = the gauge reads the ECU's rear O2 input
    void ecuWidebandNeedsLog();             // ask the ECU side to start streaming live values

private:
    QLCDNumber *lcd;
    QGridLayout *lay;
    QLabel *lab;

    QMenu* m_pmnu;
    QWidget a;

    // ECU wideband: the wideband controller's analog output is wired to the ECU's rear O2 input
    QString baseName;
    bool ecuEnabled = false;      // user ticked "Use ECU wideband"
    bool ecuLinked = false;       // ECU connected over DMA
    double afrAt0V = 10.0;        // AFR at 0 V of the controller's analog output
    double afrAt5V = 20.0;        // AFR at 5 V
    int o2Index = 6;              // ram_mut number of "O2Sensor2" (volts) in the definition file
    QAction *ecuAct = nullptr;
    QActionGroup *presetGroup = nullptr;
    bool ecuActive() const { return ecuEnabled && ecuLinked; }
    void applyEcuState();
    void loadSettings();
    void saveSettings();

private slots:
    void setProto(QAction* pAction);
    void presetTriggered(QAction* pAction);

};

#endif // GAUGE_WIDGET_H
