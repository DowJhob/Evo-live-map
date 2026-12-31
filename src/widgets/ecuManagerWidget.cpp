#include "ecuManagerWidget.h"

ecuManagerWidget::ecuManagerWidget(MainWindow *parent, ecu *ECU, commDevicesController *commDevCtrl) : QToolBar(parent), ECU(ECU)
{
    //    ECU->test();

    //=============================================================================
    a_start_action = addAction( QIcon( ":ico/connect.png" ), "Connect ECU", this, &ecuManagerWidget::start_stop_Action);
    a_start_action->setToolTip("Click to connect to / disconnect from the ECU (the wideband has its own Start button)");
    a_start_action->setDisabled(true);
    if (QWidget *b = widgetForAction(a_start_action))
        b->setObjectName("connectButton");
    addSeparator();
    a_ramReset = addAction(QIcon( ":ico/Memory-Freer-icon.png" ), "RAM refresh", ECU, &ecu::RAMreset);
    a_ramReset->setDisabled(true);

    addSeparator();

    // The adapter / ECU / wideband settings are shown on the Connect & Setup tab (MainWindow::setSetupWidget).

    // cpW._ecuModelManager.ecu_thread = ECU->readThread;

    addSeparator();

    // addWidget(&wbWgt);

    setSizePolicy(QSizePolicy::Minimum, QSizePolicy::Preferred);
    setIconSize(QSize(28, 28));
    setMovable(false);
    setWindowTitle("ECU");
    setToolButtonStyle(Qt::ToolButtonTextUnderIcon);   // show the action names under the icons

    commDevsMngrWgt.deviceLostState();

    connect(this, &ecuManagerWidget::deviceEventLog, parent, &MainWindow::deviceEventLog);

    // connect(this, &ecuManagerWidget::ECU_deviceHasLeft, commDevCtrl, &commDevicesController::ECU_DeviceHasLeft);
    connect(&commDevsMngrWgt, &commDevicesWidget::ECU_deviceHasLeft, ECU, &ecu::ECU_DeviceHasLeft);
    connect(&commDevsMngrWgt, &commDevicesWidget::ECU_deviceSelected, commDevCtrl, &commDevicesController::setSelectedECUcommDevice);
    connect(&commDevsMngrWgt, &commDevicesWidget::ECU_SetBaudRate, commDevCtrl, &commDevicesController::ECU_SetBaudRate);

    connect(&commDevsMngrWgt, &commDevicesWidget::ECU_deviceSelected, this, &ecuManagerWidget::deviceSelected);

    // ================================================================================================
    connect(ECU, &ecu::sigAvailECU_Protos, this, &ecuManagerWidget::fillAvailECU_Protos);
    connect(&commDevsMngrWgt, &commDevicesWidget::ECU_ModelSelected, ECU, &ecu::setECUmodelType);
    connect(&commDevsMngrWgt, &commDevicesWidget::ECU_ProtoSelected, ECU, &ecu::setDMAproto);

    connect(&commDevsMngrWgt, &commDevicesWidget::logRateChanged, ECU, &ecu::setLogRate);

    connect(this, &ecuManagerWidget::ecuConnect,          ECU, &ecu::connectDMA, Qt::QueuedConnection);
    connect(ECU, &ecu::ecuConnected, this, &ecuManagerWidget::ECUconnected, Qt::QueuedConnection);

    // connect(&commDevsMngrWgt, &commDevicesWidget::logReady, &wbWgt, &gaugeWidget::display);

    // Заполняем после подключения, тогда при добавлении буду сигналы
    fillECU_Models(ECU->getAvailModels());
    commDevsMngrWgt.getPresentCommDevices();

    commDevsMngrWgt.fillWB_Serial();
    commDevsMngrWgt.fillWB_Proto();
}

ecuManagerWidget::~ecuManagerWidget()
{
    qDebug() << "~ecuManager";
}

void ecuManagerWidget::ECUconnected(bool state)
{
    //qDebug() << "=========== ecuManager::interfaceLock ================ state:" << state;
    //    cpW.setEnabledECUcomm(!state);
    a_ramReset->setDisabled(!state);
    if(state)
    {
        a_start_action->setText("Disconnect ECU");
        commDevsMngrWgt.connectedState();
    }
    else
    {
        a_start_action->setText("Connect ECU");
        commDevsMngrWgt.devicePresentState();
    }
}

void ecuManagerWidget::deviceSelected(device devComm)
{
    if(devComm.type != deviceType::undef)
    {
        commDevsMngrWgt.devicePresentState();
        a_start_action->setDisabled(false);
    }
    else
    {
        commDevsMngrWgt.deviceLostState();
        a_start_action->setDisabled(true);
    }

    emit deviceEventLog(devComm.DeviceDesc + " / " + devComm.DeviceUniqueID, 0);
}

void ecuManagerWidget::start_stop_Action()
{
    if (a_start_action->text() == "Connect ECU")
    {
        emit ecuConnect(true);
    }
    else
    {
        emit ecuConnect(false);
    }
}

void ecuManagerWidget::fillECU_Models(QMap<ecuModelType, QString> *availECUmodels)
{
    qDebug() << Q_FUNC_INFO << availECUmodels;
    commDevsMngrWgt.fillECU_Models(availECUmodels);
}

void ecuManagerWidget::fillAvailECU_Protos(QMap<DMA_ProtoType, QString> *availProtos)
{
    qDebug() << Q_FUNC_INFO << availProtos;
    commDevsMngrWgt.fillAvailProtos(availProtos);
}
