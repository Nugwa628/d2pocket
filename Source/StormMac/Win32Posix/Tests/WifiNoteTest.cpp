// A guest's note and the guest's rules (WifiNote.h), without the game.
#if D2_WIFI_PLAY

#include "Source/StormMac/Win32Posix/Tests/WifiDisk.h"

#include <atomic>
#include <chrono>
#include <thread>

#include "Source/StormMac/Win32Posix/Tests/WifiEmpty.h"
#include "Source/StormMac/Win32Posix/PhoneSetupInternal.h"
#include "Source/StormMac/Win32Posix/WifiNote.h"

using namespace Win32Posix::Wifi;
using namespace Win32Posix::Wifi::NoteFile;
using OnDisk::State;

namespace {

constexpr size_t kCopy = 0x4000;
constexpr int kVersion1 = (int)0x9A570601;

Print P(const std::string& s) { return s.empty() ? Print{} : PrintOf((const uint8_t*)s.data(), s.size()); }

Note MakeNote(uint32_t nWritten) {
    Note t;
    t.nId = 0xABCDEF;
    t.tAge = {200, 100, 1800000000};
    t.tCollect.aId.fill(1);
    t.tCollect.aKey.fill(2);
    t.sHost = "Maira";
    t.sPatchSha = std::string(64, 'f');
    t.tOwner = {"Bram", 3, 1700000000};
    t.bExpansion = t.bStash = true;
    t.nLevel = 42;
    t.nSeed = 77;
    t.nHosting = 0x1122334455667788;
    t.nSeat = 2;
    t.tWritten = {nWritten, {P("A" + std::to_string(nWritten)), P("S" + std::to_string(nWritten))}};
    return t;
}
Note FullNote() {
    Note t = MakeNote(4);
    t.sHost = t.sGame = t.sPatchSha = t.tOwner.sName = std::string(255, 'x');
    for (uint32_t i = 0; i < kMostTries; i++) {
        t.aTries.push_back({5 + i, {P("a"), P("b")}});
    }
    for (size_t i = 0; i < kMostSingles; i++) {
        t.tRecord.aSingles.push_back({'r', (char)('0' + i / 10), (char)('0' + i % 10), ' '});
    }
    t.tRecord.abPages[3] = t.tRecord.bGold = true;
    return t;
}
std::string File() { return PathOf(Disk::The().sRoot, 0xABCDEF); }
const std::string kFile = "WifiNote-0000000000abcdef.d2pnote";

State LoadNow(Note* pt, Place* ptPlace = nullptr) {
    Place tPlace;
    int nError;
    return Load(File(), pt, ptPlace ? ptPlace : &tPlace, &nError);
}
uint32_t WrittenNow() {
    Note t;
    return LoadNow(&t) == State::Whole ? t.tWritten.nNumber : UINT32_MAX;
}
void FixSum(std::string* ps, size_t nCopy) {
    const uint32_t n = PhoneSetup::Crc32(0, ps->data() + nCopy * kCopy, kCopy - 4);
    for (int i = 0; i < 4; i++) {
        (*ps)[(nCopy + 1) * kCopy - 4 + i] = (char)(n >> 8 * i);
    }
}

void TestBytes() {
    Disk::SetAll({});
    Note t;
    CHECK(LoadNow(&t) == State::Missing);
    Place tPlace;
    const Note tFull = FullNote();
    CHECK(Make(File(), tFull, &tPlace) == 0);
    CHECK(LoadNow(&t) == State::Whole);
    CHECK(t.nId == tFull.nId && t.tAge.nAll == 200 && t.tAge.nKept == 100 && t.tAge.nSeen == 1800000000 && t.bRemind && t.tCollect.aId == tFull.tCollect.aId &&
          t.tCollect.aKey == tFull.tCollect.aKey && t.sHost == tFull.sHost && t.sGame == tFull.sGame && t.sPatchSha == tFull.sPatchSha);
    CHECK(t.tOwner.sName == tFull.tOwner.sName && t.tOwner.nClass == 3 && t.tOwner.nMade == 1700000000 && !t.bHardcore && t.bExpansion &&
          t.nLevel == 42 && t.nSeed == 77 && t.nHosting == tFull.nHosting && t.nSeat == 2 && t.bStash);
    CHECK(t.tWritten.nNumber == 4 && t.tWritten.tPrints.tCharacter == P("A4") && t.tWritten.tPrints.tStash == P("S4"));
    CHECK(t.aTries.size() == kMostTries && t.aTries[3].nNumber == 8 && t.tRecord.aSingles == tFull.tRecord.aSingles && t.tRecord.abPages[3] &&
          !t.tRecord.abPages[2] && t.tRecord.bGold && !t.tRecord.bAllStacks && !t.tRecord.bEverything);

    CHECK(Make(File(), MakeNote(4), &tPlace) == 0);
    std::string sBoth = Disk::Get(File());
    CHECK(sBoth.size() == 2 * kCopy);
    // The bytes of version 1 for good. Another sum: phones out there can't read their notes any more.
    const Print tSum = PrintOf((const uint8_t*)sBoth.data(), kCopy);
    CHECK((tSum[0] << 24 | tSum[1] << 16 | tSum[2] << 8 | tSum[3]) == kVersion1 || (printf("now %02x%02x%02x%02x\n", tSum[0], tSum[1], tSum[2], tSum[3]), false));

    CHECK(Write(&tPlace, MakeNote(5)) == 0);  // copy 0: 5, copy 1: 4
    sBoth = Disk::Get(File());
    // A changed byte in one copy leaves the other: every byte that holds something, and some of the zeros behind.
    for (size_t n = 0; n < 2 * kCopy; n += n % kCopy < 600 || n % kCopy > kCopy - 10 ? 1 : 97) {
        std::string s = sBoth;
        s[n] ^= 1;
        Disk::Put(File(), s);
        CHECK(WrittenNow() == (n < kCopy ? 4u : 5u));
        s[(n + kCopy) % (2 * kCopy)] ^= 1;
        Disk::Put(File(), s);
        CHECK(LoadNow(&t) == State::Damaged);
    }
    for (size_t n = 0; n < sBoth.size(); n += 61) {
        Disk::Put(File(), sBoth.substr(0, n));
        CHECK(n < kCopy ? LoadNow(&t) == State::Damaged : WrittenNow() == 5);
    }
    // Every number as large as it can be, with a right sum: an answer, and no memory for what is not there.
    for (size_t n = 8; n < 700; n++) {
        std::string s = sBoth;
        for (const size_t nCopy : {0, 1}) {
            s.replace(nCopy * kCopy + n, 4, 4, (char)0xFF);
            FixSum(&s, nCopy);
        }
        Disk::Put(File(), s);
        CHECK(LoadNow(&t) != State::NotNow && t.aTries.size() <= kMostTries && t.tRecord.aSingles.size() <= kMostSingles);
    }
    // A later D2Pocket wrote the last copy: this one is too old, whatever the other copy says.
    for (const size_t nCopy : {0, 1}) {
        std::string s = sBoth;
        s[nCopy * kCopy + 8] = 2;
        FixSum(&s, nCopy);
        Disk::Put(File(), s);
        CHECK(LoadNow(&t) == State::TooNew);
        s[(1 - nCopy) * kCopy + 100] ^= 1;
        Disk::Put(File(), s);
        CHECK(LoadNow(&t) == State::TooNew);
        s[nCopy * kCopy + 8] = 0;
        FixSum(&s, nCopy);
        Disk::Put(File(), s);
        CHECK(LoadNow(&t) == State::Damaged);
    }
    Note tLong = MakeNote(4);
    tLong.sHost = std::string(256, 'x');
    Disk::SetAll({});
    CHECK(Make(File(), tLong, &tPlace) == EINVAL && Disk::All().empty());
}

void TestSteps() {
    for (const Disk::Do eDo : Disk::kKills) {
        for (int nAt = 0;; nAt++) {
            Disk::SetAll({});
            Place tPlace;
            const bool bKilled = Disk::RunAndKill(eDo, nAt, [&] { return Make(File(), MakeNote(0), &tPlace); });
            Note t;
            CHECK(WrittenNow() == 0 || (bKilled && LoadNow(&t) == State::Missing));
            if (!bKilled) {
                break;
            }
        }
        // Three writes in a row, killed anywhere: the last one that had come back, or the next.
        for (int nAt = 0;; nAt++) {
            Disk::SetAll({});
            Place tPlace;
            CHECK(Make(File(), MakeNote(0), &tPlace) == 0);
            const bool bKilled = Disk::RunAndKill(eDo, nAt, [&]() -> int {
                for (uint32_t i = 1; i <= 3; i++) {
                    if (Write(&tPlace, MakeNote(i)) != 0) {
                        return 1;
                    }
                    Disk::Put(Disk::The().sRoot + "/back", std::to_string(i));
                }
                return 0;
            });
            const std::string sBack = Disk::Get(Disk::The().sRoot + "/back");
            // The power cut takes the test's own file with it, so there the step tells: two for each write.
            const uint32_t nBack = eDo >= Disk::Do::Power ? (uint32_t)nAt / 2 : (uint32_t)atoi(sBack.c_str());
            const uint32_t nNow = WrittenNow();
            CHECK(nNow == std::min(nBack, 3u) || nNow == nBack + 1);
            CHECK(Disk::Get(File()).size() == 2 * kCopy);
            if (!bKilled) {
                CHECK(nAt == 6 && nNow == 3);
                break;
            }
        }
    }
    // Success means that not even a power cut right after it takes the note back.
    Disk::SetAll({});
    Place tLast;
    CHECK(Disk::RunAndCut([&] { return Make(File(), MakeNote(0), &tLast); }) && WrittenNow() == 0);
    for (uint32_t i = 1; i < 4; i++) {
        Note tNow;
        CHECK(LoadNow(&tNow, &tLast) == State::Whole);
        CHECK(Disk::RunAndCut([&] { return Write(&tLast, MakeNote(i)); }) && WrittenNow() == i);
    }
    // Load gives the place of the older copy: a write that is torn there leaves the newest.
    for (uint32_t i = 0; i < 4; i++) {
        Disk::SetAll({});
        Place tPlace;
        CHECK(Make(File(), MakeNote(0), &tPlace) == 0);
        for (uint32_t n = 1; n <= i; n++) {
            CHECK(Write(&tPlace, MakeNote(n)) == 0);
        }
        Note t;
        CHECK(LoadNow(&t, &tPlace) == State::Whole && t.tWritten.nNumber == i);
        CHECK(Disk::RunAndKill(Disk::Do::KillHalf, 0, [&] { return Write(&tPlace, MakeNote(9)); }) && WrittenNow() == i);
    }
    // More than two copies is no note of ours, however large.
    Disk::Put(File(), std::string(2 * kCopy + 1, 'x'));
    Note tNone;
    CHECK(LoadNow(&tNone) == State::Damaged);
    CHECK(truncate(File().c_str(), (off_t)1 << 42) == 0 && LoadNow(&tNone) == State::Damaged);
    Disk::Remove(File());
    // Failures. The copy that is good stays good however many follow, and the next write that works counts.
    for (const int nHalf : {0, 1}) {
        Disk::SetAll({});
        Place tPlace;
        CHECK(Make(File(), MakeNote(0), &tPlace) == 0 && Write(&tPlace, MakeNote(1)) == 0);
        for (uint32_t i = 2; i < 5; i++) {
            Disk::Arm(Disk::Do::Fail, nHalf, EIO);
            CHECK(Write(&tPlace, MakeNote(i)) == EIO);
            Disk::Disarm();
            std::string s = Disk::Get(File());
            s[(size_t)tPlace.nNext * kCopy + 50] ^= 1;  // whatever that failure left there
            Disk::Put(File(), s);
            CHECK(WrittenNow() == 1);
        }
        CHECK(Write(&tPlace, MakeNote(9)) == 0 && WrittenNow() == 9);
        CHECK(Write(&tPlace, MakeNote(10)) == 0 && WrittenNow() == 10);
    }
    // A full disk: nothing new is made, and one that is there is still written.
    Disk::SetAll({});
    Place tPlace;
    Disk::Arm(Disk::Do::FailOn, 0);
    CHECK(Make(File(), MakeNote(0), &tPlace) == ENOSPC);
    Disk::Disarm();
    CHECK(Disk::All().empty());
    CHECK(Make(File(), MakeNote(0), &tPlace) == 0);
    Disk::Arm(Disk::Do::FailOn, 0);
    CHECK(Write(&tPlace, MakeNote(1)) == 0 && Write(&tPlace, MakeNote(2)) == 0);
    Disk::Disarm();
    CHECK(WrittenNow() == 2);
    Note t;
    CHECK(LoadNow(&t, &tPlace) == State::Whole && Write(&tPlace, MakeNote(3)) == 0 && WrittenNow() == 3);  // goes on after a start
    Disk::SetAll({});
    CHECK(Write(&tPlace, MakeNote(4)) == ENOENT && Disk::All().empty());  // a deleted note isn't made again
}

// Three writes came back, and the fourth was killed (or, bFails, could not be synced). A new start, killed in turn or going on to write,
// then the power goes, with pages on the disk in any order: never less than what had come back or what Load has told.
void TestNewStart(bool bFails) {
    const std::string sSeen = Disk::The().sRoot + ".seen";
    for (const Disk::Do eCut : Disk::kCuts) {
        for (int nAt = 0; nAt < 5; nAt++) {
            for (int nTry = 0; nTry < (eCut == Disk::Do::PowerMix ? 40 : 1); nTry++) {
                Disk::SetAll({});
                Disk::Remove(sSeen);
                Place tPlace;
                CHECK(Make(File(), MakeNote(0), &tPlace) == 0);
                for (uint32_t i = 1; i <= 3; i++) {
                    CHECK(Write(&tPlace, MakeNote(i)) == 0);
                }
                CHECK(Disk::RunAndKill(Disk::Do::Nothing, 0, [&]() -> int {
                    Disk::Arm(bFails ? Disk::Do::Fail : Disk::Do::KillAfter, bFails ? 1 : 0, EIO);
                    (void)Write(&tPlace, MakeNote(4));
                    Disk::The().eDo = Disk::Do::KillBefore;
                    Disk::Die();
                }));
                (void)Disk::RunAndKill(eCut, nAt, [&]() -> int {
                    Note t;
                    if (LoadNow(&t, &tPlace) == State::Whole) {
                        Disk::Put(sSeen, std::to_string(t.tWritten.nNumber));
                    }
                    return Write(&tPlace, MakeNote(5));
                }, nullptr, true);
                const uint32_t nNow = WrittenNow();
                const std::string sTold = Disk::Get(sSeen);
                CHECK(nNow >= std::max(3u, (uint32_t)atoi(sTold.c_str())) && nNow <= 5);
            }
        }
    }
    Disk::Remove(sSeen);
}

// ---- which command may change what (7.4, and the stash's own table) ----

Record Of(uint32_t nCommand, uint32_t nBits, size_t nSize = 7, uint8_t nId = 0x4F) {
    const uint8_t a[8] = {nId, (uint8_t)nCommand, (uint8_t)(nCommand >> 8), (uint8_t)(nBits >> 16), (uint8_t)(nBits >> 24), (uint8_t)nBits, (uint8_t)(nBits >> 8), 0};
    return Touched(a, nSize, [](uint16_t n) { return n == 612 ? Code{'r', '0', '3', ' '} : Code{}; });
}
std::string Name(const Record& t) {
    std::string s;
    for (size_t i = 0; i < t.abPages.size(); i++) {
        s += t.abPages[i] ? "page" + std::to_string(i) + " " : "";
    }
    s += t.bAllStacks ? "stacks " : "";
    for (const Code& tCode : t.aSingles) {
        s += std::string(tCode.data(), 3) + " ";
    }
    return s + (t.bGold ? "gold " : "") + (t.bEverything ? "everything " : "");
}

void TestCommands() {
    for (uint32_t n = 0; n < 5; n++) {
        CHECK(Name(Of(0x100, 1 | n << 8)) == "page" + std::to_string(n) + " ");
    }
    CHECK(Name(Of(0x100, 0)) == "");  // Personal
    for (uint32_t nTab = 2; nTab < 7; nTab++) {
        CHECK(Name(Of(0x100, nTab)) == "stacks ");
        CHECK(Name(Of(0x100, nTab | 0x100)) == "everything ");
    }
    CHECK(Name(Of(0x100, 1 | 5 << 8)) == "everything " && Name(Of(0x100, 7)) == "everything " && Name(Of(0x100, 0x10001)) == "everything ");
    CHECK(Name(Of(0x101, 0x12345678)) == "stacks ");
    CHECK(Name(Of(0x102, 612 | 3 << 16 | 1 << 24)) == "r03 ");
    CHECK(Name(Of(0x102, 613 | 3 << 16)) == "stacks ");  // an item the tables don't have
    CHECK(Name(Of(0x103, 0)) == "stacks ");
    CHECK(Name(Of(0x104, 0)) == "stacks ");
    CHECK(Name(Of(0x105, 5000)) == "gold ");
    CHECK(Name(Of(0x106, 5000)) == "gold ");
    for (uint32_t n = 0x107; n <= 0xFFFF; n++) {
        CHECK(Of(n, 0).bEverything);  // not in the table
    }
    for (uint32_t n = 0; n < 0x100; n++) {
        CHECK(Of(n, 0xFFFFFFFF).IsEmpty());                       // the original's buttons
        CHECK(n == 0x4F || Of(0x104, 0, 7, (uint8_t)n).IsEmpty());  // all other messages
    }
    CHECK(Of(0x100, 0, 6).bEverything && Of(0x100, 0, 8).bEverything && Of(0x100, 0, 1).bEverything);
    CHECK(Touched(nullptr, 0, nullptr).IsEmpty());

    Record t;
    CHECK(t.IsEmpty() && !Add(&t, Record()));
    CHECK(Add(&t, Of(0x100, 1 | 2 << 8)) && !Add(&t, Of(0x100, 1 | 2 << 8)) && Add(&t, Of(0x100, 1 | 3 << 8)));
    CHECK(Add(&t, Of(0x102, 612)) && !Add(&t, Of(0x102, 612)) && Add(&t, Of(0x105, 1)));
    CHECK(Name(t) == "page2 page3 r03 gold ");
    CHECK(Add(&t, Of(0x103, 0)) && !Add(&t, Of(0x102, 612)) && !Add(&t, Of(0x101, 1)));
    CHECK(Add(&t, Of(0x7777, 0)) && Name(t) == "page2 page3 stacks r03 gold everything ");
    Record tMany;
    for (size_t i = 0; i <= kMostSingles; i++) {
        Record tOne;
        tOne.aSingles = {{'g', (char)('0' + i / 10), (char)('0' + i % 10), ' '}};
        CHECK(Add(&tMany, tOne));
    }
    CHECK(tMany.bAllStacks && tMany.aSingles.size() == kMostSingles);
}

// ---- collecting ----

const Found tNot;  // nothing is known of the files

Bundle Try(uint32_t nNumber, StashKind eStash, const std::string& sCharacter, const std::string& sStash) {
    Bundle t;
    t.nNumber = nNumber;
    t.aCharacter.assign(sCharacter.begin(), sCharacter.end());
    t.eStash = eStash;
    t.tStash = P(sStash);
    return t;
}

// 7.3, the table under "Collect".
void TestWeigh() {
    Note t = MakeNote(4);
    BeginTry(&t, Try(5, StashKind::Whole, "A5", "S5"), tNot, tNot);
    const auto Is = [&](StashKind e, const std::string& sCharacter, const std::string& sStash) { return Weigh(t, e, P(sCharacter), P(sStash)); };
    for (const char* szCharacter : {"A4", "A5"}) {  // the last one written, or the one being written
        for (const char* szStash : {"S4", "S5"}) {
            for (const StashKind e : {StashKind::None, StashKind::Whole, StashKind::Same}) {
                CHECK(Is(e, szCharacter, szStash) == Weight::Write);
            }
        }
        for (const char* szStash : {"changed", ""}) {
            CHECK(Is(StashKind::Same, szCharacter, szStash) == Weight::CharacterAlone);
            CHECK(Is(StashKind::None, szCharacter, szStash) == Weight::Write);  // which is the character alone anyway
            CHECK(Is(StashKind::Whole, szCharacter, szStash) == Weight::AskStash);
        }
    }
    for (const char* szCharacter : {"changed", ""}) {
        for (const char* szStash : {"S4", "changed"}) {
            for (const StashKind e : {StashKind::None, StashKind::Whole, StashKind::Same}) {
                CHECK(Is(e, szCharacter, szStash) == Weight::AskCharacter);
            }
        }
    }
    CHECK(Weigh(t, StashKind::Whole, Found(), P("S4")) == Weight::CantTell);
    CHECK(Weigh(t, StashKind::Whole, P("A4"), Found()) == Weight::CantTell);
    CHECK(Weigh(t, StashKind::Same, P("A4"), Found()) == Weight::CharacterAlone);
    t.tWritten.tPrints.tStash = Print{};  // there was no stash file, and there is none
    CHECK(Is(StashKind::Whole, "A4", "") == Weight::Write);
}

void TestSettle() {
    const auto After = [](const char* szCharacter, const char* szStash) {
        Note t = MakeNote(4);
        BeginTry(&t, Try(5, StashKind::Whole, "A5", "S5"), tNot, tNot);
        BeginTry(&t, Try(6, StashKind::Whole, "A6", "S6"), tNot, tNot);
        BeginTry(&t, Try(7, StashKind::Whole, "A4", "S7"), tNot, tNot);  // the character as in 4
        BeginTry(&t, Try(8, StashKind::Whole, "A6", "S8"), tNot, tNot);  // and as in 6
        const bool bSettled = Settle(&t, P(szCharacter), P(szStash));
        CHECK(bSettled == (t.tWritten.nNumber != 4) && t.aTries.size() == 8 - t.tWritten.nNumber);
        return t.tWritten.nNumber;
    };
    CHECK(After("A4", "S4") == 4);
    CHECK(After("A5", "S5") == 5);
    CHECK(After("A6", "S6") == 6);
    CHECK(After("A4", "S7") == 7);
    CHECK(After("A6", "S8") == 8);
    CHECK(After("A5", "changed") == 5);  // it was written, and then another character used the stash
    CHECK(After("A4", "changed") == 4);  // 4 or 7: the one that asks
    CHECK(After("A6", "changed") == 6);  // 6 or 8: the same
    CHECK(After("changed", "S5") == 4);
    Note t = MakeNote(4);
    BeginTry(&t, Try(5, StashKind::Whole, "A5", "S5"), tNot, tNot);
    CHECK(!Settle(&t, Found(), P("S5")));
    CHECK(Settle(&t, P("A5"), Found()) && t.tWritten.nNumber == 5);

    t = MakeNote(4);
    t.bStash = false;
    t.tWritten.tPrints.tStash = Print{};
    BeginTry(&t, Try(5, StashKind::None, "A5", ""), tNot, tNot);
    CHECK(Settle(&t, P("A5"), P("somebody's")) && t.tWritten.nNumber == 5);

    t = MakeNote(4);
    for (uint32_t i = 5; i < 11; i++) {
        BeginTry(&t, Try(i, StashKind::Whole, "A" + std::to_string(i), "S5"), tNot, tNot);
    }
    BeginTry(&t, Try(10, StashKind::Whole, "A10", "S5"), tNot, tNot);  // the same one once more
    CHECK(t.aTries.size() == kMostTries && t.aTries.front().nNumber == 7 && t.aTries.back().nNumber == 10);
    EndTry(&t, 99, P("S9"));
    CHECK(t.tWritten.nNumber == 4);
    EndTry(&t, 9, P("S5"));
    CHECK(t.tWritten.nNumber == 9 && t.tWritten.tPrints.tCharacter == P("A9") && t.aTries.size() == 1);

    // Many failures, while the files stay those of an early try, or one of each: these stay in the list.
    for (const char* szStash : {"S5", "S6", "S4"}) {
        t = MakeNote(4);
        for (uint32_t i = 5; i < 60; i++) {
            BeginTry(&t, Try(i, StashKind::Whole, "A" + std::to_string(i), "S" + std::to_string(i)), P("A5"), P(szStash));
            CHECK(t.aTries.size() <= kMostTries && t.aTries.back().nNumber == i);
            CHECK(i == 5 || Weigh(t, StashKind::Whole, P("A5"), P(i > 6 || szStash[1] != '6' ? szStash : "S5")) == Weight::Write);
        }
        CHECK(Settle(&t, P("A5"), P(szStash)) && t.tWritten.nNumber == 5);
    }
    // Of two that are the same the later one was written.
    t = MakeNote(4);
    BeginTry(&t, Try(5, StashKind::Whole, "A5", "S5"), tNot, tNot);
    BeginTry(&t, Try(6, StashKind::Whole, "A5", "S5"), tNot, tNot);
    CHECK(Settle(&t, P("A5"), P("S5")) && t.tWritten.nNumber == 6);
    // The stash stayed at home, and the character is as it was: written all the same.
    t = MakeNote(4);
    t.bStash = false;
    t.tWritten.tPrints.tStash = Print{};
    BeginTry(&t, Try(5, StashKind::None, "A4", ""), tNot, tNot);
    CHECK(Settle(&t, P("A4"), P("somebody's")) && t.tWritten.nNumber == 5);

    // A new player: no stash file, and an empty stash makes none. The next Whole one asks nothing, with and without a kill.
    for (const bool bKilled : {false, true}) {
        t = MakeNote(0);
        t.tWritten.tPrints = {P("A0"), Print{}};
        BeginTry(&t, Try(1, StashKind::Whole, "A1", "an empty stash"), P("A0"), Print{});
        if (bKilled) {
            CHECK(Settle(&t, P("A1"), Print{}));
        } else {
            EndTry(&t, 1, Print{});
        }
        CHECK(t.tWritten.nNumber == 1 && Weigh(t, StashKind::Whole, P("A1"), Print{}) == Weight::Write);
        CHECK(Weigh(t, StashKind::Whole, P("A1"), P("made at home")) == Weight::AskStash);
    }
    // The stash was changed at home, and the player took the character alone: the stash is still another one, so a Whole one asks again.
    for (const StashKind e : {StashKind::Same, StashKind::None, StashKind::Whole}) {
        t = MakeNote(4);
        BeginTry(&t, Try(7, e, "A7", e == StashKind::None ? "" : "S4"), P("A4"), P("changed"));
        EndTry(&t, 7, P("changed"));
        CHECK(t.tWritten.nNumber == 7 && Weigh(t, StashKind::Whole, P("A7"), P("changed")) == Weight::AskStash);
        CHECK(Weigh(t, StashKind::Whole, P("A7"), P("S4")) == Weight::Write);
    }
    // It was taken away at home: not the same as one that never was.
    t = MakeNote(4);
    BeginTry(&t, Try(7, StashKind::Same, "A7", "S4"), P("A4"), Print{});
    EndTry(&t, 7, Print{});
    CHECK(Weigh(t, StashKind::Whole, P("A7"), Print{}) == Weight::AskStash);

    // Same names what the note knows to be there.
    t = MakeNote(0);
    t.tWritten = {1, {P("A1"), Print{}}};
    BeginTry(&t, Try(2, StashKind::Same, "A2", "an empty stash"), P("A1"), Print{});
    CHECK(Settle(&t, P("A2"), Print{}) && t.tWritten.nNumber == 2 && t.tWritten.tPrints.tStash == Print{});
}

// The list of notes may be read while the game writes one: Load would write the old bytes over the newer ones.
void TestOneAtATime() {
    Disk::SetAll({});
    Place tPlace;
    CHECK(Make(File(), MakeNote(1), &tPlace) == 0);
    const std::string sOther = PathOf(Disk::The().sRoot, 1);
    const std::function<void()> afn[] = {[] { WrittenNow(); }, [&] { Write(&tPlace, MakeNote(2)); },
                                         [&] { Place tOther; Make(sOther, MakeNote(1), &tOther); }};
    for (const auto& fn : afn) {
        std::atomic<bool> bDone{false};
        std::unique_lock<std::recursive_mutex> tLock(OnDisk::OneAtATime());
        std::thread t([&] { fn(); bDone = true; });
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
        CHECK(!bDone);
        tLock.unlock();
        t.join();
        CHECK(bDone);
    }
}

}  // namespace

// Without a number all of it; CTest runs the four parts side by side.
int main(int nArgs, char** aszArgs) {
    const std::string sPart = nArgs > 1 ? aszArgs[1] : "";
    const auto Is = [&](const char* sz) { return sPart.empty() || sPart == sz; };
    CHECK(sPart.empty() || (sPart >= "1" && sPart <= "4" && sPart.size() == 1));
    Disk::Begin("wifi-note-test", {});
    if (Is("1")) {
        TestBytes();
        TestCommands();
        TestWeigh();
        TestSettle();
        TestOneAtATime();
    }
    if (Is("2")) {
        TestSteps();
    }
    if (Is("3")) {
        TestNewStart(false);
    }
    if (Is("4")) {
        TestNewStart(true);
    }
    Disk::End();
    return Result();
}

#endif
