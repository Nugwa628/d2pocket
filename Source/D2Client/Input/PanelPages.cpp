// The panels without items under the pad: character sheet, skills, quests, waypoint, text and the like.
#include "Source/D2Client/Input/PanelPages.h"

#if !defined(_WIN32) && D2_BACKEND_POSIX

namespace D2Client::Input {

namespace Pad = ::Win32Posix::Pad;

void AddPages(PanelList*) {
}

void StepPages(Pad::Intent*, const PanelList&, bool, Pad::MenuView*, uint64_t) {
}

uint64_t PageKey() {
    return 0;
}

void LeavePages() {
}

}  // namespace D2Client::Input

#endif  // !defined(_WIN32) && D2_BACKEND_POSIX
