// The copy from a folder on the phone (PhoneSetupFolder.h), on made-up archives in a folder of its own.
// Arguments: the names of the tests to run; none runs all.
#include "Source/StormMac/Win32Posix/PhoneSetupFolder.h"
#include "Source/StormMac/Win32Posix/PhoneSetupInternal.h"
#include "Source/StormMac/Win32Posix/PhoneSetupWords.h"

#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <unistd.h>
#if defined(__linux__)
#include <sys/syscall.h>
#endif

#include <atomic>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iterator>
#include <thread>

using namespace PhoneSetup;
namespace fs = std::filesystem;

#if defined(__linux__)
// Stands in for the system's own in this program: sync number g_nHoldAt of a file of g_nHoldSize takes long.
static std::atomic<int64_t> g_nHoldSize{-1};
static std::atomic<int> g_nHoldAt;
static std::atomic<bool> g_bHeld;
extern "C" int fdatasync(int nFd) {
    struct stat tStat;
    if (fstat(nFd, &tStat) == 0 && tStat.st_size == g_nHoldSize && --g_nHoldAt == 0) {
        g_bHeld = true;
        while (g_bHeld) {
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
    }
    return static_cast<int>(syscall(SYS_fdatasync, nFd));
}
// And this one: g_pfnOnReadUp is called once, when a file open for reading is looked at after its last byte was read.
static std::function<void()> g_pfnOnReadUp;
extern "C" int fstat(int nFd, struct stat* ptStat) noexcept {
    const int nResult = static_cast<int>(syscall(SYS_fstat, nFd, ptStat));
    if (nResult == 0 && g_pfnOnReadUp && S_ISREG(ptStat->st_mode) && ptStat->st_size > 0 &&
        (fcntl(nFd, F_GETFL) & O_ACCMODE) == O_RDONLY && lseek(nFd, 0, SEEK_CUR) == ptStat->st_size) {
        const std::function<void()> pfnNow = std::move(g_pfnOnReadUp);
        g_pfnOnReadUp = nullptr;
        pfnNow();
    }
    return nResult;
}
#endif

namespace {

int g_nChecks;
int g_nFailures;

bool Check(bool bOk, int nLine, const std::string& sWhat) {
    g_nChecks++;
    if (!bOk) {
        printf("FAIL %s:%d: %s\n", __FILE__, nLine, sWhat.c_str());
        g_nFailures++;
    }
    return bOk;
}
#define CHECK(bCondition) Check((bCondition), __LINE__, #bCondition)

std::string Text(const std::string& s) { return "\"" + s + "\""; }
std::string Text(int64_t n) { return std::to_string(n); }
std::string Text(FolderState e) { return "state " + std::to_string(static_cast<int>(e)); }
template <class A, class B>
void CheckIs(const A& tGot, const B& tWant, int nLine, const char* szWhat) {
    Check(tGot == static_cast<A>(tWant), nLine,
          std::string(szWhat) + " is " + Text(tGot) + ", not " + Text(static_cast<A>(tWant)));
}
#define CHECK_IS(tGot, tWant) CheckIs(tGot, tWant, __LINE__, #tGot)

bool Soon(const std::function<bool()>& pfnTrue) {
    for (int i = 0; i < 5000; i++) {
        if (pfnTrue()) {
            return true;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    return false;
}

// ---- files ----

void WriteFile(const std::string& sPath, const std::string& sData) {
    std::ofstream(sPath, std::ios::binary) << sData;
}
std::string ReadFile(const std::string& sPath) {
    std::ifstream t(sPath, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(t), {});
}

void Put32(std::string* ps, size_t nAt, uint32_t n) {
    for (size_t i = 0; i < 4; i++) {
        (*ps)[nAt + i] = static_cast<char>(n >> (8 * i));
    }
}

// The header, bytes of nothing in particular, 16 unused hash entries and 16 blocks.
std::string MakeArchive(size_t nSize, uint32_t nSeed) {
    std::string s(nSize, '\0');
    for (char& c : s) {
        nSeed = nSeed * 1103515245u + 12345u;
        c = static_cast<char>(nSeed >> 16);
    }
    const uint32_t nHashAt = static_cast<uint32_t>(nSize - 512);
    memcpy(&s[0], "MPQ\x1a", 4);
    const uint32_t aHead[] = {32, static_cast<uint32_t>(nSize), 3u << 16, nHashAt, nHashAt + 256, 16, 16};
    for (size_t i = 0; i < 7; i++) {
        Put32(&s, 4 + i * 4, aHead[i]);
    }
    uint32_t aCrypt[0x500], nState = 0x00100001;
    for (uint32_t i = 0; i < 0x500; i++) {
        nState = (nState * 125 + 3) % 0x2AAAAB;
        const uint32_t nHigh = (nState & 0xFFFF) << 16;
        nState = (nState * 125 + 3) % 0x2AAAAB;
        aCrypt[i % 5 * 0x100 + i / 5] = nHigh | (nState & 0xFFFF);
    }
    uint32_t nKey = 0xC3AF3770u, nMix = 0xEEEEEEEEu;
    for (uint32_t i = 0; i < 64; i++) {
        nMix += aCrypt[0x400 + (nKey & 0xFF)];
        Put32(&s, nHashAt + i * 4, 0xFFFFFFFFu ^ (nKey + nMix));
        nKey = ((~nKey << 21) + 0x11111111u) | (nKey >> 11);
        nMix = 0xFFFFFFFFu + nMix + (nMix << 5) + 3;
    }
    return s;
}

std::string Info(size_t nSize, int64_t nModified, size_t nSynced) {
    return std::to_string(nSize) + " " + std::to_string(nModified) + " " + std::to_string(nSynced) + "\n";
}

int Index(const char* szName) { return FindFile(szName); }

// ---- a phone and a folder ----

struct Phone {
    std::string sDir;
    Config tConfig;
    std::vector<FolderEntry> aEntries;
    FolderCopy tCopy;
    std::atomic<int64_t> nNow{1000000};
    std::atomic<int64_t> nFree{100000000000};
    std::function<void()> pfnOnFree;  // called before each piece is written
    int nRun = 0;

    Phone() {
        std::string sMake = (fs::temp_directory_path() / "phonefolder.XXXXXX").string();
        CHECK(mkdtemp(&sMake[0]) != nullptr);
        sDir = sMake;
        for (const char* sz : {"/data", "/save", "/backup", "/card"}) {
            fs::create_directory(sDir + sz);
        }
        tConfig.sDataDir = sDir + "/data";
        tConfig.sSaveDir = sDir + "/save";
        tConfig.sBackupDir = sDir + "/backup";
        tConfig.sAddress = std::to_string(127) + ".0.0." + std::to_string(1);
        tConfig.nPort = 0;
        tConfig.pfnNowMs = [this] { return nNow.load(); };
        tConfig.pfnFreeBytes = [this](const std::string&) {
            if (pfnOnFree) {
                pfnOnFree();
            }
            return nFree.load();
        };
    }
    ~Phone() { fs::remove_all(sDir); }

    std::string Data(const std::string& sName) const { return tConfig.sDataDir + "/" + sName; }
    std::string Card(const std::string& sName) const { return sDir + "/card/" + sName; }

    void Put(const std::string& sName, const std::string& sData, int64_t nModified = 7) {
        WriteFile(Card(sName), sData);
        for (FolderEntry& t : aEntries) {
            if (t.sName == sName) {
                t.nSize = static_cast<int64_t>(sData.size());
                t.nModifiedMs = nModified;
                return;
            }
        }
        aEntries.push_back({"", 0, sName, static_cast<int64_t>(sData.size()), nModified});
    }
    // All that the game needs but szBut, small.
    void PutRest(const char* szBut = "") {
        for (int i = 0; i < kFileCount; i++) {
            if (!kFiles[i].bOptional && strcmp(kFiles[i].szName, szBut) != 0) {
                Put(kFiles[i].szFile, MakeArchive(2000 + static_cast<size_t>(i), 1));
            }
        }
    }

    FolderState State() const { return tCopy.GetStatus().eState; }
    bool Look(bool bUnread = false) {
        nRun = tCopy.Start(tConfig);
        return tCopy.Look(nRun, aEntries, bUnread);
    }
    int Open(int nFile) {
        const std::vector<int> aFiles = tCopy.Files(nRun);
        if (aFiles.empty()) return -1;
        const FolderEntry& e = aEntries[static_cast<size_t>(aFiles[static_cast<size_t>(nFile)])];
        return open(Card(e.sName).c_str(), O_RDONLY);
    }
    void CopyOn() {
        for (int nFile; (nFile = tCopy.Next(nRun)) >= 0;) {
            if (!tCopy.Copy(nRun, nFile, Open(nFile))) {
                return;
            }
        }
    }
    bool Begin(bool bVideos = false) { return Look() && tCopy.Begin(nRun, bVideos); }
    FolderState CopyAll(bool bVideos = false) {
        if (Begin(bVideos)) {
            CopyOn();
        }
        return State();
    }
    bool IsSame(const std::string& sName) const { return ReadFile(Data(sName)) == ReadFile(Card(sName)); }
};

// ---- what is in the folder ----

struct Tree {
    std::vector<FolderEntry> aEntries;
    int Add(const std::string& sPath) {
        const size_t nSlash = sPath.rfind('/');
        const std::string sFolder = nSlash == std::string::npos ? "" : sPath.substr(0, nSlash);
        const int nDepth = sFolder.empty() ? 0 : 1 + static_cast<int>(std::count(sFolder.begin(), sFolder.end(), '/'));
        aEntries.push_back({sFolder, nDepth, sPath.substr(nSlash + 1), 100, 7});
        return static_cast<int>(aEntries.size()) - 1;
    }
    FolderFind Find() const { return LookInFolder(aEntries); }
};

void TestLookGame() {
    Tree t;
    CHECK_IS(t.Find().aFile[0], -1);
    t.Add("readme.txt");
    t.Add("Old/d2data.mpq");
    const int nData = t.Add("Games/Diablo II/D2DATA.MPQ");
    const int nExp = t.Add("Games/Diablo II/d2exp.mpq");
    const int nPatch = t.Add("Games/Diablo II/patch_D2.mpq");
    t.Add("Games/Diablo II/d2data.mpq");
    t.Add("Games/Diablo II/d2data.mpq.part");
    FolderFind r = t.Find();
    CHECK_IS(r.aFile[Index("d2data")], nData);
    CHECK_IS(r.aFile[Index("d2exp")], nExp);
    CHECK_IS(r.aFile[Index("patch_d2")], nPatch);
    CHECK_IS(r.aFile[Index("d2sfx")], -1);
    CHECK(!r.bInstaller && r.aSaves.empty());
    // As many files, but nearer.
    for (const char* sz : {"Copy/d2data.mpq", "Copy/d2exp.mpq", "Copy/Patch_D2.mpq"}) {
        t.Add(sz);
    }
    CHECK_IS(r.aFile[Index("d2data")], nData);
    r = t.Find();
    CHECK_IS(t.aEntries[static_cast<size_t>(r.aFile[Index("d2data")])].sDir, "Copy");
    // Files are never taken from two folders.
    t.Add("d2sfx.mpq");
    CHECK_IS(t.Find().aFile[Index("d2sfx")], -1);
}

std::string SaveNames(const FolderFind& t) {
    std::string s;
    for (const FolderSave& tSave : t.aSaves) {
        s += tSave.sName + ":";
        for (const auto& tFile : tSave.aFiles) {
            s += tFile.first + "=" + std::to_string(tFile.second) + " ";
        }
    }
    return s;
}

void TestLookSaves() {
    Tree t;
    for (const char* sz : {"Other/Ann.d2s", "Other/Eve.d2s", "Other/Kim.d2s", "Save backup/A.d2s", "Save backup/B.d2s",
                           "Save backup/C.d2s", "Save backup/D.d2s", "SAVE BACKUP/x/E.d2s"}) {
        t.Add(sz);
    }
    CHECK_IS(SaveNames(t.Find()), "Ann:d2s=0 Eve:d2s=1 Kim:d2s=2 ");
    // The game's own folder comes first, though it has fewer.
    t.Add("Game/d2data.mpq");
    t.Add("Game/sAVE/BOB.KEY");
    t.Add("Game/sAVE/Bob.D2S");
    t.Add("Game/sAVE/bob.ma3");
    t.Add("Game/sAVE/bob.key");
    t.Add("Game/sAVE/Lost.key");
    t.Add("Game/sAVE/bob.txt");
    t.Add("Game/sAVE/.d2s");
    CHECK_IS(SaveNames(t.Find()), "Bob:key=9 d2s=10 ma3=11 ");
    Tree u;
    u.Add("/d2data.mpq");
    u.Add("/Save/Zed.d2s");
    CHECK_IS(SaveNames(u.Find()), "Zed:d2s=1 ");
    Tree v;
    v.Add("a/b/One.d2s");
    v.Add("c/Two.d2s");
    CHECK_IS(SaveNames(v.Find()), "Two:d2s=1 ");
}

void TestLookInstaller() {
    for (const char* sz : {"Installer Tome 2.mpq", "INSTALL.MPQ", "D2-1.14b-Installer-enUS.exe",
                           "x/Downloader_Diablo2_enUS.exe", "D2LOD.iso", "Diablo II.ISO", "Diablo-II-Setup.exe"}) {
        Tree t;
        t.Add(sz);
        Check(t.Find().bInstaller, __LINE__, sz);
        t.Add("cd/d2music.mpq");
        t.Add("cd/d2sfx.mpq");
        Check(t.Find().bInstaller, __LINE__, sz);
        t.Add("cd/d2exp.mpq");
        Check(!t.Find().bInstaller, __LINE__, sz);
    }
    Tree t;
    for (const char* sz : {"Setup.exe", "Diablo II.exe", "d2music.mpq", "notes about Installer Tome.txt", "iso"}) {
        t.Add(sz);
    }
    CHECK(!t.Find().bInstaller);
}

void TestStates() {
    Phone t;
    CHECK(t.State() == FolderState::Idle);
    CHECK_IS(t.tCopy.GetStatus().nRun, 0);
    CHECK(t.Look());
    CHECK_IS(t.State(), FolderState::NoGame);
    CHECK_IS(t.tCopy.GetStatus().sTitle, "No Diablo II files found");
    CHECK(!t.tCopy.Begin(t.nRun, true));
    CHECK_IS(t.State(), FolderState::NoGame);
    CHECK(t.Look(true));
    CHECK_IS(t.State(), FolderState::Unreadable);

    t.PutRest("d2exp");
    CHECK(t.Look(true));
    CHECK_IS(t.State(), FolderState::Unreadable);
    CHECK(t.Look());
    FolderStatus s = t.tCopy.GetStatus();
    CHECK_IS(s.eState, FolderState::Missing);
    CHECK(s.bCanCopy && !s.bHaveAll);
    CHECK_IS(s.sTitle, "One file is missing");
    CHECK_IS(s.sNote, "");
    CHECK_IS(s.nCopyCount, 8);
    CHECK_IS(s.nCopyBytes, s.nFolderBytes);
    CHECK(t.tCopy.Begin(t.nRun, false));
    t.CopyOn();
    s = t.tCopy.GetStatus();
    CHECK_IS(s.eState, FolderState::Missing);
    CHECK(!s.bCanCopy && s.nDone == 8 && s.nCount == 8 && s.nCopyCount == 0);
    CHECK_IS(s.sNote, "The other files are saved. You only need to copy this one.");
    // What is whole on the phone does not have to be in the folder.
    Phone u;
    u.PutRest("d2exp");
    WriteFile(u.Data("D2EXP.mpq"), MakeArchive(3000, 1));
    CHECK(u.Look(true));
    CHECK_IS(u.State(), FolderState::Found);
    CHECK_IS(u.CopyAll(), FolderState::Ready);

    Phone v;
    v.Put("Install.mpq", "x");
    v.Put("d2music.mpq", MakeArchive(2000, 1));
    CHECK(v.Look());
    CHECK_IS(v.State(), FolderState::Installer);
    CHECK(!v.tCopy.Begin(v.nRun, false));
    CHECK_IS(v.State(), FolderState::Installer);
    v.nRun = v.tCopy.Start(v.tConfig);
    v.tCopy.Unreadable(v.nRun);
    CHECK_IS(v.State(), FolderState::Unreadable);
}

void TestSizes() {
    Phone t;
    t.PutRest();
    t.Put("d2video.mpq", MakeArchive(5000, 1));
    t.Put("d2xvideo.mpq", MakeArchive(6000, 1));
    const int64_t nData = t.aEntries[0].nSize;
    t.aEntries[0].nSize = 0;
    t.aEntries[9].nSize = -1;
    CHECK(t.Look());
    CHECK_IS(t.State(), FolderState::Looking);
    CHECK_IS(static_cast<int>(t.tCopy.Files(t.nRun).size()), kFileCount);
    CHECK(!t.tCopy.SetSize(t.nRun, 0, 0));
    CHECK(t.tCopy.SetSize(t.nRun, 0, nData));
    CHECK_IS(t.State(), FolderState::Looking);
    // A video without a size does not keep the game's files back.
    CHECK(t.tCopy.SetSize(t.nRun, Index("d2video"), -1));
    CHECK_IS(t.State(), FolderState::Found);
    CHECK_IS(t.tCopy.Files(t.nRun)[9], -1);
    CHECK_IS(t.tCopy.GetStatus().nVideoBytes, 6000);
    CHECK_IS(t.tCopy.GetStatus().sNote, "Cutscenes do not play in the app yet.");
    CHECK(t.tCopy.Begin(t.nRun, true));
    t.CopyOn();
    CHECK_IS(t.State(), FolderState::Ready);
    CHECK(t.IsSame("d2data.mpq") && t.IsSame("d2xvideo.mpq") && !fs::exists(t.Data("d2video.mpq")));

    Phone u;
    u.PutRest();
    u.Put("d2video.mpq", MakeArchive(5000, 1));
    u.aEntries[9].nSize = 0;
    CHECK(u.Look() && u.tCopy.Begin(u.nRun, true));
    u.CopyOn();
    CHECK_IS(u.State(), FolderState::Ready);
    u.aEntries[2].nSize = 0;
    CHECK(u.Look() && !u.tCopy.Begin(u.nRun, false));
    CHECK_IS(u.State(), FolderState::Unreadable);
}

// ---- the copy ----

void TestCopy() {
    Phone t;
    t.PutRest();
    t.Put("d2music.mpq", MakeArchive(3500000, 3));
    t.Put("D2VIDEO.MPQ", MakeArchive(5000, 4));
    CHECK(t.Look());
    FolderStatus s = t.tCopy.GetStatus();
    CHECK_IS(s.eState, FolderState::Found);
    CHECK_IS(s.sText, "9 files, 4 MB. They are copied into D2Pocket. Your own files stay as they are.");
    CHECK_IS(s.nVideoBytes, 5000);
    CHECK_IS(s.nFolderBytes, s.nCopyBytes + 5000);
    CHECK(s.bCanCopy);
    CHECK(t.tCopy.Begin(t.nRun, false));
    CHECK_IS(t.State(), FolderState::Copying);
    CHECK_IS(t.tCopy.Next(t.nRun), 0);
    s = t.tCopy.GetStatus();
    CHECK_IS(s.sTitle, "Copying from your folder");
    CHECK_IS(s.sCurrent, "Game data");
    CHECK_IS(s.sProgress, "0 of 4 MB");
    CHECK_IS(s.sNote, "Keep this screen open until it is done.");
    t.nNow += 10000;
    CHECK_IS(t.tCopy.GetStatus().sNote, "Waiting for the folder…");
    const int nFd = t.Open(0);
    CHECK(t.tCopy.Copy(t.nRun, 0, nFd));
    CHECK(fcntl(nFd, F_GETFD) == -1 && errno == EBADF);
    t.CopyOn();
    s = t.tCopy.GetStatus();
    CHECK_IS(s.eState, FolderState::Ready);
    CHECK(s.bHaveAll && s.nDone == 9 && s.nBytes == s.nTotalBytes && s.nCopyCount == 0);
    CHECK_IS(s.sTitle, "Ready");
    CHECK(HasAllFiles(t.tConfig.sDataDir));
    CHECK(t.IsSame("d2music.mpq") && t.IsSame("d2data.mpq"));
    CHECK_IS(std::distance(fs::directory_iterator(t.tConfig.sDataDir), fs::directory_iterator()), 9);
    // All is here: nothing is copied again but what was asked for.
    CHECK(!t.Begin());
    CHECK_IS(t.State(), FolderState::Ready);
    CHECK_IS(t.CopyAll(true), FolderState::Ready);
    CHECK(ReadFile(t.Data("d2video.mpq")) == ReadFile(t.Card("D2VIDEO.MPQ")));
    // Another file of that name takes its place.
    t.Put("d2music.mpq", MakeArchive(3000, 5));
    CHECK_IS(t.CopyAll(), FolderState::Ready);
    CHECK(t.IsSame("d2music.mpq"));
}

const size_t kBig = 10000000;
const size_t kStep = 8u << 20;

// Copies d2data until nPieces of 1 MB are written, then calls pfnThen from inside the copy.
void CopySome(Phone& t, int nPieces, const std::function<void()>& pfnThen) {
    CHECK(t.Begin());
    int nLeft = nPieces;
    t.pfnOnFree = [&] {
        if (nLeft-- == 0) {
            pfnThen();
        }
    };
    CHECK_IS(t.tCopy.Next(t.nRun), 0);
    t.tCopy.Copy(t.nRun, 0, t.Open(0));
    t.pfnOnFree = nullptr;
}

void TestResume() {
    Phone t;
    t.PutRest();
    const std::string sFile = MakeArchive(kBig, 3);
    t.Put("d2data.mpq", sFile);
    CopySome(t, 9, [&] { t.tCopy.Cancel(t.nRun); });
    CHECK_IS(t.State(), FolderState::Stopped);
    CHECK_IS(ReadFile(t.Data("d2data.mpq.part.info")), Info(kBig, 7, kStep));
    CHECK_IS(fs::file_size(t.Data("d2data.mpq.part")), 9u << 20);
    // A cancelled run is over for every call.
    CHECK_IS(t.tCopy.Next(t.nRun), -1);
    CHECK(!t.tCopy.Begin(t.nRun, false) && !t.tCopy.Look(t.nRun, t.aEntries, false));
    CHECK(t.tCopy.Files(t.nRun).empty());
    t.tCopy.CantOpen(t.nRun, 0);
    CHECK_IS(t.State(), FolderState::Stopped);

    CHECK(t.Look());
    CHECK_IS(t.tCopy.GetStatus().nCopyBytes, t.tCopy.GetStatus().nFolderBytes - static_cast<int64_t>(kStep));
    CHECK(t.tCopy.Begin(t.nRun, false));
    CHECK_IS(t.tCopy.GetStatus().nBytes, kStep);
    t.CopyOn();
    CHECK_IS(t.State(), FolderState::Ready);
    CHECK(ReadFile(t.Data("d2data.mpq")) == sFile);
}

void TestPartWithHole() {
    for (const size_t nLength : {size_t(250000), size_t(300000)}) {
        Phone t;
        t.PutRest();
        const std::string sFile = MakeArchive(300000, 5);
        t.Put("d2data.mpq", sFile);
        std::string sHole = sFile.substr(0, nLength);
        std::fill(sHole.begin() + 100000, sHole.end() - 70000, '\0');
        WriteFile(t.Data("d2data.mpq.part"), sHole);
        WriteFile(t.Data("d2data.mpq.part.info"), Info(300000, 7, 100000));
        CHECK(t.Begin());
        CHECK_IS(t.tCopy.GetStatus().nBytes, 100000);
        CHECK(!fs::exists(t.Data("d2data.mpq")));
        t.CopyOn();
        CHECK_IS(t.State(), FolderState::Ready);
        CHECK(ReadFile(t.Data("d2data.mpq")) == sFile);
    }
}

void PutPart(const Phone& t, const std::string& sFile, size_t nHave, int64_t nModified = 7) {
    PartWriter tPart;
    CHECK(tPart.Open(t.tConfig.sDataDir, 0, static_cast<int64_t>(sFile.size()), nModified, 0) == PartResult::Ok);
    CHECK(tPart.Write(sFile.data(), nHave) == PartResult::Ok);
    CHECK(tPart.Sync() == PartResult::Ok);
}

void TestOtherSource() {
    Phone t;
    t.PutRest();
    const std::string sFile = MakeArchive(300000, 5);
    t.Put("d2data.mpq", sFile);
    // The same size and time, but other bytes before the place to go on from.
    PutPart(t, MakeArchive(300000, 6), 200000);
    CHECK_IS(t.CopyAll(), FolderState::Ready);
    CHECK(ReadFile(t.Data("d2data.mpq")) == sFile);
    // Another time.
    fs::remove(t.Data("d2data.mpq"));
    PutPart(t, MakeArchive(300000, 6), 200000, 8);
    CHECK(t.Begin());
    CHECK_IS(t.tCopy.GetStatus().nCopyBytes, 300000);
    t.CopyOn();
    CHECK(ReadFile(t.Data("d2data.mpq")) == sFile);
}

struct Pipe {
    int aFd[2] = {-1, -1};
    Pipe() { CHECK(pipe(aFd) == 0); }
    ~Pipe() { CloseIn(); }
    void CloseIn() {
        if (aFd[1] >= 0) {
            close(aFd[1]);
            aFd[1] = -1;
        }
    }
    void Send(const std::string& s) {
        for (size_t nAt = 0; nAt < s.size();) {
            const ssize_t n = write(aFd[1], s.data() + nAt, s.size() - nAt);
            if (n <= 0) {
                return;
            }
            nAt += static_cast<size_t>(n);
        }
    }
};

void TestPipe() {
    Phone t;
    t.PutRest();
    const std::string sFile = MakeArchive(300000, 5);
    t.Put("d2data.mpq", sFile);
    PutPart(t, sFile, 200000);
    CHECK(t.Begin());
    CHECK_IS(t.tCopy.Next(t.nRun), 0);
    Pipe p;
    std::thread tSender([&] { p.Send(sFile); });
    CHECK(t.tCopy.Copy(t.nRun, 0, p.aFd[0]));
    tSender.join();
    CHECK(ReadFile(t.Data("d2data.mpq")) == sFile);
    t.CopyOn();
    CHECK_IS(t.State(), FolderState::Ready);
}

void TestSourceGone() {
    const std::string sFile = MakeArchive(300000, 5);
    Phone t;
    t.PutRest();
    t.Put("d2data.mpq", sFile);
    WriteFile(t.Card("d2data.mpq"), sFile.substr(0, 120000));
    CHECK_IS(t.CopyAll(), FolderState::Unreadable);
    CHECK_IS(t.tCopy.GetStatus().sNote, "What came in is saved.");
    CHECK_IS(t.tCopy.Next(t.nRun), -1);
    CHECK_IS(ReadFile(t.Data("d2data.mpq.part.info")), Info(300000, 7, 120000));
    // A source that gives nothing at all costs nothing of what is there.
    const int nFolder = open(t.sDir.c_str(), O_RDONLY);
    for (int nFd : {-1, nFolder, open("/dev/null", O_RDONLY)}) {
        CHECK(t.Begin());
        CHECK_IS(t.tCopy.Next(t.nRun), 0);
        CHECK(!t.tCopy.Copy(t.nRun, 0, nFd));
        CHECK_IS(t.State(), FolderState::Unreadable);
        CHECK_IS(fs::file_size(t.Data("d2data.mpq.part")), 120000u);
    }
    Pipe p;
    p.CloseIn();
    CHECK(t.Begin());
    CHECK(!t.tCopy.Copy(t.nRun, t.tCopy.Next(t.nRun), p.aFd[0]));
    CHECK_IS(fs::file_size(t.Data("d2data.mpq.part")), 120000u);
    CHECK(t.Begin());
    t.tCopy.CantOpen(t.nRun, t.tCopy.Next(t.nRun));
    CHECK_IS(t.State(), FolderState::Unreadable);
    CHECK_IS(t.tCopy.Next(t.nRun), -1);
    WriteFile(t.Card("d2data.mpq"), sFile);
    CHECK_IS(t.CopyAll(), FolderState::Ready);
    CHECK(ReadFile(t.Data("d2data.mpq")) == sFile);
}

void TestDamaged() {
    Phone t;
    t.PutRest();
    // Longer than it said: no more than that is taken, and the check refuses it.
    const std::string sLong = MakeArchive(300000, 5);
    t.Put("d2char.mpq", sLong);
    t.aEntries[1].nSize = 200000;
    t.Put("d2sfx.mpq", std::string(5000, 'x'));
    t.Put("d2music.mpq", "short");
    CHECK_IS(t.CopyAll(), FolderState::BadFile);
    FolderStatus s = t.tCopy.GetStatus();
    CHECK_IS(s.sTitle, "3 files are damaged");
    CHECK_IS(s.sText, "d2char.mpq, d2sfx.mpq and d2music.mpq are damaged or not whole Diablo II files. Copy them "
                      "again. If it happens again, repair or reinstall Diablo II on your PC.");
    CHECK_IS(s.sNote, "The other files are saved.");
    CHECK(!s.bHaveAll && s.nDone == 9);
    CHECK(t.IsSame("Patch_D2.mpq") && !fs::exists(t.Data("d2char.mpq")) && !fs::exists(t.Data("d2char.mpq.part")));
    // What it has after its size does no harm to a whole one.
    t.Put("d2char.mpq", sLong + "more");
    t.aEntries[1].nSize = 300000;
    t.Put("d2sfx.mpq", MakeArchive(5000, 1));
    t.Put("d2music.mpq", MakeArchive(5000, 1));
    CHECK_IS(t.CopyAll(), FolderState::Ready);
    CHECK(ReadFile(t.Data("d2char.mpq")) == sLong);
    // A damaged one does not take the place of a whole one.
    t.Put("d2sfx.mpq", std::string(6000, 'x'));
    CHECK_IS(t.CopyAll(), FolderState::BadFile);
    CHECK(ReadFile(t.Data("d2sfx.mpq")) == MakeArchive(5000, 1) && t.tCopy.GetStatus().bHaveAll);
}

void TestSpace() {
    Phone t;
    t.PutRest();
    const std::string sFile = MakeArchive(kBig, 5);
    t.Put("d2data.mpq", sFile);
    WriteFile(t.Data("d2video.mpq.part"), "x");
    WriteFile(t.Data("d2video.mpq.part.info"), Info(5000, 7, 1));
    CHECK(t.Look());
    const int64_t nComing = t.tCopy.GetStatus().nCopyBytes;
    t.nFree = nComing + kSpareSpace - 1;
    CHECK(!t.tCopy.Begin(t.nRun, false));
    FolderStatus s = t.tCopy.GetStatus();
    CHECK_IS(s.eState, FolderState::NoSpace);
    CHECK_IS(s.sTitle, "Not enough space");
    CHECK_IS(s.sText, "The files need 211 MB and this phone has 210 MB free. Delete something you don't need, then "
                      "copy them again.");
    CHECK(!fs::exists(t.Data("d2data.mpq.part")) && !fs::exists(t.Data("d2video.mpq.part")));
    CHECK_IS(t.tCopy.Next(t.nRun), -1);
    t.nFree = nComing + kSpareSpace;
    CopySome(t, 3, [&] { t.nFree = kLeastSpace; });
    CHECK_IS(t.State(), FolderState::NoSpace);
    CHECK_IS(ReadFile(t.Data("d2data.mpq.part.info")), Info(kBig, 7, 3u << 20));
    CHECK_IS(t.tCopy.GetStatus().sNote, "What came in already is saved.");
    t.nFree = 100000000000;
    CHECK_IS(t.CopyAll(), FolderState::Ready);
    CHECK(ReadFile(t.Data("d2data.mpq")) == sFile);
}

// ---- runs ----

// The data folder as text, to see whether anything in it changed.
std::string Snapshot(const std::string& sDir) {
    std::string s;
    std::vector<fs::path> aPaths;
    for (const auto& t : fs::directory_iterator(sDir)) {
        aPaths.push_back(t.path());
    }
    std::sort(aPaths.begin(), aPaths.end());
    for (const fs::path& t : aPaths) {
        s += t.filename().string() + "\n" + ReadFile(t.string()) + "\n";
    }
    return s;
}

void TestHungRead() {
    for (const bool bReplaced : {false, true}) {
        Phone t;
        t.PutRest();
        const std::string sFile = MakeArchive(300000, 5);
        t.Put("d2data.mpq", sFile);
        CHECK(t.Begin());
        const int nOld = t.nRun;
        CHECK_IS(t.tCopy.Next(nOld), 0);
        Pipe p;
        bool bWent = true;
        std::thread tWorker([&] { bWent = t.tCopy.Copy(nOld, 0, p.aFd[0]); });
        p.Send(sFile.substr(0, 1000));
        CHECK(Soon([&] { return t.tCopy.GetStatus().nBytes == 1000; }));
        const auto tStart = std::chrono::steady_clock::now();
        if (bReplaced) {
            CHECK_IS(t.CopyAll(), FolderState::Ready);
        } else {
            t.tCopy.Cancel(nOld);
            CHECK_IS(t.State(), FolderState::Stopped);
            t.tCopy.End();
            CHECK_IS(t.State(), FolderState::Idle);
        }
        CHECK(std::chrono::steady_clock::now() - tStart < std::chrono::seconds(5));
        const std::string sBefore = Snapshot(t.tConfig.sDataDir);
        const FolderState eBefore = t.State();
        p.Send(sFile.substr(1000));
        p.CloseIn();
        tWorker.join();
        CHECK(!bWent);
        CHECK(Snapshot(t.tConfig.sDataDir) == sBefore);
        CHECK_IS(t.State(), eBefore);
    }
}

void TestStale() {
    Phone t;
    t.PutRest();
    const int nOld = t.tCopy.Start(t.tConfig);
    const int nNew = t.tCopy.Start(t.tConfig);
    CHECK(nNew > nOld);
    CHECK(!t.tCopy.Look(nOld, t.aEntries, false));
    t.tCopy.Unreadable(nOld);
    t.tCopy.Cancel(nOld);
    CHECK_IS(t.State(), FolderState::Looking);
    CHECK_IS(t.tCopy.GetStatus().nRun, nNew);
    CHECK(t.tCopy.Files(nNew).empty());
    CHECK(t.tCopy.Look(nNew, t.aEntries, false));
    CHECK_IS(t.State(), FolderState::Found);
    CHECK(!t.tCopy.SetSize(nOld, 0, 5) && !t.tCopy.Begin(nOld, false) && t.tCopy.Next(nOld) == -1);
    CHECK(t.tCopy.Files(nOld).empty() && t.tCopy.Saves(nOld).empty());
    const int nFd = t.Open(0) >= 0 ? open(t.Card("d2data.mpq").c_str(), O_RDONLY) : -1;
    CHECK(!t.tCopy.Copy(nOld, 0, nFd));
    CHECK(fcntl(nFd, F_GETFD) == -1);
    ImportResult eResult = ImportResult::Saved;
    CHECK(!t.tCopy.Import(nOld, t.tConfig.sSaveDir, t.tConfig.sBackupDir, "Bob", {}, false, &eResult));
    CHECK(t.tCopy.Import(nNew, t.tConfig.sSaveDir, t.tConfig.sBackupDir, "Bob", {}, false, &eResult));
    CHECK(eResult == ImportResult::BadSave);
    CHECK_IS(t.State(), FolderState::Found);
    CHECK(fs::is_empty(t.tConfig.sDataDir));
    t.tCopy.End();
    CHECK(!t.tCopy.Look(nNew, t.aEntries, false));
    CHECK_IS(t.State(), FolderState::Idle);
}

// Another thread is at the disk: what the screen calls does not wait for it.
void TestNoBeginUnreadable() {
    Phone t;
    t.PutRest("d2exp");
    CHECK(t.Look(true));
    CHECK_IS(t.State(), FolderState::Unreadable);
    CHECK(!t.tCopy.Begin(t.nRun, false));
    CHECK_IS(t.State(), FolderState::Unreadable);
    CHECK(fs::is_empty(t.tConfig.sDataDir));
    // Nor after a copy that broke off: that takes a new run.
    CHECK(t.Begin());
    t.tCopy.CantOpen(t.nRun, t.tCopy.Next(t.nRun));
    CHECK(!t.tCopy.Begin(t.nRun, false));
    CHECK_IS(t.State(), FolderState::Unreadable);
    CHECK_IS(t.CopyAll(), FolderState::Missing);
}

void TestDiskBusy() {
    Phone t;
    t.PutRest();
    CHECK(t.Begin());
    std::unique_lock<std::mutex> tDisk(g_tDataFolder);
    const int nOld = t.nRun;
    std::atomic<bool> bDone{false}, bWent{true};
    std::thread tScreen([&] {
        t.tCopy.Cancel(nOld);
        CHECK_IS(t.State(), FolderState::Stopped);
        t.nRun = t.tCopy.Start(t.tConfig);
        CHECK_IS(t.State(), FolderState::Looking);
        bDone = true;
        t.tCopy.End();
        bWent = false;
    });
    CHECK(Soon([&] { return bDone.load(); }));
    // End does wait: until the last write is done.
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
    CHECK(bWent);
    tDisk.unlock();
    tScreen.join();
    CHECK(!bWent);
}

void TestCancelInFinish() {
#if defined(__linux__)
    Phone t;
    t.PutRest();
    const std::string sFile = MakeArchive(300000, 5);
    t.Put("d2data.mpq", sFile);
    CHECK(t.Begin());
    CHECK_IS(t.tCopy.Next(t.nRun), 0);
    // The second sync of the whole length is FinishPart's.
    g_nHoldAt = 2;
    g_nHoldSize = 300000;
    bool bWent = true;
    std::thread tWorker([&] { bWent = t.tCopy.Copy(t.nRun, 0, t.Open(0)); });
    CHECK(Soon([] { return g_bHeld.load(); }));
    CHECK_IS(ReadFile(t.Data("d2data.mpq.part.info")), Info(300000, 7, 300000));
    t.tCopy.Cancel(t.nRun);
    CHECK_IS(t.State(), FolderState::Stopped);
    g_nHoldSize = -1;
    g_bHeld = false;
    tWorker.join();
    CHECK(!bWent);
    CHECK_IS(t.State(), FolderState::Stopped);
    CHECK_IS(t.tCopy.GetStatus().nDone, 0);
    CHECK_IS(t.CopyAll(), FolderState::Ready);
    CHECK(ReadFile(t.Data("d2data.mpq")) == sFile);
#endif
}

// Runs that are cancelled or replaced at any moment, while their workers go on.
void TestManyRuns() {
    Phone t;
    t.PutRest();
    const std::string sFile = MakeArchive(3000000, 5);
    t.Put("d2data.mpq", sFile);
    std::vector<std::thread> aWorkers;
    for (int i = 0; i < 40; i++) {
        const int nRun = t.tCopy.Start(t.tConfig);
        aWorkers.emplace_back([&t, nRun] {
            if (!t.tCopy.Look(nRun, t.aEntries, false) || !t.tCopy.Begin(nRun, false)) {
                return;
            }
            for (int nFile; (nFile = t.tCopy.Next(nRun)) >= 0;) {
                const std::vector<int> aFiles = t.tCopy.Files(nRun);
                if (aFiles.empty() ||
                    !t.tCopy.Copy(nRun, nFile, open(t.Card(kFiles[nFile].szFile).c_str(), O_RDONLY))) {
                    return;
                }
            }
        });
        std::this_thread::sleep_for(std::chrono::microseconds(i * 211 % 5000));
        if (i % 3 == 0) {
            t.tCopy.Cancel(nRun);
            CHECK_IS(t.State(), FolderState::Stopped);
        } else if (i % 7 == 0) {
            t.tCopy.End();
            const std::string sBefore = Snapshot(t.tConfig.sDataDir);
            std::this_thread::sleep_for(std::chrono::milliseconds(3));
            CHECK(Snapshot(t.tConfig.sDataDir) == sBefore);
        }
        if (fs::exists(t.Data("d2data.mpq"))) {
            CHECK(ReadFile(t.Data("d2data.mpq")) == sFile);
            fs::remove(t.Data("d2data.mpq"));
        }
    }
    t.tCopy.End();
    for (std::thread& tWorker : aWorkers) {
        tWorker.join();
    }
    CHECK_IS(t.CopyAll(), FolderState::Ready);
    CHECK(ReadFile(t.Data("d2data.mpq")) == sFile);
}

// ---- the phone's own folder ----

void TestOwnFolder() {
    Phone t;
    t.PutRest();
    fs::remove_all(t.sDir + "/card");
    fs::create_directory_symlink(t.tConfig.sDataDir, t.sDir + "/card");
    t.PutRest();
    const std::string sBefore = Snapshot(t.tConfig.sDataDir);
    CHECK_IS(t.CopyAll(), FolderState::Ready);
    CHECK(Snapshot(t.tConfig.sDataDir) == sBefore);
    // A size that is wrong has the file opened, and it is still left alone.
    t.aEntries[0].nSize += 100;
    CHECK_IS(t.CopyAll(), FolderState::Ready);
    CHECK(Snapshot(t.tConfig.sDataDir) == sBefore);
    // So is a damaged one, and one whose other spelling is damaged.
    t.Put("d2sfx.mpq", std::string(5000, 'x'));
    CHECK_IS(t.CopyAll(), FolderState::BadFile);
    CHECK(ReadFile(t.Data("d2sfx.mpq")) == std::string(5000, 'x'));
    t.aEntries.clear();
    t.PutRest("d2sfx");
    t.Put("D2SFX.MPQ", MakeArchive(5000, 1));
    if (ReadFile(t.Data("d2sfx.mpq")) == std::string(5000, 'x')) {
        t.CopyAll();
        CHECK(ReadFile(t.Data("D2SFX.MPQ")) == MakeArchive(5000, 1));
    }
}

// ---- together with the PC's way ----

struct Pc {
    Phone& t;
    Server tServer;
    std::string sToken;

    explicit Pc(Phone& tPhone) : t(tPhone) {
        CHECK(tServer.Start(t.tConfig));
        const std::string sAnswer = Post("/api/pin", tServer.GetStatus().sPin);
        const size_t nAt = sAnswer.find("\"token\":\"");
        if (CHECK(nAt != std::string::npos)) {
            sToken = sAnswer.substr(nAt + 9, 32);
        }
    }
    std::string Post(const std::string& sTarget, const std::string& sBody) {
        const std::string sHost = tServer.GetStatus().sAddress;
        sockaddr_in tTo = {};
        tTo.sin_family = AF_INET;
        inet_pton(AF_INET, t.tConfig.sAddress.c_str(), &tTo.sin_addr);
        tTo.sin_port = htons(static_cast<uint16_t>(atoi(sHost.c_str() + sHost.find(':') + 1)));
        const int nFd = socket(AF_INET, SOCK_STREAM, 0);
        std::string sIn;
        if (CHECK(connect(nFd, reinterpret_cast<sockaddr*>(&tTo), sizeof(tTo)) == 0)) {
            const std::string sOut = "POST " + sTarget + " HTTP/1.1\r\nHost: " + sHost + "\r\nOrigin: http://" + sHost +
                                     "\r\nX-D2P-Token: " + sToken + "\r\nConnection: close\r\nContent-Length: " +
                                     std::to_string(sBody.size()) + "\r\n\r\n" + sBody;
            for (size_t nAt = 0; nAt < sOut.size();) {
                const ssize_t n = send(nFd, sOut.data() + nAt, sOut.size() - nAt, 0);
                if (n <= 0) {
                    break;
                }
                nAt += static_cast<size_t>(n);
            }
            char aPiece[4096];
            for (ssize_t n; (n = recv(nFd, aPiece, sizeof(aPiece), 0)) > 0;) {
                sIn.append(aPiece, static_cast<size_t>(n));
            }
        }
        close(nFd);
        return sIn;
    }
    std::string BeginData(size_t nSize) { return Post("/api/begin", "d2data " + std::to_string(nSize) + " 7\n"); }
    std::string Chunk(size_t nOffset, const std::string& sBody) {
        return Post("/api/chunk?f=d2data&o=" + std::to_string(nOffset), sBody);
    }
};

void TestFolderThenPc() {
    Phone t;
    t.PutRest();
    const std::string sFile = MakeArchive(kBig, 3);
    t.Put("d2data.mpq", sFile);
    CopySome(t, 9, [&] { t.tCopy.Cancel(t.nRun); });
    t.tCopy.End();
    CHECK_IS(fs::file_size(t.Data("d2data.mpq.part")), 9u << 20);
    Pc tPc(t);
    CHECK(tPc.BeginData(kBig).find("\"offset\":" + std::to_string(kStep) + ",") != std::string::npos);
    CHECK(tPc.Chunk(kStep, sFile.substr(kStep)).find("\"done\":true") != std::string::npos);
    CHECK(ReadFile(t.Data("d2data.mpq")) == sFile);
}

void TestPcThenFolder() {
    Phone t;
    t.PutRest();
    const std::string sFile = MakeArchive(300000, 3);
    t.Put("d2data.mpq", sFile);
    {
        Pc tPc(t);
        tPc.BeginData(300000);
        CHECK(tPc.Chunk(0, sFile.substr(0, 180000)).find("\"offset\":180000") != std::string::npos);
        tPc.tServer.Stop();
    }
    CHECK(t.Begin());
    CHECK_IS(t.tCopy.GetStatus().nBytes, 180000);
    t.CopyOn();
    CHECK_IS(t.State(), FolderState::Ready);
    CHECK(ReadFile(t.Data("d2data.mpq")) == sFile);
}

// The server starts at once but touches no part until the last write of a folder copy is done.
void TestServerWaits() {
    Phone t;
    WriteFile(t.Data("d2data.mpq.part"), std::string(2000, 'x'));
    WriteFile(t.Data("d2data.mpq.part.info"), Info(5000, 7, 1000));
    std::unique_lock<std::mutex> tDisk(g_tDataFolder);
    Server tServer;
    CHECK(tServer.Start(t.tConfig));
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
    CHECK_IS(fs::file_size(t.Data("d2data.mpq.part")), 2000u);
    tDisk.unlock();
    CHECK(Soon([&] { return fs::file_size(t.Data("d2data.mpq.part")) == 1000; }));
}


// ---- the patch ----

// Stands in for the original of 1.14d.
std::string OriginalPatch() { return MakeArchive(2008, 1); }
Sha256 Sum(const std::string& s) {
    Sha256Sum tSum;
    tSum.Add(s.data(), s.size());
    return tSum.End();
}
std::string OneByteOff() {
    std::string s = OriginalPatch();
    s[1000] = static_cast<char>(s[1000] ^ 1);
    return s;
}

const char* const kPatch = "Patch_D2.mpq";

// What the program ships with; main puts the stand-in in its place.
PatchId g_tShippedPatch;

void TestShippedPatch() {
    std::string s;
    for (const uint8_t n : g_tShippedPatch.aHash) {
        s += "0123456789abcdef"[n >> 4];
        s += "0123456789abcdef"[n & 15];
    }
    CHECK_IS(g_tShippedPatch.nSize, 5727413);
    CHECK_IS(s, "531bad76d520eea8cb0601bea5a40e1ec52f51fe7b94a6892dc483d18170c607");
}

void TestSha256() {
    const auto Hex = [](const Sha256& a) {
        std::string s;
        for (const uint8_t n : a) {
            s += "0123456789abcdef"[n >> 4];
            s += "0123456789abcdef"[n & 15];
        }
        return s;
    };
    CHECK_IS(Hex(Sum("")), "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");
    CHECK_IS(Hex(Sum("abc")), "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
    CHECK_IS(Hex(Sum("abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq")),
             "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1");
    const std::string sMillion(1000000, 'a');
    CHECK_IS(Hex(Sum(sMillion)), "cdc76e5c9914fb9281a1c7e284d73e67f1809a48a497200e046d39ccc7112cd0");
    Sha256Sum tPieces;
    for (size_t nAt = 0, n = 1; nAt < sMillion.size(); nAt += n, n = n % 200 + 1) {
        tPieces.Add(sMillion.data() + nAt, std::min(n, sMillion.size() - nAt));
    }
    CHECK(tPieces.End() == Sum(sMillion));
}

void TestPatchAsked() {
    // By its size, before anything is copied; by its bytes, once all of it is here.
    for (const std::string& sForeign : {MakeArchive(9000, 2), OneByteOff()}) {
        const bool bBySize = sForeign.size() != 2008;
        Phone t;
        t.PutRest();
        t.Put(kPatch, sForeign);
        CHECK(t.Look());
        FolderStatus s = t.tCopy.GetStatus();
        CHECK_IS(s.eState, bBySize ? FolderState::ForeignPatch : FolderState::Found);
        CHECK_IS(s.nCopyCount, bBySize ? 8 : 9);
        CHECK(s.bCanCopy && !s.bKeptPatch);
        // Without a yes: all the others.
        CHECK(t.tCopy.Begin(t.nRun, false));
        t.CopyOn();
        s = t.tCopy.GetStatus();
        CHECK_IS(s.eState, FolderState::ForeignPatch);
        CHECK_IS(s.sTitle, "This patch file is not the original");
        CHECK_IS(s.sNote, "The original is in a Diablo II 1.14d folder without mods.");
        CHECK(!s.bCanCopy && !s.bHaveAll && s.nDone == 8 && s.nCount == 8 && s.nBytes == s.nTotalBytes);
        CHECK(t.IsSame("d2exp.mpq") && !fs::exists(t.Data(kPatch)));
        CHECK(fs::exists(t.Data("Patch_D2.mpq.part")) == !bBySize);
        // It is asked again in each run, and there is no yes that puts it among the originals.
        CHECK(t.Look());
        if (t.tCopy.Begin(t.nRun, false)) {
            t.CopyOn();
        }
        CHECK_IS(t.State(), FolderState::ForeignPatch);
        CHECK(!fs::exists(t.Data(kPatch)));
        // Version 0.1.1 took it. That goes on: the game can start, and what is missing can come again.
        WriteFile(t.Data(kPatch), sForeign);
        fs::remove(t.Data("d2exp.mpq"));
        CHECK_IS(t.CopyAll(), FolderState::Ready);
        CHECK(t.IsSame(kPatch) && t.IsSame("d2exp.mpq") && t.tCopy.GetStatus().bHaveAll);
        // The original takes its place without a question.
        t.Put(kPatch, OriginalPatch());
        CHECK_IS(t.CopyAll(), FolderState::Ready);
        CHECK(t.IsSame(kPatch));
    }
}

// The whole part of a patch that was not the original is not used again by the next look, as the file there can be a
// good one by then. The same run keeps to what it asked about.
void TestPatchBadCopy() {
    for (const int64_t nModified : {7, 0}) {
        for (const bool bSameRun : {false, true}) {
            Phone t;
            t.PutRest();
            t.Put(kPatch, OneByteOff(), nModified);
            CHECK_IS(t.CopyAll(), FolderState::ForeignPatch);
            CHECK(fs::exists(t.Data("Patch_D2.mpq.part")));
            t.Put(kPatch, OriginalPatch(), nModified);
            if (bSameRun) {
                CHECK(!t.tCopy.Begin(t.nRun, false));
                CHECK_IS(t.State(), FolderState::ForeignPatch);
                CHECK(ReadFile(t.Data("Patch_D2.mpq.part")) == OneByteOff());
            }
            CHECK(t.Look());
            CHECK_IS(t.State(), FolderState::Found);
            CHECK_IS(t.tCopy.GetStatus().nCopyBytes, 2008);
            CHECK(t.tCopy.Begin(t.nRun, false));
            t.CopyOn();
            CHECK_IS(t.State(), FolderState::Ready);
            CHECK(ReadFile(t.Data(kPatch)) == OriginalPatch() && !fs::exists(t.Data("Patch_D2.mpq.part")));
        }
    }
}

// The phone has a foreign patch and the folder has another one.
void TestPatchKeepHere() {
    const std::string sHere = MakeArchive(9000, 2);
    for (const std::string& sForeign : {MakeArchive(9500, 3), OneByteOff()}) {
        const bool bBySize = sForeign.size() != 2008;
        for (const bool bCopyFirst : {false, true}) {
            if (!bBySize && !bCopyFirst) {
                continue;
            }
            Phone t;
            t.PutRest();
            t.Put(kPatch, sForeign);
            t.Put("d2video.mpq", MakeArchive(3000, 5));
            WriteFile(t.Data(kPatch), sHere);
            CHECK(t.Look());
            if (bCopyFirst) {
                CHECK(t.tCopy.Begin(t.nRun, false));
                CHECK(!t.tCopy.GetStatus().bCanKeepPatch);
                t.CopyOn();
            }
            FolderStatus s = t.tCopy.GetStatus();
            CHECK_IS(s.eState, FolderState::ForeignPatch);
            CHECK(s.bCanKeepPatch && !s.bKeptPatch);
            CHECK(!t.tCopy.KeepPatch(t.nRun - 1) && t.tCopy.KeepPatch(t.nRun));
            s = t.tCopy.GetStatus();
            CHECK_IS(s.eState, bCopyFirst ? FolderState::Ready : FolderState::Found);
            CHECK(!s.bCanKeepPatch && !s.bKeptPatch && s.sNote.find("not the original") == std::string::npos);
            CHECK_IS(s.nCopyCount, bCopyFirst ? 0 : 8);
            CHECK_IS(s.nVideoBytes, 3000);
            CHECK_IS(t.tCopy.Files(t.nRun)[static_cast<size_t>(kPatchFile)], -1);
            // The rest, videos too, in the same run.
            CHECK(t.tCopy.Begin(t.nRun, true));
            t.CopyOn();
            CHECK_IS(t.State(), FolderState::Ready);
            CHECK(t.IsSame("d2video.mpq") && t.IsSame("d2exp.mpq") && ReadFile(t.Data(kPatch)) == sHere);
            CHECK(!fs::exists(t.Data("Patch_D2.mpq.part")));
            // For this run only.
            CHECK(t.Look() && t.tCopy.Begin(t.nRun, false) == !bBySize);
            t.CopyOn();
            CHECK_IS(t.State(), FolderState::ForeignPatch);
            t.tCopy.Cancel(t.nRun);
            CHECK(!t.tCopy.KeepPatch(t.nRun));
        }
    }
    // Something else is missing, before the copy and after it.
    Phone u;
    u.PutRest("d2exp");
    u.Put(kPatch, MakeArchive(9500, 3));
    WriteFile(u.Data(kPatch), sHere);
    CHECK(u.Look() && u.tCopy.KeepPatch(u.nRun));
    CHECK_IS(u.State(), FolderState::Missing);
    CHECK_IS(u.CopyAll(), FolderState::ForeignPatch);
    CHECK(u.tCopy.KeepPatch(u.nRun));
    CHECK_IS(u.State(), FolderState::Missing);
    // Only the patch is in the folder, and the phone has all.
    Phone v;
    v.PutRest();
    v.Put(kPatch, sHere);
    CHECK_IS(v.CopyAll(), FolderState::ForeignPatch);
    CHECK(!v.tCopy.GetStatus().bCanKeepPatch && !v.tCopy.KeepPatch(v.nRun));
    CHECK_IS(v.State(), FolderState::ForeignPatch);
    WriteFile(v.Data(kPatch), sHere);
    v.aEntries.clear();
    v.Put(kPatch, MakeArchive(9500, 3));
    CHECK(v.Look() && v.tCopy.KeepPatch(v.nRun));
    CHECK_IS(v.State(), FolderState::Ready);
}

// An empty or half patch on the phone is none that could be kept.
void TestPatchHereBroken() {
    for (const std::string& sHere : {std::string(), MakeArchive(9000, 2).substr(0, 4500), OriginalPatch().substr(0, 1004)}) {
        for (const std::string& sForeign : {MakeArchive(9500, 3), OneByteOff()}) {
            const bool bBySize = sForeign.size() != 2008;
            Phone t;
            t.PutRest();
            t.Put(kPatch, sForeign);
            WriteFile(t.Data(kPatch), sHere);
            const auto CheckNotOffered = [&] {
                CHECK_IS(t.State(), FolderState::ForeignPatch);
                CHECK(!t.tCopy.GetStatus().bCanKeepPatch && !t.tCopy.GetStatus().bHaveAll);
                CHECK(!t.tCopy.KeepPatch(t.nRun));
                CHECK_IS(t.State(), FolderState::ForeignPatch);
            };
            CHECK(t.Look());
            if (bBySize) {
                CheckNotOffered();
            }
            CHECK(t.tCopy.Begin(t.nRun, false));
            t.CopyOn();
            CheckNotOffered();
            CHECK(t.IsSame("d2exp.mpq") && ReadFile(t.Data(kPatch)) == sHere);
        }
    }
}

// The game opens Patch_D2.mpq, whatever lies beside it.
void TestPatchSpellings() {
    const char* const szOther = "patch_d2.MPQ";
    for (const std::string& sExact : {MakeArchive(9000, 2), OneByteOff(), std::string(2008, 'x')}) {
        for (const std::string& sComing : {OriginalPatch(), MakeArchive(9500, 3)}) {
            Phone t;
            t.PutRest();
            t.Put(kPatch, sComing);
            WriteFile(t.Data(kPatch), sExact);
            if (fs::exists(t.Data(szOther))) {
                return;  // the storage ignores case: there is only ever one
            }
            WriteFile(t.Data(szOther), OriginalPatch());
            CHECK(t.Look());
            CHECK_IS(t.tCopy.GetStatus().nCopyCount, sComing.size() == 2008 ? 9 : 8);
            CHECK_IS(t.CopyAll(), FolderState::Ready);
            CHECK(ReadFile(t.Data(kPatch)) == OriginalPatch() && !fs::exists(t.Data(szOther)));
            CHECK_IS(t.tCopy.GetStatus().bKeptPatch, sComing.size() != 2008);
        }
    }
    // Where it can't take the place, it stays where it is, and nobody says that all is well.
    Phone t;
    t.PutRest();
    fs::create_directory(t.Data(kPatch));
    WriteFile(t.Data(szOther), OriginalPatch());
    CHECK_IS(t.CopyAll(), FolderState::BadFile);
    CHECK(ReadFile(t.Data(szOther)) == OriginalPatch());
}

void TestPatchKept() {
    for (const std::string& sForeign : {MakeArchive(9000, 2), OneByteOff()}) {
        for (const char* szHere : {"Patch_D2.mpq", "patch_d2.MPQ"}) {
            Phone t;
            t.PutRest();
            t.Put(kPatch, sForeign);
            WriteFile(t.Data(szHere), OriginalPatch());
            CHECK_IS(t.CopyAll(), FolderState::Ready);
            CHECK(ReadFile(t.Data(szHere)) == OriginalPatch());
            CHECK_IS(t.tCopy.GetStatus().bKeptPatch, sForeign.size() != 2008);
            if (t.tCopy.GetStatus().bKeptPatch) {
                CHECK_IS(t.tCopy.GetStatus().sNote,
                         "The Patch_D2.mpq in that folder is not the original, so the one on this phone was kept. To play the "
                         "mod, use “Add a mod”.");
            }
            // What was left from before, whole or not, does not get past it either, not even with a yes.
            for (const size_t nHave : {sForeign.size(), size_t(1500)}) {
                WriteFile(t.Data("Patch_D2.mpq.part"), sForeign.substr(0, nHave));
                WriteFile(t.Data("Patch_D2.mpq.part.info"), Info(sForeign.size(), 7, nHave));
                if (nHave == sForeign.size()) {
                    CHECK(FinishPart(t.tConfig.sDataDir, kPatchFile, true) == PartResult::Left);
                    CHECK(!fs::exists(t.Data("Patch_D2.mpq.part")));
                    WriteFile(t.Data("Patch_D2.mpq.part"), sForeign);
                    WriteFile(t.Data("Patch_D2.mpq.part.info"), Info(sForeign.size(), 7, nHave));
                }
                CHECK_IS(t.CopyAll(), FolderState::Ready);
                CHECK(ReadFile(t.Data(szHere)) == OriginalPatch());
                CHECK(!fs::exists(t.Data("Patch_D2.mpq.part")));
            }
        }
    }
}

// A mod's patch of just the original's size, whole in the mod's folder: with the yes it is here.
void TestPatchOfSameSize() {
    Phone t;
    const std::string& sDir = t.tConfig.sDataDir;
    WriteFile(t.Data(kPatch), OneByteOff());
    const PatchHere tHere = LookAtPatch(sDir);
    CHECK(tHere.bWhole && !tHere.bInUse);
    CHECK(ChoosePatch(2008, true, tHere) == PatchChoice::Same);
    CHECK(ChoosePatch(2008, false, tHere) == PatchChoice::Copy);
    CHECK(ChoosePatch(9000, true, tHere) == PatchChoice::Copy);
    CHECK(ChoosePatch(2008, true, PatchHere()) == PatchChoice::Copy);
    CHECK(PlanFile(sDir, kPatchFile, 2008, 7, true).eDo == FilePlan::Do::Skip);
    CHECK(PlanFile(sDir, kPatchFile, 2008, 7, false).eDo == FilePlan::Do::Copy);
    CHECK(PlanFile(sDir, kPatchFile, 9000, 7, true).eDo == FilePlan::Do::Copy);
    CHECK(ReadFile(t.Data(kPatch)) == OneByteOff());
}

// What an earlier version began to copy after a yes stays a part.
void TestPatchKilled() {
    for (const size_t nHave : {size_t(5000), size_t(9000)}) {
        Phone t;
        t.PutRest();
        const std::string sForeign = MakeArchive(9000, 2);
        t.Put(kPatch, sForeign);
        CHECK_IS(t.CopyAll(), FolderState::ForeignPatch);
        WriteFile(t.Data("Patch_D2.mpq.part"), sForeign.substr(0, nHave));
        WriteFile(t.Data("Patch_D2.mpq.part.info"), Info(9000, 7, nHave));
        CHECK_IS(t.CopyAll(), FolderState::ForeignPatch);
        CHECK(!fs::exists(t.Data(kPatch)) && fs::file_size(t.Data("Patch_D2.mpq.part")) == nHave);
    }
}

void TestPatchWithOthers() {
    // Missing files are told once the patch is settled; a folder that could not be read comes first.
    Phone t;
    t.PutRest("d2exp");
    t.Put(kPatch, MakeArchive(9000, 2));
    CHECK(t.Look(true));
    CHECK_IS(t.State(), FolderState::Unreadable);
    CHECK_IS(t.CopyAll(), FolderState::ForeignPatch);
    // A damaged file comes first too.
    Phone u;
    u.PutRest();
    u.Put(kPatch, std::string(9000, 'x'));
    u.Put("d2sfx.mpq", std::string(9000, 'x'));
    CHECK_IS(u.CopyAll(), FolderState::BadFile);
    u.Put("d2sfx.mpq", MakeArchive(2000, 1));
    CHECK_IS(u.CopyAll(), FolderState::ForeignPatch);
    // No room is asked for it.
    Phone v;
    v.PutRest();
    v.Put(kPatch, MakeArchive(5000000, 2));
    CHECK(v.Look());
    v.nFree = v.tCopy.GetStatus().nCopyBytes + kSpareSpace;
    CHECK(v.nFree < 200100000);
    CHECK_IS(v.CopyAll(), FolderState::ForeignPatch);
}

// ---- a mod ----

const char* const kModFolder = "My Mod";

// A phone with the originals, and a folder with a mod; Add is what FolderJob.java does.
struct ModPhone : Phone {
    std::string sFolder = kModFolder;
    int nRounds = 0;
    ModVerdict tVerdict;

    explicit ModPhone(bool bOriginals = true) {
        tConfig.sSharedDir = sDir + "/shared";
        fs::create_directory(tConfig.sSharedDir);
        for (int i = 0; i < kFileCount && bOriginals; i++) {
            if (!kFiles[i].bOptional) {
                WriteFile(Data(kFiles[i].szFile), i == kPatchFile ? OriginalPatch() : Original(i));
            }
        }
        tConfig.eTask = Task::AddMod;
    }
    static std::string Original(int i) { return MakeArchive(70000 + static_cast<size_t>(i), 1); }

    ModPlace Place() const { return {tConfig.sDataDir, tConfig.sSharedDir}; }
    std::string New(const std::string& sName) const { return IncomingDir(Place()) + "/" + sName; }
    Incoming LookNew() const { return LookAtIncoming(Place()); }

    int PutAt(const std::string& sPath, const std::string& sData, int64_t nModified = 7) {
        const size_t nSlash = sPath.rfind('/');
        const std::string sIn = nSlash == std::string::npos ? "" : sPath.substr(0, nSlash);
        fs::create_directories(Card(sIn));
        WriteFile(Card(sPath), sData);
        const FolderEntry tNew = {sIn.empty() ? "" : "/" + sIn,
                                  sIn.empty() ? 0 : 1 + static_cast<int>(std::count(sIn.begin(), sIn.end(), '/')),
                                  sPath.substr(nSlash + 1), static_cast<int64_t>(sData.size()), nModified};
        for (FolderEntry& t : aEntries) {
            if (t.sDir == tNew.sDir && t.sName == tNew.sName) {
                t = tNew;
                return static_cast<int>(&t - aEntries.data());
            }
        }
        aEntries.push_back(tNew);
        return static_cast<int>(aEntries.size()) - 1;
    }
    std::string PathOf(int nEntry) const {
        const FolderEntry& t = aEntries[static_cast<size_t>(nEntry)];
        return Card(t.sDir + "/" + t.sName);
    }
    // To the end of the rounds: true when Begin comes next.
    bool JudgeAll(bool bUnread = false) {
        if (!Look(bUnread)) {
            return false;
        }
        int nIni = -1;
        std::string sIni;
        std::vector<int> aSame;
        for (nRounds = 1; nRounds < 20; nRounds++) {
            tVerdict = ModVerdict();
            if (!tCopy.Judge(nRun, sFolder, nIni, sIni, aSame, &tVerdict)) {
                return false;
            }
            if (tVerdict.eDo == ModVerdict::Do::ReadIni) {
                nIni = tVerdict.nIni;
                sIni = ReadFile(PathOf(nIni));
            } else if (tVerdict.eDo == ModVerdict::Do::Compare) {
                CHECK(tCopy.Files(nRun).empty() && !tCopy.Begin(nRun, true));
                for (const ModVerdict::Tail& t : tVerdict.aCompare) {
                    const std::string s = ReadFile(PathOf(t.nEntry));
                    const size_t nTail = static_cast<size_t>(t.nTail);
                    if (s.size() >= nTail && Crc32(0, s.data() + s.size() - nTail, nTail) == t.nCrc) {
                        aSame.push_back(t.nEntry);
                    }
                }
            } else {
                return tVerdict.eDo == ModVerdict::Do::Take;
            }
        }
        CHECK(!"the rounds end");
        return false;
    }
    void CopyMod() {
        for (int nFile; (nFile = tCopy.Next(nRun)) >= 0;) {
            const int nEntry = tCopy.Files(nRun)[static_cast<size_t>(nFile)];
            if (!tCopy.Copy(nRun, nFile, open(PathOf(nEntry).c_str(), O_RDONLY))) {
                return;
            }
        }
    }
    FolderState Add(bool bUnread = false) {
        if (JudgeAll(bUnread) && tCopy.Begin(nRun, true)) {
            CopyMod();
        }
        return State();
    }
};

void TestModFolder() {
    ModPhone t;
    const std::string sPatch = MakeArchive(300000, 4), sBefore = ReadFile(t.Data("d2data.mpq"));
    t.PutAt("d2data.mpq", ModPhone::Original(0));
    t.PutAt("D2EXP.mpq", ModPhone::Original(Index("d2exp")));
    t.PutAt("patch_d2.mpq", sPatch);
    t.PutAt("D2SE_SETUP.ini", "[Protected]\r\nModName=Good Mod\r\n#ModDll1=x.dll\r\n");
    t.PutAt("PlugY.dll", "x");
    t.PutAt("Strange.dll", "x");
    t.PutAt("Save/Bob.d2s", "x");
    t.PutAt("data/global/excel/skills.txt", "x");
    CHECK(t.JudgeAll());
    // Nothing came before the verdict but the note of what will.
    CHECK_IS(t.State(), FolderState::Looking);
    CHECK(!fs::exists(t.New(kPatch)) && t.LookNew() == Incoming::Coming);
    std::vector<int> aFiles = t.tCopy.Files(t.nRun);
    CHECK(aFiles.size() == kFileCount && aFiles[static_cast<size_t>(kPatchFile)] == 2);
    CHECK_IS(static_cast<int>(std::count(aFiles.begin(), aFiles.end(), -1)), kFileCount - 1);
    CHECK(t.tCopy.Saves(t.nRun).empty() && !t.tCopy.KeepPatch(t.nRun) && !t.tCopy.SetSize(t.nRun, kPatchFile, 5));
    CHECK(t.tCopy.Begin(t.nRun, true));
    FolderStatus s = t.tCopy.GetStatus();
    CHECK_IS(s.eState, FolderState::ModCopying);
    CHECK_IS(s.sTitle, "Copying the mod");
    CHECK(s.nCount == 1 && s.nTotalBytes == 300000 && s.bHaveAll);
    t.CopyMod();
    s = t.tCopy.GetStatus();
    CHECK_IS(s.eState, FolderState::ModFound);
    CHECK_IS(s.sTitle, "Mod found");
    CHECK(s.sNote.find("Strange.dll") != std::string::npos && s.sNote.find("PlugY") == std::string::npos);
    CHECK(s.sNote.find("data folder") != std::string::npos);
    CHECK(ReadFile(t.New(kPatch)) == sPatch && !fs::exists(t.New("d2data.mpq")));
    // The originals are as before, and the mod can be added.
    CHECK(ReadFile(t.Data(kPatch)) == OriginalPatch() && ReadFile(t.Data("d2data.mpq")) == sBefore);
    IncomingMod tMod;
    CHECK(LookAtIncoming(t.Place(), &tMod) == Incoming::Found);
    CHECK_IS(SuggestModName(tMod).substr(0, 8), "Good Mod");
    std::string sId;
    CHECK(AddMod(t.Place(), "Good Mod", &sId) == ModResult::Ok && IsInstalled(t.Place(), sId));
}

void TestModFile() {
    // Without any original on the phone, and with this very patch among them, as 0.1.1 allowed.
    for (const bool bInUse : {false, true}) {
        ModPhone t(false);
        const std::string sPatch = MakeArchive(9000, 4);
        if (bInUse) {
            WriteFile(t.Data(kPatch), sPatch);
        }
        t.sFolder = "";
        t.PutAt("patch_d2.mpq", sPatch);
        CHECK_IS(t.Add(), FolderState::ModFound);
        CHECK(!t.tCopy.GetStatus().bHaveAll);
        CHECK(ReadFile(t.New(kPatch)) == sPatch && fs::exists(t.Data(kPatch)) == bInUse);
    }
    ModPhone u;
    u.sFolder = "";
    u.PutAt("mod.zip", "x");
    CHECK_IS(u.Add(), FolderState::ModNone);
    CHECK_IS(u.tCopy.GetStatus().sTitle, "This is a .zip file");
}

void TestModRefused() {
    ModPhone t;
    t.PutAt("patch_d2.mpq", MakeArchive(9000, 4));
    t.PutAt("D2Sigma.dll", "x");
    CHECK_IS(t.Add(), FolderState::ModWindows);
    CHECK(t.tCopy.GetStatus().sText.find("D2Sigma.dll") != std::string::npos);
    CHECK(!fs::exists(IncomingDir(t.Place())) && !t.tCopy.Begin(t.nRun, true) && t.tCopy.Next(t.nRun) == -1);
    CHECK(t.tCopy.Files(t.nRun).empty());
    // What it needs is known, though not all of the folder could be read.
    CHECK_IS(t.Add(true), FolderState::ModWindows);

    ModPhone u;
    u.PutAt("data/global/a.txt", "x");
    CHECK_IS(u.Add(), FolderState::ModNotYet);
    CHECK_IS(u.Add(true), FolderState::Unreadable);
    // A data folder below the last level that is listed is told of without a file.
    u.aEntries = {{"/a/b/c/Data", 0, "", 0, 0}};
    CHECK_IS(u.Add(), FolderState::ModNotYet);

    ModPhone v;
    v.PutAt("readme.txt", "x");
    CHECK_IS(v.Add(), FolderState::ModNone);
    CHECK_IS(v.tCopy.GetStatus().sTitle, "No mod found in there");
    // The whole original game is no mod.
    for (int i = 0; i < kFileCount; i++) {
        if (!kFiles[i].bOptional && i != kPatchFile) {
            v.PutAt(kFiles[i].szFile, ModPhone::Original(i));
        }
    }
    v.PutAt("Game.exe", "x");
    CHECK_IS(v.Add(), FolderState::ModNone);
    v.PutAt("patch_d2.mpq", OriginalPatch());
    CHECK_IS(v.Add(), FolderState::ModNone);
    CHECK(ReadFile(v.Data(kPatch)) == OriginalPatch() && !fs::exists(v.New(kPatch)));
    // A patch whose size nobody knows.
    ModPhone w;
    w.PutAt("patch_d2.mpq", MakeArchive(9000, 4));
    w.aEntries[0].nSize = 0;
    CHECK_IS(w.Add(), FolderState::Unreadable);
    CHECK(!fs::exists(w.New(kPatch)));
}

void TestModCompare() {
    // Only what differs, and another one of the same size is found out by its end.
    ModPhone t;
    const int nSfx = Index("d2sfx"), nData = Index("d2data");
    for (int i = 0; i < kFileCount; i++) {
        if (!kFiles[i].bOptional && i != kPatchFile) {
            t.PutAt(kFiles[i].szFile, ModPhone::Original(i));
        }
    }
    t.PutAt("d2sfx.mpq", MakeArchive(70000 + static_cast<size_t>(nSfx), 9));
    t.PutAt("patch_d2.mpq", MakeArchive(9000, 4));
    CHECK_IS(t.Add(), FolderState::ModFound);
    CHECK(t.nRounds >= 2 && fs::exists(t.New("d2sfx.mpq")) && fs::exists(t.New(kPatch)));
    CHECK(!fs::exists(t.New("d2data.mpq")) && !fs::exists(t.New("d2exp.mpq")));

    // The folder with the most is the player's own game, and the mod lies in another: a second time to compare.
    ModPhone u;
    for (int i = 0; i < kFileCount; i++) {
        if (!kFiles[i].bOptional && i != kPatchFile) {
            u.PutAt(kFiles[i].szFile, ModPhone::Original(i));
        }
    }
    u.PutAt("MODS/x/d2data.mpq", ModPhone::Original(nData));
    u.PutAt("MODS/x/d2sfx.mpq", MakeArchive(70000 + static_cast<size_t>(nSfx), 9));
    const int nPatch = u.PutAt("MODS/x/patch_d2.mpq", MakeArchive(9000, 4));
    CHECK_IS(u.Add(), FolderState::ModFound);
    CHECK(u.nRounds >= 3);
    CHECK_IS(u.tCopy.Files(u.nRun)[static_cast<size_t>(kPatchFile)], nPatch);
    CHECK(fs::exists(u.New("d2sfx.mpq")) && !fs::exists(u.New("d2data.mpq")));
}

void TestModNames() {
    ModPhone t;
    t.sFolder = "My\nName=x/\tMod";
    t.PutAt("patch_d2.mpq", MakeArchive(9000, 4));
    t.aEntries.push_back({"", 0, "Odd\nFile=patch_d2 1 1.dll", 5, 7});
    t.aEntries.push_back({"", 0, "", 5, 7});
    t.aEntries.push_back({"/..", 1, "..", 5, 7});
    t.aEntries.push_back({"", 0, "\xFF\xFE.dll", -5, -7});
    CHECK_IS(t.Add(), FolderState::ModFound);
    IncomingMod tMod;
    CHECK(LookAtIncoming(t.Place(), &tMod) == Incoming::Found);
    CHECK(tMod.aFiles.size() == 1 && tMod.aFiles[0].nSize == 9000);
    CHECK(tMod.tNotes.sName.find('\n') == std::string::npos);
    CHECK_IS(std::distance(fs::directory_iterator(t.sDir), fs::directory_iterator()), 5);
}

// Copies the patch until nPieces of 1 MB are written, then calls pfnThen from inside the copy.
void CopySomeMod(ModPhone& t, int nPieces, const std::function<void()>& pfnThen) {
    CHECK(t.JudgeAll() && t.tCopy.Begin(t.nRun, true));
    int nLeft = nPieces;
    t.pfnOnFree = [&] {
        if (nLeft-- == 0) {
            pfnThen();
        }
    };
    t.CopyMod();
    t.pfnOnFree = nullptr;
}

void TestModResume() {
    ModPhone t;
    const std::string sPatch = MakeArchive(kBig, 4);
    t.PutAt("d2sfx.mpq", MakeArchive(5000, 9));
    t.PutAt("patch_d2.mpq", sPatch);
    const auto Break = [&] { CopySomeMod(t, 10, [&] { t.tCopy.Cancel(t.nRun); }); };
    Break();
    CHECK_IS(t.State(), FolderState::Stopped);
    CHECK(fs::exists(t.New("d2sfx.mpq")) && t.LookNew() == Incoming::Coming);
    CHECK(t.JudgeAll() && t.tCopy.Begin(t.nRun, true));
    CHECK_IS(t.tCopy.GetStatus().nBytes, kStep + 5000);
    t.CopyMod();
    CHECK_IS(t.State(), FolderState::ModFound);
    CHECK(ReadFile(t.New(kPatch)) == sPatch);
    // The same once more has all of it.
    CHECK(t.JudgeAll() && !t.tCopy.Begin(t.nRun, true));
    CHECK_IS(t.State(), FolderState::ModFound);

    // It is another one by now.
    CHECK(DropIncoming(t.Place()) == ModResult::Ok);
    Break();
    const std::string sNewer = MakeArchive(kBig, 5);
    t.PutAt("patch_d2.mpq", sNewer, 8);
    CHECK(t.JudgeAll() && t.tCopy.Begin(t.nRun, true));
    CHECK_IS(t.tCopy.GetStatus().nBytes, 0);
    t.CopyMod();
    CHECK_IS(t.State(), FolderState::ModFound);
    CHECK(ReadFile(t.New(kPatch)) == sNewer);

    // All was there, but the phone went off before the patch was in place.
    CHECK(DropIncoming(t.Place()) == ModResult::Ok);
    Break();
    WriteFile(t.New("Patch_D2.mpq.part"), sNewer);
    WriteFile(t.New("Patch_D2.mpq.part.info"), Info(kBig, 8, kBig));
    CHECK(t.JudgeAll() && !t.tCopy.Begin(t.nRun, true));
    CHECK_IS(t.State(), FolderState::ModFound);
    CHECK(ReadFile(t.New(kPatch)) == sNewer);
}

void TestModGone() {
    ModPhone t;
    const std::string sPatch = MakeArchive(300000, 4);
    t.PutAt("patch_d2.mpq", sPatch);
    WriteFile(t.Card("patch_d2.mpq"), sPatch.substr(0, 120000));
    CHECK_IS(t.Add(), FolderState::Unreadable);
    CHECK_IS(fs::file_size(t.New("Patch_D2.mpq.part")), 120000u);
    CHECK(t.JudgeAll() && t.tCopy.Begin(t.nRun, true));
    t.tCopy.CantOpen(t.nRun, t.tCopy.Next(t.nRun));
    CHECK_IS(t.State(), FolderState::Unreadable);
    CHECK(t.LookNew() == Incoming::Coming);
    WriteFile(t.Card("patch_d2.mpq"), sPatch);
    CHECK_IS(t.Add(), FolderState::ModFound);
    CHECK(ReadFile(t.New(kPatch)) == sPatch);
    // A run that is over does nothing more.
    const int nOld = t.nRun;
    CHECK(t.Look());
    ModVerdict tVerdict;
    CHECK(!t.tCopy.Judge(nOld, kModFolder, -1, "", {}, &tVerdict));
    t.tCopy.Cancel(t.nRun);
    CHECK(!t.tCopy.Judge(t.nRun, kModFolder, -1, "", {}, &tVerdict));
    CHECK_IS(t.State(), FolderState::Stopped);
    // A run for the originals is never judged.
    t.tConfig.eTask = Task::Game;
    CHECK(t.Look() && !t.tCopy.Judge(t.nRun, kModFolder, -1, "", {}, &tVerdict));
}

void TestModBad() {
    ModPhone t;
    t.PutAt("patch_d2.mpq", std::string(9000, 'x'));
    CHECK_IS(t.Add(), FolderState::BadFile);
    CHECK(t.tCopy.GetStatus().sText.find("download the mod again") != std::string::npos);
    CHECK(!fs::exists(t.New(kPatch)) && t.LookNew() != Incoming::Found);
    t.PutAt("patch_d2.mpq", MakeArchive(9000, 4));
    CHECK_IS(t.Add(), FolderState::ModFound);
    // Something in the way of .new.
    ModPhone u;
    u.PutAt("patch_d2.mpq", MakeArchive(9000, 4));
    WriteFile(u.Data("Mods"), "x");
    CHECK_IS(u.Add(), FolderState::BadFile);
    CHECK(u.tCopy.GetStatus().sText.find("could not save") != std::string::npos);
    CHECK(!u.tCopy.Begin(u.nRun, true) && ReadFile(u.Data("Mods")) == "x");
}

void TestModSpace() {
    ModPhone t;
    const std::string sPatch = MakeArchive(kBig, 4);
    t.PutAt("patch_d2.mpq", sPatch);
    t.nFree = static_cast<int64_t>(kBig) + kSpareSpace - 1;
    CHECK_IS(t.Add(), FolderState::NoSpace);
    CHECK_IS(t.tCopy.GetStatus().sTitle, "Not enough space");
    CHECK(!fs::exists(t.New("Patch_D2.mpq.part")));
    t.nFree = static_cast<int64_t>(kBig) + kSpareSpace;
    CopySomeMod(t, 3, [&] { t.nFree = kLeastSpace; });
    CHECK_IS(t.State(), FolderState::NoSpace);
    CHECK_IS(fs::file_size(t.New("Patch_D2.mpq.part")), 3u << 20);
    t.nFree = 100000000000;
    CHECK_IS(t.Add(), FolderState::ModFound);
    CHECK(ReadFile(t.New(kPatch)) == sPatch);
}

// The file was written to while it was read: neither the folder nor the server takes what came in for whole.
void TestModChanged() {
    for (const bool bMod : {true, false}) {
        ModPhone t(bMod);
        const std::string sFile = bMod ? "patch_d2.mpq" : "d2exp.mpq", sOld = MakeArchive(300000, 4);
        const int nWant = bMod ? kPatchFile : Index("d2exp");
        const auto Whole = [&] { return bMod ? t.New(kPatch) : t.Data("d2exp.mpq"); };
        std::string sMixed = sOld;
        std::fill(sMixed.begin() + 150000, sMixed.begin() + 200000, 'x');
        t.PutAt(sFile, sOld);
        WriteFile(t.Card(sFile), sMixed);
        t.tConfig.eTask = bMod ? Task::AddMod : Task::Game;
        const auto CopyIt = [&] {
            CHECK((bMod ? t.JudgeAll() : t.Look()) && t.tCopy.Begin(t.nRun, bMod));
            CHECK_IS(t.tCopy.Next(t.nRun), nWant);
            CHECK(t.tCopy.Copy(t.nRun, nWant, open(t.Card(sFile).c_str(), O_RDONLY)));
        };
        CopyIt();
        CHECK(ReadFile(Whole()) == sMixed);
        CHECK(!t.tCopy.Changed(t.nRun, nWant));
        CHECK_IS(t.State(), FolderState::Unreadable);
        CHECK(!fs::exists(Whole()) && t.tCopy.Next(t.nRun) == -1);
        CHECK(!t.tCopy.Changed(t.nRun + 1, nWant));
        t.tCopy.End();
        if (bMod) {
            CHECK(t.LookNew() == Incoming::Coming);
            Server tServer;
            CHECK(tServer.Start(t.tConfig));
            CHECK(Soon([&] { return tServer.GetStatus().eState == State::ModWaiting; }));
            tServer.Stop();
            CHECK(t.LookNew() != Incoming::Found);
        }
        // Again, with nobody writing to it.
        const std::string sNew = MakeArchive(300000, 5);
        t.PutAt(sFile, sNew, 8);
        CopyIt();
        CHECK(ReadFile(Whole()) == sNew);
    }
    // The original patch is known by its bytes, and the phone's own file is never taken away.
    ModPhone t(false);
    t.tConfig.eTask = Task::Game;
    t.PutAt("patch_d2.mpq", OriginalPatch());
    CHECK(t.Look() && t.tCopy.Begin(t.nRun, false));
    CHECK_IS(t.tCopy.Next(t.nRun), kPatchFile);
    CHECK(t.tCopy.Copy(t.nRun, kPatchFile, open(t.Card("patch_d2.mpq").c_str(), O_RDONLY)));
    CHECK(t.tCopy.Changed(t.nRun, kPatchFile) && ReadFile(t.Data(kPatch)) == OriginalPatch());
}

// The same, seen by the open file itself: nothing is put in place at all.
void TestChangedBetweenReads() {
    for (const bool bMod : {true, false}) {
        for (const bool bLonger : {false, true}) {
            ModPhone t(bMod);
            const std::string sFile = bMod ? "patch_d2.mpq" : "d2exp.mpq", sNew = MakeArchive(kBig, 5);
            const std::string sWhole = bMod ? t.New(kPatch) : t.Data("d2exp.mpq");
            const std::string sPart = bMod ? t.New("Patch_D2.mpq.part") : t.Data("d2exp.mpq.part");
            t.PutAt(sFile, MakeArchive(kBig, 4));
            t.tConfig.eTask = bMod ? Task::AddMod : Task::Game;
            CHECK((bMod ? t.JudgeAll() : t.Look()) && t.tCopy.Begin(t.nRun, bMod));
            const auto tTime = fs::last_write_time(t.Card(sFile));
            int nPieces = 0;
            t.pfnOnFree = [&] {
                if (nPieces++ == 3) {
                    WriteFile(t.Card(sFile), bLonger ? sNew + "x" : sNew);
                    fs::last_write_time(t.Card(sFile), tTime + std::chrono::milliseconds(bLonger ? 0 : 5));
                }
            };
            t.CopyMod();
            t.pfnOnFree = nullptr;
            CHECK(nPieces > 3);
            CHECK_IS(t.State(), FolderState::Unreadable);
            CHECK(!fs::exists(sWhole) && !fs::exists(sPart));
            CHECK(!bMod || t.LookNew() == Incoming::Coming);
            t.PutAt(sFile, sNew, 8);
            CHECK_IS(bMod ? t.Add() : t.CopyAll(), bMod ? FolderState::ModFound : FolderState::Missing);
            CHECK(ReadFile(sWhole) == sNew);
        }
    }
}

#if defined(__linux__)
// The copy is stopped when all of a changed file has come and nobody has said so yet: the part is not a complete one.
void TestChangedThenStopped() {
    for (const bool bMod : {true, false}) {
        ModPhone t(bMod);
        const std::string sFile = bMod ? "patch_d2.mpq" : "d2exp.mpq";
        const std::string sWhole = bMod ? t.New(kPatch) : t.Data("d2exp.mpq");
        const std::string sDir = bMod ? IncomingDir(t.Place()) : t.tConfig.sDataDir;
        const int nFile = bMod ? kPatchFile : Index("d2exp");
        t.PutAt(sFile, MakeArchive(kBig, 4));
        t.tConfig.eTask = bMod ? Task::AddMod : Task::Game;
        CHECK((bMod ? t.JudgeAll() : t.Look()) && t.tCopy.Begin(t.nRun, bMod));
        const auto tTime = fs::last_write_time(t.Card(sFile));
        // Its head and its tables stay as they were, so that the archive looks whole.
        std::string sMixed = MakeArchive(kBig, 4);
        std::fill(sMixed.begin() + 5000000, sMixed.begin() + 6000000, 'x');
        int nPieces = 0;
        bool bStopped = false;
        t.pfnOnFree = [&] {
            if (nPieces++ == 3) {
                WriteFile(t.Card(sFile), sMixed);
                fs::last_write_time(t.Card(sFile), tTime + std::chrono::milliseconds(5));
                g_pfnOnReadUp = [&] {
                    bStopped = true;
                    t.tCopy.Cancel(t.nRun);
                };
            }
        };
        t.CopyMod();
        t.pfnOnFree = nullptr;
        CHECK(bStopped);
        CHECK_IS(t.State(), FolderState::Stopped);
        t.tCopy.End();
        Part tPart;
        CHECK(FindPart(sDir, nFile, &tPart) && tPart.nHave == tPart.nSize && tPart.nSynced < tPart.nSize);
        if (bMod) {
            Server tServer;
            CHECK(tServer.Start(t.tConfig));
            CHECK(Soon([&] { return tServer.GetStatus().eState == State::ModWaiting; }));
            tServer.Stop();
            CHECK(t.LookNew() == Incoming::Coming);
        }
        TidyPart(sDir, nFile, bMod);
        CHECK(!fs::exists(sWhole));
    }
}
#endif

// The room that a half mod takes goes to the originals when they need it, and only then.
void TestHalfModGivesRoom() {
    const std::string sExp = MakeArchive(kBig, 6);
    const int64_t nBig = static_cast<int64_t>(kBig);
    for (const bool bWhole : {false, true}) {
        for (const bool bLater : {false, true}) {
            ModPhone t(false);
            t.PutAt("patch_d2.mpq", MakeArchive(kBig, 4));
            if (bWhole) {
                CHECK_IS(t.Add(), FolderState::ModFound);
            } else {
                CopySomeMod(t, 5, [&] { t.tCopy.Cancel(t.nRun); });
                CHECK(t.LookNew() == Incoming::Coming);
            }
            t.aEntries.clear();
            t.PutAt("d2exp.mpq", sExp);
            t.tConfig.eTask = Task::Game;
            // With room it stays.
            CHECK(t.Look() && t.tCopy.Begin(t.nRun, false));
            CHECK(t.LookNew() == (bWhole ? Incoming::Found : Incoming::Coming));
            int nPieces = 0;
            t.pfnOnFree = [&] {
                const bool bGone = t.LookNew() == Incoming::None;
                t.nFree = !bGone && (!bLater || nPieces++ > 3) ? kLeastSpace : nBig + kSpareSpace;
            };
            CHECK_IS(t.CopyAll(), bWhole ? FolderState::NoSpace : FolderState::Missing);
            t.pfnOnFree = nullptr;
            CHECK_IS(fs::exists(t.Data("d2exp.mpq")), !bWhole);
            CHECK(t.LookNew() == (bWhole ? Incoming::Found : Incoming::None));
        }
    }
}

// "Add it as a mod" on a new phone: the originals to their place, and then only the patch.
void TestModFromOriginals() {
    for (const std::string& sForeign : {MakeArchive(9000, 4), OneByteOff()}) {
        const bool bBySize = sForeign.size() != OriginalPatch().size();
        ModPhone t(false);
        for (int i = 0; i < kFileCount; i++) {
            t.PutAt(kFiles[i].szFile, i == kPatchFile ? sForeign : ModPhone::Original(i));
        }
        t.tConfig.eTask = Task::Game;
        CHECK_IS(t.CopyAll(true), FolderState::ForeignPatch);
        CHECK(t.IsSame("d2exp.mpq") && t.IsSame("d2xvideo.mpq") && !fs::exists(t.Data(kPatch)));
        CHECK_IS(fs::exists(t.Data("Patch_D2.mpq.part")), !bBySize);
        // "Add it as a mod" goes on in the same run, and what is here does not come again.
        CHECK(!t.tCopy.Begin(t.nRun, false));
        CHECK_IS(t.State(), FolderState::ForeignPatch);
        CHECK_IS(fs::exists(t.Data("Patch_D2.mpq.part")), !bBySize);
        t.tConfig.eTask = Task::AddMod;
        CHECK(t.JudgeAll());
        CHECK_IS(static_cast<int>(t.tCopy.Files(t.nRun)[static_cast<size_t>(kPatchFile)]), kPatchFile);
        // One that has arrived among the originals moves over and is not read again.
        CHECK(!fs::exists(t.Data("Patch_D2.mpq.part")) && !fs::exists(t.Data("Patch_D2.mpq.part.info")));
        CHECK_IS(t.tCopy.Begin(t.nRun, true), bBySize);
        t.CopyMod();
        CHECK_IS(t.State(), FolderState::ModFound);
        CHECK(ReadFile(t.New(kPatch)) == sForeign);
        CHECK(!fs::exists(t.New("d2exp.mpq")) && !fs::exists(t.New("d2xvideo.mpq")) && !fs::exists(t.Data(kPatch)));
        // The setup still asks for the original.
        CHECK(!t.tCopy.GetStatus().bHaveAll && !HasAllFiles(t.tConfig.sDataDir));
    }
}

// ---- words ----

void TestWords() {
    const int nExp = Index("d2exp"), nMusic = Index("d2xmusic"), nSfx = Index("d2sfx");
    Words w;
    SayMissing(From::Pc, {}, true, true, &w);
    CHECK_IS(w.sTitle, "No Diablo II files found");
    CHECK_IS(w.sText, "That folder has none of the game's files, so it may be the wrong one. Look for the folder with "
                      "d2data.mpq in it.");
    CHECK_IS(w.sNote, "The files that came before are saved.");
    SayMissing(From::Pc, {nExp}, false, true, &w);
    CHECK_IS(w.sTitle, "One file is missing");
    CHECK_IS(w.sText, "Your folder has no d2exp.mpq. That file comes with Lord of Destruction, so the expansion may "
                      "not be installed on your PC.");
    CHECK_IS(w.sNote, "The other files are saved. You only need to send this one.");
    SayMissing(From::Pc, {nSfx, nExp}, false, true, &w);
    CHECK_IS(w.sTitle, "2 files are missing");
    CHECK_IS(w.sText, "Your folder has no d2sfx.mpq and d2exp.mpq. Some of them come with Lord of Destruction, so the "
                      "expansion may not be installed on your PC.");
    CHECK_IS(w.sNote, "The other files are saved. You only need to send these.");
    SayMissing(From::Pc, {nExp, nMusic}, false, true, &w);
    CHECK(w.sText.find(" Those files come with Lord") != std::string::npos);
    SayMissing(From::Pc, {nSfx}, false, true, &w);
    CHECK_IS(w.sText, "Your folder has no d2sfx.mpq. Diablo II may not be fully installed on your PC, or this is not "
                      "its main folder.");
    SayBad(From::Pc, {nSfx}, false, true, &w);
    CHECK_IS(w.sTitle, "One file is damaged");
    CHECK_IS(w.sText, "d2sfx.mpq is damaged or not a whole Diablo II file. Send it again. If it happens again, repair "
                      "or reinstall Diablo II on your PC.");
    CHECK_IS(w.sNote, "The other files are saved.");
    SayBad(From::Pc, {nSfx, nExp}, true, false, &w);
    CHECK_IS(w.sTitle, "2 files were not saved");
    CHECK_IS(w.sText, "This phone could not save d2sfx.mpq and d2exp.mpq. Send them again. If it happens again, "
                      "restart the phone.");
    CHECK_IS(w.sNote, "");
    SayNoSpace(From::Pc, 1650000001, 49999999, true, &w);
    CHECK_IS(w.sTitle, "Not enough space");
    CHECK_IS(w.sText, "The files need 1.7 GB and this phone has 49 MB free. Delete something you don't need, then send "
                      "them again.");
    CHECK_IS(w.sNote, "What came in already is saved.");
    SayCopying(From::Pc, nSfx, 900000000, 1500000000, false, &w);
    CHECK_IS(w.sTitle, "Copying from your PC");
    CHECK_IS(w.sNote, "Keep this screen open until it is done.");
    CHECK_IS(w.sCurrent, "Sound effects");
    CHECK_IS(w.sProgress, "0.9 of 1.5 GB");
    SayCopying(From::Pc, -1, 0, 49000000, true, &w);
    CHECK_IS(w.sNote, "Waiting for your PC…");
    CHECK_IS(w.sCurrent, "");
    CHECK_IS(w.sProgress, "0 of 49 MB");

    // Nothing is sent from a folder, and it has no PC to look at for a missing file.
    const std::vector<int> aMissing[] = {{nExp}, {nSfx, nExp}, {nSfx}};
    for (const std::vector<int>& aFiles : aMissing) {
        SayMissing(From::Folder, aFiles, false, true, &w);
        CHECK((w.sText + w.sNote).find("send") == std::string::npos);
        CHECK(w.sText.find("your PC") == std::string::npos);
        SayBad(From::Folder, aFiles, false, true, &w);
        CHECK(w.sText.find("Send") == std::string::npos && w.sText.find("Copy ") != std::string::npos);
    }

    const uint16_t aName[] = {'a', 0xE9, 0x20AC, 0xD83D, 0xDE00, 0xD800, 'z', 0xDC00};
    CHECK_IS(Utf8(aName, 8), "a\xC3\xA9\xE2\x82\xAC\xF0\x9F\x98\x80\xEF\xBF\xBDz\xEF\xBF\xBD");
}

struct {
    const char* szName;
    void (*pfnTest)();
} const kTests[] = {
    {"LookGame", TestLookGame},
    {"LookSaves", TestLookSaves},
    {"LookInstaller", TestLookInstaller},
    {"States", TestStates},
    {"Sizes", TestSizes},
    {"Copy", TestCopy},
    {"Resume", TestResume},
    {"PartWithHole", TestPartWithHole},
    {"OtherSource", TestOtherSource},
    {"Pipe", TestPipe},
    {"SourceGone", TestSourceGone},
    {"Damaged", TestDamaged},
    {"Space", TestSpace},
    {"HungRead", TestHungRead},
    {"Stale", TestStale},
    {"NoBeginUnreadable", TestNoBeginUnreadable},
    {"DiskBusy", TestDiskBusy},
    {"CancelInFinish", TestCancelInFinish},
    {"ManyRuns", TestManyRuns},
    {"OwnFolder", TestOwnFolder},
    {"FolderThenPc", TestFolderThenPc},
    {"PcThenFolder", TestPcThenFolder},
    {"ServerWaits", TestServerWaits},
    {"Sha256", TestSha256},
    {"ShippedPatch", TestShippedPatch},
    {"PatchAsked", TestPatchAsked},
    {"PatchBadCopy", TestPatchBadCopy},
    {"PatchKeepHere", TestPatchKeepHere},
    {"PatchHereBroken", TestPatchHereBroken},
    {"PatchSpellings", TestPatchSpellings},
    {"PatchKept", TestPatchKept},
    {"PatchOfSameSize", TestPatchOfSameSize},
    {"PatchKilled", TestPatchKilled},
    {"PatchWithOthers", TestPatchWithOthers},
    {"ModFolder", TestModFolder},
    {"ModFile", TestModFile},
    {"ModRefused", TestModRefused},
    {"ModCompare", TestModCompare},
    {"ModNames", TestModNames},
    {"ModResume", TestModResume},
    {"ModGone", TestModGone},
    {"ModBad", TestModBad},
    {"ModSpace", TestModSpace},
    {"ModChanged", TestModChanged},
    {"ChangedBetweenReads", TestChangedBetweenReads},
#if defined(__linux__)
    {"ChangedThenStopped", TestChangedThenStopped},
#endif
    {"HalfModGivesRoom", TestHalfModGivesRoom},
    {"ModFromOriginals", TestModFromOriginals},
    {"Words", TestWords},
};

}  // namespace

int main(int argc, char** argv) {
    setvbuf(stdout, nullptr, _IOLBF, 0);
    signal(SIGPIPE, SIG_IGN);
    g_tShippedPatch = g_tOriginalPatch;
    g_tOriginalPatch = {static_cast<int64_t>(OriginalPatch().size()), Sum(OriginalPatch())};
    for (const auto& tTest : kTests) {
        bool bRun = argc < 2;
        for (int i = 1; i < argc; i++) {
            bRun = bRun || strcmp(argv[i], tTest.szName) == 0;
        }
        if (bRun) {
            const int nChecks = g_nChecks, nFailures = g_nFailures;
            tTest.pfnTest();
            printf("%s: %d checks, %d failures\n", tTest.szName, g_nChecks - nChecks, g_nFailures - nFailures);
        }
    }
    printf("%d failures\n", g_nFailures);
    return g_nFailures ? 1 : 0;
}
