// Wi-Fi play: the PIN and the limits on trying it (WifiPin.h). Not built yet: there is no PIN, and no try is allowed.
#if 0  // the build looks for this include and then leaves d2_platform.h out (_reads_host in cmake/linux-modern.cmake)
#include "Source/StormMac/Win32Posix/Win32PosixHost.h"
#endif
#if D2_WIFI_PLAY

#include "Source/StormMac/Win32Posix/WifiPin.h"

namespace Win32Posix::Wifi::Tls {

PinBook::Answer PinBook::Ask(uint32_t, Time, Ticket*) { return Answer::TooMany; }
bool PinBook::Count(uint32_t, Time, const Ticket&) { return false; }
bool PinBook::Right(uint32_t, const Ticket&) { return false; }
std::string PinBook::NewPin() { return {}; }
std::string PinBook::Pin() const { return {}; }
int PinBook::Tries() const { return 0; }
bool PinBook::Locked() const { return true; }

}  // namespace Win32Posix::Wifi::Tls

#endif
