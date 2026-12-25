// Leaving the app in a Wi-Fi game (WifiBackground.h): first its order alone, then with SDL's real event watch and a gate and a search that only
// write down what is asked.
#include <SDL3/SDL.h>

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <mutex>
#include <string>
#include <thread>
#include <utility>

#include "Source/D2Client/Input/WifiBackground.h"
#include "Source/StormMac/Win32Posix/Tests/WifiEmpty.h"

using namespace D2Client::Input;
using Win32Posix::Wifi::Role;
using Win32Posix::Wifi::SaveState;

namespace {

std::mutex g_tMutex;
std::condition_variable g_tChanged;
std::string g_sDone;  // H host, G guest, F search; then a asked, w waited, p paused, r resumed
std::atomic<Role> g_eRole{Role::None};
std::atomic<SaveState> g_eState{SaveState::Written};
int g_nAsked = 0, g_nWaitedFor = 0, g_nWaitedMs = 0;
bool g_bBlocks = false, g_bWaits = false;

void Note(const char* sz) {
    const std::lock_guard<std::mutex> tLock(g_tMutex);
    g_sDone += sz;
}

int NoteAsk(const char* sz) {
    const std::lock_guard<std::mutex> tLock(g_tMutex);
    g_sDone += sz;
    return ++g_nAsked;
}

SaveState NoteWait(const char* sz, int nAsk, int nMs) {
    std::unique_lock<std::mutex> tLock(g_tMutex);
    g_sDone += sz;
    g_nWaitedFor = nAsk;
    g_nWaitedMs = nMs;
    g_bWaits = true;
    g_tChanged.notify_all();
    g_tChanged.wait(tLock, [] { return !g_bBlocks; });
    g_bWaits = false;
    return g_eState;
}

std::string Take() {
    const std::lock_guard<std::mutex> tLock(g_tMutex);
    return std::exchange(g_sDone, {});
}

void Push(SDL_EventType eType) {
    SDL_Event t{};
    t.type = eType;
    CHECK(SDL_PushEvent(&t));
}
void Leave() { Push(SDL_EVENT_WILL_ENTER_BACKGROUND); }
void ComeBack() { Push(SDL_EVENT_DID_ENTER_FOREGROUND); }

}  // namespace

namespace Win32Posix::Wifi {
struct Host::Impl {};
struct Guest::Impl {};
struct Finder::Impl {};
Host::Host() = default;
Host::~Host() = default;
Guest::Guest() = default;
Guest::~Guest() = default;
Finder::Finder() = default;
Finder::~Finder() = default;
int Host::AskSave() { return NoteAsk("Ha"); }
SaveState Host::WaitSave(int nAsk, int nMs) { return NoteWait("Hw", nAsk, nMs); }
void Host::Pause() { Note("Hp"); }
void Host::Resume() { Note("Hr"); }
int Guest::AskSave() { return NoteAsk("Ga"); }
SaveState Guest::WaitSave(int nAsk, int nMs) { return NoteWait("Gw", nAsk, nMs); }
void Guest::Pause() { Note("Gp"); }
void Guest::Resume() { Note("Gr"); }
void Finder::Pause() { Note("Fp"); }
void Finder::Resume() { Note("Fr"); }
Role Now() { return g_eRole; }
Host& TheHost() {
    static Host s_t;
    return s_t;
}
Guest& TheGuest() {
    static Guest s_t;
    return s_t;
}
Finder& TheFinder() {
    static Finder s_t;
    return s_t;
}
}  // namespace Win32Posix::Wifi

namespace {

class FakeGate : public BackgroundGate {
public:
    int Ask() override {
        sDone += 'A';
        return bHasGame ? ++nAsked : 0;
    }
    SaveState Wait(int, int) override { return SaveState::Written; }
    void Pause() override { sDone += 'P'; }
    void Resume() override { sDone += 'R'; }
    std::string Take() { return std::exchange(sDone, {}); }

    bool bHasGame = true;
    int nAsked = 0;
    std::string sDone;  // A asked, P paused, R resumed
};

void TestOrder() {
    WifiBackground t;
    FakeGate tGate;
    // onPause and onStop ask; the watch asks before it pauses, so that the last frame before the stop is the answer.
    CHECK(t.Ask(tGate) == 1);
    CHECK(t.Ask(tGate) == 2);
    CHECK(tGate.Take() == "AA");
    CHECK(t.EnterBackground(tGate) == 3);
    CHECK(tGate.Take() == "AP");

    // The world has stopped: a later ask is the watch's, as no frame comes for a new one.
    CHECK(t.Ask(tGate) == 3);
    CHECK(tGate.Take().empty());

    // Twice without a frame between: one pause.
    CHECK(t.EnterBackground(tGate) == 3);
    CHECK(tGate.Take().empty());

    CHECK(t.Return());
    CHECK(tGate.Take() == "R");
    CHECK(!t.Return());
    CHECK(tGate.Take().empty());
    CHECK(t.Ask(tGate) == 4);
}

void TestNothingToSave() {
    WifiBackground t;
    FakeGate tGate, tOther;
    tGate.bHasGame = false;
    CHECK(t.Ask(tGate) == 0);
    CHECK(tGate.Take() == "A");
    // The world stops all the same.
    CHECK(t.EnterBackground(tGate) == 0);
    CHECK(tGate.Take() == "AP");
    // The game opened or ended meanwhile: the one that was paused is resumed, and the next asks are new.
    CHECK(t.Ask(tOther) == 0);
    CHECK(t.Return());
    CHECK(tGate.Take() == "R" && tOther.Take().empty());
    CHECK(t.Ask(tOther) == 1);
}

void TestStates() {
    for (const bool bHost : {true, false}) {
        CHECK(IsSafe(SaveState::Written, bHost));
        CHECK(IsSafe(SaveState::OnHost, bHost) == bHost && IsSafe(SaveState::Sent, bHost) == bHost);
        for (const SaveState e : {SaveState::None, SaveState::Building, SaveState::HostIsFull, SaveState::NoSpace, SaveState::WriteFailed,
                                  SaveState::TooLarge, SaveState::Refused, SaveState::KeptForLater}) {
            CHECK(!IsSafe(e, bHost));
        }
    }
}

void TestRace() {
    // No ask reaches the gate once it is paused, whatever moment onStop comes.
    class RaceGate : public BackgroundGate {
    public:
        int Ask() override {
            nLate += bPaused;
            return ++nAsked;
        }
        SaveState Wait(int, int) override { return SaveState::Written; }
        void Pause() override { bPaused = true; }
        void Resume() override {}
        std::atomic<bool> bPaused{false};
        std::atomic<int> nAsked{0}, nLate{0};
    };
    int nLate = 0;
    for (int i = 0; i < 2000; i++) {
        WifiBackground t;
        RaceGate tGate;
        std::atomic<bool> bGo{false};
        std::thread tLoop([&] {
            while (!bGo) {
            }
            t.EnterBackground(tGate);
        });
        bGo = true;
        for (int j = 0; j < 50; j++) {
            t.Ask(tGate);
        }
        tLoop.join();
        nLate += tGate.nLate;
    }
    CHECK(nLate == 0);
}

void TestAskInProgress() {
    // An ask that has begun reaches the gate before the pause does.
    class SlowGate : public BackgroundGate {
    public:
        int Ask() override {
            if (nAsked++ == 0) {
                bInside = true;
                std::this_thread::sleep_for(std::chrono::milliseconds(200));
                bInside = false;
            }
            return nAsked;
        }
        SaveState Wait(int, int) override { return SaveState::Written; }
        void Pause() override { bEarly = bInside.load(); }
        void Resume() override {}
        std::atomic<int> nAsked{0};
        std::atomic<bool> bInside{false}, bEarly{false};
    };
    WifiBackground t;
    SlowGate tGate;
    std::thread tAndroid([&] { t.Ask(tGate); });
    while (!tGate.bInside) {
        std::this_thread::yield();
    }
    t.EnterBackground(tGate);
    tAndroid.join();
    CHECK(!tGate.bEarly);
}

void TestNoWatchBeforeTheFirstAsk() {
    Leave();
    ComeBack();
    CHECK(Take().empty());
}

void TestNoGame() {
    g_eRole = Role::None;
    CHECK(!AskWifiSave());
    CHECK(!WaitWifiSaved(3, 0));
    CHECK(Take().empty());
    // A host's game may be opening, one be joined, and the search may run: none goes on unnoticed. Nothing is asked or waited for.
    Leave();
    CHECK(Take() == "FpHpGp");
    ComeBack();
    CHECK(Take() == "HrGrFr");
    ComeBack();
    StepWifi();
    CHECK(Take().empty());
}

void TestHost() {
    g_eRole = Role::Host;
    const auto nFirst = AskWifiSave();
    CHECK(nFirst && *nFirst > 0 && Take() == "Ha");
    Leave();
    CHECK(Take() == "FpHaHpHw");
    CHECK(g_nWaitedFor == *nFirst + 1 && g_nWaitedMs == 1500);
    // onStop: the watch's ask again.
    CHECK(AskWifiSave() == *nFirst + 1);
    CHECK(Take().empty());
    CHECK(WaitWifiSaved(*nFirst + 1, 70) == true);
    CHECK(Take() == "Hw" && g_nWaitedMs == 70);
    g_eState = SaveState::Building;
    CHECK(WaitWifiSaved(*nFirst + 1, 70) == false);
    g_eState = SaveState::WriteFailed;
    CHECK(WaitWifiSaved(*nFirst + 1, 70) == true);
    g_eState = SaveState::Written;
    Take();
    CHECK(WaitWifiSaved(0, 70) == true);
    CHECK(Take().empty());
    // The first frame comes back too, without the event.
    StepWifi();
    CHECK(Take() == "HrFr");
    ComeBack();
    CHECK(Take().empty());
}

void TestGuest() {
    g_eRole = Role::Guest;
    CHECK(AskWifiSave() && Take() == "Ga");
    Leave();
    CHECK(Take() == "FpGaGpGw");  // the host is told before the wait: Android may stop everything after it
    CHECK(WaitWifiSaved(g_nWaitedFor, 10) == true);
    CHECK(Take() == "Gw");
    ComeBack();
    CHECK(Take() == "GrFr");
    // onPause without leaving, as for a question of Android's: the host hears nothing.
    CHECK(AskWifiSave() && Take() == "Ga");
    StepWifi();
    CHECK(Take().empty());
}

void TestOpensWhileAway() {
    g_eRole = Role::None;
    Leave();
    CHECK(Take() == "FpHpGp");
    g_eRole = Role::Host;
    CHECK(AskWifiSave() == 0);  // no frame has run: there is nothing to save
    CHECK(Take().empty());
    ComeBack();
    CHECK(Take() == "HrGrFr");
    CHECK(*AskWifiSave() > 0 && Take() == "Ha");
}

void TestEndsWhileAway() {
    g_eRole = Role::Host;
    Leave();
    Take();
    g_eRole = Role::None;
    CHECK(!AskWifiSave());
    ComeBack();
    CHECK(Take() == "HrFr");
}

void TestAskWhileTheWatchWaits() {
    g_eRole = Role::Host;
    g_bBlocks = true;
    std::thread tGame(Leave);
    {
        std::unique_lock<std::mutex> tLock(g_tMutex);
        CHECK(g_tChanged.wait_for(tLock, std::chrono::seconds(20), [] { return g_bWaits; }));
    }
    std::atomic<bool> bAnswered{false};
    std::thread tAndroid([&] {
        CHECK(AskWifiSave() == g_nWaitedFor);
        bAnswered = true;
    });
    for (int i = 0; i < 500 && !bAnswered; i++) {
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    CHECK(bAnswered);
    {
        const std::lock_guard<std::mutex> tLock(g_tMutex);
        g_bBlocks = false;
    }
    g_tChanged.notify_all();
    tAndroid.join();
    tGame.join();
    CHECK(Take() == "FpHaHpHw");
    ComeBack();
    Take();
}

}  // namespace

int main(int, char**) {
    TestOrder();
    TestNothingToSave();
    TestStates();
    TestRace();
    TestAskInProgress();
    CHECK(SDL_Init(SDL_INIT_EVENTS));
    TestNoWatchBeforeTheFirstAsk();
    TestNoGame();
    TestHost();
    TestGuest();
    TestOpensWhileAway();
    TestEndsWhileAway();
    TestAskWhileTheWatchWaits();
    SDL_Quit();
    return Result();
}
