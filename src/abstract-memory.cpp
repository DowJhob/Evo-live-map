#include "abstract-memory.h"

#include <cmath>
#include <limits>

offsetMemory::offsetMemory()
{}

offsetMemory::offsetMemory(QByteArray a)//:abstractMemory(a)
    :QByteArray(a)
{
}

offsetMemory::offsetMemory(Scaling *scaling, float value2):QByteArray(fromFloat(scaling, value2))
{}

// Encodes a value with the scaling's frexpr and storage type.
// Returns an EMPTY array when the value can't be stored as asked: not a number, outside the storage type's
// range after frexpr, or an unknown storage type. Callers must check, and never write an empty result.
QByteArray offsetMemory::fromFloat(Scaling *scaling, float value2)
{
    if (!scaling || !std::isfinite(value2))
        return QByteArray();
    const double raw = double(scaling->frexpr2.fast_calc(value2));
    if (!std::isfinite(raw))
        return QByteArray();
    const qint64 value = qRound64(raw);
    qint64 lo = 0, hi = 0;
    int size = 0;
    switch (scaling->_storagetype)
    {
    case Storagetype::int8:   size = 1; lo = -128;          hi = 127;          break;
    case Storagetype::uint8:  size = 1; lo = 0;             hi = 255;          break;
    case Storagetype::int16:  size = 2; lo = -32768;        hi = 32767;        break;
    case Storagetype::uint16: size = 2; lo = 0;             hi = 65535;        break;
    case Storagetype::int32:  size = 4; lo = -2147483648LL; hi = 2147483647LL; break;
    case Storagetype::uint32: size = 4; lo = 0;             hi = 4294967295LL; break;
    default: return QByteArray();
    }
    if (value < lo || value > hi)
        return QByteArray();
    QByteArray a(size, 0);
    uchar *p = reinterpret_cast<uchar *>(a.data());
    const quint32 u = quint32(value & 0xFFFFFFFF);      // two's complement for the signed types
    if (size == 1)
        p[0] = uchar(u & 0xFF);
    else if (size == 2)
    {
        if (scaling->endian) qToBigEndian<quint16>(quint16(u), p);
        else qToLittleEndian<quint16>(quint16(u), p);
    }
    else
    {
        if (scaling->endian) qToBigEndian<quint32>(u, p);
        else qToLittleEndian<quint32>(u, p);
    }
    return a;
}

// One value of the scaling's storage type at byte index; false when the bytes are not there.
static bool rawAt(const QByteArray &mem, Scaling *scaling, int index, qint64 *out)
{
    const int size = scaling->getElementSize();
    if (index < 0 || index + size > mem.size())
        return false;
    const uchar *c = reinterpret_cast<const uchar *>(mem.constData()) + index;
    const bool be = scaling->endian;
    switch (scaling->_storagetype)
    {
    case Storagetype::int8:   *out = qint8(c[0]); break;
    case Storagetype::uint8:  *out = c[0]; break;
    case Storagetype::int16:  *out = be ? qFromBigEndian<qint16>(c) : qFromLittleEndian<qint16>(c); break;
    case Storagetype::uint16: *out = be ? qFromBigEndian<quint16>(c) : qFromLittleEndian<quint16>(c); break;
    case Storagetype::int32:  *out = be ? qFromBigEndian<qint32>(c) : qFromLittleEndian<qint32>(c); break;
    case Storagetype::uint32: *out = be ? qFromBigEndian<quint32>(c) : qFromLittleEndian<quint32>(c); break;
    default: *out = 0; break;
    }
    return true;
}

float offsetMemory::toFloat(Scaling *scaling)
{
    return toFloat(scaling, 0);
}

// index is a byte offset. NaN when the bytes are not there (short read), so it can't pass as a real value.
float offsetMemory::toFloat(Scaling *scaling, int index)
{
    qint64 v = 0;
    if (!scaling || !rawAt(*this, scaling, index, &v))
        return std::numeric_limits<float>::quiet_NaN();
    return scaling->toexpr2.fast_calc(float(v));
}

float offsetMemory::toFloatOffset(Scaling *scaling, int index)
{
    return toFloat(scaling, index);
}

QVector<float> offsetMemory::fromMemoryA(Scaling *scaling, int count)
{
    int elem_size = scaling->getElementSize();
    QVector<float> r(count);
    for (int i = 0; i < count; i++)
    {
        r[i] = toFloat(scaling, i * elem_size );
    }
    return r;
}
