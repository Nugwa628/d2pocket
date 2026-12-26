// Win32Posix: the user layer's test. It opens a window, feeds SDL events into the pump and
// checks the WM_* messages that come out against Windows' packing, then the window procedures,
// timers, quit, the cross-thread SendMessageA, the display, the clipboard and the rectangles.
// Every message the window procedure sees is logged.
//
// Headless: SDL_VIDEODRIVER=dummy ./d2_user_test (offscreen needs EGL for any window)
// Live:     ./d2_user_test --live   (a real window; type, click, resize, close it)
//
// Built as d2_user_test (cmake/mac-modern.cmake, cmake/linux-modern.cmake), on the kernel and the rest of the layer.
#if !defined(_WIN32) && D2_BACKEND_POSIX

#include <SDL3/SDL.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "Source/StormMac/Win32Posix/UserInternal.h"
#include "Source/StormMac/Win32Posix/Win32PosixMac.h"

// ---- the log ----

struct Logged {
    HWND hWnd;
    UINT uMsg;
    WPARAM wParam;
    LPARAM lParam;
};
static Logged s_aLog[1024];
static int s_nLog;
static bool s_bQuiet;
static int s_nFailures;
static int s_nChecks;

static const char* MessageName(UINT uMsg) {
    switch (uMsg) {
    case 0x0001: return "WM_CREATE";
    case 0x0002: return "WM_DESTROY";
    case 0x0003: return "WM_MOVE";
    case 0x0005: return "WM_SIZE";
    case 0x0006: return "WM_ACTIVATE";
    case 0x0007: return "WM_SETFOCUS";
    case 0x0008: return "WM_KILLFOCUS";
    case 0x000F: return "WM_PAINT";
    case 0x0010: return "WM_CLOSE";
    case 0x0012: return "WM_QUIT";
    case 0x0018: return "WM_SHOWWINDOW";
    case 0x001C: return "WM_ACTIVATEAPP";
    case 0x0081: return "WM_NCCREATE";
    case 0x0082: return "WM_NCDESTROY";
    case 0x0086: return "WM_NCACTIVATE";
    case 0x0100: return "WM_KEYDOWN";
    case 0x0101: return "WM_KEYUP";
    case 0x0102: return "WM_CHAR";
    case 0x0104: return "WM_SYSKEYDOWN";
    case 0x0105: return "WM_SYSKEYUP";
    case 0x0106: return "WM_SYSCHAR";
    case 0x0112: return "WM_SYSCOMMAND";
    case 0x0113: return "WM_TIMER";
    case 0x0200: return "WM_MOUSEMOVE";
    case 0x0201: return "WM_LBUTTONDOWN";
    case 0x0202: return "WM_LBUTTONUP";
    case 0x0203: return "WM_LBUTTONDBLCLK";
    case 0x0204: return "WM_RBUTTONDOWN";
    case 0x0205: return "WM_RBUTTONUP";
    case 0x0207: return "WM_MBUTTONDOWN";
    case 0x0208: return "WM_MBUTTONUP";
    case 0x020A: return "WM_MOUSEWHEEL";
    case 0x020B: return "WM_XBUTTONDOWN";
    case 0x020C: return "WM_XBUTTONUP";
    case 0x020E: return "WM_MOUSEHWHEEL";
    case 0x0215: return "WM_CAPTURECHANGED";
    case 0x02A3: return "WM_MOUSELEAVE";
    case 0x0401: return "WM_USER+1";
    default: return "WM_?";
    }
}

static void Check(bool bOk, const char* szWhat) {
    s_nChecks++;
    if (!bOk) {
        s_nFailures++;
        printf("FAIL %s\n", szWhat);
    }
}

static bool s_bCloseDestroys;

static LRESULT TestWndProc(HWND hWnd, UINT uMsg, WPARAM wParam, LPARAM lParam) {
    if (s_nLog < (int)SDL_arraysize(s_aLog)) {
        s_aLog[s_nLog++] = {hWnd, uMsg, wParam, lParam};
    }
    if (!s_bQuiet) {
        printf("  %-18s hwnd=%p wParam=0x%08llx lParam=0x%08llx\n", MessageName(uMsg), hWnd,
               (unsigned long long)wParam, (unsigned long long)(uint32_t)lParam);
    }
    switch (uMsg) {
    case 0x0010:  // WM_CLOSE: kept unless asked, so the test can go on
        if (s_bCloseDestroys) {
            DestroyWindow(hWnd);
        }
        return 0;
    case 0x0002:  // WM_DESTROY
        PostQuitMessage(0);
        return 0;
    case 0x0401:  // WM_USER+1
        return (LRESULT)(wParam * 2);
    }
    return DefWindowProcA(hWnd, uMsg, wParam, lParam);
}

// Pumps until the queue is empty, dispatching as the game's loops do.
static void Drain() {
    MSG tMsg;
    while (PeekMessageA(&tMsg, nullptr, 0, 0, PM_REMOVE)) {
        if (tMsg.message == 0x000F) {  // WM_PAINT: validate it so it is not returned again
            ValidateRect(tMsg.hwnd, nullptr);
            continue;
        }
        TranslateMessage(&tMsg);
        DispatchMessageA(&tMsg);
    }
}

static const Logged* Find(UINT uMsg, int nFrom = 0) {
    for (int i = nFrom; i < s_nLog; i++) {
        if (s_aLog[i].uMsg == uMsg) {
            return &s_aLog[i];
        }
    }
    return nullptr;
}

static void ExpectMsg(UINT uMsg, WPARAM wParam, uint32_t lParam, const char* szWhat) {
    const Logged* p = Find(uMsg);
    for (const Logged* q = p; q; q = Find(uMsg, (int)(q - s_aLog) + 1)) {
        if (q->wParam == wParam) {
            p = q;
            break;
        }
    }
    char sz[256];
    snprintf(sz, sizeof(sz), "%s: %s wParam=0x%llx lParam=0x%08x (got %s wParam=0x%llx lParam=0x%08x)", szWhat,
             MessageName(uMsg), (unsigned long long)wParam, lParam, p ? "it" : "none",
             p ? (unsigned long long)p->wParam : 0ull, p ? (uint32_t)p->lParam : 0u);
    Check(p && p->wParam == wParam && (uint32_t)p->lParam == lParam, sz);
}

static void Begin(const char* szName) {
    s_nLog = 0;
    printf("-- %s\n", szName);
}

static SDL_WindowID s_nWindowId;

static void PushKey(SDL_Scancode nScan, SDL_Keycode nKey, bool bDown, bool bRepeat = false) {
    SDL_Event e;
    SDL_zero(e);
    e.type = bDown ? SDL_EVENT_KEY_DOWN : SDL_EVENT_KEY_UP;
    e.key.windowID = s_nWindowId;
    e.key.scancode = nScan;
    e.key.key = nKey;
    e.key.down = bDown;
    e.key.repeat = bRepeat;
    SDL_PushEvent(&e);
}

static void PushText(const char* szUtf8) {
    SDL_Event e;
    SDL_zero(e);
    e.type = SDL_EVENT_TEXT_INPUT;
    e.text.windowID = s_nWindowId;
    e.text.text = szUtf8;
    SDL_PushEvent(&e);
}

static void PushMotion(float fX, float fY) {
    SDL_Event e;
    SDL_zero(e);
    e.type = SDL_EVENT_MOUSE_MOTION;
    e.motion.windowID = s_nWindowId;
    e.motion.x = fX;
    e.motion.y = fY;
    SDL_PushEvent(&e);
}

static void PushButton(Uint8 nButton, bool bDown, float fX, float fY, Uint8 nClicks = 1) {
    SDL_Event e;
    SDL_zero(e);
    e.type = bDown ? SDL_EVENT_MOUSE_BUTTON_DOWN : SDL_EVENT_MOUSE_BUTTON_UP;
    e.button.windowID = s_nWindowId;
    e.button.button = nButton;
    e.button.down = bDown;
    e.button.clicks = nClicks;
    e.button.x = fX;
    e.button.y = fY;
    SDL_PushEvent(&e);
}

static void PushWheel(float fY, float fX, float fMouseX, float fMouseY) {
    SDL_Event e;
    SDL_zero(e);
    e.type = SDL_EVENT_MOUSE_WHEEL;
    e.wheel.windowID = s_nWindowId;
    e.wheel.y = fY;
    e.wheel.x = fX;
    e.wheel.direction = SDL_MOUSEWHEEL_NORMAL;
    e.wheel.mouse_x = fMouseX;
    e.wheel.mouse_y = fMouseY;
    SDL_PushEvent(&e);
}

static void PushWindowEvent(SDL_EventType nType, Sint32 nData1 = 0, Sint32 nData2 = 0) {
    SDL_Event e;
    SDL_zero(e);
    e.type = nType;
    e.window.windowID = s_nWindowId;
    e.window.data1 = nData1;
    e.window.data2 = nData2;
    SDL_PushEvent(&e);
}

static HWND s_hSendTarget;
static LRESULT s_lSendResult;
static int SendFromThread(void* pArg) {
    (void)pArg;
    s_lSendResult = SendMessageA(s_hSendTarget, 0x0401, 21, 0);
    PostMessageA(s_hSendTarget, 0x0401, 1, 0);
    return 0;
}

static const unsigned kClientWidth = 640, kClientHeight = 480;

// Cmd-C, a text event a system may still send for the chord, then Cmd-V.
static void PushCmdChord() {
    PushKey(SDL_SCANCODE_LGUI, SDLK_LGUI, true);
    PushKey(SDL_SCANCODE_C, SDLK_C, true);
    PushText("c");  // dropped: a Cmd chord types no text
    PushKey(SDL_SCANCODE_C, SDLK_C, false);
    PushKey(SDL_SCANCODE_V, SDLK_V, true);
    PushKey(SDL_SCANCODE_V, SDLK_V, false);
    PushKey(SDL_SCANCODE_LGUI, SDLK_LGUI, false);
    Drain();
}

static void CheckCmdChars() {
    int nChars = 0;
    for (int i = 0; i < s_nLog; i++) {
        if (s_aLog[i].uMsg == 0x0102) {
            Check(nChars != 0 || s_aLog[i].wParam == 0x03, "Cmd-C is 0x03");
            Check(nChars != 1 || s_aLog[i].wParam == 0x16, "Cmd-V is 0x16");
            nChars++;
        }
    }
    Check(nChars == 2, "two characters, no text for the chord");
}

namespace Pad = Win32Posix::Pad;

static void ExpectDevice(Pad::InputDevice eWant, const char* szWhat) {
    Check(Pad::ActiveDevice() == eWant, szWhat);
    Pad::NoteDeviceUse(Pad::kDevicePad);
}

static void PushFinger(SDL_EventType nType, SDL_TouchID nTouch) {
    SDL_Event e;
    SDL_zero(e);
    e.type = nType;
    e.tfinger.windowID = s_nWindowId;
    e.tfinger.touchID = nTouch;
    e.tfinger.fingerID = 1;
    SDL_PushEvent(&e);
}

// Which events count as use of the mouse and keyboard: not our own, nor a warp of ours coming back from SDL.
static void CheckDevices() {
    Begin("the device last used");
    Check(Pad::ActiveDevice() == Pad::kDeviceMouse, "mouse and keyboard before any pad");
    Pad::NoteDeviceUse(Pad::kDevicePad);
    PushMotion(100, 100);
    Drain();
    ExpectDevice(Pad::kDeviceMouse, "a real motion");
    PushKey(SDL_SCANCODE_A, SDLK_A, true);
    Drain();
    ExpectDevice(Pad::kDeviceMouse, "a key down");
    PushKey(SDL_SCANCODE_A, SDLK_A, true, true);
    PushKey(SDL_SCANCODE_A, SDLK_A, false);
    Drain();
    ExpectDevice(Pad::kDevicePad, "a key's repeat and release do not count");
    PushWheel(1, 0, 100, 100);
    Drain();
    ExpectDevice(Pad::kDeviceMouse, "the wheel");

    SDL_Event e;
    SDL_zero(e);
    e.type = SDL_EVENT_MOUSE_BUTTON_DOWN;
    e.button.windowID = s_nWindowId;
    e.button.button = SDL_BUTTON_LEFT;
    e.button.down = true;
    e.button.clicks = 1;
    s_nLog = 0;
    Win32Posix::SendSyntheticEvent(e);
    e.type = SDL_EVENT_MOUSE_BUTTON_UP;
    e.button.down = false;
    Win32Posix::SendSyntheticEvent(e);
    Drain();
    Check(Find(0x0201) && Find(0x0202), "a synthetic click reaches the window");
    ExpectDevice(Pad::kDevicePad, "a synthetic click does not count");
    PushButton(SDL_BUTTON_LEFT, true, 100, 100);
    PushButton(SDL_BUTTON_LEFT, false, 100, 100);
    Drain();
    ExpectDevice(Pad::kDeviceMouse, "a real click after it counts");

    Begin("a warp coming back as motion");
    SDL_FlushEvent(SDL_EVENT_MOUSE_MOTION);
    SetCursorPos(200, 150);
    SDL_Event aBack[4];
    SDL_PumpEvents();
    Check(SDL_PeepEvents(aBack, 4, SDL_PEEKEVENT, SDL_EVENT_MOUSE_MOTION, SDL_EVENT_MOUSE_MOTION) == 1,
          "the dummy driver reports the warp at once");
    Drain();
    ExpectDevice(Pad::kDevicePad, "it does not count");
    PushMotion(aBack[0].motion.x, aBack[0].motion.y);
    Drain();
    ExpectDevice(Pad::kDeviceMouse, "a second motion to the same place does");

    SetCursorPos(-500, 5000);
    Drain();
    ExpectDevice(Pad::kDevicePad, "a warp SDL moves to the window's edge does not count");

    // As on X11: three warps, then the server's motions, the first one never sent.
    Win32Posix::NoteWarp(s_nWindowId, 10, 10);
    Win32Posix::NoteWarp(s_nWindowId, 20, 20);
    Win32Posix::NoteWarp(s_nWindowId, 30.4f, 30);
    PushMotion(20, 20);
    PushMotion(30, 30);
    Drain();
    ExpectDevice(Pad::kDevicePad, "late and rounded, with one missing");
    PushMotion(10, 10);
    Drain();
    ExpectDevice(Pad::kDeviceMouse, "the missing one is not waited for any more");
    Win32Posix::NoteWarp(s_nWindowId, 40, 40);
    PushMotion(90, 40);
    Drain();
    ExpectDevice(Pad::kDeviceMouse, "a real motion while a warp is pending");
    PushMotion(40, 40);
    Drain();
    ExpectDevice(Pad::kDevicePad, "the pending warp is still known");

    Begin("fingers");
    PushFinger(SDL_EVENT_FINGER_DOWN, SDL_MOUSE_TOUCHID);
    PushFinger(SDL_EVENT_FINGER_UP, SDL_MOUSE_TOUCHID);
    Drain();
    ExpectDevice(Pad::kDevicePad, "a finger SDL makes from the mouse does not count");
    PushFinger(SDL_EVENT_FINGER_DOWN, 1);
    PushFinger(SDL_EVENT_FINGER_UP, 1);
    Drain();
    ExpectDevice(Pad::kDeviceTouch, "a real finger");
    Pad::NoteDeviceUse(Pad::kDeviceMouse);
    Drain();
}

// ---- a virtual gamepad ----

struct TestPad {
    SDL_JoystickID nId;
    SDL_Joystick* pJoystick;
};

static TestPad AttachPad(Uint16 nVendor = 0, Uint16 nProduct = 0, bool bPump = true) {
    SDL_VirtualJoystickDesc tDesc;
    SDL_INIT_INTERFACE(&tDesc);
    tDesc.type = SDL_JOYSTICK_TYPE_GAMEPAD;
    tDesc.vendor_id = nVendor;
    tDesc.product_id = nProduct;
    tDesc.nbuttons = SDL_GAMEPAD_BUTTON_COUNT;
    tDesc.naxes = SDL_GAMEPAD_AXIS_COUNT;
    tDesc.button_mask = (1u << SDL_GAMEPAD_BUTTON_COUNT) - 1;
    tDesc.axis_mask = (1u << SDL_GAMEPAD_AXIS_COUNT) - 1;
    TestPad tPad = {SDL_AttachVirtualJoystick(&tDesc), nullptr};
    tPad.pJoystick = SDL_OpenJoystick(tPad.nId);
    Check(tPad.pJoystick != nullptr, "a virtual gamepad attaches");
    if (bPump) {
        Drain();
    }
    return tPad;
}

static void DetachPad(const TestPad& tPad) {
    SDL_CloseJoystick(tPad.pJoystick);
    SDL_DetachVirtualJoystick(tPad.nId);
    Drain();
}

static void PadSet(const TestPad& tPad, SDL_GamepadButton eButton, bool bDown, bool bPump = true) {
    SDL_SetJoystickVirtualButton(tPad.pJoystick, eButton, bDown);
    SDL_UpdateJoysticks();
    if (bPump) {
        Drain();
    }
}

// The joystick's value, -1 to 1: a trigger rests at -1.
static void PadTilt(const TestPad& tPad, SDL_GamepadAxis eAxis, float fValue) {
    SDL_SetJoystickVirtualAxis(tPad.pJoystick, eAxis, (Sint16)(fValue * SDL_JOYSTICK_AXIS_MAX));
    SDL_UpdateJoysticks();
    Drain();
}

static void MoveMouse() {
    static float fX = 300;
    fX = fX == 300 ? 301 : 300;
    PushMotion(fX, 200);
    Drain();
}

static Pad::PadRaw RawPad() {
    Pad::PadRaw tRaw;
    Pad::GetPadRaw(&tRaw);
    return tRaw;
}

static bool IsRawRest(const Pad::PadRaw& t) {
    bool bRest = !t.bConnected && !t.nButtons;
    for (float f : t.afAxes) {
        bRest = bRest && f == 0.0f;
    }
    return bRest;
}

static bool Step(Pad::Intent* pIntent, Pad::Context eContext = Pad::kContextGame) {
    return Pad::ReadIntent(eContext, Pad::NowMs(), pIntent);
}

// Opening and closing the remapping screen lets go of what is held: nothing held on one side acts on the other.
static void CheckRemapHeld() {
    SDL_SetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS, "1");
    const UINT kLDown = 0x0201, kLUp = 0x0202, kKeyDown = 0x0100, kKeyUp = 0x0101;
    const Pad::MenuView tView = {"test", Pad::kDpadSnap, false, nullptr, 0, -1};
    Pad::Intent t;
    const auto CountLog = [](UINT uMsg) {
        int nCount = 0;
        for (int i = 0; i < s_nLog; i++) {
            nCount += s_aLog[i].uMsg == uMsg;
        }
        return nCount;
    };
    const auto Menu = [&] {
        Step(&t, Pad::kContextMenu);
        Pad::StepMenu(t, tView, Pad::NowMs());
        Drain();
    };
    const auto Screen = [&] {
        Step(&t, Pad::kContextMenu);
        Pad::StepRemapScreen(t, Pad::NowMs());
        Drain();
    };
    TestPad tPad = AttachPad();
    Menu();
    for (int k = 0; k < 2; k++) {
        const SDL_GamepadButton e = k ? SDL_GAMEPAD_BUTTON_NORTH : SDL_GAMEPAD_BUTTON_SOUTH;
        const UINT uDown = k ? kKeyDown : kLDown, uUp = k ? kKeyUp : kLUp;
        Begin(k ? "remap: Y held as it opens" : "remap: A held as it opens");
        PadSet(tPad, e, true);
        Menu();
        Check(CountLog(uDown) == 1 && CountLog(uUp) == 0, "held in the menu");
        Pad::OpenRemapScreen();
        Drain();
        Check(CountLog(uUp) == 1, "let go by the opening");
        Screen();
        Screen();
        PadSet(tPad, e, false);
        Screen();
        Check(Pad::IsRemapScreenOpen() && CountLog(uDown) == 1, "the held button does nothing on the screen");
        // Held again inside, and closed with B while both are down.
        PadSet(tPad, SDL_GAMEPAD_BUTTON_DPAD_DOWN, true);
        Screen();
        PadSet(tPad, SDL_GAMEPAD_BUTTON_DPAD_DOWN, false);
        Screen();
        if (k) {
            PadSet(tPad, e, true);
            Screen();
        }
        PadSet(tPad, SDL_GAMEPAD_BUTTON_EAST, true);
        Screen();
        Check(!Pad::IsRemapScreenOpen(), "B closes");
        s_nLog = 0;
        Menu();
        Menu();
        Check(CountLog(kLDown) + CountLog(kLUp) + CountLog(kKeyDown) + CountLog(kKeyUp) == 0, "nothing held inside comes out");
        PadSet(tPad, SDL_GAMEPAD_BUTTON_EAST, false);
        PadSet(tPad, e, false);
        Menu();
        s_nLog = 0;
        PadSet(tPad, e, true);
        Menu();
        Check(CountLog(uDown) == 1, "the next press works");
        PadSet(tPad, e, false);
        Menu();
        Check(CountLog(uUp) == 1, "and its release");
    }
    DetachPad(tPad);
}

// Pumps and gives the remapping screen one step.
static void StepScreen() {
    Pad::Intent t;
    Drain();
    Step(&t, Pad::kContextMenu);
    Pad::StepRemapScreen(t, Pad::NowMs());
    Drain();
}

static void TapPad(const TestPad& tPad, SDL_GamepadButton eButton, int nTimes = 1) {
    for (int i = 0; i < nTimes; i++) {
        PadSet(tPad, eButton, true);
        StepScreen();
        PadSet(tPad, eButton, false);
        StepScreen();
    }
}

// Whether the pad logic gives eCommand for one of its buttons, alone or pressed while any other one is held.
static bool CanPress(const Pad::Settings& tSettings, Pad::Command eCommand) {
    for (const Pad::Binding& tBinding : tSettings.aaBindings[eCommand]) {
        for (int nHold = 0; tBinding.eButton != Pad::kPadNone && nHold < Pad::kPadButtonCount; nHold++) {
            const uint32_t nButton = Pad::ButtonBit(tBinding.eButton), nHeld = Pad::ButtonBit((Pad::PadButton)nHold);
            const uint32_t anSteps[] = {0, nHeld & ~nButton, nHeld | nButton};
            Pad::PadLogic* pLogic = Pad::CreatePadLogic();
            Pad::Intent t = {};
            for (int i = 0; i < 3; i++) {
                Pad::PadState tState = {};
                tState.bConnected = true;
                tState.nButtons = anSteps[i];
                Pad::StepPadLogic(pLogic, tState, tSettings, Pad::ContextOf(eCommand), 1000 + 16 * i, &t);
            }
            Pad::DestroyPadLogic(pLogic);
            if (t.nPressed & Pad::CommandBit(eCommand)) {
                return true;
            }
        }
    }
    return false;
}

// What the remapping screen refuses, driven with a pad: no change may leave the player without a way out.
static void CheckRemapRules() {
    SDL_SetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS, "1");
    const Pad::Settings tSaved = Pad::GetSettings();
    TestPad tPad = AttachPad();
    Pad::Settings tDefault;
    Pad::DefaultSettings(&tDefault);
    const auto Is = [](Pad::Command eCommand, int nSlot, Pad::Binding tBinding) {
        return Pad::SameBinding(Pad::GetSettings().aaBindings[eCommand][nSlot], tBinding);
    };
    const Pad::Binding tNone = {};
    // Opens it on a command's row; the pad's Down goes there, one row at a time.
    const auto OpenAt = [&](const Pad::Settings& tSettings, Pad::Command eCommand) {
        Pad::CloseRemapScreen();
        Pad::SaveSettings(tSettings);
        Pad::OpenRemapScreen();
        StepScreen();
        const bool bMenu = eCommand >= Pad::kFirstMenuCommand;
        TapPad(tPad, SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER, bMenu ? 1 : 0);
        TapPad(tPad, SDL_GAMEPAD_BUTTON_DPAD_DOWN, eCommand - (bMenu ? Pad::kFirstMenuCommand : 0));
    };

    Begin("remap: the Escape command stays within reach");
    Pad::Settings tLayered = tDefault;
    tLayered.aaBindings[Pad::kCmdEscape][0] = {Pad::kPadMenu, Pad::kLayerSecond};
    OpenAt(tLayered, Pad::kCmdSecondBar);
    TapPad(tPad, SDL_GAMEPAD_BUTTON_WEST);
    Check(Is(Pad::kCmdSecondBar, 0, {Pad::kPadLT, Pad::kLayerBase}), "Second Bar stays while Escape needs it");
    TapPad(tPad, SDL_GAMEPAD_BUTTON_SOUTH);
    TapPad(tPad, SDL_GAMEPAD_BUTTON_START);
    Check(Is(Pad::kCmdSecondBar, 0, {Pad::kPadLT, Pad::kLayerBase}), "nor can it move to Escape's own button");
    TapPad(tPad, SDL_GAMEPAD_BUTTON_SOUTH);
    TapPad(tPad, SDL_GAMEPAD_BUTTON_LEFT_STICK);
    Check(Is(Pad::kCmdSecondBar, 0, {Pad::kPadL3, Pad::kLayerBase}), "another button is fine");
    OpenAt(tDefault, Pad::kCmdSecondBar);
    TapPad(tPad, SDL_GAMEPAD_BUTTON_WEST);
    Check(Is(Pad::kCmdSecondBar, 0, tNone), "and it can be cleared when nothing needed is on it");

    static constexpr Pad::Command kHolds[] = {Pad::kCmdSecondBar, Pad::kCmdItemLabels};
    const auto HoldLayer = [&](Pad::Layer eLayer, bool bDown) {
        if (eLayer == Pad::kLayerSecond) {
            PadTilt(tPad, SDL_GAMEPAD_AXIS_LEFT_TRIGGER, bDown ? 1.0f : -1.0f);
        } else {
            PadSet(tPad, SDL_GAMEPAD_BUTTON_LEFT_SHOULDER, bDown);
        }
        StepScreen();
    };
    for (int i = 0; i < 2; i++) {
        Begin(i ? "remap: Escape on LB and Menu" : "remap: Escape on LT and Menu");
        const Pad::Layer eLayer = i ? Pad::kLayerLabels : Pad::kLayerSecond;
        OpenAt(tDefault, Pad::kCmdEscape);
        TapPad(tPad, SDL_GAMEPAD_BUTTON_SOUTH);
        HoldLayer(eLayer, true);
        TapPad(tPad, SDL_GAMEPAD_BUTTON_START);
        HoldLayer(eLayer, false);
        Check(Is(Pad::kCmdEscape, 0, {Pad::kPadMenu, eLayer}), "it can go there");
        const Pad::Settings tEscape = Pad::GetSettings();
        OpenAt(tEscape, kHolds[i]);
        TapPad(tPad, SDL_GAMEPAD_BUTTON_DPAD_RIGHT);
        TapPad(tPad, SDL_GAMEPAD_BUTTON_SOUTH);
        TapPad(tPad, SDL_GAMEPAD_BUTTON_START);
        Check(Is(kHolds[i], 1, tNone), "Menu cannot hold that layer as well");
        Check(CanPress(Pad::GetSettings(), Pad::kCmdEscape), "Escape can still be pressed");
        OpenAt(tEscape, kHolds[1 - i]);
        TapPad(tPad, SDL_GAMEPAD_BUTTON_DPAD_RIGHT);
        TapPad(tPad, SDL_GAMEPAD_BUTTON_SOUTH);
        TapPad(tPad, SDL_GAMEPAD_BUTTON_START);
        Check(Is(kHolds[1 - i], 1, {Pad::kPadMenu, Pad::kLayerBase}), "but it can hold the other one");
        Check(CanPress(Pad::GetSettings(), Pad::kCmdEscape), "and Escape can still be pressed");
    }

    Begin("remap: changes at random are refused exactly when the pad could not give Escape");
    struct PoolButton {
        SDL_GamepadButton eSdl;  // SDL_GAMEPAD_BUTTON_INVALID: the left trigger
        Pad::PadButton ePad;
    };
    static constexpr PoolButton kPool[] = {{SDL_GAMEPAD_BUTTON_INVALID, Pad::kPadLT},
                                           {SDL_GAMEPAD_BUTTON_LEFT_SHOULDER, Pad::kPadLB},
                                           {SDL_GAMEPAD_BUTTON_LEFT_STICK, Pad::kPadL3},
                                           {SDL_GAMEPAD_BUTTON_START, Pad::kPadMenu},
                                           {SDL_GAMEPAD_BUTTON_RIGHT_STICK, Pad::kPadR3}};
    constexpr int kPoolSize = (int)SDL_arraysize(kPool);
    const auto SetPool = [&](int i, bool bDown) {
        if (kPool[i].eSdl == SDL_GAMEPAD_BUTTON_INVALID) {
            PadTilt(tPad, SDL_GAMEPAD_AXIS_LEFT_TRIGGER, bDown ? 1.0f : -1.0f);
        } else {
            PadSet(tPad, kPool[i].eSdl, bDown);
        }
        StepScreen();
    };
    static constexpr Pad::Command kRows[] = {Pad::kCmdSecondBar, Pad::kCmdItemLabels, Pad::kCmdEscape};
    Uint64 nSeed = 20261223;
    int nRow = kRows[0], nRefused = 0, nOnLayer = 0, nWrong = 0;
    OpenAt(tDefault, kRows[0]);
    for (int i = 0; i < 200; i++) {
        const Pad::Settings tBefore = Pad::GetSettings();
        const Pad::Command eCommand = kRows[SDL_rand_r(&nSeed, 3)];
        const int nSlot = SDL_rand_r(&nSeed, 2);
        TapPad(tPad, nRow < eCommand ? SDL_GAMEPAD_BUTTON_DPAD_DOWN : SDL_GAMEPAD_BUTTON_DPAD_UP, abs(eCommand - nRow));
        nRow = eCommand;
        TapPad(tPad, nSlot ? SDL_GAMEPAD_BUTTON_DPAD_RIGHT : SDL_GAMEPAD_BUTTON_DPAD_LEFT);
        Pad::Settings tAsked = tBefore;
        if (SDL_rand_r(&nSeed, 4) == 0) {
            tAsked.aaBindings[eCommand][nSlot] = tNone;
            TapPad(tPad, SDL_GAMEPAD_BUTTON_WEST);
        } else {
            // A button, or one while another holds its layer.
            const auto LayerOf = [&](int n) {
                const Pad::Command e = Pad::FindBinding(tBefore, Pad::kContextGame, {kPool[n].ePad, Pad::kLayerBase});
                return e == Pad::kCmdSecondBar ? Pad::kLayerSecond : e == Pad::kCmdItemLabels ? Pad::kLayerLabels : Pad::kLayerBase;
            };
            const int nButton = SDL_rand_r(&nSeed, kPoolSize), nHold = SDL_rand_r(&nSeed, kPoolSize);
            const bool bHold = LayerOf(nButton) == Pad::kLayerBase && LayerOf(nHold) != Pad::kLayerBase;
            Pad::Binding tBinding = {kPool[nButton].ePad, bHold ? LayerOf(nHold) : Pad::kLayerBase};
            if (eCommand != Pad::kCmdEscape) {
                tBinding.eLayer = Pad::kLayerBase;
            }
            if (!Pad::SameBinding(tBefore.aaBindings[eCommand][nSlot], tBinding)) {
                Pad::SetBinding(&tAsked, eCommand, nSlot, tBinding);
            }
            TapPad(tPad, SDL_GAMEPAD_BUTTON_SOUTH);
            if (bHold) {
                SetPool(nHold, true);
            }
            SetPool(nButton, true);
            SetPool(nButton, false);
            if (bHold) {
                SetPool(nHold, false);
            }
        }
        const bool bRefuse = !CanPress(tAsked, Pad::kCmdEscape);
        const Pad::Settings& tExpected = bRefuse ? tBefore : tAsked;
        for (int c = 0; c < Pad::kCommandCount; c++) {
            for (int s = 0; s < Pad::kBindingsPerCommand; s++) {
                nWrong += !Is((Pad::Command)c, s, tExpected.aaBindings[c][s]);
            }
        }
        nRefused += bRefuse;
        nOnLayer += !bRefuse && tAsked.aaBindings[Pad::kCmdEscape][0].eLayer != Pad::kLayerBase;
    }
    printf("   %d refused, %d taken with Escape on a layer\n", nRefused, nOnLayer);
    Check(nWrong == 0, "each one went as the pad logic says");
    Check(nRefused > 10 && nOnLayer > 10, "with enough of both kinds");

    Begin("remap: Second Bar and Item Labels are kept without a layer");
    for (Pad::Command eCommand : kHolds) {
        OpenAt(tDefault, eCommand);
        TapPad(tPad, SDL_GAMEPAD_BUTTON_DPAD_RIGHT);
        TapPad(tPad, SDL_GAMEPAD_BUTTON_SOUTH);
        PadTilt(tPad, SDL_GAMEPAD_AXIS_LEFT_TRIGGER, 1.0f);
        StepScreen();
        TapPad(tPad, SDL_GAMEPAD_BUTTON_WEST);
        PadTilt(tPad, SDL_GAMEPAD_AXIS_LEFT_TRIGGER, -1.0f);
        StepScreen();
        Check(Is(eCommand, 1, {Pad::kPadX, Pad::kLayerBase}), "LT and X give X");
        Check(Is(Pad::kCmdSkill2, 0, tNone), "taken from the command that had X");
        Check(Is(Pad::kCmdSkill8, 0, {Pad::kPadX, Pad::kLayerSecond}), "not from the one on LT and X");
    }

    Begin("remap: the menus keep Select, Back and this screen");
    static constexpr Pad::Command kKept[] = {Pad::kCmdMenuSelect, Pad::kCmdMenuBack, Pad::kCmdMenuRemap};
    for (Pad::Command eCommand : kKept) {
        OpenAt(tDefault, eCommand);
        TapPad(tPad, SDL_GAMEPAD_BUTTON_WEST);
        Check(Is(eCommand, 0, tDefault.aaBindings[eCommand][0]), Pad::CommandTitle(eCommand));
    }
    OpenAt(tDefault, Pad::kCmdMenuShift);
    TapPad(tPad, SDL_GAMEPAD_BUTTON_WEST);
    Check(Is(Pad::kCmdMenuShift, 0, tNone), "but not Shift");

    Begin("remap: the menus keep Up or Down");
    static constexpr Pad::Command kUpDown[] = {Pad::kCmdMenuUp, Pad::kCmdMenuDown};
    for (Pad::Command eFirst : kUpDown) {
        const bool bUp = eFirst == Pad::kCmdMenuUp;
        OpenAt(tDefault, eFirst);
        TapPad(tPad, SDL_GAMEPAD_BUTTON_WEST);
        Check(Is(eFirst, 0, tNone), "one of them can go");
        TapPad(tPad, bUp ? SDL_GAMEPAD_BUTTON_DPAD_DOWN : SDL_GAMEPAD_BUTTON_DPAD_UP);
        TapPad(tPad, SDL_GAMEPAD_BUTTON_WEST);
        Check(Is(bUp ? Pad::kCmdMenuDown : Pad::kCmdMenuUp, 0, {bUp ? Pad::kPadDown : Pad::kPadUp, Pad::kLayerBase}),
              "the other cannot");
    }

    Begin("remap: the touch controls cannot be made invisible");
    OpenAt(tDefault, Pad::kCmdInteract);
    TapPad(tPad, SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER, 3);
    TapPad(tPad, SDL_GAMEPAD_BUTTON_DPAD_UP, 3);  // round the end, over the tabs: opacity is the last but one
    const float fBefore = Pad::GetSettings().fTouchOpacity;
    TapPad(tPad, SDL_GAMEPAD_BUTTON_DPAD_LEFT, 12);
    const float fAfter = Pad::GetSettings().fTouchOpacity;
    Check(fBefore > 0.25f && fAfter > 0.19f && fAfter < 0.21f, "opacity stops at 20 %");

    Pad::CloseRemapScreen();
    DetachPad(tPad);
    Pad::SaveSettings(tSaved);
}

// The mouse and the keyboard while the remapping screen is open, and a pad that goes away under it.
static void CheckRemapDevices() {
    SDL_SetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS, "1");
    const UINT kKeyDown = 0x0100, kKeyUp = 0x0101, kLUp = 0x0202;
    // Keys, characters and all of the mouse.
    const auto Input = [] {
        int nCount = 0;
        for (int i = 0; i < s_nLog; i++) {
            const UINT u = s_aLog[i].uMsg;
            nCount += (u >= 0x0100 && u <= 0x0109) || (u >= 0x0200 && u <= 0x020E);
        }
        return nCount;
    };
    const auto Key = [](SDL_Scancode nScan, SDL_Keycode nKey, bool bDown, bool bRepeat = false) {
        PushKey(nScan, nKey, bDown, bRepeat);
        Drain();
    };

    Begin("remap: the game gets no mouse and no keyboard");
    Key(SDL_SCANCODE_W, SDLK_W, true);
    PushButton(SDL_BUTTON_LEFT, true, 100, 100);
    Drain();
    Check(Find(kKeyDown) && Find(0x0201), "a key and a button are down before it opens");
    Pad::OpenRemapScreen();
    Drain();
    s_nLog = 0;
    Key(SDL_SCANCODE_W, SDLK_W, true, true);
    Key(SDL_SCANCODE_Q, SDLK_Q, true);
    Check(!(GetAsyncKeyState('Q') & 0x8000), "a key of the screen does not count as down");
    PushText("q");
    PushMotion(210, 120);
    PushButton(SDL_BUTTON_RIGHT, true, 210, 120);
    PushButton(SDL_BUTTON_RIGHT, false, 210, 120);
    PushWheel(1, 0, 210, 120);
    Drain();
    Key(SDL_SCANCODE_Q, SDLK_Q, false);
    Check(Input() == 0, "nothing reaches it");
    Key(SDL_SCANCODE_W, SDLK_W, false);
    PushButton(SDL_BUTTON_LEFT, false, 100, 100);
    Drain();
    Check(Find(kKeyUp) && Find(kLUp), "but the releases of what was down do");
    Check(!(GetAsyncKeyState('W') & 0x8000) && !(GetAsyncKeyState(0x01) & 0x8000), "so nothing stays down");

    Begin("remap: Esc closes it");
    Key(SDL_SCANCODE_Q, SDLK_Q, true);
    PushButton(SDL_BUTTON_RIGHT, true, 210, 120);
    Drain();
    Check(Pad::IsRemapScreenOpen(), "another key does not");
    Key(SDL_SCANCODE_ESCAPE, SDLK_ESCAPE, true);
    Check(!Pad::IsRemapScreenOpen(), "Esc does");
    Key(SDL_SCANCODE_ESCAPE, SDLK_ESCAPE, true, true);
    Key(SDL_SCANCODE_ESCAPE, SDLK_ESCAPE, false);
    Key(SDL_SCANCODE_Q, SDLK_Q, false);
    PushButton(SDL_BUTTON_RIGHT, false, 210, 120);
    Drain();
    Check(Input() == 0, "and nothing pressed on it comes out");
    Key(SDL_SCANCODE_ESCAPE, SDLK_ESCAPE, true);
    Key(SDL_SCANCODE_ESCAPE, SDLK_ESCAPE, false);
    PushButton(SDL_BUTTON_RIGHT, true, 210, 120);
    PushButton(SDL_BUTTON_RIGHT, false, 210, 120);
    Drain();
    Check(Find(kKeyDown) && Find(kKeyUp) && Find(0x0204) && Find(0x0205), "the next press is the game's again");

    Begin("remap: Android's Back closes it");
    Pad::OpenRemapScreen();
    Drain();
    s_nLog = 0;
    Key(SDL_SCANCODE_AC_BACK, SDLK_AC_BACK, true);
    Check(!Pad::IsRemapScreenOpen(), "it does");
    Key(SDL_SCANCODE_AC_BACK, SDLK_AC_BACK, false);
    Check(Input() == 0, "and is not the game's Escape too");

    Begin("remap: losing focus forgets what was pressed on it");
    Pad::OpenRemapScreen();
    Drain();
    Key(SDL_SCANCODE_Q, SDLK_Q, true);
    PushButton(SDL_BUTTON_RIGHT, true, 210, 120);
    PushWindowEvent(SDL_EVENT_WINDOW_FOCUS_LOST);  // both are let go elsewhere
    PushWindowEvent(SDL_EVENT_WINDOW_FOCUS_GAINED);
    Drain();
    Pad::CloseRemapScreen();
    s_nLog = 0;
    PushText("x");
    Drain();
    Check(Find(0x0102) != nullptr, "text from a keyboard on the screen arrives");  // WM_CHAR
    Key(SDL_SCANCODE_Q, SDLK_Q, false);
    PushButton(SDL_BUTTON_RIGHT, false, 210, 120);
    Drain();
    Check(Find(kKeyUp) && Find(0x0205), "and no later release is kept back");

    Begin("Android's Back where Escape would quit");
    // Escape's scancode: only Android's table has Back's own.
    Pad::SetBackQuits(true);
    s_nLog = 0;
    Key(SDL_SCANCODE_ESCAPE, SDLK_AC_BACK, true);
    PushKey(SDL_SCANCODE_ESCAPE, SDLK_AC_BACK, true, true);
    Pad::SetBackQuits(false);
    Key(SDL_SCANCODE_ESCAPE, SDLK_AC_BACK, false);
    Check(Input() == 0, "is dropped, with its repeat and its release");
    // A button's Escape hotkey acts on the release too: it must not reach the screen the press opened.
    Key(SDL_SCANCODE_ESCAPE, SDLK_AC_BACK, true);
    Check(Find(kKeyDown) && !Find(kKeyUp), "one that gets through in the front end is a press alone");
    Check(!(GetKeyState(0x1B) & 0x8000) && !(GetAsyncKeyState(0x1B) & 0x8000), "and the key is not held");
    Pad::SetBackQuits(true);  // the next screen
    s_nLog = 0;
    PushKey(SDL_SCANCODE_ESCAPE, SDLK_AC_BACK, true, true);
    Key(SDL_SCANCODE_ESCAPE, SDLK_AC_BACK, false);
    Check(Input() == 0, "which gets neither a repeat nor the release");
    s_nLog = 0;
    Key(SDL_SCANCODE_ESCAPE, SDLK_ESCAPE, true);
    Key(SDL_SCANCODE_ESCAPE, SDLK_ESCAPE, false);
    Check(Find(kKeyDown) && Find(kKeyUp), "a keyboard's Escape still arrives");
    Pad::OpenRemapScreen();
    Drain();
    s_nLog = 0;
    Key(SDL_SCANCODE_ESCAPE, SDLK_AC_BACK, true);
    Key(SDL_SCANCODE_ESCAPE, SDLK_AC_BACK, false);
    Check(!Pad::IsRemapScreenOpen() && Input() == 0, "and Back still closes the remapping screen");
    const auto Back = [&] {
        s_nLog = 0;
        PushKey(SDL_SCANCODE_ESCAPE, SDLK_AC_BACK, true);
        PushKey(SDL_SCANCODE_ESCAPE, SDLK_AC_BACK, false);
        Drain();
        return Input() != 0;
    };
    Pad::SetBackQuits(true);
    SDL_Delay(2000);
    Check(!Back(), "a stall does not end it");
    Pad::SetBackQuits(true);
    for (int i = 0; i < 40; i++) {
        PostMessageA(Win32Posix::MainWindow(), 0x0401, 1, 0);
    }
    Drain();
    Check(!Back(), "nor do many messages in one turn");
    Pad::SetBackQuits(true);
    for (int i = 0; i < 11; i++) {
        Drain();
    }
    Check(Back(), "turns of a loop that never says it do");
    Pad::SetBackQuits(true);
    for (int i = 0; i < 40; i++) {
        Drain();
        Pad::SetBackQuits(true);
    }
    Check(!Back(), "said again each turn, it stays");
    Pad::SetBackQuits(false);
    Check(Back(), "and ends at once when taken back");
    Check(!Back(), "a second one waits until the next screen has spoken");
    Pad::SetBackQuits(false);
    Check(Back(), "which may take it");
    Pad::SetBackQuits(false);
    PushButton(SDL_BUTTON_LEFT, true, 5, 6);
    PushButton(SDL_BUTTON_LEFT, false, 5, 6);
    Drain();
    Check(!Back(), "nor right after a click, which can change the screen");
    Pad::SetBackQuits(false);
    for (int i = 0; i < 11; i++) {
        Drain();
    }
    Check(Back() && Back(), "a game never speaks, and gets every one");
    Check(Find(kKeyDown) && Find(kKeyUp), "with its release");

    Begin("Android's Back after a game has ended");
    Pad::HoldBack();
    Check(!Back(), "does nothing");
    for (int i = 0; i < 11; i++) {
        Drain();
    }
    Check(!Back(), "nor after turns in which nobody spoke");
    s_nLog = 0;
    Key(SDL_SCANCODE_ESCAPE, SDLK_ESCAPE, true);
    Key(SDL_SCANCODE_ESCAPE, SDLK_ESCAPE, false);
    Check(Find(kKeyDown) && Find(kKeyUp), "a keyboard's Escape still arrives");
    Pad::SetBackQuits(false);
    Check(Back(), "until the front end speaks");
    // Closing a game takes its time, and another screen can come before the menu: its loop runs, and HoldBack is called again after it.
    Pad::HoldBack();
    for (int i = 0; i < 11; i++) {
        Drain();
    }
    Pad::HoldBack();
    Drain();
    SDL_Delay(5100);
    Check(!Back(), "nor when closing the game takes longer than 5 s");
    for (int i = 0; i < 11; i++) {
        Drain();
    }
    Check(!Back(), "nor at once when a loop runs again");
    SDL_Delay(5100);
    Check(Back(), "but 5 s later");
    for (int i = 0; i < 11; i++) {
        Drain();
    }
    s_nLog = 0;
    Key(SDL_SCANCODE_ESCAPE, SDLK_AC_BACK, true);
    Check(Find(kKeyDown) && (GetKeyState(0x1B) & 0x8000), "pressed in a game, it is held there");
    Pad::HoldBack();
    Check(!(GetKeyState(0x1B) & 0x8000) && !(GetAsyncKeyState(0x1B) & 0x8000), "the game's end lets it go");
    s_nLog = 0;
    Key(SDL_SCANCODE_ESCAPE, SDLK_AC_BACK, false);
    Pad::SetBackQuits(true);
    Check(Input() == 0, "and its release reaches no menu");
    for (int i = 0; i < 11; i++) {
        Drain();
    }
    s_nLog = 0;
    PushKey(SDL_SCANCODE_ESCAPE, SDLK_AC_BACK, true);
    MSG tPeek;
    PeekMessageA(&tPeek, nullptr, 0, 0, PM_NOREMOVE);  // into the queue, not out of it
    Pad::HoldBack();
    PushKey(SDL_SCANCODE_ESCAPE, SDLK_AC_BACK, false);
    Drain();
    Check(Input() == 0 && !(GetKeyState(0x1B) & 0x8000), "one still queued as the game ends is dropped too");
    Pad::SetBackQuits(false);

    Begin("remap: a key held as it closes types nothing");
    TestPad tPad = AttachPad();
    Pad::OpenRemapScreen();
    StepScreen();
    Key(SDL_SCANCODE_Q, SDLK_Q, true);
    PadSet(tPad, SDL_GAMEPAD_BUTTON_EAST, true);
    StepScreen();
    PadSet(tPad, SDL_GAMEPAD_BUTTON_EAST, false);
    Check(!Pad::IsRemapScreenOpen(), "B closes");
    s_nLog = 0;
    for (int i = 0; i < 2; i++) {
        PushKey(SDL_SCANCODE_Q, SDLK_Q, true, true);
        PushText("q");
        Drain();
    }
    Check(Input() == 0, "no repeat and no letter reaches the game");
    PushKey(SDL_SCANCODE_W, SDLK_W, true);
    PushText("w");
    Drain();
    const Logged* pChar = Find(0x0102);
    Check(pChar && pChar->wParam == 'w', "another key types while it is held");
    Key(SDL_SCANCODE_W, SDLK_W, false);
    PushKey(SDL_SCANCODE_Q, SDLK_Q, true, true);
    Key(SDL_SCANCODE_Q, SDLK_Q, false);
    s_nLog = 0;
    PushText("x");
    Drain();
    pChar = Find(0x0102);
    Check(pChar && pChar->wParam == 'x', "and once it is up, so does text without a key");

    Begin("remap: it closes when the last pad goes");
    TestPad tOther = AttachPad();
    Pad::OpenRemapScreen();
    StepScreen();
    DetachPad(tOther);
    StepScreen();
    Check(Pad::IsRemapScreenOpen(), "one of two pads goes: it stays");
    DetachPad(tPad);
    StepScreen();
    Check(!Pad::IsRemapScreenOpen(), "the last one goes: it closes");
    tPad = AttachPad();
    Pad::OpenRemapScreen();
    StepScreen();
    Pad::NoteDeviceUse(Pad::kDeviceTouch);
    Check(Pad::ActiveDevice() == Pad::kDeviceTouch, "a finger takes over");
    DetachPad(tPad);
    StepScreen();
    Check(Pad::IsRemapScreenOpen(), "a finger can still work it: it stays");
    Pad::CloseRemapScreen();
    MoveMouse();
}

static void CheckPads() {
    // The dummy driver focuses no window, and SDL drops a press then.
    SDL_SetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS, "1");
    Begin("a virtual gamepad connects, presses, and leaves with a button held");
    Check(!Pad::IsPadConnected() && IsRawRest(RawPad()), "no pad at the start");
    TestPad tPad = AttachPad();
    Check(Pad::IsPadConnected(), "it connects");
    Check(IsRawRest(RawPad()), "it is not the active pad before it is used");

    PadTilt(tPad, SDL_GAMEPAD_AXIS_LEFTX, 0.3f);
    Check(Pad::ActiveDevice() == Pad::kDeviceMouse && !RawPad().bConnected, "drift past the dead zone takes nothing");
    PadTilt(tPad, SDL_GAMEPAD_AXIS_LEFTX, 0.0f);

    PadSet(tPad, SDL_GAMEPAD_BUTTON_SOUTH, true);
    Pad::PadRaw tRaw = RawPad();
    Check(Pad::ActiveDevice() == Pad::kDevicePad, "a press makes the pad the device");
    Check(tRaw.bConnected && tRaw.nButtons == Pad::ButtonBit(Pad::kPadA), "A is down");
    Check(tRaw.afAxes[Pad::kAxisLeftTrigger] == 0.0f && tRaw.afAxes[Pad::kAxisRightTrigger] == 0.0f,
          "the triggers rest at 0");
    MoveMouse();
    Check(Pad::ActiveDevice() == Pad::kDevicePad, "the mouse is ignored while a button is down");

    DetachPad(tPad);
    Check(!Pad::IsPadConnected() && IsRawRest(RawPad()), "all at rest after it leaves with A held");
    Check(Pad::ActiveDevice() == Pad::kDeviceMouse, "the mouse again");

    Begin("the hold rule: what counts as tilted");
    tPad = AttachPad();
    PadTilt(tPad, SDL_GAMEPAD_AXIS_LEFTX, 1.0f);
    Check(Pad::ActiveDevice() == Pad::kDevicePad && RawPad().bConnected, "a clear push takes over");
    PadTilt(tPad, SDL_GAMEPAD_AXIS_LEFTX, 0.3f);
    MoveMouse();
    Check(Pad::ActiveDevice() == Pad::kDevicePad, "a stick past its dead zone holds the pad");
    PadTilt(tPad, SDL_GAMEPAD_AXIS_LEFTX, 0.05f);
    MoveMouse();
    Check(Pad::ActiveDevice() == Pad::kDeviceMouse, "one inside it does not");
    PadTilt(tPad, SDL_GAMEPAD_AXIS_LEFTX, 0.3f);
    Check(Pad::ActiveDevice() == Pad::kDevicePad, "a tilt of the active pad takes the device back");
    PadTilt(tPad, SDL_GAMEPAD_AXIS_LEFTX, 0.0f);
    PadTilt(tPad, SDL_GAMEPAD_AXIS_LEFT_TRIGGER, -0.4f);  // 0.3 of the pull
    MoveMouse();
    Check(Pad::ActiveDevice() == Pad::kDeviceMouse, "a trigger short of its point does not hold");
    PadTilt(tPad, SDL_GAMEPAD_AXIS_LEFT_TRIGGER, 1.0f);
    MoveMouse();
    Check(Pad::ActiveDevice() == Pad::kDevicePad, "a pulled trigger does");
    PadTilt(tPad, SDL_GAMEPAD_AXIS_LEFT_TRIGGER, -1.0f);

    Begin("the second pad is ignored");
    TestPad tSecond = AttachPad();
    PadSet(tSecond, SDL_GAMEPAD_BUTTON_EAST, true);
    Check(RawPad().bConnected && !RawPad().nButtons, "the first pad used stays the active one");
    PadSet(tSecond, SDL_GAMEPAD_BUTTON_EAST, false);
    DetachPad(tPad);
    Check(Pad::IsPadConnected() && IsRawRest(RawPad()), "the second is not active by itself");
    PadSet(tSecond, SDL_GAMEPAD_BUTTON_EAST, true);
    Check(RawPad().nButtons == Pad::ButtonBit(Pad::kPadB), "it is once used");
    DetachPad(tSecond);

    Begin("intent: press, then leave with the button held");
    const Pad::Command eA = Pad::FindBinding(Pad::GetSettings(), Pad::kContextGame, {Pad::kPadA, Pad::kLayerBase});
    Check(eA != Pad::kNoCommand, "A is bound in the game");
    Pad::Intent t;
    Step(&t);
    tPad = AttachPad();
    PadSet(tPad, SDL_GAMEPAD_BUTTON_SOUTH, true);
    Check(Step(&t) && t.eDevice == Pad::kDevicePad && Pad::IsPressed(t, eA) && Pad::IsDown(t, eA), "A is pressed");
    Check(Step(&t) && !Pad::IsPressed(t, eA) && Pad::IsDown(t, eA), "and held");
    DetachPad(tPad);
    Check(Step(&t) && Pad::IsReleased(t, eA) && !t.nDown && !t.nPressed, "released when the pad leaves");
    Check(t.eDevice == Pad::kDeviceMouse && t.nCancelled == t.nReleased, "as the mouse's step, and cancelled");
    Check(!Step(&t) && !t.nDown && !t.nReleased, "then at rest");

    Begin("intent: a tap between two steps");
    tPad = AttachPad();
    PadSet(tPad, SDL_GAMEPAD_BUTTON_SOUTH, true, false);
    PadSet(tPad, SDL_GAMEPAD_BUTTON_SOUTH, false);
    Check(Step(&t) && Pad::IsPressed(t, eA), "is a press");
    Check(Step(&t) && Pad::IsReleased(t, eA) && !t.nCancelled && !t.nDown, "and then a release");

    Begin("intent: the device changes");
    PadSet(tPad, SDL_GAMEPAD_BUTTON_SOUTH, true);
    Check(Step(&t) && Pad::IsDown(t, eA), "A is down");
    PadSet(tPad, SDL_GAMEPAD_BUTTON_SOUTH, false);
    MoveMouse();
    Check(Step(&t) && t.eDevice == Pad::kDeviceMouse && Pad::IsReleased(t, eA) && !t.nDown,
          "the mouse's first step releases what the pad held");
    Check(!t.nCancelled, "which was let go, not cancelled");
    Check(!Step(&t), "once");
    PadSet(tPad, SDL_GAMEPAD_BUTTON_SOUTH, true);
    Check(Step(&t) && t.eDevice == Pad::kDevicePad && Pad::IsPressed(t, eA), "back to the pad with its first press");

    Begin("intent: a context change");
    Check(Step(&t, Pad::kContextMenu) && Pad::IsReleased(t, eA) && !t.nDown, "releases");
    Check(Pad::CurrentContext() == Pad::kContextMenu, "CurrentContext");
    Check(!Step(&t, Pad::kContextMenu), "the held button does nothing until it is up");
    PadSet(tPad, SDL_GAMEPAD_BUTTON_SOUTH, false);
    Step(&t);

    Begin("intent: focus loss lets go");
    PadSet(tPad, SDL_GAMEPAD_BUTTON_SOUTH, true);
    Check(Step(&t) && Pad::IsDown(t, eA), "A is down");
    PushWindowEvent(SDL_EVENT_WINDOW_FOCUS_LOST);
    PushWindowEvent(SDL_EVENT_WINDOW_FOCUS_GAINED);
    Drain();
    Check(Step(&t) && Pad::IsReleased(t, eA) && !t.nDown, "released");
    Check(t.nCancelled == t.nReleased, "and cancelled");
    Check(!Step(&t), "and not pressed again while held");
    PadSet(tPad, SDL_GAMEPAD_BUTTON_SOUTH, false);
    Step(&t);

    Begin("capture");
    Pad::Binding tBinding;
    Check(Pad::PollCapture(&tBinding) == Pad::kCaptureOff, "none runs");
    PadSet(tPad, SDL_GAMEPAD_BUTTON_SOUTH, true);
    Step(&t);
    Pad::StartCapture(Pad::kContextGame);
    Check(Step(&t) && Pad::IsReleased(t, eA) && !t.nDown, "starting one releases what was held");
    Check(Pad::PollCapture(&tBinding) == Pad::kCaptureWaiting, "it waits for every button up");
    PadSet(tPad, SDL_GAMEPAD_BUTTON_SOUTH, false);
    Check(Pad::PollCapture(&tBinding) == Pad::kCaptureWaiting, "armed");
    PadSet(tPad, SDL_GAMEPAD_BUTTON_EAST, true);
    Check(!Step(&t), "no commands while it runs");
    Check(Pad::PollCapture(&tBinding) == Pad::kCaptureDone &&
              Pad::SameBinding(tBinding, {Pad::kPadB, Pad::kLayerBase}),
          "B is taken");
    Check(Pad::PollCapture(&tBinding) == Pad::kCaptureOff, "and it is over");
    Check(!Step(&t), "the chosen button is no command while held");
    PadSet(tPad, SDL_GAMEPAD_BUTTON_EAST, false);
    Step(&t);
    Pad::StartCapture(Pad::kContextGame);
    Pad::CancelCapture();
    Check(Pad::PollCapture(&tBinding) == Pad::kCaptureOff, "cancelled by the caller");
    Pad::StartCapture(Pad::kContextGame);
    DetachPad(tPad);
    Check(Pad::PollCapture(&tBinding) == Pad::kCaptureCancelled, "cancelled when the pad leaves");
    Check(Pad::PollCapture(&tBinding) == Pad::kCaptureOff, "reported once");
    tPad = AttachPad();
    Pad::StartCapture(Pad::kContextGame);
    Check(Pad::PollCapture(&tBinding) == Pad::kCaptureWaiting, "it waits for a pad not used yet");
    PadSet(tPad, SDL_GAMEPAD_BUTTON_EAST, true);
    Check(Pad::PollCapture(&tBinding) == Pad::kCaptureWaiting, "the press that takes the pad up only arms it");
    PadSet(tPad, SDL_GAMEPAD_BUTTON_EAST, false);
    Check(Pad::PollCapture(&tBinding) == Pad::kCaptureWaiting, "armed with every button up");
    PadSet(tPad, SDL_GAMEPAD_BUTTON_EAST, true);
    Check(Pad::PollCapture(&tBinding) == Pad::kCaptureDone &&
              Pad::SameBinding(tBinding, {Pad::kPadB, Pad::kLayerBase}),
          "the next press is taken");
    PadSet(tPad, SDL_GAMEPAD_BUTTON_EAST, false);
    DetachPad(tPad);
    Step(&t);

    Begin("button labels");
    Pad::ButtonLabel tLabel;
    Pad::GetButtonLabel(Pad::kPadA, &tLabel);
    Check(tLabel.eShape == Pad::kLabelCircle && !strcmp(tLabel.szText, "A"), "an Xbox pad's without one");
    Pad::GetButtonLabel(Pad::kPadUp, &tLabel);
    Check(tLabel.eShape == Pad::kLabelCross && tLabel.eDirection == Pad::kDirUp, "the D-pad");
    Pad::GetButtonLabel(Pad::kPadRightStickLeft, &tLabel);
    Check(tLabel.eShape == Pad::kLabelStick && tLabel.eDirection == Pad::kDirLeft && !strcmp(tLabel.szText, "R"),
          "a stick direction");
    Pad::GetButtonLabel(Pad::kPadNone, &tLabel);
    Check(tLabel.eShape == Pad::kLabelNone, "not bound");
    tPad = AttachPad(0x054c, 0x0ce6);  // a DualSense
    PadSet(tPad, SDL_GAMEPAD_BUTTON_SOUTH, true);
    Pad::GetButtonLabel(Pad::kPadA, &tLabel);
    Check(tLabel.eShape == Pad::kLabelPsCross, "a PlayStation pad's bottom button is a cross");
    DetachPad(tPad);
    Step(&t);
}

// No input may follow a reset, so a tilt or pull from before it counts for nothing until its stick or trigger reports again.
static void CheckReset() {
    const Pad::Settings tSaved = Pad::GetSettings();
    Pad::Settings tSettings = tSaved;
    Pad::SetBinding(&tSettings, Pad::kCmdMenuRight, 1, {Pad::kPadLeftStickRight, Pad::kLayerBase});
    Pad::SaveSettings(tSettings);
    Pad::Intent t;
    TestPad tPad = AttachPad();
    // SDL takes an axis's first report as its rest: a move of another axis reports these at rest.
    PadTilt(tPad, SDL_GAMEPAD_AXIS_RIGHTY, 0.01f);
    PadSet(tPad, SDL_GAMEPAD_BUTTON_SOUTH, true);
    PadSet(tPad, SDL_GAMEPAD_BUTTON_SOUTH, false);
    Step(&t, Pad::kContextMenu);
    Step(&t, Pad::kContextMenu);

    Begin("reset: a tilted stick is at rest until it reports again");
    PadTilt(tPad, SDL_GAMEPAD_AXIS_LEFTX, 1.0f);
    Check(Step(&t, Pad::kContextMenu) && t.fMoveX > 0.9f && Pad::IsPressed(t, Pad::kCmdMenuRight), "tilted right");
    PushWindowEvent(SDL_EVENT_WINDOW_FOCUS_LOST);
    PushWindowEvent(SDL_EVENT_WINDOW_FOCUS_GAINED);
    Drain();
    Check(RawPad().bConnected && RawPad().afAxes[Pad::kAxisLeftX] == 0.0f, "the tilt is not read");
    Step(&t, Pad::kContextMenu);
    Check(t.fMoveX == 0.0f && !t.nDown && Pad::IsReleased(t, Pad::kCmdMenuRight), "released, no walk");
    Check(!Step(&t, Pad::kContextMenu), "and none later");
    MoveMouse();
    Check(Pad::ActiveDevice() == Pad::kDeviceMouse, "the mouse may take over");
    PadTilt(tPad, SDL_GAMEPAD_AXIS_LEFTX, 0.8f);
    Step(&t, Pad::kContextMenu);
    Check(Pad::ActiveDevice() == Pad::kDevicePad && t.fMoveX > 0.5f, "a new report gives the new value");
    Check(!t.nDown && !t.nPressed, "the direction held through the reset is no press");
    PadTilt(tPad, SDL_GAMEPAD_AXIS_LEFTX, 0.0f);
    Step(&t, Pad::kContextMenu);
    PadTilt(tPad, SDL_GAMEPAD_AXIS_LEFTX, 1.0f);
    Check(Step(&t, Pad::kContextMenu) && Pad::IsPressed(t, Pad::kCmdMenuRight), "centred and tilted again is one");
    PadTilt(tPad, SDL_GAMEPAD_AXIS_LEFTX, 0.0f);
    Step(&t);

    Begin("reset: the aiming stick's real place");
    float fAimX = 0.0f, fAimY = 0.0f;
    PadTilt(tPad, SDL_GAMEPAD_AXIS_RIGHTX, 0.9f);
    Check(Pad::GetAimStick(&fAimX, &fAimY) && fAimX > 0.8f, "tilted");
    Pad::ResetPad();
    Check(RawPad().afAxes[Pad::kAxisRightX] == 0.0f && Pad::GetAimStick(&fAimX, &fAimY) && fAimX > 0.8f, "still tilted, though read as rest");
    PushWindowEvent(SDL_EVENT_WINDOW_FOCUS_LOST);
    PushWindowEvent(SDL_EVENT_WINDOW_FOCUS_GAINED);
    Drain();
    Check(Pad::GetAimStick(&fAimX, &fAimY) && fAimX > 0.8f, "nor is the focus lost a rest");
    PadTilt(tPad, SDL_GAMEPAD_AXIS_RIGHTX, 0.0f);
    Check(Pad::GetAimStick(&fAimX, &fAimY) && fAimX == 0.0f, "let go");
    Step(&t);

    Begin("reset: a pulled trigger likewise");
    const Pad::Command eRT = Pad::FindBinding(Pad::GetSettings(), Pad::kContextGame, {Pad::kPadRT, Pad::kLayerBase});
    PadTilt(tPad, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER, 1.0f);
    Check(Step(&t) && Pad::IsDown(t, eRT), "pulled");
    Pad::ResetPad();
    Check(RawPad().afAxes[Pad::kAxisRightTrigger] == 0.0f, "the pull is not read");
    Check(Step(&t) && Pad::IsReleased(t, eRT) && !t.nDown, "released");
    MoveMouse();
    Check(Pad::ActiveDevice() == Pad::kDeviceMouse, "the mouse may take over");
    Step(&t);
    Pad::ResetPad();  // a second one before the trigger reports
    PadTilt(tPad, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER, 0.8f);
    Step(&t);
    Check(RawPad().afAxes[Pad::kAxisRightTrigger] > 0.5f, "a new report gives the new value");
    Check(!t.nDown && !t.nPressed, "still the pull from before, no press");
    PadTilt(tPad, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER, -1.0f);
    Step(&t);
    PadTilt(tPad, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER, 1.0f);
    Check(Step(&t) && Pad::IsPressed(t, eRT), "let go and pulled again is one");

    Begin("capture: a trigger held when it starts is not taken");
    Pad::Binding tBinding;
    Pad::StartCapture(Pad::kContextGame);
    Check(Pad::PollCapture(&tBinding) == Pad::kCaptureWaiting, "waiting");
    PadTilt(tPad, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER, 0.8f);
    Check(Pad::PollCapture(&tBinding) == Pad::kCaptureWaiting, "a tremble of the held trigger chooses nothing");
    PadTilt(tPad, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER, -1.0f);
    Check(Pad::PollCapture(&tBinding) == Pad::kCaptureWaiting, "let go");
    PadTilt(tPad, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER, 1.0f);
    Check(Pad::PollCapture(&tBinding) == Pad::kCaptureDone &&
              Pad::SameBinding(tBinding, {Pad::kPadRT, Pad::kLayerBase}),
          "the next pull is taken");
    PadTilt(tPad, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER, -1.0f);
    DetachPad(tPad);
    Step(&t);
    Step(&t);
    Pad::SaveSettings(tSaved);
}

static void PadHold(const TestPad& tPad, bool bTrigger, bool bDown);

// Let go and pressed again between two steps: the game gets the release, then the press.
static void CheckRepress() {
    Pad::Intent t;
    TestPad tPad = AttachPad();
    // SDL takes an axis's first report as its rest: a move of another axis reports these at rest.
    PadTilt(tPad, SDL_GAMEPAD_AXIS_RIGHTY, 0.01f);
    PadSet(tPad, SDL_GAMEPAD_BUTTON_SOUTH, true);
    PadSet(tPad, SDL_GAMEPAD_BUTTON_SOUTH, false);
    Step(&t);
    Step(&t);
    for (int i = 0; i < 2; i++) {
        const bool bTrigger = i != 0;
        const Pad::PadButton eButton = bTrigger ? Pad::kPadRT : Pad::kPadA;
        const Pad::Command eCommand = Pad::FindBinding(Pad::GetSettings(), Pad::kContextGame, {eButton, Pad::kLayerBase});
        const uint64_t nBit = Pad::CommandBit(eCommand);

        Begin(bTrigger ? "a trigger let go and pulled again between two steps"
                       : "a button let go and pressed again between two steps");
        PadHold(tPad, bTrigger, true);
        Drain();
        Check(Step(&t) && t.nPressed == nBit, "held");
        PadHold(tPad, bTrigger, false);
        PadHold(tPad, bTrigger, true);
        Drain();
        Step(&t);
        Check(t.nReleased == nBit && !t.nCancelled && !t.nDown && !t.nPressed, "first the release, let go");
        Step(&t);
        Check(t.nPressed == nBit && t.nDown == nBit && !t.nReleased, "then the press");
        Step(&t);
        Check(!t.nPressed && !t.nReleased && t.nDown == nBit, "and it stays held");

        PadHold(tPad, bTrigger, false);
        PadHold(tPad, bTrigger, true);
        PadHold(tPad, bTrigger, false);
        Drain();
        Step(&t);
        Check(t.nReleased == nBit && !t.nDown, "with a tap after it: the release");
        Step(&t);
        Check(t.nPressed == nBit, "the tap's press");
        Step(&t);
        Check(t.nReleased == nBit && !t.nDown, "and its release");
        Check(!Step(&t), "then at rest");

        PadHold(tPad, bTrigger, true);
        Drain();
        Step(&t);
        Pad::ResetPad();
        PadHold(tPad, bTrigger, false);
        PadHold(tPad, bTrigger, true);
        Drain();
        Step(&t);
        Check(t.nReleased == nBit && t.nCancelled == nBit && !t.nDown, "held through a reset: cancelled");
        Step(&t);
        Check(t.nPressed == nBit, "and the press after it counts");
        PadHold(tPad, bTrigger, false);
        Drain();
        Step(&t);
        Step(&t);
    }

    Begin("a trigger that trembles and is let go is pressed once");
    const Pad::Command eRT = Pad::FindBinding(Pad::GetSettings(), Pad::kContextGame, {Pad::kPadRT, Pad::kLayerBase});
    PadTilt(tPad, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER, 1.0f);
    Check(Step(&t) && Pad::IsPressed(t, eRT), "pulled");
    PadTilt(tPad, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER, 0.8f);
    PadTilt(tPad, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER, -1.0f);
    Check(Step(&t) && Pad::IsReleased(t, eRT) && !t.nPressed, "let go");
    Check(!Step(&t), "and then at rest");
    DetachPad(tPad);
    Step(&t);
}

// A held stick or trigger lets go lower than it presses, and a reset forgets that it was held.
static void CheckThresholds() {
    const Pad::Settings tSaved = Pad::GetSettings();
    Pad::Settings tSettings = tSaved;
    Pad::SetBinding(&tSettings, Pad::kCmdMenuRight, 1, {Pad::kPadLeftStickRight, Pad::kLayerBase});
    Pad::SaveSettings(tSettings);
    Pad::Intent t;
    TestPad tPad = AttachPad();
    // SDL takes an axis's first report as its rest: a move of another axis reports these at rest.
    PadTilt(tPad, SDL_GAMEPAD_AXIS_RIGHTY, 0.01f);
    PadSet(tPad, SDL_GAMEPAD_BUTTON_SOUTH, true);
    PadSet(tPad, SDL_GAMEPAD_BUTTON_SOUTH, false);
    Step(&t);
    Step(&t);
    // A trigger's pull of 0 to 1 is the joystick's -1 to 1.
    const auto Pull = [&](float fPull) { PadTilt(tPad, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER, 2.0f * fPull - 1.0f); };
    const auto Tilt = [&](float fTilt) { PadTilt(tPad, SDL_GAMEPAD_AXIS_LEFTX, fTilt > 0.0f ? 0.2f + 0.8f * fTilt : 0.0f); };

    Begin("a trigger trembling at its point is pressed once");
    const Pad::Command eRT = Pad::FindBinding(Pad::GetSettings(), Pad::kContextGame, {Pad::kPadRT, Pad::kLayerBase});
    Pull(0.55f);
    Check(Step(&t) && Pad::IsPressed(t, eRT), "pressed");
    const float afPulls[] = {0.47f, 0.53f, 0.45f, 0.51f, 0.42f};
    for (const float fPull : afPulls) {
        Pull(fPull);
        Step(&t);
        Check(Pad::IsDown(t, eRT) && !t.nPressed && !t.nReleased, "still the one press");
    }
    Pull(0.3f);
    Check(Step(&t) && Pad::IsReleased(t, eRT), "let go");
    Pull(0.47f);
    Check(!Step(&t), "and short of the point it is not down again");
    Pull(0.55f);
    Step(&t);
    Pull(0.0f);
    Pull(0.47f);
    Step(&t);
    Check(Pad::IsReleased(t, eRT) && !t.nDown && !t.nPressed, "let go between two steps, then short of the point");
    Check(!Step(&t), "is no press");
    Pull(0.0f);

    Begin("a stick trembling at its point is pressed once");
    Step(&t, Pad::kContextMenu);
    Tilt(0.55f);
    Check(Step(&t, Pad::kContextMenu) && Pad::IsPressed(t, Pad::kCmdMenuRight), "pressed");
    const float afTilts[] = {0.47f, 0.53f, 0.45f, 0.42f};
    for (const float fTilt : afTilts) {
        Tilt(fTilt);
        Step(&t, Pad::kContextMenu);
        Check(Pad::IsDown(t, Pad::kCmdMenuRight) && !t.nReleased, "still down");
    }
    Tilt(0.3f);
    Step(&t, Pad::kContextMenu);
    Check(Pad::IsReleased(t, Pad::kCmdMenuRight), "let go");
    Tilt(0.0f);
    Step(&t);

    Begin("a reset forgets what was held");
    Pull(0.9f);
    Step(&t);
    Pad::ResetPad();
    Step(&t);
    Pull(0.47f);
    MoveMouse();
    Check(Pad::ActiveDevice() == Pad::kDeviceMouse, "a trigger short of its point does not hold");
    Step(&t);
    Pull(0.55f);
    Check(Step(&t) && Pad::IsPressed(t, eRT), "and the point is a press");
    Pull(0.0f);
    DetachPad(tPad);
    Step(&t);
    Step(&t);
    Pad::SaveSettings(tSaved);
}

// A button or the right trigger, in SDL only: the event stays queued until the next pump.
static void PadHold(const TestPad& tPad, bool bTrigger, bool bDown) {
    if (bTrigger) {
        SDL_SetJoystickVirtualAxis(tPad.pJoystick, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER,
                                   bDown ? SDL_JOYSTICK_AXIS_MAX : SDL_JOYSTICK_AXIS_MIN);
    } else {
        SDL_SetJoystickVirtualButton(tPad.pJoystick, SDL_GAMEPAD_BUTTON_SOUTH, bDown);
    }
    SDL_UpdateJoysticks();
}

// SDL's state is ahead of its events: a step in between must not take the edge the event brings.
static void CheckLateEvents(const TestPad& tPad, bool bTrigger, bool bFromTouch) {
    char szName[80];
    snprintf(szName, sizeof(szName), "a step before the event: %s, from the %s", bTrigger ? "a trigger" : "a button",
             bFromTouch ? "finger" : "mouse");
    Begin(szName);
    const Pad::PadButton eButton = bTrigger ? Pad::kPadRT : Pad::kPadA;
    const Pad::Command eCommand = Pad::FindBinding(Pad::GetSettings(), Pad::kContextGame, {eButton, Pad::kLayerBase});
    const uint64_t nBit = Pad::CommandBit(eCommand);
    Check(nBit != 0, "it is bound in the game");
    Pad::Intent t;
    if (bFromTouch) {
        PushFinger(SDL_EVENT_FINGER_DOWN, 1);
        PushFinger(SDL_EVENT_FINGER_UP, 1);
        Drain();
    } else {
        MoveMouse();
    }
    Step(&t);
    Check(t.eDevice == (bFromTouch ? Pad::kDeviceTouch : Pad::kDeviceMouse), "the other device has it");

    PadHold(tPad, bTrigger, true);
    Step(&t);
    Check(!t.nPressed && !t.nDown, "nothing before the event");
    Drain();
    Step(&t);
    Check(t.eDevice == Pad::kDevicePad && t.nPressed == nBit && t.nDown == nBit, "one press, as the pad's");
    Step(&t);
    Check(!t.nPressed && t.nDown == nBit, "no second press");

    PadHold(tPad, bTrigger, false);
    Step(&t);
    Check(t.nDown == nBit && !t.nReleased, "still down before the release's event");
    Drain();
    Step(&t);
    Check(t.nReleased == nBit && !t.nDown && !t.nPressed, "one release");
    Step(&t);
    Check(!t.nReleased && !t.nPressed && !t.nDown, "then at rest");
}

static void CheckPadState() {
    TestPad tPad = AttachPad();
    PadSet(tPad, SDL_GAMEPAD_BUTTON_SOUTH, true);
    PadSet(tPad, SDL_GAMEPAD_BUTTON_SOUTH, false);
    Pad::Intent t;
    Step(&t);
    Step(&t);
    for (int i = 0; i < 4; i++) {
        CheckLateEvents(tPad, (i & 1) != 0, (i & 2) == 0);
    }

    Begin("a trigger pulled and let go between two steps");
    const Pad::Command eRT = Pad::FindBinding(Pad::GetSettings(), Pad::kContextGame, {Pad::kPadRT, Pad::kLayerBase});
    PadHold(tPad, true, true);
    PadHold(tPad, true, false);
    Drain();
    Check(Step(&t) && Pad::IsPressed(t, eRT), "is a press");
    Check(Step(&t) && Pad::IsReleased(t, eRT) && !t.nDown, "and then a release");

    Begin("SDL drops presses without focus, not releases");
    DetachPad(tPad);
    tPad = AttachPad();
    // SDL takes an axis's first report as its rest: a move of another axis reports these at rest.
    PadTilt(tPad, SDL_GAMEPAD_AXIS_RIGHTY, 0.01f);
    PadSet(tPad, SDL_GAMEPAD_BUTTON_SOUTH, true);
    PadTilt(tPad, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER, 1.0f);
    PadTilt(tPad, SDL_GAMEPAD_AXIS_LEFTX, 1.0f);
    SDL_SetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS, "0");
    PadSet(tPad, SDL_GAMEPAD_BUTTON_SOUTH, false);
    PadTilt(tPad, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER, -1.0f);
    PadTilt(tPad, SDL_GAMEPAD_AXIS_LEFTX, 0.0f);
    Pad::PadRaw tRaw = RawPad();
    Check(tRaw.bConnected && !tRaw.nButtons && tRaw.afAxes[Pad::kAxisRightTrigger] == 0.0f &&
              tRaw.afAxes[Pad::kAxisLeftX] == 0.0f,
          "all let go");
    PadSet(tPad, SDL_GAMEPAD_BUTTON_SOUTH, true);
    Check(!RawPad().nButtons, "a press SDL drops is not held");
    PadSet(tPad, SDL_GAMEPAD_BUTTON_SOUTH, false);
    SDL_SetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS, "1");
    Step(&t);
    Step(&t);

    Begin("a new mapping leaves nothing down");
    PadSet(tPad, SDL_GAMEPAD_BUTTON_SOUTH, true);
    Step(&t);
    SDL_Event tEvent;
    SDL_zero(tEvent);
    tEvent.type = SDL_EVENT_GAMEPAD_REMAPPED;
    tEvent.gdevice.which = tPad.nId;
    SDL_PushEvent(&tEvent);
    Drain();
    Check(RawPad().bConnected && !RawPad().nButtons, "the pad starts at rest");
    Check(Step(&t) && !t.nDown && t.nReleased, "released");
    PadSet(tPad, SDL_GAMEPAD_BUTTON_SOUTH, false);
    Step(&t);

    Begin("another pad's state when it takes over");
    TestPad tSecond = AttachPad();
    PadSet(tSecond, SDL_GAMEPAD_BUTTON_WEST, true);
    DetachPad(tPad);
    PadSet(tSecond, SDL_GAMEPAD_BUTTON_EAST, true);
    Check(RawPad().nButtons == (Pad::ButtonBit(Pad::kPadX) | Pad::ButtonBit(Pad::kPadB)),
          "with what it has held since before");
    DetachPad(tSecond);
    Step(&t);
    Step(&t);

    Begin("a button down when the pad is opened");
    tPad = AttachPad(0, 0, false);  // held before the pad is opened
    PadSet(tPad, SDL_GAMEPAD_BUTTON_SOUTH, true, false);
    Drain();
    Check(!Step(&t) && !RawPad().bConnected, "it does nothing by itself");
    PadSet(tPad, SDL_GAMEPAD_BUTTON_EAST, true);
    Check(RawPad().nButtons == Pad::ButtonBit(Pad::kPadB), "nor with another button");
    PadSet(tPad, SDL_GAMEPAD_BUTTON_EAST, false);
    PadSet(tPad, SDL_GAMEPAD_BUTTON_SOUTH, false);
    PadSet(tPad, SDL_GAMEPAD_BUTTON_SOUTH, true);
    Check(RawPad().nButtons == Pad::ButtonBit(Pad::kPadA), "pressed again, it counts");
    DetachPad(tPad);
    Step(&t);
    Step(&t);
}

// ---- fingers ----

static uint64_t s_nAheadMs;  // added to the clock for fingers and steps, so that no test waits

static void Finger(SDL_EventType nType, SDL_FingerID nFinger, float fX, float fY) {
    SDL_Event e;
    SDL_zero(e);
    e.type = nType;
    e.tfinger.timestamp = SDL_MS_TO_NS(Pad::NowMs() + s_nAheadMs);
    e.tfinger.windowID = s_nWindowId;
    e.tfinger.touchID = 1;
    e.tfinger.fingerID = nFinger;
    e.tfinger.x = fX / (float)kClientWidth;
    e.tfinger.y = fY / (float)kClientHeight;
    SDL_PushEvent(&e);
}

static void FingerTap(float fX, float fY) {
    Finger(SDL_EVENT_FINGER_DOWN, 1, fX, fY);
    Finger(SDL_EVENT_FINGER_UP, 1, fX, fY);
}

// One turn of the game's loop: the window's messages, then the frame's step. The log holds what the messages of this turn were.
static void Turn(Pad::Intent* pIntent, Pad::Context eContext = Pad::kContextGame) {
    s_nLog = 0;
    Drain();
    Pad::ReadIntent(eContext, Pad::NowMs() + s_nAheadMs, pIntent);
}

static int CountMsg(UINT uMsg) {
    int nCount = 0;
    for (int i = 0; i < s_nLog; i++) {
        nCount += s_aLog[i].uMsg == uMsg;
    }
    return nCount;
}

static int CountButtons() {
    return CountMsg(0x0201) + CountMsg(0x0202) + CountMsg(0x0203) + CountMsg(0x0204) + CountMsg(0x0205);
}

static bool IsAt(UINT uMsg, int nX, int nY) {
    const Logged* p = Find(uMsg);
    return p && (int)(uint16_t)p->lParam == nX && (int)(uint16_t)(p->lParam >> 16) == nY;
}

static bool FindTouchControl(Pad::Command eCommand, Pad::TouchControl* pControl) {
    Pad::TouchControl aControls[Pad::kMaxTouchControls];
    const int nControls = Pad::GetTouchControls(aControls, Pad::kMaxTouchControls);
    for (int i = 0; i < nControls; i++) {
        if (aControls[i].eCommand == eCommand) {
            *pControl = aControls[i];
            return true;
        }
    }
    return false;
}

static void SettleFingers(Pad::Context eContext) {
    Pad::Intent t;
    for (int i = 0; i < 4; i++) {
        Turn(&t, eContext);
    }
}

static void CheckGameFingers() {
    const UINT kMove = 0x0200, kLDown = 0x0201, kLUp = 0x0202;
    Pad::Intent t;
    MoveMouse();
    FingerTap(320, 100);
    SettleFingers(Pad::kContextGame);

    Begin("finger: a tap shorter than a step");
    FingerTap(330, 240);
    Turn(&t);
    Check(Pad::ActiveDevice() == Pad::kDeviceTouch && Pad::IsTouchPointerDown() && CountButtons() == 0, "first only the move");
    Turn(&t);
    Check(IsAt(kMove, 330, 240) && CountButtons() == 0, "which arrives with no button");
    Check(Pad::IsTouchPointerDown(), "the finger has the pointer");
    Turn(&t);
    Check(IsAt(kLDown, 330, 240) && CountButtons() == 1 && Pad::IsTouchPointerDown(), "then the press");
    Turn(&t);
    Check(IsAt(kLUp, 330, 240) && CountButtons() == 1, "then the release");
    Check(!Pad::IsTouchPointerDown(), "and the pointer is free again");
    Turn(&t);
    Check(CountButtons() == 0, "nothing after it");

    Begin("finger: two taps in one step");
    FingerTap(330, 240);
    FingerTap(400, 200);
    int nDown = 0, nUp = 0;
    bool bOrder = true;
    for (int i = 0; i < 12; i++) {
        Turn(&t);
        for (int j = 0; j < s_nLog; j++) {
            nDown += s_aLog[j].uMsg == kLDown || s_aLog[j].uMsg == 0x0203;
            nUp += s_aLog[j].uMsg == kLUp;
            bOrder = bOrder && nDown - nUp >= 0 && nDown - nUp <= 1;
        }
    }
    Check(nDown == 2 && nUp == 2 && bOrder, "two presses and two releases, in turn");

    Begin("finger: held and moved");
    Finger(SDL_EVENT_FINGER_DOWN, 1, 330, 240);
    for (int i = 0; i < 3; i++) {
        Turn(&t);
    }
    Check(CountMsg(kLDown) == 1, "pressed");
    Finger(SDL_EVENT_FINGER_MOTION, 1, 420, 180);
    Turn(&t);
    Turn(&t);
    Check(IsAt(kMove, 420, 180) && CountButtons() == 0 && Pad::IsTouchPointerDown(), "the pointer follows, still down");
    Finger(SDL_EVENT_FINGER_UP, 1, 420, 180);
    Turn(&t);
    Turn(&t);
    Check(IsAt(kLUp, 420, 180) && CountButtons() == 1, "let go where it lifts");
    SettleFingers(Pad::kContextGame);

    Begin("finger: taken away by the system");
    Finger(SDL_EVENT_FINGER_DOWN, 1, 330, 240);
    for (int i = 0; i < 3; i++) {
        Turn(&t);
    }
    Finger(SDL_EVENT_FINGER_CANCELED, 1, 330, 240);
    Turn(&t);
    Turn(&t);
    Check(CountMsg(kLUp) == 1 && !Pad::IsTouchPointerDown(), "the button goes up");
    SettleFingers(Pad::kContextGame);

    Begin("finger: the window loses the focus");
    Finger(SDL_EVENT_FINGER_DOWN, 1, 330, 240);
    for (int i = 0; i < 3; i++) {
        Turn(&t);
    }
    PushWindowEvent(SDL_EVENT_WINDOW_FOCUS_LOST);
    Turn(&t);
    Check(IsAt(kLUp, 330, 240) && CountButtons() == 1, "the release arrives, where the finger was");
    PushWindowEvent(SDL_EVENT_WINDOW_FOCUS_GAINED);
    Finger(SDL_EVENT_FINGER_UP, 1, 330, 240);
    Turn(&t);
    Turn(&t);
    Turn(&t);
    Check(CountButtons() == 0 && !Pad::IsTouchPointerDown(), "the finger's own end does nothing more");

    // k: the steps the finger has had, so the press is waiting, sent, or arrived.
    for (int k = 1; k <= 3; k++) {
        for (int j = 0; j < 2; j++) {
            Begin(j ? "finger: down as the mouse takes over" : "finger: down as a menu opens");
            Finger(SDL_EVENT_FINGER_DOWN, 1, 330, 240);
            nDown = nUp = 0;
            const auto Count = [&](Pad::Context eContext) {
                Turn(&t, eContext);
                nDown += CountMsg(kLDown) + CountMsg(0x0203);
                nUp += CountMsg(kLUp);
            };
            for (int i = 0; i < k; i++) {
                Count(Pad::kContextGame);
            }
            if (j) {
                PushMotion(100, (float)(100 + k));
            }
            const Pad::Context eAfter = j ? Pad::kContextGame : Pad::kContextMenu;
            for (int i = 0; i < 4; i++) {
                Count(eAfter);
            }
            Finger(SDL_EVENT_FINGER_UP, 1, 330, 240);
            for (int i = 0; i < 4; i++) {
                Count(eAfter);
            }
            char sz[96];
            snprintf(sz, sizeof(sz), "after %d steps: %d down, %d up", k, nDown, nUp);
            Check(nDown == (k > 1) && nUp == nDown && !Pad::IsTouchPointerDown(), sz);
            FingerTap(320, 100);  // after the mouse the first finger only shows the controls
            SettleFingers(Pad::kContextGame);
        }
    }

    Begin("finger: a press taken away is marked");
    Finger(SDL_EVENT_FINGER_DOWN, 1, 330, 240);
    for (int i = 0; i < 3; i++) {
        Turn(&t);
    }
    Turn(&t, Pad::kContextMenu);
    Turn(&t, Pad::kContextMenu);
    const Logged* pUp = Find(kLUp);
    Check(IsAt(kLUp, 321, 0) && pUp && (pUp->wParam & Pad::kOwnCancelFlag), "and let go at the top, off everything");
    Finger(SDL_EVENT_FINGER_UP, 1, 330, 240);
    SettleFingers(Pad::kContextGame);
    FingerTap(330, 240);
    int nMarked = 0;
    for (int i = 0; i < 5; i++) {
        Turn(&t);
        pUp = Find(kLUp);
        nMarked += pUp ? 1 + 10 * ((pUp->wParam & Pad::kOwnCancelFlag) != 0) : 0;
    }
    Check(nMarked == 1, "a finger that lifts is not");

    // Last: from the first drawn frame on, every press waits for one.
    Begin("finger: a press waits for a drawn frame");
    Pad::NoteFrameDrawn();
    FingerTap(330, 240);
    Turn(&t);
    Pad::NoteFrameDrawn();  // under way before the game had the move
    for (int i = 0; i < 5; i++) {
        Turn(&t);
        Check(CountButtons() == 0 && Pad::IsTouchPointerDown(), "none yet, and the pointer stays though the finger has lifted");
    }
    Pad::NoteFrameDrawn();
    Turn(&t);
    Turn(&t);
    Check(IsAt(kLDown, 330, 240), "then the press");
    Turn(&t);
    Check(IsAt(kLUp, 330, 240) && !Pad::IsTouchPointerDown(), "and the release");
    FingerTap(400, 200);
    Turn(&t);
    Turn(&t);
    Turn(&t);
    Check(CountButtons() == 0, "the next one waits again");
    s_nAheadMs += 250;
    Turn(&t);
    Turn(&t);
    Check(IsAt(kLDown, 400, 200), "250 ms at most");
    SettleFingers(Pad::kContextGame);
}

static float s_fDoneX;  // the remapping screen's Done, found by CheckMenuFingers

static void CheckMenuFingers() {
    const UINT kMove = 0x0200, kLDown = 0x0201, kLUp = 0x0202, kRDown = 0x0204, kRUp = 0x0205;
    Pad::Intent t;
    FingerTap(320, 100);
    SettleFingers(Pad::kContextMenu);

    Begin("finger: a tap in a menu");
    Finger(SDL_EVENT_FINGER_DOWN, 1, 330, 240);
    for (int i = 0; i < 3; i++) {
        Turn(&t, Pad::kContextMenu);
        Check(CountButtons() == 0, "no button while the finger is down");
    }
    Finger(SDL_EVENT_FINGER_UP, 1, 330, 240);
    Turn(&t, Pad::kContextMenu);
    float fX = 0, fY = 0;
    Check(Pad::GetTouchTap(&fX, &fY, false) && fX == 330 && fY == 240, "the tap can be taken in the step before its click");
    Turn(&t, Pad::kContextMenu);
    Check(CountButtons() == 0 && !Pad::GetTouchTap(&fX, &fY, false), "for that step only");
    Turn(&t, Pad::kContextMenu);
    Check(IsAt(kLDown, 330, 240) && IsAt(kLUp, 330, 240) && CountButtons() == 2, "a click on the release");
    SettleFingers(Pad::kContextMenu);

    Begin("finger: a tap that is taken");
    FingerTap(330, 240);
    Turn(&t, Pad::kContextMenu);
    Check(Pad::GetTouchTap(&fX, &fY, true) && !Pad::GetTouchTap(&fX, &fY, true), "once");
    for (int i = 0; i < 4; i++) {
        Turn(&t, Pad::kContextMenu);
        Check(CountButtons() == 0, "is no click");
    }

    Begin("finger: 0.4 s in a menu");
    Finger(SDL_EVENT_FINGER_DOWN, 1, 330, 240);
    Turn(&t, Pad::kContextMenu);
    s_nAheadMs += 390;
    Turn(&t, Pad::kContextMenu);
    s_nAheadMs += 20;
    int nRight = 0, nLeft = 0;
    for (int i = 0; i < 4; i++) {
        Turn(&t, Pad::kContextMenu);
        nRight += CountMsg(kRDown) == 1 && CountMsg(kRUp) == 1 && IsAt(kRDown, 330, 240);
        nLeft += CountMsg(kLDown) + CountMsg(kLUp);
    }
    Finger(SDL_EVENT_FINGER_UP, 1, 330, 240);
    for (int i = 0; i < 4; i++) {
        Turn(&t, Pad::kContextMenu);
        nRight += CountMsg(kRDown);
        nLeft += CountMsg(kLDown) + CountMsg(kLUp);
    }
    Check(nRight == 1 && nLeft == 0, "one right click, and none on the release");

    Begin("finger: a drag in a menu");
    Finger(SDL_EVENT_FINGER_DOWN, 1, 330, 240);
    Turn(&t, Pad::kContextMenu);
    Finger(SDL_EVENT_FINGER_MOTION, 1, 400, 200);
    Turn(&t, Pad::kContextMenu);
    s_nAheadMs += 1000;
    Turn(&t, Pad::kContextMenu);
    Check(IsAt(kMove, 400, 200) && CountButtons() == 0, "moves the pointer");
    Finger(SDL_EVENT_FINGER_UP, 1, 400, 200);
    for (int i = 0; i < 4; i++) {
        Turn(&t, Pad::kContextMenu);
        Check(CountButtons() == 0, "and never clicks");
    }

    Begin("finger: taps on the remapping screen");
    Pad::OpenRemapScreen();
    SettleFingers(Pad::kContextMenu);
    int nToGame = 0;
    // Done is on the right of the title: nothing else there changes a setting.
    for (int nX = 632; nX > 320 && Pad::IsRemapScreenOpen(); nX -= 16) {
        s_fDoneX = (float)nX;
        FingerTap(s_fDoneX, 24);
        for (int i = 0; i < 3; i++) {
            Turn(&t, Pad::kContextMenu);
            nToGame += CountButtons();
        }
    }
    Check(!Pad::IsRemapScreenOpen(), "Done closes it");
    Pad::CloseRemapScreen();
    SettleFingers(Pad::kContextMenu);
    Check(nToGame == 0 && CountButtons() == 0, "the game gets none of them");
}

// nTurns turns of a game that says each time what is open, before it reads the intent, and draws each time. The buttons' messages that came.
static int PlayTurns(int nTurns, Pad::Context eContext, uint64_t nScreen, bool bCarrying, const Pad::PadRect& rcUse = {}) {
    Pad::Intent t;
    int nButtons = 0;
    for (int i = 0; i < nTurns; i++) {
        s_nLog = 0;
        Drain();
        nButtons += CountButtons();
        Pad::TouchView tView = {};
        tView.nArmSlot = -1;
        tView.bCarrying = bCarrying;
        tView.rcUse = rcUse;
        Pad::SetTouchView(tView);
        Pad::SetTouchScreen(nScreen);
        Pad::ReadIntent(eContext, Pad::NowMs() + s_nAheadMs, &t);
        Pad::NoteFrameDrawn();
    }
    return nButtons;
}

// The trade page: Accept at 300,200 and Gold at 500,200, each 40 pixels wide and high. Left and right presses that came.
static void TradeTurns(int nTurns, uint32_t nOffer, uint64_t nScreen, int* pnLeft, int* pnRight) {
    Pad::Intent t;
    for (int i = 0; i < nTurns; i++) {
        s_nLog = 0;
        Drain();
        *pnLeft += CountMsg(0x0201);
        *pnRight += CountMsg(0x0204);
        Pad::TouchView tView = {};
        tView.nArmSlot = -1;
        tView.aButtons[0] = {300, 200, 340, 240};
        tView.aButtons[1] = {500, 200, 540, 240};
        tView.nButtons = 2;
        tView.nOffer = nOffer;
        Pad::SetTouchView(tView);
        Pad::SetTouchScreen(nScreen);
        Pad::ReadIntent(Pad::kContextMenu, Pad::NowMs() + s_nAheadMs, &t);
        Pad::NoteFrameDrawn();
    }
}

static void CheckTradeButtons() {
    const struct {
        const char* szWhat;
        float fX;
        int nHeldMs;
        int nChangeMs;  // when the offer changes under the finger, 0 for never
        int nLeft, nRight;
    } kCases[] = {
        {"a tap on Accept", 320, 100, 0, 1, 0},
        {"a finger held on Accept", 320, 1000, 0, 1, 0},
        {"a finger held on Gold", 520, 1000, 0, 1, 0},
        {"a finger held beside them", 420, 1000, 0, 0, 1},
        {"the offer changes under a tap on Accept", 320, 200, 100, 0, 0},
        {"the offer changes under a finger held on Accept", 320, 1000, 200, 0, 0},
        {"the offer changes under a finger held on Gold", 520, 1000, 200, 1, 0},
    };
    uint32_t nOffer = 5;
    int nLeft = 0, nRight = 0;
    for (const auto& t : kCases) {
        Begin(t.szWhat);
        TradeTurns(3, nOffer, 60, &nLeft, &nRight);
        s_nAheadMs += 1000;
        nLeft = nRight = 0;
        Finger(SDL_EVENT_FINGER_DOWN, 1, t.fX, 220);
        for (int nMs = 0; nMs < t.nHeldMs; nMs += 50) {
            nOffer += t.nChangeMs && nMs == t.nChangeMs;
            TradeTurns(1, nOffer, 60, &nLeft, &nRight);
            s_nAheadMs += 50;
        }
        Finger(SDL_EVENT_FINGER_UP, 1, t.fX, 220);
        TradeTurns(5, nOffer, 60, &nLeft, &nRight);
        Check(nLeft == t.nLeft && nRight == t.nRight, t.szWhat);
    }

    Begin("finger: held on Accept as the page opens");
    nLeft = nRight = 0;
    TradeTurns(1, nOffer, 61, &nLeft, &nRight);
    s_nAheadMs += 100;
    Finger(SDL_EVENT_FINGER_DOWN, 1, 320, 220);
    for (int i = 0; i < 20; i++) {
        TradeTurns(1, nOffer, 61, &nLeft, &nRight);
        s_nAheadMs += 50;
    }
    Finger(SDL_EVENT_FINGER_UP, 1, 320, 220);
    TradeTurns(5, nOffer, 61, &nLeft, &nRight);
    Check(nLeft == 0 && nRight == 0, "nothing in the first half second");
    s_nAheadMs += 1000;
    SettleFingers(Pad::kContextMenu);
}

static void CheckNoMenuKeys() {
    Pad::Intent t;
    Pad::TouchControl aControls[Pad::kMaxTouchControls];
    Begin("finger: a screen without Esc and Shift");
    SettleFingers(Pad::kContextMenu);
    FingerTap(330, 240);
    Turn(&t, Pad::kContextMenu);
    Check(Pad::GetTouchControls(aControls, Pad::kMaxTouchControls) > 0, "a menu has them");
    Pad::ShowTouchMenuKeys(false);
    SettleFingers(Pad::kContextMenu);
    Turn(&t, Pad::kContextMenu);
    Check(Pad::GetTouchControls(aControls, Pad::kMaxTouchControls) == 0, "this one has none");
    PlayTurns(1, Pad::kContextMenu, 7, false);
    s_nAheadMs += 600;  // past a new screen's first half second
    FingerTap(330, 240);
    Check(PlayTurns(5, Pad::kContextMenu, 7, false) == 2, "and a tap is still a click");
    SettleFingers(Pad::kContextGame);
    Turn(&t, Pad::kContextGame);
    Check(Pad::GetTouchControls(aControls, Pad::kMaxTouchControls) > 0, "the game keeps its own");
    Pad::ShowTouchMenuKeys(true);
    SettleFingers(Pad::kContextMenu);
    Turn(&t, Pad::kContextMenu);
    Check(Pad::GetTouchControls(aControls, Pad::kMaxTouchControls) > 0, "back again");
}

static void CheckNewScreen() {
    const Pad::Context kMenu = Pad::kContextMenu, kGame = Pad::kContextGame;
    Pad::Intent t;

    Begin("finger: a tap for the screen before");
    SettleFingers(kMenu);
    FingerTap(330, 240);
    Turn(&t, kMenu);
    Pad::SetTouchScreen(7);
    Check(PlayTurns(5, kMenu, 7, false) == 2, "the first screen said is no new one");
    FingerTap(330, 240);
    Check(PlayTurns(6, kMenu, 8, false) == 0, "no click once another is open");
    s_nAheadMs += 490;
    FingerTap(330, 240);
    Check(PlayTurns(5, kMenu, 8, false) == 0, "none in its first half second");
    s_nAheadMs += 20;
    FingerTap(330, 240);
    Check(PlayTurns(5, kMenu, 8, false) == 2, "then again");

    Begin("finger: two taps, and the first opens a screen");
    FingerTap(330, 240);
    FingerTap(330, 240);
    int nButtons = 0;
    for (int i = 0; i < 8; i++) {
        nButtons += PlayTurns(1, kMenu, nButtons ? 9 : 8, false);
    }
    Check(nButtons == 2, "only the first is a click");

    Begin("finger: a tap in the world as a panel closes");
    PlayTurns(3, kGame, 10, false);
    s_nAheadMs += 1;
    FingerTap(330, 240);
    Check(PlayTurns(6, kGame, 10, false) == 2, "at once it counts");
    Finger(SDL_EVENT_FINGER_DOWN, 1, 330, 240);
    s_nAheadMs += 1;
    nButtons = PlayTurns(1, kGame, 11, false) + PlayTurns(4, kGame, 11, false);
    Check(nButtons == 0 && !Pad::IsTouchPointerDown(), "one from before it does not");
    Finger(SDL_EVENT_FINGER_UP, 1, 330, 240);
    Check(PlayTurns(4, kGame, 11, false) == 0, "nor its release");

    Begin("finger: a tap in the world with an item in the hand");
    PlayTurns(2, kGame, 12, true);
    s_nAheadMs += 400;
    FingerTap(330, 240);
    Check(PlayTurns(6, kGame, 12, true) == 0, "none in the first half second");
    s_nAheadMs += 101;
    FingerTap(330, 240);
    Check(PlayTurns(6, kGame, 12, true) == 2, "then it drops the item");
    PlayTurns(2, kGame, 12, false);
    FingerTap(330, 240);
    s_nAheadMs += 1;
    Check(PlayTurns(1, kGame, 12, true) + PlayTurns(5, kGame, 12, true) == 0, "not when the finger was there before the item");
    s_nAheadMs += 1000;
    PlayTurns(4, kGame, 12, false);
    SettleFingers(kMenu);
}

// The game's loop without a game: loading or leaving.
static int LoadTurns(int nTurns, Pad::Context eContext) {
    Pad::Intent t;
    int nButtons = 0;
    for (int i = 0; i < nTurns; i++) {
        s_nLog = 0;
        Drain();
        nButtons += CountButtons();
        Pad::TouchView tView = {};
        tView.nArmSlot = -1;
        tView.bLoading = true;
        Pad::SetTouchView(tView);
        Pad::ReadIntent(eContext, Pad::NowMs() + s_nAheadMs, &t);
        Pad::NoteFrameDrawn();
        Check(!Pad::IsTouchPointerDown(), "no finger is the mouse while loading");
    }
    return nButtons;
}

static void CheckLateScreen() {
    const Pad::Context kMenu = Pad::kContextMenu, kGame = Pad::kContextGame;

    Begin("finger: the screen changes between a tap's move and its click");
    PlayTurns(2, kMenu, 30, false);
    s_nAheadMs += 1000;
    FingerTap(330, 240);
    PlayTurns(1, kMenu, 30, false);
    Check(PlayTurns(5, kMenu, 31, false) == 0, "no click");

    Begin("finger: an item comes into the hand between a tap's move and its press");
    PlayTurns(2, kGame, 32, false);
    s_nAheadMs += 1000;
    FingerTap(330, 240);
    PlayTurns(1, kGame, 32, false);
    Check(PlayTurns(6, kGame, 32, true) == 0, "it does not drop the item");
    PlayTurns(2, kGame, 32, false);

    Begin("finger: a tap while the game loads");
    s_nAheadMs += 1000;
    FingerTap(330, 240);
    Check(LoadTurns(6, kGame) == 0, "is no click");
    FingerTap(330, 240);
    int nButtons = LoadTurns(1, kGame);
    Check(nButtons + PlayTurns(6, kGame, 32, false) == 0, "nor once the game starts");
    LoadTurns(2, kGame);
    FingerTap(330, 240);
    Check(PlayTurns(6, kGame, 32, false) == 0, "nor one that comes with the start");
    LoadTurns(2, kGame);
    Finger(SDL_EVENT_FINGER_DOWN, 1, 330, 240);
    nButtons = LoadTurns(3, kGame) + PlayTurns(3, kGame, 32, false);
    Check(!Pad::IsTouchPointerDown(), "a finger held on is not the mouse");
    Finger(SDL_EVENT_FINGER_UP, 1, 330, 240);
    Check(nButtons + PlayTurns(4, kGame, 32, false) == 0, "nor does it click");
    s_nAheadMs += 1;
    FingerTap(330, 240);
    Check(PlayTurns(6, kGame, 32, false) == 2, "the next one does");

    Begin("finger: the stick held while the game loads");
    Finger(SDL_EVENT_FINGER_DOWN, 1, 100, 280);
    Finger(SDL_EVENT_FINGER_MOTION, 1, 160, 280);
    LoadTurns(3, kGame);
    Pad::Intent t;
    Turn(&t);
    Check(t.fMoveX > 0.9f, "still walks");
    Finger(SDL_EVENT_FINGER_UP, 1, 160, 280);
    PlayTurns(3, kGame, 32, false);
    s_nAheadMs += 1000;
    SettleFingers(kMenu);
}

// What the game's loop calls as a game ends.
static void EndGame() {
    Pad::ReleasePointer();  // first: it lets go where nothing takes the click, ResetTouch where the finger is
    Pad::ResetTouch();
    Pad::ResetPad();
}

// One turn of the front end. The buttons' messages that came.
static int FrontTurns(int nTurns, Pad::Intent* pIntent) {
    int nButtons = 0;
    for (int i = 0; i < nTurns; i++) {
        s_nLog = 0;
        Drain();
        nButtons += CountButtons();
        Pad::SetTouchScreen(40);
        Pad::ReadIntent(Pad::kContextMenu, Pad::NowMs() + s_nAheadMs, pIntent);
        Pad::StepMenu(*pIntent, {"front test", Pad::kDpadSnap, false, nullptr, 0, -1}, Pad::NowMs() + s_nAheadMs);
    }
    return nButtons;
}

static void CheckGameEnd() {
    const UINT kLUp = 0x0202;
    const Pad::Context kMenu = Pad::kContextMenu, kGame = Pad::kContextGame;
    const Pad::MenuView tMenu = {"menu test", Pad::kDpadSnap, false, nullptr, 0, -1};
    Pad::Intent t;
    Pad::TouchControl tShift;

    Begin("the game ends: Shift latched and a tap waiting");
    PlayTurns(2, kMenu, 33, false);
    s_nAheadMs += 1000;
    Check(FindTouchControl(Pad::kCmdMenuShift, &tShift), "Shift in a menu");
    FingerTap(tShift.fX, tShift.fY);
    Turn(&t, kMenu);
    Pad::StepMenu(t, tMenu, Pad::NowMs());
    Check(Pad::IsDown(t, Pad::kCmdMenuShift) && GetAsyncKeyState(0x10) < 0, "it is held");
    FingerTap(330, 240);
    PlayTurns(1, kMenu, 33, false);
    LoadTurns(1, kMenu);
    EndGame();
    int nButtons = FrontTurns(6, &t);
    Check(nButtons == 0, "the front end gets no click");
    Check(!Pad::IsDown(t, Pad::kCmdMenuShift) && GetAsyncKeyState(0x10) >= 0, "and Shift is up");
    Check(FindTouchControl(Pad::kCmdMenuShift, &tShift) && !tShift.bPressed, "on the screen too");

    Begin("the game ends: a finger is down");
    for (int j = 0; j < 2; j++) {
        const Pad::Context eContext = j ? kMenu : kGame;
        PlayTurns(2, eContext, 34 + j, false);
        s_nAheadMs += 1000;
        Finger(SDL_EVENT_FINGER_DOWN, 1, 330, 240);
        PlayTurns(4, eContext, 34 + j, false);
        EndGame();
        s_nLog = 0;
        Drain();
        const Logged* pUp = Find(kLUp);
        Check(j ? !pUp : pUp && (pUp->wParam & Pad::kOwnCancelFlag), j ? "in a menu: no button was down" : "in the world: its press is taken away");
        Finger(SDL_EVENT_FINGER_MOTION, 1, 400, 200);
        nButtons = FrontTurns(2, &t);
        s_nAheadMs += 600;
        nButtons += FrontTurns(2, &t);
        Check(!Pad::IsTouchPointerDown() && CountMsg(0x0200) == 0, "it moves nothing");
        Finger(SDL_EVENT_FINGER_UP, 1, 400, 200);
        nButtons += FrontTurns(4, &t);
        Check(nButtons == 0, "and does not click");
        FingerTap(330, 240);
        Check(FrontTurns(5, &t) == 2, "the next finger does");
    }

    Begin("the game ends: a pad's button is down");
    TestPad tPad = AttachPad();
    PadSet(tPad, SDL_GAMEPAD_BUTTON_SOUTH, true);
    Turn(&t, kMenu);
    Check(Pad::IsPressed(t, Pad::kCmdMenuSelect), "A pressed in a menu");
    EndGame();
    for (int i = 0; i < 3; i++) {
        FrontTurns(1, &t);
        Check(!Pad::IsPressed(t, Pad::kCmdMenuSelect) && !Pad::IsDown(t, Pad::kCmdMenuSelect), "held on, it is no press in the front end");
    }
    PadSet(tPad, SDL_GAMEPAD_BUTTON_SOUTH, false);
    FrontTurns(2, &t);
    PadSet(tPad, SDL_GAMEPAD_BUTTON_SOUTH, true);
    FrontTurns(1, &t);
    Check(Pad::IsPressed(t, Pad::kCmdMenuSelect), "pressed again, it is");
    PadSet(tPad, SDL_GAMEPAD_BUTTON_SOUTH, false);
    FrontTurns(2, &t);
    DetachPad(tPad);
    FingerTap(320, 100);
    s_nAheadMs += 1000;
    SettleFingers(kMenu);
}

static void CheckBeltFinger() {
    const UINT kLDown = 0x0201, kRDown = 0x0204, kRUp = 0x0205;
    const Pad::Context kGame = Pad::kContextGame;
    const Pad::PadRect rcBelt = {330, 240, 400, 260};
    PlayTurns(2, kGame, 12, false, rcBelt);
    s_nAheadMs += 1;

    Begin("finger: a tap on the belt");
    Finger(SDL_EVENT_FINGER_DOWN, 1, 330, 240);
    int nRight = 0, nButtons = 0;
    for (int i = 0; i < 6; i++) {
        nButtons += PlayTurns(1, kGame, 12, false, rcBelt);
        nRight += CountMsg(kRDown) == 1 && CountMsg(kRUp) == 1 && IsAt(kRDown, 330, 240);
    }
    Check(nRight == 1 && nButtons == 2 && !Pad::IsTouchPointerDown(), "one right click while the finger is down");
    Finger(SDL_EVENT_FINGER_MOTION, 1, 330, 100);
    nButtons = PlayTurns(4, kGame, 12, false, rcBelt);
    Finger(SDL_EVENT_FINGER_UP, 1, 330, 100);
    Check(nButtons + PlayTurns(4, kGame, 12, false, rcBelt) == 0, "and nothing more from that finger");
    FingerTap(399, 259);
    nRight = nButtons = 0;
    for (int i = 0; i < 6; i++) {
        nButtons += PlayTurns(1, kGame, 12, false, rcBelt);
        nRight += CountMsg(kRDown);
    }
    Check(nRight == 1 && nButtons == 2, "a tap shorter than a step too");

    Begin("finger: a tap beside the belt");
    for (int j = 0; j < 2; j++) {
        const Pad::PadRect rcNow = j ? Pad::PadRect{} : rcBelt;
        PlayTurns(1, kGame, 12, false, rcNow);
        FingerTap(j ? 330.0f : 400.0f, 240);
        int nLeft = 0;
        for (int i = 0; i < 6; i++) {
            PlayTurns(1, kGame, 12, false, rcNow);
            nLeft += CountMsg(kLDown) - 10 * CountMsg(kRDown);
        }
        Check(nLeft == 1, j ? "and one on it while it is no place for that" : "is the left button");
    }
    SettleFingers(Pad::kContextMenu);
}

static void CheckRemapFingers() {
    const Pad::Context kMenu = Pad::kContextMenu;
    PlayTurns(2, kMenu, 20, false);
    s_nAheadMs += 1000;

    Begin("finger: a long press on the remapping screen");
    Pad::OpenRemapScreen();
    PlayTurns(2, kMenu, 21, false);
    s_nAheadMs += 600;
    Finger(SDL_EVENT_FINGER_DOWN, 1, s_fDoneX, 24);
    int nButtons = PlayTurns(2, kMenu, 21, false);
    Check(Pad::IsRemapScreenOpen(), "nothing yet");
    s_nAheadMs += 500;
    nButtons += PlayTurns(2, kMenu, 21, false);
    Finger(SDL_EVENT_FINGER_UP, 1, s_fDoneX, 24);
    nButtons += PlayTurns(4, kMenu, 21, false);
    Check(!Pad::IsRemapScreenOpen() && nButtons == 0, "is a tap, and the game gets nothing");
    Pad::CloseRemapScreen();

    Begin("fingers: no controls under the remapping screen");
    PlayTurns(2, kMenu, 20, false);
    s_nAheadMs += 1000;
    Pad::TouchControl tEsc;
    Check(FindTouchControl(Pad::kCmdMenuBack, &tEsc), "Esc in a menu");
    Pad::OpenRemapScreen();
    PlayTurns(2, kMenu, 21, false);
    Pad::TouchControl aControls[Pad::kMaxTouchControls];
    Check(Pad::GetTouchControls(aControls, Pad::kMaxTouchControls) == 0, "none is laid out");
    s_nAheadMs += 1000;
    Finger(SDL_EVENT_FINGER_DOWN, 1, tEsc.fX, tEsc.fY);
    Pad::Intent t;
    Turn(&t, kMenu);
    Check(!Pad::IsPressed(t, Pad::kCmdMenuBack) && Pad::IsRemapScreenOpen(), "a tap where it was presses nothing");
    Finger(SDL_EVENT_FINGER_UP, 1, tEsc.fX, tEsc.fY);
    PlayTurns(2, kMenu, 21, false);
    Pad::CloseRemapScreen();
    PlayTurns(2, kMenu, 20, false);
    Check(FindTouchControl(Pad::kCmdMenuBack, &tEsc), "back with the menu");

    Begin("finger: the second of two taps, on the remapping screen");
    PlayTurns(2, kMenu, 20, false);
    s_nAheadMs += 1000;
    Pad::OpenRemapScreen();
    PlayTurns(1, kMenu, 21, false);
    s_nAheadMs += 120;
    FingerTap(s_fDoneX, 24);
    PlayTurns(3, kMenu, 21, false);
    Check(Pad::IsRemapScreenOpen(), "does nothing");
    s_nAheadMs += 500;
    FingerTap(s_fDoneX, 24);
    PlayTurns(3, kMenu, 21, false);
    Check(!Pad::IsRemapScreenOpen(), "a later one does");
    Pad::CloseRemapScreen();
    PlayTurns(2, kMenu, 20, false);
    s_nAheadMs += 1000;
    SettleFingers(kMenu);
}

// ---- the remapping screen's Items and Options tabs ----

namespace Loot = D2Client::Input;

constexpr int kGameTab = 0, kItemsTab = 2, kOptionsTab = 3;
constexpr int kFirstKindRow = 7;

// Where things are on the screen, in shares of the picture's height: row and page places are counted from the top of the list.
struct ScreenPlaces {
    float fTop;
    float fLeft;
    float fRight;
    float u;
    SDL_FPoint Tab(int i) const { return {fLeft + u * (0.25f * (float)i + 0.12f), fTop + u * 0.095f}; }
    SDL_FPoint Title(int i) const { return {fLeft + u * 0.1f, fTop + u * (0.265f + 0.1f * (float)i)}; }
    SDL_FPoint Minus(int i) const { return {fRight - u * 0.39f, Title(i).y}; }
    SDL_FPoint Value(int i) const { return {fRight - u * 0.22f, Title(i).y}; }
    SDL_FPoint Plus(int i) const { return {fRight - u * 0.05f, Title(i).y}; }
    SDL_FPoint Page(bool bDown) const { return {fRight - u * (bDown ? 0.05f : 0.39f), fTop + u * 0.895f}; }
};

static ScreenPlaces FindPlaces(HWND hWnd) {
    int nX = 0, nY = 0, nWidth = 0, nHeight = 0;
    Win32Posix_GetViewport(hWnd, &nX, &nY, &nWidth, &nHeight);
    const float u = (float)nHeight, fWidth = SDL_min((float)nWidth * 0.96f, u * 1.4f), fLeft = (float)nX + ((float)nWidth - fWidth) * 0.5f;
    return {(float)nY, fLeft + u * 0.025f, fLeft + fWidth - u * 0.025f, u};
}

static void Tap(SDL_FPoint t) {
    Pad::TapRemapScreen(t.x, t.y);
}

static bool SameList(const Loot::LootList& tA, const Loot::LootList& tB) {
    return memcmp(&tA, &tB, sizeof(tA)) == 0;
}

// What the rows below change, as one text; the bindings are left out.
static const char* ItemSettings() {
    static char s_szText[256];
    const Pad::Settings& t = Pad::GetSettings();
    int n = snprintf(s_szText, sizeof(s_szText), "names %d filter %d gold %d scrolls %d ammo %d potions %d stick %d players %u own", t.bLabelToggle, t.eLootFilter,
                     t.bAutoGold, t.bRefillScrolls, t.bRefillAmmo, t.bRefillPotions, t.bStickPicks, t.nPlayers);
    for (const uint8_t nLeast : t.tOwnLoot.anLeast) {
        n += snprintf(s_szText + n, sizeof(s_szText) - n, " %d", nLeast);
    }
    return s_szText;
}

static bool IsItemSettings(const char* szWant) {
    const bool bSame = !strcmp(ItemSettings(), szWant);
    if (!bSame) {
        printf("   %s\n   wanted %s\n", ItemSettings(), szWant);
    }
    return bSame;
}

static void OpenTab(const TestPad& tPad, const Pad::Settings& tSettings, int nTab, int nRow) {
    Pad::CloseRemapScreen();
    Pad::SaveSettings(tSettings);
    Pad::OpenRemapScreen();
    StepScreen();
    TapPad(tPad, SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER, nTab);
    TapPad(tPad, SDL_GAMEPAD_BUTTON_DPAD_DOWN, nRow);
}

static void CheckItemsByPad(const TestPad& tPad, const Pad::Settings& tDefault) {
    const SDL_GamepadButton kA = SDL_GAMEPAD_BUTTON_SOUTH, kLeft = SDL_GAMEPAD_BUTTON_DPAD_LEFT, kRight = SDL_GAMEPAD_BUTTON_DPAD_RIGHT;
    const SDL_GamepadButton kDown = SDL_GAMEPAD_BUTTON_DPAD_DOWN, kUp = SDL_GAMEPAD_BUTTON_DPAD_UP;
    const Pad::Settings& t = Pad::GetSettings();

    Begin("items: the tab is the third of four");
    OpenTab(tPad, tDefault, kItemsTab, 0);
    TapPad(tPad, kA);
    Check(!t.bLabelToggle, "its first row is Item names");
    OpenTab(tPad, tDefault, kOptionsTab, 0);
    TapPad(tPad, kRight);
    Check(t.nPlayers == 2 && t.bLabelToggle, "Options comes after it and begins with Players");
    OpenTab(tPad, tDefault, kGameTab, 0);
    TapPad(tPad, SDL_GAMEPAD_BUTTON_LEFT_SHOULDER, 2);
    TapPad(tPad, kA);
    Check(!t.bLabelToggle, "LB goes there from the other side");
    OpenTab(tPad, tDefault, 4, 0);
    TapPad(tPad, SDL_GAMEPAD_BUTTON_WEST);
    Check(t.aaBindings[0][0].eButton == Pad::kPadNone, "and a fourth RB is back at Game");
    OpenTab(tPad, tDefault, kGameTab, 0);
    TapPad(tPad, kUp);
    TapPad(tPad, kRight, 2);
    TapPad(tPad, kDown);
    TapPad(tPad, kA);
    Check(!t.bLabelToggle, "so do left and right on the tabs");

    Begin("items: the rows before the kinds");
    OpenTab(tPad, tDefault, kItemsTab, 0);
    for (int i = 0; i < kFirstKindRow; i++) {
        TapPad(tPad, kA);
        TapPad(tPad, kDown);
    }
    Check(IsItemSettings("names 0 filter 1 gold 0 scrolls 1 ammo 1 potions 1 stick 0 players 1 own 1 1 0 0 0 0 0 0 0 1 1 0 0 1 2 1"), "each changes its own setting");
    TapPad(tPad, kUp, 4);
    TapPad(tPad, kLeft);
    TapPad(tPad, kDown);
    TapPad(tPad, kRight);
    Check(!t.bRefillScrolls && t.bRefillAmmo, "left is off and right is on");
    OpenTab(tPad, tDefault, kItemsTab, 1);
    TapPad(tPad, kLeft);
    Check(t.eLootFilter == Loot::kFilterOff, "the filter stops at Off");
    TapPad(tPad, kRight, 5);
    Check(t.eLootFilter == Loot::kFilterMyOwn, "and at My own");
    TapPad(tPad, kA);
    Check(t.eLootFilter == Loot::kFilterOff && SameList(t.tOwnLoot, Loot::kHideJunkList), "A goes round, and no step changed My own");

    Begin("items: a preset's kinds are only to read, and leave My own alone");
    Pad::Settings tMine = tDefault;
    for (int i = 0; i < Loot::kLootKindCount; i++) {
        tMine.tOwnLoot.anLeast[i] = (uint8_t)(Loot::kLootKinds[i].nValues - 1 - tDefault.tOwnLoot.anLeast[i]);
    }
    for (int nFilter = 0; nFilter < Loot::kFilterMyOwn; nFilter++) {
        tMine.eLootFilter = (Loot::LootFilter)nFilter;
        OpenTab(tPad, tMine, kItemsTab, kFirstKindRow);
        for (int i = 0; i < Loot::kLootKindCount; i++) {
            TapPad(tPad, kA);
            TapPad(tPad, kLeft);
            TapPad(tPad, kRight, 2);
            TapPad(tPad, kDown);
        }
        Check(t.eLootFilter == nFilter && SameList(t.tOwnLoot, tMine.tOwnLoot), Loot::kLootFilters[nFilter].szTitle);
    }

    Begin("items: every kind of My own");
    Pad::Settings tOwn = tDefault;
    tOwn.eLootFilter = Loot::kFilterMyOwn;
    OpenTab(tPad, tOwn, kItemsTab, kFirstKindRow);
    Loot::LootList tWant = tDefault.tOwnLoot;
    int nWrong = 0;
    for (int i = 0; i < Loot::kLootKindCount; i++) {
        const int nLast = Loot::kLootKinds[i].nValues - 1;
        TapPad(tPad, kRight, nLast + 1);
        tWant.anLeast[i] = (uint8_t)nLast;
        nWrong += !SameList(t.tOwnLoot, tWant);
        TapPad(tPad, kA);
        tWant.anLeast[i] = 0;
        nWrong += !SameList(t.tOwnLoot, tWant);
        TapPad(tPad, kLeft);
        nWrong += !SameList(t.tOwnLoot, tWant);
        TapPad(tPad, kRight);
        tWant.anLeast[i] = 1;
        nWrong += !SameList(t.tOwnLoot, tWant);
        TapPad(tPad, kDown);
    }
    Check(nWrong == 0, "goes to its last value, round to the first, and stops there");
    TapPad(tPad, kDown);
    TapPad(tPad, kA);
    Check(!t.bLabelToggle, "after the last row come the tabs, then the first row");

    Begin("options: players");
    OpenTab(tPad, tDefault, kOptionsTab, 0);
    TapPad(tPad, kLeft);
    Check(t.nPlayers == 1, "not below 1");
    TapPad(tPad, kRight, 9);
    Check(t.nPlayers == Pad::kMaxPlayersOption, "nor above 8");
    TapPad(tPad, kA);
    Check(t.nPlayers == 1, "A goes round");
    TapPad(tPad, kRight, 2);
    Pad::SetPlayersFixed(true);
    TapPad(tPad, kRight);
    TapPad(tPad, kLeft, 2);
    TapPad(tPad, kA);
    Check(t.nPlayers == 3, "nothing changes it where it has no effect");
    TapPad(tPad, kDown);
    TapPad(tPad, kRight);
    Check(t.fLeftDeadZone > tDefault.fLeftDeadZone, "but the rows below it still work");
    Pad::SetPlayersFixed(false);
    TapPad(tPad, kUp);
    TapPad(tPad, kRight);
    Check(t.nPlayers == 4, "and it does again in a single player game");

    Begin("options: the twelve rows");
    OpenTab(tPad, tDefault, kOptionsTab, 0);
    TapPad(tPad, kUp, 2);
    TapPad(tPad, kA);
    TapPad(tPad, kRight);
    Pad::Settings tChanged = tMine;
    tChanged.eLootFilter = Loot::kFilterMyOwn;
    tChanged.bLabelToggle = tChanged.bAutoGold = false;
    tChanged.bRefillScrolls = tChanged.bRefillAmmo = tChanged.bRefillPotions = true;
    tChanged.bStickPicks = false;
    tChanged.nPlayers = 5;
    Pad::SaveSettings(tChanged);
    TapPad(tPad, kA);
    Check(IsItemSettings("names 1 filter 0 gold 1 scrolls 0 ammo 0 potions 0 stick 1 players 1 own 1 1 0 0 0 0 0 0 0 1 1 0 0 1 2 1"),
          "the last one is Reset, and takes back all of it with My own");
    OpenTab(tPad, tDefault, kOptionsTab, 0);
    for (int i = 0; i < 11; i++) {
        TapPad(tPad, kA);
        TapPad(tPad, kDown);
    }
    Check(t.bLabelToggle && t.bAutoGold && !t.bHints && !t.bShowControls && !t.bTouchControls && t.bSwapSticks, "Item names and Pick up gold are not among them");
}

static void CheckItemsByTap(HWND hWnd, const Pad::Settings& tDefault) {
    const Pad::Settings& t = Pad::GetSettings();
    const ScreenPlaces p = FindPlaces(hWnd);
    const auto Open = [&](const Pad::Settings& tSettings, int nTab, int nPages) {
        Pad::CloseRemapScreen();
        Pad::SaveSettings(tSettings);
        Pad::OpenRemapScreen();
        Tap(p.Tab(nTab));
        for (int i = 0; i < nPages; i++) {
            Tap(p.Page(true));
        }
    };

    Begin("items: taps");
    Open(tDefault, kItemsTab, 0);
    for (int i = 0; i < kFirstKindRow; i++) {
        Tap(p.Title(i % 6));
        if (i == 5) {
            Tap(p.Page(true));
        }
    }
    Check(IsItemSettings("names 1 filter 0 gold 1 scrolls 0 ammo 0 potions 0 stick 1 players 1 own 1 1 0 0 0 0 0 0 0 1 1 0 0 1 2 1"), "a row's title only chooses it");
    Tap(p.Value(0));
    Tap(p.Page(false));
    for (int i = 0; i < 6; i++) {
        Tap(p.Value(i));
    }
    Tap(p.Plus(1));
    Tap(p.Plus(1));
    Tap(p.Minus(1));
    Check(IsItemSettings("names 0 filter 1 gold 0 scrolls 1 ammo 1 potions 1 stick 0 players 1 own 1 1 0 0 0 0 0 0 0 1 1 0 0 1 2 1"),
          "its button flips a switch, minus and plus step the filter");
    Open(tDefault, kOptionsTab, 0);
    Tap(p.Plus(0));
    Tap(p.Plus(0));
    Tap(p.Minus(0));
    Check(t.nPlayers == 2, "and the players");
    Pad::SetPlayersFixed(true);
    Tap(p.Plus(0));
    Tap(p.Value(0));
    Tap(p.Minus(0));
    Pad::SetPlayersFixed(false);
    Check(t.nPlayers == 2, "but not where they have no effect");

    Begin("items: pages");
    Pad::Settings tOwn = tDefault;
    tOwn.eLootFilter = Loot::kFilterMyOwn;
    int nWrong = 0;
    for (int i = 0; i < Loot::kLootKindCount; i++) {
        const bool bSwitch = Loot::kLootKinds[i].nValues == 2;
        const int nRow = (kFirstKindRow + i) % 6;
        Open(tOwn, kItemsTab, (kFirstKindRow + i) / 6);
        Loot::LootList tWant = tOwn.tOwnLoot;
        Tap(bSwitch ? p.Value(nRow) : p.Plus(nRow));
        tWant.anLeast[i] = (uint8_t)(bSwitch ? 1 - tWant.anLeast[i] : tWant.anLeast[i] + 1);
        nWrong += !SameList(t.tOwnLoot, tWant);
        Tap(bSwitch ? p.Value(nRow) : p.Minus(nRow));
        nWrong += !SameList(t.tOwnLoot, tOwn.tOwnLoot);
    }
    Check(nWrong == 0, "six rows to a page, the last five on their own");
    Open(tOwn, kItemsTab, 9);
    Tap(p.Value(5));
    Check(SameList(t.tOwnLoot, tOwn.tOwnLoot), "nothing is under them");
    for (int i = 0; i < 9; i++) {
        Tap(p.Page(false));
    }
    Tap(p.Value(0));
    Check(!t.bLabelToggle, "and back to the first page");
    nWrong = 0;
    for (int nFilter = 0; nFilter < Loot::kFilterMyOwn; nFilter++) {
        Pad::Settings tPreset = tOwn;
        tPreset.eLootFilter = (Loot::LootFilter)nFilter;
        for (int nPage = 1; nPage < 4; nPage++) {
            Open(tPreset, kItemsTab, nPage);
            for (int i = nPage == 1 ? 1 : 0; i < 6; i++) {
                Tap(p.Minus(i));
                Tap(p.Value(i));
                Tap(p.Plus(i));
            }
            nWrong += !SameList(t.tOwnLoot, tOwn.tOwnLoot) || t.eLootFilter != nFilter;
        }
    }
    Check(nWrong == 0, "no tap changes a preset or My own under it");

    Begin("items: the mouse clicks, and the keyboard does nothing");
    Open(tDefault, kItemsTab, 0);
    const char* szDefaults = "names 1 filter 0 gold 1 scrolls 0 ammo 0 potions 0 stick 1 players 1 own 1 1 0 0 0 0 0 0 0 1 1 0 0 1 2 1";
    s_nLog = 0;
    const auto Click = [](Uint8 nButton, SDL_FPoint t) {
        PushButton(nButton, true, t.x, t.y);
        PushButton(nButton, false, t.x, t.y);
        Drain();
    };
    PushKey(SDL_SCANCODE_RIGHT, SDLK_RIGHT, true);
    PushKey(SDL_SCANCODE_RIGHT, SDLK_RIGHT, false);
    Click(SDL_BUTTON_RIGHT, p.Value(0));
    Click(SDL_BUTTON_MIDDLE, p.Value(1));
    PushWheel(1, 0, p.Value(0).x, p.Value(0).y);
    PushButton(SDL_BUTTON_LEFT, true, p.Value(0).x, p.Value(0).y);
    Drain();
    Check(IsItemSettings(szDefaults) && !Find(0x0100), "a key, the other buttons, the wheel and a press change nothing");
    PushButton(SDL_BUTTON_LEFT, false, p.Value(0).x, p.Value(0).y);
    Drain();
    Check(!t.bLabelToggle, "the release does");
    Click(SDL_BUTTON_LEFT, p.Value(0));
    Click(SDL_BUTTON_LEFT, p.Page(true));
    Click(SDL_BUTTON_LEFT, p.Value(0));
    Check(t.bLabelToggle && !t.bStickPicks, "and it turns the page to the right stick's switch");
    Click(SDL_BUTTON_LEFT, p.Value(0));
    Check(IsItemSettings(szDefaults) && CountButtons() == 0 && CountMsg(0x020A) == 0, "the game gets none of it");
    ShowCursor(FALSE);
    MoveMouse();
    Check(SDL_CursorVisible(), "the system's pointer shows on the screen");
    PushWindowEvent(SDL_EVENT_WINDOW_FOCUS_LOST);
    PushWindowEvent(SDL_EVENT_WINDOW_FOCUS_GAINED);
    Drain();
    MoveMouse();
    MoveMouse();
    Check(SDL_CursorVisible(), "also after the window lost the focus and got it back");
    Pad::CloseRemapScreen();
    Drain();
    Check(!SDL_CursorVisible(), "and goes with the screen, before the mouse moves again");

    Begin("items: a press on one control let go on another");
    const auto Drag = [](SDL_FPoint tFrom, SDL_FPoint tTo) {
        PushButton(SDL_BUTTON_LEFT, true, tFrom.x, tFrom.y);
        PushMotion(tTo.x, tTo.y);
        PushButton(SDL_BUTTON_LEFT, false, tTo.x, tTo.y);
        Drain();
    };
    Open(tDefault, kItemsTab, 0);
    Drag(p.Value(0), p.Value(2));
    Drag(p.Title(0), p.Value(0));
    Drag({p.fLeft + p.u * 0.5f, p.fTop + p.u * 0.02f}, p.Value(0));
    Drag(p.Value(0), {p.fLeft + p.u * 0.5f, p.fTop + p.u * 0.02f});
    Check(IsItemSettings(szDefaults), "changes neither");
    Drag(p.Value(0), {p.Value(0).x + p.u * 0.02f, p.Value(0).y});
    Check(!t.bLabelToggle, "but may move on the same one");

    Begin("items: the click that opens the screen");
    Open(tDefault, kItemsTab, 0);
    Pad::CloseRemapScreen();
    PushButton(SDL_BUTTON_LEFT, true, p.Value(0).x, p.Value(0).y);
    Drain();
    Pad::OpenRemapScreen();
    Tap(p.Tab(kItemsTab));
    PushButton(SDL_BUTTON_LEFT, false, p.Value(0).x, p.Value(0).y);
    Drain();
    Check(IsItemSettings(szDefaults), "hits nothing, pressed in the game");
    Pad::CloseRemapScreen();
    Pad::OpenControlsScreen();
    PushButton(SDL_BUTTON_LEFT, true, p.Value(0).x, p.Value(0).y);
    Drain();
    Pad::OpenRemapScreen();
    Tap(p.Tab(kItemsTab));
    PushButton(SDL_BUTTON_LEFT, false, p.Value(0).x, p.Value(0).y);
    Drain();
    Check(IsItemSettings(szDefaults), "nor pressed on the Controls page");
    Pad::CloseRemapScreen();
    Pad::CloseControlsScreen();
    MoveMouse();
    Check(!SDL_CursorVisible(), "and not in the game, which draws its own");
    ShowCursor(TRUE);
    s_nLog = 0;
    Open(tDefault, kItemsTab, 0);
    PushKey(SDL_SCANCODE_ESCAPE, SDLK_ESCAPE, true);
    PushKey(SDL_SCANCODE_ESCAPE, SDLK_ESCAPE, false);
    Drain();
    Check(!Pad::IsRemapScreenOpen(), "Esc closes it");
}

// A click while the screen waits for a pad's button.
static void CheckCaptureClicks(HWND hWnd, const TestPad& tPad, const Pad::Settings& tDefault) {
    const ScreenPlaces p = FindPlaces(hWnd);
    const SDL_FPoint tSlot = {p.fRight - p.u * 0.25f, p.Title(0).y}, tCancel = {(p.fLeft + p.fRight) * 0.5f, p.fTop + p.u * 0.615f};
    const auto Click = [](SDL_FPoint t) {
        PushButton(SDL_BUTTON_LEFT, true, t.x, t.y);
        PushButton(SDL_BUTTON_LEFT, false, t.x, t.y);
        StepScreen();
    };
    const Pad::Binding& tBound = Pad::GetSettings().aaBindings[Pad::kCmdInteract][1];
    Begin("controls: clicks while a button is waited for");
    OpenTab(tPad, tDefault, kGameTab, 0);
    Click(tSlot);
    Click(tSlot);
    Click(p.Title(0));
    Click({tCancel.x, p.fTop + p.u * 0.4f});
    Click(p.Tab(kItemsTab));
    Check(tBound.eButton == Pad::kPadNone, "set nothing");
    TapPad(tPad, SDL_GAMEPAD_BUTTON_WEST);
    Check(tBound.eButton == Pad::kPadX, "and it still waits: the pad's button is taken");
    OpenTab(tPad, tDefault, kGameTab, 0);
    Click(tSlot);
    Click(tCancel);
    TapPad(tPad, SDL_GAMEPAD_BUTTON_WEST);
    Check(tBound.eButton == Pad::kPadNone, "only Cancel ends it");
    Pad::CloseRemapScreen();
}

static void CheckItemsFinger(HWND hWnd) {
    const Pad::Context kMenu = Pad::kContextMenu;
    const Pad::Settings tSaved = Pad::GetSettings();
    const ScreenPlaces p = FindPlaces(hWnd);
    Pad::Settings tDefault;
    Pad::DefaultSettings(&tDefault);
    Pad::SaveSettings(tDefault);

    Begin("items: a real finger");
    PlayTurns(2, kMenu, 20, false);
    s_nAheadMs += 1000;
    FingerTap(320, 100);
    PlayTurns(3, kMenu, 20, false);
    Pad::OpenRemapScreen();
    PlayTurns(2, kMenu, 21, false);
    const SDL_FPoint aTaps[] = {p.Tab(kItemsTab), p.Plus(1), p.Plus(1), p.Plus(1), p.Page(true), p.Value(3)};
    int nButtons = 0;
    for (const SDL_FPoint& tTap : aTaps) {
        s_nAheadMs += 1000;
        FingerTap(tTap.x, tTap.y);
        nButtons += PlayTurns(3, kMenu, 21, false);
    }
    const Pad::Settings& t = Pad::GetSettings();
    Check(t.eLootFilter == Loot::kFilterMyOwn && t.tOwnLoot.anLeast[Loot::kLootSuperior] == 1, "goes to the tab, the filter and a kind");
    Check(nButtons == 0, "and the game gets none of it");
    Pad::CloseRemapScreen();
    Pad::SaveSettings(tSaved);
    PlayTurns(2, kMenu, 20, false);
    s_nAheadMs += 1000;
    SettleFingers(kMenu);
}

// Whether nothing is drawn across an upright strip: each line of pixels in it has one colour.
static bool IsPlain(const SDL_Surface* pPicture, float fX, float fY, float fWidth, float fHeight) {
    for (int y = (int)fY; y < (int)(fY + fHeight); y++) {
        const uint32_t* pLine = (const uint32_t*)((const uint8_t*)pPicture->pixels + y * pPicture->pitch);
        for (int x = (int)fX + 1; x < (int)(fX + fWidth); x++) {
            if (pLine[x] != pLine[(int)fX]) {
                return false;
            }
        }
    }
    return true;
}

// Draws every page at a phone's size and in 4:3. D2_REMAP_SHOTS=folder keeps the pictures.
static void CheckItemsPictures(HWND hWnd, SDL_Window* pWindow, const TestPad& tPad, const Pad::Settings& tDefault) {
    struct Size {
        const char* szName;
        int nClientWidth, nClientHeight, nWidth, nHeight;
    };
    static constexpr Size kSizes[] = {{"3120x1440", 1067, 600, 3120, 1440}, {"1920x1440", 640, 480, 1920, 1440}};
    struct View {
        const char* szName;
        int nTab, nPage, nRow;  // nRow on the page
        Loot::LootFilter eFilter;
        bool bPad;
        bool bFixed;
    };
    static constexpr View kViews[] = {
        {"1-options-players-touch", kOptionsTab, 0, 0, Loot::kFilterOff, false, false},
        {"1b-options-players-fixed", kOptionsTab, 0, 0, Loot::kFilterOff, false, true},
        {"1c-options-2", kOptionsTab, 1, 0, Loot::kFilterOff, false, false},
        {"1d-options-players-controller", kOptionsTab, 0, 0, Loot::kFilterOff, true, false},
        {"2-items-touch", kItemsTab, 0, 1, Loot::kFilterHideJunk, false, false},
        {"2b-items-controller", kItemsTab, 0, 1, Loot::kFilterOff, true, false},
        {"2c-items-throwing-touch", kItemsTab, 0, 4, Loot::kFilterHideJunk, false, false},
        {"2d-items-throwing-controller", kItemsTab, 0, 4, Loot::kFilterHideJunk, true, false},
        {"3-filter-hide-junk-1", kItemsTab, 1, 0, Loot::kFilterHideJunk, false, false},
        {"3-filter-hide-junk-2", kItemsTab, 2, 0, Loot::kFilterHideJunk, false, false},
        {"3b-filter-good-stuff-3", kItemsTab, 3, 0, Loot::kFilterGoodStuff, false, false},
        {"3c-filter-off-1", kItemsTab, 1, 0, Loot::kFilterOff, false, false},
        {"3d-filter-hide-junk-controller", kItemsTab, 1, 0, Loot::kFilterHideJunk, true, false},
        {"4-filter-my-own-1", kItemsTab, 1, 2, Loot::kFilterMyOwn, false, false},
        {"4-filter-my-own-2", kItemsTab, 2, 1, Loot::kFilterMyOwn, false, false},
        {"4-filter-my-own-3", kItemsTab, 3, 2, Loot::kFilterMyOwn, false, false},
        {"5-game", kGameTab, 0, 0, Loot::kFilterOff, false, false},
    };
    const char* szFolder = getenv("D2_REMAP_SHOTS");
    SDL_Renderer* pRenderer = SDL_CreateRenderer(pWindow, "software");
    Check(pRenderer != nullptr, "a renderer to draw with");
    for (const Size& tSize : kSizes) {
        Begin(tSize.szName);
        SetWindowPos(hWnd, nullptr, 0, 0, tSize.nClientWidth, tSize.nClientHeight, 0x16);
        SDL_SetWindowSize(pWindow, tSize.nWidth, tSize.nHeight);
        SDL_SyncWindow(pWindow);
        Drain();
        const ScreenPlaces p = FindPlaces(hWnd);
        const float u = p.u;
        Check(u == (float)tSize.nHeight, "the picture has the window's height");
        for (const View& tView : kViews) {
            Pad::Settings tSettings = tDefault;
            tSettings.eLootFilter = tView.eFilter;
            tSettings.tOwnLoot = {{1, 1, 1, 0, 0, 0, 0, 3, 3, 1, 1, 0, 1, 1, 3, 2}};
            tSettings.bRefillScrolls = tSettings.bRefillAmmo = tSettings.bRefillPotions = tView.eFilter != Loot::kFilterOff;
            tSettings.nPlayers = tView.bPad ? 1 : 3;
            Pad::SetPlayersFixed(tView.bFixed);
            OpenTab(tPad, tSettings, 0, 0);
            Tap(p.Tab(tView.nTab));
            for (int i = 0; i < tView.nPage; i++) {
                Tap(p.Page(true));
            }
            Tap(p.Title(tView.nRow));
            Pad::NoteDeviceUse(tView.bPad ? Pad::kDevicePad : Pad::kDeviceTouch);
            SDL_SetRenderDrawColor(pRenderer, 40, 60, 40, 255);
            SDL_RenderClear(pRenderer);
            Pad::DrawOverlay();
            SDL_Surface* pRead = SDL_RenderReadPixels(pRenderer, nullptr);
            SDL_Surface* pPicture = pRead ? SDL_ConvertSurface(pRead, SDL_PIXELFORMAT_XRGB8888) : nullptr;
            SDL_DestroySurface(pRead);
            if (!pPicture || pPicture->w != tSize.nWidth || pPicture->h != tSize.nHeight) {
                Check(false, "the picture can be read");
                SDL_DestroySurface(pPicture);
                continue;
            }
            char szWhat[128];
            const auto Plain = [&](const char* szPlace, float fX, float fY, float fWidth, float fHeight) {
                snprintf(szWhat, sizeof(szWhat), "%s: %s", tView.szName, szPlace);
                Check(IsPlain(pPicture, fX, p.fTop + u * fY, u * fWidth, u * fHeight), szWhat);
            };
            if (tView.nTab != kGameTab) {
                Plain("the titles end before the values", p.fRight - u * 0.455f, 0.165f, 0.02f, 0.655f);
                Plain("the values end before the edge", p.fRight - u * 0.008f, 0.165f, 0.006f, 0.655f);
                Plain("the note ends before the page", p.fRight - u * 0.455f, 0.84f, 0.02f, 0.115f);
                snprintf(szWhat, sizeof(szWhat), "%s: and a text is seen where one is", tView.szName);
                Check(!IsPlain(pPicture, p.fLeft + u * 0.024f, p.fTop + u * 0.25f, u * 0.05f, u * 0.03f), szWhat);
            }
            const bool bNumbers = tView.nTab == kItemsTab ? tView.eFilter == Loot::kFilterMyOwn && tView.nPage > 0 : tView.nTab == kOptionsTab;
            for (int i = 0; bNumbers && i < 6; i++) {
                const int nKind = tView.nPage * 6 + i - kFirstKindRow;
                if (tView.nTab == kItemsTab ? nKind >= 0 && nKind < Loot::kLootKindCount && Loot::kLootKinds[nKind].nValues > 2 : tView.nPage == 0 && i < 5 && !tView.bFixed) {
                    Plain("a number ends before its plus", p.fRight - u * 0.103f, 0.225f + 0.1f * (float)i, 0.01f, 0.08f);
                    Plain("and begins after its minus", p.fRight - u * 0.347f, 0.225f + 0.1f * (float)i, 0.01f, 0.08f);
                }
            }
            for (int i = 0; i < 4; i++) {
                Plain("the tabs do not touch", p.fLeft + u * (0.25f * (float)(i + 1) - 0.012f), 0.05f, 0.012f, 0.09f);
            }
            if (szFolder && *szFolder) {
                char szPath[512];
                snprintf(szPath, sizeof(szPath), "%s/%s-%s.bmp", szFolder, tView.szName, tSize.szName);
                Check(SDL_SaveBMP(pPicture, szPath), "the picture is saved");
            }
            SDL_DestroySurface(pPicture);
        }
    }
    Pad::SetPlayersFixed(false);
    Pad::CloseRemapScreen();
    SDL_DestroyRenderer(pRenderer);
    SetWindowPos(hWnd, nullptr, 0, 0, kClientWidth, kClientHeight, 0x16);
    SDL_SetWindowSize(pWindow, kClientWidth, kClientHeight);
    SDL_SyncWindow(pWindow);
    Drain();
}

static void CheckItemsTab(HWND hWnd, SDL_Window* pWindow) {
    SDL_SetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS, "1");
    const Pad::Settings tSaved = Pad::GetSettings();
    Pad::Settings tDefault;
    Pad::DefaultSettings(&tDefault);
    CheckItemsByTap(hWnd, tDefault);
    TestPad tPad = AttachPad();
    CheckItemsByPad(tPad, tDefault);
    CheckCaptureClicks(hWnd, tPad, tDefault);
    CheckItemsPictures(hWnd, pWindow, tPad, tDefault);
    Pad::CloseRemapScreen();
    DetachPad(tPad);
    Pad::SaveSettings(tSaved);
    MoveMouse();
}

static void CheckFingerControls() {
    Pad::Intent t;
    Pad::TouchControl tControl;
    FingerTap(320, 100);
    SettleFingers(Pad::kContextGame);

    Begin("fingers: the stick and a skill at once");
    Finger(SDL_EVENT_FINGER_DOWN, 1, 100, 280);
    Finger(SDL_EVENT_FINGER_MOTION, 1, 160, 280);
    Turn(&t);
    Check(t.fMoveX > 0.9f && t.fMoveY == 0.0f, "the stick walks");
    Check(FindTouchControl(Pad::kCmdSkill2, &tControl), "a skill button");
    Finger(SDL_EVENT_FINGER_DOWN, 2, tControl.fX, tControl.fY);
    Turn(&t);
    Check(t.fMoveX > 0.9f && Pad::IsPressed(t, Pad::kCmdSkill2), "and the skill is pressed meanwhile");
    Finger(SDL_EVENT_FINGER_UP, 2, tControl.fX, tControl.fY);
    Turn(&t);
    Check(t.fMoveX > 0.9f && Pad::IsReleased(t, Pad::kCmdSkill2), "and let go");
    Finger(SDL_EVENT_FINGER_UP, 1, 160, 280);
    Turn(&t);
    Turn(&t);
    Check(t.fMoveX == 0.0f && CountButtons() == 0 && !Pad::IsTouchPointerDown(), "neither is the mouse");

    Begin("fingers: the mouse SDL makes of one");
    SDL_Event e;
    SDL_zero(e);
    e.type = SDL_EVENT_MOUSE_BUTTON_DOWN;
    e.button.windowID = s_nWindowId;
    e.button.which = SDL_TOUCH_MOUSEID;
    e.button.button = SDL_BUTTON_LEFT;
    e.button.down = true;
    e.button.clicks = 1;
    SDL_PushEvent(&e);
    e.type = SDL_EVENT_MOUSE_BUTTON_UP;
    e.button.down = false;
    SDL_PushEvent(&e);
    Turn(&t);
    Check(CountButtons() == 0 && Pad::ActiveDevice() == Pad::kDeviceTouch, "is dropped");

    Begin("fingers: the names of the skill slots");
    Pad::TouchView tView = {};
    tView.bSkillList = true;
    SDL_strlcpy(tView.aszSlots[2], "Slot", sizeof(tView.aszSlots[2]));
    Pad::SetTouchView(tView);
    Turn(&t);
    Check(strcmp(Pad::TouchSlotName(2), "Slot") == 0 && !*Pad::TouchSlotName(-1) && !*Pad::TouchSlotName(Pad::kTouchSlots),
          "of the last view, never NULL");
    Turn(&t);

    Begin("fingers: the armed skill slot");
    Check(Pad::GetTouchSlot() == -1, "none without the list");
    tView.nArmSlot = 2;
    Pad::SetTouchView(tView);
    Turn(&t);
    Check(Pad::GetTouchSlot() == 2, "the list opens with the one the game gives");
    tView.nArmSlot = -1;
    Pad::ResetTouch();
    Check(Pad::GetTouchSlot() == 2, "kept as the fingers are lifted");
    Pad::SetTouchView(tView);
    Turn(&t);
    Check(Pad::GetTouchSlot() == 2, "and while the list stays open");
    Turn(&t);
    Check(Pad::GetTouchSlot() == -1, "gone with the list");
    Pad::ResetTouch();
    Check(Pad::GetTouchSlot() == -1, "and it does not come back");

    Begin("fingers: a pad hides the controls");
    TestPad tPad = AttachPad();
    Turn(&t);
    Check(!FindTouchControl(Pad::kCmdEscape, &tControl), "with one connected");
    DetachPad(tPad);
    Turn(&t);
    Check(FindTouchControl(Pad::kCmdEscape, &tControl), "and shown again without");
}

// A latched second bar keeps no other device out; a finger on a control does.
static void CheckLatch() {
    Pad::Intent t;
    for (int k = 0; k < 3; k++) {
        for (int j = 0; j < 2; j++) {
            const Pad::Context eContext = j ? Pad::kContextMenu : Pad::kContextGame;
            const Pad::Command eLatch = j ? Pad::kCmdMenuShift : Pad::kCmdSecondBar;
            // Attached last: the controls are hidden with a pad, and so is the latch.
            Begin(k == 0 ? "latch: mouse" : k == 1 ? "latch: key" : "latch: pad");
            MoveMouse();
            FingerTap(320, 100);
            SettleFingers(eContext);
            Pad::TouchControl tControl = {};
            Check(FindTouchControl(eLatch, &tControl), "the latching control");
            Finger(SDL_EVENT_FINGER_DOWN, 1, tControl.fX, tControl.fY);
            Turn(&t, eContext);
            Check(t.nDown & Pad::CommandBit(eLatch), "latched");
            TestPad tPad = {};
            if (k == 2) {
                Finger(SDL_EVENT_FINGER_UP, 1, tControl.fX, tControl.fY);
                Turn(&t, eContext);
                tPad = AttachPad();
            }
            const auto Use = [&] {
                if (k == 0) {
                    MoveMouse();
                } else if (k == 1) {
                    PushKey(SDL_SCANCODE_Q, SDLK_Q, true);
                    PushKey(SDL_SCANCODE_Q, SDLK_Q, false);
                    Drain();
                } else {
                    PadSet(tPad, SDL_GAMEPAD_BUTTON_LEFT_STICK, true);
                    PadSet(tPad, SDL_GAMEPAD_BUTTON_LEFT_STICK, false);
                }
            };
            if (k < 2) {
                Use();
                Check(Pad::ActiveDevice() == Pad::kDeviceTouch, "a finger on the control keeps it out");
                Turn(&t, eContext);
                Check(t.nDown & Pad::CommandBit(eLatch), "and the latch stays");
                Finger(SDL_EVENT_FINGER_UP, 1, tControl.fX, tControl.fY);
                Turn(&t, eContext);
                Check(Pad::ActiveDevice() == Pad::kDeviceTouch && (t.nDown & Pad::CommandBit(eLatch)), "latched without a finger");
            }
            Use();
            Check(Pad::ActiveDevice() == (k == 2 ? Pad::kDevicePad : Pad::kDeviceMouse), "a latch alone does not");
            Turn(&t, eContext);
            Check(!(t.nDown & Pad::CommandBit(eLatch)), "and is cleared");
            if (k == 2) {
                DetachPad(tPad);
            }
            FingerTap(320, 100);
            SettleFingers(eContext);
            Check(FindTouchControl(eLatch, &tControl) && !tControl.bPressed, "still so when the fingers come back");
        }
    }
    MoveMouse();
    SettleFingers(Pad::kContextGame);
}

// A pad's hints stay when a finger comes down in a black bar, where nothing takes it. The picture is as large as the window here, so the bar
// is what lies outside the window.
static void CheckBarFinger() {
    Begin("a finger in a black bar with a pad");
    MoveMouse();
    TestPad tPad = AttachPad();
    PadSet(tPad, SDL_GAMEPAD_BUTTON_LEFT_STICK, true);
    PadSet(tPad, SDL_GAMEPAD_BUTTON_LEFT_STICK, false);
    SettleFingers(Pad::kContextGame);
    Check(Pad::ActiveDevice() == Pad::kDevicePad, "the pad is the device");
    FingerTap(-20, 240);
    SettleFingers(Pad::kContextGame);
    Check(Pad::ActiveDevice() == Pad::kDevicePad, "and stays it");
    FingerTap(330, 240);
    Drain();
    Check(Pad::ActiveDevice() == Pad::kDeviceTouch, "one in the picture counts");
    SettleFingers(Pad::kContextGame);
    DetachPad(tPad);
    MoveMouse();
    FingerTap(-20, 240);
    Drain();
    Check(Pad::ActiveDevice() == Pad::kDeviceTouch, "without a pad so does one in the bar");
    MoveMouse();
    SettleFingers(Pad::kContextGame);
}

// The mouse hides the touch controls, and the next finger shows them.
static void CheckMouseHides() {
    const UINT kLDown = 0x0201;
    Pad::Intent t;
    Pad::TouchControl tMain = {}, tOther;
    const auto Show = [&] {
        FingerTap(320, 100);
        SettleFingers(Pad::kContextGame);
    };
    for (int k = 0; k < 3; k++) {
        Begin(k == 0 ? "mouse after touch: it moves" : k == 1 ? "mouse after touch: it clicks" : "mouse after touch: its wheel");
        Show();
        Check(Pad::IsTouchMainShown() && FindTouchControl(Pad::kCmdSecondBar, &tMain), "a finger shows the controls");
        if (k == 0) {
            MoveMouse();
        } else if (k == 1) {
            PushButton(SDL_BUTTON_LEFT, true, 330, 240);
            PushButton(SDL_BUTTON_LEFT, false, 330, 240);
        } else {
            PushWheel(1.0f, 0.0f, 330, 240);
        }
        Drain();
        Check(!Pad::IsTouchMainShown() && !FindTouchControl(Pad::kCmdEscape, &tOther), "it hides them");
        SettleFingers(Pad::kContextGame);
        Check(!Pad::IsTouchMainShown(), "for good");
    }

    // What the finger does in the turns that follow, and whether it moves the pointer or presses anything.
    int nDown = 0;
    bool bActs = false;
    const auto Watch = [&](Pad::Context eContext) {
        nDown = 0;
        bActs = false;
        for (int i = 0; i < 6; i++) {
            Turn(&t, eContext);
            Pad::NoteFrameDrawn();
            nDown += CountMsg(kLDown) + CountMsg(0x0203);
            bActs = bActs || CountButtons() || CountMsg(0x0200) || Pad::IsTouchPointerDown() || t.nDown || t.nPressed || t.nReleased ||
                    t.fMoveX != 0.0f || t.fMoveY != 0.0f;
        }
    };
    const float afPlaces[][2] = {{330, 240}, {100, 280}, {tMain.fX, tMain.fY}};  // the world, the stick's zone, a control
    const Pad::Context aeContexts[] = {Pad::kContextGame, Pad::kContextMenu};
    for (const Pad::Context eContext : aeContexts) {
        for (const auto& af : afPlaces) {
            Begin(eContext == Pad::kContextGame ? "hidden controls: a tap in the world" : "hidden controls: a tap in a menu");
            Watch(eContext);
            MoveMouse();
            Watch(eContext);
            FingerTap(af[0], af[1]);
            Watch(eContext);
            Check(!bActs, "does nothing");
            const Pad::Command eEsc = eContext == Pad::kContextGame ? Pad::kCmdEscape : Pad::kCmdMenuBack;
            Check(Pad::ActiveDevice() == Pad::kDeviceTouch && FindTouchControl(eEsc, &tOther), "but show them");
        }
        s_nAheadMs += 1000;  // past the first moments of a menu
        FingerTap(330, 240);
        Watch(eContext);
        Check(nDown == 1, "the next one clicks");
    }

    Begin("hidden controls: the armed skill slot");
    Pad::TouchView tView = {};
    tView.bSkillList = true;
    tView.nArmSlot = 2;
    Pad::SetTouchView(tView);
    Turn(&t, Pad::kContextMenu);
    Check(Pad::GetTouchSlot() == 2, "armed as the list opens");
    MoveMouse();
    Pad::SetTouchView(tView);
    Turn(&t, Pad::kContextMenu);
    Check(Pad::GetTouchSlot() == -1, "not for the mouse");

    // Both in one turn, and the second one later.
    for (int k = 0; k < 2; k++) {
        Begin(k ? "hidden controls: a second finger beside the first" : "hidden controls: two fingers at once");
        SettleFingers(Pad::kContextGame);
        MoveMouse();
        SettleFingers(Pad::kContextGame);
        Finger(SDL_EVENT_FINGER_DOWN, 1, 330, 240);
        if (k) {
            Watch(Pad::kContextGame);
            Check(!bActs, "the first, held, does nothing");
            for (const auto& af : afPlaces) {
                Finger(SDL_EVENT_FINGER_MOTION, 1, af[0], af[1]);
                Watch(Pad::kContextGame);
                Check(!bActs, "nor where it slides");
            }
        }
        Finger(SDL_EVENT_FINGER_DOWN, 2, tMain.fX, tMain.fY);
        Turn(&t);
        Check((t.nDown & Pad::CommandBit(Pad::kCmdSecondBar)) && !Pad::IsTouchPointerDown(), "the second has its control");
        Finger(SDL_EVENT_FINGER_UP, 2, tMain.fX, tMain.fY);
        FingerTap(tMain.fX, tMain.fY);  // the latch off
        SettleFingers(Pad::kContextGame);
        FingerTap(400, 200);
        Watch(Pad::kContextGame);
        Check(nDown == 1, "and another one is the mouse");
        Finger(SDL_EVENT_FINGER_UP, 1, 330, 240);
        Watch(Pad::kContextGame);
        Check(!bActs, "the first lifts for nothing");
    }

    Begin("mouse after touch: a pen");
    Show();
    for (int k = 0; k < 3; k++) {
        SDL_Event e;
        SDL_zero(e);
        e.type = k == 0 ? SDL_EVENT_MOUSE_MOTION : k == 1 ? SDL_EVENT_MOUSE_BUTTON_DOWN : SDL_EVENT_MOUSE_BUTTON_UP;
        if (k == 0) {
            e.motion.windowID = s_nWindowId;
            e.motion.which = SDL_PEN_MOUSEID;
            e.motion.x = 330;
            e.motion.y = 240;
        } else {
            e.button.windowID = s_nWindowId;
            e.button.which = SDL_PEN_MOUSEID;
            e.button.button = SDL_BUTTON_LEFT;
            e.button.down = k == 1;
            e.button.clicks = 1;
            e.button.x = 330;
            e.button.y = 240;
        }
        SDL_PushEvent(&e);
        Drain();
        Check(Pad::IsTouchMainShown(), k == 0 ? "moved, leaves the controls" : k == 1 ? "so does its press" : "and its lift");
    }
    Check(Pad::ActiveDevice() == Pad::kDeviceMouse, "it works as the mouse");
    SettleFingers(Pad::kContextGame);

    Begin("mouse after touch: a key alone");
    PushKey(SDL_SCANCODE_Q, SDLK_Q, true);
    PushKey(SDL_SCANCODE_Q, SDLK_Q, false);
    SettleFingers(Pad::kContextGame);
    Check(Pad::ActiveDevice() == Pad::kDeviceMouse && Pad::IsTouchMainShown(), "leaves them");
    MoveMouse();
    Check(!Pad::IsTouchMainShown(), "the mouse after the key hides them");

    Begin("mouse after touch: our own pointer");
    Show();
    Pad::SetPointer(200.0f, 150.0f);
    Pad::SetPointerButton(Pad::kPointerLeft, true);
    Pad::SetPointerButton(Pad::kPointerLeft, false);
    SettleFingers(Pad::kContextGame);
    Check(Pad::IsTouchMainShown(), "is no mouse");

    Begin("mouse after touch: a finger on a control");
    Finger(SDL_EVENT_FINGER_DOWN, 1, 100, 280);
    Finger(SDL_EVENT_FINGER_MOTION, 1, 160, 280);
    Turn(&t);
    MoveMouse();
    Turn(&t);
    Check(Pad::IsTouchMainShown() && t.fMoveX > 0.5f, "keeps the mouse out");
    Finger(SDL_EVENT_FINGER_UP, 1, 160, 280);
    SettleFingers(Pad::kContextGame);

    Begin("mouse after touch: a finger in a black bar");
    MoveMouse();
    SettleFingers(Pad::kContextGame);
    Finger(SDL_EVENT_FINGER_DOWN, 1, -20, 280);
    s_nLog = 0;
    Drain();
    Check(CountButtons() == 0, "is no click");
    Turn(&t);
    Check(Pad::ActiveDevice() == Pad::kDeviceTouch && Pad::IsTouchMainShown(), "brings the controls back");
    const float afSlide[][2] = {{60, 280}, {140, 280}, {tMain.fX, tMain.fY}};
    bool bCommand = false;
    for (const auto& af : afSlide) {
        Finger(SDL_EVENT_FINGER_MOTION, 1, af[0], af[1]);
        for (int i = 0; i < 3; i++) {
            Turn(&t);
            bCommand = bCommand || t.nDown || t.nPressed || t.fMoveX != 0.0f || t.fMoveY != 0.0f || CountButtons() || Pad::IsTouchPointerDown();
        }
    }
    Finger(SDL_EVENT_FINGER_UP, 1, tMain.fX, tMain.fY);
    Turn(&t);
    Check(!bCommand && !t.nDown && !t.nPressed && !t.nReleased && CountButtons() == 0, "and slides onto the stick and a button for nothing");
    Finger(SDL_EVENT_FINGER_DOWN, 1, 100, 280);
    Finger(SDL_EVENT_FINGER_MOTION, 1, 160, 280);
    Turn(&t);
    Check(t.fMoveX > 0.5f, "the next finger has the stick");
    Finger(SDL_EVENT_FINGER_UP, 1, 160, 280);
    SettleFingers(Pad::kContextGame);

    Begin("mouse after touch: a finger in a black bar with a pad");
    MoveMouse();
    TestPad tPad = AttachPad();
    PadSet(tPad, SDL_GAMEPAD_BUTTON_LEFT_STICK, true);
    PadSet(tPad, SDL_GAMEPAD_BUTTON_LEFT_STICK, false);
    SettleFingers(Pad::kContextGame);
    FingerTap(-20, 240);
    SettleFingers(Pad::kContextGame);
    DetachPad(tPad);
    SettleFingers(Pad::kContextGame);
    Check(!Pad::IsTouchMainShown(), "does not bring them back for when it is gone");

    Begin("hidden controls: a tap with a pad");
    tPad = AttachPad();
    MoveMouse();
    Watch(Pad::kContextGame);
    FingerTap(330, 240);
    Watch(Pad::kContextGame);
    Check(nDown == 1, "clicks");
    DetachPad(tPad);
    SettleFingers(Pad::kContextGame);
}

// Before the first finger and before the mouse has moved.
static void CheckNoControlsYet() {
    Begin("touch controls before the first finger");
    SettleFingers(Pad::kContextGame);
    Check(!Pad::IsTouchMainShown(), "a desktop shows none");
    SettleFingers(Pad::kContextMenu);
}

static void CheckFingers() {
    SDL_SetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS, "1");
    CheckGameFingers();
    CheckMenuFingers();
    CheckNewScreen();
    CheckNoMenuKeys();
    CheckLateScreen();
    CheckTradeButtons();
    CheckGameEnd();
    CheckBeltFinger();
    CheckRemapFingers();
    CheckFingerControls();
    CheckLatch();
    CheckBarFinger();
    CheckMouseHides();
}

// The state of launch: only before the first SetBackQuits and HoldBack of the process.
static void CheckLaunchBack() {
    const auto Back = [] {
        s_nLog = 0;
        PushKey(SDL_SCANCODE_ESCAPE, SDLK_AC_BACK, true);
        PushKey(SDL_SCANCODE_ESCAPE, SDLK_AC_BACK, false);
        Drain();
        return Find(0x0100) != nullptr;  // WM_KEYDOWN
    };
    Begin("Android's Back at launch");
    Check(!Back(), "does nothing");
    SDL_Delay(5100);
    Check(!Back(), "however long the launch takes");
    for (int i = 0; i < 20; i++) {
        Drain();  // as a game's loop: no front end speaks
    }
    Check(!Back(), "nor at once when a loop runs without the front end");
    SDL_Delay(5100);
    Check(Back(), "but 5 s later");
}

static int RunTests() {
    WNDCLASSA tClass;
    memset(&tClass, 0, sizeof(tClass));
    tClass.style = 0x0008;  // CS_DBLCLKS
    tClass.lpfnWndProc = TestWndProc;
    tClass.lpszClassName = "Diablo II";
    tClass.hCursor = LoadCursorA(nullptr, MAKEINTRESOURCEA(0x7f00));
    Check(RegisterClassA(&tClass) != 0, "RegisterClassA");
    Check(RegisterClassA(&tClass) == 0, "RegisterClassA twice fails");

    Begin("CreateWindowExA (WS_OVERLAPPEDWINDOW 640x480) and ShowWindow");
    RECT rcAdjust = {0, 0, (LONG)kClientWidth, (LONG)kClientHeight};
    AdjustWindowRectEx(&rcAdjust, 0xCF0000, FALSE, 0x40000);
    HWND hWnd = CreateWindowExA(0x40000, "Diablo II", "Diablo II", 0xCF0000, 0, 0, rcAdjust.right - rcAdjust.left,
                                rcAdjust.bottom - rcAdjust.top, nullptr, nullptr, nullptr, nullptr);
    Check(hWnd != nullptr, "CreateWindowExA");
    Check(((uintptr_t)hWnd >> 32) == 0, "an HWND is a 32-bit table handle");
    if (!hWnd) {
        return 1;
    }
    Check(s_nLog >= 4 && s_aLog[0].uMsg == 0x0081 && s_aLog[1].uMsg == 0x0001, "WM_NCCREATE then WM_CREATE");
    ExpectMsg(0x0005, 0, 0x01E00280, "WM_SIZE after create");
    ShowWindow(hWnd, 1);
    UpdateWindow(hWnd);
    SetFocus(hWnd);
    Check(Find(0x0018) != nullptr, "ShowWindow sends WM_SHOWWINDOW");
    Check(Find(0x0006) != nullptr && Find(0x0007) != nullptr, "ShowWindow activates and focuses");
    Check(IsWindow(hWnd) && IsWindowVisible(hWnd), "IsWindow, IsWindowVisible");
    RECT rc;
    GetClientRect(hWnd, &rc);
    Check(rc.left == 0 && rc.top == 0 && rc.right == 640 && rc.bottom == 480, "GetClientRect 640x480");
    SDL_Window* pWindow = Win32Posix_GetSdlWindow(hWnd);
    Check(pWindow != nullptr, "an SDL window behind the HWND");
    s_nWindowId = pWindow ? SDL_GetWindowID(pWindow) : 0;
    Drain();
    CheckLaunchBack();  // before anything has reported for the front end
    CheckNoControlsYet();

    Begin("keys: a, with text input");
    PushKey(SDL_SCANCODE_A, SDLK_A, true);
    PushText("a");
    PushKey(SDL_SCANCODE_A, SDLK_A, false);
    Drain();
    ExpectMsg(0x0100, 'A', 0x001E0001, "A down");
    ExpectMsg(0x0102, 'a', 0x001E0001, "the character from text input");
    ExpectMsg(0x0101, 'A', 0xC01E0001, "A up");
    Check(s_nLog == 3 && s_aLog[1].uMsg == 0x0102, "KEYDOWN, CHAR, KEYUP in order, no duplicate CHAR");

    Begin("keys: repeat");
    PushKey(SDL_SCANCODE_A, SDLK_A, true);
    PushKey(SDL_SCANCODE_A, SDLK_A, true, true);
    PushKey(SDL_SCANCODE_A, SDLK_A, false);
    Drain();
    Check(s_nLog == 3 && (uint32_t)s_aLog[1].lParam == 0x401E0001, "the repeat has the previous-state bit");

    Begin("keys: layout letter (AZERTY: the A key types q)");
    PushKey(SDL_SCANCODE_A, SDLK_Q, true);
    PushKey(SDL_SCANCODE_A, SDLK_Q, false);
    Drain();
    ExpectMsg(0x0100, 'Q', 0x001E0001, "the layout's letter, the key's scan code");

    Begin("keys: Shift, GetKeyState");
    PushKey(SDL_SCANCODE_LSHIFT, SDLK_LSHIFT, true);
    Drain();
    ExpectMsg(0x0100, 0x10, 0x002A0001, "VK_SHIFT down");
    Check(GetKeyState(0x10) < 0 && GetKeyState(0xA0) < 0 && GetKeyState(0xA1) >= 0, "VK_SHIFT and VK_LSHIFT down");
    Check(GetAsyncKeyState(0x10) & 0x8000, "GetAsyncKeyState VK_SHIFT");
    PushButton(SDL_BUTTON_RIGHT, true, 5, 6);
    PushButton(SDL_BUTTON_RIGHT, false, 5, 6);
    PushKey(SDL_SCANCODE_LSHIFT, SDLK_LSHIFT, false);
    Drain();
    ExpectMsg(0x0204, 0x0002 | 0x0004, 0x00060005, "WM_RBUTTONDOWN with MK_RBUTTON|MK_SHIFT");
    ExpectMsg(0x0101, 0x10, 0xC02A0001, "VK_SHIFT up");
    Check(GetKeyState(0x10) >= 0, "VK_SHIFT up after the message");

    Begin("keys: control characters (Enter, Backspace, Escape, Tab)");
    PushKey(SDL_SCANCODE_RETURN, SDLK_RETURN, true);
    PushKey(SDL_SCANCODE_BACKSPACE, SDLK_BACKSPACE, true);
    PushKey(SDL_SCANCODE_ESCAPE, SDLK_ESCAPE, true);
    PushKey(SDL_SCANCODE_TAB, SDLK_TAB, true);
    Drain();
    Check(s_nLog == 8 && s_aLog[1].uMsg == 0x0102 && s_aLog[1].wParam == 0x0D && s_aLog[3].wParam == 0x08 &&
              s_aLog[5].wParam == 0x1B && s_aLog[7].wParam == 0x09,
          "each KEYDOWN is followed by its WM_CHAR");
    PushKey(SDL_SCANCODE_RETURN, SDLK_RETURN, false);
    PushKey(SDL_SCANCODE_BACKSPACE, SDLK_BACKSPACE, false);
    PushKey(SDL_SCANCODE_ESCAPE, SDLK_ESCAPE, false);
    PushKey(SDL_SCANCODE_TAB, SDLK_TAB, false);
    Drain();

    Begin("keys: extended (arrows, keypad Enter, right Ctrl)");
    PushKey(SDL_SCANCODE_LEFT, SDLK_LEFT, true);
    PushKey(SDL_SCANCODE_LEFT, SDLK_LEFT, false);
    PushKey(SDL_SCANCODE_KP_ENTER, SDLK_KP_ENTER, true);
    PushKey(SDL_SCANCODE_KP_ENTER, SDLK_KP_ENTER, false);
    PushKey(SDL_SCANCODE_RCTRL, SDLK_RCTRL, true);
    Drain();
    ExpectMsg(0x0100, 0x25, 0x014B0001, "VK_LEFT, extended");
    Check(GetKeyState(0xA3) < 0 && GetKeyState(0xA2) >= 0 && GetKeyState(0x11) < 0, "VK_RCONTROL, not VK_LCONTROL");
    PushKey(SDL_SCANCODE_RCTRL, SDLK_RCTRL, false);
    Drain();

    Begin("keys: Ctrl+V is 0x16");
    PushKey(SDL_SCANCODE_LCTRL, SDLK_LCTRL, true);
    PushKey(SDL_SCANCODE_V, SDLK_V, true);
    PushKey(SDL_SCANCODE_V, SDLK_V, false);
    PushKey(SDL_SCANCODE_LCTRL, SDLK_LCTRL, false);
    Drain();
    ExpectMsg(0x0102, 0x16, 0x002F0001, "Ctrl+V");

#if D2_OS_MAC
    // Command as Ctrl is on by default (UserMac.cpp, a fresh Win32Posix.ini): Cmd is VK_CONTROL.
    Begin("keys: Cmd is Ctrl by default; Cmd-C/V are the Edit menu's characters");
    PushCmdChord();
    ExpectMsg(0x0100, 0x11, 0x001D0001, "Cmd as VK_CONTROL");
    CheckCmdChars();

    // The application menu's "Command Key as Control" turns it off: Cmd is VK_LWIN.
    Win32Posix_MacMenuCommand(kMacCommandCmdAsCtrl);
    Drain();
    Begin("keys: Cmd as itself is VK_LWIN; Cmd-C/V are still the Edit menu's characters");
    PushCmdChord();
    ExpectMsg(0x0100, 0x5B, 0x015B0001, "VK_LWIN, extended");
    Check(GetKeyState(0x11) >= 0, "Cmd is not Ctrl");
    CheckCmdChars();
    Win32Posix_MacMenuCommand(kMacCommandCmdAsCtrl);
    Drain();
#endif

    Begin("keys: Alt (Option) and Alt+F4");
    PushKey(SDL_SCANCODE_LALT, SDLK_LALT, true);
    PushKey(SDL_SCANCODE_F4, SDLK_F4, true);
    PushKey(SDL_SCANCODE_F4, SDLK_F4, false);
    PushKey(SDL_SCANCODE_LALT, SDLK_LALT, false);
    Drain();
    ExpectMsg(0x0104, 0x12, 0x20380001, "VK_MENU is WM_SYSKEYDOWN with the Alt bit");
    ExpectMsg(0x0105, 0x73, 0xE03E0001, "F4 up while Alt is down is WM_SYSKEYUP");
    ExpectMsg(0x0112, 0xF060, 0, "DefWindowProc turns Alt+F4 into SC_CLOSE");
    Check(Find(0x0010) != nullptr, "and SC_CLOSE into WM_CLOSE");
    ExpectMsg(0x0105, 0x12, 0xC0380001, "VK_MENU up");

    Begin("keys: F10 is a system key");
    PushKey(SDL_SCANCODE_F10, SDLK_F10, true);
    PushKey(SDL_SCANCODE_F10, SDLK_F10, false);
    Drain();
    ExpectMsg(0x0104, 0x79, 0x00440001, "F10 down");

    Begin("text: Windows-1252");
    PushText("\xC3\xA9\xE2\x82\xAC\xE4\xB8\xAD");  // e-acute, the euro sign, a CJK character
    Drain();
    Check(s_nLog == 3 && s_aLog[0].wParam == 0xE9 && s_aLog[1].wParam == 0x80 && s_aLog[2].wParam == '?',
          "0xE9, 0x80 and '?' for what 1252 lacks");

    Begin("mouse: move, buttons, double click, wheel, X buttons");
    PushMotion(100.6f, 50.2f);
    PushMotion(101.0f, 51.0f);  // coalesces with the one before
    Drain();
    Check(s_nLog == 1, "two moves coalesce into one WM_MOUSEMOVE");
    ExpectMsg(0x0200, 0, 0x00330065, "WM_MOUSEMOVE (101,51)");
    PushButton(SDL_BUTTON_LEFT, true, 10, 20);
    PushButton(SDL_BUTTON_LEFT, false, 10, 20);
    PushButton(SDL_BUTTON_LEFT, true, 10, 20, 2);
    PushButton(SDL_BUTTON_LEFT, false, 10, 20, 2);
    Drain();
    ExpectMsg(0x0201, 0x0001, 0x0014000A, "WM_LBUTTONDOWN with MK_LBUTTON");
    ExpectMsg(0x0202, 0, 0x0014000A, "WM_LBUTTONUP");
    ExpectMsg(0x0203, 0x0001, 0x0014000A, "WM_LBUTTONDBLCLK (CS_DBLCLKS)");
    POINT pt;
    GetCursorPos(&pt);
    POINT ptClient = pt;
    ScreenToClient(hWnd, &ptClient);
    Check(ptClient.x == 10 && ptClient.y == 20, "GetCursorPos follows the events");
    Begin("mouse: wheel");
    PushWheel(1.0f, 0.0f, 10, 20);
    PushWheel(0.5f, 0.0f, 10, 20);
    PushWheel(0.5f, 0.0f, 10, 20);
    PushWheel(-1.0f, 0.0f, 10, 20);
    Drain();
    Check(s_nLog == 3, "1, 0.5+0.5, -1: three notches");
    Check(s_nLog >= 1 && s_aLog[0].uMsg == 0x020A && (short)HIWORD(s_aLog[0].wParam) == 120 &&
              (uint32_t)s_aLog[0].lParam == (uint32_t)MAKELPARAM(pt.x, pt.y),
          "WM_MOUSEWHEEL +120 at the screen point");
    Check(s_nLog >= 3 && (short)HIWORD(s_aLog[2].wParam) == -120, "WM_MOUSEWHEEL -120");
    Begin("mouse: X buttons");
    PushButton(SDL_BUTTON_X1, true, 10, 20);
    PushButton(SDL_BUTTON_X1, false, 10, 20);
    Drain();
    ExpectMsg(0x020B, 0x00010020, 0x0014000A, "WM_XBUTTONDOWN XBUTTON1, MK_XBUTTON1");

    Begin("mouse: capture and TrackMouseEvent");
    SetCapture(hWnd);
    Check(GetCapture() == hWnd, "GetCapture");
    PushMotion(-5.0f, 700.0f);
    Drain();
    ExpectMsg(0x0200, 0, (uint32_t)MAKELPARAM(-5, 700), "captured moves run outside the client");
    ReleaseCapture();
    struct {
        DWORD cbSize;
        DWORD dwFlags;
        HWND hwndTrack;
        DWORD dwHoverTime;
    } tTrack = {sizeof(tTrack), 2, hWnd, 0};
    TrackMouseEvent((struct tagTRACKMOUSEEVENT*)&tTrack);
    PushWindowEvent(SDL_EVENT_WINDOW_MOUSE_LEAVE);
    PushWindowEvent(SDL_EVENT_WINDOW_MOUSE_LEAVE);
    Drain();
    Check(Find(0x02A3) && !Find(0x02A3, (int)(Find(0x02A3) - s_aLog) + 1), "WM_MOUSELEAVE once");

    Begin("resize: the player resizes a WS_THICKFRAME window");
    SDL_SetWindowSize(pWindow, 800, 600);
    SDL_SyncWindow(pWindow);
    Drain();
    if (!Find(0x0005)) {
        PushWindowEvent(SDL_EVENT_WINDOW_RESIZED, 800, 600);  // a driver that does not report it
        Drain();
    }
    ExpectMsg(0x0005, 0, 0x02580320, "WM_SIZE 800x600");
    GetClientRect(hWnd, &rc);
    Check(rc.right == 800 && rc.bottom == 600, "the client follows");

    Begin("resize: SetWindowPos");
    SetWindowPos(hWnd, (HWND)(intptr_t)-2, 0, 0, 640, 480, 0x16);
    ExpectMsg(0x0005, 0, 0x01E00280, "WM_SIZE 640x480, sent");
    Drain();

    Begin("scaling: a window without WS_THICKFRAME keeps its client");
    SetWindowLongA(hWnd, -16, (LONG)(GetWindowLongA(hWnd, -16) & ~0x40000));
    SDL_SetWindowSize(pWindow, 1280, 960);
    SDL_SyncWindow(pWindow);
    Drain();
    PushWindowEvent(SDL_EVENT_WINDOW_RESIZED, 1280, 960);
    PushMotion(640.0f, 480.0f);
    Drain();
    Check(!Find(0x0005), "no WM_SIZE");
    int nWinW = 0, nWinH = 0;
    SDL_GetWindowSize(pWindow, &nWinW, &nWinH);
    if (nWinW == 1280 && nWinH == 960) {
        ExpectMsg(0x0200, 0, 0x00F00140, "the window's centre is the client's centre (320,240)");
        int nX, nY, nW, nH;
        Win32Posix_GetViewport(hWnd, &nX, &nY, &nW, &nH);
        float fDensity = SDL_GetWindowPixelDensity(pWindow);
        Check(nX == 0 && nY == 0 && nW == (int)(1280 * fDensity) && nH == (int)(960 * fDensity), "the viewport fills it");
        Win32Posix_SetClientSize(hWnd, 800, 600);
        SDL_SyncWindow(pWindow);
        s_nLog = 0;
        PushMotion(640.0f, 480.0f);
        Drain();
        ExpectMsg(0x0200, 0, 0x012C0190, "a client of 800x600: the same place is 400,300");
        SDL_GetWindowSize(pWindow, &nWinW, &nWinH);
        Check(nWinW == 1280 && nWinH == 960, "the window keeps its size");
        Win32Posix_SetClientSize(hWnd, 640, 480);
        Drain();
    } else {
        printf("   (the driver kept the window at %dx%d; the scale check is skipped)\n", nWinW, nWinH);
    }
#if WIN32POSIX_TEST_KERNEL_STUBS
    Begin("scaling: sharp and integer viewports, and the mouse through them");
    SDL_SetWindowSize(pWindow, 1000, 700);
    SDL_SyncWindow(pWindow);
    Drain();
    SDL_GetWindowSize(pWindow, &nWinW, &nWinH);
    int nPixW = 0, nPixH = 0;
    SDL_GetWindowSizeInPixels(pWindow, &nPixW, &nPixH);
    if (nWinW == 1000 && nWinH == 700 && nPixW > 0 && nPixH > 0) {
        float fDensity = (float)nPixW / (float)nWinW;
        int nX, nY, nW, nH;
        s_nScaleMode = kWin32PosixScaleSharp;
        Win32Posix_GetViewport(hWnd, &nX, &nY, &nW, &nH);
        Check(nH == nPixH && nW == (int)(640.0f * (float)nPixH / 480.0f + 0.5f) && nX == (nPixW - nW) / 2 && nY == 0,
              "sharp: the aspect fit, the full height");
        int nMultiple = Win32Posix_ScaleMultiple(640, 480, nPixW, nPixH);
        Check(nMultiple == nPixH / 480, "the whole multiple that fits");
        s_nScaleMode = kWin32PosixScaleInteger;
        Win32Posix_GetViewport(hWnd, &nX, &nY, &nW, &nH);
        Check(nW == 640 * nMultiple && nH == 480 * nMultiple && nX == (nPixW - nW) / 2 && nY == (nPixH - nH) / 2,
              "integer: that multiple, centred");
        // The viewport's top-left pixel is the client's 0,0, its centre the client's centre.
        PushMotion(((float)nX + 0.5f) / fDensity, ((float)nY + 0.5f) / fDensity);
        Drain();
        ExpectMsg(0x0200, 0, 0x00000000, "integer: the viewport's corner is the client's 0,0");
        s_nLog = 0;
        PushMotion(((float)(nX + nW) - 0.5f) / fDensity, ((float)(nY + nH) - 0.5f) / fDensity);
        Drain();
        ExpectMsg(0x0200, 0, 0x01DF027F, "integer: the viewport's last pixel is the client's 639,479");
        s_nScaleMode = kWin32PosixScaleSmooth;
        Win32Posix_GetViewport(hWnd, &nX, &nY, &nW, &nH);
        Check(nH == nPixH && nX == (nPixW - nW) / 2, "smooth: the aspect fit");
        s_nScaleMode = kWin32PosixScaleSharp;
    } else {
        printf("   (the driver kept the window at %dx%d; the scale-mode check is skipped)\n", nWinW, nWinH);
    }
#endif
    Check(Win32Posix_ScaleMultiple(800, 600, 3840, 2160) == 3 && Win32Posix_ScaleMultiple(800, 600, 1600, 1200) == 2 &&
              Win32Posix_ScaleMultiple(800, 600, 640, 480) == 1 && Win32Posix_ScaleMultiple(0, 0, 10, 10) == 1,
          "the whole multiples of 800x600");
    SetWindowPos(hWnd, nullptr, 0, 0, 640, 480, 0x16);
    SDL_SetWindowSize(pWindow, 640, 480);
    SDL_SyncWindow(pWindow);
    Drain();

    Begin("focus");
    PushWindowEvent(SDL_EVENT_WINDOW_FOCUS_LOST);
    PushWindowEvent(SDL_EVENT_WINDOW_FOCUS_GAINED);
    Drain();
    ExpectMsg(0x001C, 0, 0, "WM_ACTIVATEAPP FALSE");
    Check(Find(0x0008) && Find(0x001C, (int)(Find(0x001C) - s_aLog) + 1) &&
              Find(0x001C, (int)(Find(0x001C) - s_aLog) + 1)->wParam == 1,
          "WM_KILLFOCUS, then WM_ACTIVATEAPP TRUE");
    Check(Find(0x0007) != nullptr, "WM_SETFOCUS");
    Check(GetFocus() == hWnd && GetActiveWindow() == hWnd, "focus and activation are back");

    Begin("timers");
    SetTimer(hWnd, 7, 20, nullptr);
    MSG tMsg;
    Uint64 nStart = SDL_GetTicks();
    bool bTimer = false;
    while (!bTimer && SDL_GetTicks() - nStart < 2000) {
        if (GetMessageA(&tMsg, nullptr, 0, 0)) {
            bTimer = tMsg.message == 0x0113 && tMsg.wParam == 7;
            if (tMsg.message == 0x000F) {
                ValidateRect(tMsg.hwnd, nullptr);
            }
            DispatchMessageA(&tMsg);
        }
    }
    Check(bTimer, "WM_TIMER 7 through GetMessageA");
    KillTimer(hWnd, 7);

    Begin("SendMessageA from another thread");
    s_hSendTarget = hWnd;
    SDL_Thread* pThread = SDL_CreateThread(SendFromThread, "sender", nullptr);
    nStart = SDL_GetTicks();
    bool bPosted = false;
    while (!bPosted && SDL_GetTicks() - nStart < 2000) {
        if (GetMessageA(&tMsg, nullptr, 0, 0)) {
            bPosted = tMsg.message == 0x0401;
            DispatchMessageA(&tMsg);
        }
    }
    SDL_WaitThread(pThread, nullptr);
    Check(s_lSendResult == 42, "the owner thread delivered it and the result came back");
    Check(bPosted, "the posted message woke GetMessageA");

    Begin("window close: the close button");
    PushWindowEvent(SDL_EVENT_WINDOW_CLOSE_REQUESTED);
    Drain();
    Check(Find(0x0010) != nullptr, "WM_CLOSE");

    Begin("display");
    int nDesktopWidth = GetSystemMetrics(0), nDesktopHeight = GetSystemMetrics(1);
    printf("   screen %dx%d, caption %d, monitors %d\n", nDesktopWidth, nDesktopHeight, GetSystemMetrics(4),
           GetSystemMetrics(80));
    Check(nDesktopWidth > 0 && nDesktopHeight > 0 && GetSystemMetrics(4) == 0, "GetSystemMetrics");
    DEVMODEA tMode;
    memset(&tMode, 0, sizeof(tMode));
    int nModes = 0;
    bool b800 = false;
    while (EnumDisplaySettingsA(nullptr, (DWORD)nModes, &tMode)) {
        b800 |= tMode.dmPelsWidth == 800 && tMode.dmPelsHeight == 600;
        nModes++;
    }
    Check(nModes >= 3 && b800, "EnumDisplaySettingsA lists 800x600");
    memset(&tMode, 0, sizeof(tMode));
    tMode.dmSize = sizeof(tMode);
    tMode.dmFields = 0x40000 | 0x80000 | 0x100000;
    tMode.dmBitsPerPel = 32;
    tMode.dmPelsWidth = 800;
    tMode.dmPelsHeight = 600;
    Check(ChangeDisplaySettingsA(&tMode, 4) == 0, "ChangeDisplaySettingsA 800x600");
    Check(GetSystemMetrics(0) == 800 && GetSystemMetrics(1) == 600, "the screen is 800x600 now");
    HWND hFull = CreateWindowExA(0x40008, "Diablo II", "fullscreen", 0x80080000, 0, 0, 800, 600, nullptr, nullptr,
                                 nullptr, nullptr);
    ShowWindow(hFull, 1);
    SDL_Window* pFull = Win32Posix_GetSdlWindow(hFull);
    SDL_SyncWindow(pFull);
    Check(pFull && (SDL_GetWindowFlags(pFull) & SDL_WINDOW_FULLSCREEN), "a popup over the screen is fullscreen");
    Check(SDL_GetWindowFullscreenMode(pFull) == nullptr, "desktop fullscreen, no mode switch");
    GetClientRect(hFull, &rc);
    Check(rc.right == 800 && rc.bottom == 600, "its client stays 800x600");
    DestroyWindow(hFull);
    ChangeDisplaySettingsA(nullptr, 0);
    Check(GetSystemMetrics(0) == nDesktopWidth, "ChangeDisplaySettingsA(NULL) restores");
    Check(MessageBoxA(hWnd, "a test message", "Win32Posix", 0x24) == 6, "MessageBoxA's default button, headless");
    Drain();

    CheckDevices();
    CheckFingers();
    CheckItemsFinger(hWnd);
    CheckRemapHeld();
    CheckRemapRules();
    CheckRemapDevices();
    CheckItemsTab(hWnd, pWindow);
    CheckPads();
    CheckPadState();
    CheckReset();
    CheckRepress();
    CheckThresholds();

    Begin("clipboard");
    if (OpenClipboard(hWnd)) {
        EmptyClipboard();
        HGLOBAL hMem = GlobalAlloc(0x2000, 8);
        strcpy((char*)GlobalLock(hMem), "caf\xE9");
        GlobalUnlock(hMem);
        Check(SetClipboardData(CF_TEXT, hMem) != nullptr, "SetClipboardData");
        CloseClipboard();
        GlobalFree(hMem);  // as SetClipboardText does, later
        char* szUtf8 = SDL_GetClipboardText();
        Check(szUtf8 && strcmp(szUtf8, "caf\xC3\xA9") == 0, "SDL holds it as UTF-8");
        SDL_free(szUtf8);
        Check(IsClipboardFormatAvailable(CF_TEXT), "IsClipboardFormatAvailable");
        OpenClipboard(hWnd);
        HANDLE hData = GetClipboardData(CF_TEXT);
        Check(hData && strcmp((char*)GlobalLock(hData), "caf\xE9") == 0, "GetClipboardData gives 1252 back");
        CloseClipboard();
    } else {
        Check(false, "OpenClipboard");
    }

    Begin("rectangles");
    RECT a = {0, 0, 10, 10}, b = {5, 5, 20, 20}, c;
    Check(IntersectRect(&c, &a, &b) && c.left == 5 && c.right == 10, "IntersectRect");
    Check(UnionRect(&c, &a, &b) && c.left == 0 && c.bottom == 20, "UnionRect");
    Check(PtInRect(&a, POINT{0, 0}) && !PtInRect(&a, POINT{10, 5}), "PtInRect: right edge outside");
    SetRect(&c, 1, 2, 3, 4);
    Check(c.left == 1 && c.bottom == 4, "SetRect");

    Begin("quit: Win32Posix_QuitPending");
    while (PeekMessageA(&tMsg, nullptr, 0, 0, 1)) {
    }
    Check(!Win32Posix_QuitPending(), "nothing waiting: no quit");
    PostQuitMessage(3);
    Check(PeekMessageA(&tMsg, nullptr, 0x0201, 0x0201, 0) && tMsg.message == 0x0012,
          "a filtered peek hands out WM_QUIT");
    Check(Win32Posix_QuitPending(), "a posted WM_QUIT is a quit");
    Check(PeekMessageA(&tMsg, nullptr, 0, 0, 1) && tMsg.message == 0x0012 && tMsg.wParam == 3, "WM_QUIT taken");
    Check(!Win32Posix_QuitPending(), "taken: no quit");

    Begin("quit: DestroyWindow and GetMessageA");
    s_bCloseDestroys = true;
    PostMessageA(hWnd, 0x0010, 0, 0);
    Check(Win32Posix_QuitPending(), "a waiting WM_CLOSE is a quit, and stays queued");
    int nGot = 0;
    while (GetMessageA(&tMsg, nullptr, 0, 0)) {
        TranslateMessage(&tMsg);
        DispatchMessageA(&tMsg);
        if (++nGot > 1000) {
            break;
        }
    }
    Check(tMsg.message == 0x0012, "GetMessageA returns FALSE on WM_QUIT");
    Check(Find(0x0002) && Find(0x0082), "WM_DESTROY, WM_NCDESTROY");
    Check(!IsWindow(hWnd), "the handle is gone");
    Check(UnregisterClassA("Diablo II", nullptr), "UnregisterClassA");

    printf("%d checks, %d failed\n", s_nChecks, s_nFailures);
    return s_nFailures ? 1 : 0;
}

// A real window: every message logged until it is closed.
static int RunLive() {
    WNDCLASSA tClass;
    memset(&tClass, 0, sizeof(tClass));
    tClass.style = 0x0008;
    tClass.lpfnWndProc = TestWndProc;
    tClass.lpszClassName = "Diablo II";
    tClass.hCursor = LoadCursorA(nullptr, MAKEINTRESOURCEA(0x7f00));
    RegisterClassA(&tClass);
    s_bCloseDestroys = true;
    HWND hWnd = CreateWindowExA(0x40000, "Diablo II", "Win32Posix: type, click, resize, close", 0xCF0000, 0, 0, 640,
                                480, nullptr, nullptr, nullptr, nullptr);
    ShowWindow(hWnd, 1);
    MSG tMsg;
    while (GetMessageA(&tMsg, nullptr, 0, 0)) {
        if (tMsg.message == 0x000F) {
            ValidateRect(tMsg.hwnd, nullptr);
            continue;
        }
        TranslateMessage(&tMsg);
        DispatchMessageA(&tMsg);
        s_nLog = 0;
    }
    return 0;
}

// <unistd.h> and the Win32 surface do not mix (fd_set): the one call needed, declared.
extern "C" char* mkdtemp(char* szTemplate);

int main(int argc, char** argv) {
    Win32Posix_SetWindowCreateFlags(0);  // no GL context is made here
    if (argc > 1 && strcmp(argv[1], "--live") == 0) {
        return RunLive();
    }
    s_bQuiet = argc > 1 && strcmp(argv[1], "--quiet") == 0;
    // The settings (Win32Posix.ini: Command as Ctrl, the window's place) in a directory of the
    // run's own, so the run neither reads nor writes the player's.
    char szInstall[] = "/tmp/d2_user_test.XXXXXX";
    if (!mkdtemp(szInstall)) {
        printf("FAIL mkdtemp\n");
        return 1;
    }
    setenv("D2_INSTALL_DIR", szInstall, 1);
    int nResult = RunTests();
    char szIni[sizeof(szInstall) + 32];
    snprintf(szIni, sizeof(szIni), "%s/Win32Posix.ini", szInstall);
    remove(szIni);
    remove(szInstall);
    return nResult;
}

#endif  // !defined(_WIN32) && D2_BACKEND_POSIX
