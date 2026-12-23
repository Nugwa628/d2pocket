// The places of the panels without items, as their own click code tests them; each function stands at the end of its panel's file and reads only.
#pragma once

#include "Source/D2Headers/d2_platform.h"

#if !defined(_WIN32) && D2_BACKEND_POSIX

#include "Source/StormMac/Win32Posix/Win32PosixPad.h"

// Each writes at most nMax items and returns how many: 0 when its panel is not open.

namespace D2Client::UI::ui {
// The character sheet's + buttons while points are left (kSnapOther, nId: the stat), and its close button (kSnapButton, nId 0).
int PadListStatScreen(::Win32Posix::Pad::SnapItem* pItems, int nMax);
}  // namespace D2Client::UI::ui

#endif  // !defined(_WIN32) && D2_BACKEND_POSIX
