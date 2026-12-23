// Win32Posix: SDL gamepads, the device last used, and the intent the game reads.
#include "Source/StormMac/Win32Posix/UserInternal.h"

#if !defined(_WIN32) && D2_BACKEND_POSIX

namespace Win32Posix {

static Pad::InputDevice s_eDevice = Pad::kDeviceMouse;
static Pad::Context s_eContext = Pad::kContextMenu;

void OnSdlGamepad(const SDL_Event& tEvent) {
}

namespace Pad {

uint64_t NowMs() {
    return SDL_GetTicks();
}

InputDevice ActiveDevice() {
    return s_eDevice;
}

void NoteDeviceUse(InputDevice eDevice) {
    s_eDevice = eDevice;
}

Context CurrentContext() {
    return s_eContext;
}

bool IsPadConnected() {
    return false;
}

void GetPadRaw(PadRaw* pRaw) {
    *pRaw = {};
}

void ReadPadIntent(Context eContext, uint64_t nNowMs, Intent* pIntent) {
    *pIntent = {};
    pIntent->eDevice = kDevicePad;
    pIntent->eContext = eContext;
}

bool ReadIntent(Context eContext, uint64_t nNowMs, Intent* pIntent) {
    s_eContext = eContext;
    *pIntent = {};
    pIntent->eDevice = s_eDevice;
    pIntent->eContext = eContext;
    return false;
}

void ResetPad() {
}

void StartCapture(Context eContext) {
}

CaptureResult PollCapture(Binding* pBinding) {
    return kCaptureOff;
}

void CancelCapture() {
}

void GetButtonLabel(PadButton eButton, ButtonLabel* pLabel) {
    *pLabel = {};
}

}  // namespace Pad

}  // namespace Win32Posix

#endif  // !defined(_WIN32) && D2_BACKEND_POSIX
