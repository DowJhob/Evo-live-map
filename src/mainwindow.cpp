#include "mainwindow.h"
#include "ui_mainwindow.h"
#include <QAction>
#include <QTime>
#include <QColor>
#include <QBrush>
#include <QHBoxLayout>
#include <QVBoxLayout>
#include <QGroupBox>

QListWidget *MainWindow::systemLog = nullptr;

// Technical (debug) lines are kept in the list but hidden unless "Show technical details" is ticked.
static bool g_showTechnical = false;

void messageHandler(QtMsgType type, const QMessageLogContext &context, const QString &msg) {
    Q_UNUSED(context);
    if (MainWindow::systemLog) {
        const bool technical = (type == QtDebugMsg);
        const bool problem   = (type == QtWarningMsg || type == QtCriticalMsg || type == QtFatalMsg);
        QString line = QTime::currentTime().toString("HH:mm:ss") + "  " + (problem ? "WARNING: " : "") + msg;
        QMetaObject::invokeMethod(MainWindow::systemLog,
                                  [=]() {
                                      auto *item = new QListWidgetItem(line);
                                      if (technical)
                                          item->setForeground(QBrush(QColor(140, 150, 165)));
                                      else if (problem)
                                          item->setForeground(QBrush(QColor(255, 130, 130)));
                                      item->setData(Qt::UserRole, technical);
                                      MainWindow::systemLog->addItem(item);
                                      if (technical && !g_showTechnical)
                                          MainWindow::systemLog->setRowHidden(MainWindow::systemLog->count() - 1, true);
                                      else
                                          MainWindow::systemLog->scrollToBottom();
                                  }
                                  , Qt::QueuedConnection);
    }
}

MainWindow::MainWindow(QWidget *parent, ecu *ECU) : QMainWindow(parent), ui(new Ui::MainWindow)
{
    ui->setupUi(this);
    //=============================================================================
    ui->tabWidget->addTab(&hexEdit, "Hex editor");
    //=============================================================================
    ui->tabWidget->addTab(&_loggerManager, "Logger");
    //=============================================================================
    ui->tabWidget->addTab(&patcher, "Patcher");
    //=============================================================================
    statusBar()->showMessage("No interface", 0);


    //========================================================================================
    _mapManager = new mapManager(this, ECU);
    // this->_mapManager = _mapManager;
    ui->tabWidget->addTab(_mapManager, "Map manager");
    //=============================================================================
    //    ui->tabWidget->addTab(&an, "Ana");

    //        ui->tabWidget->addTab(&plot, "Surface");
    //        ui->tabWidget->addTab(&scat, "Surface");
    systemLog = ui->systemLog;

    // ---- Tab layout: Connect & Setup | Live Map | Logger | Patcher | Hex editor | About ----
    setupPage = new QWidget(this);
    auto *setupLay = new QHBoxLayout(setupPage);
    auto *logBox = new QGroupBox("Connection log", setupPage);
    auto *logLay = new QVBoxLayout(logBox);
    ui->gridLayout_2->removeWidget(ui->systemLog);
    logLay->addWidget(ui->systemLog);
    setupLay->addWidget(logBox, 1);

    ui->tabWidget->clear();                 // pages are re-added below in the new order (nothing is deleted)
    ui->sysLog->hide();
    ui->tabWidget->addTab(setupPage, "Connect && Setup");
    ui->tabWidget->addTab(_mapManager, "Live Map");
    ui->tabWidget->addTab(&_loggerManager, "Logger");
    ui->tabWidget->addTab(&patcher, "Patcher");
    ui->tabWidget->addTab(&hexEdit, "Hex editor");
    ui->tabWidget->addTab(ui->about, "About");
    ui->tabWidget->setDocumentMode(true);
    ui->tabWidget->setCurrentIndex(0);
    qInstallMessageHandler(messageHandler);

    // Right-click menu for the log window
    auto *techAct = new QAction("Show technical details", ui->systemLog);
    techAct->setCheckable(true);
    connect(techAct, &QAction::toggled, this, [this](bool on) {
        g_showTechnical = on;
        for (int i = 0; i < systemLog->count(); ++i)
            if (systemLog->item(i)->data(Qt::UserRole).toBool())
                systemLog->setRowHidden(i, !on);
        systemLog->scrollToBottom();
    });
    auto *clearAct = new QAction("Clear log", ui->systemLog);
    connect(clearAct, &QAction::triggered, ui->systemLog, &QListWidget::clear);
    ui->systemLog->setContextMenuPolicy(Qt::ActionsContextMenu);
    ui->systemLog->addAction(techAct);
    ui->systemLog->addAction(clearAct);

    qInfo().noquote() << QString("livemap %1 started. Pick your adapter in the list, then click Connect ECU.").arg(GIT_VERSION);
    qDebug() << "=========== MainWindow:: ================ QThread:" << thread();
}

void MainWindow::setECUmanager(QToolBar *_ecuManager)
{
    addToolBar(Qt::TopToolBarArea, _ecuManager);

}

void MainWindow::setSetupWidget(QWidget *w)
{
    setupWgt = w;
    if (!w || !setupPage)
        return;
    w->setParent(setupPage);
    static_cast<QHBoxLayout*>(setupPage->layout())->insertWidget(0, w, 0, Qt::AlignTop);
    w->show();
}

MainWindow::~MainWindow()
{
    qDebug() << "~MainWindow";
    systemLog = nullptr;
    if (setupWgt)
        setupWgt->setParent(nullptr);     // it is a member of ecuManagerWidget: must not be deleted with this page

    // gaugeDelete();
    delete ui;
}

void MainWindow::closeEvent(QCloseEvent *event)
{
    emit _exit();
    QApplication::closeAllWindows();
}

void MainWindow::deviceEventLog(QString msg, int pos)
{
    statusBar()->showMessage(msg, pos);
}

void MainWindow::setWBGUAGE(gaugeWidget *wbWgt)
{
    // this->_mapManager = _mapManager;
    addToolBar(Qt::TopToolBarArea, wbWgt);

    // toolbar
    // ui->tabWidget->addTab(wbWgt, "======================");
}
