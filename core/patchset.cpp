#include "patchset.h"

#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QDomElement>

static QString hexBytes(const QByteArray &b, int max = 48)
{
    QString s = QString::fromLatin1(b.left(max).toHex(' ').toUpper());
    if (b.size() > max)
        s += QStringLiteral(" ...");
    return s;
}

bool PatchSet::loadXml(const QString &path, QString *error)
{
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly | QIODevice::Text))
    {
        *error = "Cannot open " + path;
        return false;
    }
    blobs.clear();
    patches.clear();
    _parser(&f, "");
    xmlPath = path;
    if (patches.isEmpty())
        *error = "No patches (bloblist tables) found in " + QFileInfo(path).fileName();
    return true;
}

bool PatchSet::loadRom(const QString &path, QString *error)
{
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly))
    {
        *error = "Cannot open " + path;
        return false;
    }
    rom = f.readAll();
    romSaved = rom;
    romPath = path;
    return true;
}

bool PatchSet::save(const QString &path, QString *error)
{
    if (rom.isEmpty())
    {
        *error = "Open a ROM file first.";
        return false;
    }
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate))
    {
        *error = "Cannot write " + path;
        return false;
    }
    if (f.write(rom) != rom.size())
    {
        *error = "Could not write all of " + path;
        return false;
    }
    romSaved = rom;
    romPath = path;
    return true;
}

QString PatchSet::status(const PatchDef &p) const
{
    if (rom.isEmpty())
        return "noRom";
    const int len = qMax(p.blob.patched.size(), p.blob.original.size());
    if (int(p.addr) + len > rom.size())
        return "outside";
    if (!p.blob.patched.isEmpty() && rom.mid(int(p.addr), p.blob.patched.size()) == p.blob.patched)
        return "patched";
    if (!p.blob.original.isEmpty() && rom.mid(int(p.addr), p.blob.original.size()) == p.blob.original)
        return "original";
    return "mismatch";
}

bool PatchSet::apply(const QString &name, bool toPatched, bool force, QString *error)
{
    for (const PatchDef &p : qAsConst(patches))
    {
        if (p.name != name)
            continue;
        const QString st = status(p);
        if (st == "noRom")   { *error = "Open a ROM file first."; return false; }
        if (st == "outside") { *error = p.name + " lies outside this ROM."; return false; }
        if (st == "mismatch" && !force)
        {
            *error = p.name + ": the ROM matches neither the original nor the patched bytes.";
            return false;
        }
        const QByteArray &b = toPatched ? p.blob.patched : p.blob.original;
        if (b.isEmpty())
        {
            *error = p.name + (toPatched ? " has no patched bytes." : " has no original bytes.");
            return false;
        }
        rom.replace(int(p.addr), b.size(), b);
        return true;
    }
    *error = "Unknown patch " + name;
    return false;
}

QJsonObject PatchSet::toJson() const
{
    QJsonArray items;
    for (const PatchDef &p : patches)
    {
        const int len = qMax(p.blob.patched.size(), p.blob.original.size());
        const bool inside = !rom.isEmpty() && int(p.addr) + len <= rom.size();
        QJsonObject o;
        o["name"] = p.name;
        o["category"] = p.category;
        o["addr"] = QString::number(p.addr, 16).toUpper();
        o["len"] = len;
        o["status"] = status(p);
        o["original"] = hexBytes(p.blob.original);
        o["patched"] = hexBytes(p.blob.patched);
        o["current"] = inside ? hexBytes(rom.mid(int(p.addr), len)) : QString();
        items.append(o);
    }
    QJsonObject r;
    r["type"] = "patcher";
    r["xml"] = xmlPath;
    r["rom"] = romPath;
    r["romSize"] = rom.size();
    r["dirty"] = rom != romSaved;
    r["patches"] = items;
    return r;
}

void PatchSet::serialize(QDomElement el)
{
    if (el.tagName() == "scaling" && el.attribute("storagetype") == "bloblist")
    {
        PatchBlob b;
        for (QDomElement d = el.firstChildElement("data"); !d.isNull(); d = d.nextSiblingElement("data"))
        {
            // "Original"/"Patched", plus the other names ECUFlash patch definitions use
            const QString n = d.attribute("name").trimmed().toLower();
            const QByteArray v = QByteArray::fromHex(d.attribute("value").toUtf8());
            if (n == "original" || n == "stock" || n == "unpatched" || n == "disabled" || n == "off")
                b.original = v;
            else if (n == "patched" || n == "enabled" || n == "on" || n == "modified")
                b.patched = v;
        }
        blobs.insert(el.attribute("name"), b);
    }
}

void PatchSet::subSerialize(QDomNode node)
{
    for (; !node.isNull(); node = node.nextSibling())
    {
        const QDomElement el = node.toElement();
        if (el.tagName() != "table")
            continue;
        auto it = blobs.constFind(el.attribute("scaling"));
        if (it == blobs.constEnd())
            continue;
        PatchDef p;
        p.category = el.attribute("category");
        p.name = el.attribute("name");
        p.addr = el.attribute("address").toUInt(nullptr, 16);
        p.blob = it.value();
        bool replaced = false;
        for (PatchDef &q : patches)
            if (q.name == p.name) { q = p; replaced = true; break; }
        if (!replaced)
            patches.append(p);
    }
}
