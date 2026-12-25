// Item labels.
#include "Source/D2Client/Input/PadGame.h"

#if !defined(_WIN32) && D2_BACKEND_POSIX

#include "Source/D2Client/D2Client.globals.h"
#include "Source/D2Client/D2ClientRoot.h"
#include "Source/D2Client/Input/LabelFlip.h"
#include "Source/D2Client/UI/CmdTbl.data.h"
#include "Source/D2Client/UI/Path.h"
#include "Source/D2Client/UI/ui.h"
#include "Source/D2Headers/d2_enums.h"

namespace D2Client::Input {

namespace {

// Not the game's 1, which counts as an open panel: Esc would only hide the labels.
constexpr BOOL kShownAlways = 2;

LabelButton s_tLabelButton;
LabelKey s_tLabelKey;
bool s_bWasHoldMode = false;

void __stdcall OnLabelKeyDown() {
    if (AreLabelsAlways()) {
        s_tLabelKey.Down();
    } else {
        CmdSetHoldAlt();
    }
}

void __stdcall OnLabelKeyUp() {
    if (AreLabelsAlways()) {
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
    return Pad::GetSettings().bLabelToggle;
}

void StepLabels(const Pad::Intent& tIntent, bool bPlaying) {
    HookLabelKey();
    BOOL& bFlag = UI::Draw::GFX_bShowUIFlag.AltShowItems;
    bool bFlip = s_tLabelButton.Step(tIntent);
    if (!AreLabelsAlways()) {
        s_bWasHoldMode = true;
        const bool bDown = Pad::IsDown(tIntent, Pad::kCmdItemLabels);
        if (bFlag == kShownAlways || (Pad::IsReleased(tIntent, Pad::kCmdItemLabels) && !bDown)) {
            CmdReleaseHoldAltAndClearSelection();
        }
        if (bDown && !AreLabelsShown()) {
            CmdSetHoldAlt();
        }
        return;
    }

    bFlip = s_tLabelKey.Step(GetFocus() != nullptr) != bFlip;
    Pad::Settings tSettings = Pad::GetSettings();
    if (bFlip || (s_bWasHoldMode && !tSettings.bLabelsShown)) {  // chosen in the options again, the names come back
        tSettings.bLabelsShown = !tSettings.bLabelsShown;
        Pad::SaveSettings(tSettings);
    }
    s_bWasHoldMode = false;

    const bool bShow = bPlaying && tSettings.bLabelsShown && !IsOverlayOpen() && UI::Path::DrawGetTypeOfBorder() != 3;
    if (!bShow) {
        if (AreLabelsShown()) {
            CmdReleaseHoldAltAndClearSelection();
        }
    } else if (bFlag != kShownAlways) {
        CmdSetHoldAlt();
        bFlag = bFlag ? kShownAlways : 0;  // the game refuses it to the dead
    }
}

bool AreLabelsShown() {
    return UI::ui::GetUIFlag(UI_HOLDALT) != 0;
}

}  // namespace D2Client::Input

#endif  // !defined(_WIN32) && D2_BACKEND_POSIX
