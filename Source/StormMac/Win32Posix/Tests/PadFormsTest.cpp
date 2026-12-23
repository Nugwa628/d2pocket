// PadForms.cpp on form lists made here: a virtual gamepad and SDL mouse events go in, and the real D2WinButton.cpp says what was
// pressed. Win32Posix is real; the rest of the game is the stand-ins below. Part of d2_user_test: UserPadTest.cpp's main runs it in a
// process of its own.
#if !defined(_WIN32) && D2_BACKEND_POSIX

#include <SDL3/SDL.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "Source/D2CMP/D2CMP.h"
#include "Source/D2Client/D2ControlStrc.h"
#include "Source/D2Client/D2GfxDataStrc.h"
#include "Source/D2Lang/D2Lang.h"
#include "Source/D2Launch/Src/MainMenus.h"
#include "Source/D2Multi/Src/ChatDlg.h"
#include "Source/D2Sound/D2Sound.h"
#include "Source/D2Win/D2Win.globals.h"
#include "Source/D2Win/D2WinAnimImage.h"
#include "Source/D2Win/D2WinImageEx.h"
#include "Source/D2Win/D2WinPopup.h"
#include "Source/D2Win/D2WinScrollbar.h"
#include "Source/D2Win/PadForms.h"
#include "Source/D2Win/Src/D2WinButton.h"
#include "Source/D2Win/Src/D2WinFont.h"
#include "Source/D2Win/Src/D2WinImage.h"
#include "Source/D2Win/Src/D2WinMain.h"
#include "Source/D2Win/Src/D2WinPopup.h"
#include "Source/D2Win/Src/D2WinTextBox.h"
#include "Source/D2gfx/D2gfx.public.h"
#include "Source/Fog/Fog.h"
#include "Source/StormMac/Win32Posix/Win32PosixMac.h"
#include "Source/StormMac/Win32Posix/Win32PosixPad.h"

extern "C" char* mkdtemp(char* szTemplate);  // <unistd.h> does not mix with the Win32 surface

namespace Pad = Win32Posix::Pad;
namespace WinMain_ = D2Win::Src::D2WinMain;

// The pad's times come from SDL_GetTicks. This program's own one stands still once the forms tests start, so only Wait moves it.
static bool s_bSimClock;
static Uint64 s_nSimMs;
extern "C" Uint64 SDLCALL SDL_GetTicks(void) {
    return s_bSimClock ? s_nSimMs : SDL_GetTicksNS() / SDL_NS_PER_MS;
}

constexpr int kWidth = 800, kHeight = 600;
static uint16_t s_wszExit[] = {'E', 'X', 'I', 'T', ' ', 'D', '2', 0};
static uint16_t s_wszCancel[] = {'C', 'A', 'N', 'C', 'E', 'L', 0};
static uint16_t s_wszNo[] = {'N', 'O', 0};
static uint16_t s_wszOther[] = {'E', 'X', 'I', 'T', 0};
static uint16_t s_wszSingle[] = {'S', 'I', 'N', 'G', 'L', 'E', 0};
static uint16_t s_wszCreate[] = {'C', 'R', 'E', 'A', 'T', 'E', 0};

// ---- stand-ins for the game ----

namespace Fog::BitBuffer {
uint32_t gadwBitMasks[32] = {1, 2, 4, 8};
uint32_t gadwInvBitMasks[32] = {~1u, ~2u, ~4u, ~8u};
}  // namespace Fog::BitBuffer

namespace Fog::Src::ErrorManager {
void* __stdcall GetInstructionPointer() { return nullptr; }
void UnrecoverableInternalErrorHalt(char*, void*, int32_t nLine) { printf("FAIL PadForms: the game halts, line 0x%x\n", nLine); }
}  // namespace Fog::Src::ErrorManager

namespace Fog::Memory {
void* __fastcall AllocClientMemory(size_t nSize, char*, int32_t, int32_t) { return malloc(nSize); }
}  // namespace Fog::Memory

namespace D2Lang::StrTable::strtable {
uint16_t* __fastcall GetLocaleString(uint16_t nString) {
    return nString == 0x13F5   ? s_wszExit
           : nString == 0x13EF ? s_wszCancel
           : nString == 0x142F ? s_wszNo
           : nString == 0x13F2 ? s_wszSingle
           : nString == 0x2A50 ? s_wszCreate
                               : s_wszOther;
}
}  // namespace D2Lang::StrTable::strtable

namespace D2Lang::Unicode::UNISYS {
uint16_t* __fastcall strcpy(uint16_t* wszTo, uint16_t* wszFrom) {
    for (int i = 0; (wszTo[i] = wszFrom[i]) != 0; i++) {
    }
    return wszTo;
}
}  // namespace D2Lang::Unicode::UNISYS

namespace D2Sound::Src::D2SoundFast {
void __fastcall PlaySoundEffect(uint8_t*) {}
}  // namespace D2Sound::Src::D2SoundFast

extern "C" DC6Block* __stdcall GetDC6BlockFromGfxData(D2GfxDataStrc*) { return nullptr; }
extern "C" int32_t __stdcall GetDC6Width(DC6Block*) { return 0; }
extern "C" int32_t __stdcall GetDC6Height(DC6Block*) { return 0; }
namespace D2CMP::SRC::CelCmp {
int32_t __stdcall GetDC6OffsetX(DC6Block*) { return 0; }
int32_t __stdcall GetDC6OffsetY(DC6Block*) { return 0; }
}  // namespace D2CMP::SRC::CelCmp

namespace D2gfx::D2GFX {
int32_t __stdcall GetScreenSize(int* pWidth, int* pHeight) {
    *pWidth = kWidth;
    *pHeight = kHeight;
    return 1;
}
BOOL __stdcall DrawImage(D2GfxDataStrc*, int32_t, int32_t, int32_t, DRAWMODE, D2GamePalShiftGreenBloodStrc*) { return 1; }
}  // namespace D2gfx::D2GFX

namespace D2Win {
BOOL __stdcall Push(D2ControlMsg*) { return 0; }
}  // namespace D2Win

namespace D2Win::Src::D2WinFont {
int32_t __fastcall SetAndReturnLastFont(int32_t) { return 0; }
uint32_t __stdcall GetCurrentFontHeight() { return 10; }
int32_t __fastcall DrawText0(uint16_t*) { return 0; }
void __fastcall DrawTextWithOptionalBackground(uint16_t*, int32_t, int32_t, GLOBALPALLETE, int32_t, DRAWMODE) {}
}  // namespace D2Win::Src::D2WinFont

namespace D2Win::Src::D2WinImage {
BOOL __stdcall Push(D2ControlMsg*) { return 0; }
}  // namespace D2Win::Src::D2WinImage

namespace D2Win::Src::D2WinTextBox {
int32_t __fastcall GetVisibleLineCount(::D2WinTextBox*) { return 0; }
}  // namespace D2Win::Src::D2WinTextBox

namespace D2Win::Src::D2WinButton {
int gnFormControlCount;
}  // namespace D2Win::Src::D2WinButton

namespace D2Win::Src::D2WinMain {
POINT gptMouse;
D2ControlStrc* pFormsList;
D2ControlStrc* pFormImage;
D2ControlStrc* gpEscapeButton;
::D2WinEditBox* pFormTextAndEditBox;

D2ControlStrc* __stdcall GetFormImage() { return pFormImage; }
BOOL __stdcall FormsFreeControl(D2ControlStrc*) { return 1; }
BOOL __stdcall FormsAddControlToGlobalList(D2ControlStrc* pControl) {
    D2ControlStrc** ppTail = &pFormsList;
    while (*ppTail) {
        ppTail = &(*ppTail)->pNext;
    }
    *ppTail = pControl;
    return 1;
}
}  // namespace D2Win::Src::D2WinMain

namespace D2Win::Src::D2WinPopup {
BOOL __stdcall IsActiveAndVisible() {
    for (D2ControlStrc* p = D2WinMain::pFormsList; p; p = p->pNext) {
        if (p->neD2FormType == FORM_Popup) {
            return 1;
        }
    }
    return 0;
}
}  // namespace D2Win::Src::D2WinPopup

// ---- checks ----

static int s_nChecks, s_nFailures;

static void CheckAt(bool bOk, int nLine, const char* szWhat) {
    s_nChecks++;
    if (!bOk) {
        s_nFailures++;
        printf("FAIL PadFormsTest.cpp:%d: %s\n", nLine, szWhat);
    }
}
#define CHECK(bCondition, szWhat) CheckAt((bCondition), __LINE__, szWhat)

// ---- the window procedure: D2WinMain.cpp's handlers of the mouse and of WM_KEYDOWN ----

static HWND s_hWnd;
static int s_nEscapes, s_nEnters, s_nArrows, s_nDowns;
static WPARAM s_nLastUp;
static POINT s_ptLastUp;

static BOOL SendToControl(D2ControlStrc* pControl, BOOL(__stdcall* pfn)(D2ControlMsg*), UINT uMsg, WPARAM wParam) {
    D2ControlMsg tMsg;
    memset(&tMsg, 0, sizeof(tMsg));
    tMsg.pControl = pControl;
    tMsg.uMsg = (int)uMsg;
    tMsg.wParam = wParam;
    D2Win::Src::D2WinButton::gnFormControlCount++;
    const BOOL bResult = pfn(&tMsg);
    D2Win::Src::D2WinButton::gnFormControlCount--;
    return bResult;
}

static D2ControlStrc* ActiveList() {
    return WinMain_::pFormImage ? WinMain_::pFormImage : WinMain_::pFormsList;
}

static void OnKeyDown(WPARAM nKey) {
    s_nEscapes += nKey == 0x1B;
    s_nEnters += nKey == 0x0D;
    s_nArrows += nKey >= 0x25 && nKey <= 0x28;
    for (D2ControlStrc *p = ActiveList(), *pNext; p; p = pNext) {
        pNext = p->pNext;
        if (nKey == 0x1B && p == WinMain_::gpEscapeButton) {
            D2ControlMsg tMsg = {};
            tMsg.pControl = p;
            D2Win::Src::D2WinButton::InvokeClickCallback(&tMsg);
            return;
        }
        if (p->fpKey) {
            SendToControl(p, p->fpKey, 0x100, nKey);
        }
    }
}

static void OnButtonDown(UINT uMsg, WPARAM wParam) {
    s_nDowns++;
    const POINT pt = WinMain_::gptMouse;
    for (D2ControlStrc* p = ActiveList(); p; p = p->pNext) {
        const bool bHit = pt.x >= p->dwPosX && pt.y >= p->dwPosY - p->dwSizeY && pt.x < p->dwPosX + p->dwSizeX && pt.y < p->dwPosY;
        if (bHit && p->fpPush && SendToControl(p, p->fpPush, uMsg, wParam)) {
            return;
        }
    }
}

static LRESULT FormsWndProc(HWND hWnd, UINT uMsg, WPARAM wParam, LPARAM lParam) {
    const POINT pt = {(LONG)(uint16_t)lParam, (LONG)(uint16_t)(lParam >> 16)};
    switch (uMsg) {
    case 0x200:
        WinMain_::gptMouse = pt;
        return 0;
    case 0x201:
    case 0x204:
        WinMain_::gptMouse = pt;
        OnButtonDown(uMsg, wParam);
        return 0;
    case 0x202:
    case 0x205:
        WinMain_::gptMouse = pt;
        s_nLastUp = wParam;
        s_ptLastUp = pt;
        D2Win::PadForms::OnMouseUp((uint32_t)wParam);
        for (D2ControlStrc *p = ActiveList(), *pNext; p; p = pNext) {
            pNext = p->pNext;
            if (p->fpMouse) {
                SendToControl(p, p->fpMouse, uMsg, wParam);
            }
        }
        return 0;
    case 0x100:
        OnKeyDown(wParam);
        return 0;
    default:
        return DefWindowProcA(hWnd, uMsg, wParam, lParam);
    }
}

static void Drain() {
    MSG tMsg;
    while (PeekMessageA(&tMsg, nullptr, 0, 0, PM_REMOVE)) {
        if (tMsg.message == 0x000F) {
            ValidateRect(tMsg.hwnd, nullptr);
            continue;
        }
        DispatchMessageA(&tMsg);
    }
}

// One idle turn of MessagePump, without the drawing.
static void Turn() {
    Drain();
    D2Win::PadForms::Frame();
    Drain();
}

static void DrawForms() {
    for (D2ControlStrc* p = WinMain_::pFormsList; p; p = p->pNext) {
        if (p->fpDraw) {
            p->fpDraw(p);
        }
    }
}

static void Wait(int nMs) {
    s_nSimMs += (Uint64)nMs;
    Turn();
}

// ---- the devices ----

static SDL_Joystick* s_pPad;

static void Set(SDL_GamepadButton eButton, bool bDown) {
    SDL_SetJoystickVirtualButton(s_pPad, eButton, bDown);
    SDL_UpdateJoysticks();
}

static void Tap(SDL_GamepadButton eButton) {
    Set(eButton, true);
    Turn();
    Set(eButton, false);
    Turn();
    Turn();
}

static void Tilt(float fX, SDL_GamepadAxis eAxis = SDL_GAMEPAD_AXIS_LEFTX) {
    SDL_SetJoystickVirtualAxis(s_pPad, eAxis, (Sint16)(fX * SDL_JOYSTICK_AXIS_MAX));
    SDL_UpdateJoysticks();
    Turn();
}

// The player moves the pointer: clicks count at once on a new screen that is no box.
static void Nudge() {
    Tilt(1);
    Tilt(0);
}

static void PushMouse(SDL_EventType eType, float fX, float fY) {
    SDL_Event e;
    SDL_zero(e);
    e.type = eType;
    if (eType == SDL_EVENT_MOUSE_MOTION) {
        e.motion.windowID = SDL_GetWindowID(Win32Posix_GetSdlWindow(s_hWnd));
        e.motion.x = fX;
        e.motion.y = fY;
    } else {
        e.button.windowID = SDL_GetWindowID(Win32Posix_GetSdlWindow(s_hWnd));
        e.button.button = SDL_BUTTON_LEFT;
        e.button.down = eType == SDL_EVENT_MOUSE_BUTTON_DOWN;
        e.button.clicks = 1;
        e.button.x = fX;
        e.button.y = fY;
    }
    SDL_PushEvent(&e);
    Turn();
}

static void PointAt(int nX, int nY) {
    Pad::SetPointer((float)nX, (float)nY);
    Drain();
}

static bool PointerIsAt(int nX, int nY) {
    float fX, fY;
    Pad::GetPointer(&fX, &fY);
    return (int)fX == nX && (int)fY == nY;
}

// ---- the screens ----

// A button and how often it was pressed.
struct Button {
    ::D2WinButton* p;
    int nPressed;
};

enum Name { kPlay, kExit, kDelete, kYes, kNo, kOk, kOther, kNames };
static Button s_aButtons[kNames];
static void (*s_pfnOnDelete)();
static void (*s_pfnOnNo)();

static int Pressed(Name eName) {
    return s_aButtons[eName].nPressed;
}

static BOOL __stdcall OnPressAny(D2ControlMsg* pMsg) {
    for (int i = 0; i < kNames; i++) {
        if ((D2ControlStrc*)s_aButtons[i].p == pMsg->pControl) {
            s_aButtons[i].nPressed++;
            if (i == kDelete && s_pfnOnDelete) {
                s_pfnOnDelete();
            } else if (i == kNo && s_pfnOnNo) {
                s_pfnOnNo();
            }
            break;
        }
    }
    return 1;
}

static BOOL __stdcall OnPressElse(D2ControlMsg* pMsg) {
    return OnPressAny(pMsg);
}

static ::D2WinButton* Add(Name eName, int nX, int nY, int nVk = 0, int nFlags = 0, int nString = 0) {
    s_aButtons[eName] = {D2Win::Src::D2WinButton::D2WinButton(nX, nY, 100, 30, nullptr, OnPressAny, nVk, 0, nFlags, nString, nullptr), 0};
    return s_aButtons[eName].p;
}

// The controls stay allocated: a press may be running in one of them.
static void ClearForms() {
    WinMain_::pFormsList = nullptr;
    WinMain_::pFormImage = nullptr;
    WinMain_::gpEscapeButton = nullptr;
    s_pfnOnDelete = nullptr;
    s_pfnOnNo = nullptr;
    memset(s_aButtons, 0, sizeof(s_aButtons));
    s_nEscapes = s_nEnters = s_nArrows = s_nDowns = 0;
}

static D2ControlStrc* AddBoxImage() {
    static ::D2WinImage s_aImages[64];
    static int s_nImages;
    ::D2WinImage* pImage = &s_aImages[s_nImages++ % 64];
    memset(pImage, 0, sizeof(*pImage));
    pImage->sControl.neD2FormType = FORM_Image;
    pImage->sControl.dwState = 5;
    pImage->sControl.dwPosX = 270;
    pImage->sControl.dwPosY = 350;
    pImage->sControl.dwSizeX = 260;
    pImage->sControl.dwSizeY = 170;
    pImage->sControl.fpPush = D2Win::Src::D2WinImage::Push;
    WinMain_::FormsAddControlToGlobalList(&pImage->sControl);
    return &pImage->sControl;
}

static void CloseBox() {
    D2ControlStrc** pp = &WinMain_::pFormsList;
    while (*pp && *pp != WinMain_::pFormImage) {
        pp = &(*pp)->pNext;
    }
    *pp = nullptr;
    WinMain_::pFormImage = nullptr;
}

// The delete box: No on Escape and Yes act on the press (flag 2), as in the game.
static void OpenYesNo() {
    WinMain_::pFormImage = AddBoxImage();
    Add(kNo, 280, 337, 0x1B, 2);
    Add(kYes, 420, 337, 0, 2);
}

// The pad on a fresh screen with Delete, kOther behind the box's No, and Exit; nothing held back.
static void ListScreen() {
    ClearForms();
    Add(kDelete, 430, 528);
    Add(kOther, 280, 337);
    Add(kExit, 33, 572, 0x1B);
    s_pfnOnDelete = OpenYesNo;
    s_pfnOnNo = CloseBox;
    Turn();
    Nudge();
    PointAt(480, 513);
}

static void OpenByPad() {
    ListScreen();
    Tap(SDL_GAMEPAD_BUTTON_SOUTH);
    CHECK(Pressed(kDelete) == 1 && WinMain_::pFormImage, "A on Delete opens the box");
}

// ---- the tests ----

static void TestBox() {
    OpenByPad();
    CHECK(PointerIsAt(330, 322), "the pointer goes to the button on Escape");
    Wait(520);
    Tap(SDL_GAMEPAD_BUTTON_DPAD_UP);
    Tap(SDL_GAMEPAD_BUTTON_SOUTH);
    CHECK(!Pressed(kYes) && Pressed(kNo) == 1, "Up, then A: No");

    OpenByPad();
    Tap(SDL_GAMEPAD_BUTTON_SOUTH);
    CHECK(!Pressed(kNo) && !Pressed(kYes), "our own placing of the pointer lets no A through");
    Wait(520);
    Tap(SDL_GAMEPAD_BUTTON_SOUTH);
    CHECK(Pressed(kNo) == 1, "time does");

    // Without an Escape button on the screen the pointer stays.
    ListScreen();
    s_pfnOnDelete = [] {
        WinMain_::pFormImage = AddBoxImage();
        Add(kYes, 420, 337);
        Add(kNo, 280, 337);
    };
    Tap(SDL_GAMEPAD_BUTTON_SOUTH);
    CHECK(WinMain_::pFormImage && PointerIsAt(480, 513), "a box without one leaves the pointer");
    ListScreen();
    s_pfnOnDelete = [] {
        WinMain_::pFormImage = AddBoxImage();
        Add(kYes, 420, 337);
        Add(kNo, 900, 900, 0x1B);
    };
    Tap(SDL_GAMEPAD_BUTTON_SOUTH);
    CHECK(WinMain_::pFormImage && PointerIsAt(480, 513), "nor does one off the screen move it");
    Tap(SDL_GAMEPAD_BUTTON_EAST);
    CHECK(Pressed(kNo) == 1 && !Pressed(kYes), "B still reaches it");
}

// The half second to the millisecond, which also shows that the clock here is the one the pad reads.
static void TestNewScreenTime() {
    OpenByPad();
    Wait(499);
    Tap(SDL_GAMEPAD_BUTTON_SOUTH);
    CHECK(!Pressed(kNo), "499 ms after a box opens A does nothing");
    Wait(1);
    Tap(SDL_GAMEPAD_BUTTON_SOUTH);
    CHECK(Pressed(kNo) == 1, "at 500 ms it acts");
}

static void TestSecondPress(SDL_GamepadButton eButton) {
    OpenByPad();
    Wait(520);
    PointAt(330, 322);
    Tap(SDL_GAMEPAD_BUTTON_SOUTH);
    CHECK(Pressed(kNo) == 1 && !WinMain_::pFormImage, "No closes the box");
    Tap(eButton);
    CHECK(!Pressed(kOther), "a second press at once does not reach the button behind it");
    Wait(520);
    Tap(eButton);
    CHECK(Pressed(kOther) == 1, "one after the time does");

    OpenByPad();
    Wait(520);
    PointAt(330, 322);
    Tap(SDL_GAMEPAD_BUTTON_SOUTH);
    Tilt(0.5f);
    Tilt(0);
    Tap(eButton);
    CHECK(Pressed(kOther) == 1, "one after a move of the stick does");

    OpenByPad();
    Wait(520);
    PointAt(330, 322);
    Tap(SDL_GAMEPAD_BUTTON_SOUTH);
    Tap(SDL_GAMEPAD_BUTTON_DPAD_DOWN);
    PointAt(330, 322);
    Tap(eButton);
    CHECK(Pressed(kOther) == 1, "and one after the D-pad");

    // A stick still tilted from before the change says nothing about the new screen.
    OpenByPad();
    Wait(520);
    PointAt(330, 322);
    Tilt(0.45f);
    Tap(SDL_GAMEPAD_BUTTON_SOUTH);
    CHECK(Pressed(kNo) == 1, "No, with the stick tilted");
    Tap(eButton);
    CHECK(!Pressed(kOther), "a stick held through the change is no move");
    Tilt(0);
    Tilt(0.45f);
    Tilt(0);
    Tap(eButton);
    CHECK(Pressed(kOther) == 1, "a new push is");

    // Held through the change, past the time, and let go.
    OpenByPad();
    Wait(520);
    PointAt(330, 322);
    Set(SDL_GAMEPAD_BUTTON_SOUTH, true);
    Turn();
    CHECK(Pressed(kNo) == 1, "No on the press");
    Wait(300);
    Wait(300);
    DrawForms();
    Set(SDL_GAMEPAD_BUTTON_SOUTH, false);
    Turn();
    CHECK(!Pressed(kOther) && Pressed(kNo) == 1 && Pressed(kDelete) == 1, "A held through the change does nothing");
}

// A new screen in the old one's memory, told by one property at a time.
static void TestSameMemory() {
    static void (*const s_apfnChange[])(D2ControlStrc*) = {
        [](D2ControlStrc* p) { p->dwPosX -= 5; },
        [](D2ControlStrc* p) { p->dwSizeX += 5; },
        [](D2ControlStrc* p) { p->fpOnPress = OnPressElse; },
    };
    for (auto pfnChange : s_apfnChange) {
        ListScreen();
        PointAt(330, 322);
        pfnChange((D2ControlStrc*)s_aButtons[kOther].p);
        Turn();
        Tap(SDL_GAMEPAD_BUTTON_SOUTH);
        CHECK(!Pressed(kOther), "a changed control at the same address is a new screen");
        Wait(520);
        Tap(SDL_GAMEPAD_BUTTON_SOUTH);
        CHECK(Pressed(kOther) == 1, "which takes A after the time");
    }
    ListScreen();
    PointAt(330, 322);
    ((D2ControlStrc*)s_aButtons[kDelete].p)->dwState = 1;
    Turn();
    Tap(SDL_GAMEPAD_BUTTON_SOUTH);
    CHECK(Pressed(kOther) == 1, "a button that greys out is the same screen");
}

static void TestPopup() {
    static ::D2WinPopup s_tPopup;
    ListScreen();
    PointAt(330, 322);
    memset(&s_tPopup, 0, sizeof(s_tPopup));
    s_tPopup.sControl.neD2FormType = FORM_Popup;
    s_tPopup.sControl.dwState = 5;
    WinMain_::FormsAddControlToGlobalList(&s_tPopup.sControl);
    Turn();
    Tap(SDL_GAMEPAD_BUTTON_SOUTH);
    CHECK(!s_nDowns, "a popup opens: no click");
    Wait(520);
    Tap(SDL_GAMEPAD_BUTTON_SOUTH);
    CHECK(s_nDowns == 1, "after the time there is one");
    for (D2ControlStrc* p = WinMain_::pFormsList; p; p = p->pNext) {
        p->pNext = p->pNext == &s_tPopup.sControl ? nullptr : p->pNext;
    }
    Turn();
    Tap(SDL_GAMEPAD_BUTTON_SOUTH);
    CHECK(s_nDowns == 1, "it closes: no click");
}

static BOOL __stdcall OnKeyNothing(D2ControlMsg*) {
    return 0;
}

// The character list's first slot, with its selection frame on it.
static ::D2WinImage s_tFrame;

static void AddSlot() {
    static ::D2WinTextBox s_tSlot;
    memset(&s_tSlot, 0, sizeof(s_tSlot));
    s_tSlot.sControl.neD2FormType = FORM_TextBox;
    s_tSlot.sControl.dwState = 5;
    s_tSlot.sControl.dwPosX = 37;
    s_tSlot.sControl.dwPosY = 178;
    s_tSlot.sControl.dwSizeX = 200;
    s_tSlot.sControl.dwSizeY = 92;
    s_tSlot.sControl.fpPush = OnKeyNothing;
    s_tSlot.sControl.fpOnPress = OnPressAny;
    s_tSlot.sListState.nLineCount = 1;
    static uint16_t s_wszName[] = {'P', 'a', 'd', 0};
    static D2WinTextBoxLineStrc s_tLine;
    s_tLine.apwszCells[0] = s_wszName;
    s_tSlot.sListState.pLineHead = &s_tLine;
    memset(&s_tFrame, 0, sizeof(s_tFrame));
    s_tFrame.sControl = s_tSlot.sControl;
    s_tFrame.sControl.neD2FormType = FORM_Image;
    s_tFrame.sControl.dwSizeX = 272;
    s_tFrame.sControl.fpPush = D2Win::Src::D2WinImage::Push;
    s_tFrame.sControl.fpKey = OnKeyNothing;
    s_tFrame.sControl.fpOnPress = nullptr;
    WinMain_::FormsAddControlToGlobalList(&s_tSlot.sControl);
    WinMain_::FormsAddControlToGlobalList(&s_tFrame.sControl);
}

static void TestArrow() {
    ListScreen();
    AddSlot();
    Turn();
    Nudge();
    PointAt(137, 132);
    Tap(SDL_GAMEPAD_BUTTON_SOUTH);
    CHECK(s_nEnters == 1 && !s_nDowns, "A on the selected character is Enter");
    Set(SDL_GAMEPAD_BUTTON_DPAD_RIGHT, true);
    Tap(SDL_GAMEPAD_BUTTON_SOUTH);
    CHECK(s_nArrows == 1 && s_nEnters == 1 && !s_nDowns, "an arrow and A in one step: the arrow alone");
    Set(SDL_GAMEPAD_BUTTON_DPAD_RIGHT, false);
    Turn();
    // The frame's move with the selection is not a new screen.
    PointAt(137, 132);
    s_tFrame.sControl.dwPosY += 93;
    Turn();
    Tap(SDL_GAMEPAD_BUTTON_SOUTH);
    CHECK(s_nDowns == 1, "the selection moved: A still acts");
}

static void TestBack() {
    static const SDL_GamepadButton kBacks[] = {SDL_GAMEPAD_BUTTON_EAST, SDL_GAMEPAD_BUTTON_START};
    for (SDL_GamepadButton eBack : kBacks) {
        ClearForms();
        Add(kPlay, 264, 324);
        Add(kExit, 264, 568, 0x1B, 0, 0x13F5);
        PointAt(300, 300);
        Turn();
        Tap(eBack);
        CHECK(!Pressed(kExit) && !s_nEscapes, "on the main menu it does nothing");

        ListScreen();
        ((::D2WinButton*)s_aButtons[kExit].p)->wszLabel[0] = 0;
        Tap(eBack);
        CHECK(Pressed(kExit) == 1 && s_nEscapes == 1, "on another screen it is Escape");

        ClearForms();
        Add(kExit, 264, 568, 0x1B, 0, 0x13F5);
        WinMain_::pFormImage = AddBoxImage();
        Add(kOk, 351, 337, 0x0D, 2);
        Turn();
        Tap(eBack);
        CHECK(Pressed(kOk) == 1 && !Pressed(kExit), "a box's only button is pressed");

        ClearForms();
        WinMain_::pFormImage = AddBoxImage();
        Add(kOk, 351, 337);
        Turn();
        Tap(eBack);
        CHECK(Pressed(kOk) == 1, "also one that acts on the release");

        OpenByPad();
        Tap(eBack);
        CHECK(Pressed(kNo) == 1 && !Pressed(kYes) && s_nEscapes == 1, "Yes and No: No, by its key");

        ClearForms();
        WinMain_::pFormImage = AddBoxImage();
        Add(kYes, 420, 337);
        Add(kNo, 280, 337);
        Turn();
        Tap(eBack);
        CHECK(!Pressed(kNo) && !Pressed(kYes), "two buttons without an Escape: neither");

        ClearForms();
        WinMain_::pFormImage = AddBoxImage();
        WinMain_::gpEscapeButton = (D2ControlStrc*)Add(kNo, 280, 337);
        Turn();
        Tap(eBack);
        CHECK(Pressed(kNo) == 1 && s_nEscapes == 1, "the box's own Escape button is pressed once");
    }
}

// Android's Back, by its key code; the scancode is Escape's, as only Android maps Back's own. How many Escape presses reach the forms.
static int PressAndroidBack() {
    const int nBefore = s_nEscapes;
    for (int i = 0; i < 2; i++) {
        const bool bDown = i == 0;
        SDL_Event e;
        SDL_zero(e);
        e.type = bDown ? SDL_EVENT_KEY_DOWN : SDL_EVENT_KEY_UP;
        e.key.windowID = SDL_GetWindowID(Win32Posix_GetSdlWindow(s_hWnd));
        e.key.scancode = SDL_SCANCODE_ESCAPE;
        e.key.key = SDLK_AC_BACK;
        e.key.down = bDown;
        SDL_PushEvent(&e);
        Turn();
    }
    return s_nEscapes - nBefore;
}

static void MainMenu() {
    ClearForms();
    Add(kPlay, 264, 324);
    Add(kExit, 264, 568, 0x1B, 0, 0x13F5);
    Turn();
}

// What the front end says of Android's Back, seen by whether Back still arrives as Escape.
static void TestAndroidBack() {
    MainMenu();
    CHECK(!PressAndroidBack() && !Pressed(kExit), "on the main menu Back does not arrive");
    CHECK(!PressAndroidBack() && !Pressed(kExit), "nor a second time");

    WinMain_::pFormImage = AddBoxImage();
    Add(kOk, 351, 337, 0x0D, 2);
    Turn();
    CHECK(PressAndroidBack() == 1, "with a box over the main menu it does");

    MainMenu();
    ListScreen();
    CHECK(PressAndroidBack() == 1, "and on the character list");

    MainMenu();
    Pad::OpenRemapScreen();
    Turn();
    Pad::CloseRemapScreen();
    CHECK(PressAndroidBack() == 1, "the frames of the remapping screen say it does not quit");
}

// The hints of the screen: Select, Back where B does something, in a row below every control.
static void CheckHints(bool bBack, const char* szScreen) {
    Pad::Hint aHints[D2Win::PadForms::kMaxHints];
    const int nHints = D2Win::PadForms::ListHints(aHints);
    bool bGood = nHints == (bBack ? 2 : 1) && aHints[0].eCommand == Pad::kCmdMenuSelect && !strcmp(aHints[0].szText, "Select");
    if (bGood && bBack) {
        bGood = aHints[1].eCommand == Pad::kCmdMenuBack && !strcmp(aHints[1].szText, "Back") && aHints[1].nX > aHints[0].nX;
    }
    for (int i = 0; bGood && i < nHints; i++) {
        bGood = aHints[i].nY + 11 == kHeight && aHints[i].nX > 0 && aHints[i].nX < kWidth;
        for (const D2ControlStrc* pControl = WinMain_::pFormsList; pControl; pControl = pControl->pNext) {
            bGood = bGood && pControl->dwPosY <= aHints[i].nY - 11;
        }
    }
    CHECK(bGood, szScreen);
}

static void TestHints() {
    ClearForms();
    CheckHints(false, "no controls, as on the title screen: Select alone");

    MainMenu();
    CheckHints(false, "the main menu, where B does nothing: Select alone");

    ListScreen();
    CheckHints(true, "the character list: Select and Back");

    OpenYesNo();
    CheckHints(true, "a box with a key for No: Back");

    ClearForms();
    WinMain_::pFormImage = AddBoxImage();
    Add(kNo, 280, 337, 0, 0, 0x13EF);
    Add(kYes, 420, 337, 0, 0, 0x13EE);
    CheckHints(true, "a box without a key but with a Cancel: Back");

    ClearForms();
    WinMain_::pFormImage = AddBoxImage();
    Add(kOk, 351, 337);
    CheckHints(true, "a box with one button: Back");

    ClearForms();
    WinMain_::pFormImage = AddBoxImage();
    Add(kNo, 280, 337);
    Add(kYes, 420, 337);
    CheckHints(false, "a box B cannot answer: Select alone");
}

// What a finger's click is held to: one number for as long as a screen is up, another for each screen and box.
static void TestScreenNumber() {
    using D2Win::PadForms::ScreenNumber;
    MainMenu();
    const uint64_t nMain = ScreenNumber();
    ListScreen();
    const uint64_t nList = ScreenNumber();
    CHECK(nList != nMain, "the character list has its own screen number");
    ::D2WinImage* pFrame = (::D2WinImage*)AddBoxImage();
    pFrame->sControl.fpPush = nullptr;
    pFrame->sControl.dwPosX += 100;
    Turn();
    Nudge();
    CHECK(ScreenNumber() == nList, "it stays while the screen does, whatever a plain picture does on it");
    OpenYesNo();
    const uint64_t nDelete = ScreenNumber();
    CHECK(nDelete != nList, "the delete box has another");
    Turn();
    CHECK(ScreenNumber() == nDelete, "which stays while the box is up");
    CloseBox();
    CHECK(ScreenNumber() == nList, "the list's is back once the box is closed");
    WinMain_::pFormImage = AddBoxImage();
    Add(kOk, 351, 337, 0x0D, 2);
    const uint64_t nError = ScreenNumber();
    CHECK(nError != nList && nError != nDelete, "an error box has another");
}

// The hardcore box of the creation screen: Cancel and OK, no keys (UIMenuAreYouSureToCreateHardcoreCharacter); labels and order vary.
static int s_nNoLabel, s_nYesLabel;
static bool s_bYesFirst;

static void OpenKeyless() {
    WinMain_::pFormImage = AddBoxImage();
    for (int i = 0; i < 2; i++) {
        if ((i == 0) == s_bYesFirst) {
            Add(kYes, s_bYesFirst ? 281 : 421, 337, 0, 2, s_nYesLabel);
        } else {
            Add(kNo, s_bYesFirst ? 421 : 281, 337, 0, 2, s_nNoLabel);
        }
    }
}

static void OpenKeylessByPad(int nNoLabel, int nYesLabel, bool bYesFirst) {
    s_nNoLabel = nNoLabel;
    s_nYesLabel = nYesLabel;
    s_bYesFirst = bYesFirst;
    ListScreen();
    s_pfnOnDelete = OpenKeyless;
    Tap(SDL_GAMEPAD_BUTTON_SOUTH);
    CHECK(Pressed(kDelete) == 1 && WinMain_::pFormImage, "A opens the box without keys");
}

static void TestRefusal() {
    static const int kLabels[] = {0x13EF, 0x142F};
    static const bool kOrders[] = {false, true};
    static const SDL_GamepadButton kBacks[] = {SDL_GAMEPAD_BUTTON_EAST, SDL_GAMEPAD_BUTTON_START};
    for (int nLabel : kLabels) {
        for (bool bYesFirst : kOrders) {
            const int nX = bYesFirst ? 471 : 331;
            OpenKeylessByPad(nLabel, 0x13EE, bYesFirst);
            CHECK(PointerIsAt(nX, 322), "the pointer goes to its Cancel or No");
            Wait(520);
            Tap(SDL_GAMEPAD_BUTTON_DPAD_UP);
            Tap(SDL_GAMEPAD_BUTTON_SOUTH);
            CHECK(Pressed(kNo) == 1 && !Pressed(kYes), "Up, then A: refused");
            for (SDL_GamepadButton eBack : kBacks) {
                OpenKeylessByPad(nLabel, 0x13EE, bYesFirst);
                Wait(520);
                Tap(SDL_GAMEPAD_BUTTON_DPAD_RIGHT);
                CHECK(PointerIsAt(471, 322), "Right goes to the right button after the time");
                Tap(SDL_GAMEPAD_BUTTON_DPAD_LEFT);
                Tap(eBack);
                CHECK(Pressed(kNo) == 1 && !Pressed(kYes) && !s_nEscapes, "B and Menu click it, wherever the pointer is");
            }
        }
    }

    OpenKeylessByPad(0x13EF, 0x142F, false);
    CHECK(PointerIsAt(480, 513), "of two such buttons neither gets the pointer");
    Tap(SDL_GAMEPAD_BUTTON_EAST);
    CHECK(!Pressed(kNo) && !Pressed(kYes) && s_nEscapes == 1, "nor B's press");

    ClearForms();
    WinMain_::pFormImage = AddBoxImage();
    Add(kNo, 281, 337, 0, 2, 0x13EF);
    Add(kYes, 421, 337, 0x1B, 2);
    Turn();
    Tap(SDL_GAMEPAD_BUTTON_EAST);
    CHECK(Pressed(kYes) == 1 && !Pressed(kNo) && s_nEscapes == 1, "a button on Escape comes before the label");

    ClearForms();
    Add(kNo, 281, 337, 0, 2, 0x13EF);
    Add(kPlay, 264, 224);
    PointAt(300, 500);
    Turn();
    Tap(SDL_GAMEPAD_BUTTON_EAST);
    CHECK(!Pressed(kNo) && s_nEscapes == 1 && PointerIsAt(300, 500), "outside a box a label means nothing");
}

static void OpenForSlip(void (*pfnOpen)()) {
    s_nNoLabel = 0x13EF;
    s_nYesLabel = 0x13EE;
    s_bYesFirst = false;
    ListScreen();
    s_pfnOnDelete = pfnOpen;
}

// Presses meant for the screen before must not reach a new box's Yes, to the right of its No.
static void TestSlip(void (*pfnOpen)()) {
    const int nNoX = pfnOpen == OpenYesNo ? 330 : 331;
    OpenForSlip(pfnOpen);
    Tap(SDL_GAMEPAD_BUTTON_SOUTH);
    Wait(120);
    Tap(SDL_GAMEPAD_BUTTON_DPAD_RIGHT);
    CHECK(WinMain_::pFormImage && PointerIsAt(nNoX, 322), "A, Right: the pointer stays on No");
    Wait(120);
    Tap(SDL_GAMEPAD_BUTTON_SOUTH);
    CHECK(!Pressed(kYes) && !Pressed(kNo), "A, Right, A: no answer yet");
    Tap(SDL_GAMEPAD_BUTTON_EAST);
    CHECK(!Pressed(kYes) && Pressed(kNo) == 1, "B answers No at once");

    // Held from before the box, or from soon after it opened: long enough for the D-pad to repeat.
    static const bool kBefore[] = {true, false};
    for (bool bBefore : kBefore) {
        OpenForSlip(pfnOpen);
        if (bBefore) {
            Set(SDL_GAMEPAD_BUTTON_DPAD_RIGHT, true);
            Turn();
            PointAt(480, 513);
        }
        Tap(SDL_GAMEPAD_BUTTON_SOUTH);
        CHECK(Pressed(kDelete) == 1 && WinMain_::pFormImage, "the box opens");
        Wait(100);
        Set(SDL_GAMEPAD_BUTTON_DPAD_RIGHT, true);
        for (int i = 0; i < 8; i++) {
            Wait(100);
        }
        CHECK(PointerIsAt(nNoX, 322), "a held Right leaves the pointer on No");
        Tap(SDL_GAMEPAD_BUTTON_SOUTH);
        CHECK(!Pressed(kYes) && Pressed(kNo) == 1, "A after the time: No");
        Set(SDL_GAMEPAD_BUTTON_DPAD_RIGHT, false);
        Turn();
    }

    OpenForSlip(pfnOpen);
    Tap(SDL_GAMEPAD_BUTTON_SOUTH);
    Tap(SDL_GAMEPAD_BUTTON_LEFT_SHOULDER);
    Tap(SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER);
    Tilt(1, SDL_GAMEPAD_AXIS_RIGHTX);
    Wait(50);
    Tilt(0, SDL_GAMEPAD_AXIS_RIGHTX);
    CHECK(PointerIsAt(nNoX, 322), "nor do LB, RB and the right stick move it");
    Tilt(1);
    for (int i = 0; i < 6; i++) {
        Wait(100);
    }
    CHECK(PointerIsAt(nNoX, 322), "nor the left stick, held past the time");
    Tilt(0);
    Tilt(1);
    Wait(50);
    Tilt(0);
    CHECK(!PointerIsAt(nNoX, 322), "a new push of it does");

    OpenForSlip(pfnOpen);
    Tap(SDL_GAMEPAD_BUTTON_SOUTH);
    Wait(1000);
    Tap(SDL_GAMEPAD_BUTTON_DPAD_RIGHT);
    CHECK(PointerIsAt(nNoX + 140, 322), "Right a second later goes to Yes");
    Tap(SDL_GAMEPAD_BUTTON_SOUTH);
    CHECK(Pressed(kYes) == 1 && !Pressed(kNo), "and A presses it");
}

// A worn stick that rests just past its dead zone hardly moves the pointer; it must not take the D-pad with it in a box.
static void TestDrift(void (*pfnOpen)()) {
    const int nNoX = pfnOpen == OpenYesNo ? 330 : 331;
    OpenForSlip(pfnOpen);
    Tilt(0.23f);
    PointAt(480, 513);
    Tap(SDL_GAMEPAD_BUTTON_SOUTH);
    Wait(120);
    Tap(SDL_GAMEPAD_BUTTON_DPAD_RIGHT);
    CHECK(WinMain_::pFormImage && PointerIsAt(nNoX, 322), "with a drifting stick an early Right does nothing");
    Wait(520);
    Tap(SDL_GAMEPAD_BUTTON_DPAD_RIGHT);
    CHECK(PointerIsAt(nNoX + 140, 322), "and one after the time goes to Yes");
    Tap(SDL_GAMEPAD_BUTTON_SOUTH);
    CHECK(Pressed(kYes) == 1 && !Pressed(kNo), "which A presses");
    Tilt(0);
}

// The pointer on kOther, a button that acts on the release.
static void OtherScreen() {
    ListScreen();
    PointAt(330, 322);
    Turn();
}

static void TestRelease(SDL_GamepadButton eButton) {
    OtherScreen();
    Set(eButton, true);
    Turn();
    DrawForms();
    CHECK(!Pressed(kOther), "nothing on the press");
    Set(eButton, false);
    Turn();
    CHECK(Pressed(kOther) == 1, "a press and release on the button press it");
    CHECK(s_nLastUp & Pad::kOwnReleaseFlag, "our release carries the mark");

    OtherScreen();
    Set(eButton, true);
    Turn();
    PointAt(600, 100);
    Set(eButton, false);
    Turn();
    CHECK(!Pressed(kOther), "moved off and let go before a draw: not pressed");

    // The mouse takes over, the pad's button still down.
    OtherScreen();
    Set(eButton, true);
    Turn();
    SDL_DetachVirtualJoystick(SDL_GetJoystickID(s_pPad));
    SDL_CloseJoystick(s_pPad);
    Turn();
    CHECK(Pad::ActiveDevice() == Pad::kDeviceMouse, "the pad is gone, the mouse is the device");
    CHECK((s_nLastUp & Pad::kOwnReleaseFlag) && !PtInRect(&(const RECT&)RECT{280, 307, 380, 337}, s_ptLastUp), "the press is cancelled elsewhere");
    CHECK(!Pressed(kOther) && !s_aButtons[kOther].p->bPressed, "and presses nothing");
}

static void TestMouse() {
    OtherScreen();
    PushMouse(SDL_EVENT_MOUSE_MOTION, 330, 322);
    PushMouse(SDL_EVENT_MOUSE_BUTTON_DOWN, 330, 322);
    PushMouse(SDL_EVENT_MOUSE_MOTION, 600, 100);
    PushMouse(SDL_EVENT_MOUSE_BUTTON_UP, 600, 100);
    CHECK(Pad::ActiveDevice() == Pad::kDeviceMouse && !(s_nLastUp & Pad::kOwnReleaseFlag), "a real mouse");
    CHECK(Pressed(kOther) == 1, "off the button before a draw: 1.14d presses it all the same");

    // Without the pad a box leaves the pointer and a quick second click acts.
    PushMouse(SDL_EVENT_MOUSE_MOTION, 480, 513);
    PushMouse(SDL_EVENT_MOUSE_BUTTON_DOWN, 480, 513);
    PushMouse(SDL_EVENT_MOUSE_BUTTON_UP, 480, 513);
    CHECK(WinMain_::pFormImage && PointerIsAt(480, 513), "a click opens the box and the pointer stays");
    PushMouse(SDL_EVENT_MOUSE_MOTION, 330, 322);
    PushMouse(SDL_EVENT_MOUSE_BUTTON_DOWN, 330, 322);
    PushMouse(SDL_EVENT_MOUSE_BUTTON_UP, 330, 322);
    PushMouse(SDL_EVENT_MOUSE_BUTTON_DOWN, 330, 322);
    PushMouse(SDL_EVENT_MOUSE_BUTTON_UP, 330, 322);
    CHECK(Pressed(kNo) == 1 && Pressed(kOther) == 2, "two quick clicks: No, then what is behind it");
}

// A button left on the screen after its hotkey keeps bPressedInside, so 1.14d presses it again with the next release anywhere.
static void TestAfterHotkey() {
    OtherScreen();
    Add(kOk, 627, 572, 0x0D);
    PostMessageA(s_hWnd, 0x100, 0x0D, 0);
    Turn();
    CHECK(Pressed(kOk) == 1, "the hotkey presses it, wherever the pointer is");
    for (int i = 0; i < 4; i++) {
        DrawForms();
    }
    CHECK(s_aButtons[kOk].p->bPressedInside && !s_aButtons[kOk].p->bPressed, "drawing leaves the flag set");
    Nudge();
    PointAt(330, 322);
    Tap(SDL_GAMEPAD_BUTTON_SOUTH);
    CHECK(Pressed(kOk) == 1 && Pressed(kOther) == 1, "A elsewhere presses that button alone");
}

// The main menu with its Single Player button.
static void SingleMenu() {
    ClearForms();
    Add(kPlay, 264, 324, 0, 0, 0x13F2);
    Add(kOther, 264, 433);
    Add(kExit, 264, 568, 0x1B, 0, 0x13F5);
}

static void Hold(int nMs) {
    for (int i = 0; i < nMs; i += 100) {
        Wait(100);
    }
}

// The menus after a game: Leave ends one loop, and the next screen is the first of another.
static void AfterGame() {
    D2Win::PadForms::Leave();
    SingleMenu();
}

static void TestStickAfterGame() {
    ListScreen();
    Tilt(1);
    AfterGame();
    Turn();
    PointAt(314, 309);
    Hold(1000);
    CHECK(PointerIsAt(314, 309), "a stick held from the game does not move it");
    Tap(SDL_GAMEPAD_BUTTON_DPAD_DOWN);
    Hold(300);
    CHECK(PointerIsAt(314, 418), "the D-pad moves it meanwhile");
    Tap(SDL_GAMEPAD_BUTTON_SOUTH);
    CHECK(Pressed(kOther) == 1, "and A presses there");
    Tilt(0);
    Hold(300);
    Tilt(1);
    Hold(200);
    CHECK(!PointerIsAt(314, 418), "once rested, the stick moves it again");
    Tilt(0);

    // The game lets go of everything as it ends, and the pad then reads a held stick as at rest until it next reports.
    ListScreen();
    Tilt(1);
    Pad::ResetPad();
    AfterGame();
    Turn();
    PointAt(314, 309);
    Hold(100);
    Tilt(0.98f);  // the held stick reports again
    Hold(1000);
    CHECK(PointerIsAt(314, 309), "nor does one that reports again after the game let go of it");
    Tilt(0);
    Hold(300);
    Tilt(1);
    Hold(200);
    CHECK(!PointerIsAt(314, 309), "rested and pushed, it moves");
    Tilt(0);
}

// A press made before the menu after a game was drawn must not start anything.
static void TestEarlyPress() {
    ListScreen();
    AfterGame();
    Turn();
    CHECK(PointerIsAt(314, 309), "after a game the pointer is on Single Player");

    ListScreen();
    Set(SDL_GAMEPAD_BUTTON_SOUTH, true);
    Turn();
    AfterGame();
    Turn();
    Hold(1000);
    CHECK(!Pressed(kPlay), "A held from before the game answers nothing");
    Set(SDL_GAMEPAD_BUTTON_SOUTH, false);
    Turn();
    CHECK(!Pressed(kPlay), "nor does letting it go");

    AfterGame();
    Turn();
    Wait(100);
    Tap(SDL_GAMEPAD_BUTTON_SOUTH);
    Wait(200);
    Tap(SDL_GAMEPAD_BUTTON_SOUTH);
    CHECK(!Pressed(kPlay), "A 100 and 300 ms after the menu comes does nothing");
    Wait(300);
    Tap(SDL_GAMEPAD_BUTTON_SOUTH);
    CHECK(Pressed(kPlay) == 1, "600 ms after, it does");

    ListScreen();
    AfterGame();
    Turn();
    s_nSimMs += 2000;  // the first draw
    Tap(SDL_GAMEPAD_BUTTON_SOUTH);
    CHECK(!Pressed(kPlay), "A seen after a slow first draw is still too early");
    Wait(520);
    Tap(SDL_GAMEPAD_BUTTON_SOUTH);
    CHECK(Pressed(kPlay) == 1, "and one after the time acts");

    ListScreen();
    AfterGame();
    Turn();
    s_nSimMs += 2000;  // the first draw
    Tap(SDL_GAMEPAD_BUTTON_DPAD_DOWN);
    Tap(SDL_GAMEPAD_BUTTON_SOUTH);
    CHECK(!Pressed(kPlay) && !Pressed(kOther), "D-pad then A during a slow first draw answers nothing");
    Wait(520);
    Tap(SDL_GAMEPAD_BUTTON_SOUTH);
    CHECK(Pressed(kOther) == 1, "the D-pad still moved, and A acts there after the time");

    ListScreen();
    AfterGame();
    Turn();
    Tap(SDL_GAMEPAD_BUTTON_DPAD_DOWN);  // before the first draw is surely done
    Tap(SDL_GAMEPAD_BUTTON_SOUTH);
    CHECK(!Pressed(kPlay) && !Pressed(kOther), "nor do both right after the menu comes");
}

static void TestFirstChoice() {
    ListScreen();
    PointAt(700, 100);
    SingleMenu();
    Turn();
    CHECK(PointerIsAt(314, 309), "back on the main menu the pointer is on Single Player");

    // The mouse or a finger: the pointer is theirs, on a new screen and after a game.
    PushMouse(SDL_EVENT_MOUSE_MOTION, 700, 100);
    ClearForms();
    Add(kOk, 351, 337);
    Turn();
    SingleMenu();
    Turn();
    D2Win::PadForms::Leave();
    Turn();
    CHECK(Pad::ActiveDevice() == Pad::kDeviceMouse && PointerIsAt(700, 100), "it stays where the mouse left it");
    Tap(SDL_GAMEPAD_BUTTON_SOUTH);
    CHECK(PointerIsAt(314, 309) && !Pressed(kPlay), "the pad's first press off everything only brings the pointer back");
    Tap(SDL_GAMEPAD_BUTTON_SOUTH);
    CHECK(Pressed(kPlay) == 1, "the second presses");

    PushMouse(SDL_EVENT_MOUSE_MOTION, 314, 418);
    Tap(SDL_GAMEPAD_BUTTON_SOUTH);
    CHECK(PointerIsAt(314, 418) && Pressed(kOther) == 1, "one that the mouse left on a button is pressed at once");

    // A fresh character list: the button for a new one, never Delete; with a character chosen, that one.
    ListScreen();
    SingleMenu();
    Turn();
    ClearForms();
    Add(kDelete, 433, 528);
    Add(kOk, 33, 528, 0, 0, 0x2A50);
    Turn();
    CHECK(PointerIsAt(83, 513), "an empty list: Create New");
    SingleMenu();
    Turn();
    ClearForms();
    Add(kDelete, 433, 528);
    Add(kOk, 33, 528, 0, 0, 0x2A50);
    AddSlot();
    Turn();
    CHECK(PointerIsAt(137, 132), "a list with a chosen character: that one");
    Wait(520);
    Tap(SDL_GAMEPAD_BUTTON_SOUTH);
    CHECK(s_nEnters == 1 && !Pressed(kDelete) && !Pressed(kOk), "A enters with it");
}

// No button of the front end may lie on a point where a press is cancelled: the middle column's neighbours in row 0.
static void TestCancelPoints() {
    static const char* const kTables[] = {"D2Launch/Src/MainMenus.cpp", "D2Multi/Src/ChatDlg.cpp", "D2Multi/OOGUtilities.cpp"};
    for (const char* szTable : kTables) {
        char szPath[1024];
        snprintf(szPath, sizeof(szPath), "%s/%s", D2_TEST_SOURCE_DIR, szTable);
        FILE* pFile = fopen(szPath, "r");
        int nButtons = 0, nCovering = 0;
        bool bButton = false;
        char szLine[2048];
        while (pFile && fgets(szLine, sizeof(szLine), pFile)) {
            const char* pType = strstr(szLine, ".neD2FormType = */ ");
            const char* pParams = strstr(szLine, ".aParams = */ {");
            int nX, nY, nW, nH;
            if (pType) {
                bButton = strstr(pType, "FORM_Button") != nullptr;
            } else if (bButton && pParams && sscanf(pParams + 15, " %i, %i, %i, %i", &nX, &nY, &nW, &nH) == 4) {
                nButtons++;
                nCovering += nX <= kWidth / 2 + 1 && nX + nW > kWidth / 2 - 1 && nY - nH <= 0 && nY > 0;
            }
        }
        if (pFile) {
            fclose(pFile);
        }
        CHECK(nButtons > 0, szTable);
        CHECK(!nCovering, "no button lies where a press is cancelled");
    }
}

// Whether D2WinMain.cpp has these lines, in this order and alone on theirs, in the function the first opens; szNotBefore must not come
// between them.
static bool SourceHas(const char* const* aszLines, size_t nLines, const char* szNotBefore) {
    FILE* pFile = fopen(D2_TEST_SOURCE_DIR "/D2Win/Src/D2WinMain.cpp", "r");
    size_t nFound = 0;
    int nBefore = 0;
    char szLine[2048];
    while (pFile && nFound < nLines && fgets(szLine, sizeof(szLine), pFile)) {
        const char* pText = szLine + strspn(szLine, " \t");
        const size_t nLength = strcspn(pText, "\r\n");
        const bool bIsNext = nLength == strlen(aszLines[nFound]) && !strncmp(pText, aszLines[nFound], nLength);
        nBefore += !bIsNext && nFound > 0 && szNotBefore && strstr(pText, szNotBefore) != nullptr;
        nFound += bIsNext;
        if (nFound > 0 && szLine[0] == '}') {
            break;  // the function's end
        }
    }
    if (pFile) {
        fclose(pFile);
    }
    return nFound == nLines && !nBefore;
}

// The test has its own handler and loop, so the game's two calls are read from the source.
static void TestHookCalls() {
    static const char* const kRelease[] = {
        "void __stdcall InputFormMouseHandler(D2UIMouseMsgStrc * pMsg) {",
        "case 0x202:",
        "case 0x205:",
        "#if !defined(_WIN32) && D2_BACKEND_POSIX",
        "PadForms::OnMouseUp((uint32_t)pMsg->nWParam);",
        "#endif",
        "pControl->fpMouse((D2ControlMsg*)pMsg);",
    };
    CHECK(SourceHas(kRelease, SDL_arraysize(kRelease), "->fpMouse("),
          "the game's mouse handler calls OnMouseUp before its buttons get a release");
    static const char* const kLoop[] = {
        "BOOL __stdcall MessagePump(pfnFramePump pfnFrameCallback)",
        "PadForms::Frame();",
        "RendererDrawOutOfGameScene();",
        "PadForms::Leave();",
        "#endif",
        "RendererDrawOutOfGameScene();",
    };
    CHECK(SourceHas(kLoop, SDL_arraysize(kLoop), nullptr), "the menus' loop calls Leave after it ends, before its last draw");
}

static void AttachPad() {
    SDL_VirtualJoystickDesc tDesc;
    SDL_INIT_INTERFACE(&tDesc);
    tDesc.type = SDL_JOYSTICK_TYPE_GAMEPAD;
    tDesc.nbuttons = SDL_GAMEPAD_BUTTON_COUNT;
    tDesc.naxes = SDL_GAMEPAD_AXIS_COUNT;
    tDesc.button_mask = (1u << SDL_GAMEPAD_BUTTON_COUNT) - 1;
    tDesc.axis_mask = (1u << SDL_GAMEPAD_AXIS_COUNT) - 1;
    s_pPad = SDL_OpenJoystick(SDL_AttachVirtualJoystick(&tDesc));
    CHECK(s_pPad != nullptr, "a virtual gamepad attaches");
    // Its first press makes it the active device; a screen without controls ignores it.
    ClearForms();
    Turn();
    Tap(SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER);
    CHECK(Pad::ActiveDevice() == Pad::kDevicePad, "and is the active device");
}

int RunFormsTests() {
    char szInstall[] = "/tmp/d2_forms_test.XXXXXX";
    if (!mkdtemp(szInstall)) {
        printf("FAIL mkdtemp\n");
        return 1;
    }
    setenv("D2_INSTALL_DIR", szInstall, 1);
    WNDCLASSA tClass;
    memset(&tClass, 0, sizeof(tClass));
    tClass.lpfnWndProc = FormsWndProc;
    tClass.lpszClassName = "Diablo II";
    RegisterClassA(&tClass);
    Win32Posix_SetWindowCreateFlags(0);
    s_hWnd = CreateWindowExA(0x40000, "Diablo II", "PadFormsTest", 0xCF0000, 0, 0, kWidth, kHeight, nullptr, nullptr, nullptr, nullptr);
    ShowWindow(s_hWnd, 1);
    SDL_SetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS, "1");
    int nWidth = 0, nHeight = 0;
    CHECK(Pad::GetGameSize(&nWidth, &nHeight) && nWidth == kWidth && nHeight == kHeight, "the window is the game's size");
    s_nSimMs = SDL_GetTicks();
    s_bSimClock = true;
    AttachPad();
    TestNewScreenTime();
    TestBox();
    TestSecondPress(SDL_GAMEPAD_BUTTON_SOUTH);
    TestSecondPress(SDL_GAMEPAD_BUTTON_WEST);
    TestSameMemory();
    TestPopup();
    TestArrow();
    TestBack();
    TestRefusal();
    TestSlip(OpenYesNo);
    TestSlip(OpenKeyless);
    TestDrift(OpenYesNo);
    TestDrift(OpenKeyless);
    TestAfterHotkey();
    TestRelease(SDL_GAMEPAD_BUTTON_SOUTH);
    AttachPad();
    TestRelease(SDL_GAMEPAD_BUTTON_WEST);
    AttachPad();
    TestMouse();
    TestStickAfterGame();
    TestEarlyPress();
    TestFirstChoice();
    TestAndroidBack();
    TestHints();
    TestScreenNumber();
    TestCancelPoints();
    TestHookCalls();
    char szIni[sizeof(szInstall) + 32];
    snprintf(szIni, sizeof(szIni), "%s/Win32Posix.ini", szInstall);
    remove(szIni);
    remove(szInstall);
    printf("PadFormsTest.cpp: %d checks, %d failures\n", s_nChecks, s_nFailures);
    fflush(stdout);
    return s_nFailures != 0;
}

#endif  // !defined(_WIN32) && D2_BACKEND_POSIX
