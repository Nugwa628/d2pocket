// When a press of the label button or of the game's Alt key flips the item labels, and what they show then: no game header here.
#pragma once

#if !defined(_WIN32) && D2_BACKEND_POSIX

#include "Source/StormMac/Win32Posix/Win32PosixPad.h"

namespace D2Client::Input {

// kCmdItemLabels flips on its release, unless another button was pressed with it, a panel took it away or it was cancelled.
struct LabelButton {
    bool bHeld = false;
    bool bUsed = false;

    // One frame's intent; true when it flips.
    bool Step(const ::Win32Posix::Pad::Intent& tIntent) {
        namespace Pad = ::Win32Posix::Pad;
        constexpr uint64_t kOthers = (Pad::CommandBit(Pad::kFirstMenuCommand) - 1) & ~Pad::CommandBit(Pad::kCmdItemLabels);
        const bool bOther = (tIntent.nPressed & kOthers) != 0;
        bool bFlip = false;
        // The release before the press: a device change can carry both in one step.
        if (Pad::IsReleased(tIntent, Pad::kCmdItemLabels)) {
            bFlip = !(bUsed || (bHeld && bOther)) && !(tIntent.nCancelled & Pad::CommandBit(Pad::kCmdItemLabels)) &&
                    tIntent.eContext != Pad::kContextMenu;
            *this = {};
        }
        if (Pad::IsDown(tIntent, Pad::kCmdItemLabels)) {
            bHeld = true;
            bUsed = bUsed || bOther;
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

constexpr uint64_t kAllLabelsMs = 10000;
constexpr uint64_t kShortPressMs = 300;  // with the names on Hold: a longer one was a hold

// What the names show and for how long: each press goes on from filtered to all, off and filtered. On Hold only a short press counts, and off is the rest.
struct LabelSteps {
    struct Input {
        bool bPress;   // LabelButton or LabelKey flips
        bool bHeld;    // either is down
        bool bAlways;  // Settings::bLabelToggle
        bool bFilter;  // a loot filter is on
        bool bAlive;   // in a game, and not dead
        uint64_t nNowMs;
    };
    bool bWasHoldMode = false;
    bool bAll = false;
    uint64_t nAllEndMs = 0;
    bool bWasHeld = false;
    uint64_t nHeldSinceMs = 0;

    // One frame. *pbShown is Settings::bLabelsShown.
    ::Win32Posix::Pad::LabelsState Step(const Input& tInput, bool* pbShown) {
        namespace Pad = ::Win32Posix::Pad;
        bAll = bAll && tInput.nNowMs < nAllEndMs && tInput.bAlways != bWasHoldMode;
        const bool bWasAll = bAll;
        if (!tInput.bAlways) {
            const bool bShort = tInput.bPress && (!bWasHeld || tInput.nNowMs - nHeldSinceMs < kShortPressMs);
            bAll = bAll != bShort;
        } else if (!*pbShown) {
            *pbShown = tInput.bPress || bWasHoldMode;  // chosen in the options again, the names come back
        } else if (tInput.bPress) {
            *pbShown = tInput.bFilter && !bAll;
            bAll = *pbShown;
        }
        if (bAll && !bWasAll) {
            nAllEndMs = tInput.nNowMs + kAllLabelsMs;
        }
        bAll = bAll && tInput.bFilter && tInput.bAlive;
        if (tInput.bHeld && (!bWasHeld || tInput.bPress)) {
            nHeldSinceMs = tInput.nNowMs;
        }
        bWasHeld = tInput.bHeld;
        bWasHoldMode = !tInput.bAlways;
        return bAll ? Pad::kLabelsAll : (tInput.bAlways ? *pbShown : tInput.bHeld) ? Pad::kLabelsFiltered : Pad::kLabelsOff;
    }
};

}  // namespace D2Client::Input

#endif  // !defined(_WIN32) && D2_BACKEND_POSIX
