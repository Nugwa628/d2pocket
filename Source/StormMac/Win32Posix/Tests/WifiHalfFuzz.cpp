// Wi-Fi play: bytes that make no sense, from the other phone, at every point of a connection: to a host that goes on hosting, and to a guest.
#if D2_WIFI_PLAY

#include "Source/StormMac/Win32Posix/Tests/WifiGateBed.h"

using namespace Win32Posix::Wifi;
using namespace Win32Posix::Wifi::Half;
using Way = Tls::Entry;
using Wire::Kind;

namespace {

constexpr int kPlaces = 16;
int64_t g_nRuns, g_aReached[kPlaces];

Secret Known() {
    Secret t;
    t.aId.fill(0x5A);
    t.aKey.fill(0xA5);
    return t;
}

class Input {
public:
    Input(const uint8_t* p, size_t n) : m_p(p), m_n(n) {}
    bool IsEmpty() const { return m_n == 0; }
    uint8_t One() { return m_n ? (m_n--, *m_p++) : uint8_t(0); }
    Bytes Some(size_t n) {
        n = std::min(n, m_n);
        Bytes a(m_p, m_p + n);
        m_p += n;
        m_n -= n;
        return a;
    }

private:
    const uint8_t* m_p;
    size_t m_n;
};

Bytes FrameOf(uint8_t nKind, const Bytes& aContent) {
    Bytes a{nKind, 0, 0, 0, 0};
    SetNumber(&a, 1, uint32_t(aContent.size()));
    a.insert(a.end(), aContent.begin(), aContent.end());
    return a;
}

// Through the encryption, whatever it is; false: the other side is gone.
bool Pour(Stranger* pt, const Bytes& a) {
    for (size_t nAt = 0; nAt < a.size();) {
        const int n = pt->p->Channel().Write(a.data() + nAt, std::min<size_t>(1000, a.size() - nAt));
        if (n < 0)
            return false;
        if (n == 0) {
            pollfd t{pt->p->Get(), POLLOUT, 0};
            if (poll(&t, 1, 5000) != 1)
                return false;
        }
        nAt += size_t(n);
    }
    return true;
}

Bytes Logon(const std::string& sName) {
    Bytes a(37);
    a[0] = 0x68;
    a[5] = 1;
    a[7] = 3;
    a[8] = 14;
    memcpy(&a[0x15], sName.data(), sName.size());
    return a;
}

void Speak(Stranger* pt, Input* ptIn, bool bAsHost) {
    while (!ptIn->IsEmpty()) {
        const uint8_t nOp = ptIn->One() % 32, nMore = ptIn->One();
        Bytes a;
        if (nOp == 0 || nOp > 28) {
            a = ptIn->Some(nMore);
        } else if (nOp <= 20) {
            a = FrameOf(uint8_t(nOp <= 4 ? nOp : nOp + 11), ptIn->Some(nMore));
        } else if (nOp == 21) {
            pt->SayBundle(Character(nMore & 1 ? "Zoe" : "Yara", nMore), nMore >> 2);
        } else if (nOp == 22) {
            const std::vector<Bytes> aAll = bAsHost ? std::vector<Bytes>{{0xAF, 1}, Frame(Said("hello")), Frame({0x8F}), {0xB0}, Frame({0x01, 0, 4, 0, 0, 0, 0, 0})}
                                                    : std::vector<Bytes>{Logon("Zoe"), {0x6B}, {1, 1, 0, 1, 0}, {0x69}, {0x6D, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0}};
            a = FrameOf(uint8_t(Kind::Engine), aAll[nMore % aAll.size()]);
        } else if (nOp == 23) {
            usleep(nMore * 8);
        } else {
            const uint32_t n = nMore;
            nOp == 24 ? Wire::Write(Wire::AskSave{n}, &a) : nOp == 25 ? Wire::Write(Wire::Written{n}, &a) : nOp == 26 ? Wire::Write(Wire::Saved{n, n}, &a)
            : nOp == 27 ? Wire::Write(Wire::AllConfirmed{n}, &a) : Wire::Write(Wire::CollectDone{Wire::CollectDone::What(n % 3), n}, &a);
        }
        if (!Pour(pt, a))
            return;
    }
}

// The other side has to close its end by itself, soon.
void EndOf(Stranger* pt, const std::function<void()>& fnLater = {}) {
    if (pt->p->HasChannel() && pt->p->Channel().Done())
        pt->p->EndSending();
    else
        shutdown(pt->p->Get(), SHUT_WR);
    uint8_t a[4096];
    int nWaits = 0;
    CHECK(Soon([&] {
        pt->Wait();
        if (++nWaits == 5 && fnLater)
            fnLater();
        ssize_t n;
        while ((n = recv(pt->p->Get(), a, sizeof a, MSG_DONTWAIT)) > 0) {}
        return n == 0 || (errno != EAGAIN && errno != EINTR);
    }));
}

struct Table {
    Hosting tHost{false};
    Phone tMaira{"Maira"};
    uint32_t nSteps = 0;
    Table() {
        tHost.Start();
        tHost.pServer->m_bEcho = true;
        tMaira.Begin(tHost.Show().nPort, Win32Posix::Wifi::Entry::HostAsks);
        Admit();
        CHECK(tMaira.Result() == Verdict::Welcome && tMaira.Enter());
        CHECK(Soon([&] { return tHost.StateOf("Maira") == Seat::Playing; }));
    }
    void Admit() {
        int nSeat = 0;
        CHECK(Soon([&] {
            for (const Seat& t : tHost.p->Seats())
                if (t.eState == Seat::Asks)
                    nSeat = t.nSeat;
            return nSeat != 0;
        }));
        tHost.p->Admit(nSeat, true);
    }
    // An honest guest goes on playing beside it all.
    void Works() {
        CHECK(tMaira.tClient.Walk(++nSteps));
        CHECK(Soon([&] { return tMaira.tClient.Heard(std::to_string(nSteps)); }));
        tMaira.tClient.m_aSaid.clear();
        Event e;
        int nSeat;
        while (tHost.p->Next(&e, &nSeat)) {}
        std::string s;
        while (tMaira.p->Next(&e, &s)) {}
    }
};

void ToHost(Table* pw, int nPlace, Input* ptIn) {
    Stranger t(pw->tHost.Show().nPort);
    if (nPlace == 0) {
        t.Send(ptIn->Some(64));
        return EndOf(&t);
    }
    Wire::Plain tPlain;
    if (nPlace >= 8) {
        const auto pa = std::make_shared<Bytes>();
        Bundle b;
        b.nHosting = b.nSeat = b.nNumber = b.nFrame = 1;
        b.aCharacter = Character("Zoe", 6);
        CHECK(Pack(&b, pa.get()));
        const Guard tLock(g.t);
        g.aKept[Known().aId] = {Known(), OwnerOf(b.aCharacter), {1, pa}};
        tPlain.eCase = Wire::Case::Collect;
    } else {
        tPlain.eCase = Wire::Case::HostAsks;
    }
    if (nPlace == 1) {
        CHECK(t.Door(tPlain) && t.tAnswer.eAnswer == Wire::Door::GoOn);
        t.Send(ptIn->Some(4000));
        return EndOf(&t);
    }
    CHECK(t.In(tPlain.eCase, {nPlace >= 8 ? Way::Collect : Way::HostAsks, "", Known()}));
    Wire::SeatGiven tSeat;
    Kind e;
    if (nPlace == 9) {
        t.p->SetStage(Wire::Stage::Collect);
        t.Say(Wire::CollectAsk{});
        CHECK(t.Next(&e) && e == Kind::CollectAnswer);
    } else if (nPlace > 2 && nPlace < 8) {
        t.Say(Stranger::Hello("Zoe"));
        if (nPlace > 3) {
            pw->Admit();
            CHECK(t.Answer() == Verdict::Welcome);
        }
        if (nPlace > 4)
            CHECK(t.Upload(Character("Zoe", 5), &tSeat));
        if (nPlace > 5) {
            t.Say(Wire::Ready{});
            t.p->SetStage(Wire::Stage::Play);
        }
        if (nPlace > 6)
            for (const Bytes& a : {Logon("Zoe"), Bytes{0x6B}})
                CHECK(Pour(&t, FrameOf(uint8_t(Kind::Engine), a)));
    }
    g_aReached[nPlace]++;
    Speak(&t, ptIn, false);
    // One that has talked too fast is read slowly, for up to ten seconds; its end is seen after that.
    EndOf(&t, nPlace == 6 || nPlace == 7 ? [pw] { pw->tHost.Jump(seconds(10)); } : std::function<void()>());
}

void ToGuest(int nPlace, Input* ptIn) {
    static uint16_t s_nPort;
    static const Socket s_tListen = ListenHere(&s_nPort);
    const uint8_t nHow = ptIn->One();
    {
        const Guard tLock(g.t);
        g.aFiles["Zoe"] = Character("Zoe", 5);
        g.aNotes[77] = {Known(), 0, "Zoe"};
        g.eWeighs = nHow & 1 ? Collected::AskCharacter : Collected::Delivered;
        g.eArrives = nHow & 2 ? SaveState::NoSpace : SaveState::Written;
    }
    GuestHalf::Wish tWish;
    tWish.tGame = tWish.tOwn = OurGame();
    tWish.tGame.nAddress = kHere;
    tWish.tGame.nPort = s_nPort;
    tWish.sCharacter = "Zoe";
    tWish.eEntry = Win32Posix::Wifi::Entry::HostAsks;
    tWish.bCollect = nPlace >= 14;
    tWish.nNote = 77;
    GuestHalf tGuest(std::move(tWish), TestNow);
    Client tClient;
    {
        Stranger t(s_tListen);
        if (nPlace == 10) {
            t.Send(ptIn->Some(64));
        } else {
            CHECK(t.LetIn(Known()));
            Wire::Hello tHello;
            Kind e;
            if (nPlace >= 14)
                t.p->SetStage(Wire::Stage::Collect);
            CHECK(nPlace >= 14 ? t.Next(&e) : t.Get(Kind::Hello, &tHello));
            if (nPlace == 12 || nPlace == 13) {
                t.Say(Wire::Answer{Verdict::Welcome, OurGame()});
                t.p->SetStage(Wire::Stage::Upload);
            }
            if (nPlace == 13) {
                t.Say(Wire::SeatGiven{1, 1, {}, {}});
                Verdict eVerdict;
                std::string sWhy;
                CHECK(Soon([&] { return tGuest.Result(&eVerdict, &sWhy); }) && eVerdict == Verdict::Welcome);
                tClient.Open(tGuest.TakeClientSocket());
                CHECK(tClient.Logon("Zoe", false));
                if (nHow & 4)
                    tGuest.AskSave(), tGuest.SetAway(true);
            }
            if (nPlace == 15) {
                Bundle b;
                b.nHosting = b.nSeat = b.nNumber = b.nFrame = 1;
                b.aCharacter = Character("Zoe", 6);
                const auto pa = std::make_shared<Bytes>();
                CHECK(Pack(&b, pa.get()));
                Wire::CollectAnswer tAnswer;
                tAnswer.eHas = Wire::CollectAnswer::Bundle;
                tAnswer.nPacked = uint32_t(pa->size());
                t.p->Send(tAnswer);
                t.p->SendPieces(pa);
                CHECK(Soon([&] { return !t.p->Flush() || t.p->IsIdle(); }));
            }
            g_aReached[nPlace]++;
            Speak(&t, ptIn, true);
        }
        Collected tCollected;
        if (nPlace == 15 && Soon([&] { return tGuest.CollectResult(&tCollected); }, 20) && tCollected.eWhat == Collected::AskCharacter)
            tGuest.Choose(nHow & 8 ? Choice::Take : Choice::Drop);
        if (nPlace == 13)
            tClient.Pump();  // what the gate lets through has to be right
        if (nHow & 16)
            tGuest.Leave();
        EndOf(&t);
    }
    Verdict eVerdict;
    std::string sWhy;
    Collected tCollected;
    if (!(nHow & 16))  // who left before the answer gets none
        CHECK(Soon([&] { return nPlace >= 14 ? tGuest.CollectResult(&tCollected) : tGuest.Result(&eVerdict, &sWhy); }));
    if (nPlace == 13)
        CHECK(Soon([&] { return tClient.HasEnded(); }));
    if (nPlace >= 14 && tCollected.eWhat == Collected::AskCharacter)
        tGuest.Choose(Choice::NotNow);
    tGuest.Leave();
    CHECK(Soon([&] { return tGuest.IsOver(); }));
}

}  // namespace

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* p, size_t n) {
    if (n < 2)
        return -1;
    static Table* const s_pWorld = [] {
        Fog::Src::D2Net::SentPacketLogClear();
        if (!RaiseLoopback() || !Tls::StartCrypto()) {
            printf("needs unshare -rn\n");
            abort();
        }
        atexit([] {
            for (int i = 0; i < kPlaces; i++)
                printf("place %d reached %lld times\n", i, (long long)g_aReached[i]);
        });
        return new Table;
    }();
    Input tIn(p, n);
    const int nPlace = tIn.One() % kPlaces;
    s_pWorld->tHost.Jump(milliseconds(200));  // new connections are counted
    if (nPlace < 10)
        ToHost(s_pWorld, nPlace, &tIn);
    else
        ToGuest(nPlace, &tIn);
    CHECK(Soon([&] { return s_pWorld->tHost.Seated() == 2; }));
    if (g_nRuns++ % 16 == 0)
        s_pWorld->Works();
    {
        const Guard tLock(g.t);
        CHECK(!g.aLocked.count("Zoe"));
        for (auto it = g.aNotes.begin(); it != g.aNotes.end();)
            it = it->second.sCharacter == "Maira" ? std::next(it) : g.aNotes.erase(it);
        g.eArrives = SaveState::Written;
        g.aKept.clear();
        g.aFrames.clear();
        g.aHolds.clear();
    }
    if (g_nFailures) {
        printf("place %d\n", nPlace);
        fflush(stdout);
        abort();
    }
    return 0;
}

#endif
