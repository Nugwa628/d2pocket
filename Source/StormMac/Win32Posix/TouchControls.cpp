// Win32Posix: SDL fingers and the touch controls of the main window.
#include "Source/StormMac/Win32Posix/UserInternal.h"

#if !defined(_WIN32) && D2_BACKEND_POSIX

namespace Win32Posix {

void OnSdlFinger(const SDL_TouchFingerEvent& tFinger) {
}

namespace Pad {

bool GetTouchLayout(TouchLayout* pLayout) {
    *pLayout = {};
    return false;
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
    return false;
}

void ResetTouch() {
}

}  // namespace Pad

}  // namespace Win32Posix

#endif  // !defined(_WIN32) && D2_BACKEND_POSIX
