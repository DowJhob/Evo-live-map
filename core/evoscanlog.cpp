#include "evoscanlog.h"

#include <QFile>
#include <QDir>
#include <QFileInfo>
#include <QDomDocument>
#include <QRegularExpression>
#include <QStandardPaths>
#include <QSet>
#include <functional>
#include <cmath>
#include <limits>

// EvoScan formula -> JavaScript function (x, v). x is the raw value: one byte for MUT-II IDs,
// ResponseBytes (big-endian, unsigned) for Mode23 items.
//   "x bit 64"   -> 1 when that bit is set, else 0
//   "[Speed]"    -> the value of the channel with LogReference "Speed"
static QString jsFor(QString e, QStringList *deps)
{
    e = e.trimmed();
    if (e.isEmpty())
        e = "x";
    e.replace(QRegularExpression("\\bx\\s+bit\\s+(\\d+)", QRegularExpression::CaseInsensitiveOption), "(((x) & \\1) ? 1 : 0)");
    const QRegularExpression ref("\\[([^\\]\"\\\\]+)\\]");
    auto it = ref.globalMatch(e);
    while (it.hasNext())
    {
        const QString n = it.next().captured(1).trimmed();
        if (!deps->contains(n))
            deps->append(n);
    }
    e.replace(ref, "v[\"\\1\"]");
    // Only plain arithmetic may run: numbers, x, + - * / %, brackets, ?: and & (from "x bit N"),
    // and [References]. Anything else (names, calls, loops) is refused, so a file can't run code.
    QString check = e;
    check.remove(QRegularExpression("v\\[\"[^\"]*\"\\]"));
    if (!QRegularExpression("^[0-9x.+\\-*/%()\\s?:&]*$").match(check).hasMatch())
        return QString();
    return "(function (x, v) { return (" + e + "); })";
}

QStringList EvoScanSet::findFiles()
{
    QStringList roots;
    roots << QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation);
    for (const char *env : { "ProgramFiles(x86)", "ProgramFiles", "ProgramW6432" })
    {
        const QString p = qEnvironmentVariable(env);
        if (!p.isEmpty())
            roots << p;
    }
    QStringList dirs;
    for (const QString &r : roots)
    {
        const QDir d(r);
        for (const QString &sub : d.entryList(QStringList() << "EvoScan*", QDir::Dirs | QDir::NoDotAndDotDot))
        {
            const QDir s(d.filePath(sub));
            if (s.exists("DataSettings"))
                dirs << QDir::cleanPath(s.filePath("DataSettings"));
        }
    }
    dirs.removeDuplicates();
    QStringList out;
    for (const QString &dir : dirs)
        for (const QString &f : QDir(dir).entryList(QStringList() << "*.xml", QDir::Files, QDir::Name))
            out << QDir::toNativeSeparators(QDir(dir).filePath(f));
    return out;
}

int EvoScanSet::indexOf(const QString &ref) const
{
    for (int i = 0; i < channels.size(); i++)
        if (channels[i].ref.compare(ref, Qt::CaseInsensitive) == 0)
            return i;
    return -1;
}

bool EvoScanSet::load(const QStringList &paths, QString *messages)
{
    channels.clear();
    files.clear();
    skipped.clear();
    for (const QString &path : paths)
    {
        QFile f(path);
        if (!f.open(QIODevice::ReadOnly))
        {
            *messages += "Cannot open " + QDir::toNativeSeparators(path) + "\n";
            continue;
        }
        QString text = QString::fromUtf8(f.readAll());
        text.remove(QRegularExpression("<\\?xml[^>]*\\?>"));
        // Wrapping lets us read both full EvoScan files and loose lists of DataListItems.
        QDomDocument doc;
        QString err;
        int line = 0;
        if (!doc.setContent("<evoscanfiles>" + text + "</evoscanfiles>", &err, &line))
        {
            *messages += QString("%1: %2 (line %3)\n").arg(QFileInfo(path).fileName(), err).arg(line);
            continue;
        }
        files << path;
        const QDomNodeList l = doc.elementsByTagName("DataListItem");
        for (int i = 0; i < l.size(); i++)
        {
            const QDomElement e = l.at(i).toElement();
            EvoScanChannel c;
            c.display = e.attribute("Display").trimmed();
            c.ref = e.attribute("LogReference").trimmed();
            if (c.ref.isEmpty())
                c.ref = c.display;
            if (c.display.isEmpty())
                c.display = c.ref;
            if (c.ref.isEmpty())
                continue;
            c.unit = e.attribute("Unit");
            c.eval = e.attribute("Eval");
            c.notes = e.attribute("Notes");
            c.file = QFileInfo(path).fileName();
            c.defaultOn = e.attribute("DataLog").compare("Y", Qt::CaseInsensitive) == 0;
            const QString rid = e.attribute("RequestID").trimmed();
            bool ok = false;
            if (rid.size() == 8 && rid.startsWith("23"))
            {
                // Mode23 (Evo X): "23" + 3-byte address; ResponseBytes long, big-endian
                c.addr = rid.mid(2).toUInt(&ok, 16);
                c.byAddr = ok;
                c.size = qBound(1, e.attribute("ResponseBytes").toInt(), 4);
            }
            else if (!rid.isEmpty() && rid.size() <= 2)
            {
                const int id = rid.toInt(&ok, 16);
                ok = ok && id >= 0 && id <= 0xFF;
                c.mutId = id;
            }
            if (!ok)
            {
                if (!skipped.contains(c.display))
                    skipped << c.display;
                continue;
            }
            const QString src = jsFor(c.eval, &c.deps);
            c.fn = src.isEmpty() ? QJSValue() : js.evaluate(src);
            if (src.isEmpty())
                *messages += QString("%1: formula \"%2\" is not plain arithmetic; the raw value is logged instead.\n").arg(c.display, c.eval);
            else if (c.fn.isError() || !c.fn.isCallable())
            {
                *messages += QString("%1: formula \"%2\" not understood; the raw value is logged instead.\n").arg(c.display, c.eval);
                c.fn = QJSValue();
            }
            const int at = indexOf(c.ref);
            if (at >= 0)
                channels[at] = c;
            else
                channels.append(c);
        }
    }
    return !channels.isEmpty();
}

QVector<int> EvoScanSet::order(const QStringList &selected) const
{
    QVector<int> out;
    QSet<int> seen;
    std::function<void(int, int)> add = [&](int i, int depth) {
        if (i < 0 || seen.contains(i) || depth > 16)
            return;
        seen.insert(i);
        for (const QString &d : channels[i].deps)
            add(indexOf(d), depth + 1);
        out.append(i);
    };
    for (const QString &r : selected)
        add(indexOf(r), 0);
    return out;
}

double EvoScanSet::value(int i, double x, const QJSValue &v)
{
    QJSValue fn = channels[i].fn;
    if (!fn.isCallable())
        return x;
    const QJSValue r = fn.call(QJSValueList{ QJSValue(x), v });
    if (r.isError())
        return std::numeric_limits<double>::quiet_NaN();
    return r.toNumber();
}
