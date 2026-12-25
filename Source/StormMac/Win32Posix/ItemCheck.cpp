// Win32Posix: one item as LoadFromSaveData (D2Common/Items/Items.cpp) reads it from a version 0x60 save, every read bounded.
// The build looks for the next include to leave d2_platform.h out of this unit (_reads_host in cmake/*-modern.cmake).
#if 0
#include "Source/StormMac/Win32Posix/Win32PosixHost.h"
#endif
#if !defined(_WIN32)

#include "Source/StormMac/Win32Posix/ItemCheck.h"

#include <algorithm>

namespace Win32Posix::Check {

namespace {

constexpr uint32_t kIdentified = 0x10;
constexpr uint32_t kSocketed = 0x800;
constexpr uint32_t kEar = 0x10000;
constexpr uint32_t kCompact = 0x200000;
constexpr uint32_t kPersonal = 0x1000000;
constexpr uint32_t kCrude = 0x2000000;
constexpr uint32_t kRuneword = 0x4000000;

enum Mode { kStored = 0, kWorn = 1, kBelt = 2, kGround = 3, kCursor = 4, kDropped = 5, kInItem = 6 };
enum Quality { kLow = 1, kNormal, kSuperior, kMagic, kSet, kRare, kUnique, kCrafted, kTampered };
enum Type { kGold = 4, kPlayerBodyPart = 7, kCharm = 13, kBook = 18, kScroll = 22, kBodyPart = 40, kWeapon = 45, kArmor = 50, kSocketFiller = 53 };

constexpr uint32_t kEarCode = 0x20726165;
constexpr uint32_t kIdentifyScroll = 0x20637369;  // the game takes the second book for it
constexpr int kInventoryPages = 6;  // the last is the shared stash's, in whose file it stays on the item; a character has none (GridOf)
constexpr int kBodySlots = 13;
constexpr int kNoUnique = 0xFFF;
constexpr int kMostSockets = 6;         // CalcRunewordByItem has room for six
constexpr size_t kLongestName = 15;
constexpr uint32_t kListEnd = 0x1FF;
constexpr size_t kLargestSent = 0xFC - 0xD;  // SendItemUnitEx halts above this
constexpr size_t kLargestWhole = 0x400;      // DuplicateFromSerializedData's buffer, with what sits in the sockets

enum Stat {
    kArmorClass = 31, kDurability = 72, kMaxDurability = 73, kPoison = 57, kClassSkills = 83, kState = 98, kAura = 151, kReanimate = 155, kHitVsType = 179, kDamageVsType = 180, kSkillTab = 188,
    kNumSockets = 194, kPoisonCount = 326, kQuestDifficulty = 356,
};

struct Bits {
    const uint8_t* p;
    size_t nEnd;
    size_t nAt = 0;
    bool bShort = false;

    uint32_t Read(int nBits) {
        if (nBits < 0 || nBits > 32 || nEnd - nAt < (size_t)nBits) {
            bShort = true;
            return 0;
        }
        uint32_t n = 0;
        for (int i = 0; i < nBits; i++, nAt++) {
            n |= (uint32_t)(p[nAt >> 3] >> (nAt & 7) & 1) << i;
        }
        return n;
    }
};

struct Parsed {
    ItemFacts facts;
    uint32_t nFlags;
    int nQuality;
    int nFilled;        // how many items follow for its sockets
    uint32_t nSockets;
    uint32_t nBook;     // what the game takes for its book: its first magic suffix
    size_t nBits;       // in the item as the game makes it anew, which can be longer than the file's
    size_t nNotSent;    // of these, what other players don't get
};

class Reader {
public:
    Reader(const uint8_t* pBytes, size_t nBytes, const TableRows& t, Fault* pFault)
        : m_b{pBytes, std::min(nBytes, kLargestWhole) * 8}, m_nBytes(nBytes), m_t(t), m_pFault(pFault) {}

    bool Run(ItemFacts* pFacts) {
        Parsed top;
        if (!One(false, &top)) {
            return false;
        }
        const ItemRow& row = m_t.aItems[top.facts.nRow];
        if (top.nFilled > 0) {
            const uint32_t kNeeded = kIdentified | kSocketed;
            if ((top.nFlags & kNeeded) != kNeeded || !row.bHasInv || top.nFilled > (int)top.nSockets) {
                return Bad("item sockets filled");
            }
        }
        int aFillers[kMostSockets] = {};
        size_t nFillerBytes = 0;
        for (int i = 0; i < top.nFilled; i++) {
            Parsed filler;
            if (!One(true, &filler)) {
                return false;
            }
            aFillers[i] = filler.facts.nRow;
            nFillerBytes += (filler.nBits + 7) / 8;
            top.facts.bExpansion |= filler.facts.bExpansion;
        }
        bool bRuneword = false;
        const size_t nGivenBits = Runeword(top, aFillers, &bRuneword);
        if (!(top.nFlags & kRuneword)) {
            top.nBits += nGivenBits;
        } else if (!bRuneword) {
            return Bad("item runeword");
        }
        const bool bLies = top.facts.nMode == kGround || top.facts.nMode == kDropped;
        const size_t nOnGround = bLies ? 0 : 32 - 15;
        if (!FitsSent(top, nOnGround) || (top.nBits + nOnGround + 7) / 8 + nFillerBytes > kLargestWhole) {
            return Bad("item size");
        }
        top.facts.nBytes = m_b.nAt / 8;
        if (pFacts) {
            *pFacts = top.facts;
        }
        return true;
    }

private:
    bool Bad(const char* szRule) {
        if (m_pFault) {
            bool bCut = m_b.bShort;
            const char* szCut = m_nBytes > kLargestWhole ? "item size" : "item cut short";
            *m_pFault = {bCut ? szCut : szRule, m_b.nAt / 8};
        }
        return false;
    }

    static bool FitsSent(const Parsed& item, size_t nMore = 0) { return (item.nBits - item.nNotSent + nMore + 7) / 8 <= kLargestSent; }

    bool One(bool bFiller, Parsed* pItem) {
        *pItem = {};
        m_nAdded = 0;
        const size_t nStart = m_b.nAt;
        ItemFacts& f = pItem->facts;
        f.nPage = -1;
        if (m_b.Read(16) != 0x4D4A) {
            return Bad("item mark");
        }
        pItem->nFlags = m_b.Read(32);
        if (pItem->nFlags & kCrude) {
            return Bad("item flags");
        }
        if (!Place(bFiller, &f)) {
            return false;
        }
        const bool bCompact = (pItem->nFlags & kCompact) != 0;
        const bool bEar = (pItem->nFlags & kEar) != 0;
        if (bCompact && bEar) {
            f.nCode = kEarCode;
            if (!Ear()) {
                return false;
            }
        } else {
            f.nCode = m_b.Read(32);
        }
        f.nRow = m_t.FindItem(f.nCode);
        if (f.nRow < 0 || m_b.bShort) {
            return Bad("item code");
        }
        const ItemRow& row = m_t.aItems[f.nRow];
        f.nWidth = row.nWidth;
        f.nHeight = row.nHeight;
        f.bExpansion = row.nVersion >= 100;
        if (bCompact != row.bCompact || bEar != (f.nCode == kEarCode) || (bCompact && (pItem->nFlags & (kRuneword | kSocketed)))) {
            return Bad("item flags");
        }
        if (!(bCompact ? Simple(row, bEar) : Full(row, bEar, pItem))) {
            return false;
        }
        if (m_b.bShort) {
            return Bad("item cut short");
        }
        if (bFiller && (!m_t.IsA(row, kSocketFiller) || !(pItem->nFlags & kIdentified) || (pItem->nFlags & kRuneword) || pItem->nFilled != 0)) {
            return Bad("item in a socket");
        }
        pItem->nBits = m_b.nAt - nStart + m_nAdded;
        pItem->nNotSent = 16 + 1 + (bCompact ? 0 : 32) + (m_bRealm ? 96 : 0);
        if (!FitsSent(*pItem)) {
            return Bad("item size");
        }
        m_b.nAt = (m_b.nAt + 7) / 8 * 8;
        f.nSockets = (int)pItem->nSockets;
        return true;
    }

    // What the games since 1.08 write. For older items (0) the game uses a table too short for all properties.
    static bool IsVersion(uint32_t n) { return n == 1 || n == 2 || n == 100 || n == 101; }

    bool Place(bool bFiller, ItemFacts* pFacts) {
        if (!IsVersion(m_b.Read(10))) {
            return Bad("item version");
        }
        pFacts->nMode = (int)m_b.Read(3);
        if (pFacts->nMode > kInItem || bFiller != (pFacts->nMode == kInItem)) {
            return Bad("item mode");
        }
        if (pFacts->nMode == kGround || pFacts->nMode == kDropped) {
            pFacts->nX = (int)m_b.Read(16);
            pFacts->nY = (int)m_b.Read(16);
            return true;
        }
        int nBodyLoc = (int)m_b.Read(4);
        pFacts->nX = (int)m_b.Read(4);
        pFacts->nY = (int)m_b.Read(4);
        int nPage = (int)m_b.Read(3) - 1;
        if (pFacts->nMode == kWorn) {
            pFacts->nBodyLoc = nBodyLoc;
            if (nBodyLoc < 1 || nBodyLoc >= kBodySlots) {
                return Bad("item body slot");
            }
        }
        if (pFacts->nMode == kStored) {
            pFacts->nPage = nPage;
            if (nPage < 0 || nPage >= kInventoryPages) {
                return Bad("item page");
            }
        }
        return true;
    }

    bool Name() {
        size_t nLength = 0;
        int nMarks = 0;
        while (char c = (char)m_b.Read(7)) {
            bool bLetter = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
            nMarks += bLetter ? 0 : 1;
            if ((!bLetter && ((c != '-' && c != '_') || nLength == 0 || nMarks > 1)) || ++nLength > kLongestName) {
                return Bad("item name");
            }
        }
        return nLength > 0 || Bad("item name");
    }

    bool Ear() {
        uint32_t nClass = m_b.Read(3);
        m_b.Read(7);
        return nClass < 7 ? Name() : Bad("item ear");
    }

    void Gold() { m_b.Read(m_b.Read(1) ? 32 : 12); }

    void Realm() {
        m_bRealm = m_b.Read(1) != 0;
        if (m_bRealm) {
            m_b.Read(32);
            m_b.Read(32);
            m_b.Read(32);
        }
    }

    bool Simple(const ItemRow& row, bool bEar) {
        if (!bEar && m_t.IsA(row, kGold)) {
            Gold();
        }
        if (row.bQuest && row.bQuestDifficulty) {
            m_b.Read(m_t.aStats[kQuestDifficulty].nSaveBits);
        }
        Realm();
        return row.nCode != kIdentifyScroll || m_t.nBooks > 1 || Bad("item book");
    }

    int64_t Saved(int nStat) {
        const StatRow& row = m_t.aStats[nStat];
        return (int64_t)m_b.Read(row.nSaveBits) - row.nSaveAdd;
    }

    bool Affix(size_t nLast, uint32_t* pnAffix = nullptr) {
        const uint32_t n = m_b.Read(11);
        if (pnAffix) {
            *pnAffix = n;
        }
        return n <= nLast || Bad("item affix");
    }

    bool Full(const ItemRow& row, bool bEar, Parsed* pItem) {
        pItem->nFilled = (int)m_b.Read(3);
        m_b.Read(32);
        const int nLevel = (int)m_b.Read(7);
        pItem->nQuality = (int)m_b.Read(4);
        const uint32_t nPictures = m_t.aTypes[row.nType].nPictures;
        if (m_b.Read(1) == 0) {
            m_nAdded += nPictures > 0 ? 3 : 0;  // the game picks one itself
        } else if (m_b.Read(3) >= std::max<uint32_t>(nPictures, 1)) {
            return Bad("item picture");
        }
        if (m_b.Read(1) && !Affix(m_t.nAutoMagic)) {
            return false;
        }
        if (!QualityPart(row, pItem->nQuality, &pItem->nBook)) {
            return false;
        }
        if ((m_t.IsA(row, kScroll) || m_t.IsA(row, kBook)) && pItem->nBook >= m_t.nBooks) {
            return Bad("item book");
        }
        if (pItem->nFlags & kRuneword) {
            m_b.Read(16);
        }
        if (bEar ? !Ear() : (pItem->nFlags & kPersonal) && !Name()) {
            return false;
        }
        Realm();
        if (m_t.IsA(row, kArmor)) {
            Saved(kArmorClass);
        }
        if (m_t.IsA(row, kArmor) || m_t.IsA(row, kWeapon)) {
            if (Saved(kMaxDurability) != 0) {
                Saved(kDurability);
            }
        } else if (m_t.IsA(row, kGold)) {
            Gold();
        }
        if (row.bStackable) {
            m_b.Read(9);
        }
        if (pItem->nFlags & kSocketed) {
            pItem->nSockets = m_b.Read(m_t.aStats[kNumSockets].nSaveBits);
            if (pItem->nSockets < 1 || (int)pItem->nSockets > MostSockets(row, nLevel)) {
                return Bad("item sockets");
            }
        }
        uint32_t nSetLists = pItem->nQuality == kSet ? m_b.Read(5) : 0;
        if (!Properties()) {
            return false;
        }
        for (int i = 0; i < 5; i++) {
            if ((nSetLists >> i & 1) && !Properties()) {
                return false;
            }
        }
        return !(pItem->nFlags & kRuneword) || Properties();
    }

    // As SetSocketCount.
    int MostSockets(const ItemRow& row, int nLevel) {
        const uint8_t* aMost = m_t.aTypes[row.nType].aMaxSockets;
        int nByType = nLevel <= 25 ? aMost[0] : nLevel <= 40 ? aMost[1] : aMost[2];
        return std::min({kMostSockets, row.nWidth * row.nHeight, (int)row.nGemSockets, nByType});
    }

    bool QualityPart(const ItemRow& row, int nQuality, uint32_t* pnBook) {
        switch (nQuality) {
            case kLow:
                return m_b.Read(3) < m_t.nLowQualities || Bad("item quality number");
            case kSuperior:
                return m_b.Read(3) < m_t.nQualities || Bad("item quality number");
            case kNormal:
                if (m_t.IsA(row, kCharm) && !Affix(m_b.Read(1) ? m_t.nMagicPrefixes : m_t.nMagicSuffixes)) {
                    return false;
                }
                if (m_t.IsA(row, kBodyPart) && !m_t.IsA(row, kPlayerBodyPart) && m_b.Read(10) >= m_t.aBaseMonsters.size()) {
                    return Bad("item monster");
                }
                if (m_t.IsA(row, kScroll) || m_t.IsA(row, kBook)) {
                    *pnBook = m_b.Read(5);
                }
                return true;
            case kMagic:
                return Affix(m_t.nMagicPrefixes) && Affix(m_t.nMagicSuffixes, pnBook);
            case kSet:
                return m_b.Read(12) < m_t.nSetItems || Bad("item set");
            case kUnique: {
                uint32_t nUnique = m_b.Read(12);
                return nUnique < m_t.nUniques || nUnique == kNoUnique || Bad("item unique");
            }
            case kRare:
            case kCrafted:
            case kTampered:
                for (int i = 0; i < 2; i++) {
                    if (m_b.Read(8) > m_t.nRareNames) {
                        return Bad("item rare name");
                    }
                }
                for (int i = 0; nQuality != kTampered && i < 3; i++) {
                    if ((m_b.Read(1) && !Affix(m_t.nMagicPrefixes)) || (m_b.Read(1) && !Affix(m_t.nMagicSuffixes, i == 0 ? pnBook : nullptr))) {
                        return false;
                    }
                }
                return true;
        }
        return Bad("item quality");
    }

    // The game looks things up by these numbers; a state not meant for items, as "player body", makes it wait forever.
    bool ParamOk(int nStat, uint32_t nRead) {
        const uint32_t n = (uint16_t)nRead;
        switch (m_t.aStats[nStat].nEncode) {
            case 1:
                return n < m_t.nSkills;
            case 2:
            case 3:
                return n >> 6 < m_t.nSkills;
        }
        switch (nStat) {
            case kClassSkills:
                return n < 7;
            case kAura:
                return n < m_t.nSkills;
            case kState:
                return n < m_t.abItemStates.size() && m_t.abItemStates[n];
            case kReanimate:
                return n < m_t.aBaseMonsters.size();
            case kHitVsType:
            case kDamageVsType:
                return n < m_t.nMonsterTypes;
            case kSkillTab:
                return n >> 3 < 7 && (n & 7) < 3;
        }
        return true;
    }

    bool Properties() {
        int64_t nLast = -1;
        for (;;) {
            const uint32_t nStat = m_b.Read(9);
            if (m_b.bShort) {
                return Bad("item cut short");
            }
            if (nStat == kListEnd) {
                return true;
            }
            if (nStat >= m_t.aStats.size() || m_t.aStats[nStat].nSaveBits == 0 || nStat == kNumSockets) {
                return Bad("item property");
            }
            uint32_t nParam = 0;
            const int nTogether = TableRows::Together(nStat);
            if (nTogether > 1) {
                Group((int)nStat, nTogether);
            } else if (nStat <= 3) {
                Saved((int)nStat);
                m_nAdded += (size_t)m_t.aStats[nStat].nSaveParamBits;  // written, but never read
            } else {
                nParam = m_b.Read(m_t.aStats[nStat].nSaveParamBits);
                Saved((int)nStat);
                if (!ParamOk((int)nStat, nParam)) {
                    return Bad("item property's subject");
                }
            }
            const int64_t nOrder = (int64_t)nStat << 32 | nParam;
            if (nOrder <= nLast) {
                return Bad("item property order");
            }
            nLast = nOrder;
        }
    }

    // As SerializeComplexItem writes them back: without the first number each of the others becomes a property of its own.
    void Group(int nStat, int nTogether) {
        const size_t nStart = m_b.nAt;
        bool bFirst = false;
        size_t nAlone = 0;
        for (int i = 0; i < nTogether; i++) {
            const StatRow& row = m_t.aStats[nStat + i];
            const int64_t nValue = Saved(nStat + i);
            const int64_t nShifted = nValue >> row.nShift;
            if (i == 0) {
                bFirst = nShifted != 0;
            } else if (row.nSaveBits > 0 && nShifted != 0 && (!bFirst || nShifted != nValue)) {
                nAlone += 9 + (size_t)row.nSaveParamBits + row.nSaveBits;
            }
        }
        const size_t nInFile = 9 + m_b.nAt - nStart;
        m_nAdded += bFirst ? nAlone : nAlone > nInFile ? nAlone - nInFile : 0;
        if (nStat == kPoison && m_t.aStats[kPoisonCount].nSaveBits > 0) {
            m_nAdded += 9;
        }
    }

    // As CalcRunewordByItem; returns the most bits that the game adds when it makes a runeword of the item. For a word of one
    // rune more than the item has, the game compares the last with whatever lies on its stack, so that one counts too.
    size_t Runeword(const Parsed& item, const int (&aFillers)[kMostSockets], bool* pbIs) const {
        const ItemRow& row = m_t.aItems[item.facts.nRow];
        if (item.nQuality >= kMagic || row.bQuest || item.nFilled == 0 || item.nFilled != (int)item.nSockets) {
            return 0;
        }
        size_t nMost = 0;
        for (const RuneRow& rune : m_t.aRunes) {
            int n = 0;
            while (n < kMostSockets && rune.aRunes[n] > 0 && n < item.nFilled && rune.aRunes[n] == aFillers[n]) {
                n++;
            }
            auto EndsAt = [&rune](int i) { return i >= kMostSockets || rune.aRunes[i] <= 0; };
            if (n != item.nFilled || (!EndsAt(n) && !EndsAt(n + 1))) {
                continue;
            }
            auto IsOneOf = [&](const int* pTypes, int nTypes) {
                for (int i = 0; i < nTypes && pTypes[i] != 0; i++) {
                    if (m_t.IsA(row, pTypes[i])) {
                        return true;
                    }
                }
                return false;
            };
            if (!IsOneOf(rune.aNotTypes, 3) && IsOneOf(rune.aTypes, 6)) {
                *pbIs |= EndsAt(n);
                nMost = std::max(nMost, rune.nGivenBits);
            }
        }
        return nMost;
    }

    Bits m_b;
    size_t m_nBytes;
    const TableRows& m_t;
    Fault* m_pFault;
    bool m_bRealm = false;
    size_t m_nAdded = 0;  // bits the game adds to the one being read
};

}  // namespace

bool CheckItem(const uint8_t* pBytes, size_t nBytes, const ItemTables& tables, ItemFacts* pFacts, Fault* pFault) {
    return Reader(pBytes, nBytes, tables.Rows(), pFault).Run(pFacts);
}

}  // namespace Win32Posix::Check
#endif  // !_WIN32
