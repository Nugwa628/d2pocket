// A backup restored as a whole (RestoreBackup and FinishRestore in PhoneSetupSaves.cpp) and what the setup finishes first
// (OpenSaves). Each write, sync, rename, delete and new folder goes through the functions here, which count it, and can make it
// fail or end the process at it. Each open, read, listing and look too, counted apart: these can only fail.
//
//   ninja -C <modern build> d2_restore_test && <modern build>/d2_restore_test
#if !defined(_WIN32) && D2_BACKEND_POSIX

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <dlfcn.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#include <algorithm>
#include <functional>
#include <map>
#include <string>
#include <vector>

#include "Source/StormMac/Win32Posix/PhoneSetupWords.h"

namespace {

int g_nChecks = 0;
int g_nFailures = 0;
std::string g_sFor;

void Check(bool bOk, const char* szWhat, int nLine) {
    ++g_nChecks;
    if (!bOk && ++g_nFailures <= 400) {
        fprintf(stderr, "FAIL line %d: %s%s%s\n", nLine, szWhat, g_sFor.empty() ? "" : " for ", g_sFor.c_str());
    }
}
#define CHECK(x) Check((x), #x, __LINE__)

// ---- the calls ----

enum class Do { Nothing, Fail, FailOn, KillBefore, KillHalf, KillAfter };  // FailOn: this one and all after it
Do g_eDo = Do::Nothing;
int g_nAt = 0;
int g_nCalls = 0;
int g_nError = ENOSPC;
bool g_bFull = false;  // a full disk: only writing fails

[[noreturn]] void Die() {
    for (;;) {
        syscall(SYS_kill, (pid_t)syscall(SYS_getpid), SIGKILL);
    }
}

long Step(const std::function<long()>& pfnCall, const std::function<void()>& pfnHalf = nullptr) {
    const int n = g_nCalls++;
    if (g_eDo == Do::Nothing || (g_eDo == Do::FailOn ? n < g_nAt : n != g_nAt)) {
        return pfnCall();
    }
    if (g_eDo == Do::Fail || g_eDo == Do::FailOn) {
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

// ---- the calls that only look ----

std::string g_sRoot, g_sSave, g_sBackups, g_sStage;
bool g_bReadFails = false;
bool g_bReadStays = false;  // all after it fail too
int g_nReadAt = 0;
int g_nReadCalls = 0;
int g_nReadError = EIO;
const char* g_szReadOnly = nullptr;  // only calls of this name count
std::string g_sReadFile;             // and only for a path that ends so, when it is not empty

bool ReadFails(const char* szCall, const std::string& sPath) {
    if (!g_bReadFails || sPath.compare(0, g_sRoot.size(), g_sRoot) != 0 || (g_szReadOnly && strcmp(g_szReadOnly, szCall) != 0) ||
        (sPath.size() < g_sReadFile.size() || sPath.compare(sPath.size() - g_sReadFile.size(), g_sReadFile.size(), g_sReadFile) != 0)) {
        return false;
    }
    const int n = g_nReadCalls++;
    if (n != g_nReadAt && !(g_bReadStays && n > g_nReadAt)) {
        return false;
    }
    errno = g_nReadError;
    return true;
}
std::string PathOfFd(int nFd) {
    char sz[1024];
    const ssize_t n = readlink(("/proc/self/fd/" + std::to_string(nFd)).c_str(), sz, sizeof(sz));
    return std::string(sz, n > 0 ? (size_t)n : 0);
}
std::string PathAt(int nDir, const char* szPath) { return nDir == AT_FDCWD || szPath[0] == '/' ? szPath : PathOfFd(nDir) + "/" + szPath; }

// A file system that takes any spelling of a name, as a phone's shared storage: a new file gets the spelling it is made with, and
// one that is renamed over another keeps the other's.
bool g_bAnySpelling = false;
bool g_bRespells = false;  // renaming a file to another spelling of itself does that; else it does nothing, and says that it worked

std::string InItsSpelling(int nDir, const char* szPath) {
    const std::string sPath = PathAt(nDir, szPath);
    const size_t nSlash = sPath.rfind('/');
    if (!g_bAnySpelling || nSlash == std::string::npos || sPath.compare(0, g_sRoot.size() + 1, g_sRoot + "/") != 0) {
        return sPath;
    }
    static const auto s_pfnOpen = (DIR * (*)(const char*)) dlsym(RTLD_NEXT, "opendir");
    static const auto s_pfnRead = (struct dirent * (*)(DIR*)) dlsym(RTLD_NEXT, "readdir");
    const std::string sDir = sPath.substr(0, nSlash), sFile = sPath.substr(nSlash + 1);
    std::string sFound = sFile;
    const int nError = errno;
    if (DIR* const pDir = s_pfnOpen(sDir.c_str())) {
        while (const struct dirent* p = s_pfnRead(pDir)) {
            sFound = strcasecmp(p->d_name, sFile.c_str()) == 0 ? p->d_name : sFound;
        }
        closedir(pDir);
    }
    errno = nError;
    return sDir + "/" + sFound;
}
int SysOpen(int nDir, const char* szPath, int nFlags, mode_t nMode) {
    return g_bAnySpelling ? (int)syscall(SYS_openat, AT_FDCWD, InItsSpelling(nDir, szPath).c_str(), nFlags, nMode)
                          : (int)syscall(SYS_openat, nDir, szPath, nFlags, nMode);
}
long SysRename(int nOld, const char* szOld, int nNew, const char* szNew) {
    if (!g_bAnySpelling) {
        return syscall(SYS_renameat2, nOld, szOld, nNew, szNew, 0);
    }
    const std::string sOld = InItsSpelling(nOld, szOld), sNew = InItsSpelling(nNew, szNew);
    return syscall(SYS_renameat2, AT_FDCWD, sOld.c_str(), AT_FDCWD, (g_bRespells && sOld == sNew ? PathAt(nNew, szNew) : sNew).c_str(), 0);
}
long SysUnlink(int nDir, const char* szPath, int nFlags) {
    return g_bAnySpelling ? syscall(SYS_unlinkat, AT_FDCWD, InItsSpelling(nDir, szPath).c_str(), nFlags)
                          : syscall(SYS_unlinkat, nDir, szPath, nFlags);
}

}  // namespace

extern "C" int openat(int nDir, const char* szPath, int nFlags, ...) {
    va_list tArgs;
    va_start(tArgs, nFlags);
    const mode_t nMode = nFlags & O_CREAT ? va_arg(tArgs, mode_t) : 0;
    va_end(tArgs);
    return g_bReadFails && ReadFails("open", PathAt(nDir, szPath)) ? -1 : SysOpen(nDir, szPath, nFlags, nMode);
}
extern "C" int open(const char* szPath, int nFlags, ...) {
    va_list tArgs;
    va_start(tArgs, nFlags);
    const mode_t nMode = nFlags & O_CREAT ? va_arg(tArgs, mode_t) : 0;
    va_end(tArgs);
    return ReadFails("open", szPath) ? -1 : SysOpen(AT_FDCWD, szPath, nFlags, nMode);
}
extern "C" ssize_t read(int fd, void* p, size_t n) {
    return g_bReadFails && ReadFails("read", PathOfFd(fd)) ? -1 : syscall(SYS_read, fd, p, n);
}
extern "C" DIR* opendir(const char* szPath) {
    static const auto s_pfn = (DIR * (*)(const char*)) dlsym(RTLD_NEXT, "opendir");
    return ReadFails("list", szPath) ? nullptr : s_pfn(szPath);
}
extern "C" DIR* fdopendir(int fd) {
    static const auto s_pfn = (DIR * (*)(int)) dlsym(RTLD_NEXT, "fdopendir");
    return g_bReadFails && ReadFails("list", PathOfFd(fd)) ? nullptr : s_pfn(fd);
}
extern "C" struct dirent* readdir(DIR* pDir) {
    static const auto s_pfn = (struct dirent * (*)(DIR*)) dlsym(RTLD_NEXT, "readdir");
    return g_bReadFails && ReadFails("list", PathOfFd(dirfd(pDir))) ? nullptr : s_pfn(pDir);
}
extern "C" int fstatat(int nDir, const char* szPath, struct stat* p, int nFlags) noexcept {
    if (g_bReadFails && ReadFails("stat", PathAt(nDir, szPath))) {
        return -1;
    }
    return g_bAnySpelling ? (int)syscall(SYS_newfstatat, AT_FDCWD, InItsSpelling(nDir, szPath).c_str(), p, nFlags)
                          : (int)syscall(SYS_newfstatat, nDir, szPath, p, nFlags);
}
extern "C" int lstat(const char* szPath, struct stat* p) noexcept { return fstatat(AT_FDCWD, szPath, p, AT_SYMLINK_NOFOLLOW); }
extern "C" int stat(const char* szPath, struct stat* p) noexcept { return fstatat(AT_FDCWD, szPath, p, 0); }
extern "C" int fstat(int fd, struct stat* p) noexcept {
    return g_bReadFails && ReadFails("stat", PathOfFd(fd)) ? -1 : (int)syscall(SYS_fstat, fd, p);
}

long g_nLater = 0;  // seconds that the clock is ahead
extern "C" int clock_gettime(clockid_t nClock, struct timespec* p) noexcept {
    const int n = (int)syscall(SYS_clock_gettime, nClock, p);
    p->tv_sec += nClock == CLOCK_MONOTONIC ? g_nLater : 0;
    return n;
}
extern "C" ssize_t write(int fd, const void* p, size_t n) {
    if (g_bFull) {
        errno = ENOSPC;
        return -1;
    }
    return Step([=] { return syscall(SYS_write, fd, p, n); }, [=] { (void)syscall(SYS_write, fd, p, n / 2); });
}
extern "C" int fsync(int fd) {
    return (int)Step([=] { return syscall(SYS_fsync, fd); });
}
extern "C" int rename(const char* szOld, const char* szNew) noexcept {
    return (int)Step([=] { return SysRename(AT_FDCWD, szOld, AT_FDCWD, szNew); });
}
extern "C" int renameat(int nOld, const char* szOld, int nNew, const char* szNew) noexcept {
    return (int)Step([=] { return SysRename(nOld, szOld, nNew, szNew); });
}
extern "C" int unlink(const char* szPath) noexcept {
    return (int)Step([=] { return SysUnlink(AT_FDCWD, szPath, 0); });
}
extern "C" int unlinkat(int nDir, const char* szPath, int nFlags) noexcept {
    return (int)Step([=] { return SysUnlink(nDir, szPath, nFlags); });
}
extern "C" int mkdir(const char* szPath, mode_t nMode) noexcept {
    return (int)Step([=] { return syscall(SYS_mkdirat, AT_FDCWD, szPath, nMode); });
}
extern "C" int rmdir(const char* szPath) noexcept {
    return (int)Step([=] { return syscall(SYS_unlinkat, AT_FDCWD, szPath, AT_REMOVEDIR); });
}

namespace {

using namespace PhoneSetup;
using StashFile::Kind;

// ---- files ----

const char* const kSoft = "SharedStash-Softcore.d2pstash";
const char* const kHard = "SharedStash-Hardcore.d2pstash";
const char* const kPending = "SharedStash-Pending-Softcore.d2pstash";
const char* const kSeen = "SharedStash-Seen";
const char* const kLock = "SharedStash.lock";

using Files = std::map<std::string, std::string>;

std::string Get(const std::string& sPath) {
    std::string s;
    if (FILE* p = fopen(sPath.c_str(), "rb")) {
        char a[4096];
        for (size_t n; (n = fread(a, 1, sizeof(a), p)) > 0;) {
            s.append(a, n);
        }
        fclose(p);
    }
    return s;
}
void Put(const std::string& sPath, const std::string& sData) {
    const int nFd = open(sPath.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0644);
    CHECK(nFd >= 0 && syscall(SYS_write, nFd, sData.data(), sData.size()) == (long)sData.size());
    close(nFd);
}
std::vector<std::string> Names(const std::string& sDir) {
    std::vector<std::string> as;
    DIR* const pDir = opendir(sDir.c_str());
    while (const dirent* p = pDir ? readdir(pDir) : nullptr) {
        const std::string s = p->d_name;
        if (s != "." && s != "..") {
            as.push_back(s);
        }
    }
    if (pDir) {
        closedir(pDir);
    }
    return as;
}
// Without the lock and the list of known characters.
Files All(const std::string& sDir) {
    Files t;
    for (const std::string& s : Names(sDir)) {
        if (s != kLock && s != kSeen) {
            t[s] = Get(sDir + "/" + s);
        }
    }
    return t;
}
void RemoveTree(const std::string& sPath) {
    struct stat t;
    if (lstat(sPath.c_str(), &t) != 0) {
        return;
    }
    if (S_ISDIR(t.st_mode)) {
        for (const std::string& s : Names(sPath)) {
            RemoveTree(sPath + "/" + s);
        }
        rmdir(sPath.c_str());
    } else {
        unlink(sPath.c_str());
    }
}
void Fresh(const Files& t) {
    for (const std::string& s : Names(g_sRoot)) {
        RemoveTree(g_sRoot + "/" + s);
    }
    mkdir(g_sSave.c_str(), 0755);
    for (const auto& f : t) {
        Put(g_sSave + "/" + f.first, f.second);
    }
}
bool Is(const std::string& sPath) { return access(sPath.c_str(), F_OK) == 0; }

// ---- characters and stashes ----

void Set(std::string* ps, size_t nAt, uint32_t n, int nBytes) {
    for (int i = 0; i < nBytes; i++) {
        (*ps)[nAt + (size_t)i] = (char)(n >> i * 8 & 0xFF);
    }
}
// As the game writes one that has played. nMark: which of its days this is.
std::string D2s(const std::string& sName, int nMark, bool bHardcore = false) {
    std::string s(0x180, '\0');
    Set(&s, 0, 0xAA55AA55, 4);
    Set(&s, 4, 0x60, 4);
    Set(&s, 8, (uint32_t)s.size(), 4);
    s.replace(0x14, sName.size(), sName);
    Set(&s, 0x24, 0x20 | (bHardcore ? 4 : 0), 4);
    s[0x28] = 1;
    s[0x2A] = 0x1E;
    s[0x2B] = 9;
    Set(&s, 0x160, (uint32_t)nMark, 4);
    uint32_t n = 0;
    for (char c : s) {
        n = (n << 1 | n >> 31) + (uint8_t)c;
    }
    Set(&s, 0x0C, n, 4);
    return s;
}
std::string Stash(int n, Kind eKind = Kind::Softcore, const std::string& sGame = "") {
    StashFile::Stash t;
    t.nGold = 100u + (uint32_t)n;
    t.nTables = 77;
    t.aPages[0].push_back({{{'c', 'a', 'p', ' '}}, 2, 2, 0, 0, StashFile::Bytes(20, (uint8_t)n)});
    t.aStacks = {{{{'r', '0', '1', ' '}}, 5}};
    StashFile::Bytes a;
    CHECK(StashFile::Build(t, sGame, eKind, &a));
    return std::string(a.begin(), a.end());
}

// ---- backups ----

RequestedGame Game(const std::string& sId = "", const std::string& sSha = "") {
    RequestedGame t;
    t.sId = sId;
    t.sSaveDir = g_sSave;
    t.sBackupDir = g_sBackups;
    t.tLabel = {kBackupApp, sId.empty() ? "Diablo II" : "Some mod", sSha, sId};
    t.bHasLimits = true;
    return t;
}
std::string BackupOf(const Files& t, const RequestedGame& tGame = Game()) {
    Fresh(t);
    std::string sZip;
    CHECK(MakeBackup(g_sSave, kMaxBackup, &sZip, &tGame.tLabel));
    return sZip;
}
BackupFault FaultOf(const std::string& sZip, const RequestedGame& tGame = Game()) {
    Backup t;
    return CheckBackup(sZip, tGame, &t);
}
RestoreResult Restore(const Backup& t, const std::string& sGame = "") {
    return RestoreBackup(OpenSaves(g_sSave, sGame, true), g_sBackups, t);
}
Beside Look(const Backup& tBackup) {
    Beside t;
    CHECK(LookBeside(g_sSave, tBackup, &t));
    return t;
}
// What has to be told now, in one list: "restore" for a restore that was put aside.
std::vector<std::string> Kept() {
    KeptNote t;
    CHECK(KeptSaves(g_sSave, &t));
    if (t.bRestore) {
        t.asNames.push_back("restore");
    }
    return t.asNames;
}
bool Forget() {
    KeptNote t;
    return KeptSaves(g_sSave, &t) && ForgetKeptSaves(g_sSave, t);
}
std::string Replaced(std::string s, const std::string& sFrom, const std::string& sTo) {
    CHECK(s.find(sFrom) != std::string::npos && sFrom.size() == sTo.size());
    for (size_t n = 0; (n = s.find(sFrom, n)) != std::string::npos; n += sTo.size()) {
        s.replace(n, sFrom.size(), sTo);
    }
    return s;
}

// Whether the last start left a warning about files of different days for a character.
bool Warns(const std::string& sName, Kind eKind = Kind::Softcore) {
    return StashFile::Seen::Compare(StashFile::Lock(g_sSave, ""), eKind, sName);
}

// ---- the state before and after ----

const char* const kMark = "D2Pocket restore";  // makes "Save restore" ours
const char* const kNewerList = "Version=2\nSum=bcf7f35b\n";

const char* const kKey = "123456789";

Files Monday() {
    return {{"Bram.d2s", D2s("Bram", 1)}, {"Bram.key", kKey}, {"Dora.d2s", D2s("Dora", 1, true)}, {kSoft, Stash(1)}};
}
// Bram has a map now and no keys, and one spelled otherwise; Cora is new; there is a hardcore stash, which Monday did not have.
Files Today() {
    return {{"BRAM.d2s", D2s("BRAM", 2)}, {"Bram.map", ""}, {"Cora.d2s", D2s("Cora", 2)}, {"Dora.d2s", D2s("Dora", 2, true)},
            {kSoft, Stash(2)}, {kHard, Stash(3, Kind::Hardcore)}};
}
Files Restored() {
    Files t = Monday();
    t["Cora.d2s"] = D2s("Cora", 2);
    return t;
}

// Nothing is left of a restore. A folder that is empty may be anybody's, and stays.
bool NoStage() { return !Is(g_sStage) || Names(g_sStage).empty(); }

// All that was there is in one new folder of "Save backup".
bool IsKept(const Files& t) {
    const std::vector<std::string> as = Names(g_sBackups);
    return as.size() == 1 && All(g_sBackups + "/" + as[0]) == t;
}

void SetToday() {
    Fresh(Today());
    // Known as the game leaves them, so that a restore that forgets the list gives the false message of 5.4.
    StashFile::Seen::MakeNew(StashFile::Lock(g_sSave, ""), {"BRAM", "Cora", "Dora"});
}

void TestWhole() {
    const std::string sZip = BackupOf(Monday());
    Backup t;
    CHECK(CheckBackup(sZip, Game(), &t) == BackupFault::None);
    CHECK((t.asNames == std::vector<std::string>{"Bram", "Dora"}) && t.asLeftOut.empty());
    CHECK(t.aeStash[0] == StashThen::File && t.aeStash[1] == StashThen::None);
    SetToday();
    const Beside tBeside = Look(t);
    CHECK(tBeside.asNewer == std::vector<std::string>{"Cora"} && tBeside.asLeftOut.empty());
    CHECK(tBeside.abStash[0] && tBeside.abStash[1]);
    CHECK(All(g_sSave) == Today());
    CHECK(Restore(t) == RestoreResult::Done);
    CHECK(All(g_sSave) == Restored() && IsKept(Today()) && !Is(g_sStage) && Is(g_sSave + "/" + kLock));
    CHECK(!Warns("Bram") && !Warns("Dora", Kind::Hardcore) && !Warns("Cora"));

    // Onto an empty phone.
    Fresh({});
    RemoveTree(g_sSave);
    CHECK(Restore(t) == RestoreResult::Done && All(g_sSave) == Monday() && !Is(g_sBackups));
}

// What the kinds do that the backup says nothing of, and characters that can't be loaded.
void TestKinds() {
    Backup t;
    // No hardcore character: the hardcore stash stays.
    CHECK(CheckBackup(BackupOf({{"Bram.d2s", D2s("Bram", 1)}, {kSoft, Stash(1)}}), Game(), &t) == BackupFault::None);
    CHECK(t.aeStash[1] == StashThen::Unknown);
    SetToday();
    CHECK(Look(t).asNewer == std::vector<std::string>{"Cora"});  // not Dora: nothing of hers changes
    CHECK(Restore(t) == RestoreResult::Done && Get(g_sSave + "/" + kHard) == Stash(3, Kind::Hardcore));
    CHECK(Get(g_sSave + "/Dora.d2s") == D2s("Dora", 2, true));

    // A label that does not say whether there was one.
    std::string sZip = BackupOf(Monday());
    sZip = Replaced(sZip, "StashHardcore=none", "StashHardcorX=none");
    const size_t nLabel = sZip.rfind("App=");
    const size_t nCentral = sZip.rfind("PK\x01\x02");
    std::string sText = sZip.substr(nLabel, sZip.find("PK\x01\x02", nLabel) - nLabel);
    const std::string sCrc = [&] {
        std::string s(4, '\0');
        Set(&s, 0, Crc32(0, sText.data(), sText.size()), 4);
        return s;
    }();
    sZip.replace(nCentral + 16, 4, sCrc);
    sZip.replace(nLabel - strlen(kBackupLabelFile) - 30 + 14, 4, sCrc);
    CHECK(CheckBackup(sZip, Game(), &t) == BackupFault::None && t.aeStash[1] == StashThen::Unsaid);
    SetToday();
    CHECK(Restore(t) == RestoreResult::Done && Get(g_sSave + "/" + kHard) == Stash(3, Kind::Hardcore));

    // Bram can't be read in the backup: the one here stays, and is named.
    Files tBad = Monday();
    tBad["Bram.d2s"] = "damaged";
    CHECK(CheckBackup(BackupOf(tBad), Game(), &t) == BackupFault::None);
    CHECK(t.asLeftOut == std::vector<std::string>{"Bram"} && t.asNames == std::vector<std::string>{"Dora"});
    SetToday();
    const Beside tBeside = Look(t);
    CHECK(tBeside.asLeftOut == std::vector<std::string>{"BRAM"} && tBeside.asNewer == std::vector<std::string>{"Cora"});
    CHECK(Restore(t) == RestoreResult::Done && Get(g_sSave + "/BRAM.d2s") == D2s("BRAM", 2) && Get(g_sSave + "/" + kSoft) == Stash(1));
    CHECK(FaultOf(BackupOf({{"Bram.d2s", "damaged"}, {kSoft, Stash(1)}})) == BackupFault::NoCharacters);

    // The stash here is damaged: it is kept as it is, and replaced.
    CHECK(CheckBackup(BackupOf(Monday()), Game(), &t) == BackupFault::None);
    Files tDamaged = Today();
    tDamaged[kSoft] = "damaged";
    Fresh(tDamaged);
    CHECK(Restore(t) == RestoreResult::Done && All(g_sSave) == Restored() && IsKept(tDamaged));

    // The same mod under another id.
    const std::string sSha(64, 'a');
    const std::string sMod = BackupOf({{"Bram.d2s", D2s("Bram", 1)}, {kSoft, Stash(1, Kind::Softcore, "one")}}, Game("one", sSha));
    CHECK(CheckBackup(sMod, Game("two", sSha), &t) == BackupFault::None);
    Fresh({});
    CHECK(Restore(t, "two") == RestoreResult::Done && Get(g_sSave + "/" + kSoft) == Stash(1, Kind::Softcore, "two"));
    CHECK(FaultOf(sMod, Game("two", std::string(64, 'b'))) == BackupFault::OtherGame && FaultOf(sMod) == BackupFault::OtherGame);
    CHECK(FaultOf(BackupOf(Monday()), Game("two", sSha)) == BackupFault::OtherGame);
}

// Zips from outside.
void TestHostile() {
    const std::string sGood = BackupOf(Monday());
    CHECK(FaultOf(sGood) == BackupFault::None);
    for (const char* sz : {"../x.d2s", "/tmp.key", "a/b.key.", "Br m.d2s", "Bram.d2x", kBackupLabelFile, kLock, kSeen, kPending}) {
        std::string sName = sz;
        if (sName.size() > 8) {
            continue;
        }
        g_sFor = sName;
        CHECK(FaultOf(Replaced(sGood, "Bram.key", sName)) == BackupFault::Broken);
    }
    g_sFor.clear();
    CHECK(FaultOf(Replaced(sGood, "Bram.key", "Dora.D2S")) == BackupFault::Broken);  // twice, but for the case
    CHECK(FaultOf(Replaced(sGood, kSoft, kHard)) == BackupFault::Broken);
    for (const char* sz : {kLock, kSeen, kPending}) {
        std::string sName = sz;
        sName.resize(strlen(kSoft), 'x');
        CHECK(FaultOf(Replaced(sGood, kSoft, sName)) == BackupFault::Broken);
    }
    for (size_t n = 0; n < sGood.size(); n += 7) {
        std::string s = sGood;
        s[n] = (char)(s[n] ^ 0x41);
        Backup t;
        const BackupFault e = CheckBackup(s, Game(), &t);
        g_sFor = "byte " + std::to_string(n);
        CHECK(e != BackupFault::None || (t.asNames.size() == 2 && t.aFiles.size() == 4));  // only the dates are free
        CHECK(FaultOf(sGood.substr(0, n)) == BackupFault::Broken);
    }
    g_sFor.clear();
    CHECK(FaultOf(BackupOf({{"Bram.d2s", D2s("Bram", 1)}, {kSoft, "damaged"}})) == BackupFault::StashDamaged);
    CHECK(FaultOf(BackupOf({{"Bram.d2s", D2s("Bram", 1)}, {kSoft, Stash(1, Kind::Softcore, "amod")}})) == BackupFault::StashDamaged);
    CHECK(FaultOf(BackupOf({{"Bram.d2s", D2s("Bram", 1)}, {kSoft, Stash(1, Kind::Hardcore)}})) == BackupFault::StashDamaged);
    CHECK(FaultOf(BackupOf({{"Bram.d2s", D2s("Bram", 1)}, {kSoft, std::string(StashFile::kMaxStashBytes + 1, 'x')}})) ==
          BackupFault::StashTooLarge);
    CHECK(FaultOf(BackupOf({{"Bram.d2s", D2s("Bram", 1)}, {"Bram.ma0", std::string((size_t)kMaxCharacterBody, 'x')}, {kSoft, Stash(1)}})) ==
          BackupFault::NoCharacters);
    RequestedGame tOther = Game();
    tOther.tLabel.sApp = "com.example.other";
    CHECK(FaultOf(BackupOf(Monday(), tOther)) == BackupFault::Broken);
    // Without a stash, and for one character: as it always was.
    std::string sOne;
    const BackupLabel tLabel = Game().tLabel;
    Fresh(Monday());
    CHECK(MakeBackup(g_sSave, kMaxBackup, &sOne, &tLabel, "bram") && FaultOf(sOne) == BackupFault::NoStash);
    CHECK(sOne.find("Dora") == std::string::npos && sOne.find("SharedStash") == std::string::npos && sOne.find("Bram.key") != std::string::npos);
}

// ---- cut off at every step ----

int Run(const std::function<int()>& pfn) {
    fflush(nullptr);
    const pid_t nChild = fork();
    if (nChild == 0) {
        g_nCalls = g_nReadCalls = 0;
        _exit(pfn());
    }
    int nStatus = 0;
    CHECK(nChild > 0 && waitpid(nChild, &nStatus, 0) == nChild);
    return WIFEXITED(nStatus) ? WEXITSTATUS(nStatus) : -1;
}

// The next start, by the setup or by the game: then it is all old or all new, and what was replaced is kept.
bool NextStart(bool bGame) {
    if (bGame) {
        const StashFile::Lock tLock(g_sSave, "");
        CHECK(FinishRestore(tLock).MayLoad() && StashFile::Recover(tLock, Kind::Softcore).MayLoad());
        CHECK(FinishRestore(tLock).eIs == RestoreFinish::Is::Nothing);
    } else {
        CHECK(OpenSaves(g_sSave, "").IsWhole());
    }
    const Files tNow = All(g_sSave);
    const bool bNew = tNow == Restored();
    CHECK(bNew || tNow == Today());
    CHECK(!bNew || IsKept(Today()));
    CHECK(NoStage() && Is(g_sSave + "/" + kLock));
    CHECK(!Warns(bNew ? "Bram" : "BRAM") && !Warns("Dora", Kind::Hardcore) && !Warns("Cora"));
    return bNew;
}

// One restore, and the steps it takes.
int StepsOf(const Backup& tBackup) {
    SetToday();
    g_nCalls = 0;
    CHECK(Restore(tBackup) == RestoreResult::Done);
    const int nSteps = g_nCalls;
    CHECK(nSteps > 40);
    return nSteps;
}

void TestKilled(Do eDo) {
    Backup tBackup;
    CHECK(CheckBackup(BackupOf(Monday()), Game(), &tBackup) == BackupFault::None);
    const auto DoIt = [&] { return (int)Restore(tBackup); };
    const int nSteps = StepsOf(tBackup);
    int nOld = 0, nNew = 0;
    for (int n = 0; n < nSteps; n++) {
        g_sFor = "killed at " + std::to_string(n) + ", way " + std::to_string((int)eDo);
        SetToday();
        g_eDo = eDo;
        g_nAt = n;
        CHECK(Run(DoIt) == -1);
        g_eDo = Do::Nothing;
        // Before the next start nothing is lost either: each file is in Save, beside it or in the copy.
        const bool bCommitted = Is(g_sStage + "/list");
        CHECK(!bCommitted || IsKept(Today()));
        (NextStart(n % 2 != 0) ? nNew : nOld)++;
    }
    CHECK(nOld > 0 && nNew > 0);
    g_sFor.clear();
}

// The next start is killed too, at each of its steps.
void TestNextStartKilled() {
    Backup tBackup;
    CHECK(CheckBackup(BackupOf(Monday()), Game(), &tBackup) == BackupFault::None);
    const auto DoIt = [&] { return (int)Restore(tBackup); };
    const int nSteps = StepsOf(tBackup);
    int nListAt = -1;
    for (int n = 0; n < nSteps && nListAt < 0; n++) {
        SetToday();
        g_eDo = Do::KillAfter;
        g_nAt = n;
        Run(DoIt);
        g_eDo = Do::Nothing;
        nListAt = Is(g_sStage + "/list") ? n : -1;
    }
    CHECK(nListAt > 0);
    for (int n = 0;; n++) {
        g_sFor = "the next start killed at " + std::to_string(n);
        SetToday();
        g_eDo = Do::KillAfter;
        g_nAt = nListAt;
        Run(DoIt);
        g_nAt = n;
        const bool bKilled = Run([] { return OpenSaves(g_sSave, "").IsWhole() ? 0 : 1; }) == -1;
        g_eDo = Do::Nothing;
        CHECK(NextStart(n % 2 != 0));
        if (!bKilled) {
            CHECK(n > 8);
            break;
        }
    }
    g_sFor.clear();
}

// A call that fails: once, or from there on. The answer is true, and the next start makes it whole.
void TestFails(int nError, Do eDo) {
    Backup tBackup;
    CHECK(CheckBackup(BackupOf(Monday()), Game(), &tBackup) == BackupFault::None);
    const auto DoIt = [&] { return (int)Restore(tBackup); };
    const int nSteps = StepsOf(tBackup);
    for (int n = 0; n < nSteps; n++) {
        g_sFor = "errno " + std::to_string(nError) + (eDo == Do::Fail ? " once" : " from") + " at " + std::to_string(n);
        SetToday();
        g_eDo = eDo;
        g_nAt = n;
        g_nError = nError;
        const int nResult = Run(DoIt);
        g_eDo = Do::Nothing;
        const bool bCounts = nResult == (int)RestoreResult::Done || nResult == (int)RestoreResult::Later;
        CHECK(bCounts || nResult == (int)RestoreResult::NoSpace || nResult == (int)RestoreResult::Failed);
        CHECK(nResult != (int)RestoreResult::NoSpace || nError == ENOSPC);
        CHECK(nResult != (int)RestoreResult::Done || All(g_sSave) == Restored());
        CHECK(bCounts || All(g_sSave) == Today());
        CHECK(NextStart(n % 2 != 0) == bCounts);
    }
    g_sFor.clear();
}

// A save under way of Bram's, from day 1 to day 2, as the game leaves it when it is ended in between.
void LeavePending(bool bChanged = false) {
    Fresh({{"Bram.d2s", D2s("Bram", 1)}, {kSoft, Stash(1)}});
    for (int n = 0; n < 40 && !Is(g_sSave + "/" + kPending); n++) {
        g_eDo = Do::KillAfter;
        g_nAt = n;
        Run([] {
            const StashFile::Lock tLock(g_sSave, "");
            const std::string sNew = Stash(2), sOld = Stash(1), sCharacter = D2s("Bram", 2);
            const StashFile::Bytes aStash(sNew.begin(), sNew.end());
            (void)StashFile::WritePair(tLock, Kind::Softcore, "Bram", StashFile::Bytes(sCharacter.begin(), sCharacter.end()), &aStash,
                                       StashFile::FingerprintOf(sOld.data(), sOld.size()));
            return 0;
        });
        g_eDo = Do::Nothing;
    }
    CHECK(Is(g_sSave + "/" + kPending) && Get(g_sSave + "/Bram.d2s") == D2s("Bram", 1));
    if (bChanged) {
        Put(g_sSave + "/Bram.d2s", D2s("Bram", 7));
        Put(g_sSave + "/" + kSoft, Stash(7));
    }
}

// The steps of a restore up to the one that makes it count; -1 for none.
int ListAt(const Backup& tBackup) {
    for (int n = 0; n < 400; n++) {
        SetToday();
        g_eDo = Do::KillAfter;
        g_nAt = n;
        Run([&] { return (int)Restore(tBackup); });
        g_eDo = Do::Nothing;
        if (Is(g_sStage + "/list")) {
            return n;
        }
    }
    return -1;
}
// A restore that counts, with nothing of it done.
void LeaveList(const Backup& tBackup, int nListAt) {
    SetToday();
    g_eDo = Do::KillAfter;
    g_nAt = nListAt;
    Run([&] { return (int)Restore(tBackup); });
    g_eDo = Do::Nothing;
    CHECK(Is(g_sStage + "/list"));
}
// The folders beside Save that a restore was put into.
std::vector<std::string> Asides() {
    std::vector<std::string> as;
    for (const std::string& s : Names(g_sRoot)) {
        if (s.compare(0, 14, "Save restore a") == 0) {
            as.push_back(s);
        }
    }
    return as;
}

// While the list can't be finished nobody may load, make or delete, and nothing is touched.
void TestNotNow() {
    Backup t;
    CHECK(CheckBackup(BackupOf(Monday()), Game(), &t) == BackupFault::None);
    // Of a newer version.
    SetToday();
    mkdir(g_sStage.c_str(), 0755);
    Put(g_sStage + "/list", kNewerList);
    for (int i = 0; i < 2; i++) {
        const OpenSaves tSaves(g_sSave, "");
        CHECK(!tSaves.IsWhole() && !tSaves.IsWhole(Kind::Softcore) && !tSaves.IsWhole(Kind::Hardcore) && tSaves.Error() == ENOTSUP);
        CHECK(UnfinishedText(tSaves).find("Please update D2Pocket.") == 0);
        CHECK(RestoreBackup(tSaves, g_sBackups, t) == RestoreResult::Failed);
    }
    CHECK(ImportCharacter(g_sSave, g_sBackups, "Ezra", {{"d2s", D2s("Ezra", 1)}}, false) == ImportResult::Failed);
    CHECK(All(g_sSave) == Today() && Get(g_sStage + "/list") == kNewerList && Asides().empty() && Kept().empty());
    // A leftover of ours without a list is nothing.
    SetToday();
    mkdir(g_sStage.c_str(), 0755);
    Put(g_sStage + "/" + kMark, "");
    Put(g_sStage + "/Bram.d2s", D2s("Bram", 1));
    Put(g_sStage + "/old Bram.d2s", D2s("Bram", 1));
    Put(g_sStage + "/list.new", "Vers");
    CHECK(OpenSaves(g_sSave, "").IsWhole() && !Is(g_sStage) && All(g_sSave) == Today());
}

// "Save restore" is the player's own folder, or has a file of theirs in it: nothing of theirs goes, or is moved.
void TestNotOurs() {
    Backup t;
    CHECK(CheckBackup(BackupOf(Monday()), Game(), &t) == BackupFault::None);
    const std::vector<Files> aTheirs = {
        {{"Bram.d2s", D2s("Bram", 8)}, {"notes.txt", "mine"}}, {{"list", "milk, bread"}}, {{"list", ""}, {"Bram.d2s", "x"}},
        {{"list.new", "milk"}, {"SharedStash-Softcore.d2pstash", Stash(8)}}, {{"old Bram.d2s", "x"}}};
    for (size_t i = 0; i < aTheirs.size(); i++) {
        g_sFor = "the player's own folder " + std::to_string(i);
        SetToday();
        mkdir(g_sStage.c_str(), 0755);
        for (const auto& f : aTheirs[i]) {
            Put(g_sStage + "/" + f.first, f.second);
        }
        for (int n = 0; n < 2; n++) {
            CHECK(OpenSaves(g_sSave, "").IsWhole() && All(g_sStage) == aTheirs[i] && Asides().empty() && Kept().empty());
            CHECK(Restore(t) == RestoreResult::Failed && All(g_sStage) == aTheirs[i] && All(g_sSave) == Today() && !Is(g_sBackups));
        }
    }
    g_sFor = "a folder in it that is called list";
    SetToday();
    mkdir(g_sStage.c_str(), 0755);
    mkdir((g_sStage + "/list").c_str(), 0755);
    CHECK(OpenSaves(g_sSave, "").IsWhole() && Is(g_sStage + "/list"));
    g_sFor = "an empty folder";
    SetToday();
    mkdir(g_sStage.c_str(), 0755);
    CHECK(OpenSaves(g_sSave, "").IsWhole() && Is(g_sStage) && Restore(t) == RestoreResult::Done && All(g_sSave) == Restored());
    // One that the player put into ours.
    g_sFor = "a file of the player's in ours";
    LeaveList(t, ListAt(t));
    Put(g_sStage + "/notes.txt", "mine");
    CHECK(OpenSaves(g_sSave, "").IsWhole() && All(g_sSave) == Restored() && (All(g_sStage) == Files{{"notes.txt", "mine"}}));
    g_sFor.clear();
}

// Broken off in the middle, and then something is gone or changed for good: all of it is as before the restore.
void TestTakenBack() {
    Backup t;
    CHECK(CheckBackup(BackupOf(Monday()), Game(), &t) == BackupFault::None);
    const int nListAt = ListAt(t);
    const std::string sStaged = g_sStage + "/";
    const auto Finish = [] {
        const StashFile::Lock tLock(g_sSave, "");
        return FinishRestore(tLock);
    };
    // Killed at nAt, after the list was made. False when it came to its end.
    const auto CutAt = [&](int nAt) {
        SetToday();
        g_eDo = Do::KillAfter;
        g_nAt = nAt;
        const bool bCut = Run([&] { return (int)Restore(t); }) == -1;
        g_eDo = Do::Nothing;
        return bCut;
    };
    // Each seventh step, in turn from another one; all of them with D2_STASH_TEST_FULL=1.
    const char* const szFull = getenv("D2_STASH_TEST_FULL");
    const int nBy = szFull && strcmp(szFull, "1") == 0 ? 1 : 7;
    int nMoved = 0, nBack = 0, nTurn = 0;
    for (int nAt = nListAt; CutAt(nAt); nAt++) {
        if (!Is(sStaged + "list")) {
            break;
        }
        std::vector<std::string> asStaged;
        for (const auto& f : Monday()) {
            if (Is(sStaged + f.first)) {
                asStaged.push_back(f.first);
            }
        }
        nMoved += All(g_sSave) != Today();
        for (const std::string& sFile : asStaged) {
            for (const bool bGone : {false, true}) {
                const auto Break = [&] {
                    CHECK(CutAt(nAt));
                    bGone ? (void)unlink((sStaged + sFile).c_str()) : Put(sStaged + sFile, "damaged");
                };
                // What was moved before the file broke has to be the same each time, so by kills at each step.
                for (int n = -1; n < 60; n = n >= 0 ? n + nBy : nTurn++ % nBy) {
                    g_sFor = "cut at " + std::to_string(nAt) + ", then " + sFile + (bGone ? " gone" : " damaged") +
                             (n < 0 ? "" : ", the way back killed at " + std::to_string(n));
                    Break();
                    bool bKilled = false;
                    if (n >= 0) {
                        g_eDo = n % 2 ? Do::KillAfter : Do::KillBefore;
                        g_nAt = n;
                        bKilled = Run([&] { return (int)Finish().eIs; }) == -1;
                        g_eDo = Do::Nothing;
                    }
                    if (n < 0 || bKilled) {
                        CHECK(Finish().MayLoad());
                    }
                    CHECK(All(g_sSave) == Today() && !Is(g_sStage) && Asides().size() == 1 && Finish().eIs == RestoreFinish::Is::Nothing);
                    CHECK(Kept() == std::vector<std::string>{"restore"} && IsKept(Today()));
                    CHECK(!Warns("BRAM") && !Warns("Dora", Kind::Hardcore) && !Warns("Cora"));
                    nBack++;
                    if (n >= 0 && !bKilled) {
                        break;
                    }
                }
            }
        }
    }
    CHECK(nMoved > 3 && nBack > 60);
    // A call that fails on the way back: not now, and the next start does the rest.
    for (const Do eDo : {Do::Fail, Do::FailOn}) {
        for (int n = 0; n < 60; n++) {
            g_sFor = "a call fails on the way back, " + std::to_string(n);
            int nAt = nListAt;
            do {
                CHECK(CutAt(++nAt));
            } while (!Is(g_sSave + "/Bram.d2s"));
            unlink((sStaged + kSoft).c_str());
            g_eDo = eDo;
            g_nAt = n;
            const int nExit = Run([&] {
                g_nCalls = 0;
                (void)Finish();
                return g_nCalls > n;
            });
            g_eDo = Do::Nothing;
            (void)Finish();
            CHECK(All(g_sSave) == Today() && !Is(g_sStage) && Asides().size() == 1);
            if (!nExit) {
                break;
            }
        }
    }
    // Somebody put a file there in between: it stays, and the one from before is in the folder that is kept.
    g_sFor = "changed in between";
    int nAt = nListAt;
    do {
        CHECK(CutAt(++nAt));
    } while (!Is(g_sSave + "/Bram.d2s") || Is(sStaged + "Dora.d2s"));
    Put(g_sSave + "/Dora.d2s", D2s("Dora", 6, true));
    CHECK(Finish().eIs == RestoreFinish::Is::SetAside);
    Files tNow = Today();
    tNow["Dora.d2s"] = D2s("Dora", 6, true);
    CHECK(All(g_sSave) == tNow && Asides().size() == 1 && Get(g_sRoot + "/" + Asides()[0] + "/old Dora.d2s") == D2s("Dora", 2, true));
    // The list itself is damaged then: what was put away comes back where nothing took its place, and nothing is lost.
    g_sFor = "the list damaged in between";
    for (int n = nListAt; CutAt(n) && Is(sStaged + "list"); n++) {
        Put(sStaged + "list", "damaged");
        CHECK(Finish().eIs == RestoreFinish::Is::SetAside && Asides().size() == 1);
        tNow = All(g_sSave);
        for (const auto& f : Today()) {
            CHECK(tNow.count(f.first) || f.first == "BRAM.d2s");
        }
        CHECK(tNow.count("BRAM.d2s") || tNow.count("Bram.d2s"));
    }
    // A stash that nobody can read is back too.
    g_sFor = "the stash that nobody can read";
    for (int n = nListAt; n < nListAt + 60; n++) {
        SetToday();
        chmod((g_sSave + "/" + kSoft).c_str(), 0);
        g_eDo = Do::KillAfter;
        g_nAt = n;
        const bool bCut = Run([&] { return (int)Restore(t); }) == -1;
        g_eDo = Do::Nothing;
        if (!bCut) {
            break;
        }
        if (!Is(sStaged + "list") || !Is(sStaged + "Dora.d2s")) {
            continue;
        }
        unlink((sStaged + "Dora.d2s").c_str());
        CHECK(Finish().eIs == RestoreFinish::Is::SetAside);
        struct stat tStat = {};
        CHECK(stat((g_sSave + "/" + kSoft).c_str(), &tStat) == 0 && (tStat.st_mode & 0777) == 0);
        chmod((g_sSave + "/" + kSoft).c_str(), 0644);
        CHECK(All(g_sSave) == Today());
    }
    // The same file as before: it is not taken for one of the new ones.
    g_sFor = "the same file";
    Files tSame = Today();
    tSame["Dora.d2s"] = Monday()["Dora.d2s"];
    Fresh(tSame);
    g_eDo = Do::KillAfter;
    for (g_nAt = nListAt; !Is(sStaged + "list"); g_nAt++) {
        Fresh(tSame);
        Run([&] { return (int)Restore(t); });
    }
    g_eDo = Do::Nothing;
    unlink((sStaged + "Dora.d2s").c_str());
    unlink((sStaged + kSoft).c_str());
    CHECK(Finish().eIs == RestoreFinish::Is::SetAside && All(g_sSave) == tSame);
    g_sFor.clear();
}

// Where a file with these contents is, anywhere beside Save and in it.
bool IsAnywhere(const std::string& sData, const std::string& sDir = g_sRoot) {
    for (const std::string& s : Names(sDir)) {
        const std::string sPath = sDir + "/" + s;
        struct stat t = {};
        if (lstat(sPath.c_str(), &t) == 0 && (S_ISDIR(t.st_mode) ? IsAnywhere(sData, sPath) : Get(sPath) == sData)) {
            return true;
        }
    }
    return false;
}

// Broken off, and before the next start somebody copies another file into Save: it is never lost, and the rest is all of one day.
void TestPutMeanwhile() {
    Backup t;
    CHECK(CheckBackup(BackupOf(Monday()), Game(), &t) == BackupFault::None);
    const int nListAt = ListAt(t);
    const auto CutAt = [&](int nAt) {
        LeaveList(t, nListAt);
        g_eDo = Do::KillAfter;
        g_nAt = nAt;
        const bool bCut = Run([&] { return (int)FinishRestore(StashFile::Lock(g_sSave, "")).eIs; }) == -1;
        g_eDo = Do::Nothing;
        return bCut && Is(g_sStage + "/list");
    };
    // Each 17th step, in turn from another one; all of them with D2_STASH_TEST_FULL=1.
    const char* const szFull = getenv("D2_STASH_TEST_FULL");
    const int nBy = szFull && strcmp(szFull, "1") == 0 ? 1 : 17;
    int nTurn = 0, nFinished = 0, nBack = 0;
    for (const std::string& sFile : {std::string("Dora.d2s"), std::string("Bram.d2s"), std::string("Bram.key"), std::string("BRAM.d2s"),
                                     std::string("Cora.d2s"), std::string(kSoft), std::string(kHard)}) {
        const std::string sMine = sFile == kSoft ? Stash(9) : sFile == kHard ? Stash(9, Kind::Hardcore) : D2s("Mine", 9);
        for (int nAt = 0; CutAt(nAt); nAt++) {
            // Then the next start is killed too, at each step.
            for (int n = -1; n < 80; n = n >= 0 ? n + nBy : nTurn++ % nBy) {
                g_sFor = sFile + " put there after a cut at " + std::to_string(nAt) + (n < 0 ? "" : ", the next start killed at " + std::to_string(n));
                CHECK(CutAt(nAt));
                Put(g_sSave + "/" + sFile, sMine);
                bool bKilled = false;
                if (n >= 0) {
                    g_eDo = n % 2 ? Do::KillAfter : Do::KillBefore;
                    g_nAt = n;
                    bKilled = Run([&] { return (int)FinishRestore(StashFile::Lock(g_sSave, "")).eIs; }) == -1;
                    g_eDo = Do::Nothing;
                }
                CHECK(FinishRestore(StashFile::Lock(g_sSave, "")).MayLoad());
                CHECK(IsAnywhere(sMine) && NoStage());
                Files tNow = All(g_sSave), tDone = Restored(), tBefore = Today();
                const std::vector<std::string> asKept = Kept();
                const bool bBack = std::find(asKept.begin(), asKept.end(), "restore") != asKept.end();
                // One that the backup has is the backup's; any other is left as it was put there.
                CHECK(bBack || !Monday().count(sFile) || (tNow == Restored() && Asides().size() == 1));
                // It is told under the name of its folder, and nothing else is.
                if (bBack) {
                    // The folder is named too when the file is in there, and not when it is in Save.
                    std::vector<std::string> asTold = Asides();
                    CHECK(asTold.size() == 1);
                    const std::vector<std::string> asIn = Names(g_sRoot + "/" + asTold[0]);
                    if (std::none_of(asIn.begin(), asIn.end(), [](const std::string& s) { return s.compare(0, 5, "kept ") == 0; })) {
                        asTold.clear();
                    }
                    asTold.push_back("restore");
                    CHECK(asKept == asTold && Forget() && Kept().empty());
                } else if (!Asides().empty()) {
                    CHECK(asKept == Asides() && SaveKeptText(asKept[0]).find("in the folder " + asKept[0] + ".") != std::string::npos);
                    CHECK(FinishRestore(StashFile::Lock(g_sSave, "")).eIs == RestoreFinish::Is::Nothing && Kept() == asKept);
                    CHECK(Forget() && Kept().empty());
                } else {
                    CHECK(asKept.empty());
                }
                for (Files* p : {&tNow, &tDone, &tBefore}) {
                    p->erase(sFile);
                }
                CHECK(tNow == (bBack ? tBefore : tDone));
                (bBack ? nBack : nFinished)++;
                if (n >= 0 && !bKilled) {
                    break;
                }
            }
        }
    }
    CHECK(nFinished > 60 && nBack > 10);

    // The files that the restore knows are no others: they go, and no folder stays for them.
    for (const auto& tFrom : {Today(), Monday()}) {
        for (int nAt = 0; CutAt(nAt); nAt++) {
            g_sFor = "a known one put there after a cut at " + std::to_string(nAt);
            if (!Is(g_sStage + "/Dora.d2s")) {
                continue;
            }
            Put(g_sSave + "/Dora.d2s", tFrom.at("Dora.d2s"));
            CHECK(FinishRestore(StashFile::Lock(g_sSave, "")).eIs == RestoreFinish::Is::Finished);
            CHECK(All(g_sSave) == Restored() && !Is(g_sStage) && Asides().empty() && Kept().empty());
        }
    }

    // One that can't be read at all is another one, and nobody waits for it. The next restore is not held up.
    g_sFor = "one that can't be read";
    LeaveList(t, nListAt);
    unlink((g_sSave + "/Dora.d2s").c_str());
    CHECK(symlink("/nowhere", (g_sSave + "/Dora.d2s").c_str()) == 0);
    CHECK(FinishRestore(StashFile::Lock(g_sSave, "")).eIs == RestoreFinish::Is::Finished);
    CHECK(All(g_sSave) == Restored() && !Is(g_sStage) && Asides().size() == 1 && Names(g_sRoot + "/" + Asides()[0]).size() == 1);
    CHECK(Restore(t) == RestoreResult::Done && All(g_sSave) == Restored() && Asides().size() == 1);

    // At every moment: when the folder has its new name, the note is there. One that can't be written holds the name back.
    g_sFor = "the note";
    for (int n = 0; n < 80; n++) {
        LeaveList(t, nListAt);
        Put(g_sSave + "/Dora.d2s", D2s("Dora", 9, true));
        g_eDo = n % 2 ? Do::Fail : Do::KillAfter;
        g_nAt = n / 2;
        (void)Run([&] { return (int)FinishRestore(StashFile::Lock(g_sSave, "")).eIs; });
        g_eDo = Do::Nothing;
        CHECK(Asides().empty() || Kept() == Asides());
    }
    // It is told with what is there already, in its order, and in the game's box.
    LeaveList(t, nListAt);
    Put(g_sSave + "/Dora.d2s", D2s("Dora", 9, true));
    Put(g_sSave + " set aside", "Name=Bram\nName=\n");
    CHECK(OpenSaves(g_sSave, "").IsWhole() && Asides().size() == 1);
    CHECK((KeptSaves(g_sSave) == std::vector<std::string>{"Bram", "", Asides()[0]}) && Kept() == KeptSaves(g_sSave));
    CHECK(IsKeptFolder(Asides()[0]) && !IsKeptFolder("Bram") && !IsKeptFolder(""));
    const std::string sText = SaveKeptText(Asides()[0] + "-999");
    CHECK(sText.size() < 255 && std::all_of(sText.begin(), sText.end(), [](char c) { return c >= ' ' && c <= '~'; }));
    CHECK(ForgetKeptSaves(g_sSave) && Kept().empty());
    // No path out of a note.
    Put(g_sSave + " set aside", "Folder=../x restore aside y\nFolder=x\nName=Cora\n");
    CHECK(Kept() == std::vector<std::string>{"Cora"});
    g_sFor.clear();
}

// Importing one that is here under another spelling: whatever step it ends at, a whole character is in Save.
void TestImportCut() {
    const std::string sNew = D2s("aldric", 5);
    const Files tOld = {{"Aldric.d2s", D2s("Aldric", 7)}, {"Aldric.key", kKey}, {kSoft, Stash(2)}};
    const auto Import = [&] {
        return ImportCharacter(g_sSave, g_sBackups, "aldric", {{"d2s", sNew}, {"key", "new"}}, true);
    };
    const auto Whole = [&] {
        int n = 0;
        for (const auto& f : All(g_sSave)) {
            n += f.first.size() == 10 && strcasecmp(f.first.c_str(), "aldric.d2s") == 0 && (f.second == sNew || f.second == tOld.at("Aldric.d2s"));
        }
        return n;
    };
    int nTwo = 0;
    for (const int nWay : {0, 1, 2}) {
        for (const Do eDo : {Do::KillBefore, Do::KillAfter, Do::Fail, Do::FailOn}) {
            int n = 0;
            for (;; n++) {
                g_sFor = "way " + std::to_string(nWay) + ", " + std::to_string((int)eDo) + " at " + std::to_string(n);
                Fresh(tOld);
                g_bAnySpelling = nWay != 0;
                g_bRespells = nWay == 2;
                g_eDo = eDo;
                g_nAt = n;
                const int nExit = Run([&] {
                    const ImportResult e = Import();
                    return g_nCalls <= n ? 100 : (int)e;
                });
                g_eDo = Do::Nothing;
                const Files tNow = All(g_sSave);
                // One that failed once is as it was, but for a file that is no character's.
                if (eDo == Do::Fail && (nExit == (int)ImportResult::Failed || nExit == (int)ImportResult::NoSpace)) {
                    Files tSame = tNow;
                    for (auto it = tSame.begin(); it != tSame.end();) {
                        it = it->first.find(".d2p") != std::string::npos && it->first != kSoft ? tSame.erase(it) : std::next(it);
                    }
                    CHECK(tSame == tOld);
                }
                // One, also where the end came between the two renames, or nothing can be taken back any more.
                nTwo += Whole() == 2;
                CHECK(Whole() == 1);
                // Not taken: all as it was. That can't be so any more for a file that failed to go away again.
                if (nExit == (int)ImportResult::Failed || nExit == (int)ImportResult::NoSpace) {
                    CHECK(tNow.count("Aldric.d2s") && tNow.at("Aldric.d2s") == tOld.at("Aldric.d2s"));
                }
                CHECK(OpenSaves(g_sSave, "").IsWhole() && Whole() == 1);
                CHECK(IsAnywhere(tOld.at("Aldric.d2s")));
                if (nExit != 100) {
                    // The next try ends well, whatever was left.
                    const ImportResult e = Import();
                    CHECK(e == ImportResult::SavedAndKept);
                }
                CHECK(ListCharacters(g_sSave).size() == 1 && Get(InItsSpelling(AT_FDCWD, (g_sSave + "/aldric.d2s").c_str())) == sNew);
                if (nWay != 0) {
                    CHECK(ListCharacters(g_sSave).size() == 1 && Whole() == 1);
                    CHECK(Is(g_sSave + "/aldric.d2s") == (nWay == 2));
                }
                g_bAnySpelling = g_bRespells = false;
                if (nExit == 100) {
                    break;
                }
            }
            CHECK(n > 8);
        }
    }
    CHECK(nTwo == 0);
    // A full disk: refused, and both are as they were.
    g_sFor = "a full disk";
    Fresh(tOld);
    g_bFull = true;
    CHECK(Import() == ImportResult::NoSpace);
    g_bFull = false;
    CHECK(All(g_sSave) == tOld);
    g_sFor.clear();
}

// An import that was cut off between its two renames: the new character is there under the old one's spelling, and the small files
// have the new one. Whatever comes next, there is one character, and nothing is lost.
void TestImportBetween() {
    const std::string sNew = D2s("aldric", 5), sOld = D2s("Aldric", 7), sStash1 = Stash(1), sStash2 = Stash(2);
    const Files tBetween = {{"Aldric.d2s", sNew}, {"aldric.key", "new"}, {kSoft, sStash1}};
    const auto Import = [](const std::string& sName, const std::string& sData) {
        return ImportCharacter(g_sSave, g_sBackups, sName, {{"d2s", sData}, {"key", "again"}}, true);
    };
    const auto Characters = [] {
        std::vector<std::string> as;
        for (const auto& f : All(g_sSave)) {
            if (f.first.size() == 10 && strcasecmp(f.first.c_str(), "aldric.d2s") == 0) {
                as.push_back(f.second);
            }
        }
        return as;
    };
    // The import leaves just this state, and no other one with the new character, but for the end of the work.
    int nBetween = 0;
    for (int n = 0; n < 60; n++) {
        g_sFor = "the import, killed at " + std::to_string(n);
        Fresh({{"Aldric.d2s", sOld}, {"Aldric.key", kKey}, {kSoft, sStash1}});
        g_eDo = Do::KillAfter;
        g_nAt = n;
        const bool bKilled = Run([&] { return (int)ImportCharacter(g_sSave, g_sBackups, "aldric", {{"d2s", sNew}, {"key", "new"}}, true); }) == -1;
        g_eDo = Do::Nothing;
        if (!bKilled) {
            break;
        }
        CHECK(Characters().size() == 1 && Get(g_sSave + "/" + kSoft) == sStash1 && IsAnywhere(sOld) && IsAnywhere(kKey));
        if (Characters()[0] == sNew) {
            Files tNow = All(g_sSave);
            nBetween += tNow.count("Aldric.d2s");
            CHECK(tNow.count("aldric.key") && tNow.at("aldric.key") == "new" && !tNow.count("Aldric.key"));
        }
    }
    CHECK(nBetween == 1);

    // It is one for the setup, in every spelling.
    g_sFor = "listed";
    Fresh(tBetween);
    CHECK(OpenSaves(g_sSave, "").IsWhole() && All(g_sSave) == tBetween && Kept().empty());
    CHECK(ListCharacters(g_sSave).size() == 1 && ListCharacters(g_sSave)[0].sName == "Aldric");
    for (const char* szName : {"aldric", "Aldric", "ALDRIC"}) {
        CHECK(SeveralHere(g_sSave, szName).empty());
        CHECK(ImportCharacter(g_sSave, g_sBackups, szName, {{"d2s", D2s(szName, 9)}}, false) == ImportResult::Exists);
    }
    CHECK(All(g_sSave) == tBetween);

    // A backup of it, whole or of this one, has both files and can be restored: over it, over the old one, over the finished one.
    const RequestedGame tGame = Game();
    for (const std::string& sOnly : {std::string(), std::string("Aldric"), std::string("aldric")}) {
        Fresh(tBetween);
        std::string sZip;
        std::vector<std::string> asTwice;
        CHECK(MakeBackup(g_sSave, kMaxBackup, &sZip, &tGame.tLabel, sOnly, &asTwice) && asTwice.empty());
        CHECK(sZip.find(sNew) != std::string::npos && sZip.find("aldric.key") != std::string::npos);
        if (!sOnly.empty()) {
            continue;
        }
        Backup t;
        CHECK(CheckBackup(sZip, tGame, &t) == BackupFault::None && t.asNames == std::vector<std::string>{"Aldric"} && t.asLeftOut.empty());
        for (const Files& tHere : {tBetween, Files{{"Aldric.d2s", sOld}, {"Aldric.key", kKey}, {kSoft, sStash2}},
                                   Files{{"aldric.d2s", D2s("aldric", 6)}, {"aldric.key", kKey}, {kSoft, sStash2}}, Files{}}) {
            g_sFor = "its backup";
            Fresh(tHere);
            CHECK(Restore(t) == RestoreResult::Done && Characters() == std::vector<std::string>{sNew});
            Files tNow = All(g_sSave);
            CHECK(tNow.size() == 3 && tNow["Aldric.key"] == "new" && tNow[kSoft] == sStash1);
            for (const auto& f : tHere) {
                CHECK(IsAnywhere(f.second));
            }
        }
    }

    // A backup from before or after is restored over it: killed at each step, then finished or as it was.
    for (const auto& tPut : std::vector<Files>{{{"Aldric.d2s", sOld}, {"Aldric.key", kKey}, {kSoft, sStash2}},
                                               {{"aldric.d2s", D2s("aldric", 6)}, {"aldric.key", kKey}, {kSoft, sStash2}}}) {
        Backup t;
        CHECK(CheckBackup(BackupOf(tPut), Game(), &t) == BackupFault::None);
        for (int n = 0; n < 300; n++) {
            g_sFor = "a backup over it, killed at " + std::to_string(n);
            Fresh(tBetween);
            g_eDo = n % 2 ? Do::KillAfter : Do::KillBefore;
            g_nAt = n / 2;
            const bool bKilled = Run([&] { return (int)Restore(t); }) == -1;
            g_eDo = Do::Nothing;
            CHECK(OpenSaves(g_sSave, "").IsWhole() && Characters().size() == 1);
            CHECK((All(g_sSave) == tPut || All(g_sSave) == tBetween) && IsAnywhere(sNew) && IsAnywhere("new") && IsAnywhere(sStash1));
            if (!bKilled) {
                CHECK(n > 40 && All(g_sSave) == tPut);
                break;
            }
        }
    }

    // The next import, in any spelling, ended or failing at each step.
    for (const char* szName : {"aldric", "Aldric", "ALDRIC"}) {
        const std::string sNext = D2s(szName, 9);
        for (const Do eDo : {Do::KillBefore, Do::KillAfter, Do::Fail, Do::FailOn}) {
            int n = 0;
            for (; n < 90; n++) {
                g_sFor = std::string("the next import of ") + szName + ", " + std::to_string((int)eDo) + " at " + std::to_string(n);
                Fresh(tBetween);
                g_eDo = eDo;
                g_nAt = n;
                const int nExit = Run([&] {
                    const int nResult = (int)Import(szName, sNext);
                    return g_nCalls <= n ? 100 : nResult;
                });
                g_eDo = Do::Nothing;
                CHECK(OpenSaves(g_sSave, "").IsWhole() && Characters().size() == 1 && ListCharacters(g_sSave).size() == 1);
                CHECK((Characters()[0] == sNext || Characters()[0] == sNew) && IsAnywhere(sNew) && IsAnywhere("new"));
                CHECK(Get(g_sSave + "/" + kSoft) == sStash1);
                if (nExit == (int)ImportResult::SavedAndKept || nExit == 100) {
                    CHECK(Characters()[0] == sNext);
                } else if (nExit != -1) {
                    CHECK(Characters()[0] == sNew);
                }
                CHECK(Import(szName, sNext) == ImportResult::SavedAndKept && Characters() == std::vector<std::string>{sNext});
                CHECK(Is(g_sSave + "/" + szName + ".d2s") && Get(g_sSave + "/" + szName + ".key") == "again");
                if (nExit == 100) {
                    break;
                }
            }
            CHECK(n > 8 && n < 90);
        }
    }
    g_sFor = "a full disk";
    Fresh(tBetween);
    g_bFull = true;
    CHECK(Import("aldric", D2s("aldric", 9)) == ImportResult::NoSpace && All(g_sSave) == tBetween);
    g_bFull = false;

    // It is played and saved with the stash, by either name, and that is cut off: the character and the stash are of one moment.
    for (const char* szName : {"Aldric", "aldric"}) {
        const std::string sPlayed = D2s(szName, 20);
        int nPlayed = 0;
        for (int n = 0; n < 200; n++) {
            g_sFor = std::string("played as ") + szName + ", killed at " + std::to_string(n);
            Fresh(tBetween);
            g_eDo = n % 2 ? Do::KillAfter : Do::KillBefore;
            g_nAt = n / 2;
            const bool bKilled = Run([&] {
                const StashFile::Bytes aStash(sStash2.begin(), sStash2.end());
                (void)StashFile::WritePair(StashFile::Lock(g_sSave, ""), Kind::Softcore, szName,
                                           StashFile::Bytes(sPlayed.begin(), sPlayed.end()), &aStash,
                                           StashFile::FingerprintOf(sStash1.data(), sStash1.size()));
                return 0;
            }) == -1;
            g_eDo = Do::Nothing;
            // The next import finishes that save first, and its copy goes to the backup.
            const bool bImport = n % 4 > 1;
            CHECK(!bImport || Import("aldric", D2s("aldric", 9)) == ImportResult::SavedAndKept);
            CHECK(OpenSaves(g_sSave, "").IsWhole() && Characters().size() == 1 && Kept().empty());
            const bool bPlayed = Get(g_sSave + "/" + kSoft) == sStash2;
            CHECK(bPlayed || Get(g_sSave + "/" + kSoft) == sStash1);
            CHECK(bImport ? IsAnywhere(bPlayed ? sPlayed : sNew) : Characters()[0] == (bPlayed ? sPlayed : sNew));
            nPlayed += bPlayed;
            if (!bKilled) {
                CHECK(n > 10 && bPlayed && nPlayed > 1);
                break;
            }
        }
    }
    g_sFor.clear();
}

// The note of what has to be told can never be read: a restore goes on after a while, without it, and it stays as it is.
void TestNoteForGood() {
    Backup t;
    CHECK(CheckBackup(BackupOf(Monday()), Game(), &t) == BackupFault::None);
    const int nListAt = ListAt(t);
    for (const bool bBack : {false, true}) {
        g_sFor = bBack ? "the note, and a restore that is taken back" : "the note, and a file in the way";
        LeaveList(t, nListAt);
        const std::string sNote = g_sSave + " set aside";
        Put(sNote, "Name=Bram\n");
        if (bBack) {
            unlink((g_sStage + "/Dora.d2s").c_str());
        } else {
            Put(g_sSave + "/Dora.d2s", D2s("Dora", 9, true));
        }
        g_bReadFails = g_bReadStays = true;
        g_nReadAt = g_nReadCalls = 0;
        g_nReadError = EIO;
        g_szReadOnly = "read";
        g_sReadFile = "Save set aside";
        for (int i = 0; i < 4; i++) {
            CHECK(OpenSaves(g_sSave, "").IsWhole() == !bBack && Asides().empty());
        }
        g_nLater += 60;
        CHECK(OpenSaves(g_sSave, "").IsWhole() && Asides().size() == 1 && !Is(g_sStage));
        CHECK(All(g_sSave) == (bBack ? Today() : Restored()) && Get(sNote) == "Name=Bram\n");
        CHECK(bBack || IsAnywhere(D2s("Dora", 9, true)));
        CHECK(Restore(t) == RestoreResult::Done && All(g_sSave) == Restored());
        g_bReadFails = g_bReadStays = false;
        g_szReadOnly = nullptr;
        g_sReadFile.clear();
        CHECK(OpenSaves(g_sSave, "").IsWhole() && Kept() == std::vector<std::string>{"Bram"});
    }
    g_sFor.clear();
}

// A file was moved out of the way, and then the restore is taken back: its folder is told too, whatever step that ends at.
void TestBackAfterKept() {
    Backup t;
    CHECK(CheckBackup(BackupOf(Monday()), Game(), &t) == BackupFault::None);
    const int nListAt = ListAt(t);
    const std::string sMine = D2s("Dora", 9, true);
    const auto Finish = [] { return FinishRestore(StashFile::Lock(g_sSave, "")).eIs; };
    // The old Dora is away and the new one is not there yet; then one is put there; then that is away too; then the new one breaks.
    const auto Prepare = [&] {
        for (int n = 0; n < 90; n++) {
            LeaveList(t, nListAt);
            g_eDo = Do::KillAfter;
            g_nAt = n;
            Run([&] { return (int)Finish(); });
            g_eDo = Do::Nothing;
            if (Is(g_sStage + "/old Dora.d2s") && Is(g_sStage + "/Dora.d2s")) {
                break;
            }
        }
        Put(g_sSave + "/Dora.d2s", sMine);
        for (int n = 0; n < 90 && Is(g_sSave + "/Dora.d2s"); n++) {
            g_eDo = Do::KillAfter;
            g_nAt = 0;
            for (g_nAt = n; Get(g_sSave + "/Dora.d2s") == sMine; g_nAt++) {
                Run([&] { return (int)Finish(); });
            }
            g_eDo = Do::Nothing;
        }
        Put(g_sStage + "/Dora.d2s", "damaged");
    };
    for (int n = -1; n < 80; n++) {
        g_sFor = "taken back after a file was kept, killed at " + std::to_string(n);
        Prepare();
        bool bKilled = false;
        if (n >= 0) {
            g_eDo = Do::KillAfter;
            g_nAt = n;
            bKilled = Run([&] { return (int)Finish(); }) == -1;
            g_eDo = Do::Nothing;
        }
        (void)Finish();
        CHECK(All(g_sSave) == Today() && IsAnywhere(sMine) && !Is(g_sStage) && Asides().size() == 1);
        CHECK((Kept() == std::vector<std::string>{Asides()[0], "restore"}));
        if (n >= 0 && !bKilled) {
            break;
        }
    }
    g_sFor.clear();
}

// Several spellings, and none is the one that comes: nobody can tell which of them is meant.
void TestSeveral() {
    const Files tHere = {{"ALDRIC.d2s", D2s("ALDRIC", 3)}, {"Aldric.d2s", D2s("Aldric", 7)}, {"Aldric.key", kKey}, {kSoft, Stash(2)}};
    Backup t;
    CHECK(CheckBackup(BackupOf({{"aldric.d2s", D2s("aldric", 1)}, {"Bram.d2s", D2s("Bram", 1)}, {kSoft, Stash(1)}}), Game(), &t) == BackupFault::None);
    Fresh(tHere);
    const std::vector<std::string> asAll = {"aldric", "ALDRIC", "Aldric"};
    const Beside tBeside = Look(t);
    CHECK(tBeside.asSeveral == asAll);
    CHECK(Restore(t) == RestoreResult::Failed && All(g_sSave) == tHere && !Is(g_sStage) && !Is(g_sBackups));
    const std::string sText = SeveralText(tBeside.asSeveral);
    CHECK(sText.find("Your phone has ALDRIC and Aldric, ") == 0 && sText.find("Nothing was changed.") != std::string::npos);
    CHECK(SeveralText({}).empty());
    const std::vector<SaveFile> aNew = {{"d2s", D2s("aldric", 5)}};
    CHECK(SeveralHere(g_sSave, "aldric") == asAll);
    CHECK(ImportCharacter(g_sSave, g_sBackups, "aldric", aNew, false) == ImportResult::Exists);
    CHECK(ImportCharacter(g_sSave, g_sBackups, "aldric", aNew, true) == ImportResult::Failed && All(g_sSave) == tHere && !Is(g_sBackups));
    // What the phone's file picker and another mod's characters show then. A save that is not finished comes first.
    const auto NotTaken = [](const std::string& sName) { return NotTakenText(OpenSaves(g_sSave, ""), g_sSave, sName); };
    CHECK(NotTaken("aldric") == sText && NotTaken("Aldric").empty() && NotTaken("Bram").empty());
    mkdir(g_sStage.c_str(), 0755);
    Put(g_sStage + "/list", kNewerList);
    CHECK(!NotTaken("aldric").empty() && NotTaken("aldric") == UnfinishedText(OpenSaves(g_sSave, "")));
    RemoveTree(g_sStage);
    // The exact one is among them, or there is only one other: as ever.
    CHECK(SeveralHere(g_sSave, "Aldric").empty() && SeveralHere(g_sSave, "Bram").empty());
    CHECK(ImportCharacter(g_sSave, g_sBackups, "ALDRIC", {{"d2s", D2s("ALDRIC", 5)}}, true) == ImportResult::SavedAndKept);
    CHECK(Get(g_sSave + "/Aldric.d2s") == D2s("Aldric", 7));
    unlink((g_sSave + "/ALDRIC.d2s").c_str());
    CHECK(SeveralHere(g_sSave, "aldric").empty() && Look(t).asSeveral.empty());
}

// "Aldric" beside "aldric" is another character where the file system lets both be there.
void TestSpellings() {
    const Files tAldric = {{"Aldric.d2s", D2s("Aldric", 7)}, {"Aldric.key", kKey}};
    Backup t;
    CHECK(CheckBackup(BackupOf({{"aldric.d2s", D2s("aldric", 1)}, {kSoft, Stash(1)}}), Game(), &t) == BackupFault::None);
    Files tBoth = tAldric;
    tBoth["aldric.d2s"] = D2s("aldric", 2);
    tBoth["aldric.key"] = kKey;
    tBoth[kSoft] = Stash(2);
    Fresh(tBoth);
    StashFile::Seen::MakeNew(StashFile::Lock(g_sSave, ""), {"Aldric", "aldric"});
    CHECK(Look(t).asNewer == std::vector<std::string>{"Aldric"});
    CHECK(Restore(t) == RestoreResult::Done);
    Files tNow = tAldric;
    tNow["aldric.d2s"] = D2s("aldric", 1);
    tNow[kSoft] = Stash(1);
    CHECK(All(g_sSave) == tNow && IsKept(tBoth));
    CHECK(!Warns("aldric") && !Warns("Aldric"));
    // The list knows each by its own: an older one put back is noticed for that one.
    Put(g_sSave + "/Aldric.d2s", D2s("Aldric", 3));
    CHECK(!Warns("aldric") && Warns("Aldric"));

    // Only the other spelling is there: it is the character, as ever.
    Files tOther = tAldric;
    tOther[kSoft] = Stash(2);
    Fresh(tOther);
    CHECK(Look(t).asNewer.empty() && Restore(t) == RestoreResult::Done);
    CHECK((All(g_sSave) == Files{{"aldric.d2s", D2s("aldric", 1)}, {kSoft, Stash(1)}}));

    // One file under both, as on a file system that takes any spelling.
    Fresh(tOther);
    CHECK(link((g_sSave + "/Aldric.d2s").c_str(), (g_sSave + "/aldric.d2s").c_str()) == 0);
    CHECK(Look(t).asNewer.empty() && Restore(t) == RestoreResult::Done);
    CHECK((All(g_sSave) == Files{{"aldric.d2s", D2s("aldric", 1)}, {kSoft, Stash(1)}}));

    // The one in the backup can't be read, and the other spelling is not that one.
    CHECK(CheckBackup(BackupOf({{"aldric.d2s", "damaged"}, {"Bram.d2s", D2s("Bram", 1)}, {kSoft, Stash(1)}}), Game(), &t) == BackupFault::None);
    Fresh(tBoth);
    CHECK(Look(t).asLeftOut == std::vector<std::string>{"aldric"} && Look(t).asNewer == std::vector<std::string>{"Aldric"});

    // A character alone.
    Fresh(tBoth);
    const std::vector<SaveFile> aNew = {{"d2s", D2s("aldric", 5)}};
    CHECK(ImportCharacter(g_sSave, g_sBackups, "aldric", aNew, false) == ImportResult::Exists && All(g_sSave) == tBoth);
    CHECK(ImportCharacter(g_sSave, g_sBackups, "aldric", aNew, true) == ImportResult::SavedAndKept);
    tNow = tAldric;
    tNow["aldric.d2s"] = D2s("aldric", 5);
    tNow[kSoft] = Stash(2);
    CHECK(All(g_sSave) == tNow);
}

// A file of the restore that fails at every look: not for ever.
void TestForGood() {
    Backup t;
    CHECK(CheckBackup(BackupOf(Monday()), Game(), &t) == BackupFault::None);
    const int nListAt = ListAt(t);
    for (const char* szFile : {" restore/list", " restore/Dora.d2s"}) {
        g_sFor = std::string("fails for good: ") + szFile;
        LeaveList(t, nListAt);
        RestoreFinish tAnswer;
        g_bReadFails = g_bReadStays = true;
        g_nReadAt = g_nReadCalls = 0;
        g_nReadError = EIO;
        g_szReadOnly = "read";
        g_sReadFile = szFile;
        {
            const StashFile::Lock tLock(g_sSave, "");
            for (int i = 0; i < 5; i++) {
                CHECK(FinishRestore(tLock).eIs == RestoreFinish::Is::NotNow);
            }
            g_nLater += 60;
            tAnswer = FinishRestore(tLock);
        }
        g_bReadFails = false;
        g_szReadOnly = nullptr;
        g_sReadFile.clear();
        CHECK(tAnswer.eIs == RestoreFinish::Is::SetAside && All(g_sSave) == Today() && Asides().size() == 1);
        CHECK(Kept() == std::vector<std::string>{"restore"} && Restore(t) == RestoreResult::Done && All(g_sSave) == Restored());
    }
    g_sFor.clear();
}

// A list that can never be finished is put aside with all its files, and told once. The game goes on.
void TestSetAside() {
    Backup t;
    CHECK(CheckBackup(BackupOf(Monday()), Game(), &t) == BackupFault::None);
    const int nListAt = ListAt(t);
    const std::string sStaged = g_sStage + "/";
    const std::vector<std::pair<std::string, std::function<void()>>> aWays = {
        {"an empty list", [&] { Put(sStaged + "list", ""); }},
        {"a damaged list", [&] { Put(sStaged + "list", Get(sStaged + "list").substr(1)); }},
        {"a line that is none", [&] {
             const std::string s = "Version=1\nPut=../x 1 00000000\n";
             char sz[16];
             snprintf(sz, sizeof(sz), "%08x", Crc32(0, s.data(), s.size()));
             Put(sStaged + "list", s + "Sum=" + sz + "\n");
         }},
        {"a staged character gone, and none in Save", [&] { unlink((sStaged + "Dora.d2s").c_str()); unlink((g_sSave + "/Dora.d2s").c_str()); }},
        {"a staged character gone, and the old one in Save", [&] { unlink((sStaged + "Dora.d2s").c_str()); }},
        {"a staged stash gone", [&] { unlink((sStaged + kSoft).c_str()); }},
        {"a staged character changed", [&] { Put(sStaged + "Bram.d2s", D2s("Bram", 5)); }},
        {"a folder in the way", [&] { unlink((g_sSave + "/" + kSoft).c_str()); mkdir((g_sSave + "/" + kSoft).c_str(), 0755); }},
    };
    for (const auto& tWay : aWays) {
        g_sFor = tWay.first;
        LeaveList(t, nListAt);
        tWay.second();
        const Files tStage = All(g_sStage), tSave = All(g_sSave);
        {
            const StashFile::Lock tLock(g_sSave, "");
            const RestoreFinish tFirst = FinishRestore(tLock), tSecond = FinishRestore(tLock);
            CHECK(tFirst.eIs == RestoreFinish::Is::SetAside && tFirst.MayLoad() && tSecond.eIs == RestoreFinish::Is::Nothing);
        }
        CHECK(!Is(g_sStage) && All(g_sSave) == tSave);
        const std::vector<std::string> as = Asides();
        CHECK(as.size() == 1 && All(g_sRoot + "/" + as[0]) == tStage);
        CHECK(Kept() == std::vector<std::string>{"restore"} && Kept() == std::vector<std::string>{"restore"});
        if (tWay.first == "a folder in the way") {
            rmdir((g_sSave + "/" + kSoft).c_str());
        }
        CHECK(OpenSaves(g_sSave, "").IsWhole() && Forget() && Kept().empty());
        CHECK(OpenSaves(g_sSave, "").IsWhole() && Kept().empty());
        CHECK(Restore(t) == RestoreResult::Done && Kept().empty());  // "Restore the backup again."
    }
    // A stash that came after the list was made is not the one to delete, also when it has the same size.
    g_sFor = "another stash";
    LeaveList(t, nListAt);
    CHECK(Stash(4, Kind::Hardcore).size() == Stash(3, Kind::Hardcore).size());
    Put(g_sSave + "/" + kHard, Stash(4, Kind::Hardcore));
    CHECK(OpenSaves(g_sSave, "").IsWhole() && Get(g_sSave + "/" + kHard) == Stash(4, Kind::Hardcore) && Get(g_sSave + "/" + kSoft) == Stash(1));
    // The game has told it: the setup does not tell it again, but still what else there is.
    g_sFor = "told by the game";
    LeaveList(t, nListAt);
    Put(sStaged + "list", "damaged");
    Put(g_sSave + " set aside", "Name=Bram\n");
    {
        const StashFile::Lock tLock(g_sSave, "");
        CHECK(FinishRestore(tLock).eIs == RestoreFinish::Is::SetAside && ForgetSetAside(tLock));
    }
    CHECK(Kept() == std::vector<std::string>{"Bram"});
    Put(g_sSave + " set aside", "Restore\nName=Bram\n");
    CHECK(KeptSaves(g_sSave) == std::vector<std::string>{"Bram"} && ForgetKeptSaves(g_sSave) && Kept() == std::vector<std::string>{"restore"});
    Put(g_sSave + " set aside", "Name=Bram\n");
    // One set aside before does not hold the next one up.
    mkdir(g_sStage.c_str(), 0755);
    Put(sStaged + kMark, "");
    Put(sStaged + "list", "damaged");
    CHECK(OpenSaves(g_sSave, "").IsWhole() && Asides().size() == 2 && (Kept() == std::vector<std::string>{"Bram", "restore"}));
    // A backup restored since then: nobody is asked to do it again.
    CHECK(Restore(t) == RestoreResult::Done && Kept() == std::vector<std::string>{"Bram"});

    // Killed at each step, or a call fails: it is told once, and nothing of it is gone.
    for (const Do eDo : {Do::KillBefore, Do::KillHalf, Do::KillAfter, Do::Fail, Do::FailOn}) {
        for (int n = 0, nMade = 1; n < nMade; n++) {
            g_sFor = "set aside, way " + std::to_string((int)eDo) + " at " + std::to_string(n);
            LeaveList(t, nListAt);
            Put(sStaged + "list", "damaged");
            const Files tStage = All(g_sStage);
            g_eDo = eDo;
            g_nAt = n;
            const int nExit = Run([&] {
                const bool bWhole = OpenSaves(g_sSave, "").IsWhole();
                return (g_nCalls > n ? 2 : 0) + bWhole;
            });
            g_eDo = Do::Nothing;
            nMade += nExit == -1 || nExit >= 2;
            CHECK(nExit == -1 || nExit % 2 == 0 || (!Is(g_sStage) && Kept() == std::vector<std::string>{"restore"}));
            CHECK(OpenSaves(g_sSave, "").IsWhole() && !Is(g_sStage) && All(g_sSave) == Today());
            CHECK(Kept() == std::vector<std::string>{"restore"} && Forget() && OpenSaves(g_sSave, "").IsWhole() && Kept().empty());
            CHECK(Asides().size() == 1 && All(g_sRoot + "/" + Asides()[0]) == tStage);
            CHECK(n < 60);
        }
    }
    g_sFor.clear();
}

// ---- an open, a read, a listing or a look that fails ----

// Calls pfn(n) with each of them failing, once and from there on, until none is left to fail.
void EachRead(const char* szWhat, const std::function<void()>& pfnBefore, const std::function<int()>& pfn,
              const std::function<void(int)>& pfnAfter) {
    for (const bool bStays : {false, true}) {
        int n = 0;
        for (bool bMore = true; bMore && n < 3000; n++) {
            pfnBefore();
            g_sFor = std::string(szWhat) + (bStays ? ", all looks from " : ", look ") + std::to_string(n);
            g_bReadStays = bStays;
            g_nReadAt = n;
            const int nExit = Run([&] {
                g_bReadFails = true;
                const int nResult = pfn();
                return nResult << 1 | (g_nReadCalls > n);
            });
            CHECK(nExit >= 0);
            bMore = nExit & 1;
            pfnAfter(nExit >> 1);
        }
        CHECK(n > 1);
    }
    g_sFor.clear();
}

void TestReads() {
    Backup t;
    CHECK(CheckBackup(BackupOf(Monday()), Game(), &t) == BackupFault::None);
    int nTurn = 0;
    EachRead("restore", SetToday, [&] { return (int)Restore(t); }, [&](int nResult) {
        const bool bCounts = nResult == (int)RestoreResult::Done || nResult == (int)RestoreResult::Later;
        CHECK(nResult != (int)RestoreResult::NoSpace);
        CHECK(nResult != (int)RestoreResult::Done || All(g_sSave) == Restored());
        CHECK(bCounts || All(g_sSave) == Today());
        CHECK(Asides().empty() && NextStart(nTurn++ % 2 != 0) == bCounts && Kept().empty());
    });

    // The next start: it goes on only with all of it in place, and never puts a good list aside.
    const int nListAt = ListAt(t);
    LeaveList(t, nListAt);
    EachRead("the next start", [&] { LeaveList(t, nListAt); },
             [] {
                 const StashFile::Lock tLock(g_sSave, "");
                 const RestoreFinish e = FinishRestore(tLock);
                 return (int)e.eIs << 1 | (e.eIs == RestoreFinish::Is::NotNow && e.nError == 0);
             },
             [&](int nResult) {
                 const auto eIs = static_cast<RestoreFinish::Is>(nResult >> 1);
                 CHECK(!(nResult & 1) && (eIs == RestoreFinish::Is::NotNow || eIs == RestoreFinish::Is::Finished));
                 CHECK(eIs != RestoreFinish::Is::Finished || All(g_sSave) == Restored());
                 CHECK(Asides().empty() && NextStart(false) && Kept().empty());
             });
    // The same through the setup, and with a damaged list: that is told, however it goes.
    EachRead("a damaged list", [&] { LeaveList(t, nListAt); Put(g_sStage + "/list", "damaged"); Put(g_sSave + " set aside", "Name=Ezra\n"); },
             [] { return (int)OpenSaves(g_sSave, "").IsWhole(); },
             [&](int nWhole) {
                 CHECK(!nWhole || !Is(g_sStage));
                 CHECK(OpenSaves(g_sSave, "").IsWhole() && (Kept() == std::vector<std::string>{"Ezra", "restore"}));
                 CHECK(Asides().size() == 1 && All(g_sSave) == Today());
             });

    // What stays beside a backup: all of it, or no answer.
    SetToday();
    const Beside tTrue = Look(t);
    CHECK(tTrue.asNewer.size() == 1 && tTrue.abStash[0] && tTrue.abStash[1]);
    EachRead("beside", [] {},
             [&] {
                 Beside tNow;
                 const bool bOk = LookBeside(g_sSave, t, &tNow);
                 return !bOk || (tNow.asNewer == tTrue.asNewer && tNow.abStash == tTrue.abStash && tNow.asLeftOut == tTrue.asLeftOut &&
                                 tNow.abNoAccess == tTrue.abNoAccess);
             },
             [](int nOk) { CHECK(nOk); });

    // A save that has to be set aside: never whole before that, and told once.
    EachRead("a last save", [] { LeavePending(true); }, [] { return (int)OpenSaves(g_sSave, "").IsWhole(); }, [](int nWhole) {
        CHECK(!nWhole || !Is(g_sSave + "/" + kPending));
        CHECK(OpenSaves(g_sSave, "").IsWhole() && OpenSaves(g_sSave, "").IsWhole());
        const std::vector<std::string> as = Kept();
        CHECK(as.size() == 1 && (as[0].empty() || as[0] == "Bram"));
        CHECK(Forget() && OpenSaves(g_sSave, "").IsWhole() && Kept().empty());
    });
    // The note can't be read: it stays for later.
    EachRead("forgetting", [] { Fresh(Today()); Put(g_sSave + " set aside", "Restore\nName=Bram\nName=Cora\n"); },
             [] {
                 KeptNote tNote;
                 return KeptSaves(g_sSave, &tNote) && tNote.asNames.size() == 2 && tNote.bRestore ? 1 + ForgetKeptSaves(g_sSave, tNote)
                        : KeptSaves(g_sSave, &tNote) && tNote.asNames.empty()                      ? 3
                                                                                                  : 0;
             },
             [](int n) { CHECK(n != 3 && (n == 2) == Kept().empty()); });
    {
        Fresh(Today());
        Put(g_sSave + " set aside", "Name=Bram\n");
        const StashFile::Lock tLock(g_sSave, "");
        g_bReadFails = g_bReadStays = true;
        g_nReadAt = g_nReadCalls = 0;
        KeptNote tNote;
        const bool bTold = KeptSaves(g_sSave, &tNote), bForgot = ForgetSetAside(tLock);
        g_bReadFails = false;
        CHECK(!bTold && !bForgot && Kept() == std::vector<std::string>{"Bram"});
    }

    // A backup, the lists and the counts.
    Files tMore = Today();
    tMore["Bram.key"] = kKey;
    Fresh(tMore);
    const BackupLabel tLabel = Game().tLabel;
    std::string sZip;
    CHECK(MakeBackup(g_sSave, kMaxBackup, &sZip, &tLabel));
    EachRead("a backup", [] {},
             [&] {
                 std::string s;
                 return !MakeBackup(g_sSave, kMaxBackup, &s, &tLabel) || s.size() == sZip.size();
             },
             [](int nOk) { CHECK(nOk); });
    EachRead("the characters", [] {},
             [] {
                 bool bRead = false;
                 const size_t n = ListCharacters(g_sSave, SaveLimits(), &bRead).size();
                 return !bRead || n == 3;
             },
             [](int nOk) { CHECK(nOk); });
    EachRead("the number", [] {}, [] { const int n = CountCharacters(g_sSave); return n == -1 || n == 3; }, [](int nOk) { CHECK(nOk); });
    EachRead("the stash", [] {}, [] { return (int)HasStash(g_sSave); }, [](int nOk) { CHECK(nOk); });
    EachRead("the items", [] {},
             [] {
                 const OpenSaves tSaves(g_sSave, "");
                 const StashCount tCount = CountStash(tSaves);
                 return !tSaves.IsWhole() || (tCount.bThere && (!tCount.bRead || tCount.nItems == 12));
             },
             [](int nOk) { CHECK(nOk); });

    // An import over one that is here.
    EachRead("an import", [] { Fresh(Today()); },
             [] { return (int)ImportCharacter(g_sSave, g_sBackups, "Cora", {{"d2s", D2s("Cora", 9)}}, true); },
             [](int nResult) {
                 const bool bDone = nResult == (int)ImportResult::SavedAndKept;
                 Files tNow = Today();
                 if (bDone) {
                     tNow["Cora.d2s"] = D2s("Cora", 9);
                 }
                 CHECK((bDone || nResult == (int)ImportResult::Failed) && All(g_sSave) == tNow);
                 CHECK(!bDone || IsKept({{"Cora.d2s", D2s("Cora", 2)}}));
             });
    EachRead("an import without a yes", [] { Fresh(Today()); },
             [] { return (int)ImportCharacter(g_sSave, g_sBackups, "Cora", {{"d2s", D2s("Cora", 9)}}, false); },
             [](int nResult) {
                 CHECK((nResult == (int)ImportResult::Exists || nResult == (int)ImportResult::Failed) && All(g_sSave) == Today());
             });
}

// The mods' part: a mod is removed only when all of it is gone, and a line of moved.ini never claims too much.
void TestModReads() {
    const ModPlace tPlace{g_sRoot + "/data", g_sRoot + "/shared"};
    const std::string sMod = g_sRoot + "/shared/Mods/amod", sNote = g_sRoot + "/shared/Mods/lastsave.amod";
    const std::string sMoved = sMod + "/moved.ini";
    const auto Make = [&] {
        Fresh({});
        for (const char* sz : {"/data", "/data/Mods", "/data/Mods/amod", "/shared", "/shared/Mods", "/shared/Mods/amod", "/shared/Mods/amod/Save"}) {
            mkdir((g_sRoot + sz).c_str(), 0755);
        }
        Put(g_sRoot + "/data/Mods/amod/mod.ini", "Name=A mod\n");
        Put(sMod + "/state.ini", "Name=A mod\n");
        Put(sMod + "/Save/Bram.d2s", D2s("Bram", 1));
        Put(sMoved, "Bram=00000001 1 brought\n");
        Put(sNote, "note");
    };
    const auto AllGone = [&] { return !Is(sMod) && !Is(g_sRoot + "/data/Mods/amod") && !Is(sNote); };
    Make();
    CHECK(GameSaveDir(tPlace, "amod") == sMod + "/Save" && RemoveMod(tPlace, "amod") && AllGone());
    EachRead("removing a mod", Make, [&] { return (int)RemoveMod(tPlace, "amod"); }, [&](int nGone) { CHECK(!nGone || AllGone()); });

    Make();
    CHECK(ReadMoved(tPlace, "amod").size() == 1);
    const auto IsTrue = [&](bool bNew) { return !bNew || Get(sMoved).find("Bram=00000001 0") == 0; };
    EachRead("an import into a mod", Make,
             [&] { return (int)ImportIntoGame(tPlace, "amod", "Bram", {{"d2s", D2s("Bram", 9)}}, true, SaveLimits()); },
             [&](int nResult) {
                 const bool bNew = Get(sMod + "/Save/Bram.d2s") == D2s("Bram", 9);
                 CHECK(bNew == (nResult == (int)ImportResult::SavedAndKept) && IsTrue(bNew));
             });
    RequestedGame tGame = Game("amod");
    tGame.sSaveDir = sMod + "/Save";
    tGame.sBackupDir = sMod + "/Save backup";
    Backup tBackup;
    tBackup.asNames = {"Bram"};
    tBackup.aFiles = {{"Bram.d2s", D2s("Bram", 9)}};
    EachRead("a restore into a mod", Make,
             [&] { return (int)RestoreIntoGame(tPlace, tGame, OpenSaves(tGame.sSaveDir, "amod"), tBackup); },
             [&](int nResult) {
                 CHECK(OpenSaves(tGame.sSaveDir, "amod").IsWhole());
                 const bool bNew = Get(sMod + "/Save/Bram.d2s") == D2s("Bram", 9);
                 CHECK(bNew == (nResult == (int)RestoreResult::Done || nResult == (int)RestoreResult::Later) && IsTrue(bNew));
             });
}

// ---- a stash without access, a double, and the words after a restore ----

void TestNoAccess() {
    Backup t;
    CHECK(CheckBackup(BackupOf(Monday()), Game(), &t) == BackupFault::None);
    const auto Unread = [](const char* sz) { CHECK(chmod((g_sSave + "/" + sz).c_str(), 0) == 0); };
    // The file that was put aside, as it was.
    const auto Aside = [](const std::string& sData) {
        int nFound = 0;
        for (const std::string& s : Names(g_sSave)) {
            if (s.find("Unreadable") != std::string::npos) {
                chmod((g_sSave + "/" + s).c_str(), 0644);
                nFound += Get(g_sSave + "/" + s) == sData;
                unlink((g_sSave + "/" + s).c_str());
            }
        }
        return nFound == 1;
    };
    SetToday();
    Unread(kSoft);
    const Beside tBeside = Look(t);
    CHECK(tBeside.abStash[0] && tBeside.abNoAccess[0] && !tBeside.abNoAccess[1]);
    CHECK(Restore(t) == RestoreResult::Done && Aside(Stash(2)) && All(g_sSave) == Restored());
    SetToday();
    Unread(kHard);  // it is put away: the backup says there was none
    CHECK(Restore(t) == RestoreResult::Done && Aside(Stash(3, Kind::Hardcore)) && All(g_sSave) == Restored());
    // One that the backup does not change stays.
    Backup tSoft;
    CHECK(CheckBackup(BackupOf({{"Bram.d2s", D2s("Bram", 1)}, {kSoft, Stash(1)}}), Game(), &tSoft) == BackupFault::None);
    SetToday();
    Unread(kHard);
    CHECK(Restore(tSoft) == RestoreResult::Done && Is(g_sSave + "/" + kHard) && Get(g_sSave + "/" + kSoft) == Stash(1));
    // Killed at each step.
    for (int n = 0;; n++) {
        g_sFor = "no access, killed at " + std::to_string(n);
        SetToday();
        Unread(kSoft);
        g_eDo = Do::KillAfter;
        g_nAt = n;
        const bool bKilled = Run([&] { return (int)Restore(t); }) == -1;
        g_eDo = Do::Nothing;
        CHECK(OpenSaves(g_sSave, "").IsWhole());
        const bool bNew = Get(g_sSave + "/" + kSoft) == Stash(1);
        CHECK(bNew ? Aside(Stash(2)) && All(g_sSave) == Restored() : Is(g_sSave + "/BRAM.d2s"));
        if (!bNew) {
            chmod((g_sSave + "/" + kSoft).c_str(), 0644);
            CHECK(All(g_sSave) == Today());
        }
        if (!bKilled) {
            CHECK(bNew);
            break;
        }
    }
    g_sFor.clear();
}

void TestTwice() {
    Files t = Monday();
    t["BRAM.d2s"] = D2s("BRAM", 4);
    Fresh(t);
    std::string sZip;
    const BackupLabel tLabel = Game().tLabel;
    std::vector<std::string> asTwice;
    CHECK(!MakeBackup(g_sSave, kMaxBackup, &sZip, &tLabel, "", &asTwice) && sZip.empty());
    CHECK((asTwice == std::vector<std::string>{"BRAM", "Bram"}));
    const std::string sText = TwiceText(asTwice);
    CHECK(sText.find("BRAM and Bram") == 0 && sText.find("one by one") != std::string::npos);
    // One by one each comes alone, with its own files.
    CHECK(MakeBackup(g_sSave, kMaxBackup, &sZip, &tLabel, "BRAM", &asTwice) && sZip.find("Bram.d2s") == std::string::npos &&
          sZip.find("Bram.key") == std::string::npos);
    CHECK(MakeBackup(g_sSave, kMaxBackup, &sZip, &tLabel, "Bram", &asTwice) && sZip.find("BRAM.d2s") == std::string::npos &&
          sZip.find("Bram.key") != std::string::npos);
    // Only a small file is there twice: the character's own goes in.
    Backup tBackup;
    t = Monday();
    t["BRAM.key"] = "987654321";
    CHECK(CheckBackup(BackupOf(t), Game(), &tBackup) == BackupFault::None);
    Fresh({});
    CHECK(Restore(tBackup) == RestoreResult::Done && All(g_sSave) == Monday());
}

void TestResultWords() {
    Backup t;
    Beside tBeside;
    const auto Text = [&] { return RestoreResultText(RestoreResult::Done, t, tBeside); };
    t.asNames = {"Bram"};
    t.aeStash = {{StashThen::File, StashThen::Unknown}};
    CHECK(Text() == "The characters and the shared stash are back.");
    t.aeStash = {{StashThen::File, StashThen::None}};
    CHECK(Text() == "The characters and the shared stash are back.");
    tBeside.abStash = {{true, true}};
    CHECK(Text() == "The characters and the shared stash are back. There was no shared stash for hardcore characters then, so the one on "
                    "your phone was removed.");
    t.aeStash = {{StashThen::None, StashThen::Unknown}};
    CHECK(Text() == "The characters are back. There was no shared stash for softcore characters then, so the one on your phone was removed.");
    t.asNames.clear();
    t.aeStash = {{StashThen::File, StashThen::Unknown}};
    CHECK(Text() == "The shared stash is back.");

    // No place that the player can't reach.
    t.asNames = {"Bram"};
    t.aeStash = {{StashThen::File, StashThen::None}};
    tBeside.abNoAccess = {{true, false}};
    const RestoreWords tWords = AskRestore(t, tBeside, time(nullptr));
    std::string sAll = tWords.sWhole + tWords.sOnly;
    for (const std::string& s : tWords.asNotes) {
        sAll += s;
    }
    CHECK(sAll.find("Save backup") == std::string::npos && sAll.find("kept") == std::string::npos && sAll.find("copy") == std::string::npos);
    CHECK(sAll.find("The shared stash on your phone for softcore characters can’t be read.") != std::string::npos);
    CHECK(LossText(-1, StashCount()) == "characters that can’t be counted");
}

// A character may be called as the stash's files begin: only its own files go with it.
void TestSharedStash() {
    const char* const kName = "SharedStash";
    const Files tHis = {{"SharedStash.d2s", D2s(kName, 1)}, {"SharedStash.key", kKey}};
    Files t = tHis;
    t[kSoft] = Stash(1);
    const std::string sZip = BackupOf(t);
    Backup tBackup;
    CHECK(CheckBackup(sZip, Game(), &tBackup) == BackupFault::None && tBackup.asNames == std::vector<std::string>{kName});
    Fresh({{"SharedStash.d2s", D2s(kName, 2)}, {"SharedStash.map", ""}, {kSoft, Stash(2)}, {kHard, Stash(3, Kind::Hardcore)}});
    const StashFile::Lock tLock(g_sSave, "");
    struct stat tBefore, tAfter;
    CHECK(tLock.IsHeld() && stat((g_sSave + "/" + kLock).c_str(), &tBefore) == 0);
    const auto SameLock = [&] { return stat((g_sSave + "/" + kLock).c_str(), &tAfter) == 0 && tAfter.st_ino == tBefore.st_ino; };
    CHECK(ImportCharacter(g_sSave, g_sBackups, kName, {{"d2s", D2s(kName, 3)}}, true) == ImportResult::SavedAndKept);
    CHECK(All(g_sSave) == (Files{{"SharedStash.d2s", D2s(kName, 3)}, {kSoft, Stash(2)}, {kHard, Stash(3, Kind::Hardcore)}}));
    CHECK(SameLock() && IsKept({{"SharedStash.d2s", D2s(kName, 2)}, {"SharedStash.map", ""}}));
    CHECK(Restore(tBackup) == RestoreResult::Done && SameLock());
    t[kHard] = Stash(3, Kind::Hardcore);
    CHECK(All(g_sSave) == t);
    std::string sOne;
    const BackupLabel tLabel = Game().tLabel;
    CHECK(MakeBackup(g_sSave, kMaxBackup, &sOne, &tLabel, kName) && sOne.find("d2pstash") == std::string::npos &&
          sOne.find("lock") == std::string::npos);
}

// ---- the last save first ----

void TestRecoveryFirst() {
    LeavePending();
    CHECK(OpenSaves(g_sSave, "").IsWhole() && Kept().empty());
    CHECK(Names(g_sRoot) == std::vector<std::string>{"Save"});
    CHECK(All(g_sSave) == (Files{{"Bram.d2s", D2s("Bram", 2)}, {kSoft, Stash(2)}}));

    // An import finishes it before it looks at what it replaces.
    LeavePending();
    CHECK(ImportCharacter(g_sSave, g_sBackups, "Bram", {{"d2s", D2s("Bram", 9)}}, true) == ImportResult::SavedAndKept);
    CHECK(All(g_sSave) == (Files{{"Bram.d2s", D2s("Bram", 9)}, {kSoft, Stash(2)}}) && IsKept({{"Bram.d2s", D2s("Bram", 2)}}));

    // Changed outside: the files stay, and it is told once.
    LeavePending(true);
    CHECK(OpenSaves(g_sSave, "").IsWhole());
    CHECK(OpenSaves(g_sSave, "").IsWhole());
    CHECK(Get(g_sSave + "/Bram.d2s") == D2s("Bram", 7) && Get(g_sSave + "/" + kSoft) == Stash(7));
    CHECK(Kept() == std::vector<std::string>{"Bram"});
    CHECK(Forget() && Kept().empty() && Names(g_sRoot) == std::vector<std::string>{"Save"});
    CHECK(OpenSaves(g_sSave, "").IsWhole() && Kept().empty());
    // Killed at any step of it: it is told all the same, and once.
    for (const Do eDo : {Do::KillBefore, Do::KillAfter}) {
        for (int n = 0;; n++) {
            g_sFor = "set aside, killed at " + std::to_string(n) + ", way " + std::to_string((int)eDo);
            LeavePending(true);
            g_eDo = eDo;
            g_nAt = n;
            const bool bKilled = Run([] { return OpenSaves(g_sSave, "").IsWhole() ? 0 : 1; }) == -1;
            g_eDo = Do::Nothing;
            CHECK(OpenSaves(g_sSave, "").IsWhole() && OpenSaves(g_sSave, "").IsWhole());
            const std::vector<std::string> as = Kept();
            CHECK(as.size() == 1 && (as[0].empty() || as[0] == "Bram"));
            CHECK(Forget() && OpenSaves(g_sSave, "").IsWhole() && Kept().empty());
            if (!bKilled) {
                CHECK(n > 3);
                break;
            }
        }
    }
    g_sFor.clear();

    // No space: this kind waits, the other does not. An old character of the waiting kind is not replaced either.
    LeavePending();
    Put(g_sSave + "/Hugo.d2s", D2s("Hugo", 1));
    const Files tBefore = All(g_sSave);
    g_bFull = true;
    {
        const OpenSaves tSaves(g_sSave, "");
        CHECK(!tSaves.IsWhole(Kind::Softcore) && tSaves.IsWhole(Kind::Hardcore) && !tSaves.IsWhole());
        CHECK(!tSaves.IsTooNew() && tSaves.Error() == ENOSPC);
    }
    CHECK(ImportCharacter(g_sSave, g_sBackups, "Hugo", {{"d2s", D2s("Hugo", 2)}}, true) == ImportResult::NoSpace);
    g_bFull = false;
    CHECK(All(g_sSave) == tBefore);

    // Of a newer D2Pocket.
    std::string sNewer = Get(g_sSave + "/" + kPending);
    sNewer[8] = 2;
    Set(&sNewer, sNewer.size() - 4, Crc32(0, sNewer.data(), sNewer.size() - 4), 4);
    Put(g_sSave + "/" + kPending, sNewer);
    {
        const OpenSaves tSaves(g_sSave, "");
        CHECK(!tSaves.IsWhole(Kind::Softcore) && tSaves.IsWhole(Kind::Hardcore) && tSaves.IsTooNew());
    }
    const Files tNewer = All(g_sSave);
    CHECK(ImportCharacter(g_sSave, g_sBackups, "Ezra", {{"d2s", D2s("Ezra", 1)}}, false) == ImportResult::Failed);
    CHECK(ImportCharacter(g_sSave, g_sBackups, "Hugo", {{"d2s", D2s("Hugo", 2, true)}}, true) == ImportResult::Failed);
    CHECK(All(g_sSave) == tNewer && !Is(g_sBackups));
    CHECK(ImportCharacter(g_sSave, g_sBackups, "Dora", {{"d2s", D2s("Dora", 1, true)}}, false) == ImportResult::Saved);

    // A folder that is not there is not made.
    RemoveTree(g_sSave);
    CHECK(OpenSaves(g_sSave, "").IsWhole() && !Is(g_sSave));
}

void TestCount() {
    Fresh({{kSoft, Stash(1)}, {kHard, Stash(1, Kind::Hardcore)}});
    StashCount t = CountStash(OpenSaves(g_sSave, ""));
    CHECK(t.bThere && t.bRead && t.nItems == 12 && t.nGold == 202);
    Put(g_sSave + "/" + kHard, "damaged");
    t = CountStash(OpenSaves(g_sSave, ""));
    CHECK(t.bThere && !t.bRead && HasStash(g_sSave));
    Fresh({});
    t = CountStash(OpenSaves(g_sSave, ""));
    CHECK(!t.bThere && t.bRead && t.nItems == 0 && !HasStash(g_sSave));
}

void TestWords() {
    CHECK(PcSizeText(8192).empty());
    CHECK(PcSizeText(8193) == "Too large for a PC: 8,193 bytes, the original opens up to 8,192. Moving items to the shared stash makes it smaller.");
    CHECK(PcSizeText(9766).find("9,766 bytes") != std::string::npos);
    CHECK(SaveKeptText("Bram").find("The last save of Bram could not be completed, because") == 0);
    CHECK(SaveKeptText("").find("The last save could not be completed, because") == 0);

    struct tm tDay = {};
    tDay.tm_year = 126;
    tDay.tm_mon = 11;
    tDay.tm_mday = 24;  // a Thursday
    tDay.tm_hour = 23;
    tDay.tm_isdst = -1;
    const time_t nNow = mktime(&tDay);
    const auto Dos = [](uint32_t nYear, uint32_t nMonth, uint32_t nDay) { return ((nYear - 1980) << 9 | nMonth << 5 | nDay) << 16 | 14 << 11 | 5 << 5; };
    Backup t;
    t.aeStash[0] = StashThen::File;
    t.nTime = Dos(2026, 12, 21);
    Beside tBeside;
    tBeside.abStash[0] = true;
    RestoreWords tWords = AskRestore(t, tBeside, nNow);
    CHECK(tWords.asNotes.empty());
    CHECK(tWords.sWhole == "The characters in this backup and the shared stash are as on Monday. What you put into the shared stash since "
                           "Monday is replaced.");
    CHECK(tWords.sOnly == "The shared stash stays as it is now. Items you moved between a character and the shared stash since Monday may "
                          "then exist twice or be missing.");
    for (const auto& tCase : std::vector<std::pair<uint32_t, std::string>>{{Dos(2026, 12, 24), "are as at 14:05 today."},
                                                                           {Dos(2026, 12, 18), "are as on Friday."},
                                                                           {Dos(2026, 12, 17), "are as on 17 December 2026."},
                                                                           {Dos(2026, 12, 25), "are as on 25 December 2026."},
                                                                           {0, "are as on the day of the backup."}}) {
        g_sFor = tCase.second;
        t.nTime = tCase.first;
        CHECK(AskRestore(t, tBeside, nNow).sWhole.find(tCase.second) != std::string::npos);
    }
    g_sFor.clear();
    t.aeStash[1] = StashThen::None;
    t.asLeftOut = {"Hugo", "Zann"};
    tBeside.abStash[1] = true;
    tBeside.asNewer = {"Cora"};
    tBeside.asLeftOut = {"HUGO"};
    tWords = AskRestore(t, tBeside, nNow);
    CHECK(tWords.asNotes.size() == 4);
    CHECK(tWords.asNotes[0].find("no shared stash for hardcore characters") != std::string::npos);
    CHECK(tWords.asNotes[1] == "Cora is newer than this backup and stays as is. Items that Cora took from the shared stash may then exist "
                               "twice, and items Cora put there may be missing.");
    CHECK(tWords.asNotes[2].find("HUGO can’t be read in this backup, so the one on your phone stays") == 0);
    CHECK(tWords.asNotes[3] == "Zann can’t be read in this backup and is left out.");

    StashCount tStash;
    CHECK(LossText(0, tStash).empty() && LossText(1, tStash) == "1 character" && LossText(3, tStash) == "3 characters");
    tStash.bThere = true;
    tStash.nItems = 212;
    CHECK(LossText(3, tStash) == "3 characters and a shared stash with 212 items" && LossText(0, tStash) == "a shared stash with 212 items");
    tStash.nItems = 0;
    tStash.nGold = 5000;
    CHECK(LossText(0, tStash) == "a shared stash with 5,000 gold");
    tStash.bRead = false;
    CHECK(LossText(2, tStash) == "2 characters and a shared stash");
}

}  // namespace

// "part I N" runs every Nth of them from the Ith on, so that the slow ones can run side by side; without words all of them.
void (*const kTests[])() = {
    TestRecoveryFirst,
    TestWhole,
    TestKinds,
    TestHostile,
    TestSharedStash,
    TestNotNow,
    TestSetAside,
    TestNotOurs,
    TestTakenBack,
    TestPutMeanwhile,
    TestSpellings,
    TestImportCut,
    TestImportBetween,
    TestNoteForGood,
    TestBackAfterKept,
    TestSeveral,
    TestForGood,
    [] { TestKilled(Do::KillBefore); },
    [] { TestKilled(Do::KillHalf); },
    [] { TestKilled(Do::KillAfter); },
    TestNextStartKilled,
    [] { TestFails(ENOSPC, Do::Fail); },
    [] { TestFails(ENOSPC, Do::FailOn); },
    [] { TestFails(EIO, Do::Fail); },
    [] { TestFails(EIO, Do::FailOn); },
    TestReads,
    TestModReads,
    TestNoAccess,
    TestTwice,
    TestResultWords,
    TestCount,
    TestWords,
};

int main(int argc, char** argv) {
    const bool bPart = argc == 4 && !strcmp(argv[1], "part");
    const size_t nPart = bPart ? strtoul(argv[2], nullptr, 10) : 0, nParts = bPart ? strtoul(argv[3], nullptr, 10) : 1;
    if ((argc != 1 && !bPart) || nPart >= nParts) {
        fprintf(stderr, "d2_restore_test [part I N]\n");
        return 2;
    }
    char szRoot[] = "/tmp/d2_restore_test.XXXXXX";
    if (!mkdtemp(szRoot)) {
        perror("mkdtemp");
        return 1;
    }
    g_sRoot = szRoot;
    g_sSave = g_sRoot + "/Save";
    g_sBackups = g_sRoot + "/Save backup";
    g_sStage = g_sSave + " restore";
    for (size_t n = nPart; n < std::size(kTests); n += nParts) {
        kTests[n]();
    }
    RemoveTree(g_sRoot);
    printf("%d checks, %d failures\n", g_nChecks, g_nFailures);
    return g_nFailures != 0;
}

#else
int main() { return 0; }
#endif
