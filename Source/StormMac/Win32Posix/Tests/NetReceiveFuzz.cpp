#if !defined(_WIN32) && D2_BACKEND_POSIX

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include <atomic>
#include <vector>

#include "Source/D2Net/D2Net.globals.h"
#include "Source/D2Net/Src/Client.data.h"
#include "Source/D2Net/Src/Client.h"
#include "Source/D2Net/Src/D2Net.h"
#include "Source/D2Net/Src/Server.h"
#include "Source/Fog/Fog.globals.h"
#include "Source/Fog/Fog.h"
#include "Source/Fog/Source/SSComp.h"
#include "Source/Fog/Src/D2Net.h"
#if D2_WIFI_PLAY
#include "Source/StormMac/Win32Posix/WifiPlay.h"
#endif

extern "C" int socketpair(int domain, int type, int protocol, int sv[2]);

namespace {

constexpr int kLinuxAfUnix = 1;
constexpr int kLinuxSockStream = 1;
constexpr long kFionbio = -0x7ffb9982;

std::atomic<int> g_nLiveAllocs{0};
std::atomic<int> g_nHaltCount{0};
uint8_t g_aStandardCodeLengths[256] = {};
bool g_bInitDone = false;

void EnsureInit() {
    if (!g_bInitDone) {
        memcpy(g_aStandardCodeLengths, Fog::Source::SSComp::gabHuffmanCodeLengths, 256);
        g_bInitDone = true;
    }
}

void ResetStandardTable() {
    EnsureInit();
    memcpy(Fog::Source::SSComp::gabHuffmanCodeLengths, g_aStandardCodeLengths, 256);
    if (!Fog::Source::SSComp::CompressBuildHuffmanDecodeTable(g_aStandardCodeLengths)) {
        abort();
    }
}

// Build a random valid complete 256-symbol Huffman code length table guided by fuzzer bytes.
void BuildValidTableFromBytes(const uint8_t* pData, size_t nSize, uint8_t aOut[256]) {
    uint8_t aTree[256];
    aTree[0] = 0;
    int nLeaves = 1;
    size_t nCursor = 0;
    while (nLeaves < 256) {
        int nPick = nCursor < nSize ? (pData[nCursor++] % nLeaves) : 0;
        if (aTree[nPick] >= 15) {
            for (int i = 0; i < nLeaves; ++i) {
                if (aTree[i] < 15) {
                    nPick = i;
                    break;
                }
            }
        }
        uint8_t nDepth = (uint8_t)(aTree[nPick] + 1);
        aTree[nPick] = nDepth;
        aTree[nLeaves++] = nDepth;
    }
    for (int i = 0; i < 256; ++i) {
        aOut[i] = aTree[i];
    }
}

void FuzzRawTable(const uint8_t* pData, size_t nSize) {
    ResetStandardTable();
    uint8_t aBeforeLen[256];
    uint8_t aBeforeNext[256];
    memcpy(aBeforeLen, Fog::Source::SSComp::gabHuffmanCodeLengths, 256);
    memcpy(aBeforeNext, Fog::Source::SSComp::gabHuffmanNextTable, 256);

    uint8_t aTable[256];
    if (nSize >= 256) {
        memcpy(aTable, pData, 256);
    } else if (nSize >= 128) {
        for (int i = 0; i < 128; ++i) {
            aTable[2 * i] = (uint8_t)((pData[i] & 0x0F) + 1);
            aTable[2 * i + 1] = (uint8_t)((pData[i] >> 4) + 1);
        }
    } else {
        for (int i = 0; i < 256; ++i) {
            aTable[i] = nSize ? pData[i % nSize] : 0;
        }
    }

    BOOL bOk = Fog::Source::SSComp::CompressBuildHuffmanDecodeTable(aTable);
    if (!bOk) {
        if (memcmp(aBeforeLen, Fog::Source::SSComp::gabHuffmanCodeLengths, 256) != 0 ||
            memcmp(aBeforeNext, Fog::Source::SSComp::gabHuffmanNextTable, 256) != 0) {
            abort();
        }
        return;
    }

    uint32_t nKraft = 0;
    for (int i = 0; i < 256; ++i) {
        if (aTable[i] == 0 || aTable[i] > 15) {
            abort();
        }
        nKraft += 1u << (15 - aTable[i]);
    }
    if (nKraft != (1u << 15)) {
        abort();
    }

    char aOut[256];
    const uint8_t* pTail = nSize > 256 ? pData + 256 : pData;
    size_t nTail = nSize > 256 ? nSize - 256 : nSize;
    uint32_t nOutLim = nSize ? (uint32_t)(pData[0] % sizeof(aOut)) : 0;
    (void)Fog::Src::D2Net::DecompressPacket(aOut, nOutLim, (char*)pTail, (uint32_t)nTail);
}

void FuzzGeneratedTableAndDecompress(const uint8_t* pData, size_t nSize) {
    ResetStandardTable();
    uint8_t aTable[256];
    BuildValidTableFromBytes(pData, nSize, aTable);
    bool bPerturb = nSize > 16 && (pData[0] & 0x10) != 0;
    if (bPerturb) {
        int nIdx = pData[1] & 0xFF;
        aTable[nIdx] = (uint8_t)((aTable[nIdx] + (pData[2] & 1 ? 1 : 15)) & 0x0F);
    }

    uint8_t aBeforeLen[256];
    memcpy(aBeforeLen, Fog::Source::SSComp::gabHuffmanCodeLengths, 256);
    BOOL bOk = Fog::Source::SSComp::CompressBuildHuffmanDecodeTable(aTable);
    if (!bPerturb && !bOk) {
        abort();
    }
    if (bOk) {
        uint8_t aAll[256];
        for (int i = 0; i < 256; ++i) {
            aAll[i] = (uint8_t)i;
        }
        char aComp[1024];
        char aDec[256];
        uint32_t nComp = Fog::Src::D2Net::CompressPacket(aComp, sizeof(aComp), (char*)aAll, sizeof(aAll));
        if (nComp == 0) {
            abort();
        }
        int32_t nDec = Fog::Src::D2Net::DecompressPacket(aDec, sizeof(aDec), aComp, nComp);
        if (nDec != 256 || memcmp(aDec, aAll, 256) != 0) {
            abort();
        }
        char aFuzzOut[512];
        uint32_t nLim = nSize ? (uint32_t)(pData[nSize - 1] % sizeof(aFuzzOut)) : 0;
        (void)Fog::Src::D2Net::DecompressPacket(aFuzzOut, nLim, (char*)pData, (uint32_t)nSize);
    } else if (memcmp(aBeforeLen, Fog::Source::SSComp::gabHuffmanCodeLengths, 256) != 0) {
        abort();
    }
}

void FuzzWholeStream(const uint8_t* pData, size_t nSize) {
    ResetStandardTable();
    std::vector<uint8_t> aStream;
    uint8_t nStyle = nSize ? (pData[0] & 3) : 0;
    const uint8_t* pBody = nSize > 1 ? pData + 1 : pData;
    size_t nBody = nSize > 1 ? nSize - 1 : 0;

    if (nStyle == 1) {
        aStream.push_back(0xAF);
        aStream.push_back(0x01);
    } else if (nStyle == 2) {
        // Prepend a valid 0xAF 0x81 table (lengths[0]=2, lengths[1]=9 -> first byte 0x81).
        aStream.assign(130, 0);
        aStream[0] = 0xAF;
        uint8_t aTable[256];
        aTable[0] = 2;
        aTable[1] = 9;
        for (int i = 2; i < 131; ++i) aTable[i] = 8;
        for (int i = 131; i < 256; ++i) aTable[i] = 9;
        for (int i = 0; i < 128; ++i) {
            aStream[1 + i] = (uint8_t)(((aTable[2 * i] - 1) & 0x0F) | (((aTable[2 * i + 1] - 1) & 0x0F) << 4));
        }
    } else if (nStyle == 3) {
        // Prepend 0xAF 0x81 with fuzzer-controlled table bytes.
        aStream.push_back(0xAF);
        aStream.push_back(0x81);
    }
    aStream.insert(aStream.end(), pBody, pBody + nBody);

    int aFds[2] = {-1, -1};
    if (socketpair(kLinuxAfUnix, kLinuxSockStream, 0, aFds) != 0) {
        abort();
    }
    u_long nOne = 1;
    ioctlsocket((SOCKET)aFds[1], kFionbio, &nOne);

    int nAllocsBefore = g_nLiveAllocs.load();
    D2Net::SRC::Client::ConnectToServer(CONNECTIONTYPE_SINGLEPLAYER, nullptr);
    D2Net::Game::Server::SetD2GSConnectionType(CONNECTIONTYPE_SERVER);
    D2Net::SRC::Client::CLIENT_SocketToServer = (SOCKET)aFds[0];
    D2Net::SRC::Client::SetConnected(1);
    char aTmp[0x204];
    while (D2Net::SRC::Client::ExtractPacketSizeFrom0xAE(aTmp, sizeof(aTmp)) != (uint32_t)-1) {
    }

    hClientConnectionThread = CreateThread(nullptr, 0, (LPTHREAD_START_ROUTINE)D2Net::SRC::Client::ThreadClientToServer, nullptr, 0, (LPDWORD)&D2Net::SRC::Client::gdwNetThreadId);

    size_t nStep = (nSize > 1 && pData[1]) ? (size_t)(pData[1] % 64 + 1) : aStream.size();
    if (nStep == 0) nStep = 1;
    for (size_t nOff = 0; nOff < aStream.size(); ) {
        size_t nChunk = aStream.size() - nOff < nStep ? aStream.size() - nOff : nStep;
        int nSent = send((SOCKET)aFds[1], (const char*)(aStream.data() + nOff), (int)nChunk, 0);
        if (nSent > 0) {
            nOff += (size_t)nSent;
        } else {
            break;
        }
    }
    closesocket((SOCKET)aFds[1]);

    if (WaitForSingleObject(hClientConnectionThread, 5000) != WAIT_OBJECT_0) {
        abort();
    }
    D2Net::SRC::Client::ShutdownConnection();
    if (g_nHaltCount.load() != 0 || g_nLiveAllocs.load() != nAllocsBefore) {
        abort();
    }
}

}  // namespace

namespace Fog::Memory {
void* __fastcall AllocClientMemory(size_t nAllocSize, char*, int32_t, int32_t) {
    ++g_nLiveAllocs;
    return malloc(nAllocSize ? nAllocSize : 1);
}
BOOL __fastcall FreeClientMemory(void* pMemoryToFree, char*, int32_t, int32_t) {
    if (pMemoryToFree) {
        --g_nLiveAllocs;
    }
    free(pMemoryToFree);
    return TRUE;
}
}  // namespace Fog::Memory

namespace Fog::Src::ErrorManager {
void* __stdcall GetInstructionPointer() { return nullptr; }
void UnrecoverableInternalErrorHalt(char*, void*, int32_t) {
    ++g_nHaltCount;
    abort();
}
}  // namespace Fog::Src::ErrorManager

namespace Fog::Src::Safesock {
int __fastcall CloseSocket(SOCKET hSocket) { return closesocket(hSocket); }
char* __fastcall InetNameToIp(char* szText) { return szText; }
}  // namespace Fog::Src::Safesock

namespace Fog::Src {
int32_t __fastcall SendPacketByClientId(D2QServerStrc*, int32_t, char*, uint32_t) { return 1; }
int __fastcall EnqueueClientPacket(D2QServerStrc*, char*, int, int) { return 1; }
}  // namespace Fog::Src

namespace Storm::Source::SSTR {
uint32_t __stdcall SStrLen(char* szText) { return szText ? (uint32_t)strlen(szText) : 0; }
uint32_t __stdcall SStrCopy(char* szDst, char* szSrc, int32_t nMax) {
    if (!szDst || !szSrc || nMax <= 0) return 0;
    int32_t n = 0;
    while (n < nMax - 1 && szSrc[n] != '\0') {
        szDst[n] = szSrc[n];
        ++n;
    }
    szDst[n] = '\0';
    return (uint32_t)n;
}
}  // namespace Storm::Source::SSTR

#if D2_WIFI_PLAY
namespace Win32Posix::Wifi {
Role Now() { return Role::None; }
int TakeClientSocket() { return -1; }
void ClientFault(const char*) {}
}  // namespace Win32Posix::Wifi
#endif

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* pData, size_t nSize) {
    EnsureInit();
    if (nSize == 0) {
        FuzzRawTable(pData, 0);
        return 0;
    }
    const uint8_t nMode = pData[0] & 3;
    if (nMode == 0) {
        FuzzRawTable(pData + 1, nSize - 1);
    } else if (nMode == 1 || nMode == 2) {
        FuzzGeneratedTableAndDecompress(pData + 1, nSize - 1);
    } else {
        FuzzWholeStream(pData + 1, nSize - 1);
    }
    return 0;
}

#endif
