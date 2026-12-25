// Win32Posix: SDL fingers and the touch controls of the main window.
#include "Source/StormMac/Win32Posix/UserInternal.h"

#if !defined(_WIN32) && D2_BACKEND_POSIX

namespace Win32Posix {

namespace Pad {

namespace {

enum PointerAct : uint8_t {
    kActPress,
    kActRelease,
    kActClick,
    kActRightClick,
};

struct PointerStep {
    PointerAct eAct;
    float fX, fY;  // game pixels
    uint64_t nDownMs;  // when its finger came down
};

struct Touch {
    TouchLogic* pLogic;
    bool bHidden;  // no controls: the mouse was used since the last finger, or on a desktop there was none yet
    Context eContext;  // of the last step, as the device
    InputDevice eDevice;

    // What the pointer finger still has to do as the mouse, one act a step.
    PointerStep aSteps[32];
    int nSteps;
    bool bMoved;      // the pointer is where aSteps[0] acts, since the step before
    uint64_t nMovedMs;
    bool bSeen;       // the game has the move
    uint32_t nSeenFrames;  // the frames drawn before it had
    bool bOpen;       // the last press taken from the logic has had no release yet
    bool bDown;       // the game has the press
    bool bLost;       // the press was ended for the finger, which counts for nothing until it lifts
    bool bPointing;   // IsTouchPointerDown
    bool bTap;        // the pointer went to a menu tap in this step
    float fX, fY;     // where the finger was last, game pixels

    TouchView tView;
    bool bView;  // set since the last step
    bool bSlots;

    uint64_t nScreen;     // SetTouchScreen
    bool bScreen;         // it was called
    bool bNewScreen;      // it changed since the last step
    uint64_t nScreenMs;   // the time of the step after its last change, 0 for never
    bool bCarrying;       // TouchView::bCarrying, as of this step
    uint64_t nCarryMs;    // when an item last came into the hand
    PadRect rcUse;        // TouchView::rcUse, as of this step
    int nButtons;         // TouchView::nButtons, as of this step
    uint32_t nOffer;      // TouchView::nOffer
    uint64_t nOfferMs;    // when it last changed
    uint32_t nFrames;     // NoteFrameDrawn
    bool bNoMenuKeys;     // ShowTouchMenuKeys
};

// How long a press waits for a drawn frame.
constexpr uint64_t kFrameWaitMs = 250;

Touch& T() {
#ifdef __ANDROID__
    constexpr bool kHidden = false;
#else
    constexpr bool kHidden = true;
#endif
    static Touch t = {CreateTouchLogic(), kHidden};
    return t;
}

// The game reads what is under the cursor once a frame, after this step and after the window messages of the one before: a click in the step
// after its move is the first that finds it. A press in the world waits for a drawn frame too (IsPressDue).
void Queue(PointerAct eAct, float fX, float fY, uint64_t nDownMs = 0) {
    Touch& t = T();
    // The last place is kept for the release of a press.
    if (t.nSteps + (eAct == kActRelease ? 0 : 1) >= (int)SDL_arraysize(t.aSteps)) {
        return;
    }
    t.bOpen = eAct == kActPress || (t.bOpen && eAct != kActRelease);
    t.aSteps[t.nSteps++] = {eAct, fX, fY, nDownMs};
}

void TakeStep() {
    Touch& t = T();
    SDL_memmove(&t.aSteps[0], &t.aSteps[1], (size_t)--t.nSteps * sizeof(t.aSteps[0]));
    t.bMoved = false;
}

// Drops what has not reached the game yet.
void DropPointer() {
    Touch& t = T();
    t.bLost = t.bLost || t.bOpen;
    t.nSteps = 0;
    t.bMoved = false;
    t.bOpen = false;
    t.bDown = false;
    t.bTap = false;
}

void Act(const PointerStep& tStep) {
    Touch& t = T();
    switch (tStep.eAct) {
    case kActPress:
        SetPointer(tStep.fX, tStep.fY);  // a mouse may have moved it since
        SetPointerButton(kPointerLeft, true);
        t.bDown = true;
        break;
    case kActRelease:
        SetPointer(tStep.fX, tStep.fY);
        SetPointerButton(kPointerLeft, false);
        t.bDown = false;
        break;
    case kActClick:
        ClickAt(kPointerLeft, tStep.fX, tStep.fY);
        break;
    case kActRightClick:
        ClickAt(kPointerRight, tStep.fX, tStep.fY);
        break;
    }
}

bool IsIn(const PadRect& rc, float fX, float fY) {
    return fX >= (float)rc.nLeft && fX < (float)rc.nRight && fY >= (float)rc.nTop && fY < (float)rc.nBottom;
}

bool IsOnButton(float fX, float fY) {
    const Touch& t = T();
    for (int i = 0; i < t.nButtons; i++) {
        if (IsIn(t.tView.aButtons[i], fX, fY)) {
            return true;
        }
    }
    return false;
}

// Takes what the logic says of the finger, in game pixels. True while the finger is the mouse.
bool TakePointer(const TouchPointer& tPointer) {
    Touch& t = T();
    if (!tPointer.bActive) {
        t.bLost = false;
        return false;
    }
    WindowToGame(tPointer.fX, tPointer.fY, &t.fX, &t.fY);  // off the picture too: SetPointer holds it inside
    if (tPointer.bReleased) {
        if (t.bOpen) {
            Queue(kActRelease, t.fX, t.fY);
        }
        t.bLost = false;
    }
    if (tPointer.bPressed) {
        // On the belt the finger does this one click and no more.
        t.bLost = IsIn(t.rcUse, t.fX, t.fY);
        Queue(t.bLost ? kActRightClick : kActPress, t.fX, t.fY, tPointer.nDownMs);
    }
    if (tPointer.bClick || tPointer.bRightClick) {
        Queue(tPointer.bClick || IsOnButton(t.fX, t.fY) ? kActClick : kActRightClick, t.fX, t.fY, tPointer.nDownMs);
    }
    return !t.bLost;
}

// A click for a screen that is gone: its finger came down before the screen changed, or too soon after for a tap meant for the new one. In the
// world only an item in the hand, which a click drops, needs that time; the item has to have been there as the finger came down.
bool IsStale(const PointerStep& tStep) {
    const Touch& t = T();
    if (tStep.eAct == kActRelease) {
        return false;
    }
    if (t.nButtons > 0 && IsIn(t.tView.aButtons[0], tStep.fX, tStep.fY) && tStep.nDownMs <= t.nOfferMs) {
        return true;  // the offer changed under the finger
    }
    const uint64_t nWaitMs = t.eContext == kContextMenu || t.bCarrying ? kNewScreenMs : 0;
    return (t.nScreenMs && tStep.nDownMs <= t.nScreenMs + nWaitMs) || (t.bCarrying && t.eContext == kContextGame && tStep.nDownMs <= t.nCarryMs);
}

// Drops the first acts of the queue as long as they are stale, a press with its release.
void DropStale() {
    Touch& t = T();
    while (t.nSteps > 0 && IsStale(t.aSteps[0])) {
        if (t.aSteps[0].eAct == kActPress) {
            if (t.nSteps > 1 && t.aSteps[1].eAct == kActRelease) {
                TakeStep();
            } else {
                t.bOpen = false;
                t.bLost = true;
            }
        }
        TakeStep();
    }
}

// Whether a frame was drawn since the game had the move: item labels are found only while they are drawn, and steps come faster than frames.
bool IsPressDue(uint64_t nNowMs) {
    Touch& t = T();
    if (!t.bSeen) {
        t.bSeen = true;
        t.nSeenFrames = t.nFrames;
    }
    return !t.nFrames || t.nFrames != t.nSeenFrames || nNowMs - t.nMovedMs >= kFrameWaitMs;
}

void StepPointerFinger(const TouchPointer& tPointer, uint64_t nNowMs) {
    Touch& t = T();
    const bool bTaken = TakePointer(tPointer);
    DropStale();
    const bool bFinger = bTaken && !t.bLost;
    const bool bActed =
        t.nSteps > 0 && (t.aSteps[0].eAct == kActRelease || (t.bMoved && (t.aSteps[0].eAct != kActPress || IsPressDue(nNowMs))));
    if (bActed) {
        const PointerStep tStep = t.aSteps[0];
        TakeStep();
        Act(tStep);
    }
    // Not in the step of another act: what that opens is known only after the next one.
    if (!bActed && t.nSteps > 0 && t.aSteps[0].eAct != kActRelease && !t.bMoved) {
        SetPointer(t.aSteps[0].fX, t.aSteps[0].fY);
        t.bMoved = true;
        t.nMovedMs = nNowMs;
        t.bSeen = false;
        t.bTap = t.aSteps[0].eAct == kActClick;
    } else if (t.nSteps == 0 && bFinger && !tPointer.bReleased) {
        SetPointer(t.fX, t.fY);
    }
    t.bPointing = bFinger || bActed || t.nSteps > 0 || t.bDown;
}

}  // namespace

}  // namespace Pad

void OnSdlFinger(const SDL_TouchFingerEvent& tFinger) {
    HWND hWnd = MainWindow();
    SDL_Window* pWindow = hWnd ? Win32Posix_GetSdlWindow(hWnd) : nullptr;
    int nWidth = 0, nHeight = 0;
    if (!pWindow || !SDL_GetWindowSizeInPixels(pWindow, &nWidth, &nHeight)) {
        return;
    }
    Pad::FingerEvent tEvent = {};
    tEvent.nFinger = tFinger.fingerID;
    tEvent.ePhase = tFinger.type == SDL_EVENT_FINGER_DOWN     ? Pad::kFingerDown
                    : tFinger.type == SDL_EVENT_FINGER_MOTION ? Pad::kFingerMove
                    : tFinger.type == SDL_EVENT_FINGER_UP     ? Pad::kFingerUp
                                                              : Pad::kFingerCancel;
    tEvent.fX = tFinger.x * (float)nWidth;
    tEvent.fY = tFinger.y * (float)nHeight;
    // A scripted finger has no time of its own.
    tEvent.nTimeMs = tFinger.timestamp ? tFinger.timestamp / SDL_NS_PER_MS : Pad::NowMs();
    Pad::Touch& t = Pad::T();
    const bool bDown = tEvent.ePhase == Pad::kFingerDown;
    if (bDown && t.bHidden && !Pad::IsPadConnected()) {
        // It only shows the controls. It is never down for the logic, so its moves and its lift do nothing either.
        tEvent.ePhase = Pad::kFingerCancel;
    }
    Pad::FeedFinger(t.pLogic, tEvent);
    // One in a black bar that nothing takes does not end a pad's use.
    if (bDown && (Pad::IsFingerTaken(t.pLogic, tEvent.nFinger) || !Pad::IsPadConnected())) {
        Pad::NoteDeviceUse(Pad::kDeviceTouch);
        t.bHidden = false;
    }
}

namespace Pad {

// The pixels in a millimetre: an Android display scale is its densityDpi over 160, a desktop one counts from 96 dpi.
static float PixelsPerMm(SDL_Window* pWindow) {
    float fScale = SDL_GetWindowDisplayScale(pWindow);
#ifdef __ANDROID__
    constexpr float kBaseDpi = 160.0f;
    constexpr float kFallbackScale = 2.625f;  // a 420 dpi phone
#else
    constexpr float kBaseDpi = 96.0f;
    constexpr float kFallbackScale = 1.0f;
#endif
    if (!(fScale > 0.0f)) {
        fScale = kFallbackScale;
    }
    return fScale * kBaseDpi / 25.4f;
}

// The safe area in the drawable's pixels, kept inside it; the whole drawable when SDL has none.
static PadRect SafeRect(SDL_Window* pWindow, int nPixelWidth, int nPixelHeight) {
    const PadRect tWhole = {0, 0, nPixelWidth, nPixelHeight};
    SDL_Rect tSafe = {};
    int nWidth = 0, nHeight = 0;
    if (!SDL_GetWindowSafeArea(pWindow, &tSafe) || !SDL_GetWindowSize(pWindow, &nWidth, &nHeight) || nWidth <= 0 ||
        nHeight <= 0) {
        return tWhole;
    }
    float fX = (float)nPixelWidth / (float)nWidth;  // SDL gives the area in points
    float fY = (float)nPixelHeight / (float)nHeight;
    PadRect rc = {(int)((float)tSafe.x * fX + 0.5f), (int)((float)tSafe.y * fY + 0.5f),
                  (int)((float)(tSafe.x + tSafe.w) * fX + 0.5f), (int)((float)(tSafe.y + tSafe.h) * fY + 0.5f)};
    rc.nLeft = SDL_clamp(rc.nLeft, 0, nPixelWidth);
    rc.nTop = SDL_clamp(rc.nTop, 0, nPixelHeight);
    rc.nRight = SDL_clamp(rc.nRight, 0, nPixelWidth);
    rc.nBottom = SDL_clamp(rc.nBottom, 0, nPixelHeight);
    return rc.nLeft < rc.nRight && rc.nTop < rc.nBottom ? rc : tWhole;
}

bool GetTouchLayout(TouchLayout* pLayout) {
    *pLayout = {};
    HWND hWnd = MainWindow();
    SDL_Window* pWindow = hWnd ? Win32Posix_GetSdlWindow(hWnd) : nullptr;
    int nWidth = 0, nHeight = 0;
    if (!pWindow || !SDL_GetWindowSizeInPixels(pWindow, &nWidth, &nHeight) || nWidth <= 0 || nHeight <= 0) {
        return false;
    }
    int nX = 0, nY = 0, nViewWidth = 0, nViewHeight = 0;
    if (!Win32Posix_GetViewport(hWnd, &nX, &nY, &nViewWidth, &nViewHeight)) {
        return false;
    }
    pLayout->nWindowWidth = nWidth;
    pLayout->nWindowHeight = nHeight;
    pLayout->rcSafe = SafeRect(pWindow, nWidth, nHeight);
    pLayout->rcPicture = {nX, nY, nX + nViewWidth, nY + nViewHeight};
    pLayout->fPixelsPerMm = PixelsPerMm(pWindow);
    pLayout->fScale = GetSettings().fTouchScale;
    pLayout->bControls = true;
    int nGameWidth = 0;
    if (!GetGameSize(&nGameWidth, &pLayout->nGameHeight)) {
        pLayout->nGameHeight = 0;
    }
    return true;
}

void ReadTouchIntent(Context eContext, uint64_t nNowMs, Intent* pIntent) {
    Touch& t = T();
    // ReadIntent has let go of the button (ReleasePointer).
    if (eContext != t.eContext || ActiveDevice() != t.eDevice) {
        DropPointer();
    }
    t.eContext = eContext;
    t.eDevice = ActiveDevice();
    t.bTap = false;

    const bool bView = t.bView;
    t.bView = false;
    const bool bLoading = bView && t.tView.bLoading;
    if (bLoading) {
        SetTouchScreen(~0ull);  // so that the start of the game is a new screen
    }
    if (t.bNewScreen) {
        t.nScreenMs = nNowMs;
        t.bNewScreen = false;
    }
    const bool bCarried = t.bCarrying;
    t.bCarrying = bView && t.tView.bCarrying;
    if (t.bCarrying && !bCarried) {
        t.nCarryMs = nNowMs;
    }
    t.rcUse = bView ? t.tView.rcUse : PadRect{};
    t.nButtons = bView ? t.tView.nButtons : 0;
    if (bView && t.tView.nOffer != t.nOffer) {
        t.nOffer = t.tView.nOffer;
        t.nOfferMs = nNowMs;
    }
    const bool bHadSlots = t.bSlots;
    t.bSlots = bView && t.tView.bSkillList;
    TouchLayout tLayout;
    if (GetTouchLayout(&tLayout)) {
        const bool bNone = IsPadConnected() || IsRemapScreenOpen() || IsControlsScreenOpen() || (t.bNoMenuKeys && eContext == kContextMenu);  // those screens cover the controls: they must not take their taps
        tLayout.bControls = GetSettings().bTouchControls && !bNone;  // hidden ones too: the finger after the one that shows them finds them
        tLayout.bMenuKeys = !GetSettings().bTouchControls && !bNone && t.eDevice == kDeviceTouch;
        tLayout.bGear = bView && t.tView.bEscMenu;
        tLayout.bSlots = t.bSlots;
        tLayout.bNewStats = bView && t.tView.bNewStats;
        tLayout.bNewSkills = bView && t.tView.bNewSkills;
        tLayout.bMove = bView && t.tView.bMove;
        tLayout.bMoveOn = bView && t.tView.bMove && t.tView.bMoveOn;
        SetTouchLayout(t.pLogic, tLayout);
    }
    TouchPointer tPointer;
    StepTouchLogic(t.pLogic, eContext, nNowMs, pIntent, &tPointer);
    if (t.bSlots && !bHadSlots) {
        ArmTouchSlot(t.pLogic, t.tView.nArmSlot);
    }

    if (IsRemapScreenOpen() || IsControlsScreenOpen()) {
        DropPointer();
        t.bPointing = false;
        // A long press is a tap here: the screens have no right click.
        if ((tPointer.bClick || tPointer.bRightClick) && !IsStale({kActClick, tPointer.fX, tPointer.fY, tPointer.nDownMs})) {
            (IsRemapScreenOpen() ? TapRemapScreen : TapControlsScreen)(tPointer.fX, tPointer.fY);
        }
        return;
    }
    if (bLoading) {
        DropPointer();
        t.bLost = tPointer.bActive && !tPointer.bReleased;  // a finger held on is not the mouse when the game starts either
        t.bPointing = false;
        return;
    }
    StepPointerFinger(tPointer, nNowMs);
}

int GetTouchControls(TouchControl* pControls, int nMax) {
    return !T().bHidden && !IsPadConnected() ? ListTouchControls(T().pLogic, pControls, nMax) : 0;
}

bool IsTouchInUse() {
    return !T().bHidden;
}

void NoteMouseUse() {
    // Not while a finger on a control keeps the mouse out (NoteDeviceUse).
    if (ActiveDevice() == kDeviceMouse) {
        T().bHidden = true;
        ArmTouchSlot(T().pLogic, -1);
    }
}

bool IsTouchPointerDown() {
    return T().bPointing;
}

void ResetTouch() {
    // Where the finger was: ReleasePointer would let go at the picture's top, and the character would walk there.
    if (T().bDown) {
        SetPointerButton(kPointerLeft, false);
    }
    DropPointer();
    T().bLost = false;
    // The armed slot stays while the skill list is open: it is no finger, and the list arms one only as it opens.
    const int nArmed = ArmedTouchSlot(T().pLogic);
    ResetTouchLogic(T().pLogic);
    ArmTouchSlot(T().pLogic, nArmed);
}

void SetTouchView(const TouchView& tView) {
    T().tView = tView;
    T().bView = true;
}

void SetTouchScreen(uint64_t nScreen) {
    Touch& t = T();
    t.bNewScreen = t.bNewScreen || (t.bScreen && nScreen != t.nScreen);
    t.bScreen = true;
    t.nScreen = nScreen;
}

void ShowTouchMenuKeys(bool bShown) {
    T().bNoMenuKeys = !bShown;
}

void NoteFrameDrawn() {
    T().nFrames++;
}

const char* TouchSlotName(int nSlot) {
    return nSlot >= 0 && nSlot < kTouchSlots ? T().tView.aszSlots[nSlot] : "";
}

int GetTouchSlot() {
    return ArmedTouchSlot(T().pLogic);
}

bool GetTouchTap(float* pfX, float* pfY, bool bTake) {
    Touch& t = T();
    if (!t.bTap) {
        return false;
    }
    *pfX = t.aSteps[0].fX;
    *pfY = t.aSteps[0].fY;
    if (bTake) {
        TakeStep();
        t.bTap = false;
    }
    return true;
}

bool TakeTouchMove() {
    return TakeTouchMove(T().pLogic);
}

}  // namespace Pad

}  // namespace Win32Posix

#endif  // !defined(_WIN32) && D2_BACKEND_POSIX
