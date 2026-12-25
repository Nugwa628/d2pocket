// Wi-Fi play: finding games and being found (WifiFind.h, Finder in WifiPlay.h). Not built yet: finds nothing.
#if 0  // the build looks for this include and then leaves d2_platform.h out (_reads_host in cmake/linux-modern.cmake)
#include "Source/StormMac/Win32Posix/Win32PosixHost.h"
#endif
#if D2_WIFI_PLAY

#include "Source/StormMac/Win32Posix/WifiFind.h"

namespace Win32Posix::Wifi {

struct Finder::Impl {};
Finder::Finder() = default;
Finder::~Finder() = default;

Finder::State Finder::Start() { return Off; }
Finder::State Finder::Current() { return Off; }
void Finder::Stop() {}
std::vector<Game> Finder::List() { return {}; }
void Finder::Ask(const std::string&) {}
bool Finder::Asked(Verdict* peVerdict, Game*) { *peVerdict = Verdict::Failed; return true; }

Finder& TheFinder() { static Finder s_tFinder; return s_tFinder; }

struct Answerer::Impl {};
Answerer::Answerer() = default;
Answerer::~Answerer() = default;

bool Answerer::Start(const Interface&, std::function<Game()>) { return false; }
void Answerer::Stop() {}

}  // namespace Win32Posix::Wifi

#endif
