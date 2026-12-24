// A made-up archive for the tests: the header, bytes of nothing in particular, 16 empty hash entries and 16 blocks.
#pragma once

#include <stdint.h>
#include <string.h>

#include <string>

namespace TestArchive {

inline void Put32(std::string* ps, size_t nAt, uint32_t n) {
    for (int i = 0; i < 4; i++) {
        (*ps)[nAt + static_cast<size_t>(i)] = static_cast<char>(n >> (8 * i));
    }
}

// Whole, as CheckArchive sees it. nSize: more than 544.
inline std::string Make(size_t nSize, uint32_t nSeed) {
    std::string s(nSize, '\0');
    for (char& c : s) {
        nSeed = nSeed * 1103515245u + 12345u;
        c = static_cast<char>(nSeed >> 16);
    }
    const uint32_t nHashAt = static_cast<uint32_t>(nSize - 512);
    memcpy(&s[0], "MPQ\x1a", 4);
    const uint32_t aHead[] = {32, static_cast<uint32_t>(nSize), 3u << 16, nHashAt, nHashAt + 256, 16, 16};
    for (size_t i = 0; i < 7; i++) {
        Put32(&s, 4 + i * 4, aHead[i]);
    }
    uint32_t aCrypt[0x500], nState = 0x00100001;
    for (uint32_t i = 0; i < 0x500; i++) {
        nState = (nState * 125 + 3) % 0x2AAAAB;
        const uint32_t nHigh = (nState & 0xFFFF) << 16;
        nState = (nState * 125 + 3) % 0x2AAAAB;
        aCrypt[i % 5 * 0x100 + i / 5] = nHigh | (nState & 0xFFFF);
    }
    uint32_t nKey = 0xC3AF3770u, nMix = 0xEEEEEEEEu;
    for (uint32_t i = 0; i < 64; i++) {
        nMix += aCrypt[0x400 + (nKey & 0xFF)];
        Put32(&s, nHashAt + i * 4, 0xFFFFFFFFu ^ (nKey + nMix));
        nKey = ((~nKey << 21) + 0x11111111u) | (nKey >> 11);
        nMix = 0xFFFFFFFFu + nMix + (nMix << 5) + 3;
    }
    return s;
}

}  // namespace TestArchive
