#if !defined(_WIN32) && D2_BACKEND_POSIX

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include <string>
#include <vector>

#include "Source/D2Client/ClientModeInGame.h"
#include "Source/D2Client/D2ClientRoot.h"
#include "Source/D2Client/D2IniConfigStrc.h"
#include "Source/D2Client/Game/Game.h"
#include "Source/D2Client/Game/Game.data.h"
#include "Source/D2Client/Game/Msg.h"
#include "Source/D2Client/UI/Draw.h"
#include "Source/D2Lang/D2Lang.h"
#include "Source/D2Net/D2Net.h"
#include "Source/Fog/Fog.h"
#include "Source/Storm/Source/SSTR.h"

namespace {

int g_nFailures = 0;
BOOL g_bExpansion = TRUE;
int32_t g_nLanguageCode = 2;
int32_t g_nGameVersion = 0x0E;
std::string g_sTempSaveDir;
std::vector<std::vector<uint8_t>> g_aSentPackets;
D2IniConfigStrc g_sIniData = {};
D2BNetClientCallbacksStrc g_sBNetCallbacks = {};

int __stdcall StubGetGameVersion() { return g_nGameVersion; }

void CheckPackets(const char* szLabel, const std::vector<std::vector<uint8_t>>& aExpected) {
    if (g_aSentPackets.size() != aExpected.size()) {
        ++g_nFailures;
        fprintf(stderr, "FAIL [%s]: expected %zu packet(s), got %zu\n", szLabel, aExpected.size(), g_aSentPackets.size());
        return;
    }
    for (size_t p = 0; p < aExpected.size(); ++p) {
        const std::vector<uint8_t>& aAct = g_aSentPackets[p];
        const std::vector<uint8_t>& aExp = aExpected[p];
        if (aAct.size() != aExp.size()) {
            ++g_nFailures;
            fprintf(stderr, "FAIL [%s] pkt %zu: length expected %zu, got %zu\n", szLabel, p, aExp.size(), aAct.size());
            return;
        }
        for (size_t i = 0; i < aExp.size(); ++i) {
            if (aAct[i] != aExp[i]) {
                ++g_nFailures;
                fprintf(stderr, "FAIL [%s] pkt %zu: byte[%zu] expected 0x%02x, got 0x%02x (total %zu bytes)\n",
                        szLabel, p, i, aExp[i], aAct[i], aAct.size());
                return;
            }
        }
    }
}

void SetSaveCharName(const std::string& sName) {
    memset(D2Game::Save::szSaveCharacterName, 0, sizeof(D2Game::Save::szSaveCharacterName));
    memcpy(D2Game::Save::szSaveCharacterName, sName.data(), sName.size());
}

void TestGameLogon(const char* szLabel, BOOL bExpansion, const std::string& sCharName) {
    g_bExpansion = bExpansion;
    g_nLanguageCode = 0x02;
    g_nGameVersion = 0x0E;
    nD2PlayerClassID = (eD2PlayerClassID)3;
    SetSaveCharName(sCharName);
    g_aSentPackets.clear();

    D2Client::GAME::Msg::SendGameLogon(0x0456, 0x12345678);

    std::vector<uint8_t> aExp = {
        0x68,
        0x78, 0x56, 0x34, 0x12,
        0x56, 0x04,
        0x03,
        0x0E, 0x00, 0x00, 0x00,
    };
    if (bExpansion) {
        aExp.insert(aExp.end(), {0x50, 0xCC, 0x5D, 0xED});
    } else {
        aExp.insert(aExp.end(), {0xD6, 0xED, 0x85, 0x21});
    }
    aExp.insert(aExp.end(), {0xB6, 0x19, 0xA5, 0x91, 0x02});
    for (size_t i = 0; i < 16; ++i) {
        aExp.push_back(i < sCharName.size() ? (uint8_t)sCharName[i] : 0x00);
    }

    CheckPackets(szLabel, {aExp});
}

void TestCreateGame(const char* szLabel, eD2GSGameType eType, uint8_t nWireGameType,
                    const std::string& sGameName, const std::string& sCharName) {
    geGameType = eType;
    nD2PlayerClassID = (eD2PlayerClassID)4;
    g_nLanguageCode = 0x05;
    g_sIniData.wArenaReserved = 0x1234;
    g_sIniData.eArenaFlags = (eD2ArenaFlags)0x00001008;
    g_sIniData.nArenaTemplate = 0x07;
    g_sIniData.nArenaReserved1 = 0x2B;
    g_sIniData.nArenaReserved2 = 0x2C;
    g_sIniData.nDifficulty = 0x01;
    SetSaveCharName(sCharName);
    g_aSentPackets.clear();

    std::string sGameBuf = sGameName;
    D2Client::GAME::Msg::SendCreateGame(&sGameBuf[0], 0);

    std::vector<uint8_t> aExp;
    aExp.push_back(0x67);
    for (size_t i = 0; i < 16; ++i) {
        aExp.push_back(i < sGameName.size() ? (uint8_t)sGameName[i] : 0x00);
    }
    aExp.push_back(nWireGameType);
    aExp.push_back(0x04);
    aExp.push_back(0x07);
    aExp.push_back(0x01);
    for (size_t i = 0; i < 16; ++i) {
        aExp.push_back(i < sCharName.size() ? (uint8_t)sCharName[i] : 0x00);
    }
    aExp.insert(aExp.end(), {0x34, 0x12, 0x08, 0x10, 0x00, 0x00, 0x2B, 0x2C, 0x05});

    CheckPackets(szLabel, {aExp});
}

void TestSaveFile(const char* szLabel, const std::string& sCharName, const std::vector<uint8_t>& aFileBytes) {
    SetSaveCharName(sCharName);
    const std::string sPath = g_sTempSaveDir + sCharName + ".d2s";
    FILE* pFile = fopen(sPath.c_str(), "wb");
    if (!pFile || fwrite(aFileBytes.data(), 1, aFileBytes.size(), pFile) != aFileBytes.size()) {
        ++g_nFailures;
        fprintf(stderr, "FAIL [%s]: could not write temp save %s\n", szLabel, sPath.c_str());
        if (pFile) {
            fclose(pFile);
        }
        return;
    }
    fclose(pFile);

    g_aSentPackets.clear();
    D2Client::GAME::Msg::SendSaveFile(0);
    unlink(sPath.c_str());

    std::vector<std::vector<uint8_t>> aExpected;
    const uint32_t nTotal = (uint32_t)aFileBytes.size();
    const size_t nChunks = aFileBytes.size() / 255;
    for (size_t c = 0; c < nChunks; ++c) {
        std::vector<uint8_t> aPkt = {
            0x6C, 0xFF,
            (uint8_t)(nTotal & 0xFF), (uint8_t)((nTotal >> 8) & 0xFF),
            (uint8_t)((nTotal >> 16) & 0xFF), (uint8_t)((nTotal >> 24) & 0xFF),
        };
        aPkt.insert(aPkt.end(), aFileBytes.begin() + (ptrdiff_t)(c * 255), aFileBytes.begin() + (ptrdiff_t)((c + 1) * 255));
        aPkt.push_back(0x00);
        aExpected.push_back(aPkt);
    }
    const size_t nTail = aFileBytes.size() - nChunks * 255;
    std::vector<uint8_t> aTail = {
        0x6C, (uint8_t)nTail,
        (uint8_t)(nTotal & 0xFF), (uint8_t)((nTotal >> 8) & 0xFF),
        (uint8_t)((nTotal >> 16) & 0xFF), (uint8_t)((nTotal >> 24) & 0xFF),
    };
    aTail.insert(aTail.end(), aFileBytes.begin() + (ptrdiff_t)(nChunks * 255), aFileBytes.end());
    aTail.push_back(0x00);
    aExpected.push_back(aTail);

    CheckPackets(szLabel, aExpected);
}

}  // namespace

eD2GSGameType geGameType = GAMETYPE_LAN_HOST;
eD2PlayerClassID nD2PlayerClassID = (eD2PlayerClassID)0;
int D2GS_Connected = 0;
BOOL D2CLIENT_ExitVar3 = 0;

namespace D2Game::Save {
char szSaveCharacterName[16] = {};
}  // namespace D2Game::Save

namespace D2Client::ClientModeInGame {
D2IniConfigStrc* D2IniData_client = &g_sIniData;
D2BNetClientCallbacksStrc* __stdcall GetBNetClientCallbacks() { return &g_sBNetCallbacks; }
}  // namespace D2Client::ClientModeInGame

namespace D2Client {
uint32_t __stdcall IsArenaMode() { return 0; }
eD2PlayerClassIDDWORD __stdcall GetDefaultCharClass() { return (eD2PlayerClassIDDWORD)0; }
}  // namespace D2Client

namespace D2Client::GAME::Game {
D2BNetClientCallbacksStrc* __stdcall GetBNetClientCallbacks() { return &g_sBNetCallbacks; }
int ServerLoadingComplete = 0;
}  // namespace D2Client::GAME::Game

namespace D2Client::UI::Draw {
void __fastcall LoadGame(int32_t) {}
}  // namespace D2Client::UI::Draw

namespace D2Lang::StrTable::strtable {
int32_t __stdcall GetLanguageCode() { return g_nLanguageCode; }
}  // namespace D2Lang::StrTable::strtable

namespace D2Net::SRC::Client {
uint32_t __stdcall SendPacketAfterChecks(uint32_t nSize, int32_t, char* pBytes) {
    const uint8_t* p = (const uint8_t*)pBytes;
    g_aSentPackets.emplace_back(p, p + nSize);
    return 1;
}
}  // namespace D2Net::SRC::Client

namespace Fog {
BOOL __stdcall D2CheckExpansionGame() { return g_bExpansion; }
}  // namespace Fog

namespace Fog::Source::SFile {
int FOG_GetSavePath(char* szPath, size_t nSize) {
    if (!szPath || nSize == 0) {
        return 0;
    }
    snprintf(szPath, nSize, "%s", g_sTempSaveDir.c_str());
    return 1;
}
}  // namespace Fog::Source::SFile

namespace Fog::Memory {
void* __fastcall AllocClientMemory(size_t nAllocSize, char*, int32_t, int32_t) { return malloc(nAllocSize ? nAllocSize : 1); }
BOOL __fastcall FreeClientMemory(void* pMemoryToFree, char*, int32_t, int32_t) {
    free(pMemoryToFree);
    return TRUE;
}
}  // namespace Fog::Memory

namespace Fog::Src::ErrorManager {
void* __stdcall GetInstructionPointer() { return nullptr; }
void UnrecoverableInternalErrorHalt(char*, void*, int32_t nLine) {
    fprintf(stderr, "FATAL: UnrecoverableInternalErrorHalt line 0x%x\n", nLine);
    abort();
}
}  // namespace Fog::Src::ErrorManager

namespace Storm::Source::SSTR {
uint32_t __stdcall SStrCopy(char* szDst, char* szSrc, int32_t nMax) {
    if (!szDst || !szSrc || nMax <= 0) {
        return 0;
    }
    int32_t nCopied = 0;
    while (nCopied < nMax - 1 && szSrc[nCopied] != '\0') {
        szDst[nCopied] = szSrc[nCopied];
        ++nCopied;
    }
    szDst[nCopied] = '\0';
    return (uint32_t)nCopied;
}
}  // namespace Storm::Source::SSTR

int main() {
    g_sBNetCallbacks.pfnGetGameVersion = &StubGetGameVersion;

    TestGameLogon("GameLogon exp len0", TRUE, "");
    TestGameLogon("GameLogon exp len1", TRUE, "A");
    TestGameLogon("GameLogon exp mid", TRUE, "Bram");
    TestGameLogon("GameLogon exp max15", TRUE, "FifteenCharName");
    TestGameLogon("GameLogon classic mid", FALSE, "Maira");

    TestCreateGame("CreateGame lan len0", GAMETYPE_LAN_HOST, 2, "", "");
    TestCreateGame("CreateGame lan len1", GAMETYPE_LAN_HOST, 2, "G", "C");
    TestCreateGame("CreateGame lan mid", GAMETYPE_LAN_HOST, 2, "WifiTest", "Bram");
    TestCreateGame("CreateGame sp max15", GAMETYPE_SINGLEPLAYER, 3, "LongestGameName", "FifteenCharName");

    char szDirTemplate[] = "/tmp/d2_send_bytes_XXXXXX";
    char* szDir = mkdtemp(szDirTemplate);
    if (!szDir) {
        fprintf(stderr, "FAIL: mkdtemp failed\n");
        return 1;
    }
    g_sTempSaveDir = std::string(szDir) + "/";

    TestSaveFile("SaveFile short5", "Bram", {0x55, 0xAA, 0x55, 0xAA, 0x01});
    std::vector<uint8_t> aMulti(260);
    for (size_t i = 0; i < aMulti.size(); ++i) {
        aMulti[i] = (uint8_t)((i * 7 + 3) & 0xFF);
    }
    TestSaveFile("SaveFile multi260", "Bram", aMulti);

    rmdir(szDir);

    printf("send bytes: %d failures\n", g_nFailures);
    return g_nFailures ? 1 : 0;
}

#endif  // !defined(_WIN32) && D2_BACKEND_POSIX
