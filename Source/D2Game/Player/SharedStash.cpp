// The shared stash in a running game (SharedStash.h). An item is in one place at every moment: on page 5, in the bytes of its page,
// or with the player.
#include "Source/D2Game/Player/SharedStash.h"

#if !defined(_WIN32) && D2_BACKEND_POSIX

#include <errno.h>
#include <stdio.h>
#include <string.h>

#include <algorithm>
#include <map>
#include <mutex>
#include <utility>

#include "Source/D2Client/D2ClientStrc.h"
#include "Source/D2Client/Game/Game/SGAMEDATA.h"
#include "Source/D2Common/Collision.h"
#include "Source/D2Common/D2Common.h"
#include "Source/D2Common/D2UnitStrc.h"
#include "Source/D2Common/DataTbls/ItemTbls.h"
#include "Source/D2Common/DataTbls/TokTbls.h"
#include "Source/D2Common/Dungeon/Dungeon.h"
#include "Source/D2Common/Inventory/Inventory.h"
#include "Source/D2Common/Items/Items.h"
#include "Source/D2Common/Stats/StatsEx.h"
#include "Source/D2Common/Units/Units.h"
#include "Source/D2Game/Game/Clients.h"
#include "Source/D2Game/Game/SCmd.h"
#include "Source/D2Game/Items/ItemMode.h"
#include "Source/D2Game/Items/Items/Drop.h"
#include "Source/D2Game/Player/Player.h"
#include "Source/D2Game/Player/PlayerSave.h"
#include "Source/D2Game/Player/PlayerSave2.h"
#include "Source/D2Game/Player/SharedStacks.h"
#include "Source/D2Game/Unit/Item.h"
#include "Source/D2Game/Unit/Party.h"
#include "Source/D2Game/Unit/SUnit.h"
#include "Source/D2Headers/D2SaveSize.h"
#include "Source/D2Headers/D2UnitAccess.h"
#include "Source/Fog/Source/SFile.h"
#include "Source/Fog/Src/LogManager.h"
#include "Source/StormMac/Win32Posix/Phone.h"

namespace Win32Posix { const std::string& ModId(); }  // its header clashes with d2_platform.h

namespace D2Game::PLAYER::SharedStash {

namespace {

namespace Inv = D2Common::INVENTORY::Inventory;
namespace It = D2Common::ITEMS::Items;
using StashFile::Bytes;
using StashFile::Item;
using StashFile::Stash;
using StashWire::Text;

constexpr uint32_t kItemFormat = 0x60;
constexpr uint32_t kCubeCode = 0x20786f62;  // "box "
constexpr int kCubeColumns = 3, kCubeRows = 4;
constexpr int kStashObject = 0x10b;
constexpr int kJoining = 3;  // D2ClientStrc::ConnectionState; 4 plays, 5 changes the act
constexpr size_t kReadAhead = 0x100;       // the item readers look a little past the end
constexpr size_t kMaxItemBytes = 0xffff;
constexpr size_t kStackSlack = 4096;       // more than all stacks together can grow by
constexpr size_t kTakenItemBytes = 64;     // more than one item off a stack has

struct Held {
    Stash tStash;  // without the open page's items
    StashFile::Fingerprint tBase;
    Text eClosed = StashWire::kTextNone;
    Whose eWhose = Whose::ThisPhone;
    Text eToTell = StashWire::kTextNone;
    bool bPagesClosed = false;  // made with other tables
    bool bChanged = false;      // since the last safe save
    bool bVisit = false;        // the client has had its stacks
    bool bToldFull = false;
    StashWire::Tab eTab = StashWire::kTabPersonal;
    int nPage = -1;               // the open shared page
    bool bPageChanged = false;    // since it was opened
    bool bTriedAway = false;      // LeaveIfAway could not put it away
    std::vector<Item> aOpened;    // the page as it was opened
    std::vector<Item> aNotShown;  // of those, the ones that are not on page 5
};

std::mutex g_tLock;

std::map<D2UnitStrc*, Held>& All() {
    static std::map<D2UnitStrc*, Held>* s_pAll = new std::map<D2UnitStrc*, Held>;
    return *s_pAll;
}

Held* Of(D2UnitStrc* pPlayer) {
    const std::lock_guard<std::mutex> tGuard(g_tLock);
    const auto it = All().find(pPlayer);
    return it == All().end() ? nullptr : &it->second;
}

D2ClientStrc* ClientOf(D2UnitStrc* pPlayer) { return UNIT::SUnit::UnitGetClient(pPlayer, __FILE__, __LINE__); }

// ---- answers ----

void Send(D2UnitStrc* pPlayer, const StashWire::Packet& tPacket) {
    uint8_t aBytes[StashWire::kPacketSize];
    StashWire::Encode(tPacket, aBytes);
    if (D2ClientStrc* pClient = ClientOf(pPlayer)) {
        GAME::SCmd::SendAddUnit0xA8SetState(pClient, aBytes, sizeof(aBytes));  // it sends any packet
    }
}

void Tell(D2UnitStrc* pPlayer, Text eText, uint32_t nValue = 0) {
    StashWire::Packet t;
    t.eKind = StashWire::kMessage;
    t.nText = eText;
    t.nValue = nValue;
    Send(pPlayer, t);
}

bool Refuse(D2UnitStrc* pPlayer, Text eText) {
    Tell(pPlayer, eText);
    return false;
}

Text WhyPagesClosed(const Held& t) { return t.eClosed != StashWire::kTextNone ? t.eClosed : t.bPagesClosed ? StashWire::kTextOtherTables : StashWire::kTextNone; }

void SendState(D2UnitStrc* pPlayer, const Held& t) {
    StashWire::Packet tPacket;
    tPacket.eKind = StashWire::kState;
    tPacket.ePlace = t.eTab;
    tPacket.nPage = static_cast<uint8_t>(t.nPage < 0 ? 0 : t.nPage);
    tPacket.nText = WhyPagesClosed(t);
    tPacket.nValue = t.tStash.nGold;
    Send(pPlayer, tPacket);
}

void SendGold(D2UnitStrc* pPlayer, const Held& t) {
    StashWire::Packet tPacket;
    tPacket.eKind = StashWire::kGold;
    tPacket.nValue = t.tStash.nGold;
    Send(pPlayer, tPacket);
}

uint8_t CountOf(const std::vector<StashFile::Stack>& aStacks, const StashFile::Code& tCode) {
    const auto it = std::find_if(aStacks.begin(), aStacks.end(), [&](const StashFile::Stack& t) { return t.tCode == tCode; });
    return it == aStacks.end() ? 0 : it->nCount;
}

void SendStacks(D2UnitStrc* pPlayer, const Held& t, const std::vector<StashFile::Stack>& aBefore) {
    for (int nTab = 0; nTab < StashWire::kTabCount; nTab++) {
        for (const SharedStacks::Place& tPlace : SharedStacks::ListOf(static_cast<StashWire::Tab>(nTab))) {
            const uint8_t nCount = CountOf(t.tStash.aStacks, tPlace.tCode);
            if (nCount != CountOf(aBefore, tPlace.tCode)) {
                StashWire::Packet tPacket;
                tPacket.eKind = StashWire::kStack;
                tPacket.nItemNumber = tPlace.nItemNumber;
                tPacket.nCount = nCount;
                Send(pPlayer, tPacket);
            }
        }
    }
}

// ---- where the player is ----

bool InTown(D2UnitStrc* pUnit) {
    D2RoomStrc* pRoom = D2Common::Units::UnitGetRoom(pUnit);
    return pRoom && D2Common::DUNGEON::Dungeon::DrlgRoomIsRoomInTown(pRoom);
}

bool IsAtStash(SGAMEDATA* pGame, D2UnitStrc* pPlayer) {
    eD2UnitType eType;
    uint32_t nNumber;
    if (UNIT::SUnit::CheckForModeZeroDeath(pPlayer) || !UNIT::SUnit::GetInteractInfo(pPlayer, &eType, &nNumber) || eType != UNIT_OBJECT) {
        return false;
    }
    D2UnitStrc* pStash = UNIT::SUnit::FindUnitFromTable(pGame, UNIT_OBJECT, nNumber);
    return pStash && UnitGetClass(pStash) == kStashObject && pStash->nAct == pPlayer->nAct && InTown(pStash) && InTown(pPlayer);
}

// "Off for this mod" when its row 5 is not a shared page.
bool HasPageSize() {
    D2GridScreenCoordinates tGrid = {};
    D2Common::DATATBLS::TokTbls::GetGridDimensions(INVPAGE_Monster, 0, &tGrid);
    return tGrid.nGridCols == StashFile::kPageSide && tGrid.nGridRows == StashFile::kPageSide;
}

// ---- items and bytes ----

bool BytesOf(D2UnitStrc* pItem, Bytes* pa) {
    pa->resize(kMaxItemBytes);
    const int32_t nSize = It::SerializeItem(pItem, pa->data(), pa->size(), (D2StatListExStrc*)0x1, 1, 0);
    pa->resize(nSize > 0 ? static_cast<size_t>(nSize) : 0);
    return nSize > 0;
}

StashFile::Code CodeOf(D2UnitStrc* pItem) {
    const uint32_t nCode = It::GetItemsTxtCode(pItem);
    StashFile::Code t;
    memcpy(t.data(), &nCode, t.size());
    return t;
}

bool Describe(D2UnitStrc* pItem, Item* pt) {
    char nWidth, nHeight;
    It::GetItemsTxtWidthAndHeight(pItem, &nWidth, &nHeight, __FILE__, __LINE__);
    pt->tCode = CodeOf(pItem);
    pt->nWidth = static_cast<uint8_t>(nWidth);
    pt->nHeight = static_cast<uint8_t>(nHeight);
    pt->nX = static_cast<uint8_t>(D2Common::Units::GetXPosFromDynamicPathUnit(pItem));
    pt->nY = static_cast<uint8_t>(D2Common::Units::GetYPosFromDynamicPathUnit(pItem));
    return BytesOf(pItem, &pt->aBytes);
}

std::vector<D2UnitStrc*> ItemsOnPage(D2UnitStrc* pPlayer) {
    std::vector<D2UnitStrc*> a;
    for (D2UnitStrc* p = Inv::GetFirstItem(pPlayer->pInventory); p; p = Inv::GetNextItem(p)) {
        if (IsOnSharedPage(pPlayer, p)) {
            a.push_back(p);
        }
    }
    return a;
}

// One unit out of the bytes at *pnAt. Null when they are not whole.
D2UnitStrc* ReadUnit(SGAMEDATA* pGame, Bytes& aPadded, size_t nSize, size_t* pnAt, uint32_t* pnSockets) {
    if (*pnAt >= nSize) {
        return nullptr;
    }
    uint8_t* p = aPadded.data() + *pnAt;
    const size_t nLeft = nSize - *pnAt;
    D2UnitDataItemDetailsStrc tDetails = {};
    tDetails.classId = -1;
    int nUsed = 0;
    if (!It::ITEMSReadInfoFromStreamVersioned(p, nLeft, 1, &tDetails, kItemFormat) || static_cast<int>(tDetails.classId) < 0) {
        return nullptr;
    }
    D2UnitStrc* pUnit = ITEMS::Items::Drop::ITEMSCreateEx(pGame, nullptr, p, nLeft, 1, &tDetails, &nUsed, kItemFormat);
    if (pUnit && (nUsed <= 0 || static_cast<size_t>(nUsed) > nLeft)) {
        UNIT::SUnit::FreeServerUnit(pGame, pUnit);
        return nullptr;
    }
    *pnAt += pUnit ? static_cast<size_t>(nUsed) : 0;
    *pnSockets = tDetails.usedSockets;
    return pUnit;
}

// The item with what is in its sockets, lying nowhere yet. Null, and nothing made, unless all of the bytes were understood.
D2UnitStrc* MakeItem(SGAMEDATA* pGame, D2UnitStrc* pPlayer, const Item& tItem) {
    Bytes aPadded = tItem.aBytes;
    aPadded.resize(tItem.aBytes.size() + kReadAhead);
    size_t nAt = 0;
    uint32_t nSockets = 0, nNone = 0;
    D2UnitStrc* pUnit = ReadUnit(pGame, aPadded, tItem.aBytes.size(), &nAt, &nSockets);
    if (!pUnit) {
        return nullptr;
    }
    bool bWhole = CodeOf(pUnit) == tItem.tCode;
    for (uint32_t i = 0; bWhole && i < nSockets; i++) {
        D2UnitStrc* pInside = ReadUnit(pGame, aPadded, tItem.aBytes.size(), &nAt, &nNone);
        bWhole = pInside != nullptr;
        if (pInside && PlayerSave::PlrSaveRestoreItemToUnit(pGame, pPlayer, pInside, pUnit) != 0) {
            UNIT::SUnit::FreeServerUnit(pGame, pInside);
            bWhole = false;
        }
    }
    bWhole = bWhole && nAt == tItem.aBytes.size() && (!(It::GetItemDataD2ItemFlag(pUnit) & ITEMFLAG_RUNEWORD) || It::CalcRunewordByItem(pUnit));
    if (!bWhole) {
        UNIT::SUnit::FreeServerUnit(pGame, pUnit);
        return nullptr;
    }
    return pUnit;
}

// ---- the open page ----

void SendPointerItem(D2UnitStrc* pPlayer) {
    D2UnitStrc* pHand = Inv::INVENTORYGetHandItem(pPlayer->pInventory);
    D2ClientStrc* pClient = ClientOf(pPlayer);
    if (pHand && pClient) {
        // The client puts its pointer down with every item that comes to or goes from a page.
        GAME::SCmd::SendItemToCursor(pClient, pPlayer, pHand);
    }
}

}  // namespace

// As at the frame's end. What waits from earlier packets must reach the client before this command's items, and the pointer's item last.
void SendQueuedItems(SGAMEDATA* pGame, D2UnitStrc* pPlayer) {
    if (!UNIT::HasPendingInventoryUpdates(pGame, pPlayer)) {
        return;
    }
    for (D2ClientStrc* p = pGame->pClient; p; p = p->pNext) {
        if (p->ConnectionState >= kJoining) {
            UNIT::SendUpdatedItemsToClient(pGame, pPlayer, p, nullptr);
            GAME::SCmd::SendItemUpdateModifiers(p, pPlayer);
            GAME::SCmd::SendItemUpdateRequirementsMet(p, pPlayer, 0);
        }
    }
    UNIT::ProcessInventoryUpdates(pGame, pPlayer);
}

namespace {

// The open page as bytes. Its items stay where they are.
bool PageNow(D2UnitStrc* pPlayer, const Held& t, std::vector<Item>* pa) {
    if (!t.bPageChanged) {
        *pa = t.aOpened;
        return true;
    }
    pa->clear();
    for (D2UnitStrc* p : ItemsOnPage(pPlayer)) {
        Item tItem;
        if (!Describe(p, &tItem)) {
            return false;
        }
        pa->push_back(std::move(tItem));
    }
    pa->insert(pa->end(), t.aNotShown.begin(), t.aNotShown.end());
    return true;
}

// The whole stash as a file. ptMore: one item more, on any page.
bool BuildAll(D2UnitStrc* pPlayer, const Held& t, StashFile::Kind eKind, const Item* ptMore, Bytes* pa) {
    Stash tAll = t.tStash;
    if (t.nPage >= 0 && !PageNow(pPlayer, t, &tAll.aPages[static_cast<size_t>(t.nPage)])) {
        return false;
    }
    if (ptMore) {
        tAll.aPages[0].push_back(*ptMore);
    }
    return StashFile::Build(tAll, Win32Posix::ModId(), eKind, pa);
}

// The same for the game's step: no copy of the stash, and without its checksum.
bool BuildNow(D2UnitStrc* pPlayer, const Held& t, StashFile::Kind eKind, Bytes* pa) {
    std::vector<Item> aOpen;
    if (t.nPage >= 0 && t.bPageChanged && !PageNow(pPlayer, t, &aOpen)) {
        return false;
    }
    return StashFile::BuildUnsealed(t.tStash, Win32Posix::ModId(), eKind, pa, t.nPage, t.bPageChanged ? &aOpen : &t.aOpened);
}

void OpenPage(SGAMEDATA* pGame, D2UnitStrc* pPlayer, Held& t, int nPage) {
    D2ClientStrc* pClient = ClientOf(pPlayer);
    std::vector<Item>& aPage = t.tStash.aPages[static_cast<size_t>(nPage)];
    t.aNotShown.clear();
    for (const Item& tItem : aPage) {
        D2UnitStrc* p = MakeItem(pGame, pPlayer, tItem);
        if (p) {
            D2Common::Units::ChangeAnimMode(p, Container);
        }
        if (!p || !Inv::PlaceItemAtCoords(pPlayer->pInventory, p, tItem.nX, tItem.nY, INVPAGE_Monster, 0, kPage)) {
            if (p) {
                UNIT::SUnit::FreeServerUnit(pGame, p);
            }
            t.aNotShown.push_back(tItem);
            continue;
        }
        p->eUnitFlags &= ~UNITFLAG_TARGETABLE;
        if (pClient) {
            GAME::SCmd::SendItemPutInContainer(pClient, pPlayer, p, 0);
        }
    }
    t.aOpened = std::move(aPage);
    aPage.clear();
    t.nPage = nPage;
    t.bPageChanged = false;
    SendPointerItem(pPlayer);
    if (!t.aNotShown.empty()) {
        Tell(pPlayer, StashWire::kTextNotShown, static_cast<uint32_t>(t.aNotShown.size()));
    }
}

StashFile::Kind KindOf(D2UnitStrc* pPlayer) {
    D2ClientStrc* pClient = ClientOf(pPlayer);
    return pClient && (GAME::Clients::GetCharacterStatus(pClient) & PLAYERSTATUS_Hardcore) ? StashFile::Kind::Hardcore : StashFile::Kind::Softcore;
}

// All items to bytes first, and only then freed. False, and nothing changed, when one can't be written.
bool ClosePage(SGAMEDATA* pGame, D2UnitStrc* pPlayer, Held& t) {
    if (t.nPage < 0) {
        return true;
    }
    std::vector<Item> aPage;
    Bytes aFile;
    if (!PageNow(pPlayer, t, &aPage) || !BuildAll(pPlayer, t, KindOf(pPlayer), nullptr, &aFile)) {
        return Refuse(pPlayer, StashWire::kTextPageStays);
    }
    t.tStash.aPages[static_cast<size_t>(t.nPage)] = std::move(aPage);
    t.nPage = -1;
    t.aOpened.clear();
    t.aNotShown.clear();
    D2ClientStrc* pClient = ClientOf(pPlayer);
    for (D2UnitStrc* p : ItemsOnPage(pPlayer)) {
        if (pClient) {
            It::SetItemDataPreviousPage(p, kPage);
            GAME::SCmd::SendRemoveItemFromContainer(pClient, pPlayer, p, ITEMFLAG_REMOVED);
        }
        ITEMS::ItemMode::DeleteItemFromInventory(pGame, pPlayer, p, 0);
    }
    SendPointerItem(pPlayer);
    return true;
}

// ---- may it ----

// The player's stash, when page 5 can be used at this moment.
Held* OpenPageOf(SGAMEDATA* pGame, D2UnitStrc* pPlayer) {
    Held* pt = Of(pPlayer);
    return pt && pt->nPage >= 0 && IsAtStash(pGame, pPlayer) ? pt : nullptr;
}

bool IsOwn(D2UnitStrc* pPlayer, D2UnitStrc* pItem) { return pItem && Inv::CheckDoItemBelongToInventory(pPlayer->pInventory, pItem); }

int CarryOneIndex(D2UnitStrc* pItem) {
    if (It::GetItemQuality(pItem) != QUALITY_UNIQUE) {
        return -1;
    }
    const int nIndex = It::GetItemDataFileIndex(pItem);
    if (nIndex < 0 || nIndex >= static_cast<int>(It::sgptDataTable->nTxtUniqueItemsSize)) {
        return -1;
    }
    return It::sgptDataTable->pTxtUniqueItems[nIndex].aFlagBytes[0] & 4 ? nIndex : -1;
}

// The pick-up rule of ItemMode's sCheckDuplicateQuestItem, over all that the player carries.
bool CarriesSuchOne(D2UnitStrc* pPlayer, D2UnitStrc* pItem) {
    const int nIndex = CarryOneIndex(pItem);
    if (nIndex < 0) {
        return false;
    }
    D2UnitStrc* pHand = Inv::INVENTORYGetHandItem(pPlayer->pInventory);
    if (pHand && pHand != pItem && CarryOneIndex(pHand) == nIndex) {
        return true;
    }
    for (D2UnitStrc* p = Inv::GetFirstItem(pPlayer->pInventory); p; p = Inv::GetNextItem(p)) {
        if (p != pItem && !IsOnSharedPage(pPlayer, p) && It::GetContainingInventoryPage(p) != INVPAGE_TRADEGRID1 && CarryOneIndex(p) == nIndex) {
            return true;
        }
    }
    return false;
}

// MayEnter, wherever on the page it is to lie.
bool MayEnterPage(SGAMEDATA* pGame, D2UnitStrc* pPlayer, D2UnitStrc* pItem) {
    Held* pt = OpenPageOf(pGame, pPlayer);
    if (!pt || !IsOwn(pPlayer, pItem) || IsOnSharedPage(pPlayer, pItem)) {
        return false;
    }
    const D2ItemsTxt* pTxt = D2Common::DATATBLS::ItemTbls::ItemsGetLine(UnitGetClass(pItem));
    if (static_cast<uint32_t>(pTxt->dwCode) == kCubeCode) {
        return Refuse(pPlayer, StashWire::kTextCube);
    }
    if (pTxt->bQuest) {
        return Refuse(pPlayer, StashWire::kTextQuestItem);
    }
    Item tItem;
    Bytes aFile;
    const bool bBytes = Describe(pItem, &tItem);
    tItem.nX = tItem.nY = 0;
    if (!bBytes || !BuildAll(pPlayer, *pt, KindOf(pPlayer), &tItem, &aFile)) {
        return Refuse(pPlayer, StashWire::kTextStashTooLarge);
    }
    NoteChanged(pPlayer);
    return true;
}

bool MakeCharacter(SGAMEDATA* pGame, D2UnitStrc* pPlayer, Bytes* pa) {
    eD2UnitType eType = UNIT_COUNT;
    uint32_t nNumber;
    const bool bTrades = UNIT::SUnit::GetInteractInfo(pPlayer, &eType, &nNumber) && eType == UNIT_PLAYER;
    pa->resize(D2_SAVE_FILE_MAX);
    int nSize = 0;
    PlayerSave2::CreateSaveFile(pGame, pPlayer, pa->data(), &nSize, D2_SAVE_FILE_MAX, bTrades, 0);
    pa->resize(nSize > 0 ? static_cast<size_t>(nSize) : 0);
    return nSize > 0;
}

bool CharacterCanHold(SGAMEDATA* pGame, D2UnitStrc* pPlayer, size_t nMore) {
    Bytes aCharacter;
    return MakeCharacter(pGame, pPlayer, &aCharacter) && aCharacter.size() + nMore <= D2_SAVE_FILE_MAX;
}

// ---- commands ----

bool OpenTab(SGAMEDATA* pGame, D2UnitStrc* pPlayer, Held& t, const StashWire::OpenTab& tTo) {
    if (StashWire::IsStackTab(tTo.eTab) && SharedStacks::ListOf(tTo.eTab).empty()) {
        return false;
    }
    const bool bStacks = t.eClosed == StashWire::kTextNone;
    const bool bShared = tTo.eTab == StashWire::kTabShared;
    if (!t.bVisit) {
        t.bVisit = true;
        if (bStacks) {
            SendStacks(pPlayer, t, {});
        }
        if (t.eToTell != StashWire::kTextNone) {
            Tell(pPlayer, std::exchange(t.eToTell, StashWire::kTextNone));
        }
    }
    const bool bThere = bShared && t.nPage == tTo.nPage;
    if (!bThere && ClosePage(pGame, pPlayer, t)) {
        t.eTab = tTo.eTab;
        if (bShared && WhyPagesClosed(t) == StashWire::kTextNone) {  // a closed tab shows why, and no page is open
            OpenPage(pGame, pPlayer, t, tTo.nPage);
        }
    }
    SendState(pPlayer, t);
    return true;
}

// Whether the item, lying there, would touch one that could not be shown.
bool IsOnHidden(const Held& t, D2UnitStrc* pItem, int nX, int nY) {
    char nWidth, nHeight;
    It::GetItemsTxtWidthAndHeight(pItem, &nWidth, &nHeight, __FILE__, __LINE__);
    return std::any_of(t.aNotShown.begin(), t.aNotShown.end(), [&](const Item& i) {
        return nX < i.nX + i.nWidth && i.nX < nX + nWidth && nY < i.nY + i.nHeight && i.nY < nY + nHeight;
    });
}

// The game's own choice, or the first place column by column when that one touches an item that could not be shown.
bool FindPlaceFor(SGAMEDATA* pGame, D2UnitStrc* pPlayer, const Held& t, D2UnitStrc* pItem, int nPage, int* pnX, int* pnY) {
    const int32_t nRecord = D2Common::Units::GetInventoryRecordId(pPlayer, static_cast<uint8_t>(nPage), pGame->bExpansion);
    if (!Inv::FindItemGridPosition(pPlayer->pInventory, pItem, nRecord, pnX, pnY, static_cast<uint8_t>(nPage))) {
        return false;
    }
    if (nPage != kPage || !IsOnHidden(t, pItem, *pnX, *pnY)) {
        return true;
    }
    for (int i = 0; i < StashFile::kPageSide * StashFile::kPageSide; i++) {
        *pnX = i / StashFile::kPageSide;
        *pnY = i % StashFile::kPageSide;
        D2UnitStrc* pThere = nullptr;
        int nThere = 0;
        if (Inv::CheckGridCollisions(pPlayer->pInventory, pItem, *pnX, *pnY, nRecord, &pThere, &nThere, static_cast<uint8_t>(nPage)) &&
            !IsOnHidden(t, pItem, *pnX, *pnY)) {
            return true;
        }
    }
    return false;
}

// The item's way over the pointer, as a player moves it. The place was found before.
bool Carry(SGAMEDATA* pGame, D2UnitStrc* pPlayer, const Held& t, D2UnitStrc* pItem, int nPage, Text eFull) {
    int nX, nY;
    if (!FindPlaceFor(pGame, pPlayer, t, pItem, nPage, &nX, &nY)) {
        Tell(pPlayer, eFull);
        return true;
    }
    uint32_t nBad = 0;
    if (!ITEMS::ItemMode::TakeItemToCursor(pGame, pPlayer, UnitGetId(pItem), &nBad, 1, 0, nullptr, 0)) {
        return false;
    }
    It::SetItemDataPage(pItem, static_cast<eInventoryPage>(nPage));
    if (!ITEMS::ItemMode::ItemToInventory((char*)__FILE__, __LINE__, pGame, pPlayer, UnitGetId(pItem), nX, nY, 0, 1, nullptr)) {
        It::SetItemDataPage(pItem, INVPAGE_None);
        return true;  // it is on the pointer now
    }
    It::EditItemDataItemFlag(pItem, ITEMFLAG_RELOAD, 1);  // the client takes it off its old place first
    return true;
}

bool PutOnStack(SGAMEDATA* pGame, D2UnitStrc* pPlayer, Held& t, D2UnitStrc* pItem) {
    Bytes aFile;
    if (!BuildAll(pPlayer, t, KindOf(pPlayer), nullptr, &aFile) || aFile.size() + kStackSlack > StashFile::kMaxStashBytes) {
        Tell(pPlayer, StashWire::kTextStashTooLarge);
        return true;
    }
    const std::vector<StashFile::Stack> aBefore = t.tStash.aStacks;
    const Text eText = SharedStacks::Put(pGame, pPlayer, pItem);
    if (eText != StashWire::kTextNone) {
        Tell(pPlayer, eText);
        return true;
    }
    t.bChanged = true;
    SendStacks(pPlayer, t, aBefore);
    return true;
}

bool MoveItem(SGAMEDATA* pGame, D2UnitStrc* pPlayer, Held& t, uint32_t nNumber) {
    D2UnitStrc* pItem = UNIT::SUnit::FindUnitFromTable(pGame, UNIT_ITEM, nNumber);
    if (!IsOwn(pPlayer, pItem) || UnitGetMode(pItem) != Container || Inv::INVENTORYGetHandItem(pPlayer->pInventory)) {
        return false;
    }
    if (IsOnSharedPage(pPlayer, pItem)) {
        return !MayLeave(pGame, pPlayer, pItem) || Carry(pGame, pPlayer, t, pItem, INVPAGE_INVENTORY, StashWire::kTextBagFull);
    }
    const eInventoryPage ePage = It::GetContainingInventoryPage(pItem);
    const bool bInCube = ePage == INVPAGE_CUBE && t.eClosed == StashWire::kTextNone && t.eTab >= StashWire::kTabGems && t.eTab <= StashWire::kTabRunes && HasCubeBelowStacks(pGame, pPlayer);
    if (bInCube || (ePage == INVPAGE_STASH && t.eTab == StashWire::kTabPersonal)) {
        return Carry(pGame, pPlayer, t, pItem, INVPAGE_INVENTORY, StashWire::kTextBagFull);
    }
    if (ePage != INVPAGE_INVENTORY) {
        return false;
    }
    uint16_t nItemNumber;
    if (t.eClosed == StashWire::kTextNone && SharedStacks::May(pGame, pItem, &nItemNumber)) {
        return PutOnStack(pGame, pPlayer, t, pItem);
    }
    if (t.eTab == StashWire::kTabPersonal) {
        return Carry(pGame, pPlayer, t, pItem, INVPAGE_STASH, StashWire::kTextPageFull);
    }
    if (t.eClosed != StashWire::kTextNone || (t.eTab == StashWire::kTabShared && t.nPage < 0)) {
        Tell(pPlayer, WhyPagesClosed(t));
        return true;
    }
    if (t.eTab == StashWire::kTabShared) {
        return !MayEnterPage(pGame, pPlayer, pItem) || Carry(pGame, pPlayer, t, pItem, kPage, StashWire::kTextPageFull);
    }
    Tell(pPlayer, StashWire::kTextNoStack);
    return true;
}

bool TakeStack(SGAMEDATA* pGame, D2UnitStrc* pPlayer, Held& t, const StashWire::Take& tTake) {
    StashWire::Tab eTab;
    int nPlace;
    if (!SharedStacks::FindPlace(tTake.nItemNumber, &eTab, &nPlace) ||
        (tTake.eTarget == StashWire::kToPointer && Inv::INVENTORYGetHandItem(pPlayer->pInventory))) {
        return false;
    }
    if (!CharacterCanHold(pGame, pPlayer, std::min<size_t>(tTake.nCount, StashFile::kMaxStack) * kTakenItemBytes)) {
        Tell(pPlayer, StashWire::kTextCharacterTooLarge);
        return true;
    }
    const std::vector<StashFile::Stack> aBefore = t.tStash.aStacks;
    int nTaken = 0;
    const Text eText = SharedStacks::Take(pGame, pPlayer, tTake, &nTaken);
    t.bChanged = t.bChanged || nTaken > 0;
    SendStacks(pPlayer, t, aBefore);
    if (eText != StashWire::kTextNone) {
        Tell(pPlayer, eText);
    }
    return true;
}

bool StoreAll(SGAMEDATA* pGame, D2UnitStrc* pPlayer, Held& t) {
    Bytes aFile;
    if (!BuildAll(pPlayer, t, KindOf(pPlayer), nullptr, &aFile) || aFile.size() + kStackSlack > StashFile::kMaxStashBytes) {
        Tell(pPlayer, StashWire::kTextStashTooLarge);
        return true;
    }
    const std::vector<StashFile::Stack> aBefore = t.tStash.aStacks;
    const int nLeft = SharedStacks::StoreAll(pGame, pPlayer);
    t.bChanged = true;
    SendStacks(pPlayer, t, aBefore);
    if (nLeft > 0) {
        Tell(pPlayer, StashWire::kTextLeftOver, static_cast<uint32_t>(nLeft));
    }
    return true;
}

// As much of it as fits on the other side, as the game's own gold button does.
bool MoveGold(D2UnitStrc* pPlayer, Held& t, uint32_t nAmount, bool bIn) {
    const int32_t nPocketNow = D2Common::Stats::StatsEx::StatsGetCurrentStat(pPlayer, UNITSTAT_gold, 0);
    const uint32_t nPocket = nPocketNow > 0 ? static_cast<uint32_t>(nPocketNow) : 0;
    const uint32_t nLimit = static_cast<uint32_t>(D2Common::Units::GetInventoryGoldLimit(pPlayer));
    const uint32_t nFrom = bIn ? nPocket : t.tStash.nGold, nTo = bIn ? t.tStash.nGold : nPocket, nMax = bIn ? StashFile::kMaxGold : nLimit;
    if (nAmount == 0 || nAmount > nFrom) {
        return false;
    }
    const uint32_t nMoved = std::min(nAmount, nTo < nMax ? nMax - nTo : 0);
    if (nMoved == 0) {
        Tell(pPlayer, StashWire::kTextGoldFull);
        return true;
    }
    t.tStash.nGold = bIn ? t.tStash.nGold + nMoved : t.tStash.nGold - nMoved;
    UNIT::Party::ChangeGoldForPlayer(pPlayer, UNITSTAT_gold, bIn ? -static_cast<int32_t>(nMoved) : static_cast<int32_t>(nMoved));
    t.bChanged = true;
    SendGold(pPlayer, t);
    return true;
}

// ---- saving ----

void NoteKept(const StashFile::Written& t, const char* szName) {
    if (!t.sKeptStash.empty()) {
        Fog::Src::LogManager::LogFileWriteStringToFile((char*)"The shared stash was changed outside; kept as %s", t.sKeptStash.c_str());
        Phone::NoteWords(StashWire::Words(StashWire::kTextStashKept));
    }
    if (!t.sKeptCharacter.empty()) {
        Fog::Src::LogManager::LogFileWriteStringToFile((char*)"%s was changed outside; kept as %s", szName, t.sKeptCharacter.c_str());
        char szText[128];
        snprintf(szText, sizeof(szText), StashWire::Words(StashWire::kTextCharacterKept), szName);
        Phone::NoteWords(szText);
    }
    if (!t.sAsideFile.empty()) {
        Fog::Src::LogManager::LogFileWriteStringToFile((char*)"An unfinished save of %s went aside to %s", t.sAsideName.c_str(), t.sAsideFile.c_str());
    }
}

}  // namespace

// ---- the state of one player ----

// What decides how an item is written: the codes with their simple flag, and the widths of the stats.
uint32_t TablesNow() {
    uint32_t nHash = 2166136261u;
    const auto Add = [&nHash](uint32_t n) {
        for (int i = 0; i < 4; i++, n >>= 8) {
            nHash = (nHash ^ (n & 0xff)) * 16777619u;
        }
    };
    const int nItems = D2Common::DATATBLS::ItemTbls::ItemsGetSize()->nSize;
    for (int i = 0; i < nItems; i++) {
        const D2ItemsTxt* pTxt = D2Common::DATATBLS::ItemTbls::ItemsGetLine(i);
        Add(static_cast<uint32_t>(pTxt->dwCode));
        Add(pTxt->bCompactSave);
    }
    const D2DataTableTxtStrc* pTables = It::sgptDataTable;
    for (int i = 0; i < static_cast<int>(pTables->nTxtItemStatCostSize); i++) {
        const D2ItemStatCostTxt& t = pTables->pTxtItemStatCost[i];
        Add(t.saveBits[0]);
        Add(static_cast<uint32_t>(t.saveAdd[0]));
        Add(static_cast<uint32_t>(t.saveParamBits));
        Add(t.encode);
    }
    return nHash;
}

bool Begin(SGAMEDATA* pGame, D2UnitStrc* pPlayer, StashFile::State eState, const Bytes& aBytes, const StashFile::Fingerprint& tBase, Text eClosed, Whose eWhose) {
    Held t;
    t.eWhose = eWhose;
    t.tBase = tBase;
    t.eClosed = eClosed;
    switch (eState) {
        case StashFile::State::Missing:
            break;
        case StashFile::State::Whole:
            if (StashFile::Parse(aBytes, Win32Posix::ModId(), KindOf(pPlayer), &t.tStash) != StashFile::State::Whole) {
                return false;
            }
            break;
        case StashFile::State::TooNew:
            t.eClosed = eClosed != StashWire::kTextNone ? eClosed : StashWire::kTextTooNew;
            break;
        case StashFile::State::Damaged:
        case StashFile::State::NotNow:
            t.eClosed = eClosed != StashWire::kTextNone ? eClosed : StashWire::kTextDamaged;
            break;
    }
    if (t.eClosed == StashWire::kTextNone && !pGame->bExpansion) {
        t.eClosed = StashWire::kTextClassic;
    }
    const uint32_t nTables = TablesNow();
    const bool bNoItems = std::all_of(t.tStash.aPages.begin(), t.tStash.aPages.end(), [](const std::vector<Item>& a) { return a.empty(); });
    if (bNoItems) {
        t.tStash.nTables = nTables;
    }
    t.bPagesClosed = t.tStash.nTables != nTables;
    const std::lock_guard<std::mutex> tGuard(g_tLock);
    All()[pPlayer] = std::move(t);
    return true;
}

void End(D2UnitStrc* pPlayer) {
    const std::lock_guard<std::mutex> tGuard(g_tLock);
    All().erase(pPlayer);
}

void Empty(SGAMEDATA* pGame, D2UnitStrc* pPlayer) {
    for (D2UnitStrc* p : ItemsOnPage(pPlayer)) {
        ITEMS::ItemMode::DeleteItemFromInventory(pGame, pPlayer, p, 0);
    }
    End(pPlayer);
}

Stash* StashOf(D2UnitStrc* pPlayer) {
    Held* pt = Of(pPlayer);
    return pt && pt->eClosed == StashWire::kTextNone ? &pt->tStash : nullptr;
}

void NoteChanged(D2UnitStrc* pPlayer) {
    if (Held* pt = Of(pPlayer)) {
        pt->bChanged = true;
        pt->bPageChanged = true;
    }
}

bool HasChanged(D2UnitStrc* pPlayer) {
    const Held* pt = Of(pPlayer);
    return pt && pt->bChanged;
}

void TellAtStash(D2UnitStrc* pPlayer, Text eText) {
    if (Held* pt = Of(pPlayer)) {
        pt->eToTell = eText;
    }
}

// ---- page 5 ----

bool IsOnSharedPage(D2UnitStrc* pPlayer, D2UnitStrc* pItem) {
    if (!pPlayer || !pPlayer->pInventory || UnitGetType(pPlayer) != UNIT_PLAYER || !pItem || UnitGetType(pItem) != UNIT_ITEM || UnitGetMode(pItem) != Container ||
        !pItem->pUnitData.pUnitDataItem || It::GetContainingInventoryPage(pItem) != kPage) {
        return false;
    }
    const D2ItemInventoryNodeStrc& tNode = pItem->pUnitData.pUnitDataItem->sInvNode;
    // sPlaceItemInGrid counts the grids from 1, and the pages come after two others.
    return tNode.pInventory == pPlayer->pInventory && static_cast<int>(tNode.eInventoryGrid) == INVENTORY_GRID_INVENTORY + kPage + 1;
}

bool MayEnter(SGAMEDATA* pGame, D2UnitStrc* pPlayer, D2UnitStrc* pItem, int nX, int nY) {
    const Held* pt = OpenPageOf(pGame, pPlayer);
    if (pt && IsOwn(pPlayer, pItem) && IsOnHidden(*pt, pItem, nX, nY)) {
        Tell(pPlayer, StashWire::kTextNotShown, static_cast<uint32_t>(pt->aNotShown.size()));
        return false;
    }
    return MayEnterPage(pGame, pPlayer, pItem);
}

bool MayLeave(SGAMEDATA* pGame, D2UnitStrc* pPlayer, D2UnitStrc* pItem) {
    if (!OpenPageOf(pGame, pPlayer) || !IsOnSharedPage(pPlayer, pItem)) {
        return false;
    }
    if (CarriesSuchOne(pPlayer, pItem)) {
        return Refuse(pPlayer, StashWire::kTextOnlyOne);
    }
    Bytes aItem;
    if (!BytesOf(pItem, &aItem) || !CharacterCanHold(pGame, pPlayer, aItem.size())) {
        return Refuse(pPlayer, StashWire::kTextCharacterTooLarge);
    }
    NoteChanged(pPlayer);
    return true;
}

bool MayChange(SGAMEDATA* pGame, D2UnitStrc* pPlayer, D2UnitStrc* pItem) {
    if (!OpenPageOf(pGame, pPlayer) || !IsOnSharedPage(pPlayer, pItem)) {
        return false;
    }
    NoteChanged(pPlayer);
    return true;
}

bool Leave(SGAMEDATA* pGame, D2UnitStrc* pPlayer) {
    Held* pt = Of(pPlayer);
    if (!pt) {
        return true;
    }
    const bool bClosed = ClosePage(pGame, pPlayer, *pt);
    if (bClosed) {
        pt->eTab = StashWire::kTabPersonal;
        pt->bVisit = false;
    }
    D2ClientStrc* pClient = ClientOf(pPlayer);
    if (pt->bChanged && pClient) {
        PlayerSave::SaveGameAllGameTypes(pGame, pPlayer, GAME::Clients::GetCharName(pClient), 0);
    }
    return bClosed;
}

void LeaveIfAway(SGAMEDATA* pGame, D2UnitStrc* pPlayer) {
    Held* pt = Of(pPlayer);
    if (!pt || pt->nPage < 0) {
        return;
    }
    if (IsAtStash(pGame, pPlayer)) {
        pt->bTriedAway = false;
    } else if (!pt->bTriedAway) {
        pt->bTriedAway = !Leave(pGame, pPlayer);
    }
}

// ---- the Horadric Cube below the stacks ----

bool IsOwnCube(D2UnitStrc* pPlayer, D2UnitStrc* pItem) {
    if (!pItem || UnitGetType(pItem) != UNIT_ITEM || UnitGetMode(pItem) != Container || !IsOwn(pPlayer, pItem) || It::GetItemsTxtCode(pItem) != kCubeCode) {
        return false;
    }
    const eInventoryPage ePage = It::GetContainingInventoryPage(pItem);
    return ePage == INVPAGE_INVENTORY || ePage == INVPAGE_STASH;
}

bool HasCubeBelowStacks(SGAMEDATA* pGame, D2UnitStrc* pPlayer) {
    D2GridScreenCoordinates tGrid = {};
    D2Common::DATATBLS::TokTbls::GetGridDimensions(D2Common::Units::GetInventoryRecordId(pPlayer, INVPAGE_CUBE, pGame->bExpansion), 0, &tGrid);
    if (tGrid.nGridCols != kCubeColumns || tGrid.nGridRows != kCubeRows) {
        return false;
    }
    for (D2UnitStrc* p = Inv::GetFirstItem(pPlayer->pInventory); p; p = Inv::GetNextItem(p)) {
        if (IsOwnCube(pPlayer, p)) {
            return true;
        }
    }
    return false;
}

// ---- commands ----

// Arrows or bolts from the ground onto the carried stacks when a quiver of the kind is worn, with the checks of InteractOrPick and PickToInventory.
static bool FillQuiver(SGAMEDATA* pGame, D2UnitStrc* pPlayer, uint32_t nItem) {
    constexpr int kReach = 4, kBlocking = COLLIDE_WALL | COLLIDE_DOOR;
    D2UnitStrc* pItem = UNIT::SUnit::FindUnitFromTable(pGame, UNIT_ITEM, nItem);
    if (!pItem || UnitGetMode(pItem) != Ground || !It::GetTxtItemTypesQuiver(pItem) || !It::GetTxtItemTypesAutostack(pItem) ||
        D2Common::Stats::StatsEx::StatsGetCurrentStat(pItem, UNITSTAT_quantity, 0) <= 0) {
        return false;
    }
    if (UNIT::SUnit::CheckForModeZeroDeath(pPlayer) || Player::GetPlayerTradeTickOrBusy(pPlayer) ||
        D2Common::Collision::GetDistanceBetweenUnits(pPlayer, pItem) > kReach ||
        D2Common::Units::TestCollisionBetweenInteractingUnits(pPlayer, pItem, kBlocking) ||
        !ITEMS::ItemMode::CheckIfPickable(pGame, pPlayer, pItem) || !Inv::FindEquippedItemForStack(pPlayer->pInventory, pItem, nullptr)) {
        return false;
    }
    SendQueuedItems(pGame, pPlayer);
    ITEMS::ItemMode::StackFromGround(pGame, pPlayer, pItem);
    UNIT::SUnit::InitUpdateEventAttachEventSound(pPlayer, UNITEVENTCALLBACK_ENDANIM, pPlayer);  // the sound of a pick-up
    return true;
}

bool HandleCommand(SGAMEDATA* pGame, D2UnitStrc* pPlayer, uint16_t nCommand, uint32_t nBits) {
    if (nCommand == StashWire::kCmdFillQuiver) {
        return FillQuiver(pGame, pPlayer, nBits);
    }
    Held* pt = Of(pPlayer);
    if (!pt || !IsAtStash(pGame, pPlayer) || (pt->eWhose == Whose::ThisPhone && !StashFile::IsOn(Win32Posix::ModId())) || !HasPageSize()) {
        return false;
    }
    SendQueuedItems(pGame, pPlayer);
    if (nCommand == StashWire::kCmdOpenTab) {
        StashWire::OpenTab tTo;
        return StashWire::UnpackOpenTab(nBits, &tTo) && OpenTab(pGame, pPlayer, *pt, tTo);
    }
    if (nCommand == StashWire::kCmdMoveItem) {
        return MoveItem(pGame, pPlayer, *pt, nBits);
    }
    if (pt->eClosed != StashWire::kTextNone) {
        return false;
    }
    switch (nCommand) {
        case StashWire::kCmdTakeStack: {
            StashWire::Take tTake;
            return StashWire::UnpackTake(nBits, &tTake) && TakeStack(pGame, pPlayer, *pt, tTake);
        }
        case StashWire::kCmdPutOnStack: {
            D2UnitStrc* pHand = Inv::INVENTORYGetHandItem(pPlayer->pInventory);
            return nBits == 0 && pHand && PutOnStack(pGame, pPlayer, *pt, pHand);
        }
        case StashWire::kCmdStoreAll:
            return nBits == 0 && StoreAll(pGame, pPlayer, *pt);
        case StashWire::kCmdGoldIn:
        case StashWire::kCmdGoldOut:
            return MoveGold(pPlayer, *pt, nBits, nCommand == StashWire::kCmdGoldIn);
        default:
            return false;
    }
}

// ---- saving ----

bool TakePair(SGAMEDATA* pGame, D2UnitStrc* pPlayer, Pair* ptPair, Text* peText) {
    *ptPair = {};
    *peText = StashWire::kTextNone;
    if (!MakeCharacter(pGame, pPlayer, &ptPair->aCharacter)) {
        *peText = StashWire::kTextCharacterTooLarge;
        return false;
    }
    ptPair->sName = GAME::Clients::GetCharName(ClientOf(pPlayer));
    ptPair->eKind = KindOf(pPlayer);
    const Held* pt = Of(pPlayer);
    ptPair->bStash = pt && pt->bChanged && pt->eClosed == StashWire::kTextNone;
    if (ptPair->bStash && !BuildNow(pPlayer, *pt, ptPair->eKind, &ptPair->aStash)) {
        *peText = StashWire::kTextStashTooLarge;
        return false;
    }
    return true;
}

void NoteTaken(D2UnitStrc* pPlayer) {
    if (Held* pt = Of(pPlayer)) {
        pt->bChanged = false;
    }
}

StashFile::Written Save(SGAMEDATA* pGame, D2UnitStrc* pPlayer) {
    StashFile::Written tWritten;
    Held* pt = Of(pPlayer);
    if (pt && pt->eWhose == Whose::Guest) {
        tWritten.eWhy = StashFile::Why::BadStash;
        Fog::Src::LogManager::LogFileWriteStringToFile((char*)"A guest's save was not written: it belongs on the guest's phone");
        return tWritten;
    }
    Pair tPair;
    Text eText;
    if (!TakePair(pGame, pPlayer, &tPair, &eText)) {
        const char* szName = GAME::Clients::GetCharName(ClientOf(pPlayer));
        tWritten.eWhy = StashFile::Why::TooLarge;
        Phone::NoteTooLarge(szName);
        Fog::Src::LogManager::LogFileWriteStringToFile((char*)"Player save file %s: %s", szName, StashWire::Words(eText));
        return tWritten;
    }
    StashFile::Seal(&tPair.aStash);
    char szDir[1024];
    Fog::Source::SFile::GetAndCreateSavePath(szDir, sizeof(szDir));
    const StashFile::Lock tLock(szDir, Win32Posix::ModId());
    const char* szName = tPair.sName.c_str();
    const auto Write = [&] {
        StashFile::Fingerprint tNone;
        StashFile::Fingerprint& tBase = pt ? pt->tBase : tNone;
        tWritten = StashFile::WritePair(tLock, tPair.eKind, tPair.sName, tPair.aCharacter, tPair.bStash ? &tPair.aStash : nullptr, tBase);
        tBase = tWritten.tBase;
        NoteKept(tWritten, szName);
        if (!pt) {
            return;
        }
        if (tWritten.bSafe && tPair.bStash) {
            pt->bChanged = false;
        } else if (tWritten.eWhy == StashFile::Why::ChangedOutside || !tWritten.sAsideFile.empty()) {
            pt->bChanged = true;  // the save that had the stash is gone
        }
    };

    Write();
    if (tWritten.eWhy == StashFile::Why::ChangedOutside) {
        tPair.bStash = pt && pt->eClosed == StashWire::kTextNone && BuildAll(pPlayer, *pt, tPair.eKind, nullptr, &tPair.aStash);
        Write();
    }
    if (pt && tWritten.bSafe) {
        if (!tWritten.bFinished && !pt->bToldFull) {
            Phone::NoteWords("Phone is full. The last save is kept and finished when there is space.");
        }
        pt->bToldFull = !tWritten.bFinished;
    }
    errno = tWritten.nError;
    Phone::NoteSaved(tWritten.bSafe, szName);
    if (!tWritten.bSafe) {
        Fog::Src::LogManager::LogFileWriteStringToFile((char*)"Player save file %s was not written: reason %d, error %d", szName, static_cast<int>(tWritten.eWhy), tWritten.nError);
    }
    return tWritten;
}

}  // namespace D2Game::PLAYER::SharedStash

#endif  // !defined(_WIN32) && D2_BACKEND_POSIX
