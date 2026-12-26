// The shared stash on the disk, saved together with a character (StashFile.h), and its wire format (StashWire.h). A write, sync,
// rename or delete goes through the functions here, which count it, and can make it fail or end the process at it.
//
//   ninja -C <modern build> d2_stash_file_test && <modern build>/d2_stash_file_test [seconds of random bytes]
//
// It kills and fails at a sample of the steps, in every start and every row. With D2_STASH_TEST_FULL=1 in the environment at each one.
#if !defined(_WIN32) && D2_BACKEND_POSIX

#include <dirent.h>
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <functional>
#include <map>
#include <set>
#include <string>
#include <thread>
#include <vector>

#include "Source/StormMac/Win32Posix/PhoneSetupInternal.h"
#include "Source/StormMac/Win32Posix/StashFile.h"
#include "Source/StormMac/Win32Posix/StashWire.h"

namespace {

int g_nChecks = 0;
int g_nFailures = 0;
std::string g_sRow;  // the row of 5.3 or 5.4 that is tested

void Check(bool bOk, const char* szWhat, int nLine, long nCase = -1) {
    ++g_nChecks;
    if (!bOk && ++g_nFailures <= 60) {
        fprintf(stderr, "FAIL line %d: %s (case %ld)%s%s\n", nLine, szWhat, nCase, g_sRow.empty() ? "" : " in: ", g_sRow.c_str());
    }
}
#define CHECK(x) Check((x), #x, __LINE__)
#define CHECK_AT(x, n) Check((x), #x, __LINE__, (long)(n))

// ---- which steps ----

bool g_bFull = false;

// Of nStep steps one, and each time another first one, so that the starts and rows together cover them all.
struct Sample {
    explicit Sample(int nStep) : nBy(g_bFull ? 1 : nStep), nFirst(g_bFull ? 0 : s_nSalt++ % nStep) {}
    int nBy;
    int nFirst;
    static inline int s_nSalt = 0;
};

// ---- the calls, counted, made to fail and killed at ----

enum class Do { Nothing, Fail, KillBefore, KillHalf, KillAfter };
Do g_eDo = Do::Nothing;
int g_nAt = 0;     // the call it is done at, from 0
int g_nCalls = 0;
int g_nError = ENOSPC;
std::vector<std::string> g_aRefused;  // a rename to a name that ends so fails, as long as it is here
std::vector<std::string> g_aKept;     // and so does a delete
bool g_bNoAside = false;              // and a rename to an aside file

std::string g_sTmp;
std::string g_sSave;

// Looking and reading in the Save folder: call g_nReadAt fails with g_nReadError, and every later one too with g_bReadStays.
bool g_bReadFails = false;
bool g_bReadStays = false;
int g_nReadAt = 0;
int g_nReadCalls = 0;
int g_nReadError = EIO;
const char* g_szReadOnly = nullptr;  // only calls of this name count
std::string g_sReadFile;             // and only for this file, when it is not empty
std::string g_sReadFailed;           // the first one, as "open Bram.d2s"

long g_nLater = 0;                    // seconds that the clock is ahead
int g_nLockError = 0;                 // not 0: flock fails with it
int g_nSyncError = 0;                 // a sync of a file or folder whose path is in g_aNoSync fails with it
std::vector<std::string> g_aNoSync;
bool g_bLog = false;
std::vector<std::string> g_aLog;  // "sync a", "rename a>b" and "delete a" as they worked, without the folder; that is "."
std::string g_sFailed;            // the call that Do::Fail hit

std::string Short(std::string sPath) {
    while (sPath.size() > 1 && sPath.back() == '/') {
        sPath.pop_back();
    }
    const size_t n = sPath.rfind('/');
    const std::string s = n == std::string::npos ? sPath : sPath.substr(n + 1);
    return s == "Save" ? "." : s;
}
std::string PathOfFd(int fd) {
    const int nError = errno;
    char aPath[PATH_MAX];
    const ssize_t n = readlink(("/proc/self/fd/" + std::to_string(fd)).c_str(), aPath, sizeof(aPath));
    errno = nError;
    return n > 0 ? std::string(aPath, (size_t)n) : std::string();
}

bool IsIn(const std::vector<std::string>& a, const std::string& sPath) {
    return std::any_of(a.begin(), a.end(), [&](const std::string& s) {
        return sPath.size() >= s.size() && sPath.compare(sPath.size() - s.size(), s.size(), s) == 0;
    });
}

[[noreturn]] void Die() {
    for (;;) {
        syscall(SYS_kill, (pid_t)syscall(SYS_getpid), SIGKILL);
    }
}

// Whether this look or read fails; errno is then set.
bool ReadFails(const char* szCall, const std::string& sPath) {
    if (!g_bReadFails || sPath.compare(0, g_sSave.size(), g_sSave) != 0 || (g_szReadOnly && strcmp(g_szReadOnly, szCall) != 0) ||
        (!g_sReadFile.empty() && Short(sPath) != g_sReadFile)) {
        return false;
    }
    const int n = g_nReadCalls++;
    if (n != g_nReadAt && !(g_bReadStays && n > g_nReadAt)) {
        return false;
    }
    if (g_sReadFailed.empty()) {
        g_sReadFailed = std::string(szCall) + " " + Short(sPath);
    }
    errno = g_nReadError;
    return true;
}

// pfnHalf: a part of the call's work, for KillHalf.
long Step(const std::string& sWhat, const std::function<long()>& pfnCall, const std::function<void()>& pfnHalf = nullptr) {
    const bool bHere = g_eDo != Do::Nothing && g_nCalls++ == g_nAt;
    if (!bHere) {
        const long n = pfnCall();
        if (g_bLog && n == 0 && !sWhat.empty()) {
            const int nError = errno;
            g_aLog.push_back(sWhat);
            errno = nError;
        }
        return n;
    }
    if (g_eDo == Do::Fail) {
        g_sFailed = sWhat;
        errno = g_nError;
        return -1;
    }
    if (g_eDo == Do::KillHalf && pfnHalf) {
        pfnHalf();
    }
    if (g_eDo == Do::KillAfter) {
        (void)pfnCall();
    }
    Die();
}

}  // namespace

extern "C" ssize_t write(int fd, const void* p, size_t n) {
    return Step("", [=] { return syscall(SYS_write, fd, p, n); }, [=] { (void)syscall(SYS_write, fd, p, n / 2); });
}
extern "C" int open(const char* szPath, int nFlags, ...) {
    va_list tArgs;
    va_start(tArgs, nFlags);
    const mode_t nMode = nFlags & O_CREAT ? va_arg(tArgs, mode_t) : 0;
    va_end(tArgs);
    return ReadFails("open", szPath) ? -1 : (int)syscall(SYS_openat, AT_FDCWD, szPath, nFlags, nMode);
}
extern "C" ssize_t read(int fd, void* p, size_t n) {
    return g_bReadFails && ReadFails("read", PathOfFd(fd)) ? -1 : syscall(SYS_read, fd, p, n);
}
extern "C" DIR* opendir(const char* szPath) {
    static const auto s_pfn = (DIR * (*)(const char*)) dlsym(RTLD_NEXT, "opendir");
    return ReadFails("opendir", szPath) ? nullptr : s_pfn(szPath);
}
extern "C" struct dirent* readdir(DIR* pDir) {
    static const auto s_pfn = (struct dirent * (*)(DIR*)) dlsym(RTLD_NEXT, "readdir");
    return g_bReadFails && ReadFails("readdir", PathOfFd(dirfd(pDir))) ? nullptr : s_pfn(pDir);
}
extern "C" int lstat(const char* szPath, struct stat* p) noexcept {
    return ReadFails("lstat", szPath) ? -1 : fstatat(AT_FDCWD, szPath, p, AT_SYMLINK_NOFOLLOW);
}
extern "C" int fstat(int fd, struct stat* p) noexcept {
    return g_bReadFails && ReadFails("fstat", PathOfFd(fd)) ? -1 : (int)syscall(SYS_fstat, fd, p);
}
extern "C" int flock(int fd, int nHow) noexcept {
    if (g_nLockError) {
        errno = g_nLockError;
        return -1;
    }
    return (int)syscall(SYS_flock, fd, nHow);
}
extern "C" int clock_gettime(clockid_t nClock, struct timespec* p) noexcept {
    const int n = (int)syscall(SYS_clock_gettime, nClock, p);
    p->tv_sec += nClock == CLOCK_MONOTONIC ? g_nLater : 0;
    return n;
}
extern "C" int fsync(int fd) {
    const std::string sPath = PathOfFd(fd);
    return (int)Step("sync " + Short(sPath), [=]() -> long {
        if (IsIn(g_aNoSync, sPath)) {
            errno = g_nSyncError;
            return -1;
        }
        return 0;
    });
}
extern "C" int rename(const char* szOld, const char* szNew) noexcept {
    return (int)Step("rename " + Short(szOld) + ">" + Short(szNew), [=]() -> long {
        if (IsIn(g_aRefused, szNew) || (g_bNoAside && strstr(szNew, "-Aside-"))) {
            errno = ENOSPC;
            return -1;
        }
        return syscall(SYS_renameat2, AT_FDCWD, szOld, AT_FDCWD, szNew, 0);
    });
}
extern "C" int unlink(const char* szPath) noexcept {
    return (int)Step("delete " + Short(szPath), [=]() -> long {
        if (IsIn(g_aKept, szPath)) {
            errno = EIO;
            return -1;
        }
        return syscall(SYS_unlinkat, AT_FDCWD, szPath, 0);
    });
}

namespace {

using namespace StashFile;

// ---- files ----


const char* const kS = "SharedStash-Softcore.d2pstash";
const char* const kP = "SharedStash-Pending-Softcore.d2pstash";
const char* const kSHard = "SharedStash-Hardcore.d2pstash";
const char* const kPHard = "SharedStash-Pending-Hardcore.d2pstash";
const char* const kSeen = "SharedStash-Seen";

using Files = std::map<std::string, std::string>;

std::string PathOf(const std::string& sFile) { return g_sSave + "/" + sFile; }

void Put(const std::string& sFile, const std::string& sData) {
    const int nFd = open(PathOf(sFile).c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0644);
    CHECK(nFd >= 0 && syscall(SYS_write, nFd, sData.data(), sData.size()) == (long)sData.size());
    close(nFd);
}
void Remove(const std::string& sFile) { (void)syscall(SYS_unlinkat, AT_FDCWD, PathOf(sFile).c_str(), 0); }

std::string Get(const std::string& sFile) {
    std::string s;
    const int nFd = open(PathOf(sFile).c_str(), O_RDONLY);
    char aBuffer[65536];
    for (ssize_t n; nFd >= 0 && (n = read(nFd, aBuffer, sizeof(aBuffer))) > 0;) {
        s.append(aBuffer, (size_t)n);
    }
    close(nFd);
    return s;
}
bool IsThere(const std::string& sFile) { return access(PathOf(sFile).c_str(), F_OK) == 0; }

// All files but the lock.
Files All() {
    Files t;
    DIR* pDir = opendir(g_sSave.c_str());
    while (dirent* p = pDir ? readdir(pDir) : nullptr) {
        const std::string s = p->d_name;
        if (s[0] != '.' && s != "SharedStash.lock") {
            t[s] = Get(s);
        }
    }
    if (pDir) {
        closedir(pDir);
    }
    return t;
}

// The S that the stash in memory was made from, as the game keeps it: SetAll is a load, and each save hands out the next one.
Fingerprint g_aBase[2];
Fingerprint FileNow(const char* szFile) {
    const std::string s = Get(szFile);
    return IsThere(szFile) ? FingerprintOf(s.data(), s.size()) : Fingerprint();
}

void SetAll(const Files& t) {
    for (const auto& f : All()) {
        if (!t.count(f.first)) {
            Remove(f.first);
        }
    }
    for (const auto& f : t) {
        Put(f.first, f.second);
    }
    g_aBase[0] = FileNow(kS);
    g_aBase[1] = FileNow(kSHard);
}
Files Without(Files t, std::initializer_list<const char*> aNames) {
    for (const char* sz : aNames) {
        t.erase(sz);
    }
    return t;
}
std::vector<std::string> Asides(const std::string& sStart = "SharedStash-Aside-") {
    std::vector<std::string> a;
    for (const auto& f : All()) {
        if (f.first.compare(0, sStart.size(), sStart) == 0) {
            a.push_back(f.first);
        }
    }
    return a;
}

// ---- characters and stashes, by number: 0 the old state, 1 and 2 the next ----

std::string A(int n, const std::string& sName = "Bram") { return sName + std::string(900 + n, (char)('0' + n)); }
Bytes B(const std::string& s) { return Bytes(s.begin(), s.end()); }
std::string Str(const Bytes& a) { return std::string(a.begin(), a.end()); }

Code C(const char* sz) { return {sz[0], sz[1], sz[2], sz[3]}; }

Stash StashOf(int n) {
    Stash t;
    t.nTables = 0x12345678;
    t.nGold = 1000u + (uint32_t)n;
    t.aPages[n % kPages].push_back({C("cap "), 2, 2, 3, 4, Bytes(30, (uint8_t)n)});
    t.aPages[4].push_back({C("\xB5" "01 "), 1, 1, 9, 9, Bytes(20 + n, 7)});
    t.aStacks = {{C("r01 "), (uint8_t)(1 + n)}, {C("gcv "), 99}};
    return t;
}
std::string S(int n, Kind eKind = Kind::Softcore) {
    Bytes a;
    CHECK(Build(StashOf(n), "", eKind, &a));
    return Str(a);
}

Recovered DoRecover(Kind eKind = Kind::Softcore) { return Recover(Lock(g_sSave, ""), eKind); }
Written SavePair(const Lock& tLock, Kind eKind, const std::string& sName, const Bytes& aCharacter, const Bytes* pStash) {
    Fingerprint& tBase = g_aBase[eKind == Kind::Hardcore];
    const Written t = WritePair(tLock, eKind, sName, aCharacter, pStash, tBase);
    tBase = t.tBase;
    return t;
}
Written Save(int n, const std::string& sName = "Bram", bool bNull = false) {
    const Bytes aStash = B(S(n));
    return SavePair(Lock(g_sSave, ""), Kind::Softcore, sName, B(A(n, sName)), bNull ? nullptr : &aStash);
}

// The save under way from state 0 to n, as our own code writes it. Leaves an empty folder.
std::string PendingOf(int n, bool bNoStash = false, const std::string& sName = "Bram") {
    SetAll(bNoStash ? Files{{sName + ".d2s", A(0, sName)}} : Files{{sName + ".d2s", A(0, sName)}, {kS, S(0)}});
    g_aRefused = {sName + ".d2s"};
    const Written t = Save(n, sName);
    g_aRefused.clear();
    CHECK(t.bSafe && !t.bFinished && t.nError == ENOSPC && Get(sName + ".d2s") == A(0, sName));
    const std::string s = Get(kP);
    CHECK(!s.empty());
    SetAll({});
    return s;
}

std::string WithSum(std::string s) {
    const uint32_t n = PhoneSetup::Crc32(0, s.data(), s.size() - 4);
    for (int i = 0; i < 4; i++) {
        s[s.size() - 4 + i] = (char)(n >> 8 * i);
    }
    return s;
}
std::string Newer(std::string s) {
    s[8] = 2;
    return WithSum(s);
}

void TestWire() {
    using namespace StashWire;
    OpenTab tOpen{};
    CHECK(UnpackOpenTab(PackOpenTab({kTabShared, 4}), &tOpen) && tOpen.eTab == kTabShared && tOpen.nPage == 4);
    CHECK(!UnpackOpenTab(PackOpenTab({kTabShared, 5}), &tOpen) && !UnpackOpenTab(PackOpenTab({kTabGems, 1}), &tOpen));
    CHECK(!UnpackOpenTab(kTabCount, &tOpen) && !UnpackOpenTab(0x10001, &tOpen) && !UnpackOpenTab(0xFFFFFFFF, &tOpen));
    Take tTake{};
    CHECK(UnpackTake(PackTake({0xFEDC, kTakeMax, kToCube}), &tTake) && tTake.nItemNumber == 0xFEDC &&
          tTake.nCount == kTakeMax && tTake.eTarget == kToCube);
    CHECK(!UnpackTake(PackTake({1, 2, kToBag}), &tTake) && !UnpackTake(PackTake({1, 0, kToBag}), &tTake));
    CHECK(!UnpackTake(PackTake({1, 3, kToPointer}), &tTake) && !UnpackTake(0x03010001, &tTake));
    CHECK(!IsCommand(0xFF) && IsCommand(kCmdOpenTab) && IsCommand(kCmdGoldOut) && IsCommand(kCmdFillQuiver) && !IsCommand(kEndCommand));
    CHECK(kCmdGoldOut == 0x106 && kCmdFillQuiver == 0x107);  // older programs know the first by their numbers

    Packet tPacket;
    tPacket.eKind = kMessage;
    tPacket.ePlace = kTabShared;
    tPacket.nPage = 4;
    tPacket.nCount = 99;
    tPacket.nItemNumber = 0x1234;
    tPacket.nText = kTextLeftOver;
    tPacket.nValue = 0xFEDCBA98;
    uint8_t aBytes[kPacketSize];
    Encode(tPacket, aBytes);
    const uint8_t aWant[kPacketSize] = {0x2B, 3, 1, 4, 99, 0, 0x34, 0x12, kTextLeftOver, 0, 0x98, 0xBA, 0xDC, 0xFE, 0, 0};
    CHECK(memcmp(aBytes, aWant, sizeof(aWant)) == 0);
    Packet tBack;
    CHECK(Decode(aBytes, &tBack) && tBack.eKind == kMessage && tBack.ePlace == kTabShared && tBack.nPage == 4 && tBack.nCount == 99 &&
          tBack.nItemNumber == 0x1234 && tBack.nText == kTextLeftOver && tBack.nValue == 0xFEDCBA98);
    const uint8_t aBad[][2] = {{0, 0x2C}, {1, kPacketKindCount}, {2, kTabCount}, {3, 5}, {4, 100}, {8, kTextOverWire}, {9, 1}};
    for (const auto& t : aBad) {
        uint8_t aChanged[kPacketSize];
        memcpy(aChanged, aWant, sizeof(aWant));
        aChanged[t[0]] = t[1];
        CHECK_AT(!Decode(aChanged, &tBack), t[0]);
    }
    for (uint32_t i = 1; i < kTextCount; i++) {
        CHECK_AT(*Words(i) != 0, i);
    }
    // The message box has four lines of about 22 letters, broken at words.
    for (uint32_t nText : {kTextStashKept, kTextCharacterKept}) {
        char aText[300];
        snprintf(aText, sizeof(aText), Words(nText), "Fifteen-Letters");
        CHECK_AT((strstr(aText, "Fifteen-Letters") != nullptr) == (nText == kTextCharacterKept), nText);
        size_t nLines = 1, nLine = 0;
        for (const char* p = aText; *p;) {
            const size_t nWord = strcspn(p, " ");
            if (nLine && nLine + 1 + nWord > 22) {
                nLines++;
                nLine = 0;
            }
            nLine += (nLine ? 1 : 0) + nWord;
            p += nWord + (p[nWord] == ' ');
        }
        CHECK_AT(nLines <= 4, nText);
    }
    CHECK(!*Words(kTextNone) && !*Words(kTextCount) && !*Words(0xFFFFFFFF));
}

// ---- the first table of 5.3 ----

int PairNow(bool bNoStash = false);

enum class Want { Nothing, Both, Stay, Aside, Untouched };

// Puts the three files there ("" for none), recovers twice and compares.
void Row(const char* szName, const std::string& sP, const std::string& sA, const std::string& sS, Want eWant) {
    g_sRow = szName;
    Files t;
    for (const auto& f : Files{{kP, sP}, {"Bram.d2s", sA}, {kS, sS}}) {
        if (!f.second.empty()) {
            t.insert(f);
        }
    }
    SetAll(t);
    const Recovered tAnswer = DoRecover();
    const Files tAfter = All(), tFiles = Without(tAfter, {kSeen});
    switch (eWant) {
    case Want::Nothing:
        CHECK(tAnswer.eAnswer == Recovery::Nothing && tAfter == t && tAnswer.MayLoad());
        break;
    case Want::Both:
        CHECK(tAnswer.eAnswer == Recovery::Finished && tAnswer.sName == "Bram" && tAnswer.MayLoad());
        CHECK(tFiles == (Files{{"Bram.d2s", A(1)}, {kS, S(1)}}));
        break;
    case Want::Stay:
        t.erase(kP);
        CHECK(tAnswer.eAnswer == Recovery::Finished && tFiles == t);
        break;
    case Want::Aside:
        CHECK(tAnswer.eAnswer == Recovery::SetAside && tAnswer.MayLoad() && Asides() == std::vector<std::string>{tAnswer.sFile});
        t.erase(kP);
        t[tAnswer.sFile] = sP;
        CHECK(tAfter == t);
        break;
    case Want::Untouched:
        CHECK(tAnswer.eAnswer == Recovery::TooNew && tAfter == t && !tAnswer.MayLoad());
        break;
    }
    const Recovered tAgain = DoRecover();
    CHECK(tAgain.eAnswer == (eWant == Want::Untouched ? Recovery::TooNew : Recovery::Nothing) && All() == tAfter);
    g_sRow.clear();
}

void TestFirstTable() {
    const std::string sP = PendingOf(1), sFirst = PendingOf(1, true);
    const std::string aA[] = {A(0), A(1), A(2)}, aS[] = {S(0), S(1), S(2)};
    std::string sCut = aS[0].substr(0, 40), sBroken = sP;
    sBroken[sBroken.size() / 2] ^= 1;

    Row("none / any / any", "", aA[0], aS[0], Want::Nothing);
    Row("none / any / missing", "", aA[2], "", Want::Nothing);
    Row("whole / old / old", sP, aA[0], aS[0], Want::Both);
    Row("whole / old / missing, and P says missing", sFirst, aA[0], "", Want::Both);
    Row("whole / new / old", sP, aA[1], aS[0], Want::Both);
    Row("whole / new / missing, and P says missing", sFirst, aA[1], "", Want::Both);
    Row("whole / new / new", sP, aA[1], aS[1], Want::Both);
    Row("whole / new / new, first save", sFirst, aA[1], aS[1], Want::Both);
    Row("whole / old / new", sP, aA[0], aS[1], Want::Both);
    Row("whole / other / old", sP, aA[2], aS[0], Want::Aside);
    Row("whole / missing / old", sP, "", aS[0], Want::Aside);
    Row("whole / other / missing, and P says missing", sFirst, aA[2], "", Want::Aside);
    Row("whole / other / new", sP, aA[2], aS[1], Want::Stay);
    Row("whole / missing / new", sP, "", aS[1], Want::Stay);
    Row("whole / old / other", sP, aA[0], aS[2], Want::Aside);
    Row("whole / new / other", sP, aA[1], aS[2], Want::Aside);
    Row("whole / old / deleted", sP, aA[0], "", Want::Aside);
    Row("whole / new / deleted", sP, aA[1], "", Want::Aside);
    Row("whole / old / damaged", sP, aA[0], sCut, Want::Aside);
    Row("whole / new / damaged", sP, aA[1], sCut, Want::Aside);
    Row("whole / old / there, but P says missing", sFirst, aA[0], aS[0], Want::Aside);
    Row("whole / other / other", sP, aA[2], aS[2], Want::Aside);
    Row("whole / missing / missing", sP, "", "", Want::Aside);
    Row("damaged / any / any", sBroken, aA[0], aS[0], Want::Aside);
    Row("damaged, cut / any / any", sP.substr(0, 100), aA[1], aS[0], Want::Aside);
    Row("too new / any / any", Newer(sP), aA[0], aS[0], Want::Untouched);

    g_sRow = "d2pnew left over";
    SetAll({{"Bram.d2s", aA[0]}, {kS, aS[0]}, {std::string(kP) + ".d2pnew", sP.substr(0, 500)}});
    CHECK(DoRecover().eAnswer == Recovery::Nothing && All() == (Files{{"Bram.d2s", aA[0]}, {kS, aS[0]}}));

    g_sRow = "whole / unreadable";
    if (geteuid() != 0) {
        SetAll({{"Bram.d2s", aA[1]}, {kS, aS[0]}, {kP, sP}});
        chmod(PathOf(kS).c_str(), 0);
        const Recovered t = DoRecover();
        chmod(PathOf(kS).c_str(), 0644);
        CHECK(t.eAnswer == Recovery::SetAside && Get(kS) == aS[0] && Get("Bram.d2s") == aA[1] && Get(t.sFile) == sP);
    }

    // The save says "missing", and there is something nobody can read: that is not missing.
    g_sRow = "whole / unreadable, but P says missing";
    SetAll({});
    g_aRefused = {"Bram.d2s"};
    CHECK(Save(1).bSafe);
    g_aRefused.clear();
    const std::string sBothNew = Get(kP);
    for (const char* szLink : {kS, "Bram.d2s"}) {
        SetAll({{kP, sBothNew}});
        CHECK(symlink(szLink, PathOf(szLink).c_str()) == 0);
        const Pair tNow = Fingerprints(Lock(g_sSave, ""), Kind::Softcore, "Bram");
        CHECK((szLink == kS ? tNow.tStash : tNow.tCharacter).eIs == Fingerprint::Is::Unreadable);
        const Recovered t = DoRecover();
        struct stat tStat;
        CHECK(t.eAnswer == Recovery::SetAside && Get(t.sFile) == sBothNew);
        CHECK(lstat(PathOf(szLink).c_str(), &tStat) == 0 && S_ISLNK(tStat.st_mode));
        CHECK(!Save(1).bSafe && lstat(PathOf(szLink).c_str(), &tStat) == 0 && S_ISLNK(tStat.st_mode));
        Remove(szLink);
    }
    if (geteuid() != 0) {
        for (const char* szClosed : {kS, "Bram.d2s"}) {
            SetAll({{kP, sBothNew}, {szClosed, "closed"}});
            chmod(PathOf(szClosed).c_str(), 0);
            const Recovered t = DoRecover();
            chmod(PathOf(szClosed).c_str(), 0644);
            CHECK(t.eAnswer == Recovery::SetAside && Get(szClosed) == "closed" && Get(t.sFile) == sBothNew);
        }
    }
    SetAll({{kP, sBothNew}});
    CHECK(DoRecover().eAnswer == Recovery::Finished && PairNow() == 1);

    // The program's own trouble says nothing about the files.
    g_sRow = "too many open files";
    SetAll({{"Bram.d2s", aA[1]}, {kS, aS[0]}, {kP, sP}});
    {
        const Lock tLock(g_sSave, "");
        struct rlimit tOld, tNone;
        getrlimit(RLIMIT_NOFILE, &tOld);
        tNone = {0, tOld.rlim_max};
        const Files t = All();
        setrlimit(RLIMIT_NOFILE, &tNone);
        const Recovered tAnswer = Recover(tLock, Kind::Softcore);
        const State eState = Read(tLock, Kind::Softcore, nullptr);
        setrlimit(RLIMIT_NOFILE, &tOld);
        CHECK(tAnswer.eAnswer == Recovery::NoSpace && tAnswer.nError == EMFILE && eState == State::NotNow && All() == t);
    }
    CHECK(DoRecover().eAnswer == Recovery::Finished && Get(kS) == aS[1]);

    g_sRow = "the last save can't be finished";
    for (const char* szRefused : {"Bram.d2s", kS, kP}) {
        SetAll({{"Bram.d2s", aA[0]}, {kS, aS[0]}, {kP, sP}});
        g_aRefused = g_aKept = {szRefused};
        for (int i = 0; i < 2; i++) {
            const Recovered t = DoRecover();
            CHECK(t.eAnswer == Recovery::NoSpace && t.nError && t.sName == "Bram" && !t.MayLoad() && Get(kP) == sP);
        }
        g_aRefused.clear();
        g_aKept.clear();
        CHECK(DoRecover().eAnswer == Recovery::Finished && Get("Bram.d2s") == aA[1] && Get(kS) == aS[1] && !IsThere(kP));
    }

    // An aside file is never replaced, also in the same second.
    g_sRow = "two aside";
    SetAll({});
    std::set<std::string> aAside;
    for (int i = 0; i < 4; i++) {
        Put(kP, "bad" + std::to_string(i));
        aAside.insert(DoRecover().sFile);
    }
    CHECK(aAside.size() == 4 && Asides().size() == 4);
    g_sRow.clear();
}

// ---- the hook of Recover ----

struct Hooked {
    int nCalls = 0;
    std::string sDir;
    Kind eKind = Kind::Softcore;
    Recovery eAnswer = Recovery::Nothing;
    std::string sFile;
    bool bHeld = false;
    Files tFiles;
};
Hooked g_tHooked;

HookAnswer Hook(const Lock& tLock, Kind eKind, const Recovered& tAnswer) {
    // Reading here would wait for ever if Recover still kept the others out.
    const Fingerprint tStash = Fingerprints(tLock, eKind, "Bram").tStash;
    CHECK(tLock.IsHeld() == (tStash.eIs != Fingerprint::Is::Unreadable));
    g_tHooked = {g_tHooked.nCalls + 1, tLock.Dir(), eKind, tAnswer.eAnswer, tAnswer.sFile, tLock.IsHeld(), All()};
    return {};
}

HookAnswer g_tHookSays;
std::atomic<int> g_nInHook{0};

// What the hook answers can stop a load, never allow one, and is handed out beside the stash's own answer.
void TestHookAnswers() {
    const std::string sP = PendingOf(1);
    const Files aFiles[] = {
        {{"Bram.d2s", A(0)}, {kS, S(0)}},                      // Nothing
        {{"Bram.d2s", A(0)}, {kS, S(0)}, {kP, sP}},            // Finished
        {{"Bram.d2s", A(2)}, {kS, S(0)}, {kP, sP}},            // SetAside
        {{"Bram.d2s", A(0)}, {kS, S(0)}, {kP, sP}},            // NoSpace
        {{"Bram.d2s", A(0)}, {kS, S(0)}, {kP, Newer(sP)}},     // TooNew
    };
    for (int nOwn = 0; nOwn < 5; nOwn++) {
        for (int nHook = 0; nHook < 5; nHook++) {
            const long nCase = nOwn * 10 + nHook;
            const Recovery eOwn = (Recovery)nOwn, eHook = (Recovery)nHook;
            SetAll(aFiles[nOwn]);
            if (eOwn == Recovery::NoSpace) {
                g_aRefused = {kS};
            }
            g_tHookSays = {eHook, eHook == Recovery::NoSpace ? EDQUOT : 0};
            SetRecoverHook([](const Lock&, Kind, const Recovered&) { return g_tHookSays; });
            const Recovered t = DoRecover();
            SetRecoverHook(nullptr);
            g_aRefused.clear();
            const bool bOwnLets = nOwn < 3, bHookLets = nHook < 3;
            CHECK_AT(t.eAnswer == (bOwnLets && !bHookLets ? eHook : eOwn), nCase);
            CHECK_AT(t.MayLoad() == (bOwnLets && bHookLets), nCase);
            CHECK_AT(t.nError == (eOwn == Recovery::NoSpace ? ENOSPC : bOwnLets && eHook == Recovery::NoSpace ? EDQUOT : 0), nCase);
            CHECK_AT(t.tHook.eAnswer == eHook && t.tHook.nError == g_tHookSays.nError, nCase);
            CHECK_AT((t.sName == "Bram") == (nOwn >= 1 && nOwn <= 3), nCase);
            CHECK_AT(eOwn == Recovery::SetAside ? Get(t.sFile) == sP : t.sFile.empty(), nCase);
        }
    }

    g_sRow = "two threads in the hook at once";
    SetAll(aFiles[0]);
    g_nInHook = 0;
    SetRecoverHook([](const Lock&, Kind, const Recovered&) {
        ++g_nInHook;
        for (int i = 0; i < 5000 && g_nInHook < 2; i++) {
            usleep(1000);
        }
        return HookAnswer();
    });
    std::thread tOther([] { DoRecover(Kind::Hardcore); });
    DoRecover();
    CHECK(g_nInHook == 2);
    tOther.join();
    SetRecoverHook(nullptr);
    g_sRow.clear();
}

void TestHook() {
    const std::string sP = PendingOf(1);
    struct {
        const char* szName;
        Files tFiles;
        const char* szRefused;
        Recovery eWant;
    } const aCases[] = {
        {"nothing to do", {{"Bram.d2s", A(0)}, {kS, S(0)}}, nullptr, Recovery::Nothing},
        {"finished", {{"Bram.d2s", A(0)}, {kS, S(0)}, {kP, sP}}, nullptr, Recovery::Finished},
        {"finished, only deleted", {{"Bram.d2s", A(2)}, {kS, S(1)}, {kP, sP}}, nullptr, Recovery::Finished},
        {"set aside", {{"Bram.d2s", A(2)}, {kS, S(0)}, {kP, sP}}, nullptr, Recovery::SetAside},
        {"damaged", {{"Bram.d2s", A(0)}, {kS, S(0)}, {kP, "x"}}, nullptr, Recovery::SetAside},
        {"no space", {{"Bram.d2s", A(0)}, {kS, S(0)}, {kP, sP}}, kS, Recovery::NoSpace},
        {"too new", {{"Bram.d2s", A(0)}, {kS, S(0)}, {kP, Newer(sP)}}, nullptr, Recovery::TooNew},
    };
    // The name of an aside file has the time in it.
    const auto NoDate = [](Files t, const std::string& sFile) {
        if (t.count(sFile)) {
            t["aside"] = t[sFile];
            t.erase(sFile);
        }
        return t;
    };
    for (const auto& t : aCases) {
        g_sRow = t.szName;
        g_aRefused.clear();
        if (t.szRefused) {
            g_aRefused = {t.szRefused};
        }
        SetAll(t.tFiles);
        const Recovered tWithout = DoRecover();
        const Files tFilesWithout = NoDate(All(), tWithout.sFile);

        SetAll(t.tFiles);
        g_tHooked = Hooked();
        SetRecoverHook(Hook);
        const Recovered tWith = DoRecover();
        const Files tAfter = All();
        CHECK(g_tHooked.nCalls == 1 && g_tHooked.sDir == g_sSave && g_tHooked.eKind == Kind::Softcore && g_tHooked.bHeld);
        CHECK(g_tHooked.eAnswer == t.eWant && g_tHooked.sFile == tWith.sFile && g_tHooked.tFiles == tAfter);
        DoRecover(Kind::Hardcore);
        CHECK(g_tHooked.nCalls == 2 && g_tHooked.eKind == Kind::Hardcore && g_tHooked.eAnswer == Recovery::Nothing);
        SetRecoverHook(nullptr);

        CHECK(tWith.eAnswer == tWithout.eAnswer && tWith.sName == tWithout.sName && tWith.nError == tWithout.nError);
        CHECK(NoDate(tAfter, tWith.sFile) == tFilesWithout);
    }
    g_aRefused.clear();

    g_sRow = "a lock that is not held";
    g_tHooked = Hooked();
    SetRecoverHook(Hook);
    CHECK(Recover(Lock("", ""), Kind::Softcore).eAnswer == Recovery::NoSpace && g_tHooked.nCalls == 1 && !g_tHooked.bHeld);
    g_sRow = "a save does not call it";
    SetAll({{"Bram.d2s", A(0)}, {kS, S(0)}});
    CHECK(Save(1).bFinished && g_tHooked.nCalls == 1);
    for (const auto& tFiles : {Files{{"Bram.d2s", A(0)}, {kS, S(0)}, {kP, sP}}, Files{{"Bram.d2s", A(2)}, {kS, S(0)}, {kP, sP}},
                               Files{{"Bram.d2s", A(0)}, {kS, S(0)}, {kP, "x"}}, Files{{"Bram.d2s", A(0)}, {kS, S(0)}, {kP, Newer(sP)}}}) {
        for (bool bNull : {false, true}) {
            SetAll(tFiles);
            Save(2, "Bram", bNull);
            CHECK(g_tHooked.nCalls == 1);
        }
    }
    SetAll({{"Bram.d2s", A(0)}, {kS, S(0)}, {kP, sP}});
    g_aRefused = {kS};
    CHECK(!Save(2).bFinished && g_tHooked.nCalls == 1);
    g_aRefused.clear();
    SetRecoverHook(nullptr);
    CHECK(DoRecover().eAnswer == Recovery::Finished && g_tHooked.nCalls == 1);
    g_sRow.clear();
}

// ---- killed and failing at every step ----

// Runs pfn in a child that ends itself by SIGKILL at call nAt. False when the child got to its end.
bool KilledAt(Do eDo, int nAt, const std::function<void()>& pfn) {
    fflush(nullptr);
    const pid_t nPid = fork();
    if (nPid == 0) {
        g_eDo = eDo;
        g_nAt = nAt;
        g_nCalls = 0;
        pfn();
        _exit(0);
    }
    int nStatus = 0;
    CHECK(nPid > 0 && waitpid(nPid, &nStatus, 0) == nPid);
    const bool bKilled = WIFSIGNALED(nStatus) && WTERMSIG(nStatus) == SIGKILL;
    CHECK(bKilled || (WIFEXITED(nStatus) && WEXITSTATUS(nStatus) == 0));
    return bKilled;
}

// The number of the state both files are in; -1 for two different ones or anything else on the disk.
int PairNow(bool bNoStash) {
    const Files t = Without(All(), {kSeen});
    for (int n = 0; n < 3; n++) {
        if (t == Files{{"Bram.d2s", A(n)}, {kS, S(n)}} || (n == 0 && bNoStash && t == Files{{"Bram.d2s", A(0)}})) {
            return n;
        }
    }
    return -1;
}

struct Start {
    const char* szName;
    bool bNoStash;
    const char* szStuck;  // save 1 is stuck there, and save 2 is the one tested
};
const Start kStarts[] = {
    {"a save", false, nullptr},
    {"the first shared save", true, nullptr},
    {"a save with an earlier one stuck at A", false, "Bram.d2s"},
    {"a save with an earlier one stuck at S", false, kS},
    {"a save with an earlier one stuck at the delete", false, kP},
    {"a save with the first shared one stuck at A", true, "Bram.d2s"},
    {"a save with the first shared one stuck at S", true, kS},
};

Files Begin(const Start& tStart) {
    SetAll(tStart.bNoStash ? Files{{"Bram.d2s", A(0)}} : Files{{"Bram.d2s", A(0)}, {kS, S(0)}});
    if (tStart.szStuck) {
        (tStart.szStuck == kP ? g_aKept : g_aRefused) = {tStart.szStuck};
        const Written t = Save(1);
        g_aRefused.clear();
        g_aKept.clear();
        CHECK(t.bSafe && !t.bFinished && IsThere(kP));
    }
    return All();
}

void TestKills() {
    int nKills = 0, nAgain = 0;
    std::set<std::pair<Do, Files>> aTried;  // many steps leave the same files
    for (const Start& tStart : kStarts) {
        g_sRow = tStart.szName;
        const Files tBegin = Begin(tStart);
        const int nOld = tStart.szStuck ? 1 : 0;
        for (Do eDo : {Do::KillBefore, Do::KillHalf, Do::KillAfter}) {
            std::set<int> aSeen;
            const Sample tSample(4);
            int nAt = tSample.nFirst;
            for (;; nAt += tSample.nBy) {
                SetAll(tBegin);
                if (!KilledAt(eDo, nAt, [&] { Save(nOld + 1); })) {
                    break;
                }
                nKills++;
                const Files tDead = All();
                const Recovered tAnswer = DoRecover();
                const int nNow = PairNow(tStart.bNoStash);
                CHECK_AT(tAnswer.eAnswer != Recovery::SetAside && tAnswer.MayLoad(), nAt);
                CHECK_AT(nNow == nOld || nNow == nOld + 1, nAt);
                CHECK_AT(!Seen::Compare(Lock(g_sSave, ""), Kind::Softcore, "Bram"), nAt);
                aSeen.insert(nNow);
                // Recover is killed at each of its own steps as well, then runs again.
                const Sample tInner(5);
                for (int nInner = tInner.nFirst; nInner != tInner.nFirst || aTried.insert({eDo, tDead}).second; nInner += tInner.nBy) {
                    SetAll(tDead);
                    if (!KilledAt(eDo, nInner, [] { DoRecover(); })) {
                        break;
                    }
                    nAgain++;
                    CHECK_AT(DoRecover().eAnswer != Recovery::SetAside && PairNow(tStart.bNoStash) == nNow, nAt * 1000 + nInner);
                }
            }
            CHECK(PairNow() == nOld + 1);
            CHECK_AT(nAt >= 12 && aSeen == (std::set<int>{nOld, nOld + 1}), nAt);
        }
    }
    printf("%d kills in a save, %d in the recovery after one\n", nKills, nAgain);
    g_sRow.clear();
}

// Set aside, killed at every step: the save under way is there under one of its names, and nothing else changed.
void TestKillAside() {
    g_sRow = "killed while setting aside";
    const std::string sP = PendingOf(1);
    for (Do eDo : {Do::KillBefore, Do::KillAfter}) {
        int nAt = 0;
        for (;; nAt++) {
            SetAll({{"Bram.d2s", A(2)}, {kS, S(2)}, {kP, sP}});
            if (!KilledAt(eDo, nAt, [] { DoRecover(); })) {
                break;
            }
            DoRecover();
            const auto a = Asides();
            CHECK_AT(a.size() == 1 && Get(a[0]) == sP && !IsThere(kP) && Get("Bram.d2s") == A(2) && Get(kS) == S(2), nAt);
        }
        CHECK(nAt >= 2);
    }
    g_sRow.clear();
}

// Each write, sync, rename and delete fails once; then the program ends, or saves again and ends.
void TestFailures() {
    for (const Start& tStart : kStarts) {
        g_sRow = tStart.szName;
        const Files tBegin = Begin(tStart);
        const int nOld = tStart.szStuck ? 1 : 0;
        int nFailed = 0, nWaiting = 0;
        for (int nError : {ENOSPC, EIO}) {
            const Sample tSample(4);
            for (int nAt = tSample.nFirst;; nAt += tSample.nBy) {
                SetAll(tBegin);
                g_nError = nError;
                g_nAt = nAt;
                g_nCalls = 0;
                g_eDo = Do::Fail;
                const Written t = Save(nOld + 1);
                g_eDo = Do::Nothing;
                if (g_nCalls <= nAt) {
                    CHECK(t.bSafe && t.bFinished);
                    break;
                }
                nFailed += !t.bSafe;
                nWaiting += t.bSafe && !t.bFinished;
                CHECK_AT(t.bSafe || t.eWhy == (nError == ENOSPC ? Why::NoSpace : Why::WriteFailed), nAt);
                CHECK_AT(t.bFinished == (t.bSafe && !IsThere(kP)) && t.sAsideFile.empty(), nAt);
                const Files tAfter = All();

                CHECK_AT(DoRecover().MayLoad(), nAt);
                // A folder that did not sync: the new files may be there, and it is only not known whether they last.
                const int nNow = PairNow(tStart.bNoStash);
                CHECK_AT(nNow == (t.bSafe ? nOld + 1 : nOld) || (!t.bSafe && g_sFailed == "sync ." && nNow == nOld + 1), nAt);
                CHECK_AT(!Seen::Compare(Lock(g_sSave, ""), Kind::Softcore, "Bram"), nAt);

                if (nOld == 0) {
                    SetAll(tAfter);
                    const Written tNext = Save(2);
                    CHECK_AT(tNext.bSafe && tNext.bFinished && tNext.sAsideFile.empty() && PairNow() == 2, nAt);
                    CHECK_AT(DoRecover().eAnswer == Recovery::Nothing && PairNow() == 2, nAt);
                    CHECK_AT(!Seen::Compare(Lock(g_sSave, ""), Kind::Softcore, "Bram"), nAt);
                }
            }
        }
        CHECK(nFailed > 0 && nWaiting > 0);
    }
    g_sRow.clear();
}

// ---- the second table of 5.3 ----

void SetFileLimit(rlim_t n) {
    struct rlimit t;
    getrlimit(RLIMIT_FSIZE, &t);
    t.rlim_cur = n;
    setrlimit(RLIMIT_FSIZE, &t);
}

void TestSecondTable() {
    const Files tOld = {{"Bram.d2s", A(0)}, {kS, S(0)}};
    const auto Is = [](const Files& t) { return Without(All(), {kSeen}) == t; };

    g_sRow = "step 1 (too large)";
    SetAll(tOld);
    const Bytes aStash = B(S(1));
    Written t = SavePair(Lock(g_sSave, ""), Kind::Softcore, "Bram", Bytes(0x10001, 'x'), &aStash);
    CHECK(!t.bSafe && t.eWhy == Why::TooLarge && All() == tOld);

    g_sRow = "step 3, no earlier P";
    SetFileLimit(1000);
    t = Save(1);
    SetFileLimit(RLIM_INFINITY);
    CHECK(!t.bSafe && t.eWhy == Why::NoSpace && t.nError == EFBIG && Is(tOld));
    CHECK(DoRecover().eAnswer == Recovery::Nothing && Is(tOld));
    CHECK(Save(1).bFinished && PairNow() == 1);

    g_sRow = "step 3, earlier P of this character";
    SetAll(tOld);
    g_aRefused = {"Bram.d2s"};
    CHECK(Save(1).bSafe);
    const std::string sEarlier = Get(kP);
    g_aRefused = {"Bram.d2s", kP};
    t = Save(2);
    CHECK(!t.bSafe && t.eWhy == Why::NoSpace && Get(kP) == sEarlier && Get("Bram.d2s") == A(0) && Get(kS) == S(0));
    g_aRefused.clear();
    CHECK(DoRecover().eAnswer == Recovery::Finished && PairNow() == 1);

    g_sRow = "step 4, at A";
    SetAll(tOld);
    g_aRefused = {"Bram.d2s"};
    t = Save(1);
    g_aRefused.clear();
    CHECK(t.bSafe && !t.bFinished && t.nError == ENOSPC && Get("Bram.d2s") == A(0) && Get(kS) == S(0) && IsThere(kP));
    CHECK(DoRecover().eAnswer == Recovery::Finished && PairNow() == 1);

    g_sRow = "step 4, at S";
    SetAll(tOld);
    g_aRefused = {kS};
    t = Save(1);
    g_aRefused.clear();
    CHECK(t.bSafe && !t.bFinished && Get("Bram.d2s") == A(1) && Get(kS) == S(0) && IsThere(kP));
    CHECK(DoRecover().eAnswer == Recovery::Finished && PairNow() == 1);

    g_sRow = "step 4, deleting P";
    SetAll(tOld);
    g_aKept = {kP};
    t = Save(1);
    CHECK(t.bSafe && !t.bFinished && t.nError == EIO && Get("Bram.d2s") == A(1) && Get(kS) == S(1) && IsThere(kP));
    CHECK(DoRecover().eAnswer == Recovery::NoSpace && Get("Bram.d2s") == A(1) && Get(kS) == S(1));
    g_aKept.clear();
    CHECK(DoRecover().eAnswer == Recovery::Finished && PairNow() == 1);

    g_sRow = "finishing P in step 2 fails, new P written";
    for (const char* szRefused : {"Bram.d2s", kS}) {
        SetAll(tOld);
        g_aRefused = {szRefused};
        CHECK(Save(1).bSafe);
        t = Save(2);
        g_aRefused.clear();
        CHECK(t.bSafe && !t.bFinished && Get(kS) == S(0) && IsThere(kP));
        const Files tStuck = All();
        CHECK(DoRecover().eAnswer == Recovery::Finished && PairNow() == 2 && Asides().empty());
        // The next save in the same run, in place of the end of the program.
        SetAll(tStuck);
        CHECK(Save(2).bFinished && PairNow() == 2);
    }

    // "step 2, P of another character can't be finished", with the brief's test 4: Bram fails, Cora is saved in the same run.
    g_sRow = "step 2, P of another character can't be finished";
    Files tTwo = tOld;
    tTwo["Cora.d2s"] = A(0, "Cora");
    for (const char* szRefused : {"Bram.d2s", kS}) {
        SetAll(tTwo);
        g_aRefused = {szRefused};
        CHECK(Save(1).bSafe);
        const Files tBefore = All();
        for (bool bNull : {false, true}) {
            t = Save(2, "Cora", bNull);
            CHECK(!t.bSafe && t.eWhy == Why::OtherPending && t.sOther == "Bram" && t.nError == ENOSPC);
            CHECK(Without(All(), {kSeen}) == Without(tBefore, {kSeen}));
        }
        g_aRefused.clear();
        CHECK(Save(2, "Cora").bFinished);
        CHECK(Is({{"Bram.d2s", A(1)}, {"Cora.d2s", A(2, "Cora")}, {kS, S(2)}}));
    }

    // One full disk for both: nothing at all can be written.
    g_sRow = "full disk";
    SetAll(tOld);
    const rlim_t nPending = PendingOf(1).size();
    SetAll(tOld);
    for (rlim_t nLimit : {(rlim_t)0, (rlim_t)1, nPending / 2, nPending - 1}) {
        SetFileLimit(nLimit);
        t = Save(1);
        SetFileLimit(RLIM_INFINITY);
        CHECK_AT(!t.bSafe && Is(tOld), nLimit);
    }
    g_sRow.clear();
}

// ---- which of the two are written ----

void TestAlone() {
    SetAll({{"Bram.d2s", A(0)}, {kS, S(0)}});
    Written t = Save(1, "Bram", true);
    CHECK(t.bSafe && t.bFinished && Get("Bram.d2s") == A(1) && Get(kS) == S(0) && !IsThere(kP));
    // The same bytes as on the disk: the character alone, so the refused stash is no trouble.
    g_aRefused = {kS, kP};
    const Bytes aSame = B(S(0));
    t = SavePair(Lock(g_sSave, ""), Kind::Softcore, "Bram", B(A(2)), &aSame);
    g_aRefused.clear();
    CHECK(t.bSafe && Get("Bram.d2s") == A(2) && !IsThere(kP));

    // While this character's P waits, a save without a stash takes the stash from it: A is never written alone.
    for (const char* szRefused : {"Bram.d2s", kS}) {
        SetAll({{"Bram.d2s", A(0)}, {kS, S(0)}});
        g_aRefused = {szRefused};
        CHECK(Save(1).bSafe);
        t = Save(2, "Bram", true);
        g_aRefused.clear();
        CHECK(t.bSafe && !t.bFinished && DoRecover().eAnswer == Recovery::Finished);
        CHECK(Get("Bram.d2s") == A(2) && Get(kS) == S(1) && !IsThere(kP));
    }

    // Changed back to what the disk has while P holds another stash: still a pair.
    SetAll({{"Bram.d2s", A(0)}, {kS, S(0)}});
    g_aRefused = {"Bram.d2s"};
    CHECK(Save(1).bSafe);
    t = SavePair(Lock(g_sSave, ""), Kind::Softcore, "Bram", B(A(2)), &aSame);
    g_aRefused.clear();
    CHECK(t.bSafe && DoRecover().eAnswer == Recovery::Finished && Get("Bram.d2s") == A(2) && Get(kS) == S(0));

    // Such a P with a character from outside: nobody can say whether it was done, so it is kept.
    SetAll({{"Bram.d2s", A(0)}, {kS, S(0)}});
    g_aRefused = {"Bram.d2s"};
    CHECK(Save(1).bSafe && SavePair(Lock(g_sSave, ""), Kind::Softcore, "Bram", B(A(2)), &aSame).bSafe);
    g_aRefused.clear();
    Put("Bram.d2s", "outside");
    CHECK(DoRecover().eAnswer == Recovery::SetAside && Get("Bram.d2s") == "outside" && Get(kS) == S(0));

    // Set aside on the way: told, and a save without a stash asks for it.
    const std::string sP = PendingOf(1);
    SetAll({{"Bram.d2s", "outside"}, {kS, S(0)}, {kP, sP}});
    t = Save(2, "Bram", true);
    CHECK(!t.bSafe && t.eWhy == Why::ChangedOutside && t.sAsideName == "Bram" && Get(t.sAsideFile) == sP && Get("Bram.d2s") == "outside");
    SetAll({{"Bram.d2s", "outside"}, {kS, S(0)}, {kP, sP}});
    t = Save(2);
    CHECK(t.bSafe && t.bFinished && Get(t.sAsideFile) == sP && Get("Bram.d2s") == A(2) && Get(kS) == S(2));
    CHECK(!t.sKeptCharacter.empty() && Get(t.sKeptCharacter) == "outside" && t.sKeptStash.empty());

    // It can't be set aside: it stays, and no save replaces it.
    for (const char* szName : {"Bram", "Cora"}) {
        for (bool bNull : {false, true}) {
            SetAll({{"Bram.d2s", "outside"}, {kS, S(0)}, {kP, sP}});
            const Files tBefore = All();
            g_bNoAside = true;
            CHECK(!Save(2, szName, bNull).bSafe && !DoRecover().MayLoad() && All() == tBefore);
            g_bNoAside = false;
        }
    }

    // A new character without a file, and an empty stash makes none.
    SetAll({});
    Bytes aEmpty;
    CHECK(Build(Stash(), "", Kind::Softcore, &aEmpty));
    CHECK(SavePair(Lock(g_sSave, ""), Kind::Softcore, "Bram", B(A(0)), &aEmpty).bFinished && !IsThere(kS));
    SetAll({});
    CHECK(Save(1).bFinished && PairNow() == 1);

    SetAll({{"Bram.d2s", A(0)}, {kS, S(0)}, {kP, Newer(sP)}});
    const Files tNewer = All();
    for (bool bNull : {false, true}) {
        t = Save(1, "Bram", bNull);
        CHECK(!t.bSafe && t.eWhy == Why::StashTooNew && All() == tNewer);
    }

    SetAll({{"Bram.d2s", A(0)}, {kS, S(0)}});
    const Files tOld = All();
    const Bytes aBad = B("no stash"), aHard = B(S(1, Kind::Hardcore)), aStash = B(S(1));
    CHECK(SavePair(Lock(g_sSave, ""), Kind::Softcore, "Bram", B(A(1)), &aBad).eWhy == Why::BadStash);
    CHECK(SavePair(Lock(g_sSave, ""), Kind::Softcore, "Bram", B(A(1)), &aHard).eWhy == Why::BadStash);
    for (const char* szName : {"", "../Bram", "a\\b", "SixteenLettersAB"}) {
        CHECK(SavePair(Lock(g_sSave, ""), Kind::Softcore, szName, B(A(1)), &aStash).eWhy == Why::BadName);
    }
    CHECK(All() == tOld);
}

// ---- changed outside during a game ----

Stash OutsideStash() {
    Stash t = StashOf(0);
    t.aPages[2].push_back({C("cap "), 2, 2, 0, 0, Bytes(40, 0xCC)});
    return t;
}
std::string X() {
    Bytes a;
    CHECK(Build(OutsideStash(), "", Kind::Softcore, &a));
    return Str(a);
}
bool Anywhere(const std::string& s) {
    const Files t = All();
    return std::any_of(t.begin(), t.end(), [&](const auto& f) { return f.second == s; });
}

void TestOutside() {
    const Files tOld = {{"Bram.d2s", A(0)}, {kS, S(0)}};
    const std::string sX = X(), sP = PendingOf(1);

    g_sRow = "S changed, no P";
    SetAll(tOld);
    Put(kS, sX);
    Written t = Save(1);
    CHECK(t.bFinished && Get("Bram.d2s") == A(1) && Get(kS) == S(1) && t.sAsideFile.empty() && t.sKeptCharacter.empty());
    CHECK(!t.sKeptStash.empty() && Get(t.sKeptStash) == sX && Same(t.tBase, FileNow(kS)));
    CHECK(Save(2).sKeptStash.empty() && Get(kS) == S(2) && Asides("SharedStash-Changed-").size() == 1);

    g_sRow = "S changed, P waits";
    for (const char* szStuck : {"Bram.d2s", kS}) {
        for (const char* szChanged : {kS, "Bram.d2s"}) {
            for (bool bNull : {false, true}) {
                SetAll(tOld);
                g_aRefused = {szStuck};
                CHECK(Save(1).bSafe);
                g_aRefused.clear();
                Put(szChanged, sX);
                t = Save(2, "Bram", bNull);
                CHECK(!t.sAsideFile.empty() && (szChanged == kS && bNull) == t.sKeptStash.empty() + t.sKeptCharacter.empty() - 1);
                CHECK(Anywhere(sX) && Anywhere(sP));
                if (bNull) {
                    CHECK(!t.bSafe && t.eWhy == Why::ChangedOutside && Get(szChanged) == sX);
                    t = Save(2);
                    CHECK(szChanged == kS ? Get(t.sKeptStash) == sX : t.sKeptStash.empty());
                }
                CHECK(t.bFinished && Get("Bram.d2s") == A(2) && Get(kS) == S(2) && Anywhere(sX) && Anywhere(sP));
                CHECK(Asides("SharedStash-Changed-").size() == 1);
            }
        }
    }

    g_sRow = "step 4 done, then the character replaced";
    SetAll({{"Bram.d2s", "outside"}, {kS, S(1)}, {kP, sP}});
    t = Save(2);
    CHECK(t.bFinished && Get(t.sKeptCharacter) == "outside" && t.sKeptStash.empty() && Get("Bram.d2s") == A(2));

    g_sRow = "nothing was changed outside";
    for (const char* szStuck : {"", "Bram.d2s", kS}) {
        g_aRefused.clear();
        SetAll(tOld);
        if (*szStuck) {
            g_aRefused = {szStuck};
        }
        for (int n : {1, 2, 0, 1}) {
            t = Save(n, "Bram", n == 0);
            CHECK(t.bSafe && t.sKeptStash.empty() && t.sKeptCharacter.empty() && t.sAsideFile.empty());
        }
    }
    g_aRefused.clear();
    CHECK(Save(2).bFinished && PairNow() == 2);

    // A P from before this game, finished by a save without stash bytes: its S is the base of the next one.
    SetAll({{"Bram.d2s", A(0)}, {kS, S(0)}, {kP, sP}});
    CHECK(Save(2, "Bram", true).bFinished && Get(kS) == S(1) && Save(2).sKeptStash.empty() && PairNow() == 2);

    g_sRow = "S was missing at the load, and is there now";
    SetAll({{"Bram.d2s", A(0)}});
    Put(kS, sX);
    t = Save(1);
    CHECK(t.bFinished && Get(t.sKeptStash) == sX && Get(kS) == S(1));

    g_sRow = "the copy fails";
    for (bool bP : {false, true}) {
        SetAll(tOld);
        if (bP) {
            SetAll({{"Bram.d2s", "outside"}, {kS, S(0)}, {kP, sP}});
        }
        Put(kS, sX);
        const Files tBefore = All();
        for (const char* szCopy : {".d2pkept", ".d2pstash"}) {
            if (!bP && !strcmp(szCopy, ".d2pkept")) {
                continue;
            }
            g_aRefused = {szCopy};
            t = Save(1);
            g_aRefused.clear();
            CHECK(!t.bSafe && t.eWhy == Why::NoSpace && t.sKeptStash.empty() && t.sKeptCharacter.empty() && All() == tBefore);
        }
        t = Save(2);
        CHECK(t.bFinished && Get(t.sKeptStash) == sX && bP == !t.sKeptCharacter.empty() && Get(kS) == S(2));
    }

    g_sRow = "copied, then the save fails: not copied again";
    SetAll(tOld);
    Put(kS, sX);
    for (int i = 0; i < 3; i++) {
        g_aRefused = {kP};
        t = Save(1);
        CHECK(!t.bSafe && t.sKeptStash.empty() == (i > 0) && Get(kS) == sX);
    }
    g_aRefused.clear();
    CHECK(Save(1).sKeptStash.empty() && Get(kS) == S(1) && Asides("SharedStash-Changed-").size() == 1 && Anywhere(sX));

    g_sRow = "without stash bytes S is not touched";
    for (const std::string& s : {sX, std::string("damaged"), Newer(S(1)), std::string()}) {
        SetAll(tOld);
        if (s.empty()) {
            Remove(kS);
        } else {
            Put(kS, s);
        }
        t = Save(1, "Bram", true);
        CHECK(t.bFinished && t.sKeptStash.empty() && IsThere(kS) == !s.empty() && Get(kS) == s && Asides("SharedStash-Changed-").empty());
    }
    g_sRow = "a damaged or newer S still refuses";
    for (const std::string& s : {std::string("damaged"), Newer(S(1))}) {
        SetAll(tOld);
        Put(kS, s);
        CHECK(!Save(1).bSafe && Get(kS) == s && Get("Bram.d2s") == A(0) && Asides("SharedStash-Changed-").empty());
    }
    g_sRow = "S deleted, or changed to what is saved";
    SetAll(tOld);
    Remove(kS);
    t = Save(1);
    CHECK(t.bFinished && t.sKeptStash.empty() && PairNow() == 1);
    Put(kS, S(2));
    CHECK(Save(2).sKeptStash.empty() && PairNow() == 2);

    g_sRow = "Read's base";
    SetAll(tOld);
    Fingerprint tBase;
    CHECK(Read(Lock(g_sSave, ""), Kind::Softcore, nullptr, &tBase) == State::Whole && Same(tBase, FileNow(kS)));
    const Bytes aStash = B(S(1));
    Fingerprint tNone;
    tNone.eIs = Fingerprint::Is::Unreadable;
    CHECK(WritePair(Lock(g_sSave, ""), Kind::Softcore, "Bram", B(A(1)), &aStash, tNone).eWhy == Why::BadStash && Get(kS) == S(0));
    CHECK(WritePair(Lock(g_sSave, ""), Kind::Softcore, "Bram", B(A(1)), &aStash, tBase).bFinished);
    g_sRow.clear();
}

// Killed, or one call failing, at every step of a save over changed files: they stay somewhere, whole, and so does the P.
void TestOutsideSteps() {
    const std::string sX = X(), sP = PendingOf(1);
    for (bool bP : {false, true}) {
        g_sRow = bP ? "S and A changed while P waits" : "S changed";
        const std::string sA = bP ? "outside" : A(0);
        const auto Start = [&] {
            SetAll(bP ? Files{{"Bram.d2s", sA}, {kS, S(0)}, {kP, sP}} : Files{{"Bram.d2s", sA}, {kS, S(0)}});
            Put(kS, sX);
        };
        for (Do eDo : {Do::KillBefore, Do::KillHalf, Do::KillAfter, Do::Fail}) {
            const Sample tSample(4);
            int nAt = tSample.nFirst;
            for (;; nAt += tSample.nBy) {
                Start();
                bool bHit;
                Written t;
                if (eDo == Do::Fail) {
                    g_nAt = nAt;
                    g_nCalls = 0;
                    g_nError = ENOSPC;
                    g_eDo = Do::Fail;
                    t = Save(2);
                    g_eDo = Do::Nothing;
                    bHit = g_nCalls > nAt;
                } else {
                    bHit = KilledAt(eDo, nAt, [] { Save(2); });
                }
                const auto IsGood = [&] {
                    const std::string sNowA = Get("Bram.d2s"), sNowS = Get(kS);
                    return ((sNowA == sA && sNowS == sX) || (sNowA == A(2) && sNowS == S(2))) && Anywhere(sX) && (!bP || (Anywhere(sA) && Anywhere(sP)));
                };
                const Files tAfter = All();
                const Recovered tAnswer = DoRecover();
                CHECK_AT(tAnswer.MayLoad() && IsGood(), nAt);
                CHECK_AT(eDo != Do::Fail || !t.bSafe || Get(kS) == S(2), nAt);
                if (eDo == Do::Fail) {
                    SetAll(tAfter);
                    g_aBase[0] = t.tBase;  // the same run goes on
                    CHECK_AT(Save(2).bFinished && IsGood() && Get(kS) == S(2), nAt);
                    CHECK_AT(Asides("SharedStash-Changed-Softcore-").size() == 1, nAt);
                }
                if (!bHit) {
                    break;
                }
            }
            CHECK(nAt > 15);
        }
    }
    g_sRow.clear();
}

// ---- a Save folder that is away ----

void TestFolderAway() {
    SetAll({{"Bram.d2s", A(0)}, {kS, S(0)}, {"Cora.d2s", A(0, "Cora")}});
    const Files tBefore = All();
    const Bytes aStash = B(S(1));
    const std::string sAway = g_sSave + "-away";
    const Lock tLock(g_sSave, "");
    CHECK(syscall(SYS_renameat2, AT_FDCWD, g_sSave.c_str(), AT_FDCWD, sAway.c_str(), 0) == 0);
    Fingerprint tBase;
    Stash tStash;
    tStash.nGold = 5;
    CHECK(Read(tLock, Kind::Softcore, &tStash, &tBase) == State::NotNow && tBase.eIs == Fingerprint::Is::Unreadable && tStash.nGold == 5);
    const Pair t = Fingerprints(tLock, Kind::Softcore, "Bram");
    CHECK(t.tCharacter.eIs == Fingerprint::Is::Unreadable && t.tStash.eIs == Fingerprint::Is::Unreadable);
    const Recovered tAnswer = Recover(tLock, Kind::Softcore);
    CHECK(tAnswer.eAnswer == Recovery::NoSpace && tAnswer.nError == ENOENT && !tAnswer.MayLoad());
    for (const Bytes* p : {&aStash, (const Bytes*)nullptr}) {
        const Written tWritten = SavePair(tLock, Kind::Softcore, "Bram", B(A(1)), p);
        CHECK(!tWritten.bSafe && tWritten.eWhy == Why::WriteFailed && tWritten.nError == ENOENT);
    }
    Seen::NoteWrite(tLock, "Bram", B(A(1)));
    CHECK(!Lock(g_sSave, "").IsHeld() && access(g_sSave.c_str(), F_OK) != 0);
    if (access(g_sSave.c_str(), F_OK) == 0) {
        (void)system(("rm -rf '" + g_sSave + "'").c_str());
    }
    CHECK(syscall(SYS_renameat2, AT_FDCWD, sAway.c_str(), AT_FDCWD, g_sSave.c_str(), 0) == 0);
    CHECK(All() == tBefore && Read(tLock, Kind::Softcore, nullptr) == State::Whole && Save(1).bFinished && Get(kS) == S(1));
}

// ---- what is synced before what ----

// The log of one call: each new file is synced before it gets its name and its folder after; and before P goes, whatever else was
// done, A (when it is there), S and the folder.
void CheckLog(const char* szCase, bool bCharacter) {
    g_sRow = szCase;
    int nDeletes = 0;
    for (size_t i = 0; i < g_aLog.size(); i++) {
        const std::string& s = g_aLog[i];
        const auto At = [&](size_t n) { return n < g_aLog.size() ? g_aLog[n] : std::string(); };
        if (s.compare(0, 7, "rename ") == 0) {
            const std::string sOld = s.substr(7, s.find('>') - 7);
            CHECK_AT(sOld == kP || At(i - 1) == "sync " + sOld, i);
            CHECK_AT(At(i + 1) == "sync .", i);
        }
        if (s == std::string("delete ") + kP) {
            nDeletes++;
            CHECK_AT(At(i - 1) == "sync ." && At(i - 2) == std::string("sync ") + kS, i);
            CHECK_AT(!bCharacter || At(i - 3) == "sync Bram.d2s", i);
            CHECK_AT(At(i + 1) == "sync .", i);
        }
    }
    CHECK(nDeletes == 1);
    if (g_nFailures && nDeletes != 1) {
        for (const std::string& s : g_aLog) {
            fprintf(stderr, "    %s\n", s.c_str());
        }
    }
    g_sRow.clear();
}

void TestSyncs() {
    const std::string sP = PendingOf(1);
    struct {
        const char* szName;
        std::string sA, sS;
    } const aRows[] = {
        {"old / old", A(0), S(0)}, {"new / old", A(1), S(0)}, {"old / new", A(0), S(1)}, {"new / new", A(1), S(1)},
        {"other / new", A(2), S(1)}, {"missing / new", "", S(1)},
    };
    for (const auto& t : aRows) {
        Files tFiles = {{"Bram.d2s", t.sA}, {kS, t.sS}, {kP, sP}};
        if (t.sA.empty()) {
            tFiles.erase("Bram.d2s");
        }
        SetAll(tFiles);
        g_aLog.clear();
        g_bLog = true;
        const Recovered tAnswer = DoRecover();
        g_bLog = false;
        CHECK(tAnswer.eAnswer == Recovery::Finished);
        CheckLog(t.szName, !t.sA.empty());

        // An error of the disk keeps P, and no save replaces it. A folder that can't be synced at all is no error, a file is.
        for (const char* szFile : {"/Save", kS, "Bram.d2s"}) {
            if (t.sA.empty() && szFile[0] == 'B') {
                continue;
            }
            g_sRow = std::string(t.szName) + ", no sync of " + szFile;
            SetAll(tFiles);
            g_aNoSync = {szFile};
            g_nSyncError = EIO;
            const Recovered tFailed = DoRecover();
            CHECK(tFailed.eAnswer == Recovery::NoSpace && tFailed.nError == EIO && Get(kP) == sP);
            const Written tSaved = Save(2);
            CHECK(!tSaved.bSafe && tSaved.eWhy == Why::WriteFailed && Get(kP) == sP && tSaved.sKeptCharacter.empty());
            CHECK(Asides("SharedStash-Changed-").empty());
            const bool bFolder = szFile[0] == '/';
            for (int nError : {EINVAL, ENOTSUP, ENOSYS, EACCES, EPERM, EBADF}) {
                SetAll(tFiles);
                g_nSyncError = nError;
                CHECK_AT((DoRecover().eAnswer == Recovery::Finished) == bFolder && IsThere(kP) == !bFolder, nError);
            }
            for (int nError : {ENOSPC, EDQUOT, EMFILE, ENFILE, ENOMEM, EROFS}) {
                SetAll(tFiles);
                g_nSyncError = nError;
                CHECK_AT(DoRecover().nError == nError && Get(kP) == sP, nError);
            }
            g_aNoSync.clear();
        }
    }

    g_sRow = "a save";
    SetAll({{"Bram.d2s", A(0)}, {kS, S(0)}});
    g_aLog.clear();
    g_bLog = true;
    CHECK(Save(1).bFinished);
    g_bLog = false;
    CheckLog("a save", true);

    g_sRow = "a save over changed files";
    SetAll({{"Bram.d2s", "outside"}, {kS, S(0)}, {kP, sP}});
    Put(kS, X());
    g_aLog.clear();
    g_bLog = true;
    CHECK(Save(2).bFinished);
    g_bLog = false;
    CheckLog("a save over changed files", true);
    const auto Find = [](const char* sz) {
        return std::find_if(g_aLog.begin(), g_aLog.end(), [&](const std::string& s) { return s.find(sz) != std::string::npos && s[0] == 'r'; });
    };
    CHECK(Find("-Changed-Bram-") < Find("-Aside-") && Find("-Changed-Softcore-") < Find("-Aside-") && Find("-Aside-") < Find("d2pnew>SharedStash-Pending"));

    g_sRow = "the folder does not sync after the rename of P";
    for (int nError : {EIO, EINVAL, EACCES, EPERM, EROFS, EBADF}) {
        SetAll({{"Bram.d2s", A(0)}, {kS, S(0)}});
        g_aNoSync = {"/Save"};
        g_nSyncError = nError;
        const Written t = Save(1);
        g_aNoSync.clear();
        const bool bReal = nError == EIO || nError == EROFS;
        CHECK_AT(t.bSafe == !bReal && t.bFinished == t.bSafe, nError);
        CHECK_AT(!bReal || (t.eWhy == Why::WriteFailed && t.nError == nError && Get("Bram.d2s") == A(0) && Get(kS) == S(0)), nError);
        const Written tNext = Save(2);
        CHECK_AT(tNext.bFinished && tNext.sKeptStash.empty() && PairNow() == 2, nError);
    }
    // P is all there is while A or S may not be on the disk yet: no new P in its place, also not in the same call.
    for (bool bPlacedBefore : {false, true}) {
        g_sRow = bPlacedBefore ? "A was placed before and does not sync, S is refused" : "A is placed and does not sync";
        const Files tFiles = {{"Bram.d2s", A(bPlacedBefore ? 1 : 0)}, {kS, S(0)}, {kP, sP}};
        const auto Break = [&] {
            SetAll(tFiles);
            g_aNoSync = {"/Save"};
            g_nSyncError = EIO;
            g_aRefused = {bPlacedBefore ? kS : "nothing"};
        };
        Break();
        const Recovered tFailed = DoRecover();
        CHECK(tFailed.eAnswer == Recovery::NoSpace && tFailed.sName.empty() && Get("Bram.d2s") == A(1) && Get(kP) == sP);
        Break();
        const Written tSaved = Save(2);
        CHECK(!tSaved.bSafe && tSaved.eWhy != Why::OtherPending && Get("Bram.d2s") == A(1) && Get(kP) == sP);
        g_aNoSync.clear();
        g_aRefused.clear();
        CHECK(Save(2).bFinished && PairNow() == 2);
    }
    g_sRow = "a sync that was interrupted is done again";
    for (int nAt = 0;; nAt++) {
        SetAll({{"Bram.d2s", A(1)}, {kS, S(1)}, {kP, sP}});
        g_sFailed.clear();
        g_nAt = nAt;
        g_nCalls = 0;
        g_nError = EINTR;
        g_eDo = Do::Fail;
        const Recovered t = DoRecover();
        g_eDo = Do::Nothing;
        CHECK_AT(g_sFailed.compare(0, 5, "sync ") != 0 || (t.eAnswer == Recovery::Finished && !IsThere(kP)), nAt);
        if (g_nCalls <= nAt) {
            CHECK(nAt >= 4);
            break;
        }
    }
    for (int nAt = 0; nAt < 40; nAt++) {
        SetAll({{"Bram.d2s", A(0)}, {kS, S(0)}});
        g_sFailed.clear();
        g_nAt = nAt;
        g_nCalls = 0;
        g_eDo = Do::Fail;
        const Written t = Save(1);
        g_eDo = Do::Nothing;
        CHECK_AT(g_sFailed != "sync ." || t.bFinished, nAt);
    }
    g_sRow = "nor after that of a character alone";
    SetAll({{"Bram.d2s", A(0)}, {kS, S(0)}});
    g_aNoSync = {"/Save"};
    g_nSyncError = EIO;
    CHECK(!Save(1, "Bram", true).bSafe);
    g_aNoSync.clear();
    CHECK(Save(1, "Bram", true).bSafe && !Seen::Compare(Lock(g_sSave, ""), Kind::Softcore, "Bram"));
    g_sRow.clear();
}

// ---- a look or a read that fails says nothing ----

struct NoReads {
    NoReads(int nAt, int nError, bool bStays, const char* szOnly = nullptr, const char* szFile = "") {
        g_nReadAt = nAt;
        g_nReadCalls = 0;
        g_nReadError = nError;
        g_bReadStays = bStays;
        g_szReadOnly = szOnly;
        g_sReadFile = szFile;
        g_sReadFailed.clear();
        g_bReadFails = true;
    }
    ~NoReads() { g_bReadFails = false; }
};

// The character under either spelling, and S.
std::pair<std::string, std::string> PairOnDisk() { return {Get(IsThere("bram.d2s") ? "bram.d2s" : "Bram.d2s"), Get(kS)}; }

// Each open, read, listing and look of Recover fails, once or from there on.
void TestReadsOfRecover() {
    const std::string sP = PendingOf(1), sFirst = PendingOf(1, true);
    const struct {
        const char* szName;
        const char* szFile;
        std::string sA, sS, sP;
        bool bConflict;
    } aRows[] = {
        {"old / old", "Bram.d2s", A(0), S(0), sP, false},      {"new / old", "Bram.d2s", A(1), S(0), sP, false},
        {"old / new", "Bram.d2s", A(0), S(1), sP, false},      {"new / new", "Bram.d2s", A(1), S(1), sP, false},
        {"old / missing", "Bram.d2s", A(0), "", sFirst, false}, {"old / old, bram.d2s", "bram.d2s", A(0), S(0), sP, false},
        {"new / old, bram.d2s", "bram.d2s", A(1), S(0), sP, false}, {"other / old", "Bram.d2s", A(2), S(0), sP, true},
        {"old / other", "Bram.d2s", A(0), S(2), sP, true},
    };
    int nFailed = 0;
    for (const auto& t : aRows) {
        Files tStart = {{t.szFile, t.sA}, {kS, t.sS}, {kP, t.sP}};
        if (t.sS.empty()) {
            tStart.erase(kS);
        }
        for (int nError : {EIO, ESTALE, EMFILE, ENOMEM}) {
            for (bool bStays : {false, true}) {
                const Sample tSample(11);
                for (int nAt = tSample.nFirst;; nAt += tSample.nBy) {
                    SetAll(tStart);
                    Recovered tAnswer;
                    {
                        const NoReads tNo(nAt, nError, bStays);
                        tAnswer = DoRecover();
                    }
                    if (g_nReadCalls <= nAt) {
                        break;
                    }
                    nFailed++;
                    g_sRow = std::string(t.szName) + ", " + g_sReadFailed;
                    const auto tPair = PairOnDisk();
                    if (t.bConflict) {
                        CHECK_AT(tPair == std::make_pair(t.sA, t.sS) && (IsThere(kP) ? Get(kP) == sP : Asides().size() == 1), nAt);
                        DoRecover();
                        CHECK_AT(PairOnDisk() == tPair && Asides().size() == 1 && Get(Asides()[0]) == sP, nAt);
                        continue;
                    }
                    CHECK_AT(Asides().empty() && (tAnswer.eAnswer == Recovery::Finished || (tAnswer.eAnswer == Recovery::NoSpace && tAnswer.nError)), nAt);
                    CHECK_AT(tAnswer.eAnswer == Recovery::Finished ? !IsThere(kP) : Get(kP) == t.sP, nAt);
                    CHECK_AT(IsThere(kP) || tPair == std::make_pair(A(1), S(1)), nAt);
                    CHECK_AT(DoRecover().MayLoad() && PairOnDisk() == std::make_pair(A(1), S(1)) && Asides().empty() && !IsThere(kP), nAt);
                    CHECK_AT(!Seen::Compare(Lock(g_sSave, ""), Kind::Softcore, "Bram"), nAt);
                }
            }
        }
    }
    printf("%d failed reads in a recovery\n", nFailed);
    CHECK(nFailed > (g_bFull ? 2500 : 200));
    g_sRow.clear();
}

// The same in a save, with and without stash bytes.
void TestReadsOfSave() {
    int nFailed = 0, nUnsafe = 0, nWaiting = 0;
    for (const Start& tStart : kStarts) {
        const Files tBegin = Begin(tStart);
        const int nOld = tStart.szStuck ? 1 : 0;
        for (int nError : {EIO, EMFILE}) {
            for (int nMode = 0; nMode < 4; nMode++) {
                const bool bStays = nMode & 1, bNull = nMode & 2;
                const Sample tSample(11);
                for (int nAt = tSample.nFirst;; nAt += tSample.nBy) {
                    SetAll(tBegin);
                    g_aBase[0] = tStart.szStuck ? FingerprintOf(S(1).data(), S(1).size()) : g_aBase[0];
                    Seen::MakeNew(Lock(g_sSave, ""), {"Bram"});
                    Written t;
                    {
                        const NoReads tNo(nAt, nError, bStays);
                        t = Save(nOld + 1, "Bram", bNull);
                    }
                    if (g_nReadCalls <= nAt) {
                        CHECK(t.bSafe && t.bFinished);
                        break;
                    }
                    nFailed++;
                    nUnsafe += !t.bSafe;
                    nWaiting += t.bSafe && !t.bFinished;
                    g_sRow = std::string(tStart.szName) + ", " + g_sReadFailed + (bNull ? ", null" : "") + (bStays ? ", stays" : "");
                    CHECK_AT(Asides().empty() && Asides("SharedStash-Changed-").empty() && t.sAsideFile.empty(), nAt);
                    // A P with this save in it that is in place and synced makes the save count.
                    const bool bInP = Get(kP).find(A(nOld + 1)) != std::string::npos;
                    CHECK_AT(t.bSafe || !bInP || g_sReadFailed == "open ." || bStays, nAt);
                    CHECK_AT(DoRecover().MayLoad() && Asides().empty() && !IsThere(kP), nAt);
                    const auto tPair = PairOnDisk();
                    const std::string sOldS = nOld ? S(1) : tStart.bNoStash ? "" : S(0);
                    const bool bNew = tPair == std::make_pair(A(nOld + 1), bNull ? sOldS : S(nOld + 1)), bOld = tPair == std::make_pair(A(nOld), sOldS);
                    CHECK_AT(t.bSafe ? bNew : bOld || bNew, nAt);
                    CHECK_AT(!Seen::Compare(Lock(g_sSave, ""), Kind::Softcore, "Bram"), nAt);
                }
            }
        }
    }
    printf("%d failed reads in a save, %d of them not safe, %d waiting\n", nFailed, nUnsafe, nWaiting);
    CHECK(nFailed > (g_bFull ? 3500 : 250) && nUnsafe > 0 && nWaiting > 0);
    g_sRow.clear();
}

void TestUnreadable() {
    const std::string sP = PendingOf(1);
    struct stat tStat;
    const auto IsLink = [&](const char* sz) { return fstatat(AT_FDCWD, PathOf(sz).c_str(), &tStat, AT_SYMLINK_NOFOLLOW) == 0 && S_ISLNK(tStat.st_mode); };

    g_sRow = "A refused for good, S new";
    SetAll({{kS, S(1)}, {kP, sP}});
    CHECK(symlink("Bram.d2s", PathOf("Bram.d2s").c_str()) == 0);
    Recovered t = DoRecover();
    CHECK(t.eAnswer == Recovery::SetAside && Get(t.sFile) == sP && Get(kS) == S(1) && IsLink("Bram.d2s"));

    // Without a P nothing can be mixed: the save of the character alone goes on, as it always did, and heals the file.
    struct Broken {
        const char* szName;
        const char* szCall;  // that fails for the .d2s, with nError
        int nError;
    };
    for (const Broken& tCase : {Broken{"EIO at open", "open", EIO}, Broken{"EIO at read", "read", EIO}, Broken{"EACCES", "open", EACCES},
                                Broken{"more than 8 MB", nullptr, 0}, Broken{"a link to itself", nullptr, ELOOP}, Broken{"mode 0200", nullptr, EACCES}}) {
        g_sRow = std::string("the character alone: ") + tCase.szName;
        const auto Break = [&] {
            if (tCase.szCall) {
                return;
            }
            if (tCase.nError == ELOOP) {
                Remove("Bram.d2s");
                CHECK(symlink("Bram.d2s", PathOf("Bram.d2s").c_str()) == 0);
            } else if (tCase.nError == EACCES) {
                chmod(PathOf("Bram.d2s").c_str(), 0200);
            } else {
                Put("Bram.d2s", std::string((8 << 20) + 1, 'x'));
            }
        };
        const auto SaveBroken = [&](bool bListFull) {
            const NoReads tNo(tCase.szCall ? 0 : INT_MAX, tCase.nError, true, tCase.szCall, "Bram.d2s");
            if (bListFull) {
                g_aRefused = {kSeen};
            }
            const Written tSaved = Save(1, "Bram", true);
            g_aRefused.clear();
            return tSaved;
        };
        for (bool bListFull : {false, true}) {
            Remove("Bram.d2s");  // it may be a link
            SetAll({{"Bram.d2s", A(0)}, {"Cora.d2s", A(0, "Cora")}, {kS, S(0)}});
            Seen::MakeNew(Lock(g_sSave, ""), {"Bram", "Cora"});
            Break();
            const Written tSaved = SaveBroken(bListFull);
            chmod(PathOf("Bram.d2s").c_str(), 0644);
            CHECK(tSaved.bSafe && tSaved.bFinished && Get("Bram.d2s") == A(1) && Get(kS) == S(0) && !IsLink("Bram.d2s"));
            CHECK(!Seen::Compare(Lock(g_sSave, ""), Kind::Softcore, "Bram"));
            Put("Cora.d2s", "changed");
            CHECK(Seen::Compare(Lock(g_sSave, ""), Kind::Softcore, "Cora") == !bListFull);
        }
        // With a P waiting a read that fails still stops it.
        if (tCase.nError == EIO) {
            SetAll({{"Bram.d2s", A(0)}, {kS, S(0)}, {kP, sP}});
            const Written tSaved = SaveBroken(false);
            CHECK(!tSaved.bSafe && tSaved.nError == EIO && Get(kP) == sP && Get("Bram.d2s") == A(0) && Asides().empty());
        }
    }
    g_sRow = "another writer over a file nobody can read";
    SetAll({{"Bram.d2s", A(0)}, {kS, S(0)}});
    Seen::MakeNew(Lock(g_sSave, ""), {"Bram"});
    {
        const NoReads tNo(0, EIO, true, "read", "Bram.d2s");
        Seen::NoteWrite(Lock(g_sSave, ""), "Bram", B("converted"));
    }
    Put("Bram.d2s", "converted");
    CHECK(!Seen::Compare(Lock(g_sSave, ""), Kind::Softcore, "Bram"));

    g_sRow = "Read, Fingerprints and Compare";
    SetAll({{"bram.d2s", A(0)}, {kS, S(0)}});
    const Lock tLock(g_sSave, "");
    for (const char* szCall : {"opendir", "readdir", "open", "fstat", "read"}) {
        for (int nError : {EIO, EMFILE}) {
            const NoReads tNo(0, nError, true, szCall);
            Fingerprint tBase;
            const bool bFile = nError == EIO && strncmp(szCall, "opendir", 7) != 0;
            const State eState = Read(tLock, Kind::Softcore, nullptr, &tBase);
            CHECK(strcmp(szCall, "readdir") == 0 ? eState == State::Whole : eState == (bFile ? State::Damaged : State::NotNow) && tBase.eIs == Fingerprint::Is::Unreadable);
            CHECK(Fingerprints(tLock, Kind::Softcore, "Bram").tCharacter.eIs == Fingerprint::Is::Unreadable);
        }
    }
    Seen::MakeNew(tLock, {"Bram"});
    Put("bram.d2s", "changed");
    for (int nAt = 0;; nAt++) {
        bool bTold;
        {
            const NoReads tNo(nAt, EIO, false);
            bTold = Seen::Compare(tLock, Kind::Softcore, "Bram");
        }
        if (g_nReadCalls <= nAt) {
            CHECK(bTold && nAt > 10);
            break;
        }
        // Told now or at the next load, not lost; and not twice when it could be noted.
        const bool bLater = Seen::Compare(tLock, Kind::Softcore, "Bram");
        CHECK_AT(bTold || bLater, nAt);
        Seen::MakeNew(tLock, {"Bram"});
        Put("bram.d2s", "changed" + std::to_string(nAt));
    }

    g_sRow = "a Save folder of another spelling is not missed by a new Lock";
    const std::string sSave = g_sSave;
    g_sSave = g_sTmp + "/other";
    CHECK(mkdir(g_sSave.c_str(), 0755) == 0 && mkdir((g_sSave + "/save").c_str(), 0755) == 0);
    for (const char* szCall : {"opendir", "readdir", "lstat"}) {
        for (int nAt = 0;; nAt++) {
            {
                const NoReads tNo(nAt, EMFILE, false, szCall);
                const Lock tOther(g_sSave + "/Save", "");
                CHECK_AT(tOther.IsHeld() ? tOther.Dir() == g_sSave + "/save" : tOther.Error() != 0, nAt);
            }
            CHECK_AT(access((g_sSave + "/Save").c_str(), F_OK) != 0, nAt);
            if (g_nReadCalls <= nAt) {
                break;
            }
        }
    }
    CHECK(Lock(g_sSave + "/Save", "").IsHeld() && Lock(g_sSave + "/New/Save", "").IsHeld() && access((g_sSave + "/New/Save").c_str(), F_OK) == 0);
    g_sSave = sSave;

    g_sRow = "an aside file nobody could look for is not replaced";
    int nNotLooked = 0;
    for (const char* szCall : {"opendir", "readdir"}) {
        for (int nAt = 0;; nAt++) {
            SetAll({});
            for (const char* sz : {"bad 1", "bad 2"}) {
                Put(kP, sz);
                CHECK(DoRecover().eAnswer == Recovery::SetAside);
            }
            Put(kP, "bad 3");
            const Files tBefore = All();
            Recovery eAnswer;
            {
                const NoReads tNo(nAt, EIO, true, szCall);
                eAnswer = DoRecover().eAnswer;
            }
            if (g_nReadCalls <= nAt) {
                CHECK(eAnswer == Recovery::SetAside);
                break;
            }
            const Files tNow = All();
            if (eAnswer == Recovery::NoSpace) {
                nNotLooked++;
                CHECK_AT(tNow == tBefore, nAt);
            } else {
                CHECK_AT(eAnswer == Recovery::SetAside && tNow.size() == tBefore.size(), nAt);
            }
            CHECK_AT(DoRecover().eAnswer == (eAnswer == Recovery::NoSpace ? Recovery::SetAside : Recovery::Nothing), nAt);
            for (const auto& t : tBefore) {
                CHECK_AT(t.first == kP || Get(t.first) == t.second, nAt);
            }
        }
    }
    CHECK(nNotLooked >= 2);
    g_sRow.clear();
}

void TestSpelling() {
    g_sRow = "another spelling, no .d2s yet";
    SetAll({{kS, S(0)}});
    g_aRefused = {".d2s"};
    CHECK(Save(1, "Bram").bSafe);
    const Written t = Save(2, "bram");
    CHECK(t.bSafe && t.eWhy == Why::None && t.sKeptStash.empty());
    g_aRefused.clear();
    CHECK(DoRecover().eAnswer == Recovery::Finished && Get("bram.d2s") == A(2, "bram") && Get(kS) == S(2) && Asides().empty());

    g_sRow = "two characters that differ in case only";
    SetAll({{"Bram.d2s", A(0)}, {"bram.d2s", A(0, "bram")}, {kS, S(0)}});
    g_aRefused = {"Bram.d2s"};
    CHECK(Save(1).bSafe);
    const std::string sP = Get(kP);
    const Written tOther = Save(2, "bram");
    CHECK(!tOther.bSafe && tOther.eWhy == Why::OtherPending && Get(kP) == sP);
    g_aRefused.clear();
    CHECK(DoRecover().eAnswer == Recovery::Finished && Get("Bram.d2s") == A(1) && Get("bram.d2s") == A(0, "bram"));
    g_sRow.clear();
}

// ---- the format ----

void TestFormat() {
    Stash tBack;
    const Bytes a = B(S(1));
    CHECK(Parse(a, "", Kind::Softcore, &tBack) == State::Whole);
    CHECK(tBack.nTables == 0x12345678 && tBack.nGold == 1001 && tBack.aPages[1].size() == 1 && tBack.aPages[0].empty());
    CHECK(tBack.aPages[4].size() == 1 && tBack.aPages[4][0].tCode == C("\xB5" "01 ") && tBack.aPages[4][0].aBytes.size() == 21);
    CHECK(tBack.aStacks.size() == 2 && tBack.aStacks[1].nCount == 99);
    Bytes aAgain;
    CHECK(Build(tBack, "", Kind::Softcore, &aAgain) && aAgain == a);
    CHECK(Parse(a, "", Kind::Hardcore, nullptr) == State::Damaged && Parse(a, "median", Kind::Softcore, nullptr) == State::Damaged);
    const std::string sLong(32, 'm');
    CHECK(Build(tBack, sLong, Kind::Hardcore, &aAgain) && Parse(aAgain, sLong, Kind::Hardcore, nullptr) == State::Whole);

    // The bytes themselves, so that no machine writes them another way.
    Stash tSmall;
    tSmall.nTables = 0x04030201;
    tSmall.nGold = 0x0102;
    tSmall.aPages[0].push_back({C("r01 "), 1, 2, 3, 4, {0xAA, 0xBB}});
    tSmall.aStacks = {{C("gcv "), 5}};
    CHECK(Build(tSmall, "ab", Kind::Hardcore, &aAgain));
    std::string sWant = std::string("D2PSTASH\1\0\0\0", 12) + std::string("\x5D\0\0\0", 4) + "ab" + std::string(30, '\0');
    sWant += std::string("\1\0\0\0\1\2\3\4\2\1\0\0", 12) + std::string("\1\0\2\0r01 \1\2\3\4\xAA\xBB", 14);
    sWant += std::string(8, '\0') + std::string("\1\0gcv \5", 7);
    CHECK(Str(aAgain) == WithSum(sWant + "####"));

    // What can't be a stash is not built.
    const auto Refuses = [](const std::function<void(Stash*)>& pfn) {
        Stash t = StashOf(1);
        pfn(&t);
        Bytes aBytes = {1};
        return !Build(t, "", Kind::Softcore, &aBytes) && aBytes == Bytes{1};
    };
    CHECK(Refuses([](Stash* p) { p->nGold = kMaxGold + 1; }));
    CHECK(Refuses([](Stash* p) { p->aStacks[0].nCount = 100; }));
    CHECK(Refuses([](Stash* p) { p->aStacks[0].nCount = 0; }));
    CHECK(Refuses([](Stash* p) { p->aStacks[0].tCode = p->aStacks[1].tCode; }));
    CHECK(Refuses([](Stash* p) { p->aPages[4][0].aBytes.clear(); }));
    CHECK(Refuses([](Stash* p) { p->aPages[4][0].aBytes.resize(65536); }));
    CHECK(Refuses([](Stash* p) { p->aPages[0].resize(17, {C("cap "), 1, 1, 0, 0, Bytes(65535)}); }));
    Stash tFull;
    tFull.aPages[0].resize(16, {C("cap "), 1, 1, 0, 0, Bytes(65000)});
    CHECK(Build(tFull, "", Kind::Softcore, &aAgain) && aAgain.size() <= kMaxStashBytes && Parse(aAgain, "", Kind::Softcore, nullptr) == State::Whole);

    CHECK(IsEmpty(Stash()) && !IsEmpty(tSmall));
    CHECK(AllFit(StashOf(1).aPages[4]) && !AllFit({{C("a   "), 2, 1, 9, 0, {1}}}) && !AllFit({{C("a   "), 1, 255, 0, 255, {1}}}));
    CHECK(!AllFit({{C("a   "), 2, 2, 0, 0, {1}}, {C("a   "), 1, 1, 1, 1, {1}}}));
}

void TestDamaged() {
    const std::string sWhole = S(1);
    const size_t nHead = 60;
    const auto Is = [&](const std::string& s, State eWant, long nCase) {
        SetAll({{"Bram.d2s", A(0)}, {kS, s}});
        Bytes aBytes;
        CHECK_AT(Read(Lock(g_sSave, ""), Kind::Softcore, nullptr, nullptr, &aBytes) == eWant && Str(aBytes) == (s.size() > 8 << 20 ? "" : s), nCase);
        // Neither a save with a stash nor the recovery writes it; the character alone is saved.
        const Written t = Save(1);
        CHECK_AT(!t.bSafe && t.eWhy == (eWant == State::TooNew ? Why::StashTooNew : Why::StashDamaged), nCase);
        CHECK_AT(DoRecover().eAnswer == Recovery::Nothing && Get(kS) == s && Get("Bram.d2s") == A(0) && !IsThere(kP), nCase);
        CHECK_AT(Save(1, "Bram", true).bFinished && Get(kS) == s && Get("Bram.d2s") == A(1), nCase);
    };
    for (size_t n = 0; n < sWhole.size(); n += g_bFull || n < nHead ? 1 : 11) {
        Is(sWhole.substr(0, n), State::Damaged, (long)n);
    }
    for (size_t n = 0; n < sWhole.size(); n += g_bFull || n < nHead ? 1 : 11) {
        for (int nFlip : {0x01, 0x80}) {
            std::string s = sWhole;
            s[n] = (char)(s[n] ^ nFlip);
            if (n < nHead || nFlip == 1) {
                Is(s, State::Damaged, (long)n);
            }
        }
    }
    Is(sWhole + "x", State::Damaged, -2);
    Is(Newer(sWhole), State::TooNew, -3);
    Is(Newer(sWhole).substr(0, 100), State::Damaged, -4);
    std::string sZero = sWhole;
    sZero[8] = 0;
    Is(WithSum(sZero), State::Damaged, -5);
    Is(S(1, Kind::Hardcore), State::Damaged, -6);
    Is(std::string(9 << 20, 'x'), State::Damaged, -7);

    SetAll({{"Bram.d2s", A(0)}});
    Stash t = StashOf(1);
    CHECK(Read(Lock(g_sSave, ""), Kind::Softcore, &t) == State::Missing && IsEmpty(t));
    // A folder, a link to nowhere, a file nobody may read: there is something, so it is not missing.
    CHECK(mkdir(PathOf(kS).c_str(), 0755) == 0 && Read(Lock(g_sSave, ""), Kind::Softcore, nullptr) == State::Damaged && !Save(1).bSafe);
    CHECK(rmdir(PathOf(kS).c_str()) == 0);
    CHECK(symlink("nowhere", PathOf(kS).c_str()) == 0 && Read(Lock(g_sSave, ""), Kind::Softcore, nullptr) == State::Damaged && !Save(1).bSafe);
    CHECK(!IsThere("nowhere"));
    Remove(kS);
    if (geteuid() != 0) {
        Put(kS, sWhole);
        chmod(PathOf(kS).c_str(), 0);
        CHECK(Read(Lock(g_sSave, ""), Kind::Softcore, nullptr) == State::Damaged && Save(1).eWhy == Why::StashDamaged);
        chmod(PathOf(kS).c_str(), 0644);
        CHECK(Get(kS) == sWhole);
    }
}

// Unknown codes, another table fingerprint and an item too large for its page go through a save as they are.
void TestKept() {
    Stash t = StashOf(1);
    t.nTables = 0xDEADBEEF;
    t.aPages[2].push_back({C("\xFF?!x"), 200, 3, 250, 9, Bytes(100, 0xEE)});
    t.aStacks.push_back({C("zzzz"), 42});
    Bytes a;
    CHECK(Build(t, "", Kind::Softcore, &a) && !AllFit(t.aPages[2]));
    SetAll({{"Bram.d2s", A(0)}, {kS, S(0)}});
    CHECK(SavePair(Lock(g_sSave, ""), Kind::Softcore, "Bram", B(A(1)), &a).bFinished && Get(kS) == Str(a));
    Stash tBack;
    CHECK(Read(Lock(g_sSave, ""), Kind::Softcore, &tBack) == State::Whole);
    tBack.nGold++;
    CHECK(Build(tBack, "", Kind::Softcore, &a) && SavePair(Lock(g_sSave, ""), Kind::Softcore, "Bram", B(A(2)), &a).bFinished);
    CHECK(Read(Lock(g_sSave, ""), Kind::Softcore, &tBack) == State::Whole && tBack.nTables == 0xDEADBEEF);
    CHECK(tBack.aPages[2][0].aBytes == Bytes(100, 0xEE) && tBack.aPages[2][0].nWidth == 200 && tBack.aPages[2][0].nX == 250);
    CHECK(tBack.aStacks.back().tCode == C("zzzz") && tBack.aStacks.back().nCount == 42);
}

// ---- 5.4 ----

bool Warns(const std::string& sName = "Bram") { return Seen::Compare(Lock(g_sSave, ""), Kind::Softcore, sName); }

void TestSeen() {
    const Files tOld = {{"Bram.d2s", A(0)}, {kS, S(0)}};
    g_sRow = "no entry: from before this version, or imported under a new name";
    SetAll(tOld);
    CHECK(!Warns() && IsThere(kSeen) && !Warns());
    g_sRow = "one character replaced by an import";
    Put("Bram.d2s", "imported");
    CHECK(Warns() && !Warns());

    g_sRow = "an empty or missing shared stash has nothing to tell";
    Remove(kS);
    Put("Bram.d2s", "again");
    CHECK(!Warns());

    g_sRow = "a deleted name, and a new character";
    SetAll(tOld);
    CHECK(Save(1).bFinished);
    Seen::Forget(Lock(g_sSave, ""), "bram");
    Put("Bram.d2s", "a new one");
    CHECK(!Warns());
    Put("Bram.d2s", "changed");
    CHECK(Warns());

    g_sRow = "classic changed to expansion";
    SetAll(tOld);
    CHECK(!Warns());
    Seen::NoteWrite(Lock(g_sSave, ""), "Bram", B("converted"));
    CHECK(!Warns());
    Put("Bram.d2s", "converted");
    CHECK(!Warns());

    g_sRow = "characters and shared stash restored together";
    CHECK(Save(1).bFinished);
    SetAll({{"Bram.d2s", "restored"}, {"Cora.d2s", "too"}, {kS, S(2)}, {kSeen, Get(kSeen)}});
    Seen::MakeNew(Lock(g_sSave, ""), {"Bram", "Cora"});
    CHECK(!Warns() && !Warns("Cora"));

    g_sRow = "three failed saves in a row";
    SetAll(tOld);
    CHECK(Save(0).bFinished);
    for (const char* szFull : {kP, "Bram.d2s"}) {
        g_aRefused = {szFull};
        for (int n : {1, 2, 1}) {
            const bool bNull = szFull != kP;
            CHECK(!Save(n, "Bram", bNull).bSafe);
        }
        g_aRefused.clear();
        CHECK(Get("Bram.d2s") == A(0) && !Warns());
    }
    // The same with the list itself on the full disk, and a save that worked although the list did not.
    g_aRefused = {kSeen, "Bram.d2s"};
    CHECK(!Save(1, "Bram", true).bSafe && !Warns());
    g_aRefused = {kSeen};
    CHECK(Save(1, "Bram", true).bSafe);
    CHECK(!Warns());
    g_aRefused.clear();
    CHECK(!Warns());

    g_sRow = "the list can't be written, and the program ends after the character was";
    for (Do eDo : {Do::KillBefore, Do::KillAfter}) {
        int nAt = 0;
        for (;; nAt++) {
            SetAll(tOld);
            Seen::MakeNew(Lock(g_sSave, ""), {"Bram"});
            g_aRefused = {kSeen};
            const bool bKilled = KilledAt(eDo, nAt, [] { Save(1, "Bram", true); });
            g_aRefused.clear();
            DoRecover();
            CHECK_AT(!Warns(), nAt);
            if (!bKilled) {
                break;
            }
        }
        CHECK(nAt > 5);
    }

    g_sRow = "one failed note does not lose the others";
    Files tTwo = tOld;
    tTwo["Cora.d2s"] = A(0, "Cora");
    SetAll(tTwo);
    Seen::MakeNew(Lock(g_sSave, ""), {"Bram", "Cora"});
    g_nAt = g_nCalls = 0;
    g_nError = ENOSPC;
    g_eDo = Do::Fail;
    CHECK(Save(1, "Bram", true).bSafe);
    g_eDo = Do::Nothing;
    Put("Cora.d2s", "changed");
    CHECK(!Warns() && Warns("Cora"));

    g_sRow = "the entry says that there was no file";
    SetAll({{kS, S(0)}});
    g_aRefused = {"Bram.d2s"};
    CHECK(!Save(1, "Bram", true).bSafe);
    g_aRefused.clear();
    Put("Bram.d2s", "imported");
    CHECK(!Warns());
    SetAll({{kS, S(0)}});
    Seen::MakeNew(Lock(g_sSave, ""), {"Bram"});
    Put("Bram.d2s", "imported");
    CHECK(!Warns());
    // But a first save that worked is known.
    SetAll({{kS, S(0)}});
    CHECK(Save(1, "Bram", true).bSafe);
    Put("Bram.d2s", "changed");
    CHECK(Warns());

    g_sRow = "the list can't be read for a moment";
    if (geteuid() != 0) {
        const std::function<void()> aCalls[] = {[] { Save(1, "Bram", true); }, [] { Warns(); },
                                                [] { Seen::Forget(Lock(g_sSave, ""), "Bram"); },
                                                [] { Seen::NoteWrite(Lock(g_sSave, ""), "Bram", B("x")); }};
        for (size_t i = 0; i < sizeof(aCalls) / sizeof(aCalls[0]); i++) {
            SetAll(tTwo);
            Seen::MakeNew(Lock(g_sSave, ""), {"Bram", "Cora"});
            const std::string sList = Get(kSeen);
            chmod(PathOf(kSeen).c_str(), 0);
            aCalls[i]();
            chmod(PathOf(kSeen).c_str(), 0644);
            CHECK_AT(Get(kSeen) == sList, i);
            Put("Cora.d2s", "changed");
            CHECK_AT(Warns("Cora"), i);
        }
    }

    g_sRow = "the list is lost or damaged";
    SetAll(tOld);
    CHECK(Save(1).bFinished);
    std::string s = Get(kSeen);
    s[30] ^= 1;
    Put(kSeen, s);
    Put("Bram.d2s", "changed");
    CHECK(!Warns());
    g_sRow.clear();
}

// ---- names, kinds, lock, switch, threads ----

// Two characters whose names differ only in case, as Linux can have them.
void TestTwins() {
    g_sRow = "twins";
    const auto Warns = [](const char* sz) { return Seen::Compare(Lock(g_sSave, ""), Kind::Softcore, sz); };
    SetAll({{"Aldric.d2s", A(0, "Aldric")}, {"aldric.d2s", A(0, "aldric")}, {kS, S(0)}});
    for (int i = 0; i < 3; i++) {
        CHECK(!Warns("Aldric") && !Warns("aldric"));
    }
    for (int n : {1, 2}) {
        CHECK(Save(n, "Aldric").bFinished && Save(n, "aldric", true).bFinished);
        CHECK(!Warns("Aldric") && !Warns("aldric"));
    }
    Put("aldric.d2s", "changed");
    CHECK(!Warns("Aldric") && Warns("aldric") && !Warns("aldric") && !Warns("Aldric"));
    Seen::Forget(Lock(g_sSave, ""), "aldric");
    Put("Aldric.d2s", "changed");
    CHECK(Warns("Aldric"));
    // One of them restored.
    Put("aldric.d2s", "restored");
    Put("Aldric.d2s", "by hand");
    Seen::MakeNew(Lock(g_sSave, ""), {"aldric"});
    CHECK(!Warns("aldric") && Warns("Aldric"));
    // One character in another spelling is still that one.
    SetAll({{"Aldric.d2s", A(0, "Aldric")}, {kS, S(0)}});
    CHECK(!Warns("ALDRIC") && !Warns("Aldric"));
    Put("Aldric.d2s", "changed");
    CHECK(Warns("aldric") && !Warns("Aldric"));
    g_sRow.clear();
}

// The save before the last one, put back by hand.
void TestPutBack() {
    const auto Warns = [] { return Seen::Compare(Lock(g_sSave, ""), Kind::Softcore, "Bram"); };
    for (bool bNull : {false, true}) {
        g_sRow = std::string("the save before the last is put back") + (bNull ? ", the character alone" : "");
        SetAll({{"Bram.d2s", A(0)}, {kS, S(0)}});
        CHECK(!Warns());
        CHECK(Save(1, "Bram", bNull).bFinished && Save(2, "Bram", bNull).bFinished);
        Put("Bram.d2s", A(1));
        CHECK(Warns() && !Warns());
    }
    g_sRow = "written by another part of the app, loaded, then put back";
    SetAll({{"Bram.d2s", A(0)}, {kS, S(0)}});
    CHECK(!Warns());
    Seen::NoteWrite(Lock(g_sSave, ""), "Bram", B(A(1)));
    Put("Bram.d2s", A(1));
    CHECK(!Warns());
    Put("Bram.d2s", A(0));
    CHECK(Warns());

    g_sRow = "a save that may not last is no reason to warn";
    SetAll({{"Bram.d2s", A(0)}, {kS, S(0)}});
    CHECK(!Warns());
    g_aNoSync = {"/Save"};
    g_nSyncError = EIO;
    CHECK(!Save(1, "Bram", true).bSafe && Get("Bram.d2s") == A(1));
    g_aNoSync.clear();
    Put("Bram.d2s", A(0));  // after a power loss
    CHECK(!Warns());

    // Whatever ends or fails in between: never a false one.
    for (Do eDo : {Do::KillBefore, Do::KillAfter}) {
        for (int nAt = 0;; nAt++) {
            SetAll({{"Bram.d2s", A(0)}, {kS, S(0)}});
            CHECK(!Warns());
            const bool bKilled = KilledAt(eDo, nAt, [] { Save(1, "Bram", true); });
            CHECK_AT(!Warns(), nAt);
            if (!bKilled) {
                break;
            }
        }
    }
    g_sRow.clear();
}

// After a restore no old entry may stay, or it is a false alarm.
void TestMakeNew() {
    const auto Warns = [](const char* sz) { return Seen::Compare(Lock(g_sSave, ""), Kind::Softcore, sz); };
    for (int nError : {EIO, EMFILE}) {
        for (bool bStays : {false, true}) {
            for (int nAt = 0;; nAt++) {
                g_sRow = "made new, look " + std::to_string(nAt) + (bStays ? " and all after it" : "") + " fails";
                SetAll({{"Bram.d2s", A(0)}, {"Cora.d2s", A(0, "Cora")}, {kS, S(0)}});
                CHECK(Seen::MakeNew(Lock(g_sSave, ""), {"Bram", "Cora"}));
                Put("Bram.d2s", "restored");
                bool bOk;
                const Lock tLock(g_sSave, "");
                {
                    const NoReads tNo(nAt, nError, bStays);
                    bOk = Seen::MakeNew(tLock, {"Bram"});
                }
                CHECK_AT(!bOk || !Warns("Bram"), nAt);
                if (g_nReadCalls <= nAt) {
                    CHECK(bOk);
                    Put("Cora.d2s", "changed");
                    CHECK(Warns("Cora"));
                    break;
                }
            }
        }
    }
    g_sRow = "made new, neither read nor deleted";
    SetAll({{"Bram.d2s", A(0)}, {kS, S(0)}});
    CHECK(Seen::MakeNew(Lock(g_sSave, ""), {"Bram"}));
    g_aKept = {kSeen};
    {
        const NoReads tNo(0, EIO, true, "read", kSeen);
        CHECK(!Seen::MakeNew(Lock(g_sSave, ""), {"Bram"}));
    }
    g_aKept.clear();
    CHECK(!Seen::MakeNew(Lock("", ""), {"Bram"}));
    g_sRow.clear();
}

// A file that fails at every look, for as long as the player tries: the kind must not be locked for good.
void TestForGood() {
    const std::string sP = PendingOf(1);
    for (const char* szFile : {kP, kS, "Bram.d2s"}) {
        for (const char* szCall : {"open", "read"}) {
            g_sRow = std::string("fails for good: ") + szCall + " " + szFile;
            const Files tFiles = {{"Bram.d2s", A(0)}, {kS, S(0)}, {kP, sP}};
            SetAll(tFiles);
            CHECK(DoRecover().eAnswer == Recovery::Finished);  // what was before does not count
            SetAll(tFiles);
            Recovered t;
            {
                const NoReads tNo(0, EIO, true, szCall, szFile);
                for (int i = 0; i < 20; i++) {
                    CHECK(DoRecover().eAnswer == Recovery::NoSpace);  // often, but within a moment
                }
                g_nLater += 60;
                CHECK(!Save(2).bSafe);  // a running game does not decide that
                g_bReadFails = false;
                CHECK(Without(All(), {kSeen}) == tFiles);
                g_bReadFails = true;
                t = DoRecover();
            }
            CHECK(t.eAnswer == Recovery::SetAside && t.MayLoad() && Get(t.sFile) == sP && !IsThere(kP));
            CHECK(t.sName == (szFile == kP ? "" : "Bram") && Get("Bram.d2s") == A(0) && Get(kS) == S(0));
            CHECK(DoRecover().eAnswer == Recovery::Nothing);
        }
    }
    g_sRow = "one good look in between";
    SetAll({{"Bram.d2s", A(0)}, {kS, S(0)}, {kP, sP}});
    for (int i = 0; i < 3; i++) {
        g_nLater += 60;
        g_aRefused = {"Bram.d2s"};
        CHECK(DoRecover().eAnswer == Recovery::NoSpace);
        g_aRefused.clear();
        const NoReads tNo(0, EIO, true, "read", kP);
        CHECK(DoRecover().eAnswer == Recovery::NoSpace);
    }
    CHECK(DoRecover().eAnswer == Recovery::Finished && PairNow() == 1);
    g_sRow = "not the file's fault";
    for (int nError : {EMFILE, ENFILE, ENOMEM, EAGAIN}) {
        SetAll({{"Bram.d2s", A(0)}, {kS, S(0)}, {kP, sP}});
        for (int i = 0; i < 6; i++) {
            const NoReads tNo(0, nError, true, "read", kP);
            CHECK(DoRecover().eAnswer == Recovery::NoSpace);
            g_nLater += 60;
        }
        CHECK(DoRecover().eAnswer == Recovery::Finished);
    }
    g_sRow.clear();
}

void TestLeftCopies() {
    g_sRow = "copies that were never finished";
    const char* const kHalf = "SharedStash-Changed-Softcore-2026-01-01-120000.d2pstash.d2pnew";
    const char* const kHalfToo = "SharedStash-Changed-Bram-2026-01-01-120000.d2pkept.d2pnew";
    const Files tStay = {{"Bram.d2s", A(0)}, {kS, S(0)}, {"SharedStash-Changed-Bram-2026-01-01-120000.d2pkept", "whole"},
                         {"SharedStash-Changed.d2pnew", "no copy of ours"}, {"notes.d2pnew", "the player's"}};
    Files t = tStay;
    t[kHalf] = t[kHalfToo] = "half";
    SetAll(t);
    CHECK(DoRecover().eAnswer == Recovery::Nothing && All() == tStay);
    g_sRow.clear();
}

// Nobody has used the bigger stash: no list appears.
void TestUnused() {
    g_sRow = "no shared stash";
    SetAll({{"Bram.d2s", A(0)}});
    CHECK(Save(1, "Bram", true).bFinished && !IsThere(kSeen));
    Seen::NoteWrite(Lock(g_sSave, ""), "Bram", B(A(2)));
    CHECK(Seen::MakeNew(Lock(g_sSave, ""), {"Bram"}) && !IsThere(kSeen));
    Seen::Forget(Lock(g_sSave, ""), "Bram");
    CHECK(!IsThere(kSeen));
    // From the first shared save on there is one, with this save in it.
    CHECK(Save(2).bFinished && IsThere(kSeen));
    Put("Bram.d2s", "changed");
    CHECK(Seen::Compare(Lock(g_sSave, ""), Kind::Softcore, "Bram"));
    // One that exists is kept up to date, also when the stash is gone.
    Remove(kS);
    CHECK(Save(1, "Bram", true).bFinished);
    Put(kS, S(0));
    CHECK(!Seen::Compare(Lock(g_sSave, ""), Kind::Softcore, "Bram"));
    for (const char* sz : {kSHard, kP, kPHard}) {
        SetAll({{"Bram.d2s", A(0)}, {sz, "x"}});
        Seen::NoteWrite(Lock(g_sSave, ""), "Bram", B(A(1)));
        CHECK(IsThere(kSeen));
    }
    g_sRow.clear();
}

void TestNamesAndKinds() {
    for (const char* szName : {"SharedStash", "Fifteen-Letters"}) {
        SetAll({{std::string(szName) + ".d2s", A(0, szName)}, {kS, S(0)}});
        g_aRefused = {kS};
        CHECK(Save(1, szName).bSafe && IsThere(kP));
        g_aRefused.clear();
        CHECK(DoRecover().eAnswer == Recovery::Finished && Get(std::string(szName) + ".d2s") == A(1, szName) && Get(kS) == S(1) && !Warns(szName));
        // Its files are <name>.*: deleting them leaves the stash.
        for (const auto& f : All()) {
            CHECK(f.first.compare(0, strlen(szName) + 1, std::string(szName) + ".") != 0 || f.first == std::string(szName) + ".d2s");
        }
    }

    SetAll({{"Bram.d2s", A(0)}, {"Hilda.d2s", A(0, "Hilda")}, {kS, S(0)}, {kSHard, S(0, Kind::Hardcore)}});
    const Bytes aHard = B(S(1, Kind::Hardcore));
    g_aRefused = {".d2s"};
    CHECK(Save(1).bSafe && SavePair(Lock(g_sSave, ""), Kind::Hardcore, "Hilda", B(A(1, "Hilda")), &aHard).bSafe);
    CHECK(IsThere(kP) && IsThere(kPHard));
    g_aRefused.clear();
    CHECK(DoRecover().sName == "Bram" && Get(kS) == S(1) && Get(kSHard) == S(0, Kind::Hardcore) && IsThere(kPHard));
    CHECK(DoRecover(Kind::Hardcore).sName == "Hilda" && Get(kSHard) == Str(aHard) && Get("Hilda.d2s") == A(1, "Hilda"));

    const Lock tLock(g_sSave, "");
    const Pair t = Fingerprints(tLock, Kind::Softcore, "Bram");
    const std::string sA = A(1);
    CHECK(Same(t.tCharacter, FingerprintOf(sA.data(), sA.size())) && !Same(t.tCharacter, t.tStash));
    const Fingerprint tNone = Fingerprints(tLock, Kind::Softcore, "Nobody").tCharacter;
    CHECK(tNone.eIs == Fingerprint::Is::Missing && Same(tNone, tNone) && !Same(tNone, FingerprintOf("", 0)));
    Fingerprint tBad;
    tBad.eIs = Fingerprint::Is::Unreadable;
    CHECK(!Same(tBad, tBad));
}

// A kept file never lands on an older one, also when only the case of the name differs.
void TestKeptNames() {
    const std::string sP = PendingOf(1), sX = X();
    Files tOlder;
    const time_t tNow = time(nullptr);
    for (int i = 0; i < 60; i++) {
        const time_t t = tNow + i;
        struct tm tLocal;
        char szDate[32];
        localtime_r(&t, &tLocal);
        strftime(szDate, sizeof(szDate), "%Y-%m-%d-%H%M%S", &tLocal);
        for (const char* sz : {"sharedstash-changed-softcore-", "SharedStash-Changed-bram-", "sharedstash-aside-"}) {
            const std::string s = std::string(sz) + szDate + (strstr(sz, "bram") ? ".d2pkept" : ".d2pstash");
            tOlder[s] = "older " + s;
        }
    }
    const auto Intact = [&](const std::string& sFile, const std::string& sBytes) {
        CHECK(!sFile.empty() && Get(sFile) == sBytes);
        for (const auto& t : tOlder) {
            CHECK_AT(Get(t.first) == t.second && strcasecmp(t.first.c_str(), sFile.c_str()) != 0, 0);
        }
    };
    g_sRow = "kept names, S";
    Files tFiles = tOlder;
    tFiles["Bram.d2s"] = A(0);
    tFiles[kS] = S(0);
    SetAll(tFiles);
    Put(kS, sX);
    Intact(Save(1).sKeptStash, sX);

    g_sRow = "kept names, A and P";
    tFiles["Bram.d2s"] = "outside";
    tFiles[kP] = sP;
    SetAll(tFiles);
    const Written t = Save(2);
    CHECK(t.bFinished);
    Intact(t.sKeptCharacter, "outside");
    Intact(t.sAsideFile, sP);
    g_sRow.clear();
}

void TestLock() {
    SetAll({{"Bram.d2s", A(0)}, {kS, S(0)}});
    int aPipe[2], aBack[2];
    CHECK(pipe(aPipe) == 0 && pipe(aBack) == 0);
    fflush(nullptr);
    const pid_t nPid = fork();
    if (nPid == 0) {
        const Lock tLock(g_sSave, "");
        syscall(SYS_write, aPipe[1], tLock.IsHeld() ? "y" : "n", 1);
        char c;
        (void)read(aBack[0], &c, 1);
        _exit(0);
    }
    char c = 0;
    CHECK(read(aPipe[0], &c, 1) == 1 && c == 'y');
    {
        const Lock tLock(g_sSave, "");
        CHECK(!tLock.IsHeld() && tLock.Error() == EWOULDBLOCK);
        CHECK(Save(1).eWhy == Why::NotLocked && !DoRecover().MayLoad() && Read(tLock, Kind::Softcore, nullptr) == State::NotNow);
    }
    kill(nPid, SIGKILL);
    waitpid(nPid, nullptr, 0);
    CHECK(PairNow() == 0);
    {
        const Lock tFirst(g_sSave, ""), tSecond(g_sSave + "/", "");
        CHECK(tFirst.IsHeld() && tSecond.IsHeld() && tSecond.Dir() == g_sSave);
    }
    CHECK(!Lock(g_sSave, "../x").IsHeld() && !Lock("", "").IsHeld());
    // A file system without locks: held, and shared as always. Any other error is one, also when it is the lock file's own.
    for (int nError : {ENOSYS, EOPNOTSUPP, ENOTSUP, EINVAL, ENOLCK}) {
        SetAll({{"Bram.d2s", A(0)}, {kS, S(0)}});
        g_nLockError = nError;
        {
            const Lock tFirst(g_sSave, "");
            CHECK_AT(tFirst.IsHeld() && tFirst.Error() == 0, nError);
            g_nLockError = EIO;  // the second one does not ask
            const Lock tSecond(g_sSave, "");
            CHECK_AT(tSecond.IsHeld(), nError);
            CHECK_AT(Save(1).bFinished && DoRecover().MayLoad() && PairNow() == 1, nError);
        }
        CHECK_AT(!Lock(g_sSave, "").IsHeld(), nError);  // the last holder let go
        g_nLockError = 0;
        g_bReadFails = true;
        g_bReadStays = false;
        g_szReadOnly = "open";
        g_sReadFile = "SharedStash.lock";
        g_nReadAt = g_nReadCalls = 0;
        g_nReadError = nError;
        {
            const Lock tNoFile(g_sSave, "");
            CHECK_AT(!tNoFile.IsHeld() && tNoFile.Error() == nError, nError);
        }
        g_bReadFails = false;
        g_szReadOnly = nullptr;
        g_sReadFile.clear();
        g_sReadFailed.clear();
        g_nReadError = EIO;
    }
    for (int nError : {EWOULDBLOCK, EINTR, EIO, EBADF, EACCES, EPERM, ENOMEM}) {
        g_nLockError = nError;
        const Lock tLock(g_sSave, "");
        CHECK_AT(!tLock.IsHeld() && tLock.Error() == nError, nError);
    }
    g_nLockError = 0;
    const Lock tNew(g_sTmp + "/fresh/Save", "median");
    CHECK(tNew.IsHeld() && Recover(tNew, Kind::Softcore).eAnswer == Recovery::Nothing);

    // Threads of one program wait for each other: no pair is ever mixed.
    std::vector<std::thread> aThreads;
    for (int n = 0; n < 4; n++) {
        aThreads.emplace_back([n] {
            for (int i = 0; i < 25; i++) {
                const Lock tLock(g_sSave, "");
                const Bytes aStash = B(S((n + i) % 3));
                WritePair(tLock, Kind::Softcore, "Bram", B(A((n + i) % 3)), &aStash, Fingerprints(tLock, Kind::Softcore, "Bram").tStash);
                DoRecover();
            }
        });
    }
    for (std::thread& t : aThreads) {
        t.join();
    }
    for (const std::string& s : Asides("SharedStash-Changed-")) {
        Remove(s);  // another thread's save came between the look and the save
    }
    CHECK(PairNow() >= 0);
}

void TestSwitch() {
    CHECK(IsOn("") && IsOn("median"));  // on until somebody switches it off, each game for itself
    CHECK(SetOn("", false) && !IsOn("") && IsOn("median") && SetOn("median", false) && SetOn("", true) && IsOn("") && !IsOn("median"));
    CHECK(SetOn("median", true) && SetOn("", false) && !IsOn("") && IsOn("median"));
    CHECK(!SetOn("no id!", true) && SetOn("median", false) && !IsOn("median"));
}

// ---- Wi-Fi ----

void TestCheckAndExcept() {
    const Bytes aOld = B(S(1));
    CHECK(Check(aOld, "", Kind::Softcore) == State::Whole && Check(aOld, "", Kind::Hardcore) == State::Damaged);
    CHECK(Check(B(Newer(S(1))), "", Kind::Softcore) == State::TooNew);
    int nAsked = 0;
    const ItemCheck pfn = [](const Item& t, void* p) { return ++*(int*)p, t.tCode != C("cap "); };
    CHECK(Check(aOld, "", Kind::Softcore, pfn, &nAsked) == State::Damaged && nAsked >= 1);
    const auto Changed = [](const std::function<void(Stash*)>& pfnChange) {
        Stash t = StashOf(1);
        pfnChange(&t);
        Bytes a;
        CHECK(Build(t, "", Kind::Softcore, &a));
        return a;
    };
    CHECK(Check(Changed([](Stash* p) { p->aPages[1][0].nX = 9; }), "", Kind::Softcore) == State::Damaged);
    // One item on another, as after a mod's update made it larger: our own file stays whole and keeps both. From elsewhere it is refused.
    const Bytes aCovered = Changed([](Stash* p) { p->aPages[1].push_back(p->aPages[1][0]); });
    Stash tCovered;
    CHECK(Parse(aCovered, "", Kind::Softcore, &tCovered) == State::Whole && tCovered.aPages[1].size() == 2);
    CHECK(Check(aCovered, "", Kind::Softcore) == State::Damaged);

    Opened tNone, tPage, tStack, tGold;
    tPage.abPages[1] = true;
    tStack.aStacks = {C("r01 "), C("new ")};
    tGold.bGold = true;
    const auto Test = [&](const Bytes& aNew, const Opened& tRight) {
        CHECK(SameExcept(aOld, aNew, "", Kind::Softcore, tRight));
        for (const Opened* p : {&tNone, &tPage, &tStack, &tGold}) {
            CHECK(p == &tRight || !SameExcept(aOld, aNew, "", Kind::Softcore, *p));
        }
    };
    CHECK(SameExcept(aOld, aOld, "", Kind::Softcore, tNone));
    Test(Changed([](Stash* p) { p->aPages[1][0].aBytes[29]++; }), tPage);
    Test(Changed([](Stash* p) { p->aPages[1].clear(); }), tPage);
    Test(Changed([](Stash* p) { p->aStacks[0].nCount++; }), tStack);
    Test(Changed([](Stash* p) { p->aStacks.erase(p->aStacks.begin()); }), tStack);
    Test(Changed([](Stash* p) { p->aStacks.push_back({C("new "), 1}); }), tStack);
    Test(Changed([](Stash* p) { p->nGold = 0; }), tGold);
    CHECK(!SameExcept(aOld, Changed([](Stash* p) { p->nTables++; }), "", Kind::Softcore, tGold));
    CHECK(SameExcept(aOld, Changed([](Stash* p) { std::swap(p->aStacks[0], p->aStacks[1]); }), "", Kind::Softcore, tNone));
    CHECK(!SameExcept(aOld, B("x"), "", Kind::Softcore, tNone));
}

// ---- random bytes ----

void TestRandom(double fSeconds) {
    struct timespec tStart, tNow;
    clock_gettime(CLOCK_MONOTONIC, &tStart);
    const std::string aSeeds[] = {S(1), PendingOf(1)};
    SetAll({{"Bram.d2s", A(0)}, {kS, S(0)}});
    CHECK(Save(1).bFinished);
    const std::string sSeen = Get(kSeen);
    unsigned nRand = 12345;
    const auto Rand = [&] { return nRand = nRand * 1103515245 + 12345, nRand >> 8; };
    long nRounds = 0, nWhole = 0;
    do {
        for (int i = 0; i < 200; i++, nRounds++) {
            std::string s = i % 3 == 2 ? sSeen : aSeeds[i % 3];
            if (Rand() % 8 == 0) {
                s.assign(Rand() % 300, '\0');
                for (char& c : s) {
                    c = (char)Rand();
                }
            }
            for (unsigned n = 1 + Rand() % 6; n && !s.empty(); n--) {
                const size_t nAt = 12 + Rand() % s.size();
                switch (Rand() % 4) {
                case 0: s.resize(std::max<size_t>(Rand() % (s.size() + 40), 1)); break;
                case 1: s.insert(std::min(nAt, s.size()), std::string(Rand() % 40, (char)Rand())); break;
                default: s[nAt % s.size()] = (char)(Rand() % 3 ? Rand() : 0xFF); break;
                }
            }
            // With the right length and checksum it gets past the frame.
            if (Rand() % 8 && s.size() > 20) {
                for (int b = 0; b < 4; b++) {
                    s[12 + b] = (char)(s.size() >> 8 * b);
                }
                s = WithSum(s);
            }
            Stash t;
            const Bytes a = B(s);
            if (Parse(a, "", Kind::Softcore, &t) == State::Whole) {
                Bytes aBack;
                nWhole++;
                CHECK_AT(Build(t, "", Kind::Softcore, &aBack) && aBack == a, nRounds);
                (void)Check(a, "", Kind::Softcore);
                (void)SameExcept(a, B(aSeeds[0]), "", Kind::Softcore, Opened());
            }
            const char* const aNames[] = {kS, kP, kSeen};
            SetAll({{"Bram.d2s", A(0)}, {aNames[i % 3], s}});
            const Recovered tAnswer = DoRecover();
            (void)Warns();
            CHECK_AT(Get("Bram.d2s") == A(0) || tAnswer.eAnswer == Recovery::Finished, nRounds);
            if (tAnswer.eAnswer == Recovery::SetAside) {
                CHECK_AT(Get(tAnswer.sFile) == s, nRounds);
            }
        }
        clock_gettime(CLOCK_MONOTONIC, &tNow);
    } while ((double)(tNow.tv_sec - tStart.tv_sec) + (double)(tNow.tv_nsec - tStart.tv_nsec) / 1e9 < fSeconds);
    printf("%ld random files, %ld of them whole\n", nRounds, nWhole);
    CHECK(nWhole > 0);
}

}  // namespace

int main(int nArgs, char** aszArgs) {
    signal(SIGXFSZ, SIG_IGN);
    char aCwd[PATH_MAX];
    g_sTmp = std::string(getcwd(aCwd, sizeof(aCwd)) ? aCwd : "/tmp") + "/stashfileXXXXXX";
    if (!mkdtemp(&g_sTmp[0])) {
        perror("mkdtemp");
        return 2;
    }
    setenv("D2_INSTALL_DIR", (g_sTmp + "/install").c_str(), 1);
    g_sSave = g_sTmp + "/Save";
    mkdir(g_sSave.c_str(), 0755);

    const char* szFull = getenv("D2_STASH_TEST_FULL");
    g_bFull = szFull && strcmp(szFull, "1") == 0;
    printf("%s\n", g_bFull ? "every step" : "a sample of the steps");

    TestWire();
    TestFormat();
    TestFirstTable();
    TestHook();
    TestHookAnswers();
    TestSecondTable();
    TestFailures();
    TestKills();
    TestKillAside();
    TestAlone();
    TestOutside();
    TestOutsideSteps();
    TestFolderAway();
    TestReadsOfRecover();
    TestReadsOfSave();
    TestUnreadable();
    TestSpelling();
    TestSyncs();
    TestDamaged();
    TestKept();
    TestSeen();
    TestTwins();
    TestPutBack();
    TestMakeNew();
    TestForGood();
    TestLeftCopies();
    TestUnused();
    TestNamesAndKinds();
    TestKeptNames();
    TestLock();
    TestSwitch();
    TestCheckAndExcept();
    TestRandom(nArgs > 1 ? atof(aszArgs[1]) : 1);

    printf("%d checks, %d failures\n", g_nChecks, g_nFailures);
    if (g_nFailures == 0) {
        SetAll({});
        (void)system(("rm -rf '" + g_sTmp + "'").c_str());
    }
    return g_nFailures ? 1 : 0;
}

#endif  // !defined(_WIN32) && D2_BACKEND_POSIX
