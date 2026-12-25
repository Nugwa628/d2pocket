// A made-up .d2s of 1.14d's own version for the tests: a header the importer takes, and bytes after it.
#pragma once

#include <stdint.h>

#include <string>

namespace TestSave {

struct Save {
    std::string sName;
    uint32_t nSaved = 100;       // 0x30
    uint32_t nMade = 0;          // 0x2C: the game keeps it only until the first save
    int nLevel = 42;
    int nClass = 1;
    uint32_t nStatus = 0x20;     // 1: never played, 4: hardcore, 8: died, 0x20: expansion
    uint32_t nSkill = 0;         // on the first hotkey
    size_t nSize = 1000;         // of one that played
};

inline void Set(std::string* ps, size_t nAt, uint32_t n, int nBytes) {
    for (int i = 0; i < nBytes; i++) {
        (*ps)[nAt + static_cast<size_t>(i)] = static_cast<char>(n >> i * 8 & 0xFF);
    }
}

inline void Seal(std::string* ps) {
    Set(ps, 0x08, static_cast<uint32_t>(ps->size()), 4);
    Set(ps, 0x0C, 0, 4);
    uint32_t n = 0;
    for (const char c : *ps) {
        n = (n << 1 | n >> 31) + static_cast<uint8_t>(c);
    }
    Set(ps, 0x0C, n, 4);
}

inline std::string Make(const Save& t) {
    std::string s((t.nStatus & 1) ? 0x14F : t.nSize, '\0');
    for (size_t i = 0x14F; i < s.size(); i++) {
        s[i] = static_cast<char>(i * 37 + static_cast<size_t>(t.nLevel));
    }
    Set(&s, 0, 0xAA55AA55, 4);
    Set(&s, 4, 0x60, 4);
    t.sName.copy(&s[0x14], 15);
    Set(&s, 0x24, t.nStatus, 4);
    Set(&s, 0x28, static_cast<uint32_t>(t.nClass), 1);
    Set(&s, 0x2A, 30, 1);
    Set(&s, 0x2B, static_cast<uint32_t>(t.nLevel), 1);
    Set(&s, 0x2C, t.nMade, 4);
    Set(&s, 0x30, t.nSaved, 4);
    Set(&s, 0x38, t.nSkill, 2);
    Seal(&s);
    return s;
}

}  // namespace TestSave
