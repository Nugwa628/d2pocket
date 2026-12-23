// Win32Posix: fingers to controls, commands and the pointer. Pure: no SDL, no clock.
#include "Source/StormMac/Win32Posix/Win32PosixPad.h"

#if !defined(_WIN32) && D2_BACKEND_POSIX

namespace Win32Posix::Pad {

struct TouchLogic {
    Context eContext = kContextMenu;
};

TouchLogic* CreateTouchLogic() {
    return new TouchLogic;
}

void DestroyTouchLogic(TouchLogic* pLogic) {
    delete pLogic;
}

void SetTouchLayout(TouchLogic* pLogic, const TouchLayout& tLayout) {
}

bool FeedFinger(TouchLogic* pLogic, const FingerEvent& tEvent) {
    return false;
}

void StepTouchLogic(TouchLogic* pLogic, Context eContext, uint64_t nNowMs, Intent* pIntent, TouchPointer* pPointer) {
    *pIntent = {};
    pIntent->eDevice = kDeviceTouch;
    pIntent->eContext = eContext;
    *pPointer = {};
}

void ResetTouchLogic(TouchLogic* pLogic) {
}

int ListTouchControls(const TouchLogic* pLogic, TouchControl* pControls, int nMax) {
    return 0;
}

}  // namespace Win32Posix::Pad

#endif  // !defined(_WIN32) && D2_BACKEND_POSIX
