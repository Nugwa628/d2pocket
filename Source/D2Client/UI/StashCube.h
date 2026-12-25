// The Horadric Cube below the stacks, on Gems, Materials and Runes.
#pragma once

#include "Source/D2Headers/d2_platform.h"

#if !defined(_WIN32) && D2_BACKEND_POSIX

#include "Source/D2Client/UI/StashTabs.h"

struct D2GridScreenCoordinates;

namespace D2Client::UI::StashCube {

bool HasCube();
bool IsShown();
::Win32Posix::Pad::PadRect GridRect();
D2GridScreenCoordinates Grid();
void Draw();
int ListTargets(StashTabs::Target* pTargets, int nMax);
bool Click(int nX, int nY, ::Win32Posix::Pad::PointerButton eButton, bool bDown);
void Transmute();
void NoteOpen(bool bOpen);
void CancelPress();

}  // namespace D2Client::UI::StashCube

#endif  // !defined(_WIN32) && D2_BACKEND_POSIX
