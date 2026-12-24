// PhoneSetup: the copy from a folder on the phone (PhoneSetupFolder.h).
// The build looks for the next include to leave d2_platform.h out of this unit (_reads_host in cmake/*-modern.cmake):
// its Winsock names clash with the host's sockets.
#if 0
#include "Source/StormMac/Win32Posix/Win32PosixHost.h"
#endif
#if !defined(_WIN32)

#include "Source/StormMac/Win32Posix/PhoneSetupFolder.h"
#include "Source/StormMac/Win32Posix/PhoneSetupInternal.h"
#include "Source/StormMac/Win32Posix/PhoneSetupWords.h"

#include <errno.h>
#include <fnmatch.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <map>

namespace PhoneSetup {

namespace {

constexpr size_t kReadSize = 1 << 20;
constexpr int64_t kSyncEvery = 8LL << 20;

const char* const kSaveTypes[] = {"d2s", "key", "map", "ma0", "ma1", "ma2", "ma3"};
const char* const kInstallerNames[] = {"Installer Tome*.mpq", "Install.mpq", "*D2*Installer*.exe",
                                       "Downloader_Diablo*", "D2*.iso", "Diablo*.iso", "Diablo*Setup*.exe"};

bool SameName(const std::string& s, const char* sz) { return strcasecmp(s.c_str(), sz) == 0; }

std::string Lower(std::string s) {
    for (char& c : s) {
        c = c >= 'A' && c <= 'Z' ? static_cast<char>(c + 32) : c;
    }
    return s;
}

struct Folder {
    std::string sDir;
    int nDepth = 0;
    int nFiles = 0;
    int aFile[kFileCount];
    std::map<std::string, FolderSave> aSaves;  // by name in small letters; also those without a .d2s
    int nCharacters = 0;
};

std::string Trimmed(const std::string& sDir) {
    const size_t nFrom = sDir.find_first_not_of('/');
    return nFrom == std::string::npos ? "" : sDir.substr(nFrom, sDir.find_last_not_of('/') + 1 - nFrom);
}

std::vector<std::string> PathParts(const std::string& sDir) {
    std::vector<std::string> asParts;
    for (size_t nAt = 0; nAt < sDir.size();) {
        const size_t nEnd = std::min(sDir.find('/', nAt), sDir.size());
        asParts.push_back(sDir.substr(nAt, nEnd - nAt));
        nAt = nEnd + 1;
    }
    return asParts;
}

bool IsInBackup(const Folder& t) {
    const std::vector<std::string> asParts = PathParts(t.sDir);
    return std::any_of(asParts.begin(), asParts.end(), [](const std::string& s) { return SameName(s, "Save backup"); });
}

bool IsSaveFolderOf(const Folder& tGame, const Folder& t) {
    const std::string sStart = tGame.sDir.empty() ? "" : tGame.sDir + "/";
    return t.sDir.compare(0, sStart.size(), sStart) == 0 && SameName(t.sDir.substr(sStart.size()), "Save");
}

void TakeSave(const std::string& sName, int nEntry, Folder* ptFolder) {
    const size_t nDot = sName.rfind('.');
    if (nDot == std::string::npos || nDot == 0) {
        return;
    }
    const std::string sBase = sName.substr(0, nDot), sType = Lower(sName.substr(nDot + 1));
    if (std::none_of(std::begin(kSaveTypes), std::end(kSaveTypes), [&](const char* sz) { return sType == sz; })) {
        return;
    }
    FolderSave& tSave = ptFolder->aSaves[Lower(sBase)];
    for (const auto& tFile : tSave.aFiles) {
        if (tFile.first == sType) {
            return;
        }
    }
    tSave.aFiles.push_back({sType, nEntry});
    if (sType == "d2s") {
        tSave.sName = sBase;
        ptFolder->nCharacters++;
    }
}

bool IsInstaller(const std::vector<FolderEntry>& aEntries, const FolderFind& tFind) {
    for (const char* szNeeded : {"d2data", "d2exp", "patch_d2"}) {
        if (tFind.aFile[FindFile(szNeeded)] >= 0) {
            return false;
        }
    }
    return std::any_of(aEntries.begin(), aEntries.end(), [](const FolderEntry& t) {
        return std::any_of(std::begin(kInstallerNames), std::end(kInstallerNames),
                           [&](const char* sz) { return fnmatch(sz, t.sName.c_str(), FNM_CASEFOLD) == 0; });
    });
}

struct Fd {
    const int n;
    explicit Fd(int nFd) : n(nFd) {}
    Fd(const Fd&) = delete;
    Fd& operator=(const Fd&) = delete;
    ~Fd() {
        if (n >= 0) {
            close(n);
        }
    }
};

// What the phone has.
struct Here {
    bool bWhole = false;
    int64_t nSize = 0;
    Part tPart;
    PatchHere tPatch;  // of the patch alone
};

Here LookHere(const std::string& sDataDir, int nFile) {
    Here t;
    t.bWhole = CheckFile(sDataDir, nFile, &t.nSize) == FileState::Whole;
    FindPart(sDataDir, nFile, &t.tPart);
    if (nFile == kPatchFile) {
        t.tPatch = LookAtPatch(sDataDir);
    }
    return t;
}

struct Job {
    bool bInFolder = false;
    int64_t nSize = 0;
    int64_t nModifiedMs = 0;
    Here tHere;

    bool bWanted = false;  // this copy takes it
    bool bDone = false;
    bool bBad = false;
    bool bUnsaved = false;  // bad because the phone could not write it
    FilePlan tPlan;
    int64_t nGot = 0;

    bool bPatch = false;
    bool bYes = false;   // the player's, to a patch that is not the original
    bool bAsk = false;   // it takes one: the size did not tell, but the bytes did
    bool bKept = false;  // it gave way to the phone's own

    PatchChoice Choice() const {
        if (bPatch) {
            return bAsk ? PatchChoice::Ask : ChoosePatch(nSize, bYes, tHere.tPatch);
        }
        return tHere.bWhole && tHere.nSize == nSize ? PatchChoice::Same : PatchChoice::Copy;
    }
    bool IsToAsk() const { return bInFolder && Choice() == PatchChoice::Ask; }
    bool IsToCome() const { return bWanted && !bDone && !bBad; }
    bool IsLeft() const { return bInFolder && !bDone && !bKept && Choice() == PatchChoice::Copy; }
    int64_t BytesLeft() const {
        const Part& t = tHere.tPart;
        // A whole patch that is still a part was not the original: without a yes it is copied anew.
        const bool bAnew = bPatch && !bYes && t.nHave == t.nSize;
        const bool bGoesOn = t.nSize == nSize && t.nModifiedMs == nModifiedMs && !bAnew;
        const int64_t nHave = IsToCome() ? nGot : bGoesOn ? std::min(t.nHave, t.nSynced) : 0;
        return IsLeft() ? std::max<int64_t>(nSize, 0) - nHave : 0;
    }
};

// Where in the source to go on, which it then stands at; -1: it can't be read.
int64_t PlaceToGoOn(int nFd, const FilePlan& tPlan) {
    if (tPlan.nOffset > 0) {
        std::vector<char> aTail(static_cast<size_t>(tPlan.nTail));
        if (ReadAt(nFd, tPlan.nOffset - tPlan.nTail, aTail.data(), aTail.size())) {
            if (Crc32(0, aTail.data(), aTail.size()) == tPlan.nCrc) {
                return lseek(nFd, static_cast<off_t>(tPlan.nOffset), SEEK_SET) == tPlan.nOffset ? tPlan.nOffset : -1;
            }
        } else if (errno != ESPIPE) {
            return -1;
        }
    }
    return lseek(nFd, 0, SEEK_SET) == 0 || errno == ESPIPE ? 0 : -1;
}

void SayFound(int nCount, int64_t nBytes, bool bVideos, Words* ptWords) {
    ptWords->sTitle = "Diablo II found";
    if (nCount == 0) {
        ptWords->sText = "All the files the game needs are on this phone already.";
    } else {
        const bool bOne = nCount == 1;
        ptWords->sText = (bOne ? "1 file, " : std::to_string(nCount) + " files, ") +
                         Amount(nBytes, InGiga(nBytes), Round::Near, true) + (bOne ? ". It is" : ". They are") +
                         " copied into D2Pocket. Your own files stay as they are.";
    }
    ptWords->sNote = bVideos ? "Cutscenes do not play in the app yet." : "";
}

}  // namespace

FolderFind LookInFolder(const std::vector<FolderEntry>& aEntries) {
    std::vector<Folder> aFolders;
    std::map<std::string, size_t> aIndex;
    for (size_t i = 0; i < aEntries.size(); i++) {
        const FolderEntry& tEntry = aEntries[i];
        const std::string sDir = Trimmed(tEntry.sDir);
        const auto tAdded = aIndex.emplace(sDir, aFolders.size());
        if (tAdded.second) {
            aFolders.emplace_back();
            aFolders.back().sDir = sDir;
            aFolders.back().nDepth = tEntry.nDepth;
            std::fill(std::begin(aFolders.back().aFile), std::end(aFolders.back().aFile), -1);
        }
        Folder& tFolder = aFolders[tAdded.first->second];
        for (int nFile = 0; nFile < kFileCount; nFile++) {
            if (tFolder.aFile[nFile] < 0 && SameName(tEntry.sName, kFiles[nFile].szFile)) {
                tFolder.aFile[nFile] = static_cast<int>(i);
                tFolder.nFiles++;
            }
        }
        TakeSave(tEntry.sName, static_cast<int>(i), &tFolder);
    }

    const Folder* ptGame = nullptr;
    for (const Folder& t : aFolders) {
        if (t.nFiles > 0 && (!ptGame || t.nFiles > ptGame->nFiles ||
                             (t.nFiles == ptGame->nFiles && t.nDepth < ptGame->nDepth))) {
            ptGame = &t;
        }
    }
    const Folder* ptSaves = nullptr;
    bool bOwnSaves = false;
    for (const Folder& t : aFolders) {
        if (t.nCharacters == 0 || IsInBackup(t)) {
            continue;
        }
        const bool bOwn = ptGame && IsSaveFolderOf(*ptGame, t);
        const bool bMore = !ptSaves || t.nCharacters > ptSaves->nCharacters ||
                           (t.nCharacters == ptSaves->nCharacters && t.nDepth < ptSaves->nDepth);
        if (bOwn != bOwnSaves ? bOwn : bMore) {
            ptSaves = &t;
            bOwnSaves = bOwn;
        }
    }

    FolderFind tFind;
    for (int i = 0; i < kFileCount; i++) {
        tFind.aFile[i] = ptGame ? ptGame->aFile[i] : -1;
    }
    if (ptSaves) {
        for (const auto& tSave : ptSaves->aSaves) {
            if (!tSave.second.sName.empty()) {
                tFind.aSaves.push_back(tSave.second);
            }
        }
    }
    tFind.bInstaller = IsInstaller(aEntries, tFind);
    return tFind;
}

std::string Utf8(const uint16_t* pText, size_t nLength) {
    std::string s;
    for (size_t i = 0; i < nLength; i++) {
        uint32_t c = pText[i];
        if (c >= 0xD800 && c < 0xE000) {
            const bool bPair = c < 0xDC00 && i + 1 < nLength && pText[i + 1] >= 0xDC00 && pText[i + 1] < 0xE000;
            c = bPair ? 0x10000 + ((c - 0xD800) << 10) + (pText[++i] - 0xDC00u) : 0xFFFD;
        }
        if (c < 0x80) {
            s += static_cast<char>(c);
            continue;
        }
        const int nMore = c < 0x800 ? 1 : c < 0x10000 ? 2 : 3;
        s += static_cast<char>((nMore == 1 ? 0xC0 : nMore == 2 ? 0xE0 : 0xF0) | c >> (6 * nMore));
        for (int n = nMore - 1; n >= 0; n--) {
            s += static_cast<char>(0x80 | (c >> (6 * n) & 0x3F));
        }
    }
    return s;
}

// ---- a run ----

struct FolderCopy::Run {
    int nRun = 0;
    Config tConfig;
    FolderState eState = FolderState::Looking;
    FolderFind tFind;
    bool bLooked = false;
    bool bUnread = false;
    bool bBegun = false;
    Job aJobs[kFileCount];
    int nCurrent = -1;
    int64_t nNeed = 0;
    int64_t nFree = 0;
    int64_t nLastNewsMs = 0;

    int64_t Now() const { return tConfig.pfnNowMs ? tConfig.pfnNowMs() : ClockMs(); }
    int64_t Free() const {
        return tConfig.pfnFreeBytes ? tConfig.pfnFreeBytes(tConfig.sDataDir) : FreeBytes(tConfig.sDataDir);
    }

    std::vector<int> Pick(bool (*pfnTake)(int, const Job&)) const {
        std::vector<int> aFiles;
        for (int i = 0; i < kFileCount; i++) {
            if (pfnTake(i, aJobs[i])) {
                aFiles.push_back(i);
            }
        }
        return aFiles;
    }
    bool HaveAll() const {
        return Pick([](int i, const Job& t) { return !kFiles[i].bOptional && !t.tHere.bWhole; }).empty();
    }
    bool AnyInFolder() const {
        return !Pick([](int, const Job& t) { return t.bInFolder; }).empty();
    }
    std::vector<int> BadFiles() const {
        return Pick([](int, const Job& t) { return t.bBad; });
    }
    std::vector<int> MissingFiles() const {
        return Pick([](int i, const Job& t) { return !kFiles[i].bOptional && !t.tHere.bWhole && !t.bInFolder; });
    }
    std::vector<int> FilesToCome() const {
        return Pick([](int, const Job& t) { return t.IsToCome(); });
    }
    int64_t BytesToCome() const {
        int64_t nBytes = 0;
        for (const Job& t : aJobs) {
            nBytes += t.IsToCome() ? t.nSize - t.nGot : 0;
        }
        return nBytes;
    }

    // Once every file has a size: what the folder is good for.
    void Decide() {
        for (const Job& t : aJobs) {
            if (t.bInFolder && t.nSize <= 0) {
                return;
            }
        }
        const bool bAny = AnyInFolder();
        const bool bComplete = bAny && MissingFiles().empty();
        if (!bComplete && tFind.bInstaller) {
            eState = FolderState::Installer;
        } else if (!bComplete && bUnread) {
            eState = FolderState::Unreadable;
        } else if (aJobs[kPatchFile].IsToAsk()) {
            eState = FolderState::ForeignPatch;
        } else if (bComplete) {
            eState = FolderState::Found;
        } else {
            eState = bAny ? FolderState::Missing : FolderState::NoGame;
        }
    }

    void LeaveOut(int nFile) {
        aJobs[nFile].bInFolder = false;
        tFind.aFile[nFile] = -1;
    }

    FolderStatus MakeStatus() const;
};

FolderStatus FolderCopy::Run::MakeStatus() const {
    FolderStatus tNew;
    tNew.nRun = nRun;
    tNew.eState = eState;
    tNew.bHaveAll = HaveAll();
    bool bSomeHere = false;
    for (int i = 0; i < kFileCount; i++) {
        const Job& t = aJobs[i];
        bSomeHere = bSomeHere || t.tHere.bWhole || t.tHere.tPart.nHave > 0 || (t.bWanted && !t.bBad && t.nGot > 0);
        tNew.nFolderBytes += t.bInFolder ? std::max<int64_t>(t.nSize, 0) : 0;
        if (kFiles[i].bOptional) {
            tNew.nVideoBytes += t.BytesLeft();
        } else {
            tNew.nCopyBytes += t.BytesLeft();
            tNew.nCopyCount += t.IsLeft();
        }
        if (t.bWanted) {
            tNew.nCount++;
            tNew.nDone += t.bDone || t.bBad;
            tNew.nBytes += t.nGot;
            tNew.nTotalBytes += t.nSize;
        }
    }
    const bool bMayCopy =
        eState == FolderState::Found || eState == FolderState::Missing || eState == FolderState::ForeignPatch;
    tNew.bCanCopy = bMayCopy && !bBegun && tNew.nCopyCount > 0;
    tNew.bKeptPatch = aJobs[kPatchFile].bKept;
    tNew.bCanKeepPatch = eState == FolderState::ForeignPatch && aJobs[kPatchFile].tHere.bWhole;
    switch (eState) {
        case FolderState::Idle:
        case FolderState::Looking:
        case FolderState::Stopped: break;
        case FolderState::Found: SayFound(tNew.nCopyCount, tNew.nCopyBytes, tNew.nVideoBytes > 0, &tNew); break;
        case FolderState::Missing:
            // Before the copy there are no other files that were saved.
            SayMissing(From::Folder, MissingFiles(), false, bBegun && bSomeHere, &tNew);
            break;
        case FolderState::NoGame: SayMissing(From::Folder, {}, true, bSomeHere, &tNew); break;
        case FolderState::Installer:
            tNew.sTitle = "This is the installer";
            tNew.sText =
                "That folder has the installer, not the installed game. Install Diablo II and Lord of Destruction on a "
                "PC first, then copy the folder it was installed to.";
            break;
        case FolderState::NoSpace: SayNoSpace(From::Folder, nNeed, nFree, bSomeHere, &tNew); break;
        case FolderState::BadFile: {
            const std::vector<int> aBad = BadFiles();
            const bool bUnsaved = std::any_of(aBad.begin(), aBad.end(), [&](int i) { return aJobs[i].bUnsaved; });
            SayBad(From::Folder, aBad, bUnsaved, bSomeHere, &tNew);
            break;
        }
        case FolderState::Unreadable:
            tNew.sTitle = "The folder can't be read";
            tNew.sText =
                "Check that the SD card or USB stick is still in, or that you are online if the folder is in the "
                "cloud.";
            tNew.sNote = bSomeHere ? "What came in is saved." : "";
            break;
        case FolderState::Copying:
            SayCopying(From::Folder, nCurrent, tNew.nBytes, tNew.nTotalBytes, Now() - nLastNewsMs >= kQuietMs, &tNew);
            break;
        case FolderState::Ready:
            tNew.sTitle = "Ready";
            tNew.sText = "All the files are on this phone.";
            tNew.sNote = tNew.bKeptPatch ? kKeptPatch : "";
            break;
        case FolderState::ForeignPatch: SayForeignPatch(&tNew); break;
        case FolderState::ModCopying:
        case FolderState::ModFound:
        case FolderState::ModWindows:
        case FolderState::ModNotYet:
        case FolderState::ModNone: break;
    }
    return tNew;
}

// ---- the runs ----

FolderCopy::RunPtr FolderCopy::Find(int nRun) const {
    const std::lock_guard<std::mutex> tGuard(m_tLock);
    return m_pRun && m_pRun->nRun == nRun && IsLive(*m_pRun) ? m_pRun : nullptr;
}

// Under m_tLock.
bool FolderCopy::IsLive(const Run& t) const { return m_pRun.get() == &t && t.eState != FolderState::Stopped; }

// Changes what is known of the run, unless it is over: then nothing is, and it says false.
template <class F>
bool FolderCopy::Change(Run& t, F pfnChange) {
    const std::lock_guard<std::mutex> tGuard(m_tLock);
    if (!IsLive(t)) {
        return false;
    }
    pfnChange();
    return true;
}

// One step on the disk. A run that is over gets no further than the lock.
template <class F>
bool FolderCopy::Write(Run& t, F pfnWrite) {
    const std::lock_guard<std::mutex> tGuard(g_tDataFolder);
    if (!Change(t, [] {})) {
        return false;
    }
    pfnWrite();
    return true;
}

int FolderCopy::Start(const Config& tConfig) {
    const auto pRun = std::make_shared<Run>();
    pRun->tConfig = tConfig;
    for (int i = 0; i < kFileCount; i++) {
        // Not by LookHere, which reads the whole patch: this is where the screen is drawn.
        pRun->aJobs[i].tHere.bWhole = CheckFile(tConfig.sDataDir, i) == FileState::Whole;
        pRun->aJobs[i].bPatch = i == kPatchFile;
    }
    const std::lock_guard<std::mutex> tGuard(m_tLock);
    pRun->nRun = ++m_nLastRun;
    m_pRun = pRun;
    return pRun->nRun;
}

void FolderCopy::Cancel(int nRun) {
    const std::lock_guard<std::mutex> tGuard(m_tLock);
    if (m_pRun && m_pRun->nRun == nRun) {
        m_pRun->eState = FolderState::Stopped;
    }
}

void FolderCopy::End() {
    {
        const std::lock_guard<std::mutex> tGuard(m_tLock);
        m_pRun.reset();
    }
    const std::lock_guard<std::mutex> tGuard(g_tDataFolder);
}

FolderStatus FolderCopy::GetStatus() const {
    const std::lock_guard<std::mutex> tGuard(m_tLock);
    return m_pRun ? m_pRun->MakeStatus() : FolderStatus();
}

// ---- before the copy ----

bool FolderCopy::Look(int nRun, const std::vector<FolderEntry>& aEntries, bool bUnread) {
    const RunPtr pRun = Find(nRun);
    if (!pRun) {
        return false;
    }
    const FolderFind tFind = LookInFolder(aEntries);
    Here aHere[kFileCount];
    // Under the lock, so that a run before this one is done with the files.
    const bool bRead = Write(*pRun, [&] {
        for (int i = 0; i < kFileCount; i++) {
            aHere[i] = LookHere(pRun->tConfig.sDataDir, i);
        }
    });
    return bRead && Change(*pRun, [&] {
        if (pRun->eState != FolderState::Looking || pRun->bLooked) {
            return;
        }
        pRun->tFind = tFind;
        pRun->bLooked = true;
        pRun->bUnread = bUnread;
        for (int i = 0; i < kFileCount; i++) {
            Job& tJob = pRun->aJobs[i];
            tJob.tHere = aHere[i];
            if (tFind.aFile[i] >= 0) {
                const FolderEntry& tEntry = aEntries[static_cast<size_t>(tFind.aFile[i])];
                tJob.bInFolder = true;
                tJob.nSize = tEntry.nSize;
                tJob.nModifiedMs = tEntry.nModifiedMs;
            }
        }
        pRun->Decide();
    });
}

void FolderCopy::Unreadable(int nRun) {
    if (const RunPtr pRun = Find(nRun)) {
        Change(*pRun, [&] { pRun->eState = FolderState::Unreadable; });
    }
}

std::vector<int> FolderCopy::Files(int nRun) const {
    const std::lock_guard<std::mutex> tGuard(m_tLock);
    if (!m_pRun || m_pRun->nRun != nRun || !IsLive(*m_pRun) || !m_pRun->bLooked) {
        return {};
    }
    return std::vector<int>(std::begin(m_pRun->tFind.aFile), std::end(m_pRun->tFind.aFile));
}

std::vector<FolderSave> FolderCopy::Saves(int nRun) const {
    const std::lock_guard<std::mutex> tGuard(m_tLock);
    const bool bLive = m_pRun && m_pRun->nRun == nRun && IsLive(*m_pRun);
    return bLive ? m_pRun->tFind.aSaves : std::vector<FolderSave>();
}

bool FolderCopy::SetSize(int nRun, int nFile, int64_t nSize) {
    const RunPtr pRun = Find(nRun);
    bool bTaken = false;
    if (!pRun || nFile < 0 || nFile >= kFileCount) {
        return false;
    }
    Change(*pRun, [&] {
        Job& tJob = pRun->aJobs[nFile];
        if (!tJob.bInFolder || pRun->bBegun || (nSize <= 0 && !kFiles[nFile].bOptional)) {
            return;
        }
        bTaken = true;
        if (nSize > 0) {
            tJob.nSize = nSize;
        } else {
            pRun->LeaveOut(nFile);
        }
        if (pRun->eState == FolderState::Looking) {
            pRun->Decide();
        }
    });
    return bTaken;
}

// ---- the copy ----

bool FolderCopy::AcceptPatch(int nRun) {
    const RunPtr pRun = Find(nRun);
    return pRun && Change(*pRun, [&] {
        if (pRun->eState == FolderState::ForeignPatch) {
            pRun->aJobs[kPatchFile].bYes = true;
            pRun->aJobs[kPatchFile].bAsk = false;
        }
    });
}

bool FolderCopy::KeepPatch(int nRun) {
    const RunPtr pRun = Find(nRun);
    bool bKept = false, bSettle = false;
    if (!pRun) {
        return false;
    }
    Run& t = *pRun;
    const bool bLive = Change(t, [&] {
        Job& tPatch = t.aJobs[kPatchFile];
        bKept = tPatch.tHere.bWhole;
        if (!bKept || t.eState != FolderState::ForeignPatch) {
            return;
        }
        tPatch.bAsk = tPatch.bYes = false;
        t.LeaveOut(kPatchFile);
        // With nothing else in the folder there is nothing to copy, and no reason to say that it is the wrong one.
        bSettle = t.bBegun || (!t.AnyInFolder() && t.HaveAll());
        if (!bSettle) {
            t.Decide();
        }
    });
    return bLive && bKept && (!bSettle || Settle(t));
}

bool FolderCopy::Begin(int nRun, bool bVideos) {
    const RunPtr pRun = Find(nRun);
    if (!pRun) {
        return false;
    }
    Run& t = *pRun;
    bool aWanted[kFileCount] = {};
    int64_t aSize[kFileCount] = {}, aModifiedMs[kFileCount] = {};
    bool bYes = false;
    bool bGo = false;
    Change(t, [&] {
        if (!t.bLooked || t.eState == FolderState::Copying) {
            return;
        }
        for (int i = 0; i < kFileCount; i++) {
            Job& tJob = t.aJobs[i];
            if (tJob.bInFolder && tJob.nSize <= 0) {
                if (!kFiles[i].bOptional) {
                    t.eState = FolderState::Unreadable;
                    return;
                }
                t.LeaveOut(i);
            }
            aWanted[i] = tJob.bInFolder && (bVideos || !kFiles[i].bOptional);
            aSize[i] = tJob.nSize;
            aModifiedMs[i] = tJob.nModifiedMs;
        }
        if (t.eState == FolderState::Looking) {
            t.Decide();
        }
        bYes = t.aJobs[kPatchFile].bYes;
        bGo = t.AnyInFolder() && t.eState != FolderState::Installer && t.eState != FolderState::Unreadable;
    });
    if (!bGo) {
        return false;
    }

    const std::string& sDataDir = t.tConfig.sDataDir;
    FilePlan aPlans[kFileCount];
    Here aHere[kFileCount];
    for (int i = 0; i < kFileCount; i++) {
        const bool bLive = Write(t, [&] {
            mkdir(sDataDir.c_str(), 0755);
            TidyPart(sDataDir, i);
            if (aWanted[i]) {
                aPlans[i] = PlanFile(sDataDir, i, aSize[i], aModifiedMs[i], bYes);
            }
            aHere[i] = LookHere(sDataDir, i);
        });
        if (!bLive) {
            return false;
        }
    }
    int64_t nComing = 0;
    bool bAny = false;
    const bool bPlanned = Change(t, [&] {
        t.bBegun = true;
        t.nCurrent = -1;
        for (int i = 0; i < kFileCount; i++) {
            Job& tJob = t.aJobs[i];
            const FilePlan::Do eDo = aPlans[i].eDo;
            tJob.tHere = aHere[i];
            tJob.tPlan = aPlans[i];
            tJob.bAsk = aWanted[i] && eDo == FilePlan::Do::Ask;
            tJob.bKept = aWanted[i] && eDo == FilePlan::Do::Keep;
            aWanted[i] = aWanted[i] && !tJob.bAsk && !tJob.bKept;
            tJob.bWanted = aWanted[i];
            tJob.bDone = aWanted[i] && eDo == FilePlan::Do::Skip;
            tJob.bUnsaved = aWanted[i] && eDo == FilePlan::Do::Unsaved;
            tJob.bBad = tJob.bUnsaved || (aWanted[i] && eDo == FilePlan::Do::Bad);
            tJob.nGot = tJob.IsToCome() ? aPlans[i].nOffset : tJob.nSize;
        }
        nComing = t.BytesToCome();
        bAny = !t.FilesToCome().empty();
    });
    if (!bPlanned) {
        return false;
    }
    if (!bAny) {
        Settle(t);
        return false;
    }
    int64_t nLeft = t.Free();
    if (nLeft >= 0 && nLeft < nComing + kSpareSpace) {
        const bool bLive = Write(t, [&] {
            for (int i = 0; i < kFileCount; i++) {
                if (!aWanted[i] && aPlans[i].eDo != FilePlan::Do::Ask) {
                    DropPart(sDataDir, i);
                }
            }
        });
        if (!bLive) {
            return false;
        }
        nLeft = t.Free();
    }
    if (nLeft >= 0 && nLeft < nComing + kSpareSpace) {
        RunOutOfSpace(t, nLeft);
        return false;
    }
    return Change(t, [&] {
        t.eState = FolderState::Copying;
        t.nLastNewsMs = t.Now();
    });
}

int FolderCopy::Next(int nRun) {
    const RunPtr pRun = Find(nRun);
    int nNext = -1;
    bool bCopying = false;
    if (pRun) {
        Change(*pRun, [&] {
            bCopying = pRun->eState == FolderState::Copying;
            const std::vector<int> aFiles = pRun->FilesToCome();
            if (bCopying && !aFiles.empty()) {
                nNext = pRun->nCurrent = aFiles[0];
                pRun->nLastNewsMs = pRun->Now();
            }
        });
    }
    if (bCopying && nNext < 0) {
        Settle(*pRun);
    }
    return nNext;
}

// When no file is still to come: which of the final states it is.
bool FolderCopy::Settle(Run& t) {
    Here aHere[kFileCount];
    FolderState eState = FolderState::Ready;
    const std::string& sDataDir = t.tConfig.sDataDir;
    const bool bRead = Write(t, [&] {
        for (int i = 0; i < kFileCount; i++) {
            aHere[i] = LookHere(sDataDir, i);
        }
        bool aDrop[kFileCount] = {};
        const bool bLive = Change(t, [&] {
            for (int i = 0; i < kFileCount; i++) {
                t.aJobs[i].tHere = aHere[i];
                aDrop[i] = !t.aJobs[i].bWanted;
            }
            // A file that was here and is gone by now counts as unreadable: the folder has it.
            const bool bMissing = !t.MissingFiles().empty();
            eState = !t.BadFiles().empty()             ? FolderState::BadFile
                     : bMissing && t.bUnread           ? FolderState::Unreadable
                     : t.aJobs[kPatchFile].IsToAsk()   ? FolderState::ForeignPatch
                     : bMissing                        ? FolderState::Missing
                     : !t.HaveAll()                    ? FolderState::Unreadable
                                                       : FolderState::Ready;
        });
        for (int i = 0; i < kFileCount && bLive && eState == FolderState::Ready; i++) {
            if (aDrop[i]) {
                DropPart(sDataDir, i);
                aHere[i].tPart = Part();
            }
        }
    });
    return bRead && Change(t, [&] {
        for (int i = 0; i < kFileCount; i++) {
            t.aJobs[i].tHere = aHere[i];
        }
        t.nCurrent = -1;
        t.eState = eState;
    });
}

void FolderCopy::RunOutOfSpace(Run& t, int64_t nFree) {
    Change(t, [&] {
        t.eState = FolderState::NoSpace;
        t.nNeed = t.BytesToCome() + kSpareSpace;
        t.nFree = std::max<int64_t>(nFree, 0);
    });
}

bool FolderCopy::FailFile(Run& t, int nFile, bool bUnsaved) {
    return Change(t, [&] {
        Job& tJob = t.aJobs[nFile];
        tJob.bBad = true;
        tJob.bUnsaved = bUnsaved;
        tJob.nGot = tJob.nSize;
        tJob.tHere.tPart = Part();
    });
}

bool FolderCopy::Copy(int nRun, int nFile, int nFd) {
    const Fd tFd(nFd);
    const RunPtr pRun = Find(nRun);
    if (!pRun || nFile < 0 || nFile >= kFileCount) {
        return false;
    }
    Run& t = *pRun;
    const std::string& sDataDir = t.tConfig.sDataDir;
    Job tJob;
    bool bExpected = false;
    Change(t, [&] {
        tJob = t.aJobs[nFile];
        bExpected = t.eState == FolderState::Copying && tJob.IsToCome();
    });
    if (!bExpected) {
        return false;
    }

    // The folder is the phone's own one: nothing is copied over itself.
    if (IsInFolder(sDataDir, tFd.n)) {
        Here tHere;
        if (!Write(t, [&] { tHere = LookHere(sDataDir, nFile); })) {
            return false;
        }
        return !tHere.bWhole ? FailFile(t, nFile, false) : Change(t, [&] {
            t.aJobs[nFile].tHere = tHere;
            t.aJobs[nFile].bDone = true;
            t.aJobs[nFile].nGot = tJob.nSize;
        });
    }

    PartWriter tPart;
    int64_t nAt = PlaceToGoOn(tFd.n, tJob.tPlan);
    int64_t nSynced = nAt;
    std::vector<char> aBuffer(kReadSize);
    PartResult eResult = PartResult::Ok;
    while (eResult == PartResult::Ok && nAt < tJob.nSize) {
        const size_t nRoom = static_cast<size_t>(std::min<int64_t>(tJob.nSize - nAt, kReadSize));
        const ssize_t nGot = nAt < 0 ? -1 : read(tFd.n, aBuffer.data(), nRoom);
        if (nAt >= 0 && nGot < 0 && errno == EINTR) {
            continue;
        }
        if (nGot <= 0) {
            Write(t, [&] {
                if (tPart.IsOpen()) {
                    tPart.Sync();
                }
            });
            Change(t, [&] { t.eState = FolderState::Unreadable; });
            return false;
        }
        const int64_t nLeft = t.Free();
        if (nLeft >= 0 && nLeft < nGot + kLeastSpace) {
            eResult = PartResult::Full;
            break;
        }
        // Only now that the source gives something: opening at 0 drops the part that is there.
        if (!tPart.IsOpen() && !Write(t, [&] {
                eResult = tPart.Open(sDataDir, nFile, tJob.nSize, tJob.nModifiedMs, nAt);
            })) {
            return false;
        }
        if (eResult != PartResult::Ok) {
            break;
        }
        if (!Write(t, [&] { eResult = tPart.Write(aBuffer.data(), static_cast<size_t>(nGot)); })) {
            return false;
        }
        nAt = tPart.Offset();
        if (eResult == PartResult::Ok && (nAt == tJob.nSize || nAt - nSynced >= kSyncEvery)) {
            if (!Write(t, [&] { eResult = tPart.Sync(); })) {
                return false;
            }
            nSynced = nAt = tPart.Offset();
        }
        const bool bLive = Change(t, [&] {
            t.aJobs[nFile].nGot = nAt;
            t.nLastNewsMs = t.Now();
        });
        if (!bLive) {
            return false;
        }
    }
    if (eResult == PartResult::Full) {
        Write(t, [&] {
            if (tPart.IsOpen()) {
                tPart.Sync();
            }
        });
        RunOutOfSpace(t, t.Free());
        return false;
    }
    tPart.Close();
    if (eResult == PartResult::Ok && !Write(t, [&] { eResult = FinishPart(sDataDir, nFile, tJob.bYes); })) {
        return false;
    }
    if (eResult == PartResult::Ask || eResult == PartResult::Left) {
        return Change(t, [&] {
            t.aJobs[nFile].bWanted = false;
            t.aJobs[nFile].bAsk = eResult == PartResult::Ask;
            t.aJobs[nFile].bKept = eResult == PartResult::Left;
        });
    }
    if (eResult == PartResult::Failed && !Write(t, [&] { DropPart(sDataDir, nFile); })) {
        return false;
    }
    if (eResult != PartResult::Ok) {
        return FailFile(t, nFile, eResult != PartResult::Damaged);
    }
    return Change(t, [&] {
        Job& tDone = t.aJobs[nFile];
        tDone.bDone = true;
        tDone.nGot = tDone.nSize;
        tDone.tHere = Here();
        tDone.tHere.bWhole = true;
        tDone.tHere.nSize = tDone.nSize;
        t.nLastNewsMs = t.Now();
    });
}

void FolderCopy::CantOpen(int nRun, int /*nFile*/) { Unreadable(nRun); }

bool FolderCopy::Import(int nRun, const std::string& sSaveDir, const std::string& sBackupDir, const std::string& sName,
                        const std::vector<SaveFile>& aFiles, bool bReplace, ImportResult* peResult) {
    const RunPtr pRun = Find(nRun);
    return pRun && Write(*pRun, [&] {
        *peResult = ImportCharacter(sSaveDir, sBackupDir, sName, aFiles, bReplace);
    });
}

// A stub, W3's to fill: no run is for a mod yet.
bool FolderCopy::Judge(int /*nRun*/, const std::string& /*sFolder*/, int /*nIni*/, const std::string& /*sIni*/,
                       const std::vector<int>& /*aSame*/, ModVerdict* /*ptVerdict*/) {
    return false;
}

}  // namespace PhoneSetup

#endif  // !defined(_WIN32)
