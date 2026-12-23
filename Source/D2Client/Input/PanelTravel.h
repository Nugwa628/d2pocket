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

// ---- at the end of the panels' own files; they read only, and answer as the click code there tests ----

namespace D2Client::UI::Waypoint {
// The rows of the open act's page where a click does nothing: waypoints not active yet, and the one of the place the character is in. kSnapRow, nId as
// in PadListWaypoints, which has the others. At most nMax; how many.
int PadListClosedWaypoints(::Win32Posix::Pad::SnapItem* pItems, int nMax);
// The row of the place the character is in, -1 when the open page has none.
int PadGetWaypointHere();
}  // namespace D2Client::UI::Waypoint

namespace D2Client::UI::QuestLog {
// The open act's quests (kSnapOther, nId as the click code counts them), the act tabs that open (kSnapTab), the close button (kSnapButton, nId 0) and the
// one that plays the quest's speech again (nId 1). At most nMax; how many, 0 while the log is closed.
int PadListQuestLog(::Win32Posix::Pad::SnapItem* pItems, int nMax);
// The open act tab's nId, -1 while the log is closed.
int PadGetQuestLogTab();
// The nId of the quest whose text is shown, -1 for none.
int PadGetShownQuest();
}  // namespace D2Client::UI::QuestLog

#endif  // !defined(_WIN32) && D2_BACKEND_POSIX
