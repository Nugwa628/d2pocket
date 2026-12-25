// The bigger stash on the screen (StashTabs.h). Empty until package 5: it is never shown, and the original panel stays.
#include "Source/D2Client/UI/StashTabs.h"

#if !defined(_WIN32) && D2_BACKEND_POSIX

namespace D2Client::UI::StashTabs {

bool IsShown() { return false; }
StashWire::Tab CurrentTab() { return StashWire::kTabPersonal; }
int CurrentPage() { return 0; }
StashWire::Text ClosedReason() { return StashWire::kTextNone; }
int ListTabs(StashWire::Tab (&)[StashWire::kTabCount]) { return 0; }

bool OpenTab(StashWire::Tab, int) { return false; }
bool StepTab(int) { return false; }
bool StepPage(int) { return false; }

int ListTargets(Target*, int) { return 0; }
void Press(const Target&) {}
bool ChosenStack(uint16_t*) { return false; }
void TakeFrom(uint16_t, uint8_t, StashWire::Target) {}

bool IsMoveOn() { return false; }
void SetMove(bool) {}
bool MoveAt(int, int) { return false; }

int InventoryRow(int, int nRow) { return nRow; }
void Draw() {}
bool Click(int, int, ::Win32Posix::Pad::PointerButton, bool) { return false; }
void NoteOpen(bool) {}
void HandlePacket(const uint8_t*) {}
int CountOf(uint16_t) { return 0; }
uint32_t SharedGold() { return 0; }

}  // namespace D2Client::UI::StashTabs

#endif  // !defined(_WIN32) && D2_BACKEND_POSIX
