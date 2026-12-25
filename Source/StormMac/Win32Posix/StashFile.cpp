// The shared stash on the disk (StashFile.h). Section 5 of the design has the tables this follows.
#if !defined(_WIN32) && D2_BACKEND_POSIX

#include "Source/StormMac/Win32Posix/StashFile.h"

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include <algorithm>
#include <map>
#include <mutex>
#include <set>
#include <utility>

#include "Source/D2Headers/D2SaveSize.h"
#include "Source/StormMac/Win32Posix/PhoneSetupInternal.h"
#include "Source/StormMac/Win32Posix/Win32PosixKernelPriv.h"

namespace StashFile {

namespace {

// Every later version keeps the mark, the version, the length and, as the last four bytes, the CRC-32 of all before them: only
// so can an older program tell "too new" from "damaged".
constexpr size_t kMark = 8;
constexpr char kStashMark[kMark + 1] = "D2PSTASH";
constexpr char kPendingMark[kMark + 1] = "D2PPENDG";
constexpr char kSeenMark[kMark + 1] = "D2PSEENF";
constexpr uint32_t kVersion = 1;
constexpr size_t kFrame = kMark + 4 + 4 + 4;
constexpr size_t kGameBytes = PhoneSetup::kMaxModId;
constexpr size_t kNameBytes = kMaxName + 1;
constexpr size_t kMaxRead = 8 << 20;  // a newer version may allow more than kMaxStashBytes
constexpr char kNewSuffix[] = ".d2pnew";  // Win32Posix_ReplaceSave's

// ---- bytes ----

void SealFrame(Bytes* pa) {
    const uint32_t nCrc = PhoneSetup::Crc32(0, pa->data(), pa->size() - 4);
    for (size_t i = 0; i < 4; i++) {
        (*pa)[pa->size() - 4 + i] = static_cast<uint8_t>(nCrc >> 8 * i);
    }
}

class Writer {
public:
    explicit Writer(const char* szMark) {
        Raw(szMark, kMark);
        U32(kVersion);
        U32(0);
    }
    void U8(uint32_t n) { m_a.push_back(static_cast<uint8_t>(n)); }
    void U16(uint32_t n) { U8(n), U8(n >> 8); }
    void U32(uint32_t n) { U16(n), U16(n >> 16); }
    void Raw(const void* p, size_t n) {
        const uint8_t* pBytes = static_cast<const uint8_t*>(p);
        m_a.insert(m_a.end(), pBytes, pBytes + n);
    }
    // s in nField bytes, filled up with zeros.
    void Text(const std::string& s, size_t nField) {
        Raw(s.data(), s.size());
        m_a.resize(m_a.size() + nField - s.size());
    }
    void Print(const Fingerprint& t) {
        U8(t.eIs == Fingerprint::Is::There);
        U32(t.nSize);
        Raw(t.aHash.data(), t.aHash.size());
    }
    size_t Size() const { return m_a.size(); }
    void Reserve(size_t n) { m_a.reserve(n); }
    Bytes EndUnsealed() {
        const uint32_t nSize = static_cast<uint32_t>(m_a.size() + 4);
        for (int i = 0; i < 4; i++) {
            m_a[kMark + 4 + i] = static_cast<uint8_t>(nSize >> 8 * i);
        }
        U32(0);
        return std::move(m_a);
    }
    Bytes End() {
        Bytes a = EndUnsealed();
        SealFrame(&a);
        return a;
    }

private:
    Bytes m_a;
};

// Reads behind the end give zeros and turn Ok off for good.
class Reader {
public:
    Reader(const Bytes& a, size_t nAt, size_t nEnd) : m_p(a.data()), m_nAt(nAt), m_nEnd(nEnd) {}
    const uint8_t* Take(size_t n) {
        if (!m_bOk || n > m_nEnd - m_nAt) {
            m_bOk = false;
            return nullptr;
        }
        const uint8_t* p = m_p + m_nAt;
        m_nAt += n;
        return p;
    }
    uint32_t U8() {
        const uint8_t* p = Take(1);
        return p ? *p : 0;
    }
    uint32_t U16() {
        const uint32_t n = U8();
        return n | U8() << 8;
    }
    uint32_t U32() {
        const uint32_t n = U16();
        return n | U16() << 16;
    }
    void Raw(void* pTo, size_t n) {
        const uint8_t* p = Take(n);
        if (p) {
            memcpy(pTo, p, n);
        }
    }
    void Blob(Bytes* pa, size_t n) {
        const uint8_t* p = Take(n);
        if (p) {
            pa->assign(p, p + n);
        }
    }
    // A text filled up with zeros and nothing else.
    std::string Text(size_t nField) {
        const char* p = reinterpret_cast<const char*>(Take(nField));
        if (!p) {
            return std::string();
        }
        const size_t n = strnlen(p, nField);
        for (size_t i = n; i < nField; i++) {
            m_bOk = m_bOk && !p[i];
        }
        return std::string(p, n);
    }
    void Print(Fingerprint* pt) {
        const uint32_t n = U8();
        m_bOk = m_bOk && n <= 1;
        pt->eIs = n ? Fingerprint::Is::There : Fingerprint::Is::Missing;
        pt->nSize = U32();
        Raw(pt->aHash.data(), pt->aHash.size());
    }
    bool Ok() const { return m_bOk; }
    bool AtEnd() const { return m_bOk && m_nAt == m_nEnd; }

private:
    const uint8_t* m_p;
    size_t m_nAt;
    size_t m_nEnd;
    bool m_bOk = true;
};

uint32_t WordAt(const Bytes& a, size_t n) {
    return a[n] | static_cast<uint32_t>(a[n + 1]) << 8 | static_cast<uint32_t>(a[n + 2]) << 16 | static_cast<uint32_t>(a[n + 3]) << 24;
}

// Whole here only means that the frame is right and the version is ours.
State LookAtFrame(const Bytes& a, const char* szMark) {
    if (a.size() < kFrame || memcmp(a.data(), szMark, kMark) != 0 || WordAt(a, kMark + 4) != a.size() ||
        WordAt(a, a.size() - 4) != PhoneSetup::Crc32(0, a.data(), a.size() - 4)) {
        return State::Damaged;
    }
    const uint32_t nVersion = WordAt(a, kMark);
    return nVersion > kVersion ? State::TooNew : nVersion == kVersion ? State::Whole : State::Damaged;
}

Reader InFrame(const Bytes& a) { return Reader(a, kFrame - 4, a.size() - 4); }

bool IsCode(const Code& t) { return t[0] != 0 && t[0] != ' '; }

bool IsName(const std::string& s) {
    return !s.empty() && s.size() <= kMaxName && std::all_of(s.begin(), s.end(), [](char c) {
        return static_cast<uint8_t>(c) >= 0x20 && c != '/' && c != '\\';
    });
}

bool IsGame(const std::string& s) { return s.empty() || PhoneSetup::IsModId(s); }

// ---- files ----

std::string Pick(Kind eKind, const char* szSoft, const char* szHard) { return eKind == Kind::Hardcore ? szHard : szSoft; }
std::string StashName(Kind e) { return Pick(e, "SharedStash-Softcore.d2pstash", "SharedStash-Hardcore.d2pstash"); }
std::string PendingName(Kind e) { return Pick(e, "SharedStash-Pending-Softcore.d2pstash", "SharedStash-Pending-Hardcore.d2pstash"); }

// Where a file is, or would be made. Win32Posix_ReplaceSave takes another spelling of the name for the same file, and so does
// this, but here a folder that can't be listed is an error and not "there is none".
struct Place {
    std::string sPath;
    bool bThere = false;
    int nError = 0;  // not known: neither there nor missing
    dev_t nDevice = 0;  // these two only when it is there in just this spelling
    ino_t nFile = 0;
};

Place FindIn(const std::string& sDir, const std::string& sFile) {
    Place t;
    t.sPath = sDir + "/" + sFile;
    DIR* pDir = opendir(sDir.empty() ? "/" : sDir.c_str());
    if (!pDir) {
        t.nError = errno;
        return t;
    }
    struct stat tStat;
    t.bThere = fstatat(dirfd(pDir), sFile.c_str(), &tStat, AT_SYMLINK_NOFOLLOW) == 0;
    t.nError = t.bThere || errno == ENOENT ? 0 : errno;
    if (t.bThere) {
        t.nDevice = tStat.st_dev;
        t.nFile = tStat.st_ino;
    }
    if (!t.bThere && !t.nError) {
        std::string sFound;  // of several the first in byte order, as Win32Posix::Path_ToPosix
        errno = 0;
        while (const dirent* p = readdir(pDir)) {
            if (strcasecmp(p->d_name, sFile.c_str()) == 0 && (sFound.empty() || p->d_name < sFound)) {
                sFound = p->d_name;
            }
            errno = 0;
        }
        t.nError = errno;
        if (!sFound.empty()) {
            t.bThere = true;
            t.sPath = sDir + "/" + sFound;
        }
    }
    closedir(pDir);
    return t;
}
Place Find(const Lock& tLock, const std::string& sFile) { return FindIn(tLock.Dir(), sFile); }
Place FindCharacter(const Lock& tLock, const std::string& sName) { return Find(tLock, sName + ".d2s"); }

// Whether two names are one character's: the same file, or two spellings of one that has no file yet. "Aldric" and "aldric" are two
// characters where the file system lets both be there. 0, or the errno.
int CompareCharacters(const Lock& tLock, const std::string& sA, const std::string& sB, bool* pbSame) {
    *pbSame = false;
    if (strcasecmp(sA.c_str(), sB.c_str()) != 0) {
        return 0;
    }
    const Place tA = FindCharacter(tLock, sA), tB = FindCharacter(tLock, sB);
    if (tA.nError || tB.nError) {
        return tA.nError ? tA.nError : tB.nError;
    }
    *pbSame = tA.sPath == tB.sPath || (!tA.bThere && !tB.bThere) ||
              (tA.nFile && tA.nFile == tB.nFile && tA.nDevice == tB.nDevice);  // a file system that takes any spelling
    return 0;
}

struct Loaded {
    enum class Is : uint8_t {
        Missing,     // the folder was read, and it is not in it
        Read,
        Unreadable,  // refused for good: no permission, a link to nowhere, not a file, far too large
        Later,       // anything else that failed. It says nothing about the file or what is in it, and the next try may work
    };
    Is eIs = Is::Missing;
    int nError = 0;
    bool bElsewhere = false;  // Later: it was the folder or a shortage of the program, not the file
    Bytes aBytes;
};

Loaded NotLoaded(Loaded::Is eIs, int nError, bool bFolder = false) {
    Loaded t;
    t.eIs = eIs;
    t.nError = nError;
    t.bElsewhere = bFolder || nError == EMFILE || nError == ENFILE || nError == ENOMEM || nError == EAGAIN;
    return t;
}

Loaded Load(const Place& tPlace) {
    if (tPlace.nError) {
        return NotLoaded(Loaded::Is::Later, tPlace.nError, true);
    }
    if (!tPlace.bThere) {
        return Loaded();
    }
    const char* szPath = tPlace.sPath.c_str();
    int nFd;
    do {
        nFd = open(szPath, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
    } while (nFd < 0 && errno == EINTR);
    struct stat tStat;
    if (nFd < 0) {
        const int nError = errno;
        const bool bRefused = nError == EACCES || nError == EPERM || nError == ELOOP || nError == EISDIR || nError == ENXIO ||
                              (nError == ENOENT && lstat(szPath, &tStat) == 0 && S_ISLNK(tStat.st_mode));
        return NotLoaded(bRefused ? Loaded::Is::Unreadable : Loaded::Is::Later, nError, nError == ENOENT);
    }
    Loaded t;
    if (fstat(nFd, &tStat) != 0) {
        t = NotLoaded(Loaded::Is::Later, errno);
    } else if (!S_ISREG(tStat.st_mode)) {
        t = NotLoaded(Loaded::Is::Unreadable, EISDIR);
    } else if (static_cast<uint64_t>(tStat.st_size) > kMaxRead) {
        t = NotLoaded(Loaded::Is::Unreadable, EFBIG);
    } else {
        t.eIs = Loaded::Is::Read;
        t.aBytes.resize(static_cast<size_t>(tStat.st_size) + 1);
    }
    size_t nSize = 0;
    while (t.eIs == Loaded::Is::Read) {
        if (nSize == t.aBytes.size()) {
            t.aBytes.resize(nSize * 2);
        }
        const ssize_t n = read(nFd, t.aBytes.data() + nSize, t.aBytes.size() - nSize);
        if (n == 0) {
            t.aBytes.resize(nSize);
            break;
        }
        if (n > 0) {
            nSize += static_cast<size_t>(n);
            if (nSize > kMaxRead) {
                t = NotLoaded(Loaded::Is::Unreadable, EFBIG);
            }
        } else if (errno != EINTR) {
            t = NotLoaded(Loaded::Is::Later, errno);
        }
    }
    close(nFd);
    return t;
}
Loaded Load(const Lock& tLock, const std::string& sFile) { return Load(Find(tLock, sFile)); }
Loaded LoadCharacter(const Lock& tLock, const std::string& sName) { return Load(FindCharacter(tLock, sName)); }

// After a look at a file on which the game's start waits: one that failed again and again is never read, and must not wait for ever.
void GiveUp(const Place& tPlace, Loaded* pt) {
    if (pt->eIs != Loaded::Is::Later) {
        (void)FailsForGood(tPlace.sPath, 0);
    } else if (!pt->bElsewhere && FailsForGood(tPlace.sPath, pt->nError)) {
        pt->eIs = Loaded::Is::Unreadable;
    }
}

Fingerprint PrintOf(const Loaded& t) {
    if (t.eIs == Loaded::Is::Read) {
        return FingerprintOf(t.aBytes.data(), t.aBytes.size());
    }
    Fingerprint tPrint;
    tPrint.eIs = t.eIs == Loaded::Is::Missing ? Fingerprint::Is::Missing : Fingerprint::Is::Unreadable;
    return tPrint;
}

// Of a folder. Only a failing or full disk, one that went read-only (as ext4 does after an error) and a passing shortage count:
// with anything else the file system can't sync a folder, not now and not later, and that must not keep a player from saving or
// loading for good.
int RealFolderError(int nError) {
    switch (nError) {
    case EIO:
    case EROFS:
    case ENOSPC:
    case EDQUOT:
    case EMFILE:
    case ENFILE:
    case ENOMEM:
        return nError;
    default:
        return 0;
    }
}

int SyncOnce(const std::string& sPath, int nFlags) {
    const int nFd = open(sPath.c_str(), O_RDONLY | O_NONBLOCK | O_CLOEXEC | nFlags);
    if (nFd < 0) {
        return errno;
    }
    const int nError = fsync(nFd) != 0 ? errno : 0;
    close(nFd);
    return nError;
}
int SyncFile(const std::string& sPath) {
    int nError;
    do {
        nError = SyncOnce(sPath, 0);
    } while (nError == EINTR);
    return nError;
}
int SyncFolder(const std::string& sPath) {
    int nError;
    do {
        nError = SyncOnce(sPath, O_DIRECTORY);
    } while (nError == EINTR);
    return RealFolderError(nError);
}

// 0, or the errno. *pbPlaced: the new file is there, also when only its folder could not be synced.
int Replace(const std::string& sPath, const Bytes& a, bool* pbPlaced = nullptr) {
    int nFolderError = 0;
    errno = 0;
    const bool bPlaced = Win32Posix_ReplaceSaveSynced(sPath.c_str(), a.data(), a.size(), &nFolderError) != FALSE;
    int nError = errno ? errno : EIO;
    if (bPlaced) {
        nError = nFolderError == EINTR ? SyncFolder(sPath.substr(0, sPath.rfind('/') + 1)) : RealFolderError(nFolderError);
    }
    if (pbPlaced) {
        *pbPlaced = bPlaced;
    }
    return nError;
}

// 0 also when it was not there.
int Delete(const Lock& tLock, const std::string& sPath) {
    if (unlink(sPath.c_str()) != 0) {
        return errno == ENOENT ? 0 : errno;
    }
    (void)SyncFolder(tLock.Dir());  // after a power loss it may be back, which the table knows
    return 0;
}

Why WhyOf(int nError) {
    return nError == ENOSPC || nError == EDQUOT || nError == EFBIG ? Why::NoSpace : Why::WriteFailed;
}

// ---- the lock ----

// What the header's functions wait for, and the folders this program holds.
std::mutex& Mutex() {
    static std::mutex* s_pMutex = new std::mutex;
    return *s_pMutex;
}
struct Folder {
    std::string sAsked;  // as the first holder spelled it
    int nFd = -1;
    int nHolders = 0;
};
std::map<std::string, Folder>& Folders() {
    static std::map<std::string, Folder>* s_pFolders = new std::map<std::string, Folder>;
    return *s_pFolders;
}
using Guard = std::lock_guard<std::mutex>;

RecoverHook g_pfnRecoverHook = nullptr;

// Path_ToPosix's answer, looked at again: it takes a folder it could not list for one without another spelling of the name, and
// an empty folder would be made beside the real one. 0, or the errno.
int CheckFolder(std::string* psDir) {
    const std::string sDir = *psDir + "/";
    std::string sDone;
    for (size_t i = 1, nEnd; (nEnd = sDir.find('/', i)) != std::string::npos; i = nEnd + 1) {
        const std::string sPart = sDir.substr(i, nEnd - i);
        struct stat tStat;
        if (lstat((sDone + "/" + sPart).c_str(), &tStat) == 0) {
            sDone += "/" + sPart;
            continue;
        }
        if (errno != ENOENT) {
            return errno;
        }
        const Place t = FindIn(sDone, sPart);
        if (t.nError) {
            return t.nError;
        }
        if (!t.bThere) {
            *psDir = sDone + sDir.substr(i - 1, sDir.size() - i);
            return 0;
        }
        sDone = t.sPath;
    }
    *psDir = sDone;
    return 0;
}

int MakeFolder(const std::string& sDir) {
    for (size_t i = 1; i <= sDir.size(); i++) {
        if ((i == sDir.size() || sDir[i] == '/') && mkdir(sDir.substr(0, i).c_str(), 0755) != 0 && errno != EEXIST && i == sDir.size()) {
            return errno;
        }
    }
    return 0;
}

// ---- Seen ----

struct SeenEntry {
    std::string sName;
    Fingerprint tDisk;
    Fingerprint tNext;
};
using SeenList = std::vector<SeenEntry>;

constexpr char kSeenName[] = "SharedStash-Seen";

// False: it is there and can't be read now, or is of a newer version. A lost or damaged one is empty.
bool ReadSeen(const Lock& tLock, SeenList* paList) {
    paList->clear();
    const Loaded t = Load(tLock, kSeenName);
    if (t.eIs != Loaded::Is::Read) {
        return t.eIs == Loaded::Is::Missing;
    }
    const State eState = LookAtFrame(t.aBytes, kSeenMark);
    if (eState != State::Whole) {
        return eState == State::Damaged;
    }
    Reader r = InFrame(t.aBytes);
    SeenList aList;
    for (uint32_t n = r.U32(); n && r.Ok(); n--) {
        SeenEntry tEntry;
        tEntry.sName = r.Text(kNameBytes);
        r.Print(&tEntry.tDisk);
        r.Print(&tEntry.tNext);
        aList.push_back(tEntry);
    }
    if (r.AtEnd()) {
        *paList = std::move(aList);
    }
    return true;
}

// Whether there may be anything for which the list is kept.
bool IsStashUsed(const Lock& tLock) {
    for (const Kind eKind : {Kind::Softcore, Kind::Hardcore}) {
        for (const std::string& sFile : {StashName(eKind), PendingName(eKind)}) {
            const Place t = Find(tLock, sFile);
            if (t.bThere || t.nError) {
                return true;
            }
        }
    }
    return false;
}

// True also when there is no list and none is needed: a character without an entry has nothing to tell.
bool WriteSeen(const Lock& tLock, const SeenList& aList) {
    const Place tPlace = Find(tLock, kSeenName);
    if (tPlace.nError) {
        return false;
    }
    if (!tPlace.bThere && !IsStashUsed(tLock)) {
        return true;
    }
    Writer w(kSeenMark);
    w.U32(static_cast<uint32_t>(aList.size()));
    for (const SeenEntry& t : aList) {
        w.Text(t.sName, kNameBytes);
        w.Print(t.tDisk);
        w.Print(t.tNext);
    }
    bool bPlaced = false;
    (void)Replace(tPlace.sPath, w.End(), &bPlaced);
    return bPlaced;
}
bool DeleteSeen(const Lock& tLock) { return Delete(tLock, Find(tLock, kSeenName).sPath) == 0; }

SeenList::iterator FindSeen(const Lock& tLock, SeenList& aList, const std::string& sName) {
    const auto it = std::find_if(aList.begin(), aList.end(), [&](const SeenEntry& t) { return t.sName == sName; });
    if (it != aList.end()) {
        return it;
    }
    return std::find_if(aList.begin(), aList.end(), [&](const SeenEntry& t) {
        bool bSame = false;
        return CompareCharacters(tLock, t.sName, sName, &bSame) == 0 && bSame;
    });
}

void SetSeen(const Lock& tLock, SeenList* paList, const std::string& sName, const Fingerprint& tDisk, const Fingerprint& tNext) {
    const auto it = FindSeen(tLock, *paList, sName);
    if (it == paList->end()) {
        paList->push_back({sName, tDisk, tNext});
    } else {
        it->tDisk = tDisk;
        it->tNext = tNext;
    }
}

// What is on the disk and what comes, before a character is written.
struct Noted {
    bool bRead = false;
    bool bWritten = false;
    SeenList aList;
};
Noted NoteBefore(const Lock& tLock, const std::string& sName, const Fingerprint& tDisk, const Fingerprint& tNext) {
    Noted t;
    t.bRead = ReadSeen(tLock, &t.aList);
    if (!t.bRead) {
        return t;
    }
    const auto it = FindSeen(tLock, t.aList, sName);
    const bool bKnown = it != t.aList.end();
    if (tDisk.eIs != Fingerprint::Is::Unreadable) {
        SetSeen(tLock, &t.aList, sName, tDisk, tNext);
    } else if (bKnown) {
        t.aList.erase(it);  // nothing is known of a file nobody could read
    } else {
        t.bWritten = true;  // and nothing has to be written for that
        return t;
    }
    t.bWritten = WriteSeen(tLock, t.aList);
    if (!t.bWritten && bKnown) {
        (void)DeleteSeen(tLock);  // the old entry would be a false alarm once the character is there
    }
    return t;
}

// The only way a character is written. pbPlaced: as Replace's.
int WriteCharacter(const Lock& tLock, const std::string& sName, const std::string& sPath, const Fingerprint& tDisk,
                   const Bytes& aCharacter, bool* pbPlaced = nullptr) {
    const Fingerprint tNew = FingerprintOf(aCharacter.data(), aCharacter.size());
    Noted t = NoteBefore(tLock, sName, tDisk, tNew);
    bool bPlaced = false;
    const int nError = Replace(sPath, aCharacter, &bPlaced);
    // Once the new one is sure to stay it is the only one known, so that the one before it is noticed when somebody puts it back.
    // Else again when it did not work before, and when "missing" is no longer what is known of the disk.
    const bool bAgain = bPlaced ? !nError || !t.bWritten || tDisk.eIs != Fingerprint::Is::There
                                : !t.bWritten && tDisk.eIs != Fingerprint::Is::Unreadable;
    if (bAgain && !(t.bWritten && Same(tDisk, tNew))) {
        if (t.bRead || ReadSeen(tLock, &t.aList)) {
            SetSeen(tLock, &t.aList, sName, bPlaced ? tNew : tDisk, tNew);
            (void)WriteSeen(tLock, t.aList);
        }
    }
    if (pbPlaced) {
        *pbPlaced = bPlaced;
    }
    return nError;
}

// ---- the save under way ----

struct Pending {
    std::string sName;
    Fingerprint tOldCharacter;
    Fingerprint tOldStash;
    Bytes aCharacter;
    Bytes aStash;
    // Not in the file: what RecoverHeld found on the disk, before it wrote anything.
    bool bLooked = false;
    Fingerprint tCharacterNow;
    Fingerprint tStashNow;
};
Fingerprint NewStash(const Pending& t) { return FingerprintOf(t.aStash.data(), t.aStash.size()); }

Bytes BuildPending(const Pending& t, const std::string& sGame, Kind eKind) {
    Writer w(kPendingMark);
    w.Text(sGame, kGameBytes);
    w.U32(static_cast<uint32_t>(eKind));
    w.Text(t.sName, kNameBytes);
    w.Print(t.tOldCharacter);
    w.Print(t.tOldStash);
    w.U32(static_cast<uint32_t>(t.aCharacter.size()));
    w.U32(static_cast<uint32_t>(t.aStash.size()));
    w.Raw(t.aCharacter.data(), t.aCharacter.size());
    w.Raw(t.aStash.data(), t.aStash.size());
    return w.End();
}

State ParsePending(const Bytes& a, const std::string& sGame, Kind eKind, Pending* pt) {
    const State eFrame = LookAtFrame(a, kPendingMark);
    if (eFrame != State::Whole) {
        return eFrame;
    }
    Reader r = InFrame(a);
    const bool bGame = r.Text(kGameBytes) == sGame;
    const bool bKind = r.U32() == static_cast<uint32_t>(eKind);
    pt->sName = r.Text(kNameBytes);
    r.Print(&pt->tOldCharacter);
    r.Print(&pt->tOldStash);
    const uint32_t nCharacter = r.U32(), nStash = r.U32();
    r.Blob(&pt->aCharacter, nCharacter);
    r.Blob(&pt->aStash, nStash);
    if (!r.AtEnd() || !bGame || !bKind || !IsName(pt->sName) || pt->aCharacter.empty()) {
        return State::Damaged;
    }
    return Parse(pt->aStash, sGame, eKind, nullptr);
}

Recovered NotNow(int nError, const std::string& sName) {
    Recovered t;
    t.eAnswer = Recovery::NoSpace;
    t.sName = sName;
    t.nError = nError;
    return t;
}

// A free name for a file that is kept, with the date in it. 0, or the errno: a name nobody could look for is not free. Nor is one
// that is there in another spelling: Replace would write over that file.
int DatedPath(const Lock& tLock, const std::string& sStart, const char* szEnd, std::string* psFile, std::string* psPath) {
    char szDate[32] = "";
    const time_t tNow = time(nullptr);
    struct tm tLocal;
    if (localtime_r(&tNow, &tLocal)) {
        strftime(szDate, sizeof(szDate), "%Y-%m-%d-%H%M%S", &tLocal);
    }
    *psFile = sStart + szDate + szEnd;
    for (int n = 2;; n++) {
        const Place tPlace = Find(tLock, *psFile);
        if (tPlace.nError || !tPlace.bThere) {
            *psPath = tPlace.sPath;
            return tPlace.nError;
        }
        *psFile = sStart + szDate + "-" + std::to_string(n) + szEnd;
    }
}

Recovered PutAside(const Lock& tLock, const std::string& sPending, const std::string& sName) {
    std::string sFile, sPath;
    int nError = DatedPath(tLock, "SharedStash-Aside-", ".d2pstash", &sFile, &sPath);
    if (!nError && rename(sPending.c_str(), sPath.c_str()) != 0) {
        nError = errno;
    }
    if (nError) {
        return NotNow(nError, "");  // without a name, so that no later save of this character replaces it
    }
    (void)SyncFolder(tLock.Dir());
    Recovered t;
    t.eAnswer = Recovery::SetAside;
    t.sName = sName;
    t.sFile = sFile;
    return t;
}

// The files changed outside that one WritePair is about to replace, copied first. Its functions answer 0 or the errno.
class Keeper {
public:
    // pStash: the stash that will be written, or null when none will.
    Keeper(const Lock& tLock, Kind eKind, const std::string& sName, const Bytes* pStash, const Fingerprint& tBase)
        : m_tLock(tLock), m_eKind(eKind), m_sName(sName), m_bStash(pStash != nullptr), m_tBase(tBase) {
        if (pStash) {
            m_tNew = FingerprintOf(pStash->data(), pStash->size());
        }
    }
    // Nothing to do for the base, for the same bytes, and for one that is missing or that WritePair refuses to replace.
    int KeepStash(const Loaded& t) {
        const Fingerprint tNow = PrintOf(t);
        if (!m_bStash || !m_sStash.empty() || Same(tNow, m_tBase) || Same(tNow, m_tNew) || t.eIs != Loaded::Is::Read ||
            Parse(t.aBytes, m_tLock.Game(), m_eKind, nullptr) != State::Whole) {
            return 0;
        }
        const char* szStart = m_eKind == Kind::Hardcore ? "SharedStash-Changed-Hardcore-" : "SharedStash-Changed-Softcore-";
        return Copy(t, szStart, ".d2pstash", &m_sStash);
    }
    // sName: whose it is. Another character's is not replaced.
    int KeepCharacter(const std::string& sName, const Loaded& t) {
        bool bSame = false;
        if (const int nError = CompareCharacters(m_tLock, sName, m_sName, &bSame)) {
            return nError;
        }
        if (!bSame || t.eIs == Loaded::Is::Missing) {
            return 0;
        }
        return t.eIs == Loaded::Is::Read ? Copy(t, "SharedStash-Changed-" + m_sName + "-", ".d2pkept", &m_sCharacter) : t.nError;
    }
    // Nothing will be replaced after all, so the next try would only copy them again.
    void Undo() {
        for (std::string* p : {&m_sStash, &m_sCharacter}) {
            if (!p->empty()) {
                (void)Delete(m_tLock, m_tLock.Dir() + "/" + *p);
                p->clear();
            }
        }
    }
    const std::string& StashCopy() const { return m_sStash; }
    const std::string& CharacterCopy() const { return m_sCharacter; }

private:
    int Copy(const Loaded& t, const std::string& sStart, const char* szEnd, std::string* psFile) {
        std::string sFile, sPath;
        bool bPlaced = false;
        int nError = DatedPath(m_tLock, sStart, szEnd, &sFile, &sPath);
        nError = nError ? nError : Replace(sPath, t.aBytes, &bPlaced);
        if (!nError) {
            *psFile = sFile;
        } else if (bPlaced) {
            (void)Delete(m_tLock, sPath);
        }
        return nError;
    }

    const Lock& m_tLock;
    Kind m_eKind;
    const std::string& m_sName;
    bool m_bStash;
    Fingerprint m_tBase;
    Fingerprint m_tNew;
    std::string m_sStash;
    std::string m_sCharacter;
};

// The rows of the first table of 5.3 with a whole P. pKeeper: from a save, which will replace what the table leaves as it is.
// bFresh: this save has just written P, which is whole and synced. It counts whatever happens here, so it never goes aside.
Recovered FinishPending(const Lock& tLock, Kind eKind, Pending* ptPending, const std::string& sPending, Keeper* pKeeper, bool bFresh) {
    const Pending& t = *ptPending;
    const Place tCharacterPlace = FindCharacter(tLock, t.sName), tStashPlace = Find(tLock, StashName(eKind));
    const std::string &sCharacter = tCharacterPlace.sPath, &sStash = tStashPlace.sPath;
    Loaded tCharacter = Load(tCharacterPlace), tStash = Load(tStashPlace);
    if (!pKeeper && !bFresh) {
        GiveUp(tCharacterPlace, &tCharacter);
        GiveUp(tStashPlace, &tStash);
    }
    for (const Loaded* p : {&tCharacter, &tStash}) {
        if (p->eIs == Loaded::Is::Later) {
            return NotNow(p->nError, "");
        }
    }
    (void)Delete(tLock, sCharacter + kNewSuffix);
    const Fingerprint tCharacterNow = PrintOf(tCharacter), tStashNow = PrintOf(tStash);
    ptPending->bLooked = true;
    ptPending->tCharacterNow = tCharacterNow;
    ptPending->tStashNow = tStashNow;
    const bool bCharacterNew = Same(tCharacterNow, FingerprintOf(t.aCharacter.data(), t.aCharacter.size()));
    const bool bStashNew = Same(tStashNow, FingerprintOf(t.aStash.data(), t.aStash.size()));
    const bool bCharacterOld = Same(tCharacterNow, t.tOldCharacter), bStashOld = Same(tStashNow, t.tOldStash);
    const bool bCharacterOther = !bCharacterNew && !bCharacterOld, bStashOther = !bStashNew && !bStashOld;
    // A stash that is old and new at once does not show that step 4 was done.
    // Nor does a character that nobody may read.
    const bool bDoneBefore = bCharacterOther && bStashNew && !bStashOld && tCharacter.eIs != Loaded::Is::Unreadable;
    const bool bConflict = !bDoneBefore && (bCharacterOther || bStashOther);
    if (bFresh && (bConflict || bDoneBefore)) {
        return NotNow(EBUSY, "");  // changed under our hands; the next Recover decides
    }
    if (pKeeper && (bConflict || bDoneBefore)) {
        int nError = bCharacterOther ? pKeeper->KeepCharacter(t.sName, tCharacter) : 0;
        if (!nError && bStashOther) {
            nError = pKeeper->KeepStash(tStash);
        }
        if (nError) {
            pKeeper->Undo();
            return NotNow(nError, "");
        }
    }
    if (bConflict) {
        const Recovered tAside = PutAside(tLock, sPending, t.sName);
        if (pKeeper && tAside.eAnswer != Recovery::SetAside) {
            pKeeper->Undo();
        }
        return tAside;
    }
    // From here on a P may only go when both files are known to be on the disk. While they are not, no save may replace it.
    if (!bDoneBefore) {
        bool bPlaced = false;
        int nError = bCharacterNew ? 0 : WriteCharacter(tLock, t.sName, sCharacter, tCharacterNow, t.aCharacter, &bPlaced);
        if (!nError && !bStashNew) {
            nError = Replace(sStash, t.aStash, &bPlaced);
        }
        if (nError) {
            // An earlier try may have placed A without its folder's sync.
            if (!bPlaced && bCharacterNew) {
                bPlaced = SyncFile(sCharacter) != 0 || SyncFolder(tLock.Dir()) != 0;
            }
            return NotNow(nError, bPlaced ? "" : t.sName);
        }
    }
    int nError = bDoneBefore && tCharacter.eIs != Loaded::Is::Read ? 0 : SyncFile(sCharacter);
    nError = nError ? nError : SyncFile(sStash);
    nError = nError ? nError : SyncFolder(tLock.Dir());
    if (nError) {
        if (pKeeper) {
            pKeeper->Undo();
        }
        return NotNow(nError, "");
    }
    if (const int nDeleteError = Delete(tLock, sPending)) {
        return NotNow(nDeleteError, t.sName);
    }
    Recovered tDone;
    tDone.eAnswer = Recovery::Finished;
    tDone.sName = t.sName;
    return tDone;
}

// The Keeper's copies that were cut off. Each has another name, so none is written over by the next one.
void DeleteHalfCopies(const Lock& tLock) {
    constexpr char kStart[] = "SharedStash-Changed-";
    constexpr size_t nStart = sizeof(kStart) - 1, nEnd = sizeof(kNewSuffix) - 1;
    std::vector<std::string> asFiles;
    if (DIR* const pDir = opendir(tLock.Dir().c_str())) {
        while (const dirent* p = readdir(pDir)) {
            const std::string s = p->d_name;
            if (s.size() > nStart + nEnd && s.compare(0, nStart, kStart) == 0 && s.compare(s.size() - nEnd, nEnd, kNewSuffix) == 0) {
                asFiles.push_back(s);
            }
        }
        closedir(pDir);
    }
    for (const std::string& s : asFiles) {
        (void)Delete(tLock, tLock.Dir() + "/" + s);
    }
}

// The first table of 5.3. ptPending gets the save under way when it was whole. pKeeper: as above.
Recovered RecoverHeld(const Lock& tLock, Kind eKind, Pending* ptPending, Keeper* pKeeper) {
    const Place tPlace = Find(tLock, PendingName(eKind));
    Loaded tFile = Load(tPlace);
    if (!pKeeper) {
        GiveUp(tPlace, &tFile);
    }
    State eState = State::Missing;
    if (tFile.eIs == Loaded::Is::Later) {
        return NotNow(tFile.nError, "");
    }
    if (tFile.eIs != Loaded::Is::Missing) {
        eState = tFile.eIs == Loaded::Is::Read ? ParsePending(tFile.aBytes, tLock.Game(), eKind, ptPending) : State::Damaged;
    }
    if (eState == State::TooNew) {
        Recovered t;
        t.eAnswer = Recovery::TooNew;
        return t;
    }
    // Written on, not finished: nothing in them counts.
    (void)Delete(tLock, tLock.Dir() + "/" + PendingName(eKind) + kNewSuffix);
    (void)Delete(tLock, tLock.Dir() + "/" + StashName(eKind) + kNewSuffix);
    (void)Delete(tLock, tLock.Dir() + "/" + kSeenName + kNewSuffix);
    if (!pKeeper) {
        DeleteHalfCopies(tLock);
    }
    if (eState == State::Missing) {
        return Recovered();
    }
    if (eState == State::Damaged) {
        return PutAside(tLock, tPlace.sPath, "");
    }
    return FinishPending(tLock, eKind, ptPending, tPlace.sPath, pKeeper, false);
}

Written Refused(Why eWhy, int nError = 0) {
    Written t;
    t.eWhy = eWhy;
    t.nError = nError;
    return t;
}

// *ptBase: in the caller's base, out the one for the next save.
Written WritePairHeld(const Lock& tLock, Kind eKind, const std::string& sName, const Bytes& aCharacter, const Bytes* pStash,
                      const Recovered& tBefore, const Pending& tEarlier, Keeper* pKeeper, Fingerprint* ptBase) {
    const bool bWaiting = tBefore.eAnswer == Recovery::NoSpace;
    if (tBefore.eAnswer == Recovery::TooNew) {
        return Refused(Why::StashTooNew);
    }
    // Whose P it was. bOwn: this character's, and it explains an S that it named or held.
    bool bOwn = false;
    if (tEarlier.bLooked) {
        if (const int nError = CompareCharacters(tLock, tEarlier.sName, sName, &bOwn)) {
            return Refused(Why::WriteFailed, nError);
        }
    }
    if (bWaiting && (tBefore.sName.empty() || !bOwn)) {
        Written t = Refused(tBefore.sName.empty() ? WhyOf(tBefore.nError) : Why::OtherPending, tBefore.nError);
        t.sOther = tBefore.sName;
        return t;
    }
    const auto IsExplained = [&](const Fingerprint& t) { return bOwn && (Same(t, tEarlier.tOldStash) || Same(t, NewStash(tEarlier))); };
    if (bOwn && tBefore.eAnswer == Recovery::Finished) {
        *ptBase = NewStash(tEarlier);
    } else if (tBefore.eAnswer == Recovery::SetAside && IsExplained(tEarlier.tStashNow)) {
        *ptBase = tEarlier.tStashNow;
    }
    if (tBefore.eAnswer == Recovery::SetAside && !pStash) {
        return Refused(Why::ChangedOutside);
    }
    if (bWaiting && !pStash) {
        pStash = &tEarlier.aStash;
    }

    const Place tCharacterPlace = FindCharacter(tLock, sName);
    const Loaded tCharacter = Load(tCharacterPlace);
    if (tCharacterPlace.nError) {
        return Refused(Why::WriteFailed, tCharacterPlace.nError);
    }
    const Fingerprint tCharacterNow = PrintOf(tCharacter);
    bool bAlone = !pStash;
    Fingerprint tStashNow;
    if (pStash) {
        const Loaded tStash = Load(tLock, StashName(eKind));
        tStashNow = PrintOf(tStash);
        Stash tNew;
        (void)Parse(*pStash, tLock.Game(), eKind, &tNew);
        if (tStash.eIs == Loaded::Is::Later) {
            return Refused(Why::WriteFailed, tStash.nError);
        }
        if (tStash.eIs == Loaded::Is::Missing) {
            bAlone = !bWaiting && IsEmpty(tNew);
        } else {
            const State eState = tStash.eIs == Loaded::Is::Read ? Parse(tStash.aBytes, tLock.Game(), eKind, nullptr) : State::Damaged;
            if (eState != State::Whole) {
                return Refused(eState == State::TooNew ? Why::StashTooNew : Why::StashDamaged, tStash.nError);
            }
            bAlone = !bWaiting && tStash.aBytes == *pStash;
            if (!IsExplained(tStashNow)) {
                if (const int nError = pKeeper->KeepStash(tStash)) {
                    return Refused(WhyOf(nError), nError);
                }
                if (!pKeeper->StashCopy().empty()) {
                    *ptBase = tStashNow;  // kept once is enough, whatever becomes of this save
                }
            }
        }
        if (bAlone) {
            *ptBase = tStashNow;
        }
    }

    // Without a P the old character is only read for Seen: nothing can be mixed, and the new one heals what can't be read.
    if (bAlone) {
        if (const int nError = WriteCharacter(tLock, sName, tCharacterPlace.sPath, tCharacterNow, aCharacter)) {
            return Refused(WhyOf(nError), nError);
        }
        Written t;
        t.bSafe = t.bFinished = true;
        return t;
    }

    if (tCharacterNow.eIs == Fingerprint::Is::Unreadable) {
        return Refused(Why::WriteFailed, tCharacter.nError);
    }
    Pending tNext;
    tNext.sName = sName;
    tNext.tOldCharacter = tCharacterNow;
    tNext.tOldStash = tStashNow;
    tNext.aCharacter = aCharacter;
    tNext.aStash = *pStash;
    const Place tPending = Find(tLock, PendingName(eKind));
    if (tPending.nError) {
        return Refused(Why::WriteFailed, tPending.nError);
    }
    bool bPlaced = false;
    const int nError = Replace(tPending.sPath, BuildPending(tNext, tLock.Game(), eKind), &bPlaced);
    if (bPlaced) {
        *ptBase = NewStash(tNext);
    }
    if (nError) {
        return Refused(WhyOf(nError), nError);
    }
    const Recovered tAfter = FinishPending(tLock, eKind, &tNext, tPending.sPath, nullptr, true);
    Written t;
    t.bSafe = true;
    t.bFinished = tAfter.eAnswer == Recovery::Finished;
    t.nError = tAfter.nError;
    return t;
}

std::string SwitchKey(const std::string& sGame) { return sGame.empty() ? "Bigger" : "Bigger-" + sGame; }
constexpr char kSwitchSection[] = "Stash";

}  // namespace

// ---- the lock ----

// 0 also on a file system that has no locks at all: without that nobody could play there.
static int LockFile(int nFd) {
    if (flock(nFd, LOCK_EX | LOCK_NB) == 0) {
        return 0;
    }
    const int nError = errno;
    const bool bNoLocks = nError == ENOSYS || nError == EOPNOTSUPP || nError == ENOTSUP || nError == EINVAL || nError == ENOLCK;
    return bNoLocks ? 0 : nError;
}

Lock::Lock(const std::string& sSaveDir, const std::string& sGame) : m_sGame(sGame) {
    m_sDir = Win32Posix::Path_ToPosix(sSaveDir.c_str());
    while (m_sDir.size() > 1 && m_sDir.back() == '/') {
        m_sDir.pop_back();
    }
    Guard tGuard(Mutex());
    if (!IsGame(sGame) || sSaveDir.empty()) {
        m_nError = EINVAL;
        return;
    }
    // Held already, so it was there: it is away, and an empty one in its place would look like no stash.
    const std::string sAsked = m_sDir;
    const bool bHeldAlready = std::any_of(Folders().begin(), Folders().end(), [&](const auto& t) {
        return t.first == sAsked || t.second.sAsked == sAsked;
    });
    if (!bHeldAlready) {
        m_nError = CheckFolder(&m_sDir);
        m_nError = m_nError ? m_nError : MakeFolder(m_sDir);
    }
    char szReal[PATH_MAX];
    if (m_nError || !realpath(m_sDir.c_str(), szReal)) {
        m_nError = m_nError ? m_nError : errno;
        return;
    }
    m_sDir = szReal;
    Folder& t = Folders()[m_sDir];
    if (!t.nHolders) {
        t.sAsked = sAsked;
        t.nFd = open((m_sDir + "/SharedStash.lock").c_str(), O_RDWR | O_CREAT | O_CLOEXEC | O_NOFOLLOW, 0644);
        m_nError = t.nFd < 0 ? errno : LockFile(t.nFd);
        if (m_nError) {
            if (t.nFd >= 0) {
                close(t.nFd);
            }
            Folders().erase(m_sDir);
            return;
        }
    }
    t.nHolders++;
    m_bHeld = true;
}

Lock::~Lock() {
    if (!m_bHeld) {
        return;
    }
    Guard tGuard(Mutex());
    const auto it = Folders().find(m_sDir);
    if (--it->second.nHolders == 0) {
        close(it->second.nFd);
        Folders().erase(it);
    }
}

// ---- a file that can never be read ----

bool FailsForGood(const std::string& sPath, int nError) {
    struct Failing {
        time_t nSince = 0;
        int nTries = 0;
    };
    static std::mutex* const s_pMutex = new std::mutex;
    static std::map<std::string, Failing>* const s_pFiles = new std::map<std::string, Failing>;
    const std::lock_guard<std::mutex> tGuard(*s_pMutex);
    if (!nError) {
        s_pFiles->erase(sPath);
        return false;
    }
    if (nError == EMFILE || nError == ENFILE || nError == ENOMEM || nError == EAGAIN) {
        return false;
    }
    struct timespec tNow = {};
    clock_gettime(CLOCK_MONOTONIC, &tNow);
    Failing& t = (*s_pFiles)[sPath];
    t.nSince = t.nTries++ ? t.nSince : tNow.tv_sec;
    return t.nTries >= 3 && tNow.tv_sec - t.nSince >= 10;
}

// ---- what is in it ----

bool IsEmpty(const Stash& t) {
    return !t.nGold && t.aStacks.empty() && std::all_of(t.aPages.begin(), t.aPages.end(), [](const auto& a) { return a.empty(); });
}

bool AllFit(const std::vector<Item>& aPage) {
    bool aabTaken[kPageSide][kPageSide] = {};
    for (const Item& t : aPage) {
        if (!t.nWidth || !t.nHeight || t.nX + t.nWidth > kPageSide || t.nY + t.nHeight > kPageSide) {
            return false;
        }
        for (int y = t.nY; y < t.nY + t.nHeight; y++) {
            for (int x = t.nX; x < t.nX + t.nWidth; x++) {
                if (aabTaken[y][x]) {
                    return false;
                }
                aabTaken[y][x] = true;
            }
        }
    }
    return true;
}

bool Build(const Stash& t, const std::string& sGame, Kind eKind, Bytes* paBytes) {
    if (!BuildUnsealed(t, sGame, eKind, paBytes)) {
        return false;
    }
    SealFrame(paBytes);
    return true;
}

void Seal(Bytes* paBytes) {
    if (paBytes->size() >= kFrame && memcmp(paBytes->data(), kStashMark, kMark) == 0) {
        SealFrame(paBytes);
    }
}

bool BuildUnsealed(const Stash& t, const std::string& sGame, Kind eKind, Bytes* paBytes, int nOpen, const std::vector<Item>* ptOpen) {
    if (!IsGame(sGame) || t.nGold > kMaxGold) {
        return false;
    }
    const auto PageAt = [&](size_t n) -> const std::vector<Item>& { return ptOpen && static_cast<int>(n) == nOpen ? *ptOpen : t.aPages[n]; };
    constexpr size_t kItemHead = 10;
    size_t nSize = 1024 + t.aStacks.size() * 5;
    for (size_t n = 0; n < t.aPages.size(); n++) {
        for (const Item& tItem : PageAt(n)) {
            nSize += kItemHead + tItem.aBytes.size();
        }
    }
    Writer w(kStashMark);
    w.Reserve(std::min(nSize, 2 * kMaxStashBytes));
    w.Text(sGame, kGameBytes);
    w.U32(static_cast<uint32_t>(eKind));
    w.U32(t.nTables);
    w.U32(t.nGold);
    for (size_t n = 0; n < t.aPages.size(); n++) {
        const std::vector<Item>& aPage = PageAt(n);
        if (aPage.size() > UINT16_MAX) {
            return false;
        }
        w.U16(static_cast<uint32_t>(aPage.size()));
        for (const Item& tItem : aPage) {
            if (!IsCode(tItem.tCode) || !tItem.nWidth || !tItem.nHeight || tItem.aBytes.empty() || tItem.aBytes.size() > UINT16_MAX ||
                w.Size() > kMaxStashBytes) {
                return false;
            }
            const size_t nBytes = tItem.aBytes.size();
            const Code& c = tItem.tCode;
            const uint8_t aHead[kItemHead] = {static_cast<uint8_t>(nBytes), static_cast<uint8_t>(nBytes >> 8), static_cast<uint8_t>(c[0]), static_cast<uint8_t>(c[1]),
                                              static_cast<uint8_t>(c[2]), static_cast<uint8_t>(c[3]), tItem.nWidth, tItem.nHeight, tItem.nX, tItem.nY};
            w.Raw(aHead, kItemHead);
            w.Raw(tItem.aBytes.data(), nBytes);
        }
    }
    std::set<Code> tCodes;
    if (t.aStacks.size() > UINT16_MAX) {
        return false;
    }
    w.U16(static_cast<uint32_t>(t.aStacks.size()));
    for (const Stack& tStack : t.aStacks) {
        if (!IsCode(tStack.tCode) || !tStack.nCount || tStack.nCount > kMaxStack || !tCodes.insert(tStack.tCode).second) {
            return false;
        }
        w.Raw(tStack.tCode.data(), tStack.tCode.size());
        w.U8(tStack.nCount);
    }
    if (w.Size() + 4 > kMaxStashBytes) {
        return false;
    }
    *paBytes = w.EndUnsealed();
    return true;
}

State Parse(const Bytes& a, const std::string& sGame, Kind eKind, Stash* ptStash) {
    const State eFrame = LookAtFrame(a, kStashMark);
    if (eFrame != State::Whole) {
        return eFrame;
    }
    Reader r = InFrame(a);
    Stash t;
    bool bOk = a.size() <= kMaxStashBytes && r.Text(kGameBytes) == sGame;
    bOk = r.U32() == static_cast<uint32_t>(eKind) && bOk;
    t.nTables = r.U32();
    t.nGold = r.U32();
    bOk = bOk && t.nGold <= kMaxGold;
    for (auto& aPage : t.aPages) {
        for (uint32_t n = r.U16(); n && bOk && r.Ok(); n--) {
            Item tItem;
            const uint32_t nSize = r.U16();
            r.Raw(tItem.tCode.data(), tItem.tCode.size());
            tItem.nWidth = static_cast<uint8_t>(r.U8());
            tItem.nHeight = static_cast<uint8_t>(r.U8());
            tItem.nX = static_cast<uint8_t>(r.U8());
            tItem.nY = static_cast<uint8_t>(r.U8());
            r.Blob(&tItem.aBytes, nSize);
            bOk = nSize && IsCode(tItem.tCode) && tItem.nWidth && tItem.nHeight;
            aPage.push_back(std::move(tItem));
        }
    }
    std::set<Code> tCodes;
    for (uint32_t n = r.U16(); n && bOk && r.Ok(); n--) {
        Stack tStack;
        r.Raw(tStack.tCode.data(), tStack.tCode.size());
        tStack.nCount = static_cast<uint8_t>(r.U8());
        bOk = IsCode(tStack.tCode) && tStack.nCount && tStack.nCount <= kMaxStack && tCodes.insert(tStack.tCode).second;
        t.aStacks.push_back(tStack);
    }
    if (!bOk || !r.AtEnd()) {
        return State::Damaged;
    }
    if (ptStash) {
        *ptStash = std::move(t);
    }
    return State::Whole;
}

State Read(const Lock& tLock, Kind eKind, Stash* ptStash, Fingerprint* ptBase, Bytes* paBytes) {
    Guard tGuard(Mutex());
    Loaded t;
    if (tLock.IsHeld()) {
        t = Load(tLock, StashName(eKind));
    } else {
        t = NotLoaded(Loaded::Is::Later, tLock.Error(), true);
    }
    State eState = State::Damaged;
    if (t.eIs == Loaded::Is::Missing) {
        eState = State::Missing;
        if (ptStash) {
            *ptStash = Stash();
        }
    } else if (t.eIs == Loaded::Is::Later && t.bElsewhere) {
        eState = State::NotNow;
    } else if (t.eIs == Loaded::Is::Read) {
        eState = Parse(t.aBytes, tLock.Game(), eKind, ptStash);
    }
    if (ptBase) {
        *ptBase = PrintOf(t);
    }
    if (paBytes) {
        *paBytes = std::move(t.aBytes);
    }
    return eState;
}

// ---- fingerprints ----

bool Same(const Fingerprint& tA, const Fingerprint& tB) {
    return tA.eIs == tB.eIs && tA.eIs != Fingerprint::Is::Unreadable && tA.nSize == tB.nSize && tA.aHash == tB.aHash;
}

Fingerprint FingerprintOf(const void* pBytes, size_t nSize) {
    PhoneSetup::Sha256Sum tSum;
    tSum.Add(pBytes, nSize);
    Fingerprint t;
    t.eIs = Fingerprint::Is::There;
    t.nSize = static_cast<uint32_t>(nSize);
    t.aHash = tSum.End();
    return t;
}

Pair Fingerprints(const Lock& tLock, Kind eKind, const std::string& sName) {
    Guard tGuard(Mutex());
    Pair t;
    if (!tLock.IsHeld() || !IsName(sName)) {
        t.tCharacter.eIs = t.tStash.eIs = Fingerprint::Is::Unreadable;
        return t;
    }
    t.tCharacter = PrintOf(LoadCharacter(tLock, sName));
    t.tStash = PrintOf(Load(tLock, StashName(eKind)));
    return t;
}

// ---- recovery and saving ----

void SetRecoverHook(RecoverHook pfnHook) { g_pfnRecoverHook = pfnHook; }

Recovered Recover(const Lock& tLock, Kind eKind) {
    Recovered t;
    {
        Guard tGuard(Mutex());
        Pending tPending;
        t = tLock.IsHeld() ? RecoverHeld(tLock, eKind, &tPending, nullptr) : NotNow(tLock.Error(), "");
    }
    if (g_pfnRecoverHook) {
        t.tHook = g_pfnRecoverHook(tLock, eKind, t);
        if (t.MayLoad() && (t.tHook.eAnswer == Recovery::NoSpace || t.tHook.eAnswer == Recovery::TooNew)) {
            t.eAnswer = t.tHook.eAnswer;
            t.nError = t.tHook.nError;
        }
    }
    return t;
}

Written WritePair(const Lock& tLock, Kind eKind, const std::string& sName, const Bytes& aCharacter, const Bytes* pStash,
                  const Fingerprint& tBase) {
    Guard tGuard(Mutex());
    const auto No = [&](Why eWhy, int nError) {
        Written t = Refused(eWhy, nError);
        t.tBase = tBase;
        return t;
    };
    if (!tLock.IsHeld()) {
        return No(Why::NotLocked, tLock.Error());
    }
    if (!IsName(sName) || aCharacter.empty()) {
        return No(Why::BadName, EINVAL);
    }
    if (aCharacter.size() > D2_SAVE_FILE_MAX) {
        return No(Why::TooLarge, 0);
    }
    if (pStash && (tBase.eIs == Fingerprint::Is::Unreadable || Parse(*pStash, tLock.Game(), eKind, nullptr) != State::Whole)) {
        return No(Why::BadStash, 0);
    }
    Pending tEarlier;
    Keeper tKeeper(tLock, eKind, sName, pStash, tBase);
    Fingerprint tNext = tBase;
    const Recovered tBefore = RecoverHeld(tLock, eKind, &tEarlier, &tKeeper);
    Written t = WritePairHeld(tLock, eKind, sName, aCharacter, pStash, tBefore, tEarlier, &tKeeper, &tNext);
    t.tBase = tNext;
    t.sKeptStash = tKeeper.StashCopy();
    t.sKeptCharacter = tKeeper.CharacterCopy();
    if (tBefore.eAnswer == Recovery::SetAside) {
        t.sAsideFile = tBefore.sFile;
        t.sAsideName = tBefore.sName;
    }
    return t;
}

// ---- Seen ----

namespace Seen {

bool Compare(const Lock& tLock, Kind eKind, const std::string& sName) {
    Guard tGuard(Mutex());
    if (!tLock.IsHeld() || !IsName(sName)) {
        return false;
    }
    const Fingerprint tNow = PrintOf(LoadCharacter(tLock, sName));
    if (tNow.eIs != Fingerprint::Is::There) {
        return false;
    }
    SeenList aList;
    if (!ReadSeen(tLock, &aList)) {
        return false;
    }
    const auto it = FindSeen(tLock, aList, sName);
    // With "missing" in it the file may be the first one from anywhere.
    const bool bKnown = it != aList.end() && it->tDisk.eIs == Fingerprint::Is::There;
    if (bKnown && (Same(tNow, it->tDisk) || Same(tNow, it->tNext))) {
        if (!Same(tNow, it->tDisk)) {
            it->tDisk = tNow;  // the one before it is noticed from now on
            (void)WriteSeen(tLock, aList);
        }
        return false;
    }
    Stash tStash;
    const Loaded tFile = Load(tLock, StashName(eKind));
    if (bKnown && tFile.eIs == Loaded::Is::Later) {
        return false;  // the entry stays, and the next load tells it
    }
    SetSeen(tLock, &aList, sName, tNow, tNow);
    (void)WriteSeen(tLock, aList);
    return bKnown && tFile.eIs == Loaded::Is::Read && Parse(tFile.aBytes, tLock.Game(), eKind, &tStash) == State::Whole && !IsEmpty(tStash);
}

void NoteWrite(const Lock& tLock, const std::string& sName, const Bytes& aCharacter) {
    Guard tGuard(Mutex());
    if (tLock.IsHeld() && IsName(sName)) {
        (void)NoteBefore(tLock, sName, PrintOf(LoadCharacter(tLock, sName)), FingerprintOf(aCharacter.data(), aCharacter.size()));
    }
}

void Forget(const Lock& tLock, const std::string& sName) {
    Guard tGuard(Mutex());
    if (!tLock.IsHeld()) {
        return;
    }
    SeenList aList;
    if (!ReadSeen(tLock, &aList)) {
        return;
    }
    const auto it = FindSeen(tLock, aList, sName);
    if (it == aList.end()) {
        return;
    }
    aList.erase(it);
    if (!WriteSeen(tLock, aList)) {
        (void)DeleteSeen(tLock);
    }
}

bool MakeNew(const Lock& tLock, const std::vector<std::string>& aNames) {
    Guard tGuard(Mutex());
    if (!tLock.IsHeld()) {
        errno = tLock.Error();
        return false;
    }
    SeenList aList;
    if (!ReadSeen(tLock, &aList)) {
        return DeleteSeen(tLock);
    }
    for (const std::string& sName : aNames) {
        if (IsName(sName)) {
            const Fingerprint tNow = PrintOf(LoadCharacter(tLock, sName));
            const auto it = FindSeen(tLock, aList, sName);
            if (tNow.eIs == Fingerprint::Is::There) {
                SetSeen(tLock, &aList, sName, tNow, tNow);
            } else if (it != aList.end()) {
                aList.erase(it);
            }
        }
    }
    return WriteSeen(tLock, aList) || DeleteSeen(tLock);
}

}  // namespace Seen

// ---- for Wi-Fi games ----

State Check(const Bytes& aBytes, const std::string& sGame, Kind eKind, ItemCheck pfnItem, void* pUser) {
    Stash t;
    const State eState = Parse(aBytes, sGame, eKind, &t);
    if (eState != State::Whole) {
        return eState;
    }
    for (const auto& aPage : t.aPages) {
        if (!AllFit(aPage) || (pfnItem && !std::all_of(aPage.begin(), aPage.end(), [&](const Item& i) { return pfnItem(i, pUser); }))) {
            return State::Damaged;
        }
    }
    return State::Whole;
}

bool SameExcept(const Bytes& aOld, const Bytes& aNew, const std::string& sGame, Kind eKind, const Opened& tOpened) {
    Stash tOld, tNew;
    if (Parse(aOld, sGame, eKind, &tOld) != State::Whole || Parse(aNew, sGame, eKind, &tNew) != State::Whole ||
        tOld.nTables != tNew.nTables || (!tOpened.bGold && tOld.nGold != tNew.nGold)) {
        return false;
    }
    const auto IsSame = [](const Item& a, const Item& b) {
        return a.tCode == b.tCode && a.nWidth == b.nWidth && a.nHeight == b.nHeight && a.nX == b.nX && a.nY == b.nY && a.aBytes == b.aBytes;
    };
    for (int i = 0; i < kPages; i++) {
        const auto &a = tOld.aPages[i], &b = tNew.aPages[i];
        if (!tOpened.abPages[i] && !std::equal(a.begin(), a.end(), b.begin(), b.end(), IsSame)) {
            return false;
        }
    }
    std::map<Code, int> tCounts;
    for (const Stack& t : tOld.aStacks) {
        tCounts[t.tCode] += t.nCount;
    }
    for (const Stack& t : tNew.aStacks) {
        tCounts[t.tCode] -= t.nCount;
    }
    return std::all_of(tCounts.begin(), tCounts.end(), [&](const auto& t) {
        return !t.second || std::find(tOpened.aStacks.begin(), tOpened.aStacks.end(), t.first) != tOpened.aStacks.end();
    });
}

// ---- the switch ----

bool IsOn(const std::string& sGame) {
    char szValue[8];
    GetPrivateProfileStringA(kSwitchSection, SwitchKey(sGame).c_str(), "1", szValue, sizeof(szValue), POSIX_SettingsFile());
    return strcmp(szValue, "1") == 0;
}

bool SetOn(const std::string& sGame, bool bOn) {
    return IsGame(sGame) && WritePrivateProfileStringA(kSwitchSection, SwitchKey(sGame).c_str(), bOn ? "1" : "0", POSIX_SettingsFile()) != 0;
}

}  // namespace StashFile

#endif  // !defined(_WIN32) && D2_BACKEND_POSIX
