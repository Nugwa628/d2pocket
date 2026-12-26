// The button hints in a game: what the pad's buttons do now, beside what the game draws.
#include "Source/D2Client/Input/PadGame.h"

#if !defined(_WIN32) && D2_BACKEND_POSIX

#include <string.h>

#include "Source/D2Client/D2Client.globals.h"
#include "Source/D2Client/Engine/Cursor.h"
#include "Source/D2Client/Input/PagePlaces.h"
#include "Source/D2Client/UI/Dialog.h"
#include "Source/D2Client/UI/Inv.h"
#include "Source/D2Client/UI/Path.h"
#include "Source/D2Client/UI/QuickMove.h"
#include "Source/D2Client/UI/SpellSel.h"
#include "Source/D2Client/UI/StashCube.h"
#include "Source/D2Client/UI/StashTabs.h"
#include "Source/D2Client/UI/Text.h"
#include "Source/D2Client/UI/WifiBoxes.h"
#include "Source/D2Client/UI/ui.h"
#include "Source/D2Common/D2Common.globals.h"
#include "Source/D2Common/Skills/Skills.h"
#include "Source/D2Lang/D2Lang.h"
#include "Source/StormMac/Win32Posix/Win32PosixControls.h"

namespace D2Client::Input {

namespace {

// A column at the left edge, above the life globe, built from the bottom up. The centres leave room for a layer's button (LT) before the label.
constexpr int kColumnX = 56;
constexpr int kColumnAboveBottom = 112;
constexpr int kColumnAboveButtons = 164;  // at 640x480 the New Stats button stands above the globe
constexpr int kRowHeight = 24;
// A row: over a panel, on the plain strip above its 320 by 480 pixels, else in the middle above the control panel. The room for a label, a letter
// and what is between two hints.
constexpr int kRowAbovePanel = 11;
constexpr int kRowUnderPanels = 53;  // above the bottom: between the panels' buttons and the belt
constexpr float kUnderPanelsSize = 0.8f;  // the longest row then fits between the globes
constexpr int kRowAboveBottom = 78;
constexpr int kRowAboveChat = 0x67 + 11;  // the text box is 0x67 high there
constexpr int kLabelWidth = 30;
constexpr int kMenuLabelWidth = 54;  // a word in a frame
constexpr int kBarLabelWidth = 36;   // LB, RB and RT
constexpr int kLetterWidth = 7;
constexpr int kMercenaryMore = 12;
constexpr int kRowGap = 18;
constexpr int kLongRowGap = 10;  // in a row with LB and RB, which is as wide as the strip

// The hints under way.
struct HintList {
    Pad::Hint* pHints;
    int nMax;
    int nCount;
};

Pad::Hint* AddHint(HintList* pList, Pad::Command eCommand, int nX, int nY) {
    if (pList->nCount == pList->nMax) {
        return nullptr;
    }
    Pad::Hint* pHint = &pList->pHints[pList->nCount++];
    *pHint = {eCommand, nX, nY, ""};
    return pHint;
}

// Cuts at a whole UTF-8 character.
void SetText(Pad::Hint* pHint, const char* szText) {
    const size_t nRoom = sizeof(pHint->szText) - 1;
    size_t nLength = strlen(szText);
    if (nLength > nRoom) {
        nLength = nRoom;
        while (nLength > 0 && (szText[nLength] & 0xC0) == 0x80) {
            nLength--;
        }
    }
    memcpy(pHint->szText, szText, nLength);
    pHint->szText[nLength] = '\0';
}

// The skill's name in the game's language; false for a skill without one.
bool SkillName(int nSkillId, char* szName, int nSize) {
    const auto* pTables = D2Common::ITEMS::Items::sgptDataTable;
    if (nSkillId < 0 || nSkillId >= pTables->nTxtSkillsCount) {
        return false;
    }
    const int nDesc = (int)pTables->pTxtSkills[nSkillId].skilldesc;
    if (nDesc < 0 || nDesc >= pTables->nTxtSkillDescSize) {
        return false;
    }
    const uint16_t* wszName = D2Lang::StrTable::strtable::GetLocaleString(pTables->pTxtSkillDesc[nDesc].strName);
    return wszName && *wszName && WideCharToMultiByte(CP_UTF8, 0, (LPCWCH)wszName, -1, szName, nSize, nullptr, nullptr) > 0;
}

// The world: what A and the skill buttons do. A button without anything to do gets no hint, nor one whose empty slot opens the skill list.
void ListWorldHints(HintList* pList) {
    int nY = UI::Inv::ScreenSizeY - (UI::Inv::ScreenSizeY < 600 ? kColumnAboveButtons : kColumnAboveBottom);
    if (Pad::Hint* pHint = AddHint(pList, Pad::kCmdItemLabels, kColumnX, nY)) {
        SetText(pHint, Pad::AreAllLabelsShown() ? "All items" : "Item names");
        nY -= kRowHeight;
    }
    if (IsDropOffered()) {  // with an item in the hand no button uses a skill
        if (Pad::Hint* pHint = AddHint(pList, Pad::kCmdInteract, kColumnX, nY)) {
            SetText(pHint, "Hold: drop item");
        }
        return;
    }
    for (int i = 5; i > 0; i--) {
        const Pad::Command eCommand = static_cast<Pad::Command>(Pad::kCmdSkill1 + i);
        char szName[128];
        if (!SkillName(PadButtonSkill(eCommand), szName, sizeof(szName))) {
            continue;
        }
        if (Pad::Hint* pHint = AddHint(pList, eCommand, kColumnX, nY)) {
            SetText(pHint, szName);
            nY -= kRowHeight;
        }
    }
    const char* szInteract = InteractWord();
    if (Pad::Hint* pHint = szInteract ? AddHint(pList, Pad::kCmdInteract, kColumnX, nY) : nullptr) {
        SetText(pHint, szInteract);
    }
}

struct RowHint {
    Pad::Command eCommand;
    const char* szText;
    Pad::Command eBefore = Pad::kNoCommand;
    int nMore = 0;  // room for a word wider than its letters count
};

int CommandRoom(Pad::Command eCommand) {
    const bool bBar = eCommand == Pad::kCmdMenuPrevTab || eCommand == Pad::kCmdMenuNextTab ||
                      eCommand == Pad::kCmdMenuSellDrop || eCommand == Pad::kCmdMenuSecond;
    return eCommand == Pad::kCmdMenuClose ? kMenuLabelWidth : bBar ? kBarLabelWidth : kLabelWidth;
}

int LabelRoom(const RowHint& tHint) {
    return CommandRoom(tHint.eCommand) + (tHint.eBefore < Pad::kCommandCount ? CommandRoom(tHint.eBefore) : 0);
}

int RowWidth(const RowHint& tHint) {
    return LabelRoom(tHint) + kLetterWidth * (int)strlen(tHint.szText) + tHint.nMore;
}

// A Wi-Fi box covers the panels that are still open behind it.
bool IsBoxOverPanels() {
#if D2_WIFI_PLAY
    return UI::WifiBoxes::IsOpen();
#else
    return false;
#endif
}

// At 640x480 there is no room above the panels, and the stash fills them: the only strip without a text or an item is under them.
bool IsRowUnderPanels() {
    return !IsBoxOverPanels() && UI::StashTabs::IsShown() && UI::Inv::ScreenSizeY + UI::Inv::gnPanelOffsetY - 480 < kRowAbovePanel;
}

void ListRow(HintList* pList, const RowHint* pRow, int nRow) {
    const bool bStash = UI::StashTabs::IsShown();
    int nGap = !bStash && pRow[nRow - 1].eCommand == Pad::kCmdMenuNextTab ? kLongRowGap : kRowGap;
    const bool bUnder = IsRowUnderPanels();
    const float fSize = bUnder ? kUnderPanelsSize : 1.0f;
    const int nScreenX = static_cast<int>(static_cast<float>(UI::ui::ScreenSizeX) / fSize);  // the row is laid out at full size
    const auto Measure = [&](int nTryGap) {
        int nW = 0;
        for (int i = 0; i < nRow; i++) {
            nW += RowWidth(pRow[i]) + (i + 1 == nRow ? 0 : *pRow[i].szText ? nTryGap : 0);
        }
        return nW;
    };
    int nWidth = Measure(nGap);
    const int nRoom = bUnder ? nScreenX * 7 / 10 : nScreenX - 16;  // under the panels: from globe to globe
    while (bStash && nWidth > nRoom && nGap > 6) {
        nGap -= 2;
        nWidth = Measure(nGap);
    }
    int nX = (nScreenX - nWidth) / 2, nY = UI::Inv::ScreenSizeY - kRowAboveBottom;
    if (const uint32_t nBorder = IsBoxOverPanels() ? 0 : UI::Path::DrawGetTypeOfBorder()) {  // 1: a panel on the right, 2: on the left, 3: on both
        if (nBorder != 3 || !UI::StashTabs::IsShown()) {
            nX += nBorder & 1 ? 160 : -160;
            nX = nX + nWidth > nScreenX - 16 ? nScreenX - 16 - nWidth : nX;
        }
        nY = UI::Inv::ScreenSizeY + UI::Inv::gnPanelOffsetY - 480 - kRowAbovePanel;
        nY = nY < kRowAbovePanel ? kRowAbovePanel : nY;
        if (nBorder == 3 && bUnder) {
            nY = UI::Inv::ScreenSizeY - kRowUnderPanels;
        }
    } else if (UI::ui::GetUIFlag(UI_CHATBOX)) {
        nY = UI::Inv::ScreenSizeY - kRowAboveChat;
    }
    for (int i = 0; i < nRow; i++) {
        const int nBefore = pRow[i].eBefore < Pad::kCommandCount ? CommandRoom(pRow[i].eBefore) : 0;
        const int nCentre = nX + nBefore + CommandRoom(pRow[i].eCommand) / 2;
        if (Pad::Hint* pHint = AddHint(pList, pRow[i].eCommand, static_cast<int>(static_cast<float>(nCentre) * fSize + 0.5f), nY)) {
            pHint->eBefore = pRow[i].eBefore;
            SetText(pHint, pRow[i].szText);
        }
        nX += RowWidth(pRow[i]) + (*pRow[i].szText ? nGap : 0);
    }
}

bool HasCommandBound(Pad::Command eCommand) {
    const auto& a = Pad::GetSettings().aaBindings[eCommand];
    return a[0].eButton != Pad::kPadNone || a[1].eButton != Pad::kPadNone;
}

void ListStashHints(HintList* pList) {
    using namespace UI::StashTabs;
    RowHint aRow[10];
    int nRow = 0;
    const bool bSecond = HasCommandBound(Pad::kCmdMenuSecond);
    const bool bSharedPages = CurrentTab() == StashWire::kTabShared && ClosedReason() == StashWire::kTextNone;
    Target tTarget;
    uint16_t nStack = 0;
    const bool bTarget = StashTargetAtPointer(&tTarget), bStack = StashStackAtPointer(&nStack);
    const bool bHolds = Cursor::GetCursorItem() != nullptr;
    const bool bCube = UI::StashCube::HasCube();
    bool bPages = bSharedPages && bSecond;
    if (bHolds) {
        aRow[nRow++] = {Pad::kCmdMenuSelect, "Place"};
    } else if (bStack) {
        bPages = false;
        if (CountOf(nStack)) {
            aRow[nRow++] = {Pad::kCmdMenuSelect, tTarget.eKind == kTargetStack ? "Take" : "Select"};
            aRow[nRow++] = {Pad::kCmdMenuShift, "Bag"};
            if (bSecond) {
                aRow[nRow++] = {Pad::kCmdMenuShift, "3 bag", Pad::kCmdMenuSecond};
            }
            if (bCube) {
                aRow[nRow++] = {Pad::kCmdMenuUse, "Cube"};
            }
            if (bCube && bSecond) {
                aRow[nRow++] = {Pad::kCmdMenuUse, "3 cube", Pad::kCmdMenuSecond};
            }
        }
    } else if (bTarget && tTarget.eKind != kTargetGrid && tTarget.eKind != kTargetCubeGrid) {
        aRow[nRow++] = {Pad::kCmdMenuSelect, "Select"};
    } else {
        aRow[nRow++] = {Pad::kCmdMenuSelect, "Pick up"};
        aRow[nRow++] = {Pad::kCmdMenuUse, "Use"};
        aRow[nRow++] = {Pad::kCmdMenuShift, "Move"};
    }
    aRow[nRow++] = {Pad::kCmdMenuPrevTab, ""};
    aRow[nRow++] = {Pad::kCmdMenuNextTab, "Tab"};
    if (bPages) {
        aRow[nRow++] = {Pad::kCmdMenuPrevTab, "", Pad::kCmdMenuSecond};
        aRow[nRow++] = {Pad::kCmdMenuNextTab, "Page"};
    }
    aRow[nRow++] = {bHolds ? Pad::kCmdMenuClose : Pad::kCmdMenuBack, "Close"};
    ListRow(pList, aRow, nRow);
}

// The row with what kCmdMenuSecond does for the mercenary before the way out.
void ListMercenaryRow(HintList* pList, const RowHint* pRow, int nRow) {
    const MercenaryKey eKey = HasCommandBound(Pad::kCmdMenuSecond) ? MercenaryKeyOffered() : kMercenaryNone;
    RowHint aRow[8];
    int nOut = 0;
    for (int i = 0; i < nRow; i++) {
        if (eKey != kMercenaryNone && (pRow[i].eCommand == Pad::kCmdMenuBack || pRow[i].eCommand == Pad::kCmdMenuClose)) {
            aRow[nOut++] = {Pad::kCmdMenuSecond, eKey == kMercenaryOpen ? "Mercenary" : "Close mercenary", Pad::kNoCommand, kMercenaryMore};
        }
        aRow[nOut++] = pRow[i];
    }
    ListRow(pList, aRow, nOut);
}

// Panels, boxes and the Esc menu. LB and RB come last: they walk the four panels of the ring and their tabs, and the waypoint's tabs.
void ListMenuHints(HintList* pList) {
    static constexpr RowHint kPlain[] = {{Pad::kCmdMenuSelect, "Select"}, {Pad::kCmdMenuBack, "Back"}, {Pad::kCmdMenuPrevTab, ""},
                                         {Pad::kCmdMenuNextTab, "Page"}};
    static constexpr RowHint kItems[] = {{Pad::kCmdMenuSelect, "Pick up"}, {Pad::kCmdMenuUse, "Use"}, {Pad::kCmdMenuBack, "Close"},
                                         {Pad::kCmdMenuPrevTab, ""}, {Pad::kCmdMenuNextTab, "Page"}};
    static constexpr RowHint kItemsDrop[] = {{Pad::kCmdMenuSelect, "Pick up"}, {Pad::kCmdMenuUse, "Use"}, {Pad::kCmdMenuSellDrop, "Drop"},
                                             {Pad::kCmdMenuBack, "Close"}};  // no room for LB and RB
    static constexpr RowHint kItemsMove[] = {{Pad::kCmdMenuSelect, "Pick up"}, {Pad::kCmdMenuUse, "Use"}, {Pad::kCmdMenuShift, "Move"},
                                             {Pad::kCmdMenuBack, "Close"}};
    static constexpr RowHint kHeld[] = {{Pad::kCmdMenuSelect, "Place"}, {Pad::kCmdMenuClose, "Close"}};  // B, LB and RB do nothing now
    static constexpr RowHint kHeldDrop[] = {{Pad::kCmdMenuSelect, "Place"}, {Pad::kCmdMenuSellDrop, "Drop"}, {Pad::kCmdMenuClose, "Close"}};
    static constexpr RowHint kSell[] = {{Pad::kCmdMenuSelect, "Select"}, {Pad::kCmdMenuSellDrop, "Sell"}, {Pad::kCmdMenuBack, "Back"}};
    static constexpr RowHint kHeldSell[] = {{Pad::kCmdMenuSelect, "Place"}, {Pad::kCmdMenuSellDrop, "Sell"}, {Pad::kCmdMenuClose, "Close"}};
    static constexpr RowHint kSkills[] = {{Pad::kCmdSkill2, ""}, {Pad::kCmdSkill3, ""}, {Pad::kCmdSkill4, "Set skill"},
                                          {Pad::kCmdMenuClose, "Close"}};  // the skill list: B is one of the buttons that take a skill
    static constexpr RowHint kPortrait[] = {{Pad::kCmdMenuSelect, "Mercenary"}, {Pad::kCmdMenuBack, "Close"}};
    static constexpr RowHint kGive[] = {{Pad::kCmdMenuSelect, "Give"}, {Pad::kCmdMenuClose, "Close"}};
    static constexpr RowHint kGiveDrop[] = {{Pad::kCmdMenuSelect, "Give"}, {Pad::kCmdMenuSellDrop, "Drop"}, {Pad::kCmdMenuClose, "Close"}};
    static constexpr RowHint kEsc[] = {{Pad::kCmdMenuSelect, "Select"}, {Pad::kCmdMenuRemap, "Controls"}, {Pad::kCmdMenuBack, "Back"}};
    if (IsBoxOverPanels()) {
        ListRow(pList, kPlain, 2);
        return;
    }
    const auto IsOpen = [](eD2UIvars eScreen) { return UI::ui::GetUIFlag(eScreen) != 0; };
    if (IsOpen(UI_SKILLSELECT)) {
        ListRow(pList, kSkills, 4);
        return;
    }
    if (IsOpen(UI_CHATBOX)) {
        static constexpr RowHint kChat[] = {{Pad::kCmdMenuSelect, "Send"}, {Pad::kCmdMenuBack, "Close"}};
        ListRow(pList, kChat, 2);
        return;
    }
    if (IsOpen(UI_ESCMENU) && !IsOpen(UI_CONFIG)) {
        ListRow(pList, kEsc, 3);
        return;
    }
    const auto& aSellDrop = Pad::GetSettings().aaBindings[Pad::kCmdMenuSellDrop];
    const bool bBound = aSellDrop[0].eButton != Pad::kPadNone || aSellDrop[1].eButton != Pad::kPadNone;
    const SellDrop eSellDrop = bBound ? SellDropOffered() : kSellDropNone;
    const bool bAlone = !IsOpen(UI_NPCSHOP) && !IsOpen(UI_ESCMENU) && !UI::Dialog::GetDialogCounter() && !UI::Text::IsScrollingTextActive();
    bool bGives;
    if (bAlone && IsOnMercenary(&bGives)) {
        const bool bRefuses = Cursor::GetCursorItem() && !bGives;  // then A does nothing: only the way out
        const RowHint* pGive = eSellDrop == kSellDropDrop ? kGiveDrop : kGive;
        const int nGive = eSellDrop == kSellDropDrop ? 3 : 2;
        ListRow(pList, bRefuses ? pGive + 1 : bGives ? pGive : kPortrait, bRefuses ? nGive - 1 : bGives ? nGive : 2);
        return;
    }
    if (bAlone && UI::StashTabs::IsShown()) {
        ListStashHints(pList);
        return;
    }
    const bool bChest = IsOpen(UI_STASH) || IsOpen(UI_CUBE);
    if (bAlone && (bChest || IsOpen(UI_INVENTORY) || (IsOpen(UI_MERCINV) && !IsOpen(UI_SKILLTREE)))) {
        const bool bDrop = eSellDrop == kSellDropDrop;
        if (Cursor::GetCursorItem()) {
            ListMercenaryRow(pList, bDrop ? kHeldDrop : kHeld, bDrop ? 3 : 2);
        } else if (UI::QuickMove::IsOffered()) {
            ListRow(pList, kItemsMove, 4);
        } else {
            ListMercenaryRow(pList, bDrop ? kItemsDrop : kItems, bDrop ? 4 : bChest || IsOpen(UI_MERCINV) ? 3 : 5);
        }
        return;
    }
    if (bAlone && IsOpen(UI_MPTRADE)) {
        static constexpr RowHint kTrade[] = {{Pad::kCmdMenuSelect, "Pick up"}, {Pad::kCmdMenuBack, "Close"}, {Pad::kCmdMenuPrevTab, ""},
                                             {Pad::kCmdMenuNextTab, "Side"}};
        static constexpr RowHint kPlace[] = {{Pad::kCmdMenuSelect, "Place"}, {Pad::kCmdMenuClose, "Close"}, {Pad::kCmdMenuPrevTab, ""},
                                             {Pad::kCmdMenuNextTab, "Side"}};
        static constexpr RowHint kTradeButton[] = {{Pad::kCmdMenuSelect, "Select"}, {Pad::kCmdMenuBack, "Close"}, {Pad::kCmdMenuPrevTab, ""},
                                                   {Pad::kCmdMenuNextTab, "Side"}};
        Pad::SnapItem aPlaces[Pad::kMaxSnapItems];
        const int nPlaces = UI::Trade::PadListTrade(aPlaces, Pad::kMaxSnapItems);
        float fX, fY;
        Pad::GetPointer(&fX, &fY);
        const int iUnder = Pad::SnapItemAt(aPlaces, nPlaces, fX, fY);
        if (iUnder >= 0 && aPlaces[iUnder].eGroup == Pad::kSnapOther) {
            ListRow(pList, kTrade + 1, 3);  // the other's goods only show themselves
            return;
        }
        ListRow(pList, Cursor::GetCursorItem() ? kPlace : iUnder >= 0 ? kTradeButton : kTrade, 4);
        return;
    }
    if (eSellDrop == kSellDropSell) {
        ListRow(pList, Cursor::GetCursorItem() ? kHeldSell : kSell, 3);
        return;
    }
    const bool bPages = bAlone && (IsOpen(UI_STATSCREEN) || IsOpen(UI_SKILLTREE) || IsOpen(UI_QUESTSCREEN) || IsOpen(UI_WAYPOINT) || IsOpen(UI_PARTYSCREEN));
    ListRow(pList, kPlain, bPages ? 4 : 2);
}

}  // namespace

int ListGameHints(Pad::Hint* pHints, int nMax) {
    HintList tList = {pHints, nMax, 0};
    if (GetContext() == Pad::kContextGame) {
        ListWorldHints(&tList);
    } else if (!Pad::IsRemapScreenOpen() && !Pad::IsControlsScreenOpen()) {
        ListMenuHints(&tList);
    }
    return tList.nCount;
}

void StepHints(bool bPlaying) {
    Pad::Hint aHints[Pad::kMaxHints];
    const int nHints = bPlaying ? ListGameHints(aHints, Pad::kMaxHints) : 0;
    const bool bUnder = bPlaying && IsRowUnderPanels();
    Pad::SetHints(aHints, nHints, bUnder || (bPlaying && UI::ui::GetUIFlag(UI_ESCMENU) && !UI::ui::GetUIFlag(UI_CONFIG)), bUnder ? kUnderPanelsSize : 1.0f);
}

}  // namespace D2Client::Input

#endif  // !defined(_WIN32) && D2_BACKEND_POSIX
