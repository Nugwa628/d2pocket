// One encrypted connection for Wi-Fi play. Knows nothing about sockets, seats or the game.
#pragma once

#if D2_WIFI_PLAY

#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>

#include "Source/StormMac/Win32Posix/WifiLimits.h"
#include "Source/StormMac/Win32Posix/WifiPlay.h"

namespace Win32Posix::Wifi::Tls {

using Clock = std::chrono::steady_clock;

enum class Entry : uint8_t { Pin = 1, Again = 2, Collect = 3, HostAsks = 4 };

enum class Fault : uint8_t { None, WrongPin, TooManyPins, UnknownSecret, Late, TooBig, Ended, Lost, Broken };
const char* Name(Fault eFault);

// Bytes to and from the other phone: above 0 done, 0 the other side ended, -1 not now, -2 lost.
struct Io {
    virtual ~Io() = default;
    virtual int Recv(uint8_t* p, size_t n) = 0;
    virtual int Send(const uint8_t* p, size_t n) = 0;
};

struct Limits {
    Clock::duration tHandshake = kHandshakeTime;
    size_t nRecord = kMostBeforeAdmission;
    size_t nHandshakeBytes = kMostHandshakeBytes;
};

// Once per process, before anything else here.
bool StartCrypto();
bool Random(uint8_t* p, size_t n);
void Wipe(std::string* psText);
std::optional<Secret> NewSecret();

struct HostSide {
    Entry eEntry = Entry::Pin;
    std::string sPin;
    // Called once, before the guest's PIN proof is looked at. False: refuse.
    std::function<bool()> fnCountTry;
    // Finds the key of a stored secret of this kind only.
    std::function<bool(Entry eEntry, const std::array<uint8_t, 16>& aId, std::array<uint8_t, 32>* paKey)> fnFind;
};

struct GuestSide {
    Entry eEntry = Entry::Pin;
    std::string sPin;
    Secret secret;
};

class Channel {
public:
    enum class Step { More, WantRead, WantWrite, Done, Failed };

    // Null: refused, nothing was sent.
    static std::unique_ptr<Channel> ForHost(HostSide tSide, Io& tIo, Limits tLimits = {});
    static std::unique_ptr<Channel> ForGuest(GuestSide tSide, Io& tIo, Limits tLimits = {});
    ~Channel();

    // One piece of the handshake; the calculating pieces are the expensive ones.
    Step Handshake();
    bool Done() const;
    // Above 0 bytes, 0 nothing now, -1 over: see Why().
    int Read(uint8_t* p, size_t n);
    int Write(const uint8_t* p, size_t n);
    void Close();
    Fault Why() const;
    // Host, after Done, for Again and Collect.
    const std::array<uint8_t, 16>& SecretId() const;
    int StateForTest() const;

private:
    struct Impl;
    explicit Channel(std::unique_ptr<Impl> p);
    std::unique_ptr<Impl> m_p;
};

}  // namespace Win32Posix::Wifi::Tls

#endif
