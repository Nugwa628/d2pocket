// The shared stash in a running game (SharedStash.h): the real server, its own packets and a real stash in town. Needs the game's tables.
#if !defined(_WIN32) && D2_BACKEND_POSIX

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <array>
#pragma push_macro("rename")
#undef rename
#include <filesystem>
#pragma pop_macro("rename")
#include <map>
#include <new>
#include <random>
#include <string>
#include <vector>

#include "Source/D2Client/D2ClientStrc.h"
#include "Source/D2Client/Game/Game/SGAMEDATA.h"
#include "Source/D2Common/D2Common.h"
#include "Source/D2Common/D2UnitStrc.h"
#include "Source/D2Common/DataTbls/DataTbls.h"
#include "Source/D2Common/DataTbls/ItemTbls.h"
#include "Source/D2Common/Inventory/Inventory.h"
#include "Source/D2Common/Items/Items.h"
#include "Source/D2Common/Seed.h"
#include "Source/D2Common/Units/Units.h"
#include "Source/D2Game/Game/Clients.h"
#include "Source/D2Game/Game/Server.h"
#include "Source/D2Game/Items/ItemMode.h"
#include "Source/D2Game/Items/Items/Drop.h"
#include "Source/D2Game/Player/PlayerMsg.h"
#include "Source/D2Game/Player/SharedStash.h"
#include "Source/D2Game/Unit/SUnit.h"
#include "Source/D2Headers/D2UnitAccess.h"
#include "Source/D2Hell/D2Hell.h"
#include "Source/D2Lang/D2Lang.h"
#include "Source/D2Net/Src/Server.h"
#include "Source/Fog/Fog.h"
#include "Source/Fog/Memory.h"
#include "Source/Fog/Src/LogManager.h"
#include "Source/Storm/H/stpl.h"
#include "Source/StormMac/Win32Posix/ItemTables.h"
#include "Source/StormMac/Win32Posix/ItemTablesArchive.h"
#include "Source/globals/globals.h"

namespace D2Win::Src::D2WinArchive {
D2FogArchiveStrc* MPQ_d2data = nullptr;
D2FogArchiveStrc* MPQ_patch_d2 = nullptr;
D2FogArchiveStrc* MPQ_d2exp = nullptr;
}  // namespace D2Win::Src::D2WinArchive

namespace Game::Main {
void* OperatorNewShim(uint32_t nSize) { return ::operator new(nSize); }
}  // namespace Game::Main

namespace {

namespace Inv = D2Common::INVENTORY::Inventory;
namespace It = D2Common::ITEMS::Items;
namespace Clients = D2Game::GAME::Clients;
namespace Server = D2Game::GAME::Server;
namespace Shared = D2Game::PLAYER::SharedStash;
using StashFile::Item;
using StashFile::Stash;

int g_nFailures = 0;

void Check(bool bOk, const char* szWhat, int nLine) {
    if (!bOk && ++g_nFailures <= 40) {
        fprintf(stderr, "FAIL line %d: %s\n", nLine, szWhat);
    }
}
#define CHECK(x) Check((x), #x, __LINE__)

::SGAMEDATA* g_pGame;
std::string g_sSave;

struct Player {
    uint32_t nId = 0;
    D2ClientStrc* pClient = nullptr;
    D2UnitStrc* pUnit = nullptr;
};

// ---- the game ----

bool MakeGame(const char* szData) {
    setenv("D2_MPQ_DIR", szData, 1);
    D2Win::Src::D2WinArchive::MPQ_d2data = D2Hell::ArchiveLoadMPQ((char*)"d2data.mpq", 0, nullptr, 1000);
    D2Win::Src::D2WinArchive::MPQ_d2exp = D2Hell::ArchiveLoadMPQ((char*)"d2exp.mpq", 0, nullptr, 3000);
    D2Win::Src::D2WinArchive::MPQ_patch_d2 = D2Hell::ArchiveLoadMPQ((char*)"patch_d2.mpq", 0, nullptr, 5000);
    if (!D2Win::Src::D2WinArchive::MPQ_d2data || !D2Win::Src::D2WinArchive::MPQ_d2exp) {
        return false;
    }
    Fog::Memory::InitMemoryManagers(nullptr);
    Fog::Memory::SetPoolIdForMemoryManager(nullptr, 1);
    D2Common::DATATBLS::DataTbls::SgtDataTableSetupIfUseTxt(1);
    if (!D2Lang::StrTable::strtable::TablesLoadStrings(nullptr, nullptr, Fog::D2CheckExpansionGame())) {
        return false;
    }
    D2Common::DATATBLS::DataTbls::InitTxtFiles(nullptr, 0, 1);
    static TSExportTableSync<::SGAMEDATA, HSGAMEDATA__*, HSGAMEDATALOCK__*, CCritSect, 0> s_tGames;
    static int s_nInitState = 1;
    D2Net::Game::Server::gpfnSendPacketHook = [](uint8_t, int32_t, const char*, uint32_t nSize) { return (int32_t)nSize; };
    D2Net::Game::Server::QServerCreateAndInit(CONNECTIONTYPE_SINGLEPLAYER, GAMETYPE_SINGLEPLAYER);
    Server::QServerSetGlobalInstance(&s_tGames, &s_nInitState);
    Server::QServerInitServerState();
    char szName[] = "stash", szNone[] = "";
    uint16_t nToken = 0;
    if (!Server::CreateBattleNetGame(szName, szNone, szNone, (eD2ArenaFlags)(ARENAFLAG_Expansion | 4), 0, 0, 0, &nToken)) {
        return false;
    }
    g_pGame = Server::QServerFindAndLockGame(Server::QServerFindGameTokenByName(szName));
    if (g_pGame) {
        D2Common::Seed::InitSeedParam666(&g_pGame->pInitSeed, 12345);
    }
    return g_pGame != nullptr;
}

bool Join(uint32_t nId, const char* szCharacter, Player* pt) {
    char szName[16], szAccount[] = "";
    snprintf(szName, sizeof(szName), "%s", szCharacter);
    pt->nId = nId;
    pt->pClient = Clients::CreateClient(g_pGame, nId, 0, szName, szAccount, 0, 0, 0, 0);
    if (!pt->pClient) {
        return false;
    }
    Clients::SetFileFlags(pt->pClient, 0x20);
    Clients::SetAct(pt->pClient, 0);
    if (Clients::LoadCharacterAndSendGameData(pt->pClient, g_pGame, 0, nullptr, 0, 0) != 0) {
        return false;
    }
    Server::LoadActAndSetState2(g_pGame, pt->pClient);
    pt->pUnit = Clients::ClientGetControlUnit(pt->pClient, 1);
    if (!pt->pUnit) {
        return false;
    }
    Clients::PlacePlayerInRoom(pt->pClient, pt->pUnit, g_pGame, nullptr, 0, 0);
    Clients::SetConnectionState(pt->pClient, 3);
    Clients::UpdateSingleClient(g_pGame, pt->pClient);
    Clients::SetConnectionState(pt->pClient, 4);
    return true;
}

// The town's own stash comes with a room that nobody is in yet; this one stands beside the player.
D2UnitStrc* StashInTown(const Player& t) {
    D2RoomStrc* pRoom = D2Common::Units::UnitGetRoom(t.pUnit);
    const int nX = (int)D2Common::Units::GetXPosFromDynamicPathUnit(t.pUnit), nY = (int)D2Common::Units::GetYPosFromDynamicPathUnit(t.pUnit);
    return D2Game::UNIT::SUnit::CreateUnit(UNIT_OBJECT, 0x10b, nX, nY, g_pGame, pRoom, 1, 0, 0);
}

// ---- items ----

D2UnitStrc* NewItem(const char* szCode) {
    uint32_t nCode;
    memcpy(&nCode, szCode, 4);
    D2ItemGenContextStrc t = {};
    t.pGame = g_pGame;
    t.nItemClassid = D2Common::DATATBLS::ItemTbls::ItemsConvertItemCodeToItemClassId(nCode);
    t.wItemFormat = g_pGame->wItemFormat;
    t.dwMode = eD2ItemAnimMode_ns::Cursor;
    t.usually_one = 1;
    t.nItemLevel = 1;
    t.eQuality = QUALITY_NORMAL;
    D2UnitStrc* p = D2Game::ITEMS::Items::Drop::CreateItemInstance(g_pGame, &t, 0);
    It::EditItemDataItemFlag(p, ITEMFLAG_NEW, 0);
    It::EditItemDataItemFlag(p, ITEMFLAG_IDENTIFIED, 1);
    return p;
}

D2UnitStrc* InBag(const Player& t, const char* szCode) {
    D2UnitStrc* p = NewItem(szCode);
    const int32_t nRecord = D2Common::Units::GetInventoryRecordId(t.pUnit, INVPAGE_INVENTORY, g_pGame->bExpansion);
    if (!Inv::AutoPlaceItemInGrid(t.pUnit->pInventory, p, nRecord, 0, INVPAGE_INVENTORY, (char*)__FILE__, __LINE__) ||
        !Inv::PutItemInInventory(t.pUnit->pInventory, p, 1)) {
        fprintf(stderr, "no room in the bag for %s\n", szCode);
        exit(2);
    }
    It::SetItemDataPage(p, INVPAGE_INVENTORY);
    D2Common::Units::ChangeAnimMode(p, eD2ItemAnimMode_ns::Container);
    return p;
}

Item Saved(const char* szCode, int nX, int nY) {
    D2UnitStrc* p = NewItem(szCode);
    Item t;
    char nWidth, nHeight;
    It::GetItemsTxtWidthAndHeight(p, &nWidth, &nHeight, __FILE__, __LINE__);
    memcpy(t.tCode.data(), szCode, 4);
    t.nWidth = (uint8_t)nWidth, t.nHeight = (uint8_t)nHeight, t.nX = (uint8_t)nX, t.nY = (uint8_t)nY;
    t.aBytes.resize(1000);
    t.aBytes.resize((size_t)It::SerializeItem(p, t.aBytes.data(), t.aBytes.size(), (D2StatListExStrc*)1, 1, 0));
    D2Game::UNIT::SUnit::FreeServerUnit(g_pGame, p);
    return t;
}

std::vector<D2UnitStrc*> On(const Player& t, int nPage) {
    std::vector<D2UnitStrc*> a;
    for (D2UnitStrc* p = Inv::GetFirstItem(t.pUnit->pInventory); p; p = Inv::GetNextItem(p)) {
        if (UnitGetMode(p) == eD2ItemAnimMode_ns::Container && (int)It::GetContainingInventoryPage(p) == nPage) {
            a.push_back(p);
        }
    }
    return a;
}
D2UnitStrc* Hand(const Player& t) { return Inv::INVENTORYGetHandItem(t.pUnit->pInventory); }
int XOf(D2UnitStrc* p) { return (int)D2Common::Units::GetXPosFromDynamicPathUnit(p); }
int YOf(D2UnitStrc* p) { return (int)D2Common::Units::GetYPosFromDynamicPathUnit(p); }
D2UnitStrc* At(const Player& t, int nX, int nY) {
    for (D2UnitStrc* p : On(t, Shared::kPage)) {
        if (XOf(p) == nX && YOf(p) == nY) {
            return p;
        }
    }
    return nullptr;
}
// The rows are not in the order of the types.
int AllItems() {
    int n = 0;
    for (auto& tRow : g_pGame->pUnitList) {
        for (D2UnitStrc* p : tRow) {
            for (; p; p = p->pListNext) {
                n += UnitGetType(p) == UNIT_ITEM;
            }
        }
    }
    return n;
}

// ---- packets ----

int Send(const Player& t, uint8_t nId, std::vector<uint32_t> anWords) {
    std::vector<uint8_t> a(1 + 4 * anWords.size());
    a[0] = nId;
    memcpy(a.data() + 1, anWords.data(), 4 * anWords.size());
    return D2Game::PLAYER::PlayerMsg::HandleIncomingPacketAfterClientCheck(g_pGame, t.pUnit, (char*)a.data(), (uint32_t)a.size());
}
int Put(const Player& t, D2UnitStrc* p, int nX, int nY) { return Send(t, 0x18, {UnitGetId(p), (uint32_t)nX, (uint32_t)nY, (uint32_t)Shared::kPage}); }
int PickUp(const Player& t, D2UnitStrc* p) { return Send(t, 0x19, {UnitGetId(p)}); }
int Swap(const Player& t, D2UnitStrc* pThere, int nX, int nY) { return Send(t, 0x1F, {UnitGetId(Hand(t)), UnitGetId(pThere), (uint32_t)nX, (uint32_t)nY}); }
int Command(const Player& t, StashWire::Command eCommand, uint32_t nBits) {
    const uint16_t aWords[3] = {eCommand, StashWire::HighHalf(nBits), StashWire::LowHalf(nBits)};
    char a[7] = {0x4F};
    memcpy(a + 1, aWords, 6);
    return D2Game::PLAYER::PlayerMsg::HandleIncomingPacketAfterClientCheck(g_pGame, t.pUnit, a, sizeof(a));
}
int Open(const Player& t, int nPage) { return Command(t, StashWire::kCmdOpenTab, StashWire::PackOpenTab({StashWire::kTabShared, (uint8_t)nPage})); }
int Personal(const Player& t) { return Command(t, StashWire::kCmdOpenTab, StashWire::PackOpenTab({StashWire::kTabPersonal, 0})); }

// The texts the player was told since the last call.
std::vector<uint32_t> Told(const Player& t) {
    std::vector<uint32_t> a;
    for (D2PacketListStrc* p = t.pClient->pPacketList; p; p = p->pNext) {
        for (size_t i = 0; i + StashWire::kPacketSize <= p->nSize; i++) {
            StashWire::Packet tPacket;
            if (p->pBytes[i] == StashWire::kPacketId && StashWire::Decode((const uint8_t*)p->pBytes + i, &tPacket) && tPacket.eKind == StashWire::kMessage) {
                a.push_back(tPacket.nText);
            }
        }
    }
    t.pClient->pPacketList = t.pClient->pDispatchList = nullptr;
    return a;
}
bool WasTold(const Player& t, uint32_t nText) {
    const auto a = Told(t);
    return std::find(a.begin(), a.end(), nText) != a.end();
}

// ---- stashes ----

StashFile::Bytes File(const Stash& t) {
    StashFile::Bytes a;
    CHECK(StashFile::Build(t, "", StashFile::Kind::Softcore, &a));
    return a;
}
void Give(const Player& t, const Stash& tStash, Shared::Whose eWhose = Shared::Whose::ThisPhone) {
    CHECK(Shared::Begin(g_pGame, t.pUnit, StashFile::State::Whole, File(tStash), {}, StashWire::kTextNone, eWhose));
}
Stash Fresh() {
    Stash t;
    t.nTables = Shared::TablesNow();
    return t;
}
Shared::Pair Pair(const Player& t) {
    Shared::Pair tPair;
    StashWire::Text eText;
    CHECK(Shared::TakePair(g_pGame, t.pUnit, &tPair, &eText));
    StashFile::Seal(&tPair.aStash);
    return tPair;
}
Stash Now(const Player& t) {
    Shared::NoteChanged(t.pUnit);
    const Shared::Pair tPair = Pair(t);
    Stash tStash;
    CHECK(tPair.bStash && StashFile::Parse(tPair.aStash, "", tPair.eKind, &tStash) == StashFile::State::Whole);
    return tStash;
}
bool Touch(const Item& a, const Item& b) {
    return a.nX < b.nX + b.nWidth && b.nX < a.nX + a.nWidth && a.nY < b.nY + b.nHeight && b.nY < a.nY + a.nHeight;
}
int Overlaps(const std::vector<Item>& a) {
    int n = 0;
    for (size_t i = 0; i < a.size(); i++) {
        for (size_t k = 0; k < i; k++) {
            n += Touch(a[i], a[k]);
        }
    }
    return n;
}
// Everything the player has goes, without a trace.
void Clear(const Player& t) {
    Shared::Empty(g_pGame, t.pUnit);
    if (D2UnitStrc* p = Hand(t)) {
        D2Game::ITEMS::ItemMode::RemoveItemFromCurrentLocation(g_pGame, t.pUnit, p);
    }
    for (int nPage : {(int)INVPAGE_INVENTORY, (int)INVPAGE_STASH}) {
        for (D2UnitStrc* p : On(t, nPage)) {
            D2Game::ITEMS::ItemMode::DeleteItemFromInventory(g_pGame, t.pUnit, p, 0);
        }
    }
    (void)Told(t);
}

// ---- the tests ----

// As it always was, where every item can be shown.
void TestPlain(const Player& t) {
    Clear(t);
    Stash tStash = Fresh();
    tStash.aPages[0] = {Saved("cap ", 0, 0)};
    Give(t, tStash);
    CHECK(Open(t, 0) == SERVERSTATUS_OK && On(t, Shared::kPage).size() == 1 && !WasTold(t, StashWire::kTextNotShown));
    D2UnitStrc* pScroll = InBag(t, "tsc ");
    D2UnitStrc* pAxe = InBag(t, "hax ");
    CHECK(PickUp(t, pAxe) == SERVERSTATUS_OK && Hand(t) == pAxe);
    CHECK(Put(t, pAxe, 1, 1) != SERVERSTATUS_OK && Hand(t) == pAxe);  // the cap lies there
    CHECK(Put(t, pAxe, 2, 0) == SERVERSTATUS_OK && At(t, 2, 0) == pAxe);
    CHECK(PickUp(t, pScroll) == SERVERSTATUS_OK && Swap(t, pAxe, 2, 1) == SERVERSTATUS_OK && At(t, 2, 1) == pScroll && Hand(t) == pAxe);
    CHECK(Put(t, pAxe, 9, 7) == SERVERSTATUS_OK && !Hand(t));
    D2UnitStrc* pCap = InBag(t, "cap ");
    CHECK(Command(t, StashWire::kCmdMoveItem, UnitGetId(pCap)) == SERVERSTATUS_OK && On(t, Shared::kPage).size() == 4);
    CHECK(Command(t, StashWire::kCmdMoveItem, UnitGetId(pCap)) == SERVERSTATUS_OK && On(t, INVPAGE_INVENTORY).size() == 1);
    D2UnitStrc* pCube = InBag(t, "box ");
    CHECK(Command(t, StashWire::kCmdMoveItem, UnitGetId(pCube)) == SERVERSTATUS_OK && WasTold(t, StashWire::kTextCube));
    CHECK(Personal(t) == SERVERSTATUS_OK && On(t, Shared::kPage).empty());
    CHECK(Now(t).aPages[0].size() == 3 && Overlaps(Now(t).aPages[0]) == 0);
}

// Two caps lie on each other, as an earlier version could leave them: the second is not shown.
Stash Hiding() {
    Stash t = Fresh();
    t.aPages[0] = {Saved("cap ", 0, 0), Saved("cap ", 1, 1), Saved("tsc ", 3, 1)};
    return t;
}

void TestHidden(const Player& t) {
    Clear(t);
    Give(t, Hiding());
    CHECK(Open(t, 0) == SERVERSTATUS_OK && On(t, Shared::kPage).size() == 2 && WasTold(t, StashWire::kTextNotShown));
    D2UnitStrc* pCap = At(t, 0, 0);
    D2UnitStrc* pScroll = At(t, 3, 1);
    CHECK(PickUp(t, pCap) == SERVERSTATUS_OK && Hand(t) == pCap);  // its squares look empty now
    for (const auto& [x, y] : std::vector<std::pair<int, int>>{{0, 0}, {1, 1}, {2, 2}, {0, 1}, {1, 0}, {2, 0}, {0, 2}}) {
        CHECK(Put(t, pCap, x, y) != SERVERSTATUS_OK && Hand(t) == pCap && WasTold(t, StashWire::kTextNotShown));
        if (!Hand(t)) {
            return;
        }
    }
    CHECK(Swap(t, pScroll, 2, 1) != SERVERSTATUS_OK && Hand(t) == pCap && At(t, 3, 1) == pScroll && WasTold(t, StashWire::kTextNotShown));
    CHECK(Swap(t, pScroll, 3, 1) == SERVERSTATUS_OK && Hand(t) == pScroll && At(t, 3, 1) == pCap);
    CHECK(Put(t, pScroll, 0, 0) == SERVERSTATUS_OK && At(t, 0, 0) == pScroll);  // beside it
    const Stash tNow = Now(t);
    CHECK(tNow.aPages[0].size() == 3 && Overlaps(tNow.aPages[0]) == 0);

    // The page opened again: all three can be shown now.
    CHECK(Personal(t) == SERVERSTATUS_OK && Open(t, 0) == SERVERSTATUS_OK && On(t, Shared::kPage).size() == 3 && !WasTold(t, StashWire::kTextNotShown));
    CHECK(At(t, 1, 1) != nullptr);
}

// The squares beside a hidden item stay free, on all four sides.
void TestBesideHidden(const Player& t) {
    Clear(t);
    Stash tStash = Fresh();
    tStash.aPages[0] = {Saved("cap ", 3, 3), Saved("cap ", 4, 4)};
    Give(t, tStash);
    CHECK(Open(t, 0) == SERVERSTATUS_OK);
    D2UnitStrc* pCap = At(t, 3, 3);
    for (int nY = 1; nY <= 7; nY++) {
        for (int nX = 1; nX <= 7; nX++) {
            const bool bFree = abs(nX - 4) >= 2 || abs(nY - 4) >= 2;
            CHECK((Hand(t) || PickUp(t, pCap) == SERVERSTATUS_OK) && (Put(t, pCap, nX, nY) == SERVERSTATUS_OK) == bFree);
            CHECK((At(t, nX, nY) == pCap) == bFree);
        }
    }
    CHECK(Now(t).nTables == Shared::TablesNow());
}

void TestMoveBesideHidden(const Player& t) {
    Clear(t);
    Give(t, Hiding());
    CHECK(Open(t, 0) == SERVERSTATUS_OK);
    CHECK(Command(t, StashWire::kCmdMoveItem, UnitGetId(At(t, 0, 0))) == SERVERSTATUS_OK);  // the first cap to the bag
    size_t nPut = 2;                                                                      // the scroll and the hidden cap
    for (; nPut < 60; nPut++) {
        D2UnitStrc* p = InBag(t, nPut % 2 ? "cap " : "hax ");
        (void)Told(t);
        CHECK(Command(t, StashWire::kCmdMoveItem, UnitGetId(p)) == SERVERSTATUS_OK);
        const auto aOnPage = On(t, Shared::kPage);
        if (std::find(aOnPage.begin(), aOnPage.end(), p) == aOnPage.end()) {
            CHECK(WasTold(t, StashWire::kTextPageFull) && !Hand(t));
            break;
        }
    }
    const Stash tNow = Now(t);
    CHECK(nPut > 20 && nPut < 60 && tNow.aPages[0].size() == nPut && Overlaps(tNow.aPages[0]) == 0);

    // A full page still says first what can never go there.
    for (D2UnitStrc* p : On(t, INVPAGE_INVENTORY)) {
        D2Game::ITEMS::ItemMode::DeleteItemFromInventory(g_pGame, t.pUnit, p, 0);
    }
    D2UnitStrc* pCube = InBag(t, "box ");
    CHECK(Command(t, StashWire::kCmdMoveItem, UnitGetId(pCube)) == SERVERSTATUS_OK && WasTold(t, StashWire::kTextCube));
}

// Anything an honest or a hostile player sends: no item is lost or doubled, and none comes to lie on another one.
void TestRandom(const Player& t) {
    std::mt19937 tRandom(20261225);
    const auto Below = [&](size_t n) { return (int)(tRandom() % n); };
    int nMoved = 0;
    for (int nRound = 0; nRound < 60; nRound++) {
        Clear(t);
        Stash tStash = Fresh();
        for (int i = 0; i < 14; i++) {
            Item tItem = Saved(i % 3 ? "cap " : "hax ", Below(9), Below(8));
            if (std::none_of(tStash.aPages[0].begin(), tStash.aPages[0].end(), [&](const Item& e) { return e.nX == tItem.nX && e.nY == tItem.nY; })) {
                tStash.aPages[0].push_back(tItem);
            }
        }
        std::map<std::array<int, 4>, bool> tBefore;
        for (const Item& e : tStash.aPages[0]) {
            tBefore[{e.nX, e.nY, e.nWidth, e.nHeight}] = true;
        }
        Give(t, tStash);
        CHECK(Open(t, 0) == SERVERSTATUS_OK);
        InBag(t, "cap "), InBag(t, "hax "), InBag(t, "tsc ");
        const size_t nAll = tStash.aPages[0].size() + 3;
        for (int n = 0; n < 60; n++) {
            auto aAll = On(t, Shared::kPage);
            for (D2UnitStrc* p : On(t, INVPAGE_INVENTORY)) {
                aAll.push_back(p);
            }
            D2UnitStrc* pAny = aAll.empty() ? nullptr : aAll[(size_t)Below(aAll.size())];
            const int nX = Below(10), nY = Below(10);
            if (Hand(t)) {  // a swap in the bag with a false place loses an item in the original too
                nMoved += (Below(2) || !pAny || (int)It::GetContainingInventoryPage(pAny) != Shared::kPage ? Put(t, Hand(t), nX, nY) : Swap(t, pAny, nX, nY)) == SERVERSTATUS_OK;
            } else if (pAny) {
                nMoved += (Below(3) ? PickUp(t, pAny) : Command(t, StashWire::kCmdMoveItem, UnitGetId(pAny))) == SERVERSTATUS_OK;
            }
            if (Below(12) == 0) {
                CHECK(Personal(t) == SERVERSTATUS_OK && Open(t, 0) == SERVERSTATUS_OK);
            }
            (void)Told(t);
        }
        const auto aNow = Now(t).aPages[0];
        CHECK(aNow.size() + On(t, INVPAGE_INVENTORY).size() + (Hand(t) != nullptr) == nAll);
        for (size_t i = 0; i < aNow.size(); i++) {
            for (size_t k = 0; k < i; k++) {
                const auto IsOld = [&](const Item& e) { return tBefore.count({e.nX, e.nY, e.nWidth, e.nHeight}) != 0; };
                CHECK(!Touch(aNow[i], aNow[k]) || (IsOld(aNow[i]) && IsOld(aNow[k])));
            }
        }
    }
    CHECK(nMoved > 600);
}

void TestTwoPlayers(const Player& a, const Player& b) {
    Clear(a);
    Clear(b);
    const int nBefore = AllItems();
    Stash tA = Fresh(), tB = Fresh();
    tA.aPages[0] = {Saved("cap ", 0, 0)};
    tA.nGold = 700;
    tA.aStacks = {{{'r', '0', '1', ' '}, 5}};
    tB.aPages[0] = {Saved("hax ", 4, 4), Saved("tsc ", 0, 0)};
    tB.nGold = 30;
    Give(a, tA);
    Give(b, tB, Shared::Whose::Guest);
    CHECK(Open(a, 0) == SERVERSTATUS_OK && Open(b, 0) == SERVERSTATUS_OK);  // both at once
    CHECK(On(a, Shared::kPage).size() == 1 && On(b, Shared::kPage).size() == 2 && AllItems() == nBefore + 3);

    // Commands with the other one's items.
    CHECK(Command(b, StashWire::kCmdMoveItem, UnitGetId(At(a, 0, 0))) != SERVERSTATUS_OK && PickUp(b, At(a, 0, 0)) != SERVERSTATUS_OK);
    CHECK(Command(a, StashWire::kCmdMoveItem, UnitGetId(At(b, 4, 4))) != SERVERSTATUS_OK && PickUp(a, At(b, 4, 4)) != SERVERSTATUS_OK);
    CHECK(On(a, Shared::kPage).size() == 1 && On(b, Shared::kPage).size() == 2 && !Hand(a) && !Hand(b));

    // Each one's own.
    const int nRune = D2Common::DATATBLS::ItemTbls::ItemsConvertItemCodeToItemClassId('r' | '0' << 8 | '1' << 16 | ' ' << 24);
    const uint32_t nTake = StashWire::PackTake({(uint16_t)nRune, 1, StashWire::kToBag});
    CHECK(Command(b, StashWire::kCmdTakeStack, nTake) == SERVERSTATUS_OK && On(b, INVPAGE_INVENTORY).empty());  // b has no rune
    CHECK(Command(b, StashWire::kCmdGoldOut, 700) != SERVERSTATUS_OK && Command(b, StashWire::kCmdGoldOut, 20) == SERVERSTATUS_OK);
    CHECK(Command(b, StashWire::kCmdMoveItem, UnitGetId(At(b, 4, 4))) == SERVERSTATUS_OK);
    CHECK(!Pair(a).bStash && Pair(b).bStash);  // a's has not changed
    CHECK(Command(a, StashWire::kCmdTakeStack, nTake) == SERVERSTATUS_OK && On(a, INVPAGE_INVENTORY).size() == 1);
    const Stash tNowA = Now(a), tNowB = Now(b);
    CHECK(tNowA.nGold == 700 && tNowA.aStacks.size() == 1 && tNowA.aStacks[0].nCount == 4 && tNowA.aPages[0].size() == 1);
    CHECK(tNowB.nGold == 10 && tNowB.aStacks.empty() && tNowB.aPages[0].size() == 1 && tNowB.aPages[0][0].tCode == Saved("tsc ", 0, 0).tCode);

    // One goes; the other plays on.
    Shared::Empty(g_pGame, b.pUnit);
    CHECK(On(b, Shared::kPage).empty() && On(a, Shared::kPage).size() == 1 && Open(b, 0) != SERVERSTATUS_OK && Open(a, 1) == SERVERSTATUS_OK && Open(a, 0) == SERVERSTATUS_OK);
    CHECK(On(a, Shared::kPage).size() == 1);
    Clear(a);
    Clear(b);
    CHECK(AllItems() == nBefore);
}

std::map<std::string, uintmax_t> Files() {
    std::map<std::string, uintmax_t> t;
    for (const auto& e : std::filesystem::directory_iterator(g_sSave)) {
        t[e.path().filename().string()] = e.is_regular_file() ? e.file_size() : 0;
    }
    return t;
}

void TestWhoGoes(const Player& t) {
    Clear(t);
    const int nBefore = AllItems();
    Stash tStash = Hiding();
    tStash.aPages[3] = {Saved("tsc ", 5, 5)};
    Give(t, tStash, Shared::Whose::Guest);
    CHECK(Open(t, 0) == SERVERSTATUS_OK && PickUp(t, At(t, 3, 1)) == SERVERSTATUS_OK);
    const auto tFiles = Files();
    const Shared::Pair tLast = Pair(t);
    (void)Told(t);
    Shared::Empty(g_pGame, t.pUnit);
    Stash tKept;
    CHECK(tLast.bStash && StashFile::Parse(tLast.aStash, "", tLast.eKind, &tKept) == StashFile::State::Whole);
    CHECK(tKept.aPages[0].size() == 2 && tKept.aPages[3].size() == 1);
    CHECK(On(t, Shared::kPage).empty() && AllItems() == nBefore + 1 && Hand(t));  // what he holds stays with him
    CHECK(!Pair(t).bStash && !Shared::HasChanged(t.pUnit) && !Shared::StashOf(t.pUnit));
    CHECK(Shared::Leave(g_pGame, t.pUnit) && Files() == tFiles);
    Shared::Empty(g_pGame, t.pUnit);  // twice does nothing
    CHECK(AllItems() == nBefore + 1);
}

void TestGuestIsNeverSaved(const Player& t) {
    Clear(t);
    const auto tFiles = Files();
    Give(t, Hiding(), Shared::Whose::Guest);
    CHECK(Open(t, 0) == SERVERSTATUS_OK && PickUp(t, At(t, 3, 1)) == SERVERSTATUS_OK && Shared::HasChanged(t.pUnit));
    CHECK(!Shared::Save(g_pGame, t.pUnit).bSafe && Shared::Leave(g_pGame, t.pUnit) && Files() == tFiles && Shared::HasChanged(t.pUnit));
    CHECK(Pair(t).bStash);
    Shared::NoteTaken(t.pUnit);
    CHECK(!Shared::HasChanged(t.pUnit) && !Pair(t).bStash);

    // This phone's own is, by the same calls.
    Clear(t);
    Give(t, Hiding());
    CHECK(Open(t, 0) == SERVERSTATUS_OK && PickUp(t, At(t, 3, 1)) == SERVERSTATUS_OK && Shared::Leave(g_pGame, t.pUnit));
    CHECK(!Shared::HasChanged(t.pUnit) && Files().count("SharedStash-Softcore.d2pstash") == 1);
}

// What the step takes is that moment's, whatever happens before the saving thread gets to it.
void TestOneMoment(const Player& t) {
    for (const bool bChangedPage : {false, true}) {
        Clear(t);
        Give(t, Hiding());
        CHECK(Open(t, 0) == SERVERSTATUS_OK);
        if (bChangedPage) {
            CHECK(PickUp(t, At(t, 3, 1)) == SERVERSTATUS_OK);
        }
        Shared::NoteChanged(t.pUnit);
        const Stash tThen = Now(t);
        Shared::Pair tPair;
        StashWire::Text eText;
        CHECK(Shared::TakePair(g_pGame, t.pUnit, &tPair, &eText) && tPair.bStash);
        Stash tLater;
        CHECK(StashFile::Parse(tPair.aStash, "", tPair.eKind, &tLater) == StashFile::State::Damaged);  // nobody can take it for a finished one
        if (bChangedPage) {
            CHECK(Personal(t) == SERVERSTATUS_OK);
        } else {
            CHECK(PickUp(t, At(t, 3, 1)) == SERVERSTATUS_OK);
        }
        D2Common::Stats::StatsEx::SetUnitStat(t.pUnit, UNITSTAT_gold, 500, 0);
        CHECK(Command(t, StashWire::kCmdGoldIn, 7) == SERVERSTATUS_OK);
        StashFile::Seal(&tPair.aStash);
        CHECK(StashFile::Parse(tPair.aStash, "", tPair.eKind, &tLater) == StashFile::State::Whole);
        StashFile::Bytes aThen, aLater, aNow;
        CHECK(StashFile::Build(tThen, "", tPair.eKind, &aThen) && StashFile::Build(tLater, "", tPair.eKind, &aLater) && StashFile::Build(Now(t), "", tPair.eKind, &aNow));
        CHECK(aThen == aLater && aThen == tPair.aStash && aThen != aNow);
    }
}

void TestSwitch(const Player& a, const Player& b) {
    Clear(a);
    Clear(b);
    CHECK(StashFile::SetOn("", false));
    Give(a, Hiding());
    Give(b, Hiding(), Shared::Whose::Guest);
    CHECK(Open(a, 0) != SERVERSTATUS_OK && On(a, Shared::kPage).empty());
    CHECK(Open(b, 0) == SERVERSTATUS_OK && On(b, Shared::kPage).size() == 2);  // the guest chose on the other phone
    CHECK(StashFile::SetOn("", true));
    CHECK(Open(a, 0) == SERVERSTATUS_OK && On(a, Shared::kPage).size() == 2);

    // Left at home.
    Clear(b);
    CHECK(Shared::Begin(g_pGame, b.pUnit, StashFile::State::Missing, {}, {}, StashWire::kTextLeftAtHome, Shared::Whose::Guest));
    CHECK(Personal(b) == SERVERSTATUS_OK && Open(b, 0) == SERVERSTATUS_OK && On(b, Shared::kPage).empty() && !Shared::StashOf(b.pUnit));
    CHECK(Command(b, StashWire::kCmdStoreAll, 0) != SERVERSTATUS_OK && Command(b, StashWire::kCmdGoldIn, 1) != SERVERSTATUS_OK && !Pair(b).bStash);
}

}  // namespace

int main() {
    const char* szData = getenv("RD_TEST_DATA_DIR");
    if (!szData || !*szData) {
        printf("SKIP: RD_TEST_DATA_DIR is not set\n");
        return 0;
    }
    char szTmp[] = "/tmp/d2stashXXXXXX";
    if (!mkdtemp(szTmp)) {
        return 2;
    }
    const std::string sTmp = szTmp;
    setenv("D2_INSTALL_DIR", (sTmp + "/install").c_str(), 1);
    g_sSave = sTmp + "/install/Save";
    std::filesystem::create_directories(g_sSave);
    Player a, b;
    if (!MakeGame(szData) || !Join(100, "Aldric", &a) || !Join(101, "Bram", &b)) {
        fprintf(stderr, "FAIL: no game\n");
        std::filesystem::remove_all(sTmp);
        return 1;
    }
    {  // the saving part of a Wi-Fi game works the number out by itself, also in the menus
        std::string sWhy;
        const auto pTables = Win32Posix::Check::ItemTables::Load(Win32Posix::Check::ReadArchiveFile, &sWhy);
        CHECK(pTables && pTables->StashSum() == Shared::TablesNow());
    }
    D2UnitStrc* pStash = StashInTown(a);
    CHECK(pStash != nullptr);
    if (pStash) {
        for (const Player& t : {a, b}) {
            D2Game::UNIT::SUnit::SetInteractInfo(t.pUnit, UNIT_OBJECT, UnitGetId(pStash));
        }
        const struct { const char* szName; void (*fn)(const Player&, const Player&); } kTests[] = {
            {"plain", [](const Player& t, const Player&) { TestPlain(t); }},
            {"hidden", [](const Player& t, const Player&) { TestHidden(t); }},
            {"beside hidden", [](const Player& t, const Player&) { TestBesideHidden(t); }},
            {"move beside hidden", [](const Player& t, const Player&) { TestMoveBesideHidden(t); }},
            {"random", [](const Player& t, const Player&) { TestRandom(t); }},
            {"two players", TestTwoPlayers},
            {"who goes", [](const Player&, const Player& t) { TestWhoGoes(t); }},
            {"switch", TestSwitch},
            {"one moment", [](const Player& t, const Player&) { TestOneMoment(t); }},
            {"guest is never saved", [](const Player& t, const Player&) { TestGuestIsNeverSaved(t); }},
        };
        for (const auto& t : kTests) {
            const int nBefore = g_nFailures;
            t.fn(a, b);
            printf("  %s: %s\n", t.szName, g_nFailures == nBefore ? "ok" : "FAILED");
            fflush(stdout);
        }
    }
    printf(g_nFailures ? "%d failures\n" : "all passed\n", g_nFailures);
    std::filesystem::remove_all(sTmp);
    fflush(stdout);
    _exit(g_nFailures ? 1 : 0);  // the game's own end is not what is tested here
}

#else
int main() { return 0; }
#endif
