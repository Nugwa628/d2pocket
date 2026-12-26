// Auto-refill's rules (D2Client/Input/RefillRules.h): what goes into the belt and the stacks, and when a pickup may be sent.
#include <string.h>

#include <initializer_list>

#include "Source/D2Client/Input/RefillRules.h"
#include "Source/StormMac/Win32Posix/Tests/PadTest.h"

using namespace D2Client::Input;

namespace {

PotionKind KindOf(const char* szCode) {
    uint32_t nCode = 0x20202020;
    memcpy(&nCode, szCode, strlen(szCode));
    return PotionKindOf(nCode);
}

void TestPotionKinds() {
    for (const char* sz : {"hp1", "hp2", "hp3", "hp4", "hp5"}) {
        PAD_CHECK(KindOf(sz) == kPotionHealing);
    }
    for (const char* sz : {"mp1", "mp2", "mp3", "mp4", "mp5"}) {
        PAD_CHECK(KindOf(sz) == kPotionMana);
    }
    PAD_CHECK(KindOf("rvs") == kPotionRejuvenation);
    PAD_CHECK(KindOf("rvl") == kPotionRejuvenation);
    for (const char* sz : {"hp0", "hp6", "mp6", "hp", "hp1x", "rv1", "rvx", "vps", "yps", "wms", "gpl", "opl", "tsc", "elx", "HP1", "xp1", "ph1", ""}) {
        PAD_CHECK(KindOf(sz) == kPotionNone);
    }
}

BeltColumn Holds(PotionKind eKind) {
    return {false, false, eKind};
}

void TestBelt() {
    const BeltColumn tEmpty;
    BeltMemory tMemory;
    BeltColumn aBelt[kBeltColumns] = {Holds(kPotionHealing), Holds(kPotionMana), tEmpty, tEmpty};
    tMemory.Note(aBelt);

    PAD_CHECK(tMemory.Accepts(aBelt, 4, kPotionHealing));
    PAD_CHECK(tMemory.Accepts(aBelt, 13, kPotionMana));
    PAD_CHECK(!tMemory.Accepts(aBelt, 4, kPotionMana));
    PAD_CHECK(!tMemory.Accepts(aBelt, -1, kPotionHealing));  // no place: it would go into the bag
    PAD_CHECK(!tMemory.Accepts(aBelt, 2, kPotionHealing));   // empty since the game began
    PAD_CHECK(!tMemory.Accepts(aBelt, 2, kPotionNone));

    // The last one drunk: the column is still a healing one, and only that.
    aBelt[0] = tEmpty;
    tMemory.Note(aBelt);
    PAD_CHECK(tMemory.Accepts(aBelt, 0, kPotionHealing));
    PAD_CHECK(!tMemory.Accepts(aBelt, 0, kPotionMana));
    PAD_CHECK(!tMemory.Accepts(aBelt, 0, kPotionRejuvenation));

    // The potions above are still moving down.
    aBelt[0].bEmpty = false;
    PAD_CHECK(!tMemory.Accepts(aBelt, 0, kPotionHealing));

    // The last kind counts, also when it is none of ours.
    aBelt[0] = Holds(kPotionMana);
    tMemory.Note(aBelt);
    aBelt[0] = tEmpty;
    PAD_CHECK(!tMemory.Accepts(aBelt, 0, kPotionHealing));
    PAD_CHECK(tMemory.Accepts(aBelt, 0, kPotionMana));
    aBelt[0] = Holds(kPotionNone);
    tMemory.Note(aBelt);
    PAD_CHECK(!tMemory.Accepts(aBelt, 4, kPotionNone));
    aBelt[0] = tEmpty;
    PAD_CHECK(!tMemory.Accepts(aBelt, 0, kPotionMana));

    // Another game.
    tMemory = {};
    PAD_CHECK(!tMemory.Accepts(aBelt, 0, kPotionMana));
}

void TestStacks() {
    PAD_CHECK(FitsStacks(50, true, 50, 0));
    PAD_CHECK(!FitsStacks(51, true, 50, 0));
    PAD_CHECK(FitsStacks(51, true, 50, 500));  // the rest goes on to the bag's stacks
    PAD_CHECK(FitsStacks(100, true, 50, 50));
    PAD_CHECK(!FitsStacks(101, true, 50, 50));
    PAD_CHECK(FitsStacks(51, true, 0, 500));
    PAD_CHECK(FitsStacks(20, false, 0, 20));
    PAD_CHECK(!FitsStacks(20, false, 500, 0));  // what is thrown from the hand is not filled
    PAD_CHECK(!FitsStacks(20, false, 500, 19));
    PAD_CHECK(!FitsStacks(1, true, 0, 0));
    PAD_CHECK(!FitsStacks(0, true, 50, 50));  // a number the client does not know

    PAD_CHECK(IsQuiverLow(262, 350));  // 88 free of 350
    PAD_CHECK(!IsQuiverLow(263, 350));
    PAD_CHECK(IsQuiverLow(375, 500));
    PAD_CHECK(!IsQuiverLow(376, 500));
    PAD_CHECK(!IsQuiverLow(350, 350));
    PAD_CHECK(!IsQuiverLow(400, 350));
    PAD_CHECK(!IsQuiverLow(0, 0));
}

void TestGate() {
    PickupGate tGate;
    PAD_CHECK(!tGate.IsQuiet());
    uint32_t nTick = 1000;
    const auto Run = [&](uint32_t nTicks, bool bBusy = false, uint32_t nLag = 0) {
        for (uint32_t i = 0; i < nTicks; ++i) {
            tGate.Step(++nTick, bBusy, nLag);
        }
    };
    Run(PickupGate::kQuietTicks);
    PAD_CHECK(!tGate.IsQuiet());
    Run(1);
    PAD_CHECK(tGate.IsQuiet());
    Run(1, true);
    PAD_CHECK(!tGate.IsQuiet());
    Run(PickupGate::kQuietTicks);
    PAD_CHECK(tGate.IsQuiet());

    // A slow connection waits longer.
    Run(1, true, 8);
    Run(PickupGate::kQuietTicks + 7, false, 8);
    PAD_CHECK(!tGate.IsQuiet());
    Run(1, false, 8);
    PAD_CHECK(tGate.IsQuiet());

    // A slow frame is no pause, an open panel is one.
    Run(1);
    nTick += PickupGate::kGapTicks - 1;
    Run(1);
    PAD_CHECK(tGate.IsQuiet());
    nTick += PickupGate::kGapTicks;
    Run(1);
    PAD_CHECK(!tGate.IsQuiet());

    // Ended by the result, or by the limit.
    PAD_CHECK(!tGate.IsUnderWay());
    tGate.Sent(nTick);
    PAD_CHECK(tGate.IsUnderWay());
    tGate.Done();
    PAD_CHECK(!tGate.IsUnderWay());
    tGate.Sent(nTick);
    Run(PickupGate::kLimitTicks - 1);
    PAD_CHECK(tGate.IsUnderWay());
    PAD_CHECK(tGate.Step(++nTick, false, 0));  // told once: this one was refused
    PAD_CHECK(!tGate.IsUnderWay());
    PAD_CHECK(!tGate.Step(++nTick, false, 0));
    tGate.Sent(nTick);
    Run(PickupGate::kLimitTicks + 7, false, 8);
    PAD_CHECK(tGate.IsUnderWay());
    PAD_CHECK(tGate.Step(++nTick, false, 8));
    PAD_CHECK(PickupGate::kRefusedTicks > PickupGate::kLimitTicks);  // or the next wait would be for the same one

    // The ticks start again.
    tGate.Sent(nTick);
    nTick = 0;
    Run(1);
    PAD_CHECK(!tGate.IsUnderWay());
    PAD_CHECK(!tGate.IsQuiet());
}

}  // namespace

void TestRefillRules() {
    TestPotionKinds();
    TestBelt();
    TestStacks();
    TestGate();
}
