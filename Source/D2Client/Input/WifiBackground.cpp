// Saving and standing still in a Wi-Fi game when the app goes to the background: which side of the gate is asked, and SDL's event watch.
#include "Source/D2Client/Input/WifiBackground.h"

#if D2_WIFI_PLAY && !defined(_WIN32) && D2_BACKEND_POSIX && !D2_TARGET_SERVER

#include <SDL3/SDL_error.h>
#include <SDL3/SDL_events.h>
#include <stdio.h>

#include <chrono>
#ifdef __ANDROID__
#include <android/log.h>
#endif

namespace D2Client::Input {

namespace {

namespace Wifi = Win32Posix::Wifi;
using Wifi::SaveState;

constexpr int kWatchWaitMs = 1500;  // as SAVE_WAIT_MS of D2PocketActivity, which waits for the same ask

class HostGate final : public BackgroundGate {
public:
    int Ask() override { return Wifi::TheHost().AskSave(); }
    SaveState Wait(int nAsk, int nMs) override { return Wifi::TheHost().WaitSave(nAsk, nMs); }
    void Pause() override { Wifi::TheHost().Pause(); }
    void Resume() override { Wifi::TheHost().Resume(); }
};

// The world is the host's: it goes on without this phone.
class GuestGate final : public BackgroundGate {
public:
    int Ask() override { return Wifi::TheGuest().AskSave(); }
    SaveState Wait(int nAsk, int nMs) override { return Wifi::TheGuest().WaitSave(nAsk, nMs); }
    void Pause() override { Wifi::TheGuest().Pause(); }
    void Resume() override { Wifi::TheGuest().Resume(); }
};

// No game yet, but perhaps one that opens or is joined just now: ours must not start to run while the player is away, and the host hears it.
class OpeningGate final : public BackgroundGate {
public:
    int Ask() override { return 0; }
    SaveState Wait(int, int) override { return SaveState::None; }
    void Pause() override {
        Wifi::TheHost().Pause();
        Wifi::TheGuest().Pause();
    }
    void Resume() override {
        Wifi::TheHost().Resume();
        Wifi::TheGuest().Resume();
    }
};

BackgroundGate& TheGate(Wifi::Role eRole) {
    static HostGate s_tHost;
    static GuestGate s_tGuest;
    static OpeningGate s_tOpening;
    switch (eRole) {
        case Wifi::Role::Host: return s_tHost;
        case Wifi::Role::Guest: return s_tGuest;
        case Wifi::Role::None: break;
    }
    return s_tOpening;
}

// Never destroyed: Android's UI thread may still wait on it while the process exits.
WifiBackground& TheWifi() {
    static WifiBackground* s_pWifi = new WifiBackground;
    return *s_pWifi;
}

#ifdef __ANDROID__
const char* NameOf(SaveState eState) {
    switch (eState) {
        case SaveState::None: return "no save";
        case SaveState::Building: return "still building";
        case SaveState::OnHost: return "on the host";
        case SaveState::Sent: return "sent";
        case SaveState::Written: return "written";
        case SaveState::HostIsFull: return "the host is full";
        case SaveState::NoSpace: return "no space";
        case SaveState::WriteFailed: return "write failed";
        case SaveState::TooLarge: return "too large";
        case SaveState::Refused: return "refused";
        case SaveState::KeptForLater: return "kept by the host";
    }
    return "?";
}
#endif

void LogSave(SaveState eState, bool bHost, std::chrono::steady_clock::time_point tStart) {
#ifdef __ANDROID__
    const std::chrono::duration<double, std::milli> tTook = std::chrono::steady_clock::now() - tStart;
    const bool bSafe = IsSafe(eState, bHost);
    __android_log_print(bSafe ? ANDROID_LOG_INFO : ANDROID_LOG_ERROR, "D2Pocket", "Save: entering the background, %.1f ms, Wi-Fi %s, %s (%s)",
                        tTook.count(), bHost ? "host" : "guest", bSafe ? "saved" : "NOT SAVED", NameOf(eState));
#else
    (void)eState, (void)bHost, (void)tStart;
#endif
}

// SDL's main thread. A watch of its own, there from the first onPause on: a game over Wi-Fi is open before its first frame.
bool SDLCALL WatchWifi(void*, SDL_Event* pEvent) {
    if (pEvent->type == SDL_EVENT_DID_ENTER_FOREGROUND) {
        StepWifi();  // here too, as a video, a menu or a loading screen has no frames of the game
    } else if (pEvent->type == SDL_EVENT_WILL_ENTER_BACKGROUND) {
        Wifi::TheFinder().Pause();
        const auto tStart = std::chrono::steady_clock::now();
        const Wifi::Role eRole = Wifi::Now();
        BackgroundGate& tGate = TheGate(eRole);
        if (const int nAsk = TheWifi().EnterBackground(tGate)) {
            LogSave(tGate.Wait(nAsk, kWatchWaitMs), eRole == Wifi::Role::Host, tStart);
        }
    }
    return true;
}

void WatchWifiOnce() {
    static const bool s_bWatches = SDL_AddEventWatch(WatchWifi, nullptr);
    if (!s_bWatches) {
        fprintf(stderr, "Background: no event watch: %s\n", SDL_GetError());
    }
}

}  // namespace

std::optional<int> AskWifiSave() {
    WatchWifiOnce();
    const Wifi::Role eRole = Wifi::Now();
    if (eRole == Wifi::Role::None) {
        return std::nullopt;
    }
    return TheWifi().Ask(TheGate(eRole));
}

std::optional<bool> WaitWifiSaved(int nAsk, int nMs) {
    const Wifi::Role eRole = Wifi::Now();
    if (eRole == Wifi::Role::None) {
        return std::nullopt;
    }
    return nAsk == 0 || TheGate(eRole).Wait(nAsk, nMs) != SaveState::Building;
}

void StepWifi() {
    if (TheWifi().Return()) {
        Wifi::TheFinder().Resume();
    }
}

}  // namespace D2Client::Input

#endif
