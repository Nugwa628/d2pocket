// Wi-Fi play: the gate and the real saving part together, two phones as two processes with a folder each, in a network of their own.
#include "Source/StormMac/Win32Posix/Tests/WifiSavesMade.h"

#include <signal.h>
#include <sys/mman.h>
#include <sys/prctl.h>
#include <sys/resource.h>

#include "Source/StormMac/Win32Posix/Tests/WifiGateBed.h"

// HostSaves::Joined as the gate calls it (the linker puts this in between): while it is on, "new" finds no memory in there.
static std::atomic<bool> g_bNoMemoryToJoin{false};
static thread_local bool t_bNoMemory = false;
void* operator new(size_t n) {
    void* const p = t_bNoMemory ? nullptr : malloc(n ? n : 1);
    if (!p)
        throw std::bad_alloc();
    return p;
}
void* operator new[](size_t n) { return operator new(n); }
void* operator new(size_t n, const std::nothrow_t&) noexcept { return t_bNoMemory ? nullptr : malloc(n ? n : 1); }
void* operator new[](size_t n, const std::nothrow_t& t) noexcept { return operator new(n, t); }
void operator delete[](void* p) noexcept { free(p); }
void operator delete[](void* p, size_t) noexcept { free(p); }
void operator delete(void* p) noexcept { free(p); }
void operator delete(void* p, size_t) noexcept { free(p); }

#define JOINED _ZN10Win32Posix4Wifi9HostSaves6JoinedEiRKNS0_5OwnerERKNS0_6BundleERKNS0_6SecretE
#define NAMED2(a, b) a##b
#define NAMED(a, b) NAMED2(a, b)
using namespace Win32Posix::Wifi;
extern "C" bool NAMED(__real_, JOINED)(HostSaves*, int, const Owner&, const Bundle&, const Secret&);
extern "C" bool NAMED(__wrap_, JOINED)(HostSaves* p, int nSeat, const Owner& tOwner, const Bundle& tZero, const Secret& tCollect) {
    t_bNoMemory = g_bNoMemoryToJoin;
    const bool bOk = NAMED(__real_, JOINED)(p, nSeat, tOwner, tZero, tCollect);
    t_bNoMemory = false;
    return bOk;
}

namespace {

using namespace Win32Posix::Wifi::Half;
using std::chrono::seconds;

const char kOwnFile[] = "Save/Bram.d2s";

// Of the class that the bed's clients log on with.
Bytes Made3(uint32_t nGold, const std::string& sName = "Bram") {
    Who t;
    t.sName = sName;
    t.nGold = nGold;
    t.nClass = 3;
    return Character(t);
}

// What the two phones tell each other outside of the game.
struct Talk {
    std::atomic<int> nStep{0};
    std::atomic<bool> bFailed{false};
    std::atomic<uint32_t> nValue{0};  // the guest's, as the host's server has it
    std::atomic<uint16_t> nPort{0};
    char szPin[16] = "";
};
Talk* g_p = nullptr;

// Whoever has failed doesn't let the other one wait.
bool Reached(int nStep) {
    if (g_nFailures)
        g_p->bFailed = true;
    CHECK(Soon([&] { return g_p->nStep >= nStep || g_p->bFailed; }, 30000));
    return !g_p->bFailed;
}
void Next(int nStep) { g_p->nStep = nStep; }

void LimitFiles(rlim_t n) {
    rlimit t;
    getrlimit(RLIMIT_FSIZE, &t);
    t.rlim_cur = n;
    CHECK(setrlimit(RLIMIT_FSIZE, &t) == 0);
}

std::vector<NoteInfo> NotesNow() {
    std::vector<NoteInfo> a;
    CHECK(Until([&] { return Win32Posix::Wifi::Notes("", &a) == NotesState::Read; }));
    return a;
}

// What the guest's phone has after leaving; says all of it if anything is wrong.
void CheckLeft(SaveState eState, uint32_t nGold, size_t nNotes, SaveState eNow) {
    const Bytes a = Get(kOwnFile);
    const size_t nNotesNow = NotesNow().size();
    const bool bState = eNow == eState, bFile = a == Made3(nGold), bNotes = nNotesNow == nNotes;
    CHECK(bState);
    CHECK(bFile);
    CHECK(bNotes);
    if (bState && bFile && bNotes)
        return;
    uint32_t nHas = 0;
    while (nHas < 100 && a != Made3(nHas))
        nHas++;
    printf("  left with %u: state %d, the file has %u (100: something else, %zu bytes), %zu notes\n", nGold, int(eNow), nHas, a.size(), nNotesNow);
}

void GuestsPhone() {
    setenv("D2_INSTALL_DIR", g_sRoot.c_str(), 1);
    Put(kOwnFile, Made3(0));
    if (!Reached(1))
        return;
    const uint16_t nPort = g_p->nPort;
    Phone tBram("Bram");
    const auto fnJoin = [&](uint16_t nTo) { return tBram.Try(nTo, Entry::Pin, g_p->szPin) == Verdict::Welcome && tBram.Enter(); };
    const auto fnSave = [&](uint32_t n) { return tBram.tClient.Walk(n), tBram.p->WaitSave(tBram.p->AskSave(), 15000); };
    // Two saves.
    CHECK(fnJoin(nPort) && NotesNow().size() == 1);
    CHECK(fnSave(11) == SaveState::Written && Get(kOwnFile) == Made3(11));
    CHECK(fnSave(12) == SaveState::Written && Get(kOwnFile) == Made3(12));
    // One that the disk doesn't take, and its repeat.
    LimitFiles(64);
    const SaveState eFailed = fnSave(13);
    CHECK((eFailed == SaveState::NoSpace || eFailed == SaveState::WriteFailed) && Get(kOwnFile) == Made3(12));
    LimitFiles(RLIM_INFINITY);
    CHECK(Soon([&] { return Get(kOwnFile) == Made3(13) && tBram.p->LastSave().eState == SaveState::Written; }, 20000) && !tBram.Got(Event::Lost));
    // Leaving.
    CheckLeft(SaveState::Written, 14, 0, tBram.Leave(14));
    // The connection breaks before the last save has come; it is fetched. The second time the host's disk is slow, and somebody else gets the seat.
    for (const int nRound : {0, 1}) {
        const int nStep = 3 + 5 * nRound;
        const uint32_t nLast = 20 + uint32_t(nRound);
        if (!Reached(nStep))
            return;
        {
            Relay tWay(nPort);
            CHECK(fnJoin(tWay.Port()) && tBram.p->WaitSave(tBram.p->AskSave(), 15000) == SaveState::Written);
            Next(nStep + 1);
            if (!Reached(nStep + 2))
                return;
            CHECK(tBram.tClient.Walk(nLast) && Soon([&] { return g_p->nValue == nLast; }));
            tWay.m_bCutNow = true;
            CHECK(Soon([&] { return tBram.Got(Event::Lost); }));
        }
        tBram.p->Leave();
        CHECK(Soon([&] { return tBram.p->IsOver(); }) && Get(kOwnFile) != Made3(nLast));
        Next(nStep + 3);
        if (!Reached(nStep + 4))
            return;
        const std::vector<NoteInfo> a = NotesNow();
        CHECK(a.size() == 1);
        const Collected t = a.empty() ? Collected{} : tBram.Collect(nPort, a[0].nId);
        CHECK(t.eWhat == Collected::Delivered && Get(kOwnFile) == Made3(nLast));
        if (t.eWhat != Collected::Delivered)
            printf("  collected: %d %s\n", int(t.eWhat), t.sWhy.c_str());
        CHECK(Soon([&] { return tBram.p->IsOver(); }) && NotesNow().empty());
    }
    Next(13);
    // The host has no memory for one more player: nothing was played, nothing is kept, and later it works.
    if (!Reached(14))
        return;
    CHECK(tBram.Try(nPort, Entry::Pin, g_p->szPin) == Verdict::Welcome);
    CHECK(Soon([&] { return tBram.Got(Event::Lost) && tBram.p->IsOver(); }) && NotesNow().empty() && Get(kOwnFile) == Made3(21));
    Next(15);
    if (!Reached(16))
        return;
    CHECK(fnJoin(nPort) && fnSave(31) == SaveState::Written);
    CheckLeft(SaveState::Written, 32, 0, tBram.Leave(32));
    const auto fnCollect = [&](uint32_t nGold) {
        const std::vector<NoteInfo> a = NotesNow();
        const Collected t = a.size() == 1 ? tBram.Collect(nPort, a[0].nId) : Collected{};
        CHECK(t.eWhat == Collected::Delivered || t.eWhat == Collected::Nothing);
        CHECK(Soon([&] { return tBram.p->IsOver(); }) && Get(kOwnFile) == Made3(nGold) && NotesNow().empty());
    };
    // The guest's disk is so slow that the player no longer waits for the last save: it still gets there, and the host is told later.
    CHECK(fnJoin(nPort) && fnSave(41) == SaveState::Written);
    Next(17);
    if (!Reached(18))
        return;
    {
        const uint32_t nBefore = tBram.p->LastSave().nNumber;
        tBram.tClient.Walk(42);
        tBram.tClient.Leave();
        const int nAsk = tBram.p->AskSave();
        CHECK(Soon([&] { return g_p->nValue == 42; }));
        std::unique_lock<std::recursive_mutex> tHeld(OnDisk::OneAtATime());
        Next(19);
        CHECK(Soon([&] { return tBram.p->LastSave().nNumber > nBefore; }));
        CHECK(tBram.p->WaitSave(nAsk, 300) == SaveState::Building && Get(kOwnFile) == Made3(41));
        tBram.p->Leave();
        usleep(300000);
        CHECK(!tBram.p->IsOver());
        tHeld.unlock();
        CHECK(Soon([&] { return tBram.p->IsOver(); }));
        CheckLeft(SaveState::Written, 42, 1, tBram.p->WaitSave(nAsk, 0));
    }
    fnCollect(42);
    // The same with the host's disk: the save never came, and is fetched.
    CHECK(fnJoin(nPort) && fnSave(51) == SaveState::Written);
    Next(21);
    if (!Reached(22))
        return;
    CheckLeft(SaveState::Building, 51, 1, tBram.Leave(52, milliseconds(300)));
    Next(23);
    if (!Reached(24))
        return;
    fnCollect(52);
    Next(25);
}

void HostsPhone() {
    setenv("D2_INSTALL_DIR", g_sRoot.c_str(), 1);
    Put("Save/Maira.d2s", Made3(0, "Maira"));
    Server::m_fnPlay = [](Bytes* pa, uint32_t n) {
        const Owner t = OwnerOf(*pa);
        *pa = Made3(n, t.sName);
        if (t.sName == "Bram")
            g_p->nValue = n;
    };
    Hosting tHost(true, OurGame(), "Maira");
    CHECK(tHost.eOpened == Verdict::Welcome);
    if (tHost.eOpened != Verdict::Welcome)
        return;
    tHost.Start();
    const Shown tShown = tHost.Show();
    strncpy(g_p->szPin, tShown.sPin.c_str(), sizeof g_p->szPin - 1);
    g_p->nPort = tShown.nPort;
    Next(1);
    for (const int nRound : {0, 1}) {
        const int nStep = 3 + 5 * nRound;
        CHECK(Soon([&] { return tHost.pServer->m_nLeft == 1 + nRound && tHost.Seated() == 1; }, 40000));
        Next(nStep);
        if (!Reached(nStep + 1))
            return;
        std::unique_ptr<Stranger> pCleo;
        {
            std::unique_lock<std::recursive_mutex> tHeld(OnDisk::OneAtATime(), std::defer_lock);
            if (nRound == 1)
                tHeld.lock();
            Next(nStep + 2);
            if (!Reached(nStep + 3))
                return;
            CHECK(Soon([&] { return tHost.Seated() == 1; }));
            if (nRound == 1) {
                pCleo = std::make_unique<Stranger>(tShown.nPort);
                const Bytes aCharacter = Made3(0, "Cleo");
                Wire::Hello tHello = Stranger::Hello("Cleo");
                tHello.nClass = aCharacter[0x28];
                tHello.nLevel = aCharacter[0x2B];
                tHello.nStatus = Number(aCharacter, 0x24);
                tHello.nMade = Number(aCharacter, 0x2C);
                CHECK(pCleo->InWithPin(tShown.sPin));
                pCleo->Say(tHello);
                CHECK(pCleo->Answer() == Verdict::Welcome);
                pCleo->p->SetStage(Wire::Stage::Upload);
                Wire::SeatGiven tSeat;
                CHECK(pCleo->Upload(aCharacter, &tSeat) && tSeat.nSeat == 1);
                pCleo->Say(Wire::Ready{});
                CHECK(Soon([&] { return tHost.StateOf("Cleo") == Seat::Joining; }));
            }
        }
        Next(nStep + 4);
    }
    CHECK(Reached(13) && Soon([&] {
        const std::vector<Undelivered> a = ListUndelivered();  // Cleo confirms nothing: one of hers may be there
        return std::none_of(a.begin(), a.end(), [](const Undelivered& t) { return t.sCharacter == "Bram"; });
    }));
    CHECK(Soon([&] { return tHost.Seated() == 1; }, 40000));
    g_bNoMemoryToJoin = true;
    Next(14);
    CHECK(Reached(15) && Soon([&] { return tHost.Seated() == 1; }));
    g_bNoMemoryToJoin = false;
    const SaveState eOwn = tHost.p->WaitSave(tHost.p->AskSave(), 15000);  // the frames of the others are taken all the same
    CHECK(eOwn == SaveState::OnHost || eOwn == SaveState::Written);
    Next(16);
    for (const int nStep : {17, 21}) {
        if (!Reached(nStep))
            return;
        {
            std::unique_lock<std::recursive_mutex> tHeld(OnDisk::OneAtATime());
            Next(nStep + 1);
            if (!Reached(nStep + 2))
                return;
        }
        if (nStep == 21) {
            CHECK(Soon([&] { return tHost.Seated() == 1; }));
            Next(nStep + 3);
        }
    }
    CHECK(Reached(25));
}

}  // namespace

int main() {
    setvbuf(stdout, nullptr, _IOLBF, 0);
    signal(SIGXFSZ, SIG_IGN);
    Fog::Src::D2Net::SentPacketLogClear();  // builds the game's tables
    if (!RaiseLoopback() || !Win32Posix::Wifi::Tls::StartCrypto()) {
        printf("FAIL: needs unshare -rn\n");
        return 2;
    }
    // In memory: a real disk that stops for seconds, because of other programs, goes over the time limits of the game itself.
    CHECK(chdir("/dev/shm") == 0);
    MakeWorld("wifi-joint-test");
    void* const p = mmap(nullptr, sizeof(Talk), PROT_READ | PROT_WRITE, MAP_SHARED | MAP_ANONYMOUS, -1, 0);
    CHECK(p != MAP_FAILED);
    g_p = new (p) Talk;
    NewPhone();
    fflush(nullptr);
    const pid_t nGuest = fork();
    if (nGuest == 0) {
        prctl(PR_SET_PDEATHSIG, SIGKILL);
        g.nNextAddress = 0x7F030001;
        NewPhone();
        GuestsPhone();
        g_p->bFailed = g_p->bFailed || g_nFailures;
        fflush(nullptr);
        _exit(std::min(g_nFailures, 100));
    }
    HostsPhone();
    g_p->bFailed = g_p->bFailed || g_nFailures;
    int nStatus = 0;
    waitpid(nGuest, &nStatus, 0);
    CHECK(WIFEXITED(nStatus) && WEXITSTATUS(nStatus) == 0);
    return EndWorld();
}
