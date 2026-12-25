// Wi-Fi play: finding games and being found over UDP (WifiFind.h, Finder in WifiPlay.h).
#if 0  // the build looks for this include and then leaves d2_platform.h out (_reads_host in cmake/linux-modern.cmake)
#include "Source/StormMac/Win32Posix/Win32PosixHost.h"
#endif
#if D2_WIFI_PLAY

#include "Source/StormMac/Win32Posix/WifiDevice.h"
#include "Source/StormMac/Win32Posix/WifiFind.h"
#include "Source/StormMac/Win32Posix/WifiLimits.h"
#include "Source/StormMac/Win32Posix/WifiPlay.h"

#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <net/if.h>
#include <netinet/in.h>
#include <poll.h>
#include <sys/socket.h>
#if !defined(__ANDROID__)
#include <sys/random.h>
#else
#include <stdlib.h>
#endif
#include <unistd.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <functional>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace Win32Posix::Wifi {

namespace {

using Clock = std::chrono::steady_clock;
using TimePoint = Clock::time_point;

// Frozen for ever after release, whatever the protocol number: phones with an older app must still see a newer host, and be answered by it.
// All numbers have their highest byte first.
// Question, exactly 512 bytes: 0 "D2PQ", 4 protocol (4), 8 random number (8), from 16 on zeros. A host ignores what is there, and any protocol
// but 0 is answered, in the host's own protocol.
// Answer, at most 512 bytes: 0 "D2PA", 4 protocol (4), 8 the question's number (8), 16 rules (4), 20 session (8), 28 TCP port (2),
// 30 difficulty, 31 players, 32 most players, 33 PIN digits, 34 flags (1 expansion, 2 hardcore), 35 data checksum (32); then four texts, each
// one byte for the length and UTF-8: host, game, app version, mod checksum. Host and game are never empty.
// Later protocols may put other values into bytes 16 to 19 and 30 to 66, and more behind the four texts; an answer with anything new needs a
// new kProtocol, as this reader refuses it under its own.
constexpr uint8_t kQuestionMagic[4] = {'D', '2', 'P', 'Q'};
constexpr uint8_t kAnswerMagic[4] = {'D', '2', 'P', 'A'};
constexpr size_t kAnswerHeaderBytes = 67;
constexpr size_t kMaxRecentNonces = 64;
constexpr int kMostReadAtOnce = 64;  // packets, before the thread looks at its other work again
constexpr size_t kPatchShaHexLen = sizeof(Print) * 2;
constexpr uint8_t kFlagExpansion = 0x01;
constexpr uint8_t kFlagHardcore = 0x02;

#if D2_WIFI_FIND_TEST
std::mutex g_tClockMutex;
std::function<TimePoint()> g_fnTestClock;
std::mutex g_tWakeRegMutex;
std::vector<int> g_aWakeFds;

void RegisterWakeFd(int nFd) {
    if (nFd < 0) {
        return;
    }
    std::lock_guard<std::mutex> tLock(g_tWakeRegMutex);
    g_aWakeFds.push_back(nFd);
}

void UnregisterWakeFd(int nFd) {
    std::lock_guard<std::mutex> tLock(g_tWakeRegMutex);
    g_aWakeFds.erase(std::remove(g_aWakeFds.begin(), g_aWakeFds.end(), nFd), g_aWakeFds.end());
}
#endif

TimePoint ClockNow() {
#if D2_WIFI_FIND_TEST
    std::function<TimePoint()> fn;
    {
        std::lock_guard<std::mutex> tLock(g_tClockMutex);
        fn = g_fnTestClock;
    }
    if (fn) {
        return fn();
    }
#endif
    return Clock::now();
}

void WriteU16(uint8_t* p, uint16_t n) {
    p[0] = uint8_t(n >> 8);
    p[1] = uint8_t(n);
}

void WriteU32(uint8_t* p, uint32_t n) {
    p[0] = uint8_t(n >> 24);
    p[1] = uint8_t(n >> 16);
    p[2] = uint8_t(n >> 8);
    p[3] = uint8_t(n);
}

void WriteU64(uint8_t* p, uint64_t n) {
    for (int i = 0; i < 8; ++i) {
        p[i] = uint8_t(n >> (56 - i * 8));
    }
}

uint16_t ReadU16(const uint8_t* p) {
    return uint16_t((uint16_t(p[0]) << 8) | uint16_t(p[1]));
}

uint32_t ReadU32(const uint8_t* p) {
    return (uint32_t(p[0]) << 24) | (uint32_t(p[1]) << 16) | (uint32_t(p[2]) << 8) | uint32_t(p[3]);
}

uint64_t ReadU64(const uint8_t* p) {
    uint64_t n = 0;
    for (int i = 0; i < 8; ++i) {
        n = (n << 8) | uint64_t(p[i]);
    }
    return n;
}

uint64_t RandomNonce() {
    uint64_t n = 0;
#if defined(__ANDROID__)
    arc4random_buf(&n, sizeof n);
#else
    size_t nHave = 0;
    uint8_t aBuf[sizeof n];
    while (nHave < sizeof aBuf) {
        const ssize_t nGot = getrandom(aBuf + nHave, sizeof aBuf - nHave, 0);
        if (nGot > 0) {
            nHave += size_t(nGot);
        } else if (nGot < 0 && errno == EINTR) {
            continue;
        } else {
            break;
        }
    }
    if (nHave == sizeof aBuf) {
        std::memcpy(&n, aBuf, sizeof n);
    }
#endif
    if (n == 0) {
        static std::atomic<uint64_t> s_nFallback{1};
        uint64_t x = uint64_t(Clock::now().time_since_epoch().count()) ^ s_nFallback.fetch_add(0x9E3779B97F4A7C15ull);
        x = (x ^ (x >> 30)) * 0xBF58476D1CE4E5B9ull;
        x = (x ^ (x >> 27)) * 0x94D049BB133111EBull;
        n = x ^ (x >> 31);
        if (n == 0) {
            n = 1;
        }
    }
    return n;
}

bool MakeWakePipe(int aPipe[2]) {
    if (pipe2(aPipe, O_NONBLOCK | O_CLOEXEC) != 0) {
        aPipe[0] = aPipe[1] = -1;
        return false;
    }
    return true;
}

void SignalWake(int nWriteFd) {
    if (nWriteFd < 0) {
        return;
    }
    const uint8_t nByte = 1;
    while (write(nWriteFd, &nByte, 1) < 0 && errno == EINTR) {
    }
}

void DrainWake(int nReadFd) {
    if (nReadFd < 0) {
        return;
    }
    uint8_t aBuf[64];
    for (;;) {
        const ssize_t nGot = read(nReadFd, aBuf, sizeof aBuf);
        if (nGot > 0) {
            continue;
        }
        if (nGot < 0 && errno == EINTR) {
            continue;
        }
        break;
    }
}

bool IsValidMask(uint32_t nMask) {
    if (nMask == 0) {
        return false;
    }
    const uint32_t nInv = ~nMask;
    return ((nInv + 1u) & nInv) == 0;
}

bool SameSubnetImpl(uint32_t nAddrA, uint32_t nAddrB, uint32_t nMask) {
    if (!IsValidMask(nMask) || nAddrA == 0 || nAddrB == 0 || nAddrA == 0xFFFFFFFFu || nAddrB == 0xFFFFFFFFu) {
        return false;
    }
    if ((nAddrA >> 28) == 0xEu || (nAddrB >> 28) == 0xEu) {
        return false;
    }
    const uint32_t nNet = nAddrB & nMask;
    if ((nAddrA & nMask) != nNet) {
        return false;
    }
    if (nMask <= 0xFFFFFFFCu) {
        const uint32_t nBcast = nNet | ~nMask;
        if (nAddrA == nNet || nAddrA == nBcast) {
            return false;
        }
    }
    return true;
}

bool IsPrivateIpv4Impl(uint32_t nIp) {
    return (nIp >> 24) == 10u || (nIp >> 20) == 0xAC1u || (nIp >> 16) == 0xC0A8u || (nIp >> 16) == 0xA9FEu ||
           (nIp >> 22) == 0x191u;
}

bool ParseIpv4Strict(const std::string& s, uint32_t* pnIp) {
    in_addr tAddr{};
    char szAgain[INET_ADDRSTRLEN];
    // Written back and compared: Android's inet_pton takes leading zeros, as in 010.0.0.1, and Linux's doesn't.
    if (inet_pton(AF_INET, s.c_str(), &tAddr) != 1 || !inet_ntop(AF_INET, &tAddr, szAgain, sizeof szAgain) || s != szAgain) {
        return false;
    }
    *pnIp = ntohl(tAddr.s_addr);
    return true;
}

bool ParseAskAddressImpl(const std::string& sAddress, uint32_t* pnIp, uint16_t* pnPort) {
    size_t nBegin = 0;
    size_t nEnd = sAddress.size();
    while (nBegin < nEnd && (sAddress[nBegin] == ' ' || sAddress[nBegin] == '\t' || sAddress[nBegin] == '\r' || sAddress[nBegin] == '\n')) {
        ++nBegin;
    }
    while (nEnd > nBegin && (sAddress[nEnd - 1] == ' ' || sAddress[nEnd - 1] == '\t' || sAddress[nEnd - 1] == '\r' || sAddress[nEnd - 1] == '\n')) {
        --nEnd;
    }
    const std::string sTrim = sAddress.substr(nBegin, nEnd - nBegin);
    if (sTrim.empty()) {
        return false;
    }
    const size_t nColon = sTrim.find(':');
    std::string sHostPart = sTrim;
    uint16_t nPort = 0;
    if (nColon != std::string::npos) {
        if (sTrim.find(':', nColon + 1) != std::string::npos) {
            return false;
        }
        sHostPart = sTrim.substr(0, nColon);
        const std::string sPortPart = sTrim.substr(nColon + 1);
        if (sPortPart.empty() || sPortPart.size() > 5 || (sPortPart.size() > 1 && sPortPart[0] == '0')) {
            return false;
        }
        uint32_t nPortVal = 0;
        for (char c : sPortPart) {
            if (c < '0' || c > '9') {
                return false;
            }
            nPortVal = nPortVal * 10u + uint32_t(c - '0');
        }
        if (nPortVal == 0 || nPortVal > 65535u) {
            return false;
        }
        nPort = uint16_t(nPortVal);
    }
    uint32_t nIp = 0;
    if (!ParseIpv4Strict(sHostPart, &nIp) || !IsPrivateIpv4Impl(nIp)) {
        return false;
    }
    *pnIp = nIp;
    *pnPort = nPort;
    return true;
}

bool IsForbiddenCodepoint(uint32_t cp) {
    if (cp < 0x20u || cp == 0x7Fu || (cp >= 0x80u && cp <= 0x9Fu) || cp == 0xFFu || cp == 0xFFFDu || cp == 0xFEFFu) {
        return true;
    }
    if ((cp >= 0x200Bu && cp <= 0x200Fu) || (cp >= 0x202Au && cp <= 0x202Eu) || (cp >= 0x2066u && cp <= 0x2069u)) {
        return true;
    }
    if ((cp >= 0xFDD0u && cp <= 0xFDEFu) || (cp & 0xFFFFu) >= 0xFFFEu) {
        return true;
    }
    return false;
}

void SkipColorTail(const uint8_t* pData, size_t nSize, size_t* pnPos) {
    size_t& i = *pnPos;
    if (i < nSize && pData[i] != 0xFFu) {
        if (pData[i] == 'c' || pData[i] == 'C') {
            ++i;
            if (i < nSize && pData[i] != 0xFFu) {
                ++i;
            }
        } else {
            ++i;
        }
    }
}

std::string CleanNameImpl(const uint8_t* pData, size_t nSize, size_t nMaxChars) {
    std::string sOut;
    size_t nChars = 0;
    for (size_t i = 0; i < nSize && nChars < nMaxChars;) {
        const uint8_t b = pData[i];
        if (b == 0xFFu) {
            ++i;
            SkipColorTail(pData, nSize, &i);
            continue;
        }
        uint32_t cp = 0;
        size_t len = 0;
        if (b < 0x80u) {
            cp = b;
            len = 1;
        } else if ((b & 0xE0u) == 0xC0u) {
            if (i + 1 >= nSize || (pData[i + 1] & 0xC0u) != 0x80u) {
                ++i;
                continue;
            }
            cp = (uint32_t(b & 0x1Fu) << 6) | uint32_t(pData[i + 1] & 0x3Fu);
            if (cp < 0x80u) {
                ++i;
                continue;
            }
            len = 2;
        } else if ((b & 0xF0u) == 0xE0u) {
            if (i + 2 >= nSize || (pData[i + 1] & 0xC0u) != 0x80u || (pData[i + 2] & 0xC0u) != 0x80u) {
                ++i;
                continue;
            }
            cp = (uint32_t(b & 0x0Fu) << 12) | (uint32_t(pData[i + 1] & 0x3Fu) << 6) | uint32_t(pData[i + 2] & 0x3Fu);
            if (cp < 0x800u || (cp >= 0xD800u && cp <= 0xDFFFu)) {
                ++i;
                continue;
            }
            len = 3;
        } else if ((b & 0xF8u) == 0xF0u) {
            if (i + 3 >= nSize || (pData[i + 1] & 0xC0u) != 0x80u || (pData[i + 2] & 0xC0u) != 0x80u ||
                (pData[i + 3] & 0xC0u) != 0x80u) {
                ++i;
                continue;
            }
            cp = (uint32_t(b & 0x07u) << 18) | (uint32_t(pData[i + 1] & 0x3Fu) << 12) | (uint32_t(pData[i + 2] & 0x3Fu) << 6) |
                 uint32_t(pData[i + 3] & 0x3Fu);
            if (cp < 0x10000u || cp > 0x10FFFFu) {
                ++i;
                continue;
            }
            len = 4;
        } else {
            ++i;
            continue;
        }
        // D2WinFont also treats U+00FF as a colour escape after UTF-16 conversion.
        if (cp == 0x00FFu) {
            i += len;
            SkipColorTail(pData, nSize, &i);
            continue;
        }
        if (IsForbiddenCodepoint(cp)) {
            i += len;
            continue;
        }
        if (cp == ' ' && sOut.empty()) {
            i += len;
            continue;
        }
        sOut.append(reinterpret_cast<const char*>(pData + i), len);
        ++nChars;
        i += len;
    }
    while (!sOut.empty() && sOut.back() == ' ') {
        sOut.pop_back();
    }
    return sOut;
}

bool IsValidPatchSha(const std::string& s) {
    if (s.empty()) {
        return true;
    }
    if (s.size() != kPatchShaHexLen) {
        return false;
    }
    for (char c : s) {
        if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'))) {
            return false;
        }
    }
    return true;
}

bool IsValidPinDigits(uint8_t nDigits) {
    return nDigits == 0 || nDigits == uint8_t(kPinDigits) || nDigits == uint8_t(kLongPinDigits);
}

void EncodeQuestionImpl(uint32_t nProtocol, uint64_t nNonce, uint8_t pOut[kSearchBytes]) {
    std::memset(pOut, 0, kSearchBytes);
    std::memcpy(pOut, kQuestionMagic, 4);
    WriteU32(pOut + 4, nProtocol);
    WriteU64(pOut + 8, nNonce);
}

bool DecodeQuestionImpl(const uint8_t* pData, size_t nSize, uint32_t* pnProtocol, uint64_t* pnNonce) {
    if (!pData || nSize != kSearchBytes || std::memcmp(pData, kQuestionMagic, 4) != 0) {
        return false;
    }
    const uint32_t nProtocol = ReadU32(pData + 4);
    const uint64_t nNonce = ReadU64(pData + 8);
    if (nProtocol == 0 || nNonce == 0) {
        return false;
    }
    *pnProtocol = nProtocol;
    *pnNonce = nNonce;
    return true;
}

bool EncodeAnswerImpl(uint64_t nNonce, const Game& tGame, uint8_t* pOut, size_t nCap, size_t* pnOut) {
    if (!pOut || !pnOut || nCap < kAnswerHeaderBytes || nNonce == 0) {
        return false;
    }
    const uint32_t nProtocol = tGame.nProtocol != 0 ? tGame.nProtocol : kProtocol;
    const uint32_t nRules = tGame.nRules != 0 ? tGame.nRules : kRules;
    if (tGame.nSession == 0 || tGame.nPort == 0 || tGame.nDifficulty > 2 || tGame.nMaxPlayers == 0 ||
        tGame.nMaxPlayers > uint8_t(kMostPlayers) || tGame.nPlayers > tGame.nMaxPlayers || !IsValidPinDigits(tGame.nPinDigits)) {
        return false;
    }
    const std::string sHost = CleanNameImpl(reinterpret_cast<const uint8_t*>(tGame.sHost.data()), tGame.sHost.size(), kMostCharacterName);
    const std::string sGame = CleanNameImpl(reinterpret_cast<const uint8_t*>(tGame.sGame.data()), tGame.sGame.size(), kMostGameName);
    const std::string sApp = CleanNameImpl(reinterpret_cast<const uint8_t*>(tGame.sAppVersion.data()), tGame.sAppVersion.size(), kMostAppVersion);
    if (sHost.empty() || sGame.empty() || !IsValidPatchSha(tGame.sPatchSha)) {
        return false;
    }
    static_assert(4 * kMostCharacterName <= 255 && 4 * kMostGameName <= 255 && 4 * kMostAppVersion <= 255 && kPatchShaHexLen <= 255);
    static_assert(kAnswerHeaderBytes + 4 + 4 * kMostCharacterName + 4 * kMostGameName + 4 * kMostAppVersion + kPatchShaHexLen <= kSearchBytes);
    const size_t nNeed = kAnswerHeaderBytes + 4 + sHost.size() + sGame.size() + sApp.size() + tGame.sPatchSha.size();
    if (nNeed > nCap) {
        return false;
    }

    std::memcpy(pOut, kAnswerMagic, 4);
    WriteU32(pOut + 4, nProtocol);
    WriteU64(pOut + 8, nNonce);
    WriteU32(pOut + 16, nRules);
    WriteU64(pOut + 20, tGame.nSession);
    WriteU16(pOut + 28, tGame.nPort);
    pOut[30] = tGame.nDifficulty;
    pOut[31] = tGame.nPlayers;
    pOut[32] = tGame.nMaxPlayers;
    pOut[33] = tGame.nPinDigits;
    pOut[34] = uint8_t((tGame.bExpansion ? kFlagExpansion : 0u) | (tGame.bHardcore ? kFlagHardcore : 0u));
    std::memcpy(pOut + 35, tGame.tData.data(), tGame.tData.size());

    size_t nPos = kAnswerHeaderBytes;
    auto PutStr = [&](const std::string& s) {
        pOut[nPos++] = uint8_t(s.size());
        if (!s.empty()) {
            std::memcpy(pOut + nPos, s.data(), s.size());
            nPos += s.size();
        }
    };
    PutStr(sHost);
    PutStr(sGame);
    PutStr(sApp);
    PutStr(tGame.sPatchSha);
    *pnOut = nPos;
    return true;
}

bool DecodeAnswerImpl(const uint8_t* pData, size_t nSize, uint64_t* pnNonce, Game* ptGame) {
    if (!pData || !pnNonce || !ptGame || nSize < kAnswerHeaderBytes + 4 || nSize > kSearchBytes ||
        std::memcmp(pData, kAnswerMagic, 4) != 0) {
        return false;
    }
    const uint32_t nProtocol = ReadU32(pData + 4);
    const uint64_t nNonce = ReadU64(pData + 8);
    const uint32_t nRules = ReadU32(pData + 16);
    const uint64_t nSession = ReadU64(pData + 20);
    const uint16_t nPort = ReadU16(pData + 28);
    uint8_t nDifficulty = pData[30];
    uint8_t nPlayers = pData[31];
    uint8_t nMaxPlayers = pData[32];
    uint8_t nPinDigits = pData[33];
    const uint8_t nFlags = pData[34];

    if (nProtocol == 0 || nNonce == 0 || nSession == 0 || nPort == 0) {
        return false;
    }
    if (nProtocol == kProtocol) {
        if (nRules == 0 || (nFlags & ~(kFlagExpansion | kFlagHardcore)) != 0 || nDifficulty > 2 || nMaxPlayers == 0 ||
            nMaxPlayers > uint8_t(kMostPlayers) || nPlayers > nMaxPlayers || !IsValidPinDigits(nPinDigits)) {
            return false;
        }
    } else {
        if (nDifficulty > 2) {
            nDifficulty = 2;
        }
        if (nMaxPlayers == 0) {
            nMaxPlayers = 1;
        } else if (nMaxPlayers > uint8_t(kMostPlayers)) {
            nMaxPlayers = uint8_t(kMostPlayers);
        }
        if (nPlayers > nMaxPlayers) {
            nPlayers = nMaxPlayers;
        }
        if (!IsValidPinDigits(nPinDigits)) {
            nPinDigits = uint8_t(kPinDigits);
        }
    }

    size_t nPos = kAnswerHeaderBytes;
    auto TakeField = [&](const uint8_t** ppBytes, size_t* pnLen) -> bool {
        if (nPos >= nSize) {
            return false;
        }
        const size_t nLen = pData[nPos++];
        if (nLen > nSize - nPos) {
            return false;
        }
        *ppBytes = pData + nPos;
        *pnLen = nLen;
        nPos += nLen;
        return true;
    };

    const uint8_t *pHost = nullptr, *pGame = nullptr, *pApp = nullptr, *pSha = nullptr;
    size_t nHostLen = 0, nGameLen = 0, nAppLen = 0, nShaLen = 0;
    if (!TakeField(&pHost, &nHostLen) || !TakeField(&pGame, &nGameLen) || !TakeField(&pApp, &nAppLen) ||
        !TakeField(&pSha, &nShaLen)) {
        return false;
    }
    if (nProtocol == kProtocol && nPos != nSize) {
        return false;
    }
    std::string sSha(reinterpret_cast<const char*>(pSha), nShaLen);
    if (!IsValidPatchSha(sSha)) {
        if (nProtocol == kProtocol) {
            return false;
        }
        sSha.clear();
    }
    const std::string sHost = CleanNameImpl(pHost, nHostLen, kMostCharacterName);
    const std::string sGame = CleanNameImpl(pGame, nGameLen, kMostGameName);
    if (sHost.empty() || sGame.empty()) {
        return false;
    }
    const std::string sApp = CleanNameImpl(pApp, nAppLen, kMostAppVersion);

    Game tOut;
    tOut.nSession = nSession;
    tOut.nPort = nPort;
    tOut.sHost = sHost;
    tOut.sGame = sGame;
    tOut.sPatchSha = sSha;
    tOut.sAppVersion = sApp;
    tOut.nProtocol = nProtocol;
    tOut.nRules = nRules;
    std::memcpy(tOut.tData.data(), pData + 35, tOut.tData.size());
    tOut.nDifficulty = nDifficulty;
    tOut.nPlayers = nPlayers;
    tOut.nMaxPlayers = nMaxPlayers;
    tOut.nPinDigits = nPinDigits;
    tOut.bExpansion = (nFlags & kFlagExpansion) != 0;
    tOut.bHardcore = (nFlags & kFlagHardcore) != 0;

    *pnNonce = nNonce;
    *ptGame = std::move(tOut);
    return true;
}

uint32_t DefaultGatewayFor(const std::string& sIface) {
    if (sIface.empty()) {
        return 0;
    }
    std::ifstream tFile("/proc/net/route");
    if (!tFile) {
        return 0;
    }
    std::string sLine;
    std::getline(tFile, sLine);  // header
    while (std::getline(tFile, sLine)) {
        char szDev[64]{};
        unsigned int nDest = 0, nGw = 0, nFlags = 0, nRef = 0, nUse = 0, nMetric = 0, nMask = 0;
        if (std::sscanf(sLine.c_str(), "%63s %x %x %x %u %u %u %x", szDev, &nDest, &nGw, &nFlags, &nRef, &nUse, &nMetric, &nMask) == 8) {
            if (sIface == szDev && nDest == 0 && nMask == 0 && (nFlags & 0x3u) == 0x3u && nGw != 0) {
                return ntohl(nGw);
            }
        }
    }
    return 0;
}

bool SameIface(const Interface& a, const Interface& b) {
    return a.sName == b.sName && a.nAddress == b.nAddress && a.nMask == b.nMask && a.bHotspot == b.bHotspot &&
           a.nNetwork == b.nNetwork && a.nGateway == b.nGateway;
}

int PollTimeoutMs(TimePoint tNow, TimePoint tNext) {
    if (tNext <= tNow) {
        return 0;
    }
    const auto nMs = std::chrono::duration_cast<std::chrono::milliseconds>(tNext - tNow).count();
    if (nMs <= 0) {
        return 1;
    }
    return nMs > 5000 ? 5000 : int(nMs);
}

}  // namespace

// ---- Finder ----

struct Finder::Impl {
    struct Entry {
        Game tGame;
        TimePoint tLastSeen{};
    };
    struct AskState {
        uint64_t nId = 0;
        bool bActive = false;
        bool bDone = false;
        uint32_t nTargetIp = 0;
        uint16_t nTargetPort = 0;  // as typed; 0: none was
        Verdict eVerdict = Verdict::Silent;
        Game tGame;
    };
    struct OpenIface {
        Interface tIface;
        int nSocket = -1;
    };
    struct NonceEntry {
        uint64_t nNonce = 0;
        TimePoint tSent{};
    };

    std::mutex m_tLifecycleMutex;
    std::mutex m_tDataMutex;
    std::atomic<State> m_eState{Off};
    std::atomic<bool> m_bStop{false};
    std::atomic<bool> m_bPaused{false};
    int m_aWake[2]{-1, -1};
    std::thread m_tWorker;

    std::vector<Entry> m_aGames;
    uint64_t m_nAskSeq = 0;
    AskState m_tAsk;

    Impl() {
        MakeWakePipe(m_aWake);
#if D2_WIFI_FIND_TEST
        RegisterWakeFd(m_aWake[1]);
#endif
    }

    ~Impl() {
        Stop();
#if D2_WIFI_FIND_TEST
        UnregisterWakeFd(m_aWake[1]);
#endif
        if (m_aWake[0] >= 0) {
            close(m_aWake[0]);
        }
        if (m_aWake[1] >= 0) {
            close(m_aWake[1]);
        }
    }

    State Start() {
        std::lock_guard<std::mutex> tLife(m_tLifecycleMutex);
        if (m_tWorker.joinable()) {
            return m_eState.load(std::memory_order_acquire);
        }
        if (m_aWake[0] < 0 || m_aWake[1] < 0) {
            return Off;
        }
        DrainWake(m_aWake[0]);
        m_bStop.store(false, std::memory_order_release);
        m_bPaused.store(false, std::memory_order_release);
        {
            std::lock_guard<std::mutex> tData(m_tDataMutex);
            m_aGames.clear();
            m_tAsk = AskState{};
        }
        m_eState.store(Looking, std::memory_order_release);
        m_tWorker = std::thread([this] { Run(); });
        return Looking;
    }

    void Stop() {
        std::lock_guard<std::mutex> tLife(m_tLifecycleMutex);
        m_bStop.store(true, std::memory_order_release);
        m_bPaused.store(false, std::memory_order_release);
        SignalWake(m_aWake[1]);
        if (m_tWorker.joinable()) {
            m_tWorker.join();
        }
        m_eState.store(Off, std::memory_order_release);
        std::lock_guard<std::mutex> tData(m_tDataMutex);
        m_aGames.clear();
        m_tAsk = AskState{};
    }

    void Pause() {
        if (m_eState.load(std::memory_order_acquire) == Off) {
            return;
        }
        m_bPaused.store(true, std::memory_order_release);
        SignalWake(m_aWake[1]);
    }

    void Resume() {
        if (m_eState.load(std::memory_order_acquire) == Off) {
            return;
        }
        m_bPaused.store(false, std::memory_order_release);
        SignalWake(m_aWake[1]);
    }

    std::vector<Game> List() {
        if (m_eState.load(std::memory_order_acquire) != Looking) {
            return {};
        }
        const TimePoint tNow = ClockNow();
        std::vector<Game> aOut;
        std::lock_guard<std::mutex> tData(m_tDataMutex);
        aOut.reserve(m_aGames.size());
        for (const Entry& tEntry : m_aGames) {
            if (tNow - tEntry.tLastSeen < kGameGoneAfter) {
                aOut.push_back(tEntry.tGame);
            }
        }
        return aOut;
    }

    void Ask(const std::string& sAddress) {
        uint32_t nIp = 0;
        uint16_t nPort = 0;
        const bool bValid = ParseAskAddressImpl(sAddress, &nIp, &nPort);
        bool bWake = false;
        {
            std::lock_guard<std::mutex> tData(m_tDataMutex);
            const uint64_t nId = ++m_nAskSeq;
            if (!bValid) {
                m_tAsk = {nId, false, true, 0, 0, Verdict::NotLocal, Game{}};
            } else if (m_eState.load(std::memory_order_acquire) == Off) {
                m_tAsk = {nId, false, true, 0, 0, Verdict::NoWifi, Game{}};
            } else {
                m_tAsk = {nId, true, false, nIp, nPort, Verdict::Silent, Game{}};
                bWake = true;
            }
        }
        if (bWake) {
            SignalWake(m_aWake[1]);
        }
    }

    bool Asked(Verdict* peVerdict, Game* ptGame) {
        std::lock_guard<std::mutex> tData(m_tDataMutex);
        if (!m_tAsk.bDone) {
            return false;
        }
        if (peVerdict) {
            *peVerdict = m_tAsk.eVerdict;
        }
        if (ptGame) {
            *ptGame = m_tAsk.eVerdict == Verdict::Welcome ? m_tAsk.tGame : Game{};
        }
        return true;
    }

private:
    static void CloseAll(std::vector<OpenIface>* paSockets) {
        for (OpenIface& t : *paSockets) {
            if (t.nSocket >= 0) {
                close(t.nSocket);
                t.nSocket = -1;
            }
        }
        paSockets->clear();
    }

    static bool RefreshInterfaces(std::vector<OpenIface>* paSockets) {
        const std::vector<Interface> aWanted = Device::Interfaces();
        std::vector<OpenIface> aNext;
        aNext.reserve(aWanted.size());
        for (const Interface& tIf : aWanted) {
            if (tIf.nAddress == 0 || !IsValidMask(tIf.nMask)) {
                continue;
            }
            auto it = std::find_if(paSockets->begin(), paSockets->end(),
                                   [&](const OpenIface& tOld) { return tOld.nSocket >= 0 && SameIface(tOld.tIface, tIf); });
            if (it != paSockets->end()) {
                aNext.push_back(*it);
                it->nSocket = -1;
                continue;
            }
            const int nFd = socket(AF_INET, SOCK_DGRAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
            if (nFd < 0) {
                continue;
            }
            int nOne = 1;
            setsockopt(nFd, SOL_SOCKET, SO_BROADCAST, &nOne, sizeof nOne);
            if (!Device::Bind(nFd, tIf)) {
                close(nFd);
                continue;
            }
            aNext.push_back({tIf, nFd});
        }
        CloseAll(paSockets);
        *paSockets = std::move(aNext);
        return !paSockets->empty();
    }

    static bool SendToIp(int nSocket, uint32_t nDstIp, uint16_t nDstPort, const uint8_t aPacket[kSearchBytes], bool* pbLinkError) {
        sockaddr_in tDst{};
        tDst.sin_family = AF_INET;
        tDst.sin_addr.s_addr = htonl(nDstIp);
        tDst.sin_port = htons(nDstPort);
        const ssize_t nSent = sendto(nSocket, aPacket, kSearchBytes, 0, reinterpret_cast<const sockaddr*>(&tDst), sizeof tDst);
        if (nSent < 0 && (errno == ENETDOWN || errno == ENETUNREACH || errno == EADDRNOTAVAIL || errno == EHOSTDOWN)) {
            *pbLinkError = true;
            return false;
        }
        return nSent == ssize_t(kSearchBytes);
    }

    void Run() {
        Device::Hold(Device::Holder::Finder, Device::Need::Looking, 0);
        bool bHoldingLock = true;
        bool bIsPaused = false;
        std::vector<OpenIface> aSockets;
        std::vector<NonceEntry> aBroadcastNonces;
        aBroadcastNonces.reserve(kMaxRecentNonces);

        TimePoint tNow = ClockNow();
        bool bHasWifi = RefreshInterfaces(&aSockets);
        m_eState.store(bHasWifi ? Looking : NoWifi, std::memory_order_release);

        TimePoint tFastUntil = tNow + kSearchFastFor;
        TimePoint tNextProbe = tNow;
        TimePoint tNextIfaceCheck = tNow + kLookForWifiEvery;

        uint64_t nHandledAskId = 0;
        bool bAskRunning = false;
        uint32_t nAskTargetIp = 0;
        uint16_t nAskTargetPort = 0;
        int nAskSends = 0;
        TimePoint tAskStarted{};
        TimePoint tNextAskSend{};
        std::array<uint64_t, kAsksPerAddress> aAskNonces{};

        auto PruneGames = [&](TimePoint tCur) {
            std::lock_guard<std::mutex> tData(m_tDataMutex);
            m_aGames.erase(std::remove_if(m_aGames.begin(), m_aGames.end(),
                                          [&](const Entry& e) { return tCur - e.tLastSeen >= kGameGoneAfter; }),
                           m_aGames.end());
        };

        auto PruneNonces = [&](TimePoint tCur) {
            aBroadcastNonces.erase(std::remove_if(aBroadcastNonces.begin(), aBroadcastNonces.end(),
                                                  [&](const NonceEntry& e) { return tCur - e.tSent > kAnswerValidFor; }),
                                   aBroadcastNonces.end());
        };

        auto SendProbeWave = [&](TimePoint tCur) -> bool {
            PruneNonces(tCur);
            const uint64_t nNonce = RandomNonce();
            if (aBroadcastNonces.size() >= kMaxRecentNonces) {
                aBroadcastNonces.erase(aBroadcastNonces.begin());
            }
            aBroadcastNonces.push_back({nNonce, tCur});
            uint8_t aQ[kSearchBytes];
            EncodeQuestionImpl(kProtocol, nNonce, aQ);
            bool bLinkError = false;
            for (const OpenIface& tOpen : aSockets) {
                const uint32_t nAddr = tOpen.tIface.nAddress;
                const uint32_t nMask = tOpen.tIface.nMask;
                const uint32_t nNet = nAddr & nMask;
                const uint32_t nBcast = nNet | ~nMask;
                const uint32_t nFirstHost = nNet + 1u;
                const uint32_t nGw = tOpen.tIface.nGateway ? tOpen.tIface.nGateway : DefaultGatewayFor(tOpen.tIface.sName);

                uint32_t aDests[3]{};
                int nDests = 0;
                auto AddDest = [&](uint32_t nIp) {
                    if (nIp == 0) {
                        return;
                    }
                    for (int i = 0; i < nDests; ++i) {
                        if (aDests[i] == nIp) {
                            return;
                        }
                    }
                    aDests[nDests++] = nIp;
                };
                if (nMask != 0xFFFFFFFFu) {
                    AddDest(nBcast);
                }
                if (nMask <= 0xFFFFFFFCu && nFirstHost != nAddr && nFirstHost != nBcast) {
                    AddDest(nFirstHost);
                }
                if (nGw != 0 && SameSubnetImpl(nGw, nAddr, nMask) && nGw != nAddr && nGw != nBcast) {
                    AddDest(nGw);
                }
                for (int i = 0; i < nDests; ++i) {
                    SendToIp(tOpen.nSocket, aDests[i], kPort, aQ, &bLinkError);
                }
            }
            return bLinkError;
        };

        auto SendAskAttempt = [&]() {
            const uint64_t nNonce = RandomNonce();
            aAskNonces[size_t(nAskSends++)] = nNonce;
            uint8_t aQ[kSearchBytes];
            EncodeQuestionImpl(kProtocol, nNonce, aQ);
            bool bLinkError = false;
            const auto fnOnItsNet = [&](const OpenIface& t) { return SameSubnetImpl(nAskTargetIp, t.tIface.nAddress, t.tIface.nMask); };
            const bool bOnOne = std::any_of(aSockets.begin(), aSockets.end(), fnOnItsNet);
            for (const OpenIface& tOpen : aSockets) {
                if (bOnOne && !fnOnItsNet(tOpen)) {
                    continue;
                }
                SendToIp(tOpen.nSocket, nAskTargetIp, kPort, aQ, &bLinkError);
                if (nAskTargetPort != 0 && nAskTargetPort != kPort) {  // where the host answers if another app has kPort
                    SendToIp(tOpen.nSocket, nAskTargetIp, nAskTargetPort, aQ, &bLinkError);
                }
            }
        };

        auto DrainSocket = [&](int nFd, const Interface& tIface, TimePoint tCur) {
            uint8_t aBuf[kSearchBytes + 1];
            for (int nRead = 0; nRead < kMostReadAtOnce && !m_bStop.load(std::memory_order_acquire); ++nRead) {
                sockaddr_in tFrom{};
                iovec tIov{aBuf, sizeof aBuf};
                msghdr tMsg{};
                tMsg.msg_name = &tFrom;
                tMsg.msg_namelen = sizeof tFrom;
                tMsg.msg_iov = &tIov;
                tMsg.msg_iovlen = 1;
                const ssize_t nGot = recvmsg(nFd, &tMsg, 0);
                if (nGot < 0) {
                    if (errno == EINTR) {
                        continue;
                    }
                    break;
                }
                if (nGot < ssize_t(kAnswerHeaderBytes + 4) || nGot > ssize_t(kSearchBytes) || (tMsg.msg_flags & MSG_TRUNC) != 0 ||
                    tFrom.sin_family != AF_INET || std::memcmp(aBuf, kAnswerMagic, 4) != 0) {
                    continue;
                }
                const uint32_t nSrcIp = ntohl(tFrom.sin_addr.s_addr);
                const uint64_t nPeekNonce = ReadU64(aBuf + 8);
                if (nPeekNonce == 0) {
                    continue;
                }

                bool bMatchesAsk = false;
                if (bAskRunning && nSrcIp == nAskTargetIp) {
                    for (int i = 0; i < nAskSends; ++i) {
                        if (aAskNonces[size_t(i)] == nPeekNonce) {
                            bMatchesAsk = true;
                            break;
                        }
                    }
                }
                bool bMatchesBroadcast = false;
                if (!bMatchesAsk && SameSubnetImpl(nSrcIp, tIface.nAddress, tIface.nMask)) {
                    for (const NonceEntry& e : aBroadcastNonces) {
                        if (e.nNonce == nPeekNonce && tCur - e.tSent <= kAnswerValidFor) {
                            bMatchesBroadcast = true;
                            break;
                        }
                    }
                }
                if (!bMatchesAsk && !bMatchesBroadcast) {
                    continue;
                }

                uint64_t nDecNonce = 0;
                Game tGame;
                if (!DecodeAnswerImpl(aBuf, size_t(nGot), &nDecNonce, &tGame)) {
                    continue;
                }
                tGame.nAddress = nSrcIp;

                if (bMatchesAsk) {
                    if (nAskTargetPort != 0 && tGame.nPort != nAskTargetPort) {
                        continue;  // another game at that address
                    }
                    std::lock_guard<std::mutex> tData(m_tDataMutex);
                    if (m_tAsk.nId == nHandledAskId && m_tAsk.bActive) {
                        m_tAsk.bActive = false;
                        m_tAsk.bDone = true;
                        m_tAsk.eVerdict = Verdict::Welcome;
                        m_tAsk.tGame = std::move(tGame);
                    }
                    bAskRunning = false;
                } else {
                    std::lock_guard<std::mutex> tData(m_tDataMutex);
                    m_aGames.erase(std::remove_if(m_aGames.begin(), m_aGames.end(),
                                                  [&](const Entry& e) { return tCur - e.tLastSeen >= kGameGoneAfter; }),
                                   m_aGames.end());
                    auto it = std::find_if(m_aGames.begin(), m_aGames.end(),
                                           [&](const Entry& e) { return e.tGame.nSession == tGame.nSession && e.tGame.nAddress == tGame.nAddress; });
                    if (it != m_aGames.end()) {  // the same session from another address is listed too: it may be a stranger's copy
                        it->tGame = std::move(tGame);
                        it->tLastSeen = tCur;
                        continue;
                    }
                    if (m_aGames.size() >= size_t(kMostGames)) {
                        continue;
                    }
                    int nSameAddr = 0;
                    for (const Entry& e : m_aGames) {
                        if (e.tGame.nAddress == tGame.nAddress) {
                            ++nSameAddr;
                        }
                    }
                    if (nSameAddr >= kMostGamesPerAddress) {
                        continue;
                    }
                    m_aGames.push_back({std::move(tGame), tCur});
                }
            }
        };

        while (!m_bStop.load(std::memory_order_acquire)) {
            const bool bWantPaused = m_bPaused.load(std::memory_order_acquire);
            if (bWantPaused) {
                if (!bIsPaused) {
                    bIsPaused = true;
                    CloseAll(&aSockets);
                    if (bHoldingLock) {
                        Device::Hold(Device::Holder::Finder, Device::Need::None, 0);
                        bHoldingLock = false;
                    }
                }
                pollfd tWakePfd{m_aWake[0], POLLIN, 0};
                if (poll(&tWakePfd, 1, -1) > 0 && (tWakePfd.revents & POLLIN)) {
                    DrainWake(m_aWake[0]);
                }
                continue;
            }
            if (bIsPaused) {
                bIsPaused = false;
                if (!bHoldingLock) {
                    Device::Hold(Device::Holder::Finder, Device::Need::Looking, 0);
                    bHoldingLock = true;
                }
                tNow = ClockNow();
                bHasWifi = RefreshInterfaces(&aSockets);
                m_eState.store(bHasWifi ? Looking : NoWifi, std::memory_order_release);
                tFastUntil = tNow + kSearchFastFor;
                tNextProbe = tNow;
                tNextIfaceCheck = tNow + kLookForWifiEvery;
                nHandledAskId = 0;  // an ask still open begins anew
            }

            tNow = ClockNow();

            // Check for a newly submitted Ask request.
            {
                std::lock_guard<std::mutex> tData(m_tDataMutex);
                if (m_tAsk.nId != nHandledAskId) {
                    nHandledAskId = m_tAsk.nId;
                    if (m_tAsk.bActive) {
                        bAskRunning = true;
                        nAskTargetIp = m_tAsk.nTargetIp;
                        nAskTargetPort = m_tAsk.nTargetPort;
                        nAskSends = 0;
                        tAskStarted = tNow;
                        tNextAskSend = tNow;
                    } else {
                        bAskRunning = false;
                    }
                }
            }

            if (tNow >= tNextIfaceCheck) {
                const bool bWasWifi = bHasWifi;
                bHasWifi = RefreshInterfaces(&aSockets);
                tNextIfaceCheck = tNow + kLookForWifiEvery;
                if (!bHasWifi) {
                    m_eState.store(NoWifi, std::memory_order_release);
                    std::lock_guard<std::mutex> tData(m_tDataMutex);
                    m_aGames.clear();
                } else {
                    m_eState.store(Looking, std::memory_order_release);
                    if (!bWasWifi) {
                        tFastUntil = tNow + kSearchFastFor;
                        tNextProbe = tNow;
                    }
                }
            }

            if (bHasWifi && tNow >= tNextProbe) {
                const bool bLinkError = SendProbeWave(tNow);
                tNextProbe = tNow + (tNow < tFastUntil ? kSearchEvery : kSearchSlowEvery);
                if (bLinkError) {
                    tNextIfaceCheck = tNow;
                }
            }

            if (bAskRunning) {
                if (nAskSends < kAsksPerAddress && tNow >= tNextAskSend) {
                    if (bHasWifi) {
                        SendAskAttempt();
                    } else {
                        aAskNonces[size_t(nAskSends++)] = 0;
                    }
                    const auto nStepMs = (std::chrono::duration_cast<std::chrono::milliseconds>(kAddressSilentAfter).count() * nAskSends) /
                                         kAsksPerAddress;
                    tNextAskSend = tAskStarted + std::chrono::milliseconds(nStepMs);
                }
                if (tNow >= tAskStarted + kAddressSilentAfter) {
                    std::lock_guard<std::mutex> tData(m_tDataMutex);
                    if (m_tAsk.nId == nHandledAskId && m_tAsk.bActive) {
                        m_tAsk.bActive = false;
                        m_tAsk.bDone = true;
                        m_tAsk.eVerdict = bHasWifi ? Verdict::Silent : Verdict::NoWifi;
                        m_tAsk.tGame = Game{};
                    }
                    bAskRunning = false;
                }
            }

            PruneGames(tNow);

            // Compute earliest next timer wakeup.
            TimePoint tWakeAt = tNextIfaceCheck;
            if (bHasWifi && tNextProbe < tWakeAt) {
                tWakeAt = tNextProbe;
            }
            if (bAskRunning) {
                const TimePoint tAskDeadline = tAskStarted + kAddressSilentAfter;
                if (nAskSends < kAsksPerAddress && tNextAskSend < tWakeAt) {
                    tWakeAt = tNextAskSend;
                }
                if (tAskDeadline < tWakeAt) {
                    tWakeAt = tAskDeadline;
                }
            }
            {
                std::lock_guard<std::mutex> tData(m_tDataMutex);
                for (const Entry& e : m_aGames) {
                    const TimePoint tExp = e.tLastSeen + kGameGoneAfter;
                    if (tExp < tWakeAt) {
                        tWakeAt = tExp;
                    }
                }
            }

            std::vector<pollfd> aPfds;
            aPfds.reserve(aSockets.size() + 1);
            aPfds.push_back({m_aWake[0], POLLIN, 0});
            for (const OpenIface& tOpen : aSockets) {
                aPfds.push_back({tOpen.nSocket, POLLIN, 0});
            }
            const int nReady = poll(aPfds.data(), nfds_t(aPfds.size()), PollTimeoutMs(tNow, tWakeAt));
            if (nReady > 0) {
                if (aPfds[0].revents & POLLIN) {
                    DrainWake(m_aWake[0]);
                }
                const TimePoint tRecvNow = ClockNow();
                for (size_t i = 1; i < aPfds.size(); ++i) {
                    if (aPfds[i].revents != 0) {  // an error too: reading takes it away, or poll would never wait again
                        DrainSocket(aPfds[i].fd, aSockets[i - 1].tIface, tRecvNow);
                    }
                }
            }
        }

        CloseAll(&aSockets);
        if (bHoldingLock) {
            Device::Hold(Device::Holder::Finder, Device::Need::None, 0);
        }
    }
};

Finder::Finder() : m_p(std::make_unique<Impl>()) {}
Finder::~Finder() = default;

Finder::State Finder::Start() { return m_p->Start(); }
Finder::State Finder::Current() { return m_p->m_eState.load(std::memory_order_acquire); }
void Finder::Stop() { m_p->Stop(); }
void Finder::Pause() { m_p->Pause(); }
void Finder::Resume() { m_p->Resume(); }
std::vector<Game> Finder::List() { return m_p->List(); }
void Finder::Ask(const std::string& sAddress) { m_p->Ask(sAddress); }
bool Finder::Asked(Verdict* peVerdict, Game* ptGame) { return m_p->Asked(peVerdict, ptGame); }

Finder& TheFinder() {
    static Finder s_tFinder;
    return s_tFinder;
}

// ---- Answerer ----

struct Answerer::Impl {
    std::mutex m_tLifecycleMutex;
    std::atomic<bool> m_bStop{false};
    int m_aWake[2]{-1, -1};
    int m_nSocket = -1;
    Interface m_tIface;
    unsigned int m_nIfIndex = 0;
    std::function<Game()> m_fnNow;
    std::thread m_tWorker;

    Impl() {
        MakeWakePipe(m_aWake);
#if D2_WIFI_FIND_TEST
        RegisterWakeFd(m_aWake[1]);
#endif
    }

    ~Impl() {
        Stop();
#if D2_WIFI_FIND_TEST
        UnregisterWakeFd(m_aWake[1]);
#endif
        if (m_aWake[0] >= 0) {
            close(m_aWake[0]);
        }
        if (m_aWake[1] >= 0) {
            close(m_aWake[1]);
        }
    }

    uint16_t Start(const Interface& tInterface, std::function<Game()> fnNow, uint16_t nOther) {
        Stop();
        std::lock_guard<std::mutex> tLife(m_tLifecycleMutex);
        if (m_aWake[0] < 0 || m_aWake[1] < 0 || tInterface.nAddress == 0 || !IsValidMask(tInterface.nMask) || !fnNow) {
            return 0;
        }
        unsigned int nIfIndex = 0;
        if (!tInterface.sName.empty()) {
            nIfIndex = if_nametoindex(tInterface.sName.c_str());
            if (nIfIndex == 0) {
                return 0;
            }
        }
        const int nFd = socket(AF_INET, SOCK_DGRAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
        if (nFd < 0) {
            return 0;
        }
        int nOne = 1;
        setsockopt(nFd, IPPROTO_IP, IP_PKTINFO, &nOne, sizeof nOne);
        sockaddr_in tBind{};
        tBind.sin_family = AF_INET;
        tBind.sin_addr.s_addr = htonl(INADDR_ANY);
        tBind.sin_port = htons(kPort);
        bool bBound = bind(nFd, reinterpret_cast<const sockaddr*>(&tBind), sizeof tBind) == 0;
        if (!bBound && nOther != 0 && nOther != kPort) {
            tBind.sin_port = htons(nOther);
            bBound = bind(nFd, reinterpret_cast<const sockaddr*>(&tBind), sizeof tBind) == 0;
        }
        if (!bBound) {
            close(nFd);
            return 0;
        }
        DrainWake(m_aWake[0]);
        m_bStop.store(false, std::memory_order_release);
        m_nSocket = nFd;
        m_tIface = tInterface;
        m_nIfIndex = nIfIndex;
        m_fnNow = std::move(fnNow);
        m_tWorker = std::thread([this] { Run(); });
        return ntohs(tBind.sin_port);
    }

    void Stop() {
        std::lock_guard<std::mutex> tLife(m_tLifecycleMutex);
        m_bStop.store(true, std::memory_order_release);
        SignalWake(m_aWake[1]);
        if (m_tWorker.joinable()) {
            m_tWorker.join();
        }
        if (m_nSocket >= 0) {
            close(m_nSocket);
            m_nSocket = -1;
        }
        m_fnNow = nullptr;
    }

private:
    void Run() {
        std::array<TimePoint, kSearchAnswersPerSecond> aSentTimes{};
        std::array<uint32_t, kSearchAnswersPerSecond> aSentTo{};
        size_t nSentCount = 0;
        size_t nNextSlot = 0;
        const uint32_t nSubnetBcast = (m_tIface.nAddress & m_tIface.nMask) | ~m_tIface.nMask;

        uint8_t aBuf[kSearchBytes + 1];
        uint8_t aCtrl[256];
        uint8_t aReply[kSearchBytes];
        alignas(cmsghdr) uint8_t aSendCtrl[CMSG_SPACE(sizeof(in_pktinfo))];

        while (!m_bStop.load(std::memory_order_acquire)) {
            pollfd aPfds[2] = {{m_aWake[0], POLLIN, 0}, {m_nSocket, POLLIN, 0}};
            const int nReady = poll(aPfds, 2, -1);
            if (nReady <= 0) {
                continue;
            }
            if (aPfds[0].revents & POLLIN) {
                DrainWake(m_aWake[0]);
                if (m_bStop.load(std::memory_order_acquire)) {
                    break;
                }
            }
            if (aPfds[1].revents == 0) {  // an error too must be read, or poll would never wait again
                continue;
            }
            while (!m_bStop.load(std::memory_order_acquire)) {
                sockaddr_in tFrom{};
                iovec tIov{aBuf, sizeof aBuf};
                msghdr tMsg{};
                tMsg.msg_name = &tFrom;
                tMsg.msg_namelen = sizeof tFrom;
                tMsg.msg_iov = &tIov;
                tMsg.msg_iovlen = 1;
                tMsg.msg_control = aCtrl;
                tMsg.msg_controllen = sizeof aCtrl;
                const ssize_t nGot = recvmsg(m_nSocket, &tMsg, 0);
                if (nGot < 0) {
                    if (errno == EINTR) {
                        continue;
                    }
                    break;
                }
                if (nGot != ssize_t(kSearchBytes) || (tMsg.msg_flags & MSG_TRUNC) != 0 || tFrom.sin_family != AF_INET ||
                    tFrom.sin_port == 0) {
                    continue;
                }
                unsigned int nPktIfIndex = 0;
                uint32_t nPktDst = 0;
                for (cmsghdr* pC = CMSG_FIRSTHDR(&tMsg); pC; pC = CMSG_NXTHDR(&tMsg, pC)) {
                    if (pC->cmsg_level == IPPROTO_IP && pC->cmsg_type == IP_PKTINFO) {
                        in_pktinfo tPi{};
                        std::memcpy(&tPi, CMSG_DATA(pC), sizeof tPi);
                        nPktIfIndex = tPi.ipi_ifindex;
                        nPktDst = ntohl(tPi.ipi_addr.s_addr);
                        break;
                    }
                }
                if (m_nIfIndex != 0 && nPktIfIndex != 0 && nPktIfIndex != m_nIfIndex) {
                    m_nIfIndex = if_nametoindex(m_tIface.sName.c_str());  // a hotspot switched off and on has a new one
                    if (nPktIfIndex != m_nIfIndex) {
                        continue;
                    }
                }
                if (nPktDst != 0 && nPktDst != m_tIface.nAddress && nPktDst != nSubnetBcast && nPktDst != 0xFFFFFFFFu) {
                    continue;
                }
                const uint32_t nPeerIp = ntohl(tFrom.sin_addr.s_addr);
                if (!SameSubnetImpl(nPeerIp, m_tIface.nAddress, m_tIface.nMask)) {
                    continue;
                }
                uint32_t nQProto = 0;
                uint64_t nNonce = 0;
                if (!DecodeQuestionImpl(aBuf, size_t(nGot), &nQProto, &nNonce)) {
                    continue;
                }

                const TimePoint tNow = ClockNow();
                if (nSentCount >= size_t(kSearchAnswersPerSecond) && (tNow - aSentTimes[nNextSlot]) < seconds(1)) {
                    continue;
                }
                int nToPeer = 0;
                for (size_t i = 0; i < nSentCount; ++i) {
                    nToPeer += aSentTo[i] == nPeerIp && tNow - aSentTimes[i] < seconds(1);
                }
                if (nToPeer >= kSearchAnswersPerAddress) {
                    continue;
                }

                // No lock is held while invoking the game-state callback or sending on the socket.
                Game tGame = m_fnNow();
                size_t nReplyLen = 0;
                if (!EncodeAnswerImpl(nNonce, tGame, aReply, sizeof aReply, &nReplyLen)) {
                    continue;
                }

                aSentTimes[nNextSlot] = tNow;
                aSentTo[nNextSlot] = nPeerIp;
                nNextSlot = (nNextSlot + 1) % size_t(kSearchAnswersPerSecond);
                if (nSentCount < size_t(kSearchAnswersPerSecond)) {
                    ++nSentCount;
                }

                std::memset(aSendCtrl, 0, sizeof aSendCtrl);
                iovec tReplyIov{aReply, nReplyLen};
                msghdr tReplyMsg{};
                tReplyMsg.msg_name = &tFrom;
                tReplyMsg.msg_namelen = sizeof tFrom;
                tReplyMsg.msg_iov = &tReplyIov;
                tReplyMsg.msg_iovlen = 1;
                tReplyMsg.msg_control = aSendCtrl;
                tReplyMsg.msg_controllen = sizeof aSendCtrl;
                cmsghdr* pCmsg = CMSG_FIRSTHDR(&tReplyMsg);
                pCmsg->cmsg_level = IPPROTO_IP;
                pCmsg->cmsg_type = IP_PKTINFO;
                pCmsg->cmsg_len = CMSG_LEN(sizeof(in_pktinfo));
                in_pktinfo tSendPi{};
                tSendPi.ipi_spec_dst.s_addr = htonl(m_tIface.nAddress);
                tSendPi.ipi_ifindex = int(nPktIfIndex);  // Android may send by mobile data otherwise
                std::memcpy(CMSG_DATA(pCmsg), &tSendPi, sizeof tSendPi);
                (void)sendmsg(m_nSocket, &tReplyMsg, 0);
            }
        }
    }
};

Answerer::Answerer() : m_p(std::make_unique<Impl>()) {}
Answerer::~Answerer() = default;

uint16_t Answerer::Start(const Interface& tInterface, std::function<Game()> fnNow, uint16_t nOther) {
    return m_p->Start(tInterface, std::move(fnNow), nOther);
}

void Answerer::Stop() { m_p->Stop(); }

#if D2_WIFI_FIND_TEST
namespace FindTest {

void SetClock(std::function<Clock::time_point()> fnNow) {
    std::lock_guard<std::mutex> tLock(g_tClockMutex);
    g_fnTestClock = std::move(fnNow);
}

void WakeAll() {
    std::vector<int> aFds;
    {
        std::lock_guard<std::mutex> tLock(g_tWakeRegMutex);
        aFds = g_aWakeFds;
    }
    for (int nFd : aFds) {
        SignalWake(nFd);
    }
}

void EncodeQuestion(uint32_t nProtocol, uint64_t nNonce, uint8_t pOut[kSearchBytes]) {
    EncodeQuestionImpl(nProtocol, nNonce, pOut);
}

bool DecodeQuestion(const uint8_t* pData, size_t nSize, uint32_t* pnProtocol, uint64_t* pnNonce) {
    return DecodeQuestionImpl(pData, nSize, pnProtocol, pnNonce);
}

bool EncodeAnswer(uint64_t nNonce, const Game& tGame, uint8_t* pOut, size_t nCap, size_t* pnOut) {
    return EncodeAnswerImpl(nNonce, tGame, pOut, nCap, pnOut);
}

bool DecodeAnswer(const uint8_t* pData, size_t nSize, uint64_t* pnNonce, Game* ptGame) {
    return DecodeAnswerImpl(pData, nSize, pnNonce, ptGame);
}

std::string CleanName(const uint8_t* pData, size_t nSize, size_t nMaxChars) {
    return CleanNameImpl(pData, nSize, nMaxChars);
}

bool ParseAskAddress(const std::string& sAddress, uint32_t* pnIp, uint16_t* pnPort) {
    return ParseAskAddressImpl(sAddress, pnIp, pnPort);
}

bool IsPrivateIpv4(uint32_t nIp) { return IsPrivateIpv4Impl(nIp); }

bool SameSubnet(uint32_t nAddrA, uint32_t nAddrB, uint32_t nMask) {
    return SameSubnetImpl(nAddrA, nAddrB, nMask);
}

}  // namespace FindTest
#endif

}  // namespace Win32Posix::Wifi

#endif
