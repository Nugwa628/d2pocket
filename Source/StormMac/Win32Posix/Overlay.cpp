// Win32Posix: button hints and touch controls, drawn over the finished frame.
#include "Source/StormMac/Win32Posix/UserInternal.h"

#if !defined(_WIN32) && D2_BACKEND_POSIX

namespace Win32Posix {

void DrawButtonLabel(SDL_Renderer* pRenderer, const Pad::ButtonLabel& tLabel, float fX, float fY, float fHeight) {
}

float DrawOverlayText(SDL_Renderer* pRenderer, const char* szText, float fX, float fY, float fHeight, SDL_FColor tColor) {
    return 0;
}

namespace Pad {

static OverlayView s_eForced = kOverlayAuto;

void SetHints(const Hint* pHints, int nHints) {
}

void DrawOverlay() {
}

bool GameToWindow(float fX, float fY, float* pfX, float* pfY) {
    return false;
}

bool WindowToGame(float fX, float fY, float* pfX, float* pfY) {
    return false;
}

bool GetTouchLayout(TouchLayout* pLayout) {
    *pLayout = {};
    return false;
}

void ForceOverlay(OverlayView eView) {
    s_eForced = eView;
}

OverlayView ForcedOverlay() {
    return s_eForced;
}

}  // namespace Pad

}  // namespace Win32Posix

#endif  // !defined(_WIN32) && D2_BACKEND_POSIX
