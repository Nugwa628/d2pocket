// The host's PIN and the limits on trying it. No sockets, no clock of its own.
#pragma once

#if D2_WIFI_PLAY

#include <chrono>
#include <cstdint>
#include <mutex>
#include <string>

#include "Source/StormMac/Win32Posix/WifiAddresses.h"

namespace Win32Posix::Wifi::Tls {

class PinBook {
public:
    using Time = std::chrono::steady_clock::time_point;
    enum class Answer { Yes, TooMany, Wait };
    enum class Lock { No, Longer, UsedUp };  // what a wrong try has led to: a PIN of eight digits; no more tries at all
    // Good for one try, which ends with Right or Wrong.
    struct Ticket {
        std::string sPin;
        uint32_t nPin = 0;
        bool bCounted = false, bEnded = false;
        Ticket() = default;
        Ticket(const Ticket&) = delete;
        Ticket& operator=(const Ticket&) = delete;
        ~Ticket();
    };

    PinBook() = default;
    ~PinBook();

    // Call when a guest connects. The ticket says which PIN this connection is about. Wait too while tries that aren't over may be the last.
    Answer Ask(uint32_t nAddress, Time tNow, Ticket* ptTicket);
    // Before the guest's proof is looked at. False: refuse.
    bool Count(uint32_t nAddress, Time tNow, Ticket* ptTicket);
    // Right PIN: gives the try back. False: not counted, or the PIN was changed meanwhile; refuse.
    bool Right(uint32_t nAddress, Ticket* ptTicket);
    // Every other end of a try. The twentieth makes the PIN longer.
    Lock Wrong(Ticket* ptTicket);
    bool IsCurrent(const Ticket& tTicket) const;
    // The host wants a new one. Empty: no random numbers, no PIN game. Four digits, eight after the first lockout.
    std::string NewPin();
    bool IsLong() const;
    std::string Pin() const;
    int Tries() const;  // wrong ones, and those that aren't over
    bool Locked() const;
    size_t Places() const;  // for the tests

private:
    struct Place {
        int nTries = 0;
        Time tUntil{};
    };
    static Worth WorthOf(const Place& t, Time tNow) { return tNow < t.tUntil ? Worth::Everything : t.nTries > 0 ? Worth::Little : Worth::Nothing; }
    void Change();
    mutable std::mutex m_tLock;
    std::string m_sPin;
    uint32_t m_nPin = 0;
    int m_nWrong = 0, m_nOpen = 0, m_nMost = 0;
    bool m_bLong = false;
    Addresses<Place> m_aPlaces;
};

}  // namespace Win32Posix::Wifi::Tls

#endif
