// When the right stick steps from one item name on the ground to the next, and which way: no game header here.
#pragma once

#if !defined(_WIN32) && D2_BACKEND_POSIX

#include <math.h>

#include "Source/StormMac/Win32Posix/Win32PosixPad.h"

namespace D2Client::Input {

constexpr float kPickTilt = 0.6f;   // a tilt this long steps
constexpr float kPickRest = 0.25f;  // and below this the next one can begin
constexpr uint64_t kPickDelayMs = 350;
constexpr uint64_t kPickRepeatMs = 200;

// Whether the settings let the aiming stick choose items: not while one of its directions is bound to a command.
inline bool CanStickPick(const ::Win32Posix::Pad::Settings& tSettings) {
    namespace Pad = ::Win32Posix::Pad;
    const int nFirst = tSettings.bSwapSticks ? Pad::kPadLeftStickUp : Pad::kPadRightStickUp;
    bool bBound = false;
    for (int nCommand = 0; nCommand < Pad::kFirstMenuCommand; nCommand++) {
        for (const Pad::Binding& tBinding : tSettings.aaBindings[nCommand]) {
            bBound = bBound || (tBinding.eButton >= nFirst && tBinding.eButton < nFirst + 4);
        }
    }
    return tSettings.bStickPicks && !bBound;
}

struct PickStick {
    bool bArmed = true;    // this tilt began while choosing was allowed
    bool bTilted = false;  // when last seen
    bool bHeld = false;    // this tilt has stepped
    uint64_t nNextMs = 0;

    static bool IsTilted(float fX, float fY) { return hypotf(fX, fY) >= kPickRest; }

    // The context changed: a tilt from before it needs its rest first.
    void Interrupt() { bArmed = bArmed && !bTilted; }

    // One frame of the pad in use, also while choosing is forbidden; the direction to step in, kDirNone for none.
    ::Win32Posix::Pad::Direction Step(float fX, float fY, uint64_t nNowMs, bool bAllowed) {
        namespace Pad = ::Win32Posix::Pad;
        bTilted = IsTilted(fX, fY);
        if (!bAllowed || !bTilted) {
            bArmed = !bTilted;
            bHeld = false;
            return Pad::kDirNone;
        }
        if (!bArmed || hypotf(fX, fY) < kPickTilt || (bHeld && nNowMs < nNextMs)) {
            return Pad::kDirNone;
        }
        nNextMs = nNowMs + (bHeld ? kPickRepeatMs : kPickDelayMs);
        bHeld = true;
        if (fabsf(fX) >= fabsf(fY)) {
            return fX > 0.0f ? Pad::kDirRight : Pad::kDirLeft;
        }
        return fY > 0.0f ? Pad::kDirDown : Pad::kDirUp;
    }
};

}  // namespace D2Client::Input

#endif  // !defined(_WIN32) && D2_BACKEND_POSIX
