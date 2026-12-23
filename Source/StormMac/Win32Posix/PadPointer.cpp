// Win32Posix: the pad's and the fingers' mouse and keys, and the menu driver shared by the front end and the panels.
#include "Source/StormMac/Win32Posix/UserInternal.h"

#if !defined(_WIN32) && D2_BACKEND_POSIX

namespace Win32Posix::Pad {

bool GetGameSize(int* pnWidth, int* pnHeight) {
    return false;
}

void GetPointer(float* pfX, float* pfY) {
    *pfX = 0;
    *pfY = 0;
}

void SetPointer(float fX, float fY) {
}

void StepPointer(float fX, float fY, uint64_t nNowMs) {
}

void SetPointerButton(PointerButton eButton, bool bDown) {
}

void ClickAt(PointerButton eButton, float fX, float fY) {
}

void SetKey(PadKey eKey, bool bDown) {
}

void TapKey(PadKey eKey) {
}

void ReleasePointer() {
}

void StepMenu(const Intent& tIntent, const MenuView& tView, uint64_t nNowMs) {
}

}  // namespace Win32Posix::Pad

#endif  // !defined(_WIN32) && D2_BACKEND_POSIX
