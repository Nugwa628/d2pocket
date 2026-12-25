// A backup restored as a whole (RestoreBackup and FinishRestore in PhoneSetupSaves.cpp) and what the setup finishes first
// (OpenSaves). Each write, sync, rename, delete and new folder goes through the functions here, which count it, and can make it
// fail or end the process at it.
//
//   ninja -C <modern build> d2_restore_test && <modern build>/d2_restore_test
#if !defined(_WIN32) && D2_BACKEND_POSIX

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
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
    if (!bOk && ++g_nFailures <= 40) {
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

}  // namespace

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
    return (int)Step([=] { return syscall(SYS_renameat2, AT_FDCWD, szOld, AT_FDCWD, szNew, 0); });
}
extern "C" int renameat(int nOld, const char* szOld, int nNew, const char* szNew) noexcept {
    return (int)Step([=] { return syscall(SYS_renameat2, nOld, szOld, nNew, szNew, 0); });
}
extern "C" int unlink(const char* szPath) noexcept {
    return (int)Step([=] { return syscall(SYS_unlinkat, AT_FDCWD, szPath, 0); });
}
extern "C" int unlinkat(int nDir, const char* szPath, int nFlags) noexcept {
    return (int)Step([=] { return syscall(SYS_unlinkat, nDir, szPath, nFlags); });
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

std::string g_sRoot, g_sSave, g_sBackups, g_sStage;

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
    const Beside tBeside = LookBeside(g_sSave, t);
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
    CHECK(LookBeside(g_sSave, t).asNewer == std::vector<std::string>{"Cora"});  // not Dora: nothing of hers changes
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
    const Beside tBeside = LookBeside(g_sSave, t);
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
        g_nCalls = 0;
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
    CHECK(!Is(g_sStage) && Is(g_sSave + "/" + kLock));
    CHECK(!Warns(bNew ? "Bram" : "BRAM") && !Warns("Dora", Kind::Hardcore) && !Warns("Cora"));
    return bNew;
}

void TestCut() {
    Backup t;
    CHECK(CheckBackup(BackupOf(Monday()), Game(), &t) == BackupFault::None);
    const Backup& tBackup = t;
    SetToday();
    const auto DoIt = [&] {
        const int n = (int)Restore(tBackup);
        return n;
    };
    g_nCalls = 0;
    CHECK(DoIt() == (int)RestoreResult::Done);
    const int nSteps = g_nCalls;
    CHECK(nSteps > 40);
    int nOld = 0, nNew = 0;
    for (const Do eDo : {Do::KillBefore, Do::KillHalf, Do::KillAfter}) {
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
    }
    CHECK(nOld > 0 && nNew > 0);

    // The next start is killed too, at each of its steps.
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

    // A call that fails: once, or from there on. The answer is true, and the next start makes it whole.
    for (const int nError : {ENOSPC, EIO}) {
        for (const Do eDo : {Do::Fail, Do::FailOn}) {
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
        }
    }
    g_sFor.clear();
}

// While the list can't be finished nobody may load, make or delete, and nothing is touched.
void TestNotNow() {
    Backup t;
    CHECK(CheckBackup(BackupOf(Monday()), Game(), &t) == BackupFault::None);
    for (const char* szList : {"", "Version=1\nPut=../x\nSum=00000000\n", "Version=2\nSum=5afa8b4a\n"}) {
        SetToday();
        mkdir(g_sStage.c_str(), 0755);
        Put(g_sStage + "/list", szList);
        {
            const OpenSaves tSaves(g_sSave, "");
            CHECK(!tSaves.IsWhole() && !tSaves.IsWhole(Kind::Softcore) && !tSaves.IsWhole(Kind::Hardcore) && tSaves.Error() != 0);
            CHECK(RestoreBackup(tSaves, g_sBackups, t) == RestoreResult::Failed);
        }
        CHECK(ImportCharacter(g_sSave, g_sBackups, "Ezra", {{"d2s", D2s("Ezra", 1)}}, false) == ImportResult::Failed);
        CHECK(All(g_sSave) == Today() && Is(g_sStage + "/list"));
    }
    // A leftover without a list is nothing.
    SetToday();
    mkdir(g_sStage.c_str(), 0755);
    Put(g_sStage + "/Bram.d2s", D2s("Bram", 1));
    CHECK(OpenSaves(g_sSave, "").IsWhole() && !Is(g_sStage) && All(g_sSave) == Today());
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

void TestRecoveryFirst() {
    LeavePending();
    CHECK(OpenSaves(g_sSave, "").IsWhole() && KeptSaves(g_sSave).empty());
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
    CHECK(KeptSaves(g_sSave) == std::vector<std::string>{"Bram"});
    CHECK(ForgetKeptSaves(g_sSave) && KeptSaves(g_sSave).empty() && Names(g_sRoot) == std::vector<std::string>{"Save"});
    CHECK(OpenSaves(g_sSave, "").IsWhole() && KeptSaves(g_sSave).empty());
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
            const std::vector<std::string> as = KeptSaves(g_sSave);
            CHECK(as.size() == 1 && (as[0].empty() || as[0] == "Bram"));
            CHECK(ForgetKeptSaves(g_sSave) && OpenSaves(g_sSave, "").IsWhole() && KeptSaves(g_sSave).empty());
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
                           "Monday is replaced; the old one is kept.");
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

int main() {
    char szRoot[] = "/tmp/d2_restore_test.XXXXXX";
    if (!mkdtemp(szRoot)) {
        perror("mkdtemp");
        return 1;
    }
    g_sRoot = szRoot;
    g_sSave = g_sRoot + "/Save";
    g_sBackups = g_sRoot + "/Save backup";
    g_sStage = g_sSave + " restore";
    TestRecoveryFirst();
    TestWhole();
    TestKinds();
    TestHostile();
    TestSharedStash();
    TestNotNow();
    TestCut();
    TestCount();
    TestWords();
    RemoveTree(g_sRoot);
    printf("%d checks, %d failures\n", g_nChecks, g_nFailures);
    return g_nFailures != 0;
}

#else
int main() { return 0; }
#endif
