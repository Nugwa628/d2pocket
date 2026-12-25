// The stacks of the shared stash (SharedStacks.h).
#include "Source/D2Game/Player/SharedStacks.h"

#if !defined(_WIN32) && D2_BACKEND_POSIX

#include <algorithm>
#include <vector>

#include "Source/D2Client/Game/Game/SGAMEDATA.h"
#include "Source/D2Common/D2Common.h"
#include "Source/D2Common/D2UnitStrc.h"
#include "Source/D2Common/DataTbls/ItemTbls.h"
#include "Source/D2Common/Inventory/Inventory.h"
#include "Source/D2Common/Items/Items.h"
#include "Source/D2Common/Units/Units.h"
#include "Source/D2Game/Game/Task.h"
#include "Source/D2Game/Items/ItemMode.h"
#include "Source/D2Game/Items/Items/Drop.h"
#include "Source/D2Game/Player/SharedStash.h"
#include "Source/D2Game/Unit/SUnit.h"
#include "Source/D2Headers/D2UnitAccess.h"

namespace D2Game::PLAYER::SharedStacks {

namespace {

// Flags of the moment, cleared by ClearFlagsAndCommands (Unit/Item.cpp), SUnit.cpp or a load. ITEMFLAG_SORTED, which nothing
// clears, only says that the potion once slid down in the belt.
constexpr uint32_t kTransientItemFlags =
    static_cast<uint32_t>(ITEMFLAG_RELOAD) | static_cast<uint32_t>(ITEMFLAG_BOUGHT) |
    static_cast<uint32_t>(ITEMFLAG_IGNORE) | static_cast<uint32_t>(ITEMFLAG_REMOVED) |
    static_cast<uint32_t>(ITEMFLAG_ADDED) | static_cast<uint32_t>(ITEMFLAG_TAKEN) |
    static_cast<uint32_t>(ITEMFLAG_RESTORED) | static_cast<uint32_t>(ITEMFLAG_NEW) |
    static_cast<uint32_t>(ITEMFLAG_RESTRICT) | static_cast<uint32_t>(ITEMFLAG_SORTED);

constexpr uint32_t kCubeCode = 0x20786f62u;
constexpr uint32_t kRejuvCode = 0x20737672u;
constexpr uint32_t kFullRejuvCode = 0x206c7672u;

struct BitReader {
    const uint8_t* pData = nullptr;
    size_t nTotalBits = 0;
    size_t nBit = 0;

    bool Read(size_t nCount, uint32_t* pnOut) {
        if (nCount > 32 || nCount > nTotalBits - nBit) {
            return false;
        }
        uint32_t nVal = 0;
        for (size_t i = 0; i < nCount; ++i) {
            const size_t nPos = nBit + i;
            if ((pData[nPos >> 3] >> (nPos & 7u)) & 1u) {
                nVal |= 1u << i;
            }
        }
        nBit += nCount;
        if (pnOut) {
            *pnOut = nVal;
        }
        return true;
    }

    bool Skip(size_t nCount) {
        if (nCount > nTotalBits - nBit) {
            return false;
        }
        nBit += nCount;
        return true;
    }

    bool TailEquals(const BitReader& tOther, bool bSamePlaceWidth) const {
        const size_t nRemA = nTotalBits - nBit;
        const size_t nRemB = tOther.nTotalBits - tOther.nBit;
        if (bSamePlaceWidth && nRemA != nRemB) {
            return false;
        }
        const size_t nMin = std::min(nRemA, nRemB);
        const size_t nMax = std::max(nRemA, nRemB);
        if (nMax - nMin > 7) {
            return false;
        }
        for (size_t i = 0; i < nMin; ++i) {
            const size_t nA = nBit + i;
            const size_t nB = tOther.nBit + i;
            const uint8_t uA = (pData[nA >> 3] >> (nA & 7u)) & 1u;
            const uint8_t uB = (tOther.pData[nB >> 3] >> (nB & 7u)) & 1u;
            if (uA != uB) {
                return false;
            }
        }
        // Any extra bits when comparing ground (32-bit place) vs carried (15-bit place) must be zero byte-padding.
        const BitReader& tLonger = (nRemA > nRemB) ? *this : tOther;
        for (size_t i = nMin; i < nMax; ++i) {
            const size_t nPos = tLonger.nBit + i;
            if ((tLonger.pData[nPos >> 3] >> (nPos & 7u)) & 1u) {
                return false;
            }
        }
        return true;
    }
};

std::vector<StashFile::Stack>::iterator FindStack(StashFile::Stash& tStash, StashFile::Code tCode) {
    return std::find_if(tStash.aStacks.begin(), tStash.aStacks.end(),
                        [&](const StashFile::Stack& t) { return t.tCode == tCode; });
}

bool IsPlayerContainerItem(D2InventoryStrc* pInv, D2UnitStrc* pItem) {
    if (UnitGetMode(pItem) != eD2ItemAnimMode_ns::Container) {
        return false;
    }
    const eInventoryPage ePage = D2Common::ITEMS::Items::GetContainingInventoryPage(pItem);
    if (ePage != INVPAGE_INVENTORY && ePage != INVPAGE_STASH && ePage != INVPAGE_CUBE &&
        static_cast<int>(ePage) != SharedStash::kPage) {
        return false;
    }
    for (D2UnitStrc* pNode = D2Common::INVENTORY::Inventory::GetFirstItem(pInv); pNode;
         pNode = D2Common::INVENTORY::Inventory::GetNextItem(pNode)) {
        if (D2Common::INVENTORY::Inventory::GetCarriedItem(pNode) == pItem) {
            return true;
        }
    }
    return false;
}

bool PlayerHasCube(D2UnitStrc* pPlayer) {
    D2InventoryStrc* pInv = pPlayer ? pPlayer->pInventory : nullptr;
    if (!pInv) {
        return false;
    }
    D2UnitStrc* pHand = D2Common::INVENTORY::Inventory::INVENTORYGetHandItem(pInv);
    if (pHand && UnitGetType(pHand) == UNIT_ITEM && D2Common::ITEMS::Items::GetItemsTxtCode(pHand) == kCubeCode) {
        return true;
    }
    for (D2UnitStrc* pNode = D2Common::INVENTORY::Inventory::GetFirstItem(pInv); pNode;
         pNode = D2Common::INVENTORY::Inventory::GetNextItem(pNode)) {
        D2UnitStrc* pItem = D2Common::INVENTORY::Inventory::GetCarriedItem(pNode);
        if (pItem && UnitGetType(pItem) == UNIT_ITEM && D2Common::ITEMS::Items::GetItemsTxtCode(pItem) == kCubeCode) {
            return true;
        }
    }
    return false;
}

bool PlaceInGridPage(SGAMEDATA* pGame, D2UnitStrc* pPlayer, D2UnitStrc* pItem, eInventoryPage ePage) {
    D2InventoryStrc* pInv = pPlayer->pInventory;
    const int32_t nInvRecord = D2Common::Units::GetInventoryRecordId(pPlayer, ePage, pGame->bExpansion);
    if (!D2Common::INVENTORY::Inventory::AutoPlaceItemInGrid(pInv, pItem, nInvRecord, 0, ePage, __FILE__, __LINE__)) {
        return false;
    }
    if (!D2Common::INVENTORY::Inventory::PutItemInInventory(pInv, pItem, 1)) {
        return false;
    }
    D2Common::ITEMS::Items::SetItemDataPage(pItem, ePage);
    pItem->eUnitFlags &= ~(UNITFLAG_TARGETABLE | UNITFLAG_ISRESURRECT);
    D2Common::Units::ChangeAnimMode(pItem, eD2ItemAnimMode_ns::Container);
    D2Common::ITEMS::Items::EditItemDataD2ItemCmd(pItem, ITEMCMD_INVENTORY_ADD_ITEM, 1);
    D2Common::INVENTORY::Inventory::UpsertToUpdateList(pInv, pItem);
    D2Common::Units::RefreshInventory(pPlayer, 1);
    return true;
}

bool PlaceTarget(SGAMEDATA* pGame, D2UnitStrc* pPlayer, D2UnitStrc* pItem, StashWire::Target eTarget) {
    D2InventoryStrc* pInv = pPlayer->pInventory;
    switch (eTarget) {
        case StashWire::kToPointer:
            if (D2Common::INVENTORY::Inventory::INVENTORYGetHandItem(pInv) != nullptr) {
                return false;
            }
            D2Common::ITEMS::Items::SetItemDataPage(pItem, INVPAGE_None);
            D2Common::INVENTORY::Inventory::SetCursorItem(pInv, pItem);
            D2Game::ITEMS::ItemMode::PutItemOnCursor(pGame, pPlayer, pItem);
            return true;
        case StashWire::kToBag:
            return PlaceInGridPage(pGame, pPlayer, pItem, INVPAGE_INVENTORY);
        case StashWire::kToCube:
            return PlaceInGridPage(pGame, pPlayer, pItem, INVPAGE_CUBE);
        default:
            return false;
    }
}

// The client empties its pointer with every item that comes to a page or goes from one. So it is told of the item on the pointer
// again, after the last of them: once, and never in between.
void ShowPointerAgain(SGAMEDATA* pGame, D2UnitStrc* pPlayer) {
    if (D2UnitStrc* pHand = D2Common::INVENTORY::Inventory::INVENTORYGetHandItem(pPlayer->pInventory)) {
        D2Game::ITEMS::ItemMode::PutItemOnCursor(pGame, pPlayer, pHand);
    }
}

bool ExcludedFromStoreAll(D2UnitStrc* pItem) {
    const uint32_t dwCode = D2Common::ITEMS::Items::GetItemsTxtCode(pItem);
    if (dwCode == kRejuvCode || dwCode == kFullRejuvCode) {
        return true;
    }
    return D2Common::ITEMS::Items::ITEMSIsA(pItem, ITEMTYPE_RejuvPotion) != 0 ||
           D2Common::ITEMS::Items::ITEMSIsA(pItem, ITEMTYPE_Charm) != 0 ||
           D2Common::ITEMS::Items::ITEMSIsA(pItem, ITEMTYPE_Book) != 0;
}

}  // namespace

bool SavedBytesMatch(const uint8_t* pItem, size_t nItem, const uint8_t* pRef, size_t nRef, bool bListed) {
    if (!pItem || !pRef || nItem == 0 || nRef == 0) {
        return false;
    }
    BitReader rA = {pItem, nItem * 8, 0};
    BitReader rB = {pRef, nRef * 8, 0};

    uint32_t nMagicA = 0, nMagicB = 0;
    if (!rA.Read(16, &nMagicA) || !rB.Read(16, &nMagicB) || nMagicA != 0x4d4au || nMagicB != 0x4d4au) {
        return false;
    }

    uint32_t dwFlagsA = 0, dwFlagsB = 0;
    if (!rA.Read(32, &dwFlagsA) || !rB.Read(32, &dwFlagsB)) {
        return false;
    }
    if ((dwFlagsA & ~kTransientItemFlags) != (dwFlagsB & ~kTransientItemFlags)) {
        return false;
    }
    const bool bCompact = (dwFlagsA & static_cast<uint32_t>(ITEMFLAG_COMPACT)) != 0;
    if (bCompact != !bListed) {
        return false;
    }

    // Item version (10 bits) may differ so classic gems (version 2) stack with expansion ones (0x65).
    if (!rA.Skip(10) || !rB.Skip(10)) {
        return false;
    }

    uint32_t nModeA = 0, nModeB = 0;
    if (!rA.Read(3, &nModeA) || !rB.Read(3, &nModeB)) {
        return false;
    }
    const size_t nPlaceA = (nModeA == 3 || nModeA == 5) ? 32 : 15;
    const size_t nPlaceB = (nModeB == 3 || nModeB == 5) ? 32 : 15;
    if (!rA.Skip(nPlaceA) || !rB.Skip(nPlaceB)) {
        return false;
    }
    const bool bSamePlaceWidth = (nPlaceA == nPlaceB);

    if (!bListed) {
        return rA.TailEquals(rB, bSamePlaceWidth);
    }

    uint32_t dwCodeA = 0, dwCodeB = 0;
    uint32_t nSockA = 0, nSockB = 0;
    uint32_t nQualA = 0, nQualB = 0;
    uint32_t nVarA = 0, nVarB = 0;
    if (!rA.Read(32, &dwCodeA) || !rB.Read(32, &dwCodeB) || dwCodeA != dwCodeB) {
        return false;
    }
    if (!rA.Read(3, &nSockA) || !rB.Read(3, &nSockB) || nSockA != nSockB) {
        return false;
    }
    // Seed (32 bits) and item level (7 bits) may differ for listed items.
    if (!rA.Skip(32 + 7) || !rB.Skip(32 + 7)) {
        return false;
    }
    if (!rA.Read(4, &nQualA) || !rB.Read(4, &nQualB) || nQualA != nQualB) {
        return false;
    }
    if (!rA.Read(1, &nVarA) || !rB.Read(1, &nVarB) || nVarA != nVarB) {
        return false;
    }
    if (nVarA && (!rA.Skip(3) || !rB.Skip(3))) {
        return false;
    }
    return rA.TailEquals(rB, bSamePlaceWidth);
}

D2UnitStrc* Make(SGAMEDATA* pGame, D2UnitStrc* pPlayer, uint16_t nItemNumber) {
    if (!pGame || !FindPlace(nItemNumber, nullptr, nullptr)) {
        return nullptr;
    }
    D2ItemsTableStrc* pTable = D2Common::DATATBLS::ItemTbls::ItemsGetSize();
    if (!pTable || !pTable->pItems || nItemNumber >= pTable->nSize) {
        return nullptr;
    }

    D2ItemGenContextStrc tCtx = {};
    tCtx.pGame = pGame;
    tCtx.pUnit = pPlayer;
    tCtx.nItemClassid = nItemNumber;
    tCtx.wItemFormat = pGame->wItemFormat;
    tCtx.dwMode = eD2ItemAnimMode_ns::Cursor;
    tCtx.usually_one = 1;
    tCtx.nItemLevel = 1;
    tCtx.eQuality = QUALITY_NORMAL;
    D2UnitStrc* pItem = D2Game::ITEMS::Items::Drop::CreateItemInstance(pGame, &tCtx, 0);
    if (!pItem) {
        return nullptr;
    }
    D2Common::ITEMS::Items::EditItemDataItemFlag(pItem, ITEMFLAG_NEW, 0);
    D2Common::ITEMS::Items::EditItemDataItemFlag(pItem, ITEMFLAG_IDENTIFIED, 1);
    return pItem;
}

bool May(SGAMEDATA* pGame, D2UnitStrc* pItem, uint16_t* pnItemNumber) {
    if (!pGame || !pItem || UnitGetType(pItem) != UNIT_ITEM) {
        return false;
    }
    if ((static_cast<uint32_t>(pItem->eUnitFlagsEx) & (1u << 15)) != 0 || !D2Game::GAME::Task::CanSaveItem(pItem)) {
        return false;
    }
    const uint32_t nClassId = UnitGetClass(pItem);
    if (nClassId > UINT16_MAX) {
        return false;
    }
    StashWire::Tab eTab = StashWire::kTabPersonal;
    int nPlace = -1;
    if (!FindPlace(static_cast<uint16_t>(nClassId), &eTab, &nPlace)) {
        return false;
    }

    uint8_t aItemBytes[1024] = {};
    const int32_t nItemLen = D2Common::ITEMS::Items::SerializeItem(
        pItem, aItemBytes, sizeof(aItemBytes), reinterpret_cast<D2StatListExStrc*>(1), 1, 0);
    if (nItemLen <= 0 || static_cast<size_t>(nItemLen) > sizeof(aItemBytes)) {
        return false;
    }

    D2UnitStrc* pRef = Make(pGame, nullptr, static_cast<uint16_t>(nClassId));
    if (!pRef) {
        return false;
    }
    uint8_t aRefBytes[1024] = {};
    const int32_t nRefLen = D2Common::ITEMS::Items::SerializeItem(
        pRef, aRefBytes, sizeof(aRefBytes), reinterpret_cast<D2StatListExStrc*>(1), 1, 0);
    D2Game::UNIT::SUnit::FreeServerUnit(pGame, pRef);
    if (nRefLen <= 0 || static_cast<size_t>(nRefLen) > sizeof(aRefBytes)) {
        return false;
    }

    const Place& tPlace = ListOf(eTab)[static_cast<size_t>(nPlace)];
    if (!SavedBytesMatch(aItemBytes, static_cast<size_t>(nItemLen), aRefBytes, static_cast<size_t>(nRefLen),
                         IsListed(tPlace.tCode))) {
        return false;
    }
    if (pnItemNumber) {
        *pnItemNumber = static_cast<uint16_t>(nClassId);
    }
    return true;
}

uint8_t CountOf(const StashFile::Stash& tStash, StashFile::Code tCode) {
    for (const StashFile::Stack& t : tStash.aStacks) {
        if (t.tCode == tCode) {
            return t.nCount;
        }
    }
    return 0;
}

StashWire::Text PutInto(SGAMEDATA* pGame, D2UnitStrc* pPlayer, StashFile::Stash& tStash, D2UnitStrc* pItem) {
    if (!pGame || !pPlayer || !pPlayer->pInventory || !pItem || UnitGetType(pItem) != UNIT_ITEM) {
        return StashWire::kTextNoStack;
    }
    D2InventoryStrc* pInv = pPlayer->pInventory;
    const bool bOnCursor = D2Common::INVENTORY::Inventory::INVENTORYGetHandItem(pInv) == pItem &&
                           UnitGetMode(pItem) == eD2ItemAnimMode_ns::Cursor;
    if (!bOnCursor && !IsPlayerContainerItem(pInv, pItem)) {
        return StashWire::kTextNoStack;
    }

    uint16_t nItemNumber = 0;
    if (!May(pGame, pItem, &nItemNumber)) {
        return StashWire::kTextNoStack;
    }
    StashWire::Tab eTab = StashWire::kTabPersonal;
    int nPlace = -1;
    if (!FindPlace(nItemNumber, &eTab, &nPlace)) {
        return StashWire::kTextNoStack;
    }
    const Place& tPlace = ListOf(eTab)[static_cast<size_t>(nPlace)];

    auto it = FindStack(tStash, tPlace.tCode);
    if (it != tStash.aStacks.end()) {
        if (it->nCount >= tPlace.nMax) {
            return StashWire::kTextStackFull;
        }
        ++it->nCount;
    } else {
        tStash.aStacks.push_back({tPlace.tCode, 1});
        StashFile::Bytes aCheck;
        if (!StashFile::Build(tStash, "", StashFile::Kind::Softcore, &aCheck)) {
            tStash.aStacks.pop_back();
            return StashWire::kTextStashTooLarge;
        }
    }

    D2Game::ITEMS::ItemMode::RemoveItemFromCurrentLocation(pGame, pPlayer, pItem);
    return StashWire::kTextNone;
}

static StashWire::Text sTakeItems(SGAMEDATA* pGame, D2UnitStrc* pPlayer, StashFile::Stash& tStash, const StashWire::Take& tTake,
                                  int* pnTaken, MakeFn pfnMake) {
    int nTaken = 0;
    if (!pGame || !pPlayer || !pPlayer->pInventory || !pfnMake) {
        return StashWire::kTextNoStack;
    }
    if (tTake.eTarget >= StashWire::kTargetCount ||
        (tTake.nCount != 1 && tTake.nCount != 3 && tTake.nCount != StashWire::kTakeMax) ||
        (tTake.eTarget == StashWire::kToPointer && tTake.nCount != 1)) {
        return StashWire::kTextNoStack;
    }

    StashWire::Tab eTab = StashWire::kTabPersonal;
    int nPlace = -1;
    if (!FindPlace(tTake.nItemNumber, &eTab, &nPlace)) {
        return StashWire::kTextNoStack;
    }
    const Place& tPlace = ListOf(eTab)[static_cast<size_t>(nPlace)];

    auto it = FindStack(tStash, tPlace.tCode);
    if (it == tStash.aStacks.end() || it->nCount == 0) {
        return StashWire::kTextNone;
    }

    if (tTake.eTarget == StashWire::kToPointer &&
        D2Common::INVENTORY::Inventory::INVENTORYGetHandItem(pPlayer->pInventory) != nullptr) {
        return StashWire::kTextBagFull;
    }
    if (tTake.eTarget == StashWire::kToCube && !PlayerHasCube(pPlayer)) {
        return StashWire::kTextCubeFull;
    }

    const int nGoal = (tTake.nCount == StashWire::kTakeMax) ? static_cast<int>(it->nCount)
                                                            : std::min<int>(tTake.nCount, it->nCount);
    const StashWire::Text eFullText =
        (tTake.eTarget == StashWire::kToCube) ? StashWire::kTextCubeFull : StashWire::kTextBagFull;

    for (int i = 0; i < nGoal; ++i) {
        D2UnitStrc* pItem = pfnMake(pGame, pPlayer, tTake.nItemNumber);
        if (!pItem) {
            return StashWire::kTextNoStack;
        }
        if (!PlaceTarget(pGame, pPlayer, pItem, tTake.eTarget)) {
            D2Game::UNIT::SUnit::FreeServerUnit(pGame, pItem);
            return (tTake.nCount == StashWire::kTakeMax && nTaken > 0) ? StashWire::kTextNone : eFullText;
        }
        ++nTaken;
        *pnTaken = nTaken;
        --it->nCount;
        if (it->nCount == 0) {
            tStash.aStacks.erase(it);
            break;
        }
    }
    return StashWire::kTextNone;
}

StashWire::Text TakeFrom(SGAMEDATA* pGame, D2UnitStrc* pPlayer, StashFile::Stash& tStash, const StashWire::Take& tTake,
                         int* pnTaken, MakeFn pfnMake) {
    int nTaken = 0;
    const StashWire::Text eText = sTakeItems(pGame, pPlayer, tStash, tTake, &nTaken, pfnMake);
    if (nTaken > 0 && tTake.eTarget != StashWire::kToPointer) {
        ShowPointerAgain(pGame, pPlayer);
    }
    if (pnTaken) {
        *pnTaken = nTaken;
    }
    return eText;
}

int StoreAllInto(SGAMEDATA* pGame, D2UnitStrc* pPlayer, StashFile::Stash& tStash, int* pnStored) {
    if (pnStored) {
        *pnStored = 0;
    }
    if (!pGame || !pPlayer || !pPlayer->pInventory) {
        return 0;
    }

    std::vector<D2UnitStrc*> aBagItems;
    for (D2UnitStrc* pNode = D2Common::INVENTORY::Inventory::GetFirstItem(pPlayer->pInventory); pNode;
         pNode = D2Common::INVENTORY::Inventory::GetNextItem(pNode)) {
        D2UnitStrc* pItem = D2Common::INVENTORY::Inventory::GetCarriedItem(pNode);
        if (!pItem || UnitGetType(pItem) != UNIT_ITEM || UnitGetMode(pItem) != eD2ItemAnimMode_ns::Container) {
            continue;
        }
        if (D2Common::ITEMS::Items::GetContainingInventoryPage(pItem) != INVPAGE_INVENTORY) {
            continue;
        }
        if (ExcludedFromStoreAll(pItem)) {
            continue;
        }
        if (May(pGame, pItem, nullptr)) {
            aBagItems.push_back(pItem);
        }
    }

    int nStored = 0;
    int nLeftOver = 0;
    for (D2UnitStrc* pItem : aBagItems) {
        const StashWire::Text eRes = PutInto(pGame, pPlayer, tStash, pItem);
        if (eRes == StashWire::kTextNone) {
            ++nStored;
        } else if (eRes == StashWire::kTextStackFull || eRes == StashWire::kTextStashTooLarge) {
            ++nLeftOver;
        }
    }
    if (nStored > 0) {
        ShowPointerAgain(pGame, pPlayer);
    }
    if (pnStored) {
        *pnStored = nStored;
    }
    return nLeftOver;
}

StashWire::Text Put(SGAMEDATA* pGame, D2UnitStrc* pPlayer, D2UnitStrc* pItem) {
    StashFile::Stash* pStash = SharedStash::StashOf(pPlayer);
    if (!pStash) {
        return StashWire::kTextNoStack;
    }
    const StashWire::Text eRes = PutInto(pGame, pPlayer, *pStash, pItem);
    if (eRes == StashWire::kTextNone) {
        ShowPointerAgain(pGame, pPlayer);
        SharedStash::NoteChanged(pPlayer);
    }
    return eRes;
}

StashWire::Text Take(SGAMEDATA* pGame, D2UnitStrc* pPlayer, const StashWire::Take& tTake, int* pnTaken) {
    int nLocal = 0;
    int* pOut = pnTaken ? pnTaken : &nLocal;
    *pOut = 0;
    StashFile::Stash* pStash = SharedStash::StashOf(pPlayer);
    if (!pStash) {
        return StashWire::kTextNoStack;
    }
    const StashWire::Text eRes = TakeFrom(pGame, pPlayer, *pStash, tTake, pOut);
    if (*pOut > 0) {
        SharedStash::NoteChanged(pPlayer);
    }
    return eRes;
}

int StoreAll(SGAMEDATA* pGame, D2UnitStrc* pPlayer) {
    StashFile::Stash* pStash = SharedStash::StashOf(pPlayer);
    if (!pStash) {
        return 0;
    }
    int nStored = 0;
    const int nLeft = StoreAllInto(pGame, pPlayer, *pStash, &nStored);
    if (nStored > 0) {
        SharedStash::NoteChanged(pPlayer);
    }
    return nLeft;
}

}  // namespace D2Game::PLAYER::SharedStacks

#endif  // !defined(_WIN32) && D2_BACKEND_POSIX
