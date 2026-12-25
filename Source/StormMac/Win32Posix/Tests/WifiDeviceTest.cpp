// Wi-Fi play: the network and the folders off Android (WifiDevice.h), and who needs what of Android (WifiHolders.h). With an argument it only lists the interfaces.
#include <arpa/inet.h>
#include <netinet/in.h>
#include <stdlib.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <unistd.h>

#include <set>
#include <thread>
#include <utility>
#include <vector>

#include "Source/StormMac/Win32Posix/Tests/WifiEmpty.h"
#include "Source/StormMac/Win32Posix/WifiDevice.h"
#include "Source/StormMac/Win32Posix/WifiHolders.h"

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

void TestHolders() {
    using namespace std::chrono_literals;
    using namespace Device;
    Holders t;
    Holders::Time tNow{};
    int nOrder = 0;
    const auto Is = [&](Holder eWho, Need eNeed, int nSeconds, Need eWanted, int nWantedSeconds, bool bSearch) {
        const Held tHeld = t.Set(eWho, eNeed, nSeconds, tNow);
        const bool bNewer = tHeld.nOrder > std::exchange(nOrder, tHeld.nOrder);
        return bNewer && tHeld.eNeed == eWanted && tHeld.nSecondsLeft == nWantedSeconds && tHeld.bSearch == bSearch;
    };
    // The list of games, then hosting: the search ends only after the game is open.
    CHECK(Is(Holder::Finder, Need::Looking, 0, Need::Looking, 0, true));
    CHECK(Is(Holder::Host, Need::Hosting, 0, Need::Hosting, 0, true));
    CHECK(Is(Holder::Finder, Need::None, 0, Need::Hosting, 0, true));
    // Away: a call of another holder leaves the time as it runs.
    CHECK(Is(Holder::Host, Need::Waiting, 120, Need::Waiting, 120, true));
    tNow += 30500ms;
    CHECK(Is(Holder::Finder, Need::None, 0, Need::Waiting, 90, true));
    tNow += 200s;
    CHECK(Is(Holder::Finder, Need::None, 0, Need::Waiting, 0, true));
    CHECK(Is(Holder::Host, Need::Hosting, 0, Need::Hosting, 0, true));
    // Looking again while the last game still ends.
    CHECK(Is(Holder::Host, Need::Ending, 0, Need::Ending, 0, false));
    CHECK(Is(Holder::Finder, Need::Looking, 0, Need::Ending, 0, true));
    CHECK(Is(Holder::Host, Need::None, 0, Need::Looking, 0, true));
    // Joining from the list: the search ends late here too.
    CHECK(Is(Holder::Guest, Need::Playing, 0, Need::Playing, 0, true));
    CHECK(Is(Holder::Finder, Need::None, 0, Need::Playing, 0, false));
    // Hosting right after: the guest's half closes late, and takes nothing from the host.
    CHECK(Is(Holder::Host, Need::Hosting, 0, Need::Hosting, 0, true));
    CHECK(Is(Holder::Guest, Need::None, 0, Need::Hosting, 0, true));
    CHECK(Is(Holder::Host, Need::None, 0, Need::None, 0, false));
}

void TestHoldersThreads() {
    // From several threads at once: every answer has its own number, and the highest one is what all need in the end.
    using namespace Device;
    for (int i = 0; i < 200; i++) {
        Holders t;
        std::array<Held, 3> aLast;
        std::vector<std::thread> aThreads;
        for (const Holder eWho : {Holder::Finder, Holder::Host, Holder::Guest}) {
            aThreads.emplace_back([&t, &aLast, eWho] {
                const Need eNeed = eWho == Holder::Finder ? Need::Looking : eWho == Holder::Guest ? Need::Playing : Need::Hosting;
                t.Set(eWho, eNeed, 0, {});
                t.Set(eWho, Need::None, 0, {});
                aLast[(size_t)eWho] = t.Set(eWho, eWho == Holder::Host ? Need::Hosting : Need::None, 0, {});
            });
        }
        for (std::thread& tThread : aThreads) {
            tThread.join();
        }
        CHECK((std::set<int>{aLast[0].nOrder, aLast[1].nOrder, aLast[2].nOrder}).size() == 3);
        const auto it = std::max_element(aLast.begin(), aLast.end(), [](const Held& a, const Held& b) { return a.nOrder < b.nOrder; });
        CHECK(it->nOrder == 9 && it->eNeed == Need::Hosting && it->bSearch);
    }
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
    TestHolders();
    TestHoldersThreads();
    CHECK(!Device::NotificationsNeedAsking());
    CHECK(!Device::AskNotifications());
    CHECK(!Device::IsBatteryRestricted());
    Device::Hold(Device::Holder::Host, Device::Need::Hosting, 0);
    return Result();
}
