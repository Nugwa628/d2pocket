// The host's PIN and the limits on trying it. No sockets, no clock of its own.
#pragma once

#if D2_WIFI_PLAY

#include <chrono>
#include <cstdint>
#include <map>
#include <mutex>
#include <string>

namespace Win32Posix::Wifi::Tls {

class PinBook {
public:
    using Time = std::chrono::steady_clock::time_point;
    enum class Answer { Yes, TooMany, Wait };
    // Good for one try.
    struct Ticket {
        std::string sPin;
        uint32_t nPin = 0;
        bool bCounted = false;
        Ticket() = default;
        Ticket(const Ticket&) = delete;
        Ticket& operator=(const Ticket&) = delete;
        ~Ticket();
    };

    PinBook() = default;
    ~PinBook();

    // Call when a guest connects. The ticket says which PIN this connection is about.
    Answer Ask(uint32_t nAddress, Time tNow, Ticket* ptTicket);
    // Before the guest's proof is looked at. False: refuse.
    bool Count(uint32_t nAddress, Time tNow, Ticket* ptTicket);
    // Right PIN: gives the try back. False: not counted, or the PIN was changed meanwhile; refuse.
    bool Right(uint32_t nAddress, Ticket* ptTicket);
    // Empty: no random numbers, no PIN game. Four digits, eight after the first lockout.
    std::string NewPin();
    std::string Pin() const;
    int Tries() const;
    bool Locked() const;

private:
    struct Place {
        int nTries = 0;
        Time tUntil{};
    };
    mutable std::mutex m_tLock;
    std::string m_sPin;
    uint32_t m_nPin = 0;
    int m_nTries = 0, m_nMost = 0;
    bool m_bWasLocked = false;
    std::map<uint32_t, Place> m_aPlaces;
};

}  // namespace Win32Posix::Wifi::Tls

#endif
