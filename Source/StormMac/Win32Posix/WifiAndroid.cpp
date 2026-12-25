// Wi-Fi play: the network, the locks and the notification on Android (WifiDevice.h). Not built yet: there is no network.
#if 0  // the build looks for this include and then leaves d2_platform.h out (_reads_host in cmake/linux-modern.cmake)
#include "Source/StormMac/Win32Posix/Win32PosixHost.h"
#endif
#if D2_WIFI_PLAY && defined(__ANDROID__)

#include "Source/StormMac/Win32Posix/WifiDevice.h"

namespace Win32Posix::Wifi::Device {

std::vector<Interface> Interfaces() { return {}; }
bool Bind(int, const Interface&) { return false; }
void Hold(Need, int) {}
bool AskNotifications() { return false; }
std::string PrivateFolder() { return {}; }

}  // namespace Win32Posix::Wifi::Device

#endif
