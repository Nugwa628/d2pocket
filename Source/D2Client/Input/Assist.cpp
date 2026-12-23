// Item labels and automatic gold pickup.
#include "Source/D2Client/Input/PadGame.h"

#if !defined(_WIN32) && D2_BACKEND_POSIX

namespace D2Client::Input {

void StepLabels(const Pad::Intent& tIntent) {
}

bool AreLabelsShown() {
    return false;
}

void StepAutoGold(uint32_t nTick, bool bBusy) {
}

}  // namespace D2Client::Input

#endif  // !defined(_WIN32) && D2_BACKEND_POSIX
