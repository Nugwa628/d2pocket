// The button hints in a game: what the pad's buttons do now, beside what the game draws.
#include "Source/D2Client/Input/PadGame.h"

#if !defined(_WIN32) && D2_BACKEND_POSIX

#include <string.h>

#include "Source/D2Client/D2Client.globals.h"
#include "Source/D2Client/Engine/Cursor.h"
#include "Source/D2Client/UI/Dialog.h"
#include "Source/D2Client/UI/Inv.h"
#include "Source/D2Client/UI/Path.h"
#include "Source/D2Client/UI/SpellSel.h"
#include "Source/D2Client/UI/ui.h"
#include "Source/D2Common/D2Common.globals.h"
#include "Source/D2Common/Skills/Skills.h"
#include "Source/D2Lang/D2Lang.h"

namespace D2Client::Input {

namespace {

// A column at the left edge, above the life globe, built from the bottom up. The centres leave room for a layer's button (LT) before the label.
constexpr int kColumnX = 56;
constexpr int kColumnAboveBottom = 112;
constexpr int kRowHeight = 24;
// A row: over a panel, on the plain strip above its 320 by 480 pixels, else in the middle above the control panel. The room for a label, a letter
// and what is between two hints.
constexpr int kRowAbovePanel = 11;
constexpr int kRowAboveBottom = 78;
constexpr int kLabelWidth = 30;
constexpr int kMenuLabelWidth = 54;  // a word in a frame
constexpr int kLetterWidth = 7;
constexpr int kRowGap = 18;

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

// The world: what A and the skill buttons do. An empty slot gets no hint: its button opens the skill list, which shows what to do.
void ListWorldHints(HintList* pList) {
    int nY = UI::Inv::ScreenSizeY - kColumnAboveBottom;
    if (Pad::Hint* pHint = AddHint(pList, Pad::kCmdItemLabels, kColumnX, nY)) {
        SetText(pHint, "Item names");
        nY -= kRowHeight;
    }
    for (int i = 5; i >= 0; i--) {
        UI::SpellSel::PadSkillSlot tSlot;
        char szName[128] = "Interact";
        // Slot 1 is A's, which interacts first.
        if (!(UI::SpellSel::PadGetSkillSlot(i, &tSlot) && SkillName(tSlot.nSkillId, szName, sizeof(szName))) && i > 0) {
            continue;
        }
        const Pad::Command eCommand = i ? static_cast<Pad::Command>(Pad::kCmdSkill1 + i) : Pad::kCmdInteract;
        if (Pad::Hint* pHint = AddHint(pList, eCommand, kColumnX, nY)) {
            SetText(pHint, szName);
            nY -= kRowHeight;
        }
    }
}

struct RowHint {
    Pad::Command eCommand;
    const char* szText;
};

int LabelRoom(const RowHint& tHint) {
    return tHint.eCommand == Pad::kCmdMenuClose ? kMenuLabelWidth : kLabelWidth;
}

int RowWidth(const RowHint& tHint) {
    return LabelRoom(tHint) + kLetterWidth * (int)strlen(tHint.szText);
}

void ListRow(HintList* pList, const RowHint* pRow, int nRow) {
    int nWidth = kRowGap * (nRow - 1);
    for (int i = 0; i < nRow; i++) {
        nWidth += RowWidth(pRow[i]);
    }
    int nX = (UI::ui::ScreenSizeX - nWidth) / 2, nY = UI::Inv::ScreenSizeY - kRowAboveBottom;
    if (const uint32_t nBorder = UI::Path::DrawGetTypeOfBorder()) {  // 1: a panel on the right, 2: on the left, 3: on both
        nX += nBorder & 1 ? 160 : -160;
        nY = UI::Inv::ScreenSizeY + UI::Inv::gnPanelOffsetY - 480 - kRowAbovePanel;
        nY = nY < kRowAbovePanel ? kRowAbovePanel : nY;
    }
    for (int i = 0; i < nRow; i++) {
        if (Pad::Hint* pHint = AddHint(pList, pRow[i].eCommand, nX + LabelRoom(pRow[i]) / 2, nY)) {
            SetText(pHint, pRow[i].szText);
        }
        nX += RowWidth(pRow[i]) + kRowGap;
    }
}

// Panels, boxes and the Esc menu.
void ListMenuHints(HintList* pList) {
    static constexpr RowHint kPlain[] = {{Pad::kCmdMenuSelect, "Select"}, {Pad::kCmdMenuBack, "Back"}};
    static constexpr RowHint kItems[] = {{Pad::kCmdMenuSelect, "Pick up"}, {Pad::kCmdMenuUse, "Use"}, {Pad::kCmdMenuBack, "Close"}};
    static constexpr RowHint kHeld[] = {{Pad::kCmdMenuSelect, "Place"}, {Pad::kCmdMenuClose, "Close"}};  // B closes nothing now
    const bool bItems = !UI::ui::GetUIFlag(UI_NPCSHOP) && !UI::ui::GetUIFlag(UI_ESCMENU) && !UI::Dialog::GetDialogCounter() &&
                        (UI::ui::GetUIFlag(UI_INVENTORY) || UI::ui::GetUIFlag(UI_STASH) || UI::ui::GetUIFlag(UI_CUBE));
    if (!bItems) {
        ListRow(pList, kPlain, 2);
    } else if (Cursor::GetCursorItem()) {
        ListRow(pList, kHeld, 2);
    } else {
        ListRow(pList, kItems, 3);
    }
}

}  // namespace

int ListGameHints(Pad::Hint* pHints, int nMax) {
    HintList tList = {pHints, nMax, 0};
    if (GetContext() == Pad::kContextGame) {
        ListWorldHints(&tList);
    } else if (!Pad::IsRemapScreenOpen()) {
        ListMenuHints(&tList);
    }
    return tList.nCount;
}

void StepHints(bool bPlaying) {
    Pad::Hint aHints[Pad::kMaxHints];
    Pad::SetHints(aHints, bPlaying ? ListGameHints(aHints, Pad::kMaxHints) : 0);
}

}  // namespace D2Client::Input

#endif  // !defined(_WIN32) && D2_BACKEND_POSIX
