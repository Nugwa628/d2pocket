// What lies on which stack tab, and where (SharedStacks.h).
#include "Source/D2Game/Player/SharedStacks.h"

#if !defined(_WIN32) && D2_BACKEND_POSIX

#include <string.h>

#include <array>
#include <mutex>

#include "Source/D2Common/D2Common.h"
#include "Source/D2Common/DataTbls/ItemTbls.h"
#include "Source/D2Common/Items/Items.h"

namespace D2Game::PLAYER::SharedStacks {

namespace {

uint32_t PackCode(const char* szCode) {
    uint8_t a[4] = {' ', ' ', ' ', ' '};
    for (int i = 0; i < 4 && szCode[i] != '\0'; ++i) {
        a[i] = static_cast<uint8_t>(szCode[i]);
    }
    return static_cast<uint32_t>(a[0]) | (static_cast<uint32_t>(a[1]) << 8) | (static_cast<uint32_t>(a[2]) << 16) |
           (static_cast<uint32_t>(a[3]) << 24);
}

StashFile::Code UnpackCode(uint32_t dwCode) {
    return {static_cast<char>(dwCode & 0xffu), static_cast<char>((dwCode >> 8) & 0xffu),
            static_cast<char>((dwCode >> 16) & 0xffu), static_cast<char>((dwCode >> 24) & 0xffu)};
}

bool HasItemType(const D2ItemsTxt& tItem, eD2ItemTypes eWanted) {
    if (D2Common::ITEMS::Items::CheckItemTypeEquivalence(tItem.wType, eWanted) != 0) {
        return true;
    }
    return tItem.wType2 > 0 && D2Common::ITEMS::Items::CheckItemTypeEquivalence(tItem.wType2, eWanted) != 0;
}

// Keys, organs, essences, token, rejuvenation potions, then Median XL 2012's 29 materials (oils with 0xB5, arcane, reagents).
const char* const kMaterialCodes[] = {
    "pk1", "pk2", "pk3", "mbr", "bey", "dhn", "tes", "ceh", "bet", "fed", "toa", "rvs", "rvl",
    "6o\xB5", "2o\xB5", "4o\xB5", "5o\xB5", "1o\xB5", "7o\xB5", "8o\xB5", "0o\xB5", "3o\xB5", "9o\xB5",
    "qus", "qut", "qux", "quy", "qul", "qum",
    "2x5", "2x6", "2x7", "2x8", "2x9", "vic", "mec", "l@l", "m@m", "o@o", "p@p", "q@q", "u@v",
};

// Median XL 2012: 23 elixirs, 18 signets and packs, 14 trophies (0xB5), 20 full shrines (charge 10).
const char* const kMedianCodes[] = {
    "eo7", "eo8", "eo9", "ey1", "ey2", "ey3", "ey4", "ey5", "ey6", "ey7", "ey8", "ey9", "et1",
    "0g7", "0g8", "0g0", "0g1", "0g2", "0g3", "0g4", "0g5", "0g6", "b@b",
    "zkw", "zku", "zkq", "zkx", "zky", "zkr", "zka", "zkb", "zkc", "zkd", "zke", "zkf",
    "quz", "zog", "zoh", "c@c", "!@B", "dog",
    "\xB5" "01", "\xB5" "02", "\xB5" "03", "\xB5" "04", "\xB5" "05", "\xB5" "06", "\xB5" "07",
    "\xB5" "08", "\xB5" "09", "\xB5" "10", "\xB5" "11", "\xB5" "12", "\xB5" "13", "\xB5" "14",
    "A0+", "B0+", "C0+", "D0+", "E0+", "F0+", "G0+", "H0+", "I0+", "J0+",
    "K0+", "L0+", "M0+", "N0+", "O0+", "P0+", "Q0+", "R0+", "S0+", "T0+",
};

// Median XL 2012: 100 Mystic Orbs.
const char* const kOrbCodes[] = {
    "&01", "&02", "&03", "&04", "&45", "&11", "&17", "&18", "&19", "&20",
    "&05", "&06", "&07", "&08", "&09", "&10", "&12", "&13", "&14", "&15",
    "&16", "&41", "&42", "&43", "&44", "&21", "&22", "&23", "&24", "&25",
    "&26", "&27", "&28", "&29", "&30", "&46", "&47", "&48", "&49", "&50",
    "&51", "&52", "&53", "&54", "&55", "&31", "&32", "&33", "&34", "&35",
    "&36", "&37", "&38", "&39", "&40", "&56", "&57", "&58", "&59", "&60",
    "&61", "&62", "&63", "&64", "&65", "&66", "&67", "&68", "&69", "&70",
    "&71", "&72", "&73", "&74", "&75", "&76", "&77", "&78", "&79", "&80",
    "&81", "&82", "&83", "&84", "&85", "&a1", "&a2", "&a3", "&a4", "&a5",
    "&86", "&87", "&88", "&89", "&90", "&91", "&92", "&93", "&94", "&95",
};

const char* const kListedCodes[] = {
    "pk1", "pk2", "pk3", "mbr", "bey", "dhn", "tes", "ceh", "bet", "fed", "toa",
};

struct Lookup {
    StashWire::Tab eTab = StashWire::kTabPersonal;
    int nPlace = -1;
};

struct Cache {
    const D2ItemsTxt* pItems = nullptr;
    int nSize = 0;
    std::array<std::vector<Place>, StashWire::kTabCount> aTabs;
    std::vector<Lookup> aByItem;
};

// Client and server ask from two threads when this program hosts a game.
Cache& Lists() {
    static std::mutex s_tMutex;
    static Cache s_tCache;
    const std::lock_guard<std::mutex> tGuard(s_tMutex);
    D2ItemsTableStrc* pTable = D2Common::DATATBLS::ItemTbls::ItemsGetSize();
    const D2ItemsTxt* pItems = pTable ? pTable->pItems : nullptr;
    const int nSize = (pTable && pItems && pTable->nSize > 0) ? pTable->nSize : 0;
    if (pItems == s_tCache.pItems && nSize == s_tCache.nSize) {
        return s_tCache;
    }

    s_tCache.pItems = pItems;
    s_tCache.nSize = nSize;
    for (auto& aTab : s_tCache.aTabs) {
        aTab.clear();
    }
    s_tCache.aByItem.assign(static_cast<size_t>(nSize), Lookup{});
    if (nSize == 0) {
        return s_tCache;
    }

    auto AddItem = [&](StashWire::Tab eTab, int nId) {
        if (nId < 0 || nId >= nSize || nId > UINT16_MAX || s_tCache.aByItem[static_cast<size_t>(nId)].nPlace >= 0) {
            return;
        }
        auto& aTab = s_tCache.aTabs[eTab];
        const int nPlace = static_cast<int>(aTab.size());
        aTab.push_back({UnpackCode(pItems[nId].dwCode), static_cast<uint16_t>(nId), StashFile::kMaxStack});
        s_tCache.aByItem[static_cast<size_t>(nId)] = {eTab, nPlace};
    };

    for (int i = 0; i < nSize; ++i) {
        if (pItems[i].bCompactSave && HasItemType(pItems[i], ITEMTYPE_Gem)) {
            AddItem(StashWire::kTabGems, i);
        }
    }
    for (int i = 0; i < nSize; ++i) {
        if (pItems[i].bCompactSave && HasItemType(pItems[i], ITEMTYPE_Rune)) {
            AddItem(StashWire::kTabRunes, i);
        }
    }
    for (const char* szCode : kMaterialCodes) {
        const int32_t nId = D2Common::DATATBLS::ItemTbls::ItemsConvertItemCodeToItemClassId(PackCode(szCode));
        AddItem(StashWire::kTabMaterials, nId);
    }
    for (const char* szCode : kMedianCodes) {
        const int32_t nId = D2Common::DATATBLS::ItemTbls::ItemsConvertItemCodeToItemClassId(PackCode(szCode));
        AddItem(StashWire::kTabMedian, nId);
    }
    for (const char* szCode : kOrbCodes) {
        const int32_t nId = D2Common::DATATBLS::ItemTbls::ItemsConvertItemCodeToItemClassId(PackCode(szCode));
        AddItem(StashWire::kTabOrbs, nId);
    }
    return s_tCache;
}

}  // namespace

const std::vector<Place>& ListOf(StashWire::Tab eTab) {
    static const std::vector<Place> s_aEmpty;
    if (eTab >= StashWire::kTabCount) {
        return s_aEmpty;
    }
    return Lists().aTabs[eTab];
}

bool FindPlace(uint16_t nItemNumber, StashWire::Tab* peTab, int* pnPlace) {
    const Cache& tCache = Lists();
    if (nItemNumber >= tCache.aByItem.size()) {
        return false;
    }
    const Lookup& tHit = tCache.aByItem[nItemNumber];
    if (tHit.nPlace < 0) {
        return false;
    }
    if (peTab) {
        *peTab = tHit.eTab;
    }
    if (pnPlace) {
        *pnPlace = tHit.nPlace;
    }
    return true;
}

bool IsListed(StashFile::Code tCode) {
    const uint32_t dwCode = static_cast<uint32_t>(static_cast<uint8_t>(tCode[0])) |
                            (static_cast<uint32_t>(static_cast<uint8_t>(tCode[1])) << 8) |
                            (static_cast<uint32_t>(static_cast<uint8_t>(tCode[2])) << 16) |
                            (static_cast<uint32_t>(static_cast<uint8_t>(tCode[3])) << 24);
    for (const char* szCode : kListedCodes) {
        if (dwCode == PackCode(szCode)) {
            return true;
        }
    }
    return false;
}

}  // namespace D2Game::PLAYER::SharedStacks

#endif  // !defined(_WIN32) && D2_BACKEND_POSIX
