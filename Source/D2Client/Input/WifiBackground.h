// Saves and stands still in a Wi-Fi game when the app goes to the background (Background.h does it in single player).
#pragma once

#if D2_WIFI_PLAY && !defined(_WIN32) && D2_BACKEND_POSIX

#include <mutex>
#include <optional>
#include <utility>

#include "Source/StormMac/Win32Posix/WifiPlay.h"

namespace D2Client::Input {

// The side of the Wi-Fi gate that this phone plays, host or guest: it saves on threads of its own. Only Wait waits.
class BackgroundGate {
public:
    virtual int Ask() = 0;  // 0: there is no game to save
    virtual Win32Posix::Wifi::SaveState Wait(int nAsk, int nMs) = 0;  // Building: the time ran out
    virtual void Pause() = 0;
    virtual void Resume() = 0;

protected:
    ~BackgroundGate() = default;
};

// For the host a save is safe on the host's disk, for a guest on the guest's.
inline bool IsSafe(Win32Posix::Wifi::SaveState eState, bool bHost) {
    using Win32Posix::Wifi::SaveState;
    return eState == SaveState::Written || (bHost && (eState == SaveState::OnHost || eState == SaveState::Sent));
}

// Background's part in a Wi-Fi game, where the world runs on another thread and no menu opens.
class WifiBackground {
public:
    // Any thread. While the world stands still no frame answers a new ask, so this is the watch's.
    int Ask(BackgroundGate& tGate) {
        std::lock_guard<std::mutex> tLock(m_tMutex);
        return m_pAway ? m_nAwayAsk : tGate.Ask();
    }

    // The game thread, from the event watch. Asks before it pauses: the last frame before the stop is then the answer. The ask is for Wait,
    // without the lock, as another thread may ask meanwhile.
    int EnterBackground(BackgroundGate& tGate) {
        std::lock_guard<std::mutex> tLock(m_tMutex);
        if (!m_pAway) {
            m_nAwayAsk = tGate.Ask();
            m_pAway = &tGate;
            tGate.Pause();
        }
        return m_nAwayAsk;
    }

    // The game thread, when it runs again. True: it was away.
    bool Return() {
        std::lock_guard<std::mutex> tLock(m_tMutex);
        if (!m_pAway) {
            return false;
        }
        std::exchange(m_pAway, nullptr)->Resume();
        return true;
    }

private:
    std::mutex m_tMutex;
    BackgroundGate* m_pAway = nullptr;  // the one that was paused
    int m_nAwayAsk = 0;
};

// ---- in WifiBackground.cpp ----

// nullopt: no Wi-Fi game, so it is single player's.
std::optional<int> AskWifiSave();
std::optional<bool> WaitWifiSaved(int nAsk, int nMs);  // false: the time ran out
void StepWifi();

}  // namespace D2Client::Input

#endif
