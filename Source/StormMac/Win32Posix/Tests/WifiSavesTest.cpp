// Characters and stashes on the disk of one phone (WifiSaves.h): every row of the tables, the checks on a returned save, notes and kept
// saves getting old, a full disk. Every step that says On() is a start of the app of its own. WifiSavesKillTest.cpp has two
// phones and ends them at every moment.
#if D2_WIFI_PLAY

#include "Source/StormMac/Win32Posix/Tests/WifiDisk.h"

#include <dlfcn.h>
#include <malloc.h>
#include <sys/file.h>
#include <sys/mman.h>
#include <sys/time.h>
#include <time.h>

#include <atomic>

#include "Source/StormMac/Win32Posix/PhoneSetupInternal.h"
#include "Source/StormMac/Win32Posix/PhoneSetupWords.h"
#include "Source/StormMac/Win32Posix/WifiStash.h"
#define D2_WIFI_TEST_DISK 1
#include "Source/StormMac/Win32Posix/Tests/WifiSavesMade.h"

namespace PhoneSetup {
extern int (*g_pfnSaveFault)();  // PhoneSetupSaves.cpp, for tests
}

// From the n-th one on a listing breaks off with an error; 0: none does.
int g_nBreaksAt = 0;
int g_nRead = 0;                      // names asked for
const char* g_szBreaksAfter = nullptr;  // names with this end aren't listed, and the listing breaks off after the others
extern "C" struct dirent* readdir(DIR* p) {
    static const auto s_pfn = (struct dirent* (*)(DIR*))dlsym(RTLD_NEXT, "readdir");
    g_nRead++;
    if (g_nBreaksAt && --g_nBreaksAt == 0) {
        g_nBreaksAt = 1;
        errno = EIO;
        return nullptr;
    }
    struct dirent* pName = s_pfn(p);
    const auto IsHidden = [&] {
        const std::string s = pName->d_name, sEnd = g_szBreaksAfter;
        return s.size() >= sEnd.size() && s.compare(s.size() - sEnd.size(), sEnd.size(), sEnd) == 0;
    };
    while (g_szBreaksAfter && pName && IsHidden()) {
        pName = s_pfn(p);
    }
    errno = g_szBreaksAfter && !pName ? EIO : errno;
    return pName;
}

namespace {

inline Bytes Host(uint32_t nGold) { return C(nGold, "Maira", 0x5F000000); }
inline void PutKept(const std::vector<FrameFile::Kept>& a, const std::string& sGame = "") {
    FrameFile::Frame t;
    t.aKept = a;
    Bytes aFile;
    CHECK(FrameFile::Build(t, sGame, &aFile));
    Put(FrameFile::PathOf("private", sGame), aFile);
}
inline FrameFile::Kept KeptOf(int nSecret, const Bytes& aCharacter, const Bytes& aStash, uint32_t nDays = 0) {
    FrameFile::Kept t;
    t.tOwner = {"Bram", (uint32_t)aCharacter[0x28], 0x5F000001};
    t.sHost = "Maira";
    t.tCollect = SecretOf(nSecret);
    t.tAge = {(uint32_t)(nDays * kDay), (uint32_t)(nDays * kDay), time(nullptr)};
    Bundle tBundle = Zero(aCharacter, aStash);
    tBundle.nNumber = 1;
    CHECK(FrameFile::Fill(&t, tBundle));
    return t;
}

// The table for the host's own pair at the next start, with a Whole stash, a Same one and none.
void TestOwnRows() {
    const Bytes aOld = C(0, "Maira"), aNew = C(1, "Maira"), aOther = C(2, "Maira");
    const Bytes aOldStash = S(4), aNewStash = S(5), aOtherStash = S(6);
    struct Row {
        const Bytes &aCharacter, &aStash;
        Recovered eAnswer;
        bool bWritten;
    } const aRows[] = {
        {aOld, aOldStash, Recovered::Finished, true},     {aOld, aNewStash, Recovered::Finished, true},
        {aNew, aOldStash, Recovered::Nothing, false},     {aNew, aNewStash, Recovered::Nothing, false},
        {aNew, aOtherStash, Recovered::Nothing, false},   {aOld, aOtherStash, Recovered::SetAside, false},
        {aOther, aOldStash, Recovered::SetAside, false},  {aOther, aNewStash, Recovered::SetAside, false},
        {aOther, aOtherStash, Recovered::SetAside, false},
    };
    for (const StashKind eStash : {StashKind::Whole, StashKind::Same, StashKind::None}) {
        for (const Row& t : aRows) {
            NewPhone();
            Bundle tBundle;
            tBundle.nHosting = kHosting;
            tBundle.nNumber = tBundle.nFrame = 1;
            tBundle.aCharacter = aNew;
            tBundle.eStash = eStash;
            if (eStash == StashKind::Whole) {
                tBundle.aStash = aNewStash;
            } else if (eStash == StashKind::Same) {
                tBundle.tStash = P(aOldStash);
            }
            FrameFile::Frame tFrame;
            tFrame.aKept.resize(2);
            FrameFile::Kept &tOwn = tFrame.aKept[0], &tGuest = tFrame.aKept[1];
            tOwn.bOwn = true;
            tOwn.tOwner.sName = tOwn.sHost = tGuest.sHost = "Maira";
            tOwn.aBase = {{P(aOld), P(aOldStash)}};
            tOwn.tAge.nSeen = tGuest.tAge.nSeen = time(nullptr);
            tGuest.tOwner = {"Bram", 1, 2};
            tGuest.tCollect = SecretOf(1);
            Bundle tHis = Zero(C(3), Bytes());
            tHis.nNumber = tHis.nFrame = tHis.nSeat = 1;
            CHECK(FrameFile::Fill(&tOwn, tBundle) && FrameFile::Fill(&tGuest, tHis));
            Bytes aFile;
            CHECK(FrameFile::Build(tFrame, "", &aFile));
            Put("private/WifiFrame.d2pframe", aFile);
            Put("Save/Maira.d2s", t.aCharacter);
            Put(kStashFile, t.aStash);
            // The stash counts only if the entry has a Whole one.
            const bool bWhole = eStash == StashKind::Whole;
            const Recovered eExpected = !bWhole && &t.aCharacter == &aOld ? Recovered::Finished : t.eAnswer;
            const bool bWritten = eExpected == Recovered::Finished;
            const auto Look = [&](size_t nAside) {
                CHECK(Get("Save/Maira.d2s") == (bWritten ? aNew : t.aCharacter));
                CHECK(Get(kStashFile) == (bWritten && bWhole ? aNewStash : t.aStash));
                CHECK(List("private", "Aside").size() == nAside);
                CHECK(ListUndelivered().size() == 1);
            };
            const auto Kept = [] { return FrameFile::Load(Path("private/WifiFrame.d2pframe"), "").tFrame.aKept.size(); };
            const size_t nAside = eExpected == Recovered::SetAside ? 1 : 0;
            On([&] {
                CHECK(FinishFrameFile(Path("Save"), true) == Recovered::Nothing);
                CHECK(FinishFrameFile(Path("Save"), false) == eExpected);
                Look(nAside);
                CHECK(Kept() == 1);  // the host's own is out of it, whatever happened to it
                CHECK(FinishFrameFile(Path("Save"), false) == Recovered::Nothing);
                Look(nAside);
            });
            On([&] {
                CHECK(FinishFrameFile(Path("Save"), false) == Recovered::Nothing);
                Look(nAside);
                const std::string sFolder = Path("private");
                const std::vector<FrameFile::Aside> a = FrameFile::ListAside(sFolder);
                CHECK(a.size() == nAside);
                for (const FrameFile::Aside& e : a) {
                    Bundle tPair;
                    CHECK(e.sCharacter == "Maira" && e.sGame.empty() && !e.bHardcore && time(nullptr) - e.nSince < 60);
                    CHECK(FrameFile::ReadAside(sFolder, e, &tPair) && tPair.aCharacter == aNew && tPair.eStash == eStash && tPair.aStash == tBundle.aStash);
                    CHECK(FrameFile::DeleteAside(sFolder, e) && !FrameFile::DeleteAside(sFolder, e) && !FrameFile::ReadAside(sFolder, e, &tPair));
                }
                Look(0);
                FrameFile::Aside tOther;
                tOther.sFile = "WifiFrame.d2pframe";  // the frame file itself is none
                CHECK(!FrameFile::DeleteAside(sFolder, tOther) && ListUndelivered().size() == 1);
            });
        }
    }
}

// Damaged: set aside. Of a later D2Pocket: nothing is touched, and its kind of character doesn't load.
void TestStrangeFrameFile() {
    NewPhone();
    PutHost();
    Put("private/WifiFrame.d2pframe", B("D2PFRAME, but not at all"));
    On([] {
        CHECK(FinishFrameFile(Path("Save"), false) == Recovered::SetAside);
        CHECK(FinishFrameFile(Path("Save"), false) == Recovered::Nothing);
        CHECK(List("private", "Aside").size() == 1);
    });
    On([] {
        HostSaves t;
        CHECK(Begin(&t));
    });
}

void TestHostSaves() {
    NewPhone();
    PutHost();
    On([] {
        HostSaves t;
        CHECK(!t.AllConfirmed(1) && t.Frame({}) == 0 && t.HasNewer({"Bram", 1, 2}));
        CHECK(Begin(&t));
        HostSaves tSecond;
        CHECK(!Begin(&tSecond));
        Join(&t, 1);
        Join(&t, 2, "Cara");
        CHECK(!t.HasNewer({"Bram", 1, 0x5F000001}));
        CHECK(t.StateOf(1).eState == SaveState::None && t.ToSend(1).pa == nullptr && t.AllConfirmed(1));
        CHECK(t.Frame({HostTaken(1), T(7, C(1), S(3))}) == 0);           // nobody sits there
        CHECK(t.Frame({HostTaken(1), HostTaken(1)}) == 0);               // twice
        CHECK(t.Frame({HostTaken(1), T(1, C(1), Bytes())}) == 0);        // the stash came along
        CHECK(t.Frame({HostTaken(1), T(1, Bytes(), S(3), false)}) == 0);  // no character
        CHECK(t.Frame({HostTaken(1), T(1, C(1), S(3), false), T(2, C(1, "Cara"), S(2))}) == 1);
        CHECK(OnDiskNow(&t, 1, 1) && OwnDone(&t) && t.HasNewer({"Bram", (uint32_t)Get("Save/Maira.d2s")[0x28], 0x5F000001}));
        CHECK(Get("Save/Maira.d2s") == C(1, "Maira", 0x5F000000));
        CHECK(!t.AllConfirmed(1) && t.StateOf(1).eState == SaveState::OnHost);
        const Bundle tBram = Opened(t.ToSend(1)), tCara = Opened(t.ToSend(2));
        CHECK(tBram.eStash == StashKind::Same && tBram.tStash == P(S(3)) && tBram.tBaseCharacter == P(C(0)) && tBram.nSeat == 1);
        CHECK(tCara.eStash == StashKind::Whole && tCara.aStash == S(2) && tCara.nHosting == kHosting && tCara.nFrame == 1);
        CHECK(t.ToSend(1).pa == nullptr && t.StateOf(1).eState == SaveState::Sent);
        t.Confirmed(1, 99);  // no more than what was sent
        CHECK(t.StateOf(1).nWritten == 1 && t.StateOf(1).eState == SaveState::Written);
        CHECK(Until([&] { return t.AllConfirmed(1); }) && !t.AllConfirmed(2));
        CHECK(!t.HasNewer({"Bram", 1, 0x5F000001}));
        t.Failed(2, 1, SaveState::NoSpace);
        CHECK(t.StateOf(2).eState == SaveState::NoSpace && t.ToSend(2).pa == nullptr);  // again only after a while
        CHECK(ListUndelivered().empty());  // Cara is playing
        t.Leaves(2);
        CHECK(ListUndelivered().size() == 1 && ListUndelivered()[0].sCharacter == "Cara" && ListUndelivered()[0].sOwner == "Maira");
        Taken tLarge = T(1, Bytes(), S(5));
        tLarge.bTooLarge = true;
        CHECK(t.Frame({HostTaken(2), tLarge}) == 2 && OwnDone(&t));
        CHECK(t.StateOf(1).eState == SaveState::TooLarge && t.ToSend(1).pa == nullptr);
        CHECK(t.Frame({HostTaken(3), T(1, C(3), S(5), false)}) == 3 && OnDiskNow(&t, 1, 3));
        CHECK(Opened(t.ToSend(1)).aStash == S(5));  // that stash never got away with the one that was too large
        });
    On([] {  // killed or ended: both are still there, also for the next hosting
        const auto a = ListUndelivered();
        CHECK(a.size() == 2);
        HostSaves t;
        CHECK(Begin(&t, kHosting + 1));
        std::array<uint8_t, 32> aKey{};
        CHECK(t.FindKey(SecretOf(2).aId, &aKey) && aKey == SecretOf(2).aKey && !t.FindKey(SecretOf(3).aId, &aKey));
        CHECK(ListUndelivered().size() == 2);
        Packed tPacked;
        CHECK(t.Kept(SecretOf(1).aId, 0, &tPacked) == Keeps::Bundle && Opened(tPacked).nNumber == 3);
        CHECK(t.Kept(SecretOf(1).aId, 2, &tPacked) == Keeps::Bundle && tPacked.nNumber == 3);
        CHECK(Until([&] { return t.Kept(SecretOf(1).aId, 3, &tPacked) == Keeps::Nothing; }) && !tPacked.pa);
        CHECK(!t.HasNewer({"Bram", 1, 0x5F000001}));
        CHECK(FrameFile::Load(Path("private/WifiFrame.d2pframe"), "").tFrame.aKept.size() == 1);
        CHECK(!DeleteUndelivered(SecretOf(1).aId, "") && DeleteUndelivered(SecretOf(2).aId, ""));
        CHECK(ListUndelivered().empty() && FrameFile::Load(Path("private/WifiFrame.d2pframe"), "").tFrame.aKept.empty());
    });
}

// The very bytes that were kept go out, also when this D2Pocket can't read them.
void TestBytesAsKept() {
    NewPhone();
    PutHost();
    Bundle t = Zero(C(3), S(3));
    t.nNumber = t.nSeat = t.nFrame = 6;
    FrameFile::Kept tKept;
    tKept.tOwner = {"Bram", 1, 0x5F000001};
    tKept.sHost = "Maira";
    tKept.tCollect = SecretOf(6);
    tKept.tAge.nSeen = time(nullptr);
    CHECK(FrameFile::Fill(&tKept, t));
    for (const bool bNewer : {false, true}) {
        Bytes a = *tKept.pPacked;
        a.insert(a.begin() + kBundleHead, {'m', 'o', 'r', 'e'});  // a longer head
        a[6] = (uint8_t)(kBundleHead + 4);
        a[4] = bNewer ? 1 : 0;
        a.resize(a.size() - 32);
        const Print tSum = PrintOf(a.data(), a.size());
        a.insert(a.end(), tSum.begin(), tSum.end());
        Bundle tRead;
        CHECK(Unpack(a.data(), a.size(), &tRead) == (bNewer ? Reading::Newer : Reading::Good));
        FrameFile::Kept tOne = tKept;
        tOne.pPacked = std::make_shared<const Bytes>(a);
        FrameFile::Frame tFrame;
        tFrame.aKept = {tOne};
        Bytes aFile;
        CHECK(FrameFile::Build(tFrame, "", &aFile));
        Put("private/WifiFrame.d2pframe", aFile);
        On([&] {
            HostSaves tHost;
            CHECK(Begin(&tHost));
            for (int i = 0; i < 2; i++) {
                Packed tPacked;
                CHECK(tHost.Kept(SecretOf(6).aId, 0, &tPacked) == Keeps::Bundle && tPacked.nNumber == 6 && tPacked.pa && *tPacked.pa == a);
                Join(&tHost, 1);  // and the file is written again with it
                CHECK(tHost.Frame({HostTaken(1), T(1, C(1), S(3), false)}) == (uint32_t)i + 1 && OnDiskNow(&tHost, 1, (uint32_t)i + 1));
            }
        });
        On([&] {
            const auto tLoaded = FrameFile::Load(Path("private/WifiFrame.d2pframe"), "");
            CHECK(std::any_of(tLoaded.tFrame.aKept.begin(), tLoaded.tFrame.aKept.end(), [&](const auto& e) { return *e.pPacked == a; }));
        });
        Put("Save/Maira.d2s", C(0, "Maira", 0x5F000000));
    }
}

// The two orders of REVIEW-3 S1: until a Whole stash is confirmed, everything after it is Whole.
void TestWrittenHeldBack() {
    NewPhone();
    PutHost();
    On([] {
        HostSaves t;
        CHECK(Begin(&t));
        Join(&t, 1);
        const Bytes aIn = S(3, 0, 1), aOut = S(3);
        const auto Next = [&](const Bytes& aStash, bool bChanged, StashKind eStash) {
            const uint32_t n = t.Frame({HostTaken(1), T(1, C(1), aStash, bChanged)});
            CHECK(n && OnDiskNow(&t, 1, n));
            const Bundle tBundle = Opened(t.ToSend(1));
            CHECK(tBundle.eStash == eStash && (eStash == StashKind::Same ? tBundle.tStash == P(aStash) : tBundle.aStash == aStash));
            return n;
        };
        const uint32_t nIn = Next(aIn, true, StashKind::Whole);
        const uint32_t nOut = Next(aOut, true, StashKind::Whole);
        (void)Next(aOut, false, StashKind::Whole);
        t.Confirmed(1, nIn);
        const uint32_t nLast = Next(aOut, false, StashKind::Whole);
        t.Confirmed(1, nOut);
        (void)Next(aOut, false, StashKind::Whole);
        t.Confirmed(1, nLast + 1);
        (void)Next(aOut, false, StashKind::Same);
        // The reverse.
        const uint32_t nAgain = Next(aIn, true, StashKind::Whole);
        t.Confirmed(1, nAgain);
        (void)Next(aIn, false, StashKind::Same);
        (void)Next(aOut, true, StashKind::Whole);
        (void)Next(aIn, true, StashKind::Whole);
        (void)Next(aIn, false, StashKind::Whole);
    });
}

// Nobody is saved, and who leaves meanwhile goes into the next frame that can be written, not out alone.
void TestHostIsFull() {
    NewPhone();
    PutHost();
    On([] {
        HostSaves t;
        CHECK(Begin(&t));
        Join(&t, 1);
        Join(&t, 2, "Cara");
        CHECK(t.Frame({HostTaken(1), T(1, C(1), S(3), false), T(2, C(1, "Cara"), S(3), false)}) == 1 && OnDiskNow(&t, 2, 1) && OwnDone(&t));
        CHECK(t.ToSend(1).pa && t.ToSend(2).pa);
        t.Confirmed(1, 1);
        t.Confirmed(2, 1);
        CHECK(Until([&] { return t.AllConfirmed(1) && t.AllConfirmed(2); }));
        Disk::Arm(Disk::Do::FailOn, 0);
        CHECK(t.Frame({HostTaken(2), T(1, C(2), S(2), true), T(2, C(2, "Cara"), S(4), true)}) == 2);
        t.Leaves(1);
        CHECK(Until([&] { return t.IsFull(); }));
        CHECK(t.StateOf(1).eState == SaveState::HostIsFull && t.StateOf(0).eState == SaveState::HostIsFull && t.StateOf(1).nOnDisk == 1);
        Packed tPacked;
        CHECK(!t.ToSend(1).pa && !t.ToSend(2).pa && !t.AllConfirmed(1) && t.Kept(SecretOf(1).aId, 1, &tPacked) == Keeps::Later);
        CHECK(t.HasNewer({"Bram", (uint32_t)C(0)[0x28], 0x5F000001}));
        CHECK(Get("Save/Maira.d2s") == C(1, "Maira", 0x5F000000));
        CHECK(t.Frame({HostTaken(3), T(2, C(3, "Cara"), S(5), true)}) == 3);
        CHECK(Until([&] { return t.IsFull(); }) && t.StateOf(2).nOnDisk == 1);
        Disk::Arm(Disk::Do::Nothing, -1);
        CHECK(t.Frame({HostTaken(4), T(2, C(4, "Cara"), S(5), false)}) == 4 && OnDiskNow(&t, 2, 4) && !t.IsFull());
        CHECK(t.StateOf(1).eState == SaveState::KeptForLater && t.StateOf(1).nOnDisk == 2);
        CHECK(t.Kept(SecretOf(1).aId, 1, &tPacked) == Keeps::Bundle && Opened(tPacked).aCharacter == C(2) && Opened(tPacked).aStash == S(2));
        CHECK(Opened(t.ToSend(2)).aStash == S(5));
    });
}

// The frame may or may not be in its place: the folder's sync failed. Until a later one is safe nothing is sent, given or finished.
void TestUncertain() {
    int nUncertain = 0;
    for (int nAt = 0; nAt < 5; nAt++) {
        NewPhone();
        PutHost();
        On([&] {
            HostSaves t;
            CHECK(Begin(&t));
            Join(&t, 1);
            CHECK(t.Frame({HostTaken(1), T(1, C(1), S(3), false)}) == 1 && OnDiskNow(&t, 1, 1) && OwnDone(&t));
            Disk::Arm(Disk::Do::Fail, nAt, EIO);
            CHECK(t.Frame({HostTaken(2), T(1, C(2), S(4))}) == 2);
            const bool bFailed = Until([&] { return t.IsFull() || t.StateOf(1).nOnDisk == 2; }) && t.IsFull();
            CHECK(bFailed == (nAt < 5));
            const bool bThere = [] {
                const auto a = FrameFile::Parse(Get("private/WifiFrame.d2pframe"), "").tFrame.aKept;
                return std::any_of(a.begin(), a.end(), [](const auto& e) { return e.nNumber == 2; });
            }();
            Packed tPacked;
            CHECK(t.StateOf(1).nOnDisk == 1 && Get("Save/Maira.d2s") == C(1, "Maira", 0x5F000000));
            CHECK(t.Kept(SecretOf(1).aId, 0, &tPacked) == Keeps::Later && bThere == !t.ToSend(1).pa && !t.AllConfirmed(1));
            _exit(std::min(g_nFailures, 50) + (bThere ? 100 : 0));
        });
        // On() took the 100 for failures.
        if (g_nFailures >= 100) {
            g_nFailures -= 100;
            nUncertain++;
        }
    }
    CHECK(nUncertain == 1);
}

// The host's own pair fails at each step after its frame was saved. Then either the app is killed at once, or another frame is saved
// whose own pair fails altogether. The next start finishes the last frame, also if it fails once itself; nothing is set aside.
void TestOwnFails() {
    for (const bool bSecond : {false, true}) {
        bool bPast = false;  // no step was left to fail
        for (int nAt = 5; !bPast && nAt < 200 && g_nFailures < 5; nAt++) {
            NewPhone();
            PutHost();
            On([&] {
                HostSaves t;
                CHECK(Begin(&t));
                const auto Tried = [&](uint32_t n) {
                    return Until([&] {
                        const SaveInfo i = t.StateOf(0);
                        return i.nOnDisk == n && (i.eState == SaveState::Written || i.eState == SaveState::WriteFailed);
                    });
                };
                Disk::Arm(Disk::Do::Fail, nAt, EIO);
                CHECK(t.Frame({T(0, C(1, "Maira", 0x5F000000), S(5))}) == 1 && Tried(1));
                if (Disk::The().nSteps <= nAt) {
                    Put("past", B("1"));
                }
                if (bSecond) {
                    Disk::FailAllFrom("Save/", EIO);  // the frame file is written, the own pair is not
                    CHECK(t.Frame({T(0, C(2, "Maira", 0x5F000000), S(6))}) == 2 && Tried(2));
                    CHECK(t.StateOf(0).eState == SaveState::WriteFailed);
                }
                fflush(nullptr);
                _exit(std::min(g_nFailures, 100));
            });
            bPast = !Get("past").empty();
            const uint32_t nLast = bSecond ? 2 : 1;
            On([&] {
                Disk::Arm(Disk::Do::Fail, nAt - 5, EIO);
                HostSaves t;
                (void)Begin(&t);
            });
            On([&] {
                HostSaves t;
                CHECK(Begin(&t));
                CHECK(Get("Save/Maira.d2s") == C(nLast, "Maira", 0x5F000000) && Get(kStashFile) == S(4 + (int)nLast));
                CHECK(List("private", "Aside").empty());
            });
        }
        CHECK(bPast);
    }
}

// Only the pair that lay there last is a base: an older one was put there by the player, and stays.
void TestRestored() {
    NewPhone();
    PutHost();
    On([] {
        HostSaves t;
        CHECK(Begin(&t));
        CHECK(t.Frame({T(0, Host(1), S(5))}) == 1 && OnDiskNow(&t, 0, 1) && OwnDone(&t));
        CHECK(t.Frame({T(0, Host(2), S(6))}) == 2 && OnDiskNow(&t, 0, 2) && OwnDone(&t));
        Disk::FailAllFrom("Save/", EIO);
        CHECK(t.Frame({T(0, Host(3), S(7))}) == 3 && Until([&] { return t.StateOf(0).eState == SaveState::WriteFailed; }));
        fflush(nullptr);
        _exit(std::min(g_nFailures, 100));
    });
    Put("Save/Maira.d2s", Host(1));
    Put(kStashFile, S(5));
    On([] {
        CHECK(FinishFrameFile(Path("Save"), false) == Recovered::SetAside);
        CHECK(Get("Save/Maira.d2s") == Host(1) && Get(kStashFile) == S(5) && List("private", "Aside").size() == 1);
    });
}

// A guest confirmed the last save, and the connection broke before they heard so: every later hosting still tells them.
void TestNotHeard() {
    const auto Load = [] { return FrameFile::Load(Path("private/WifiFrame.d2pframe"), "").tFrame; };
    const auto Answer = [](HostSaves* pt, int nSecret, uint32_t nWritten) {
        std::array<uint8_t, 32> aKey{};
        Packed tPacked;
        const std::array<uint8_t, 16> aId = SecretOf(nSecret).aId;
        return !pt->FindKey(aId, &aKey) || aKey != SecretOf(nSecret).aKey ? std::string("unknown")
               : pt->Kept(aId, nWritten, &tPacked) == Keeps::Nothing      ? "nothing"
               : tPacked.pa                                               ? "bundle"
                                                                          : "later";
    };
    for (const bool bKill : {false, true}) {
        NewPhone();
        PutHost();
        On([&] {
            HostSaves t;
            CHECK(Begin(&t));
            for (int i = 1; i <= 5; i++) {
                Join(&t, i, i == 1 ? "Bram" : "Cara");
            }
            t.Leaves(4);  // before the first save, as 5 at the end
            CHECK(Until([&] { return Load().aDone.size() == 1; }));
            CHECK(t.Frame({HostTaken(1), T(1, C(1), S(3), false), T(2, C(1, "Cara"), S(3), false), T(3, C(1, "Cara"), S(3), false)}) == 1);
            CHECK(OnDiskNow(&t, 1, 1) && OwnDone(&t));
            for (int i = 1; i <= 2; i++) {
                CHECK(t.ToSend(i).pa != nullptr);
                t.Confirmed(i, 1);
                CHECK(Until([&] { return t.AllConfirmed(i); }));
            }
            CHECK(Load().aDone.size() == 3 && Load().aKept.size() == 1);
            // The second one plays on, and has a save again.
            CHECK(t.Frame({HostTaken(2), T(2, C(2, "Cara"), S(3), false)}) == 2 && OnDiskNow(&t, 2, 2) && OwnDone(&t));
            CHECK(Load().aDone.size() == 2 && Load().aKept.size() == 2);
            t.Leaves(3);
            CHECK(DeleteUndelivered(SecretOf(3).aId, "") && Load().aDone.size() == 2);  // that one was never confirmed
            CHECK(!t.AllConfirmed(3) && Answer(&t, 3, 0) == "unknown" && Answer(&t, 4, 0) == "nothing");
            if (bKill) {
                fflush(nullptr);
                _exit(std::min(g_nFailures, 100));
            }
        });
        for (const uint64_t nHosting : {1, 2}) {
            On([&] {
                HostSaves t;
                CHECK(Begin(&t, kHosting + nHosting));
                CHECK(Answer(&t, 1, 1) == "nothing" && Answer(&t, 2, 1) == "bundle" && Answer(&t, 3, 1) == "unknown");
                CHECK(Answer(&t, 4, 0) == "nothing" && Answer(&t, 5, 0) == (bKill ? "unknown" : "nothing"));
                CHECK(t.Frame({HostTaken(3)}) == 1 && OnDiskNow(&t, 0, 1) && OwnDone(&t));
            });
        }
    }

    // The guest's side of that answer.
    NewPhone();
    PutGuest();
    On([] {
        GuestSaves t;
        Joined(&t);
        CHECK(t.Arrived(Returned(1, C(1), StashKind::Whole, S(4))) == SaveState::Written);
    });
    On([] {
        Collecting c;
        c.t.AllConfirmed(c.nWritten);
        std::vector<NoteInfo> a;
        CHECK(c.nWritten == 1 && AllNotes(&a) && a.empty() && List("private", "WifiNote").empty());
    });

    // It is forgotten after as long as a save, also without a game.
    for (const uint32_t nDays : {29, 30}) {
        NewPhone();
        PutHost();
        FrameFile::Frame tFrame;
        tFrame.aDone.resize(1);
        tFrame.aDone[0].tCollect = SecretOf(1);
        tFrame.aDone[0].tAge = {(uint32_t)(nDays * kDay - 60), 0, time(nullptr) - 60};
        Bytes a;
        CHECK(FrameFile::Build(tFrame, "", &a));
        Put("private/WifiFrame.d2pframe", a);
        On([&] {
            CHECK(FinishFrameFile(Path("Save"), false) == Recovered::Nothing && ListUndelivered().empty());
            CHECK(Load().aDone.size() == (nDays < 30 ? 1u : 0u) && List("private", "WifiFrame").size() == (nDays < 30 ? 1u : 0u));
        });
    }
}

// Killed at each step of a save, a new start that names its number to the host, and then the power goes: what was named is there.
void TestNamedStays() {
    const std::string sNamed = g_sBase + "/named";
    int nNamed = 0;
    for (const StashKind eStash : {StashKind::Same, StashKind::Whole}) {
        bool bKilled = true;
        for (int nAt = 0; bKilled && g_nFailures < 5; nAt++) {
            for (const Disk::Do eCut : {Disk::Do::Power, Disk::Do::PowerNames}) {
                NewPhone();
                PutGuest();
                Disk::Remove(sNamed);
                setenv("D2_INSTALL_DIR", g_sRoot.c_str(), 1);
                On([] {
                    GuestSaves t;
                    Joined(&t);
                });
                bKilled = Disk::RunAndKill(Disk::Do::Nothing, 0, [&] {
                    std::vector<NoteInfo> a;
                    Secret tSecret;
                    uint32_t n;
                    Print tCharacter, tStash;
                    GuestSaves t;
                    CHECK(AllNotes(&a) && t.Open(a[0].nId, &tSecret, &n, &tCharacter, &tStash));
                    Disk::Arm(Disk::Do::KillAfter, nAt);
                    return t.Arrived(Returned(1, C(1), eStash, eStash == StashKind::Whole ? S(4) : S(3))) == SaveState::Written ? 0 : 1;
                });
                CHECK(Disk::RunAndCut([&] {
                    std::vector<NoteInfo> a;
                    Secret tSecret;
                    uint32_t n = 0;
                    Print tCharacter, tStash;
                    GuestSaves t;
                    if (AllNotes(&a) && a.size() == 1 && t.Open(a[0].nId, &tSecret, &n, &tCharacter, &tStash)) {
                        Disk::Put(sNamed, std::to_string(n));
                    }
                    return 0;
                }, eCut, bKilled));
                const bool bOne = Disk::Get(sNamed) == "1";
                nNamed += bOne;
                CHECK(!Disk::Get(sNamed).empty());
                On([&] {
                    CHECK(StashFile::Recover(StashFile::Lock(Path("Save"), ""), StashFile::Kind::Softcore).MayLoad());
                    CHECK(!bOne || (Get("Save/Bram.d2s") == C(1) && (eStash == StashKind::Same || Get(kStashFile) == S(4))));
                });
            }
        }
    }
    CHECK(nNamed > 10);
}

// Somebody else has the seat before the leaver's last save is on the disk: each gets their own, with the seat of their own note.
void TestSeats() {
    NewPhone();
    PutHost();
    On([] {
        HostSaves t;
        CHECK(Begin(&t));
        const auto JoinAs = [&](const char* szName, int nSecret) {
            const Bundle tZero = Zero(C(0, szName), S(3));
            Owner tOwner;
            Verdict e;
            CHECK(t.Check(tZero, &tOwner, &e));
            t.Joined(1, tOwner, tZero, SecretOf(nSecret));
        };
        JoinAs("Bram", 1);
        Disk::Arm(Disk::Do::FailOn, 0);
        CHECK(t.Frame({HostTaken(1), T(1, C(1), S(4))}) == 1);
        t.Leaves(1);
        CHECK(Until([&] { return t.IsFull(); }));
        JoinAs("Cara", 2);
        CHECK(!t.ToSend(1).pa && t.StateOf(1).eState == SaveState::None && t.StateOf(1).nNumber == 0 && t.AllConfirmed(1));
        Disk::Arm(Disk::Do::Nothing, -1);
        CHECK(t.Frame({HostTaken(2), T(1, C(2, "Cara"), S(3), false)}) == 2 && OnDiskNow(&t, 1, 2));
        Packed tPacked;
        CHECK(t.Kept(SecretOf(1).aId, 0, &tPacked) == Keeps::Bundle);
        const Bundle tLeft = Opened(tPacked), tNew = Opened(t.ToSend(1));
        CHECK(tLeft.nSeat == 1 && tLeft.nNumber == 1 && tLeft.aCharacter == C(1) && tLeft.aStash == S(4));
        CHECK(tNew.nSeat == 1 && tNew.nNumber == 2 && tNew.aCharacter == C(2, "Cara") && tNew.eStash == StashKind::Same);
        t.Confirmed(1, 2);  // Cara's, not Bram's
        CHECK(Until([&] { return t.AllConfirmed(1); }) && t.Kept(SecretOf(1).aId, 0, &tPacked) == Keeps::Bundle);
    });
}

// Whoever left keeps no stash here.
void TestRejoins() {
    NewPhone();
    PutHost();
    On([] {
        HostSaves t;
        CHECK(Begin(&t));
        const size_t nBefore = mallinfo2().uordblks + mallinfo2().hblkhd;
        for (int i = 0; i < 60; i++) {
            Bundle tZero;
            tZero.aCharacter = C(0);
            tZero.eStash = StashKind::Whole;
            tZero.aStash = Bytes(kMostStash, (uint8_t)i);
            t.Joined(1 + i % 3, {"Bram", 1, 0x5F000001}, tZero, SecretOf(i));
            t.Leaves(1 + i % 3);
        }
        CHECK(mallinfo2().uordblks + mallinfo2().hblkhd < nBefore + 10 * kMostStash);
        for (uint32_t n = 1; n <= 20; n++) {  // nor those whose last save still waits for them
            Bundle tZero = Zero(C(0), Bytes(kMostStash, (uint8_t)n));
            tZero.tStash = tZero.tBaseStash = P(tZero.aStash);
            t.Joined(1, {"Bram", 1, 0x5F000001}, tZero, SecretOf(100 + (int)n));
            CHECK(t.Frame({HostTaken(n), T(1, C(n), S(3), false)}) == n && OnDiskNow(&t, 1, n) && OwnDone(&t));
            t.Leaves(1);
        }
        CHECK(ListUndelivered().size() == 20 && mallinfo2().uordblks + mallinfo2().hblkhd < nBefore + 10 * kMostStash);
    });
}

// So much is kept that one more player could make every save too large: nobody new, and those who play are saved.
void TestCrowd() {
    const Bytes aLarge = [] {  // one that packs to nearly the most
        StashFile::Stash s;
        s.nTables = g_nTables;
        Made::Item t = Made::At("ear ", 0, 0, 0);
        t.sName = "Item";
        const Bytes aItem = t.Write();
        s.aPages[0].push_back({{'e', 'a', 'r', ' '}, 1, 1, 0, 0, aItem});
        Bytes a;
        CHECK(StashFile::Build(s, "", StashFile::Kind::Softcore, &a));
        return a;
    }();
    for (const bool bBytes : {false, true}) {
        for (const bool bMany : {false, true}) {
            if (bBytes && !bMany) {
                continue;  // 60 MB each time
            }
            NewPhone();
            PutHost();
            std::vector<FrameFile::Kept> a;
            FrameFile::Kept tOne = KeptOf(1, C(1), aLarge);
            if (bBytes) {  // of a later D2Pocket, so nobody looks into them
                Bytes aPacked(kMostPacked - 32, 7);
                memcpy(aPacked.data(), tOne.pPacked->data(), kBundleHead);
                aPacked[4] = 1;
                const Print tSum = PrintOf(aPacked.data(), aPacked.size());
                aPacked.insert(aPacked.end(), tSum.begin(), tSum.end());
                Bundle tBundle;
                CHECK(Unpack(aPacked.data(), aPacked.size(), &tBundle) == Reading::Newer);
                tOne.pPacked = std::make_shared<const Bytes>(aPacked);
            }
            const int nMost = bBytes ? (int)(FrameFile::kMostBytes / kMostPacked) : (int)kMostKeptSaves;
            for (int i = 0; i < nMost - (bMany ? 3 : 12); i++) {
                a.push_back(tOne);
                a.back().tCollect.aId[0] = (uint8_t)(i >> 8);
                a.back().tCollect.aId[1] = (uint8_t)i;
            }
            PutKept(a);
            On([&] {
                HostSaves t;
                CHECK(Begin(&t));
                const Bundle tZero = Zero(C(0), S(3));
                Owner tOwner;
                Verdict e;
                CHECK(t.Check(tZero, &tOwner, &e) == !bMany && e == (bMany ? Verdict::HostIsFull : Verdict::Welcome));
                CHECK(t.Frame({HostTaken(1)}) == 1 && OnDiskNow(&t, 0, 1) && OwnDone(&t) && !t.IsFull());
            });
        }
    }
}

// Safe, but only in the stash's pending file, and the next frame is there too: nothing goes aside, also before that file is finished.
void TestPending() {
    int nPending = 0;
    bool bPast = false;
    for (int nAt = 5; !bPast && nAt < 200 && g_nFailures < 5; nAt++) {
        NewPhone();
        PutHost();
        On([&] {
            HostSaves t;
            CHECK(Begin(&t));
            Disk::Arm(Disk::Do::FailAll, nAt, EIO);
            const auto Tried = [&](uint32_t n) {
                return Until([&] {
                    const SaveInfo i = t.StateOf(0);
                    return i.nOnDisk == n && (i.eState == SaveState::Written || i.eState == SaveState::WriteFailed);
                });
            };
            CHECK(t.Frame({T(0, Host(1), S(5))}) == 1 && Tried(1));
            if (Disk::The().nSteps <= nAt) {
                Put("past", B("1"));
            }
            Disk::FailAllFrom("Save/", EIO);
            CHECK(t.Frame({T(0, Host(2), S(6))}) == 2 && Tried(2));
            fflush(nullptr);
            _exit(std::min(g_nFailures, 100));
        });
        nPending += !List("Save", "Pending").empty();
        bPast = !Get("past").empty();
        On([] {
            CHECK(FinishFrameFile(Path("Save"), false) != Recovered::SetAside);
            HostSaves t;
            CHECK(Begin(&t));
            CHECK(Get("Save/Maira.d2s") == Host(2) && Get(kStashFile) == S(6) && List("private", "Aside").empty());
        });
    }
    CHECK(nPending > 3 && bPast);
}

// The Save folder takes nothing for 34 frames, with the first one in the stash's pending file. Then killed, or there is room again.
void TestLongFull() {
    for (const bool bKill : {true, false}) {
        int nDone = 0;
        for (int nAt = 5; nAt < 25 && !nDone; nAt++) {
            NewPhone();
            PutHost();
            On([&] {
                HostSaves t;
                CHECK(Begin(&t));
                Join(&t, 1);
                Disk::Arm(Disk::Do::Fail, nAt, ENOSPC);
                const auto Tried = [&](uint32_t n) {
                    return Until([&] {
                        const SaveInfo i = t.StateOf(0);
                        return (i.nOnDisk == n && (i.eState == SaveState::Written || i.eState == SaveState::NoSpace)) || i.eState == SaveState::HostIsFull;
                    });
                };
                CHECK(t.Frame({T(0, Host(1), S(5)), T(1, C(1), S(4))}) == 1 && Tried(1));
                if (List("Save", "Pending").empty() || t.StateOf(0).eState == SaveState::Written) {
                    _exit(std::min(g_nFailures, 100));
                }
                Disk::FailPart("Save", ENOSPC);
                for (uint32_t n = 2; n <= 34; n++) {
                    CHECK(t.Frame({T(0, Host(n), S(5 + (int)n % 3)), T(1, C(n), S(n % 5 + 1))}) == n && Tried(n));
                }
                CHECK(t.IsFull() && t.StateOf(1).eState == SaveState::HostIsFull && t.StateOf(1).nOnDisk == t.StateOf(0).nOnDisk);
                if (!bKill) {  // a confirmed save goes out of the file, and that write doesn't make the held back one look all right
                    std::atomic<int> nQuiet{0}, nSave{0};
                    Disk::BeforeStep([&](const std::string& s) {
                        if (s.find("Save") != std::string::npos) {
                            nSave++;
                            nQuiet += !t.IsFull();
                        }
                    });
                    CHECK(t.ToSend(1).pa != nullptr);
                    t.Confirmed(1, t.StateOf(1).nOnDisk);
                    const auto Kept = [] { return FrameFile::Parse(Get("private/WifiFrame.d2pframe"), "").tFrame.aKept; };
                    CHECK(Until([&] {
                        const auto a = Kept();
                        return std::none_of(a.begin(), a.end(), [](const auto& e) { return !e.bOwn; });
                    }, 25));
                    const int nBefore = nSave;
                    CHECK(Until([&] { return nSave > nBefore; }, 25) && nQuiet == 0 && t.IsFull());
                    Disk::BeforeStep(nullptr);
                }
                Put("done", B("1"));
                fflush(nullptr);
                if (bKill) {
                    _exit(std::min(g_nFailures, 100));
                }
                Disk::Arm(Disk::Do::Nothing, -1);  // and nothing else: it goes on by itself
                CHECK(Until([&] { return t.StateOf(0).eState == SaveState::Written; }, 25) && t.StateOf(1).nOnDisk == 34 && !t.IsFull());
                CHECK(Get("Save/Maira.d2s") == Host(34) && Get(kStashFile) == S(5 + 34 % 3) && Opened(t.ToSend(1)).aCharacter == C(34));
            });
            nDone += !Get("done").empty();
        }
        CHECK(nDone == 1);
        On([&] {
            HostSaves t;
            CHECK(Begin(&t) && List("private", "Aside").empty());
            Packed tPacked;
            CHECK(t.Kept(SecretOf(1).aId, 0, &tPacked) == Keeps::Bundle);
            const uint32_t n = tPacked.nNumber;
            CHECK(n > 20 && (bKill || n == 34) && Get("Save/Maira.d2s") == Host(n) && Get(kStashFile) == S(5 + (int)n % 3) && Opened(tPacked).aCharacter == C(n));
        });
    }
}

// Frame 1's own pair still waits, and frame 2 may or may not be in the file: writing the pair now would mark frame 2's as done.
void TestOwnWhileUncertain() {
    NewPhone();
    PutHost();
    On([] {
        HostSaves t;
        CHECK(Begin(&t));
        Join(&t, 1);
        Disk::FailPart("Save", EIO);
        CHECK(t.Frame({T(0, Host(1), S(5)), T(1, C(1), S(4))}) == 1);
        CHECK(Until([&] { return t.StateOf(0).eState == SaveState::WriteFailed && t.StateOf(0).nOnDisk == 1; }));
        CHECK(Opened(t.ToSend(1)).nNumber == 1);
        t.Failed(1, 1, SaveState::NoSpace);
        Disk::Arm(Disk::Do::Fail, 4, EIO);
        CHECK(t.Frame({T(0, Host(2), S(6)), T(1, C(2), S(5))}) == 2 && Until([&] { return t.IsFull(); }));
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
        CHECK(Get("Save/Maira.d2s") == Host(0) && Get(kStashFile) == S(4) && !t.ToSend(1).pa);
        fflush(nullptr);
        _exit(std::min(g_nFailures, 100));
    });
    On([] {
        HostSaves t;
        Packed tPacked;
        CHECK(Begin(&t) && t.Kept(SecretOf(1).aId, 0, &tPacked) == Keeps::Bundle);
        CHECK(Get("Save/Maira.d2s") == Host(tPacked.nNumber) && Get(kStashFile) == S(4 + (int)tPacked.nNumber) && tPacked.nNumber == 2);
    });
}

// Frame 1 fails while frame 2 waits already: frame 2 is the one that is saved.
void TestOlderFails() {
    NewPhone();
    PutHost();
    On([] {
        HostSaves t;
        CHECK(Begin(&t));
        Join(&t, 1);
        bool bNext = false;
        Disk::Arm(Disk::Do::Fail, 0, EIO);
        Disk::BeforeStep([&](const std::string&) {  // at the first step of frame 1, which then fails
            if (!std::exchange(bNext, true)) {
                CHECK(t.Frame({T(0, Host(2), S(6)), T(1, C(2), S(5))}) == 2);
                CHECK(t.HasNewer({"Bram", (uint32_t)C(0)[0x28], 0x5F000001}));
            }
        });
        CHECK(t.Frame({T(0, Host(1), S(5)), T(1, C(1), S(4))}) == 1);
        CHECK(Until([&] { return t.StateOf(1).nOnDisk == 2 && t.StateOf(0).eState == SaveState::Written; }, 25));
        CHECK(Get("Save/Maira.d2s") == Host(2) && Get(kStashFile) == S(6));
        Disk::BeforeStep(nullptr);
        const Bundle tBundle = Opened(t.ToSend(1));
        CHECK(tBundle.nNumber == 2 && tBundle.aCharacter == C(2) && tBundle.aStash == S(5));
    });
}

// Frame 2 comes with another stash while frame 1 is being written: the host's own pair of frame 1 still has the stash of frame 1.
void TestOwnPair() {
    NewPhone();
    PutHost();
    On([] {
        HostSaves t;
        CHECK(Begin(&t));
        bool bNext = false;
        int nLooked = 0;
        Disk::Arm(Disk::Do::Nothing, -1);
        Disk::BeforeStep([&](const std::string& s) {
            if (!std::exchange(bNext, true)) {
                CHECK(t.Frame({T(0, Host(2), S(6))}) == 2);
            } else if (t.StateOf(0).nWritten == 1 && s.find("WifiFrame") != std::string::npos && !nLooked++) {  // the first step of frame 2
                CHECK(Get("Save/Maira.d2s") == Host(1) && Get(kStashFile) == S(5));
            }
        });
        CHECK(t.Frame({T(0, Host(1), S(5))}) == 1 && OnDiskNow(&t, 0, 2) && OwnDone(&t) && nLooked > 0);
        Disk::BeforeStep(nullptr);
    });
}

// The copies of the stash alone, each marked as finished.
int StashCopies(const std::string& sName, const Bytes& aStash) {
    int n = 0;
    for (const std::string& s : List("Save backup", sName + " Wi-Fi")) {
        const std::string sCopy = "Save backup/" + s;
        n += Get(sCopy + "/SharedStash-Softcore.d2pstash") == aStash && Get(sCopy + "/" + sName + ".d2s").empty() && !Get(sCopy + "/keep.txt").empty();
    }
    return n;
}

// The list of bases is full, and something else has changed the character, or deleted it and changed the stash: what lies there is
// copied, and saving goes on for all. While there is no room for the copy, nothing is replaced.
void Foreign(bool bGone) {
    NewPhone();
    PutHost();
    On([&] {
        HostSaves t;
        CHECK(Begin(&t));
        Join(&t, 1);
        Disk::FailPart("Maira.d2s", EIO);
        uint32_t n = 0;
        while (n < 40 && !t.IsFull()) {
            n++;
            CHECK(t.Frame({T(0, Host(n), S(5 + (int)n % 3)), T(1, C(n), S(n % 5 + 1))}) == n);
            CHECK(Until([&] { return (t.StateOf(0).nOnDisk == n && t.StateOf(0).eState != SaveState::Building) || t.IsFull(); }, 20));
        }
        CHECK(n > 20 && t.IsFull());
        if (bGone) {
            std::atomic<int> nTries{0};
            Disk::FailPart("Save backup", ENOSPC);
            Disk::BeforeStep([&](const std::string& s) { nTries += s.find("Save backup") != std::string::npos; });
            Put("Save/Maira.d2s", {});
            Put(kStashFile, S(9));
            const bool bTried = Until([&] { return nTries > 0; }, 25);
            std::this_thread::sleep_for(std::chrono::milliseconds(50));
            CHECK(bTried && Get("Save/Maira.d2s").empty() && Get(kStashFile) == S(9) && StashCopies("Maira", S(9)) == 0 && t.IsFull());
            Disk::BeforeStep(nullptr);
        } else {
            Put("Save/Maira.d2s", Host(90));
        }
        Disk::Arm(Disk::Do::Nothing, -1);
        CHECK(Until([&] { return t.StateOf(1).nOnDisk == n && t.StateOf(0).eState == SaveState::Written && !t.IsFull(); }, 25));
        CHECK(Get("Save/Maira.d2s") == Host(n));
        int nCopies = 0;
        for (const std::string& s : List("Save backup", "Maira Wi-Fi")) {
            nCopies += Get("Save backup/" + s + "/Maira.d2s") == Host(90);
        }
        CHECK(bGone ? StashCopies("Maira", S(9)) == 1 : nCopies == 1);
        t.End();
        CHECK(PhoneSetup::OpenSaves(Path("Save"), "").IsWhole() && PhoneSetup::KeptSaves(Path("Save")) == std::vector<std::string>{"+Maira"});
    });
}
void TestForeign() { Foreign(false); }
void TestForeignGone() { Foreign(true); }

// No save gets as far as the pending file, so nothing is set aside. The copy in "Save backup" is told all the same.
void TestForeignAlone() {
    NewPhone();
    PutHost();
    On([&] {
        HostSaves t;
        CHECK(Begin(&t));
        Disk::FailPart("SharedStash-Pending", EIO);
        const auto Copied = [] {
            const std::vector<std::string> as = List("Save backup", "Maira Wi-Fi");
            return std::any_of(as.begin(), as.end(), [](const std::string& s) { return Get("Save backup/" + s + "/Maira.d2s") == Host(90); });
        };
        for (uint32_t n = 1; n < 60 && !Copied(); n++) {
            Put("Save/Maira.d2s", Host(90));
            CHECK(t.Frame({T(0, Host(n), S(5 + (int)n % 3))}) == n && Until([&] { return t.StateOf(0).eState > SaveState::Written; }, 20));
        }
        CHECK(Copied());
        t.End();
        Disk::Arm(Disk::Do::Nothing, -1);
        CHECK(List("Save", "SharedStash-Aside").empty() && List("Save", "SharedStash-Changed").empty());
        CHECK(PhoneSetup::OpenSaves(Path("Save"), "").IsWhole() && PhoneSetup::KeptSaves(Path("Save")) == std::vector<std::string>{"+Maira"});
    });
}

// The character was deleted before its save was collected: the stash that goes is copied by itself, and that copy stays. Without room
// for it, or if the stash can't be read, nothing is replaced.
void TestDeleted() {
    enum What { Copied, NoRoom, NoMark, NotSynced, Unreadable, NoStash, StashAtHome };
    for (const What eWhat : {Copied, NoRoom, NoMark, NotSynced, Unreadable, NoStash, StashAtHome}) {
        NewPhone();
        PutGuest();
        On([&] {
            GuestSaves t;
            if (eWhat != StashAtHome) {
                Joined(&t);
                return;
            }
            Bundle tZero;
            Verdict e;
            std::string sWhy;
            CHECK(t.Begin("Bram", false, &tZero, &e, &sWhy) && t.MakeNote(GameOfMaira(), kHosting, kSeat, SecretOf(3)));
        });
        const Bytes aStash = eWhat == NoStash ? Bytes() : S(9);
        Put("Save/Bram.d2s", {});
        Put(kStashFile, aStash);
        const bool bAlong = eWhat != StashAtHome;
        const Bundle tKept = Returned(1, C(1), bAlong ? StashKind::Whole : StashKind::None, S(4));
        On([&] {
            const size_t nCopies = Copies();
            Collecting c;
            Disk::Arm(Disk::Do::Nothing, -1);
            CHECK(c.t.Weigh(tKept, kHosting + 1).eWhat == Collected::AskCharacter);
            if (eWhat == NoRoom || eWhat == NoMark || eWhat == NotSynced) {
                if (eWhat == NotSynced) {  // the last step: the copy and its mark are written, but maybe not for good
                    Disk::BeforeStep([](const std::string& s) { s == "sync Save backup" ? Disk::FailPart(s, EIO) : (void)0; });
                } else {
                    Disk::FailPart(eWhat == NoRoom ? "Save backup" : "keep.txt", ENOSPC);
                }
                CHECK(c.t.Decide(Choice::Take).eWhat == Collected::Failed);
                CHECK(Get("Save/Bram.d2s").empty() && Get(kStashFile) == aStash && StashCopies("Bram", aStash) == 0);
                CHECK(Copies() == nCopies + (eWhat == NotSynced));  // that disk can't promise a deletion either: a rest without its mark stays
                Disk::BeforeStep(nullptr);
                Disk::Arm(Disk::Do::Nothing, -1);
            } else if (eWhat == Unreadable) {
                const std::string sStash = Path(kStashFile);
                CHECK(truncate(sStash.c_str(), 9 << 20) == 0);
                CHECK(c.t.Decide(Choice::Take).eWhat == Collected::Failed);
                struct stat tStat;
                CHECK(stat(sStash.c_str(), &tStat) == 0 && tStat.st_size == 9 << 20 && Get("Save/Bram.d2s").empty() && Copies() == nCopies);
                Put(kStashFile, aStash);
            }
            CHECK(c.t.Decide(Choice::Take).eWhat == Collected::Delivered);
            CHECK(Get("Save/Bram.d2s") == C(1) && Get(kStashFile) == (bAlong ? S(4) : aStash));
            CHECK(StashCopies("Bram", aStash) == (eWhat == NoStash ? 0 : 1));
            CHECK(eWhat != NotSynced || Copies() == nCopies + 1);  // until the next copy
        });
        if (eWhat != Copied) {
            continue;
        }
        const std::string sBegun = "Save backup/Bram Wi-Fi 2001-01-01 000000";  // ended before its mark: nothing was replaced then
        CHECK(mkdir(Path(sBegun).c_str(), 0755) == 0);
        Put(sBegun + "/SharedStash-Softcore.d2pstash", S(8));
        for (int i = 0; i < 5; i++) {
            On([] {
                GuestSaves t;
                Bundle tZero;
                Verdict e;
                std::string sWhy;
                CHECK(t.Begin("Bram", true, &tZero, &e, &sWhy));
            });
        }
        CHECK(StashCopies("Bram", aStash) == 1 && Copies() == 4 && Get(sBegun + "/SharedStash-Softcore.d2pstash").empty());
    }
}

// The answer about a save comes after the next one was sent: it says nothing about that one.
void TestLateFailure() {
    NewPhone();
    PutHost();
    On([] {
        HostSaves t;
        CHECK(Begin(&t));
        Join(&t, 1);
        for (uint32_t n = 1; n <= 2; n++) {
            CHECK(t.Frame({HostTaken(n), T(1, C(n), S(3), false)}) == n && OnDiskNow(&t, 1, n) && OwnDone(&t) && t.ToSend(1).nNumber == n);
        }
        t.Failed(1, 1, SaveState::WriteFailed);
        CHECK(t.StateOf(1).eState == SaveState::Sent);
        t.Failed(1, 2, SaveState::WriteFailed);
        CHECK(t.StateOf(1).eState == SaveState::WriteFailed);
    });
}

// Frames that come while the ones before are still being written, and an end at any step, also after a failure: the host's two files and
// what is kept for the guest are of one frame.
void TestOverlap() {
    std::set<int> aFound;
    for (int n = 0; n < 48 && g_nFailures < 5; n++) {
        NewPhone();
        PutHost();
        (void)Disk::RunAndKill(Disk::Do::Nothing, -1, [&] {
            alarm(60);
            setenv("D2_INSTALL_DIR", g_sRoot.c_str(), 1);
            HostSaves t;
            CHECK(Begin(&t));
            Join(&t, 1);
            Disk::Arm(n % 2 ? Disk::Do::Fail : Disk::kKills[n / 2 % 6], n / 2 % 60, EIO);
            if (n % 2) {
                Disk::The().eThen = Disk::kKills[n / 2 % 6];
                Disk::The().nThen = n / 2 % 60 + 1 + n % 23;
            }
            for (uint32_t i = 1; i <= 8; i++) {
                CHECK(t.Frame({T(0, Host(i), S(4 + (int)i)), T(1, C(i), S(3 + (int)i))}) == i);
                std::this_thread::sleep_for(std::chrono::microseconds(n * 37 % 700));
            }
            (void)Until([&] { return t.StateOf(0).nOnDisk == 8; }, 12);
            return 0;
        });
        int nNow = -1;
        On([&] {
            HostSaves t;
            CHECK(Begin(&t));
            for (int i = 0; i <= 8; i++) {
                nNow = Get("Save/Maira.d2s") == Host((uint32_t)i) ? i : nNow;
            }
            Packed tPacked;
            const Keeps e = t.Kept(SecretOf(1).aId, 0, &tPacked);
            const bool b = nNow >= 0 && Get(kStashFile) == S(4 + nNow) && List("private", "Aside").empty() &&
                           (nNow ? e == Keeps::Bundle && (int)tPacked.nNumber == nNow : e != Keeps::Bundle);
            if (!b) {
                printf("round %d: the host has %d, for the guest there is %u\n", n, nNow, tPacked.nNumber);
            }
            CHECK(b);
        });
        for (int i = 0; i <= 8; i++) {
            if (Get("Save/Maira.d2s") == Host((uint32_t)i)) {
                aFound.insert(i);
            }
        }
    }
    CHECK(aFound.size() > 3);
}

// Kept saves that are over stay over; what is deleted; and the files of another game than the hosted one.
void TestFilePage() {
    NewPhone();
    PutHost();
    PutKept({KeptOf(6, C(3), S(3), 3)});
    On([] {
        (void)FinishFrameFile(Path("Save"), false);  // what is over goes once a day, and this was today's
        PutKept({KeptOf(6, C(3), S(3), 30)});
        const std::lock_guard<std::recursive_mutex> tHold(Disk::The().tLock);  // so it is still there when it is asked for
        HostSaves t;
        CHECK(Begin(&t));
        t.KeepLonger();
        Packed tPacked;
        CHECK(t.Kept(SecretOf(6).aId, 0, &tPacked) != Keeps::Bundle);
    });

    NewPhone();
    PutHost();
    On([] {
        HostSaves t;
        CHECK(Begin(&t));
        Join(&t, 1);
        CHECK(t.Frame({HostTaken(1), T(1, C(1), S(4))}) == 1 && OnDiskNow(&t, 1, 1) && OwnDone(&t));
        CHECK(!DeleteUndelivered(SecretOf(1).aId, "") && t.StateOf(1).eState == SaveState::OnHost);  // still playing
        Packed tPacked;
        Disk::Arm(Disk::Do::FailOn, 0);
        CHECK(t.Frame({HostTaken(2), T(1, C(2), S(5))}) == 2);
        t.Leaves(1);
        CHECK(Until([&] { return t.IsFull(); }));
        CHECK(ListUndelivered().size() == 1 && !DeleteUndelivered(SecretOf(1).aId, ""));  // the newer one isn't in the file yet
        Disk::Arm(Disk::Do::Nothing, -1);
        CHECK(t.Frame({HostTaken(3)}) == 3 && OnDiskNow(&t, 0, 3) && OwnDone(&t));
        CHECK(t.Kept(SecretOf(1).aId, 0, &tPacked) == Keeps::Bundle && tPacked.nNumber == 2);
        // The disk is slow: whoever deletes waits, the list doesn't.
        bool bDeleted = false;
        std::atomic<int> nListed{-1};
        std::thread tDeletes, tLists;
        {
            const std::lock_guard<std::recursive_mutex> tHold(Disk::The().tLock);
            tDeletes = std::thread([&] { bDeleted = DeleteUndelivered(SecretOf(1).aId, ""); });
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
            tLists = std::thread([&] { nListed = (int)ListUndelivered().size(); });
            CHECK(Until([&] { return nListed == 0; }, 5));
        }
        tDeletes.join();
        tLists.join();
        CHECK(bDeleted && t.Kept(SecretOf(1).aId, 0, &tPacked) == Keeps::Later);  // never that all is confirmed
    });

    // An error from before says nothing about this try.
    NewPhone();
    PutHost();
    PutKept({KeptOf(6, C(3), S(3))});
    On([] {
        HostSaves t;
        CHECK(Begin(&t));
        Disk::Arm(Disk::Do::FailOn, 0);
        CHECK(t.Frame({HostTaken(1)}) == 1 && Until([&] { return t.IsFull(); }));
        CHECK(!DeleteUndelivered(SecretOf(6).aId, "") && ListUndelivered().size() == 1);
        Disk::Arm(Disk::Do::Nothing, -1);
        CHECK(DeleteUndelivered(SecretOf(6).aId, "") && ListUndelivered().empty() && !t.IsFull());
    });

    // A leaver's newest save is being written: no older one goes out meanwhile.
    NewPhone();
    PutHost();
    On([] {
        HostSaves t;
        CHECK(Begin(&t));
        Join(&t, 1);
        CHECK(t.Frame({HostTaken(1), T(1, C(1), S(4))}) == 1 && OnDiskNow(&t, 1, 1) && OwnDone(&t));
        Packed tPacked;
        {
            const std::lock_guard<std::recursive_mutex> tHold(Disk::The().tLock);
            Disk::Arm(Disk::Do::Nothing, -1);
            CHECK(t.Frame({HostTaken(2), T(1, C(2), S(5))}) == 2);
            t.Leaves(1);
            CHECK(t.Kept(SecretOf(1).aId, 0, &tPacked) == Keeps::Later);
            const time_t tNow = time(nullptr);
            CHECK(!DeleteUndelivered(SecretOf(1).aId, "") && time(nullptr) - tNow < 5);
        }
        CHECK(OnDiskNow(&t, 1, 2) && t.Kept(SecretOf(1).aId, 0, &tPacked) == Keeps::Bundle && tPacked.nNumber == 2);
    });

    // Without a game, on a full disk: the last one takes the file with it.
    NewPhone();
    PutKept({KeptOf(6, C(3), S(3))});
    On([] {
        Disk::Arm(Disk::Do::FailOn, 0);
        CHECK(DeleteUndelivered(SecretOf(6).aId, "") && List("private", "WifiFrame").empty());
    });

    // A mod's own pair is finished while Diablo II is hosted, and not while another program has its characters.
    NewPhone();
    PutHost();
    for (const char* sz : {"Mods", "Mods/modx", "Mods/modx/Save"}) {
        mkdir(Path(sz).c_str(), 0755);
    }
    Put("Mods/modx/Save/Maira.d2s", Host(0));
    FrameFile::Kept tOwn = KeptOf(0, Host(1), Bytes());
    tOwn.bOwn = true;
    tOwn.tOwner = {"Maira", (uint32_t)Host(0)[0x28], 0x5F000000};
    tOwn.tCollect = {};
    tOwn.aBase = {{P(Host(0)), Print{}}};
    PutKept({tOwn}, "modx");
    const int nFd = open(Path("Mods/modx/Save/SharedStash.lock").c_str(), O_RDWR | O_CREAT, 0644);
    CHECK(nFd >= 0 && flock(nFd, LOCK_EX | LOCK_NB) == 0);
    On([] {
        CHECK(FinishFrameFile(Path("Mods/modx/Save"), false) == Recovered::NoSpace && Get("Mods/modx/Save/Maira.d2s") == Host(0));
    });
    flock(nFd, LOCK_UN);
    close(nFd);
    On([] {
        HostSaves t;
        CHECK(Begin(&t));
        CHECK(FinishFrameFile(Path("Mods/modx/Save"), false) == Recovered::Finished && Get("Mods/modx/Save/Maira.d2s") == Host(1));
    });
}

// The next start and Collect look for a character by the name in it. The file's may differ in upper and lower case only.
void TestFileName() {
    NewPhone();
    Put(kStashFile, S(3));
    Put("Save/bram.d2s", C(0));
    Put("Save/Olga.d2s", C(0));
    On([] {
        Bundle tOwn;
        Verdict e;
        std::string sWhy;
        HostSaves tHost;
        CHECK(!tHost.Begin(kHosting, "Olga", true, &tOwn, &e, &sWhy) && e == Verdict::BadSave);
        GuestSaves tGuest;
        CHECK(!tGuest.Begin("Olga", true, &tOwn, &e, &sWhy) && e == Verdict::BadSave);
        CHECK(tHost.Begin(kHosting, "bram", true, &tOwn, &e, &sWhy) && tHost.Frame({T(0, C(1), S(4))}) == 1 && OwnDone(&tHost));
        CHECK(Get("Save/bram.d2s") == C(1) && List("Save", ".d2s").size() == 2);
        tHost.End();
        CHECK(tGuest.Begin("bram", true, &tOwn, &e, &sWhy) && tGuest.MakeNote(GameOfMaira(), kHosting, kSeat, SecretOf(3)));
    });
    Put("Save/bram.d2s", C(50));  // played alone since
    On([] {
        std::vector<NoteInfo> a;
        Secret tSecret;
        uint32_t nWritten;
        Print tCharacter, tStash;
        GuestSaves t;
        CHECK(AllNotes(&a) && a.size() == 1 && t.Open(a[0].nId, &tSecret, &nWritten, &tCharacter, &tStash) && tCharacter == P(C(50)));
        CHECK(t.Weigh(Returned(1, C(2), StashKind::Same, S(4)), 0).eWhat == Collected::AskCharacter);
        CHECK(t.Decide(Choice::Take).eWhat == Collected::Delivered && Get("Save/bram.d2s") == C(2) && List("Save", ".d2s").size() == 2);
        const auto as = List("Save backup", "Bram Wi-Fi");
        CHECK(std::any_of(as.begin(), as.end(), [](const std::string& s) { return Get("Save backup/" + s + "/Bram.d2s") == C(50); }));
    });
}

void TestHostChecks() {
    NewPhone();
    PutHost();
    On([] {
        HostSaves t;
        CHECK(Begin(&t));
        const auto Is = [&](const Bundle& tZero) {
            Owner tOwner;
            Verdict e = Verdict::Silent;
            CHECK(t.Check(tZero, &tOwner, &e) == (e == Verdict::Welcome));
            return e;
        };
        Who tWho;
        CHECK(Is(Zero(C(0), S(3))) == Verdict::Welcome && Is(Zero(C(0), Bytes())) == Verdict::Welcome);
        tWho.nStatusOn = 0x04;
        CHECK(Is(Zero(Character(tWho), Bytes())) == Verdict::Hardcore);
        Bundle tBad = Zero(C(0), S(3));
        tBad.aStash[tBad.aStash.size() / 2] ^= 1;
        CHECK(Is(tBad) == Verdict::BadStash);
        tBad = Zero(C(0), S(3));
        tBad.aCharacter[100] ^= 1;
        CHECK(Is(tBad) == Verdict::BadSave);
        tBad = Zero(C(0), S(3));
        tBad.nNumber = 1;
        CHECK(Is(tBad) == Verdict::BadSave);
        tBad = Zero(C(0), S(3));
        tBad.eStash = StashKind::Same;
        CHECK(Is(tBad) == Verdict::BadStash);
    });
}

// Whoever plays, or whose newer save can't be written yet, gets no older one.
void TestGive() {
    NewPhone();
    PutHost();
    On([] {
        HostSaves t;
        CHECK(Begin(&t));
        Join(&t, 1);
        CHECK(t.Frame({HostTaken(1), T(1, C(1), S(4))}) == 1 && OnDiskNow(&t, 1, 1) && OwnDone(&t));
        Packed tPacked;
        const auto Later = [&] { return t.Kept(SecretOf(1).aId, 0, &tPacked) == Keeps::Later && !tPacked.pa; };
        CHECK(Later());  // still in the world
        Disk::Arm(Disk::Do::FailOn, 0, ENOSPC);
        CHECK(t.Frame({HostTaken(2), T(1, C(2), S(5))}) == 2 && Until([&] { return t.IsFull(); }));
        CHECK(Later());
        t.Leaves(1);
        CHECK(Later() && t.HasNewer({"Bram", (uint32_t)C(0)[0x28], 0x5F000001}));
        Disk::Arm(Disk::Do::Nothing, -1);
        CHECK(OnDiskNow(&t, 1, 2) && Until([&] { return t.Kept(SecretOf(1).aId, 0, &tPacked) == Keeps::Bundle; }));
        CHECK(tPacked.nNumber == 2 && Opened(tPacked).aCharacter == C(2) && Opened(tPacked).aStash == S(5));
    });
    // Nor does anything go out while it isn't known what lies in the file.
    int nUnsure = 0;
    for (int nAt = 0; nAt < 5; nAt++) {
        NewPhone();
        PutHost();
        PutKept({KeptOf(1, C(1), S(3)), KeptOf(2, C(2), S(3))});
        On([&] {
            HostSaves t;
            Packed tPacked;
            CHECK(Begin(&t) && t.Kept(SecretOf(1).aId, 0, &tPacked) == Keeps::Bundle);
            Disk::Arm(Disk::Do::Fail, nAt, EIO);
            CHECK(t.Kept(SecretOf(2).aId, 1, &tPacked) == Keeps::Later && Until([&] { return t.IsFull(); }));
            const bool bGone = FrameFile::Parse(Get("private/WifiFrame.d2pframe"), "").tFrame.aKept.size() == 1;
            tPacked = {};
            CHECK(t.Kept(SecretOf(1).aId, 0, &tPacked) == (bGone ? Keeps::Later : Keeps::Bundle) && bGone == !tPacked.pa);
            Put("unsure", bGone ? B("1") : Bytes());
        });
        nUnsure += !Get("unsure").empty();
    }
    CHECK(nUnsure == 1);
    // A host that ends with a full disk: what is in the file is then the newest there is.
    NewPhone();
    PutHost();
    On([] {
        HostSaves t;
        CHECK(Begin(&t));
        Join(&t, 1);
        CHECK(t.Frame({HostTaken(1), T(1, C(1), S(4))}) == 1 && OnDiskNow(&t, 1, 1) && OwnDone(&t));
        Disk::Arm(Disk::Do::FailOn, 0, ENOSPC);
        CHECK(t.Frame({HostTaken(2), T(1, C(2), S(5))}) == 2 && Until([&] { return t.IsFull(); }));
        fflush(nullptr);
        _exit(std::min(g_nFailures, 100));
    });
    On([] {
        HostSaves t;
        Packed tPacked;
        CHECK(Begin(&t, kHosting + 1) && t.Kept(SecretOf(1).aId, 0, &tPacked) == Keeps::Bundle && tPacked.nNumber == 1);
    });
}

// Hardcore, and dead in the game: that comes home and stays so, and nobody plays on with it.
void TestDead() {
    const auto Is = [](const std::string& sName, uint32_t nMade, bool bDead, uint32_t nGold) {
        Who t;
        t.sName = sName;
        t.nMade = nMade;
        t.nGold = nGold;
        t.nStatusOn = bDead ? 0x0C : 0x04;
        return Character(t);
    };
    const auto Bram = [&](bool bDead, uint32_t nGold) { return Is("Bram", 0x5F000001, bDead, nGold); };
    const auto Enters = [](const Bytes& a) {
        GuestSaves t;
        Bundle tZero;
        Verdict e;
        std::string sWhy;
        Put("Save/Bram.d2s", a);
        const bool b = t.Begin("Bram", false, &tZero, &e, &sWhy);
        CHECK(b || (e == Verdict::BadSave && sWhy == "A dead character can't play." && tZero.aCharacter.empty()));
        return b;
    };
    const auto PutNote = [&] {
        NewPhone();
        Put("Save/Bram.d2s", Bram(false, 0));
        On([&] {
            GuestSaves t;
            Bundle tZero;
            Verdict e;
            std::string sWhy;
            Game tGame = GameOfMaira();
            tGame.bHardcore = true;
            CHECK(t.Begin("Bram", false, &tZero, &e, &sWhy) && t.MakeNote(tGame, kHosting, kSeat, SecretOf(3)));
            CHECK(t.Arrived(Returned(1, Bram(false, 1), StashKind::None, Bytes())) == SaveState::Written);
        });
    };
    // While playing.
    PutNote();
    On([&] {
        CHECK(!Enters(Bram(true, 1)) && Enters(Bram(false, 1)));
        Collecting c;
        CHECK(c.t.Weigh(Returned(2, Bram(true, 2), StashKind::None, Bytes()), 0).eWhat == Collected::Delivered);
        CHECK(Get("Save/Bram.d2s") == Bram(true, 2));
    });
    // Fetched later, also once more when it lies here dead already, and when another dead one does.
    On([&] {
        std::vector<NoteInfo> a;
        Secret tSecret;
        uint32_t nWritten;
        Print tCharacter, tStash;
        GuestSaves t;
        CHECK(AllNotes(&a) && a.size() == 1 && t.Open(a[0].nId, &tSecret, &nWritten, &tCharacter, &tStash) && nWritten == 2);
        CHECK(t.Weigh(Returned(2, Bram(true, 2), StashKind::None, Bytes()), 0).eWhat == Collected::Delivered);
        CHECK(t.Weigh(Returned(3, Bram(true, 3), StashKind::None, Bytes()), 0).eWhat == Collected::Delivered);
        CHECK(Get("Save/Bram.d2s") == Bram(true, 3));
    });
    On([&] {
        Put("Save/Bram.d2s", Bram(true, 50));
        std::vector<NoteInfo> a;
        Secret tSecret;
        uint32_t nWritten;
        Print tCharacter, tStash;
        GuestSaves t;
        CHECK(AllNotes(&a) && a.size() == 1 && t.Open(a[0].nId, &tSecret, &nWritten, &tCharacter, &tStash));
        CHECK(t.Weigh(Returned(4, Bram(true, 4), StashKind::None, Bytes()), 0).eWhat == Collected::Delivered && Get("Save/Bram.d2s") == Bram(true, 4));
        t.AllConfirmed(4);
        CHECK(AllNotes(&a) && a.empty());
    });
    // In the running game, frame after frame; and all else is checked as ever.
    PutNote();
    On([&] {
        std::filesystem::remove_all(Path("private"));
        mkdir(Path("private").c_str(), 0755);
        GuestSaves t;
        Bundle tZero;
        Verdict e;
        std::string sWhy;
        Game tGame = GameOfMaira();
        tGame.bHardcore = true;
        CHECK(t.Begin("Bram", false, &tZero, &e, &sWhy) && t.MakeNote(tGame, kHosting, kSeat, SecretOf(3)));
        Who tOther;
        tOther.nStatusOn = 0x0C;
        tOther.nSeed = 0x01020304;
        CHECK(t.Arrived(Returned(1, Character(tOther), StashKind::None, Bytes())) == SaveState::Refused);
        tOther = Who();
        tOther.nStatusOn = 0x0C;
        tOther.nLevel = 1;
        CHECK(t.Arrived(Returned(1, Character(tOther), StashKind::None, Bytes())) == SaveState::Refused);
        CHECK(t.Arrived(Returned(1, Is("Cara", 0x5F000001, true, 1), StashKind::None, Bytes())) == SaveState::Refused);
        CHECK(t.Arrived(Returned(1, Is("Bram", 0x5F000002, true, 1), StashKind::None, Bytes())) == SaveState::Refused);
        CHECK(t.Arrived(Returned(1, Bram(true, 1), StashKind::None, Bytes())) == SaveState::Written);
        CHECK(t.Arrived(Returned(2, Bram(true, 2), StashKind::None, Bytes())) == SaveState::Written && Get("Save/Bram.d2s") == Bram(true, 2));
    });
    // The host: its own death is saved, it hosts no more with that one, and nobody dead comes in.
    NewPhone();
    Put("Save/Maira.d2s", Is("Maira", 0x5F000000, false, 0));
    Bundle tOwn;
    Verdict e;
    std::string sWhy;
    On([&] {
        HostSaves t;
        CHECK(t.Begin(kHosting, "Maira", false, &tOwn, &e, &sWhy));
        Owner tOwner;
        CHECK(t.Check(Zero(Bram(false, 0), Bytes()), &tOwner, &e) && e == Verdict::Welcome);
        CHECK(!t.Check(Zero(Bram(true, 0), Bytes()), &tOwner, &e) && e == Verdict::BadSave);
        CHECK(t.Frame({T(0, Is("Maira", 0x5F000000, true, 1), Bytes())}) == 1 && OwnDone(&t));
        CHECK(Get("Save/Maira.d2s") == Is("Maira", 0x5F000000, true, 1));
    });
    On([&] {
        HostSaves t;
        CHECK(!t.Begin(kHosting + 1, "Maira", false, &tOwn, &e, &sWhy) && e == Verdict::BadSave && sWhy == "A dead character can't play.");
        CHECK(Get("Save/Maira.d2s") == Is("Maira", 0x5F000000, true, 1));
    });
}

// ---- hardcore: death is final ----

const char kHardcoreStash[] = "Save/SharedStash-Hardcore.d2pstash";
Bytes Hard(bool bDead, uint32_t nGold, uint32_t nMade = 0x5F000001) {
    Who t;
    t.nMade = nMade;
    t.nGold = nGold;
    t.nStatusOn = bDead ? 0x0C : 0x04;
    return Character(t);
}
Bytes HardStash(int nItems) { return S(nItems, 0, 0, 0, StashFile::Kind::Hardcore); }

void JoinedHard(GuestSaves* pt, bool bStash) {
    Bundle tZero;
    Verdict e;
    std::string sWhy;
    Game tGame = GameOfMaira();
    tGame.bHardcore = true;
    CHECK(pt->Begin("Bram", bStash, &tZero, &e, &sWhy) && pt->MakeNote(tGame, kHosting, kSeat, SecretOf(3)));
    const uint8_t aOpen[] = {0x4F, 0x00, 0x01, 0x00, 0x00, 0x01, 0x00};
    CHECK(pt->BeforeSending(aOpen, sizeof(aOpen)));
}
bool OpenOnly(GuestSaves* pt, uint32_t* pnWritten) {
    std::vector<NoteInfo> a;
    Secret tSecret;
    Print tCharacter, tStash;
    return AllNotes(&a) && a.size() == 1 && pt->Open(a[0].nId, &tSecret, pnWritten, &tCharacter, &tStash);
}
size_t CopiesWith(const std::string& sFile, const Bytes& a) {
    size_t n = 0;
    for (const std::string& s : List("Save backup", "Bram Wi-Fi")) {
        n += Get("Save backup/" + s + "/" + sFile) == a;
    }
    return n;
}

// Every state at home, against a living and a dead one that waits. Only the stash is ever asked about, and what is dead stays so.
void TestDeathIsFinal() {
    enum Home { AsNoted, Changed, Dead, Gone, kHomes };
    for (int eHome = AsNoted; eHome < kHomes; eHome++) {
        for (const bool bComesDead : {false, true}) {
            if (eHome != Dead && !bComesDead) {
                continue;  // nobody died: TestCollectRows
            }
            for (const StashKind eStash : {StashKind::Whole, StashKind::Same, StashKind::None}) {
                for (const bool bStashChanged : {false, true}) {
                    for (const Choice eChoice : {Choice::NotNow, Choice::Drop, Choice::Take}) {
                        const bool bAlong = eStash != StashKind::None, bAsks = eStash == StashKind::Whole && bStashChanged;
                        NewPhone();
                        Put("Save/Bram.d2s", Hard(false, 0));
                        Put(kHardcoreStash, HardStash(3));
                        On([&] {
                            GuestSaves t;
                            JoinedHard(&t, bAlong);
                            CHECK(t.Arrived(Returned(1, Hard(false, 1), bAlong ? StashKind::Whole : StashKind::None, HardStash(4))) == SaveState::Written);
                        });
                        const Bytes aHome = eHome == AsNoted ? Hard(false, 1) : eHome == Gone ? Bytes() : Hard(eHome == Dead, 50);
                        Put("Save/Bram.d2s", aHome);
                        if (bStashChanged) {
                            Put(kHardcoreStash, HardStash(9));
                        }
                        const Bytes aStash = Get(kHardcoreStash), aComes = Hard(bComesDead, 2), aLeft = bComesDead ? aComes : aHome;
                        {
                            const int nItems = 5;
                            const Bundle tKept = Returned(2, aComes, eStash, HardStash(eStash == StashKind::Whole ? nItems : 4));
                            const size_t nCopies = Copies(), nAside = bComesDead && eHome != AsNoted;
                            On([&] {
                                GuestSaves t;
                                uint32_t nWritten;
                                CHECK(OpenOnly(&t, &nWritten) && nWritten == 1);
                                Collected c = t.Weigh(tKept, kHosting + 1);
                                CHECK(c.bDied && c.sWhy.empty());
                                CHECK(c.eWhat == (bAsks ? Collected::AskStash : bComesDead || eStash == StashKind::Whole ? Collected::Delivered : Collected::Dropped));
                                CHECK(Get("Save/Bram.d2s") == aLeft && Copies() == nCopies + nAside);
                                CHECK(!nAside || CopiesWith(eHome == Gone ? "SharedStash-Hardcore.d2pstash" : "Bram.d2s", eHome == Gone ? aStash : aHome) >= 1);
                                if (!bAsks) {
                                    const auto eWhat = c.eWhat;
                                    c = t.Weigh(tKept, kHosting + 1);  // the host hasn't heard, and gives it again
                                    CHECK(c.bDied && c.eWhat == eWhat && Get("Save/Bram.d2s") == aLeft && Copies() == nCopies + nAside);
                                    t.AllConfirmed(2);
                                    return;
                                }
                                CHECK(c.bStash && c.bMayDrop && Get(kHardcoreStash) == aStash);
                                c = t.Weigh(tKept, kHosting + 1);  // once more: nothing is written or kept twice
                                CHECK(c.bDied && c.eWhat == Collected::AskStash && Copies() == nCopies + nAside);
                                c = t.Decide(eChoice);
                                CHECK(c.bDied && c.eWhat == (eChoice == Choice::Take ? Collected::Delivered : eChoice == Choice::Drop ? Collected::Dropped : Collected::NotNow));
                                if (eChoice != Choice::NotNow) {
                                    t.AllConfirmed(2);
                                }
                            });
                            CHECK(Get("Save/Bram.d2s") == aLeft);
                            CHECK(Get(kHardcoreStash) == (eStash == StashKind::Whole && (!bAsks || eChoice == Choice::Take) ? HardStash(nItems) : aStash));
                            CHECK(!bAsks || eChoice != Choice::Take || CopiesWith("SharedStash-Hardcore.d2pstash", aStash) >= 1);
                            On([&] {
                                std::vector<NoteInfo> a;
                                CHECK(AllNotes(&a) && a.size() == (bAsks && eChoice == Choice::NotNow ? 1u : 0u));
                            });
                        }
                    }
                }
            }
        }
    }
    // What went from the stash to the living one is nowhere where it can be used.
    NewPhone();
    Put("Save/Bram.d2s", Hard(false, 0));
    Put(kHardcoreStash, HardStash(3));
    On([] {
        GuestSaves t;
        JoinedHard(&t, true);
    });
    Put("Save/Bram.d2s", Hard(true, 50));
    On([] {
        GuestSaves t;
        uint32_t nWritten;
        CHECK(OpenOnly(&t, &nWritten) && t.Weigh(Returned(1, Hard(false, 1), StashKind::Whole, HardStash(1)), 0).eWhat == Collected::Delivered);
        CHECK(Get("Save/Bram.d2s") == Hard(true, 50) && Get(kHardcoreStash) == HardStash(1));
    });
    // Another one of the same name that died is not this one: asked as ever.
    NewPhone();
    Put("Save/Bram.d2s", Hard(false, 0));
    On([] {
        GuestSaves t;
        JoinedHard(&t, false);
    });
    Put("Save/Bram.d2s", Hard(true, 50, 0x5F000009));
    On([] {
        GuestSaves t;
        uint32_t nWritten;
        CHECK(OpenOnly(&t, &nWritten));
        const Collected c = t.Weigh(Returned(1, Hard(false, 1), StashKind::None, Bytes()), 0);
        CHECK(c.eWhat == Collected::AskCharacter && !c.bDied && Get("Save/Bram.d2s") == Hard(true, 50, 0x5F000009));
    });
    // Softcore: having died once is nothing.
    const auto Soft = [](uint32_t nGold) {
        Who t;
        t.nGold = nGold;
        t.nStatusOn = 0x08;
        return Character(t);
    };
    NewPhone();
    PutGuest();
    On([&] {
        GuestSaves t;
        Joined(&t);
        Put("Save/Bram.d2s", Soft(50));
        const Collected c = t.Weigh(Returned(1, Soft(1), StashKind::Same, S(3)), 0);
        CHECK(c.eWhat == Collected::AskCharacter && !c.bDied && Get("Save/Bram.d2s") == Soft(50));
    });
    // In the running game: nobody comes back to life.
    NewPhone();
    Put("Save/Bram.d2s", Hard(false, 0));
    On([] {
        GuestSaves t;
        JoinedHard(&t, false);
        CHECK(t.Arrived(Returned(1, Hard(true, 1), StashKind::None, Bytes())) == SaveState::Written);
        CHECK(t.Arrived(Returned(2, Hard(false, 2), StashKind::None, Bytes())) == SaveState::Refused && Get("Save/Bram.d2s") == Hard(true, 1));
        CHECK(t.Arrived(Returned(3, Hard(true, 3), StashKind::None, Bytes())) == SaveState::Written);
    });
}

// Killed at each step while the dead one is written and the stash is still to be asked about: the question comes again, and all is there.
void TestDeathKilled() {
    for (const bool bChanged : {false, true}) {
        for (const Disk::Do eDo : {Disk::Do::KillBefore, Disk::Do::KillAfter, Disk::Do::Power}) {
            bool bKilled = true;
            int nAt = 0;
            for (; bKilled && g_nFailures < 5; nAt++) {
                NewPhone();
                Put("Save/Bram.d2s", Hard(false, 0));
                Put(kHardcoreStash, HardStash(3));
                On([] {
                    GuestSaves t;
                    JoinedHard(&t, true);
                });
                const Bytes aHome = Hard(false, bChanged ? 50 : 0);
                Put("Save/Bram.d2s", aHome);
                Put(kHardcoreStash, HardStash(9));
                const Bundle tKept = Returned(1, Hard(true, 1), StashKind::Whole, HardStash(5));
                setenv("D2_INSTALL_DIR", g_sRoot.c_str(), 1);
                bKilled = Disk::RunAndKill(Disk::Do::Nothing, 0, [&] {
                    GuestSaves t;
                    uint32_t nWritten;
                    CHECK(OpenOnly(&t, &nWritten));
                    Disk::Arm(eDo, nAt);
                    return t.Weigh(tKept, 0).eWhat == Collected::AskStash ? 0 : 1;
                });
                On([&] {
                    const Bytes aNow = Get("Save/Bram.d2s");
                    CHECK((aNow == Hard(true, 1) || (bKilled && aNow == aHome)) && Get(kHardcoreStash) == HardStash(9));
                    GuestSaves t;
                    uint32_t nWritten = 9;
                    CHECK(OpenOnly(&t, &nWritten) && nWritten == 0);
                    CHECK(t.Weigh(tKept, 0).eWhat == Collected::AskStash && Get("Save/Bram.d2s") == Hard(true, 1) && Get(kHardcoreStash) == HardStash(9));
                    CHECK(!bChanged || CopiesWith("Bram.d2s", aHome) >= 1);
                    CHECK(t.Decide(Choice::Take).eWhat == Collected::Delivered && Get(kHardcoreStash) == HardStash(5));
                    CHECK(CopiesWith("SharedStash-Hardcore.d2pstash", HardStash(9)) >= 1);
                });
            }
            CHECK(nAt > 3);
        }
    }
    // Each step fails once: said, and the next try does it.
    for (const bool bChanged : {false, true}) {
        bool bFailed = true;
        for (int nAt = 0; bFailed && g_nFailures < 5; nAt++) {
            NewPhone();
            Put("Save/Bram.d2s", Hard(false, 0));
            Put(kHardcoreStash, HardStash(3));
            On([] {
                GuestSaves t;
                JoinedHard(&t, true);
            });
            const Bytes aHome = Hard(false, bChanged ? 50 : 0);
            Put("Save/Bram.d2s", aHome);
            Put(kHardcoreStash, HardStash(9));
            const Bundle tKept = Returned(1, Hard(true, 1), StashKind::Whole, HardStash(5));
            const std::string sMark = g_sBase + "/failed";
            Disk::Remove(sMark);
            On([&] {
                GuestSaves t;
                uint32_t nWritten;
                CHECK(OpenOnly(&t, &nWritten));
                Disk::Arm(Disk::Do::Fail, nAt);
                const Collected c = t.Weigh(tKept, 0);
                Disk::Arm(Disk::Do::Nothing, -1);
                CHECK((c.eWhat == Collected::Failed && !c.sWhy.empty()) || (c.eWhat == Collected::AskStash && Get("Save/Bram.d2s") == Hard(true, 1)));
                CHECK(Get(kHardcoreStash) == HardStash(9));
                if (c.eWhat == Collected::Failed) {
                    Disk::Put(sMark, "1");
                }
                CHECK(t.Weigh(tKept, 0).eWhat == Collected::AskStash && Get("Save/Bram.d2s") == Hard(true, 1));
                CHECK(!bChanged || CopiesWith("Bram.d2s", aHome) >= 1);
            });
            bFailed = !Disk::Get(sMark).empty() || nAt < 40;
        }
    }
}

// Filled with things until it has just this size. The stash in the tables has 15 x 15 places.
Bytes Filled(Made::Save s, size_t nBytes) {
    const auto Thing = [](size_t nAt, int nProperties, size_t nName) {
        Made::Item t = Made::At("cha ", 4, (int)nAt % 15, (int)nAt / 15);
        t.aQuality = {{1, 1}, {1, 11}};
        t.aLists[0].clear();
        for (int i = 0; i < nProperties; i++) {
            t.aLists[0].push_back({204, {1}, i << 6 | 1});
        }
        if (nName) {
            t.nFlags |= 0x1000000;
            t.sName = std::string(nName, 'a');
        }
        return t;
    };
    s.aItems.clear();
    const size_t nFull = Thing(0, 40, 0).Write().size();
    while (s.Write().size() + 2 * nFull < nBytes) {
        s.aItems.push_back(Thing(s.aItems.size(), 40, 0));
    }
    s.aItems.push_back(Thing(s.aItems.size(), (int)(20 * (nBytes - s.Write().size()) / nFull), 0));  // half of what is left
    const size_t nRest = s.Write().size();
    for (int nProperties = 0; nProperties < 45; nProperties++) {
        for (size_t nName = 2; nName < 16; nName++) {
            const Made::Item t = Thing(s.aItems.size(), nProperties, nName);
            if (nRest + t.Write().size() == nBytes) {
                s.aItems.push_back(t);
                return s.Write();
            }
        }
    }
    CHECK(false);
    return {};
}

// Joining and hosting leave room for what is picked up in the game; a save that comes back may be larger.
void TestTooMuch() {
    Made::Files aFiles = Made::MakeTables();
    aFiles["inventory.bin"][4 + 12 * 0xF0 + 0x10] = aFiles["inventory.bin"][4 + 12 * 0xF0 + 0x11] = 15;
    std::string sNone;
    const auto pBefore = std::exchange(g_pTables, Win32Posix::Check::ItemTables::Load(Made::ReadFrom(aFiles), &sNone));
    CHECK(g_pTables != nullptr);
    const auto Sized = [](size_t n, const std::string& sName, uint32_t nMade, uint8_t nStatus) {
        Made::Save s;
        memset(&s.aHeader[0x14], 0, 16);
        memcpy(&s.aHeader[0x14], sName.c_str(), sName.size());
        Made::Put(&s.aHeader, 0x2C, nMade, 4);
        s.aHeader[0x24] |= nStatus;
        return Filled(s, n);
    };
    for (const size_t nBytes : {kMostToJoin, kMostToJoin + 1}) {
        const bool bFits = nBytes <= kMostToJoin;
        const Bytes aBram = Sized(nBytes, "Bram", 0x5F000001, 0), aMaira = Sized(nBytes, "Maira", 0x5F000000, 0);
        CHECK(aBram.size() == nBytes && aMaira.size() == nBytes);
        NewPhone();
        Put("Save/Bram.d2s", aBram);
        On([&] {
            GuestSaves t;
            Bundle tZero;
            Verdict e;
            std::string sWhy;
            CHECK(t.Begin("Bram", false, &tZero, &e, &sWhy) == bFits && e == (bFits ? Verdict::Welcome : Verdict::BadSave));
            CHECK(bFits || sWhy == "Bram carries too much to join. Sell or drop something, or put it into the shared stash if you have one.");
            CHECK(Get("Save/Bram.d2s") == aBram);
        });
        NewPhone();
        Put("Save/Maira.d2s", aMaira);
        On([&] {
            HostSaves t;
            Bundle tOwn;
            Verdict e;
            std::string sWhy;
            CHECK(t.Begin(kHosting, "Maira", false, &tOwn, &e, &sWhy) == bFits && (bFits || (e == Verdict::BadSave && sWhy.find("too much") != std::string::npos)));
        });
        Put("Save/Maira.d2s", C(0, "Maira", 0x5F000000));
        On([&] {
            HostSaves t;
            Bundle tOwn;
            Verdict e;
            std::string sWhy;
            Owner tOwner;
            CHECK(t.Begin(kHosting, "Maira", false, &tOwn, &e, &sWhy));
            CHECK(t.Check(Zero(aBram, Bytes()), &tOwner, &e) == bFits && e == (bFits ? Verdict::Welcome : Verdict::BadSave));
        });
    }
    NewPhone();
    Put("Save/Bram.d2s", C(0));
    On([&] {
        GuestSaves t;
        Bundle tZero;
        Verdict e;
        std::string sWhy;
        CHECK(t.Begin("Bram", false, &tZero, &e, &sWhy) && t.MakeNote(GameOfMaira(), kHosting, kSeat, SecretOf(3)));
        const Bytes aLarge = Sized(kMostToJoin + 1000, "Bram", 0x5F000001, 0);
        CHECK(t.Arrived(Returned(1, aLarge, StashKind::None, Bytes())) == SaveState::Written && Get("Save/Bram.d2s") == aLarge);
    });
    g_pTables = pBefore;
    // Whoever leaves with too much for a save gets the one before, and the host says so to the end.
    NewPhone();
    PutHost();
    On([] {
        HostSaves t;
        CHECK(Begin(&t));
        Join(&t, 1);
        CHECK(t.Frame({HostTaken(1), T(1, C(1), S(4))}) == 1 && OnDiskNow(&t, 1, 1));
        Taken tLarge = T(1, Bytes(), S(5));
        tLarge.bTooLarge = true;
        CHECK(t.Frame({HostTaken(2), tLarge}) == 2);
        t.Leaves(1);
        CHECK(OwnDone(&t) && !t.AllConfirmed(1) && t.StateOf(1).eState == SaveState::TooLarge && t.StateOf(1).nWritten == 0);
        CHECK(Opened(t.ToSend(1)).aCharacter == C(1));
        t.Confirmed(1, 1);
        CHECK(Until([&] { return t.AllConfirmed(1); }) && t.StateOf(1).eState == SaveState::TooLarge && t.StateOf(1).nWritten == 1);
    });
}

// ---- the guest ----

// The table for collecting. The pair before is number 1, the kept one number 2; each row is run twice.
void TestCollectRows() {
    enum Expect { Written, AskStash, AskCharacter };
    const Bytes aOther = C(50), aOtherStash = S(9), aNew = C(2), aNewStash = S(5);
    for (const StashKind eStash : {StashKind::Whole, StashKind::Same, StashKind::None}) {
        for (const bool bCharacterChanged : {false, true}) {
            for (const bool bStashChanged : {false, true}) {
                if (eStash == StashKind::None && bStashChanged) {
                    continue;  // tested by itself below: the stash stayed at home
                }
                for (const Choice eChoice : {Choice::NotNow, Choice::Drop, Choice::Take}) {
                    NewPhone();
                    PutGuest();
                    const bool bAlong = eStash != StashKind::None;
                    On([&] {
                        GuestSaves t;
                        if (bAlong) {
                            Joined(&t);
                        } else {
                            Bundle tZero;
                            Verdict e;
                            std::string sWhy;
                            CHECK(t.Begin("Bram", false, &tZero, &e, &sWhy) && tZero.eStash == StashKind::None);
                            CHECK(t.MakeNote(GameOfMaira(), kHosting, kSeat, SecretOf(3)));
                        }
                        CHECK(t.Arrived(Returned(1, C(1), bAlong ? StashKind::Whole : StashKind::None, S(4))) == SaveState::Written);
                    });
                    const Bytes aFirst = bAlong ? S(4) : S(3);
                    CHECK(Get("Save/Bram.d2s") == C(1) && Get(kStashFile) == aFirst);
                    if (bCharacterChanged) {
                        Put("Save/Bram.d2s", aOther);
                    }
                    if (bStashChanged) {
                        Put(kStashFile, aOtherStash);
                    }
                    const Bundle tKept = Returned(2, aNew, eStash, eStash == StashKind::Whole ? aNewStash : S(4));
                    const Expect eExpected = bCharacterChanged ? AskCharacter : bStashChanged && eStash == StashKind::Whole ? AskStash : Written;
                    const Bytes aCharacterNow = Get("Save/Bram.d2s"), aStashNow = Get(kStashFile);
                    const size_t nCopies = Copies();
                    On([&] {
                        Collecting c;
                        CHECK(c.nWritten == 1);
                        const Collected t = c.t.Weigh(tKept, kHosting + 1);
                        CHECK(t.eWhat == (eExpected == Written ? Collected::Delivered : eExpected == AskStash ? Collected::AskStash : Collected::AskCharacter));
                        CHECK(t.tNote.sCharacter == "Bram" && t.tNote.sHost == "Maira");
                        if (eExpected != Written) {
                            CHECK(t.bMayDrop && t.bStash == (eStash == StashKind::Whole));
                            CHECK(!c.t.Weigh(tKept, kHosting).bMayDrop);  // still in the same game: not to be dropped
                            CHECK(Get("Save/Bram.d2s") == aCharacterNow && Get(kStashFile) == aStashNow && Copies() == nCopies);
                            const Collected tNow = c.t.Decide(eChoice);
                            CHECK(tNow.eWhat == (eChoice == Choice::Take ? Collected::Delivered : eChoice == Choice::Drop ? Collected::Dropped : Collected::NotNow));
                        }
                    });
                    const bool bTaken = eExpected == Written || eChoice == Choice::Take;
                    const auto Look = [&] {
                        CHECK(Get("Save/Bram.d2s") == (bTaken ? aNew : aCharacterNow));
                        CHECK(Get(kStashFile) == (bTaken && eStash == StashKind::Whole ? aNewStash : aStashNow));
                        CHECK(Copies() == nCopies + (bTaken && eExpected != Written ? 1 : 0));
                        for (const std::string& s : List("Save")) {  // no copy that nobody asked for
                            CHECK(s == "Bram.d2s" || s == "SharedStash-Softcore.d2pstash" || s == "SharedStash.lock" || s == "SharedStash-Seen");
                        }
                    };
                    Look();
                    On([&] {  // again: nothing is asked or changed
                        Collecting c;
                        CHECK(c.nWritten == (bTaken ? 2u : 1u));
                        if (bTaken) {
                            CHECK(c.t.Weigh(tKept, kHosting + 1).eWhat == Collected::Delivered);
                            c.t.AllConfirmed(2);
                            std::vector<NoteInfo> a;
                            CHECK(AllNotes(&a) && a.empty());
                        }
                    });
                    Look();
                    CHECK(List("private", "WifiNote").size() == (bTaken ? 0u : 2u));
                }
            }
        }
    }
}

// 7.4: a bundle that fails is refused whole, and the files stay.
void TestRefused() {
    NewPhone();
    PutGuest();
    On([] {
        GuestSaves t;
        Joined(&t);
        const auto Refuses = [&](const Bundle& tBundle, int nLine) {
            const bool b = t.Arrived(tBundle) == SaveState::Refused && Get("Save/Bram.d2s") == C(0) && Get(kStashFile) == S(3);
            Check(b, __FILE__, nLine, "refused, and nothing changed");
        };
        Bundle tBundle = Returned(1, C(1), StashKind::Whole, S(4));
        tBundle.nHosting++;
        Refuses(tBundle, __LINE__);
        tBundle = Returned(1, C(1), StashKind::Whole, S(4));
        tBundle.nSeat++;
        Refuses(tBundle, __LINE__);
        Refuses(Returned(1, C(1, "Cara"), StashKind::Whole, S(4)), __LINE__);
        Refuses(Returned(1, C(1, "Bram", 0x5F000002), StashKind::Whole, S(4)), __LINE__);
        Who tWho;
        tWho.nStatusOn = 0x04;
        Refuses(Returned(1, Character(tWho), StashKind::Whole, S(4)), __LINE__);
        tWho = Who();
        tWho.nStatusOff = 0x20;
        Refuses(Returned(1, Character(tWho), StashKind::Whole, S(4)), __LINE__);
        tWho = Who();
        tWho.nSeed = 0x01020304;
        Refuses(Returned(1, Character(tWho), StashKind::Whole, S(4)), __LINE__);
        tWho = Who();
        tWho.nLevel = 1;
        Refuses(Returned(1, Character(tWho), StashKind::Whole, S(4)), __LINE__);
        tBundle = Returned(1, C(1), StashKind::Whole, S(4));
        tBundle.aCharacter[100] ^= 1;
        Refuses(tBundle, __LINE__);
        tBundle = Returned(1, C(1), StashKind::Whole, S(4));
        tBundle.aStash[tBundle.aStash.size() / 2] ^= 1;
        Refuses(tBundle, __LINE__);
        tBundle = Returned(1, C(1), StashKind::Whole, S(4));
        tBundle.tStash[0] ^= 1;
        Refuses(tBundle, __LINE__);
        Refuses(Returned(1, C(1), StashKind::None, Bytes()), __LINE__);
        Refuses(Returned(1, C(1), StashKind::Same, S(4)), __LINE__);
        // What this phone gave no command for: page 2, the stacks, the gold.
        Refuses(Returned(1, C(1), StashKind::Whole, S(4, 1)), __LINE__);
        Refuses(Returned(1, C(1), StashKind::Whole, S(4, 0, 1)), __LINE__);
        Refuses(Returned(1, C(1), StashKind::Whole, S(4, 0, 0, 5)), __LINE__);
        const uint8_t aPage2[] = {0x4F, 0x00, 0x01, 0x00, 0x00, 0x01, 0x01}, aStore[] = {0x4F, 0x04, 0x01, 0, 0, 0, 0};
        CHECK(t.BeforeSending(aPage2, sizeof(aPage2)));
        Refuses(Returned(1, C(1), StashKind::Whole, S(4, 1, 1)), __LINE__);
        CHECK(t.BeforeSending(aStore, sizeof(aStore)));
        {
            StashFile::Stash s;
            Bytes aNoItem;
            CHECK(StashFile::Parse(S(4, 1, 1), "", StashFile::Kind::Softcore, &s) == StashFile::State::Whole);
            s.aStacks[0].tCode = {'z', 'z', 'z', ' '};
            CHECK(StashFile::Build(s, "", StashFile::Kind::Softcore, &aNoItem));
            Refuses(Returned(1, C(1), StashKind::Whole, aNoItem), __LINE__);
        }
        CHECK(t.Arrived(Returned(1, C(1), StashKind::Whole, S(4, 1, 1))) == SaveState::Written);
        tWho = Who();
        tWho.nGold = 2;
        tWho.nStatusOn = 0x08;  // died, which may change
        CHECK(t.Arrived(Returned(2, Character(tWho), StashKind::Same, S(4, 1, 1))) == SaveState::Written);
        CHECK(Get("Save/Bram.d2s") == Character(tWho) && Get(kStashFile) == S(4, 1, 1));
        CHECK(t.Arrived(Returned(1, C(1), StashKind::Whole, S(4, 1, 1))) == SaveState::Refused);  // an old one
        CHECK(Get("Save/Bram.d2s") == Character(tWho));
    });
    // The record outlives the app.
    On([] {
        Collecting c;
        CHECK(c.nWritten == 2);
        CHECK(c.t.Weigh(Returned(3, C(3), StashKind::Whole, S(5, 2, 2)), 0).eWhat == Collected::Delivered);
        CHECK(c.t.Weigh(Returned(4, C(4), StashKind::Whole, S(5, 2, 2, 7)), 0).eWhat == Collected::Failed);
        CHECK(Get("Save/Bram.d2s") == C(3));
    });
}

// One write fails, at each step of a save; found by WifiSavesKillTest. Once the guest has said Written, the next one may say Same about
// that stash, also if the note couldn't be finished. Then the same after a new start, by collecting.
void TestOneFailure() {
    int nWritten = 0, nSteps = 0;
    for (int nAt = 0; nAt <= nSteps && g_nFailures < 5; nAt++) {
        for (const bool bRestart : {false, true}) {
            NewPhone();
            PutGuest();
            int anPipe[2], anResult[2] = {0, 0};
            CHECK(pipe(anPipe) == 0);
            On([&] {
                GuestSaves t;
                Joined(&t);
                Disk::Arm(Disk::Do::Fail, nAt, EIO);
                const SaveState e = t.Arrived(Returned(1, C(1), StashKind::Whole, S(4)));
                const int an[2] = {e == SaveState::Written, Disk::The().nSteps};
                Disk::Arm(Disk::Do::Nothing, -1);
                CHECK(write(anPipe[1], an, sizeof(an)) == (ssize_t)sizeof(an));
                if (!bRestart && an[0]) {
                    CHECK(t.Arrived(Returned(2, C(2), StashKind::Same, S(4))) == SaveState::Written);
                } else if (!bRestart) {
                    CHECK(t.Arrived(Returned(2, C(2), StashKind::Whole, S(4))) == SaveState::Written);
                }
            });
            CHECK(read(anPipe[0], anResult, sizeof(anResult)) == (ssize_t)sizeof(anResult));
            close(anPipe[0]);
            close(anPipe[1]);
            nSteps = std::max(nSteps, anResult[1]);
            nWritten += anResult[0];
            if (bRestart) {
                On([&] {
                    Collecting c;
                    CHECK(c.nWritten == 1 || !anResult[0]);
                    const StashKind eStash = anResult[0] ? StashKind::Same : StashKind::Whole;
                    CHECK(c.t.Weigh(Returned(2, C(2), eStash, S(4)), 0).eWhat == Collected::Delivered);
                });
            }
            CHECK(Get("Save/Bram.d2s") == C(2) && Get(kStashFile) == S(4));
        }
    }
    printf("one failure: %d steps, written all the same %d times\n", nSteps, nWritten);
    CHECK(nSteps > 15 && nWritten > 4);
}

// Deleting a note fails at each step: what stays can still be opened, and it goes at the next answer.
void TestNoteStays() {
    for (const Disk::Do eDo : {Disk::Do::Fail, Disk::Do::FailAll}) {
        for (int nAt = 0; nAt < 4; nAt++) {
            NewPhone();
            PutGuest();
            On([&] {
                GuestSaves t;
                Joined(&t);
                CHECK(t.Arrived(Returned(1, C(1), StashKind::Whole, S(4))) == SaveState::Written);
                Disk::Arm(eDo, nAt, EIO);
                t.AllConfirmed(1);
                Disk::Arm(Disk::Do::Nothing, -1);
            });
            const bool bStays = !List("private", ".d2pnote").empty();
            CHECK(!bStays || List("private", ".d2pbase").size() == 1);
            On([&] {
                std::vector<NoteInfo> a;
                CHECK(AllNotes(&a) && a.size() == (bStays ? 1u : 0u));
                if (bStays) {
                    Collecting c;
                    c.t.AllConfirmed(1);
                }
                CHECK(List("private", "WifiNote").empty());
            });
        }
    }
}

void TestNotes() {
    NewPhone();
    PutGuest();
    const uint8_t aOpen[] = {0x4F, 0x00, 0x01, 0x00, 0x00, 0x01, 0x00}, aWalk[] = {0x01, 0, 0, 0, 0};
    On([&] {
        GuestSaves t;
        CHECK(!t.BeforeSending(aOpen, sizeof(aOpen)));  // no note yet
        Joined(&t, false);
        GuestSaves tOther;
        Bundle tZero;
        Verdict e;
        std::string sWhy;
        CHECK(tOther.Begin("Bram", true, &tZero, &e, &sWhy));  // the same app may hold the lock twice
        const Bytes aBefore = Get("private/" + List("private", ".d2pnote")[0]);
        CHECK(t.BeforeSending(aWalk, sizeof(aWalk)) && Get("private/" + List("private", ".d2pnote")[0]) == aBefore);
        std::vector<NoteInfo> a;
        CHECK(AllNotes(&a) && a.size() == 1 && !a[0].bStash && a[0].bRemind);
        Disk::Arm(Disk::Do::FailAll, 0, EIO);
        CHECK(!t.BeforeSending(aOpen, sizeof(aOpen)));
        Disk::Arm(Disk::Do::FailOn, 0);
        CHECK(t.BeforeSending(aOpen, sizeof(aOpen)));  // in place, so also on a full phone
        Disk::Arm(Disk::Do::Nothing, -1);
        CHECK(AllNotes(&a) && a.size() == 1 && a[0].bStash);
        const Bytes aAfter = Get("private/" + List("private", ".d2pnote")[0]);
        CHECK(aAfter != aBefore && t.BeforeSending(aOpen, sizeof(aOpen)) && Get("private/" + List("private", ".d2pnote")[0]) == aAfter);
        CHECK(Notes("another", &a) == NotesState::Read && a.empty());
        CHECK(t.Arrived(Returned(5, C(5), StashKind::Whole, S(4))) == SaveState::Written);
        CHECK(t.Arrived(Returned(6, C(6), StashKind::Whole, S(5))) == SaveState::Written);
        t.AllConfirmed(5);  // said too early: number 6 was written here
        CHECK(AllNotes(&a) && a.size() == 1);
        t.AllConfirmed(6);
        CHECK(AllNotes(&a) && a.empty() && List("private", "WifiNote").empty());
    });
    // A try that failed may lie there all the same, so its note stays too.
    On([] {
        GuestSaves t;
        PutGuest();
        Joined(&t);
        Disk::Arm(Disk::Do::FailOn, 0);
        CHECK(t.Arrived(Returned(1, C(1), StashKind::Whole, S(4))) == SaveState::NoSpace);
        Disk::Arm(Disk::Do::Nothing, -1);
        CHECK(Get("Save/Bram.d2s") == C(0) && Get(kStashFile) == S(3));
        std::vector<NoteInfo> a;
        t.AllConfirmed(0);
        CHECK(AllNotes(&a) && a.size() == 1);
        {  // the file can't be written yet, and another change to the notes doesn't bring it back
            const std::lock_guard<std::recursive_mutex> tHold(OnDisk::OneAtATime());
            DontRemind(a[0].nId);
            CHECK(AllNotes(&a) && !a[0].bRemind);
            t.KeepLonger(a[0].nId);
            CHECK(AllNotes(&a) && !a[0].bRemind);
        }
        CHECK(Until([&] {
            NoteFile::Note tNote;
            NoteFile::Place tPlace;
            int nError;
            return NoteFile::Load(Path("private/" + List("private", ".d2pnote")[0]), &tNote, &tPlace, &nError) == OnDisk::State::Whole && !tNote.bRemind;
        }));
    });
    On([] {
        std::vector<NoteInfo> a;
        CHECK(Notes("sha", &a) == NotesState::NotYet);  // never waits for the disk
        CHECK(AllNotes(&a) && a.size() == 1 && !a[0].bRemind);
    });
    Put("private/" + List("private", ".d2pnote")[0], B("rubbish"));
    On([] {
        std::vector<NoteInfo> a;
        CHECK(Until([&] { return Notes("sha", &a) == NotesState::Unreadable; }) && a.empty());
        CHECK(List("private", ".d2pnote").size() == 1);
    });
}

// Counted in days on which the app was started; the clock is moved in the file, not in the phone.
void TestAges() {
    const auto Note = [](uint32_t nAll, uint32_t nKept) {
        On([&] {
            const std::string s = Path("private/" + List("private", ".d2pnote")[0]);
            NoteFile::Note t;
            NoteFile::Place tPlace;
            int nError;
            CHECK(NoteFile::Load(s, &t, &tPlace, &nError) == OnDisk::State::Whole);
            t.tAge = {(uint32_t)(nAll * kDay), (uint32_t)(nKept * kDay), time(nullptr)};
            CHECK(NoteFile::Write(&tPlace, t) == 0);
        });
    };
    NewPhone();
    PutGuest();
    On([] {
        GuestSaves t;
        Joined(&t);
        CHECK(t.Arrived(Returned(1, C(1), StashKind::Whole, S(4))) == SaveState::Written);
    });
    struct {
        uint32_t nAll, nKept;
        bool bThere, bRemind;
    } const aAges[] = {{29, 29, true, true}, {30, 30, true, false}, {89, 89, true, false}, {89, 1, true, true}, {90, 1, false, false}};
    for (const auto& t : aAges) {
        Note(t.nAll, t.nKept);
        On([&] {
            std::vector<NoteInfo> a;
            CHECK(AllNotes(&a) && a.size() == (t.bThere ? 1u : 0u) && (a.empty() || a[0].bRemind == t.bRemind));
            CHECK(List("private", "WifiNote").size() == (t.bThere ? 2u : 0u));
            if (t.bThere && !t.bRemind) {  // it still collects, and Collect refused for its version starts the 30 days again
                Collecting c;
                CHECK(c.nWritten == 1);
                c.t.KeepLonger(a[0].nId);
                CHECK(AllNotes(&a) && a[0].bRemind);
            }
        });
    }

    for (const uint32_t nDays : {29, 30, 90}) {
        NewPhone();
        PutHost();
        FrameFile::Kept tKept;
        tKept.tOwner = {"Bram", 1, 0x5F000001};
        tKept.sHost = "Maira";
        tKept.tCollect = SecretOf(6);
        tKept.tAge = {(uint32_t)(nDays * kDay), (uint32_t)(nDays * kDay), time(nullptr)};
        Bundle tBundle = Zero(C(3), S(3));
        tBundle.nNumber = 1;
        CHECK(FrameFile::Fill(&tKept, tBundle));
        FrameFile::Frame tFrame;
        tFrame.aKept = {tKept};
        Bytes a;
        CHECK(FrameFile::Build(tFrame, "", &a));
        Put("private/WifiFrame.d2pframe", a);
        On([&] {
            CHECK(ListUndelivered().size() == (nDays < 30 ? 1u : 0u));
            HostSaves t;
            CHECK(Begin(&t));
            t.KeepLonger();
            Packed tPacked;
            CHECK((t.Kept(SecretOf(6).aId, 0, &tPacked) == Keeps::Bundle) == (nDays < 30));
        });
        On([&] {
            const auto t = FrameFile::Load(Path("private/WifiFrame.d2pframe"), "");
            CHECK(t.tFrame.aKept.size() == (nDays < 30 ? 1u : 0u));
            const uint32_t nPassed = t.tFrame.aKept.empty() ? 0 : t.tFrame.aKept[0].tAge.nAll - (uint32_t)(nDays * kDay);  // real seconds: the test may be slow
            CHECK(t.tFrame.aKept.empty() || (nPassed < 100 && t.tFrame.aKept[0].tAge.nKept <= nPassed));
        });
    }
}

// Something else changed the files while the game runs: they stay, and the host keeps the save.
void TestChangedMeanwhile() {
    for (const bool bStash : {false, true}) {
        NewPhone();
        PutGuest();
        On([&] {
            GuestSaves t;
            Joined(&t);
            Put(bStash ? kStashFile : "Save/Bram.d2s", bStash ? S(9) : C(50));
            CHECK(t.Arrived(Returned(1, C(1), StashKind::Whole, S(4))) == SaveState::WriteFailed);
            CHECK(Get("Save/Bram.d2s") == (bStash ? C(0) : C(50)) && Get(kStashFile) == (bStash ? S(9) : S(3)));
        });
    }
}

// Which numbers count as written: the newest one again, also after a try that failed; no older one, and none that isn't what lies there.
void TestNumbers() {
    NewPhone();
    PutGuest();
    On([] {
        GuestSaves t;
        Joined(&t);
        const auto Is = [&](uint32_t nNumber, const Bytes& aCharacter) { return t.Arrived(Returned(nNumber, aCharacter, StashKind::Same, S(3))); };
        CHECK(Is(0, C(0)) == SaveState::Refused && Is(kMostSaveNumber + 1, C(1)) == SaveState::Refused && Get("Save/Bram.d2s") == C(0));
        CHECK(Is(3, C(3)) == SaveState::Written && Is(3, C(3)) == SaveState::Written);
        CHECK(Is(3, C(4)) == SaveState::Refused && Is(2, C(2)) == SaveState::Refused && Get("Save/Bram.d2s") == C(3));
        const auto IsWith = [&](const Bytes& aStash) { return t.Arrived(Returned(3, C(3), StashKind::Whole, aStash)); };
        CHECK(IsWith(S(4)) == SaveState::Refused && IsWith(S(3)) == SaveState::Written && Get(kStashFile) == S(3));
        for (const int nError : {ENOSPC, EIO}) {
            const uint32_t n = nError == EIO ? 5 : 4;
            Disk::Arm(Disk::Do::FailAll, 0, nError);
            CHECK(Is(n, C(n)) == (nError == EIO ? SaveState::WriteFailed : SaveState::NoSpace) && Get("Save/Bram.d2s") == C(n - 1));
            Disk::Arm(Disk::Do::Nothing, -1);
            CHECK(Is(n, C(n)) == SaveState::Written && Get("Save/Bram.d2s") == C(n));
        }
    });
    On([] {
        Collecting c;
        CHECK(c.nWritten == 5);
    });
}

// A note's file has a number of this phone, so no host can name another host's note.
void TestNoteNumbers() {
    NewPhone();
    PutGuest();
    On([] {
        for (int i = 0; i < 2; i++) {
            GuestSaves t;
            Bundle tZero;
            Verdict e;
            std::string sWhy;
            Secret tSecret = SecretOf(1);
            tSecret.aId[15] = (uint8_t)i;  // the first eight bytes are the same
            Game tGame = GameOfMaira();
            tGame.sHost = i ? "Otto" : "Maira";
            CHECK(t.Begin("Bram", true, &tZero, &e, &sWhy) && t.MakeNote(tGame, kHosting + (uint64_t)i, kSeat, tSecret));
        }
        std::vector<NoteInfo> a;
        CHECK(AllNotes(&a) && a.size() == 2 && a[0].sHost != a[1].sHost && List("private", ".d2pbase").size() == 2);
        CHECK(List("private", "0101010101").empty());
    });
}

// Another note can't be read, or the folder can't be listed: the one of this game stays as it is in memory, and commands cost nothing.
void TestOtherNote() {
    const uint8_t aOpen[] = {0x4F, 0x00, 0x01, 0x00, 0x00, 0x01, 0x00};
    int nHit = 0;
    bool bAll = false;
    for (int nAt = 0; !bAll && nAt < 200 && g_nFailures < 5; nAt++) {
        NewPhone();
        PutGuest();
        const std::string sLocked = Path("private/WifiNote-0000000000000099.d2pnote");
        Put("private/WifiNote-0000000000000099.d2pnote", B("locked"));
        chmod(sLocked.c_str(), 0);
        int anPipe[2];
        CHECK(pipe(anPipe) == 0);
        On([&] {
            GuestSaves t;
            Joined(&t);
            Disk::Arm(Disk::Do::Nothing, -1);
            const int nRead = g_nRead;
            for (int i = 0; !nAt && i < 100; i++) {
                CHECK(t.BeforeSending(aOpen, sizeof(aOpen)));
            }
            CHECK(nAt || (Disk::The().nSteps == 0 && g_nRead == nRead));
            Disk::Arm(Disk::Do::Fail, nAt, EIO);
            const bool bWritten = t.Arrived(Returned(1, C(1), StashKind::Whole, S(4))) == SaveState::Written;
            const bool bFailed = Disk::The().nSteps > nAt;
            Disk::Arm(Disk::Do::Nothing, -1);
            CHECK(!GuestSaves().Open(12345, nullptr, nullptr, nullptr, nullptr));  // reads all again, and the file may say less than the memory
            CHECK(!bWritten || t.Arrived(Returned(2, C(2), StashKind::Same, S(4))) == SaveState::Written);
            CHECK(write(anPipe[1], !bFailed ? "2" : bWritten ? "1" : "0", 1) == 1);
        });
        char c = '0';
        close(anPipe[1]);
        CHECK(read(anPipe[0], &c, 1) == 1);
        nHit += c == '1';
        bAll = c == '2';
        close(anPipe[0]);
        chmod(sLocked.c_str(), 0644);
    }
    CHECK(nHit > 2 && bAll);

    // The listing breaks off at each name: no stash of a note is taken for one without a note.
    NewPhone();
    PutGuest();
    On([] {
        GuestSaves t;
        Joined(&t);
    });
    for (int nAt = 1; nAt < 8; nAt++) {
        On([&] {
            std::vector<NoteInfo> a;
            g_nBreaksAt = nAt;
            CHECK(Until([&] { return Notes("sha", &a) != NotesState::NotYet; }));
            g_nBreaksAt = 0;
        });
        CHECK(List("private", ".d2pbase").size() == 1 && List("private", ".d2pnote").size() == 1);
    }
    On([] {  // whatever the order: all but the note was listed
        std::vector<NoteInfo> a;
        g_szBreaksAfter = ".d2pnote";
        CHECK(Until([&] { return Notes("sha", &a) == NotesState::Unreadable; }));
        g_szBreaksAfter = nullptr;
        CHECK(List("private", ".d2pbase").size() == 1);
    });
    On([&] {  // and what is known stays
        GuestSaves t;
        PutGuest();
        Put("private/WifiNote-0000000000000099.d2pnote", B("locked"));
        chmod(Path("private/WifiNote-0000000000000099.d2pnote").c_str(), 0);
        Joined(&t);
        g_nBreaksAt = 1;
        CHECK(!GuestSaves().Open(12345, nullptr, nullptr, nullptr, nullptr));  // reads all again
        CHECK(t.BeforeSending(aOpen, sizeof(aOpen)));
        g_nBreaksAt = 0;
        CHECK(t.Arrived(Returned(1, C(1), StashKind::Whole, S(4))) == SaveState::Written);
    });
}

// The clock was set back: the copy made now is neither the one to go nor mistaken for another one.
void TestCopiesAndClock() {
    NewPhone();
    PutGuest();
    Put(kStashFile, S(20));
    mkdir(Path("Save backup").c_str(), 0755);
    for (const char* sz : {"1", "2", "3"}) {
        const std::string sCopy = std::string("Save backup/Bram Wi-Fi 2099-01-01 00000") + sz;
        mkdir(Path(sCopy).c_str(), 0755);
        Put(sCopy + "/Bram.d2s", C(90));
    }
    On([] {
        GuestSaves t;
        Joined(&t);
        const std::string sNew = "Save backup/" + List("Save backup", "Bram Wi-Fi")[0];
        CHECK(Copies() == 3 && Get(sNew + "/Bram.d2s") == C(0));
        CHECK(t.Arrived(Returned(1, C(1), StashKind::Whole, S(2))) == SaveState::Written && !Get(sNew + "/keep.txt").empty());
    });
    // Most of one stack gone counts as much as a stack.
    NewPhone();
    PutGuest();
    Put(kStashFile, S(3, 0, 99));
    On([] {
        GuestSaves t;
        Joined(&t);
        const uint8_t aStore[] = {0x4F, 0x04, 0x01, 0, 0, 0, 0};
        CHECK(t.BeforeSending(aStore, sizeof(aStore)));
        CHECK(t.Arrived(Returned(1, C(1), StashKind::Whole, S(3, 0, 1))) == SaveState::Written);
        CHECK(!Get("Save backup/" + List("Save backup", "Bram Wi-Fi")[0] + "/keep.txt").empty());
    });
    // Collected after a restart: the finished copy is kept, not the newer one that was never finished.
    NewPhone();
    PutGuest();
    Put(kStashFile, S(20));
    On([] {
        GuestSaves t;
        Joined(&t);
    });
    const std::string sBegun = "Save backup/Bram Wi-Fi 2099-01-01 000000";
    CHECK(mkdir(Path(sBegun).c_str(), 0755) == 0);
    Put(sBegun + "/SharedStash-Softcore.d2pstash", S(20));
    On([&] {
        Collecting c;
        CHECK(c.t.Weigh(Returned(1, C(1), StashKind::Whole, S(2)), kHosting + 1).eWhat == Collected::Delivered);
        CHECK(!Get("Save backup/" + List("Save backup", "Bram Wi-Fi")[0] + "/keep.txt").empty() && Get(sBegun + "/keep.txt").empty());
    });
    // No new folder: whatever has the name isn't ours to clean.
    NewPhone();
    PutGuest();
    Put("Save backup", B("a file"));
    On([] {
        GuestSaves t;
        Bundle tZero;
        Verdict e;
        std::string sWhy;
        CHECK(!t.Begin("Bram", true, &tZero, &e, &sWhy) && e == Verdict::Failed && Get("Save backup") == B("a file"));
        CHECK(sWhy == "Your phone can't read your characters now. Restart the phone and try again.");
    });
}

// The fourth copy sends the oldest away. Stopped at any moment, no copy looks as if there had been no stash: names after "SharedStash" too.
void TestCopiesCut() {
    for (const char* szName : {"Bram", "Tara", "bram"}) {
        for (const Disk::Do eDo : {Disk::Do::KillBefore, Disk::Do::KillAfter, Disk::Do::Power, Disk::Do::PowerMix}) {
            bool bPast = false;
            for (int n = 0; !bPast && n < 200 && g_nFailures < 5; n++) {
                NewPhone();
                Put(std::string("Save/") + szName + ".d2s", C(0, szName));
                Put(kStashFile, S(3));
                mkdir(Path("Save backup").c_str(), 0755);
                for (const char* sz : {"1", "2", "3", "4"}) {
                    const std::string sCopy = std::string("Save backup/") + szName + " Wi-Fi 2001-01-01 00000" + sz;
                    mkdir(Path(sCopy).c_str(), 0755);
                    Put(sCopy + "/SharedStash-Softcore.d2pstash", S(5));
                    Put(sCopy + "/" + szName + ".d2s", C(9, szName));
                    if (sz[0] == '1') {
                        Put(sCopy + "/keep.txt", B("x"));
                    }
                }
                const auto Look = [&](bool bDone) {
                    bool bAll, bMore;
                    const auto a = ListCopies(Path("Save backup"), 100, &bAll, &bMore);
                    CHECK(bAll && a.size() >= 4 && (!bDone || a.size() == 4) && a.back().sFolder.back() == '1');
                    for (const PairCopy& t : a) {
                        CHECK(t.eState == OnDisk::State::Whole && t.bCharacter && t.bStash);
                    }
                };
                setenv("D2_INSTALL_DIR", g_sRoot.c_str(), 1);
                bPast = !Disk::RunAndKill(eDo, n, [&] {
                    GuestSaves t;
                    Bundle tZero;
                    Verdict e;
                    std::string sWhy;
                    return t.Begin(szName, true, &tZero, &e, &sWhy) ? 0 : 1;
                });
                On([&] { Look(bPast); });
                On([&] {  // the next game cleans up what is half gone
                    GuestSaves t;
                    Bundle tZero;
                    Verdict e;
                    std::string sWhy;
                    CHECK(t.Begin(szName, true, &tZero, &e, &sWhy) && List("Save backup", szName).size() == 4);
                    Look(true);
                });
            }
            CHECK(bPast);
        }
    }
    // A power cut may keep a later deletion and lose an earlier one, unless the folder is synced between them.
    On([] {
        const std::string sOldest = "Save backup/" + List("Save backup", "bram")[1] + "/";  // the first one has keep.txt
        Disk::Arm(Disk::Do::Nothing, -1);
        GuestSaves t;
        Bundle tZero;
        Verdict e;
        std::string sWhy;
        CHECK(t.Begin("bram", true, &tZero, &e, &sWhy));
        Disk::Disarm();
        const std::vector<std::string>& a = Disk::The().aLog;
        const auto At = [&](const std::string& s, size_t nFrom = 0) { return std::find(a.begin() + (ptrdiff_t)std::min(nFrom, a.size()), a.end(), s) - a.begin(); };
        const ptrdiff_t nCharacter = At("delete " + sOldest + "bram.d2s"), nStash = At("delete " + sOldest + "SharedStash-Softcore.d2pstash");
        CHECK(nStash < (ptrdiff_t)a.size() && nCharacter < nStash && At("sync " + sOldest.substr(0, sOldest.size() - 1), (size_t)nCharacter) < nStash);
    });
}

// ---- both ----

void TestBegin() {
    const auto Verdicts = [](const std::string& sName, Verdict eExpected, const char* szWhy = nullptr) {
        On([&] {
            GuestSaves t;
            Bundle tZero;
            Verdict e = Verdict::Silent;
            std::string sWhy;
            CHECK(t.Begin(sName, true, &tZero, &e, &sWhy) == (eExpected == Verdict::Welcome) && e == eExpected);
            CHECK(!szWhy || sWhy == szWhy);
        });
    };
    NewPhone();
    PutGuest();
    Verdicts("Bram", Verdict::Welcome);
    Verdicts("Nobody", Verdict::BadSave);
    Bytes a = C(0, "Olga");
    a[4] = 0x47;
    Put("Save/Olga.d2s", a);
    Verdicts("Olga", Verdict::OldSave);
    a = C(0, "Olga");
    a[200] ^= 1;
    Put("Save/Olga.d2s", a);
    Verdicts("Olga", Verdict::BadSave);
    CHECK(Get("Save/Olga.d2s") == a);
    Bytes aStash = S(3);
    aStash[aStash.size() / 2] ^= 1;
    Put(kStashFile, aStash);
    Verdicts("Bram", Verdict::StashUnreadable, "It is damaged.");
    CHECK(Get(kStashFile) == aStash);
    {
        StashFile::Stash s;
        CHECK(StashFile::Parse(S(3), "", StashFile::Kind::Softcore, &s) == StashFile::State::Whole);
        s.aPages[0][0].aBytes[0] ^= 0xFF;
        CHECK(StashFile::Build(s, "", StashFile::Kind::Softcore, &aStash));
        Put(kStashFile, aStash);
        Verdicts("Bram", Verdict::BadStash, "stash: a bad item");
    }
    Put(kStashFile, Bytes());
    On([] {  // no stash file: an empty one goes along, and none is made here
        GuestSaves t;
        Joined(&t);
        CHECK(t.Arrived(Returned(1, C(1), StashKind::Whole, [] {
            StashFile::Stash s;
            Bytes aEmpty;
            CHECK(StashFile::Build(s, "", StashFile::Kind::Softcore, &aEmpty));
            return aEmpty;
        }())) == SaveState::Written);
        CHECK(Get(kStashFile).empty());
        CHECK(t.Arrived(Returned(2, C(2), StashKind::Whole, S(2))) == SaveState::Written && Get(kStashFile) == S(2));
    });

    // The copies: a pair, the newest three, and one more after much was gone.
    NewPhone();
    PutGuest();
    Put(kStashFile, S(20));
    for (int i = 0; i < 5; i++) {
        On([&] {
            GuestSaves t;
            Joined(&t);
            CHECK(t.Arrived(Returned(1, C((uint32_t)i + 1), StashKind::Whole, i == 0 ? S(9) : S(9 + i))) == SaveState::Written);
            t.AllConfirmed(1);
        });
        CHECK(Copies() == (size_t)std::min(i + 1, 4));
    }
    size_t nKeep = 0;
    for (const std::string& s : List("Save backup", "Bram Wi-Fi")) {
        CHECK(!Get("Save backup/" + s + "/Bram.d2s").empty() && !Get("Save backup/" + s + "/SharedStash-Softcore.d2pstash").empty());
        if (!Get("Save backup/" + s + "/keep.txt").empty()) {
            nKeep++;
            CHECK(Get("Save backup/" + s + "/SharedStash-Softcore.d2pstash") == S(20) && Get("Save backup/" + s + "/Bram.d2s") == C(0));
        }
    }
    CHECK(nKeep == 1);
}

// The server thread waits for Frame. Eight players, each with the largest stash.
#if defined(__SANITIZE_ADDRESS__) || defined(__SANITIZE_THREAD__)
constexpr bool kChecker = true;  // its own cost would be in the times
#elif defined(__has_feature)
#if __has_feature(address_sanitizer) || __has_feature(thread_sanitizer)
constexpr bool kChecker = true;
#else
constexpr bool kChecker = false;
#endif
#else
constexpr bool kChecker = false;
#endif
void TestTimes() {
    NewPhone();
    PutHost();
    On([] {
        HostSaves t;
        CHECK(Begin(&t));
        for (int i = 1; i < 8; i++) {
            Join(&t, i, std::string("Bram") + (char)('a' + i));
        }
        const auto Cpu = [] {
            timespec tNow;
            clock_gettime(CLOCK_THREAD_CPUTIME_ID, &tNow);
            return (double)tNow.tv_sec * 1000 + (double)tNow.tv_nsec / 1e6;
        };
        const auto Wall = [] { return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now().time_since_epoch()).count(); };
        std::vector<double> aFrame, aWall, aDisk;
        for (int i = 0; i < 20; i++) {
            std::vector<Taken> a = {HostTaken((uint32_t)i)};
            for (int p = 1; p < 8; p++) {
                a.push_back(T(p, C((uint32_t)i, std::string("Bram") + (char)('a' + p)), Bytes(kMostStash, (uint8_t)i)));
            }
            const double nCpu = Cpu(), nWall = Wall();
            const uint32_t n = t.Frame(std::move(a));
            aFrame.push_back(Cpu() - nCpu);
            aWall.push_back(Wall() - nWall);
            CHECK(n && OnDiskNow(&t, 7, n));
            aDisk.push_back(Wall() - nWall);
        }
        for (auto* p : {&aFrame, &aWall, &aDisk}) {
            std::sort(p->begin(), p->end());
        }
        printf("eight players, stashes of 1 MB: Frame %.3f ms (most %.3f; by the clock %.3f), until it is on the disk %.0f ms (most %.0f)\n",
               aFrame[10], aFrame.back(), aWall[10], aDisk[10], aDisk.back());
        CHECK(kChecker || aFrame[10] < 2);
    });
}

// The host's own pair in the frame file, and what every start of any part of the app does with it: StashFile::Recover, nothing else.
void PutOwn(const Bytes& aCharacter, const Bytes& aStash) {
    FrameFile::Kept t = KeptOf(1, aCharacter, aStash);
    t.bOwn = true;
    t.tCollect = Secret();
    t.tOwner = {"Maira", (uint32_t)aCharacter[0x28], 0x5F000000};
    t.aBase = {{P(Host(0)), P(S(4))}};
    PutKept({t, KeptOf(1, C(3), S(3))});
}
Bytes OfNewerApp(Bytes a) {  // whole, but of the next version
    a[8] = 2;
    const uint8_t aZero[16] = {};
    uint32_t n = PhoneSetup::Crc32(0, a.data(), 20);
    n = PhoneSetup::Crc32(n, aZero, sizeof(aZero));
    n = PhoneSetup::Crc32(n, a.data() + 36, a.size() - 40);
    for (size_t i = 0; i < 4; i++) {
        a[a.size() - 4 + i] = (uint8_t)(n >> 8 * i);
    }
    return a;
}
// Nothing in this program calls HookRecover: the hook is there from the start.
void TestHook() {
    const auto Recover = [](StashFile::Kind e) { return StashFile::Recover(StashFile::Lock(Path("Save"), ""), e); };
    constexpr auto kSoft = StashFile::Kind::Softcore, kHard = StashFile::Kind::Hardcore;
    using StashFile::Recovery;
    const std::string sFrame = FrameFile::PathOf("private", "");
    const auto New = [] {
        NewPhone();
        PutHost();
        PutOwn(Host(1), S(5));
    };
    New();
    On([&] {
        CHECK(Recover(kHard).tHook.eAnswer == Recovery::Nothing && Get("Save/Maira.d2s") == Host(0));
        Disk::Arm(Disk::Do::FailOn, 0);
        const StashFile::Recovered tFull = Recover(kSoft);
        CHECK(!tFull.MayLoad() && tFull.eAnswer == Recovery::NoSpace && tFull.nError == ENOSPC && Get("Save/Maira.d2s") == Host(0) && Get(kStashFile) == S(4));
        Disk::Arm(Disk::Do::Nothing, -1);
        const StashFile::Recovered t = Recover(kSoft);
        CHECK(t.MayLoad() && t.tHook.eAnswer == Recovery::Finished && Get("Save/Maira.d2s") == Host(1) && Get(kStashFile) == S(5));
        CHECK(Recover(kSoft).tHook.eAnswer == Recovery::Nothing && ListUndelivered().size() == 1);
    });
    New();
    Put("Save/Maira.d2s", Host(9));
    On([&] {
        const StashFile::Recovered t = Recover(kSoft);
        CHECK(t.MayLoad() && t.sFile.empty() && t.tHook.eAnswer == Recovery::SetAside && t.tHook.sName == "Maira");
        CHECK(Get("Save/Maira.d2s") == Host(9) && List("private", "Aside").size() == 1 && Recover(kSoft).tHook.eAnswer == Recovery::Nothing);
    });
    New();
    const Bytes aNewer = OfNewerApp(Get(sFrame));
    Put(sFrame, aNewer);
    On([&] {
        CHECK(Recover(kSoft).eAnswer == Recovery::TooNew && Recover(kHard).MayLoad() && Get(sFrame) == aNewer && Get("Save/Maira.d2s") == Host(0));
    });
    // The stash's own pending file has the newer pair and can't be finished: the older one in the frame file waits.
    New();
    On([&] {
        const StashFile::Lock tLock(Path("Save"), "");
        const Bytes aFrame = Get(sFrame), aNext = S(6);
        const StashFile::Fingerprint tBase = StashFile::Fingerprints(tLock, kSoft, "Maira").tStash;
        Disk::FailPart("Maira.d2s", ENOSPC);
        const StashFile::Written t = StashFile::WritePair(tLock, kSoft, "Maira", Host(2), &aNext, tBase);
        CHECK(t.bSafe && !t.bFinished);
        const StashFile::Recovered tWaits = Recover(kSoft);
        CHECK(!tWaits.MayLoad() && tWaits.tHook.eAnswer == Recovery::Nothing && Get(sFrame) == aFrame && List("private", "Aside").empty());
        Disk::Arm(Disk::Do::Nothing, -1);
        const StashFile::Recovered tDone = Recover(kSoft);
        CHECK(tDone.eAnswer == Recovery::Finished && tDone.tHook.eAnswer == Recovery::SetAside);
        CHECK(Get("Save/Maira.d2s") == Host(2) && Get(kStashFile) == S(6) && List("private", "Aside").size() == 1);
    });
}

// The pair is whole in the stash's pending file, but the files are still the older ones: nothing may load then. On a disk that fails at
// each step once, or from there on; for all who write a pair or read one.
void Unfinished(Disk::Do eDo) {
    constexpr auto kSoft = StashFile::Kind::Softcore;
    // What loads now is this pair, or nothing does. And nothing is lost once the disk works again.
    const auto Loads = [](const char* szFile, const Bytes& aCharacter, const Bytes& aStash) {
        StashFile::Recovered t = StashFile::Recover(StashFile::Lock(Path("Save"), ""), kSoft);
        const bool bNow = !t.MayLoad() || (Get(szFile) == aCharacter && Get(kStashFile) == aStash);
        Disk::Arm(Disk::Do::Nothing, -1);
        t = StashFile::Recover(StashFile::Lock(Path("Save"), ""), kSoft);
        return bNow && t.MayLoad() && t.sFile.empty() && t.tHook.eAnswer != StashFile::Recovery::SetAside && Get(szFile) == aCharacter &&
               Get(kStashFile) == aStash;
    };
    int nWaited = 0, nReached = 0;
    int* const pnMost = (int*)mmap(nullptr, 4096, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_ANONYMOUS, -1, 0);  // the steps of the longest one
    const auto Past = [&] {
        *pnMost = std::max(*pnMost, Disk::The().nSteps);
        Disk::Arm(Disk::Do::Nothing, -1);
    };
    for (int n = 0; (n < 60 || n < *pnMost) && n < 200 && g_nFailures < 5; n++) {
        const auto Is = [&](bool b, int nLine) {
            Check(b, __FILE__, nLine, eDo == Disk::Do::Fail ? "the pair loads whole, one step failed" : "the pair loads whole, full from a step on");
            if (!b) {
                printf("  step %d\n", n);
            }
        };
        NewPhone();
        PutHost();
        PutOwn(Host(1), S(5));
        On([&] {
            Disk::Arm(eDo, n);
            const bool bMay = StashFile::Recover(StashFile::Lock(Path("Save"), ""), kSoft).MayLoad();
            Is(!bMay || (Get("Save/Maira.d2s") == Host(1) && Get(kStashFile) == S(5)), __LINE__);
            Is(Loads("Save/Maira.d2s", Host(1), S(5)), __LINE__);
        });
        for (const bool bHosts : {false, true}) {
            NewPhone();
            PutHost();
            PutOwn(Host(1), S(5));
            On([&] {
                GuestSaves tGuest;
                HostSaves tHost;
                Bundle t;
                Verdict e;
                std::string sWhy;
                Disk::Arm(eDo, n);
                const bool b = bHosts ? tHost.Begin(kHosting, "Maira", true, &t, &e, &sWhy) : tGuest.Begin("Maira", true, &t, &e, &sWhy);
                Is(!b || (t.aCharacter == Host(1) && t.aStash == S(5)), __LINE__);
                Past();
            });
        }
        // The guest's, as it comes and when it is collected.
        NewPhone();
        PutGuest();
        int* const pnWritten = (int*)mmap(nullptr, 4096, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_ANONYMOUS, -1, 0);
        On([&] {
            GuestSaves t;
            Joined(&t);
            Disk::Arm(eDo, n);
            *pnWritten = t.Arrived(Returned(1, C(1), StashKind::Whole, S(4))) == SaveState::Written;
            t.End();
            if (*pnWritten) {
                Is(Loads("Save/Bram.d2s", C(1), S(4)), __LINE__);
            }
            Past();
        });
        nReached += *pnWritten ? 0 : 1;
        On([&] {
            Collecting c;
            CHECK(c.nWritten >= (uint32_t)*pnWritten);
            Disk::Arm(eDo, n);
            const bool b = c.t.Weigh(Returned(2, C(2), StashKind::Whole, S(5)), 0).eWhat == Collected::Delivered;
            c.t.End();
            if (b) {
                Is(Loads("Save/Bram.d2s", C(2), S(5)), __LINE__);
            }
            Past();
        });
        // The host's own, in the game and at its end.
        if (n % 4 == 0) {
            NewPhone();
            PutHost();
            On([&] {
                HostSaves t;
                CHECK(Begin(&t));
                Disk::Arm(eDo, n);
                CHECK(t.Frame({T(0, Host(1), S(5))}) == 1);
                (void)Until([&] { return t.StateOf(0).eState >= SaveState::Written || t.IsFull(); }, 5);
                const bool bWritten = t.StateOf(0).eState == SaveState::Written;
                t.End();
                *pnWritten = bWritten;
                if (bWritten) {
                    Is(Loads("Save/Maira.d2s", Host(1), S(5)), __LINE__);
                }
                Past();
            });
            nWaited += *pnWritten;
        }
        munmap(pnWritten, 4096);
    }
    CHECK(*pnMost < 200);
    munmap(pnMost, 4096);
    CHECK(nWaited > 0 && nReached > 0);
}

// A save of the host's that was set aside is told once: also when the program ended right after it, whoever had set it aside, and as
// long as the note of it can't be written.
void TestTold() {
    const auto Open = [] { return PhoneSetup::OpenSaves(Path("Save"), "").IsWhole(); };
    const auto Names = [] { return PhoneSetup::KeptSaves(Path("Save")); };
    using Names_t = std::vector<std::string>;
    const auto New = [] {
        NewPhone();
        PutHost();
        PutOwn(Host(1), S(5));
        Put("Save/Maira.d2s", Host(9));
    };
    New();
    On([&] {
        CHECK(Open() && Names() == Names_t{"Maira"} && Open() && Names() == Names_t{"Maira"});
        CHECK(PhoneSetup::ForgetKeptSaves(Path("Save")) && Names().empty() && Open() && Names().empty());
    });
    On([&] {
        CHECK(Open() && Names().empty());  // not again at the next start
        PutOwn(Host(1), S(5));
        CHECK(Open() && Names() == Names_t{"Maira"} && PhoneSetup::ForgetKeptSaves(Path("Save")));  // a second one: that alone
        for (const std::string& s : List("private", "Aside")) {
            CHECK(unlink(Path("private/" + s).c_str()) == 0);
        }
        CHECK(Open() && Names().empty() && List("", "set aside").empty());  // the player has deleted it, and the note goes
    });
    New();
    On([&] {
        GuestSaves t;
        Bundle tZero;
        Verdict e;
        std::string sWhy;
        CHECK(t.Begin("Maira", true, &tZero, &e, &sWhy) && Names() == Names_t{"Maira"});
    });
    New();
    On([&] {  // set aside by one that doesn't note it, and then the end
        CHECK(StashFile::Recover(StashFile::Lock(Path("Save"), ""), StashFile::Kind::Softcore).tHook.eAnswer == StashFile::Recovery::SetAside && Names().empty());
    });
    On([&] {
        PhoneSetup::g_pfnSaveFault = [] { return ENOSPC; };
        CHECK(Open() && Names().empty() && Open() && Names().empty());
        PhoneSetup::g_pfnSaveFault = nullptr;
        CHECK(Open() && Names() == Names_t{"Maira"});
    });
    New();
    On([&] {  // a note that can't be read now stays as it is, and what it has is told with this one
        const Bytes aHuge((1 << 20) + 1, 'x');
        Put("Save set aside", aHuge);
        CHECK(Open() && Get("Save set aside") == aHuge && List("private", "Aside").size() == 1);
        Put("Save set aside", B("Name=Bram\n"));
        CHECK(Open() && Names() == Names_t({"Bram", "Maira"}));
    });
    // A damaged file, of which nobody knows the name; and one of another game, which is told there.
    NewPhone();
    PutHost();
    Put("private/WifiFrame.d2pframe", B("nothing right"));
    Put("private/WifiFrame-modx-Aside-1700000000.d2pframe", B("nothing right"));
    On([&] {
        CHECK(Open() && Names() == Names_t{""} && PhoneSetup::ForgetKeptSaves(Path("Save")) && Open() && Names().empty());
    });
    for (const char* sz : {"/Mods", "/Mods/modx", "/Mods/modx/Save"}) {
        mkdir((g_sRoot + sz).c_str(), 0755);
    }
    On([&] {
        CHECK(PhoneSetup::OpenSaves(Path("Mods/modx/Save"), "modx").IsWhole() && PhoneSetup::KeptSaves(Path("Mods/modx/Save")) == Names_t{""});
    });
    // Ended at every step, of the files here and of the note.
    static int s_nLeft;
    int nTwice = 0;
    for (int n = 0; n < 60 && g_nFailures < 5; n++) {
        New();
        bool bEnded;
        if (n < 40) {
            bEnded = Disk::RunAndKill(Disk::kKills[n % 6], n, [&] { return setenv("D2_INSTALL_DIR", g_sRoot.c_str(), 1), Open(), 0; });
        } else {
            s_nLeft = n - 40;
            bEnded = Disk::RunAndKill(Disk::Do::Nothing, -1, [&] {
                setenv("D2_INSTALL_DIR", g_sRoot.c_str(), 1);
                PhoneSetup::g_pfnSaveFault = [] { return s_nLeft-- == 0 ? (_exit(3), 0) : 0; };
                return Open(), 0;
            });
        }
        (void)bEnded;
        for (const std::string& s : List("private", ".d2pnew")) {  // as if the next start were in another second
            CHECK(rename(Path("private/" + s).c_str(), Path("private/WifiFrame-Aside-1700000000.d2pframe.d2pnew").c_str()) == 0);
        }
        On([&] {
            CHECK(Open());
            const Names_t as = Names();
            const bool b = !as.empty() && as.size() == List("private", "Aside").size() && std::count(as.begin(), as.end(), "Maira") == (long)as.size();
            if (!b) {
                printf("ended at step %d: %zu told, %zu files\n", n, as.size(), List("private", "Aside").size());
            }
            CHECK(b && Get("Save/Maira.d2s") == Host(9));
            CHECK(PhoneSetup::ForgetKeptSaves(Path("Save")) && Open() && Names().empty());
        });
        nTwice += List("private", "Aside").size() > 1;
    }
    CHECK(nTwice < 10);
}

// Somebody changes the files during a Wi-Fi game while a save waits, and it is set aside, or the files are copied: told after the game,
// also when the program was ended or the disk stays full until then. And nothing is told of a game that was left alone.
void TestPlayed() {
    enum What { Alone, Ended, Killed, NoteFull, NothingWaits, Twice, Guests, kWhats };
    const auto Names = [] { return PhoneSetup::KeptSaves(Path("Save")); };
    using Names_t = std::vector<std::string>;
    for (int e = 0; e < kWhats; e++) {
        const bool bGuest = e == Guests, bKept = e != Alone;
        const std::string sFile = bGuest ? "Save/Bram.d2s" : "Save/Maira.d2s";
        NewPhone();
        bGuest ? PutGuest() : PutHost();
        Put("Save/SharedStash-Aside-2001-01-01-000000.d2pstash", B("from before"));
        On([&] {
            auto* const ptHost = new HostSaves;
            auto* const ptGuest = new GuestSaves;
            uint32_t n = 0;
            const auto Save = [&] {
                n++;
                if (bGuest) {
                    return ptGuest->Arrived(Returned(n, C(n), StashKind::Whole, S(4 + (int)n))) == SaveState::Written;
                }
                return ptHost->Frame({T(0, Host(n), S(4 + (int)n))}) == n && Until([&] { return ptHost->StateOf(0).nWritten == n; }, 25);
            };
            bGuest ? Joined(ptGuest) : (void)CHECK(Begin(ptHost));
            CHECK(Save());
            for (int i = 0; i < (e == Twice ? 2 : bKept ? 1 : 0); i++) {
                if (e != NothingWaits) {
                    // From the pending file on: a guest syncs the files before that.
                    Disk::Arm(Disk::Do::Nothing, -1);
                    Disk::BeforeStep([&](const std::string& s) { s.find("rename") == 0 && s.find("SharedStash-Pending") != std::string::npos ? Disk::FailPart(sFile.substr(5), ENOSPC) : (void)0; });
                    CHECK(Save() && !List("Save", "SharedStash-Pending").empty());
                    Disk::BeforeStep(nullptr);
                    Disk::Arm(Disk::Do::Nothing, -1);
                }
                PhoneSetup::g_pfnSaveFault = e == NoteFull ? [] { return ENOSPC; } : (int (*)())nullptr;
                Put(sFile, bGuest ? C(90) : Host(90 + (uint32_t)i));
                Put(kStashFile, S(9));
                if (bGuest) {  // a guest's save doesn't go over them, so the files are as they were left
                    CHECK(!Save() && Get(sFile) == C(90) && List("Save", "SharedStash-Aside").size() == 2);
                    continue;
                }
                CHECK(Save() && Get(sFile) == Host(n));
                CHECK(!List("Save", "SharedStash-Changed").empty() && (e == NothingWaits || List("Save", "SharedStash-Aside").size() == (size_t)i + 2));
                if (e == Twice) {  // looked at during the game: it goes on watching
                    CHECK(PhoneSetup::OpenSaves(Path("Save"), "").IsWhole() && Names() == Names_t{"+Maira"} && PhoneSetup::ForgetKeptSaves(Path("Save")));
                    CHECK(PhoneSetup::OpenSaves(Path("Save"), "").IsWhole() && Names().empty());
                }
            }
            if (e != Killed) {
                delete ptHost;
                delete ptGuest;
            }
            if (e == Twice) {
                Put("Save/SharedStash-Aside-2002-02-02-000000.d2pstash", B("the last one"));
            }
        });
        On([&] {
            CHECK(PhoneSetup::OpenSaves(Path("Save"), "").IsWhole());
            const Names_t as = Names();
            const bool b = as == (bKept ? Names_t{bGuest ? "Bram" : "+Maira"} : Names_t());
            if (!b) {
                printf("case %d: %zu told, %s\n", e, as.size(), as.empty() ? "" : as[0].c_str());
            }
            CHECK(b && (!bKept || PhoneSetup::SaveKeptText(as[0]).find(bGuest ? "The last save of Bram " : "The files of Maira or the shared stash ") == 0));
            CHECK(PhoneSetup::ForgetKeptSaves(Path("Save")) && List("", "set aside").empty());
            Put("Save/SharedStash-Aside-2003-03-03-000000.d2pstash", B("of a game alone"));  // that one has its own words
            CHECK(PhoneSetup::OpenSaves(Path("Save"), "").IsWhole() && Names().empty());
        });
    }
    // No room for the note: no game, as without room for the copy.
    NewPhone();
    PutHost();
    On([&] {
        HostSaves t;
        Bundle tOwn;
        Verdict e;
        std::string sWhy;
        PhoneSetup::g_pfnSaveFault = [] { return ENOSPC; };
        CHECK(!t.Begin(kHosting, "Maira", true, &tOwn, &e, &sWhy) && e == Verdict::NoSpaceHere);
        PhoneSetup::g_pfnSaveFault = nullptr;
        CHECK(t.Begin(kHosting, "Maira", true, &tOwn, &e, &sWhy));
    });
}

// A restore of the characters that was cut off is finished before anything is read, and nothing is brought while it can't be.
void TestRestore() {
    const auto Cut = [](const char* szVersion) {
        NewPhone();
        PutGuest();
        Put("Save/Bram.d2s", Bytes());
        const Bytes a = C(7);
        std::string sHash, sText = std::string("Version=") + szVersion + "\n";
        char sz[16];
        for (const uint8_t c : P(a)) {
            snprintf(sz, sizeof(sz), "%02x", c);
            sHash += sz;
        }
        sText += "Name=Bram\nPut=Bram.d2s " + sHash + "\nNew=Bram.d2s\n";
        snprintf(sz, sizeof(sz), "%08x", PhoneSetup::Crc32(0, sText.data(), sText.size()));
        mkdir(Path("Save restore").c_str(), 0755);
        Put("Save restore/D2Pocket restore", B(" "));
        Put("Save restore/Bram.d2s", a);
        Put("Save restore/list", B(sText + "Sum=" + sz + "\n"));
    };
    const auto Begins = [](Verdict eExpected, const std::string& sExpected) {
        GuestSaves t;
        Bundle tZero;
        Verdict e = Verdict::Silent;
        std::string sWhy;
        CHECK(t.Begin("Bram", true, &tZero, &e, &sWhy) == (eExpected == Verdict::Welcome) && e == eExpected && sWhy == sExpected);
        if (e != eExpected || sWhy != sExpected) {
            printf("it says %d, %s\n", (int)e, sWhy.c_str());
        }
        return tZero;
    };
    Cut("1");
    On([&] {
        PhoneSetup::g_pfnSaveFault = [] { return ENOSPC; };
        Begins(Verdict::NoSpaceHere, "The restore of your characters can't be finished now.");
        PhoneSetup::g_pfnSaveFault = [] { return EIO; };
        Begins(Verdict::Failed, "The restore of your characters can't be finished now.");
        PhoneSetup::g_pfnSaveFault = nullptr;
        CHECK(Get("Save/Bram.d2s").empty() && Begins(Verdict::Welcome, "").aCharacter == C(7) && Get("Save/Bram.d2s") == C(7));
    });
    Cut("2");
    On([&] {
        Begins(Verdict::Failed, "Please update D2Pocket.");
        CHECK(Get("Save/Bram.d2s").empty() && Get("Save restore/Bram.d2s") == C(7));
    });
    // Collecting: no note is opened on files of two days.
    NewPhone();
    PutGuest();
    On([] {
        GuestSaves t;
        Joined(&t);
    });
    mkdir(Path("Save restore").c_str(), 0755);
    Put("Save restore/D2Pocket restore", B(" "));
    const std::string sText = "Version=2\n";
    char sz[16];
    snprintf(sz, sizeof(sz), "%08x", PhoneSetup::Crc32(0, sText.data(), sText.size()));
    Put("Save restore/list", B(sText + "Sum=" + sz + "\n"));
    On([] {
        std::vector<NoteInfo> a;
        GuestSaves t;
        Secret tSecret;
        uint32_t n;
        Print tCharacter, tStash;
        CHECK(AllNotes(&a) && a.size() == 1 && !t.Open(a[0].nId, &tSecret, &n, &tCharacter, &tStash));
    });
}

// An item that can't be shown leaves its place looking empty, so an honest stash can have two items on each other.
Bytes Laid(const std::vector<std::array<int, 3>>& aItems) {  // name, x, y
    StashFile::Stash s;
    s.nTables = g_nTables;
    for (const auto& a : aItems) {
        Made::Item t = Made::At("ear ", 0, a[1], a[2]);
        t.sName = std::string("Item") + (char)('a' + a[0]);
        s.aPages[0].push_back({{'e', 'a', 'r', ' '}, 1, 1, (uint8_t)a[1], (uint8_t)a[2], t.Write()});
    }
    Bytes a;
    CHECK(StashFile::Build(s, "", StashFile::Kind::Softcore, &a));
    return a;
}
void TestLaid() {
    const Bytes aBrought = Laid({{0, 0, 0}, {1, 0, 0}, {2, 5, 5}});
    NewPhone();
    PutHost();
    On([&] {
        HostSaves t;
        CHECK(Begin(&t));
        Owner tOwner;
        Verdict e;
        CHECK(t.Check(Zero(C(0), aBrought), &tOwner, &e) && e == Verdict::Welcome);
    });
    NewPhone();
    PutHost();
    Put(kStashFile, aBrought);
    On([] {
        HostSaves t;
        CHECK(Begin(&t));
    });
    NewPhone();
    PutGuest();
    Put(kStashFile, aBrought);
    On([&] {
        GuestSaves t;
        Joined(&t);
        uint32_t n = 0;
        const auto Back = [&](const Bytes& a, SaveState eExpected, int nLine) {
            const Bytes aBefore = Get(kStashFile);
            n++;
            const SaveState e = t.Arrived(Returned(n, C(n), StashKind::Whole, a));
            Check(e == eExpected && Get(kStashFile) == (e == SaveState::Written ? a : aBefore), __FILE__, nLine, "a stash with items on each other");
        };
        Back(aBrought, SaveState::Written, __LINE__);
        Back(Laid({{0, 0, 0}, {1, 0, 0}, {2, 7, 5}}), SaveState::Written, __LINE__);             // another one moved
        Back(Laid({{0, 0, 0}, {1, 0, 0}, {2, 7, 5}, {3, 7, 5}}), SaveState::Refused, __LINE__);  // a new one on another
        Back(Laid({{0, 0, 0}, {1, 0, 0}, {2, 0, 0}}), SaveState::Refused, __LINE__);
        Back(Laid({{1, 0, 0}, {2, 7, 5}}), SaveState::Written, __LINE__);                        // one of the two taken away
        Back(Laid({{0, 3, 3}, {1, 0, 0}, {2, 7, 5}}), SaveState::Written, __LINE__);
    });
    // Collected after a restart.
    On([&] {
        Collecting c;
        const uint32_t n = c.nWritten + 1;
        CHECK(c.t.Weigh(Returned(n, C(n), StashKind::Whole, Laid({{2, 7, 5}, {3, 7, 5}})), 0).eWhat == Collected::Failed);
        CHECK(c.t.Weigh(Returned(n, C(n), StashKind::Whole, aBrought), 0).eWhat == Collected::Delivered && Get(kStashFile) == aBrought);
    });
}

// "It came back with 2 items; it had 20": against the one that came along, not the save before.
void TestLoss() {
    const auto Is = [](const Loss& t, Loss::What e, size_t nBefore, size_t nNow) { return t.eWhat == e && t.nBefore == nBefore && t.nNow == nNow; };
    const auto New = [] {
        NewPhone();
        PutGuest();
        Put(kStashFile, S(20));
    };
    New();
    On([&] {
        GuestSaves t;
        CHECK(Is(t.LastLoss(), Loss::Nothing, 0, 0));
        Joined(&t);
        CHECK(t.Arrived(Returned(1, C(1), StashKind::Whole, S(12))) == SaveState::Written && Is(t.LastLoss(), Loss::Nothing, 0, 0));
        CHECK(t.Arrived(Returned(2, C(2), StashKind::Whole, S(7))) == SaveState::Written && Is(t.LastLoss(), Loss::Items, 20, 7));
        CHECK(t.Arrived(Returned(3, C(3), StashKind::Same, S(7))) == SaveState::Written && Is(t.LastLoss(), Loss::Items, 20, 7));
        CHECK(t.Arrived(Returned(4, C(4), StashKind::Whole, S(0, 1))) == SaveState::Refused && Is(t.LastLoss(), Loss::Items, 20, 7));
        CHECK(t.Arrived(Returned(4, C(4), StashKind::Whole, S(19))) == SaveState::Written && Is(t.LastLoss(), Loss::Nothing, 0, 0));
        CHECK(t.Arrived(Returned(5, C(5), StashKind::Whole, S(2))) == SaveState::Written);
        t.AllConfirmed(5);
        t.End();
        CHECK(Is(t.LastLoss(), Loss::Items, 20, 2));
        t.End();
        CHECK(Is(t.LastLoss(), Loss::Items, 20, 2));
        Bundle tZero;
        Verdict e;
        std::string sWhy;
        CHECK(!t.Begin("Nobody", true, &tZero, &e, &sWhy) && Is(t.LastLoss(), Loss::Nothing, 0, 0));
        CHECK(t.Begin("Bram", true, &tZero, &e, &sWhy) && Is(t.LastLoss(), Loss::Nothing, 0, 0));
    });
    New();
    On([] {
        GuestSaves t;
        Joined(&t);
    });
    On([&] {
        Collecting c;
        CHECK(Is(c.t.LastLoss(), Loss::Nothing, 0, 0));
        CHECK(c.t.Weigh(Returned(1, C(1), StashKind::Whole, S(3)), 0).eWhat == Collected::Delivered && Is(c.t.LastLoss(), Loss::Items, 20, 3));
        c.t.End();
        CHECK(Is(c.t.LastLoss(), Loss::Items, 20, 3));
    });
    // No stash file, and what comes back is made with this phone's tables, or with others.
    NewPhone();
    PutGuest();
    Put(kStashFile, Bytes());
    On([&] {
        GuestSaves t;
        Joined(&t);
        StashFile::Stash s;
        s.nTables = g_nTables + 1;
        Bytes a;
        CHECK(StashFile::Build(s, "", StashFile::Kind::Softcore, &a));
        CHECK(t.Arrived(Returned(1, C(1), StashKind::Whole, a)) == SaveState::Refused && Get(kStashFile).empty());
        CHECK(t.Arrived(Returned(1, C(1), StashKind::Whole, S(2))) == SaveState::Written && Is(t.LastLoss(), Loss::Nothing, 0, 0));
    });
}

// The file page's lists say what they couldn't read.
void TestLists() {
    using Win32Posix::Wifi::ListUndelivered;
    NewPhone();
    PutKept({KeptOf(1, C(1), S(3))});
    PutKept({KeptOf(2, C(2), S(3))}, "modx");
    const std::string sFrame = FrameFile::PathOf("private", ""), sMod = FrameFile::PathOf("private", "modx");
    const Bytes aFrame = Get(sFrame), aNewer = OfNewerApp(aFrame);
    std::vector<Undelivered> a(3);
    CHECK(aFrame.size() > 50);
    On([&] {
        CHECK(ListUndelivered(&a) == KeptState::All && a.size() == 2);
        std::sort(a.begin(), a.end(), [](const Undelivered& x, const Undelivered& y) { return x.sGame < y.sGame; });
        CHECK(a[0].sGame.empty() && a[0].aId == SecretOf(1).aId && a[1].sGame == "modx" && a[1].aId == SecretOf(2).aId && a[1].sOwner == "Maira");
        g_nBreaksAt = 1;
        CHECK(ListUndelivered(&a) == KeptState::Unreadable);
        g_nBreaksAt = 0;
        Put(sFrame, B("rubbish"));
        CHECK(ListUndelivered(&a) == KeptState::Damaged && a.size() == 1 && a[0].sGame == "modx");
        Put(sMod, aNewer);
        CHECK(ListUndelivered(&a) == KeptState::Unreadable && a.empty());
        Put(sFrame, aFrame);
        CHECK(ListUndelivered(&a) == KeptState::Unreadable && a.size() == 1 && a[0].sGame.empty());
        unlink(Path(sMod).c_str());
        CHECK(ListUndelivered(&a) == KeptState::All && a.size() == 1);
    });

    // For one game: no other game's file is opened, listed or changed, also by a delete. The mod's would get its mark repaired by a read.
    PutOwn(Host(1), S(5));
    CHECK(FrameFile::MarkDone(Path(sFrame), false) == 0);
    Bytes aHalf = Get(sFrame);
    aHalf[24] = 0;
    PutKept({KeptOf(2, C(2), S(3))}, "modx");
    const Bytes aMod = Get(sMod);
    On([&] {
        const std::string sDiablo = "", sModId = "modx", sNone = "../private/WifiFrame";
        std::string sOpened;
        Disk::Arm(Disk::Do::Nothing, -1);
        Disk::The().fnBeforeRead = [&](int nFd) { sOpened += Disk::PathOfFd(nFd) + "\n"; };
        Put(sFrame, aHalf);
        sOpened.clear();
        CHECK(ListUndelivered(&a, &sModId) == KeptState::All && a.size() == 1 && a[0].sGame == "modx");
        CHECK(!DeleteUndelivered(SecretOf(1).aId, sModId) && ListUndelivered(&a, &sNone) == KeptState::Unreadable && a.empty());
        CHECK(!DeleteUndelivered(SecretOf(1).aId, sNone) && DeleteUndelivered(SecretOf(2).aId, sModId));
        CHECK(sOpened.find("-modx.d2pframe") != std::string::npos && sOpened.find("WifiFrame.d2pframe") == std::string::npos && Get(sFrame) == aHalf);
        CHECK(ListUndelivered(&a, &sModId) == KeptState::All && a.empty());
        Put(sMod, aMod);
        sOpened.clear();
        CHECK(ListUndelivered(&a, &sDiablo) == KeptState::All && a.size() == 1 && a[0].sGame.empty() && Get(sFrame) != aHalf);
        CHECK(!DeleteUndelivered(SecretOf(2).aId, sDiablo) && DeleteUndelivered(SecretOf(1).aId, sDiablo));
        CHECK(sOpened.find("modx") == std::string::npos && Get(sMod) == aMod);
        Disk::The().fnBeforeRead = nullptr;
    });

    NewPhone();
    PutGuest();
    std::vector<NoteInfo> aNotes(3);
    On([&] {
        CHECK(LookAtNotes("sha", &aNotes) == NotesState::Read && aNotes.empty());
        On([] {  // by another process
            GuestSaves t;
            Joined(&t);
        });
        CHECK(LookAtNotes("sha", &aNotes) == NotesState::Read && aNotes.size() == 1 && aNotes[0].sHost == "Maira" && aNotes[0].sCharacter == "Bram" && aNotes[0].bStash);
        CHECK(LookAtNotes("other", &aNotes) == NotesState::Read && aNotes.empty());
        const std::string sNote = "private/" + List("private", ".d2pnote")[0];
        const Bytes aNote = Get(sNote);
        Put(sNote, B("rubbish"));
        CHECK(LookAtNotes("sha", &aNotes) == NotesState::Unreadable && aNotes.empty() && Get(sNote) == B("rubbish"));
        const struct timeval aOld[2] = {{time(nullptr) - 91 * kDay, 0}, {time(nullptr) - 91 * kDay, 0}};
        CHECK(utimes(Path(sNote).c_str(), aOld) == 0);  // the game deletes such a one at its next start
        CHECK(LookAtNotes("sha", &aNotes) == NotesState::Read && Get(sNote) == B("rubbish"));
        Put(sNote, aNote);
        g_nBreaksAt = 1;
        CHECK(LookAtNotes("sha", &aNotes) == NotesState::Unreadable);
        g_nBreaksAt = 0;
        CHECK(LookAtNotes("sha", &aNotes) == NotesState::Read && aNotes.size() == 1);
        unlink(Path(sNote).c_str());
        CHECK(LookAtNotes("sha", &aNotes) == NotesState::Read && aNotes.empty());
    });
}
}  // namespace

int main(int nArgs, char** aszArgs) {
    MakeWorld("wifi-saves-test");
    const struct {
        const char* szName;
        void (*pfn)();
    } aTests[] = {
        {"own", TestOwnRows},           {"strange", TestStrangeFrameFile}, {"host", TestHostSaves},       {"kept", TestBytesAsKept},
        {"held", TestWrittenHeldBack},  {"full", TestHostIsFull},          {"uncertain", TestUncertain},  {"ownfails", TestOwnFails},
        {"named", TestNamedStays},      {"seats", TestSeats},              {"rejoins", TestRejoins},      {"crowd", TestCrowd},
        {"pending", TestPending},       {"longfull", TestLongFull},        {"ownwaits", TestOwnWhileUncertain}, {"older", TestOlderFails}, {"restored", TestRestored}, {"ownpair", TestOwnPair}, {"hook", TestHook}, {"lists", TestLists}, {"restore", TestRestore}, {"unfinished", [] { Unfinished(Disk::Do::FailOn); }}, {"unfinishedonce", [] { Unfinished(Disk::Do::Fail); }}, {"told", TestTold}, {"played", TestPlayed}, {"laid", TestLaid}, {"loss", TestLoss}, {"foreign", TestForeign}, {"foreigngone", TestForeignGone}, {"foreignalone", TestForeignAlone}, {"deleted", TestDeleted}, {"late", TestLateFailure}, {"heard", TestNotHeard},
        {"overlap", TestOverlap},       {"filepage", TestFilePage},        {"filename", TestFileName},    {"checks", TestHostChecks},
        {"collect", TestCollectRows},   {"refused", TestRefused},          {"failure", TestOneFailure},   {"stays", TestNoteStays},
        {"notes", TestNotes},           {"ages", TestAges},                {"changed", TestChangedMeanwhile}, {"numbers", TestNumbers},
        {"notenumbers", TestNoteNumbers}, {"othernote", TestOtherNote},    {"clock", TestCopiesAndClock}, {"copiescut", TestCopiesCut}, {"begin", TestBegin},
        {"times", TestTimes},           {"give", TestGive},                {"dead", TestDead},
        {"final", TestDeathIsFinal},    {"finalkilled", TestDeathKilled},  {"toomuch", TestTooMuch},
    };
    for (const auto& t : aTests) {
        if (nArgs < 2 || std::any_of(aszArgs + 1, aszArgs + nArgs, [&](const char* sz) { return !strcmp(sz, t.szName); })) {
            const int nBefore = g_nFailures;
            t.pfn();
            printf("%s: %s\n", t.szName, g_nFailures == nBefore ? "ok" : "FAILED");
        }
    }
    for (int i = 1; i < nArgs; i++) {
        CHECK(std::any_of(std::begin(aTests), std::end(aTests), [&](const auto& t) { return !strcmp(aszArgs[i], t.szName); }));
    }
    return EndWorld();
}

#endif
