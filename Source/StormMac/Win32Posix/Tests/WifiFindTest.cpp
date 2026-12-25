// Wi-Fi play: tests for finding games on the same Wi-Fi (WifiFind.h, Finder in WifiPlay.h).
#include "Source/StormMac/Win32Posix/WifiDevice.h"
#include "Source/StormMac/Win32Posix/WifiFind.h"
#include "Source/StormMac/Win32Posix/WifiLimits.h"
#include "Source/StormMac/Win32Posix/WifiPlay.h"

#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <ifaddrs.h>
#include <net/if.h>
#include <netinet/in.h>
#include <poll.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <functional>
#include <malloc.h>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace Win32Posix::Wifi::FindTest {
using Clock = std::chrono::steady_clock;
void SetClock(std::function<Clock::time_point()> fnNow);
void WakeAll();
void EncodeQuestion(uint32_t nProtocol, uint64_t nNonce, uint8_t pOut[kSearchBytes]);
bool DecodeQuestion(const uint8_t* pData, size_t nSize, uint32_t* pnProtocol, uint64_t* pnNonce);
bool EncodeAnswer(uint64_t nNonce, const Game& tGame, uint8_t* pOut, size_t nCap, size_t* pnOut);
bool DecodeAnswer(const uint8_t* pData, size_t nSize, uint64_t* pnNonce, Game* ptGame);
std::string CleanName(const uint8_t* pData, size_t nSize, size_t nMaxChars);
bool ParseAskAddress(const std::string& sAddress, uint32_t* pnIp, uint16_t* pnPort);
bool IsPrivateIpv4(uint32_t nIp);
bool SameSubnet(uint32_t nAddrA, uint32_t nAddrB, uint32_t nMask);
}  // namespace Win32Posix::Wifi::FindTest

using namespace Win32Posix::Wifi;

namespace {

int g_nFailures = 0;

void Check(bool bOk, int nLine, const char* szWhat) {
    if (!bOk) {
        std::printf("FAIL %s:%d: %s\n", __FILE__, nLine, szWhat);
        g_nFailures++;
    }
}
#define CHECK(bCondition) Check((bCondition), __LINE__, #bCondition)

constexpr uint32_t Ip4(uint8_t a, uint8_t b, uint8_t c, uint8_t d) {
    return (uint32_t(a) << 24) | (uint32_t(b) << 16) | (uint32_t(c) << 8) | uint32_t(d);
}

std::string IpStr(uint8_t a, uint8_t b, uint8_t c, uint8_t d) {
    char szBuf[32];
    std::snprintf(szBuf, sizeof szBuf, "%u.%u.%u.%u", a, b, c, d);
    return szBuf;
}

// Test-supplied Device hooks so this test never relies on WifiDevice.cpp.
std::mutex g_tDevMutex;
std::vector<Interface> g_aIfaces;
std::atomic<int> g_nHoldLooking{0};
std::atomic<int> g_nHoldNone{0};

void SetIfaces(std::vector<Interface> aIfaces) {
    std::lock_guard<std::mutex> tLock(g_tDevMutex);
    g_aIfaces = std::move(aIfaces);
}

struct FakeClock {
    std::atomic<int64_t> nMs{100000};
    FindTest::Clock::time_point Now() const {
        return FindTest::Clock::time_point(std::chrono::milliseconds(nMs.load()));
    }
    void AdvanceMs(int64_t nDelta) {
        nMs.fetch_add(nDelta);
        FindTest::WakeAll();
    }
    void Install() {
        FindTest::SetClock([this] { return Now(); });
    }
};

struct ClockGuard {
    ~ClockGuard() { FindTest::SetClock(nullptr); }
};

bool RunCmd(const std::vector<std::string>& aArgs) {
    const pid_t nPid = fork();
    if (nPid < 0) {
        return false;
    }
    if (nPid == 0) {
        std::vector<char*> aArgv;
        aArgv.reserve(aArgs.size() + 1);
        for (const std::string& s : aArgs) {
            aArgv.push_back(const_cast<char*>(s.c_str()));
        }
        aArgv.push_back(nullptr);
        execvp(aArgv[0], aArgv.data());
        _exit(127);
    }
    int nStatus = 0;
    while (waitpid(nPid, &nStatus, 0) < 0) {
        if (errno != EINTR) {
            return false;
        }
    }
    return WIFEXITED(nStatus) && WEXITSTATUS(nStatus) == 0;
}

bool InIsolatedNamespace() {
    if (geteuid() != 0) {
        return false;
    }
    ifaddrs* pAll = nullptr;
    if (getifaddrs(&pAll) != 0) {
        return false;
    }
    bool bClean = true;
    for (const ifaddrs* p = pAll; p; p = p->ifa_next) {
        if (!p->ifa_name) {
            continue;
        }
        const std::string sName = p->ifa_name;
        if (sName != "lo" && sName != "tunl0" && sName != "v0" && sName != "v1" && sName != "v2" && sName != "v3" &&
            sName != "vp0" && sName != "vp1" &&
            sName != "vp2" && sName != "vp3") {
            bClean = false;
            break;
        }
    }
    freeifaddrs(pAll);
    return bClean;
}

bool SetupTestNetwork() {
    if (!InIsolatedNamespace()) {
        std::printf("FAIL: WifiFindTest must run inside unshare -rn\n");
        return false;
    }
    if (!RunCmd({"ip", "link", "set", "lo", "up"})) {
        return false;
    }
    // The host answers by the interface the question came in on, so its answers cross the wire to an address of this same PC.
    for (const char* szFile : {"/proc/sys/net/ipv4/conf/all/accept_local", "/proc/sys/net/ipv4/conf/default/accept_local"}) {
        std::ofstream tFile(szFile);
        if (!(tFile << "1" << std::flush)) {
            std::printf("FAIL: cannot write %s\n", szFile);
            return false;
        }
    }
    if (if_nametoindex("v0") == 0) {
        if (!RunCmd({"ip", "link", "add", "v0", "type", "veth", "peer", "name", "v1"}) ||
            !RunCmd({"ip", "addr", "add", "192.0.2.1/24", "broadcast", "192.0.2.255", "dev", "v0"}) ||
            !RunCmd({"ip", "addr", "add", "192.0.2.2/24", "broadcast", "192.0.2.255", "dev", "v1"}) ||
            !RunCmd({"ip", "link", "set", "v0", "up"}) || !RunCmd({"ip", "link", "set", "v1", "up"})) {
            return false;
        }
    }
    for (int i = 11; i <= 30; ++i) {
        RunCmd({"ip", "addr", "replace", IpStr(192, 0, 2, uint8_t(i)) + "/24", "broadcast", "192.0.2.255", "dev", "v0"});
    }
    RunCmd({"ip", "addr", "replace", "192.0.2.50/24", "broadcast", "192.0.2.255", "dev", "v0"});
    RunCmd({"ip", "route", "replace", "default", "via", "192.0.2.50", "dev", "v1"});

    if (if_nametoindex("v2") == 0) {
        if (!RunCmd({"ip", "link", "add", "v2", "type", "veth", "peer", "name", "v3"}) ||
            !RunCmd({"ip", "addr", "add", "198.51.100.1/24", "broadcast", "198.51.100.255", "dev", "v2"}) ||
            !RunCmd({"ip", "addr", "add", "198.51.100.2/24", "broadcast", "198.51.100.255", "dev", "v3"}) ||
            !RunCmd({"ip", "link", "set", "v2", "up"}) || !RunCmd({"ip", "link", "set", "v3", "up"})) {
            return false;
        }
    }
    if (if_nametoindex("vp0") == 0) {
        // Made-up private addresses; they must be private because Ask accepts only private ones.
        const std::string sPrivHost = IpStr(10, 42, 0, 1) + "/24";
        const std::string sPrivBcast = IpStr(10, 42, 0, 255);
        const std::string sPrivGuest = IpStr(10, 42, 0, 2) + "/24";
        if (!RunCmd({"ip", "link", "add", "vp0", "type", "veth", "peer", "name", "vp1"}) ||
            !RunCmd({"ip", "addr", "add", sPrivHost, "broadcast", sPrivBcast, "dev", "vp0"}) ||
            !RunCmd({"ip", "addr", "add", sPrivGuest, "broadcast", sPrivBcast, "dev", "vp1"}) ||
            !RunCmd({"ip", "link", "set", "vp0", "up"}) || !RunCmd({"ip", "link", "set", "vp1", "up"})) {
            return false;
        }
    }
    return true;
}

Game MakeGame(uint64_t nSession, const std::string& sHost, const std::string& sGame, uint16_t nPort = kPort) {
    Game t;
    t.nSession = nSession;
    t.nPort = nPort;
    t.sHost = sHost;
    t.sGame = sGame;
    t.sAppVersion = "0.2.2-test1";
    t.nProtocol = kProtocol;
    t.nRules = kRules;
    for (size_t i = 0; i < t.tData.size(); ++i) {
        t.tData[i] = uint8_t(i * 7 + 3);
    }
    t.nDifficulty = 1;
    t.nPlayers = 2;
    t.nMaxPlayers = kMostPlayers;
    t.nPinDigits = kPinDigits;
    t.bExpansion = true;
    t.bHardcore = false;
    return t;
}

Interface V0Iface() { return {"v0", Ip4(192, 0, 2, 1), Ip4(255, 255, 255, 0), false, 0}; }
Interface V1Iface() { return {"v1", Ip4(192, 0, 2, 2), Ip4(255, 255, 255, 0), false, 0}; }
Interface LoIface() { return {"lo", Ip4(127, 0, 0, 1), Ip4(255, 0, 0, 0), false, 0}; }
Interface PrivHostIface() { return {"vp0", Ip4(10, 42, 0, 1), Ip4(255, 255, 255, 0), false, 0}; }
Interface PrivGuestIface() { return {"vp1", Ip4(10, 42, 0, 2), Ip4(255, 255, 255, 0), false, 0}; }

int BindUdp(uint32_t nIp, uint16_t nPort) {
    const int nFd = socket(AF_INET, SOCK_DGRAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
    if (nFd < 0) {
        return -1;
    }
    sockaddr_in tAddr{};
    tAddr.sin_family = AF_INET;
    tAddr.sin_addr.s_addr = htonl(nIp);
    tAddr.sin_port = htons(nPort);
    if (bind(nFd, reinterpret_cast<const sockaddr*>(&tAddr), sizeof tAddr) != 0) {
        close(nFd);
        return -1;
    }
    return nFd;
}

bool WaitFor(int nTimeoutMs, const std::function<bool()>& fnPred) {
    const auto tEnd = std::chrono::steady_clock::now() + std::chrono::milliseconds(nTimeoutMs);
    while (std::chrono::steady_clock::now() < tEnd) {
        if (fnPred()) {
            return true;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    return fnPred();
}

size_t ReadRssPages() {
    std::ifstream tFile("/proc/self/statm");
    size_t nSize = 0, nRss = 0;
    tFile >> nSize >> nRss;
    return nRss;
}

#if defined(__SANITIZE_ADDRESS__) || defined(__SANITIZE_THREAD__)
constexpr size_t kMaxFloodRssPages = 2048;
#elif defined(__has_feature)
#if __has_feature(address_sanitizer) || __has_feature(thread_sanitizer)
constexpr size_t kMaxFloodRssPages = 2048;
#else
constexpr size_t kMaxFloodRssPages = 512;
#endif
#else
constexpr size_t kMaxFloodRssPages = 512;
#endif

bool IsValidCleanUtf8(const std::string& s, size_t nMaxChars) {
    size_t nChars = 0;
    for (size_t i = 0; i < s.size();) {
        const uint8_t b = uint8_t(s[i]);
        uint32_t cp = 0;
        size_t len = 0;
        if (b < 0x80) {
            cp = b;
            len = 1;
        } else if ((b & 0xE0) == 0xC0 && i + 1 < s.size() && (uint8_t(s[i + 1]) & 0xC0) == 0x80) {
            cp = ((b & 0x1Fu) << 6) | (uint8_t(s[i + 1]) & 0x3Fu);
            if (cp < 0x80) {
                return false;
            }
            len = 2;
        } else if ((b & 0xF0) == 0xE0 && i + 2 < s.size() && (uint8_t(s[i + 1]) & 0xC0) == 0x80 &&
                   (uint8_t(s[i + 2]) & 0xC0) == 0x80) {
            cp = ((b & 0x0Fu) << 12) | ((uint8_t(s[i + 1]) & 0x3Fu) << 6) | (uint8_t(s[i + 2]) & 0x3Fu);
            if (cp < 0x800 || (cp >= 0xD800 && cp <= 0xDFFF)) {
                return false;
            }
            len = 3;
        } else if ((b & 0xF8) == 0xF0 && i + 3 < s.size() && (uint8_t(s[i + 1]) & 0xC0) == 0x80 &&
                   (uint8_t(s[i + 2]) & 0xC0) == 0x80 && (uint8_t(s[i + 3]) & 0xC0) == 0x80) {
            cp = ((b & 0x07u) << 18) | ((uint8_t(s[i + 1]) & 0x3Fu) << 12) | ((uint8_t(s[i + 2]) & 0x3Fu) << 6) |
                 (uint8_t(s[i + 3]) & 0x3Fu);
            if (cp < 0x10000 || cp > 0x10FFFF) {
                return false;
            }
            len = 4;
        } else {
            return false;
        }
        if (cp < 0x20 || cp == 0x7F || (cp >= 0x80 && cp <= 0x9F) || cp == 0xFF || cp == 0xFFFD) {
            return false;
        }
        nChars++;
        i += len;
    }
    return nChars <= nMaxChars;
}

void TestNamesAndRanges() {
    std::vector<uint8_t> aAllBytes(256);
    for (int i = 0; i < 256; ++i) {
        aAllBytes[size_t(i)] = uint8_t(i);
    }
    const std::string sCleaned = FindTest::CleanName(aAllBytes.data(), aAllBytes.size(), 256);
    CHECK(IsValidCleanUtf8(sCleaned, 256));
    CHECK(sCleaned.find('\0') == std::string::npos);
    CHECK(sCleaned.find('\n') == std::string::npos);
    CHECK(sCleaned.find('\x7f') == std::string::npos);
    CHECK(sCleaned.find('\xff') == std::string::npos);
    // Printable ASCII 0x20..0x7E minus leading space should survive in order.
    CHECK(sCleaned.find("!\"#$%&'()*+,-./0123456789:;<=>?@ABCDEFGHIJKLMNOPQRSTUVWXYZ") != std::string::npos);

    const std::string sColor1 = "\xff" "c1Bram\xff" "c0";
    CHECK(FindTest::CleanName(reinterpret_cast<const uint8_t*>(sColor1.data()), sColor1.size(), kMostCharacterName) == "Bram");
    const std::string sColor2 = "\xff" "C9Red\xff" "xTail";
    CHECK(FindTest::CleanName(reinterpret_cast<const uint8_t*>(sColor2.data()), sColor2.size(), kMostCharacterName) == "RedTail");
    const std::string sColorUtf8 = "\xc3\xbf" "c1Maira";
    CHECK(FindTest::CleanName(reinterpret_cast<const uint8_t*>(sColorUtf8.data()), sColorUtf8.size(), kMostCharacterName) == "Maira");
    const std::string sDoubleFf = "\xff\xff" "c1Ok";
    CHECK(FindTest::CleanName(reinterpret_cast<const uint8_t*>(sDoubleFf.data()), sDoubleFf.size(), kMostCharacterName) == "Ok");
    const std::string sOnlyControls = "\x01\x02\x1f\x7f\xff" "c1   \xc3\xbf" "c2";
    CHECK(FindTest::CleanName(reinterpret_cast<const uint8_t*>(sOnlyControls.data()), sOnlyControls.size(), kMostCharacterName).empty());

    // Valid UTF-8 kept and cut on codepoint boundaries.
    const std::string sUtf8 = "J\xc3\xb6rg-0123456789ABCDEF";
    const std::string sCut = FindTest::CleanName(reinterpret_cast<const uint8_t*>(sUtf8.data()), sUtf8.size(), kMostCharacterName);
    CHECK(IsValidCleanUtf8(sCut, kMostCharacterName));
    CHECK(sCut == "J\xc3\xb6rg-0123456789");

    // Broken UTF-8 (overlong, truncated, surrogate, C1, bidi) removed.
    const uint8_t aBroken[] = {'A', 0xC0, 0xAF, 'B', 0xED, 0xA0, 0x80, 'C', 0xC2, 0x85, 'D', 0xE2, 0x80, 0xAE, 'E', 0xE2, 0x82};
    CHECK(FindTest::CleanName(aBroken, sizeof aBroken, kMostGameName) == "ABCDE");

    // Question encode/decode.
    uint8_t aQ[kSearchBytes]{};
    FindTest::EncodeQuestion(kProtocol, 0x1122334455667788ull, aQ);
    uint32_t nProto = 0;
    uint64_t nNonce = 0;
    CHECK(FindTest::DecodeQuestion(aQ, sizeof aQ, &nProto, &nNonce));
    CHECK(nProto == kProtocol && nNonce == 0x1122334455667788ull);
    CHECK(!FindTest::DecodeQuestion(aQ, kSearchBytes - 1, &nProto, &nNonce));
    uint8_t aQ513[kSearchBytes + 1]{};
    std::memcpy(aQ513, aQ, kSearchBytes);
    CHECK(!FindTest::DecodeQuestion(aQ513, sizeof aQ513, &nProto, &nNonce));
    aQ[0] = 'X';
    CHECK(!FindTest::DecodeQuestion(aQ, sizeof aQ, &nProto, &nNonce));

    // Answer encode/decode roundtrip and range validation.
    Game tGood = MakeGame(99, "Bram", "Diablo II", 41145);
    tGood.sPatchSha = std::string(64, 'a');
    uint8_t aAns[kSearchBytes]{};
    size_t nAnsLen = 0;
    CHECK(FindTest::EncodeAnswer(0xAABBCCDD11223344ull, tGood, aAns, sizeof aAns, &nAnsLen));
    CHECK(nAnsLen > 0 && nAnsLen <= kSearchBytes);
    Game tOut;
    uint64_t nOutNonce = 0;
    CHECK(FindTest::DecodeAnswer(aAns, nAnsLen, &nOutNonce, &tOut));
    CHECK(nOutNonce == 0xAABBCCDD11223344ull);
    CHECK(tOut.nSession == 99 && tOut.nPort == 41145 && tOut.sHost == "Bram" && tOut.sGame == "Diablo II");
    CHECK(tOut.sPatchSha == tGood.sPatchSha && tOut.sAppVersion == "0.2.2-test1");
    CHECK(tOut.nProtocol == kProtocol && tOut.nRules == kRules && tOut.tData == tGood.tData);
    CHECK(tOut.nDifficulty == 1 && tOut.nPlayers == 2 && tOut.nMaxPlayers == kMostPlayers && tOut.nPinDigits == kPinDigits);
    CHECK(tOut.bExpansion && !tOut.bHardcore);

    // A game without protocol and rules goes out with this app's.
    Game tBare = tGood;
    tBare.nProtocol = tBare.nRules = 0;
    uint8_t aBare[kSearchBytes]{};
    size_t nBare = 0;
    CHECK(FindTest::EncodeAnswer(1, tBare, aBare, sizeof aBare, &nBare) && FindTest::DecodeAnswer(aBare, nBare, &nOutNonce, &tOut));
    CHECK(tOut.nProtocol == kProtocol && tOut.nRules == kRules);

    // Every truncation fails.
    for (size_t nCut = 0; nCut < nAnsLen; ++nCut) {
        CHECK(!FindTest::DecodeAnswer(aAns, nCut, &nOutNonce, &tOut));
    }
    // Trailing extra byte fails for current protocol.
    uint8_t aExtra[kSearchBytes + 1]{};
    std::memcpy(aExtra, aAns, nAnsLen);
    CHECK(!FindTest::DecodeAnswer(aExtra, nAnsLen + 1, &nOutNonce, &tOut));
    // Oversized answer (> kSearchBytes) fails.
    CHECK(!FindTest::DecodeAnswer(aExtra, kSearchBytes + 1, &nOutNonce, &tOut));

    // Different protocol with newer limits (players 16, PIN digits 6, difficulty 3) stays listed and clamped.
    Game tFuture = MakeGame(101, "Maira", "Median", 41140);
    tFuture.nProtocol = kProtocol + 1;
    tFuture.nRules = kRules + 5;
    size_t nFutLen = 0;
    CHECK(FindTest::EncodeAnswer(555, tFuture, aAns, sizeof aAns, &nFutLen));
    std::memcpy(aExtra, aAns, nFutLen);
    aExtra[30] = 3;   // newer difficulty
    aExtra[31] = 16;  // 16 players
    aExtra[32] = 16;  // 16 max players
    aExtra[33] = 6;   // 6-digit PIN
    aExtra[34] = 0x83;
    aExtra[nFutLen] = 0x42;
    aExtra[nFutLen + 1] = 0x99;
    CHECK(FindTest::DecodeAnswer(aExtra, nFutLen + 2, &nOutNonce, &tOut));
    CHECK(tOut.nProtocol == kProtocol + 1 && tOut.nRules == kRules + 5 && tOut.sHost == "Maira" && tOut.sGame == "Median");
    CHECK(tOut.nDifficulty == 2 && tOut.nPlayers == kMostPlayers && tOut.nMaxPlayers == kMostPlayers && tOut.nPinDigits == kPinDigits);

    // A text that goes past the end, an empty name and more than 512 bytes are refused from a newer host too.
    for (size_t nCut = 0; nCut < nFutLen; ++nCut) {
        CHECK(!FindTest::DecodeAnswer(std::vector<uint8_t>(aExtra, aExtra + nCut).data(), nCut, &nOutNonce, &tOut));
    }
    aExtra[nFutLen - 1] = 3;  // the last text's length, with two bytes behind it
    CHECK(!FindTest::DecodeAnswer(std::vector<uint8_t>(aExtra, aExtra + nFutLen + 2).data(), nFutLen + 2, &nOutNonce, &tOut));
    aExtra[nFutLen - 1] = 0;
    CHECK(!FindTest::DecodeAnswer(aExtra, kSearchBytes + 1, &nOutNonce, &tOut));
    uint8_t aNoName[kSearchBytes]{};
    std::memcpy(aNoName, aExtra, nFutLen);
    std::memset(aNoName + 68, 1, 5);
    CHECK(!FindTest::DecodeAnswer(aNoName, nFutLen, &nOutNonce, &tOut));

    // A newer checksum of another length doesn't hide the game either.
    Game tSha = tFuture;
    tSha.sPatchSha = std::string(64, 'a');
    uint8_t aSha[kSearchBytes]{};
    size_t nSha = 0;
    CHECK(FindTest::EncodeAnswer(555, tSha, aSha, sizeof aSha, &nSha));
    aSha[nSha - 65] = 40;
    CHECK(FindTest::DecodeAnswer(aSha, nSha, &nOutNonce, &tOut) && tOut.sPatchSha.empty() && tOut.sHost == "Maira");
    aSha[7] = uint8_t(kProtocol);
    CHECK(!FindTest::DecodeAnswer(aSha, nSha - 24, &nOutNonce, &tOut));

    // The exact same newer values with our protocol are refused.
    aExtra[4] = uint8_t(kProtocol >> 24);
    aExtra[5] = uint8_t(kProtocol >> 16);
    aExtra[6] = uint8_t(kProtocol >> 8);
    aExtra[7] = uint8_t(kProtocol);
    CHECK(!FindTest::DecodeAnswer(aExtra, nFutLen, &nOutNonce, &tOut));
    uint8_t aOurNewer[kSearchBytes]{};
    CHECK(FindTest::EncodeAnswer(555, MakeGame(101, "Maira", "Median", 41140), aOurNewer, sizeof aOurNewer, &nFutLen));
    auto RejectOurByte = [&](size_t nAt, uint8_t nVal) {
        uint8_t aCopy[kSearchBytes]{};
        std::memcpy(aCopy, aOurNewer, nFutLen);
        aCopy[nAt] = nVal;
        CHECK(!FindTest::DecodeAnswer(aCopy, nFutLen, &nOutNonce, &tOut));
    };
    RejectOurByte(30, 3);
    RejectOurByte(31, 16);
    RejectOurByte(32, 16);
    RejectOurByte(33, 6);

    // Range rejections on fields.
    auto MutateAndReject = [&](const std::function<void(uint8_t*)>& fnMut) {
        uint8_t aMut[kSearchBytes]{};
        std::memcpy(aMut, aAns, nAnsLen);
        fnMut(aMut);
        CHECK(!FindTest::DecodeAnswer(aMut, nAnsLen, &nOutNonce, &tOut));
    };
    CHECK(FindTest::EncodeAnswer(777, tGood, aAns, sizeof aAns, &nAnsLen));
    MutateAndReject([](uint8_t* p) { p[4] = p[5] = p[6] = p[7] = 0; });                  // nProtocol == 0
    MutateAndReject([](uint8_t* p) { std::memset(p + 8, 0, 8); });                        // nNonce == 0
    MutateAndReject([](uint8_t* p) { p[16] = p[17] = p[18] = p[19] = 0; });               // nRules == 0
    MutateAndReject([](uint8_t* p) { std::memset(p + 20, 0, 8); });                       // nSession == 0
    MutateAndReject([](uint8_t* p) { p[28] = p[29] = 0; });                               // nPort == 0
    MutateAndReject([](uint8_t* p) { p[30] = 3; });                                       // nDifficulty > 2
    MutateAndReject([](uint8_t* p) { p[31] = 9; });                                       // nPlayers > nMaxPlayers
    MutateAndReject([](uint8_t* p) { p[32] = 0; });                                       // nMaxPlayers == 0
    MutateAndReject([](uint8_t* p) { p[32] = 9; });                                       // nMaxPlayers > 8
    MutateAndReject([](uint8_t* p) { p[33] = 5; });                                       // nPinDigits invalid
    MutateAndReject([](uint8_t* p) { p[34] = 0x04; });                                    // unknown flag bit

    // Empty host/game name after cleaning is rejected.
    Game tEmptyHost = MakeGame(1, "\xff" "c1\x01", "Diablo II");
    CHECK(!FindTest::EncodeAnswer(1, tEmptyHost, aAns, sizeof aAns, &nAnsLen));
    Game tEmptyGame = MakeGame(1, "Bram", "   \x07");
    CHECK(!FindTest::EncodeAnswer(1, tEmptyGame, aAns, sizeof aAns, &nAnsLen));
    // Invalid PatchSha rejected.
    Game tBadSha = MakeGame(1, "Bram", "Diablo II");
    tBadSha.sPatchSha = "not-a-sha";
    CHECK(!FindTest::EncodeAnswer(1, tBadSha, aAns, sizeof aAns, &nAnsLen));
}

void TestFrozenWireBytes() {
    // Fixed bytes of the frozen 512-byte question and 67-byte answer head.
    uint8_t aWantQ[kSearchBytes]{};
    const uint8_t aQHead[16] = {
        'D', '2', 'P', 'Q',
        0x00, 0x00, 0x00, 0x01,
        0x01, 0x23, 0x45, 0x67, 0x89, 0xAB, 0xCD, 0xEF,
    };
    std::memcpy(aWantQ, aQHead, sizeof aQHead);
    uint8_t aGotQ[kSearchBytes]{};
    FindTest::EncodeQuestion(1, 0x0123456789ABCDEFull, aGotQ);
    CHECK(std::memcmp(aGotQ, aWantQ, sizeof aWantQ) == 0);
    uint32_t nProto = 0;
    uint64_t nNonce = 0;
    CHECK(FindTest::DecodeQuestion(aWantQ, sizeof aWantQ, &nProto, &nNonce));
    CHECK(nProto == 1 && nNonce == 0x0123456789ABCDEFull);

    const uint8_t aWantA[] = {
        'D', '2', 'P', 'A',
        0x00, 0x00, 0x00, 0x01,                          // protocol 1
        0xFE, 0xDC, 0xBA, 0x98, 0x76, 0x54, 0x32, 0x10,  // nonce
        0x00, 0x00, 0x00, 0x01,                          // rules 1
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x2A,  // session 42
        0xA0, 0xB4,                                      // port 41140
        0x02,                                            // difficulty Hell
        0x03,                                            // players 3
        0x08,                                            // max players 8
        0x04,                                            // PIN digits 4
        0x03,                                            // expansion + hardcore
        0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07,
        0x08, 0x09, 0x0A, 0x0B, 0x0C, 0x0D, 0x0E, 0x0F,
        0x10, 0x11, 0x12, 0x13, 0x14, 0x15, 0x16, 0x17,
        0x18, 0x19, 0x1A, 0x1B, 0x1C, 0x1D, 0x1E, 0x1F,  // 32-byte data print
        0x04, 'B', 'r', 'a', 'm',                        // sHost
        0x09, 'D', 'i', 'a', 'b', 'l', 'o', ' ', 'I', 'I',  // sGame
        0x05, '0', '.', '2', '.', '2',                   // sAppVersion
        0x00,                                            // sPatchSha (empty)
    };
    Game tWant;
    tWant.nProtocol = 1;
    tWant.nRules = 1;
    tWant.nSession = 42;
    tWant.nPort = kPort;
    tWant.nDifficulty = 2;
    tWant.nPlayers = 3;
    tWant.nMaxPlayers = 8;
    tWant.nPinDigits = 4;
    tWant.bExpansion = true;
    tWant.bHardcore = true;
    for (size_t i = 0; i < tWant.tData.size(); ++i) {
        tWant.tData[i] = uint8_t(i);
    }
    tWant.sHost = "Bram";
    tWant.sGame = "Diablo II";
    tWant.sAppVersion = "0.2.2";

    uint8_t aGotA[kSearchBytes]{};
    size_t nGotA = 0;
    CHECK(FindTest::EncodeAnswer(0xFEDCBA9876543210ull, tWant, aGotA, sizeof aGotA, &nGotA));
    CHECK(nGotA == sizeof aWantA && std::memcmp(aGotA, aWantA, sizeof aWantA) == 0);

    Game tDec;
    uint64_t nDecNonce = 0;
    CHECK(FindTest::DecodeAnswer(aWantA, sizeof aWantA, &nDecNonce, &tDec));
    CHECK(nDecNonce == 0xFEDCBA9876543210ull && tDec.nProtocol == 1 && tDec.nRules == 1 && tDec.nSession == 42);
    CHECK(tDec.nPort == kPort && tDec.nDifficulty == 2 && tDec.nPlayers == 3 && tDec.nMaxPlayers == 8 && tDec.nPinDigits == 4);
    CHECK(tDec.bExpansion && tDec.bHardcore && tDec.tData == tWant.tData);
    CHECK(tDec.sHost == "Bram" && tDec.sGame == "Diablo II" && tDec.sAppVersion == "0.2.2" && tDec.sPatchSha.empty());
}

void TestFixedFuzzCorpus() {
    const std::vector<std::vector<uint8_t>> aCorpus = {
        {},
        {0},
        {'D', '2', 'P', 'Q'},
        {'D', '2', 'P', 'A'},
        std::vector<uint8_t>(511, 0),
        std::vector<uint8_t>(512, 0),
        std::vector<uint8_t>(512, 0xFF),
        std::vector<uint8_t>(513, 0x41),
        {'D', '2', 'P', 'A', 0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0, 1, 0, 80, 0, 1, 8, 4, 1},
    };
    for (const auto& aIn : aCorpus) {
        uint32_t nProto = 0;
        uint64_t nNonce = 0;
        if (FindTest::DecodeQuestion(aIn.data(), aIn.size(), &nProto, &nNonce)) {
            CHECK(aIn.size() == kSearchBytes && nProto != 0 && nNonce != 0);
        }
        Game tGame;
        if (FindTest::DecodeAnswer(aIn.data(), aIn.size(), &nNonce, &tGame)) {
            CHECK(aIn.size() <= kSearchBytes && nNonce != 0 && tGame.nSession != 0 && tGame.nPort != 0);
            CHECK(IsValidCleanUtf8(tGame.sHost, kMostCharacterName) && !tGame.sHost.empty());
            CHECK(IsValidCleanUtf8(tGame.sGame, kMostGameName) && !tGame.sGame.empty());
        }
        const std::string s = FindTest::CleanName(aIn.data(), aIn.size(), kMostGameName);
        CHECK(IsValidCleanUtf8(s, kMostGameName));
    }
}

void TestFoundUnderTwoSecondsAndLoopback() {
    ClockGuard tGuard;
    FindTest::SetClock(nullptr);  // real wall clock
    SetIfaces({V1Iface()});

    Answerer tAnswerer;
    CHECK(tAnswerer.Start(V0Iface(), [] { return MakeGame(1001, "Maira", "Diablo II", 41142); }));

    Finder tFinder;
    const auto tStart = std::chrono::steady_clock::now();
    CHECK(tFinder.Start() == Finder::Looking);
    std::vector<Game> aGames;
    const bool bFound = WaitFor(1800, [&] {
        aGames = tFinder.List();
        return aGames.size() == 1;
    });
    const auto nElapsedMs = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - tStart).count();
    CHECK(bFound);
    CHECK(nElapsedMs < 2000);
    if (aGames.size() == 1) {
        CHECK(aGames[0].nSession == 1001);
        CHECK(aGames[0].nAddress == Ip4(192, 0, 2, 1));
        CHECK(aGames[0].nPort == 41142);
        CHECK(aGames[0].sHost == "Maira");
        CHECK(aGames[0].sGame == "Diablo II");
        CHECK(aGames[0].nPinDigits == kPinDigits);
    }
    tFinder.Stop();
    tFinder.Stop();  // idempotent
    CHECK(tFinder.Current() == Finder::Off);
    tAnswerer.Stop();
    tAnswerer.Stop();

    // Also verify loopback discovery.
    SetIfaces({LoIface()});
    CHECK(tAnswerer.Start(LoIface(), [] { return MakeGame(1002, "LoHost", "Diablo II", 41143); }));
    CHECK(tFinder.Start() == Finder::Looking);
    const bool bLoFound = WaitFor(1800, [&] {
        aGames = tFinder.List();
        return aGames.size() == 1;
    });
    CHECK(bLoFound);
    if (aGames.size() == 1) {
        CHECK(aGames[0].nSession == 1002 && aGames[0].nAddress == Ip4(127, 0, 0, 1) && aGames[0].nPort == 41143);
    }
    tFinder.Stop();
    tAnswerer.Stop();
}

void TestGatewayDirectAndCadence() {
    ClockGuard tGuard;
    FakeClock tClock;
    tClock.Install();
    SetIfaces({V1Iface()});

    // Listen on 0.0.0.0:kPort with IP_PKTINFO to inspect every destination Finder probes.
    const int nRx = socket(AF_INET, SOCK_DGRAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
    CHECK(nRx >= 0);
    int nOne = 1;
    setsockopt(nRx, IPPROTO_IP, IP_PKTINFO, &nOne, sizeof nOne);
    sockaddr_in tBind{};
    tBind.sin_family = AF_INET;
    tBind.sin_addr.s_addr = htonl(INADDR_ANY);
    tBind.sin_port = htons(kPort);
    CHECK(bind(nRx, reinterpret_cast<const sockaddr*>(&tBind), sizeof tBind) == 0);

    Finder tFinder;
    CHECK(tFinder.Start() == Finder::Looking);

    auto WaitForDests = [&](size_t nMinCount, int nMaxWaitMs) {
        std::vector<uint32_t> aDests;
        const auto tEnd = std::chrono::steady_clock::now() + std::chrono::milliseconds(nMaxWaitMs);
        while (std::chrono::steady_clock::now() < tEnd) {
            pollfd tPfd{nRx, POLLIN, 0};
            if (poll(&tPfd, 1, 20) <= 0) {
                if (aDests.size() >= nMinCount) {
                    break;
                }
                continue;
            }
            for (;;) {
                uint8_t aBuf[kSearchBytes + 16];
                uint8_t aCtrl[256];
                iovec tIov{aBuf, sizeof aBuf};
                sockaddr_in tFrom{};
                msghdr tMsg{};
                tMsg.msg_name = &tFrom;
                tMsg.msg_namelen = sizeof tFrom;
                tMsg.msg_iov = &tIov;
                tMsg.msg_iovlen = 1;
                tMsg.msg_control = aCtrl;
                tMsg.msg_controllen = sizeof aCtrl;
                const ssize_t nGot = recvmsg(nRx, &tMsg, 0);
                if (nGot <= 0) {
                    break;
                }
                uint32_t nProto = 0;
                uint64_t nNonce = 0;
                CHECK(nGot == ssize_t(kSearchBytes));
                CHECK(FindTest::DecodeQuestion(aBuf, size_t(nGot), &nProto, &nNonce));
                uint32_t nDst = 0;
                for (cmsghdr* pC = CMSG_FIRSTHDR(&tMsg); pC; pC = CMSG_NXTHDR(&tMsg, pC)) {
                    if (pC->cmsg_level == IPPROTO_IP && pC->cmsg_type == IP_PKTINFO) {
                        in_pktinfo tPi{};
                        std::memcpy(&tPi, CMSG_DATA(pC), sizeof tPi);
                        nDst = ntohl(tPi.ipi_addr.s_addr);
                    }
                }
                aDests.push_back(nDst);
            }
        }
        return aDests;
    };

    const auto aInitial = WaitForDests(3, 5000);
    auto Has = [](const std::vector<uint32_t>& a, uint32_t nIp) {
        return std::find(a.begin(), a.end(), nIp) != a.end();
    };
    CHECK(Has(aInitial, Ip4(192, 0, 2, 255)));  // subnet broadcast
    CHECK(Has(aInitial, Ip4(192, 0, 2, 1)));    // first address of subnet (hotspot host)
    CHECK(Has(aInitial, Ip4(192, 0, 2, 50)));   // default route gateway

    // Fast phase: every 1 s for 10 s.
    for (int nSec = 1; nSec <= 10; ++nSec) {
        tClock.AdvanceMs(1000);
        const auto aWave = WaitForDests(3, 5000);
        CHECK(aWave.size() >= 3);
    }
    // Slow phase: after 10 s, nothing at +1 s and +2 s, then probe at +3 s.
    tClock.AdvanceMs(1000);
    CHECK(WaitForDests(1, 80).empty());
    tClock.AdvanceMs(1000);
    CHECK(WaitForDests(1, 80).empty());
    tClock.AdvanceMs(1000);
    CHECK(WaitForDests(3, 5000).size() >= 3);

    // Android's apps can't read the route table, so there the system names the gateway.
    RunCmd({"ip", "route", "del", "default"});
    for (const uint32_t nGateway : {0u, Ip4(192, 0, 2, 50)}) {
        tFinder.Stop();
        Interface tNamed = V1Iface();
        tNamed.nGateway = nGateway;
        SetIfaces({tNamed});
        CHECK(tFinder.Start() == Finder::Looking);
        CHECK(Has(WaitForDests(nGateway ? 3 : 2, 5000), Ip4(192, 0, 2, 50)) == (nGateway != 0));
    }
    RunCmd({"ip", "route", "replace", "default", "via", "192.0.2.50", "dev", "v1"});

    tFinder.Stop();
    close(nRx);
}

void TestTenHostsOrderDedupAndLimits() {
    ClockGuard tGuard;
    FakeClock tClock;
    tClock.Install();
    SetIfaces({V1Iface()});

    const int nRx = BindUdp(INADDR_ANY, kPort);
    CHECK(nRx >= 0);

    std::vector<int> aHostSocks;
    for (int i = 11; i <= 25; ++i) {
        const int nFd = BindUdp(Ip4(192, 0, 2, uint8_t(i)), 0);
        CHECK(nFd >= 0);
        aHostSocks.push_back(nFd);
    }

    Finder tFinder;
    CHECK(tFinder.Start() == Finder::Looking);

    // Wait for first question to capture its nonce and sender address.
    sockaddr_in tGuestAddr{};
    uint64_t nNonce = 0;
    const bool bGotQ = WaitFor(5000, [&] {
        uint8_t aBuf[kSearchBytes];
        socklen_t nLen = sizeof tGuestAddr;
        const ssize_t nGot = recvfrom(nRx, aBuf, sizeof aBuf, 0, reinterpret_cast<sockaddr*>(&tGuestAddr), &nLen);
        uint32_t nProto = 0;
        return nGot == ssize_t(kSearchBytes) && FindTest::DecodeQuestion(aBuf, size_t(nGot), &nProto, &nNonce);
    });
    CHECK(bGotQ && nNonce != 0);

    auto SendAns = [&](int nSock, uint64_t nUseNonce, const Game& tGame) {
        uint8_t aOut[kSearchBytes];
        size_t nOut = 0;
        CHECK(FindTest::EncodeAnswer(nUseNonce, tGame, aOut, sizeof aOut, &nOut));
        sendto(nSock, aOut, nOut, 0, reinterpret_cast<const sockaddr*>(&tGuestAddr), sizeof tGuestAddr);
    };

    // Ten hosts answer in order.
    for (int i = 0; i < 10; ++i) {
        SendAns(aHostSocks[size_t(i)], nNonce, MakeGame(uint64_t(2000 + i), "Host" + std::to_string(i), "Diablo II", uint16_t(41140 + i)));
    }
    CHECK(WaitFor(5000, [&] { return tFinder.List().size() == 10; }));
    const auto aInitial = tFinder.List();
    CHECK(aInitial.size() == 10);
    for (int i = 0; i < 10; ++i) {
        CHECK(aInitial[size_t(i)].nSession == uint64_t(2000 + i));
    }

    // Update host 3: order stays steady, players count updates.
    Game tUpd = MakeGame(2003, "Host3", "Diablo II", 41143);
    tUpd.nPlayers = 5;
    SendAns(aHostSocks[3], nNonce, tUpd);
    CHECK(WaitFor(5000, [&] {
        const auto a = tFinder.List();
        return a.size() == 10 && a[3].nPlayers == 5;
    }));

    // Same session from a second address gives two entries; new host 11 appends at the end.
    SendAns(aHostSocks[14], nNonce, MakeGame(2000, "CopyOf0", "Diablo II", 41140));
    SendAns(aHostSocks[10], nNonce, MakeGame(2010, "Host10", "Diablo II", 41150));
    CHECK(WaitFor(5000, [&] { return tFinder.List().size() == 12; }));
    const auto aAfter = tFinder.List();
    CHECK(aAfter.size() == 12);
    CHECK(aAfter[0].nSession == 2000 && aAfter[0].nAddress == Ip4(192, 0, 2, 11) && aAfter[0].sHost == "Host0");
    CHECK(aAfter[10].nSession == 2000 && aAfter[10].nAddress == Ip4(192, 0, 2, 25) && aAfter[10].sHost == "CopyOf0");
    CHECK(aAfter[11].nSession == 2010);

    // Refreshing only the first address keeps its entry updated while the copy stays separate.
    Game tUpd0 = MakeGame(2000, "Host0", "Diablo II", 41140);
    tUpd0.nPlayers = 6;
    SendAns(aHostSocks[0], nNonce, tUpd0);
    CHECK(WaitFor(5000, [&] {
        const auto a = tFinder.List();
        return a.size() == 12 && a[0].nPlayers == 6 && a[10].nPlayers == 2;
    }));

    // Per-address limit (2 per address): 2nd session from host 0 accepted, 3rd dropped.
    SendAns(aHostSocks[0], nNonce, MakeGame(3001, "SecondOnZero", "Diablo II"));
    SendAns(aHostSocks[0], nNonce, MakeGame(3002, "ThirdOnZero", "Diablo II"));
    CHECK(WaitFor(5000, [&] { return tFinder.List().size() == 13; }));
    std::this_thread::sleep_for(std::chrono::milliseconds(30));
    CHECK(tFinder.List().size() == 13);

    // Different protocol host with newer limits (players 16, PIN 6, difficulty 3) is still listed via live UDP.
    uint8_t aNewerWire[kSearchBytes]{};
    size_t nNewerWire = 0;
    Game tOtherProto = MakeGame(3099, "FutureHost", "Diablo II", 41155);
    tOtherProto.nProtocol = kProtocol + 1;
    CHECK(FindTest::EncodeAnswer(nNonce, tOtherProto, aNewerWire, sizeof aNewerWire, &nNewerWire));
    aNewerWire[30] = 3;
    aNewerWire[31] = 16;
    aNewerWire[32] = 16;
    aNewerWire[33] = 6;
    sendto(aHostSocks[12], aNewerWire, nNewerWire, 0, reinterpret_cast<const sockaddr*>(&tGuestAddr), sizeof tGuestAddr);
    CHECK(WaitFor(5000, [&] { return tFinder.List().size() == 14; }));
    const Game tListedNewer = tFinder.List().back();
    CHECK(tListedNewer.nProtocol == kProtocol + 1 && tListedNewer.sHost == "FutureHost");
    CHECK(tListedNewer.nDifficulty == 2 && tListedNewer.nPlayers == kMostPlayers && tListedNewer.nMaxPlayers == kMostPlayers &&
          tListedNewer.nPinDigits == kPinDigits);

    // Right number, but from an address outside the subnet: not listed.
    RunCmd({"ip", "addr", "replace", "203.0.113.9/32", "dev", "lo"});
    const int nPublic = BindUdp(Ip4(203, 0, 113, 9), 0);
    CHECK(nPublic >= 0);
    SendAns(nPublic, nNonce, MakeGame(4000, "Outside", "Diablo II"));
    std::this_thread::sleep_for(std::chrono::milliseconds(30));
    CHECK(tFinder.List().size() == 14);
    close(nPublic);
    RunCmd({"ip", "addr", "del", "203.0.113.9/32", "dev", "lo"});

    // Unknown nonce rejected.
    SendAns(aHostSocks[11], nNonce ^ 1ull, MakeGame(4001, "WrongNonce", "Diablo II"));
    std::this_thread::sleep_for(std::chrono::milliseconds(30));
    CHECK(tFinder.List().size() == 14);

    // Refresh only the real session 2000 at +5 s; at +9 s the copy expires while the real one survives.
    tClock.AdvanceMs(5000);
    tUpd0.nPlayers = 7;
    SendAns(aHostSocks[0], nNonce, tUpd0);
    CHECK(WaitFor(5000, [&] {
        const auto a = tFinder.List();
        return !a.empty() && a[0].nSession == 2000 && a[0].nPlayers == 7;
    }));
    tClock.AdvanceMs(4000);
    CHECK(WaitFor(5000, [&] { return tFinder.List().size() == 1; }));
    const auto aSurvivor = tFinder.List();
    CHECK(aSurvivor.size() == 1 && aSurvivor[0].nSession == 2000 && aSurvivor[0].nAddress == Ip4(192, 0, 2, 11) &&
          aSurvivor[0].nPlayers == 7);

    // Nonce expires after kAnswerValidFor (10 s): at +11 s total, old nonce is rejected and survivor expires.
    tClock.AdvanceMs(9000);
    CHECK(WaitFor(5000, [&] { return tFinder.List().empty(); }));
    SendAns(aHostSocks[11], nNonce, MakeGame(4002, "StaleNonce", "Diablo II"));
    std::this_thread::sleep_for(std::chrono::milliseconds(30));
    CHECK(tFinder.List().empty());

    tFinder.Stop();
    for (int nFd : aHostSocks) {
        close(nFd);
    }
    close(nRx);
}

void TestHostEndsEightSeconds() {
    ClockGuard tGuard;
    FakeClock tClock;
    tClock.Install();
    SetIfaces({V1Iface()});

    Answerer tAnswerer;
    CHECK(tAnswerer.Start(V0Iface(), [] { return MakeGame(5001, "GoingAway", "Diablo II"); }) == kPort);
    Finder tFinder;
    CHECK(tFinder.Start() == Finder::Looking);
    CHECK(WaitFor(5000, [&] { return tFinder.List().size() == 1; }));

    tAnswerer.Stop();
    tClock.AdvanceMs(7000);
    std::this_thread::sleep_for(std::chrono::milliseconds(30));
    CHECK(tFinder.List().size() == 1);

    tClock.AdvanceMs(1000);
    CHECK(WaitFor(5000, [&] { return tFinder.List().empty(); }));
    tFinder.Stop();
}

void TestInterfaceGoesAndComes() {
    ClockGuard tGuard;
    FakeClock tClock;
    tClock.Install();
    SetIfaces({});

    Answerer tAnswerer;
    CHECK(tAnswerer.Start(V0Iface(), [] { return MakeGame(6001, "ComeBack", "Diablo II"); }));

    Finder tFinder;
    tFinder.Start();
    CHECK(WaitFor(5000, [&] { return tFinder.Current() == Finder::NoWifi; }));
    CHECK(tFinder.List().empty());

    // Interface appears -> found after 2 s check.
    SetIfaces({V1Iface()});
    tClock.AdvanceMs(2000);
    CHECK(WaitFor(5000, [&] { return tFinder.Current() == Finder::Looking && tFinder.List().size() == 1; }));

    // Interface goes away -> NoWifi and empty list.
    SetIfaces({});
    tClock.AdvanceMs(2000);
    CHECK(WaitFor(5000, [&] { return tFinder.Current() == Finder::NoWifi && tFinder.List().empty(); }));

    // Interface returns -> Looking and found again.
    SetIfaces({V1Iface()});
    tClock.AdvanceMs(2000);
    CHECK(WaitFor(5000, [&] { return tFinder.Current() == Finder::Looking && tFinder.List().size() == 1; }));

    // Another address on the same interface: the questions come from it.
    tAnswerer.Stop();
    const int nRx = BindUdp(INADDR_ANY, kPort);
    CHECK(nRx >= 0);
    RunCmd({"ip", "addr", "replace", "192.0.2.3/24", "broadcast", "192.0.2.255", "dev", "v1"});
    Interface tMoved = V1Iface();
    tMoved.nAddress = Ip4(192, 0, 2, 3);
    SetIfaces({tMoved});
    tClock.AdvanceMs(3000);
    CHECK(WaitFor(5000, [&] {
        uint8_t aBuf[kSearchBytes];
        sockaddr_in tFrom{};
        socklen_t nLen = sizeof tFrom;
        return recvfrom(nRx, aBuf, sizeof aBuf, 0, reinterpret_cast<sockaddr*>(&tFrom), &nLen) > 0 && ntohl(tFrom.sin_addr.s_addr) == tMoved.nAddress;
    }));
    close(nRx);
    tFinder.Stop();
}

void TestPortTakenAndSubnetAndShortQuestion() {
    ClockGuard tGuard;
    FakeClock tClock;
    tClock.Install();

    const int nBlocker = BindUdp(INADDR_ANY, kPort);
    CHECK(nBlocker >= 0);
    Answerer tAnswerer;
    CHECK(tAnswerer.Start(V0Iface(), [] { return MakeGame(7001, "Blocked", "Diablo II"); }) == 0);
    const int nOtherBlocker = BindUdp(INADDR_ANY, 41149);
    CHECK(nOtherBlocker >= 0);
    CHECK(tAnswerer.Start(V0Iface(), [] { return MakeGame(7001, "BothBlocked", "Diablo II", 41149); }, 41149) == 0);
    close(nOtherBlocker);
    CHECK(tAnswerer.Start(V0Iface(), [] { return MakeGame(7001, "FallbackPort", "Diablo II", 41149); }, 41149) == 41149);
    tAnswerer.Stop();
    close(nBlocker);

    CHECK(tAnswerer.Start(V0Iface(), [] { return MakeGame(7001, "OpenNow", "Diablo II", 41149); }, 41149) == kPort);

    // Question of 511 bytes and 513 bytes get NO reply.
    const int nClient = BindUdp(Ip4(192, 0, 2, 2), 0);
    CHECK(nClient >= 0);
    uint8_t aQ[kSearchBytes + 1]{};
    FindTest::EncodeQuestion(kProtocol, 0xABCD1234ull, aQ);
    sockaddr_in tDst{};
    tDst.sin_family = AF_INET;
    tDst.sin_addr.s_addr = htonl(Ip4(192, 0, 2, 1));
    tDst.sin_port = htons(kPort);
    CHECK(sendto(nClient, aQ, kSearchBytes - 1, 0, reinterpret_cast<const sockaddr*>(&tDst), sizeof tDst) == ssize_t(kSearchBytes - 1));
    pollfd tPfd{nClient, POLLIN, 0};
    CHECK(poll(&tPfd, 1, 60) == 0);
    CHECK(sendto(nClient, aQ, kSearchBytes + 1, 0, reinterpret_cast<const sockaddr*>(&tDst), sizeof tDst) == ssize_t(kSearchBytes + 1));
    CHECK(poll(&tPfd, 1, 60) == 0);

    // Nor does a question to another address of this phone.
    tDst.sin_addr.s_addr = htonl(Ip4(192, 0, 2, 11));
    CHECK(sendto(nClient, aQ, kSearchBytes, 0, reinterpret_cast<const sockaddr*>(&tDst), sizeof tDst) == ssize_t(kSearchBytes));
    CHECK(poll(&tPfd, 1, 60) == 0);
    tDst.sin_addr.s_addr = htonl(Ip4(192, 0, 2, 1));

    // Question from outside subnet (198.51.100.2 -> 192.0.2.1/24) gets NO reply.
    const int nOutside = BindUdp(Ip4(198, 51, 100, 2), 0);
    CHECK(nOutside >= 0);
    CHECK(sendto(nOutside, aQ, kSearchBytes, 0, reinterpret_cast<const sockaddr*>(&tDst), sizeof tDst) == ssize_t(kSearchBytes));
    pollfd tOutPfd{nOutside, POLLIN, 0};
    CHECK(poll(&tOutPfd, 1, 60) == 0);

    // Valid 512-byte question from inside subnet gets a reply <= 512 bytes.
    CHECK(sendto(nClient, aQ, kSearchBytes, 0, reinterpret_cast<const sockaddr*>(&tDst), sizeof tDst) == ssize_t(kSearchBytes));
    CHECK(poll(&tPfd, 1, 5000) > 0);
    uint8_t aReply[kSearchBytes + 16];
    const ssize_t nGot = recvfrom(nClient, aReply, sizeof aReply, 0, nullptr, nullptr);
    CHECK(nGot > 0 && nGot <= ssize_t(kSearchBytes));
    uint64_t nReplyNonce = 0;
    Game tGotGame;
    CHECK(FindTest::DecodeAnswer(aReply, size_t(nGot), &nReplyNonce, &tGotGame));
    CHECK(nReplyNonce == 0xABCD1234ull && tGotGame.nPort == 41149 && tGotGame.sHost == "OpenNow");

    close(nOutside);
    close(nClient);
    tAnswerer.Stop();
}

// The hotspot goes off and on with the same name and address: the running answerer goes on. And an error on its socket doesn't keep it busy.
void TestInterfaceMadeAnewAndSocketError() {
    ClockGuard tGuard;
    FindTest::SetClock(nullptr);
    RunCmd({"ip", "link", "add", "vp2", "type", "veth", "peer", "name", "vp3"});
    auto Up = [] {
        RunCmd({"ip", "addr", "add", "203.0.113.1/24", "broadcast", "203.0.113.255", "dev", "vp2"});
        RunCmd({"ip", "addr", "add", "203.0.113.2/24", "broadcast", "203.0.113.255", "dev", "vp3"});
        RunCmd({"ip", "link", "set", "vp2", "up"});
        RunCmd({"ip", "link", "set", "vp3", "up"});
    };
    Up();
    Answerer tAnswerer;
    CHECK(tAnswerer.Start({"vp2", Ip4(203, 0, 113, 1), Ip4(255, 255, 255, 0), false, 0}, [] { return MakeGame(7100, "Hotspot", "Diablo II"); }));
    const unsigned nBefore = if_nametoindex("vp2");
    RunCmd({"ip", "link", "del", "vp2"});
    RunCmd({"ip", "link", "add", "vp2", "type", "veth", "peer", "name", "vp3"});
    Up();
    CHECK(if_nametoindex("vp2") != nBefore);
    SetIfaces({{"vp3", Ip4(203, 0, 113, 2), Ip4(255, 255, 255, 0), false, 0}});
    Finder tFinder;
    tFinder.Start();
    CHECK(WaitFor(8000, [&] { return tFinder.List().size() == 1; }));
    tFinder.Stop();

    if (RunCmd({"sh", "-c", "ss -K -u -a 'sport = :41140' | grep -q 41140"})) {
        auto Used = [] {
            timespec t{};
            clock_gettime(CLOCK_PROCESS_CPUTIME_ID, &t);
            return double(t.tv_sec) + double(t.tv_nsec) / 1e9;
        };
        const double nStart = Used();
        std::this_thread::sleep_for(std::chrono::milliseconds(1000));
        CHECK(Used() - nStart < 0.1);
    } else {
        std::printf("skipped: this kernel can't end sockets\n");
    }
    tAnswerer.Stop();
    RunCmd({"ip", "link", "del", "vp2"});
}

// A question that comes in on another interface isn't answered, though its sender and destination fit.
void TestOtherInterface() {
    ClockGuard tGuard;
    FindTest::SetClock(nullptr);
    std::atomic<int> nAnswered{0};
    Answerer tAnswerer;
    CHECK(tAnswerer.Start(V0Iface(), [&] {
        nAnswered++;
        return MakeGame(7200, "OneNet", "Diablo II");
    }) == kPort);
    auto AskOn = [](const char* szDevice) {
        const int nFd = BindUdp(Ip4(192, 0, 2, 2), 0);
        const int nOne = 1;
        CHECK(setsockopt(nFd, SOL_SOCKET, SO_BROADCAST, &nOne, sizeof nOne) == 0);
        CHECK(setsockopt(nFd, SOL_SOCKET, SO_BINDTODEVICE, szDevice, socklen_t(std::strlen(szDevice))) == 0);
        uint8_t aQ[kSearchBytes];
        FindTest::EncodeQuestion(kProtocol, 77, aQ);
        sockaddr_in tTo{};
        tTo.sin_family = AF_INET;
        tTo.sin_addr.s_addr = INADDR_BROADCAST;
        tTo.sin_port = htons(kPort);
        CHECK(sendto(nFd, aQ, sizeof aQ, 0, reinterpret_cast<const sockaddr*>(&tTo), sizeof tTo) == ssize_t(sizeof aQ));
        return nFd;  // hears only what comes in on szDevice
    };
    // As on Android with mobile data preferred: an answer not tied to the question's interface goes nowhere.
    CHECK(RunCmd({"ip", "rule", "add", "pref", "50", "oif", "v0", "lookup", "main"}));
    CHECK(RunCmd({"ip", "rule", "add", "pref", "60", "iif", "lo", "from", "192.0.2.1", "to", "192.0.2.2", "blackhole"}));
    CHECK(RunCmd({"ip", "rule", "add", "pref", "100", "lookup", "local"}) && RunCmd({"ip", "rule", "del", "pref", "0"}));
    const int nWrong = AskOn("v3");  // arrives on v2
    const int nRight = AskOn("v1");  // arrives on v0, after it
    CHECK(WaitFor(5000, [&] { return nAnswered.load() > 0; }));
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
    CHECK(nAnswered.load() == 1);
    pollfd tPfd{nRight, POLLIN, 0};
    CHECK(poll(&tPfd, 1, 5000) > 0);
    close(nWrong);
    close(nRight);
    CHECK(RunCmd({"ip", "rule", "add", "pref", "0", "lookup", "local"}));
    for (const char* szRule : {"50", "60", "100"}) {
        CHECK(RunCmd({"ip", "rule", "del", "pref", szRule}));
    }
    tAnswerer.Stop();
}

void TestAskAddress() {
    ClockGuard tGuard;
    FakeClock tClock;
    tClock.Install();
    SetIfaces({PrivGuestIface()});

    // Check private range parser boundaries directly (constructed from integers, no private IP literals).
    CHECK(FindTest::IsPrivateIpv4(Ip4(10, 0, 0, 1)));
    CHECK(FindTest::IsPrivateIpv4(Ip4(10, 255, 255, 254)));
    CHECK(!FindTest::IsPrivateIpv4(Ip4(9, 255, 255, 255)));
    CHECK(!FindTest::IsPrivateIpv4(Ip4(11, 0, 0, 0)));
    CHECK(FindTest::IsPrivateIpv4(Ip4(172, 16, 0, 1)));
    CHECK(FindTest::IsPrivateIpv4(Ip4(172, 31, 255, 254)));
    CHECK(!FindTest::IsPrivateIpv4(Ip4(172, 15, 255, 255)));
    CHECK(!FindTest::IsPrivateIpv4(Ip4(172, 32, 0, 0)));
    CHECK(FindTest::IsPrivateIpv4(Ip4(192, 168, 0, 200)));
    CHECK(FindTest::IsPrivateIpv4(Ip4(192, 168, 255, 254)));
    CHECK(!FindTest::IsPrivateIpv4(Ip4(192, 167, 255, 255)));
    CHECK(!FindTest::IsPrivateIpv4(Ip4(192, 169, 0, 0)));
    CHECK(FindTest::IsPrivateIpv4(Ip4(169, 254, 1, 2)));
    CHECK(!FindTest::IsPrivateIpv4(Ip4(169, 253, 1, 2)));
    CHECK(FindTest::IsPrivateIpv4(Ip4(100, 64, 0, 1)));
    CHECK(FindTest::IsPrivateIpv4(Ip4(100, 127, 255, 254)));
    CHECK(!FindTest::IsPrivateIpv4(Ip4(100, 63, 255, 255)));
    CHECK(!FindTest::IsPrivateIpv4(Ip4(100, 128, 0, 0)));
    CHECK(!FindTest::IsPrivateIpv4(Ip4(192, 0, 2, 1)));
    CHECK(!FindTest::IsPrivateIpv4(Ip4(127, 0, 0, 1)));
    CHECK(!FindTest::IsPrivateIpv4(Ip4(192, 0, 2, 1)));

    Finder tFinder;
    CHECK(tFinder.Start() == Finder::Looking);
    Verdict eVerdict = Verdict::Failed;
    Game tGame;
    CHECK(!tFinder.Asked(&eVerdict, &tGame));

    // Non-local and malformed inputs return NotLocal immediately.
    const std::vector<std::string> aBad = {
        "", "host", "192.0.2.1", "127.0.0.1", IpStr(192, 0, 2, 1), "0.0.0.0", "255.255.255.255",
        IpStr(10, 42, 0, 1) + ":0", IpStr(10, 42, 0, 1) + ":65536", IpStr(10, 42, 0, 1) + ":abc",
        "0" + IpStr(10, 42, 0, 1), IpStr(10, 42, 0, 1) + ":1:2",
        IpStr(10, 42, 0, 1) + std::string("\0x", 2),
    };
    for (const std::string& sAddr : aBad) {
        tFinder.Ask(sAddr);
        eVerdict = Verdict::Failed;
        CHECK(tFinder.Asked(&eVerdict, &tGame) && eVerdict == Verdict::NotLocal);
    }

    // TCP on another port (41199) while UDP kPort is free: Ask without port and Ask with :41199 both Welcome; wrong port is Silent.
    Answerer tAnswerer;
    CHECK(tAnswerer.Start(PrivHostIface(), [] { return MakeGame(8001, "DirectHost", "Diablo II", 41199); }, 41199) == kPort);

    tFinder.Ask(IpStr(10, 42, 0, 1));
    CHECK(WaitFor(5000, [&] { return tFinder.Asked(&eVerdict, &tGame); }));
    CHECK(eVerdict == Verdict::Welcome && tGame.nSession == 8001 && tGame.nPort == 41199 && tGame.nAddress == Ip4(10, 42, 0, 1));

    tFinder.Ask(IpStr(10, 42, 0, 1) + ":41199");
    CHECK(WaitFor(5000, [&] { return tFinder.Asked(&eVerdict, &tGame); }));
    CHECK(eVerdict == Verdict::Welcome && tGame.nPort == 41199);

    // Without a port again: the one typed before counts no more.
    tClock.AdvanceMs(1000);  // the host answers an address five times a second, and the search asks too
    tFinder.Ask(IpStr(10, 42, 0, 1) + ":41198");
    CHECK(!tFinder.Asked(&eVerdict, &tGame));
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
    tFinder.Ask(IpStr(10, 42, 0, 1));
    CHECK(WaitFor(5000, [&] { return tFinder.Asked(&eVerdict, &tGame); }) && eVerdict == Verdict::Welcome);

    auto AdvanceUntilAsked = [&](Verdict* peV, Game* ptG) {
        return WaitFor(5000, [&] {
            if (tFinder.Asked(peV, ptG)) {
                return true;
            }
            tClock.AdvanceMs(1000);
            return false;
        });
    };

    tFinder.Ask(IpStr(10, 42, 0, 1) + ":41140");
    CHECK(AdvanceUntilAsked(&eVerdict, &tGame) && eVerdict == Verdict::Silent);
    tAnswerer.Stop();

    // UDP kPort taken, nOther (41199) free: Answerer binds 41199; Ask "addr:41199" is Welcome, Ask with a third port is Silent.
    const int nPortBlocker = BindUdp(INADDR_ANY, kPort);
    CHECK(nPortBlocker >= 0);
    CHECK(tAnswerer.Start(PrivHostIface(), [] { return MakeGame(8005, "FallbackHost", "Diablo II", 41199); }, 41199) == 41199);
    tFinder.Ask(IpStr(10, 42, 0, 1) + ":41199");
    CHECK(WaitFor(5000, [&] { return tFinder.Asked(&eVerdict, &tGame); }));
    CHECK(eVerdict == Verdict::Welcome && tGame.nSession == 8005 && tGame.nPort == 41199 && tGame.nAddress == Ip4(10, 42, 0, 1));

    tFinder.Ask(IpStr(10, 42, 0, 1) + ":41198");
    CHECK(AdvanceUntilAsked(&eVerdict, &tGame) && eVerdict == Verdict::Silent);
    tAnswerer.Stop();
    close(nPortBlocker);

    // Silent host: exactly 5 questions within 5 s, then Silent.
    const int nRx = BindUdp(INADDR_ANY, kPort);
    CHECK(nRx >= 0);
    int nAskCount = 0;
    auto DrainAsks = [&](int nWaitMs) {
        const auto tEnd = std::chrono::steady_clock::now() + std::chrono::milliseconds(nWaitMs);
        while (std::chrono::steady_clock::now() < tEnd) {
            pollfd tPfd{nRx, POLLIN, 0};
            if (poll(&tPfd, 1, 10) <= 0) {
                continue;
            }
            uint8_t aBuf[kSearchBytes];
            sockaddr_in tFrom{};
            socklen_t nLen = sizeof tFrom;
            if (recvfrom(nRx, aBuf, sizeof aBuf, 0, reinterpret_cast<sockaddr*>(&tFrom), &nLen) == ssize_t(kSearchBytes)) {
                nAskCount++;
            }
        }
    };
    // Drain any initial broadcast probes first.
    DrainAsks(40);
    nAskCount = 0;

    // Ask a silent address on another private subnet so broadcast probes don't hit it, or count via IP_PKTINFO.
    close(nRx);
    const int nSilentRx = socket(AF_INET, SOCK_DGRAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
    CHECK(nSilentRx >= 0);
    int nOne = 1;
    setsockopt(nSilentRx, IPPROTO_IP, IP_PKTINFO, &nOne, sizeof nOne);
    sockaddr_in tB{};
    tB.sin_family = AF_INET;
    tB.sin_addr.s_addr = htonl(INADDR_ANY);
    tB.sin_port = htons(kPort);
    CHECK(bind(nSilentRx, reinterpret_cast<const sockaddr*>(&tB), sizeof tB) == 0);

    // Add a silent private address to vp0 so kernel delivers unicast packets for it to nSilentRx.
    RunCmd({"ip", "addr", "replace", IpStr(10, 42, 0, 99) + "/24", "dev", "vp0"});
    const uint32_t nSilentIp = Ip4(10, 42, 0, 99);
    uint64_t nLastNonce = 0;
    sockaddr_in tAsker{};
    auto WaitForSilentAsk = [&](int nWantTotal, int nMaxWaitMs) {
        const auto tEnd = std::chrono::steady_clock::now() + std::chrono::milliseconds(nMaxWaitMs);
        while (std::chrono::steady_clock::now() < tEnd) {
            pollfd tPfd{nSilentRx, POLLIN, 0};
            if (poll(&tPfd, 1, 20) <= 0) {
                if (nAskCount >= nWantTotal) {
                    return true;
                }
                continue;
            }
            for (;;) {
                uint8_t aBuf[kSearchBytes];
                uint8_t aCtrl[256];
                iovec tIov{aBuf, sizeof aBuf};
                sockaddr_in tFrom{};
                msghdr tMsg{};
                tMsg.msg_name = &tFrom;
                tMsg.msg_namelen = sizeof tFrom;
                tMsg.msg_iov = &tIov;
                tMsg.msg_iovlen = 1;
                tMsg.msg_control = aCtrl;
                tMsg.msg_controllen = sizeof aCtrl;
                const ssize_t nGot = recvmsg(nSilentRx, &tMsg, 0);
                if (nGot <= 0) {
                    break;
                }
                if (nGot == ssize_t(kSearchBytes)) {
                    for (cmsghdr* pC = CMSG_FIRSTHDR(&tMsg); pC; pC = CMSG_NXTHDR(&tMsg, pC)) {
                        if (pC->cmsg_level == IPPROTO_IP && pC->cmsg_type == IP_PKTINFO) {
                            in_pktinfo tPi{};
                            std::memcpy(&tPi, CMSG_DATA(pC), sizeof tPi);
                            if (ntohl(tPi.ipi_addr.s_addr) == nSilentIp) {
                                nAskCount++;
                                uint32_t nProto = 0;
                                FindTest::DecodeQuestion(aBuf, sizeof aBuf, &nProto, &nLastNonce);
                                tAsker = tFrom;
                            }
                        }
                    }
                }
            }
            if (nAskCount >= nWantTotal) {
                return true;
            }
        }
        return nAskCount >= nWantTotal;
    };

    // Time in the background doesn't count: after it the five questions begin anew.
    tFinder.Ask(IpStr(10, 42, 0, 99));
    CHECK(WaitForSilentAsk(1, 5000));
    const int nNone = g_nHoldNone.load();
    tFinder.Pause();
    CHECK(WaitFor(5000, [&] { return g_nHoldNone.load() == nNone + 1; }));
    tClock.AdvanceMs(6000);
    nAskCount = 0;
    tFinder.Resume();
    CHECK(WaitForSilentAsk(1, 5000));
    for (int nSec = 1; nSec <= 4; ++nSec) {
        CHECK(!tFinder.Asked(&eVerdict, &tGame));
        tClock.AdvanceMs(1000);
        CHECK(WaitForSilentAsk(nSec + 1, 5000));
    }
    CHECK(nAskCount == kAsksPerAddress);
    // The right number, but from another address than the asked one: no answer.
    CHECK(nLastNonce != 0);
    const int nOther = BindUdp(Ip4(10, 42, 0, 1), 0);
    CHECK(nOther >= 0);
    uint8_t aOut[kSearchBytes];
    size_t nOut = 0;
    CHECK(FindTest::EncodeAnswer(nLastNonce, MakeGame(8002, "Other", "Diablo II"), aOut, sizeof aOut, &nOut));
    CHECK(sendto(nOther, aOut, nOut, 0, reinterpret_cast<const sockaddr*>(&tAsker), sizeof tAsker) == ssize_t(nOut));
    close(nOther);
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
    CHECK(!tFinder.Asked(&eVerdict, &tGame));
    tClock.AdvanceMs(1000);
    CHECK(WaitFor(5000, [&] { return tFinder.Asked(&eVerdict, &tGame); }));
    CHECK(eVerdict == Verdict::Silent);

    // Without Wi-Fi the player reads that, not that nobody answers.
    SetIfaces({});
    tClock.AdvanceMs(2000);
    CHECK(WaitFor(5000, [&] { return tFinder.Current() == Finder::NoWifi; }));
    tFinder.Ask(IpStr(10, 42, 0, 99));
    CHECK(AdvanceUntilAsked(&eVerdict, &tGame) && eVerdict == Verdict::NoWifi);

    close(nSilentRx);
    tFinder.Stop();
}

void TestFloodTenThousand() {
    ClockGuard tGuard;
    FakeClock tClock;
    tClock.Install();
    SetIfaces({V1Iface()});

    // Part 1: 10,000 forged questions to Answerer -> at most 20 answers in one second.
    Answerer tAnswerer;
    CHECK(tAnswerer.Start(V0Iface(), [] { return MakeGame(9001, "RateHost", "Diablo II"); }));
    std::vector<int> aFlooders;
    for (int i = 11; i <= 30; ++i) {
        RunCmd({"ip", "addr", "replace", IpStr(192, 0, 2, uint8_t(i + 100)) + "/24", "broadcast", "192.0.2.255", "dev", "v1"});
        aFlooders.push_back(BindUdp(Ip4(192, 0, 2, uint8_t(i + 100)), 0));
        CHECK(aFlooders.back() >= 0);
    }
    sockaddr_in tHostDst{};
    tHostDst.sin_family = AF_INET;
    tHostDst.sin_addr.s_addr = htonl(Ip4(192, 0, 2, 1));
    tHostDst.sin_port = htons(kPort);

    uint8_t aQ[kSearchBytes]{};
    const size_t nRssBeforeQ = ReadRssPages();
    // One flooder alone gets kSearchAnswersPerAddress, all together kSearchAnswersPerSecond.
    auto Flood = [&](int nQuestions, size_t nFrom, int nExpect) {
        int nReplies = 0;
        auto Drain = [&] {
            uint8_t aBuf[kSearchBytes + 16];
            for (int nFd : aFlooders) {
                while (recv(nFd, aBuf, sizeof aBuf, 0) > 0) {
                    nReplies++;
                }
            }
        };
        for (int i = 0; i < nQuestions; ++i) {
            FindTest::EncodeQuestion(kProtocol, uint64_t(i + 1), aQ);
            sendto(aFlooders[size_t(i) % nFrom], aQ, kSearchBytes, 0, reinterpret_cast<const sockaddr*>(&tHostDst), sizeof tHostDst);
            if ((i & 63) == 63) {
                Drain();
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            }
        }
        WaitFor(5000, [&] {
            Drain();
            return nReplies >= nExpect;
        });
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
        Drain();
        return nReplies;
    };
    CHECK(Flood(1000, 1, kSearchAnswersPerAddress) == kSearchAnswersPerAddress);
    tClock.AdvanceMs(1000);
    CHECK(Flood(10000, aFlooders.size(), kSearchAnswersPerSecond) == kSearchAnswersPerSecond);
    const size_t nRssAfterQ = ReadRssPages();
    CHECK(nRssAfterQ <= nRssBeforeQ + kMaxFloodRssPages);
    tClock.AdvanceMs(1000);  // a fresh second
    CHECK(Flood(200, aFlooders.size(), kSearchAnswersPerSecond) == kSearchAnswersPerSecond);
    for (int nFd : aFlooders) {
        close(nFd);
    }
    tAnswerer.Stop();

    // Part 2: 10,000 forged answers to Finder -> list capped at kMostGames (32) and 2/address, no memory growth.
    const int nRx = BindUdp(INADDR_ANY, kPort);
    CHECK(nRx >= 0);
    std::vector<int> aSocks;
    for (int i = 11; i <= 30; ++i) {
        const int nFd = BindUdp(Ip4(192, 0, 2, uint8_t(i)), 0);
        CHECK(nFd >= 0);
        aSocks.push_back(nFd);
    }

    Finder tFinder;
    CHECK(tFinder.Start() == Finder::Looking);
    sockaddr_in tGuest{};
    uint64_t nNonce = 0;
    CHECK(WaitFor(5000, [&] {
        uint8_t aBuf[kSearchBytes];
        socklen_t nLen = sizeof tGuest;
        uint32_t nProto = 0;
        return recvfrom(nRx, aBuf, sizeof aBuf, 0, reinterpret_cast<sockaddr*>(&tGuest), &nLen) == ssize_t(kSearchBytes) &&
               FindTest::DecodeQuestion(aBuf, kSearchBytes, &nProto, &nNonce);
    }));

    uint8_t aValidTpl[kSearchBytes]{};
    size_t nValidTplLen = 0;
    CHECK(FindTest::EncodeAnswer(nNonce, MakeGame(100000, "FloodHost", "Diablo II"), aValidTpl, kSearchBytes, &nValidTplLen));
    uint8_t aOverTpl[kSearchBytes + 64]{};
    std::memset(aOverTpl, 'Z', sizeof aOverTpl);
    uint8_t aBadTpl[80]{};
    aBadTpl[0] = 'D';
    aBadTpl[1] = '2';
    aBadTpl[2] = 'P';
    aBadTpl[3] = 'A';

    const size_t nHeapBeforeA = mallinfo2().uordblks;
    const size_t nRssBeforeA = ReadRssPages();
    for (int i = 0; i < 10000; ++i) {
        const int nSock = aSocks[(size_t(i) / 5) % aSocks.size()];
        if (i % 5 == 0) {
            // Patch nSession (bytes 20..27) in place so the test itself does zero heap allocations.
            const uint64_t nSess = uint64_t(100000 + i);
            for (int b = 0; b < 8; ++b) {
                aValidTpl[20 + b] = uint8_t(nSess >> (56 - b * 8));
            }
            for (int b = 0; b < 8; ++b) {
                aValidTpl[8 + b] = uint8_t(nNonce >> (56 - b * 8));
            }
            sendto(nSock, aValidTpl, nValidTplLen, 0, reinterpret_cast<const sockaddr*>(&tGuest), sizeof tGuest);
        } else if (i % 5 == 1) {
            const uint64_t nBadNonce = nNonce ^ uint64_t(i + 1);
            for (int b = 0; b < 8; ++b) {
                aValidTpl[8 + b] = uint8_t(nBadNonce >> (56 - b * 8));
            }
            sendto(nSock, aValidTpl, nValidTplLen, 0, reinterpret_cast<const sockaddr*>(&tGuest), sizeof tGuest);
        } else if (i % 5 == 2) {
            sendto(nSock, aOverTpl, sizeof aOverTpl, 0, reinterpret_cast<const sockaddr*>(&tGuest), sizeof tGuest);
        } else {
            aBadTpl[4] = uint8_t(i);
            sendto(nSock, aBadTpl, size_t(16 + (i % 64)), 0, reinterpret_cast<const sockaddr*>(&tGuest), sizeof tGuest);
        }
        if ((i & 255) == 255) {
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
    }
    CHECK(WaitFor(5000, [&] { return tFinder.List().size() == size_t(kMostGames); }));
    const auto aFinal = tFinder.List();
    CHECK(aFinal.size() == size_t(kMostGames));
    // Verify at most kMostGamesPerAddress per IP.
    for (const Game& tG : aFinal) {
        const int nSameIp = int(std::count_if(aFinal.begin(), aFinal.end(), [&](const Game& tX) { return tX.nAddress == tG.nAddress; }));
        CHECK(nSameIp <= kMostGamesPerAddress);
    }
    const size_t nRssAfterA = ReadRssPages();
    const size_t nHeapAfterA = mallinfo2().uordblks;
    CHECK(nRssAfterA <= nRssBeforeA + kMaxFloodRssPages);
    CHECK(nHeapAfterA <= nHeapBeforeA + 65536);

    tFinder.Stop();
    for (int nFd : aSocks) {
        close(nFd);
    }
    close(nRx);
}

void TestPauseAndResume() {
    ClockGuard tGuard;
    FakeClock tClock;
    tClock.Install();
    SetIfaces({V1Iface()});

    const int nLook0 = g_nHoldLooking.load();
    const int nNone0 = g_nHoldNone.load();

    // Stopped Finder ignores Pause and Resume.
    Finder tFinder;
    CHECK(tFinder.Current() == Finder::Off);
    tFinder.Pause();
    tFinder.Resume();
    CHECK(tFinder.Current() == Finder::Off);
    CHECK(g_nHoldLooking.load() == nLook0 && g_nHoldNone.load() == nNone0);

    // Pause while stopped must not leave the next Start paused.
    tFinder.Pause();
    const int nRx = BindUdp(INADDR_ANY, kPort);
    CHECK(nRx >= 0);

    auto WaitForQuestion = [&](int nMaxWaitMs) {
        const auto tEnd = std::chrono::steady_clock::now() + std::chrono::milliseconds(nMaxWaitMs);
        while (std::chrono::steady_clock::now() < tEnd) {
            pollfd tPfd{nRx, POLLIN, 0};
            if (poll(&tPfd, 1, 20) <= 0) {
                continue;
            }
            uint8_t aBuf[kSearchBytes];
            int nCount = 0;
            while (recvfrom(nRx, aBuf, sizeof aBuf, 0, nullptr, nullptr) == ssize_t(kSearchBytes)) {
                nCount++;
            }
            if (nCount > 0) {
                return nCount;
            }
        }
        return 0;
    };

    auto OpenFiles = [] {
        int n = 0;
        for (int i = 0; i < 256; ++i) {
            n += fcntl(i, F_GETFD) >= 0;
        }
        return n;
    };
    const int nFiles = OpenFiles();
    CHECK(tFinder.Start() == Finder::Looking);
    CHECK(WaitForQuestion(5000) > 0);
    tFinder.Stop();
    CHECK(OpenFiles() == nFiles);
    CHECK(tFinder.Start() == Finder::Looking);
    CHECK(WaitForQuestion(5000) > 0);
    CHECK(WaitFor(5000, [&] { return g_nHoldLooking.load() == nLook0 + 2; }));

    // Pause stops sending and releases the multicast lock.
    tFinder.Pause();
    CHECK(WaitFor(5000, [&] { return g_nHoldNone.load() == nNone0 + 2; }));
    {
        uint8_t aDrain[kSearchBytes];
        while (recvfrom(nRx, aDrain, sizeof aDrain, 0, nullptr, nullptr) > 0) {
        }
    }
    tFinder.Pause();  // idempotent
    for (int i = 0; i < 5; ++i) {
        tClock.AdvanceMs(3000);
        CHECK(WaitForQuestion(50) == 0);
    }
    CHECK(g_nHoldNone.load() == nNone0 + 2);

    // Resume re-acquires the lock and searches at once without advancing the clock.
    tFinder.Resume();
    CHECK(WaitFor(5000, [&] { return g_nHoldLooking.load() == nLook0 + 3; }));
    CHECK(WaitForQuestion(5000) > 0);
    tFinder.Resume();  // idempotent
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
    CHECK(g_nHoldLooking.load() == nLook0 + 3);

    // Pausing then stopping must not release the lock twice.
    tFinder.Pause();
    CHECK(WaitFor(5000, [&] { return g_nHoldNone.load() == nNone0 + 3; }));
    tFinder.Stop();
    CHECK(tFinder.Current() == Finder::Off);
    CHECK(g_nHoldNone.load() == nNone0 + 3);
    close(nRx);
}

void TestConcurrencyAndLifecycle() {
    ClockGuard tGuard;
    FindTest::SetClock(nullptr);
    SetIfaces({V1Iface()});

    Answerer tAnswerer;
    std::atomic<int> nNowCalls{0};
    CHECK(tAnswerer.Start(V0Iface(), [&] {
        nNowCalls.fetch_add(1);
        return MakeGame(9999, "Busy", "Diablo II");
    }));

    Finder& tFinder = TheFinder();
    CHECK(tFinder.Start() == Finder::Looking);
    CHECK(tFinder.Start() == Finder::Looking);  // idempotent

    std::atomic<bool> bDone{false};
    std::vector<std::thread> aReaders;
    for (int i = 0; i < 4; ++i) {
        aReaders.emplace_back([&, i] {
            while (!bDone.load()) {
                (void)tFinder.Current();
                (void)tFinder.List();
                Verdict eV = Verdict::Failed;
                Game tG;
                (void)tFinder.Asked(&eV, &tG);
                if (i == 0) {
                    tFinder.Ask("192.0.2.1");
                } else if (i == 1) {
                    tFinder.Pause();
                    tFinder.Resume();
                    std::this_thread::sleep_for(std::chrono::milliseconds(1));
                }
            }
        });
    }
    CHECK(WaitFor(8000, [&] { return !tFinder.List().empty(); }));
    bDone.store(true);
    for (auto& t : aReaders) {
        t.join();
    }
    CHECK(nNowCalls.load() > 0);
    tFinder.Stop();
    tFinder.Stop();
    tAnswerer.Stop();
    tAnswerer.Stop();
    CHECK(g_nHoldLooking.load() > 0);
    CHECK(g_nHoldNone.load() == g_nHoldLooking.load());
}

}  // namespace

namespace Win32Posix::Wifi::Device {

std::vector<Interface> Interfaces() {
    std::lock_guard<std::mutex> tLock(g_tDevMutex);
    return g_aIfaces;
}

bool Bind(int nSocket, const Interface& tInterface) {
    if (tInterface.nAddress == 0) {
        return false;
    }
    sockaddr_in tAddr{};
    tAddr.sin_family = AF_INET;
    tAddr.sin_addr.s_addr = htonl(tInterface.nAddress);
    return bind(nSocket, reinterpret_cast<const sockaddr*>(&tAddr), sizeof tAddr) == 0;
}

void Hold(Holder eWho, Need eNeed, int) {
    CHECK(eWho == Holder::Finder);
    if (eNeed == Need::Looking) {
        g_nHoldLooking.fetch_add(1);
    } else if (eNeed == Need::None) {
        g_nHoldNone.fetch_add(1);
    }
}

bool AskNotifications() { return false; }
std::string PrivateFolder() { return {}; }

}  // namespace Win32Posix::Wifi::Device

int main() {
    if (!SetupTestNetwork()) {
        return 1;
    }
    TestNamesAndRanges();
    TestFrozenWireBytes();
    TestFixedFuzzCorpus();
    TestFoundUnderTwoSecondsAndLoopback();
    TestGatewayDirectAndCadence();
    TestTenHostsOrderDedupAndLimits();
    TestHostEndsEightSeconds();
    TestInterfaceGoesAndComes();
    TestPortTakenAndSubnetAndShortQuestion();
    TestInterfaceMadeAnewAndSocketError();
    TestOtherInterface();
    TestAskAddress();
    TestFloodTenThousand();
    TestPauseAndResume();
    TestConcurrencyAndLifecycle();
    std::printf(g_nFailures ? "%d failures\n" : "all passed\n", g_nFailures);
    return g_nFailures ? 1 : 0;
}
