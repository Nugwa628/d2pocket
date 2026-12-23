// The panels under the pad: the places the pointer jumps to, and the button hints.
#include "Source/D2Client/Input/PadGame.h"

#if !defined(_WIN32) && D2_BACKEND_POSIX

namespace D2Client::Input {

void StepPanels(const Pad::Intent& tIntent, uint64_t nNowMs) {
    // The panels' own snap items are still to come; without them the D-pad moves the pointer in steps.
    Pad::MenuView tView = {};
    tView.szName = "panel";
    tView.eDpad = Pad::kDpadSnap;
    tView.nCurrentTab = -1;
    Pad::StepMenu(tIntent, tView, nNowMs);
}

int ListPanelItems(Pad::SnapItem* pItems, int nMax) {
    return 0;
}

int ListGameHints(Pad::Hint* pHints, int nMax) {
    return 0;
}

}  // namespace D2Client::Input

#endif  // !defined(_WIN32) && D2_BACKEND_POSIX
