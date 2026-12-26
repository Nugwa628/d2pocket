// Win32Posix: the message queue and the pump on SDL3 (Win32Mac: Win32_Messages.cpp).
//
// One queue for the process, owned by the thread that brought SDL up (the game's main thread).
// PeekMessageA and GetMessageA first drain SDL's events into it as WM_* messages, then hand
// them out in Windows' order of precedence: messages sent from other threads (delivered, not
// returned), posted and input messages in arrival order, WM_QUIT, WM_PAINT, WM_TIMER. Any
// thread may post; a SendMessageA from another thread waits for the owner to deliver it.
#include "Source/StormMac/Win32Posix/UserInternal.h"

#if !defined(_WIN32) && D2_BACKEND_POSIX

#include <stdio.h>
#include <string.h>
#if defined(__ANDROID__)
#include <android/keycodes.h>
#endif

namespace Win32Posix {

static bool OnPumpThread() {
    State& g = G();
    return !g.bSdlReady || g.nPumpThread == SDL_GetCurrentThreadID();
}

static void Wake() {
    State& g = G();
    if (g.bSdlReady && g.nWakeEvent && !OnPumpThread()) {
        SDL_Event tEvent;
        SDL_zero(tEvent);
        tEvent.type = g.nWakeEvent;
        SDL_PushEvent(&tEvent);
    }
}

static void Stamp(MSG* pMsg) {
    pMsg->time = GetTickCount();
    pMsg->pt = G().ptCursor;
}

static void QueueFull(const MSG& tMsg) {
    static bool s_bReported;
    if (!s_bReported) {
        s_bReported = true;
        fprintf(stderr, "Win32Posix: the message queue is full; dropping 0x%04x and later messages\n", tMsg.message);
    }
}

static void RemoveAt(uint32_t nIndex) {
    State& g = G();
    memmove(&g.aQueue[nIndex], &g.aQueue[nIndex + 1], (g.nQueue - nIndex - 1) * sizeof(MSG));
    g.nQueue--;
}

void Enqueue(const MSG& tMsg) {
    State& g = G();
    {
        Lock tGuard;
        // Mouse moves coalesce, as Windows keeps one pending WM_MOUSEMOVE.
        if (tMsg.message == kWmMouseMove && g.nQueue > 0) {
            MSG& tLast = g.aQueue[g.nQueue - 1];
            if (tLast.message == kWmMouseMove && tLast.hwnd == tMsg.hwnd && tLast.wParam == tMsg.wParam) {
                tLast = tMsg;
                return;
            }
        }
        if (g.nQueue >= kQueueSize) {
            QueueFull(tMsg);
            return;
        }
        g.aQueue[g.nQueue++] = tMsg;
    }
    Wake();
}

void EnqueueFront(const MSG& tMsg) {
    State& g = G();
    Lock tGuard;
    if (g.nQueue >= kQueueSize) {
        QueueFull(tMsg);
        return;
    }
    memmove(&g.aQueue[1], &g.aQueue[0], g.nQueue * sizeof(MSG));
    g.aQueue[0] = tMsg;
    g.nQueue++;
}

void Post(HWND hWnd, UINT uMsg, WPARAM wParam, LPARAM lParam) {
    MSG tMsg;
    tMsg.hwnd = hWnd;
    tMsg.message = uMsg;
    tMsg.wParam = wParam;
    tMsg.lParam = lParam;
    Stamp(&tMsg);
    Enqueue(tMsg);
}

void RemoveWindowMessages(HWND hWnd) {
    State& g = G();
    Lock tGuard;
    for (uint32_t i = 0; i < g.nQueue;) {
        if (g.aQueue[i].hwnd == hWnd) {
            RemoveAt(i);
        } else {
            i++;
        }
    }
}

// ---- SDL events to messages ----

// The marker for input this layer made: set while SendSyntheticEvent translates it.
static bool s_bSynthetic;

void SendSyntheticEvent(const SDL_Event& tEvent) {
    const bool bOuter = s_bSynthetic;
    s_bSynthetic = true;
    TranslateSdlEvent(tEvent);
    s_bSynthetic = bOuter;
}

// SDL's own mouse for a finger, on a desktop: TouchControls makes ours.
static bool IsFingerMouse(const SDL_Event& tEvent) {
    switch (tEvent.type) {
    case SDL_EVENT_MOUSE_MOTION:
        return tEvent.motion.which == SDL_TOUCH_MOUSEID;
    case SDL_EVENT_MOUSE_BUTTON_DOWN:
    case SDL_EVENT_MOUSE_BUTTON_UP:
        return tEvent.button.which == SDL_TOUCH_MOUSEID;
    default:
        return false;
    }
}

// SDL's mouse for a pen.
static bool IsPenMouse(const SDL_Event& tEvent) {
    switch (tEvent.type) {
    case SDL_EVENT_MOUSE_MOTION:
        return tEvent.motion.which == SDL_PEN_MOUSEID;
    case SDL_EVENT_MOUSE_BUTTON_DOWN:
    case SDL_EVENT_MOUSE_BUTTON_UP:
        return tEvent.button.which == SDL_PEN_MOUSEID;
    default:
        return false;
    }
}

// Real mouse and keyboard use takes control from the pad. D2_POSIX_SCRIPT stands for a person, so its events count.
static void NoteMouseOrKeyUse(const SDL_Event& tEvent) {
    if (s_bSynthetic) {
        return;
    }
    switch (tEvent.type) {
    case SDL_EVENT_KEY_DOWN:
        // Android's Back is a gesture of the phone, not a keyboard.
        if (tEvent.key.repeat || tEvent.key.key == SDLK_AC_BACK) {
            return;
        }
        break;
    case SDL_EVENT_MOUSE_MOTION:
        // A warp of ours that SDL reports as motion.
        if (IsWarpEcho(tEvent.motion)) {
            return;
        }
        break;
    case SDL_EVENT_MOUSE_BUTTON_DOWN:
    case SDL_EVENT_MOUSE_WHEEL:
        break;
    default:
        return;
    }
    Pad::NoteDeviceUse(Pad::kDeviceMouse);
    if (tEvent.type != SDL_EVENT_KEY_DOWN && !IsPenMouse(tEvent)) {
        Pad::NoteMouseUse();
    }
}

// A click acts where it is let go, if it was pressed on the same control. The events are in the window's points, the screen's boxes in pixels.
static void ClickScreen(const SDL_MouseButtonEvent& tButton, SDL_FPoint tPress, bool bControls) {
    SDL_Window* pWindow = SDL_GetWindowFromID(tButton.windowID);
    int nWidth, nHeight, nPixelWidth, nPixelHeight;
    if (SDL_GetWindowSize(pWindow, &nWidth, &nHeight) && SDL_GetWindowSizeInPixels(pWindow, &nPixelWidth, &nPixelHeight) && nWidth > 0 && nHeight > 0) {
        const float fX = tButton.x * nPixelWidth / nWidth, fY = tButton.y * nPixelHeight / nHeight;
        const float fPressX = tPress.x * nPixelWidth / nWidth, fPressY = tPress.y * nPixelHeight / nHeight;
        if ((bControls ? Pad::IsSameControlsControl : Pad::IsSameRemapControl)(fPressX, fPressY, fX, fY)) {
            (bControls ? Pad::TapControlsScreen : Pad::TapRemapScreen)(fX, fY);
        }
    }
}

static bool s_bCursor;  // the system's pointer is shown: a screen covers the game's

static void HideScreenCursor() {
    if (s_bCursor && !Pad::IsControlsScreenOpen() && !Pad::IsRemapScreenOpen()) {
        s_bCursor = false;
        ApplyCursor();
    }
}

// The Controls and remapping screens keep the mouse and the keyboard from the game while one is open, and Esc closes it. A release goes
// where its press went, so the game neither misses one nor gets one whose press it did not see.
static bool ScreenTakes(const SDL_Event& tEvent) {
    static bool s_abKeys[SDL_SCANCODE_COUNT];  // pressed on the screen
    static uint32_t s_nButtons;
    static bool s_bControlsPress;  // the left button went down on the Controls screen, not on the remapping one
    static SDL_FPoint s_tPress;    // and where
    static bool s_bText;  // the last key pressed was the screen's: so is what it types, until it is let go
    if (s_bSynthetic) {
        return false;
    }
    const bool bControls = Pad::IsControlsScreenOpen() && !Pad::IsRemapScreenOpen();
    const bool bOpen = bControls || Pad::IsRemapScreenOpen();
    switch (tEvent.type) {
    case SDL_EVENT_WINDOW_FOCUS_LOST:  // what is let go elsewhere never arrives
        SDL_zeroa(s_abKeys);
        s_nButtons = 0;
        s_bText = false;
        s_bCursor = false;  // getting the focus back hides it: the next motion shows it
        return false;
    case SDL_EVENT_KEY_DOWN:
    case SDL_EVENT_KEY_UP: {
        const SDL_KeyboardEvent& tKey = tEvent.key;
        if ((uint32_t)tKey.scancode >= SDL_SCANCODE_COUNT) {
            return bOpen;
        }
        bool& bTaken = s_abKeys[tKey.scancode];
        const bool bWasTaken = bTaken;
        if (tEvent.type == SDL_EVENT_KEY_UP) {
            bTaken = false;
            s_bText = s_bText && !bWasTaken;
            return bWasTaken;
        }
        if (tKey.repeat) {
            s_bText = bOpen || bWasTaken;
            return s_bText;
        }
        bTaken = s_bText = bOpen;
        if (bOpen && (tKey.key == SDLK_ESCAPE || tKey.key == SDLK_AC_BACK)) {
            (bControls ? Pad::LeaveControlsScreen : Pad::CloseRemapScreen)();
        }
        return bOpen;
    }
    case SDL_EVENT_MOUSE_BUTTON_DOWN:
    case SDL_EVENT_MOUSE_BUTTON_UP: {
        const uint32_t nBit = 1u << (tEvent.button.button & 31);
        const bool bTaken = tEvent.type == SDL_EVENT_MOUSE_BUTTON_DOWN ? bOpen : (s_nButtons & nBit) != 0;
        s_nButtons &= ~nBit;
        if (tEvent.type == SDL_EVENT_MOUSE_BUTTON_DOWN && bOpen) {
            s_nButtons |= nBit;
            if (tEvent.button.button == SDL_BUTTON_LEFT) {
                s_bControlsPress = bControls;
                s_tPress = {tEvent.button.x, tEvent.button.y};
            }
        } else if (bTaken && bOpen && s_bControlsPress == bControls && tEvent.button.button == SDL_BUTTON_LEFT) {
            ClickScreen(tEvent.button, s_tPress, bControls);
        }
        return bTaken;
    }
    case SDL_EVENT_TEXT_INPUT:
        return bOpen || s_bText;
    case SDL_EVENT_MOUSE_MOTION:
        if (bOpen && !s_bCursor) {
            s_bCursor = true;
            SDL_ShowCursor();
        }
        return bOpen;
    case SDL_EVENT_MOUSE_WHEEL:
        return bOpen;
    default:
        return false;
    }
}

// The front end says it in every turn of its loop that finds no message, and a game never does. Turns, not time: a stall has none.
constexpr int kBackQuitsTurns = 10;
static bool s_bFrontEnd;  // it has said something, no longer ago than that
static bool s_bBackQuits;
static int s_nBackQuitsTurns;  // without a message, since it was said
static bool s_bPressAlone;     // Back's press is queued and no release follows it
constexpr uint64_t kHoldBackMs = 5000;
// At launch and at a game's end no end is set, as closing a game can take longer than that. The first loop to run more than
// kBackQuitsTurns idle turns without the front end sets one.
constexpr uint64_t kNoHoldBackEnd = UINT64_MAX;
// Since launch or a game's end: Back does nothing before this, or before the front end speaks.
static uint64_t s_nHoldBackEndMs = kNoHoldBackEnd;
static bool s_bBackDown;           // Android's Back is pressed and not let go
static bool s_bBackTaken;          // its repeats and its release go no further

namespace Pad {

void SetBackQuits(bool bQuits) {
    s_bFrontEnd = true;
    s_bBackQuits = bQuits;
    s_nBackQuitsTurns = 0;
    s_nHoldBackEndMs = 0;
}

void HoldBack() {
    s_nHoldBackEndMs = kNoHoldBackEnd;
    s_nBackQuitsTurns = 0;
    s_bFrontEnd = s_bBackQuits = false;  // what the menu said before the game no longer holds
    if (!s_bBackDown || s_bBackTaken) {
        return;
    }
    // Pressed in the game and still down. A menu's button acts on a release too, so none gets this one, and the key is let go here.
    s_bBackTaken = true;
    State& g = G();
    {
        Lock tGuard;
        for (uint32_t i = 0; i < g.nQueue;) {
            if (g.aQueue[i].message == kWmKeyDown && g.aQueue[i].wParam == kVkEscape) {
                RemoveAt(i);
            } else {
                i++;
            }
        }
    }
    SetAsyncKey(kVkEscape, false);
    MSG tUp = {};
    tUp.message = kWmKeyUp;
    tUp.wParam = kVkEscape;
    ApplyKeyMessage(tUp);
}

}  // namespace Pad

static void NoteIdleTurn() {
    // The drains before the launch videos are one turn each, so loading and videos do not start the 5 s.
    if (s_nHoldBackEndMs == kNoHoldBackEnd && ++s_nBackQuitsTurns > kBackQuitsTurns) {
        s_nHoldBackEndMs = SDL_GetTicks() + kHoldBackMs;
    }
    if (s_bFrontEnd && ++s_nBackQuitsTurns > kBackQuitsTurns) {
        s_bFrontEnd = false;
        s_bBackQuits = false;
    }
}

// Input can lead to another screen, and Back may quit from that one: it counts as quitting until the front end has spoken again.
static void DoubtBack() {
    s_bBackQuits = s_bFrontEnd;
}

static bool IsKeyOrButton(UINT uMsg) {
    return (uMsg >= kWmKeyDown && uMsg <= kWmSysKeyUp) || (uMsg >= kWmLButtonDown && uMsg <= kWmRButtonUp);
}

// Android's Back. Where Escape would quit it is dropped. In the rest of the front end it is a press alone: a button's Escape
// hotkey acts on the release too, and that would reach the screen the press opened. In a game a release goes where its press
// went.
static bool TakeBack(const SDL_Event& tEvent) {
    if ((tEvent.type != SDL_EVENT_KEY_DOWN && tEvent.type != SDL_EVENT_KEY_UP) || tEvent.key.key != SDLK_AC_BACK) {
        return false;
    }
    s_bBackDown = tEvent.type == SDL_EVENT_KEY_DOWN;
    if (tEvent.type == SDL_EVENT_KEY_DOWN && !tEvent.key.repeat) {
        const bool bDrop = s_bBackQuits || SDL_GetTicks() < s_nHoldBackEndMs;
        const bool bAlone = !bDrop && s_bFrontEnd;
        DoubtBack();  // the next one can be pumped before this one has reached its screen
        s_bBackTaken = bDrop || bAlone;
        if (bAlone) {
            OnSdlKey(tEvent.key);
            SetAsyncKey(kVkEscape, false);
            s_bPressAlone = true;
        }
    }
    return s_bBackTaken;
}

#if defined(__ANDROID__)
// For a button of a pad it has not opened yet, SDL presses a key itself, from keyboard 0: Escape for B, whose repeats reach
// the next menu and whose release goes to the pad once that is open. Such a button does nothing. raw is Android's key code:
// real keys come from another keyboard, and keys of our own have none. The D-pad and Back stay: a keyboard or a remote can
// report a D-pad, is then never opened, and arrives only this way.
static bool IsPadStandIn(const SDL_Event& tEvent) {
    if ((tEvent.type != SDL_EVENT_KEY_DOWN && tEvent.type != SDL_EVENT_KEY_UP) || tEvent.key.which != 0) {
        return false;
    }
    const int nCode = tEvent.key.raw;
    return (nCode >= AKEYCODE_BUTTON_A && nCode <= AKEYCODE_BUTTON_MODE) ||
           (nCode >= AKEYCODE_BUTTON_1 && nCode <= AKEYCODE_BUTTON_16);
}
#endif

static bool s_bRenderReset;

void TranslateSdlEvent(const SDL_Event& tEvent) {
    State& g = G();
    if (tEvent.type == SDL_EVENT_RENDER_DEVICE_RESET || tEvent.type == SDL_EVENT_RENDER_TARGETS_RESET) {
        s_bRenderReset = true;
        return;
    }
#if defined(__ANDROID__)
    if (IsPadStandIn(tEvent)) {
        return;
    }
#endif
    if (IsFingerMouse(tEvent) || OnMacCommandEvent(tEvent)) {
        return;
    }
    NoteMouseOrKeyUse(tEvent);
    if (ScreenTakes(tEvent) || TakeBack(tEvent)) {
        return;
    }
    switch (tEvent.type) {
    case SDL_EVENT_KEY_DOWN:
    case SDL_EVENT_KEY_UP:
        OnSdlKey(tEvent.key);
        return;
    case SDL_EVENT_TEXT_INPUT:
        OnSdlText(tEvent.text);
        return;
    case SDL_EVENT_MOUSE_MOTION:
        OnSdlMouseMotion(tEvent.motion);
        return;
    case SDL_EVENT_MOUSE_BUTTON_DOWN:
    case SDL_EVENT_MOUSE_BUTTON_UP:
        OnSdlMouseButton(tEvent.button);
        return;
    case SDL_EVENT_MOUSE_WHEEL:
        OnSdlMouseWheel(tEvent.wheel);
        return;
    case SDL_EVENT_GAMEPAD_AXIS_MOTION:
    case SDL_EVENT_GAMEPAD_BUTTON_DOWN:
    case SDL_EVENT_GAMEPAD_BUTTON_UP:
    case SDL_EVENT_GAMEPAD_ADDED:
    case SDL_EVENT_GAMEPAD_REMOVED:
    case SDL_EVENT_GAMEPAD_REMAPPED:
        OnSdlGamepad(tEvent);
        return;
    case SDL_EVENT_FINGER_DOWN:
    case SDL_EVENT_FINGER_MOTION:
    case SDL_EVENT_FINGER_UP:
    case SDL_EVENT_FINGER_CANCELED:
        // SDL also makes fingers from the mouse and the pen, which arrive as the mouse already.
        if (tEvent.tfinger.touchID != SDL_MOUSE_TOUCHID && tEvent.tfinger.touchID != SDL_PEN_TOUCHID) {
            OnSdlFinger(tEvent.tfinger);
        }
        return;
    case SDL_EVENT_QUIT: {
        // Cmd-Q, the Dock's Quit, a logout: the main window is asked to close.
        HWND hMain = MainWindow();
        if (hMain) {
            Post(hMain, kWmClose, 0, 0);
        } else {
            PostQuitMessage(0);
        }
        return;
    }
    default:
        break;
    }
    if (tEvent.type < SDL_EVENT_WINDOW_FIRST || tEvent.type > SDL_EVENT_WINDOW_LAST) {
        return;
    }
    HWND hWnd = WndFromSdlId(tEvent.window.windowID);
    if (!hWnd) {
        return;
    }
    switch (tEvent.type) {
    case SDL_EVENT_WINDOW_CLOSE_REQUESTED:
        Post(hWnd, kWmClose, 0, 0);
        break;
    case SDL_EVENT_WINDOW_FOCUS_GAINED:
        if (!g.bAppActive) {
            g.bAppActive = true;
            Post(hWnd, kWmActivateApp, TRUE, 0);
        }
        if (g.hActive != hWnd) {
            HWND hOld = g.hActive;
            g.hActive = hWnd;
            Post(hWnd, kWmNcActivate, TRUE, 0);
            Post(hWnd, kWmActivate, 1, (LPARAM)hOld);
        }
        if (g.hFocus != hWnd) {
            HWND hOld = g.hFocus;
            g.hFocus = hWnd;
            Post(hWnd, kWmSetFocus, (WPARAM)hOld, 0);
        }
        if (Wnd* pWnd = WndFromHandle(hWnd)) {
            SDL_StartTextInput(pWnd->pSdlWindow);
        }
        ApplyCursor();
        break;
    case SDL_EVENT_WINDOW_FOCUS_LOST:
        if (g.hFocus == hWnd) {
            g.hFocus = nullptr;
            Post(hWnd, kWmKillFocus, 0, 0);
        }
        if (g.hActive == hWnd) {
            Post(hWnd, kWmNcActivate, FALSE, 0);
            Post(hWnd, kWmActivate, 0, 0);
        }
        if (g.bAppActive) {
            g.bAppActive = false;
            Post(hWnd, kWmActivateApp, FALSE, 0);
        }
        Pad::ResetPad();
        Pad::ResetTouch();
        Pad::ReleasePointer();
        ResetKeys();
        break;
    case SDL_EVENT_WINDOW_RESIZED:
        OnSdlResized(hWnd, tEvent.window.data1, tEvent.window.data2);
        break;
    case SDL_EVENT_WINDOW_MOVED:
        OnSdlMoved(hWnd);
        break;
    case SDL_EVENT_WINDOW_MINIMIZED:
        Post(hWnd, kWmSize, kSizeMinimized, 0);
        break;
    case SDL_EVENT_WINDOW_MAXIMIZED:
    case SDL_EVENT_WINDOW_RESTORED:
        if (Wnd* pWnd = WndFromHandle(hWnd)) {
            Post(hWnd, kWmSize, tEvent.type == SDL_EVENT_WINDOW_MAXIMIZED ? kSizeMaximized : kSizeRestored,
                 MAKELPARAM(pWnd->nClientWidth, pWnd->nClientHeight));
        }
        InvalidateRect(hWnd, nullptr, TRUE);
        break;
    case SDL_EVENT_WINDOW_EXPOSED:
    case SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED:
        InvalidateRect(hWnd, nullptr, TRUE);
        break;
    case SDL_EVENT_WINDOW_MOUSE_LEAVE:
        OnSdlMouseLeave(hWnd);
        break;
    default:
        break;
    }
}

void PumpSdl() {
    State& g = G();
    if (!g.bSdlReady || !OnPumpThread()) {
        return;
    }
    SDL_Event tEvent;
    while (SDL_PollEvent(&tEvent)) {
        TranslateSdlEvent(tEvent);
    }
    HideScreenCursor();
    RunScript();
}

// ---- taking a message ----

static bool InRange(UINT uMsg, UINT nMin, UINT nMax) {
    return (nMin == 0 && nMax == 0) || (uMsg >= nMin && uMsg <= nMax);
}

// hWnd NULL takes any message; (HWND)-1 only those posted to no window; a window its own and
// its children's.
static bool ForWindow(HWND hMsgWnd, HWND hFilter) {
    if (!hFilter) {
        return true;
    }
    if (hFilter == (HWND)(intptr_t)-1) {
        return hMsgWnd == nullptr;
    }
    for (HWND h = hMsgWnd; h; h = GetParent(h)) {
        if (h == hFilter) {
            return true;
        }
    }
    return false;
}

static void DeliverSent() {
    State& g = G();
    for (;;) {
        State::Sent* pSent;
        {
            Lock tGuard;
            if (g.nSent == 0) {
                return;
            }
            pSent = g.apSent[0];
            memmove(&g.apSent[0], &g.apSent[1], (g.nSent - 1) * sizeof(g.apSent[0]));
            g.nSent--;
        }
        LRESULT lResult = CallProc(pSent->hWnd, pSent->uMsg, pSent->wParam, pSent->lParam);
        {
            Lock tGuard;
            pSent->lResult = lResult;
            pSent->bDone = true;
        }
        SDL_BroadcastCondition(g.pSentDone);
    }
}

static bool TakeTimer(MSG* pMsg, HWND hFilter, UINT nMin, UINT nMax, bool bRemove) {
    State& g = G();
    if (!InRange(kWmTimer, nMin, nMax)) {
        return false;
    }
    uint64_t nNow = SDL_GetTicks();
    for (uint32_t i = 0; i < g.nTimers; i++) {
        State::Timer& t = g.aTimers[i];
        if (t.nDue <= nNow && ForWindow(t.hWnd, hFilter)) {
            pMsg->hwnd = t.hWnd;
            pMsg->message = kWmTimer;
            pMsg->wParam = t.nId;
            pMsg->lParam = (LPARAM)t.pfnProc;
            Stamp(pMsg);
            if (bRemove) {
                t.nDue = nNow + t.nElapse;  // no backlog, as Windows
            }
            return true;
        }
    }
    return false;
}

static bool TakePaint(MSG* pMsg, HWND hFilter, UINT nMin, UINT nMax) {
    if (!InRange(kWmPaint, nMin, nMax)) {
        return false;
    }
    for (uint32_t i = kDesktopSlot + 1; i < kMaxWindows; i++) {
        Wnd& w = G().aWindows[i];
        HWND hWnd = (HWND)MakeHandle(kHwndTag, i);
        if (w.bUsed && w.bNeedsPaint && (w.dwStyle & kWsVisible) && ForWindow(hWnd, hFilter)) {
            pMsg->hwnd = hWnd;
            pMsg->message = kWmPaint;
            pMsg->wParam = 0;
            pMsg->lParam = 0;
            Stamp(pMsg);
            return true;  // stays until the window is validated
        }
    }
    return false;
}

static bool TakeMessage(MSG* pMsg, HWND hFilter, UINT nMin, UINT nMax, bool bRemove) {
    State& g = G();
    DeliverSent();
    {
        Lock tGuard;
        for (uint32_t i = 0; i < g.nQueue; i++) {
            if (ForWindow(g.aQueue[i].hwnd, hFilter) && InRange(g.aQueue[i].message, nMin, nMax)) {
                *pMsg = g.aQueue[i];
                if (bRemove) {
                    RemoveAt(i);
                }
                goto taken;
            }
        }
        if (g.bQuitPosted) {
            pMsg->hwnd = nullptr;
            pMsg->message = kWmQuit;
            pMsg->wParam = (WPARAM)(intptr_t)g.nQuitCode;
            pMsg->lParam = 0;
            Stamp(pMsg);
            if (bRemove) {
                g.bQuitPosted = false;
            }
            return true;
        }
    }
    return TakePaint(pMsg, hFilter, nMin, nMax) || TakeTimer(pMsg, hFilter, nMin, nMax, bRemove);
taken:
    if (bRemove) {
        ApplyKeyMessage(*pMsg);
        if (s_bPressAlone && pMsg->message == kWmKeyDown && pMsg->wParam == kVkEscape) {
            s_bPressAlone = false;
            MSG tUp = *pMsg;
            tUp.message = kWmKeyUp;
            ApplyKeyMessage(tUp);  // GetKeyState's table: the key is not held
        }
        if (IsKeyOrButton(pMsg->message)) {
            DoubtBack();
        }
    }
    return true;
}

// The milliseconds until the next timer is due, or -1.
static Sint32 NextTimerWait() {
    State& g = G();
    if (g.nTimers == 0) {
        return -1;
    }
    uint64_t nNow = SDL_GetTicks();
    uint64_t nNext = UINT64_MAX;
    for (uint32_t i = 0; i < g.nTimers; i++) {
        nNext = g.aTimers[i].nDue < nNext ? g.aTimers[i].nDue : nNext;
    }
    return nNext <= nNow ? 0 : (Sint32)(nNext - nNow > 0x7FFFFFFF ? 0x7FFFFFFF : nNext - nNow);
}

}  // namespace Win32Posix

using namespace Win32Posix;

// wRemoveMsg: PM_NOREMOVE 0, PM_REMOVE 1; PM_NOYIELD 2 is ignored.
BOOL PeekMessageA(LPMSG lpMsg, HWND hWnd, UINT wMsgFilterMin, UINT wMsgFilterMax, UINT wRemoveMsg) {
    if (!lpMsg) {
        return FALSE;
    }
    PumpSdl();
    if (TakeMessage(lpMsg, hWnd, wMsgFilterMin, wMsgFilterMax, (wRemoveMsg & PM_REMOVE) != 0)) {
        return TRUE;
    }
    if (!hWnd && !wMsgFilterMin && !wMsgFilterMax && OnPumpThread()) {
        NoteIdleTurn();
    }
    return FALSE;
}

// TakeMessage hands out a posted WM_QUIT whatever the filter, as Windows does, so one peek
// for WM_CLOSE sees both.
bool Win32Posix_TakeRenderReset(void) {
    const bool bReset = s_bRenderReset;
    s_bRenderReset = false;
    return bReset;
}

BOOL Win32Posix_QuitPending(void) {
    MSG tMsg;
    return PeekMessageA(&tMsg, nullptr, kWmClose, kWmClose, PM_NOREMOVE);
}

// Waits for a message: FALSE for WM_QUIT, TRUE for anything else.
BOOL GetMessageA(LPMSG lpMsg, HWND hWnd, UINT wMsgFilterMin, UINT wMsgFilterMax) {
    if (!lpMsg) {
        return -1;
    }
    State& g = G();
    for (;;) {
        PumpSdl();
        if (TakeMessage(lpMsg, hWnd, wMsgFilterMin, wMsgFilterMax, true)) {
            return lpMsg->message != kWmQuit;
        }
        Sint32 nWait = NextTimerWait();
        if (g.bSdlReady && OnPumpThread()) {
            SDL_WaitEventTimeout(nullptr, nWait < 0 || nWait > 100 ? 100 : nWait);
        } else {
            Lock tGuard;
            SDL_WaitConditionTimeout(g.pSentDone, g.pLock, nWait < 0 || nWait > 10 ? 10 : nWait);
        }
    }
}

LRESULT DispatchMessageA(const MSG* lpMsg) {
    if (!lpMsg) {
        return 0;
    }
    if (lpMsg->message == kWmTimer && lpMsg->lParam) {
        ((TIMERPROC)lpMsg->lParam)(lpMsg->hwnd, kWmTimer, (UINT_PTR)lpMsg->wParam, GetTickCount());
        return 0;
    }
    if (!lpMsg->hwnd) {
        return 0;
    }
    return CallProc(lpMsg->hwnd, lpMsg->message, lpMsg->wParam, lpMsg->lParam);
}

BOOL PostMessageA(HWND hWnd, UINT Msg, WPARAM wParam, LPARAM lParam) {
    if (hWnd && !WndFromHandle(hWnd)) {
        SetLastError(1400);  // ERROR_INVALID_WINDOW_HANDLE
        return FALSE;
    }
    Post(hWnd, Msg, wParam, lParam);
    return TRUE;
}

LRESULT SendMessageA(HWND hWnd, UINT Msg, WPARAM wParam, LPARAM lParam) {
    if (!WndFromHandle(hWnd)) {
        SetLastError(1400);  // ERROR_INVALID_WINDOW_HANDLE
        return 0;
    }
    if (OnPumpThread()) {
        return CallProc(hWnd, Msg, wParam, lParam);
    }
    State& g = G();
    State::Sent tSent = {hWnd, Msg, wParam, lParam, 0, false};
    {
        Lock tGuard;
        if (g.nSent >= kMaxSent) {
            return 0;
        }
        g.apSent[g.nSent++] = &tSent;
    }
    Wake();
    Lock tGuard;
    while (!tSent.bDone) {
        SDL_WaitCondition(g.pSentDone, g.pLock);
    }
    return tSent.lResult;
}

void PostQuitMessage(int nExitCode) {
    State& g = G();
    {
        Lock tGuard;
        g.bQuitPosted = true;
        g.nQuitCode = nExitCode;
    }
    Wake();
}

UINT_PTR SetTimer(HWND hWnd, UINT_PTR nIDEvent, UINT uElapse, TIMERPROC lpTimerFunc) {
    State& g = G();
    if (hWnd && !WndFromHandle(hWnd)) {
        SetLastError(1400);  // ERROR_INVALID_WINDOW_HANDLE
        return 0;
    }
    if (uElapse < 10) {
        uElapse = 10;  // USER_TIMER_MINIMUM
    }
    if (!hWnd) {
        nIDEvent = ++g.nNextTimerId;
    }
    uint64_t nDue = SDL_GetTicks() + uElapse;
    for (uint32_t i = 0; i < g.nTimers; i++) {
        State::Timer& t = g.aTimers[i];
        if (t.hWnd == hWnd && t.nId == nIDEvent) {
            t.nElapse = uElapse;
            t.pfnProc = (void*)lpTimerFunc;
            t.nDue = nDue;
            return hWnd ? 1 : nIDEvent;
        }
    }
    if (g.nTimers >= kMaxTimers) {
        SetLastError(1158);  // ERROR_NO_MORE_USER_HANDLES
        return 0;
    }
    g.aTimers[g.nTimers++] = {hWnd, nIDEvent, uElapse, (void*)lpTimerFunc, nDue};
    return hWnd ? 1 : nIDEvent;
}

BOOL KillTimer(HWND hWnd, UINT_PTR uIDEvent) {
    State& g = G();
    for (uint32_t i = 0; i < g.nTimers; i++) {
        if (g.aTimers[i].hWnd == hWnd && g.aTimers[i].nId == uIDEvent) {
            g.aTimers[i] = g.aTimers[--g.nTimers];
            Lock tGuard;
            for (uint32_t j = 0; j < g.nQueue;) {
                const MSG& m = g.aQueue[j];
                if (m.message == kWmTimer && m.hwnd == hWnd && m.wParam == uIDEvent) {
                    RemoveAt(j);
                } else {
                    j++;
                }
            }
            return TRUE;
        }
    }
    return FALSE;
}

#endif  // !defined(_WIN32) && D2_BACKEND_POSIX
