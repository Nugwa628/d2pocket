// The PC setup's server and files, over real sockets on this machine, with a clock and a free space of its own.
// Arguments: the names of the tests to run; none runs all, and the characters' tests too.
#include "Source/StormMac/Win32Posix/PhoneSetupInternal.h"
#include "Source/StormMac/Win32Posix/Tests/TestSave.h"

#include <arpa/inet.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/resource.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#if defined(__linux__)
#include <sys/syscall.h>
#endif

#include <algorithm>
#include <atomic>
#include <chrono>
#include <functional>
#include <memory>
#include <set>
#include <string>
#include <thread>
#include <type_traits>
#include <vector>

#if defined(D2_PHONE_SETUP_SAVES_TEST)
int PhoneSetupSavesTests();
#endif
#if !defined(MSG_NOSIGNAL)
#define MSG_NOSIGNAL 0
#endif

using namespace PhoneSetup;

#if defined(__linux__)
// These stand in for the system's own in this program: a slow disk, and how much of the last large file is on it.
static std::atomic<int> g_nSyncMs;
static std::atomic<int64_t> g_nSyncedSize;
static int SlowSync(long nCall, int nFd) {
    struct stat tStat;
    if (g_nSyncMs) {
        std::this_thread::sleep_for(std::chrono::milliseconds(g_nSyncMs));
    }
    if (fstat(nFd, &tStat) == 0 && S_ISREG(tStat.st_mode) && tStat.st_size > 100) {
        g_nSyncedSize = tStat.st_size;
    }
    return static_cast<int>(syscall(nCall, nFd));
}
extern "C" int fsync(int nFd) { return SlowSync(SYS_fsync, nFd); }
extern "C" int fdatasync(int nFd) { return SlowSync(SYS_fdatasync, nFd); }
#endif

namespace {

int g_nChecks;
int g_nFailures;

bool Check(bool bOk, int nLine, const std::string& sWhat) {
    g_nChecks++;
    if (!bOk) {
        printf("FAIL %s:%d: %s\n", __FILE__, nLine, sWhat.c_str());
        g_nFailures++;
    }
    return bOk;
}
#define CHECK(bCondition) Check((bCondition), __LINE__, #bCondition)

template <class A, class B>
std::string Text(const A& tGot, const B& tWant) {
    if constexpr (std::is_arithmetic_v<A>) {
        return std::to_string(tGot) + ", not " + std::to_string(tWant);
    } else {
        return std::string(tGot) + ", not " + std::string(tWant);
    }
}
#define CHECK_IS(tGot, tWant)                                                            \
    do {                                                                                 \
        const auto tIs = (tGot);                                                         \
        Check(tIs == (tWant), __LINE__, std::string(#tGot " is ") + Text(tIs, (tWant))); \
    } while (0)

// For what the server does by itself, at its next tick.
bool Soon(const std::function<bool()>& pfnTrue) {
    for (int i = 0; i < 1000; i++) {
        if (pfnTrue()) {
            return true;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    return false;
}

bool Has(const std::string& s, const std::string& sPart) { return s.find(sPart) != std::string::npos; }

std::string Address(int a, int b, int c, int d) {
    return std::to_string(a) + "." + std::to_string(b) + "." + std::to_string(c) + "." + std::to_string(d);
}
uint32_t Number(int a, int b, int c, int d) {
    return static_cast<uint32_t>(a) << 24 | static_cast<uint32_t>(b) << 16 | static_cast<uint32_t>(c) << 8 |
           static_cast<uint32_t>(d);
}
std::string Here() { return Address(127, 0, 0, 1); }

// ---- files ----

void WriteFile(const std::string& sPath, const std::string& sData) {
    FILE* pFile = fopen(sPath.c_str(), "wb");
    if (!Check(pFile != nullptr, __LINE__, "can't write " + sPath)) {
        return;
    }
    fwrite(sData.data(), 1, sData.size(), pFile);
    fclose(pFile);
}

std::string ReadFile(const std::string& sPath) {
    std::string sData;
    if (FILE* pFile = fopen(sPath.c_str(), "rb")) {
        char aPiece[65536];
        for (size_t n; (n = fread(aPiece, 1, sizeof(aPiece), pFile)) > 0;) {
            sData.append(aPiece, n);
        }
        fclose(pFile);
    }
    return sData;
}

bool Exists(const std::string& sPath) { return access(sPath.c_str(), F_OK) == 0; }

std::set<std::string> Names(const std::string& sDir) {
    std::set<std::string> aNames;
    if (DIR* pDir = opendir(sDir.c_str())) {
        while (const dirent* p = readdir(pDir)) {
            if (strcmp(p->d_name, ".") != 0 && strcmp(p->d_name, "..") != 0) {
                aNames.insert(p->d_name);
            }
        }
        closedir(pDir);
    }
    return aNames;
}

void RemoveTree(const std::string& sDir) {
    for (const std::string& sName : Names(sDir)) {
        const std::string sPath = sDir + "/" + sName;
        struct stat tStat;
        if (lstat(sPath.c_str(), &tStat) == 0 && S_ISDIR(tStat.st_mode)) {
            RemoveTree(sPath);
        } else {
            unlink(sPath.c_str());
        }
    }
    rmdir(sDir.c_str());
}

void Put32(std::string* ps, size_t nAt, uint32_t n) {
    for (int i = 0; i < 4; i++) {
        (*ps)[nAt + static_cast<size_t>(i)] = static_cast<char>(n >> (8 * i));
    }
}

// A made-up archive: the header, nSize - 32 - 512 bytes of nothing in particular, 16 hash entries, 16 blocks.
std::string MakeArchive(size_t nSize, unsigned nSeed, uint32_t nBlockIndex = 0xFFFFFFFFu) {
    std::string s(nSize, '\0');
    unsigned nNext = nSeed;
    for (char& c : s) {
        nNext = nNext * 1103515245u + 12345u;
        c = static_cast<char>(nNext >> 16);
    }
    const uint32_t nHashAt = static_cast<uint32_t>(nSize - 512);
    memcpy(&s[0], "MPQ\x1a", sizeof("MPQ\x1a") - 1);
    Put32(&s, 4, 32);
    Put32(&s, 8, static_cast<uint32_t>(nSize));
    Put32(&s, 12, 3u << 16);
    Put32(&s, 16, nHashAt);
    Put32(&s, 20, nHashAt + 256);
    Put32(&s, 24, 16);
    Put32(&s, 28, 16);
    uint32_t aCrypt[0x500], nState = 0x00100001;
    for (int nColumn = 0; nColumn < 0x100; nColumn++) {
        for (int nRow = 0; nRow < 5; nRow++) {
            nState = (nState * 125 + 3) % 0x2AAAAB;
            const uint32_t nHigh = (nState & 0xFFFF) << 16;
            nState = (nState * 125 + 3) % 0x2AAAAB;
            aCrypt[nRow * 0x100 + nColumn] = nHigh | (nState & 0xFFFF);
        }
    }
    uint32_t nKey = 0xC3AF3770u, nMix = 0xEEEEEEEEu;
    for (uint32_t i = 0; i < 64; i++) {
        const uint32_t nPlain = i % 4 == 3 ? nBlockIndex : 0xFFFFFFFFu;
        nMix += aCrypt[0x400 + (nKey & 0xFF)];
        Put32(&s, nHashAt + i * 4, nPlain ^ (nKey + nMix));
        nKey = ((~nKey << 21) + 0x11111111u) | (nKey >> 11);
        nMix = nPlain + nMix + (nMix << 5) + 3;
    }
    return s;
}

// ---- the patch ----

// Stands in for the original of 1.14d.
std::string OriginalPatch() { return MakeArchive(2000, 1); }
Sha256 Sum(const std::string& s) {
    Sha256Sum tSum;
    tSum.Add(s.data(), s.size());
    return tSum.End();
}
std::string OneByteOff() {
    std::string s = OriginalPatch();
    s[1000] = static_cast<char>(s[1000] ^ 1);
    return s;
}
// Another stand-in, for as long as this lives.
struct OtherOriginal {
    PatchId tBefore = g_tOriginalPatch;
    explicit OtherOriginal(const std::string& s) { g_tOriginalPatch = {static_cast<int64_t>(s.size()), Sum(s)}; }
    ~OtherOriginal() { g_tOriginalPatch = tBefore; }
};

// What the server notes beside a part file.
std::string Info(int64_t nSize, int nModified, int64_t nSynced) {
    return std::to_string(nSize) + " " + std::to_string(nModified) + " " + std::to_string(nSynced) + "\n";
}

// ---- a client ----

struct Reply {
    int nCode = 0;  // 0: closed without an answer
    std::string sHead;
    std::string sBody;
    bool bClosed = false;  // the server closed the connection after it
};

class Client {
public:
    explicit Client(int nPort, const std::string& sFrom = "", const std::string& sTo = Here()) {
        m_nFd = socket(AF_INET, SOCK_STREAM, 0);
        fcntl(m_nFd, F_SETFD, FD_CLOEXEC);
#if defined(SO_NOSIGPIPE)
        const int nOn = 1;
        setsockopt(m_nFd, SOL_SOCKET, SO_NOSIGPIPE, &nOn, sizeof(nOn));
#endif
        sockaddr_in tTo = {};
        tTo.sin_family = AF_INET;
        if (!sFrom.empty()) {
            inet_pton(AF_INET, sFrom.c_str(), &tTo.sin_addr);
            m_bBound = bind(m_nFd, reinterpret_cast<sockaddr*>(&tTo), sizeof(tTo)) == 0;
        }
        inet_pton(AF_INET, sTo.c_str(), &tTo.sin_addr);
        tTo.sin_port = htons(static_cast<uint16_t>(nPort));
        m_bConnected = m_bBound && connect(m_nFd, reinterpret_cast<sockaddr*>(&tTo), sizeof(tTo)) == 0;
    }
    Client(const Client&) = delete;
    Client& operator=(const Client&) = delete;
    ~Client() { Close(); }

    bool Connected() const { return m_bConnected; }
    bool Bound() const { return m_bBound; }
    void Close() {
        if (m_nFd >= 0) {
            close(m_nFd);
            m_nFd = -1;
        }
    }

    bool Send(const std::string& s) {
        size_t nAt = 0;
        while (nAt < s.size()) {
            const ssize_t n = send(m_nFd, s.data() + nAt, s.size() - nAt, MSG_NOSIGNAL);
            if (n < 0 && errno == EINTR) {
                continue;
            }
            if (n <= 0) {
                return false;
            }
            nAt += static_cast<size_t>(n);
        }
        return true;
    }

    // Whether the server closes it, with or without bytes before that.
    bool IsClosed(int nWaitMs = 3000) {
        while (Fill(nWaitMs)) {
        }
        return m_bEnd;
    }

    Reply Read() {
        Reply t;
        size_t nHead;
        do {
            while ((nHead = m_sIn.find("\r\n\r\n")) == std::string::npos) {
                if (!Fill(5000)) {
                    t.bClosed = m_bEnd;
                    return t;
                }
            }
            t.sHead = m_sIn.substr(0, nHead + 2);
            m_sIn.erase(0, nHead + 4);
            t.nCode = atoi(t.sHead.c_str() + 9);
        } while (t.nCode == 100);
        const size_t nAt = t.sHead.find("Content-Length: ");
        const size_t nLength = nAt == std::string::npos ? 0 : static_cast<size_t>(atoll(t.sHead.c_str() + nAt + 16));
        while (m_sIn.size() < nLength && Fill(5000)) {
        }
        t.sBody = m_sIn.substr(0, nLength);
        m_sIn.erase(0, nLength);
        t.bClosed = Has(t.sHead, "Connection: close");
        return t;
    }

private:
    bool Fill(int nWaitMs) {
        pollfd tPoll = {m_nFd, POLLIN, 0};
        char aPiece[65536];
        if (poll(&tPoll, 1, nWaitMs) <= 0) {
            return false;
        }
        const ssize_t n = recv(m_nFd, aPiece, sizeof(aPiece), 0);
        if (n <= 0) {
            m_bEnd = true;
            return false;
        }
        m_sIn.append(aPiece, static_cast<size_t>(n));
        return true;
    }

    int m_nFd = -1;
    bool m_bBound = true;
    bool m_bConnected = false;
    bool m_bEnd = false;
    std::string m_sIn;
};

// ---- a phone ----

struct Phone {
    std::string sDir;
    std::atomic<int64_t> nNow{1000000};
    std::atomic<int64_t> nFree{100000000000};
    Config tConfig;
    Server tServer;
    std::string sToken;

    explicit Phone(bool bStart = true) {
        const char* szTemp = getenv("TMPDIR");
        std::string sMake = std::string(szTemp && *szTemp ? szTemp : "/tmp") + "/phonesetup.XXXXXX";
        CHECK(mkdtemp(&sMake[0]) != nullptr);
        sDir = sMake;
        for (const char* sz : {"/data", "/save", "/backup"}) {
            mkdir((sDir + sz).c_str(), 0755);
        }
        tConfig.sDataDir = sDir + "/data";
        tConfig.sSaveDir = sDir + "/save";
        tConfig.sBackupDir = sDir + "/backup";
        tConfig.sAddress = Here();
        tConfig.nPort = 0;
        tConfig.pfnNowMs = [this] { return nNow.load(); };
        tConfig.pfnFreeBytes = [this](const std::string&) { return nFree.load(); };
        if (bStart) {
            CHECK(tServer.Start(tConfig));
        }
    }
    ~Phone() {
        tServer.Stop();
        RemoveTree(sDir);
    }

    std::string Data(const std::string& sName) const { return tConfig.sDataDir + "/" + sName; }
    void PutAll() {
        for (const FileInfo& tFile : kFiles) {
            if (!tFile.bOptional) {
                WriteFile(Data(tFile.szFile), MakeArchive(2000, 1));
            }
        }
    }

    std::string Authority() { return tServer.GetStatus().sAddress; }
    int Port() {
        const std::string s = Authority();
        return atoi(s.c_str() + s.find(':') + 1);
    }
    bool Is(State eState) {
        return Soon([&] { return tServer.GetStatus().eState == eState; });
    }

    std::string Head(const std::string& sLine, const std::string& sMore = "") {
        const std::string sHost = Authority();
        const bool bPost = sLine.compare(0, 4, "POST") == 0;
        return sLine + " HTTP/1.1\r\nHost: " + sHost + "\r\n" + (bPost ? "Origin: http://" + sHost + "\r\n" : "") +
               (sToken.empty() ? "" : "X-D2P-Token: " + sToken + "\r\n") + sMore;
    }
    std::string Post(const std::string& sTarget, const std::string& sBody) {
        return Head("POST " + sTarget) + "Content-Length: " + std::to_string(sBody.size()) + "\r\n\r\n" + sBody;
    }
    Reply Ask(const std::string& sRaw) {
        Client tClient(Port());
        tClient.Send(sRaw);
        return tClient.Read();
    }
    Reply Get(const std::string& sTarget) { return Ask(Head("GET " + sTarget) + "\r\n"); }
    Reply Send(const std::string& sTarget, const std::string& sBody) { return Ask(Post(sTarget, sBody)); }
    Reply Chunk(const std::string& sName, size_t nOffset, const std::string& sBody) {
        return Send("/api/chunk?f=" + sName + "&o=" + std::to_string(nOffset), sBody);
    }

    std::string WrongPin() {
        std::string s = tServer.GetStatus().sPin;
        if (s.empty()) {
            return "000000";
        }
        s[5] = s[5] == '9' ? '0' : static_cast<char>(s[5] + 1);
        return s;
    }
    Reply TryPin(const std::string& sPin, const std::string& sFrom = "") {
        Client tClient(Port(), sFrom);
        tClient.Send(Post("/api/pin", sPin));
        return tClient.Read();
    }
    bool Enter() {
        const Reply t = TryPin(tServer.GetStatus().sPin);
        const size_t nAt = t.sBody.find("\"token\":\"");
        if (!Check(t.nCode == 200 && nAt != std::string::npos, __LINE__, "no token: " + t.sBody)) {
            return false;
        }
        sToken = t.sBody.substr(nAt + 9, 32);
        return true;
    }
    std::string Line(const std::string& sName, const std::string& sData, int nModified = 7) {
        return sName + " " + std::to_string(sData.size()) + " " + std::to_string(nModified) + "\n";
    }
};

int64_t Field(const std::string& sJson, const std::string& sName) {
    const size_t nAt = sJson.find("\"" + sName + "\":");
    return nAt == std::string::npos ? -1 : atoll(sJson.c_str() + nAt + sName.size() + 3);
}

// ---- the PIN and the token ----

void TestPin() {
    Phone t;
    const Status tStatus = t.tServer.GetStatus();
    CHECK(tStatus.eState == State::Waiting);
    CHECK_IS(tStatus.sPin.size(), 6u);
    CHECK_IS(tStatus.sPin.find_first_not_of("0123456789"), std::string::npos);

    Reply r = t.TryPin(t.WrongPin());
    CHECK_IS(r.nCode, 403);
    CHECK_IS(r.sBody, "{\"error\":\"pin\",\"wait\":1000}");
    // The right one, but too early: not looked at.
    r = t.TryPin(tStatus.sPin);
    CHECK_IS(r.nCode, 429);
    CHECK_IS(r.sBody, "{\"error\":\"wait\",\"wait\":1000}");
    t.nNow += 999;
    CHECK_IS(t.TryPin(tStatus.sPin).sBody, "{\"error\":\"wait\",\"wait\":1}");
    t.nNow += 1;
    r = t.TryPin(tStatus.sPin);
    CHECK_IS(r.nCode, 200);
    CHECK_IS(r.sBody.size(), strlen("{\"token\":\"\"}") + 32);

    for (const char* sz : {"", "12345", "1234567", "12345a", "12 456", " 12345", "-12345"}) {
        CHECK_IS(t.TryPin(sz).nCode, 400);
    }
    CHECK_IS(t.TryPin(t.tServer.GetStatus().sPin).nCode, 200);

    const std::string sBefore = t.tServer.GetStatus().sPin;
    CHECK(t.tServer.Start(t.tConfig));
    const std::string sSecond = t.tServer.GetStatus().sPin;
    CHECK(t.tServer.Start(t.tConfig));
    CHECK(sBefore != sSecond || sSecond != t.tServer.GetStatus().sPin);
}

void TestPinDelay() {
    Phone t;
    const std::string sOther = Address(127, 0, 0, 2);
    int64_t nWait = 1000;
    for (int i = 0; i < 9; i++) {
        const Reply r = t.TryPin(t.WrongPin());
        CHECK_IS(r.nCode, 403);
        CHECK_IS(Field(r.sBody, "wait"), nWait);
        // Early tries change nothing, neither the wait nor the PIN.
        const std::string sPin = t.tServer.GetStatus().sPin;
        for (int n = 0; n < 6; n++) {
            CHECK_IS(t.TryPin(t.WrongPin()).nCode, 429);
        }
        CHECK_IS(t.tServer.GetStatus().sPin, sPin);
        t.nNow += nWait;
        nWait = std::min<int64_t>(nWait * 2, 64000);
    }
    // Another address does not wait for this one's mistakes.
    CHECK_IS(t.TryPin(t.WrongPin()).nCode, 403);
    Client tOther(t.Port(), sOther);
    if (tOther.Bound()) {
        CHECK_IS(t.TryPin(t.tServer.GetStatus().sPin, sOther).nCode, 200);
    }
    // A right one starts the waits over.
    t.nNow += 64000;
    CHECK_IS(t.TryPin(t.tServer.GetStatus().sPin).nCode, 200);
    CHECK_IS(Field(t.TryPin(t.WrongPin()).sBody, "wait"), 1000);
}

void TestPinRenewed() {
    Phone t;
    const std::string sFirst = t.tServer.GetStatus().sPin;
    for (int i = 0; i < 5; i++) {
        CHECK_IS(t.tServer.GetStatus().sPin, sFirst);
        CHECK_IS(t.TryPin(t.WrongPin()).nCode, 403);
        t.nNow += 100000;
    }
    CHECK(Soon([&] { return t.tServer.GetStatus().sPin != sFirst; }));
    CHECK_IS(t.TryPin(sFirst).nCode, 403);
    t.nNow += 100000;
    CHECK_IS(t.TryPin(t.tServer.GetStatus().sPin).nCode, 200);
}

void TestPinLock() {
    Phone t;
    t.Enter();
    const int nPort = t.Port();
    Client tOpen(nPort);
    for (int i = 0; i < 50; i++) {
        CHECK(t.tServer.GetStatus().eState == State::Waiting);
        // A right one in between does not start the count over.
        if (i == 25) {
            CHECK_IS(t.TryPin(t.tServer.GetStatus().sPin).nCode, 200);
        }
        CHECK_IS(t.TryPin(t.WrongPin()).nCode, 403);
        t.nNow += 100000;
    }
    CHECK(t.Is(State::Locked));
    CHECK(tOpen.IsClosed());
    CHECK(!Client(nPort).Connected());
    CHECK(t.tServer.GetStatus().sPin.empty());
    CHECK(!t.tServer.GetStatus().sTitle.empty());
    CHECK(t.tServer.Start(t.tConfig));
    CHECK(t.Is(State::Waiting));
    CHECK(t.Enter());
}

void TestPinManyAddresses() {
    Phone t;
    if (!Client(t.Port(), Address(127, 0, 0, 2)).Bound()) {
        printf("PinManyAddresses: skipped, this machine has only one address for itself\n");
        return;
    }
    const auto Wrong = [&](int c, int d) { return Field(t.TryPin(t.WrongPin(), Address(127, 0, c, d)).sBody, "wait"); };
    for (int i = 1; i <= 16; i++) {
        CHECK_IS(Wrong(1, i), 1000);
    }
    // More than the table holds: those that no longer fit wait together, but not for the last one in the table.
    CHECK_IS(Wrong(2, 1), 1000);
    CHECK_IS(t.TryPin(t.tServer.GetStatus().sPin, Address(127, 0, 2, 2)).nCode, 429);
    t.nNow += 1000;
    CHECK_IS(Wrong(2, 2), 2000);
    CHECK_IS(Wrong(1, 16), 2000);
    // Nor for long: whoever keeps guessing must not keep the player out.
    for (int i = 3; i < 9; i++) {
        t.nNow += 4000;
        CHECK_IS(Wrong(2, i), 4000);
    }
    t.nNow += 4000;
    CHECK_IS(t.TryPin(t.tServer.GetStatus().sPin, Address(127, 0, 2, 9)).nCode, 200);
    CHECK_IS(t.TryPin(t.tServer.GetStatus().sPin, Address(127, 0, 1, 1)).nCode, 200);
}

// Wrong PINs from someone else while the PC sends: they close the way in, not the copy.
void TestPinLockInUse() {
    Phone t;
    t.Enter();
    const std::string sFile = MakeArchive(300000, 1);
    const int nPort = t.Port();
    CHECK_IS(t.Send("/api/begin", t.Line("d2data", sFile)).nCode, 200);
    std::string sLastPin;
    for (int i = 0; i < 50; i++) {
        sLastPin = t.tServer.GetStatus().sPin;
        CHECK_IS(t.Get("/api/status").nCode, 200);
        CHECK_IS(t.TryPin(t.WrongPin()).nCode, 403);
        t.nNow += i < 49 ? 64000 : 0;
    }
    CHECK(t.tServer.GetStatus().eState == State::Copying);
    CHECK(t.tServer.GetStatus().sPin.empty());
    for (const std::string& sPin : {sLastPin, t.WrongPin()}) {
        const Reply r = t.TryPin(sPin);
        CHECK_IS(r.nCode, 429);
        CHECK_IS(r.sBody, "{\"error\":\"locked\"}");
    }
    CHECK_IS(t.Chunk("d2data", 0, sFile.substr(0, 100000)).nCode, 200);
    // One slow piece, without another request for longer than a session lasts.
    Client tClient(nPort);
    const std::string sRaw = t.Post("/api/chunk?f=d2data&o=100000", sFile.substr(100000));
    tClient.Send(sRaw.substr(0, sRaw.size() - 100000));
    for (int i = 0; i < 5; i++) {
        CHECK(Soon([&] { return t.tServer.GetStatus().nBytes == 200000 + i * 20000; }));
        t.nNow += 15000;
        tClient.Send(sRaw.substr(sRaw.size() - 100000 + static_cast<size_t>(i) * 20000, 20000));
    }
    CHECK_IS(tClient.Read().sBody, "{\"offset\":300000,\"done\":true}");
    t.nNow += 59000;
    CHECK_IS(t.Get("/api/status").nCode, 200);
    CHECK(t.tServer.GetStatus().eState != State::Locked);
    t.nNow += 60000;
    CHECK(t.Is(State::Locked));
    CHECK(!Client(nPort).Connected());
}

void TestToken() {
    Phone t;
    const std::string sFile = MakeArchive(3000, 1);
    const auto Refused = [&](int nLine) {
        const std::vector<std::string> aAll = {
            t.Head("GET /api/status") + "\r\n",       t.Head("GET /api/characters") + "\r\n",
            t.Head("GET /api/backup") + "\r\n",       t.Post("/api/restore?r=1", sFile), t.Post("/api/begin", t.Line("d2data", sFile)),
            t.Post("/api/chunk?f=d2data&o=0", sFile), t.Post("/api/character?n=Someone&r=1", "d2s 1\n\nx")};
        for (const std::string& sRaw : aAll) {
            const Reply r = t.Ask(sRaw);
            Check(r.nCode == 401 && r.sBody == "{\"error\":\"token\"}", nLine, sRaw.substr(0, 30) + ": " + r.sBody);
        }
        Check(Names(t.tConfig.sDataDir).empty() && Names(t.tConfig.sSaveDir).empty(), nLine, "something was written");
    };
    Refused(__LINE__);
    t.sToken = std::string(32, '0');
    Refused(__LINE__);
    CHECK(t.Enter());
    const std::string sGood = t.sToken;
    CHECK_IS(t.Get("/api/status").nCode, 200);
    for (size_t i : {size_t(0), size_t(31)}) {
        t.sToken = sGood;
        t.sToken[i] = t.sToken[i] == '0' ? '1' : '0';
        Refused(__LINE__);
    }
    t.sToken = sGood.substr(0, 31);
    Refused(__LINE__);
    t.sToken = sGood + "0";
    Refused(__LINE__);
    t.sToken = sGood;
    CHECK_IS(t.Ask(t.Head("GET /api/status", "X-D2P-Token: " + sGood + "\r\n") + "\r\n").nCode, 400);

    // A new session ends this one, also for what it has under way.
    CHECK_IS(t.Send("/api/begin", t.Line("d2data", sFile)).nCode, 200);
    Client tUpload(t.Port()), tBegin(t.Port());
    const std::string sChunk = t.Post("/api/chunk?f=d2data&o=0", sFile),
                      sBegin = t.Post("/api/begin", t.Line("d2sfx", sFile));
    tUpload.Send(sChunk.substr(0, sChunk.size() - 1000));
    CHECK(Soon([&] { return t.tServer.GetStatus().nBytes == 2000; }));
    tBegin.Send(sBegin.substr(0, sBegin.size() - 3));
    CHECK_IS(t.Get("/api/status").nCode, 200);
    CHECK(t.Enter());
    CHECK(t.sToken != sGood);
    tUpload.Send(sChunk.substr(sChunk.size() - 1000));
    tBegin.Send(sBegin.substr(sBegin.size() - 3));
    CHECK_IS(tUpload.Read().nCode, 401);
    CHECK_IS(tBegin.Read().nCode, 401);
    CHECK(!Exists(t.Data("d2data.mpq")));
    CHECK_IS(t.Get("/api/status").nCode, 200);
    t.sToken = sGood;
    CHECK_IS(t.Get("/api/status").nCode, 401);
}

void TestHostAndOrigin() {
    Phone t;
    t.Enter();
    const std::string sHost = t.Authority(), sPort = sHost.substr(sHost.find(':'));
    const auto Code = [&](const std::string& sLine, const std::string& sHeaders, const std::string& sBody = "") {
        return t
            .Ask(sLine + " HTTP/1.1\r\n" + sHeaders + "X-D2P-Token: " + t.sToken + "\r\n" +
                 (sLine[0] == 'P' ? "Content-Length: " + std::to_string(sBody.size()) + "\r\n\r\n" + sBody : "\r\n"))
            .nCode;
    };
    const std::string sGood = "Host: " + sHost + "\r\n", sOrigin = "Origin: http://" + sHost + "\r\n";
    CHECK_IS(Code("GET /", sGood), 200);
    CHECK_IS(Code("GET /", sGood + sOrigin), 200);
    for (const std::string& s :
         {std::string("evil.example"), "evil.example" + sPort, Here(), Here() + ":1", "localhost" + sPort, sHost + ".",
          sHost + "0", "x@" + sHost, "http://" + sHost, std::string()}) {
        for (const char* szLine : {"GET /", "GET /api/status"}) {
            Check(Code(szLine, "Host: " + s + "\r\n") == 403, __LINE__, "Host: " + s);
        }
        Check(Code("POST /api/begin", "Host: " + s + "\r\n" + sOrigin) == 403, __LINE__, "Host: " + s);
        // Origin follows the same rule, on every request that has one.
        Check(Code("GET /api/status", sGood + "Origin: http://" + s + "\r\n") == 403 || s == sHost, __LINE__,
              "Origin: " + s);
        Check(Code("POST /api/begin", sGood + "Origin: http://" + s + "\r\n") == 403, __LINE__, "Origin: " + s);
    }
    CHECK_IS(Code("GET /", ""), 400);
    CHECK_IS(Code("GET /", sGood + sGood), 400);
    CHECK_IS(Code("POST /api/begin", sGood + sOrigin + sOrigin), 400);
    CHECK_IS(Code("POST /api/begin", sGood), 403);
    for (const std::string& s :
         {std::string("null"), "https://" + sHost, sHost, "http://" + sHost + "/", std::string()}) {
        Check(Code("POST /api/begin", sGood + "Origin: " + s + "\r\n") == 403, __LINE__, "Origin: " + s);
    }
    CHECK_IS(Code("POST /api/begin", sGood + sOrigin), 200);
    // The PIN too: a page elsewhere must not be able to guess, or to have the phone lock itself.
    CHECK_IS(Code("POST /api/pin", sGood, t.WrongPin()), 403);
    CHECK_IS(t.TryPin(t.tServer.GetStatus().sPin).nCode, 200);
    t.Enter();
    for (const char* sz : {"same-origin", "none"}) {
        CHECK_IS(Code("GET /", sGood + "Sec-Fetch-Site: " + sz + "\r\n"), 200);
    }
    for (const char* sz : {"cross-site", "same-site", "", "Same-Origin"}) {
        CHECK_IS(Code("GET /", sGood + "Sec-Fetch-Site: " + sz + "\r\n"), 403);
        CHECK_IS(Code("POST /api/begin", sGood + sOrigin + "Sec-Fetch-Site: " + sz + "\r\n"), 403);
    }
    const Reply r = t.Ask("OPTIONS /api/chunk HTTP/1.1\r\n" + sGood +
                          "Origin: http://evil.example\r\n"
                          "Access-Control-Request-Method: POST\r\nAccess-Control-Request-Headers: x-d2p-token\r\n\r\n");
    CHECK_IS(r.nCode, 405);
    CHECK(!Has(r.sHead, "Access-Control"));
}

void TestHeaders() {
    Phone t;
    const auto Common = [&](const Reply& r, int nCode, int nLine) {
        Check(r.nCode == nCode, nLine, "code " + std::to_string(r.nCode));
        for (const char* sz : {"\r\nCache-Control: no-store\r\n", "\r\nX-Content-Type-Options: nosniff\r\n",
                               "\r\nReferrer-Policy: no-referrer\r\n", "\r\nX-Frame-Options: DENY\r\n",
                               "\r\nCross-Origin-Resource-Policy: same-origin\r\n"}) {
            Check(Has(r.sHead, sz), nLine, std::string("no header ") + sz);
        }
        Check(!Has(r.sHead, "Access-Control"), nLine, "a CORS header");
    };
    std::set<std::string> aNonces;
    for (int i = 0; i < 2; i++) {
        const Reply r = t.Get("/");
        Common(r, 200, __LINE__);
        CHECK(Has(r.sHead, "Content-Type: text/html; charset=utf-8\r\n"));
        const size_t nAt = r.sHead.find("script-src 'nonce-");
        CHECK(nAt != std::string::npos);
        const std::string sNonce = r.sHead.substr(nAt + 18, 32);
        aNonces.insert(sNonce);
        CHECK(Has(r.sHead, "Content-Security-Policy: default-src 'none'; script-src 'nonce-" + sNonce +
                               "'; style-src 'nonce-" + sNonce +
                               "'; connect-src 'self'; img-src data:; base-uri 'none'; form-action 'none'; "
                               "frame-ancestors 'none'\r\n"));
        CHECK(!Has(r.sBody, "@NONCE@"));
        CHECK(!Has(kPage, "@NONCE@") || Has(r.sBody, sNonce));
        CHECK(!Has(r.sBody, t.tServer.GetStatus().sPin));
    }
    CHECK_IS(aNonces.size(), 2u);
    Common(t.Get("/nothing"), 404, __LINE__);
    Common(t.Get("/api/status"), 401, __LINE__);
    Common(t.TryPin(t.WrongPin()), 403, __LINE__);
    Common(t.Ask("x"), 400, __LINE__);
    t.nNow += 1000;
    t.Enter();
    Common(t.Get("/api/status"), 200, __LINE__);
}

// ---- names ----

void TestNames() {
    for (int i = 0; i < kFileCount; i++) {
        std::string sUpper = kFiles[i].szName;
        for (char& c : sUpper) {
            c = static_cast<char>(toupper(c));
        }
        CHECK_IS(FindFile(kFiles[i].szName), i);
        CHECK_IS(FindFile(sUpper), i);
    }
    const std::vector<std::string> aBad = {"",
                                           "d2",
                                           "d2dat",
                                           "d2data2",
                                           "d2data.mpq",
                                           "D2DATA.MPQ",
                                           "../d2data",
                                           "..",
                                           ".",
                                           "/etc/passwd",
                                           "../../etc/passwd",
                                           "d2data/",
                                           "/d2data",
                                           "..\\d2data",
                                           "C:\\d2data",
                                           "%2e%2e%2fd2data",
                                           "%642data",
                                           "d2data%00",
                                           std::string("d2data\0", 7),
                                           std::string("d2data\0x", 8),
                                           "d2data.mpq.part",
                                           "d2data.part",
                                           "d2 data",
                                           "d2data ",
                                           "game",
                                           "Game.exe",
                                           "default.key",
                                           "*"};
    Phone t;
    t.PutAll();
    WriteFile(t.sDir + "/secret.mpq", "secret");
    const std::set<std::string> aBefore = Names(t.tConfig.sDataDir);
    t.Enter();
    for (const std::string& s : aBad) {
        CHECK_IS(FindFile(s), -1);
        const std::string sFile = MakeArchive(1000, 1);
        CHECK_IS(t.Send("/api/begin", s + " 1000 7\n").nCode, 400);
        const Reply r = t.Ask(t.Post("/api/chunk?f=" + s + "&o=0", sFile));
        Check(r.nCode == 400, __LINE__, "chunk " + s + ": " + std::to_string(r.nCode));
    }
    // Known names, though not ones the PC said it would send.
    CHECK_IS(t.Send("/api/begin", "d2video 1000 7\n").nCode, 200);
    CHECK_IS(t.Chunk("d2xvideo", 0, MakeArchive(1000, 1)).nCode, 400);
    CHECK_IS(t.Chunk("d2xvideo", 5, "x").nCode, 400);
    for (const char* sz :
         {"/d2data.mpq", "/data/d2data.mpq", "/../secret.mpq", "/%2e%2e/secret.mpq", "/api/../d2data.mpq", "//",
          "/api/status/", "/API/STATUS", "/index.html", "/favicon.ico", "/api/chunk", "/api"}) {
        const Reply r = t.Get(sz);
        Check(r.nCode == 404 || r.nCode == 405, __LINE__, std::string(sz) + ": " + std::to_string(r.nCode));
        CHECK(!Has(r.sBody, "MPQ") && !Has(r.sBody, "secret"));
    }
    CHECK(Names(t.tConfig.sDataDir) == aBefore);
    CHECK_IS(Names(t.sDir).size(), 4u);
    CHECK_IS(t.Send("/api/begin", "D2Video 1000 7\n").nCode, 200);
    CHECK_IS(t.Chunk("D2VIDEO", 0, MakeArchive(1000, 1)).nCode, 200);
    CHECK(ReadFile(t.Data("d2video.mpq")) == MakeArchive(1000, 1));

    for (const std::string& s : {std::string("../x"), std::string("a/b"), std::string("%2e%2e"), std::string("..")}) {
        CHECK(!IsCharacterName(s));
        CHECK_IS(t.Send("/api/character?n=" + s + "&r=0", "d2s 1\n\nx").nCode, 422);
    }
    CHECK(Names(t.tConfig.sSaveDir).empty() && Names(t.tConfig.sBackupDir).empty());
}

// ---- copying ----

void TestBegin() {
    Phone t;
    t.Enter();
    for (const char* sz :
         {"d2data", "d2data 1000", "d2data 1000 ", "d2data 1000 7 8", "d2data x 7", "d2data -5 7", "d2data 1000 7\r\n",
          "d2data  1000 7", " d2data 1000 7", "\n", "d2data 1000 7\nd2data 1000 7\n", "d2data 1000 7\n\n",
          "d2data 99999999999999999999 7", "d2data 1000 --7", "d2data 1000 7\nnothing 5 5\n"}) {
        Check(t.Send("/api/begin", sz).nCode == 400, __LINE__, sz);
        CHECK(t.tServer.GetStatus().eState == State::Waiting);
    }
    CHECK_IS(t.Send("/api/begin", std::string(16385, 'x')).nCode, 413);
    CHECK_IS(t.Send("/api/begin", std::string(16384, 'x')).nCode, 400);
    CHECK_IS(t.Send("/api/begin", "d2data 1000 -7\nd2sfx 2000 0").sBody,
             "{\"files\":[{\"name\":\"d2data\",\"skip\":false,\"offset\":0,\"tail\":0,\"crc\":0},"
             "{\"name\":\"d2sfx\",\"skip\":false,\"offset\":0,\"tail\":0,\"crc\":0}]}");
    CHECK(t.Is(State::Copying));
    // No archive is this small or this large.
    const Reply r = t.Send("/api/begin", "d2data 0 7\nd2sfx 1073741825 7\nd2char 1073741824 7\n");
    CHECK_IS(r.sBody,
             "{\"files\":[{\"name\":\"d2data\",\"skip\":true},{\"name\":\"d2char\",\"skip\":false,\"offset\":0,"
             "\"tail\":0,\"crc\":0},{\"name\":\"d2sfx\",\"skip\":true}]}");
    CHECK(Has(t.Get("/api/status").sBody, "\"bad\":[\"d2data\",\"d2sfx\"]"));
}

void TestCopy() {
    const OtherOriginal tOriginal(MakeArchive(13000, 8));
    Phone t;
    t.Enter();
    std::string sBegin;
    std::vector<std::string> aData;
    for (int i = 0; i < kFileCount; i++) {
        aData.push_back(MakeArchive(5000 + static_cast<size_t>(i) * 1000, static_cast<unsigned>(i)));
        if (!kFiles[i].bOptional) {
            sBegin += t.Line(kFiles[i].szName, aData.back());
        }
    }
    // Copied by hand before, in capitals: here already, whatever its spelling.
    WriteFile(t.Data("D2SFX.MPQ"), aData[2]);
    // Here in capitals too, but another file: replaced, and not left beside the new one.
    WriteFile(t.Data("D2DATA.MPQ"), MakeArchive(4000, 99));
    const Reply r = t.Send("/api/begin", sBegin);
    CHECK_IS(r.nCode, 200);
    CHECK(Has(r.sBody, "{\"name\":\"d2sfx\",\"skip\":true}"));
    CHECK(Has(r.sBody, "{\"name\":\"d2data\",\"skip\":false,\"offset\":0"));
    CHECK(Soon([&] { return t.tServer.GetStatus().nDone == 1; }));
    Status s = t.tServer.GetStatus();
    CHECK(s.eState == State::Copying && !s.bHaveAll);
    CHECK_IS(s.nCount, 9);
    CHECK_IS(s.sTitle, "Copying from your PC");
    CHECK_IS(s.sNote, "Keep this screen open until it is done.");
    CHECK_IS(s.sCurrent, "Game data");
    CHECK_IS(s.nBytes, 7000);
    CHECK_IS(s.nTotalBytes, 9 * 5000 + 36 * 1000);

    // All on one connection, in pieces of odd sizes.
    Client tClient(t.Port());
    for (int i = 0; i < kFileCount; i++) {
        if (kFiles[i].bOptional || i == 2) {
            continue;
        }
        for (size_t nAt = 0; nAt < aData[static_cast<size_t>(i)].size();) {
            const std::string sPiece = aData[static_cast<size_t>(i)].substr(nAt, 3001);
            tClient.Send(t.Post(std::string("/api/chunk?o=") + std::to_string(nAt) + "&f=" + kFiles[i].szName, sPiece));
            nAt += sPiece.size();
            const Reply a = tClient.Read();
            const bool bDone = nAt == aData[static_cast<size_t>(i)].size();
            CHECK_IS(a.sBody, "{\"offset\":" + std::to_string(nAt) + ",\"done\":" + (bDone ? "true}" : "false}"));
            CHECK_IS(Exists(t.Data(kFiles[i].szFile)), bDone);
        }
    }
    CHECK(t.Is(State::Ready));
    s = t.tServer.GetStatus();
    CHECK(s.bHaveAll && s.sTitle == "Ready");
    CHECK_IS(s.nDone, 9);
    CHECK_IS(s.nBytes, s.nTotalBytes);
    CHECK(HasAllFiles(t.tConfig.sDataDir));
    std::set<std::string> aWant = {"D2SFX.MPQ"};
    for (int i = 0; i < kFileCount; i++) {
        if (!kFiles[i].bOptional && i != 2) {
            aWant.insert(kFiles[i].szFile);
            CHECK(ReadFile(t.Data(kFiles[i].szFile)) == aData[static_cast<size_t>(i)]);
        }
    }
    CHECK(Names(t.tConfig.sDataDir) == aWant);
    const Reply tJson = t.Get("/api/status");
    CHECK(Has(tJson.sBody,
              "{\"state\":\"ready\",\"title\":\"Ready\",\"text\":\"\",\"note\":\"\",\"task\":\"game\","
              "\"games\":[{\"id\":\"\",\"name\":\"Diablo II\",\"characters\":0,\"patch\":\"\"}],\"files\":[{\"name\":\"d2data\","
              "\"label\":\"Game data\",\"optional\":false,\"have\":true,\"size\":5000},"));
    CHECK(
        Has(tJson.sBody,
            "\"current\":\"\",\"done\":9,\"count\":9,\"bytes\":81000,\"totalBytes\":81000,\"missing\":[],\"bad\":[]}"));

    // A file that is in place: the page that missed the answer is told so.
    CHECK_IS(t.Chunk("d2data", 0, "x").sBody, "{\"error\":\"offset\",\"offset\":5000}");
    // The videos alone, later.
    t.tServer.SendAgain();
    CHECK(t.Is(State::Waiting));
    CHECK_IS(t.tServer.GetStatus().sTitle, "Files and characters");
    CHECK_IS(t.Send("/api/begin", t.Line("d2video", aData[9])).nCode, 200);
    CHECK(t.Is(State::Copying));
    CHECK_IS(t.tServer.GetStatus().nCount, 1);
    CHECK_IS(t.Chunk("d2video", 0, aData[9]).nCode, 200);
    CHECK(t.Is(State::Ready));
}

void TestResume() {
    Phone t;
    t.Enter();
    const std::string sFile = MakeArchive(200000, 3), sBegin = t.Line("d2data", sFile);
    CHECK_IS(t.Send("/api/begin", sBegin).nCode, 200);
    {
        Client tClient(t.Port());
        const std::string sRaw = t.Post("/api/chunk?f=d2data&o=0", sFile);
        tClient.Send(sRaw.substr(0, sRaw.size() - 100000));
        CHECK(Soon([&] { return t.tServer.GetStatus().nBytes == 100000; }));
    }
    CHECK(CheckFile(t.tConfig.sDataDir, 0) == FileState::Missing);
    CHECK_IS(ReadFile(t.Data("d2data.mpq.part")).size(), 100000u);
    const std::string sTail = sFile.substr(100000 - 65536, 65536);
    const std::string sWant =
        "{\"files\":[{\"name\":\"d2data\",\"skip\":false,\"offset\":100000,\"tail\":65536,\"crc\":" +
        std::to_string(Crc32(0, sTail.data(), sTail.size())) + "}]}";
    CHECK_IS(t.Send("/api/begin", sBegin).sBody, sWant);
    // Wrong places to go on from.
    for (size_t nOffset : {size_t(1), size_t(99999), size_t(100001), size_t(200000)}) {
        CHECK_IS(t.Chunk("d2data", nOffset, "x").sBody, "{\"error\":\"offset\",\"offset\":100000}");
    }
    CHECK_IS(t.Chunk("d2data", 100000, std::string(100001, 'x')).nCode, 400);
    CHECK_IS(ReadFile(t.Data("d2data.mpq.part")).size(), 100000u);

    // Also after the app was closed.
    t.tServer.Stop();
    CHECK(!HasAllFiles(t.tConfig.sDataDir));
    CHECK(t.tServer.Start(t.tConfig));
    CHECK_IS(t.tServer.GetStatus().sNote, "Some files are here already. Your PC only sends the rest.");
    t.Enter();
    CHECK_IS(t.Chunk("d2data", 100000, "x").sBody, "{\"error\":\"cancelled\"}");
    CHECK_IS(t.Send("/api/begin", sBegin).sBody, sWant);
    CHECK_IS(t.Chunk("d2data", 100000, sFile.substr(100000)).sBody, "{\"offset\":200000,\"done\":true}");
    CHECK(ReadFile(t.Data("d2data.mpq")) == sFile);
    CHECK_IS(Names(t.tConfig.sDataDir).size(), 1u);

    // Again from 0, over a part.
    const std::string sOther = MakeArchive(3000, 4);
    CHECK_IS(t.Send("/api/begin", t.Line("d2sfx", sOther)).nCode, 200);
    CHECK_IS(t.Chunk("d2sfx", 0, std::string(2000, 'x')).nCode, 200);
    CHECK_IS(t.Chunk("d2sfx", 0, sOther.substr(0, 1000)).sBody, "{\"offset\":1000,\"done\":false}");
    CHECK_IS(ReadFile(t.Data("d2sfx.mpq.part")).size(), 1000u);
    // Another size, or another time: another file, and the old part goes.
    CHECK(Has(t.Send("/api/begin", t.Line("d2sfx", sOther, 8)).sBody, "\"offset\":0"));
    CHECK(!Exists(t.Data("d2sfx.mpq.part")));
    CHECK_IS(t.Chunk("d2sfx", 0, sOther.substr(0, 1000)).nCode, 200);
    CHECK(Has(t.Send("/api/begin", "d2sfx 3001 8\n").sBody, "\"offset\":0"));
    CHECK(!Exists(t.Data("d2sfx.mpq.part")) && !Exists(t.Data("d2sfx.mpq.part.info")));

    // The connection that broke without a word is given up when the page comes back.
    CHECK_IS(t.Send("/api/begin", t.Line("d2sfx", sOther)).nCode, 200);
    Client tSilent(t.Port());
    const std::string sRaw = t.Post("/api/chunk?f=d2sfx&o=0", sOther);
    tSilent.Send(sRaw.substr(0, sRaw.size() - 1000));
    CHECK(Soon([&] { return t.tServer.GetStatus().nBytes == 2000; }));
    CHECK(Has(t.Send("/api/begin", t.Line("d2sfx", sOther)).sBody, "\"offset\":2000"));
    CHECK(tSilent.IsClosed());
    CHECK_IS(t.Chunk("d2sfx", 2000, sOther.substr(2000)).nCode, 200);
    CHECK(ReadFile(t.Data("d2sfx.mpq")) == sOther);
}

void TestParts() {
    Phone t(false);
    const std::string sFile = MakeArchive(3000, 1);
    t.PutAll();
    CHECK(HasAllFiles(t.tConfig.sDataDir));
    unlink(t.Data("d2exp.mpq").c_str());
    CHECK(!HasAllFiles(t.tConfig.sDataDir));
    // Whole, but not in place: never the file. The start puts it there if it is known to be complete.
    WriteFile(t.Data("d2exp.mpq.part"), sFile);
    CHECK(!HasAllFiles(t.tConfig.sDataDir));
    CHECK(CheckFile(t.tConfig.sDataDir, 5) == FileState::Missing);
    CHECK(t.tServer.Start(t.tConfig));
    CHECK(Soon([&] { return !Exists(t.Data("d2exp.mpq.part")); }));
    CHECK(!Exists(t.Data("d2exp.mpq")));
    t.tServer.Stop();
    WriteFile(t.Data("d2exp.mpq.part"), sFile);
    WriteFile(t.Data("d2exp.mpq.part.info"), Info(3000, 7, 3000));
    WriteFile(t.Data("d2video.mpq.part"), "abc");
    WriteFile(t.Data("d2video.mpq.part.info"), Info(2, 7, 2));
    WriteFile(t.Data("d2xvideo.mpq.part"), sFile.substr(0, 2000));
    WriteFile(t.Data("d2xvideo.mpq.part.info"), Info(3000, 7, 2000));
    WriteFile(t.Data("d2xvideo.mpq.part.info.new"), "30");
    CHECK(t.tServer.Start(t.tConfig));
    CHECK(Soon([&] { return t.tServer.GetStatus().bHaveAll; }));
    CHECK(ReadFile(t.Data("d2exp.mpq")) == sFile);
    CHECK(!Exists(t.Data("d2exp.mpq.part.info")));
    CHECK(!Exists(t.Data("d2video.mpq.part")) && !Exists(t.Data("d2video.mpq.part.info")));
    CHECK_IS(ReadFile(t.Data("d2xvideo.mpq.part")).size(), 2000u);
    t.tServer.Stop();
    // A part nobody came back for in a week.
    timespec aOld[2] = {};
    aOld[0].tv_sec = aOld[1].tv_sec = time(nullptr) - 8 * 24 * 3600;
    utimensat(AT_FDCWD, t.Data("d2xvideo.mpq.part").c_str(), aOld, 0);
    CHECK(t.tServer.Start(t.tConfig));
    CHECK(Soon([&] { return !Exists(t.Data("d2xvideo.mpq.part")) && !Exists(t.Data("d2xvideo.mpq.part.info")); }));
    CHECK(Soon([&] { return Names(t.tConfig.sDataDir).size() == 9; }));
}

// What a power loss leaves: the part has its length, but what was not synced is a hole, except for the end.
void TestPowerLoss() {
    Phone t;
    t.Enter();
    const std::string sFile = MakeArchive(300000, 5), sBegin = t.Line("d2data", sFile);
    const std::string sPart = t.Data("d2data.mpq.part"), sInfo = t.Data("d2data.mpq.part.info");
    const auto Part = [&](size_t nFrom, size_t nLeftOut) {
        const std::string sRaw = t.Post("/api/chunk?f=d2data&o=" + std::to_string(nFrom), sFile.substr(nFrom));
        auto pClient = std::make_unique<Client>(t.Port());
        pClient->Send(sRaw.substr(0, sRaw.size() - nLeftOut));
        CHECK(Soon([&] { return t.tServer.GetStatus().nBytes == static_cast<int64_t>(300000 - nLeftOut); }));
        return pClient;
    };
    CHECK_IS(t.Send("/api/begin", sBegin).nCode, 200);
    CHECK_IS(t.Chunk("d2data", 0, sFile.substr(0, 100000)).nCode, 200);
#if defined(__linux__)
    CHECK_IS(g_nSyncedSize.load(), 100000);
#endif
    std::unique_ptr<Client> pClient = Part(100000, 50000);
    const std::string sNoted = ReadFile(sInfo);
    for (size_t nLength : {size_t(250000), size_t(300000)}) {
        Phone u(false);
        std::string sHole = sFile.substr(0, nLength);
        std::fill(sHole.begin() + 100000, sHole.end() - 70000, '\0');
        WriteFile(u.Data("d2data.mpq.part"), sHole);
        WriteFile(u.Data("d2data.mpq.part.info"), sNoted);
        CHECK(u.tServer.Start(u.tConfig));
        u.Enter();
        CHECK(!Exists(u.Data("d2data.mpq")));
        const Reply r = u.Send("/api/begin", sBegin);
        const size_t nOffset = Has(r.sBody, "\"offset\":100000,") ? 100000 : 250000;
        CHECK_IS(nOffset, 100000u);
        u.Chunk("d2data", nOffset, sFile.substr(nOffset));
        CHECK(ReadFile(u.Data("d2data.mpq")) == sFile);
    }
    // A piece that breaks off counts once it is on the disk; so do Cancel and Stop.
    pClient->Close();
    CHECK(Soon([&] { return ReadFile(sInfo) == Info(300000, 7, 250000); }));
    CHECK_IS(t.Send("/api/begin", sBegin).nCode, 200);
    pClient = Part(250000, 40000);
    t.tServer.Cancel();
    CHECK(Soon([&] { return ReadFile(sInfo) == Info(300000, 7, 260000); }));
    CHECK_IS(t.Send("/api/begin", sBegin).nCode, 200);
    pClient = Part(260000, 30000);
    t.tServer.Stop();
    CHECK_IS(ReadFile(sInfo), Info(300000, 7, 270000));
    CHECK(ReadFile(sPart) == sFile.substr(0, 270000));
#if defined(__linux__)
    CHECK_IS(g_nSyncedSize.load(), 270000);
#endif
}

// Start and Stop are called where the screen is drawn: neither waits for more than one file's sync.
void TestSlowDisk() {
#if defined(__linux__)
    const std::string sFile = MakeArchive(3000, 1);
    const OtherOriginal tOriginal(sFile);
    Phone t(false);
    for (const FileInfo& tFile : kFiles) {
        WriteFile(t.Data(tFile.szFile) + ".part", sFile);
        WriteFile(t.Data(tFile.szFile) + ".part.info", Info(3000, 7, 3000));
    }
    const auto Took = [](const std::function<void()>& pfnDo) {
        const auto tStart = std::chrono::steady_clock::now();
        pfnDo();
        return std::chrono::duration<double>(std::chrono::steady_clock::now() - tStart).count();
    };
    g_nSyncMs = 200;
    CHECK(Took([&] { t.tServer.Start(t.tConfig); }) < 0.2);
    CHECK(Took([&] { t.tServer.Stop(); }) < 1.5);
    CHECK(!t.tServer.GetStatus().bHaveAll);
    g_nSyncMs = 0;
    CHECK(t.tServer.Start(t.tConfig));
    CHECK(Soon([&] { return t.tServer.GetStatus().bHaveAll; }));
    // With a piece on its way to the disk.
    const std::string sLarge = MakeArchive(300000, 2);
    t.Enter();
    CHECK_IS(t.Send("/api/begin", t.Line("d2data", sLarge)).nCode, 200);
    g_nSyncMs = 200;
    Client tClient(t.Port());
    tClient.Send(t.Post("/api/chunk?f=d2data&o=0", sLarge.substr(0, 200000)));
    CHECK(Took([&] { t.tServer.Stop(); }) < 2);
    g_nSyncMs = 0;
#endif
}

void TestNotMoved() {
    Phone t;
    t.Enter();
    const std::string sFile = MakeArchive(3000, 1), sOld = MakeArchive(2000, 2), sBegin = t.Line("d2data", sFile);
    // A folder in its place: the file can't be moved there. Neither the new one nor the old one is lost by that.
    WriteFile(t.Data("D2DATA.MPQ"), sOld);
    if (Exists(t.Data("d2data.mpq"))) {
        printf("NotMoved: skipped, this storage ignores case\n");
        return;
    }
    mkdir(t.Data("d2data.mpq").c_str(), 0755);
    CHECK_IS(t.Send("/api/begin", sBegin).nCode, 200);
    CHECK_IS(t.Chunk("d2data", 0, sFile).sBody, "{\"error\":\"write\"}");
    CHECK(t.Is(State::BadFile));
    CHECK_IS(t.tServer.GetStatus().sTitle, "One file was not saved");
    CHECK(ReadFile(t.Data("D2DATA.MPQ")) == sOld);
    CHECK(ReadFile(t.Data("d2data.mpq.part")) == sFile);
    CHECK_IS(t.Send("/api/begin", sBegin).sBody, "{\"files\":[{\"name\":\"d2data\",\"skip\":true}]}");
    CHECK(ReadFile(t.Data("d2data.mpq.part")) == sFile);
    CHECK(Has(t.Get("/api/status").sBody, "\"bad\":[\"d2data\"]"));
    // With the way free it goes there without being sent again, and only then the old one goes.
    rmdir(t.Data("d2data.mpq").c_str());
    CHECK_IS(t.Send("/api/begin", sBegin).sBody, "{\"files\":[{\"name\":\"d2data\",\"skip\":true}]}");
    CHECK(ReadFile(t.Data("d2data.mpq")) == sFile);
    CHECK_IS(Names(t.tConfig.sDataDir).size(), 1u);

    // A second name of the new file itself, as storage that ignores case shows it, stays.
    CHECK_IS(t.Send("/api/begin", t.Line("d2sfx", sFile)).nCode, 200);
    CHECK_IS(t.Chunk("d2sfx", 0, sFile.substr(0, 1000)).nCode, 200);
    CHECK(link(t.Data("d2sfx.mpq.part").c_str(), t.Data("D2SFX.MPQ").c_str()) == 0);
    CHECK_IS(t.Chunk("d2sfx", 1000, sFile.substr(1000)).nCode, 200);
    CHECK(ReadFile(t.Data("d2sfx.mpq")) == sFile && ReadFile(t.Data("D2SFX.MPQ")) == sFile);
}

void TestArchives() {
    Phone t(false);
    const std::string sPath = t.Data("x.mpq"), sGood = MakeArchive(3000, 1);
    const auto StateOf = [&](const std::string& s) {
        WriteFile(sPath, s);
        return CheckArchive(sPath);
    };
    int64_t nSize = 0;
    CHECK(CheckArchive(sPath) == FileState::Missing);
    CHECK(CheckArchive(t.tConfig.sDataDir) == FileState::Damaged);
    CHECK(StateOf(sGood) == FileState::Whole);
    CHECK(CheckArchive(sPath, &nSize) == FileState::Whole && nSize == 3000);
    CHECK(StateOf(sGood + "more") == FileState::Whole);
    CHECK(StateOf(MakeArchive(3000, 1, 15)) == FileState::Whole);
    CHECK(StateOf(MakeArchive(3000, 1, 0xFFFFFFFEu)) == FileState::Whole);
    CHECK(StateOf(MakeArchive(3000, 1, 16)) == FileState::Damaged);
    CHECK(StateOf("") == FileState::Damaged);
    CHECK(StateOf(sGood.substr(0, 31)) == FileState::Damaged);
    CHECK(StateOf(sGood.substr(0, 2999)) == FileState::Damaged);
    CHECK(StateOf(std::string(3000, '\0')) == FileState::Damaged);
    const struct {
        size_t nAt;
        uint32_t nValue;
    } aChanges[] = {{0, 0},
                    {4, 0},
                    {4, 44},
                    {8, 3001},
                    {8, 0xFFFFFFFFu},
                    {8, 0},
                    {12, 3u << 16 | 1},
                    {12, 16u << 16},
                    {16, 0},
                    {16, 31},
                    {16, 2745},
                    {16, 0xFFFFFFF0u},
                    {20, 0},
                    {20, 2745},
                    {20, 0xFFFFFFF0u},
                    {24, 0},
                    {24, 15},
                    {24, 64},
                    {24, 0x10000000},
                    {24, 0x80000000u},
                    {28, 0},
                    {28, 17},
                    {28, 0xFFFFFFFFu}};
    for (const auto& tChange : aChanges) {
        std::string s = sGood;
        Put32(&s, tChange.nAt, tChange.nValue);
        Check(StateOf(s) == FileState::Damaged, __LINE__,
              std::to_string(tChange.nAt) + " set to " + std::to_string(tChange.nValue));
    }
    CHECK_IS(Crc32(0, "123456789", 9), 0xCBF43926u);
    CHECK_IS(Crc32(Crc32(0, "1234", 4), "56789", 5), 0xCBF43926u);
}

void TestDamaged() {
    Phone t;
    t.PutAll();
    unlink(t.Data("d2exp.mpq").c_str());
    unlink(t.Data("d2music.mpq").c_str());
    t.Enter();
    const std::string sGood = MakeArchive(3000, 1), sCut = MakeArchive(3000, 1).substr(0, 2500);
    std::string sBroken = sGood;
    sBroken[0] = 'X';
    CHECK_IS(t.Send("/api/begin", t.Line("d2music", sBroken) + t.Line("d2exp", sGood)).nCode, 200);
    Reply r = t.Chunk("d2music", 0, sBroken);
    CHECK_IS(r.nCode, 422);
    CHECK_IS(r.sBody, "{\"error\":\"bad\"}");
    CHECK(!Exists(t.Data("d2music.mpq.part")) && !Exists(t.Data("d2music.mpq.part.info")) &&
          !Exists(t.Data("d2music.mpq")));
    CHECK(t.Is(State::Copying));
    CHECK(Soon([&] { return t.tServer.GetStatus().nDone == 1; }));
    CHECK_IS(t.tServer.GetStatus().nBytes, 3000);
    CHECK_IS(t.Chunk("d2music", 0, sBroken).nCode, 422);

    // The page comes back after a break and leaves the bad one out: it stays bad and counted, and is not missing too.
    CHECK_IS(t.Send("/api/begin", t.Line("d2exp", sGood)).nCode, 200);
    r = t.Get("/api/status");
    CHECK(Has(r.sBody, "\"state\":\"copying\""));
    CHECK(Has(r.sBody,
              "\"done\":1,\"count\":2,\"bytes\":3000,\"totalBytes\":6000,\"missing\":[],\"bad\":[\"d2music\"]}"));
    CHECK_IS(t.Chunk("d2exp", 0, sGood).nCode, 200);
    CHECK(t.Is(State::BadFile));
    r = t.Get("/api/status");
    CHECK(Has(r.sBody, "\"state\":\"badfile\"") && Has(r.sBody, "\"missing\":[],\"bad\":[\"d2music\"]}"));
    Status s = t.tServer.GetStatus();
    CHECK_IS(s.sTitle, "One file is damaged");
    CHECK_IS(s.sText,
             "d2music.mpq is damaged or not a whole Diablo II file. Send it again. If it happens again, repair or "
             "reinstall Diablo II on your PC.");
    CHECK_IS(s.sNote, "The other files are saved.");
    // Declared again: no longer bad. Cut short this time.
    CHECK_IS(t.Send("/api/begin", t.Line("d2music", sCut)).nCode, 200);
    CHECK(Has(t.Get("/api/status").sBody, "\"bad\":[]"));
    CHECK_IS(t.Chunk("d2music", 0, sCut).nCode, 422);
    CHECK(t.Is(State::BadFile));
    t.tServer.SendAgain();
    CHECK(t.Is(State::Waiting));
    CHECK(Has(t.Get("/api/status").sBody, "\"bad\":[]"));
    CHECK_IS(t.Send("/api/begin", t.Line("d2music", sGood)).nCode, 200);
    CHECK_IS(t.Chunk("d2music", 0, sGood).nCode, 200);
    CHECK(t.Is(State::Ready));
    CHECK(t.tServer.GetStatus().bHaveAll);
    // A bad video leaves the game playable.
    CHECK_IS(t.Send("/api/begin", t.Line("d2video", sBroken)).nCode, 200);
    CHECK_IS(t.Chunk("d2video", 0, sBroken).nCode, 422);
    CHECK(t.Is(State::BadFile));
    CHECK(t.tServer.GetStatus().bHaveAll);
}

void TestWords() {
    Phone t;
    Status s = t.tServer.GetStatus();
    CHECK_IS(s.sTitle, "Add your Diablo II files");
    CHECK_IS(s.aSteps[0], "Use a PC on the same Wi-Fi as this phone.");
    CHECK_IS(s.aSteps[1], "Open this address in its web browser.");
    CHECK_IS(s.aSteps[2], "Type the PIN, then drag in your Diablo II folder.");
    CHECK_IS(s.sNote, "Waiting for your PC…");
    t.Enter();
    CHECK_IS(t.Send("/api/begin", "").sBody, "{\"files\":[]}");
    CHECK(t.Is(State::Missing));
    s = t.tServer.GetStatus();
    CHECK_IS(s.sTitle, "No Diablo II files found");
    CHECK(Has(s.sText, "wrong"));
    CHECK_IS(s.sNote, "");

    t.PutAll();
    const std::string sWhole = MakeArchive(2000, 1);
    unlink(t.Data("d2exp.mpq").c_str());
    CHECK(Has(t.Send("/api/begin", t.Line("d2data", sWhole)).sBody, "\"skip\":true"));
    CHECK(Soon([&] { return t.tServer.GetStatus().sTitle == "One file is missing"; }));
    s = t.tServer.GetStatus();
    CHECK(s.eState == State::Missing);
    CHECK_IS(
        s.sText,
        "Your folder has no d2exp.mpq. That file comes with Lord of Destruction, so the expansion may not be installed "
        "on your PC.");
    CHECK_IS(s.sNote, "The other files are saved. You only need to send this one.");
    CHECK(Has(t.Get("/api/status").sBody, "\"missing\":[\"d2exp\"]"));

    unlink(t.Data("d2xmusic.mpq").c_str());
    unlink(t.Data("d2xtalk.mpq").c_str());
    CHECK_IS(t.Send("/api/begin", t.Line("d2data", sWhole)).nCode, 200);
    CHECK(Soon([&] { return t.tServer.GetStatus().sTitle == "3 files are missing"; }));
    CHECK_IS(t.tServer.GetStatus().sText,
             "Your folder has no d2exp.mpq, d2xmusic.mpq and d2xtalk.mpq. Those files come with Lord of "
             "Destruction, so the expansion may not be installed on your PC.");
    unlink(t.Data("d2sfx.mpq").c_str());
    CHECK_IS(t.Send("/api/begin", t.Line("d2data", sWhole)).nCode, 200);
    CHECK(Soon([&] { return Has(t.tServer.GetStatus().sText, "Some of them come with Lord of Destruction"); }));
    t.PutAll();
    unlink(t.Data("d2sfx.mpq").c_str());
    CHECK_IS(t.Send("/api/begin", t.Line("d2data", sWhole)).nCode, 200);
    CHECK(Soon([&] { return !Has(t.tServer.GetStatus().sText, "Lord of Destruction"); }));

    // Sizes as the player sees them; the server only believes what it is told here.
    CHECK_IS(t.Send("/api/begin", "d2music 900000000 7\nd2video 550000000 7\n").nCode, 200);
    CHECK(Soon([&] { return t.tServer.GetStatus().sProgress == "0.0 of 1.5 GB"; }));
    CHECK_IS(t.Send("/api/begin", "d2sfx 48927126 7\n").nCode, 200);
    CHECK(Soon([&] { return t.tServer.GetStatus().sProgress == "0 of 49 MB"; }));
    // Silence changes the note and nothing else.
    t.nNow += 10000;
    CHECK(Soon([&] { return t.tServer.GetStatus().sNote == "Waiting for your PC…"; }));
    CHECK(t.tServer.GetStatus().eState == State::Copying);
    CHECK_IS(t.Chunk("d2sfx", 0, "x").nCode, 200);
    CHECK(Soon([&] { return t.tServer.GetStatus().sNote == "Keep this screen open until it is done."; }));
    t.nNow += 3600000;
    CHECK(Soon([&] { return t.tServer.GetStatus().sNote == "Waiting for your PC…"; }));
    CHECK(t.tServer.GetStatus().eState == State::Copying);
}

void TestSpace() {
    Phone t;
    t.Enter();
    const std::string sFile = MakeArchive(3000000, 1), sBegin = t.Line("d2data", sFile) + t.Line("d2sfx", sFile);
    t.nFree = 206000000 - 1;
    Reply r = t.Send("/api/begin", sBegin);
    CHECK_IS(r.nCode, 507);
    CHECK_IS(r.sBody, "{\"error\":\"space\",\"need\":206000000,\"free\":205999999}");
    CHECK(t.Is(State::NoSpace));
    Status s = t.tServer.GetStatus();
    CHECK_IS(s.sTitle, "Not enough space");
    CHECK_IS(
        s.sText,
        "The files need 206 MB and this phone has 205 MB free. Delete something you don't need, then send them again.");
    CHECK(Has(t.Get("/api/status").sBody, "\"state\":\"nospace\""));
    CHECK_IS(t.Chunk("d2data", 0, "x").nCode, 409);
    t.nFree = 206000000;
    CHECK_IS(t.Send("/api/begin", sBegin).nCode, 200);
    // What is here already is not asked for twice.
    CHECK_IS(t.Chunk("d2data", 0, sFile.substr(0, 1000000)).nCode, 200);
    t.nFree = 205000000;
    CHECK_IS(t.Send("/api/begin", sBegin).nCode, 200);
    // Another app fills the phone while it copies.
    t.nFree = 20000000;
    r = t.Chunk("d2data", 1000000, sFile.substr(1000000));
    CHECK_IS(r.nCode, 507);
    CHECK_IS(Field(r.sBody, "need"), 205000000);
    CHECK(t.Is(State::NoSpace));
    CHECK_IS(ReadFile(t.Data("d2data.mpq.part")).size(), 1000000u);
    CHECK_IS(t.tServer.GetStatus().sNote, "What came in already is saved.");
    // A part of something else makes room.
    t.nFree = 100000000000;
    CHECK(Has(t.Send("/api/begin", sBegin).sBody, "\"offset\":1000000"));
    t.nFree = 1;
    CHECK_IS(t.Send("/api/begin", t.Line("d2char", sFile)).nCode, 507);
    CHECK(!Exists(t.Data("d2data.mpq.part")));
    t.nFree = 100000000000;

    // A write that the system refuses for lack of room.
    CHECK_IS(t.Send("/api/begin", sBegin).nCode, 200);
    signal(SIGXFSZ, SIG_IGN);
    rlimit tOld, tSmall;
    getrlimit(RLIMIT_FSIZE, &tOld);
    tSmall = tOld;
    tSmall.rlim_cur = 1500000;
    setrlimit(RLIMIT_FSIZE, &tSmall);
    r = t.Chunk("d2data", 0, sFile);
    setrlimit(RLIMIT_FSIZE, &tOld);
    CHECK_IS(r.nCode, 507);
    CHECK_IS(Field(r.sBody, "need"), 1500000 + 3000000 + 200000000);
    CHECK(t.Is(State::NoSpace));
    CHECK(Has(t.Send("/api/begin", sBegin).sBody, "\"offset\":1500000"));
    CHECK_IS(t.Chunk("d2data", 1500000, sFile.substr(1500000)).nCode, 200);
    CHECK(ReadFile(t.Data("d2data.mpq")) == sFile);

    // One that it refuses for another reason.
    CHECK(mkdir(t.Data("d2sfx.mpq.part").c_str(), 0755) == 0);
    r = t.Chunk("d2sfx", 0, sFile);
    CHECK_IS(r.sBody, "{\"error\":\"write\"}");
    CHECK(t.Is(State::BadFile));
    CHECK_IS(t.tServer.GetStatus().sTitle, "One file was not saved");
    rmdir(t.Data("d2sfx.mpq.part").c_str());
}

void TestCancel() {
    Phone t;
    t.Enter();
    const std::string sFile = MakeArchive(300000, 1);
    t.tServer.Cancel();
    t.tServer.SendAgain();
    CHECK_IS(t.Send("/api/begin", t.Line("d2data", sFile)).nCode, 200);
    CHECK(t.Is(State::Copying));
    t.tServer.SendAgain();
    CHECK_IS(t.Chunk("d2data", 0, sFile.substr(0, 1000)).nCode, 200);
    CHECK(t.tServer.GetStatus().eState == State::Copying);
    // In the middle of a piece.
    Client tClient(t.Port());
    const std::string sRaw = t.Post("/api/chunk?f=d2data&o=1000", sFile.substr(1000));
    tClient.Send(sRaw.substr(0, sRaw.size() - 200000));
    CHECK(Soon([&] { return t.tServer.GetStatus().nBytes == 100000; }));
    t.tServer.Cancel();
    CHECK(t.Is(State::Waiting));
    CHECK_IS(t.tServer.GetStatus().sNote, "Some files are here already. Your PC only sends the rest.");
    CHECK_IS(t.tServer.GetStatus().nCount, 0);
    tClient.Send(sRaw.substr(sRaw.size() - 200000));
    const Reply r = tClient.Read();
    CHECK_IS(r.nCode, 409);
    CHECK_IS(r.sBody, "{\"error\":\"cancelled\"}");
    CHECK_IS(ReadFile(t.Data("d2data.mpq.part")).size(), 100000u);
    CHECK(Has(t.Get("/api/status").sBody, "\"state\":\"waiting\""));
    CHECK_IS(t.Chunk("d2data", 100000, "x").sBody, "{\"error\":\"cancelled\"}");
    CHECK_IS(t.Chunk("d2data", 0, "x").sBody, "{\"error\":\"cancelled\"}");
    CHECK(Has(t.Send("/api/begin", t.Line("d2data", sFile)).sBody, "\"offset\":100000"));
    CHECK_IS(t.Chunk("d2data", 100000, sFile.substr(100000)).nCode, 200);
    CHECK(ReadFile(t.Data("d2data.mpq")) == sFile);
}

// ---- the connections ----

void TestConnections() {
    Phone t;
    // A hundred that say nothing, and one that never comes to an end.
    std::vector<std::unique_ptr<Client>> aIdle;
    for (int i = 0; i < 100; i++) {
        aIdle.push_back(std::make_unique<Client>(t.Port()));
    }
    Client tSlow(t.Port());
    tSlow.Send("GET / HTTP/1.1\r\nHo");
    CHECK_IS(t.Get("/").nCode, 200);
    CHECK(t.Enter());
    int nClosed = 0;
    for (auto& pIdle : aIdle) {
        nClosed += pIdle->IsClosed(0);
    }
    CHECK(nClosed >= 92);

    const std::string sFile = MakeArchive(300000, 1);
    CHECK_IS(t.Send("/api/begin", t.Line("d2data", sFile)).nCode, 200);
    Client tUpload(t.Port());
    const std::string sRaw = t.Post("/api/chunk?f=d2data&o=0", sFile);
    tUpload.Send(sRaw.substr(0, sRaw.size() - 200000));
    CHECK(Soon([&] { return t.tServer.GetStatus().nBytes == 100000; }));
    // More of them, from many addresses where the machine has those: the upload is never the one to go.
    aIdle.clear();
    const bool bMany = Client(t.Port(), Address(127, 0, 0, 2)).Bound();
    for (int i = 0; i < 100; i++) {
        aIdle.push_back(std::make_unique<Client>(t.Port(), bMany ? Address(127, 0, 3, 1 + i % 20) : ""));
    }
    for (int i = 0; i < 5; i++) {
        t.nNow += 9000;
        tSlow.Send("s");
        tUpload.Send(sRaw.substr(sRaw.size() - 200000 + static_cast<size_t>(i) * 40000, 40000));
        CHECK(Soon([&] { return t.tServer.GetStatus().nBytes >= (i < 4 ? 140000 + i * 40000 : 0); }));
        CHECK_IS(t.Get("/").nCode, 200);
    }
    CHECK_IS(tUpload.Read().sBody, "{\"offset\":300000,\"done\":true}");
    CHECK(ReadFile(t.Data("d2data.mpq")) == sFile);
    CHECK(tSlow.IsClosed());
}

void TestTimes() {
    Phone t;
    t.Enter();
    const std::string sFile = MakeArchive(3000, 1), sStatus = t.Head("GET /api/status") + "\r\n";
    CHECK_IS(t.Send("/api/begin", t.Line("d2data", sFile)).nCode, 200);
    Client tNothing(t.Port()), tHead(t.Port()), tBody(t.Port()), tUpload(t.Port()), tKept(t.Port());
    tHead.Send("GET / HT");
    const std::string sPin = t.Post("/api/pin", "123456"), sRaw = t.Post("/api/chunk?f=d2data&o=0", sFile);
    tBody.Send(sPin.substr(0, sPin.size() - 1));
    tUpload.Send(sRaw.substr(0, sRaw.size() - 1000));
    CHECK(Soon([&] { return t.tServer.GetStatus().nBytes == 2000; }));
    tKept.Send(sStatus);
    CHECK_IS(tKept.Read().nCode, 200);
    t.nNow += 9000;
    std::this_thread::sleep_for(std::chrono::milliseconds(300));
    // A byte now and then does not buy more time.
    tHead.Send("T");
    CHECK(!tNothing.IsClosed(20) && !tHead.IsClosed(20) && !tBody.IsClosed(20));
    t.nNow += 1000;
    CHECK(tNothing.IsClosed() && tHead.IsClosed() && tBody.IsClosed());
    CHECK(!tUpload.IsClosed(20) && !tKept.IsClosed(20));
    tKept.Send(sStatus.substr(0, 10));
    t.nNow += 10000;
    CHECK(tUpload.IsClosed());
    // The clock may have moved before those ten bytes were read, and their time began then.
    std::this_thread::sleep_for(std::chrono::milliseconds(300));
    t.nNow += 10000;
    CHECK(tKept.IsClosed());
    CHECK_IS(t.tServer.GetStatus().nBytes, 2000);
}

void TestHttp() {
    Phone t;
    t.Enter();
    const std::string sHost = "Host: " + t.Authority() + "\r\n", sOrigin = "Origin: http://" + t.Authority() + "\r\n";
    const std::string sToken = "X-D2P-Token: " + t.sToken + "\r\n", sGet = "GET / HTTP/1.1\r\n" + sHost;
    const std::string sPost = "POST /api/begin HTTP/1.1\r\n" + sHost + sOrigin + sToken;
    const struct {
        std::string sRaw;
        int nCode;
    } aCases[] = {
        {sGet + "\r\n", 200},
        {sGet + "Content-Length: 0\r\n\r\n", 200},
        {"GET  / HTTP/1.1\r\n" + sHost + "\r\n", 400},
        {"GET /  HTTP/1.1\r\n" + sHost + "\r\n", 400},
        {"GET / HTTP/1.1 \r\n" + sHost + "\r\n", 505},
        {"GET /\r\n" + sHost + "\r\n", 400},
        {"GET\r\n\r\n", 400},
        {"\r\n\r\n", 400},
        {"\r\n" + sGet + "\r\n", 400},
        {"get / HTTP/1.1\r\n" + sHost + "\r\n", 400},
        {"GET / HTTP/1.0\r\n" + sHost + "\r\n", 505},
        {"GET / HTTP/2.0\r\n" + sHost + "\r\n", 505},
        {"GET / FTP/1.1\r\n" + sHost + "\r\n", 400},
        {"GET http://" + t.Authority() + "/ HTTP/1.1\r\n" + sHost + "\r\n", 400},
        {"GET * HTTP/1.1\r\n" + sHost + "\r\n", 400},
        {"GET /\x01 HTTP/1.1\r\n" + sHost + "\r\n", 400},
        {"GET /\xC3\xA9 HTTP/1.1\r\n" + sHost + "\r\n", 400},
        {"GET /#x HTTP/1.1\r\n" + sHost + "\r\n", 400},
        {"HEAD / HTTP/1.1\r\n" + sHost + "\r\n", 405},
        {"PUT / HTTP/1.1\r\n" + sHost + "\r\n", 405},
        {"DELETE / HTTP/1.1\r\n" + sHost + "\r\n", 405},
        {"OPTIONS / HTTP/1.1\r\n" + sHost + "\r\n", 405},
        {"TRACE / HTTP/1.1\r\n" + sHost + "\r\n", 405},
        {"CONNECT / HTTP/1.1\r\n" + sHost + "\r\n", 405},
        {"POST / HTTP/1.1\r\n" + sHost + sOrigin + "Content-Length: 0\r\n\r\n", 405},
        {"GET /api/begin HTTP/1.1\r\n" + sHost + sToken + "\r\n", 405},
        {"GET / HTTP/1.1\n" + sHost + "\r\n", 400},
        {"GET / HTTP/1.1\r\nHost: " + t.Authority() + "\n\r\n", 400},
        {sGet + "Bad\r\n\r\n", 400},
        {sGet + ": x\r\n\r\n", 400},
        {sGet + "A b: x\r\n\r\n", 400},
        {sGet + "A : x\r\n\r\n", 400},
        {sGet + "A: x\r\n folded\r\n\r\n", 400},
        {sGet + "A: x\ry\r\n\r\n", 400},
        {sGet + std::string("A: x\0y\r\n\r\n", 10), 400},
        {sGet + std::string("A\0: x\r\n\r\n", 9), 400},
        {sGet + "Content-Length: 5\r\n\r\nhello", 400},
        {sGet + "Transfer-Encoding: chunked\r\n\r\n0\r\n\r\n", 501},
        {sPost + "\r\n", 411},
        {sPost + "Transfer-Encoding: chunked\r\n\r\n0\r\n\r\n", 501},
        {sPost + "Content-Length: 0\r\nTransfer-Encoding: chunked\r\n\r\n0\r\n\r\n", 501},
        {sPost + "transfer-encoding: identity\r\nContent-Length: 0\r\n\r\n", 501},
        {sPost + "Content-Length: 0\r\nContent-Length: 0\r\n\r\n", 400},
        {sPost + "Content-Length: 0, 0\r\n\r\n", 400},
        {sPost + "Content-Length: -1\r\n\r\n", 400},
        {sPost + "Content-Length: +1\r\n\r\nx", 400},
        {sPost + "Content-Length: 0x1\r\n\r\nx", 400},
        {sPost + "Content-Length: \r\n\r\n", 400},
        {sPost + "Content-Length: 1 1\r\n\r\n", 400},
        {sPost + "Content-Length: 99999999999999999999\r\n\r\n", 400},
        {sPost + "Content-Length: 16385\r\n\r\n", 413},
        {sPost + "Content-Length: 0\r\nExpect: something\r\n\r\n", 417},
        {"POST /api/chunk?f=d2data&o=0 HTTP/1.1\r\n" + sHost + sOrigin + sToken + "Content-Length: 8388609\r\n\r\n",
         413},
        {"POST /api/chunk?f=d2data&o=0 HTTP/1.1\r\n" + sHost + sOrigin + sToken + "Content-Length: 0\r\n\r\n", 400},
        {"POST /api/character?n=Abc&r=0 HTTP/1.1\r\n" + sHost + sOrigin + sToken + "Content-Length: 1048577\r\n\r\n",
         413},
        {sGet + "A: " + std::string(9000, 'x') + "\r\n\r\n", 431},
        {"GET /" + std::string(9000, 'x') + " HTTP/1.1\r\n\r\n", 431},
        {std::string("\x16\x03\x01\x02\x00\x01\x00", 7), 400},
        {std::string(1, '\0'), 400},
    };
    for (const auto& tCase : aCases) {
        Client tClient(t.Port());
        tClient.Send(tCase.sRaw);
        const Reply r = tClient.Read();
        Check(
            r.nCode == tCase.nCode, __LINE__,
            tCase.sRaw.substr(0, 120) + "\n  gave " + std::to_string(r.nCode) + ", not " + std::to_string(tCase.nCode));
        if (tCase.nCode != 200) {
            Check(r.bClosed && tClient.IsClosed(), __LINE__, "left open: " + tCase.sRaw.substr(0, 120));
        }
    }
    for (const char* sz : {"", "f=d2data", "o=0", "f=d2data&o=", "f=&o=0", "f=d2data&o=0&x=1", "f=d2data&f=d2data",
                           "o=0&o=0", "f=d2data&o=-1", "f=d2data&o=0x0", "f=d2data&o=1e3",
                           "f=d2data&o=99999999999999999999", "F=d2data&O=0", "&&&&&&"}) {
        Check(t.Send(std::string("/api/chunk?") + sz, "x").nCode == 400, __LINE__, sz);
    }
    // In single bytes; then two requests at once, the first with a body.
    Client tSlow(t.Port());
    for (char c : t.Post("/api/begin", "")) {
        tSlow.Send(std::string(1, c));
    }
    CHECK_IS(tSlow.Read().nCode, 200);
    tSlow.Send(t.Post("/api/begin", "d2data 1000 7\n") + t.Head("GET /api/status") + "\r\n" +
               t.Head("GET /", "Connection: close\r\n") + "\r\n" + t.Head("GET /") + "\r\n");
    CHECK(Has(tSlow.Read().sBody, "\"files\":[{\"name\":\"d2data\",\"skip\":false"));
    CHECK(Has(tSlow.Read().sBody, "\"state\":\"copying\""));
    const Reply tLast = tSlow.Read();
    CHECK(tLast.nCode == 200 && tLast.bClosed);
    CHECK(tSlow.IsClosed());
    // A client that goes away before its answer is sent.
    for (int i = 0; i < 20; i++) {
        Client tGone(t.Port());
        tGone.Send(sGet + "\r\n" + sGet + "\r\n" + sGet + "\r\n");
    }
    // curl's way with a large body.
    Client tExpect(t.Port());
    tExpect.Send(sPost + "Content-Length: 14\r\nExpect: 100-continue\r\n\r\n");
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
    tExpect.Send("d2data 1000 7\n");
    CHECK_IS(tExpect.Read().nCode, 200);
}

int Threads() {
#if defined(__linux__)
    return static_cast<int>(Names("/proc/self/task").size());
#else
    return 1;
#endif
}

// Asking doesn't wait for a slow step, and Stop still waits for all of it.
void TestAskToStop() {
#if defined(__linux__)
    const std::string sFile = MakeArchive(3000, 1);
    Phone t(false);
    WriteFile(t.Data("d2data.mpq.part"), sFile);
    WriteFile(t.Data("d2data.mpq.part.info"), Info(3000, 7, 3000));
    t.tServer.AskToStop();
    const auto Took = [](const std::function<void()>& pfnDo) {
        const auto tStart = std::chrono::steady_clock::now();
        pfnDo();
        return std::chrono::duration<double>(std::chrono::steady_clock::now() - tStart).count();
    };
    g_nSyncMs = 600;
    CHECK(t.tServer.Start(t.tConfig));
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
    CHECK(Took([&] { t.tServer.AskToStop(); }) < 0.1);
    CHECK(Took([&] { t.tServer.AskToStop(); }) < 0.1);
    CHECK(t.tServer.GetStatus().eState != State::Stopped);
    CHECK(Took([&] { t.tServer.Stop(); }) > 0.2);
    CHECK(t.tServer.GetStatus().eState == State::Stopped);
    g_nSyncMs = 0;
    CHECK(t.tServer.Start(t.tConfig));
    CHECK(Soon([&] { return t.tServer.GetStatus().eState == State::Waiting; }));
#endif
}

// The phone's screen and its worker at the same time; ThreadSanitizer tells more than the checks.
void TestCallsBesideStop() {
    Phone t(false);
    t.PutAll();
    std::atomic<bool> bDone{false};
    std::atomic<int> nCalls{0};
    std::vector<std::thread> aThreads;
    for (int i = 0; i < 2; i++) {
        aThreads.emplace_back([&] {
            while (!bDone) {
                t.tServer.SetForeground(false);
                t.tServer.Cancel();
                t.tServer.SendAgain();
                t.tServer.SetForeground(true);
                t.tServer.AskToStop();
                nCalls += !t.tServer.GetStatus().sTitle.empty();
            }
        });
    }
    aThreads.emplace_back([&] {
        while (!bDone) {
            t.tServer.Stop();
            std::this_thread::sleep_for(std::chrono::milliseconds(3));
        }
    });
    for (int i = 0; i < 100; i++) {
        CHECK(t.tServer.Start(t.tConfig));
        std::this_thread::sleep_for(std::chrono::milliseconds(i % 3));
        if (i % 2) {
            t.tServer.Stop();
            CHECK(t.tServer.GetStatus().eState != State::Waiting);
        }
    }
    bDone = true;
    for (std::thread& tThread : aThreads) {
        tThread.join();
    }
    CHECK(nCalls > 0);
    // And it still works.
    CHECK(t.tServer.Start(t.tConfig));
    CHECK(t.Is(State::Waiting));
    t.tServer.AskToStop();
    CHECK(t.Is(State::Stopped));
}

void TestStop() {
    // The lowest of several counts: a thread that has been joined can still be listed for a moment.
    std::thread([] {}).join();
    int nBefore = Threads();
    for (int i = 0; i < 20; i++) {
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
        nBefore = std::min(nBefore, Threads());
    }
    Phone t;
    const int nPort = t.Port();
    Client tOpen(nPort);
    CHECK(tOpen.Connected());
    CHECK_IS(t.Get("/").nCode, 200);
    t.tServer.Stop();
    CHECK(tOpen.IsClosed());
    CHECK(!Client(nPort).Connected());
    CHECK(Soon([&] { return Threads() == nBefore; }));
    CHECK(t.tServer.GetStatus().eState == State::Stopped);
    t.tServer.Stop();
    t.tServer.Cancel();
    t.tServer.SetForeground(false);
    // The same port again at once; and when it is taken, the next one.
    t.tConfig.nPort = nPort;
    CHECK(t.tServer.Start(t.tConfig));
    CHECK_IS(t.Port(), nPort);
    Phone tSecond(false);
    tSecond.tConfig.nPort = nPort;
    CHECK(tSecond.tServer.Start(tSecond.tConfig));
    CHECK(tSecond.Port() > nPort && tSecond.Port() < nPort + 10);
    for (int i = 0; i < 20; i++) {
        CHECK(t.tServer.Start(t.tConfig));
    }
    {
        Server tNever;
        CHECK(tNever.GetStatus().eState == State::Stopped);
    }
}

void TestBackground() {
    Phone t;
    const std::string sFile = MakeArchive(300000, 1);
    t.tServer.SetForeground(false);
    CHECK(t.Is(State::Stopped));
    CHECK(!t.tServer.GetStatus().sTitle.empty());

    const auto Upload = [&] {
        CHECK(t.tServer.Start(t.tConfig));
        t.sToken.clear();
        t.Enter();
        CHECK_IS(t.Send("/api/begin", t.Line("d2data", sFile)).nCode, 200);
        CHECK_IS(t.Chunk("d2data", 0, sFile.substr(0, 1000)).nCode, 200);
    };
    // A copy under way goes on for a minute.
    Upload();
    t.tServer.SetForeground(false);
    size_t nAt = 1000;
    for (int i = 0; i < 6; i++) {
        t.nNow += 9900;
        CHECK_IS(t.Chunk("d2data", nAt, sFile.substr(nAt, 1000)).nCode, 200);
        nAt += 1000;
    }
    t.nNow += 600;
    CHECK(t.Is(State::Stopped));
    CHECK_IS(ReadFile(t.Data("d2data.mpq.part")).size(), nAt);
    // Back in time, and it was nothing.
    Upload();
    t.tServer.SetForeground(false);
    t.nNow += 9000;
    CHECK_IS(t.Chunk("d2data", 1000, sFile.substr(1000, 1000)).nCode, 200);
    t.tServer.SetForeground(true);
    t.nNow += 600000;
    std::this_thread::sleep_for(std::chrono::milliseconds(300));
    CHECK(t.tServer.GetStatus().eState == State::Copying);
    // Nothing comes in for ten seconds.
    t.tServer.SetForeground(false);
    CHECK(t.Is(State::Stopped));
    // Frozen meanwhile: what came in for the server is not served any more.
    Upload();
    Client tClient(t.Port());
    t.tServer.SetForeground(false);
    t.nNow += 60000;
    tClient.Send(t.Head("GET /") + "\r\n");
    CHECK_IS(tClient.Read().nCode, 0);
    CHECK(t.Is(State::Stopped));
}

void TestNetwork() {
    CHECK(InSubnet(Number(192, 168, 1, 77), Number(192, 168, 1, 23), 0xFFFFFF00));
    CHECK(!InSubnet(Number(192, 168, 2, 77), Number(192, 168, 1, 23), 0xFFFFFF00));
    CHECK(InSubnet(Number(192, 168, 2, 77), Number(192, 168, 1, 23), 0xFFFF0000));
    CHECK(!InSubnet(Number(8, 8, 8, 8), Number(192, 168, 1, 23), 0xFFFFFF00));
    CHECK(InSubnet(Number(10, 1, 2, 3), Number(10, 1, 2, 3), 0xFFFFFFFF));

    const uint32_t nWifi = Number(192, 168, 1, 23), nOther = Number(10, 0, 0, 5);
    const auto Picks = [](const std::string& sName, uint32_t nAddress, bool bUp = true) {
        return PickInterface({{sName, nAddress, 0xFFFFFF00, bUp}}, 0) != nullptr;
    };
    for (const char* sz : {"wlan0", "wlan1", "swlan0", "ap0", "en0", "en1", "eth0", "bridge100", "softap0"}) {
        Check(Picks(sz, nWifi) && !Picks(sz, nWifi, false), __LINE__, sz);
    }
    for (const char* sz : {"rmnet0", "rmnet_data1", "ccmni0", "pdp_ip0", "tun0", "ppp0", "utun3", "ipsec0", "lo",
                           "apn0", "p2p0", "v4-rmnet0", "", "xwlan0", "tailscale0"}) {
        Check(!Picks(sz, nWifi), __LINE__, sz);
    }
    CHECK(Picks("wlan0", Number(10, 0, 0, 1)) && Picks("wlan0", Number(172, 16, 0, 1)) &&
          Picks("wlan0", Number(172, 31, 255, 1)));
    for (uint32_t n :
         {Number(8, 8, 8, 8), Number(172, 15, 0, 1), Number(172, 32, 0, 1), Number(192, 167, 0, 1),
          Number(192, 169, 0, 1), Number(169, 254, 0, 1), Number(127, 0, 0, 1), Number(100, 64, 0, 1), 0u}) {
        CHECK(!Picks("wlan0", n));
    }
    const std::vector<Interface> aAll = {{"rmnet0", nOther, 0xFF000000, true},
                                         {"eth0", nOther, 0xFFFFFF00, true},
                                         {"ap0", Number(192, 168, 43, 1), 0xFFFFFF00, true},
                                         {"wlan0", nWifi, 0xFFFFFF00, true}};
    const Interface* ptPicked = PickInterface(aAll, 0);
    CHECK(ptPicked && ptPicked->sName == "wlan0");
    // One that is in use stays in use.
    ptPicked = PickInterface(aAll, Number(192, 168, 43, 1));
    CHECK(ptPicked && ptPicked->sName == "ap0");
    ptPicked = PickInterface(aAll, Number(192, 168, 43, 2));
    CHECK(ptPicked && ptPicked->sName == "wlan0");

    // An address this machine does not have: no network, and it goes on trying.
    Phone t(false);
    t.tConfig.sAddress = Address(203, 0, 113, 9);
    CHECK(t.tServer.Start(t.tConfig));
    const Status s = t.tServer.GetStatus();
    CHECK(s.eState == State::NoNetwork && s.sAddress.empty() && s.sTitle == "No Wi-Fi");
    t.tServer.SetForeground(false);
    CHECK(t.Is(State::Stopped));

    // A peer from outside the network of the address, on this machine's own one if it has one.
    Phone tLocal(false);
    tLocal.tConfig.sAddress.clear();
    CHECK(tLocal.tServer.Start(tLocal.tConfig));
    const std::string sAuthority = tLocal.Authority();
    if (sAuthority.empty()) {
        printf("Network: no local network here, the peer's own check is skipped\n");
        return;
    }
    const std::string sAddress = sAuthority.substr(0, sAuthority.find(':'));
    Client tNear(tLocal.Port(), sAddress, sAddress), tFar(tLocal.Port(), Here(), sAddress);
    tNear.Send(tLocal.Head("GET /") + "\r\n");
    CHECK_IS(tNear.Read().nCode, 200);
    if (tFar.Connected()) {
        tFar.Send(tLocal.Head("GET /") + "\r\n");
        CHECK_IS(tFar.Read().nCode, 0);
    }
}

void TestCharacterBodies() {
    Phone t;
    t.Enter();
    CHECK_IS(t.Get("/api/characters").sBody, "{\"characters\":[],\"files\":0}");
    for (const char* sz : {"", "d2s 5\n\nabcd", "d2s 3\n\nabcd", "d2s 4\nabcd", "d2x 4\n\nabcd", "d2s 2\nd2s 2\n\nabcd",
                           "d2s -4\n\nabcd", "d2s4\n\nabcd", "../ 4\n\nabcd", "d2s 4 \n\nabcd",
                           "d2s 999999999999999999\n\nabcd", "ma4 4\n\nabcd"}) {
        Check(t.Send("/api/character?n=Someone&r=0", sz).nCode == 400, __LINE__, sz);
    }
    for (const char* sz : {"n=Someone", "n=Someone&r=2", "n=Someone&r=", "r=0", "n=Someone&r=0&r=1"}) {
        Check(t.Send(std::string("/api/character?") + sz, "d2s 4\n\nabcd").nCode == 400, __LINE__, sz);
    }
    CHECK_IS(t.Send("/api/character?n=Someone&r=0", "d2s 4\n\nabcd").sBody, "{\"error\":\"badsave\"}");
    CHECK(Names(t.tConfig.sSaveDir) == std::set<std::string>{"SharedStash.lock"});
}

std::string PatchChunk(Phone& t, size_t nOffset, const std::string& s) { return t.Chunk("patch_d2", nOffset, s).sBody; }

// What the program ships with; main puts the stand-in in its place.
PatchId g_tShippedPatch;

void TestShippedPatch() {
    std::string s;
    for (const uint8_t n : g_tShippedPatch.aHash) {
        s += "0123456789abcdef"[n >> 4];
        s += "0123456789abcdef"[n & 15];
    }
    CHECK_IS(g_tShippedPatch.nSize, 5727413);
    CHECK_IS(s, "531bad76d520eea8cb0601bea5a40e1ec52f51fe7b94a6892dc483d18170c607");
}

// A whole part that was not the original is sent again without the yes: the file there can be a good one by now.
void TestPatchBadCopy() {
    for (const char* szTime : {" 7", " 0"}) {
        Phone t;
        t.PutAll();
        unlink(t.Data("Patch_D2.mpq").c_str());
        t.Enter();
        const std::string sLine = "patch_d2 2000" + std::string(szTime) + "\n";
        const std::string sAnew =
            "{\"files\":[{\"name\":\"patch_d2\",\"skip\":false,\"offset\":0,\"tail\":0,\"crc\":0}]}";
        CHECK_IS(t.Send("/api/begin", sLine).sBody, sAnew);
        CHECK_IS(PatchChunk(t, 0, OneByteOff()), "{\"error\":\"foreign\"}");
        CHECK(Exists(t.Data("Patch_D2.mpq.part")));
        CHECK_IS(t.Send("/api/begin", sLine).sBody, sAnew);
        CHECK_IS(PatchChunk(t, 0, OriginalPatch()), "{\"offset\":2000,\"done\":true}");
        CHECK(t.Is(State::Ready) && ReadFile(t.Data("Patch_D2.mpq")) == OriginalPatch());
    }
}

void TestTask() {
    Phone t;
    t.PutAll();
    t.tServer.SetTask(Task::AddMod);  // without a shared folder there are no mods
    std::this_thread::sleep_for(std::chrono::milliseconds(300));
    CHECK(t.tServer.GetStatus().eTask == Task::Game && t.Is(State::Waiting));
    t.tConfig.sSharedDir = t.sDir + "/shared";
    CHECK(t.tServer.Start(t.tConfig));
    CHECK(t.tServer.GetStatus().eTask == Task::Game);
    t.Enter();
    const std::string sPin = t.tServer.GetStatus().sPin;
    t.tServer.SetTask(Task::AddMod);
    CHECK(t.Is(State::ModWaiting));
    Status s = t.tServer.GetStatus();
    CHECK(s.eTask == Task::AddMod);
    CHECK_IS(s.sTitle, "Add a mod");
    CHECK_IS(s.aSteps[2], "Drag in the mod's folder or its patch_d2.mpq.");
    CHECK_IS(t.Get("/api/status").nCode, 200);  // the session is as it was
    t.tServer.SetTask(Task::Game);
    CHECK(t.Is(State::Waiting) && t.tServer.GetStatus().eTask == Task::Game && t.tServer.GetStatus().sPin == sPin);
    t.tConfig.eTask = Task::AddMod;
    CHECK(t.tServer.Start(t.tConfig));
    CHECK(t.Is(State::ModWaiting) && !Exists(t.tConfig.sSharedDir));
}

void TestPatch() {
    const char* const szPart = "Patch_D2.mpq.part";
    const std::string sKeep = "{\"files\":[{\"name\":\"patch_d2\",\"skip\":true,\"kept\":true}]}";
    const std::string sAsk = "{\"files\":[{\"name\":\"patch_d2\",\"skip\":true,\"foreign\":true}]}";
    const std::string sForeign = MakeArchive(9000, 2), sLine = "patch_d2 9000 7\n";
    {
        Phone t;
        t.PutAll();
        unlink(t.Data("Patch_D2.mpq").c_str());
        t.Enter();
        CHECK_IS(t.Send("/api/begin", sLine).sBody, sAsk);
        CHECK(t.Is(State::ForeignPatch));
        Status s = t.tServer.GetStatus();
        CHECK_IS(s.sTitle, "This patch file is not the original");
        CHECK_IS(s.sNote, "Answer on your PC.");
        CHECK(!s.bHaveAll && s.nCount == 0);
        const std::string sStatus = t.Get("/api/status").sBody;
        CHECK(Has(sStatus, "\"state\":\"foreignpatch\""));
        CHECK(Has(sStatus, "The original is in a Diablo II 1.14d folder"));
        CHECK_IS(PatchChunk(t, 0, sForeign), "{\"error\":\"foreign\"}");
        CHECK(!Exists(t.Data(szPart)));
        // There is no yes to it any more.
        for (const char* sz : {"/api/begin?m=1", "/api/begin?m=0", "/api/begin?x"}) {
            CHECK_IS(t.Send(sz, sLine).sBody, "{\"error\":\"request\"}");
        }
        CHECK(t.tServer.GetStatus().eState == State::ForeignPatch && !Exists(t.Data(szPart)));
        // One that 0.1.1 took is in use, and the game starts with it.
        WriteFile(t.Data("Patch_D2.mpq"), sForeign);
        CHECK_IS(t.Send("/api/begin", sLine).sBody, "{\"files\":[{\"name\":\"patch_d2\",\"skip\":true}]}");
        CHECK(t.Is(State::Ready) && t.tServer.GetStatus().sNote.empty());
        CHECK_IS(t.Send("/api/begin", "patch_d2 9001 7\n").sBody, sAsk);
        CHECK(ReadFile(t.Data("Patch_D2.mpq")) == sForeign);
        // The original takes its place without a question.
        CHECK(Has(t.Send("/api/begin", t.Line("patch_d2", OriginalPatch())).sBody, "\"skip\":false"));
        CHECK_IS(PatchChunk(t, 0, OriginalPatch()), "{\"offset\":2000,\"done\":true}");
        CHECK(t.Is(State::Ready) && ReadFile(t.Data("Patch_D2.mpq")) == OriginalPatch());
        // And stays.
        for (int i = 0; i < 2; i++) {
            WriteFile(t.Data(szPart), sForeign);
            WriteFile(t.Data("Patch_D2.mpq.part.info"), Info(9000, 7, 9000));
            CHECK_IS(t.Send("/api/begin", sLine).sBody, sKeep);
            CHECK(t.Is(State::Ready));
            CHECK_IS(t.tServer.GetStatus().sNote,
                     "The Patch_D2.mpq in that folder is not the original, so the one on this phone was kept. To play the "
                     "mod, use “Add a mod”.");
            CHECK(!Exists(t.Data(szPart)) && ReadFile(t.Data("Patch_D2.mpq")) == OriginalPatch());
        }
        CHECK_IS(t.Send("/api/begin", t.Line("patch_d2", OriginalPatch())).nCode, 200);
        CHECK(Soon([&] { return t.tServer.GetStatus().sNote.empty(); }));
    }
    // One byte off: only all of it tells.
    Phone t;
    t.PutAll();
    unlink(t.Data("Patch_D2.mpq").c_str());
    t.Enter();
    const std::string sOff = OneByteOff(), sOffLine = t.Line("patch_d2", sOff);
    CHECK(Has(t.Send("/api/begin", sOffLine).sBody, "\"skip\":false"));
    const Reply r = t.Chunk("patch_d2", 0, sOff);
    CHECK_IS(r.nCode, 409);
    CHECK_IS(r.sBody, "{\"error\":\"foreign\"}");
    CHECK(t.Is(State::ForeignPatch) && !Exists(t.Data("Patch_D2.mpq")) && ReadFile(t.Data(szPart)) == sOff);
    CHECK(t.tServer.Start(t.tConfig));
    t.sToken.clear();
    t.Enter();
    CHECK(!Exists(t.Data("Patch_D2.mpq")));
    CHECK(Has(t.Send("/api/begin", sOffLine).sBody, "\"skip\":false,\"offset\":0"));
    CHECK_IS(PatchChunk(t, 0, sOff), "{\"error\":\"foreign\"}");
    // The other files go on beside the question, and what is missing is told after it.
    const std::string sNew = MakeArchive(3000, 4);
    CHECK_IS(t.Send("/api/begin", sOffLine + t.Line("d2exp", sNew)).nCode, 200);
    CHECK_IS(PatchChunk(t, 0, sOff), "{\"error\":\"foreign\"}");
    CHECK(t.tServer.GetStatus().eState == State::Copying);
    CHECK_IS(t.Chunk("d2exp", 0, sNew).nCode, 200);
    CHECK(t.Is(State::ForeignPatch));
    unlink(t.Data("d2sfx.mpq").c_str());
    CHECK_IS(t.Send("/api/begin", sOffLine).nCode, 200);
    CHECK_IS(PatchChunk(t, 0, sOff), "{\"error\":\"foreign\"}");
    CHECK(t.Is(State::ForeignPatch) && !Exists(t.Data("Patch_D2.mpq")));
    // Another folder without a patch, and back to waiting from the phone.
    CHECK_IS(t.Send("/api/begin", sLine).sBody, sAsk);
    CHECK_IS(t.Send("/api/begin", t.Line("d2exp", sNew)).nCode, 200);
    CHECK(t.Is(State::Missing));
    CHECK_IS(t.Send("/api/begin", sLine).sBody, sAsk);
    CHECK(t.Is(State::ForeignPatch));
    t.tServer.SendAgain();
    CHECK(t.Is(State::Waiting));
}

// ---- mods ---- what the server says and takes; the library has tests of its own

void TestModList() {
    ModSource t;
    std::vector<int> aSame;
    const std::string sFiles = "X/patch_d2.mpq\t168375551\t-7\nX/d2exp.mpq\t9\t0\n"
                               "X/D2SE_SETUP.ini\t20\t1\nX/data/\t0\t0\n";
    CHECK(ParseModList("", &t, &aSame) && t.aFiles.empty() && aSame.empty() && t.nIni == -1);
    CHECK(ParseModList(sFiles + "!X/patch_d2.mpq\n=X/d2exp.mpq\n\nX/D2SE_SETUP.ini\nA=1\r\n\nB=\t2", &t, &aSame));
    CHECK_IS(t.aFiles.size(), 4u);
    CHECK_IS(t.aFiles[0].sPath, "X/patch_d2.mpq");
    CHECK_IS(t.aFiles[0].nSize, 168375551);
    CHECK_IS(t.aFiles[0].nModifiedMs, -7);
    CHECK_IS(t.aFiles[3].sPath, "X/data/");
    CHECK(aSame == std::vector<int>{1} && t.aDifferent == std::vector<int>{0});
    CHECK_IS(t.nIni, 2);
    CHECK_IS(t.sIni, "A=1\r\n\nB=\t2");
    // One that could not be read.
    CHECK(ParseModList(sFiles + "\nX/D2SE_SETUP.ini\n", &t, &aSame) && t.nIni == 2 && t.sIni.empty());
    CHECK(ParseModList("=x/a.mpq\t9\t0\n!b.mpq\t9\t0\n==x/a.mpq\n!!b.mpq\n", &t, &aSame) && aSame.size() == 1);
    CHECK(ParseModList("M\xC3\xA9/\xE6\x97\xA5/\xF0\x9F\x98\x80.mpq\t9\t0\n", &t, &aSame));

    const ModSource tBefore = t;
    for (const std::string& s : std::vector<std::string>{
             "a.mpq\t9\t0", "a.mpq\t9\n", "a.mpq\n", "\t9\t0\n", "a.mpq\t9\t0\t0\n", "a.mpq\t-9\t0\n", "a.mpq\t\t0\n",
             "a.mpq\t9\t\n", "a.mpq\t9\t-\n", "a.mpq\t9\t0\r\n", "a.mpq\t0x9\t0\n", "a.mpq\t9999999999999999999\t0\n",
             "a.mpq\t9\t0\na.mpq\t8\t0\n", "data/\t1\t0\n", "=a.mpq\n", "a.mpq\t9\t0\n=b.mpq\n", "a.mpq\t9\t0\n=\n",
             "a.mpq\t9\t0\n=a.mpq\n=a.mpq\n", "a.mpq\t9\t0\n=a.mpq\n!a.mpq\n", "a.mpq\t9\t0\n?a.mpq\n",
             "a.mpq\t9\t0\n=a.mpq\nb.mpq\t9\t0\n", "a.mpq\t9\t0\n\n", "a.mpq\t9\t0\n\nb.ini\n", "a.mpq\t9\t0\n\na.mpq",
             "a\x01.mpq\t9\t0\n", "a\x7F.mpq\t9\t0\n", std::string("a\0.mpq\t9\t0\n", 11), "a\xFF.mpq\t9\t0\n",
             "a\xC3\t9\t0\n", "\xC0\xAF.mpq\t9\t0\n", "\xE0\x80\xAF.mpq\t9\t0\n", "\xED\xA0\x80.mpq\t9\t0\n",
             "\xF4\x90\x80\x80.mpq\t9\t0\n", "\xC2\x85.mpq\t9\t0\n"}) {
        Check(!ParseModList(s, &t, &aSame), __LINE__, "taken: " + s);
    }
    CHECK_IS(t.aFiles.size(), tBefore.aFiles.size());  // left alone
    // As many files as a body can hold, all of them compared.
    std::string sMany;
    for (int i = 0; static_cast<int64_t>(sMany.size()) < kMaxModList; i++) {
        sMany += std::to_string(i) + "\t9\t0\n";
    }
    CHECK(ParseModList(sMany, &t, &aSame) && t.aFiles.size() > 5000);

    ModVerdict v;
    ParseModList("a \"b\"\\c.mpq\t9\t0\nx.ini\t9\t0\n", &t, &aSame);
    CHECK_IS(ModAskJson(t, v), "");
    v.eDo = ModVerdict::Do::ReadIni;
    v.nIni = 1;
    CHECK_IS(ModAskJson(t, v), "{\"ini\":\"x.ini\"}");
    v.eDo = ModVerdict::Do::Compare;
    v.aCompare = {{0, 9, 4000000000u}, {1, 5, 0}};
    CHECK_IS(ModAskJson(t, v), "{\"compare\":[{\"path\":\"a \\\"b\\\"\\\\c.mpq\",\"tail\":9,\"crc\":4000000000},"
                               "{\"path\":\"x.ini\",\"tail\":5,\"crc\":0}]}");
}

// A phone with a shared folder, and so with mods.
struct ModPhone : Phone {
    ModPhone() : Phone(false) {
        tConfig.sSharedDir = sDir + "/shared";
        CHECK(tServer.Start(tConfig));
        Enter();
    }
    void Restart() {
        CHECK(tServer.Start(tConfig));
        sToken.clear();
        Enter();
    }
    ModPlace Place() const { return {tConfig.sDataDir, tConfig.sSharedDir}; }
    std::string New(const std::string& sName) const { return IncomingDir(Place()) + "/" + sName; }
    Reply SetTask(const std::string& sTask) { return Send("/api/task?t=" + sTask, ""); }
    Reply Begin(const std::string& sBody) { return Send("/api/mod/begin", sBody); }
    Reply ModChunk(const std::string& sName, size_t nOffset, const std::string& sBody) {
        return Send("/api/mod/chunk?f=" + sName + "&o=" + std::to_string(nOffset), sBody);
    }
    static std::string Entry(const std::string& sPath, const std::string& sData, int nModified = 7) {
        return sPath + "\t" + std::to_string(sData.size()) + "\t" + std::to_string(nModified) + "\n";
    }
};

void TestModRoutes() {
    ModPhone t;
    const std::string sFile = MakeArchive(9000, 2), sTask = "{\"error\":\"task\"}";
    CHECK_IS(t.Begin(t.Entry("patch_d2.mpq", sFile)).sBody, sTask);
    CHECK_IS(t.ModChunk("patch_d2", 0, sFile).sBody, sTask);
    CHECK(Has(t.Get("/api/status").sBody, "\"task\":\"game\",\"games\":[{\"id\":\"\",\"name\":\"Diablo II\","
                                          "\"characters\":0,\"patch\":\"\"}],\"files\":["));
    CHECK_IS(t.SetTask("game").sBody, "{\"task\":\"game\"}");
    for (const char* sz : {"", "?", "?t=", "?t=Mod", "?t=mod&t=game", "?t=mod&x=1", "?mod"}) {
        CHECK_IS(t.Send(std::string("/api/task") + sz, "").nCode, 400);
    }
    CHECK_IS(t.Send("/api/task?t=mod", "x").nCode, 413);
    CHECK_IS(t.Get("/api/task?t=mod").nCode, 405);

    // Not while a file is being written; the task that is set already is no change.
    CHECK_IS(t.Send("/api/begin", t.Line("d2exp", sFile)).nCode, 200);
    Client tUpload(t.Port());
    const std::string sRaw = t.Post("/api/chunk?f=d2exp&o=0", sFile);
    tUpload.Send(sRaw.substr(0, sRaw.size() - 4000));
    CHECK(Soon([&] { return t.tServer.GetStatus().nBytes == 5000; }));
    const Reply tBusy = t.SetTask("mod");
    CHECK_IS(tBusy.nCode, 409);
    CHECK_IS(tBusy.sBody, "{\"error\":\"busy\"}");
    CHECK_IS(t.SetTask("game").nCode, 200);
    t.tServer.SetTask(Task::AddMod);
    CHECK_IS(t.Get("/api/status").nCode, 200);
    CHECK(t.tServer.GetStatus().eTask == Task::Game);
    tUpload.Send(sRaw.substr(sRaw.size() - 4000));
    CHECK_IS(tUpload.Read().sBody, "{\"offset\":9000,\"done\":true}");

    CHECK_IS(t.SetTask("mod").sBody, "{\"task\":\"mod\"}");
    CHECK(t.tServer.GetStatus().eState == State::ModWaiting);
    CHECK(Has(t.Get("/api/status").sBody, "{\"state\":\"modwaiting\",\"title\":\"Add a mod\""));
    CHECK_IS(t.Send("/api/begin", t.Line("d2sfx", sFile)).sBody, sTask);
    CHECK_IS(t.Chunk("d2sfx", 0, sFile).sBody, sTask);
    CHECK_IS(t.ModChunk("patch_d2", 0, sFile).sBody, "{\"error\":\"cancelled\"}");
    for (const char* sz : {"../x", "mod.ini", "patch_d2.mpq", ""}) {
        CHECK_IS(t.ModChunk(sz, 0, sFile).nCode, 400);
    }
    for (const char* sz : {"x", "a.mpq\t9\n", "\n", "=a\n"}) {
        CHECK_IS(t.Begin(sz).sBody, "{\"error\":\"request\"}");
    }
    const Reply tMany = t.Begin(std::string(65537, 'x'));
    CHECK_IS(tMany.nCode, 413);
    CHECK_IS(tMany.sBody, "{\"error\":\"toomany\",\"text\":"
                          "\"That folder has too many files. Choose the mod's own folder.\"}");
    CHECK_IS(t.Begin(std::string(65536, 'x')).nCode, 400);
    CHECK(Names(t.tConfig.sDataDir) == std::set<std::string>{"d2exp.mpq"} && !Exists(t.tConfig.sSharedDir));

    // No mod in there: the page's words and the phone's; OK on the phone goes back.
    CHECK(Has(t.Begin("").sBody, "{\"state\":\"modnone\",\"title\":\"No mod found in there\",\"text\":\"Look for"));
    CHECK(t.tServer.GetStatus().eState == State::ModNone);
    CHECK_IS(t.tServer.GetStatus().sNote, "Nothing was added.");
    t.tServer.SendAgain();
    CHECK(t.Is(State::ModWaiting));
    CHECK_IS(t.SetTask("game").nCode, 200);
    CHECK(t.tServer.GetStatus().eState == State::Waiting);

    const std::string sGood = t.sToken;
    t.sToken = std::string(32, '0');
    CHECK_IS(t.SetTask("mod").nCode, 401);
    CHECK_IS(t.Begin("").nCode, 401);
    CHECK_IS(t.ModChunk("patch_d2", 0, sFile).nCode, 401);
    CHECK(t.tServer.GetStatus().eTask == Task::Game);

    Phone tNone;  // without a shared folder
    tNone.Enter();
    CHECK_IS(tNone.Send("/api/task?t=mod", "").sBody, sTask);
    CHECK(Has(tNone.Get("/api/status").sBody, "\"games\":[{\"id\":\"\",\"name\":\"Diablo II\""));
}

void TestUnknownGame() {
    ModPhone t;
    mkdir(t.tConfig.sSharedDir.c_str(), 0755);
    mkdir((t.tConfig.sSharedDir + "/Mods").c_str(), 0755);
    mkdir((t.tConfig.sSharedDir + "/Mods/gone").c_str(), 0755);
    const std::string sAll = "{\"error\":\"game\"}";
    for (const char* sz : {"", "x", "gone", "..", "../..", "a/b", "%2e%2e", ".new", "-", "Median", "mod%00", "g=x",
                           "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa"}) {
        const std::string sGame = std::string("g=") + sz;
        for (const Reply& r : {t.Get("/api/characters?" + sGame), t.Get("/api/backup?" + sGame),
                               t.Send("/api/character?n=Someone&r=0&" + sGame, "d2s 4\n\nabcd")}) {
            Check(r.nCode == 404 && r.sBody == sAll, __LINE__, sGame + ": " + r.sBody);
        }
    }
    CHECK_IS(Names(t.tConfig.sSharedDir + "/Mods/gone").size(), 0u);
    CHECK(Names(t.tConfig.sSaveDir).empty());
    CHECK_IS(t.Send("/api/character?g=x&n=Someone&r=0", "d2s 4\n\nabcd").nCode, 400);

    // Files that nobody can read count, and are in the backup.
    WriteFile(t.tConfig.sSaveDir + "/Someone.d2s", "nonsense");
    CHECK_IS(t.Get("/api/characters").sBody, "{\"characters\":[],\"files\":1}");
    const Reply r = t.Get("/api/backup");
    CHECK(Has(r.sHead, "filename=\"Diablo II characters.zip\"") && Has(r.sBody, "nonsense"));
}

// ---- the shared stash ----

std::string PlayedD2s(const std::string& sName, char cMark, size_t nSize = 0x180) {
    std::string s(nSize, '\0');
    const auto Set = [&](size_t nAt, uint32_t n) {
        for (size_t i = 0; i < 4; i++) {
            s[nAt + i] = static_cast<char>(n >> i * 8 & 0xFF);
        }
    };
    Set(0, 0xAA55AA55);
    Set(4, 0x60);
    Set(8, static_cast<uint32_t>(nSize));
    s.replace(0x14, sName.size(), sName);
    s[0x24] = 0x20;
    s[0x2A] = 0x1E;
    s[0x2B] = 9;
    s[0x160] = cMark;
    uint32_t n = 0;
    for (char c : s) {
        n = (n << 1 | n >> 31) + static_cast<uint8_t>(c);
    }
    Set(0x0C, n);
    return s;
}
std::string StashFor(uint8_t n) {
    StashFile::Stash t;
    t.nGold = n;
    StashFile::Bytes a;
    CHECK(StashFile::Build(t, "", StashFile::Kind::Softcore, &a));
    return std::string(a.begin(), a.end());
}

void TestRestore() {
    ModPhone t;
    const std::string sSave = t.tConfig.sSaveDir, sStash = sSave + "/SharedStash-Softcore.d2pstash";
    // Only a stash: the list says that there is one, for "Download all".
    WriteFile(sStash, StashFor(1));
    CHECK_IS(t.Get("/api/characters").sBody, "{\"characters\":[],\"files\":0,\"stash\":true}");
    WriteFile(sSave + "/Bram.d2s", PlayedD2s("Bram", 1, 8192));
    CHECK(!Has(t.Get("/api/characters").sBody, "\"note\""));
    WriteFile(sSave + "/Bram.d2s", PlayedD2s("Bram", 1, 8193));
    CHECK(Has(t.Get("/api/characters").sBody, "\"note\":\"Too large for a PC: 8,193 bytes"));
    WriteFile(sSave + "/Bram.d2s", PlayedD2s("Bram", 1));
    const Reply tBackup = t.Get("/api/backup");
    CHECK(tBackup.nCode == 200 && Has(tBackup.sBody, "StashSoftcore=file") && !Has(tBackup.sHead, "X-D2P-Stash"));
    const Reply tOne = t.Get("/api/backup?n=Bram");
    CHECK(tOne.nCode == 200 && !Has(tOne.sBody, "SharedStash") && Has(tOne.sBody, "Bram.d2s"));
    CHECK_IS(t.Get("/api/backup?n=Cora").nCode, 404);
    CHECK_IS(t.Get("/api/backup?n=../Bram").nCode, 400);

    WriteFile(sSave + "/Bram.d2s", PlayedD2s("Bram", 2));
    WriteFile(sSave + "/Cora.d2s", PlayedD2s("Cora", 2));
    WriteFile(sStash, StashFor(2));
    const Reply tAsk = t.Send("/api/restore?r=0", tBackup.sBody);
    CHECK_IS(tAsk.nCode, 200);
    CHECK(Has(tAsk.sBody, "\"whole\":\"The characters in this backup and the shared stash are as ") && Has(tAsk.sBody, "\"only\":\"The shared stash stays"));
    CHECK(Has(tAsk.sBody, "Cora is newer than this backup"));
    CHECK(ReadFile(sStash) == StashFor(2) && ReadFile(sSave + "/Bram.d2s") == PlayedD2s("Bram", 2));
    CHECK_IS(t.Send("/api/restore?r=2", tBackup.sBody).nCode, 400);
    CHECK_IS(t.Send("/api/restore?r=1&g=gone", tBackup.sBody).nCode, 404);
    CHECK_IS(t.Send("/api/restore?r=0", tOne.sBody).sBody, "{\"nothing\":true}");
    const Reply tBad = t.Send("/api/restore?r=1", tBackup.sBody.substr(1));
    CHECK(tBad.nCode == 422 && Has(tBad.sBody, "\"error\":\"backup\"") && Has(tBad.sBody, "\"characters\":false"));
    CHECK(ReadFile(sStash) == StashFor(2));
    const Reply tDone = t.Send("/api/restore?r=1", tBackup.sBody);
    CHECK_IS(tDone.nCode, 200);
    CHECK(ReadFile(sStash) == StashFor(1) && ReadFile(sSave + "/Bram.d2s") == PlayedD2s("Bram", 1));
    CHECK(ReadFile(sSave + "/Cora.d2s") == PlayedD2s("Cora", 2));

    // A damaged stash goes into the backup, and its answer says so; it can't be restored, its characters can.
    WriteFile(sStash, "damaged");
    const Reply tDamaged = t.Get("/api/backup");
    CHECK(tDamaged.nCode == 200 && Has(tDamaged.sHead, "X-D2P-Stash: damaged\r\n"));
    const Reply tNo = t.Send("/api/restore?r=0", tDamaged.sBody);
    CHECK(tNo.nCode == 422 && Has(tNo.sBody, "is damaged, so it can’t be restored.") && Has(tNo.sBody, "\"characters\":true"));

    // While something can't be finished: the list still shows all, one at a time can be fetched, nothing is taken.
    mkdir((sSave + " restore").c_str(), 0755);
    WriteFile(sSave + " restore/list", "Version=2\nSum=bcf7f35b\n");
    const Reply tList = t.Get("/api/characters");
    CHECK(Has(tList.sBody, "\"problem\":\"Please update D2Pocket") && Has(tList.sBody, "\"Bram\""));
    const std::string sFour = "d2s 384\n\n" + PlayedD2s("Dora", 1);
    for (const Reply& r : {t.Get("/api/backup"), t.Send("/api/character?n=Dora&r=0", sFour), t.Send("/api/restore?r=0", tBackup.sBody),
                           t.Send("/api/restore?r=1", tBackup.sBody)}) {
        Check(r.nCode == 409 && Has(r.sBody, "\"error\":\"unfinished\"") && Has(r.sBody, "\"text\":\"Please update"), __LINE__, r.sBody);
    }
    CHECK_IS(t.Get("/api/backup?n=Bram").nCode, 200);
    CHECK(ReadFile(sSave + "/Dora.d2s").empty());

    // A damaged list holds nothing up. In a folder without our mark it is no list of ours.
    WriteFile(sSave + " restore/list", "damaged");
    CHECK(t.Get("/api/backup").nCode == 200 && ReadFile(sSave + " set aside").empty() && ReadFile(sSave + " restore/list") == "damaged");
    WriteFile(sSave + " restore/D2Pocket restore", "");
    CHECK(t.Get("/api/backup").nCode == 200 && ReadFile(sSave + " set aside") == "Restore\n");

    // Two of a name: no zip that could not be restored.
    WriteFile(sSave + "/BRAM.d2s", PlayedD2s("BRAM", 1));
    const Reply tTwice = t.Get("/api/backup");
    CHECK(tTwice.nCode == 409 && Has(tTwice.sBody, "\"error\":\"twice\"") && Has(tTwice.sBody, "BRAM and Bram"));
    CHECK(t.Get("/api/backup?n=Bram").nCode == 200 && t.Get("/api/backup?n=BRAM").nCode == 200);

    // Which of the two "bram" would replace: refused before any question.
    const Reply tWhich = t.Send("/api/character?n=bram&r=0", "d2s 384\n\n" + PlayedD2s("bram", 1));
    CHECK(tWhich.nCode == 409 && Has(tWhich.sBody, "\"error\":\"several\"") && Has(tWhich.sBody, "Your phone has BRAM and Bram, "));
    unlink((sSave + "/BRAM.d2s").c_str());
    rename((sSave + "/Bram.d2s").c_str(), (sSave + "/bram.d2s").c_str());
    WriteFile(sStash, StashFor(1));
    const std::string sLower = t.Get("/api/backup").sBody;
    unlink((sSave + "/bram.d2s").c_str());
    WriteFile(sSave + "/Bram.d2s", PlayedD2s("Bram", 1));
    WriteFile(sSave + "/BRAM.d2s", PlayedD2s("BRAM", 1));
    for (const char* sz : {"/api/restore?r=0", "/api/restore?r=1"}) {
        const Reply r = t.Send(sz, sLower);
        Check(r.nCode == 422 && Has(r.sBody, "Your phone has BRAM and Bram, ") && Has(r.sBody, "\"characters\":true"), __LINE__, r.sBody);
    }
    CHECK(ReadFile(sSave + "/BRAM.d2s") == PlayedD2s("BRAM", 1) && ReadFile(sSave + "/Bram.d2s") == PlayedD2s("Bram", 1));
}

void InstallMod(ModPhone& t, const std::string& sId, const std::string& sName, const std::string& sSha) {
    const std::string sPatch = MakeArchive(9000, 2);
    for (const std::string& s : {t.tConfig.sDataDir + "/Mods", GameDataDir(t.Place(), sId), t.tConfig.sSharedDir,
                                 t.tConfig.sSharedDir + "/Mods", GamePlayerDir(t.Place(), sId)}) {
        mkdir(s.c_str(), 0755);
    }
    WriteFile(GameDataDir(t.Place(), sId) + "/Patch_D2.mpq", sPatch);
    ModIni tIni;
    tIni.sName = sName;
    tIni.aArchives = {{kPatchFile, 9000}};
    tIni.sPatchSha = sSha;
    WriteFile(GameDataDir(t.Place(), sId) + "/mod.ini", ModIniText(tIni));
}

void TestModGames() {
    ModPhone t;
    const std::string sSha(64, 'a'), sName = "M\xC3\xA9 \"x\"; a/b";
    InstallMod(t, "two", sName, sSha);
    const std::string sSave = GameSaveDir(t.Place(), "two");
    mkdir(sSave.c_str(), 0755);
    WriteFile(sSave + "/Someone.d2s", "nonsense");
    WriteFile(t.tConfig.sSaveDir + "/Other.d2s", "vanilla");
    WriteFile(t.tConfig.sSaveDir + "/Third.d2s", "vanilla");
    CHECK_IS(t.SetTask("game").nCode, 200);  // asks for the games again
    CHECK(Has(t.Get("/api/status").sBody,
              "\"games\":[{\"id\":\"\",\"name\":\"Diablo II\",\"characters\":2,\"patch\":\"\"},{\"id\":\"two\","
              "\"name\":\"M\xC3\xA9 \\\"x\\\"; a/b\",\"characters\":1,\"patch\":\"" + sSha + "\"}]"));
    CHECK_IS(t.Get("/api/characters?g=two").sBody, "{\"characters\":[],\"files\":1}");
    CHECK_IS(t.Get("/api/characters").sBody, "{\"characters\":[],\"files\":2}");
    const Reply r = t.Get("/api/backup?g=two");
    CHECK(Has(r.sHead, "filename=\"M__ _x__ a_b characters.zip\"\r\n"));
    CHECK(Has(r.sBody, "nonsense") && !Has(r.sBody, "vanilla"));
    CHECK(Has(r.sBody, "d2pocket.txt") && Has(r.sBody, "PatchSha=" + sSha + "\n"));
    CHECK(!Has(t.Get("/api/backup").sBody, "nonsense"));

    const std::string sTarget = "/api/character?n=Someone&r=1&g=two", sBody = "d2s 4\n\nabcd";
    const Reply tFirst = t.Send(sTarget, sBody);
    CHECK_IS(tFirst.nCode, 409);
    CHECK_IS(tFirst.sBody, "{\"error\":\"playfirst\",\"text\":\"Play this mod once, then send its characters.\"}");
    ModState tState;
    tState.sName = sName;
    tState.bHasLimits = true;
    CHECK(WriteModState(t.Place(), "two", tState));
    CHECK_IS(t.Send(sTarget, sBody).sBody, "{\"error\":\"badsave\"}");
    CHECK_IS(ReadFile(sSave + "/Someone.d2s"), "nonsense");
    // One that was brought over from the separate app and opened: another file of that name ends that, the same doesn't.
    const auto Send = [&](const std::string& sSave, bool bReplace) {
        return t.Send(std::string("/api/character?n=Zann&r=") + (bReplace ? "1" : "0") + "&g=two",
                      "d2s " + std::to_string(sSave.size()) + "\n\n" + sSave).nCode;
    };
    const auto IsOpened = [&] { return ReadMoved(t.Place(), "two")[0].bOpened; };
    const std::string sCopied = TestSave::Make({"Zann", 100}), sOther = TestSave::Make({"Zann", 90});
    CHECK(MergeMoved(t.Place(), "two", {{"Zann", Crc32(0, sCopied.data(), sCopied.size()), true, MovedHow::Brought}}));
    CHECK(Send(sCopied, false) == 200 && IsOpened() && Send(sOther, false) == 409 && IsOpened());
    const std::string sBlock = GamePlayerDir(t.Place(), "two") + "/moved.ini.new";
    mkdir(sBlock.c_str(), 0755);
    CHECK(Send(sOther, true) == 500 && ReadFile(sSave + "/Zann.d2s") == sCopied);
    rmdir(sBlock.c_str());
    CHECK(Send(sOther, true) == 200 && !IsOpened() && ReadFile(sSave + "/Zann.d2s") == sOther);
    // Damaged since: no such game.
    WriteFile(GameDataDir(t.Place(), "two") + "/Patch_D2.mpq", "x");
    CHECK_IS(t.Get("/api/characters?g=two").nCode, 404);
}

std::string Answered(const Reply& r, const std::string& sPath, const std::string& sTail) {
    return Has(r.sBody, "\"path\":\"" + sPath + "\"," + sTail) ? "" : r.sBody;
}

void TestModCopy() {
    ModPhone t;
    t.PutAll();
    const std::string sPatch = MakeArchive(300000, 2), sExp = MakeArchive(2000, 1), sMusic = MakeArchive(2000, 9);
    const std::string sList = t.Entry("My/patch_d2.mpq", sPatch) + t.Entry("My/d2exp.mpq", sExp) +
                              t.Entry("My/d2music.mpq", sMusic) + t.Entry("My/Unknown.dll", "") + "My/data/\t0\t0\n";
    const std::set<std::string> aBefore = Names(t.tConfig.sDataDir);
    CHECK_IS(t.SetTask("mod").nCode, 200);
    // The two of the original's size are compared; one is the same.
    Reply r = t.Begin(sList);
    CHECK(Has(r.sBody, "{\"compare\":[") && Has(r.sBody, "\"path\":\"My/d2exp.mpq\",\"tail\":2000,\"crc\":" +
                                                             std::to_string(Crc32(0, sExp.data(), sExp.size()))));
    CHECK(Has(r.sBody, "My/d2music.mpq") && !Has(r.sBody, "patch_d2"));
    CHECK(t.tServer.GetStatus().eState == State::ModWaiting && !Exists(t.New("source")));
    const std::string sFull = sList + "=My/d2exp.mpq\n!My/d2music.mpq\n";
    r = t.Begin(sFull);
    CHECK(Has(r.sBody, "{\"state\":\"modcopying\",\"title\":\"Copying the mod\""));
    const char* const szAnew = "\"name\":\"patch_d2\",\"skip\":false,\"offset\":0,\"tail\":0,\"crc\":0}";
    CHECK_IS(Answered(r, "My/patch_d2.mpq", szAnew), "");
    CHECK_IS(Answered(r, "My/d2music.mpq", "\"name\":\"d2music\",\"skip\":false,\"offset\":0"), "");
    CHECK(!Has(r.sBody, "d2exp"));
    CHECK_IS(t.ModChunk("d2exp", 0, sExp).nCode, 400);
    CHECK_IS(t.Chunk("patch_d2", 0, sPatch).sBody, "{\"error\":\"task\"}");

    // It breaks off in the middle, and the app is closed.
    {
        Client tClient(t.Port());
        const std::string sRaw = t.Post("/api/mod/chunk?f=patch_d2&o=0", sPatch);
        tClient.Send(sRaw.substr(0, sRaw.size() - 200000));
        CHECK(Soon([&] { return t.tServer.GetStatus().nBytes == 100000; }));
        CHECK_IS(t.SetTask("game").sBody, "{\"error\":\"busy\"}");
    }
    CHECK(Soon([&] { return ReadFile(t.New("Patch_D2.mpq.part.info")) == Info(300000, 7, 100000); }));
    t.tConfig.eTask = Task::AddMod;
    t.Restart();
    CHECK(t.Is(State::ModWaiting));
    CHECK_IS(Answered(t.Begin(sFull), "My/patch_d2.mpq", "\"name\":\"patch_d2\",\"skip\":false,\"offset\":100000"), "");
    CHECK_IS(t.ModChunk("patch_d2", 100000, sPatch.substr(100000)).sBody, "{\"offset\":300000,\"done\":true}");
    CHECK(t.tServer.GetStatus().eState == State::ModCopying);
    t.tServer.Cancel();
    CHECK(t.Is(State::ModWaiting));
    CHECK_IS(t.ModChunk("d2music", 0, sMusic).sBody, "{\"error\":\"cancelled\"}");
    CHECK_IS(Answered(t.Begin(sFull), "My/patch_d2.mpq", "\"name\":\"patch_d2\",\"skip\":true}"), "");
    CHECK_IS(t.ModChunk("d2music", 0, sMusic).nCode, 200);
    CHECK(t.tServer.GetStatus().eState == State::ModFound);
    const Status s = t.tServer.GetStatus();
    CHECK_IS(s.sTitle, "Mod found");
    CHECK(Has(s.sNote, "nknown.dll") && Has(s.sNote, "The loose files in its data folder are left out."));
    r = t.Get("/api/status");
    CHECK(Has(r.sBody, "{\"state\":\"modfound\"") && Has(r.sBody, "\\u000aNow give it a name on your phone.\""));
    CHECK(ReadFile(t.New("Patch_D2.mpq")) == sPatch && ReadFile(t.New("d2music.mpq")) == sMusic);
    // The originals are as they were.
    std::set<std::string> aNow = Names(t.tConfig.sDataDir);
    aNow.erase("Mods");
    CHECK(aNow == aBefore && ReadFile(t.Data("Patch_D2.mpq")) == OriginalPatch());

    // Found again after a restart, and when the same is sent again; another mod takes its place.
    t.Restart();
    CHECK(t.Is(State::ModFound));
    CHECK(Has(t.Begin(sFull).sBody, "{\"state\":\"modfound\"") && t.tServer.GetStatus().eState == State::ModFound);
    CHECK(Has(t.Begin("Z/D2Sigma.dll\t9\t0\n").sBody,
              "{\"state\":\"modwindows\",\"title\":\"This mod needs Windows\""));
    CHECK_IS(t.ModChunk("patch_d2", 0, sPatch).sBody, "{\"error\":\"cancelled\"}");
    t.tServer.SendAgain();
    CHECK(t.Is(State::ModFound));
    const std::string sOther = MakeArchive(5000, 3);
    CHECK(Has(t.Begin(t.Entry("patch_d2.mpq", sOther)).sBody, "{\"state\":\"modcopying\""));
    CHECK(!Exists(t.New("Patch_D2.mpq")) && !Exists(t.New("d2music.mpq")));
    CHECK_IS(t.ModChunk("patch_d2", 0, sOther).nCode, 200);
    CHECK(t.tServer.GetStatus().eState == State::ModFound);
    // Killed after the last byte, before the end: nothing has to be sent again.
    t.tServer.Stop();
    std::string sSource = ReadFile(t.New("source"));
    const size_t nSha = sSource.find("PatchSha=") + 9;
    CHECK(sSource.size() > nSha + 64);
    WriteFile(t.New("source"), sSource.replace(nSha, 64, ""));
    CHECK(rename(t.New("Patch_D2.mpq").c_str(), t.New("Patch_D2.mpq.part").c_str()) == 0);
    WriteFile(t.New("Patch_D2.mpq.part.info"), Info(5000, 7, 5000));
    t.Restart();
    CHECK(t.Is(State::ModFound) && ReadFile(t.New("Patch_D2.mpq")) == sOther);
    // Dropped on the phone.
    {
        const std::lock_guard<std::mutex> tGuard(g_tDataFolder);
        CHECK(DropIncoming(t.Place()) == ModResult::Ok);
    }
    CHECK_IS(t.ModChunk("patch_d2", 0, sOther).nCode, 409);
    t.tServer.SetTask(Task::Game);
    CHECK(t.Is(State::Waiting) && !Exists(t.New("source")));
}

// The same ask twice would go on for ever; so would a page that never says what it found.
void TestModRounds() {
    ModPhone t;
    t.PutAll();
    CHECK_IS(t.SetTask("mod").nCode, 200);
    const std::string sExp = MakeArchive(2000, 1), sIni = "[X]\nModDll1=D2Extra.dll\n";
    const std::string sList = t.Entry("a/d2exp.mpq", sExp) + t.Entry("a/D2SE_SETUP.ini", sIni);
    std::string sBody = sList, sSaid;
    int nRounds = 0;
    Reply r = t.Begin(sBody);
    for (; nRounds < 10 && !Has(r.sBody, "\"state\""); nRounds++) {
        if (Has(r.sBody, "{\"ini\":")) {
            sSaid = "\na/D2SE_SETUP.ini\n" + sIni;
        } else {
            sBody += "=a/d2exp.mpq\n";
        }
        r = t.Begin(sBody + sSaid);
    }
    CHECK(Has(r.sBody, "{\"state\":\"modwindows\"") && Has(r.sBody, "D2Extra.dll"));
    CHECK(nRounds == 1 || nRounds == 2);
    // All of it is the player's own: nothing is left.
    CHECK(Has(t.Begin(t.Entry("a/d2exp.mpq", sExp) + "=a/d2exp.mpq\n").sBody, "{\"state\":\"modnone\""));
}

// The patch that came as the original and was not is not sent a second time.
void TestModPatchMoves() {
    const std::string sOff = OneByteOff();
    for (const bool bSame : {true, false}) {
        ModPhone t;
        t.PutAll();
        unlink(t.Data("Patch_D2.mpq").c_str());
        CHECK_IS(t.Send("/api/begin", t.Line("patch_d2", sOff)).nCode, 200);
        CHECK_IS(PatchChunk(t, 0, sOff), "{\"error\":\"foreign\"}");
        CHECK(t.Is(State::ForeignPatch));
        CHECK_IS(t.SetTask("mod").nCode, 200);
        const std::string sBody = t.Begin(t.Entry("X/patch_d2.mpq", sOff, bSame ? 7 : 8)).sBody;
        CHECK_IS(Has(sBody, "\"state\":\"modfound\""), bSame);
        CHECK_IS(Exists(t.Data("Patch_D2.mpq.part")), !bSame);
        CHECK_IS(ReadFile(t.New("Patch_D2.mpq")) == sOff, bSame);
        CHECK_IS(t.SetTask("game").nCode, 200);
        CHECK(!t.tServer.GetStatus().bHaveAll);
    }
    // 1.14d's own patch is no mod.
    ModPhone t;
    CHECK_IS(t.SetTask("mod").nCode, 200);
    CHECK_IS(t.Begin(t.Entry("patch_d2.mpq", OriginalPatch())).nCode, 200);
    CHECK_IS(t.ModChunk("patch_d2", 0, OriginalPatch()).nCode, 200);
    CHECK(t.tServer.GetStatus().eState == State::ModNone && !Exists(t.New("Patch_D2.mpq")));
    // Damaged on the way: it says so, and takes it again.
    std::string sBad = MakeArchive(9000, 2);
    sBad[0] = 'X';
    CHECK_IS(t.Begin(t.Entry("patch_d2.mpq", sBad)).nCode, 200);
    CHECK_IS(t.ModChunk("patch_d2", 0, sBad).nCode, 422);
    CHECK(t.tServer.GetStatus().eState == State::BadFile && !Has(t.tServer.GetStatus().sText, "Diablo II on your PC"));
    CHECK_IS(t.Begin(t.Entry("patch_d2.mpq", MakeArchive(9000, 2))).nCode, 200);
    CHECK_IS(t.ModChunk("patch_d2", 0, MakeArchive(9000, 2)).nCode, 200);
    CHECK(t.tServer.GetStatus().eState == State::ModFound);
}

void TestModSpace() {
    ModPhone t;
    const std::string sPatch = MakeArchive(3000000, 1), sList = t.Entry("patch_d2.mpq", sPatch);
    CHECK_IS(t.SetTask("mod").nCode, 200);
    t.nFree = 203000000 - 1;
    CHECK_IS(t.Begin(sList).sBody, "{\"error\":\"space\",\"need\":203000000,\"free\":202999999}");
    CHECK(t.tServer.GetStatus().eState == State::NoSpace);
    t.tServer.SendAgain();
    CHECK(t.Is(State::ModWaiting));
    t.nFree = 203000000;
    CHECK_IS(t.Begin(sList).nCode, 200);
    CHECK_IS(t.ModChunk("patch_d2", 0, sPatch.substr(0, 1000000)).nCode, 200);
    // In the background it goes on for a while, as with the originals.
    t.tServer.SetForeground(false);
    t.nNow += 5000;
    CHECK_IS(t.Get("/api/status").nCode, 200);
    CHECK(t.tServer.GetStatus().eState == State::ModCopying);
    t.tServer.SetForeground(true);
    t.nFree = 20000000;
    CHECK_IS(t.ModChunk("patch_d2", 1000000, sPatch.substr(1000000)).nCode, 507);
    CHECK(t.tServer.GetStatus().eState == State::NoSpace);
    CHECK_IS(ReadFile(t.New("Patch_D2.mpq.part")).size(), 1000000u);
    // Without room for the originals a half-copied mod goes, and only then.
    CHECK_IS(t.SetTask("game").nCode, 200);
    const std::string sExp = t.Line("d2exp", MakeArchive(9000, 3));
    t.nFree = 100000000000;
    CHECK_IS(t.Send("/api/begin", sExp).nCode, 200);
    CHECK(Exists(t.New("Patch_D2.mpq.part")));
    t.nFree = 1000;
    CHECK_IS(t.Send("/api/begin", sExp).nCode, 507);
    CHECK(!Exists(t.New("Patch_D2.mpq.part")) && !Exists(t.New("source")));
    CHECK_IS(t.SetTask("mod").nCode, 200);
    t.nFree = 100000000000;
    CHECK_IS(t.Begin(sList).nCode, 200);
    CHECK_IS(t.ModChunk("patch_d2", 0, sPatch.substr(0, 1000000)).nCode, 200);
    CHECK_IS(Answered(t.Begin(sList), "patch_d2.mpq", "\"name\":\"patch_d2\",\"skip\":false,\"offset\":1000000"), "");
    CHECK_IS(t.ModChunk("patch_d2", 1000000, sPatch.substr(1000000)).nCode, 200);
    CHECK(t.tServer.GetStatus().eState == State::ModFound);
    // One that is whole waits for its name, and stays.
    CHECK_IS(t.SetTask("game").nCode, 200);
    t.nFree = 1000;
    CHECK_IS(t.Send("/api/begin", sExp).nCode, 507);
    CHECK(ReadFile(t.New("Patch_D2.mpq")) == sPatch);
}

struct {
    const char* szName;
    void (*pfnTest)();
} const kTests[] = {
    {"Pin", TestPin},
    {"PinDelay", TestPinDelay},
    {"PinRenewed", TestPinRenewed},
    {"PinLock", TestPinLock},
    {"PinManyAddresses", TestPinManyAddresses},
    {"PinLockInUse", TestPinLockInUse},
    {"Token", TestToken},
    {"HostAndOrigin", TestHostAndOrigin},
    {"Headers", TestHeaders},
    {"Names", TestNames},
    {"Begin", TestBegin},
    {"Copy", TestCopy},
    {"Resume", TestResume},
    {"Parts", TestParts},
    {"PowerLoss", TestPowerLoss},
    {"SlowDisk", TestSlowDisk},
    {"NotMoved", TestNotMoved},
    {"Archives", TestArchives},
    {"Damaged", TestDamaged},
    {"Words", TestWords},
    {"Space", TestSpace},
    {"Cancel", TestCancel},
    {"Connections", TestConnections},
    {"Times", TestTimes},
    {"Http", TestHttp},
    {"AskToStop", TestAskToStop},
    {"CallsBesideStop", TestCallsBesideStop},
    {"Stop", TestStop},
    {"Background", TestBackground},
    {"Network", TestNetwork},
    {"CharacterBodies", TestCharacterBodies},
    {"Task", TestTask},
    {"Patch", TestPatch},
    {"ModList", TestModList},
    {"ModRoutes", TestModRoutes},
    {"UnknownGame", TestUnknownGame},
    {"ModGames", TestModGames},
    {"Restore", TestRestore},
    {"ModCopy", TestModCopy},
    {"ModRounds", TestModRounds},
    {"ModPatchMoves", TestModPatchMoves},
    {"ModSpace", TestModSpace},
    {"PatchBadCopy", TestPatchBadCopy},
    {"ShippedPatch", TestShippedPatch},
};

}  // namespace

int main(int argc, char** argv) {
    setvbuf(stdout, nullptr, _IOLBF, 0);
    g_tShippedPatch = g_tOriginalPatch;
    g_tOriginalPatch = {static_cast<int64_t>(OriginalPatch().size()), Sum(OriginalPatch())};
    for (const auto& tTest : kTests) {
        bool bRun = argc < 2;
        for (int i = 1; i < argc; i++) {
            bRun = bRun || strcmp(argv[i], tTest.szName) == 0;
        }
        if (bRun) {
            const int nChecks = g_nChecks, nFailures = g_nFailures;
            const auto tStart = std::chrono::steady_clock::now();
            tTest.pfnTest();
            const auto nMs =
                std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - tStart);
            printf("%s: %d checks, %d failures, %d ms\n", tTest.szName, g_nChecks - nChecks, g_nFailures - nFailures,
                   static_cast<int>(nMs.count()));
        }
    }
#if defined(D2_PHONE_SETUP_SAVES_TEST)
    if (argc < 2) {
        g_nFailures += PhoneSetupSavesTests();
    }
#endif
    printf("%d failures\n", g_nFailures);
    return g_nFailures ? 1 : 0;
}
