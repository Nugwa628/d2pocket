// An item as the host sends it (0x9C, 0x9D), looked through before the original's readers take it (D2Common/Items/Items.cpp). Ours, not reconstructed.
#include "Source/D2Client/Game/HostMessages.h"

#if D2_WIFI_PLAY

#include <cstring>

#include "Source/D2Common/D2Common.h"
#include "Source/D2Common/D2Common.globals.h"
#include "Source/D2Common/D2UnitStrc.h"
#include "Source/D2Common/DataTbls/ItemTbls.h"
#include "Source/D2Common/Items/Items.h"
#include "Source/D2Lang/StrTable/strtable.h"
#include "Source/Fog/BitBuffer.h"
#include "Source/StormMac/Win32Posix/ItemTables.h"

namespace D2Client::GAME::HostMessages {

namespace {

namespace Tbls = D2Common::DATATBLS::ItemTbls;

constexpr int kItemModes = 7;
constexpr int kLastPage = 5;  // the shared stash
constexpr int kClasses = 7;
constexpr int kSkillTabs = 3;
constexpr int kLongestName = 100;  // letters; the description keeps 256 for both lines

const D2DataTableTxtStrc& Tables() { return *D2Common::ITEMS::Items::sgptDataTable; }

struct Bits {
    D2BitBufferStrc b;
    int left;

    Bits(const uint8_t* p, int nBytes) : left(nBytes * 8) { Fog::BitBuffer::InitBitBuffer(&b, const_cast<uint8_t*>(p), nBytes); }
    uint32_t Read(int nBits) {
        left -= nBits;
        return left < 0 ? 0 : Fog::BitBuffer::ReadUnsigned(&b, nBits);
    }
    bool IsCut() const { return left < 0; }
};

class Reader {
public:
    Reader(const uint8_t* p, int nBytes, HostItem* pItem) : m_b(p, nBytes), m_i(*pItem) {}

    const char* Run() {
        m_i.nFlags = m_b.Read(32);
        m_b.Read(10);
        m_i.nMode = (int)m_b.Read(3);
        m_i.nBodyLoc = 0;
        m_i.nPage = -1;
        if (m_i.nMode == 3 || m_i.nMode == 5) {
            m_i.nX = (int)m_b.Read(16);
            m_i.nY = (int)m_b.Read(16);
        } else {
            m_i.nBodyLoc = (int)m_b.Read(4);
            m_i.nX = (int)m_b.Read(4);
            m_i.nY = (int)m_b.Read(4);
            m_i.nPage = (int)m_b.Read(3) - 1;
        }
        if (m_i.nMode >= kItemModes || m_i.nPage > kLastPage) {
            return "item.place";
        }
        const bool bEar = (m_i.nFlags & ITEMFLAG_BODYPART) != 0;
        const bool bCompact = (m_i.nFlags & ITEMFLAG_COMPACT) != 0;
        uint32_t nCode = 0x20726165;
        if (bCompact && bEar) {
            Ear();
        } else {
            nCode = m_b.Read(32);
        }
        m_i.nClass = Tbls::ItemsConvertItemCodeToItemClassId(nCode);
        m_pRow = m_i.nClass >= 0 ? Tbls::ItemsGetLine(m_i.nClass) : nullptr;
        if (m_b.IsCut() || !m_pRow || (bEar && Tbls::ItemsConvertItemCodeToItemClassId(0x20726165) < 0)) {
            return m_b.IsCut() ? "item.cut" : "item.code";
        }
        if ((m_i.nFlags & ITEMFLAG_RUNEWORD) && (m_i.nFlags & (ITEMFLAG_COMPACT | ITEMFLAG_CRUDE))) {
            return "item.runeword";  // these bytes hold no name; the text of number 0 is a speech
        }
        const char* szWrong = bCompact ? Compact(bEar) : m_i.nFlags & ITEMFLAG_CRUDE ? nullptr : Full(bEar);
        return m_b.IsCut() ? "item.cut" : szWrong;
    }

private:
    bool IsA(eD2ItemTypes eType) const {
        using D2Common::ITEMS::Items::CheckItemTypeEquivalence;
        return CheckItemTypeEquivalence(m_pRow->wType, eType) || (m_pRow->wType2 > 0 && CheckItemTypeEquivalence(m_pRow->wType2, eType));
    }

    // The names end in the reader's own time; one that never does ends with the bytes.
    void Name() {
        while (m_b.Read(7)) {
        }
    }
    void Ear() {
        m_b.Read(3 + 7);
        Name();
    }
    void Gold() { m_b.Read(m_b.Read(1) ? 32 : 12); }

    const D2ItemStatCostTxt* Stat(int n) const { return n < Tables().nTxtItemStatCostSize ? Tables().pTxtItemStatCost + n : nullptr; }
    int64_t Saved(int n) {
        const D2ItemStatCostTxt* pStat = Stat(n);
        return pStat ? (int64_t)m_b.Read(pStat->saveBits[0]) - pStat->saveAdd[0] : 0;
    }

    const char* Compact(bool bEar) {
        if (!bEar && IsA(ITEMTYPE_Gold)) {
            Gold();
        }
        if (m_pRow->bQuest && m_pRow->bQuestDiffCheck) {
            Saved(UNITSTAT_questitemdifficulty);
        }
        return nullptr;
    }

    bool IsPrefix(uint32_t n) const {
        const D2MagicAffixTableStrc* p = Tbls::MagicAffixesGetTableInfo();
        return n <= (uint32_t)(p->pAutoMagicStart - p->pPrefixStart);
    }
    bool IsSuffix(uint32_t n) const {
        const D2MagicAffixTableStrc* p = Tbls::MagicAffixesGetTableInfo();
        return n <= (uint32_t)(p->pPrefixStart - p->pTable);
    }

    const char* Quality(int nQuality) {
        const bool bKnown = (m_i.nFlags & ITEMFLAG_IDENTIFIED) != 0;
        switch (nQuality) {
            case QUALITY_LOW:
                return m_b.Read(3) < (uint32_t)Tbls::LowQualityItemsGetTableInfo()->nSize ? nullptr : "item.quality";
            case QUALITY_SUPERIOR:
                return m_b.Read(3) < (uint32_t)Tbls::QualityItemsGetTableInfo()->nSize ? nullptr : "item.quality";
            case QUALITY_NORMAL:
                if (IsA(ITEMTYPE_Charm) && bKnown && !(m_b.Read(1) ? IsPrefix(m_b.Read(11)) : IsSuffix(m_b.Read(11)))) {
                    return "item.affix";
                }
                if (IsA(ITEMTYPE_BodyPart) && !IsA(ITEMTYPE_PlayerBodyPart) && m_b.Read(10) >= (uint32_t)Tables().nTxtMonStatsSize) {
                    return "item.monster";
                }
                if ((IsA(ITEMTYPE_Scroll) || IsA(ITEMTYPE_Book)) && !Tbls::BooksGetLine(m_b.Read(5))) {
                    return "item.book";
                }
                return nullptr;
            case QUALITY_MAGIC: {
                const bool bPrefix = !bKnown || IsPrefix(m_b.Read(11));
                return bPrefix && (!bKnown || IsSuffix(m_b.Read(11))) ? nullptr : "item.affix";
            }
            case QUALITY_SET:
                return !bKnown || m_b.Read(12) < (uint32_t)Tables().nTxtSetItemsSize ? nullptr : "item.set";
            case QUALITY_UNIQUE:
                m_b.Read(bKnown ? 12 : 0);
                return nullptr;
            case QUALITY_RARE:
            case QUALITY_CRAFTED:
            case QUALITY_TAMPERED:
                for (int i = 0; bKnown && i < 2; i++) {
                    if (m_b.Read(8) > (uint32_t)Tbls::RareAffixesGetTableInfo()->nSize) {
                        return "item.affix";
                    }
                }
                for (int i = 0; nQuality != QUALITY_TAMPERED && i < 3; i++) {
                    if ((m_b.Read(1) && !IsPrefix(m_b.Read(11))) || (m_b.Read(1) && !IsSuffix(m_b.Read(11)))) {
                        return "item.affix";
                    }
                }
                return nullptr;
        }
        return "item.quality";
    }

    const char* Full(bool bEar) {
        m_b.Read(3 + 7);
        const int nQuality = (int)m_b.Read(4);
        const D2ItemTypesTxt* pType = Tables().pTxtItemTypes + m_pRow->wType;
        if (m_b.Read(1) && (int)m_b.Read(3) >= (pType->varinvgfx > 1 ? pType->varinvgfx : 1)) {
            return "item.picture";
        }
        const D2MagicAffixTableStrc* pAffixes = Tbls::MagicAffixesGetTableInfo();
        if (m_b.Read(1) && (int64_t)m_b.Read(11) > pAffixes->nSize - (pAffixes->pAutoMagicStart - pAffixes->pTable)) {
            return "item.affix";
        }
        if (const char* szWrong = Quality(nQuality)) {
            return szWrong;
        }
        const bool bRuneword = (m_i.nFlags & ITEMFLAG_RUNEWORD) != 0;
        if (bRuneword && !IsName((uint16_t)m_b.Read(16))) {
            return "item.runeword";
        }
        if (bEar) {
            Ear();
        } else if (m_i.nFlags & ITEMFLAG_PLAYERNAME) {
            Name();
        }
        if (IsA(ITEMTYPE_AnyArmor) || IsA(ITEMTYPE_Weapon)) {
            if (IsA(ITEMTYPE_AnyArmor)) {
                Saved(UNITSTAT_armorclass);
            }
            if (Saved(UNITSTAT_maxdurability) != 0) {
                Saved(UNITSTAT_durability);
            }
        } else if (IsA(ITEMTYPE_Gold)) {
            Gold();
        }
        m_b.Read(m_pRow->bStackable ? 9 : 0);
        if (m_i.nFlags & ITEMFLAG_SOCKETED) {
            m_b.Read(Stat(UNITSTAT_item_numsockets)->saveBits[0]);
        }
        if (!(m_i.nFlags & ITEMFLAG_IDENTIFIED)) {
            return nullptr;
        }
        uint32_t nLists = (nQuality == QUALITY_SET ? m_b.Read(5) : 0) << 1 | 1 | (bRuneword ? 1u << 6 : 0);
        for (; nLists; nLists >>= 1) {
            if ((nLists & 1) && !Properties()) {
                return "item.property";
            }
        }
        return nullptr;
    }

    // What the game later looks up by a property's parameter.
    bool IsParam(int nStat, uint32_t n) const {
        switch (Stat(nStat)->encode) {
            case 1:
                return n < (uint32_t)Tables().nTxtSkillsCount;
            case 2:
            case 3:
                return n >> Tables().nChargedSkillLevelBits < (uint32_t)Tables().nTxtSkillsCount;
        }
        switch (nStat) {
            case UNITSTAT_item_addclassskills:
                return n < kClasses;
            case UNITSTAT_item_aura:
                return n < (uint32_t)Tables().nTxtSkillsCount;
            case UNITSTAT_state:
                return n < (uint32_t)Tables().nTxtStatesSize;
            case UNITSTAT_item_reanimate:
                return n < (uint32_t)Tables().nTxtMonStatsSize;
            case UNITSTAT_attack_vs_montype:
            case UNITSTAT_damage_vs_montype:
                return n < (uint32_t)Tables().nTxtMonTypeSize;
            case UNITSTAT_item_addskill_tab:
                return n >> 3 < kClasses && (n & 7) < kSkillTabs;
        }
        return true;
    }

    bool Properties() {
        for (int nLast = -1;;) {
            const int nStat = (int)m_b.Read(9);
            if (nStat == 0x1ff || m_b.IsCut()) {
                return true;
            }
            const int nTogether = Win32Posix::Check::TableRows::Together((uint32_t)nStat);
            // Strength twice in a row is how the original knows a broken item.
            if (!Stat(nStat + nTogether - 1) || (nStat == UNITSTAT_strength && nLast == nStat)) {
                return false;
            }
            nLast = nStat;
            if (nTogether > 1 || nStat <= UNITSTAT_vitality) {
                for (int i = 0; i < nTogether; i++) {
                    Saved(nStat + i);
                }
                continue;
            }
            const int nParamBits = Stat(nStat)->saveParamBits;
            if (nParamBits > 0 && !IsParam(nStat, (uint16_t)m_b.Read(nParamBits))) {
                return false;
            }
            Saved(nStat);
        }
    }

    Bits m_b;
    HostItem& m_i;
    const D2ItemsTxt* m_pRow = nullptr;
};

}  // namespace

bool IsName(uint16_t nText) {
    const uint16_t* pwsz = D2Lang::StrTable::strtable::GetLocaleString(nText);
    for (int i = 0; pwsz && i <= kLongestName; i++) {
        if (!pwsz[i]) {
            return true;
        }
    }
    return !pwsz;
}

const char* WrongItem(const uint8_t* pStream, int nBytes, HostItem* pItem) { return Reader(pStream, nBytes, pItem).Run(); }

}  // namespace D2Client::GAME::HostMessages

#endif  // D2_WIFI_PLAY
