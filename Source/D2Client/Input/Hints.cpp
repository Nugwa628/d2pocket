// The button hints in a game: what the pad's buttons do now, beside what the game draws.
#include "Source/D2Client/Input/PadGame.h"

#if !defined(_WIN32) && D2_BACKEND_POSIX

namespace D2Client::Input {

int ListGameHints(Pad::Hint* pHints, int nMax) {
    return 0;
}

void StepHints(bool bPlaying) {
    Pad::Hint aHints[Pad::kMaxHints];
    Pad::SetHints(aHints, bPlaying ? ListGameHints(aHints, Pad::kMaxHints) : 0);
}

}  // namespace D2Client::Input

#endif  // !defined(_WIN32) && D2_BACKEND_POSIX
