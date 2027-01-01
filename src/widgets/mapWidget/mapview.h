#ifndef MAPVIEW_H
#define MAPVIEW_H

#include <QDebug>
#include <QTableView>
#include <QAction>
#include <QKeyEvent>
#include <QApplication>
#include <QClipboard>
#include <QGridLayout>
#include <QHeaderView>
#include <QStyledItemDelegate>
#include <QPainter>

#include "../../ecu/ecu-definition.h"
#include "mapmodel.h"

// Draws each map cell as a rounded tile in its colour-map colour.
// Teal outline = the cell the engine is in now, amber outline = selected,
// amber bar = edited in RAM this session.
class mapCellDelegate : public QStyledItemDelegate
{
public:
    using QStyledItemDelegate::QStyledItemDelegate;

    void paint(QPainter *p, const QStyleOptionViewItem &opt, const QModelIndex &idx) const override
    {
        p->save();
        p->setRenderHint(QPainter::Antialiasing);
        const QRectF r = QRectF(opt.rect).adjusted(1.5, 1.5, -1.5, -1.5);

        QColor fill = opt.palette.color(QPalette::AlternateBase);
        const QVariant bg = idx.data(Qt::BackgroundRole);
        if (bg.canConvert<QBrush>() && bg.value<QBrush>().style() != Qt::NoBrush)
            fill = bg.value<QBrush>().color();
        p->setPen(Qt::NoPen);
        p->setBrush(fill);
        p->drawRoundedRect(r, 3, 3);

        if (idx.data(Qt::UserRole + 2).toBool())
        {
            p->setBrush(QColor(245, 165, 36));
            p->drawRect(QRectF(r.left() + 2, r.bottom() - 3, r.width() - 4, 3));
        }

        const bool live = idx.data(Qt::UserRole + 1).toBool();
        const bool selected = opt.state & QStyle::State_Selected;
        if (live || selected)
        {
            p->setBrush(Qt::NoBrush);
            p->setPen(QPen(selected ? QColor(245, 165, 36) : QColor(79, 209, 197), 2));
            p->drawRoundedRect(r.adjusted(1, 1, -1, -1), 3, 3);
        }

        QColor text = opt.palette.color(QPalette::Text);
        const QVariant fg = idx.data(Qt::ForegroundRole);
        if (fg.canConvert<QBrush>())
            text = fg.value<QBrush>().color();
        p->setPen(text);
        QFont f = opt.font;
        f.setBold(live);
        p->setFont(f);
        p->drawText(opt.rect, Qt::AlignCenter, idx.data(Qt::DisplayRole).toString());
        p->restore();
    }

    QSize sizeHint(const QStyleOptionViewItem &opt, const QModelIndex &idx) const override
    {
        return QStyledItemDelegate::sizeHint(opt, idx) + QSize(12, 8);
    }
};

class mapView : public QTableView
{
    Q_OBJECT
public:
    mapView(Map *declaration);
    Map *declaration;

public slots:
    void logReady(QVector<float> scaledValue);

protected:
    void keyPressEvent(QKeyEvent *event);

private:
    void actionCopy();
    void actionPaste();
    void actionIncrease();
    void actionDecrease();

private slots:

signals:
    void updateRAM();

};

#endif // MAPVIEW_H
