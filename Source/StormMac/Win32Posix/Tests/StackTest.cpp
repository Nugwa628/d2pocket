// The stacks of the shared stash (SharedStacks.h) with the game's tables.
#include <stdio.h>

#if !defined(D2_STACK_TEST_LINKED)

int main() {
    printf("SKIP: not linked\n");
    return 0;
}

#else

#include <stdlib.h>
#include <string.h>

#include <algorithm>
#include <set>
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
#include "Source/D2Common/Stats/StatsEx.h"
#include "Source/D2Common/Txt/Cube.h"
#include "Source/D2Common/Units/Units.h"
#include "Source/D2Game/Game/Clients.h"
#include "Source/D2Game/Game/Server.h"
#include "Source/D2Game/Items/ItemMode.h"
#include "Source/D2Game/Items/Items/Drop.h"
#include "Source/D2Game/Player/SharedStacks.h"
#include "Source/D2Game/Unit/Item.h"
#include "Source/D2Game/Unit/SUnit.h"
#include "Source/D2Headers/D2UnitAccess.h"
#include "Source/D2Hell/D2Hell.h"
#include "Source/D2Lang/D2Lang.h"
#include "Source/D2Net/D2Net.h"
#include "Source/Fog/Fog.h"
#include "Source/Storm/Storm.h"
#include "Source/globals/globals.h"

namespace D2Win::Src::D2WinArchive {
extern D2FogArchiveStrc* MPQ_d2data;
extern D2FogArchiveStrc* MPQ_patch_d2;
extern D2FogArchiveStrc* MPQ_d2exp;
}  // namespace D2Win::Src::D2WinArchive

namespace {

namespace Stacks = D2Game::PLAYER::SharedStacks;

int g_nChecks = 0;
int g_nFailures = 0;

void Check(bool bOk, const char* szExpr, int nLine, const char* szNote = nullptr) {
    ++g_nChecks;
    if (!bOk && ++g_nFailures <= 50) {
        if (szNote) {
            fprintf(stderr, "FAIL line %d: %s (%s)\n", nLine, szExpr, szNote);
        } else {
            fprintf(stderr, "FAIL line %d: %s\n", nLine, szExpr);
        }
    }
}

#define CHECK(x) Check((x), #x, __LINE__)
#define CHECK_MSG(x, msg) Check((x), #x, __LINE__, (msg))

uint32_t PackCode(const char* szCode) {
    uint8_t a[4] = {' ', ' ', ' ', ' '};
    for (int i = 0; i < 4 && szCode[i] != '\0'; ++i) {
        a[i] = static_cast<uint8_t>(szCode[i]);
    }
    return static_cast<uint32_t>(a[0]) | (static_cast<uint32_t>(a[1]) << 8) | (static_cast<uint32_t>(a[2]) << 16) |
           (static_cast<uint32_t>(a[3]) << 24);
}

StashFile::Code MakeCode(const char* szCode) {
    StashFile::Code t = {' ', ' ', ' ', ' '};
    for (int i = 0; i < 4 && szCode[i] != '\0'; ++i) {
        t[i] = szCode[i];
    }
    return t;
}

std::string CodeStr(StashFile::Code tCode) {
    char aBuf[32];
    snprintf(aBuf, sizeof(aBuf), "%02x%02x%02x%02x(%c%c%c%c)",
             static_cast<unsigned>(static_cast<uint8_t>(tCode[0])),
             static_cast<unsigned>(static_cast<uint8_t>(tCode[1])),
             static_cast<unsigned>(static_cast<uint8_t>(tCode[2])),
             static_cast<unsigned>(static_cast<uint8_t>(tCode[3])),
             (static_cast<uint8_t>(tCode[0]) >= 0x20 && static_cast<uint8_t>(tCode[0]) < 0x7f) ? tCode[0] : '?',
             (static_cast<uint8_t>(tCode[1]) >= 0x20 && static_cast<uint8_t>(tCode[1]) < 0x7f) ? tCode[1] : '?',
             (static_cast<uint8_t>(tCode[2]) >= 0x20 && static_cast<uint8_t>(tCode[2]) < 0x7f) ? tCode[2] : '?',
             (static_cast<uint8_t>(tCode[3]) >= 0x20 && static_cast<uint8_t>(tCode[3]) < 0x7f) ? tCode[3] : '?');
    return aBuf;
}

int32_t FindClassId(const char* szCode) {
    return D2Common::DATATBLS::ItemTbls::ItemsConvertItemCodeToItemClassId(PackCode(szCode));
}

bool SerializeForSave(D2UnitStrc* pItem, std::vector<uint8_t>* paOut) {
    uint8_t aBuf[1024] = {};
    const int32_t nLen =
        D2Common::ITEMS::Items::SerializeItem(pItem, aBuf, sizeof(aBuf), reinterpret_cast<D2StatListExStrc*>(1), 1, 0);
    if (nLen <= 0 || static_cast<size_t>(nLen) > sizeof(aBuf)) {
        return false;
    }
    paOut->assign(aBuf, aBuf + nLen);
    return true;
}

int CountGameItemUnits(::SGAMEDATA* pGame) {
    int nCount = 0;
    for (int i = 0; i < 128; ++i) {
        for (D2UnitStrc* p = pGame->pUnitList[3][i]; p; p = p->pListNext) {
            ++nCount;
        }
    }
    return nCount;
}

std::vector<D2UnitStrc*> ItemsOnPage(D2UnitStrc* pPlayer, eInventoryPage ePage) {
    std::vector<D2UnitStrc*> aOut;
    if (!pPlayer || !pPlayer->pInventory) {
        return aOut;
    }
    for (D2UnitStrc* pNode = D2Common::INVENTORY::Inventory::GetFirstItem(pPlayer->pInventory); pNode;
         pNode = D2Common::INVENTORY::Inventory::GetNextItem(pNode)) {
        D2UnitStrc* pItem = D2Common::INVENTORY::Inventory::GetCarriedItem(pNode);
        if (pItem && UnitGetType(pItem) == UNIT_ITEM && UnitGetMode(pItem) == eD2ItemAnimMode_ns::Container &&
            D2Common::ITEMS::Items::GetContainingInventoryPage(pItem) == ePage) {
            aOut.push_back(pItem);
        }
    }
    return aOut;
}

void ClearPage(::SGAMEDATA* pGame, D2UnitStrc* pPlayer, eInventoryPage ePage) {
    for (D2UnitStrc* pItem : ItemsOnPage(pPlayer, ePage)) {
        D2Game::ITEMS::ItemMode::RemoveItemFromCurrentLocation(pGame, pPlayer, pItem);
    }
}

void ClearCursor(::SGAMEDATA* pGame, D2UnitStrc* pPlayer) {
    if (D2UnitStrc* pCursor = D2Common::INVENTORY::Inventory::INVENTORYGetHandItem(pPlayer->pInventory)) {
        D2Game::ITEMS::ItemMode::RemoveItemFromCurrentLocation(pGame, pPlayer, pCursor);
    }
}

bool PutUnitOnPage(::SGAMEDATA* pGame, D2UnitStrc* pPlayer, D2UnitStrc* pItem, eInventoryPage ePage) {
    D2InventoryStrc* pInv = pPlayer->pInventory;
    const int32_t nInvRec = D2Common::Units::GetInventoryRecordId(pPlayer, ePage, pGame->bExpansion);
    if (!D2Common::INVENTORY::Inventory::AutoPlaceItemInGrid(pInv, pItem, nInvRec, 0, ePage, __FILE__, __LINE__)) {
        return false;
    }
    if (!D2Common::INVENTORY::Inventory::PutItemInInventory(pInv, pItem, 1)) {
        return false;
    }
    D2Common::ITEMS::Items::SetItemDataPage(pItem, ePage);
    D2Common::Units::ChangeAnimMode(pItem, eD2ItemAnimMode_ns::Container);
    return true;
}

D2UnitStrc* SpawnFoundItem(::SGAMEDATA* pGame, D2UnitStrc* pPlayer, int32_t nClassId, int32_t nIlvl, uint16_t wVersion,
                           eD2ItemQuality eQuality, bool bClearNew = true) {
    D2ItemGenContextStrc tCtx = {};
    tCtx.pGame = pGame;
    tCtx.pUnit = pPlayer;
    tCtx.nItemClassid = nClassId;
    tCtx.wItemFormat = wVersion;
    tCtx.dwMode = eD2ItemAnimMode_ns::Cursor;
    tCtx.usually_one = 1;
    tCtx.nItemLevel = nIlvl;
    tCtx.eQuality = eQuality;
    D2UnitStrc* pItem = D2Game::ITEMS::Items::Drop::CreateItemInstance(pGame, &tCtx, 0);
    if (pItem && bClearNew) {
        D2Common::ITEMS::Items::EditItemDataItemFlag(pItem, ITEMFLAG_NEW, 0);
    }
    return pItem;
}

D2UnitStrc* FailMake(::SGAMEDATA*, D2UnitStrc*, uint16_t) { return nullptr; }

struct TestEnv {
    std::vector<D2FogArchiveStrc*> aArchives;
    ::SGAMEDATA* pGame = nullptr;
    D2ClientStrc* pClient = nullptr;
    D2UnitStrc* pPlayer = nullptr;
    uint32_t nGameToken = 0;
    uint32_t nClientId = 0x7b00;
    bool bMedian = false;

    bool Init(const char* szDataDir, const char* szExtra) {
        setenv("D2_MPQ_DIR", szDataDir, 1);
        struct ArchiveSpec {
            const char* szName;
            int32_t nPriority;
            bool bRequired;
        };
        const ArchiveSpec aBase[] = {
            {"d2data.mpq", 1000, true},
            {"d2exp.mpq", 3000, true},
            {"patch_d2.mpq", 5000, false},
        };
        for (const ArchiveSpec& tSpec : aBase) {
            D2FogArchiveStrc* pArch = D2Hell::ArchiveLoadMPQ(const_cast<char*>(tSpec.szName), 0, nullptr, tSpec.nPriority);
            if (!pArch && tSpec.bRequired) {
                fprintf(stderr, "FAIL: could not open %s from %s\n", tSpec.szName, szDataDir);
                return false;
            }
            if (pArch) {
                aArchives.push_back(pArch);
            }
            if (strcmp(tSpec.szName, "d2data.mpq") == 0) {
                D2Win::Src::D2WinArchive::MPQ_d2data = pArch;
            } else if (strcmp(tSpec.szName, "d2exp.mpq") == 0) {
                D2Win::Src::D2WinArchive::MPQ_d2exp = pArch;
            } else if (strcmp(tSpec.szName, "patch_d2.mpq") == 0) {
                D2Win::Src::D2WinArchive::MPQ_patch_d2 = pArch;
            }
        }
        if (szExtra && *szExtra) {
            std::string sAll = szExtra;
            size_t nStart = 0;
            int32_t nPrio = 6000;
            while (nStart <= sAll.size()) {
                size_t nEnd = sAll.find(':', nStart);
                if (nEnd == std::string::npos) {
                    nEnd = sAll.size();
                }
                if (nEnd > nStart) {
                    std::string sPath = sAll.substr(nStart, nEnd - nStart);
                    D2FogArchiveStrc* pArch = D2Hell::ArchiveLoadMPQ(const_cast<char*>(sPath.c_str()), 0, nullptr, nPrio++);
                    if (!pArch) {
                        fprintf(stderr, "FAIL: could not open extra archive %s\n", sPath.c_str());
                        return false;
                    }
                    aArchives.push_back(pArch);
                }
                nStart = nEnd + 1;
            }
        }

        Fog::Memory::InitMemoryManagers(nullptr);
        Fog::Memory::SetPoolIdForMemoryManager(nullptr, 1);
        D2Common::DATATBLS::DataTbls::SgtDataTableSetupIfUseTxt(1);
        const BOOL bExp = Fog::D2CheckExpansionGame();
        if (!D2Lang::StrTable::strtable::TablesLoadStrings(nullptr, nullptr, bExp)) {
            fprintf(stderr, "FAIL: TablesLoadStrings\n");
            return false;
        }
        D2Common::DATATBLS::DataTbls::InitTxtFiles(nullptr, 0, 1);

        static TSExportTableSync<::SGAMEDATA, HSGAMEDATA__*, HSGAMEDATALOCK__*, CCritSect, 0> s_tGameState;
        static int s_nInitState = 0;
        D2Net::Game::Server::QServerCreateAndInit(CONNECTIONTYPE_SINGLEPLAYER, GAMETYPE_SINGLEPLAYER_UNCAPPED);
        D2Game::GAME::Server::QServerSetGlobalInstance(&s_tGameState, &s_nInitState);
        D2Game::GAME::Server::QServerInitServerState();

        char szName[] = "stacktest";
        char szEmpty[] = "";
        uint16_t nServerToken = 0;
        const uint32_t nFlags = static_cast<uint32_t>(ARENAFLAG_Expansion) | 0x04u;
        if (!D2Game::GAME::Server::CreateBattleNetGame(szName, szEmpty, szEmpty, static_cast<eD2ArenaFlags>(nFlags), 0, 0, 0,
                                                       &nServerToken)) {
            fprintf(stderr, "FAIL: CreateBattleNetGame\n");
            return false;
        }
        nGameToken = D2Game::GAME::Server::QServerFindGameTokenByName(szName);
        pGame = D2Game::GAME::Server::QServerFindAndLockGame(nGameToken);
        if (!pGame) {
            fprintf(stderr, "FAIL: QServerFindAndLockGame\n");
            return false;
        }
        D2Common::Seed::InitSeedParam666(&pGame->pInitSeed, 0x123456);

        char szChar[] = "Tester";
        char szAcct[] = "test";
        pClient = D2Game::GAME::Clients::CreateClient(pGame, nClientId, 0, szChar, szAcct, 0, 0, 0, 0);
        if (!pClient) {
            fprintf(stderr, "FAIL: CreateClient\n");
            return false;
        }
        D2Game::GAME::Clients::SetFileFlags(pClient, 0x20);
        D2Game::GAME::Clients::SetAct(pClient, 0);
        if (D2Game::GAME::Clients::LoadCharacterAndSendGameData(pClient, pGame, 0, nullptr, 0, 0) != 0) {
            fprintf(stderr, "FAIL: LoadCharacterAndSendGameData\n");
            return false;
        }
        D2Game::GAME::Server::LoadActAndSetState2(pGame, pClient);
        pPlayer = D2Game::GAME::Clients::ClientGetControlUnit(pClient, 1);
        if (!pPlayer) {
            fprintf(stderr, "FAIL: ClientGetControlUnit\n");
            return false;
        }
        D2Game::GAME::Clients::PlacePlayerInRoom(pClient, pPlayer, pGame, nullptr, 0, 0);
        D2Game::GAME::Clients::SetConnectionState(pClient, 3);
        D2Game::GAME::Clients::UpdateSingleClient(pGame, pClient);
        D2Game::GAME::Clients::SetConnectionState(pClient, 4);
        bMedian = FindClassId("eo7") >= 0;
        return true;
    }

    ~TestEnv() {
        if (pClient && pGame) {
            D2Game::GAME::Clients::CleanUpClient(pGame, nClientId, 0);
        }
        if (pGame) {
            D2Game::GAME::Server::Unlock(pGame);
            D2Game::GAME::Server::QServerDestroyGameByToken(nGameToken);
        }
    }
};

void TestListedDropQuality(TestEnv& tEnv) {
    if (tEnv.bMedian) {
        return;
    }
    const char* aListed[] = {"pk1", "pk2", "pk3", "mbr", "bey", "dhn", "tes", "ceh", "bet", "fed", "toa"};
    for (const char* szCode : aListed) {
        const int32_t nClassId = FindClassId(szCode);
        CHECK_MSG(nClassId >= 0, szCode);
        if (nClassId < 0) {
            continue;
        }
        D2ItemsTxt* pTxt = D2Common::DATATBLS::ItemTbls::ItemsGetLine(static_cast<uint32_t>(nClassId));
        CHECK_MSG(pTxt != nullptr, szCode);
        D2ItemTypesTxt* pTypeTxt =
            (pTxt && pTxt->wType >= 0 && pTxt->wType < D2Common::ITEMS::Items::sgptDataTable->nTxtItemTypesSize)
                ? &D2Common::ITEMS::Items::sgptDataTable->pTxtItemTypes[pTxt->wType]
                : nullptr;
        CHECK_MSG(pTypeTxt != nullptr, szCode);
        if (pTxt && pTypeTxt) {
            printf("listed %-3s: class=%d compact=%u type=%d(normal=%u magic=%u rare=%u varinvgfx=%u) quest=%u unique=%u lvl=%u\n",
                   szCode, nClassId, static_cast<unsigned>(pTxt->bCompactSave), static_cast<int>(pTxt->wType),
                   static_cast<unsigned>(pTypeTxt->normal), static_cast<unsigned>(pTypeTxt->magic),
                   static_cast<unsigned>(pTypeTxt->rare), static_cast<unsigned>(pTypeTxt->varinvgfx),
                   static_cast<unsigned>(pTxt->bQuest), static_cast<unsigned>(pTxt->bUnique),
                   static_cast<unsigned>(pTxt->nLevel));
            CHECK_MSG(pTxt->bCompactSave == 0, szCode);
            CHECK_MSG(pTypeTxt->normal == 0, szCode);
        }
        // Roll drops with every possible starting quality (and QUALITY_INVALID) to verify real drop quality.
        const eD2ItemQuality aTry[] = {QUALITY_INVALID, QUALITY_LOW, QUALITY_NORMAL, QUALITY_SUPERIOR,
                                       QUALITY_MAGIC, QUALITY_SET, QUALITY_RARE, QUALITY_UNIQUE};
        for (eD2ItemQuality eStart : aTry) {
            D2UnitStrc* pDrop = SpawnFoundItem(tEnv.pGame, tEnv.pPlayer, nClassId, 85, tEnv.pGame->wItemFormat, eStart);
            CHECK_MSG(pDrop != nullptr, szCode);
            if (pDrop) {
                const eD2ItemQuality eActual = D2Common::ITEMS::Items::GetItemQuality(pDrop);
                CHECK_MSG(eActual == QUALITY_NORMAL, szCode);
                D2Game::UNIT::SUnit::FreeServerUnit(tEnv.pGame, pDrop);
            }
        }
    }
    // Verify cubemain.txt recipe output quality for toa.
    const int32_t nToa = FindClassId("toa");
    int nToaRecipes = 0;
    const int32_t nRecipes = D2Common::Txt::Cube::GetRecipeCount();
    for (int32_t i = 0; i < nRecipes; ++i) {
        D2CubeMainTxt* pRec = D2Common::Txt::Cube::GetRecipeByIndex(i);
        if (pRec && pRec->pOutputItem[0].nType == 0xfc && pRec->pOutputItem[0].nItemClassId == nToa) {
            ++nToaRecipes;
            printf("cubemain[%d] -> toa: output.nQuality=%u nLvl=%u nPLvl=%u nILvl=%u\n", i,
                   static_cast<unsigned>(pRec->pOutputItem[0].nQuality),
                   static_cast<unsigned>(pRec->pOutputItem[0].nLvl),
                   static_cast<unsigned>(pRec->pOutputItem[0].nPLvl),
                   static_cast<unsigned>(pRec->pOutputItem[0].nILvl));
        }
    }
    CHECK(nToaRecipes >= 1);
}

void TestLists(TestEnv& tEnv) {
    CHECK(Stacks::ListOf(StashWire::kTabPersonal).empty());
    CHECK(Stacks::ListOf(StashWire::kTabShared).empty());
    const auto& aGems = Stacks::ListOf(StashWire::kTabGems);
    const auto& aMats = Stacks::ListOf(StashWire::kTabMaterials);
    const auto& aRunes = Stacks::ListOf(StashWire::kTabRunes);
    const auto& aMed = Stacks::ListOf(StashWire::kTabMedian);
    const auto& aOrbs = Stacks::ListOf(StashWire::kTabOrbs);
    printf("tab sizes: gems=%zu materials=%zu runes=%zu median=%zu orbs=%zu\n",
           aGems.size(), aMats.size(), aRunes.size(), aMed.size(), aOrbs.size());

    if (!tEnv.bMedian) {
        CHECK(aGems.size() == 35);
        CHECK(aRunes.size() == 33);
        CHECK(aMats.size() == 13);
        CHECK(aMed.empty());
        CHECK(aOrbs.empty());
    } else {
        CHECK(aGems.size() == 60);
        CHECK(aRunes.size() == 56);
        CHECK(aMed.size() == 75);
        CHECK(aOrbs.size() == 100);
        // 29 Median materials + rvs + rvl (plus any listed codes if present in Median).
        CHECK(aMats.size() >= 31);
        const char* aB5Codes[24] = {
            "\xB5" "01", "\xB5" "02", "\xB5" "03", "\xB5" "04", "\xB5" "05", "\xB5" "06", "\xB5" "07",
            "\xB5" "08", "\xB5" "09", "\xB5" "10", "\xB5" "11", "\xB5" "12", "\xB5" "13", "\xB5" "14",
            "6o\xB5", "2o\xB5", "4o\xB5", "5o\xB5", "1o\xB5", "7o\xB5", "8o\xB5", "0o\xB5", "3o\xB5", "9o\xB5",
        };
        for (const char* szCode : aB5Codes) {
            const int32_t nId = FindClassId(szCode);
            CHECK_MSG(nId >= 0, szCode);
            StashWire::Tab eTab = StashWire::kTabPersonal;
            int nPlace = -1;
            CHECK_MSG(nId >= 0 && Stacks::FindPlace(static_cast<uint16_t>(nId), &eTab, &nPlace), szCode);
        }
        // Print any vanilla listed codes that exist in Median XL 2012 so we verify their exact properties.
        for (const Stacks::Place& tPlace : aMats) {
            if (Stacks::IsListed(tPlace.tCode)) {
                D2ItemsTxt* pTxt = D2Common::DATATBLS::ItemTbls::ItemsGetLine(tPlace.nItemNumber);
                printf("median materials also has listed code %s: class=%u compact=%u type=%d quest=%u\n",
                       CodeStr(tPlace.tCode).c_str(), static_cast<unsigned>(tPlace.nItemNumber),
                       pTxt ? static_cast<unsigned>(pTxt->bCompactSave) : 99u,
                       pTxt ? static_cast<int>(pTxt->wType) : -1,
                       pTxt ? static_cast<unsigned>(pTxt->bQuest) : 99u);
            }
        }
        // Check all 204 Median codes are present across Materials (29), Median (75), Orbs (100).
        int nMedianOnly = static_cast<int>(aMed.size() + aOrbs.size());
        for (const Stacks::Place& tPlace : aMats) {
            if (tPlace.tCode != MakeCode("rvs") && tPlace.tCode != MakeCode("rvl") && !Stacks::IsListed(tPlace.tCode)) {
                ++nMedianOnly;
            }
        }
        CHECK(nMedianOnly == 204);
    }

    // Verify FindPlace round-trip and uniqueness across all tabs.
    std::set<uint16_t> tSeenIds;
    std::set<StashFile::Code> tSeenCodes;
    for (int t = StashWire::kTabGems; t < StashWire::kTabCount; ++t) {
        const StashWire::Tab eTab = static_cast<StashWire::Tab>(t);
        const auto& aList = Stacks::ListOf(eTab);
        for (int i = 0; i < static_cast<int>(aList.size()); ++i) {
            const Stacks::Place& p = aList[i];
            CHECK(tSeenIds.insert(p.nItemNumber).second);
            CHECK(tSeenCodes.insert(p.tCode).second);
            StashWire::Tab eFoundTab = StashWire::kTabPersonal;
            int nFoundPlace = -1;
            CHECK(Stacks::FindPlace(p.nItemNumber, &eFoundTab, &nFoundPlace));
            CHECK(eFoundTab == eTab);
            CHECK(nFoundPlace == i);
        }
    }
    const int32_t nSword = FindClassId("ssd");
    if (nSword >= 0) {
        CHECK(!Stacks::FindPlace(static_cast<uint16_t>(nSword), nullptr, nullptr));
    }
}

void TestEveryCodeRoundTrip(TestEnv& tEnv) {
    ClearPage(tEnv.pGame, tEnv.pPlayer, INVPAGE_INVENTORY);
    ClearPage(tEnv.pGame, tEnv.pPlayer, INVPAGE_STASH);
    ClearCursor(tEnv.pGame, tEnv.pPlayer);

    StashFile::Stash tStash;
    int nTotalCodes = 0;
    for (int t = StashWire::kTabGems; t < StashWire::kTabCount; ++t) {
        const auto& aList = Stacks::ListOf(static_cast<StashWire::Tab>(t));
        for (const Stacks::Place& tPlace : aList) {
            ++nTotalCodes;
            const std::string sName = CodeStr(tPlace.tCode);
            const bool bListed = Stacks::IsListed(tPlace.tCode);

            D2UnitStrc* pFound = SpawnFoundItem(tEnv.pGame, tEnv.pPlayer, tPlace.nItemNumber, 85,
                                                tEnv.pGame->wItemFormat, QUALITY_INVALID);
            CHECK_MSG(pFound != nullptr, sName.c_str());
            if (!pFound) {
                continue;
            }
            CHECK_MSG(PutUnitOnPage(tEnv.pGame, tEnv.pPlayer, pFound, INVPAGE_INVENTORY), sName.c_str());

            std::vector<uint8_t> aFoundBytes;
            CHECK_MSG(SerializeForSave(pFound, &aFoundBytes), sName.c_str());

            uint16_t nMayNum = 0xffff;
            CHECK_MSG(Stacks::May(tEnv.pGame, pFound, &nMayNum), sName.c_str());
            CHECK_MSG(nMayNum == tPlace.nItemNumber, sName.c_str());

            CHECK_MSG(Stacks::PutInto(tEnv.pGame, tEnv.pPlayer, tStash, pFound) == StashWire::kTextNone, sName.c_str());
            CHECK_MSG(Stacks::CountOf(tStash, tPlace.tCode) == 1, sName.c_str());
            CHECK_MSG(ItemsOnPage(tEnv.pPlayer, INVPAGE_INVENTORY).empty(), sName.c_str());

            int nTaken = 0;
            const StashWire::Take tTake = {tPlace.nItemNumber, 1, StashWire::kToBag};
            CHECK_MSG(Stacks::TakeFrom(tEnv.pGame, tEnv.pPlayer, tStash, tTake, &nTaken) == StashWire::kTextNone, sName.c_str());
            CHECK_MSG(nTaken == 1, sName.c_str());
            CHECK_MSG(Stacks::CountOf(tStash, tPlace.tCode) == 0, sName.c_str());
            CHECK_MSG(tStash.aStacks.empty(), sName.c_str());

            auto aBag = ItemsOnPage(tEnv.pPlayer, INVPAGE_INVENTORY);
            CHECK_MSG(aBag.size() == 1, sName.c_str());
            if (aBag.size() == 1) {
                std::vector<uint8_t> aOutBytes;
                CHECK_MSG(SerializeForSave(aBag[0], &aOutBytes), sName.c_str());
                CHECK_MSG(Stacks::SavedBytesMatch(aOutBytes.data(), aOutBytes.size(), aFoundBytes.data(), aFoundBytes.size(),
                                                  bListed),
                          sName.c_str());
                uint16_t nOutNum = 0xffff;
                CHECK_MSG(Stacks::May(tEnv.pGame, aBag[0], &nOutNum) && nOutNum == tPlace.nItemNumber, sName.c_str());
            }
            ClearPage(tEnv.pGame, tEnv.pPlayer, INVPAGE_INVENTORY);
        }
    }
    printf("round-tripped %d stackable codes\n", nTotalCodes);
    CHECK(nTotalCodes > 0);
}

void TestRefusedItems(TestEnv& tEnv) {
    ClearPage(tEnv.pGame, tEnv.pPlayer, INVPAGE_INVENTORY);
    ClearCursor(tEnv.pGame, tEnv.pPlayer);
    StashFile::Stash tStash;

    if (!tEnv.bMedian) {
        const int32_t nKeyId = FindClassId("pk1");
        CHECK(nKeyId >= 0);
        if (nKeyId >= 0) {
            // Renamed (personalized) key.
            D2UnitStrc* pRenamed = SpawnFoundItem(tEnv.pGame, tEnv.pPlayer, nKeyId, 85, tEnv.pGame->wItemFormat, QUALITY_NORMAL);
            D2Common::ITEMS::Items::EditItemDataItemFlag(pRenamed, ITEMFLAG_PLAYERNAME, 1);
            D2Common::ITEMS::Items::SetPlayerName(pRenamed, const_cast<char*>("Bram"));
            CHECK(PutUnitOnPage(tEnv.pGame, tEnv.pPlayer, pRenamed, INVPAGE_INVENTORY));
            CHECK(!Stacks::May(tEnv.pGame, pRenamed, nullptr));
            CHECK(Stacks::PutInto(tEnv.pGame, tEnv.pPlayer, tStash, pRenamed) == StashWire::kTextNoStack);
            CHECK(tStash.aStacks.empty());
            CHECK(ItemsOnPage(tEnv.pPlayer, INVPAGE_INVENTORY).size() == 1);
            ClearPage(tEnv.pGame, tEnv.pPlayer, INVPAGE_INVENTORY);

            // Ethereal key.
            D2UnitStrc* pEth = SpawnFoundItem(tEnv.pGame, tEnv.pPlayer, nKeyId, 85, tEnv.pGame->wItemFormat, QUALITY_NORMAL);
            D2Common::ITEMS::Items::EditItemDataItemFlag(pEth, ITEMFLAG_ETHEREAL, 1);
            CHECK(PutUnitOnPage(tEnv.pGame, tEnv.pPlayer, pEth, INVPAGE_INVENTORY));
            CHECK(!Stacks::May(tEnv.pGame, pEth, nullptr));
            CHECK(Stacks::PutInto(tEnv.pGame, tEnv.pPlayer, tStash, pEth) == StashWire::kTextNoStack);
            ClearPage(tEnv.pGame, tEnv.pPlayer, INVPAGE_INVENTORY);

            // Socketed key.
            D2UnitStrc* pSock = SpawnFoundItem(tEnv.pGame, tEnv.pPlayer, nKeyId, 85, tEnv.pGame->wItemFormat, QUALITY_NORMAL);
            D2Common::ITEMS::Items::EditItemDataItemFlag(pSock, ITEMFLAG_SOCKETED, 1);
            D2Common::ITEMS::Items::RollSocketCount(pSock, 1);
            CHECK(PutUnitOnPage(tEnv.pGame, tEnv.pPlayer, pSock, INVPAGE_INVENTORY));
            CHECK(!Stacks::May(tEnv.pGame, pSock, nullptr));
            CHECK(Stacks::PutInto(tEnv.pGame, tEnv.pPlayer, tStash, pSock) == StashWire::kTextNoStack);
            ClearPage(tEnv.pGame, tEnv.pPlayer, INVPAGE_INVENTORY);

            // Key with an added stat.
            D2UnitStrc* pStatKey = SpawnFoundItem(tEnv.pGame, tEnv.pPlayer, nKeyId, 85, tEnv.pGame->wItemFormat, QUALITY_NORMAL);
            D2StatListExStrc* pList = D2Common::Stats::StatsEx::GetStatListByStateOrFlagsIfNotExists(pStatKey, STATE_none, 0x40);
            if (!pList) {
                pList = reinterpret_cast<D2StatListExStrc*>(
                    D2Common::Stats::StatsEx::AllocStatList(pStatKey->pMemory, 0x40, 0, UNIT_ITEM, pStatKey->nUnitGUID));
                D2Common::Stats::StatsEx::AttachStatListToUnit(pStatKey, pList, 1);
            }
            D2Common::Stats::StatsEx::D2AddStatToStatsListEx(pList, UNITSTAT_strength, 5, 0);
            CHECK(PutUnitOnPage(tEnv.pGame, tEnv.pPlayer, pStatKey, INVPAGE_INVENTORY));
            CHECK(!Stacks::May(tEnv.pGame, pStatKey, nullptr));
            CHECK(Stacks::PutInto(tEnv.pGame, tEnv.pPlayer, tStash, pStatKey) == StashWire::kTextNoStack);
            ClearPage(tEnv.pGame, tEnv.pPlayer, INVPAGE_INVENTORY);

            // Key with a different quality (magic, low, superior, rare).
            const eD2ItemQuality aBadQual[] = {QUALITY_LOW, QUALITY_SUPERIOR, QUALITY_MAGIC, QUALITY_RARE};
            for (eD2ItemQuality eQ : aBadQual) {
                D2UnitStrc* pBadQ = SpawnFoundItem(tEnv.pGame, tEnv.pPlayer, nKeyId, 85, tEnv.pGame->wItemFormat, QUALITY_NORMAL);
                D2Common::ITEMS::Items::SetItemQuality(pBadQ, eQ);
                CHECK(!Stacks::May(tEnv.pGame, pBadQ, nullptr));
                D2Game::UNIT::SUnit::FreeServerUnit(tEnv.pGame, pBadQ);
            }
        }
    } else {
        // Partly used shrine in Median XL 2012 (A9+..A1+ are charges 9..1; only A0+ is full charge 10).
        const int32_t nPartShrine = FindClassId("A9+");
        CHECK(nPartShrine >= 0);
        if (nPartShrine >= 0) {
            D2UnitStrc* pShrine =
                SpawnFoundItem(tEnv.pGame, tEnv.pPlayer, nPartShrine, 50, tEnv.pGame->wItemFormat, QUALITY_NORMAL);
            CHECK(pShrine != nullptr);
            CHECK(PutUnitOnPage(tEnv.pGame, tEnv.pPlayer, pShrine, INVPAGE_INVENTORY));
            CHECK(!Stacks::May(tEnv.pGame, pShrine, nullptr));
            CHECK(Stacks::PutInto(tEnv.pGame, tEnv.pPlayer, tStash, pShrine) == StashWire::kTextNoStack);
            CHECK(tStash.aStacks.empty());
            ClearPage(tEnv.pGame, tEnv.pPlayer, INVPAGE_INVENTORY);
        }
    }

    // Flawed gem where a perfect gem belongs.
    const int32_t nFlawed = FindClassId("gfv");
    const int32_t nPerfect = FindClassId("gpv");
    CHECK(nFlawed >= 0 && nPerfect >= 0);
    if (nFlawed >= 0 && nPerfect >= 0) {
        D2UnitStrc* pFlawed = SpawnFoundItem(tEnv.pGame, tEnv.pPlayer, nFlawed, 1, tEnv.pGame->wItemFormat, QUALITY_NORMAL);
        D2UnitStrc* pPerfect = SpawnFoundItem(tEnv.pGame, tEnv.pPlayer, nPerfect, 1, tEnv.pGame->wItemFormat, QUALITY_NORMAL);
        std::vector<uint8_t> aFlawedBytes, aPerfectBytes;
        CHECK(SerializeForSave(pFlawed, &aFlawedBytes));
        CHECK(SerializeForSave(pPerfect, &aPerfectBytes));
        CHECK(!Stacks::SavedBytesMatch(aFlawedBytes.data(), aFlawedBytes.size(), aPerfectBytes.data(), aPerfectBytes.size(), false));
        uint16_t nNum = 0;
        CHECK(Stacks::May(tEnv.pGame, pFlawed, &nNum));
        CHECK(nNum == static_cast<uint16_t>(nFlawed));
        CHECK(nNum != static_cast<uint16_t>(nPerfect));

        // Even if flawed stack is full (99) and perfect stack is empty, putting flawed refuses and never touches perfect.
        tStash.aStacks.push_back({MakeCode("gfv"), StashFile::kMaxStack});
        CHECK(PutUnitOnPage(tEnv.pGame, tEnv.pPlayer, pFlawed, INVPAGE_INVENTORY));
        CHECK(Stacks::PutInto(tEnv.pGame, tEnv.pPlayer, tStash, pFlawed) == StashWire::kTextStackFull);
        CHECK(Stacks::CountOf(tStash, MakeCode("gfv")) == StashFile::kMaxStack);
        CHECK(Stacks::CountOf(tStash, MakeCode("gpv")) == 0);
        D2Game::UNIT::SUnit::FreeServerUnit(tEnv.pGame, pPerfect);
        ClearPage(tEnv.pGame, tEnv.pPlayer, INVPAGE_INVENTORY);
    }

    // Synthetic bitstream checks for SavedBytesMatch: picture number allowed for listed, realmData/unidentified/truncated refused.
    auto WriteBits = [](std::vector<uint8_t>& aBuf, size_t& nBit, uint32_t nVal, size_t nCount) {
        for (size_t i = 0; i < nCount; ++i) {
            if ((nBit >> 3) >= aBuf.size()) {
                aBuf.push_back(0);
            }
            if ((nVal >> i) & 1u) {
                aBuf[nBit >> 3] |= static_cast<uint8_t>(1u << (nBit & 7u));
            }
            ++nBit;
        }
    };
    auto BuildListedBlob = [&](uint32_t dwFlags, uint32_t nVer, uint32_t nMode, uint32_t dwSeed, uint32_t nIlvl,
                               uint32_t nQual, uint32_t nVarFlag, uint32_t nPic, uint32_t nRealm) {
        std::vector<uint8_t> aBuf;
        size_t nBit = 0;
        WriteBits(aBuf, nBit, 0x4d4au, 16);
        WriteBits(aBuf, nBit, dwFlags, 32);
        WriteBits(aBuf, nBit, nVer, 10);
        WriteBits(aBuf, nBit, nMode, 3);
        WriteBits(aBuf, nBit, 0, (nMode == 3 || nMode == 5) ? 32 : 15);
        WriteBits(aBuf, nBit, PackCode("pk1"), 32);
        WriteBits(aBuf, nBit, 0, 3);
        WriteBits(aBuf, nBit, dwSeed, 32);
        WriteBits(aBuf, nBit, nIlvl, 7);
        WriteBits(aBuf, nBit, nQual, 4);
        WriteBits(aBuf, nBit, nVarFlag, 1);
        if (nVarFlag) {
            WriteBits(aBuf, nBit, nPic, 3);
        }
        WriteBits(aBuf, nBit, 0, 1);       // autoMagic = 0
        WriteBits(aBuf, nBit, nRealm, 1);  // realmData
        WriteBits(aBuf, nBit, 0x1ffu, 9);  // end of stats
        return aBuf;
    };
    const uint32_t kListedFlags = static_cast<uint32_t>(ITEMFLAG_IDENTIFIED) | static_cast<uint32_t>(ITEMFLAG_SAVED);
    const auto aRefPic = BuildListedBlob(kListedFlags, 0x65, 4, 0x11111111u, 1, QUALITY_NORMAL, 1, 0, 0);
    const auto aDiffPic = BuildListedBlob(kListedFlags, 2, 0, 0x22222222u, 85, QUALITY_NORMAL, 1, 5, 0);
    const auto aGroundPic = BuildListedBlob(kListedFlags, 0x65, 3, 0x33333333u, 99, QUALITY_NORMAL, 1, 3, 0);
    const auto aRealmBad = BuildListedBlob(kListedFlags, 0x65, 0, 0x11111111u, 1, QUALITY_NORMAL, 1, 0, 1);
    const auto aUnidBad = BuildListedBlob(static_cast<uint32_t>(ITEMFLAG_SAVED), 0x65, 0, 0x11111111u, 1, QUALITY_NORMAL, 1, 0, 0);
    CHECK(Stacks::SavedBytesMatch(aDiffPic.data(), aDiffPic.size(), aRefPic.data(), aRefPic.size(), true));
    CHECK(Stacks::SavedBytesMatch(aGroundPic.data(), aGroundPic.size(), aRefPic.data(), aRefPic.size(), true));
    CHECK(!Stacks::SavedBytesMatch(aRealmBad.data(), aRealmBad.size(), aRefPic.data(), aRefPic.size(), true));
    CHECK(!Stacks::SavedBytesMatch(aUnidBad.data(), aUnidBad.size(), aRefPic.data(), aRefPic.size(), true));
    CHECK(!Stacks::SavedBytesMatch(aDiffPic.data(), aDiffPic.size() - 1, aRefPic.data(), aRefPic.size(), true));
}

void TestClassicGemVersion(TestEnv& tEnv) {
    ClearPage(tEnv.pGame, tEnv.pPlayer, INVPAGE_INVENTORY);
    const int32_t nGem = FindClassId("gcr");
    CHECK(nGem >= 0);
    if (nGem < 0) {
        return;
    }
    StashFile::Stash tStash;
    D2UnitStrc* pExp = SpawnFoundItem(tEnv.pGame, tEnv.pPlayer, nGem, 1, tEnv.pGame->wItemFormat, QUALITY_NORMAL);
    D2UnitStrc* pClassic = SpawnFoundItem(tEnv.pGame, tEnv.pPlayer, nGem, 1, 2, QUALITY_NORMAL);
    CHECK(pExp != nullptr && pClassic != nullptr);
    CHECK(D2Common::ITEMS::Items::GetItemDataItemVersion(pClassic) == 2);
    CHECK(PutUnitOnPage(tEnv.pGame, tEnv.pPlayer, pExp, INVPAGE_INVENTORY));
    CHECK(PutUnitOnPage(tEnv.pGame, tEnv.pPlayer, pClassic, INVPAGE_INVENTORY));
    CHECK(Stacks::May(tEnv.pGame, pClassic, nullptr));
    CHECK(Stacks::PutInto(tEnv.pGame, tEnv.pPlayer, tStash, pExp) == StashWire::kTextNone);
    CHECK(Stacks::PutInto(tEnv.pGame, tEnv.pPlayer, tStash, pClassic) == StashWire::kTextNone);
    CHECK(Stacks::CountOf(tStash, MakeCode("gcr")) == 2);

    int nTaken = 0;
    const StashWire::Take tTake = {static_cast<uint16_t>(nGem), 1, StashWire::kToBag};
    CHECK(Stacks::TakeFrom(tEnv.pGame, tEnv.pPlayer, tStash, tTake, &nTaken) == StashWire::kTextNone);
    CHECK(nTaken == 1);
    auto aBag = ItemsOnPage(tEnv.pPlayer, INVPAGE_INVENTORY);
    CHECK(aBag.size() == 1);
    if (aBag.size() == 1) {
        CHECK(D2Common::ITEMS::Items::GetItemDataItemVersion(aBag[0]) == tEnv.pGame->wItemFormat);
    }
    ClearPage(tEnv.pGame, tEnv.pPlayer, INVPAGE_INVENTORY);
}

void TestCountsTakeAndStoreAll(TestEnv& tEnv) {
    ClearPage(tEnv.pGame, tEnv.pPlayer, INVPAGE_INVENTORY);
    ClearPage(tEnv.pGame, tEnv.pPlayer, INVPAGE_STASH);
    ClearPage(tEnv.pGame, tEnv.pPlayer, INVPAGE_CUBE);
    ClearCursor(tEnv.pGame, tEnv.pPlayer);

    const int32_t nGem = FindClassId("gcr");
    const int32_t nRune = FindClassId("r01");
    const int32_t nRejuv = FindClassId("rvs");
    const int32_t nFullRejuv = FindClassId("rvl");
    const int32_t nTome = FindClassId("tbk");
    const int32_t nCube = FindClassId("box");
    int32_t nCharm = -1;
    if (D2ItemsTableStrc* pTbl = D2Common::DATATBLS::ItemTbls::ItemsGetSize()) {
        for (int i = 0; i < pTbl->nSize; ++i) {
            if (pTbl->pItems[i].bSpawnable && pTbl->pItems[i].bInvWidth > 0 && pTbl->pItems[i].bInvHeight > 0 &&
                D2Common::ITEMS::Items::CheckItemTypeEquivalence(pTbl->pItems[i].wType, ITEMTYPE_Charm)) {
                nCharm = i;
                break;
            }
        }
    }
    CHECK(nGem >= 0 && nRune >= 0 && nRejuv >= 0 && nFullRejuv >= 0 && nCharm >= 0 && nTome >= 0 && nCube >= 0);
    if (nGem < 0 || nRune < 0) {
        return;
    }

    // 98 + 1 -> 99, then 99 + 1 -> refused.
    StashFile::Stash tStash;
    tStash.aStacks.push_back({MakeCode("gcr"), 98});
    D2UnitStrc* p99 = SpawnFoundItem(tEnv.pGame, tEnv.pPlayer, nGem, 1, tEnv.pGame->wItemFormat, QUALITY_NORMAL);
    CHECK(PutUnitOnPage(tEnv.pGame, tEnv.pPlayer, p99, INVPAGE_INVENTORY));
    CHECK(Stacks::PutInto(tEnv.pGame, tEnv.pPlayer, tStash, p99) == StashWire::kTextNone);
    CHECK(Stacks::CountOf(tStash, MakeCode("gcr")) == 99);
    CHECK(ItemsOnPage(tEnv.pPlayer, INVPAGE_INVENTORY).empty());

    D2UnitStrc* p100 = SpawnFoundItem(tEnv.pGame, tEnv.pPlayer, nGem, 1, tEnv.pGame->wItemFormat, QUALITY_NORMAL);
    CHECK(PutUnitOnPage(tEnv.pGame, tEnv.pPlayer, p100, INVPAGE_INVENTORY));
    CHECK(Stacks::PutInto(tEnv.pGame, tEnv.pPlayer, tStash, p100) == StashWire::kTextStackFull);
    CHECK(Stacks::CountOf(tStash, MakeCode("gcr")) == 99);
    CHECK(ItemsOnPage(tEnv.pPlayer, INVPAGE_INVENTORY).size() == 1);
    ClearPage(tEnv.pGame, tEnv.pPlayer, INVPAGE_INVENTORY);

    // Take 3 of 2 -> takes 2, count becomes 0 (entry removed), returns kTextNone.
    tStash.aStacks.clear();
    tStash.aStacks.push_back({MakeCode("gcr"), 2});
    int nTaken = -1;
    CHECK(Stacks::TakeFrom(tEnv.pGame, tEnv.pPlayer, tStash,
                           {static_cast<uint16_t>(nGem), 3, StashWire::kToBag}, &nTaken) == StashWire::kTextNone);
    CHECK(nTaken == 2);
    CHECK(Stacks::CountOf(tStash, MakeCode("gcr")) == 0);
    CHECK(tStash.aStacks.empty());
    CHECK(ItemsOnPage(tEnv.pPlayer, INVPAGE_INVENTORY).size() == 2);
    ClearPage(tEnv.pGame, tEnv.pPlayer, INVPAGE_INVENTORY);

    // Take with a full bag -> 0 taken, count kept, no leaked unit.
    while (true) {
        D2UnitStrc* pFill = SpawnFoundItem(tEnv.pGame, tEnv.pPlayer, nGem, 1, tEnv.pGame->wItemFormat, QUALITY_NORMAL);
        if (!PutUnitOnPage(tEnv.pGame, tEnv.pPlayer, pFill, INVPAGE_INVENTORY)) {
            D2Game::UNIT::SUnit::FreeServerUnit(tEnv.pGame, pFill);
            break;
        }
    }
    const int nUnitsBeforeFull = CountGameItemUnits(tEnv.pGame);
    tStash.aStacks.push_back({MakeCode("gcr"), 5});
    CHECK(Stacks::TakeFrom(tEnv.pGame, tEnv.pPlayer, tStash,
                           {static_cast<uint16_t>(nGem), 1, StashWire::kToBag}, &nTaken) == StashWire::kTextBagFull);
    CHECK(nTaken == 0);
    CHECK(Stacks::CountOf(tStash, MakeCode("gcr")) == 5);
    CHECK(CountGameItemUnits(tEnv.pGame) == nUnitsBeforeFull);

    // Free 1 cell and take 3 -> 1 taken, count 4, kTextBagFull, no leaked unit.
    auto aFullBag = ItemsOnPage(tEnv.pPlayer, INVPAGE_INVENTORY);
    CHECK(aFullBag.size() >= 2);
    D2Game::ITEMS::ItemMode::RemoveItemFromCurrentLocation(tEnv.pGame, tEnv.pPlayer, aFullBag[0]);
    CHECK(Stacks::TakeFrom(tEnv.pGame, tEnv.pPlayer, tStash,
                           {static_cast<uint16_t>(nGem), 3, StashWire::kToBag}, &nTaken) == StashWire::kTextBagFull);
    CHECK(nTaken == 1);
    CHECK(Stacks::CountOf(tStash, MakeCode("gcr")) == 4);
    CHECK(CountGameItemUnits(tEnv.pGame) == nUnitsBeforeFull);

    // Free 2 cells and take kTakeMax of 4 -> 2 taken, count 2, kTextNone.
    aFullBag = ItemsOnPage(tEnv.pPlayer, INVPAGE_INVENTORY);
    D2Game::ITEMS::ItemMode::RemoveItemFromCurrentLocation(tEnv.pGame, tEnv.pPlayer, aFullBag[0]);
    D2Game::ITEMS::ItemMode::RemoveItemFromCurrentLocation(tEnv.pGame, tEnv.pPlayer, aFullBag[1]);
    CHECK(Stacks::TakeFrom(tEnv.pGame, tEnv.pPlayer, tStash,
                           {static_cast<uint16_t>(nGem), StashWire::kTakeMax, StashWire::kToBag}, &nTaken) == StashWire::kTextNone);
    CHECK(nTaken == 2);
    CHECK(Stacks::CountOf(tStash, MakeCode("gcr")) == 2);
    ClearPage(tEnv.pGame, tEnv.pPlayer, INVPAGE_INVENTORY);

    // Take when making the item fails -> 0 taken, count kept, kTextNoStack.
    CHECK(Stacks::TakeFrom(tEnv.pGame, tEnv.pPlayer, tStash,
                           {static_cast<uint16_t>(nGem), 1, StashWire::kToBag}, &nTaken, &FailMake) == StashWire::kTextNoStack);
    CHECK(nTaken == 0);
    CHECK(Stacks::CountOf(tStash, MakeCode("gcr")) == 2);

    // Take to pointer (empty vs occupied) and ensure Take to bag preserves cursor item.
    CHECK(Stacks::TakeFrom(tEnv.pGame, tEnv.pPlayer, tStash,
                           {static_cast<uint16_t>(nGem), 1, StashWire::kToPointer}, &nTaken) == StashWire::kTextNone);
    CHECK(nTaken == 1);
    CHECK(Stacks::CountOf(tStash, MakeCode("gcr")) == 1);
    D2UnitStrc* pHand = D2Common::INVENTORY::Inventory::INVENTORYGetHandItem(tEnv.pPlayer->pInventory);
    CHECK(pHand != nullptr);
    CHECK(Stacks::TakeFrom(tEnv.pGame, tEnv.pPlayer, tStash,
                           {static_cast<uint16_t>(nGem), 1, StashWire::kToPointer}, &nTaken) != StashWire::kTextNone);
    CHECK(nTaken == 0);
    CHECK(Stacks::CountOf(tStash, MakeCode("gcr")) == 1);
    // Take to bag while cursor holds an item must keep cursor item intact.
    CHECK(Stacks::TakeFrom(tEnv.pGame, tEnv.pPlayer, tStash,
                           {static_cast<uint16_t>(nGem), 1, StashWire::kToBag}, &nTaken) == StashWire::kTextNone);
    CHECK(nTaken == 1);
    CHECK(D2Common::INVENTORY::Inventory::INVENTORYGetHandItem(tEnv.pPlayer->pInventory) == pHand);
    // The client is told of the pointer item once more, after every item that went to the bag or came from it.
    auto PointerIsLast = [&](int nExpected) {
        namespace Inv = D2Common::INVENTORY::Inventory;
        int nOthers = 0;
        bool bLast = false;
        for (auto* p = Inv::GetUpdates(tEnv.pPlayer->pInventory); p; p = Inv::GetNextUpdate(p)) {
            bLast = Inv::GetUpdatesUUid(p) == UnitGetId(pHand);
            nOthers += !bLast;
        }
        D2Game::UNIT::ProcessInventoryUpdates(tEnv.pGame, tEnv.pPlayer);
        return bLast && nOthers == nExpected;
    };
    D2Game::UNIT::ProcessInventoryUpdates(tEnv.pGame, tEnv.pPlayer);
    tStash.aStacks.push_back({MakeCode("r01"), 3});
    CHECK(Stacks::TakeFrom(tEnv.pGame, tEnv.pPlayer, tStash,
                           {static_cast<uint16_t>(nRune), 3, StashWire::kToBag}, &nTaken) == StashWire::kTextNone);
    CHECK(nTaken == 3);
    CHECK(PointerIsLast(3));
    int nStoredNow = 0;
    CHECK(Stacks::StoreAllInto(tEnv.pGame, tEnv.pPlayer, tStash, &nStoredNow) == 0);
    CHECK(nStoredNow > 3);
    CHECK(PointerIsLast(0));  // what goes away is told at once, before the list
    CHECK(D2Common::INVENTORY::Inventory::INVENTORYGetHandItem(tEnv.pPlayer->pInventory) == pHand);
    tStash.aStacks.clear();
    // Put from pointer onto stack.
    CHECK(Stacks::PutInto(tEnv.pGame, tEnv.pPlayer, tStash, pHand) == StashWire::kTextNone);
    CHECK(D2Common::INVENTORY::Inventory::INVENTORYGetHandItem(tEnv.pPlayer->pInventory) == nullptr);
    CHECK(Stacks::CountOf(tStash, MakeCode("gcr")) == 1);
    ClearPage(tEnv.pGame, tEnv.pPlayer, INVPAGE_INVENTORY);

    // A potion that slid down in the belt keeps a mark of it for good, and stacks all the same.
    D2UnitStrc* pSlid = SpawnFoundItem(tEnv.pGame, tEnv.pPlayer, nRejuv, 1, tEnv.pGame->wItemFormat, QUALITY_NORMAL);
    CHECK(PutUnitOnPage(tEnv.pGame, tEnv.pPlayer, pSlid, INVPAGE_INVENTORY));
    D2Common::ITEMS::Items::EditItemDataItemFlag(pSlid, ITEMFLAG_SORTED, 1);
    CHECK(Stacks::May(tEnv.pGame, pSlid, nullptr));
    ClearPage(tEnv.pGame, tEnv.pPlayer, INVPAGE_INVENTORY);

    // Take to cube: refused without cube, succeeds with cube, refused when cube is full.
    CHECK(Stacks::TakeFrom(tEnv.pGame, tEnv.pPlayer, tStash,
                           {static_cast<uint16_t>(nGem), 1, StashWire::kToCube}, &nTaken) == StashWire::kTextCubeFull);
    CHECK(nTaken == 0);
    CHECK(Stacks::CountOf(tStash, MakeCode("gcr")) == 1);
    D2UnitStrc* pCubeUnit = SpawnFoundItem(tEnv.pGame, tEnv.pPlayer, nCube, 1, tEnv.pGame->wItemFormat, QUALITY_NORMAL);
    CHECK(PutUnitOnPage(tEnv.pGame, tEnv.pPlayer, pCubeUnit, INVPAGE_INVENTORY));
    CHECK(Stacks::TakeFrom(tEnv.pGame, tEnv.pPlayer, tStash,
                           {static_cast<uint16_t>(nGem), 1, StashWire::kToCube}, &nTaken) == StashWire::kTextNone);
    CHECK(nTaken == 1);
    CHECK(ItemsOnPage(tEnv.pPlayer, INVPAGE_CUBE).size() == 1);
    // Fill cube completely and verify TakeFrom kToCube refuses cleanly with no leaked unit.
    while (true) {
        D2UnitStrc* pFill = SpawnFoundItem(tEnv.pGame, tEnv.pPlayer, nGem, 1, tEnv.pGame->wItemFormat, QUALITY_NORMAL);
        if (!PutUnitOnPage(tEnv.pGame, tEnv.pPlayer, pFill, INVPAGE_CUBE)) {
            D2Game::UNIT::SUnit::FreeServerUnit(tEnv.pGame, pFill);
            break;
        }
    }
    tStash.aStacks.push_back({MakeCode("gcr"), 2});
    const int nUnitsBeforeCubeFull = CountGameItemUnits(tEnv.pGame);
    CHECK(Stacks::TakeFrom(tEnv.pGame, tEnv.pPlayer, tStash,
                           {static_cast<uint16_t>(nGem), 1, StashWire::kToCube}, &nTaken) == StashWire::kTextCubeFull);
    CHECK(nTaken == 0);
    CHECK(Stacks::CountOf(tStash, MakeCode("gcr")) == 2);
    CHECK(CountGameItemUnits(tEnv.pGame) == nUnitsBeforeCubeFull);
    tStash.aStacks.clear();
    ClearPage(tEnv.pGame, tEnv.pPlayer, INVPAGE_CUBE);
    ClearPage(tEnv.pGame, tEnv.pPlayer, INVPAGE_INVENTORY);

    // PutInto from Personal stash succeeds; PutInto on an unowned item is refused.
    D2UnitStrc* pPersonalGem = SpawnFoundItem(tEnv.pGame, tEnv.pPlayer, nGem, 1, tEnv.pGame->wItemFormat, QUALITY_NORMAL, false);
    CHECK(PutUnitOnPage(tEnv.pGame, tEnv.pPlayer, pPersonalGem, INVPAGE_STASH));
    CHECK(Stacks::PutInto(tEnv.pGame, tEnv.pPlayer, tStash, pPersonalGem) == StashWire::kTextNone);
    CHECK(Stacks::CountOf(tStash, MakeCode("gcr")) == 1);
    CHECK(ItemsOnPage(tEnv.pPlayer, INVPAGE_STASH).empty());
    D2UnitStrc* pLoose = SpawnFoundItem(tEnv.pGame, tEnv.pPlayer, nGem, 1, tEnv.pGame->wItemFormat, QUALITY_NORMAL);
    CHECK(Stacks::PutInto(tEnv.pGame, tEnv.pPlayer, tStash, pLoose) == StashWire::kTextNoStack);
    CHECK(Stacks::CountOf(tStash, MakeCode("gcr")) == 1);
    D2Game::UNIT::SUnit::FreeServerUnit(tEnv.pGame, pLoose);
    // Public wrappers when SharedStash::StashOf is null refuse without mutating items.
    D2UnitStrc* pNullTest = SpawnFoundItem(tEnv.pGame, tEnv.pPlayer, nGem, 1, tEnv.pGame->wItemFormat, QUALITY_NORMAL);
    CHECK(PutUnitOnPage(tEnv.pGame, tEnv.pPlayer, pNullTest, INVPAGE_INVENTORY));
    CHECK(Stacks::Put(tEnv.pGame, tEnv.pPlayer, pNullTest) == StashWire::kTextNoStack);
    CHECK(Stacks::Take(tEnv.pGame, tEnv.pPlayer, {static_cast<uint16_t>(nGem), 1, StashWire::kToBag}, &nTaken) ==
          StashWire::kTextNoStack);
    CHECK(nTaken == 0);
    CHECK(Stacks::StoreAll(tEnv.pGame, tEnv.pPlayer) == 0);
    CHECK(ItemsOnPage(tEnv.pPlayer, INVPAGE_INVENTORY).size() == 1);
    ClearPage(tEnv.pGame, tEnv.pPlayer, INVPAGE_INVENTORY);

    // PutInto when stash is too large (at kMaxStashBytes) refuses without deleting item.
    StashFile::Stash tBigStash;
    StashFile::Item tBlob;
    tBlob.tCode = MakeCode("gcr");
    tBlob.aBytes.assign(65000, 0xAA);
    while (tBigStash.aPages[0].size() < 16) {
        tBigStash.aPages[0].push_back(tBlob);
    }
    StashFile::Bytes aFitBytes;
    CHECK(StashFile::Build(tBigStash, "", StashFile::Kind::Softcore, &aFitBytes));
    const size_t nPadNeed = StashFile::kMaxStashBytes - aFitBytes.size();
    CHECK(nPadNeed > 10);
    StashFile::Item tPad;
    tPad.tCode = MakeCode("gcr");
    tPad.aBytes.assign(nPadNeed - 10, 0xBB);
    tBigStash.aPages[0].push_back(tPad);
    CHECK(StashFile::Build(tBigStash, "", StashFile::Kind::Softcore, &aFitBytes));
    CHECK(aFitBytes.size() == StashFile::kMaxStashBytes);
    D2UnitStrc* pTooBig = SpawnFoundItem(tEnv.pGame, tEnv.pPlayer, nGem, 1, tEnv.pGame->wItemFormat, QUALITY_NORMAL);
    CHECK(PutUnitOnPage(tEnv.pGame, tEnv.pPlayer, pTooBig, INVPAGE_INVENTORY));
    CHECK(Stacks::PutInto(tEnv.pGame, tEnv.pPlayer, tBigStash, pTooBig) == StashWire::kTextStashTooLarge);
    CHECK(tBigStash.aStacks.empty());
    CHECK(ItemsOnPage(tEnv.pPlayer, INVPAGE_INVENTORY).size() == 1);
    ClearPage(tEnv.pGame, tEnv.pPlayer, INVPAGE_INVENTORY);

    // StoreAllInto: bag only, never rejuvs/charms/tomes, reports leftovers.
    tStash.aStacks.clear();
    tStash.aStacks.push_back({MakeCode("gcr"), 98});
    for (int i = 0; i < 3; ++i) {
        CHECK(PutUnitOnPage(tEnv.pGame, tEnv.pPlayer,
                            SpawnFoundItem(tEnv.pGame, tEnv.pPlayer, nGem, 1, tEnv.pGame->wItemFormat, QUALITY_NORMAL),
                            INVPAGE_INVENTORY));
    }
    CHECK(PutUnitOnPage(tEnv.pGame, tEnv.pPlayer,
                        SpawnFoundItem(tEnv.pGame, tEnv.pPlayer, nRune, 1, tEnv.pGame->wItemFormat, QUALITY_NORMAL),
                        INVPAGE_INVENTORY));
    CHECK(PutUnitOnPage(tEnv.pGame, tEnv.pPlayer,
                        SpawnFoundItem(tEnv.pGame, tEnv.pPlayer, nRejuv, 1, tEnv.pGame->wItemFormat, QUALITY_NORMAL),
                        INVPAGE_INVENTORY));
    CHECK(PutUnitOnPage(tEnv.pGame, tEnv.pPlayer,
                        SpawnFoundItem(tEnv.pGame, tEnv.pPlayer, nFullRejuv, 1, tEnv.pGame->wItemFormat, QUALITY_NORMAL),
                        INVPAGE_INVENTORY));
    D2UnitStrc* pCharm = SpawnFoundItem(tEnv.pGame, tEnv.pPlayer, nCharm, 85, tEnv.pGame->wItemFormat,
                                        tEnv.bMedian ? QUALITY_UNIQUE : QUALITY_MAGIC);
    CHECK(pCharm != nullptr);
    CHECK(PutUnitOnPage(tEnv.pGame, tEnv.pPlayer, pCharm, INVPAGE_INVENTORY));
    CHECK(PutUnitOnPage(tEnv.pGame, tEnv.pPlayer,
                        SpawnFoundItem(tEnv.pGame, tEnv.pPlayer, nTome, 1, tEnv.pGame->wItemFormat, QUALITY_NORMAL),
                        INVPAGE_INVENTORY));
    // Also place a rune in Personal stash, cube, and cursor: StoreAll must leave them untouched.
    CHECK(PutUnitOnPage(tEnv.pGame, tEnv.pPlayer,
                        SpawnFoundItem(tEnv.pGame, tEnv.pPlayer, nRune, 1, tEnv.pGame->wItemFormat, QUALITY_NORMAL),
                        INVPAGE_STASH));
    CHECK(PutUnitOnPage(tEnv.pGame, tEnv.pPlayer,
                        SpawnFoundItem(tEnv.pGame, tEnv.pPlayer, nRune, 1, tEnv.pGame->wItemFormat, QUALITY_NORMAL),
                        INVPAGE_CUBE));
    D2UnitStrc* pCursorRune = SpawnFoundItem(tEnv.pGame, tEnv.pPlayer, nRune, 1, tEnv.pGame->wItemFormat, QUALITY_NORMAL);
    D2Common::INVENTORY::Inventory::SetCursorItem(tEnv.pPlayer->pInventory, pCursorRune);
    D2Game::ITEMS::ItemMode::PutItemOnCursor(tEnv.pGame, tEnv.pPlayer, pCursorRune);

    int nStored = 0;
    const int nLeft = Stacks::StoreAllInto(tEnv.pGame, tEnv.pPlayer, tStash, &nStored);
    CHECK(nStored == 2);
    CHECK(nLeft == 2);
    CHECK(Stacks::CountOf(tStash, MakeCode("gcr")) == 99);
    CHECK(Stacks::CountOf(tStash, MakeCode("r01")) == 1);
    // Bag still holds: 2 leftover gcr + rvs + rvl + cm1 + tbk = 6 items.
    CHECK(ItemsOnPage(tEnv.pPlayer, INVPAGE_INVENTORY).size() == 6);
    CHECK(ItemsOnPage(tEnv.pPlayer, INVPAGE_STASH).size() == 1);
    CHECK(ItemsOnPage(tEnv.pPlayer, INVPAGE_CUBE).size() == 1);
    CHECK(D2Common::INVENTORY::Inventory::INVENTORYGetHandItem(tEnv.pPlayer->pInventory) == pCursorRune);

    ClearCursor(tEnv.pGame, tEnv.pPlayer);
    ClearPage(tEnv.pGame, tEnv.pPlayer, INVPAGE_INVENTORY);
    ClearPage(tEnv.pGame, tEnv.pPlayer, INVPAGE_STASH);
    ClearPage(tEnv.pGame, tEnv.pPlayer, INVPAGE_CUBE);
}

}  // namespace

int main() {
    const char* szData = getenv("RD_TEST_DATA_DIR");
    if (!szData || !*szData) {
        szData = getenv("D2_MPQ_DIR");
    }
    if (!szData || !*szData) {
        printf("SKIP: set RD_TEST_DATA_DIR to the 1.14d MPQs\n");
        return 0;
    }

    TestEnv tEnv;
    if (!tEnv.Init(szData, getenv("RD_TEST_EXTRA_ARCHIVES"))) {
        return 1;
    }

    TestListedDropQuality(tEnv);
    TestLists(tEnv);
    TestEveryCodeRoundTrip(tEnv);
    TestRefusedItems(tEnv);
    TestClassicGemVersion(tEnv);
    TestCountsTakeAndStoreAll(tEnv);

    printf("d2_stack_test (%s): %d checks, %d failures\n", tEnv.bMedian ? "Median XL 2012" : "Diablo II", g_nChecks,
           g_nFailures);
    return g_nFailures ? 1 : 0;
}

#endif
