// Wi-Fi play: what differs between Android (WifiAndroid.cpp) and the other systems (WifiDevice.cpp).
#pragma once

#if D2_WIFI_PLAY

#include <cstdint>
#include <string>
#include <vector>

namespace Win32Posix::Wifi {

struct Interface {
    std::string sName;
    uint32_t nAddress = 0, nMask = 0;  // as numbers, like Game::nAddress
    bool bHotspot = false;
    uint64_t nNetwork = 0;  // Android's handle; 0: none
    uint32_t nGateway = 0;  // where the system names it: Android keeps /proc/net/route from apps
};

namespace Device {

std::vector<Interface> Interfaces();  // empty: no Wi-Fi
bool Bind(int nSocket, const Interface& tInterface);  // a guest's socket, before it connects

enum class Need { None, Looking, Playing, Hosting, Waiting, Ending };  // Playing: a guest in a game, only the Wi-Fi lock
enum class Holder { Finder, Host, Guest };
void Hold(Holder eWho, Need eNeed, int nSecondsLeft);  // locks, service, notification; one need for each holder, and the highest counts
bool NotificationsNeedAsking();  // true: AskNotifications would have Android show its question now, so say why first
bool AskNotifications();  // true: a notification may be shown; hosting works without it
bool IsBatteryRestricted();  // true: Android stops a waiting game about a minute after the player left, not after two
std::string PrivateFolder();  // never in a backup; "": there is none, so nothing may be kept

}  // namespace Device

}  // namespace Win32Posix::Wifi

#endif
