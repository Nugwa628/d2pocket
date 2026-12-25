#if !defined(_WIN32) && D2_BACKEND_POSIX

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#include <algorithm>
#include <cstdint>
#include <new>
#include <string>
#include <vector>

#include "Source/D2Client/D2ClientStrc.h"
#include "Source/D2Client/Game/Game/SGAMEDATA.h"
#include "Source/D2Common/D2Common.h"
#include "Source/D2Common/D2InventoryStrc.h"
#include "Source/D2Common/D2UnitStrc.h"
#include "Source/D2Common/Inventory/Inventory.h"
#include "Source/D2Common/Items/Items.h"
#include "Source/D2Common/Seed.h"
#include "Source/D2Game/Game/Clients.h"
#include "Source/D2Game/Game/SCmd.h"
#include "Source/D2Game/Game/Server.h"
#include "Source/D2Game/Items/Items/Drop.h"
#include "Source/D2Game/Player/PlayerPets.h"
#include "Source/D2Game/Player/PlayerSave.h"
#include "Source/D2Game/Player/PlayerSave2.h"
#include "Source/D2Game/Quests/QUESTS.h"
#include "Source/D2Game/Skills/SkillsServer.h"
#include "Source/D2Game/Unit/SUnit.h"
#include "Source/D2Headers/D2UnitAccess.h"
#include "Source/D2Hell/D2Hell.h"
#include "Source/D2Lang/D2Lang.h"
#include "Source/D2Net/Src/Server.h"
#include "Source/Fog/Fog.h"
#include "Source/Fog/Memory.h"
#include "Source/Fog/Save.h"
#include "Source/Fog/Src/LogManager.h"
#include "Source/Storm/H/stpl.h"
#include "Source/StormMac/Win32Posix/Phone.h"
#include "Source/globals/globals.h"

namespace D2Win::Src::D2WinArchive {
D2FogArchiveStrc* MPQ_d2data = nullptr;
D2FogArchiveStrc* MPQ_patch_d2 = nullptr;
D2FogArchiveStrc* MPQ_d2exp = nullptr;
}  // namespace D2Win::Src::D2WinArchive

namespace Game::Main {
void* OperatorNewShim(uint32_t nSize) { return ::operator new(nSize); }
}  // namespace Game::Main

namespace Phone {
void NoteLoading(const char*, const void*, size_t) {}
void NoteSaved(bool) {}
void NoteTooLarge() {}
}  // namespace Phone

namespace {

using GameTable = TSExportTableSync<::SGAMEDATA, HSGAMEDATA__*, HSGAMEDATALOCK__*, CCritSect, 0>;

GameTable g_tGameTable;
int g_nInitState = 1;
bool g_bExpansionData = false;
::SGAMEDATA* g_apGames[4] = {};
std::string g_sSavedDir;

struct ItemCounts {
    int nTotal = 0;
    int nPlayer = 0;
    int nCorpse = 0;
    int nMerc = 0;
    int nGolem = 0;
};

struct LoadOutcome {
    int32_t nError = -1;
    ItemCounts tItems;
    const char* szFault = "";  // what went wrong after loading
    int nSaved = 0;            // bytes
    int nSent = 0;             // things
    int nCopied = 0;           // things
};

struct ChildResult {
    bool bExited = false;
    int nExitCode = 0;
    int nSignal = 0;
    bool bTimedOut = false;
    std::string sStdout;
    std::string sStderr;
};

int CountItemWithSockets(D2UnitStrc* pItem) {
    if (!pItem) {
        return 0;
    }
    int nCount = 1;
    if (pItem->pInventory) {
        for (D2UnitStrc* pSock = D2Common::INVENTORY::Inventory::GetFirstItem(pItem->pInventory); pSock;
             pSock = D2Common::INVENTORY::Inventory::GetNextItem(pSock)) {
            if (D2Common::INVENTORY::Inventory::GetCarriedItem(pSock)) {
                ++nCount;
            }
        }
    }
    return nCount;
}

int CountUnitItems(D2UnitStrc* pUnit) {
    if (!pUnit || !pUnit->pInventory) {
        return 0;
    }
    int nCount = 0;
    for (D2UnitStrc* pNode = D2Common::INVENTORY::Inventory::GetFirstItem(pUnit->pInventory); pNode;
         pNode = D2Common::INVENTORY::Inventory::GetNextItem(pNode)) {
        D2UnitStrc* pItem = D2Common::INVENTORY::Inventory::GetCarriedItem(pNode);
        if (pItem) {
            nCount += CountItemWithSockets(pItem);
        }
    }
    D2UnitStrc* pCursor = D2Common::INVENTORY::Inventory::INVENTORYGetHandItem(pUnit->pInventory);
    if (pCursor && UnitGetType(pCursor) == UNIT_ITEM) {
        nCount += CountItemWithSockets(pCursor);
    }
    return nCount;
}

ItemCounts CountAllPlayerItems(::SGAMEDATA* pGame, D2ClientStrc* pClient, D2UnitStrc* pPlayer) {
    ItemCounts t;
    if (!pPlayer) {
        return t;
    }
    t.nPlayer = CountUnitItems(pPlayer);
    if (pPlayer->pInventory) {
        for (D2CorpseStrc* pCorpse = D2Common::INVENTORY::Inventory::GetCorpse(pPlayer->pInventory); pCorpse;
             pCorpse = D2Common::INVENTORY::Inventory::GetNextCorpse(pCorpse)) {
            D2UnitStrc* pCorpseUnit =
                D2Game::UNIT::SUnit::FindUnitFromTable(pGame, UNIT_PLAYER, D2Common::INVENTORY::Inventory::RoomCorpseGetGUID(pCorpse));
            if (pCorpseUnit) {
                t.nCorpse += CountUnitItems(pCorpseUnit);
            }
        }
    }
    D2UnitStrc* pMerc = D2Game::PLAYER::PlayerPets::GetUnitPetByTypeId(pGame, pPlayer, PETTYPE_hireable, 1);
    if (pMerc) {
        t.nMerc = CountUnitItems(pMerc);
    }
    if (pClient && pClient->dwGolemGUID && pClient->dwGolemGUID != -1) {
        D2UnitStrc* pGolemItem = D2Game::UNIT::SUnit::FindUnitFromTable(pGame, UNIT_ITEM, pClient->dwGolemGUID);
        if (pGolemItem) {
            t.nGolem = CountItemWithSockets(pGolemItem);
        }
    }
    t.nTotal = t.nPlayer + t.nCorpse + t.nMerc + t.nGolem;
    return t;
}

// The parent names the last one when the game stops in it.
void Step(const char* szStep) {
    printf("STEP\t%s\n", szStep);
    fflush(stdout);
}

template <class Do>
void ForEachItem(D2UnitStrc* pUnit, const Do& fnDo) {
    if (!pUnit || !pUnit->pInventory) {
        return;
    }
    std::vector<D2UnitStrc*> aItems;
    for (D2UnitStrc* pNode = D2Common::INVENTORY::Inventory::GetFirstItem(pUnit->pInventory); pNode;
         pNode = D2Common::INVENTORY::Inventory::GetNextItem(pNode)) {
        aItems.push_back(D2Common::INVENTORY::Inventory::GetCarriedItem(pNode));
    }
    aItems.push_back(D2Common::INVENTORY::Inventory::INVENTORYGetHandItem(pUnit->pInventory));
    for (D2UnitStrc* pItem : aItems) {
        if (pItem && UnitGetType(pItem) == UNIT_ITEM) {
            fnDo(pItem);
        }
    }
}

void SendItem(D2ClientStrc* pClient, D2UnitStrc* pOwner, D2UnitStrc* pItem, LoadOutcome* pOut) {
    auto Fits = [pOut](D2UnitStrc* pOne) {
        uint8_t aBytes[1024];
        const int32_t nBytes = D2Common::ITEMS::Items::SerializeItem(pOne, aBytes, sizeof(aBytes), nullptr, 0, 0);
        if (nBytes <= 0 || nBytes > 0xFC - 0xD) {
            pOut->szFault = "too_large_to_send";
        }
        pOut->nSent++;
    };
    Fits(pItem);
    ForEachItem(pItem, Fits);
    D2Game::GAME::SCmd::SendItemUnitEx(pClient, pOwner, pItem, 6, (eD2ItemFlag)0, 0);
}

void CopyItem(::SGAMEDATA* pGame, D2UnitStrc* pItem, LoadOutcome* pOut) {
    static const auto kWhole = (D2StatListExStrc*)1;
    uint8_t aBytes[4096];
    // On the ground its place takes more room (SUnitInactive.cpp).
    const auto tMode = pItem->eAnimMode;
    pItem->eAnimMode.eItemMode = eD2ItemAnimMode_ns::Ground;
    const int32_t nOnGround = D2Common::ITEMS::Items::SerializeItem(pItem, aBytes, sizeof(aBytes), kWhole, 1, 0);
    pItem->eAnimMode = tMode;
    if (nOnGround <= 0 || nOnGround > 0x400) {
        pOut->szFault = "too_large_to_copy";
    }
    D2UnitStrc* pCopy = D2Game::ITEMS::Items::Drop::DuplicateFromSerializedData(pGame, pItem, nullptr, 1);
    if (CountItemWithSockets(pCopy) != CountItemWithSockets(pItem)) {
        pOut->szFault = "copy_differs";
    }
    pOut->nCopied += CountItemWithSockets(pCopy);
}

// What the game does with a character it has loaded: save it, tell the others of its things, copy them.
void UseLoaded(::SGAMEDATA* pGame, D2ClientStrc* pClient, D2UnitStrc* pPlayer, LoadOutcome* pOut) {
    Step("save");
    std::vector<uint8_t> aSaved(0x10000);
    if (D2Game::PLAYER::PlayerSave2::CreateSaveFile(pGame, pPlayer, aSaved.data(), &pOut->nSaved, (int32_t)aSaved.size(), 0, 0) != 0) {
        pOut->szFault = "not_saved";
    } else if (!g_sSavedDir.empty()) {
        char szSum[16];
        snprintf(szSum, sizeof(szSum), "%08x", Fog::Save::CalcChecksum(aSaved.data(), (uint32_t)pOut->nSaved));
        if (FILE* pFile = fopen((g_sSavedDir + "/" + szSum + ".d2s").c_str(), "wb")) {
            fwrite(aSaved.data(), 1, (size_t)pOut->nSaved, pFile);
            fclose(pFile);
        }
    }

    std::vector<std::pair<const char*, D2UnitStrc*>> aOwners = {{"player", pPlayer}};
    if (pPlayer->pInventory) {
        for (D2CorpseStrc* pCorpse = D2Common::INVENTORY::Inventory::GetCorpse(pPlayer->pInventory); pCorpse;
             pCorpse = D2Common::INVENTORY::Inventory::GetNextCorpse(pCorpse)) {
            aOwners.push_back({"body", D2Game::UNIT::SUnit::FindUnitFromTable(
                                           pGame, UNIT_PLAYER, D2Common::INVENTORY::Inventory::RoomCorpseGetGUID(pCorpse))});
        }
    }
    aOwners.push_back({"mercenary", D2Game::PLAYER::PlayerPets::GetUnitPetByTypeId(pGame, pPlayer, PETTYPE_hireable, 1)});
    D2UnitStrc* pGolemItem = nullptr;
    if (pClient->dwGolemGUID && pClient->dwGolemGUID != -1) {
        pGolemItem = D2Game::UNIT::SUnit::FindUnitFromTable(pGame, UNIT_ITEM, pClient->dwGolemGUID);
    }

    for (const auto& tOwner : aOwners) {
        D2UnitStrc* const pOwner = tOwner.second;
        Step((std::string("send_") + tOwner.first).c_str());
        ForEachItem(pOwner, [&](D2UnitStrc* pItem) { SendItem(pClient, pOwner, pItem, pOut); });
    }
    if (pGolemItem) {
        Step("send_golem");
        SendItem(pClient, pPlayer, pGolemItem, pOut);
    }
    for (const auto& [szOwner, pOwner] : aOwners) {
        Step((std::string("copy_") + szOwner).c_str());
        ForEachItem(pOwner, [&](D2UnitStrc* pItem) { CopyItem(pGame, pItem, pOut); });
    }
    if (pGolemItem) {
        Step("copy_golem");
        CopyItem(pGame, pGolemItem, pOut);
    }
    Step("leave");
}

bool HasMpqDir(const std::string& sDir) {
    if (sDir.empty()) {
        return false;
    }
    DIR* pDir = opendir(sDir.c_str());
    if (!pDir) {
        return false;
    }
    bool bFound = false;
    while (struct dirent* pEnt = readdir(pDir)) {
        if (strcasecmp(pEnt->d_name, "d2data.mpq") == 0) {
            bFound = true;
            break;
        }
    }
    closedir(pDir);
    return bFound;
}

::SGAMEDATA* CreateLockedGame(const char* szName, bool bExpansion, bool bHardcore) {
    uint32_t nFlags = 0x04;
    if (bExpansion) {
        nFlags |= ARENAFLAG_Expansion;
    }
    if (bHardcore) {
        nFlags |= 0x800;
    }
    uint16_t nServerToken = 0;
    char szGame[32];
    char szEmpty[4] = "";
    snprintf(szGame, sizeof(szGame), "%s", szName);
    if (!D2Game::GAME::Server::CreateBattleNetGame(szGame, szEmpty, szEmpty, (eD2ArenaFlags)nFlags, 0, 0, 0, &nServerToken) ||
        !nServerToken) {
        return nullptr;
    }
    uint32_t nHashToken = D2Game::GAME::Server::QServerFindGameTokenByName(szGame);
    ::SGAMEDATA* pGame = D2Game::GAME::Server::QServerFindAndLockGame(nHashToken);
    if (!pGame) {
        return nullptr;
    }
    D2Common::Seed::InitSeedParam666(&pGame->pInitSeed, 12345);
    pGame->nGameType = SGAMETYPE_LAN_HOST;
    return pGame;
}

int32_t DiscardSendPacket(uint8_t, int32_t, const char*, uint32_t nSize) {
    return (int32_t)nSize;
}

bool InitServerTablesAndGames(const std::string& sMpqDir) {
    setenv("D2_MPQ_DIR", sMpqDir.c_str(), 1);
    D2FogArchiveStrc* pData = D2Hell::ArchiveLoadMPQ((char*)"d2data.mpq", 0, nullptr, 1000);
    if (!pData) {
        fprintf(stderr, "FAIL: could not open d2data.mpq in %s\n", sMpqDir.c_str());
        return false;
    }
    D2FogArchiveStrc* pExp = D2Hell::ArchiveLoadMPQ((char*)"d2exp.mpq", 0, nullptr, 3000);
    D2FogArchiveStrc* pPatch = D2Hell::ArchiveLoadMPQ((char*)"patch_d2.mpq", 0, nullptr, 5000);
    D2Win::Src::D2WinArchive::MPQ_d2data = pData;
    D2Win::Src::D2WinArchive::MPQ_d2exp = pExp;
    D2Win::Src::D2WinArchive::MPQ_patch_d2 = pPatch;

    g_bExpansionData = (pExp != nullptr) && (Fog::D2CheckExpansionGame() != 0);
    Fog::Memory::InitMemoryManagers(nullptr);
    Fog::Memory::SetPoolIdForMemoryManager(nullptr, 1);
    D2Common::DATATBLS::DataTbls::SgtDataTableSetupIfUseTxt(1);
    if (!D2Lang::StrTable::strtable::TablesLoadStrings(nullptr, nullptr, g_bExpansionData ? 1 : 0)) {
        fprintf(stderr, "FAIL: TablesLoadStrings failed\n");
        return false;
    }
    D2Common::DATATBLS::DataTbls::InitTxtFiles(nullptr, 0, 1);
    D2Net::Game::Server::gpfnSendPacketHook = &DiscardSendPacket;
    D2Net::Game::Server::QServerCreateAndInit(CONNECTIONTYPE_SINGLEPLAYER, GAMETYPE_SINGLEPLAYER);
    D2Game::GAME::Server::QServerSetGlobalInstance(&g_tGameTable, &g_nInitState);
    D2Game::GAME::Server::QServerInitServerState();

    g_apGames[0] = CreateLockedGame("c1_cl_sc", false, false);
    g_apGames[1] = CreateLockedGame("c1_cl_hc", false, true);
    if (!g_apGames[0] || !g_apGames[1]) {
        fprintf(stderr, "FAIL: could not create classic games\n");
        return false;
    }
    if (g_bExpansionData) {
        g_apGames[2] = CreateLockedGame("c1_ex_sc", true, false);
        g_apGames[3] = CreateLockedGame("c1_ex_hc", true, true);
        if (!g_apGames[2] || !g_apGames[3]) {
            fprintf(stderr, "FAIL: could not create expansion games\n");
            return false;
        }
    }
    return true;
}

bool ReadFileBytes(const std::string& sPath, std::vector<uint8_t>* paOut) {
    FILE* pFile = fopen(sPath.c_str(), "rb");
    if (!pFile) {
        return false;
    }
    if (fseek(pFile, 0, SEEK_END) != 0) {
        fclose(pFile);
        return false;
    }
    long nLen = ftell(pFile);
    if (nLen < 0 || fseek(pFile, 0, SEEK_SET) != 0) {
        fclose(pFile);
        return false;
    }
    paOut->resize((size_t)nLen);
    if (nLen > 0 && fread(paOut->data(), 1, (size_t)nLen, pFile) != (size_t)nLen) {
        fclose(pFile);
        return false;
    }
    fclose(pFile);
    return true;
}

LoadOutcome LoadOneBuffer(const uint8_t* pData, size_t nSize, uint32_t nClientId) {
    LoadOutcome tOut;
    Step("load");
    // Allocate at exact file size so ASan places redzones directly adjacent to the input buffer.
    uint8_t* pExact = (uint8_t*)malloc(nSize > 0 ? nSize : 1);
    if (!pExact) {
        tOut.nError = -2;
        return tOut;
    }
    if (nSize > 0) {
        memcpy(pExact, pData, nSize);
    }

    char szName[16] = "TestChar";
    uint8_t nClass = 0;
    bool bExpansion = g_bExpansionData;
    bool bHardcore = false;
    if (nSize >= 0x30 && memcmp(pExact, "\x55\xaa\x55\xaa", 4) == 0) {
        uint32_t nVersion = 0;
        memcpy(&nVersion, pExact + 4, 4);
        size_t nNameOff = (nVersion <= 0x5b) ? 0x08 : 0x14;
        if (nSize >= nNameOff + 16) {
            char szRaw[16];
            memcpy(szRaw, pExact + nNameOff, 15);
            szRaw[15] = '\0';
            if (szRaw[0] != '\0') {
                snprintf(szName, sizeof(szName), "%s", szRaw);
            }
        }
        if (nVersion > 0x5b && nSize >= 0x2c) {
            uint32_t nStatus = 0;
            memcpy(&nStatus, pExact + 0x24, 4);
            bExpansion = ((nStatus & 0x20) != 0) && g_bExpansionData;
            bHardcore = (nStatus & 0x04) != 0;
            nClass = pExact[0x28];
        } else if (nVersion <= 0x5b && nSize >= 0x24) {
            uint32_t nStatus = 0;
            memcpy(&nStatus, pExact + 0x18, 4);
            bExpansion = ((nStatus & 0x20) != 0) && g_bExpansionData;
            bHardcore = (nStatus & 0x04) != 0;
            nClass = pExact[0x22];
        }
    }

    int nGameIdx = (bExpansion ? 2 : 0) + (bHardcore ? 1 : 0);
    ::SGAMEDATA* pGame = g_apGames[nGameIdx] ? g_apGames[nGameIdx] : g_apGames[0];
    char szAccount[16] = "";
    D2ClientStrc* pClient = D2Game::GAME::Clients::CreateClient(pGame, nClientId, nClass, szName, szAccount, 1, 0, 0, 0);
    if (!pClient) {
        free(pExact);
        tOut.nError = -3;
        return tOut;
    }
    D2Game::GAME::Clients::SetCientFlag0x01(pClient);

    D2UnitStrc* pUnit = nullptr;
    int32_t nResult = D2Game::PLAYER::PlayerSave::LoadPlayerFromSaveFile(
        pGame, pClient, (D2SaveFileHeaderStrc*)pExact, (uint32_t)nSize, &pUnit, nullptr, 0, 0);
    if (nResult == 0 && pUnit) {
        D2Game::Quests::QUESTS::OnPlayerJoinGame(pGame, pUnit, 0);
        D2Game::SKILLS::SkillsServer::UpdatePassivesAndPets(pUnit);
        tOut.tItems = CountAllPlayerItems(pGame, pClient, pUnit);
        UseLoaded(pGame, pClient, pUnit, &tOut);
    }
    tOut.nError = nResult;

    D2Game::GAME::Clients::CleanUpClient(pGame, nClientId, 0);
    free(pExact);
    return tOut;
}

void CloseInheritedPipes(int nKeepFd) {
    // Drop inherited sanitizer symbolizer pipes and sibling worker pipes after fork while keeping MPQ regular files.
    struct stat tSt;
    for (int nFd = 3; nFd < 1024; ++nFd) {
        if (nFd == nKeepFd) {
            continue;
        }
        if (fstat(nFd, &tSt) == 0 && (S_ISFIFO(tSt.st_mode) || S_ISSOCK(tSt.st_mode))) {
            close(nFd);
        }
    }
}

ChildResult RunBatchInFork(const std::vector<std::string>& aFiles, const std::vector<std::vector<uint8_t>>* paRawBuffers,
                           int nTimeoutSec) {
    ChildResult tRes;
    int aOutPipe[2];
    int aErrPipe[2];
    if (pipe(aOutPipe) != 0 || pipe(aErrPipe) != 0) {
        tRes.sStderr = "pipe() failed";
        return tRes;
    }

    fflush(stdout);
    fflush(stderr);
    pid_t nPid = fork();
    if (nPid < 0) {
        close(aOutPipe[0]);
        close(aOutPipe[1]);
        close(aErrPipe[0]);
        close(aErrPipe[1]);
        tRes.sStderr = "fork() failed";
        return tRes;
    }

    if (nPid == 0) {
        close(aOutPipe[0]);
        close(aErrPipe[0]);
        dup2(aOutPipe[1], STDOUT_FILENO);
        dup2(aErrPipe[1], STDERR_FILENO);
        close(aOutPipe[1]);
        close(aErrPipe[1]);
        CloseInheritedPipes(-1);
        Fog::Src::LogManager::StartLogWriterThread();

        uint32_t nClientId = 100;
        for (size_t i = 0; i < aFiles.size(); ++i) {
            std::vector<uint8_t> aBuf;
            const uint8_t* pBytes = nullptr;
            size_t nBytes = 0;
            if (paRawBuffers) {
                pBytes = (*paRawBuffers)[i].data();
                nBytes = (*paRawBuffers)[i].size();
            } else {
                if (!ReadFileBytes(aFiles[i], &aBuf)) {
                    printf("FILE\t%zu\tread_error\t-1\t0\tp=0,c=0,m=0,g=0\n", i);
                    fflush(stdout);
                    continue;
                }
                pBytes = aBuf.data();
                nBytes = aBuf.size();
            }
            LoadOutcome tOut = LoadOneBuffer(pBytes, nBytes, nClientId++);
            printf("FILE\t%zu\t%s%s%s\t%d\t%d\tp=%d,c=%d,m=%d,g=%d,saved=%d,sent=%d,copied=%d\n", i,
                   tOut.nError == 0 ? "loaded" : "refused", *tOut.szFault ? "+" : "", tOut.szFault, (int)tOut.nError,
                   tOut.tItems.nTotal, tOut.tItems.nPlayer, tOut.tItems.nCorpse, tOut.tItems.nMerc, tOut.tItems.nGolem,
                   tOut.nSaved, tOut.nSent, tOut.nCopied);
            fflush(stdout);
        }
        _exit(0);
    }

    close(aOutPipe[1]);
    close(aErrPipe[1]);
    fcntl(aOutPipe[0], F_SETFL, O_NONBLOCK);
    fcntl(aErrPipe[0], F_SETFL, O_NONBLOCK);

    bool bOutOpen = true;
    bool bErrOpen = true;
    struct timespec tStart;
    clock_gettime(CLOCK_MONOTONIC, &tStart);

    while (bOutOpen || bErrOpen) {
        struct timespec tNow;
        clock_gettime(CLOCK_MONOTONIC, &tNow);
        double dElapsed = (tNow.tv_sec - tStart.tv_sec) + (tNow.tv_nsec - tStart.tv_nsec) * 1e-9;
        if (dElapsed >= nTimeoutSec) {
            kill(nPid, SIGKILL);
            tRes.bTimedOut = true;
            break;
        }
        struct pollfd aFds[2];
        int nFds = 0;
        if (bOutOpen) {
            aFds[nFds].fd = aOutPipe[0];
            aFds[nFds].events = POLLIN;
            ++nFds;
        }
        if (bErrOpen) {
            aFds[nFds].fd = aErrPipe[0];
            aFds[nFds].events = POLLIN;
            ++nFds;
        }
        int nRemMs = (int)((nTimeoutSec - dElapsed) * 1000.0);
        if (nRemMs < 10) {
            nRemMs = 10;
        }
        int nReady = poll(aFds, (nfds_t)nFds, nRemMs > 250 ? 250 : nRemMs);
        if (nReady > 0) {
            char aTmp[4096];
            for (int i = 0; i < nFds; ++i) {
                if (aFds[i].revents & (POLLIN | POLLHUP | POLLERR)) {
                    ssize_t nRead = read(aFds[i].fd, aTmp, sizeof(aTmp));
                    if (nRead > 0) {
                        if (aFds[i].fd == aOutPipe[0]) {
                            tRes.sStdout.append(aTmp, (size_t)nRead);
                        } else {
                            tRes.sStderr.append(aTmp, (size_t)nRead);
                        }
                    } else if (nRead == 0 || (nRead < 0 && errno != EAGAIN && errno != EINTR)) {
                        if (aFds[i].fd == aOutPipe[0]) {
                            bOutOpen = false;
                        } else {
                            bErrOpen = false;
                        }
                    }
                }
            }
        }
    }

    close(aOutPipe[0]);
    close(aErrPipe[0]);

    int nStatus = 0;
    while (waitpid(nPid, &nStatus, 0) < 0 && errno == EINTR) {
    }
    if (WIFEXITED(nStatus)) {
        tRes.bExited = true;
        tRes.nExitCode = WEXITSTATUS(nStatus);
    } else if (WIFSIGNALED(nStatus)) {
        tRes.nSignal = WTERMSIG(nStatus);
    }
    return tRes;
}

std::string DetectSanitizerKind(const std::string& sErr) {
    if (sErr.find("ERROR: AddressSanitizer") != std::string::npos) {
        return "asan";
    }
    if (sErr.find("ERROR: LeakSanitizer") != std::string::npos) {
        return "lsan";
    }
    if (sErr.find("runtime error:") != std::string::npos) {
        return "ubsan";
    }
    if (sErr.find("Unrecoverable") != std::string::npos || sErr.find("MessageBox [") != std::string::npos ||
        sErr.find("Assertion") != std::string::npos || sErr.find("HALT") != std::string::npos) {
        return "halt";
    }
    return "";
}

std::string FirstInterestingLine(const std::string& sErr) {
    auto Clean = [](std::string s) {
        for (char& c : s) {
            if (c == '\t') {
                c = ' ';
            }
        }
        return s;
    };
    size_t nPos = 0;
    std::string sFallback;
    std::string sSecondary;
    while (nPos < sErr.size()) {
        size_t nEnd = sErr.find('\n', nPos);
        if (nEnd == std::string::npos) {
            nEnd = sErr.size();
        }
        std::string sLine = sErr.substr(nPos, nEnd - nPos);
        while (!sLine.empty() && (sLine.back() == '\r' || sLine.back() == ' ')) {
            sLine.pop_back();
        }
        if (!sLine.empty()) {
            if (sFallback.empty()) {
                sFallback = sLine;
            }
            if (sLine.find("ERROR: AddressSanitizer") != std::string::npos ||
                sLine.find("SUMMARY: AddressSanitizer") != std::string::npos ||
                sLine.find("[HALT]") != std::string::npos || sLine.find("Unrecoverable") != std::string::npos) {
                return Clean(sLine);
            }
            if (sSecondary.empty() &&
                (sLine.find("ERROR:") != std::string::npos || sLine.find("runtime error:") != std::string::npos ||
                 sLine.find("SUMMARY:") != std::string::npos || sLine.find("MessageBox") != std::string::npos)) {
                sSecondary = sLine;
            }
        }
        nPos = nEnd + 1;
    }
    return Clean(sSecondary.empty() ? sFallback : sSecondary);
}

std::string SanitizeReportName(const std::string& sPath, size_t nIndex) {
    std::string sBase = sPath;
    size_t nSlash = sBase.find_last_of('/');
    if (nSlash != std::string::npos) {
        sBase = sBase.substr(nSlash + 1);
    }
    std::string sClean;
    for (char c : sBase) {
        if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '-' || c == '.') {
            sClean.push_back(c);
        } else {
            sClean.push_back('_');
        }
    }
    char szPrefix[32];
    snprintf(szPrefix, sizeof(szPrefix), "%04zu_", nIndex);
    return std::string(szPrefix) + sClean + ".report.txt";
}

// The game's file functions see another current folder than the shell's.
std::string FullPath(const std::string& sPath) {
    char szHere[PATH_MAX];
    if (sPath.empty() || sPath[0] == '/' || !getcwd(szHere, sizeof(szHere))) {
        return sPath;
    }
    return std::string(szHere) + "/" + sPath;
}

struct FileReport {
    std::string sFile;
    std::string sStatus;
    int nErrCode = 0;
    int nItems = 0;
    std::string sDetail;
    std::string sNote;
};

bool ParseChildLines(const std::string& sOut, size_t nExpected, std::vector<FileReport>* paOut) {
    paOut->assign(nExpected, FileReport{});
    std::vector<bool> abSeen(nExpected, false);
    size_t nPos = 0;
    while (nPos < sOut.size()) {
        size_t nEnd = sOut.find('\n', nPos);
        if (nEnd == std::string::npos) {
            nEnd = sOut.size();
        }
        std::string sLine = sOut.substr(nPos, nEnd - nPos);
        nPos = nEnd + 1;
        if (sLine.rfind("FILE\t", 0) != 0) {
            continue;
        }
        size_t nIdx = 0;
        char szStatus[64] = "";
        int nErr = 0;
        int nItems = 0;
        char szDetail[128] = "";
        if (sscanf(sLine.c_str(), "FILE\t%zu\t%63s\t%d\t%d\t%127s", &nIdx, szStatus, &nErr, &nItems, szDetail) == 5 &&
            nIdx < nExpected) {
            (*paOut)[nIdx].sStatus = szStatus;
            (*paOut)[nIdx].nErrCode = nErr;
            (*paOut)[nIdx].nItems = nItems;
            (*paOut)[nIdx].sDetail = szDetail;
            abSeen[nIdx] = true;
        }
    }
    for (bool b : abSeen) {
        if (!b) {
            return false;
        }
    }
    return true;
}

FileReport IsolateSingleFile(const std::string& sFile, const std::vector<uint8_t>* pRaw, size_t nGlobalIdx,
                             const std::string& sReportDir, int nTimeoutSec) {
    std::vector<std::string> aOne = {sFile};
    std::vector<std::vector<uint8_t>> aRaw;
    if (pRaw) {
        aRaw.push_back(*pRaw);
    }
    ChildResult tRes = RunBatchInFork(aOne, pRaw ? &aRaw : nullptr, nTimeoutSec);
    std::vector<FileReport> aParsed;
    bool bParsed = ParseChildLines(tRes.sStdout, 1, &aParsed);
    FileReport tRep = bParsed ? aParsed[0] : FileReport{};
    tRep.sFile = sFile;
    if (tRep.sDetail.empty()) {
        tRep.sDetail = "p=0,c=0,m=0,g=0";
    }

    std::string sSan = DetectSanitizerKind(tRes.sStderr);
    bool bCleanExit = !tRes.bTimedOut && tRes.bExited && tRes.nExitCode == 0;
    if (!bCleanExit || !sSan.empty() || !bParsed) {
        std::string sFault;
        if (tRes.bTimedOut) {
            sFault = "timeout";
        } else if (!sSan.empty()) {
            sFault = sSan;
        } else if (tRes.nSignal) {
            char szSig[32];
            snprintf(szSig, sizeof(szSig), "sig%d", tRes.nSignal);
            sFault = szSig;
        } else if (!tRes.bExited || tRes.nExitCode != 0) {
            char szEx[32];
            snprintf(szEx, sizeof(szEx), "exit%d", tRes.nExitCode);
            sFault = szEx;
        } else {
            sFault = "no_output";
        }

        if (bParsed && !tRep.sStatus.empty()) {
            tRep.sStatus = tRep.sStatus + "+" + sFault;
        } else {
            tRep.sStatus = sFault;
            tRep.nErrCode = tRes.nSignal ? -tRes.nSignal : (tRes.bExited ? tRes.nExitCode : -1);
        }

        std::string sSummary = FirstInterestingLine(tRes.sStderr);
        if (!bParsed) {
            const size_t nStep = tRes.sStdout.rfind("STEP\t");
            if (nStep != std::string::npos) {
                const size_t nName = nStep + 5;
                tRep.sDetail = "in=" + tRes.sStdout.substr(nName, tRes.sStdout.find('\n', nName) - nName);
            }
        }
        if (!sReportDir.empty() && !tRes.sStderr.empty()) {
            mkdir(sReportDir.c_str(), 0755);
            std::string sRepPath = sReportDir + "/" + SanitizeReportName(sFile, nGlobalIdx);
            FILE* pOut = fopen(sRepPath.c_str(), "wb");
            if (pOut) {
                fprintf(pOut, "file: %s\nstatus: %s\n\n%s", sFile.c_str(), tRep.sStatus.c_str(), tRes.sStderr.c_str());
                fclose(pOut);
                tRep.sNote = sRepPath + (sSummary.empty() ? "" : " | " + sSummary);
            } else {
                tRep.sNote = sSummary;
            }
        } else {
            tRep.sNote = sSummary;
        }
    }
    return tRep;
}

std::vector<FileReport> ProcessBatch(const std::vector<std::string>& aBatch, size_t nBaseIdx, const std::string& sReportDir,
                                     int nTimeoutSec) {
    ChildResult tRes = RunBatchInFork(aBatch, nullptr, nTimeoutSec);
    std::string sSan = DetectSanitizerKind(tRes.sStderr);
    std::vector<FileReport> aParsed;
    if (!tRes.bTimedOut && tRes.bExited && tRes.nExitCode == 0 && sSan.empty() &&
        ParseChildLines(tRes.sStdout, aBatch.size(), &aParsed)) {
        for (size_t i = 0; i < aBatch.size(); ++i) {
            aParsed[i].sFile = aBatch[i];
        }
        return aParsed;
    }

    // Re-run failing or sanitizer-flagged batches one by one so each report names the exact file.
    std::vector<FileReport> aIsolated;
    aIsolated.reserve(aBatch.size());
    for (size_t i = 0; i < aBatch.size(); ++i) {
        aIsolated.push_back(IsolateSingleFile(aBatch[i], nullptr, nBaseIdx + i, sReportDir, nTimeoutSec));
    }
    return aIsolated;
}

void CollectD2sFiles(const std::string& sPath, std::vector<std::string>* paFiles) {
    struct stat tSt;
    if (stat(sPath.c_str(), &tSt) != 0) {
        fprintf(stderr, "warn: cannot stat %s\n", sPath.c_str());
        return;
    }
    if (S_ISREG(tSt.st_mode)) {
        paFiles->push_back(sPath);
        return;
    }
    if (!S_ISDIR(tSt.st_mode)) {
        return;
    }
    DIR* pDir = opendir(sPath.c_str());
    if (!pDir) {
        return;
    }
    std::vector<std::string> aEntries;
    while (struct dirent* pEnt = readdir(pDir)) {
        if (strcmp(pEnt->d_name, ".") == 0 || strcmp(pEnt->d_name, "..") == 0) {
            continue;
        }
        aEntries.push_back(pEnt->d_name);
    }
    closedir(pDir);
    std::sort(aEntries.begin(), aEntries.end());
    for (const std::string& sName : aEntries) {
        std::string sFull = sPath + "/" + sName;
        struct stat tChild;
        if (lstat(sFull.c_str(), &tChild) != 0 || S_ISLNK(tChild.st_mode)) {
            continue;
        }
        if (S_ISDIR(tChild.st_mode)) {
            CollectD2sFiles(sFull, paFiles);
        } else if (S_ISREG(tChild.st_mode) && sName.size() >= 4 &&
                   strcasecmp(sName.c_str() + sName.size() - 4, ".d2s") == 0) {
            paFiles->push_back(sFull);
        }
    }
}

void SealSave(std::vector<uint8_t>* paBytes) {
    if (paBytes->size() < 16) {
        return;
    }
    uint32_t nSize = (uint32_t)paBytes->size();
    memcpy(paBytes->data() + 8, &nSize, 4);
    memset(paBytes->data() + 12, 0, 4);
    uint32_t nSum = Fog::Save::CalcChecksum(paBytes->data(), nSize);
    memcpy(paBytes->data() + 12, &nSum, 4);
}

std::vector<uint8_t> MakeMinimalNeverPlayed(uint8_t nClass, bool bExpansion) {
    std::vector<uint8_t> aBuf(0x14f, 0);
    uint32_t nMagic = 0xaa55aa55;
    uint32_t nVer = 0x60;
    memcpy(aBuf.data() + 0, &nMagic, 4);
    memcpy(aBuf.data() + 4, &nVer, 4);
    memcpy(aBuf.data() + 0x14, "SelfTest", 8);
    uint32_t nStatus = 0x01 | (bExpansion ? 0x20u : 0u);
    memcpy(aBuf.data() + 0x24, &nStatus, 4);
    aBuf[0x28] = nClass;
    aBuf[0x29] = 0x10;
    aBuf[0x2a] = 0x1e;
    aBuf[0x2b] = 1;
    for (int i = 0; i < 16; ++i) {
        uint16_t nNone = 0xffff;
        memcpy(aBuf.data() + 0x38 + i * 4, &nNone, 2);
    }
    SealSave(&aBuf);
    return aBuf;
}

std::vector<uint8_t> MakeTruncatedAfterHeader(bool bExpansion) {
    // Valid header with never-played bit cleared and truncated quests block (missing bytes past header).
    std::vector<uint8_t> aBuf = MakeMinimalNeverPlayed(1, bExpansion);
    uint32_t nStatus = bExpansion ? 0x20u : 0u;
    memcpy(aBuf.data() + 0x24, &nStatus, 4);
    aBuf.insert(aBuf.end(), {'W', 'o', 'o', '!', 6, 0, 0, 0});
    SealSave(&aBuf);
    return aBuf;
}

std::vector<uint8_t> MakeClass7Played(bool bExpansion) {
    // Spec 6.2 row 4: class 7 slips past ParseHeaderAndCreateUnit's `nPlayerClassId > 7` check.
    std::vector<uint8_t> aBuf = MakeMinimalNeverPlayed(7, bExpansion);
    uint32_t nStatus = bExpansion ? 0x20u : 0u;
    memcpy(aBuf.data() + 0x24, &nStatus, 4);
    // Quests (0x12a) + Waypoints (0x50) + NPC (0x34) + empty stats ("gf" + 0x1ff) + skills ("if" + 30 zero bytes).
    size_t nQ = aBuf.size();
    aBuf.resize(nQ + 0x12a, 0);
    memcpy(aBuf.data() + nQ, "Woo!", 4);
    uint32_t nQVer = 6;
    uint16_t nQSz = 0x12a;
    memcpy(aBuf.data() + nQ + 4, &nQVer, 4);
    memcpy(aBuf.data() + nQ + 8, &nQSz, 2);

    size_t nW = aBuf.size();
    aBuf.resize(nW + 0x50, 0);
    memcpy(aBuf.data() + nW, "WS", 2);
    uint32_t nWVer = 1;
    uint16_t nWSz = 0x50;
    memcpy(aBuf.data() + nW + 2, &nWVer, 4);
    memcpy(aBuf.data() + nW + 6, &nWSz, 2);

    size_t nN = aBuf.size();
    aBuf.resize(nN + 0x34, 0);
    uint16_t nNMagic = 0x7701;
    uint16_t nNSz = 0x34;
    memcpy(aBuf.data() + nN, &nNMagic, 2);
    memcpy(aBuf.data() + nN + 2, &nNSz, 2);

    aBuf.insert(aBuf.end(), {'g', 'f', 0xff, 0x01});
    aBuf.insert(aBuf.end(), {'i', 'f'});
    aBuf.resize(aBuf.size() + 30, 0);
    aBuf.insert(aBuf.end(), {'J', 'M', 0, 0, 'J', 'M', 0, 0});
    if (bExpansion) {
        aBuf.insert(aBuf.end(), {'j', 'f', 'k', 'f', 0});
    }
    SealSave(&aBuf);
    return aBuf;
}

std::vector<uint8_t> MakeTruncatedItemOverrun(bool bExpansion) {
    // Played Sorceress cut off mid-item so the item bitstream reader reads past malloc(nSize).
    std::vector<uint8_t> aBuf = MakeClass7Played(bExpansion);
    aBuf[0x28] = 1;
    aBuf.resize(aBuf.size() - (bExpansion ? 13 : 8));
    aBuf.insert(aBuf.end(), {'J', 'M', 1, 0, 'J', 'M', 0x10, 0x00, 0x00, 0x00});
    SealSave(&aBuf);
    return aBuf;
}

int RunSelfTest(const std::string& sReportDir) {
    int nFail = 0;
    auto aValid = MakeMinimalNeverPlayed(1, g_bExpansionData);
    FileReport r1 = IsolateSingleFile("selftest:valid_never_played", &aValid, 0, sReportDir, 30);
    printf("%s\t%s\t%d\t%d\t%s\t%s\n", r1.sFile.c_str(), r1.sStatus.c_str(), r1.nErrCode, r1.nItems, r1.sDetail.c_str(),
           r1.sNote.c_str());
    if ((r1.sStatus != "loaded" && r1.sStatus != "loaded+ubsan") || r1.nErrCode != 0 || r1.nItems <= 0 ||
        r1.sDetail.find(",saved=0,") != std::string::npos || r1.sDetail.find("sent=0,") != std::string::npos ||
        r1.sDetail.find("copied=0") != std::string::npos) {
        fprintf(stderr, "FAIL: valid never-played save did not load, save, send and copy cleanly\n");
        ++nFail;
    }

    auto aTrunc = MakeTruncatedAfterHeader(g_bExpansionData);
    FileReport r2 = IsolateSingleFile("selftest:truncated_quests", &aTrunc, 1, sReportDir, 30);
    printf("%s\t%s\t%d\t%d\t%s\t%s\n", r2.sFile.c_str(), r2.sStatus.c_str(), r2.nErrCode, r2.nItems, r2.sDetail.c_str(),
           r2.sNote.c_str());
    if (r2.sStatus == "loaded") {
        fprintf(stderr, "FAIL: truncated save was unexpectedly accepted\n");
        ++nFail;
    }

    auto aClass7 = MakeClass7Played(g_bExpansionData);
    FileReport r3 = IsolateSingleFile("selftest:class7_row4", &aClass7, 2, sReportDir, 30);
    printf("%s\t%s\t%d\t%d\t%s\t%s\n", r3.sFile.c_str(), r3.sStatus.c_str(), r3.nErrCode, r3.nItems, r3.sDetail.c_str(),
           r3.sNote.c_str());
    if (r3.sStatus == "loaded") {
        fprintf(stderr, "FAIL: class 7 save loaded cleanly without error or fault\n");
        ++nFail;
    }

    auto aTruncItem = MakeTruncatedItemOverrun(g_bExpansionData);
    FileReport r4 = IsolateSingleFile("selftest:truncated_item", &aTruncItem, 3, sReportDir, 30);
    printf("%s\t%s\t%d\t%d\t%s\t%s\n", r4.sFile.c_str(), r4.sStatus.c_str(), r4.nErrCode, r4.nItems, r4.sDetail.c_str(),
           r4.sNote.c_str());
    if (r4.sStatus == "loaded") {
        fprintf(stderr, "FAIL: truncated item save loaded cleanly without error or fault\n");
        ++nFail;
    }
    return nFail ? 1 : 0;
}

}  // namespace

int main(int argc, char** argv) {
    std::string sMpqDir;
    std::string sReportDir;
    int nJobs = 4;
    int nBatch = 16;
    int nTimeoutSec = 30;
    bool bSelfTest = false;
    std::vector<std::string> aInputs;

    for (int i = 1; i < argc; ++i) {
        if (strcmp(argv[i], "--mpq") == 0 && i + 1 < argc) {
            sMpqDir = FullPath(argv[++i]);
        } else if (strcmp(argv[i], "--report-dir") == 0 && i + 1 < argc) {
            sReportDir = FullPath(argv[++i]);
        } else if (strcmp(argv[i], "--saved-dir") == 0 && i + 1 < argc) {
            g_sSavedDir = FullPath(argv[++i]);
        } else if (strcmp(argv[i], "--jobs") == 0 && i + 1 < argc) {
            nJobs = atoi(argv[++i]);
        } else if (strcmp(argv[i], "--batch") == 0 && i + 1 < argc) {
            nBatch = atoi(argv[++i]);
        } else if (strcmp(argv[i], "--timeout") == 0 && i + 1 < argc) {
            nTimeoutSec = atoi(argv[++i]);
        } else if (strcmp(argv[i], "--selftest") == 0) {
            bSelfTest = true;
        } else if (strcmp(argv[i], "-h") == 0 || strcmp(argv[i], "--help") == 0) {
            printf("usage: %s [--mpq DIR] [--jobs N] [--batch N] [--timeout SEC] [--report-dir DIR] [--saved-dir DIR] [--selftest] [FILE_OR_DIR ...]\n",
                   argv[0]);
            return 0;
        } else {
            aInputs.push_back(FullPath(argv[i]));
        }
    }

    if (sMpqDir.empty()) {
        if (const char* szEnv = getenv("D2_MPQ_DIR"); szEnv && *szEnv) {
            sMpqDir = FullPath(szEnv);
        } else if (const char* szEnv2 = getenv("RD_TEST_DATA_DIR"); szEnv2 && *szEnv2) {
            sMpqDir = FullPath(szEnv2);
        }
    }
    if (!HasMpqDir(sMpqDir)) {
        if (!aInputs.empty()) {
            fprintf(stderr, "FAIL: no game archives, so no file was tested\n");
            return 1;
        }
        printf("SKIP: no game archives (set D2_MPQ_DIR or RD_TEST_DATA_DIR)\n");
        return 0;
    }

    if (nJobs < 1) {
        nJobs = 1;
    }
    if (nBatch < 1) {
        nBatch = 1;
    }
    if (nTimeoutSec < 1) {
        nTimeoutSec = 30;
    }

    if (!InitServerTablesAndGames(sMpqDir)) {
        return 1;
    }

    if (bSelfTest || aInputs.empty()) {
        return RunSelfTest(sReportDir);
    }

    std::vector<std::string> aFiles;
    for (const std::string& sIn : aInputs) {
        const size_t nBefore = aFiles.size();
        CollectD2sFiles(sIn, &aFiles);
        if (aFiles.size() == nBefore) {
            fprintf(stderr, "FAIL: no .d2s files in %s\n", sIn.c_str());
            return 1;
        }
    }

    std::vector<std::pair<size_t, std::vector<std::string>>> aBatches;
    for (size_t i = 0; i < aFiles.size(); i += (size_t)nBatch) {
        size_t nEnd = std::min(i + (size_t)nBatch, aFiles.size());
        aBatches.push_back({i, std::vector<std::string>(aFiles.begin() + (ptrdiff_t)i, aFiles.begin() + (ptrdiff_t)nEnd)});
    }

    // A file that nobody could read, or a worker that stopped, leaves files untested.
    size_t nTested = 0;
    size_t nFailed = 0;
    // The undefined arithmetic of the old code is reported, but only what stops or refuses a character fails.
    auto IsFine = [](const std::string& sStatus) { return sStatus == "loaded" || sStatus == "loaded+ubsan"; };
    auto Verdict = [&] {
        if (nFailed) {
            fprintf(stderr, "FAIL: %zu of %zu files did not load, save, send and copy\n", nFailed, aFiles.size());
        }
        if (nTested != aFiles.size()) {
            fprintf(stderr, "FAIL: only %zu of %zu files were tested\n", nTested, aFiles.size());
            return 1;
        }
        return nFailed ? 1 : 0;
    };

    if (nJobs == 1 || aBatches.size() == 1) {
        for (const auto& tBatch : aBatches) {
            auto aReps = ProcessBatch(tBatch.second, tBatch.first, sReportDir, nTimeoutSec);
            for (const FileReport& r : aReps) {
                printf("%s\t%s\t%d\t%d\t%s\t%s\n", r.sFile.c_str(), r.sStatus.c_str(), r.nErrCode, r.nItems,
                       r.sDetail.c_str(), r.sNote.c_str());
                nTested += r.sStatus.rfind("read_error", 0) != 0;
                nFailed += !IsFine(r.sStatus);
            }
            fflush(stdout);
        }
        return Verdict();
    }

    // Parallel worker processes share the parent's already-loaded tables via fork() copy-on-write.
    size_t nWorkers = std::min((size_t)nJobs, aBatches.size());
    struct Worker {
        pid_t nPid = -1;
        int nReadFd = -1;
        std::string sOutput;
        size_t nStartBatch = 0;
        size_t nEndBatch = 0;
    };
    std::vector<Worker> aWorkers(nWorkers);
    size_t nNext = 0;
    for (size_t w = 0; w < nWorkers; ++w) {
        size_t nCount = (aBatches.size() - nNext) / (nWorkers - w);
        aWorkers[w].nStartBatch = nNext;
        aWorkers[w].nEndBatch = nNext + nCount;
        nNext += nCount;

        int aPipe[2];
        if (pipe(aPipe) != 0) {
            fprintf(stderr, "FAIL: pipe() for worker\n");
            return 1;
        }
        fflush(stdout);
        fflush(stderr);
        pid_t nPid = fork();
        if (nPid < 0) {
            fprintf(stderr, "FAIL: fork() for worker\n");
            return 1;
        }
        if (nPid == 0) {
            close(aPipe[0]);
            CloseInheritedPipes(aPipe[1]);
            for (size_t b = aWorkers[w].nStartBatch; b < aWorkers[w].nEndBatch; ++b) {
                auto aReps = ProcessBatch(aBatches[b].second, aBatches[b].first, sReportDir, nTimeoutSec);
                for (const FileReport& r : aReps) {
                    dprintf(aPipe[1], "%s\t%s\t%d\t%d\t%s\t%s\n", r.sFile.c_str(), r.sStatus.c_str(), r.nErrCode,
                            r.nItems, r.sDetail.c_str(), r.sNote.c_str());
                }
            }
            close(aPipe[1]);
            _exit(0);
        }
        close(aPipe[1]);
        fcntl(aPipe[0], F_SETFL, O_NONBLOCK);
        aWorkers[w].nPid = nPid;
        aWorkers[w].nReadFd = aPipe[0];
    }

    size_t nOpen = nWorkers;
    while (nOpen > 0) {
        std::vector<struct pollfd> aFds;
        std::vector<size_t> aMap;
        for (size_t w = 0; w < nWorkers; ++w) {
            if (aWorkers[w].nReadFd >= 0) {
                aFds.push_back({aWorkers[w].nReadFd, POLLIN, 0});
                aMap.push_back(w);
            }
        }
        if (poll(aFds.data(), (nfds_t)aFds.size(), 500) > 0) {
            char aTmp[8192];
            for (size_t i = 0; i < aFds.size(); ++i) {
                if (aFds[i].revents & (POLLIN | POLLHUP | POLLERR)) {
                    size_t w = aMap[i];
                    ssize_t nRead = read(aFds[i].fd, aTmp, sizeof(aTmp));
                    if (nRead > 0) {
                        aWorkers[w].sOutput.append(aTmp, (size_t)nRead);
                    } else if (nRead == 0 || (nRead < 0 && errno != EAGAIN && errno != EINTR)) {
                        close(aWorkers[w].nReadFd);
                        aWorkers[w].nReadFd = -1;
                        --nOpen;
                    }
                }
            }
        }
    }

    for (size_t w = 0; w < nWorkers; ++w) {
        int nStatus = 0;
        while (waitpid(aWorkers[w].nPid, &nStatus, 0) < 0 && errno == EINTR) {
        }
        const std::string& sOutput = aWorkers[w].sOutput;
        fwrite(sOutput.data(), 1, sOutput.size(), stdout);
        nTested += (size_t)std::count(sOutput.begin(), sOutput.end(), '\n');
        for (size_t nAt = 0; (nAt = sOutput.find("\tread_error", nAt)) != std::string::npos; nAt++) {
            nTested--;
        }
        for (size_t nLine = 0, nEnd; (nEnd = sOutput.find('\n', nLine)) != std::string::npos; nLine = nEnd + 1) {
            const size_t nTab = sOutput.find('\t', nLine);
            const size_t nTab2 = nTab < nEnd ? sOutput.find('\t', nTab + 1) : std::string::npos;
            nFailed += nTab2 >= nEnd || !IsFine(sOutput.substr(nTab + 1, nTab2 - nTab - 1));
        }
    }
    fflush(stdout);
    return Verdict();
}

#endif
