// Wi-Fi play: the side that answers the search, for the gate. The searching side is Finder in WifiPlay.h.
#pragma once

#if D2_WIFI_PLAY

#include <functional>

#include "Source/StormMac/Win32Posix/WifiDevice.h"
#include "Source/StormMac/Win32Posix/WifiPlay.h"

namespace Win32Posix::Wifi {

class Answerer {
public:
    Answerer();
    ~Answerer();
    Answerer(const Answerer&) = delete;
    Answerer& operator=(const Answerer&) = delete;

    bool Start(const Interface& tInterface, std::function<Game()> fnNow);  // UDP kPort; false: found by address only
    void Stop();

private:
    struct Impl;
    std::unique_ptr<Impl> m_p;
};

}  // namespace Win32Posix::Wifi

#endif
