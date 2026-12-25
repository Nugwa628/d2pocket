// Play messages no honest game sends, given to the server's real handlers. The tables are made up here. Every case is a process of its own.
#if !defined(_WIN32) && D2_BACKEND_POSIX

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>
#if defined(__SANITIZE_ADDRESS__) || __has_feature(address_sanitizer)
#include <sanitizer/common_interface_defs.h>
#endif

#include <memory>
#include <new>
#include <random>
#include <set>
#include <string>
#include <vector>

#include "Source/D2Client/D2ClientStrc.h"
#include "Source/D2Client/Game/Game/SGAMEDATA.h"
#include "Source/D2Common/D2Common.h"
#include "Source/D2Common/D2Common.globals.h"
#include "Source/D2Common/D2DynamicPathStrc.h"
#include "Source/D2Common/D2InventoryStrc.h"
#include "Source/D2Common/D2RoomExStrc.h"
#include "Source/D2Common/D2RoomStrc.h"
#include "Source/D2Common/D2SkillStrc.h"
#include "Source/D2Common/D2UnitStrc.h"
#include "Source/D2Common/DataTbls/DataTbls.h"
#include "Source/D2Common/DataTbls/ItemTbls.h"
#include "Source/D2Common/DataTbls/MonsterTbls.h"
#include "Source/D2Common/DataTbls/TokTbls.h"
#include "Source/D2Common/Inventory/Inventory.h"
#include "Source/D2Common/Item.h"
#include "Source/D2Common/Items/Items.h"
#include "Source/D2Common/Skills/Skills.h"
#include "Source/D2Common/Stats/StatsEx.h"
#include "Source/D2Common/Units/Units.h"
#include "Source/D2Game/D2Game.h"
#include "Source/D2Game/D2UnitDataPlayerPetsStrc.h"
#include "Source/D2Game/Game/Arena.h"
#include "Source/D2Game/Game/Event.h"
#include "Source/D2Game/Player/PlayerMsg.h"
#include "Source/D2Game/Player/PlayerTrade.h"
#include "Source/D2Game/Unit/Item.h"
#include "Source/D2Net/Src/Server.h"
#include "Source/Fog/Fog.h"
#include "Source/Fog/Memory.h"

namespace D2Win::Src::D2WinArchive {
D2FogArchiveStrc* MPQ_d2data = nullptr;
D2FogArchiveStrc* MPQ_patch_d2 = nullptr;
D2FogArchiveStrc* MPQ_d2exp = nullptr;
}  // namespace D2Win::Src::D2WinArchive

namespace Game::Main {
void* OperatorNewShim(uint32_t nSize) { return ::operator new(nSize); }
}  // namespace Game::Main

// Linked in the place of the real report, which would let the game go on.
extern "C" void __wrap_D2CRASH_ReportHalt(int nLine, void*) {
    fprintf(stderr, "    FAIL: the game halts, line 0x%x\n", nLine);
#if defined(__SANITIZE_ADDRESS__) || __has_feature(address_sanitizer)
    __sanitizer_print_stack_trace();
#endif
    fflush(stderr);
    _exit(3);
}

// The table of the bag, stash and cube sizes belongs to its own file.
extern "C" void __wrap__ZN8D2Common8DATATBLS7TokTbls17GetGridDimensionsEiiP23D2GridScreenCoordinates(int32_t, int32_t, D2GridScreenCoordinates* pOutput) {
    memset(pOutput, 0, sizeof(*pOutput));
    pOutput->nGridCols = 10;
    pOutput->nGridRows = 4;
}

// In a Wi-Fi game both have a seat.
static bool g_bWifi;
extern "C" int __wrap__ZN6D2Game4GAME7Clients6SeatOfEi(int32_t) { return g_bWifi ? 0 : -1; }

namespace {

namespace Items = D2Common::ITEMS::Items;
namespace ItemTbls = D2Common::DATATBLS::ItemTbls;
namespace MonsterTbls = D2Common::DATATBLS::MonsterTbls;
namespace Inventory = D2Common::INVENTORY::Inventory;
namespace StatsEx = D2Common::Stats::StatsEx;
namespace PlayerMsg = D2Game::PLAYER::PlayerMsg;

constexpr int kTypes = 128, kStats = 511, kMonsters = 0x100;
constexpr int kNpc = 154, kSpeaker = 155, kHired = 0x10;
constexpr eD2ItemTypes kSwordType = 30, kBigPotionType = 31;
enum ItemClass { kSword, kGem, kScroll, kBook, kPotion, kBigPotion, kBox, kOrgan, kArmor, kClasses };

int g_nFailures = 0;
::SGAMEDATA* g_pGame;
D2ClientStrc* g_pClient;
D2UnitStrc* g_pPlayer;
D2UnitStrc* g_pOther;
D2RoomStrc* g_pRoom;

void Check(bool b, const std::string& sWhat) {
    if (!b) {
        ++g_nFailures;
        fprintf(stderr, "    FAIL: %s\n", sWhat.c_str());
    }
}

template <class T>
T* Zeroed(size_t n = 1) {
    return (T*)memset(Fog::Memory::AllocServerMemory(nullptr, n * sizeof(T), (char*)"test", 0, 0), 0, n * sizeof(T));
}

void MakeTables() {
    auto& t = MonsterTbls::sgtDataTable;
    Items::sgptDataTable = &t;
    t.nTxtItemTypesSize = kTypes;
    t.nItemTypesEquivRowDwords = kTypes / 32;
    t.pTxtItemTypes = Zeroed<D2ItemTypesTxt>(kTypes);
    auto* pEquals = Zeroed<uint32_t>(kTypes * kTypes / 32);
    for (int i = 0; i < kTypes; i++) {
        pEquals[i * kTypes / 32 + i / 32] |= 1u << (i % 32);
        t.pTxtItemTypes[i]._class = 7;
    }
    t.pTxtItemTypesUnknown = pEquals;
    D2Common::DATATBLS::BeltsTbls::pTxtBelts = Zeroed<D2BeltsTxt>(14);
    for (int i = 0; i < 14; i++) {
        D2Common::DATATBLS::BeltsTbls::pTxtBelts[i].nBoxes = 4;
    }
    t.pTxtItemTypes[ITEMTYPE_HealingPotion].beltable = t.pTxtItemTypes[kBigPotionType].beltable = 1;
    t.pTxtItemTypes[ITEMTYPE_Armor].body = 1;
    t.pTxtItemTypes[ITEMTYPE_Armor].bodyloc1 = t.pTxtItemTypes[ITEMTYPE_Armor].bodyloc2 = BODYLOC_TORSO;

    t.nTxtItemStatCostSize = kStats;
    t.pTxtItemStatCost = Zeroed<D2ItemStatCostTxt>(kStats);
    for (int i = 0; i < kStats; i++) {
        t.pTxtItemStatCost[i].stat = (uint16_t)i;
        t.pTxtItemStatCost[i].saveBits[0] = 8;
    }
    t.nTxtStatesSize = 200;
    t.pTxtStates = Zeroed<D2StatesTxt>(200);
    t.nTxtLevelsSize = 2;
    t.pTxtLevelDefs = Zeroed<D2LevelDefsTxt>(2);
    t.nTxtPetTypeSize = PETTYPE_hireable + 1;
    t.nTxtMonStatsSize = kMonsters;
    t.pTxtMonStats = Zeroed<D2MonStatsTxt>(kMonsters);
    t.nTxtNpcSize = 1;
    t.pTxtNpc = Zeroed<D2NpcTxt>();
    t.pTxtNpc[0].npc = kNpc;
    t.pTxtNpc[0].sellMult = t.pTxtNpc[0].buyMult = t.pTxtNpc[0].repMult = 1024;
    ItemTbls::MagicAffixesGetTableInfo()->pTable = Zeroed<D2MagicAffixTxt>();

    static const struct { char aCode[5]; int nType; uint8_t nWidth, nHeight; } kItems[kClasses] = {
        {"swo ", kSwordType, 1, 3}, {"gem ", ITEMTYPE_Gem, 1, 1}, {"scr ", ITEMTYPE_Scroll, 1, 1}, {"boo ", ITEMTYPE_Book, 1, 2},
        {"pot ", ITEMTYPE_HealingPotion, 1, 1}, {"big ", kBigPotionType, 1, 2}, {"box ", 0, 2, 2}, {"org ", 0, 1, 1}, {"arm ", ITEMTYPE_Armor, 2, 3}};
    D2ItemsTableStrc* pItems = ItemTbls::ItemsGetSize();
    pItems->nSize = kClasses;
    pItems->pItems = Zeroed<D2ItemsTxt>(kClasses);
    t.sTxtItemsLink = Fog::Src::Excel::CreateTxtLinkStrc((char*)"test", 0);
    for (int i = 0; i < kClasses; i++) {
        D2ItemsTxt& tItem = pItems->pItems[i];
        memcpy(&tItem.dwCode, kItems[i].aCode, 4);
        tItem.wType = (short)kItems[i].nType;
        tItem.dwCost = 80;
        tItem.bInvWidth = kItems[i].nWidth;
        tItem.bInvHeight = kItems[i].nHeight;
        tItem.bHasInv = i == kSword;
        Fog::Src::Excel::AddTxtLinkRecord(t.sTxtItemsLink, (uint32_t)tItem.dwCode);
    }
    pItems->pItems[kOrgan].bTransmogrify = 1;
    memcpy(&pItems->pItems[kOrgan].dwTMogType, "none", 4);
}

D2UnitStrc* MakeItem(int nClass) {
    static uint32_t s_nGuid = 100;
    auto* p = Zeroed<D2UnitStrc>();
    p->eUnitType = UNIT_ITEM;
    p->nClassId = nClass;
    p->nUnitGUID = s_nGuid++;
    p->pPath.pStaticPath = Zeroed<D2StaticPathStrc>();
    Items::CreateDataItem(nullptr, p);
    StatsEx::AllocStatListEx(p, 0, nullptr, nullptr);
    Items::SetItemQuality(p, QUALITY_NORMAL);
    Items::SetItemDataItemVersion(p, 100);
    Items::EditItemDataItemFlag(p, ITEMFLAG_IDENTIFIED, 1);
    p->pUnitData.pUnitDataItem->nItemLevel = 5;
    p->uSideData.pServerSide.pGame = g_pGame;
    D2UnitStrc*& pFirst = g_pGame->pUnitList[3][p->nUnitGUID & 0x7f];
    p->pListNext = pFirst;
    pFirst = p;
    return p;
}

D2UnitStrc* Hold(D2UnitStrc* pItem) {
    pItem->eAnimMode.eItemMode = eD2ItemAnimMode_ns::Cursor;
    Items::SetItemDataPage(pItem, INVPAGE_None);
    Inventory::SetCursorItem(g_pPlayer->pInventory, pItem);
    return pItem;
}

D2UnitStrc* PutInBag(D2UnitStrc* pItem, int nX, int nY, eInventoryPage ePage = INVPAGE_INVENTORY, D2UnitStrc* pOwner = g_pPlayer) {
    pItem->eAnimMode.eItemMode = eD2ItemAnimMode_ns::Container;
    Items::SetItemDataPage(pItem, ePage);
    const int nRecord = D2Common::Units::GetInventoryRecordId(pOwner, ePage, g_pGame->bExpansion);
    Check(Inventory::PlaceItemAtCoords(pOwner->pInventory, pItem, nX, nY, nRecord, 0, ePage) && Inventory::PutItemInInventory(pOwner->pInventory, pItem, 1), "the test can't place its item");
    return pItem;
}

D2UnitStrc* PutInBelt(D2UnitStrc* pItem, int nSlot) {
    pItem->eAnimMode.eItemMode = eD2ItemAnimMode_ns::Belt;
    Items::SetItemDataPage(pItem, INVPAGE_None);
    Check(Inventory::CanPlaceItemInBelt(g_pPlayer->pInventory, pItem, nSlot) && Inventory::PutItemInInventory(g_pPlayer->pInventory, pItem, 2), "the test can't fill its belt");
    return pItem;
}

D2UnitStrc* PutOnGround(D2UnitStrc* pItem) {
    pItem->eAnimMode.eItemMode = eD2ItemAnimMode_ns::Ground;
    Items::SetItemDataPage(pItem, INVPAGE_None);
    pItem->pPath.pStaticPath->nPosX = pItem->pPath.pStaticPath->nPosY = 100;
    return pItem;
}

D2UnitStrc* MakePlayer(int nGuid, D2ClientStrc* pClient) {
    auto* p = Zeroed<D2UnitStrc>();
    p->eUnitType = UNIT_PLAYER;
    p->nUnitGUID = nGuid;
    p->eAnimMode.ePlayerMode = eD2PlayerAnimMode_ns::Neutral;
    p->pUnitData.pUnitDataPlayer = Zeroed<D2UnitDataPlayerStrc>();
    p->pUnitData.pUnitDataPlayer->pClient = pClient;
    p->pUnitData.pUnitDataPlayer->pPets = Zeroed<D2UnitDataPlayerPetsStrc>();
    p->pUnitData.pUnitDataPlayer->pPets->pPetList = Zeroed<D2PetListStrc>(PETTYPE_hireable + 1);
    p->pPath.pDynamicPath = Zeroed<D2DynamicPathStrc>();
    p->pPath.pDynamicPath->pRoom = g_pRoom;
    p->pPath.pDynamicPath->Coords.tSubtile.nPosX = p->pPath.pDynamicPath->Coords.tSubtile.nPosY = 100;
    p->uSideData.pServerSide.pGame = g_pGame;
    p->pSkillsList = Zeroed<D2SkillListStrc>();
    StatsEx::AllocStatListEx(p, 0, nullptr, nullptr);
    Inventory::CreatePlayerInventory(nullptr, p);
    g_pGame->pUnitList[UNIT_PLAYER][nGuid] = p;
    return p;
}

void MakeGame() {
    g_pGame = Zeroed<::SGAMEDATA>();
    g_pGame->bExpansion = 1;
    g_pGame->pArenaCtrl = Zeroed<D2ArenaControlStrc>();
    D2Game::GAME::Event::AllocTimerQueue(g_pGame);
    g_pRoom = Zeroed<D2RoomStrc>();
    g_pRoom->pDrlgAct = Zeroed<D2DrlgActStrc>();
    g_pRoom->pRoomEx = Zeroed<D2RoomExStrc>();
    g_pRoom->pRoomEx->pLevel = Zeroed<D2DrlgLevelStrc>();
    g_pRoom->ppRoomList = Zeroed<D2RoomStrc*>();
    g_pRoom->ppRoomList[0] = g_pRoom;
    g_pRoom->nRoomListCount = 1;
    g_pClient = Zeroed<D2ClientStrc>();
    g_pPlayer = MakePlayer(7, g_pClient);
    g_pOther = MakePlayer(8, Zeroed<D2ClientStrc>());
    g_pClient->pPlayer = g_pPlayer;
    g_pClient->pGame = g_pGame;
    g_pClient->fClientFlags = 1;
}

D2UnitStrc* MakeMonster(int nClass, int nGuid) {
    auto* p = Zeroed<D2UnitStrc>();
    p->eUnitType = UNIT_MONSTER;
    p->nClassId = nClass;
    p->nUnitGUID = nGuid;
    p->eAnimMode.eMonsterMode = eD2MonsterAnimMode_ns::Neutral;
    p->pPath.pDynamicPath = Zeroed<D2DynamicPathStrc>();
    p->pPath.pDynamicPath->pRoom = g_pRoom;
    p->pPath.pDynamicPath->Coords.tSubtile.nPosX = p->pPath.pDynamicPath->Coords.tSubtile.nPosY = 100;
    p->pUnitData.pUnitDataMonster = Zeroed<D2UnitDataMonsterStrc>();
    p->uSideData.pServerSide.pGame = g_pGame;
    StatsEx::AllocStatListEx(p, 0, nullptr, nullptr);
    Inventory::CreatePlayerInventory(nullptr, p);
    g_pGame->pUnitList[UNIT_MONSTER][nGuid] = p;
    return p;
}

void Talk(D2UnitStrc* pTo) {
    g_pPlayer->uSideData.pServerSide.bInteracting = 1;
    g_pPlayer->uSideData.pServerSide.dwInteractGUID = pTo->nUnitGUID;
    g_pPlayer->uSideData.pServerSide.dwInteractType = pTo->eUnitType;
}

// The NPC with a shop, or the one beside it who only talks.
D2UnitStrc* MakeNpc(int nClass) {
    D2UnitStrc* pNpc = MakeMonster(nClass, 9);
    g_pGame->pNpcControl = Zeroed<D2GameNpcControlStrc>();
    g_pGame->pNpcControl->pNpc = Zeroed<D2GameNpcArrayStrc>();
    g_pGame->pNpcControl->pNpc->pNpc[0].nMonStatsId = kNpc;
    g_pGame->pNpcControl->pNpc->pNpc[1].nMonStatsId = kSpeaker;
    Talk(pNpc);
    return pNpc;
}

void Send(const std::vector<uint8_t>& a, D2UnitStrc* pFrom = nullptr) {
    pFrom = pFrom ? pFrom : g_pPlayer;
    // Exactly as long as the message: one byte read behind it is seen.
    std::unique_ptr<char[]> p(new char[a.size()]);
    memcpy(p.get(), a.data(), a.size());
    PlayerMsg::HandleIncomingPacketAfterClientCheck(g_pGame, pFrom, p.get(), (uint32_t)a.size());
    for (D2UnitStrc* pPlayer : {g_pPlayer, g_pOther}) {
        if (D2ClientStrc* pClient = pPlayer->pUnitData.pUnitDataPlayer->pClient) {
            pClient->pPacketList = pClient->pDispatchList = nullptr;
        }
    }
}

std::vector<uint8_t> Msg(uint8_t nCmd, std::initializer_list<uint32_t> aNumbers = {}) {
    std::vector<uint8_t> a{nCmd};
    for (uint32_t n : aNumbers) {
        a.insert(a.end(), {(uint8_t)n, (uint8_t)(n >> 8), (uint8_t)(n >> 16), (uint8_t)(n >> 24)});
    }
    return a;
}

std::vector<uint8_t> Short(uint8_t nCmd, uint16_t n) { return {nCmd, (uint8_t)n, (uint8_t)(n >> 8)}; }

// Every item someone still has: carried, worn, in the belt, in another item or on the pointer.
std::multiset<uint32_t> Carried(D2UnitStrc* pOwner) {
    std::multiset<uint32_t> a;
    if (!pOwner->pInventory) {
        return a;
    }
    D2UnitStrc* pHeld = Inventory::INVENTORYGetHandItem(pOwner->pInventory);
    for (D2UnitStrc* p = Inventory::GetFirstItem(pOwner->pInventory); p; p = Inventory::GetNextItem(p)) {
        a.insert(p->nUnitGUID);
        a.merge(Carried(p));
    }
    if (pHeld) {
        a.insert(pHeld->nUnitGUID);
        a.merge(Carried(pHeld));
    }
    return a;
}

// The message leaves what both players carry as it was.
void Nothing(const std::vector<uint8_t>& a, const std::string& sWhat) {
    const auto aBefore = Carried(g_pPlayer), aOther = Carried(g_pOther);
    D2UnitStrc* pHeld = Inventory::INVENTORYGetHandItem(g_pPlayer->pInventory);
    Send(a);
    const auto aAfter = Carried(g_pPlayer);
    Check(aAfter == aBefore, sWhat + ": " + std::to_string(aBefore.size()) + " items before, " + std::to_string(aAfter.size()) + " after");
    Check(Carried(g_pOther) == aOther, sWhat + ": the other player's items changed");
    Check(Inventory::INVENTORYGetHandItem(g_pPlayer->pInventory) == pHeld, sWhat + ": another item on the pointer");
}

// Both sizes have an entry of their own in the message: what the handlers refuse is a fault, what lag brings is none.
void Faults() {
    static const struct { uint8_t nCmd; int nSize; } kSizes[] = {
        {0x01, 5}, {0x02, 9}, {0x05, 5}, {0x06, 9}, {0x13, 9}, {0x16, 13}, {0x17, 5}, {0x18, 17}, {0x19, 5}, {0x1c, 3}, {0x1f, 17}, {0x20, 13}, {0x26, 13},
        {0x32, 17}, {0x38, 13}, {0x3a, 3}, {0x40, 1}, {0x44, 17}, {0x46, 13}, {0x4f, 7}, {0x51, 9}, {0x59, 17}, {0x5d, 7}, {0x5e, 6}, {0x5f, 5}, {0x60, 1}, {0x61, 3}, {0x63, 5}};
    for (const auto& t : kSizes) {
        std::vector<char> a(300, 0);
        a[0] = (char)t.nCmd;
        const std::string sName = "message " + std::to_string(t.nCmd);
        Check(!PlayerMsg::FaultOf(a.data(), t.nSize), sName + " of its own length is a fault");
        Check(PlayerMsg::FaultOf(a.data(), t.nSize + 1) && (t.nSize == 1 || PlayerMsg::FaultOf(a.data(), t.nSize - 1)), sName + " of another length is no fault");
    }
    for (uint8_t nCmd : {0x02, 0x04, 0x06, 0x0d, 0x11, 0x13, 0x4b}) {
        const auto aGone = Msg(nCmd, {UNIT_COUNT, 0xffffffff}), aOdd = Msg(nCmd, {UNIT_COUNT + 1, 1});
        Check(!PlayerMsg::FaultOf((const char*)aGone.data(), 9), "what the pointer lost is a fault");
        Check(PlayerMsg::FaultOf((const char*)aOdd.data(), 9), "a unit of no kind is no fault");
    }
    const auto aNoItem = Msg(0x19, {0xdead});
    Check(!PlayerMsg::FaultOf((const char*)aNoItem.data(), 5), "an item that is gone is a fault");
    const char aNobody[1] = {0};
    Check(PlayerMsg::FaultOf(aNobody, 1) && PlayerMsg::FaultOf(aNobody, 0), "a message nobody sends is no fault");
}

void Texts() {
    std::vector<uint8_t> a(0x113, 'x');
    a[1] = a[2] = 0;
    for (uint8_t nCmd : {0x14, 0x15}) {
        for (size_t n : {(size_t)1, (size_t)4, (size_t)5, (size_t)200, (size_t)0x113}) {
            auto aShort = a;
            aShort[0] = nCmd;
            aShort.resize(n);
            Send(aShort);
        }
    }
}

void PartyTable() {
    for (int nAction = 0; nAction < 256; nAction++) {
        for (uint8_t nTo : {7, 8}) {
            if (nAction < 10 && nTo == 8) {
                continue;  // honest, and needs a whole game
            }
            if (nAction != 9) {
                Send({0x5e, (uint8_t)nAction, nTo, 0, 0, 0});
                Send({0x5d, (uint8_t)nAction, 1, nTo, 0, 0, 0});
            }
        }
    }
}

void NoClient() {
    g_pPlayer->pUnitData.pUnitDataPlayer->pClient = nullptr;
    Send({0x5f, 100, 0, 100, 0});
}

void Exchange() {
    D2UnitStrc* pHeld = Hold(MakeItem(kSword));
    D2UnitStrc* pLying = PutInBag(MakeItem(kGem), 0, 0);
    PutInBag(MakeItem(kPotion), 5, 3);
    Nothing(Msg(0x1f, {pHeld->nUnitGUID, pLying->nUnitGUID, 9, 3}), "a place beyond the bag");
    Nothing(Msg(0x1f, {pHeld->nUnitGUID, pLying->nUnitGUID, 5, 1}), "a place with a third item");
    Nothing(Msg(0x1f, {pHeld->nUnitGUID, pHeld->nUnitGUID, 0, 0}), "an item for itself");
    Send(Msg(0x1f, {pHeld->nUnitGUID, pLying->nUnitGUID, 0, 0}));
    Check(Inventory::INVENTORYGetHandItem(g_pPlayer->pInventory) == pLying && Carried(g_pPlayer).size() == 3, "the honest exchange fails");
}

void PotionsStack() {
    MonsterTbls::sgtDataTable.pTxtItemTypes[ITEMTYPE_HealingPotion].autostack = 1;
    ItemTbls::ItemsGetSize()->pItems[kPotion].bStackable = 1;
    ItemTbls::ItemsGetSize()->pItems[kPotion].dwMaxStack = 50;
}

void Merge() {
    Hold(MakeItem(kSword));
    PotionsStack();
    D2UnitStrc* p1 = PutInBag(MakeItem(kPotion), 0, 0);
    D2UnitStrc* p2 = PutInBag(MakeItem(kPotion), 1, 0);
    StatsEx::SetUnitStat(p1, UNITSTAT_quantity, 5, 0);
    StatsEx::SetUnitStat(p2, UNITSTAT_quantity, 5, 0);
    Nothing(Msg(0x21, {p1->nUnitGUID, p2->nUnitGUID}), "a merge behind the pointer's back");
}

void Scrolls() {
    D2UnitStrc* pBook = PutInBag(MakeItem(kBook), 0, 0);
    ItemTbls::ItemsGetSize()->pItems[kBook].bStackable = 1;
    ItemTbls::ItemsGetSize()->pItems[kBook].dwMaxStack = 20;
    Items::SetMagicSuffix(pBook, 0, 0);
    D2UnitStrc* pHeld = Hold(MakeItem(kScroll));
    Items::SetMagicSuffix(pHeld, 1, 0);
    Nothing(Msg(0x29, {pHeld->nUnitGUID, pBook->nUnitGUID}), "a scroll of another kind");
    Hold(MakeItem(kSword));
    D2UnitStrc* pGround = PutOnGround(MakeItem(kScroll));
    Items::SetMagicSuffix(pGround, 0, 0);
    Nothing(Msg(0x29, {pGround->nUnitGUID, pBook->nUnitGUID}), "a scroll from the ground while holding a sword");
}

void IntoBelt() {
    D2UnitStrc* pLying = PutInBelt(MakeItem(kPotion), 0);
    D2UnitStrc* pHeld = Hold(MakeItem(kBigPotion));
    Nothing(Msg(0x25, {pHeld->nUnitGUID, pLying->nUnitGUID}), "a potion too large for the belt");
    for (uint32_t nSlot : {16u, 0x7fffffffu, 0xffffffffu}) {
        Hold(MakeItem(kPotion));
        Nothing(Msg(0x23, {Inventory::INVENTORYGetHandItem(g_pPlayer->pInventory)->nUnitGUID, nSlot}), "a place the belt hasn't");
    }
    D2UnitStrc* pBag = PutInBag(MakeItem(kBigPotion), 0, 0);
    Nothing(Msg(0x63, {pBag->nUnitGUID}), "a potion from the bag that the belt can't hold");
}

void Cube() {
    for (int nX = 0; nX < 10; nX += 2) {
        for (int nY = 0; nY < 4; nY += 2) {
            PutInBag(MakeItem(kBox), nX, nY, INVPAGE_CUBE);
        }
    }
    D2UnitStrc* pBox = PutInBag(MakeItem(kBox), 0, 0);
    D2UnitStrc* pHeld = Hold(MakeItem(kGem));
    Nothing(Msg(0x2a, {pHeld->nUnitGUID, pBox->nUnitGUID}), "a full cube");
    Check(Items::GetContainingInventoryPage(pHeld) == INVPAGE_None, "the pointer's item is said to lie in the cube");
    D2UnitStrc* pGround = PutOnGround(MakeItem(kGem));
    Nothing(Msg(0x2a, {pGround->nUnitGUID, pBox->nUnitGUID}), "an item from the ground");
    Check(Items::GetContainingInventoryPage(pGround) == INVPAGE_None, "the item on the ground is said to lie in the cube");
    Nothing(Msg(0x18, {pHeld->nUnitGUID, 0, 0, INVPAGE_INVENTORY}), "a taken place");
    Check(Items::GetContainingInventoryPage(pHeld) == INVPAGE_None, "the pointer's item is said to lie in the bag");
}

void Organs() {
    D2UnitStrc* pMine = PutInBag(MakeItem(kOrgan), 0, 0);
    Nothing(Msg(0x4c, {pMine->nUnitGUID}), "an item that turns into nothing");
    memcpy(&ItemTbls::ItemsGetSize()->pItems[kOrgan].dwTMogType, "gem ", 4);
    D2UnitStrc* pTheirs = PutInBag(MakeItem(kOrgan), 0, 0, INVPAGE_INVENTORY, g_pOther);
    Nothing(Msg(0x4c, {pTheirs->nUnitGUID}), "another player's item");
}

void Shop() {
    D2UnitStrc* pNpc = MakeNpc(kNpc);
    StatsEx::SetUnitStat(g_pPlayer, UNITSTAT_gold, 100000, 0);
    D2UnitStrc* pTheirs = PutInBag(MakeItem(kGem), 0, 0, INVPAGE_INVENTORY, g_pOther);
    for (uint32_t nMode : {0u, 1u, 2u, 3u, 0xffffu}) {
        Nothing(Msg(0x32, {pNpc->nUnitGUID, pTheirs->nUnitGUID, nMode, 0}), "buying what another player carries, way " + std::to_string(nMode));
    }
}

void Talker() {
    D2UnitStrc* pNpc = MakeNpc(kSpeaker);
    D2UnitStrc* pMine = PutInBag(MakeItem(kGem), 0, 0);
    Nothing(Msg(0x33, {pNpc->nUnitGUID, pMine->nUnitGUID, 0, 0}), "selling to someone without a shop");
}

void Trade() {
    PotionsStack();
    D2UnitStrc* pMine = PutInBag(MakeItem(kPotion), 0, 0);
    D2UnitStrc* pOffered = PutInBag(MakeItem(kPotion), 0, 0, INVPAGE_TRADEGRID2);
    D2UnitStrc* pShown = PutInBag(MakeItem(kPotion), 0, 0, INVPAGE_TRADEGRID1);
    D2UnitStrc* pSword = PutInBag(MakeItem(kSword), 3, 0);
    Items::EditItemDataItemFlag(pSword, ITEMFLAG_SOCKETED, 1);
    for (D2UnitStrc* p : {pMine, pOffered, pShown}) {
        StatsEx::SetUnitStat(p, UNITSTAT_quantity, 5, 0);
    }
    for (D2UnitStrc* p : {pOffered, pShown}) {
        Nothing(Msg(0x20, {p->nUnitGUID, 100, 100}), "using an item of the trade");
        Nothing(Msg(0x21, {p->nUnitGUID, pMine->nUnitGUID}), "merging an item of the trade");
        Nothing(Msg(0x27, {pMine->nUnitGUID, p->nUnitGUID}), "using an item of the trade on another");
        Nothing(Msg(0x63, {p->nUnitGUID}), "an item of the trade into the belt");
    }
    Nothing(Msg(0x19, {pShown->nUnitGUID}), "taking what the other one shows");

    g_pPlayer->pUnitData.pUnitDataPlayer->pTradeCopyInventory = Zeroed<D2TradeRecordStrc>();
    D2UnitStrc* pHeld = Hold(MakeItem(kGem));
    Nothing(Msg(0x17, {pHeld->nUnitGUID}), "dropping an item during a trade");
    Check(pHeld->eAnimMode.eItemMode == eD2ItemAnimMode_ns::Cursor, "the item lies on the ground");
    D2UnitStrc* pGround = PutOnGround(MakeItem(kGem));
    for (uint32_t bToPointer : {0u, 1u}) {
        Nothing(Msg(0x16, {UNIT_ITEM, pGround->nUnitGUID, bToPointer}), "picking up an item during a trade");
    }
}

std::vector<uint8_t> Button(uint16_t nButton, uint32_t nGold = 0) {
    return {0x4f, (uint8_t)nButton, (uint8_t)(nButton >> 8), (uint8_t)(nGold >> 16), (uint8_t)(nGold >> 24), (uint8_t)nGold, (uint8_t)(nGold >> 8)};
}

// What the frames after a message do for the two.
void Frames() {
    for (int i = 0; i < 6; i++) {
        for (D2UnitStrc* p : {g_pPlayer, g_pOther}) {
            D2UnitDataPlayerStrc* pData = p->pUnitData.pUnitDataPlayer;
            D2Game::UNIT::ProcessInventoryUpdates(g_pGame, p);
            if (pData->pTradeCopyInventory && pData->pTradeCopyInventory->dwAcceptLockEndTick) {
                pData->pTradeCopyInventory->dwAcceptLockEndTick = 1;  // the red button is over
            }
            D2Game::PLAYER::PlayerTrade::PlrTradeProcessTradeStateTick(g_pGame, p, pData, pData);
        }
        ++g_pGame->dwGameFrame;
    }
}

// The kinds of what someone has, without the pictures of the other one's offer.
std::multiset<int> Kinds(D2UnitStrc* pOwner) {
    std::multiset<int> a;
    for (D2UnitStrc* p = Inventory::GetFirstItem(pOwner->pInventory); p; p = Inventory::GetNextItem(p)) {
        if (Items::GetContainingInventoryPage(p) != INVPAGE_TRADEGRID1) {
            a.insert(p->nClassId);
        }
    }
    if (D2UnitStrc* pHeld = Inventory::INVENTORYGetHandItem(pOwner->pInventory)) {
        a.insert(pHeld->nClassId);
    }
    return a;
}

int Gold(D2UnitStrc* p) { return StatsEx::StatsGetCurrentStat(p, UNITSTAT_gold, 0); }

bool Trading() { return g_pPlayer->pUnitData.pUnitDataPlayer->pTradeCopyInventory && g_pOther->pUnitData.pUnitDataPlayer->pTradeCopyInventory; }

void OpenTrade() {
    for (D2UnitStrc* p : {g_pPlayer, g_pOther}) {
        D2UnitStrc* pTo = p == g_pPlayer ? g_pOther : g_pPlayer;
        p->uSideData.pServerSide.bInteracting = 1;
        p->uSideData.pServerSide.dwInteractGUID = pTo->nUnitGUID;
        p->uSideData.pServerSide.dwInteractType = UNIT_PLAYER;
        p->eUnitFlagsEx &= ~0xc00000;
    }
    g_pPlayer->pUnitData.pUnitDataPlayer->dwTradeState = TRADESTATE_INIT_SIDE_B;
    g_pOther->pUnitData.pUnitDataPlayer->dwTradeState = TRADESTATE_INIT_SIDE_A;
    Send(Button(3));
    Frames();
}

D2UnitStrc* Find(D2UnitStrc* pOwner, int nClass, eInventoryPage ePage = INVPAGE_INVENTORY) {
    for (D2UnitStrc* p = Inventory::GetFirstItem(pOwner->pInventory); p; p = Inventory::GetNextItem(p)) {
        if (p->nClassId == nClass && Items::GetContainingInventoryPage(p) == ePage) {
            return p;
        }
    }
    return nullptr;
}

void Offer(D2UnitStrc* pOwner, int nClass) {
    D2UnitStrc* pItem = Find(pOwner, nClass);
    Check(pItem, "nothing to offer");
    if (pItem) {
        const uint32_t nGuid = pItem->nUnitGUID;
        Send(Msg(0x19, {nGuid}), pOwner);
        Frames();
        Send(Msg(0x18, {nGuid, 0, 0, INVPAGE_TRADEGRID2}), pOwner);
        Frames();
        Check(Find(pOwner, nClass, INVPAGE_TRADEGRID2), "the item isn't offered");
    }
}

void FillBags() {
    for (D2UnitStrc* p : {g_pPlayer, g_pOther}) {
        StatsEx::SetUnitStat(p, UNITSTAT_level, 10, 0);
        StatsEx::SetUnitStat(p, UNITSTAT_gold, 5000, 0);
    }
    PutInBag(MakeItem(kGem), 0, 0);
    PutInBag(MakeItem(kSword), 1, 0);
    PutInBag(MakeItem(kPotion), 0, 0, INVPAGE_INVENTORY, g_pOther);
    PutInBag(MakeItem(kArmor), 1, 0, INVPAGE_INVENTORY, g_pOther);
}

void Swap() {
    FillBags();
    OpenTrade();
    Check(Trading(), "the trade doesn't open");
    Offer(g_pPlayer, kGem);
    Offer(g_pOther, kPotion);
    Send(Button(8, 700));
    Frames();
    Send(Button(4));
    Send(Button(8, 700));
    Send(Button(4), g_pOther);
    Check(Kinds(g_pPlayer) == std::multiset<int>{kSword, kPotion} && Kinds(g_pOther) == std::multiset<int>{kArmor, kGem}, "the two sides don't change in one message");
    Check(Gold(g_pPlayer) == 4300 && Gold(g_pOther) == 5700, "gold " + std::to_string(Gold(g_pPlayer)) + " and " + std::to_string(Gold(g_pOther)));
    Check(!Trading(), "the trade is still open");
    Frames();

    OpenTrade();
    Offer(g_pPlayer, kSword);
    Send(Button(8, 700));
    Send(Button(4));
    Send(Button(8, 100));
    Send(Button(4), g_pOther);
    Check(Trading() && Gold(g_pOther) == 5700, "accepted with another amount of gold");
    Send(Button(2));
    Frames();
    Check(Kinds(g_pPlayer) == std::multiset<int>{kSword, kPotion} && Gold(g_pPlayer) == 4300 && !Trading(), "a cancelled trade gives the items back");
}

#if D2_WIFI_PLAY
uint32_t State(D2UnitStrc* p) { return p->pUnitData.pUnitDataPlayer->dwTradeState; }

// Less gold locks both Accept buttons as taking an item back does, more gold doesn't.
void LessGold() {
    FillBags();
    g_bWifi = true;
    OpenTrade();
    Send(Button(8, 500));
    Send(Button(8, 700));
    Check(State(g_pPlayer) == TRADESTATE_ACTIVE && State(g_pOther) == TRADESTATE_ACTIVE, "more gold locks the trade");
    Send(Button(4));
    Send(Button(8, 100));
    Send(Button(4), g_pOther);
    Send(Button(4));
    Check(State(g_pPlayer) == TRADESTATE_LOCK_WAIT && State(g_pOther) == TRADESTATE_LOCK_WAIT, "accepted at once after the gold is lowered");
    for (D2UnitStrc* p : {g_pPlayer, g_pOther}) {
        D2UnitDataPlayerStrc* pData = p->pUnitData.pUnitDataPlayer;
        const uint32_t nLeft = pData->pTradeCopyInventory->dwAcceptLockEndTick - GetTickCount();
        Check(nLeft > 5000 && nLeft <= 10000, "the lock lasts " + std::to_string(nLeft) + " ms");
        D2Game::PLAYER::PlayerTrade::PlrTradeProcessTradeStateTick(g_pGame, p, pData, pData);
        Check(State(p) == TRADESTATE_LOCK_WAIT, "the lock ends too early");
    }
    Frames();
    Send(Button(4), g_pOther);
    Check(Trading() && State(g_pOther) == TRADESTATE_PLAYER_ACCEPTED, "not accepted after the lock");
    Check(!D2Game::PLAYER::PlayerTrade::TakeTradeCompleted(), "told of a trade that isn't complete");
    Send(Button(4));
    Check(!Trading() && Gold(g_pPlayer) == 4900 && Gold(g_pOther) == 5100, "gold " + std::to_string(Gold(g_pPlayer)) + " and " + std::to_string(Gold(g_pOther)));
    Check(D2Game::PLAYER::PlayerTrade::TakeTradeCompleted() && !D2Game::PLAYER::PlayerTrade::TakeTradeCompleted(), "a complete trade is told once");
    Frames();

    OpenTrade();
    Send(Button(8, 500));
    for (D2UnitStrc* p : {g_pPlayer, g_pOther}) {
        p->pUnitData.pUnitDataPlayer->dwTradeState = TRADESTATE_REFRESH_BEGIN;  // as after an exchange that didn't fit
    }
    Send(Button(8, 100));
    for (D2UnitStrc* p : {g_pPlayer, g_pOther}) {
        D2UnitDataPlayerStrc* pData = p->pUnitData.pUnitDataPlayer;
        for (int i = 0; i < 3; i++) {
            D2Game::PLAYER::PlayerTrade::PlrTradeProcessTradeStateTick(g_pGame, p, pData, pData);
        }
        Check(State(p) == TRADESTATE_LOCK_WAIT, "no lock after a refresh");
    }
    Send(Button(2));
    Frames();
    Check(!Trading() && Gold(g_pPlayer) == 4900, "a locked trade can't be cancelled");

    g_bWifi = false;
    OpenTrade();
    Send(Button(8, 500));
    Send(Button(8, 100));
    Check(State(g_pPlayer) == TRADESTATE_ACTIVE, "locked outside a Wi-Fi game");
}
#endif

// Both send anything at any time: together they keep what they had.
void TradeStorm(bool bWifi) {
    g_bWifi = bWifi;
    FillBags();
    auto aAll = Kinds(g_pPlayer);
    aAll.merge(Kinds(g_pOther));
    std::mt19937 tDice(2);
    auto Dice = [&tDice](uint32_t n) { return (uint32_t)(tDice() % n); };
    int nDone = 0, nOpened = 0;
    for (int i = 0; i < 40000; i++) {
        if (!Trading()) {
            Frames();
            OpenTrade();
            nOpened += Trading();
        }
        D2UnitStrc* pFrom = Dice(2) ? g_pPlayer : g_pOther;
        std::vector<uint32_t> aGuids{0, 7, 8};
        for (D2UnitStrc* p : {g_pPlayer, g_pOther}) {
            for (uint32_t nGuid : Carried(p)) {
                aGuids.push_back(nGuid);
            }
        }
        const D2UnitStrc* pHeld = Inventory::INVENTORYGetHandItem(pFrom->pInventory);
        const uint32_t nItem = pHeld && Dice(4) ? pHeld->nUnitGUID : aGuids[Dice((uint32_t)aGuids.size())];
        const auto aBefore = Kinds(g_pPlayer);
        switch (Dice(8)) {
            case 0: Send(Button((uint16_t)(Dice(40) ? Dice(0x1a) : tDice()), Dice(3) ? Dice(6000) : tDice()), pFrom); break;
            case 1: Send(Button(4), pFrom); Send(Button(4), pFrom == g_pPlayer ? g_pOther : g_pPlayer); break;
            case 2: Send(Msg(0x19, {nItem}), pFrom); break;
            case 3: Send(Msg(0x18, {nItem, Dice(10), Dice(4), Dice(2) ? (uint32_t)INVPAGE_TRADEGRID2 : Dice(6)}), pFrom); break;
            case 4: Send(Msg(0x1f, {nItem, aGuids[Dice((uint32_t)aGuids.size())], Dice(10), Dice(4)}), pFrom); break;
            case 5: Send(Msg(0x17, {nItem}), pFrom); break;
            case 6: Send(Msg(0x63, {nItem}), pFrom); break;
            case 7: Send(Button(8, Dice(6000)), pFrom); break;
        }
        nDone += aBefore != Kinds(g_pPlayer);
        if (Dice(2)) {
            Frames();
        }
        if (Dice(2)) {
            continue;
        }
        Frames();  // a cancelled trade's old items go in the next frame
        auto aNow = Kinds(g_pPlayer);
        aNow.merge(Kinds(g_pOther));
        if (aNow != aAll || Gold(g_pPlayer) + Gold(g_pOther) != 10000) {
            Check(false, "message " + std::to_string(i) + ": " + std::to_string(aAll.size()) + " items before, " + std::to_string(aNow.size()) + " after, gold " + std::to_string(Gold(g_pPlayer) + Gold(g_pOther)));
            return;
        }
    }
    Check(nDone > 100 && nOpened > 100, "hardly a trade: " + std::to_string(nOpened) + " opened, " + std::to_string(nDone) + " changes");
}

// The mercenary wears a piece of armour no copy can be made of; the player holds another one.
void Hireling() {
    D2UnitStrc* pHired = MakeMonster(kHired, 12);
    auto* pPet = Zeroed<D2PetStrc>();
    pPet->nPetGUID = 12;
    g_pPlayer->pUnitData.pUnitDataPlayer->pPets->pPetList[PETTYPE_hireable].pPets = pPet;
    auto TooLarge = [] {
        D2UnitStrc* p = MakeItem(kArmor);
        auto* pList = (D2StatListExStrc*)StatsEx::AllocStatList(nullptr, 0x40, 0, UNIT_ITEM, (int)p->nUnitGUID);
        StatsEx::AttachStatListToUnit(p, pList, 1);
        for (int i = 0; i < 300; i++) {
            StatsEx::SetStatValue(pList, 200 + i, 1, 0);
        }
        ItemTbls::ItemsGetSize()->pItems[kArmor].dwCode = 0x20787878;  // no such code: a save with it isn't read back
        return p;
    };
    D2UnitStrc* pWorn = TooLarge();
    pWorn->eAnimMode.eItemMode = eD2ItemAnimMode_ns::Equipment;
    Inventory::GetItemAtBodyLoc(pHired->pInventory, pWorn, BODYLOC_TORSO);
    Inventory::PutItemInInventory(pHired->pInventory, pWorn, 3);
    const auto aBefore = Carried(pHired);
    Nothing(Short(0x61, BODYLOC_TORSO), "taking off what can't be copied");
    Check(Carried(pHired) == aBefore && Inventory::GetItemByGridOffset(pHired->pInventory, BODYLOC_TORSO) == pWorn, "the mercenary has lost it");
    Hold(TooLarge());
    Nothing(Short(0x61, 0), "putting on what can't be copied");
    Check(Carried(pHired) == aBefore, "the mercenary's armour is gone");
}

// Item messages with everything mixed up: whatever was there is still there, once.
void Mixed() {
    std::vector<uint32_t> aGuids{0, 0xffffffff, 7, 8};
    for (int i = 0; i < 6; i++) {
        aGuids.push_back(PutInBag(MakeItem(kGem), i, 0)->nUnitGUID);
        aGuids.push_back(PutInBag(MakeItem(i % 2 ? kPotion : kBigPotion), i, 1)->nUnitGUID);
        aGuids.push_back(PutInBag(MakeItem(kGem), i, 0, INVPAGE_STASH)->nUnitGUID);
    }
    aGuids.push_back(PutInBag(MakeItem(kBox), 8, 0)->nUnitGUID);
    aGuids.push_back(PutInBag(MakeItem(kArmor), 6, 0)->nUnitGUID);
    aGuids.push_back(PutInBelt(MakeItem(kPotion), 2)->nUnitGUID);
    aGuids.push_back(PutInBag(MakeItem(kGem), 0, 0, INVPAGE_TRADEGRID1)->nUnitGUID);
    aGuids.push_back(PutInBag(MakeItem(kPotion), 0, 0, INVPAGE_INVENTORY, g_pOther)->nUnitGUID);
    aGuids.push_back(Hold(MakeItem(kSword))->nUnitGUID);
    aGuids.push_back(PutOnGround(MakeItem(kGem))->nUnitGUID);

    static const struct { uint8_t nCmd; int nNumbers; } kMessages[] = {
        {0x18, 4}, {0x19, 1}, {0x1a, 2}, {0x1b, 2}, {0x1c, 0}, {0x1d, 2}, {0x1e, 2}, {0x1f, 4}, {0x21, 2}, {0x22, 1}, {0x23, 2}, {0x24, 1},
        {0x25, 2}, {0x28, 2}, {0x29, 2}, {0x2a, 2}, {0x2c, 1}, {0x44, 4}, {0x4c, 1}, {0x61, 0}, {0x63, 1}};
    const auto aBefore = Carried(g_pPlayer), aOther = Carried(g_pOther);
    std::mt19937 tDice(1);
    auto Dice = [&tDice](uint32_t n) { return tDice() % n; };
    int nMoved = 0;
    for (int i = 0; i < 60000; i++) {
        const auto& t = kMessages[Dice(_countof(kMessages))];
        std::vector<uint8_t> a = t.nNumbers ? Msg(t.nCmd) : Short(t.nCmd, (uint16_t)Dice(14));
        for (int n = 0; n < t.nNumbers; n++) {
            const D2UnitStrc* pHeld = Inventory::INVENTORYGetHandItem(g_pPlayer->pInventory);
            uint32_t nValue = aGuids[Dice((uint32_t)aGuids.size())];
            if (!n && pHeld && Dice(2)) {
                nValue = pHeld->nUnitGUID;
            } else if (n && Dice(8)) {
                static const uint32_t kUpTo[] = {0, 10, 4, 2};
                nValue = Dice(8) ? Dice(kUpTo[n]) : Dice(2) ? Dice(16) : tDice();
            }
            const auto aNumber = Msg(0, {nValue});
            a.insert(a.end(), aNumber.begin() + 1, aNumber.end());
        }
        if (!Dice(50)) {
            a.resize(1 + Dice(20));
        }
        const D2UnitStrc* pHeld = Inventory::INVENTORYGetHandItem(g_pPlayer->pInventory);
        Send(a);
        nMoved += pHeld != Inventory::INVENTORYGetHandItem(g_pPlayer->pInventory);
        if (Carried(g_pPlayer) != aBefore || Carried(g_pOther) != aOther) {
            char szText[80];
            snprintf(szText, sizeof(szText), "message %d, number 0x%02x: %zu items before, %zu after", i, a[0], aBefore.size(), Carried(g_pPlayer).size());
            Check(false, szText);
            return;
        }
    }
    Check(nMoved > 300, "hardly anything was moved: " + std::to_string(nMoved));
}

template <class Do>
void Case(const char* szName, const Do& fnDo) {
    fflush(stdout);
    fflush(stderr);
    const pid_t nPid = fork();
    if (nPid == 0) {
        g_nFailures = 0;
        alarm(60);
        fnDo();
        fflush(stderr);
        _exit(g_nFailures ? 1 : 0);
    }
    int nStatus = 0;
    waitpid(nPid, &nStatus, 0);
    const bool bOk = WIFEXITED(nStatus) && WEXITSTATUS(nStatus) == 0;
    const std::string sEnd = WIFSIGNALED(nStatus) ? "signal " + std::to_string(WTERMSIG(nStatus)) : "exit " + std::to_string(WEXITSTATUS(nStatus));
    printf("%s  %s%s\n", bOk ? "ok  " : "FAIL", szName, bOk ? "" : (" (" + sEnd + ")").c_str());
    g_nFailures += !bOk;
}

// A recorded game's messages, in hex, each line as it was sent: honest, so none is a fault.
int Recorded(const char* szPath) {
    FILE* pFile = fopen(szPath, "r");
    if (!pFile) {
        fprintf(stderr, "can't open %s\n", szPath);
        return 1;
    }
    char szLine[4096];
    int nLines = 0, nMessages = 0;
    while (fgets(szLine, sizeof(szLine), pFile)) {
        std::vector<char> a;
        unsigned nByte;
        for (const char* p = szLine; sscanf(p, "%2x", &nByte) == 1; p += 2) {
            a.push_back((char)nByte);
        }
        ++nLines;
        for (size_t nAt = 0; nAt < a.size();) {
            int nSize = 0;
            if (!D2Net::Game::Server::GetOutgoingPacketSizeFromTableAndVariableSize(a.data() + nAt, a.size() - nAt, &nSize) || nSize <= 0) {
                Check(false, "line " + std::to_string(nLines) + ": no whole message");
                break;
            }
            const char* szFault = PlayerMsg::FaultOf(a.data() + nAt, (uint32_t)nSize);
            Check(!szFault, "line " + std::to_string(nLines) + ": " + (szFault ? szFault : ""));
            nAt += nSize;
            ++nMessages;
        }
    }
    fclose(pFile);
    printf("%d recorded messages, %d fault(s)\n", nMessages, g_nFailures);
    return g_nFailures || !nMessages;
}

}  // namespace

int main(int argc, char** argv) {
    if (argc > 1) {
        return Recorded(argv[1]);
    }
    setenv("SDL_VIDEO_DRIVER", "dummy", 1);
    Fog::Memory::InitMemoryManagers(nullptr);
    Fog::Memory::SetPoolIdForMemoryManager(nullptr, 1);
    MakeTables();
    MakeGame();
    Case("only what no game sends is a fault", Faults);
    Case("text without an end is not read past the message", Texts);
    Case("a party action beyond the table does nothing", PartyTable);
    Case("a place from a player without a client does nothing", NoClient);
    Case("an exchange that doesn't fit changes nothing", Exchange);
    Case("a merge leaves the pointer's item alone", Merge);
    Case("a scroll that doesn't go into the book is kept", Scrolls);
    Case("what the belt can't hold is kept", IntoBelt);
    Case("an item that finds no place stays on the pointer", Cube);
    Case("an item is only transformed into something, by its owner", Organs);
    Case("nobody buys what another player carries", Shop);
    Case("an NPC without a shop buys nothing", Talker);
    Case("a trade keeps its items to itself", Trade);
    Case("a trade changes both sides in one message", Swap);
#if D2_WIFI_PLAY
    Case("less gold locks the other one's Accept in a Wi-Fi game", LessGold);
    Case("40000 mixed up trade messages in a Wi-Fi game", [] { TradeStorm(true); });
#endif
    Case("40000 mixed up trade messages lose and double nothing", [] { TradeStorm(false); });
    Case("a mercenary's items without a copy stay where they are", Hireling);
    Case("60000 mixed up item messages lose and double nothing", Mixed);
    printf("%d failure(s)\n", g_nFailures);
    fflush(stdout);
    _exit(g_nFailures ? 1 : 0);  // the made-up tables are never freed
}

#else
int main() { return 0; }
#endif
