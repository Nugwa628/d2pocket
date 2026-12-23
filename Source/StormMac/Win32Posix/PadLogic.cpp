// Win32Posix: a pad's raw state to commands - dead zones, layers, repeats and capture. Pure: no SDL, no clock.
#include "Source/StormMac/Win32Posix/Win32PosixPad.h"

#if !defined(_WIN32) && D2_BACKEND_POSIX

namespace Win32Posix::Pad {

struct PadLogic {
    Context eContext = kContextMenu;
};

PadLogic* CreatePadLogic() {
    return new PadLogic;
}

void DestroyPadLogic(PadLogic* pLogic) {
    delete pLogic;
}

void NormalizePad(const PadRaw& tRaw, const Settings& tSettings, PadState* pState) {
    *pState = {};
}

void StepPadLogic(PadLogic* pLogic, const PadState& tState, const Settings& tSettings, Context eContext, uint64_t nNowMs,
                  Intent* pIntent) {
    *pIntent = {};
    pIntent->eDevice = kDevicePad;
    pIntent->eContext = eContext;
}

void ResetPadLogic(PadLogic* pLogic) {
}

CaptureResult StepCapture(CaptureState* pCapture, const PadState& tState, const Settings& tSettings, Context eContext,
                          Binding* pBinding) {
    return kCaptureWaiting;
}

}  // namespace Win32Posix::Pad

#endif  // !defined(_WIN32) && D2_BACKEND_POSIX
