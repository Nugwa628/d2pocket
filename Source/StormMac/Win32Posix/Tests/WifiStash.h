// Wi-Fi play, for the tests until StashFile.h is in this tree: the part of it that WifiSaves.cpp calls, with the same promises.
// WritePair puts the whole pair into a pending file first, and Recover finishes that one. As strict as the real one about names, its own
// lock and what it says of a pair that is half in place. What isn't here: old and new formats.
#pragma once

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <string.h>
#include <strings.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <array>
#include <map>
#include <mutex>
#include <string>
#include <vector>

#include "Source/D2Headers/D2SaveSize.h"
#include "Source/StormMac/Win32Posix/WifiBundle.h"
#include "Source/StormMac/Win32Posix/WifiBytes.h"
#include "Source/StormMac/Win32Posix/WifiFrameFile.h"

namespace StashFile {

using Bytes = std::vector<uint8_t>;
using Win32Posix::Wifi::ByteReader;
using Win32Posix::Wifi::ByteWriter;
enum class Kind : uint8_t { Softcore = 0, Hardcore = 1 };
constexpr int kPages = 5;
constexpr int kPageSide = 10;
constexpr uint8_t kMaxStack = 99;
constexpr uint32_t kMaxGold = 12500000;
constexpr size_t kMaxStashBytes = 1 << 20;

inline std::mutex& Mutex() {  // the real one's isn't recursive either
    static std::mutex* s_p = new std::mutex;
    return *s_p;
}
using Guard = std::lock_guard<std::mutex>;

class Lock {
public:
    Lock(const std::string& sSaveDir, const std::string& sGame) : m_sDir(sSaveDir), m_sGame(sGame) {
        const Guard tGuard(Mutex());
        Folder& t = Folders()[m_sDir];
        if (!t.nHolders) {
            t.nFd = open((m_sDir + "/SharedStash.lock").c_str(), O_RDWR | O_CREAT | O_CLOEXEC, 0644);
            m_nError = t.nFd < 0 || flock(t.nFd, LOCK_EX | LOCK_NB) != 0 ? errno : 0;
            if (m_nError) {
                if (t.nFd >= 0) {
                    close(t.nFd);
                }
                return;
            }
        }
        t.nHolders++;
        m_bHeld = true;
    }
    ~Lock();
    Lock(const Lock&) = delete;
    Lock& operator=(const Lock&) = delete;
    bool IsHeld() const { return m_bHeld; }
    int Error() const { return m_nError; }
    const std::string& Dir() const { return m_sDir; }
    const std::string& Game() const { return m_sGame; }

private:
    struct Folder {
        int nFd = -1, nHolders = 0;
    };
    static std::map<std::string, Folder>& Folders() {
        static auto* s_p = new std::map<std::string, Folder>;
        return *s_p;
    }
    std::string m_sDir, m_sGame;
    bool m_bHeld = false;
    int m_nError = 0;
};
// Weak, not inline: ModLibrary.cpp names it from outside, though it never calls it.
__attribute__((weak)) Lock::~Lock() {
    const Guard tGuard(Mutex());
    if (m_bHeld && --Folders()[m_sDir].nHolders == 0) {
        close(Folders()[m_sDir].nFd);
    }
}

using Code = std::array<char, 4>;
struct Item {
    Code tCode{};
    uint8_t nWidth = 1, nHeight = 1, nX = 0, nY = 0;
    Bytes aBytes;
};
struct Stack {
    Code tCode{};
    uint8_t nCount = 0;
};
struct Stash {
    uint32_t nTables = 0, nGold = 0;
    std::array<std::vector<Item>, kPages> aPages;
    std::vector<Stack> aStacks;
};
enum class State : uint8_t { Missing, Whole, Damaged, TooNew, NotNow };

inline bool IsEmpty(const Stash& t) {
    return !t.nGold && t.aStacks.empty() && std::all_of(t.aPages.begin(), t.aPages.end(), [](const auto& a) { return a.empty(); });
}
inline bool AllFit(const std::vector<Item>& aPage) {
    bool aab[kPageSide][kPageSide] = {};
    for (const Item& t : aPage) {
        if (!t.nWidth || !t.nHeight || t.nX + t.nWidth > kPageSide || t.nY + t.nHeight > kPageSide) {
            return false;
        }
        for (int y = t.nY; y < t.nY + t.nHeight; y++) {
            for (int x = t.nX; x < t.nX + t.nWidth; x++) {
                if (aab[y][x]) {
                    return false;
                }
                aab[y][x] = true;
            }
        }
    }
    return true;
}

// Mark, size, content, SHA-256.
inline Bytes Framed(const char* szMark, const Bytes& aInside) {
    Bytes a;
    ByteWriter w(&a);
    w.Raw((const uint8_t*)szMark, 8);
    w.U32((uint32_t)aInside.size());
    w.Raw(aInside.data(), aInside.size());
    const auto tSum = Win32Posix::Wifi::PrintOf(a.data(), a.size());
    w.Raw(tSum.data(), tSum.size());
    return a;
}
inline bool Unframed(const char* szMark, const Bytes& a, Bytes* paInside) {
    if (a.size() < 44 || memcmp(a.data(), szMark, 8) != 0 || ByteReader(a.data() + 8, 4).U32() != a.size() - 44) {
        return false;
    }
    const auto tSum = Win32Posix::Wifi::PrintOf(a.data(), a.size() - 32);
    paInside->assign(a.begin() + 12, a.end() - 32);
    return std::equal(tSum.begin(), tSum.end(), a.end() - 32);
}
inline void PutBytes(ByteWriter* pw, const Bytes& a) {
    pw->U32((uint32_t)a.size());
    pw->Raw(a.data(), a.size());
}
inline Bytes GetBytes(ByteReader* pr) {
    const size_t n = pr->U32();
    Bytes a(n <= pr->Left() ? n : 0);
    pr->Raw(a.data(), n);
    return a;
}

inline bool Build(const Stash& t, const std::string& sGame, Kind eKind, Bytes* paBytes) {
    Bytes a;
    ByteWriter w(&a);
    (void)Win32Posix::Wifi::OnDisk::PutText(&w, sGame);
    w.U8((uint8_t)eKind);
    w.U32(t.nTables);
    w.U32(t.nGold);
    for (const auto& aPage : t.aPages) {
        w.U32((uint32_t)aPage.size());
        for (const Item& i : aPage) {
            w.Raw((const uint8_t*)i.tCode.data(), 4);
            w.U8(i.nWidth), w.U8(i.nHeight), w.U8(i.nX), w.U8(i.nY);
            PutBytes(&w, i.aBytes);
        }
    }
    w.U32((uint32_t)t.aStacks.size());
    for (const Stack& i : t.aStacks) {
        w.Raw((const uint8_t*)i.tCode.data(), 4);
        w.U8(i.nCount);
    }
    if (a.size() + 44 > kMaxStashBytes || t.nGold > kMaxGold) {
        return false;
    }
    *paBytes = Framed("D2PSTASH", a);
    return true;
}
inline State Parse(const Bytes& aBytes, const std::string& sGame, Kind eKind, Stash* ptStash) {
    Bytes a;
    if (aBytes.size() > kMaxStashBytes || !Unframed("D2PSTASH", aBytes, &a)) {
        return State::Damaged;
    }
    ByteReader r(a.data(), a.size());
    Stash t;
    bool bOk = Win32Posix::Wifi::OnDisk::GetText(&r) == sGame;
    bOk = r.U8() == (uint8_t)eKind && bOk;
    t.nTables = r.U32();
    t.nGold = r.U32();
    for (auto& aPage : t.aPages) {
        for (uint32_t n = r.U32(); n && r.Ok(); n--) {
            Item i;
            r.Raw((uint8_t*)i.tCode.data(), 4);
            i.nWidth = r.U8(), i.nHeight = r.U8(), i.nX = r.U8(), i.nY = r.U8();
            i.aBytes = GetBytes(&r);
            aPage.push_back(std::move(i));
        }
    }
    for (uint32_t n = r.U32(); n && r.Ok(); n--) {
        Stack i;
        r.Raw((uint8_t*)i.tCode.data(), 4);
        i.nCount = r.U8();
        bOk = bOk && i.nCount && i.nCount <= kMaxStack;
        t.aStacks.push_back(i);
    }
    if (!bOk || !r.Ok() || r.Left() || t.nGold > kMaxGold) {
        return State::Damaged;
    }
    if (ptStash) {
        *ptStash = std::move(t);
    }
    return State::Whole;
}
using ItemCheck = bool (*)(const Item& tItem, void* pUser);
inline State Check(const Bytes& a, const std::string& sGame, Kind eKind, ItemCheck pfnItem = nullptr, void* pUser = nullptr) {
    Stash t;
    const State e = Parse(a, sGame, eKind, &t);
    for (const auto& aPage : t.aPages) {
        if (!AllFit(aPage) || (pfnItem && !std::all_of(aPage.begin(), aPage.end(), [&](const Item& i) { return pfnItem(i, pUser); }))) {
            return State::Damaged;
        }
    }
    return e;
}
struct Opened {
    std::array<bool, kPages> abPages{};
    std::vector<Code> aStacks;
    bool bGold = false;
};
inline bool SameExcept(const Bytes& aOld, const Bytes& aNew, const std::string& sGame, Kind eKind, const Opened& tOpened) {
    Stash tOld, tNew;
    if (Parse(aOld, sGame, eKind, &tOld) != State::Whole || Parse(aNew, sGame, eKind, &tNew) != State::Whole || tOld.nTables != tNew.nTables ||
        (!tOpened.bGold && tOld.nGold != tNew.nGold)) {
        return false;
    }
    const auto IsSame = [](const Item& a, const Item& b) { return a.tCode == b.tCode && a.nX == b.nX && a.nY == b.nY && a.aBytes == b.aBytes; };
    for (size_t i = 0; i < tOld.aPages.size(); i++) {
        const auto &a = tOld.aPages[i], &b = tNew.aPages[i];
        if (!tOpened.abPages[i] && !std::equal(a.begin(), a.end(), b.begin(), b.end(), IsSame)) {
            return false;
        }
    }
    std::map<Code, int> tCounts;
    for (const Stack& i : tOld.aStacks) {
        tCounts[i.tCode] += i.nCount;
    }
    for (const Stack& i : tNew.aStacks) {
        tCounts[i.tCode] -= i.nCount;
    }
    return std::all_of(tCounts.begin(), tCounts.end(), [&](const auto& i) {
        return !i.second || std::find(tOpened.aStacks.begin(), tOpened.aStacks.end(), i.first) != tOpened.aStacks.end();
    });
}

struct Fingerprint {
    enum class Is : uint8_t { Missing, There, Unreadable };
    Is eIs = Is::Missing;
    uint32_t nSize = 0;
    std::array<uint8_t, 32> aHash{};
};
inline bool Same(const Fingerprint& a, const Fingerprint& b) { return a.eIs == b.eIs && a.eIs != Fingerprint::Is::Unreadable && a.aHash == b.aHash; }
inline Fingerprint FingerprintOf(const void* p, size_t n) {
    Fingerprint t;
    t.eIs = Fingerprint::Is::There;
    t.nSize = (uint32_t)n;
    t.aHash = Win32Posix::Wifi::PrintOf((const uint8_t*)p, n);
    return t;
}
inline Fingerprint FingerprintOf(const Bytes& a) { return FingerprintOf(a.data(), a.size()); }

inline std::string StashPath(const Lock& t, Kind e, const char* szPart = "") {
    return t.Dir() + "/SharedStash-" + szPart + (e == Kind::Hardcore ? "Hardcore" : "Softcore") + ".d2pstash";
}
inline std::string PendingPath(const Lock& t, Kind e) { return StashPath(t, e, "Pending-"); }
inline bool IsName(const std::string& s) { return !s.empty() && s.size() <= 15 && s.find('/') == std::string::npos; }
// This very name, else the first that differs only in upper and lower case.
inline std::string CharacterPath(const Lock& t, const std::string& sName) {
    const std::string sFile = sName + ".d2s";
    std::string sFound;
    DIR* pDir = opendir(t.Dir().c_str());
    while (const dirent* p = pDir ? readdir(pDir) : nullptr) {
        if (sFile == p->d_name) {
            sFound = sFile;
            break;
        }
        if (strcasecmp(p->d_name, sFile.c_str()) == 0 && (sFound.empty() || p->d_name < sFound)) {
            sFound = p->d_name;
        }
    }
    if (pDir) {
        closedir(pDir);
    }
    return t.Dir() + "/" + (sFound.empty() ? sFile : sFound);
}
// 0 or the errno; a missing file has no error and is Missing.
inline int Load(const std::string& sPath, Bytes* pa, Fingerprint* pt) {
    int nError;
    const auto e = Win32Posix::Wifi::OnDisk::ReadAll(sPath, 8 << 20, pa, &nError);
    *pt = Fingerprint();
    if (e == Win32Posix::Wifi::OnDisk::State::Whole) {
        *pt = FingerprintOf(*pa);
    } else if (e != Win32Posix::Wifi::OnDisk::State::Missing) {
        pt->eIs = Fingerprint::Is::Unreadable;
        return nError ? nError : EISDIR;
    }
    return 0;
}
inline State Read(const Lock& tLock, Kind eKind, Stash* ptStash, Fingerprint* ptBase = nullptr, Bytes* paBytes = nullptr) {
    Bytes a;
    Fingerprint t;
    const int nError = Load(StashPath(tLock, eKind), &a, &t);
    const State e = nError ? State::NotNow : t.eIs == Fingerprint::Is::Missing ? State::Missing : Parse(a, tLock.Game(), eKind, ptStash);
    if (ptBase) {
        *ptBase = t;
    }
    if (paBytes) {
        *paBytes = std::move(a);
    }
    return e;
}
struct Pair {
    Fingerprint tCharacter, tStash;
};
inline Pair Fingerprints(const Lock& tLock, Kind eKind, const std::string& sName) {
    Pair t;
    if (!tLock.IsHeld() || !IsName(sName)) {
        t.tCharacter.eIs = t.tStash.eIs = Fingerprint::Is::Unreadable;
        return t;
    }
    Bytes a;
    (void)Load(CharacterPath(tLock, sName), &a, &t.tCharacter);
    (void)Load(StashPath(tLock, eKind), &a, &t.tStash);
    return t;
}

enum class Recovery : uint8_t { Nothing, Finished, SetAside, NoSpace, TooNew };
struct Recovered {
    Recovery eAnswer = Recovery::Nothing;
    std::string sName, sFile;
    int nError = 0;
    bool MayLoad() const { return eAnswer != Recovery::NoSpace && eAnswer != Recovery::TooNew; }
};
enum class Why : uint8_t { None, TooLarge, NoSpace, WriteFailed, OtherPending, StashDamaged, StashTooNew, BadStash, BadName, ChangedOutside, NotLocked };
struct Written {
    bool bSafe = false;
    Why eWhy = Why::None;
    int nError = 0;
    bool bFinished = false;
    std::string sOther;
    Fingerprint tBase;
    std::string sKeptStash, sKeptCharacter, sAsideFile, sAsideName;
};

struct Pending {
    std::string sName;
    Fingerprint tOldCharacter, tOldStash;
    Bytes aCharacter, aStash;
};
// Without FrameFile::Save: that takes OneAtATime, and whoever holds that one calls WritePair.
inline int Replace(const std::string& sPath, const Bytes& a, bool* pbPlaced = nullptr) {
    const std::string sNew = sPath + ".d2pnew";
    unlink(sNew.c_str());
    const int nFd = open(sNew.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0600);
    int nError = nFd < 0 ? errno : 0;
    for (size_t n = 0; !nError && n < a.size();) {
        const ssize_t nDone = pwrite(nFd, a.data() + n, a.size() - n, (off_t)n);
        nError = nDone < 0 ? errno : nDone == 0 ? EIO : 0;
        n += nDone > 0 ? (size_t)nDone : 0;
    }
    if (!nError && fsync(nFd) != 0) {
        nError = errno;
    }
    if (nFd >= 0) {
        close(nFd);
    }
    if (!nError && rename(sNew.c_str(), sPath.c_str()) != 0) {
        nError = errno;
    }
    if (nError) {
        unlink(sNew.c_str());
        return nError;
    }
    if (pbPlaced) {
        *pbPlaced = true;
    }
    return Win32Posix::Wifi::OnDisk::SyncFolderOf(sPath);
}
inline int CopyAside(const std::string& sPath, const char* szWhat) {
    Bytes a;
    Fingerprint t;
    const int nError = Load(sPath, &a, &t);
    std::string sTo;
    struct stat tStat;
    for (int i = 0; sTo.empty() || lstat(sTo.c_str(), &tStat) == 0; i++) {
        sTo = sPath + "." + szWhat + std::to_string(i);
    }
    return nError ? nError : t.eIs == Fingerprint::Is::Missing ? 0 : Replace(sTo, a);
}

// The first table of stash.md 5.3. bSave: called by a WritePair, which goes on afterwards.
inline Recovered RecoverHeld(const Lock& tLock, Kind eKind, Pending* pt) {
    namespace OnDisk = Win32Posix::Wifi::OnDisk;
    Recovered tResult;
    const auto Not = [&](int nError, const std::string& sName) {
        tResult.eAnswer = Recovery::NoSpace;
        tResult.nError = nError;
        tResult.sName = sName;
        return tResult;
    };
    const std::string sPending = PendingPath(tLock, eKind), sStash = StashPath(tLock, eKind);
    Bytes a, aInside;
    Fingerprint tFile;
    if (const int nError = Load(sPending, &a, &tFile)) {
        return Not(nError, "");
    }
    if (tFile.eIs == Fingerprint::Is::Missing) {
        return tResult;
    }
    const bool bWhole = Unframed("D2PPENDG", a, &aInside);
    if (bWhole) {
        ByteReader r(aInside.data(), aInside.size());
        pt->sName = OnDisk::GetText(&r);
        for (Fingerprint* p : {&pt->tOldCharacter, &pt->tOldStash}) {
            p->eIs = (Fingerprint::Is)r.U8();
            r.Raw(p->aHash.data(), 32);
        }
        pt->aCharacter = GetBytes(&r);
        pt->aStash = GetBytes(&r);
    }
    const std::string sCharacter = CharacterPath(tLock, pt->sName);
    const Pair tNow = Fingerprints(tLock, eKind, pt->sName);
    if (bWhole && (tNow.tCharacter.eIs == Fingerprint::Is::Unreadable || tNow.tStash.eIs == Fingerprint::Is::Unreadable)) {
        return Not(EIO, "");
    }
    const bool bCharacterNew = Same(tNow.tCharacter, FingerprintOf(pt->aCharacter)), bStashNew = Same(tNow.tStash, FingerprintOf(pt->aStash));
    const bool bCharacterKnown = bCharacterNew || Same(tNow.tCharacter, pt->tOldCharacter), bStashOld = Same(tNow.tStash, pt->tOldStash);
    const bool bDoneBefore = !bCharacterKnown && bStashNew && !bStashOld;
    if (!bWhole || (!bDoneBefore && (!bCharacterKnown || (!bStashNew && !bStashOld)))) {
        int nError = CopyAside(sPending, "aside");
        if (nError || unlink(sPending.c_str()) != 0) {
            return Not(nError ? nError : errno, "");
        }
        (void)OnDisk::SyncFolderOf(sPending);
        tResult.eAnswer = Recovery::SetAside;
        tResult.sName = pt->sName;
        tResult.sFile = "aside";
        return tResult;
    }
    if (!bDoneBefore) {
        bool bPlaced = false;
        int nError = bCharacterNew ? 0 : Replace(sCharacter, pt->aCharacter, &bPlaced);
        nError = nError || bStashNew ? nError : Replace(sStash, pt->aStash, &bPlaced);
        if (nError) {
            return Not(nError, bPlaced || bCharacterNew ? "" : pt->sName);  // half in place: no other pair may come over it
        }
    }
    int nError = OnDisk::SyncFile(sCharacter);
    nError = nError ? nError : OnDisk::SyncFile(sStash);
    nError = nError ? nError : OnDisk::SyncFolderOf(sStash);
    if (!nError && unlink(sPending.c_str()) != 0) {
        nError = errno;
    }
    if (nError) {
        return Not(nError, "");
    }
    (void)OnDisk::SyncFolderOf(sPending);
    tResult.eAnswer = Recovery::Finished;
    tResult.sName = pt->sName;
    return tResult;
}
inline Recovered Recover(const Lock& tLock, Kind eKind) {
    const Guard tGuard(Mutex());
    Pending t;
    return RecoverHeld(tLock, eKind, &t);
}

inline Written WritePair(const Lock& tLock, Kind eKind, const std::string& sName, const Bytes& aCharacter, const Bytes* pStash, const Fingerprint& tBase) {
    const Guard tGuard(Mutex());
    Written t;
    t.tBase = tBase;
    const auto No = [&](Why e, int nError) {
        t.eWhy = e == Why::WriteFailed && (nError == ENOSPC || nError == EDQUOT || nError == EFBIG) ? Why::NoSpace : e;
        t.nError = nError;
        return t;
    };
    if (!tLock.IsHeld()) {
        return No(Why::NotLocked, tLock.Error());
    }
    if (!IsName(sName)) {
        return No(Why::BadName, 0);
    }
    if (aCharacter.size() > D2_SAVE_FILE_MAX || aCharacter.empty()) {
        return No(aCharacter.empty() ? Why::BadName : Why::TooLarge, 0);
    }
    Stash tNew;
    if (pStash && Parse(*pStash, tLock.Game(), eKind, &tNew) != State::Whole) {
        return No(Why::BadStash, 0);
    }
    Pending tEarlier;
    const Recovered tBefore = RecoverHeld(tLock, eKind, &tEarlier);
    const bool bOwn = strcasecmp(tBefore.sName.c_str(), sName.c_str()) == 0, bWaiting = tBefore.eAnswer == Recovery::NoSpace;
    if (bWaiting && !bOwn) {
        t.sOther = tBefore.sName;
        return No(tBefore.sName.empty() ? Why::WriteFailed : Why::OtherPending, tBefore.nError);
    }
    if (bOwn && tBefore.eAnswer == Recovery::Finished) {
        t.tBase = FingerprintOf(tEarlier.aStash);
    }
    if (tBefore.eAnswer == Recovery::SetAside) {
        t.sAsideFile = tBefore.sFile;
        t.sAsideName = tBefore.sName;
        if (!pStash) {
            return No(Why::ChangedOutside, 0);
        }
    }
    if (bWaiting && !pStash) {
        pStash = &tEarlier.aStash;
    }
    if (pStash && tBase.eIs == Fingerprint::Is::Unreadable) {
        return No(Why::BadStash, 0);
    }
    const std::string sCharacter = CharacterPath(tLock, sName);
    Fingerprint tStashNow;
    bool bAlone = !pStash;
    if (pStash) {
        Bytes aNow;
        if (const int nError = Load(StashPath(tLock, eKind), &aNow, &tStashNow)) {
            return No(Why::WriteFailed, nError);
        }
        if (tStashNow.eIs == Fingerprint::Is::Missing) {
            bAlone = !bWaiting && IsEmpty(tNew);
        } else {
            if (Parse(aNow, tLock.Game(), eKind, nullptr) != State::Whole) {
                return No(Why::StashDamaged, 0);
            }
            bAlone = !bWaiting && aNow == *pStash;
            if (!Same(tStashNow, t.tBase) && !Same(tStashNow, FingerprintOf(*pStash)) &&
                !(bOwn && (Same(tStashNow, tEarlier.tOldStash) || Same(tStashNow, FingerprintOf(tEarlier.aStash))))) {
                if (const int nError = CopyAside(StashPath(tLock, eKind), "changed")) {
                    return No(Why::WriteFailed, nError);
                }
                t.sKeptStash = "changed";
                t.tBase = tStashNow;
            }
        }
        if (bAlone) {
            t.tBase = tStashNow;
        }
    }
    if (bAlone) {
        if (const int nError = Replace(sCharacter, aCharacter)) {
            return No(Why::WriteFailed, nError);
        }
        t.bSafe = t.bFinished = true;
        return t;
    }
    Bytes aOld, aInside;
    Fingerprint tOld;
    if (const int nError = Load(sCharacter, &aOld, &tOld)) {
        return No(Why::WriteFailed, nError);
    }
    ByteWriter w(&aInside);
    (void)Win32Posix::Wifi::OnDisk::PutText(&w, sName);
    for (const Fingerprint* p : {&tOld, &tStashNow}) {
        w.U8((uint8_t)p->eIs);
        w.Raw(p->aHash.data(), 32);
    }
    PutBytes(&w, aCharacter);
    PutBytes(&w, *pStash);
    const Bytes aStash = *pStash;  // it may be tEarlier's
    bool bPlaced = false;
    const int nError = Replace(PendingPath(tLock, eKind), Framed("D2PPENDG", aInside), &bPlaced);
    if (!nError || bPlaced) {
        t.tBase = FingerprintOf(aStash);
    }
    if (nError) {
        return No(Why::WriteFailed, nError);
    }
    Pending tMine;
    const Recovered tAfter = RecoverHeld(tLock, eKind, &tMine);
    t.bSafe = true;
    t.bFinished = tAfter.eAnswer == Recovery::Finished;
    t.nError = tAfter.nError;
    return t;
}

}  // namespace StashFile
