// Wi-Fi play: the gate, the only owner of the connection (WifiPlay.h). Not built yet: nothing opens, nothing joins.
#if 0  // the build looks for this include and then leaves d2_platform.h out (_reads_host in cmake/linux-modern.cmake)
#include "Source/StormMac/Win32Posix/Win32PosixHost.h"
#endif
#if D2_WIFI_PLAY

#include "Source/StormMac/Win32Posix/WifiPlay.h"
#include "Source/StormMac/Win32Posix/WifiSaves.h"

namespace Win32Posix::Wifi {

namespace {
constexpr const char* kNotYet = "Wi-Fi play isn't built in yet.";
}

Role Now() { return Role::None; }
void Prepare() {}
bool IsReady(std::string* psWhy) { *psWhy = kNotYet; return false; }
bool Ours(Game*) { return false; }
std::shared_ptr<const Check::ItemTables> Tables() { return nullptr; }
int TakeClientSocket() { return -1; }
void ClientFault(const char*) {}
void NoteNetwork() {}
void NoteEndGame() {}
void NoteStep(uint32_t) {}

struct Host::Impl {};
Host::Host() = default;
Host::~Host() = default;

void Host::Open(const Game&, bool, const std::string&, bool) {}
bool Host::Opened(Verdict* peVerdict, std::string* psWhy) { *peVerdict = Verdict::Failed; *psWhy = kNotYet; return true; }
Shown Host::Show() { return {}; }
std::vector<Seat> Host::Seats() { return {}; }
bool Host::Next(Event*, int*) { return false; }
void Host::Admit(int, bool) {}
void Host::NewPin() {}
void Host::Remove(int) {}
void Host::SetClosed(bool) {}
void Host::Pause() {}
void Host::Resume() {}
int Host::AskSave() { return 0; }
SaveState Host::WaitSave(int, int) { return SaveState::None; }
void Host::Close(Event) {}
bool Host::IsClosing(int* pnSaved, int* pnAll) { *pnSaved = *pnAll = 0; return false; }
void Host::DontWait() {}
Arrival Host::TakeArrival() { return {}; }
bool Host::SaveWanted() { return false; }
uint32_t Host::Commit(std::vector<Taken>) { return 0; }
World Host::Wanted() { return World::Runs; }
void Host::HasStopped() {}
void Host::Fault(int, const char*) {}

struct Guest::Impl {};
Guest::Guest() = default;
Guest::~Guest() = default;

void Guest::Collect(const Game&, uint64_t) {}
bool Guest::CollectResult(Collected* ptCollected) { *ptCollected = {}; ptCollected->sWhy = kNotYet; return true; }
void Guest::Choose(Choice) {}
void Guest::Join(const Game&, Entry, const std::string&, const std::string&, bool) {}
bool Guest::Result(Verdict* peVerdict, std::string* psWhy) { *peVerdict = Verdict::Failed; *psWhy = kNotYet; return true; }
int Guest::AskSave() { return 0; }
SaveState Guest::WaitSave(int, int) { return SaveState::None; }
void Guest::Leave() {}
SaveInfo Guest::LastSave() { return {}; }
bool Guest::Joined(Game*) { return false; }
int Guest::HostAwayLeft() { return 0; }
bool Guest::EverybodySaved() { return false; }
bool Guest::Next(Event*, std::string*) { return false; }

Host& TheHost() { static Host s_tHost; return s_tHost; }
Guest& TheGuest() { static Guest s_tGuest; return s_tGuest; }
Facts Report() { return {}; }

}  // namespace Win32Posix::Wifi

#endif
