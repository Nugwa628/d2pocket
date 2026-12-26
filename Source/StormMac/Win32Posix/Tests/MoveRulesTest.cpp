// The quick move's rules (D2Client/UI/MoveRules.h): where an item goes, and that nothing is sent before the server's answer.
#include "Source/D2Client/UI/MoveRules.h"
#include "Source/StormMac/Win32Posix/Tests/PadTest.h"

#include <initializer_list>

using namespace D2Client::UI;

namespace {

constexpr int kTradePage = 2;
constexpr uint32_t kLimit = MoveGate::kLimitTicks;

MovePanels Open(bool bCube, bool bStash) {
    MovePanels t;
    t.bPlaying = true;
    t.bCube = bCube;
    t.bStash = bStash;
    return t;
}

void TestOpenPage() {
    PAD_CHECK(OpenMovePage(Open(true, false)) == kMoveCube);
    PAD_CHECK(OpenMovePage(Open(false, true)) == kMoveStash);
    PAD_CHECK(OpenMovePage(Open(false, false)) == kMoveNoPage);
    PAD_CHECK(OpenMovePage(Open(true, true)) == kMoveNoPage);
    for (const bool bCube : {true, false}) {
        MovePanels t = Open(bCube, !bCube);
        t.bTradeOrNpc = true;
        PAD_CHECK(OpenMovePage(t) == kMoveNoPage);
        t = Open(bCube, !bCube);
        t.bPlaying = false;
        PAD_CHECK(OpenMovePage(t) == kMoveNoPage);
    }
}

void TestTarget() {
    PAD_CHECK(MoveTarget(kMoveBag, kMoveCube, false) == kMoveCube);
    PAD_CHECK(MoveTarget(kMoveCube, kMoveCube, false) == kMoveBag);
    PAD_CHECK(MoveTarget(kMoveBag, kMoveStash, false) == kMoveStash);
    PAD_CHECK(MoveTarget(kMoveStash, kMoveStash, false) == kMoveBag);
    // The cube: never into itself, but in and out of the stash as in the original.
    PAD_CHECK(MoveTarget(kMoveBag, kMoveCube, true) == kMoveNoPage);
    PAD_CHECK(MoveTarget(kMoveBag, kMoveStash, true) == kMoveStash);
    PAD_CHECK(MoveTarget(kMoveStash, kMoveStash, true) == kMoveBag);
    // A page that isn't open, a trade's, or none.
    PAD_CHECK(MoveTarget(kMoveStash, kMoveCube, false) == kMoveNoPage);
    PAD_CHECK(MoveTarget(kMoveCube, kMoveStash, false) == kMoveNoPage);
    PAD_CHECK(MoveTarget(kTradePage, kMoveCube, false) == kMoveNoPage);
    PAD_CHECK(MoveTarget(kMoveBag, kMoveNoPage, false) == kMoveNoPage);
    PAD_CHECK(MoveTarget(kMoveNoPage, kMoveNoPage, false) == kMoveNoPage);

    PAD_CHECK(MayPlaceOn(kMoveBag, kMoveNoPage));
    PAD_CHECK(MayPlaceOn(kMoveCube, kMoveCube));
    PAD_CHECK(!MayPlaceOn(kMoveCube, kMoveNoPage));
    PAD_CHECK(!MayPlaceOn(kMoveCube, kMoveStash));
    PAD_CHECK(!MayPlaceOn(kMoveNoPage, kMoveNoPage));

    PAD_CHECK(MayReturnTo(kMoveBag, false, false));
    PAD_CHECK(MayReturnTo(kMoveCube, true, false) && !MayReturnTo(kMoveCube, false, true));
    PAD_CHECK(MayReturnTo(kMoveStash, false, true) && !MayReturnTo(kMoveStash, true, false));
    PAD_CHECK(!MayReturnTo(kTradePage, true, true) && !MayReturnTo(kMoveNoPage, true, true));
}

void TestSteps() {
    MoveGate t;
    PAD_CHECK(t.IsIdle() && !t.HoldsHand(kMoveHandOurs));
    PAD_CHECK(t.Step(true, kMoveHandEmpty, 100, 0, 0) == kMoveDone);
    t.Lifted(100, 0);
    PAD_CHECK(!t.IsIdle() && t.HoldsHand(kMoveHandEmpty));
    PAD_CHECK(t.Step(true, kMoveHandEmpty, 100, 0, 0) == kMoveWait);
    PAD_CHECK(t.Step(true, kMoveHandEmpty, 103, 0, 0) == kMoveWait);
    PAD_CHECK(t.Step(true, kMoveHandOurs, 104, 0, 0) == kMovePlace);
    PAD_CHECK(t.HoldsHand(kMoveHandOurs));
    // The game takes an action only every 250 ms with others: asked again until it is sent.
    PAD_CHECK(t.Step(true, kMoveHandOurs, 105, 0, 0) == kMovePlace);
    t.Placed(105);
    PAD_CHECK(t.Step(true, kMoveHandOurs, 106, 0, 0) == kMoveWait);
    PAD_CHECK(t.HoldsHand(kMoveHandOurs));
    PAD_CHECK(t.Step(true, kMoveHandEmpty, 107, 0, 0) == kMoveDone);
    PAD_CHECK(t.IsIdle());
}

// The lift stays ours after the limit: the player may use the hand, but the item goes back when it comes.
void TestLate() {
    for (const uint32_t nLag : {0u, 25u}) {
        MoveGate t;
        t.Lifted(100, 0);
        PAD_CHECK(t.Step(true, kMoveHandEmpty, 100 + kLimit + nLag - 1, nLag, 0) == kMoveWait);
        PAD_CHECK(t.HoldsHand(kMoveHandEmpty));
        PAD_CHECK(t.Step(true, kMoveHandEmpty, 100 + kLimit + nLag, nLag, 0) == kMoveWait);
        PAD_CHECK(!t.HoldsHand(kMoveHandEmpty) && !t.IsIdle());
        PAD_CHECK(t.Step(true, kMoveHandEmpty, 90000, nLag, 0) == kMoveWait && !t.IsIdle());
        PAD_CHECK(t.HoldsHand(kMoveHandOurs));  // before the next step has seen it
        PAD_CHECK(t.Step(true, kMoveHandOurs, 90001, nLag, 0) == kMovePlaceBack);
        PAD_CHECK(t.HoldsHand(kMoveHandOurs));
        PAD_CHECK(t.Step(true, kMoveHandOurs, 90002, nLag, 0) == kMovePlaceBack);
        t.Placed(90002);
        PAD_CHECK(t.Step(true, kMoveHandOurs, 90003, nLag, 0) == kMoveWait && t.HoldsHand(kMoveHandOurs));
        PAD_CHECK(t.Step(true, kMoveHandEmpty, 90004, nLag, 0) == kMoveDone && t.IsIdle());
        t.Lifted(90005, 0);
        PAD_CHECK(t.Step(true, kMoveHandOurs, 90006, nLag, 0) == kMovePlace);  // the next move is no late one

        t.Placed(301);
        PAD_CHECK(t.Step(true, kMoveHandOurs, 300 + kLimit + nLag, nLag, 0) == kMoveWait);
        PAD_CHECK(t.Step(true, kMoveHandOurs, 301 + kLimit + nLag, nLag, 0) == kMoveForget && t.IsIdle());
    }
}

MoveGate After(uint32_t nTicks) {
    MoveGate t;
    t.Lifted(10, 0);
    t.Step(true, kMoveHandEmpty, 10 + nTicks, 0, 0);
    return t;
}

void TestForget() {
    for (const uint32_t nTicks : {1u, kLimit, 20 * kLimit}) {
        const uint32_t nNow = 11 + nTicks;
        MoveGate t = After(nTicks);
        PAD_CHECK(t.Step(true, kMoveHandOther, nNow, 0, 0) == kMoveForget && t.IsIdle());
        for (const MoveHand eHand : {kMoveHandEmpty, kMoveHandOurs, kMoveHandOther}) {
            t = After(nTicks);
            PAD_CHECK(t.Step(false, eHand, nNow, 0, 0) == kMoveForget && t.IsIdle());
        }
    }
    const auto Holding = [] {
        MoveGate t = After(0);
        t.Step(true, kMoveHandOurs, 11, 0, 0);
        return t;
    };
    for (const MoveHand eHand : {kMoveHandEmpty, kMoveHandOther}) {
        MoveGate t = Holding();
        PAD_CHECK(t.Step(true, eHand, 12, 0, 0) == kMoveForget && t.IsIdle());
    }
    MoveGate t = Holding();
    PAD_CHECK(t.Step(false, kMoveHandOurs, 12, 0, 0) == kMoveForget && t.IsIdle());
    t = Holding();
    PAD_CHECK(t.Step(true, kMoveHandOurs, 11 + kLimit, 0, 0) == kMoveForget && t.IsIdle());
    t = Holding();
    t.End();
    PAD_CHECK(!t.HoldsHand(kMoveHandOurs) && t.Step(true, kMoveHandOurs, 12, 0, 0) == kMoveDone);
}

// A refused lift gets no answer: the answer to a ping sent after it ends the move.
void TestPings() {
    constexpr uint32_t kAfter = MoveGate::kAfterPingTicks;
    MovePings p;
    p.Answered();  // of the game before
    PAD_CHECK(p.SentCount() == 0 && p.AnsweredCount() == 0);
    p.Sent();
    p.Sent();
    p.Answered();
    MoveGate t;
    t.Lifted(100, p.SentCount());
    p.Answered();  // sent before the lift
    PAD_CHECK(t.Step(true, kMoveHandEmpty, 110, 0, p.AnsweredCount()) == kMoveWait);
    PAD_CHECK(t.Step(true, kMoveHandEmpty, 9000, 0, p.AnsweredCount()) == kMoveWait && !t.IsIdle());
    p.Sent();
    PAD_CHECK(t.Step(true, kMoveHandEmpty, 9900, 0, p.AnsweredCount()) == kMoveWait && !t.IsIdle());
    p.Answered();
    PAD_CHECK(t.Step(true, kMoveHandEmpty, 10000, 0, p.AnsweredCount()) == kMoveWait);
    p.Sent();
    p.Answered();  // a second one doesn't start the wait again
    PAD_CHECK(t.Step(true, kMoveHandEmpty, 10000 + kAfter - 1, 0, p.AnsweredCount()) == kMoveWait && !t.IsIdle());
    MoveGate tItem = t;
    PAD_CHECK(tItem.Step(true, kMoveHandOurs, 10000 + kAfter, 0, p.AnsweredCount()) == kMovePlaceBack);
    PAD_CHECK(t.Step(true, kMoveHandEmpty, 10000 + kAfter, 0, p.AnsweredCount()) == kMoveForget && t.IsIdle());
    PAD_CHECK(!t.HoldsHand(kMoveHandOurs) && t.Step(true, kMoveHandOurs, 10001 + kAfter, 0, p.AnsweredCount()) == kMoveDone);

    // The next move waits for a ping of its own, and before the limit too.
    t.Lifted(20000, p.SentCount());
    PAD_CHECK(t.Step(true, kMoveHandEmpty, 20000 + kAfter, 0, p.AnsweredCount()) == kMoveWait && !t.IsIdle());
    p.Sent();
    p.Answered();
    PAD_CHECK(t.Step(true, kMoveHandEmpty, 20001, 0, p.AnsweredCount()) == kMoveWait);
    PAD_CHECK(t.Step(true, kMoveHandOurs, 20002, 0, p.AnsweredCount()) == kMovePlace);
    PAD_CHECK(t.Step(true, kMoveHandOurs, 20001 + kAfter, 0, p.AnsweredCount()) == kMovePlace);

    p.Sent();
    p.Reset();
    PAD_CHECK(p.SentCount() == 0 && p.AnsweredCount() == 0);
}

}  // namespace

void TestMoveRules() {
    TestOpenPage();
    TestTarget();
    TestSteps();
    TestLate();
    TestForget();
    TestPings();
}
