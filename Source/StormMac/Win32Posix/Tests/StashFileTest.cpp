// The shared stash on the disk, saved together with a character (StashFile.h), and its wire format (StashWire.h).
//
//   ninja -C <modern build> d2_stash_file_test && <modern build>/d2_stash_file_test
#if !defined(_WIN32) && D2_BACKEND_POSIX

#include <stdio.h>
#include <string.h>

#include "Source/StormMac/Win32Posix/StashFile.h"
#include "Source/StormMac/Win32Posix/StashWire.h"

namespace {

int g_nChecks = 0;
int g_nFailures = 0;

void Check(bool bOk, const char* szWhat, int nLine, long nCase = -1) {
    ++g_nChecks;
    if (!bOk && ++g_nFailures <= 60) {
        fprintf(stderr, "FAIL line %d: %s (case %ld)\n", nLine, szWhat, nCase);
    }
}
#define CHECK(x) Check((x), #x, __LINE__)
#define CHECK_AT(x, n) Check((x), #x, __LINE__, (long)(n))

void TestWire() {
    using namespace StashWire;
    OpenTab tOpen{};
    CHECK(UnpackOpenTab(PackOpenTab({kTabShared, 4}), &tOpen) && tOpen.eTab == kTabShared && tOpen.nPage == 4);
    CHECK(!UnpackOpenTab(PackOpenTab({kTabShared, 5}), &tOpen) && !UnpackOpenTab(PackOpenTab({kTabGems, 1}), &tOpen));
    CHECK(!UnpackOpenTab(kTabCount, &tOpen) && !UnpackOpenTab(0x10001, &tOpen) && !UnpackOpenTab(0xFFFFFFFF, &tOpen));
    Take tTake{};
    CHECK(UnpackTake(PackTake({0xFEDC, kTakeMax, kToCube}), &tTake) && tTake.nItemNumber == 0xFEDC &&
          tTake.nCount == kTakeMax && tTake.eTarget == kToCube);
    CHECK(!UnpackTake(PackTake({1, 2, kToBag}), &tTake) && !UnpackTake(PackTake({1, 0, kToBag}), &tTake));
    CHECK(!UnpackTake(PackTake({1, 3, kToPointer}), &tTake) && !UnpackTake(0x03010001, &tTake));
    CHECK(!IsCommand(0xFF) && IsCommand(kCmdOpenTab) && IsCommand(kCmdGoldOut) && !IsCommand(kEndCommand));

    Packet tPacket;
    tPacket.eKind = kMessage;
    tPacket.ePlace = kTabShared;
    tPacket.nPage = 4;
    tPacket.nCount = 99;
    tPacket.nItemNumber = 0x1234;
    tPacket.nText = kTextLeftOver;
    tPacket.nValue = 0xFEDCBA98;
    uint8_t aBytes[kPacketSize];
    Encode(tPacket, aBytes);
    const uint8_t aWant[kPacketSize] = {0x2B, 3, 1, 4, 99, 0, 0x34, 0x12, kTextLeftOver, 0, 0x98, 0xBA, 0xDC, 0xFE, 0, 0};
    CHECK(memcmp(aBytes, aWant, sizeof(aWant)) == 0);
    Packet tBack;
    CHECK(Decode(aBytes, &tBack) && tBack.eKind == kMessage && tBack.ePlace == kTabShared && tBack.nPage == 4 && tBack.nCount == 99 &&
          tBack.nItemNumber == 0x1234 && tBack.nText == kTextLeftOver && tBack.nValue == 0xFEDCBA98);
    const uint8_t aBad[][2] = {{0, 0x2C}, {1, kPacketKindCount}, {2, kTabCount}, {3, 5}, {4, 100}, {8, kTextCount}, {9, 1}};
    for (const auto& t : aBad) {
        uint8_t aChanged[kPacketSize];
        memcpy(aChanged, aWant, sizeof(aWant));
        aChanged[t[0]] = t[1];
        CHECK_AT(!Decode(aChanged, &tBack), t[0]);
    }
    for (uint32_t i = 1; i < kTextCount; i++) {
        CHECK_AT(*Words(i) != 0, i);
    }
    CHECK(!*Words(kTextNone) && !*Words(kTextCount) && !*Words(0xFFFFFFFF));
}

}  // namespace

int main() {
    TestWire();
    printf("%d checks, %d failures\n", g_nChecks, g_nFailures);
    return g_nFailures ? 1 : 0;
}

#endif  // !defined(_WIN32) && D2_BACKEND_POSIX
