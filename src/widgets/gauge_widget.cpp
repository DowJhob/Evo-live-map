#include "gauge_widget.h"
#include <QSettings>
#include <QInputDialog>
#include <QPointF>

gaugeWidget::gaugeWidget(QString name, uint DigitNum, QWidget *parent):QToolBar(parent)
{
    lcd = new QLCDNumber(DigitNum, this);
    //       setMinimumSize(64, 64);
    //        setMaximumSize(100, 100);
    lcd->setDigitCount(DigitNum);
    lcd->setSmallDecimalPoint(true);
    lcd->resize(QSize(400, 200));
    // lcd.setMinimumWidth( this->width() + 1 );
    QFont myFont1 = lcd->font();
    //myFont1.setPixelSize (120);
    //lcd.setFont(myFont1);
    QString s;
    s.fill ('-', DigitNum);
    lcd->display(s);
    lay = new QGridLayout();
    lab = new QLabel(name);
    lay->addWidget(lab );
    lay->addWidget(lcd);

    lab->setSizePolicy( QSizePolicy::Minimum, QSizePolicy::Minimum );

    lcd->setSizePolicy( QSizePolicy::Expanding, QSizePolicy::Expanding );

    // QLayout *oldlay = layout();
    // oldlay->deleteLater();
    a.setLayout( lay );
    //lay->setSizeConstraint(
    setSizePolicy( QSizePolicy::Minimum, QSizePolicy::Expanding );

    // resize(200, 200);

    m_pmnu = new QMenu(this);
    QActionGroup *group = new QActionGroup(m_pmnu);
    group->setExclusive(true);

    QAction* pAction = m_pmnu->addAction("Innovate");

    //m_pmnu->setDefaultAction(pAction);

    group->addAction(pAction);
    pAction->setCheckable(true);
    pAction->setChecked(true);
    pAction = m_pmnu->addAction("PLX");
    group->addAction(pAction);
    pAction->setCheckable(true);
    pAction = m_pmnu->addAction("AEM");
    group->addAction(pAction);
    pAction->setCheckable(true);


    connect(group, &QActionGroup::triggered, this, &gaugeWidget::setProto);

    // ---- ECU wideband (analog output of the controller wired to the ECU's rear O2 input) ----
    baseName = name;
    loadSettings();
    m_pmnu->addSeparator();
    ecuAct = m_pmnu->addAction("Use ECU wideband (rear O2 input, no USB sensor needed)");
    ecuAct->setCheckable(true);
    ecuAct->setChecked(ecuEnabled);
    connect(ecuAct, &QAction::toggled, this, [this](bool on) {
        ecuEnabled = on;
        saveSettings();
        if (on && !ecuLinked)
            qInfo().noquote() << "ECU wideband selected. It will be used as soon as the ECU is connected.";
        applyEcuState();
    });

    QMenu *typeMenu = m_pmnu->addMenu("ECU wideband type");
    presetGroup = new QActionGroup(typeMenu);
    presetGroup->setExclusive(true);
    struct Preset { const char *text; double a0; double a5; };
    const Preset presets[] = {
        { "AEM 30-2300 gen 1  (0-5 V = 10.0 - 20.0 AFR)",       10.0, 20.0  },
        { "AEM X-Series 30-0300  (0-5 V = 8.5 - 18.0 AFR)",       8.5, 18.0  },
        { "Innovate LC-1 / LC-2 default  (0-5 V = 7.35 - 22.39 AFR)", 7.35, 22.39 },
    };
    bool matched = false;
    for (const Preset &p : presets)
    {
        QAction *pa = typeMenu->addAction(p.text);
        pa->setCheckable(true);
        pa->setData(QPointF(p.a0, p.a5));
        presetGroup->addAction(pa);
        if (qAbs(p.a0 - afrAt0V) < 0.001 && qAbs(p.a5 - afrAt5V) < 0.001)
        {
            pa->setChecked(true);
            matched = true;
        }
    }
    QAction *custom = typeMenu->addAction("Custom (PLX or reprogrammed controller)...");
    custom->setCheckable(true);
    presetGroup->addAction(custom);
    if (!matched)
        custom->setChecked(true);
    connect(presetGroup, &QActionGroup::triggered, this, &gaugeWidget::presetTriggered);
    setToolTip("Press right mouse button for set wideband proto");
    addWidget(&a);
}

gaugeWidget::~gaugeWidget()
{
    lcd->deleteLater();
    lay->deleteLater();
    lab->deleteLater();
    m_pmnu->deleteLater();
}

void gaugeWidget::contextMenuEvent(QContextMenuEvent *pe)
{
    m_pmnu->exec(pe->globalPos());
}

void gaugeWidget::display(QString in)
{
    if (ecuActive())
        return;                 // the ECU wideband owns the gauge
    lcd->display(in);
}

void gaugeWidget::setProto(QAction* pAction)
{
    QString wbProto = pAction->text();
    qDebug() << "wbProto" << wbProto;
}

void gaugeWidget::presetTriggered(QAction *pAction)
{
    if (pAction->data().isValid())
    {
        const QPointF p = pAction->data().toPointF();
        afrAt0V = p.x();
        afrAt5V = p.y();
    }
    else
    {
        bool ok0 = false, ok5 = false;
        const double a0 = QInputDialog::getDouble(this, "ECU wideband", "AFR at 0 V of the analog output:", afrAt0V, 1.0, 50.0, 2, &ok0);
        if (!ok0)
            return;
        const double a5 = QInputDialog::getDouble(this, "ECU wideband", "AFR at 5 V of the analog output:", afrAt5V, 1.0, 50.0, 2, &ok5);
        if (!ok5)
            return;
        afrAt0V = a0;
        afrAt5V = a5;
    }
    saveSettings();
    applyEcuState();
}

void gaugeWidget::applyEcuState()
{
    const bool active = ecuActive();
    lab->setText(active ? QString("      = ECU wideband =      ") : baseName);
    if (active)
        qInfo().noquote() << QString("Wideband: reading the ECU's rear O2 input (0 V = %1 AFR, 5 V = %2 AFR). The USB wideband is switched off.")
                                 .arg(afrAt0V).arg(afrAt5V);
    emit ecuWidebandChanged(active);
    if (active)
        emit ecuWidebandNeedsLog();
}

void gaugeWidget::ecuConnected(bool state)
{
    ecuLinked = state;
    applyEcuState();
}

void gaugeWidget::onEcuLog(QVector<float> values)
{
    if (!ecuActive() || o2Index < 0 || o2Index >= values.size())
        return;
    const double volts = qBound(0.0, double(values[o2Index]), 5.0);
    const double afr = afrAt0V + (afrAt5V - afrAt0V) * volts / 5.0;
    lcd->display(QString::number(afr, 'f', 1));
}

void gaugeWidget::loadSettings()
{
    QSettings s("evo-live-map", "livemap");
    ecuEnabled = s.value("wbEcu/enabled", false).toBool();
    afrAt0V    = s.value("wbEcu/afr0V", 10.0).toDouble();
    afrAt5V    = s.value("wbEcu/afr5V", 20.0).toDouble();
    o2Index    = s.value("wbEcu/ramMutIndex", 6).toInt();
}

void gaugeWidget::saveSettings()
{
    QSettings s("evo-live-map", "livemap");
    s.setValue("wbEcu/enabled", ecuEnabled);
    s.setValue("wbEcu/afr0V", afrAt0V);
    s.setValue("wbEcu/afr5V", afrAt5V);
    s.setValue("wbEcu/ramMutIndex", o2Index);
}
