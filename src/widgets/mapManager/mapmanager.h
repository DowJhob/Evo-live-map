#ifndef MAPMANAGER_H
#define MAPMANAGER_H

#include <QGroupBox>
#include "qtreewidget.h"
#include <QMdiArea>
#include <QMdiSubWindow>
#include <QComboBox>
#include <QHash>
#include <QSet>
#include <QEvent>
#include "src/ecu/ecu.h"
// #include "src/map-decl/map.h"
// #include "src/widgets/ecuManagerWidget.h"
#include "src/widgets/mapWidget/mapwidget.h"

namespace Ui {
class mapManager;
}

class mapManager : public QGroupBox
{
    Q_OBJECT

public:
    explicit mapManager(QWidget *parent = nullptr, ecu *_ecu = nullptr);
    ~mapManager();

    void colorFromFile(QString filename);
    void setECU(ecu *_ecu = nullptr);

public slots:
    void _connect(bool state);

    void s_test();

private:
    Ui::mapManager *ui;
    ecu *_ecu = nullptr;
    QVector<QColor> colormap;

    // Live Map view: ticked maps open inside the split area, or pop out to their own window
    QMdiArea *mdi = nullptr;
    QComboBox *layoutBox = nullptr;
    QHash<mapWidget*, QMdiSubWindow*> subs;
    QHash<mapWidget*, QTreeWidgetItem*> items;
    QSet<mapWidget*> popped;

    void setupLiveMapUi();
    void showMap(mapWidget *map);
    void hideMap(mapWidget *map);
    void popOut(mapWidget *map);
    void dockMap(mapWidget *map);
    void arrange();
    void dropAllWindows();

    void createMap(mapDefinition *dMap);
    void addMapToTree(mapWidget *tab);
    QTreeWidgetItem *checkCategory(QString cat);

protected:
    bool eventFilter(QObject *obj, QEvent *ev) override;

private slots:
    void itemChecks(QTreeWidgetItem *item, int column);

signals:
    void mapCreated();

};

#endif // MAPMANAGER_H
