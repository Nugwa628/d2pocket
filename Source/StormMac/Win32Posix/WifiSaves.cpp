// Wi-Fi play: characters and stashes on their way and on the disk (WifiSaves.h). Not built yet: refuses everything.
#if 0  // the build looks for this include and then leaves d2_platform.h out (_reads_host in cmake/linux-modern.cmake)
#include "Source/StormMac/Win32Posix/Win32PosixHost.h"
#endif
#if D2_WIFI_PLAY

#include "Source/StormMac/Win32Posix/WifiSaves.h"

namespace Win32Posix::Wifi {

namespace {

constexpr const char* kNotYet = "Wi-Fi play isn't built in yet.";

bool Refuse(Verdict* peVerdict, std::string* psWhy) {
    *peVerdict = Verdict::Failed;
    *psWhy = kNotYet;
    return false;
}

Collected NotCollected() {
    Collected tCollected;
    tCollected.sWhy = kNotYet;
    return tCollected;
}

}  // namespace

NotesState Notes(const std::string&, std::vector<NoteInfo>* paNotes) {  // nothing writes notes yet, so there are none
    paNotes->clear();
    return NotesState::Read;
}
void DontRemind(uint64_t) {}

struct HostSaves::Impl {};
HostSaves::HostSaves() = default;
HostSaves::~HostSaves() = default;

bool HostSaves::Begin(uint64_t, const std::string&, bool, Bundle*, Verdict* peVerdict, std::string* psWhy) { return Refuse(peVerdict, psWhy); }
bool HostSaves::Check(const Bundle&, Owner*, Verdict* peVerdict) { *peVerdict = Verdict::Failed; return false; }
void HostSaves::Joined(int, const Owner&, const Bundle&, const Secret&) {}
uint32_t HostSaves::Frame(std::vector<Taken>) { return 0; }
void HostSaves::Leaves(int) {}
std::shared_ptr<const Bundle> HostSaves::ToSend(int) { return nullptr; }
void HostSaves::Confirmed(int, uint32_t) {}
void HostSaves::Failed(int, uint32_t, SaveState) {}
SaveInfo HostSaves::StateOf(int) { return {}; }
bool HostSaves::IsFull() { return false; }
bool HostSaves::AllConfirmed(int) { return false; }
bool HostSaves::FindKey(const std::array<uint8_t, 16>&, std::array<uint8_t, 32>*) { return false; }
Keeps HostSaves::Kept(const std::array<uint8_t, 16>&, uint32_t, std::shared_ptr<const Bundle>* pptBundle) {  // nobody has looked: the note stays
    pptBundle->reset();
    return Keeps::Later;
}
void HostSaves::KeptDone(const std::array<uint8_t, 16>&, uint32_t, bool) {}
bool HostSaves::HasNewer(const Owner&) { return true; }  // nobody has looked, so nobody may join over it
void HostSaves::KeepLonger() {}
void HostSaves::End() {}

struct GuestSaves::Impl {};
GuestSaves::GuestSaves() = default;
GuestSaves::~GuestSaves() = default;

bool GuestSaves::Begin(const std::string&, bool, Bundle*, Verdict* peVerdict, std::string* psWhy) { return Refuse(peVerdict, psWhy); }
bool GuestSaves::MakeNote(const Game&, uint64_t, uint32_t, const Secret&) { return false; }
bool GuestSaves::BeforeSending(const uint8_t*, size_t) { return false; }
SaveState GuestSaves::Arrived(const Bundle&) { return SaveState::WriteFailed; }
bool GuestSaves::Open(uint64_t, Secret*, uint32_t*, Print*, Print*) { return false; }
Collected GuestSaves::Weigh(const Bundle&, uint64_t) { return NotCollected(); }
Collected GuestSaves::Decide(Choice) { return NotCollected(); }
void GuestSaves::KeepLonger(uint64_t) {}
void GuestSaves::AllConfirmed() {}
void GuestSaves::End() {}

std::vector<Undelivered> ListUndelivered() { return {}; }  // true today: nothing is kept yet
bool DeleteUndelivered(const std::array<uint8_t, 16>&) { return false; }

Recovered FinishFrameFile(const std::string&, bool) { return Recovered::Nothing; }  // true today: nothing writes a frame file yet

}  // namespace Win32Posix::Wifi

#endif
