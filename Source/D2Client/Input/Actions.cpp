// Walking, skills, belt and panel keys from the pad and the touch controls.
#include "Source/D2Client/Input/PadGame.h"

#if !defined(_WIN32) && D2_BACKEND_POSIX

namespace D2Client::Input {

void StepActions(const Pad::Intent& tIntent, uint32_t nTick, bool bNewTick) {
}

void ReleaseActions() {
}

}  // namespace D2Client::Input

#endif  // !defined(_WIN32) && D2_BACKEND_POSIX
