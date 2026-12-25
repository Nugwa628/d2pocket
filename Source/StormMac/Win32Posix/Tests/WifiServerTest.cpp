// The real server as the host of a Wi-Fi game (WifiServerBed.h): every item is counted before and after, over the files of all phones.
//   d2_wifi_server_test GROUP DATA_DIR FOLDER     needs "unshare -rn" and the game's MPQs
#include <stdio.h>

#if D2_WIFI_PLAY

#include "Source/StormMac/Win32Posix/Tests/WifiServerBed.h"
#include "Source/StormMac/Win32Posix/Tests/WifiServerStates.h"

#include <sys/resource.h>

#include <memory>
#include <random>

#include "Source/D2Common/Stats/StatsEx.h"
#include "Source/D2Game/Game/SCmd.h"
#include "Source/D2Game/Items/ItemMode.h"
#include "Source/D2Game/Player/PlayerTrade.h"
#include "Source/StormMac/Win32Posix/ItemTables.h"

using namespace Bed;

// Past the gate, which would refuse such a character itself: what an arrival with this seat brings.
static int g_nTaken = 0;  // arrivals the server has got
static int g_nSpoil = 0;  // 0 nothing, 1 class 7, 2 cut off, 3 another version, 4 nothing at all
static int g_nSpoilSeat = -1;
Wifi::Arrival TakeFromGate(Wifi::Host* p) __asm__("__real__ZN10Win32Posix4Wifi4Host11TakeArrivalEv");
Wifi::Arrival TakeSpoiled(Wifi::Host* p) __asm__("__wrap__ZN10Win32Posix4Wifi4Host11TakeArrivalEv");
Wifi::Arrival TakeSpoiled(Wifi::Host* p) {
    Wifi::Arrival t = TakeFromGate(p);
    g_nTaken += t.nSocket >= 0;
    if (t.nSocket < 0 || !g_nSpoil || (g_nSpoilSeat >= 0 && t.nSeat != g_nSpoilSeat))
        return t;
    Bytes& a = t.tBundle.aCharacter;
    if (g_nSpoil == 1)
        a[0x28] = 7;
    else if (g_nSpoil == 2)
        a.resize(0x100);
    else if (g_nSpoil == 3)
        a[4] = 0x7F;
    else
        a.clear();
    if (a.size() > 0x10) {
        const uint32_t nSize = uint32_t(a.size()), nNone = 0;
        memcpy(&a[8], &nSize, 4);
        memcpy(&a[0xC], &nNone, 4);
        const uint32_t nSum = Fog::Save::CalcChecksum(a.data(), int32_t(a.size()));
        memcpy(&a[0xC], &nSum, 4);
    }
    return t;
}

// The host's phone can't take a frame.
static bool g_bRefuse = false;
static int g_nRefusals = 0;
uint32_t CommitAtGate(Wifi::Host* p, std::vector<Wifi::Taken> a) __asm__("__real__ZN10Win32Posix4Wifi4Host6CommitESt6vectorINS0_5TakenESaIS3_EE");
uint32_t CommitOrNot(Wifi::Host* p, std::vector<Wifi::Taken> a) __asm__("__wrap__ZN10Win32Posix4Wifi4Host6CommitESt6vectorINS0_5TakenESaIS3_EE");
uint32_t CommitOrNot(Wifi::Host* p, std::vector<Wifi::Taken> a) {
    if (!g_bRefuse)
        return CommitAtGate(p, std::move(a));
    g_nRefusals++;
    return 0;
}

namespace {

constexpr uint32_t kSeed = 0x51000000;
const char* const kNames[] = {"Aldric", "Bram", "Cora", "Dain", "Edda", "Falk", "Gerda", "Hagen"};
using Phones = std::vector<std::unique_ptr<Phone>>;

Phones Some(size_t n, bool bStash = true) {
    Phones a;
    for (size_t i = 0; i < n; i++) {
        a.push_back(std::make_unique<Phone>(kNames[i], i == 0, uint8_t(i % 7)));
        if (bStash)
            WriteAll(a.back()->StashPath(), NewStash(uint32_t(1000 * (i + 1)), uint8_t(i + 1)));
    }
    return a;
}
std::vector<const Phone*> All(const Phones& a) {
    std::vector<const Phone*> ap;
    for (const auto& p : a)
        ap.push_back(p.get());
    return ap;
}
bool Sit(const Phones& a, bool bStash = true) {
    for (const auto& p : a)
        p->Start();  // so that they load side by side
    bool b = a[0]->Host(bStash);
    for (size_t i = 1; b && i < a.size(); i++)
        b = a[i]->Join(*a[0], bStash);
    return b;
}

// How many of the test's items they have; they have others from the start.
int Own(const std::vector<const Phone*>& ap) {
    int n = 0;
    for (const auto& t : Count(ap).aItems)
        n += t.first >= kSeed && t.first < kSeed + 0x1000 ? t.second : 0;
    return n;
}

// Everything exactly once: nItems items with seeds from kSeed on, and what the stashes began with.
bool Whole(const Phones& a, int nItems, bool bTell) {
    const Content t = Count(All(a));
    uint32_t nGold = 0;
    int nRunes = 0, nWrong = 0;
    for (size_t i = 0; i < a.size(); i++) {
        nGold += uint32_t(1000 * (i + 1));
        nRunes += int(i + 1);
    }
    std::string sWrong;
    for (int i = 0; i < nItems; i++) {
        const auto it = t.aItems.find(kSeed + uint32_t(i));
        const int n = it == t.aItems.end() ? 0 : it->second;
        if (n != 1) {
            nWrong++;
            sWrong += " " + std::to_string(i) + ":" + std::to_string(n);
        }
    }
    const int nRunesNow = t.aStacks.empty() ? 0 : t.aStacks.begin()->second;
    const bool b = t.bGood && !nWrong && t.nGold == nGold && nRunesNow == nRunes;
    if (!b && bTell)
        fprintf(stderr, "    readable %d, items wrong (number:times)%s, gold %u of %u, runes %d of %d\n", t.bGood, sWrong.c_str(), t.nGold, nGold, nRunesNow, nRunes);
    return b;
}

// ---- states a player can be in when it ends ----

enum State { kPageOpen, kOnPointer, kInBag, kInCube, kStates };

int64_t Prepare(::SGAMEDATA* pGame, const Args& t) {
    D2UnitStrc* const p = PlayerOf(pGame, t.sz);
    return p && GiveItem(pGame, p, States::Kind(States::kHelm), uint32_t(t.a[0])) && GiveItem(pGame, p, States::Kind(States::kAxe), uint32_t(t.a[0] + 1)) &&
           (t.a[1] != kInCube || GiveItem(pGame, p, ClassOf("box "), 0x0CBE0000)) && OpenStash(pGame, p);
}
int64_t IdOf(::SGAMEDATA* pGame, const Args& t) {
    D2UnitStrc* const p = ItemOf(PlayerOf(pGame, t.sz), uint32_t(t.a[0]));
    return p ? int64_t(UnitGetId(p)) : -1;
}
// Where the item is: 0 to 5 the page, 100 the pointer, -1 nowhere.
int64_t PlaceOf(::SGAMEDATA* pGame, const Args& t) {
    D2UnitStrc* const pPlayer = PlayerOf(pGame, t.sz);
    D2UnitStrc* const p = ItemOf(pPlayer, uint32_t(t.a[0]));
    if (!p)
        return -1;
    if (Inv::INVENTORYGetHandItem(pPlayer->pInventory) == p)
        return 100;
    return Shared::IsOnSharedPage(pPlayer, p) ? Shared::kPage : int64_t(It::GetContainingInventoryPage(p));
}
bool ComesTo(Phone* pHost, const Phone& t, uint32_t nSeed, int64_t nPlace) {
    int64_t n = -9;
    const bool b = Soon([&] { return (n = pHost->OnServer(PlaceOf, nSeed, 0, 0, 0, t.Name())) == nPlace; }, 5000);
    if (!b)
        fprintf(stderr, "    %s: the item is at %d, not at %d\n", t.Name().c_str(), int(n), int(nPlace));
    return b;
}
void Bring(Phone* pHost, Phone* p, uint32_t nSeed, State eState) {
    CHECK(pHost->OnServer(Prepare, nSeed, eState, 0, 0, p->Name()) == 1);
    const auto Id = [&](uint32_t n) { return uint32_t(pHost->OnServer(IdOf, n, 0, 0, 0, p->Name())); };
    const uint32_t nItem = Id(nSeed);
    CHECK(p->Stash(StashWire::kCmdOpenTab, StashWire::PackOpenTab({StashWire::kTabShared, 0})));
    CHECK(p->Stash(StashWire::kCmdMoveItem, nItem));
    CHECK(ComesTo(pHost, *p, nSeed, Shared::kPage));
    if (eState == kPageOpen)
        return;
    if (eState == kInBag) {
        CHECK(p->Stash(StashWire::kCmdMoveItem, nItem));
        CHECK(ComesTo(pHost, *p, nSeed, INVPAGE_INVENTORY));
        return;
    }
    CHECK(p->Send(0x19, {nItem}));
    CHECK(ComesTo(pHost, *p, nSeed, 100));
    if (eState == kInCube) {
        CHECK(p->Send(0x2A, {nItem, Id(0x0CBE0000)}));
        CHECK(ComesTo(pHost, *p, nSeed, INVPAGE_CUBE));
    }
}

// ---- ways out ----

enum Way { kQuit, kKilled, kFrozen, kRemoved, kFault, kEnd, kHostKilled };

int64_t Remove(::SGAMEDATA*, const Args& t) { return Wifi::TheHost().Remove(int(t.a[0])), 1; }
int64_t FaultNow(::SGAMEDATA*, const Args& t) { return Clients::Fault(int32_t(t.a[0]), "a test"), 1; }
int64_t ClientNo(::SGAMEDATA* pGame, const Args& t) {
    for (D2ClientStrc* p = pGame->pClient; p; p = p->pNext)
        if (strcmp(Clients::GetCharName(p), t.sz) == 0)
            return Clients::GetClientNo(p);
    return -1;
}
int64_t SeatNow(::SGAMEDATA* pGame, const Args& t) { return Clients::SeatOf(int32_t(ClientNo(pGame, t))); }
int64_t Players(::SGAMEDATA* pGame, const Args&) {
    int n = 0;
    for (D2ClientStrc* p = pGame->pClient; p; p = p->pNext)
        n += Clients::ClientGetControlUnit(p, 0) != nullptr;
    return n;
}
int64_t Ask(::SGAMEDATA*, const Args&) { return Server::WifiAskFrame(), 1; }

// Guests fetch what the host kept for them.
void FetchAll(const Phones& a, bool bUnknownToo = false) {
    for (size_t i = 1; i < a.size(); i++)
        a[i]->Start();
    for (size_t i = 1; i < a.size(); i++) {
        const int64_t n = a[i]->Collect(*a[0]);
        if (bUnknownToo && n == -1 - int(Wifi::Collected::Unknown))
            continue;
        if (n < 0)
            fprintf(stderr, "    %s couldn't fetch: %d %s\n", kNames[i], int(n), a[i]->Last().szWhy);
        CHECK(n >= 0);
    }
}

void Out(Way eWay) {
    const Phones a = Some(1 + kStates);
    NEED(Sit(a));
    Phone* const pHost = a[0].get();
    const int nItems = 2 * int(a.size());
    for (size_t i = 0; i < a.size(); i++)
        Bring(pHost, a[i].get(), kSeed + uint32_t(2 * i), i == 0 ? kOnPointer : State(i - 1));
    if (eWay == kHostKilled) {
        pHost->OnServer(Ask);
        CHECK(Soon([&] { return Whole(a, nItems, false); }, 20000));
        pHost->Kill();
        CHECK(pHost->Host(true));
    } else if (eWay == kEnd) {
        CHECK(pHost->End());
        if (!Whole(a, nItems, false)) {
            CHECK(pHost->Host(true));
        }
    } else {
        for (size_t i = 1; i < a.size(); i++) {
            if (eWay == kQuit) {
                const Wifi::SaveState e = a[i]->Leave();
                if (e != Wifi::SaveState::Written)
                    fprintf(stderr, "    %s: the save is %d\n", kNames[i], int(e));
                CHECK(e == Wifi::SaveState::Written);
            } else if (eWay == kKilled) {
                a[i]->Kill();
            } else if (eWay == kFrozen) {
                a[i]->Freeze();
            } else if (eWay == kRemoved) {
                pHost->OnServer(Remove, pHost->OnServer(SeatNow, 0, 0, 0, 0, kNames[i]));
            } else {
                pHost->OnServer(FaultNow, pHost->OnServer(ClientNo, 0, 0, 0, 0, kNames[i]));
            }
        }
        CHECK(Soon([&] { return pHost->OnServer(Players) == 1; }, 40000));
        CHECK(ComesTo(pHost, *a[0], kSeed, 100));  // the others play on
        if (eWay == kQuit)
            CHECK(Own({a[1].get(), a[2].get(), a[3].get(), a[4].get()}) == 8);  // without fetching anything
    }
    if (eWay != kEnd || !Whole(a, nItems, false)) {
        FetchAll(a);
        CHECK(pHost->End());
    }
    CHECK(Whole(a, nItems, true));
}

// ---- the stash left at home ----

int64_t IsClosedFor(::SGAMEDATA* pGame, const Args& t) {
    D2UnitStrc* const p = PlayerOf(pGame, t.sz);
    return p ? Shared::StashOf(p) == nullptr : -1;
}
int64_t Give(::SGAMEDATA* pGame, const Args& t) {
    D2UnitStrc* const p = PlayerOf(pGame, t.sz);
    return !p ? -10 : !GiveItem(pGame, p, States::Kind(States::kHelm), uint32_t(t.a[0])) ? -11 : OpenStash(pGame, p) ? 1 : -12;
}
void LeftAtHome() {
    const Phones a = Some(3);
    for (const auto& p : a)
        p->Start();
    const Bytes aBefore[2] = {ReadAll(a[0]->StashPath()), ReadAll(a[1]->StashPath())};
    NEED(a[0]->Host(false) && a[1]->Join(*a[0], false) && a[2]->Join(*a[0], true));
    for (size_t i = 0; i < a.size(); i++) {
        const int64_t nGiven = a[0]->OnServer(Give, kSeed + i, 0, 0, 0, kNames[i]);
        if (nGiven != 1)
            fprintf(stderr, "    given: %d, players %d\n", int(nGiven), int(a[0]->OnServer(Players)));
        CHECK(nGiven == 1);
        CHECK(a[0]->OnServer(IsClosedFor, 0, 0, 0, 0, kNames[i]) == (i < 2));
        const uint32_t nItem = uint32_t(a[0]->OnServer(IdOf, kSeed + i, 0, 0, 0, kNames[i]));
        CHECK(a[i]->Stash(StashWire::kCmdOpenTab, StashWire::PackOpenTab({StashWire::kTabShared, 0})));
        CHECK(a[i]->Stash(StashWire::kCmdMoveItem, nItem));
        CHECK(ComesTo(a[0].get(), *a[i], uint32_t(kSeed + i), i < 2 ? int64_t(INVPAGE_INVENTORY) : Shared::kPage));
    }
    CHECK(a[1]->Leave() == Wifi::SaveState::Written && a[2]->Leave() == Wifi::SaveState::Written);
    CHECK(a[0]->End());
    CHECK(ReadAll(a[0]->StashPath()) == aBefore[0] && ReadAll(a[1]->StashPath()) == aBefore[1]);
    CHECK(Whole(a, 3, true));
}

// ---- a client that never asks for the Personal tab ----

// Round 1 puts an item on the shared page. In round 2 the first command of all opens that page, and the item goes to the bag.
void NoPersonal() {
    const Phones a = Some(2);
    for (int nRound = 1; nRound <= 2; nRound++) {
        NEED(Sit(a));
        for (size_t i = 0; i < a.size(); i++) {
            const uint32_t nSeed = kSeed + uint32_t(i);
            CHECK(a[0]->OnServer(nRound == 1 ? Give : [](::SGAMEDATA* pGame, const Args& t) -> int64_t { return OpenStash(pGame, PlayerOf(pGame, t.sz)); }, nSeed, 0, 0, 0, kNames[i]) == 1);
            CHECK(a[i]->Stash(StashWire::kCmdOpenTab, StashWire::PackOpenTab({StashWire::kTabShared, 0})));
            const auto Id = [&] { return a[0]->OnServer(IdOf, nSeed, 0, 0, 0, kNames[i]); };
            CHECK(Soon([&] { return Id() >= 0; }));
            CHECK(a[i]->Stash(StashWire::kCmdMoveItem, uint32_t(Id())));
            CHECK(ComesTo(a[0].get(), *a[i], nSeed, nRound == 1 ? Shared::kPage : int64_t(INVPAGE_INVENTORY)));
        }
        a[0]->OnServer(Ask);
        if (nRound == 2)
            CHECK(Soon([&] { return Whole(a, 2, false) && Own({a[1].get()}) == 1; }));
        // Personal only now: it must not bring the stash back as it was.
        CHECK(a[1]->Stash(StashWire::kCmdOpenTab, StashWire::PackOpenTab({StashWire::kTabPersonal, 0})));
        CHECK(a[1]->Stash(StashWire::kCmdOpenTab, StashWire::PackOpenTab({StashWire::kTabShared, 0})));
        CHECK(a[1]->Leave() == Wifi::SaveState::Written);
        CHECK(a[0]->End());
        CHECK(Whole(a, 2, true));
        a[0]->Kill(), a[1]->Kill();
    }
}

// ---- the shared page's number on items that lie on no page ----

int64_t MarkAll(::SGAMEDATA* pGame, const Args& t) {
    D2UnitStrc* const pPlayer = PlayerOf(pGame, t.sz);
    D2UnitStrc *const pHelmet = ItemOf(pPlayer, uint32_t(t.a[0])), *const pHeld = Inv::INVENTORYGetHandItem(pPlayer->pInventory);
    D2ItemGenContextStrc tNew = {};
    tNew.pGame = pGame;
    tNew.nItemClassid = D2Common::DATATBLS::ItemTbls::ItemsConvertItemCodeToItemClassId(uint32_t('g') | 'c' << 8 | 'v' << 16 | ' ' << 24);
    tNew.wItemFormat = pGame->wItemFormat;
    tNew.dwMode = eD2ItemAnimMode_ns::Cursor;
    tNew.usually_one = 1;
    tNew.nItemLevel = 1;
    tNew.eQuality = QUALITY_NORMAL;
    D2UnitStrc* const pGem = D2Game::ITEMS::Items::Drop::CreateItemInstance(pGame, &tNew, 0);
    if (!pHelmet || !pHeld || !pGem)
        return -1;
    It::EditItemDataItemFlag(pGem, ITEMFLAG_IDENTIFIED, 1);
    It::EditItemDataItemFlag(pHelmet, ITEMFLAG_SOCKETED, 1);
    D2Common::Stats::StatsEx::SetUnitStat(pHelmet, UNITSTAT_item_numsockets, 1, 0);
    int32_t nResult = 0;
    if (!D2Game::ITEMS::ItemMode::PutItemInItem(pGame, pPlayer, UnitGetId(pGem), UnitGetId(pHelmet), &nResult, 0, 0, 0, 0))
        return -2;
    It::SetItemDataPage(pGem, eInventoryPage(Shared::kPage));
    int64_t nModes = 1 << UnitGetMode(pGem);
    for (D2UnitStrc* p = Inv::GetFirstItem(pPlayer->pInventory); p; p = Inv::GetNextItem(p)) {
        if (UnitGetMode(p) != eD2ItemAnimMode_ns::Container) {
            It::SetItemDataPage(p, eInventoryPage(Shared::kPage));
            nModes |= 1 << UnitGetMode(p);
        }
    }
    It::SetItemDataPage(pHeld, eInventoryPage(Shared::kPage));
    return nModes | 1 << UnitGetMode(pHeld);
}
int64_t OnShared(::SGAMEDATA* pGame, const Args& t) {
    D2UnitStrc* const pPlayer = PlayerOf(pGame, t.sz);
    int n = 0;
    for (D2UnitStrc* p = Inv::GetFirstItem(pPlayer->pInventory); p; p = Inv::GetNextItem(p))
        n += Shared::IsOnSharedPage(pPlayer, p);
    return n;
}
int64_t InSockets(::SGAMEDATA* pGame, const Args& t) {
    D2UnitStrc* const p = ItemOf(PlayerOf(pGame, t.sz), uint32_t(t.a[0]));
    return p && p->pInventory ? int64_t(Inv::ItemItemsInItem(p->pInventory)) : -1;
}
int64_t FreePlace(::SGAMEDATA* pGame, const Args& t) {
    D2UnitStrc* const pPlayer = PlayerOf(pGame, t.sz);
    int nX = 0, nY = 0;
    const int32_t nRecord = D2Common::Units::GetInventoryRecordId(pPlayer, INVPAGE_INVENTORY, pGame->bExpansion);
    return Inv::FindItemGridPosition(pPlayer->pInventory, ItemOf(pPlayer, uint32_t(t.a[0])), nRecord, &nX, &nY, INVPAGE_INVENTORY) ? nX | nY << 8 : -1;
}
// Worn, in the belt, in a socket and on the pointer: such a character is taken, nothing of it gets into the stash, and nothing is lost.
void StrayPage() {
    const Phones a = Some(2);
    NEED(Sit(a));
    CHECK(a[0]->OnServer(Give, kSeed + 2, 0, 0, 0, kNames[1]) == 1);
    Bring(a[0].get(), a[1].get(), kSeed, kOnPointer);
    const int64_t nModes = a[0]->OnServer(MarkAll, kSeed + 2, 0, 0, 0, kNames[1]);
    printf("    marked modes %x\n", unsigned(nModes));
    CHECK(nModes == (1 << eD2ItemAnimMode_ns::Equipment | 1 << eD2ItemAnimMode_ns::Belt | 1 << eD2ItemAnimMode_ns::Cursor | 1 << eD2ItemAnimMode_ns::InItem));
    for (int nRound = 1; nRound <= 2; nRound++) {
        CHECK(a[1]->Leave() == Wifi::SaveState::Written);
        CHECK(Whole(a, 3, true));
        a[1]->Kill();
        NEED(a[1]->Join(*a[0], true));
        CHECK(ComesTo(a[0].get(), *a[1], kSeed, nRound == 1 ? 100 : int64_t(INVPAGE_INVENTORY)));
        CHECK(a[0]->OnServer(InSockets, kSeed + 2, 0, 0, 0, kNames[1]) == 1);
        CHECK(a[0]->OnServer([](::SGAMEDATA* pGame, const Args& t) -> int64_t { return OpenStash(pGame, PlayerOf(pGame, t.sz)); }, 0, 0, 0, 0, kNames[1]) == 1);
        CHECK(a[1]->Stash(StashWire::kCmdOpenTab, StashWire::PackOpenTab({StashWire::kTabShared, 0})));
        CHECK(a[0]->OnServer(OnShared, 0, 0, 0, 0, kNames[1]) == 0);
        if (nRound == 1) {
            const int64_t nPlace = a[0]->OnServer(FreePlace, kSeed, 0, 0, 0, kNames[1]);
            CHECK(nPlace >= 0);
            CHECK(a[1]->Send(0x18, {uint32_t(a[0]->OnServer(IdOf, kSeed, 0, 0, 0, kNames[1])), uint32_t(nPlace & 0xFF), uint32_t(nPlace >> 8), INVPAGE_INVENTORY}));
            CHECK(ComesTo(a[0].get(), *a[1], kSeed, INVPAGE_INVENTORY));
        }
    }
    CHECK(a[1]->Leave() == Wifi::SaveState::Written);
    CHECK(a[0]->End());
    CHECK(Whole(a, 3, true));
}

// ---- characters the game can't take ----

int64_t Spoil(::SGAMEDATA*, const Args& t) { return g_nSpoil = int(t.a[0]), 1; }
void Refused() {
    const Phones a = Some(7);
    for (const auto& p : a)
        p->Start();
    NEED(a[0]->Host(true) && a[1]->Join(*a[0], true));
    CHECK(a[0]->OnServer(Give, kSeed, 0, 0, 0, kNames[0]) == 1 && a[0]->OnServer(Give, kSeed + 1, 0, 0, 0, kNames[1]) == 1);
    for (int i = 1; i <= 4; i++) {
        const Bytes aBefore = ReadAll(a[size_t(i) + 1]->CharacterFile());
        a[0]->OnServer(Spoil, i);
        CHECK(!a[size_t(i) + 1]->Join(*a[0], true));
        CHECK(Soon([&] { return a[size_t(i) + 1]->Look().bEnded && a[size_t(i) + 1]->Last().nEvent >= 0; }));
        printf("    kind %d: refused with %d, event %d\n", i, a[size_t(i) + 1]->Last().nRefused, a[size_t(i) + 1]->Last().nEvent);
        CHECK(a[size_t(i) + 1]->Last().nEvent == int(Wifi::Event::CantLoad));
        CHECK(Soon([&] { return a[size_t(i) + 1]->Collect(*a[0]) == 0; }));  // nothing to fetch
        CHECK(Soon([&] { return a[0]->OnServer(Players) == 2; }));
        CHECK(ReadAll(a[size_t(i) + 1]->CharacterFile()) == aBefore);
    }
    a[0]->OnServer(Spoil, 0);
    CHECK(a[6]->Join(*a[0], true));  // their seats are free again, and a good one still comes in
    CHECK(a[0]->OnServer(Give, kSeed + 2, 0, 0, 0, kNames[6]) == 1);
    CHECK(a[1]->Leave() == Wifi::SaveState::Written && a[6]->Leave() == Wifi::SaveState::Written);
    CHECK(a[0]->End());
    CHECK(Whole(a, 3, true));
}
// The host's own client gets its words as well.
void RefusedHost() {
    for (int i = 1; i <= 4; i++) {
        Phone t("Aldric", true);
        t.Start();
        t.OnServer(Spoil, i);
        CHECK(!t.Host(true));
        CHECK(Soon([&] { return t.Look().bEnded; }));
        printf("    kind %d: refused with %d\n", i, t.Last().nRefused);
        CHECK(t.End());
    }
}

// ---- items on their way between players ----

int64_t Hand(::SGAMEDATA* pGame, const Args& t) {
    return HandOver(pGame, kNames[t.a[0]], kNames[t.a[1]], uint32_t(t.a[2]));
}
struct Hands {
    std::vector<size_t> anWith;  // by item: whose bag
    std::mt19937 tRandom;
    int nDone = 0;

    void Deal(const Phones& a, int nEach, unsigned nSeed) {
        tRandom.seed(nSeed);
        for (size_t i = 0; i < a.size(); i++)
            for (int n = 0; n < nEach; n++) {
                CHECK(a[0]->OnServer(Give, kSeed + anWith.size(), 0, 0, 0, kNames[i]) == 1);
                anWith.push_back(i);
            }
    }
    void Pass(const Phones& a, const std::vector<size_t>& aIn, int nTimes) {
        for (int n = 0; n < nTimes; n++) {
            const size_t nItem = tRandom() % anWith.size(), nTo = aIn[tRandom() % aIn.size()];
            if (a[0]->OnServer(Hand, int64_t(anWith[nItem]), int64_t(nTo), int64_t(kSeed + nItem)) == 1) {
                anWith[nItem] = nTo;
                nDone++;
            }
        }
    }
};
void Eight() {
    const Phones a = Some(8);
    NEED(Sit(a));
    Hands t;
    t.Deal(a, 2, 8);
    std::vector<size_t> aIn = {0, 1, 2, 3, 4, 5, 6, 7};
    while (aIn.size() > 1) {  // each time one goes, in one of three ways, straight after items have changed hands
        t.Pass(a, aIn, 30);
        const size_t nWho = aIn.back();
        aIn.pop_back();
        if (nWho % 3 == 0)
            a[nWho]->Kill();
        else if (nWho % 3 == 1)
            CHECK(a[nWho]->Leave() == Wifi::SaveState::Written);
        else
            a[0]->OnServer(Remove, a[0]->OnServer(SeatNow, 0, 0, 0, 0, kNames[nWho]));
        CHECK(Soon([&] { return a[0]->OnServer(Players) == int64_t(aIn.size()); }, 30000));
    }
    printf("    %d times an item changed hands\n", t.nDone);
    FetchAll(a);
    CHECK(a[0]->End());
    CHECK(Whole(a, 16, true));
}

int64_t Die(::SGAMEDATA* pGame, const Args& t) {
    const Args tHand{{t.a[2], t.a[3], t.a[4]}, {}};
    DieAt(int(t.a[0]), t.a[1] != 0);
    Server::WifiAskFrame();
    return Hand(pGame, tHand);
}
// The host dies at one moment while an item has just changed hands; then all get back what was kept. n: first moment of the four.
void HostDies() {
    for (int i = 0; i < 6; i++) {
        const bool bLeaver = i >= 2;
        const Phones a = Some(3);
        NEED(Sit(a));
        Hands t;
        t.Deal(a, 2, unsigned(i));
        a[0]->OnServer(Ask);
        CHECK(Soon([&] { return Whole(a, 6, false); }));
        // 0, 1: before and after a frame. 2, 3: before and after the frame of one who leaves. 4, 5: at the end of the leaver itself.
        if (bLeaver) {
            a[0]->OnServer([](::SGAMEDATA*, const Args& tArgs) -> int64_t { return DieAt(int(tArgs.a[0]), tArgs.a[1] != 0), 1; }, i < 4 ? 1 : 2, i % 2);
            a[0]->OnServer(Hand, 1, 0, kSeed + 2);
            const uint8_t nLeave = 0x69;
            a[1]->Send({nLeave});
        } else {
            a[0]->OnServer(Die, 1, i % 2, 1, 0, "");
        }
        CHECK(a[0]->Wait());  // killed by itself
        CHECK(a[0]->Host(true));
        FetchAll(a);
        CHECK(a[0]->End());
        const int nBefore = g_nFailures;
        CHECK(Whole(a, 6, true));
        if (g_nFailures != nBefore)
            fprintf(stderr, "    at moment %d\n", i);
    }
}

// ---- the world stands ----

void Stands() {
    const Phones a = Some(3);
    NEED(Sit(a));
    for (size_t i = 0; i < 3; i++)
        Bring(a[0].get(), a[i].get(), kSeed + uint32_t(2 * i), i == 2 ? kInBag : kOnPointer);
    CHECK(a[0]->Tell(Do::Pause).n == 0);
    CHECK(Soon([&] { return Whole(a, 6, false); }));  // the last frame before the rest
    a[1]->Send({0x69});
    CHECK(Soon([&] { return a[0]->OnServer(Players) == 2; }));
    a[2]->Kill();
    CHECK(Soon([&] { return a[0]->OnServer(Players) == 1; }, 30000));
    CHECK(a[0]->Tell(Do::Resume).n == 0);
    FetchAll(a);
    CHECK(a[1]->Join(*a[0], true));
    CHECK(a[0]->Tell(Do::Pause).n == 0);
    CHECK(a[0]->End());  // while it stands
    if (!Whole(a, 6, false)) {
        CHECK(a[0]->Host(true));
        FetchAll(a);
        CHECK(a[0]->End());
    }
    CHECK(Whole(a, 6, true));
}

// ---- several games in the same programs ----

void Again() {
    const Phones a = Some(3);
    Hands t;
    for (int nRound = 0; nRound < 4; nRound++) {
        NEED(a[0]->Host(true));
        for (size_t i = 1; i < a.size(); i++)
            NEED(a[i]->Join(*a[0], true));
        if (nRound == 0)
            t.Deal(a, 2, 4);
        t.Pass(a, {0, 1, 2}, 10);
        if (nRound % 2)
            CHECK(a[1]->Leave() == Wifi::SaveState::Written);
        if (nRound == 2)
            CHECK(a[0]->Tell(Do::Pause).n == 0);
        CHECK(a[0]->End());
        for (size_t i = nRound % 2 ? 2 : 1; i < a.size(); i++)
            CHECK(Soon([&] { return a[i]->Look().bEnded; }));
        CHECK(Soon([&] { return Whole(a, 6, false); }));
        CHECK(Whole(a, 6, true));
    }
}

// ---- a guest who is cut off while joining ----

int64_t Taken(::SGAMEDATA*, const Args&) { return g_nTaken; }
void Cut() {
    const Phones a = Some(2);
    NEED(a[0]->Host(true));
    a[1]->Start(), a[1]->Look();
    const Clock::time_point tStart = Clock::now();
    NEED(a[1]->Join(*a[0], true));
    const int nWhole = int(std::chrono::duration_cast<std::chrono::microseconds>(Clock::now() - tStart).count());
    CHECK(a[0]->OnServer(Give, kSeed, 0, 0, 0, kNames[1]) == 1);
    CHECK(a[1]->Leave() == Wifi::SaveState::Written);
    constexpr int kCuts = 16;
    for (int i = kCuts - 1; i >= 0; i--) {  // the early ones last: who breaks off while the host is asked has to wait a minute
        a[1]->Start(), a[1]->Look();
        const int64_t nTaken = a[0]->OnServer(Taken);
        CHECK(a[1]->Say(Do::Join, Phone::JoinOf(*a[0], true)));
        usleep(useconds_t(nWhole / kCuts * i));
        a[1]->Kill();
        CHECK(Soon([&] { return a[0]->OnServer(Players) == 1; }, 30000));
        FetchAll(a, a[0]->OnServer(Taken) == nTaken);  // the host doesn't know who never said that their note was written
        const int nBefore = g_nFailures;
        CHECK(Whole(a, 1, true));
        if (g_nFailures != nBefore)
            fprintf(stderr, "    cut off after %d of %d us\n", nWhole / kCuts * i, nWhole);
    }
    a[1]->Start(), a[1]->Look();
    CHECK(Soon([&] { return usleep(500000), a[1]->Tell(Do::Join, Phone::JoinOf(*a[0], true)).n == 1; }, 75000));
    CHECK(a[1]->Leave() == Wifi::SaveState::Written);
    CHECK(a[0]->End());
    CHECK(Whole(a, 1, true));
}

// ---- guests who break off before they are in the game ----

int64_t SeatsTaken(::SGAMEDATA*, const Args&) {
    int n = 0;
    for (const Wifi::Seat& t : Wifi::TheHost().Seats())
        n += t.eState != Wifi::Seat::Free;
    return n;
}
void Early() {
    const Phones a = Some(2);
    NEED(a[0]->Host(true));
    const auto Free = [&] { return Soon([&] { return a[0]->OnServer(SeatsTaken) == 1; }, 30000); };
    for (const Upto eUpto : {kWelcome, kLogon}) {
        for (int i = 0; i < Wifi::kMostPlayers + 2; i++) {
            NEED(a[1]->Join(*a[0], true, eUpto));
            NEED(Free());
        }
        a[1]->Kill();
    }
    FetchAll(a, true);  // as the title screen does: the new program looks through the notes before it joins
    NEED(a[1]->Join(*a[0], true));
    CHECK(a[0]->OnServer(Give, kSeed, 0, 0, 0, kNames[1]) == 1);
    CHECK(a[1]->Leave() == Wifi::SaveState::Written);
    CHECK(Free());
    CHECK(a[0]->End());
    CHECK(Whole(a, 1, true));
}

// Seven at once, killed after their welcome; then all of them want to come back.
void EarlyAll() {
    const Phones a = Some(Wifi::kMostPlayers);
    NEED(a[0]->Host(true));
    for (size_t i = 1; i < a.size(); i++) {
        a[i]->Start(), a[i]->Look();
        NEED(a[i]->Tell(Do::Join, Phone::JoinOf(*a[0], true, kWelcome)).n == 1);
        a[i]->Kill();
    }
    CHECK(Soon([&] { return a[0]->OnServer(SeatsTaken) == 1; }, 30000));
    FetchAll(a);
    for (size_t i = 1; i < a.size(); i++)
        CHECK(a[i]->Join(*a[0], true));
    CHECK(a[0]->OnServer(Players) == Wifi::kMostPlayers);
    CHECK(a[0]->End());
}

// ---- no trade while the host can't save ----

int64_t DiskFull(::SGAMEDATA*, const Args& t) {  // no file of the host gets a byte more
    signal(SIGXFSZ, SIG_IGN);
    rlimit tLimit;
    getrlimit(RLIMIT_FSIZE, &tLimit);
    tLimit.rlim_cur = t.a[0] ? 0 : tLimit.rlim_max;
    return setrlimit(RLIMIT_FSIZE, &tLimit) == 0;
}
int64_t IsFull(::SGAMEDATA*, const Args&) { return Wifi::TheHost().IsFull(); }
int64_t StartTrade(::SGAMEDATA* pGame, const Args& t) {
    D2UnitStrc *const pA = PlayerOf(pGame, kNames[t.a[0]]), *const pB = PlayerOf(pGame, kNames[t.a[1]]);
    return D2Game::PLAYER::PlayerTrade::CheckIfCanStartTradeWithPlayer(pGame, pA, pB), D2Common::Units::GetPlayerData(pA)->dwTradeState;
}
int64_t TradeState(::SGAMEDATA* pGame, const Args& t) { return D2Common::Units::GetPlayerData(PlayerOf(pGame, t.sz))->dwTradeState; }
int64_t Offered(::SGAMEDATA* pGame, const Args& t) {
    int n = 0;
    for (D2UnitStrc* p = Inv::GetFirstItem(PlayerOf(pGame, t.sz)->pInventory); p; p = Inv::GetNextItem(p))
        n += It::GetContainingInventoryPage(p) == INVPAGE_TRADEGRID2;
    return n;
}
int64_t InBag(::SGAMEDATA* pGame, const Args& t) { return GiveItem(pGame, PlayerOf(pGame, t.sz), States::Kind(States::kHelm), uint32_t(t.a[0])); }
// Opened, and each side offers the item with this seed.
void OpenTrade(const Phones& a, const uint32_t (&anSeeds)[2]) {
    NEED(Soon([&] { return a[0]->OnServer(StartTrade, 1, 2) == 1; }, 30000));  // they may not for 5 s after the last one
    NEED(a[2]->Stash(3, 0));
    const auto IsAt = [&](size_t i, int64_t n) { return Soon([&] { return a[0]->OnServer(TradeState, 0, 0, 0, 0, kNames[i]) == n; }, 15000); };
    for (size_t i = 1; i <= 2; i++) {
        NEED(IsAt(i, 3));
        const uint32_t nItem = uint32_t(a[0]->OnServer(IdOf, anSeeds[i - 1], 0, 0, 0, kNames[i]));
        CHECK(a[i]->Send(0x19, {nItem}));
        CHECK(ComesTo(a[0].get(), *a[i], anSeeds[i - 1], 100));
        CHECK(a[i]->Send(0x18, {nItem, 0, 0, INVPAGE_TRADEGRID2}));
        CHECK(ComesTo(a[0].get(), *a[i], anSeeds[i - 1], INVPAGE_TRADEGRID2));
    }
    NEED(IsAt(1, 3) && IsAt(2, 3));
}
// Open when the disk fills up: both sides close although nobody says anything more.
void FullOpen() {
    const Phones a = Some(3);
    NEED(Sit(a));
    for (size_t i = 0; i < 3; i++)
        CHECK(a[0]->OnServer(InBag, kSeed + i, 0, 0, 0, kNames[i]) == 1);
    a[0]->OnServer(Ask);
    CHECK(Soon([&] { return Whole(a, 3, false); }));
    OpenTrade(a, {kSeed + 1, kSeed + 2});
    a[0]->OnServer(DiskFull, 1);
    a[0]->OnServer(Ask);
    CHECK(Soon([&] { return a[0]->OnServer(IsFull) == 1; }));
    for (size_t i = 1; i <= 2; i++) {
        CHECK(Soon([&] { return a[0]->OnServer(TradeState, 0, 0, 0, 0, kNames[i]) == 0; }));
        CHECK(ComesTo(a[0].get(), *a[i], kSeed + uint32_t(i), INVPAGE_INVENTORY) && a[0]->OnServer(Offered, 0, 0, 0, 0, kNames[i]) == 0);
    }
    a[0]->OnServer(DiskFull, 0);
    CHECK(Soon([&] { return a[0]->OnServer(IsFull) == 0; }, 30000));
    usleep(1500000);  // the guests are told within a second
    for (size_t i = 1; i <= 2; i++) {
        CHECK(int(a[i]->Leave()) == int(Wifi::SaveState::Written));
        CHECK(Own({a[i].get()}) == 1);
    }
    CHECK(a[0]->End());
}
void Full() {
    const Phones a = Some(3);
    NEED(Sit(a));
    for (size_t i = 0; i < 3; i++)
        CHECK(a[0]->OnServer(InBag, kSeed + i, 0, 0, 0, kNames[i]) == 1);
    a[0]->OnServer(Ask);
    CHECK(Soon([&] { return Whole(a, 3, false); }));

    OpenTrade(a, {kSeed + 1, kSeed + 2});
    CHECK(a[1]->Stash(4, 0));  // only the other one's accept is missing
    CHECK(Soon([&] { return a[0]->OnServer(TradeState, 0, 0, 0, 0, kNames[1]) == 4; }));
    CHECK(a[0]->OnServer(IsFull) == 0);
    a[0]->OnServer(DiskFull, 1);
    a[0]->OnServer(Ask);
    CHECK(Soon([&] { return a[0]->OnServer(IsFull) == 1; }));
    CHECK(a[2]->Stash(4, 0));
    for (size_t i = 1; i <= 2; i++) {
        CHECK(Soon([&] { return a[0]->OnServer(TradeState, 0, 0, 0, 0, kNames[i]) == 0; }));
        CHECK(ComesTo(a[0].get(), *a[i], kSeed + uint32_t(i), INVPAGE_INVENTORY));
        CHECK(a[0]->OnServer(Offered, 0, 0, 0, 0, kNames[i]) == 0);
    }
    usleep(5500000);  // past the wait after every trade
    const int nTold = a[1]->Look().anSeen[0x5A];
    CHECK(a[0]->OnServer(StartTrade, 1, 2) == 0);
    CHECK(Soon([&] { return a[1]->Look().anSeen[0x5A] == nTold + 1; }));

    a[0]->OnServer(DiskFull, 0);
    CHECK(Soon([&] { return a[0]->OnServer(IsFull) == 0; }, 30000));
    usleep(1500000);  // the guests are told within a second
    OpenTrade(a, {kSeed + 1, kSeed + 2});
    CHECK(a[1]->Stash(4, 0) && a[2]->Stash(4, 0));
    CHECK(ComesTo(a[0].get(), *a[1], kSeed + 2, INVPAGE_INVENTORY) && ComesTo(a[0].get(), *a[2], kSeed + 1, INVPAGE_INVENTORY));
    for (size_t i = 1; i <= 2; i++) {
        const Wifi::SaveState e = a[i]->Leave();
        CHECK(e == Wifi::SaveState::Written);
        if (e != Wifi::SaveState::Written)
            fprintf(stderr, "    %s left with %d\n", kNames[i], int(e));
    }
    CHECK(Own({a[1].get()}) == 1 && Own({a[2].get()}) == 1);
    CHECK(a[0]->End());
    CHECK(Whole(a, 3, true));
}

// ---- no trade with somebody who can't be saved ----

int64_t Refuse(::SGAMEDATA*, const Args& t) { return g_bRefuse = t.a[0], g_nRefusals = 0, 1; }
int64_t Refusals(::SGAMEDATA*, const Args&) { return g_nRefusals; }
constexpr uint32_t kFill = 0x70000000;
int64_t SavedBytes(::SGAMEDATA* pGame, const Args& t) {
    Shared::Pair tPair;
    StashWire::Text eText;
    return Shared::TakePair(pGame, PlayerOf(pGame, t.sz), &tPair, &eText) ? int64_t(tPair.aCharacter.size()) : 0;
}
struct Bits {
    Bytes a;
    size_t n = 0;
    void Put(uint32_t v, int nBits) {
        for (int i = 0; i < nBits; i++, n++) {
            if (n / 8 >= a.size())
                a.push_back(0);
            a[n / 8] |= uint8_t((v >> i & 1) << n % 8);
        }
    }
};
// A magic jewel with these properties, as a save has it.
Bytes JewelBytes(const std::vector<int>& anStats) {
    const auto& t = Wifi::Tables()->Rows();
    Bits p;
    uint32_t nCode;
    memcpy(&nCode, "jew ", 4);
    p.Put(0x4D4A, 16), p.Put(0x10, 32), p.Put(101, 10), p.Put(0, 3), p.Put(0, 4), p.Put(0, 4), p.Put(0, 4), p.Put(1, 3), p.Put(nCode, 32);
    p.Put(0, 3), p.Put(1, 32), p.Put(1, 7), p.Put(4, 4), p.Put(0, 1), p.Put(0, 1), p.Put(0, 22), p.Put(0, 1);
    for (const int n : anStats) {
        p.Put(uint32_t(n), 9);
        const int nTogether = Win32Posix::Check::TableRows::Together(n);
        if (nTogether <= 1)
            p.Put(0, t.aStats[size_t(n)].nSaveParamBits);
        for (int i = 0; i < std::max(nTogether, 1); i++) {
            const auto& r = t.aStats[size_t(n + i)];
            p.Put(uint32_t(r.nSaveAdd + (1 << r.nShift)), r.nSaveBits);
        }
    }
    p.Put(0x1FF, 9);
    return p.a;
}
// One with every property that a save can have on it: some 240 bytes.
D2UnitStrc* LargeJewel(::SGAMEDATA* pGame, uint32_t nSeed) {
    static Bytes s_a;
    if (s_a.empty()) {
        const auto& aRows = Wifi::Tables()->Rows().aStats;
        std::vector<int> an;
        for (int n = 4; n < int(aRows.size()); n++) {  // not the skills, what charges, and a day and night
            if (!aRows[size_t(n)].nSaveBits || aRows[size_t(n)].nEncode || n == 72 || n == 73 || n == 83 || n == 97 || n == 98 || (n >= 151 && n <= 155) || n == 179 || n == 180 || n == 188 || (n >= 194 && n <= 204))
                continue;
            an.push_back(n);
            const Bytes a = JewelBytes(an);
            Win32Posix::Check::ItemFacts tFacts;
            Win32Posix::Check::Fault tFault;
            if (!CheckItem(a.data(), a.size(), *Wifi::Tables(), &tFacts, &tFault))
                an.pop_back();
        }
        s_a = JewelBytes(an);
        s_a.resize(s_a.size() + 64);
    }
    D2UnitDataItemDetailsStrc t = {};
    int nUsed = 0;
    if (!It::ITEMSReadInfoFromStreamVersioned(s_a.data(), s_a.size(), 1, &t, 101))
        return nullptr;
    D2UnitStrc* const p = D2Game::ITEMS::Items::Drop::ITEMSCreateEx(pGame, nullptr, s_a.data(), s_a.size(), 1, &t, &nUsed, 101);
    if (p)
        p->nInitSeed = nSeed;
    return p;
}
int64_t GiveLarge(::SGAMEDATA* pGame, const Args& t) {
    D2UnitStrc* const p = LargeJewel(pGame, uint32_t(t.a[0]));
    return p && PutAway(pGame, PlayerOf(pGame, t.sz), p);
}
// Until their save has a[0] bytes, or no longer any room at all. With daggers of seven sockets, which the loader doesn't fill again: no real items
// are so large.
int64_t Fill(::SGAMEDATA* pGame, const Args& t) {
    D2UnitStrc* const pPlayer = PlayerOf(pGame, t.sz);
    for (;;) {
        const int64_t nNow = SavedBytes(pGame, t), nLeft = t.a[0] - nNow;
        if (nNow == 0 || nLeft <= 0)
            return nNow;
        D2UnitStrc* const p = nLeft > 350 ? MakeItem(pGame, ClassOf("dgr ")) : MakeItem(pGame, ClassOf("rin "));
        if (!p)
            return -2;
        p->nInitSeed = kFill;
        if (nLeft > 350) {
            It::EditItemDataItemFlag(p, ITEMFLAG_SOCKETED, 1);
            D2Common::Stats::StatsEx::SetUnitStat(p, UNITSTAT_item_numsockets, 7, 0);
            for (int64_t i = std::min<int64_t>(7, (nLeft - 100) / 250); i > 0; i--) {
                D2UnitStrc* const pInside = LargeJewel(pGame, kFill);
                int32_t nResult = 0;
                if (pInside)
                    D2Common::Units::ChangeAnimMode(pInside, eD2ItemAnimMode_ns::Cursor);
                if (!pInside || !D2Game::ITEMS::ItemMode::PutItemInItem(pGame, nullptr, UnitGetId(pInside), UnitGetId(p), &nResult, 0, 0, 0, 0))
                    return -1000 - 10 * nNow - i;
            }
        }
        if (!PutAway(pGame, pPlayer, p, INVPAGE_STASH) && !PutAway(pGame, pPlayer, p, INVPAGE_CUBE) && !PutAway(pGame, pPlayer, p))
            return -nNow;
    }
}
int64_t Unfill(::SGAMEDATA* pGame, const Args& t) {
    int n = 0;
    for (D2UnitStrc* p; (p = ItemOf(PlayerOf(pGame, t.sz), kFill)); n++) {
        if (!Inv::RemoveItemFromInventory(p))
            return -1;
        D2Game::UNIT::SUnit::FreeServerUnit(pGame, p);
    }
    return n;
}
int64_t OfferedBytes(::SGAMEDATA* pGame, const Args& t) {
    uint8_t a[0x400];
    return It::SerializeItem(ItemOf(PlayerOf(pGame, t.sz), uint32_t(t.a[0])), a, sizeof a, (D2StatListExStrc*)0x1, 1, 0);
}
void TooLarge() {
    const Phones a = Some(3);
    NEED(Sit(a));
    CHECK(a[0]->OnServer(InBag, kSeed, 0, 0, 0, kNames[0]) == 1);
    CHECK(a[0]->OnServer(InBag, kSeed + 1, 0, 0, 0, kNames[1]) == 1);
    CHECK(a[0]->OnServer(GiveLarge, kSeed + 2, 0, 0, 0, kNames[2]) == 1);

    a[0]->OnServer(Refuse, 1);  // a phone would refuse such items when it gets them with a save

    // Too large already, whoever of the two asks.
    const int64_t nFilled = a[0]->OnServer(Fill, D2_SAVE_FILE_MAX + 1, 0, 0, 0, kNames[1]);
    if (nFilled != 0)
        fprintf(stderr, "    not filled: %d\n", int(nFilled));
    NEED(nFilled == 0);
    for (const auto& [nFrom, nTo] : {std::pair(1, 2), std::pair(2, 1)}) {
        const int nTold = a[nFrom]->Look().anSeen[0x5A];
        CHECK(a[0]->OnServer(StartTrade, nFrom, nTo) == 0);
        CHECK(Soon([&] { return a[nFrom]->Look().anSeen[0x5A] == nTold + 1; }));
    }
    CHECK(a[0]->OnServer(Unfill, 0, 0, 0, 0, kNames[1]) > 0);

    // They become so between asking and answering.
    NEED(a[0]->OnServer(StartTrade, 1, 2) == 1);
    CHECK(a[0]->OnServer(Fill, D2_SAVE_FILE_MAX + 1, 0, 0, 0, kNames[2]) == 0);
    CHECK(a[2]->Stash(3, 0));
    for (size_t i = 1; i <= 2; i++)
        CHECK(Soon([&] { return a[0]->OnServer(TradeState, 0, 0, 0, 0, kNames[i]) == 0; }));
    CHECK(a[0]->OnServer(Unfill, 0, 0, 0, 0, kNames[2]) > 0);

    // They still fit, but not with what they would get.
    const int64_t nMore = a[0]->OnServer(OfferedBytes, kSeed + 2, 0, 0, 0, kNames[2]) - a[0]->OnServer(OfferedBytes, kSeed + 1, 0, 0, 0, kNames[1]);
    NEED(nMore > 0);
    const int64_t nFull = a[0]->OnServer(Fill, D2_SAVE_FILE_MAX - nMore + 1, 0, 0, 0, kNames[1]);
    CHECK(nFull > 0);
    printf("    the save has %d bytes, and the trade brings %d more\n", int(nFull), int(nMore));
    OpenTrade(a, {kSeed + 1, kSeed + 2});
    CHECK(a[1]->Stash(4, 0) && a[2]->Stash(4, 0));
    for (size_t i = 1; i <= 2; i++) {
        CHECK(ComesTo(a[0].get(), *a[i], kSeed + uint32_t(i), INVPAGE_INVENTORY));
        CHECK(a[0]->OnServer(Offered, 0, 0, 0, 0, kNames[i]) == 0);
    }
    CHECK(a[1]->Stash(2, 0));
    CHECK(a[0]->OnServer(Unfill, 0, 0, 0, 0, kNames[1]) > 0);
    a[0]->OnServer(Refuse, 0);

    OpenTrade(a, {kSeed + 1, kSeed + 2});
    CHECK(a[1]->Stash(4, 0) && a[2]->Stash(4, 0));
    CHECK(ComesTo(a[0].get(), *a[1], kSeed + 2, INVPAGE_INVENTORY) && ComesTo(a[0].get(), *a[2], kSeed + 1, INVPAGE_INVENTORY));
    CHECK(a[1]->Leave() == Wifi::SaveState::Written && a[2]->Leave() == Wifi::SaveState::Written);
    CHECK(a[0]->End());
    CHECK(Whole(a, 3, true));
    CHECK(Own({a[1].get()}) == 1 && Own({a[2].get()}) == 1);
}

// ---- the end: quick, and with what happened last ----

// Ends the game, fetches what is left, and counts. The server has to be quick; a guest's phone may be slow with its last save.
void EndAndCount(const Phones& a, int nItems, const char* szWhat) {
    const Clock::time_point tStart = Clock::now();
    CHECK(a[0]->End());
    const int nMs = int(std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - tStart).count()), nServerMs = a[0]->Last().nServerMs;
    if (!Whole(a, nItems, false)) {
        a[0]->Kill();
        NEED(a[0]->Host(true));
        FetchAll(a);
        CHECK(a[0]->End());
    }
    CHECK(Whole(a, nItems, true));
    CHECK(nServerMs < 3000);
    printf("    %s: the end took %d ms, the server's %d\n", szWhat, nMs, nServerMs);
}
void OneEach(const Phones& a) {
    for (size_t i = 0; i < a.size(); i++)
        CHECK(a[0]->OnServer(InBag, kSeed + i, 0, 0, 0, kNames[i]) == 1);
}

// One leaves with what they have just got; the host dies before any other frame.
void LeaveThenDies() {
    const Phones a = Some(3);
    NEED(Sit(a));
    OneEach(a);
    a[0]->OnServer(Ask);
    CHECK(Soon([&] { return Whole(a, 3, false); }));
    CHECK(a[0]->OnServer(Hand, 1, 0, kSeed + 1) == 1);
    CHECK(a[0]->OnServer(Hand, 2, 1, kSeed + 2) == 1);
    CHECK(a[1]->Leave() == Wifi::SaveState::Written);
    a[0]->Kill();
    CHECK(a[0]->Host(true));
    FetchAll(a);
    CHECK(a[0]->End());
    CHECK(Whole(a, 3, true));
    CHECK(Own({a[0].get()}) == 2 && Own({a[1].get()}) == 1);
}

void StandsThenEnds() {
    const Phones a = Some(3);
    NEED(Sit(a));
    OneEach(a);
    a[0]->Tell(Do::Pause);
    CHECK(Soon([&] { return Whole(a, 3, false); }));
    usleep(3000000);
    CHECK(a[0]->OnServer(Hand, 1, 2, kSeed + 1) == 1);  // as a message that was still on its way
    EndAndCount(a, 3, "after a pause");
    CHECK(Own({a[1].get()}) == 0 && Own({a[2].get()}) == 2);
}

void Flooded(int nGap) {
    const Phones a = Some(3);
    NEED(Sit(a));
    a[0]->OnServer(Ask);
    usleep(4000000);
    OneEach(a);  // in no frame before the last one
    Args t{};
    t.a[0] = 15000, t.a[1] = nGap;
    CHECK(a[2]->Tell(Do::Flood, t).n == 1);
    usleep(500000);
    CHECK(a[0]->OnServer(Players) == 3);
    EndAndCount(a, 3, nGap ? "a guest sends 1000 times a second" : "a guest sends without a pause");
}

// Trades that are open or just finished when somebody goes, the host rests or the game ends.
enum TradeEnd { kOpenEnd, kOpenRestEnd, kOpenRestLeave, kDoneLeave, kDoneEnd, kDoneKilled, kCancelLeave };
void Trades(std::initializer_list<TradeEnd> aWays) {
    static const char* const aszWays[] = {"open, end", "open, rest, end", "open, rest, two leave, end", "done, both leave", "done, end", "done, one is killed", "called off, one leaves, rest"};
    for (const TradeEnd eWay : aWays) {
        const Phones a = Some(4);
        NEED(Sit(a));
        OneEach(a);
        OpenTrade(a, {kSeed + 1, kSeed + 2});
        const bool bDone = eWay == kDoneLeave || eWay == kDoneEnd || eWay == kDoneKilled;
        if (bDone) {
            CHECK(a[1]->Stash(4, 0) && a[2]->Stash(4, 0));
            CHECK(ComesTo(a[0].get(), *a[1], kSeed + 2, INVPAGE_INVENTORY));
        }
        const auto Left = [&](int n) { CHECK(Soon([&] { return a[0]->OnServer(Players) == n; }, 30000)); };
        if (eWay == kOpenRestEnd || eWay == kOpenRestLeave) {
            a[0]->Tell(Do::Pause);
            CHECK(Soon([&] { return Whole(a, 4, false); }));
        }
        if (eWay == kOpenRestLeave) {
            a[1]->Send({0x69});
            Left(3);
            a[3]->Send({0x69});
            Left(2);
        } else if (eWay == kDoneLeave) {
            a[1]->Send({0x69}), a[2]->Send({0x69});
        } else if (eWay == kDoneKilled) {
            a[2]->Kill();
        } else if (eWay == kCancelLeave) {
            a[1]->Stash(2, 0);
            a[2]->Send({0x69});
            a[0]->Tell(Do::Pause);
            Left(3);
        }
        EndAndCount(a, 4, aszWays[eWay]);
        CHECK(Own({a[1].get()}) == 1 && Own({a[2].get()}) == 1);
        CHECK(Count({a[bDone ? 2 : 1].get()}).aItems.count(kSeed + 1) == 1);
    }
}

// ---- a frame that the host's phone doesn't take ----

void RefusedFrame() {
    const Phones a = Some(3);
    NEED(Sit(a));
    Bring(a[0].get(), a[1].get(), kSeed, kInBag);
    Bring(a[0].get(), a[2].get(), kSeed + 2, kInBag);
    a[0]->OnServer(Ask);
    CHECK(Soon([&] { return Whole(a, 4, false); }));

    // What is new in a stash has still to come after it.
    a[0]->OnServer(Refuse, 1);
    CHECK(a[2]->Stash(StashWire::kCmdMoveItem, uint32_t(a[0]->OnServer(IdOf, kSeed + 2, 0, 0, 0, kNames[2]))));
    CHECK(ComesTo(a[0].get(), *a[2], kSeed + 2, Shared::kPage));
    a[0]->OnServer(Ask);
    CHECK(Soon([&] { return a[0]->OnServer(Refusals) > 0; }));
    a[0]->OnServer(Refuse, 0);
    a[0]->OnServer(Ask);
    CHECK(Soon([&] { const Content t = Count({a[2].get()}); return t.aItems.count(kSeed + 2) && ReadAll(a[2]->StashPath()) != NewStash(3000, 3); }));
    CHECK(Whole(a, 4, true));

    // Who leaves stays until one is taken.
    CHECK(a[0]->OnServer(Hand, 1, 2, kSeed + 1) == 1);
    CHECK(a[0]->OnServer(Hand, 2, 1, kSeed + 3) == 1);
    a[0]->OnServer(Refuse, 1);
    CHECK(a[1]->Say(Do::Leave));
    CHECK(Soon([&] { return a[0]->OnServer(Refusals) > 10; }));
    CHECK(a[0]->OnServer(Players) == 3);
    CHECK(Whole(a, 4, true));
    a[0]->OnServer(Refuse, 0);
    CHECK(Soon([&] { return a[0]->OnServer(Players) == 2; }));
    CHECK(a[1]->Answer().n == int64_t(Wifi::SaveState::Written));
    CHECK(a[0]->End());
    CHECK(Whole(a, 4, true));
    CHECK(Count({a[1].get()}).aItems.count(kSeed + 3) == 1 && Count({a[2].get()}).aItems.count(kSeed + 1) == 1);
}

// ---- two items in one place, as an honest player's stash can have them ----

void Overlap() {
    const Phones a = Some(2);
    for (int nRound = 1; nRound <= 2; nRound++) {
        NEED(Sit(a));
        for (size_t i = 0; i < a.size(); i++) {
            if (nRound == 1)
                Bring(a[0].get(), a[i].get(), kSeed + uint32_t(3 * i), kPageOpen);
            else
                CHECK(a[0]->OnServer(Give, kSeed + 3 * i + 2, 0, 0, 0, kNames[i]) == 1);
            CHECK(a[i]->Stash(StashWire::kCmdOpenTab, StashWire::PackOpenTab({StashWire::kTabShared, 0})));
            const uint32_t nMoved = kSeed + uint32_t(3 * i) + (nRound == 1 ? 1 : 2);
            CHECK(a[i]->Stash(StashWire::kCmdMoveItem, uint32_t(a[0]->OnServer(IdOf, nMoved, 0, 0, 0, kNames[i]))));
            CHECK(ComesTo(a[0].get(), *a[i], nMoved, Shared::kPage));
        }
        CHECK(a[1]->Leave() == Wifi::SaveState::Written);
        CHECK(a[0]->End());
        for (size_t i = 0; i < a.size(); i++) {
            a[i]->Kill();
            StashFile::Stash t;
            NEED(StashFile::Parse(ReadAll(a[i]->StashPath()), "", StashFile::Kind::Softcore, &t) == StashFile::State::Whole);
            NEED(t.aPages[0].size() == size_t(nRound) + 1);
            if (nRound == 1) {
                t.aPages[0][1].nX = t.aPages[0][0].nX, t.aPages[0][1].nY = t.aPages[0][0].nY;
                Bytes aNew;
                CHECK(StashFile::Build(t, "", StashFile::Kind::Softcore, &aNew));
                WriteAll(a[i]->StashPath(), aNew);
            }
        }
    }
    CHECK(Whole(a, 6, true));
}

// ---- a client that doesn't read ----

int64_t Talk(::SGAMEDATA* pGame, const Args& t) {
    std::mt19937 tRandom(7);
    for (D2ClientStrc* p = pGame->pClient; p; p = p->pNext) {
        if (strcmp(Clients::GetCharName(p), t.sz) != 0)
            continue;
        for (int64_t i = 0; i < t.a[0]; i++) {
            D2SCmdSystemMsgStrc tMessage;
            uint8_t* const pBytes = reinterpret_cast<uint8_t*>(&tMessage);
            for (size_t n = 0; n < sizeof tMessage; n++)
                pBytes[n] = uint8_t(tRandom());
            tMessage.nPacketId = 0x5A;
            tMessage.nMessageType = 2;
            tMessage.szName1[15] = tMessage.szName2[15] = 0;
            D2Game::GAME::SCmd::SendSystemMsg(p, &tMessage);
        }
        return 1;
    }
    return 0;
}
void Deaf() {
    const Phones a = Some(3);
    NEED(Sit(a));
    Hands t;
    t.Deal(a, 1, 1);
    const int nBefore = a[0]->Look(true).anSeen[0x5A];
    constexpr int kMessages = 500000 / int(sizeof(D2SCmdSystemMsgStrc));
    CHECK(a[0]->OnServer(Talk, kMessages, 0, 0, 0, kNames[0]) == 1);
    CHECK(a[1]->Look().n == 0 && a[0]->OnServer(Players) == 3);  // nobody waits for it
    int nSeen = 0;
    CHECK(Soon([&] { return (nSeen = a[0]->Look(false).anSeen[0x5A] - nBefore) >= kMessages; }));
    if (nSeen != kMessages)
        fprintf(stderr, "    %d messages of %d\n", nSeen, kMessages);
    a[1]->Freeze();
    const Clock::time_point tStart = Clock::now();
    int nRounds = 0;
    while (nRounds < 40 && a[0]->OnServer(Players) == 3)
        nRounds++, a[0]->OnServer(Talk, kMessages, 0, 0, 0, kNames[1]);
    printf("    the frozen guest was taken out after %d rounds and %d ms, players %d\n", nRounds, int(std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - tStart).count()), int(a[0]->OnServer(Players)));
    CHECK(Soon([&] { return a[0]->OnServer(Players) == 2; }, 30000));
    CHECK(nRounds > 1);  // more than 1 MB has to wait first
    const Wifi::SaveState eLast = a[2]->Leave();
    if (eLast != Wifi::SaveState::Written)
        fprintf(stderr, "    the last save of the one who played on: %d\n", int(eLast));
    CHECK(eLast == Wifi::SaveState::Written);
    FetchAll(a);
    CHECK(a[0]->End());
    CHECK(Whole(a, 3, true));
}

// Longer than the host may be away: the gate ends the game by itself.
void AwayTooLong() {
    const Phones a = Some(2);
    NEED(Sit(a));
    Hands t;
    t.Deal(a, 2, 1);
    a[0]->OnServer(Hand, 1, 0, kSeed + 2);
    a[0]->Tell(Do::Pause);
    CHECK(Soon([&] { return a[1]->Look().bEnded; }, 150000));
    CHECK(a[0]->End());
    CHECK(Whole(a, 4, true));
}

struct Group {
    const char* szName;
    std::function<void()> fn;
};
const Group kGroups[] = {
    {"quit", [] { Out(kQuit); }},
    {"killed", [] { Out(kKilled); }},
    {"frozen", [] { Out(kFrozen); }},
    {"removed", [] { Out(kRemoved); }},
    {"fault", [] { Out(kFault); }},
    {"end", [] { Out(kEnd); }},
    {"host_killed", [] { Out(kHostKilled); }},
    {"home", LeftAtHome},
    {"no_personal", NoPersonal},
    {"stray_page", StrayPage},
    {"refused", Refused},
    {"refused_host", RefusedHost},
    {"eight", Eight},
    {"host_dies", HostDies},
    {"stands", Stands},
    {"again", Again},
    {"cut", Cut},
    {"early", Early},
    {"early_all", EarlyAll},
    {"full", Full},
    {"full_open", FullOpen},
    {"too_large", TooLarge},
    {"leave_dies", LeaveThenDies},
    {"stands_end", StandsThenEnds},
    {"flooded", [] { Flooded(0); }},
    {"flooded_2", [] { Flooded(1000); }},
    {"refused_frame", RefusedFrame},
    {"trades", [] { Trades({kOpenEnd, kOpenRestEnd, kOpenRestLeave, kCancelLeave}); }},
    {"trades_2", [] { Trades({kDoneLeave, kDoneEnd, kDoneKilled}); }},
    {"overlap", Overlap},
    {"states", [] { States::Run("", 0, 6); }},
    {"states_2", [] { States::Run("", 1, 6); }},
    {"states_3", [] { States::Run("", 2, 6); }},
    {"states_4", [] { States::Run("", 3, 6); }},
    {"states_5", [] { States::Run("", 4, 6); }},
    {"states_6", [] { States::Run("", 5, 6); }},
    {"states_hardcore", [] { States::Run("hardcore", 0, 1); }},
    {"states_classic", [] { States::Run("classic", 0, 1); }},
    {"every_item", States::EveryItemOnce},
    {"deaf", Deaf},
    {"away", AwayTooLong},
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
