// The Horadric Cube below the stacks (StashCube.h). Empty until package 9: it is not there.
#include "Source/D2Client/UI/StashCube.h"

#if !defined(_WIN32) && D2_BACKEND_POSIX

namespace D2Client::UI::StashCube {

bool IsShown() { return false; }
void Draw() {}
int ListTargets(StashTabs::Target*, int) { return 0; }
bool Click(int, int, ::Win32Posix::Pad::PointerButton, bool) { return false; }
void Transmute() {}

}  // namespace D2Client::UI::StashCube

#endif  // !defined(_WIN32) && D2_BACKEND_POSIX
