#include <QApplication>
#include <QObject>
#include <QElapsedTimer>
// #include <QQmlApplicationEngine>
// #include <QQuickView>

// #include "deviceNativeFilter.h"
#include "mainwindow.h"

#include "src/commDevicesController.h"
#include "src/wideband/WB_Obj.h"
#include "widgets/ecuManagerWidget.h"
#include "widgets/mapManager/mapmanager.h"

QElapsedTimer t;

Q_DECLARE_METATYPE( QVector<float> )

int main(int argc, char *argv[])
{
    QApplication app(argc, argv);

    app.setApplicationDisplayName(QString("livemap by eulle@ya.ru ver %1").arg(GIT_VERSION));
    qDebug() << QString("Version: %1").arg(GIT_VERSION);
    //========================================================================================

    QThread::currentThread()->setPriority(QThread::TimeCriticalPriority);


   // //    QQmlApplicationEngine engine;

   // // engine.load(QUrl(QStringLiteral("../src/widgets/mapWidget/fff.qml")));
   // //    engine.load(QUrl(QStringLiteral("../src/widgets/mapWidget/rrr.qml")));

//     QQuickView view;
//     view.connect(view.engine(), &QQmlEngine::quit, &app, &QCoreApplication::quit);
//     view.setSource(QUrl(QStringLiteral("qrc:/fff.qml")));
// view.show();



    //    if (engine.rootObjects().isEmpty())
    //        return -1;

    qDebug() << "=========== main:: ================ QThread:" << QThread::currentThread();

    //========================================================================================
    ecu *ECU = new ecu();

    MainWindow mainWindow(nullptr, ECU);

    commDevicesController commDevCtrl(ECU);
    ecuManagerWidget *_ecuManager = new ecuManagerWidget(&mainWindow, ECU, &commDevCtrl);
    // _ecuManager->fillECU_Models(ECU->getAvailModels());

    mainWindow.setECUmanager(_ecuManager);
    // ECU->test();   // debug hook: loads 90550001 with dummy table data at startup; masks the real ECU connection
    //========================================================================================
    gaugeWidget wbWgt{"           = Wideband2 =           ", 4, &mainWindow};
    WB *wb = new WB;
    QObject::connect(&commDevCtrl, &commDevicesController::tactrixArrived,       _ecuManager, &ecuManagerWidget::addTactrix);
    QObject::connect(&commDevCtrl, &commDevicesController::tactrixRemoved,       _ecuManager, &ecuManagerWidget::removeTactrix);

    QObject::connect(_ecuManager, &ecuManagerWidget::wbSelected,       wb, &WB::setWBDev);
    QObject::connect(_ecuManager, &ecuManagerWidget::WB_ProtoSelected, wb, &WB::setWBproto);
    QObject::connect(_ecuManager, &ecuManagerWidget::wbStart,          wb, &WB::start);

    QObject::connect(wb, &WB::lambdaValue,                         &wbWgt, &gaugeWidget::display);

    // ECU wideband: the controller's analog output is wired to the ECU's rear O2 input and read over DMA,
    // so no USB wideband is needed. Enabled from the gauge's right-click menu.
    qRegisterMetaType<QVector<float>>("QVector<float>");
    QObject::connect(ECU,    &ecu::logReady,                 &wbWgt, &gaugeWidget::onEcuLog,      Qt::QueuedConnection);
    QObject::connect(ECU,    &ecu::ecuConnected,             &wbWgt, &gaugeWidget::ecuConnected,  Qt::QueuedConnection);
    QObject::connect(&wbWgt, &gaugeWidget::ecuWidebandNeedsLog, ECU, &ecu::startLog,              Qt::QueuedConnection);
    QObject::connect(&wbWgt, &gaugeWidget::ecuWidebandChanged,  _ecuManager,
                     [_ecuManager](bool active) { _ecuManager->setUsbWidebandEnabled(!active); });

    //========================================================================================

    mainWindow.setWBGUAGE(&wbWgt);

    mainWindow.show();
    return app.exec();
}
