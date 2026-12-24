// Tests of Background.h: who is answered when, and in which order the save, the menu and the answer come.
#include <atomic>
#include <chrono>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include "Source/D2Client/Input/Background.h"
#include "Source/StormMac/Win32Posix/Tests/PadTest.h"

using D2Client::Input::Background;
using D2Client::Input::BackgroundGame;
using D2Client::Input::SaveOutcome;

namespace {

class FakeGame : public BackgroundGame {
public:
    explicit FakeGame(Background& t) : tBackground(t) {}

    SaveOutcome Save(bool, uint32_t* pnFrame) override {
        bAnsweredEarly |= nAsk && tBackground.Wait(nAsk, 0);
        if (eOutcome != SaveOutcome::kSaved) {
            sDone += eOutcome == SaveOutcome::kFailed ? 'F' : '-';
            return eOutcome;
        }
        if (*pnFrame != nFrame) {
            sDone += 'S';
            *pnFrame = nFrame;
        }
        if (nAskDuringSave) {
            nAskDuringSave = tBackground.Ask();
        }
        return SaveOutcome::kSaved;
    }
    bool IsLeaving() override { return bLeaving; }
    bool IsLoaded() override { return bLoaded; }
    bool StandsStill() override { return bStill; }
    void OpenMenu() override {
        if (bAskInMenu) {
            nAsk = tBackground.Ask();
        }
        bAnsweredEarly |= nAsk && tBackground.Wait(nAsk, 0);
        if (!bRefuses) {
            sDone += bStill ? "" : "M";
            bStill = true;
        }
        if (bWatchInMenu) {
            tBackground.EnterBackground(*this);
        }
    }
    void CloseMenu() override {
        sDone += 'C';
        bStill = false;
    }

    Background& tBackground;
    SaveOutcome eOutcome = SaveOutcome::kSaved;
    uint32_t nFrame = 100;
    bool bLeaving = false;
    bool bLoaded = true;
    bool bStill = false;
    bool bRefuses = false;
    bool bWatchInMenu = false;
    bool bAskInMenu = false;
    int nAsk = 0;
    int nAskDuringSave = 0;
    bool bAnsweredEarly = false;
    std::string sDone;  // S saved, F failed, - not now, M menu opened, C menu closed
};

struct Scene {
    Scene() { tBackground.SetLive(true); }
    void Step() { tBackground.Step(tGame); }
    void Ask() { tGame.nAsk = tBackground.Ask(); }
    bool IsAnswered() { return tBackground.Wait(tGame.nAsk, 0); }
    std::string Take() {
        return std::exchange(tGame.sDone, {});
    }

    Background tBackground;
    FakeGame tGame{tBackground};
};

void TestNoGame() {
    Background t;
    PAD_CHECK(t.Ask() == 0);
    PAD_CHECK(t.Wait(0, 60000));
    PAD_CHECK(t.Wait(7, 60000));
    FakeGame tGame(t);
    t.Step(tGame);
    t.EnterBackground(tGame);
    PAD_CHECK(tGame.sDone.empty());
}

void TestOrder() {
    Scene t;
    t.Step();
    PAD_CHECK(t.Take().empty());
    t.Ask();
    PAD_CHECK(t.tGame.nAsk > 0 && !t.IsAnswered());
    t.Step();
    PAD_CHECK(t.Take() == "SM");
    PAD_CHECK(!t.tGame.bAnsweredEarly);
    PAD_CHECK(t.IsAnswered());
    t.Step();
    PAD_CHECK(t.Take().empty());

    // onPause, onStop, then the watch: one write.
    t.Ask();
    t.Step();
    t.tBackground.EnterBackground(t.tGame);
    PAD_CHECK(t.IsAnswered());
    t.Step();
    PAD_CHECK(t.Take().empty());

    // Played on and paused again.
    t.tGame.bStill = false;
    t.Step();
    t.tGame.nFrame++;
    t.Ask();
    t.Step();
    PAD_CHECK(t.Take() == "SM");
}

void TestAskDuringSave() {
    Scene t;
    t.Ask();
    t.tGame.nAskDuringSave = 1;
    t.Step();
    PAD_CHECK(t.tGame.nAskDuringSave == t.tGame.nAsk + 1);
    PAD_CHECK(t.tBackground.Wait(t.tGame.nAskDuringSave, 0));
}

void TestSameFrame() {
    // With the menu refused (a dialog) packets change the game without a new frame, so the number proves nothing.
    Scene t;
    t.tGame.bRefuses = true;
    t.Ask();
    t.Step();
    PAD_CHECK(t.Take() == "S" && t.IsAnswered());
    t.Ask();
    t.Step();
    PAD_CHECK(t.Take() == "S");
    t.tBackground.EnterBackground(t.tGame);
    PAD_CHECK(t.Take() == "S");

    // The menu was closed between two asks.
    Scene t2;
    t2.Ask();
    t2.Step();
    t2.tGame.bStill = false;
    t2.Ask();
    t2.Step();
    PAD_CHECK(t2.Take() == "SMSM");

    // Another game may come to the same number.
    Scene t3;
    t3.tGame.bStill = true;
    t3.Ask();
    t3.Step();
    PAD_CHECK(t3.Take() == "S");
    t3.tBackground.SetLive(true);
    t3.Ask();
    t3.Step();
    PAD_CHECK(t3.Take().empty());
    t3.tBackground.SetLive(false);
    t3.tBackground.SetLive(true);
    t3.Ask();
    t3.Step();
    PAD_CHECK(t3.Take() == "S");
}

void TestLater() {
    // Dying: the game goes on until it is dead, without a menu.
    Scene t;
    t.tGame.eOutcome = SaveOutcome::kLater;
    t.Ask();
    t.Step();
    t.Step();
    PAD_CHECK(t.Take() == "--" && !t.IsAnswered());
    t.tGame.eOutcome = SaveOutcome::kNever;
    t.Step();
    PAD_CHECK(t.Take() == "-" && t.IsAnswered());

    // The watch answers in every state.
    t.tGame.eOutcome = SaveOutcome::kLater;
    t.Ask();
    t.tBackground.EnterBackground(t.tGame);
    PAD_CHECK(t.IsAnswered());
    t.tGame.eOutcome = SaveOutcome::kSaved;
    t.Take();
    t.Step();
    PAD_CHECK(t.Take().empty());

    // An act change.
    Scene t2;
    t2.tGame.bLoaded = false;
    t2.Ask();
    t2.Step();
    PAD_CHECK(t2.Take().empty() && !t2.IsAnswered());
    t2.tBackground.EnterBackground(t2.tGame);
    PAD_CHECK(t2.Take() == "S" && t2.IsAnswered());
    t2.Step();
    PAD_CHECK(t2.Take().empty());
    t2.tGame.bLoaded = true;
    t2.Step();
    PAD_CHECK(t2.Take() == "M");
}

void TestFailed() {
    Scene t;
    t.tGame.eOutcome = SaveOutcome::kFailed;
    t.Ask();
    t.Step();
    PAD_CHECK(t.Take() == "FM" && t.IsAnswered());
    t.Ask();
    t.Step();
    PAD_CHECK(t.Take() == "F");  // tried again in the same frame
}

void TestLeaving() {
    Scene t;
    t.tGame.bLeaving = true;
    t.Ask();
    t.Step();
    PAD_CHECK(t.Take().empty() && !t.IsAnswered());
    t.tGame.bStill = true;
    t.Step();
    PAD_CHECK(t.Take() == "C" && !t.IsAnswered());
    t.tBackground.SetLive(false);
    PAD_CHECK(t.IsAnswered());
    // The next game does not take the old number up again.
    t.tBackground.SetLive(true);
    PAD_CHECK(t.IsAnswered());
    t.tGame.bLeaving = false;
    t.Step();
    PAD_CHECK(t.Take().empty());

    // The watch saves then too, and its menu never comes.
    t.tGame.bLeaving = true;
    t.Ask();
    t.tBackground.EnterBackground(t.tGame);
    PAD_CHECK(t.Take() == "S" && t.IsAnswered());
    t.Step();
    PAD_CHECK(t.Take().empty());
    t.tBackground.SetLive(false);
    t.tBackground.SetLive(true);
    t.tGame.bLeaving = false;
    t.Step();
    PAD_CHECK(t.Take().empty());
}

void TestWatch() {
    Scene t;
    t.tBackground.EnterBackground(t.tGame);
    PAD_CHECK(t.Take() == "S");
    t.Step();
    PAD_CHECK(t.Take() == "M");
    t.Step();
    PAD_CHECK(t.Take().empty());

    // An ask that comes while only the watch's menu opens has no save yet.
    Scene t4;
    t4.tBackground.EnterBackground(t4.tGame);
    t4.tGame.nFrame++;
    t4.tGame.bAskInMenu = true;
    t4.Step();
    PAD_CHECK(t4.Take() == "SM" && t4.tGame.nAsk > 0 && !t4.IsAnswered());
    t4.Step();
    PAD_CHECK(t4.Take() == "S" && t4.IsAnswered());

    // The rules refuse the menu: it does not pop up when the dialog closes.
    Scene t2;
    t2.tGame.bRefuses = true;
    t2.tBackground.EnterBackground(t2.tGame);
    t2.Step();
    t2.tGame.bRefuses = false;
    t2.Step();
    PAD_CHECK(t2.Take() == "S");

    // The menu's own code pumps events.
    Scene t3;
    t3.tGame.bWatchInMenu = true;
    t3.Ask();
    t3.Step();
    PAD_CHECK(t3.Take() == "SM" && t3.IsAnswered());
}

void TestAway() {
    // onPause, surfaceDestroyed, nativePause, onStop: the game's thread is stopped before onStop asks.
    Scene t;
    t.Ask();
    t.tBackground.EnterBackground(t.tGame);
    PAD_CHECK(t.tGame.nAsk > 0 && t.IsAnswered());
    PAD_CHECK(t.tBackground.Ask() == 0);
    PAD_CHECK(t.tBackground.Ask() == 0);
    t.Step();
    PAD_CHECK(t.Take() == "SM");
    t.Ask();
    PAD_CHECK(t.tGame.nAsk > 0 && !t.IsAnswered());
    t.Step();
    PAD_CHECK(t.IsAnswered());

    // Back while the game is being left: asks wait for the exit save again.
    t.tBackground.EnterBackground(t.tGame);
    t.tGame.bLeaving = true;
    t.Step();
    t.Ask();
    PAD_CHECK(t.tGame.nAsk > 0 && !t.IsAnswered());
}

class CountingGame : public BackgroundGame {
public:
    SaveOutcome Save(bool, uint32_t* pnFrame) override {
        *pnFrame = 1;
        nSaved = nState.load();
        nSaves++;
        return SaveOutcome::kSaved;
    }
    bool IsLeaving() override { return false; }
    bool IsLoaded() override { return true; }
    bool StandsStill() override { return false; }
    void OpenMenu() override {}
    void CloseMenu() override {}

    std::atomic<int> nState{0};
    std::atomic<int> nSaved{0};
    std::atomic<int> nSaves{0};
};

void TestAwayRace() {
    // The thread stops right after the watch, whatever moment the ask comes: nobody waits for it, and the save is made before anyone goes on.
    int nLate = 0, nLost = 0, nWhileAway = 0;
    for (int i = 0; i < 2000; i++) {
        Background t;
        t.SetLive(true);
        CountingGame tGame;
        std::atomic<bool> bGo{false};
        std::thread tLoop([&] {
            while (!bGo) {
            }
            t.EnterBackground(tGame);
        });
        bGo = true;
        for (int j = 0; j < 50; j++) {
            const int nAsk = t.Ask();
            nWhileAway += nAsk == 0;
            nLate += !t.Wait(nAsk, 10000);
            nLost += tGame.nSaves == 0;
        }
        tLoop.join();
        nLate += t.Ask() != 0;
    }
    PAD_CHECK(nLate == 0);
    PAD_CHECK(nLost == 0);
    PAD_CHECK(nWhileAway > 0);
}

void TestTimeRunsOut() {
    Scene t;
    t.Ask();
    const auto tStart = std::chrono::steady_clock::now();
    PAD_CHECK(!t.tBackground.Wait(t.tGame.nAsk, 50));
    const auto tTook = std::chrono::steady_clock::now() - tStart;
    PAD_CHECK(tTook >= std::chrono::milliseconds(50) && tTook < std::chrono::seconds(10));
    t.Step();
    PAD_CHECK(t.IsAnswered());

    // The end of the game wakes who waits.
    t.Ask();
    std::thread tEnd([&] {
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
        t.tBackground.SetLive(false);
    });
    PAD_CHECK(t.tBackground.Wait(t.tGame.nAsk, 60000));
    tEnd.join();
}

void TestThreads() {
    // Whatever was there before an ask is saved when its wait ends.
    Background t;
    t.SetLive(true);
    CountingGame tGame;
    std::atomic<bool> bStop{false};
    std::atomic<int> nLost{0}, nLate{0}, nAnswered{0};
    std::vector<std::thread> tAskers;
    for (int i = 0; i < 4; i++) {
        tAskers.emplace_back([&] {
            for (int j = 0; j < 5000; j++) {
                const int nBefore = tGame.nState;
                const int nAsk = t.Ask();
                if (!nAsk) {
                    continue;  // away: the loop comes back at once here
                }
                nLate += !t.Wait(nAsk, 60000);
                nLost += tGame.nSaved < nBefore;
                nAnswered++;
            }
        });
    }
    std::thread tLoop([&] {
        for (int i = 1; !bStop; i++) {
            tGame.nState++;  // the tick, on this thread as in the game
            if (i % 7 == 0) {
                t.EnterBackground(tGame);
            } else {
                t.Step(tGame);
            }
        }
        t.SetLive(false);
    });
    for (std::thread& tAsker : tAskers) {
        tAsker.join();
    }
    bStop = true;
    tLoop.join();
    PAD_CHECK(nLate == 0);
    PAD_CHECK(nLost == 0);
    PAD_CHECK(nAnswered > 0);

    // Games that end under the waiters: nobody is left waiting.
    std::atomic<bool> bDone{false};
    std::thread tGames([&] {
        while (!bDone) {
            t.SetLive(true);
            std::this_thread::yield();
            t.SetLive(false);
        }
    });
    int nStuck = 0;
    for (int i = 0; i < 20000; i++) {
        nStuck += !t.Wait(t.Ask(), 60000);
    }
    bDone = true;
    tGames.join();
    PAD_CHECK(nStuck == 0);
}

}  // namespace

void TestBackground() {
    TestNoGame();
    TestOrder();
    TestAskDuringSave();
    TestSameFrame();
    TestLater();
    TestFailed();
    TestLeaving();
    TestWatch();
    TestAway();
    TestAwayRace();
    TestTimeRunsOut();
    TestThreads();
}
