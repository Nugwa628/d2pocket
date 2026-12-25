// Every call of WifiSaves.h that may come from another thread, all at once, while frames are saved. For the thread checker, so without
// the test disk, which takes the place of open and the like.
#if D2_WIFI_PLAY

#include <atomic>

#include "Source/StormMac/Win32Posix/Tests/WifiSavesMade.h"

namespace {

void TestHostThreads() {
    NewPhone();
    PutHost();
    On([] {
        HostSaves t;
        CHECK(Begin(&t));
        Join(&t, 1);
        Join(&t, 2, "Cara");
        std::atomic<bool> bEnd{false};
        std::vector<std::thread> a;
        const auto Again = [&](auto fn) {
            a.emplace_back([&bEnd, fn] {
                while (!bEnd) {
                    fn();
                    std::this_thread::sleep_for(std::chrono::microseconds(200));
                }
            });
        };
        for (const int nSeat : {1, 2}) {
            Again([&t, nSeat] {
                const Packed tPacked = t.ToSend(nSeat);
                if (tPacked.pa) {
                    t.Confirmed(nSeat, tPacked.nNumber);
                }
                (void)t.StateOf(nSeat);
                (void)t.AllConfirmed(nSeat);
            });
        }
        Again([&t] {
            Packed tPacked;
            std::array<uint8_t, 32> aKey;
            (void)t.Kept(SecretOf(1).aId, 0, &tPacked);
            (void)t.FindKey(SecretOf(2).aId, &aKey);
            (void)t.HasNewer({"Bram", 1, 0x5F000001});
            (void)t.IsFull();
            t.Failed(1, 1, SaveState::NoSpace);
        });
        Again([&t] {
            t.KeepLonger();
            (void)ListUndelivered();
            (void)DeleteUndelivered(SecretOf(9).aId, "");
            std::vector<NoteInfo> aNotes;
            (void)Notes("sha", &aNotes);
            DontRemind(5);
            (void)FinishFrameFile(Path("Save"), false);
        });
        uint32_t n = 0;
        for (uint32_t i = 1; i <= 60; i++) {
            std::vector<Taken> aAll;
            aAll.push_back(HostTaken(i));
            aAll.push_back(T(1, C(i), S(3 + (int)i % 2)));
            if (i < 30) {
                aAll.push_back(T(2, C(i, "Cara"), S(3), false));
            }
            n = t.Frame(std::move(aAll));
            CHECK(n == i);
            if (i == 29) {
                t.Leaves(2);
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(3));
        }
        CHECK(OnDiskNow(&t, 1, n) && OwnDone(&t));
        CHECK(Until([&] { return t.AllConfirmed(1) && t.AllConfirmed(2); }));
        bEnd = true;
        for (std::thread& tThread : a) {
            tThread.join();
        }
        CHECK(Get("Save/Maira.d2s") == C(60, "Maira", 0x5F000000));
    });
}

void TestGuestThreads() {
    NewPhone();
    PutGuest();
    On([] {
        std::atomic<bool> bEnd{false};
        std::vector<NoteInfo> aNotes;
        std::thread tScreen([&] {
            while (!bEnd) {
                (void)Notes("sha", &aNotes);
                for (const NoteInfo& t : aNotes) {
                    DontRemind(t.nId);
                }
                (void)ListUndelivered();
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            }
        });
        GuestSaves t;
        Joined(&t);
        for (uint32_t i = 1; i <= 30; i++) {
            CHECK(t.Arrived(Returned(i, C(i), StashKind::Whole, S(3 + (int)i % 2))) == SaveState::Written);
        }
        bEnd = true;
        tScreen.join();
        CHECK(Get("Save/Bram.d2s") == C(30));
    });
}

// Late calls while a game ends and the next one begins. After End they give nothing, and nothing more is written.
void TestHostEnds() {
    NewPhone();
    PutHost();
    On([] {
        HostSaves t;
        CHECK(Begin(&t));
        std::atomic<bool> bEnd{false};
        std::atomic<uint32_t> nTaken{0};
        std::vector<std::thread> a;
        const auto Again = [&](auto fn) {
            a.emplace_back([&bEnd, fn] {
                while (!bEnd) {
                    fn();
                }
            });
        };
        Again([&t] {
            (void)t.IsFull();
            (void)t.StateOf(0);
            t.Confirmed(1, 1);
            (void)t.ToSend(1);
            (void)t.AllConfirmed(1);
        });
        Again([&t] {
            std::array<uint8_t, 32> aKey;
            Packed tPacked;
            (void)t.FindKey(SecretOf(1).aId, &aKey);
            (void)t.Kept(SecretOf(1).aId, 0, &tPacked);
            (void)t.HasNewer({"Bram", 1, 0x5F000001});
            t.KeepLonger();
            (void)ListUndelivered();
        });
        Again([&t, &nTaken] {
            if (t.Frame({HostTaken(nTaken % 50)})) {
                nTaken++;
            }
        });
        Again([&t] {
            Owner tOwner;
            Verdict e;
            const Bundle tZero = Zero(C(0), S(3));
            if (t.Check(tZero, &tOwner, &e)) {
                t.Joined(1, tOwner, tZero, SecretOf(1));
                t.Leaves(1);
            }
        });
        for (int i = 0; i < 60; i++) {
            std::this_thread::sleep_for(std::chrono::milliseconds(i % 5));
            t.End();
            const Bytes aFrame = Get("private/WifiFrame.d2pframe"), aHost = Get("Save/Maira.d2s");
            CHECK(!t.IsFull() && t.StateOf(0).nNumber == 0 && t.Frame({HostTaken(1)}) == 0 && !t.ToSend(1).pa && !t.AllConfirmed(0));
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
            CHECK(Get("private/WifiFrame.d2pframe") == aFrame && Get("Save/Maira.d2s") == aHost);
            CHECK(Begin(&t, kHosting + 1 + (uint64_t)i));
        }
        bEnd = true;
        for (std::thread& tThread : a) {
            tThread.join();
        }
        CHECK(nTaken > 20);
    });
}

void TestGuestEnds() {
    NewPhone();
    PutGuest();
    On([] {
        std::atomic<bool> bEnd{false};
        GuestSaves t;
        const Bundle tBundle = Returned(1, C(1), StashKind::Whole, S(4));
        std::vector<std::thread> a;
        a.emplace_back([&] {
            const uint8_t aOpen[] = {0x4F, 0x00, 0x01, 0x00, 0x00, 0x01, 0x00};
            while (!bEnd) {
                (void)t.BeforeSending(aOpen, sizeof(aOpen));
            }
        });
        a.emplace_back([&] {
            while (!bEnd) {
                (void)t.Arrived(tBundle);
                (void)t.Weigh(tBundle, 0);
                (void)t.Decide(Choice::NotNow);
            }
        });
        for (int i = 0; i < 40; i++) {
            Bundle tZero;
            Verdict e;
            std::string sWhy;
            CHECK(t.Begin("Bram", true, &tZero, &e, &sWhy));
            CHECK(t.MakeNote(GameOfMaira(), kHosting, kSeat, SecretOf(3)));
            std::this_thread::sleep_for(std::chrono::milliseconds(i % 7));
            if (i % 2) {
                t.AllConfirmed(1);
            }
            t.End();
            const Bytes aGuest = Get("Save/Bram.d2s");
            CHECK(t.Arrived(tBundle) == SaveState::WriteFailed);
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
            CHECK(Get("Save/Bram.d2s") == aGuest);
        }
        bEnd = true;
        for (std::thread& tThread : a) {
            tThread.join();
        }
    });
}

}  // namespace

int main(int nArgs, char** aszArgs) {
    const std::string sOne = nArgs > 1 ? aszArgs[1] : "";
    MakeWorld("wifi-saves-threads-test");
    if (sOne.empty() || sOne == "calls") {
        TestHostThreads();
        TestGuestThreads();
    }
    if (sOne.empty() || sOne == "host") {
        TestHostEnds();
    }
    if (sOne.empty() || sOne == "guest") {
        TestGuestEnds();
    }
    return EndWorld();
}

#endif
