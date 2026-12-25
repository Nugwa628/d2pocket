// Win32Posix: pure pad logic - dead zones, bindings, layers, repeats and capture.
#include "Source/StormMac/Win32Posix/Win32PosixPad.h"

#if !defined(_WIN32) && D2_BACKEND_POSIX

#include <cmath>

namespace Win32Posix::Pad {

namespace {

constexpr uint32_t kAllButtonsMask = (1u << kPadButtonCount) - 1u;
constexpr uint32_t kAxisButtonsMask =
    ButtonBit(kPadLT) | ButtonBit(kPadRT) |
    ButtonBit(kPadLeftStickUp) | ButtonBit(kPadLeftStickDown) |
    ButtonBit(kPadLeftStickLeft) | ButtonBit(kPadLeftStickRight) |
    ButtonBit(kPadRightStickUp) | ButtonBit(kPadRightStickDown) |
    ButtonBit(kPadRightStickLeft) | ButtonBit(kPadRightStickRight);
constexpr uint32_t kDigitalButtonsMask = kAllButtonsMask & ~kAxisButtonsMask;
constexpr Command kMenuDirections[4] = {kCmdMenuUp, kCmdMenuDown, kCmdMenuLeft, kCmdMenuRight};
constexpr float kReleaseShare = 0.8f;     // of the press point: a held stick or trigger lets go only below this
constexpr float kHeldAxisWeight = 1.25f;  // of the held direction's axis, so that a wobble at 45 degrees does not turn it
constexpr float kLengthSlack = 1e-4f;     // a full diagonal's length can round to just under 1

struct RepeatState {
    bool bHeld = false;
    bool bRepeating = false;
    uint64_t nAnchorMs = 0;
};

float ClampFinite(float fValue, float fMin, float fMax, float fFallback) {
    if (!std::isfinite(fValue)) {
        return fFallback;
    }
    if (fValue < fMin) {
        return fMin;
    }
    if (fValue > fMax) {
        return fMax;
    }
    return fValue;
}

void NormalizeStick(float fRawX, float fRawY, float fDeadZone, float* pfOutX, float* pfOutY) {
    if (!std::isfinite(fRawX) || !std::isfinite(fRawY)) {
        *pfOutX = 0.0f;
        *pfOutY = 0.0f;
        return;
    }
    const float fMag = std::hypot(fRawX, fRawY);
    if (!std::isfinite(fMag) || fMag <= fDeadZone || fMag <= 0.0f) {
        *pfOutX = 0.0f;
        *pfOutY = 0.0f;
        return;
    }
    float fNorm = (fMag - fDeadZone) / (1.0f - fDeadZone);
    if (fNorm > 1.0f) {
        fNorm = 1.0f;
    }
    const float fScale = fNorm / fMag;
    float fX = fRawX * fScale;
    float fY = fRawY * fScale;
    // Keep the rescaled vector's length strictly <= 1 despite float rounding.
    const float fLen = std::hypot(fX, fY);
    if (fLen > 1.0f) {
        fX /= fLen;
        fY /= fLen;
    }
    *pfOutX = (fX == 0.0f) ? 0.0f : fX;
    *pfOutY = (fY == 0.0f) ? 0.0f : fY;
}

// Whether a tilt or pull counts as down. Rest never does, however low the press point.
bool IsPast(float fValue, float fPress, bool bWas) {
    return fValue > 0.0f && fValue >= (bWas ? fPress * kReleaseShare : fPress);
}

uint32_t StickButton(float fX, float fY, float fPress, uint32_t nWas, PadButton eUp, PadButton eDown,
                     PadButton eLeft, PadButton eRight) {
    const bool bWasAcross = (nWas & (ButtonBit(eLeft) | ButtonBit(eRight))) != 0u;
    const bool bWasAlong = (nWas & (ButtonBit(eUp) | ButtonBit(eDown))) != 0u;
    const float fLength = std::hypot(fX, fY);
    if (fLength <= 0.0f || !IsPast(fLength + kLengthSlack, fPress, bWasAcross || bWasAlong)) {
        return 0u;
    }
    const float fAcross = std::fabs(fX) * (bWasAcross ? kHeldAxisWeight : 1.0f);
    const float fAlong = std::fabs(fY) * (bWasAlong ? kHeldAxisWeight : 1.0f);
    if (fAcross >= fAlong) {
        return ButtonBit(fX > 0.0f ? eRight : eLeft);
    }
    return ButtonBit(fY > 0.0f ? eDown : eUp);
}

Command FindContextBinding(const Settings& tSettings, Context eContext, Binding tBinding) {
    const Command eCmd = FindBinding(tSettings, eContext, tBinding);
    if (eCmd >= kCommandCount || ContextOf(eCmd) != eContext) {
        return kNoCommand;
    }
    return eCmd;
}

Command ResolveOnLayer(const Settings& tSettings, Context eContext, Layer eLayer, PadButton eButton) {
    if (eContext == kContextMenu) {
        eLayer = kLayerBase;
    }
    if (eLayer != kLayerBase) {
        const Command eCmd = FindContextBinding(tSettings, eContext, {eButton, eLayer});
        if (eCmd != kNoCommand) {
            return eCmd;
        }
    }
    return FindContextBinding(tSettings, eContext, {eButton, kLayerBase});
}

bool HasMenuSecond(Command eCmd) {
    return eCmd == kCmdMenuPrevTab || eCmd == kCmdMenuNextTab || eCmd == kCmdMenuUse || eCmd == kCmdMenuShift;
}

Layer LayerOfButton(const Settings& tSettings, Context eContext, PadButton eButton) {
    if (eContext != kContextGame) {
        return kLayerBase;
    }
    const Command eCmd = FindContextBinding(tSettings, kContextGame, {eButton, kLayerBase});
    if (eCmd == kCmdSecondBar) {
        return kLayerSecond;
    }
    if (eCmd == kCmdItemLabels) {
        return kLayerLabels;
    }
    return kLayerBase;
}

Layer LayerFromMask(const Settings& tSettings, Context eContext, uint32_t nMask) {
    if (eContext != kContextGame || nMask == 0u) {
        return kLayerBase;
    }
    bool bLabels = false;
    for (int i = 0; i < kPadButtonCount; ++i) {
        if ((nMask & (1u << i)) == 0u) {
            continue;
        }
        const Layer eLayer = LayerOfButton(tSettings, eContext, static_cast<PadButton>(i));
        if (eLayer == kLayerSecond) {
            return kLayerSecond;
        }
        if (eLayer == kLayerLabels) {
            bLabels = true;
        }
    }
    return bLabels ? kLayerLabels : kLayerBase;
}

PadButton FirstButtonInMask(uint32_t nMask) {
    for (int i = 0; i < kPadButtonCount; ++i) {
        if ((nMask & (1u << i)) != 0u) {
            return static_cast<PadButton>(i);
        }
    }
    return kPadNone;
}

// Resolves newly pressed buttons under the active layer while keeping held buttons on their latched command.
// nHeldLayers: buttons that give no command but still count as layer buttons.
uint64_t UpdateButtonBindings(const Settings& tSettings, Context eContext, uint32_t nActiveNow, uint32_t nActivePrev,
                              uint32_t nHeldLayers, Command aeButtonCmd[kPadButtonCount],
                              bool abButtonSecond[kPadButtonCount] = nullptr, bool bSecondCounts = false) {
    const uint32_t nNewlyDown = nActiveNow & ~nActivePrev;
    const Layer eHeldLayer = LayerFromMask(tSettings, eContext, nHeldLayers);
    uint32_t nAssigned = 0u;
    bool bSecond = eHeldLayer == kLayerSecond;
    bool bLabels = eHeldLayer == kLayerLabels;
    bool bMenuSecond = false;

    for (int i = 0; i < kPadButtonCount; ++i) {
        const uint32_t nBit = 1u << i;
        if ((nActiveNow & nBit) == 0u) {
            aeButtonCmd[i] = kNoCommand;
            if (abButtonSecond) {
                abButtonSecond[i] = false;
            }
        } else if ((nActivePrev & nBit) != 0u) {
            if (eContext == kContextGame) {
                if (aeButtonCmd[i] == kCmdSecondBar) {
                    bSecond = true;
                } else if (aeButtonCmd[i] == kCmdItemLabels) {
                    bLabels = true;
                }
            } else if (aeButtonCmd[i] == kCmdMenuSecond) {
                bMenuSecond = true;
            }
        }
    }

    // Resolve newly pressed layer buttons first so a layer + action pressed in the same step uses the layer.
    if (eContext == kContextMenu && nNewlyDown != 0u) {
        for (int i = 0; i < kPadButtonCount; ++i) {
            const uint32_t nBit = 1u << i;
            if ((nNewlyDown & nBit) == 0u) {
                continue;
            }
            if (FindContextBinding(tSettings, kContextMenu, {static_cast<PadButton>(i), kLayerBase}) == kCmdMenuSecond) {
                aeButtonCmd[i] = kCmdMenuSecond;
                if (abButtonSecond) {
                    abButtonSecond[i] = false;
                }
                nAssigned |= nBit;
                bMenuSecond = true;
            }
        }
    }
    if (eContext == kContextGame && nNewlyDown != 0u) {
        for (int i = 0; i < kPadButtonCount; ++i) {
            const uint32_t nBit = 1u << i;
            if ((nNewlyDown & nBit) == 0u) {
                continue;
            }
            // The labels were held first and this button has a command of its own there.
            if (bLabels && !bSecond &&
                FindContextBinding(tSettings, kContextGame, {static_cast<PadButton>(i), kLayerLabels}) != kNoCommand) {
                continue;
            }
            if (FindContextBinding(tSettings, kContextGame, {static_cast<PadButton>(i), kLayerBase}) == kCmdSecondBar) {
                aeButtonCmd[i] = kCmdSecondBar;
                nAssigned |= nBit;
                bSecond = true;
            }
        }
        if (!bSecond) {
            for (int i = 0; i < kPadButtonCount; ++i) {
                const uint32_t nBit = 1u << i;
                if ((nNewlyDown & nBit) == 0u || (nAssigned & nBit) != 0u) {
                    continue;
                }
                if (FindContextBinding(tSettings, kContextGame, {static_cast<PadButton>(i), kLayerBase}) ==
                    kCmdItemLabels) {
                    aeButtonCmd[i] = kCmdItemLabels;
                    nAssigned |= nBit;
                    bLabels = true;
                }
            }
        }
    }

    const Layer eLayer = (eContext != kContextGame) ? kLayerBase
                         : bSecond                  ? kLayerSecond
                         : bLabels                  ? kLayerLabels
                                                    : kLayerBase;

    uint64_t nPressedByButton = 0u;
    for (int i = 0; i < kPadButtonCount; ++i) {
        const uint32_t nBit = 1u << i;
        if ((nNewlyDown & nBit) == 0u) {
            continue;
        }
        if ((nAssigned & nBit) == 0u) {
            aeButtonCmd[i] = ResolveOnLayer(tSettings, eContext, eLayer, static_cast<PadButton>(i));
            if (abButtonSecond) {
                abButtonSecond[i] = bSecondCounts && eContext == kContextMenu && bMenuSecond && HasMenuSecond(aeButtonCmd[i]);
            }
        }
        if (aeButtonCmd[i] != kNoCommand) {
            nPressedByButton |= CommandBit(aeButtonCmd[i]);
        }
    }
    return nPressedByButton;
}

float FiniteAxis(float fValue) {
    return std::isfinite(fValue) ? fValue : 0.0f;
}

}  // namespace

struct PadLogic {
    bool bHasContext = false;
    Context eContext = kContextMenu;
    uint32_t nPrevButtons = 0u;
    uint32_t nActiveButtons = 0u;
    uint32_t nBlockedButtons = 0u;
    Command aeButtonCmd[kPadButtonCount];
    bool abButtonSecond[kPadButtonCount];
    Command aeOtherButtonCmd[kPadButtonCount];
    uint64_t nDown = 0u;
    uint64_t nPendingRelease = 0u;
    uint64_t nSecondDown = 0u;
    uint64_t nPendingSecondRelease = 0u;
    RepeatState atRepeats[4];

    PadLogic() {
        ClearButtonCommands();
    }

    void ClearButtonCommands() {
        for (int i = 0; i < kPadButtonCount; ++i) {
            aeButtonCmd[i] = kNoCommand;
            abButtonSecond[i] = false;
            aeOtherButtonCmd[i] = kNoCommand;
        }
    }

    void ClearRepeats() {
        for (int i = 0; i < (int)(sizeof(atRepeats) / sizeof(atRepeats[0])); ++i) {
            atRepeats[i] = {};
        }
    }
};

PadLogic* CreatePadLogic() {
    return new PadLogic;
}

void DestroyPadLogic(PadLogic* pLogic) {
    delete pLogic;
}

void NormalizePad(const PadRaw& tRaw, const Settings& tSettings, PadState* pState, uint32_t nWas) {
    if (!pState) {
        return;
    }
    *pState = {};
    if (!tRaw.bConnected) {
        return;
    }

    const float fLeftDeadZone = ClampFinite(tSettings.fLeftDeadZone, 0.0f, 0.9f, 0.2f);
    const float fRightDeadZone = ClampFinite(tSettings.fRightDeadZone, 0.0f, 0.9f, 0.2f);
    const float fTriggerPoint = ClampFinite(tSettings.fTriggerPoint, 0.0f, 1.0f, 0.5f);
    const float fStickPress = ClampFinite(tSettings.fStickPress, 0.0f, 1.0f, 0.5f);

    pState->bConnected = true;
    NormalizeStick(tRaw.afAxes[kAxisLeftX], tRaw.afAxes[kAxisLeftY], fLeftDeadZone, &pState->fLeftX, &pState->fLeftY);
    NormalizeStick(tRaw.afAxes[kAxisRightX], tRaw.afAxes[kAxisRightY], fRightDeadZone, &pState->fRightX,
                   &pState->fRightY);
    pState->fLeftTrigger = ClampFinite(tRaw.afAxes[kAxisLeftTrigger], 0.0f, 1.0f, 0.0f);
    pState->fRightTrigger = ClampFinite(tRaw.afAxes[kAxisRightTrigger], 0.0f, 1.0f, 0.0f);

    uint32_t nButtons = tRaw.nButtons & kDigitalButtonsMask;
    if (IsPast(pState->fLeftTrigger, fTriggerPoint, (nWas & ButtonBit(kPadLT)) != 0u)) {
        nButtons |= ButtonBit(kPadLT);
    }
    if (IsPast(pState->fRightTrigger, fTriggerPoint, (nWas & ButtonBit(kPadRT)) != 0u)) {
        nButtons |= ButtonBit(kPadRT);
    }
    nButtons |= StickButton(pState->fLeftX, pState->fLeftY, fStickPress, nWas, kPadLeftStickUp, kPadLeftStickDown,
                            kPadLeftStickLeft, kPadLeftStickRight);
    nButtons |= StickButton(pState->fRightX, pState->fRightY, fStickPress, nWas, kPadRightStickUp, kPadRightStickDown,
                            kPadRightStickLeft, kPadRightStickRight);
    pState->nButtons = nButtons;
}

void StepPadLogic(PadLogic* pLogic, const PadState& tState, const Settings& tSettings, Context eContext, uint64_t nNowMs,
                  Intent* pIntent, bool bMenuSecond) {
    if (!pIntent) {
        return;
    }
    *pIntent = {};
    pIntent->eDevice = kDevicePad;
    pIntent->eContext = eContext;
    if (!pLogic) {
        return;
    }

    if (!tState.bConnected) {
        pIntent->nReleased = pLogic->nPendingRelease | pLogic->nDown;
        pIntent->nCancelled = pIntent->nReleased;
        pIntent->nSecondReleased = pLogic->nPendingSecondRelease | pLogic->nSecondDown;
        pLogic->nPendingRelease = 0u;
        pLogic->nDown = 0u;
        pLogic->nPendingSecondRelease = 0u;
        pLogic->nSecondDown = 0u;
        pLogic->nPrevButtons = 0u;
        pLogic->nActiveButtons = 0u;
        pLogic->nBlockedButtons = 0u;
        pLogic->ClearButtonCommands();
        pLogic->ClearRepeats();
        pLogic->eContext = eContext;
        pLogic->bHasContext = true;
        return;
    }

    if (!pLogic->bHasContext) {
        pLogic->eContext = eContext;
        pLogic->bHasContext = true;
    } else if (pLogic->eContext != eContext) {
        pLogic->nPendingRelease |= pLogic->nDown;
        pLogic->nDown = 0u;
        pLogic->nPendingSecondRelease |= pLogic->nSecondDown;
        pLogic->nSecondDown = 0u;
        pLogic->nBlockedButtons |= pLogic->nPrevButtons;
        pLogic->nActiveButtons = 0u;
        pLogic->ClearButtonCommands();
        pLogic->ClearRepeats();
        pLogic->eContext = eContext;
    }

    const uint32_t nButtons = tState.nButtons & kAllButtonsMask;
    pLogic->nBlockedButtons &= nButtons;

    const uint32_t nActiveNow = nButtons & ~pLogic->nBlockedButtons;
    const uint32_t nActivePrev = pLogic->nActiveButtons;

    UpdateButtonBindings(tSettings, eContext, nActiveNow, nActivePrev, 0u, pLogic->aeButtonCmd, pLogic->abButtonSecond, bMenuSecond);

    const Context eOther = (eContext == kContextGame) ? kContextMenu : kContextGame;
    // LT+View opens the skill list; with LT still down since then, a skill button must assign the second bar's slot.
    const uint64_t nPressedOther = UpdateButtonBindings(tSettings, eOther, nActiveNow, nActivePrev, pLogic->nBlockedButtons,
                                                        pLogic->aeOtherButtonCmd);

    uint64_t nDown = 0u;
    uint64_t nSecondDown = 0u;
    for (int i = 0; i < kPadButtonCount; ++i) {
        if (pLogic->aeButtonCmd[i] != kNoCommand) {
            if (pLogic->abButtonSecond[i]) {
                nSecondDown |= CommandBit(pLogic->aeButtonCmd[i]);
            } else {
                nDown |= CommandBit(pLogic->aeButtonCmd[i]);
            }
        }
    }

    const uint64_t nPrevDown = pLogic->nDown;
    uint64_t nPressed = nDown & ~nPrevDown;
    const uint64_t nCancelled = pLogic->nPendingRelease;
    const uint64_t nReleased = nCancelled | (nPrevDown & ~nDown);
    pLogic->nPendingRelease = 0u;

    const uint64_t nPrevSecondDown = pLogic->nSecondDown;
    const uint64_t nSecondPressed = nSecondDown & ~nPrevSecondDown;
    const uint64_t nSecondReleased = pLogic->nPendingSecondRelease | (nPrevSecondDown & ~nSecondDown);
    pLogic->nPendingSecondRelease = 0u;

    const uint64_t nDelayMs = tSettings.nRepeatDelayMs;
    const uint64_t nIntervalMs = tSettings.nRepeatIntervalMs;
    for (int i = 0; i < (int)(sizeof(kMenuDirections) / sizeof(kMenuDirections[0])); ++i) {
        const uint64_t nBit = CommandBit(kMenuDirections[i]);
        const bool bNow = (nDown & nBit) != 0u;
        const bool bWas = (nPrevDown & nBit) != 0u;
        RepeatState& tRepeat = pLogic->atRepeats[i];
        if (!bNow) {
            tRepeat = {};
        } else if (!bWas || !tRepeat.bHeld) {
            tRepeat.bHeld = true;
            tRepeat.bRepeating = false;
            tRepeat.nAnchorMs = nNowMs;
        } else {
            const uint64_t nElapsed = (nNowMs >= tRepeat.nAnchorMs) ? (nNowMs - tRepeat.nAnchorMs) : 0u;
            if (!tRepeat.bRepeating) {
                if (nElapsed >= nDelayMs) {
                    nPressed |= nBit;
                    tRepeat.bRepeating = true;
                    tRepeat.nAnchorMs = nNowMs;
                }
            } else if (nElapsed >= nIntervalMs) {
                nPressed |= nBit;
                // Preserve phase across minor frame jitter, but drop backlog after a long stall.
                tRepeat.nAnchorMs = (nElapsed < 2u * nIntervalMs) ? (tRepeat.nAnchorMs + nIntervalMs) : nNowMs;
            }
        }
    }

    pLogic->nPrevButtons = nButtons;
    pLogic->nActiveButtons = nActiveNow;
    pLogic->nDown = nDown;
    pLogic->nSecondDown = nSecondDown;

    const float fLeftX = FiniteAxis(tState.fLeftX);
    const float fLeftY = FiniteAxis(tState.fLeftY);
    const float fRightX = FiniteAxis(tState.fRightX);
    const float fRightY = FiniteAxis(tState.fRightY);
    if (tSettings.bSwapSticks) {
        pIntent->fMoveX = fRightX;
        pIntent->fMoveY = fRightY;
        pIntent->fAimX = fLeftX;
        pIntent->fAimY = fLeftY;
    } else {
        pIntent->fMoveX = fLeftX;
        pIntent->fMoveY = fLeftY;
        pIntent->fAimX = fRightX;
        pIntent->fAimY = fRightY;
    }
    pIntent->nDown = nDown;
    pIntent->nPressed = nPressed;
    pIntent->nReleased = nReleased;
    pIntent->nCancelled = nCancelled;
    pIntent->nPressedOther = nPressedOther;
    pIntent->nSecondDown = nSecondDown;
    pIntent->nSecondPressed = nSecondPressed;
    pIntent->nSecondReleased = nSecondReleased;
}

void ResetPadLogic(PadLogic* pLogic) {
    if (!pLogic) {
        return;
    }
    pLogic->nPendingRelease |= pLogic->nDown;
    pLogic->nDown = 0u;
    pLogic->nPendingSecondRelease |= pLogic->nSecondDown;
    pLogic->nSecondDown = 0u;
    pLogic->nBlockedButtons |= pLogic->nPrevButtons;
    pLogic->nActiveButtons = 0u;
    pLogic->ClearButtonCommands();
    pLogic->ClearRepeats();
}

CaptureResult StepCapture(CaptureState* pCapture, const PadState& tState, const Settings& tSettings, Context eContext,
                          Binding* pBinding) {
    if (!pCapture) {
        return kCaptureCancelled;
    }
    if (!tState.bConnected) {
        return kCaptureCancelled;
    }

    const uint32_t nButtons = tState.nButtons & kAllButtonsMask;
    if (!pCapture->bArmed) {
        if (nButtons == 0u) {
            pCapture->bArmed = true;
            pCapture->nHeld = 0u;
        }
        return kCaptureWaiting;
    }

    uint32_t nLayerMask = 0u;
    if (eContext == kContextGame) {
        for (int i = 0; i < kPadButtonCount; ++i) {
            if (LayerOfButton(tSettings, eContext, static_cast<PadButton>(i)) != kLayerBase) {
                nLayerMask |= (1u << i);
            }
        }
    }

    const uint32_t nNonLayerDown = nButtons & ~nLayerMask;
    const uint32_t nLayerDown = nButtons & nLayerMask;

    if (nNonLayerDown != 0u) {
        if (pBinding) {
            pBinding->eButton = FirstButtonInMask(nNonLayerDown);
            pBinding->eLayer = LayerFromMask(tSettings, eContext, nLayerDown);
        }
        pCapture->nHeld = nLayerDown;
        return kCaptureDone;
    }

    const uint32_t nReleasedLayer = pCapture->nHeld & ~nLayerDown;
    pCapture->nHeld = nLayerDown;
    if (nReleasedLayer != 0u) {
        if (pBinding) {
            pBinding->eButton = FirstButtonInMask(nReleasedLayer);
            pBinding->eLayer = LayerFromMask(tSettings, eContext, nLayerDown);
        }
        return kCaptureDone;
    }

    return kCaptureWaiting;
}

}  // namespace Win32Posix::Pad

#endif  // !defined(_WIN32) && D2_BACKEND_POSIX
