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

// An open pad as its handled events have it. SDL's own state runs ahead of them: a step would take edges too early.
struct OpenedPad {
    SDL_Gamepad* pGamepad;  // NULL: the slot is free
    SDL_JoystickID nId;
    uint32_t nButtons;  // ButtonBit mask, as PadRaw's
    float afAxes[Pad::kPadAxisCount];
    uint32_t nStaleAxes;  // PadAxis mask: no report since a ResetPad, so read as at rest
};

// The axes of each stick and trigger, and the buttons they make.
struct AxisControl {
    uint32_t nAxes;  // PadAxis mask
    uint32_t nButtons;
};
constexpr AxisControl kAxisControls[] = {
    {1u << Pad::kAxisLeftX | 1u << Pad::kAxisLeftY,
     Pad::ButtonBit(Pad::kPadLeftStickUp) | Pad::ButtonBit(Pad::kPadLeftStickDown) |
         Pad::ButtonBit(Pad::kPadLeftStickLeft) | Pad::ButtonBit(Pad::kPadLeftStickRight)},
    {1u << Pad::kAxisRightX | 1u << Pad::kAxisRightY,
     Pad::ButtonBit(Pad::kPadRightStickUp) | Pad::ButtonBit(Pad::kPadRightStickDown) |
         Pad::ButtonBit(Pad::kPadRightStickLeft) | Pad::ButtonBit(Pad::kPadRightStickRight)},
    {1u << Pad::kAxisLeftTrigger, Pad::ButtonBit(Pad::kPadLT)},
    {1u << Pad::kAxisRightTrigger, Pad::ButtonBit(Pad::kPadRT)},
};

Pad::InputDevice s_eDevice = Pad::kDeviceMouse;
Pad::Context s_eContext = Pad::kContextMenu;
Pad::InputDevice s_eLastDevice = Pad::kDeviceMouse;  // of the last ReadIntent
uint64_t s_nHeld;                                    // the nDown it gave, released when the device changes
OpenedPad s_aPads[16];
OpenedPad* s_pPad;  // the active one
uint32_t s_nTapped;  // buttons pressed since the last step, so a tap that is over before the step still counts
uint32_t s_nBlocked;                                 // down at a ResetPad: no commands until seen up again
uint32_t s_nWas;                                     // the active pad's buttons at the last step: they let go lower than they press
uint32_t s_nSeen;                                    // of those the ones the step gave: the blocked and the pressed again left out
uint32_t s_nLifted;                                  // of those and the blocked ones: let go since that step

bool s_bMenuSecond;

Pad::CaptureResult s_eCapture = Pad::kCaptureOff;  // kCaptureCancelled: not yet reported
Pad::CaptureState s_tCapture;
Pad::Context s_eCaptureContext;

Pad::PadLogic* Logic() {
    static Pad::PadLogic* pLogic = Pad::CreatePadLogic();
    return pLogic;
}

OpenedPad* FindPad(SDL_JoystickID nId) {
    for (OpenedPad& t : s_aPads) {
        if (t.pGamepad && t.nId == nId) {
            return &t;
        }
    }
    return nullptr;
}

void ReadRaw(const OpenedPad* pPad, Pad::PadRaw* pRaw) {
    *pRaw = {};
    if (!pPad) {
        return;
    }
    pRaw->bConnected = true;
    pRaw->nButtons = pPad->nButtons;
    for (int i = 0; i < Pad::kPadAxisCount; i++) {
        pRaw->afAxes[i] = pPad->nStaleAxes & (1u << i) ? 0.0f : pPad->afAxes[i];
    }
}

// The buttons of the sticks and triggers that are read as at rest without having been seen there.
uint32_t StaleButtons(const OpenedPad* pPad) {
    uint32_t nButtons = 0;
    for (const AxisControl& t : kAxisControls) {
        if (pPad && (pPad->nStaleAxes & t.nAxes)) {
            nButtons |= t.nButtons;
        }
    }
    return nButtons;
}

// Every reader of a pad's buttons comes through here, so that they agree on what is still held.
Pad::PadState Normalize(const OpenedPad* pPad) {
    Pad::PadRaw tRaw;
    ReadRaw(pPad, &tRaw);
    Pad::PadState tState = {};
    Pad::NormalizePad(tRaw, Pad::GetSettings(), &tState, pPad == s_pPad ? s_nWas : 0u);
    return tState;
}

// A button down, a trigger past its point or a stick past its dead zone.
bool IsHeld(const Pad::PadState& t) {
    return t.nButtons || t.fLeftX != 0.0f || t.fLeftY != 0.0f || t.fRightX != 0.0f || t.fRightY != 0.0f;
}

bool IsPadHeld() {
    return s_pPad && IsHeld(Normalize(s_pPad));
}

// A finger on a control. A latched one alone keeps no other device out.
bool IsTouchHeld() {
    Pad::TouchControl aControls[Pad::kMaxTouchControls];
    int nControls = Pad::GetTouchControls(aControls, Pad::kMaxTouchControls);
    for (int i = 0; i < nControls; i++) {
        if (aControls[i].bFinger) {
            return true;
        }
    }
    return false;
}

// Buttons let go. The first time since a step, the taps noted until now are older than that: the step had those down.
void NoteLift(uint32_t nButtons) {
    s_nWas &= ~nButtons;
    nButtons &= s_nSeen | s_nBlocked;
    s_nTapped &= ~(nButtons & ~s_nLifted);
    s_nLifted |= nButtons;
}

// The active pad's state for one step: the taps included, what was down at a ResetPad left out.
Pad::PadState TakeState() {
    Pad::PadState tState = Normalize(s_pPad);
    s_nWas = tState.nButtons | s_nTapped;
    // Let go and down again: up in this step and down in the next, so that neither edge is lost.
    const uint32_t nAgain = s_nLifted & (tState.nButtons | s_nTapped);
    s_nBlocked &= (tState.nButtons | s_nTapped | StaleButtons(s_pPad)) & ~s_nLifted;
    tState.nButtons = (tState.nButtons | s_nTapped) & ~nAgain & ~s_nBlocked;
    s_nTapped = nAgain;
    s_nLifted = 0;
    s_nSeen = tState.nButtons;
    return tState;
}

// A new pad is at rest here, whatever is down on it: that shows with its next event, and nothing acts by itself.
void OpenPad(SDL_JoystickID nId) {
    if (FindPad(nId)) {
        return;  // already open: a second open would need a second close
    }
    for (OpenedPad& t : s_aPads) {
        if (t.pGamepad) {
            continue;
        }
        SDL_Gamepad* pGamepad = SDL_OpenGamepad(nId);
        if (!pGamepad) {
            fprintf(stderr, "Win32Posix: SDL_OpenGamepad: %s\n", SDL_GetError());
            return;
        }
        t = {pGamepad, nId};
        const char* szName = SDL_GetGamepadName(pGamepad);
        fprintf(stderr, "Win32Posix: gamepad connected: %s\n", szName ? szName : "?");
        return;
    }
    fprintf(stderr, "Win32Posix: too many gamepads, one is left closed\n");
}

void ClosePad(SDL_JoystickID nId) {
    OpenedPad* pPad = FindPad(nId);
    if (!pPad) {
        return;
    }
    if (pPad == s_pPad) {
        s_pPad = nullptr;
        s_nTapped = 0;
        s_nBlocked = 0;
        s_nWas = 0;
        s_nSeen = 0;
        s_nLifted = 0;
        Pad::ResetPadLogic(Logic());
        if (s_eCapture == Pad::kCaptureWaiting) {
            s_eCapture = Pad::kCaptureCancelled;
        }
        if (s_eDevice == Pad::kDevicePad) {
            s_eDevice = Pad::kDeviceMouse;
        }
    }
    fprintf(stderr, "Win32Posix: gamepad disconnected\n");
    SDL_CloseGamepad(pPad->pGamepad);
    *pPad = {};
}

// A new mapping can send a held button's release under another name: the pad starts at rest again.
void RestPad(SDL_JoystickID nId) {
    if (OpenedPad* pPad = FindPad(nId)) {
        *pPad = {pPad->pGamepad, pPad->nId};
    }
}

Pad::PadButton FromSdl(Uint8 nButton) {
    for (const ButtonMap& t : kButtons) {
        if (t.eSdl == nButton) {
            return t.ePad;
        }
    }
    return Pad::kPadNone;
}

void OnButton(const SDL_GamepadButtonEvent& tButton) {
    OpenedPad* pPad = FindPad(tButton.which);
    const uint32_t nBit = Pad::ButtonBit(FromSdl(tButton.button));  // 0 for one we have no name for
    if (!pPad || !nBit) {
        return;
    }
    if (!tButton.down) {
        pPad->nButtons &= ~nBit;
        if (pPad == s_pPad) {
            NoteLift(nBit);
        }
        return;
    }
    pPad->nButtons |= nBit;
    if (s_pPad && pPad != s_pPad) {
        return;
    }
    s_pPad = pPad;
    s_nTapped |= nBit;
    Pad::NoteDeviceUse(Pad::kDevicePad);
}

void OnAxisMotion(const SDL_GamepadAxisEvent& tAxis) {
    OpenedPad* pPad = FindPad(tAxis.which);
    if (!pPad || tAxis.axis >= Pad::kPadAxisCount) {
        return;
    }
    pPad->afAxes[tAxis.axis] = SDL_clamp(tAxis.value / 32767.0f, -1.0f, 1.0f);
    // A report of either axis speaks for the whole stick: SDL sends none for one that did not move.
    uint32_t nReported = 0;
    for (const AxisControl& t : kAxisControls) {
        if (t.nAxes & (1u << tAxis.axis)) {
            pPad->nStaleAxes &= ~t.nAxes;
            nReported = t.nButtons;
        }
    }
    if (s_pPad && pPad != s_pPad) {
        return;
    }
    Pad::PadState tState = Normalize(pPad);
    // Triggers only, here and for the taps: between a stick's two axes it points elsewhere.
    constexpr uint32_t kTriggers = Pad::ButtonBit(Pad::kPadLT) | Pad::ButtonBit(Pad::kPadRT);
    if (pPad == s_pPad) {
        NoteLift(nReported & kTriggers & ~tState.nButtons);
    }
    // A pad takes over with a clear push, one that counts as a button: drift does not.
    if (s_pPad ? IsHeld(tState) : tState.nButtons != 0) {
        s_pPad = pPad;
        s_nTapped |= tState.nButtons & kTriggers;  // one let go before the step still counts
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
    case SDL_EVENT_GAMEPAD_REMAPPED:
        RestPad(tEvent.gdevice.which);
        break;
    case SDL_EVENT_GAMEPAD_BUTTON_DOWN:
    case SDL_EVENT_GAMEPAD_BUTTON_UP:
        OnButton(tEvent.gbutton);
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
    if (s_eDevice == kDeviceTouch) {
        ResetTouch();  // a latched control must not wait for the fingers to come back
    }
    s_eDevice = eDevice;
}

Context CurrentContext() {
    return s_eContext;
}

bool IsPadConnected() {
    for (const OpenedPad& t : s_aPads) {
        if (t.pGamepad) {
            return true;
        }
    }
    return false;
}

void GetPadRaw(PadRaw* pRaw) {
    ReadRaw(s_pPad, pRaw);
}

bool GetAimStick(float* pfX, float* pfY) {
    if (!s_pPad) {
        return false;
    }
    OpenedPad tPad = *s_pPad;
    tPad.nStaleAxes = 0;
    PadRaw tRaw;
    ReadRaw(&tPad, &tRaw);
    PadState tState = {};
    NormalizePad(tRaw, GetSettings(), &tState);
    *pfX = GetSettings().bSwapSticks ? tState.fLeftX : tState.fRightX;
    *pfY = GetSettings().bSwapSticks ? tState.fLeftY : tState.fRightY;
    return true;
}

void ReadPadIntent(Context eContext, uint64_t nNowMs, Intent* pIntent) {
    PadState tState = {};
    if (s_eCapture != kCaptureWaiting) {
        tState = TakeState();
    }
    StepPadLogic(Logic(), tState, GetSettings(), eContext, nNowMs, pIntent, s_bMenuSecond);
    s_bMenuSecond = false;
}

void UseMenuSecond() {
    s_bMenuSecond = true;
}

bool ReadIntent(Context eContext, uint64_t nNowMs, Intent* pIntent) {
    const InputDevice eDevice = s_eDevice;
    const bool bNewDevice = eDevice != s_eLastDevice;
    if (bNewDevice || eContext != s_eContext) {
        ReleasePointer();
    }
    const InputDevice eOldDevice = s_eLastDevice;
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
        // The old device's button may have gone up in this very step: that one was let go.
        const Intent tOld = eOldDevice == kDevicePad ? tPad : eOldDevice == kDeviceTouch ? tTouch : Intent{};
        pIntent->nReleased |= s_nHeld;
        pIntent->nCancelled |= s_nHeld & ~(tOld.nReleased & ~tOld.nCancelled);
    }
    s_nHeld = pIntent->nDown;
    return pIntent->nDown || pIntent->nPressed || pIntent->nReleased || pIntent->nPressedOther ||
           pIntent->fMoveX != 0.0f || pIntent->fMoveY != 0.0f || pIntent->fAimX != 0.0f || pIntent->fAimY != 0.0f;
}

void ResetPad() {
    s_nTapped = 0;
    // The logic blocks only what a step has shown it, and a capture shows it nothing.
    s_nBlocked = Normalize(s_pPad).nButtons | (s_nBlocked & StaleButtons(s_pPad));
    s_nWas = 0;
    s_nLifted &= ~s_nBlocked;  // down now: an earlier release does not free it
    // No input may follow for a while, and a stick let go in that time would keep its tilt.
    for (OpenedPad& t : s_aPads) {
        t.nStaleAxes = (1u << kPadAxisCount) - 1u;
    }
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
    switch (SDL_GetGamepadButtonLabel(s_pPad->pGamepad, kButtons[eButton].eSdl)) {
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
