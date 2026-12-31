#ifndef EVOSCANLOG_H
#define EVOSCANLOG_H

// EvoScan data-logger files (DataListItem entries with MUT-II request IDs) for the Logger.
// Each MUT ID is read from ECU memory over DMA; the raw byte goes through EvoScan's own Eval formula.

#include <QString>
#include <QStringList>
#include <QVector>
#include <QJSEngine>
#include <QJSValue>

struct EvoScanChannel
{
    QString display;        // "Display" in EvoScan
    QString ref;            // "LogReference": the CSV column name, and the name other formulas use as [Ref]
    QString unit;
    QString eval;           // EvoScan formula, x = raw byte
    QString notes;
    QString file;           // file it came from
    int mutId = -1;         // MUT-II request ID 0x00..0xFF
    bool byAddr = false;    // EvoScan Mode23 item (Evo X): "23" + 3-byte address, read by address
    quint32 addr = 0;
    int size = 1;           // ResponseBytes (big-endian)
    bool defaultOn = false; // DataLog="Y" in the file
    QStringList deps;       // other channels the formula uses
    QJSValue fn;            // compiled formula, function (x, v)
};

class EvoScanSet
{
public:
    QVector<EvoScanChannel> channels;
    QStringList files;      // loaded files
    QStringList skipped;    // items that are not plain MUT-II IDs (serial wideband, CAN, Mode23 ...)

    // Loads and merges the files (a later file overrides a channel with the same LogReference).
    bool load(const QStringList &paths, QString *messages);
    // EvoScan's DataSettings folders: Documents\EvoScan*\DataSettings and Program Files\EvoScan*\DataSettings
    static QStringList findFiles();

    int indexOf(const QString &ref) const;
    // Channels to compute for a selection, dependencies first.
    QVector<int> order(const QStringList &selected) const;
    // Scaled value of channel i for raw byte x; v holds the values computed so far this sample.
    double value(int i, double x, const QJSValue &v);

    QJSEngine js;
};

#endif // EVOSCANLOG_H
