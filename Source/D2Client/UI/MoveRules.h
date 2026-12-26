// The quick move between the bag and the cube or the original stash: where an item goes, and when its second step may be sent. No game header here.
#pragma once

#if !defined(_WIN32) && D2_BACKEND_POSIX

#include <stdint.h>

namespace D2Client::UI {

constexpr int kMoveNoPage = -1;
constexpr int kMoveBag = 0;  // the game's page numbers, as the server takes them
constexpr int kMoveCube = 3;
constexpr int kMoveStash = 4;

struct MovePanels {
    bool bPlaying = false;     // alive and in a game that isn't being left
    bool bCube = false;        // the cube's own panel
    bool bStash = false;       // the original stash; the bigger one moves by commands of its own
    bool bTradeOrNpc = false;  // a trade, a vendor or a box over the panels
};

// The page on the other side of the bag, kMoveNoPage where there is no quick move.
constexpr int OpenMovePage(const MovePanels& t) {
    if (!t.bPlaying || t.bTradeOrNpc || t.bCube == t.bStash) {
        return kMoveNoPage;
    }
    return t.bCube ? kMoveCube : kMoveStash;
}

// Where an item of nFrom goes, kMoveNoPage for one that stays.
constexpr int MoveTarget(int nFrom, int nOpenPage, bool bIsCube) {
    if (nOpenPage == kMoveNoPage || (bIsCube && nOpenPage == kMoveCube)) {
        return kMoveNoPage;
    }
    return nFrom == kMoveBag ? nOpenPage : nFrom == nOpenPage ? kMoveBag : kMoveNoPage;
}

// The page has to be open for a move to it.
constexpr bool MayPlaceOn(int nPage, int nOpenPage) {
    return nPage == kMoveBag || (nPage != kMoveNoPage && nPage == nOpenPage);
}

// Back to where it came from: the server takes an item out of the hand for these pages with their panel closed too.
constexpr bool MayReturnTo(int nPage, bool bHasCube, bool bInTown) {
    return nPage == kMoveBag || (nPage == kMoveCube && bHasCube) || (nPage == kMoveStash && bInTown);
}

enum MoveHand : uint8_t {
    kMoveHandEmpty,
    kMoveHandOurs,
    kMoveHandOther,
};

enum MoveStep : uint8_t {
    kMoveWait,
    kMovePlace,      // send it to where it was meant to go, or back when that is not possible
    kMovePlaceBack,  // it came too late for that: only back
    kMoveForget,     // no answer will come any more, or the item is the player's now
    kMoveDone,
};

// The game's own pings. An answer says nothing about its ping, but they come in the order the pings went out.
class MovePings {
public:
    void Reset() { m_nSent = m_nAnswered = 0; }
    void Sent() { ++m_nSent; }
    void Answered() {
        if (m_nAnswered < m_nSent) {
            ++m_nAnswered;
        }
    }
    uint32_t SentCount() const { return m_nSent; }
    uint32_t AnsweredCount() const { return m_nAnswered; }

private:
    uint32_t m_nSent = 0, m_nAnswered = 0;
};

// One move at a time: the item is lifted, the server's answer puts it in the hand, and only then it is put down. A lift is ours until it is answered.
class MoveGate {
public:
    static constexpr uint32_t kLimitTicks = 50;
    static constexpr uint32_t kAfterPingTicks = 25;

    // nPingsSent: so far. A refused lift gets no answer, but the server has seen it when it answers a later ping.
    void Lifted(uint32_t nTick, uint32_t nPingsSent) {
        m_nPingsBefore = nPingsSent;
        m_bPinged = false;
        Enter(kLifting, nTick);
    }
    void Placed(uint32_t nTick) { Enter(kPlacing, nTick); }
    void End() { m_eState = kIdle; }
    bool IsIdle() const { return m_eState == kIdle; }
    // The player may not use the hand. A lift that takes too long lets them, until its item is there after all.
    bool HoldsHand(MoveHand eHand) const { return m_eState != kIdle && (m_eState != kLate || eHand == kMoveHandOurs); }

    // Every frame. bLives: the player and the item do. nLagTicks: the way to the server and back. After a place the caller says Placed or End, or asks again.
    MoveStep Step(bool bLives, MoveHand eHand, uint32_t nTick, uint32_t nLagTicks, uint32_t nPingsAnswered) {
        if (m_eState == kIdle) {
            return kMoveDone;
        }
        // With another item in the hand the server has refused the lift.
        if (!bLives || eHand == kMoveHandOther) {
            return Finish(kMoveForget);
        }
        const bool bOver = nTick < m_nSince || nTick - m_nSince >= kLimitTicks + nLagTicks;
        switch (m_eState) {
            case kLifting:
            case kLate:
                if (eHand == kMoveHandOurs) {
                    m_bBack = m_eState == kLate;
                    Enter(kHolding, nTick);
                    return Place();
                }
                if (!m_bPinged && nPingsAnswered > m_nPingsBefore) {
                    m_bPinged = true;
                    m_nPinged = nTick;
                }
                // The ping's answer can come just before the item.
                if (m_bPinged && nTick - m_nPinged >= kAfterPingTicks) {
                    return Finish(kMoveForget);
                }
                if (bOver) {
                    m_eState = kLate;
                }
                return kMoveWait;
            case kHolding:
                return eHand != kMoveHandOurs || bOver ? Finish(kMoveForget) : Place();
            case kPlacing:
                if (eHand == kMoveHandEmpty) {
                    return Finish(kMoveDone);
                }
                return bOver ? Finish(kMoveForget) : kMoveWait;
            case kIdle:
                break;
        }
        return kMoveDone;
    }

private:
    enum State : uint8_t { kIdle, kLifting, kLate, kHolding, kPlacing };

    void Enter(State eState, uint32_t nTick) {
        m_eState = eState;
        m_nSince = nTick;
    }
    MoveStep Place() const { return m_bBack ? kMovePlaceBack : kMovePlace; }
    MoveStep Finish(MoveStep eStep) {
        End();
        return eStep;
    }

    State m_eState = kIdle;
    bool m_bBack = false;
    uint32_t m_nSince = 0;
    uint32_t m_nPingsBefore = 0;
    bool m_bPinged = false;
    uint32_t m_nPinged = 0;
};

}  // namespace D2Client::UI

#endif  // !defined(_WIN32) && D2_BACKEND_POSIX
