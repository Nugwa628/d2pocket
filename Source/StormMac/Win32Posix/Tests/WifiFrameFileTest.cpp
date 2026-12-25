// The host's frame file and the host's rules (WifiFrameFile.h), without the game.
#if D2_WIFI_PLAY

#include "Source/StormMac/Win32Posix/Tests/WifiDisk.h"

#include <sys/resource.h>

#include <atomic>
#include <chrono>
#include <thread>

#include "Source/StormMac/Win32Posix/Tests/WifiEmpty.h"
#include "Source/StormMac/Win32Posix/PhoneSetupInternal.h"
#include "Source/StormMac/Win32Posix/WifiFrameFile.h"

using namespace Win32Posix::Wifi;
using namespace Win32Posix::Wifi::FrameFile;
using OnDisk::State;

namespace {

constexpr int kVersion1 = (int)0x9006A6B1;

Bytes B(const std::string& s) { return Bytes(s.begin(), s.end()); }
std::string Str(const Bytes& a) { return std::string(a.begin(), a.end()); }
Print P(const std::string& s) { return s.empty() ? Print{} : PrintOf((const uint8_t*)s.data(), s.size()); }

Bundle MakeBundle(uint32_t nSeat, uint32_t nNumber, StashKind eStash) {
    Bundle t;
    t.nHosting = 0x1122334455667788;
    t.nSeat = nSeat;
    t.nNumber = nNumber;
    t.nFrame = 7000 + nNumber;
    t.aCharacter = B("A" + std::to_string(nNumber));
    t.eStash = eStash;
    if (eStash == StashKind::Whole) {
        t.aStash = B("S" + std::to_string(nNumber));
    } else if (eStash == StashKind::Same) {
        t.tStash = P("S" + std::to_string(nNumber));
    }
    return t;
}
Kept GuestKept(uint32_t nSeat, uint32_t nNumber, StashKind eStash = StashKind::Whole) {
    Kept t;
    t.tOwner = {"Bram", 3, 1700000000};
    t.sHost = "Maira";
    t.tCollect.aId.fill((uint8_t)nSeat);
    t.tCollect.aKey.fill(0x5A);
    t.nSaved = 1800000000;
    t.tAge = {200, 100, 1800000001};
    CHECK(Fill(&t, MakeBundle(nSeat, nNumber, eStash)));
    return t;
}
Kept OwnKept(bool bHardcore, uint32_t nNumber, StashKind eStash = StashKind::Whole) {
    Kept t = GuestKept(0, nNumber, eStash);
    t.bOwn = true;
    t.bHardcore = bHardcore;
    t.aBase = {{P("A0"), P("S0")}};
    return t;
}
Frame MakeFrame(uint32_t nNumber) {
    Frame t;
    t.nHosting = 0x1122334455667788;
    t.nFrame = 7000 + nNumber;
    t.aKept = {OwnKept(false, nNumber), GuestKept(1, nNumber), GuestKept(2, nNumber, StashKind::Same), GuestKept(3, nNumber, StashKind::None)};
    t.aDone.resize(2);
    t.aDone[0].tCollect.aId[0] = 4;
    t.aDone[1].tCollect.aKey[31] = 5;
    t.aDone[1].tAge = {300, 300, 1800000002};
    return t;
}
Bytes Built(const Frame& t, const std::string& sGame = "") {
    Bytes a;
    CHECK(Build(t, sGame, &a));
    return a;
}
void PutWord(Bytes* pa, size_t nAt, uint32_t n) {
    for (int i = 0; i < 4; i++) {
        (*pa)[nAt + i] = (uint8_t)(n >> 8 * i);
    }
}
void FixSum(Bytes* pa) {
    Bytes a(pa->begin(), pa->end() - 4);
    std::fill(a.begin() + 20, a.begin() + 36, (uint8_t)0);
    PutWord(pa, pa->size() - 4, PhoneSetup::Crc32(0, a.data(), a.size()));
}

void TestBytes() {
    const Frame t = MakeFrame(5);
    const Bytes a = Built(t);
    const Loaded l = Parse(a, "");
    CHECK(l.eState == State::Whole && l.tFrame.aKept.size() == 4 && l.tFrame.nHosting == t.nHosting && l.tFrame.nFrame == t.nFrame);
    CHECK(l.abOwn[0] && !l.abOwn[1]);
    CHECK(Built(l.tFrame) == a);  // nothing got lost on the way
    CHECK(l.tFrame.aKept[1].tAge.nAll == 200 && l.tFrame.aKept[1].tAge.nKept == 100 && l.tFrame.aKept[1].tAge.nSeen == 1800000001);
    CHECK(l.tFrame.aKept[1].pBundle->aStash == B("S5") && l.tFrame.aKept[1].tOwner.sName == "Bram" && l.tFrame.aKept[1].sHost == "Maira");
    CHECK(l.tFrame.aDone.size() == 2 && l.tFrame.aDone[0].tCollect.aId[0] == 4 && l.tFrame.aDone[1].tCollect.aKey[31] == 5);
    CHECK(l.tFrame.aDone[1].tAge.nAll == 300 && l.tFrame.aDone[1].tAge.nKept == 300 && l.tFrame.aDone[1].tAge.nSeen == 1800000002);
    CHECK(Parse(a, "median").eState == State::Damaged);
    CHECK(Parse(Built(t, "median"), "median").eState == State::Whole);
    CHECK(Parse(Built(Frame()), "").eState == State::Whole);

    // The bytes of version 1 for good. Another sum: phones out there can't read their saves any more.
    const Print tSum = PrintOf(a.data(), a.size());
    CHECK((tSum[0] << 24 | tSum[1] << 16 | tSum[2] << 8 | tSum[3]) == kVersion1 || (printf("now %02x%02x%02x%02x\n", tSum[0], tSum[1], tSum[2], tSum[3]), false));

    for (size_t n = 0; n < a.size(); n++) {
        CHECK(Parse(Bytes(a.begin(), a.begin() + (long)n), "").eState == State::Damaged);
        for (const uint8_t nBy : {0x01, 0x80, 0xFF}) {
            Bytes aOther = a;
            aOther[n] ^= nBy;
            CHECK(Parse(aOther, "").eState == State::Damaged);
        }
    }
    Bytes aLonger = a;
    aLonger.push_back(0);
    CHECK(Parse(aLonger, "").eState == State::Damaged);

    Bytes aKinds = a;  // the list of kinds says there is no own pair
    PutWord(&aKinds, 16, 0);
    FixSum(&aKinds);
    CHECK(Parse(aKinds, "").eState == State::Damaged);

    Frame tTwice = t;
    tTwice.aKept.push_back(OwnKept(false, 6));
    Bytes aNone;
    CHECK(!Build(tTwice, "", &aNone));
    tTwice.aKept.back() = OwnKept(true, 6);  // a softcore pair may still wait when a hardcore game is hosted
    CHECK(Parse(Built(tTwice), "").eState == State::Whole);
    tTwice.aKept.back().aBase.clear();
    CHECK(!Build(tTwice, "", &aNone));
    tTwice.aKept.back() = GuestKept(1, 1);
    tTwice.aKept.back().sHost = std::string(256, 'x');
    CHECK(!Build(tTwice, "", &aNone));
}

void TestNewer() {
    Bytes a = Built(MakeFrame(5));
    PutWord(&a, 8, 2);
    a.insert(a.end() - 4, 100, (uint8_t)0xEE);  // and something nobody here knows
    PutWord(&a, 12, (uint32_t)a.size());
    FixSum(&a);
    Loaded l = Parse(a, "");
    CHECK(l.eState == State::TooNew && l.abOwn[0] && !l.abOwn[1]);
    a[50] ^= 1;
    CHECK(Parse(a, "").eState == State::Damaged);  // newer and damaged is damaged
    a[50] ^= 1;
    PutWord(&a, 8, 0);
    FixSum(&a);
    CHECK(Parse(a, "").eState == State::Damaged);

    // A bundle that only a later D2Pocket can read: a guest's is kept as it is, the host's own can't be decided on.
    Frame t = MakeFrame(5);
    for (const int i : {1, 0}) {
        Bytes aPacked = *t.aKept[i].pPacked;
        aPacked[4] = 1;
        const Print tSum = PrintOf(aPacked.data(), aPacked.size() - 32);
        std::copy(tSum.begin(), tSum.end(), aPacked.end() - 32);
        t.aKept[i].pPacked = std::make_shared<const Bytes>(aPacked);
        l = Parse(Built(t), "");
        CHECK(l.eState == (i ? State::Whole : State::TooNew) && l.tFrame.aKept.size() == 4);
        CHECK(!l.tFrame.aKept[1].pBundle && *l.tFrame.aKept[1].pPacked == *t.aKept[1].pPacked && l.tFrame.aKept[1].nNumber == 5);
        CHECK(Built(l.tFrame) == Built(t));
    }
}

std::string File() { return PathOf(Disk::The().sRoot, ""); }
const std::string kFile = "WifiFrame.d2pframe";

// The file at every end of the process and of the power: the old frame or the new one, and the new one for certain after success.
void TestSave() {
    const std::string sOld = Str(Built(MakeFrame(5))), sNew = Str(Built(MakeFrame(6)));
    for (const bool bFirst : {true, false}) {
        const Disk::Files tStart = bFirst ? Disk::Files{} : Disk::Files{{kFile, sOld}};
        const auto Run = [&] { return Save(File(), B(sNew)); };
        for (const Disk::Do eDo : Disk::kKills) {
            for (int nAt = 0;; nAt++) {
                Disk::SetAll(tStart);
                if (!Disk::RunAndKill(eDo, nAt, Run)) {
                    CHECK(nAt >= 5);
                    break;
                }
                const Loaded l = Load(File(), "");
                const std::string sNow = Disk::Get(File());
                CHECK(sNow == sNew || (bFirst ? l.eState == State::Missing : sNow == sOld));
            }
        }
        // Success means that not even a power cut right after it takes the frame away.
        Disk::SetAll(tStart);
        CHECK(Disk::RunAndCut([&] { return Save(File(), B(sNew)); }));
        CHECK(Disk::Get(File()) == sNew);
        for (const Disk::Do eDo : {Disk::Do::Fail, Disk::Do::FailOn}) {
            for (int nAt = 0;; nAt++) {
                Disk::SetAll(tStart);
                Disk::Arm(eDo, nAt);
                bool bMayBeThere = true;
                const int nError = Save(File(), B(sNew), &bMayBeThere);
                if (Disk::Disarm() <= nAt) {
                    CHECK(nError == 0 && !bMayBeThere);
                    break;
                }
                const bool bFails = eDo == Disk::Do::Fail || nAt < 2;  // the rename and the syncs need no room
                CHECK(nError == (bFails ? ENOSPC : 0));
                CHECK(bMayBeThere || !bFails ? Disk::Get(File()) == sNew : Disk::All() == tStart);  // the three answers apart
                CHECK(bMayBeThere == (bFails && nAt == 4));                                        // the folder's sync
            }
        }
    }
}

// Killed anywhere in a Save, then a new start that decides something by what Load says, then a power cut: that must not be taken back.
void TestReadBack() {
    const std::string sOld = Str(Built(MakeFrame(5))), sNew = Str(Built(MakeFrame(6)));
    const std::string sSeen = Disk::The().sRoot + ".seen";
    for (const bool bDelete : {false, true}) {
        for (const Disk::Do eCut : Disk::kCuts) {
            for (int nAt = 0;; nAt++) {
                Disk::SetAll({{kFile, sOld}});
                if (!Disk::RunAndKill(Disk::Do::KillAfter, nAt, [&] { return bDelete ? unlink(File().c_str()) : Save(File(), B(sNew)); })) {
                    break;
                }
                CHECK(Disk::RunAndCut([&] {
                    const Loaded l = Load(File(), "");
                    Disk::Put(sSeen, std::to_string(l.tFrame.nFrame));
                    return l.eState == State::Whole || l.eState == State::Missing ? 0 : 1;
                }, eCut, true));
                CHECK(std::to_string(Load(File(), "").tFrame.nFrame) == Disk::Get(sSeen));
            }
        }
    }
    // The same for the mark, also when its sync has failed: then the system takes the page for written.
    for (const bool bFails : {false, true}) {
        for (const Disk::Do eCut : Disk::kCuts) {
            Disk::SetAll({{kFile, sOld}});
            CHECK(Disk::RunAndKill(Disk::Do::Nothing, 0, [&]() -> int {
                Disk::Arm(bFails ? Disk::Do::Fail : Disk::Do::KillAfter, bFails ? 1 : 0, EIO);
                (void)MarkDone(File(), false);
                Disk::The().eDo = Disk::Do::KillBefore;
                Disk::Die();
            }));
            CHECK(Disk::RunAndCut([&] { return Load(File(), "").abOwn[0] ? 1 : 0; }, eCut, true));
            CHECK(!Load(File(), "").abOwn[0]);
        }
    }
    // What can't be made safe is not told.
    for (int nAt = 0; nAt < 2; nAt++) {
        Disk::SetAll({{kFile, sOld}});
        Disk::Arm(Disk::Do::Fail, nAt, EIO);
        const Loaded l = Load(File(), "");
        Disk::Disarm();
        CHECK(l.eState == State::NotNow && l.nError == EIO && l.tFrame.aKept.empty());
    }
    Disk::Remove(sSeen);
}

// The host's own pair: killed in the write of the character, new start, dropped, power cut. Either the character or the entry is there.
void TestDropped() {
    const std::string sCharacter = Disk::The().sRoot + "/bRAM.d2s", sFolder = Disk::The().sRoot;
    Frame t;
    t.aKept = {OwnKept(false, 1, StashKind::Same)};
    for (const Disk::Do eCut : Disk::kCuts) {
        for (int nAt = 0;; nAt++) {
            Disk::SetAll({{kFile, Str(Built(t))}, {"bRAM.d2s", "A0"}});
            if (!Disk::RunAndKill(Disk::Do::KillAfter, nAt, [&] { return Save(sCharacter, B("A1")); })) {
                break;
            }
            CHECK(Disk::RunAndCut([&] {
                const Loaded l = Load(File(), "");
                CHECK(OnDisk::SyncPair(sFolder, "Bram", false) == 0);
                const OwnDo e = DecideOwn(l.tFrame.aKept.at(0), P(Disk::Get(sCharacter)), Print{});
                return e == OwnDo::Drop ? MarkDone(File(), false) : e == OwnDo::Write ? 0 : 1;
            }, eCut, true));
            CHECK(Disk::Get(sCharacter) == "A1" || (Disk::Get(sCharacter) == "A0" && Load(File(), "").abOwn[0]));
        }
    }
    Disk::SetAll({{"Bram.d2s", "A"}, {"SharedStash-Softcore.d2pstash", "S"}, {"SharedStash-Hardcore.d2pstash", "H"}});
    Disk::Arm(Disk::Do::Nothing, 0);
    CHECK(OnDisk::SyncPair(sFolder, "bram", false) == 0 && Disk::Disarm() == 3);  // the character, its stash, the folder
    for (int nAt = 0; nAt < 3; nAt++) {
        Disk::Arm(Disk::Do::Fail, nAt, EIO);
        CHECK(OnDisk::SyncPair(sFolder, "Bram", true) == EIO);
        Disk::Disarm();
    }
    // A stash that leads to itself will never be read. The rest is synced and decided all the same.
    const std::string sStash = sFolder + "/SharedStash-Softcore.d2pstash";
    Disk::Remove(sStash);
    CHECK(symlink(sStash.c_str(), sStash.c_str()) == 0 && OnDisk::SyncPair(sFolder, "Bram", false) == 0);
    Disk::Remove(sStash);
    for (const int nError : {EACCES, EPERM, ELOOP, ENXIO}) {
        Disk::Arm(Disk::Do::Fail, 0, nError);
        CHECK(OnDisk::SyncPair(sFolder, "Bram", true) == 0);
        Disk::Disarm();
    }
}

void TestDone() {
    Frame t = MakeFrame(5);
    t.aKept.push_back(OwnKept(true, 5));
    const std::string sStart = Str(Built(t));
    for (const bool bHardcore : {false, true}) {
        const auto IsOut = [&](const Loaded& l) {
            return l.eState == State::Whole && l.tFrame.aKept.size() == 4 && !l.abOwn[bHardcore] && l.abOwn[!bHardcore];
        };
        const auto IsIn = [&](const Loaded& l) { return l.eState == State::Whole && l.tFrame.aKept.size() == 5; };
        for (const Disk::Do eDo : Disk::kKills) {
            for (int nAt = 0;; nAt++) {
                Disk::SetAll({{kFile, sStart}});
                const bool bKilled = Disk::RunAndKill(eDo, nAt, [&] { return MarkDone(File(), bHardcore); });
                const Loaded l = Load(File(), "");
                CHECK(IsOut(l) || (bKilled && IsIn(l)));
                CHECK(Disk::Get(File()).size() == sStart.size());
                if (!bKilled) {
                    break;
                }
            }
        }
        Disk::SetAll({{kFile, sStart}});
        Disk::Arm(Disk::Do::FailOn, 0);  // a full disk
        CHECK(MarkDone(File(), bHardcore) == 0 && IsOut(Load(File(), "")));
        CHECK(MarkDone(File(), bHardcore) == 0 && IsOut(Load(File(), "")));
        Disk::Disarm();
        // Success is synced.
        Disk::SetAll({{kFile, sStart}});
        CHECK(Disk::RunAndCut([&] { return MarkDone(File(), bHardcore); }));
        CHECK(IsOut(Load(File(), "")));
    }
    Disk::SetAll({{kFile, Str(Built(MakeFrame(5)))}});
    CHECK(MarkDone(File(), true) != 0);  // no such pair
    Disk::SetAll({});
    CHECK(MarkDone(File(), false) == ENOENT && Disk::All().empty());
}

void TestAside() {
    Disk::SetAll({{kFile, "rubbish"}});
    CHECK(Load(File(), "").eState == State::Damaged);
    CHECK(PutAside(File(), 1800000000) == 0);
    CHECK((Disk::All() == Disk::Files{{"WifiFrame-Aside-1800000000.d2pframe", "rubbish"}}));
    Disk::Put(File(), "more");
    CHECK(PutAside(File(), 1800000000) == 0 && Disk::All().size() == 2);  // the first one is still there

    const std::string sStart = Str(Built(MakeFrame(5)));
    for (const Disk::Do eDo : Disk::kKills) {
        for (int nAt = 0;; nAt++) {
            Disk::SetAll({{kFile, sStart}});
            const bool bKilled = Disk::RunAndKill(eDo, nAt, [&] { return PutOwnAside(File(), "", OwnKept(false, 5), 9); });
            const Loaded l = Load(File(), ""), tAside = Load(Disk::The().sRoot + "/WifiFrame-Aside-9.d2pframe", "");
            CHECK(l.eState == State::Whole && (l.abOwn[0] || (tAside.eState == State::Whole && tAside.tFrame.aKept.size() == 1)));
            CHECK(bKilled || !l.abOwn[0]);
            if (!bKilled) {
                break;
            }
        }
    }
}

// While somebody loads, changes and saves, nobody else gets at the files: Load would write old bytes over newer ones.
void TestOneAtATime() {
    Disk::SetAll({{kFile, Str(Built(MakeFrame(5)))}});
    const Bytes aNew = Built(MakeFrame(6));
    const std::function<void()> afn[] = {[] { Load(File(), ""); }, [&] { Save(File(), aNew); }, [] { MarkDone(File(), false); },
                                         [] { PutOwnAside(File(), "", OwnKept(false, 5), 9); }, [] { PutAside(File(), 9); }};
    for (const auto& fn : afn) {
        std::atomic<bool> bDone{false};
        std::unique_lock<std::recursive_mutex> tLock(OnDisk::OneAtATime());
        std::thread t([&] { fn(); bDone = true; });
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
        CHECK(!bDone);
        tLock.unlock();
        t.join();
        CHECK(bDone);
    }
}

void TestCantRead() {
    Disk::SetAll({});
    CHECK(Load(File(), "").eState == State::Missing);
    mkdir(File().c_str(), 0755);
    const Loaded l = Load(File(), "");
    CHECK(l.eState == State::Damaged);  // no try will ever read it
    CHECK(PutAside(File(), 9) == 0 && Load(File(), "").eState == State::Missing);
    rmdir((Disk::The().sRoot + "/WifiFrame-Aside-9.d2pframe").c_str());
    Disk::Put(File(), "");
    CHECK(truncate(File().c_str(), (off_t)1 << 42) == 0 && Load(File(), "").eState == State::Damaged);  // and no memory for 4 TB
    Disk::Remove(File());
    struct stat tStat;
    CHECK(Save(File(), B("x")) == 0 && stat(File().c_str(), &tStat) == 0 && (tStat.st_mode & 0777) == 0600);  // secrets are in it
}

// Files that are none of ours, or damaged on purpose, in a process that may take little memory: an answer, never a crash or a hang.
int WithLittleMemory(size_t nMost, const std::function<int()>& fnRun) {
    fflush(nullptr);
    const pid_t nPid = fork();
    if (nPid == 0) {
#if !__has_feature(address_sanitizer) && !__has_feature(thread_sanitizer)  // they need terabytes of addresses
        size_t nNow = 0;
        if (FILE* pFile = fopen("/proc/self/statm", "r")) {
            (void)!fscanf(pFile, "%zu", &nNow);
            fclose(pFile);
        }
        rlimit tLimit;
        getrlimit(RLIMIT_AS, &tLimit);
        tLimit.rlim_cur = nNow * (size_t)sysconf(_SC_PAGESIZE) + nMost;
        if (!nNow || setrlimit(RLIMIT_AS, &tLimit) != 0) {
            _exit(99);
        }
#endif
        alarm(20);
        _exit(fnRun());
    }
    int nStatus = 0;
    waitpid(nPid, &nStatus, 0);
    return WIFEXITED(nStatus) ? WEXITSTATUS(nStatus) : -1;
}

void TestStrange() {
    constexpr size_t kLittle = 200 << 20;
    const auto Now = [] { return (int)Load(File(), "").eState; };
    const auto Sparse = [](off_t n) {
        Disk::Put(File(), "D2PFRAME");
        CHECK(truncate(File().c_str(), n) == 0);
    };
    for (const off_t n : {(off_t)1 << 42, (off_t)kMostBytes + 1, (off_t)kMostBytes}) {
        Sparse(n);
        CHECK(WithLittleMemory(kLittle, Now) == (int)State::Damaged);
    }
#if !__has_feature(address_sanitizer) && !__has_feature(thread_sanitizer)
    CHECK(WithLittleMemory(20 << 20, [] {  // the last one again: it may be ours, and there is no memory for it
        const Loaded l = Load(File(), "");
        return l.eState == State::NotNow && l.nError == ENOMEM ? 7 : 1;
    }) == 7);
#endif
    Disk::Remove(File());

    // Every number in it as large as it can be, with a right sum.
    const Bytes a = Built(MakeFrame(5));
    for (size_t nAt = 36; nAt + 8 < a.size(); nAt++) {
        Bytes aHuge = a;
        PutWord(&aHuge, nAt, 0xFFFFFFFF);
        FixSum(&aHuge);
        Disk::Put(File(), Str(aHuge));
        const int nState = nAt % 16 ? (int)Parse(aHuge, "").eState : WithLittleMemory(kLittle, Now);
        CHECK(nState == (int)State::Damaged || nState == (int)State::Whole);  // Whole: a date or the like
    }

    // One that grows faster than it is read.
    Disk::Put(File(), Str(a));
    CHECK(WithLittleMemory(kLittle, [] {
        Disk::Arm(Disk::Do::Nothing, 0);
        Disk::The().fnBeforeRead = [](int) {
            const int nFd = Disk::RawOpen(File(), O_WRONLY | O_APPEND);
            const off_t nSize = lseek(nFd, 0, SEEK_END);
            if (nSize > (off_t)kMostBytes) {
                Disk::The().bWatch = false;  // the model itself would need memory for it
            } else {
                CHECK(syscall(SYS_ftruncate, nFd, nSize * 3) == 0);
            }
            close(nFd);
        };
        return (int)Load(File(), "").eState;
    }) == (int)State::Damaged);

    // The limit also holds for what came after the size was asked.
    Disk::Put(File(), "ab");
    CHECK(WithLittleMemory(kLittle, [] {
        Disk::Arm(Disk::Do::Nothing, 0);
        Disk::The().fnBeforeRead = [](int) { (void)!truncate(File().c_str(), 1000); };
        Bytes aRead;
        int nError;
        return OnDisk::ReadAll(File(), 100, &aRead, &nError) == State::Damaged && aRead.empty() ? 7 : 1;
    }) == 7);

    // Syncs and writes that always fail, EINTR too: every call comes back, wherever it begins.
    for (int nAt = 0; nAt < 5; nAt++) {
        CHECK(WithLittleMemory(kLittle, [&] {
            Disk::Arm(Disk::Do::FailAll, nAt, EINTR);
            return Save(File(), a) == EINTR ? 7 : 1;
        }) == 7);
    }
    for (const int nError : {EIO, EINTR}) {
        Disk::Put(File(), Str(a));
        CHECK(WithLittleMemory(kLittle, [&] {
            Disk::Arm(Disk::Do::FailAll, 0, nError);
            const bool bOk = Load(File(), "").eState == State::NotNow && Save(File(), a) == nError && MarkDone(File(), false) == nError &&
                             OnDisk::SyncPair(Disk::The().sRoot, "Bram", false) == nError;
            return bOk ? 7 : 1;
        }) == 7);
    }
    Disk::Remove(File());
}

// ---- rules ----

// 7.3, "The host's frame file at the next start". Column by column: character, stash, what happens.
void TestOwnTable() {
    const Found tUnreadable;
    const Kept tWhole = OwnKept(false, 1), tSame = OwnKept(false, 1, StashKind::Same), tNone = OwnKept(false, 1, StashKind::None);
    const auto Is = [&](const Kept& t, const std::string& sCharacter, const std::string& sStash) { return DecideOwn(t, P(sCharacter), P(sStash)); };
    CHECK(Is(tWhole, "A0", "S0") == OwnDo::Write);
    CHECK(Is(tWhole, "A0", "S1") == OwnDo::Write);
    for (const char* sz : {"S0", "S1", "other", ""}) {
        CHECK(Is(tWhole, "A1", sz) == OwnDo::Drop);
        CHECK(Is(tWhole, "other", sz) == OwnDo::Aside);
        CHECK(Is(tWhole, "", sz) == OwnDo::Aside);
        for (const Kept* p : {&tSame, &tNone}) {  // the stash counts only with a Whole one
            CHECK(Is(*p, "A0", sz) == OwnDo::Write);
            CHECK(Is(*p, "A1", sz) == OwnDo::Drop);
            CHECK(Is(*p, "other", sz) == OwnDo::Aside);
        }
    }
    CHECK(Is(tWhole, "A0", "other") == OwnDo::Aside);
    CHECK(Is(tWhole, "A0", "") == OwnDo::Aside);  // deleted
    CHECK(DecideOwn(tWhole, tUnreadable, P("S0")) == OwnDo::CantTell);
    CHECK(DecideOwn(tWhole, P("A0"), tUnreadable) == OwnDo::CantTell);
    CHECK(DecideOwn(tSame, P("A0"), tUnreadable) == OwnDo::Write);
    CHECK(DecideOwn(tWhole, P("A1"), tUnreadable) == OwnDo::Drop);
    Found tRefused;
    tRefused.eIs = Found::Is::Refused;
    CHECK(DecideOwn(tWhole, tRefused, P("S0")) == OwnDo::Aside && DecideOwn(tSame, tRefused, P("S0")) == OwnDo::Aside);
    CHECK(DecideOwn(tWhole, P("A0"), tRefused) == OwnDo::Aside && DecideOwn(tSame, P("A0"), tRefused) == OwnDo::Write);

    Kept t = tWhole;  // the first shared save: there was no stash file
    t.aBase = {{P("A0"), Print{}}};
    CHECK(Is(t, "A0", "") == OwnDo::Write);
    CHECK(Is(t, "A0", "S0") == OwnDo::Aside);
    t.aBase = {{P("A0"), P("S0")}, {P("A9"), P("S9")}};  // a WritePair that failed may have left its pair
    CHECK(Is(t, "A9", "S9") == OwnDo::Write);
    // The same character, but an item left the stash for the ground: dropping this would double it.
    t.aBase = {{P("A1"), P("S0")}};
    CHECK(Is(t, "A1", "S0") == OwnDo::Write);
    CHECK(Is(t, "A1", "other") == OwnDo::Aside);
}

// Any number of failed WritePairs: none pushes another one out, whoever adds is told, and the frame can still be built.
void TestBases() {
    Frame t;
    t.aKept = {OwnKept(false, 1)};
    std::vector<PairPrint>& a = t.aKept[0].aBase;
    CHECK(AddBase(&a, {P("A0"), P("S0")}) && a.size() == 1);
    CHECK(AddBase(&a, {P("A0"), P("S1")}) && AddBase(&a, {P("A0"), P("S1")}) && a.size() == 2);
    for (int i = 0; i < 1000; i++) {
        CHECK(AddBase(&a, {P("X" + std::to_string(i)), P("S1")}) == (i + 2 < (int)kMostBases));
    }
    CHECK(a.size() == kMostBases && a[0].tStash == P("S0") && a[1].tStash == P("S1") && a[2].tCharacter == P("X0"));
    CHECK(AddBase(&a, {P("A0"), P("S1")}));  // it is in the list
    CHECK(Parse(Built(t), "").eState == State::Whole);
}

// What a file may name: so many saves, no larger ones, any time, a mark that was cut anywhere; and only our own names.
void TestLimits() {
    Frame t;
    for (size_t i = 0; i < kMostKeptSaves; i++) {
        t.aKept.push_back(GuestKept(1, 1, StashKind::None));
    }
    Bytes a = Built(t);
    CHECK(Parse(a, "").eState == State::Whole);
    t.aKept.push_back(t.aKept[0]);
    CHECK(!Build(t, "", &a));

    t.aKept = {GuestKept(1, 1)};
    t.aKept[0].pPacked = std::make_shared<const Bytes>(kMostPacked + 1, 7);
    CHECK(Build(t, "", &a) && Parse(a, "").eState == State::Damaged);

    t = {};
    for (size_t i = 0; i <= kMostDoneSecrets; i++) {
        Secret tSecret;
        tSecret.aId[0] = (uint8_t)i;
        tSecret.aId[1] = (uint8_t)(i >> 8);
        AddDone(&t.aDone, tSecret, 1000);
    }
    CHECK(t.aDone.size() == kMostDoneSecrets && t.aDone[0].tCollect.aId[0] == 1 && Parse(Built(t), "").tFrame.aDone.size() == kMostDoneSecrets);
    t.aDone.push_back(t.aDone[0]);
    CHECK(!Build(t, "", &a));
    t = {};

    OnDisk::Age tAge = {UINT32_MAX - 10, UINT32_MAX - 10, 1000};
    OnDisk::Grow(&tAge, 1000 + 24 * 3600);
    CHECK(tAge.nAll == UINT32_MAX && OnDisk::IsOver(tAge));
    tAge = {0, 0, INT64_MIN};
    OnDisk::Grow(&tAge, INT64_MAX);
    CHECK(tAge.nAll == 24 * 3600 && tAge.nSeen == INT64_MAX);

    t.aKept = {OwnKept(false, 1), OwnKept(true, 1)};
    for (size_t i = 0; i < 16; i++) {
        a = Built(t);
        a[20 + i] = (uint8_t)"WRITTEN."[i % 8];
        Disk::Put(File(), std::string(a.begin(), a.end()));
        const Loaded l = Load(File(), "");
        CHECK(l.eState == State::Whole && l.tFrame.aKept.size() == 1 && l.tFrame.aKept[0].bHardcore == (i < 8));
        CHECK(Disk::Get(File()).substr(20 + i / 8 * 8, 8) == "WRITTEN.");
    }
    a = Built(t);
    for (const char* sz : {"WifiFrameX-Aside-123.d2pframe", "WifiFrame--Aside-123.d2pframe"}) {
        Disk::Put(Disk::The().sRoot + "/" + sz, std::string(a.begin(), a.end()));
        CHECK(ListAside(Disk::The().sRoot).empty());
        Disk::Remove(Disk::The().sRoot + "/" + sz);
    }
    Disk::Remove(File());
}

void TestSameOrWhole() {
    CHECK(SameOrWhole(false, true, true, 9, 0) == StashKind::None);
    CHECK(SameOrWhole(true, true, false, 0, 0) == StashKind::Same);   // still bundle 0's
    CHECK(SameOrWhole(true, false, false, 0, 0) == StashKind::Whole);  // no stash file: Same has nothing to name
    CHECK(SameOrWhole(false, false, false, 0, 0) == StashKind::None);
    CHECK(SameOrWhole(true, true, true, 0, 0) == StashKind::Whole);
    CHECK(SameOrWhole(true, true, false, 5, 4) == StashKind::Whole);  // 5 is still on its way
    CHECK(SameOrWhole(true, true, false, 5, 5) == StashKind::Same);
    CHECK(SameOrWhole(true, true, false, 5, 7) == StashKind::Same);
    CHECK(SameOrWhole(true, true, true, 5, 7) == StashKind::Whole);   // REVIEW-3 S1: gem in, saved (5), Written on its way, gem out, saved
    CHECK(SameOrWhole(true, true, false, 6, 5) == StashKind::Whole);  // and nothing touched after that
}

void TestIsOver() {
    constexpr int64_t kDay = 24 * 3600, kSaved = 1800000000;
    OnDisk::Age t = {0, 0, kSaved};
    int64_t nNow = kSaved;
    for (int i = 0; i < 29; i++) {
        OnDisk::Grow(&t, nNow += kDay);
    }
    OnDisk::Grow(&t, nNow += kDay - 1);
    CHECK(!OnDisk::IsOver(t));
    OnDisk::Grow(&t, ++nNow);
    CHECK(OnDisk::IsOver(t) && t.nAll == 30 * kDay);
    t.nKept = 0;  // KeepLonger
    CHECK(!OnDisk::IsOver(t));
    for (int i = 0; i < 60; i++) {
        t.nKept = 0;
        CHECK(!OnDisk::IsOver(t));
        OnDisk::Grow(&t, nNow += kDay);
    }
    t.nKept = 0;
    CHECK(OnDisk::IsOver(t));  // but never beyond 90 days

    t = {0, 0, 1262304000};  // saved with the clock in 2010, and right at the next start
    OnDisk::Grow(&t, kSaved);
    CHECK(t.nAll == kDay && t.nKept == kDay && t.nSeen == kSaved);
    OnDisk::Grow(&t, 1893456000);  // 2030 for one start
    OnDisk::Grow(&t, kSaved + 60);
    CHECK(t.nAll == 2 * kDay && t.nSeen == kSaved + 60);
    OnDisk::Grow(&t, kSaved + 120);
    CHECK(t.nAll == 2 * kDay + 60);
}

}  // namespace

int main() {
    Disk::Begin("wifi-frame-test", {});
    TestBytes();
    TestNewer();
    TestSave();
    TestReadBack();
    TestDropped();
    TestDone();
    TestAside();
    TestOneAtATime();
    TestCantRead();
    TestStrange();
    TestOwnTable();
    TestBases();
    TestLimits();
    TestSameOrWhole();
    TestIsOver();
    Disk::End();
    return Result();
}

#endif
