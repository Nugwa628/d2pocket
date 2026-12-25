// Made-up tables and a made-up character for the tests of SaveCheck.h: nothing in here comes from a game file.
#pragma once

#include <stdint.h>
#include <string.h>

#include <array>
#include <map>
#include <string>
#include <utility>
#include <vector>

#include "Source/StormMac/Win32Posix/SaveCheck.h"

namespace SaveCheckMade {

using Bytes = std::vector<uint8_t>;
using Files = std::map<std::string, Bytes>;

inline uint32_t Code(const char* sz) { return (uint32_t)(uint8_t)sz[0] | (uint32_t)(uint8_t)sz[1] << 8 | (uint32_t)(uint8_t)sz[2] << 16 | (uint32_t)(uint8_t)sz[3] << 24; }

class MadeTable {
public:
    MadeTable(size_t nRows, size_t nRowSize) : m_nRowSize(nRowSize), m_a(4 + nRows * nRowSize) { Put(&m_a[0], nRows, 4); }
    MadeTable& Set(size_t nRow, size_t nAt, int64_t n, int nBytes) {
        Put(&m_a[4 + nRow * m_nRowSize + nAt], (uint64_t)n, nBytes);
        return *this;
    }
    operator Bytes() const { return m_a; }

private:
    static void Put(uint8_t* p, uint64_t n, int nBytes) {
        for (int i = 0; i < nBytes; i++) {
            p[i] = (uint8_t)(n >> (8 * i));
        }
    }
    size_t m_nRowSize;
    Bytes m_a;
};

struct MadeItemRow {
    const char* szCode;
    int nType, nWidth, nHeight, nSockets;
    bool bCompact, bStackable, bTwoHanded, bOneOrTwo, bQuest;
    int nVersion;
};

constexpr MadeItemRow kWeapons[] = {
    {"swd ", 30, 1, 3, 3, false, false, false, false, false, 0}, {"stf ", 26, 1, 4, 0, false, false, true, false, false, 0},
    {"bow ", 27, 2, 3, 0, false, false, true, false, false, 0},  {"clw ", 67, 1, 3, 0, false, false, false, false, false, 0},
    {"bsw ", 30, 1, 4, 0, false, false, true, true, false, 0},
};
constexpr MadeItemRow kArmor[] = {
    {"hlm ", 37, 2, 2, 6, false, false, false, false, false, 0}, {"shd ", 2, 2, 2, 0, false, false, false, false, false, 0},
    {"new ", 37, 2, 2, 0, false, false, false, false, false, 100}, {"arm ", 3, 2, 3, 6, false, false, false, false, false, 0},
};
constexpr MadeItemRow kMisc[] = {
    {"jew ", 58, 1, 1, 0, false, false, false, false, false, 0}, {"r01 ", 74, 1, 1, 0, true, false, false, false, false, 0},
    {"r02 ", 74, 1, 1, 0, true, false, false, false, false, 0},  {"hp1 ", 9, 1, 1, 0, true, false, false, false, false, 0},
    {"ear ", 7, 1, 1, 0, true, false, false, false, false, 0},   {"gld ", 4, 1, 1, 0, true, false, false, false, false, 0},
    {"cha ", 13, 1, 1, 0, false, false, false, false, false, 0}, {"tbk ", 18, 1, 2, 0, false, true, false, false, false, 0},
    {"aqv ", 5, 1, 3, 0, false, true, false, false, false, 0},   {"rin ", 10, 1, 1, 0, false, false, false, false, false, 0},
    {"qst ", 39, 1, 1, 0, true, false, false, false, true, 0},   {"hrt ", 40, 1, 1, 0, false, false, false, false, false, 0},
    {"big ", 9, 2, 2, 0, true, false, false, false, false, 0},   {"njw ", 58, 1, 1, 0, false, false, false, false, false, 100},
    {"isc ", 22, 1, 1, 0, true, false, false, false, false, 0},  {"wid ", 9, 2, 1, 0, true, false, false, false, false, 0},
    {"tal ", 9, 1, 2, 0, true, false, false, false, false, 0},
};

inline const MadeItemRow* FindMade(uint32_t nCode) {
    for (const MadeItemRow& r : kWeapons) if (Code(r.szCode) == nCode) return &r;
    for (const MadeItemRow& r : kArmor) if (Code(r.szCode) == nCode) return &r;
    for (const MadeItemRow& r : kMisc) if (Code(r.szCode) == nCode) return &r;
    return nullptr;
}

template <size_t N>
Bytes ItemTable(const MadeItemRow (&aRows)[N]) {
    MadeTable t(N, 0x1A8);
    for (size_t i = 0; i < N; i++) {
        const MadeItemRow& r = aRows[i];
        t.Set(i, 0x80, Code(r.szCode), 4).Set(i, 0xF6, r.nVersion, 2).Set(i, 0x10F, r.nWidth, 1).Set(i, 0x110, r.nHeight, 1);
        t.Set(i, 0x11C, r.bTwoHanded, 1).Set(i, 0x11E, r.nType, 2).Set(i, 0x12A, r.bQuest, 1).Set(i, 0x12B, r.bQuest, 1);
        t.Set(i, 0x132, r.bStackable, 1).Set(i, 0x137, r.nSockets > 0, 1).Set(i, 0x138, r.nSockets, 1);
        t.Set(i, 0x13D, r.bOneOrTwo, 1).Set(i, 0x143, r.bCompact, 1);
    }
    return t;
}

struct MadeStat {
    int nId, nSaveBits, nSaveAdd, nParamBits, nCharBits;
    int nEncode = 0;
};

constexpr MadeStat kStats[] = {
    {0, 8, 32, 0, 10},  {1, 7, 32, 0, 10},  {2, 7, 32, 0, 10},   {3, 7, 32, 0, 10},   {6, 0, 0, 0, 21},    {7, 9, 32, 0, 21},
    {12, 0, 0, 0, 7},   {13, 0, 0, 0, 32},  {14, 0, 0, 0, 25},   {15, 0, 0, 0, 25},   {17, 9, 0, 0, 0},    {18, 9, 0, 0, 0},
    {31, 11, 10, 0, 0}, {48, 8, 0, 0, 0},   {49, 9, 0, 0, 0},    {50, 6, 0, 0, 0},    {51, 10, 0, 0, 0},   {52, 8, 0, 0, 0},
    {53, 9, 0, 0, 0},   {54, 8, 0, 0, 0},   {55, 9, 0, 0, 0},    {56, 8, 0, 0, 0},    {57, 10, 0, 0, 0},   {58, 10, 0, 0, 0},
    {59, 9, 0, 0, 0},   {72, 9, 0, 0, 0},   {73, 8, 0, 0, 0},    {83, 3, 0, 3, 0},    {97, 6, 0, 9, 0, 1},    {98, 1, 0, 8, 0},
    {107, 3, 0, 9, 0, 1},  {151, 5, 0, 9, 0},  {155, 7, 0, 10, 0},  {179, 9, 0, 10, 0},  {180, 9, 0, 10, 0},  {188, 3, 0, 16, 0},
    {194, 4, 0, 0, 0},  {195, 7, 0, 16, 0, 2}, {201, 7, 0, 16, 0, 2}, {204, 16, 0, 16, 0, 3}, {260, 7, 0, 16, 0, 2},
    {261, 6, 0, 9, 0, 1}, {356, 2, 0, 0, 0},
};

inline const MadeStat* FindStat(int nId) {
    for (const MadeStat& s : kStats) if (s.nId == nId) return &s;
    return nullptr;
}

constexpr int kSkills = 100;
constexpr int kClassSkills = 5;
constexpr int kIronGolem = 90;  // here the last skill of class 1, in place of 9
constexpr int kStates = 10, kItemState = 9;
constexpr int kMonsterTypes = 12;
constexpr int kMonsters = 600;
constexpr int kSuffixes = 10, kPrefixes = 12, kAutoMagic = 5, kRareNames = 13;
constexpr int kUniques = 9, kSets = 8, kBooks = 3, kQualities = 4;

inline Files MakeTables() {
    Files a;
    MadeTable types(80, 0xE4);
    struct { int nType, nParent, nSlot1, nSlot2, nShoots, nQuiver, nSockets, nBeltable; } const aTypes[] = {
        {2, 50, 4, 5, 0, 0, 0, 0},  {3, 50, 3, 3, 0, 0, 6, 0},   {4, 0, 0, 0, 0, 0, 0, 0},    {5, 0, 4, 5, 0, 27, 0, 0}, {7, 40, 0, 0, 0, 0, 0, 0},
        {9, 0, 0, 0, 0, 0, 0, 1},   {10, 0, 6, 7, 0, 0, 0, 0},   {26, 45, 4, 5, 0, 0, 0, 0}, {27, 45, 4, 5, 5, 0, 0, 0},
        {30, 45, 4, 5, 0, 0, 3, 0}, {37, 50, 1, 1, 0, 0, 3, 0},  {58, 53, 0, 0, 0, 0, 0, 0}, {67, 45, 4, 5, 0, 0, 0, 0},
        {74, 53, 0, 0, 0, 0, 0, 0},
    };
    for (const auto& t : aTypes) {
        types.Set(t.nType, 4, t.nParent, 2).Set(t.nType, 0xA, t.nSlot1, 1).Set(t.nType, 0xB, t.nSlot2, 1);
        types.Set(t.nType, 0xC, t.nShoots, 2).Set(t.nType, 0xE, t.nQuiver, 2).Set(t.nType, 0x19, t.nBeltable, 1);
        types.Set(t.nType, 0x1A, t.nSockets, 1).Set(t.nType, 0x1B, t.nSockets, 1).Set(t.nType, 0x1C, t.nSockets, 1);
    }
    types.Set(10, 0x23, 5, 1).Set(58, 0x23, 6, 1);
    a["itemtypes.bin"] = types;
    a["montype.bin"] = MadeTable(kMonsterTypes, 0xC);
    MadeTable stats(357, 0x144);
    for (const MadeStat& s : kStats) {
        stats.Set(s.nId, 0xA, s.nCharBits, 1).Set(s.nId, 0x19, s.nSaveBits, 1).Set(s.nId, 0x1C, s.nSaveAdd, 4).Set(s.nId, 0x24, s.nParamBits, 4).Set(s.nId, 0x30, s.nEncode, 1);
    }
    a["itemstatcost.bin"] = stats;
    a["states.bin"] = MadeTable(kStates, 0x3C);
    MadeTable skills(kSkills, 0x23C);
    for (int i = 0; i < kSkills; i++) {
        skills.Set(i, 0xC, i == kIronGolem ? 1 : i < 7 * kClassSkills && i != 9 ? i / kClassSkills : 0xFF, 1).Set(i, 300, 20, 2);
    }
    a["skills.bin"] = skills;
    a["weapons.bin"] = ItemTable(kWeapons);
    a["armor.bin"] = ItemTable(kArmor);
    a["misc.bin"] = ItemTable(kMisc);
    a["magicsuffix.bin"] = MadeTable(kSuffixes, 0x90);
    a["magicprefix.bin"] = MadeTable(kPrefixes, 0x90);
    a["automagic.bin"] = MadeTable(kAutoMagic, 0x90);
    a["raresuffix.bin"] = MadeTable(6, 0x48);
    a["rareprefix.bin"] = MadeTable(7, 0x48);
    a["uniqueitems.bin"] = MadeTable(kUniques, 0x14C);
    a["setitems.bin"] = MadeTable(kSets, 0x1B8);
    a["books.bin"] = MadeTable(kBooks, 0x20);
    a["qualityitems.bin"] = MadeTable(kQualities, 0x70);
    a["lowqualityitems.bin"] = MadeTable(kQualities, 0x22);
    const int nRune1 = (int)(std::size(kWeapons) + std::size(kArmor)) + 1;
    MadeTable runes(2, 0x120);
    runes.Set(0, 0x86, 50, 2).Set(0, 0x98, nRune1, 4).Set(0, 0x9C, nRune1 + 1, 4);
    runes.Set(1, 0x80, 1, 1).Set(1, 0x86, 50, 2).Set(1, 0x92, 2, 2).Set(1, 0x98, nRune1, 4).Set(1, 0x9C, nRune1 + 1, 4);
    // Property 1 gives strength and a state: the second runeword brings kItemState, a cube recipe the state before it.
    runes.Set(1, 0xB0, 1, 4).Set(1, 0xB4, kItemState, 4).Set(1, 0xC0, 0, 4).Set(1, 0xC4, 7, 4);
    a["runes.bin"] = runes;
    a["properties.bin"] = MadeTable(2, 0x2E).Set(1, 0x18, 1, 1).Set(1, 0x19, 24, 1).Set(1, 0x20, 0, 2).Set(1, 0x22, 98, 2);
    // The paladin starts with a thing of the expansion.
    MadeTable classes(7, 0xC4);
    for (int i = 0; i < 7; i++) {
        classes.Set(i, 0x5C, Code("swd "), 4).Set(i, 0x61, 1, 1).Set(i, 0x64, Code("new "), 4).Set(i, 0x69, i == 3, 1);
    }
    a["charstats.bin"] = classes;
    a["gems.bin"] = MadeTable(1, 0xC0);
    a["cubemain.bin"] = MadeTable(1, 0x148).Set(0, 0xB8, 1, 4).Set(0, 0xBC, kItemState - 1, 2);
    MadeTable experience(101, 0x20);
    for (int i = 0; i < 7; i++) {
        experience.Set(0, 4 * i, 99, 4);
    }
    a["experience.bin"] = experience;
    MadeTable monsters(kMonsters, 0x1A8);
    for (int i = 0; i < kMonsters; i++) {
        monsters.Set(i, 2, i, 2);
    }
    a["monstats.bin"] = monsters;
    a["hireling.bin"] = MadeTable(3, 0x118).Set(0, 8, 271, 4).Set(1, 0, 100, 2).Set(1, 4, 1, 4).Set(1, 8, 271, 4).Set(2, 0, 100, 2).Set(2, 4, 2, 4).Set(2, 8, 540, 4);
    MadeTable grids(32, 0xF0);
    for (int i = 0; i < 16; i++) {
        const int nWidth = i == 9 ? 3 : i == 8 || i == 12 ? 6 : 10;
        grids.Set(i, 0x10, nWidth, 1).Set(i, 0x11, i == 12 ? 8 : 4, 1);
    }
    a["inventory.bin"] = grids;
    return a;
}

inline Win32Posix::Check::ReadFile ReadFrom(const Files& aFiles) {
    return [&aFiles](const char* szName, Bytes* pa) {
        auto it = aFiles.find(strrchr(szName, '\\') + 1);
        if (it == aFiles.end()) {
            return Win32Posix::Check::ReadResult::Missing;
        }
        *pa = it->second;
        return Win32Posix::Check::ReadResult::Read;
    };
}

class BitWriter {
public:
    void Put(uint64_t n, int nBits) {
        for (int i = 0; i < nBits; i++, m_nBit++) {
            if (m_nBit % 8 == 0) {
                m_a.push_back(0);
            }
            m_a.back() |= (uint8_t)((n >> i & 1) << (m_nBit % 8));
        }
    }
    void Name(const std::string& s) {
        for (char c : s) {
            Put((uint8_t)c, 7);
        }
        Put(0, 7);
    }
    const Bytes& Get() const { return m_a; }

private:
    Bytes m_a;
    size_t m_nBit = 0;
};

struct Property {
    int nId;
    std::vector<int> aValues;  // as they lie in the file
    int nParam = 0;
};
using Properties = std::vector<Property>;

struct Item {
    const char* szCode = "hlm ";
    uint32_t nMark = 0x4D4A;
    int nVersion = 101;
    uint32_t nFlags = 0x800010;  // saved, identified; compact, ear and the like come by themselves
    int nMode = 0, nSlot = 0, nX = 0, nY = 0, nPage = 0;
    int nFilled = -1;            // -1: as many as there are fillers
    int nLevel = 30, nQuality = 2;
    int nPicture = -1, nAutoMagic = -1;
    std::vector<std::pair<int, int>> aQuality;  // value and width
    int nEarClass = 1;
    std::string sName = "Somebody";
    bool bRealm = false;
    int nMaxDurability = 20;
    int nSockets = 0;
    int nSetLists = 0;
    std::vector<Properties> aLists = {{}};
    std::vector<Item> aFillers;
    bool bNoEnd = false;

    Bytes Write() const {
        const MadeItemRow* pRow = FindMade(Code(szCode));
        const bool bEar = !strcmp(szCode, "ear ");
        const bool bCompact = pRow && pRow->bCompact;
        const int nType = pRow ? pRow->nType : 0;
        const bool bArmor = nType == 37 || nType == 2 || nType == 3;
        const bool bWeapon = nType == 30 || nType == 26 || nType == 27 || nType == 67;
        uint32_t n = nFlags ^ (bCompact ? 0x200000 : 0) ^ (bEar ? 0x10000 : 0) ^ (nSockets > 0 ? 0x800 : 0);
        BitWriter w;
        w.Put(nMark, 16);
        w.Put(n, 32);
        w.Put((uint64_t)nVersion, 10);
        w.Put((uint64_t)nMode, 3);
        if (nMode == 3 || nMode == 5) {
            w.Put((uint64_t)nX, 16);
            w.Put((uint64_t)nY, 16);
        } else {
            w.Put((uint64_t)nSlot, 4);
            w.Put((uint64_t)nX, 4);
            w.Put((uint64_t)nY, 4);
            w.Put((uint64_t)nPage + 1, 3);
        }
        if (bEar) {
            w.Put((uint64_t)nEarClass, 3);
            w.Put(40, 7);
            w.Name(sName);
        } else {
            w.Put(Code(szCode), 32);
        }
        if (bCompact) {
            if (nType == 4) {
                w.Put(1, 1);
                w.Put(70000, 32);
            }
            if (pRow->bQuest) {
                w.Put(1, 2);
            }
            Realm(&w);
            return w.Get();
        }
        w.Put((uint64_t)(nFilled < 0 ? (int)aFillers.size() : nFilled), 3);
        w.Put(0x12345678, 32);
        w.Put((uint64_t)nLevel, 7);
        w.Put((uint64_t)nQuality, 4);
        Maybe(&w, nPicture, 3);
        Maybe(&w, nAutoMagic, 11);
        for (auto [nValue, nBits] : aQuality) {
            w.Put((uint64_t)nValue, nBits);
        }
        if (n & 0x4000000) {
            w.Put(2700, 16);
        }
        if (n & 0x1000000) {
            w.Name(sName);
        }
        Realm(&w);
        if (bArmor) {
            w.Put(50, 11);
        }
        if (bArmor || bWeapon) {
            w.Put((uint64_t)nMaxDurability, 8);
            if (nMaxDurability) {
                w.Put(10, 9);
            }
        }
        if (pRow && pRow->bStackable) {
            w.Put(20, 9);
        }
        if (n & 0x800) {
            w.Put((uint64_t)nSockets, 4);
        }
        if (nQuality == 5) {
            w.Put((uint64_t)nSetLists, 5);
        }
        for (const Properties& aList : aLists) {
            for (const Property& p : aList) {
                const MadeStat* pStat = FindStat(p.nId);
                w.Put((uint64_t)p.nId, 9);
                w.Put((uint64_t)p.nParam, pStat ? pStat->nParamBits : 0);
                for (size_t i = 0; i < p.aValues.size(); i++) {
                    const MadeStat* pOne = FindStat(p.nId + (int)i);
                    w.Put((uint64_t)p.aValues[i], pOne ? pOne->nSaveBits : 0);
                }
            }
            if (!bNoEnd) {
                w.Put(0x1FF, 9);
            }
        }
        Bytes a = w.Get();
        for (const Item& filler : aFillers) {
            Bytes aOne = filler.Write();
            a.insert(a.end(), aOne.begin(), aOne.end());
        }
        return a;
    }

private:
    static void Maybe(BitWriter* pw, int n, int nBits) {
        pw->Put(n >= 0, 1);
        if (n >= 0) {
            pw->Put((uint64_t)n, nBits);
        }
    }
    void Realm(BitWriter* pw) const {
        pw->Put(bRealm, 1);
        if (bRealm) {
            pw->Put(1, 32);
            pw->Put(2, 32);
            pw->Put(0, 32);
        }
    }
};

inline Item At(const char* szCode, int nPage, int nX, int nY) {
    Item i;
    i.szCode = szCode;
    i.nPage = nPage;
    i.nX = nX;
    i.nY = nY;
    return i;
}
inline Item Worn(const char* szCode, int nSlot) {
    Item i;
    i.szCode = szCode;
    i.nMode = 1;
    i.nSlot = nSlot;
    i.nPage = -1;
    return i;
}
inline Item In(const char* szCode) {
    Item i;
    i.szCode = szCode;
    i.nMode = 6;
    i.nPage = -1;
    return i;
}
inline Item InBelt(const char* szCode, int nPlace) {
    Item i;
    i.szCode = szCode;
    i.nMode = 2;
    i.nX = nPlace;
    i.nPage = -1;
    return i;
}

inline uint32_t Checksum(const Bytes& a) {
    uint32_t nSum = 0;
    for (size_t i = 0; i < a.size(); i++) {
        nSum = nSum * 2 + (nSum >> 31) + (i >= 0xC && i < 0x10 ? 0 : a[i]);
    }
    return nSum;
}
inline void Put(Bytes* pa, size_t nAt, uint64_t n, int nBytes) {
    for (int i = 0; i < nBytes; i++) {
        (*pa)[nAt + (size_t)i] = (uint8_t)(n >> (8 * i));
    }
}
// Size and checksum made right again.
inline void Repair(Bytes* pa) {
    if (pa->size() >= 0x10) {
        Put(pa, 8, pa->size(), 4);
        Put(pa, 0xC, Checksum(*pa), 4);
    }
}

struct Save {
    Bytes aHeader;
    Bytes aQuests, aWaypoints, aNpcs;
    std::vector<std::pair<int, uint32_t>> aStats = {{0, 30}, {6, 2560}, {12, 40}, {13, 4000000}, {14, 1234}, {15, 99999}};
    bool bStatsEnd = true;
    uint16_t nStatsMark = 0x6667;
    Bytes aSkills = {'i', 'f', 1, 2, 3, 4, 20};
    std::vector<Item> aItems;
    uint16_t nItemsMark = 0x4D4A;
    int nBodies = 0;
    std::vector<Item> aBody;
    bool bExpansion = true;
    std::string sMercenary = "jf", sGolem = "kf";
    bool bMercenary = false;
    std::vector<Item> aMercenary;
    int nGolem = 0;
    std::vector<Item> aGolem;
    Bytes aTail;
    bool bNeverPlayed = false;

    Save() {
        aHeader.resize(0x14F);
        Put(&aHeader, 0, 0xAA55AA55, 4);
        Put(&aHeader, 4, 0x60, 4);
        memcpy(&aHeader[0x14], "Some-body", 9);
        aHeader[0x24] = 0x20;
        aHeader[0x28] = 1;
        aHeader[0x29] = 0x10;
        aHeader[0x2A] = kClassSkills;
        aHeader[0x2B] = 40;
        Put(&aHeader, 0x2C, 0x5F000000, 4);
        for (size_t nAt = 0x38; nAt < 0x78; nAt += 4) {
            Put(&aHeader, nAt, 0xFFFF, 2);
        }
        aHeader[0xA8] = 0x81;
        Put(&aHeader, 0xAB, 0x11223344, 4);
        aQuests.resize(0x12A);
        Put(&aQuests, 0, 0x216F6F57, 4);
        Put(&aQuests, 4, 6, 4);
        Put(&aQuests, 8, 0x12A, 2);
        aWaypoints.resize(0x50);
        Put(&aWaypoints, 0, 0x5357, 2);
        Put(&aWaypoints, 2, 1, 4);
        Put(&aWaypoints, 6, 0x50, 2);
        Put(&aWaypoints, 8, 0x102, 2);
        Put(&aWaypoints, 0x20, 0x101, 2);
        aNpcs.resize(0x34);
        Put(&aNpcs, 0, 0x7701, 2);
        Put(&aNpcs, 2, 0x34, 2);
    }

    void HireMercenary(int nId) {
        bMercenary = true;
        Put(&aHeader, 0xB3, 77, 4);
        Put(&aHeader, 0xB9, (uint64_t)nId, 2);
        Put(&aHeader, 0xBB, 1000, 4);
    }

    // Size and checksum are always right.
    Bytes Write() const {
        Bytes a = aHeader;
        auto Add = [&](const auto& aMore) { a.insert(a.end(), aMore.begin(), aMore.end()); };
        auto AddItems = [&](const std::vector<Item>& aList, uint16_t nMark) {
            Add(Bytes{(uint8_t)nMark, (uint8_t)(nMark >> 8), (uint8_t)aList.size(), (uint8_t)(aList.size() >> 8)});
            for (const Item& item : aList) {
                Add(item.Write());
            }
        };
        if (!bNeverPlayed) {
            Add(aQuests);
            Add(aWaypoints);
            Add(aNpcs);
            Add(Bytes{(uint8_t)nStatsMark, (uint8_t)(nStatsMark >> 8)});
            BitWriter w;
            for (auto [nId, nValue] : aStats) {
                const MadeStat* pStat = FindStat(nId);
                w.Put((uint64_t)nId, 9);
                w.Put(nValue, pStat ? pStat->nCharBits : 0);
            }
            if (bStatsEnd) {
                w.Put(0x1FF, 9);
            }
            Add(w.Get());
            if (bStatsEnd) {
                Add(aSkills);
                AddItems(aItems, nItemsMark);
                Add(Bytes{'J', 'M', (uint8_t)nBodies, 0});
                if (nBodies > 0) {
                    Add(Bytes(12));
                    AddItems(aBody, 0x4D4A);
                }
                if (bExpansion) {
                    Add(sMercenary);
                    if (bMercenary) {
                        AddItems(aMercenary, 0x4D4A);
                    }
                    Add(sGolem);
                    a.push_back((uint8_t)nGolem);
                    for (const Item& item : aGolem) {
                        Add(item.Write());
                    }
                }
            }
        }
        Add(aTail);
        Repair(&a);
        return a;
    }
};

// Something of everything.
inline Save FullSave() {
    Save s;
    Item helm = Worn("hlm ", 1);
    helm.nSockets = 2;
    helm.nFlags |= 0x4000000;
    helm.aFillers = {In("r01 "), In("r02 ")};
    helm.aLists = {{{0, {35}}}, {{7, {60}}, {17, {20, 20}}, {54, {1, 2, 3}}, {195, {5}, 4 << 6 | 3}}};
    s.aItems.push_back(helm);
    Item sword = Worn("swd ", 4);
    sword.nQuality = 6;
    sword.aQuality = {{1, 8}, {kRareNames, 8}, {1, 1}, {kPrefixes, 11}, {1, 1}, {kSuffixes, 11}, {0, 1}, {0, 1}, {1, 1}, {1, 11}, {0, 1}};
    sword.aLists = {{{48, {1, 2}}, {50, {3, 4}}, {52, {5, 6}}, {57, {7, 8, 9}}, {83, {1}, 0}, {83, {1}, 6}, {107, {2}, 99}, {204, {500}, 99 << 6 | 1}}};
    s.aItems.push_back(sword);
    s.aItems.push_back(Worn("shd ", 5));
    Item ring = Worn("rin ", 6);
    ring.nQuality = 7;
    ring.nPicture = 4;
    ring.aQuality = {{0xFFF, 12}};
    ring.aLists = {{{97, {1}, 5}, {98, {1}, 9}, {151, {1}, 6}, {155, {1}, 599}, {179, {1}, 11}, {180, {1}, 11}, {188, {1}, 6 << 3 | 2}, {201, {1}, 64}}};
    s.aItems.push_back(ring);
    s.aItems.push_back(InBelt("hp1 ", 0));
    s.aItems.push_back(InBelt("hp1 ", 15));
    s.aItems.push_back(At("ear ", 0, 0, 0));
    s.aItems.push_back(At("qst ", 0, 1, 0));
    s.aItems.push_back(At("gld ", 0, 2, 0));
    Item charm = At("cha ", 0, 3, 0);
    charm.aQuality = {{1, 1}, {kPrefixes, 11}};
    s.aItems.push_back(charm);
    charm.nX = 4;
    charm.aQuality = {{0, 1}, {kSuffixes, 11}};
    s.aItems.push_back(charm);
    Item book = At("tbk ", 0, 5, 0);
    book.aQuality = {{2, 5}};
    s.aItems.push_back(book);
    Item heart = At("hrt ", 0, 6, 0);
    heart.aQuality = {{599, 10}};
    s.aItems.push_back(heart);
    Item set = At("hlm ", 4, 4, 6);
    set.nQuality = 5;
    set.aQuality = {{kSets - 1, 12}};
    set.nSetLists = 0x12;
    set.aLists = {{}, {{0, {1}}}, {{1, {1}}}};
    set.nFlags |= 0x1000000;
    set.sName = "Some_one";
    set.bRealm = true;
    s.aItems.push_back(set);
    Item magic = At("swd ", 3, 2, 1);
    magic.nQuality = 4;
    magic.nAutoMagic = kAutoMagic;
    magic.aQuality = {{kPrefixes, 11}, {kSuffixes, 11}};
    magic.nMaxDurability = 0;
    s.aItems.push_back(magic);
    Item low = At("swd ", 4, 0, 0);
    low.nQuality = 1;
    low.aQuality = {{3, 3}};
    s.aItems.push_back(low);
    low.nX = 1;
    low.nQuality = 3;
    s.aItems.push_back(low);
    Item tampered = At("jew ", 4, 2, 0);
    tampered.nQuality = 9;
    tampered.aQuality = {{1, 8}, {2, 8}};
    s.aItems.push_back(tampered);
    Item cursor = At("jew ", -1, 0, 0);
    cursor.nMode = 4;
    s.aItems.push_back(cursor);
    s.nBodies = 1;
    s.aBody = {Worn("hlm ", 1), At("jew ", 0, 9, 3)};
    s.HireMercenary(1);
    s.aMercenary = {Worn("bow ", 4), Worn("aqv ", 5)};
    s.nGolem = 1;
    s.aGolem = {Worn("swd ", 4)};
    s.aGolem[0].nMode = 3;
    return s;
}

}  // namespace SaveCheckMade
