#ifndef PATCHSET_H
#define PATCHSET_H

// Patcher engine without widgets: reads the bloblist patches from a definition XML
// (same format as the classic Patcher tab) and applies or undoes them in a ROM file in memory.

#include <QHash>
#include <QList>
#include <QString>
#include <QByteArray>
#include <QJsonObject>

#include "src/xmlmanager.h"

struct PatchBlob
{
    QByteArray original;
    QByteArray patched;
};

struct PatchDef
{
    QString category;
    QString name;
    quint32 addr = 0;
    PatchBlob blob;
};

class PatchSet : public xmlManager
{
public:
    QString xmlPath;
    QString romPath;
    QByteArray rom;            // ROM as edited
    QByteArray romSaved;       // ROM as last loaded or saved
    QList<PatchDef> patches;

    bool loadXml(const QString &path, QString *error);
    bool loadRom(const QString &path, QString *error);
    bool save(const QString &path, QString *error);
    void revert() { rom = romSaved; }

    QString status(const PatchDef &p) const;   // patched | original | mismatch | outside | noRom
    bool apply(const QString &name, bool toPatched, bool force, QString *error);
    QJsonObject toJson() const;

private:
    QHash<QString, PatchBlob> blobs;
    void serialize(QDomElement el) override;
    void subSerialize(QDomNode node) override;
};

#endif // PATCHSET_H
