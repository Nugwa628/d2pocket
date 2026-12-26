// Win32Posix: the Controls screen, which shows what the pad's buttons or the touch controls do.
#include "Source/StormMac/Win32Posix/UserInternal.h"

#if !defined(_WIN32) && D2_BACKEND_POSIX

#include <stdio.h>

namespace Win32Posix {

namespace {

using namespace Pad;

struct Screen {
    bool bOpen;
    ControlsResult eAsked;  // by a tap or a key, for the next step
};

Screen s_tScreen;

bool ShowsPad() {
    const OverlayView eView = ForcedOverlay();
    return eView == kOverlayControlsPad || (eView != kOverlayControlsTouch && IsPadConnected());
}

// The game's touch controls at their places now; none when they are switched off.
int ListGameControls(const TouchLayout& tLayout, TouchControl* pControls, int nMax) {
    static TouchLogic* s_pLogic = CreateTouchLogic();
    if (!GetSettings().bTouchControls) {
        return 0;
    }
    SetTouchLayout(s_pLogic, tLayout);
    Intent tIntent;
    TouchPointer tPointer;
    StepTouchLogic(s_pLogic, kContextGame, NowMs(), &tIntent, &tPointer);
    return ListTouchControls(s_pLogic, pControls, nMax);
}

struct Shown {
    ControlsPage tPage;
    TouchControl aControls[kMaxTouchControls];
    int nControls;
    bool bPad;
};

bool BuildPage(Shown* pShown) {
    TouchLayout tLayout;
    if (!GetTouchLayout(&tLayout)) {
        return false;
    }
    const PageView tView = {tLayout.nWindowWidth, tLayout.nWindowHeight, tLayout.rcSafe, &OverlayTextWidth};
    pShown->bPad = ShowsPad();
    pShown->nControls = pShown->bPad ? 0 : ListGameControls(tLayout, pShown->aControls, kMaxTouchControls);
    if (!pShown->bPad) {
        LayoutTouchPage(tView, tLayout.rcPicture, GetSettings(), pShown->aControls, pShown->nControls, &pShown->tPage);
        return true;
    }
    char aszNames[kPadButtonCount][16];
    for (int i = 0; i < kPadButtonCount; i++) {
        ButtonLabel tLabel;
        GetButtonLabel((PadButton)i, &tLabel);
        const char* szName = tLabel.eShape == kLabelPsCross      ? "Cross"
                             : tLabel.eShape == kLabelPsCircle   ? "Circle"
                             : tLabel.eShape == kLabelPsSquare   ? "Square"
                             : tLabel.eShape == kLabelPsTriangle ? "Triangle"
                             : i >= kPadUp                       ? ButtonName((PadButton)i)
                                                                 : tLabel.szText;
        snprintf(aszNames[i], sizeof(aszNames[i]), "%s", szName);
    }
    LayoutPadPage(tView, GetSettings(), aszNames, &pShown->tPage);
    return true;
}

Shown s_tShown;

}  // namespace

void DrawControlsScreen(SDL_Renderer* pRenderer) {
    if (BuildPage(&s_tShown)) {
        DrawControlsPage(pRenderer, s_tShown.tPage, s_tShown.aControls, s_tShown.nControls, !s_tShown.bPad);
    }
}

namespace Pad {

// Lets go of all that is held on both sides of the screen, as the setup screen does.
static void LetGo() {
    ResetPad();
    ResetTouch();
    ReleasePointer();
}

void OpenControlsScreen() {
    s_tScreen = {};
    s_tScreen.bOpen = true;
    LetGo();
}

void CloseControlsScreen() {
    if (s_tScreen.bOpen) {
        s_tScreen.bOpen = false;
        LetGo();
    }
}

bool IsControlsScreenOpen() {
    return s_tScreen.bOpen;
}

ControlsResult StepControlsScreen(const Intent& tIntent) {
    if (s_tScreen.eAsked != kControlsStay) {
        return s_tScreen.eAsked;
    }
    if (!IsPadConnected() && !IsTouchInUse()) {
        return kControlsClose;  // the pad left, and there is nothing else to show
    }
    if (IsPressed(tIntent, kCmdMenuBack) || IsPressed(tIntent, kCmdMenuClose)) {
        return kControlsClose;
    }
    return IsPressed(tIntent, kCmdMenuShift) || IsPressed(tIntent, kCmdMenuRemap) ? kControlsChange : kControlsStay;
}

void TapControlsScreen(float fX, float fY) {
    if (!s_tScreen.bOpen || !BuildPage(&s_tShown)) {
        return;
    }
    if (IsInRect(s_tShown.tPage.rcClose, fX, fY)) {
        s_tScreen.eAsked = kControlsClose;
    } else if (IsInRect(s_tShown.tPage.rcChange, fX, fY)) {
        s_tScreen.eAsked = kControlsChange;
    }
}

bool IsSameControlsControl(float fAX, float fAY, float fBX, float fBY) {
    if (!s_tScreen.bOpen || !BuildPage(&s_tShown)) {
        return false;
    }
    const auto& rcClose = s_tShown.tPage.rcClose;
    const auto& rcChange = s_tShown.tPage.rcChange;
    return (IsInRect(rcClose, fAX, fAY) && IsInRect(rcClose, fBX, fBY)) || (IsInRect(rcChange, fAX, fAY) && IsInRect(rcChange, fBX, fBY));
}

void LeaveControlsScreen() {
    s_tScreen.eAsked = kControlsClose;
}

}  // namespace Pad

}  // namespace Win32Posix

#endif  // !defined(_WIN32) && D2_BACKEND_POSIX
