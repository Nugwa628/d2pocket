// What a guest's commands may change in its shared stash, and the check of a stash that came back (WifiStash.h), without the game.
#if D2_WIFI_PLAY

#include <algorithm>
#include <chrono>
#include <cstring>
#include <random>

#include "Source/StormMac/Win32Posix/StashWire.h"
#include "Source/StormMac/Win32Posix/Tests/WifiEmpty.h"
#include "Source/StormMac/Win32Posix/WifiStash.h"

using namespace Win32Posix::Wifi;
using NoteFile::Code;
using NoteFile::Record;
using StashFile::Bytes;
using StashFile::Item;
using StashFile::Kind;
using StashFile::Stash;

namespace {

constexpr uint32_t kTables = 7;
const Code kRune{'r', '0', '3', ' '};

// ---- commands ----

Record Of(uint32_t nCommand, uint32_t nBits, size_t nSize = 7, uint8_t nId = 0x4F) {
    const uint8_t a[8] = {nId, (uint8_t)nCommand, (uint8_t)(nCommand >> 8), (uint8_t)(nBits >> 16), (uint8_t)(nBits >> 24), (uint8_t)nBits, (uint8_t)(nBits >> 8), 0};
    return MayChange(a, nSize, [](uint16_t n) { return n == 612 ? kRune : Code{}; });
}
uint32_t Tab(StashWire::Tab eTab, uint8_t nPage = 0) { return StashWire::PackOpenTab({eTab, nPage}); }
uint32_t Take(uint16_t nItem) { return StashWire::PackTake({nItem, 3, StashWire::kToBag}); }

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
    // A new command in StashWire.h fails here until MayChange knows what it may change.
    for (uint32_t n = StashWire::kFirstCommand; n < StashWire::kEndCommand; n++) {
        const Record t = Of(n, n == StashWire::kCmdOpenTab ? Tab(StashWire::kTabShared) : 0);
        CHECK(!t.bEverything && t.IsEmpty() == (n == StashWire::kCmdFillQuiver));
    }
    for (uint8_t n = 0; n < StashWire::kSharedPages; n++) {
        CHECK(Name(Of(StashWire::kCmdOpenTab, Tab(StashWire::kTabShared, n))) == "page" + std::to_string(n) + " ");
    }
    CHECK(Name(Of(StashWire::kCmdOpenTab, Tab(StashWire::kTabPersonal))) == "");
    for (uint32_t n = StashWire::kTabGems; n < StashWire::kTabCount; n++) {
        CHECK(Name(Of(StashWire::kCmdOpenTab, n)) == "stacks ");
        CHECK(Name(Of(StashWire::kCmdOpenTab, n | 0x100)) == "everything ");
    }
    for (const uint32_t nBits : {Tab(StashWire::kTabShared, StashWire::kSharedPages), (uint32_t)StashWire::kTabCount, 0x10001u}) {
        CHECK(Name(Of(StashWire::kCmdOpenTab, nBits)) == "everything ");
    }
    CHECK(Name(Of(StashWire::kCmdMoveItem, 0x12345678)) == "stacks ");
    CHECK(Name(Of(StashWire::kCmdTakeStack, Take(612))) == "r03 ");
    CHECK(Name(Of(StashWire::kCmdTakeStack, Take(613))) == "stacks ");  // an item the tables don't have
    CHECK(Name(Of(StashWire::kCmdPutOnStack, 0)) == "stacks " && Name(Of(StashWire::kCmdStoreAll, 0)) == "stacks ");
    CHECK(Name(Of(StashWire::kCmdGoldIn, 5000)) == "gold " && Name(Of(StashWire::kCmdGoldOut, 5000)) == "gold ");
    for (uint32_t n = StashWire::kEndCommand; n <= 0xFFFF; n++) {
        CHECK(Of(n, 0).bEverything);
    }
    for (uint32_t n = 0; n < StashWire::kFirstCommand; n++) {
        CHECK(Of(n, 0xFFFFFFFF).IsEmpty());                                             // the original's buttons
        CHECK(n == 0x4F || Of(StashWire::kCmdStoreAll, 0, 7, (uint8_t)n).IsEmpty());  // all other messages
    }
    CHECK(Of(StashWire::kCmdOpenTab, 0, 6).bEverything && Of(StashWire::kCmdOpenTab, 0, 8).bEverything && Of(0, 0, 1).bEverything);
    CHECK(MayChange(nullptr, 0, nullptr).IsEmpty());
}

// ---- stashes ----

Item Thing(const char* szCode, int nX, int nY, int nWidth = 1, int nHeight = 1, uint8_t nByte = 1) {
    Item t;
    memcpy(t.tCode.data(), szCode, 4);
    t.nX = (uint8_t)nX, t.nY = (uint8_t)nY, t.nWidth = (uint8_t)nWidth, t.nHeight = (uint8_t)nHeight;
    t.aBytes = {'J', 'M', nByte};
    return t;
}
Bytes File(const Stash& t, const char* szGame = "", Kind eKind = Kind::Softcore) {
    Bytes a;
    CHECK(StashFile::Build(t, szGame, eKind, &a));
    return a;
}
StashRules Rules() {
    StashRules t;
    t.nTables = kTables;
    t.pfnItem = [](const Item& i, void*) { return i.aBytes[0] == 'J'; };
    t.pfnCode = [](const StashFile::Code& i, void*) { return i[0] != '?'; };
    return t;
}
bool Brings(const Stash& t) { return FaultToBring(File(t), Rules()) == nullptr; }
bool Back(const Stash& tOld, const Stash& tNew, const Record& tRecord) { return FaultBack(File(tOld), File(tNew), tRecord, Rules()) == nullptr; }
bool Says(const char* szFault, const char* szPart) { return szFault && strstr(szFault, szPart); }

Stash Sample() {
    Stash t;
    t.nTables = kTables;
    t.nGold = 1000;
    for (size_t i = 0; i < t.aPages.size(); i++) {
        t.aPages[i] = {Thing("hax ", 0, 0, 1, 3), Thing("cap ", 2, 0, 2, 2)};
    }
    t.aStacks = {{kRune, 5}, {{'g', 'c', 'v', ' '}, 9}};
    return t;
}
Record Everything() {
    Record t;
    t.bEverything = true;
    return t;
}

void TestRecordAndStash() {
    const Stash tOld = Sample();
    CHECK(Back(tOld, tOld, Record()));
    struct Change {
        const char* szWhat;
        void (*fn)(Stash&);
        std::vector<Record> aCover;  // each of them is enough
    };
    const auto Page2 = Of(StashWire::kCmdOpenTab, Tab(StashWire::kTabShared, 2));
    const auto Gems = Of(StashWire::kCmdOpenTab, Tab(StashWire::kTabGems)), All = Of(StashWire::kCmdStoreAll, 0), Rune = Of(StashWire::kCmdTakeStack, Take(612));
    const std::vector<Change> aChanges = {
        {"an item gone", [](Stash& t) { t.aPages[2].pop_back(); }, {Page2}},
        {"an item more", [](Stash& t) { t.aPages[2].push_back(Thing("amu ", 9, 9)); }, {Page2}},
        {"an item moved", [](Stash& t) { t.aPages[2][1].nX = 6; }, {Page2}},
        {"other bytes", [](Stash& t) { t.aPages[2][1].aBytes.push_back(0); }, {Page2}},
        {"another order", [](Stash& t) { std::swap(t.aPages[2][0], t.aPages[2][1]); }, {Page2}},
        {"a rune less", [](Stash& t) { t.aStacks[0].nCount--; }, {Rune, Gems, All}},
        {"no rune left", [](Stash& t) { t.aStacks.erase(t.aStacks.begin()); }, {Rune, Gems, All}},
        {"a gem more", [](Stash& t) { t.aStacks[1].nCount++; }, {Gems, All}},
        {"a new stack", [](Stash& t) { t.aStacks.push_back({{'g', 'c', 'y', ' '}, 1}); }, {Gems, All}},
        {"gold", [](Stash& t) { t.nGold = 999; }, {Of(StashWire::kCmdGoldOut, 1), Of(StashWire::kCmdGoldIn, 1)}},
    };
    std::vector<Record> aRecords = {Record(), Page2, Gems, All, Rune, Of(StashWire::kCmdGoldOut, 1), Of(StashWire::kCmdGoldIn, 1), Everything()};
    for (uint8_t n : {0, 1, 3, 4}) {
        aRecords.push_back(Of(StashWire::kCmdOpenTab, Tab(StashWire::kTabShared, n)));
    }
    for (const Change& tChange : aChanges) {
        Stash tNew = tOld;
        tChange.fn(tNew);
        for (const Record& t : aRecords) {
            const bool bCovered = t.bEverything || std::any_of(tChange.aCover.begin(), tChange.aCover.end(), [&](const Record& i) { return Name(i) == Name(t); });
            if (Back(tOld, tNew, t) != bCovered) {
                printf("%s, record: %s\n", tChange.szWhat, Name(t).c_str());
                CHECK(false);
            }
        }
    }
    Stash tNew = tOld;
    std::swap(tNew.aStacks[0], tNew.aStacks[1]);
    CHECK(Back(tOld, tNew, Record()));
}

void TestWhatIsNeverRight() {
    const Stash tOld = Sample();
    const Bytes aOld = File(tOld);
    const Record tAll = Everything();
    Stash tNew = tOld;
    tNew.aPages[0][0].aBytes[0] = 'X';
    CHECK(Says(FaultBack(aOld, File(tNew), tAll, Rules()), "bad item") && Says(FaultToBring(File(tNew), Rules()), "bad item"));
    for (const Item& t : {Thing("amu ", 10, 0), Thing("amu ", 0, 10), Thing("amu ", 9, 5, 2, 1), Thing("amu ", 5, 9, 1, 2), Thing("amu ", 255, 255, 255, 255)}) {
        tNew = tOld;
        tNew.aPages[4].push_back(t);
        CHECK(Says(FaultBack(aOld, File(tNew), tAll, Rules()), "outside") && Says(FaultToBring(File(tNew), Rules()), "outside"));
    }
    tNew = tOld;
    tNew.aStacks.push_back({{'?', '?', '?', ' '}, 1});
    CHECK(Says(FaultBack(aOld, File(tNew), tAll, Rules()), "stack of nothing"));
    CHECK(Brings(tNew) && Back(tNew, tNew, Record()));  // the player's own, from an older mod
    CHECK(Says(FaultBack(aOld, File(tOld, "", Kind::Hardcore), tAll, Rules()), "not whole"));
    CHECK(Says(FaultBack(aOld, File(tOld, "median-xl"), tAll, Rules()), "not whole"));
    CHECK(Says(FaultBack(aOld, {}, tAll, Rules()), "not whole"));
    Bytes aCut = aOld;
    aCut[aCut.size() / 2] ^= 1;
    CHECK(Says(FaultBack(aOld, aCut, tAll, Rules()), "not whole") && Says(FaultBack(aCut, aOld, tAll, Rules()), "came along"));
    CHECK(Says(FaultToBring(aCut, Rules()), "not whole") && Says(FaultToBring({}, Rules()), "not whole"));
}

void TestTables() {
    Stash tOld = Sample(), tNew = tOld;
    tNew.nTables = 8;
    CHECK(!Back(tOld, tNew, Everything()));
    tOld.nTables = 6;  // of an older mod: its pages stay closed and as they are
    CHECK(Back(tOld, tOld, Record()));
    tNew.nTables = kTables;
    CHECK(!Back(tOld, tNew, Everything()));
    for (auto& a : tOld.aPages) {
        a.clear();  // the server takes the running game's for such a one
    }
    tNew = tOld;
    tNew.nTables = kTables;
    CHECK(Back(tOld, tNew, Record()));
    tNew.aPages[1] = {Thing("amu ", 0, 0)};
    CHECK(!Back(tOld, tNew, Record()) && Back(tOld, tNew, Of(StashWire::kCmdOpenTab, Tab(StashWire::kTabShared, 1))));
    tNew.nTables = 8;
    CHECK(!Back(tOld, tNew, Everything()));

    // There was no file.
    Stash tFirst;
    tFirst.nTables = kTables;
    CHECK(FaultBack({}, File(tFirst), Record(), Rules()) == nullptr);
    tFirst.aPages[0] = {Thing("amu ", 0, 0)};
    CHECK(FaultBack({}, File(tFirst), Record(), Rules()) != nullptr);
    CHECK(FaultBack({}, File(tFirst), Of(StashWire::kCmdOpenTab, Tab(StashWire::kTabShared)), Rules()) == nullptr);
}

void TestOverlaps() {
    const Record tOpen = Of(StashWire::kCmdOpenTab, Tab(StashWire::kTabShared));
    Stash tOld = Sample();
    auto& aPage = tOld.aPages[0];
    aPage = {Thing("hax ", 0, 0, 1, 3), Thing("cap ", 0, 2, 2, 2), Thing("amu ", 5, 5), Thing("rin ", 7, 7), Thing("rin ", 7, 7)};
    CHECK(Brings(tOld) && Back(tOld, tOld, Record()) && Back(tOld, tOld, tOpen));

    Stash tNew = tOld;
    auto& aNew = tNew.aPages[0];
    aNew[2].nX = 9;  // others were moved
    CHECK(Back(tOld, tNew, tOpen) && !Back(tOld, tNew, Record()));
    for (size_t i : {0, 1, 3}) {  // one of two was taken away
        aNew = aPage;
        aNew.erase(aNew.begin() + (long)i);
        CHECK(Back(tOld, tNew, tOpen));
    }
    aNew = aPage;
    aNew[0].aBytes.push_back(3);  // identified where it lies
    CHECK(Back(tOld, tNew, tOpen));

    aNew = aPage;
    aNew[2].nX = 0, aNew[2].nY = 0;  // onto one of the two
    CHECK(!Back(tOld, tNew, tOpen) && !Back(tOld, tNew, Everything()));
    aNew = aPage;
    aNew[1].nX = 1;  // off it: none lies on another now
    CHECK(Back(tOld, tNew, tOpen));
    aNew = aPage;
    aNew[1].nY = 1;  // still on it, but elsewhere
    CHECK(!Back(tOld, tNew, tOpen));
    aNew = aPage;
    aNew.push_back(aPage[4]);  // a third ring at that place
    CHECK(!Back(tOld, tNew, tOpen));
    aNew = aPage;
    aNew.push_back(aPage[2]);  // the same amulet twice at one place
    CHECK(!Back(tOld, tNew, tOpen));
    tNew = tOld;
    tNew.aPages[1] = aPage;  // the overlaps of another page
    CHECK(!Back(tOld, tNew, Everything()));

    Stash tMany;
    tMany.nTables = kTables;
    tMany.aPages[0].assign(kMostOnPage, Thing("amu ", 1, 1));
    CHECK(Brings(tMany));
    tMany.aPages[0].push_back(Thing("amu ", 1, 1));
    CHECK(Says(FaultToBring(File(tMany), Rules()), "too many"));
}

// ---- many games ----

// An honest server's side of it, in short: whatever the guest sends is done to the stash.
void TestRandomGames() {
    std::mt19937 tRandom(20261225);
    const auto Below = [&](uint32_t n) { return (uint32_t)(tRandom() % n); };
    int nRefused = 0;
    for (int nGame = 0; nGame < 3000; nGame++) {
        const Stash tOld = Sample();
        Stash tNow = tOld;
        Record tRecord;
        int nPage = -1;
        for (uint32_t n = Below(12); n; n--) {
            const uint32_t nCommand = StashWire::kFirstCommand + Below(StashWire::kEndCommand - StashWire::kFirstCommand);
            uint32_t nBits = 0;
            if (nCommand == StashWire::kCmdOpenTab) {
                const uint32_t nTab = Below(StashWire::kTabCount);
                nPage = nTab == StashWire::kTabShared ? (int)Below(5) : -1;
                nBits = Tab((StashWire::Tab)nTab, (uint8_t)std::max(nPage, 0));
            } else if (nCommand == StashWire::kCmdTakeStack) {
                nBits = Take(612);
                tNow.aStacks[0].nCount = (uint8_t)std::max(1, tNow.aStacks[0].nCount - 1);
            } else if (nCommand == StashWire::kCmdGoldIn || nCommand == StashWire::kCmdGoldOut) {
                nBits = 1 + Below(100);
                tNow.nGold += nCommand == StashWire::kCmdGoldIn ? nBits : 0u - std::min(nBits, tNow.nGold);
            } else if (nCommand != StashWire::kCmdFillQuiver) {
                tNow.aStacks[1].nCount = (uint8_t)(1 + Below(99));
            }
            (void)NoteFile::Add(&tRecord, Of(nCommand, nBits));
            if (nPage >= 0) {  // and an ordinary item message
                tNow.aPages[(size_t)nPage] = {Thing("amu ", (int)Below(10), (int)Below(10), 1, 1, (uint8_t)Below(256))};
            }
        }
        CHECK(Back(tOld, tNow, tRecord));
        // A host that changes one thing more.
        const size_t nWhere = Below(5);
        Stash tBad = tNow;
        bool bAllowed;
        switch (Below(4)) {
        case 0:
            tBad.aPages[nWhere].pop_back();
            bAllowed = tRecord.abPages[nWhere];
            break;
        case 1:
            tBad.nGold++;
            bAllowed = tRecord.bGold;
            break;
        case 2:
            tBad.aStacks[1].nCount = tBad.aStacks[1].nCount == 1 ? 2 : 1;
            bAllowed = tRecord.bAllStacks;
            break;
        default:
            tBad.aStacks.push_back({{'g', 'c', 'y', ' '}, 1});
            bAllowed = tRecord.bAllStacks;
        }
        CHECK(Back(tOld, tBad, tRecord) == bAllowed);
        nRefused += !bAllowed;
    }
    CHECK(nRefused > 500);
}

// A host may send whatever fits into 1 MB.
void TestLargest() {
    Stash tNew;
    tNew.nTables = kTables;
    for (uint32_t i = 0; i < 0xFFFF; i++) {
        tNew.aStacks.push_back({{'a', (char)(i & 0xFF), (char)(i >> 8), ' '}, 1});
    }
    tNew.aPages[3].assign(50000, Thing("amu ", 0, 0, 10, 10));
    const Bytes aNew = File(tNew);
    const auto tStart = std::chrono::steady_clock::now();
    CHECK(FaultBack(aNew, aNew, Of(StashWire::kCmdStoreAll, 0), Rules()) == nullptr);
    CHECK(FaultBack({}, aNew, Everything(), Rules()) != nullptr);
    CHECK(FaultToBring(aNew, Rules()) != nullptr);
    const double nSeconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - tStart).count();
    printf("  the largest stash, three checks: %.2f s\n", nSeconds);
    CHECK(nSeconds < 10);
}

// ---- much is gone ----

Stash With(int nItems, std::vector<int> anStacks) {
    Stash t;
    for (int i = 0; i < nItems; i++) {
        t.aPages[(size_t)i / 100].push_back(Thing("amu ", i % 10, i / 10 % 10));
    }
    for (size_t i = 0; i < anStacks.size(); i++) {
        t.aStacks.push_back({{'g', (char)('a' + i), ' ', ' '}, (uint8_t)anStacks[i]});
    }
    return t;
}
std::string Lost(const Stash& tOld, const Stash& tNew) { return Words(LossOf(File(tOld), File(tNew), "", Kind::Softcore)); }

void TestWhyAtHome() {
    CHECK(WhyAtHome(StashFile::State::Damaged) == StashWire::kTextDamaged && WhyAtHome(StashFile::State::TooNew) == StashWire::kTextTooNew);
    for (const auto e : {StashFile::State::Missing, StashFile::State::Whole, StashFile::State::NotNow}) {
        CHECK(WhyAtHome(e) == StashWire::kTextLeftAtHome);
    }
}

void TestLoss() {
    CHECK(Lost(With(80, {}), With(12, {})) == "Your shared stash came back with 12 items; it had 80. The copy from before is in Files and Characters.");
    CHECK(Lost(With(80, {}), With(40, {})) == "" && Lost(With(80, {}), With(39, {})) != "");
    CHECK(Lost(With(81, {}), With(41, {})) == "" && Lost(With(81, {}), With(40, {})) != "");
    CHECK(Lost(With(3, {}), With(1, {})) == "Your shared stash came back with 1 item; it had 3. The copy from before is in Files and Characters.");
    CHECK(Lost(With(0, {90, 10}), With(0, {40, 9})) == "Your shared stash came back with 49 stacked items; it had 100. The copy from before is in Files and Characters.");
    CHECK(Lost(With(0, {90, 1, 1}), With(0, {90})) == "Your shared stash came back with 1 stack; it had 3. The copy from before is in Files and Characters.");
    CHECK(Lost(With(0, {90, 10}), With(0, {40, 10})) == "" && Lost(With(5, {5}), With(200, {99})) == "" && Lost(Stash(), Stash()) == "");
    CHECK(LossOf({}, File(With(1, {})), "", Kind::Softcore).eWhat == Loss::Nothing);
}

}  // namespace

int main() {
    TestCommands();
    TestRecordAndStash();
    TestWhatIsNeverRight();
    TestTables();
    TestOverlaps();
    TestRandomGames();
    TestLargest();
    TestWhyAtHome();
    TestLoss();
    return Result();
}

#else
int main() { return 0; }
#endif
