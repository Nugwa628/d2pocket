// What a joining player sends to the host, up to its character: CCmd.cpp, Clients.cpp and PlayerSave2.cpp are the real ones, the game around them the stand-ins below. Every case is a process of its own.
#if !defined(_WIN32) && D2_BACKEND_POSIX

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

#include <algorithm>
#include <functional>
#include <map>
#include <string>
#include <vector>

#if D2_WIFI_PLAY
#include "Source/StormMac/Win32Posix/WifiPlay.h"
#endif
#include "Source/D2Client/D2BattleNetEventCallbackTable.h"
#include "Source/D2Client/D2ClientStrc.h"
#include "Source/D2Client/Game/Game/SGAMEDATA.h"
#include "Source/D2Common/D2Common.h"
#include "Source/D2Common/D2UnitStrc.h"
#include "Source/D2Common/DataTbls/ArenaTbls.h"
#include "Source/D2Common/DataTbls/ItemStats.h"
#include "Source/D2Common/Dungeon/Dungeon.h"
#include "Source/D2Common/Inventory/Inventory.h"
#include "Source/D2Common/Items/Items.h"
#include "Source/D2Common/Skills/Skills.h"
#include "Source/D2Common/Stats/StatsEx.h"
#include "Source/D2Common/Units/Units.h"
#include "Source/D2Game/Game/Arena.h"
#include "Source/D2Game/Game/CCmd.h"
#include "Source/D2Game/Game/Clients.h"
#include "Source/D2Game/Game/Level.h"
#include "Source/D2Game/Game/SCmd.h"
#include "Source/D2Game/Game/Server.h"
#include "Source/D2Game/Game/Server.data.h"
#include "Source/D2Game/Game/Server/ServerCmd.h"
#include "Source/D2Game/Game/Task.h"
#include "Source/D2Game/Items/ItemMode.h"
#include "Source/D2Game/Items/Items/Drop.h"
#include "Source/D2Game/Player/PlayerMsg.h"
#include "Source/D2Game/Player/PlayerPets.h"
#include "Source/D2Game/Player/PlayerSave.h"
#include "Source/D2Game/Player/PlayerSave2.h"
#include "Source/D2Game/Player/PlayerTrade.h"
#include "Source/D2Game/Quests/QUESTS.h"
#include "Source/D2Game/Skills/SkillsServer.h"
#include "Source/D2Game/Unit/Party.h"
#include "Source/D2Game/Unit/SUnit.h"
#include "Source/D2Game/Unit/SUnitMsg.h"
#include "Source/D2Game/Unit/sunitproxy.h"
#include "Source/D2Headers/D2SaveSize.h"
#include "Source/D2Net/Src/Server.h"
#include "Source/Fog/BitBuffer.h"
#include "Source/Fog/Memory.h"
#include "Source/Fog/SMem.h"
#include "Source/Fog/Save.h"
#include "Source/Fog/Src/ErrorManager.h"

namespace Clients = D2Game::GAME::Clients;
namespace Server = D2Game::GAME::Server;
namespace PlayerSave2 = D2Game::PLAYER::PlayerSave2;

namespace {

constexpr size_t kGuard = 0x400;
constexpr size_t kSpare = 0x100;

int g_nFailures = 0;
std::map<void*, size_t> g_aBlocks;
size_t g_nLastBlock = 0;
::SGAMEDATA g_tGame;
CRITICAL_SECTION g_tGameLock;
D2DataTableTxtStrc g_tTables;

std::vector<int> g_aClosed, g_aRemoved, g_aRefused, g_aCreated, g_aListed, g_aJoined;
std::vector<std::pair<int, std::string>> g_aFaults;  // Host::Fault
bool g_bTokenValid = true, g_bChecksPass = true, g_bWifi = false, g_bAlone = false;
int g_nChecks = 0;
int g_nStats = 0, g_nSkills = 0, g_nWrongSkills = 0;
uint32_t g_nItemBytes = 0;
int g_nItemLoads = 0;
int g_nCursorCleared = 0;
bool g_bRunewordFits = true, g_bPutFits = true;
int g_nInfosUntilBad = 1000;
int g_nUnitsFreed = 0, g_nTakenFromPlace = 0;
int g_nSeatWhileSaving = -2;
D2UnitStrc g_tItem, g_tCorpse;

struct Created {
    int nClass;
};

void Check(bool b, const std::string& sWhat) {
    if (!b) {
        ++g_nFailures;
        fprintf(stderr, "    FAIL: %s\n", sWhat.c_str());
    }
}

void CheckBlocks() {
    for (const auto& [p, n] : g_aBlocks) {
        for (size_t i = 0; i < kGuard; i++) {
            if (((uint8_t*)p)[n + i] != 0xFD) {
                Check(false, "written past the end of a block");
                return;
            }
        }
    }
}

D2ClientStrc* Join(int nId, const char* szName) {
    char szEmpty[1] = "";
    char szCopy[16];
    snprintf(szCopy, sizeof(szCopy), "%s", szName);
    return Clients::CreateClient(&g_tGame, (uint32_t)nId, 1, szCopy, szEmpty, 0, 0, 0, 0);
}

bool InGame(int nId) { return Clients::GetClientFromGmeByClientId(&g_tGame, nId) != nullptr; }

void Send(int nId, std::vector<uint8_t> aMessage) {
    uint8_t aBytes[512] = {};
    memcpy(aBytes, &nId, 4);
    memcpy(aBytes + 4, aMessage.data(), aMessage.size());
    D2Game::GAME::CCmd::ProcessClientMessageGameSetup((D2GSClientMsgEnvelopeStrc*)aBytes, (int32_t)aMessage.size());
}

void Upload(int nId, const uint8_t* pBytes, uint8_t nBytes, uint32_t nTotal) {
    std::vector<uint8_t> a = {0x6C, nBytes};
    a.insert(a.end(), (uint8_t*)&nTotal, (uint8_t*)&nTotal + 4);
    a.insert(a.end(), pBytes, pBytes + nBytes);
    Send(nId, a);
}

std::vector<uint8_t> MakeSave(size_t nSize) {
    std::vector<uint8_t> a(nSize);
    for (size_t i = 0; i < nSize; i++) {
        a[i] = (uint8_t)(i * 37 + 11);
    }
    const uint32_t n = (uint32_t)nSize;
    if (nSize >= sizeof(D2SaveFileHeaderStrc)) {
        memcpy(&((D2SaveFileHeaderStrc*)a.data())->nFileSize, &n, 4);
    }
    return a;
}

std::vector<uint8_t> Logon(uint8_t nOpcode, const char* szName) {
    D2GSGameSetupMsgUnion t;
    memset(&t, 0, sizeof(t));
    t.nOpcode = nOpcode;
    char* const pName = nOpcode == 0x67 ? t.sGameLogonSP.szCharName : t.sGameLogonMulti.szCharName;
    strcpy(pName, szName);
    if (nOpcode == 0x68) {
        t.sGameLogonMulti.nGameToken = 1;
        t.sGameLogonMulti.dwClientVersion = 0xE;
    }
    return std::vector<uint8_t>((uint8_t*)&t, (uint8_t*)&t + sizeof(t));
}

void CheckHolds(D2ClientStrc* pClient, const std::vector<uint8_t>& aSave, const std::string& sWho) {
    Check(pClient->nSaveOpenSize == (int)aSave.size(), sWho + ": the size");
    Check(pClient->pSaveGame && !memcmp(pClient->pSaveGame, aSave.data(), aSave.size()), sWho + ": the bytes");
    Check(pClient->fClientFlags & 8, sWho + ": marked as whole");
    Check(pClient->nSaveChecksum == (int32_t)D2Game::PLAYER::PlayerSave::CalcChecksum(pClient->pSaveGame, (int32_t)aSave.size()), sWho + ": the checksum");
    Check(pClient->nFileSize == 0 && pClient->nSaveCurrentSize == 0 && pClient->dwSave == 0, sWho + ": the other fields");
    Check(g_aBlocks[pClient->pSaveGame] == aSave.size() + kSpare, sWho + ": the spare bytes");
    for (size_t i = 0; i < kSpare && g_aBlocks[pClient->pSaveGame] == aSave.size() + kSpare; i++) {
        if (((uint8_t*)pClient->pSaveGame)[aSave.size() + i]) {
            Check(false, sWho + ": the spare bytes are 0");
            break;
        }
    }
}

// ---- the upload ----

void GoodUpload(size_t nPiece) {
    D2ClientStrc* const pClient = Join(5, "Guest");
    const std::vector<uint8_t> aSave = MakeSave(3001);
    for (size_t n = 0; n < aSave.size(); n += nPiece) {
        Check(!(pClient->fClientFlags & 8), "not whole yet");
        Upload(5, aSave.data() + n, (uint8_t)std::min(nPiece, aSave.size() - n), (uint32_t)aSave.size());
    }
    CheckHolds(pClient, aSave, "upload");
    Check(g_aRemoved.empty() && g_aClosed.empty(), "stays in the game");
}

void LargestUpload() {
    D2ClientStrc* const pClient = Join(5, "Guest");
    const std::vector<uint8_t> aSave = MakeSave(D2_SAVE_FILE_MAX);
    for (size_t n = 0; n < aSave.size(); n += 255) {
        Upload(5, aSave.data() + n, (uint8_t)std::min<size_t>(255, aSave.size() - n), (uint32_t)aSave.size());
    }
    CheckHolds(pClient, aSave, "largest");
}

// As Msg.cpp's SendSaveFile cuts it: whole pieces of 255, then always a tail, which may be empty.
void ClientUpload(size_t nSize) {
    D2ClientStrc* const pClient = Join(5, "Guest");
    const std::vector<uint8_t> aSave = MakeSave(nSize);
    for (size_t n = 0; n < nSize / 255; n++) {
        Upload(5, aSave.data() + n * 255, 255, (uint32_t)nSize);
    }
    Upload(5, aSave.data() + nSize / 255 * 255, (uint8_t)(nSize % 255), (uint32_t)nSize);
    CheckHolds(pClient, aSave, "size " + std::to_string(nSize));
    uint8_t nNothing = 0;
    Check(Clients::AccumulateSaveData(5, &nNothing, 0, (uint32_t)nSize, 0, 0, 0) == 1, "an empty piece after the whole says whole");
    CheckHolds(pClient, aSave, "after one more");
    Check(InGame(5) && g_aRemoved.empty() && g_aClosed.empty(), "stays in the game");
}

struct Piece {
    uint8_t nBytes;
    uint32_t nTotal;
};

void BadUpload(const std::vector<Piece>& aPieces) {
    Join(4, "Other");
    Join(5, "Guest");
    const std::vector<uint8_t> aSave = MakeSave(255);
    for (const Piece& t : aPieces) {
        Check(InGame(5) && g_aRemoved.empty(), "still in the game before the bad piece");
        Upload(5, aSave.data(), t.nBytes, t.nTotal);
        CheckBlocks();
    }
    Check(!InGame(5) && g_aRemoved == std::vector<int>{5}, "removed");
    Check(InGame(4), "the other player stays");
}

void BadTotal(uint32_t nTotal) {
    Join(5, "Guest");
    uint8_t aBytes[10] = {};
    Check(!Clients::AccumulateSaveData(5, aBytes, 10, nTotal, 0, 0, 0), "refused");
    CheckBlocks();
    Clients::RemoveFaulty();
    Check(!InGame(5), "removed");
}

// ---- joining ----

void RefusedJoin() {
    g_bTokenValid = false;
    Send(7, Logon(0x68, "Guest"));
    Check(g_aRefused == std::vector<int>{7}, "told once");
    Check(g_aClosed == std::vector<int>{7}, "connection closed");
    Check(g_nChecks == 0 && g_aJoined.empty(), "nothing after the refusal");
}

void NameInTheGame() {
    Join(4, "Other");
    Send(7, Logon(0x68, "OTHER"));
    Check(g_aRefused == std::vector<int>{7} && g_aClosed == std::vector<int>{7} && g_aJoined.empty(), "refused and closed");
    Check(InGame(4) && g_aRemoved.empty(), "who has the name stays");
}

void ChecksFail() {
    g_bChecksPass = false;
    Send(7, Logon(0x68, "Guest"));
    Check(g_aJoined.empty() && g_aClosed == std::vector<int>{7}, "connection closed");
    Check(g_aRefused == std::vector<int>{7}, "told why");
}

void ChecksFailOnTheRealm() {
    D2BattleNetEventCallbackTable tRealm = {};
    BattleNetServerService = &tRealm;
    g_bChecksPass = false;
    Send(7, Logon(0x68, "Guest"));
    BattleNetServerService = nullptr;
    Check(g_aJoined.empty() && g_aClosed.empty(), "as before");
}

void GoodJoin() {
    Send(7, Logon(0x68, "Guest"));
    Check(g_aJoined == std::vector<int>{7} && g_aRefused.empty() && g_aClosed.empty(), "joins");
}

void JoinsTwice() {
    Join(5, "Guest");
    Send(5, Logon(0x68, "Guest"));
    Check(!InGame(5) && g_aRemoved == std::vector<int>{5} && g_aJoined.empty(), "taken out of the game");
}

void FaultWaits() {
    Join(5, "Guest");
    Clients::Fault(5, "a test");
    Check(InGame(5) && g_aRemoved.empty(), "nothing is freed inside the call");
    Send(5, {0x6D, 0, 0, 0, 0, 0, 0, 0, 0});
    Check(!InGame(5) && g_aRemoved == std::vector<int>{5}, "removed after the message");
    Send(6, {0x6D, 0, 0, 0, 0, 0, 0, 0, 0});
    Check(g_aRemoved.size() == 1, "once");
    Clients::Fault(9, "a test");
    Clients::RemoveFaulty();
    Clients::Fault(9, "a test");
    Clients::QServerClearAll();
    Clients::RemoveFaulty();
    Check(g_aClosed == std::vector<int>{5, 9}, "both connections are closed, also that of one in no game");
}

void OthersCreateGames() {
    Send(5, Logon(0x67, "Guest"));
    Send(5, {0x6A});
    Check(g_aCreated == std::vector<int>{5} && g_aListed == std::vector<int>{5}, "outside Wi-Fi play as before");
}

#if D2_WIFI_PLAY
void HandIn() {
    const std::vector<uint8_t> aSave = MakeSave(3001);
    D2ClientStrc* const pClient = Join(5, "Guest");
    std::vector<uint8_t> aGiven = aSave;
    Check(Clients::SetSaveData(5, aGiven.data(), (uint32_t)aGiven.size()), "taken");
    std::fill(aGiven.begin(), aGiven.end(), (uint8_t)0);
    CheckHolds(pClient, aSave, "handed in");
    void* const pHeld = pClient->pSaveGame;
    const std::vector<uint8_t> aOther = MakeSave(2000);
    Check(!Clients::SetSaveData(5, aOther.data(), 2000), "the second is refused");
    Check(pClient->pSaveGame == pHeld, "nothing is moved");
    CheckHolds(pClient, aSave, "after the second");
}

void HandInWrong() {
    std::vector<uint8_t> aSave = MakeSave(3001);
    D2ClientStrc* const pClient = Join(5, "Guest");
    const size_t nBlocks = g_aBlocks.size();
    Check(!Clients::SetSaveData(5, aSave.data(), 0), "size 0");
    Check(!Clients::SetSaveData(5, nullptr, 3001), "no bytes");
    Check(!Clients::SetSaveData(5, aSave.data(), 3000), "not the header's size");
    Check(!Clients::SetSaveData(5, aSave.data(), sizeof(D2SaveFileHeaderStrc) - 1), "less than a header");
    Check(!Clients::SetSaveData(6, aSave.data(), 3001), "no such client");
    const std::vector<uint8_t> aLarge = MakeSave(D2_SAVE_FILE_MAX + 1);
    Check(!Clients::SetSaveData(5, aLarge.data(), (uint32_t)aLarge.size()), "too large");
    Check(!pClient->pSaveGame && !pClient->nSaveOpenSize && !(pClient->fClientFlags & 8) && g_aBlocks.size() == nBlocks, "nothing is changed");
    Upload(5, aSave.data(), 100, 3001);
    Check(!Clients::SetSaveData(5, aSave.data(), 3001) && pClient->nSaveOpenSize == 100, "not into an upload");
    Check(InGame(5), "a refusal removes nobody");
    const std::vector<uint8_t> aHeader = MakeSave(sizeof(D2SaveFileHeaderStrc));
    Join(6, "Newcomer");
    Check(Clients::SetSaveData(6, aHeader.data(), (uint32_t)aHeader.size()), "one that has never played");
}

void Seats() {
    Check(Clients::SeatOf(5) == -1, "unknown");
    Check(Clients::SetSeat(5, 0) && Clients::SeatOf(5) == 0, "set");
    Check(Clients::SetSeat(5, 0), "again the same");
    Check(!Clients::SetSeat(6, 0) && Clients::SeatOf(6) == -1 && Clients::SeatOf(5) == 0, "a seat with another client");
    Check(!Clients::SetSeat(5, 1) && Clients::SeatOf(5) == 0, "a client with another seat");
    Check(Clients::SetSeat(6, 1), "the seat it asked for is still free");
    for (const int nSeat : {-1, 8, 1000}) {
        Check(!Clients::SetSeat(7, nSeat) && Clients::SeatOf(7) == -1, "no such seat");
    }
    Check(!Clients::SetSeat(0, 2) && Clients::SeatOf(0) == -1, "0 is no client");
    Clients::ForgetSeat(5);
    Check(Clients::SeatOf(5) == -1 && Clients::SeatOf(6) == 1 && Clients::SetSeat(7, 0), "forgotten");
    Clients::ClearSeats();
    Check(Clients::SeatOf(6) == -1 && Clients::SeatOf(7) == -1, "cleared");
}

void OnlyTheHostCreates() {
    g_bWifi = true;
    Clients::SetSeat(5, 0);
    Clients::SetSeat(6, 1);
    for (const auto& aMessage : {Logon(0x67, "Guest"), std::vector<uint8_t>{0x6A}}) {
        Send(6, aMessage);
        Send(7, aMessage);
    }
    Check(g_aCreated.empty() && g_aListed.empty(), "not from a guest, not from an unknown client");
    Check(g_aFaults.size() == 2 && g_aFaults[0].first == 1 && g_aFaults[1].first == 1, "the guest's seat is removed by the gate");
    Check(!g_aClosed.empty() && g_aClosed[0] == 7, "the unknown one is closed");
    Send(5, Logon(0x67, "Host"));
    Send(5, {0x6A});
    Check(g_aCreated == std::vector<int>{5} && g_aListed == std::vector<int>{5}, "the host's own client may");
}

// A single player game's client has no seat: no gate brought it, and refused it would wait forever.
void AloneCreates() {
    g_bWifi = g_bAlone = true;
    Send(0, Logon(0x67, "Alone"));
    Send(0, {0x6A});
    Check(g_aCreated == std::vector<int>{0} && g_aListed == std::vector<int>{0}, "with the single player connection");
    Check(g_aFaults.empty() && g_aClosed.empty(), "and nobody is removed");
    g_bAlone = false;
    Send(0, Logon(0x67, "Alone"));
    Send(0, {0x6A});
    Check(g_aCreated.size() == 1 && g_aListed.size() == 1, "not with the network's");
}

void SeatsWithoutTheGate() {
    Clients::SetSeat(6, 1);
    Send(6, Logon(0x67, "Guest"));
    Send(6, {0x6A});
    Check(g_aCreated.empty() && g_aListed.empty(), "a guest's seat is enough to refuse");
}

void SeatWhileSaving() {
    Clients::SetSeat(5, 2);
    Join(5, "Guest");
    Clients::CleanUpClient(&g_tGame, 5, 1);
    Check(g_nSeatWhileSaving == 2 && Clients::SeatOf(5) == -1, "the seat goes after the save");
}

void NumberUsedAgain() {
    g_bWifi = true;
    Clients::SetSeat(5, 0);
    Join(5, "Host");
    Clients::CleanUpClient(&g_tGame, 5, 1);
    Join(5, "Guest");
    Send(5, Logon(0x67, "Guest"));
    Check(g_aCreated.empty() && !InGame(5), "the seat went with the first client");
    Clients::SetSeat(8, 0);
    Join(8, "Host");
    Clients::FreeClientList(&g_tGame);
    Check(Clients::SeatOf(8) == -1, "and with the game");
}

void SeatFault() {
    g_bWifi = true;
    Clients::SetSeat(5, 3);
    Join(5, "Guest");
    const std::vector<uint8_t> aSave = MakeSave(100);
    Upload(5, aSave.data(), 100, 50);
    Check(g_aFaults.size() == 1 && g_aFaults[0].first == 3, "Host::Fault with the seat");
    Clients::Fault(9, "a test");
    Clients::RemoveFaulty();
    Check(g_aFaults.size() == 1, "never with -1");
    Check(g_aClosed == std::vector<int>{9}, "but closed all the same");
    Check(InGame(5) && g_aRemoved.empty(), "the gate takes the seated one out");
}
#endif

// ---- the character ----

int32_t ParseClass(int nClass, uint32_t nStatus, int* pnCreated) {
    D2ClientStrc* const pClient = Clients::GetClientFromGmeByClientId(&g_tGame, 5);
    std::vector<uint8_t> a(sizeof(D2SaveFileHeaderStrc), 0);
    D2SaveFileHeaderStrc* pHeader = (D2SaveFileHeaderStrc*)a.data();
    pHeader->dwHeader = 0xAA55AA55;
    pHeader->dwFileVersion = 0x60;
    pHeader->nFileSize = (uint32_t)a.size();
    strcpy(pHeader->szCharacterName, "Guest");
    pHeader->dwCharacterStatus = nStatus;
    pHeader->nPlayerClassId = (uint8_t)nClass;
    pHeader->dwChecksum = Fog::Save::CalcChecksum(a.data(), (uint32_t)a.size());
    D2UnitStrc* pUnit = nullptr;
    *pnCreated = -1;
    try {
        return PlayerSave2::ParseHeaderAndCreateUnit(&g_tGame, pClient, &pHeader, (D2SaveFileHeaderStrc*)(a.data() + a.size()), &pUnit);
    } catch (const Created& t) {
        *pnCreated = t.nClass;
        return 0;
    }
}

void Classes() {
    Join(5, "Guest");
    int nCreated = 0;
    for (int n = 0; n < 7; n++) {
        Check(ParseClass(n, 0, &nCreated) == 0 && nCreated == n, "class " + std::to_string(n) + " loads");
        Check(ParseClass(n, 1, &nCreated) == 2, "class " + std::to_string(n) + " is made anew");
    }
    for (const int n : {7, 8, 127, 255}) {
        Check(ParseClass(n, 0, &nCreated) == 4 && nCreated == -1, "class " + std::to_string(n) + " is refused");
        Check(ParseClass(n, 1, &nCreated) == 4, "class " + std::to_string(n) + " is not made anew");
    }
}

void Stats() {
    std::vector<uint8_t> aWhole(64, 0);
    memcpy(aWhole.data(), "gf", 2);
    D2BitBufferStrc tBits;
    Fog::BitBuffer::InitBitBuffer(&tBits, aWhole.data() + 2, 62);
    for (int nStat = 0; nStat < 5; nStat++) {
        Fog::BitBuffer::WriteValueToBitBuffer(&tBits, nStat, 9);
        Fog::BitBuffer::WriteValueToBitBuffer(&tBits, 77 + nStat, 10);
    }
    Fog::BitBuffer::WriteValueToBitBuffer(&tBits, 0x1FF, 9);
    aWhole.resize(2 + (size_t)Fog::BitBuffer::GetNextPositon(&tBits));
    for (size_t n = 0; n <= aWhole.size(); n++) {
        std::vector<uint8_t> aCut(aWhole.begin(), aWhole.begin() + (long)n);
        short* pRead = (short*)aCut.data();
        g_nStats = 0;
        const int nError = PlayerSave2::ReadStats(&g_tGame, nullptr, &pRead, (short*)(aCut.data() + n), 0x60, 16);
        Check(nError == (n == aWhole.size() ? 0 : 0x12), "stats, " + std::to_string(n) + " bytes");
        if (n == aWhole.size()) {
            Check(g_nStats == 5 && (uint8_t*)pRead == aCut.data() + n, "all of them, and it goes on behind");
        }
    }
}

void Skills() {
    std::vector<uint8_t> aWhole(2 + 30, 1);
    memcpy(aWhole.data(), "if", 2);
    for (size_t n = 0; n <= aWhole.size(); n++) {
        std::vector<uint8_t> aCut(aWhole.begin(), aWhole.begin() + (long)n);
        short* pRead = (short*)aCut.data();
        g_nSkills = 0;
        const int nError = PlayerSave2::LoadHardSkills(&g_tGame, nullptr, &pRead, (short*)(aCut.data() + n), 0x60, 30);
        Check(nError == (n == aWhole.size() ? 0 : 0x13), "skills, " + std::to_string(n) + " bytes");
        Check(g_nSkills == (n == aWhole.size() ? 30 : 0), "skills set, " + std::to_string(n) + " bytes");
    }
    std::vector<uint8_t> aMore(2 + 40, 1);
    memcpy(aMore.data(), "if", 2);
    short* pRead = (short*)aMore.data();
    g_nSkills = 0;
    Check(PlayerSave2::LoadHardSkills(&g_tGame, nullptr, &pRead, (short*)(aMore.data() + aMore.size()), 0x60, 40) == 0, "more places than the class has skills");
    Check(g_nSkills == 30 && g_nWrongSkills == 0, "only the class's skills");
}

int LoadItems(std::vector<uint8_t> a, size_t* pnUsed) {
    uint8_t* pRead = a.data();
    int nWhy = 0;
    const int nError = PlayerSave2::PlrSaveLoadItemsFromBuffer(&g_tGame, nullptr, &pRead, a.data() + a.size(), 0x60, 0, &nWhy);
    *pnUsed = (size_t)(pRead - a.data());
    return nError;
}

void Items() {
    size_t nUsed = 0;
    for (size_t n = 0; n < 4; n++) {
        g_nItemBytes = 4;
        Check(LoadItems(std::vector<uint8_t>(n, 'J'), &nUsed) == 0x14 && g_nItemLoads == 0, "the list's head, " + std::to_string(n) + " bytes");
    }
    g_nItemBytes = 20;
    Check(LoadItems(std::vector<uint8_t>(20, 'J'), &nUsed) == 0 && nUsed == 20, "a whole list");
    g_nItemBytes = 21;
    Check(LoadItems(std::vector<uint8_t>(20, 'J'), &nUsed) == 0x14 && nUsed == 0, "a list that ends behind the file");
}

int LoadGolem(std::vector<uint8_t> a, size_t* pnUsed) {
    uint8_t* pRead = a.data();
    const int nError = PlayerSave2::LoadGolem(&g_tGame, &g_tItem, &pRead, a.data() + a.size(), 0x60);
    *pnUsed = (size_t)(pRead - a.data());
    return nError;
}

void Golem() {
    Join(5, "Guest");
    g_tGame.bExpansion = 1;
    size_t nUsed = 0;
    Check(LoadGolem({}, &nUsed) == 0 && nUsed == 0, "no golem part: as before");
    Check(LoadGolem({'k', 'f'}, &nUsed) == 0x17, "its flag is missing");
    Check(LoadGolem({'k', 'f', 0}, &nUsed) == 0 && nUsed == 3, "none");
    Check(LoadGolem({'k', 'f', 1, 0, 0, 0}, &nUsed) == 0 && nUsed == 5, "one with a gem");
    Check(g_nCursorCleared == 0, "the item on the cursor stays");
    g_bRunewordFits = false;
    D2ClientStrc* const pClient = Clients::GetClientFromGmeByClientId(&g_tGame, 5);
    Clients::SetGolem(pClient, 99);
    Check(LoadGolem({'k', 'f', 1, 0, 0, 0}, &nUsed) == 0 && nUsed == 5, "runes that make no word: the character loads");
    Check((int)Clients::GetGolemGUID(pClient) == -1, "without the golem");
    Check(g_nUnitsFreed == 1 && g_nTakenFromPlace == 0, "its item is freed, not looked for in the bag");
    g_bRunewordFits = true;
    g_nUnitsFreed = 0;
    g_bPutFits = false;
    Check(LoadGolem({'k', 'f', 1, 0, 0, 0}, &nUsed) == 0x17 && g_nUnitsFreed == 2, "a gem that doesn't fit: both are freed");
    g_bPutFits = true;
    g_nUnitsFreed = 0;
    g_nInfosUntilBad = 1;
    Check(LoadGolem({'k', 'f', 1, 0, 0, 0}, &nUsed) == 0x17 && g_nUnitsFreed == 1, "a gem that isn't one");
}

void Corpse() {
    Join(5, "Guest");
    std::vector<uint8_t> a(4 + 12 + 4, 0);
    memcpy(a.data(), "JM\1", 4);
    for (const bool bGood : {true, false}) {
        uint8_t* pRead = a.data();
        int nWhy = 0;
        g_nUnitsFreed = 0;
        g_nItemBytes = bGood ? 4 : 5;
        const int nError = PlayerSave2::PlrSaveLoadCorpseFromBuffer(&g_tGame, &g_tItem, &pRead, a.data() + a.size(), 0x60, &nWhy);
        Check(nError == (bGood ? 0 : 0x15) && g_nUnitsFreed == (bGood ? 0 : 1), bGood ? "a body" : "a body that is cut is freed");
    }
}

int g_nCases = 0, g_nFailedCases = 0;

void Case(const char* szName, const std::function<void()>& fnCase) {
    ++g_nCases;
    fflush(stdout);
    fflush(stderr);
    const pid_t nChild = fork();
    if (nChild == 0) {
        alarm(20);
        fnCase();
        CheckBlocks();
        fflush(stderr);
        _exit(g_nFailures ? 1 : 0);
    }
    int nStatus = 0;
    waitpid(nChild, &nStatus, 0);
    const bool bOk = nChild > 0 && WIFEXITED(nStatus) && WEXITSTATUS(nStatus) == 0;
    g_nFailedCases += !bOk;
    printf("%s  %s", bOk ? "ok    " : "FAILED", szName);
    if (!bOk && WIFEXITED(nStatus) && WEXITSTATUS(nStatus) != 1) {
        printf(WEXITSTATUS(nStatus) == 3 ? " (the app halts)" : " (exit %d)", WEXITSTATUS(nStatus));
    } else if (WIFSIGNALED(nStatus)) {
        printf(" (signal %d)", WTERMSIG(nStatus));
    }
    printf("\n");
}

}  // namespace

// ---- stand-ins ----

D2BattleNetEventCallbackTable* BattleNetServerService = nullptr;
BOOL IsBattleNetServer = 0;

namespace Fog::Src::ErrorManager {
void* __stdcall GetInstructionPointer() { return nullptr; }
void UnrecoverableInternalErrorHalt(char*, void*, int32_t nLine) {
    fprintf(stderr, "    HALT, line 0x%x\n", nLine);
    _exit(3);
}
}  // namespace Fog::Src::ErrorManager

namespace Fog::Memory {
void* __fastcall AllocServerMemory(D2PoolManagerStrc*, size_t nSize, char*, int32_t, int32_t) {
    if (nSize > 1 << 20) {
        fprintf(stderr, "    asks for %zu bytes\n", nSize);
        _exit(4);
    }
    uint8_t* const p = (uint8_t*)malloc(nSize + kGuard);
    memset(p, 0xCD, nSize);
    memset(p + nSize, 0xFD, kGuard);
    g_aBlocks[p] = nSize;
    g_nLastBlock = nSize;
    return p;
}
BOOL __fastcall FreeServerMemory(D2PoolManagerStrc*, void* p, char*, int32_t, int32_t) {
    CheckBlocks();
    Check(g_aBlocks.erase(p) == 1, "freed once");
    free(p);
    return 1;
}
}  // namespace Fog::Memory
namespace Fog::SMem {
uint16_t __stdcall HashForName(char* sz) {
    uint16_t n = 0;
    while (*sz) {
        n = (uint16_t)(n * 31 + (*sz++ | 0x20));
    }
    return n;
}
}  // namespace Fog::SMem
namespace Storm::Source::SMem {
void __stdcall SMemCopy(void* pTo, void* pFrom, size_t n) { memcpy(pTo, pFrom, n); }
}

namespace Storm::Source::SErr {
void __stdcall SErrSetLastError(DWORD) {}
}
namespace D2Game::GAME::Clients {
int gQServerClientTablesInitialized = 0;
}

namespace D2Net::Game::Server {
void __stdcall QServerKillConnection(int32_t nId) { g_aClosed.push_back(nId); }
void __stdcall AddClientToHackList(int32_t, char*, int32_t) {}
BOOL __stdcall CheckIfConnectionTypeIsSinglePlayer() { return g_bAlone; }
}  // namespace D2Net::Game::Server

namespace D2Game::GAME::Server {
void SrvLog(int32_t, char*, ...) {}
void __fastcall Unlock(::SGAMEDATA* pGame) { LeaveCriticalSection(pGame->lpCriticalSection); }
uint32_t __fastcall IsTokenValid(uint16_t) { return g_bTokenValid; }
::SGAMEDATA* __fastcall QServerFindAndLockGame(uint32_t) {
    EnterCriticalSection(&g_tGameLock);
    return &g_tGame;
}
::SGAMEDATA* __fastcall FindGameByClientId(int32_t nId) {
    if (!InGame(nId)) {
        return nullptr;
    }
    EnterCriticalSection(&g_tGameLock);
    return &g_tGame;
}
void __fastcall QServerAlternativeDisconnect(uint32_t nId, uint32_t) {
    if (InGame((int)nId)) {
        g_aRemoved.push_back((int)nId);
        Clients::CleanUpClient(&g_tGame, nId, 1);
    }
}
BOOL __fastcall InitGameChecks(int32_t, D2GSMsg67GameLogonSPStrc*) { return 1; }
void __fastcall CreateSingleplayerGame(int32_t nId, char*, eD2HostGameType, eD2PlayerClassID, char*, int32_t, eD2ArenaFlags, uint8_t, uint8_t, uint8_t, uint8_t, uint8_t, uint32_t, uint32_t) {
    g_aCreated.push_back(nId);
}
void __fastcall SendPong(uint32_t, int32_t, int32_t, uint32_t) {}
BOOL __fastcall IsValidChecks(int32_t, uint16_t, uint8_t, char*, uint32_t, char*, uint32_t*, uint8_t, uint32_t*, uint32_t*, uint32_t*, uint32_t*, uint32_t) {
    ++g_nChecks;
    return g_bChecksPass;
}
void __fastcall SrvJoinGame(int32_t nId, uint16_t, uint8_t, char*, uint32_t, char*, uint32_t, uint8_t, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t) { g_aJoined.push_back(nId); }
uint32_t __fastcall IsClientAllowedToLeave(uint32_t) { return 1; }
void __fastcall LeaveServer2(uint32_t, int32_t) {}
BOOL __fastcall IsHostedGamesRequestAllowed(uint32_t) { return 1; }
void __fastcall RequestHostedGames2(int32_t nId) { g_aListed.push_back(nId); }
uint32_t __fastcall IsClientAllowedToJoin(uint32_t) { return 1; }
void __fastcall SrvJoinAct(int32_t) {}
BOOL __fastcall IsUploadedSaveAllowed(uint32_t) { return 1; }
BOOL __fastcall ReceiveUploadedSave(uint32_t nId, D2GSMsg6CUploadSaveStrc* p) { return Clients::AccumulateSaveData(nId, p + 1, p->nChunkSize, p->nTotalSize, 0, 0, 0); }
BOOL __fastcall FindMe6EHandler(int32_t) { return 0; }
void __fastcall SavePlayerOnCleanUp(D2ClientStrc* pClient, ::SGAMEDATA*) {
#if D2_WIFI_PLAY
    g_nSeatWhileSaving = pClient ? Clients::SeatOf(pClient->nClientNo) : -2;
#endif
}
void __fastcall BroadcastPlayerLeave(::SGAMEDATA*, D2ClientStrc*) {}
}  // namespace D2Game::GAME::Server
namespace D2Game::GAME::Server::ServerCmd {
void __fastcall SendConnectionRefused(int32_t nId, int32_t) { g_aRefused.push_back(nId); }
}

namespace D2Game::GAME::Arena {
uint32_t __fastcall IsArenaMode(::SGAMEDATA*) { return 0; }
uint32_t __fastcall GetTemplate(::SGAMEDATA*) { return 0; }
eD2ArenaFlags __fastcall GetFlags(::SGAMEDATA*) { return (eD2ArenaFlags)0; }
}  // namespace D2Game::GAME::Arena
namespace D2Game::GAME::Level {
void __fastcall RemoveFromAdjacentRooms(D2RoomStrc*, D2ClientStrc*) {}
}
namespace D2Game::GAME::SCmd {
void __fastcall SendCorpseAssignSender(::SGAMEDATA*, int32_t, int32_t, bool) {}
void __fastcall SendSetAllSkills(D2ClientStrc*, D2UnitStrc*) {}
}
namespace D2Game::GAME::Task {
void __fastcall Unknown3(D2UnitStrc*) {}
}

namespace D2Game::PLAYER::PlayerSave {
uint32_t __fastcall CalcChecksum(D2SaveFileHeaderStrc* p, int32_t n) {
    uint32_t nSum = 1;
    for (int32_t i = 0; i < n; i++) {
        nSum = nSum * 33 + ((uint8_t*)p)[i];
    }
    return nSum;
}
int __fastcall PlrSaveDispatchItemLoadByFormat(::SGAMEDATA*, D2UnitStrc*, void*, uint32_t, int32_t, int32_t, uint32_t* pnUsed) {
    ++g_nItemLoads;
    *pnUsed = g_nItemBytes;
    return 0;
}
}  // namespace D2Game::PLAYER::PlayerSave
namespace D2Game::PLAYER::PlayerMsg {
eD2ServerIncomingStatus __fastcall HandleIncomingPacketAfterClientCheck(::SGAMEDATA*, D2UnitStrc*, char*, uint32_t) { return (eD2ServerIncomingStatus)0; }
}
namespace D2Game::PLAYER::PlayerPets {
void __fastcall FreePets(::SGAMEDATA*, D2UnitStrc*) {}
}
namespace D2Game::PLAYER::PlayerTrade {
void __fastcall PlrTradeAbortTrade(::SGAMEDATA*, D2UnitStrc*) {}
}
namespace D2Game::Quests::QUESTS {
void __fastcall OnPlayerDisconnect(::SGAMEDATA*, D2UnitStrc*) {}
}
namespace D2Game::SKILLS::SkillsServer {
void __fastcall SetSkill(D2UnitStrc*, eD2Skills eSkill, int32_t, BOOL) {
    ++g_nSkills;
    g_nWrongSkills += (int)eSkill < 0;
}
void __fastcall UpdatePassivesAndPets(D2UnitStrc*) {}
}  // namespace D2Game::SKILLS::SkillsServer
namespace D2Game::UNIT::Party {
void __fastcall RemoveUnitFromParty(::SGAMEDATA*, D2UnitStrc*) {}
}
namespace D2Game::UNIT::sunitproxy {
void __fastcall OnClientRemoved(::SGAMEDATA*, D2UnitStrc*) {}
}
namespace D2Game::UNIT::SUnitMsg {
void __fastcall SendInitUnitPacket(::SGAMEDATA*, D2UnitStrc*, D2ClientStrc*) {}
}
namespace D2Game::UNIT::SUnit {
D2UnitStrc* __fastcall CreateUnit(eD2UnitType, int32_t nClass, int32_t, int32_t, ::SGAMEDATA*, D2RoomStrc*, int32_t, int32_t nMode, uint32_t) {
    if (nMode == 0x11) {
        return &g_tCorpse;
    }
    throw Created{nClass};
}
D2UnitStrc* __fastcall FindUnitFromTable(::SGAMEDATA*, eD2UnitType, uint32_t) { return nullptr; }
void __fastcall FreeServerUnit(::SGAMEDATA*, D2UnitStrc*) { ++g_nUnitsFreed; }
D2ClientStrc* __fastcall UnitGetClient(D2UnitStrc*, char*, int32_t) {
    D2ClientStrc* const p = Clients::GetClientFromGmeByClientId(&g_tGame, 5);
    return p ? p : Join(5, "Guest");
}
void __fastcall SetClient(D2UnitStrc*, D2ClientStrc*) {}
void __fastcall SetSeed(D2UnitStrc*, D2SeedStrc*) {}
}  // namespace D2Game::UNIT::SUnit
namespace D2Game::ITEMS::ItemMode {
BOOL __fastcall PutItemInItem(::SGAMEDATA*, D2UnitStrc*, DWORD, DWORD, int32_t* pn, int32_t, int32_t bCopyInv, int32_t, int32_t) {
    *pn = 0;
    g_nCursorCleared += bCopyInv != 0;
    return g_bPutFits;
}
void __fastcall RemoveItemFromCurrentLocation(::SGAMEDATA*, D2UnitStrc*, D2UnitStrc*) { ++g_nTakenFromPlace; }
}  // namespace D2Game::ITEMS::ItemMode
namespace D2Game::ITEMS::Items::Drop {
D2UnitStrc* __fastcall ITEMSCreateEx(::SGAMEDATA*, D2RoomStrc*, uint8_t*, size_t, uint32_t, D2UnitDataItemDetailsStrc* p, int* pn, uint32_t) {
    *pn = (int)p->classId != -1;
    if (!*pn) {
        return nullptr;
    }
    return &g_tItem;
}
}  // namespace D2Game::ITEMS::Items::Drop

namespace D2Common::ITEMS::Items {
D2DataTableTxtStrc* sgptDataTable = &g_tTables;
BOOL __stdcall ITEMSReadInfoFromStreamVersioned(uint8_t*, size_t, BOOL, D2UnitDataItemDetailsStrc* p, int32_t) {
    if (g_nInfosUntilBad-- <= 0) {
        return 0;
    }
    memset(p, 0, sizeof(*p));
    p->usedSockets = 1;
    return 1;
}
eD2ItemFlag __stdcall GetItemDataD2ItemFlag(D2UnitStrc*) { return (eD2ItemFlag)ITEMFLAG_RUNEWORD; }
D2RuneTableStrc* __stdcall CalcRunewordByItem(D2UnitStrc*) { return g_bRunewordFits ? (D2RuneTableStrc*)&g_tItem : nullptr; }
}  // namespace D2Common::ITEMS::Items
namespace D2Common::DATATBLS::ArenaTbls {
uint32_t __fastcall GetClassFromCharTemplateTxt(int32_t, int32_t) { return 0; }
}
namespace D2Common::DATATBLS::ItemStats {
void __stdcall SetState(D2UnitStrc*, eD2States, int32_t) {}
}
namespace D2Common::DUNGEON::Dungeon {
void __stdcall AllocDrlgDelete(D2RoomStrc*, eD2UnitType, int32_t) {}
void __stdcall DrlgRoomSwapRoomDataForRoomEx(D2RoomStrc*, D2RoomStrc*) {}
void __stdcall DrlgRoomSwapActiveRoomExBetweenLevels(D2RoomStrc*, D2RoomStrc*) {}
}  // namespace D2Common::DUNGEON::Dungeon
namespace D2Common::INVENTORY::Inventory {
void __stdcall SetOwnerGUID(D2InventoryStrc*, int32_t) {}
void __stdcall AddCorpse(D2InventoryStrc*, int32_t, uint32_t, eD2UnitType) {}
void __stdcall SaveCharAppearance(D2UnitStrc*, char*, char*) {}
}
namespace D2Common::Skills {
eD2Skills __stdcall GetClassSkillByIndex(uint32_t, int32_t n) { return (eD2Skills)(n < 30 ? n + 6 : -1); }
int32_t __stdcall AmountOfSkillsByClassId(uint32_t) { return 30; }
D2SkillStrc* __fastcall GetSkillByEnum(D2UnitStrc*, eD2Skills) { return (D2SkillStrc*)&g_tItem; }
}  // namespace D2Common::Skills
namespace D2Common::Stats::StatsEx {
int32_t __stdcall GetUnitStat(D2UnitStrc*, eD2UnitStat, uint16_t) { return 0; }
int __stdcall StatsGetCurrentStat(D2UnitStrc*, eD2UnitStat, uint16_t) { return 0; }
void __stdcall SetUnitStat(D2UnitStrc*, eD2UnitStat, int32_t, uint16_t) {
    if (++g_nStats > 1000) {
        fprintf(stderr, "    reads stats without end\n");
        _exit(5);
    }
}
}  // namespace D2Common::Stats::StatsEx
namespace D2Common::Units {
D2RoomStrc* __stdcall UnitGetRoom(D2UnitStrc*) { return nullptr; }
int32_t __stdcall ChangeAnimMode(D2UnitStrc* pUnit, int32_t) { return pUnit != nullptr; }
void __stdcall SetCurrentSkill(D2UnitStrc*, D2SkillStrc*) {}
D2UnitDataPlayerStrc* __stdcall GetPlayerData(D2UnitStrc*) { return nullptr; }
void __stdcall SetNameInPlayerData(D2UnitStrc*, char*) {}
}  // namespace D2Common::Units

#if D2_WIFI_PLAY
namespace Win32Posix::Wifi {
struct Host::Impl {};
Host::Host() = default;
Host::~Host() = default;
void Host::CantLoad(int) {}
void Host::Fault(int nSeat, const char* szRule) { g_aFaults.push_back({nSeat, szRule}); }
Host& TheHost() {
    static Host t;
    return t;
}
Role Now() { return g_bWifi ? Role::Host : Role::None; }
}  // namespace Win32Posix::Wifi
#endif

int main() {
    InitializeCriticalSection(&g_tGameLock);
    g_tGame.lpCriticalSection = &g_tGameLock;
    Clients::QServerClearAll();
    static D2ItemStatCostTxt aStats[16];
    for (D2ItemStatCostTxt& t : aStats) {
        t.csvbits = 10;
    }
    g_tTables.pTxtItemStatCost = aStats;
    g_tTables.nTxtItemStatCostSize = 16;

    Case("upload in pieces of 255", [] { GoodUpload(255); });
    Case("upload one byte at a time", [] { GoodUpload(1); });
    for (const int nSize : {3060, 3059, 3061, 255}) {
        Case(("upload as the client cuts it, " + std::to_string(nSize)).c_str(), [nSize] { ClientUpload((size_t)nSize); });
    }
    Case("the largest upload", LargestUpload);
    Case("a larger second total", [] { BadUpload({{100, 200}, {255, 4000}}); });
    Case("a smaller second total", [] { BadUpload({{100, 200}, {10, 150}}); });
    Case("total 0", [] { BadUpload({{0, 0}}); });
    Case("total 0 with bytes", [] { BadUpload({{10, 0}}); });
    Case("total 0xFFFFFFFF", [] { BadUpload({{255, 0xFFFFFFFF}}); });
    Case("total over the limit", [] { BadUpload({{255, D2_SAVE_FILE_MAX + 1}}); });
    Case("total 0xFFFFFFFF, Clients alone", [] { BadTotal(0xFFFFFFFF); });
    Case("total over the limit, Clients alone", [] { BadTotal(D2_SAVE_FILE_MAX + 1); });
    Case("too much in the first piece", [] { BadUpload({{100, 50}}); });
    Case("too much in a later piece", [] { BadUpload({{100, 200}, {101, 200}}); });
    Case("more after the whole", [] { BadUpload({{100, 100}, {1, 100}}); });
    Case("more after the whole, with a larger total", [] { BadUpload({{100, 100}, {100, 200}}); });
    Case("a refused join", RefusedJoin);
    Case("a name that is in the game", NameInTheGame);
    Case("a join that fails the checks", ChecksFail);
    Case("a join that fails the checks, on the realm", ChecksFailOnTheRealm);
    Case("a good join", GoodJoin);
    Case("joins a second time", JoinsTwice);
    Case("a fault waits for the message's end", FaultWaits);
    Case("0x67 and 0x6A outside Wi-Fi play", OthersCreateGames);
#if D2_WIFI_PLAY
    Case("SetSaveData, twice", HandIn);
    Case("SetSaveData, wrong", HandInWrong);
    Case("seats", Seats);
    Case("0x67 and 0x6A in Wi-Fi play", OnlyTheHostCreates);
    Case("0x67 and 0x6A of a single player game while a role is set", AloneCreates);
    Case("0x67 and 0x6A of a guest's seat, whatever the gate says", SeatsWithoutTheGate);
    Case("the seat while the character is saved", SeatWhileSaving);
    Case("a client number used again", NumberUsedAgain);
    Case("a fault with a seat, and without", SeatFault);
#endif
    Case("classes", Classes);
    Case("stats cut at every byte", Stats);
    Case("skills cut at every byte", Skills);
    Case("items", Items);
    Case("golem", Golem);
    Case("body", Corpse);
    printf("host join: %d of %d cases failed\n", g_nFailedCases, g_nCases);
    return g_nFailedCases ? 1 : 0;
}

#endif  // !defined(_WIN32) && D2_BACKEND_POSIX
