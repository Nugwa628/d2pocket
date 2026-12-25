// Wi-Fi play: little-endian numbers and short texts, one by one, for WifiWire.cpp and WifiBundle.cpp.
#pragma once

#if D2_WIFI_PLAY

#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

namespace Win32Posix::Wifi {

class ByteWriter {
public:
    explicit ByteWriter(std::vector<uint8_t>* pa) : m_pa(pa) {}
    void U8(uint8_t n) { m_pa->push_back(n); }
    void U16(uint16_t n) { Number(n, 2); }
    void U32(uint32_t n) { Number(n, 4); }
    void U64(uint64_t n) { Number(n, 8); }
    void Raw(const uint8_t* p, size_t n) { m_pa->insert(m_pa->end(), p, p + n); }

private:
    void Number(uint64_t n, int nBytes) {
        for (int i = 0; i < nBytes; i++) {
            m_pa->push_back((uint8_t)(n >> (8 * i)));
        }
    }
    std::vector<uint8_t>* m_pa;
};

// Past the end every number is 0 and Ok() says false from then on.
class ByteReader {
public:
    ByteReader(const uint8_t* p, size_t n) : m_p(p), m_nLeft(n) {}
    uint8_t U8() { return (uint8_t)Number(1); }
    uint16_t U16() { return (uint16_t)Number(2); }
    uint32_t U32() { return (uint32_t)Number(4); }
    uint64_t U64() { return Number(8); }
    void Raw(uint8_t* pTo, size_t n) {
        if (Has(n) && n != 0) {
            memcpy(pTo, m_p, n);
            m_p += n;
            m_nLeft -= n;
        }
    }
    bool Ok() const { return m_bOk; }
    size_t Left() const { return m_nLeft; }

private:
    bool Has(size_t n) {
        m_bOk = m_bOk && n <= m_nLeft;
        return m_bOk;
    }
    uint64_t Number(size_t nBytes) {
        uint8_t a[8] = {};
        Raw(a, nBytes);
        uint64_t n = 0;
        for (size_t i = nBytes; i-- > 0;) {
            n = n << 8 | a[i];
        }
        return n;
    }
    const uint8_t* m_p;
    size_t m_nLeft;
    bool m_bOk = true;
};

}  // namespace Win32Posix::Wifi

#endif
