// Win32Posix: a whole .d2s as LoadModernFormat (D2Game/Player/PlayerSave2.cpp) reads it, looked at before the game sees it.
// The build looks for the next include to leave d2_platform.h out of this unit (_reads_host in cmake/*-modern.cmake).
#if 0
#include "Source/StormMac/Win32Posix/Win32PosixHost.h"
#endif
#if !defined(_WIN32)

#include "Source/StormMac/Win32Posix/SaveCheck.h"

#include <algorithm>

#include "Source/D2Headers/D2SaveSize.h"

namespace Win32Posix::Check {

namespace {

constexpr size_t kHeaderSize = 0x14F;
constexpr uint32_t kNeverPlayed = 0x1;
constexpr uint32_t kHardcoreDead = 0x4 | 0x8;  // the loader refuses it
constexpr uint32_t kExpansion = 0x20;
constexpr uint32_t kKnownStatus = 0x1F6D;  // never played, hardcore, dead, expansion, multiplayer, title
constexpr uint32_t kBarbarian = 4;
constexpr uint32_t kDruid = 5;
constexpr uint32_t kAssassin = 6;

enum Mode { kStored = 0, kWorn = 1, kBelt = 2, kCursor = 4 };
enum Page { kInventory = 0, kCube = 3, kStash = 4 };
enum Slot { kRightArm = 4, kLeftArm = 5, kSwapRightArm = 11, kSwapLeftArm = 12, kSlots = 13 };
enum Type { kWeapon = 45, kHandToHand = 67 };
enum Stat { kLevel = 12, kGold = 14, kGoldBank = 15 };
constexpr uint32_t kGoldPerLevel = 10000;
constexpr uint32_t kMostGoldBank = 2500000;
constexpr int kBeltPlaces = 16;  // a place has 4 bits
constexpr uint32_t kMostNames = 0x100;  // LoadMerc puts a number past the table back to the first, but adds in 16 bits

enum class List { Player, Body, Mercenary };

class Reader {
public:
    Reader(const uint8_t* pBytes, size_t nBytes, const ItemTables& tables, SaveFacts* pFacts, Fault* pFault)
        : m_p(pBytes), m_nBytes(nBytes), m_tables(tables), m_t(tables.Rows()), m_pFacts(pFacts), m_pFault(pFault) {}

    bool Run() {
        if (m_nBytes < kHeaderSize || m_nBytes > D2_SAVE_FILE_MAX) {
            return Bad("file size");
        }
        if (!Header()) {
            return false;
        }
        m_nAt = kHeaderSize;
        if ((m_nStatus & kNeverPlayed) && !IsExpansion() && !m_t.abClassicStart[m_nClass]) {
            return Bad("expansion item");
        }
        if (!(m_nStatus & kNeverPlayed) &&
            !(Quests() && Waypoints() && Npcs() && Stats() && Skills() && Items(List::Player) && Body() && Companions())) {
            return false;
        }
        if (m_nAt != m_nBytes) {
            return Bad("bytes left over");
        }
        if (m_pFacts) {
            *m_pFacts = m_facts;
        }
        return true;
    }

private:
    bool Bad(const char* szRule) { return Bad(szRule, m_nAt); }
    bool Bad(const char* szRule, size_t nAt) {
        if (m_pFault) {
            *m_pFault = {szRule, nAt};
        }
        return false;
    }
    bool Has(size_t n) const { return m_nBytes - m_nAt >= n; }
    uint32_t U8(size_t n) const { return m_p[n]; }
    uint32_t U16(size_t n) const { return U8(n) | U8(n + 1) << 8; }
    uint32_t U32(size_t n) const { return U16(n) | U16(n + 2) << 16; }
    bool IsExpansion() const { return (m_nStatus & kExpansion) != 0; }

    // ---- the header ----

    // CalcChecksum of Fog/Save.cpp; its own four bytes count as 0.
    uint32_t Checksum() const {
        uint32_t nSum = 0;
        for (size_t i = 0; i < m_nBytes; i++) {
            nSum = nSum * 2 + (nSum >> 31) + (i >= 0x0C && i < 0x10 ? 0 : m_p[i]);
        }
        return nSum;
    }

    bool Header() {
        if (U32(0) != 0xAA55AA55) return Bad("header mark", 0);
        if (U32(4) != 0x60) return Bad("header version", 4);
        if (U32(8) != m_nBytes) return Bad("header size", 8);
        if (U32(0xC) != Checksum()) return Bad("header checksum", 0xC);
        if (!Name()) return Bad("header name", 0x14);
        m_nStatus = U32(0x24);
        m_nClass = U8(0x28);
        m_nLevel = U8(0x2B);
        if ((m_nStatus & ~kKnownStatus) || (m_nStatus & kHardcoreDead) == kHardcoreDead) return Bad("header status", 0x24);
        if (m_nClass > kAssassin || (m_nClass >= kDruid && !IsExpansion())) return Bad("header class", 0x28);
        if (m_nLevel < 1 || m_nLevel > m_t.aMaxLevel[m_nClass]) return Bad("header level", 0x2B);
        m_facts.nClass = m_nClass;
        m_facts.nLevel = m_nLevel;
        m_facts.nStatus = m_nStatus;
        m_facts.nMade = U32(0x2C);
        m_facts.nSeed = U32(0xAB);
        m_facts.bNeverPlayed = (m_nStatus & kNeverPlayed) != 0;
        if (m_facts.bNeverPlayed) {
            return true;
        }
        if (U32(0x10) > 1) return Bad("header weapon set", 0x10);
        if (U8(0x29) != 0x10 || U8(0x2A) != m_t.nClassSkills) return Bad("header counts", 0x29);
        return HeaderSkills() && Acts() && Mercenary();
    }

    // As the game lets a player type one (CheckCharacterName, CheckCharacterNameCallback).
    bool Name() {
        size_t n = 0;
        int nMarks = 0;
        for (; n < 16 && m_p[0x14 + n]; n++) {
            char c = (char)m_p[0x14 + n];
            if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z')) {
                continue;
            }
            if ((c != '-' && c != '_') || n == 0 || ++nMarks > 1) {
                return false;
            }
        }
        if (n < 2 || n > 15 || m_p[0x14 + n - 1] == '-' || m_p[0x14 + n - 1] == '_') {
            return false;
        }
        m_facts.sName.assign((const char*)m_p + 0x14, n);
        return true;
    }

    // A hotkey can be empty, as can a hand of the second weapon set.
    bool HeaderSkills() {
        for (size_t nAt = 0x38; nAt < 0x88; nAt += 4) {
            const bool bInHand = nAt == 0x78 || nAt == 0x7C;
            const uint32_t nSkill = U16(nAt);
            if ((nSkill & 0xFFF) >= m_t.nSkills && (nSkill != 0xFFFF || bInHand)) {
                return Bad("header skill", nAt);
            }
        }
        return true;
    }

    bool Acts() {
        const uint32_t nActs = IsExpansion() ? 5 : 4;
        for (size_t nAt = 0xA8; nAt < 0xAB; nAt++) {
            const uint32_t n = U8(nAt);
            if (n != 0 && (!(n & 0x80) || (n & 0x7F) >= nActs)) {
                return Bad("header act", nAt);
            }
        }
        return true;
    }

    // As LoadMerc: nothing to load when seed, name and experience are 0.
    bool Mercenary() {
        if (U32(0xB3) == 0 && U16(0xB7) == 0 && U32(0xBB) == 0) {
            return true;
        }
        const int nVersion = IsExpansion() ? 100 : 0;
        const uint32_t nId = U16(0xB9);
        for (const HirelingRow& row : m_t.aHirelings) {
            if (nId < 0x100 && row.nVersion == nVersion && row.nId == (int)nId) {
                m_nMercenary = row.nClassId;
                return U16(0xB7) < kMostNames || Bad("header mercenary", 0xB7);
            }
        }
        return Bad("header mercenary", 0xB9);
    }

    // ---- the parts of one size ----

    bool Quests() {
        if (!Has(0x12A) || U32(m_nAt) != 0x216F6F57 || U32(m_nAt + 4) != 6 || U16(m_nAt + 8) != 0x12A) {
            return Bad("quests");
        }
        m_nAt += 0x12A;
        return true;
    }

    bool Waypoints() {
        if (!Has(0x50) || U16(m_nAt) != 0x5357 || U32(m_nAt + 2) != 1 || U16(m_nAt + 6) != 0x50) {
            return Bad("waypoints");
        }
        for (size_t nAt = m_nAt + 8; nAt < m_nAt + 0x50; nAt += 0x18) {
            const uint32_t nMark = U16(nAt);
            if (nMark != 0x102 && nMark != 0x101 && nMark != 0) {
                return Bad("waypoint mark", nAt);
            }
        }
        m_nAt += 0x50;
        return true;
    }

    bool Npcs() {
        if (!Has(0x34) || U16(m_nAt) != 0x7701 || U16(m_nAt + 2) != 0x34) {
            return Bad("npcs");
        }
        m_nAt += 0x34;
        return true;
    }

    // ---- stats and skills ----

    bool Stats() {
        if (!Has(2) || U16(m_nAt) != 0x6667) {
            return Bad("stats mark");
        }
        const size_t nStart = m_nAt + 2;
        const size_t nEnd = (m_nBytes - nStart) * 8;
        size_t nBit = 0;
        bool bShort = false;
        auto Read = [&](int nBits) {
            uint32_t n = 0;
            if (nEnd - nBit < (size_t)nBits) {
                bShort = true;
                return n;
            }
            for (int i = 0; i < nBits; i++, nBit++) {
                n |= (uint32_t)(m_p[nStart + (nBit >> 3)] >> (nBit & 7) & 1) << i;
            }
            return n;
        };
        int nLast = -1;
        uint32_t nLevel = 0;
        for (;;) {
            const uint32_t nStat = Read(9);
            m_nAt = nStart + nBit / 8;
            if (bShort) return Bad("stats cut short");
            if (nStat == 0x1FF) break;
            if (nStat >= m_t.aStats.size() || m_t.aStats[nStat].nCharBits == 0) return Bad("stats number");
            if ((int)nStat <= nLast) return Bad("stats order");
            nLast = (int)nStat;
            Read(m_t.aStats[nStat].nCharParamBits);
            const uint32_t nValue = Read(m_t.aStats[nStat].nCharBits);
            if (bShort) return Bad("stats cut short");
            if (nStat == kLevel) nLevel = nValue;
            if (nStat == kGold && nValue > m_nLevel * kGoldPerLevel) return Bad("stats gold");
            if (nStat == kGoldBank && nValue > kMostGoldBank) return Bad("stats gold");
        }
        if (nLevel != m_nLevel) return Bad("stats level");
        m_nAt = nStart + (nBit + 7) / 8;
        return true;
    }

    bool Skills() {
        if (!Has(2 + m_t.nClassSkills) || U16(m_nAt) != 0x6669) {
            return Bad("skills");
        }
        m_nAt += 2;
        const auto& aHighest = m_t.aClassSkills[m_nClass];
        for (size_t i = 0; i < m_t.nClassSkills; i++, m_nAt++) {
            if (m_p[m_nAt] > (i < aHighest.size() ? aHighest[i] : 0)) {
                return Bad("skill level");
            }
            m_bIronGolem |= (int)i == m_t.aIronGolem[m_nClass] && m_p[m_nAt] > 0;
        }
        return true;
    }

    // ---- items ----

    // GetInventoryRecordId (D2Common/Units/Units.cpp); -1 for a page where nothing of a character can lie.
    int GridOf(int nPage) const {
        static const int kByClass[] = {0, 1, 2, 3, 4, 14, 15};
        switch (nPage) {
            case kInventory:
                return kByClass[m_nClass];
            case kCube:
                return 9;
            case kStash:
                return IsExpansion() ? 12 : 8;
        }
        return -1;
    }

    bool OneItem(ItemFacts* pItem) {
        Fault fault = {};
        if (!CheckItem(m_p + m_nAt, m_nBytes - m_nAt, m_tables, pItem, &fault)) {
            return Bad(fault.szRule, m_nAt + fault.nAt);
        }
        return true;
    }

    bool Items(List eList) {
        if (!Has(4) || U16(m_nAt) != 0x4D4A) {
            return Bad("items mark");
        }
        const uint32_t nItems = U16(m_nAt + 2);
        m_nAt += 4;
        std::array<std::vector<bool>, 5> aaTaken;
        std::array<const ItemRow*, kSlots> apWorn = {};
        std::array<bool, kBeltPlaces> abBelt = {};
        bool bCursor = false;
        for (uint32_t i = 0; i < nItems; i++) {
            if (bCursor) return Bad("item cursor");
            ItemFacts item;
            if (!OneItem(&item)) {
                return false;
            }
            const ItemRow& row = m_t.aItems[item.nRow];
            if (!IsExpansion() && item.bExpansion) {
                return Bad("expansion item");
            }
            if (eList != List::Player && item.nMode != kWorn && (eList == List::Mercenary || item.nMode != kStored)) {
                return Bad("item place");
            }
            switch (item.nMode) {
                case kStored:
                    if (!Lay(item, &aaTaken)) return false;
                    break;
                case kWorn:
                    if (!Wear(item, row, &apWorn)) return false;
                    break;
                case kBelt:
                    if (row.nWidth != 1 || row.nHeight != 1 || !m_t.aTypes[row.nType].bBeltable || abBelt[item.nX]) {
                        return Bad("item belt");
                    }
                    abBelt[item.nX] = true;
                    break;
                case kCursor:
                    bCursor = true;
                    break;
                default:
                    return Bad("item place");
            }
            m_nAt += item.nBytes;
        }
        if (!CanHoldBoth(apWorn[kRightArm], apWorn[kLeftArm], eList) || !CanHoldBoth(apWorn[kSwapRightArm], apWorn[kSwapLeftArm], eList)) {
            return Bad("item hands");
        }
        return true;
    }

    bool Lay(const ItemFacts& item, std::array<std::vector<bool>, 5>* paaTaken) {
        const int nGrid = GridOf(item.nPage);
        if (nGrid < 0) {
            return Bad("item page");
        }
        const GridSize& grid = m_t.aGrids[nGrid];
        if (item.nWidth < 1 || item.nHeight < 1 || item.nX + item.nWidth > grid.nWidth || item.nY + item.nHeight > grid.nHeight) {
            return Bad("item outside");
        }
        std::vector<bool>& aTaken = (*paaTaken)[item.nPage];
        aTaken.resize((size_t)grid.nWidth * grid.nHeight);
        for (int nY = item.nY; nY < item.nY + item.nHeight; nY++) {
            for (int nX = item.nX; nX < item.nX + item.nWidth; nX++) {
                if (aTaken[nY * grid.nWidth + nX]) {
                    return Bad("items overlap");
                }
                aTaken[nY * grid.nWidth + nX] = true;
            }
        }
        return true;
    }

    // As CheckBodyLocationFit (D2Common/Items/Items.cpp).
    bool Wear(const ItemFacts& item, const ItemRow& row, std::array<const ItemRow*, kSlots>* papWorn) {
        const TypeRow& type = m_t.aTypes[row.nType];
        auto Fits = [&](int nSlot) { return type.nBodyLoc1 == nSlot || type.nBodyLoc2 == nSlot; };
        const bool bSwap = item.nBodyLoc == kSwapRightArm || item.nBodyLoc == kSwapLeftArm;
        if (!Fits(item.nBodyLoc) && !(bSwap && (Fits(kRightArm) || Fits(kLeftArm)))) {
            return Bad("item body slot");
        }
        if ((*papWorn)[item.nBodyLoc]) {
            return Bad("item body slot");
        }
        (*papWorn)[item.nBodyLoc] = &row;
        return true;
    }

    // As sCanDualWieldItems (D2Common/Inventory/Inventory.cpp).
    bool CanHoldBoth(const ItemRow* pA, const ItemRow* pB, List eList) const {
        if (!pA || !pB) {
            return true;
        }
        const TypeRow& a = m_t.aTypes[pA->nType];
        const TypeRow& b = m_t.aTypes[pB->nType];
        if ((a.nShoots > 0 && m_t.IsA(*pB, a.nShoots)) || (b.nShoots > 0 && m_t.IsA(*pA, b.nShoots))) {
            return true;
        }
        if (a.nQuiver > 0 || b.nQuiver > 0) {
            return false;
        }
        const bool bPlayer = eList != List::Mercenary;
        auto TakesBoth = [&](const ItemRow& row) { return row.bTwoHanded && !(bPlayer && m_nClass == kBarbarian && row.bOneOrTwoHanded); };
        if (TakesBoth(*pA) || TakesBoth(*pB)) {
            return false;
        }
        const bool bClaws = m_t.IsA(*pA, kHandToHand) && m_t.IsA(*pB, kHandToHand);
        const bool bWeaponA = m_t.IsA(*pA, kWeapon);
        const bool bWeaponB = m_t.IsA(*pB, kWeapon);
        if (!bWeaponA || !bWeaponB) {
            return bWeaponA || bWeaponB;
        }
        if (bPlayer) {
            return m_nClass == kBarbarian || (m_nClass == kAssassin && bClaws);
        }
        const int nKind = m_t.aBaseMonsters[m_nMercenary];
        return (nKind >= 0x21C && nKind <= 0x21E) || ((nKind == 0x1A1 || nKind == 0x1A2) && bClaws);
    }

    bool Body() {
        if (!Has(4) || U16(m_nAt) != 0x4D4A || U16(m_nAt + 2) > 1) {
            return Bad("body");
        }
        const bool bBody = U16(m_nAt + 2) == 1;
        m_nAt += 4;
        if (!bBody) {
            return true;
        }
        if (!Has(12)) {
            return Bad("body");
        }
        m_nAt += 12;
        return Items(List::Body);
    }

    // The mercenary's things and the golem: only a character of the expansion has these parts.
    bool Companions() {
        if (!IsExpansion()) {
            return true;
        }
        if (!Has(2) || U16(m_nAt) != 0x666A) {
            return Bad("mercenary mark");
        }
        m_nAt += 2;
        if (m_nMercenary >= 0 && !Items(List::Mercenary)) {
            return false;
        }
        if (!Has(3) || U16(m_nAt) != 0x666B || U8(m_nAt + 2) > 1) {
            return Bad("golem");
        }
        const bool bGolem = U8(m_nAt + 2) == 1;
        if (bGolem && !m_bIronGolem) {
            return Bad("golem");  // the loader refuses it, and the game saves none without the skill
        }
        m_nAt += 3;
        ItemFacts item;
        if (bGolem) {
            if (!OneItem(&item)) {
                return false;
            }
            m_nAt += item.nBytes;
        }
        return true;
    }

    const uint8_t* m_p;
    const size_t m_nBytes;
    const ItemTables& m_tables;
    const TableRows& m_t;
    SaveFacts* m_pFacts;
    Fault* m_pFault;
    SaveFacts m_facts = {};
    size_t m_nAt = 0;
    uint32_t m_nStatus = 0;
    uint32_t m_nClass = 0;
    uint32_t m_nLevel = 0;
    int m_nMercenary = -1;  // its monster; -1 without one
    bool m_bIronGolem = false;  // has a point in that skill
};

}  // namespace

bool CheckSave(const uint8_t* pBytes, size_t nBytes, const ItemTables& tables, SaveFacts* pFacts, Fault* pFault) {
    return Reader(pBytes, nBytes, tables, pFacts, pFault).Run();
}

}  // namespace Win32Posix::Check
#endif  // !_WIN32
