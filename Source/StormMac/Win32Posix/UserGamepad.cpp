// Win32Posix: SDL gamepads, the device last used, and the intent the game reads.
#include "Source/StormMac/Win32Posix/UserInternal.h"

#if !defined(_WIN32) && D2_BACKEND_POSIX

#include <stdio.h>

namespace Win32Posix {

namespace {

// SDL's buttons for ours; the face buttons come first, in PadButton's order.
struct ButtonMap {
    SDL_GamepadButton eSdl;
    Pad::PadButton ePad;
};
constexpr ButtonMap kButtons[] = {
    {SDL_GAMEPAD_BUTTON_SOUTH, Pad::kPadA},
    {SDL_GAMEPAD_BUTTON_EAST, Pad::kPadB},
    {SDL_GAMEPAD_BUTTON_WEST, Pad::kPadX},
    {SDL_GAMEPAD_BUTTON_NORTH, Pad::kPadY},
    {SDL_GAMEPAD_BUTTON_LEFT_SHOULDER, Pad::kPadLB},
    {SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER, Pad::kPadRB},
    {SDL_GAMEPAD_BUTTON_BACK, Pad::kPadView},
    {SDL_GAMEPAD_BUTTON_START, Pad::kPadMenu},
    {SDL_GAMEPAD_BUTTON_LEFT_STICK, Pad::kPadL3},
    {SDL_GAMEPAD_BUTTON_RIGHT_STICK, Pad::kPadR3},
    {SDL_GAMEPAD_BUTTON_DPAD_UP, Pad::kPadUp},
    {SDL_GAMEPAD_BUTTON_DPAD_DOWN, Pad::kPadDown},
    {SDL_GAMEPAD_BUTTON_DPAD_LEFT, Pad::kPadLeft},
    {SDL_GAMEPAD_BUTTON_DPAD_RIGHT, Pad::kPadRight},
    {SDL_GAMEPAD_BUTTON_RIGHT_PADDLE1, Pad::kPadPaddle1},
    {SDL_GAMEPAD_BUTTON_LEFT_PADDLE1, Pad::kPadPaddle2},
    {SDL_GAMEPAD_BUTTON_RIGHT_PADDLE2, Pad::kPadPaddle3},
    {SDL_GAMEPAD_BUTTON_LEFT_PADDLE2, Pad::kPadPaddle4},
};

static_assert((int)SDL_GAMEPAD_AXIS_LEFTX == Pad::kAxisLeftX && (int)SDL_GAMEPAD_AXIS_RIGHTY == Pad::kAxisRightY &&
              (int)SDL_GAMEPAD_AXIS_RIGHT_TRIGGER == Pad::kAxisRightTrigger);

Pad::InputDevice s_eDevice = Pad::kDeviceMouse;
Pad::Context s_eContext = Pad::kContextMenu;
Pad::InputDevice s_eLastDevice = Pad::kDeviceMouse;  // of the last ReadIntent
uint64_t s_nHeld;                                    // the nDown it gave, released when the device changes
SDL_Gamepad* s_pPad;                                 // the active pad
uint32_t s_nTapped;  // buttons pressed since the last step, so a tap that is over before the step still counts
uint32_t s_nBlocked;                                 // down at a ResetPad: no commands until up again

Pad::CaptureResult s_eCapture = Pad::kCaptureOff;  // kCaptureCancelled: not yet reported
Pad::CaptureState s_tCapture;
Pad::Context s_eCaptureContext;

Pad::PadLogic* Logic() {
    static Pad::PadLogic* pLogic = Pad::CreatePadLogic();
    return pLogic;
}

void ReadRaw(SDL_Gamepad* pPad, Pad::PadRaw* pRaw) {
    *pRaw = {};
    if (!pPad) {
        return;
    }
    pRaw->bConnected = true;
    for (const ButtonMap& t : kButtons) {
        if (SDL_GetGamepadButton(pPad, t.eSdl)) {
            pRaw->nButtons |= Pad::ButtonBit(t.ePad);
        }
    }
    for (int i = 0; i < Pad::kPadAxisCount; i++) {
        pRaw->afAxes[i] = SDL_clamp(SDL_GetGamepadAxis(pPad, (SDL_GamepadAxis)i) / 32767.0f, -1.0f, 1.0f);
    }
}

Pad::PadState Normalize(const Pad::PadRaw& tRaw) {
    Pad::PadState tState = {};
    Pad::NormalizePad(tRaw, Pad::GetSettings(), &tState);
    return tState;
}

// A button down, a trigger past its point or a stick past its dead zone.
bool IsHeld(const Pad::PadState& t) {
    return t.nButtons || t.fLeftX != 0.0f || t.fLeftY != 0.0f || t.fRightX != 0.0f || t.fRightY != 0.0f;
}

bool IsPadHeld() {
    Pad::PadRaw tRaw;
    ReadRaw(s_pPad, &tRaw);
    return s_pPad && IsHeld(Normalize(tRaw));
}

bool IsTouchHeld() {
    Pad::TouchControl aControls[Pad::kMaxTouchControls];
    int nControls = Pad::GetTouchControls(aControls, Pad::kMaxTouchControls);
    for (int i = 0; i < nControls; i++) {
        if (aControls[i].bPressed) {
            return true;
        }
    }
    return false;
}

// The active pad's state for one step, the taps included.
Pad::PadState TakeState() {
    Pad::PadRaw tRaw;
    ReadRaw(s_pPad, &tRaw);
    tRaw.nButtons |= s_nTapped;
    s_nTapped = 0;
    return Normalize(tRaw);
}

void OpenPad(SDL_JoystickID nId) {
    if (SDL_GetGamepadFromID(nId)) {
        return;  // already open: a second open would need a second close
    }
    SDL_Gamepad* pPad = SDL_OpenGamepad(nId);
    if (!pPad) {
        fprintf(stderr, "Win32Posix: SDL_OpenGamepad: %s\n", SDL_GetError());
        return;
    }
    const char* szName = SDL_GetGamepadName(pPad);
    fprintf(stderr, "Win32Posix: gamepad connected: %s\n", szName ? szName : "?");
}

void ClosePad(SDL_JoystickID nId) {
    SDL_Gamepad* pPad = SDL_GetGamepadFromID(nId);
    if (!pPad) {
        return;
    }
    if (pPad == s_pPad) {
        s_pPad = nullptr;
        s_nTapped = 0;
        s_nBlocked = 0;
        Pad::ResetPadLogic(Logic());
        if (s_eCapture == Pad::kCaptureWaiting) {
            s_eCapture = Pad::kCaptureCancelled;
        }
        if (s_eDevice == Pad::kDevicePad) {
            s_eDevice = Pad::kDeviceMouse;
        }
    }
    fprintf(stderr, "Win32Posix: gamepad disconnected\n");
    SDL_CloseGamepad(pPad);
}

void OnButtonDown(const SDL_GamepadButtonEvent& tButton) {
    for (const ButtonMap& t : kButtons) {
        if (t.eSdl != tButton.button) {
            continue;
        }
        SDL_Gamepad* pPad = SDL_GetGamepadFromID(tButton.which);
        if (!pPad || (s_pPad && pPad != s_pPad)) {
            return;
        }
        s_pPad = pPad;
        s_nTapped |= Pad::ButtonBit(t.ePad);
        Pad::NoteDeviceUse(Pad::kDevicePad);
        return;
    }
}

void OnAxisMotion(const SDL_GamepadAxisEvent& tAxis) {
    SDL_Gamepad* pPad = SDL_GetGamepadFromID(tAxis.which);
    if (!pPad || (s_pPad && pPad != s_pPad)) {
        return;
    }
    Pad::PadRaw tRaw;
    ReadRaw(pPad, &tRaw);
    Pad::PadState tState = Normalize(tRaw);
    // A pad takes over with a clear push, one that counts as a button: drift does not.
    if (s_pPad ? IsHeld(tState) : tState.nButtons != 0) {
        s_pPad = pPad;
        Pad::NoteDeviceUse(Pad::kDevicePad);
    }
}

}  // namespace

void OnSdlGamepad(const SDL_Event& tEvent) {
    switch (tEvent.type) {
    case SDL_EVENT_GAMEPAD_ADDED:
        OpenPad(tEvent.gdevice.which);
        break;
    case SDL_EVENT_GAMEPAD_REMOVED:
        ClosePad(tEvent.gdevice.which);
        break;
    case SDL_EVENT_GAMEPAD_BUTTON_DOWN:
        OnButtonDown(tEvent.gbutton);
        break;
    case SDL_EVENT_GAMEPAD_AXIS_MOTION:
        OnAxisMotion(tEvent.gaxis);
        break;
    default:
        break;
    }
}

namespace Pad {

uint64_t NowMs() {
    return SDL_GetTicks();
}

InputDevice ActiveDevice() {
    return s_eDevice;
}

void NoteDeviceUse(InputDevice eDevice) {
    if (eDevice == s_eDevice || (eDevice != kDevicePad && IsPadHeld()) || (eDevice != kDeviceTouch && IsTouchHeld())) {
        return;
    }
    s_eDevice = eDevice;
}

Context CurrentContext() {
    return s_eContext;
}

bool IsPadConnected() {
    return SDL_HasGamepad();
}

void GetPadRaw(PadRaw* pRaw) {
    ReadRaw(s_pPad, pRaw);
}

void ReadPadIntent(Context eContext, uint64_t nNowMs, Intent* pIntent) {
    PadState tState = {};
    if (s_eCapture != kCaptureWaiting) {
        tState = TakeState();
        s_nBlocked &= tState.nButtons;
        tState.nButtons &= ~s_nBlocked;
    }
    StepPadLogic(Logic(), tState, GetSettings(), eContext, nNowMs, pIntent);
}

bool ReadIntent(Context eContext, uint64_t nNowMs, Intent* pIntent) {
    const InputDevice eDevice = s_eDevice;
    const bool bNewDevice = eDevice != s_eLastDevice;
    if (bNewDevice || eContext != s_eContext) {
        ReleasePointer();
    }
    s_eContext = eContext;
    s_eLastDevice = eDevice;

    // Both are stepped whichever is active, so neither keeps old edges for later.
    Intent tPad, tTouch;
    ReadPadIntent(eContext, nNowMs, &tPad);
    ReadTouchIntent(eContext, nNowMs, &tTouch);
    *pIntent = {};
    if (eDevice == kDevicePad) {
        *pIntent = tPad;
    } else if (eDevice == kDeviceTouch) {
        *pIntent = tTouch;
    }
    pIntent->eDevice = eDevice;
    pIntent->eContext = eContext;
    if (bNewDevice) {
        pIntent->nReleased |= s_nHeld;
    }
    s_nHeld = pIntent->nDown;
    return pIntent->nDown || pIntent->nPressed || pIntent->nReleased || pIntent->nPressedOther ||
           pIntent->fMoveX != 0.0f || pIntent->fMoveY != 0.0f || pIntent->fAimX != 0.0f || pIntent->fAimY != 0.0f;
}

void ResetPad() {
    s_nTapped = 0;
    // The logic blocks only what a step has shown it, and a capture shows it nothing.
    PadRaw tRaw;
    ReadRaw(s_pPad, &tRaw);
    s_nBlocked = Normalize(tRaw).nButtons;
    ResetPadLogic(Logic());
}

void StartCapture(Context eContext) {
    ResetPad();
    s_tCapture = {};
    s_eCaptureContext = eContext;
    s_eCapture = kCaptureWaiting;
}

CaptureResult PollCapture(Binding* pBinding) {
    CaptureResult eResult = s_eCapture;
    // With no pad used yet there is none to have left: wait for one.
    if (eResult == kCaptureWaiting && s_pPad) {
        eResult = StepCapture(&s_tCapture, TakeState(), GetSettings(), s_eCaptureContext, pBinding);
        if (eResult != kCaptureWaiting) {
            ResetPad();  // the chosen button is still down: it must not act as a command
        }
    }
    s_eCapture = eResult == kCaptureWaiting ? kCaptureWaiting : kCaptureOff;
    return eResult;
}

void CancelCapture() {
    if (s_eCapture == kCaptureWaiting) {
        ResetPad();
    }
    s_eCapture = kCaptureOff;
}

void GetButtonLabel(PadButton eButton, ButtonLabel* pLabel) {
    // An Xbox pad's, in PadButton's order.
    static constexpr ButtonLabel kXbox[kPadButtonCount] = {
        {kLabelCircle, kDirNone, "A"},  {kLabelCircle, kDirNone, "B"},  {kLabelCircle, kDirNone, "X"},
        {kLabelCircle, kDirNone, "Y"},  {kLabelBar, kDirNone, "LB"},    {kLabelBar, kDirNone, "RB"},
        {kLabelBar, kDirNone, "LT"},    {kLabelBar, kDirNone, "RT"},    {kLabelBar, kDirNone, "View"},
        {kLabelBar, kDirNone, "Menu"},  {kLabelStick, kDirNone, "L3"},  {kLabelStick, kDirNone, "R3"},
        {kLabelCross, kDirUp, ""},      {kLabelCross, kDirDown, ""},    {kLabelCross, kDirLeft, ""},
        {kLabelCross, kDirRight, ""},   {kLabelBar, kDirNone, "P1"},    {kLabelBar, kDirNone, "P2"},
        {kLabelBar, kDirNone, "P3"},    {kLabelBar, kDirNone, "P4"},    {kLabelStick, kDirUp, "L"},
        {kLabelStick, kDirDown, "L"},   {kLabelStick, kDirLeft, "L"},   {kLabelStick, kDirRight, "L"},
        {kLabelStick, kDirUp, "R"},     {kLabelStick, kDirDown, "R"},   {kLabelStick, kDirLeft, "R"},
        {kLabelStick, kDirRight, "R"},
    };
    *pLabel = {};
    if (eButton >= kPadButtonCount) {
        return;
    }
    *pLabel = kXbox[eButton];
    if (!s_pPad || eButton > kPadY) {
        return;
    }
    switch (SDL_GetGamepadButtonLabel(s_pPad, kButtons[eButton].eSdl)) {
    case SDL_GAMEPAD_BUTTON_LABEL_A:
        *pLabel = kXbox[kPadA];
        break;
    case SDL_GAMEPAD_BUTTON_LABEL_B:
        *pLabel = kXbox[kPadB];
        break;
    case SDL_GAMEPAD_BUTTON_LABEL_X:
        *pLabel = kXbox[kPadX];
        break;
    case SDL_GAMEPAD_BUTTON_LABEL_Y:
        *pLabel = kXbox[kPadY];
        break;
    case SDL_GAMEPAD_BUTTON_LABEL_CROSS:
        *pLabel = {kLabelPsCross, kDirNone, ""};
        break;
    case SDL_GAMEPAD_BUTTON_LABEL_CIRCLE:
        *pLabel = {kLabelPsCircle, kDirNone, ""};
        break;
    case SDL_GAMEPAD_BUTTON_LABEL_SQUARE:
        *pLabel = {kLabelPsSquare, kDirNone, ""};
        break;
    case SDL_GAMEPAD_BUTTON_LABEL_TRIANGLE:
        *pLabel = {kLabelPsTriangle, kDirNone, ""};
        break;
    default:
        break;
    }
}

}  // namespace Pad

}  // namespace Win32Posix

#endif  // !defined(_WIN32) && D2_BACKEND_POSIX
