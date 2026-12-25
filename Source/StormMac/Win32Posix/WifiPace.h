// Wi-Fi play: how fast a guest may talk to the server. Over it, the gate first reads slower; if that goes on, the connection ends.
#pragma once

#if D2_WIFI_PLAY

#include <array>
#include <chrono>
#include <cstdint>

#include "Source/StormMac/Win32Posix/WifiLimits.h"

namespace Win32Posix::Wifi::Half {

enum class Group : uint8_t { All, Skill, Keys, Asks, Talk, Button, Party, Ping, Own };
constexpr int kGroups = 9;
constexpr seconds kTooFastFor{10};

struct PaceLimit {
    int nPerSecond, nPerTen;
};
// At least ten times the highest peak in the recordings (work of P12), in brackets: in one second, in ten.
constexpr PaceLimit kPace[kGroups] = {
    {400, 3000},  // All: every 1.14d message (39, 289)
    {60, 600},    // Skill: 0x05 to 0x11 (3, 12); the client itself sends one every 50 ms at most
    {60, 240},    // Keys: skill choice, hotkeys, weapon swap (5, 20)
    {20, 60},     // Asks: long answers, such as shops, waypoints, the quest log (2, 6)
    {40, 140},    // Talk: goes to everybody (4, 13)
    {30, 150},    // Button: trade, stash, cube (3, 14)
    {30, 120},    // Party (3, 11)
    {10, 30},     // Ping (1, 3)
    {50, 200},    // Own: the gate's own messages; never more than a few a second
};

class Pace {
public:
    using Time = std::chrono::steady_clock::time_point;

    static Group GroupOf(uint8_t nMessage);  // a 1.14d message's
    void Count(uint8_t nMessage, Time tNow);
    void CountOwn(Time tNow) { Add(Group::Own, tNow); }
    Time NextAt() const { return m_tNext; }                 // nothing may be read before
    bool IsTooMuch() const { return m_bTooMuch; }

private:
    struct Window {
        Time tBegin{};
        int nCount = 0;
    };
    void Add(Group eGroup, Time tNow);

    std::array<std::array<Window, 2>, kGroups> m_aWindows{};
    Time m_tNext{}, m_tSlowSince{};
    bool m_bWasSlow = false, m_bTooMuch = false;
};

}  // namespace Win32Posix::Wifi::Half

#endif
