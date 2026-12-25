// The shared stashes of a host and its guests in whole games (WifiServerBed.h). Every player's files are held against what this player did:
// each item once and on its page, each stack, all gold. Ways out without stash moves are WifiServerTest.cpp's.
//   d2_wifi_stash_game_test GROUP DATA_DIR FOLDER     needs "unshare -rn" and the game's MPQs
#include <stdio.h>

#if D2_WIFI_PLAY

#include "Source/StormMac/Win32Posix/Tests/WifiServerBed.h"

#include <algorithm>
#include <iterator>
#include <memory>
#include <random>
#include <set>

#include "Source/D2Common/Stats/StatsEx.h"
#include "Source/D2Game/Unit/Item.h"
#include "Source/D2Game/Player/PlayerModes.h"
#include "Source/D2Game/Unit/SUNITNPC.h"
#include "Source/StormMac/Win32Posix/PhoneSetupInternal.h"
#include "Source/StormMac/Win32Posix/WifiLimits.h"

using namespace Bed;
namespace Stats = D2Common::Stats::StatsEx;

// The host's server finds this player's character too large to save when it has more bytes than this.
static char g_szLimited[16];
static size_t g_nLimit;
// Or it is so many bytes longer than it is. No frame may be taken then.
static size_t g_nLonger;
bool TakeReal(::SGAMEDATA* pGame, D2UnitStrc* pPlayer, Shared::Pair* ptPair, StashWire::Text* peText)
    __asm__("__real__ZN6D2Game6PLAYER11SharedStash8TakePairEP9SGAMEDATAP10D2UnitStrcPNS1_4PairEPN9StashWire4TextE");
bool TakeLimited(::SGAMEDATA* pGame, D2UnitStrc* pPlayer, Shared::Pair* ptPair, StashWire::Text* peText)
    __asm__("__wrap__ZN6D2Game6PLAYER11SharedStash8TakePairEP9SGAMEDATAP10D2UnitStrcPNS1_4PairEPN9StashWire4TextE");
bool TakeLimited(::SGAMEDATA* pGame, D2UnitStrc* pPlayer, Shared::Pair* ptPair, StashWire::Text* peText) {
    const bool b = TakeReal(pGame, pPlayer, ptPair, peText);
    if (!b || !g_szLimited[0] || ptPair->sName != g_szLimited)
        return b;
    if (g_nLonger)
        return ptPair->aCharacter.resize(ptPair->aCharacter.size() + g_nLonger), true;
    if (ptPair->aCharacter.size() <= g_nLimit)
        return true;
    *ptPair = {};
    *peText = StashWire::kTextCharacterTooLarge;
    return false;
}

// So many frames are not taken from now on, as with a full disk.
static int g_nNotTaken = 0, g_nRefused = 0;
uint32_t CommitReal(Wifi::Host* p, std::vector<Wifi::Taken> a) __asm__("__real__ZN10Win32Posix4Wifi4Host6CommitESt6vectorINS0_5TakenESaIS3_EE");
uint32_t CommitOrNot(Wifi::Host* p, std::vector<Wifi::Taken> a) __asm__("__wrap__ZN10Win32Posix4Wifi4Host6CommitESt6vectorINS0_5TakenESaIS3_EE");
uint32_t CommitOrNot(Wifi::Host* p, std::vector<Wifi::Taken> a) { return g_nNotTaken > 0 ? g_nNotTaken--, g_nRefused++, 0 : CommitReal(p, std::move(a)); }

// Vanilla has no room for a character too large to join, so the check looks at the small one that it was made from.
namespace Check = Win32Posix::Check;
#define CHECK_SAVE "_ZN10Win32Posix5Check9CheckSaveEPKhmRKNS0_10ItemTablesENS0_3WayEPNS0_9SaveFactsEPNS0_5FaultE"
bool CheckReal(const uint8_t* p, size_t n, const Check::ItemTables& t, Check::Way e, Check::SaveFacts* pFacts, Check::Fault* pFault) __asm__("__real_" CHECK_SAVE);
bool CheckMade(const uint8_t* p, size_t n, const Check::ItemTables& t, Check::Way e, Check::SaveFacts* pFacts, Check::Fault* pFault) __asm__("__wrap_" CHECK_SAVE);
bool CheckMade(const uint8_t* p, size_t n, const Check::ItemTables& t, Check::Way e, Check::SaveFacts* pFacts, Check::Fault* pFault) {
    const Bytes a = n > Wifi::kMostToJoin ? ReadAll(getenv("D2_INSTALL_DIR") + std::string("/small")) : Bytes();
    return a.empty() ? CheckReal(p, n, t, e, pFacts, pFault) : CheckReal(a.data(), a.size(), t, e, pFacts, pFault);
}

namespace {

// A phone writes a note before a message leaves it, and builds beside this one can hold the disk up for many seconds.
constexpr int kSlowDisk = 45000;
constexpr uint32_t kSeed = 0x51000000;
const char* const kNames[] = {"Aldric", "Bram", "Cora", "Dain", "Edda", "Falk", "Gerda", "Hagen"};
constexpr char kRune[] = "r01 ";
bool IsOurs(uint32_t nSeed) { return nSeed >= kSeed && nSeed < kSeed + 0x1000; }

// ---- what a player has ----

enum Place { kBag = -1, kPointer = 100, kElsewhere = 200 };  // 0 to 4: a shared page

struct Player {
    std::unique_ptr<Phone> p;
    std::multimap<uint32_t, int> aItems;
    int nOpen = -1;  // the shared page on player page 5
    bool bPersonal = true;
    uint32_t nGold = 0, nPocket = 0;
    int nRunes = 0, nBagRunes = 0;

    struct Past {
        int nStep;
        std::multimap<uint32_t, int> aItems;
        uint32_t nGold, nPocket;
        int nRunes, nBagRunes;
        bool bTogether;  // came for all in one message
    };
    std::vector<Past> aPast;  // every state the server was seen in
    void Note(int nStep, bool bTogether = false) { aPast.push_back({nStep, aItems, nGold, nPocket, nRunes, nBagRunes, bTogether}); }
    void Back(const Past& t) { aItems = t.aItems, nGold = t.nGold, nPocket = t.nPocket, nRunes = t.nRunes, nBagRunes = t.nBagRunes; }

    std::vector<uint32_t> In(int nPlace) const {
        std::vector<uint32_t> a;
        for (const auto& t : aItems)
            if (t.second == nPlace)
                a.push_back(t.first);
        return a;
    }
    void Put(uint32_t nSeed, int nPlace) { aItems.find(nSeed)->second = nPlace; }
    void Closed() { nOpen = -1, bPersonal = true; }
};
using Players = std::vector<Player>;
int g_nStep = 0;

// Not negative: those are the bench's.
int64_t Digest(const std::multimap<uint32_t, int>& aItems, uint32_t nGold, uint32_t nPocket, int nRunes, int nBagRunes) {
    std::set<std::pair<uint32_t, int>> aSorted;
    uint64_t n = 0xCBF29CE484222325;
    const auto Mix = [&n](uint64_t i) { n = (n ^ i) * 0x100000001B3, n ^= n >> 29; };
    for (const auto& t : aItems)
        if (!aSorted.insert(t).second)
            Mix(0xD0B1E);
    for (const auto& t : aSorted)
        Mix(t.first), Mix(uint64_t(int64_t(t.second)));
    Mix(nGold), Mix(nPocket), Mix(uint64_t(nRunes)), Mix(uint64_t(nBagRunes));
    return int64_t(n >> 1);
}
int64_t DigestOf(const Player& t) { return Digest(t.aItems, t.nGold, t.nPocket, t.nRunes, t.nBagRunes); }

// a[0]: the page that should be open. a[1]: tell it all.
int64_t DigestNow(::SGAMEDATA* pGame, const Args& t) {
    D2UnitStrc* const pPlayer = PlayerOf(pGame, t.sz);
    if (!pPlayer)
        return -1;
    if (!t.a[1] && D2Game::UNIT::HasPendingInventoryUpdates(pGame, pPlayer))
        return -1;  // the client hasn't been told of it all yet, and can't go on
    std::multimap<uint32_t, int> aItems;
    int nRunes = 0, nBagRunes = 0;
    uint32_t nGold = 0;
    const int nRune = ClassOf(kRune);
    const auto Take = [&](D2UnitStrc* p, bool bPointer) {
        const int nPage = int(It::GetContainingInventoryPage(p));
        if (IsOurs(p->nInitSeed) && (bPointer || nPage != INVPAGE_TRADEGRID1))  // there it is a picture of the other one's
            aItems.insert({p->nInitSeed, bPointer ? kPointer : Shared::IsOnSharedPage(pPlayer, p) ? int(t.a[0]) : nPage == INVPAGE_INVENTORY ? kBag : kElsewhere + nPage});
        nBagRunes += int(UnitGetClass(p)) == nRune;
    };
    D2UnitStrc* const pHeld = Inv::INVENTORYGetHandItem(pPlayer->pInventory);
    for (D2UnitStrc* p = Inv::GetFirstItem(pPlayer->pInventory); p; p = Inv::GetNextItem(p))
        if (p != pHeld)
            Take(p, false);
    if (pHeld)
        Take(pHeld, true);
    if (const StashFile::Stash* const pt = Shared::StashOf(pPlayer)) {
        nGold = pt->nGold;
        if (t.a[0] >= 0 && !t.a[1] && !pt->aPages[size_t(t.a[0])].empty())
            return -1;  // an open page has no bytes: this one isn't open yet
        for (size_t i = 0; i < pt->aPages.size(); i++)
            for (const StashFile::Item& tItem : pt->aPages[i])
                if (const uint32_t n = SeedOf(tItem.aBytes.data(), tItem.aBytes.size()); IsOurs(n))
                    aItems.insert({n, int(i)});
        for (const StashFile::Stack& tStack : pt->aStacks)
            nRunes += memcmp(tStack.tCode.data(), kRune, 4) == 0 ? tStack.nCount : 0;
    }
    const uint32_t nPocket = uint32_t(Stats::StatsGetCurrentStat(pPlayer, UNITSTAT_gold, 0));
    if (t.a[1]) {
        std::string s;
        for (const auto& i : aItems)
            s += " " + std::to_string(i.first - kSeed) + ":" + std::to_string(i.second);
        fprintf(stderr, "    %s on the server: gold %u + %u, runes %d + %d, items (number:place)%s\n", t.sz, nGold, nPocket, nRunes, nBagRunes, s.c_str());
    }
    return Digest(aItems, nGold, nPocket, nRunes, nBagRunes);
}
void Print(const Player& t) {
    std::string s;
    for (const auto& i : t.aItems)
        s += " " + std::to_string(i.first - kSeed) + ":" + std::to_string(i.second);
    fprintf(stderr, "    %s should have: gold %u + %u, runes %d + %d, items (number:place)%s\n", t.p->Name().c_str(), t.nGold, t.nPocket, t.nRunes, t.nBagRunes, s.c_str());
}
bool IsSoOnServer(Phone& tHost, Player& t) {
    const bool b = Soon([&] {
        const int64_t n = tHost.OnServer(DigestNow, t.nOpen, 0, 0, 0, t.p->Name());
        NEED(n != -1000);  // the host is gone
        return n == DigestOf(t);
    }, kSlowDisk);
    if (!b) {
        tHost.OnServer(DigestNow, t.nOpen, 1, 0, 0, t.p->Name());
        Print(t);
    }
    t.Note(g_nStep);
    return b;
}

// Both files of this player: what is in the bag is in the character and nothing else is; pocket and bag runes show at the next join.
bool IsSoOnDisk(const Player& t, bool bTell) {
    std::string sWhy;
    Content tCharacter;
    AddCharacter(&tCharacter, ReadAll(t.p->CharacterFile()));
    std::multimap<uint32_t, int> aFound;
    for (const auto& i : tCharacter.aItems)
        for (int n = 0; IsOurs(i.first) && n < i.second; n++)
            aFound.insert({i.first, kBag});
    StashFile::Stash tStash;
    const Bytes aStash = ReadAll(t.p->StashPath());
    if (!tCharacter.bGood)
        sWhy = "the character can't be read";
    else if (!aStash.empty() && StashFile::Parse(aStash, "", StashFile::Kind::Softcore, &tStash) != StashFile::State::Whole)
        sWhy = "the stash can't be read";
    for (size_t i = 0; i < tStash.aPages.size(); i++)
        for (const StashFile::Item& tItem : tStash.aPages[i])
            aFound.insert({SeedOf(tItem.aBytes.data(), tItem.aBytes.size()), int(i)});
    int nRunes = 0;
    for (const StashFile::Stack& tStack : tStash.aStacks)
        nRunes += tStack.nCount;
    std::multimap<uint32_t, int> aWanted;  // what is on the pointer is saved with the character
    for (const auto& i : t.aItems)
        aWanted.insert({i.first, i.second == kPointer ? int(kBag) : i.second});
    if (sWhy.empty() && Digest(aFound, tStash.nGold, 0, nRunes, 0) != Digest(aWanted, t.nGold, 0, t.nRunes, 0)) {
        sWhy = "gold " + std::to_string(tStash.nGold) + ", runes " + std::to_string(nRunes) + ", items (number:place)";
        for (const auto& i : aFound)
            sWhy += " " + std::to_string(i.first - kSeed) + ":" + std::to_string(i.second);
    }
    if (!sWhy.empty() && bTell) {
        fprintf(stderr, "    the files of %s: %s\n", t.p->Name().c_str(), sWhy.c_str());
        Print(t);
    }
    return sWhy.empty();
}
bool AllOnDisk(const Players& a, bool bTell) { return std::all_of(a.begin(), a.end(), [&](const Player& t) { return IsSoOnDisk(t, bTell); }); }

// ---- the game's side ----

int64_t IdOf(::SGAMEDATA* pGame, const Args& t) {
    D2UnitStrc* const p = ItemOf(PlayerOf(pGame, t.sz), uint32_t(t.a[0]));
    return p ? int64_t(UnitGetId(p)) : -1;
}
int64_t PlayerId(::SGAMEDATA* pGame, const Args& t) { return PlayerOf(pGame, t.sz) ? int64_t(UnitGetId(PlayerOf(pGame, t.sz))) : -1; }
int64_t Give(::SGAMEDATA* pGame, const Args& t) {
    D2UnitStrc* const p = PlayerOf(pGame, t.sz);
    return p && GiveItem(pGame, p, ClassOf("cap "), uint32_t(t.a[0]));
}
int64_t GoTo(::SGAMEDATA* pGame, const Args& t) { return OpenStash(pGame, PlayerOf(pGame, t.sz)); }
int64_t GoAway(::SGAMEDATA* pGame, const Args& t) { return D2Game::UNIT::SUnit::ClearInteractInfo(PlayerOf(pGame, t.sz)), 1; }
int64_t RuneNumber(::SGAMEDATA*, const Args&) { return ClassOf(kRune); }
int64_t FreePlace(::SGAMEDATA* pGame, const Args& t) {
    D2UnitStrc* const pPlayer = PlayerOf(pGame, t.sz);
    int nX = 0, nY = 0;
    const int32_t nRecord = D2Common::Units::GetInventoryRecordId(pPlayer, uint8_t(t.a[1]), pGame->bExpansion);
    return Inv::FindItemGridPosition(pPlayer->pInventory, ItemOf(pPlayer, uint32_t(t.a[0])), nRecord, &nX, &nY, uint8_t(t.a[1])) ? nX | nY << 8 : -1;
}
int64_t InGame(::SGAMEDATA* pGame, const Args&) {
    int n = 0;
    for (D2ClientStrc* p = pGame->pClient; p; p = p->pNext)
        n += Clients::ClientGetControlUnit(p, 0) != nullptr;
    return n;
}
// How often an item with this seed is a unit of the game, wherever it lies, plus the bytes in everybody's stash.
int64_t Copies(::SGAMEDATA* pGame, const Args& t) {
    int n = 0;
    for (auto& apRow : pGame->pUnitList)  // the rows aren't in the order of the kinds
        for (D2UnitStrc* p : apRow)
            for (; p; p = p->pListNext)
                n += UnitGetType(p) == UNIT_ITEM && p->nInitSeed == uint32_t(t.a[0]);
    for (D2ClientStrc* p = pGame->pClient; p; p = p->pNext)
        if (const StashFile::Stash* const pt = Shared::StashOf(Clients::ClientGetControlUnit(p, 0)))
            for (const auto& aPage : pt->aPages)
                for (const StashFile::Item& tItem : aPage)
                    n += SeedOf(tItem.aBytes.data(), tItem.aBytes.size()) == uint32_t(t.a[0]);
    return n;
}
int64_t Ask(::SGAMEDATA*, const Args&) { return Server::WifiAskFrame(), 1; }

// Waits for it: the page that has it may just have been asked for.
uint32_t Id(Phone& tHost, const Player& t, uint32_t nSeed) {
    int64_t n = -1;
    CHECK(Soon([&] { return (n = tHost.OnServer(IdOf, nSeed, 0, 0, 0, t.p->Name())) >= 0; }, kSlowDisk));
    return uint32_t(n);
}

// ---- what a player does, by the real packets ----

void OpenPage(Player& t, int nPage) {
    CHECK(t.p->Stash(StashWire::kCmdOpenTab, StashWire::PackOpenTab({StashWire::kTabShared, uint8_t(nPage)})));
    t.nOpen = nPage, t.bPersonal = false;
}
void Move(Phone& tHost, Player& t, uint32_t nSeed, int nTo) {
    CHECK(t.p->Stash(StashWire::kCmdMoveItem, Id(tHost, t, nSeed)));
    t.Put(nSeed, nTo);
}
void Gold(Player& t, bool bIn, uint32_t n) {
    CHECK(t.p->Stash(bIn ? StashWire::kCmdGoldIn : StashWire::kCmdGoldOut, n));
    t.nGold += bIn ? n : 0 - n, t.nPocket += bIn ? 0 - n : n;
}
void TakeRunes(Phone& tHost, Player& t, int n) {
    CHECK(t.p->Stash(StashWire::kCmdTakeStack, StashWire::PackTake({uint16_t(tHost.OnServer(RuneNumber)), uint8_t(n), StashWire::kToBag})));
    t.nRunes -= n, t.nBagRunes += n;
}
void StoreAll(Player& t) {
    CHECK(t.p->Stash(StashWire::kCmdStoreAll, 0));
    t.nRunes += t.nBagRunes, t.nBagRunes = 0;
}
// By hand: picked up from the open page, that page turned, put down on another.
void Carry(Phone& tHost, Player& t, uint32_t nSeed, int nPage) {
    const uint32_t nItem = Id(tHost, t, nSeed);
    CHECK(t.p->Send(0x19, {nItem}));
    t.Put(nSeed, kPointer);
    CHECK(IsSoOnServer(tHost, t));
    OpenPage(t, nPage);
    CHECK(IsSoOnServer(tHost, t));
    const int64_t nPlace = tHost.OnServer(FreePlace, nSeed, Shared::kPage, 0, 0, t.p->Name());
    CHECK(nPlace >= 0);
    CHECK(t.p->Send(0x18, {nItem, uint32_t(nPlace & 0xFF), uint32_t(nPlace >> 8), uint32_t(Shared::kPage)}));
    t.Put(nSeed, nPage);
}

enum Did { kOpened, kToPage, kToBag, kTookRunes, kStoredRunes, kGoldIn, kGoldOut, kCarried, kCameBack, kDids };
void Step(Phone& tHost, Player& t, std::mt19937& r, int (&anDone)[kDids]) {
    const std::vector<uint32_t> aBag = t.In(kBag), aPage = t.nOpen < 0 ? std::vector<uint32_t>() : t.In(t.nOpen);
    const auto One = [&](const std::vector<uint32_t>& an) { return an[r() % an.size()]; };
    const Did e = Did(r() % kDids);
    const bool bMay = e == kToPage ? t.nOpen >= 0 && !aBag.empty() : e == kToBag || e == kCarried ? !aPage.empty() : e == kTookRunes ? t.nRunes >= 3 && t.nBagRunes <= 3
                    : e == kStoredRunes ? t.nBagRunes > 0 : e == kGoldIn ? t.nPocket > 0 : e == kGoldOut ? t.nGold > 0 : true;
    if (!bMay)
        return OpenPage(t, int(r() % 5)), void(anDone[kOpened]++);
    anDone[e]++;
    switch (e) {
    case kOpened: return OpenPage(t, int(r() % 5));
    case kToPage: return Move(tHost, t, One(aBag), t.nOpen);
    case kToBag: return Move(tHost, t, One(aPage), kBag);
    case kTookRunes: return TakeRunes(tHost, t, r() % 2 ? 1 : 3);
    case kStoredRunes: return StoreAll(t);
    case kGoldIn: return Gold(t, true, 1 + r() % t.nPocket);
    case kGoldOut: return Gold(t, false, 1 + r() % t.nGold);
    case kCarried: return Carry(tHost, t, One(aPage), int(r() % 5));
    default:
        CHECK(tHost.OnServer(GoAway, 0, 0, 0, 0, t.p->Name()) == 1 && tHost.OnServer(GoTo, 0, 0, 0, 0, t.p->Name()) == 1);
        t.Closed();
    }
}
void Steps(Players& a, const std::vector<size_t>& aWho, int n, std::mt19937& r, int (&anDone)[kDids]) {
    for (int i = 0; i < n && !g_nFailures; i++) {
        g_nStep++;
        for (size_t nWho : aWho)
            Step(*a[0].p, a[nWho], r, anDone);
        for (size_t nWho : aWho)
            CHECK(IsSoOnServer(*a[0].p, a[nWho]));
    }
}

// ---- games ----

Players Some(size_t n) {
    Players a(n);
    for (size_t i = 0; i < n; i++) {
        std::filesystem::remove_all(g_sFolder + "/" + kNames[i]);
        a[i].p = std::make_unique<Phone>(kNames[i], i == 0, uint8_t(i % 7));
        a[i].nGold = uint32_t(1000 * (i + 1)), a[i].nRunes = int(10 + i);
        WriteAll(a[i].p->StashPath(), NewStash(a[i].nGold, uint8_t(a[i].nRunes)));
    }
    return a;
}
// A phone that was ended with its last save on the way asks for that first, as the app does.
bool Collect(Phone& t, Phone& tHost) {
    return Soon([&] { return t.Collect(tHost) >= 0; }, kSlowDisk);
}
bool Join(Phone& t, Phone& tHost) {
    return t.Join(tHost, true) || (t.Last().nVerdict == int(Wifi::Verdict::CollectFirst) && Collect(t, tHost) && t.Join(tHost, true));
}
// Saved at once. Only when the disk takes longer than a leaving player waits, the save is fetched.
bool LeaveSaved(Phone& t, Phone& tHost) {
    const Clock::time_point tStart = Clock::now();
    const Wifi::SaveState e = t.Leave();
    return e == Wifi::SaveState::Written || (e == Wifi::SaveState::KeptForLater && Clock::now() - tStart >= Wifi::kEndWaitsForSaves && Collect(t, tHost));
}
void Arrive(Players& a) {
    for (Player& t : a) {
        t.Closed();
        t.p->Start();
    }
    for (size_t i = 0; i < a.size(); i++) {
        NEED(i ? Join(*a[i].p, *a[0].p) : a[0].p->Host(true));
        NEED(IsSoOnServer(*a[0].p, a[i]));
        NEED(a[0].p->OnServer(GoTo, 0, 0, 0, 0, a[i].p->Name()) == 1);
    }
}
void Fetch(Players& a) {
    for (size_t i = 1; i < a.size(); i++)
        a[i].p->Start();
    for (size_t i = 1; i < a.size(); i++) {
        const int64_t n = a[i].p->Collect(*a[0].p);
        CHECK(n >= 0);
        if (n < 0)
            fprintf(stderr, "    %s can't collect: %d %s\n", kNames[i], int(-1 - n), a[i].p->Last().szWhy);
    }
}
// After the host's death all files are of one moment, though it needn't be the last: each player is set back to what the own files say.
void SetBack(Players& a) {
    std::set<int> aCommon;
    for (size_t i = 0; i < a.size(); i++) {
        std::set<int> aSteps;
        const std::vector<Player::Past> aPast = a[i].aPast;
        for (size_t n = aPast.size(); n-- > 0;) {
            a[i].Back(aPast[n]);
            if (!IsSoOnDisk(a[i], false))
                continue;
            // It was so until the step in which the next state came.
            for (int nStep = aPast[n].nStep; nStep <= (n + 1 < aPast.size() ? aPast[n + 1].nStep - aPast[n + 1].bTogether : g_nStep); nStep++)
                aSteps.insert(nStep);
        }
        CHECK(!aSteps.empty());
        if (aSteps.empty())
            IsSoOnDisk(a[i], true);
        std::set<int> aBoth;
        std::set_intersection(aSteps.begin(), aSteps.end(), aCommon.begin(), aCommon.end(), std::inserter(aBoth, aBoth.end()));
        aCommon = i ? aBoth : aSteps;
    }
    CHECK(!aCommon.empty());
    for (Player& t : a) {
        const std::vector<Player::Past> aPast = t.aPast;
        for (const Player::Past& tPast : aPast) {
            t.Back(tPast);
            if (tPast.nStep <= *aCommon.rbegin() && IsSoOnDisk(t, false))
                break;
        }
    }
}
void EndAll(Players& a) {
    CHECK(a[0].p->End());
    for (Player& t : a) {
        CHECK(Soon([&] { return IsSoOnDisk(t, false); }, kSlowDisk));
        CHECK(IsSoOnDisk(t, true));
        t.p->Kill();
    }
}
// Each player gets nEach items and leaves the game with them on shared pages; then the file is written anew, with the items over all five.
void Prepare(Players& a, int nEach) {
    Arrive(a);
    uint32_t nSeed = kSeed;
    for (Player& t : a) {
        for (int n = 0; n < nEach; n++, nSeed++) {
            NEED(a[0].p->OnServer(Give, nSeed, 0, 0, 0, t.p->Name()) == 1);
            t.aItems.insert({nSeed, kBag});
        }
        OpenPage(t, 0);
        for (uint32_t n : t.In(kBag))
            Move(*a[0].p, t, n, 0);
        NEED(IsSoOnServer(*a[0].p, t));
    }
    EndAll(a);
    for (Player& t : a) {
        StashFile::Stash tStash;
        NEED(StashFile::Parse(ReadAll(t.p->StashPath()), "", StashFile::Kind::Softcore, &tStash) == StashFile::State::Whole);
        const std::vector<StashFile::Item> aAll = std::exchange(tStash.aPages[0], {});
        for (size_t i = 0; i < aAll.size(); i++) {
            const int nPage = int((i * 2 + 1) % 5);
            tStash.aPages[size_t(nPage)].push_back(aAll[i]);
            t.Put(SeedOf(aAll[i].aBytes.data(), aAll[i].aBytes.size()), nPage);
        }
        Bytes aNew;
        NEED(StashFile::Build(tStash, "", StashFile::Kind::Softcore, &aNew));
        WriteAll(t.p->StashPath(), aNew);
        NEED(IsSoOnDisk(t, true));
    }
}

// Everything the player had on shared pages goes to the bag, page by page, and back onto one page; runes and gold out and partly in.
void Tour(Phone& tHost, Player& t, int nLast) {
    for (int nPage = 0; nPage < 5; nPage++) {
        OpenPage(t, nPage);
        for (uint32_t nSeed : t.In(nPage))
            Move(tHost, t, nSeed, kBag);
        CHECK(IsSoOnServer(tHost, t));
    }
    TakeRunes(tHost, t, 3);
    Gold(t, false, t.nGold);
    CHECK(IsSoOnServer(tHost, t));
    Gold(t, true, 300);
    OpenPage(t, nLast);
    std::vector<uint32_t> an = t.In(kBag);
    an.pop_back();
    for (uint32_t nSeed : an)
        Move(tHost, t, nSeed, nLast);
    CHECK(IsSoOnServer(tHost, t));
}
void Both() {
    Players a = Some(2);
    Prepare(a, 4);
    std::mt19937 r(2);
    int anDone[kDids] = {};
    for (int nRound = 0; nRound < 3; nRound++) {
        Arrive(a);
        if (nRound < 2)
            for (Player& t : a)
                Tour(*a[0].p, t, nRound + 3);
        else
            Steps(a, {0, 1}, 60, r, anDone);
        if (nRound == 1) {
            a[0].p->OnServer(Ask);
            CHECK(Soon([&] { return AllOnDisk(a, false); }, kSlowDisk));  // with both pages open
        } else {
            CHECK(LeaveSaved(*a[1].p, *a[0].p));
            CHECK(IsSoOnDisk(a[1], true));
        }
        EndAll(a);
    }
    Arrive(a);  // pocket and bag runes
    EndAll(a);
}

void Eight() {
    Players a = Some(8);
    Prepare(a, 4);
    std::mt19937 r(8);
    int anDone[kDids] = {};
    std::vector<size_t> aIn = {0, 1, 2, 3, 4, 5, 6, 7};
    Arrive(a);
    Steps(a, aIn, 25, r, anDone);
    a[0].p->OnServer(Ask);
    CHECK(Soon([&] { return AllOnDisk(a, false); }, kSlowDisk));
    CHECK(AllOnDisk(a, true));
    // Three go, each straight after a change: by choice, killed, by choice; the others play on.
    for (size_t nWho : {7, 5, 3}) {
        Steps(a, aIn, 4, r, anDone);
        aIn.erase(std::find(aIn.begin(), aIn.end(), nWho));
        if (nWho == 5)
            a[nWho].p->Kill();
        else
            CHECK(LeaveSaved(*a[nWho].p, *a[0].p));
        CHECK(Soon([&] { return a[0].p->OnServer(InGame) == int64_t(aIn.size()); }, 30000));
        for (const auto& t : a[nWho].aItems)
            CHECK(a[0].p->OnServer(Copies, t.first) == 0);  // nothing of them stays behind
    }
    Fetch(a);
    CHECK(IsSoOnDisk(a[3], true) && IsSoOnDisk(a[5], true) && IsSoOnDisk(a[7], true));
    for (size_t i = 1; i < a.size(); i++)
        a[i].p->Kill();
    a[0].p->OnServer(Ask);
    CHECK(Soon([&] { return a[0].p->OnServer(InGame) == 1; }, 30000));
    Fetch(a);
    EndAll(a);

    // The host is killed while all have just changed something.
    for (Player& t : a)
        t.aPast.clear();
    Arrive(a);
    Steps(a, {0, 1, 2, 3, 4, 5, 6, 7}, 15, r, anDone);
    a[0].p->OnServer([](::SGAMEDATA*, const Args&) -> int64_t { return DieAt(1, true), Server::WifiAskFrame(), 1; });
    CHECK(a[0].p->Wait());
    CHECK(a[0].p->Host(true));
    Fetch(a);
    CHECK(a[0].p->End());
    SetBack(a);
    std::string s;
    for (int n : anDone) {
        s += " " + std::to_string(n);
        CHECK(n >= 10);
    }
    printf("    done:%s\n", s.c_str());
}

// Frames that aren't taken: what changed before them is in the next one, and who leaves meanwhile waits for it.
void NotTaken() {
    Players a = Some(3);
    Prepare(a, 4);
    Arrive(a);
    Phone& tHost = *a[0].p;
    tHost.OnServer([](::SGAMEDATA*, const Args&) -> int64_t { return g_nNotTaken = 1000000; });
    for (Player& t : a) {
        OpenPage(t, 1);
        Move(tHost, t, t.In(1).at(0), kBag);
        Gold(t, false, 100);
        TakeRunes(tHost, t, 3);
        CHECK(IsSoOnServer(tHost, t));
    }
    CHECK(Soon([&] { return tHost.OnServer([](::SGAMEDATA*, const Args&) -> int64_t { return Server::WifiAskFrame(), g_nRefused; }) >= 3; }));
    CHECK(a[1].p->Send({0x69}));
    usleep(300000);
    CHECK(tHost.OnServer(InGame) == 3);
    tHost.OnServer([](::SGAMEDATA*, const Args&) -> int64_t { return g_nNotTaken = 0, Server::WifiAskFrame(), 1; });
    CHECK(Soon([&] { return tHost.OnServer(InGame) == 2; }));
    CHECK(Soon([&] { return AllOnDisk(a, false); }, kSlowDisk));
    EndAll(a);
}

// ---- stashes that stay closed ----

int64_t Switch(::SGAMEDATA*, const Args& t) { return StashFile::SetOn("", t.a[0] != 0); }
int64_t IsOpenNow(::SGAMEDATA* pGame, const Args& t) { return Shared::StashOf(PlayerOf(pGame, t.sz)) != nullptr; }
void Closed() {
    Bytes aDamaged = NewStash(500, 5), aNew = aDamaged;
    aDamaged[aDamaged.size() / 2] ^= 0x40;
    aNew[8] = 2;  // the version, then the sum over all
    const uint32_t nSum = PhoneSetup::Crc32(0, aNew.data(), aNew.size() - 4);
    memcpy(&aNew[aNew.size() - 4], &nSum, 4);
    NEED(StashFile::Parse(aDamaged, "", StashFile::Kind::Softcore, nullptr) == StashFile::State::Damaged);
    NEED(StashFile::Parse(aNew, "", StashFile::Kind::Softcore, nullptr) == StashFile::State::TooNew);
    for (const Bytes& aBad : {aDamaged, aNew}) {
        Players a = Some(3);
        for (size_t i : {0, 1})
            WriteAll(a[i].p->StashPath(), aBad);
        for (Player& t : a)
            t.p->Start();
        CHECK(!a[0].p->Host(true));
        CHECK(a[0].p->Last().nVerdict == int(Wifi::Verdict::StashUnreadable) && a[0].p->Last().szWhy[0]);
        a[0].p->Start();
        NEED(a[0].p->Host(false));
        CHECK(!a[1].p->Join(*a[0].p, true));
        CHECK(a[1].p->Last().nVerdict == int(Wifi::Verdict::StashUnreadable) && a[1].p->Last().szWhy[0]);
        NEED(a[1].p->Join(*a[0].p, false) && a[2].p->Join(*a[0].p, true));
        for (size_t i = 0; i < 3; i++) {
            Player& t = a[i];
            const std::string sName = t.p->Name();
            CHECK(a[0].p->OnServer(GoTo, 0, 0, 0, 0, sName) == 1 && a[0].p->OnServer(IsOpenNow, 0, 0, 0, 0, sName) == (i == 2));
            CHECK(a[0].p->OnServer(Give, kSeed + i, 0, 0, 0, sName) == 1);
            t.aItems.insert({kSeed + uint32_t(i), kBag});
            OpenPage(t, 0);
            Move(*a[0].p, t, kSeed + uint32_t(i), i == 2 ? 0 : kBag);
            CHECK(t.p->Stash(StashWire::kCmdGoldOut, 100));
            if (i == 2)
                t.nGold -= 100, t.nPocket += 100;
            else
                t.nGold = 0, t.nRunes = 0;
            CHECK(IsSoOnServer(*a[0].p, t));
        }
        CHECK(LeaveSaved(*a[1].p, *a[0].p) && LeaveSaved(*a[2].p, *a[0].p));
        CHECK(a[0].p->End());
        CHECK(IsSoOnDisk(a[2], true));
        CHECK(ReadAll(a[0].p->StashPath()) == aBad && ReadAll(a[1].p->StashPath()) == aBad);
        CHECK(Count({a[0].p.get(), a[1].p.get()}).aItems.count(kSeed) == 1 && Count({a[1].p.get()}).aItems.count(kSeed + 1) == 1);
    }
    // "Bigger stash" is each phone's own: the host's says nothing about its guests.
    for (int nOff : {0, 1}) {
        Players a = Some(2);
        for (size_t i : {0, 1}) {
            a[i].p->Start();
            CHECK(a[i].p->OnServer(Switch, int(i) != nOff) == 1);
        }
        Arrive(a);
        for (size_t i : {0, 1}) {
            const bool bWorks = i == 1 || nOff == 1;
            CHECK(a[i].p->Stash(StashWire::kCmdGoldOut, 100));
            if (bWorks)
                a[i].nGold -= 100, a[i].nPocket += 100;
            a[0].p->Look(), a[1].p->Look();
            usleep(200000);
            CHECK(IsSoOnServer(*a[0].p, a[i]));
        }
        EndAll(a);
    }
}

// ---- every message that names an item ----

// 1.14d's sizes of what a client sends in a game, 0 to 0x66; texts, unknown ones and those without an item are left out by the test.
constexpr uint8_t kSizes[] = {0, 5, 9, 5, 9, 5, 9, 9, 5, 9, 9, 1, 5, 9, 9, 5, 9, 9, 1, 9, 0, 0, 13, 5, 17, 5, 9, 9, 3, 9, 9, 17, 13, 9, 5, 9, 5, 9, 13, 9, 9, 9, 9, 0, 0, 1, 3, 9, 9, 9, 17, 17,
                              5, 17, 9, 5, 13, 5, 3, 3, 9, 5, 5, 3, 1, 1, 1, 1, 17, 9, 13, 13, 1, 9, 0, 9, 5, 3, 0, 7, 9, 9, 5, 1, 1, 0, 0, 0, 3, 17, 0, 0, 0, 7, 6, 5, 1, 3, 5, 5, 0, 0, 0};

// Where a message has the kind of a unit, 0: nowhere. Above 6 no honest client has it.
int KindAt(size_t nId) {
    static const std::set<size_t> anFirst = {0x02, 0x04, 0x06, 0x07, 0x09, 0x0A, 0x0D, 0x0E, 0x10, 0x11, 0x13, 0x16, 0x4B, 0x59};
    return anFirst.count(nId) ? 1 : 0;
}
bool IsSent(size_t nId) {
    static const std::set<size_t> anNever = {0x0B, 0x12, 0x22, 0x2D, 0x2E, 0x39, 0x42, 0x43, 0x45, 0x46, 0x47, 0x52};
    return nId < sizeof kSizes && kSizes[nId] && !anNever.count(nId);
}

int64_t AtStash(::SGAMEDATA* pGame, const Args& t) {
    eD2UnitType e;
    uint32_t n;
    return D2Game::UNIT::SUnit::GetInteractInfo(PlayerOf(pGame, t.sz), &e, &n) && e == UNIT_OBJECT;
}
void Named() {
    Players a = Some(2);
    Prepare(a, 4);
    Arrive(a);
    Phone& tHost = *a[0].p;
    Player &tHonest = a[0], &tOther = a[1];
    OpenPage(tHonest, 1), OpenPage(tOther, 1);
    CHECK(IsSoOnServer(tHost, tHonest) && IsSoOnServer(tHost, tOther));
    const uint32_t nSeed = tOther.In(1).at(0), nInBag = tOther.In(3).at(0);
    OpenPage(tOther, 3);
    Move(tHost, tOther, nInBag, kBag);
    OpenPage(tOther, 1);
    CHECK(IsSoOnServer(tHost, tOther));
    int nSent = 0, nPicked = 0;
    for (size_t nId = 1; nId < sizeof kSizes && g_nFailures < 5; nId++) {
        if (!IsSent(nId) || kSizes[nId] < 5 || nId == 0x4F || (nId >= 1 && nId <= 4))
            continue;
        const uint32_t nMine = Id(tHost, tOther, nSeed), nBag = Id(tHost, tOther, nInBag), nTheirs = Id(tHost, tHonest, tHonest.In(1).at(0));
        const size_t nWords = (kSizes[nId] - 1u) / 4;
        for (uint32_t nItem : {nMine, nTheirs})
            for (size_t nAt = KindAt(nId) ? 1 : 0; nAt < nWords; nAt++)
                for (uint32_t nRest : {0u, 4u, nBag}) {
                    Bytes aPacket(kSizes[nId]);
                    aPacket[0] = uint8_t(nId);
                    for (size_t i = 0; i < nWords; i++)
                        memcpy(&aPacket[1 + 4 * i], i == nAt ? &nItem : &nRest, 4);
                    if (KindAt(nId))
                        aPacket[1] = UNIT_ITEM, aPacket[2] = aPacket[3] = aPacket[4] = 0;
                    CHECK(tOther.p->Send(aPacket));
                    nSent++;
                }
        usleep(120000);
        const Reply tReply = tOther.p->Look();
        CHECK(tReply.bEnded || (tHost.OnServer(Copies, nSeed) == 1 && tHost.OnServer(Copies, nInBag) == 1));
        CHECK(IsSoOnServer(tHost, tHonest));
        if (tReply.bEnded) {  // a message no honest client sends
            CHECK(Soon([&] { return tHost.OnServer(InGame) == 1; }));
            Fetch(a);
            CHECK(IsSoOnDisk(tOther, true));
            tOther.p->Start();
            NEED(tOther.p->Join(tHost, true));
            tOther.Closed();
        }
        if (tHost.OnServer(AtStash, 0, 0, 0, 0, tOther.p->Name()) != 1) {
            tHost.OnServer(GoAway, 0, 0, 0, 0, tOther.p->Name());
            CHECK(tHost.OnServer(GoTo, 0, 0, 0, 0, tOther.p->Name()) == 1);
            tOther.Closed();
        }
        if (tOther.nOpen < 0)
            OpenPage(tOther, 1);
        // Picking it up is allowed; then it goes back, and nothing else may have happened.
        usleep(60000);
        const uint32_t nNow = Id(tHost, tOther, nSeed);
        const int64_t nPlace = tHost.OnServer(FreePlace, nSeed, Shared::kPage, 0, 0, tOther.p->Name());
        if (tHost.OnServer(DigestNow, 1, 0, 0, 0, tOther.p->Name()) != DigestOf(tOther)) {
            nPicked++;
            CHECK(tOther.p->Send(0x18, {nNow, uint32_t(nPlace & 0xFF), uint32_t(nPlace >> 8), uint32_t(Shared::kPage)}));
        }
        const int nBefore = g_nFailures;
        CHECK(IsSoOnServer(tHost, tOther));
        if (g_nFailures != nBefore)
            fprintf(stderr, "    after message 0x%02X\n", unsigned(nId));
    }
    printf("    %d messages, %d times the item was picked up\n", nSent, nPicked);
    CHECK(nSent > 300 && nPicked > 0);
    CHECK(LeaveSaved(*tOther.p, *a[0].p));
    EndAll(a);
}

// One guest sends anything while two play; its own things may lie on the ground afterwards, but nothing is there twice.
void Hostile(unsigned nSeed) {
    Players a = Some(3);
    Prepare(a, 4);
    Arrive(a);
    Phone& tHost = *a[0].p;
    Player& tBad = a[2];
    std::mt19937 r(nSeed);
    int anDone[kDids] = {}, nSent = 0, nThrown = 0;
    const std::vector<uint32_t> anOwn = [&] { std::vector<uint32_t> an; for (const auto& t : tBad.aItems) an.push_back(t.first); return an; }();
    for (int i = 0; i < 60 && !g_nFailures; i++) {
        std::vector<uint32_t> anPool = {0, 1, 2, 3, 4, 5, 6, 0x10B, 0xFFFFFFFF};
        for (const Player& t : a) {
            anPool.push_back(uint32_t(tHost.OnServer(PlayerId, 0, 0, 0, 0, t.p->Name())));
            for (const auto& tItem : t.aItems)
                if (const int64_t n = tHost.OnServer(IdOf, tItem.first, 0, 0, 0, t.p->Name()); n >= 0)
                    anPool.push_back(uint32_t(n));
        }
        Bytes aAll;
        while (aAll.size() < 900) {
            const bool bStash = r() % 3 == 0;
            const uint8_t nId = bStash ? 0x4F : uint8_t(1 + r() % (sizeof kSizes - 1));
            if (!IsSent(nId) && (nId >= sizeof kSizes || !kSizes[nId] || r() % 4000))
                continue;
            Bytes aPacket(kSizes[nId]);
            aPacket[0] = nId;
            for (size_t n = 1; n + 4 <= aPacket.size(); n += 4) {
                const uint32_t nWord = n == 1 && KindAt(nId) ? (r() % 4000 ? r() % 6 : uint32_t(r())) : anPool[r() % anPool.size()];
                memcpy(&aPacket[n], &nWord, 4);
            }
            if (nId == 0x4F) {
                const uint32_t nBits = r() % 2 ? anPool[r() % anPool.size()] : r() % 3 ? StashWire::PackOpenTab({StashWire::kTabShared, uint8_t(r() % 5)}) : uint32_t(r());
                const uint16_t aWords[3] = {uint16_t(bStash ? 0x100 + r() % 8 : r() % 0x1A), StashWire::HighHalf(nBits), StashWire::LowHalf(nBits)};
                memcpy(&aPacket[1], aWords, 6);
            }
            aAll.insert(aAll.end(), aPacket.begin(), aPacket.end());
            nSent++;
        }
        tBad.p->Send(aAll);
        Steps(a, {0, 1}, 1, r, anDone);
        for (uint32_t n : anOwn)
            CHECK(tHost.OnServer(Copies, n) <= 1);
        if (tBad.p->Look().bEnded) {
            nThrown++;
            CHECK(Soon([&] { return tHost.OnServer(InGame) == 2; }));
            tBad.p->Start();
            CHECK(Collect(*tBad.p, tHost));
            const Content t = Count({tBad.p.get()});
            for (uint32_t n : anOwn)
                CHECK(t.aItems.count(n) == 0 || t.aItems.at(n) == 1);
            NEED(Join(*tBad.p, tHost));
        }
        if (tHost.OnServer(AtStash, 0, 0, 0, 0, tBad.p->Name()) == 0)
            tHost.OnServer(GoTo, 0, 0, 0, 0, tBad.p->Name());
    }
    printf("    %d messages, thrown out %d times\n", nSent, nThrown);
    CHECK(nSent > 4000);
    tBad.p->Leave();
    CHECK(LeaveSaved(*a[1].p, *a[0].p));
    CHECK(tHost.End());
    CHECK(IsSoOnDisk(a[0], true) && IsSoOnDisk(a[1], true));
    const Content t = Count({a[0].p.get(), a[1].p.get(), a[2].p.get()});
    CHECK(t.bGood);
    for (const auto& tItem : t.aItems)
        CHECK(!IsOurs(tItem.first) || tItem.second == 1);
}

// ---- trade and death at the open stash ----

int64_t TradeState(::SGAMEDATA* pGame, const Args& t) { return int64_t(PlayerOf(pGame, t.sz)->pUnitData.pUnitDataPlayer->dwTradeState); }
bool TradeIs(Phone& tHost, const Player& t, int64_t n) {
    int64_t nNow = -1;
    const bool b = Soon([&] { return (nNow = tHost.OnServer(TradeState, 0, 0, 0, 0, t.p->Name())) == n; }, 15000);
    if (!b)
        fprintf(stderr, "    %s: the trade is at %d, not at %d\n", t.p->Name().c_str(), int(nNow), int(n));
    return b;
}
void Offer(Phone& tHost, Player& t, uint32_t nSeed) {
    const uint32_t nItem = Id(tHost, t, nSeed);
    CHECK(t.p->Send(0x19, {nItem}));
    t.Put(nSeed, kPointer);
    CHECK(IsSoOnServer(tHost, t));
    CHECK(t.p->Send(0x18, {nItem, 0, 0, INVPAGE_TRADEGRID2}));
    t.Put(nSeed, kElsewhere + INVPAGE_TRADEGRID2);
}
enum TradeEnd { kHostStays, kHostDiesBefore, kHostDiesAfter, kHostDiesLater, kGuestKilled };
void Trade(TradeEnd eEnd) {
    Players a = Some(2);
    Prepare(a, 4);
    Arrive(a);
    Phone& tHost = *a[0].p;
    const uint32_t nHost = uint32_t(tHost.OnServer(PlayerId, 0, 0, 0, 0, kNames[0])), nGuest = uint32_t(tHost.OnServer(PlayerId, 0, 0, 0, 0, kNames[1]));
    uint32_t anOffer[2];
    for (size_t i : {0, 1}) {
        OpenPage(a[i], 1);
        anOffer[i] = a[i].In(1).at(0);
        CHECK(IsSoOnServer(tHost, a[i]));
    }
    // Both at the stash, then only the host: no trade, and the pages stay as they are.
    CHECK(a[1].p->Send(0x13, {UNIT_PLAYER, nHost}));
    usleep(300000);
    CHECK(IsSoOnServer(tHost, a[0]) && IsSoOnServer(tHost, a[1]) && TradeIs(tHost, a[0], TRADESTATE_NONE));
    Move(tHost, a[1], anOffer[1], kBag);
    CHECK(IsSoOnServer(tHost, a[1]));
    tHost.OnServer(GoAway, 0, 0, 0, 0, kNames[1]);
    a[1].Closed();
    CHECK(a[1].p->Send(0x13, {UNIT_PLAYER, nHost}));
    usleep(300000);
    CHECK(IsSoOnServer(tHost, a[0]) && IsSoOnServer(tHost, a[1]) && TradeIs(tHost, a[1], TRADESTATE_NONE));
    Move(tHost, a[0], anOffer[0], kBag);
    CHECK(IsSoOnServer(tHost, a[0]));
    tHost.OnServer(GoAway, 0, 0, 0, 0, kNames[0]);
    a[0].Closed();
    a[0].aPast.clear(), a[1].aPast.clear();
    CHECK(IsSoOnServer(tHost, a[0]) && IsSoOnServer(tHost, a[1]));

    CHECK(a[0].p->Send(0x13, {UNIT_PLAYER, nGuest}));
    CHECK(TradeIs(tHost, a[1], TRADESTATE_INIT_SIDE_B));
    usleep(500000);  // while an item is still on its way to the client, a yes ends the trade
    CHECK(a[1].p->Stash(3, 0));
    CHECK(TradeIs(tHost, a[0], TRADESTATE_ACTIVE) && TradeIs(tHost, a[1], TRADESTATE_ACTIVE));
    for (size_t i : {0, 1}) {  // no stash during a trade
        CHECK(a[i].p->Stash(StashWire::kCmdOpenTab, StashWire::PackOpenTab({StashWire::kTabShared, 3})));
        CHECK(a[i].p->Stash(StashWire::kCmdGoldOut, 100));
        CHECK(a[i].p->Stash(StashWire::kCmdMoveItem, Id(tHost, a[i], anOffer[i])));
    }
    usleep(200000);
    CHECK(IsSoOnServer(tHost, a[0]) && IsSoOnServer(tHost, a[1]));
    for (size_t i : {0, 1}) {
        Offer(tHost, a[i], anOffer[i]);
        CHECK(IsSoOnServer(tHost, a[i]));
    }
    usleep(300000);
    if (eEnd == kGuestKilled) {
        a[1].p->Kill();
        CHECK(Soon([&] { return tHost.OnServer(InGame) == 1; }, 30000));
        a[0].Put(anOffer[0], kBag), a[1].Put(anOffer[1], kBag);
    } else {
        CHECK(TradeIs(tHost, a[0], TRADESTATE_ACTIVE) && TradeIs(tHost, a[1], TRADESTATE_ACTIVE));
        CHECK(a[1].p->Stash(4, 0));
        CHECK(TradeIs(tHost, a[1], TRADESTATE_PLAYER_ACCEPTED));
        if (eEnd != kHostStays)
            tHost.OnServer([](::SGAMEDATA*, const Args& t) -> int64_t { return DieAt(t.a[0] == kHostDiesLater ? 2 : 1, t.a[0] == kHostDiesAfter), 1; }, eEnd);
        CHECK(a[0].p->Say(Do::Send, {}, {0x4F, 4, 0, 0, 0, 0, 0}));
    }
    a[0].Put(anOffer[0], kBag), a[1].Put(anOffer[1], kBag);
    if (eEnd != kGuestKilled) {
        a[0].Note(g_nStep), a[1].Note(g_nStep);
        a[0].aItems.erase(anOffer[0]), a[1].aItems.erase(anOffer[1]);
        a[0].aItems.insert({anOffer[1], kBag}), a[1].aItems.insert({anOffer[0], kBag});
        g_nStep++;
        a[0].Note(g_nStep, true), a[1].Note(g_nStep, true);
    }
    if (eEnd == kHostStays)
        CHECK(Soon([&] { return AllOnDisk(a, false); }, kSlowDisk));  // the trade asks for a frame by itself
    const bool bDies = eEnd == kHostDiesBefore || eEnd == kHostDiesAfter || eEnd == kHostDiesLater;
    if (eEnd == kHostDiesLater) {
        CHECK(Soon([&] { return AllOnDisk(a, false); }, kSlowDisk));
        CHECK(tHost.Say(Do::Run, {}, {}, Ask));
    }
    if (bDies) {
        CHECK(tHost.Wait());
        CHECK(tHost.Host(true));
    }
    if (eEnd != kHostStays)
        Fetch(a);
    if (bDies) {
        CHECK(tHost.End());
        SetBack(a);
        CHECK(eEnd != kHostDiesLater || !a[0].aItems.count(anOffer[0]));
        printf("    the item is with %s\n", a[0].aItems.count(anOffer[0]) ? "its owner" : "the other one");
        const Content t = Count({a[0].p.get(), a[1].p.get()});
        for (uint32_t n = kSeed; n < kSeed + 8; n++)
            CHECK(t.aItems.count(n) == 1 && t.aItems.at(n) == 1);
        return;
    }
    EndAll(a);
}

int64_t KillPlayer(::SGAMEDATA* pGame, const Args& t) {
    D2UnitStrc* const p = PlayerOf(pGame, t.sz);
    return D2Game::PLAYER::PlayerModes::StartModeID(pGame, p, nullptr, eD2PlayerAnimMode_ns::Death, UNIT_PLAYER, UnitGetId(p), 0), 1;
}
int64_t ModeOf(::SGAMEDATA* pGame, const Args& t) { return int64_t(UnitGetMode(PlayerOf(pGame, t.sz))); }
void Death() {
    Players a = Some(2);
    Prepare(a, 4);
    Arrive(a);
    Phone& tHost = *a[0].p;
    for (Player& t : a) {
        OpenPage(t, 1);
        const uint32_t nOut = t.In(1).at(0);
        Move(tHost, t, nOut, kBag);
        OpenPage(t, 3);
        TakeRunes(tHost, t, 1);
        CHECK(IsSoOnServer(tHost, t));
        CHECK(tHost.OnServer(KillPlayer, 0, 0, 0, 0, t.p->Name()) == 1);
        CHECK(Soon([&] { return tHost.OnServer(ModeOf, 0, 0, 0, 0, t.p->Name()) == eD2PlayerAnimMode_ns::Dead; }));
        t.Closed();
        CHECK(IsSoOnServer(tHost, t));
        CHECK(t.p->Stash(StashWire::kCmdOpenTab, StashWire::PackOpenTab({StashWire::kTabShared, 0})));  // a dead one moves nothing
        CHECK(t.p->Stash(StashWire::kCmdGoldOut, 10));
        usleep(200000);
        CHECK(IsSoOnServer(tHost, t));
    }
    CHECK(LeaveSaved(*a[1].p, *a[0].p));
    EndAll(a);
    Arrive(a);
    EndAll(a);
}

// ---- a host that isn't honest ----

enum Cheat { kOtherPage, kOtherStack, kMoreGold, kAnothersItem, kEmptyPage };
int64_t CheatNow(::SGAMEDATA* pGame, const Args& t) {
    D2UnitStrc* const pPlayer = PlayerOf(pGame, t.sz);
    StashFile::Stash* const pt = Shared::StashOf(pPlayer);
    if (!pt)
        return -1;
    switch (t.a[0]) {
    case kOtherPage: pt->aPages[3].clear(); break;
    case kOtherStack: pt->aStacks.at(0).nCount--; break;
    case kMoreGold: pt->nGold += 5; break;
    case kAnothersItem: pt->aPages[4].push_back(Shared::StashOf(PlayerOf(pGame, kNames[0]))->aPages[3].at(0)); break;
    default: pt->aPages[1].clear();
    }
    return Shared::NoteChanged(pPlayer), 1;
}
int64_t LossNow(::SGAMEDATA*, const Args&) {
    const Wifi::Loss t = Wifi::TheGuest().LastLoss();
    return int64_t(t.eWhat) << 32 | int64_t(t.nBefore) << 16 | int64_t(t.nNow);
}
void Dishonest() {
    for (Cheat e : {kOtherPage, kOtherStack, kMoreGold, kAnothersItem, kEmptyPage}) {
        Players a = Some(2);
        Prepare(a, 4);
        if (e == kEmptyPage) {  // all on the page that the guest opens
            StashFile::Stash t;
            NEED(StashFile::Parse(ReadAll(a[1].p->StashPath()), "", StashFile::Kind::Softcore, &t) == StashFile::State::Whole);
            std::vector<StashFile::Item> aAll;
            for (auto& aPage : t.aPages)
                for (StashFile::Item& tItem : std::exchange(aPage, {}))
                    aAll.push_back(std::move(tItem));
            for (size_t i = 0; i < aAll.size(); i++) {
                aAll[i].nX = uint8_t(2 * i), aAll[i].nY = 0;
                a[1].Put(SeedOf(aAll[i].aBytes.data(), aAll[i].aBytes.size()), 1);
            }
            t.aPages[1] = std::move(aAll);
            Bytes aNew;
            NEED(StashFile::Build(t, "", StashFile::Kind::Softcore, &aNew));
            WriteAll(a[1].p->StashPath(), aNew);
        }
        Arrive(a);
        const Bytes aStash = ReadAll(a[1].p->StashPath());
        const size_t nHad = a[1].In(1).size();
        OpenPage(a[1], 1), OpenPage(a[0], 0);
        CHECK(IsSoOnServer(*a[0].p, a[1]));
        OpenPage(a[1], 0);
        CHECK(IsSoOnServer(*a[0].p, a[1]));
        CHECK(a[0].p->OnServer(CheatNow, e, 0, 0, 0, kNames[1]) == 1);
        const Wifi::SaveState eSave = a[1].p->Leave();
        if (e == kEmptyPage) {
            CHECK(eSave == Wifi::SaveState::Written);
            a[1].aItems.clear();
            const int64_t nLoss = a[1].p->OnServer(LossNow);
            CHECK(nLoss == (int64_t(Wifi::Loss::Items) << 32 | int64_t(nHad) << 16));
            CHECK(IsSoOnDisk(a[1], true));
        } else {
            if (eSave != Wifi::SaveState::Refused)
                fprintf(stderr, "    cheat %d: the save is %d\n", int(e), int(eSave));
            CHECK(eSave == Wifi::SaveState::Refused);
            CHECK(ReadAll(a[1].p->StashPath()) == aStash && IsSoOnDisk(a[1], true));  // an honest save may have come before
        }
        CHECK(a[0].p->End());
        CHECK(IsSoOnDisk(a[0], true));
    }
}

// ---- who may touch the files meanwhile ----

bool MayLock(const Phone& t) { return StashFile::Lock(std::filesystem::path(t.StashPath()).parent_path().string(), "").IsHeld(); }
void Locked() {
    Players a = Some(3);
    CHECK(MayLock(*a[0].p) && MayLock(*a[1].p));
    Arrive(a);
    for (const Player& t : a)
        CHECK(!MayLock(*t.p));
    CHECK(LeaveSaved(*a[1].p, *a[0].p));
    CHECK(Soon([&] { return MayLock(*a[1].p); }, 5000));
    a[2].p->Kill();
    CHECK(MayLock(*a[2].p));
    CHECK(!MayLock(*a[0].p));
    CHECK(a[0].p->End());
    CHECK(Soon([&] { return MayLock(*a[0].p); }, 5000));
}

// ---- a character too large to save ----

// a[0]: how many bytes more than now fit.
int64_t Limit(::SGAMEDATA* pGame, const Args& t) {
    Shared::Pair tPair;
    StashWire::Text eText;
    if (!TakeReal(pGame, PlayerOf(pGame, t.sz), &tPair, &eText))
        return -1;
    g_nLimit = size_t(int64_t(tPair.aCharacter.size()) + t.a[0]);
    return snprintf(g_szLimited, sizeof g_szLimited, "%s", t.sz), 1;
}
int64_t Hand(::SGAMEDATA* pGame, const Args& t) { return HandOver(pGame, kNames[t.a[0]], kNames[t.a[1]], uint32_t(t.a[2])); }
int64_t Remove(::SGAMEDATA* pGame, const Args& t) {
    for (D2ClientStrc* p = pGame->pClient; p; p = p->pNext)
        if (strcmp(Clients::GetCharName(p), t.sz) == 0)
            return Wifi::TheHost().Remove(Clients::SeatOf(Clients::GetClientNo(p))), 1;
    return -1;
}
// nKnown: the item that a character too large to save got or gave without a trade. Known limit: it is told and doesn't fail.
bool EachOnce(const Players& a, const std::set<uint32_t>& anGone = {}, uint32_t nKnown = 0) {
    std::vector<const Phone*> ap;
    for (const Player& t : a)
        ap.push_back(t.p.get());
    const Content t = Count(ap);
    bool b = t.bGood;
    for (uint32_t n = kSeed; n < kSeed + 4 * a.size(); n++) {
        const int nTimes = t.aItems.count(n) ? t.aItems.at(n) : 0;
        if (nTimes != (anGone.count(n) ? 0 : 1) && n == nKnown)
            printf("    known limit: item %u is there %d times\n", n - kSeed, nTimes);
        else if (nTimes != (anGone.count(n) ? 0 : 1))
            b = false, fprintf(stderr, "    item %u is there %d times\n", n - kSeed, nTimes);
    }
    return b;
}
// Three players with one item in the bag, all of it saved.
Players Ready() {
    Players a = Some(3);
    Prepare(a, 4);
    Arrive(a);
    for (Player& t : a) {
        OpenPage(t, 1);
        Move(*a[0].p, t, t.In(1).at(0), kBag);
        NEED(IsSoOnServer(*a[0].p, t));
    }
    a[0].p->OnServer(Ask);
    NEED(Soon([&] { return AllOnDisk(a, false); }));
    return a;
}
// An item passes without a trade between one who can't be saved (Bram) and one who can.
void PassedOn(int nTo) {
    Players a = Ready();
    Phone& tHost = *a[0].p;
    const uint32_t nSeed = a[size_t(3 - nTo)].In(kBag).at(0);
    CHECK(tHost.OnServer(Limit, nTo == 1 ? 5 : -100, 0, 0, 0, kNames[1]) == 1);
    CHECK(tHost.OnServer(Hand, 3 - nTo, nTo, nSeed) == 1);
    tHost.OnServer(Ask);
    usleep(500000);
    const Wifi::SaveState e2 = a[2].p->Leave(), e1 = a[1].p->Leave();
    CHECK(tHost.End());
    printf("    item %u from %s to %s, who can't be saved: %s; saves: Bram %d, Cora %d\n", nSeed - kSeed, kNames[3 - nTo], kNames[nTo], kNames[1], int(e1), int(e2));
    CHECK(EachOnce(a, {}, nSeed));
}
void FitsAgain() {
    Players a = Ready();
    Phone& tHost = *a[0].p;
    const uint32_t nMine = a[1].In(kBag).at(0), nFrom = a[2].In(kBag).at(0);
    CHECK(tHost.OnServer(Limit, 5, 0, 0, 0, kNames[1]) == 1);
    CHECK(tHost.OnServer(Hand, 2, 1, nFrom) == 1);
    a[2].aItems.erase(nFrom), a[1].aItems.insert({nFrom, kBag});
    CHECK(IsSoOnServer(tHost, a[1]) && IsSoOnServer(tHost, a[2]));
    tHost.OnServer(Ask);
    usleep(500000);
    const uint32_t nItem = Id(tHost, a[1], nMine);
    CHECK(a[1].p->Send(0x19, {nItem}));
    a[1].Put(nMine, kPointer);
    CHECK(IsSoOnServer(tHost, a[1]));
    CHECK(a[1].p->Send(0x17, {nItem}));
    a[1].aItems.erase(nMine);
    CHECK(IsSoOnServer(tHost, a[1]));
    tHost.OnServer(Ask);
    CHECK(Soon([&] { return AllOnDisk(a, false); }, kSlowDisk));
    CHECK(LeaveSaved(*a[1].p, *a[0].p) && LeaveSaved(*a[2].p, *a[0].p));
    EndAll(a);
    CHECK(EachOnce(a, {nMine}));
}
// Bram stays too large, by an item of his own, and goes in one of four ways: he has what was saved last, the others all they did.
void StaysTooLarge(int nWay) {
    Players a = Ready();
    Phone& tHost = *a[0].p;
    const Player::Past tSaved = a[1].aPast.back();
    CHECK(tHost.OnServer(Limit, 5, 0, 0, 0, kNames[1]) == 1);
    for (Player& t : a) {
        OpenPage(t, 3);
        Move(tHost, t, t.In(3).at(0), kBag);
        Gold(t, false, 100);
        CHECK(IsSoOnServer(tHost, t));
    }
    if (nWay == 0)
        CHECK(a[1].p->Leave() == Wifi::SaveState::TooLarge);
    else if (nWay == 1)
        a[1].p->Kill();
    else if (nWay == 2)
        CHECK(tHost.OnServer(Remove, 0, 0, 0, 0, kNames[1]) == 1);
    if (nWay < 3)
        CHECK(Soon([&] { return tHost.OnServer(InGame) == 2; }, 30000));
    a[1].Back(tSaved);
    if (nWay == 1) {
        a[1].p->Start();
        CHECK(Collect(*a[1].p, tHost));
    }
    Gold(a[2], false, 50);
    CHECK(IsSoOnServer(tHost, a[2]));
    const int nBefore = g_nFailures;
    EndAll(a);
    CHECK(EachOnce(a));
    if (g_nFailures != nBefore)
        fprintf(stderr, "    way %d\n", nWay);
}

// ---- the ways out of a game ----

enum Way { kLeaves, kIsKilled, kIsRemoved, kHostEnds, kHostDies, kWays };
// Bram goes in this way, and the host too in the last two. Afterwards every file has its last save; false: the host is gone.
bool GoOut(Players& a, int eWay) {
    Phone& tHost = *a[0].p;
    if (eWay == kLeaves)
        CHECK(LeaveSaved(*a[1].p, *a[0].p));
    else if (eWay == kIsKilled)
        a[1].p->Kill();
    else if (eWay == kIsRemoved)
        CHECK(tHost.OnServer(Remove, 0, 0, 0, 0, kNames[1]) == 1);
    if (eWay < kHostEnds) {
        CHECK(Soon([&] { return tHost.OnServer(InGame) == 1; }, 30000));
        if (eWay != kLeaves)
            Fetch(a);
        return true;
    }
    if (eWay == kHostDies) {
        tHost.OnServer([](::SGAMEDATA*, const Args&) -> int64_t { return DieAt(1, true), Server::WifiAskFrame(), 1; });
        CHECK(tHost.Wait());
        CHECK(tHost.Host(true));
        Fetch(a);
    }
    CHECK(tHost.End());
    return false;
}

// ---- classic characters: no shared stash at all ----

bool CharacterHas(const Player& t) {
    Content tHas;
    AddCharacter(&tHas, ReadAll(t.p->CharacterFile()));
    std::map<uint32_t, int> aWanted, aFound;
    for (const auto& i : t.aItems)
        aWanted[i.first]++;
    for (const auto& i : tHas.aItems)
        if (IsOurs(i.first))
            aFound.insert(i);
    return tHas.bGood && aFound == aWanted;
}
void Classic(int eWay) {
    unsetenv("BED_GAME");
    Phone tOther(kNames[2], false);  // of the expansion
    tOther.Start();
    setenv("BED_GAME", "classic", 1);
    Players a = Some(2);
    const Bytes aBefore[2] = {ReadAll(a[0].p->StashPath()), ReadAll(a[1].p->StashPath())};
    for (Player& t : a)
        t.nGold = 0, t.nRunes = 0;
    Arrive(a);
    Phone& tHost = *a[0].p;
    CHECK(!tOther.Join(tHost, true) && tOther.Last().nVerdict == int(Wifi::Verdict::NeedsClassic));
    for (size_t i : {0, 1}) {
        Player& t = a[i];
        const std::string sName = t.p->Name();
        for (uint32_t n : {0u, 1u}) {
            CHECK(tHost.OnServer(Give, kSeed + 4 * i + n, 0, 0, 0, sName) == 1);
            t.aItems.insert({kSeed + uint32_t(4 * i) + n, kBag});
        }
        CHECK(tHost.OnServer([](::SGAMEDATA* pGame, const Args&) -> int64_t { return pGame->bExpansion; }) == 0);
        CHECK(tHost.OnServer(IsOpenNow, 0, 0, 0, 0, sName) == 0);
        for (int nPage : {0, 4}) {
            OpenPage(t, nPage);
            t.Closed();
            CHECK(t.p->Stash(StashWire::kCmdMoveItem, Id(tHost, t, kSeed + uint32_t(4 * i))));
            CHECK(t.p->Stash(StashWire::kCmdGoldOut, 100));
            CHECK(t.p->Stash(StashWire::kCmdTakeStack, StashWire::PackTake({uint16_t(tHost.OnServer(RuneNumber)), 1, StashWire::kToBag})));
            CHECK(t.p->Stash(StashWire::kCmdStoreAll, 0));
            usleep(200000);
            CHECK(IsSoOnServer(tHost, t));
        }
    }
    tHost.OnServer(Ask);
    CHECK(Soon([&] { return CharacterHas(a[0]) && CharacterHas(a[1]); }, kSlowDisk));
    if (GoOut(a, eWay)) {
        for (const auto& t : a[1].aItems)
            CHECK(tHost.OnServer(Copies, t.first) == 0);
        a[1].p->Start();
        NEED(Join(*a[1].p, tHost));
        CHECK(IsSoOnServer(tHost, a[1]));
        CHECK(tHost.End());
    } else {
        Arrive(a);
        CHECK(a[0].p->End());
    }
    for (size_t i : {0, 1}) {
        CHECK(Soon([&] { return CharacterHas(a[i]); }, kSlowDisk));
        CHECK(ReadAll(a[i].p->StashPath()) == aBefore[i]);
    }
}

// ---- items that can't be shown ----

StashFile::Stash StashIn(const Player& t) {
    StashFile::Stash tStash;
    NEED(StashFile::Parse(ReadAll(t.p->StashPath()), "", StashFile::Kind::Softcore, &tStash) == StashFile::State::Whole);
    return tStash;
}
Bytes FileOf(const StashFile::Stash& t) {
    Bytes a;
    NEED(StashFile::Build(t, "", StashFile::Kind::Softcore, &a));
    return a;
}
// Made with another table number: every page stays closed, gold and stacks don't.
void OtherTables(int eWay, bool bGold) {
    Players a = Some(2);
    Prepare(a, 4);
    Bytes aWanted[2];
    for (size_t i : {0, 1}) {
        StashFile::Stash t = StashIn(a[i]);
        t.nTables ^= 1;
        WriteAll(a[i].p->StashPath(), FileOf(t));
        t.nGold -= bGold ? 100 : 0;
        aWanted[i] = FileOf(t);
        a[i].aPast.clear();
    }
    Arrive(a);
    Phone& tHost = *a[0].p;
    for (size_t i : {0, 1}) {
        Player& t = a[i];
        const uint32_t nMore = kSeed + 0x100 + uint32_t(i);
        CHECK(tHost.OnServer(Give, nMore, 0, 0, 0, t.p->Name()) == 1);
        t.aItems.insert({nMore, kBag});
        for (int nPage = 0; nPage < 5; nPage++) {
            OpenPage(t, nPage);
            t.Closed();
            CHECK(t.p->Stash(StashWire::kCmdMoveItem, Id(tHost, t, nMore)));
        }
        if (bGold)
            Gold(t, false, 100);
        usleep(200000);
        CHECK(IsSoOnServer(tHost, t));
    }
    tHost.OnServer(Ask);
    CHECK(Soon([&] { return AllOnDisk(a, false); }, kSlowDisk));
    if (GoOut(a, eWay))
        CHECK(tHost.End());
    for (size_t i : {0, 1}) {
        CHECK(Soon([&] { return IsSoOnDisk(a[i], false); }, kSlowDisk));
        CHECK(IsSoOnDisk(a[i], true));
        CHECK(ReadAll(a[i].p->StashPath()) == aWanted[i]);
    }
}
// Two items on the same place: one of them is shown.
void SamePlace(int eWay, bool bMove) {
    Players a = Some(2);
    Prepare(a, 4);
    Bytes aBefore[2];
    uint32_t anShown[2];
    for (size_t i : {0, 1}) {
        StashFile::Stash t = StashIn(a[i]);
        StashFile::Item tLow = t.aPages[3].at(0);
        t.aPages[3].erase(t.aPages[3].begin());
        const StashFile::Item& tTop = t.aPages[1].at(0);
        tLow.nX = tTop.nX, tLow.nY = tTop.nY;
        a[i].Put(SeedOf(tLow.aBytes.data(), tLow.aBytes.size()), 1);
        anShown[i] = SeedOf(tTop.aBytes.data(), tTop.aBytes.size());
        t.aPages[1].push_back(tLow);
        aBefore[i] = FileOf(t);
        WriteAll(a[i].p->StashPath(), aBefore[i]);
        a[i].aPast.clear();
    }
    Arrive(a);
    Phone& tHost = *a[0].p;
    for (size_t i : {0, 1}) {
        const uint32_t nMore = kSeed + 0x100 + uint32_t(i);  // so that a frame has something new
        CHECK(tHost.OnServer(Give, nMore, 0, 0, 0, kNames[i]) == 1);
        a[i].aItems.insert({nMore, kBag});
        OpenPage(a[i], 1);
        if (bMove)
            Move(tHost, a[i], anShown[i], kBag);
        OpenPage(a[i], 0);
        CHECK(IsSoOnServer(tHost, a[i]));
        OpenPage(a[i], 1);  // so it stays: the hidden one is seen by nobody now
    }
    usleep(200000);
    tHost.OnServer(Ask);
    CHECK(Soon([&] { return AllOnDisk(a, false); }, kSlowDisk));
    if (GoOut(a, eWay))
        CHECK(tHost.End());
    for (size_t i : {0, 1}) {
        CHECK(Soon([&] { return IsSoOnDisk(a[i], false); }, kSlowDisk));
        CHECK(IsSoOnDisk(a[i], true));
        CHECK(bMove || ReadAll(a[i].p->StashPath()) == aBefore[i]);
    }
}

// ---- bodies ----

// A list of items at *pn, which goes behind it.
bool ReadList(const Bytes& a, size_t* pn, Content* pt) {
    size_t n = *pn;
    if (n + 4 > a.size() || a[n] != 'J' || a[n + 1] != 'M')
        return false;
    int nLeft = a[n + 2] | a[n + 3] << 8;
    for (n += 4; nLeft > 0; nLeft--) {
        Win32Posix::Check::ItemFacts tFacts;
        Win32Posix::Check::Fault tFault;
        if (n >= a.size() || !CheckItem(a.data() + n, a.size() - n, *Wifi::Tables(), &tFacts, &tFault))
            return false;
        Add(pt, a.data() + n, tFacts.nBytes);
        n += tFacts.nBytes;
    }
    return *pn = n, true;
}
// What lies in the body that the character's file has; the file of one without a body has none.
std::map<uint32_t, int> InBody(const Player& t) {
    const Bytes a = ReadAll(t.p->CharacterFile());
    for (size_t nAt = 0x14F; nAt + 4 <= a.size(); nAt++) {
        Content tBag, tBody;
        size_t n = nAt;
        if (!ReadList(a, &n, &tBag) || n + 4 > a.size() || a[n] != 'J' || a[n + 1] != 'M')
            continue;
        const int nBodies = a[n + 2] | a[n + 3] << 8;
        n += 4 + 12;  // the body's place
        CHECK(nBodies == 0 || (nBodies == 1 && ReadList(a, &n, &tBody)));
        for (auto it = tBody.aItems.begin(); it != tBody.aItems.end();)  // what a new character wears isn't ours
            it = IsOurs(it->first) ? std::next(it) : tBody.aItems.erase(it);
        return tBody.aItems;
    }
    CHECK(!"the character has no list of items");
    return {};
}
// Every item of the first n seeds in all files together, bodies too.
std::map<uint32_t, int> Everywhere(const Players& a) {
    std::vector<const Phone*> ap;
    for (const Player& t : a)
        ap.push_back(t.p.get());
    Content t = Count(ap);
    CHECK(t.bGood);
    for (const Player& tOne : a)
        for (const auto& i : InBody(tOne))
            t.aItems[i.first] += i.second;
    return t.aItems;
}
int64_t BodyWith(::SGAMEDATA* pGame, const Args& t) {
    D2UnitStrc* const pPlayer = PlayerOf(pGame, t.sz);
    for (auto* p = pPlayer ? Inv::GetCorpse(pPlayer->pInventory) : nullptr; p; p = Inv::GetNextCorpse(p)) {
        D2UnitStrc* const pBody = D2Game::UNIT::SUnit::FindUnitFromTable(pGame, UNIT_PLAYER, Inv::RoomCorpseGetGUID(p));
        if (pBody && ItemOf(pBody, uint32_t(t.a[0])))
            return int64_t(UnitGetId(pBody));
    }
    return -1;
}
int64_t IsWorn(::SGAMEDATA* pGame, const Args& t) {
    D2UnitStrc* const p = ItemOf(PlayerOf(pGame, t.sz), uint32_t(t.a[0]));
    return p && UnitGetMode(p) == eD2ItemAnimMode_ns::Equipment;
}
// Puts the cap on and dies in it; bUp: gets up again, in town.
void Fall(Phone& tHost, Player& t, uint32_t nSeed, bool bUp) {
    const std::string sName = t.p->Name();
    const uint32_t nItem = Id(tHost, t, nSeed);
    CHECK(t.p->Send(0x19, {nItem}));
    t.Put(nSeed, kPointer);
    CHECK(IsSoOnServer(tHost, t));
    CHECK(t.p->Send(0x1A, {nItem, BODYLOC_HEAD}));
    CHECK(Soon([&] { return tHost.OnServer(IsWorn, nSeed, 0, 0, 0, sName) == 1; }));
    CHECK(tHost.OnServer(KillPlayer, 0, 0, 0, 0, sName) == 1);
    CHECK(Soon([&] { return tHost.OnServer(BodyWith, nSeed, 0, 0, 0, sName) >= 0; }));
    CHECK(Soon([&] { return tHost.OnServer(ModeOf, 0, 0, 0, 0, sName) == eD2PlayerAnimMode_ns::Dead; }));
    t.aItems.erase(nSeed);
    t.Closed();
    if (bUp) {
        CHECK(t.p->Send(Bytes{0x41}));
        CHECK(Soon([&] { return tHost.OnServer(ModeOf, 0, 0, 0, 0, sName) != eD2PlayerAnimMode_ns::Dead; }));
        CHECK(tHost.OnServer(GoTo, 0, 0, 0, 0, sName) == 1);
    }
    CHECK(IsSoOnServer(tHost, t));
}
void FetchBody(Phone& tHost, Player& t, uint32_t nSeed) {
    const std::string sName = t.p->Name();
    CHECK(tHost.OnServer(Copies, nSeed) == 1);
    const int64_t nBody = tHost.OnServer(BodyWith, nSeed, 0, 0, 0, sName);
    CHECK(nBody >= 0);
    tHost.OnServer(GoAway, 0, 0, 0, 0, sName);
    CHECK(Soon([&] {
        t.p->Send(0x13, {UNIT_PLAYER, uint32_t(nBody)});  // walks there, or takes it
        usleep(100000);
        return tHost.OnServer(IsWorn, nSeed, 0, 0, 0, sName) == 1;
    }));
    CHECK(tHost.OnServer(BodyWith, nSeed, 0, 0, 0, sName) == -1 && tHost.OnServer(Copies, nSeed) == 1);
    t.aItems.insert({nSeed, kBag});  // for the file: with the character
}
// Both players leave nBodies on the ground. The original saves one body of each: the one worth the most.
void Bodies(int eWay, int nBodies, bool bUp) {
    Players a = Some(2);
    Prepare(a, 4);
    Arrive(a);
    Phone& tHost = *a[0].p;
    std::vector<uint32_t> an[2];
    for (size_t i : {0, 1}) {
        Player& t = a[i];
        for (int nPage : {1, 3}) {
            OpenPage(t, nPage);
            an[i].push_back(t.In(nPage).at(0));
            Move(tHost, t, an[i].back(), kBag);
        }
        CHECK(IsSoOnServer(tHost, t));
        an[i].resize(size_t(nBodies));
        for (uint32_t n : an[i])
            Fall(tHost, t, n, bUp);
        t.aPast.clear();
        CHECK(IsSoOnServer(tHost, t));
        if (bUp) {
            OpenPage(t, 0);
            Gold(t, false, 100);
            CHECK(IsSoOnServer(tHost, t));
        }
    }
    const auto Saved = [&](const Player& t, const std::vector<uint32_t>& anIn) {
        const std::map<uint32_t, int> aBody = InBody(t);
        return aBody.size() == 1 && aBody.begin()->second == 1 && std::count(anIn.begin(), anIn.end(), aBody.begin()->first) == 1;
    };
    tHost.OnServer(Ask);
    CHECK(Soon([&] { return AllOnDisk(a, false) && Saved(a[0], an[0]) && Saved(a[1], an[1]); }, kSlowDisk));
    const auto AllOnce = [&](const char* szWhen) {
        const std::map<uint32_t, int> aAll = Everywhere(a);
        int nMissing = 0;
        for (uint32_t n = kSeed; n < kSeed + 8; n++) {
            const int nTimes = aAll.count(n) ? aAll.at(n) : 0;
            const bool bInBody = std::count(an[0].begin(), an[0].end(), n) || std::count(an[1].begin(), an[1].end(), n);
            nMissing += nTimes == 0;
            if (nTimes > 1 || (nTimes == 0 && !(bInBody && nBodies == 2)))
                CHECK(!"each item once"), fprintf(stderr, "    %s, way %d, %d bodies: item %u is there %d times\n", szWhen, eWay, nBodies, n - kSeed, nTimes);
        }
        CHECK(nMissing == 2 * (nBodies - 1));
    };
    const bool bHost = GoOut(a, eWay);
    if (bHost)
        for (const auto& t : a[1].aItems)
            CHECK(tHost.OnServer(Copies, t.first) == 0);
    if (bHost)
        for (uint32_t n : an[1])
            CHECK(tHost.OnServer(Copies, n) == 0);  // the body goes with its owner
    CHECK(Saved(a[1], an[1]) && (bHost || Saved(a[0], an[0])));
    AllOnce("gone");
    CHECK(IsSoOnDisk(a[1], true));

    // Back again, to the same host if it is still there.
    if (bHost) {
        a[1].Closed();
        a[1].p->Start();
        NEED(Join(*a[1].p, tHost));
        CHECK(IsSoOnServer(tHost, a[1]));
    } else {
        Arrive(a);
    }
    for (size_t i : {0, 1}) {
        const std::vector<uint32_t> anAll = bHost && i == 0 ? an[0] : std::vector<uint32_t>{InBody(a[i]).begin()->first};
        if (tHost.OnServer(ModeOf, 0, 0, 0, 0, a[i].p->Name()) == eD2PlayerAnimMode_ns::Dead) {
            CHECK(a[i].p->Send(Bytes{0x41}));
            CHECK(Soon([&] { return tHost.OnServer(ModeOf, 0, 0, 0, 0, a[i].p->Name()) != eD2PlayerAnimMode_ns::Dead; }));
        }
        FetchBody(tHost, a[i], anAll[0]);  // with a cap on, the second one's cap goes to the bag or stays: the file says which
    }
    CHECK(tHost.End());
    CHECK(Soon([&] { return IsSoOnDisk(a[1], false); }, kSlowDisk));
    CHECK(IsSoOnDisk(a[1], true) && InBody(a[1]).empty());
    CHECK(IsSoOnDisk(a[0], true) && InBody(a[0]).size() == size_t(bHost ? nBodies - 1 : 0));
    const std::map<uint32_t, int> aAll = Everywhere(a);
    for (uint32_t n = kSeed; n < kSeed + 8; n++)
        CHECK(!aAll.count(n) || aAll.at(n) == 1);
    CHECK(std::count_if(aAll.begin(), aAll.end(), [](const auto& i) { return IsOurs(i.first); }) == 8 - (nBodies - 1) * (bHost ? 1 : 2));
}

// ---- too large by what he does himself ----

int64_t OnGround(::SGAMEDATA* pGame, const Args& t) {
    for (auto& apRow : pGame->pUnitList)
        for (D2UnitStrc* p : apRow)
            for (; p; p = p->pListNext)
                if (UnitGetType(p) == UNIT_ITEM && p->nInitSeed == uint32_t(t.a[0]) && UnitGetMode(p) == eD2ItemAnimMode_ns::Ground)
                    return int64_t(UnitGetId(p));
    return -1;
}
int64_t Carries(::SGAMEDATA* pGame, const Args& t) { return ItemOf(PlayerOf(pGame, t.sz), uint32_t(t.a[0])) != nullptr; }
// Charsi beside the player, with one cap more in the shop. Her id, and the cap's above it.
int64_t OpenShop(::SGAMEDATA* pGame, const Args& t) {
    constexpr int kCharsi = 0x9A;
    D2UnitStrc *const pPlayer = PlayerOf(pGame, t.sz), *pNpc = nullptr;
    for (auto& apRow : pGame->pUnitList)
        for (D2UnitStrc* p : apRow)
            for (; p; p = p->pListNext)
                if (UnitGetType(p) == UNIT_MONSTER && int(UnitGetClass(p)) == kCharsi)
                    pNpc = p;
    if (!pNpc)
        pNpc = D2Game::UNIT::SUnit::CreateUnit(UNIT_MONSTER, kCharsi, int(D2Common::Units::GetXPosFromDynamicPathUnit(pPlayer)), int(D2Common::Units::GetYPosFromDynamicPathUnit(pPlayer)), pGame,
                                               D2Common::Units::UnitGetRoom(pPlayer), 1, eD2MonsterAnimMode_ns::Neutral, 0);
    if (!pNpc)
        return -1;
    uint32_t nCode;
    memcpy(&nCode, "cap ", 4);
    D2UnitStrc* const pItem = D2Game::UNIT::SUNITNPC::GenerateNpcItems(pNpc, nCode, pGame, 0, QUALITY_NORMAL, 1, 1);
    if (!pItem)
        return -2;
    pItem->nInitSeed = uint32_t(t.a[0]);
    D2Game::UNIT::SUnit::ClearInteractInfo(pPlayer);  // the stash
    D2Game::UNIT::SUnit::SetInteractInfo(pPlayer, UNIT_MONSTER, UnitGetId(pNpc));
    return int64_t(UnitGetId(pItem)) << 32 | UnitGetId(pNpc);
}
enum Grown { kFromGround, kFromStash, kBought, kGrowns };
// Bram gets two items more by himself and is too large. Then, but for the ground, one item goes from him to Cora or the other way.
void TooLargeBy(Grown e, bool bToBram) {
    Players a = Ready();
    Phone& tHost = *a[0].p;
    Player &tBram = a[1], &tCora = a[2];
    const uint32_t nHis = tBram.In(kBag).at(0), nHers = tCora.In(kBag).at(0), nNew = kSeed + 0x200;
    if (e == kFromGround) {  // she drops it, and that is saved
        const uint32_t nItem = Id(tHost, tCora, nHers);
        CHECK(tCora.p->Send(0x19, {nItem}));
        tCora.Put(nHers, kPointer);
        CHECK(IsSoOnServer(tHost, tCora));
        CHECK(tCora.p->Send(0x17, {nItem}));
        tCora.aItems.erase(nHers);
        CHECK(IsSoOnServer(tHost, tCora));
        tHost.OnServer(Ask);
        CHECK(Soon([&] { return AllOnDisk(a, false); }, kSlowDisk));
    }
    CHECK(tHost.OnServer(Limit, 5, 0, 0, 0, kNames[1]) == 1);
    if (e == kFromGround) {
        tHost.OnServer(GoAway, 0, 0, 0, 0, kNames[1]);
        tBram.Closed();
        CHECK(Soon([&] {
            const int64_t nItem = tHost.OnServer(OnGround, nHers);
            if (nItem >= 0)
                tBram.p->Send(0x16, {UNIT_ITEM, uint32_t(nItem), 0});
            usleep(100000);
            return tHost.OnServer(Carries, nHers, 0, 0, 0, kNames[1]) == 1;
        }));
    } else if (e == kFromStash) {
        for (int nPage : {3, 0}) {
            OpenPage(tBram, nPage);
            for (uint32_t n : tBram.In(nPage))
                Move(tHost, tBram, n, kBag);
        }
        CHECK(IsSoOnServer(tHost, tBram));
    } else {
        Gold(tBram, false, 1500);
        CHECK(IsSoOnServer(tHost, tBram));
        for (uint32_t n : {nNew, nNew + 1}) {
            const int64_t nShop = tHost.OnServer(OpenShop, n, 0, 0, 0, kNames[1]);
            CHECK(nShop > 0);
            CHECK(tBram.p->Send(0x32, {uint32_t(nShop), uint32_t(nShop >> 32), 0, 0}));
            CHECK(Soon([&] { return tHost.OnServer(Carries, n, 0, 0, 0, kNames[1]) == 1; }, 5000));
        }
        tBram.Closed();
    }
    CHECK(tHost.OnServer([](::SGAMEDATA* pGame, const Args& t) -> int64_t {
        Shared::Pair tPair;
        StashWire::Text eText = StashWire::kTextNone;
        return !Shared::TakePair(pGame, PlayerOf(pGame, t.sz), &tPair, &eText) && eText == StashWire::kTextCharacterTooLarge;
    }, 0, 0, 0, 0, kNames[1]) == 1);  // he is
    if (e != kFromGround)
        CHECK(tHost.OnServer(Hand, bToBram ? 2 : 1, bToBram ? 1 : 2, bToBram ? nHers : nHis) == 1);
    tHost.OnServer(Ask);
    usleep(500000);
    const Wifi::SaveState e2 = tCora.p->Leave(), e1 = tBram.p->Leave();
    CHECK(tHost.End());
    static const char* const kHow[] = {"picking up from the ground", "taking from the shared stash", "buying"};
    printf("    too large by %s, then %s; saves: Bram %d, Cora %d\n", kHow[e], e == kFromGround ? "nothing more" : bToBram ? "Cora gives him an item" : "he gives Cora an item", int(e1), int(e2));
    CHECK(EachOnce(a, {}, e == kFromGround || bToBram ? nHers : nHis));
    const Content t = Count({a[0].p.get(), a[1].p.get(), a[2].p.get()});
    for (uint32_t n : {nNew, nNew + 1})
        CHECK(!t.aItems.count(n) || t.aItems.at(n) == 1);
}

// ---- what keeps such a character out, and its trades ----

// So many copies of the one item that the file is just over, or just under, what may join.
void TooMuchToJoin() {
    Players a = Some(2);
    Arrive(a);
    for (size_t i : {0, 1})
        CHECK(a[0].p->OnServer(Give, kSeed + i, 0, 0, 0, kNames[i]) == 1);
    CHECK(LeaveSaved(*a[1].p, *a[0].p));
    CHECK(a[0].p->End());
    a[0].p->Kill(), a[1].p->Kill();
    Bytes aBefore[2], aOver[2];
    for (size_t i : {0, 1}) {
        aBefore[i] = ReadAll(a[i].p->CharacterFile());
        const Bytes& a1 = aBefore[i];
        size_t nAt = 0x14F, nEnd = 0;
        for (Content t; nAt + 4 <= a1.size() && (t = {}, nEnd = nAt, !ReadList(a1, &nEnd, &t) || !t.aItems.count(kSeed + uint32_t(i))); nAt++) {}
        NEED(nAt + 4 <= a1.size());
        size_t nItem = nAt + 4, nBytes = 0;
        for (;; nItem += nBytes) {
            Win32Posix::Check::ItemFacts tFacts;
            Win32Posix::Check::Fault tFault;
            NEED(nItem < nEnd && CheckItem(a1.data() + nItem, a1.size() - nItem, *Wifi::Tables(), &tFacts, &tFault));
            nBytes = tFacts.nBytes;
            if (SeedOf(a1.data() + nItem, nBytes) == kSeed + uint32_t(i))
                break;
        }
        const size_t nMore = (Wifi::kMostToJoin - a1.size()) / nBytes + 1;
        Bytes& aNew = aOver[i];
        aNew.assign(a1.begin(), a1.begin() + ptrdiff_t(nItem));
        for (size_t n = 0; n < nMore; n++)
            aNew.insert(aNew.end(), a1.begin() + ptrdiff_t(nItem), a1.begin() + ptrdiff_t(nItem + nBytes));
        aNew.insert(aNew.end(), a1.begin() + ptrdiff_t(nItem), a1.end());
        const uint16_t nCount = uint16_t((a1[nAt + 2] | a1[nAt + 3] << 8) + nMore);
        memcpy(&aNew[nAt + 2], &nCount, 2);
        const uint32_t nSize = uint32_t(aNew.size());
        memcpy(&aNew[8], &nSize, 4);
        memset(&aNew[0xC], 0, 4);
        const uint32_t nSum = Fog::Save::CalcChecksum(aNew.data(), int32_t(aNew.size()));
        memcpy(&aNew[0xC], &nSum, 4);
        CHECK(aNew.size() > Wifi::kMostToJoin && aNew.size() <= Wifi::kMostToJoin + nBytes);
        WriteAll(g_sFolder + "/" + a[i].p->Name() + "/small", a1);
    }
    WriteAll(a[1].p->CharacterFile(), aOver[1]);
    const auto Refused = [](const Phone& t) { return t.Last().nVerdict != int(Wifi::Verdict::Welcome) && strstr(t.Last().szWhy, "too much"); };
    NEED(a[0].p->Host(true));
    CHECK(!a[1].p->Join(*a[0].p, true) && Refused(*a[1].p));
    CHECK(a[0].p->End());
    a[0].p->Kill();
    WriteAll(a[0].p->CharacterFile(), aOver[0]);
    CHECK(!a[0].p->Host(true) && Refused(*a[0].p));
    CHECK(ReadAll(a[0].p->CharacterFile()) == aOver[0] && ReadAll(a[1].p->CharacterFile()) == aOver[1]);
}

int64_t TradeGold(::SGAMEDATA* pGame, const Args& t) {
    const auto* const p = PlayerOf(pGame, t.sz)->pUnitData.pUnitDataPlayer->pTradeCopyInventory;
    return p ? int64_t(p->nGoldOffered) : -1;
}
int64_t NoLimit(::SGAMEDATA*, const Args&) { return g_szLimited[0] = 0, g_nLonger = 0, g_nNotTaken = 0, Server::WifiAskFrame(), 1; }
// a[0]: how much room is left for this character, in bytes.
int64_t Room(::SGAMEDATA* pGame, const Args& t) {
    Shared::Pair tPair;
    StashWire::Text eText;
    if (!TakeReal(pGame, PlayerOf(pGame, t.sz), &tPair, &eText))
        return -1;
    g_nLonger = size_t(D2_SAVE_FILE_MAX - int64_t(tPair.aCharacter.size()) - t.a[0]);
    g_nNotTaken = 1000000;
    return snprintf(g_szLimited, sizeof g_szLimited, "%s", t.sz), 1;
}
enum Refusal { kAsksOther, kIsAsked, kGrowsBeforeYes, kGrowsBeforeAccept, kNoRoom, kHasRoom };
// Bram is or gets too large and trades with Cora. Refused: items and gold stay where they were. With room it goes through.
void TradeRefused(Refusal e) {
    Players a = Ready();
    Phone& tHost = *a[0].p;
    Player &tBram = a[1], &tCora = a[2];
    const uint32_t nHis = tBram.In(kBag).at(0), nHers = tCora.In(kBag).at(0);
    for (Player* p : {&tBram, &tCora}) {
        Gold(*p, false, 200);
        CHECK(IsSoOnServer(tHost, *p));
        tHost.OnServer(GoAway, 0, 0, 0, 0, p->p->Name());
        p->Closed();
        CHECK(IsSoOnServer(tHost, *p));
    }
    tHost.OnServer(Ask);
    CHECK(Soon([&] { return AllOnDisk(a, false); }, kSlowDisk));
    const int nBefore = g_nFailures;
    const auto TooLarge = [&] { CHECK(tHost.OnServer(Limit, -100, 0, 0, 0, kNames[1]) == 1); };
    if (e <= kIsAsked)
        TooLarge();
    Player &tFirst = e == kIsAsked ? tCora : tBram, &tSecond = e == kIsAsked ? tBram : tCora;
    CHECK(tFirst.p->Send(0x13, {UNIT_PLAYER, uint32_t(tHost.OnServer(PlayerId, 0, 0, 0, 0, tSecond.p->Name()))}));
    if (e <= kIsAsked) {
        usleep(500000);
    } else {
        CHECK(TradeIs(tHost, tCora, TRADESTATE_INIT_SIDE_B));
        usleep(500000);
        if (e == kGrowsBeforeYes)
            TooLarge();
        CHECK(tCora.p->Stash(3, 0));
    }
    if (e > kGrowsBeforeYes) {
        CHECK(TradeIs(tHost, tBram, TRADESTATE_ACTIVE) && TradeIs(tHost, tCora, TRADESTATE_ACTIVE));
        Offer(tHost, tCora, nHers);
        CHECK(IsSoOnServer(tHost, tCora));
        CHECK(tBram.p->Stash(8, 150));
        CHECK(Soon([&] { return tHost.OnServer(TradeGold, 0, 0, 0, 0, kNames[1]) == 150 || tHost.OnServer(TradeGold, 0, 0, 0, 0, kNames[2]) == 150; }));
        CHECK(TradeIs(tHost, tBram, TRADESTATE_ACTIVE) && TradeIs(tHost, tCora, TRADESTATE_ACTIVE));
        if (e == kGrowsBeforeAccept)
            TooLarge();
        else
            CHECK(tHost.OnServer(Room, e == kNoRoom ? 10 : 1000, 0, 0, 0, kNames[1]) == 1);
        usleep(300000);
        CHECK(tCora.p->Stash(4, 0));
        CHECK(TradeIs(tHost, tCora, TRADESTATE_PLAYER_ACCEPTED));
        CHECK(tBram.p->Stash(4, 0));
        usleep(500000);
        tCora.Put(nHers, kBag);
        if (e == kHasRoom) {
            tCora.aItems.erase(nHers), tBram.aItems.insert({nHers, kBag});
            tBram.nPocket -= 150, tCora.nPocket += 150;
        } else {  // the trade stays open, and nothing is offered any more
            CHECK(tCora.p->Stash(2, 0));
        }
    }
    CHECK(TradeIs(tHost, tBram, TRADESTATE_NONE) && TradeIs(tHost, tCora, TRADESTATE_NONE));
    CHECK(IsSoOnServer(tHost, tBram) && IsSoOnServer(tHost, tCora));
    CHECK(tHost.OnServer(Copies, nHis) == 1 && tHost.OnServer(Copies, nHers) == 1);
    CHECK(tHost.OnServer(NoLimit) == 1);
    CHECK(LeaveSaved(*tBram.p, *a[0].p) && LeaveSaved(*tCora.p, *a[0].p));
    EndAll(a);
    CHECK(EachOnce(a));
    if (g_nFailures != nBefore)
        fprintf(stderr, "    trade, case %d\n", int(e));
}

struct Group {
    const char* szName;
    std::function<void()> fn;
};
const Group kGroups[] = {
    {"both", Both},
    {"eight", Eight},
    {"not_taken", NotTaken},
    {"closed", Closed},
    {"named", Named},
    {"hostile", [] { Hostile(1); }},
    {"hostile2", [] { Hostile(2); }},
    {"trade", [] { Trade(kHostStays), Trade(kGuestKilled); }},
    {"trade_host_dies", [] { Trade(kHostDiesBefore), Trade(kHostDiesAfter), Trade(kHostDiesLater); }},
    {"death", Death},
    {"dishonest", Dishonest},
    {"locked", Locked},
    {"classic", [] { for (int i = 0; i < kWays; i++) Classic(i); }},
    {"not_shown", [] { for (int i = 0; i < kWays; i++) OtherTables(i, false),SamePlace(i, false); }},
    {"not_shown_changed", [] { for (int i = 0; i < kWays; i++) OtherTables(i, true), SamePlace(i, true); }},
    {"body", [] { for (int i : {kLeaves, kIsKilled, kIsRemoved}) Bodies(i, 1, true); }},
    {"body_host", [] { for (int i : {kHostEnds, kHostDies}) Bodies(i, 1, true); }},
    {"body_dead", [] { for (int i : {kLeaves, kIsKilled, kIsRemoved}) Bodies(i, 1, false); }},
    {"body_dead_host", [] { for (int i : {kHostEnds, kHostDies}) Bodies(i, 1, false); }},
    {"bodies", [] { for (int i : {kLeaves, kIsKilled, kIsRemoved}) Bodies(i, 2, true); }},
    {"bodies_host", [] { for (int i : {kHostEnds, kHostDies}) Bodies(i, 2, true); }},
    {"too_large", [] { PassedOn(2), PassedOn(1); }},
    {"too_large_join", TooMuchToJoin},
    {"too_large_trade", [] { for (Refusal e : {kAsksOther, kIsAsked, kGrowsBeforeYes}) TradeRefused(e); }},
    {"too_large_accept", [] { for (Refusal e : {kGrowsBeforeAccept, kNoRoom, kHasRoom}) TradeRefused(e); }},
    {"too_large_ground", [] { TooLargeBy(kFromGround, true); }},
    {"too_large_stash", [] { TooLargeBy(kFromStash, false), TooLargeBy(kFromStash, true); }},
    {"too_large_bought", [] { TooLargeBy(kBought, false), TooLargeBy(kBought, true); }},
    {"too_large_fits", [] { FitsAgain(); }},
    {"too_large_goes", [] { for (int i = 0; i < 4; i++) StaysTooLarge(i); }},
};

}  // namespace

int main(int argc, char** argv) {
    Bed::Begin(argc, argv);
    if (argc != 4 || !argv[2][0]) {
        printf("SKIP: needs a group, the folder of the MPQs and a folder to work in\n");
        return 0;
    }
    for (const Group& t : kGroups) {
        if (strcmp(t.szName, argv[1]) != 0)
            continue;
        if (access((std::string(argv[2]) + "/d2data.mpq").c_str(), R_OK) != 0) {
            printf("SKIP: no MPQs in %s\n", argv[2]);
            return 0;
        }
        std::filesystem::remove_all(std::string(argv[3]) + "/" + t.szName);
        if (!Open(argv[2], std::string(argv[3]) + "/" + t.szName)) {
            printf("the game's tables can't be loaded\n");
            return 1;
        }
        t.fn();
        return Close();
    }
    printf("no group %s\n", argv[1]);
    return 1;
}

#else
int main() {
    printf("SKIP: Wi-Fi play is not in this build\n");
    return 0;
}
#endif
