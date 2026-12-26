// The game's side of touch input: fingers in the world, the remapping screen, the screen keyboard for the chat line, skills assigned by touch.
#include "Source/D2Client/Input/PadGame.h"

#if !defined(_WIN32) && D2_BACKEND_POSIX

#include <string.h>

#include <iterator>

#include "Source/D2Client/D2Client.globals.h"
#include "Source/D2Client/Engine/Cursor.h"
#include "Source/D2Client/Game/Game.h"
#include "Source/D2Client/Input/ControlsGame.h"
#include "Source/D2Client/Input/PagePlaces.h"
#include "Source/D2Client/UI/Editbox/EditBoxWrapper.h"
#include "Source/D2Client/UI/Hireables.h"
#include "Source/D2Client/UI/Path.h"
#include "Source/D2Client/UI/QuickMove.h"
#include "Source/D2Client/UI/SkillDesc.h"
#include "Source/D2Client/UI/SpellSel.h"
#include "Source/D2Client/UI/StashTabs.h"
#include "Source/D2Client/UI/WifiBoxes.h"
#include "Source/D2Client/UI/ui.h"
#include "Source/D2Client/Unit/Player.h"
#include "Source/D2Client/Unit/UnitSnd.h"
#include "Source/D2Common/D2UnitStrc.h"
#include "Source/D2Common/Inventory/Inventory.h"
#include "Source/D2Headers/d2_enums.h"
#include "Source/D2Lang/D2Lang.h"
#include "Source/D2gfx/Src/D2GFX.h"

namespace D2Client::Input {

namespace {

constexpr int kClassicSlots = 9;         // without the expansion the game has keys for these only
constexpr uint16_t kSoundCannot = 0x14;  // PlayPlayerSound's "impossible"

// SetTouchScreen's numbers for the congratulations screen, before and after its first draw.
constexpr uint64_t kCongratzUndrawn = 0x436F6E6772617430;
constexpr uint64_t kCongratzDrawn = 0x436F6E6772617431;
constexpr uint64_t kCongratzCloses =
    Pad::CommandBit(Pad::kCmdMenuSelect) | Pad::CommandBit(Pad::kCmdMenuBack) | Pad::CommandBit(Pad::kCmdMenuClose);

// A tap taken from the skill list: the game's mouse position is on its icon one frame later.
struct TakenTap {
    int nSlot = -1;  // -1: none
    int nIcon = -1;
};

TakenTap s_tTaken;
bool s_bPublished;          // PublishTouch was called in this frame
bool s_bListOpen;           // in the last frame
int s_nPressedEmpty = -1;   // the empty slot whose button went down in the last frame
bool s_bRemapping;          // the remapping or the Controls screen was open at the end of the last frame

// The game's own name of the slot's skill, cut to the buffer between two characters; empty for an empty slot.
void SlotName(int nSlot, char (&szName)[32]) {
    szName[0] = '\0';
    UI::SpellSel::PadSkillSlot tSlot;
    UI::SpellSel::PadGetSkillSlot(nSlot, &tSlot);
    if (tSlot.nSkillId == -1) {
        return;
    }
    const uint16_t* wszName = D2Lang::StrTable::strtable::GetLocaleString(UI::SkillDesc::GetStatNameString(tSlot.nSkillId, 0));
    char szLong[sizeof(szName) + 8];  // WideCharToUTF8 can write a whole character past the size it is given
    D2Lang::WideCharToUTF8(szLong, reinterpret_cast<const UnicodeChar*>(wszName), sizeof(szName));
    size_t nLength = strlen(szLong);
    if (nLength >= sizeof(szName)) {
        nLength = sizeof(szName) - 1;
        while (nLength > 0 && (szLong[nLength] & 0xC0) == 0x80) {
            nLength--;
        }
    }
    memcpy(szName, szLong, nLength);
    szName[nLength] = '\0';
}

// The slot of a skill button on the screen that goes down now and has no skill, -1 for none: StepActions opens the skill list for it.
int PressedEmptySlot(const Pad::Intent& tIntent) {
    if (tIntent.eDevice != Pad::kDeviceTouch) {
        return -1;
    }
    for (int i = 0; i < Pad::kTouchSlots; i++) {
        UI::SpellSel::PadSkillSlot tSlot;
        if (Pad::IsPressed(tIntent, static_cast<Pad::Command>(Pad::kCmdSkill1 + i)) && !UI::SpellSel::PadGetSkillSlot(i, &tSlot) && tSlot.nSkillId == -1) {
            return i;
        }
    }
    return -1;
}

// The icon of the open skill list at a point in game pixels, -1 for none.
int IconAt(float fX, float fY) {
    Pad::SnapItem aIcons[60];
    const int nIcons = UI::SpellSel::PadListSkillList(aIcons, 60);
    return Pad::SnapItemAt(aIcons, nIcons, fX, fY);
}

// Whether the game would draw its own small button for new stat or skill points. At 800x600 it does so whatever is open.
bool IsNewPointsButton(eD2UIvars eFlag, bool (__stdcall* pfnRefused)(int32_t)) {
    return UI::ui::GetUIFlag(eFlag) &&
           (D2gfx::D2GFX::GetResolutionMode() == 2 || !pfnRefused(static_cast<int32_t>(UI::Path::DrawGetTypeOfBorder())));
}

// Off 800x600 a click on the game's button turns the button off before the panel opens; a tap on the larger one does the same.
void ForgetNewPoints(const Pad::Intent& tIntent) {
    if (tIntent.eDevice != Pad::kDeviceTouch || D2gfx::D2GFX::GetResolutionMode() == 2) {
        return;
    }
    if (Pad::IsPressed(tIntent, Pad::kCmdCharacter)) {
        UI::ui::SetUIFlag(UI_NEWSTATS, UI_RESET, 0);
    }
    if (Pad::IsPressed(tIntent, Pad::kCmdSkillTree)) {
        UI::ui::SetUIFlag(UI_NEWSKILLS, UI_RESET, 0);
    }
}

bool IsCarrying() {
    const D2UnitStrc* pPlayer = UNIT::Player::GetPlayerUnitUI();
    return pPlayer && pPlayer->pInventory && D2Common::INVENTORY::Inventory::INVENTORYGetHandItem(pPlayer->pInventory);
}

// Around the belt boxes shown now, empty without any.
Pad::PadRect BeltRect() {
    Pad::SnapItem aBoxes[16];
    const int nBoxes = UI::Panel::PadListBeltBoxes(aBoxes, 16);
    Pad::PadRect rcBelt = {};
    for (int i = 0; i < nBoxes; i++) {
        const Pad::PadRect& rc = aBoxes[i].rc;
        if (i == 0) {
            rcBelt = rc;
        }
        rcBelt.nLeft = rc.nLeft < rcBelt.nLeft ? rc.nLeft : rcBelt.nLeft;
        rcBelt.nTop = rc.nTop < rcBelt.nTop ? rc.nTop : rcBelt.nTop;
        rcBelt.nRight = rc.nRight > rcBelt.nRight ? rc.nRight : rcBelt.nRight;
        rcBelt.nBottom = rc.nBottom > rcBelt.nBottom ? rc.nBottom : rcBelt.nBottom;
    }
    return rcBelt;
}

// The edit box with the keyboard, as Chat::DrawChatInput and the gold dialog show it. False when none has it.
bool GetTextEntryBox(Pad::PadRect* pBox) {
    if (!IsTextEntryActive()) {
        return false;
    }
    if (UI::ui::GetUIFlag(UI_CHATBOX)) {
        *pBox = {0x7f, UI::Inv::ScreenSizeY - 0x67, UI::ui::ScreenSizeX - 0x80, UI::Inv::ScreenSizeY - 0x38};
        return true;
    }
    // The frame around the amount is part of the dialog's picture, wider than the text the edit box draws in it.
    const ::EditBoxImplementation* pGold = UI::ui::gpDialogDefaultActionCallback->pImplementation;
    *pBox = {pGold->nTextX - 14, pGold->nTextY - 20, pGold->nTextX + 153, pGold->nTextY + 6};
    return true;
}

// Takes a menu tap of this step; true when it is on the congratulations screen's OK, as CongratzHandleOkButton has it. Without -wide the window's
// client stays 800x600 while a classic game's screen is 640x480: the game's own click would miss the button that is drawn.
bool TakeCongratzTap() {
    float fX, fY;
    int nWidth, nHeight;
    if (!Pad::GetTouchTap(&fX, &fY, true) || !Pad::GetGameSize(&nWidth, &nHeight)) {
        return false;
    }
    const int nX = static_cast<int>(fX * static_cast<float>(UI::ui::ScreenSizeX) / static_cast<float>(nWidth));
    const int nY = static_cast<int>(fY * static_cast<float>(UI::Inv::ScreenSizeY) / static_cast<float>(nHeight));
    const int nLeft = UI::ui::ScreenSizeX / 2 - 0x30;
    const int nBottom = UI::Inv::ScreenSizeY - 0x50;
    return nX >= nLeft && nX <= nLeft + 0x60 && nY >= nBottom - 0x20 && nY <= nBottom;
}

constexpr float kStashTapSlop = 5.0f;

bool IsSmallStashTarget(UI::StashTabs::TargetKind eKind) {
    using namespace UI::StashTabs;
    switch (eKind) {
        case kTargetTab:
        case kTargetPrevPage:
        case kTargetNextPage:
        case kTargetTakeOne:
        case kTargetTakeThree:
        case kTargetTakeMax:
        case kTargetToBag:
        case kTargetToCube:
        case kTargetStoreAll:
        case kTargetClose:
        case kTargetCube:
        case kTargetTransmute:
            return true;
        case kTargetGrid:
        case kTargetStack:
        case kTargetGold:
        case kTargetCubeGrid:
            return false;
    }
    return false;
}

bool PointInPadRect(float fX, float fY, const Pad::PadRect& rc) {
    return fX >= static_cast<float>(rc.nLeft) && fX < static_cast<float>(rc.nRight) &&
           fY >= static_cast<float>(rc.nTop) && fY < static_cast<float>(rc.nBottom);
}

void StepStashTap() {
    if (IsOverlayOpen()) {
        return;
    }
    float fX, fY;
    if (!Pad::GetTouchTap(&fX, &fY, false)) {
        return;
    }
    UI::StashTabs::Target aTargets[UI::StashTabs::kMaxTargets];
    const int nTargets = UI::StashTabs::ListTargets(aTargets, UI::StashTabs::kMaxTargets);
    Pad::PadRect aSmall[UI::StashTabs::kMaxTargets];
    int nSmall = 0;
    for (int i = 0; i < nTargets; i++) {
        if (PointInPadRect(fX, fY, aTargets[i].rc)) {
            return;
        }
        if (IsSmallStashTarget(aTargets[i].eKind)) {
            aSmall[nSmall++] = aTargets[i].rc;
        }
    }
    const int iPick = Pad::PickTouchTarget(aSmall, nSmall, fX, fY, kStashTapSlop);
    if (iPick >= 0) {
        const Pad::PadRect& rc = aSmall[iPick];
        const float fToX = fX < static_cast<float>(rc.nLeft) ? static_cast<float>(rc.nLeft) + 0.5f
                           : fX >= static_cast<float>(rc.nRight) ? static_cast<float>(rc.nRight) - 0.5f
                                                                 : fX;
        const float fToY = fY < static_cast<float>(rc.nTop) ? static_cast<float>(rc.nTop) + 0.5f
                           : fY >= static_cast<float>(rc.nBottom) ? static_cast<float>(rc.nBottom) - 0.5f
                                                                  : fY;
        Pad::GetTouchTap(&fX, &fY, true);
        Pad::ClickAt(Pad::kPointerLeft, fToX, fToY);
    }
}

}  // namespace

static void ListTradeButtons(Pad::TouchView* pView) {
    Pad::SnapItem aPlaces[UI::Trade::kPlaceGold - UI::Trade::kPlaceAccept + 1];
    const int nPlaces = UI::Trade::PadListTrade(aPlaces, static_cast<int>(std::size(aPlaces)));
    pView->nOffer = UI::Trade::PadOfferNumber();
    if (nPlaces == 0) {
        return;
    }
    for (int i = 0; i < nPlaces; i++) {
        pView->aButtons[pView->nButtons++] = aPlaces[i].rc;
    }
    const int nRight = UI::ui::ScreenSizeX - UI::Inv::gnPanelOffsetX, nBottom = UI::Inv::ScreenSizeY + UI::Inv::gnPanelOffsetY;
    pView->aButtons[pView->nButtons++] = {nRight - 0x12e, nBottom - 0x60, nRight - 0x10d, nBottom - 0x3f};  // IsMouseOverCloseButton
}

void PublishTouch(bool bPlaying) {
    Pad::TouchView tView = {};
    tView.nArmSlot = -1;
    tView.bLoading = !bPlaying;
    if (bPlaying) {
        ListTradeButtons(&tView);
        PublishEscLines();
        const bool bListOpen = UI::ui::GetUIFlag(UI_SKILLSELECT);
        tView.bEscMenu = UI::ui::GetUIFlag(UI_ESCMENU) && !UI::ui::GetUIFlag(UI_CONFIG);
        tView.bSkillList = bListOpen;
        tView.bNewStats = IsNewPointsButton(UI_NEWSTATS, &UI::ui::CanAllocStatPoint);
        tView.bNewSkills = IsNewPointsButton(UI_NEWSKILLS, &UI::ui::GetNewSkillPointsForClass);
        tView.bCarrying = IsCarrying();
#if D2_WIFI_PLAY
        const uint64_t nWifiBox = UI::WifiBoxes::ScreenNumber();
#else
        const uint64_t nWifiBox = 0;
#endif
        tView.bMove = (UI::StashTabs::IsShown() || UI::QuickMove::IsOffered()) && !nWifiBox;
        tView.bMoveOn = UI::StashTabs::IsMoveOn() || UI::QuickMove::IsOn();
        if (!tView.bCarrying && GetContext() == Pad::kContextGame) {
            tView.rcUse = BeltRect();
        }
        if (bListOpen && !s_bListOpen) {
            tView.nArmSlot = s_nPressedEmpty;
        }
        for (int i = 0; i < Pad::kTouchSlots; i++) {
            SlotName(i, tView.aszSlots[i]);
        }
        // The remapping and Controls screens lie over the game, which does not know of them.
        Pad::SetTouchScreen(ScreenKey(false) ^ (Pad::IsRemapScreenOpen() ? 1 : 0) ^ (Pad::IsControlsScreenOpen() ? 2 : 0) ^ nWifiBox);
    }
    Pad::SetTouchView(tView);
    s_bPublished = true;
}

void StepTouch(Pad::Intent* pIntent, bool bPlaying, uint64_t nNowMs) {
    if (!s_bPublished) {
        PublishTouch(bPlaying);  // Frame did not
    }
    s_bPublished = false;
    const bool bListOpen = bPlaying && UI::ui::GetUIFlag(UI_SKILLSELECT);
    if (!bListOpen) {
        s_tTaken = {};
    }
    if (bPlaying) {
        ForgetNewPoints(*pIntent);
    }
    const bool bMoveTapped = Pad::TakeTouchMove();
    if (bPlaying && UI::StashTabs::IsShown()) {
        if (bMoveTapped) {
            UI::StashTabs::SetMove(!UI::StashTabs::IsMoveOn());
        }
        // Without fingers there is no button that shows it or turns it off.
        if (pIntent->eDevice != Pad::kDeviceTouch || Pad::IsDown(*pIntent, Pad::kCmdMenuShift)) {
            UI::StashTabs::SetMove(false);
        }
        StepStashTap();
    }
    UI::QuickMove::Step(bPlaying);
    if (bPlaying && UI::QuickMove::IsOffered()) {
        if (bMoveTapped) {
            UI::QuickMove::SetOn(!UI::QuickMove::IsOn());
        }
        if (pIntent->eDevice != Pad::kDeviceTouch || Pad::IsDown(*pIntent, Pad::kCmdMenuShift)) {
            UI::QuickMove::SetOn(false);
        }
    }
    if (UI::Hireables::TakeFingerTap() && bPlaying && !IsOverlayOpen()) {
        if (UI::Hireables::PadHasMercenary() && !UI::QuickMove::IsUnderWay()) {
            UI::ui::SetUIFlag(UI_MERCINV, UI_SET, 0);
        } else {
            UNIT::UnitSnd::PlayPlayerSound(UNIT::Player::GetPlayerUnitUI(), kSoundCannot);
        }
    }
    s_nPressedEmpty = bPlaying && !bListOpen ? PressedEmptySlot(*pIntent) : -1;
    s_bListOpen = bListOpen;
}

bool StepRemapping(const Pad::Intent& tIntent, bool bPlaying, uint64_t nNowMs) {
    const bool bWasOpen = s_bRemapping;
    const bool bEscMenu = bPlaying && UI::ui::GetUIFlag(UI_ESCMENU);
    if (Pad::IsRemapScreenOpen()) {
        if (bEscMenu) {
            Pad::StepRemapScreen(tIntent, nNowMs);
        } else {
            Pad::CloseRemapScreen();  // the game was left, or the menu under it went away
        }
    } else {
        StepControls(tIntent, bPlaying, bWasOpen, nNowMs);
    }
    s_bRemapping = Pad::IsRemapScreenOpen() || Pad::IsControlsScreenOpen();
    // Also in the frame it closes: the button that closed it is still in this intent.
    return bWasOpen || s_bRemapping;
}

// PadForms::Frame does it for the menus' loop, which never runs together with the game's: here nothing is left on while loading.
void StepTextEntry(bool bPlaying) {
    Pad::PadRect tBox;
    if (bPlaying && GetTextEntryBox(&tBox)) {
        Pad::SetTextEntry(true, &tBox);
    } else {
        Pad::SetTextEntry(false);
    }
}

bool AssignSlotByTouch(const Pad::Intent& tIntent) {
    const TakenTap tTaken = s_tTaken;
    s_tTaken = {};
    if (!UI::ui::GetUIFlag(UI_SKILLSELECT)) {
        return false;
    }
    if (tTaken.nSlot >= 0 && IconAt(static_cast<float>(Cursor::GetMouseX()), static_cast<float>(Cursor::GetMouseY())) == tTaken.nIcon) {
        UI::SpellSel::HandleSkillSelection(tTaken.nSlot);
        UI::ui::SetUIFlag(UI_SKILLSELECT, UI_RESET, 0);
        return true;
    }

    float fX, fY;
    const int nSlot = Pad::GetTouchSlot();
    if (nSlot < 0 || !Pad::GetTouchTap(&fX, &fY, false)) {
        return false;
    }
    const int nIcon = IconAt(fX, fY);
    if (nIcon < 0) {
        return false;
    }
    Pad::GetTouchTap(&fX, &fY, true);
    if (nSlot >= kClassicSlots && !GAME::Game::CheckExpansion()) {
        UNIT::UnitSnd::PlayPlayerSound(UNIT::Player::GetPlayerUnitUI(), kSoundCannot);
    } else {
        s_tTaken = {nSlot, nIcon};
    }
    return true;
}

void StepCongratz(uint32_t nTurn, bool bOver) {
    static uint64_t s_nHoldUntilMs;
    if (bOver) {
        // Nothing held here goes on in the main menu, where Escape quits.
        Pad::ReleasePointer();
        Pad::ResetTouch();
        Pad::ResetPad();
        Pad::HoldBack();
        return;
    }
    const uint64_t nNowMs = Pad::NowMs();
    // The first draw loads the pictures, so the time runs from the turn after it. Fingers get the same time from the screen's number.
    if (nTurn <= 1) {
        s_nHoldUntilMs = nNowMs + Pad::kNewScreenMs;
    }
    const bool bTooSoon = nNowMs <= s_nHoldUntilMs;
    Pad::SetTouchScreen(nTurn == 0 ? kCongratzUndrawn : kCongratzDrawn);
    Pad::SetBackQuits(bTooSoon);  // true drops Back; false also ends the hold from the game's end
    Pad::Intent tIntent;
    Pad::ReadIntent(Pad::kContextMenu, nNowMs, &tIntent);
    if ((!bTooSoon && (tIntent.nPressed & kCongratzCloses)) || TakeCongratzTap()) {
        Pad::TapKey(Pad::kKeyEscape);
    }
}

}  // namespace D2Client::Input

#endif  // !defined(_WIN32) && D2_BACKEND_POSIX
