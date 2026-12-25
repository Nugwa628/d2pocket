// Wi-Fi play: characters and stashes on their way and on the disk (WifiSaves.h).
#if 0  // the build looks for this include and then leaves d2_platform.h out (_reads_host in cmake/linux-modern.cmake)
#include "Source/StormMac/Win32Posix/Win32PosixHost.h"
#endif
#if D2_WIFI_PLAY

#include "Source/StormMac/Win32Posix/WifiSaves.h"

#include <dirent.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#if !defined(__ANDROID__)
#include <sys/random.h>
#endif
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <condition_variable>
#include <map>
#include <mutex>
#include <set>
#include <thread>

#include "Source/StormMac/Win32Posix/ModId.h"
#include "Source/StormMac/Win32Posix/PhoneSetupInternal.h"
#include "Source/StormMac/Win32Posix/SaveCheck.h"
#include "Source/StormMac/Win32Posix/StashFile.h"
#include "Source/StormMac/Win32Posix/WifiDevice.h"
#include "Source/StormMac/Win32Posix/WifiFrameFile.h"
#include "Source/StormMac/Win32Posix/WifiNote.h"
#include "Source/StormMac/Win32Posix/WifiStash.h"
#include "Source/StormMac/Win32Posix/Win32PosixKernelPriv.h"

namespace Win32Posix::Wifi {

namespace {

using Clock = std::chrono::steady_clock;
using Id = std::array<uint8_t, 16>;
using Guard = std::lock_guard<std::mutex>;
using DiskGuard = std::lock_guard<std::recursive_mutex>;
using NoteFile::Note;
using StashFile::Kind;

constexpr size_t kMostFile = 8 << 20;  // read of a character or a stash; what is allowed is far less
constexpr uint32_t kStatusHardcore = 0x04, kStatusExpansion = 0x20;
constexpr const char* kUpdate = "Please update D2Pocket.";
constexpr const char* kFull = "Your phone has no free space.";
constexpr const char* kStartAgain = "Close D2Pocket and start it again.";
constexpr const char* kRestart = "Your phone can't read your characters now. Restart the phone and try again.";
constexpr const char* kBusy = "Files and Characters is open. Close it, then try again.";  // the page changes something: it locks only then

int64_t UnixTime() { return time(nullptr); }
bool IsSpace(int nError) { return nError == ENOSPC || nError == EDQUOT || nError == EFBIG; }
// Test benches look for these lines: change them there too.
void SayFailed(int nError, const char* szWho) {
    if (IsSpace(nError)) {
        fprintf(stderr, "wifi: save failed: disk full (%s)\n", szWho);
    } else {
        fprintf(stderr, "wifi: save failed: error %d (%s)\n", nError, szWho);
    }
}
// The player reads what to do; the system's error goes to the log.
const char* Unreadable(int nError, const char* szWhat) {
    fprintf(stderr, "wifi: %s: error %d (%s)\n", szWhat, nError, strerror(nError));
    return kRestart;
}
constexpr uint32_t kStatusDied = 0x08;  // alone: a softcore one that died once
bool IsDead(uint32_t nStatus) { return (nStatus & kStatusHardcore) && (nStatus & kStatusDied); }
Kind KindOf(bool bHardcore) { return bHardcore ? Kind::Hardcore : Kind::Softcore; }

Found FoundOf(const StashFile::Fingerprint& t) {
    switch (t.eIs) {
    case StashFile::Fingerprint::Is::Missing:
        return Print{};
    case StashFile::Fingerprint::Is::There:
        return Print(t.aHash);
    default:
        return {};  // "not now" until StashFile tells it from "never"
    }
}

// ".../Mods/<id>/Save" is a mod's, any other one Diablo II's.
std::string GameOf(std::string sSaveFolder) {
    std::string asPart[3];
    for (std::string& s : asPart) {
        while (!sSaveFolder.empty() && sSaveFolder.back() == '/') {
            sSaveFolder.pop_back();
        }
        const size_t n = sSaveFolder.rfind('/') + 1;
        s = sSaveFolder.substr(n);
        sSaveFolder.resize(n);
    }
    return asPart[2] == PhoneSetup::kModsFolder && PhoneSetup::IsModId(asPart[1]) ? asPart[1] : "";
}

std::vector<std::string> ListFolder(const std::string& sFolder, int* pnError) {
    std::vector<std::string> as;
    DIR* pDir = opendir(sFolder.c_str());
    *pnError = pDir || errno == ENOENT ? 0 : errno;
    errno = 0;
    while (const dirent* p = pDir ? readdir(pDir) : nullptr) {
        as.push_back(p->d_name);
        errno = 0;
    }
    if (pDir) {
        *pnError = errno;
        closedir(pDir);
    }
    std::sort(as.begin(), as.end());
    return as;
}
bool EndsWith(const std::string& s, const std::string& sEnd) { return s.size() >= sEnd.size() && s.compare(s.size() - sEnd.size(), sEnd.size(), sEnd) == 0; }
bool BeginsWith(const std::string& s, const std::string& sStart) { return s.compare(0, sStart.size(), sStart) == 0; }

// As StashFile finds it: the file with this very name, else the first that differs only in upper and lower case.
std::string CharacterFile(const std::string& sFolder, const std::string& sName) {
    const std::string sFile = sName + ".d2s";
    int nError;
    const std::vector<std::string> as = ListFolder(sFolder, &nError);
    const auto it = std::find_if(as.begin(), as.end(), [&](const std::string& s) { return strcasecmp(s.c_str(), sFile.c_str()) == 0; });
    return sFolder + "/" + (it == as.end() || std::binary_search(as.begin(), as.end(), sFile) ? sFile : *it);
}

// 0 or the errno. One without saves is deleted, which works on a full disk too.
int SaveFrame(const std::string& sPath, const std::string& sGame, const FrameFile::Frame& t, bool* pbMayBeThere) {
    *pbMayBeThere = false;
    if (t.aKept.empty() && t.aDone.empty()) {
        int nError = unlink(sPath.c_str()) == 0 || errno == ENOENT ? 0 : errno;
        if (!nError) {
            nError = OnDisk::SyncFolderOf(sPath);
            *pbMayBeThere = nError != 0;
        }
        return nError;
    }
    Bytes a;
    return FrameFile::Build(t, sGame, &a) ? FrameFile::Save(sPath, a, pbMayBeThere) : EINVAL;
}

// ---- checks ----

bool IsItem(const StashFile::Item& t, void* pTables) {
    Check::ItemFacts tFacts;
    Check::Fault tFault;
    uint32_t nCode;
    memcpy(&nCode, t.tCode.data(), 4);
    return Check::CheckItem(t.aBytes.data(), t.aBytes.size(), *(const Check::ItemTables*)pTables, &tFacts, &tFault) &&
           tFacts.nBytes == t.aBytes.size() && tFacts.nCode == nCode;
}
bool IsCode(const StashFile::Code& tCode, void* pTables) {
    uint32_t nCode;
    memcpy(&nCode, tCode.data(), 4);
    return ((const Check::ItemTables*)pTables)->Rows().FindItem(nCode) >= 0;
}
StashRules RulesOf(Kind eKind, const Check::ItemTables& tTables) {
    return {ModId(), eKind, tTables.StashSum(), IsItem, IsCode, (void*)&tTables};
}
bool IsNoFault(const char* szFault) {
    if (szFault) {
        fprintf(stderr, "wifi: refused: %s\n", szFault);
    }
    return !szFault;
}

// ---- a character and its stash as they are on this phone ----

struct Mine {
    std::unique_ptr<StashFile::Lock> pLock;
    std::unique_ptr<PhoneSetup::PlayWatch> pWatch;  // from OpenMine to the end of the game
    Kind eKind = Kind::Softcore;
    std::string sName;  // the one in the character; its file may differ in upper and lower case
    Check::SaveFacts tFacts{};
    Bundle tZero;
    StashFile::Fingerprint tStash;  // the file's
    PairPrint tPrints;              // the files'
    std::string sCopy;              // the folder with the copy from before this game
};

// The copies from before a game: "Save backup/<name> Wi-Fi <when>/", the character last. If it was deleted, the stash
// alone, and keep.txt last. A folder with neither of the two was not finished.
constexpr char kCopyMark[] = " Wi-Fi ";
constexpr char kKeepFile[] = "keep.txt";
constexpr char kStashAlone[] = "The character was deleted before this copy of the shared stash was made.\n";

std::string CopiesFolder(const StashFile::Lock& tLock) { return tLock.Dir().substr(0, tLock.Dir().rfind('/')) + "/Save backup"; }

// The stash last: what a stop leaves must not look like a copy without one. bGone: an earlier run may have begun to delete it, and that
// isn't on the disk for sure.
void DropCopy(const std::string& sFolder, bool bGone) {
    int nError;
    const std::vector<std::string> as = ListFolder(sFolder, &nError);
    for (const bool bCharacter : {false, true}) {  // keep.txt goes first: beside a character it only says that the copy stays
        for (const std::string& s : as) {
            if (bCharacter ? !EndsWith(s, ".d2s") : s != kKeepFile) {
                continue;
            }
            if (unlink((sFolder + "/" + s).c_str()) != 0) {
                return;
            }
            bGone = true;
        }
    }
    if (nError || (bGone && OnDisk::SyncFolderOf(sFolder + "/" + kKeepFile) != 0)) {
        return;  // what is left counts as never finished, and the next copy of this character cleans it up
    }
    for (const std::string& s : as) {
        if (EndsWith(s, ".d2pstash") || EndsWith(s, ".d2pnew")) {
            unlink((sFolder + "/" + s).c_str());
        }
    }
    rmdir(sFolder.c_str());  // stays if there is anything else in it
}

// The newest last.
std::vector<std::string> CopiesOf(const std::string& sFolder, const std::string& sName) {
    int nError;
    std::vector<std::string> as = ListFolder(sFolder, &nError);
    as.erase(std::remove_if(as.begin(), as.end(), [&](const std::string& s) { return !BeginsWith(s, sName + kCopyMark); }), as.end());
    return as;
}

// bStash: the stash is about to be replaced, so one that can't be read is an error. ENOENT: neither of the two is there. *psCopy: the
// folder it made.
int CopyPair(const StashFile::Lock& tLock, Kind eKind, const std::string& sName, bool bStash, std::string* psCopy) {
    Bytes aCharacter, aStash;
    int nError;
    const OnDisk::State eCharacter = OnDisk::ReadAll(CharacterFile(tLock.Dir(), sName), kMostFile, &aCharacter, &nError);
    if (eCharacter != OnDisk::State::Whole && eCharacter != OnDisk::State::Missing) {
        return nError ? nError : EIO;
    }
    const bool bCharacter = eCharacter == OnDisk::State::Whole;
    const std::string sStash = eKind == Kind::Hardcore ? "SharedStash-Hardcore.d2pstash" : "SharedStash-Softcore.d2pstash";
    const OnDisk::State eStash = OnDisk::ReadAll(tLock.Dir() + "/" + sStash, kMostFile, &aStash, &nError);
    if (eStash == OnDisk::State::NotNow || (bStash && eStash != OnDisk::State::Whole && eStash != OnDisk::State::Missing)) {
        return nError ? nError : EIO;
    }
    if (!bCharacter && eStash != OnDisk::State::Whole) {
        return ENOENT;
    }
    const std::string sAll = CopiesFolder(tLock);
    mkdir(sAll.c_str(), 0755);
    char szTime[32];
    const time_t nNow = time(nullptr);
    struct tm tNow;
    localtime_r(&nNow, &tNow);
    strftime(szTime, sizeof(szTime), "%Y-%m-%d %H%M%S", &tNow);
    std::string sFolder;
    for (int i = 0; i < 100; i++) {
        char szMore[8] = "";
        if (i) {
            snprintf(szMore, sizeof(szMore), " %02d", i);
        }
        sFolder = sAll + "/" + sName + kCopyMark + szTime + szMore;
        nError = mkdir(sFolder.c_str(), 0755) != 0 ? errno : 0;
        if (nError != EEXIST) {
            break;
        }
    }
    if (nError) {
        return nError;
    }
    if (eStash == OnDisk::State::Whole) {
        nError = FrameFile::Save(sFolder + "/" + sStash, aStash);
    }
    const std::string sGone = kStashAlone;
    if (!nError) {
        nError = bCharacter ? FrameFile::Save(sFolder + "/" + sName + ".d2s", aCharacter)
                            : FrameFile::Save(sFolder + "/" + kKeepFile, Bytes(sGone.begin(), sGone.end()));
    }
    nError = nError ? nError : OnDisk::SyncFolderOf(sFolder);
    nError = nError ? nError : OnDisk::SyncFolderOf(sAll);
    if (nError) {
        DropCopy(sFolder, false);
        return nError;
    }
    *psCopy = sFolder;
    std::vector<std::string> asPlain;  // the others: the new one isn't the last by name when the clock was set back
    for (const std::string& s : CopiesOf(sAll, sName)) {
        const std::string sOne = sAll + "/" + s;
        if (sOne == sFolder || access((sOne + "/" + kKeepFile).c_str(), F_OK) == 0 || errno != ENOENT) {
            continue;
        }
        if (access((sOne + "/" + sName + ".d2s").c_str(), F_OK) == 0) {
            asPlain.push_back(sOne);
        } else if (errno == ENOENT) {
            DropCopy(sOne, true);
        }
    }
    for (size_t i = 0; i + kCopiesKept - 1 < asPlain.size(); i++) {
        DropCopy(asPlain[i], false);
    }
    return 0;
}
// The copy from before this game is not thrown away with the older ones.
void KeepCopy(const Mine& t) {
    std::string sCopy = t.sCopy;
    if (sCopy.empty()) {  // made before the app was started again
        for (const std::string& s : CopiesOf(CopiesFolder(*t.pLock), t.sName)) {
            const std::string sOne = CopiesFolder(*t.pLock) + "/" + s;
            sCopy = access((sOne + "/" + t.sName + ".d2s").c_str(), F_OK) == 0 ? sOne : sCopy;
        }
    }
    if (!sCopy.empty()) {
        const std::string sText = "Much was gone from the shared stash after this game.\n";
        (void)FrameFile::Save(sCopy + "/" + kKeepFile, Bytes(sText.begin(), sText.end()));
    }
}

// Lock, finish what was under way, read, check, copy.
bool OpenMine(const std::string& sCharacter, bool bStash, Mine* pt, Verdict* peVerdict, std::string* psWhy) {
    const auto No = [&](Verdict e, const std::string& s) {
        *peVerdict = e;
        *psWhy = s;
        pt->pLock.reset();
        return false;
    };
    const auto pTables = Tables();
    if (!pTables || Device::PrivateFolder().empty()) {
        fprintf(stderr, "wifi: %s\n", pTables ? "there is no folder for unfinished saves" : "the item tables aren't loaded");
        return No(Verdict::Failed, kStartAgain);
    }
    const std::string sFolder = InstallDir() + "/Save";
    pt->pLock = std::make_unique<StashFile::Lock>(sFolder, ModId());
    if (!pt->pLock->IsHeld()) {
        return No(IsSpace(pt->pLock->Error()) ? Verdict::NoSpaceHere : Verdict::Failed,
                  pt->pLock->Error() == EWOULDBLOCK ? kBusy : Unreadable(pt->pLock->Error(), "the saves can't be locked"));
    }
    const PhoneSetup::RestoreFinish tRestore = PhoneSetup::FinishRestore(*pt->pLock);  // before Recover; SetAside is told by the setup
    if (!tRestore.MayLoad()) {
        return No(IsSpace(tRestore.nError) ? Verdict::NoSpaceHere : Verdict::Failed,
                  tRestore.nError == ENOTSUP ? kUpdate : "The restore of your characters can't be finished now.");
    }
    bool abWhole[2], bTooNew;
    int nError;
    {
        const PhoneSetup::OpenSaves tSaves(pt->pLock->Dir(), ModId());  // Recover, and a note of what it sets aside
        abWhole[0] = tSaves.IsWhole(Kind::Softcore);
        abWhole[1] = tSaves.IsWhole(Kind::Hardcore);
        bTooNew = tSaves.IsTooNew();
        nError = tSaves.Error();
    }
    const int nSavesError = nError;
    Bytes aCharacter;
    if (OnDisk::ReadAll(CharacterFile(pt->pLock->Dir(), sCharacter), kMostFile, &aCharacter, &nError) != OnDisk::State::Whole) {
        return No(Verdict::BadSave, Unreadable(nError ? nError : ENOENT, "the character can't be read"));
    }
    Check::Fault tFault{};
    if (!Check::CheckSave(aCharacter.data(), aCharacter.size(), *pTables, Check::Way::GoesIn, &pt->tFacts, &tFault)) {
        const bool bOld = aCharacter.size() >= 8 && ByteReader(aCharacter.data() + 4, 4).U32() < 0x60;
        const std::string sRule = tFault.szRule ? tFault.szRule : "";
        return No(bOld ? Verdict::OldSave : Verdict::BadSave, sRule == "dead" ? "A dead character can't play." : sRule);
    }
    pt->sName = pt->tFacts.sName;
    if (aCharacter.size() > kMostToJoin) {
        return No(Verdict::BadSave, pt->sName + " carries too much to join. Sell or drop something, or put it into the shared stash if you have one.");
    }
    if (strcasecmp(pt->sName.c_str(), sCharacter.c_str()) != 0) {  // the next start and Collect look for its file by the name in it
        return No(Verdict::BadSave, "its file has another name");
    }
    pt->eKind = KindOf(pt->tFacts.nStatus & kStatusHardcore);
    if (!abWhole[(int)pt->eKind]) {
        if (bTooNew) {
            return No(Verdict::Failed, kUpdate);
        }
        return No(IsSpace(nSavesError) ? Verdict::NoSpaceHere : Verdict::Failed, "The last save can't be finished now.");
    }
    if (const int nSyncError = OnDisk::SyncPair(pt->pLock->Dir(), pt->sName, pt->eKind == Kind::Hardcore)) {
        return No(Verdict::Failed, Unreadable(nSyncError, "the saves can't be synced"));
    }

    Bundle& t = pt->tZero;
    t = Bundle();
    t.aCharacter = std::move(aCharacter);
    pt->tPrints.tCharacter = PrintOf(t.aCharacter.data(), t.aCharacter.size());
    pt->tStash = StashFile::Fingerprint();
    if (bStash && (pt->tFacts.nStatus & kStatusExpansion)) {
        t.eStash = StashKind::Whole;
        switch (StashFile::Read(*pt->pLock, pt->eKind, nullptr, &pt->tStash, &t.aStash)) {
        case StashFile::State::Whole:
            break;
        case StashFile::State::Missing:
            if (!StashFile::Build(StashFile::Stash(), ModId(), pt->eKind, &t.aStash)) {
                return No(Verdict::StashUnreadable, "");
            }
            break;
        case StashFile::State::TooNew:
            return No(Verdict::StashUnreadable, kUpdate);
        case StashFile::State::Damaged:
            return No(Verdict::StashUnreadable, "It is damaged.");
        case StashFile::State::NotNow:
            return No(Verdict::StashUnreadable, "It can't be read now.");
        }
        const char* szFault = FaultToBring(t.aStash, RulesOf(pt->eKind, *pTables));
        if (!IsNoFault(szFault)) {
            return No(Verdict::BadStash, szFault);
        }
        pt->tPrints.tStash = FoundOf(pt->tStash) ? *FoundOf(pt->tStash) : Print{};
    }
    t.tBaseCharacter = pt->tPrints.tCharacter;
    t.tBaseStash = pt->tPrints.tStash;
    Bytes aPacked;
    if (!Pack(&t, &aPacked)) {
        return No(Verdict::BadSave, "too large");
    }
    if (const int nCopyError = CopyPair(*pt->pLock, pt->eKind, pt->sName, bStash, &pt->sCopy)) {
        return No(IsSpace(nCopyError) ? Verdict::NoSpaceHere : Verdict::Failed, IsSpace(nCopyError) ? kFull : Unreadable(nCopyError, "the copy can't be made"));
    }
    pt->pWatch = std::make_unique<PhoneSetup::PlayWatch>(pt->pLock->Dir(), pt->sName);
    if (const int nNoteError = pt->pWatch->Error()) {
        pt->pWatch.reset();
        return No(IsSpace(nNoteError) ? Verdict::NoSpaceHere : Verdict::Failed, IsSpace(nNoteError) ? kFull : Unreadable(nNoteError, "the note can't be written"));
    }
    *peVerdict = Verdict::Welcome;
    psWhy->clear();
    return true;
}

SaveState WhyNot(const StashFile::Written& t) {
    return t.eWhy == StashFile::Why::NoSpace || (t.eWhy == StashFile::Why::OtherPending && IsSpace(t.nError)) ? SaveState::NoSpace : SaveState::WriteFailed;
}

// For OnDisk::Grow: true once after the start of the app, and then after each day.
class Daily {
public:
    bool IsDue(const std::string& sFile) {
        const Guard tGuard(m_tLock);
        const auto it = m_t.find(sFile);
        const bool bDue = it == m_t.end() || Clock::now() - it->second >= hours(24);
        if (bDue) {
            m_t[sFile] = Clock::now();
        }
        return bDue;
    }

private:
    std::mutex m_tLock;
    std::map<std::string, Clock::time_point> m_t;
};

// ---- the notes of this phone ----

// All notes are read and written here, whoever asks, with OnDisk::OneAtATime held from the first to the last touch of a file.
class Notebook {
public:
    static Notebook& The() {
        static Notebook* s_p = new Notebook;
        return *s_p;
    }

    // Any thread, never waits.
    NotesState List(const std::string& sPatchSha, std::vector<NoteInfo>* pa) {
        pa->clear();
        const Guard tGuard(m_tList);
        const auto tSince = Clock::now() - m_tRead;
        const bool bAgain = (m_eList == NotesState::Unreadable && m_bPassing && tSince >= kDiskFullRetry) || tSince >= hours(24);  // they get older
        if ((m_eList == NotesState::NotYet || bAgain) && !m_bReading) {
            const auto Reads = [this] {
                const DiskGuard tFile(OnDisk::OneAtATime());
                try {
                    Read();
                } catch (const std::bad_alloc&) {
                    const Guard tAgain(m_tList);
                    m_eList = NotesState::Unreadable;
                    m_bPassing = true;
                    m_bReading = false;
                    m_tRead = Clock::now();
                }
            };
            m_bReading = true;
            try {
                std::thread(Reads).detach();
            } catch (const std::exception&) {  // no thread or no memory now: the next call tries again
                m_bReading = false;
            }
        }
        for (const Note& t : m_aList) {
            if (t.sPatchSha == sPatchSha) {
                pa->push_back(InfoOf(t));
            }
        }
        return m_eList;
    }
    // LookAtNotes.
    static NotesState Look(const std::string& sPatchSha, std::vector<NoteInfo>* pa) {
        pa->clear();
        const std::string sFolder = Device::PrivateFolder();
        const DiskGuard tGuard(OnDisk::OneAtATime());
        int nError = 0;
        const std::vector<std::string> as = sFolder.empty() ? std::vector<std::string>() : ListFolder(sFolder, &nError);
        bool bAll = !nError;
        for (const std::string& s : as) {
            const std::string sPath = sFolder + "/" + s;
            if (!BeginsWith(s, "WifiNote-") || !EndsWith(s, ".d2pnote")) {
                continue;
            }
            One t;
            const OnDisk::State e = NoteFile::Load(sPath, &t.tNote, &t.tPlace, &nError);
            if (e != OnDisk::State::Whole) {
                bAll = bAll && (e == OnDisk::State::Missing || (e == OnDisk::State::Damaged && IsTooOld(sPath)));
            } else if (t.tNote.sPatchSha == sPatchSha && t.tNote.tAge.nAll < seconds(kKeptAtMost).count()) {
                pa->push_back(InfoOf(t.tNote));
            }
        }
        return bAll ? NotesState::Read : NotesState::Unreadable;
    }

    // Any thread, never waits. It holds until the end of the app also when the note can't be written.
    void DontRemind(uint64_t nId) {
        const Guard tGuard(m_tList);
        for (Note& t : m_aList) {
            t.bRemind = t.bRemind && t.nId != nId;
        }
        try {
            m_tQuiet[nId] = true;
            if (!m_bQuieting) {
                m_bQuieting = true;
                std::thread([this] { WriteQuiet(); }).detach();
            }
        } catch (const std::exception&) {  // no thread or no memory: written with the next one, or asked again after the next start
            m_bQuieting = false;
        }
    }

    // These wait for the disk.
    bool Find(uint64_t nId, Note* pt) {
        const DiskGuard tGuard(OnDisk::OneAtATime());
        ReadOnce(nId);
        const auto it = m_a.find(nId);
        if (it != m_a.end()) {
            *pt = it->second.tNote;
        }
        return it != m_a.end();
    }
    // 0 or the errno; the note in memory changes only with the one on the disk, unless bAnyway.
    template <class Fn>
    int Change(uint64_t nId, Fn fn, bool bAnyway = false) {
        const DiskGuard tGuard(OnDisk::OneAtATime());
        ReadOnce(nId);
        const auto it = m_a.find(nId);
        if (it == m_a.end()) {
            return ENOENT;
        }
        Note tNext = it->second.tNote;
        fn(&tNext);
        const int nError = NoteFile::Write(&it->second.tPlace, tNext);
        if (!nError || bAnyway) {
            it->second.tNote = std::move(tNext);
            Publish();
        }
        return nError;
    }
    // Gives the note its number. aBase: the stash as it came along, for the check of what comes back; empty when there was no file.
    int Make(Note* pt, const Bytes& aBase) {
        const DiskGuard tGuard(OnDisk::OneAtATime());
        ReadOnce();
        std::string sPath;
        if (const int nError = FindNumber(&pt->nId, &sPath)) {
            return nError;
        }
        const std::string sBase = BaseOf(sPath);
        const auto it = m_a.emplace(pt->nId, One{*pt, {}}).first;
        int nError;
        try {
            nError = FrameFile::Save(sBase, aBase);
            nError = nError ? nError : NoteFile::Make(sPath, *pt, &it->second.tPlace);
        } catch (const std::bad_alloc&) {
            nError = ENOMEM;
        }
        if (nError) {
            m_a.erase(it);
            unlink(sPath.c_str());
            unlink(sBase.c_str());
            return nError;
        }
        Publish();
        return 0;
    }
    OnDisk::State ReadBase(uint64_t nId, Bytes* pa) {
        int nError;
        return OnDisk::ReadAll(BaseOf(NoteFile::PathOf(Device::PrivateFolder(), nId)), kMostStash, pa, &nError);
    }
    void Remove(uint64_t nId) {
        const DiskGuard tGuard(OnDisk::OneAtATime());
        ReadOnce(nId);
        if (m_a.count(nId)) {
            Delete(NoteFile::PathOf(Device::PrivateFolder(), nId));
            m_a.erase(nId);
            Publish();
        }
    }

    static NoteInfo InfoOf(const Note& t) {
        NoteInfo tInfo;
        tInfo.nId = t.nId;
        tInfo.sHost = t.sHost;
        tInfo.sCharacter = t.tOwner.sName;
        tInfo.bStash = t.bStash && !t.tRecord.IsEmpty();
        tInfo.bRemind = t.bRemind && !OnDisk::IsOver(t.tAge);
        return tInfo;
    }

private:
    struct One {
        Note tNote;
        NoteFile::Place tPlace;
    };

    void WriteQuiet() {
        for (;;) {
            uint64_t nId;
            {
                const Guard tGuard(m_tList);
                const auto it = std::find_if(m_tQuiet.begin(), m_tQuiet.end(), [](const auto& t) { return t.second; });
                if (it == m_tQuiet.end()) {
                    m_bQuieting = false;
                    return;
                }
                it->second = false;
                nId = it->first;
            }
            try {
                (void)Change(nId, [](Note* pt) { pt->bRemind = false; });
            } catch (const std::bad_alloc&) {  // asked again after the next start
            }
        }
    }

    static bool IsTooOld(const std::string& sPath) {  // a damaged one doesn't tell its age
        struct stat tStat;
        return lstat(sPath.c_str(), &tStat) == 0 && UnixTime() - tStat.st_mtime >= seconds(kKeptAtMost).count();
    }
    static std::string BaseOf(const std::string& sNote) { return sNote.substr(0, sNote.rfind('.')) + ".d2pbase"; }
    static void Delete(const std::string& sNote) {
        // Gone for certain first: a base without a note is only rubbish, a note without its base can't be used.
        const std::string sBase = BaseOf(sNote);
        const bool bGone = unlink(sNote.c_str()) == 0 || errno == ENOENT;
        if (bGone && OnDisk::SyncFolderOf(sNote) == 0) {
            unlink(sBase.c_str());
        }
    }

    // One that nothing has yet. By chance and never from the host's secret, or a host could name another host's note.
    static int FindNumber(uint64_t* pnId, std::string* psPath) {
        for (int i = 0; i < 100; i++) {
#if defined(__ANDROID__)
            arc4random_buf(pnId, sizeof(*pnId));
#else
            if (getentropy(pnId, sizeof(*pnId)) != 0) {
                return errno;
            }
#endif
            *psPath = NoteFile::PathOf(Device::PrivateFolder(), *pnId);
            struct stat tStat;
            if (*pnId && lstat(psPath->c_str(), &tStat) != 0 && errno == ENOENT && lstat(BaseOf(*psPath).c_str(), &tStat) != 0 && errno == ENOENT) {
                return 0;
            }
        }
        return EEXIST;
    }

    // nId: that one is enough. Else one note that can't be read would have all of them read, and synced, at each command.
    void ReadOnce(uint64_t nId = 0) {
        if (!m_bRead && !m_a.count(nId)) {
            Read();
        }
    }
    void Read() {
        const std::string sFolder = Device::PrivateFolder();
        bool bBad = false, bPassing = false;
        const bool bGrow = m_tDaily.IsDue("");
        int nError = 0;
        const std::vector<std::string> as = sFolder.empty() ? std::vector<std::string>() : ListFolder(sFolder, &nError);
        const bool bAll = !nError;  // else what isn't in the list may be there all the same
        bPassing = !bAll;
        std::map<uint64_t, One> aNow;
        if (!bAll) {
            aNow = m_a;
        }
        for (const std::string& s : as) {
            const std::string sPath = sFolder + "/" + s;
            if (!BeginsWith(s, "WifiNote-")) {
                continue;
            }
            if (EndsWith(s, ".new") || EndsWith(s, ".d2pnew") ||
                (bAll && EndsWith(s, ".d2pbase") && !std::binary_search(as.begin(), as.end(), s.substr(0, s.rfind('.')) + ".d2pnote"))) {
                unlink(sPath.c_str());
                continue;
            }
            if (!EndsWith(s, ".d2pnote")) {
                continue;
            }
            One t;
            // One that is known isn't read again: after a write that failed the file says less.
            const auto itKnown = std::find_if(m_a.begin(), m_a.end(), [&](const auto& e) { return e.second.tPlace.sPath == sPath; });
            const bool bKnown = itKnown != m_a.end();
            if (bKnown) {
                t = itKnown->second;
            }
            const OnDisk::State e = bKnown ? OnDisk::State::Whole : NoteFile::Load(sPath, &t.tNote, &t.tPlace, &nError);
            if (e == OnDisk::State::Whole) {
                if (bGrow) {
                    OnDisk::Grow(&t.tNote.tAge, UnixTime());
                    (void)NoteFile::Write(&t.tPlace, t.tNote);  // lost, it is only kept longer
                }
                if (t.tNote.tAge.nAll >= seconds(kKeptAtMost).count()) {  // the host counts for itself and may still have the save, so not sooner
                    Delete(sPath);
                    aNow.erase(t.tNote.nId);
                } else {
                    aNow[t.tNote.nId] = std::move(t);
                }
            } else if (e == OnDisk::State::Damaged && IsTooOld(sPath)) {
                Delete(sPath);  // nothing in it can be used
            } else if (e != OnDisk::State::Missing) {
                bBad = true;
                bPassing = bPassing || e == OnDisk::State::NotNow;
            }
        }
        m_a = std::move(aNow);
        m_bRead = !bPassing;
        const Guard tGuard(m_tList);
        m_eList = bBad || bPassing ? NotesState::Unreadable : NotesState::Read;
        m_bPassing = bPassing;
        m_bReading = false;
        m_tRead = Clock::now();
        Fill();
    }
    void Publish() {
        const Guard tGuard(m_tList);
        Fill();
    }
    void Fill() {
        m_aList.clear();
        try {
            for (const auto& t : m_a) {
                m_aList.push_back(t.second.tNote);
                m_aList.back().bRemind = m_aList.back().bRemind && !m_tQuiet.count(t.first);
            }
        } catch (const std::bad_alloc&) {  // the notes themselves are all right: List fills it again in a while
            m_aList.clear();
            m_eList = NotesState::Unreadable;
            m_bPassing = true;
            m_tRead = Clock::now();
        }
    }

    Daily m_tDaily;
    std::map<uint64_t, One> m_a;
    bool m_bRead = false;

    std::mutex m_tList;  // never held while a file is touched
    std::vector<Note> m_aList;
    NotesState m_eList = NotesState::NotYet;
    bool m_bReading = false, m_bPassing = false;
    std::map<uint64_t, bool> m_tQuiet;  // not to be reminded of; true: not written yet
    bool m_bQuieting = false;           // a thread writes them
    Clock::time_point m_tRead;
};

// ---- the frame file of this phone ----

std::mutex& FrameMutex() {  // over g_pHosting; taken before OneAtATime, never after it
    static std::mutex* s_p = new std::mutex;
    return *s_p;
}
Daily& FrameDaily() {
    static Daily* s_p = new Daily;
    return *s_p;
}
std::vector<std::string> GamesIn(const std::string& sFolder, int* pnError = nullptr) {  // that have a frame file
    std::vector<std::string> as;
    int nError;
    for (const std::string& s : ListFolder(sFolder, &nError)) {
        const std::string sGame = BeginsWith(s, "WifiFrame-") && EndsWith(s, ".d2pframe") ? s.substr(10, s.size() - 19) : "";
        if (s == "WifiFrame.d2pframe" || (PhoneSetup::IsModId(sGame) && s.find("-Aside-") == std::string::npos)) {
            as.push_back(sGame);
        }
    }
    if (pnError) {
        *pnError = nError;
    }
    return as;
}
bool IsGame(const std::string& s) { return s.empty() || PhoneSetup::IsModId(s); }  // it becomes a part of a file's name
class Hosting;
Hosting* g_pHosting = nullptr;  // under FrameMutex

}  // namespace

NotesState Notes(const std::string& sPatchSha, std::vector<NoteInfo>* paNotes) {
    try {
        return Notebook::The().List(sPatchSha, paNotes);
    } catch (const std::bad_alloc&) {
        paNotes->clear();
        return NotesState::NotYet;
    }
}
void DontRemind(uint64_t nNote) { Notebook::The().DontRemind(nNote); }
NotesState LookAtNotes(const std::string& sPatchSha, std::vector<NoteInfo>* paNotes) {
    try {
        return Notebook::Look(sPatchSha, paNotes);
    } catch (const std::bad_alloc&) {
        return NotesState::Unreadable;
    }
}

// ---- host ----

namespace {

using FrameFile::Done;
using FrameFile::Kept;
using FrameFile::OwnDo;

void GrowDone(std::vector<Done>* pa) {
    for (Done& t : *pa) {
        OnDisk::Grow(&t.tAge, UnixTime());
    }
    pa->erase(std::remove_if(pa->begin(), pa->end(), [](const Done& t) { return OnDisk::IsOver(t.tAge); }), pa->end());
}

struct Player {
    bool bOwn = false, bIn = true, bNobody = false;
    int nSeat = 0;             // -1 once somebody else has it
    uint32_t nBundleSeat = 0;  // as the owner's note has it, whoever sits there now
    Owner tOwner;
    Secret tCollect;
    bool bAlong = false;
    std::shared_ptr<Bytes> pStash;        // the last full one, until a newer one comes or they leave
    Bytes aNewStash;                      // of a frame that wasn't taken, while bNewStash: the next one may say Unchanged
    bool bNewStash = false;
    Bytes aRefusedStash;  // of a frame that wasn't whole, while bRefusedStash. Apart, for aMissed belongs to aNewStash
    bool bRefusedStash = false;
    // Their part of the last frame, if that found no memory: the next one takes it along if they are gone by then.
    bool bMissed = false, bMissedTooLarge = false;
    Bytes aMissed;
    uint32_t nMade = 0, nLastWhole = 0, nOnDisk = 0, nSent = 0, nWritten = 0, nTooLarge = 0;
    SaveState eFail = SaveState::None;
    Clock::time_point tFail, tWritten;
    bool bFile = false;  // the owner is known to have a stash file
    struct Sent {
        uint32_t nNumber;
        PairPrint tPrints;
        bool bFile;  // there is one once this has been written
    };
    std::vector<Sent> aSent;       // the first one is what the owner confirmed last
    std::vector<PairPrint> aBase;  // own only: every pair the next start may find. As the next one, the stash of what is in the file
    std::shared_ptr<Bytes> pStashInFile;
};
using PlayerPtr = std::shared_ptr<Player>;

struct Part {
    PlayerPtr pPlayer;
    uint32_t nNumber = 0;
    std::shared_ptr<const Bytes> pCharacter;
    std::shared_ptr<Bytes> pStash;
    StashKind eStash = StashKind::None;
};
struct Job {
    std::vector<Part> aParts;
};

class Hosting : public std::enable_shared_from_this<Hosting> {
public:
    ~Hosting() { End(); }

    bool Begin(uint64_t nHosting, const std::string& sCharacter, bool bStash, Bundle* ptOwn, Verdict* peVerdict, std::string* psWhy) {
        if (!OpenMine(sCharacter, bStash, &m_tMine, peVerdict, psWhy)) {
            return false;
        }
        const auto No = [&](const std::string& s) {
            *peVerdict = Verdict::Failed;
            *psWhy = s;
            m_tMine.pWatch.reset();
            m_tMine.pLock.reset();
            return false;
        };
        const Guard tFile(FrameMutex());
        if (g_pHosting) {
            return No("A game is still being closed.");
        }
        m_sGame = ModId();
        m_sPath = FrameFile::PathOf(Device::PrivateFolder(), m_sGame);
        FrameFile::Loaded t = FrameFile::Load(m_sPath, m_sGame);
        if (t.eState == OnDisk::State::TooNew) {
            return No(kUpdate);
        }
        if (t.eState == OnDisk::State::NotNow) {
            return No(Unreadable(t.nError, "the kept saves can't be read"));
        }
        if (t.eState == OnDisk::State::Damaged) {
            if (const int nError = FrameFile::PutAside(m_sPath, UnixTime())) {
                return No(Unreadable(nError, "the damaged kept saves can't be put aside"));
            }
            t.tFrame = {};
        }
        m_tFile = std::move(t.tFrame);
        m_nHosting = nHosting;
        const auto p = std::make_shared<Player>();
        p->bOwn = true;
        p->tOwner = {m_tMine.tFacts.sName, m_tMine.tFacts.nClass, m_tMine.tFacts.nMade};
        p->aBase = {m_tMine.tPrints};
        Fill(p.get(), m_tMine.tZero);
        Seat(p, 0);
        *ptOwn = m_tMine.tZero;
        ptOwn->nHosting = nHosting;
        g_pHosting = this;
        m_tThread = std::thread([this] { Run(); });
        return true;
    }

    bool Check(const Bundle& t, Owner* ptOwner, Verdict* peVerdict) {
        const auto pTables = Tables();
        Check::SaveFacts tFacts{};
        Check::Fault tFault{};
        *peVerdict = Verdict::BadSave;
        if (!pTables || t.nNumber != 0 || t.aCharacter.size() > kMostToJoin ||
            !Check::CheckSave(t.aCharacter.data(), t.aCharacter.size(), *pTables, Check::Way::GoesIn, &tFacts, &tFault)) {
            return false;
        }
        if (!HasRoom()) {
            *peVerdict = Verdict::HostIsFull;
            return false;
        }
        const uint32_t nOther = tFacts.nStatus ^ m_tMine.tFacts.nStatus;
        if (nOther & kStatusHardcore) {
            *peVerdict = tFacts.nStatus & kStatusHardcore ? Verdict::Hardcore : Verdict::NotHardcore;
            return false;
        }
        if (nOther & kStatusExpansion) {
            *peVerdict = tFacts.nStatus & kStatusExpansion ? Verdict::NeedsClassic : Verdict::NeedsExpansion;
            return false;
        }
        *peVerdict = Verdict::BadStash;
        if (t.eStash == StashKind::Same ||
            (t.eStash == StashKind::Whole && (!(tFacts.nStatus & kStatusExpansion) || !IsNoFault(FaultToBring(t.aStash, RulesOf(m_tMine.eKind, *pTables)))))) {
            return false;
        }
        *ptOwner = {tFacts.sName, tFacts.nClass, tFacts.nMade};
        *peVerdict = Verdict::Welcome;
        return true;
    }

    // False: no memory. Then nobody has the seat, and no frame with it is taken.
    bool Joined(int nSeat, const Owner& tOwner, const Bundle& tZero, const Secret& tCollect) {
        {
            const Guard tGuard(m_t);
            FreeSeat(nSeat);
        }
        try {
            const auto p = std::make_shared<Player>();
            p->tOwner = tOwner;
            p->tCollect = tCollect;
            Fill(p.get(), tZero);
            const Guard tGuard(m_t);
            Seat(p, nSeat);
        } catch (const std::bad_alloc&) {
            return false;
        }
        m_tWake.notify_all();
        return true;
    }

    // Needs no memory until all of it lies with the players. So it isn't lost if there is none.
    uint32_t Frame(std::vector<Taken> aEverybody) {
        const Guard tGuard(m_t);
        if (m_bEnding || aEverybody.empty()) {
            return 0;
        }
        bool bWhole = true;  // else none of this frame counts
        for (size_t i = 0; i < aEverybody.size(); i++) {
            const Taken& t = aEverybody[i];
            const PlayerPtr p = Find(t.nSeat);
            const bool bTwice = std::any_of(aEverybody.begin(), aEverybody.begin() + (long)i, [&](const Taken& e) { return e.nSeat == t.nSeat; });
            bWhole = bWhole && p && p->bIn && !bTwice && (!t.aCharacter.empty() || t.bTooLarge) && (t.eStash != Taken::None) == p->bAlong &&
                     (t.eStash != Taken::Whole || !t.aStash.empty() || p->bNewStash || p->bRefusedStash);
        }
        for (Taken& t : aEverybody) {
            const PlayerPtr p = Find(t.nSeat);
            if (p && p->bIn && p->bAlong && t.eStash == Taken::Whole && !t.aStash.empty()) {
                p->aRefusedStash.swap(t.aStash);
                p->bRefusedStash = true;
            }
        }
        if (!bWhole) {
            return 0;
        }
        for (Taken& t : aEverybody) {
            const PlayerPtr p = Find(t.nSeat);
            if (p->bRefusedStash) {
                p->aNewStash.swap(p->aRefusedStash);
                p->bNewStash = true;
                DropRefused(p.get());
            }
            p->bMissed = true;
            p->bMissedTooLarge = t.bTooLarge;
            p->aMissed.swap(t.aCharacter);
        }
        try {
            return Take();
        } catch (const std::bad_alloc&) {
            return 0;
        }
    }

    void Leaves(int nSeat) {
        const Guard tGuard(m_t);
        if (const PlayerPtr p = Find(nSeat)) {
            Leave(p.get());
            m_tWake.notify_all();
        }
    }

    Packed ToSend(int nSeat) {
        const Guard tGuard(m_t);
        const PlayerPtr p = Find(nSeat);
        const Kept* pKept = p && !p->bOwn && !m_bUnsure ? InFile(p->tCollect.aId) : nullptr;
        if (!pKept || pKept->nNumber <= p->nWritten) {
            return {};
        }
        const bool bAgain = (p->eFail == SaveState::NoSpace || p->eFail == SaveState::WriteFailed) && Clock::now() - p->tFail >= kDiskFullRetry;
        if (pKept->nNumber <= p->nSent && !bAgain) {
            return {};
        }
        p->nSent = pKept->nNumber;
        p->eFail = SaveState::None;
        return {pKept->nNumber, pKept->pPacked};
    }

    void Confirmed(int nSeat, uint32_t nUpTo) {
        const Guard tGuard(m_t);
        if (const PlayerPtr p = Find(nSeat); p && !p->bOwn) {
            Confirm(p, std::min(nUpTo, p->nSent));
        }
    }
    void Failed(int nSeat, uint32_t nNumber, SaveState eWhy) {
        const Guard tGuard(m_t);
        const PlayerPtr p = Find(nSeat);
        if (p && !p->bOwn && nNumber > p->nWritten && nNumber == p->nSent) {  // an older one says nothing about the newest
            p->eFail = eWhy;
            p->tFail = Clock::now();
        }
    }

    SaveInfo StateOf(int nSeat) {
        const Guard tGuard(m_t);
        SaveInfo t;
        const PlayerPtr p = Find(nSeat);
        if (!p) {
            return t;
        }
        t.nNumber = std::max(p->nMade, p->nTooLarge);
        t.nOnDisk = p->nOnDisk;
        t.nWritten = p->nWritten;
        t.nSecondsAgo = (int)std::chrono::duration_cast<seconds>(Clock::now() - p->tWritten).count();
        if (p->nTooLarge) {
            t.eState = SaveState::TooLarge;
        } else if (p->bMissed && !p->bIn) {
            t.eState = SaveState::Building;
        } else if (!p->nMade) {
            t.eState = SaveState::None;
        } else if (p->nWritten >= p->nMade) {
            t.eState = SaveState::Written;
        } else if (p->nOnDisk < p->nMade) {
            t.eState = !m_nError ? SaveState::Building : IsSpace(m_nError) ? SaveState::HostIsFull : SaveState::WriteFailed;
        } else if (p->eFail != SaveState::None) {
            t.eState = p->eFail;
        } else {
            t.eState = !p->bIn ? SaveState::KeptForLater : p->nSent >= p->nMade ? SaveState::Sent : SaveState::OnHost;
        }
        return t;
    }
    bool IsFull() {
        const Guard tGuard(m_t);
        return m_nError != 0;
    }
    bool AllConfirmed(int nSeat) {
        const Guard tGuard(m_t);
        const PlayerPtr p = Find(nSeat);
        if (!p) {
            return false;
        }
        if (m_bUnsure || p->bOwn) {
            return !m_bUnsure && !p->bMissed && p->nWritten >= p->nMade;
        }
        return !IsWaiting(p->tCollect.aId) && IsOut(p->tCollect.aId) && p->nWritten >= p->nOnDisk;  // else it was deleted here
    }

    // ---- kept saves ----

    bool FindKey(const Id& aId, std::array<uint8_t, 32>* paKey) {
        const Guard tGuard(m_t);
        const Secret* p = nullptr;
        for (const PlayerPtr& e : m_aPlayers) {
            const bool bLost = IsOut(aId) && !IsWaiting(aId) && e->nWritten < e->nOnDisk;
            p = !e->bOwn && e->tCollect.aId == aId && !bLost ? &e->tCollect : p;
        }
        if (const Kept* pKept = InFile(aId)) {
            p = &pKept->tCollect;
        } else if (const Done* pDone = IsDone(aId)) {
            p = &pDone->tCollect;
        }
        if (p) {
            *paKey = p->aKey;
        }
        return p != nullptr;
    }
    Keeps Give(const Id& aId, uint32_t nWritten, Packed* pt) {
        const Guard tGuard(m_t);
        ConfirmKept(aId, nWritten);
        const Kept* pKept = InFile(aId);
        if (m_bUnsure || IsPlaying(aId) || IsWaiting(aId)) {
            return Keeps::Later;  // a newer one comes, on a full disk once there is space: an older one would let items exist twice
        }
        if (pKept && !IsGone(*pKept)) {
            *pt = {pKept->nNumber, pKept->pPacked};
            return Keeps::Bundle;
        }
        // One that was deleted here, or got too old, isn't in the list: the owner's note must not go without a word.
        return !IsOut(aId) || !IsDone(aId) ? Keeps::Later : Keeps::Nothing;
    }
    void KeptDone(const Id& aId, uint32_t nUpTo) {
        const Guard tGuard(m_t);
        ConfirmKept(aId, nUpTo);
    }
    bool HasNewer(const Owner& tOwner) {
        const Guard tGuard(m_t);
        const auto IsHis = [&](const Owner& t) { return t.sName == tOwner.sName && t.nClass == tOwner.nClass && t.nMade == tOwner.nMade; };
        for (const Kept& t : m_tFile.aKept) {
            if (!t.bOwn && !IsGone(t) && IsHis(t.tOwner)) {
                return true;
            }
        }
        for (const Job* pJob : {m_pNext.get(), m_pWorking.get()}) {
            if (pJob && std::any_of(pJob->aParts.begin(), pJob->aParts.end(), [&](const Part& t) { return !t.pPlayer->bOwn && IsHis(t.pPlayer->tOwner); })) {
                return true;
            }
        }
        return std::any_of(m_aPlayers.begin(), m_aPlayers.end(), [&](const PlayerPtr& p) { return p->bMissed && !p->bOwn && IsHis(p->tOwner); });
    }
    void KeepLonger() {
        const Guard tGuard(m_t);
        for (Kept& t : m_tFile.aKept) {
            if (!IsGone(t) && t.tAge.nKept >= seconds(hours(24)).count()) {  // any stranger can ask for this, so not a write each time
                t.tAge.nKept = 0;
                m_bRewrite = true;
            }
        }
        m_tWake.notify_all();
    }

    void ListInto(std::vector<Undelivered>* pa) {
        const Guard tGuard(m_t);
        for (const Kept& t : m_tFile.aKept) {
            if (!t.bOwn && !IsPlaying(t.tCollect.aId) && !IsGone(t)) {
                pa->push_back({t.tCollect.aId, t.tOwner.sName, t.sHost, t.nSaved, m_sGame});
            }
        }
    }
    // Waits for the disk. Not for somebody who plays, or whose newest save isn't in the file yet.
    bool Delete(const Id& aId) {
        std::unique_lock<std::mutex> tLock(m_t);
        const Kept* pKept = InFile(aId);
        if (!pKept || IsGone(*pKept) || IsPlaying(aId) || IsWaiting(aId)) {
            return false;
        }
        const uint32_t nNumber = pKept->nNumber, nBefore = UpTo(aId), nRound = m_nRound;
        m_aDeleted.insert(aId);
        Drop(aId, nNumber);
        // A round that began before doesn't know of it, and its failure says nothing.
        m_tWake.wait_for(tLock, kEndWaitsForSaves, [&] { return IsOut(aId) || m_nFailedRound > nRound || m_bStopped; });
        if (IsOut(aId)) {
            return true;
        }
        if (UpTo(aId) == nNumber) {
            m_tUpTo[aId] = nBefore;
            m_aDeleted.erase(aId);
        }
        return false;
    }
    const std::string& Game() const { return m_sGame; }

    // Once: a late caller may free this on any thread, and then nothing is left to do.
    void End() {
        if (m_bOver.exchange(true)) {
            return;
        }
        {
            const Guard tGuard(m_t);
            m_bEnding = true;
            m_tWake.notify_all();
        }
        if (m_tThread.joinable()) {
            m_tThread.join();
        }
        m_tMine.pWatch.reset();
        const Guard tFile(FrameMutex());
        if (g_pHosting == this) {
            g_pHosting = nullptr;
        }
        m_tMine.pLock.reset();
    }

private:
    // ---- with m_t held ----

    static void DropRefused(Player* p) {
        p->bRefusedStash = false;
        p->aRefusedStash = Bytes();
    }
    static void Leave(Player* p) {  // their last save has its own stash, once it is a part of a job
        p->bIn = false;
        DropRefused(p);
        if (!p->bMissed) {
            p->bNewStash = false;
            p->pStash = nullptr;
            p->aNewStash = Bytes();
        }
    }
    // All that lies with the players, also with those who left meanwhile. Nothing changes before all the memory is there.
    uint32_t Take() {
        const uint32_t nNumber = m_nNumber + 1;
        struct One {
            Player* p;
            std::shared_ptr<Bytes> pCharacter, pNewStash;
            bool bWhole;
        };
        std::vector<One> aOnes;
        auto pJob = std::make_unique<Job>();
        for (const PlayerPtr& p : m_aPlayers) {
            if (!p->bMissed) {
                continue;
            }
            const auto pCharacter = std::make_shared<Bytes>(), pNewStash = p->bNewStash ? std::make_shared<Bytes>() : nullptr;
            const StashKind eStash = FrameFile::SameOrWhole(p->bAlong, p->bFile, p->bNewStash, p->nLastWhole, p->nWritten);
            aOnes.push_back({p.get(), pCharacter, pNewStash, eStash == StashKind::Whole});
            if (!p->bMissedTooLarge) {
                pJob->aParts.push_back({p, nNumber, pCharacter, pNewStash ? pNewStash : p->pStash, eStash});
            }
        }
        if (m_pNext) {
            Merge(pJob.get(), *m_pNext);
        }

        for (One& t : aOnes) {
            Player& p = *t.p;
            t.pCharacter->swap(p.aMissed);
            if (t.pNewStash) {
                t.pNewStash->swap(p.aNewStash);
                p.pStash = std::move(t.pNewStash);
                p.bNewStash = false;
            }
            if (t.bWhole) {
                p.nLastWhole = nNumber;  // also when the character was too large: the next one has to bring this stash
            }
            p.nTooLarge = p.bMissedTooLarge ? nNumber : 0;
            p.nMade = p.bMissedTooLarge ? p.nMade : nNumber;
            p.bMissed = false;
            if (!p.bIn) {
                Leave(&p);
            }
        }
        m_nNumber = nNumber;
        m_pNext = std::move(pJob);
        m_bNew = true;
        m_tWake.notify_all();
        return nNumber;
    }
    // No other frame comes any more that could take them along.
    bool HasMissed() const {
        const auto Is = [&](bool Player::*pb) { return std::any_of(m_aPlayers.begin(), m_aPlayers.end(), [&](const PlayerPtr& p) { return (*p).*pb; }); };
        return Is(&Player::bMissed) && (m_bEnding || !Is(&Player::bIn));
    }
    void FreeSeat(int nSeat) {
        for (const PlayerPtr& p : m_aPlayers) {
            if (p->nSeat == nSeat) {
                Leave(p.get());
                p->nSeat = -1;
            }
        }
        for (const PlayerPtr& p : m_aPlayers) {  // first all, for these look through the list themselves
            const Id& aId = p->tCollect.aId;
            p->bNobody = p->nSeat == -1 && !p->bOwn && !InFile(aId) && !IsWaiting(aId) && !IsUnlisted(*p);
        }
        m_aPlayers.erase(std::remove_if(m_aPlayers.begin(), m_aPlayers.end(), [](const PlayerPtr& p) { return p->bNobody; }), m_aPlayers.end());
    }
    void Seat(const PlayerPtr& p, int nSeat) {
        p->nSeat = nSeat;
        p->nBundleSeat = (uint32_t)nSeat;
        m_aPlayers.push_back(p);
    }
    static void Fill(Player* p, const Bundle& tZero) {  // without m_t: it hashes and copies
        p->bAlong = tZero.eStash == StashKind::Whole;
        p->pStash = std::make_shared<Bytes>(tZero.aStash);
        p->bFile = p->bAlong && tZero.tBaseStash != Print{};
        p->aSent = {{0, {PrintOf(tZero.aCharacter.data(), tZero.aCharacter.size()), p->bFile ? tZero.tStash : Print{}}, p->bFile}};
        p->tWritten = Clock::now();
    }
    PlayerPtr Find(int nSeat) const {
        for (const PlayerPtr& p : m_aPlayers) {
            if (p->nSeat == nSeat) {
                return p;
            }
        }
        return nullptr;
    }
    Kept* InFile(const Id& aId) {
        for (Kept& t : m_tFile.aKept) {
            if (!t.bOwn && t.tCollect.aId == aId) {
                return &t;
            }
        }
        return nullptr;
    }
    const Done* IsDone(const Id& aId) const {
        const auto it = std::find_if(m_tFile.aDone.begin(), m_tFile.aDone.end(), [&](const Done& t) { return t.tCollect.aId == aId; });
        return it == m_tFile.aDone.end() ? nullptr : &*it;
    }
    uint32_t UpTo(const Id& aId) const {
        const auto it = m_tUpTo.find(aId);
        return it == m_tUpTo.end() ? 0 : it->second;
    }
    bool IsPlaying(const Id& aId) const {
        return std::any_of(m_aPlayers.begin(), m_aPlayers.end(), [&](const PlayerPtr& p) { return p->bIn && !p->bOwn && p->tCollect.aId == aId; });
    }
    // For one more player: with all seats taken and the largest saves the frame file still keeps its limits.
    bool HasRoom() {
        const Guard tGuard(m_t);
        size_t nKept = 0, nBytes = 0;
        for (const Kept& t : m_tFile.aKept) {
            nKept += !IsGone(t);
            nBytes += IsGone(t) ? 0 : t.pPacked->size();
        }
        for (const Job* pJob : {m_pNext.get(), m_pWorking.get()}) {
            const size_t nLeft = !pJob ? 0 : (size_t)std::count_if(pJob->aParts.begin(), pJob->aParts.end(), [](const Part& t) { return !t.pPlayer->bIn; });
            nKept += nLeft;
            nBytes += nLeft * kMostPacked;
        }
        const size_t nMissed = (size_t)std::count_if(m_aPlayers.begin(), m_aPlayers.end(), [](const PlayerPtr& p) { return p->bMissed && !p->bIn; });
        nKept += nMissed;
        nBytes += nMissed * kMostPacked;
        constexpr size_t kRest = 1 << 20;  // names, keys, prints and the list of the done ones
        return nKept + kMostPlayers + 1 <= kMostKeptSaves && nBytes + (kMostPlayers + 1) * kMostPacked + kRest <= FrameFile::kMostBytes;
    }
    // Only a save that is out of the file may be called delivered: else a host that is killed now keeps one nobody has the note for.
    bool IsOut(const Id& aId) { return !m_bUnsure && !InFile(aId); }
    // It leaves the file at once, not with the next frame: at the end of a hosting there is none.
    void Drop(const Id& aId, uint32_t nUpTo) {
        uint32_t& n = m_tUpTo[aId];
        if (nUpTo > n) {
            n = nUpTo;
            m_bNew = true;
            m_tWake.notify_all();
        }
    }
    bool IsWaiting(const Id& aId) const {
        for (const Job* pJob : {m_pNext.get(), m_pWorking.get()}) {
            if (pJob && std::any_of(pJob->aParts.begin(), pJob->aParts.end(), [&](const Part& t) { return !t.pPlayer->bOwn && t.pPlayer->tCollect.aId == aId; })) {
                return true;
            }
        }
        return std::any_of(m_aPlayers.begin(), m_aPlayers.end(), [&](const PlayerPtr& p) { return p->bMissed && !p->bOwn && p->tCollect.aId == aId; });
    }
    void Confirm(const PlayerPtr& p, uint32_t nUpTo) {
        if (nUpTo <= p->nWritten) {
            return;
        }
        if (!p->bOwn) {
            Drop(p->tCollect.aId, nUpTo);  // first, as it needs memory
        }
        p->nWritten = nUpTo;
        p->tWritten = Clock::now();
        p->eFail = SaveState::None;
        while (p->aSent.size() > 1 && p->aSent[1].nNumber <= nUpTo) {
            p->aSent.erase(p->aSent.begin());
        }
        p->bFile = p->bFile || p->aSent.front().bFile;
    }
    void ConfirmKept(const Id& aId, uint32_t nUpTo) {
        const Kept* pKept = InFile(aId);
        if (!pKept) {
            return;
        }
        nUpTo = std::min(nUpTo, pKept->nNumber);
        Drop(aId, nUpTo);
        for (const PlayerPtr& p : m_aPlayers) {
            if (!p->bOwn && p->tCollect.aId == aId) {
                p->nSent = std::max(p->nSent, nUpTo);
                Confirm(p, nUpTo);
            }
        }
    }
    // A frame that never got on the disk is replaced, but not what it has of players the newer one doesn't have: they left.
    static void Merge(Job* ptNew, const Job& tOld) {
        const size_t nNew = ptNew->aParts.size();
        ptNew->aParts.reserve(nNew + tOld.aParts.size());
        for (const Part& t : tOld.aParts) {
            if (std::none_of(ptNew->aParts.begin(), ptNew->aParts.begin() + (long)nNew, [&](const Part& tNew) { return tNew.pPlayer == t.pPlayer; })) {
                ptNew->aParts.push_back(t);
            }
        }
    }
    void TakeBack() {
        if (m_pWorking && m_pNext) {
            Merge(m_pNext.get(), *m_pWorking);
        } else if (m_pWorking) {
            m_pNext = std::move(m_pWorking);
        }
        m_pWorking.reset();
    }
    bool IsGone(const Kept& t) const { return !t.bOwn && (t.nNumber <= UpTo(t.tCollect.aId) || OnDisk::IsOver(t.tAge)); }
    bool HasRubbish() const {
        return std::any_of(m_tFile.aKept.begin(), m_tFile.aKept.end(), [&](const Kept& t) { return IsGone(t); });
    }
    // Gone with nothing kept, as before their first save: the next hosting has to know that too.
    bool IsUnlisted(const Player& p) {
        const Id& aId = p.tCollect.aId;
        return !p.bOwn && (!p.bIn || m_bEnding) && p.nWritten >= p.nOnDisk && !InFile(aId) && !IsWaiting(aId) && !IsDone(aId);
    }
    bool HasUnlisted() {
        return std::any_of(m_aPlayers.begin(), m_aPlayers.end(), [&](const PlayerPtr& p) { return IsUnlisted(*p); });
    }
    bool HasFrameWork() { return m_pNext || m_bRewrite || m_bUnsure || HasRubbish() || HasUnlisted(); }
    // Not while the file may be a newer one: then this is not the pair in it.
    Kept* OwnInFile() {
        for (Kept& t : m_tFile.aKept) {
            if (!m_bUnsure && t.bOwn && t.bHardcore == (m_tMine.eKind == Kind::Hardcore)) {
                return &t;
            }
        }
        return nullptr;
    }

    // ---- the disk thread ----

    void Run() {
        std::unique_lock<std::mutex> tLock(m_t);
        for (;;) {
            const auto HasWork = [&] { return HasFrameWork() || HasMissed() || OwnInFile(); };
            for (;;) {
                const bool bWork = HasWork();
                if (m_bEnding || (bWork && m_bNew) || (bWork && Clock::now() >= m_tRetry)) {
                    break;
                }
                if (bWork) {
                    m_tWake.wait_until(tLock, m_tRetry);
                } else {
                    m_tWake.wait(tLock);
                }
            }
            const bool bLast = m_bEnding;
            m_bNew = false;
            m_nRound++;
            bool bFailed = false;
            if (HasMissed()) {
                try {
                    (void)Take();
                } catch (const std::bad_alloc&) {
                    bFailed = true;
                }
            }
            try {
                TakeBack();  // what found no memory for it the last time
                if (IsHeldBack()) {
                    LookAtOwn(&tLock);
                }
                if (HasFrameWork()) {
                    bFailed = !WriteFrame(&tLock) || bFailed;
                }
                if (OwnInFile()) {
                    bFailed = !WriteOwn(&tLock) || bFailed;
                }
            } catch (const std::bad_alloc&) {  // not saved, and nobody knows how far it came
                if (!tLock.owns_lock()) {
                    tLock.lock();
                }
                try {
                    TakeBack();
                } catch (const std::bad_alloc&) {  // it stays where it is until the next round
                }
                m_nError = ENOMEM;
                m_bUnsure = m_bRewrite = m_bNeedsBytes = bFailed = true;
            }
            m_nFailedRound = bFailed ? m_nRound : m_nFailedRound;
            m_tRetry = bFailed ? Clock::now() + kDiskFullRetry : Clock::time_point();
            m_tWake.notify_all();
            if (bLast) {
                m_bStopped = true;
                return;
            }
        }
    }

    // The next start must know every pair that may lie in the Save folder. With the list full no newer frame is written, for anybody,
    // until it is certain what lies there. Two: what WriteOwn adds at most.
    bool IsHeldBack() const {
        return m_pNext && m_aPlayers.front()->aBase.size() + 2 > FrameFile::kMostBases &&
               std::any_of(m_pNext->aParts.begin(), m_pNext->aParts.end(), [](const Part& t) { return t.pPlayer->bOwn; });
    }
    // Nothing under way, and the files synced: then the next start finds only these.
    void LookAtOwn(std::unique_lock<std::mutex>* ptLock) {
        ptLock->unlock();
        const StashFile::Recovered t = StashFile::Recover(*m_tMine.pLock, m_tMine.eKind);
        int nError = t.nError;
        bool bCertain = t.MayLoad() && t.eAnswer != StashFile::Recovery::SetAside;
        if (bCertain) {
            nError = OnDisk::SyncPair(m_tMine.pLock->Dir(), m_tMine.sName, m_tMine.eKind == Kind::Hardcore);
            bCertain = !nError;
        }
        const StashFile::Pair tNow = bCertain ? StashFile::Fingerprints(*m_tMine.pLock, m_tMine.eKind, m_tMine.sName) : StashFile::Pair();
        const Found tCharacter = FoundOf(tNow.tCharacter), tStash = FoundOf(tNow.tStash);
        ptLock->lock();
        std::vector<PairPrint>& a = m_aPlayers.front()->aBase;
        const auto Has = [&](Print PairPrint::*pt, const Print& tPrint) {
            return std::any_of(a.begin(), a.end(), [&](const PairPrint& e) { return e.*pt == tPrint; });
        };
        const bool bAlong = m_tMine.tZero.eStash == StashKind::Whole;
        bCertain = bCertain && tCharacter && (!bAlong || tStash);
        // Files that nobody here wrote are written over as with every other save, or nobody would get one until the end. But they are copied first.
        if (bCertain && (!Has(&PairPrint::tCharacter, *tCharacter) || (bAlong && !Has(&PairPrint::tStash, *tStash)))) {
            ptLock->unlock();
            std::string sCopy;
            nError = m_tMine.pWatch->Note();  // the copy is not in the Save folder, where the next OpenSaves looks
            nError = nError ? nError : CopyPair(*m_tMine.pLock, m_tMine.eKind, m_tMine.sName, bAlong, &sCopy);
            nError = nError == ENOENT && *tCharacter == Print{} ? 0 : nError;
            ptLock->lock();
            bCertain = !nError;
        }
        m_nOwnError = bCertain ? 0 : nError ? nError : EIO;
        if (bCertain) {
            a = {{*tCharacter, bAlong ? *tStash : a.front().tStash}};
            m_bNeedsBytes = true;
            if (bAlong) {
                m_tMine.tStash = tNow.tStash;
            }
        }
    }

    bool WriteFrame(std::unique_lock<std::mutex>* ptLock) {
        const bool bHeldBack = IsHeldBack();
        if (bHeldBack && !m_bRewrite && !m_bUnsure && !HasRubbish() && !HasUnlisted()) {
            m_nError = m_nOwnError;
            SayFailed(m_nError, "host");
            return false;
        }
        if (!bHeldBack) {
            m_pWorking = std::move(m_pNext);
        }
        FrameFile::Frame tFrame;
        tFrame.nHosting = m_nHosting;
        tFrame.nFrame = m_nNumber;
        std::vector<std::pair<Part, Kept>> aNew;
        if (m_pWorking) {
            for (const Part& tPart : m_pWorking->aParts) {
                const Player& p = *tPart.pPlayer;
                Kept t;
                t.bOwn = p.bOwn;
                t.bHardcore = m_tMine.eKind == Kind::Hardcore;
                t.tOwner = p.tOwner;
                t.sHost = m_tMine.tFacts.sName;
                t.tCollect = p.tCollect;
                t.nSaved = t.tAge.nSeen = UnixTime();
                t.aBase = p.aBase;
                t.nSeat = p.nBundleSeat;
                aNew.emplace_back(tPart, std::move(t));
            }
        }
        std::vector<Kept> aOld;
        std::vector<Secret> aDone;
        const bool bGrow = FrameDaily().IsDue(m_sPath);
        for (const Kept& t : m_tFile.aKept) {
            if (!IsGone(t)) {
                aOld.push_back(t);
                if (bGrow) {
                    OnDisk::Grow(&aOld.back().tAge, UnixTime());
                }
            } else if (!OnDisk::IsOver(t.tAge) && !m_aDeleted.count(t.tCollect.aId)) {
                aDone.push_back(t.tCollect);
            }
        }
        for (const PlayerPtr& p : m_aPlayers) {
            if (IsUnlisted(*p)) {
                aDone.push_back(p->tCollect);
            }
        }
        tFrame.aDone = m_tFile.aDone;
        if (bGrow) {
            GrowDone(&tFrame.aDone);
        }
        std::vector<PairPrint> aConfirmed;
        std::vector<bool> abFile;
        for (const auto& t : aNew) {
            const Player& p = *t.first.pPlayer;
            aConfirmed.push_back(p.bOwn ? p.aBase.front() : p.aSent.front().tPrints);
            abFile.push_back(p.bFile);
        }
        const bool bRewrite = m_bRewrite;
        m_bRewrite = false;
        ptLock->unlock();

        std::set<const Player*> aTooLarge;
        std::vector<PairPrint> aPrints(aNew.size());
        for (size_t i = 0; i < aNew.size(); i++) {
            const Part& tPart = aNew[i].first;
            if (tPart.pStash) {
                StashFile::Seal(tPart.pStash.get());  // the game's step left this out
            }
            Bundle t;
            t.nHosting = m_nHosting;
            t.nSeat = aNew[i].second.nSeat;
            t.nNumber = t.nFrame = tPart.nNumber;
            t.aCharacter = *tPart.pCharacter;
            t.eStash = tPart.eStash;
            if (t.eStash == StashKind::Whole) {
                t.aStash = *tPart.pStash;
            } else if (t.eStash == StashKind::Same) {
                t.tStash = PrintOf(tPart.pStash->data(), tPart.pStash->size());
            }
            abFile[i] = abFile[i] || (t.eStash == StashKind::Whole && !IsEmptyStash(t.aStash));
            t.tBaseCharacter = aConfirmed[i].tCharacter;
            t.tBaseStash = aConfirmed[i].tStash;
            aPrints[i].tCharacter = PrintOf(t.aCharacter.data(), t.aCharacter.size());
            if (FrameFile::Fill(&aNew[i].second, std::move(t))) {
                tFrame.aKept.push_back(aNew[i].second);
                aPrints[i].tStash = abFile[i] ? aNew[i].second.pBundle->tStash : Print{};
            } else {
                aTooLarge.insert(tPart.pPlayer.get());
            }
        }
        for (Kept& t : aOld) {
            const bool bNewer = std::any_of(tFrame.aKept.begin(), tFrame.aKept.end(), [&](const Kept& tNew) {
                return t.bOwn == tNew.bOwn && (t.bOwn ? t.bHardcore == tNew.bHardcore : t.tCollect.aId == tNew.tCollect.aId);
            });
            if (!bNewer) {
                tFrame.aKept.push_back(std::move(t));
            }
        }
        std::set<Id> aKeptIds;
        for (const Kept& t : tFrame.aKept) {
            aKeptIds.insert(t.tCollect.aId);
        }
        tFrame.aDone.erase(std::remove_if(tFrame.aDone.begin(), tFrame.aDone.end(), [&](const Done& t) { return aKeptIds.count(t.tCollect.aId) != 0; }),
                           tFrame.aDone.end());
        for (const Secret& t : aDone) {
            if (!aKeptIds.count(t.aId)) {
                FrameFile::AddDone(&tFrame.aDone, t, UnixTime());
            }
        }
        bool bMayBeThere = false;
        const int nError = SaveFrame(m_sPath, m_sGame, tFrame, &bMayBeThere);
        if (nError) {
            SayFailed(nError, "host");
        }
        ptLock->lock();
        m_nError = nError ? nError : bHeldBack ? m_nOwnError : 0;
        m_bUnsure = nError && (m_bUnsure || bMayBeThere);
        if (nError) {
            m_bRewrite = m_bRewrite || bRewrite;
            TakeBack();
        } else {
            m_tFile = std::move(tFrame);
            Forget();
            for (size_t i = 0; i < aNew.size(); i++) {
                const auto& t = aNew[i];
                Player& p = *t.first.pPlayer;
                if (aTooLarge.count(&p)) {
                    p.nTooLarge = t.first.nNumber;
                    continue;
                }
                p.nOnDisk = t.first.nNumber;
                if (p.bOwn) {
                    p.pStashInFile = t.first.pStash;
                } else {
                    p.aSent.push_back({t.first.nNumber, aPrints[i], abFile[i]});
                }
            }
        }
        m_pWorking.reset();
        return !m_nError;
    }

    // Of saves that are out of the file.
    void Forget() {
        for (auto it = m_tUpTo.begin(); it != m_tUpTo.end();) {
            it = InFile(it->first) ? std::next(it) : m_tUpTo.erase(it);
        }
        for (auto it = m_aDeleted.begin(); it != m_aDeleted.end();) {
            it = InFile(*it) ? std::next(it) : m_aDeleted.erase(it);
        }
    }

    static bool IsEmptyStash(const Bytes& a) {
        StashFile::Stash t;
        return StashFile::Parse(a, ModId(), Kind::Softcore, &t) == StashFile::State::Whole ? StashFile::IsEmpty(t)
               : StashFile::Parse(a, ModId(), Kind::Hardcore, &t) == StashFile::State::Whole && StashFile::IsEmpty(t);
    }

    bool WriteOwn(std::unique_lock<std::mutex>* ptLock) {
        const Kept tOwn = *OwnInFile();
        const PlayerPtr p = m_aPlayers.front();  // the host is always the first
        const std::shared_ptr<Bytes> pStash = p->pStashInFile;
        ptLock->unlock();
        const Bundle& tBundle = *tOwn.pBundle;
        const bool bWhole = tBundle.eStash == StashKind::Whole, bAlong = tBundle.eStash != StashKind::None;
        const Print tCharacter = PrintOf(tBundle.aCharacter.data(), tBundle.aCharacter.size());
        const auto StashNow = [&] { return FoundOf(m_tMine.tStash) ? *FoundOf(m_tMine.tStash) : Print{}; };
        ptLock->lock();
        // Before the first step: it may lie there whatever comes, a lack of memory too: in the stash's pending file, which the next start
        // finishes, or in place without its sync.
        if (!FrameFile::AddBase(&p->aBase, {tCharacter, bAlong ? tBundle.tStash : StashNow()})) {
            p->eFail = SaveState::WriteFailed;
            return false;
        }
        ptLock->unlock();
        StashFile::Written t;
        const auto Write = [&](const Bytes* pBytes) {
            t = StashFile::WritePair(*m_tMine.pLock, m_tMine.eKind, m_tMine.sName, tBundle.aCharacter, pBytes, m_tMine.tStash);
            m_tMine.tStash = t.tBase;
            m_bNeedsBytes = !(t.bSafe && pBytes) && (m_bNeedsBytes || t.eWhy == StashFile::Why::ChangedOutside || !t.sAsideFile.empty());
        };
        Write(bWhole || (bAlong && m_bNeedsBytes) ? pStash.get() : nullptr);
        if (!t.bSafe && t.eWhy == StashFile::Why::ChangedOutside) {
            Write(bAlong ? pStash.get() : nullptr);
        }
        if (!t.bSafe) {
            SayFailed(t.nError, "host");
        }
        const int nMarkError = t.bSafe ? FrameFile::MarkDone(m_sPath, tOwn.bHardcore) : 0;

        ptLock->lock();
        const PairPrint tNow{tCharacter, StashNow()};
        if (!t.bSafe) {
            p->eFail = WhyNot(t);
            return false;
        }
        if (t.bFinished) {
            p->aBase = {tNow};
        } else {  // only in the stash's pending file: the files are still older ones
            (void)FrameFile::AddBase(&p->aBase, tNow);
        }
        p->aSent.push_back({tOwn.nNumber, tNow, tNow.tStash != Print{}});
        p->nSent = std::max(p->nSent, tOwn.nNumber);
        Confirm(p, tOwn.nNumber);
        m_tFile.aKept.erase(std::remove_if(m_tFile.aKept.begin(), m_tFile.aKept.end(),
                                           [&](const Kept& e) { return e.bOwn && e.bHardcore == tOwn.bHardcore; }),
                            m_tFile.aKept.end());
        m_bRewrite = m_bRewrite || nMarkError != 0;
        return true;
    }

    Mine m_tMine;
    std::string m_sGame, m_sPath;
    uint64_t m_nHosting = 0;
    std::thread m_tThread;
    bool m_bNeedsBytes = false;  // the disk thread's: the stash on the disk may be another one than ours

    std::mutex m_t;  // over all that follows; never held while a file is touched
    std::condition_variable m_tWake;
    std::vector<PlayerPtr> m_aPlayers;  // also those who left
    uint32_t m_nNumber = 0;
    std::unique_ptr<Job> m_pNext, m_pWorking;
    bool m_bNew = false, m_bRewrite = false, m_bEnding = false, m_bStopped = false;
    std::atomic<bool> m_bOver{false};  // only for End
    bool m_bUnsure = false;  // the last write may or may not be in the file: nothing is sent, dropped or called finished
    int m_nError = 0;  // of the last try to write the frame file
    int m_nOwnError = 0;  // why it isn't certain what lies in the Save folder, while IsHeldBack
    uint32_t m_nRound = 0, m_nFailedRound = 0;  // of the disk thread
    Clock::time_point m_tRetry;
    FrameFile::Frame m_tFile;         // what is in the file for certain
    std::map<Id, uint32_t> m_tUpTo;  // what is confirmed or dropped, and may still be in the file
    std::set<Id> m_aDeleted;          // by the player here, not confirmed
};

}  // namespace

// Every call keeps its hosting alive. Hosting::End has run before End returns, so a later game never meets a write of this one.
// No memory: as when the disk doesn't take it.
template <class T, class Fn>
static T OrIfNoMemory(T tElse, Fn fn) {
    try {
        return fn();
    } catch (const std::bad_alloc&) {
        return tElse;
    }
}
template <class Fn>
static bool Tries(Fn fn) {
    return OrIfNoMemory(false, [&] {
        fn();
        return true;
    });
}

struct HostSaves::Impl {
    std::mutex tBeginEnd;  // taken before t
    std::mutex t;
    std::shared_ptr<Hosting> pNow;

    std::shared_ptr<Hosting> Now() {
        const Guard tGuard(t);
        return pNow;
    }
    void Set(std::shared_ptr<Hosting> p) {
        const Guard tGuard(t);
        pNow.swap(p);
    }
    void End() {  // with tBeginEnd held
        const auto p = Now();
        Set(nullptr);
        if (p) {
            p->End();
        }
    }
};
HostSaves::HostSaves() : m_p(std::make_unique<Impl>()) {}
HostSaves::~HostSaves() { End(); }

bool HostSaves::Begin(uint64_t nHosting, const std::string& sCharacter, bool bStash, Bundle* ptOwn, Verdict* peVerdict, std::string* psWhy) {
    const Guard tGuard(m_p->tBeginEnd);
    m_p->End();
    try {
        const auto p = std::make_shared<Hosting>();
        if (!p->Begin(nHosting, sCharacter, bStash, ptOwn, peVerdict, psWhy)) {
            return false;
        }
        m_p->Set(p);
        return true;
    } catch (const std::exception&) {  // no memory, or no thread
        *peVerdict = Verdict::Failed;
        psWhy->clear();
        return false;
    }
}
bool HostSaves::Check(const Bundle& tZero, Owner* ptOwner, Verdict* peVerdict) {
    *peVerdict = Verdict::Failed;
    const auto p = m_p->Now();
    const bool bDone = p && Tries([&] { (void)p->Check(tZero, ptOwner, peVerdict); });
    if (!bDone) {
        *peVerdict = Verdict::Failed;
    }
    return *peVerdict == Verdict::Welcome;
}
bool HostSaves::Joined(int nSeat, const Owner& tOwner, const Bundle& tZero, const Secret& tCollect) {
    const auto p = m_p->Now();
    return p && p->Joined(nSeat, tOwner, tZero, tCollect);
}
uint32_t HostSaves::Frame(std::vector<Taken> aEverybody) {
    const auto p = m_p->Now();
    return p ? p->Frame(std::move(aEverybody)) : 0;
}
void HostSaves::Leaves(int nSeat) {
    if (const auto p = m_p->Now()) {
        p->Leaves(nSeat);
    }
}
Packed HostSaves::ToSend(int nSeat) {
    const auto p = m_p->Now();
    return p ? p->ToSend(nSeat) : Packed();
}
void HostSaves::Confirmed(int nSeat, uint32_t nUpTo) {
    if (const auto p = m_p->Now()) {
        (void)Tries([&] { p->Confirmed(nSeat, nUpTo); });  // else it is only kept longer
    }
}
void HostSaves::Failed(int nSeat, uint32_t nNumber, SaveState eWhy) {
    if (const auto p = m_p->Now()) {
        p->Failed(nSeat, nNumber, eWhy);
    }
}
SaveInfo HostSaves::StateOf(int nSeat) {
    const auto p = m_p->Now();
    return p ? p->StateOf(nSeat) : SaveInfo();
}
bool HostSaves::IsFull() {
    const auto p = m_p->Now();
    return p && p->IsFull();
}
bool HostSaves::AllConfirmed(int nSeat) {
    const auto p = m_p->Now();
    return p && p->AllConfirmed(nSeat);
}
bool HostSaves::FindKey(const std::array<uint8_t, 16>& aId, std::array<uint8_t, 32>* paKey) {
    const auto p = m_p->Now();
    return p && p->FindKey(aId, paKey);
}
Keeps HostSaves::Kept(const std::array<uint8_t, 16>& aId, uint32_t nWritten, Packed* ptPacked) {
    *ptPacked = {};
    const auto p = m_p->Now();
    return OrIfNoMemory(Keeps::Later, [&] { return p ? p->Give(aId, nWritten, ptPacked) : Keeps::Later; });
}
void HostSaves::KeptDone(const std::array<uint8_t, 16>& aId, uint32_t nUpTo, bool) {
    if (const auto p = m_p->Now()) {
        (void)Tries([&] { p->KeptDone(aId, nUpTo); });
    }
}
bool HostSaves::HasNewer(const Owner& tOwner) {  // no hosting: nobody has looked, so nobody may join over it
    const auto p = m_p->Now();
    return !p || p->HasNewer(tOwner);
}
void HostSaves::KeepLonger() {
    if (const auto p = m_p->Now()) {
        p->KeepLonger();
    }
}
void HostSaves::End() {
    const Guard tGuard(m_p->tBeginEnd);
    m_p->End();
}

// ---- guest ----

namespace {
struct Playing {
    Mine tMine;
    bool bOpen = false;
    uint64_t nNote = 0;
    Bytes aBase;  // the stash as it came along; empty: there was no file
    Loss tLoss;   // of the last stash written
    Bundle tWaiting;
    bool bWaiting = false;
    bool bDied = false;  // the character of tWaiting, or the one at home

    bool MakeNote(const Game& tGame, uint64_t nHosting, uint32_t nSeat, const Secret& tCollect);
    bool BeforeSending(const uint8_t* pMessage, size_t nSize);
    SaveState Arrived(const Bundle& tBundle);
    Collected WeighIt(const Bundle& tBundle, uint64_t nHostingNow);
    Collected Decide(Choice eChoice);
    Collected Take(const Note& tNote, const Bundle& tBundle, const Check::SaveFacts& tFacts, bool bChosen, uint64_t nHostingNow);
    void AllConfirmed(uint32_t nUpTo);

    bool Find(Note* pt) const { return bOpen && Notebook::The().Find(nNote, pt); }

    // The files now, with nothing under way. False: they can't be looked at.
    bool Look(Found* ptCharacter, Found* ptStash, int* pnError) {
        {
            const PhoneSetup::OpenSaves t(tMine.pLock->Dir(), ModId());  // a cut-off restore and the last save, and a note of what is set aside
            if (!t.IsWhole(tMine.eKind)) {
                *pnError = t.IsTooNew() ? ENOTSUP : t.Error();
                return false;
            }
        }
        *pnError = OnDisk::SyncPair(tMine.pLock->Dir(), tMine.sName, tMine.eKind == Kind::Hardcore);
        if (*pnError) {
            return false;
        }
        const StashFile::Pair tNow = StashFile::Fingerprints(*tMine.pLock, tMine.eKind, tMine.sName);
        tMine.tStash = tNow.tStash;
        *ptCharacter = FoundOf(tNow.tCharacter);
        *ptStash = FoundOf(tNow.tStash);
        return true;
    }

    // The character in the file now, if it is the note's own and has died. Else nothing. False: it can't be read.
    bool ReadDead(const Note& tNote, Bytes* pa, int* pnError) const {
        const OnDisk::State eState = OnDisk::ReadAll(CharacterFile(tMine.pLock->Dir(), tMine.sName), kMostFile, pa, pnError);
        if (eState != OnDisk::State::Whole && eState != OnDisk::State::Missing) {
            *pnError = *pnError ? *pnError : EIO;
            return false;
        }
        constexpr size_t kName = 0x14, kNameBytes = 16;
        const auto U32 = [&](size_t n) { return ByteReader(pa->data() + n, 4).U32(); };
        if (pa->size() < 0x30 || !IsDead(U32(0x24)) || (*pa)[0x28] != tNote.tOwner.nClass || U32(0x2C) != tNote.tOwner.nMade ||
            std::string((const char*)pa->data() + kName, strnlen((const char*)pa->data() + kName, kNameBytes)) != tNote.tOwner.sName) {
            pa->clear();
        }
        return true;
    }

    // 7.4. The fingerprint over all of it was checked when the bundle was put together.
    bool IsRight(const Note& tNote, const Bundle& t, Check::SaveFacts* ptFacts) {
        const auto pTables = Tables();
        Check::Fault tFault{};
        if (!pTables || !t.nNumber || t.nNumber > kMostSaveNumber || t.nHosting != tNote.nHosting || t.nSeat != tNote.nSeat || (t.eStash == StashKind::None) == tNote.bStash ||
            !Check::CheckSave(t.aCharacter.data(), t.aCharacter.size(), *pTables, Check::Way::ComesBack, ptFacts, &tFault)) {
            return false;
        }
        constexpr uint32_t kFixed = kStatusHardcore | kStatusExpansion;
        const uint32_t nStatus = (tNote.bHardcore ? kStatusHardcore : 0) | (tNote.bExpansion ? kStatusExpansion : 0);
        if (ptFacts->sName != tNote.tOwner.sName || ptFacts->nClass != tNote.tOwner.nClass || ptFacts->nMade != tNote.tOwner.nMade ||
            (ptFacts->nStatus & kFixed) != nStatus || ptFacts->nLevel < tNote.nLevel || ptFacts->nSeed != tNote.nSeed) {
            return false;
        }
        const Print& tLast = tNote.tWritten.tPrints.tStash;
        if (t.eStash == StashKind::Same) {
            return tLast != Print{} && t.tStash == tLast;
        }
        return t.eStash == StashKind::None || (t.tStash == PrintOf(t.aStash.data(), t.aStash.size()) &&
                                              IsNoFault(FaultBack(aBase, t.aStash, tNote.tRecord, RulesOf(tMine.eKind, *pTables))));
    }
    // Note, WritePair, note. tStashNow: the file's.
    SaveState Write(const Bundle& t, const Check::SaveFacts& tFacts, const Found& tCharacterNow, const Found& tStashNow) {
        Notebook& tBook = Notebook::The();
        const bool bWhole = t.eStash == StashKind::Whole;
        const int nError = tBook.Change(nNote, [&](Note* pt) { NoteFile::BeginTry(pt, t, tCharacterNow, tStashNow); });
        if (nError) {
            SayFailed(nError, "guest");
            return IsSpace(nError) ? SaveState::NoSpace : SaveState::WriteFailed;
        }
        const StashFile::Written tWritten =
            StashFile::WritePair(*tMine.pLock, tMine.eKind, tMine.sName, t.aCharacter, bWhole ? &t.aStash : nullptr, tMine.tStash);
        tMine.tStash = tWritten.tBase;
        if (!tWritten.bSafe) {
            SayFailed(tWritten.nError, "guest");
            return WhyNot(tWritten);
        }
        if (bWhole) {
            tLoss = LossOf(aBase, t.aStash, ModId(), tMine.eKind);
            if (tLoss.eWhat != Loss::Nothing) {
                KeepCopy(tMine);
            }
        }
        // If this fails, the note on the disk still says what was being written, and the next start sees that it lies there. But here it
        // counts at once: the next bundle may say Same about this stash.
        const auto Done = [&](Note* pt) {
            const Found tStash = bWhole ? FoundOf(tMine.tStash) : Found(pt->tWritten.tPrints.tStash);
            NoteFile::EndTry(pt, t.nNumber, tStash ? *tStash : t.tStash);
            pt->nLevel = tFacts.nLevel;
            pt->tAge = {0, 0, UnixTime()};
        };
        (void)tBook.Change(nNote, Done, true);
        return SaveState::Written;
    }

    Collected Say(Collected::What eWhat, const std::string& sWhy = "") const {
        Collected t;
        Note tNote;
        if (Find(&tNote)) {
            t.tNote = Notebook::InfoOf(tNote);
        }
        t.eWhat = eWhat;
        t.sWhy = sWhy;
        t.bStash = bWaiting && tWaiting.eStash == StashKind::Whole;
        t.bDied = bDied;
        return t;
    }
    Collected Put(const Bundle& t, const Check::SaveFacts& tFacts, const Found& tCharacterNow, const Found& tStashNow) {
        switch (Write(t, tFacts, tCharacterNow, tStashNow)) {
        case SaveState::Written:
            return Say(Collected::Delivered);
        case SaveState::NoSpace:
            return Say(Collected::Failed, kFull);
        default:
            return Say(Collected::Failed, "Writing failed.");
        }
    }
};
}  // namespace

// One call at a time, so End waits for a write that is under way.
struct GuestSaves::Impl {
    std::mutex t;
    std::unique_ptr<Playing> p;
    Loss tLast;  // of a game that has ended

    void Reset() {
        p.reset();
        tLast = {};
    }
};
GuestSaves::GuestSaves() : m_p(std::make_unique<Impl>()) {}
GuestSaves::~GuestSaves() = default;

bool GuestSaves::Begin(const std::string& sCharacter, bool bStash, Bundle* ptZero, Verdict* peVerdict, std::string* psWhy) {
    const Guard tGuard(m_p->t);
    m_p->Reset();
    *peVerdict = Verdict::Failed;
    const bool bDone = Tries([&] {
        auto p = std::make_unique<Playing>();
        if (OpenMine(sCharacter, bStash, &p->tMine, peVerdict, psWhy)) {
            p->aBase = p->tMine.tPrints.tStash == Print{} ? Bytes() : p->tMine.tZero.aStash;
            *ptZero = p->tMine.tZero;
            m_p->p = std::move(p);
        }
    });
    if (!bDone) {
        *peVerdict = Verdict::Failed;
        psWhy->clear();
    }
    return m_p->p != nullptr;
}

bool GuestSaves::MakeNote(const Game& tGame, uint64_t nHosting, uint32_t nSeat, const Secret& tCollect) {
    const Guard tGuard(m_p->t);
    return OrIfNoMemory(false, [&] { return m_p->p && m_p->p->MakeNote(tGame, nHosting, nSeat, tCollect); });
}
bool Playing::MakeNote(const Game& tGame, uint64_t nHosting, uint32_t nSeat, const Secret& tCollect) {
    if (bOpen) {
        return false;
    }
    Note t;
    t.tAge.nSeen = UnixTime();
    t.tCollect = tCollect;
    t.sHost = tGame.sHost;
    t.sGame = ModId();
    t.sPatchSha = tGame.sPatchSha;
    t.tOwner = {tMine.tFacts.sName, tMine.tFacts.nClass, tMine.tFacts.nMade};
    t.bHardcore = tMine.eKind == Kind::Hardcore;
    t.bExpansion = tMine.tFacts.nStatus & kStatusExpansion;
    t.nLevel = tMine.tFacts.nLevel;
    t.nSeed = tMine.tFacts.nSeed;
    t.nHosting = nHosting;
    t.nSeat = nSeat;
    t.bStash = tMine.tZero.eStash == StashKind::Whole;
    t.tWritten = {0, tMine.tPrints};
    if (Notebook::The().Make(&t, aBase)) {
        return false;
    }
    nNote = t.nId;
    bOpen = true;
    return true;
}

bool GuestSaves::BeforeSending(const uint8_t* pMessage, size_t nSize) {
    const Guard tGuard(m_p->t);
    return OrIfNoMemory(false, [&] { return m_p->p && m_p->p->BeforeSending(pMessage, nSize); });
}
bool Playing::BeforeSending(const uint8_t* pMessage, size_t nSize) {
    Note tNote;
    if (!Find(&tNote)) {
        return false;
    }
    if (!tNote.bStash) {
        return true;
    }
    const auto CodeOf = [](uint16_t n) {
        NoteFile::Code tCode{};
        const auto pTables = Tables();
        if (pTables && n < pTables->Rows().aItems.size()) {
            memcpy(tCode.data(), &pTables->Rows().aItems[n].nCode, tCode.size());
        }
        return tCode;
    };
    const NoteFile::Record tTouched = MayChange(pMessage, nSize, CodeOf);
    return !NoteFile::Add(&tNote.tRecord, tTouched) ||
           Notebook::The().Change(nNote, [&](Note* pt) { (void)NoteFile::Add(&pt->tRecord, tTouched); }) == 0;
}

static Collected Only(Collected::What eWhat, const char* szWhy = "") {
    Collected t;
    t.eWhat = eWhat;
    t.sWhy = szWhy;
    return t;
}

SaveState GuestSaves::Arrived(const Bundle& tBundle) {
    const Guard tGuard(m_p->t);
    return OrIfNoMemory(SaveState::WriteFailed, [&] { return m_p->p ? m_p->p->Arrived(tBundle) : SaveState::WriteFailed; });
}
SaveState Playing::Arrived(const Bundle& tBundle) {
    Note tNote;
    if (!Find(&tNote)) {
        return SaveState::WriteFailed;
    }
    Check::SaveFacts tFacts{};
    if (!IsRight(tNote, tBundle, &tFacts)) {
        return SaveState::Refused;
    }
    // Only the newest one again, for a host that didn't get the answer. An older one, or another one of the same number, is no save.
    if (tBundle.nNumber <= tNote.tWritten.nNumber) {
        const bool bAgain = tBundle.nNumber == tNote.tWritten.nNumber &&
                            tNote.tWritten.tPrints.tCharacter == PrintOf(tBundle.aCharacter.data(), tBundle.aCharacter.size()) &&
                            (tBundle.eStash == StashKind::None || tBundle.tStash == tNote.tWritten.tPrints.tStash);
        return bAgain ? SaveState::Written : SaveState::Refused;
    }
    Found tCharacter, tStash;
    int nError;
    if (!Look(&tCharacter, &tStash, &nError)) {
        SayFailed(nError, "guest");
        return IsSpace(nError) ? SaveState::NoSpace : SaveState::WriteFailed;
    }
    Bytes aDead;
    if (!ReadDead(tNote, &aDead, &nError)) {
        SayFailed(nError, "guest");
        return SaveState::WriteFailed;
    }
    if (!aDead.empty() && !IsDead(tFacts.nStatus)) {
        return SaveState::Refused;
    }
    const NoteFile::Weight eWeight = NoteFile::Weigh(tNote, tBundle.eStash, tCharacter, tStash);
    if (eWeight != NoteFile::Weight::Write && eWeight != NoteFile::Weight::CharacterAlone) {
        return SaveState::WriteFailed;  // changed under our lock. The host keeps it, and the player is asked when it is collected
    }
    return Write(tBundle, tFacts, tCharacter, tStash);
}

static std::unique_ptr<Playing> OpenNote(uint64_t nNote, Secret* ptCollect, uint32_t* pnWritten, Print* ptCharacter, Print* ptStash, std::string* psWhy) {
    Note tNote;
    if (!Notebook::The().Find(nNote, &tNote) || tNote.sGame != ModId()) {
        return nullptr;
    }
    auto p = std::make_unique<Playing>();
    p->tMine.sName = tNote.tOwner.sName;
    p->tMine.eKind = KindOf(tNote.bHardcore);
    p->tMine.pLock = std::make_unique<StashFile::Lock>(InstallDir() + "/Save", ModId());
    if (!p->tMine.pLock->IsHeld()) {
        const int nLockError = p->tMine.pLock->Error();
        *psWhy = nLockError == EWOULDBLOCK ? kBusy : IsSpace(nLockError) ? kFull : Unreadable(nLockError, "the saves can't be locked");
        return nullptr;
    }
    Found tCharacter, tStash;
    int nError = 0;
    if (!p->Look(&tCharacter, &tStash, &nError) || !tCharacter || (tNote.bStash && !tStash) ||
        (tNote.bStash && Notebook::The().ReadBase(nNote, &p->aBase) != OnDisk::State::Whole)) {
        return nullptr;
    }
    if (NoteFile::Settle(&tNote, tCharacter, tStash) &&
        Notebook::The().Change(nNote, [&](Note* pt) { (void)NoteFile::Settle(pt, tCharacter, tStash); }) != 0) {
        return nullptr;
    }
    p->nNote = nNote;
    p->bOpen = true;
    *ptCollect = tNote.tCollect;
    *pnWritten = tNote.tWritten.nNumber;
    *ptCharacter = *tCharacter;
    *ptStash = tStash ? *tStash : Print{};
    return p;
}
bool GuestSaves::Open(uint64_t nNote, Secret* ptCollect, uint32_t* pnWritten, Print* ptCharacter, Print* ptStash, std::string* psWhy) {
    std::string sWhy;
    const Guard tGuard(m_p->t);
    m_p->Reset();
    (void)Tries([&] { m_p->p = OpenNote(nNote, ptCollect, pnWritten, ptCharacter, ptStash, &sWhy); });
    if (psWhy) {
        *psWhy = sWhy;
    }
    return m_p->p != nullptr;
}

Collected GuestSaves::Weigh(const Bundle& tBundle, uint64_t nHostingNow) {
    const Guard tGuard(m_p->t);
    return OrIfNoMemory(Only(Collected::Failed, "Writing failed."), [&] { return m_p->p ? m_p->p->WeighIt(tBundle, nHostingNow) : Only(Collected::Unknown); });
}
Collected Playing::WeighIt(const Bundle& tBundle, uint64_t nHostingNow) {
    Note tNote;
    if (!Find(&tNote)) {
        return Only(Collected::Unknown);
    }
    bWaiting = bDied = false;
    Check::SaveFacts tFacts{};
    if (!IsRight(tNote, tBundle, &tFacts)) {
        return Say(Collected::Failed, tNote.sHost + "'s phone sent a save that is not right.");
    }
    if (tBundle.nNumber <= tNote.tWritten.nNumber) {
        Bytes aDead;
        int nError = 0;
        bDied = IsDead(tFacts.nStatus) || (ReadDead(tNote, &aDead, &nError) && !aDead.empty());
        return Say(Collected::Delivered);
    }
    return Take(tNote, tBundle, tFacts, false, nHostingNow);
}

// Hardcore: death is final. It settles which character stays, at once and with no question; only the stash, which belongs to all, is weighed.
Collected Playing::Take(const Note& tNote, const Bundle& tBundle, const Check::SaveFacts& tFacts, bool bChosen, uint64_t nHostingNow) {
    const auto Failed = [&](int nError) { return Say(Collected::Failed, IsSpace(nError) ? kFull : nError == ENOTSUP ? kUpdate : Unreadable(nError, "a kept save can't be taken")); };
    Found tCharacter, tStash;
    int nError = 0;
    if (!Look(&tCharacter, &tStash, &nError)) {
        return Failed(nError);
    }
    const NoteFile::Weight eBoth = NoteFile::Weigh(tNote, tBundle.eStash, tCharacter, tStash);
    if (eBoth == NoteFile::Weight::CantTell) {
        return Say(Collected::Failed, "Your character or your shared stash can't be read.");
    }
    Bytes aDead;
    if (!ReadDead(tNote, &aDead, &nError)) {
        return Failed(nError);
    }
    const bool bComesDead = IsDead(tFacts.nStatus), bStaysDead = !aDead.empty() && !bComesDead, bWhole = tBundle.eStash == StashKind::Whole;
    bDied = bComesDead || bStaysDead;
    if (bStaysDead && !bWhole) {
        return Say(Collected::Dropped);
    }
    const NoteFile::Weight eWeight = !bDied ? eBoth : NoteFile::Weigh(tNote, tBundle.eStash, tNote.tWritten.tPrints.tCharacter, tStash);
    const bool bAsks = !bChosen && (eWeight == NoteFile::Weight::AskStash || eWeight == NoteFile::Weight::AskCharacter);
    const bool bIsThere = *tCharacter == PrintOf(tBundle.aCharacter.data(), tBundle.aCharacter.size());
    if (bChosen || (bComesDead && !bIsThere && eBoth == NoteFile::Weight::AskCharacter)) {
        nError = CopyPair(*tMine.pLock, tMine.eKind, tMine.sName, bWhole, &tMine.sCopy);
        if (nError && !(nError == ENOENT && *tCharacter == Print{})) {
            return Failed(nError);
        }
    }
    if (!bAsks) {
        if (!bStaysDead) {
            return Put(tBundle, tFacts, tCharacter, tStash);
        }
        Bundle t = tBundle;
        t.aCharacter = std::move(aDead);
        return Put(t, tFacts, tCharacter, tStash);
    }
    if (bComesDead && !bIsThere) {  // the note isn't told: this save counts as written once its stash is settled
        const StashFile::Written t = StashFile::WritePair(*tMine.pLock, tMine.eKind, tMine.sName, tBundle.aCharacter, nullptr, tMine.tStash);
        tMine.tStash = t.tBase;
        if (!t.bSafe) {
            SayFailed(t.nError, "guest");
            return Say(Collected::Failed, WhyNot(t) == SaveState::NoSpace ? kFull : "Writing failed.");
        }
    }
    tWaiting = tBundle;
    bWaiting = true;
    Collected t = Say(eWeight == NoteFile::Weight::AskStash ? Collected::AskStash : Collected::AskCharacter);
    t.bMayDrop = nHostingNow != 0 && nHostingNow != tBundle.nHosting;
    return t;
}

Collected GuestSaves::Decide(Choice eChoice) {
    const Guard tGuard(m_p->t);
    return OrIfNoMemory(Only(Collected::Failed, "Writing failed."), [&] { return m_p->p ? m_p->p->Decide(eChoice) : Only(Collected::Unknown); });
}
Collected Playing::Decide(Choice eChoice) {
    Note tNote;
    if (!bWaiting || !Find(&tNote)) {
        return Only(Collected::Unknown);
    }
    if (eChoice == Choice::Drop) {
        return Say(Collected::Dropped);
    }
    if (eChoice == Choice::NotNow) {
        return Say(Collected::NotNow);
    }
    Check::SaveFacts tFacts{};
    if (!IsRight(tNote, tWaiting, &tFacts)) {
        return Say(Collected::Failed, "Writing failed.");
    }
    return Take(tNote, tWaiting, tFacts, true, 0);
}

void GuestSaves::KeepLonger(uint64_t nNote) {
    (void)Tries([&] { (void)Notebook::The().Change(nNote, [](Note* pt) { pt->tAge.nKept = 0; }); });
}
void GuestSaves::AllConfirmed(uint32_t nUpTo) {
    const Guard tGuard(m_p->t);
    if (m_p->p) {
        (void)Tries([&] { m_p->p->AllConfirmed(nUpTo); });  // else the note stays for the next time
    }
}
void Playing::AllConfirmed(uint32_t nUpTo) {
    Note tNote;
    if (!Find(&tNote) || tNote.tWritten.nNumber > nUpTo ||
        std::any_of(tNote.aTries.begin(), tNote.aTries.end(), [&](const NoteFile::Pair& t) { return t.nNumber > nUpTo; })) {
        return;
    }
    Notebook::The().Remove(nNote);
    bOpen = false;
}
void GuestSaves::End() {
    const Guard tGuard(m_p->t);
    if (m_p->p) {
        m_p->tLast = m_p->p->tLoss;
        m_p->p.reset();
    }
}
Loss GuestSaves::LastLoss() {
    const Guard tGuard(m_p->t);
    return m_p->p ? m_p->p->tLoss : m_p->tLast;
}

// ---- the file page, and the next start ----

static KeptState ListOf(std::vector<Undelivered>* pa, const std::string* psGame) {
    KeptState eAll = KeptState::All;
    const std::string sFolder = Device::PrivateFolder();
    const Guard tFile(FrameMutex());
    if (g_pHosting && (!psGame || *psGame == g_pHosting->Game())) {
        g_pHosting->ListInto(pa);
    }
    int nError = psGame && !IsGame(*psGame) ? EINVAL : 0;
    for (const std::string& sGame : nError ? std::vector<std::string>() : psGame ? std::vector<std::string>{*psGame} : GamesIn(sFolder, &nError)) {
        if (g_pHosting && sGame == g_pHosting->Game()) {
            continue;  // and no waiting for its writes
        }
        const DiskGuard tDisk(OnDisk::OneAtATime());
        const FrameFile::Loaded tLoaded = FrameFile::Load(FrameFile::PathOf(sFolder, sGame), sGame);
        switch (tLoaded.eState) {
        case OnDisk::State::Whole:
        case OnDisk::State::Missing:
            break;
        case OnDisk::State::Damaged:
            eAll = eAll == KeptState::All ? KeptState::Damaged : eAll;
            break;
        case OnDisk::State::TooNew:
        case OnDisk::State::NotNow:
            eAll = KeptState::Unreadable;
            break;
        }
        for (const Kept& t : tLoaded.tFrame.aKept) {
            if (!t.bOwn && !OnDisk::IsOver(t.tAge)) {
                pa->push_back({t.tCollect.aId, t.tOwner.sName, t.sHost, t.nSaved, sGame});
            }
        }
    }
    return nError ? KeptState::Unreadable : eAll;
}
KeptState ListUndelivered(std::vector<Undelivered>* pa, const std::string* psGame) {
    pa->clear();
    return OrIfNoMemory(KeptState::Unreadable, [&] { return ListOf(pa, psGame); });
}

static bool DeleteOne(const Id& aId, const std::string& sGame) {
    const std::string sFolder = Device::PrivateFolder();
    std::shared_ptr<Hosting> pHosting;
    {
        const Guard tFile(FrameMutex());
        pHosting = g_pHosting && g_pHosting->Game() == sGame ? g_pHosting->weak_from_this().lock() : nullptr;
    }
    if (pHosting && pHosting->Delete(aId)) {  // this waits, so without FrameMutex: the list and the end of the game don't
        return true;
    }
    const Guard tFile(FrameMutex());
    if (!IsGame(sGame) || (g_pHosting && g_pHosting->Game() == sGame)) {
        return false;
    }
    const DiskGuard tDisk(OnDisk::OneAtATime());
    const std::string sPath = FrameFile::PathOf(sFolder, sGame);
    FrameFile::Loaded t = FrameFile::Load(sPath, sGame);
    const auto it = std::find_if(t.tFrame.aKept.begin(), t.tFrame.aKept.end(), [&](const Kept& e) { return !e.bOwn && e.tCollect.aId == aId; });
    if (t.eState != OnDisk::State::Whole || it == t.tFrame.aKept.end()) {
        return false;
    }
    t.tFrame.aKept.erase(it);
    bool bMayBeThere;
    return SaveFrame(sPath, sGame, t.tFrame, &bMayBeThere) == 0;
}
bool DeleteUndelivered(const std::array<uint8_t, 16>& aId, const std::string& sGame) {
    return OrIfNoMemory(false, [&] { return DeleteOne(aId, sGame); });
}

// The host's pair in the frame file. *psName: whose, once it is known.
static Recovered Finish(const StashFile::Lock& tLock, bool bHardcore, int* pnError, std::string* psName) {
    const auto NotNow = [&](int nError) {
        *pnError = nError ? nError : EIO;
        return Recovered::NoSpace;
    };
    const std::string sFolder = Device::PrivateFolder(), sGame = GameOf(tLock.Dir());
    const Guard tHosting(FrameMutex());
    if (sFolder.empty() || (g_pHosting && g_pHosting->Game() == sGame)) {
        return Recovered::Nothing;  // a hosting finishes its own
    }
    const DiskGuard tFile(OnDisk::OneAtATime());
    const std::string sPath = FrameFile::PathOf(sFolder, sGame);
    FrameFile::Loaded t = FrameFile::Load(sPath, sGame);
    if (t.eState == OnDisk::State::Whole && !(t.tFrame.aKept.empty() && t.tFrame.aDone.empty()) && FrameDaily().IsDue(sPath)) {
        std::vector<Kept>& a = t.tFrame.aKept;
        for (Kept& e : a) {
            OnDisk::Grow(&e.tAge, UnixTime());
        }
        a.erase(std::remove_if(a.begin(), a.end(), [](const Kept& e) { return !e.bOwn && OnDisk::IsOver(e.tAge); }), a.end());
        GrowDone(&t.tFrame.aDone);
        bool bMayBeThere = false;
        const int nError = SaveFrame(sPath, sGame, t.tFrame, &bMayBeThere);
        if (nError && bMayBeThere) {
            return NotNow(nError);  // else lost, and they are only kept longer
        }
    }
    switch (t.eState) {
    case OnDisk::State::Missing:
        return Recovered::Nothing;
    case OnDisk::State::Damaged:
        *pnError = FrameFile::PutAside(sPath, UnixTime());
        return *pnError ? NotNow(*pnError) : Recovered::SetAside;
    case OnDisk::State::TooNew:
        return t.abOwn[bHardcore] ? Recovered::TooNew : Recovered::Nothing;
    case OnDisk::State::NotNow:
        return NotNow(t.nError);
    case OnDisk::State::Whole:
        break;
    }
    const auto it = std::find_if(t.tFrame.aKept.begin(), t.tFrame.aKept.end(), [&](const Kept& e) { return e.bOwn && e.bHardcore == bHardcore; });
    if (it == t.tFrame.aKept.end()) {
        return Recovered::Nothing;
    }
    if (!tLock.IsHeld()) {
        return NotNow(tLock.Error());
    }
    const std::string& sName = *psName = it->tOwner.sName;
    if ((*pnError = OnDisk::SyncPair(tLock.Dir(), sName, bHardcore)) != 0) {
        return NotNow(*pnError);
    }
    const StashFile::Pair tNow = StashFile::Fingerprints(tLock, KindOf(bHardcore), sName);
    switch (FrameFile::DecideOwn(*it, FoundOf(tNow.tCharacter), FoundOf(tNow.tStash))) {
    case OwnDo::Write: {
        const Bundle& tOwn = *it->pBundle;
        const Bytes* pStash = tOwn.eStash == StashKind::Whole ? &tOwn.aStash : nullptr;
        const StashFile::Written tWritten = StashFile::WritePair(tLock, KindOf(bHardcore), sName, tOwn.aCharacter, pStash, tNow.tStash);
        if (!tWritten.bSafe) {
            return NotNow(tWritten.nError);
        }
        *pnError = FrameFile::MarkDone(sPath, bHardcore);
        if (*pnError || !tWritten.bFinished) {  // not finished: safe in the stash's pending file, but the files are still the older ones
            return NotNow(*pnError ? *pnError : tWritten.nError);
        }
        return Recovered::Finished;
    }
    case OwnDo::Drop:
        *pnError = FrameFile::MarkDone(sPath, bHardcore);
        return *pnError ? NotNow(*pnError) : Recovered::Nothing;
    case OwnDo::Aside:
        *pnError = FrameFile::PutOwnAside(sPath, sGame, *it, UnixTime());
        return *pnError ? NotNow(*pnError) : Recovered::SetAside;
    case OwnDo::CantTell:
        break;
    }
    return NotNow(EIO);
}
static Recovered FinishOrLater(const StashFile::Lock& tLock, bool bHardcore, int* pnError, std::string* psName) {
    try {
        return Finish(tLock, bHardcore, pnError, psName);
    } catch (const std::bad_alloc&) {
        *pnError = ENOMEM;
        return Recovered::NoSpace;
    }
}
Recovered FinishFrameFile(const std::string& sSaveFolder, bool bHardcore) {
    int nError = 0;
    std::string sName;
    const StashFile::Lock tLock(sSaveFolder, GameOf(sSaveFolder));
    return FinishOrLater(tLock, bHardcore, &nError, &sName);
}

bool IsCopyName(const std::string& sFolder, PairCopy* pt) {
    const size_t nMark = sFolder.rfind(kCopyMark);
    if (nMark == std::string::npos || !PhoneSetup::IsCharacterName(sFolder.substr(0, nMark))) {
        return false;
    }
    const std::string sTime = sFolder.substr(nMark + sizeof(kCopyMark) - 1);
    struct tm t = {};
    const char* const pEnd = strptime(sTime.c_str(), "%Y-%m-%d %H%M%S", &t);
    if (!pEnd || (*pEnd && *pEnd != ' ')) {
        return false;
    }
    t.tm_isdst = -1;
    pt->sFolder = sFolder;
    pt->sName = sFolder.substr(0, nMark);
    pt->nWhen = mktime(&t);
    return true;
}
PairCopy ReadCopy(const std::string& sBackupDir, const std::string& sFolder) {
    PairCopy t;
    if (!IsCopyName(sFolder, &t)) {
        return t;
    }
    const std::string sPath = sBackupDir + "/" + sFolder + "/";
    Bytes aKeep, aStash[2];
    OnDisk::State aeState[4];
    int nError;
    aeState[0] = OnDisk::ReadAll(sPath + t.sName + ".d2s", kMostCharacter, &t.aCharacter, &nError);
    aeState[1] = OnDisk::ReadAll(sPath + kKeepFile, 4096, &aKeep, &nError);
    for (int i = 0; i < 2; i++) {
        aeState[2 + i] = OnDisk::ReadAll(sPath + PhoneSetup::kStashFiles[i], kMostStash, &aStash[i], &nError);
    }
    if (std::count(std::begin(aeState), std::end(aeState), OnDisk::State::NotNow)) {
        t.eState = OnDisk::State::NotNow;
        return t;
    }
    if (aeState[0] == OnDisk::State::Missing && aeState[1] == OnDisk::State::Missing) {
        return t;
    }
    t.eState = OnDisk::State::Damaged;
    const bool abStash[2] = {aeState[2] != OnDisk::State::Missing, aeState[3] != OnDisk::State::Missing};
    if (std::count(std::begin(aeState), std::end(aeState), OnDisk::State::Damaged) || (abStash[0] && abStash[1])) {
        return t;
    }
    if (aeState[0] == OnDisk::State::Whole) {
        if (t.aCharacter.size() < 0x28) {
            return t;
        }
        t.bHardcore = (ByteReader(t.aCharacter.data() + 0x24, 4).U32() & kStatusHardcore) != 0;
        if (abStash[!t.bHardcore]) {
            return t;
        }
    } else if ((!abStash[0] && !abStash[1]) || std::string(aKeep.begin(), aKeep.end()) != kStashAlone) {
        return t;  // the character is missing, and it was there
    } else {
        t.bHardcore = abStash[1];
    }
    t.aStash = std::move(aStash[t.bHardcore]);
    t.bCharacter = !t.aCharacter.empty();
    t.bStash = !t.aStash.empty();
    t.eState = abStash[t.bHardcore] && t.aStash.empty() ? OnDisk::State::Damaged : OnDisk::State::Whole;
    return t;
}
std::vector<PairCopy> ListCopies(const std::string& sBackupDir, size_t nMost, bool* pbAll, bool* pbMore) {
    int nError;
    std::vector<PairCopy> aNamed, a;
    for (const std::string& s : ListFolder(sBackupDir, &nError)) {
        PairCopy t;
        if (IsCopyName(s, &t)) {
            aNamed.push_back(std::move(t));
        }
    }
    *pbAll = !nError;
    *pbMore = false;
    std::stable_sort(aNamed.begin(), aNamed.end(), [](const PairCopy& x, const PairCopy& y) { return x.nWhen > y.nWhen; });
    for (const PairCopy& tNamed : aNamed) {
        PairCopy t = ReadCopy(sBackupDir, tNamed.sFolder);
        *pbAll = *pbAll && t.eState != OnDisk::State::NotNow;
        if (t.eState != OnDisk::State::Whole && t.eState != OnDisk::State::Damaged) {
            continue;
        }
        if (a.size() == nMost) {
            *pbMore = true;
            break;
        }
        t.aCharacter = t.aStash = Bytes();
        a.push_back(std::move(t));
    }
    return a;
}

void HookRecover() {
    StashFile::SetRecoverHook([](const StashFile::Lock& tLock, Kind eKind, const StashFile::Recovered& tAnswer) {
        StashFile::HookAnswer t;
        if (!tAnswer.MayLoad()) {
            return t;  // the stash's own pending file has the newer pair, and it goes first
        }
        switch (FinishOrLater(tLock, eKind == Kind::Hardcore, &t.nError, &t.sName)) {
        case Recovered::Nothing:
            break;
        case Recovered::Finished:
            t.eAnswer = StashFile::Recovery::Finished;
            break;
        case Recovered::SetAside:
            t.eAnswer = StashFile::Recovery::SetAside;
            break;
        case Recovered::NoSpace:
            t.eAnswer = StashFile::Recovery::NoSpace;
            break;
        case Recovered::TooNew:
            t.eAnswer = StashFile::Recovery::TooNew;
            break;
        }
        return t;
    });
}
static bool ListAsides(const std::string& sSaveDir, const std::vector<std::string>& asKnown, std::vector<PhoneSetup::OtherAside>* pa) {
    const std::string sFolder = Device::PrivateFolder();
    std::vector<std::string> as;
    if (sFolder.empty() || !FrameFile::AsideFiles(sFolder, GameOf(sSaveDir), &as)) {
        return false;
    }
    for (const std::string& s : as) {
        const bool bKnown = std::find(asKnown.begin(), asKnown.end(), s) != asKnown.end();
        pa->push_back({s, bKnown ? "" : FrameFile::WhoseAside(sFolder, s)});
    }
    return true;
}

// Else a program that forgets the call would load the older pair without a word. StashFile's own pointer is there before this runs.
static const bool g_bHooked = (HookRecover(), PhoneSetup::SetOtherAsides(ListAsides), true);

}  // namespace Win32Posix::Wifi

#endif
