// The panels without items under the pad: character sheet, skills, quests, waypoint, text and the like.
#include "Source/D2Client/Input/PanelPages.h"

#if !defined(_WIN32) && D2_BACKEND_POSIX

#include "Source/D2Client/Input/PadGame.h"
#include "Source/D2Client/Input/PagePlaces.h"
#include "Source/D2Client/Input/PanelTravel.h"
#include "Source/D2Client/D2Client.globals.h"
#include "Source/D2Client/Game/Game.h"
#include "Source/D2Client/UI/Dialog.h"
#include "Source/D2Client/UI/Inv.data.h"
#include "Source/D2Client/UI/Inv.h"
#include "Source/D2Client/UI/QuestLog.h"
#include "Source/D2Client/UI/StashTabs.h"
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
bool s_bListDrawn;        // its icons are where the list says
bool s_bListPlaced;       // the pointer was put on its first skill, or the player moved it

bool IsOpen(eD2UIvars eScreen) {
    return UI::ui::GetUIFlag(eScreen) != 0;
}

bool IsPointerLeft() {
    float fX, fY;
    Pad::GetPointer(&fX, &fY);
    return fX < static_cast<float>(UI::ui::ScreenSizeX) * 0.5f;
}

// ---- the places ----

// It opens on the name, where a click does nothing: a point spent cannot be taken back.
void AddStatScreen(PanelList* pList) {
    const int nPlaces = UI::ui::PadListStatScreen(pList->aItems + pList->nItems, Pad::kMaxSnapItems - pList->nItems);
    if (nPlaces == 0) {
        return;
    }
    pList->nItems += nPlaces;
    if (pList->iFirst < 0 && pList->nItems < Pad::kMaxSnapItems) {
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
    pList->nItems += !s_bListDrawn ? 0 : UI::SpellSel::PadListSkillList(pList->aItems + pList->nItems, Pad::kMaxSnapItems - pList->nItems);
}

// The skill list starts on its first skill, once that is drawn.
void StepSkillList(Pad::Intent* pIntent, uint64_t nNowMs) {
    if (!IsOpen(UI_SKILLSELECT)) {
        s_nListMs = 0;
        s_bListDrawn = false;
        s_bListPlaced = false;
        return;
    }
    s_nListMs = s_nListMs ? s_nListMs : nNowMs;
    if (nNowMs - s_nListMs < kListDrawnMs) {
        pIntent->nPressed &= ~kDirections;
        return;
    }
    s_bListPlaced = s_bListPlaced || (s_bListDrawn && ((pIntent->nPressed & kDirections) || pIntent->fMoveX != 0.0f || pIntent->fMoveY != 0.0f));
    s_bListDrawn = true;
    if (s_bListPlaced || pIntent->eDevice != Pad::kDevicePad) {
        return;
    }
    Pad::SnapItem tFirst;
    if (UI::SpellSel::PadListSkillList(&tFirst, 1) == 1) {
        s_bListPlaced = true;
        PointAt(tFirst.rc);
    }
}

// It opens on its close button: a click on a player's row can make an enemy.
void AddParty(PanelList* pList) {
    const int iStart = pList->nItems;
    pList->nItems += UI::Party::PadListParty(pList->aItems + iStart, Pad::kMaxSnapItems - iStart);
    if (pList->iFirst < 0 && pList->nItems > iStart) {
        pList->iFirst = iStart;
    }
}

// It opens on its heading, where the pointer is out of the way: the arrow keys choose in the list.
void AddKeyConfig(PanelList* pList) {
    const int iStart = pList->nItems;
    pList->nItems += UI::ui::PadListKeyConfig(pList->aItems + iStart, Pad::kMaxSnapItems - iStart);
    if (pList->nItems == iStart) {
        return;
    }
    const Pad::PadRect& rc = pList->aItems[iStart].rc;
    pList->iFirst = pList->iFirst < 0 ? pList->nItems : pList->iFirst;
    Add(pList, {rc.nLeft, rc.nTop - 0x149, rc.nRight, rc.nTop - 0x129}, Pad::kSnapOther, -1);
}

// The D-pad is the arrow keys and A is Enter in the list; RB, or down from the last row, goes to the buttons, LB or up back to the list. While
// a key is awaited every key or click would be bound, so then only B does something, as Escape.
void StepKeyConfig(Pad::Intent* pIntent, const PanelList& tList) {
    if (!IsOpen(UI_CONFIG) || pIntent->eDevice != Pad::kDevicePad) {
        return;
    }
    const Pad::Intent tStep = *pIntent;
    const bool bHeld = (tStep.nDown | tStep.nReleased) & ~tStep.nPressed & kClicks;  // where it is let go counts
    int iAccept = -1, iHeading = -1;
    for (int i = 0; i < tList.nItems; i++) {
        iAccept = tList.aItems[i].eGroup == Pad::kSnapButton && tList.aItems[i].nId == 2 ? i : iAccept;
        iHeading = tList.aItems[i].eGroup == Pad::kSnapOther && tList.aItems[i].nId == -1 ? i : iHeading;
    }
    float fX, fY;
    Pad::GetPointer(&fX, &fY);
    const int iUnder = Pad::SnapItemAt(tList.aItems, tList.nItems, fX, fY);
    pIntent->nPressed &= ~(kShoulders | Pad::CommandBit(Pad::kCmdMenuUse) | Pad::CommandBit(Pad::kCmdMenuShift));
    if (iUnder >= 0 && tList.aItems[iUnder].eGroup == Pad::kSnapButton && !UI::ui::PadIsBindingKey()) {
        pIntent->nPressed &= ~(Pad::CommandBit(Pad::kCmdMenuUp) | Pad::CommandBit(Pad::kCmdMenuDown));
        if (iHeading >= 0 && !bHeld && (Pad::IsPressed(tStep, Pad::kCmdMenuUp) || Pad::IsPressed(tStep, Pad::kCmdMenuPrevTab))) {
            PointAt(tList, iHeading);
        }
        return;
    }
    pIntent->nPressed &= ~(kDirections | Pad::CommandBit(Pad::kCmdMenuSelect));
    if (UI::ui::PadIsBindingKey()) {
        return;
    }
    if (iAccept >= 0 && !bHeld && (Pad::IsPressed(tStep, Pad::kCmdMenuNextTab) || (Pad::IsPressed(tStep, Pad::kCmdMenuDown) && UI::ui::PadIsLastConfigRow()))) {
        PointAt(tList, iAccept);
        return;
    }
    static const struct {
        Pad::Command eCommand;
        Pad::PadKey eKey;
    } kKeys[] = {{Pad::kCmdMenuUp, Pad::kKeyUp}, {Pad::kCmdMenuDown, Pad::kKeyDown}, {Pad::kCmdMenuLeft, Pad::kKeyLeft},
                 {Pad::kCmdMenuRight, Pad::kKeyRight}, {Pad::kCmdMenuSelect, Pad::kKeyEnter}};
    for (const auto& t : kKeys) {
        if (Pad::IsPressed(tStep, t.eCommand)) {
            Pad::TapKey(t.eKey);
        }
    }
}

// A closes a text as B does: a click would do it only away from the one who speaks, or on the close button. Beside the quest scroll Escape would
// also close the inventory, with the item still in the hand.
void StepTexts(Pad::Intent* pIntent, const PanelList& tList, bool bHandBusy) {
    float fX, fY;
    Pad::GetPointer(&fX, &fY);
    // Where several play the message log has two lines to choose from.
    const bool bLog = IsOpen(UI_MSGLOG) && !(tList.nItems > 1 && Pad::SnapItemAt(tList.aItems, tList.nItems, fX, fY) >= 0);
    const bool bText = UI::Text::IsScrollingTextActive() || (IsOpen(UI_QUESTSCROLL) && !bHandBusy) || IsOpen(UI_HELPSCREEN) || bLog;
    if (bText && pIntent->eDevice == Pad::kDevicePad && Pad::IsPressed(*pIntent, Pad::kCmdMenuSelect)) {
        pIntent->nPressed ^= Pad::CommandBit(Pad::kCmdMenuSelect);
        pIntent->nPressed |= Pad::CommandBit(Pad::kCmdMenuBack);
    }
}

// While a message is written A sends it, up and down bring back the last ones, and nothing clicks into the world; B closes it as Escape does.
void StepChat(Pad::Intent* pIntent) {
    if (!IsOpen(UI_CHATBOX) || pIntent->eDevice != Pad::kDevicePad) {
        return;
    }
    const Pad::Intent tStep = *pIntent;
    pIntent->nPressed &= ~(kClicks | kDirections | kShoulders | Pad::CommandBit(Pad::kCmdMenuShift));
    if (Pad::IsPressed(tStep, Pad::kCmdMenuSelect)) {
        Pad::TapKey(Pad::kKeyEnter);
    } else if (Pad::IsPressed(tStep, Pad::kCmdMenuUp)) {
        Pad::TapKey(Pad::kKeyUp);
    } else if (Pad::IsPressed(tStep, Pad::kCmdMenuDown)) {
        Pad::TapKey(Pad::kKeyDown);
    }
}

// ---- a click that spends ----

// A point goes where the button is let go, so a click counts only where it began: with one of these screens open the pointer stays while it is
// held, and one that began on another screen is taken away. Shift, which spends every stat point at once, is not for the pad's button there.
void HoldClick(Pad::Intent* pIntent) {
    const uint64_t nScreen = ScreenKey();
    const uint64_t nHeld = (pIntent->nDown | pIntent->nPressed) & kClicks;
    if (pIntent->nPressed & kClicks) {
        s_nPressScreen = nScreen;
    } else if (((nHeld | pIntent->nReleased) & kClicks) && s_nPressScreen != nScreen) {
        s_nPressScreen = nScreen;
        Pad::ReleasePointer();
    }
    if (nHeld && (IsOpen(UI_STATSCREEN) || IsOpen(UI_SKILLTREE) || IsOpen(UI_PARTYSCREEN) || IsOpen(UI_CONFIG))) {
        pIntent->nPressed &= ~kDirections;
        pIntent->fMoveX = 0.0f;
        pIntent->fMoveY = 0.0f;
    }
    if ((nHeld | pIntent->nReleased) & kClicks) {
        pIntent->nPressed &= ~kShoulders;
        pIntent->nSecondPressed &= ~kShoulders;
    }
    if (IsOpen(UI_STATSCREEN) && pIntent->eDevice == Pad::kDevicePad) {
        pIntent->nPressed &= ~Pad::CommandBit(Pad::kCmdMenuShift);
        Pad::SetKey(Pad::kKeyShift, false);
    }
}

// ---- LB and RB ----

constexpr eD2UIvars kRing[] = {UI_STATSCREEN, UI_INVENTORY, UI_SKILLTREE, UI_QUESTSCREEN, UI_PARTYSCREEN};

// The party screen is there where several play, as the small panel's button is.
int RingPanels() {
    const eD2GSGameType eType = GAME::Game::GetD2GSGameType();
    return eType == GAMETYPE_SINGLEPLAYER || eType == GAMETYPE_SINGLEPLAYER_UNCAPPED ? 4 : 5;
}

// Where the pointer is, when a panel is open on both sides.
int CurrentInRing() {
    const bool bLeft = IsPointerLeft();
    int iCurrent = -1;
    for (int i = 0; i < RingPanels(); i++) {
        const bool bOnLeft = kRing[i] != UI_INVENTORY && kRing[i] != UI_SKILLTREE;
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
    const int nPanels = RingPanels(), iNext = (iCurrent + nStep + nPanels) % nPanels;
    SetRingPanel(kRing[iNext], true);
    for (int i = 0; i < nPanels && IsOpen(kRing[iNext]); i++) {
        if (i != iNext) {
            SetRingPanel(kRing[i], false);
        }
    }
}

// By a click on the skill tree's next tab; false when there is none that way.
bool StepTreeTab(int nStep) {
    Pad::SnapItem aItems[Pad::kMaxSnapItems];
    const int nItems = UI::SpellSel::PadListSkillTree(aItems, Pad::kMaxSnapItems);
    const int nTab = UI::SpellSel::PadGetSkillTreeTab() + nStep;
    for (int i = 0; i < nItems; i++) {
        if (aItems[i].eGroup == Pad::kSnapTab && aItems[i].nId == nTab) {
            const Pad::PadRect& rc = aItems[i].rc;
            Pad::ClickAt(Pad::kPointerLeft, static_cast<float>(rc.nLeft + rc.nRight) * 0.5f, static_cast<float>(rc.nTop + rc.nBottom) * 0.5f);
            return true;
        }
    }
    return false;
}

// A box, a text or a screen of its own over the panels, or one that has no tabs and no place in the ring.
bool IsCoveredByAnother() {
    static const eD2UIvars kScreens[] = {UI_SKILLSELECT, UI_CHATBOX, UI_CONFIG, UI_QUESTSCROLL, UI_RECIPESCROLL, UI_MSGLOG, UI_HELPSCREEN};
    for (const eD2UIvars eScreen : kScreens) {
        if (IsOpen(eScreen)) {
            return true;
        }
    }
    return UI::Dialog::GetDialogCounter() || UI::Text::IsScrollingTextActive() || UI::npcmenu::IsAnyNpcDialogOpen();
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

// The panel whose tabs LB and RB walk, UI_GAME for none.
eD2UIvars CurrentPages() {
    const int iCurrent = CurrentInRing();
    return IsOpen(UI_WAYPOINT) && (IsPointerLeft() || !IsOpen(UI_SKILLTREE)) ? UI_WAYPOINT : iCurrent >= 0 ? kRing[iCurrent] : UI_GAME;
}

// Whether LB or RB, pressed in this step, turn a page: a shop's tab, the bigger stash's, a panel's own or the ring.
bool DoShouldersTurn(const Pad::Intent& tIntent, const Pad::MenuView& tView) {
    if (tView.nCurrentTab != -1) {
        return (tIntent.nPressed & kShoulders) && Pad::FindTab(tView.pItems, tView.nItems, tView.nCurrentTab, 1) >= 0;
    }
    if (IsCoveredByAnother()) {
        return false;
    }
    if (UI::StashTabs::IsShown()) {
        return (tIntent.nPressed | tIntent.nSecondPressed) & kShoulders;
    }
    const eD2UIvars eCurrent = CurrentPages();
    const bool bTabs = eCurrent == UI_WAYPOINT || eCurrent == UI_QUESTSCREEN || eCurrent == UI_SKILLTREE;
    return (tIntent.nPressed & kShoulders) && (bTabs || (eCurrent != UI_GAME && !IsRingLocked()));
}

// A or X that begins in the same step as LB or RB is taken away where those turn the page: it was meant for neither panel.
void DropClickBesideShoulder(Pad::Intent* pIntent, bool bHandBusy, const Pad::MenuView& tView) {
    const uint64_t nClicks = pIntent->nPressed & kClicks;
    const bool bHeldBefore = ((pIntent->nDown & ~nClicks) | pIntent->nReleased) & kClicks;
    if (nClicks && !bHeldBefore && !bHandBusy && DoShouldersTurn(*pIntent, tView)) {
        pIntent->nPressed &= ~nClicks;
        pIntent->nDown &= ~nClicks;
    }
}

// The trade screen's stops: the inventory, the player's side, the other's goods, the button that accepts; the last two not with an item in the hand.
void StepTrade(int nStep, const PanelList& tList) {
    int aiStops[4] = {tList.iFirst, tList.iOffer, -1, -1};
    const float fMiddle = static_cast<float>(UI::ui::ScreenSizeX) * 0.5f;
    const auto IsLeft = [fMiddle](const Pad::PadRect& rc) { return static_cast<float>(rc.nLeft) < fMiddle; };
    for (int i = 0; i < tList.nItems; i++) {
        const Pad::SnapItem& t = tList.aItems[i];
        aiStops[2] = aiStops[2] < 0 && t.eGroup == Pad::kSnapOther && IsLeft(t.rc) ? i : aiStops[2];
        aiStops[3] = t.eGroup == Pad::kSnapButton && t.nId == UI::Trade::kPlaceAccept ? i : aiStops[3];
    }
    float fX, fY;
    Pad::GetPointer(&fX, &fY);
    const int iUnder = Pad::SnapItemAt(tList.aItems, tList.nItems, fX, fY);
    int nAt = 0;
    if (iUnder >= 0 && IsLeft(tList.aItems[iUnder].rc)) {
        const Pad::SnapGroup eGroup = tList.aItems[iUnder].eGroup;
        nAt = eGroup == Pad::kSnapGrid ? 1 : eGroup == Pad::kSnapOther ? 2 : eGroup == Pad::kSnapButton ? 3 : 0;
    }
    for (int i = 1; i < 4; i++) {
        const int iStop = aiStops[(nAt + (nStep > 0 ? i : 4 - i)) % 4];
        if (iStop >= 0) {
            PointAt(tList, iStop);
            return;
        }
    }
}

// The other player's goods are there to be read.
void KeepOffTheirGoods(Pad::Intent* pIntent, const PanelList& tList) {
    float fX, fY;
    Pad::GetPointer(&fX, &fY);
    const int iUnder = IsOpen(UI_MPTRADE) && pIntent->eDevice == Pad::kDevicePad ? Pad::SnapItemAt(tList.aItems, tList.nItems, fX, fY) : -1;
    if (iUnder >= 0 && tList.aItems[iUnder].eGroup == Pad::kSnapOther && IsPointerLeft()) {
        pIntent->nPressed &= ~kClicks;
    }
}

// LB and RB walk the tabs of the panel on the pointer's side, then the ring.
void StepShoulders(Pad::Intent* pIntent, const PanelList& tList, bool bHandBusy, const Pad::MenuView& tView) {
    if (tView.nCurrentTab != -1 || IsCoveredByAnother()) {
        return;
    }
    // The bigger stash allows carrying an item across tabs and shared pages.
    if (UI::StashTabs::IsShown()) {
        if (pIntent->nSecondPressed & kShoulders) {
            const int nStep = Pad::IsSecondPressed(*pIntent, Pad::kCmdMenuNextTab) ? 1 : -1;
            pIntent->nSecondPressed &= ~kShoulders;
            Pad::ReleasePointer();
            UI::StashTabs::StepPage(nStep);
        } else if (pIntent->nPressed & kShoulders) {
            const int nStep = Pad::IsPressed(*pIntent, Pad::kCmdMenuNextTab) ? 1 : -1;
            pIntent->nPressed &= ~kShoulders;
            Pad::ReleasePointer();
            UI::StashTabs::StepTab(nStep);
        }
        return;
    }
    if (!(pIntent->nPressed & kShoulders)) {
        return;
    }
    if (IsOpen(UI_MPTRADE)) {
        StepTrade(Pad::IsPressed(*pIntent, Pad::kCmdMenuNextTab) ? 1 : -1, tList);
        pIntent->nPressed &= ~kShoulders;
        return;
    }
    if (bHandBusy) {
        pIntent->nPressed &= ~kShoulders;
        UNIT::UnitSnd::PlayPlayerSound(UNIT::Player::GetPlayerUnitUI(), kSoundCannot);
        return;
    }
    const int nStep = Pad::IsPressed(*pIntent, Pad::kCmdMenuNextTab) ? 1 : -1;
    const eD2UIvars eCurrent = CurrentPages();
    Pad::ReleasePointer();  // nothing held goes over to what opens now
    if (((eCurrent == UI_WAYPOINT || eCurrent == UI_QUESTSCREEN) && StepTravelTab(nStep)) || (eCurrent == UI_SKILLTREE && StepTreeTab(nStep))) {
        return;
    }
    if (!IsRingLocked()) {
        StepRing(nStep);
    }
}

}  // namespace

void AddPages(PanelList* pList) {
    AddStatScreen(pList);
    AddSkillTree(pList);
    AddSkillList(pList);
    AddParty(pList);
    AddKeyConfig(pList);
    // Beside a second panel the pointer stays on the side it is on when these change their tab.
    const int iFirst = pList->iFirst;
    if (IsPointerLeft() && (IsOpen(UI_WAYPOINT) || IsOpen(UI_QUESTSCREEN))) {
        pList->iFirst = -1;
    }
    AddTravel(pList);
    pList->iFirst = pList->iFirst < 0 ? iFirst : pList->iFirst;
}

void StepPages(Pad::Intent* pIntent, const PanelList& tList, bool bHandBusy, Pad::MenuView* pView, uint64_t nNowMs) {
    StepSkillList(pIntent, nNowMs);
    StepChat(pIntent);
    StepTexts(pIntent, tList, bHandBusy);
    StepKeyConfig(pIntent, tList);
    DropClickBesideShoulder(pIntent, bHandBusy, *pView);
    HoldClick(pIntent);
    StepShoulders(pIntent, tList, bHandBusy, *pView);
    KeepOffTheirGoods(pIntent, tList);
}

void LeavePages() {
    s_nPressScreen = 0;
    s_nListMs = 0;
    s_bListDrawn = false;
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
