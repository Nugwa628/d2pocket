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

    // Answers on UDP kPort or, if another app has it, on nOther, the port shown with the address. Returns the port, 0: nobody
    // is answered. Only on kPort does the search find the game; on nOther (0: there is none) it must be typed with address and port.
    uint16_t Start(const Interface& tInterface, std::function<Game()> fnNow, uint16_t nOther = 0);
    void Stop();

private:
    struct Impl;
    std::unique_ptr<Impl> m_p;
};

}  // namespace Win32Posix::Wifi

#endif
