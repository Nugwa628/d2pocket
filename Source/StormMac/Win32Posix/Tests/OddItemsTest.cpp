// Items a stranger can bring that no honest game makes. The server code is the real one, its tables are made up here. Every case is a process of its own.
#if !defined(_WIN32) && D2_BACKEND_POSIX

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

#include <new>
#include <string>
#include <vector>

#include "Source/D2Client/D2ClientStrc.h"
#include "Source/D2Client/Game/Game/SGAMEDATA.h"
#include "Source/D2Common/D2Common.h"
#include "Source/D2Common/D2InventoryStrc.h"
#include "Source/D2Common/D2Common.globals.h"
#include "Source/D2Common/D2SkillStrc.h"
#include "Source/D2Common/D2UnitStrc.h"
#include "Source/D2Common/DataTbls/DataTbls.h"
#include "Source/D2Common/DataTbls/ItemStats.h"
#include "Source/D2Common/DataTbls/ItemTbls.h"
#include "Source/D2Common/DataTbls/MonsterTbls.h"
#include "Source/D2Common/Inventory/Inventory.h"
#include "Source/D2Common/Item.h"
#include "Source/D2Common/Items/ItemMods.h"
#include "Source/D2Common/Items/Items.h"
#include "Source/D2Common/Stats/StatsEx.h"
#include "Source/D2Common/Units/Units.h"
#include "Source/D2Game/D2Game.h"
#include "Source/D2Game/D2UnknownItemRelatedStruct.h"
#include "Source/D2Game/Game/Event.h"
#include "Source/D2Game/Game/SCmd.h"
#include "Source/D2Game/Items/ItemMode.h"
#include "Source/D2Game/Items/Items/Drop.h"
#include "Source/D2Game/Player/Player.h"
#include "Source/D2Game/Player/PlayerSave.h"
#include "Source/D2Game/Unit/SUNITNPC.h"
#include "Source/D2Game/Unit/SUnitInactive.h"
#include "Source/Fog/BitBuffer.h"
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
    fflush(stderr);
    _exit(3);
}

namespace {

namespace Items = D2Common::ITEMS::Items;
namespace ItemTbls = D2Common::DATATBLS::ItemTbls;
namespace DataTbls = D2Common::DATATBLS::DataTbls;
namespace MonsterTbls = D2Common::DATATBLS::MonsterTbls;
namespace Inventory = D2Common::INVENTORY::Inventory;
namespace StatsEx = D2Common::Stats::StatsEx;
namespace SCmd = D2Game::GAME::SCmd;

constexpr int kTypes = 128, kStats = 511, kProperties = 543, kMaxLevel = 99;
constexpr int kNpc = 154;
enum ItemClass { kSword, kRune1, kRune2, kRune3, kScroll, kBook, kClasses };
constexpr eD2ItemTypes kSwordType = 30;

int g_nFailures = 0;
::SGAMEDATA* g_pGame;
D2ClientStrc* g_pClient;
D2UnitStrc* g_pPlayer;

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

    t.nTxtItemStatCostSize = kStats;
    t.pTxtItemStatCost = Zeroed<D2ItemStatCostTxt>(kStats);
    for (int i = 0; i < kStats; i++) {
        t.pTxtItemStatCost[i].stat = (uint16_t)i;
        t.pTxtItemStatCost[i].saveBits[0] = 8;
    }
    t.nTxtStatesSize = 200;
    t.pTxtStates = Zeroed<D2StatesTxt>(200);
    t.nTxtPropertiesSize = kProperties;
    t.pTxtProperties = Zeroed<D2PropertiesTxt>(kProperties);

    t.nTxtSetItemsSize = 1;
    t.pTxtSetItems = Zeroed<D2SetItemsTxt>();
    t.pTxtSetItems[0].addFunc = 2;

    t.pTxtExperience = Zeroed<D2ExperienceTxt>(kMaxLevel + 2);
    for (int nClass = 0; nClass < 7; nClass++) {
        t.pTxtExperience[0].Class[nClass] = kMaxLevel;
        for (int i = 0; i <= kMaxLevel; i++) {
            t.pTxtExperience[i + 1].Class[nClass] = i * 1000 + nClass;
        }
    }
    ItemTbls::MagicAffixesGetTableInfo()->pTable = Zeroed<D2MagicAffixTxt>();
    t.nTxtNpcSize = 1;
    t.pTxtNpc = Zeroed<D2NpcTxt>();
    t.pTxtNpc[0].npc = kNpc;
    t.pTxtNpc[0].sellMult = t.pTxtNpc[0].buyMult = t.pTxtNpc[0].repMult = 1024;

    static const struct { char aCode[5]; int nType; } kItems[kClasses] = {
        {"swo ", kSwordType}, {"r01 ", ITEMTYPE_Rune}, {"r02 ", ITEMTYPE_Rune}, {"r03 ", ITEMTYPE_Rune}, {"scr ", ITEMTYPE_Scroll}, {"boo ", ITEMTYPE_Book}};
    D2ItemsTableStrc* pItems = ItemTbls::ItemsGetSize();
    pItems->nSize = kClasses;
    pItems->pItems = Zeroed<D2ItemsTxt>(kClasses);
    t.sTxtItemsLink = Fog::Src::Excel::CreateTxtLinkStrc((char*)"test", 0);
    for (int i = 0; i < kClasses; i++) {
        memcpy(&pItems->pItems[i].dwCode, kItems[i].aCode, 4);
        pItems->pItems[i].wType = (short)kItems[i].nType;
        pItems->pItems[i].dwCost = 80;
        pItems->pItems[i].bInvWidth = pItems->pItems[i].bInvHeight = 1;
        pItems->pItems[i].bHasInv = i == kSword;
        Fog::Src::Excel::AddTxtLinkRecord(t.sTxtItemsLink, (uint32_t)pItems->pItems[i].dwCode);
    }
}

D2UnitStrc* MakeItem(int nClass, eD2ItemQuality eQuality = QUALITY_NORMAL, uint16_t nVersion = 100) {
    static uint32_t s_nGuid = 100;
    auto* p = Zeroed<D2UnitStrc>();
    p->eUnitType = UNIT_ITEM;
    p->nClassId = nClass;
    p->nUnitGUID = s_nGuid++;
    p->pPath.pStaticPath = Zeroed<D2StaticPathStrc>();
    Items::CreateDataItem(nullptr, p);
    StatsEx::AllocStatListEx(p, 0, nullptr, nullptr);
    Items::SetItemQuality(p, eQuality);
    Items::SetItemDataItemVersion(p, nVersion);
    Items::EditItemDataItemFlag(p, ITEMFLAG_IDENTIFIED, 1);
    p->pUnitData.pUnitDataItem->nItemLevel = 5;
    return p;
}

void AddStats(D2UnitStrc* pItem, int nCount) {
    auto* pList = (D2StatListExStrc*)StatsEx::AllocStatList(nullptr, 0x40, 0, UNIT_ITEM, (int)pItem->nUnitGUID);
    StatsEx::AttachStatListToUnit(pItem, pList, 1);
    // From 200 on no stat has a form of its own.
    for (int i = 0; i < nCount; i++) {
        StatsEx::SetStatValue(pList, 200 + i, 1 + i % 100, 0);
    }
}

std::vector<uint8_t> Whole(D2UnitStrc* pItem, bool bForClient = false) {
    std::vector<uint8_t> a(20000);
    a.resize((size_t)Items::SerializeItem(pItem, a.data(), a.size(), bForClient ? nullptr : (D2StatListExStrc*)1, 1, 0));
    return a;
}

void MakePlayer() {
    g_pGame = Zeroed<::SGAMEDATA>();
    g_pClient = Zeroed<D2ClientStrc>();
    g_pPlayer = Zeroed<D2UnitStrc>();
    g_pPlayer->eUnitType = UNIT_PLAYER;
    g_pPlayer->nUnitGUID = 7;
    g_pPlayer->pUnitData.pUnitDataPlayer = Zeroed<D2UnitDataPlayerStrc>();
    g_pPlayer->pUnitData.pUnitDataPlayer->pClient = g_pClient;
    g_pPlayer->pPath.pDynamicPath = Zeroed<D2DynamicPathStrc>();
    StatsEx::AllocStatListEx(g_pPlayer, 0, nullptr, nullptr);
    Inventory::CreatePlayerInventory(nullptr, g_pPlayer);
    g_pClient->pPlayer = g_pPlayer;
    g_pClient->pGame = g_pGame;
    g_pClient->fClientFlags = 1;
    g_pGame->pUnitList[UNIT_PLAYER][7] = g_pPlayer;
}

std::vector<uint8_t> LastPacket() {
    D2PacketListStrc* p = g_pClient->pPacketList;
    if (!p) {
        return {};
    }
    std::vector<uint8_t> a(p->pBytes, p->pBytes + p->nSize);
    g_pClient->pPacketList = g_pClient->pDispatchList = nullptr;
    return a;
}

// What the client makes of an item packet.
void CheckPacket(D2UnitStrc* pItem, const std::vector<uint8_t>& a, size_t nHeader, const std::string& sWhat) {
    Check(a.size() > nHeader + 10 && a.size() <= 0xfc && a[2] == a.size(), sWhat + ": the packet has " + std::to_string(a.size()) + " bytes");
    if (a.size() <= nHeader) {
        return;
    }
    D2UnitDataItemDetailsStrc tDetails;
    Items::ExtractItemDetails((uint8_t*)a.data() + nHeader, a.size() - nHeader, 0, &tDetails);
    Check((int)tDetails.classId == pItem->nClassId, sWhat + ": the client sees another item");
    D2UnitStrc* pSeen = MakeItem(pItem->nClassId);
    AddStats(pSeen, 0);
    int nBad = 0;
    Items::LoadFromSaveData(pSeen, (uint8_t*)a.data() + nHeader, a.size() - nHeader, 0, nullptr, 0x60, &nBad);
    Check(!nBad, sWhat + ": the client can't read it");
    const bool bKnown = Items::GetItemDataD2ItemFlag(pSeen) & ITEMFLAG_IDENTIFIED;
    const bool bFits = Whole(pItem, true).size() + nHeader <= 0xfc;
    Check(bKnown == bFits, sWhat + (bFits ? ": sent without its properties" : ": sent as if whole"));
    Check(StatsEx::StatsGetCurrentStat(pSeen, 200, 0) == (bFits ? 1 : 0), sWhat + ": other properties");
}

void SendSizes(bool bWorn) {
    const size_t nHeader = bWorn ? 0xd : 8;
    size_t nLargest = 0;
    for (int nStats = 1; nStats <= 300; nStats += nStats > 100 && nStats < 120 ? 1 : 7) {
        D2UnitStrc* pItem = MakeItem(kSword);
        AddStats(pItem, nStats);
        const auto aBefore = Whole(pItem);
        const auto eFlags = Items::GetItemDataD2ItemFlag(pItem);
        if (bWorn) {
            SCmd::SendItemEquip(g_pClient, g_pPlayer, pItem, 0);
        } else {
            SCmd::SendItemAddToGround(g_pClient, pItem, 0);
        }
        CheckPacket(pItem, LastPacket(), nHeader, std::to_string(nStats) + " properties");
        Check(Items::GetItemDataD2ItemFlag(pItem) == eFlags && Whole(pItem) == aBefore, "the item itself changed");
        nLargest = std::max(nLargest, aBefore.size());
    }
    Check(nLargest > 600, "no large item was sent");
}

// A socketed item too large to send: its runes are sent after it.
void SendSocketed() {
    D2UnitStrc* pItem = MakeItem(kSword);
    AddStats(pItem, 250);
    Inventory::CreatePlayerInventory(nullptr, pItem);
    D2UnitStrc* pRune = MakeItem(kRune1);
    Inventory::PutItemInInventory(pItem->pInventory, pRune, 1);
    SCmd::SendItemAddToGround(g_pClient, pItem, 0);
    const auto a = LastPacket();
    Check(a.size() > 12 && a[2] < a.size(), "only one packet");
    if (a.size() > 12 && a[2] < a.size()) {
        const uint8_t* pSecond = a.data() + a[2];
        int32_t nGuid;
        memcpy(&nGuid, pSecond + 4, 4);
        Check(pSecond[0] == 0x9d && pSecond[2] == a.size() - a[2] && nGuid == (int)pRune->nUnitGUID, "the rune isn't sent");
    }
}

std::vector<uint8_t> NamedItem(eD2ItemFlag eFlag, const std::string& sName, uint32_t nMore) {
    std::vector<uint8_t> a(256);
    D2BitBufferStrc t;
    Fog::BitBuffer::InitBitBuffer(&t, a.data(), (uint32_t)a.size());
    const bool bCompact = nMore & ITEMFLAG_COMPACT;
    auto Put = [&t](uint32_t n, int nBits) { Fog::BitBuffer::WriteValueToBitBuffer(&t, n, nBits); };
    Put(0x4d4a, 16);
    Put(eFlag | nMore | ITEMFLAG_IDENTIFIED, 32);
    Put(100, 10);
    Put(0, 3);
    Put(0, 15);
    if (!bCompact) {
        uint32_t nCode;
        memcpy(&nCode, "swo ", 4);
        Put(nCode, 32);
        Put(0, 3);
        Put(0x1234, 32);
        Put(5, 7);
        Put(QUALITY_NORMAL, 4);
        Put(0, 2);
    }
    if (eFlag == ITEMFLAG_BODYPART) {
        Put(2, 3);
        Put(42, 7);
    }
    for (char c : sName) {
        Put((uint32_t)c, 7);
    }
    Put(0, 7);
    Put(0, 1);
    if (!bCompact) {
        Put(200, 9);
        Put(77, 8);
        Put(0x1ff, 9);
    }
    a.resize(Fog::BitBuffer::GetNextPositon(&t));
    return a;
}

void LoadName(eD2ItemFlag eFlag, uint32_t nMore, const std::string& sName) {
    auto a = NamedItem(eFlag, sName, nMore);
    D2UnitStrc* pItem = MakeItem(kSword);
    D2UnitDataItemStrc* pData = pItem->pUnitData.pUnitDataItem;
    memset(&pData->sInvNode, 0x55, sizeof(pData->sInvNode));
    pData->wRuneWordIndex = 0x5555;
    int nBad = 1;
    const int32_t nRead = Items::LoadFromSaveData(pItem, a.data(), a.size(), 1, nullptr, 0x60, &nBad);
    Check(!nBad, "refused");
    Check(nRead == (int)a.size(), "read " + std::to_string(nRead) + " of " + std::to_string(a.size()) + " bytes");
    Check(std::string(pData->szPlayerName, strnlen(pData->szPlayerName, 16)) == sName.substr(0, 15), "another name");
    const uint8_t* pNode = (const uint8_t*)&pData->sInvNode;
    Check(pData->wRuneWordIndex == 0x5555 && pNode[0] == 0x55 && pNode[sizeof(pData->sInvNode) - 1] == 0x55, "written past the name");
    if (!(nMore & ITEMFLAG_COMPACT)) {
        Check(StatsEx::StatsGetCurrentStat(pItem, 200, 0) == 77, "what follows the name is lost");
    }
}

void Names(size_t nLength) {
    const std::string sName = std::string("Abcdefghijklmnopqrstuvwxyz0123456789ABCDEFGHIJ").substr(0, nLength);
    LoadName(ITEMFLAG_BODYPART, ITEMFLAG_COMPACT, sName);
    LoadName(ITEMFLAG_BODYPART, 0, sName);
    LoadName(ITEMFLAG_PLAYERNAME, 0, sName);
}

// An ear in a save from before version 0x60; its name is copied on as a string.
void OldNames(size_t nLength) {
    const std::string sName = std::string("Abcdefghijklmnopqrstuvwxyz").substr(0, nLength);
    for (bool bFirstForm : {false, true}) {
        uint8_t a[0x40] = {};
        D2BitBufferStrc t;
        Fog::BitBuffer::InitBitBuffer(&t, a, sizeof(a));
        auto Put = [&t](uint32_t n, int nBits) { Fog::BitBuffer::WriteValueToBitBuffer(&t, n, nBits); };
        Put(ITEMFLAG_BODYPART | (bFirstForm ? 0 : ITEMFLAG_100000 | ITEMFLAG_COMPACT), 32);
        const std::vector<int> aFields = bFirstForm ? std::vector<int>{5, 10, 3, 5, 3, 10, 8, 8} : std::vector<int>{10, 5, 3, 5, 3, 8, 3, 8};
        for (int nBits : aFields) {
            Put(1, nBits);
        }
        for (char c : sName) {
            Put((uint32_t)c, 7);
        }
        D2UnknownItemRelatedStruct tRecord;
        D2Game::PLAYER::PlayerSave::ParseItemFromBuffer(&tRecord, (char*)a);
        const std::string sRead(tRecord.szCustomName, strnlen(tRecord.szCustomName, sizeof(tRecord.szCustomName)));
        Check(sRead == sName.substr(0, 15), "the name is " + std::to_string(sRead.size()) + " letters without an end");
    }
}

D2UnitStrc* SocketedSword(int nRunes) {
    D2UnitStrc* pItem = MakeItem(kSword);
    Inventory::CreatePlayerInventory(nullptr, pItem);
    Items::EditItemDataItemFlag(pItem, ITEMFLAG_SOCKETED, 1);
    StatsEx::SetUnitStat(pItem, UNITSTAT_item_numsockets, nRunes, 0);
    for (int i = 0; i < nRunes; i++) {
        Inventory::PutItemInInventory(pItem->pInventory, MakeItem(kRune1 + i % 3), 1);
    }
    return pItem;
}

void Runewords() {
    D2RunesTxtTableStrc* pTable = ItemTbls::GetRuneTableSize();
    auto* pRows = Zeroed<D2RuneTableStrc>(2);
    pTable->nSize = 2;
    pTable->pTable = (D2RunesTxt*)pRows;
    for (int i = 0; i < 2; i++) {
        pRows[i].completed = 1;
        pRows[i].itype1 = kSwordType;
        for (int n = 0; n < (i ? 6 : 3); n++) {
            (&pRows[i].rune1)[n] = kRune1 + n % 3;
        }
    }
    Check(Items::CalcRunewordByItem(SocketedSword(3)) == &pRows[0], "three runes make another word");
    Check(Items::CalcRunewordByItem(SocketedSword(6)) == &pRows[1], "six runes make another word");
    Check(!Items::CalcRunewordByItem(SocketedSword(2)), "two runes make a word");
    for (int n = 7; n < 40; n += 8) {
        Check(!Items::CalcRunewordByItem(SocketedSword(n)), std::to_string(n) + " runes make a word");
    }
}

void Properties() {
    D2SetsTxtFStrc tProperty = {0, 0, 10, 10};
    D2UnitStrc* pGood = MakeItem(kSword, QUALITY_NORMAL, 0);
    const auto aBare = Whole(pGood);
    int nWorking = 0;
    for (int i = 0; i < kProperties; i++) {
        if (i > 20 && i < 244) {
            continue;
        }
        tProperty.fcode = i;
        D2UnitStrc* pItem = MakeItem(kSword, QUALITY_NORMAL, 0);
        const auto aBefore = Whole(pItem);
        D2Common::ITEMS::ItemMods::ApplyRunewordProperties(pItem, &tProperty, 0);
        const bool bChanged = Whole(pItem).size() != aBefore.size();
        nWorking += bChanged && i < 244;
        Check(i < 244 || !bChanged, "property " + std::to_string(i) + " did something");
    }
    Check(nWorking > 3, "the known properties no longer work");
}

void SetPieces() {
    D2UnitStrc* pItem = MakeItem(kSword, QUALITY_SET);
    auto* pList = (D2StatListExStrc*)StatsEx::AllocStatList(nullptr, 0x40, 0, UNIT_ITEM, 1);
    StatsEx::SetState(pList, 0xa5);
    StatsEx::SetStatValue(pList, 200, 9, 0);
    StatsEx::AttachStatListToUnit(pItem, pList, 1);
    auto Bonus = [&] { return StatsEx::StatsGetCurrentStat(pItem, 200, 0); };
    for (uint32_t nMask : {0u, 3u, 1u, 3u, 0u, 0x40u, 7u, 0xffu}) {
        Check(D2Common::UpdateSetItemStates(pItem, nMask), "no set item");
        Check(Bonus() == (nMask == 3 || nMask == 7 ? 9 : 0), "another bonus with pieces " + std::to_string(nMask));
    }
}

void Prices() {
    D2UnitStrc* pBook = MakeItem(kBook);
    Items::SetMagicSuffix(pBook, 31, 0);
    StatsEx::SetUnitStat(pBook, UNITSTAT_quantity, 20, 0);
    for (int nKind : {0, 1, 3}) {
        const int n = Items::CalcTransactionCost(g_pPlayer, pBook, 0, nullptr, kNpc, nKind);
        Check(n >= 0 && n <= 80, "a book of no kind costs " + std::to_string(n));
    }
    MonsterTbls::sgtDataTable.pTxtNpc[0].maxBuy[2] = 70;
    Check(Items::CalcTransactionCost(g_pPlayer, MakeItem(kSword), 3, nullptr, kNpc, 1) == 70, "a fourth difficulty has another highest price");
    Check(Items::CalcTransactionCost(g_pPlayer, MakeItem(kSword), 0, nullptr, kNpc, 0) == 80, "a sword costs something else");
}

void Levels() {
    for (int nClass = -1; nClass < 9; nClass++) {
        const int nColumn = nClass < 0 || nClass >= 7 ? 0 : nClass;
        for (int nLevel : {0, 1, 50, 98, 99, 100, 127, 5000}) {
            const uint32_t nWant = (uint32_t)(std::min(nLevel, kMaxLevel) * 1000 + nColumn);
            Check(DataTbls::ExperienceGetLineLevel(nClass, nLevel) == nWant, "level " + std::to_string(nLevel));
        }
    }
}

// An item left on the ground while everyone is elsewhere.
void OnGround() {
    auto* pLevel = Zeroed<D2DrlgLevelStrc>();
    pLevel->eD2LevelId = 1;
    auto* pRoomEx = Zeroed<D2RoomExStrc>();
    pRoomEx->pLevel = pLevel;
    auto* pRoom = Zeroed<D2RoomStrc>();
    pRoom->pRoomEx = pRoomEx;
    auto& t = MonsterTbls::sgtDataTable;
    t.nTxtLevelsSize = 2;
    t.pTxtLevelDefs = Zeroed<D2LevelDefsTxt>(2);
    for (int nStats : {5, 250, 300}) {
        D2UnitStrc* pItem = MakeItem(kSword);
        AddStats(pItem, nStats);
        Inventory::CreatePlayerInventory(nullptr, pItem);
        for (int i = 0; i < 6 && nStats > 250; i++) {
            D2UnitStrc* pRune = MakeItem(kRune1);
            AddStats(pRune, 200);
            Inventory::PutItemInInventory(pItem->pInventory, pRune, 1);
        }
        pItem->pPath.pStaticPath->pRoom = pRoom;
        const auto aWhole = Whole(pItem);
        D2Game::UNIT::SUnitInactive::SaveOrFreeUnit(g_pGame, pItem);
        const D2InactiveItemRecordStrc* pKept = g_pGame->pInactiveUnitList[0] ? g_pGame->pInactiveUnitList[0]->pInactiveItems : nullptr;
        Check(pKept && (uint16_t)pKept->nItemDataSize == aWhole.size() && !memcmp(pKept->itemData, aWhole.data(), aWhole.size()),
              "an item of " + std::to_string(aWhole.size()) + " bytes is lost");
    }
}

void SellScroll(int nClass) {
    auto* pNpc = Zeroed<D2UnitStrc>();
    pNpc->eUnitType = UNIT_MONSTER;
    pNpc->nClassId = kNpc;
    pNpc->nUnitGUID = 9;
    Inventory::CreatePlayerInventory(nullptr, pNpc);
    g_pGame->pUnitList[UNIT_MONSTER][9] = pNpc;
    g_pGame->pNpcControl = Zeroed<D2GameNpcControlStrc>();
    g_pGame->pNpcControl->pNpc = Zeroed<D2GameNpcArrayStrc>();
    g_pGame->pNpcControl->pNpc->pNpc[0].nMonStatsId = kNpc;
    g_pPlayer->uSideData.pServerSide.bInteracting = 1;
    g_pPlayer->uSideData.pServerSide.dwInteractGUID = 9;
    g_pPlayer->uSideData.pServerSide.dwInteractType = UNIT_MONSTER;

    D2UnitStrc* pItem = MakeItem(nClass);
    Items::SetMagicSuffix(pItem, 31, 0);
    Items::EditItemDataItemFlag(pItem, ITEMFLAG_PLAYERNAME, 1);  // the shop doesn't offer it again
    g_pGame->pUnitList[3][pItem->nUnitGUID & 0x7f] = pItem;
    Inventory::SetCursorItem(g_pPlayer->pInventory, pItem);
    D2Game::UNIT::SUNITNPC::SellItem(g_pGame, g_pPlayer, 9, (int)pItem->nUnitGUID, 0, 0);
    Check(!LastPacket().empty(), "the player isn't told");
}

// The copy a trade, a mercenary or a corpse makes of an item with full sockets. From 326 on some properties are stored in pairs.
void Copies() {
    g_pGame->bExpansion = 1;
    D2Game::GAME::Event::AllocTimerQueue(g_pGame);
    ((uint32_t*)MonsterTbls::sgtDataTable.pTxtItemTypesUnknown)[ITEMTYPE_Rune * kTypes / 32 + ITEMTYPE_SocketFiller / 32] |= 1u << (ITEMTYPE_SocketFiller % 32);
    ItemTbls::ItemsGetSize()->pItems[kSword].bGemSockets = 6;
    ItemTbls::ItemsGetSize()->pItems[kSword].bInvWidth = 2;
    ItemTbls::ItemsGetSize()->pItems[kSword].bInvHeight = 3;
    auto& tType = MonsterTbls::sgtDataTable.pTxtItemTypes[kSwordType];
    tType.maxsock1 = tType.maxsock25 = tType.maxsock40 = 6;
    for (int nRunes : {0, 1, 6}) {
        D2UnitStrc* pItem = MakeItem(kSword);
        AddStats(pItem, 120);
        Items::EditItemDataItemFlag(pItem, ITEMFLAG_SOCKETED, 1);
        StatsEx::SetUnitStat(pItem, UNITSTAT_item_numsockets, 6, 0);
        Inventory::CreatePlayerInventory(nullptr, pItem);
        for (int i = 0; i < nRunes; i++) {
            D2UnitStrc* pRune = MakeItem(kRune1);
            AddStats(pRune, 120);
            Inventory::PutItemInInventory(pItem->pInventory, pRune, 1);
        }
        const auto aWhole = Whole(pItem);
        D2UnitStrc* pCopy = D2Game::ITEMS::Items::Drop::DuplicateFromSerializedData(g_pGame, pItem, nullptr, 1);
        const std::string sWhat = "an item of " + std::to_string(aWhole.size()) + " bytes";
        Check(pCopy, sWhat + " has no copy");
        Check(pCopy && StatsEx::StatsGetCurrentStat(pCopy, 319, 0) == StatsEx::StatsGetCurrentStat(pItem, 319, 0), sWhat + ": other properties in the copy");
        int nFound = 0;
        for (D2UnitStrc* p = pCopy && pCopy->pInventory ? Inventory::GetFirstItem(pCopy->pInventory) : nullptr; p; p = Inventory::GetNextItem(p)) {
            ++nFound;
        }
        Check(nFound == nRunes, sWhat + ": " + std::to_string(nFound) + " runes in the copy");
    }
}

// Worn while the player is only a body: the item stays without an owner for its properties.
void WornByABody() {
    D2UnitStrc* pItem = MakeItem(kSword);
    pItem->eAnimMode.eItemMode = eD2ItemAnimMode_ns::Equipment;
    Inventory::GetItemAtBodyLoc(g_pPlayer->pInventory, pItem, BODYLOC_R_ARM);
    g_pPlayer->pSkillsList = Zeroed<D2SkillListStrc>();
    for (eD2UnitStat eStat : {UNITSTAT_strength, UNITSTAT_dexterity, UNITSTAT_level}) {
        StatsEx::SetUnitStat(g_pPlayer, eStat, 50, 0);
    }
    D2Common::DATATBLS::ItemStats::SetState(g_pPlayer, STATE_playerbody, 1);
    alarm(10);
    D2Game::ITEMS::ItemMode::RecalcEquippedItemStates(g_pGame, g_pPlayer, 0);
    Check(Inventory::GetItemByGridOffset(g_pPlayer->pInventory, BODYLOC_R_ARM) == pItem, "the item isn't worn");
}

void ReadScroll() {
    auto& tTxt = ItemTbls::ItemsGetSize()->pItems[kScroll];
    tTxt.dwPSpell = 1;  // identify
    D2UnitStrc* pScroll = MakeItem(kScroll);
    D2UnitStrc* pItem = MakeItem(kSword);
    Items::SetMagicSuffix(pScroll, 31, 0);
    Items::EditItemDataItemFlag(pScroll, ITEMFLAG_CURSOR, 1);
    Items::EditItemDataItemFlag(pItem, ITEMFLAG_IDENTIFIED, 0);
    for (D2UnitStrc* p : {pScroll, pItem}) {
        g_pGame->pUnitList[3][p->nUnitGUID & 0x7f] = p;
        p->eAnimMode.eItemMode = eD2ItemAnimMode_ns::Container;
        Inventory::GetItemAtBodyLoc(g_pPlayer->pInventory, p, p == pItem ? BODYLOC_R_ARM : BODYLOC_L_ARM);
    }
    g_pPlayer->pSkillsList = Zeroed<D2SkillListStrc>();
    BOOL bResult = 0;
    D2Game::ITEMS::ItemMode::UseItemOnItem(g_pGame, g_pPlayer, (int)pItem->nUnitGUID, (int)pScroll->nUnitGUID, &bResult);
    Check(Items::CheckItemFlag(pItem, ITEMFLAG_IDENTIFIED, 0, (char*)"test"), "the scroll wasn't read");
}

// An expansion item among the first items of a classic character.
void FirstItems() {
    g_pGame->bExpansion = 0;
    ItemTbls::ItemsGetSize()->pItems[kSword].wVersion = 100;
    for (uint8_t nBodyLoc : {0, 4}) {
        D2CharItemStrc tItem{};
        memcpy(&tItem.dwItemCode, "swo ", 4);
        tItem.nBodyLoc = (decltype(tItem.nBodyLoc))nBodyLoc;
        tItem.nItemCount = 1;
        D2Game::PLAYER::Player::CreateStarterItems(g_pGame, g_pPlayer, nullptr, 0, &tItem);
    }
    Check(!Inventory::GetFirstItem(g_pPlayer->pInventory), "the item was made after all");
}

template <class Do>
void Case(const char* szName, const Do& fnDo) {
    fflush(stdout);
    fflush(stderr);
    const pid_t nPid = fork();
    if (nPid == 0) {
        g_nFailures = 0;
        alarm(20);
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

}  // namespace

int main() {
    setenv("SDL_VIDEO_DRIVER", "dummy", 1);
    Fog::Memory::InitMemoryManagers(nullptr);
    Fog::Memory::SetPoolIdForMemoryManager(nullptr, 1);
    MakeTables();
    MakePlayer();
    Case("items on the ground of every size are sent readable", [] { SendSizes(false); });
    Case("worn items of every size are sent readable", [] { SendSizes(true); });
    Case("the runes in an item too large to send are sent", [] { SendSocketed(); });
    Case("a name of 15 letters is kept", [] { Names(15); });
    Case("a name of 16 letters stays in its place", [] { Names(16); });
    Case("a name of 46 letters stays in its place", [] { Names(46); });
    Case("a name of 15 letters in an old save is kept", [] { OldNames(15); });
    Case("a name of 16 letters in an old save has an end", [] { OldNames(16); });
    Case("a name of 26 letters in an old save has an end", [] { OldNames(26); });
    Case("an item with more than six runes is no runeword", [] { Runewords(); });
    Case("a property the old table hasn't does nothing", [] { Properties(); });
    Case("a set item with no piece worn gives no bonus", [] { SetPieces(); });
    Case("a book of no kind and a fourth difficulty have a price", [] { Prices(); });
    Case("a level above the highest needs the highest one's experience", [] { Levels(); });
    Case("an item left on the ground is kept whole", [] { OnGround(); });
    Case("a scroll of no kind can be sold", [] { SellScroll(kScroll); });
    Case("a book of no kind can be sold", [] { SellScroll(kBook); });
    Case("an item with full sockets can be copied", [] { Copies(); });
    Case("an item worn by a body is looked at once", [] { WornByABody(); });
    Case("a scroll of no kind can be read", [] { ReadScroll(); });
    Case("a first item that can't be made is left out", [] { FirstItems(); });
    printf("%d failure(s)\n", g_nFailures);
    fflush(stdout);
    _exit(g_nFailures ? 1 : 0);  // the made-up tables are never freed
}

#else
int main() { return 0; }
#endif
