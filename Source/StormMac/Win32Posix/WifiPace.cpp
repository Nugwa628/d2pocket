// Wi-Fi play: how fast a guest may talk to the server (WifiPace.h).
#if 0  // the build looks for this include and then leaves d2_platform.h out (_reads_host in cmake/linux-modern.cmake)
#include "Source/StormMac/Win32Posix/Win32PosixHost.h"
#endif
#if D2_WIFI_PLAY

#include "Source/StormMac/Win32Posix/WifiPace.h"

#include <algorithm>

namespace Win32Posix::Wifi::Half {

Group Pace::GroupOf(uint8_t n) {
    if (n >= 0x05 && n <= 0x11) {
        return Group::Skill;
    }
    switch (n) {
        case 0x3C: case 0x51: case 0x60: return Group::Keys;
        case 0x2F: case 0x31: case 0x38: case 0x40: case 0x49: case 0x4B: return Group::Asks;
        case 0x14: case 0x15: case 0x3F: return Group::Talk;
        case 0x4F: return Group::Button;
        case 0x5D: case 0x5E: return Group::Party;
        case 0x6D: return Group::Ping;
        default: return Group::All;
    }
}

void Pace::Count(uint8_t nMessage, Time tNow) {
    Add(Group::All, tNow);
    if (const Group eGroup = GroupOf(nMessage); eGroup != Group::All) {
        Add(eGroup, tNow);
    }
}

void Pace::Add(Group eGroup, Time tNow) {
    constexpr seconds kLengths[2] = {seconds(1), seconds(10)};
    const PaceLimit& tLimit = kPace[(int)eGroup];
    const int aMost[2] = {tLimit.nPerSecond, tLimit.nPerTen};
    for (int i = 0; i < 2; i++) {
        Window& t = m_aWindows[(int)eGroup][i];
        if (tNow - t.tBegin >= kLengths[i]) {
            t = {tNow, 0};
        }
        if (++t.nCount < aMost[i]) {
            continue;
        }
        if (!m_bWasSlow || tNow - m_tNext >= kTooFastFor) {
            m_tSlowSince = tNow;
        }
        m_bWasSlow = true;
        m_bTooMuch |= tNow - m_tSlowSince >= kTooFastFor;
        m_tNext = std::max(m_tNext, t.tBegin + kLengths[i]);
    }
}

}  // namespace Win32Posix::Wifi::Half

#endif
