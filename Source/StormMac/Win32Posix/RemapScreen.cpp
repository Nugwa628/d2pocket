// Win32Posix: the screen that changes the pad's bindings and the touch settings.
#include "Source/StormMac/Win32Posix/UserInternal.h"

#if !defined(_WIN32) && D2_BACKEND_POSIX

namespace Win32Posix {

void DrawRemapScreen(SDL_Renderer* pRenderer) {
}

namespace Pad {

void OpenRemapScreen() {
}

void CloseRemapScreen() {
}

bool IsRemapScreenOpen() {
    return false;
}

void StepRemapScreen(const Intent& tIntent, uint64_t nNowMs) {
}

void TapRemapScreen(float fX, float fY) {
}

}  // namespace Pad

}  // namespace Win32Posix

#endif  // !defined(_WIN32) && D2_BACKEND_POSIX
