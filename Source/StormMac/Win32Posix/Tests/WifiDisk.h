// Wi-Fi play, for the tests of the files: every write, sync, rename and delete below one folder is a step, which can fail or end
// the process. Included by one file of a program. After a kill the next process sees what was written; a power cut, also one after
// several kills, leaves for certain only what was synced. Of the rest any page may be on the disk. After a failed sync the pages count
// as written for the system, as on Linux: a later sync alone doesn't bring them.
#pragma once

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <sys/wait.h>
#include <unistd.h>

#include <algorithm>
#include <functional>
#include <map>
#include <mutex>
#include <set>
#include <string>
#include <vector>

namespace Disk {

// Fail: one step. FailOn: from there on all that need room. FailAll: all from there on. KillHalf: a write has done half. Power: after the step; what wasn't synced is as before. PowerNames: names are on the disk, bytes not.
// PowerMix: of names and pages some are, others each time.
enum class Do { Nothing, Fail, FailOn, FailAll, KillBefore, KillHalf, KillAfter, Power, PowerNames, PowerMix };
constexpr Do kKills[] = {Do::KillBefore, Do::KillHalf, Do::KillAfter, Do::Power, Do::PowerNames, Do::PowerMix};
constexpr Do kPlainKills[] = {Do::KillBefore, Do::KillHalf, Do::KillAfter};
constexpr Do kCuts[] = {Do::Power, Do::PowerNames, Do::PowerMix};
constexpr size_t kPage = 4096;
constexpr size_t kMostGet = 256 << 20;

struct State {
    std::string sRoot;
    Do eDo = Do::Nothing;
    int nAt = -1, nSteps = 0, nError = ENOSPC;
    Do eThen = Do::Nothing;  // set after Arm: in place of eDo from step nThen on, as a kill some steps after a failure
    int nThen = -1;
    bool bWatch = false, bDead = false;
    std::string sFrom;  // FailAllFrom: not reached yet
    std::string sPart;  // FailPart
    std::vector<std::string> aLog;
    std::recursive_mutex tLock;
    std::map<ino_t, std::string> tBytes;                         // what is synced of each file
    std::map<std::string, std::map<std::string, ino_t>> tNames;  // and of each folder
    std::map<ino_t, std::set<size_t>> tDirty;                    // the pages that a sync would write
    std::function<void(int)> fnBeforeRead;                       // with the file it is about to read
    std::function<void(const std::string&)> fnBeforeStep;        // on the thread of the step, with what it touches
    uint32_t nSeed = 1;                                          // for PowerMix
};
inline State& The() {
    static State* s_p = new State;
    return *s_p;
}

inline int RawOpen(const std::string& s, int nFlags, mode_t nMode = 0644) {
    return (int)syscall(SYS_openat, AT_FDCWD, s.c_str(), nFlags | O_CLOEXEC, nMode);
}
inline std::string Get(const std::string& sPath) {
    std::string s;
    const int nFd = RawOpen(sPath, O_RDONLY);
    char aBuffer[65536];
    for (long n; nFd >= 0 && (n = syscall(SYS_read, nFd, aBuffer, sizeof(aBuffer))) > 0;) {
        s.append(aBuffer, (size_t)n);
        if (s.size() > kMostGet) {
            fprintf(stderr, "%s is too large for the model of the disk\n", sPath.c_str());
            abort();
        }
    }
    syscall(SYS_close, nFd);
    return s;
}
// A file that is about to go keeps its number, or a new one could get it while the disk still has the old one under its name.
inline std::string OldDir() { return The().sRoot + ".old"; }
inline void Remember(const char* szPath) {
    struct stat tStat;
    if (fstatat(AT_FDCWD, szPath, &tStat, AT_SYMLINK_NOFOLLOW) == 0) {
        mkdir(OldDir().c_str(), 0755);
        (void)!linkat(AT_FDCWD, szPath, AT_FDCWD, (OldDir() + "/" + std::to_string(tStat.st_ino)).c_str(), 0);
    }
}
inline void Remove(const std::string& sPath) { syscall(SYS_unlinkat, AT_FDCWD, sPath.c_str(), 0); }
// A new file each time: ext4 waits for the disk when one that was cut to nothing is closed.
inline void Put(const std::string& sPath, const std::string& sData) {
    Remove(sPath);
    const int nFd = RawOpen(sPath, O_WRONLY | O_CREAT | O_EXCL);
    for (size_t i = 0; i < sData.size();) {
        const long n = syscall(SYS_write, nFd, sData.data() + i, sData.size() - i);
        if (n <= 0) {
            abort();
        }
        i += (size_t)n;
    }
    syscall(SYS_close, nFd);
}

inline std::map<std::string, ino_t> NamesIn(const std::string& sDir, std::vector<std::string>* paDirs = nullptr) {
    std::map<std::string, ino_t> t;
    DIR* pDir = opendir(sDir.c_str());
    while (const dirent* p = pDir ? readdir(pDir) : nullptr) {
        const std::string s = p->d_name;
        if (s == "." || s == "..") {
            continue;
        }
        if (p->d_type == DT_DIR) {
            if (paDirs) {
                paDirs->push_back(sDir + "/" + s);
            }
        } else {
            t[s] = p->d_ino;
        }
    }
    if (pDir) {
        closedir(pDir);
    }
    return t;
}
inline std::vector<std::string> DirsIn(const std::string& sRoot) {
    std::vector<std::string> a = {sRoot};
    for (size_t i = 0; i < a.size(); i++) {
        std::vector<std::string> aMore;
        (void)NamesIn(a[i], &aMore);
        a.insert(a.end(), aMore.begin(), aMore.end());
    }
    return a;
}

// Every file below the root with its bytes, by its path from there.
using Files = std::map<std::string, std::string>;
inline Files All() {
    Files t;
    const std::string& sRoot = The().sRoot;
    for (const std::string& sDir : DirsIn(sRoot)) {
        for (const auto& f : NamesIn(sDir)) {
            const std::string sPath = sDir + "/" + f.first;
            t[sPath.substr(sRoot.size() + 1)] = Get(sPath);
        }
    }
    return t;
}
inline void SetAll(const Files& t) {
    const std::string& sRoot = The().sRoot;
    for (const auto& f : All()) {
        Remove(sRoot + "/" + f.first);
    }
    for (const auto& f : t) {
        Put(sRoot + "/" + f.first, f.second);
    }
}

inline void Forget() {
    for (const auto& f : NamesIn(OldDir())) {
        Remove(OldDir() + "/" + f.first);
    }
}

inline uint32_t Random(uint32_t n) {
    uint32_t& x = The().nSeed;
    x = x * 1664525 + 1013904223;
    return (x >> 8) % n;
}

// What a killed process knew of the disk, for the next one.
inline std::string SureFile() { return The().sRoot + ".sure"; }
inline void PutSure() {
    const State& t = The();
    std::string s;
    const auto Number = [&](uint64_t n) { s.append((const char*)&n, sizeof(n)); };
    const auto Text = [&](const std::string& sText) { Number(sText.size()), s += sText; };
    Number(t.tBytes.size());
    for (const auto& f : t.tBytes) {
        Number(f.first), Text(f.second);
    }
    Number(t.tNames.size());
    for (const auto& d : t.tNames) {
        Text(d.first), Number(d.second.size());
        for (const auto& f : d.second) {
            Text(f.first), Number(f.second);
        }
    }
    Number(t.tDirty.size());
    for (const auto& f : t.tDirty) {
        Number(f.first), Number(f.second.size());
        for (const size_t n : f.second) {
            Number(n);
        }
    }
    Put(SureFile(), s);
}
inline void GetSure() {
    State& t = The();
    const std::string s = Get(SureFile());
    size_t nAt = 0;
    const auto Number = [&]() -> uint64_t {
        uint64_t n;
        if (nAt + sizeof(n) > s.size()) {
            abort();
        }
        memcpy(&n, s.data() + nAt, sizeof(n));
        nAt += sizeof(n);
        return n;
    };
    const auto Text = [&] {
        const size_t n = Number();
        nAt += n;
        return s.substr(nAt - n, n);
    };
    for (uint64_t n = Number(); n; n--) {
        const ino_t nFile = Number();
        t.tBytes[nFile] = Text();
    }
    for (uint64_t n = Number(); n; n--) {
        auto& tDir = t.tNames[Text()];
        for (uint64_t i = Number(); i; i--) {
            const std::string sName = Text();
            tDir[sName] = Number();
        }
    }
    for (uint64_t n = Number(); n; n--) {
        auto& tPages = t.tDirty[Number()];
        for (uint64_t i = Number(); i; i--) {
            tPages.insert(Number());
        }
    }
}

// From here on steps count. All that is there now is on the disk; bGoOn: only what the process before, which was killed, had synced.
inline void Arm(Do eDo, int nAt, int nError = ENOSPC, bool bGoOn = false) {
    State& t = The();
    const std::lock_guard<std::recursive_mutex> tGuard(t.tLock);
    t.eDo = eDo;
    t.nAt = nAt;
    t.nError = nError;
    t.eThen = Do::Nothing;
    t.sFrom.clear();
    t.sPart.clear();
    t.nSteps = 0;
    t.aLog.clear();
    t.tBytes.clear();
    t.tNames.clear();
    t.tDirty.clear();
    if (bGoOn) {
        GetSure();
    } else {
        Forget();
    }
    for (const std::string& sDir : bGoOn ? std::vector<std::string>() : DirsIn(t.sRoot)) {
        t.tNames[sDir] = NamesIn(sDir);
        for (const auto& f : t.tNames[sDir]) {
            t.tBytes[f.second] = Get(sDir + "/" + f.first);
        }
    }
    t.bWatch = true;
}
// All fail from the first step on a file with sPart in its name. Not by count: another thread may still be at its last steps.
inline void FailAllFrom(const std::string& sPart, int nError) {
    const std::lock_guard<std::recursive_mutex> tGuard(The().tLock);
    Arm(Do::Nothing, -1, nError);
    The().sFrom = sPart;
}
// Every step with sPart in its name fails, as when only that folder is full.
inline void FailPart(const std::string& sPart, int nError) {
    const std::lock_guard<std::recursive_mutex> tGuard(The().tLock);
    Arm(Do::Nothing, -1, nError);
    The().sPart = sPart;
}
inline void BeforeStep(std::function<void(const std::string&)> fn) {
    const std::lock_guard<std::recursive_mutex> tGuard(The().tLock);
    The().fnBeforeStep = std::move(fn);
}
inline int Disarm() {
    The().bWatch = false;
    return The().nSteps;
}

// A file after a cut: of what wasn't synced nothing, or any page.
inline std::string Left(ino_t nFile, const std::string& sNow, bool bMix) {
    std::string s = The().tBytes[nFile];
    if (!bMix || s == sNow) {
        return s;
    }
    if (Random(2)) {
        s.resize(sNow.size());
    }
    for (size_t i = 0; i < s.size() && i < sNow.size(); i += kPage) {
        if (Random(2)) {
            s.replace(i, kPage, sNow, i, std::min(kPage, s.size() - i));
        }
    }
    return s;
}

// Puts what a power cut leaves in place of what is there.
inline void CutPower(Do eDo) {
    State& t = The();
    std::map<std::string, std::string> tLeft;
    for (const std::string& sDir : DirsIn(t.sRoot)) {
        const auto tNow = NamesIn(sDir);
        std::map<ino_t, std::string> tBytesNow;
        for (const auto& f : tNow) {
            tBytesNow[f.second] = Get(sDir + "/" + f.first);
        }
        const bool bMix = eDo == Do::PowerMix;
        for (const auto& f : eDo == Do::PowerNames || (bMix && Random(2)) ? tNow : t.tNames[sDir]) {
            const auto it = tBytesNow.find(f.second);  // one that was deleted or replaced has only what was synced
            tLeft[sDir + "/" + f.first] = Left(f.second, it == tBytesNow.end() ? t.tBytes[f.second] : it->second, bMix);
        }
        for (const auto& f : tNow) {
            Remove(sDir + "/" + f.first);
        }
    }
    for (const auto& f : tLeft) {
        Put(f.first, f.second);
    }
}

[[noreturn]] inline void Die() {
    State& t = The();
    if (t.bWatch && t.eDo != Do::Power && t.eDo != Do::PowerNames && t.eDo != Do::PowerMix) {
        PutSure();
    }
    t.bDead = true;
    for (;;) {
        syscall(SYS_kill, (pid_t)syscall(SYS_getpid), SIGKILL);
    }
}

inline std::string PathOfFd(int nFd) {
    const int nError = errno;
    char aPath[PATH_MAX];
    const ssize_t n = readlink(("/proc/self/fd/" + std::to_string(nFd)).c_str(), aPath, sizeof(aPath));
    errno = nError;
    return n > 0 ? std::string(aPath, (size_t)n) : std::string();
}
inline bool IsOurs(const std::string& sPath) {
    const State& t = The();
    return t.bWatch && sPath.compare(0, t.sRoot.size() + 1, t.sRoot + "/") == 0;
}
inline std::string Short(const std::string& sPath) { return sPath.substr(The().sRoot.size() + (sPath.size() > The().sRoot.size())); }

// One step that is not a file's, as a message sent to the other process. False: it fails.
inline long Step(const std::string& sWhat, bool bNeedsRoom, const std::function<long()>& fnCall, const std::function<void()>& fnHalf = nullptr,
                 const std::function<void()>& fnFail = nullptr) {
    State& t = The();
    const std::lock_guard<std::recursive_mutex> tGuard(t.tLock);
    if (t.fnBeforeStep) {
        t.fnBeforeStep(sWhat);
    }
    const int nStep = t.nSteps++;
    if (!t.sFrom.empty() && sWhat.find(t.sFrom) != std::string::npos) {
        t.sFrom.clear();
        t.eDo = Do::FailAll;
        t.nAt = nStep;
    }
    if (!t.sPart.empty() && sWhat.find(t.sPart) != std::string::npos) {
        errno = t.nError;
        return -1;
    }
    if (t.eThen != Do::Nothing && nStep == t.nThen) {
        t.eDo = t.eThen;
        t.nAt = t.nThen;
    }
    if (t.eDo == Do::FailOn && nStep >= t.nAt && bNeedsRoom) {
        errno = t.nError;
        return -1;
    }
    if (t.eDo == Do::FailAll && nStep >= t.nAt) {
        errno = t.nError;
        return -1;
    }
    if (nStep != t.nAt || t.eDo == Do::Nothing || t.eDo == Do::FailOn) {
        const long n = fnCall();
        t.aLog.push_back(sWhat);
        return n;
    }
    switch (t.eDo) {
    case Do::Fail:
        if (fnFail) {
            fnFail();
        }
        errno = t.nError;
        return -1;
    case Do::KillHalf:
        if (fnHalf) {
            fnHalf();
        }
        break;
    case Do::KillAfter:
        (void)fnCall();
        break;
    case Do::Power:
    case Do::PowerNames:
    case Do::PowerMix:
        (void)fnCall();
        CutPower(t.eDo);
        break;
    default:
        break;
    }
    Die();
}

// Runs fnRun in a process of its own that ends at step nAt. False: it came to its end before, with *pnExit. bGoOn: as Arm's, after a
// kill without a cut.
inline bool RunAndKill(Do eDo, int nAt, const std::function<int()>& fnRun, int* pnExit = nullptr, bool bGoOn = false) {
    fflush(nullptr);
    Random(2);
    const pid_t nPid = fork();
    if (nPid == 0) {
        Arm(eDo, nAt, ENOSPC, bGoOn);
        const int nExit = fnRun();
        _exit(nExit);
    }
    int nStatus = 0;
    while (waitpid(nPid, &nStatus, 0) < 0 && errno == EINTR) {
    }
    if (pnExit) {
        *pnExit = WIFEXITED(nStatus) ? WEXITSTATUS(nStatus) : -1;
    }
    return WIFSIGNALED(nStatus) && WTERMSIG(nStatus) == SIGKILL;
}

// Runs fnRun, and cuts the power when it says 0. False: it said something else.
inline bool RunAndCut(const std::function<int()>& fnRun, Do eCut = Do::Power, bool bGoOn = false) {
    return RunAndKill(Do::Nothing, 0, [&]() -> int {
        if (fnRun() == 0) {
            CutPower(eCut);
            Die();
        }
        return 1;
    }, nullptr, bGoOn);
}

// An empty root of its own below the current folder, with these folders in it.
inline void Begin(const char* szName, const std::vector<std::string>& aFolders) {
    char szHere[PATH_MAX];
    if (!getcwd(szHere, sizeof(szHere))) {
        abort();
    }
    The().sRoot = std::string(szHere) + "/" + szName + "-" + std::to_string(getpid());
    mkdir(The().sRoot.c_str(), 0755);
    for (const std::string& s : aFolders) {
        mkdir((The().sRoot + "/" + s).c_str(), 0755);
    }
}
inline void End() {
    const std::vector<std::string> aDirs = DirsIn(The().sRoot);
    SetAll({});
    Remove(SureFile());
    Forget();
    rmdir(OldDir().c_str());
    for (auto it = aDirs.rbegin(); it != aDirs.rend(); ++it) {
        rmdir(it->c_str());
    }
}

}  // namespace Disk

extern "C" int open(const char* szPath, int nFlags, ...) {
    va_list tArgs;
    va_start(tArgs, nFlags);
    const mode_t nMode = nFlags & O_CREAT ? va_arg(tArgs, mode_t) : 0;
    va_end(tArgs);
    const auto Open = [=]() -> long { return syscall(SYS_openat, AT_FDCWD, szPath, nFlags, nMode); };
    if (!(nFlags & (O_CREAT | O_TRUNC)) || !Disk::IsOurs(szPath)) {
        return (int)Open();
    }
    return (int)Disk::Step("open " + Disk::Short(szPath), true, [=]() -> long {
        struct stat tStat;
        const bool bNew = fstatat(AT_FDCWD, szPath, &tStat, AT_SYMLINK_NOFOLLOW) != 0;
        const long nFd = Open();
        if (nFd >= 0 && bNew && syscall(SYS_fstat, (int)nFd, &tStat) == 0) {
            Disk::The().tBytes[tStat.st_ino].clear();
            Disk::The().tDirty.erase(tStat.st_ino);
        }
        return nFd;
    });
}
namespace Disk {
inline ino_t FileOf(int nFd) {
    struct stat tStat;
    return syscall(SYS_fstat, nFd, &tStat) == 0 ? tStat.st_ino : 0;
}
inline long Dirty(int nFd, off_t nAt, long nDone) {
    for (off_t n = nAt / (off_t)kPage; nDone > 0 && n <= (nAt + nDone - 1) / (off_t)kPage; n++) {
        The().tDirty[FileOf(nFd)].insert((size_t)n);
    }
    return nDone;
}
}  // namespace Disk
extern "C" ssize_t write(int nFd, const void* p, size_t n) {
    const auto Write = [=](size_t nBytes) -> long { 
        const off_t nAt = lseek(nFd, 0, SEEK_CUR);
        const long nDone = syscall(SYS_write, nFd, p, nBytes);
        return Disk::The().bWatch && nAt >= 0 ? Disk::Dirty(nFd, nAt, nDone) : nDone;
    };
    const std::string sPath = Disk::The().bWatch ? Disk::PathOfFd(nFd) : "";
    return Disk::IsOurs(sPath) ? Disk::Step("write " + Disk::Short(sPath), true, [=] { return Write(n); }, [=] { (void)Write(n / 2); }) : Write(n);
}
extern "C" ssize_t pwrite(int nFd, const void* p, size_t n, off_t nAt) {
    const auto Write = [=](size_t nBytes) -> long { 
        const long nDone = syscall(SYS_pwrite64, nFd, p, nBytes, nAt);
        return Disk::The().bWatch ? Disk::Dirty(nFd, nAt, nDone) : nDone;
    };
    const std::string sPath = Disk::The().bWatch ? Disk::PathOfFd(nFd) : "";
    struct stat tStat;
    const bool bRoom = syscall(SYS_fstat, nFd, &tStat) != 0 || nAt + (off_t)n > tStat.st_size;
    return Disk::IsOurs(sPath) ? Disk::Step("pwrite " + Disk::Short(sPath), bRoom, [=] { return Write(n); }, [=] { (void)Write(n / 2); }) : Write(n);
}
extern "C" ssize_t read(int nFd, void* p, size_t n) {
    if (Disk::The().fnBeforeRead && Disk::IsOurs(Disk::PathOfFd(nFd))) {
        Disk::The().fnBeforeRead(nFd);
    }
    return syscall(SYS_read, nFd, p, n);
}
extern "C" int fsync(int nFd) {
    const std::string sPath = Disk::PathOfFd(nFd);
    if (!Disk::IsOurs(sPath + "/")) {
        return 0;
    }
    return (int)Disk::Step("sync " + Disk::Short(sPath), false, [=]() -> long {
        struct stat tStat;
        syscall(SYS_fstat, nFd, &tStat);
        if (S_ISDIR(tStat.st_mode)) {
            Disk::The().tNames[sPath] = Disk::NamesIn(sPath);
        } else {
            const std::string sNow = Disk::Get(sPath);
            std::string& s = Disk::The().tBytes[tStat.st_ino];
            s.resize(sNow.size());
            for (const size_t n : Disk::The().tDirty[tStat.st_ino]) {
                if (n * Disk::kPage < s.size()) {
                    s.replace(n * Disk::kPage, Disk::kPage, sNow, n * Disk::kPage, Disk::kPage);
                }
            }
            Disk::The().tDirty.erase(tStat.st_ino);
        }
        return 0;
    }, nullptr, [=] { Disk::The().tDirty.erase(Disk::FileOf(nFd)); });
}
#undef rename
extern "C" int rename(const char* szOld, const char* szNew) noexcept {
    const auto Rename = [=]() -> long {
        if (Disk::IsOurs(szNew)) {
            Disk::Remember(szNew);
        }
        return syscall(SYS_renameat2, AT_FDCWD, szOld, AT_FDCWD, szNew, 0);
    };
    return (int)(Disk::IsOurs(szNew) ? Disk::Step("rename " + Disk::Short(szOld) + " " + Disk::Short(szNew), false, Rename) : Rename());
}
extern "C" int unlink(const char* szPath) noexcept {
    const auto Unlink = [=]() -> long {
        if (Disk::IsOurs(szPath)) {
            Disk::Remember(szPath);
        }
        return syscall(SYS_unlinkat, AT_FDCWD, szPath, 0);
    };
    return (int)(Disk::IsOurs(szPath) ? Disk::Step("delete " + Disk::Short(szPath), false, Unlink) : Unlink());
}
