// The waypoint panel and the quest log under the pad: their places for PanelPages.cpp, and what their own files say about them.
#pragma once

#include "Source/D2Headers/d2_platform.h"

#if !defined(_WIN32) && D2_BACKEND_POSIX

#include "Source/D2Client/Input/PanelPages.h"

namespace D2Client::Input {

// The places of the waypoint panel and the quest log; sets iFirst if it is still < 0.
void AddTravel(PanelList* pList);
// Another number for each open tab of the two; 0 when neither is open.
uint64_t TravelKey();
// LB (-1) and RB (+1): opens the next act tab; false when there is none that way.
bool StepTravelTab(int nStep);

}  // namespace D2Client::Input

#endif  // !defined(_WIN32) && D2_BACKEND_POSIX
