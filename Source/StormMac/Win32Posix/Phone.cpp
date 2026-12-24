// The phone's side of the game (Phone.h). No SDL outside __ANDROID__: the server library has this unit too.
#if !defined(_WIN32) && D2_BACKEND_POSIX

#include "Source/StormMac/Win32Posix/Phone.h"

#include "Source/StormMac/Win32Posix/ModLibrary.h"
#include "Source/StormMac/Win32Posix/Win32PosixKernelPriv.h"

// Stubs, W5's to fill: with them the game is the one without a library.
namespace Phone {

bool HasLibrary() { return false; }

void Open(Page /*ePage*/) {}

void NoteRefused(int /*nReason*/) {}

bool TakeRefused(int* /*pnReason*/) { return false; }

void NoteStarting() {}

void NoteMenu() {}

void NoteLimits(uint32_t /*nSkillCount*/, const uint32_t (&/*anMapCells*/)[4], int /*nMaxLevel*/) {}

void NoteLoading(const char* /*szName*/, const void* /*pData*/, size_t /*nSize*/) {}

void NoteOpened() {}

}  // namespace Phone

#endif  // !defined(_WIN32) && D2_BACKEND_POSIX
