// The loot filter's side of the game: what an item on the ground is, and which ones the player dropped.
#include "Source/D2Client/Input/PadGame.h"

#if !defined(_WIN32) && D2_BACKEND_POSIX

#include <stdlib.h>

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
    int nLevel = 0;  // 0: not seen on the ground yet, nX and nY are the player's at the drop
    int nX = 0;
    int nY = 0;
    int nClass = -1;  // -1: with the player again, no place
    int nQuality = 0;

    bool operator==(const GroundPlace&) const = default;
};

struct DroppedItem {
    int nGUID;
    GroundPlace tPlace;
};

constexpr int kDropReach = 10;  // tiles from the player: the server looks for a free one

std::vector<DroppedItem> s_aDropped;

bool IsOnGround(D2UnitStrc* pItem) {
    const int nMode = UnitGetMode(pItem);
    return nMode == eD2ItemAnimMode_ns::Ground || nMode == eD2ItemAnimMode_ns::Dropped;
}

GroundPlace PlaceOf(D2UnitStrc* pItem) {
    D2RoomStrc* pRoom = pItem && IsOnGround(pItem) ? D2Common::Units::UnitGetRoom(pItem) : nullptr;
    if (!pRoom) {
        return {};
    }
    return {static_cast<int>(D2Common::DUNGEON::Dungeon::DrlgRoomGetLevelIdFromRoom(pRoom)), D2Common::Units::GetXPosFromDynamicPathUnit(pItem),
            D2Common::Units::GetYPosFromDynamicPathUnit(pItem), static_cast<int>(UnitGetClass(pItem)), D2Common::ITEMS::Items::GetItemQuality(pItem)};
}

bool IsNearDrop(const GroundPlace& tDrop, const GroundPlace& tPlace) {
    return tDrop.nLevel == 0 && tDrop.nClass == tPlace.nClass && tDrop.nQuality == tPlace.nQuality && abs(tDrop.nX - tPlace.nX) <= kDropReach &&
           abs(tDrop.nY - tPlace.nY) <= kDropReach;
}

// The server saves an area left behind and makes its items anew, with new GUIDs: a dropped one is then known by its place.
bool IsDropped(int nItemGUID, D2UnitStrc* pItem) {
    for (const DroppedItem& tItem : s_aDropped) {
        if (tItem.nGUID == nItemGUID) {
            return true;
        }
    }
    const GroundPlace tPlace = s_aDropped.empty() ? GroundPlace{} : PlaceOf(pItem);
    if (!tPlace.nLevel) {
        return false;
    }
    bool bNear = false;
    for (DroppedItem& tItem : s_aDropped) {
        const bool bThere = tItem.tPlace == tPlace;
        if ((!bThere && !IsNearDrop(tItem.tPlace, tPlace)) || UNIT::CUnit::UnitGetFromId(tItem.nGUID, UNIT_ITEM)) {
            continue;
        }
        if (bThere) {
            tItem.nGUID = nItemGUID;
            return true;
        }
        bNear = true;
    }
    return bNear;
}

void Note(D2UnitStrc* pItem, D2UnitStrc* pPlayer) {
    const int nGUID = static_cast<int>(UnitGetId(pItem));
    const GroundPlace tPlace = {0, D2Common::Units::GetXPosFromDynamicPathUnit(pPlayer), D2Common::Units::GetYPosFromDynamicPathUnit(pPlayer),
                                static_cast<int>(UnitGetClass(pItem)), D2Common::ITEMS::Items::GetItemQuality(pItem)};
    for (DroppedItem& tItem : s_aDropped) {
        if (tItem.nGUID == nGUID) {
            tItem.tPlace = tPlace;
            return;
        }
    }
    s_aDropped.push_back({nGUID, tPlace});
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
    if (!IsOnGround(pItem)) {
        return false;
    }
    const Pad::Settings& tSettings = Pad::GetSettings();
    LootItem tItem;
    if (tSettings.eLootFilter == kFilterOff || Pad::AreAllLabelsShown() || !DescribeLoot(pItem, &tItem) ||
        IsLootShown(tItem, tSettings.eLootFilter, tSettings.tOwnLoot)) {
        return false;
    }
    // The name and the dropped ones last: only what would be hidden needs them.
    if (tItem.bWeapon || tItem.bArmor) {
        const uint16_t* pwName = UNIT::CUnit::GetName(pItem);
        if (!pwName || !*pwName || IsSacredName(pwName)) {
            return false;
        }
    }
    return !IsDropped(static_cast<int>(UnitGetId(pItem)), pItem);
}

void NoteDropped(D2UnitStrc* pItem) {
    namespace Inventory = D2Common::INVENTORY::Inventory;
    D2UnitStrc* pPlayer = UNIT::Player::GetPlayerUnitUI();
    if (!pItem || !pPlayer) {
        return;
    }
    Note(pItem, pPlayer);
    const D2ItemsTxt* pRecord = D2Common::DATATBLS::ItemTbls::ItemsGetLine(UnitGetClass(pItem));
    if (!pRecord || static_cast<uint32_t>(pRecord->dwCode) != LootCode("box")) {
        return;
    }
    // The server empties a dropped cube into the bag, and onto the ground when that is full.
    for (D2UnitStrc* pInside = Inventory::GetFirstItem(pPlayer->pInventory); pInside; pInside = Inventory::GetNextItem(pInside)) {
        if (D2Common::ITEMS::Items::GetContainingInventoryPage(pInside) == INVPAGE_CUBE) {
            Note(pInside, pPlayer);
        }
    }
}

void StepDropped() {
    for (DroppedItem& tItem : s_aDropped) {
        D2UnitStrc* pItem = UNIT::CUnit::UnitGetFromId(tItem.nGUID, UNIT_ITEM);
        if (!pItem) {
            continue;
        }
        if (IsOnGround(pItem)) {
            const GroundPlace tPlace = tItem.tPlace.nLevel ? GroundPlace{} : PlaceOf(pItem);
            if (tPlace.nLevel) {
                tItem.tPlace = tPlace;
            }
            continue;
        }
        const int nMode = UnitGetMode(pItem);
        const bool bInHand = nMode == eD2ItemAnimMode_ns::Cursor;
        const bool bInCube = nMode == eD2ItemAnimMode_ns::Container && D2Common::ITEMS::Items::GetContainingInventoryPage(pItem) == INVPAGE_CUBE;
        // In the hand or the cube without a level it is still on its way to the ground.
        if (tItem.tPlace.nLevel || (!bInHand && !bInCube)) {
            tItem.tPlace = {};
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
