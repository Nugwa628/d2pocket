// Wi-Fi play: a character and its stash as bytes and back (WifiBundle.h); every changed byte and every cut is refused.
#include <algorithm>
#include <cstring>

#include "Source/StormMac/Win32Posix/Tests/WifiEmpty.h"
#include "Source/StormMac/Win32Posix/Tests/WifiSamples.h"

using namespace WifiSamples;

namespace {

Reading Open(const Bytes& a, Bundle* pt = nullptr) {
    Bundle t;
    return Unpack(a.data(), a.size(), pt ? pt : &t);
}

// The print over everything made right again, as another D2Pocket or a liar would.
Bytes Signed(Bytes a) {
    const Print tAll = PrintOf(a.data(), a.size() - 32);
    std::copy(tAll.begin(), tAll.end(), a.end() - 32);
    return a;
}

Bytes Packed(Bundle t) {
    Bytes a;
    CHECK(Pack(&t, &a));
    return a;
}

bool SameBundle(const Bundle& a, const Bundle& b) {
    return a.nHosting == b.nHosting && a.nSeat == b.nSeat && a.nNumber == b.nNumber && a.nFrame == b.nFrame && a.aCharacter == b.aCharacter &&
           a.eStash == b.eStash && a.aStash == b.aStash && a.tStash == b.tStash && a.tBaseCharacter == b.tBaseCharacter &&
           a.tBaseStash == b.tBaseStash && a.tAll == b.tAll;
}

void TestThereAndBack() {
    const size_t aCharacters[] = {1, 335, kMostCharacter}, aStashes[] = {1, 5000, kMostStash};
    for (size_t nCharacter : aCharacters) {
        for (StashKind eStash : {StashKind::None, StashKind::Same, StashKind::Whole}) {
            for (size_t nStash : aStashes) {
                Bundle t = ABundle(eStash, nCharacter, eStash == StashKind::Whole ? nStash : 0), tBack;
                Bytes a;
                CHECK(Pack(&t, &a));
                CHECK(a.size() == kBundleHead + t.aCharacter.size() + t.aStash.size() + 32 && a.size() <= kMostPacked);
                CHECK(Open(a, &tBack) == Reading::Good && SameBundle(t, tBack));
                CHECK(t.tAll == PrintOf(a.data(), a.size() - 32));
                CHECK(eStash != StashKind::Whole || t.tStash == PrintOf(t.aStash.data(), t.aStash.size()));
            }
        }
    }
}

// Released phones will expect exactly this.
void TestLayout() {
    const uint8_t aHead[kBundleHead - 96] = {'D', '2', 'P', 'B', 0, 0, 136, 0, 8, 7, 6, 5, 4, 3, 2, 1, 0x14, 0x13, 0x12, 0x11,
                                             0x24, 0x23, 0x22, 0x21, 0x34, 0x33, 0x32, 0x31, 3, 0, 0, 0, 1, 0, 0, 0, 2, 0, 0, 0};
    Bundle t = ABundle(StashKind::Whole, 3, 2);
    Bytes a;
    CHECK(Pack(&t, &a));
    CHECK(a.size() == 136 + 3 + 2 + 32);
    CHECK(memcmp(a.data(), aHead, sizeof aHead) == 0);
    CHECK(memcmp(&a[40], t.tStash.data(), 32) == 0 && memcmp(&a[72], t.tBaseCharacter.data(), 32) == 0 && memcmp(&a[104], t.tBaseStash.data(), 32) == 0);
    CHECK(a[136] == 0x55 && a[138] == 0x57 && a[139] == 0xAA && a[140] == 0xAB);
}

void TestChangedAndCut() {
    for (StashKind eStash : {StashKind::None, StashKind::Same, StashKind::Whole}) {
        const Bytes a = Packed(ABundle(eStash, 400, eStash == StashKind::Whole ? 300 : 0));
        int nPassed = 0;
        for (size_t i = 0; i < a.size(); i++) {
            for (uint8_t nFlip : {0x01, 0x80, 0xFF}) {
                Bytes aBad = a;
                aBad[i] ^= nFlip;
                nPassed += Open(aBad) != Reading::Broken;
            }
            nPassed += Open(Bytes(a.begin(), a.begin() + i)) != Reading::Broken;
        }
        CHECK(nPassed == 0);
        Bytes aMore = a;
        aMore.push_back(0);
        CHECK(Open(aMore) == Reading::Broken);
        CHECK(Open(Signed(aMore)) == Reading::Broken);
    }
    CHECK(Unpack(nullptr, 0, nullptr) == Reading::Broken);
}

void TestLies() {
    const Bytes aWhole = Packed(ABundle(StashKind::Whole, 40, 30)), aSame = Packed(ABundle(StashKind::Same, 40, 0)), aNone = Packed(ABundle(StashKind::None, 40, 0));
    const auto Bad = [](Bytes a, size_t nAt, uint8_t n) {
        a[nAt] = n;
        return Open(Signed(a)) == Reading::Broken;
    };
    CHECK(Open(Signed(aWhole)) == Reading::Good);
    CHECK(Bad(aWhole, 32, 0) && Bad(aWhole, 32, 2) && Bad(aWhole, 32, 3));
    CHECK(Bad(aWhole, 33, 1) && Bad(aWhole, 35, 1));
    CHECK(Bad(aSame, 32, 0) && Bad(aSame, 32, 1));
    CHECK(Bad(aNone, 32, 1) && Bad(aNone, 32, 2) && Bad(aNone, 40, 1));
    CHECK(Bad(aWhole, 40, aWhole[40] ^ 1));
    CHECK(Bad(aWhole, 28, 0) && Bad(aWhole, 28, 39) && Bad(aWhole, 28, 41) && Bad(aWhole, 31, 0xFF));
    CHECK(Bad(aWhole, 36, 29) && Bad(aWhole, 36, 31) && Bad(aWhole, 39, 0xFF));
    CHECK(Bad(aWhole, 6, 135) && Bad(aWhole, 6, 137) && Bad(aWhole, 7, 0xFF));
    Bytes aEmpty = aSame;
    std::fill(&aEmpty[40], &aEmpty[72], 0);
    CHECK(Open(Signed(aEmpty)) == Reading::Broken);
    // Sizes that only fit together when a sum runs over.
    Bytes aOver = aWhole;
    std::fill(&aOver[28], &aOver[32], 0xFF);
    aOver[36] = 71;
    CHECK(Open(Signed(aOver)) == Reading::Broken);
}

void TestLimits() {
    Bytes a{1, 2, 3};
    const auto Refused = [&](Bundle t) { return !Pack(&t, &a) && a == Bytes{1, 2, 3} && t.tAll == Print{}; };
    CHECK(Refused(ABundle(StashKind::None, 0, 0)));
    CHECK(Refused(ABundle(StashKind::None, kMostCharacter + 1, 0)));
    CHECK(Refused(ABundle(StashKind::Whole, 1, 0)));
    CHECK(Refused(ABundle(StashKind::Whole, 1, kMostStash + 1)));
    CHECK(Refused(ABundle(StashKind::None, 1, 1)));
    CHECK(Refused(ABundle(StashKind::Same, 1, 1)));
    CHECK(Refused(ABundle((StashKind)3, 1, 0)));
    Bundle t = ABundle(StashKind::Same, 1, 0);
    t.tStash = {};
    CHECK(Refused(t));
    t = ABundle(StashKind::None, 1, 0);
    t.tStash[31] = 1;
    CHECK(Refused(t));

    const auto Grown = [](StashKind eStash, size_t nCharacter, size_t nStash, size_t nAt) {
        Bytes a = Packed(ABundle(eStash, nCharacter, nStash));
        const bool bCharacter = nAt == 28;
        a.insert(a.end() - 32, 1, 0);
        const uint32_t n = (uint32_t)(bCharacter ? nCharacter : nStash) + 1;
        for (int i = 0; i < 4; i++) {
            a[nAt + i] = (uint8_t)(n >> (8 * i));
        }
        if (!bCharacter) {
            const Print tStash = PrintOf(&a[136 + nCharacter], n);
            std::copy(tStash.begin(), tStash.end(), &a[40]);
        }
        return Open(Signed(a));
    };
    CHECK(Grown(StashKind::None, 100, 0, 28) == Reading::Good && Grown(StashKind::None, kMostCharacter, 0, 28) == Reading::Broken);
    CHECK(Grown(StashKind::Whole, 1, 100, 36) == Reading::Good && Grown(StashKind::Whole, 1, kMostStash, 36) == Reading::Broken);
}

void TestLaterVersion() {
    const Bytes a = Packed(ABundle(StashKind::Whole, 40, 30));
    const auto Later = [&](size_t nMore) {
        Bytes aLater = a;
        aLater.insert(aLater.begin() + kBundleHead, nMore, 0xEE);
        aLater[6] = (uint8_t)(kBundleHead + nMore);
        aLater[7] = (uint8_t)((kBundleHead + nMore) >> 8);
        return Signed(aLater);
    };
    Bundle tOld, tLater;
    CHECK(Open(a, &tOld) == Reading::Good);
    for (size_t nMore : {size_t(1), size_t(32), kMostBundleHead - kBundleHead}) {
        CHECK(Open(Later(nMore), &tLater) == Reading::Good);
        CHECK(tLater.aCharacter == tOld.aCharacter && tLater.aStash == tOld.aStash && tLater.nNumber == tOld.nNumber);
    }
    CHECK(Open(Later(kMostBundleHead - kBundleHead + 1)) == Reading::Broken);
    Bytes aFull = Packed(ABundle(StashKind::Whole, kMostCharacter, kMostStash));
    aFull.insert(aFull.begin() + kBundleHead, kMostBundleHead - kBundleHead, 0);
    aFull[6] = 0;
    aFull[7] = (uint8_t)(kMostBundleHead >> 8);
    CHECK(aFull.size() == kMostPacked && Open(Signed(aFull)) == Reading::Good);
    for (int nBit = 0; nBit < 16; nBit++) {
        Bytes aNeeds = a;
        aNeeds[4 + nBit / 8] = (uint8_t)(1 << nBit % 8);
        CHECK(Open(aNeeds) == Reading::Broken);
        Bundle tUntouched;
        CHECK(Open(Signed(aNeeds), &tUntouched) == Reading::Newer && tUntouched.aCharacter.empty());
    }
}

void TestPieces() {
    const Bytes a = Packed(ABundle(StashKind::Whole, 9000, 30000));
    Pieces t;
    CHECK(!t.Add(a.data(), 0) && !t.Add(a.data(), 1) && !t.IsWhole() && t.Take().empty());
    CHECK(!t.Begin(0) && !t.Begin(kMostPacked + 1));
    for (int nRound = 0; nRound < 2; nRound++) {
        CHECK(t.Begin(a.size()));
        CHECK(!t.Begin(a.size()));
        for (size_t n = 0; n < a.size(); n += kBundlePiece) {
            CHECK(!t.IsWhole() && t.Take().empty());
            CHECK(t.Add(&a[n], std::min(kBundlePiece, a.size() - n)));
        }
        CHECK(t.IsWhole() && t.Take() == a && !t.IsWhole());
    }
    for (size_t nWrong : {size_t(0), size_t(1), kBundlePiece - 1, kBundlePiece + 1}) {
        CHECK(t.Begin(a.size()) && !t.Add(a.data(), nWrong) && !t.Add(a.data(), kBundlePiece));
    }
    CHECK(t.Begin(10) && !t.Add(a.data(), 11));
    CHECK(t.Begin(10) && t.Add(a.data(), 10) && t.IsWhole() && !t.Add(a.data(), 1) && !t.IsWhole());
    CHECK(t.Begin(kMostPacked));
    t.Drop();
    CHECK(t.Begin(1) && t.Add(a.data(), 1) && t.Take() == Bytes{a[0]});
}

void TestPrint() {
    const Print tAbc = {0xBA, 0x78, 0x16, 0xBF, 0x8F, 0x01, 0xCF, 0xEA, 0x41, 0x41, 0x40, 0xDE, 0x5D, 0xAE, 0x22, 0x23,
                        0xB0, 0x03, 0x61, 0xA3, 0x96, 0x17, 0x7A, 0x9C, 0xB4, 0x10, 0xFF, 0x61, 0xF2, 0x00, 0x15, 0xAD};
    CHECK(PrintOf((const uint8_t*)"abc", 3) == tAbc);
}

}  // namespace

int main() {
    TestPrint();
    TestThereAndBack();
    TestLayout();
    TestChangedAndCut();
    TestLies();
    TestLimits();
    TestLaterVersion();
    TestPieces();
    return Result();
}
