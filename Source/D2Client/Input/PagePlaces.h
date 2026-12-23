// The places of the panels without items, as their own click code tests them; each function stands at the end of its panel's file and reads only.
#pragma once

#include "Source/D2Headers/d2_platform.h"

#if !defined(_WIN32) && D2_BACKEND_POSIX

#include "Source/StormMac/Win32Posix/Win32PosixPad.h"

// Each writes at most nMax items and returns how many: 0 when its panel is not open.

namespace D2Client::UI::ui {
// The character sheet's + buttons while points are left (kSnapOther, nId: the stat), and its close button (kSnapButton, nId 0).
int PadListStatScreen(::Win32Posix::Pad::SnapItem* pItems, int nMax);
// The key configuration's buttons (kSnapButton, nId 0 cancel, 1 default, 2 accept).
int PadListKeyConfig(::Win32Posix::Pad::SnapItem* pItems, int nMax);
// The next key or click, whatever it is, goes to the chosen command.
BOOL PadIsBindingKey();
BOOL PadIsLastConfigRow();
}  // namespace D2Client::UI::ui

namespace D2Client::UI::Party {
// The close button first (kSnapButton, nId 0), the one that leaves the party (1), and each player's buttons (kSnapOther, nId: 0 party,
// 1 hostile, 2 loot, 3 listen, 4 mute).
int PadListParty(::Win32Posix::Pad::SnapItem* pItems, int nMax);
}  // namespace D2Client::UI::Party

#endif  // !defined(_WIN32) && D2_BACKEND_POSIX
