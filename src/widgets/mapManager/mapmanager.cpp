#include "mapmanager.h"
#include "ui_mapmanager.h"
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QSettings>
#include <QPointer>
#include <QMenu>
#include <QAction>
#include <cmath>

mapManager::mapManager(QWidget *parent, ecu* _ecu) : QGroupBox(parent), ui(new Ui::mapManager), _ecu(_ecu)
{
    ui->setupUi(this);
    setupLiveMapUi();
    connect(ui->treeWidget, &QTreeWidget::itemClicked, this, &mapManager::itemChecks);
    colorFromFile("C:\\Program Files (x86)\\OpenECU\\EcuFlash\\colormaps\\COLDFIRE.MAP") ;

    connect(_ecu,  &ecu::ecuConnected,        this, &mapManager::_connect);
    connect(this,  &mapManager::mapCreated,   _ecu, &ecu::startLog, Qt::QueuedConnection);

    connect(_ecu,  &ecu::s_test,              this, &mapManager::s_test, Qt::QueuedConnection);
}

mapManager::~mapManager()
{
    qDebug() << "==== mapManager::~mapManager() =====";
    delete ui;
}

void mapManager::createMap(mapDefinition *dMap)
{
    //создаем таблицу с заданной размерностью
    //qDebug() << "====================== Create table : " << dMap->declMap->Name << " ================================";
    dMap->declMap->elements = dMap->declMap->X_axis.elements * dMap->declMap->Y_axis.elements;

    mapWidget *table = new mapWidget(nullptr, dMap, &colormap);

    connect(table->mapModel_, &mapModel::updateRAM, _ecu, &ecu::updateRAM, Qt::QueuedConnection);

//    connect(_ecu->DMAproto, &DMA_proto::logReady, table->mapTable, &mapView::logReady, Qt::QueuedConnection);
    connect(_ecu->selectedDMAproto, &DMA_proto::logReady, table->mapModel_, &mapModel::logReady, Qt::QueuedConnection);

    addMapToTree(table);
}

void mapManager::s_test()
{
    for ( Map *declMap : qAsConst(_ecu->ecuDef.RAMtables))
    {
        mapDefinition *defMap = new mapDefinition;
        defMap->declMap = declMap;
        if(declMap->X_axis.addr != 0)
            defMap->X_axis = QByteArray(declMap->X_axis.byteSize(), 'w');   // читаем оси
        if(declMap->Y_axis.addr != 0)
            defMap->Y_axis = QByteArray(declMap->Y_axis.byteSize(), 'r');
        defMap->Map = QByteArray(declMap->byteSize(), '4');

        mapWidget *table = new mapWidget(nullptr, defMap, &colormap);
        addMapToTree(table);
    }
}

void mapManager::addMapToTree(mapWidget *tab)
{
    if (tab->decl->addr != 0)                                    // проверим что это таблица карт, а не таблица патчей
    {
        QTreeWidgetItem* map_name_item = new QTreeWidgetItem(QStringList() << tab->decl->Name);
        map_name_item->setToolTip(0, tab->decl->Name + "\nRAM address: " + QString::number(tab->decl->addr, 16).toUpper());
        map_name_item->setFlags(map_name_item->flags() | Qt::ItemIsUserCheckable | Qt::ItemIsSelectable);
        map_name_item->setCheckState(0, Qt::Unchecked);
        QTreeWidgetItem* axis_item;
        if (tab->decl->X_axis.addr > 0)
        {
            axis_item = new QTreeWidgetItem(QStringList() << tab->decl->X_axis.Name + "  ROM address: " + QString::number(tab->decl->X_axis.addr, 16) + "  scaling: " + tab->decl->X_axis.rom_scaling.toexpr);
            axis_item->setFlags(0);
            map_name_item->addChild(axis_item);
        }
        if (tab->decl->Y_axis.addr > 0)
        {
            axis_item = new QTreeWidgetItem(QStringList() << tab->decl->Y_axis.Name + "  ROM address: " + QString::number(tab->decl->Y_axis.addr, 16) + "  scaling: " + tab->decl->X_axis.rom_scaling.toexpr);
            axis_item->setFlags(0);
            map_name_item->addChild(axis_item);
        }
        QTreeWidgetItem* catItem = checkCategory(tab->decl->Category);
        if (catItem != nullptr)
        {
            catItem->addChild(map_name_item);
        }
        else
            ui->treeWidget->addTopLevelItem(map_name_item);

        map_name_item->setData(2, Qt::UserRole, QVariant::fromValue<mapWidget*>( tab ));
        items.insert(tab, map_name_item);
    }
}

QTreeWidgetItem* mapManager::checkCategory(QString cat)
{
    QTreeWidgetItem* catItem = nullptr;
    if (!cat.isEmpty())
    {
        QList<QTreeWidgetItem*> all = ui->treeWidget->findItems(cat, Qt::MatchExactly, 0);
        if(!all.isEmpty())
        {
            catItem = all.at(0);
        }
        else {

            catItem = new QTreeWidgetItem(QStringList() << cat);
            ui->treeWidget->addTopLevelItem(catItem);
        }
    }
    return catItem;
}

void mapManager::colorFromFile(QString filename)
{
    // Открываем конфиг:
    QFile* file = new QFile(filename);
    if (!file->open(QIODevice::ReadOnly | QIODevice::Text))
    {
        // qDebug() << "file fail";
        //return nullptr;
    }

    QStringList sl;

    //QVector<QColor> *colormap = new QVector<QColor>;

    // qDebug() << "file ";
    while( !file->atEnd())
    {
        sl = QString(file->readLine()).simplified()
                .split(' ');
        if(sl.count() == 3)
            colormap.append(QColor(sl[0].toInt(), sl[1].toInt(), sl[2].toInt()));
        //qDebug() << "colormap" ;
    }
    delete file;

    // No ECUFlash colour map installed: use a built-in blue -> green -> amber -> red scale
    if (colormap.isEmpty())
    {
        const int n = 64;
        for (int i = 0; i < n; ++i)
        {
            const double t = double(i) / (n - 1);
            colormap.append(QColor::fromHsvF((1.0 - t) * 0.62, 0.75, 0.85));
        }
    }
}

void mapManager::setECU(ecu *_ecu)
{
    this->_ecu = _ecu;
}

void mapManager::_connect(bool state)
{
    if(state)                                                             // CONNECT
    {
        // переберем все описания таблиц
        for ( Map *tab : qAsConst(_ecu->ecuDef.RAMtables) )
        {
            if (mapDefinition *d = _ecu->getMap(tab))     // null when the ECU did not answer in time
                createMap(d);
        }
        emit mapCreated();
    }
    else                                                                  // DISCONNECT
    {
        dropAllWindows();
//        qDebug() << "================ mapManager::disconnect: topLevelItemCount() =" << ui->treeWidget->topLevelItemCount() << " ================================";
        int count = ui->treeWidget->topLevelItemCount();
        for(int i = 0; i < count; i++)
        {
//            qDebug() << "================ mapManager::disconnect: i =" << i << " ================================";
            QTreeWidgetItem* item = ui->treeWidget->takeTopLevelItem(0);                                                      // ниже удаляются toplevelitem поэтому проще брать всегда верхний, он будет всплывать
//            qDebug() << "================ mapManager::disconnect top level item: " << item->data(0, Qt::DisplayRole) << " ================================";
            if(item != nullptr)
            {
                QVariant data = item->data(2, Qt::UserRole);
                if(!data.isNull())
                {
                    mapWidget *map = data.value<mapWidget*>();
                    map->hide();
//                    qDebug() << "================ mapManager::disconnect map: " << map->mapTable->declaration->Name << "delete ================================";
                    map->deleteLater();
                }
                else
                {
                    QList<QTreeWidgetItem*> children = item->takeChildren();                                           // тут вынимаешь же!
                    for(QTreeWidgetItem* child_item : children)
                    {
                        if(child_item != nullptr)
                        {
                            QVariant data = child_item->data(2, Qt::UserRole);
                            if(!data.isNull())
                            {
                                mapWidget *map = data.value<mapWidget*>();
//                                qDebug() << "================ mapManager::disconnect map: " << map->mapTable->declaration->Name << "delete ================================";
                                map->hide();
                                map->deleteLater();
                            }
                        }
                    }
                }
            }
        }
        //ui->treeWidget->clear();
    }
}

void mapManager::itemChecks(QTreeWidgetItem *item, int column)
{
    auto data = item->data(2, Qt::UserRole);
    mapWidget *map = data.value<mapWidget*>();

    if (map == nullptr)
        return;
    if ( item->checkState(column) )
        showMap(map);
    else
        hideMap(map);
}

// ============================ Live Map view ============================

void mapManager::setupLiveMapUi()
{
    setTitle(QString());
    setFlat(true);

    // Left column: map list, layout, pop-out, how-to
    QWidget *left = new QWidget(this);
    QVBoxLayout *leftLay = new QVBoxLayout(left);
    leftLay->setContentsMargins(0, 0, 0, 0);
    ui->horizontalLayout->removeWidget(ui->treeWidget);
    ui->treeWidget->setParent(left);
    ui->treeWidget->setHeaderLabel("Live maps in RAM (tick to show)");
    leftLay->addWidget(ui->treeWidget, 1);

    QHBoxLayout *row = new QHBoxLayout();
    row->addWidget(new QLabel("Layout", left));
    layoutBox = new QComboBox(left);
    layoutBox->addItems({ "Auto grid", "Single map", "Side by side", "Stacked", "2 x 2 split", "Free (move by hand)" });
    layoutBox->setCurrentIndex(QSettings("evo-live-map", "livemap").value("liveMap/layout", 0).toInt());
    row->addWidget(layoutBox, 1);
    leftLay->addLayout(row);

    QPushButton *popBtn = new QPushButton("Pop out selected map", left);
    popBtn->setToolTip("Opens the selected map in its own window. Close that window to put it back here.");
    leftLay->addWidget(popBtn);

    QLabel *help = new QLabel(left);
    help->setObjectName("helpCard");
    help->setWordWrap(true);
    help->setText("<b>How to edit live</b><br>"
                  "1. Connect on the Connect &amp; Setup tab.<br>"
                  "2. Tick maps in the list to show them here.<br>"
                  "3. The <span style=\"color:#4FD1C5\">teal</span> cell follows the engine. An <span style=\"color:#F5A524\">amber</span> bar marks cells you changed.<br>"
                  "4. Select a cell, type a value, press Enter. It is written to the ECU's RAM at once.<br>"
                  "5. RAM edits are lost at key-off: copy final values into your ROM in ECUFlash.");
    leftLay->addWidget(help);
    left->setMinimumWidth(260);
    left->setMaximumWidth(380);
    ui->horizontalLayout->insertWidget(0, left, 0);

    // Right: the split area
    ui->groupBox->setTitle(QString());
    ui->groupBox->setFlat(true);
    ui->groupBox->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    QVBoxLayout *rightLay = new QVBoxLayout(ui->groupBox);
    rightLay->setContentsMargins(0, 0, 0, 0);
    mdi = new QMdiArea(ui->groupBox);
    mdi->setObjectName("liveMapArea");
    mdi->setBackground(QColor(14, 17, 22));
    rightLay->addWidget(mdi);
    ui->horizontalLayout->setStretch(0, 0);
    ui->horizontalLayout->setStretch(1, 1);
    mdi->installEventFilter(this);

    connect(layoutBox, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this](int i) {
        QSettings("evo-live-map", "livemap").setValue("liveMap/layout", i);
        arrange();
    });
    connect(popBtn, &QPushButton::clicked, this, [this]() {
        mapWidget *map = nullptr;
        if (QTreeWidgetItem *it = ui->treeWidget->currentItem())
            map = it->data(2, Qt::UserRole).value<mapWidget*>();
        if (!map && mdi->activeSubWindow())
            map = qobject_cast<mapWidget*>(mdi->activeSubWindow()->widget());
        if (!map)
            return;
        if (QTreeWidgetItem *it = items.value(map))
            it->setCheckState(0, Qt::Checked);
        showMap(map);
        popOut(map);
    });
}

void mapManager::showMap(mapWidget *map)
{
    if (!map)
        return;
    if (popped.contains(map))
    {
        map->show();
        map->raise();
        map->activateWindow();
        return;
    }
    QMdiSubWindow *sw = subs.value(map);
    if (!sw)
    {
        // Let the table fill its pane and scroll, instead of keeping the window at the table's size
        if (map->layout())
            map->layout()->setSizeConstraint(QLayout::SetDefaultConstraint);
        map->setMinimumSize(0, 0);
        map->setMaximumSize(QWIDGETSIZE_MAX, QWIDGETSIZE_MAX);
        map->mapTable->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
        map->mapTable->setSizeAdjustPolicy(QAbstractScrollArea::AdjustIgnored);

        sw = mdi->addSubWindow(map);
        sw->setAttribute(Qt::WA_DeleteOnClose, false);     // closing a pane only hides the map
        sw->setWindowTitle(map->windowTitle());
        QPointer<mapWidget> pm(map);
        QAction *a = sw->systemMenu()->addAction("Pop out to its own window");
        connect(a, &QAction::triggered, this, [this, pm]() { if (pm) popOut(pm); });
        sw->installEventFilter(this);
        subs.insert(map, sw);
    }
    map->show();
    sw->show();
    mdi->setActiveSubWindow(sw);
    arrange();
}

void mapManager::hideMap(mapWidget *map)
{
    if (!map)
        return;
    if (popped.contains(map))
    {
        map->hide();
        return;
    }
    if (QMdiSubWindow *sw = subs.value(map))
        sw->hide();
    arrange();
}

void mapManager::popOut(mapWidget *map)
{
    if (!map || popped.contains(map))
        return;
    if (QMdiSubWindow *sw = subs.take(map))
    {
        sw->removeEventFilter(this);
        sw->setWidget(nullptr);
        mdi->removeSubWindow(sw);
        sw->deleteLater();
    }
    map->setParent(nullptr, Qt::Window | Qt::WindowTitleHint | Qt::WindowCloseButtonHint | Qt::WindowMinMaxButtonsHint);
    map->mapTable->setSizePolicy(QSizePolicy::Minimum, QSizePolicy::Minimum);
    map->mapTable->setSizeAdjustPolicy(QAbstractScrollArea::AdjustToContents);
    if (map->layout())
        map->layout()->setSizeConstraint(QLayout::SetFixedSize);
    popped.insert(map);
    map->installEventFilter(this);
    map->show();
    map->raise();
    map->activateWindow();
    arrange();
}

void mapManager::dockMap(mapWidget *map)
{
    if (!map || !popped.contains(map))
        return;
    popped.remove(map);
    map->removeEventFilter(this);
    map->hide();
    showMap(map);
}

void mapManager::arrange()
{
    if (!mdi || !layoutBox)
        return;
    QList<QMdiSubWindow*> wins;
    for (QMdiSubWindow *sw : mdi->subWindowList(QMdiArea::CreationOrder))
        if (!sw->isHidden())
            wins << sw;
    const int n = wins.size();
    if (n == 0)
        return;
    const int mode = layoutBox->currentIndex();
    if (mode == 5)                                          // free: leave the panes where the user put them
        return;
    if (mode == 1)                                          // single map: the active one fills the area
    {
        QMdiSubWindow *a = mdi->activeSubWindow();
        if (!a || a->isHidden())
            a = wins.last();
        a->showMaximized();
        return;
    }
    int cols;
    switch (mode)
    {
    case 2:  cols = n; break;                               // side by side
    case 3:  cols = 1; break;                               // stacked
    case 4:  cols = qMin(2, n); break;                      // 2 x 2
    default: cols = int(std::ceil(std::sqrt(double(n)))); break;
    }
    const int rows = (n + cols - 1) / cols;
    const QRect area = mdi->viewport()->rect();
    const int w = area.width() / cols;
    const int h = area.height() / rows;
    for (int i = 0; i < n; ++i)
    {
        QMdiSubWindow *sw = wins[i];
        if (sw->isMaximized())
            sw->showNormal();
        sw->setGeometry((i % cols) * w, (i / cols) * h, w, h);
    }
}

void mapManager::dropAllWindows()
{
    for (auto it = subs.begin(); it != subs.end(); ++it)
    {
        QMdiSubWindow *sw = it.value();
        sw->removeEventFilter(this);
        sw->setWidget(nullptr);
        it.key()->setParent(nullptr);
        mdi->removeSubWindow(sw);
        delete sw;
    }
    subs.clear();
    for (mapWidget *m : qAsConst(popped))
        m->removeEventFilter(this);
    popped.clear();
    items.clear();
}

bool mapManager::eventFilter(QObject *obj, QEvent *ev)
{
    if (obj == mdi && ev->type() == QEvent::Resize)
    {
        QMetaObject::invokeMethod(this, [this]() { arrange(); }, Qt::QueuedConnection);
        return false;
    }
    if (ev->type() == QEvent::Close)
    {
        if (QMdiSubWindow *sw = qobject_cast<QMdiSubWindow*>(obj))
        {
            mapWidget *map = qobject_cast<mapWidget*>(sw->widget());
            if (map)
            {
                ev->ignore();
                sw->hide();
                if (QTreeWidgetItem *it = items.value(map))
                    it->setCheckState(0, Qt::Unchecked);
                QMetaObject::invokeMethod(this, [this]() { arrange(); }, Qt::QueuedConnection);
                return true;
            }
        }
        else if (mapWidget *map = qobject_cast<mapWidget*>(obj))
        {
            if (popped.contains(map))                        // closing a popped-out map puts it back in the split view
            {
                QPointer<mapWidget> pm(map);
                QMetaObject::invokeMethod(this, [this, pm]() { if (pm) dockMap(pm); }, Qt::QueuedConnection);
            }
        }
    }
    return QGroupBox::eventFilter(obj, ev);
}
