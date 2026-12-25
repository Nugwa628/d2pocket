// Saving over Wi-Fi play without memory: every allocation fails once. Without the test disk, whose own bookkeeping needs memory.
#if D2_WIFI_PLAY

#include <atomic>
#include <new>

#include "Source/StormMac/Win32Posix/Tests/WifiSavesMade.h"

// The n-th "new" from now on finds no memory; 0: all do.
std::atomic<long> g_nNoMemoryAt{0};
std::atomic<bool> g_bStaysShort{false}, g_bShort{false};  // then none after it does either, until g_bShort is taken back
void* operator new(size_t n) {
    if (g_bShort || (g_nNoMemoryAt.load() > 0 && --g_nNoMemoryAt == 0)) {
        g_bShort = g_bStaysShort.load();
        throw std::bad_alloc();
    }
    if (void* p = malloc(n ? n : 1)) {
        return p;
    }
    throw std::bad_alloc();
}
void* operator new[](size_t n) { return operator new(n); }
void* operator new(size_t n, const std::nothrow_t&) noexcept { return malloc(n ? n : 1); }
void* operator new[](size_t n, const std::nothrow_t&) noexcept { return malloc(n ? n : 1); }
void operator delete[](void* p) noexcept { free(p); }
void operator delete[](void* p, size_t) noexcept { free(p); }
void operator delete(void* p) noexcept { free(p); }
void operator delete(void* p, size_t) noexcept { free(p); }
extern "C" int fsync(int) { return 0; }  // no power is cut here

namespace {

// A dead one is fetched, and its stash has to be asked about: without memory nothing is half, and the next try asks.
void TestDeadFetched(int nFirst, int nEvery) {
    const auto Hard = [](bool bDead, uint32_t nGold) {
        Who t;
        t.nGold = nGold;
        t.nStatusOn = bDead ? 0x0C : 0x04;
        return Character(t);
    };
    const auto HardStash = [](int n) { return S(n, 0, 0, 0, StashFile::Kind::Hardcore); };
    const char szStash[] = "Save/SharedStash-Hardcore.d2pstash";
    int nAt = 1 + nFirst;
    for (bool bReached = true; bReached && g_nFailures < 5; nAt += nEvery) {
        NewPhone();
        Put("Save/Bram.d2s", Hard(false, 0));
        Put(szStash, HardStash(3));
        bReached = false;
        int anPipe[2];
        CHECK(pipe(anPipe) == 0);
        On([&] {
            GuestSaves t;
            Bundle tZero;
            Verdict e;
            std::string sWhy;
            Game tGame = GameOfMaira();
            tGame.bHardcore = true;
            CHECK(t.Begin("Bram", true, &tZero, &e, &sWhy) && t.MakeNote(tGame, kHosting, kSeat, SecretOf(3)));
            const uint8_t aOpen[] = {0x4F, 0x00, 0x01, 0x00, 0x00, 0x01, 0x00};
            CHECK(t.BeforeSending(aOpen, sizeof(aOpen)));
            Put("Save/Bram.d2s", Hard(false, 50));
            Put(szStash, HardStash(9));
            const Bundle tBundle = Returned(1, Hard(true, 1), StashKind::Whole, HardStash(5));
            g_nNoMemoryAt = nAt;
            const Collected::What eFirst = t.Weigh(tBundle, 0).eWhat;
            const bool bNow = g_nNoMemoryAt == 0;
            g_nNoMemoryAt = 0;
            CHECK(eFirst == Collected::AskStash || (bNow && eFirst == Collected::Failed));
            const Bytes aNow = Get("Save/Bram.d2s");
            CHECK((aNow == Hard(true, 1) || (bNow && aNow == Hard(false, 50))) && Get(szStash) == HardStash(9));
            CHECK(t.Weigh(tBundle, 0).eWhat == Collected::AskStash && Get("Save/Bram.d2s") == Hard(true, 1));
            g_nNoMemoryAt = nAt;
            const Collected::What eTaken = t.Decide(Choice::Take).eWhat;
            const bool bThen = g_nNoMemoryAt == 0;
            g_nNoMemoryAt = 0;
            CHECK(eTaken == Collected::Delivered || (bThen && eTaken == Collected::Failed));
            CHECK(t.Weigh(tBundle, 0).eWhat != Collected::Failed && t.Decide(Choice::Take).eWhat != Collected::Failed);
            CHECK(StashFile::Recover(StashFile::Lock(Path("Save"), ""), StashFile::Kind::Hardcore).MayLoad());
            CHECK(Get("Save/Bram.d2s") == Hard(true, 1) && Get(szStash) == HardStash(5));
            CHECK(write(anPipe[1], bNow || bThen ? "y" : "n", 1) == 1);
        });
        char c = 'n';
        CHECK(read(anPipe[0], &c, 1) == 1);
        close(anPipe[0]);
        close(anPipe[1]);
        bReached = c == 'y';
    }
    CHECK(nAt > 20);
}

// No memory at any moment: not saved, but never half, and the next try gets through.
void TestGuest(int nFirst, int nEvery) {
    NewPhone();
    PutGuest();
    int nAt = 1 + nFirst;
    for (bool bReached = true; bReached && g_nFailures < 5; nAt += nEvery) {
        PutGuest();
        for (const std::string& s : List("private")) {
            unlink(Path("private/" + s).c_str());
        }
        bReached = false;
        int anPipe[2];
        CHECK(pipe(anPipe) == 0);
        On([&] {
            GuestSaves t;
            Joined(&t);
            const Bundle tBundle = Returned(1, C(1), StashKind::Whole, S(4));
            g_nNoMemoryAt = nAt;
            const SaveState e = t.Arrived(tBundle);
            const bool bNow = g_nNoMemoryAt == 0;
            g_nNoMemoryAt = 0;
            CHECK(e == SaveState::Written || bNow);
            CHECK(t.Arrived(tBundle) == SaveState::Written);
            // Safe may still mean: in the stash's own pending file, which the next load finishes.
            CHECK(StashFile::Recover(StashFile::Lock(Path("Save"), ""), StashFile::Kind::Softcore).MayLoad());
            if (Get("Save/Bram.d2s") != C(1) || Get(kStashFile) != S(4)) {
                printf("allocation %d, first answer %d: character %d, stash %d, pending %zu\n", nAt, (int)e, Get("Save/Bram.d2s") == C(1), Get(kStashFile) == S(4), List("Save", "Pending").size());
                g_nFailures++;
            }
            (void)!write(anPipe[1], bNow ? "1" : "0", 1);
        });
        char c = '0';
        (void)!read(anPipe[0], &c, 1);
        close(anPipe[0]);
        close(anPipe[1]);
        bReached = c == '1';
    }
    printf("guest without memory: up to allocation %d\n", nAt);
    CHECK(nAt > 20);
}
void TestHost(int nFirst, int nEvery) {
    NewPhone();
    PutHost();
    int n = 0;
    for (int nAt = 1; nAt < 400 && g_nFailures < 5; nAt += 1 + nAt / 20) {
        if (n++ % nEvery != nFirst) {
            continue;
        }
        PutHost();
        unlink(Path("private/WifiFrame.d2pframe").c_str());
        On([&] {
            HostSaves t;
            CHECK(Begin(&t));
            Join(&t, 1);
            std::vector<Taken> a;
            a.push_back(HostTaken(1));
            a.push_back(T(1, C(1), S(4)));
            g_nNoMemoryAt = nAt;
            uint32_t n = t.Frame(std::move(a));
            std::this_thread::sleep_for(std::chrono::milliseconds(20));
            g_nNoMemoryAt = 0;
            n = t.Frame({HostTaken(2), T(1, C(2), S(5))});
            CHECK(n && OnDiskNow(&t, 1, n) && OwnDone(&t));
            CHECK(Get("Save/Maira.d2s") == C(2, "Maira", 0x5F000000) && Opened(t.ToSend(1)).aStash == S(5));
            t.Confirmed(1, n);
            CHECK(Until([&] { return t.AllConfirmed(1); }));
        });
    }
}

// The frame that found no memory never was; it had a new stash, which the next one calls unchanged and still has to bring.
void TestFrameLost(int nFirst, int nEvery) {
    int nLost = 0;
    for (int nAt = 1 + nFirst; nAt < 60 && g_nFailures < 5; nAt += nEvery) {
        NewPhone();
        PutHost();
        int anPipe[2];
        CHECK(pipe(anPipe) == 0);
        On([&] {
            HostSaves t;
            CHECK(Begin(&t));
            Join(&t, 1);
            std::vector<Taken> a;
            a.push_back(HostTaken(1));
            a.push_back(T(1, C(1), S(2)));
            g_nNoMemoryAt = nAt;
            const uint32_t nTaken = t.Frame(std::move(a));
            g_nNoMemoryAt = 0;
            for (int i = 0; !nTaken && i < 2; i++) {
                CHECK(t.StateOf(i).nNumber == 0 && t.StateOf(i).eState == SaveState::None && !t.AllConfirmed(i));
            }
            const uint32_t n = t.Frame({HostTaken(2), T(1, C(2), S(2), false)});
            CHECK(n == nTaken + 1 && OnDiskNow(&t, 1, n) && Opened(t.ToSend(1)).aStash == S(2));
            CHECK(write(anPipe[1], nTaken ? "0" : "1", 1) == 1);
        });
        char c = '0';
        close(anPipe[1]);
        CHECK(read(anPipe[0], &c, 1) == 1);
        nLost += c == '1';
        close(anPipe[0]);
    }
    CHECK(nLost > 4 / nEvery);
}

// A frame that isn't whole comes after one that found no memory, or while there still is none: it takes nothing away. A leaver has the
// whole earlier frame, one who stays gets the stash that only the refused frame had.
void TestRefusedAfterLost(int nFirst, int nEvery) {
    for (const bool bStays : {false, true}) {
        for (const bool bLeaves : {false, true}) {
            int nLost = 0;
            bool bReached = true;
            for (int nAt = 1 + nFirst; bReached && g_nFailures < 5; nAt += nEvery) {
                NewPhone();
                PutHost();
                int anPipe[2];
                CHECK(pipe(anPipe) == 0);
                On([&] {
                    HostSaves t;
                    CHECK(Begin(&t));
                    Join(&t, 1);
                    Join(&t, 2, "Cara");
                    CHECK(t.Frame({HostTaken(1), T(1, C(1), S(3), false), T(2, C(1, "Cara"), S(3), false)}) == 1 && OnDiskNow(&t, 1, 1) && OwnDone(&t));
                    for (int i : {1, 2}) {
                        CHECK(t.ToSend(i).pa != nullptr);
                        t.Confirmed(i, 1);
                        const bool bDone = Until([&] { return t.AllConfirmed(i); });
                        CHECK(bDone);
                    }
                    std::vector<Taken> a, aBad;
                    a.push_back(HostTaken(2));
                    a.push_back(T(1, C(2), S(5)));
                    a.push_back(T(2, C(2, "Cara"), S(3), false));
                    aBad.push_back(T(1, C(3), S(6)));
                    aBad.push_back(T(2, C(3, "Cara"), S(7)));
                    aBad.push_back(T(0, Bytes(), S(4), false));  // no character
                    g_bStaysShort = bStays;
                    g_nNoMemoryAt = nAt;
                    const uint32_t n = t.Frame(std::move(a));
                    CHECK(t.Frame(std::move(aBad)) == 0);
                    if (bLeaves) {
                        t.Leaves(1);
                    }
                    const bool bNow = g_nNoMemoryAt == 0, bConfirmed = t.AllConfirmed(1);
                    g_nNoMemoryAt = 0;
                    g_bShort = false;
                    CHECK(!bConfirmed);
                    std::vector<Taken> aNext = {HostTaken(4), T(2, C(4, "Cara"), S(7), false)};
                    if (!bLeaves) {
                        aNext.push_back(T(1, C(4), S(6), false));
                    }
                    const uint32_t nNext = t.Frame(std::move(aNext));
                    CHECK(nNext == (n ? 3u : 2u) && OnDiskNow(&t, 0, nNext) && OwnDone(&t));
                    Packed tPacked;
                    if (bLeaves) {
                        CHECK(Until([&] { return t.Kept(SecretOf(1).aId, 1, &tPacked) == Keeps::Bundle; }, 15));
                    } else {
                        tPacked = t.ToSend(1);
                    }
                    const Bundle tBram = Opened(tPacked), tCara = Opened(t.ToSend(2));
                    CHECK(tBram.aCharacter == C(bLeaves ? 2 : 4) && tBram.eStash == StashKind::Whole && tBram.aStash == S(bLeaves ? 5 : 6));
                    CHECK(tCara.aCharacter == C(4, "Cara") && tCara.eStash == StashKind::Whole && tCara.aStash == S(7));
                    CHECK(!t.AllConfirmed(1) && Get("Save/Maira.d2s") == C(4, "Maira", 0x5F000000));
                    CHECK(write(anPipe[1], !bNow ? "0" : n ? "1" : "2", 1) == 1);
                });
                char c = '0';
                close(anPipe[1]);
                CHECK(read(anPipe[0], &c, 1) == 1);
                close(anPipe[0]);
                bReached = c != '0' && nAt < 80;
                nLost += c == '2';
                if (g_nFailures) {
                    printf("allocation %d, stays short %d, leaves %d\n", nAt, bStays, bLeaves);
                }
            }
            CHECK(nLost > 4 / nEvery);
        }
    }
}

// The frame of leaving finds no memory, once or for a while: the leaver doesn't hear that all is confirmed, and their part goes along with
// the next frame, or by itself if everybody left.
void TestLeaverLost(int nFirst, int nEvery) {
    for (const bool bStays : {false, true}) {
        for (const bool bAll : {false, true}) {
            int nLost = 0;
            bool bReached = true;
            for (int nAt = 1 + nFirst; bReached && g_nFailures < 5; nAt += nEvery) {
                NewPhone();
                PutHost();
                int anPipe[2];
                CHECK(pipe(anPipe) == 0);
                On([&] {
                    const Owner tBram = {"Bram", (uint32_t)C(0)[0x28], 0x5F000001};
                    const std::array<uint8_t, 16> aBram = SecretOf(1).aId;
                    HostSaves t;
                    Packed tPacked;
                    CHECK(Begin(&t));
                    Join(&t, 1);
                    Join(&t, 2, "Cara");
                    CHECK(t.Frame({HostTaken(1), T(1, C(1), S(3), false), T(2, C(1, "Cara"), S(3), false)}) == 1 && OnDiskNow(&t, 1, 1) && OwnDone(&t));
                    CHECK(t.ToSend(1).pa && t.ToSend(2).pa);
                    t.Confirmed(1, 1);
                    t.Confirmed(2, 1);
                    CHECK(Until([&] { return t.AllConfirmed(1) && t.AllConfirmed(2); }));
                    std::vector<Taken> a;
                    a.push_back(HostTaken(2));
                    a.push_back(T(1, C(2), S(5)));
                    a.push_back(T(2, C(2, "Cara"), S(3), false));
                    g_bStaysShort = bStays;
                    g_nNoMemoryAt = nAt;
                    const uint32_t n = t.Frame(std::move(a));
                    const bool bNow = g_nNoMemoryAt == 0;
                    if (!bStays) {
                        g_nNoMemoryAt = 0;
                    }
                    for (int i = bAll ? 0 : 1; i < (bAll ? 3 : 2); i++) {
                        t.Leaves(i);
                    }
                    const bool bConfirmed = t.AllConfirmed(1), bNewer = t.HasNewer(tBram);
                    const Keeps e = t.Kept(aBram, 1, &tPacked);
                    g_nNoMemoryAt = 0;
                    g_bShort = false;
                    CHECK(!bConfirmed && bNewer && e != Keeps::Nothing);
                    const bool bSeatTaken = !bAll && nAt / nEvery % 2;  // by somebody else, before the next frame
                    if (!bAll) {
                        std::vector<Taken> aNext = {HostTaken(3), T(2, C(3, "Cara"), S(3), false)};
                        if (bSeatTaken) {
                            CHECK(t.Joined(1, {"Dana", 1, 2}, Zero(C(0, "Dana"), S(3)), SecretOf(8)));
                            aNext.push_back(T(1, C(3, "Dana"), S(3), false));
                        }
                        const uint32_t nNext = t.Frame(std::move(aNext));
                        CHECK(nNext == (n ? 3u : 2u));
                        CHECK(OnDiskNow(&t, 0, nNext) && OwnDone(&t));
                    }
                    CHECK(Until([&] { return t.Kept(aBram, 1, &tPacked) == Keeps::Bundle; }, 15));
                    const Bundle tBundle = Opened(tPacked);
                    CHECK(tBundle.aCharacter == C(2) && tBundle.eStash == StashKind::Whole && tBundle.aStash == S(5) && tBundle.nSeat == 1);
                    if (bSeatTaken) {
                        CHECK(Opened(t.ToSend(1)).aCharacter == C(3, "Dana"));
                        t.KeptDone(aBram, tBundle.nNumber, false);
                    } else {
                        CHECK(!t.AllConfirmed(1) && t.ToSend(1).pa);
                        t.Confirmed(1, tBundle.nNumber);
                        CHECK(Until([&] { return t.AllConfirmed(1); }));
                    }
                    CHECK(Until([&] { return t.Kept(aBram, 9, &tPacked) == Keeps::Nothing; }, 15));
                    CHECK(OwnDone(&t) && Get("Save/Maira.d2s") == C(bAll ? 2 : 3, "Maira", 0x5F000000));
                    CHECK(write(anPipe[1], !bNow ? "0" : n ? "1" : "2", 1) == 1);
                });
                char c = '0';
                close(anPipe[1]);
                CHECK(read(anPipe[0], &c, 1) == 1);
                close(anPipe[0]);
                bReached = c != '0' && nAt < 80;
                nLost += c == '2';
                if (g_nFailures) {
                    printf("allocation %d, stays short %d, all leave %d\n", nAt, bStays, bAll);
                }
            }
            CHECK(nLost > 6 / nEvery);
        }
    }
}

// Frame 1 can't be written, frame 2 waits already, and putting them together finds no memory: the app goes on, and frame 2 is saved.
void TestBackLost(int nFirst, int nEvery) {
    for (int nAt = 1 + nFirst; nAt < 60 && g_nFailures < 5; nAt += nEvery) {
        NewPhone();
        PutHost();
        On([&] {
            HostSaves t;
            CHECK(Begin(&t));
            Join(&t, 1);
            {
                const std::lock_guard<std::recursive_mutex> tHold(OnDisk::OneAtATime());
                CHECK(t.Frame({HostTaken(1), T(1, C(1), S(4))}) == 1);
                std::this_thread::sleep_for(std::chrono::milliseconds(15));  // it waits before its first step
                CHECK(t.Frame({HostTaken(2)}) == 2);
                chmod(Path("private").c_str(), 0555);
                g_bStaysShort = true;
                g_nNoMemoryAt = nAt;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(15));
            g_nNoMemoryAt = 0;
            g_bShort = g_bStaysShort = false;
            chmod(Path("private").c_str(), 0755);
            const uint32_t n = t.Frame({HostTaken(3)});
            Packed tPacked;
            CHECK(n == 3 && OnDiskNow(&t, 0, 3) && OwnDone(&t) && t.StateOf(1).nOnDisk == 1);
            CHECK(Opened(t.ToSend(1)).aCharacter == C(1) && Get("Save/Maira.d2s") == C(3, "Maira", 0x5F000000));
        });
    }
}

// No memory while the host's own pair is written, then a frame whose own pair can't be written, then killed: the last frame is finished.
void TestOwnLost(int nFirst, int nEvery) {
    for (int nAt = 70 + nFirst; nAt < 130 && g_nFailures < 5; nAt += nEvery) {
        NewPhone();
        PutHost();
        On([&] {
            HostSaves t;
            CHECK(Begin(&t));
            std::vector<Taken> a;
            a.push_back(T(0, C(1, "Maira", 0x5F000000), S(5)));
            g_nNoMemoryAt = nAt;
            (void)t.Frame(std::move(a));
            (void)Until([&] { return t.StateOf(0).eState != SaveState::Building; }, 1);
            std::this_thread::sleep_for(std::chrono::milliseconds(15));
            g_nNoMemoryAt = 0;
            chmod(Path("Save").c_str(), 0555);
            const uint32_t n = t.Frame({T(0, C(2, "Maira", 0x5F000000), S(6))});
            CHECK(n && OnDiskNow(&t, 0, n));
            fflush(nullptr);
            _exit(std::min(g_nFailures, 100));
        });
        chmod(Path("Save").c_str(), 0755);
        On([&] {
            HostSaves t;
            CHECK(Begin(&t) && List("private", "Aside").empty() && Get("Save/Maira.d2s") == C(2, "Maira", 0x5F000000) && Get(kStashFile) == S(6));
        });
    }
}

// Every other call: its answer is one of its own, never an exception, and with memory it works again.
void TestCalls(int nFirst, int nEvery) {
    const Bundle tZero = Zero(C(0), S(3));
    const uint8_t aOpen[] = {0x4F, 0x00, 0x01, 0x00, 0x00, 0x01, 0x00};
    for (int nCall = nFirst; nCall < 14; nCall += nEvery) {
        bool bReached = true;
        for (int nAt = 1; bReached && g_nFailures < 5; nAt += 1 + nAt / 12) {
            NewPhone();
            PutHost();
            PutGuest();
            Put("Save/Maira.d2s", C(0, "Maira", 0x5F000000));
            int anPipe[2];
            CHECK(pipe(anPipe) == 0);
            On([&] {
                HostSaves tHost;
                GuestSaves tGuest;
                Bundle tOwn;
                Owner tOwner = {"Bram", (uint32_t)C(0)[0x28], 0x5F000001};
                Verdict e = Verdict::Silent;
                std::string sWhy;
                Secret tSecret = SecretOf(1);
                Packed tPacked;
                std::vector<NoteInfo> aNotes;
                uint32_t nWritten;
                Print tCharacter, tStash;
                const Game tGame = GameOfMaira();
                const std::string sMaira = "Maira", sBram = "Bram", sSha = "sha";
                const auto KeepOne = [&] {
                    Join(&tHost, 1);
                    CHECK(tHost.Frame({HostTaken(1), T(1, C(1), S(4))}) == 1 && OnDiskNow(&tHost, 1, 1) && OwnDone(&tHost));
                    tHost.Leaves(1);
                };
                const auto MadeNote = [&] {
                    CHECK(tGuest.Begin(sBram, true, &tOwn, &e, &sWhy) && tGuest.MakeNote(tGame, kHosting, kSeat, tSecret));
                    CHECK(AllNotes(&aNotes) && aNotes.size() == 1);
                };
                const auto WithNone = [&](const auto& fn) {
                    g_nNoMemoryAt = nAt;
                    const bool b = fn();
                    (void)!write(anPipe[1], g_nNoMemoryAt == 0 ? "1" : "0", 1);
                    g_nNoMemoryAt = 0;
                    return b;
                };
                const auto Fine = [&](const auto& fn) { CHECK(WithNone(fn) || fn()); };
                switch (nCall) {
                case 0:
                    Fine([&] { return tHost.Begin(kHosting, sMaira, true, &tOwn, &e, &sWhy) || (CHECK(e != Verdict::Welcome && e != Verdict::Silent), false); });
                    break;
                case 1:
                    CHECK(Begin(&tHost));
                    Fine([&] { return tHost.Check(tZero, &tOwner, &e) || (CHECK(e != Verdict::Welcome), false); });
                    break;
                case 2:  // nobody has the seat, and no frame with it is taken; the next one who joins there has it
                    CHECK(Begin(&tHost));
                    CHECK(tHost.Joined(1, {"Cara", 1, 2}, tZero, SecretOf(7)));
                    if (!WithNone([&] { return tHost.Joined(1, tOwner, tZero, tSecret); })) {
                        std::array<uint8_t, 32> aKey;
                        CHECK(!tHost.FindKey(tSecret.aId, &aKey) && !tHost.AllConfirmed(1));
                        CHECK(tHost.Frame({HostTaken(1), T(1, C(1), S(4))}) == 0);
                        CHECK(tHost.Joined(1, tOwner, tZero, tSecret));
                    }
                    CHECK(tHost.Frame({HostTaken(1), T(1, C(1), S(4))}) == 1 && OnDiskNow(&tHost, 1, 1) && Opened(tHost.ToSend(1)).aCharacter == C(1));
                    break;
                case 3:
                    CHECK(Begin(&tHost));
                    KeepOne();
                    (void)WithNone([&] { return tHost.Kept(tSecret.aId, 1, &tPacked) != Keeps::Later; });
                    CHECK(Until([&] { return tHost.Kept(tSecret.aId, 1, &tPacked) == Keeps::Nothing; }));
                    break;
                case 4:
                    CHECK(Begin(&tHost));
                    KeepOne();
                    CHECK(tHost.ToSend(1).pa != nullptr);
                    (void)WithNone([&] { return tHost.Confirmed(1, 1), true; });
                    tHost.Confirmed(1, 1);
                    CHECK(Until([&] { return tHost.AllConfirmed(1); }));
                    break;
                case 5:
                    CHECK(Begin(&tHost));
                    KeepOne();
                    Fine([&] {  // a list that isn't whole says so
                        std::vector<Undelivered> a;
                        return ListUndelivered(&a) == KeptState::All && (CHECK(a.size() == 1), true);
                    });
                    break;
                case 6:
                    CHECK(Begin(&tHost));
                    KeepOne();
                    (void)WithNone([&] { return DeleteUndelivered(tSecret.aId, ""); });
                    CHECK(ListUndelivered().empty() || DeleteUndelivered(tSecret.aId, ""));
                    break;
                case 7:
                    CHECK(Begin(&tHost));
                    KeepOne();
                    tHost.End();
                    (void)WithNone([&] { return DeleteUndelivered(tSecret.aId, ""); });
                    CHECK(ListUndelivered().empty() || DeleteUndelivered(tSecret.aId, ""));
                    break;
                case 8:
                    Fine([&] { return tGuest.Begin(sBram, true, &tOwn, &e, &sWhy) || (CHECK(e != Verdict::Welcome && e != Verdict::Silent), false); });
                    break;
                case 9:
                    CHECK(tGuest.Begin(sBram, true, &tOwn, &e, &sWhy));
                    Fine([&] { return tGuest.MakeNote(tGame, kHosting, kSeat, tSecret); });
                    CHECK(AllNotes(&aNotes) && aNotes.size() == 1 && List("private", "WifiNote").size() == 2);
                    break;
                case 10:
                    MadeNote();
                    Fine([&] { return tGuest.BeforeSending(aOpen, sizeof(aOpen)); });
                    break;
                case 11:
                    MadeNote();
                    tGuest.End();
                    Fine([&] { return tGuest.Open(aNotes[0].nId, &tSecret, &nWritten, &tCharacter, &tStash); });
                    break;
                case 12:
                    MadeNote();
                    (void)WithNone([&] { return tGuest.KeepLonger(aNotes[0].nId), tGuest.AllConfirmed(0), true; });
                    tGuest.AllConfirmed(0);
                    CHECK(List("private", "WifiNote").empty());
                    break;
                case 13:
                    MadeNote();
                    (void)WithNone([&] { return DontRemind(aNotes[0].nId), Notes(sSha, &aNotes) == NotesState::Read; });
                    CHECK(Until([&] { return Notes(sSha, &aNotes) == NotesState::Read && aNotes.size() == 1; }));
                    break;
                }
            });
            char c = '0';
            close(anPipe[1]);
            CHECK(read(anPipe[0], &c, 1) == 1);
            close(anPipe[0]);
            bReached = c == '1';
            if (g_nFailures) {
                printf("call %d, allocation %d\n", nCall, nAt);
            }
        }
    }
}

}  // namespace

// Without a word all of it; "guest", "host", "lost" or "calls" with I N: the I-th of N parts.
int main(int nArgs, char** aszArgs) {
    MakeWorld("wifi-saves-memory-test");
    const std::string sWhat = nArgs > 3 ? aszArgs[1] : "";
    const int nFirst = nArgs > 3 ? atoi(aszArgs[2]) : 0, nEvery = nArgs > 3 ? atoi(aszArgs[3]) : 1;
    if (sWhat.empty() || sWhat == "guest") {
        TestGuest(nFirst, nEvery);
        TestDeadFetched(nFirst, nEvery);
    }
    if (sWhat.empty() || sWhat == "host") {
        TestHost(nFirst, nEvery);
    }
    if (sWhat.empty() || sWhat == "lost") {
        TestFrameLost(nFirst, nEvery);
        TestRefusedAfterLost(nFirst, nEvery);
        TestLeaverLost(nFirst, nEvery);
        TestBackLost(nFirst, nEvery);
        TestOwnLost(nFirst, nEvery);
    }
    if (sWhat.empty() || sWhat == "calls") {
        TestCalls(nFirst, nEvery);
    }
    return EndWorld();
}

#endif
