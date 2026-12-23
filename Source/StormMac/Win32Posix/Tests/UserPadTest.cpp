// Tests of PadPointer.cpp on SDL's dummy video driver: the messages it makes, taken off the real queue. Part of d2_user_test.
#if !defined(_WIN32) && D2_BACKEND_POSIX

#include <SDL3/SDL.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "Source/StormMac/Win32Posix/UserInternal.h"
#include "Source/StormMac/Win32Posix/Win32PosixMac.h"
#include "Source/StormMac/Win32Posix/Win32PosixPad.h"

using namespace Win32Posix;
using namespace Win32Posix::Pad;

int UserTestMain(int argc, char** argv);  // UserTest.cpp's main
int RunFormsTests();                      // PadFormsTest.cpp

// <unistd.h> and <sys/wait.h> do not mix with the Win32 surface.
extern "C" int fork(void);
extern "C" int waitpid(int nPid, int* pnStatus, int nOptions);
extern "C" void _exit(int nStatus);
extern "C" char* mkdtemp(char* szTemplate);

namespace {

int s_nChecks, s_nFailures;

void Check(bool bOk, int nLine, const char* szWhat) {
    s_nChecks++;
    if (!bOk) {
        s_nFailures++;
        printf("FAIL %s:%d: %s\n", __FILE__, nLine, szWhat);
    }
}
#define CHECK(bCondition) Check((bCondition), __LINE__, #bCondition)

constexpr int kWidth = 800, kHeight = 600;
constexpr WPARAM kMkLeft = 1, kMkRight = 2;

struct Seen {
    UINT uMsg;
    WPARAM wParam;
    int nX, nY;
};
Seen s_aSeen[256];
int s_nSeen;

// Two buttons over the same rectangle: one tests a release's own place, as the front end does, one the last move's, as the party screen does.
constexpr PadRect kButton = {300, 200, 400, 240};
struct Panel {
    bool bPressed;
    int nMoveX, nMoveY;
    int nClicksByRelease, nClicksByMove;
};
Panel s_tPanel;

bool IsIn(const PadRect& rc, int nX, int nY) {
    return nX >= rc.nLeft && nX < rc.nRight && nY >= rc.nTop && nY < rc.nBottom;
}

LRESULT PanelProc(HWND hWnd, UINT uMsg, WPARAM wParam, LPARAM lParam) {
    const int nX = (short)LOWORD(lParam), nY = (short)HIWORD(lParam);
    if (((uMsg >= kWmMouseMove && uMsg <= kWmRButtonUp) || uMsg == kWmKeyDown || uMsg == kWmKeyUp) &&
        s_nSeen < (int)SDL_arraysize(s_aSeen)) {
        s_aSeen[s_nSeen++] = {uMsg, wParam, nX, nY};
    }
    switch (uMsg) {
    case kWmMouseMove:
        s_tPanel.nMoveX = nX;
        s_tPanel.nMoveY = nY;
        break;
    case kWmLButtonDown:
    case kWmRButtonDown:
        s_tPanel.bPressed = IsIn(kButton, nX, nY);
        SetCapture(hWnd);
        break;
    case kWmLButtonUp:
    case kWmRButtonUp:
        s_tPanel.nClicksByRelease += s_tPanel.bPressed && IsIn(kButton, nX, nY);
        s_tPanel.nClicksByMove += s_tPanel.bPressed && IsIn(kButton, s_tPanel.nMoveX, s_tPanel.nMoveY);
        s_tPanel.bPressed = false;
        ReleaseCapture();
        break;
    default:
        break;
    }
    return DefWindowProcA(hWnd, uMsg, wParam, lParam);
}

// Dispatches what is queued, as the game's loops do before they draw.
void Drain() {
    MSG tMsg;
    while (PeekMessageA(&tMsg, nullptr, 0, 0, PM_REMOVE)) {
        if (tMsg.message == kWmPaint) {
            ValidateRect(tMsg.hwnd, nullptr);
            continue;
        }
        TranslateMessage(&tMsg);
        DispatchMessageA(&tMsg);
    }
}

bool SawAt(int n, UINT uMsg, WPARAM wParam, int nX, int nY) {
    return n < s_nSeen && s_aSeen[n].uMsg == uMsg && s_aSeen[n].wParam == wParam && s_aSeen[n].nX == nX && s_aSeen[n].nY == nY;
}

int CountSeen(UINT uMsg) {
    int nCount = 0;
    for (int i = 0; i < s_nSeen; i++) {
        nCount += s_aSeen[i].uMsg == uMsg;
    }
    return nCount;
}

bool IsPointerAt(float fX, float fY) {
    float fAtX, fAtY;
    GetPointer(&fAtX, &fAtY);
    return fAtX == fX && fAtY == fY;
}

POINT CursorAt() {
    POINT ptOrigin;
    ClientOrigin(WndFromHandle(MainWindow()), &ptOrigin);
    return {G().ptCursor.x - ptOrigin.x, G().ptCursor.y - ptOrigin.y};
}

void PutCursor(int nX, int nY) {
    POINT ptOrigin;
    ClientOrigin(WndFromHandle(MainWindow()), &ptOrigin);
    G().ptCursor = {ptOrigin.x + nX, ptOrigin.y + nY};
}

bool IsKeyUp(int nVk) {
    return !(G().abKeyState[nVk] & 0x80) && !(G().abAsyncState[nVk] & 0x80);
}

void Begin(const char* szName, float fX = 350, float fY = 220) {
    printf("-- pointer: %s\n", szName);
    ReleasePointer();
    SetPointer(fX, fY);
    Drain();
    s_nSeen = 0;
    s_tPanel.nClicksByRelease = 0;
    s_tPanel.nClicksByMove = 0;
}

MenuView View(const SnapItem* pItems, int nItems, int nTab = -1) {
    return {"test", kDpadSnap, false, pItems, nItems, nTab};
}

Intent Pressed(Command eCommand) {
    Intent t = {};
    t.nDown = t.nPressed = CommandBit(eCommand);
    return t;
}

Intent Released(Command eCommand, bool bCancelled = false) {
    Intent t = {};
    t.nReleased = CommandBit(eCommand);
    t.nCancelled = bCancelled ? t.nReleased : 0;
    return t;
}

void Menu(const Intent& t, const MenuView& tView = View(nullptr, 0)) {
    StepMenu(t, tView, NowMs());
}

void TestPlainClick() {
    Begin("A down and up is a click");
    Menu(Pressed(kCmdMenuSelect));
    Drain();
    CHECK(s_nSeen == 1 && SawAt(0, kWmLButtonDown, kMkLeft, 350, 220));
    CHECK(G().hCapture && !IsKeyUp(kVkLButton));
    s_nSeen = 0;
    Menu(Released(kCmdMenuSelect));
    Drain();
    CHECK(s_nSeen == 1 && SawAt(0, kWmLButtonUp, kOwnReleaseFlag, 350, 220));
    CHECK(s_tPanel.nClicksByRelease == 1 && s_tPanel.nClicksByMove == 1);
    CHECK(!G().hCapture && IsKeyUp(kVkLButton));

    Begin("X down and up is a right click");
    Menu(Pressed(kCmdMenuUse));
    Menu(Released(kCmdMenuUse));
    Drain();
    CHECK(s_nSeen == 2 && SawAt(0, kWmRButtonDown, kMkRight, 350, 220) && SawAt(1, kWmRButtonUp, kOwnReleaseFlag, 350, 220));

    Begin("a real mouse release has no mark");
    SDL_Event tEvent;
    SDL_zero(tEvent);
    tEvent.type = SDL_EVENT_MOUSE_BUTTON_UP;
    tEvent.button.windowID = WndFromHandle(MainWindow())->nSdlId;
    tEvent.button.button = SDL_BUTTON_LEFT;
    tEvent.button.clicks = 1;
    ClientToSdl(WndFromHandle(MainWindow()), 350, 220, &tEvent.button.x, &tEvent.button.y);
    SDL_PushEvent(&tEvent);
    Drain();
    CHECK(s_nSeen == 1 && SawAt(0, kWmLButtonUp, 0, 350, 220));
}

// A press, then bQueued: no message handled in between.
void TestCancel(float fX, bool bQueued, bool bRight) {
    char szName[80];
    snprintf(szName, sizeof(szName), "%s let go by ReleasePointer at x %g%s", bRight ? "right" : "left", fX, bQueued ? ", press still queued" : "");
    Begin(szName, fX, 220);
    const PointerButton eButton = bRight ? kPointerRight : kPointerLeft;
    const WPARAM nHeld = bRight ? kMkRight : kMkLeft;
    const int nOutX = fX < 400 ? 399 : 401;
    SetPointerButton(eButton, true);
    if (!bQueued) {
        Drain();
    }
    ReleasePointer();
    CHECK(CursorAt().x == (int)fX && CursorAt().y == 220);
    Drain();
    CHECK(s_nSeen == 4);
    CHECK(SawAt(0, bRight ? kWmRButtonDown : kWmLButtonDown, nHeld, (int)fX, 220));
    CHECK(SawAt(1, kWmMouseMove, nHeld, nOutX, 0));
    CHECK(SawAt(2, bRight ? kWmRButtonUp : kWmLButtonUp, kOwnReleaseFlag | kOwnCancelFlag, nOutX, 0));
    CHECK(SawAt(3, kWmMouseMove, 0, (int)fX, 220));
    CHECK(!s_tPanel.nClicksByRelease && !s_tPanel.nClicksByMove);
    CHECK(!G().hCapture && IsKeyUp(bRight ? kVkRButton : kVkLButton));
    CHECK(CursorAt().x == (int)fX && CursorAt().y == 220 && IsPointerAt(fX, 220));

    s_nSeen = 0;
    ReleasePointer();
    Drain();
    CHECK(s_nSeen == 0);
}

void TestCancelKeepsHalf() {
    Begin("dragged to the other half, then let go");
    SetPointerButton(kPointerLeft, true);
    SetPointer(700.5f, 300.25f);
    Drain();
    s_nSeen = 0;
    ReleasePointer();
    Drain();
    CHECK(s_nSeen == 3 && SawAt(0, kWmMouseMove, kMkLeft, 399, 0) && SawAt(1, kWmLButtonUp, kOwnReleaseFlag | kOwnCancelFlag, 399, 0));
    CHECK(SawAt(2, kWmMouseMove, 0, 700, 300) && IsPointerAt(700.5f, 300.25f));

    Begin("both buttons held");
    SetPointerButton(kPointerLeft, true);
    SetPointerButton(kPointerRight, true);
    ReleasePointer();
    Drain();
    CHECK(!s_tPanel.nClicksByRelease && !s_tPanel.nClicksByMove);
    CHECK(CountSeen(kWmLButtonUp) == 1 && CountSeen(kWmRButtonUp) == 1 && SawAt(s_nSeen - 1, kWmMouseMove, 0, 350, 220));
    CHECK(IsKeyUp(kVkLButton) && IsKeyUp(kVkRButton));

    Begin("the mouse took over: the cursor stays the mouse's");
    NoteDeviceUse(kDevicePad);
    ReleasePointer();
    SetPointerButton(kPointerLeft, true);
    Drain();
    NoteDeviceUse(kDeviceMouse);
    PutCursor(620, 410);
    s_nSeen = 0;
    ReleasePointer();
    Drain();
    CHECK(s_nSeen == 3 && SawAt(2, kWmMouseMove, 0, 620, 410));
    CHECK(CursorAt().x == 620 && CursorAt().y == 410 && !s_tPanel.nClicksByRelease);

    Begin("focus lost in the step of the press");
    SDL_Event tEvent;
    SDL_zero(tEvent);
    tEvent.type = SDL_EVENT_WINDOW_FOCUS_LOST;
    tEvent.window.windowID = WndFromHandle(MainWindow())->nSdlId;
    Menu(Pressed(kCmdMenuSelect));
    SDL_PushEvent(&tEvent);
    Drain();
    CHECK(CountSeen(kWmLButtonDown) == 1 && CountSeen(kWmLButtonUp) == 1);
    CHECK(!s_tPanel.nClicksByRelease && !s_tPanel.nClicksByMove && !G().hCapture && IsKeyUp(kVkLButton));
}

void TestTakenAway() {
    Begin("a cancelled release is not a click");
    Menu(Pressed(kCmdMenuSelect));
    Drain();
    Menu(Released(kCmdMenuSelect, true));
    Drain();
    CHECK(CountSeen(kWmLButtonUp) == 1 && !s_tPanel.nClicksByRelease && !s_tPanel.nClicksByMove);
    Menu(Pressed(kCmdMenuUse));
    Menu(Released(kCmdMenuUse, true));
    Drain();
    CHECK(CountSeen(kWmRButtonUp) == 1 && !s_tPanel.nClicksByRelease && !s_tPanel.nClicksByMove);

    Begin("cancelled and pressed again in one step");
    Menu(Pressed(kCmdMenuSelect));
    Intent t = Pressed(kCmdMenuSelect);
    t.nReleased = t.nCancelled = t.nPressed;
    Menu(t);
    Drain();
    CHECK(CountSeen(kWmLButtonDown) == 2 && CountSeen(kWmLButtonUp) == 1 && !s_tPanel.nClicksByRelease);
    CHECK(s_nSeen > 0 && SawAt(s_nSeen - 1, kWmLButtonDown, kMkLeft, 350, 220) && !IsKeyUp(kVkLButton));
    Menu(Released(kCmdMenuSelect));
    Drain();
    CHECK(s_tPanel.nClicksByRelease == 1);
}

void TestOtherButtonsWhileHeld() {
    const SnapItem aTabs[] = {{{100, 50, 200, 80}, kSnapTab, 0}, {{210, 50, 310, 80}, kSnapTab, 1}};
    Begin("RB while A is held");
    Menu(Pressed(kCmdMenuSelect), View(aTabs, 2, 0));
    Menu(Pressed(kCmdMenuNextTab), View(aTabs, 2, 0));
    Menu(Released(kCmdMenuSelect), View(aTabs, 2, 1));
    Drain();
    CHECK(!s_tPanel.nClicksByRelease && !s_tPanel.nClicksByMove);
    // The driver reports the warp to the tab as one more move at the end.
    CHECK(s_nSeen <= 7 && SawAt(2, kWmLButtonUp, kOwnReleaseFlag | kOwnCancelFlag, 399, 0) && SawAt(3, kWmMouseMove, 0, 260, 65));
    CHECK(SawAt(4, kWmLButtonDown, kMkLeft, 260, 65) && SawAt(5, kWmLButtonUp, kOwnReleaseFlag, 260, 65));

    Begin("X while A is held");
    Menu(Pressed(kCmdMenuSelect));
    Menu(Pressed(kCmdMenuUse));
    Drain();
    CHECK(!s_tPanel.nClicksByRelease && CountSeen(kWmLButtonUp) == 1 && CountSeen(kWmRButtonDown) == 1);
    Menu(Released(kCmdMenuUse));
    Menu(Released(kCmdMenuSelect));
    Drain();
    CHECK(s_tPanel.nClicksByRelease == 1 && CountSeen(kWmLButtonUp) == 1);

    Begin("the stick while A is held is a drag");
    Menu(Pressed(kCmdMenuSelect));
    StepPointer(1, 0, 1000);
    StepPointer(1, 0, 1100);
    Drain();
    CHECK(!CountSeen(kWmLButtonUp) && CountSeen(kWmMouseMove) == 1 && s_aSeen[1].wParam == kMkLeft && s_aSeen[1].nX > 400);
    const int nX = s_aSeen[1].nX;
    Menu(Released(kCmdMenuSelect));
    Drain();
    CHECK(SawAt(2, kWmLButtonUp, kOwnReleaseFlag, nX, 220) && !s_tPanel.nClicksByRelease);
}

void TestKeys() {
    Begin("Enter mode");
    MenuView tView = View(nullptr, 0);
    tView.bSelectIsEnter = true;
    Menu(Pressed(kCmdMenuSelect), tView);
    Menu(Released(kCmdMenuSelect), tView);
    Drain();
    CHECK(s_nSeen == 2 && s_aSeen[0].uMsg == kWmKeyDown && s_aSeen[0].wParam == 0x0D && s_aSeen[1].uMsg == kWmKeyUp);

    Begin("Escape");
    Menu(Pressed(kCmdMenuBack));
    Drain();
    CHECK(s_nSeen == 2 && s_aSeen[0].uMsg == kWmKeyDown && s_aSeen[0].wParam == 0x1B && s_aSeen[1].uMsg == kWmKeyUp);

    Begin("Shift held over a click");
    Menu(Pressed(kCmdMenuShift));
    Menu(Pressed(kCmdMenuSelect));
    Drain();
    CHECK(s_nSeen == 2 && s_aSeen[0].wParam == 0x10 && SawAt(1, kWmLButtonDown, kMkLeft | 4, 350, 220) && !IsKeyUp(kVkShift));
    ReleasePointer();
    Drain();
    CHECK(IsKeyUp(kVkShift) && s_aSeen[s_nSeen - 1].uMsg == kWmKeyUp && !s_tPanel.nClicksByRelease);
}

void TestPointer() {
    Begin("SetPointer");
    SetPointer(120.75f, 80.5f);
    CHECK(IsPointerAt(120.75f, 80.5f) && CursorAt().x == 120 && CursorAt().y == 80);
    Drain();
    CHECK(s_nSeen == 1 && SawAt(0, kWmMouseMove, 0, 120, 80));
    SetPointer(120.25f, 80.0f);
    Drain();
    CHECK(s_nSeen == 1 && IsPointerAt(120.25f, 80.0f));
    SetPointer(-50, 5000);
    CHECK(CursorAt().x == 0 && CursorAt().y == kHeight - 1);

    Begin("StepPointer");
    StepPointer(0, 1, 5000);
    CHECK(IsPointerAt(350, 220));
    StepPointer(0, 1, 5010);
    CHECK(IsPointerAt(350, 220));
    StepPointer(0, 1, 5020);
    float fX, fY;
    GetPointer(&fX, &fY);
    const float fFull = fY - 220;
    CHECK(fX == 350 && fFull > 14.9f && fFull < 15.1f);
    StepPointer(0, 0.5f, 5040);
    GetPointer(&fX, &fY);
    CHECK(fY - 220 - fFull > fFull * 0.24f && fY - 220 - fFull < fFull * 0.26f);
    StepPointer(0, 0, 5060);
    StepPointer(0, 1, 9000);
    CHECK(IsPointerAt(fX, fY));
}

void TestSnap() {
    Begin("no items: the D-pad steps");
    Menu(Pressed(kCmdMenuRight));
    CHECK(IsPointerAt(380, 220));

    // Four items leave one hole of 2x1 pixels, where the grid of nine by nine has no point; the tab under them is the target.
    for (int nHole = 0; nHole < 2; nHole++) {
        Begin("covered by several items: the nearest free pixel", 50, 350);
        const int nY = nHole ? 340 : 361;
        const SnapItem aTab[] = {{{200, 300, 299, 400}, kSnapButton, 0},   {{301, 300, 400, 400}, kSnapButton, 1}, {{299, 300, 301, nY}, kSnapButton, 2},
                                 {{299, nY + 1, 301, 400}, kSnapButton, 3}, {{200, 300, 400, 400}, kSnapTab, 7}};
        Menu(Pressed(kCmdMenuNextTab), View(aTab, 5, 0));
        CHECK(IsPointerAt(299.5f, (float)nY + 0.5f) || IsPointerAt(300.5f, (float)nY + 0.5f));
    }

    Begin("a covered middle: as near as a search of every pixel finds", 50, 350);
    const SnapItem aSteps[] = {{{250, 320, 340, 390}, kSnapButton, 0}, {{230, 340, 360, 360}, kSnapButton, 1}, {{200, 300, 400, 400}, kSnapTab, 7}};
    float fBest = 1e9f, fX, fY;
    for (int i = 0; i < 200 * 100; i++) {
        const float fAtX = 200.5f + (float)(i % 200), fAtY = 300.5f + (float)(i / 200);
        const float fFar = (fAtX - 300) * (fAtX - 300) + (fAtY - 350) * (fAtY - 350);
        if (fFar < fBest && SnapItemAt(aSteps, 3, fAtX, fAtY) == 2) {
            fBest = fFar;
        }
    }
    Menu(Pressed(kCmdMenuNextTab), View(aSteps, 3, 0));
    GetPointer(&fX, &fY);
    CHECK(SnapItemAt(aSteps, 3, fX, fY) == 2 && (fX - 300) * (fX - 300) + (fY - 350) * (fY - 350) == fBest);

    Begin("all covered: the middle", 50, 350);
    const SnapItem aHidden[] = {{{200, 300, 300, 400}, kSnapButton, 0}, {{300, 300, 400, 400}, kSnapButton, 1}, {{200, 300, 400, 400}, kSnapTab, 0}};
    Menu(Pressed(kCmdMenuNextTab), View(aHidden, 3, 0));
    CHECK(IsPointerAt(300, 350));

    Begin("into an item inside another, and out", 500, 300);
    const SnapItem aNested[] = {{{600, 280, 640, 320}, kSnapButton, 0}, {{100, 100, 700, 500}, kSnapButton, 1}};
    Menu(Pressed(kCmdMenuRight), View(aNested, 2));
    CHECK(IsPointerAt(620, 300));
    Menu(Pressed(kCmdMenuLeft), View(aNested, 2));
    CHECK(IsPointerAt(400, 300));
}

void TestLateWarps() {
    NoteDeviceUse(kDevicePad);
    Intent t;
    ReadIntent(kContextMenu, NowMs(), &t);
    Begin("a late warp after a change of context", 100, 100);
    SetPointer(200, 200);
    PutCursor(100, 100);
    CHECK(IsPointerAt(200, 200));
    ReadIntent(kContextGame, NowMs(), &t);
    CHECK(IsPointerAt(200, 200));

    Begin("a cursor where a warp was, after a change of device", 100, 100);
    SetPointer(200, 200);
    PutCursor(100, 100);
    NoteDeviceUse(kDeviceMouse);
    ReadIntent(kContextGame, NowMs(), &t);
    CHECK(IsPointerAt(100.5f, 100.5f));
}

int RunPointerTests() {
    char szInstall[] = "/tmp/d2_user_pad_test.XXXXXX";
    if (!mkdtemp(szInstall)) {
        printf("FAIL mkdtemp\n");
        return 1;
    }
    setenv("D2_INSTALL_DIR", szInstall, 1);
    Win32Posix_SetWindowCreateFlags(0);
    WNDCLASSA tClass;
    memset(&tClass, 0, sizeof(tClass));
    tClass.lpfnWndProc = PanelProc;
    tClass.lpszClassName = "Diablo II";
    RegisterClassA(&tClass);
    HWND hWnd = CreateWindowExA(0, "Diablo II", "Diablo II", 0x80000000, 0, 0, kWidth, kHeight, nullptr, nullptr, nullptr, nullptr);
    CHECK(hWnd != nullptr);
    if (hWnd) {
        ShowWindow(hWnd, 1);
        SetFocus(hWnd);
        Drain();
        int nWidth, nHeight;
        CHECK(GetGameSize(&nWidth, &nHeight) && nWidth == kWidth && nHeight == kHeight);
        TestPlainClick();
        for (int i = 0; i < 8; i++) {
            TestCancel(i & 1 ? 450.0f : 350.0f, (i & 2) != 0, (i & 4) != 0);
        }
        TestCancelKeepsHalf();
        TestTakenAway();
        TestOtherButtonsWhileHeld();
        TestKeys();
        TestPointer();
        TestSnap();
        TestLateWarps();
    }
    char szIni[sizeof(szInstall) + 32];
    snprintf(szIni, sizeof(szIni), "%s/Win32Posix.ini", szInstall);
    remove(szIni);
    remove(szInstall);
    printf("UserPadTest.cpp: %d checks, %d failures\n", s_nChecks, s_nFailures);
    fflush(stdout);
    return s_nFailures != 0;
}

// In a process of its own: each file tests the layer's state from its start.
bool RunInChild(int (*pfnTests)(), const char* szFile) {
    fflush(stdout);
    const int nChild = fork();
    if (nChild == 0) {
        _exit(pfnTests());
    }
    int nStatus = -1;
    const bool bPassed = nChild > 0 && waitpid(nChild, &nStatus, 0) == nChild && nStatus == 0;
    if (!bPassed) {
        printf("FAIL %s: status 0x%x\n", szFile, nStatus);
    }
    return bPassed;
}

}  // namespace

int main(int argc, char** argv) {
    if (argc > 1 && strcmp(argv[1], "--live") == 0) {
        return UserTestMain(argc, argv);
    }
    const bool bPointer = RunInChild(RunPointerTests, "UserPadTest.cpp");
    const bool bForms = RunInChild(RunFormsTests, "PadFormsTest.cpp");
    const int nResult = UserTestMain(argc, argv);
    return nResult ? nResult : !(bPointer && bForms);
}

#endif  // !defined(_WIN32) && D2_BACKEND_POSIX
