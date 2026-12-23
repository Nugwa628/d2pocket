// Win32Posix: SDL fingers and the touch controls of the main window.
#include "Source/StormMac/Win32Posix/UserInternal.h"

#if !defined(_WIN32) && D2_BACKEND_POSIX

namespace Win32Posix {

void OnSdlFinger(const SDL_TouchFingerEvent& tFinger) {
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
    return true;
}

void ReadTouchIntent(Context eContext, uint64_t nNowMs, Intent* pIntent) {
    *pIntent = {};
    pIntent->eDevice = kDeviceTouch;
    pIntent->eContext = eContext;
}

int GetTouchControls(TouchControl* pControls, int nMax) {
    return 0;
}

bool IsTouchPointerDown() {
    return ActiveDevice() == kDeviceTouch;  // no finger reaches the controls yet: each one is the mouse
}

void ResetTouch() {
}

void SetTouchView(const TouchView& tView) {
}

const char* TouchSlotName(int nSlot) {
    return "";
}

int GetTouchSlot() {
    return -1;
}

bool GetTouchTap(float* pfX, float* pfY, bool bTake) {
    return false;
}

}  // namespace Pad

}  // namespace Win32Posix

#endif  // !defined(_WIN32) && D2_BACKEND_POSIX
