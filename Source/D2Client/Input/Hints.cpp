// The button hints in a game: what the pad's buttons do now, beside what the game draws.
#include "Source/D2Client/Input/PadGame.h"

#if !defined(_WIN32) && D2_BACKEND_POSIX

#include <string.h>

#include "Source/D2Client/D2Client.globals.h"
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

}  // namespace

int ListGameHints(Pad::Hint* pHints, int nMax) {
    HintList tList = {pHints, nMax, 0};
    if (GetContext() == Pad::kContextGame) {
        ListWorldHints(&tList);
    }
    return tList.nCount;
}

void StepHints(bool bPlaying) {
    Pad::Hint aHints[Pad::kMaxHints];
    Pad::SetHints(aHints, bPlaying ? ListGameHints(aHints, Pad::kMaxHints) : 0);
}

}  // namespace D2Client::Input

#endif  // !defined(_WIN32) && D2_BACKEND_POSIX
