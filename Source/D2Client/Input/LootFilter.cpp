// The loot filter's side of the game: what an item on the ground is, and which ones the player dropped.
#include "Source/D2Client/Input/PadGame.h"

#if !defined(_WIN32) && D2_BACKEND_POSIX

#include <vector>

#include "Source/D2Client/Input/LootRules.h"
#include "Source/D2Client/Unit/CUnit.h"
#include "Source/D2Client/Unit/Player.h"
#include "Source/D2Common/D2UnitStrc.h"
#include "Source/D2Common/DataTbls/ItemTbls.h"
#include "Source/D2Common/Dungeon/Dungeon.h"
#include "Source/D2Common/Inventory/Inventory.h"
#include "Source/D2Common/Items/Items.h"
#include "Source/D2Common/Stats/StatsEx.h"
#include "Source/D2Common/Units/Units.h"
#include "Source/D2Headers/D2UnitAccess.h"
#include "Source/D2Headers/d2_enums.h"

namespace D2Client::Input {

namespace {

// Where an item lies, and what it is.
struct GroundPlace {
    int nLevel = 0;  // 0: not on the ground, as far as the client knows
    int nX = 0;
    int nY = 0;
    int nClass = -1;
    int nQuality = 0;

    bool operator==(const GroundPlace&) const = default;
};

struct DroppedItem {
    int nGUID;
    GroundPlace tPlace;
};

std::vector<DroppedItem> s_aDropped;

GroundPlace PlaceOf(D2UnitStrc* pItem) {
    D2RoomStrc* pRoom = pItem && UnitGetMode(pItem) == eD2ItemAnimMode_ns::Ground ? D2Common::Units::UnitGetRoom(pItem) : nullptr;
    if (!pRoom) {
        return {};
    }
    return {static_cast<int>(D2Common::DUNGEON::Dungeon::DrlgRoomGetLevelIdFromRoom(pRoom)), D2Common::Units::GetXPosFromDynamicPathUnit(pItem),
            D2Common::Units::GetYPosFromDynamicPathUnit(pItem), static_cast<int>(UnitGetClass(pItem)), D2Common::ITEMS::Items::GetItemQuality(pItem)};
}

// The server saves an area left behind and makes its items anew, with new GUIDs: a dropped one is then known by its place.
bool IsDropped(int nItemGUID, D2UnitStrc* pItem) {
    if (s_aDropped.empty()) {
        return false;
    }
    const GroundPlace tPlace = PlaceOf(pItem);
    for (DroppedItem& tItem : s_aDropped) {
        if (tItem.nGUID == nItemGUID) {
            if (tPlace.nLevel) {
                tItem.tPlace = tPlace;
            }
            return true;
        }
    }
    if (!tPlace.nLevel) {
        return false;
    }
    for (DroppedItem& tItem : s_aDropped) {
        if (tItem.tPlace == tPlace && !UNIT::CUnit::UnitGetFromId(tItem.nGUID, UNIT_ITEM)) {
            tItem.nGUID = nItemGUID;
            return true;
        }
    }
    return false;
}

void Note(int nItemGUID) {
    for (DroppedItem& tItem : s_aDropped) {
        if (tItem.nGUID == nItemGUID) {
            tItem.tPlace = {};
            return;
        }
    }
    s_aDropped.push_back({nItemGUID, {}});
}

// False when the client does not know enough about the item to judge it.
bool DescribeLoot(D2UnitStrc* pUnit, LootItem* pItem) {
    using namespace D2Common::ITEMS::Items;
    const D2ItemsTxt* pRecord = D2Common::DATATBLS::ItemTbls::ItemsGetLine(UnitGetClass(pUnit));
    if (!pRecord || !pUnit->pUnitData.pUnitDataItem) {
        return false;
    }
    pItem->nCode = static_cast<uint32_t>(pRecord->dwCode);
    pItem->nQuality = GetItemQuality(pUnit);
    pItem->bWeapon = ITEMSIsA(pUnit, ITEMTYPE_Weapon) != 0;
    pItem->bArmor = ITEMSIsA(pUnit, ITEMTYPE_AnyArmor) != 0;
    pItem->bSockets = CheckItemFlag(pUnit, ITEMFLAG_SOCKETED, __LINE__, (char*)"LootFilter.cpp") != 0;
    pItem->bEthereal = CheckItemFlag(pUnit, ITEMFLAG_ETHEREAL, __LINE__, (char*)"LootFilter.cpp") != 0;
    pItem->bRuneword = CheckItemFlag(pUnit, ITEMFLAG_RUNEWORD, __LINE__, (char*)"LootFilter.cpp") != 0;
    pItem->bQuest = pRecord->bQuest != 0 || ITEMSIsA(pUnit, ITEMTYPE_Quest);
    if (ITEMSIsA(pUnit, ITEMTYPE_Gold)) {
        pItem->nGold = static_cast<uint32_t>(D2Common::Stats::StatsEx::GetUnitStat(pUnit, UNITSTAT_gold, 0));
        return pItem->nGold != 0;
    }
    return true;
}

}  // namespace

bool IsItemHidden(D2UnitStrc* pItem) {
    if (!pItem || UnitGetType(pItem) != UNIT_ITEM) {
        return false;
    }
    const int nMode = UnitGetMode(pItem);
    if (nMode != eD2ItemAnimMode_ns::Ground && nMode != eD2ItemAnimMode_ns::Dropped) {
        return false;
    }
    // Also with the filter off: this is where a dropped item's place is learned.
    if (IsDropped(static_cast<int>(UnitGetId(pItem)), pItem)) {
        return false;
    }
    const Pad::Settings& tSettings = Pad::GetSettings();
    LootItem tItem;
    if (tSettings.eLootFilter == kFilterOff || Pad::AreAllLabelsShown() || !DescribeLoot(pItem, &tItem) ||
        IsLootShown(tItem, tSettings.eLootFilter, tSettings.tOwnLoot)) {
        return false;
    }
    // The name last: only what would be hidden needs it.
    if (tItem.bWeapon || tItem.bArmor) {
        const uint16_t* pwName = UNIT::CUnit::GetName(pItem);
        return pwName && *pwName && !IsSacredName(pwName);
    }
    return true;
}

void NoteDropped(D2UnitStrc* pItem) {
    namespace Inventory = D2Common::INVENTORY::Inventory;
    Note(static_cast<int>(UnitGetId(pItem)));
    const D2ItemsTxt* pRecord = D2Common::DATATBLS::ItemTbls::ItemsGetLine(UnitGetClass(pItem));
    const D2UnitStrc* pPlayer = UNIT::Player::GetPlayerUnitUI();
    if (!pRecord || static_cast<uint32_t>(pRecord->dwCode) != LootCode("box") || !pPlayer) {
        return;
    }
    // The server empties a dropped cube into the bag, and onto the ground when that is full.
    for (D2UnitStrc* pInside = Inventory::GetFirstItem(pPlayer->pInventory); pInside; pInside = Inventory::GetNextItem(pInside)) {
        if (D2Common::ITEMS::Items::GetContainingInventoryPage(pInside) == INVPAGE_CUBE) {
            Note(static_cast<int>(UnitGetId(pInside)));
        }
    }
}

bool WasDropped(int nItemGUID) {
    return !s_aDropped.empty() && IsDropped(nItemGUID, UNIT::CUnit::UnitGetFromId(nItemGUID, UNIT_ITEM));
}

void ResetDropped() {
    s_aDropped.clear();
}

}  // namespace D2Client::Input

#endif  // !defined(_WIN32) && D2_BACKEND_POSIX
