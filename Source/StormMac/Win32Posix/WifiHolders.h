// Wi-Fi play: what the search, the host and the guest need of Android, as one. No system calls, so that it is tested without Android.
#pragma once

#if D2_WIFI_PLAY

#include <algorithm>
#include <array>
#include <chrono>
#include <mutex>

#include "Source/StormMac/Win32Posix/WifiDevice.h"

namespace Win32Posix::Wifi::Device {

struct Held {
    Need eNeed = Need::None;  // the highest
    int nSecondsLeft = 0;     // of that one
    bool bSearch = false;     // somebody needs the multicast lock
    int nOrder = 0;           // threads may bring their answers late: only one with a higher number counts
};

class Holders {
public:
    using Time = std::chrono::steady_clock::time_point;

    Held Set(Holder eWho, Need eNeed, int nSecondsLeft, Time tNow) {
        const std::lock_guard<std::mutex> tLock(m_tMutex);
        m_aHolds[static_cast<size_t>(eWho)] = {eNeed, tNow + std::chrono::seconds(nSecondsLeft)};
        Held t;
        Time tEnd = tNow;
        for (const Hold& tHold : m_aHolds) {
            // Waiting too: who comes back then must find the game, to read whom it waits for.
            t.bSearch |= tHold.eNeed == Need::Looking || tHold.eNeed == Need::Hosting || tHold.eNeed == Need::Waiting;
            if (tHold.eNeed > t.eNeed) {
                t.eNeed = tHold.eNeed;
                tEnd = tHold.tEnd;
            }
        }
        t.nSecondsLeft = std::max(0, static_cast<int>(std::chrono::ceil<std::chrono::seconds>(tEnd - tNow).count()));
        t.nOrder = ++m_nOrder;
        return t;
    }

private:
    struct Hold {
        Need eNeed = Need::None;
        Time tEnd{};
    };
    std::mutex m_tMutex;
    std::array<Hold, 3> m_aHolds;
    int m_nOrder = 0;
};

// Whose need it is where a caller doesn't say.
inline Holder HolderOf(Need eNeed) {
    return eNeed == Need::Looking ? Holder::Finder : eNeed == Need::Playing ? Holder::Guest : Holder::Host;
}

}  // namespace Win32Posix::Wifi::Device

#endif
