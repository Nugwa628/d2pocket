// The panels without items under the pad: character sheet, skills, quests, waypoint, text and the like.
#include "Source/D2Client/Input/PanelPages.h"

#if !defined(_WIN32) && D2_BACKEND_POSIX

#include "Source/D2Client/Input/PadGame.h"
#include "Source/D2Client/Input/PagePlaces.h"
#include "Source/D2Client/Input/PanelTravel.h"
#include "Source/D2Client/D2Client.globals.h"
#include "Source/D2Client/UI/Inv.data.h"
#include "Source/D2Client/UI/Inv.h"
#include "Source/D2Client/UI/QuestLog.h"
#include "Source/D2Client/UI/Text.h"
#include "Source/D2Client/UI/npcmenu.h"
#include "Source/D2Client/UI/ui.h"
#include "Source/D2Client/Unit/Player.h"
#include "Source/D2Client/Unit/UnitSnd.h"
#include "Source/D2Common/D2UnitStrc.h"
#include "Source/D2Common/Stats/StatsEx.h"
#include "Source/D2Headers/d2_enums.h"

namespace D2Client::Input {

namespace {

constexpr uint16_t kSoundCannot = 0x13;  // as PanelSnap.cpp plays it
constexpr uint64_t kClicks = Pad::CommandBit(Pad::kCmdMenuSelect) | Pad::CommandBit(Pad::kCmdMenuUse);
constexpr uint64_t kDirections = Pad::CommandBit(Pad::kCmdMenuUp) | Pad::CommandBit(Pad::kCmdMenuDown) | Pad::CommandBit(Pad::kCmdMenuLeft) |
                                 Pad::CommandBit(Pad::kCmdMenuRight);
constexpr uint64_t kShoulders = Pad::CommandBit(Pad::kCmdMenuPrevTab) | Pad::CommandBit(Pad::kCmdMenuNextTab);

constexpr uint64_t kListDrawnMs = 100;  // the skill list's icons are where its last draw put them: some frames after it opened

uint64_t s_nPressScreen;  // ScreenKey() where the click held now began
uint64_t s_nListMs;       // when the skill list opened, 0 while it is closed
bool s_bListPlaced;       // the pointer was put on its first skill, or the player moved it

bool IsOpen(eD2UIvars eScreen) {
    return UI::ui::GetUIFlag(eScreen) != 0;
}

// ---- the places ----

// It opens on the name, where a click does nothing: a point spent cannot be taken back.
void AddStatScreen(PanelList* pList) {
    const int nPlaces = UI::ui::PadListStatScreen(pList->aItems + pList->nItems, Pad::kMaxSnapItems - pList->nItems);
    if (nPlaces == 0) {
        return;
    }
    pList->nItems += nPlaces;
    if (pList->iFirst < 0) {
        pList->iFirst = pList->nItems;
    }
    const int nLeft = UI::Inv::gnPanelOffsetX, nTop = UI::Inv::ScreenSizeY + UI::Inv::gnPanelOffsetY - 0x1e0;
    Add(pList, {nLeft + 0xd, nTop + 0xa, nLeft + 0xb4, nTop + 0x1e}, Pad::kSnapOther, -1);
}

// It opens on its open tab, never on a skill.
void AddSkillTree(PanelList* pList) {
    const int iStart = pList->nItems;
    pList->nItems += UI::SpellSel::PadListSkillTree(pList->aItems + iStart, Pad::kMaxSnapItems - iStart);
    for (int i = iStart; i < pList->nItems && pList->iFirst < 0; i++) {
        if (pList->aItems[i].eGroup == Pad::kSnapTab && pList->aItems[i].nId == UI::SpellSel::PadGetSkillTreeTab()) {
            pList->iFirst = i;
        }
    }
}

void AddSkillList(PanelList* pList) {
    pList->nItems += UI::SpellSel::PadListSkillList(pList->aItems + pList->nItems, Pad::kMaxSnapItems - pList->nItems);
}

// The skill list starts on its first skill, once that is drawn.
void StepSkillList(const Pad::Intent& tIntent, uint64_t nNowMs) {
    if (!IsOpen(UI_SKILLSELECT)) {
        s_nListMs = 0;
        s_bListPlaced = false;
        return;
    }
    s_nListMs = s_nListMs ? s_nListMs : nNowMs;
    s_bListPlaced = s_bListPlaced || (tIntent.nPressed & kDirections) || tIntent.fMoveX != 0.0f || tIntent.fMoveY != 0.0f;
    if (s_bListPlaced || nNowMs - s_nListMs < kListDrawnMs || tIntent.eDevice != Pad::kDevicePad) {
        return;
    }
    Pad::SnapItem tFirst;
    if (UI::SpellSel::PadListSkillList(&tFirst, 1) == 1) {
        s_bListPlaced = true;
        PointAt(tFirst.rc);
    }
}

// ---- a click that spends ----

// A point goes where the button is let go, so a click counts only where it began: the pointer stays while it is held, and one that began on another
// screen is taken away. Shift, which spends every stat point at once, is not for the pad's button here.
void HoldClick(Pad::Intent* pIntent) {
    const uint64_t nScreen = ScreenKey();
    const uint64_t nHeld = (pIntent->nDown | pIntent->nPressed) & kClicks;
    if (pIntent->nPressed & kClicks) {
        s_nPressScreen = nScreen;
    } else if (((nHeld | pIntent->nReleased) & kClicks) && s_nPressScreen != nScreen) {
        s_nPressScreen = nScreen;
        Pad::ReleasePointer();
    }
    float fX, fY;
    Pad::GetPointer(&fX, &fY);
    const bool bLeft = fX < static_cast<float>(UI::ui::ScreenSizeX) * 0.5f;
    const bool bStats = bLeft && IsOpen(UI_STATSCREEN);
    if (nHeld && (bStats || (!bLeft && IsOpen(UI_SKILLTREE)))) {
        pIntent->nPressed &= ~kDirections;
        pIntent->fMoveX = 0.0f;
        pIntent->fMoveY = 0.0f;
    }
    if (bStats && pIntent->eDevice == Pad::kDevicePad) {
        pIntent->nPressed &= ~Pad::CommandBit(Pad::kCmdMenuShift);
        Pad::SetKey(Pad::kKeyShift, false);
    }
}

// ---- LB and RB ----

constexpr eD2UIvars kRing[] = {UI_STATSCREEN, UI_INVENTORY, UI_SKILLTREE, UI_QUESTSCREEN};
constexpr int kRingPanels = 4;

// Where the pointer is, when a panel is open on both sides.
int CurrentInRing() {
    float fX, fY;
    Pad::GetPointer(&fX, &fY);
    const bool bLeft = fX < static_cast<float>(UI::ui::ScreenSizeX) * 0.5f;
    int iCurrent = -1;
    for (int i = 0; i < kRingPanels; i++) {
        const bool bOnLeft = kRing[i] == UI_STATSCREEN || kRing[i] == UI_QUESTSCREEN;
        if (IsOpen(kRing[i]) && (iCurrent < 0 || bOnLeft == bLeft)) {
            iCurrent = i;
        }
    }
    return iCurrent;
}

void SetRingPanel(eD2UIvars eScreen, bool bOpen) {
    if (IsOpen(eScreen) == bOpen) {
        return;
    }
    if (eScreen == UI_QUESTSCREEN) {
        UI::QuestLog::ToggleQuestScreen(0);
    } else {
        UI::ui::SetUIFlag(eScreen, bOpen ? UI_SET : UI_RESET, 0);
    }
}

// The new one opens before the old ones close: the quest log refuses to for a moment after it was closed, and then nothing changes.
void StepRing(int nStep) {
    const int iCurrent = CurrentInRing();
    if (iCurrent < 0) {
        return;
    }
    const int iNext = (iCurrent + nStep + kRingPanels) % kRingPanels;
    SetRingPanel(kRing[iNext], true);
    for (int i = 0; i < kRingPanels && IsOpen(kRing[iNext]); i++) {
        if (i != iNext) {
            SetRingPanel(kRing[i], false);
        }
    }
}

// The open tab of the panel LB and RB walk, -1 for none.
int OpenTab() {
    const int iCurrent = CurrentInRing();
    return iCurrent >= 0 && kRing[iCurrent] == UI_SKILLTREE ? UI::SpellSel::PadGetSkillTreeTab() : -1;
}

bool HasTabBeyond(const PanelList& tList, int nTab, int nStep) {
    for (int i = 0; i < tList.nItems; i++) {
        if (tList.aItems[i].eGroup == Pad::kSnapTab && (nStep > 0 ? tList.aItems[i].nId > nTab : tList.aItems[i].nId < nTab)) {
            return true;
        }
    }
    return false;
}

// With one of these open the panels belong together, and LB and RB only walk its tabs.
bool IsRingLocked() {
    static const eD2UIvars kLocks[] = {UI_NPCMENU, UI_NPCSHOP, UI_ANVIL, UI_WAYPOINT, UI_MPTRADE, UI_STASH, UI_CUBE, UI_HIREABLES, UI_MERCINV};
    for (const eD2UIvars eScreen : kLocks) {
        if (IsOpen(eScreen)) {
            return true;
        }
    }
    return false;
}

void StepShoulders(Pad::Intent* pIntent, const PanelList& tList, bool bHandBusy, Pad::MenuView* pView) {
    if (!(pIntent->nPressed & kShoulders)) {
        return;
    }
    if (bHandBusy) {
        pIntent->nPressed &= ~kShoulders;
        UNIT::UnitSnd::PlayPlayerSound(UNIT::Player::GetPlayerUnitUI(), kSoundCannot);
        return;
    }
    if (pView->nCurrentTab != -1 || UI::Text::IsScrollingTextActive() || UI::npcmenu::IsAnyNpcDialogOpen()) {
        return;
    }
    const int nStep = Pad::IsPressed(*pIntent, Pad::kCmdMenuNextTab) ? 1 : -1;
    const int iCurrent = CurrentInRing();
    if ((IsOpen(UI_WAYPOINT) || (iCurrent >= 0 && kRing[iCurrent] == UI_QUESTSCREEN)) && StepTravelTab(nStep)) {
        return;
    }
    const int nTab = OpenTab();
    if (nTab != -1 && (IsRingLocked() || HasTabBeyond(tList, nTab, nStep))) {
        pView->nCurrentTab = nTab;
    } else if (!IsRingLocked()) {
        StepRing(nStep);
    }
}

}  // namespace

void AddPages(PanelList* pList) {
    AddStatScreen(pList);
    AddSkillTree(pList);
    AddSkillList(pList);
    AddTravel(pList);
}

void StepPages(Pad::Intent* pIntent, const PanelList& tList, bool bHandBusy, Pad::MenuView* pView, uint64_t nNowMs) {
    StepSkillList(*pIntent, nNowMs);
    HoldClick(pIntent);
    StepShoulders(pIntent, tList, bHandBusy, pView);
}

void LeavePages() {
    s_nPressScreen = 0;
    s_nListMs = 0;
    s_bListPlaced = false;
}

uint64_t PageKey(bool bTabs) {
    D2UnitStrc* pPlayer = UNIT::Player::GetPlayerUnitUI();
    const auto HasPoints = [pPlayer](eD2UIvars eScreen, eD2UnitStat eStat) {
        return static_cast<uint64_t>(IsOpen(eScreen) && pPlayer && D2Common::Stats::StatsEx::GetUnitStat(pPlayer, eStat, 0) > 0);
    };
    // The first new stat point puts the + buttons under the pointer; without skill points a click takes the skill for the right button instead.
    const uint64_t nPoints = HasPoints(UI_STATSCREEN, UNITSTAT_statpts) << 1 | HasPoints(UI_SKILLTREE, UNITSTAT_newskills);
    return bTabs ? TravelKey() << 8 | static_cast<uint64_t>(UI::SpellSel::PadGetSkillTreeTab() + 1) << 2 | nPoints : nPoints;
}

}  // namespace D2Client::Input

#endif  // !defined(_WIN32) && D2_BACKEND_POSIX
