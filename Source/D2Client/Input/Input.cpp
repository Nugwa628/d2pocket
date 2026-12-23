// The controller and touch input's one call a frame, and the choice between game and menu.
#include "Source/D2Client/Input/PadGame.h"

#if !defined(_WIN32) && D2_BACKEND_POSIX

namespace D2Client::Input {

void Frame() {
    PadTestCall();
}

Pad::Context GetContext() {
    return Pad::kContextGame;
}

bool IsTextEntryActive() {
    return false;
}

}  // namespace D2Client::Input

#endif  // !defined(_WIN32) && D2_BACKEND_POSIX
