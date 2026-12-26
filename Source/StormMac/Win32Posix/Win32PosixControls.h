// Win32Posix: the Controls screen, one page that shows what the pad's buttons or the touch controls do. No SDL and no game types.
#pragma once

#include "Source/StormMac/Win32Posix/Win32PosixPad.h"

#if !defined(_WIN32) && D2_BACKEND_POSIX

namespace Win32Posix::Pad {

// ---- the page (ControlsLogic.cpp: pure) ----

enum PageShape : uint8_t {
    kPageText,    // szText from its left edge fX, the capitals fHeight high and centred on fY
    kPageLine,    // from fX,fY to fToX,fToY, fHeight thick
    kPageBox,     // filled, centred on fX,fY
    kPageFrame,   // the same with a rim: a box to tap
    kPageRim,     // a rim alone, round the page
    kPageBody,    // the pad's outline, fWidth wide, centred
    kPageStick,   // a stick of radius fHeight / 2
    kPageCross,   // the D-pad, fHeight high
    kPageButton,  // eButton's label, fHeight high; a bar is fWidth wide when that is not 0
    kPageDashes,  // a dashed circle of radius fHeight / 2 with a stick's knob in it
    kPageTap,     // a dot in a ring of radius fHeight / 2
};

enum PageInk : uint8_t {
    kInkBone,
    kInkSoft,  // a second line
    kInkGold,
    kInkBright,
};

struct PageItem {
    PageShape eShape;
    PageInk eInk;
    PadButton eButton;
    float fX;  // window pixels
    float fY;
    float fWidth;
    float fHeight;
    float fToX;
    float fToY;
    char szText[128];
};

struct PageRect {
    float fLeft;
    float fTop;
    float fRight;
    float fBottom;
};

constexpr int kMaxPageItems = 160;

struct ControlsPage {
    PageItem aItems[kMaxPageItems];
    int nItems;
    PageRect rcClose;   // a tap in it closes the screen
    PageRect rcChange;  // a tap in it opens the setup screen
    float fUnit;        // the pixels of one unit of the drawing
    bool bComplete;     // every first line found its place
};

// A text's width at a cap height, as it will be drawn.
typedef float (*TextWidthFn)(const char* szText, float fCap);

struct PageView {
    int nWidth;  // the window, pixels
    int nHeight;
    PadRect rcSafe;
    TextWidthFn pfnWidth;
};

// What a button does, in the player's words; the second line may be empty.
struct ControlText {
    char szFirst[80];
    char szSecond[80];
};

// One row of the box with the combinations: buttons that do something while another is held, or that the drawing has no place for.
struct Combo {
    PadButton eHolder;  // kPadNone: pressed alone
    PadButton aButtons[kPadButtonCount];
    int nButtons;
    bool bCross;  // the D-pad's directions, drawn as one cross
    char szText[128];
};

constexpr int kMaxCombos = 24;

// The words for a command of the game; empty ones for none.
void DescribeCommand(const Settings& tSettings, Command eCommand, ControlText* pText);
// The words beside a button of the drawing pressed alone; empty ones when it is not bound.
void DescribeButton(const Settings& tSettings, PadButton eButton, ControlText* pText);
void DescribeStick(const Settings& tSettings, bool bRight, ControlText* pText);
void DescribeCross(const Settings& tSettings, ControlText* pText);
int ListCombos(const Settings& tSettings, Combo* pCombos, int nMax);

// The pad's page. aszButtons: the short name of each button of this pad.
void LayoutPadPage(const PageView& tView, const Settings& tSettings, const char (*aszButtons)[16], ControlsPage* pPage);
// The page over the touch controls on the screen, none when they are switched off. No text covers a control or another text.
void LayoutTouchPage(const PageView& tView, const PadRect& rcPicture, const Settings& tSettings, const TouchControl* pControls, int nControls,
                     ControlsPage* pPage);
bool IsInRect(const PageRect& rc, float fX, float fY);

// ---- the first time (ControlsLogic.cpp: pure) ----

struct FirstTimeView {
    InputDevice eDevice;  // the active one
    bool bPadConnected;
    bool bInTown;
    bool bAlone;     // nothing is open: no panel, box, list or menu
    bool bStanding;  // the character
    bool bHeld;      // a button, a stick or a finger
};

// Since when all has been right; zero it to start again.
struct FirstTimeWait {
    uint64_t nSinceMs;
};

constexpr uint64_t kFirstTimeMs = 600;

// Whether the page of the device in use has yet to be shown: never for the mouse.
bool IsFirstTime(const Settings& tSettings, InputDevice eDevice, bool bPadConnected);
// One step; true when the screen is to open now.
bool StepFirstTime(FirstTimeWait* pWait, const FirstTimeView& tView, const Settings& tSettings, uint64_t nNowMs);

// ---- the screen (ControlsScreen.cpp) ----

enum ControlsResult : uint8_t {
    kControlsStay,
    kControlsClose,
    kControlsChange,  // close it and open the setup screen
};

void OpenControlsScreen();
void CloseControlsScreen();
bool IsControlsScreenOpen();
// One frame while it is open. Whoever opened it closes it, by the result.
ControlsResult StepControlsScreen(const Intent& tIntent);
// A tap or a click in window pixels; it acts in the next step.
void TapControlsScreen(float fX, float fY);
// Whether a tap at A and one at B would hit the same control.
bool IsSameControlsControl(float fAX, float fAY, float fBX, float fBY);
// Escape and Android's Back: the next step closes it.
void LeaveControlsScreen();

}  // namespace Win32Posix::Pad

#endif  // !defined(_WIN32) && D2_BACKEND_POSIX
