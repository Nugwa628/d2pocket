// The game's side of touch input: fingers in the world, the remapping screen, the screen keyboard for the chat line, skills assigned by touch.
#include "Source/D2Client/Input/PadGame.h"

#if !defined(_WIN32) && D2_BACKEND_POSIX

namespace D2Client::Input {

void StepTouch(Pad::Intent* pIntent, bool bPlaying, uint64_t nNowMs) {
}

bool StepRemapping(const Pad::Intent& tIntent, bool bPlaying, uint64_t nNowMs) {
    return false;
}

void StepTextEntry(bool bPlaying) {
}

bool AssignSlotByTouch(const Pad::Intent& tIntent) {
    return false;
}

}  // namespace D2Client::Input

#endif  // !defined(_WIN32) && D2_BACKEND_POSIX
