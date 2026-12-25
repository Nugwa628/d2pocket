// The Horadric Cube below the stacks, on Gems, Materials and Runes. Ours, not reconstructed. The bodies are package 9's.
// Called by StashTabs.cpp alone, on the main thread, while one of these three tabs is open; rectangles are in game pixels.
#pragma once

#include "Source/D2Headers/d2_platform.h"

#if !defined(_WIN32) && D2_BACKEND_POSIX

#include "Source/D2Client/UI/StashTabs.h"

namespace D2Client::UI::StashCube {

// Whether it is there: the character has a cube in the bag or in Personal, and the cube's grid is 3x4. In Median it is 10x8, and
// StashTabs has a button instead.
bool IsShown();
void Draw();
// Adds the grid and Transmute to the list; how many.
int ListTargets(StashTabs::Target* pTargets, int nMax);
// A mouse button on it. True when it was used.
bool Click(int nX, int nY, ::Win32Posix::Pad::PointerButton eButton, bool bDown);
void Transmute();

}  // namespace D2Client::UI::StashCube

#endif  // !defined(_WIN32) && D2_BACKEND_POSIX
