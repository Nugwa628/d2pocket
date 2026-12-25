// The shared stash on the disk (StashFile.h). Section 5 of the design has the tables this follows.
#if !defined(_WIN32) && D2_BACKEND_POSIX

#include "Source/StormMac/Win32Posix/StashFile.h"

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
    Bytes End() {
        const uint32_t nSize = static_cast<uint32_t>(m_a.size() + 4);
        for (int i = 0; i < 4; i++) {
            m_a[kMark + 4 + i] = static_cast<uint8_t>(nSize >> 8 * i);
        }
        U32(PhoneSetup::Crc32(0, m_a.data(), m_a.size()));
        return std::move(m_a);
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

// The file as Win32Posix_ReplaceSave finds it: another spelling of the name is the same file.
std::string PathOf(const Lock& tLock, const std::string& sFile) {
    return Win32Posix::Path_ToPosix((tLock.Dir() + "/" + sFile).c_str());
}
std::string CharacterPath(const Lock& tLock, const std::string& sName) { return PathOf(tLock, sName + ".d2s"); }

struct Loaded {
    enum class Is : uint8_t {
        Missing,
        Read,
        Unreadable,  // it is the file's fault, and will be so the next time
        Later,       // it is the program's: too many open files, no memory. It says nothing about the file
    };
    Is eIs = Is::Missing;
    int nError = 0;
    Bytes aBytes;
};

Loaded NotLoaded(int nError) {
    Loaded t;
    const bool bLater = nError == EMFILE || nError == ENFILE || nError == ENOMEM || nError == EAGAIN;
    t.eIs = bLater ? Loaded::Is::Later : Loaded::Is::Unreadable;
    t.nError = nError;
    return t;
}

Loaded Load(const std::string& sPath) {
    int nFd;
    do {
        nFd = open(sPath.c_str(), O_RDONLY | O_NONBLOCK | O_CLOEXEC);
    } while (nFd < 0 && errno == EINTR);
    if (nFd < 0) {
        const int nError = errno;
        struct stat tStat;
        // A link that leads nowhere is not "no file".
        if (nError == ENOENT && lstat(sPath.c_str(), &tStat) != 0 && errno == ENOENT) {
            return Loaded();
        }
        return NotLoaded(nError);
    }
    Loaded t;
    struct stat tStat;
    int nError = fstat(nFd, &tStat) != 0 ? errno : !S_ISREG(tStat.st_mode) ? EISDIR : 0;
    if (!nError && static_cast<uint64_t>(tStat.st_size) > kMaxRead) {
        nError = EFBIG;
    }
    size_t nSize = 0;
    if (!nError) {
        t.aBytes.resize(static_cast<size_t>(tStat.st_size) + 1);
    }
    while (!nError) {
        if (nSize == t.aBytes.size()) {
            t.aBytes.resize(nSize * 2);
        }
        const ssize_t n = read(nFd, t.aBytes.data() + nSize, t.aBytes.size() - nSize);
        if (n == 0) {
            break;
        }
        if (n > 0) {
            nSize += static_cast<size_t>(n);
            nError = nSize > kMaxRead ? EFBIG : 0;
        } else if (errno != EINTR) {
            nError = errno;
        }
    }
    close(nFd);
    if (nError) {
        return NotLoaded(nError);
    }
    t.aBytes.resize(nSize);
    t.eIs = Loaded::Is::Read;
    return t;
}

Fingerprint PrintOf(const Loaded& t) {
    if (t.eIs == Loaded::Is::Read) {
        return FingerprintOf(t.aBytes.data(), t.aBytes.size());
    }
    Fingerprint tPrint;
    tPrint.eIs = t.eIs == Loaded::Is::Missing ? Fingerprint::Is::Missing : Fingerprint::Is::Unreadable;
    return tPrint;
}

// 0, or the errno.
int Replace(const std::string& sPath, const Bytes& a) {
    errno = 0;
    return Win32Posix_ReplaceSave(sPath.c_str(), a.data(), a.size()) ? 0 : errno ? errno : EIO;
}

// Not every file system can sync a folder, so this can't fail the work, as in Win32Posix_ReplaceSave.
void SyncFolder(const Lock& tLock) {
    const int nFd = open(tLock.Dir().c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    if (nFd >= 0) {
        (void)fsync(nFd);
        close(nFd);
    }
}

// 0 also when it was not there.
int Delete(const Lock& tLock, const std::string& sPath) {
    if (unlink(sPath.c_str()) != 0) {
        return errno == ENOENT ? 0 : errno;
    }
    SyncFolder(tLock);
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
    int nFd = -1;
    int nHolders = 0;
};
std::map<std::string, Folder>& Folders() {
    static std::map<std::string, Folder>* s_pFolders = new std::map<std::string, Folder>;
    return *s_pFolders;
}
using Guard = std::lock_guard<std::mutex>;

RecoverHook g_pfnRecoverHook = nullptr;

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

SeenList ReadSeen(const Lock& tLock) {
    const Loaded t = Load(PathOf(tLock, kSeenName));
    if (t.eIs != Loaded::Is::Read || LookAtFrame(t.aBytes, kSeenMark) != State::Whole) {
        return SeenList();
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
    return r.AtEnd() ? aList : SeenList();
}

bool WriteSeen(const Lock& tLock, const SeenList& aList) {
    Writer w(kSeenMark);
    w.U32(static_cast<uint32_t>(aList.size()));
    for (const SeenEntry& t : aList) {
        w.Text(t.sName, kNameBytes);
        w.Print(t.tDisk);
        w.Print(t.tNext);
    }
    return Replace(PathOf(tLock, kSeenName), w.End()) == 0;
}

SeenList::iterator FindSeen(SeenList& aList, const std::string& sName) {
    return std::find_if(aList.begin(), aList.end(), [&](const SeenEntry& t) { return strcasecmp(t.sName.c_str(), sName.c_str()) == 0; });
}

void SetSeen(SeenList* paList, const std::string& sName, const Fingerprint& tDisk, const Fingerprint& tNext) {
    const auto it = FindSeen(*paList, sName);
    if (it == paList->end()) {
        paList->push_back({sName, tDisk, tNext});
    } else {
        it->tDisk = tDisk;
        it->tNext = tNext;
    }
}

bool NoteSeen(const Lock& tLock, const std::string& sName, const Fingerprint& tDisk, const Fingerprint& tNext) {
    SeenList aList = ReadSeen(tLock);
    SetSeen(&aList, sName, tDisk, tNext);
    return WriteSeen(tLock, aList);
}

// The only way a character is written: noted before, and noted after when that failed. A list that can't be brought up to date
// would give a false alarm, so it goes: a lost one counts as empty.
int WriteCharacter(const Lock& tLock, const std::string& sName, const Fingerprint& tDisk, const Bytes& aCharacter) {
    const Fingerprint tNew = FingerprintOf(aCharacter.data(), aCharacter.size());
    const bool bNoted = NoteSeen(tLock, sName, tDisk, tNew);
    const int nError = Replace(CharacterPath(tLock, sName), aCharacter);
    if (!nError && !bNoted && !NoteSeen(tLock, sName, tNew, tNew)) {
        (void)Delete(tLock, PathOf(tLock, kSeenName));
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
};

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

Recovered PutAside(const Lock& tLock, Kind eKind, const std::string& sName) {
    char szDate[32] = "";
    const time_t tNow = time(nullptr);
    struct tm tLocal;
    if (localtime_r(&tNow, &tLocal)) {
        strftime(szDate, sizeof(szDate), "%Y-%m-%d-%H%M%S", &tLocal);
    }
    std::string sFile = std::string("SharedStash-Aside-") + szDate + ".d2pstash";
    struct stat tStat;
    for (int n = 2; lstat(PathOf(tLock, sFile).c_str(), &tStat) == 0; n++) {
        sFile = std::string("SharedStash-Aside-") + szDate + "-" + std::to_string(n) + ".d2pstash";
    }
    if (rename(PathOf(tLock, PendingName(eKind)).c_str(), PathOf(tLock, sFile).c_str()) != 0) {
        return NotNow(errno, "");  // without a name, so that no later save of this character replaces it
    }
    SyncFolder(tLock);
    Recovered t;
    t.eAnswer = Recovery::SetAside;
    t.sName = sName;
    t.sFile = sFile;
    return t;
}

// The first table of 5.3. ptPending gets the save under way when it was whole.
Recovered RecoverHeld(const Lock& tLock, Kind eKind, Pending* ptPending) {
    const std::string sPending = PathOf(tLock, PendingName(eKind)), sStash = PathOf(tLock, StashName(eKind));
    const Loaded tFile = Load(sPending);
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
    (void)Delete(tLock, sPending + kNewSuffix);
    (void)Delete(tLock, sStash + kNewSuffix);
    if (eState == State::Missing) {
        return Recovered();
    }
    if (eState == State::Damaged) {
        return PutAside(tLock, eKind, "");
    }

    const Pending& t = *ptPending;
    const std::string sCharacter = CharacterPath(tLock, t.sName);
    (void)Delete(tLock, sCharacter + kNewSuffix);
    const Loaded tCharacter = Load(sCharacter), tStash = Load(sStash);
    for (const Loaded* p : {&tCharacter, &tStash}) {
        if (p->eIs == Loaded::Is::Later) {
            return NotNow(p->nError, t.sName);
        }
    }
    const Fingerprint tCharacterNow = PrintOf(tCharacter), tStashNow = PrintOf(tStash);
    const bool bCharacterNew = Same(tCharacterNow, FingerprintOf(t.aCharacter.data(), t.aCharacter.size()));
    const bool bStashNew = Same(tStashNow, FingerprintOf(t.aStash.data(), t.aStash.size()));
    const bool bCharacterOld = Same(tCharacterNow, t.tOldCharacter), bStashOld = Same(tStashNow, t.tOldStash);
    const bool bCharacterOther = !bCharacterNew && !bCharacterOld, bStashOther = !bStashNew && !bStashOld;
    // A stash that is old and new at once does not show that step 4 was done.
    const bool bDoneBefore = bCharacterOther && bStashNew && !bStashOld;
    if (!bDoneBefore) {
        if (bCharacterOther || bStashOther) {
            return PutAside(tLock, eKind, t.sName);
        }
        int nError = bCharacterNew ? 0 : WriteCharacter(tLock, t.sName, tCharacterNow, t.aCharacter);
        if (!nError && !bStashNew) {
            nError = Replace(sStash, t.aStash);
        }
        if (nError) {
            return NotNow(nError, t.sName);
        }
    }
    if (const int nError = Delete(tLock, sPending)) {
        return NotNow(nError, t.sName);
    }
    Recovered tDone;
    tDone.eAnswer = Recovery::Finished;
    tDone.sName = t.sName;
    return tDone;
}

Written Refused(Why eWhy, int nError = 0) {
    Written t;
    t.eWhy = eWhy;
    t.nError = nError;
    return t;
}

Written WritePairHeld(const Lock& tLock, Kind eKind, const std::string& sName, const Bytes& aCharacter, const Bytes* pStash,
                      const Recovered& tBefore, const Pending& tEarlier) {
    const bool bWaiting = tBefore.eAnswer == Recovery::NoSpace;
    if (tBefore.eAnswer == Recovery::TooNew) {
        return Refused(Why::StashTooNew);
    }
    if (bWaiting && (tBefore.sName.empty() || CharacterPath(tLock, tBefore.sName) != CharacterPath(tLock, sName))) {
        Written t = Refused(tBefore.sName.empty() ? WhyOf(tBefore.nError) : Why::OtherPending, tBefore.nError);
        t.sOther = tBefore.sName;
        return t;
    }
    if (tBefore.eAnswer == Recovery::SetAside && !pStash) {
        return Refused(Why::ChangedOutside);
    }
    if (bWaiting && !pStash) {
        pStash = &tEarlier.aStash;
    }

    const Loaded tCharacter = Load(CharacterPath(tLock, sName));
    const Fingerprint tCharacterNow = PrintOf(tCharacter);
    bool bAlone = !pStash;
    Fingerprint tStashNow;
    if (pStash) {
        const Loaded tStash = Load(PathOf(tLock, StashName(eKind)));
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
        }
    }

    if (bAlone) {
        if (const int nError = WriteCharacter(tLock, sName, tCharacterNow, aCharacter)) {
            return Refused(WhyOf(nError), nError);
        }
        Written t;
        t.bSafe = t.bFinished = true;
        return t;
    }

    if (tCharacterNow.eIs == Fingerprint::Is::Unreadable) {
        return Refused(Why::WriteFailed, tCharacter.nError);
    }
    const Bytes aPending = BuildPending({sName, tCharacterNow, tStashNow, aCharacter, *pStash}, tLock.Game(), eKind);
    if (const int nError = Replace(PathOf(tLock, PendingName(eKind)), aPending)) {
        return Refused(WhyOf(nError), nError);
    }
    Pending tWritten;
    const Recovered tAfter = RecoverHeld(tLock, eKind, &tWritten);
    if (tAfter.eAnswer != Recovery::Finished && tAfter.eAnswer != Recovery::NoSpace) {
        return Refused(Why::WriteFailed, EIO);
    }
    Written t;
    t.bSafe = true;
    t.bFinished = tAfter.eAnswer == Recovery::Finished;
    t.nError = tAfter.nError;
    return t;
}

std::string SwitchKey(const std::string& sGame) { return sGame.empty() ? "Bigger" : "Bigger-" + sGame; }
constexpr char kSwitchSection[] = "Stash";
constexpr bool kOnByDefault = false;  // until package 11

}  // namespace

// ---- the lock ----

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
    m_nError = MakeFolder(m_sDir);
    char szReal[PATH_MAX];
    if (m_nError || !realpath(m_sDir.c_str(), szReal)) {
        m_nError = m_nError ? m_nError : errno;
        return;
    }
    m_sDir = szReal;
    Folder& t = Folders()[m_sDir];
    if (!t.nHolders) {
        t.nFd = open((m_sDir + "/SharedStash.lock").c_str(), O_RDWR | O_CREAT | O_CLOEXEC | O_NOFOLLOW, 0644);
        if (t.nFd < 0 || flock(t.nFd, LOCK_EX | LOCK_NB) != 0) {
            m_nError = errno;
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
    if (!IsGame(sGame) || t.nGold > kMaxGold) {
        return false;
    }
    Writer w(kStashMark);
    w.Text(sGame, kGameBytes);
    w.U32(static_cast<uint32_t>(eKind));
    w.U32(t.nTables);
    w.U32(t.nGold);
    for (const auto& aPage : t.aPages) {
        if (aPage.size() > UINT16_MAX) {
            return false;
        }
        w.U16(static_cast<uint32_t>(aPage.size()));
        for (const Item& tItem : aPage) {
            if (!IsCode(tItem.tCode) || !tItem.nWidth || !tItem.nHeight || tItem.aBytes.empty() || tItem.aBytes.size() > UINT16_MAX ||
                w.Size() > kMaxStashBytes) {
                return false;
            }
            w.U16(static_cast<uint32_t>(tItem.aBytes.size()));
            w.Raw(tItem.tCode.data(), tItem.tCode.size());
            w.U8(tItem.nWidth);
            w.U8(tItem.nHeight);
            w.U8(tItem.nX);
            w.U8(tItem.nY);
            w.Raw(tItem.aBytes.data(), tItem.aBytes.size());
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
    *paBytes = w.End();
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

State Read(const Lock& tLock, Kind eKind, Stash* ptStash, Bytes* paBytes) {
    Guard tGuard(Mutex());
    if (!tLock.IsHeld()) {
        return State::Damaged;
    }
    Loaded t = Load(PathOf(tLock, StashName(eKind)));
    State eState = State::Damaged;
    if (t.eIs == Loaded::Is::Missing) {
        eState = State::Missing;
        if (ptStash) {
            *ptStash = Stash();
        }
    } else if (t.eIs == Loaded::Is::Read) {
        eState = Parse(t.aBytes, tLock.Game(), eKind, ptStash);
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
    t.tCharacter = PrintOf(Load(CharacterPath(tLock, sName)));
    t.tStash = PrintOf(Load(PathOf(tLock, StashName(eKind))));
    return t;
}

// ---- recovery and saving ----

void SetRecoverHook(RecoverHook pfnHook) { g_pfnRecoverHook = pfnHook; }

Recovered Recover(const Lock& tLock, Kind eKind) {
    const Recovered tAnswer = [&] {
        Guard tGuard(Mutex());
        Pending tPending;
        return tLock.IsHeld() ? RecoverHeld(tLock, eKind, &tPending) : NotNow(tLock.Error(), "");
    }();
    if (g_pfnRecoverHook) {
        g_pfnRecoverHook(tLock, eKind, tAnswer);
    }
    return tAnswer;
}

Written WritePair(const Lock& tLock, Kind eKind, const std::string& sName, const Bytes& aCharacter, const Bytes* pStash) {
    Guard tGuard(Mutex());
    if (!tLock.IsHeld()) {
        return Refused(Why::NotLocked, tLock.Error());
    }
    if (!IsName(sName) || aCharacter.empty()) {
        return Refused(Why::BadName, EINVAL);
    }
    if (aCharacter.size() > D2_SAVE_FILE_MAX) {
        return Refused(Why::TooLarge);
    }
    if (pStash && Parse(*pStash, tLock.Game(), eKind, nullptr) != State::Whole) {
        return Refused(Why::BadStash);
    }
    Pending tEarlier;
    const Recovered tBefore = RecoverHeld(tLock, eKind, &tEarlier);
    Written t = WritePairHeld(tLock, eKind, sName, aCharacter, pStash, tBefore, tEarlier);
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
    const Fingerprint tNow = PrintOf(Load(CharacterPath(tLock, sName)));
    if (tNow.eIs != Fingerprint::Is::There) {
        return false;
    }
    SeenList aList = ReadSeen(tLock);
    const auto it = FindSeen(aList, sName);
    const bool bKnown = it != aList.end();
    if (bKnown && (Same(tNow, it->tDisk) || Same(tNow, it->tNext))) {
        return false;
    }
    (void)NoteSeen(tLock, sName, tNow, tNow);
    Stash tStash;
    const Loaded tFile = Load(PathOf(tLock, StashName(eKind)));
    return bKnown && tFile.eIs == Loaded::Is::Read && Parse(tFile.aBytes, tLock.Game(), eKind, &tStash) == State::Whole && !IsEmpty(tStash);
}

void NoteWrite(const Lock& tLock, const std::string& sName, const Bytes& aCharacter) {
    Guard tGuard(Mutex());
    if (tLock.IsHeld() && IsName(sName)) {
        (void)NoteSeen(tLock, sName, PrintOf(Load(CharacterPath(tLock, sName))), FingerprintOf(aCharacter.data(), aCharacter.size()));
    }
}

void Forget(const Lock& tLock, const std::string& sName) {
    Guard tGuard(Mutex());
    if (!tLock.IsHeld()) {
        return;
    }
    SeenList aList = ReadSeen(tLock);
    const auto it = FindSeen(aList, sName);
    if (it == aList.end()) {
        return;
    }
    aList.erase(it);
    if (!WriteSeen(tLock, aList)) {
        (void)Delete(tLock, PathOf(tLock, kSeenName));
    }
}

void MakeNew(const Lock& tLock, const std::vector<std::string>& aNames) {
    Guard tGuard(Mutex());
    if (!tLock.IsHeld()) {
        return;
    }
    SeenList aList = ReadSeen(tLock);
    for (const std::string& sName : aNames) {
        if (IsName(sName)) {
            const Fingerprint tNow = PrintOf(Load(CharacterPath(tLock, sName)));
            SetSeen(&aList, sName, tNow, tNow);
        }
    }
    if (!WriteSeen(tLock, aList)) {
        (void)Delete(tLock, PathOf(tLock, kSeenName));
    }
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
    GetPrivateProfileStringA(kSwitchSection, SwitchKey(sGame).c_str(), kOnByDefault ? "1" : "0", szValue, sizeof(szValue), POSIX_SettingsFile());
    return strcmp(szValue, "1") == 0;
}

bool SetOn(const std::string& sGame, bool bOn) {
    return IsGame(sGame) && WritePrivateProfileStringA(kSwitchSection, SwitchKey(sGame).c_str(), bOn ? "1" : "0", POSIX_SettingsFile()) != 0;
}

}  // namespace StashFile

#endif  // !defined(_WIN32) && D2_BACKEND_POSIX
