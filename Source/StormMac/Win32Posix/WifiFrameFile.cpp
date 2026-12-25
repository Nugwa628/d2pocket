// Wi-Fi play: the host's frame file and the host's rules (WifiFrameFile.h).
#if 0  // the build looks for this include and then leaves d2_platform.h out (_reads_host in cmake/linux-modern.cmake)
#include "Source/StormMac/Win32Posix/Win32PosixHost.h"
#endif
#if D2_WIFI_PLAY

#include "Source/StormMac/Win32Posix/WifiFrameFile.h"

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <new>

#include "Source/StormMac/Win32Posix/PhoneSetupInternal.h"
#include "Source/StormMac/Win32Posix/WifiKill.h"

namespace Win32Posix::Wifi {

// ---- for both files ----

namespace OnDisk {

bool PutText(ByteWriter* pw, const std::string& s) {
    if (s.size() > UINT8_MAX) {
        return false;
    }
    pw->U8((uint8_t)s.size());
    pw->Raw((const uint8_t*)s.data(), s.size());
    return true;
}
std::string GetText(ByteReader* pr) {
    std::string s(pr->U8(), '\0');
    pr->Raw((uint8_t*)&s[0], s.size());
    return s;
}
void PutSecret(ByteWriter* pw, const Secret& t) {
    pw->Raw(t.aId.data(), t.aId.size());
    pw->Raw(t.aKey.data(), t.aKey.size());
}
void GetSecret(ByteReader* pr, Secret* pt) {
    pr->Raw(pt->aId.data(), pt->aId.size());
    pr->Raw(pt->aKey.data(), pt->aKey.size());
}
bool GetFlag(ByteReader* pr, bool* pb) {
    const uint8_t n = pr->U8();
    *pb = n == 1;
    return n <= 1;
}

namespace {

constexpr int kMostTries = 100;  // after EINTR

// False: no memory.
bool Resize(Bytes* pa, size_t n) {
    try {
        pa->resize(n);
        return true;
    } catch (const std::bad_alloc&) {
        return false;
    }
}

}  // namespace

State ReadAll(const std::string& sPath, size_t nMost, Bytes* pa, int* pnError) {
    pa->clear();
    *pnError = 0;
    int nFd, nTries = 0;
    do {
        nFd = open(sPath.c_str(), O_RDONLY | O_NONBLOCK | O_CLOEXEC);
    } while (nFd < 0 && errno == EINTR && ++nTries < kMostTries);
    if (nFd < 0) {
        *pnError = errno == ENOENT ? 0 : errno;
        return errno == ENOENT ? State::Missing : State::NotNow;
    }
    struct stat tStat;
    bool bOurs = true;
    if (fstat(nFd, &tStat) != 0) {
        *pnError = errno;
    } else {
        bOurs = S_ISREG(tStat.st_mode) && (uint64_t)tStat.st_size <= nMost;
    }
    size_t nSize = 0;
    if (!*pnError && bOurs && !Resize(pa, (size_t)tStat.st_size + 1)) {  // the byte more finds the end without growing
        *pnError = ENOMEM;
    }
    while (!*pnError && bOurs) {
        if (nSize == pa->size() && !Resize(pa, std::min(nSize * 2, nMost + 1))) {
            *pnError = ENOMEM;
            break;
        }
        const ssize_t n = read(nFd, pa->data() + nSize, pa->size() - nSize);
        if (n == 0) {
            break;
        }
        if (n > 0) {
            nSize += (size_t)n;
            bOurs = nSize <= nMost;
        } else if (errno != EINTR || ++nTries >= kMostTries) {
            *pnError = errno;
        }
    }
    close(nFd);
    pa->resize(*pnError || !bOurs ? 0 : nSize);
    return *pnError ? State::NotNow : bOurs ? State::Whole : State::Damaged;
}

namespace {

const char* LeafOf(const std::string& s) {  // of a folder with its '/'. Needs no memory: a file may be open
    return s.c_str() + (s.size() < 2 ? 0 : s.rfind('/', s.size() - 2) + 1);
}

int SyncAt(const std::string& sPath, int nFlags) {
    int nError, nTries = 0;
    do {
        const int nFd = open(sPath.c_str(), O_RDONLY | O_NONBLOCK | O_CLOEXEC | nFlags);
        nError = nFd < 0 || KillPoint::Moment(KillPoint::Kind::Sync, LeafOf(sPath), [&] { return fsync(nFd); }) != 0 ? errno : 0;
        if (nFd >= 0) {
            close(nFd);
        }
    } while (nError == EINTR && ++nTries < kMostTries);
    return nError;
}

// All of p at nAt, synced. Closes nFd.
int WriteAndClose(const std::string& sPath, int nFd, const uint8_t* p, size_t n, size_t nAt) {
    int nError = nFd < 0 ? errno : 0, nTries = 0;
    while (n && !nError) {
        const ssize_t nDone = KillPoint::Moment(
            KillPoint::Kind::Write, LeafOf(sPath), [&] { return pwrite(nFd, p, n, (off_t)nAt); }, [&] { (void)!pwrite(nFd, p, n / 2, (off_t)nAt); });
        if (nDone > 0) {
            p += nDone;
            n -= (size_t)nDone;
            nAt += (size_t)nDone;
        } else if (nDone == 0 || errno != EINTR || ++nTries >= kMostTries) {
            nError = nDone < 0 ? errno : EIO;
        }
    }
    while (!nError && KillPoint::Moment(KillPoint::Kind::Sync, LeafOf(sPath), [&] { return fsync(nFd); }) != 0) {
        nError = errno == EINTR && ++nTries < kMostTries ? 0 : errno;
    }
    if (nFd >= 0 && close(nFd) != 0 && !nError) {
        nError = errno;
    }
    return nError;
}

}  // namespace

int SyncFolderOf(const std::string& sPath) {
    const int nError = SyncAt(sPath.substr(0, sPath.rfind('/') + 1), O_DIRECTORY);
    switch (nError) {  // the same list as for the stash: a disk that fails or is full, or a shortage that passes
    case EIO:
    case EINTR:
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

int SyncFile(const std::string& sPath) {
    const int nError = SyncAt(sPath, 0);
    return nError == ENOENT ? 0 : nError;
}

int WriteInPlace(const std::string& sPath, const uint8_t* p, size_t n, size_t nAt) {
    return WriteAndClose(sPath, open(sPath.c_str(), O_WRONLY | O_NOFOLLOW | O_CLOEXEC), p, n, nAt);
}

std::recursive_mutex& OneAtATime() {
    static std::recursive_mutex* s_p = new std::recursive_mutex;
    return *s_p;
}

int SyncPair(const std::string& sSaveFolder, const std::string& sName, bool bHardcore) {
    const std::string sStash = bHardcore ? "SharedStash-Hardcore.d2pstash" : "SharedStash-Softcore.d2pstash";
    DIR* pDir = opendir(sSaveFolder.c_str());
    if (!pDir) {
        return errno;
    }
    int nError = 0;
    errno = 0;
    while (const dirent* p = nError ? nullptr : readdir(pDir)) {
        if (strcasecmp(p->d_name, (sName + ".d2s").c_str()) == 0 || strcasecmp(p->d_name, sStash.c_str()) == 0) {
            nError = SyncFile(sSaveFolder + "/" + p->d_name);
            if (nError == EACCES || nError == EPERM || nError == ELOOP || nError == ENXIO) {
                nError = 0;  // refused for good: Found says so
            }
        }
        errno = 0;
    }
    nError = nError ? nError : errno;
    closedir(pDir);
    return nError ? nError : SyncFolderOf(sSaveFolder + "/");
}

void Grow(Age* pt, int64_t nNow) {
    constexpr int64_t kDay = seconds(hours(24)).count();
    // Unsigned: a file may name any time.
    const uint32_t n = nNow <= pt->nSeen ? 0 : (uint32_t)std::min((uint64_t)nNow - (uint64_t)pt->nSeen, (uint64_t)kDay);
    for (uint32_t* p : {&pt->nAll, &pt->nKept}) {
        *p += std::min(n, UINT32_MAX - *p);
    }
    pt->nSeen = nNow;
}

bool IsOver(const Age& t) { return t.nKept >= seconds(kKeptFor).count() || t.nAll >= seconds(kKeptAtMost).count(); }

}  // namespace OnDisk

// ---- the frame file ----

namespace FrameFile {

namespace {

using OnDisk::State;

// Every later version keeps: mark, version, size, kinds and the two marks of MarkDone where they are, and as the last four bytes
// the CRC-32 of all before them, with the marks taken as zero.
//   0  "D2PFRAME"   8 u32 version   12 u32 size   16 u32 kinds (1 a softcore own pair is in it, 2 a hardcore one)
//  20  8 bytes for the softcore pair, 8 for the hardcore one: zero, or kDone
//  36  the content
constexpr char kMark[] = "D2PFRAME";
constexpr uint8_t kDone[8] = {'W', 'R', 'I', 'T', 'T', 'E', 'N', '.'};
constexpr uint32_t kVersion = 1;
constexpr size_t kKindsAt = 16;
constexpr size_t kDoneAt = 20;
constexpr size_t kHead = 36;
constexpr char kEnd[] = ".d2pframe";

uint32_t WordAt(const Bytes& a, size_t n) { return ByteReader(a.data() + n, 4).U32(); }

void PutWord(Bytes* pa, size_t nAt, uint32_t n) {
    for (int i = 0; i < 4; i++) {
        (*pa)[nAt + i] = (uint8_t)(n >> 8 * i);
    }
}

uint32_t KindOf(const Kept& t) { return !t.bOwn ? 0 : t.bHardcore ? 2 : 1; }

uint32_t SumOf(const Bytes& a) {
    const uint8_t aZero[2 * sizeof(kDone)] = {};
    uint32_t n = PhoneSetup::Crc32(0, a.data(), kDoneAt);
    n = PhoneSetup::Crc32(n, aZero, sizeof(aZero));
    return PhoneSetup::Crc32(n, a.data() + kHead, a.size() - 4 - kHead);
}

// A write of the mark that was cut in the middle counts: MarkDone is called only when the pair is safe.
bool ReadDone(const uint8_t* p, bool* pbDone) {
    *pbDone = false;
    for (size_t i = 0; i < sizeof(kDone); i++) {
        if (p[i] && p[i] != kDone[i]) {
            return false;
        }
        *pbDone = *pbDone || p[i];
    }
    return true;
}

// *pbNewer: the bundle is whole, and only a later D2Pocket can read it.
bool ReadKept(ByteReader* pr, Kept* pt, bool* pbNewer) {
    bool bOk = OnDisk::GetFlag(pr, &pt->bOwn);
    bOk = OnDisk::GetFlag(pr, &pt->bHardcore) && bOk;
    pt->tOwner.sName = OnDisk::GetText(pr);
    pt->tOwner.nClass = pr->U32();
    pt->tOwner.nMade = pr->U32();
    pt->sHost = OnDisk::GetText(pr);
    OnDisk::GetSecret(pr, &pt->tCollect);
    pt->nSaved = (int64_t)pr->U64();
    pt->tAge.nAll = pr->U32();
    pt->tAge.nKept = pr->U32();
    pt->tAge.nSeen = (int64_t)pr->U64();
    pt->nHosting = pr->U64();
    pt->nSeat = pr->U32();
    pt->nNumber = pr->U32();
    pt->aBase.resize(pr->U8());
    for (PairPrint& tPair : pt->aBase) {
        pr->Raw(tPair.tCharacter.data(), tPair.tCharacter.size());
        pr->Raw(tPair.tStash.data(), tPair.tStash.size());
    }
    const size_t nPacked = pr->U32();
    if (!bOk || !pr->Ok() || nPacked > pr->Left() || nPacked > kMostPacked || pt->aBase.empty() == pt->bOwn) {
        return false;
    }
    Bytes aPacked(nPacked);
    pr->Raw(aPacked.data(), nPacked);
    Bundle tBundle;
    const Reading eReading = Unpack(aPacked.data(), nPacked, &tBundle);
    pt->pPacked = std::make_shared<const Bytes>(std::move(aPacked));
    *pbNewer = eReading == Reading::Newer;
    if (eReading == Reading::Good) {
        if (tBundle.nHosting != pt->nHosting || tBundle.nSeat != pt->nSeat || tBundle.nNumber != pt->nNumber) {
            return false;
        }
        pt->pBundle = std::make_shared<const Bundle>(std::move(tBundle));
    }
    return eReading != Reading::Broken;
}

bool ReadAsideName(const std::string& s, Aside* pt);
// What a kill left of one that was being written. It is written again under another name.
void DeleteHalfAsides(const std::string& sPath, const std::string& sGame) {
    const std::string sFolder = sPath.substr(0, sPath.rfind('/')), sEnd = std::string(kEnd) + ".d2pnew";
    std::vector<std::string> as;
    if (DIR* pDir = opendir(sFolder.c_str())) {
        while (const dirent* p = readdir(pDir)) {
            const std::string s = p->d_name;
            Aside t;
            if (s.size() > sEnd.size() && s.compare(s.size() - sEnd.size(), std::string::npos, sEnd) == 0 && ReadAsideName(s.substr(0, s.size() - 7), &t) &&
                t.sGame == sGame) {
                as.push_back(s);
            }
        }
        closedir(pDir);
    }
    for (const std::string& s : as) {
        unlink((sFolder + "/" + s).c_str());
    }
}

// A name beside sPath that nothing has yet.
int AsidePath(const std::string& sPath, int64_t nNow, std::string* psAside) {
    const std::string sStart = sPath.substr(0, sPath.size() - strlen(kEnd)) + "-Aside-" + std::to_string(nNow);
    for (int i = 0; i < 1000; i++) {
        *psAside = sStart + (i ? "-" + std::to_string(i) : "") + kEnd;
        struct stat tStat;
        if (lstat(psAside->c_str(), &tStat) != 0) {
            return errno == ENOENT ? 0 : errno;
        }
    }
    return EEXIST;
}

}  // namespace

bool AddBase(std::vector<PairPrint>* pa, const PairPrint& t) {
    const auto IsIt = [&](const PairPrint& tPair) { return tPair.tCharacter == t.tCharacter && tPair.tStash == t.tStash; };
    if (std::any_of(pa->begin(), pa->end(), IsIt)) {
        return true;
    }
    if (pa->size() >= kMostBases) {
        return false;
    }
    pa->push_back(t);
    return true;
}

void AddDone(std::vector<Done>* pa, const Secret& tCollect, int64_t nNow) {
    Done t;
    t.tCollect = tCollect;
    t.tAge.nSeen = nNow;
    pa->push_back(t);
    if (pa->size() > kMostDoneSecrets) {
        pa->erase(pa->begin());
    }
}

bool Fill(Kept* pt, Bundle tBundle) {
    Bytes aPacked;
    if (!Pack(&tBundle, &aPacked)) {
        return false;
    }
    pt->nHosting = tBundle.nHosting;
    pt->nSeat = tBundle.nSeat;
    pt->nNumber = tBundle.nNumber;
    pt->pPacked = std::make_shared<const Bytes>(std::move(aPacked));
    pt->pBundle = std::make_shared<const Bundle>(std::move(tBundle));
    return true;
}

std::string PathOf(const std::string& sFolder, const std::string& sGame) {
    return sFolder + "/WifiFrame" + (sGame.empty() ? "" : "-" + sGame) + kEnd;
}

bool Build(const Frame& t, const std::string& sGame, Bytes* paBuilt) {
    if (t.aKept.size() > kMostKeptSaves || t.aDone.size() > kMostDoneSecrets) {
        return false;
    }
    Bytes a;
    ByteWriter w(&a);
    w.Raw((const uint8_t*)kMark, 8);
    w.U32(kVersion);
    a.resize(kHead);
    if (!OnDisk::PutText(&w, sGame)) {
        return false;
    }
    w.U64(t.nHosting);
    w.U32(t.nFrame);
    w.U32((uint32_t)t.aKept.size());
    uint32_t nKinds = 0;
    for (const Kept& e : t.aKept) {
        const uint32_t nKind = KindOf(e);
        if ((nKinds & nKind) || !e.pPacked || e.aBase.empty() == e.bOwn || e.aBase.size() > UINT8_MAX) {
            return false;
        }
        nKinds |= nKind;
        w.U8(e.bOwn);
        w.U8(e.bHardcore);
        bool bOk = OnDisk::PutText(&w, e.tOwner.sName);
        w.U32(e.tOwner.nClass);
        w.U32(e.tOwner.nMade);
        bOk = OnDisk::PutText(&w, e.sHost) && bOk;
        OnDisk::PutSecret(&w, e.tCollect);
        w.U64((uint64_t)e.nSaved);
        w.U32(e.tAge.nAll);
        w.U32(e.tAge.nKept);
        w.U64((uint64_t)e.tAge.nSeen);
        w.U64(e.nHosting);
        w.U32(e.nSeat);
        w.U32(e.nNumber);
        w.U8((uint8_t)e.aBase.size());
        for (const PairPrint& tPair : e.aBase) {
            w.Raw(tPair.tCharacter.data(), tPair.tCharacter.size());
            w.Raw(tPair.tStash.data(), tPair.tStash.size());
        }
        w.U32((uint32_t)e.pPacked->size());
        w.Raw(e.pPacked->data(), e.pPacked->size());
        if (!bOk) {
            return false;
        }
    }
    w.U32((uint32_t)t.aDone.size());
    for (const Done& e : t.aDone) {
        OnDisk::PutSecret(&w, e.tCollect);
        w.U32(e.tAge.nAll);
        w.U64((uint64_t)e.tAge.nSeen);
    }
    if (a.size() + 4 > kMostBytes) {
        return false;
    }
    a.resize(a.size() + 4);
    PutWord(&a, 12, (uint32_t)a.size());
    PutWord(&a, kKindsAt, nKinds);
    PutWord(&a, a.size() - 4, SumOf(a));
    *paBuilt = std::move(a);
    return true;
}

Loaded Parse(const Bytes& a, const std::string& sGame) {
    Loaded t;
    t.eState = State::Damaged;
    if (a.size() < kHead + 4 || memcmp(a.data(), kMark, 8) != 0 || WordAt(a, 12) != a.size() || WordAt(a, a.size() - 4) != SumOf(a)) {
        return t;
    }
    std::array<bool, 2> abDone;
    if (!ReadDone(a.data() + kDoneAt, &abDone[0]) || !ReadDone(a.data() + kDoneAt + sizeof(kDone), &abDone[1])) {
        return t;
    }
    const uint32_t nVersion = WordAt(a, 8), nKinds = WordAt(a, kKindsAt);
    t.abOwn = {(nKinds & 1) && !abDone[0], (nKinds & 2) && !abDone[1]};
    if (nVersion != kVersion) {
        t.eState = nVersion > kVersion ? State::TooNew : State::Damaged;
        return t;
    }
    ByteReader r(a.data() + kHead, a.size() - kHead - 4);
    bool bOk = OnDisk::GetText(&r) == sGame, bTooNew = false;
    t.tFrame.nHosting = r.U64();
    t.tFrame.nFrame = r.U32();
    uint32_t nSeen = 0;
    const uint32_t nKept = r.U32();
    bOk = bOk && nKept <= kMostKeptSaves;
    for (uint32_t n = nKept; n && bOk && r.Ok(); n--) {
        Kept tKept;
        bool bNewer = false;
        bOk = ReadKept(&r, &tKept, &bNewer);
        const uint32_t nKind = KindOf(tKept);
        bOk = bOk && !(nSeen & nKind);
        nSeen |= nKind;
        if (!tKept.bOwn || !abDone[tKept.bHardcore]) {
            bTooNew = bTooNew || (tKept.bOwn && bNewer);
            t.tFrame.aKept.push_back(std::move(tKept));
        }
    }
    const uint32_t nDone = bOk ? r.U32() : 0;
    bOk = bOk && nDone <= kMostDoneSecrets;
    for (uint32_t n = nDone; n && bOk && r.Ok(); n--) {
        Done e;
        OnDisk::GetSecret(&r, &e.tCollect);
        e.tAge.nAll = e.tAge.nKept = r.U32();
        e.tAge.nSeen = (int64_t)r.U64();
        t.tFrame.aDone.push_back(e);
    }
    if (bOk && r.Ok() && !r.Left() && nSeen == nKinds) {
        t.eState = bTooNew ? State::TooNew : State::Whole;
    }
    return t;
}

Loaded Load(const std::string& sPath, const std::string& sGame) {
    const std::lock_guard<std::recursive_mutex> tGuard(OnDisk::OneAtATime());
    Bytes a;
    Loaded t;
    t.eState = OnDisk::ReadAll(sPath, kMostBytes, &a, &t.nError);
    if (t.eState == State::NotNow) {
        return t;
    }
    if (t.eState == State::Whole) {
        try {
            t = Parse(a, sGame);
        } catch (const std::bad_alloc&) {
            t = {};
            t.eState = State::NotNow;
            t.nError = ENOMEM;
            return t;
        }
    }
    // Whoever wrote it, or took it away, may have been killed before it was synced.
    if (t.eState == State::Whole && std::any_of(a.begin() + kDoneAt, a.begin() + kHead, [](uint8_t n) { return n != 0; })) {
        for (const size_t nAt : {kDoneAt, kDoneAt + sizeof(kDone)}) {
            if (std::any_of(a.begin() + (long)nAt, a.begin() + (long)(nAt + sizeof(kDone)), [](uint8_t n) { return n != 0; })) {
                t.nError = t.nError ? t.nError : OnDisk::WriteInPlace(sPath, kDone, sizeof(kDone), nAt);
            }
        }
    }
    t.nError = t.nError ? t.nError : OnDisk::SyncFile(sPath);
    t.nError = t.nError ? t.nError : OnDisk::SyncFolderOf(sPath);
    if (t.nError) {
        t.eState = State::NotNow;
        t.tFrame = {};
    }
    return t;
}

int Save(const std::string& sPath, const Bytes& aBuilt, bool* pbMayBeThere) {
    const std::lock_guard<std::recursive_mutex> tGuard(OnDisk::OneAtATime());
    if (pbMayBeThere) {
        *pbMayBeThere = false;
    }
    const std::string sNew = sPath + ".d2pnew";
    const auto Open = [&] { return open(sNew.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0600); };
    int nFd = Open();
    if (nFd < 0 && errno == EEXIST) {  // from a program that was killed, perhaps with other rights
        unlink(sNew.c_str());
        nFd = Open();
    }
    int nError = OnDisk::WriteAndClose(sNew, nFd, aBuilt.data(), aBuilt.size(), 0);
    if (!nError && KillPoint::Moment(KillPoint::Kind::Rename, OnDisk::LeafOf(sPath), [&] { return rename(sNew.c_str(), sPath.c_str()); }) != 0) {
        nError = errno;
    }
    if (nError) {
        unlink(sNew.c_str());
        return nError;
    }
    if (pbMayBeThere) {
        *pbMayBeThere = true;  // before the next step, which may throw for want of memory
    }
    nError = OnDisk::SyncFolderOf(sPath);
    if (pbMayBeThere) {
        *pbMayBeThere = nError != 0;
    }
    return nError;
}

int MarkDone(const std::string& sPath, bool bHardcore) {
    const std::lock_guard<std::recursive_mutex> tGuard(OnDisk::OneAtATime());
    const int nFd = open(sPath.c_str(), O_RDONLY | O_CLOEXEC);
    if (nFd < 0) {
        return errno;
    }
    Bytes aHead(kHead);
    const ssize_t n = pread(nFd, aHead.data(), aHead.size(), 0);
    const int nError = n < 0 ? errno : 0;
    close(nFd);
    if (nError) {
        return nError;
    }
    if (n != (ssize_t)kHead || memcmp(aHead.data(), kMark, 8) != 0 || WordAt(aHead, 8) != kVersion || !(WordAt(aHead, kKindsAt) & (bHardcore ? 2u : 1u))) {
        return EINVAL;
    }
    return OnDisk::WriteInPlace(sPath, kDone, sizeof(kDone), kDoneAt + (bHardcore ? sizeof(kDone) : 0));
}

int PutAside(const std::string& sPath, int64_t nNow) {
    const std::lock_guard<std::recursive_mutex> tGuard(OnDisk::OneAtATime());
    std::string sAside;
    if (const int nError = AsidePath(sPath, nNow, &sAside)) {
        return nError;
    }
    const auto Rename = [&] { return rename(sPath.c_str(), sAside.c_str()); };
    return KillPoint::Moment(KillPoint::Kind::Rename, OnDisk::LeafOf(sAside), Rename) != 0 ? errno : OnDisk::SyncFolderOf(sPath);
}

int PutOwnAside(const std::string& sPath, const std::string& sGame, const Kept& tOwn, int64_t nNow) {
    const std::lock_guard<std::recursive_mutex> tGuard(OnDisk::OneAtATime());
    Frame tAlone;
    tAlone.nHosting = tOwn.nHosting;
    tAlone.aKept.push_back(tOwn);
    Bytes a;
    std::string sAside;
    if (!Build(tAlone, sGame, &a)) {
        return EINVAL;
    }
    DeleteHalfAsides(sPath, sGame);
    int nError = AsidePath(sPath, nNow, &sAside);
    nError = nError ? nError : Save(sAside, a);
    return nError ? nError : MarkDone(sPath, tOwn.bHardcore);
}

namespace {

// "WifiFrame[-<game>]-Aside-<seconds>[-<n>].d2pframe"
bool ReadAsideName(const std::string& s, Aside* pt) {
    static const std::string sStart = "WifiFrame", sMark = "-Aside-";
    const size_t nMark = s.rfind(sMark), nEnd = s.size() - strlen(kEnd);
    if (s.compare(0, sStart.size(), sStart) != 0 || s.size() <= strlen(kEnd) || s.compare(nEnd, std::string::npos, kEnd) != 0 || nMark == std::string::npos ||
        nMark < sStart.size() || (nMark > sStart.size() && (s[sStart.size()] != '-' || nMark == sStart.size() + 1))) {
        return false;
    }
    pt->sFile = s;
    pt->sGame = nMark == sStart.size() ? "" : s.substr(sStart.size() + 1, nMark - sStart.size() - 1);
    const std::string sTime = s.substr(nMark + sMark.size(), nEnd - nMark - sMark.size());
    pt->nSince = atoll(sTime.c_str());
    return !sTime.empty() && sTime.find_first_not_of("0123456789-") == std::string::npos;
}
bool LoadAside(const std::string& sFolder, Aside* pt, Kept* ptOwn) {
    Aside tName;
    const Loaded t = ReadAsideName(pt->sFile, &tName) ? Load(sFolder + "/" + pt->sFile, tName.sGame) : Loaded();
    const auto it = std::find_if(t.tFrame.aKept.begin(), t.tFrame.aKept.end(), [](const Kept& e) { return e.bOwn && e.pBundle; });
    if (t.eState != State::Whole || it == t.tFrame.aKept.end()) {
        return false;
    }
    *pt = tName;
    pt->sCharacter = it->tOwner.sName;
    pt->bHardcore = it->bHardcore;
    *ptOwn = *it;
    return true;
}

}  // namespace

bool AsideFiles(const std::string& sFolder, const std::string& sGame, std::vector<std::string>* pasFiles) {
    pasFiles->clear();
    DIR* pDir = opendir(sFolder.c_str());
    if (!pDir) {
        return errno == ENOENT;
    }
    errno = 0;
    while (const dirent* p = readdir(pDir)) {
        Aside t;
        if (ReadAsideName(p->d_name, &t) && t.sGame == sGame) {
            pasFiles->push_back(t.sFile);
        }
        errno = 0;
    }
    const bool bAll = errno == 0;
    closedir(pDir);
    std::sort(pasFiles->begin(), pasFiles->end());
    return bAll;
}
std::string WhoseAside(const std::string& sFolder, const std::string& sFile) {
    Aside t;
    Kept tOwn;
    t.sFile = sFile;
    return LoadAside(sFolder, &t, &tOwn) ? t.sCharacter : "";
}

std::vector<Aside> ListAside(const std::string& sFolder) {
    std::vector<Aside> a;
    DIR* pDir = opendir(sFolder.c_str());
    while (const dirent* p = pDir ? readdir(pDir) : nullptr) {
        Aside t;
        Kept tOwn;
        if (ReadAsideName(p->d_name, &t) && LoadAside(sFolder, &t, &tOwn)) {
            a.push_back(std::move(t));
        }
    }
    if (pDir) {
        closedir(pDir);
    }
    std::sort(a.begin(), a.end(), [](const Aside& x, const Aside& y) { return x.nSince != y.nSince ? x.nSince < y.nSince : x.sFile < y.sFile; });
    return a;
}
bool ReadAside(const std::string& sFolder, const Aside& tAside, Bundle* ptPair) {
    Aside t = tAside;
    Kept tOwn;
    if (!LoadAside(sFolder, &t, &tOwn)) {
        return false;
    }
    *ptPair = *tOwn.pBundle;
    return true;
}
bool DeleteAside(const std::string& sFolder, const Aside& tAside) {
    const std::lock_guard<std::recursive_mutex> tGuard(OnDisk::OneAtATime());
    Aside t;
    const std::string sPath = sFolder + "/" + tAside.sFile;
    return ReadAsideName(tAside.sFile, &t) && tAside.sFile.find('/') == std::string::npos && unlink(sPath.c_str()) == 0 && OnDisk::SyncFolderOf(sPath) == 0;
}

// ---- the host's rules ----

StashKind SameOrWhole(bool bAlong, bool bFile, bool bChanged, uint32_t nLastWhole, uint32_t nWritten) {
    if (!bAlong) {
        return StashKind::None;
    }
    return !bFile || bChanged || nLastWhole > nWritten ? StashKind::Whole : StashKind::Same;
}

OwnDo DecideOwn(const Kept& t, const Found& tCharacter, const Found& tStash) {
    if (!t.pBundle || tCharacter.eIs == Found::Is::NotNow) {
        return OwnDo::CantTell;
    }
    const auto IsBase = [&](Print PairPrint::*pt, const Print& tNow) {
        return std::any_of(t.aBase.begin(), t.aBase.end(), [&](const PairPrint& tPair) { return tPair.*pt == tNow; });
    };
    // First: where old and new are the same character, only the stash can tell, and dropping could double what left it.
    if (tCharacter && IsBase(&PairPrint::tCharacter, *tCharacter)) {
        if (t.pBundle->eStash != StashKind::Whole) {
            return OwnDo::Write;
        }
        if (tStash.eIs == Found::Is::NotNow) {
            return OwnDo::CantTell;
        }
        return tStash && (*tStash == t.pBundle->tStash || IsBase(&PairPrint::tStash, *tStash)) ? OwnDo::Write : OwnDo::Aside;
    }
    return tCharacter && *tCharacter == PrintOf(t.pBundle->aCharacter.data(), t.pBundle->aCharacter.size()) ? OwnDo::Drop : OwnDo::Aside;
}

}  // namespace FrameFile

}  // namespace Win32Posix::Wifi

#endif
