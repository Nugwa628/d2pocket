// Wi-Fi play: the encrypted connection (WifiTls.h). Not built yet: no connection is ever made.
#if 0  // the build looks for this include and then leaves d2_platform.h out (_reads_host in cmake/linux-modern.cmake)
#include "Source/StormMac/Win32Posix/Win32PosixHost.h"
#endif
#if D2_WIFI_PLAY

#include "Source/StormMac/Win32Posix/WifiTls.h"

namespace Win32Posix::Wifi::Tls {

const char* Name(Fault eFault) { return eFault == Fault::None ? "none" : "not built yet"; }
bool StartCrypto() { return false; }
bool Random(uint8_t*, size_t) { return false; }
std::optional<Secret> NewSecret() { return std::nullopt; }

struct Channel::Impl {
    std::array<uint8_t, 16> aId{};
};
Channel::Channel(std::unique_ptr<Impl> p) : m_p(std::move(p)) {}
Channel::~Channel() = default;

std::unique_ptr<Channel> Channel::ForHost(HostSide, Io&, Limits) { return nullptr; }
std::unique_ptr<Channel> Channel::ForGuest(GuestSide, Io&, Limits) { return nullptr; }
Channel::Step Channel::Handshake() { return Step::Failed; }
bool Channel::Done() const { return false; }
int Channel::Read(uint8_t*, size_t) { return -1; }
int Channel::Write(const uint8_t*, size_t) { return -1; }
void Channel::Close() {}
Fault Channel::Why() const { return Fault::Broken; }
const std::array<uint8_t, 16>& Channel::SecretId() const { return m_p->aId; }
int Channel::StateForTest() const { return 0; }

}  // namespace Win32Posix::Wifi::Tls

#endif
