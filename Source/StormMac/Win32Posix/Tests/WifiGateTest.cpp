// Wi-Fi play: gate against gate over the loopback, with stand-ins for the disk, the server and the clients (WifiGateBed.h).
// d2_wifi_gate_test GROUP [PART/PARTS], inside unshare -rn.
#include <dirent.h>
#include <fcntl.h>

#include <cstdio>
#include <new>

#include "mbedtls/ssl.h"
#include "Source/StormMac/Win32Posix/Tests/WifiGateBed.h"

static void* Give(size_t n) {
    long& nAt = Win32Posix::Wifi::t_nNoMemoryAt;
    return nAt > 0 && --nAt == 0 ? nullptr : malloc(n ? n : 1);
}
void* operator new(size_t n) {
    void* const p = Give(n);
    if (!p)
        throw std::bad_alloc();
    return p;
}
void* operator new[](size_t n) { return operator new(n); }
void* operator new(size_t n, const std::nothrow_t&) noexcept { return Give(n); }
void* operator new[](size_t n, const std::nothrow_t&) noexcept { return Give(n); }
void operator delete(void* p) noexcept { free(p); }
void operator delete(void* p, size_t) noexcept { free(p); }
void operator delete[](void* p) noexcept { free(p); }
void operator delete[](void* p, size_t) noexcept { free(p); }

using namespace Win32Posix::Wifi;
using namespace Win32Posix::Wifi::Half;

// Channel::Handshake, wrapped by the linker: g_fnMoment runs on the host's thread before the n-th step from now; the end of a handshake counts as one.
static std::function<void()> g_fnMoment;
static std::atomic<int> g_nToMoment{0};
static std::atomic<bool> g_bHostDone{false};
static const std::thread::id g_tTest = std::this_thread::get_id();
static void CountToMoment() {
    if (g_nToMoment > 0 && std::this_thread::get_id() != g_tTest && --g_nToMoment == 0)
        g_fnMoment();
}

// The n-th step of the library's handshake from now, or its n-th request for memory, fails on the host's side.
enum class Breaks { Nothing, Step, Memory };
static std::atomic<Breaks> g_eBreaks{Breaks::Nothing};
static std::atomic<int> g_nToBreak{0};
static thread_local bool t_bHostShakes = false;
static bool BreaksNow(Breaks e) { return t_bHostShakes && g_eBreaks == e && g_nToBreak > 0 && --g_nToBreak == 0; }
extern "C" void* __real_calloc(size_t, size_t);
extern "C" void* __wrap_calloc(size_t n, size_t nSize) { return BreaksNow(Breaks::Memory) ? nullptr : __real_calloc(n, nSize); }
extern "C" int __real_mbedtls_ssl_handshake_step(mbedtls_ssl_context*);
extern "C" int __wrap_mbedtls_ssl_handshake_step(mbedtls_ssl_context* p) { return BreaksNow(Breaks::Step) ? MBEDTLS_ERR_SSL_INTERNAL_ERROR : __real_mbedtls_ssl_handshake_step(p); }
using ChannelPtr = std::unique_ptr<Tls::Channel>;
ChannelPtr RealForHost(Tls::HostSide, Tls::Io&, Tls::Limits) __asm__("__real__ZN10Win32Posix4Wifi3Tls7Channel7ForHostENS1_8HostSideERNS1_2IoENS1_6LimitsE");
ChannelPtr ForHost(Tls::HostSide, Tls::Io&, Tls::Limits) __asm__("__wrap__ZN10Win32Posix4Wifi3Tls7Channel7ForHostENS1_8HostSideERNS1_2IoENS1_6LimitsE");
ChannelPtr ForHost(Tls::HostSide tSide, Tls::Io& tIo, Tls::Limits tLimits) {
    t_bHostShakes = std::this_thread::get_id() != g_tTest;
    ChannelPtr p = RealForHost(std::move(tSide), tIo, tLimits);
    t_bHostShakes = false;
    return p;
}

extern "C" Tls::Channel::Step __real__ZN10Win32Posix4Wifi3Tls7Channel9HandshakeEv(Tls::Channel*);
extern "C" Tls::Channel::Step __wrap__ZN10Win32Posix4Wifi3Tls7Channel9HandshakeEv(Tls::Channel* p) {
    CountToMoment();
    t_bHostShakes = std::this_thread::get_id() != g_tTest;
    const Tls::Channel::Step e = __real__ZN10Win32Posix4Wifi3Tls7Channel9HandshakeEv(p);
    t_bHostShakes = false;
    if (e == Tls::Channel::Step::Done) {
        g_bHostDone = g_bHostDone || std::this_thread::get_id() != g_tTest;
        CountToMoment();
    }
    return e;
}

namespace {

size_t g_nPart = 0, g_nParts = 1;

// A checker's own cost is no delay of the gate.
#if defined(__SANITIZE_ADDRESS__) || defined(__SANITIZE_THREAD__)
constexpr bool kChecked = true;
#elif defined(__has_feature)
#if __has_feature(address_sanitizer) || __has_feature(thread_sanitizer)
constexpr bool kChecked = true;
#else
constexpr bool kChecked = false;
#endif
#else
constexpr bool kChecked = false;
#endif

std::string Wrong(std::string s) {
    s[0] = s[0] == '9' ? '0' : char(s[0] + 1);
    return s;
}

template <class F> void With(const F& fn) {
    const Win32Posix::Wifi::Guard tLock(g.t);
    fn();
}

template <class F> bool WithResult(const F& fn) {
    const Win32Posix::Wifi::Guard tLock(g.t);
    return fn();
}

size_t Holds(Device::Need eNeed) {
    const Win32Posix::Wifi::Guard tLock(g.t);
    return size_t(std::count_if(g.aHolds.begin(), g.aHolds.end(), [&](const auto& t) { return t.first == eNeed; }));
}
Device::Need LastHold() {
    const Win32Posix::Wifi::Guard tLock(g.t);
    return g.aHolds.empty() ? Device::Need::None : g.aHolds.back().first;
}

// ---- what the whole process has ----

void TestReady() {
    std::string sWhy = "?";
    Game tGame;
    CHECK(!IsReady(&sWhy) && sWhy.empty() && !Tables() && !Ours(&tGame) && Now() == Role::None);
    g.nFailingLoads = 1;
    Prepare();
    CHECK(Soon([&] { return !IsReady(&sWhy) && !sWhy.empty(); }) && sWhy == "no tables" && !Tables() && !Ours(&tGame));
    // Asked again, it tries again, once.
    for (int i = 0; i < 5; i++)
        Prepare();
    CHECK(Soon([&] { return IsReady(&sWhy); }) && sWhy.empty() && g.nLoads == 2);
    const auto p = Tables();
    Prepare();
    CHECK(p && Tables() == p && g.nLoads == 2);
    CHECK(Ours(&tGame) && tGame.sGame == "Diablo II" && tGame.sPatchSha.empty() && tGame.sAppVersion == D2_APP_VERSION);
    CHECK(tGame.nProtocol == kProtocol && tGame.nRules == kRules && tGame.tData[0] == 7);
    CHECK(TakeClientSocket() == -1 && Now() == Role::None);
    CHECK(Report().sAppVersion == D2_APP_VERSION);
}

// The same through WifiPlay.h, as the screens and the engine see it.
void TestPlay() {
    std::string sWhy;
    Prepare();
    CHECK(Soon([&] { return IsReady(&sWhy); }));
    Game tGame = OurGame();
    CHECK(Ours(&tGame));
    With([] { g.aFiles["Bram"] = Character("Bram", 1); });
    Verdict eVerdict{};
    TheHost().Open(tGame, true, "Bram", false);
    CHECK(Soon([&] { return TheHost().Opened(&eVerdict, &sWhy); }) && eVerdict == Verdict::Welcome && Now() == Role::Host);
    TheHost().Open(tGame, true, "Bram", false);
    CHECK(TheHost().Opened(&eVerdict, &sWhy) && eVerdict == Verdict::Failed && !sWhy.empty());
    const int nSocket = TakeClientSocket();
    CHECK(nSocket >= 0 && TakeClientSocket() == -1);
    const Arrival tArrival = TheHost().TakeArrival();
    CHECK(tArrival.nSocket >= 0 && tArrival.nSeat == 0 && Number(tArrival.tBundle.aCharacter, kValueAt) == 1);
    close(tArrival.nSocket);
    close(nSocket);
    TheHost().Close(Event::Ended);
    CHECK(TheHost().Wanted() == World::End || Soon([&] { return TheHost().Wanted() == World::End; }));
    TheHost().HasStopped();
    int nSaved, nAll;
    CHECK(Soon([&] { return Now() == Role::None; }) && !TheHost().IsClosing(&nSaved, &nAll));
    CHECK(TheHost().Seats().size() == size_t(kMostPlayers) && TheHost().Seats()[0].eState == Seat::You);
    // The next one can only open when this one is through, so its last word to Android comes first.
    TheHost().Open(tGame, true, "Bram", false);
    CHECK(Soon([&] { return TheHost().Opened(&eVerdict, &sWhy); }));
    if (eVerdict == Verdict::Failed) {
        CHECK(Soon([&] { return TheHost().Open(tGame, true, "Bram", false), usleep(20000), TheHost().Opened(&eVerdict, &sWhy) && eVerdict == Verdict::Welcome; }));
    }
    CHECK(eVerdict == Verdict::Welcome && LastHold() == Device::Need::Hosting && Holds(Device::Need::None) == 1);
    TheHost().Close(Event::Ended);
    TheHost().HasStopped();
    CHECK(Soon([] { return LastHold() == Device::Need::None; }));
    // The guest's side alone: nobody there.
    With([] { g.aFiles["Maira"] = Character("Maira", 1); });
    tGame.nAddress = kHere;
    tGame.nPort = 9;
    TheGuest().Join(tGame, Entry::Pin, "1234", "Maira", false);
    CHECK(Soon([&] { return TheGuest().Result(&eVerdict, &sWhy); }) && eVerdict == Verdict::Silent && Now() == Role::None);
    TheGuest().Leave();
}

// ---- one guest, from opening to leaving ----

void OneGuest(bool bPin) {
    Hosting tHost(bPin);
    CHECK(tHost.eOpened == Verdict::Welcome && tHost.p->IsOpen() && g.nAnswerers == 1 && LastHold() == Device::Need::Hosting);
    const Shown tShown = tHost.Show();
    CHECK(tShown.sPin.size() == (bPin ? 4 : 0) && tShown.sAddress == "127.0.0.1" && tShown.nPort == kPort && !tShown.bFull && !tShown.bAddressOnly);
    tHost.Start();
    tHost.pServer->m_bEcho = true;
    CHECK(tHost.tOwn.Walk(77) && Soon([&] { return tHost.tOwn.Heard("77"); }));
    Phone tMaira("Maira");
    tMaira.Begin(tShown.nPort, bPin ? Entry::Pin : Entry::HostAsks, tShown.sPin);
    if (!bPin) {
        CHECK(Soon([&] { return tHost.StateOf("Maira") == Seat::Asks; }) && tHost.Got(Event::Asks));
        tHost.p->Admit(1, true);
    }
    CHECK(tMaira.Result() == Verdict::Welcome && tMaira.p->IsIn());
    Game tGame;
    CHECK(tMaira.p->Joined(&tGame) && tGame.sHost == "Bram" && tGame.nAddress == kHere);
    CHECK(tHost.StateOf("Maira") == Seat::Joining);
    CHECK(tMaira.Enter() && Soon([&] { return tHost.StateOf("Maira") == Seat::Playing && tHost.Got(Event::Joined); }));
    CHECK(Soon([] { return WithResult([] { return g.nGuestHolds == 1; }); }));
    // Somebody new: everybody is saved soon, and the note stays while anything may still come.
    CHECK(Soon([&] { return tMaira.Got(Event::Save); }) && FileValue("Maira") == 5 && Notes() == 1);
    CHECK(tMaira.tClient.Walk(1234) && Soon([&] { return tMaira.tClient.Heard("1234"); }));
    const int nAsk = tMaira.p->AskSave();
    CHECK(nAsk > 0 && tMaira.p->WaitSave(nAsk, 8000) == SaveState::Written && FileValue("Maira") == 1234);
    // The host's own ask.
    CHECK(tHost.tOwn.Walk(88));
    CHECK(tHost.p->WaitSave(tHost.p->AskSave(), 8000) == SaveState::Written && FileValue("Bram") == 88);
    // Something changes hands, and right after it the guest leaves: its file has that before anybody says "written".
    CHECK(tMaira.Leave(4321) == SaveState::Written && FileValue("Maira") == 4321);
    CHECK(Notes() == 0 && KeptSaves() == 0 && !tMaira.p->IsIn());
    CHECK(tMaira.p->LastSave().eState == SaveState::Written && !tMaira.Got(Event::Lost));
    CHECK(tMaira.tClient.HasEnded());
    CHECK(Soon([&] { return tHost.Seated() == 1 && tHost.Got(Event::Left); }) && !tHost.Got(Event::Lost));
    // The host ends it.
    tHost.p->Close(Event::Ended);
    CHECK(Soon([&] { return tHost.p->IsOver() && tHost.pServer->m_bEnded; }) && tHost.tOwn.HasEnded());  // the server says so before it notes it
    CHECK(g.nAnswerers == 0 && LastHold() == Device::Need::None && Holds(Device::Need::Ending) == 1);
}

void TestOne() { OneGuest(true); }
void TestAsks() {
    OneGuest(false);
    Hosting tHost(false);
    tHost.Start();
    const uint16_t nPort = tHost.Show().nPort;
    // No. And from that address not again for a minute.
    Phone tMaira("Maira");
    tMaira.fnNow = BootNow;
    g.nFixedAddress = 0x7F000101;
    tMaira.Begin(nPort, Entry::HostAsks);
    CHECK(Soon([&] { return tHost.StateOf("Maira") == Seat::Asks; }));
    tHost.p->Admit(1, false);
    CHECK(tMaira.Result() == Verdict::HostSaidNo && tMaira.Try(nPort, Entry::HostAsks) == Verdict::WaitAMinute);
    g.nFixedAddress = 0;
    // Three may wait, a fourth not; after a minute without an answer it is a no.
    std::vector<std::unique_ptr<Phone>> a;
    for (const char* sz : {"Anna", "Cleo", "Dora", "Edda"}) {
        a.push_back(std::make_unique<Phone>(sz));
        a.back()->fnNow = BootNow;
        a.back()->Begin(nPort, Entry::HostAsks);
        if (a.size() < 4)
            CHECK(Soon([&] { return tHost.StateOf(sz) == Seat::Asks; }));
    }
    CHECK(a[3]->Result() == Verdict::WaitAMinute);
    for (const Seat& t : tHost.p->Seats())
        CHECK(t.eState != Seat::Asks || (t.nSecondsLeft > 50 && t.nSecondsLeft <= 60));
    // The guests' clock doesn't jump: they hear it from the host.
    g_nJump += 60500;
    tHost.p->ClockChanged();
    for (int i = 0; i < 3; i++)
        CHECK(a[size_t(i)]->Result() == Verdict::HostSaidNo);
    CHECK(tHost.Seated() == 1);
    g.nFixedAddress = 0x7F000102;
    tMaira.Begin(nPort, Entry::HostAsks);
    CHECK(Soon([&] { return tHost.StateOf("Maira") == Seat::Asks; }));
    tHost.Jump(milliseconds(60500));
    CHECK(tMaira.Result() == Verdict::HostSaidNo && tMaira.Try(nPort, Entry::HostAsks) == Verdict::WaitAMinute);
    // The minute is over in the middle of whatever the host does just then: it is the same no.
    for (int n = 1; n <= 24; n++) {
        g.nFixedAddress = 0x7F000110 + uint32_t(n);
        tMaira.Begin(nPort, Entry::HostAsks);
        CHECK(Soon([&] { return tHost.StateOf("Maira") == Seat::Asks; }));
        g_nReadings = n;
        CHECK(Soon([&] { return tHost.p->ClockChanged(), tMaira.p->Result(&tMaira.eResult, &tMaira.sWhy); }));
        CHECK(g_nReadings == 0 && tMaira.eResult == Verdict::HostSaidNo && tMaira.Try(nPort, Entry::HostAsks) == Verdict::WaitAMinute);
    }
    g.nFixedAddress = 0;
}

// ---- every no ----

void TestVerdicts() {
    Hosting tHost;
    tHost.Start();
    const Shown tShown = tHost.Show();
    const auto fnTry = [&](const std::string& sName, const std::function<void(Phone*)>& fnChange) {
        Phone t(sName);
        fnChange(&t);
        const Verdict e = t.Try(tShown.nPort, Entry::Pin, tShown.sPin);
        CHECK(Soon([&] { return t.p->IsOver(); }));
        return e;
    };
    CHECK(fnTry("Maira", [](Phone* p) { p->tOwn.nRules++; }) == Verdict::OldHost);
    CHECK(fnTry("Maira", [](Phone* p) { p->tOwn.nRules--; }) == Verdict::OldGuest);
    CHECK(fnTry("Maira", [](Phone* p) { p->tOwn.sPatchSha = std::string(64, 'a'), p->tOwn.sGame = "A mod"; }) == Verdict::OtherGame);
    CHECK(fnTry("Maira", [](Phone* p) { p->tOwn.sPatchSha = std::string(64, 'a'); }) == Verdict::OtherData);
    CHECK(fnTry("Maira", [](Phone* p) { p->tOwn.tData[3] = 1; }) == Verdict::OtherData);
    CHECK(fnTry("Maira", [](Phone*) { With([] { g.aFiles["Maira"][0x24] |= 4; }); }) == Verdict::Hardcore);
    CHECK(fnTry("Maira", [](Phone*) { With([] { g.aFiles["Maira"][0x24] = 0; }); }) == Verdict::NeedsExpansion);
    CHECK(fnTry("Maira", [](Phone*) { With([] { SetNumber(&g.aFiles["Maira"], kValueAt, 0xBAD); }); }) == Verdict::BadSave);
    CHECK(fnTry("Maira", [](Phone*) { With([] { g.bCantNote = true; }); }) == Verdict::NoSpaceHere);
    With([] { g.bCantNote = false; });
    CHECK(fnTry("Bram", [](Phone*) {}) == Verdict::NameTaken);
    CHECK(fnTry("Maira", [](Phone*) { With([] { g.bHasNewer = true; }); }) == Verdict::CollectFirst);
    With([] { g.bHasNewer = false; });
    CHECK(tHost.Seated() == 1);
    Phone tMaira("Maira");
    CHECK(tMaira.Try(tShown.nPort, Entry::Pin, Wrong(tShown.sPin)) == Verdict::WrongPin);
    CHECK(tMaira.Try(tShown.nPort, Entry::Pin, "") == Verdict::WrongPin);
    CHECK(tMaira.Try(tShown.nPort, Entry::HostAsks) == Verdict::Failed && !tMaira.sWhy.empty());
    CHECK(tMaira.Try(tShown.nPort, Entry::Again) == Verdict::Removed);
    CHECK(tMaira.Try(9, Entry::Pin, "1234") == Verdict::Silent);
    tHost.p->SetClosed(true);
    CHECK(Soon([&] { return tHost.Show().bClosed; }) && tMaira.Try(tShown.nPort, Entry::Pin, tShown.sPin) == Verdict::Closed);
    tHost.p->SetClosed(false);
    CHECK(Soon([&] { return !tHost.Show().bClosed; }) && tHost.Show().sPin.size() == 4);
    With([] { g.aInterfaces[0].nAddress = 0xC0000201; });
    CHECK(tMaira.Try(tShown.nPort, Entry::Pin, "1234") == Verdict::NotLocal);
    With([] { g.aInterfaces.clear(); });
    CHECK(tMaira.Try(tShown.nPort, Entry::Pin, "1234") == Verdict::NoWifi);
    With([] { g.aInterfaces = {{"lo", kHere, 0xFF000000, false, 0}}; });
    // Another protocol, in the plain bytes and, behind somebody who changed those, inside.
    for (const int nMore : {-1, 1}) {
        Stranger t(tShown.nPort);
        Wire::Plain tPlain;
        tPlain.nProtocol = uint16_t(int(kProtocol) + nMore);
        CHECK(t.Door(tPlain) && t.tAnswer.eAnswer == Wire::Door::OtherProtocol && t.tAnswer.nProtocol == kProtocol);
        Stranger tInside(tShown.nPort);
        CHECK(tInside.InWithPin(tHost.Show().sPin));
        Wire::Hello tHello = Stranger::Hello("Maira");
        tHello.nProtocol = uint32_t(int(kProtocol) + nMore);
        tInside.Say(tHello);
        CHECK(tInside.Answer() == (nMore < 0 ? Verdict::OldGuest : Verdict::OldHost));
    }
    for (const Wire::Case eCase : {Wire::Case(0), Wire::Case(9), Wire::Case::HostAsks}) {
        Stranger t(tShown.nPort);
        Wire::Plain tPlain;
        tPlain.eCase = eCase;
        CHECK(t.Door(tPlain) && t.tAnswer.eAnswer == Wire::Door::OtherCase);
    }
    // A bundle 0 that isn't what the hello said.
    for (int nWhat = 0; nWhat < 3; nWhat++) {
        Stranger t(tShown.nPort);
        CHECK(t.InWithPin(tHost.Show().sPin));
        t.Say(Stranger::Hello("Maira"));
        CHECK(t.Answer() == Verdict::Welcome);
        Bytes a = Character(nWhat == 0 ? "Mairb" : "Maira");
        a[0x2B] = uint8_t(a[0x2B] + (nWhat == 1));
        a[0x24] = uint8_t(a[0x24] | (nWhat == 2 ? 8 : 0));
        Wire::SeatGiven tSeat;
        CHECK(!t.Upload(a, &tSeat) && t.p->Is() == Wire::Kind::Answer);
    }
    CHECK(Soon([&] { return tHost.Seated() == 1; }));
}

// The rules of the door and of the hello, each where it is looked at first.
void TestRules() {
    Hosting tHost;
    tHost.Start();
    const uint16_t nPort = tHost.Show().nPort;
    const auto fnDoor = [&](const Wire::Plain& tPlain = {}) {
        Stranger t(nPort);
        CHECK(t.Door(tPlain));
        return t.tAnswer.eAnswer;
    };
    const auto fnRest = [&] { tHost.Jump(seconds(1)); };  // new connections are counted
    // A host that is closed says so before a PIN is tried, and to one who has given the right PIN before it closed.
    {
        Stranger t(nPort), tShakes(nPort);
        const std::string sPin = tHost.Show().sPin;
        CHECK(t.InWithPin(sPin) && tShakes.Door({}) && tShakes.tAnswer.eAnswer == Wire::Door::GoOn);
        tHost.p->SetClosed(true);
        CHECK(Soon([&] { return tHost.Show().bClosed; }) && fnDoor() == Wire::Door::Closed);
        t.Say(Stranger::Hello("Maira"));
        CHECK(t.Answer() == Verdict::Closed);
        // Open again, with a new PIN: the old one is over in the middle of the handshake.
        tHost.p->SetClosed(false);
        CHECK(Soon([&] { return tHost.Show().sPin != sPin; }) && !tShakes.Shake(Tls::GuestSide{Tls::Entry::Pin, sPin, {}}));
    }
    // An older save is still kept: said before the character comes.
    With([] { g.bHasNewer = true; });
    {
        Stranger t(nPort);
        CHECK(t.InWithPin(tHost.Show().sPin));
        t.Say(Stranger::Hello("Maira"));
        CHECK(t.Answer() == Verdict::CollectFirst);
    }
    With([] { g.bHasNewer = false; });
    fnRest();
    // Less than a character; a stash that was announced and isn't there.
    for (const bool bShort : {true, false}) {
        Stranger t(nPort);
        CHECK(t.InWithPin(tHost.Show().sPin));
        Wire::Hello tHello = Stranger::Hello("Maira");
        tHello.bStash = !bShort;
        t.Say(tHello);
        CHECK(t.Answer() == Verdict::Welcome);
        Bytes a = Character("Maira");
        a.resize(bShort ? 0x40 : a.size());
        Wire::SeatGiven tSeat;
        Wire::Answer tAnswer;
        CHECK(!t.Upload(a, &tSeat) && t.p->Is() == Wire::Kind::Answer && Wire::Read(t.p->Content().data(), t.p->Content().size(), &tAnswer) && tAnswer.eVerdict == Verdict::BadSave);
    }
    // The secret opens the door for its own character only.
    Phone tMaira("Maira");
    CHECK(tMaira.Join(tHost));
    {
        Stranger t(nPort);
        CHECK(t.In(Wire::Case::Again, {Tls::Entry::Again, "", *tMaira.p->EntrySecret()}));
        t.Say(Stranger::Hello("Rogue"));
        CHECK(t.Answer() == Verdict::Removed && tHost.StateOf("Maira") == Seat::Playing);
    }
    fnRest();
    // A kept save goes away in the middle of Collect's handshake.
    {
        Secret tSecret;
        tSecret.aId.fill(9);
        tSecret.aKey.fill(8);
        With([&] { g.aKept[tSecret.aId] = {tSecret, {}, {}}; });
        std::unique_ptr<Stranger> p;
        Wire::Plain tPlain;
        tPlain.eCase = Wire::Case::Collect;
        Tls::Channel::Step e = Tls::Channel::Step::Done;
        // Once more if the host was so quick that there was no middle.
        for (int i = 0; i < 20 && e != Tls::Channel::Step::WantRead; i++) {
            fnRest();
            p = std::make_unique<Stranger>(nPort);
            CHECK(p->Door(tPlain) && p->p->Begin(Tls::GuestSide{Tls::Entry::Collect, "", tSecret}, {}));
            while ((e = p->p->Channel().Handshake()) == Tls::Channel::Step::More) {}
        }
        CHECK(e == Tls::Channel::Step::WantRead);
        Stranger& t = *p;
        t.Wait();  // the host's answer: it has looked for the key
        With([&] { g.aKept.erase(tSecret.aId); });
        while ((e = t.p->Channel().Handshake()) != Tls::Channel::Step::Done && e != Tls::Channel::Step::Failed)
            t.Wait();
        CHECK(e == Tls::Channel::Step::Done);
        t.p->SetStage(Wire::Stage::Collect);
        t.p->Send(Wire::CollectAsk{});
        t.p->Flush();
        Wire::Kind eKind;
        CHECK(!t.Next(&eKind));
    }
    // Ten at once and then ten in a second, however many come.
    {
        fnRest();
        std::vector<std::unique_ptr<Stranger>> a;
        const Time tStart = BootNow();
        for (int i = 0; i < 26; i++) {
            a.push_back(std::make_unique<Stranger>(nPort));
            CHECK(a.back()->Send(Bytes(8, 'x')));
        }
        usleep(300000);
        int nHeard = 0;
        for (const auto& t : a) {
            uint8_t n;
            const ssize_t nGot = recv(t->p->Get(), &n, 1, MSG_DONTWAIT);
            nHeard += nGot == 0 || (nGot < 0 && errno != EAGAIN);
        }
        const auto nMs = std::chrono::duration_cast<milliseconds>(BootNow() - tStart).count();
        printf("  %d of 26 looked at after %d ms\n", nHeard, int(nMs));
        CHECK(nHeard >= 8 && nHeard <= 11 + int(nMs / 100));
        tHost.Jump(seconds(1));
        for (int i = 0; i < 8; i++) {
            usleep(50000);
            tHost.Jump(seconds(1));
        }
    }
    // From another network, as over a phone's other connection: closed without a word.
    With([] { g.aInterfaces.clear(); });
    tHost.p->NoteNetwork();
    CHECK(Soon([] { return g.nAnswerers == 0; }));
    With([] { g.aInterfaces = {{"lo", kHere, 0xFFFFFF00, false, 0}}; });  // back, with the address from before
    tHost.p->NoteNetwork();
    CHECK(Soon([] { return g.nAnswerers == 1; }));
    With([] { g.aInterfaces = {{"lo", kHere, 0xFF000000, false, 0}}; });
    CHECK(!Stranger(tHost.Show().nPort, 0x7F000201).Door({}));
    CHECK(Stranger(tHost.Show().nPort, 0x7F000009).Door({}));
}

// A join is on its way when the host's phone goes into the background: five seconds to finish it, and no more.
void TestPauseJoin() {
    for (const bool bComes : {true, false}) {
        Hosting tHost;
        tHost.Start();
        Stranger t(tHost.Show().nPort);
        CHECK(t.InWithPin(tHost.Show().sPin));
        t.Say(Stranger::Hello("Maira"));
        CHECK(t.Answer() == Verdict::Welcome);
        tHost.p->Pause();
        CHECK(Soon([&] { return tHost.Show().nAwayLeft > 0; }));
        Wire::SeatGiven tSeat;
        CHECK(t.Upload(Character("Maira"), &tSeat));
        if (bComes) {
            t.Say(Wire::Ready{});
            t.p->SetStage(Wire::Stage::Play);
            Bytes a(37);
            a[0] = 0x68, a[5] = 1, a[7] = 3, a[8] = 14;
            memcpy(&a[0x15], "Maira", 5);
            CHECK(t.p->SendEngine(Wire::Side::Guest, a.data(), a.size()) && t.p->SendEngine(Wire::Side::Guest, Bytes{0x6B}.data(), 1) && t.p->Flush());
            CHECK(Soon([&] { return tHost.p->Wanted() == World::Stop; }, 3000) && tHost.StateOf("Maira") == Seat::Playing);
        } else {
            usleep(100000);
            CHECK(tHost.p->Wanted() == World::Runs);
            tHost.Jump(milliseconds(5100));
            Wire::Kind e;
            CHECK(t.Next(&e) && Soon([&] { return tHost.p->Wanted() == World::Stop && tHost.Seated() == 1; }));
        }
    }
}

// What a host may say that no honest one says, and what the guest makes of it.
void TestOtherHost() {
    uint16_t nPort;
    const Socket tListen = ListenHere(&nPort);
    Phone tMaira("Maira");
    const auto fnOver = [&] {
        tMaira.p->Leave();
        CHECK(Soon([&] { return tMaira.p->IsOver(); }));
    };
    Wire::Plain tPlain;
    Wire::Hello tHello;
    // Another protocol.
    for (const int nMore : {-1, 1}) {
        tMaira.Begin(nPort, Entry::Pin, "1234");
        Stranger t(tListen);
        CHECK(t.Asked(&tPlain));
        tPlain.nProtocol = uint16_t(int(kProtocol) + nMore);
        tPlain.eAnswer = Wire::Door::OtherProtocol;
        t.p->SendPlain(tPlain);
        CHECK(tMaira.Result() == (nMore > 0 ? Verdict::OldGuest : Verdict::OldHost));
    }
    // Another case than the one that was asked for: nothing is tried.
    {
        tMaira.Begin(nPort, Entry::Pin, "1234");
        Stranger t(tListen);
        CHECK(t.Asked(&tPlain));
        tPlain.eCase = Wire::Case::HostAsks;
        t.p->SendPlain(tPlain);
        CHECK(tMaira.Result() == Verdict::Failed);
        uint8_t n;
        CHECK(Soon([&] { return recv(t.p->Get(), &n, 1, MSG_DONTWAIT) == 0; }));
    }
    // "Eight digits" to one who has eight: once more, and not for ever.
    {
        tMaira.Begin(nPort, Entry::Pin, "12345678");
        for (int i = 0; i < 2; i++) {
            Stranger t(tListen);
            CHECK(t.Asked(&tPlain));
            tPlain.eAnswer = Wire::Door::EightDigits;
            t.p->SendPlain(tPlain);
        }
        CHECK(tMaira.Result(2000) == Verdict::EightDigits);
    }
    // Welcome twice.
    {
        tMaira.Begin(nPort, Entry::HostAsks);
        Stranger t(tListen);
        CHECK(t.LetIn() && t.Get(Wire::Kind::Hello, &tHello));
        t.Say(Wire::Answer{Verdict::Welcome, OurGame()});
        t.Say(Wire::Answer{Verdict::Welcome, OurGame()});
        CHECK(tMaira.Result(2000) == Verdict::Failed);
    }
    const auto fnSeat = [&](Stranger* pt) {
        CHECK(pt->LetIn() && pt->Get(Wire::Kind::Hello, &tHello));
        pt->p->SetStage(Wire::Stage::Upload);
        pt->Say(Wire::Answer{Verdict::Welcome, OurGame()});
        pt->Say(Wire::SeatGiven{1, 1, {}, {}});
        Wire::Kind e;
        while (pt->Next(&e) && e != Wire::Kind::Ready) {}
        CHECK(e == Wire::Kind::Ready);
        pt->p->SetStage(Wire::Stage::Play);
    };
    // Leaving while the note is written: the host hears only of the end, so the seat is never used and the note goes.
    With([] { g.nNoteMs = 250, g.aNotes.clear(); });
    {
        tMaira.Begin(nPort, Entry::HostAsks);
        Stranger t(tListen);
        CHECK(t.LetIn() && t.Get(Wire::Kind::Hello, &tHello));
        t.p->SetStage(Wire::Stage::Upload);
        t.Say(Wire::Answer{Verdict::Welcome, OurGame()});
        t.Say(Wire::SeatGiven{1, 1, {}, {}});
        usleep(100000);
        tMaira.p->Leave();
        Wire::Kind e;
        Wire::Ended tEnded{};
        while (t.Next(&e) && (e == Wire::Kind::Bundle || e == Wire::Kind::Piece)) {}
        CHECK(e == Wire::Kind::Ended && Wire::Read(t.p->Content().data(), t.p->Content().size(), &tEnded) && tEnded.eWhy == Wire::Ended::Leaves);
        CHECK(!tMaira.p->IsIn());
        fnOver();
        CHECK(!tMaira.p->IsIn() && Notes() == 0);
    }
    With([] { g.nNoteMs = 0; });
    // The server's last packets cross with the end of the game: the last save still comes.
    {
        tMaira.Begin(nPort, Entry::HostAsks);
        Stranger t(tListen);
        fnSeat(&t);
        CHECK(tMaira.Result() == Verdict::Welcome);
        tMaira.tClient.Open(tMaira.p->TakeClientSocket());
        const Bytes aSaid = Frame(Said("late"));
        t.p->Send(Wire::Ended{Wire::Ended::HostEnded});
        CHECK(t.p->SendEngine(Wire::Side::Host, aSaid.data(), aSaid.size()));
        t.SayBundle(Character("Maira", 20), 1);
        Wire::Written tWritten;
        CHECK(t.Get(Wire::Kind::Written, &tWritten) && tWritten.nUpTo == 1 && FileValue("Maira") == 20);
        CHECK(tMaira.Got(Event::Ended) && !tMaira.Got(Event::Lost) && tMaira.tClient.HasEnded());
        fnOver();
    }
    // "All is confirmed" from before the newest save doesn't end the asking.
    {
        tMaira.Begin(nPort, Entry::HostAsks);
        Stranger t(tListen);
        fnSeat(&t);
        CHECK(tMaira.Result() == Verdict::Welcome);
        t.SayBundle(Character("Maira", 21), 4);
        Wire::Written tWritten;
        CHECK(t.Get(Wire::Kind::Written, &tWritten) && tWritten.nUpTo == 4 && FileValue("Maira") == 21);
        t.Say(Wire::AllConfirmed{3});
        usleep(50000);
        tMaira.p->AskSave();
        Wire::AskSave tAsk;
        CHECK(t.Get(Wire::Kind::AskSave, &tAsk) && Notes() > 0);
        // An older save after a newer one.
        t.SayBundle(Character("Maira", 19), 3);
        Wire::Ended tEnded;
        CHECK(t.Get(Wire::Kind::Ended, &tEnded) && tEnded.eWhy == Wire::Ended::BadMessage);
        CHECK(tMaira.Got(Event::Lost) && FileValue("Maira") == 21);
        fnOver();
    }
    {
        tMaira.Begin(nPort, Entry::HostAsks);
        Stranger t(tListen);
        fnSeat(&t);
        CHECK(tMaira.Result() == Verdict::Welcome);
        // A save whose number isn't the one that was announced.
        Bundle b;
        b.nHosting = b.nSeat = 1;
        b.nNumber = b.nFrame = 5;
        b.aCharacter = Character("Maira", 22);
        const auto pa = std::make_shared<Bytes>();
        CHECK(Pack(&b, pa.get()));
        t.p->Send(Wire::BundleHead{6, uint32_t(pa->size())});
        t.p->SendPieces(pa);
        CHECK(Soon([&] { return !t.p->Flush() || t.p->IsIdle(); }));
        Wire::Failed tFailed;
        Wire::Ended tEnded;
        CHECK(t.Get(Wire::Kind::Failed, &tFailed) && tFailed.nNumber == 6 && tFailed.eWhy == SaveState::Refused);
        CHECK(t.Get(Wire::Kind::Ended, &tEnded) && tEnded.eWhy == Wire::Ended::BadSave && FileValue("Maira") == 21);
        CHECK(tMaira.Got(Event::BadSave) && !tMaira.Got(Event::Lost));
        fnOver();
    }
    // Collect: what isn't taken is not said to be; and a host that begins again after "done" changes nothing.
    for (const bool bTakes : {false, true}) {
        With([&] {
            g.aNotes.clear();
            g.aNotes[7] = {{}, 0, "Maira"};
            g.eWeighs = bTakes ? Collected::Delivered : Collected::NotNow;
        });
        GuestHalf::Wish tWish = tMaira.Wish(nPort);
        tWish.bCollect = true;
        tWish.nNote = 7;
        GuestHalf tGuest(std::move(tWish), TestNow);
        Stranger t(tListen);
        CHECK(t.LetIn());
        t.p->SetStage(Wire::Stage::Collect);
        Bundle b;
        b.nHosting = b.nSeat = 1;
        b.nNumber = b.nFrame = 9;
        b.aCharacter = Character("Maira", 23);
        const auto pa = std::make_shared<Bytes>();
        CHECK(Pack(&b, pa.get()));
        Wire::CollectAnswer tAnswer;
        tAnswer.eHas = Wire::CollectAnswer::Bundle;
        tAnswer.nPacked = uint32_t(pa->size());
        t.p->Send(tAnswer);
        t.p->SendPieces(pa);
        CHECK(Soon([&] { return !t.p->Flush() || t.p->IsIdle(); }));
        Wire::Kind e;
        Wire::CollectDone tDone;
        CHECK(t.Next(&e) && e == Wire::Kind::CollectAsk && t.Next(&e) && e == Wire::Kind::CollectDone);
        CHECK(Wire::Read(t.p->Content().data(), t.p->Content().size(), &tDone) == Reading::Good);
        CHECK(bTakes ? tDone.eWhat == Wire::CollectDone::Taken && tDone.nUpTo == 9 : tDone.eWhat == Wire::CollectDone::Kept && tDone.nUpTo == 0);
        if (bTakes)
            t.Say(tAnswer);
        Collected tCollected;
        CHECK(Soon([&] { return tGuest.CollectResult(&tCollected); }, 2000) && tCollected.eWhat == (bTakes ? Collected::Delivered : Collected::NotNow));
        tGuest.Leave();
        CHECK(Soon([&] { return tGuest.IsOver(); }));
    }
    With([] { g.aNotes.clear(), g.eWeighs = Collected::Delivered; });
}

// ---- the PIN ----

void TestPin() {
    Hosting tHost;
    const Shown tShown = tHost.Show();
    const auto fnTry = [&](const std::string& sPin) {
        Phone t("Maira");
        const Verdict e = t.Try(tShown.nPort, Entry::Pin, sPin);
        CHECK(Soon([&] { return t.p->IsOver(); }));
        return e;
    };
    // Five from one address, then a minute.
    g.nFixedAddress = 0x7F000109;
    for (int i = 0; i < 5; i++)
        CHECK(fnTry(Wrong(tShown.sPin)) == Verdict::WrongPin);
    CHECK(fnTry(tShown.sPin) == Verdict::WaitAMinute);
    tHost.Jump(minutes(1));
    g.nFixedAddress = 0;
    for (int i = 0; i < 14; i++)
        CHECK(fnTry(Wrong(tShown.sPin)) == Verdict::WrongPin);
    CHECK(tHost.Show().sPin == tShown.sPin && fnTry(Wrong(tShown.sPin)) == Verdict::WrongPin);
    // The twentieth: a new one with eight digits, and everybody is told once.
    CHECK(Soon([&] { return tHost.Show().sPin.size() == 8; }) && tHost.Got(Event::PinIsLonger));
    g.nFixedAddress = 0x7F00010A;
    CHECK(fnTry(tShown.sPin) == Verdict::EightDigits && fnTry(tShown.sPin) == Verdict::WrongPin);
    g.nFixedAddress = 0x7F00010B;
    CHECK(fnTry(Wrong(tHost.Show().sPin)) == Verdict::WrongPin);  // told, and tried once
    g.nFixedAddress = 0;
}

// A join that fails is never tried again by itself, whatever failed; and a recorded one opens nothing.
void TestOnce() {
    Hosting tHost;
    tHost.Start();
    const Shown tShown = tHost.Show();
    Phone tMaira("Maira");
    {
        Relay tWay(tShown.nPort);
        CHECK(tMaira.Try(tWay.Port(), Entry::Pin, Wrong(tShown.sPin)) == Verdict::WrongPin);
        usleep(500000);
        CHECK(tWay.m_nOpened == 1);
    }
    int64_t nHandshake = 0;
    Bytes aTape;
    {
        Relay tWay(tShown.nPort);
        CHECK(tMaira.Try(tWay.Port(), Entry::Pin, tShown.sPin) == Verdict::Welcome);
        nHandshake = tWay.m_aPassed[0];
        CHECK(tMaira.Enter() && Soon([&] { return tHost.StateOf("Maira") == Seat::Playing; }) && tMaira.Leave() == SaveState::Written);
        const Win32Posix::Wifi::Guard tLock(tWay.m_tTape);
        aTape = tWay.m_aTape;
    }
    for (const int64_t nCut : {int64_t(8), int64_t(200), nHandshake / 2}) {
        Relay tWay(tShown.nPort);
        tWay.m_aCutAt[0] = nCut;
        CHECK(tMaira.Try(tWay.Port(), Entry::Pin, tShown.sPin) == Verdict::Failed);
        usleep(300000);
        CHECK(tWay.m_nOpened == 1);
    }
    for (int i = 0; i < 4; i++) {
        Stranger t(tShown.nPort);
        CHECK(t.Send(aTape));
        uint8_t a[256];
        CHECK(Soon([&] {
            t.Wait();
            const ssize_t n = recv(t.p->Get(), a, sizeof a, MSG_DONTWAIT);
            return n == 0 || (n < 0 && errno != EAGAIN);
        }));
    }
    CHECK(Soon([&] { return tHost.Seated() == 1; }) && tHost.Show().sPin == tShown.sPin && tHost.pServer->m_nPlayers == 2);
}

// The phone gets another address while it hosts, or loses the Wi-Fi for a while.
void TestNetwork() {
    Hosting tHost;
    tHost.Start();
    const std::string sPin = tHost.Show().sPin;
    With([] { g.aInterfaces.clear(); });
    tHost.p->NoteNetwork();
    CHECK(Soon([] { return g.nAnswerers == 0; }));
    With([] { g.aInterfaces = {{"lo", kHere + 1, 0xFF000000, false, 0}}; });
    tHost.p->NoteNetwork();
    CHECK(Soon([&] { return g.nAnswerers == 1 && tHost.Show().sAddress == "127.0.0.2"; }) && tHost.Show().sPin == sPin);
    Phone tMaira("Maira");
    GuestHalf::Wish t = tMaira.Wish(tHost.Show().nPort);
    t.tGame.nAddress = kHere + 1;
    t.sPin = sPin;
    t.sCharacter = "Maira";
    tMaira.p = std::make_shared<GuestHalf>(std::move(t), TestNow);
    CHECK(tMaira.Result() == Verdict::Welcome);
    With([] { g.aInterfaces = {{"lo", kHere, 0xFF000000, false, 0}}; });
}

// The hotspot goes off and on again with the same address; or Android ends the listening with it.
void TestAgainThere() {
    Hosting tHost;
    tHost.Start();
    CHECK(RaiseLoopback(false) && RaiseLoopback());
    tHost.p->NoteNetwork();
    Phone tMaira("Maira");
    CHECK(tMaira.Join(tHost) && tMaira.Leave() == SaveState::Written);
    int nFound = 0;
    for (int n = 3; n < 200; n++) {
        int nListens = 0;
        socklen_t nSize = sizeof nListens;
        if (getsockopt(n, SOL_SOCKET, SO_ACCEPTCONN, &nListens, &nSize) == 0 && nListens) {
            CHECK(shutdown(n, SHUT_RDWR) == 0);  // the state in which a destroyed one is
            nFound++;
        }
    }
    CHECK(nFound == 1);
    usleep(100000);
    CHECK(tMaira.Join(tHost) && tHost.Show().nPort == kPort);
}

// The search's port is taken, and so are the first ports of the game: found by its address, at another port.
void TestPorts() {
    g.bPortTaken = true;
    std::vector<Socket> a;
    for (int i = 0; i < 3; i++) {
        a.emplace_back(socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, 0));
        sockaddr_in t{};
        t.sin_family = AF_INET;
        t.sin_addr.s_addr = htonl(kHere);
        t.sin_port = htons(uint16_t(kPort + i));
        CHECK(bind(a.back().Get(), reinterpret_cast<const sockaddr*>(&t), sizeof t) == 0 && listen(a.back().Get(), 1) == 0);
    }
    Hosting tHost;
    tHost.Start();
    CHECK(tHost.Show().nPort == kPort + 3 && tHost.Show().bAddressOnly);
    Phone tMaira("Maira");
    CHECK(tMaira.Join(tHost));
    a.clear();
    tMaira.p->Leave();
    // Only the search's port: the next one answers. None at all: by address, on the first.
    for (const bool bNone : {false, true}) {
        g.bNoPortAnswers = bNone;
        tHost.p->Close(Event::Ended);
        CHECK(Soon([&] { return tHost.p->IsOver(); }));
        Hosting tNext;
        tNext.Start();
        CHECK(tNext.Show().nPort == (bNone ? kPort : kPort + 1) && tNext.Show().bAddressOnly && g.nAnswerers == !bNone);
        Phone tCleo("Cleo");
        CHECK(tCleo.Join(tNext));
    }
}

// A host that sends saves faster than the guest's disk takes them: they wait at the host, not in the guest's memory.
void TestTooManySaves() {
    uint16_t nPort;
    const Socket tListen = ListenHere(&nPort);
    With([] { g.nWriteMs = 400; });
    Phone tMaira("Maira");
    tMaira.Begin(nPort, Entry::HostAsks);
    Stranger t(tListen);
    Wire::Hello tHello;
    CHECK(t.LetIn() && t.Get(Wire::Kind::Hello, &tHello));
    t.Say(Wire::Answer{Verdict::Welcome, OurGame()});
    t.Say(Wire::SeatGiven{1, 1, {}, {}});
    CHECK(tMaira.Result() == Verdict::Welcome);
    Bundle b;
    b.nHosting = b.nSeat = 1;
    b.aCharacter = Character("Maira", 6);
    b.aCharacter.resize(kMostCharacter);
    size_t nSent = 0;
    const Time tEnd = BootNow() + seconds(2);
    for (uint32_t n = 1; n <= 3000 && BootNow() < tEnd; n++) {
        b.nNumber = b.nFrame = n;
        const auto pa = std::make_shared<Bytes>();
        CHECK(Pack(&b, pa.get()));
        t.p->Send(Wire::BundleHead{n, uint32_t(pa->size())});
        t.p->SendPieces(pa);
        while (BootNow() < tEnd && t.p->Flush() && !t.p->IsIdle())
            usleep(500);
        nSent += t.p->IsIdle() ? pa->size() : 0;
    }
    printf("  %zu KB taken in 2 s\n", nSent / 1024);
    CHECK(nSent < 0xC00000);
    With([] { g.nWriteMs = 0; });
    t.p.reset();
}

// A new PIN, Remove or a deleted save comes exactly between the last step of the handshake and the seat.
void TestBetween() {
    Hosting tHost;
    tHost.Start();
    const uint16_t nPort = tHost.Show().nPort;
    {
        Stranger t(nPort);
        CHECK(t.InWithPin(tHost.Show().sPin));
        const std::string sOld = tHost.Show().sPin;
        tHost.p->NewPin();
        CHECK(Soon([&] { return tHost.Show().sPin != sOld; }));
        t.Say(Stranger::Hello("Maira"));
        CHECK(t.Answer() == Verdict::WrongPin && tHost.Seated() == 1);
    }
    Phone tMaira("Maira");
    CHECK(tMaira.Join(tHost));
    const Secret tEntry = *tMaira.p->EntrySecret();
    {
        Stranger t(nPort);
        CHECK(t.In(Wire::Case::Again, {Tls::Entry::Again, "", tEntry}));
        tHost.p->Remove(1);
        CHECK(Soon([&] { return tHost.Seated() == 1; }));
        t.Say(Stranger::Hello("Maira"));
        CHECK(t.Answer() == Verdict::Removed && tHost.Seated() == 1);
    }
    CHECK(Soon([&] { return tMaira.Got(Event::Removed); }));
    CHECK(tMaira.Try(nPort, Entry::Again, "", tEntry) == Verdict::Removed);
    // One secret never opens the other's door.
    Secret tCollect;
    With([&] {
        tCollect.aId.fill(9);
        tCollect.aKey.fill(8);
        g.aKept[tCollect.aId] = {tCollect, {}, {}};
    });
    CHECK(!Stranger(nPort).In(Wire::Case::Again, {Tls::Entry::Again, "", tCollect}));
    CHECK(!Stranger(nPort).In(Wire::Case::Again, {Tls::Entry::Collect, "", tCollect}));
    CHECK(Stranger(nPort).In(Wire::Case::Collect, {Tls::Entry::Collect, "", tCollect}));
    // A Collect number inside that isn't the one outside.
    {
        Stranger t(nPort);
        CHECK(t.In(Wire::Case::Collect, {Tls::Entry::Collect, "", tCollect}));
        t.p->SetStage(Wire::Stage::Collect);
        Wire::CollectAsk tAsk;
        tAsk.nCollect = kCollect + 1;
        t.Say(tAsk);
        Wire::Kind e;
        CHECK(!t.Next(&e));
    }
    With([] { g.aKept.clear(); });
}

// ---- eight, away and back ----

void TestEight() {
    Hosting tHost;
    tHost.Start();
    tHost.pServer->m_bEcho = true;
    std::vector<std::unique_ptr<Phone>> a;
    for (const char* sz : {"Anna", "Cleo", "Dora", "Edda", "Fenna", "Greta", "Hanna"}) {
        a.push_back(std::make_unique<Phone>(sz));
        CHECK(a.back()->Join(tHost));
    }
    CHECK(tHost.Seated() == 8 && tHost.Show().bFull);
    Phone tNinth("Ninth");
    CHECK(tNinth.Try(tHost.Show().nPort, Entry::Pin, tHost.Show().sPin) == Verdict::Full);
    for (size_t i = 0; i < a.size(); i++)
        CHECK(a[i]->tClient.Walk(uint32_t(100 + i)));
    for (size_t i = 0; i < a.size(); i++)
        CHECK(Soon([&] { return a[i]->tClient.Heard(std::to_string(100 + i)); }));
    // Everybody asks at the same time: each gets its own character back.
    std::vector<int> aAsks;
    for (const auto& p : a)
        aAsks.push_back(p->p->AskSave());
    for (size_t i = 0; i < a.size(); i++)
        CHECK(a[i]->p->WaitSave(aAsks[i], 8000) == SaveState::Written && FileValue(a[i]->sName) == 100 + i);
    // One leaves and its seat is free for the ninth.
    CHECK(a[2]->Leave(999) == SaveState::Written && FileValue("Dora") == 999);
    CHECK(Soon([&] { return !tHost.Show().bFull; }) && tNinth.Join(tHost) && tHost.StateOf("Ninth") == Seat::Playing);
    a.erase(a.begin() + 2);
    // The host ends: everybody has the last state, and nothing is kept.
    for (size_t i = 0; i < a.size(); i++)
        CHECK(a[i]->tClient.Walk(uint32_t(200 + i)) && Soon([&] { return tHost.pServer->ValueOf(a[i]->sName) == 200 + i; }));
    tHost.p->Close(Event::Ended);
    CHECK(Soon([&] { return tHost.p->IsOver(); }));
    int nSaved, nAll;
    tHost.p->IsClosing(&nSaved, &nAll);
    CHECK(nSaved == 7 && nAll == 7 && KeptSaves() == 0);
    for (size_t i = 0; i < a.size(); i++) {
        CHECK(FileValue(a[i]->sName) == 200 + i && a[i]->Got(Event::Ended) && !a[i]->Got(Event::Lost));
        CHECK(a[i]->p->WaitSave(a[i]->p->AskSave(), 0) == SaveState::Written || a[i]->p->LastSave().eState == SaveState::Written);
    }
    CHECK(Soon([] { return Notes() == 0; }));
}

void TestBack() {
    Hosting tHost;
    tHost.Start();
    Phone tMaira("Maira");
    for (const bool bHang : {false, true}) {
        Relay tWay(tHost.Show().nPort);
        CHECK(tMaira.Join(tHost, tWay.Port()));
        CHECK(tMaira.p->WaitSave(tMaira.p->AskSave(), 8000) == SaveState::Written);
        tWay.m_bHang = bHang;
        tWay.m_bCutNow = true;
        CHECK(Soon([&] { return tWay.m_nCut == 1; }));
        const std::optional<Secret> tEntry = tMaira.p->EntrySecret();
        CHECK(tEntry.has_value());
        if (!bHang)
            CHECK(Soon([&] { return tMaira.Got(Event::Lost) && tHost.Got(Event::Lost) && tMaira.tClient.HasEnded(); }));
        // Back with the secret alone, also before the host has missed the old connection.
        tMaira.p->Leave();
        CHECK(tMaira.Try(tHost.Show().nPort, Entry::Again, "", *tEntry) == Verdict::Welcome);
        CHECK(tMaira.Enter());
        CHECK(Soon([&] { return tHost.StateOf("Maira") == Seat::Playing; }) && tHost.Seated() == 2);
        CHECK(tMaira.Leave(bHang ? 71 : 72) == SaveState::Written);
        // Each secret opens the door only until the next seat.
        CHECK(tMaira.Try(tHost.Show().nPort, Entry::Again, "", *tEntry) == Verdict::Removed);
    }
    Facts tFacts;
    tHost.p->AddFacts(&tFacts);
    CHECK(tFacts.nLost == 2 && tFacts.nCameBack == 2 && tFacts.nNotBack == 0 && tFacts.nPlayers == 2);
}

// ---- Collect ----

// A guest cut off with a save it never got; the note's number.
uint64_t LeaveSaveBehind(Hosting& tHost, Phone* pt, uint32_t nValue, int nSeated = 1) {
    Relay tWay(tHost.Show().nPort);
    CHECK(pt->Join(tHost, tWay.Port()));
    CHECK(pt->p->WaitSave(pt->p->AskSave(), 8000) == SaveState::Written);
    With([] { g.bHoldDisk = true; });
    CHECK(pt->tClient.Walk(nValue) && Soon([&] { return tHost.pServer->ValueOf(pt->sName) == nValue; }));
    tWay.m_bCutNow = true;
    CHECK(Soon([&] { return pt->Got(Event::Lost) && tHost.Seated() == nSeated; }));
    With([] { g.bHoldDisk = false; });
    pt->p->Leave();
    CHECK(Soon([&] { return pt->p->IsOver(); }));
    CHECK((nSeated > 1 || KeptSaves() == 1) && Notes() == size_t(nSeated) && FileValue(pt->sName) != nValue);
    const Win32Posix::Wifi::Guard tLock(g.t);
    const auto it = std::find_if(g.aNotes.begin(), g.aNotes.end(), [&](const auto& t) { return t.second.sCharacter == pt->sName; });
    return it == g.aNotes.end() ? 0 : it->first;
}

void TestCollect() {
    Hosting tHost;
    tHost.Start();
    const uint16_t nPort = tHost.Show().nPort;
    Phone tMaira("Maira");
    uint64_t nNote = LeaveSaveBehind(tHost, &tMaira, 600);
    // Not ready yet, then it is.
    With([] { g.nLater = 5; });
    With([] { g.tLoss = {Loss::Stacks, 9, 1}; });
    CHECK(tMaira.Collect(nPort, nNote).eWhat == Collected::Delivered && FileValue("Maira") == 600);
    CHECK(tMaira.p->LastLoss().eWhat == Loss::Stacks && tMaira.p->LastLoss().nBefore == 9);
    With([] { g.tLoss = {}; });
    CHECK(Soon([] { return Notes() == 0 && KeptSaves() == 0; }));
    // Never ready: about three seconds, then "later", and everything stays.
    nNote = LeaveSaveBehind(tHost, &tMaira, 601);
    With([] { g.nLater = -1; });
    const Time tStart = BootNow();
    Collected t = tMaira.Collect(nPort, nNote);
    CHECK(t.eWhat == Collected::Failed && !t.sWhy.empty() && BootNow() - tStart >= seconds(3) && BootNow() - tStart < seconds(5));
    CHECK(Notes() == 1 && KeptSaves() == 1);
    // The guest goes away while the host waits.
    {
        GuestHalf::Wish tWish = tMaira.Wish(nPort);
        tWish.bCollect = true;
        tWish.nNote = nNote;
        tWish.pBefore = tMaira.p;
        GuestHalf tGone(std::move(tWish), TestNow);
        usleep(300000);
        tGone.Leave();
        CHECK(Soon([&] { return tGone.IsOver(); }));
    }
    CHECK(Notes() == 1 && KeptSaves() == 1);
    // A question: not now, then drop, each kept in mind on both phones.
    With([] { g.nLater = 0, g.eWeighs = Collected::AskCharacter; });
    CHECK(tMaira.Collect(nPort, nNote).eWhat == Collected::AskCharacter);
    tMaira.p->Choose(Choice::NotNow);
    CHECK(Soon([&] { return tMaira.p->CollectResult(&t); }) && t.eWhat == Collected::NotNow && KeptSaves() == 1 && Notes() == 1);
    CHECK(tMaira.Collect(nPort, nNote).eWhat == Collected::AskCharacter);
    With([] { g.tLoss = {Loss::OnStacks, 7, 2}; });
    tMaira.p->Choose(Choice::Drop);
    CHECK(Soon([&] { return tMaira.p->CollectResult(&t); }) && t.eWhat == Collected::Dropped && KeptSaves() == 0 && Soon([] { return Notes() == 0; }));
    CHECK(FileValue("Maira") != 601 && tMaira.p->LastLoss().eWhat == Loss::OnStacks);
    With([] { g.tLoss = {}; });
    // Later, then nothing: the note may go.
    With([] { g.eWeighs = Collected::Delivered; });
    nNote = LeaveSaveBehind(tHost, &tMaira, 602);
    With([&] { g.nLater = 3, g.aNotes[nNote].nWritten = 1000; });
    CHECK(tMaira.Collect(nPort, nNote).eWhat == Collected::Nothing && Soon([] { return Notes() == 0 && KeptSaves() == 0; }));
    // A host that knows nothing of it, or somebody who says so: the note stays, whoever says it.
    nNote = LeaveSaveBehind(tHost, &tMaira, 603);
    std::map<Id, Disks::Kept> aKept;
    With([&] { aKept.swap(g.aKept); });
    tHost.p->Remove(1);
    Hosting tOther;
    CHECK(tMaira.Collect(tOther.Show().nPort, nNote).eWhat == Collected::Unknown && Notes() == 1);
    // And from another game of the same phone it still comes.
    With([&] { aKept.swap(g.aKept); });
    CHECK(tMaira.Collect(tOther.Show().nPort, nNote).eWhat == Collected::Delivered && FileValue("Maira") == 603 && Soon([] { return Notes() == 0; }));
    // Another Collect number: refused outside, and both keep it longer.
    Stranger tNewer(nPort);
    Wire::Plain tPlain;
    tPlain.eCase = Wire::Case::Collect;
    tPlain.nCollect = kCollect + 1;
    CHECK(tNewer.Door(tPlain) && tNewer.tAnswer.eAnswer == Wire::Door::OtherCollect && Soon([] { return g.nKeptLonger == 1; }));
}

// The guest has written the kept save, but the host doesn't confirm: the player hears that something may still wait there, and the note stays.
void TestUnconfirmed() {
    Hosting tHost;
    tHost.Start();
    const uint16_t nPort = tHost.Show().nPort;
    Phone tMaira("Maira");
    With([] { g.eWeighs = Collected::AskCharacter; });
    uint32_t nValue = 650;
    for (const char* const szWhat : {"confirmed", "never", "newer", "cut", "cut before", "not dropped"}) {
        const std::string sWhat = szWhat;
        const uint64_t nNote = LeaveSaveBehind(tHost, &tMaira, ++nValue);
        Relay tWay(nPort);
        CHECK(tMaira.Collect(tWay.Port(), nNote).eWhat == Collected::AskCharacter);
        if (sWhat == "newer") {
            With([&] {
                Packed& t = g.aKept.begin()->second.tPacked;
                Bundle b;
                CHECK(g.aKept.size() == 1 && Unpack(t.pa->data(), t.pa->size(), &b) == Reading::Good);
                b.nNumber = ++b.nFrame;
                b.aCharacter = Character("Maira", 700);
                const auto pa = std::make_shared<Bytes>();
                CHECK(Pack(&b, pa.get()));
                t = {b.nNumber, pa};
            });
        } else if (sWhat != "confirmed") {
            With([] { g.nLater = -1; });
        }
        if (sWhat == "cut before") {
            tWay.m_bCutNow = true;
            usleep(200000);
        }
        const bool bDrops = sWhat == "not dropped";
        tMaira.p->Choose(bDrops ? Choice::Drop : Choice::Take);
        if (sWhat == "cut") {
            CHECK(Soon([&] { return FileValue("Maira") == nValue; }));
            usleep(200000);
            tWay.m_bCutNow = true;
        }
        Collected t;
        CHECK(Soon([&] { return tMaira.p->CollectResult(&t); }));
        CHECK(t.eWhat == (bDrops ? Collected::Dropped : Collected::Delivered) && (FileValue("Maira") == nValue) == !bDrops);
        CHECK(t.sWhy.empty() == (sWhat == "confirmed"));
        if (sWhat == "confirmed") {
            CHECK(Soon([] { return Notes() == 0; }));
            continue;
        }
        CHECK(Soon([&] { return tMaira.p->IsOver(); }) && Notes() == 1);
        With([] { g.nLater = 0, g.eWeighs = Collected::Delivered; });
        t = tMaira.Collect(nPort, nNote);
        CHECK(t.sWhy.empty() && t.eWhat != Collected::Failed && Soon([] { return Notes() == 0 && KeptSaves() == 0; }));
        CHECK(sWhat != "newer" || (t.eWhat == Collected::Delivered && FileValue("Maira") == 700));
        With([] { g.eWeighs = Collected::AskCharacter; });
    }
    // A host that can't give it says nothing about how long that lasts: its disk may be full.
    const uint64_t nNote = LeaveSaveBehind(tHost, &tMaira, 660);
    With([] { g.nLater = -1; });
    const Collected t = tMaira.Collect(nPort, nNote);
    CHECK(t.eWhat == Collected::Failed && t.sWhy.find("storage is full") != std::string::npos && t.sWhy.find("moment") == std::string::npos);
    With([] { g.nLater = 0, g.eWeighs = Collected::Delivered; });
}

// ---- what must not slip through ----

// A seat is waited for, because the same player's last one isn't empty yet; meanwhile the host removes the player or changes the PIN.
void TestWaits() {
    Hosting tHost;
    tHost.Start();
    for (int nWhat = 0; nWhat < 3; nWhat++) {
        const bool bAgain = nWhat == 0, bRemoves = nWhat < 2;
        Phone tMaira("Maira");
        Relay tWay(tHost.Show().nPort);
        CHECK(tMaira.Join(tHost, tWay.Port()));
        const Secret tEntry = *tMaira.p->EntrySecret();
        tHost.pServer->m_bStuck = true;
        tWay.m_bCutNow = true;
        CHECK(Soon([&] { return tHost.Got(Event::Lost); }));
        tHost.aEvents.clear();
        tMaira.p->Leave();
        Stranger t(tHost.Show().nPort);
        CHECK(bAgain ? t.In(Wire::Case::Again, {Tls::Entry::Again, "", tEntry}) : t.InWithPin(tHost.Show().sPin));
        t.Say(Stranger::Hello("Maira"));
        usleep(100000);
        bRemoves ? tHost.p->Remove(1) : tHost.p->NewPin();
        usleep(50000);
        tHost.pServer->m_bStuck = false;
        CHECK(t.Answer() == (bRemoves ? Verdict::Removed : Verdict::WrongPin));
        CHECK(Soon([&] { return tHost.Seated() == 1; }));
        tHost.Jump(seconds(1));
    }
    // The old server knows no difference between these two names.
    Phone tMaira("Maira"), tSame("mAIRA");
    CHECK(tMaira.Join(tHost) && tSame.Try(tHost.Show().nPort, Entry::Pin, tHost.Show().sPin) == Verdict::NameTaken);
}

// A new PIN at every step of the host's handshake: the old one never gets a seat, and who had it right hears why.
void TestNewPinMeanwhile() {
    Hosting tHost;
    tHost.Start();
    const uint16_t nPort = tHost.Show().nPort;
    int nCut = 0, nTold = 0;
    for (int n = 1;; n++) {
        const std::string sOld = tHost.Show().sPin;
        g_fnMoment = [&] {
            tHost.p->NewPin();
            CHECK(Soon([&] { return tHost.Show().sPin != sOld; }));
        };
        g_nToMoment = n;
        Stranger t(nPort);
        const bool bIn = t.InWithPin(sOld);
        if (bIn)
            t.Say(Stranger::Hello("Maira"));
        const Verdict e = bIn ? t.Answer() : Verdict::Silent;
        if (g_nToMoment != 0) {
            CHECK(n > 1 && e == Verdict::Welcome && tHost.Show().sPin == sOld);
            g_nToMoment = 0;
            break;
        }
        CHECK(!bIn || e == Verdict::WrongPin);
        CHECK(tHost.Seated() == 1 && tHost.Show().sPin != sOld);
        (bIn ? nTold : nCut)++;
    }
    printf("  a new PIN at %d moments before the proof was looked at, %d after it\n", nCut, nTold);
    CHECK(nCut > 0 && nTold > 0);
}

// The host ends the game at every step of its side of the handshake: never a seat; whose proof was looked at hears that the host is away, anybody else is cut off.
void TestEndMeanwhile() {
    for (const bool bAgain : {false, true}) {
        int nCut = 0, nTold = 0;
        for (int n = 1;; n++) {
            Hosting tHost;
            tHost.Start();
            const Shown tShown = tHost.Show();
            Secret tEntry;
            if (bAgain) {
                Phone tMaira("Maira");
                Relay tWay(tShown.nPort);
                CHECK(tMaira.Join(tHost, tWay.Port()));
                tEntry = *tMaira.p->EntrySecret();
                tWay.m_bCutNow = true;
                CHECK(Soon([&] { return tHost.Got(Event::Lost) && tHost.Seated() == 1; }));
            }
            const int nPlayers = tHost.pServer->m_nPlayers;
            g_fnMoment = [&] {
                tHost.p->Close(Event::Ended);
                CHECK(Soon([&] { return tHost.p->Wanted() == World::End; }));
            };
            Stranger t(tShown.nPort);
            g_bHostDone = false;
            g_nToMoment = n;
            const bool bIn = bAgain ? t.In(Wire::Case::Again, {Tls::Entry::Again, "", tEntry}) : t.InWithPin(tShown.sPin);
            if (bIn)
                t.Say(Stranger::Hello("Maira"));
            const Verdict e = bIn ? t.Answer() : Verdict::Silent;
            if (g_nToMoment != 0) {
                CHECK(n > 1 && e == Verdict::Welcome);
                g_nToMoment = 0;
                break;
            }
            CHECK(e == (g_bHostDone ? Verdict::HostAway : Verdict::Silent));
            CHECK(tHost.pServer->m_nPlayers == nPlayers && tHost.StateOf("Maira") == Seat::Free);
            (g_bHostDone ? nTold : nCut)++;
        }
        printf("  %s: the end at %d moments before the handshake was done, %d after it\n", bAgain ? "again" : "with the PIN", nCut, nTold);
        CHECK(nCut > 0 && nTold > 0);
    }
}

// A handshake that breaks on the host's side concerns that connection alone: two guests play on, and the saves under way arrive.
// The library overlooks a failed request for memory while it checks the last message; the right PIN gets in then, a wrong one never.
void BreakEach(Breaks eBreaks) {
    Hosting tHost;
    tHost.Start();
    tHost.pServer->m_bEcho = true;
    Phone tMaira("Maira"), tAnna("Anna");
    CHECK(tMaira.Join(tHost) && tAnna.Join(tHost));
    With([] { g.nWriteMs = 60; });
    uint32_t nValue = 1000;
    int nWorst = 0;
    for (const char* szWay : {"with the PIN", "with a wrong PIN", "again"}) {
        const bool bAgain = szWay[0] == 'a', bWrong = !bAgain && szWay[5] == 'a';
        Secret tEntry;
        if (bAgain) {
            Phone tCleo("Cleo");
            Relay tWay(tHost.Show().nPort);
            CHECK(tCleo.Join(tHost, tWay.Port()));
            tEntry = *tCleo.p->EntrySecret();
            tWay.m_bCutNow = true;
            CHECK(Soon([&] { return tHost.Got(Event::Lost) && tHost.Seated() == 3; }));
            tHost.aEvents.clear();
        }
        int nBroken = 0, nWhileSaving = 0, nAllTheSame = 0;
        for (int n = 1 + int(g_nPart);; n += int(g_nParts)) {
            const std::string sOld = tHost.Show().sPin;
            tHost.p->NewPin();  // broken ones count as tries
            CHECK(Soon([&] { return tHost.Show().sPin != sOld; }));
            tHost.Jump(seconds(3));
            tMaira.p->ClockChanged(), tAnna.p->ClockChanged();
            nValue++;
            CHECK(tMaira.tClient.Walk(nValue) && tAnna.tClient.Walk(nValue));
            CHECK(Soon([&] { return tMaira.tClient.Heard(std::to_string(nValue)) && tAnna.tClient.Heard(std::to_string(nValue)); }));
            const int nMairas = tMaira.p->AskSave(), nAnnas = tAnna.p->AskSave();
            {
                Stranger t(tHost.Show().nPort);
                g_nToBreak = n;
                g_eBreaks = eBreaks;
                const bool bIn = bAgain ? t.In(Wire::Case::Again, {Tls::Entry::Again, "", tEntry}) : t.InWithPin(bWrong ? Wrong(tHost.Show().sPin) : tHost.Show().sPin);
                if (bIn)
                    t.Say(Stranger::Hello("Cleo"));
                const Verdict e = bIn ? t.Answer() : Verdict::Silent;
                g_eBreaks = Breaks::Nothing;
                if (g_nToBreak != 0) {
                    CHECK(n > 1 && e == (bWrong ? Verdict::Silent : Verdict::Welcome));
                    break;
                }
                CHECK(e == Verdict::Silent || (e == Verdict::Welcome && !bWrong && eBreaks == Breaks::Memory));
                nAllTheSame += e == Verdict::Welcome;
            }
            nBroken++;
            nWhileSaving += FileValue("Maira") != nValue || FileValue("Anna") != nValue;
            const Time tAsked = BootNow();
            CHECK(tMaira.tClient.Walk(++nValue) && Soon([&] { return tMaira.tClient.Heard(std::to_string(nValue)); }));
            nWorst = std::max(nWorst, int(std::chrono::duration_cast<milliseconds>(BootNow() - tAsked).count()));
            CHECK(tMaira.p->WaitSave(nMairas, 8000) == SaveState::Written && tAnna.p->WaitSave(nAnnas, 8000) == SaveState::Written);
            CHECK(FileValue("Maira") >= nValue - 1 && FileValue("Anna") == nValue - 1);
            CHECK(tHost.StateOf("Maira") == Seat::Playing && tHost.StateOf("Anna") == Seat::Playing && Soon([&] { return tHost.StateOf("Cleo") == Seat::Free; }));
            if (g_nFailures)
                return void(printf("  broken at %d\n", n));
        }
        printf("  %s: broken at %d places, %d while a save was under way, in all the same %d times\n", szWay, nBroken, nWhileSaving, nAllTheSame);
        CHECK(nBroken > 2 && nWhileSaving > 0);
        CHECK(Soon([&] { return tHost.Seated() == 3; }));
    }
    printf("  a guest's slowest answer: %d ms, while their own phone writes for 60\n", nWorst);
    CHECK(!tHost.Got(Event::Lost) && !tHost.Got(Event::Weak) && !tMaira.Got(Event::Lost) && !tAnna.Got(Event::Lost));
    With([] { g.nWriteMs = 0; });
    CHECK(tMaira.Leave(7001) == SaveState::Written && FileValue("Maira") == 7001 && tAnna.Leave(7002) == SaveState::Written && FileValue("Anna") == 7002);
}
void TestBrokenStep() { BreakEach(Breaks::Step); }
void TestBrokenMemory() { BreakEach(Breaks::Memory); }

// Each connection that goes away while its character is checked keeps its seat until the check is over.
void TestChecks() {
    Hosting tHost;
    tHost.Start();
    With([] { g.nCheckMs = 400; });
    {
        Stranger t(tHost.Show().nPort);
        CHECK(t.InWithPin(tHost.Show().sPin));
        t.Say(Stranger::Hello("Maira"));
        CHECK(t.Answer() == Verdict::Welcome);
        t.p->SetStage(Wire::Stage::Upload);
        t.SayBundle(Character("Maira"), 0);
        usleep(100000);
    }
    usleep(100000);
    CHECK(tHost.Seated() == 2);
    // The same player, back at once, waits for it.
    Phone tMaira("Maira");
    CHECK(tMaira.Try(tHost.Show().nPort, Entry::Pin, tHost.Show().sPin) == Verdict::Welcome && tHost.Seated() == 2);
    tMaira.p->Leave();
    CHECK(Soon([&] { return tHost.Seated() == 1; }));
    With([] { g.nCheckMs = 0; });
}

// One phone asks once at a time, and not again for a minute after it took its question back.
void TestOneAsk() {
    Hosting tHost(false);
    tHost.Start();
    const uint16_t nPort = tHost.Show().nPort;
    Phone tAnna("Anna"), tCleo("Cleo"), tDora("Dora");
    g.nFixedAddress = 0x7F000121;
    tAnna.Begin(nPort, Entry::HostAsks);
    CHECK(Soon([&] { return tHost.StateOf("Anna") == Seat::Asks; }));
    CHECK(tCleo.Try(nPort, Entry::HostAsks) == Verdict::WaitAMinute);
    g.nFixedAddress = 0x7F000122;
    tDora.Begin(nPort, Entry::HostAsks);
    CHECK(Soon([&] { return tHost.StateOf("Dora") == Seat::Asks; }));
    tDora.p->Leave();
    CHECK(Soon([&] { return tHost.Seated() == 2; }) && tDora.Try(nPort, Entry::HostAsks) == Verdict::WaitAMinute);
    const uint32_t nAnnas = tHost.p->Seats()[1].nAsk;
    CHECK(nAnnas != 0 && tHost.p->Seats()[0].nAsk == 0);
    tHost.Jump(seconds(61));
    CHECK(tAnna.Result() == Verdict::HostSaidNo);
    tDora.Begin(nPort, Entry::HostAsks);
    CHECK(Soon([&] { return tHost.StateOf("Dora") == Seat::Asks; }));
    g.nFixedAddress = 0;
    // The yes and the no for Anna come too late: Dora has that seat now.
    const uint32_t nDoras = tHost.p->Seats()[1].nAsk;
    CHECK(nDoras != 0 && nDoras != nAnnas);
    tHost.p->Admit(1, false, nAnnas);
    tHost.p->Admit(1, true, nAnnas);
    usleep(100000);
    CHECK(tHost.StateOf("Dora") == Seat::Asks);
    tHost.p->Admit(1, true, nDoras);
    CHECK(tDora.Result() == Verdict::Welcome && tHost.p->Seats()[1].nAsk == 0);
}

// The last try that the PIN has is right, but nobody says hello.
void TestLastTry() {
    Hosting tHost;
    tHost.Start();
    const std::string sPin = tHost.Show().sPin;
    for (int i = 0; i < 20; i++) {
        tHost.Jump(seconds(1));
        CHECK(Stranger(tHost.Show().nPort).InWithPin(i < 19 ? Wrong(sPin) : sPin) == (i == 19));
    }
    // It was right, so nobody else is locked out by it.
    usleep(100000);
    CHECK(tHost.Show().sPin == sPin && !tHost.Got(Event::PinIsLonger));
    Phone tMaira("Maira");
    CHECK(tMaira.Try(tHost.Show().nPort, Entry::Pin, sPin) == Verdict::Welcome);
}

// Tries that have begun and not ended when the PIN has only one or two left.
void TestLastTries() {
    {
        Hosting tHost;
        tHost.Start();
        const std::string sPin = tHost.Show().sPin;
        const auto fnWrong = [&](int n) {
            for (int i = 0; i < n; i++) {
                tHost.Jump(milliseconds(100));
                CHECK(!Stranger(tHost.Show().nPort).InWithPin(Wrong(sPin)));
            }
        };
        fnWrong(18);
        {
            // The honest one is under way when the stranger breaks off.
            Stranger tHonest(tHost.Show().nPort);
            {
                Stranger tOther(tHost.Show().nPort);
                CHECK(tOther.InHalf(Wrong(sPin)) && tHonest.InHalf(sPin));
                Stranger tThird(tHost.Show().nPort);
                CHECK(tThird.Door({}) && tThird.tAnswer.eAnswer == Wire::Door::Wait);
            }
            usleep(100000);
            CHECK(tHonest.GoOn());
            tHonest.Say(Stranger::Hello("Maira"));
            CHECK(tHonest.Answer() == Verdict::Welcome && tHost.Show().sPin == sPin && !tHost.Got(Event::PinIsLonger));
        }
        // That was the nineteenth; a new PIN while the twentieth is under way begins anew, and the old try counts nowhere.
        {
            Stranger tOther(tHost.Show().nPort);
            CHECK(tOther.InHalf(Wrong(sPin)));
            tHost.p->NewPin();
            CHECK(Soon([&] { return tHost.Show().sPin != sPin; }));
        }
        usleep(100000);
        CHECK((tHost.Show().sPin.size() == size_t(kLongPinDigits)) == tHost.Got(Event::PinIsLonger) && tHost.Show().sPin.size() == size_t(kPinDigits));
    }
    // Many at once: twenty are looked at, not one more.
    Hosting tHost;
    tHost.Start();
    const uint16_t nPort = tHost.Show().nPort;
    const std::string sWrong = Wrong(tHost.Show().sPin);
    std::atomic<int> nLookedAt{0};
    std::vector<std::thread> a;
    for (int i = 0; i < 6; i++)
        a.emplace_back([&] {
            for (int k = 0; k < 12; k++) {
                tHost.Jump(milliseconds(150));
                Stranger t(nPort);
                if (t.InHalf(sWrong))
                    nLookedAt += !t.GoOn() && t.p->Channel().Why() == Tls::Fault::WrongPin;
            }
        });
    for (std::thread& t : a)
        t.join();
    CHECK(nLookedAt == kPinTries && tHost.Got(Event::PinIsLonger) && std::count(tHost.aEvents.begin(), tHost.aEvents.end(), Event::PinIsLonger) == 1);
}

// Every kind of message without content, to both sides, wherever it may come.
void TestEmpty() {
    Hosting tHost(false);
    tHost.Start();
    const uint16_t nPort = tHost.Show().nPort;
    constexpr int kKinds = 40;
    const auto fnMayBeEmpty = [](int n) { return Wire::Kind(n) == Wire::Kind::Ready || Wire::Kind(n) == Wire::Kind::Back; };
    Wire::Kind e{};
    for (int nKind = 0; nKind < kKinds; nKind++) {
        for (int nStage = 0; nStage < 3; nStage++) {
            tHost.Jump(seconds(1));
            Stranger t(nPort);
            CHECK(t.In(Wire::Case::HostAsks, {Tls::Entry::HostAsks, "", {}}));
            if (nStage > 0) {
                t.Say(Stranger::Hello("Maira"));
                CHECK(Soon([&] { return tHost.StateOf("Maira") == Seat::Asks; }));
                tHost.p->Admit(1, true);
                CHECK(t.Answer() == Verdict::Welcome);
                t.p->SetStage(Wire::Stage::Upload);
            }
            if (nStage > 1) {
                Wire::SeatGiven tSeat;
                CHECK(t.Upload(Character("Maira"), &tSeat));
                t.Say(Wire::Ready{});
                t.p->SetStage(Wire::Stage::Play);
                CHECK(Soon([&] { return tHost.pServer->m_nPlayers > 1; }));
            }
            t.SayEmpty(Wire::Kind(nKind));
            if (nStage < 2 || !fnMayBeEmpty(nKind)) {
                const bool bOver = t.Over(&e);
                CHECK(bOver && (e == Wire::Kind::Ended || Wire::Kind(nKind) == Wire::Kind::Ended));
                if (!bOver)
                    printf("  kind %d in stage %d goes on\n", nKind, nStage);
            }
            t.p.reset();
            CHECK(Soon([&] { return tHost.Seated() == 1; }));
        }
        uint16_t nThere;
        const Socket tListen = ListenHere(&nThere);
        Phone tMaira("Maira");
        tMaira.Begin(nThere, Entry::HostAsks);
        Stranger t(tListen);
        t.AsHost();
        t.SayEmpty(Wire::Kind(nKind));
        const bool bGoesOn = fnMayBeEmpty(nKind) && Wire::Kind(nKind) == Wire::Kind::Back;
        CHECK(bGoesOn || t.Over(&e));
    }
}

// A phone that goes on sending after the other one is through with it.
void TestEndless() {
    const std::vector<uint8_t> aRubbish(0x10000, 0x55);
    const auto fnFlood = [&](const Socket& t) {
        size_t nSent = 0;
        const Time tBegin = BootNow();
        for (;;) {
            const ssize_t n = send(t.Get(), aRubbish.data(), aRubbish.size(), MSG_NOSIGNAL);
            if (n <= 0 || BootNow() - tBegin > seconds(3))
                return nSent;
            nSent += size_t(n);
        }
    };
    constexpr size_t kInTheKernel = 0x1000000;
    const auto fnConnect = [](uint16_t nPort) {
        Socket t(socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, 0));
        sockaddr_in tTo{};
        tTo.sin_family = AF_INET;
        tTo.sin_addr.s_addr = htonl(kHere);
        tTo.sin_port = htons(nPort);
        CHECK(connect(t.Get(), reinterpret_cast<const sockaddr*>(&tTo), sizeof tTo) == 0);
        return t;
    };
    {
        Hosting tHost;
        tHost.Start();
        std::atomic<bool> bDone{false};
        std::atomic<int64_t> nLongest{0};
        std::thread tLooks([&] {
            while (!bDone) {
                const Time tBegin = BootNow();
                tHost.p->Show();
                nLongest = std::max<int64_t>(nLongest, std::chrono::duration_cast<milliseconds>(BootNow() - tBegin).count());
                usleep(1000);
            }
        });
        const size_t nSent = fnFlood(fnConnect(tHost.Show().nPort));
        bDone = true;
        tLooks.join();
        printf("  the host took %zu KB; the longest wait for it was %d ms\n", nSent / 1024, int(nLongest));
        CHECK(nSent < kInTheKernel && nLongest < 100);
    }
    uint16_t nPort;
    const Socket tListen = ListenHere(&nPort);
    Phone tMaira("Maira");
    tMaira.Begin(nPort, Entry::HostAsks);
    Stranger t(tListen);
    const Socket tSocket(fcntl(t.p->Get(), F_DUPFD_CLOEXEC, 0));
    fcntl(tSocket.Get(), F_SETFL, 0);
    const size_t nSent = fnFlood(tSocket);
    printf("  the guest took %zu KB\n", nSent / 1024);
    CHECK(nSent < kInTheKernel && tMaira.Result() == Verdict::Failed);

    // What lies there already isn't read to its end either.
    const Socket tSends = fnConnect(nPort);
    Stranger tEnds(tListen);
    tEnds.p->EndSending();
    CHECK(send(tSends.Get(), aRubbish.data(), 2 * kMostDrained, MSG_NOSIGNAL) == ssize_t(2 * kMostDrained));
    int nLeft = 0;
    CHECK(Soon([&] { return ioctl(tEnds.p->Get(), FIONREAD, &nLeft) == 0 && nLeft == int(2 * kMostDrained); }));
    CHECK(tEnds.p->Drain() && ioctl(tEnds.p->Get(), FIONREAD, &nLeft) == 0 && nLeft == int(kMostDrained) && !tEnds.p->Wants(true));
}

// The network changes, and the game ends before the new listening is ready: then there is none.
void TestLateListener() {
    Hosting tHost;
    tHost.Start();
    const uint16_t nPort = tHost.Show().nPort;
    g.bHoldAnswerer = true;
    With([] { g.aInterfaces = {{"lo", kHere + 1, 0xFF000000, false, 0}}; });
    tHost.p->NoteNetwork();
    CHECK(Soon([&] { return tHost.Show().sAddress == "127.0.0.2"; }));
    tHost.p->Close(Event::Ended);
    CHECK(Soon([&] { return bool(tHost.pServer->m_bEnded); }));
    usleep(300000);
    g.bHoldAnswerer = false;
    CHECK(Soon([&] { return tHost.p->IsOver(); }));
    for (uint32_t i = 0; i < 2; i++) {
        const Socket t(socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, 0));
        sockaddr_in tTo{};
        tTo.sin_family = AF_INET;
        tTo.sin_addr.s_addr = htonl(kHere + i);
        tTo.sin_port = htons(nPort);
        CHECK(connect(t.Get(), reinterpret_cast<const sockaddr*>(&tTo), sizeof tTo) != 0 && errno == ECONNREFUSED);
    }
    CHECK(g.nAnswerers == 0);
    With([] { g.aInterfaces = {{"lo", kHere, 0xFF000000, false, 0}}; });
}

// "No" is for the phone, also for its other connection that was through the door already.
void TestOneNo() {
    Hosting tHost(false);
    tHost.Start();
    const uint16_t nPort = tHost.Show().nPort;
    const uint32_t nFrom = 0x7F000131;
    Phone tAnna("Anna");
    g.nFixedAddress = nFrom;
    tAnna.Begin(nPort, Entry::HostAsks);
    CHECK(Soon([&] { return tHost.StateOf("Anna") == Seat::Asks; }));
    g.nFixedAddress = 0;
    Stranger t(nPort, nFrom);
    CHECK(t.In(Wire::Case::HostAsks, {Tls::Entry::HostAsks, "", {}}));
    tHost.p->Admit(1, false);
    CHECK(tAnna.Result() == Verdict::HostSaidNo);
    t.Say(Stranger::Hello("Cleo"));
    CHECK(t.Answer() == Verdict::WaitAMinute);
}

// A frame is on its way to the disk while its player's seat goes to somebody else.
void TestSeatMeanwhile() {
    Hosting tHost(false);
    tHost.Start();
    tHost.pServer->m_bStuck = true;  // this test is the server
    usleep(50000);
    const auto fnIn = [&](Stranger* pt, const std::string& sName, Socket* ptServers) {
        Wire::SeatGiven tSeat;
        CHECK(pt->In(Wire::Case::HostAsks, {Tls::Entry::HostAsks, "", {}}));
        pt->Say(Stranger::Hello(sName));
        CHECK(Soon([&] { return tHost.StateOf(sName) == Seat::Asks; }));
        tHost.p->Admit(1, true);
        CHECK(pt->Answer() == Verdict::Welcome && pt->Upload(Character(sName), &tSeat) && tSeat.nSeat == 1);
        pt->Say(Wire::Ready{});
        pt->p->SetStage(Wire::Stage::Play);
        CHECK(Soon([&] { return *ptServers = Socket(tHost.p->TakeArrival().nSocket), ptServers->IsOpen(); }));
    };
    const uint16_t nPort = tHost.Show().nPort;
    Socket tMairas, tCleos;
    auto pMaira = std::make_unique<Stranger>(nPort);
    fnIn(pMaira.get(), "Maira", &tMairas);
    g.nFrameMs = 700;
    std::atomic<uint32_t> nNumber{0};
    std::thread tCommits([&] {
        std::vector<Taken> a(1);
        a[0].nSeat = 1;
        a[0].aCharacter = Character("Maira", 90);
        nNumber = tHost.p->Commit(std::move(a));
    });
    usleep(50000);
    pMaira->p.reset();
    tMairas.Close();
    CHECK(Soon([&] { return tHost.Seated() == 1; }));
    Stranger tCleo(nPort);
    fnIn(&tCleo, "Cleo", &tCleos);
    tCleo.Say(Wire::AskSave{5});
    CHECK(nNumber == 0);
    tCommits.join();
    g.nFrameMs = 0;
    CHECK(nNumber != 0);
    tCleos.Close();  // whatever she asked for is in no frame
    Wire::Kind e;
    Wire::Saved tSaved;
    while (tCleo.Next(&e) && e != Wire::Kind::Saved) {}
    CHECK(e == Wire::Kind::Saved && Wire::Read(tCleo.p->Content().data(), tCleo.p->Content().size(), &tSaved) && tSaved.nAsk == 5 && tSaved.nNumber == 0);
    tHost.pServer->m_bStuck = false;
}

// The host is asked inside the encryption what its game is; if it isn't the one that was chosen, it gets no character. And the PIN goes.
// Its threads still run; they no longer touch what is looked for.
__attribute__((no_sanitize("thread"))) bool Holds(const void* p, size_t n, const std::string& s) {
    const char* const pc = static_cast<const char*>(p);
    for (size_t i = 0; i + s.size() <= n; i++) {
        size_t k = 0;
        while (k < s.size() && pc[i + k] == s[k])
            k++;
        if (k == s.size())
            return true;
    }
    return false;
}
void TestOtherGame() {
    uint16_t nPort;
    const Socket tListen = ListenHere(&nPort);
    const auto fnAnswer = [&](const std::function<void(Game*)>& fnChange) {
        Phone tMaira("Maira");
        GuestHalf::Wish tWish = tMaira.Wish(nPort);
        tWish.tGame.nSession = 5;
        tWish.eEntry = Entry::HostAsks;
        tWish.sCharacter = "Maira";
        tMaira.p = std::make_shared<GuestHalf>(std::move(tWish), TestNow);
        Stranger t(tListen);
        Wire::Hello tHello;
        CHECK(t.LetIn() && t.Get(Wire::Kind::Hello, &tHello));
        Game tGame = OurGame();
        tGame.nSession = 5;
        tGame.nPlayers = 3;
        fnChange(&tGame);
        t.p->SetStage(Wire::Stage::Upload);
        t.Say(Wire::Answer{Verdict::Welcome, tGame});
        Wire::Kind e{};
        const bool bSent = t.Next(&e) && e == Wire::Kind::Bundle;
        const Verdict eVerdict = bSent ? Verdict::Welcome : tMaira.Result();
        CHECK(bSent || eVerdict != Verdict::Failed || !tMaira.sWhy.empty());
        t.p.reset();
        return eVerdict;
    };
    CHECK(fnAnswer([](Game*) {}) == Verdict::Welcome);
    CHECK(fnAnswer([](Game* pt) { pt->nSession = 6; }) == Verdict::Failed);
    CHECK(fnAnswer([](Game* pt) { pt->nDifficulty = 1; }) == Verdict::Failed);
    CHECK(fnAnswer([](Game* pt) { pt->bHardcore = true; }) == Verdict::Failed);
    CHECK(fnAnswer([](Game* pt) { pt->bExpansion = false; }) == Verdict::Failed);
    CHECK(fnAnswer([](Game* pt) { pt->nProtocol++; }) == Verdict::OldGuest);
    CHECK(fnAnswer([](Game* pt) { pt->nRules--; }) == Verdict::OldHost);
    CHECK(fnAnswer([](Game* pt) { pt->sPatchSha.assign(64, 'a'); }) == Verdict::OtherData);
    CHECK(fnAnswer([](Game* pt) { pt->sPatchSha.assign(64, 'a'), pt->sGame = "Other"; }) == Verdict::OtherGame);
    CHECK(fnAnswer([](Game* pt) { pt->tData[1]++; }) == Verdict::OtherData);
    // Nobody there; and a phone that hangs up at once.
    const std::string sPin = "73519264";
    Phone tMaira("Maira");
    CHECK(tMaira.Try(9, Entry::Pin, sPin) == Verdict::Silent);
    CHECK(!Holds(tMaira.p.get(), sizeof(GuestHalf), sPin.substr(1)));
    tMaira.Begin(nPort, Entry::Pin, sPin);
    { Stranger t(tListen); }
    CHECK(tMaira.Result() == Verdict::Failed && !Holds(tMaira.p.get(), sizeof(GuestHalf), sPin.substr(1)));
    // One that says no and doesn't hang up: the PIN is gone with the answer, not with the connection.
    tMaira.Begin(nPort, Entry::Pin, sPin);
    Stranger t(tListen);
    Wire::Plain tPlain;
    CHECK(t.Asked(&tPlain));
    tPlain.eAnswer = Wire::Door::Full;
    CHECK(t.p->SendPlain(tPlain) && tMaira.Result() == Verdict::Full && !Holds(tMaira.p.get(), sizeof(GuestHalf), sPin.substr(1)));
}

bool AddAddress(int nAlias, uint32_t nAddress) {
    const Socket t(socket(AF_INET, SOCK_DGRAM | SOCK_CLOEXEC, 0));
    ifreq r{};
    snprintf(r.ifr_name, sizeof r.ifr_name, "lo:%d", nAlias);
    sockaddr_in tAddress{};
    tAddress.sin_family = AF_INET;
    tAddress.sin_addr.s_addr = htonl(nAddress);
    memcpy(&r.ifr_addr, &tAddress, sizeof tAddress);
    return ioctl(t.Get(), SIOCSIFADDR, &r) == 0;
}

size_t OpenFiles() {
    size_t n = 0;
    for (int i = 0; i < 1024; i++)
        n += fcntl(i, F_GETFD) >= 0;
    return n;
}

// The network is there, but no listening on it yet; and which of two is taken.
void TestListens() {
    With([] { g.aInterfaces = {{"lo", 0xC0000201, 0xFFFFFF00, false, 0}}; });
    const size_t nBefore = OpenFiles();
    {
        Hosting tNone;
        CHECK(tNone.eOpened == Verdict::Failed);
    }
    CHECK(OpenFiles() == nBefore);
    With([] { g.aInterfaces = {{"lo", kHere, 0xFF000000, false, 0}}; });
    Hosting tHost;
    tHost.Start();
    With([] { g.aInterfaces.clear(); });
    tHost.p->NoteNetwork();
    CHECK(Soon([] { return g.nAnswerers == 0; }));
    With([] { g.aInterfaces = {{"lo", 0xC0000201, 0xFFFFFF00, false, 0}}; });
    tHost.p->NoteNetwork();
    usleep(100000);
    CHECK(g.nAnswerers == 0 && AddAddress(1, 0xC0000201));
    tHost.Jump(seconds(2));
    CHECK(Soon([&] { return g.nAnswerers == 1 && tHost.Show().sAddress == "192.0.2.1"; }, 1000));
    With([] { g.aInterfaces = {{"lo", kHere + 1, 0xFF000000, false, 0}, {"lo", kHere + 2, 0xFF000000, true, 0}}; });
    tHost.p->NoteNetwork();
    CHECK(Soon([&] { return tHost.Show().sAddress.substr(0, 3) == "127"; }) && tHost.Show().sAddress == "127.0.0.3");
    With([] { g.aInterfaces = {{"lo", kHere, 0xFF000000, false, 0}}; });
}

// The saving part takes no frame: then nobody hears that all is saved.
void TestNotTaken() {
    Hosting tHost;
    tHost.Start();
    Phone tMaira("Maira");
    CHECK(tMaira.Join(tHost) && tMaira.p->WaitSave(tMaira.p->AskSave(), 8000) == SaveState::Written);
    CHECK(tHost.p->WaitSave(tHost.p->AskSave(), 8000) == SaveState::Written);
    With([] { g.bTakesNone = true; });
    CHECK(tMaira.tClient.Walk(61) && Soon([&] { return tHost.pServer->ValueOf("Maira") == 61; }));
    tHost.p->Pause();
    const int nEarly = tHost.p->AskSave();
    CHECK(Soon([&] { return tHost.pServer->m_nStops == 1 && tMaira.Got(Event::HostAway); }));
    usleep(300000);
    CHECK(!tMaira.p->EverybodySaved());
    const int nLate = tHost.p->AskSave();
    usleep(100000);
    CHECK(tHost.p->WaitSave(nEarly, 500) == SaveState::WriteFailed && tHost.p->WaitSave(nLate, 500) == SaveState::WriteFailed);
    tHost.p->Resume();
    CHECK(Soon([&] { return tHost.p->Wanted() == World::Runs && tMaira.Got(Event::HostBack); }));
    CHECK(tMaira.Leave(62) != SaveState::Written && FileValue("Maira") != 62);
    // The end: what isn't saved isn't counted as saved.
    With([] { g.bTakesNone = false; });
    tHost.Jump(seconds(10));
    Phone tDora("Dora");
    CHECK(tDora.Join(tHost) && tDora.p->WaitSave(tDora.p->AskSave(), 8000) == SaveState::Written);
    With([] { g.bTakesNone = true; });
    tHost.p->Close(Event::Ended);
    CHECK(Soon([&] { return tHost.p->IsOver(); }));
    int nSaved, nAll;
    tHost.p->IsClosing(&nSaved, &nAll);
    CHECK(nSaved == 0 && nAll == 1);
    With([] { g.bTakesNone = false; });
}

// The host's reason reaches somebody who is still sending, and reads only later.
void TestRefusedWhileSending() {
    Hosting tHost;
    tHost.Start();
    Stranger t(tHost.Show().nPort);
    CHECK(t.InWithPin(tHost.Show().sPin));
    t.Say(Stranger::Hello("Zoe"));
    CHECK(t.Answer() == Verdict::Welcome);
    t.p->SetStage(Wire::Stage::Upload);
    const auto pa = std::make_shared<Bytes>(kMostPacked, uint8_t(0x5A));
    t.Say(Wire::BundleHead{0, uint32_t(pa->size())});
    tHost.p->Remove(1);
    CHECK(Soon([&] { return tHost.Seated() == 1; }));
    t.p->SendPieces(pa);
    Soon([&] { return !t.p->Flush() || t.p->IsIdle(); }, 100);
    CHECK(t.Answer() == Verdict::Removed);
}

// Commit runs on the game's own thread, where nobody catches that there is no memory.
void TestNoMemoryAtCommit() {
    Hosting tHost;
    tHost.Start();
    Phone tMaira("Maira");
    CHECK(tMaira.Join(tHost));
    for (int nAt = 1; nAt <= 8; nAt++) {
        tHost.Jump(seconds(3));
        tHost.pServer->m_nNoMemoryAt = nAt;
        CHECK(tMaira.tClient.Walk(uint32_t(50 + nAt)) && tMaira.p->WaitSave(tMaira.p->AskSave(), 8000) == SaveState::Written && FileValue("Maira") == uint32_t(50 + nAt));
    }
    CHECK(!tHost.pServer->m_bAskedForMemory);
}

// The last save went into a later frame than the gate's last one, so it has a higher number.
void TestTakenLater() {
    Hosting tHost;
    tHost.Start();
    Phone tMaira("Maira");
    CHECK(tMaira.Join(tHost));
    With([] { g.bTakenLater = true; });
    CHECK(tMaira.Leave(63) == SaveState::Written && FileValue("Maira") == 63 && Notes() == 0 && KeptSaves() == 0);
    With([] { g.bTakenLater = false; });
}

void TestNoMemory() {
    Hosting tHost;
    tHost.Start();
    Phone tMaira("Maira"), tDora("Dora");
    CHECK(tMaira.Join(tHost));
    CHECK(Soon([&] { return tHost.Got(Event::Joined); }));
    tHost.aEvents.clear();
    With([] { g.bNoMemory = true; });
    const Shown tShown = tHost.Show();
    CHECK(tDora.Try(tShown.nPort, Entry::Pin, tShown.sPin) == Verdict::Welcome);
    CHECK(Soon([&] { return tDora.Got(Event::Lost) && tDora.p->IsOver() && tHost.Seated() == 2; }) && !tHost.Got(Event::Joined));
    CHECK(Notes() == 1);  // Maira's
    CHECK(tMaira.tClient.Walk(41) && tMaira.p->WaitSave(tMaira.p->AskSave(), 8000) == SaveState::Written && FileValue("Maira") == 41);
    With([] { g.bNoMemory = false; });
    CHECK(tDora.Join(tHost) && tHost.StateOf("Dora") == Seat::Playing);
}

// A guest whose disk was full gets the same save again, and nothing older.
void TestSentAgain() {
    {
        Hosting tHost;
        tHost.Start();
        Phone tMaira("Maira");
        CHECK(tMaira.Join(tHost));
        tHost.Jump(seconds(3));  // the save that every join brings
        CHECK(tMaira.p->WaitSave(tMaira.p->AskSave(), 8000) == SaveState::Written);
        for (const SaveState e : {SaveState::NoSpace, SaveState::WriteFailed}) {
            With([&] { g.eArrives = e; });
            tHost.Jump(seconds(3));
            const uint32_t nValue = 70 + uint32_t(e);
            CHECK(tMaira.tClient.Walk(nValue) && tMaira.p->WaitSave(tMaira.p->AskSave(), 8000) == e);
            With([] { g.eArrives = SaveState::Written; });
            usleep(100000);  // until the host has heard of it too
            const int nCommits = tHost.pServer->m_nCommits;
            tHost.Jump(seconds(10));
            CHECK(Soon([&] { return FileValue("Maira") == nValue; }) && !tMaira.Got(Event::Lost));
            CHECK(tHost.pServer->m_nCommits == nCommits);
            CHECK(Soon([&] { return tMaira.p->LastSave().eState == SaveState::Written; }));
        }
    }
    uint16_t nPort;
    const Socket tListen = ListenHere(&nPort);
    // The same number after it was written; while it is being written; an older one after a failure.
    for (int nWhat = 0; nWhat < 3; nWhat++) {
        Phone tMaira("Maira");
        tMaira.Begin(nPort, Entry::HostAsks);
        Stranger t(tListen);
        t.AsHost();
        With([&] { g.eArrives = nWhat == 2 ? SaveState::NoSpace : SaveState::Written, g.nWriteMs = nWhat == 1 ? 500 : 0; });
        t.SayBundle(Character("Maira", 81), 4);
        Wire::Written tWritten;
        Wire::Failed tFailed;
        CHECK(nWhat == 0 ? t.Get(Wire::Kind::Written, &tWritten) : nWhat == 1 || t.Get(Wire::Kind::Failed, &tFailed));
        t.SayBundle(Character("Maira", 82), nWhat == 2 ? 3 : 4);
        Wire::Ended tEnded;
        Wire::Kind e;
        while (t.Next(&e) && e != Wire::Kind::Ended) {}
        CHECK(e == Wire::Kind::Ended && Wire::Read(t.p->Content().data(), t.p->Content().size(), &tEnded) && tEnded.eWhy == Wire::Ended::BadMessage);
        With([] { g.eArrives = SaveState::Written, g.nWriteMs = 0; });
    }
}

// A host that repeats itself without end fills nothing on the guest's phone; and a note for a game that never began goes.
void TestRepeats() {
    uint16_t nPort;
    const Socket tListen = ListenHere(&nPort);
    {
        Phone tMaira("Maira");
        tMaira.Begin(nPort, Entry::HostAsks);
        Stranger t(tListen);
        t.AsHost();
        CHECK(tMaira.Result() == Verdict::Welcome);
        const int nBefore = WithResult([] { return g.nAllConfirmed; });
        for (int i = 0; i < 3000; i++) {
            t.p->Send(Wire::AllConfirmed{0});
            t.p->Send(Wire::Away{100, false});
            t.p->Send(Wire::Notice{Wire::Notice::Left, "Dora"});
            t.p->Send(Wire::Back{});
        }
        t.Say(Wire::Ended{Wire::Ended::HostEnded});
        CHECK(Soon([&] { return tMaira.tClient.IsOpen() || (tMaira.tClient.Open(tMaira.p->TakeClientSocket()), true); }) && Soon([&] { return tMaira.tClient.HasEnded(); }));
        int nEvents = 0;
        Event e{};
        for (std::string s; tMaira.p->Next(&e, &s);)
            nEvents++;
        CHECK(nEvents == int(kMostEvents) && e == Event::Ended);
        CHECK(WithResult([&] { return g.nAllConfirmed == nBefore + 1; }));
    }
    With([] { g.aNotes.clear(), g.nNoteMs = 200; });
    {
        Phone tMaira("Maira");
        tMaira.Begin(nPort, Entry::HostAsks);
        {
            Stranger t(tListen);
            Wire::Hello tHello;
            CHECK(t.LetIn() && t.Get(Wire::Kind::Hello, &tHello));
            t.p->SetStage(Wire::Stage::Upload);
            t.Say(Wire::Answer{Verdict::Welcome, OurGame()});
            t.Say(Wire::SeatGiven{1, 1, {}, {}});
            usleep(100000);
        }
        CHECK(tMaira.Result() == Verdict::Failed && Soon([&] { return tMaira.p->IsOver(); }) && Notes() == 0);
        // It has said that it is ready: the seat may be used.
        tMaira.Begin(nPort, Entry::HostAsks);
        {
            Stranger t(tListen);
            t.AsHost();
        }
        CHECK(Soon([&] { return tMaira.p->IsOver(); }) && Notes() == 1);
    }
    With([] { g.nNoteMs = 0; });
}

// The report is about the game that was played last.
void TestReport() {
    std::string sWhy;
    Verdict eVerdict{};
    Prepare();
    CHECK(Soon([&] { return IsReady(&sWhy); }));
    Game tGame = OurGame();
    CHECK(Ours(&tGame));
    With([] { g.aFiles["Dora"] = Character("Dora", 1), g.aFiles["Maira"] = Character("Maira", 1); });
    TheHost().Open(tGame, true, "Dora", false);
    CHECK(Soon([&] { return TheHost().Opened(&eVerdict, &sWhy); }) && eVerdict == Verdict::Welcome && Report().bHost);
    TheHost().Close(Event::Ended);
    CHECK(Soon([] { return Now() == Role::None; }) && Report().bHost);
    tGame.nAddress = kHere;
    tGame.nPort = 9;
    TheGuest().Join(tGame, Entry::Pin, "1234", "Maira", false);
    CHECK(Soon([&] { return TheGuest().Result(&eVerdict, &sWhy); }) && eVerdict == Verdict::Silent && Report().bHost);
    Hosting tHost(true, tGame);
    tHost.Start();
    tGame.nPort = tHost.Show().nPort;
    TheGuest().Join(tGame, Entry::Pin, tHost.Show().sPin, "Maira", false);
    CHECK(Soon([&] { return TheGuest().Result(&eVerdict, &sWhy); }) && eVerdict == Verdict::Welcome && !Report().bHost);
    TheGuest().Leave();
    CHECK(Soon([] { return Now() == Role::None; }) && !Report().bHost);
    // Collecting something afterwards leaves the game in the report.
    TheGuest().Collect(tGame, 1);
    Collected tCollected;
    CHECK(Soon([&] { return TheGuest().CollectResult(&tCollected); }) && !Report().bHost && Report().nPlayers > 0);
    // The minutes are those of the game, whenever the report is asked for.
    Phone tDora("Dora");
    CHECK(tDora.Join(tHost));
    tDora.p->Leave();
    tHost.p->Close(Event::Ended);
    CHECK(Soon([&] { return tDora.p->IsOver() && tHost.p->IsOver(); }));
    tHost.Jump(std::chrono::minutes(5));
    Facts tGuests, tHosts;
    tDora.p->AddFacts(&tGuests);
    tHost.p->AddFacts(&tHosts);
    CHECK(tGuests.nMinutes == 0 && tHosts.nMinutes == 0);
}

// More players than the host keeps in mind: the oldest secret goes, but not of somebody who is here, and never a kept save.
void TestManyPlayers() {
    Hosting tHost(false);
    tHost.Start();
    const uint16_t nPort = tHost.Show().nPort;
    std::atomic<bool> bDone{false};
    std::thread tYes([&] {
        while (!bDone) {
            for (const Seat& t : tHost.p->Seats())
                if (t.eState == Seat::Asks)
                    tHost.p->Admit(t.nSeat, true);
            usleep(300);
        }
    });
    Phone tCleo("Cleo"), tMaira("Maira");
    Relay tWay(nPort);
    CHECK(tCleo.Join(tHost, tWay.Port()));
    const uint64_t nNote = LeaveSaveBehind(tHost, &tMaira, 620, 2);
    const std::optional<Secret> tCleos = tCleo.p->EntrySecret(), tMairas = tMaira.p->EntrySecret();
    CHECK(tCleos && tMairas);
    std::vector<Secret> aSecrets;
    const auto fnPass = [&](int i) {
        tHost.Jump(milliseconds(100));
        tCleo.p->ClockChanged();
        Stranger t(nPort);
        Wire::Hello tHello = Stranger::Hello("Guest" + std::to_string(i));
        tHello.sAppVersion = "1.2." + std::to_string(i);
        Wire::SeatGiven tSeat;
        CHECK(t.In(Wire::Case::HostAsks, {Tls::Entry::HostAsks, "", {}}));
        t.Say(tHello);
        CHECK(t.Answer() == Verdict::Welcome && t.Upload(Character(tHello.sName), &tSeat));
        t.Say(Wire::Ready{});
        CHECK(Soon([&] { return tHost.StateOf(tHello.sName) == Seat::Joining; }));
        aSecrets.push_back(tSeat.tEntry);
        t.p.reset();
        CHECK(Soon([&] { return tHost.Seated() == 2; }));
    };
    const auto fnMayReturn = [&](const Secret& tSecret) {
        tHost.Jump(milliseconds(100));
        Stranger t(nPort);
        return t.In(Wire::Case::Again, {Tls::Entry::Again, "", tSecret});
    };
    // Maira's is the oldest of somebody who is away, Cleo's is older still.
    const int nMost = int(kMostComeBack);
    for (int i = 0; i < nMost - 2 && !g_nFailures; i++)
        fnPass(i);
    CHECK(fnMayReturn(*tMairas) && fnMayReturn(aSecrets[0]));
    fnPass(nMost - 2);
    CHECK(!fnMayReturn(*tMairas) && fnMayReturn(aSecrets[0]) && fnMayReturn(*tCleos));
    fnPass(nMost - 1);
    CHECK(!fnMayReturn(aSecrets[0]) && fnMayReturn(aSecrets[1]) && fnMayReturn(aSecrets.back()));
    // The report has the newest.
    const auto fnFacts = [&] {
        Facts t;
        tHost.p->AddFacts(&t);
        return t;
    };
    const Facts tFacts = fnFacts();
    const auto fnHas = [&](int i) { return std::count(tFacts.aAppVersions.begin(), tFacts.aAppVersions.end(), "1.2." + std::to_string(i)) == 1; };
    CHECK(tFacts.aAppVersions.size() == kMostReported && fnHas(nMost - 1) && fnHas(nMost - int(kMostReported)) && !fnHas(nMost - 1 - int(kMostReported)));
    CHECK(tFacts.nLost == nMost + 1 && tFacts.nCameBack == 0);
    fnPass(nMost - 1);
    CHECK(fnFacts().nCameBack == 1);
    fnPass(0);
    CHECK(fnFacts().nCameBack == 1);
    // Without the secret she has to be let in anew, but her save is there.
    CHECK(tMaira.Try(nPort, Entry::Again, "", *tMairas) == Verdict::Removed);
    CHECK(tMaira.Collect(nPort, nNote).eWhat == Collected::Delivered && FileValue("Maira") == 620);
    tHost.Jump(milliseconds(500));
    CHECK(tMaira.Try(nPort, Entry::HostAsks) == Verdict::Welcome);
    // Cleo, the first of all, is cut off and comes back with hers.
    tWay.m_bCutNow = true;
    CHECK(Soon([&] { return tCleo.Got(Event::Lost); }));
    tCleo.p->Leave();
    CHECK(tCleo.Try(nPort, Entry::Again, "", *tCleos) == Verdict::Welcome);
    bDone = true;
    tYes.join();
}

// The door tells each address once that the PIN has eight digits now; of more than it keeps in mind, the oldest hears it again.
void TestManyDoors() {
    Hosting tHost;
    tHost.Start();
    const uint16_t nPort = tHost.Show().nPort;
    for (int i = 0; i < kPinTries; i++) {
        tHost.Jump(milliseconds(100));
        CHECK(!Stranger(nPort).InWithPin(Wrong(tHost.Show().sPin)));
    }
    CHECK(Soon([&] { return tHost.Show().sPin.size() == size_t(kLongPinDigits); }));
    const uint32_t nFirst = 0x7F020001;
    const auto fnDoor = [&](uint32_t i) {
        tHost.Jump(milliseconds(100));
        Stranger t(nPort, nFirst + i);
        CHECK(t.Door({}));
        return t.tAnswer.eAnswer;
    };
    const uint32_t nMost = uint32_t(kMostAddresses);
    for (uint32_t i = 0; i < nMost; i++)
        CHECK(fnDoor(i) == Wire::Door::EightDigits);
    CHECK(fnDoor(0) == Wire::Door::GoOn && fnDoor(nMost - 1) == Wire::Door::GoOn);
    CHECK(fnDoor(nMost) == Wire::Door::EightDigits);
    CHECK(fnDoor(1) == Wire::Door::GoOn && fnDoor(0) == Wire::Door::EightDigits);
}

// Alerts of the handshake are not proven: anybody on the Wi-Fi can send one. It ends that try, and nothing else.
void TestForged() {
    constexpr int kGreeting = 1, kPinProof = 16, kBadMac = 20, kUnknownSecret = 115;
    std::string sWhy;
    Prepare();
    CHECK(Soon([&] { return IsReady(&sWhy); }));
    Game tGame = OurGame();
    CHECK(Ours(&tGame));
    Hosting tHost(true, tGame);
    tHost.Start();
    const Shown tShown = tHost.Show();
    Relay tWay(tShown.nPort);
    int nForged = 0;
    // Once to each side; every time one connection, and no second one by itself.
    const auto fnForge = [&](int nAt, int nAlert, const auto& fnTry) {
        for (const bool bToHost : {true, false}) {
            tWay.m_nForgeAt = nAt;
            tWay.m_nAlert = nAlert;
            tWay.m_bForgeToHost = bToHost;
            const int nOpened = tWay.m_nOpened;
            fnTry(bToHost);
            usleep(300000);
            CHECK(tWay.m_nForged == ++nForged && tWay.m_nOpened == nOpened + 1);
            tWay.m_nForgeAt = 0;
        }
    };
    // A kept save.
    Phone tMaira("Maira");
    tMaira.tOwn = tGame;
    const uint64_t nNote = LeaveSaveBehind(tHost, &tMaira, 610);
    fnForge(kGreeting, kUnknownSecret, [&](bool bToHost) {
        CHECK(tMaira.Collect(tWay.Port(), nNote).eWhat == (bToHost ? Collected::Failed : Collected::Unknown));
        CHECK(Notes() == 1 && KeptSaves() == 1);
    });
    CHECK(tMaira.Collect(tShown.nPort, nNote).eWhat == Collected::Delivered && FileValue("Maira") == 610);
    // The PIN.
    fnForge(kPinProof, kBadMac, [&](bool bToHost) {
        CHECK(tMaira.Try(tWay.Port(), Entry::Pin, tShown.sPin) == (bToHost ? Verdict::Failed : Verdict::WrongPin));
        CHECK(tHost.Show().sPin == tShown.sPin && !tHost.Got(Event::PinIsLonger));
    });
    CHECK(tMaira.Try(tShown.nPort, Entry::Pin, tShown.sPin) == Verdict::Welcome);
    tMaira.p->Leave();
    // The secret for coming back, as the whole gate keeps it.
    With([] { g.aFiles["Zoe"] = Character("Zoe", 1); });
    tGame.nAddress = kHere;
    const auto fnJoin = [&](uint16_t nPort, Entry eEntry) {
        Verdict e = Verdict::Failed;
        tGame.nPort = nPort;
        TheGuest().Join(tGame, eEntry, eEntry == Entry::Pin ? tShown.sPin : "", "Zoe", false);
        CHECK(Soon([&] { return TheGuest().Result(&e, &sWhy); }));
        return e;
    };
    CHECK(fnJoin(tShown.nPort, Entry::Pin) == Verdict::Welcome);
    TheGuest().Leave();
    fnForge(kGreeting, kUnknownSecret, [&](bool bToHost) { CHECK(fnJoin(tWay.Port(), Entry::Again) == (bToHost ? Verdict::Failed : Verdict::Removed)); });
    CHECK(fnJoin(tShown.nPort, Entry::Again) == Verdict::Welcome);
    TheGuest().Leave();
    CHECK(Soon([] { return Now() == Role::None; }));
}

// ---- pause and end ----

void TestPause() {
    for (const bool bBack : {true, false}) {
        With([] { g.aKept.clear(), g.aNotes.clear(); });
        Hosting tHost;
        tHost.Start();
        Phone tMaira("Maira");
        CHECK(tMaira.Join(tHost));
        CHECK(tMaira.tClient.Walk(31) && Soon([&] { return tHost.pServer->ValueOf("Maira") == 31; }));
        const size_t nWaiting = Holds(Device::Need::Waiting);
        tHost.p->Pause();
        CHECK(Soon([&] { return tHost.pServer->m_nStops == 1 && tMaira.Got(Event::HostAway); }));
        CHECK(Soon([&] { return tMaira.p->EverybodySaved(); }) && FileValue("Maira") == 31 && tMaira.p->HostAwayLeft() > 100);
        CHECK(Soon([&] { return Holds(Device::Need::Waiting) == nWaiting + 1; }) && LastHold() == Device::Need::Waiting);
        Phone tLate("Late");
        CHECK(tLate.Try(tHost.Show().nPort, Entry::Pin, tHost.Show().sPin) == Verdict::HostAway);
        Stranger tDoor(tHost.Show().nPort);
        CHECK(tDoor.Door({}) && tDoor.tAnswer.eAnswer == Wire::Door::HostAway);
        // Nothing passes while the host is away.
        tMaira.tClient.Walk(32);
        usleep(100000);
        CHECK(tHost.pServer->ValueOf("Maira") == 31);
        // The connection lives on: both phones hear each other while the time passes.
        for (int nLeft; (nLeft = tHost.Show().nAwayLeft) > 1;) {
            tHost.Jump(seconds(std::min(7, nLeft - 1)));
            tMaira.p->ClockChanged();
            usleep(60000);
        }
        CHECK(tHost.p->Wanted() == World::Stop && tHost.Show().nAwayLeft == 1);
        if (bBack) {
            tHost.p->Resume();
            CHECK(Soon([&] { return tHost.p->Wanted() == World::Runs && tMaira.Got(Event::HostBack) && tMaira.p->HostAwayLeft() == 0; }));
            CHECK(Soon([] { return LastHold() == Device::Need::Hosting; }));
            usleep(100000);
            CHECK(tHost.pServer->ValueOf("Maira") == 31);
            CHECK(tMaira.tClient.Walk(33) && Soon([&] { return tHost.pServer->ValueOf("Maira") == 33; }));
        } else {
            tHost.Jump(seconds(2));
            CHECK(Soon([&] { return tHost.p->IsOver() && tHost.pServer->m_bEnded; }) && tHost.Got(Event::Ended));
            CHECK(Soon([&] { return tMaira.Got(Event::Ended); }) && KeptSaves() == 0 && LastHold() == Device::Need::None);
        }
    }
}

// Pause while the game opens, while it ends, and after.
void TestPauseEdges() {
    for (const bool bBack : {false, true}) {
        With([] { g.aFiles["Bram"] = Character("Bram", 1); });
        const size_t nWaiting = Holds(Device::Need::Waiting);
        g.bHoldNetwork = true;  // it can't open before all of this is said
        HostHalf tHost(OurGame(), true, "Bram", false, TestNow);
        tHost.Pause();
        if (bBack)
            tHost.Resume();
        g.bHoldNetwork = false;
        Verdict e;
        std::string sWhy;
        CHECK(Soon([&] { return tHost.Opened(&e, &sWhy); }) && e == Verdict::Welcome);
        Server tServer(tHost);
        if (bBack) {
            usleep(100000);
            CHECK(tHost.Wanted() == World::Runs && Holds(Device::Need::Waiting) == nWaiting && LastHold() == Device::Need::Hosting);
        } else {
            CHECK(Soon([&] { return tServer.m_nStops == 1; }) && tServer.m_nCommits >= 1 && tHost.Show().nAwayLeft > 110);
            CHECK(LastHold() == Device::Need::Waiting && Holds(Device::Need::Waiting) == nWaiting + 1);
            g_nJump += 121000;
            tHost.ClockChanged();
            CHECK(Soon([&] { return tHost.IsOver(); }) && LastHold() == Device::Need::None);
        }
        // While it ends and after it: no "waiting" that nothing takes away.
        const size_t nBefore = Holds(Device::Need::Waiting);
        tHost.Close(Event::Ended);
        tHost.Pause();
        CHECK(Soon([&] { return tHost.IsOver(); }));
        tHost.Pause();
        usleep(50000);
        CHECK(LastHold() == Device::Need::None && Holds(Device::Need::Waiting) == nBefore);
    }
    // First the pause, then the end.
    Hosting tHost;
    tHost.Start();
    tHost.p->Pause();
    tHost.p->Close(Event::Ended);
    CHECK(Soon([&] { return tHost.p->IsOver(); }) && LastHold() == Device::Need::None);
}

void TestEnd() {
    // A guest that never confirms: fifteen seconds, no longer.
    {
        Hosting tHost;
        tHost.Start();
        Phone tMaira("Maira");
        CHECK(tMaira.Join(tHost));
        With([] { g.nWriteMs = 3000; });
        tHost.p->Close(Event::Ended);
        CHECK(Soon([&] { return tHost.pServer->m_bEnded.load(); }));
        usleep(200000);
        int nSaved, nAll;
        CHECK(tHost.p->IsClosing(&nSaved, &nAll) && nSaved == 0 && nAll == 1);
        tHost.Jump(milliseconds(14000));
        usleep(100000);
        CHECK(!tHost.p->IsOver());
        tHost.Jump(milliseconds(1500));
        CHECK(Soon([&] { return tHost.p->IsOver(); }, 1500) && KeptSaves() == 1);
        With([] { g.nWriteMs = 0; });
    }
    With([] { g.aKept.clear(), g.aNotes.clear(); });
    // A server that hangs: ten seconds.
    {
        Hosting tHost;
        tHost.Start();
        tHost.pServer->m_bStuck = true;
        tHost.p->Close(Event::Ended);
        usleep(100000);
        tHost.Jump(milliseconds(9500));
        usleep(50000);
        CHECK(!tHost.p->IsOver());
        tHost.Jump(milliseconds(1000));
        CHECK(Soon([&] { return tHost.p->IsOver(); }));
        tHost.pServer->m_bStuck = false;
    }
    // Somebody comes for a kept save just as it ends: the door says so.
    {
        Hosting tHost;
        tHost.Start();
        Stranger t(tHost.Show().nPort);
        usleep(100000);  // it is through the door
        tHost.pServer->m_bStuck = true;
        tHost.p->Close(Event::Ended);
        CHECK(Soon([&] { return tHost.p->Wanted() == World::End; }));
        Wire::Plain tPlain;
        tPlain.eCase = Wire::Case::Collect;
        CHECK(t.Door(tPlain) && t.tAnswer.eAnswer == Wire::Door::HostAway);
        tHost.pServer->m_bStuck = false;
    }
    // Everybody is cut off while it ends, one after the other.
    for (int nRound = 0; nRound < 6; nRound++) {
        Hosting tHost;
        tHost.Start();
        Relay tWay(tHost.Show().nPort);
        std::vector<std::unique_ptr<Phone>> a;
        for (const char* sz : {"Anna", "Cleo", "Dora"}) {
            a.push_back(std::make_unique<Phone>(sz));
            CHECK(a.back()->Join(tHost, tWay.Port()));
        }
        tWay.m_bHang = nRound % 2;
        tHost.p->Close(Event::Ended);
        usleep(useconds_t(nRound) * 3000);
        tWay.m_bCutNow = true;
        tHost.Jump(milliseconds(nRound % 2 ? 16000 : 0));
        CHECK(Soon([&] { return tHost.p->IsOver(); }));
        // Whoever has no confirmed last save finds it kept, and its own note about it.
        for (const auto& p : a) {
            p->p->Leave();
            p->p->ClockChanged();
            CHECK(Soon([&] { return p->p->IsOver(); }));
        }
        With([] {
            for (const auto& t : g.aKept)
                CHECK(std::any_of(g.aNotes.begin(), g.aNotes.end(), [&](const auto& n) { return n.second.tCollect.aId == t.first; }));
            g.aKept.clear();
            g.aNotes.clear();
        });
    }
}

// The host was away too long, and reads on its return whose last save has arrived. Cleo had left before.
void TestAfter() {
    Hosting tHost;
    tHost.Start();
    Relay tWay(tHost.Show().nPort);
    Phone tCleo("Cleo"), tMaira("Maira"), tDora("Dora"), tZoe("Zoe");
    CHECK(tCleo.Join(tHost) && tMaira.Join(tHost) && tDora.Join(tHost, tWay.Port()));
    CHECK(tCleo.Leave(7) == SaveState::Written && Soon([&] { return tHost.Seated() == 3; }));
    CHECK(tZoe.Try(tHost.Show().nPort, Entry::Pin, tHost.Show().sPin) == Verdict::Welcome && Soon([&] { return tHost.Seated() == 4; }));
    tZoe.p->Leave();
    CHECK(Soon([&] { return tHost.Seated() == 3; }));
    // Dora's phone is out of reach before the world stops, so nobody knows whether it has her last save.
    tWay.m_bHang = true;
    tWay.m_bCutNow = true;
    CHECK(Soon([&] { return tWay.m_nCut == 1; }) && tMaira.tClient.Walk(41) && Soon([&] { return tHost.pServer->ValueOf("Maira") == 41; }));
    tHost.p->Pause();
    CHECK(Soon([&] { return tHost.pServer->m_nStops == 1 && FileValue("Maira") == 41; }));
    for (int nLeft; (nLeft = tHost.Show().nAwayLeft) > 1;) {
        tHost.Jump(seconds(std::min(7, nLeft - 1)));
        tMaira.p->ClockChanged();
        usleep(60000);
    }
    const auto fnThere = [&](const Seat& t, const char* sz) {
        return t.sName == sz && t.nClass == 3 && t.nLevel == 30 && (t.eState == Seat::Playing || t.eState == Seat::Weak || t.eState == Seat::Leaving);
    };
    const auto fnNames = [&] {
        const std::vector<Seat> a = tHost.p->Seats();
        const auto fnCount = [&](const auto& fn) { return std::count_if(a.begin(), a.end(), fn); };
        return a.size() == size_t(kMostPlayers) && a[0].eState == Seat::You && a[0].sName == "Bram" && fnCount([](const Seat& t) { return t.eState != Seat::Free; }) == 3 &&
               fnCount([&](const Seat& t) { return fnThere(t, "Maira"); }) == 1 && fnCount([&](const Seat& t) { return fnThere(t, "Dora"); }) == 1;
    };
    const auto fnSaves = [&] {
        std::map<std::string, SaveState> a;
        for (const Seat& t : tHost.p->Seats())
            a[t.sName] = t.tSave.eState;
        return a["Bram"] == SaveState::Written && a["Maira"] == SaveState::Written && a["Dora"] == SaveState::OnHost;
    };
    CHECK(fnNames() && Soon(fnSaves));
    tHost.Jump(seconds(2));
    bool bAlways = true;
    CHECK(Soon([&] { return bAlways &= fnNames(), tHost.p->IsOver(); }) && bAlways && fnSaves());
    const auto fnAgo = [&] { return tHost.p->Seats()[0].tSave.nSecondsAgo; };
    const int nAgo = fnAgo();
    tHost.Jump(seconds(60));
    CHECK(fnNames() && fnSaves() && fnAgo() >= nAgo + 60 && fnAgo() <= nAgo + 62);
}

// More frames wait each time than the connection takes: the save's pieces still get through, and never two in a row.
void TestOrder() {
    Socket tOne, tOther;
    CHECK(MakePair(&tOne, &tOther));
    const int nSmall = 4096;
    CHECK(setsockopt(tOne.Get(), SOL_SOCKET, SO_SNDBUF, &nSmall, sizeof nSmall) == 0);
    Line tHost(std::move(tOne), kHere, Wire::Side::Guest, BootNow()), tGuest(std::move(tOther), kHere, Wire::Side::Host, BootNow());
    Tls::HostSide tHostSide;
    tHostSide.eEntry = Tls::Entry::HostAsks;
    tHostSide.fnCountTry = [] { return true; };
    CHECK(tHost.Begin(std::move(tHostSide), {}) && tGuest.Begin(Tls::GuestSide{Tls::Entry::HostAsks, "", {}}, {}));
    CHECK(Soon([&] {
        tGuest.Channel().Handshake();
        tHost.Channel().Handshake();
        return tGuest.Channel().Done() && tHost.Channel().Done();
    }));
    tGuest.SetStage(Wire::Stage::Play);
    constexpr size_t kPieces = 10;
    const Bytes aMessage(500, 0x26);
    const auto fnFill = [&] {
        while (tHost.Waiting() < 0x10000)
            CHECK(tHost.SendEngine(Wire::Side::Host, aMessage.data(), aMessage.size()));
    };
    fnFill();
    tHost.Send(Wire::BundleHead{1, uint32_t(kPieces * kBundlePiece)});
    tHost.SendPieces(std::make_shared<Bytes>(kPieces * kBundlePiece, uint8_t(7)));
    size_t nPieces = 0, nHeads = 0, nFrames = 0;
    bool bPieceBefore = false, bRight = true;
    for (int i = 0; i < 2000 && nPieces < kPieces && bRight; i++) {
        fnFill();
        CHECK(tHost.Flush());
        size_t nBudget = 0x1000;
        Line::Got e;
        while ((e = tGuest.Next(&nBudget, BootNow())) == Line::Got::Frame) {
            const bool bPiece = tGuest.Is() == Wire::Kind::Piece;
            bRight &= !bPiece || (nHeads == 1 && !bPieceBefore);
            bPieceBefore = bPiece;
            nHeads += tGuest.Is() == Wire::Kind::Bundle;
            nPieces += bPiece;
            nFrames += !bPiece;
        }
        bRight &= e == Line::Got::Nothing || e == Line::Got::More;
    }
    printf("  %zu pieces among %zu frames\n", nPieces, nFrames);
    CHECK(bRight && nHeads == 1 && nPieces == kPieces && nFrames > kPieces * 100);
}

// ---- trouble ----

void TestSilence() {
    Hosting tHost;
    tHost.Start();
    Relay tWay(tHost.Show().nPort);
    Phone tMaira("Maira");
    CHECK(tMaira.Join(tHost, tWay.Port()));
    tWay.m_bHang = true;
    tWay.m_bCutNow = true;
    CHECK(Soon([&] { return tWay.m_nCut == 1; }));
    const auto fnJump = [&](milliseconds t) {
        tHost.Jump(t);
        tMaira.p->ClockChanged();
        usleep(50000);
    };
    fnJump(seconds(7));
    CHECK(tHost.StateOf("Maira") == Seat::Playing);
    fnJump(seconds(4));
    CHECK(tHost.StateOf("Maira") == Seat::Weak && tHost.Got(Event::Weak) && tMaira.Got(Event::Weak) && !tMaira.Got(Event::Lost));
    fnJump(seconds(7));
    CHECK(tHost.Seated() == 2);
    fnJump(seconds(3));
    CHECK(Soon([&] { return tHost.Seated() == 1 && tHost.Got(Event::Lost) && tMaira.Got(Event::Lost) && tMaira.tClient.HasEnded(); }));
}

// Trouble with saving, on both sides.
// Too much for a save while the one before is still being written: that is the last the player hears, not "saved". Also when they leave then.
void TestLargeAfter() {
    for (const bool bLeaves : {false, true}) {
        Hosting tHost;
        tHost.Start();
        Phone tMaira("Maira");
        CHECK(tMaira.Join(tHost) && tMaira.p->WaitSave(tMaira.p->AskSave(), 8000) == SaveState::Written);
        const uint32_t nValue = bLeaves ? 51 : 50;
        CHECK(tMaira.tClient.Walk(nValue) && Soon([&] { return tHost.pServer->ValueOf("Maira") == nValue; }));
        const uint32_t nBefore = tMaira.p->LastSave().nOnDisk;
        With([] { g.nWriteMs = 2000; });
        tHost.Jump(seconds(3));
        CHECK(tHost.p->WaitSave(tHost.p->AskSave(), 8000) == SaveState::Written);  // the host asks: the guest's own ask would wait for the write
        CHECK(Soon([&] { return tMaira.p->LastSave().nOnDisk > nBefore; }));
        tHost.pServer->m_nTooLargeSeat = 1;
        tHost.Jump(seconds(3));
        CHECK(tHost.p->WaitSave(tHost.p->AskSave(), 8000) == SaveState::Written);
        CHECK(FileValue("Maira") != nValue);
        CHECK(!bLeaves || tMaira.Leave() == SaveState::TooLarge);
        CHECK(Soon([&] { return FileValue("Maira") == nValue; }));
        CHECK(Soon([&] { return tMaira.p->LastSave().eState == SaveState::TooLarge; }));
        usleep(300000);
        CHECK(tMaira.p->LastSave().eState == SaveState::TooLarge && tMaira.p->LastSave().nWritten > nBefore);
        With([] { g.nWriteMs = 0; });
    }
}

void TestSaving() {
    Hosting tHost;
    tHost.Start();
    Phone tMaira("Maira");
    CHECK(tMaira.Join(tHost) && tMaira.p->WaitSave(tMaira.p->AskSave(), 8000) == SaveState::Written);
    // What became of the stash is told with the save it came in, not before.
    CHECK(tMaira.p->LastLoss().eWhat == Loss::Nothing);
    With([] { g.tLoss = {Loss::Items, 80, 12}; });
    CHECK(tMaira.p->LastLoss().eWhat == Loss::Nothing);
    CHECK(tMaira.p->WaitSave(tMaira.p->AskSave(), 8000) == SaveState::Written);
    CHECK(tMaira.p->LastLoss().eWhat == Loss::Items && tMaira.p->LastLoss().nBefore == 80 && tMaira.p->LastLoss().nNow == 12);
    With([] { g.tLoss = {}; });
    CHECK(tMaira.p->WaitSave(tMaira.p->AskSave(), 8000) == SaveState::Written && tMaira.p->LastLoss().eWhat == Loss::Nothing);
    With([] { g.bFull = true; });
    CHECK(Soon([&] { return tHost.Got(Event::HostIsFull) && tMaira.Got(Event::HostIsFull); }));
    CHECK(tMaira.p->WaitSave(tMaira.p->AskSave(), 8000) == SaveState::HostIsFull && tHost.p->WaitSave(tHost.p->AskSave(), 8000) == SaveState::HostIsFull);
    Phone tLate("Late");
    CHECK(tLate.Try(tHost.Show().nPort, Entry::Pin, tHost.Show().sPin) == Verdict::HostIsFull);
    usleep(100000);
    CHECK(WithResult([] { return g.nNotTaken <= 3; }));  // tried for each new ask, then every ten seconds
    With([] { g.bFull = false; });
    tMaira.tClient.Walk(41);
    CHECK(Soon([&] { return tHost.pServer->ValueOf("Maira") == 41; }));
    tHost.Jump(seconds(10));
    CHECK(Soon([] { return FileValue("Maira") == 41; }));
    // Too much for a save file: only this player is told.
    tHost.pServer->m_nTooLargeSeat = 1;
    CHECK(tHost.p->WaitSave(tHost.p->AskSave(), 8000) == SaveState::Written && tMaira.p->WaitSave(tMaira.p->AskSave(), 8000) == SaveState::TooLarge);
    tHost.pServer->m_nTooLargeSeat = -1;
    With([] { g.eArrives = SaveState::NoSpace; });
    CHECK(tMaira.p->WaitSave(tMaira.p->AskSave(), 8000) == SaveState::NoSpace && KeptSaves() == 1);
    With([] { g.eArrives = SaveState::Written; });
    CHECK(tMaira.p->WaitSave(tMaira.p->AskSave(), 8000) == SaveState::Written && Soon([] { return KeptSaves() == 0; }));
    // Every minute without an ask, for everybody at once.
    const int nCommits = tHost.pServer->m_nCommits;
    tMaira.tClient.Walk(42);
    CHECK(Soon([&] { return tHost.pServer->ValueOf("Maira") == 42; }));
    for (int i = 0; i < 9; i++) {
        tHost.Jump(seconds(7));
        tMaira.p->ClockChanged();
        usleep(50000);
    }
    CHECK(Soon([] { return FileValue("Maira") == 42; }) && tHost.pServer->m_nCommits == nCommits + 1);
    // The note can't be written before a message: it isn't sent, and the game ends.
    With([] { g.nFailSendingAt = g.nBeforeSending + 2; });
    CHECK(tMaira.tClient.Drop(43) && tMaira.tClient.Drop(44));
    CHECK(Soon([&] { return tMaira.Got(Event::Lost) && tHost.Seated() == 1; }) && tHost.pServer->ValueOf("Maira") == 0);
    CHECK(tMaira.p->LastSave().eState == SaveState::WriteFailed);
    With([] { g.nFailSendingAt = 0; });
    // An ask means everything that was sent before it, also what the server hasn't read yet.
    CHECK(tMaira.Join(tHost));
    tHost.pServer->m_bDeaf = true;
    CHECK(tMaira.tClient.Walk(46));
    int nAsk = tMaira.p->AskSave();
    usleep(50000);
    tHost.Jump(seconds(3));
    usleep(50000);
    tHost.pServer->m_bDeaf = false;
    CHECK(tMaira.p->WaitSave(nAsk, 8000) == SaveState::Written && FileValue("Maira") == 46);
    // Asks close together become one.
    tHost.Jump(seconds(3));
    CHECK(tMaira.p->WaitSave(tMaira.p->AskSave(), 8000) == SaveState::Written);
    for (int i = 0; i < kHurriedSaves; i++) {
        CHECK(tMaira.p->WaitSave(tMaira.p->AskSave(), 8000) == SaveState::Written);
    }
    const int nThen = tHost.pServer->m_nCommits;
    for (int i = 0; i < 5; i++) {
        nAsk = tMaira.p->AskSave();
        usleep(20000);
    }
    CHECK(tMaira.tClient.Walk(47) && Soon([&] { return tHost.pServer->ValueOf("Maira") == 47; }));  // so all asks are there
    CHECK(tHost.pServer->m_nCommits == nThen);
    tHost.Jump(seconds(2));
    CHECK(tMaira.p->WaitSave(nAsk, 8000) == SaveState::Written && tHost.pServer->m_nCommits == nThen + 1);
    CHECK(tMaira.Leave() == SaveState::Written && Soon([&] { return tHost.Seated() == 1; }));
    // One that leaves and never says that its save is written: fifteen seconds, then the seat is free.
    CHECK(tMaira.Join(tHost) && tMaira.p->WaitSave(tMaira.p->AskSave(), 8000) == SaveState::Written);
    With([] { g.nWriteMs = 1500; });
    CHECK(tHost.Got(Event::Joined) && (tHost.aEvents.clear(), true) && tMaira.tClient.Walk(45) && tMaira.tClient.Leave() && Soon([&] { return tHost.Got(Event::Left); }));
    tHost.Jump(seconds(14));
    usleep(50000);
    CHECK(tHost.Seated() == 2);
    tHost.Jump(milliseconds(1500));
    CHECK(Soon([&] { return tHost.Seated() == 1; }, 700));
    With([] { g.nWriteMs = 0; });
}

// The client dies without a word: the server is told in its place, and the last save still arrives.
void TestClientDies() {
    Hosting tHost;
    tHost.Start();
    Phone tMaira("Maira");
    CHECK(tMaira.Join(tHost));
    CHECK(tMaira.tClient.Walk(51));
    tMaira.tClient.Close();
    CHECK(Soon([&] { return FileValue("Maira") == 51 && tHost.Seated() == 1; }) && Soon([] { return Notes() == 0; }));
    // Leaving while joining, with and without a word.
    for (const bool bWord : {true, false}) {
        CHECK(tMaira.Try(tHost.Show().nPort, Entry::Pin, tHost.Show().sPin) == Verdict::Welcome);
        tMaira.tClient.Open(tMaira.p->TakeClientSocket());
        CHECK(tMaira.tClient.Logon("Maira", false) && Soon([&] { return tMaira.tClient.Heard("welcome"); }));
        if (bWord)
            tMaira.tClient.Leave();
        else
            tMaira.tClient.Close();
        CHECK(Soon([&] { return tHost.Seated() == 1; }));
        tMaira.p->Leave();
        CHECK(Soon([&] { return tMaira.p->IsOver(); }));
    }
    // An impossible message from the own server ends the game for the host, not the app.
    CHECK(tMaira.Join(tHost));
    tMaira.p->ClientFault();
    CHECK(Soon([&] { return tHost.Seated() == 1; }));
}

// What isn't allowed ends only the connection that sent it.
void TestFaults() {
    Hosting tHost;
    tHost.Start();
    tHost.pServer->m_bEcho = true;
    Phone tMaira("Maira");
    CHECK(tMaira.Join(tHost));
    const auto fnIn = [&](Stranger* pt) {
        Wire::SeatGiven tSeat;
        CHECK(pt->InWithPin(tHost.Show().sPin));
        pt->Say(Stranger::Hello("Rogue"));
        CHECK(pt->Answer() == Verdict::Welcome && pt->Upload(Character("Rogue"), &tSeat));
        pt->Say(Wire::Ready{});
        pt->p->SetStage(Wire::Stage::Play);
        CHECK(Soon([&] { return tHost.StateOf("Rogue") == Seat::Joining; }));
    };
    const auto fnEnds = [&](Stranger* pt, Wire::Ended::Why eWhy) {
        Wire::Kind e;
        bool bSaid = false;
        while (pt->Next(&e)) {
            Wire::Ended t;
            bSaid |= e == Wire::Kind::Ended && Wire::Read(pt->p->Content().data(), pt->p->Content().size(), &t) && t.eWhy == eWhy;
        }
        CHECK(bSaid && Soon([&] { return tHost.Seated() == 2; }));
    };
    Bytes aLogon(37);
    aLogon[0] = 0x68, aLogon[5] = 1, aLogon[7] = 3, aLogon[8] = 14;
    memcpy(&aLogon[0x15], "Rogue", 5);
    const auto fnEngine = [](Stranger* pt, const Bytes& a) { CHECK(pt->p->SendEngine(Wire::Side::Guest, a.data(), a.size()) && Soon([&] { return !pt->p->Flush() || pt->p->IsIdle(); })); };
    // Before the logon; somebody else's name; the old upload; half a message; two at once; a frame of a kind that may not come.
    Bytes aOther = aLogon;
    memcpy(&aOther[0x15], "Maira", 5);
    for (const std::vector<Bytes>& aSent : {std::vector<Bytes>{{0x01, 0, 0, 0, 0}}, {aOther}, {aLogon, Bytes{0x6C, 1, 2, 3}}, {aLogon, {0x6B}, {0x01, 0, 0}}, {aLogon, {0x6B}, {0x66, 1, 0, 0}}, {aLogon, aLogon}}) {
        Stranger t(tHost.Show().nPort);
        fnIn(&t);
        for (const Bytes& a : aSent)
            fnEngine(&t, a);
        fnEnds(&t, Wire::Ended::BadMessage);
    }
    {
        Stranger t(tHost.Show().nPort);
        fnIn(&t);
        t.Say(Stranger::Hello("Rogue"));
        fnEnds(&t, Wire::Ended::BadMessage);
    }
    // More asks than anybody has open.
    {
        Stranger t(tHost.Show().nPort);
        fnIn(&t);
        tHost.pServer->m_bStuck = true;
        for (uint32_t i = 1; i <= 17; i++)
            t.p->Send(Wire::AskSave{i});
        t.p->Flush();
        Wire::Kind e;
        bool bEnded = false;
        while (!bEnded && t.Next(&e))
            bEnded = e == Wire::Kind::Ended;
        CHECK(bEnded);
        tHost.pServer->m_bStuck = false;
        CHECK(Soon([&] { return tHost.Seated() == 2; }));
    }
    // Everything at the maximum rate: slower first, then over; nobody else notices.
    {
        Stranger t(tHost.Show().nPort);
        fnIn(&t);
        fnEngine(&t, aLogon);
        fnEngine(&t, {0x6B});
        std::atomic<bool> bStop{false};
        std::thread tSender([&] {
            Bytes a;
            for (int i = 0; i < 500; i++)
                Wire::WriteEngine(Wire::Side::Guest, Bytes{0x01, 0, 0, 0, 0}.data(), 5, &a);
            while (!bStop) {
                pollfd tPoll{t.p->Get(), POLLOUT, 0};
                poll(&tPoll, 1, 50);
                if (t.p->Channel().Write(a.data(), a.size()) < 0)
                    return;
            }
        });
        uint32_t n = 1000;
        const Time tStart = BootNow();
        CHECK(Soon([&] {
            tHost.Jump(milliseconds(150));
            tMaira.p->ClockChanged();
            tMaira.tClient.Walk(++n);
            return Soon([&] { return tMaira.tClient.Heard(std::to_string(n)); }, 1000) && tHost.Seated() == 2;
        }, 20000));
        printf("  too much was over after %d ms on the clock\n", int((n - 1000) * 150 + uint32_t(std::chrono::duration_cast<milliseconds>(BootNow() - tStart).count())));
        CHECK((n - 1000) * 150 > 8000 && (n - 1000) * 150 < 16000);
        bStop = true;
        tSender.join();
    }
    CHECK(tHost.StateOf("Maira") == Seat::Playing);
    // The same with the gate's own messages.
    {
        Stranger t(tHost.Show().nPort);
        fnIn(&t);
        Wire::Ended::Why eWhy = Wire::Ended::Leaves;
        int nMs = 0;
        CHECK(Soon([&] {
            for (int i = 0; i < 100; i++)
                t.p->Send(Wire::Back{});
            t.p->Flush();
            tHost.Jump(milliseconds(150));
            tMaira.p->ClockChanged();
            nMs += 150;
            usleep(3000);
            size_t nBudget = 0x10000;
            Wire::Ended tEnded;
            while (t.p->Next(&nBudget, BootNow()) == Line::Got::Frame)
                if (t.p->Is() == Wire::Kind::Ended && Wire::Read(t.p->Content().data(), t.p->Content().size(), &tEnded))
                    eWhy = tEnded.eWhy;
            return tHost.Seated() == 2;
        }, 20000) && eWhy == Wire::Ended::TooMany && nMs > 8000 && nMs < 16000);
    }
    CHECK(tHost.StateOf("Maira") == Seat::Playing);
    // The host's server says something impossible.
    tHost.p->Fault(1, "test");
    CHECK(Soon([&] { return tHost.Seated() == 1; }));
    // The host's server ends a player who hasn't left.
    CHECK(tMaira.Join(tHost));
    tHost.pServer->m_nKickSeat = 1;
    CHECK(Soon([&] { return tMaira.Got(Event::Lost) && tHost.Seated() == 1; }) && !tMaira.Got(Event::Ended));
}

// The host's game can't take a character: the guest hears that, and nothing is left of it on either phone.
void TestCantLoad() {
    Hosting tHost;
    tHost.Start();
    Phone tMaira("Maira", 33);
    for (const int nMs : {0, 50, -1, 51}) {
        tHost.pServer->m_bSaysSo = nMs == 51;
        tHost.pServer->m_bWordFirst = nMs < 0;
        tHost.pServer->m_nRefuseSeat = 1;
        tHost.pServer->m_nRefusedMs = std::max(nMs, 0);
        CHECK(tMaira.Try(tHost.Show().nPort, Entry::Pin, tHost.Show().sPin) == Verdict::Welcome && Notes() == 1);
        tMaira.tClient.Open(tMaira.p->TakeClientSocket());
        CHECK(tMaira.tClient.Logon("Maira", false) && tMaira.tClient.Enter());
        CHECK(Soon([&] { return tMaira.Got(Event::CantLoad) && tMaira.tClient.HasEnded() && tHost.Seated() == 1; }));
        CHECK(Soon([&] { return tMaira.p->IsOver() && Notes() == 0; }));
        CHECK(!tMaira.Got(Event::Lost) && !tMaira.Got(Event::Ended));
        CHECK(FileValue("Maira") == 33);
        CHECK(KeptSaves() == 0);
    }
    CHECK(tMaira.Join(tHost) && tMaira.Leave(34) == SaveState::Written && FileValue("Maira") == 34);
}
// What another host may say: the same after a save isn't believed, and a reason this version doesn't know is a lost connection.
void TestStrangeEnds() {
    Socket tListen(socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0));
    CHECK(BindTo(tListen.Get(), kHere) && listen(tListen.Get(), 8) == 0);
    sockaddr_in tAt{};
    socklen_t nAt = sizeof tAt;
    CHECK(getsockname(tListen.Get(), reinterpret_cast<sockaddr*>(&tAt), &nAt) == 0);
    for (const bool bUnknown : {false, true}) {
        Phone tMaira("Maira");
        tMaira.Begin(ntohs(tAt.sin_port), Entry::HostAsks);
        Stranger t(tListen);
        t.AsHost();
        CHECK(tMaira.Result() == Verdict::Welcome);
        tMaira.tClient.Open(tMaira.p->TakeClientSocket());
        if (bUnknown) {
            Bytes a;
            CHECK(Wire::Write(Wire::Ended{Wire::Ended::CantLoad}, &a));
            a.back()++;
            CHECK(t.p->Channel().Write(a.data(), a.size()) == int(a.size()));
        } else {
            t.SayBundle(Character("Maira", 20), 1);
            Wire::Written tWritten;
            CHECK(t.Get(Wire::Kind::Written, &tWritten));
            t.Say(Wire::Ended{Wire::Ended::CantLoad});
        }
        CHECK(Soon([&] { return tMaira.Got(Event::Lost) && tMaira.tClient.HasEnded(); }) && !tMaira.Got(Event::CantLoad));
        t.p.reset();
        CHECK(Soon([&] { return tMaira.p->IsOver(); }) && Notes() == 1 && FileValue("Maira") == (bUnknown ? 5u : 20u));
        With([] { g.aNotes.clear(); });
    }
}

// A guest who never stops sending: engine messages without a pause, and their word for every save behind them.
struct Flooder : Stranger {
    using Stranger::Stranger;
    Bytes aSends;  // one message of the engine, else Away and Back
    bool bConfirms = true;
    uint32_t nNumber = 0, nLeft = 0;
    int nEnds = 0;
    Wire::Ended::Why eWhy = Wire::Ended::Leaves;

    void In(Hosting& tHost) {
        const int nIn = tHost.pServer->m_nIn;
        Wire::SeatGiven tSeat;
        CHECK(InWithPin(tHost.Show().sPin));
        Say(Hello("Rogue"));
        CHECK(Answer() == Verdict::Welcome && Upload(Character("Rogue"), &tSeat));
        Say(Wire::Ready{});
        p->SetStage(Wire::Stage::Play);
        Bytes aLogon(37);
        aLogon[0] = 0x68, aLogon[5] = 1, aLogon[7] = 3, aLogon[8] = 14;
        memcpy(&aLogon[0x15], "Rogue", 5);
        for (const Bytes& a : {aLogon, Bytes{0x6B}})
            CHECK(p->SendEngine(Wire::Side::Guest, a.data(), a.size()));
        CHECK(Soon([&] { return Step(), tHost.StateOf("Rogue") == Seat::Playing && tHost.pServer->m_nIn > nIn; }));
    }
    // False: the connection is over.
    bool Step() {
        for (int i = 0; i < 1000 && p->Waiting() < 0x10000; i++) {
            if (!aSends.empty())
                p->SendEngine(Wire::Side::Guest, aSends.data(), aSends.size());
            else if (bAsks)
                p->Send(Wire::AskSave{1});
            else if (bAway)
                p->Send(Wire::Away{}), p->Send(Wire::Back{});
        }
        const bool bOpen = p->Flush();
        size_t nBudget = 0x10000;
        Line::Got e;
        while ((e = p->Next(&nBudget, BootNow())) == Line::Got::Frame) {
            const Bytes& a = p->Content();
            Wire::BundleHead tHead;
            Wire::Ended tEnded;
            if (p->Is() == Wire::Kind::Bundle && Wire::Read(a.data(), a.size(), &tHead)) {
                nNumber = tHead.nNumber;
                nLeft = tHead.nPacked;
            } else if (p->Is() == Wire::Kind::Piece && (nLeft -= uint32_t(a.size())) == 0 && bConfirms) {
                p->Send(Wire::Written{nNumber});
            } else if (p->Is() == Wire::Kind::Ended && Wire::Read(a.data(), a.size(), &tEnded)) {
                eWhy = tEnded.eWhy;
                nEnds++;
            }
        }
        return bOpen && e != Line::Got::Over;
    }
    bool bAway = false, bAsks = false;
};
const Bytes kPing(13, 0x6D);

// What the host reads about a player: "away" only if their app said so, not when they left or were lost.
void TestSeatStates() {
    Hosting tHost;
    tHost.Start();
    const auto fnGoes = [&](const std::string& sName, Seat::State eBefore) {
        std::vector<Seat::State> a;
        CHECK(Soon([&] {
            const Seat::State e = tHost.StateOf(sName);
            if (a.empty() || a.back() != e)
                a.push_back(e);
            tHost.pServer->m_bStuck = a.back() == eBefore;  // else the seat could be free before anybody looks
            return e == Seat::Free;
        }));
        CHECK((a == std::vector<Seat::State>{eBefore, Seat::Leaving, Seat::Free}) || (a == std::vector<Seat::State>{Seat::Leaving, Seat::Free}));
    };
    for (const bool bLost : {false, true}) {
        Phone tMaira("Maira");
        Relay tWay(tHost.Show().nPort);
        CHECK(tMaira.Join(tHost, tWay.Port()));
        With([] { g.nWriteMs = 200; });
        tHost.pServer->Stick();
        if (bLost)
            tWay.m_bCutNow = true;
        else
            CHECK(tMaira.tClient.Leave());
        fnGoes("Maira", Seat::Playing);
        With([] { g.nWriteMs = 0; });
    }
    for (const bool bLost : {false, true}) {
        Flooder t(tHost.Show().nPort);
        t.In(tHost);
        t.Say(Wire::Away{});
        CHECK(Soon([&] { return tHost.StateOf("Rogue") == Seat::Away; }));
        t.Say(Wire::Back{});
        CHECK(Soon([&] { return tHost.StateOf("Rogue") == Seat::Playing; }));
        t.Say(Wire::Away{});
        CHECK(Soon([&] { return tHost.StateOf("Rogue") == Seat::Away; }));
        tHost.pServer->Stick();
        if (bLost)
            t.p.reset();
        else
            t.Say(Wire::Ended{Wire::Ended::Leaves});
        fnGoes("Rogue", Seat::Away);
    }
}

// As D2PocketActivity and SDL do it: an ask in onPause, one in onStop and one in the watch, where only the last two are waited for.
void TestGuestAway() {
    Hosting tHost;
    tHost.Start();
    Phone tMaira("Maira"), tAnna("Anna");
    CHECK(tMaira.Join(tHost) && tAnna.Join(tHost));
    CHECK(tMaira.p->WaitSave(tMaira.p->AskSave(), 8000) == SaveState::Written);
    tHost.Jump(seconds(3));
    for (uint32_t i = 0; i < 2; i++) {
        tAnna.aEvents.clear();
        CHECK(tMaira.tClient.Walk(70 + i));
        const Time tStart = BootNow();
        tMaira.p->AskSave();
        CHECK(Soon([&] { return FileValue("Maira") == 70 + i; }) && tMaira.tClient.Walk(80 + i));
        const SaveState eStop = tMaira.p->WaitSave(tMaira.p->AskSave(), 1500);
        CHECK(eStop == SaveState::Written && FileValue("Maira") == 80 + i && tHost.StateOf("Maira") == Seat::Playing);
        CHECK(tMaira.tClient.Walk(90 + i));
        const int nAsk = tMaira.p->AskSave();
        tMaira.p->SetAway(true);
        CHECK(tMaira.p->WaitSave(nAsk, 1500) == SaveState::Written && FileValue("Maira") == 90 + i);
        const int nMs = int(std::chrono::duration_cast<milliseconds>(BootNow() - tStart).count());
        printf("  leaving the app took %d ms\n", nMs);
        CHECK(nMs < 1500);
        CHECK(Soon([&] { return tHost.StateOf("Maira") == Seat::Away && tAnna.Got(Event::LeftApp); }, 1000));
        CHECK(!tMaira.Got(Event::LeftApp));
        tMaira.p->SetAway(false);
        CHECK(Soon([&] { return tHost.StateOf("Maira") == Seat::Playing; }));
        tHost.Jump(seconds(8));
    }
    // Leaving while still on the way in: the host hears it as soon as they play.
    Phone tCleo("Cleo");
    const Shown t = tHost.Show();
    tCleo.Begin(t.nPort, Entry::Pin, t.sPin);
    tCleo.p->SetAway(true);
    CHECK(tCleo.Result() == Verdict::Welcome && tCleo.Enter() && Soon([&] { return tHost.StateOf("Cleo") == Seat::Away; }));
    // Who has left the game has not left the app.
    CHECK(Soon([&] { return tAnna.Got(Event::LeftApp); }));
    tAnna.aEvents.clear();
    tHost.Jump(seconds(8));
    With([] { g.nWriteMs = 300; });
    CHECK(tMaira.tClient.Leave() && Soon([&] { return tHost.StateOf("Maira") == Seat::Leaving; }));
    tMaira.p->SetAway(true);
    CHECK(Soon([&] { return tAnna.Got(Event::Left); }) && !tAnna.Got(Event::LeftApp));
    With([] { g.nWriteMs = 0; });
}

// One that asks and leaves the app without end gets few saves more than the host would make anyway.
void TestAskFlood() {
    Hosting tHost;
    tHost.Start();
    Phone tMaira("Maira");
    CHECK(tMaira.Join(tHost));
    for (int nSeat = 0; nSeat < 2; nSeat++) {  // coming back brings no new ones
        Flooder t(tHost.Show().nPort);
        t.In(tHost);
        tMaira.aEvents.clear();
        const int nBefore = tHost.pServer->m_nCommits;
        const Time tStart = BootNow();
        uint32_t nAsk = 0;
        while (BootNow() - tStart < seconds(5)) {
            t.Say(Wire::Away{});
            t.Say(Wire::AskSave{++nAsk});
            t.Say(Wire::Back{});
            CHECK(t.Step());
            usleep(150000);
        }
        tMaira.Got(Event::LeftApp);
        const int nCommits = tHost.pServer->m_nCommits - nBefore;
        const auto nTold = std::count(tMaira.aEvents.begin(), tMaira.aEvents.end(), Event::LeftApp);
        printf("  %u asks, %d saves, told %d times\n", nAsk, nCommits, int(nTold));
        CHECK(nAsk > 15 && nCommits >= 2 && nCommits <= (nSeat ? 6 : 7) && nTold >= 1 && nTold <= 3);
        CHECK(tMaira.p->WaitSave(tMaira.p->AskSave(), 1500) == SaveState::Written);  // the others keep their own
        t.p.reset();
        CHECK(Soon([&] { return tHost.Seated() == 2; }));
    }
}

// While the guest's phone writes a save, they go on walking. What moves an item waits for its note, and what comes after it waits too.
void TestFreeMoves() {
    Hosting tHost;
    tHost.Start();
    tHost.pServer->m_bEcho = true;
    Phone tMaira("Maira");
    CHECK(tMaira.Join(tHost) && tMaira.p->WaitSave(tMaira.p->AskSave(), 8000) == SaveState::Written);
    tHost.Jump(seconds(3));
    const auto Took = [&](uint32_t n) {
        const Time tStart = BootNow();
        CHECK(Soon([&] { return tMaira.tClient.Heard(std::to_string(n)); }));
        return int(std::chrono::duration_cast<milliseconds>(BootNow() - tStart).count());
    };
    With([] { g.nWriteMs = 1500; });
    CHECK(tHost.p->WaitSave(tHost.p->AskSave(), 8000) == SaveState::Written && Soon([&] { const SaveInfo t = tMaira.p->LastSave(); return t.nOnDisk > t.nWritten; }));
    CHECK(tMaira.tClient.Walk(501));
    const int nWalk = Took(501);
    const int nNotes = WithResult([] { return g.nBeforeSending; });
    CHECK(tMaira.tClient.Drop(502));
    usleep(50000);  // so that they don't come in one piece
    CHECK(tMaira.tClient.Walk(503));
    const int nAfter = Took(503);
    printf("  a walk took %d ms, one behind an item %d ms\n", nWalk, nAfter);
    CHECK(nWalk < 500 && nAfter > 500 && WithResult([] { return g.nBeforeSending; }) > nNotes);
    const auto fnAt = [&](const char* sz) { return std::find(tMaira.tClient.m_aSaid.begin(), tMaira.tClient.m_aSaid.end(), sz) - tMaira.tClient.m_aSaid.begin(); };
    CHECK(fnAt("501") < fnAt("502") && fnAt("502") < fnAt("503") && tMaira.p->LastSave().eState == SaveState::Written);
    With([] { g.nWriteMs = 0; });
}

// The end of the game doesn't wait for one.
void TestFloodEnd() {
    Hosting tHost;
    tHost.Start();
    Phone tMaira("Maira");
    CHECK(tMaira.Join(tHost));
    Flooder t(tHost.Show().nPort);
    t.In(tHost);
    t.aSends = kPing;
    for (const Time tEnd = BootNow() + milliseconds(3500); BootNow() < tEnd;)
        CHECK(t.Step());  // from now on the brake holds for seconds
    CHECK(tHost.StateOf("Rogue") == Seat::Playing && tMaira.tClient.Walk(77) && Soon([&] { return t.Step(), tHost.pServer->ValueOf("Maira") == 77; }));
    const Time tStart = BootNow();
    tHost.p->Close(Event::Ended);
    int nSaved = 0, nAll = 0;
    CHECK(Soon([&] { return t.Step(), tHost.p->IsClosing(&nSaved, &nAll) || nAll > 0; }) && Soon([&] { return t.Step(), !tHost.p->IsClosing(&nSaved, &nAll); }, 20000));
    const int nMs = int(std::chrono::duration_cast<milliseconds>(BootNow() - tStart).count());
    printf("  the end took %d ms, %d of %d saved\n", nMs, nSaved, nAll);
    CHECK(nMs < 2000 && nSaved == 2 && nAll == 2 && FileValue("Maira") == 77 && KeptSaves() == 0);
}

// One the server has let go, while the others play: whatever they send, it is over soon, and nobody notices.
void TestFloodGone() {
    Hosting tHost;
    tHost.Start();
    tHost.pServer->m_bEcho = true;
    Phone tMaira("Maira");
    CHECK(tMaira.Join(tHost));
    uint32_t n = 1000;
    for (const int nWhat : {0, 1, 2}) {
        const bool bOwn = nWhat != 0;
        Flooder t(tHost.Show().nPort);
        t.In(tHost);
        t.bConfirms = false;
        CHECK(t.p->SendEngine(Wire::Side::Guest, Bytes{0x69}.data(), 1) && Soon([&] { return t.Step(), tHost.Got(Event::Left); }));
        tHost.aEvents.clear();
        t.aSends = bOwn ? Bytes{} : kPing;
        t.bAway = nWhat == 1;
        t.bAsks = nWhat == 2;
        const Time tStart = BootNow();
        std::atomic<bool> bOver{false};
        std::thread tSender([&] {
            while (t.Step()) {
                pollfd tPoll{t.p->Get(), POLLIN | POLLOUT, 0};
                poll(&tPoll, 1, 20);
            }
            bOver = true;
        });
        int nWorst = 0, nMs = 0;
        timespec tBefore, tAfter;
        clock_gettime(CLOCK_PROCESS_CPUTIME_ID, &tBefore);
        while (!bOver && nMs < 20000) {
            const Time tAsked = BootNow();
            CHECK(tMaira.tClient.Walk(++n) && Soon([&] { return tMaira.tClient.Heard(std::to_string(n)); }));
            nWorst = std::max(nWorst, int(std::chrono::duration_cast<milliseconds>(BootNow() - tAsked).count()));
            nMs = int(std::chrono::duration_cast<milliseconds>(BootNow() - tStart).count());
            usleep(20000);
        }
        clock_gettime(CLOCK_PROCESS_CPUTIME_ID, &tAfter);
        tSender.join();
        printf("  %s: over after %d ms, %d ms of processor time, the others' slowest answer %d ms, why %d\n", nWhat == 2 ? "asks" : bOwn ? "the gate's own" : "the engine's", nMs, int((tAfter.tv_sec - tBefore.tv_sec) * 1000 + (tAfter.tv_nsec - tBefore.tv_nsec) / 1000000), nWorst, int(t.eWhy));
        CHECK(t.eWhy == Wire::Ended::TooMany && nMs < (bOwn ? 13000 : kChecked ? 13000 : 5000) && nWorst < 1000);  // the engine's: after so many bytes, so a slow build takes longer
        CHECK(Soon([&] { return tHost.Seated() == 2; }) && tHost.StateOf("Maira") == Seat::Playing && KeptSaves() == 1);
        With([] { g.aKept.clear(); });
    }
}

// One that doesn't read: the others go on, and after ten seconds with a megabyte waiting it is over.
void TestSlow() {
    Hosting tHost;
    tHost.Start();
    tHost.pServer->m_bEcho = true;
    Relay tWay(tHost.Show().nPort);
    Phone tMaira("Maira"), tSlow("Slow");
    tSlow.fnNow = BootNow;  // it isn't the one that gives up
    CHECK(tMaira.Join(tHost) && tSlow.Join(tHost, tWay.Port()));
    tWay.m_bStopGuest = true;
    int nWorst = 0;
    uint32_t n = 100;
    const auto fnOthers = [&] {
        const Time tStart = BootNow();
        tMaira.tClient.Walk(++n);
        CHECK(Soon([&] {
            tHost.tOwn.Pump();
            return tMaira.tClient.Heard(std::to_string(n));
        }));
        nWorst = std::max(nWorst, int(std::chrono::duration_cast<milliseconds>(BootNow() - tStart).count()));
    };
    const Time tBegin = BootNow();
    for (int i = 0; i < 400 && BootNow() - tBegin < seconds(7); i++) {
        tHost.pServer->m_nFlood = 200;
        fnOthers();
    }
    CHECK(tHost.Seated() == 3);
    for (int i = 0; i < 11 && tHost.Seated() == 3; i++) {
        tHost.Jump(seconds(1));
        tMaira.p->ClockChanged();
        usleep(20000);
        fnOthers();
    }
    CHECK(Soon([&] { return tHost.Seated() == 2; }) && tHost.StateOf("Maira") == Seat::Playing);
    printf("  the others' slowest answer: %d ms\n", nWorst);
    // A client that doesn't read for a while loses nothing.
    for (int i = 0; i < 80; i++) {
        tHost.pServer->m_nFlood = 200;
        CHECK(Soon([&] { return tHost.pServer->m_nFlood == 0; }));
        tHost.tOwn.Pump();
    }
    tMaira.tClient.m_aSaid.clear();
    fnOthers();
    CHECK(tMaira.tClient.m_aSaid.size() >= 10000);
    // Nor a server.
    tHost.pServer->m_bStuck = true;
    for (uint32_t i = 1; i <= 1500; i++) {
        CHECK(tMaira.tClient.Walk(5000 + i));
        if (i % 100 == 0)
            usleep(5000), tHost.Jump(seconds(1)), tMaira.p->ClockChanged();
    }
    tHost.pServer->m_bStuck = false;
    CHECK(Soon([&] { return tHost.pServer->ValueOf("Maira") == 6500; }) && tHost.StateOf("Maira") == Seat::Playing);
}

// Cut after every so many bytes, both ways, by an end and by silence: nobody hangs, no seat stays taken, no save is lost.
void TestCut() {
    Hosting tHost;
    tHost.Start();
    const uint16_t nPort = tHost.Show().nPort;
    int64_t aAll[2];
    {
        Relay tWay(nPort);
        Phone t("Maira");
        CHECK(t.Join(tHost, tWay.Port()) && t.Leave(9) == SaveState::Written);
        aAll[0] = tWay.m_aPassed[0];
        aAll[1] = tWay.m_aPassed[1];
    }
    int nCuts = 0, nIn = 0;
    const size_t nStep = 23;
    for (int nWay = 0; nWay < 2; nWay++)
        for (int64_t nAt = int64_t(g_nPart * nStep); nAt < aAll[nWay]; nAt += int64_t(nStep * g_nParts)) {
            Relay tWay(nPort);
            tWay.m_aCutAt[nWay] = nAt;
            Phone t("Maira");
            const Shown tShown = tHost.Show();
            if (t.Try(tWay.Port(), Entry::Pin, tShown.sPin) == Verdict::Welcome) {
                nIn++;
                if (t.Enter())
                    t.tClient.Walk(uint32_t(10000 + nAt));
                t.tClient.Leave();
                t.p->AskSave();
                t.p->Leave();
            }
            CHECK(Soon([&] { return t.p->IsOver() || (g_nJump += 100, t.p->ClockChanged(), tHost.p->ClockChanged(), false); }));
            CHECK(Soon([&] { return tHost.Seated() == 1; }));
            // A save the host has and the guest hasn't is kept, and the guest knows of it.
            With([] {
                for (const auto& k : g.aKept)
                    CHECK(std::any_of(g.aNotes.begin(), g.aNotes.end(), [&](const auto& n) { return n.second.tCollect.aId == k.first; }));
                g.aKept.clear();
                g.aNotes.clear();
            });
            nCuts++;
            if (g_nFailures)
                return void(printf("  way %d, cut at %d\n", nWay, int(nAt)));
        }
    printf("  %d cuts, %d after the welcome\n", nCuts, nIn);
}

// Rubbish at the door, then an honest guest.
void TestFlood() {
    int nWorst = 0;
    const int nRounds = 12;
    for (int nRound = 0; nRound < nRounds; nRound++) {
        Hosting tHost;
        const Shown tShown = tHost.Show();
        std::vector<Socket> a;
        for (int i = 0; i < 60; i++) {
            Socket t(socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0));
            BindTo(t.Get(), g.nNextAddress++);
            sockaddr_in tTo{};
            tTo.sin_family = AF_INET;
            tTo.sin_addr.s_addr = htonl(kHere);
            tTo.sin_port = htons(tShown.nPort);
            (void)connect(t.Get(), reinterpret_cast<const sockaddr*>(&tTo), sizeof tTo);
            pollfd tPoll{t.Get(), POLLOUT, 0};
            poll(&tPoll, 1, 20);
            Bytes aRubbish(size_t(1 + (i * 37 + nRound) % 400), uint8_t(i));
            if (i % 3 == 0)
                memcpy(aRubbish.data(), "D2P\1\0\1\1", std::min<size_t>(7, aRubbish.size()));
            (void)!send(t.Get(), aRubbish.data(), aRubbish.size(), MSG_NOSIGNAL);
            if (i % 2)
                a.push_back(std::move(t));
        }
        a.clear();
        const Time tStart = BootNow();
        Phone tMaira("Maira");
        Verdict e = Verdict::Failed;
        int nTries = 0;
        // Turned away unheard, a player taps again.
        while (nTries < 10 && (e = tMaira.Try(tShown.nPort, Entry::Pin, tShown.sPin, {})) != Verdict::Welcome) {
            CHECK(e == Verdict::Failed || e == Verdict::Silent);
            nTries++;
            usleep(1000000);
        }
        CHECK(e == Verdict::Welcome && tHost.Show().sPin == tShown.sPin);
        nWorst = std::max(nWorst, int(std::chrono::duration_cast<milliseconds>(BootNow() - tStart).count()));
    }
    printf("  %d rounds, an honest guest was in after at most %d ms\n", nRounds, nWorst);
    CHECK(nWorst < 10000);
    // Eight silent ones take every place at the door, for ten seconds and no longer; two of one address at most.
    Hosting tHost;
    const uint16_t nPort = tHost.Show().nPort;
    std::vector<std::unique_ptr<Stranger>> a;
    for (int i = 0; i < 3; i++)
        a.push_back(std::make_unique<Stranger>(nPort, 0x7F000120));
    Wire::Plain t;
    CHECK(!a[2]->Door(t) && a[0]->Door(t));
    for (int i = 0; i < 6; i++)
        a.push_back(std::make_unique<Stranger>(nPort));
    CHECK(!Stranger(nPort).Door(t));
    tHost.Jump(milliseconds(10100));
    usleep(100000);
    CHECK(Stranger(nPort).Door(t));
}

// A message from thread to thread and nothing else: what the machine takes for as many turns as the gate's.
class BareWay {
public:
    BareWay() {
        for (int i = 0; i <= kTurns; i++)
            CHECK(MakePair(&m_aIn[i], &m_aOut[i]));
        for (int i = 0; i < kTurns; i++)
            m_aThreads[i] = std::thread([this, i] {
                for (uint8_t a[5]; Receive(m_aOut[i].Get(), a);)
                    (void)!send(m_aIn[i + 1].Get(), a, sizeof a, MSG_NOSIGNAL);
                m_aIn[i + 1].Close();
            });
    }
    ~BareWay() {
        m_aIn[0].Close();
        for (std::thread& t : m_aThreads)
            t.join();
    }
    bool Pass() {
        uint8_t a[5] = {};
        return send(m_aIn[0].Get(), a, sizeof a, MSG_NOSIGNAL) == sizeof a && Receive(m_aOut[kTurns].Get(), a);
    }

private:
    static bool Receive(int nSocket, uint8_t (&a)[5]) {
        pollfd t{nSocket, POLLIN, 0};
        while (poll(&t, 1, -1) < 0) {}
        return recv(nSocket, a, sizeof a, 0) == sizeof a;
    }
    static constexpr int kTurns = 4;  // the guest's loop, its worker, its loop again, the host's loop
    Socket m_aIn[kTurns + 1], m_aOut[kTurns + 1];
    std::thread m_aThreads[kTurns];
};

// What the gate adds to a message's way, by turns with the bare way, so that a busy machine slows both.
// How long this program's threads were ready to run and had no processor: other programs' doing, not the gate's. In us.
int64_t KeptWaiting() {
    int64_t nAll = 0;
    int nThreads = 0;
    DIR* const p = opendir("/proc/self/task");
    CHECK(p != nullptr);
    while (const dirent* const pEntry = p ? readdir(p) : nullptr) {
        char sz[300];
        snprintf(sz, sizeof sz, "/proc/self/task/%s/schedstat", pEntry->d_name);
        unsigned long long nRan = 0, nWaited = 0;
        if (FILE* const pFile = pEntry->d_name[0] == '.' ? nullptr : fopen(sz, "r")) {
            nThreads += fscanf(pFile, "%llu %llu", &nRan, &nWaited) == 2;
            fclose(pFile);
        }
        nAll += int64_t(nWaited / 1000);
    }
    if (p)
        closedir(p);
    CHECK(nThreads > 0);
    return nAll;
}

void TestDelay() {
    Hosting tHost;
    tHost.Start();
    Phone tMaira("Maira");
    CHECK(tMaira.Try(tHost.Show().nPort, Entry::Pin, tHost.Show().sPin) == Verdict::Welcome);
    // Without the made-up server, whose turn takes two milliseconds.
    tMaira.tClient.Open(tMaira.p->TakeClientSocket());
    CHECK(Soon([&] { return tHost.pServer->m_nPlayers == 2; }));
    tHost.pServer->m_bQuit = true;
    CHECK(Soon([&] { return tHost.pServer->m_bOver.load(); }) && tMaira.tClient.Logon("Maira", false));
    std::vector<int> a, aBare, aKept;
    BareWay tBare;
    const auto fnSince = [](Time t) { return int(std::chrono::duration_cast<std::chrono::microseconds>(BootNow() - t).count()); };
    CHECK(tMaira.tClient.Enter());
    const int nServer = tHost.pServer->SocketOf("Maira");
    uint8_t aBuffer[4096];
    CHECK(Soon([&] {
        const ssize_t n = recv(nServer, aBuffer, sizeof aBuffer, MSG_DONTWAIT);
        return n > 0 && aBuffer[n - 1] == 0x6B;
    }));
    for (int i = 0; i < 300; i++) {
        const int64_t nKept = KeptWaiting();
        const Time tStart = BootNow();
        CHECK(tMaira.tClient.Walk(uint32_t(i)));
        pollfd t{nServer, POLLIN, 0};
        CHECK(poll(&t, 1, 5000) == 1 && recv(nServer, aBuffer, sizeof aBuffer, 0) == 5);
        const int nWay = fnSince(tStart);
        aKept.push_back(int(KeptWaiting() - nKept));
        a.push_back(nWay - aKept.back());
        usleep(3000);
        const int64_t nBareKept = KeptWaiting();
        const Time tBareStart = BootNow();
        CHECK(tBare.Pass());
        const int nBareWay = fnSince(tBareStart);
        aBare.push_back(nBareWay - int(KeptWaiting() - nBareKept));
        usleep(1000);
    }
    std::sort(a.begin(), a.end());
    std::sort(aBare.begin(), aBare.end());
    std::sort(aKept.begin(), aKept.end());
    printf("  without the waits for a processor, half of them over %d us, the longest %d us:\n", aKept[aKept.size() / 2], aKept.back());
    printf("  the bare way: half of them under %d us\n", aBare[aBare.size() / 2]);
    printf("  one way: half of them under %d us, 95 of 100 under %d us, the slowest %d us\n", a[a.size() / 2], a[a.size() * 95 / 100], a.back());
    CHECK(a[a.size() / 2] - aBare[aBare.size() / 2] < (kChecked ? 10000 : 1000));
}

#if D2_WIFI_GATE_FINDS
// With the real search: another app has its port, and the game is found by the address and port that are shown.
void TestFound() {
    // The addresses are made up, and must be private because the search asks only private ones.
    constexpr uint32_t kHost = 0x0A2A0001;
    CHECK(AddAddress(1, kHost) && AddAddress(2, kHost + 1));
    With([] { g.aInterfaces = {{"lo", kHost, 0xFFFFFF00, false, 0}}; });
    g.nFixedAddress = kHost + 1;
    for (const bool bTaken : {false, true}) {
        const Socket tOther(socket(AF_INET, SOCK_DGRAM | SOCK_CLOEXEC, 0));
        sockaddr_in t{};
        t.sin_family = AF_INET;
        t.sin_addr.s_addr = htonl(INADDR_ANY);
        t.sin_port = htons(kPort);
        CHECK(!bTaken || bind(tOther.Get(), reinterpret_cast<const sockaddr*>(&t), sizeof t) == 0);
        Hosting tHost;
        tHost.Start();
        const Shown tShown = tHost.Show();
        CHECK(tShown.nPort == (bTaken ? kPort + 1 : kPort) && tShown.bAddressOnly == bTaken);
        Finder tFinder;
        tFinder.Start();
        tFinder.Ask(tShown.sAddress + ":" + std::to_string(tShown.nPort));
        Verdict eVerdict = Verdict::Failed;
        Game tGame;
        CHECK(Soon([&] { return tFinder.Asked(&eVerdict, &tGame); }) && eVerdict == Verdict::Welcome && tGame.nPort == tShown.nPort && tGame.nAddress == kHost);
        CHECK(tGame.sHost == "Bram" && tGame.nPinDigits == 4);
        tFinder.Stop();
        Phone tMaira("Maira");
        GuestHalf::Wish tWish = tMaira.Wish(tGame.nPort);
        tWish.tGame = tGame;
        tWish.sPin = tShown.sPin;
        tWish.sCharacter = "Maira";
        tMaira.p = std::make_shared<GuestHalf>(std::move(tWish), TestNow);
        CHECK(tMaira.Result() == Verdict::Welcome);
    }
}

// What of this network the phone would take a connection or a packet on, as the kernel says it: "tcp 41140".
std::vector<std::string> OpenPorts() {
    std::vector<std::string> a;
    for (const char* szKind : {"tcp", "tcp6", "udp", "udp6"}) {
        FILE* const p = fopen((std::string("/proc/net/") + szKind).c_str(), "r");
        CHECK(p != nullptr);
        char aLine[512];
        unsigned nPort, nState;
        while (p && fgets(aLine, sizeof aLine, p))
            if (sscanf(aLine, " %*d: %*[0-9A-Fa-f]:%x %*[0-9A-Fa-f]:%*x %x", &nPort, &nState) == 2 && (szKind[0] == 'u' || nState == 0x0A))
                a.push_back(szKind + (" " + std::to_string(nPort)));
        if (p)
            fclose(p);
    }
    std::sort(a.begin(), a.end());
    return a;
}
bool AreOpen(const std::vector<std::string>& aWanted) {
    const bool bRight = Soon([&] { return OpenPorts() == aWanted; }, 3000);
    if (!bRight)
        for (const std::string& s : OpenPorts())
            printf("  open: %s\n", s.c_str());
    return bRight;
}

// The phone listens while it hosts, only on the game's port and the search's, and never else.
void TestNothingOpen() {
    constexpr uint32_t kHost = 0x0A2A0001;
    CHECK(AddAddress(1, kHost) && AddAddress(2, kHost + 1));
    With([] { g.aInterfaces = {{"lo", kHost, 0xFFFFFF00, false, 0}}; });
    g.nFixedAddress = kHost + 1;
    const std::string sPort = std::to_string(kPort);
    const std::vector<std::string> aGame = {"tcp " + sPort, "udp " + sPort};
    CHECK(AreOpen({}));
    const auto fnFails = [&](const char* szCharacter, Verdict eWanted, const std::vector<std::string>& aOthers) {
        HostHalf t(OurGame(), true, szCharacter, false, TestNow);
        Verdict e{};
        std::string sWhy;
        CHECK(Soon([&] { return t.Opened(&e, &sWhy); }) && e == eWanted && AreOpen(aOthers));
    };
    fnFails("Nobody", Verdict::BadSave, {});
    With([] { g.aFiles["Bram"] = Character("Bram", 1); });
    {
        std::vector<Socket> aTaken;
        std::vector<std::string> aOthers;
        for (int i = 0; i < 20; i++) {
            aTaken.emplace_back(socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, 0));
            sockaddr_in t{};
            t.sin_family = AF_INET;
            t.sin_addr.s_addr = htonl(INADDR_ANY);
            t.sin_port = htons(uint16_t(kPort + i));
            CHECK(bind(aTaken.back().Get(), reinterpret_cast<const sockaddr*>(&t), sizeof t) == 0 && listen(aTaken.back().Get(), 1) == 0);
            aOthers.push_back("tcp " + std::to_string(kPort + i));
        }
        fnFails("Bram", Verdict::Failed, aOthers);
    }
    CHECK(AreOpen({}));
    for (int nRound = 0; nRound < 2; nRound++) {
        Phone tMaira("Maira");
        {
            Hosting tHost;
            CHECK(AreOpen(aGame));
            tHost.Start();
            {
                Finder tFinder;
                tFinder.Start();
                CHECK(Soon([&] { return tFinder.List().size() == 1; }));
                const std::vector<std::string> aBoth = OpenPorts();  // the search has a port of its own for the answers
                CHECK(aBoth.size() == 3 && aBoth[0] == aGame[0] && aBoth[1].compare(0, 4, "udp ") == 0 && aBoth[2].compare(0, 4, "udp ") == 0);
                tFinder.Stop();
                CHECK(AreOpen(aGame));
            }
            GuestHalf::Wish tWish = tMaira.Wish(kPort);
            tWish.tGame.nAddress = kHost;
            tWish.sPin = tHost.Show().sPin;
            tWish.sCharacter = "Maira";
            tMaira.p = std::make_shared<GuestHalf>(std::move(tWish), TestNow);
            CHECK(tMaira.Result() == Verdict::Welcome && tMaira.Enter() && AreOpen(aGame));
            With([] { g.nWriteMs = 500; });
            tHost.p->Close(Event::Ended);
            CHECK(AreOpen({}) && !tHost.p->IsOver());  // the last saves are still on their way
            With([] { g.nWriteMs = 0; });
            CHECK(Soon([&] { return tHost.p->IsOver(); }) && AreOpen({}));
        }
        tMaira.p->Leave();
        CHECK(Soon([&] { return tMaira.p->IsOver(); }) && AreOpen({}));
    }
    // A guest's search with nobody there.
    Finder tFinder;
    tFinder.Start();
    CHECK(Soon([&] { return OpenPorts().size() == 1; }) && OpenPorts()[0].compare(0, 4, "udp ") == 0 && OpenPorts()[0] != aGame[1]);
    tFinder.Stop();
    CHECK(AreOpen({}));
}
#endif

#if D2_WIFI_KILL_POINTS
// Every message that saving depends on is a kill point of its own, in the order in which they go out. Needs D2_WIFI_KILL=count:<folder>.
void TestPoints() {
    const char* const sz = getenv("D2_WIFI_KILL");
    CHECK(sz && strncmp(sz, "count:", 6) == 0);
    const std::string sLog = std::string(sz ? sz + 6 : ".") + "/kill-" + std::to_string(getpid()) + ".log";
    {
        Hosting tHost;
        tHost.Start();
        Phone tMaira("Maira");
        CHECK(tMaira.Join(tHost));
        tHost.Jump(seconds(3));
        CHECK(tMaira.p->WaitSave(tMaira.p->AskSave(), 8000) == SaveState::Written);
        With([] { g.eArrives = SaveState::NoSpace; });
        tHost.Jump(seconds(3));
        CHECK(tMaira.p->WaitSave(tMaira.p->AskSave(), 8000) == SaveState::NoSpace);
        With([] { g.eArrives = SaveState::Written; });
        usleep(100000);
        tHost.Jump(seconds(10));
        CHECK(Soon([&] { return tMaira.p->LastSave().eState == SaveState::Written; }) && tMaira.Leave() == SaveState::Written);
        const uint64_t nNote = LeaveSaveBehind(tHost, &tMaira, 640);
        CHECK(tMaira.Collect(tHost.Show().nPort, nNote).eWhat == Collected::Delivered);
    }
    std::vector<std::string> a;
    std::map<std::string, int> tCount;
    FILE* const p = fopen(sLog.c_str(), "r");
    CHECK(p);
    long nBefore = 0, n = 0;
    for (char szName[100]; p && fscanf(p, "message %ld %99s\n", &n, szName) == 2; nBefore = n) {
        CHECK(n == nBefore + 1);
        a.push_back(szName);
        tCount[szName]++;
    }
    if (p)
        fclose(p);
    unlink(sLog.c_str());
    for (const char* szName : {"SeatGiven", "Bundle", "Piece", "Saved", "AllConfirmed", "CollectAnswer", "Ready", "Written", "Failed", "CollectDone"})
        CHECK(tCount[szName] > 0);
    CHECK(tCount.size() == 10 && a.size() > 12);
    const std::vector<std::string> aBegin(a.begin(), a.begin() + std::min<ptrdiff_t>(6, ptrdiff_t(a.size())));
    CHECK((aBegin == std::vector<std::string>{"Bundle", "Piece", "SeatGiven", "Ready", "Bundle", "Piece"}));
    // One answer for each save that has come, one word for each ask and each fetch.
    CHECK(tCount["SeatGiven"] == 2 && tCount["Ready"] == 2 && tCount["Failed"] == 1 && tCount["CollectAnswer"] == 2 && tCount["CollectDone"] == 1);
    CHECK(tCount["Bundle"] - 2 >= tCount["Written"] + tCount["Failed"] && tCount["Written"] > 2);
}
#endif

}  // namespace

int main(int nArgs, char** aszArgs) {
    constexpr struct {
        const char* szName;
        void (*fnTest)();
    } kAll[] = {{"ready", TestReady}, {"play", TestPlay}, {"one", TestOne}, {"asks", TestAsks}, {"verdicts", TestVerdicts}, {"pin", TestPin}, {"rules", TestRules}, {"joins", TestPauseJoin}, {"other", TestOtherHost}, {"once", TestOnce}, {"network", TestNetwork}, {"ports", TestPorts}, {"there", TestAgainThere},
#if D2_WIFI_GATE_FINDS
                {"found", TestFound}, {"nothingopen", TestNothingOpen},
#endif
#if D2_WIFI_KILL_POINTS
                {"points", TestPoints},
#endif
                 {"many", TestTooManySaves}, {"between", TestBetween}, {"newpin", TestNewPinMeanwhile}, {"endmeanwhile", TestEndMeanwhile},
                {"eight", TestEight}, {"back", TestBack}, {"collect", TestCollect}, {"unconfirmed", TestUnconfirmed}, {"waits", TestWaits}, {"checks", TestChecks}, {"brokenstep", TestBrokenStep}, {"brokenmemory", TestBrokenMemory}, {"oneask", TestOneAsk}, {"lasttry", TestLastTry}, {"lasttries", TestLastTries}, {"empty", TestEmpty}, {"endless", TestEndless}, {"late", TestLateListener}, {"oneno", TestOneNo}, {"meanwhile", TestSeatMeanwhile}, {"othergame", TestOtherGame}, {"listens", TestListens}, {"nottaken", TestNotTaken}, {"nomemory", TestNoMemory}, {"commit", TestNoMemoryAtCommit}, {"later", TestTakenLater}, {"refused", TestRefusedWhileSending}, {"again", TestSentAgain}, {"repeats", TestRepeats}, {"report", TestReport},
                 {"forged", TestForged}, {"players", TestManyPlayers}, {"doors", TestManyDoors}, {"pause", TestPause}, {"edges", TestPauseEdges}, {"end", TestEnd}, {"after", TestAfter}, {"order", TestOrder},
                {"silence", TestSilence}, {"seatstates", TestSeatStates}, {"guestaway", TestGuestAway}, {"askflood", TestAskFlood}, {"freemoves", TestFreeMoves}, {"saving", TestSaving}, {"largeafter", TestLargeAfter}, {"dies", TestClientDies}, {"faults", TestFaults}, {"slow", TestSlow}, {"cantload", TestCantLoad}, {"strangeends", TestStrangeEnds}, {"floodend", TestFloodEnd}, {"floodgone", TestFloodGone}, {"cut", TestCut},
                {"flood", TestFlood}, {"delay", TestDelay}};
    setvbuf(stdout, nullptr, _IOLBF, 0);
    Fog::Src::D2Net::SentPacketLogClear();  // builds the game's tables
    if (!RaiseLoopback() || !Win32Posix::Wifi::Tls::StartCrypto()) {
        printf("FAIL: needs unshare -rn\n");
        return 2;
    }
    if (nArgs > 2 && (sscanf(aszArgs[2], "%zu/%zu", &g_nPart, &g_nParts) != 2 || g_nPart >= g_nParts))
        return 2;
    int nRun = 0;
    for (const auto& t : kAll)
        if (nArgs > 1 && strcmp(aszArgs[1], t.szName) == 0) {
            t.fnTest();
            nRun++;
        }
    CHECK(nRun == 1);
    return Result();
}
