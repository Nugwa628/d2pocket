// Players 1-8 from the options (Settings::nPlayers), as /players sets it. Until it is filled in, the game keeps the last typed one.
#include "Source/D2Client/Input/PadGame.h"

#if !defined(_WIN32) && D2_BACKEND_POSIX

namespace D2Client::Input {

void StartPlayersOption() {}

void StepPlayersOption(bool bPlaying) {
    (void)bPlaying;
}

}  // namespace D2Client::Input

#endif  // !defined(_WIN32) && D2_BACKEND_POSIX
