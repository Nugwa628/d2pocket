// The quick move for the cube and the original stash (QuickMove.h).
#include "Source/D2Client/UI/QuickMove.h"

#if !defined(_WIN32) && D2_BACKEND_POSIX

#include "Source/D2Client/D2Client.globals.h"
#include "Source/D2Client/Engine/Cursor.h"
#include "Source/D2Client/Game/Game.h"
#include "Source/D2Client/Game/Msg.h"
#include "Source/D2Client/Sound/Sound.h"
#include "Source/D2Client/Input/PadGame.h"
#include "Source/D2Client/UI/Dialog.h"
#include "Source/D2Client/UI/Inv.data.h"
#include "Source/D2Client/UI/Inv.h"
#include "Source/D2Client/UI/MoveRules.h"
#include "Source/D2Client/UI/StashTabs.h"
#include "Source/D2Client/UI/ui.h"
#include "Source/D2Client/Unit/CUnit.h"
#include "Source/D2Client/Unit/Item.h"
#include "Source/D2Client/Unit/Player.h"
#include "Source/D2Client/Unit/UnitSnd.h"
#include "Source/D2Common/D2Common.h"
#include "Source/D2Common/D2UnitStrc.h"
#include "Source/D2Common/Dungeon/Dungeon.h"
#include "Source/D2Common/Inventory/Inventory.h"
#include "Source/D2Common/Items/Items.h"
#include "Source/D2Common/Units/Units.h"
#include "Source/D2Headers/D2UnitAccess.h"
#include "Source/D2Headers/d2_enums.h"

namespace D2Client::UI::QuickMove {

namespace {

constexpr int kPageCube = 0xe, kPageStash = 0xc;  // g_nCurrentInventoryPage
constexpr uint32_t kCubeCode = 0x20786f62;
constexpr uint16_t kSoundCannot = 0x13;
constexpr int kKeyCtrl = 0x11;  // Windows' number
constexpr uint32_t kTickMs = 40;

struct Spot {
    int nPage = kMoveNoPage;
    int nX = 0, nY = 0;
};

MoveGate s_tGate;
MovePings s_tPings;
int s_nItem = -1;
Spot s_tHome;
int s_nTarget = kMoveNoPage;
bool s_bOn;

bool IsPlaying() {
    return UNIT::Player::GetPlayerUnitUI() && UNIT::Player::GetPlayerUnitUI()->pInventory && !GAME::Game::GetExitFlag3() && !UNIT::Player::IsPlayerDead();
}

int OpenPage() {
    MovePanels t;
    t.bPlaying = IsPlaying();
    t.bCube = ui::GetUIFlag(UI_CUBE) && Inv::g_nCurrentInventoryPage == kPageCube;
    t.bStash = ui::GetUIFlag(UI_STASH) && Inv::g_nCurrentInventoryPage == kPageStash && !StashTabs::IsShown();
    t.bTradeOrNpc = ui::GetUIFlag(UI_NPCSHOP) || ui::GetUIFlag(UI_MPTRADE) || ui::GetUIFlag(UI_ANVIL) || ui::GetUIFlag(UI_MERCINV) || Dialog::GetDialogCounter();
    return OpenMovePage(t);
}

D2InventoryStrc* Inventory() { return UNIT::Player::GetPlayerUnitUI()->pInventory; }

D2UnitStrc* HandItem() { return D2Common::INVENTORY::Inventory::INVENTORYGetHandItem(Inventory()); }

int RecordOf(int nPage) {
    return D2Common::Units::GetInventoryRecordId(UNIT::Player::GetPlayerUnitUI(), static_cast<uint8_t>(nPage), GAME::Game::CheckExpansion());
}

bool FindRoom(D2UnitStrc* pItem, int nPage, Spot* pt) {
    pt->nPage = nPage;
    return D2Common::INVENTORY::Inventory::FindItemGridPosition(Inventory(), pItem, RecordOf(nPage), &pt->nX, &pt->nY, static_cast<uint8_t>(nPage)) != 0;
}

bool IsFree(D2UnitStrc* pItem, const Spot& t) {
    D2UnitStrc* pThere = nullptr;
    int nThere = 0;
    return D2Common::INVENTORY::Inventory::CheckGridCollisions(Inventory(), pItem, t.nX, t.nY, RecordOf(t.nPage), &pThere, &nThere, static_cast<uint8_t>(t.nPage)) &&
           nThere == 0;
}

void CannotSound() { UNIT::UnitSnd::PlayPlayerSound(UNIT::Player::GetPlayerUnitUI(), kSoundCannot); }

MoveHand HandNow() {
    D2UnitStrc* pHand = HandItem();
    if (!pHand) {
        return kMoveHandEmpty;
    }
    if (static_cast<int>(UnitGetId(pHand)) != s_nItem) {
        return kMoveHandOther;
    }
    return kMoveHandOurs;
}

bool HasCube() {
    for (D2UnitStrc* pNode = D2Common::INVENTORY::Inventory::GetFirstItem(Inventory()); pNode; pNode = D2Common::INVENTORY::Inventory::GetNextItem(pNode)) {
        D2UnitStrc* pItem = D2Common::INVENTORY::Inventory::GetCarriedItem(pNode);
        if (pItem && D2Common::ITEMS::Items::GetItemsTxtCode(pItem) == kCubeCode) {
            return true;
        }
    }
    return false;
}

bool IsInTown() {
    D2RoomStrc* pRoom = D2Common::Units::UnitGetRoom(UNIT::Player::GetPlayerUnitUI());
    return pRoom && D2Common::DUNGEON::Dungeon::DrlgRoomIsRoomInTown(pRoom);
}

// The meant page first, then where it came from, then the bag.
bool FindSpot(D2UnitStrc* pItem, bool bBack, Spot* pt, bool* pbHome) {
    *pbHome = false;
    if (!bBack && MayPlaceOn(s_nTarget, OpenPage()) && FindRoom(pItem, s_nTarget, pt)) {
        return true;
    }
    *pbHome = true;
    if (MayReturnTo(s_tHome.nPage, HasCube(), IsInTown()) && IsFree(pItem, s_tHome)) {
        *pt = s_tHome;
        return true;
    }
    return FindRoom(pItem, kMoveBag, pt);
}

void Place(uint32_t nTick, bool bBack) {
    D2UnitStrc* pHand = HandItem();
    Spot t;
    bool bHome;
    if (!FindSpot(pHand, bBack, &t, &bHome)) {
        CannotSound();
        s_tGate.End();
        return;
    }
    if (!Inv::CheckActionThrottle()) {
        return;
    }
    GAME::Msg::D2GSSendIntIntIntInt(0x18, UnitGetId(pHand), t.nX, t.nY, t.nPage);
    UNIT::RemoveClientSide(pHand);
    if (bHome) {
        CannotSound();
    } else {
        Sound::SoundPlaySound(UNIT::SoundGetIdFromUnit(pHand), nullptr, 0, 0, 0);
    }
    s_tGate.Placed(nTick);
}

D2UnitStrc* ItemAt(const D2GridScreenCoordinates& t, int nPage, int nX, int nY) {
    if (nX < t.nPixelLeft || nY < t.nTop || !t.nCellWidth || !t.nCellHeight) {
        return nullptr;
    }
    const int nColumn = (nX - t.nPixelLeft) / t.nCellWidth, nRow = (nY - t.nTop) / t.nCellHeight;
    if (nColumn >= t.nGridCols || nRow >= t.nGridRows) {
        return nullptr;
    }
    int nItemX, nItemY;
    return D2Common::INVENTORY::Inventory::GetUnitAndXAndY(Inventory(), nColumn, nRow, &nItemX, &nItemY, RecordOf(nPage), static_cast<uint8_t>(nPage));
}

}  // namespace

bool IsOffered() { return OpenPage() != kMoveNoPage; }

bool IsOn() { return s_bOn && IsOffered(); }

void SetOn(bool bOn) { s_bOn = bOn && IsOffered(); }

bool TakesClicks() { return IsOffered() && (s_bOn || (GetAsyncKeyState(kKeyCtrl) & 0x8000)); }

bool IsUnderWay() { return !s_tGate.IsIdle() && IsPlaying() && s_tGate.HoldsHand(HandNow()); }

bool IsPending() { return !s_tGate.IsIdle() && IsPlaying(); }

bool IsWaiting(D2UnitStrc* pItem) {
    return !s_tGate.IsIdle() && pItem && UnitGetType(pItem) == UNIT_ITEM && static_cast<int>(UnitGetId(pItem)) == s_nItem;
}

void Move(D2UnitStrc* pItem) {
    const int nOpen = OpenPage();
    // Cursor types 6 and 8 identify or repair what is pressed next.
    if (IsUnderWay() || nOpen == kMoveNoPage || !pItem || HandItem() || Cursor::GetItemType() == 6 || Cursor::GetItemType() == 8) {
        return;
    }
    if (!s_tGate.IsIdle()) {  // the server still owes the last answer
        CannotSound();
        return;
    }
    const bool bCube = D2Common::ITEMS::Items::GetItemsTxtCode(pItem) == kCubeCode;
    const int nFrom = static_cast<int8_t>(D2Common::ITEMS::Items::GetContainingInventoryPage(pItem));
    const int nTarget = UnitGetMode(pItem) == eD2ItemAnimMode_ns::Container ? MoveTarget(nFrom, nOpen, bCube) : kMoveNoPage;
    Spot tRoom;
    if (nTarget == kMoveNoPage || !FindRoom(pItem, nTarget, &tRoom)) {
        CannotSound();
        return;
    }
    const int nItem = static_cast<int>(UnitGetId(pItem));
    const Spot tHome = {nFrom, D2Common::Units::GetXPosFromDynamicPathUnit(pItem), D2Common::Units::GetYPosFromDynamicPathUnit(pItem)};
    if (!Inv::PadLiftItem(pItem)) {
        return;
    }
    s_nItem = nItem;
    s_tHome = tHome;
    s_nTarget = nTarget;
    s_tGate.Lifted(static_cast<uint32_t>(GAME::Game::GetEntryIndex()), s_tPings.SentCount());
}

bool MoveAt(int nX, int nY) {
    const int nOpen = OpenPage();
    if (nOpen == kMoveNoPage) {
        return false;
    }
    Inv::InitializeiInventoryPages();
    D2UnitStrc* pItem = ItemAt(Inv::pInventoryGridScreenCoordinated, kMoveBag, nX, nY);
    if (!pItem) {
        const D2GridScreenCoordinates& t = nOpen == kMoveCube              ? Inv::pTransmogrifyBoxGridScreenCoordinates
                                           : GAME::Game::CheckExpansion() ? Inv::pBigBankPageGridScreenCoordinates
                                                                          : Inv::pBankPageGridScreenCoordinates;
        pItem = ItemAt(t, nOpen, nX, nY);
    }
    if (!pItem) {
        return false;
    }
    Move(pItem);
    return true;
}

void Step(bool bPlaying) {
    const bool bCan = bPlaying && IsPlaying();
    if (!bCan || !IsOffered()) {
        s_bOn = false;
    }
    if (s_tGate.IsIdle()) {
        return;
    }
    const uint32_t nTick = static_cast<uint32_t>(GAME::Game::GetEntryIndex());
    D2UnitStrc* pItem = UNIT::CUnit::UnitGetFromId(s_nItem, UNIT_ITEM);
    const MoveStep eStep = s_tGate.Step(bCan && pItem, bCan ? HandNow() : kMoveHandEmpty, nTick, GAME::Game::GetPing() / kTickMs, s_tPings.AnsweredCount());
    if (eStep == kMovePlace || eStep == kMovePlaceBack) {
        Place(nTick, eStep == kMovePlaceBack);
    } else if (eStep == kMoveForget && pItem) {
        UNIT::RemoveUninterruptableState(pItem);  // else no click would take it any more
    }
}

void PingSent() { s_tPings.Sent(); }

void PingAnswered() { s_tPings.Answered(); }

void NewGame() { s_tPings.Reset(); }

}  // namespace D2Client::UI::QuickMove

#endif  // !defined(_WIN32) && D2_BACKEND_POSIX
