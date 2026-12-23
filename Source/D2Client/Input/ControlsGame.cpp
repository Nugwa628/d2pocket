// The game's side of the Controls screen: our lines in the Esc menu, and when the screen opens and closes.
#include "Source/D2Client/Input/ControlsGame.h"

#if !defined(_WIN32) && D2_BACKEND_POSIX

#include "Source/D2Client/D2Client.globals.h"
#include "Source/D2Client/D2ClientRoot.h"
#include "Source/D2Client/Input/PadGame.h"
#include "Source/D2Client/UI/CmdTbl.h"
#include "Source/D2Client/UI/ui.h"
#include "Source/D2Client/Unit/Player.h"
#include "Source/D2Common/D2UnitStrc.h"
#include "Source/D2Common/Dungeon/Dungeon.h"
#include "Source/D2Common/Units/Units.h"
#include "Source/D2Headers/D2UnitAccess.h"
#include "Source/D2Headers/d2_enums.h"

namespace D2Client::Input {

namespace {

Pad::ControlsResult s_eAsked;  // by a line of the Esc menu: kControlsClose for the Controls screen itself
bool s_bFromMenu;              // the open screen lies over the Esc menu
Pad::FirstTimeWait s_tWait;

bool IsEscMenu() {
    return UI::ui::GetUIFlag(UI_ESCMENU) != 0;
}

bool IsHealthy(const D2UnitStrc* pPlayer) {
    const eD2PlayerAnimMode eMode = UnitGetMode(pPlayer);
    return eMode != eD2PlayerAnimMode_ns::Death && eMode != eD2PlayerAnimMode_ns::Dead && !UNIT::Player::IsPlayerDead();
}

Pad::FirstTimeView LookAround(const Pad::Intent& tIntent) {
    D2UnitStrc* pPlayer = UNIT::Player::GetPlayerUnitUI();
    D2RoomStrc* pRoom = D2Common::Units::UnitGetRoom(pPlayer);
    const eD2PlayerAnimMode eMode = UnitGetMode(pPlayer);
    Pad::FirstTimeView tView = {};
    tView.eDevice = Pad::ActiveDevice();
    tView.bPadConnected = Pad::IsPadConnected();
    tView.bInTown = pRoom && D2Common::DUNGEON::Dungeon::DrlgRoomIsRoomInTown(pRoom);
    tView.bAlone = GetContext() == Pad::kContextGame;
    tView.bStanding = eMode == eD2PlayerAnimMode_ns::Neutral || eMode == eD2PlayerAnimMode_ns::TownNeutral;
    tView.bHeld = tIntent.nDown || tIntent.fMoveX != 0.0f || tIntent.fMoveY != 0.0f || tIntent.fAimX != 0.0f || tIntent.fAimY != 0.0f ||
                  Pad::IsTouchPointerDown();
    return tView;
}

void OpenScreen(bool bFromMenu) {
    s_bFromMenu = bFromMenu;
    Pad::OpenControlsScreen();
    Pad::Settings tSettings = Pad::GetSettings();
    bool& bSeen = Pad::IsPadConnected() ? tSettings.bControlsSeenPad : tSettings.bControlsSeenTouch;
    if (!bSeen) {
        bSeen = true;
        Pad::SaveSettings(tSettings);
    }
}

// Over the game's menu, where its closing returns to.
void OpenSetup() {
    if (!IsEscMenu()) {
        // As kCmdEscape: shown labels count as an open panel, which the game would only close.
        if (AreLabelsShown()) {
            CmdReleaseHoldAltAndClearSelection();
        }
        UI::CmdTbl::ShowEscMenu();
    }
    if (IsEscMenu()) {
        Pad::OpenRemapScreen();
    }
}

}  // namespace

void PublishEscLines() {
    UI::EscMenu::PadSetOwnLines(Pad::IsPadConnected() ? 2 : Pad::IsTouchInUse() ? 1 : 0);
}

void AskForControls(bool bChange) {
    s_eAsked = bChange ? Pad::kControlsChange : Pad::kControlsClose;
}

void StepControls(const Pad::Intent& tIntent, bool bPlaying, bool bWasOpen, uint64_t nNowMs) {
    const Pad::ControlsResult eAsked = s_eAsked;
    s_eAsked = Pad::kControlsStay;
    if (Pad::IsControlsScreenOpen()) {
        s_tWait = {};
        const bool bGone = !bPlaying || (s_bFromMenu && !IsEscMenu()) || !IsHealthy(UNIT::Player::GetPlayerUnitUI());
        const Pad::ControlsResult eResult = bGone ? Pad::kControlsClose : Pad::StepControlsScreen(tIntent);
        if (eResult != Pad::kControlsStay) {
            Pad::CloseControlsScreen();
        }
        if (eResult == Pad::kControlsChange) {
            OpenSetup();
        }
        return;
    }
    if (!bPlaying || bWasOpen) {
        s_tWait = {};
        return;
    }
    if (IsEscMenu()) {
        if (eAsked == Pad::kControlsChange) {
            Pad::OpenRemapScreen();
        } else if (eAsked == Pad::kControlsClose || Pad::IsPressed(tIntent, Pad::kCmdMenuRemap)) {
            OpenScreen(true);
        }
        return;
    }
    // Asked first, as nearly every frame of a game ends here.
    if (!Pad::IsFirstTime(Pad::GetSettings(), Pad::ActiveDevice(), Pad::IsPadConnected())) {
        s_tWait = {};
    } else if (Pad::StepFirstTime(&s_tWait, LookAround(tIntent), Pad::GetSettings(), nNowMs)) {
        s_tWait = {};
        OpenScreen(false);
    }
}

}  // namespace D2Client::Input

#endif  // !defined(_WIN32) && D2_BACKEND_POSIX
