// Wi-Fi play: the search (P4) refuses until it is built. Whoever builds it removes this test.
#include "Source/StormMac/Win32Posix/Tests/WifiEmpty.h"
#include "Source/StormMac/Win32Posix/WifiFind.h"

using namespace Win32Posix::Wifi;

namespace {

void TestFind() {
    Finder& tFinder = TheFinder();
    CHECK(tFinder.Start() == Finder::Off);
    CHECK(tFinder.Current() == Finder::Off);
    CHECK(tFinder.List().empty());
    Verdict eVerdict = Verdict::Welcome;
    Game tGame;
    tFinder.Ask("host");
    CHECK(tFinder.Asked(&eVerdict, &tGame) && eVerdict == Verdict::Failed);
    Answerer tAnswerer;
    CHECK(!tAnswerer.Start(Interface{}, [] { return Game{}; }));
}

}  // namespace

int main() {
    TestFind();
    return Result();
}
