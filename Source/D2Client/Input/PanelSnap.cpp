// The panels under the pad: the places the pointer jumps to.
#include "Source/D2Client/Input/PadGame.h"

#if !defined(_WIN32) && D2_BACKEND_POSIX

#include <algorithm>

#include "Source/D2Client/D2Client.globals.h"
#include "Source/D2Client/D2DialogStrc.h"
#include "Source/D2Client/Engine/Cursor.h"
#include "Source/D2Client/Game/Game.h"
#include "Source/D2Client/Input/PagePlaces.h"
#include "Source/D2Client/Input/PanelLogic.h"
#include "Source/D2Client/Input/PanelPages.h"
#include "Source/D2Client/UI/Dialog.h"
#include "Source/D2Client/UI/Hireables.h"
#include "Source/D2Client/UI/Inv.data.h"
#include "Source/D2Client/UI/Inv.h"
#include "Source/D2Client/UI/Panel.h"
#include "Source/D2Client/UI/Path.h"
#include "Source/D2Client/UI/QuickMove.h"
#include "Source/D2Client/UI/StashTabs.h"
#include "Source/D2Client/UI/Text.h"
#include "Source/D2Client/UI/UIWidgetClasses.h"
#include "Source/D2Client/UI/UseItem.data.h"
#include "Source/D2Client/UI/UseItem.h"
#include "Source/D2Client/UI/WideLayout.h"
#include "Source/D2Client/UI/npcmenu.data.h"
#include "Source/D2Client/UI/npcmenu.h"
#include "Source/D2Client/UI/ui.h"
#include "Source/D2Client/Unit/CUnit.h"
#include "Source/D2Client/Unit/Item.h"
#include "Source/D2Client/Unit/Player.h"
#include "Source/D2Client/Unit/UnitSnd.h"
#include "Source/D2Common/D2UnitStrc.h"
#include "Source/D2Common/Inventory/Inventory.h"
#include "Source/D2Common/Items/Items.h"
#include "Source/D2Common/Units/Units.h"
#include "Source/D2Headers/D2UnitAccess.h"
#include "Source/D2Headers/d2_enums.h"

namespace D2Client::Input {

namespace {

constexpr uint16_t kSoundCannot = 0x13;  // "I can't do that", as Inv.cpp plays it
constexpr int kInInventoryGrid = 1;      // ItemGetItemDataD2InventoryGridType: on a page, not worn or in the belt

// The item A lifts from a grid, to put the pointer where the same A lays it back.
struct Lift {
    Pad::SnapItem tFrom;
    float fX, fY;
    uint64_t nUntilMs;  // 0: none
};

// Where the pointer was in the panels a box now covers.
struct Place {
    uint64_t nOpen;  // the panels, 0: none
    float fX, fY;
};

// The pointer's way to the mercenary's page and back, where kCmdMenuSecond opens and closes it.
struct MercenaryWay {
    MercenaryKey eNext;  // what the button has just done
    bool bBack;          // fX and fY are where the pointer was in the inventory
    float fX, fY;
};

PanelGuard s_tGuard;
MercenaryWay s_tMercenary;
Lift s_tLift;
Place s_tPlace;
bool s_bInBox;       // a box was open at the last step
int s_nAmountSteps;  // of the held D-pad in the gold box
AnswerWait s_tAnswer = {-1, 0};
int s_nSentPlace;                    // where the item that A has sent for lay
DropWait s_tDrop = {-1};
ClickWait s_tClick = {-1, 0};
int s_iGoods, s_iGoodsEnd;           // the vendor's goods in the last list
// The item in each place of the last list, -1 for none. With an item in the hand: the one there that has a free socket for it.
int s_anListed[Pad::kMaxSnapItems];
SocketWait s_tSocket = {-1};
bool s_bEscStart;           // the Esc menu's page has to start on its last row, once that is drawn
uint64_t s_nFollowUntilMs;  // the pointer goes along with the D-pad's choice in the Esc menu
int s_nFollowSteps;         // and for so many frames, however long they take
bool s_bStashShown;
uint64_t s_nStashKey;

constexpr uint64_t kFollowMs = 200;
constexpr int kFollowSteps = 3;

// What is open, a bit each.
uint64_t OpenScreens() {
    static const eD2UIvars kScreens[] = {UI_INVENTORY,  UI_STATSCREEN, UI_SKILLSELECT, UI_SKILLTREE,  UI_CHATBOX,     UI_NPCMENU,   UI_ESCMENU,
                                         UI_CONFIG,     UI_NPCSHOP,    UI_ANVIL,       UI_QUESTSCREEN, UI_QUESTSCROLL, UI_HIREABLES, UI_WAYPOINT,
                                         UI_PARTYSCREEN, UI_MPTRADE,   UI_MSGLOG,      UI_STASH,      UI_CUBE,        UI_HELPSCREEN, UI_MERCINV,
                                         UI_RECIPESCROLL};
    uint64_t nOpen = 0;
    for (const eD2UIvars eScreen : kScreens) {
        nOpen |= UI::ui::GetUIFlag(eScreen) ? 1ull << eScreen : 0;
    }
    return nOpen;
}

// The open tab, and whether there are any goods yet: they come after the shop itself.
uint64_t ShopKey() {
    Pad::SnapItem tFirst;
    const bool bGoods = UI::Inv::PadListShop(&tFirst, 1) && tFirst.eGroup == Pad::kSnapTab;
    return static_cast<uint64_t>(UI::Inv::PadGetShopTab()) << 1 | static_cast<uint64_t>(bGoods);
}

uint64_t StashKey() {
    if (!UI::StashTabs::IsShown()) {
        return 0;
    }
    return 1ull | static_cast<uint64_t>(UI::StashTabs::CurrentTab()) << 1 |
           static_cast<uint64_t>(UI::StashTabs::CurrentPage()) << 5 |
           static_cast<uint64_t>(UI::StashTabs::ClosedReason()) << 9;
}

}  // namespace

uint64_t ScreenKey(bool bTabs) {
    uint64_t nKey = OpenScreens();
    const void* pPage;
    UI::EscMenu::PadGetEscMenuItem(&pPage);
    const D2DialogStrc* pDialog = UI::Dialog::GetActualDialog();
    // An NPC's next page is made at the address of the one just freed; its time and its lines tell them apart.
    const uint64_t anMore[] = {(uint64_t)(uintptr_t)pDialog, (uint64_t)UI::Dialog::GetDialogCounter(), pDialog ? (uint64_t)(uint32_t)pDialog->nTickcount : 0,
                               pDialog ? (uint64_t)(uint32_t)pDialog->nSubCounter : 0,
                               pDialog ? (uint64_t)(uintptr_t)pDialog->aStringData[0].fpOnClick : 0,
                               (uint64_t)UI::Text::IsScrollingTextActive(), (uint64_t)(uintptr_t)pPage, PageKey(bTabs),
                               bTabs ? ShopKey() : 0, bTabs ? StashKey() : 0, (uint64_t)UI::ui::gnPlayerCashDisplay};
    for (const uint64_t nMore : anMore) {
        nKey = (nKey ^ nMore) * 1099511628211u;
    }
    return nKey;
}

namespace {

D2UnitStrc* HandItem() {
    const D2UnitStrc* pPlayer = UNIT::Player::GetPlayerUnitUI();
    return pPlayer && pPlayer->pInventory ? D2Common::INVENTORY::Inventory::INVENTORYGetHandItem(pPlayer->pInventory) : nullptr;
}

}  // namespace

void Add(PanelList* pList, const Pad::PadRect& rc, Pad::SnapGroup eGroup, int nId) {
    if (pList->nItems < Pad::kMaxSnapItems) {
        s_anListed[pList->nItems] = -1;
        pList->aItems[pList->nItems++] = {rc, eGroup, nId};
    }
}

namespace {

void ItemSize(D2UnitStrc* pItem, int* pnWidth, int* pnHeight) {
    uint8_t nWidth = 1, nHeight = 1;
    D2Common::ITEMS::Items::GetItemsTxtWidthAndHeight(pItem, reinterpret_cast<char*>(&nWidth), reinterpret_cast<char*>(&nHeight), "", 0);
    *pnWidth = nWidth;
    *pnHeight = nHeight;
}

// The item a click with pHand at place nPlace of the grid would use it up in, -1 for none: it has to be the only one the hand's item lies on there.
int ItemInto(const GridShape& tGrid, const GridItem* pItems, const int* pnUnits, int nItems, int nPlace, int nWidth, int nHeight, D2UnitStrc* pHand) {
    const int nCol = nPlace % tGrid.nCols, nRow = nPlace / tGrid.nCols;
    int iOnly = -1, nHit = 0;
    for (int i = 0; i < nItems; i++) {
        if (nCol < pItems[i].nCol + pItems[i].nWidth && pItems[i].nCol < nCol + nWidth && nRow < pItems[i].nRow + pItems[i].nHeight &&
            pItems[i].nRow < nRow + nHeight) {
            iOnly = i;
            nHit++;
        }
    }
    return nHit == 1 && UI::Inv::PadGoesIntoSocket(pHand, UNIT::CUnit::UnitGetFromId(pnUnits[iOnly], UNIT_ITEM)) ? pnUnits[iOnly] : -1;
}

// The page of pOwner's inventory that the grid shows: its items and free cells, or the places for an item in the hand.
void AddGrid(PanelList* pList, const D2GridScreenCoordinates& tCoords, D2UnitStrc* pOwner, eInventoryPage ePage, D2UnitStrc* pHand) {
    if (!pOwner || !pOwner->pInventory || !tCoords.nCellWidth || !tCoords.nCellHeight) {
        return;
    }
    const GridShape tGrid = {tCoords.nPixelLeft, tCoords.nTop, tCoords.nCellWidth, tCoords.nCellHeight, tCoords.nGridCols, tCoords.nGridRows};
    const int iStart = pList->nItems;
    GridItem aItems[160];
    int anUnits[160];
    int nItems = 0;
    for (D2UnitStrc* pNode = D2Common::INVENTORY::Inventory::GetFirstItem(pOwner->pInventory); pNode && nItems < 160;
         pNode = D2Common::INVENTORY::Inventory::GetNextItem(pNode)) {
        D2UnitStrc* pItem = D2Common::INVENTORY::Inventory::GetCarriedItem(pNode);
        if (!pItem) {
            break;
        }
        if (D2Common::INVENTORY::Inventory::ItemGetItemDataD2InventoryGridType(pNode) != kInInventoryGrid ||
            D2Common::ITEMS::Items::GetContainingInventoryPage(pItem) != ePage) {
            continue;
        }
        anUnits[nItems] = UnitGetId(pItem);
        GridItem& t = aItems[nItems++];
        t.nCol = D2Common::Units::GetXPosFromDynamicPathUnit(pItem);
        t.nRow = D2Common::Units::GetYPosFromDynamicPathUnit(pItem);
        ItemSize(pItem, &t.nWidth, &t.nHeight);
    }
    if (pHand) {
        int nWidth, nHeight;
        ItemSize(pHand, &nWidth, &nHeight);
        pList->nItems += ListGridPlaces(tGrid, nWidth, nHeight, pList->aItems + iStart, Pad::kMaxSnapItems - iStart);
        for (int i = iStart; i < pList->nItems; i++) {
            s_anListed[i] = ItemInto(tGrid, aItems, anUnits, nItems, pList->aItems[i].nId, nWidth, nHeight, pHand);
        }
        const int nFree = FindFreePlace(tGrid, aItems, nItems, nWidth, nHeight);
        for (int i = iStart; i < pList->nItems && pList->iFirst < 0 && nFree >= 0; i++) {
            pList->iFirst = pList->aItems[i].nId == nFree ? i : -1;
        }
        return;
    }
    pList->nItems += ListGrid(tGrid, aItems, nItems, pList->aItems + iStart, Pad::kMaxSnapItems - iStart);
    for (int i = iStart; i < pList->nItems; i++) {
        s_anListed[i] = i < iStart + nItems ? anUnits[i - iStart] : -1;
    }
    if (pList->iFirst < 0) {
        int iFirst = -1;
        for (int i = iStart; i < iStart + nItems && i < pList->nItems; i++) {
            iFirst = iFirst < 0 || pList->aItems[i].nId < pList->aItems[iFirst].nId ? i : iFirst;
        }
        pList->iFirst = iFirst;
    }
}

// The box that asks how much gold to drop, to put into the stash or to take out.
bool IsGoldBoxOpen() {
    return UI::Dialog::GetDialogCounter() && UI::ui::gpDialogDefaultActionCallback && UI::ui::gpUiGoldTransactionDialog;
}

bool IsExpansion() {
    return GAME::Game::CheckExpansion();
}

// What lies in the body slots or belt boxes from iStart on.
void NoteItems(const PanelList& tList, int iStart, const D2UnitStrc* pOwner) {
    D2UnitStrc* pHand = HandItem();
    for (int i = iStart; i < tList.nItems; i++) {
        const Pad::SnapItem& t = tList.aItems[i];
        D2UnitStrc* pItem = nullptr;
        if (pOwner && pOwner->pInventory) {
            pItem = t.eGroup == Pad::kSnapBelt ? D2Common::INVENTORY::Inventory::GetItemInBeltSlot(pOwner->pInventory, t.nId)
                                               : D2Common::INVENTORY::Inventory::GetItemByGridOffset(pOwner->pInventory, t.nId);
        }
        s_anListed[i] = pItem && (!pHand || UI::Inv::PadGoesIntoSocket(pHand, pItem)) ? static_cast<int>(UnitGetId(pItem)) : -1;
    }
}

// The inventory's half: it is drawn beside the stash, the cube, a shop and the trade screen too.
void AddInventory(PanelList* pList, D2UnitStrc* pPlayer, D2UnitStrc* pHand) {
    const int nRight = UI::ui::ScreenSizeX - UI::Inv::gnPanelOffsetX, nBottom = UI::Inv::ScreenSizeY + UI::Inv::gnPanelOffsetY;
    const int iBody = pList->nItems;
    const int nBody = UI::Inv::PadListBodySlots(pList->aItems + iBody, Pad::kMaxSnapItems - iBody, FALSE);
    if (nBody == 0) {
        return;
    }
    pList->nItems += nBody;
    NoteItems(*pList, iBody, pPlayer);
    AddGrid(pList, UI::Inv::pInventoryGridScreenCoordinated, pPlayer, INVPAGE_INVENTORY, pHand);
    if (pList->iFirst < 0 && !pHand) {
        pList->iFirst = iBody + nBody;
    }
    if (pHand) {
        return;  // the buttons close the panel or ask for gold: nothing for an item in the hand
    }
    for (int i = iBody; i < iBody + nBody && IsExpansion(); i++) {
        const Pad::SnapItem& t = pList->aItems[i];
        if (t.nId == BODYLOC_R_ARM || t.nId == BODYLOC_L_ARM) {
            Add(pList, {t.rc.nLeft, t.rc.nTop - 0x18, t.rc.nRight, t.rc.nTop}, Pad::kSnapButton, t.nId);  // sIsMouseOverWeaponSwapSlot
        }
    }
    if (!UI::ui::GetUIFlag(UI_NPCSHOP)) {
        if (!UI::ui::GetUIFlag(UI_MPTRADE)) {  // PadListTrade has it
            Add(pList, {nRight - 0xed, nBottom - 0x57, nRight - 0xd8, nBottom - 0x44}, Pad::kSnapButton, 0);  // sIsMouseOverGoldButton
        }
        Add(pList, {nRight - 0x12e, nBottom - 0x60, nRight - 0x10d, nBottom - 0x3f}, Pad::kSnapButton, 1);  // IsMouseOverCloseButton
    }
}

void AddStash(PanelList* pList, D2UnitStrc* pPlayer, D2UnitStrc* pHand) {
    if (UI::StashTabs::IsShown()) {
        UI::StashTabs::Target aTargets[UI::StashTabs::kMaxTargets];
        const int nTargets = UI::StashTabs::ListTargets(aTargets, UI::StashTabs::kMaxTargets);
        int nButton = 100;
        for (int i = 0; i < nTargets; i++) {
            const UI::StashTabs::Target& t = aTargets[i];
            switch (t.eKind) {
                case UI::StashTabs::kTargetGrid:
                    AddGrid(pList, UI::Inv::pBigBankPageGridScreenCoordinates, pPlayer, static_cast<eInventoryPage>(t.nCode), pHand);
                    break;
                case UI::StashTabs::kTargetCubeGrid: {
                    D2GridScreenCoordinates tCube = UI::Inv::pTransmogrifyBoxGridScreenCoordinates;
                    tCube.nPixelLeft = t.rc.nLeft;
                    tCube.nTop = t.rc.nTop;
                    tCube.nRight = t.rc.nRight;
                    tCube.nBottom = t.rc.nBottom;
                    tCube.nCellWidth = tCube.nCellWidth ? tCube.nCellWidth : 29;
                    tCube.nCellHeight = tCube.nCellHeight ? tCube.nCellHeight : 29;
                    tCube.nGridCols = (t.rc.nRight - t.rc.nLeft) / tCube.nCellWidth;
                    tCube.nGridRows = (t.rc.nBottom - t.rc.nTop) / tCube.nCellHeight;
                    AddGrid(pList, tCube, pPlayer, INVPAGE_CUBE, pHand);
                    break;
                }
                case UI::StashTabs::kTargetTab:
                    Add(pList, t.rc, Pad::kSnapTab, static_cast<int>(t.nCode));
                    break;
                case UI::StashTabs::kTargetStack:
                    Add(pList, t.rc, Pad::kSnapOther, static_cast<int>(t.nCode));
                    break;
                case UI::StashTabs::kTargetPrevPage:
                case UI::StashTabs::kTargetNextPage:
                    Add(pList, t.rc, Pad::kSnapOther, nButton++);
                    break;
                default:
                    if (!pHand) {
                        Add(pList, t.rc, Pad::kSnapButton, nButton++);
                    }
                    break;
            }
        }
        return;
    }
    const int nLeft = UI::Inv::gnPanelOffsetX, nBottom = UI::Inv::ScreenSizeY + UI::Inv::gnPanelOffsetY;
    AddGrid(pList, IsExpansion() ? UI::Inv::pBigBankPageGridScreenCoordinates : UI::Inv::pBankPageGridScreenCoordinates, pPlayer, INVPAGE_STASH, pHand);
    if (pHand) {
        return;
    }
    const int nGold = nBottom - (IsExpansion() ? 0x1c7 : 0x103);
    Add(pList, {nLeft + 0x49, nGold, nLeft + 0x97, nGold + 0x12}, Pad::kSnapButton, 2);  // the gold (sIsMouseOverStashCloseBtn)
    const int nCloseX = UI::Inv::GetGoldButtonX(), nCloseY = UI::Inv::GetGoldButtonY();
    Add(pList, {nCloseX + 1, nCloseY - 0x22, nCloseX + 0x28, nCloseY + 5}, Pad::kSnapButton, 3);  // close (sIsMouseOverStashGoldBtn)
}

void AddCube(PanelList* pList, D2UnitStrc* pPlayer, D2UnitStrc* pHand) {
    const int nLeft = UI::Inv::gnPanelOffsetX, nBottom = UI::Inv::ScreenSizeY + UI::Inv::gnPanelOffsetY;
    AddGrid(pList, UI::Inv::pTransmogrifyBoxGridScreenCoordinates, pPlayer, INVPAGE_CUBE, pHand);
    if (pHand) {
        return;
    }
    Add(pList, {nLeft + 0x91, nBottom - 0xde, nLeft + 0xb8, nBottom - 0xb7}, Pad::kSnapButton, 4);   // transmute (sCheckSomeCoords)
    Add(pList, {nLeft + 0x114, nBottom - 0x63, nLeft + 0x13b, nBottom - 0x3c}, Pad::kSnapButton, 5);  // close (sIsMouseOverTransmuteBtn)
}

// The goods are for buying only: an item in the hand is sold at once by a click on them, so they are no place for it.
void AddShop(PanelList* pList, D2UnitStrc* pHand) {
    if (pHand) {
        return;
    }
    const int iShop = pList->nItems, nTab = UI::Inv::PadGetShopTab();
    pList->nItems += UI::Inv::PadListShop(pList->aItems + iShop, Pad::kMaxSnapItems - iShop);
    pList->iFirst = iShop < pList->nItems ? iShop : pList->iFirst;  // a gambler's goods lie on a page without a tab: the buy button
    for (int i = iShop; i < pList->nItems; i++) {
        if (pList->aItems[i].eGroup == Pad::kSnapTab && pList->aItems[i].nId == nTab) {
            pList->iFirst = i;
        }
    }
    const int iGoods = pList->nItems;
    int nNpc;
    if (UI::npcmenu::GetInteractedUnitGuid(&nNpc)) {
        AddGrid(pList, UI::Inv::pNpcInventoryGridScreenCoordinates, UNIT::CUnit::UnitGetFromId(nNpc, UNIT_MONSTER), static_cast<eInventoryPage>(nTab),
                nullptr);
    }
    const int nListed = pList->nItems;
    pList->nItems = iGoods;
    for (int i = iGoods; i < nListed; i++) {
        if (s_anListed[i] != -1) {  // an empty place is good for nothing here
            pList->aItems[pList->nItems++] = pList->aItems[i];
        }
    }
    std::fill(s_anListed + iShop, s_anListed + nListed, -1);  // never to the hand
    s_iGoods = iGoods;
    s_iGoodsEnd = pList->nItems;
}

void AddMercenary(PanelList* pList, D2UnitStrc* pHand) {
    const int iBody = pList->nItems;
    pList->nItems += UI::Inv::PadListBodySlots(pList->aItems + iBody, Pad::kMaxSnapItems - iBody, TRUE);
    NoteItems(*pList, iBody, UI::Inv::GetMercenaryUnit());
    if (pHand || pList->nItems == iBody) {
        return;
    }
    pList->iFirst = pList->iFirst < 0 ? iBody : pList->iFirst;
    const int nLeft = UI::Inv::gnPanelOffsetX, nBottom = UI::Inv::ScreenSizeY + UI::Inv::gnPanelOffsetY;
    Add(pList, {nLeft + 0x110, nBottom - 0x5f, nLeft + 0x131, nBottom - 0x3e}, Pad::kSnapButton, 6);  // close (HandleMercInvLeftClick)
}

constexpr int kMercenaryIcon = 7;  // the nId among the buttons here

// What can be clicked outside the panels: the mercenary's portrait and the mini panel, which does nothing for an item in the hand.
void AddScreen(PanelList* pList, D2UnitStrc* pHand) {
    Pad::PadRect rc;
    if (UI::Hireables::PadGetMercenaryIcon(&rc)) {
        Add(pList, rc, Pad::kSnapOther, kMercenaryIcon);
    }
    if (!pHand) {
        pList->nItems += UI::MiniPanel::PadListMiniPanel(pList->aItems + pList->nItems, Pad::kMaxSnapItems - pList->nItems);
    }
}

// The box for an item to imbue, socket or name: the item is in its slot, though the player's hand still has it.
bool IsItemInBox() {
    return UI::ui::GetUIFlag(UI_ANVIL) && UI::ui::gnPlayerCashDisplay == 2;
}

void AddItemBox(PanelList* pList, D2UnitStrc* pHand) {
    const int nLeft = UI::WideArtOffsetX();
    if (pHand) {
        Add(pList, {nLeft + 0x7b, 0x6a, nLeft + 0xd4, 0xdd}, Pad::kSnapOther, 0);  // InputUseItemClick
        return;
    }
    for (int i = 0; i < UI::UseItem::nCashDisplayItemCount && i < 2; i++) {
        const D2NpcCashTabStrc& t = gaNpcCashTabs[i];
        Add(pList, {nLeft + t.nHitBoxX1, t.nHitBoxY1, nLeft + t.nHitBoxX2 + 1, t.nHitBoxY2 + 1}, Pad::kSnapButton, 7 + i);
    }
    if (IsItemInBox()) {
        pList->iFirst = pList->nItems - 1;  // the second one cancels
    }
}

// Whether the box on top spends or gives up something: gold, an item, the character's points, peace; or lets another player trade.
bool IsSpendingBox() {
    const D2DialogStrc* pTop = UI::Dialog::GetActualDialog();
    const D2NpcMenuStateStrc& t = UI::npcmenu::gNpcMenuState;
    return IsGoldBoxOpen() || IsItemInBox() || UI::Party::PadIsAskingHostility() ||
           (pTop && UI::Dialog::GetDialogCounter() && (pTop == UI::Dialog::gpTradeAgreeDialog || pTop == t.pTransactionConfirmDialog || pTop == t.pActionConfirmDialog ||
                                                                         pTop == t.pMercListDialog));
}

constexpr int kFirstRow = 100;  // the nId of the hirelings' list's first row; below that are the lines of its box

// The rows of the hirelings' list that show, as HitTestItem has them.
void AddRows(PanelList* pList, const ::ListBoxImplementation& tBox) {
    int nTop = tBox.nPosY + 0xc;
    const int nVisible = tBox.nFirstVisibleIndex + tBox.nVisibleRows;
    for (int i = tBox.nFirstVisibleIndex; i < tBox.nItemCount && i < nVisible; i++) {
        int nBottom = nTop;
        for (const auto& wszText : tBox.aItems[i].wszText) {
            nBottom += wszText[0] ? tBox.nLineHeight : 0;
        }
        Add(pList, {tBox.nPosX + 1, nTop + 1, tBox.nScrollBarX - 0xe, nBottom}, Pad::kSnapRow, kFirstRow + i);
        nTop = nBottom + tBox.nItemSpacing;
    }
}

// From the last row that shows, down scrolls while there are more, and up from the first one: the pointer stays and has the next row under it.
void ScrollRows(Pad::Intent* pIntent, const PanelList& tList) {
    const D2NpcMenuStateStrc& tNpc = UI::npcmenu::gNpcMenuState;
    if (!tNpc.pMercListBox || UI::Dialog::GetActualDialog() != tNpc.pMercListDialog) {
        return;
    }
    ::ListBoxImplementation* pBox = tNpc.pMercListBox->pImplementation;
    float fX, fY;
    Pad::GetPointer(&fX, &fY);
    const int iUnder = Pad::SnapItemAt(tList.aItems, tList.nItems, fX, fY), nRow = iUnder < 0 ? -1 : tList.aItems[iUnder].nId - kFirstRow;
    if (nRow < 0) {
        return;
    }
    if (Pad::IsPressed(*pIntent, Pad::kCmdMenuDown) && nRow == pBox->nFirstVisibleIndex + pBox->nVisibleRows - 1 && nRow + 1 < pBox->nItemCount) {
        pBox->nSelectedIndex = nRow;
        pBox->pVtable->OnDownArrow(pBox, nullptr);
        pIntent->nPressed &= ~Pad::CommandBit(Pad::kCmdMenuDown);
    }
    if (Pad::IsPressed(*pIntent, Pad::kCmdMenuUp) && nRow == pBox->nFirstVisibleIndex && nRow > 0) {
        pBox->nSelectedIndex = nRow;
        pBox->pVtable->OnUpArrow(pBox, nullptr);
        pIntent->nPressed &= ~Pad::CommandBit(Pad::kCmdMenuUp);
    }
}

// The lines of the box on top that can be clicked, by sHandleMouseUpEvent. A box that spends opens on its last line, which cancels.
void ListBox(PanelList* pList) {
    const D2DialogStrc* pDialog = UI::Dialog::GetActualDialog();
    if (!pDialog || IsGoldBoxOpen()) {
        return;
    }
    const D2NpcMenuStateStrc& tNpc = UI::npcmenu::gNpcMenuState;
    if (pDialog == tNpc.pMercListDialog && tNpc.pMercListBox) {
        AddRows(pList, *tNpc.pMercListBox->pImplementation);
    }
    const bool bSpends = IsSpendingBox();
    int nBase = pDialog->pCoords2.y;
    for (int i = 0; i < pDialog->nSubCounter; i++) {
        nBase += pDialog->aStringData[i].nYPos;
        if (pDialog->aStringData[i].nCallbackParam == 1) {
            pList->iFirst = bSpends || pList->iFirst < 0 ? pList->nItems : pList->iFirst;
            Add(pList, {pDialog->pCoords2.x + 0x10, nBase - 0xa, pDialog->pCoords2.x + pDialog->nBackgroundWidth - 0xf, nBase + 4}, Pad::kSnapRow, i);
        }
    }
}

void AddTrade(PanelList* pList, D2UnitStrc* pPlayer, D2UnitStrc* pHand) {
    const int iFirst = pList->iFirst, iStart = pList->nItems;
    pList->iFirst = -1;
    AddGrid(pList, UI::Inv::pTradePage2GridScreenCoordinates, pPlayer, INVPAGE_TRADEGRID2, pHand);
    pList->iOffer = pList->iFirst < 0 && iStart < pList->nItems && !pHand ? iStart : pList->iFirst;
    pList->iFirst = iFirst < 0 ? pList->iOffer : iFirst;
    const int iOwn = pList->nItems;
    pList->nItems += UI::Trade::PadListTrade(pList->aItems + iOwn, Pad::kMaxSnapItems - iOwn);
    std::fill(s_anListed + iOwn, s_anListed + pList->nItems, -1);
}

void ListPanels(PanelList* pList) {
    pList->nItems = 0;
    pList->iFirst = -1;
    pList->iOffer = -1;
    s_iGoods = s_iGoodsEnd = 0;
    D2UnitStrc* pPlayer = UNIT::Player::GetPlayerUnitUI();
    if (!pPlayer || UI::ui::GetUIFlag(UI_ESCMENU)) {
        return;
    }
    if (UI::Dialog::GetDialogCounter()) {
        ListBox(pList);
        return;
    }
    if (IsItemInBox()) {
        AddItemBox(pList, nullptr);
        return;
    }
    D2UnitStrc* pHand = HandItem();
    const int nBelt = UI::Panel::PadListBeltBoxes(pList->aItems, Pad::kMaxSnapItems);  // first: the open belt lies over the panels
    pList->nItems = nBelt;
    NoteItems(*pList, 0, pPlayer);
    AddInventory(pList, pPlayer, pHand);
    if (UI::ui::GetUIFlag(UI_STASH)) {
        AddStash(pList, pPlayer, pHand);
    }
    if (UI::ui::GetUIFlag(UI_NPCSHOP)) {
        AddShop(pList, pHand);
    }
    if (UI::ui::GetUIFlag(UI_ANVIL)) {
        AddItemBox(pList, pHand);
    }
    if (UI::ui::GetUIFlag(UI_CUBE)) {
        AddCube(pList, pPlayer, pHand);
    }
    if (UI::ui::GetUIFlag(UI_MERCINV)) {
        AddMercenary(pList, pHand);
    }
    if (UI::ui::GetUIFlag(UI_MPTRADE)) {
        AddTrade(pList, pPlayer, pHand);
    }
    if (pList->nItems == nBelt) {
        pList->nItems = 0;
    }
    const int iPages = pList->nItems;
    AddPages(pList);
    if (pList->nItems && UI::Path::DrawGetTypeOfBorder()) {
        AddScreen(pList, pHand);
    }
    std::fill(s_anListed + iPages, s_anListed + pList->nItems, -1);
}

}  // namespace

// The game has a cursor of its own, in the middle after a load, and hears nothing of a move to where the pointer already is.
void MovePointer(float fX, float fY) {
    if (Cursor::GetMouseX() != static_cast<int>(fX) || Cursor::GetMouseY() != static_cast<int>(fY)) {
        Pad::SetPointer(fX, fY < 1.0f ? fY + 1.0f : fY - 1.0f);
    }
    Pad::SetPointer(fX, fY);
}

void PointAt(const Pad::PadRect& rc) {
    MovePointer(static_cast<float>(rc.nLeft + rc.nRight) * 0.5f, static_cast<float>(rc.nTop + rc.nBottom) * 0.5f);
}

void PointAt(const PanelList& tList, int iItem) {
    PointAt(tList.aItems[iItem].rc);
}

namespace {

// Whether a panel or the control panel lies there, and not the world.
bool IsCovered(float fX, float fY) {
    const uint32_t nBorder = UI::Path::DrawGetTypeOfBorder();  // 1: a panel on the right, 2: on the left, 3: on both
    return fY >= static_cast<float>(UI::Inv::ScreenSizeY - 0x2f) || (nBorder & (fX >= static_cast<float>(UI::ui::ScreenSizeX) * 0.5f ? 1 : 2));
}

// An item in the hand lies where it was lifted from until the player moves on: the same press puts it back.
void StepLift(const Pad::Intent& tIntent, const PanelList& tList, bool bHand, uint64_t nNowMs) {
    float fX, fY;
    Pad::GetPointer(&fX, &fY);
    if (s_tLift.nUntilMs && (nNowMs > s_tLift.nUntilMs || fX != s_tLift.fX || fY != s_tLift.fY)) {
        s_tLift.nUntilMs = 0;
    }
    if (bHand && s_tLift.nUntilMs) {
        const Pad::PadRect& rc = s_tLift.tFrom.rc;
        for (int i = 0; i < tList.nItems; i++) {
            const Pad::SnapItem& t = tList.aItems[i];
            if (t.eGroup == Pad::kSnapGrid && t.nId == s_tLift.tFrom.nId && t.rc.nLeft >= rc.nLeft && t.rc.nTop >= rc.nTop &&
                t.rc.nRight <= rc.nRight && t.rc.nBottom <= rc.nBottom) {
                PointAt(tList, i);
                break;
            }
        }
        s_tLift.nUntilMs = 0;
    }
    const int iUnder = Pad::SnapItemAt(tList.aItems, tList.nItems, fX, fY);
    if (!bHand && Pad::IsPressed(tIntent, Pad::kCmdMenuSelect) && iUnder >= 0 && tList.aItems[iUnder].eGroup == Pad::kSnapGrid) {
        s_tLift = {tList.aItems[iUnder], fX, fY, nNowMs + kAnswerMs};
    }
}

// Where an item lies, as one number; 0 when it is gone.
int PlaceOfItem(int nItem) {
    D2UnitStrc* pItem = nItem == -1 ? nullptr : UNIT::CUnit::UnitGetFromId(nItem, UNIT_ITEM);
    if (!pItem) {
        return 0;
    }
    int nPlace = 1 + static_cast<int>(UnitGetMode(pItem));
    nPlace = nPlace * 31 + D2Common::ITEMS::Items::GetContainingInventoryPage(pItem);
    nPlace = nPlace * 31 + D2Common::ITEMS::Items::GetBodyLocation(pItem);
    return (nPlace * 31 + D2Common::Units::GetXPosFromDynamicPathUnit(pItem)) * 31 + D2Common::Units::GetYPosFromDynamicPathUnit(pItem);
}

// An item is in the hand, or A has sent for one and the server has not answered yet.
bool IsHandBusy(uint64_t nNowMs) {
    const int nSent = HandItem() || PlaceOfItem(s_tAnswer.nItem) != s_nSentPlace ? -1 : s_tAnswer.nItem;
    return StepAnswer(&s_tAnswer, nSent, nNowMs) || HandItem();
}

// A is about to lift what lies under the pointer.
void NoteSent(const Pad::Intent& tIntent, const PanelList& tList, uint64_t nNowMs) {
    if (!Pad::IsPressed(tIntent, Pad::kCmdMenuSelect) || HandItem() || Cursor::GetItemType() == 6 || Cursor::GetItemType() == 8 ||
        UI::Inv::CanReturnToShop()) {  // the cursor uses it, or a shop's button sells or repairs it
        return;
    }
    float fX, fY;
    Pad::GetPointer(&fX, &fY);
    const int iUnder = Pad::SnapItemAt(tList.aItems, tList.nItems, fX, fY);
    if (iUnder >= 0 && s_anListed[iUnder] != -1) {
        s_tAnswer = {s_anListed[iUnder], nNowMs};
        s_nSentPlace = PlaceOfItem(s_tAnswer.nItem);
    }
}

void PlayCannot() {
    UNIT::UnitSnd::PlayPlayerSound(UNIT::Player::GetPlayerUnitUI(), kSoundCannot);
}

// A box or a text over the panels, with clicks and an Escape of its own.
bool IsTextOnTop() {
    return UI::Dialog::GetDialogCounter() || UI::Text::IsScrollingTextActive() || UI::npcmenu::IsAnyNpcDialogOpen() || IsItemInBox();
}

// Takes the clicks out that must not be: into the world behind a panel, and with an item in the hand on anything but a place for it.
void CheckClicks(Pad::Intent* pIntent, const PanelList& tList, bool bBusy) {
    constexpr uint64_t kClicks = Pad::CommandBit(Pad::kCmdMenuSelect) | Pad::CommandBit(Pad::kCmdMenuUse);
    float fX, fY;
    Pad::GetPointer(&fX, &fY);
    const int iUnder = Pad::SnapItemAt(tList.aItems, tList.nItems, fX, fY);
    if (!(pIntent->nPressed & kClicks) || IsTextOnTop() || (iUnder >= 0 && !(bBusy && tList.aItems[iUnder].eGroup == Pad::kSnapButton))) {
        return;  // a button closes or changes the panel, so it waits for an item on its way
    }
    const bool bWorld = !IsCovered(fX, fY) && (bBusy || UI::Path::DrawGetTypeOfBorder());
    if (bBusy && (bWorld || Pad::IsPressed(*pIntent, Pad::kCmdMenuSelect))) {
        PlayCannot();
    }
    pIntent->nPressed &= ~(bWorld ? kClicks : bBusy ? Pad::CommandBit(Pad::kCmdMenuSelect) : 0);
}

// A gem, rune or jewel in the hand is used up by a click on an item with a free socket: A has to be meant for it.
void CheckSocket(Pad::Intent* pIntent, const Pad::Intent& tIntent, const PanelList& tList, uint64_t nNowMs) {
    constexpr uint64_t kDirections = Pad::CommandBit(Pad::kCmdMenuUp) | Pad::CommandBit(Pad::kCmdMenuDown) |
                                     Pad::CommandBit(Pad::kCmdMenuLeft) | Pad::CommandBit(Pad::kCmdMenuRight);
    D2UnitStrc* pHand = HandItem();
    float fX, fY;
    Pad::GetPointer(&fX, &fY);
    const int iUnder = Pad::SnapItemAt(tList.aItems, tList.nItems, fX, fY);
    const bool bMay = StepSocket(&s_tSocket, pHand ? static_cast<int>(UnitGetId(pHand)) : -1, pHand && iUnder >= 0 ? s_anListed[iUnder] : -1, fX, fY,
                                 tIntent.fMoveX != 0.0f || tIntent.fMoveY != 0.0f, tIntent.nPressed & kDirections, nNowMs);
    if (!bMay && Pad::IsPressed(*pIntent, Pad::kCmdMenuSelect) && !IsTextOnTop()) {
        pIntent->nPressed &= ~Pad::CommandBit(Pad::kCmdMenuSelect);
        PlayCannot();
    }
}

// On the mercenary's portrait: the item in the hand goes to the mercenary, if it is one to take. Without one A opens the inventory there, as X does; the
// game's own right click wants the pointer to rest there first.
void StepMercenary(Pad::Intent* pIntent, bool bBusy) {
    constexpr uint64_t kSelect = Pad::CommandBit(Pad::kCmdMenuSelect), kUse = Pad::CommandBit(Pad::kCmdMenuUse);
    bool bGives;
    if (!(pIntent->nPressed & (kSelect | kUse)) || IsTextOnTop() || !IsOnMercenary(&bGives)) {
        return;
    }
    const bool bSelect = pIntent->nPressed & kSelect;
    if (bSelect && bGives) {
        pIntent->nPressed &= ~kUse;
        return;
    }
    pIntent->nPressed &= ~(kSelect | kUse);
    if (bSelect && bBusy) {
        PlayCannot();
    } else {
        UI::ui::SetUIFlag(UI_MERCINV, UI_SET, 0);
    }
}

bool IsDeadOrDying() {
    const D2UnitStrc* pPlayer = UNIT::Player::GetPlayerUnitUI();
    return !pPlayer || UNIT::Player::IsPlayerDead() || UnitGetMode(pPlayer) == eD2PlayerAnimMode_ns::Death ||
           UnitGetMode(pPlayer) == eD2PlayerAnimMode_ns::Dead;
}

constexpr uint64_t kPortraits = 1ull << UI_HIREABLES;  // set while the player has a pet, a mercenary or a party: no panel

// Where the world shows beside the inventory a mouse can put an item down; the stash, the cube and a panel on either side leave it no place to click.
bool IsOnlyInventory() {
    return (OpenScreens() & ~kPortraits) == 1ull << UI_INVENTORY && UI::Path::DrawGetTypeOfBorder() == 1 && UI::Inv::PadIsInventoryMode() &&
           !UI::npcmenu::IsShopActive();
}

bool IsOnlyTrade() {
    constexpr uint64_t kBeside = 1ull << UI_INVENTORY | 1ull << UI_NPCMENU | kPortraits;
    return (OpenScreens() & ~kBeside) == 1ull << UI_NPCSHOP && UI::Inv::PadIsTradeMode();
}

bool IsSellDropFree() {
    return !IsDeadOrDying() && !IsTextOnTop() && Cursor::GetItemType() != 6 && Cursor::GetItemType() != 8;
}

struct SellDropChoice {
    SellDrop eDoes;
    D2UnitStrc* pItem;  // for eDoes
    bool bRefuses;      // there is an item, but not one to sell or drop here
};

SellDropChoice ChooseFrom(const PanelList& tList, uint64_t nNowMs) {
    D2UnitStrc* pHand = HandItem();
    float fX, fY;
    Pad::GetPointer(&fX, &fY);
    const int iUnder = Pad::SnapItemAt(tList.aItems, tList.nItems, fX, fY);
    D2UnitStrc* pItem = pHand;
    if (!pHand && iUnder >= 0 && s_anListed[iUnder] != -1 && tList.aItems[iUnder].eGroup == Pad::kSnapGrid) {
        D2UnitStrc* pUnder = UNIT::CUnit::UnitGetFromId(s_anListed[iUnder], UNIT_ITEM);
        pItem = pUnder && D2Common::ITEMS::Items::GetContainingInventoryPage(pUnder) == INVPAGE_INVENTORY ? pUnder : nullptr;
    }
    // The mark is the game's, for an item that waits for the server.
    const bool bOnItsWay = s_tDrop.nItem != -1 || UI::QuickMove::IsUnderWay() || (IsHandBusy(nNowMs) && !pHand) || (pItem && UNIT::PlayerIsUnInterruptable(pItem));
    SellDropState t = {};
    t.bTrade = IsOnlyTrade();
    t.bInventory = IsOnlyInventory();
    t.bFree = !bOnItsWay && IsSellDropFree();
    t.bItem = pItem != nullptr;
    t.bQuest = pItem && !D2Common::ITEMS::Items::IsNotQuestOrHammerType(UnitGetClass(pItem));
    t.bSellable = t.bTrade && UI::Inv::PadCanSell(pItem);
    const SellDrop eDoes = ChooseSellDrop(t);
    const bool bThere = pHand || (iUnder >= 0 && (s_anListed[iUnder] != -1 || (iUnder >= s_iGoods && iUnder < s_iGoodsEnd)));
    return {eDoes, pItem, eDoes == kSellDropNone && bThere && !bOnItsWay && !IsTextOnTop() && !UI::ui::GetUIFlag(UI_SKILLSELECT)};
}

// Goes on with a drop that waits for its item, also under a box or the Esc menu, which end it.
void StepPendingDrop(bool bPad, uint64_t nNowMs) {
    D2UnitStrc* pHand = HandItem();
    if (StepDrop(&s_tDrop, pHand ? static_cast<int>(UnitGetId(pHand)) : -1, bPad && IsOnlyInventory() && IsSellDropFree(), nNowMs) == kDropNow) {
        UI::Inv::PadDropItem(pHand);
    }
}

// A or X has just been used with the item in the hand or on one of the player's own, and the server has not answered yet.
bool IsClickWaiting(const Pad::Intent& tPress, const PanelList& tList, uint64_t nNowMs) {
    const D2UnitStrc* pHand = HandItem();
    float fX, fY;
    Pad::GetPointer(&fX, &fY);
    const int iUnder = Pad::SnapItemAt(tList.aItems, tList.nItems, fX, fY);
    const bool bClick = (Pad::IsPressed(tPress, Pad::kCmdMenuSelect) || Pad::IsPressed(tPress, Pad::kCmdMenuUse)) &&
                        (pHand || (iUnder >= 0 && s_anListed[iUnder] != -1));
    return StepClick(&s_tClick, bClick, pHand ? static_cast<int>(UnitGetId(pHand)) : -1, nNowMs);
}

void StepMercenaryKey(uint64_t nNowMs) {
    const MercenaryKey eKey = MercenaryKeyOffered();
    if (eKey == kMercenaryNone) {
        return;
    }
    if (s_tDrop.nItem != -1 || UI::QuickMove::IsUnderWay() || (IsHandBusy(nNowMs) && !HandItem())) {
        PlayCannot();
        return;
    }
    if (eKey == kMercenaryOpen) {
        s_tMercenary.bBack = true;
        Pad::GetPointer(&s_tMercenary.fX, &s_tMercenary.fY);
    }
    Pad::ReleasePointer();
    UI::ui::SetUIFlag(UI_MERCINV, eKey == kMercenaryOpen ? UI_SET : UI_RESET, 0);
    s_tMercenary.eNext = eKey == MercenaryKeyOffered() ? kMercenaryNone : eKey;
}

void StepSellDrop(const PanelList& tList, uint64_t nNowMs) {
    const SellDropChoice t = ChooseFrom(tList, nNowMs);
    if (t.eDoes == kSellDropNone) {
        if (t.bRefuses) {
            PlayCannot();
        }
        return;
    }
    const bool bHand = t.pItem == HandItem();
    const int nItem = static_cast<int>(UnitGetId(t.pItem));
    if (t.eDoes == kSellDropSell ? !UI::Inv::PadSellItem(t.pItem) : !bHand && !UI::Inv::PadLiftItem(t.pItem)) {
        PlayCannot();
    } else if (t.eDoes == kSellDropDrop) {
        s_tDrop = {nItem, false, nNowMs};
        s_tLift = {};
        StepPendingDrop(true, nNowMs);
    }
}

// Where an item in the hand has no place that is free: on the panel, but on nothing in it.
void PointAtNothing() {
    const bool bRight = UI::Path::DrawGetTypeOfBorder() & 1;
    MovePointer(static_cast<float>(bRight ? UI::ui::ScreenSizeX - UI::Inv::gnPanelOffsetX - 0x28 : UI::Inv::gnPanelOffsetX + 0x28),
                static_cast<float>(UI::Inv::ScreenSizeY + UI::Inv::gnPanelOffsetY - 0x50));
}

// The arrow keys choose in the Esc menu and Enter takes the choice, but a move of its cursor chooses the row there: the pointer goes along, and
// A counts only while the two agree. A page starts on its last row, back to the game or to the page before.
void StepEscMenu(Pad::Intent tIntent, uint64_t nNowMs) {
    Pad::SnapItem aRows[16];
    const int nRows = UI::EscMenu::PadListEscMenu(aRows, 16);
    const void* pPage;
    const int nChosen = UI::EscMenu::PadGetEscMenuItem(&pPage);
    if (s_bEscStart && nRows) {
        s_bEscStart = false;
        PointAt(aRows[nRows - 1].rc);
    }
    if (tIntent.fMoveX != 0.0f || tIntent.fMoveY != 0.0f) {
        s_nFollowUntilMs = 0;
        s_nFollowSteps = 0;
    }
    float fX, fY;
    Pad::GetPointer(&fX, &fY);
    const int iUnder = Pad::SnapItemAt(aRows, nRows, fX, fY);
    const bool bAgree = !s_bEscStart && Cursor::GetMouseY() == static_cast<int>(fY) && (iUnder < 0 || aRows[iUnder].nId == nChosen);
    for (int i = 0; i < nRows && !bAgree && (nNowMs < s_nFollowUntilMs || s_nFollowSteps > 0); i++) {
        if (aRows[i].nId == nChosen) {
            PointAt(aRows[i].rc);
        }
    }
    if (s_nFollowSteps > 0) {
        s_nFollowSteps--;
    }
    if (!bAgree) {
        tIntent.nPressed &= ~Pad::CommandBit(Pad::kCmdMenuSelect);
    }
    if (Pad::IsPressed(tIntent, Pad::kCmdMenuUp) || Pad::IsPressed(tIntent, Pad::kCmdMenuDown)) {
        s_nFollowUntilMs = nNowMs + kFollowMs;
        s_nFollowSteps = kFollowSteps;
    }
    Pad::MenuView tView = {};
    tView.szName = "esc";
    tView.eDpad = Pad::kDpadArrows;
    tView.bSelectIsEnter = true;
    tView.nCurrentTab = -1;
    Pad::StepMenu(tIntent, tView, nNowMs);
}

// The amount and its frame, as the box is drawn.
Pad::PadRect AmountRect() {
    const ::EditBoxImplementation& t = *UI::ui::gpDialogDefaultActionCallback->pImplementation;
    return {t.nTextX - 14, t.nTextY - 20, t.nTextX + 153, t.nTextY + 6};
}

// The gold box opens on its cancel button. The D-pad changes the amount and takes the pointer to it: up and down in steps that grow while it is held,
// left to nothing and right to all. A there is OK, and on a button a click.
void StepGoldBox(const Pad::Intent& tIntent, uint64_t nNowMs) {
    ::EditBoxWrapper* pEdit = UI::ui::gpDialogDefaultActionCallback;
    const bool bUp = Pad::IsPressed(tIntent, Pad::kCmdMenuUp), bDown = Pad::IsPressed(tIntent, Pad::kCmdMenuDown);
    const bool bLeft = Pad::IsPressed(tIntent, Pad::kCmdMenuLeft), bRight = Pad::IsPressed(tIntent, Pad::kCmdMenuRight);
    if (!Pad::IsDown(tIntent, Pad::kCmdMenuUp) && !Pad::IsDown(tIntent, Pad::kCmdMenuDown)) {
        s_nAmountSteps = 0;
    }
    const int nMax = pEdit->pImplementation->nMaxValue;
    const Pad::SnapItem tAmount = {AmountRect(), Pad::kSnapOther, 0};
    if (bUp != bDown) {
        pEdit->pVtable->SetNumber(pEdit, StepAmount(pEdit->pVtable->GetValue(pEdit), nMax, bUp, s_nAmountSteps++));
    } else if (bLeft != bRight) {
        pEdit->pVtable->SetNumber(pEdit, bLeft ? 0 : nMax);
    }
    if (bUp || bDown || bLeft || bRight) {
        PointAt(tAmount.rc);
    }
    float fX, fY;
    Pad::GetPointer(&fX, &fY);
    Pad::MenuView tView = {};
    tView.szName = "gold";
    tView.eDpad = Pad::kDpadNone;
    tView.bSelectIsEnter = Pad::SnapItemAt(&tAmount, 1, fX, fY) == 0;
    tView.nCurrentTab = -1;
    Pad::StepMenu(tIntent, tView, nNowMs);
}

// The slot on the mercenary's page for the item in the hand, else the first one.
int MercenarySlot(const PanelList& tList) {
    D2UnitStrc* pHand = HandItem();
    Pad::SnapItem aSlots[32];
    const int nSlots = UI::Inv::PadListBodySlots(aSlots, 32, TRUE);
    int iSlot = 0;
    for (int i = 0; i < nSlots && pHand; i++) {
        if (D2Common::ITEMS::Items::CheckBodyLocationFit(pHand, aSlots[i].nId)) {
            iSlot = i;
            break;
        }
    }
    for (int i = 0; i < tList.nItems && iSlot < nSlots; i++) {
        const Pad::SnapItem& t = tList.aItems[i];
        if (t.eGroup == Pad::kSnapBody && t.rc.nLeft == aSlots[iSlot].rc.nLeft && t.rc.nTop == aSlots[iSlot].rc.nTop) {
            return i;
        }
    }
    return -1;
}

// Puts the pointer where a panel or box starts, and back where it was when only a box over the panels has closed.
void PlacePointer(bool bBoxClosed) {
    if (IsGoldBoxOpen()) {
        const ::ButtonImplementation& t = *UI::ui::gpUiGoldDialogCancelButton->pImplementation;
        PointAt({t.nPosX, t.nPosY - t.nHeight, t.nPosX + t.nWidth, t.nPosY});  // IsMouseInBounds
        return;
    }
    if (bBoxClosed && s_tPlace.nOpen && s_tPlace.nOpen == OpenScreens()) {
        MovePointer(s_tPlace.fX, s_tPlace.fY);
        return;
    }
    PanelList tList;
    ListPanels(&tList);
    const MercenaryKey eMercenary = s_tMercenary.eNext;
    s_tMercenary.eNext = kMercenaryNone;
    if (eMercenary == kMercenaryClose && s_tMercenary.bBack && UI::ui::GetUIFlag(UI_INVENTORY)) {
        s_tMercenary.bBack = false;
        MovePointer(s_tMercenary.fX, s_tMercenary.fY);
        return;
    }
    if (eMercenary == kMercenaryOpen) {
        tList.iFirst = MercenarySlot(tList);
    }
    if (tList.iFirst >= 0) {
        if (UI::Dialog::GetDialogCounter() && tList.aItems[tList.iFirst].nId < kFirstRow) {
            UI::Dialog::SetSelectedLine(UI::Dialog::GetActualDialog(), tList.aItems[tList.iFirst].nId);  // a new box takes no moves for 80 ms
        }
        PointAt(tList, tList.iFirst);
    } else if (tList.nItems && HandItem()) {
        PointAtNothing();
    } else if (!s_bEscStart) {
        float fX, fY;
        Pad::GetPointer(&fX, &fY);
        MovePointer(fX, fY);
    }
}

}  // namespace

bool IsOnMercenary(bool* pbGives) {
    Pad::SnapItem tIcon = {};
    float fX, fY;
    Pad::GetPointer(&fX, &fY);
    const bool bOn = UI::Path::DrawGetTypeOfBorder() && UI::Hireables::PadGetMercenaryIcon(&tIcon.rc) && Pad::SnapItemAt(&tIcon, 1, fX, fY) == 0;
    *pbGives = bOn && UI::Hireables::CheckItemCanEquipToHireling(0);
    return bOn;
}

MercenaryKey MercenaryKeyOffered() {
    if (IsDeadOrDying() || IsTextOnTop() || UI::ui::GetUIFlag(UI_ESCMENU) || UI::StashTabs::IsShown()) {
        return kMercenaryNone;
    }
    if (UI::ui::GetUIFlag(UI_MERCINV)) {
        return kMercenaryClose;
    }
    return IsOnlyInventory() && UI::Hireables::PadHasMercenary() ? kMercenaryOpen : kMercenaryNone;
}

SellDrop SellDropOffered() {
    PanelList tList;
    ListPanels(&tList);
    return ChooseFrom(tList, Pad::NowMs()).eDoes;
}

bool StashTargetAtPointer(UI::StashTabs::Target* ptTarget) {
    float fX, fY;
    Pad::GetPointer(&fX, &fY);
    const int nX = static_cast<int>(fX), nY = static_cast<int>(fY);
    UI::StashTabs::Target aTargets[UI::StashTabs::kMaxTargets];
    const int nTargets = UI::StashTabs::ListTargets(aTargets, UI::StashTabs::kMaxTargets);
    for (int i = 0; i < nTargets; i++) {
        const Pad::PadRect& rc = aTargets[i].rc;
        if (nX >= rc.nLeft && nX < rc.nRight && nY >= rc.nTop && nY < rc.nBottom) {
            *ptTarget = aTargets[i];
            return true;
        }
    }
    return false;
}

bool StashStackAtPointer(uint16_t* pnItem) {
    UI::StashTabs::Target t;
    if (!StashTargetAtPointer(&t)) {
        return false;
    }
    if (t.eKind == UI::StashTabs::kTargetStack) {
        *pnItem = static_cast<uint16_t>(t.nCode);
        return true;
    }
    return t.eKind >= UI::StashTabs::kTargetTakeOne && t.eKind <= UI::StashTabs::kTargetToCube && UI::StashTabs::ChosenStack(pnItem);
}

void LeavePanels() {
    s_tGuard = {};
    s_tLift = {};
    s_tAnswer = {-1, 0};
    s_tDrop = {-1};
    s_tClick = {-1, 0};
    s_tSocket = {-1};
    s_tPlace = {};
    s_tMercenary = {};
    s_bInBox = false;
    s_bEscStart = false;
    s_bStashShown = false;
    s_nStashKey = 0;
    LeavePages();
}

void GuardPanels(Pad::Intent* pIntent, uint64_t nNowMs) {
    const bool bInBox = UI::Dialog::GetDialogCounter() || IsItemInBox();
    const bool bStash = UI::StashTabs::IsShown();
    const uint64_t nStashKey = StashKey();
    const bool bTabChanged = !bInBox && !s_bInBox && bStash && s_bStashShown && nStashKey != s_nStashKey &&
                             s_tPlace.nOpen == OpenScreens();
    if (StepGuard(&s_tGuard, ScreenKey(), IsSpendingBox(), nNowMs, pIntent)) {
        s_tLift = {};
        s_nFollowUntilMs = 0;
        s_nFollowSteps = 0;
        s_nAmountSteps = 0;
        s_bEscStart = UI::ui::GetUIFlag(UI_ESCMENU);
        if (pIntent->eDevice == Pad::kDevicePad) {
            if (IsSpendingBox()) {
                Pad::ReleasePointer();  // a button held since before is no answer
            }
            if (bTabChanged) {
                PanelList tList;
                ListPanels(&tList);
                float fX, fY;
                Pad::GetPointer(&fX, &fY);
                const int iAt = Pad::NearestSnap(tList.aItems, tList.nItems, fX, fY);
                if (iAt >= 0) {
                    PointAt(tList, iAt);
                }
            } else {
                PlacePointer(s_bInBox && !bInBox);
            }
        }
    }
    if ((bStash || UI::QuickMove::IsOffered()) && nNowMs < s_tGuard.nHoldUntilMs) {
        pIntent->nPressed &= ~Pad::CommandBit(Pad::kCmdMenuShift);
        pIntent->nSecondPressed &= ~(Pad::CommandBit(Pad::kCmdMenuShift) | Pad::CommandBit(Pad::kCmdMenuUse));
    }
    s_bInBox = bInBox;
    s_bStashShown = bStash;
    s_nStashKey = nStashKey;
    if (!bInBox) {
        s_tPlace.nOpen = OpenScreens();
        Pad::GetPointer(&s_tPlace.fX, &s_tPlace.fY);
    }
}

void StepPanels(const Pad::Intent& tIntent, uint64_t nNowMs) {
    StepPendingDrop(tIntent.eDevice == Pad::kDevicePad, nNowMs);
    if (UI::ui::GetUIFlag(UI_ESCMENU) && tIntent.eDevice == Pad::kDevicePad) {
        StepEscMenu(tIntent, nNowMs);
        return;
    }
    if (IsGoldBoxOpen()) {
        StepGoldBox(tIntent, nNowMs);
        return;
    }
    if (s_tMercenary.eNext == kMercenaryNone && !UI::ui::GetUIFlag(UI_MERCINV)) {
        s_tMercenary.bBack = false;  // closed some other way
    }
    PanelList tList;
    ListPanels(&tList);
    Pad::Intent tStep = tIntent;
    const bool bDropping = s_tDrop.nItem != -1;
    const bool bBusy = IsHandBusy(nNowMs) || bDropping || UI::QuickMove::IsUnderWay();
    if (bDropping) {  // nothing else is done with the item, nor the panel closed by B
        tStep.nPressed &= ~(Pad::CommandBit(Pad::kCmdMenuSelect) | Pad::CommandBit(Pad::kCmdMenuUse) | Pad::CommandBit(Pad::kCmdMenuBack));
    }
    if (bBusy && Pad::IsPressed(tStep, Pad::kCmdMenuBack) && !IsTextOnTop()) {
        tStep.nPressed &= ~Pad::CommandBit(Pad::kCmdMenuBack);
        PlayCannot();
    }
    Pad::MenuView tView = {};
    tView.szName = "panel";
    tView.eDpad = Pad::kDpadSnap;
    tView.pItems = tList.aItems;
    tView.nItems = tList.nItems;
    tView.nCurrentTab = IsTextOnTop() || bBusy ? -1 : UI::Inv::PadGetShopTab();
    ScrollRows(&tStep, tList);
    StepPages(&tStep, tList, bBusy, &tView, nNowMs);

    // The pointer moves first: a click counts by the point it lands on.
    constexpr uint64_t kPresses = Pad::CommandBit(Pad::kCmdMenuSelect) | Pad::CommandBit(Pad::kCmdMenuUse) | Pad::CommandBit(Pad::kCmdMenuBack) |
                                  Pad::CommandBit(Pad::kCmdMenuClose);
    const bool bStashPad = UI::StashTabs::IsShown() && tIntent.eDevice == Pad::kDevicePad && !IsTextOnTop();
    const bool bQuickPad = UI::QuickMove::IsOffered() && tIntent.eDevice == Pad::kDevicePad && !IsTextOnTop();
    const bool bMovePressed = (bStashPad || bQuickPad) && Pad::IsPressed(tStep, Pad::kCmdMenuShift);
    if (bStashPad || bQuickPad) {
        tStep.nPressed &= ~Pad::CommandBit(Pad::kCmdMenuShift);
        Pad::SetKey(Pad::kKeyShift, false);
    }
    Pad::Intent tPress = tStep;
    tStep.nPressed &= ~kPresses;
    Pad::StepMenu(tStep, tView, nNowMs);
    tPress.nPressed &= kPresses;
    tPress.nReleased = 0;
    tPress.nCancelled = 0;
    tPress.fMoveX = 0.0f;
    tPress.fMoveY = 0.0f;
    if (bQuickPad && bMovePressed && !bBusy) {
        float fX, fY;
        Pad::GetPointer(&fX, &fY);
        UI::QuickMove::MoveAt(static_cast<int>(fX), static_cast<int>(fY));
    }
    if (bStashPad && !bBusy) {
        uint16_t nStack = 0;
        if (bMovePressed) {
            float fX, fY;
            Pad::GetPointer(&fX, &fY);
            if (!UI::StashTabs::MoveAt(static_cast<int>(fX), static_cast<int>(fY)) && StashStackAtPointer(&nStack)) {
                UI::StashTabs::TakeFrom(nStack, 1, StashWire::kToBag);
            }
        }
        if (Pad::IsSecondPressed(tStep, Pad::kCmdMenuShift) && StashStackAtPointer(&nStack)) {
            UI::StashTabs::TakeFrom(nStack, 3, StashWire::kToBag);
        }
        if (Pad::IsSecondPressed(tStep, Pad::kCmdMenuUse) && StashStackAtPointer(&nStack)) {
            UI::StashTabs::TakeFrom(nStack, 3, StashWire::kToCube);
        }
        if (Pad::IsPressed(tPress, Pad::kCmdMenuUse) && StashStackAtPointer(&nStack)) {
            tPress.nPressed &= ~Pad::CommandBit(Pad::kCmdMenuUse);
            UI::StashTabs::TakeFrom(nStack, 1, StashWire::kToCube);
        }
    }
    if (tIntent.eDevice != Pad::kDeviceMouse) {
        CheckClicks(&tPress, tList, bBusy);
        CheckSocket(&tPress, tIntent, tList, nNowMs);
        StepMercenary(&tPress, bBusy);
    }
    if (tList.nItems && !IsTextOnTop()) {
        StepLift(tPress, tList, HandItem() != nullptr, nNowMs);
        NoteSent(tPress, tList, nNowMs);
    }
    if (Pad::IsPressed(tPress, Pad::kCmdMenuSelect) && !IsTextOnTop()) {
        tPress.nPressed &= ~Pad::CommandBit(Pad::kCmdMenuBack);  // what A lifts in this step is not on its way yet
    }
    const bool bWaits = IsClickWaiting(tPress, tList, nNowMs);
    if (tPress.nPressed) {
        Pad::StepMenu(tPress, tView, nNowMs);
    }
    if (!bWaits && tIntent.eDevice == Pad::kDevicePad && Pad::IsPressed(tIntent, Pad::kCmdMenuSellDrop) && !(tIntent.nPressed & kPresses) &&
        !UI::StashTabs::IsShown()) {
        StepSellDrop(tList, nNowMs);
    }
    if (!bWaits && tIntent.eDevice == Pad::kDevicePad && Pad::IsPressed(tIntent, Pad::kCmdMenuSecond) &&
        !(tIntent.nPressed & (kPresses | Pad::CommandBit(Pad::kCmdMenuSellDrop)))) {
        StepMercenaryKey(nNowMs);
    }
}

int ListPanelItems(Pad::SnapItem* pItems, int nMax) {
    PanelList tList;
    ListPanels(&tList);
    const int nItems = tList.nItems < nMax ? tList.nItems : nMax;
    for (int i = 0; i < nItems; i++) {
        pItems[i] = tList.aItems[i];
    }
    return nItems;
}

}  // namespace D2Client::Input

#endif  // !defined(_WIN32) && D2_BACKEND_POSIX
