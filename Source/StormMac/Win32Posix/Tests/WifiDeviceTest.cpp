// Wi-Fi play: the network and the folders off Android (WifiDevice.h). With an argument it only lists the interfaces.
#include <arpa/inet.h>
#include <netinet/in.h>
#include <stdlib.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <unistd.h>

#include "Source/StormMac/Win32Posix/Tests/WifiEmpty.h"
#include "Source/StormMac/Win32Posix/WifiDevice.h"

using namespace Win32Posix::Wifi;

namespace {

constexpr uint32_t kLoopback = 0x7F000001;

int CountLoopback() {
    int n = 0;
    for (const Interface& t : Device::Interfaces()) {
        n += t.nAddress >> 24 == 0x7F;
    }
    return n;
}

void TestInterfaces() {
    unsetenv("D2_WIFI_LOOPBACK");
    CHECK(CountLoopback() == 0);
    setenv("D2_WIFI_LOOPBACK", "0", 1);
    CHECK(CountLoopback() == 0);
    setenv("D2_WIFI_LOOPBACK", "1", 1);
    CHECK(CountLoopback() == 1);
    for (const Interface& t : Device::Interfaces()) {
        CHECK(!t.sName.empty() && t.nAddress != 0 && !t.bHotspot && t.nNetwork == 0);
        if (t.nAddress == kLoopback) {
            CHECK(t.nMask == 0xFF000000);
        }
    }
}

void TestBind() {
    Interface tHere, tElsewhere, tNone;
    tHere.nAddress = kLoopback;
    tElsewhere.nAddress = 0xC0000201;
    for (int nType : {SOCK_STREAM, SOCK_DGRAM}) {
        const int nGood = socket(AF_INET, nType, 0), nBad = socket(AF_INET, nType, 0);
        CHECK(Device::Bind(nGood, tHere));
        sockaddr_in t{};
        socklen_t n = sizeof t;
        CHECK(getsockname(nGood, (sockaddr*)&t, &n) == 0 && ntohl(t.sin_addr.s_addr) == kLoopback);
        CHECK(!Device::Bind(nBad, tNone));
        CHECK(!Device::Bind(nBad, tElsewhere));
        close(nGood);
        close(nBad);
    }
    CHECK(!Device::Bind(-1, tHere));
}

void TestFolder() {
    char szFolder[] = "/tmp/d2-wifi-device-XXXXXX";
    CHECK(mkdtemp(szFolder) != nullptr);
    unsetenv("D2_WIFI_PRIVATE");
    CHECK(Device::PrivateFolder().empty());
    setenv("D2_WIFI_PRIVATE", szFolder, 1);
    CHECK(Device::PrivateFolder() == szFolder);
    const std::string sNew = std::string(szFolder) + "/new", sLink = std::string(szFolder) + "/link";
    const auto Rights = [&] {
        struct stat t{};
        CHECK(stat(sNew.c_str(), &t) == 0);
        return t.st_mode & 07777;
    };
    setenv("D2_WIFI_PRIVATE", sNew.c_str(), 1);
    const mode_t nMask = umask(0);
    CHECK(Device::PrivateFolder() == sNew && Rights() == 0700);
    umask(nMask);
    CHECK(Device::PrivateFolder() == sNew && Rights() == 0700);
    for (mode_t nRights : {0755, 0701, 0720, 0777}) {
        CHECK(chmod(sNew.c_str(), nRights) == 0);
        CHECK(Device::PrivateFolder() == sNew && Rights() == 0700);
    }
    CHECK(symlink(sNew.c_str(), sLink.c_str()) == 0);
    setenv("D2_WIFI_PRIVATE", sLink.c_str(), 1);
    CHECK(Device::PrivateFolder().empty());
    setenv("D2_WIFI_PRIVATE", (std::string(szFolder) + "/none/new").c_str(), 1);
    CHECK(Device::PrivateFolder().empty());
    unlink(sLink.c_str());
    rmdir(sNew.c_str());
    // A folder of somebody else, open to all: ours only if the test runs as root.
    setenv("D2_WIFI_PRIVATE", "/tmp", 1);
    CHECK(geteuid() == 0 || Device::PrivateFolder().empty());
    setenv("D2_WIFI_PRIVATE", ".", 1);
    CHECK(Device::PrivateFolder().empty());
    setenv("D2_WIFI_PRIVATE", "/dev/null", 1);
    CHECK(Device::PrivateFolder().empty());
    rmdir(szFolder);
}

}  // namespace

int main(int nArgs, char**) {
    if (nArgs > 1) {
        for (const Interface& t : Device::Interfaces()) {
            printf("%s %08X %08X\n", t.sName.c_str(), t.nAddress, t.nMask);
        }
        return 0;
    }
    TestInterfaces();
    TestBind();
    TestFolder();
    CHECK(!Device::AskNotifications());
    Device::Hold(Device::Need::Hosting, 0);
    return Result();
}
