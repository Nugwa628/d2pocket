// When a press of the label button or of the game's Alt key flips the item labels: no game header here.
#pragma once

#if !defined(_WIN32) && D2_BACKEND_POSIX

#include "Source/StormMac/Win32Posix/Win32PosixPad.h"

namespace D2Client::Input {

// kCmdItemLabels flips on its release, unless a belt button was used with it, a panel took it away or it was cancelled.
struct LabelButton {
    bool bHeld = false;
    bool bBelt = false;

    // One frame's intent; true when it flips.
    bool Step(const ::Win32Posix::Pad::Intent& tIntent) {
        namespace Pad = ::Win32Posix::Pad;
        constexpr uint64_t kBelt = Pad::CommandBit(Pad::kCmdBelt1) | Pad::CommandBit(Pad::kCmdBelt2) | Pad::CommandBit(Pad::kCmdBelt3) |
                                   Pad::CommandBit(Pad::kCmdBelt4) | Pad::CommandBit(Pad::kCmdMercBelt1) | Pad::CommandBit(Pad::kCmdMercBelt2) |
                                   Pad::CommandBit(Pad::kCmdMercBelt3) | Pad::CommandBit(Pad::kCmdMercBelt4);
        const bool bUsesBelt = (tIntent.nPressed & kBelt) != 0;
        bool bFlip = false;
        // The release before the press: a device change can carry both in one step.
        if (Pad::IsReleased(tIntent, Pad::kCmdItemLabels)) {
            bFlip = !(bBelt || (bHeld && bUsesBelt)) && !(tIntent.nCancelled & Pad::CommandBit(Pad::kCmdItemLabels)) &&
                    tIntent.eContext != Pad::kContextMenu;
            *this = {};
        }
        if (Pad::IsDown(tIntent, Pad::kCmdItemLabels)) {
            bHeld = true;
            bBelt = bBelt || bUsesBelt;
        }
        return bFlip;
    }
};

// The game's key flips on its release too, so that Alt+Tab, which releases it as the focus goes, does not.
struct LabelKey {
    bool bHeld = false;
    bool bReleased = false;

    void Down() { bHeld = true; }
    void Up() {
        bReleased = bHeld;
        bHeld = false;
    }
    // Once a frame; true when it flips.
    bool Step(bool bFocus) {
        const bool bFlip = bReleased && bFocus;
        bReleased = false;
        bHeld = bHeld && bFocus;
        return bFlip;
    }
};

}  // namespace D2Client::Input

#endif  // !defined(_WIN32) && D2_BACKEND_POSIX
