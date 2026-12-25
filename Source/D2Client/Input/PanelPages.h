// The places of the open panels, which PanelSnap.cpp lists and steps, and the panels without items (PanelPages.cpp).
#pragma once

#include "Source/D2Headers/d2_platform.h"

#if !defined(_WIN32) && D2_BACKEND_POSIX

#include "Source/StormMac/Win32Posix/Win32PosixPad.h"

namespace D2Client::Input {

struct PanelList {
    ::Win32Posix::Pad::SnapItem aItems[::Win32Posix::Pad::kMaxSnapItems];
    int nItems;
    int iFirst;  // where the pointer goes when the panel opens, -1 for nowhere
    int iOffer;  // the same for the player's side of the trade screen, -1 without it
};

// ---- PanelSnap.cpp ----

void Add(PanelList* pList, const ::Win32Posix::Pad::PadRect& rc, ::Win32Posix::Pad::SnapGroup eGroup, int nId);
// To a place in the game's picture; the game's own cursor goes along.
void MovePointer(float fX, float fY);
// To the middle of a place.
void PointAt(const ::Win32Posix::Pad::PadRect& rc);
void PointAt(const PanelList& tList, int iItem);

// ---- PanelPages.cpp ----

// The places of the panels without items; sets iFirst if it is still < 0.
void AddPages(PanelList* pList);
// Another number for each page of these panels: the open tabs (not with bTabs false), and whether stat and skill points are left.
uint64_t PageKey(bool bTabs = true);
// Before Pad::StepMenu: may take presses out of the intent and set the view's tabs.
void StepPages(::Win32Posix::Pad::Intent* pIntent, const PanelList& tList, bool bHandBusy, ::Win32Posix::Pad::MenuView* pView, uint64_t nNowMs);
// Whenever no panel is stepped: what is kept between two steps is over.
void LeavePages();

}  // namespace D2Client::Input

#endif  // !defined(_WIN32) && D2_BACKEND_POSIX
