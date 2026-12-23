// Win32Posix: the pad's and the fingers' mouse and keys, and the menu driver shared by the front end and the panels.
#include "Source/StormMac/Win32Posix/UserInternal.h"

#if !defined(_WIN32) && D2_BACKEND_POSIX

#include <math.h>
#include <stdio.h>
#include <string.h>

namespace Win32Posix::Pad {

namespace {

// Full tilt crosses the picture's height in 0.8 s at any resolution; the tilt is squared, for fine control near the middle.
constexpr float kHeightsPerSecond = 1.25f;
// A move is a posted message and the menus draw only on a turn that finds none, so the stick moves the pointer this often at most.
constexpr uint64_t kStepMs = 16;
constexpr uint64_t kMaxStepMs = 100;
// The D-pad's step in a menu that lists nothing: this many to the picture's height.
constexpr float kDpadSteps = 20.0f;
// As IsWarpEcho: how long a warp's motion may take to come back, and by how many SDL points the server may round it.
constexpr uint64_t kEchoMs = 1000;
constexpr float kEchoSlack = 1.5f;

struct Warped {
    int nX, nY;
    uint64_t nTimeMs;  // 0: unused
};

struct Pointer {
    bool bKnown;
    float fX, fY;      // game pixels, with the fraction the cursor cannot hold
    int nPutX, nPutY;  // the pixel the cursor was last put or found on
    Warped aWarps[64];
    uint32_t nWarps;
    bool bMoving;
    uint64_t nStepMs;
    bool abButton[2];
    bool abLeftHalf[2];  // the half of the picture the button went down in
    InputDevice eDevice;  // at the last ReleasePointer
    bool abKey[kPadKeyCount];
};

Pointer s_tPointer;

float Held(float f, int nSize) {
    return f >= 0 ? f < (float)nSize ? f : (float)nSize - 0.01f : 0;  // NaN gives 0
}

POINT CursorInClient(const Wnd* pWnd) {
    POINT ptOrigin;
    ClientOrigin(pWnd, &ptOrigin);
    return {G().ptCursor.x - ptOrigin.x, G().ptCursor.y - ptOrigin.y};
}

bool IsLateWarp(const Wnd* pWnd, POINT pt) {
    float fLeft, fRight, fY;
    ClientToSdl(pWnd, 0, 0, &fLeft, &fY);
    ClientToSdl(pWnd, 1000, 0, &fRight, &fY);
    const int nSlack = fRight > fLeft ? (int)(kEchoSlack * 1000.0f / (fRight - fLeft) + 0.5f) : 0;
    const uint64_t nNow = NowMs();
    for (const Warped& t : s_tPointer.aWarps) {
        if (t.nTimeMs && nNow - t.nTimeMs < kEchoMs && SDL_abs((int)pt.x - t.nX) <= nSlack && SDL_abs((int)pt.y - t.nY) <= nSlack) {
            return true;
        }
    }
    return false;
}

// Our position stands while the stored cursor is where we put it or is a late warp of ours; else the mouse or the game moved it.
void Sync(const Wnd* pWnd) {
    Pointer& s = s_tPointer;
    const POINT pt = CursorInClient(pWnd);
    if (s.bKnown && ((pt.x == s.nPutX && pt.y == s.nPutY) || IsLateWarp(pWnd, pt))) {
        return;
    }
    // A cursor still at the screen's 0,0 was never set (a run without a mouse): start in the middle.
    const bool bUnset = !s.bKnown && G().ptCursor.x == 0 && G().ptCursor.y == 0;
    s.fX = bUnset ? (float)pWnd->nClientWidth * 0.5f : Held((float)pt.x + 0.5f, pWnd->nClientWidth);
    s.fY = bUnset ? (float)pWnd->nClientHeight * 0.5f : Held((float)pt.y + 0.5f, pWnd->nClientHeight);
    s.nPutX = (int)pt.x;
    s.nPutY = (int)pt.y;
    s.bKnown = true;
}

// A press at a game pixel, through the route real clicks take; clicks 1, so two quick presses stay two presses.
void SendPress(const Wnd* pWnd, PointerButton eButton, int nX, int nY) {
    SDL_Event tEvent;
    SDL_zero(tEvent);
    tEvent.type = SDL_EVENT_MOUSE_BUTTON_DOWN;
    tEvent.button.timestamp = SDL_GetTicksNS();
    tEvent.button.windowID = pWnd->nSdlId;
    tEvent.button.button = eButton == kPointerRight ? SDL_BUTTON_RIGHT : SDL_BUTTON_LEFT;
    tEvent.button.down = true;
    tEvent.button.clicks = 1;
    ClientToSdl(pWnd, nX, nY, &tEvent.button.x, &tEvent.button.y);
    SendSyntheticEvent(tEvent);
}

// A mouse message at a point of the main window's client, to the window a real event would go to.
void PostMouse(const Wnd* pWnd, UINT uMsg, WPARAM wParam, int nX, int nY) {
    const Wnd* pCapture = G().hCapture ? WndFromHandle(G().hCapture) : nullptr;
    const Wnd* pTarget = pCapture ? pCapture : pWnd;
    POINT ptFrom, ptTo;
    ClientOrigin(pWnd, &ptFrom);
    ClientOrigin(pTarget, &ptTo);
    Post(HandleFromWnd(pTarget), uMsg, wParam, MAKELPARAM(nX + ptFrom.x - ptTo.x, nY + ptFrom.y - ptTo.y));
}

// As OnSdlMouseButton, but with our mark, and at any point: the cursor stays where it is.
void PostRelease(const Wnd* pWnd, PointerButton eButton, int nX, int nY, uint32_t nMark = kOwnReleaseFlag) {
    const BYTE nVk = eButton == kPointerRight ? kVkRButton : kVkLButton;
    SetAsyncKey(nVk, false);
    G().abKeyState[nVk] &= (BYTE)~0x80;
    PostMouse(pWnd, eButton == kPointerRight ? kWmRButtonUp : kWmLButtonUp, MouseKeyFlags() | nMark, nX, nY);
}

// Lets go of a held button without its click: a release where nothing takes it, after a move there, as many handlers test the last move's place.
void CancelButton(PointerButton eButton) {
    if (!s_tPointer.abButton[eButton]) {
        return;
    }
    s_tPointer.abButton[eButton] = false;
    const Wnd* pWnd = WndFromHandle(MainWindow());
    if (!pWnd) {
        return;
    }
    float fX, fY;
    GetPointer(&fX, &fY);
    // Top edge, next to the middle: in both side panels but on nothing; beside them a release ends the choice of an item to identify (char.cpp).
    const int nOutX = pWnd->nClientWidth / 2 + (s_tPointer.abLeftHalf[eButton] ? -1 : 1);
    PostMouse(pWnd, kWmMouseMove, MouseKeyFlags(), nOutX, 0);
    PostRelease(pWnd, eButton, nOutX, 0, kOwnReleaseFlag | kOwnCancelFlag);
    PostMouse(pWnd, kWmMouseMove, MouseKeyFlags(), (int)fX, (int)fY);
}

void CancelButtons() {
    CancelButton(kPointerLeft);
    CancelButton(kPointerRight);
}

// The first pixel of row nY that shows item nItem, from column nX on in steps of nStep past the items above it; false for none.
bool FreeInRow(const MenuView& tView, int nItem, int nY, int nStep, int* pnX) {
    const PadRect& rc = tView.pItems[nItem].rc;
    while (*pnX >= rc.nLeft && *pnX < rc.nRight) {
        const int nOver = SnapItemAt(tView.pItems, tView.nItems, (float)*pnX + 0.5f, (float)nY + 0.5f);
        if (nOver == nItem) {
            return true;
        }
        const PadRect& rcOver = tView.pItems[nOver].rc;
        *pnX = nStep > 0 ? rcOver.nRight : rcOver.nLeft - 1;
    }
    return false;
}

// The item's middle; where earlier items cover that, the pixel nearest to it that SnapItemAt gives back as this one; all covered, the middle.
void FreePoint(const MenuView& tView, int nItem, float* pfX, float* pfY) {
    const PadRect& rc = tView.pItems[nItem].rc;
    const float fMidX = (float)(rc.nLeft + rc.nRight) * 0.5f;
    const float fMidY = (float)(rc.nTop + rc.nBottom) * 0.5f;
    *pfX = fMidX;
    *pfY = fMidY;
    if (SnapItemAt(tView.pItems, tView.nItems, fMidX, fMidY) == nItem) {
        return;
    }
    float fNearest = INFINITY;
    const auto TryRow = [&](int nY) {
        if (nY < rc.nTop || nY >= rc.nBottom) {
            return;
        }
        for (int nStep = -1; nStep <= 1; nStep += 2) {
            int nX = (int)floorf(fMidX);
            if (FreeInRow(tView, nItem, nY, nStep, &nX)) {
                const float fX = (float)nX + 0.5f, fY = (float)nY + 0.5f;
                const float fFar = (fX - fMidX) * (fX - fMidX) + (fY - fMidY) * (fY - fMidY);
                if (fFar < fNearest) {
                    fNearest = fFar;
                    *pfX = fX;
                    *pfY = fY;
                }
            }
        }
    };
    // The nearest free pixel is in the middle's row or touches the top or bottom edge of an item that covers what is nearer.
    TryRow((int)floorf(fMidY));
    for (int i = 0; i < nItem; i++) {
        TryRow(tView.pItems[i].rc.nTop - 1);
        TryRow(tView.pItems[i].rc.nBottom);
    }
}

void LogNoItems(const char* szName) {
    static char aszLogged[32][48];
    static int nLogged;
    for (int i = 0; i < nLogged; i++) {
        if (!strncmp(aszLogged[i], szName, sizeof(aszLogged[i]) - 1)) {
            return;
        }
    }
    if (nLogged == (int)SDL_arraysize(aszLogged)) {
        return;
    }
    snprintf(aszLogged[nLogged++], sizeof(aszLogged[0]), "%s", szName);
    fprintf(stderr, "Win32Posix: pad: menu %s lists nothing to snap to; the D-pad moves the pointer in steps\n", szName);
}

struct DpadWay {
    Command eCommand;
    Direction eDirection;
    PadKey eKey;
    int nX, nY;
};

constexpr DpadWay kDpadWays[] = {
    {kCmdMenuUp, kDirUp, kKeyUp, 0, -1},
    {kCmdMenuDown, kDirDown, kKeyDown, 0, 1},
    {kCmdMenuLeft, kDirLeft, kKeyLeft, -1, 0},
    {kCmdMenuRight, kDirRight, kKeyRight, 1, 0},
};

void StepDpad(const MenuView& tView, const DpadWay& tWay) {
    if (tView.eDpad == kDpadArrows) {
        TapKey(tWay.eKey);
        return;
    }
    if (tView.eDpad != kDpadSnap) {
        return;
    }
    float fX, fY;
    GetPointer(&fX, &fY);
    if (tView.nItems > 0) {
        const int nItem = FindSnap(tView.pItems, tView.nItems, fX, fY, tWay.eDirection);
        if (nItem >= 0) {
            FreePoint(tView, nItem, &fX, &fY);
            SetPointer(fX, fY);
        }
        return;
    }
    LogNoItems(tView.szName);
    int nWidth, nHeight;
    if (GetGameSize(&nWidth, &nHeight)) {
        const float fStep = (float)nHeight / kDpadSteps;
        SetPointer(fX + (float)tWay.nX * fStep, fY + (float)tWay.nY * fStep);
    }
}

void StepTab(const MenuView& tView, int nStep) {
    const int nItem = FindTab(tView.pItems, tView.nItems, tView.nCurrentTab, nStep);
    if (nItem >= 0) {
        float fX, fY;
        FreePoint(tView, nItem, &fX, &fY);
        ClickAt(kPointerLeft, fX, fY);
    }
}

void ReleaseFor(const Intent& tIntent, Command eCommand, PointerButton eButton) {
    if (!IsReleased(tIntent, eCommand)) {
        return;
    }
    if (tIntent.nCancelled & CommandBit(eCommand)) {
        CancelButton(eButton);
    } else {
        SetPointerButton(eButton, false);
    }
}

}  // namespace

bool GetGameSize(int* pnWidth, int* pnHeight) {
    const Wnd* pWnd = WndFromHandle(MainWindow());
    if (!pWnd || pWnd->nClientWidth <= 0 || pWnd->nClientHeight <= 0) {
        return false;
    }
    *pnWidth = pWnd->nClientWidth;
    *pnHeight = pWnd->nClientHeight;
    return true;
}

void GetPointer(float* pfX, float* pfY) {
    const Wnd* pWnd = WndFromHandle(MainWindow());
    if (!pWnd) {
        *pfX = 0;
        *pfY = 0;
        return;
    }
    Sync(pWnd);
    *pfX = Held(s_tPointer.fX, pWnd->nClientWidth);
    *pfY = Held(s_tPointer.fY, pWnd->nClientHeight);
}

void SetPointer(float fX, float fY) {
    Pointer& s = s_tPointer;
    const Wnd* pWnd = WndFromHandle(MainWindow());
    if (!pWnd) {
        return;
    }
    s.fX = Held(fX, pWnd->nClientWidth);
    s.fY = Held(fY, pWnd->nClientHeight);
    s.nPutX = (int)s.fX;
    s.nPutY = (int)s.fY;
    s.bKnown = true;
    const POINT pt = CursorInClient(pWnd);
    if (pt.x == s.nPutX && pt.y == s.nPutY) {
        return;
    }
    s.aWarps[s.nWarps++ % SDL_arraysize(s.aWarps)] = {s.nPutX, s.nPutY, NowMs()};
    POINT ptOrigin;
    ClientOrigin(pWnd, &ptOrigin);
    SetCursorPos(ptOrigin.x + s.nPutX, ptOrigin.y + s.nPutY);
}

void StepPointer(float fX, float fY, uint64_t nNowMs) {
    Pointer& s = s_tPointer;
    const float fTilt = sqrtf(fX * fX + fY * fY);
    if (!(fTilt > 0)) {
        s.bMoving = false;
        return;
    }
    if (!s.bMoving) {
        s.bMoving = true;
        s.nStepMs = nNowMs;
        return;
    }
    const uint64_t nElapsed = nNowMs - s.nStepMs;
    int nWidth, nHeight;
    if (nElapsed < kStepMs || !GetGameSize(&nWidth, &nHeight)) {
        return;
    }
    s.nStepMs = nNowMs;
    const float fPart = fTilt < 1 ? fTilt : 1;
    const float fSeconds = (float)(nElapsed < kMaxStepMs ? nElapsed : kMaxStepMs) / 1000.0f;
    const float fPixels = fPart * fPart / fTilt * (float)nHeight * kHeightsPerSecond * GetSettings().fPointerSpeed * fSeconds;
    float fAtX, fAtY;
    GetPointer(&fAtX, &fAtY);
    SetPointer(fAtX + fX * fPixels, fAtY + fY * fPixels);
}

void SetPointerButton(PointerButton eButton, bool bDown) {
    const Wnd* pWnd = WndFromHandle(MainWindow());
    if (!pWnd || eButton > kPointerRight || s_tPointer.abButton[eButton] == bDown) {
        return;
    }
    s_tPointer.abButton[eButton] = bDown;
    float fX, fY;
    GetPointer(&fX, &fY);
    SetPointer(fX, fY);  // the move goes before the button, also when a late warp has the cursor elsewhere
    if (bDown) {
        s_tPointer.abLeftHalf[eButton] = fX < (float)pWnd->nClientWidth * 0.5f;
        SendPress(pWnd, eButton, (int)fX, (int)fY);
    } else {
        const POINT pt = CursorInClient(pWnd);
        PostRelease(pWnd, eButton, (int)pt.x, (int)pt.y);
    }
}

void ClickAt(PointerButton eButton, float fX, float fY) {
    CancelButtons();  // both: the front end's buttons take the release of either as theirs
    SetPointer(fX, fY);
    SetPointerButton(eButton, true);
    SetPointerButton(eButton, false);
}

void SetKey(PadKey eKey, bool bDown) {
    static const SDL_Scancode aScancodes[] = {
        SDL_SCANCODE_ESCAPE, SDL_SCANCODE_RETURN, SDL_SCANCODE_UP,     SDL_SCANCODE_DOWN,      SDL_SCANCODE_LEFT,
        SDL_SCANCODE_RIGHT,  SDL_SCANCODE_TAB,    SDL_SCANCODE_LSHIFT, SDL_SCANCODE_BACKSPACE,
    };
    static_assert(SDL_arraysize(aScancodes) == kPadKeyCount, "one scancode for each PadKey");
    const Wnd* pWnd = WndFromHandle(MainWindow());
    if (!pWnd || eKey >= kPadKeyCount || s_tPointer.abKey[eKey] == bDown) {
        return;
    }
    s_tPointer.abKey[eKey] = bDown;
    SDL_Event tEvent;
    SDL_zero(tEvent);
    tEvent.type = bDown ? SDL_EVENT_KEY_DOWN : SDL_EVENT_KEY_UP;
    tEvent.key.timestamp = SDL_GetTicksNS();
    tEvent.key.windowID = pWnd->nSdlId;
    tEvent.key.scancode = aScancodes[eKey];
    tEvent.key.key = SDL_GetKeyFromScancode(aScancodes[eKey], SDL_KMOD_NONE, false);
    tEvent.key.down = bDown;
    SendSyntheticEvent(tEvent);
}

void TapKey(PadKey eKey) {
    if (eKey < kPadKeyCount && !s_tPointer.abKey[eKey]) {
        SetKey(eKey, true);
        SetKey(eKey, false);
    }
}

void ReleasePointer() {
    Pointer& s = s_tPointer;
    s.bMoving = false;
    // Whatever the cursor shows after a change of device is where the pad goes on from; without one, our warps may still be on their way.
    if (s.eDevice != ActiveDevice()) {
        s.eDevice = ActiveDevice();
        memset(s.aWarps, 0, sizeof(s.aWarps));
    }
    CancelButtons();
    for (int i = 0; i < kPadKeyCount; i++) {
        SetKey((PadKey)i, false);
    }
}

void StepMenu(const Intent& tIntent, const MenuView& tView, uint64_t nNowMs) {
    // Releases first: in a step where the device changes, a command can be in both.
    ReleaseFor(tIntent, kCmdMenuSelect, kPointerLeft);
    ReleaseFor(tIntent, kCmdMenuUse, kPointerRight);
    if (IsReleased(tIntent, kCmdMenuShift)) {
        SetKey(kKeyShift, false);
    }
    if (IsPressed(tIntent, kCmdMenuShift)) {
        SetKey(kKeyShift, true);
    }

    StepPointer(tIntent.fMoveX, tIntent.fMoveY, nNowMs);
    for (const DpadWay& tWay : kDpadWays) {
        if (IsPressed(tIntent, tWay.eCommand)) {
            StepDpad(tView, tWay);
        }
    }
    if (tView.nCurrentTab != -1) {
        if (IsPressed(tIntent, kCmdMenuPrevTab)) {
            StepTab(tView, -1);
        }
        if (IsPressed(tIntent, kCmdMenuNextTab)) {
            StepTab(tView, 1);
        }
    }

    if (IsPressed(tIntent, kCmdMenuSelect)) {
        if (tView.bSelectIsEnter) {
            TapKey(kKeyEnter);
        } else {
            CancelButton(kPointerRight);
            SetPointerButton(kPointerLeft, true);
        }
    }
    if (IsPressed(tIntent, kCmdMenuUse)) {
        CancelButton(kPointerLeft);  // as in ClickAt
        SetPointerButton(kPointerRight, true);
    }
    if (IsPressed(tIntent, kCmdMenuBack) || IsPressed(tIntent, kCmdMenuClose)) {
        TapKey(kKeyEscape);
    }
}

}  // namespace Win32Posix::Pad

#endif  // !defined(_WIN32) && D2_BACKEND_POSIX
