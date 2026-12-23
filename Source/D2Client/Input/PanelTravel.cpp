// The waypoint panel and the quest log under the pad: rows, quests and act tabs.
#include "Source/D2Client/Input/PanelTravel.h"

#if !defined(_WIN32) && D2_BACKEND_POSIX

#include "Source/D2Client/Input/PadGame.h"
#include "Source/D2Client/UI/ui.h"
#include "Source/D2Headers/d2_enums.h"

namespace D2Client::Input {

namespace {

// The open act tab of the panel that is open, -1 when neither is.
int OpenTab() {
    const int nTab = UI::Waypoint::PadGetWaypointTab();
    return nTab != -1 ? nTab : UI::QuestLog::PadGetQuestLogTab();
}

int FindPlace(const PanelList& tList, int iStart, Pad::SnapGroup eGroup, int nId) {
    for (int i = iStart; i < tList.nItems; i++) {
        if (tList.aItems[i].eGroup == eGroup && tList.aItems[i].nId == nId) {
            return i;
        }
    }
    return -1;
}

}  // namespace

// The waypoint opens on the row of the place the character is in and the log on the quest it shows or its first;
// without one, on the open tab. A click on any of these commits to nothing.
void AddTravel(PanelList* pList) {
    const int iStart = pList->nItems;
    int iFirst = -1;
    if (UI::ui::GetUIFlag(UI_WAYPOINT)) {
        pList->nItems += UI::Waypoint::PadListWaypoints(pList->aItems + pList->nItems, Pad::kMaxSnapItems - pList->nItems);
        pList->nItems += UI::Waypoint::PadListClosedWaypoints(pList->aItems + pList->nItems, Pad::kMaxSnapItems - pList->nItems);
        iFirst = FindPlace(*pList, iStart, Pad::kSnapRow, UI::Waypoint::PadGetWaypointHere());
    } else if (UI::ui::GetUIFlag(UI_QUESTSCREEN)) {
        pList->nItems += UI::QuestLog::PadListQuestLog(pList->aItems + pList->nItems, Pad::kMaxSnapItems - pList->nItems);
        iFirst = FindPlace(*pList, iStart, Pad::kSnapOther, UI::QuestLog::PadGetShownQuest());
        iFirst = iFirst >= 0 ? iFirst : FindPlace(*pList, iStart, Pad::kSnapOther, 0);
    }
    if (pList->iFirst < 0) {
        pList->iFirst = iFirst >= 0 ? iFirst : FindPlace(*pList, iStart, Pad::kSnapTab, OpenTab());
    }
}

uint64_t TravelKey() {
    const int nTab = OpenTab();
    return nTab == -1 ? 0 : static_cast<uint64_t>(nTab) + (UI::ui::GetUIFlag(UI_WAYPOINT) ? 0x10 : 0x20);
}

// By a click on the tab, as the mouse does it.
bool StepTravelTab(int nStep) {
    PanelList tList;
    tList.nItems = 0;
    tList.iFirst = -1;
    AddTravel(&tList);
    const int iTab = FindPlace(tList, 0, Pad::kSnapTab, OpenTab() + nStep);
    if (iTab < 0) {
        return false;
    }
    const Pad::PadRect& rc = tList.aItems[iTab].rc;
    Pad::ClickAt(Pad::kPointerLeft, static_cast<float>(rc.nLeft + rc.nRight) * 0.5f, static_cast<float>(rc.nTop + rc.nBottom) * 0.5f);
    return true;
}

}  // namespace D2Client::Input

#endif  // !defined(_WIN32) && D2_BACKEND_POSIX
