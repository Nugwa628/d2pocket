// Wi-Fi play: the network part on Linux (S0b) refuses until it is built. Whoever builds it removes this test.
#include "Source/StormMac/Win32Posix/Tests/WifiEmpty.h"
#include "Source/StormMac/Win32Posix/WifiDevice.h"

using namespace Win32Posix::Wifi;

namespace {

void TestDevice() {
    CHECK(Device::Interfaces().empty());
    CHECK(!Device::Bind(-1, Interface{}));
    CHECK(!Device::AskNotifications());
    CHECK(Device::PrivateFolder().empty());
}

}  // namespace

int main() {
    TestDevice();
    return Result();
}
