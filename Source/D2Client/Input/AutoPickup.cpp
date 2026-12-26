// Automatic pickup of what lies near the player: gold, and what refills a book, a stack or the belt.
#include "Source/D2Client/Input/PadGame.h"

#if !defined(_WIN32) && D2_BACKEND_POSIX

#include "Source/D2Client/Game/Game.h"
#include "Source/D2Client/Game/Msg.h"
#include "Source/D2Client/Input/RefillRules.h"
#include "Source/D2Client/Unit/Item.h"
#include "Source/D2Client/Unit/Player.h"
#include "Source/D2Client/Unit/UnitMode.h"
#include "Source/D2Common/Collision.h"
#include "Source/D2Common/D2RoomStrc.h"
#include "Source/D2Common/D2UnitStrc.h"
#include "Source/D2Common/DataTbls/ItemTbls.h"
#include "Source/D2Common/Dungeon/Dungeon.h"
#include "Source/D2Common/Inventory/Inventory.h"
#include "Source/D2Common/Items/Items.h"
#include "Source/D2Common/Stats/StatsEx.h"
#include "Source/D2Common/Units/Units.h"
#include "Source/D2Headers/D2UnitAccess.h"
#include "Source/D2Headers/d2_enums.h"
#include "Source/StormMac/Win32Posix/StashWire.h"

#include <string.h>

namespace D2Client::Input {

namespace {

constexpr int kAutoGoldDistance = 4;
constexpr uint32_t kPickupIntervalTicks = 5;
constexpr uint32_t kRetryDelayTicks = 50;
constexpr int kMaxSkippedPiles = 16;
constexpr int32_t kBlocking = COLLIDE_WALL | COLLIDE_DOOR;
constexpr uint32_t kTickMs = 40;

struct SkippedPile {
    UnitRef tRef;
    uint32_t nSentTick = 0;
    uint32_t nDelay = kRetryDelayTicks;
    bool bUsed = false;
};

bool s_bHasPicked = false;
uint32_t s_nLastPickupTick = 0;
SkippedPile s_aSkipped[kMaxSkippedPiles];

// What was last sent for, while auto-refill is on.
struct Pickup {
    UnitRef tRef;
    int nFilledClass = -1;  // the kind of item whose quantity grows; -1 for gold and potions
    int nBefore = 0;
    bool bPart = false;  // the rest stays on the ground
};

PickupGate s_tGate;
Pickup s_tPickup;
BeltMemory s_tBelt;

struct Tile {
    int nX = 0;
    int nY = 0;
};

Tile s_tTile;        // where the character is
Tile s_tTileBefore;  // where it was before it got there

void NoteTile(D2UnitStrc* pPlayer) {
    if (!pPlayer) {
        return;
    }
    const Tile tNow = {D2Common::Units::GetXPosFromDynamicPathUnit(pPlayer), D2Common::Units::GetYPosFromDynamicPathUnit(pPlayer)};
    if (tNow.nX != s_tTile.nX || tNow.nY != s_tTile.nY) {
        s_tTileBefore = s_tTile;
        s_tTile = tNow;
    }
}

bool CanAutoPickMode(D2UnitStrc* pPlayer) {
    const eD2PlayerAnimMode eMode = UnitGetMode(pPlayer);
    return eMode == eD2PlayerAnimMode_ns::Neutral || eMode == eD2PlayerAnimMode_ns::Walk ||
           eMode == eD2PlayerAnimMode_ns::Run || eMode == eD2PlayerAnimMode_ns::TownNeutral ||
           eMode == eD2PlayerAnimMode_ns::TownWalk;
}

bool IsGroundGold(D2UnitStrc* pUnit) {
    return UnitGetType(pUnit) == UNIT_ITEM && UnitGetMode(pUnit) == eD2ItemAnimMode_ns::Ground &&
           (pUnit->eUnitFlags & UNITFLAG_TARGETABLE) != 0 &&
           D2Common::ITEMS::Items::ITEMSIsA(pUnit, ITEMTYPE_Gold) != 0;
}

uint32_t ItemCode(D2UnitStrc* pItem) {
    return D2Common::ITEMS::Items::GetItemsTxtCode(pItem);
}

bool IsQuestItem(D2UnitStrc* pItem) {
    const D2ItemsTxt* pLine = D2Common::DATATBLS::ItemTbls::ItemsGetLine(UnitGetClass(pItem));
    return !pLine || pLine->bQuest;
}

bool IsInBag(D2UnitStrc* pItem) {
    return UnitGetMode(pItem) == eD2ItemAnimMode_ns::Container && D2Common::ITEMS::Items::GetContainingInventoryPage(pItem) == INVPAGE_INVENTORY;
}

int Quantity(D2UnitStrc* pItem) {
    return D2Common::Stats::StatsEx::StatsGetCurrentStat(pItem, UNITSTAT_quantity, 0);
}

// The pieces of one kind worn and in the bag.
int CountPieces(D2InventoryStrc* pInventory, int nClass) {
    int nPieces = 0;
    for (D2UnitStrc* pItem = D2Common::INVENTORY::Inventory::GetFirstItem(pInventory); pItem;
         pItem = D2Common::INVENTORY::Inventory::GetNextItem(pItem)) {
        if (UnitGetClass(pItem) == nClass && (IsInBag(pItem) || UnitGetMode(pItem) == eD2ItemAnimMode_ns::Equipment)) {
            nPieces += Quantity(pItem);
        }
    }
    return nPieces;
}

void ReadBelt(D2InventoryStrc* pInventory, BeltColumn (&aColumns)[kBeltColumns]) {
    for (int nSlot = 0; nSlot < 4 * kBeltColumns; ++nSlot) {
        D2UnitStrc* pItem = D2Common::INVENTORY::Inventory::GetItemInBeltSlot(pInventory, nSlot);
        if (!pItem) {
            continue;
        }
        BeltColumn& tColumn = aColumns[nSlot % kBeltColumns];
        tColumn.bEmpty = false;
        if (nSlot < kBeltColumns) {
            tColumn.bBottomEmpty = false;
            tColumn.eBottom = PotionKindOf(ItemCode(pItem));
        }
    }
}

// Whether a potion of the belt has been used and the server has not answered yet.
bool IsDrinking(D2InventoryStrc* pInventory) {
    for (int nSlot = 0; nSlot < 4 * kBeltColumns; ++nSlot) {
        D2UnitStrc* pItem = D2Common::INVENTORY::Inventory::GetItemInBeltSlot(pInventory, nSlot);
        if (pItem && UNIT::PlayerIsUnInterruptable(pItem)) {
            return true;
        }
    }
    return false;
}

// The Fits functions follow the server's PickToInventory: whatever they turn down could end in the bag, the hand or on the body.

// The book the server puts it into, NULL for none. A scroll is always one page.
D2UnitStrc* FindBook(D2InventoryStrc* pInventory, D2UnitStrc* pScroll) {
    const D2BooksTxt* pLine = D2Common::DATATBLS::ItemTbls::BooksGetLine(D2Common::ITEMS::Items::GetMagicSuffix(pScroll, 0));
    D2UnitStrc* pBook = D2Common::INVENTORY::Inventory::FindMatchingScrollBook(pInventory, pScroll, nullptr);
    if (!pLine || !pBook) {
        return nullptr;
    }
    const uint32_t nScrollCode = ItemCode(pScroll);
    const uint32_t nBookCode = ItemCode(pBook);
    const bool bPair = memcmp(pLine->scrollspellcode, &nScrollCode, sizeof(nScrollCode)) == 0 &&
                       memcmp(pLine->bookspellcode, &nBookCode, sizeof(nBookCode)) == 0;
    return bPair ? pBook : nullptr;
}

// Arrows, bolts, throwing weapons and keys.
bool IsAmmo(D2UnitStrc* pItem) {
    return (D2Common::ITEMS::Items::GetTxtItemTypesQuiver(pItem) || D2Common::ITEMS::Items::GetTxtItemTypesThrowable(pItem) ||
            D2Common::ITEMS::Items::ITEMSIsA(pItem, ITEMTYPE_Key)) &&
           !D2Common::ITEMS::Items::ITEMSIsA(pItem, ITEMTYPE_MissilePotion) && D2Common::ITEMS::Items::IsStackable(pItem) &&
           D2Common::ITEMS::Items::GetTxtItemTypesAutostack(pItem);
}

// Whether the server is this very program, which knows kCmdFillQuiver; as StashTabs decides it.
bool IsOwnServer() {
    const eD2GSGameType eGameType = GAME::Game::GetD2GSGameType();
    return eGameType == GAMETYPE_SINGLEPLAYER || eGameType == GAMETYPE_SINGLEPLAYER_UNCAPPED;
}

// *pbPart: only a part of it fits, and a worn quiver is low enough to take that. Another server would put the rest into the bag.
bool FitsEqualStacks(D2InventoryStrc* pInventory, D2UnitStrc* pAmmo, bool* pbPart) {
    const bool bQuiver = D2Common::ITEMS::Items::GetTxtItemTypesQuiver(pAmmo) != 0;
    int nWornRoom = 0;
    int nBagRoom = 0;
    bool bLow = false;
    for (D2UnitStrc* pItem = D2Common::INVENTORY::Inventory::GetFirstItem(pInventory); pItem;
         pItem = D2Common::INVENTORY::Inventory::GetNextItem(pItem)) {
        const bool bWorn = UnitGetMode(pItem) == eD2ItemAnimMode_ns::Equipment;
        if ((!bWorn && !IsInBag(pItem)) || !D2Common::ITEMS::Items::AreStackablesEqual(pItem, pAmmo)) {
            continue;
        }
        const int nMax = D2Common::ITEMS::Items::GetMaxStack(pItem);
        const int nRoom = nMax - Quantity(pItem);
        if (nRoom > 0) {
            (bWorn ? nWornRoom : nBagRoom) += nRoom;
        }
        bLow = bLow || (bWorn && IsQuiverLow(Quantity(pItem), nMax));
    }
    if (FitsStacks(Quantity(pAmmo), bQuiver, nWornRoom, nBagRoom)) {
        return true;
    }
    *pbPart = bQuiver && bLow && Quantity(pAmmo) > 0 && IsOwnServer();
    return *pbPart;
}

bool FitsBelt(D2InventoryStrc* pInventory, D2UnitStrc* pPotion, PotionKind eKind) {
    int nSlot = -1;
    if (D2Common::ITEMS::Items::IsStackable(pPotion) || D2Common::ITEMS::Items::GetRequiredBodyType(pPotion) ||
        !D2Common::INVENTORY::Inventory::FindBeltSlotForPotion(pInventory, pPotion, &nSlot)) {
        return false;
    }
    BeltColumn aColumns[kBeltColumns];
    ReadBelt(pInventory, aColumns);
    return s_tBelt.Accepts(aColumns, nSlot, eKind);
}

// Whether pItem, on the ground, refills something. *pPickup is what then tells that it has.
bool IsRefill(D2InventoryStrc* pInventory, D2UnitStrc* pItem, const Pad::Settings& tSettings, Pickup* pPickup) {
    if (UnitGetType(pItem) != UNIT_ITEM || UnitGetMode(pItem) != eD2ItemAnimMode_ns::Ground || !(pItem->eUnitFlags & UNITFLAG_TARGETABLE) ||
        WasDropped(UnitGetId(pItem)) || IsQuestItem(pItem)) {
        return false;
    }
    int nFilledClass = -1;
    bool bPart = false;
    if (D2Common::ITEMS::Items::ITEMSIsA(pItem, ITEMTYPE_Scroll)) {
        D2UnitStrc* pBook = tSettings.bRefillScrolls ? FindBook(pInventory, pItem) : nullptr;
        if (!pBook) {
            return false;
        }
        nFilledClass = UnitGetClass(pBook);
    } else if (const PotionKind eKind = PotionKindOf(ItemCode(pItem))) {
        if (!tSettings.bRefillPotions || !FitsBelt(pInventory, pItem, eKind)) {
            return false;
        }
    } else {
        if (!tSettings.bRefillAmmo || !IsAmmo(pItem) || !FitsEqualStacks(pInventory, pItem, &bPart)) {
            return false;
        }
        nFilledClass = UnitGetClass(pItem);
    }
    *pPickup = {RefUnit(pItem), nFilledClass, nFilledClass == -1 ? 0 : CountPieces(pInventory, nFilledClass), bPart};
    return true;
}

// Whether the last pickup shows its result: what it filled has grown, and it is gone from the ground unless a rest stays.
bool HasArrived(D2InventoryStrc* pInventory, const Pickup& tPickup) {
    D2UnitStrc* pItem = FindUnit(tPickup.tRef);
    if (!tPickup.bPart && pItem && UnitGetMode(pItem) == eD2ItemAnimMode_ns::Ground) {
        return false;
    }
    return tPickup.nFilledClass == -1 || CountPieces(pInventory, tPickup.nFilledClass) > tPickup.nBefore;
}

bool SameRef(const UnitRef& tA, const UnitRef& tB) {
    return tA.nType == tB.nType && tA.nGUID == tB.nGUID;
}

bool IsActiveCooldown(uint32_t nNowTick, uint32_t nStartTick, uint32_t nDuration) {
    return nNowTick >= nStartTick && nNowTick - nStartTick < nDuration;
}

bool IsPileSkipped(const UnitRef& tRef, uint32_t nTick) {
    for (SkippedPile& tPile : s_aSkipped) {
        if (!tPile.bUsed) {
            continue;
        }
        if (!IsActiveCooldown(nTick, tPile.nSentTick, tPile.nDelay)) {
            tPile.bUsed = false;
            continue;
        }
        if (SameRef(tPile.tRef, tRef)) {
            return true;
        }
    }
    return false;
}

void RememberSkippedPile(const UnitRef& tRef, uint32_t nTick, uint32_t nDelay = kRetryDelayTicks) {
    SkippedPile* pSlot = nullptr;
    for (SkippedPile& tPile : s_aSkipped) {
        if (tPile.bUsed && !IsActiveCooldown(nTick, tPile.nSentTick, tPile.nDelay)) {
            tPile.bUsed = false;
        }
        if (tPile.bUsed && SameRef(tPile.tRef, tRef)) {
            tPile.nSentTick = nTick;
            tPile.nDelay = nDelay;
            return;
        }
        if (!tPile.bUsed && !pSlot) {
            pSlot = &tPile;
        }
    }
    if (!pSlot) {
        pSlot = &s_aSkipped[0];
        for (SkippedPile& tPile : s_aSkipped) {
            if (tPile.nSentTick < pSlot->nSentTick) {
                pSlot = &tPile;
            }
        }
    }
    pSlot->tRef = tRef;
    pSlot->nSentTick = nTick;
    pSlot->nDelay = nDelay;
    pSlot->bUsed = true;
}

}  // namespace

void ResetAutoPickup() {
    s_tGate = {};
    s_tPickup = {};
    s_tBelt = {};
}

void StepAutoPickup(uint32_t nTick, bool bBusy) {
    const Pad::Settings& tSettings = Pad::GetSettings();
    const bool bRefill = tSettings.bRefillScrolls || tSettings.bRefillAmmo || tSettings.bRefillPotions;
    D2UnitStrc* pPlayer = UNIT::Player::GetPlayerUnitUI();
    D2InventoryStrc* pInventory = pPlayer ? pPlayer->pInventory : nullptr;
    if (pInventory) {
        BeltColumn aColumns[kBeltColumns];
        ReadBelt(pInventory, aColumns);
        s_tBelt.Note(aColumns);  // also while refill is off: it can be switched on later
    }
    if (!tSettings.bAutoGold && !bRefill) {
        return;
    }
    NoteTile(pPlayer);
    if (bRefill && pInventory) {
        const bool bChanging = bBusy || !CanAutoPickMode(pPlayer) || D2Common::INVENTORY::Inventory::INVENTORYGetHandItem(pInventory) || IsDrinking(pInventory);
        if (s_tGate.Step(nTick, bChanging, GAME::Game::GetPing() / kTickMs)) {
            RememberSkippedPile(s_tPickup.tRef, nTick, PickupGate::kRefusedTicks);
        } else if (s_tGate.IsUnderWay() && HasArrived(pInventory, s_tPickup)) {
            s_tGate.Done();
        }
    }
    if (bBusy) {
        return;
    }
    if (s_bHasPicked && IsActiveCooldown(nTick, s_nLastPickupTick, kPickupIntervalTicks)) {
        return;
    }

    D2RoomStrc* pRoom = pPlayer ? D2Common::Units::UnitGetRoom(pPlayer) : nullptr;
    if (!pRoom || !CanAutoPickMode(pPlayer)) {
        return;
    }
    if (!pInventory || D2Common::INVENTORY::Inventory::INVENTORYGetHandItem(pInventory)) {
        return;
    }
    if (bRefill && s_tGate.IsUnderWay()) {
        return;
    }
    // When carried gold is full, the server deletes and re-drops the pile under a new GUID.
    const bool bTakeGold = tSettings.bAutoGold && D2Common::Stats::StatsEx::GetUnitStat(pPlayer, UNITSTAT_gold, 0) <
                                                      D2Common::Units::GetInventoryGoldLimit(pPlayer);
    const bool bTakeRefill = bRefill && s_tGate.IsQuiet();
    if (!bTakeGold && !bTakeRefill) {
        return;
    }

    D2UnitStrc* pBest = nullptr;
    Pickup tBest;
    int nBestDistance = kAutoGoldDistance + 1;
    const eD2PlayerAnimMode eMode = UnitGetMode(pPlayer);
    const bool bStanding = eMode == eD2PlayerAnimMode_ns::Neutral || eMode == eD2PlayerAnimMode_ns::TownNeutral;
    D2RoomStrc** ppRooms = nullptr;
    int nRooms = 0;
    D2Common::DUNGEON::Dungeon::DrlgRoomGetAdjacentRoomsList(pRoom, &ppRooms, &nRooms);
    for (int nRoom = 0; nRoom < nRooms; ++nRoom) {
        for (D2UnitStrc* pUnit = ppRooms[nRoom]->pUnitList; pUnit; pUnit = pUnit->pRoomNext) {
            Pickup tPickup = {RefUnit(pUnit)};
            const bool bGold = IsGroundGold(pUnit);
            if (bGold ? !bTakeGold : !bTakeRefill || !IsRefill(pInventory, pUnit, tSettings, &tPickup)) {
                continue;
            }
            // Match InteractOrPick's distance check so the server picks up on the spot instead of walking.
            const int nDistance = D2Common::Collision::GetDistanceBetweenUnits(pPlayer, pUnit);
            if (nDistance > kAutoGoldDistance || nDistance >= nBestDistance) {
                continue;
            }
            // The server may still have a walking character a tile back; a pile out of its reach there would turn the character round.
            if (!bStanding && D2Common::Collision::GetDistanceToXY(pUnit, s_tTileBefore.nX, s_tTileBefore.nY) > kAutoGoldDistance) {
                continue;
            }
            if (IsPileSkipped(RefUnit(pUnit), nTick)) {
                continue;
            }
            if (D2Common::Units::TestCollisionBetweenInteractingUnits(pPlayer, pUnit, kBlocking)) {
                continue;
            }
            pBest = pUnit;
            tBest = tPickup;
            nBestDistance = nDistance;
        }
    }
    if (!pBest) {
        return;
    }

    if (tBest.bPart) {
        const uint32_t nItem = UnitGetId(pBest);
        GAME::Msg::D2GSSendShortShortShort(0x4f, StashWire::kCmdFillQuiver, static_cast<int16_t>(StashWire::HighHalf(nItem)), static_cast<int16_t>(StashWire::LowHalf(nItem)));
    } else {
        UNIT::UnitMode::InteractAnyObject(UNIT_ITEM, UnitGetId(pBest));
    }
    s_bHasPicked = true;
    s_nLastPickupTick = nTick;
    RememberSkippedPile(RefUnit(pBest), nTick);
    if (bRefill) {
        s_tPickup = tBest;
        s_tGate.Sent(nTick);
    }
}

}  // namespace D2Client::Input

#endif  // !defined(_WIN32) && D2_BACKEND_POSIX
