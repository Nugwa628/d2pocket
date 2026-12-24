// Saves and stands still when the app goes to the background. Ours, not reconstructed; no game header, so that it is tested without a game.
#pragma once

#if !defined(_WIN32) && D2_BACKEND_POSIX

#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <mutex>

namespace D2Client::Input {

enum class SaveOutcome {
    kSaved,   // on disk, or it already was
    kFailed,
    kLater,   // not in this state, but in a later frame
    kNever,   // the character is dead: the game has saved it, and the menu must stay closed
};

// What Background asks of the running game, always on the game thread.
class BackgroundGame {
public:
    // Skips the write when *pnFrame is the game's frame, and sets it after a good one. bEntering: from the event watch.
    virtual SaveOutcome Save(bool bEntering, uint32_t* pnFrame) = 0;
    virtual bool IsLeaving() = 0;
    virtual bool IsLoaded() = 0;     // false while an act is loading, on either side
    virtual bool StandsStill() = 0;  // a menu that stops the server is open
    virtual void OpenMenu() = 0;     // may refuse
    virtual void CloseMenu() = 0;

protected:
    ~BackgroundGame() = default;
};

class Background {
public:
    // Any thread. The number to wait for, 0 when no game is live or its thread is stopped in the background, with all of it saved.
    int Ask() {
        std::lock_guard<std::mutex> tLock(m_tMutex);
        return m_bLive && !m_bAway ? ++m_nAsked : 0;
    }

    // Any thread but the game's. False when the time ran out.
    bool Wait(int nAsk, int nMs) {
        std::unique_lock<std::mutex> tLock(m_tMutex);
        return m_tChanged.wait_for(tLock, std::chrono::milliseconds(nMs), [&] { return !m_bLive || m_nDone >= nAsk; });
    }

    // The game thread. Its end answers everyone: the game's own exit save is on disk.
    void SetLive(bool bLive) {
        {
            std::lock_guard<std::mutex> tLock(m_tMutex);
            if (m_bLive == bLive) {
                return;
            }
            m_bLive = bLive;
            m_nDone = m_nAsked;
        }
        m_tChanged.notify_all();
        m_nSavedFrame = kNoFrame;
        m_bMenuWanted = false;
    }

    // The game thread, once a frame before the server ticks.
    void Step(BackgroundGame& tGame) {
        {
            std::lock_guard<std::mutex> tLock(m_tMutex);
            m_bAway = false;
        }
        ForgetUnlessStill(tGame);
        if (tGame.IsLeaving()) {
            if (tGame.StandsStill()) {
                tGame.CloseMenu();  // the server handles the leave only when it runs
            }
            return;
        }
        const bool bAsked = IsAsked();
        if ((!bAsked && !m_bMenuWanted) || !tGame.IsLoaded()) {
            return;
        }
        if (bAsked) {
            const SaveOutcome eOutcome = tGame.Save(false, &m_nSavedFrame);
            if (eOutcome == SaveOutcome::kLater) {
                return;
            }
            m_bMenuWanted = eOutcome != SaveOutcome::kNever;
        }
        if (m_bMenuWanted) {
            m_bMenuWanted = false;
            tGame.OpenMenu();
        }
        ForgetUnlessStill(tGame);
        if (bAsked) {
            Answer(false);  // an ask that came since the check, with nothing saved for it, waits for the next frame
        }
    }

    // The game thread, from the event watch: it blocks right after, so no later frame can answer.
    void EnterBackground(BackgroundGame& tGame) {
        if (!IsLive()) {
            return;
        }
        const SaveOutcome eOutcome = tGame.Save(true, &m_nSavedFrame);
        m_bMenuWanted = eOutcome == SaveOutcome::kSaved || eOutcome == SaveOutcome::kFailed;
        Answer(true);
    }

private:
    static constexpr uint32_t kNoFrame = 0xffffffff;

    // A client's packet changes the game between two ticks, without a new frame number.
    void ForgetUnlessStill(BackgroundGame& tGame) {
        if (!tGame.StandsStill()) {
            m_nSavedFrame = kNoFrame;
        }
    }

    bool IsLive() {
        std::lock_guard<std::mutex> tLock(m_tMutex);
        return m_bLive;
    }

    bool IsAsked() {
        std::lock_guard<std::mutex> tLock(m_tMutex);
        return m_bLive && m_nDone < m_nAsked;
    }

    void Answer(bool bAway) {
        {
            std::lock_guard<std::mutex> tLock(m_tMutex);
            m_nDone = m_nAsked;
            m_bAway = m_bAway || bAway;
        }
        m_tChanged.notify_all();
    }

    std::mutex m_tMutex;
    std::condition_variable m_tChanged;
    bool m_bLive = false;
    bool m_bAway = false;  // from the watch to the next Step
    int m_nAsked = 0;
    int m_nDone = 0;

    // The game thread's own.
    uint32_t m_nSavedFrame = kNoFrame;
    bool m_bMenuWanted = false;
};

// ---- the running game's, in Background.cpp ----

// Any thread, also before a game exists: Background's Ask and Wait.
int AskSave();
bool WaitSaved(int nAsk, int nMs);
// Frame's first call.
void StepBackground();
// The game's loop has ended.
void EndBackground();

}  // namespace D2Client::Input

#endif  // !defined(_WIN32) && D2_BACKEND_POSIX
