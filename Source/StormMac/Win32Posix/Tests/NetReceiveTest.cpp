#if !defined(_WIN32) && D2_BACKEND_POSIX

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include <atomic>
#include <chrono>
#include <mutex>
#include <string>
#include <thread>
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
constexpr int kSolSocket = 0xffff;
constexpr int kSoSndBuf = 0x1001;
constexpr int kSoRcvBuf = 0x1002;
constexpr long kFionbio = -0x7ffb9982;

int g_nFailures = 0;
int g_nChecks = 0;
std::atomic<int> g_nLiveAllocs{0};
std::atomic<int> g_nHaltCount{0};

std::mutex g_tFaultMutex;
std::vector<std::string> g_aFaults;

#if D2_WIFI_PLAY
std::atomic<int> g_nWifiRole{0};
std::atomic<int> g_nGateClientFd{-1};
std::atomic<int> g_nTakeDelayMs{0};
#endif

uint8_t g_aStandardCodeLengths[256] = {};

void Check(bool bOk, const char* szWhat) {
    ++g_nChecks;
    if (!bOk) {
        ++g_nFailures;
        fprintf(stderr, "FAIL: %s\n", szWhat);
    }
}

void ClearFaults() {
    std::lock_guard<std::mutex> tLock(g_tFaultMutex);
    g_aFaults.clear();
}

std::vector<std::string> GetFaults() {
    std::lock_guard<std::mutex> tLock(g_tFaultMutex);
    return g_aFaults;
}

void ResetStandardTable() {
    memcpy(Fog::Source::SSComp::gabHuffmanCodeLengths, g_aStandardCodeLengths, 256);
    Check(Fog::Source::SSComp::CompressBuildHuffmanDecodeTable(g_aStandardCodeLengths) == TRUE, "reset standard table");
}

void ClearDecodeTable() {
    memset(Fog::Source::SSComp::gaHuffmanFastDecodeTable, 0, sizeof(Fog::Source::SSComp::gaHuffmanFastDecodeTable));
    memset(Fog::Source::SSComp::gabHuffmanNextTable, 0, sizeof(Fog::Source::SSComp::gabHuffmanNextTable));
}

void MakeLen15Table(uint8_t aOut[256]) {
    const uint8_t aPrefix0[8] = {15, 15, 14, 13, 12, 11, 10, 9};
    memcpy(aOut, aPrefix0, 8);
    aOut[8] = 1;
    for (int i = 9; i < 16; ++i) {
        aOut[i] = 8;
    }
    for (int i = 16; i < 256; ++i) {
        aOut[i] = 9;
    }
}

void MakeManyLen15Table(uint8_t aOut[256]) {
    const uint8_t aPrefix15[8] = {15, 15, 14, 13, 12, 11, 10, 9};
    int nAt = 0;
    for (int p = 0; p < 31; ++p) {
        memcpy(aOut + nAt, aPrefix15, 8);
        nAt += 8;
    }
    const uint8_t aPrefix12[5] = {12, 12, 11, 10, 9};
    memcpy(aOut + nAt, aPrefix12, 5);
    nAt += 5;
    aOut[nAt++] = 1;
    aOut[nAt++] = 2;
    aOut[nAt++] = 3;
}

void MakeValid0x81Table(uint8_t aOut[256], bool bVariantB) {
    aOut[0] = 2;
    aOut[1] = 9;
    if (!bVariantB) {
        for (int i = 2; i < 131; ++i) {
            aOut[i] = 8;
        }
        for (int i = 131; i < 256; ++i) {
            aOut[i] = 9;
        }
    } else {
        for (int i = 2; i < 127; ++i) {
            aOut[i] = 9;
        }
        for (int i = 127; i < 256; ++i) {
            aOut[i] = 8;
        }
    }
}

std::vector<uint8_t> Build0xAf81Packet(const uint8_t aLengths[256]) {
    std::vector<uint8_t> aPkt(130, 0);
    aPkt[0] = 0xAF;
    for (int i = 0; i < 128; ++i) {
        uint8_t lo = (uint8_t)((aLengths[2 * i] - 1) & 0x0F);
        uint8_t hi = (uint8_t)((aLengths[2 * i + 1] - 1) & 0x0F);
        aPkt[1 + i] = (uint8_t)(lo | (hi << 4));
    }
    return aPkt;
}

std::vector<uint8_t> CompressFrame(const std::vector<uint8_t>& aPlain, bool bForceTwoByte = false) {
    char aComp[2048];
    uint32_t nComp = Fog::Src::D2Net::CompressPacket(aComp, sizeof(aComp), (char*)aPlain.data(), (uint32_t)aPlain.size());
    Check(nComp > 0, "CompressFrame CompressPacket > 0");
    std::vector<uint8_t> aOut;
    if (!bForceTwoByte && nComp + 1 < 0xF0) {
        aOut.push_back((uint8_t)(nComp + 1));
    } else {
        uint32_t nTotal = nComp + 2;
        aOut.push_back((uint8_t)(0xF0 | ((nTotal >> 8) & 0x0F)));
        aOut.push_back((uint8_t)(nTotal & 0xFF));
    }
    aOut.insert(aOut.end(), (uint8_t*)aComp, (uint8_t*)aComp + nComp);
    return aOut;
}

struct ClientHarness {
    int aFds[2] = {-1, -1};
    bool bStarted = false;

    bool Start(bool bSetNonBlockingPeer = false, bool bViaGate = false) {
        if (socketpair(kLinuxAfUnix, kLinuxSockStream, 0, aFds) != 0) {
            return false;
        }
        if (bSetNonBlockingPeer) {
            u_long nOne = 1;
            ioctlsocket((SOCKET)aFds[1], kFionbio, &nOne);
        }
        D2Net::Game::Server::SetD2GSConnectionType(CONNECTIONTYPE_SERVER);
        ClearFaults();
#if D2_WIFI_PLAY
        if (bViaGate) {
            g_nWifiRole.store((int)Win32Posix::Wifi::Role::Guest);
            g_nGateClientFd.store(aFds[0]);
            D2Net::SRC::Client::ConnectToServer(CONNECTIONTYPE_SERVER, (char*)"127.0.0.1");
            int nRes = 1;
            for (int i = 0; i < 50 && nRes == 1; ++i) {
                nRes = D2Net::Game::Server::CreateThreadClientSocketOrSingleplayer();
            }
            g_nWifiRole.store((int)Win32Posix::Wifi::Role::None);
            if (nRes != 2) {
                return false;
            }
            aFds[0] = -1;
            bStarted = true;
            return true;
        }
#else
        (void)bViaGate;
#endif
        D2Net::SRC::Client::ConnectToServer(CONNECTIONTYPE_SINGLEPLAYER, nullptr);
        D2Net::Game::Server::SetD2GSConnectionType(CONNECTIONTYPE_SERVER);
        D2Net::SRC::Client::CLIENT_SocketToServer = (SOCKET)aFds[0];
        aFds[0] = -1;
        D2Net::SRC::Client::SetConnected(1);
        hClientConnectionThread = CreateThread(nullptr, 0, (LPTHREAD_START_ROUTINE)D2Net::SRC::Client::ThreadClientToServer, nullptr, 0, (LPDWORD)&D2Net::SRC::Client::gdwNetThreadId);
        // Drain the synthetic single-player 0xAF00 if any was queued.
        char aTmp[0x204];
        while (D2Net::SRC::Client::ExtractPacketSizeFrom0xAE(aTmp, sizeof(aTmp)) != (uint32_t)-1) {
        }
        bStarted = true;
        return true;
    }

    bool SendAll(const uint8_t* pData, size_t nLen) {
        size_t nSent = 0;
        while (nSent < nLen) {
            int n = send((SOCKET)aFds[1], (const char*)(pData + nSent), (int)(nLen - nSent), 0);
            if (n <= 0) {
                return false;
            }
            nSent += (size_t)n;
        }
        return true;
    }

    void ClosePeer() {
        if (aFds[1] >= 0) {
            closesocket((SOCKET)aFds[1]);
            aFds[1] = -1;
        }
    }

    bool WaitDisconnected(int nTimeoutMs) {
        auto tEnd = std::chrono::steady_clock::now() + std::chrono::milliseconds(nTimeoutMs);
        while (std::chrono::steady_clock::now() < tEnd) {
            if (!D2Net::SRC::Client::IsConnected()) {
                return WaitForSingleObject(hClientConnectionThread, (DWORD)nTimeoutMs) == WAIT_OBJECT_0;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        }
        return false;
    }

    std::vector<std::vector<uint8_t>> DrainAllPackets() {
        std::vector<std::vector<uint8_t>> aOut;
        char aBuf[0x204];
        for (;;) {
            uint32_t n = D2Net::SRC::Client::ExtractPacketSizeFrom0xAE(aBuf, sizeof(aBuf));
            if (n == (uint32_t)-1) {
                break;
            }
            aOut.emplace_back((uint8_t*)aBuf, (uint8_t*)aBuf + n);
        }
        for (;;) {
            uint32_t n = D2Net::SRC::Client::ExtractPacketSizeTo0xAE(aBuf, sizeof(aBuf));
            if (n == (uint32_t)-1) {
                break;
            }
            aOut.emplace_back((uint8_t*)aBuf, (uint8_t*)aBuf + n);
        }
        return aOut;
    }

    void Stop() {
        ClosePeer();
        if (bStarted) {
            D2Net::SRC::Client::ShutdownConnection();
            bStarted = false;
        }
        if (aFds[0] >= 0) {
            closesocket((SOCKET)aFds[0]);
            aFds[0] = -1;
        }
    }

    ~ClientHarness() { Stop(); }
};

void VerifyStandardTableStillWorks(const char* szContext) {
    Check(memcmp(Fog::Source::SSComp::gabHuffmanCodeLengths, g_aStandardCodeLengths, 256) == 0, szContext);
    uint8_t aPlain[16] = {0x00, 0x01, 0x02, 0x04, 0x05, 0xAF, 0x55, 0xAA, 0xFE, 0xFF, 0x10, 0x20, 0x30, 0x40, 0x50, 0x60};
    char aComp[64] = {};
    char aOut[64] = {};
    uint32_t nComp = Fog::Src::D2Net::CompressPacket(aComp, sizeof(aComp), (char*)aPlain, sizeof(aPlain));
    Check(nComp > 0, szContext);
    int32_t nDec = Fog::Src::D2Net::DecompressPacket(aOut, sizeof(aOut), aComp, nComp);
    Check(nDec == (int32_t)sizeof(aPlain) && memcmp(aOut, aPlain, sizeof(aPlain)) == 0, szContext);
}

void VerifyRoundTripAll256(const char* szContext) {
    uint8_t aAll[256];
    for (int i = 0; i < 256; ++i) {
        aAll[i] = (uint8_t)i;
    }
    char aComp[1024] = {};
    char aOut[512] = {};
    uint32_t nComp = Fog::Src::D2Net::CompressPacket(aComp, sizeof(aComp), (char*)aAll, sizeof(aAll));
    Check(nComp > 0, szContext);
    int32_t nDec = Fog::Src::D2Net::DecompressPacket(aOut, sizeof(aOut), aComp, nComp);
    Check(nDec == 256 && memcmp(aOut, aAll, 256) == 0, szContext);
}

void TestTablesValid() {
    ResetStandardTable();
    VerifyRoundTripAll256("table standard round-trip");

    uint8_t aAll8[256];
    memset(aAll8, 8, sizeof(aAll8));
    Check(Fog::Source::SSComp::CompressBuildHuffmanDecodeTable(aAll8) == TRUE, "table all-8 accepted");
    VerifyRoundTripAll256("table all-8 round-trip");

    uint8_t aLen15[256];
    MakeLen15Table(aLen15);
    Check(Fog::Source::SSComp::CompressBuildHuffmanDecodeTable(aLen15) == TRUE, "table complete-len15 accepted");
    VerifyRoundTripAll256("table complete-len15 round-trip");

    uint8_t aManyLen15[256];
    MakeManyLen15Table(aManyLen15);
    Check(Fog::Source::SSComp::CompressBuildHuffmanDecodeTable(aManyLen15) == TRUE, "table many-len15 accepted");
    VerifyRoundTripAll256("table many-len15 round-trip");

    ResetStandardTable();
}

void TestTablesInvalid() {
    ResetStandardTable();

    // Reviewer's REVIEW.md case: 0x81 followed by zeros -> lengths 2, 9, and 254 ones.
    uint8_t aReviewer[256];
    memset(aReviewer, 1, sizeof(aReviewer));
    aReviewer[0] = 2;
    aReviewer[1] = 9;
    Check(Fog::Source::SSComp::CompressBuildHuffmanDecodeTable(aReviewer) == FALSE, "table reviewer 0x81+zeros refused");
    VerifyStandardTableStillWorks("old table valid after reviewer case");

    // Oversubscribed by 1.
    uint8_t aOver1[256];
    MakeLen15Table(aOver1);
    aOver1[0] = 14;
    Check(Fog::Source::SSComp::CompressBuildHuffmanDecodeTable(aOver1) == FALSE, "table oversubscribed by 1 refused");
    VerifyStandardTableStillWorks("old table valid after oversubscribed by 1");

    // Incomplete by 1.
    uint8_t aUnder1[256];
    MakeLen15Table(aUnder1);
    aUnder1[2] = 15;
    Check(Fog::Source::SSComp::CompressBuildHuffmanDecodeTable(aUnder1) == FALSE, "table incomplete by 1 refused");
    VerifyStandardTableStillWorks("old table valid after incomplete by 1");

    // All 9s (REVIEW.md incomplete case).
    uint8_t aAll9[256];
    memset(aAll9, 9, sizeof(aAll9));
    Check(Fog::Source::SSComp::CompressBuildHuffmanDecodeTable(aAll9) == FALSE, "table all-9 refused");
    VerifyStandardTableStillWorks("old table valid after all-9");

    // All 15s.
    uint8_t aAll15[256];
    memset(aAll15, 15, sizeof(aAll15));
    Check(Fog::Source::SSComp::CompressBuildHuffmanDecodeTable(aAll15) == FALSE, "table all-15 refused");
    VerifyStandardTableStillWorks("old table valid after all-15");

    // Length 0.
    uint8_t aLen0[256];
    memcpy(aLen0, g_aStandardCodeLengths, 256);
    aLen0[42] = 0;
    Check(Fog::Source::SSComp::CompressBuildHuffmanDecodeTable(aLen0) == FALSE, "table len 0 refused");
    VerifyStandardTableStillWorks("old table valid after len 0");

    // Length 16.
    uint8_t aLen16[256];
    memcpy(aLen16, g_aStandardCodeLengths, 256);
    aLen16[42] = 16;
    Check(Fog::Source::SSComp::CompressBuildHuffmanDecodeTable(aLen16) == FALSE, "table len 16 refused");
    VerifyStandardTableStillWorks("old table valid after len 16");
}

void TestDecompressNoTable() {
    // No table accepted yet: must fail cleanly (< 0), never dereference null.
    ClearDecodeTable();
    char aOut[64] = {};
    char aIn[4] = {(char)0xFF, 0, 0, 0};
    Check(Fog::Src::D2Net::DecompressPacket(aOut, sizeof(aOut), aIn, sizeof(aIn)) < 0, "decompress without table returns < 0");
    ResetStandardTable();
}

void TestDecompressBounds() {
    ResetStandardTable();
    char aOut[64] = {};
    char aIn[4] = {(char)0xFF, 0, 0, 0};
    Check(Fog::Src::D2Net::DecompressPacket(aOut, sizeof(aOut), aIn, 0) == 0, "decompress empty returns 0");

    uint8_t aPlain[16];
    memset(aPlain, 0x00, sizeof(aPlain));
    char aComp[64] = {};
    uint32_t nComp = Fog::Src::D2Net::CompressPacket(aComp, sizeof(aComp), (char*)aPlain, sizeof(aPlain));
    Check(nComp == 2, "16 zeros compress to 2 bytes");
    Check(Fog::Src::D2Net::DecompressPacket(aOut, 16, aComp, nComp) == 16, "decompress exact fit returns 16");
    Check(Fog::Src::D2Net::DecompressPacket(aOut, 15, aComp, nComp) < 0, "decompress buffer too small returns < 0");
    Check(Fog::Src::D2Net::DecompressPacket(aOut, 0, aComp, nComp) < 0, "decompress zero buffer for non-empty returns < 0");
}

void TestRefusedTableClosesClient() {
    ResetStandardTable();
    ClientHarness tClient;
    Check(tClient.Start(), "refused-table start");
    std::vector<uint8_t> aBad(130, 0);
    aBad[0] = 0xAF;
    aBad[1] = 0x81;
    tClient.SendAll(aBad.data(), aBad.size());
    Check(tClient.WaitDisconnected(1500), "refused 0xAF 0x81 closes connection");
#if D2_WIFI_PLAY
    Check(!GetFaults().empty(), "refused 0xAF 0x81 records ClientFault");
#endif
    VerifyStandardTableStillWorks("old table valid after 0xAF 0x81 refusal");
    tClient.Stop();
}

void TestAf81Twice() {
    // Valid 0xAF 0x81, frame with table A, second valid 0xAF 0x81, frame with table B.
    ResetStandardTable();
    uint8_t aTableA[256], aTableB[256];
    MakeValid0x81Table(aTableA, false);
    MakeValid0x81Table(aTableB, true);
    std::vector<uint8_t> aPktA = Build0xAf81Packet(aTableA);
    std::vector<uint8_t> aPktB = Build0xAf81Packet(aTableB);

    Check(Fog::Source::SSComp::CompressBuildHuffmanDecodeTable(aTableA) == TRUE, "tableA build");
    std::vector<uint8_t> aPlain1 = {0x00, 0x02, 0x04, 0x05};
    std::vector<uint8_t> aFrame1 = CompressFrame(aPlain1);
    std::vector<uint8_t> aFrameB = CompressFrame(aPktB);

    Check(Fog::Source::SSComp::CompressBuildHuffmanDecodeTable(aTableB) == TRUE, "tableB build");
    std::vector<uint8_t> aPlain2 = {0x04, 0x05, 0x06, 0x00};
    std::vector<uint8_t> aFrame2 = CompressFrame(aPlain2);

    ResetStandardTable();
    ClientHarness tClient;
    Check(tClient.Start(), "af81-twice valid start");
    tClient.SendAll(aPktA.data(), aPktA.size());
    tClient.SendAll(aFrame1.data(), aFrame1.size());
    tClient.SendAll(aFrameB.data(), aFrameB.size());
    tClient.SendAll(aFrame2.data(), aFrame2.size());
    tClient.ClosePeer();
    Check(tClient.WaitDisconnected(1500), "af81-twice valid EOF");
    auto aGot = tClient.DrainAllPackets();
    Check(aGot.size() == 10, "af81-twice valid got 2x0xAF + 8 packets");
    if (aGot.size() == 10) {
        Check(aGot[0] == aPktA && aGot[1] == aPktB, "af81-twice 0xAF packets match");
        Check(aGot[2][0] == 0x00 && aGot[3][0] == 0x02 && aGot[4][0] == 0x04 && aGot[5][0] == 0x05, "af81-twice tableA packets");
        Check(aGot[6][0] == 0x04 && aGot[7][0] == 0x05 && aGot[8][0] == 0x06 && aGot[9][0] == 0x00, "af81-twice tableB packets");
    }
    tClient.Stop();

    // Valid 0xAF 0x81 followed by invalid 0xAF 0x81: ends connection, table A stays valid.
    Check(Fog::Source::SSComp::CompressBuildHuffmanDecodeTable(aTableA) == TRUE, "tableA rebuild");
    std::vector<uint8_t> aBad81(130, 0);
    aBad81[0] = 0xAF;
    aBad81[1] = 0x81;
    std::vector<uint8_t> aBadFrame = CompressFrame(aBad81);

    ResetStandardTable();
    ClientHarness tClient2;
    Check(tClient2.Start(), "af81-twice invalid start");
    tClient2.SendAll(aPktA.data(), aPktA.size());
    tClient2.SendAll(aBadFrame.data(), aBadFrame.size());
    Check(tClient2.WaitDisconnected(1500), "af81-twice second invalid closes connection");
#if D2_WIFI_PLAY
    Check(!GetFaults().empty(), "af81-twice second invalid records ClientFault");
#endif
    Check(memcmp(Fog::Source::SSComp::gabHuffmanCodeLengths, aTableA, 256) == 0, "tableA preserved after second invalid 0xAF 0x81");
    tClient2.Stop();
    ResetStandardTable();
}

void TestPacketLenZero() {
    ResetStandardTable();
    ClientHarness tClient;
    Check(tClient.Start(), "len0 start");
    int nBefore = g_nLiveAllocs.load();
    const uint8_t aZeroLen[2] = {0x3E, 0x00};
    tClient.SendAll(aZeroLen, sizeof(aZeroLen));
    Check(tClient.WaitDisconnected(1500), "packet len 0 ends connection");
#if D2_WIFI_PLAY
    Check(!GetFaults().empty(), "packet len 0 records ClientFault");
#endif
    tClient.Stop();
    Check(g_nLiveAllocs.load() <= nBefore, "packet len 0 did not leak memory");
}

void TestPacketLenOversize() {
    ResetStandardTable();
    ClientHarness tClient;
    Check(tClient.Start(), "oversize start");
    uint8_t aOver[16] = {};
    aOver[0] = 0x16;
    aOver[1] = 0x05;
    aOver[2] = 0x02;
    tClient.SendAll(aOver, sizeof(aOver));
    Check(tClient.WaitDisconnected(1500), "packet >0x204 ends connection");
    Check(g_nHaltCount.load() == 0, "packet >0x204 did not halt");
#if D2_WIFI_PLAY
    Check(!GetFaults().empty(), "packet >0x204 records ClientFault");
#endif
    tClient.Stop();
}

void TestCompressedRecvBound() {
    ResetStandardTable();
    ClientHarness tClient;
    Check(tClient.Start(), "comp-bound start");
    const uint8_t aGreet[2] = {0xAF, 0x01};
    tClient.SendAll(aGreet, 2);
    // Wait until greeting is processed so bCompressedMode is TRUE.
    char aTmp[0x204];
    bool bGotGreet = false;
    for (int i = 0; i < 200; ++i) {
        if (D2Net::SRC::Client::ExtractPacketSizeFrom0xAE(aTmp, sizeof(aTmp)) == 2) {
            bGotGreet = true;
            break;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    Check(bGotGreet, "comp-bound got 0xAF 0x01");

    // Partial frame header for size 2000 (0xF7 0xD0) with 1500 bytes first, then 1460 more bytes.
    std::vector<uint8_t> aPart1(1500, 0x00);
    aPart1[0] = 0xF7;
    aPart1[1] = 0xD0;
    tClient.SendAll(aPart1.data(), aPart1.size());
    std::this_thread::sleep_for(std::chrono::milliseconds(30));
    std::vector<uint8_t> aPart2(1460, 0x00);
    tClient.SendAll(aPart2.data(), aPart2.size());
    // Frame 2000 bytes of zeros decodes 0 bytes or fails/completes without stack overflow; trailing 960 bytes start with 0x00 -> fault.
    Check(tClient.WaitDisconnected(1500), "comp-bound ends cleanly without stack overflow");
    tClient.Stop();
}

void TestUncompressedRecvBound() {
    ResetStandardTable();
    ClientHarness tClient;
    Check(tClient.Start(), "uncomp-bound start");
    // Unknown opcode 0xFF never forms a packet; 1000 bytes + 1460 bytes must not overflow pBytes[1976].
    std::vector<uint8_t> aChunk1(1000, 0xFF);
    tClient.SendAll(aChunk1.data(), aChunk1.size());
    std::this_thread::sleep_for(std::chrono::milliseconds(30));
    std::vector<uint8_t> aChunk2(1460, 0xFF);
    tClient.SendAll(aChunk2.data(), aChunk2.size());
    Check(tClient.WaitDisconnected(1500), "uncomp-bound full buffer ends connection cleanly");
#if D2_WIFI_PLAY
    Check(!GetFaults().empty(), "uncomp-bound records ClientFault");
#endif
    tClient.Stop();
}

void TestFrameSizes() {
    ResetStandardTable();
    auto RunBadFrame = [](const char* szLabel, const std::vector<uint8_t>& aBadBytes) {
        ClientHarness tClient;
        Check(tClient.Start(), szLabel);
        const uint8_t aGreet[2] = {0xAF, 0x01};
        tClient.SendAll(aGreet, 2);
        char aTmp[0x204];
        for (int i = 0; i < 200; ++i) {
            if (D2Net::SRC::Client::ExtractPacketSizeFrom0xAE(aTmp, sizeof(aTmp)) == 2) {
                break;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        }
        tClient.SendAll(aBadBytes.data(), aBadBytes.size());
        Check(tClient.WaitDisconnected(1500), szLabel);
#if D2_WIFI_PLAY
        Check(!GetFaults().empty(), szLabel);
#endif
        tClient.Stop();
    };

    RunBadFrame("frame size 0 (1B head)", {0x00, 0x00});
    RunBadFrame("frame size 1 (1B head)", {0x01, 0x00});
    RunBadFrame("frame size 0 (2B head)", {0xF0, 0x00});
    RunBadFrame("frame size 1 (2B head)", {0xF0, 0x01});
    RunBadFrame("frame size 2 (2B head)", {0xF0, 0x02});
    RunBadFrame("frame size 0xFFF", std::vector<uint8_t>(64, 0xFF));

    // Valid frame sizes: 2, 0xEF, and 0xF0.
    std::vector<uint8_t> aPlain2(8, 0x00);
    std::vector<uint8_t> aFrame2 = CompressFrame(aPlain2);
    Check(aFrame2.size() == 2, "valid frame size 2 constructed");

    std::vector<uint8_t> aPlain238(317, 0x02);
    std::vector<uint8_t> aFrameEf = CompressFrame(aPlain238, false);
    Check(aFrameEf.size() == 0xEF, "valid frame size 0xEF constructed");

    std::vector<uint8_t> aFrameF0 = CompressFrame(aPlain238, true);
    Check(aFrameF0.size() == 0xF0 && aFrameF0[0] == 0xF0 && aFrameF0[1] == 0xF0, "valid frame size 0xF0 constructed");

    ClientHarness tClient;
    Check(tClient.Start(), "valid frame sizes start");
    const uint8_t aGreet[2] = {0xAF, 0x01};
    tClient.SendAll(aGreet, 2);
    tClient.SendAll(aFrame2.data(), aFrame2.size());
    tClient.SendAll(aFrameEf.data(), aFrameEf.size());
    tClient.SendAll(aFrameF0.data(), aFrameF0.size());
    tClient.ClosePeer();
    Check(tClient.WaitDisconnected(1500), "valid frame sizes EOF");
    auto aGot = tClient.DrainAllPackets();
    Check(aGot.size() == 1 + 8 + 317 + 317, "valid frames 2, 0xEF, 0xF0 delivered all 643 packets");
    tClient.Stop();
}

void TestDecompressOverflowClosesClient() {
    ResetStandardTable();
    ClientHarness tClient;
    Check(tClient.Start(), "decomp-overflow start");
    const uint8_t aGreet[2] = {0xAF, 0x01};
    tClient.SendAll(aGreet, 2);
    char aTmp[0x204];
    for (int i = 0; i < 200; ++i) {
        if (D2Net::SRC::Client::ExtractPacketSizeFrom0xAE(aTmp, sizeof(aTmp)) == 2) {
            break;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    // 250 bytes of 0xFF = 2000 1-bits = 2000 decoded 0x00 bytes (> 1976-byte buffer), followed by a valid frame.
    std::vector<uint8_t> aStream;
    aStream.push_back(0xF0);
    aStream.push_back(0xFC);
    aStream.insert(aStream.end(), 250, 0xFF);
    std::vector<uint8_t> aFollow = CompressFrame({0x04});
    aStream.insert(aStream.end(), aFollow.begin(), aFollow.end());
    tClient.SendAll(aStream.data(), aStream.size());
    Check(tClient.WaitDisconnected(1500), "decompress overflow ends connection immediately");
    auto aGot = tClient.DrainAllPackets();
    Check(aGot.empty(), "follow-up frame after decompress overflow was not parsed");
#if D2_WIFI_PLAY
    Check(!GetFaults().empty(), "decompress overflow records ClientFault");
#endif
    tClient.Stop();
}

void TestStreamCutAtEveryPlace() {
    ResetStandardTable();
    std::vector<uint8_t> aWire = {0xAF, 0x01};
    std::vector<uint8_t> aF1 = CompressFrame({0x00, 0x02, 0x04, 0x05, 0x06});
    std::vector<uint8_t> aF2 = CompressFrame({0x07, 0x11, 0x22, 0x33, 0x44, 0x55});
    std::vector<uint8_t> aF3 = CompressFrame({0x19, 0x01, 0x1A, 0x02});
    aWire.insert(aWire.end(), aF1.begin(), aF1.end());
    aWire.insert(aWire.end(), aF2.begin(), aF2.end());
    aWire.insert(aWire.end(), aF3.begin(), aF3.end());

    const std::vector<std::vector<uint8_t>> aExpected = {
        {0xAF, 0x01},
        {0x00}, {0x02}, {0x04}, {0x05}, {0x06},
        {0x07, 0x11, 0x22, 0x33, 0x44, 0x55},
        {0x19, 0x01}, {0x1A, 0x02},
    };

    for (size_t nCut = 0; nCut <= aWire.size(); ++nCut) {
        ClientHarness tClient;
        if (!tClient.Start()) {
            Check(false, "cut test start");
            return;
        }
        if (nCut == 0) {
            tClient.SendAll(aWire.data(), aWire.size());
        } else if (nCut == aWire.size()) {
            for (size_t i = 0; i < aWire.size(); ++i) {
                tClient.SendAll(&aWire[i], 1);
            }
        } else {
            tClient.SendAll(aWire.data(), nCut);
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
            tClient.SendAll(aWire.data() + nCut, aWire.size() - nCut);
        }
        tClient.ClosePeer();
        Check(tClient.WaitDisconnected(1500), "cut test EOF");
        auto aGot = tClient.DrainAllPackets();
        Check(aGot == aExpected, "cut test exact packets");
        tClient.Stop();
    }
}

// The largest message, 0x204 bytes, comes through; one byte more ends the connection. A normal end is no fault, and a fault is told once.
void TestLimitsAndFaults() {
    for (int nSize : {0x204, 0x205}) {
        ResetStandardTable();
        ClientHarness tClient;
        Check(tClient.Start(), "limits start");
        std::vector<uint8_t> aMessage(nSize, 0x11);
        aMessage[0] = 0x16;
        aMessage[1] = (uint8_t)nSize;
        aMessage[2] = (uint8_t)(nSize >> 8);
        std::vector<uint8_t> aWire = {0xAF, 0x01};
        std::vector<uint8_t> aFrame = CompressFrame(aMessage);
        aWire.insert(aWire.end(), aFrame.begin(), aFrame.end());
        aWire.push_back(0xB0);  // the server's goodbye, never packed
        tClient.SendAll(aWire.data(), aWire.size());
        tClient.ClosePeer();
        Check(tClient.WaitDisconnected(1500), "limits end");
        const auto aGot = tClient.DrainAllPackets();
        const bool bFits = nSize == 0x204;
        Check(aGot.size() == (bFits ? 2u : 1u) && (!bFits || aGot[1] == aMessage), "a message of 0x204 bytes comes through, 0x205 does not");
        for (int i = 0; i < 3; ++i) {
            char nPing = 0x6D;
            D2Net::SRC::Client::SendPacketAfterChecks(1, 0, &nPing);
        }
#if D2_WIFI_PLAY
        Check(GetFaults().size() == (bFits ? 0u : 1u), "no fault at a normal end, one fault after a bad message");
#endif
        tClient.Stop();
    }
}

// The server's time stamp message gets the moment of its arrival.
void TestTimeStamp() {
    ResetStandardTable();
    ClientHarness tClient;
    Check(tClient.Start(), "time stamp start");
    std::vector<uint8_t> aWire = {0xAF, 0x01};
    std::vector<uint8_t> aMessage(33, 0);
    aMessage[0] = 0x8F;
    const std::vector<uint8_t> aFrame = CompressFrame(aMessage);
    aWire.insert(aWire.end(), aFrame.begin(), aFrame.end());
    aWire.push_back(0xB0);
    const uint32_t nBefore = GetTickCount();
    tClient.SendAll(aWire.data(), aWire.size());
    tClient.ClosePeer();
    Check(tClient.WaitDisconnected(1500), "time stamp end");
    const auto aGot = tClient.DrainAllPackets();
    uint32_t nStamp = 0;
    if (aGot.size() == 2 && aGot[1].size() == aMessage.size()) {
        memcpy(&nStamp, aGot[1].data() + 0xd, 4);
    }
    Check(nStamp - nBefore < 10000, "0x8F has the time of its arrival");
    tClient.Stop();
}

// A server that sends faster than the game takes. In a Wi-Fi game it ends the connection, elsewhere every message waits as in 1.14d. The
// game must never wait long for its next message.
void TestFlood(bool bWifi) {
    constexpr int kFrames = 200, kMessages = 0x200;
    ResetStandardTable();
    ClientHarness tClient;
    Check(tClient.Start(true), "flood start");
#if D2_WIFI_PLAY
    g_nWifiRole.store((int)(bWifi ? Win32Posix::Wifi::Role::Guest : Win32Posix::Wifi::Role::None));
#endif
    std::vector<uint8_t> aWire = {0xAF, 0x01};
    const std::vector<uint8_t> aFrame = CompressFrame(std::vector<uint8_t>(kMessages, 0x00));
    for (int i = 0; i < kFrames; ++i) {
        aWire.insert(aWire.end(), aFrame.begin(), aFrame.end());
    }
    size_t nSent = 0;
    const auto tEnd = std::chrono::steady_clock::now() + std::chrono::seconds(20);
    while (nSent < aWire.size() && D2Net::SRC::Client::IsConnected() && std::chrono::steady_clock::now() < tEnd) {
        const int n = send((SOCKET)tClient.aFds[1], (const char*)aWire.data() + nSent, (int)(aWire.size() - nSent), 0);
        if (n > 0) {
            nSent += (size_t)n;
        } else {
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
    }
    if (bWifi) {
        Check(tClient.WaitDisconnected(5000), "a flood ends a Wi-Fi game's connection");
#if D2_WIFI_PLAY
        Check(GetFaults().size() == 1 && GetFaults()[0] == "net.client.too_many", "a flood is one fault");
        g_nWifiRole.store((int)Win32Posix::Wifi::Role::None);
#endif
    } else {
        tClient.ClosePeer();
        Check(tClient.WaitDisconnected(10000), "the flood is read in time");
        Check(tClient.DrainAllPackets().size() == (size_t)kFrames * kMessages + 1, "every message of the flood comes through");
    }
    tClient.Stop();
}

#if D2_WIFI_PLAY
void TestGateSocketAndShutdown() {
    ResetStandardTable();
    // TakeClientSocket returning -1 counts as failed connection.
    {
        D2Net::Game::Server::SetD2GSConnectionType(CONNECTIONTYPE_SERVER);
        g_nWifiRole.store((int)Win32Posix::Wifi::Role::Guest);
        g_nGateClientFd.store(-1);
        D2Net::SRC::Client::ConnectToServer(CONNECTIONTYPE_SERVER, (char*)"127.0.0.1");
        int nRes = 1;
        for (int i = 0; i < 50 && nRes == 1; ++i) {
            nRes = D2Net::Game::Server::CreateThreadClientSocketOrSingleplayer();
        }
        g_nWifiRole.store((int)Win32Posix::Wifi::Role::None);
        Check(nRes == 0, "TakeClientSocket(-1) fails connection");
        D2Net::SRC::Client::ShutdownConnection();
    }

    // ShutdownConnection returns at once when the gate's end is closed.
    {
        ClientHarness tClient;
        Check(tClient.Start(true, true), "shutdown-fast start");
        tClient.ClosePeer();
        auto t0 = std::chrono::steady_clock::now();
        D2Net::SRC::Client::ShutdownConnection();
        tClient.bStarted = false;
        auto nMs = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0).count();
        Check(nMs < 200, "ShutdownConnection returns at once with gate closed");
    }

    // And while the gate's end is still open and silent.
    {
        ClientHarness tClient;
        Check(tClient.Start(true, true), "shutdown-open start");
        std::this_thread::sleep_for(std::chrono::milliseconds(20));  // the thread waits in recv
        g_nWifiRole.store((int)Win32Posix::Wifi::Role::Guest);
        auto t0 = std::chrono::steady_clock::now();
        D2Net::SRC::Client::ShutdownConnection();
        g_nWifiRole.store((int)Win32Posix::Wifi::Role::None);
        tClient.bStarted = false;
        auto nMs = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0).count();
        Check(nMs < 1000, "ShutdownConnection returns at once with gate open");
        tClient.ClosePeer();
    }

    // Partial send: fill buffer until blocked, drain asynchronously, verify all bytes arrive intact.
    {
        ClientHarness tClient;
        Check(tClient.Start(true, true), "partial-send start");
        int nBuf = 4096;
        setsockopt(D2Net::SRC::Client::CLIENT_SocketToServer, kSolSocket, kSoSndBuf, (const char*)&nBuf, sizeof(nBuf));
        setsockopt((SOCKET)tClient.aFds[1], kSolSocket, kSoRcvBuf, (const char*)&nBuf, sizeof(nBuf));

        std::vector<uint8_t> aPayload(16384);
        for (size_t i = 0; i < aPayload.size(); ++i) {
            aPayload[i] = (uint8_t)((i * 37 + 11) & 0xFF);
        }
        std::vector<uint8_t> aReceived;
        std::thread tDrain([&]() {
            std::this_thread::sleep_for(std::chrono::milliseconds(150));
            uint8_t aTmp[4096];
            while (aReceived.size() < aPayload.size()) {
                int n = recv((SOCKET)tClient.aFds[1], (char*)aTmp, sizeof(aTmp), 0);
                if (n > 0) {
                    aReceived.insert(aReceived.end(), aTmp, aTmp + n);
                } else {
                    std::this_thread::sleep_for(std::chrono::milliseconds(5));
                }
            }
        });
        uint32_t nSent = D2Net::SRC::Client::SendPacketAfterChecks((uint32_t)aPayload.size(), 0, (char*)aPayload.data());
        tDrain.join();
        Check(nSent == aPayload.size(), "partial-send sent full payload");
        Check(aReceived == aPayload, "partial-send bytes match");
        Check(D2Net::SRC::Client::IsConnected() == 1, "partial-send stays connected");
        tClient.Stop();
    }

    // Leaving while the connecting thread still takes the socket: the gate's end is closed all the same.
    {
        int aFds[2];
        Check(socketpair(kLinuxAfUnix, kLinuxSockStream, 0, aFds) == 0, "leave-early pair");
        g_nWifiRole.store((int)Win32Posix::Wifi::Role::Guest);
        g_nGateClientFd.store(aFds[0]);
        g_nTakeDelayMs.store(100);
        D2Net::SRC::Client::ConnectToServer(CONNECTIONTYPE_SERVER, (char*)"127.0.0.1");
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
        D2Net::SRC::Client::ShutdownConnection();
        std::this_thread::sleep_for(std::chrono::milliseconds(200));
        g_nWifiRole.store((int)Win32Posix::Wifi::Role::None);
        g_nTakeDelayMs.store(0);
        u_long nOne = 1;
        ioctlsocket((SOCKET)aFds[1], kFionbio, &nOne);
        char nByte;
        Check(recv((SOCKET)aFds[1], &nByte, 1, 0) == 0, "leave-early ends the gate's connection");
        Check(recv((SOCKET)aFds[0], &nByte, 1, 0) == -1, "leave-early closes the gate's socket");
        closesocket((SOCKET)aFds[1]);
    }

    // Send on closed peer ends connection.
    {
        ClientHarness tClient;
        Check(tClient.Start(true, true), "send-closed start");
        tClient.ClosePeer();
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
        char aMsg[4] = {0x6D, 0, 0, 0};
        uint32_t nSent = D2Net::SRC::Client::SendPacketAfterChecks(sizeof(aMsg), 0, aMsg);
        Check(nSent == 0, "send on closed peer returns 0");
        Check(D2Net::SRC::Client::IsConnected() == 0, "send on closed peer disconnects");
        tClient.Stop();
    }
}

void TestSendTimeout10s() {
    ResetStandardTable();
    ClientHarness tClient;
    Check(tClient.Start(true, true), "send-timeout start");
    int nBuf = 4096;
    setsockopt(D2Net::SRC::Client::CLIENT_SocketToServer, kSolSocket, kSoSndBuf, (const char*)&nBuf, sizeof(nBuf));
    setsockopt((SOCKET)tClient.aFds[1], kSolSocket, kSoRcvBuf, (const char*)&nBuf, sizeof(nBuf));
    std::vector<uint8_t> aBig(262144, 0x42);
    auto t0 = std::chrono::steady_clock::now();
    uint32_t nSent = D2Net::SRC::Client::SendPacketAfterChecks((uint32_t)aBig.size(), 0, (char*)aBig.data());
    auto nMs = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0).count();
    Check(nSent == 0, "send-timeout returns 0 after 10s");
    Check(nMs >= 9500 && nMs <= 12000, "send-timeout took ~10s");
    Check(D2Net::SRC::Client::IsConnected() == 0, "send-timeout ends connection");
    Check(!GetFaults().empty(), "send-timeout records ClientFault");
    tClient.Stop();
}
#endif

int HexVal(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

int RunReplayFile(const char* szPath, int nOnlyConn = -1) {
    FILE* f = fopen(szPath, "r");
    if (!f) {
        fprintf(stderr, "cannot open %s\n", szPath);
        return 2;
    }
    struct ConnChunks {
        int nConn;
        std::vector<std::vector<uint8_t>> aChunks;
    };
    std::vector<ConnChunks> aConns;
    char szLine[65536];
    while (fgets(szLine, sizeof(szLine), f)) {
        if (!strstr(szLine, "\"way\": \"S\"") && !strstr(szLine, "\"way\":\"S\"")) {
            continue;
        }
        const char* pConn = strstr(szLine, "\"conn\":");
        const char* pHex = strstr(szLine, "\"hex\":");
        if (!pConn || !pHex) {
            continue;
        }
        int nConn = atoi(pConn + 7);
        const char* pQ1 = strchr(pHex + 6, '"');
        if (!pQ1) continue;
        const char* pQ2 = strchr(pQ1 + 1, '"');
        if (!pQ2) continue;
        std::vector<uint8_t> aBytes;
        for (const char* p = pQ1 + 1; p + 1 < pQ2; p += 2) {
            int hi = HexVal(p[0]);
            int lo = HexVal(p[1]);
            if (hi >= 0 && lo >= 0) {
                aBytes.push_back((uint8_t)((hi << 4) | lo));
            }
        }
        ConnChunks* pEntry = nullptr;
        for (auto& c : aConns) {
            if (c.nConn == nConn) {
                pEntry = &c;
                break;
            }
        }
        if (!pEntry) {
            aConns.push_back({nConn, {}});
            pEntry = &aConns.back();
        }
        pEntry->aChunks.push_back(std::move(aBytes));
    }
    fclose(f);

    for (const auto& tConn : aConns) {
        if (nOnlyConn >= 0 && tConn.nConn != nOnlyConn) {
            continue;
        }
        ResetStandardTable();
        ClientHarness tClient;
        if (!tClient.Start()) {
            fprintf(stderr, "replay start failed\n");
            return 2;
        }
        std::vector<std::vector<uint8_t>> aAll;
        auto DrainInto = [&]() {
            char aBuf[0x204];
            for (;;) {
                uint32_t n = D2Net::SRC::Client::ExtractPacketSizeFrom0xAE(aBuf, sizeof(aBuf));
                if (n == (uint32_t)-1) break;
                aAll.emplace_back((uint8_t*)aBuf, (uint8_t*)aBuf + n);
            }
            for (;;) {
                uint32_t n = D2Net::SRC::Client::ExtractPacketSizeTo0xAE(aBuf, sizeof(aBuf));
                if (n == (uint32_t)-1) break;
                aAll.emplace_back((uint8_t*)aBuf, (uint8_t*)aBuf + n);
            }
        };
        for (size_t i = 0; i < tConn.aChunks.size(); ++i) {
            if (!tConn.aChunks[i].empty()) {
                tClient.SendAll(tConn.aChunks[i].data(), tConn.aChunks[i].size());
            }
            // Wait for initial 0xAF01 greeting to switch mode before sending compressed chunks (matches live TCP pacing).
            if (i == 0 && tConn.aChunks[0].size() == 2 && tConn.aChunks[0][0] == 0xAF && tConn.aChunks[0][1] == 0x01) {
                for (int w = 0; w < 200 && aAll.empty(); ++w) {
                    DrainInto();
                    if (aAll.empty()) {
                        std::this_thread::sleep_for(std::chrono::milliseconds(1));
                    }
                }
            }
        }
        tClient.ClosePeer();
        tClient.WaitDisconnected(3000);
        DrainInto();
        tClient.Stop();

        printf("CONN %d PACKETS %zu\n", tConn.nConn, aAll.size());
        for (auto aPkt : aAll) {
            // Normalize the local GetTickCount() stamped at offset 0x0d of 0x8F packets.
            if (aPkt.size() >= 0x11 && aPkt[0] == 0x8F) {
                aPkt[0x0d] = aPkt[0x0e] = aPkt[0x0f] = aPkt[0x10] = 0;
            }
            for (uint8_t b : aPkt) {
                printf("%02x", b);
            }
            putchar('\n');
        }
    }
    return 0;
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
void UnrecoverableInternalErrorHalt(char*, void*, int32_t nLine) {
    ++g_nHaltCount;
    fprintf(stderr, "HALT line 0x%x\n", nLine);
    exit(99);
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
Role Now() { return (Role)g_nWifiRole.load(); }
int TakeClientSocket() {
    std::this_thread::sleep_for(std::chrono::milliseconds(g_nTakeDelayMs.load()));
    return g_nGateClientFd.exchange(-1);
}
void ClientFault(const char* szRule) {
    std::lock_guard<std::mutex> tLock(g_tFaultMutex);
    g_aFaults.emplace_back(szRule ? szRule : "");
}
}  // namespace Win32Posix::Wifi
#endif

int main(int argc, char** argv) {
    memcpy(g_aStandardCodeLengths, Fog::Source::SSComp::gabHuffmanCodeLengths, 256);

    if (argc >= 3 && strcmp(argv[1], "--replay") == 0) {
        int nOnlyConn = argc >= 4 ? atoi(argv[3]) : -1;
        return RunReplayFile(argv[2], nOnlyConn);
    }

    const char* szCase = (argc >= 3 && strcmp(argv[1], "--case") == 0) ? argv[2] : nullptr;
    auto Want = [szCase](const char* szName) { return !szCase || strcmp(szCase, szName) == 0; };

    if (Want("tables_valid")) TestTablesValid();
    if (Want("tables_invalid")) TestTablesInvalid();
    if (Want("decompress_no_table")) TestDecompressNoTable();
    if (Want("decompress_bounds")) TestDecompressBounds();
    if (Want("refused_table_client")) TestRefusedTableClosesClient();
    if (Want("af81_twice")) TestAf81Twice();
    if (Want("packet_len_zero")) TestPacketLenZero();
    if (Want("packet_len_oversize")) TestPacketLenOversize();
    if (Want("comp_recv_bound")) TestCompressedRecvBound();
    if (Want("uncomp_recv_bound")) TestUncompressedRecvBound();
    if (Want("frame_sizes")) TestFrameSizes();
    if (Want("decomp_overflow_client")) TestDecompressOverflowClosesClient();
    if (Want("stream_cuts")) TestStreamCutAtEveryPlace();
    if (Want("limits_and_faults")) TestLimitsAndFaults();
    if (Want("time_stamp")) TestTimeStamp();
    if (Want("flood")) TestFlood(false);
#if D2_WIFI_PLAY
    if (Want("flood_wifi")) TestFlood(true);
    if (Want("gate_socket")) TestGateSocketAndShutdown();
    if (Want("send_timeout") && (szCase != nullptr || getenv("D2_P2_SKIP_SLOW") == nullptr)) TestSendTimeout10s();
#endif

    printf("net receive: %d checks, %d failures\n", g_nChecks, g_nFailures);
    return g_nFailures ? 1 : 0;
}

#endif
