// Item labels and automatic gold pickup.
#include "Source/D2Client/Input/PadGame.h"

#if !defined(_WIN32) && D2_BACKEND_POSIX

#include "Source/D2Client/D2Client.globals.h"
#include "Source/D2Client/D2ClientRoot.h"
#include "Source/D2Client/Input/LabelFlip.h"
#include "Source/D2Client/UI/CmdTbl.data.h"
#include "Source/D2Client/UI/Path.h"
#include "Source/D2Client/UI/ui.h"
#include "Source/D2Client/Unit/Player.h"
#include "Source/D2Client/Unit/UnitMode.h"
#include "Source/D2Common/Collision.h"
#include "Source/D2Common/D2RoomStrc.h"
#include "Source/D2Common/D2UnitStrc.h"
#include "Source/D2Common/Dungeon/Dungeon.h"
#include "Source/D2Common/Inventory/Inventory.h"
#include "Source/D2Common/Items/Items.h"
#include "Source/D2Common/Stats/StatsEx.h"
#include "Source/D2Common/Units/Units.h"
#include "Source/D2Headers/D2UnitAccess.h"
#include "Source/D2Headers/d2_enums.h"

namespace D2Client::Input {

namespace {

// Not the game's 1, which counts as an open panel: Esc would only hide the labels.
constexpr BOOL kShownAlways = 2;

constexpr int kAutoGoldDistance = 4;
constexpr uint32_t kPickupIntervalTicks = 5;
constexpr uint32_t kRetryDelayTicks = 50;
constexpr int kMaxSkippedPiles = 16;
constexpr int32_t kBlocking = COLLIDE_WALL | COLLIDE_DOOR;

struct SkippedPile {
    UnitRef tRef;
    uint32_t nSentTick = 0;
    bool bUsed = false;
};

LabelButton s_tLabelButton;
LabelKey s_tLabelKey;
bool s_bWasHoldMode = false;

bool s_bHasPicked = false;
uint32_t s_nLastPickupTick = 0;
SkippedPile s_aSkipped[kMaxSkippedPiles];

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
        if (!IsActiveCooldown(nTick, tPile.nSentTick, kRetryDelayTicks)) {
            tPile.bUsed = false;
            continue;
        }
        if (SameRef(tPile.tRef, tRef)) {
            return true;
        }
    }
    return false;
}

void RememberSkippedPile(const UnitRef& tRef, uint32_t nTick) {
    SkippedPile* pSlot = nullptr;
    for (SkippedPile& tPile : s_aSkipped) {
        if (tPile.bUsed && !IsActiveCooldown(nTick, tPile.nSentTick, kRetryDelayTicks)) {
            tPile.bUsed = false;
        }
        if (tPile.bUsed && SameRef(tPile.tRef, tRef)) {
            tPile.nSentTick = nTick;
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
    pSlot->bUsed = true;
}

void __stdcall OnLabelKeyDown() {
    if (AreLabelsAlways()) {
        s_tLabelKey.Down();
    } else {
        CmdSetHoldAlt();
    }
}

void __stdcall OnLabelKeyUp() {
    if (AreLabelsAlways()) {
        s_tLabelKey.Up();
    } else {
        CmdReleaseHoldAltAndClearSelection();
    }
}

// Takes the key's two handlers in the game's command table, which know when a key counts.
void HookLabelKey() {
    static bool s_bHooked;
    for (D2CmdBindingStrc& tCommand : gaCmdBindings) {
        if (!s_bHooked && tCommand.pfnHandler == &CmdSetHoldAlt) {
            tCommand.pfnHandler = &OnLabelKeyDown;
            tCommand.pfnAltHandler = &OnLabelKeyUp;
            s_bHooked = true;
        }
    }
}

}  // namespace

bool AreLabelsAlways() {
    return Pad::GetSettings().bLabelToggle;
}

void StepLabels(const Pad::Intent& tIntent, bool bPlaying) {
    HookLabelKey();
    BOOL& bFlag = UI::Draw::GFX_bShowUIFlag.AltShowItems;
    bool bFlip = s_tLabelButton.Step(tIntent);
    if (!AreLabelsAlways()) {
        s_bWasHoldMode = true;
        const bool bDown = Pad::IsDown(tIntent, Pad::kCmdItemLabels);
        if (bFlag == kShownAlways || (Pad::IsReleased(tIntent, Pad::kCmdItemLabels) && !bDown)) {
            CmdReleaseHoldAltAndClearSelection();
        }
        if (bDown && !AreLabelsShown()) {
            CmdSetHoldAlt();
        }
        return;
    }

    bFlip = s_tLabelKey.Step(GetFocus() != nullptr) != bFlip;
    Pad::Settings tSettings = Pad::GetSettings();
    if (bFlip || (s_bWasHoldMode && !tSettings.bLabelsShown)) {  // chosen in the options again, the names come back
        tSettings.bLabelsShown = !tSettings.bLabelsShown;
        Pad::SaveSettings(tSettings);
    }
    s_bWasHoldMode = false;

    const bool bShow = bPlaying && tSettings.bLabelsShown && !IsOverlayOpen() && UI::Path::DrawGetTypeOfBorder() != 3;
    if (!bShow) {
        if (AreLabelsShown()) {
            CmdReleaseHoldAltAndClearSelection();
        }
    } else if (bFlag != kShownAlways) {
        CmdSetHoldAlt();
        bFlag = bFlag ? kShownAlways : 0;  // the game refuses it to the dead
    }
}

bool AreLabelsShown() {
    return UI::ui::GetUIFlag(UI_HOLDALT) != 0;
}

void StepAutoGold(uint32_t nTick, bool bBusy) {
    if (!Pad::GetSettings().bAutoGold) {
        return;
    }
    NoteTile(UNIT::Player::GetPlayerUnitUI());
    if (bBusy) {
        return;
    }
    if (s_bHasPicked && IsActiveCooldown(nTick, s_nLastPickupTick, kPickupIntervalTicks)) {
        return;
    }

    D2UnitStrc* pPlayer = UNIT::Player::GetPlayerUnitUI();
    D2RoomStrc* pRoom = pPlayer ? D2Common::Units::UnitGetRoom(pPlayer) : nullptr;
    if (!pRoom || !CanAutoPickMode(pPlayer)) {
        return;
    }
    if (!pPlayer->pInventory || D2Common::INVENTORY::Inventory::INVENTORYGetHandItem(pPlayer->pInventory)) {
        return;
    }
    // When carried gold is full, the server deletes and re-drops the pile under a new GUID.
    if (D2Common::Stats::StatsEx::GetUnitStat(pPlayer, UNITSTAT_gold, 0) >=
        D2Common::Units::GetInventoryGoldLimit(pPlayer)) {
        return;
    }

    D2UnitStrc* pBest = nullptr;
    int nBestDistance = kAutoGoldDistance + 1;
    const eD2PlayerAnimMode eMode = UnitGetMode(pPlayer);
    const bool bStanding = eMode == eD2PlayerAnimMode_ns::Neutral || eMode == eD2PlayerAnimMode_ns::TownNeutral;
    D2RoomStrc** ppRooms = nullptr;
    int nRooms = 0;
    D2Common::DUNGEON::Dungeon::DrlgRoomGetAdjacentRoomsList(pRoom, &ppRooms, &nRooms);
    for (int nRoom = 0; nRoom < nRooms; ++nRoom) {
        for (D2UnitStrc* pUnit = ppRooms[nRoom]->pUnitList; pUnit; pUnit = pUnit->pRoomNext) {
            if (!IsGroundGold(pUnit)) {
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
            nBestDistance = nDistance;
        }
    }
    if (!pBest) {
        return;
    }

    UNIT::UnitMode::InteractAnyObject(UNIT_ITEM, UnitGetId(pBest));
    s_bHasPicked = true;
    s_nLastPickupTick = nTick;
    RememberSkippedPile(RefUnit(pBest), nTick);
}

}  // namespace D2Client::Input

#endif  // !defined(_WIN32) && D2_BACKEND_POSIX
