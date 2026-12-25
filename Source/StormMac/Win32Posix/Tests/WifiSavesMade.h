// For the tests of WifiSaves.h: made characters and stashes, one phone's folders, and the calls every test makes.
#pragma once

#if D2_WIFI_PLAY

#include <dirent.h>
#include <limits.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <thread>

#include "Source/StormMac/Win32Posix/Tests/SaveCheckMade.h"
#include "Source/StormMac/Win32Posix/Tests/WifiEmpty.h"
#include "Source/StormMac/Win32Posix/WifiBundle.h"
#include "Source/StormMac/Win32Posix/WifiDevice.h"
#include "Source/StormMac/Win32Posix/WifiFrameFile.h"
#include "Source/StormMac/Win32Posix/WifiNote.h"
#include "Source/StormMac/Win32Posix/WifiSaves.h"
#include "Source/StormMac/Win32Posix/StashFile.h"

namespace Made = SaveCheckMade;
using namespace Win32Posix::Wifi;

namespace {

std::string g_sRoot;  // of the phone that is played now
std::shared_ptr<const Win32Posix::Check::ItemTables> g_pTables;
constexpr int64_t kDay = 24 * 3600;
uint32_t g_nTables = 0;  // the fingerprint of the made tables

inline std::vector<Undelivered> ListUndelivered() {
    std::vector<Undelivered> a;
    CHECK(Win32Posix::Wifi::ListUndelivered(&a) == KeptState::All);
    return a;
}
inline Bytes B(const std::string& s) { return Bytes(s.begin(), s.end()); }
inline Print P(const Bytes& a) { return a.empty() ? Print{} : PrintOf(a.data(), a.size()); }

// ---- characters and stashes ----

struct Who {
    std::string sName = "Bram";
    uint32_t nMade = 0x5F000001;
    uint32_t nGold = 0;
    uint32_t nLevel = 0, nSeed = 0, nClass = 99;  // 0, 99: as in the made one
    uint8_t nStatusOff = 0, nStatusOn = 0;
};
inline Bytes Character(const Who& t) {
    Made::Save s;
    memset(&s.aHeader[0x14], 0, 16);
    memcpy(&s.aHeader[0x14], t.sName.c_str(), t.sName.size());
    Made::Put(&s.aHeader, 0x2C, t.nMade, 4);
    s.aHeader[0x24] = (uint8_t)((s.aHeader[0x24] & ~t.nStatusOff) | t.nStatusOn);
    if (t.nSeed) {
        Made::Put(&s.aHeader, 0xAB, t.nSeed, 4);
    }
    if (t.nLevel) {
        s.aHeader[0x2B] = (uint8_t)t.nLevel;
    }
    if (t.nClass != 99) {
        s.aHeader[0x28] = (uint8_t)t.nClass;
    }
    for (auto& tStat : s.aStats) {
        if (tStat.first == 14) {
            tStat.second = 1000 + t.nGold;
        }
        if (tStat.first == 12 && t.nLevel) {
            tStat.second = (int)t.nLevel;
        }
    }
    return s.Write();
}
inline Bytes C(uint32_t nGold, const std::string& sName = "Bram", uint32_t nMade = 0x5F000001) {
    Who t;
    t.sName = sName;
    t.nMade = nMade;
    t.nGold = nGold;
    return Character(t);
}
// nItems on page 1, and one on page 2 if nOther.
inline Bytes S(int nItems, int nOther = 0, int nRunes = 0, uint32_t nGold = 0, StashFile::Kind eKind = StashFile::Kind::Softcore) {
    StashFile::Stash s;
    s.nTables = g_nTables;
    s.nGold = nGold;
    const auto Add = [&](int nPage, int n) {
        Made::Item t = Made::At("ear ", 0, n % 10, n / 10);
        t.sName = std::string("Item") + (char)('a' + n % 26) + (char)('a' + n / 26);
        s.aPages[(size_t)nPage].push_back({{'e', 'a', 'r', ' '}, 1, 1, (uint8_t)(n % 10), (uint8_t)(n / 10), t.Write()});
    };
    for (int i = 0; i < nItems; i++) {
        Add(0, i);
    }
    for (int i = 0; i < nOther; i++) {
        Add(1, i);
    }
    if (nRunes) {
        s.aStacks.push_back({{'r', '0', '1', ' '}, (uint8_t)nRunes});
    }
    Bytes a;
    CHECK(StashFile::Build(s, "", eKind, &a));
    return a;
}

// ---- the phone ----

int g_nPhones = 0;
std::string g_sBase;
inline std::string Path(const std::string& s) { return g_sRoot + "/" + s; }
const char kStashFile[] = "Save/SharedStash-Softcore.d2pstash";

inline void NewPhone() {
    g_sRoot = g_sBase + "/" + std::to_string(++g_nPhones);
#if defined(D2_WIFI_TEST_DISK)
    Disk::The().sRoot = g_sRoot;
#endif
    for (const char* sz : {"", "/Save", "/private"}) {
        mkdir((g_sRoot + sz).c_str(), 0755);
    }
}
inline void Put(const std::string& s, const Bytes& a) {
    if (a.empty()) {
        unlink(Path(s).c_str());
        return;
    }
    FILE* p = fopen(Path(s).c_str(), "wb");
    CHECK(p && fwrite(a.data(), 1, a.size(), p) == a.size());
    fclose(p);
}
inline Bytes Get(const std::string& s) {
    Bytes a;
    int nError;
    (void)OnDisk::ReadAll(Path(s), 64 << 20, &a, &nError);
    return a;
}
inline std::vector<std::string> List(const std::string& sFolder, const std::string& sPart = "") {
    std::vector<std::string> as;
    DIR* p = opendir(Path(sFolder).c_str());
    while (const dirent* pOne = p ? readdir(p) : nullptr) {
        if (pOne->d_name[0] != '.' && strstr(pOne->d_name, sPart.c_str())) {
            as.push_back(pOne->d_name);
        }
    }
    if (p) {
        closedir(p);
    }
    std::sort(as.begin(), as.end());
    return as;
}
template <class Fn>
inline void On(Fn fn) {  // a start of the app
    fflush(nullptr);
    const pid_t nPid = fork();
    if (!nPid) {
        alarm(300);
        g_nFailures = 0;
        setenv("D2_INSTALL_DIR", g_sRoot.c_str(), 1);
        fn();
        fflush(nullptr);
        _exit(std::min(g_nFailures, 100));
    }
    int nStatus = 0;
    waitpid(nPid, &nStatus, 0);
    g_nFailures += WIFEXITED(nStatus) ? WEXITSTATUS(nStatus) : 1;
    CHECK(WIFEXITED(nStatus));
}
template <class Fn>
inline bool Until(Fn fn, int nSeconds = 60) {
    for (int i = 0; i < nSeconds * 1000; i++) {
        if (fn()) {
            return true;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    return false;
}

// ---- the host ----

constexpr uint64_t kHosting = 77;
inline Secret SecretOf(int n) {
    Secret t;
    t.aId.fill((uint8_t)n);
    t.aKey.fill((uint8_t)(n + 100));
    return t;
}
inline Bundle Zero(const Bytes& aCharacter, const Bytes& aStash) {
    Bundle t;
    t.aCharacter = aCharacter;
    t.eStash = aStash.empty() ? StashKind::None : StashKind::Whole;
    t.aStash = aStash;
    t.tBaseCharacter = P(aCharacter);
    t.tBaseStash = P(aStash);
    t.nHosting = kHosting;
    Bytes a;
    CHECK(Pack(&t, &a));
    return t;
}
inline bool Begin(HostSaves* pt, uint64_t nHosting = kHosting, Verdict* pe = nullptr, std::string* psWhy = nullptr) {
    Bundle tOwn;
    Verdict e;
    std::string sWhy;
    const bool b = pt->Begin(nHosting, "Maira", true, &tOwn, &e, &sWhy);
    if (pe) {
        *pe = e;
    }
    if (psWhy) {
        *psWhy = sWhy;
    }
    return b;
}
inline void PutHost() {
    Put("Save/Maira.d2s", C(0, "Maira", 0x5F000000));
    Put(kStashFile, S(4));
}
// As the game's step hands it over: without its checksum.
inline Bytes Unsealed(Bytes a) {
    if (a.size() > 20 && memcmp(a.data(), "D2PSTASH", 8) == 0) {
        std::fill(a.end() - 4, a.end(), (uint8_t)0);
    }
    return a;
}
inline Taken T(int nSeat, const Bytes& aCharacter, const Bytes& aStash, bool bChanged = true) {
    Taken t;
    t.nSeat = nSeat;
    t.aCharacter = aCharacter;
    t.eStash = aStash.empty() ? Taken::None : bChanged ? Taken::Whole : Taken::Unchanged;
    t.aStash = bChanged ? Unsealed(aStash) : Bytes();
    return t;
}
inline Taken HostTaken(uint32_t nGold) { return T(0, C(nGold, "Maira", 0x5F000000), S(4), false); }
inline void Join(HostSaves* pt, int nSeat, const std::string& sName = "Bram") {
    const Bundle tZero = Zero(C(0, sName), S(3));
    Owner tOwner;
    Verdict e;
    CHECK(pt->Check(tZero, &tOwner, &e) && e == Verdict::Welcome && tOwner.sName == sName && tOwner.nMade == 0x5F000001);
    CHECK(pt->Joined(nSeat, tOwner, tZero, SecretOf(nSeat)));
}
inline bool OnDiskNow(HostSaves* pt, int nSeat, uint32_t nNumber) {
    return Until([&] { return pt->StateOf(nSeat).nOnDisk >= nNumber; });
}
inline bool OwnDone(HostSaves* pt) {
    return Until([&] { return pt->StateOf(0).eState == SaveState::Written; });
}
inline Bundle Opened(const Packed& t) {
    Bundle tBundle;
    CHECK(t.pa && Unpack(t.pa->data(), t.pa->size(), &tBundle) == Reading::Good && tBundle.nNumber == t.nNumber);
    return tBundle;
}

// ---- the guest ----

inline Game GameOfMaira() {
    Game t;
    t.sHost = "Maira";
    t.sPatchSha = "sha";
    return t;
}
constexpr uint32_t kSeat = 3;
// Bram joined with C(0) and S(3), and has opened page 1, unless bRecord says not.
inline void Joined(GuestSaves* pt, bool bRecord = true) {
    Bundle tZero;
    Verdict e;
    std::string sWhy;
    CHECK(pt->Begin("Bram", true, &tZero, &e, &sWhy) && e == Verdict::Welcome && tZero.nNumber == 0);
    CHECK(pt->MakeNote(GameOfMaira(), kHosting, kSeat, SecretOf(3)));
    const uint8_t aOpen[] = {0x4F, 0x00, 0x01, 0x00, 0x00, 0x01, 0x00};
    if (bRecord) {
        CHECK(pt->BeforeSending(aOpen, sizeof(aOpen)));
    }
}
inline Bundle Returned(uint32_t nNumber, const Bytes& aCharacter, StashKind eStash, const Bytes& aStash) {
    Bundle t;
    t.nHosting = kHosting;
    t.nSeat = kSeat;
    t.nNumber = t.nFrame = nNumber;
    t.aCharacter = aCharacter;
    t.eStash = eStash;
    if (eStash == StashKind::Whole) {
        t.aStash = aStash;
    } else if (eStash == StashKind::Same) {
        t.tStash = P(aStash);
    }
    Bytes a;
    CHECK(Pack(&t, &a));
    return t;
}
inline void PutGuest() {
    Put("Save/Bram.d2s", C(0));
    Put(kStashFile, S(3));
}
inline bool AllNotes(std::vector<NoteInfo>* pa) {
    return Until([&] { return Notes("sha", pa) == NotesState::Read; });
}
inline size_t Copies() { return List("Save backup", "Bram Wi-Fi").size(); }

struct Collecting {
    GuestSaves t;
    uint32_t nWritten = 0;
    Collecting() {
        std::vector<NoteInfo> a;
        Secret tSecret;
        Print tCharacter, tStash;
        CHECK(AllNotes(&a) && a.size() == 1);
        CHECK(!a.empty() && t.Open(a[0].nId, &tSecret, &nWritten, &tCharacter, &tStash) && tSecret.aId == SecretOf(3).aId);
        CHECK(tCharacter == P(Get("Save/Bram.d2s")) && tStash == P(Get(kStashFile)));
    }
};

inline void MakeWorld(const char* szName) {
    static const Made::Files s_aFiles = Made::MakeTables();
    std::string sWhy;
    g_pTables = Win32Posix::Check::ItemTables::Load(Made::ReadFrom(s_aFiles), &sWhy);
    CHECK(g_pTables != nullptr);
    g_nTables = g_pTables->StashSum();
    char szHere[PATH_MAX];
    g_sBase = std::string(getcwd(szHere, sizeof(szHere))) + "/" + szName + "-" + std::to_string(getpid());
    mkdir(g_sBase.c_str(), 0755);
}
inline int EndWorld() {  // what failed stays to be looked at
    if (!g_nFailures) {
        std::filesystem::remove_all(g_sBase);
    }
    return Result();
}

}  // namespace

namespace Win32Posix::Wifi {
std::shared_ptr<const Check::ItemTables> Tables() { return g_pTables; }
namespace Device {
std::string PrivateFolder() { return g_sRoot + "/private"; }
}  // namespace Device
}  // namespace Win32Posix::Wifi

#endif
