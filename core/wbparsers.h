#ifndef WBPARSERS_H
#define WBPARSERS_H

// Streaming parsers for wideband controller serial outputs (no Qt, unit-testable).
// Bytes can arrive in any chunking; every complete reading is appended to 'out'.
//
//   AEM      30-4100/4110/2310, X-Series 30-0300/0310: ASCII "14.7\r\n", 9600 8N1, about 10 Hz.
//            The value is AFR (stoich 14.7) or lambda, whichever the gauge displays.
//   Innovate MTS (LC-1, LC-2, MTX-L and other LC-1-format devices): 19200 8N1, Serial Protocol 2.
//            Header word has bits 15, 13, 9, 7 set; length (words) in bits 8 and 6..0.
//            LC-1 sub-packet: status F2..F0, AFR multiplier AF7..0, lambda L12..0.
//            AFR = (L + 500) * AF / 10000, lambda = (L + 500) / 1000 when status is 000.
//   PLX      iMFD (SM-AFR etc.): 19200 8N1. 0x80 start, then per sensor: address MSB, address LSB,
//            instance, data MSB, data LSB (6 bits each), 0x40 stop. Wideband is address 0:
//            lambda = (data / 3.75 + 68) / 100.

#include <cstdint>
#include <cstddef>
#include <vector>
#include <string>
#include <cmath>

struct WbReading
{
    enum Status { Ok = 0, Warmup, Calibrating, NeedsCalibration, Error, O2 };
    double lambda = NAN;
    double afr = NAN;          // AFR on the controller's own scale (gasoline 14.7 unless reprogrammed)
    int status = Ok;
    std::string text;          // status detail for anything but Ok
};

class WbParser
{
public:
    virtual ~WbParser() {}
    virtual void feed(const uint8_t *p, size_t n, std::vector<WbReading> &out) = 0;
    virtual const char *name() const = 0;
    virtual int baud() const = 0;
};

class AemParser : public WbParser
{
    std::string line;

    static bool parseNumber(const std::string &s, double *v)
    {
        // Locale-independent "dd.d" parser.
        size_t i = 0;
        while (i < s.size() && (s[i] == ' ' || s[i] == '\t')) i++;
        double r = 0, scale = 0;
        bool digits = false;
        for (; i < s.size(); i++)
        {
            const char c = s[i];
            if (c >= '0' && c <= '9')
            {
                digits = true;
                if (scale == 0) r = r * 10 + (c - '0');
                else { r += (c - '0') * scale; scale /= 10; }
            }
            else if (c == '.' && scale == 0) scale = 0.1;
            else if (c == ' ' || c == '\t') break;
            else return false;
        }
        for (; i < s.size(); i++)
            if (s[i] != ' ' && s[i] != '\t') return false;
        *v = r;
        return digits;
    }

public:
    const char *name() const override { return "AEM"; }
    int baud() const override { return 9600; }
    void feed(const uint8_t *p, size_t n, std::vector<WbReading> &out) override
    {
        for (size_t i = 0; i < n; i++)
        {
            const char c = char(p[i]);
            if (c == '\n' || c == '\r')
            {
                double v = 0;
                if (!line.empty() && parseNumber(line, &v))
                {
                    WbReading r;
                    if (v > 0.3 && v < 3.0) { r.lambda = v; r.afr = v * 14.7; }       // gauge set to lambda
                    else if (v >= 5.0 && v <= 30.0) { r.afr = v; r.lambda = v / 14.7; }
                    else { line.clear(); continue; }
                    out.push_back(r);
                }
                line.clear();
            }
            else if (line.size() < 32)
                line.push_back(c);
            else
                line.clear();
        }
    }
};

class InnovateParser : public WbParser
{
    std::vector<uint8_t> buf;

    static std::string oneDecimal(int tenths) { return std::to_string(tenths / 10) + "." + std::to_string(tenths % 10); }
    static bool isHeader(uint8_t h, uint8_t l) { return (h & 0xA2) == 0xA2 && (l & 0x80) == 0x80; }

    static void lc1(const uint8_t *q, std::vector<WbReading> &out)
    {
        const int func = (q[0] >> 2) & 0x07;
        const int mult = ((q[0] & 0x01) << 7) | (q[1] & 0x7F);
        const int L = ((q[2] & 0x3F) << 7) | (q[3] & 0x7F);
        WbReading r;
        switch (func)
        {
        case 0:
            r.lambda = (L + 500) / 1000.0;
            r.afr = (L + 500) * double(mult) / 10000.0;
            break;
        case 1: r.status = WbReading::O2; r.text = "Free air: " + oneDecimal(L) + "% O2"; break;
        case 2: r.status = WbReading::Calibrating; r.text = "Free-air calibration in progress"; break;
        case 3: r.status = WbReading::NeedsCalibration; r.text = "Needs a free-air calibration"; break;
        case 4: r.status = WbReading::Warmup; r.text = "Warming up (" + oneDecimal(L) + "%)"; break;
        case 5: r.status = WbReading::Calibrating; r.text = "Heater calibration"; break;
        case 6: r.status = WbReading::Error; r.text = "Controller error code " + std::to_string(L); break;
        default: r.status = WbReading::Error; r.text = "Unknown status"; break;
        }
        out.push_back(r);
    }

public:
    const char *name() const override { return "Innovate"; }
    int baud() const override { return 19200; }
    void feed(const uint8_t *p, size_t n, std::vector<WbReading> &out) override
    {
        buf.insert(buf.end(), p, p + n);
        size_t i = 0;
        while (true)
        {
            while (i + 1 < buf.size() && !isHeader(buf[i], buf[i + 1]))
                i++;
            if (i + 1 >= buf.size())
                break;
            const size_t words = size_t(((buf[i] & 0x01) << 7) | (buf[i + 1] & 0x7F));
            const size_t len = 2 + 2 * words;
            if (words == 0) { i++; continue; }
            if (i + len > buf.size())
                break;                                   // wait for the rest of the packet
            // Use the first LC-1 sub-packet in the chain (sensor 1); skip aux words.
            const uint8_t *q = &buf[i + 2];
            size_t j = 0;
            bool done = false, bad = false;
            while (j + 1 < len - 2 && !done)
            {
                if ((q[j] & 0xE2) == 0x42 && j + 3 < len - 2)
                {
                    if ((q[j + 1] | q[j + 2] | q[j + 3]) & 0x80) { bad = true; break; }
                    lc1(q + j, out);
                    done = true;
                }
                else if ((q[j] & 0x80) == 0 && (q[j + 1] & 0x80) == 0)
                    j += 2;                              // aux / other word
                else
                    j += 2;                              // LM-1 style word: not decoded
            }
            if (bad) { i++; continue; }
            i += len;
        }
        buf.erase(buf.begin(), buf.begin() + long(i));
        if (buf.size() > 4096)
            buf.clear();
    }
};

class PlxParser : public WbParser
{
    enum State { Idle, AddrMsb, AddrLsb, Instance, DataMsb, DataLsb } st = Idle;
    int addr = 0, inst = 0, data = 0;

public:
    const char *name() const override { return "PLX"; }
    int baud() const override { return 19200; }
    void feed(const uint8_t *p, size_t n, std::vector<WbReading> &out) override
    {
        for (size_t i = 0; i < n; i++)
        {
            const uint8_t b = p[i];
            if (b == 0x80) { st = AddrMsb; continue; }
            if (b == 0x40) { st = Idle; continue; }
            if (b & 0xC0) { st = Idle; continue; }      // only 6-bit values are valid inside a packet
            switch (st)
            {
            case Idle: break;
            case AddrMsb: addr = b << 6; st = AddrLsb; break;
            case AddrLsb: addr |= b; st = Instance; break;
            case Instance: inst = b; st = DataMsb; break;
            case DataMsb: data = b << 6; st = DataLsb; break;
            case DataLsb:
                data |= b;
                if (addr == 0 && inst == 0)              // first wideband in the chain
                {
                    WbReading r;
                    r.lambda = (data / 3.75 + 68.0) / 100.0;
                    r.afr = r.lambda * 14.7;
                    out.push_back(r);
                }
                st = AddrMsb;                            // next sensor in the same packet
                break;
            }
        }
    }
};

#endif // WBPARSERS_H
