// Wi-Fi play: the network and the folders off Android (WifiDevice.h).
#if 0  // the build looks for this include and then leaves d2_platform.h out (_reads_host in cmake/linux-modern.cmake)
#include "Source/StormMac/Win32Posix/Win32PosixHost.h"
#endif
#if D2_WIFI_PLAY && !defined(__ANDROID__)

#include "Source/StormMac/Win32Posix/WifiDevice.h"

#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <ifaddrs.h>
#include <net/if.h>
#include <netinet/in.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <unistd.h>

namespace Win32Posix::Wifi::Device {

namespace {

uint32_t Number(const sockaddr* p) {
    sockaddr_in t;
    memcpy(&t, p, sizeof t);
    return ntohl(t.sin_addr.s_addr);
}

}  // namespace

// D2_WIFI_LOOPBACK=1 adds the loopback, for tests.
std::vector<Interface> Interfaces() {
    const char* const szLoopback = getenv("D2_WIFI_LOOPBACK");
    const bool bLoopback = szLoopback && strcmp(szLoopback, "1") == 0;
    std::vector<Interface> aFound;
    ifaddrs* pAll = nullptr;
    if (getifaddrs(&pAll) != 0) {
        return aFound;
    }
    for (const ifaddrs* p = pAll; p; p = p->ifa_next) {
        const bool bUp = (p->ifa_flags & IFF_UP) && (p->ifa_flags & IFF_RUNNING);
        const bool bWanted = (p->ifa_flags & IFF_LOOPBACK) ? bLoopback : (p->ifa_flags & IFF_BROADCAST) != 0;
        if (!bUp || !bWanted || !p->ifa_addr || p->ifa_addr->sa_family != AF_INET || !p->ifa_netmask) {
            continue;
        }
        Interface t;
        t.sName = p->ifa_name;
        t.nAddress = Number(p->ifa_addr);
        t.nMask = Number(p->ifa_netmask);
        aFound.push_back(t);
    }
    freeifaddrs(pAll);
    return aFound;
}

bool Bind(int nSocket, const Interface& tInterface) {
    if (tInterface.nAddress == 0) {
        return false;
    }
    sockaddr_in t{};
    t.sin_family = AF_INET;
    t.sin_addr.s_addr = htonl(tInterface.nAddress);
    return bind(nSocket, (const sockaddr*)&t, sizeof t) == 0;
}

void Hold(Holder, Need, int) {}
bool NotificationsNeedAsking() { return false; }
bool AskNotifications() { return false; }
bool IsBatteryRestricted() { return false; }

// From D2_WIFI_PRIVATE, for tests: a whole path. The folder is made if only it is missing, and closed to everybody else.
std::string PrivateFolder() {
    const char* const szFolder = getenv("D2_WIFI_PRIVATE");
    if (!szFolder || szFolder[0] != '/' || (mkdir(szFolder, 0700) != 0 && errno != EEXIST)) {
        return {};
    }
    const int nFolder = open(szFolder, O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
    if (nFolder < 0) {
        return {};
    }
    struct stat t;
    const auto IsOpenToOthers = [&] { return fstat(nFolder, &t) != 0 || (t.st_mode & 0077) != 0; };
    const bool bOurs = fstat(nFolder, &t) == 0 && t.st_uid == geteuid();
    const bool bClosed = bOurs && (!IsOpenToOthers() || (fchmod(nFolder, 0700) == 0 && !IsOpenToOthers()));
    close(nFolder);
    return bClosed ? szFolder : "";
}

}  // namespace Win32Posix::Wifi::Device

#endif
