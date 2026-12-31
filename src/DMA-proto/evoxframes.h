#ifndef EVOXFRAMES_H
#define EVOXFRAMES_H

// Evo X (and Ralliart) ECU memory access over CAN / ISO 15765, as used by EvoScan's Mode23 logging and
// Tephra's live tuner. No Qt here, so the framing can be unit-tested.
//   request  7E0: 23 A2 A1 A0 LL           ReadMemoryByAddress   -> 7E8: 63 <LL bytes>
//   request  7E0: 3D A2 A1 A0 LL <bytes>   WriteMemoryByAddress  -> 7E8: 7D
//   negative 7E8: 7F <sid> <nrc>           (nrc 78 = response pending: keep waiting)
// J2534 ISO15765 messages carry the 4-byte CAN ID in front of the payload.

#include <cstdint>
#include <cstddef>
#include <vector>

namespace evox {

constexpr uint32_t txId = 0x7E0;
constexpr uint32_t rxId = 0x7E8;
constexpr int maxChunk = 0x40;           // bytes per request, as Tephra's live tuner uses

inline void putId(std::vector<uint8_t> &m, uint32_t id)
{
    m.push_back(uint8_t(id >> 24)); m.push_back(uint8_t(id >> 16)); m.push_back(uint8_t(id >> 8)); m.push_back(uint8_t(id));
}

inline std::vector<uint8_t> readRequest(uint32_t addr, int len)
{
    std::vector<uint8_t> m;
    putId(m, txId);
    m.push_back(0x23);
    m.push_back(uint8_t(addr >> 16)); m.push_back(uint8_t(addr >> 8)); m.push_back(uint8_t(addr));
    m.push_back(uint8_t(len));
    return m;
}

inline std::vector<uint8_t> writeRequest(uint32_t addr, const uint8_t *data, int len)
{
    std::vector<uint8_t> m;
    putId(m, txId);
    m.push_back(0x3D);
    m.push_back(uint8_t(addr >> 16)); m.push_back(uint8_t(addr >> 8)); m.push_back(uint8_t(addr));
    m.push_back(uint8_t(len));
    m.insert(m.end(), data, data + len);
    return m;
}

enum class Reply { Other, Positive, Pending, Negative };

// Classifies one received ISO15765 message (CAN ID + payload) against the request's service ID.
inline Reply classify(const uint8_t *m, size_t n, uint8_t sid, uint8_t *nrc = nullptr)
{
    if (n < 5)
        return Reply::Other;
    const uint32_t id = (uint32_t(m[0]) << 24) | (uint32_t(m[1]) << 16) | (uint32_t(m[2]) << 8) | m[3];
    if (id != rxId)
        return Reply::Other;
    if (m[4] == uint8_t(sid + 0x40))
        return Reply::Positive;
    if (m[4] == 0x7F && n >= 7 && m[5] == sid)
    {
        if (m[6] == 0x78)
            return Reply::Pending;
        if (nrc) *nrc = m[6];
        return Reply::Negative;
    }
    return Reply::Other;
}

inline const char *nrcText(uint8_t nrc)
{
    switch (nrc)
    {
    case 0x11: return "service not supported (Mode23/3D is not enabled in this ROM)";
    case 0x12: return "sub-function not supported";
    case 0x13: return "wrong message length";
    case 0x22: return "conditions not correct";
    case 0x31: return "address out of range";
    case 0x33: return "security access denied";
    default:   return "refused";
    }
}

} // namespace evox

#endif // EVOXFRAMES_H
