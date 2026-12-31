#include <QApplication>
#include <QObject>
#include <QElapsedTimer>
#include <QGuiApplication>
#include <QStyleFactory>
#include <QPalette>
#include <QPainter>
#include <QPixmap>
#include <QIcon>
#include <QPolygonF>
// #include <QQmlApplicationEngine>
// #include <QQuickView>

// #include "deviceNativeFilter.h"
#include "mainwindow.h"

#include "src/commDevicesController.h"
#include "src/wideband/WB_Obj.h"
#include "widgets/ecuManagerWidget.h"
#include "widgets/mapManager/mapmanager.h"

QElapsedTimer t;

// App icon, drawn in code so it is sharp at every size and on HiDPI screens:
// a fuel-map grid, the engine's path through it (amber) and the current cell (teal).
static QIcon makeAppIcon()
{
    const QColor amber(245, 165, 36), teal(79, 209, 197), slate(28, 34, 43);
    QIcon icon;
    for (int s : {16, 24, 32, 48, 64, 128, 256})
    {
        QPixmap pm(s, s);
        pm.fill(Qt::transparent);
        QPainter p(&pm);
        p.setRenderHint(QPainter::Antialiasing);
        p.scale(s / 64.0, s / 64.0);
        if (s <= 16)
        {
            p.setPen(Qt::NoPen);
            p.setBrush(amber);
            p.drawRoundedRect(QRectF(4, 4, 56, 56), 14, 14);
            p.setPen(QPen(QColor(14, 17, 22), 8, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
            p.setBrush(Qt::NoBrush);
            p.drawPolyline(QPolygonF() << QPointF(12, 46) << QPointF(34, 30) << QPointF(52, 16));
        }
        else
        {
            p.setPen(QPen(amber, 3));
            p.setBrush(slate);
            p.drawRoundedRect(QRectF(4, 4, 56, 56), 14, 14);
            QColor cell = amber;
            cell.setAlphaF(0.35);
            p.setPen(Qt::NoPen);
            p.setBrush(cell);
            const QPointF cells[] = { {14, 36}, {24, 36}, {34, 26}, {24, 26}, {44, 16}, {34, 16} };
            for (const QPointF &c : cells)
                p.drawRoundedRect(QRectF(c, QSizeF(8, 8)), 1.5, 1.5);
            p.setPen(QPen(amber, 4, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
            p.setBrush(Qt::NoBrush);
            p.drawPolyline(QPolygonF() << QPointF(12, 46) << QPointF(24, 38) << QPointF(34, 30) << QPointF(52, 16));
            p.setPen(Qt::NoPen);
            p.setBrush(teal);
            p.drawEllipse(QPointF(34, 30), 5, 5);
        }
        p.end();
        icon.addPixmap(pm);
    }
    return icon;
}

static void applyDarkTheme(QApplication &app)
{
    app.setStyle(QStyleFactory::create("Fusion"));
    QPalette p;
    const QColor window(21, 26, 33), base(14, 17, 22), panel(28, 34, 43), text(230, 233, 238), dim(110, 118, 130);
    p.setColor(QPalette::Window, window);
    p.setColor(QPalette::WindowText, text);
    p.setColor(QPalette::Base, base);
    p.setColor(QPalette::AlternateBase, panel);
    p.setColor(QPalette::ToolTipBase, panel);
    p.setColor(QPalette::ToolTipText, text);
    p.setColor(QPalette::Text, text);
    p.setColor(QPalette::Button, panel);
    p.setColor(QPalette::ButtonText, text);
    p.setColor(QPalette::BrightText, QColor(255, 130, 130));
    p.setColor(QPalette::Link, QColor(245, 165, 36));
    p.setColor(QPalette::Highlight, QColor(245, 165, 36));
    p.setColor(QPalette::HighlightedText, base);
    p.setColor(QPalette::Disabled, QPalette::Text, dim);
    p.setColor(QPalette::Disabled, QPalette::ButtonText, dim);
    p.setColor(QPalette::Disabled, QPalette::WindowText, dim);
    app.setPalette(p);
    app.setStyleSheet(R"(
QWidget { font-size: 10pt; }
QMainWindow, QDialog { background: #0E1116; }

QToolBar { background: #151A21; border: none; border-bottom: 1px solid #262D38; spacing: 6px; padding: 4px 8px; }
QToolButton { color: #E6E9EE; border: 1px solid transparent; border-radius: 8px; padding: 4px 10px; }
QToolButton:hover { background: #1C222B; border-color: #2F3846; }
QToolButton:disabled { color: #6E7682; }
QToolButton#connectButton { background: #22543D; border: 1px solid #2F855A; color: #E6FFFA; font-weight: 600; }
QToolButton#connectButton:hover { background: #276749; }
QToolButton#connectButton:disabled { background: #1C222B; border-color: #262D38; color: #6E7682; }

QTabWidget::pane { border: none; }
QTabBar::tab { padding: 8px 18px; background: #151A21; color: #9AA4B2; border: none; border-bottom: 2px solid transparent; }
QTabBar::tab:selected { color: #E6E9EE; border-bottom: 2px solid #F5A524; }
QTabBar::tab:hover { color: #E6E9EE; }

QGroupBox { background: #151A21; border: 1px solid #262D38; border-radius: 10px; margin-top: 16px; padding: 12px 10px 10px 10px; }
QGroupBox::title { subcontrol-origin: margin; left: 12px; padding: 0 4px; color: #9AA4B2; font-weight: 600; }
QGroupBox[flat="true"] { background: transparent; border: none; margin-top: 0; padding: 0; }

QComboBox, QLineEdit, QSpinBox, QDoubleSpinBox { background: #1C222B; color: #E6E9EE; border: 1px solid #2F3846; border-radius: 6px; padding: 4px 8px; min-height: 22px; }
QComboBox:hover, QLineEdit:focus, QSpinBox:focus { border-color: #F5A524; }
QComboBox QAbstractItemView { background: #1C222B; color: #E6E9EE; border: 1px solid #2F3846; selection-background-color: #3A2A10; selection-color: #F5A524; }

QPushButton { background: #1C222B; color: #E6E9EE; border: 1px solid #2F3846; border-radius: 8px; padding: 6px 14px; }
QPushButton:hover { border-color: #F5A524; }
QPushButton:pressed { background: #262D38; }
QPushButton:disabled { color: #6E7682; border-color: #262D38; }

QTreeWidget, QListWidget, QTableView { background: #0E1116; color: #E6E9EE; border: 1px solid #262D38; border-radius: 8px; }
QTreeWidget::item, QListWidget::item { padding: 3px 2px; }
QTreeWidget::item:selected, QListWidget::item:selected { background: #3A2A10; color: #F5A524; }
QHeaderView::section { background: #151A21; color: #9AA4B2; border: none; padding: 4px 6px; }
QTableCornerButton::section { background: #151A21; border: none; }

QLabel#helpCard { background: #1A1F27; border: 1px solid #262D38; border-radius: 8px; padding: 10px; color: #C3CAD4; }

QScrollBar:vertical { background: transparent; width: 10px; margin: 2px; }
QScrollBar::handle:vertical { background: #2F3846; border-radius: 4px; min-height: 28px; }
QScrollBar:horizontal { background: transparent; height: 10px; margin: 2px; }
QScrollBar::handle:horizontal { background: #2F3846; border-radius: 4px; min-width: 28px; }
QScrollBar::handle:hover { background: #4A5568; }
QScrollBar::add-line, QScrollBar::sub-line { width: 0; height: 0; }
QScrollBar::add-page, QScrollBar::sub-page { background: none; }

QStatusBar { background: #151A21; color: #9AA4B2; border-top: 1px solid #262D38; }
QToolTip { color: #E6E9EE; background: #1C222B; border: 1px solid #2F3846; }
)");
}

Q_DECLARE_METATYPE( QVector<float> )

int main(int argc, char *argv[])
{
    // HiDPI: scale the whole UI by the monitor's scale factor (125 %, 150 %, ...) and keep icons sharp.
    QCoreApplication::setAttribute(Qt::AA_EnableHighDpiScaling);
    QCoreApplication::setAttribute(Qt::AA_UseHighDpiPixmaps);
    QGuiApplication::setHighDpiScaleFactorRoundingPolicy(Qt::HighDpiScaleFactorRoundingPolicy::PassThrough);

    QApplication app(argc, argv);
    applyDarkTheme(app);
    app.setWindowIcon(makeAppIcon());

    app.setApplicationDisplayName(QString("Evo Live Map  -  livemap by eulle@ya.ru ver %1").arg(GIT_VERSION));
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
    mainWindow.setSetupWidget(_ecuManager->setupWidget());
    _ecuManager->setupWidget()->reRegisterNotifications();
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

    mainWindow.resize(1400, 860);
    mainWindow.show();
    return app.exec();
}
