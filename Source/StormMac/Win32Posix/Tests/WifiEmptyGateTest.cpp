// Wi-Fi play: the gate (P5) refuses until it is built. Whoever builds it removes this test.
#include "Source/StormMac/Win32Posix/Tests/WifiEmpty.h"
#include "Source/StormMac/Win32Posix/WifiPin.h"
#include "Source/StormMac/Win32Posix/WifiPlay.h"
#include "Source/StormMac/Win32Posix/WifiTls.h"

using namespace Win32Posix::Wifi;

namespace {

void TestGate() {
    CHECK(Now() == Role::None);
    std::string sWhy;
    CHECK(!IsReady(&sWhy) && !sWhy.empty());
    CHECK(TakeClientSocket() == -1);
    const Facts tFacts = Report();
    CHECK(tFacts.nPlayers == 0 && tFacts.nSaved == 0 && tFacts.nFailed == 0 && tFacts.aAppVersions.empty());
}

void TestHost() {
    Host& tHost = TheHost();
    Verdict eVerdict = Verdict::Welcome;
    std::string sWhy;
    tHost.Open(Game{}, true, "Bram", true);
    CHECK(tHost.Opened(&eVerdict, &sWhy) && eVerdict == Verdict::Failed && !sWhy.empty());
    const Shown tShown = tHost.Show();
    CHECK(tShown.sPin.empty() && tShown.sAddress.empty() && tShown.nPort == 0);
    CHECK(tHost.Seats().empty());
    Event eEvent{};
    int nSeat = 0, nSaved = 7, nAll = 7;
    CHECK(!tHost.Next(&eEvent, &nSeat));
    CHECK(tHost.AskSave() == 0);
    CHECK(tHost.WaitSave(1, 0) == SaveState::None);
    CHECK(!tHost.IsClosing(&nSaved, &nAll) && nSaved == 0 && nAll == 0);
    CHECK(tHost.TakeArrival().nSocket == -1);
    CHECK(!tHost.SaveWanted());
    CHECK(tHost.Commit({}) == 0);
    CHECK(tHost.Wanted() == World::Runs);
}

void TestGuest() {
    Guest& tGuest = TheGuest();
    Collected tCollected;
    tCollected.eWhat = Collected::Delivered;
    tGuest.Collect(Game{}, 1);
    CHECK(tGuest.CollectResult(&tCollected) && tCollected.eWhat == Collected::Failed && !tCollected.sWhy.empty());
    Verdict eVerdict = Verdict::Welcome;
    std::string sWhy;
    tGuest.Join(Game{}, Entry::Pin, "1234", "Bram", true);
    CHECK(tGuest.Result(&eVerdict, &sWhy) && eVerdict == Verdict::Failed && !sWhy.empty());
    CHECK(tGuest.AskSave() == 0);
    CHECK(tGuest.WaitSave(1, 0) == SaveState::None);
    CHECK(tGuest.LastSave().eState == SaveState::None);
    Game tGame;
    CHECK(!tGuest.Joined(&tGame));
    CHECK(tGuest.HostAwayLeft() == 0);
    CHECK(!tGuest.EverybodySaved());
    Event eEvent{};
    CHECK(!tGuest.Next(&eEvent, &sWhy));
}

struct NoIo : Tls::Io {
    int Recv(uint8_t*, size_t) override { return -1; }
    int Send(const uint8_t*, size_t) override { return -1; }
};

void TestTls() {
    uint8_t aRandom[4] = {};
    NoIo tIo;
    CHECK(!Tls::StartCrypto());
    CHECK(!Tls::Random(aRandom, sizeof aRandom));
    CHECK(!Tls::NewSecret());
    CHECK(Tls::Channel::ForHost({}, tIo) == nullptr);
    CHECK(Tls::Channel::ForGuest({}, tIo) == nullptr);
}

void TestPin() {
    Tls::PinBook tBook;
    Tls::PinBook::Ticket tTicket;
    CHECK(tBook.Ask(1, {}, &tTicket) == Tls::PinBook::Answer::TooMany);
    CHECK(!tBook.Count(1, {}, tTicket));
    CHECK(!tBook.Right(1, tTicket));
    CHECK(tBook.NewPin().empty() && tBook.Pin().empty());
    CHECK(tBook.Tries() == 0 && tBook.Locked());
}

}  // namespace

int main() {
    TestGate();
    TestHost();
    TestGuest();
    TestTls();
    TestPin();
    return Result();
}
