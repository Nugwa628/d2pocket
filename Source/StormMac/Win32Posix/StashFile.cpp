// The shared stash on the disk (StashFile.h). Empty until the next commit: there is no stash, and nothing is written.
#if !defined(_WIN32) && D2_BACKEND_POSIX

#include "Source/StormMac/Win32Posix/StashFile.h"

#include <errno.h>

#include "Source/StormMac/Win32Posix/Win32PosixKernelPriv.h"

namespace StashFile {

Lock::Lock(const std::string& sSaveDir, const std::string& sGame) : m_sDir(sSaveDir), m_sGame(sGame), m_nError(ENOSYS) {}
Lock::~Lock() {}

bool IsEmpty(const Stash&) { return true; }
bool AllFit(const std::vector<Item>&) { return true; }
bool Build(const Stash&, const std::string&, Kind, Bytes*) { return false; }
State Parse(const Bytes&, const std::string&, Kind, Stash*) { return State::Damaged; }
State Read(const Lock&, Kind, Stash*, Bytes*) { return State::Damaged; }

bool Same(const Fingerprint&, const Fingerprint&) { return false; }
Fingerprint FingerprintOf(const void*, size_t) { return Fingerprint(); }
Pair Fingerprints(const Lock&, Kind, const std::string&) { return Pair(); }

Recovered Recover(const Lock&, Kind) { return Recovered(); }
void SetRecoverHook(RecoverHook) {}
Written WritePair(const Lock&, Kind, const std::string&, const Bytes&, const Bytes*) { return Written(); }

namespace Seen {
bool Compare(const Lock&, Kind, const std::string&) { return false; }
void NoteWrite(const Lock&, const std::string&, const Bytes&) {}
void Forget(const Lock&, const std::string&) {}
void MakeNew(const Lock&, const std::vector<std::string>&) {}
}  // namespace Seen

State Check(const Bytes&, const std::string&, Kind, ItemCheck, void*) { return State::Damaged; }
bool SameExcept(const Bytes&, const Bytes&, const std::string&, Kind, const Opened&) { return false; }

bool IsOn(const std::string&) { return false; }
bool SetOn(const std::string&, bool) { return false; }

}  // namespace StashFile

#endif  // !defined(_WIN32) && D2_BACKEND_POSIX
