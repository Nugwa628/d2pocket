// Win32Posix: this phone's own copy of the item tables (ItemTables.h).
#if !defined(_WIN32)

#include "Source/StormMac/Win32Posix/ItemTables.h"

#include <string.h>

#include <algorithm>

#include "Source/StormMac/Win32Posix/PhoneSetupInternal.h"

namespace Win32Posix::Check {

namespace {

// The files InitTxtFiles opens, in its order. List and order are part of the data checksum: a change parts old and new.
const char* const kFiles[] = {
    "EXCEL\\compcode.bin", "EXCEL\\itemtypes.bin", "EXCEL\\montype.bin", "EXCEL\\pettype.bin", "EXCEL\\overlay.bin",
    "EXCEL\\itemstatcost.bin", "EXCEL\\properties.bin", "EXCEL\\missiles.bin", "EXCEL\\misscode.bin",
    "EXCEL\\states.bin", "EXCEL\\skills.bin", "EXCEL\\skilldesc.bin", "EXCEL\\skillscode.bin",
    "EXCEL\\skilldesccode.bin", "EXCEL\\charstats.bin", "EXCEL\\arena.bin", "EXCEL\\chartemplate.bin",
    "EXCEL\\weapons.bin", "EXCEL\\armor.bin", "EXCEL\\misc.bin", "EXCEL\\itemscode.bin", "EXCEL\\magicsuffix.bin",
    "EXCEL\\magicprefix.bin", "EXCEL\\automagic.bin", "EXCEL\\raresuffix.bin", "EXCEL\\rareprefix.bin",
    "EXCEL\\uniqueitems.bin", "EXCEL\\sets.bin", "EXCEL\\setitems.bin", "EXCEL\\gems.bin", "EXCEL\\books.bin",
    "EXCEL\\qualityitems.bin", "EXCEL\\lowqualityitems.bin", "EXCEL\\runessrv.txt", "EXCEL\\runessrv.bin",
    "EXCEL\\runessrv.xls", "EXCEL\\runes.bin", "EXCEL\\itemratio.bin", "EXCEL\\gamble.bin", "EXCEL\\plrtype.bin",
    "EXCEL\\plrmode.bin", "EXCEL\\monmode.bin", "EXCEL\\objtype.bin", "EXCEL\\objmode.bin", "EXCEL\\composit.bin",
    "EXCEL\\armtype.bin", "EXCEL\\experience.bin", "AnimData.d2", "EXCEL\\uniquetitle.bin", "EXCEL\\uniqueprefix.bin",
    "EXCEL\\uniquesuffix.bin", "EXCEL\\uniqueappellation.bin", "EXCEL\\monlvl.bin", "EXCEL\\treasureclassex.bin",
    "EXCEL\\monstats2.bin", "EXCEL\\monprop.bin", "EXCEL\\monsounds.bin", "EXCEL\\monseq.bin", "EXCEL\\monstats.bin",
    "EXCEL\\monumod.bin", "EXCEL\\superuniques.bin", "EXCEL\\monpreset.bin", "EXCEL\\hireling.bin", "EXCEL\\npc.bin",
    "EXCEL\\monequip.bin", "EXCEL\\levels.bin", "EXCEL\\leveldefs.bin", "EXCEL\\lvltypes.bin", "EXCEL\\lvlprest.bin",
    "EXCEL\\lvlwarp.bin", "EXCEL\\lvlmaze.bin", "EXCEL\\lvlsub.bin", "EXCEL\\automap.bin", "EXCEL\\objects.bin",
    "EXCEL\\objgroup.bin", "EXCEL\\shrines.bin", "EXCEL\\inventory.bin", "expfield.d2", "EXCEL\\belts.bin",
    "EXCEL\\monitempercent.bin", "EXCEL\\cubeserver.bin", "EXCEL\\cubeserver.txt", "EXCEL\\cubemain.bin",
    "EXCEL\\difficultylevels.bin",
};

constexpr uint32_t kMissing = 0xFFFFFFFF;  // stands for the size in the checksum
constexpr int kStateStat = 98;
constexpr size_t kIronGolem = 90;  // the loader asks for this skill by its number
constexpr int kPoisonMaxDamage = 58, kIndestructible = 152, kPoisonCount = 326;
constexpr size_t kMaxRows = 0x7FFF;  // the largest table of a known mod has 11477
constexpr size_t kMaxTypes = 0x400;  // squared in aTypeIsA; the largest known mod has 227
constexpr int kLastFixedStat = 356;  // questitemdifficulty, the highest the item format names itself
constexpr size_t kMaxStats = 511;    // 0x1FF ends a list
constexpr int kMaxGridSide = 16;     // a place has 4 bits

// One .bin: a 32-bit number of rows, then rows as 1.14d lays them out on 32 bits.
class Table {
public:
    bool Open(const std::vector<uint8_t>& aBytes, size_t nRowSize, size_t nMinRows, size_t nMaxRows) {
        if (aBytes.size() < 4) {
            return false;
        }
        m_nRows = (size_t)aBytes[0] | (size_t)aBytes[1] << 8 | (size_t)aBytes[2] << 16 | (size_t)aBytes[3] << 24;
        m_nRowSize = nRowSize;
        m_pRows = aBytes.data() + 4;
        return m_nRows >= nMinRows && m_nRows <= nMaxRows && aBytes.size() - 4 == m_nRows * nRowSize;
    }
    size_t Rows() const { return m_nRows; }
    uint8_t U8(size_t nRow, size_t nAt) const { return m_pRows[nRow * m_nRowSize + nAt]; }
    uint16_t U16(size_t nRow, size_t nAt) const { return (uint16_t)(U8(nRow, nAt) | U8(nRow, nAt + 1) << 8); }
    int S16(size_t nRow, size_t nAt) const { return (int16_t)U16(nRow, nAt); }
    uint32_t U32(size_t nRow, size_t nAt) const { return U16(nRow, nAt) | (uint32_t)U16(nRow, nAt + 2) << 16; }
    int S32(size_t nRow, size_t nAt) const { return (int32_t)U32(nRow, nAt); }

private:
    const uint8_t* m_pRows = nullptr;
    size_t m_nRows = 0;
    size_t m_nRowSize = 0;
};

class Loader {
public:
    Loader(const ReadFile& fnRead, TableRows* pRows, std::string* psWhy) : m_fnRead(fnRead), m_r(*pRows), m_psWhy(psWhy) {}

    bool Run(std::array<uint8_t, 32>* paSum) {
        PhoneSetup::Sha256Sum sum;
        for (const char* szFile : kFiles) {
            std::string sName = std::string("DATA\\GLOBAL\\") + szFile;
            std::vector<uint8_t> aBytes;
            const ReadResult eResult = m_fnRead(sName.c_str(), &aBytes);
            if (eResult == ReadResult::Failed || aBytes.size() >= kMissing) {
                return Fail(szFile);
            }
            if (eResult == ReadResult::Missing) {
                aBytes.clear();
            }
            const uint32_t nSize = eResult == ReadResult::Missing ? kMissing : (uint32_t)aBytes.size();
            const uint8_t aSize[4] = {(uint8_t)nSize, (uint8_t)(nSize >> 8), (uint8_t)(nSize >> 16), (uint8_t)(nSize >> 24)};
            sum.Add(sName.c_str(), sName.size() + 1);
            sum.Add(aSize, sizeof(aSize));
            sum.Add(aBytes.data(), aBytes.size());
            if (!Take(szFile, aBytes)) {
                return Fail(szFile);
            }
        }
        auto aEnd = sum.End();
        static_assert(sizeof(aEnd) == 32, "a SHA-256");
        memcpy(paSum->data(), &aEnd, 32);
        return Finish();
    }

private:
    bool Fail(const char* szWhat) {
        if (m_psWhy) {
            *m_psWhy = szWhat;
        }
        return false;
    }

    bool Count(const std::vector<uint8_t>& aBytes, size_t nRowSize, size_t* pnRows) {
        Table t;
        if (!t.Open(aBytes, nRowSize, 1, kMaxRows)) {
            return false;
        }
        *pnRows = t.Rows();
        return true;
    }

    bool Take(const char* szFile, const std::vector<uint8_t>& a) {
        if (strncmp(szFile, "EXCEL\\", 6) != 0) {
            return true;
        }
        const std::string s(szFile + 6);
        if (s == "itemtypes.bin") return Types(a);
        if (s == "montype.bin") return Count(a, 0xC, &m_r.nMonsterTypes);
        if (s == "itemstatcost.bin") return Stats(a);
        if (s == "states.bin") return Count(a, 0x3C, &m_r.nStates);
        if (s == "skills.bin") return Skills(a);
        if (s == "weapons.bin" || s == "armor.bin" || s == "misc.bin") return Items(a);
        if (s == "magicsuffix.bin") return Count(a, 0x90, &m_r.nMagicSuffixes) && Gives(a, 0x90, 0x24, 3);
        if (s == "magicprefix.bin") return Count(a, 0x90, &m_r.nMagicPrefixes) && Gives(a, 0x90, 0x24, 3);
        if (s == "automagic.bin") return Count(a, 0x90, &m_r.nAutoMagic) && Gives(a, 0x90, 0x24, 3);
        if (s == "raresuffix.bin") return Count(a, 0x48, &m_nRareSuffixes);
        if (s == "rareprefix.bin") return Count(a, 0x48, &m_nRarePrefixes);
        if (s == "uniqueitems.bin") return Count(a, 0x14C, &m_r.nUniques) && Gives(a, 0x14C, 0x8C, 12);
        if (s == "setitems.bin") return Count(a, 0x1B8, &m_r.nSetItems) && Gives(a, 0x1B8, 0x88, 19);
        if (s == "books.bin") return Count(a, 0x20, &m_r.nBooks);
        if (s == "qualityitems.bin") return Count(a, 0x70, &m_r.nQualities) && Gives(a, 0x70, 0xC, 2);
        if (s == "lowqualityitems.bin") return Count(a, 0x22, &m_r.nLowQualities);
        if (s == "runes.bin") return Runes(a) && Gives(a, 0x120, 0xB0, 7);
        if (s == "charstats.bin") return FirstThings(a);
        if (s == "gems.bin") return Gives(a, 0xC0, 0x30, 9);
        if (s == "properties.bin") return Properties(a);
        if (s == "cubemain.bin") return Cube(a);
        if (s == "experience.bin") return Experience(a);
        if (s == "monstats.bin") return Monsters(a);
        if (s == "hireling.bin") return Hirelings(a);
        if (s == "inventory.bin") return Grids(a);
        return true;
    }

    // The properties a table puts on an item: 16 bytes each, first which one, then its parameter.
    bool Gives(const std::vector<uint8_t>& a, size_t nRowSize, size_t nFirst, size_t nEntries) {
        Table t;
        if (!t.Open(a, nRowSize, 0, kMaxRows)) {
            return false;
        }
        for (size_t i = 0; i < t.Rows(); i++) {
            for (size_t j = 0; j < nEntries; j++) {
                m_aGiven.emplace_back(t.S32(i, nFirst + 16 * j), t.S32(i, nFirst + 16 * j + 4));
            }
        }
        return true;
    }

    bool FirstThings(const std::vector<uint8_t>& a) {
        Table t;
        if (!t.Open(a, 0xC4, m_r.abClassicStart.size(), kMaxRows)) {
            return false;
        }
        for (size_t i = 0; i < m_aFirstThings.size(); i++) {
            for (size_t nAt = 0x5C; nAt < 0x5C + 10 * 8; nAt += 8) {
                if (t.U8(i, nAt + 5) > 0) {
                    m_aFirstThings[i].push_back(t.U32(i, nAt));
                }
            }
        }
        return true;
    }

    bool Cube(const std::vector<uint8_t>& a) {
        Table t;
        if (!t.Open(a, 0x148, 0, kMaxRows)) {
            return false;
        }
        for (size_t i = 0; i < t.Rows(); i++) {
            for (size_t nOutput = 0; nOutput < 3; nOutput++) {
                for (size_t j = 0; j < 5; j++) {
                    const size_t nAt = 0x64 + 0x54 * nOutput + 12 * j;
                    m_aGiven.emplace_back(t.S32(i, nAt), t.S16(i, nAt + 4));
                }
            }
        }
        return true;
    }

    bool Properties(const std::vector<uint8_t>& a) {
        Table t;
        if (!t.Open(a, 0x2E, 1, kMaxRows)) {
            return false;
        }
        for (size_t i = 0; i < t.Rows(); i++) {
            bool bState = false;
            size_t nBits = 0;
            bool bEnded = false;
            for (size_t j = 0; j < 7; j++) {
                const int nStat = t.S16(i, 0x20 + 2 * j);
                bState |= nStat == kStateStat;
                bEnded |= !IsFunction(t.U8(i, 0x18 + j));
                nBits += bEnded ? 0 : GivenBits(t.U8(i, 0x18 + j), nStat);
            }
            m_abGivesState.push_back(bState);
            m_anGivenBits.push_back(nBits);
        }
        return true;
    }

    // As PROPERTIESFUNCTIONS (D2Common/Items/ItemMods.cpp): the first number without a function ends a property.
    static bool IsFunction(int nFunction) { return (nFunction >= 1 && nFunction <= 24) || nFunction == 36; }

    // The most that one of a property's functions adds to an item's list.
    size_t GivenBits(int nFunction, int nStat) const {
        const size_t nMinDamage = StatBits(21) + StatBits(23) + StatBits(159);
        const size_t nMaxDamage = StatBits(22) + StatBits(24) + StatBits(160);
        switch (nFunction) {
            case 5:
                return nMinDamage;
            case 6:
                return nMaxDamage;
            case 7:
                return std::max(StatBits(17) + StatBits(18), nMaxDamage);
            case 14:  // sockets
            case 23:  // ethereal
                return 0;
            case 15:
                return nStat == 21 ? nMinDamage : StatBits(nStat);
            case 16:
            case 17:
                return nStat == 22 ? nMaxDamage : StatBits(nStat);
            case 20:
                return StatBits(kIndestructible);
        }
        return StatBits(nStat);
    }

    size_t StatBits(int nStat) const {
        if (nStat < 0 || nStat >= (int)m_r.aStats.size() || m_r.aStats[nStat].nSaveBits == 0) {
            return 0;
        }
        size_t nBits = 9 + (size_t)m_r.aStats[nStat].nSaveParamBits;
        for (int i = 0; i < TableRows::Together((uint32_t)nStat); i++) {
            nBits += m_r.aStats[nStat + i].nSaveBits;
        }
        return nBits + (nStat == kPoisonMaxDamage ? StatBits(kPoisonCount) : 0);
    }

    bool Types(const std::vector<uint8_t>& a) {
        Table t;
        if (!t.Open(a, 0xE4, 1, kMaxTypes)) {
            return false;
        }
        const size_t n = t.Rows();
        for (size_t i = 0; i < n; i++) {
            TypeRow row = {};
            row.nShoots = t.S16(i, 0xC);
            row.nQuiver = t.S16(i, 0xE);
            row.nBodyLoc1 = t.U8(i, 0xA);
            row.nBodyLoc2 = t.U8(i, 0xB);
            row.nPictures = t.U8(i, 0x23);
            row.bBeltable = t.U8(i, 0x19) != 0;
            for (int j = 0; j < 3; j++) {
                row.aMaxSockets[j] = t.U8(i, 0x1A + j);
            }
            if (row.nPictures > 6) {
                return false;
            }
            m_r.aTypes.push_back(row);
        }
        m_r.aTypeIsA.assign(n * n, false);
        for (size_t i = 1; i < n; i++) {
            std::vector<size_t> aOpen = {i};
            while (!aOpen.empty()) {
                size_t nType = aOpen.back();
                aOpen.pop_back();
                if (m_r.aTypeIsA[i * n + nType]) {
                    continue;
                }
                m_r.aTypeIsA[i * n + nType] = true;
                int nParent1 = t.S16(nType, 4);
                int nParent2 = nParent1 > 0 ? t.S16(nType, 6) : 0;
                for (int nParent : {nParent1, nParent2}) {
                    if (nParent < 0 || nParent >= (int)n) {
                        return false;
                    }
                    if (nParent > 0) {
                        aOpen.push_back((size_t)nParent);
                    }
                }
            }
        }
        return true;
    }

    bool Stats(const std::vector<uint8_t>& a) {
        Table t;
        if (!t.Open(a, 0x144, kLastFixedStat + 1, kMaxStats)) {
            return false;
        }
        for (size_t i = 0; i < t.Rows(); i++) {
            StatRow row = {t.U8(i, 0x19), t.U8(i, 0xA), t.U8(i, 0xB), t.U8(i, 0x18), t.U8(i, 0x30), t.S32(i, 0x1C), t.S32(i, 0x24)};
            if (row.nShift > 31 || row.nSaveBits > 32 || row.nCharBits > 32 || row.nCharParamBits > 32 || row.nSaveParamBits < 0 ||
                row.nSaveParamBits > 32) {
                return false;
            }
            m_r.aStats.push_back(row);
        }
        return true;
    }

    bool Skills(const std::vector<uint8_t>& a) {
        Table t;
        if (!t.Open(a, 0x23C, 1, kMaxRows)) {
            return false;
        }
        m_r.nSkills = t.Rows();
        m_r.aIronGolem.fill(-1);
        for (size_t i = 0; i < t.Rows(); i++) {
            uint8_t nClass = t.U8(i, 0xC);
            if (nClass < m_r.aClassSkills.size()) {
                if (i == kIronGolem) {
                    m_r.aIronGolem[nClass] = (int)m_r.aClassSkills[nClass].size();
                }
                m_r.aClassSkills[nClass].push_back((uint8_t)std::clamp(t.S16(i, 300), 0, 255));
            }
        }
        for (const auto& aSkills : m_r.aClassSkills) {
            m_r.nClassSkills = std::max(m_r.nClassSkills, aSkills.size());
        }
        return m_r.nClassSkills > 0 && m_r.nClassSkills <= 0xFF;
    }

    bool Items(const std::vector<uint8_t>& a) {
        Table t;
        if (!t.Open(a, 0x1A8, 0, kMaxRows)) {
            return false;
        }
        for (size_t i = 0; i < t.Rows(); i++) {
            ItemRow row = {};
            row.nCode = t.U32(i, 0x80);
            row.nVersion = t.U16(i, 0xF6);
            row.nWidth = t.U8(i, 0x10F);
            row.nHeight = t.U8(i, 0x110);
            row.bTwoHanded = t.U8(i, 0x11C) != 0;
            row.nType = t.S16(i, 0x11E);
            row.nType2 = t.S16(i, 0x120);
            row.bQuest = t.U8(i, 0x12A) != 0;
            row.bQuestDifficulty = t.U8(i, 0x12B) != 0;
            row.bStackable = t.U8(i, 0x132) != 0;
            row.bHasInv = t.U8(i, 0x137) != 0;
            row.nGemSockets = t.U8(i, 0x138);
            row.bOneOrTwoHanded = t.U8(i, 0x13D) != 0;
            row.bCompact = t.U8(i, 0x143) != 0;
            if (row.nType < 0 || row.nType >= (int)m_r.aTypes.size() || row.nType2 >= (int)m_r.aTypes.size()) {
                return false;
            }
            m_r.aItemsByCode.emplace_back(row.nCode, (int)m_r.aItems.size());
            m_r.aItems.push_back(row);
        }
        return true;
    }

    bool Runes(const std::vector<uint8_t>& a) {
        Table t;
        if (!t.Open(a, 0x120, 0, kMaxRows)) {
            return false;
        }
        for (size_t i = 0; i < t.Rows(); i++) {
            if (!t.U8(i, 0x80)) {
                continue;
            }
            RuneRow row;
            for (int j = 0; j < 6; j++) {
                row.aTypes[j] = t.S16(i, 0x86 + 2 * j);
                row.aRunes[j] = t.S32(i, 0x98 + 4 * j);
            }
            for (int j = 0; j < 3; j++) {
                row.aNotTypes[j] = t.S16(i, 0x92 + 2 * j);
            }
            row.nGivenBits = 16 + 9;
            for (size_t j = 0; j < 7 && t.S32(i, 0xB0 + 16 * j) >= 0; j++) {
                const size_t nProperty = (size_t)t.S32(i, 0xB0 + 16 * j);
                row.nGivenBits += nProperty < m_anGivenBits.size() ? m_anGivenBits[nProperty] : 0;
            }
            m_r.aRunes.push_back(row);
        }
        return true;
    }

    bool Experience(const std::vector<uint8_t>& a) {
        Table t;
        if (!t.Open(a, 0x20, 2, kMaxRows)) {
            return false;
        }
        for (size_t i = 0; i < m_r.aMaxLevel.size(); i++) {
            m_r.aMaxLevel[i] = t.U32(0, 4 * i);
            if (m_r.aMaxLevel[i] < 1 || m_r.aMaxLevel[i] >= t.Rows()) {
                return false;
            }
        }
        return true;
    }

    bool Monsters(const std::vector<uint8_t>& a) {
        Table t;
        if (!t.Open(a, 0x1A8, 1, kMaxRows)) {
            return false;
        }
        for (size_t i = 0; i < t.Rows(); i++) {
            m_r.aBaseMonsters.push_back(t.S16(i, 2));
        }
        return true;
    }

    bool Hirelings(const std::vector<uint8_t>& a) {
        Table t;
        if (!t.Open(a, 0x118, 1, kMaxRows)) {
            return false;
        }
        for (size_t i = 0; i < t.Rows(); i++) {
            HirelingRow row = {t.U16(i, 0), t.S32(i, 4), t.S32(i, 8)};
            if (row.nClassId < 0 || row.nClassId >= (int)m_r.aBaseMonsters.size()) {
                return false;
            }
            m_r.aHirelings.push_back(row);
        }
        return true;
    }

    bool Grids(const std::vector<uint8_t>& a) {
        Table t;
        if (!t.Open(a, 0xF0, 0x20, 0x20)) {
            return false;
        }
        for (size_t i = 0; i < 0x10; i++) {
            m_r.aGrids.push_back({t.U8(i, 0x10), t.U8(i, 0x11)});
            if (m_r.aGrids.back().nWidth > kMaxGridSide || m_r.aGrids.back().nHeight > kMaxGridSide) {
                return false;
            }
        }
        return true;
    }

    bool Finish() {
        std::stable_sort(m_r.aItemsByCode.begin(), m_r.aItemsByCode.end(),
                         [](const auto& a, const auto& b) { return a.first < b.first; });
        auto it = std::adjacent_find(m_r.aItemsByCode.begin(), m_r.aItemsByCode.end(),
                                     [](const auto& a, const auto& b) { return a.first == b.first; });
        if (it != m_r.aItemsByCode.end()) {
            return Fail("two items of one code");
        }
        m_r.nRareNames = m_nRareSuffixes + m_nRarePrefixes;
        for (size_t i = 0; i < m_aFirstThings.size(); i++) {
            m_r.abClassicStart[i] = std::all_of(m_aFirstThings[i].begin(), m_aFirstThings[i].end(), [this](uint32_t nCode) {
                const int nItem = m_r.FindItem(nCode);
                return nItem < 0 || m_r.aItems[nItem].nVersion < 100;
            });
        }
        m_r.abItemStates.assign(m_r.nStates, false);
        for (const auto& [nProperty, nParam] : m_aGiven) {
            if (nProperty >= 0 && nProperty < (int)m_abGivesState.size() && m_abGivesState[nProperty] && nParam > 0 && nParam < (int)m_r.nStates) {
                m_r.abItemStates[nParam] = true;
            }
        }
        return true;
    }

    const ReadFile& m_fnRead;
    TableRows& m_r;
    std::string* m_psWhy;
    size_t m_nRareSuffixes = 0;
    size_t m_nRarePrefixes = 0;
    std::vector<std::pair<int, int>> m_aGiven;
    std::vector<bool> m_abGivesState;
    std::vector<size_t> m_anGivenBits;  // by property
    std::array<std::vector<uint32_t>, 7> m_aFirstThings;
};

}  // namespace

bool TableRows::TypeIsA(int nType, int nParent) const {
    const int n = (int)aTypes.size();
    return nType > 0 && nType < n && nParent >= 0 && nParent < n && aTypeIsA[(size_t)nType * n + nParent];
}

bool TableRows::IsA(const ItemRow& item, int nType) const { return TypeIsA(item.nType, nType) || TypeIsA(item.nType2, nType); }

int TableRows::FindItem(uint32_t nCode) const {
    auto it = std::lower_bound(aItemsByCode.begin(), aItemsByCode.end(), nCode,
                               [](const auto& a, uint32_t n) { return a.first < n; });
    return it != aItemsByCode.end() && it->first == nCode ? it->second : -1;
}

int TableRows::Together(uint32_t nStat) {
    switch (nStat) {
        case 17:  // damage in percent
        case 48:  // fire
        case 50:  // lightning
        case 52:  // magic
            return 2;
        case 54:  // cold
        case 57:  // poison
            return 3;
    }
    return 1;
}

ItemTables::ItemTables() : m_pRows(new TableRows()) {}
ItemTables::~ItemTables() = default;

uint32_t ItemTables::StashSum() const {
    uint32_t nHash = 2166136261u;
    const auto Add = [&nHash](uint32_t n) {
        for (int i = 0; i < 4; i++, n >>= 8) {
            nHash = (nHash ^ (n & 0xff)) * 16777619u;
        }
    };
    for (const ItemRow& t : m_pRows->aItems) {
        Add(t.nCode);
        Add(t.bCompact);
    }
    for (const StatRow& t : m_pRows->aStats) {
        Add(t.nSaveBits);
        Add((uint32_t)t.nSaveAdd);
        Add((uint32_t)t.nSaveParamBits);
        Add(t.nEncode);
    }
    return nHash;
}

std::shared_ptr<const ItemTables> ItemTables::Load(const ReadFile& fnRead, std::string* psWhy) {
    try {
        std::shared_ptr<ItemTables> pTables(new ItemTables());
        if (Loader(fnRead, pTables->m_pRows.get(), psWhy).Run(&pTables->m_aSum)) {
            return pTables;
        }
    } catch (...) {
        if (psWhy) {
            *psWhy = "exception";  // short enough to need no memory
        }
    }
    return nullptr;
}

}  // namespace Win32Posix::Check
#endif  // !_WIN32
