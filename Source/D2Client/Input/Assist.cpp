// Item labels.
#include "Source/D2Client/Input/PadGame.h"

#if !defined(_WIN32) && D2_BACKEND_POSIX

#include "Source/D2Client/D2Client.globals.h"
#include "Source/D2Client/D2ClientRoot.h"
#include "Source/D2Client/Input/LabelFlip.h"
#include "Source/D2Client/UI/CmdTbl.data.h"
#include "Source/D2Client/UI/Path.h"
#include "Source/D2Client/UI/ui.h"
#include "Source/D2Client/Unit/Player.h"
#include "Source/D2Common/D2UnitStrc.h"
#include "Source/D2Headers/D2UnitAccess.h"
#include "Source/D2Headers/d2_enums.h"

namespace D2Client::Input {

namespace {

// Not the game's 1, which counts as an open panel: Esc would only hide the labels.
constexpr BOOL kShownAlways = 2;

LabelButton s_tLabelButton;
LabelKey s_tLabelKey;
LabelSteps s_tLabelSteps;

// Without a filter a held key is the game's own.
bool IsKeyOurs() {
    return Pad::GetSettings().bLabelToggle || Pad::GetSettings().eLootFilter != kFilterOff;
}

bool IsDying(const D2UnitStrc* pPlayer) {
    return UnitGetMode(pPlayer) == eD2PlayerAnimMode_ns::Death || UnitGetMode(pPlayer) == eD2PlayerAnimMode_ns::Dead;
}

void __stdcall OnLabelKeyDown() {
    if (IsKeyOurs()) {
        s_tLabelKey.Down();
    } else {
        CmdSetHoldAlt();
    }
}

void __stdcall OnLabelKeyUp() {
    if (IsKeyOurs()) {
        s_tLabelKey.Up();
    } else {
        CmdReleaseHoldAltAndClearSelection();
    }
}

// Takes the key's two handlers in the game's command table, which know when a key counts.
void HookLabelKey() {
    static bool s_bHooked;
    for (D2CmdBindingStrc& tCommand : gaCmdBindings) {
        if (!s_bHooked && tCommand.pfnHandler == &CmdSetHoldAlt) {
            tCommand.pfnHandler = &OnLabelKeyDown;
            tCommand.pfnAltHandler = &OnLabelKeyUp;
            s_bHooked = true;
        }
    }
}

}  // namespace

bool AreLabelsAlways() {
    return Pad::GetSettings().bLabelToggle || UI::Draw::GFX_bShowUIFlag.AltShowItems == kShownAlways;
}

void StepLabels(const Pad::Intent& tIntent, bool bPlaying) {
    HookLabelKey();
    BOOL& bFlag = UI::Draw::GFX_bShowUIFlag.AltShowItems;
    Pad::Settings tSettings = Pad::GetSettings();
    const bool bAlways = tSettings.bLabelToggle, bWasShown = tSettings.bLabelsShown;
    const bool bButton = s_tLabelButton.Step(tIntent), bDown = Pad::IsDown(tIntent, Pad::kCmdItemLabels);
    if (!IsKeyOurs()) {
        s_tLabelKey = {};
    } else if (!bAlways && IsOverlayOpen()) {
        s_tLabelKey.bHeld = false;  // the game doesn't tell of a key let go there
    }
    const bool bKey = s_tLabelKey.Step(GetFocus() != nullptr);
    const bool bHeld = bDown || s_tLabelKey.bHeld;
    const bool bAlive = bPlaying && !IsDying(UNIT::Player::GetPlayerUnitUI());
    const Pad::LabelsState eState = s_tLabelSteps.Step(
        {bKey != bButton, bHeld, bAlways, tSettings.eLootFilter != kFilterOff, bAlive, Pad::NowMs()}, &tSettings.bLabelsShown);
    Pad::SetLabelsState(eState);
    if (tSettings.bLabelsShown != bWasShown) {
        Pad::SaveSettings(tSettings);
    }

    if (!IsKeyOurs()) {
        if (bFlag == kShownAlways || (Pad::IsReleased(tIntent, Pad::kCmdItemLabels) && !bDown)) {
            CmdReleaseHoldAltAndClearSelection();
        }
        if (bDown && !AreLabelsShown()) {
            CmdSetHoldAlt();
        }
        return;
    }

    const bool bShow = bPlaying && eState != Pad::kLabelsOff && !IsOverlayOpen() && UI::Path::DrawGetTypeOfBorder() != 3;
    const BOOL bWanted = !bAlways && bHeld ? TRUE : kShownAlways;
    if (!bShow) {
        if (AreLabelsShown()) {
            CmdReleaseHoldAltAndClearSelection();
        }
    } else if (bFlag != bWanted) {
        if (!bFlag || bAlways) {
            CmdSetHoldAlt();
        }
        bFlag = bFlag ? bWanted : 0;  // the game refuses it to the dead
    }
}

bool AreLabelsShown() {
    return UI::ui::GetUIFlag(UI_HOLDALT) != 0;
}

}  // namespace D2Client::Input

#endif  // !defined(_WIN32) && D2_BACKEND_POSIX
