// The waypoint panel and the quest log under the pad: rows, quests and act tabs.
#include "Source/D2Client/Input/PanelTravel.h"

#if !defined(_WIN32) && D2_BACKEND_POSIX

namespace D2Client::Input {

void AddTravel(PanelList*) {
}

uint64_t TravelKey() {
    return 0;
}

bool StepTravelTab(int) {
    return false;
}

}  // namespace D2Client::Input

#endif  // !defined(_WIN32) && D2_BACKEND_POSIX
