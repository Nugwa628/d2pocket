// Wi-Fi play: the host's half of the gate (WifiHost.h).
#if 0  // the build looks for this include and then leaves d2_platform.h out (_reads_host in cmake/linux-modern.cmake)
#include "Source/StormMac/Win32Posix/Win32PosixHost.h"
#endif
#if D2_WIFI_PLAY

#include "Source/StormMac/Win32Posix/WifiHost.h"

#include <arpa/inet.h>
#include <errno.h>
#include <netinet/in.h>
#include <poll.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>
#include <sys/socket.h>

#include <algorithm>
#include <utility>

namespace Win32Posix::Wifi::Half {

namespace {

constexpr size_t kReadAtOnce = 0x4000;  // of one connection, then it is the next one's turn
static_assert(kReadAtOnce <= 0x4000);  // one TLS record: the most that the streams' Take may be given
constexpr int kMostPorts = 20;
constexpr size_t kMostOpenAsks = 16;
constexpr seconds kUploadTime{60};
constexpr seconds kReadyTime{15};  // the guest's phone writes its note
constexpr seconds kCloseTime{2};
constexpr seconds kServerStops{10};
constexpr size_t kMostThrownAway = 16 * kMostQueued;  // far more than can be on its way when the server lets a guest go
constexpr minutes kCollectTime{2};  // the player reads a question
constexpr milliseconds kLookForSaves{20}, kLookForKept{100};
constexpr seconds kLookForKeptFor{3};
constexpr seconds kLookSeldom{1};

using Tls::Channel;
using Wire::Door;
using Wire::Kind;

uint32_t Ms(Time t) { return (uint32_t)std::chrono::duration_cast<milliseconds>(t.time_since_epoch()).count(); }

int SecondsUntil(Time tEnd, Time tNow) { return tEnd <= tNow ? 0 : (int)std::chrono::ceil<seconds>(tEnd - tNow).count(); }

bool IsSame(const Owner& a, const Owner& b) { return a.sName == b.sName && a.nClass == b.nClass && a.nMade == b.nMade; }

uint32_t U32(const Bytes& a, size_t n) { return (uint32_t)a[n] | (uint32_t)a[n + 1] << 8 | (uint32_t)a[n + 2] << 16 | (uint32_t)a[n + 3] << 24; }

Worth StillAway(Time tUntil, Time tNow) { return tNow < tUntil ? Worth::Everything : Worth::Nothing; }

int TakeOut(std::deque<std::string>* pa, const std::string& s) {
    const auto it = std::find(pa->begin(), pa->end(), s);
    return it != pa->end() && (pa->erase(it), true);
}
void Remember(std::deque<std::string>* pa, const std::string& s) {
    TakeOut(pa, s);
    pa->push_back(s);
    if (pa->size() > kMostReported) {
        pa->pop_front();
    }
}

constexpr uint32_t kHardcore = 4, kExpansion = 0x20;
constexpr size_t kHeadStatus = 0x24, kHeadLevel = 0x2B, kLeastSave = 0x14F;

const Interface& Best(const std::vector<Interface>& a) {
    const auto it = std::find_if(a.begin(), a.end(), [](const Interface& t) { return t.bHotspot; });
    return it != a.end() ? *it : a.front();
}

}  // namespace

// ---- opening ----

HostHalf::HostHalf(const Game& tGame, bool bPin, const std::string& sCharacter, bool bStash, std::function<Time()> fnNow)
    : Loop(std::move(fnNow)), m_tGame(tGame), m_bPin(bPin), m_sCharacter(sCharacter), m_bStash(bStash) {
    m_tGame.nPlayers = 1;
    Start();
    m_tWorker.Do([this] { OpenJob(); });
}

HostHalf::~HostHalf() { Stop(); }

void HostHalf::Answer(Verdict eVerdict, const std::string& sWhy) {
    Post([this, eVerdict, sWhy] {
        m_eOpened = eVerdict;
        m_sWhy = sWhy;
        m_bAnswered = true;
        m_bOpen = eVerdict == Verdict::Welcome;
        if (m_bOpen && m_bEnding) {
            m_bServerStopped = true;
        } else if (m_bOpen && m_bRestAtOpen) {
            BeginRest();
        } else if (!m_bOpen) {
            m_bEnding = true;
            Finish();
        }
    });
}

void HostHalf::OpenJob() {
    const std::vector<Interface> aInterfaces = Device::Interfaces();
    if (aInterfaces.empty()) {
        return Answer(Verdict::NoWifi, "");
    }
    uint64_t nHosting, nSession;
    if (!RandomNumber(&nHosting) || !RandomNumber(&nSession) || (m_bPin && m_tPins.NewPin().empty())) {
        return Answer(Verdict::Failed, "This phone gives no random numbers.");
    }
    Bundle tOwn;
    Verdict eVerdict = Verdict::Failed;
    std::string sWhy;
    if (!m_tSaves.Begin(nHosting, m_sCharacter, m_bStash, &tOwn, &eVerdict, &sWhy)) {
        return Answer(eVerdict, sWhy);
    }
    if (tOwn.aCharacter.size() < kLeastSave) {
        return Answer(Verdict::BadSave, "");
    }
    Socket tServersEnd, tServer, tClientsEnd, tClient;
    if (!MakePair(&tServersEnd, &tServer) || !MakePair(&tClientsEnd, &tClient)) {
        return Answer(Verdict::Failed, strerror(errno));
    }
    {
        const std::lock_guard<std::mutex> tLock(m_t);
        m_nHosting = nHosting;
        m_tGame.nSession = nSession;
        Slot& t = m_aSlots[0];
        t.eState = Slot::Plays;
        t.tOwner = {m_sCharacter, tOwn.aCharacter[0x28], U32(tOwn.aCharacter, 0x2C)};
        t.nLevel = tOwn.aCharacter[kHeadLevel];
        t.pFromClient = std::make_unique<ClientStream>(ClientStream::Who::Host, Logon{m_sCharacter, (uint8_t)t.tOwner.nClass});
        t.pFromServer = std::make_unique<ServerStream>();
        t.tServer.Open(std::move(tServer));
        t.tClient.Open(std::move(tClient));
        m_tOwnClient = std::move(tClientsEnd);
        Arrival tArrival;
        tArrival.nSocket = tServersEnd.Release();
        tArrival.tBundle = std::move(tOwn);
        m_aArrivals.push_back(std::move(tArrival));
        m_tOpened = m_tCommit = Now();
    }
    if (!Listen(Best(aInterfaces), &sWhy)) {
        return Answer(Verdict::Failed, sWhy);
    }
    Device::Hold(Device::Holder::Host, Device::Need::Hosting, 0);
    Answer(Verdict::Welcome, "");
}

// The port that is shown answers a search by address as well; if none does, the first that is free for the game.
bool HostHalf::Listen(const Interface& tInterface, std::string* psWhy) {
    m_tAnswerer.Stop();
    const auto fnBind = [&](uint16_t nPort) {
        Socket tListen(socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0));
        const int nOne = 1;
        setsockopt(tListen.Get(), SOL_SOCKET, SO_REUSEADDR, &nOne, sizeof nOne);
        sockaddr_in t{};
        t.sin_family = AF_INET;
        t.sin_addr.s_addr = htonl(tInterface.nAddress);
        t.sin_port = htons(nPort);
        if (!tListen.IsOpen() || bind(tListen.Get(), (const sockaddr*)&t, sizeof t) != 0 || listen(tListen.Get(), 16) != 0) {
            *psWhy = strerror(errno);
            tListen.Close();
        }
        return tListen;
    };
    const auto fnShow = [&](uint16_t nPort) {
        const std::lock_guard<std::mutex> tLock(m_t);
        m_tGame.nAddress = tInterface.nAddress;
        m_tGame.nPort = nPort;
    };
    Socket tFirst, tListen;
    uint16_t nFirst = 0, nAnswers = 0;
    for (int i = 0; i < kMostPorts && nAnswers == 0; i++) {
        const uint16_t nPort = (uint16_t)(kPort + i);
        tListen = fnBind(nPort);
        if (!tListen.IsOpen()) {
            continue;
        }
        fnShow(nPort);
        nAnswers = m_tAnswerer.Start(tInterface, [this] {
            const std::lock_guard<std::mutex> tLock(m_t);
            return GameNow();
        }, nPort);
        if (nAnswers == 0 && nFirst == 0) {
            tFirst = std::move(tListen);
            nFirst = nPort;
        }
    }
    if (nAnswers == 0) {
        if (nFirst == 0) {
            return false;
        }
        tListen = std::move(tFirst);
        fnShow(nFirst);
    }
    {
        const std::lock_guard<std::mutex> tLock(m_t);
        m_tInterface = tInterface;
        m_bHotspot |= tInterface.bHotspot;
        m_bAddressOnly = nAnswers != kPort;
        m_bListens = true;
        PostLocked([this, pt = std::make_shared<Socket>(std::move(tListen))] {
            if (!m_bEnding) {
                m_tListen = std::move(*pt);
            }
        });
    }
    Wake();
    return true;
}

void HostHalf::NoteNetwork() {
    m_tWorker.Do([this] { LookAtNetwork(); });
}

void HostHalf::LookAtNetwork() {
    const std::vector<Interface> aInterfaces = Device::Interfaces();
    {
        const std::lock_guard<std::mutex> tLock(m_t);
        if (!m_bOpen || m_bEnding) {
            return;
        }
        if (m_bListens &&
            std::any_of(aInterfaces.begin(), aInterfaces.end(), [this](const Interface& t) { return t.nAddress == m_tInterface.nAddress; })) {
            return;
        }
        m_bListens = false;
    }
    std::string sWhy;
    const bool bListens = !aInterfaces.empty() && Listen(Best(aInterfaces), &sWhy), bFails = !aInterfaces.empty() && !bListens;
    if (aInterfaces.empty()) {
        m_tAnswerer.Stop();
    }
    Post([this, bListens, bFails, sWhy] {
        if (!bListens) {
            m_tListen.Close();
        }
        if (bFails && !m_bListenFails) {
            fprintf(stderr, "Win32Posix: the Wi-Fi game can't be opened on the new network: %s\n", sWhy.c_str());
        }
        m_bListenFails = bFails;
        m_tListenAgain = Now() + kLookForWifiEvery;
    });
}

Game HostHalf::GameNow() {
    Game t = m_tGame;
    t.nPlayers = (uint8_t)std::count_if(m_aSlots.begin(), m_aSlots.end(), [](const Slot& s) { return s.eState != Slot::Free; });
    t.nPinDigits = m_bPin ? (uint8_t)m_tPins.Pin().size() : 0;
    return t;
}

// ---- the loop ----

void HostHalf::Watched(std::vector<Watch>* pa) {
    const Time tNow = Now();
    if (m_bCanAccept) {
        pa->push_back({m_tListen.Get(), POLLIN, [](short) {}});
    }
    for (const CallerPtr& p : m_aCallers) {
        if (p->bBusy || p->eAt == At::Gone) {
            continue;
        }
        const bool bFull = p->nSeat > 0 && m_aSlots[p->nSeat].tServer.Waiting() >= kMostQueued;
        const bool bSlow = p->tPace.NextAt() > tNow;
        if (p->bReadable && !bFull) {
            Until(bSlow ? p->tPace.NextAt() : tNow);
        }
        const bool bRead = !p->bReadable && !p->bWantWrite && (p->eAt != At::Closing || p->bSaid);
        const short nEvents = (short)(p->tLine.Wants(bRead) | (p->bWantWrite ? POLLOUT : 0));
        if (nEvents) {
            pa->push_back({p->tLine.Get(), nEvents, [p](short n) {
                               p->bReadable |= (n & (POLLIN | POLLHUP | POLLERR)) != 0;
                               p->bCanWrite |= (n & POLLOUT) != 0;
                           }});
        }
    }
    for (Slot& t : m_aSlots) {
        Slot* const pt = &t;
        const bool bGuestFull = t.pCaller && t.pCaller->tLine.Waiting() >= kMostQueued;
        const auto Add = [&](Pipe& tPipe, bool* pbReadable, bool bRead) {
            if (!tPipe.IsOpen()) {
                return;
            }
            if (*pbReadable && bRead) {
                Until(tNow);
            }
            if (const short nEvents = tPipe.Wants(!*pbReadable && bRead)) {
                pa->push_back({tPipe.Get(), nEvents, [pbReadable](short n) { *pbReadable |= (n & (POLLIN | POLLHUP | POLLERR)) != 0; }});
            }
        };
        Add(pt->tServer, &pt->bServerReadable, !bGuestFull && pt->tClient.Waiting() < kMostQueued);
        Add(pt->tClient, &pt->bClientReadable, pt->tServer.Waiting() < kMostQueued);
    }
}

void HostHalf::Step() {
    if (!m_bAnswered) {
        return;
    }
    if (std::exchange(m_bAsksDone, false)) {
        AnswerAsks();
    }
    StepAccept();
    for (const CallerPtr& p : std::vector<CallerPtr>(m_aCallers)) {
        StepCaller(p);
        Breathe();
    }
    for (int i = 0; i < kMostPlayers; i++) {
        StepSlot(i);
    }
    StepSaves();
    StepPause();
    StepClosing();
    for (const CallerPtr& p : m_aCallers) {
        if (!p->bBusy && p->tLine.HasChannel() && p->tLine.Channel().Done() && !p->bSaid && p->eAt != At::Gone && !p->tLine.Flush()) {
            Drop(p);
        }
    }
    m_aCallers.erase(std::remove_if(m_aCallers.begin(), m_aCallers.end(), [](const CallerPtr& p) { return p->eAt == At::Gone && !p->bBusy; }), m_aCallers.end());
}

// ---- the door ----

bool HostHalf::IsWaiting(const Caller& t) const { return t.eAt == At::Plain || t.eAt == At::Shake || t.eAt == At::Hello || t.eAt == At::Waits || t.eAt == At::CollectAsk; }

void HostHalf::StepAccept() {
    m_bCanAccept = false;
    if (!m_bOpen || m_bEnding) {
        return;
    }
    const Time tNow = Now();
    if (!m_tListen.IsOpen()) {
        if (m_bListenFails && tNow >= m_tListenAgain) {
            m_tListenAgain = tNow + kLookForWifiEvery;
            NoteNetwork();
        }
        if (m_bListenFails) {
            Until(m_tListenAgain);
        }
        return;
    }
    m_fTokens = std::min<double>(kNewConnectionsAtOnce, m_fTokens + kNewConnectionsPerSecond * std::chrono::duration<double>(tNow - m_tTokens).count());
    m_tTokens = tNow;
    for (;;) {
        if (m_fTokens < 1) {
            Until(tNow + milliseconds((int)(1000 * (1 - m_fTokens) / kNewConnectionsPerSecond) + 1));
            return;
        }
        sockaddr_in t{};
        socklen_t n = sizeof t;
        Socket tSocket(accept4(m_tListen.Get(), (sockaddr*)&t, &n, SOCK_CLOEXEC | SOCK_NONBLOCK));
        if (!tSocket.IsOpen()) {
            const int nError = errno;
            m_bCanAccept = nError == EAGAIN || nError == EWOULDBLOCK;
            if (nError == EINVAL) {  // Android ended the listening too, when the network went away
                m_tListen.Close();
                m_bListens = false;
                NoteNetwork();
            } else if (!m_bCanAccept) {
                Until(tNow + (nError == EMFILE || nError == ENFILE || nError == ENOBUFS || nError == ENOMEM ? kLookSeldom : seconds(0)));
            }
            return;
        }
        m_fTokens -= 1;
        const uint32_t nAddress = ntohl(t.sin_addr.s_addr);
        if ((nAddress ^ m_tInterface.nAddress) & m_tInterface.nMask) {
            continue;
        }
        int nWaiting = 0, nFromThere = 0;
        for (const CallerPtr& p : m_aCallers) {
            nWaiting += IsWaiting(*p);
            nFromThere += IsWaiting(*p) && p->tLine.Address() == nAddress;
        }
        if (nWaiting >= kMostWaiting || nFromThere >= kMostWaitingPerAddress) {
            continue;
        }
        const CallerPtr p = std::make_shared<Caller>(std::move(tSocket), nAddress, tNow);
        p->tEnd = tNow + kHandshakeTime;
        p->bReadable = true;
        m_aCallers.push_back(p);
    }
}

void HostHalf::StepCaller(const CallerPtr& p) {
    if (p->bBusy) {
        return;
    }
    const Time tNow = Now();
    if (p->eAt == At::Closing) {
        if (!p->bSaid && p->tLine.IsIdle()) {
            p->tLine.EndSending();
            p->bSaid = true;
            p->tEnd = tNow + kReadAfterFailure;
        }
        if ((p->bSaid && !p->tLine.Drain()) || tNow >= p->tEnd) {
            Drop(p);
        }
        p->bReadable = false;
        Until(p->tEnd);
        return;
    }
    if (p->eAt == At::Waits && (tNow >= p->tEnd || !IsLeaving(p->tOwner))) {
        return GiveSeat(p);
    }
    if (p->eAt == At::Asks && tNow >= p->tEnd) {
        KeepAway(p->tLine.Address());
        return Refuse(p, Verdict::HostSaidNo);
    }
    if (p->eAt != At::Play && p->eAt != At::Check && p->eAt != At::Gone && tNow >= p->tEnd) {
        return p->eAt == At::Shake ? ShakeFailed(p) : CloseNow(p);
    }
    if (p->eAt != At::Play && p->eAt != At::Check) {
        Until(p->tEnd);
    }
    if (p->eAt == At::Plain) {
        if (std::exchange(p->bReadable, false)) {
            AtDoor(p);
        }
        return;
    }
    if (p->eAt == At::Shake) {
        if (p->bStale || p->bReadable || std::exchange(p->bCanWrite, false)) {
            Shake(p);
        }
        return;
    }
    if (p->eAt == At::CollectLook) {
        LookForKept(p);
    }
    if (p->bReadable) {
        ReadLine(p);
    }
    StepAlive(p, tNow);
}

void HostHalf::AtDoor(const CallerPtr& p) {
    Wire::Plain t;
    const int n = p->tLine.ReadPlain(&t);
    if (n < 0) {
        return CloseNow(p);
    }
    if (n == 0) {
        return;
    }
    Wire::Plain tAnswer;
    tAnswer.eCase = t.eCase;
    tAnswer.eAnswer = JudgeDoor(p, t);
    if (!p->tLine.SendPlain(tAnswer) || tAnswer.eAnswer != Door::GoOn) {
        return CloseNow(p);
    }
    p->eEntry = (Tls::Entry)t.eCase;
    Tls::HostSide tSide;
    tSide.eEntry = p->eEntry;
    tSide.sPin = p->tTicket.sPin;
    tSide.fnCountTry = [this, pt = p.get()] { return m_tPins.Count(pt->tLine.Address(), Now(), &pt->tTicket); };
    tSide.fnFind = [this](Tls::Entry eEntry, const Id& aId, std::array<uint8_t, 32>* paKey) {
        if (eEntry == Tls::Entry::Collect) {
            return m_tSaves.FindKey(aId, paKey);
        }
        const std::lock_guard<std::mutex> tLock(m_t);
        const auto it = m_tEntries.find(aId);
        if (it != m_tEntries.end()) {
            *paKey = it->second.aKey;
        }
        return it != m_tEntries.end();
    };
    Tls::Limits tLimits;
    tLimits.tHandshake = p->tEnd - Now();
    if (!p->tLine.Begin(std::move(tSide), tLimits)) {
        return CloseNow(p);
    }
    p->eAt = At::Shake;
    Shake(p);
}

void HostHalf::KeepAway(uint32_t nAddress) {
    const Time tNow = Now();
    if (Time* const pt = m_tRefused.Get(nAddress, [tNow](Time t) { return StillAway(t, tNow); })) {
        *pt = tNow + kRefusedWait;
    }
}

bool HostHalf::IsKeptAway(uint32_t nAddress) {
    const Time tNow = Now();
    const Time* const pt = m_tRefused.Find(nAddress);
    return pt ? tNow < *pt : !m_tRefused.HasRoom([tNow](Time t) { return StillAway(t, tNow); });
}

Door HostHalf::JudgeDoor(const CallerPtr& p, const Wire::Plain& t) {
    if (t.eCase == Wire::Case::Collect) {
        if (t.nCollect != kCollect) {
            m_tSaves.KeepLonger();
            return Door::OtherCollect;
        }
        return m_bEnding ? Door::HostAway : Door::GoOn;
    }
    if (t.nProtocol != kProtocol) {
        return Door::OtherProtocol;
    }
    if (t.eCase != Wire::Case::Again && t.eCase != (m_bPin ? Wire::Case::Pin : Wire::Case::HostAsks)) {
        return Door::OtherCase;
    }
    if (m_eRest != Rest::None || m_bEnding) {
        return Door::HostAway;
    }
    if (t.eCase == Wire::Case::Again) {
        return Door::GoOn;
    }
    if (m_bClosed) {
        return Door::Closed;
    }
    if (FreeSlot() < 0) {
        return Door::Full;
    }
    if (t.eCase == Wire::Case::HostAsks) {
        return IsKeptAway(p->tLine.Address()) ? Door::Wait : Door::GoOn;
    }
    if (m_tPins.IsLong() && !m_aToldLonger.Find(p->tLine.Address())) {
        *m_aToldLonger.Get(p->tLine.Address(), [](bool) { return Worth::Little; }) = true;
        return Door::EightDigits;
    }
    switch (m_tPins.Ask(p->tLine.Address(), Now(), &p->tTicket)) {
        case Tls::PinBook::Answer::Yes: return Door::GoOn;
        case Tls::PinBook::Answer::Wait: return Door::Wait;
        case Tls::PinBook::Answer::TooMany: break;
    }
    return Door::TooManyPins;
}

void HostHalf::Shake(const CallerPtr& p) {
    if (p->bStale) {
        return ShakeFailed(p);
    }
    p->bBusy = true;
    p->bReadable = p->bWantWrite = p->bCanWrite = false;
    m_tShakers.Do([this, p] {
        Channel::Step eStep;
        do {
            eStep = p->tLine.Channel().Handshake();
        } while (eStep == Channel::Step::More);
        Post([this, p, eStep] {
            p->bBusy = false;
            OnShaken(p, eStep);
        });
    });
}

void HostHalf::OnShaken(const CallerPtr& p, Channel::Step eStep) {
    if (p->bStale) {
        return eStep == Channel::Step::Done ? Refuse(p, m_bEnding ? Verdict::HostAway : Verdict::WrongPin) : ShakeFailed(p);
    }
    switch (eStep) {
        case Channel::Step::Done: return OnIn(p);
        case Channel::Step::WantWrite: p->bWantWrite = true; return;
        case Channel::Step::WantRead: return;
        default: return ShakeFailed(p);
    }
}

void HostHalf::ShakeFailed(const CallerPtr& p) {
    CloseNow(p);
}

void HostHalf::TryEnds(const CallerPtr& p) {
    switch (m_tPins.Wrong(&p->tTicket)) {
        case Tls::PinBook::Lock::No: return;
        case Tls::PinBook::Lock::Longer:
            ForgetOldPin();
            return Tell(Event::PinIsLonger);
        case Tls::PinBook::Lock::UsedUp: return Tell(Event::PinsUsedUp);
    }
}

void HostHalf::ForgetOldPin() {
    for (const CallerPtr& p : m_aCallers) {
        p->bStale |= p->eAt == At::Shake && p->eEntry == Tls::Entry::Pin;
    }
}

void HostHalf::ChangePin() {
    if (m_bPin) {
        m_tPins.NewPin();
        ForgetOldPin();
    }
}

// The handshake is done; what the secret or the PIN stands for is looked at once more where it is given.
void HostHalf::OnIn(const CallerPtr& p) {
    p->bReadable = true;
    if (p->eEntry == Tls::Entry::Collect) {
        std::array<uint8_t, 32> aKey;
        if (!m_tSaves.FindKey(p->tLine.Channel().SecretId(), &aKey)) {
            return CloseNow(p);
        }
        p->eAt = At::CollectAsk;
        p->tLine.SetStage(Wire::Stage::Collect);
        return;
    }
    if (p->eEntry == Tls::Entry::Pin && !m_tPins.Right(p->tLine.Address(), &p->tTicket)) {
        return CloseNow(p);
    }
    p->eAt = At::Hello;
}

// ---- frames ----

void HostHalf::ReadLine(const CallerPtr& p) {
    size_t nBudget = kReadAtOnce;
    while (!p->bBusy && p->eAt != At::Closing && p->eAt != At::Gone) {
        const Time tNow = Now();
        if (p->nSeat > 0 && m_aSlots[p->nSeat].tServer.Waiting() >= kMostQueued) {
            p->tLine.SetHeard(tNow);
            return;
        }
        if (p->tPace.IsTooMuch() || p->nThrownAway > kMostThrownAway) {
            return End(p, Wire::Ended::TooMany);
        }
        if (p->tPace.NextAt() > tNow) {
            p->tLine.SetHeard(tNow);
            return;
        }
        switch (p->tLine.Next(&nBudget, tNow)) {
            case Line::Got::Nothing: p->bReadable = false; return;
            case Line::Got::More: return;
            case Line::Got::Over: return Drop(p);
            case Line::Got::Broken: return End(p, Wire::Ended::BadMessage);
            case Line::Got::Frame: break;
        }
        if (!OnFrame(p)) {
            return End(p, Wire::Ended::BadMessage);
        }
    }
}

bool HostHalf::OnFrame(const CallerPtr& p) {
    const Bytes& a = p->tLine.Content();
    const Kind eKind = p->tLine.Is();
    if (p->eAt == At::CollectAsk || p->eAt == At::CollectLook || p->eAt == At::CollectDone) {
        return OnCollect(p);
    }
    if (eKind != Kind::Engine) {
        p->tPace.CountOwn(Now());
    }
    if (eKind == Kind::Alive) {
        Wire::Alive t;
        if (!Wire::Read(a.data(), a.size(), &t)) {
            return false;
        }
        const Time tNow = Now();
        p->nTheirs = t.nMine;
        p->tTheirs = tNow;
        p->bTheirs = true;
        if (t.bYours) {
            m_nDelay = (int)std::min<uint32_t>(Ms(tNow) - t.nYours - t.nHeld, 60000);
            m_nWorst = std::max(m_nWorst, m_nDelay);
        }
        return true;
    }
    if (eKind == Kind::Ended) {
        TakenBack(p);
        Close(p);
        return true;
    }
    switch (p->eAt) {
        case At::Hello:
            if (eKind != Kind::Hello || !Wire::Read(a.data(), a.size(), &p->tHello)) {
                return false;
            }
            OnHello(p);
            return true;
        case At::Upload:
            if (eKind == Kind::Bundle) {
                Wire::BundleHead t;
                return Wire::Read(a.data(), a.size(), &t) && t.nNumber == 0 && p->tPieces.Begin(t.nPacked);
            }
            if (eKind != Kind::Piece || !p->tPieces.Add(a.data(), a.size())) {
                return false;
            }
            if (p->tPieces.IsWhole()) {
                OnUpload(p);
            }
            return true;
        case At::Ready:
            if (eKind != Kind::Ready) {
                return false;
            }
            OnReady(p);
            return true;
        case At::Play: return OnPlay(p);
        default: return false;
    }
}

int HostHalf::FreeSlot() const {
    for (int i = 1; i < std::min<int>(kMostPlayers, m_tGame.nMaxPlayers); i++) {
        if (m_aSlots[i].eState == Slot::Free) {
            return i;
        }
    }
    return -1;
}

bool HostHalf::IsFree(const Owner& tOwner) const {
    return std::none_of(m_aSlots.begin(), m_aSlots.end(), [&](const Slot& t) { return t.eState != Slot::Free && strcasecmp(t.tOwner.sName.c_str(), tOwner.sName.c_str()) == 0; });
}

bool HostHalf::IsLeaving(const Owner& tOwner) const {
    return std::any_of(m_aSlots.begin() + 1, m_aSlots.end(), [&](const Slot& t) { return ((t.eState == Slot::Plays && t.bLeaving) || (t.bChecks && !t.pCaller)) && IsSame(t.tOwner, tOwner); });
}

Verdict HostHalf::JudgeHello(const CallerPtr& p) {
    const Wire::Hello& t = p->tHello;
    if (t.nProtocol != kProtocol || t.nRules != m_tGame.nRules) {
        const bool bOld = t.nProtocol != kProtocol ? t.nProtocol < kProtocol : t.nRules < m_tGame.nRules;
        return bOld ? Verdict::OldGuest : Verdict::OldHost;
    }
    if (t.sPatchSha != m_tGame.sPatchSha) {
        return Verdict::OtherGame;
    }
    if (t.tData != m_tGame.tData) {
        return Verdict::OtherData;
    }
    if (((t.nStatus & kHardcore) != 0) != m_tGame.bHardcore) {
        return m_tGame.bHardcore ? Verdict::NotHardcore : Verdict::Hardcore;
    }
    if (((t.nStatus & kExpansion) != 0) != m_tGame.bExpansion) {
        return m_tGame.bExpansion ? Verdict::NeedsExpansion : Verdict::NeedsClassic;
    }
    if (m_eRest != Rest::None || m_bEnding) {
        return Verdict::HostAway;
    }
    if (m_bClosed && p->eEntry != Tls::Entry::Again) {
        return Verdict::Closed;
    }
    if (m_tSaves.IsFull()) {
        return Verdict::HostIsFull;
    }
    if (m_tSaves.HasNewer(p->tOwner)) {
        return Verdict::CollectFirst;
    }
    if (!IsFree(p->tOwner)) {
        return Verdict::NameTaken;
    }
    return FreeSlot() < 0 ? Verdict::Full : Verdict::Welcome;
}

void HostHalf::OnHello(const CallerPtr& p) {
    p->tOwner = {p->tHello.sName, p->tHello.nClass, p->tHello.nMade};
    if (!MayComeBack(*p)) {
        return Refuse(p, Verdict::Removed);
    }
    if (p->eEntry == Tls::Entry::Again) {
        for (const Slot& t : m_aSlots) {
            if (t.pCaller && IsSame(t.tOwner, p->tOwner)) {
                Drop(CallerPtr(t.pCaller));  // the same phone, back before its old connection was missed
                break;
            }
        }
    }
    p->eAt = At::Waits;
    p->tEnd = Now() + kCloseTime;
    Until(IsLeaving(p->tOwner) ? p->tEnd : Now());
}

bool HostHalf::MayComeBack(Caller& t) const {
    const auto it = t.eEntry == Tls::Entry::Again ? m_tEntries.find(t.tLine.Channel().SecretId()) : m_tEntries.end();
    return t.eEntry != Tls::Entry::Again || (it != m_tEntries.end() && IsSame(it->second.tOwner, t.tOwner));
}

// Once the same player's last seat is empty: until then the server still has the old connection's last save to make.
void HostHalf::GiveSeat(const CallerPtr& p) {
    if (p->eEntry == Tls::Entry::Pin && !m_tPins.IsCurrent(p->tTicket)) {
        return Refuse(p, Verdict::WrongPin);  // there is a new one since
    }
    if (!MayComeBack(*p)) {
        return Refuse(p, Verdict::Removed);
    }
    const Verdict eVerdict = JudgeHello(p);
    if (eVerdict != Verdict::Welcome) {
        return Refuse(p, eVerdict);
    }
    const bool bAsks = p->eEntry == Tls::Entry::HostAsks;
    const auto CountAsks = [&](const auto& fn) { return std::count_if(m_aSlots.begin(), m_aSlots.end(), [&](const Slot& t) { return t.eState == Slot::Asks && fn(t); }); };
    if (bAsks && (IsKeptAway(p->tLine.Address()) || CountAsks([](const Slot&) { return true; }) >= kMostAsks ||
                  CountAsks([&](const Slot& t) { return t.pCaller->tLine.Address() == p->tLine.Address(); }) >= kMostAsksPerAddress)) {
        return Refuse(p, Verdict::WaitAMinute);
    }
    p->nSeat = FreeSlot();
    Slot& t = m_aSlots[p->nSeat];
    t = {};
    t.eState = bAsks ? Slot::Asks : Slot::Coming;
    t.pCaller = p;
    t.nOrder = ++m_nSeatsGiven;
    t.tOwner = p->tOwner;
    t.nLevel = p->tHello.nLevel;
    if (bAsks) {
        p->eAt = At::Asks;
        p->tEnd = Now() + kAskTime;
        Tell(Event::Asks, p->nSeat);
    } else {
        Welcome(p);
    }
}

void HostHalf::Welcome(const CallerPtr& p) {
    m_aSlots[p->nSeat].eState = Slot::Coming;
    p->tLine.Send(Wire::Answer{Verdict::Welcome, GameNow()});
    p->tLine.SetStage(Wire::Stage::Upload);
    p->eAt = At::Upload;
    p->tEnd = Now() + kUploadTime;
}

void HostHalf::OnUpload(const CallerPtr& p) {
    p->eAt = At::Check;
    m_aSlots[p->nSeat].bChecks = true;
    m_tWorker.Do([this, p, nSeat = p->nSeat, pPacked = std::make_shared<const Bytes>(p->tPieces.Take())] {
        const auto pZero = std::make_shared<Bundle>();
        Owner tOwner;
        Verdict eVerdict = Verdict::BadSave;
        if (Unpack(pPacked->data(), pPacked->size(), pZero.get()) == Reading::Good && pZero->nNumber == 0 && pZero->aCharacter.size() >= kLeastSave &&
            m_tSaves.Check(*pZero, &tOwner, &eVerdict)) {
            eVerdict = Verdict::Welcome;
        }
        Post([this, p, nSeat, pZero, tOwner, eVerdict] {
            m_aSlots[nSeat].bChecks = false;
            if (!m_aSlots[nSeat].pCaller) {
                return Free(nSeat);
            }
            p->pZero = pZero;
            const Wire::Hello& t = p->tHello;
            const bool bAsSaid = eVerdict != Verdict::Welcome || (IsSame(tOwner, p->tOwner) && U32(pZero->aCharacter, kHeadStatus) == t.nStatus &&
                                                                  pZero->aCharacter[kHeadLevel] == t.nLevel && (pZero->eStash == StashKind::Whole) == t.bStash);
            OnChecked(p, bAsSaid ? eVerdict : Verdict::BadSave);
        });
    });
}

void HostHalf::OnChecked(const CallerPtr& p, Verdict eVerdict) {
    if (p->eAt != At::Check) {
        return;
    }
    if (eVerdict == Verdict::Welcome && m_tSaves.HasNewer(p->tOwner)) {
        eVerdict = Verdict::CollectFirst;
    }
    const std::optional<Secret> tEntry = Tls::NewSecret(), tCollect = Tls::NewSecret();
    if (eVerdict == Verdict::Welcome && (!tEntry || !tCollect)) {
        eVerdict = Verdict::Failed;
    }
    if (eVerdict != Verdict::Welcome) {
        return Refuse(p, eVerdict);
    }
    p->tEntry = *tEntry;
    p->tCollect = *tCollect;
    p->tLine.Send(Wire::SeatGiven{m_nHosting, (uint32_t)p->nSeat, p->tEntry, p->tCollect});
    p->eAt = At::Ready;
    p->tEnd = Now() + kReadyTime;
}

void HostHalf::ForgetEntries(const Owner& tOwner) {
    for (auto it = m_tEntries.begin(); it != m_tEntries.end();) {
        it = IsSame(it->second.tOwner, tOwner) ? m_tEntries.erase(it) : std::next(it);
    }
}

// The secret this player may come back with. Whose secret was dropped needs the PIN again; Collect has secrets of its own.
void HostHalf::AddEntry(const Caller& t) {
    ForgetEntries(t.tOwner);
    if (m_tEntries.size() >= kMostComeBack) {
        auto itGoes = m_tEntries.end();
        for (auto it = m_tEntries.begin(); it != m_tEntries.end(); ++it) {
            const bool bIsHere = std::any_of(m_aSlots.begin(), m_aSlots.end(), [&](const Slot& tSlot) { return tSlot.eState != Slot::Free && IsSame(tSlot.tOwner, it->second.tOwner); });
            if (!bIsHere && (itGoes == m_tEntries.end() || it->second.nOrder < itGoes->second.nOrder)) {
                itGoes = it;
            }
        }
        m_tEntries.erase(itGoes);
    }
    m_tEntries[t.tEntry.aId] = {t.tEntry.aKey, t.tOwner, m_nEntries++};
}

void HostHalf::OnReady(const CallerPtr& p) {
    Slot& t = m_aSlots[p->nSeat];
    Socket tServersEnd, tServer;
    if (!MakePair(&tServersEnd, &tServer)) {
        return End(p, Wire::Ended::ServerFault);
    }
    if (!m_tSaves.Joined(p->nSeat, p->tOwner, *p->pZero, p->tCollect)) {
        fprintf(stderr, "Win32Posix: a guest can't join: not enough memory for its saves\n");
        return End(p, Wire::Ended::ServerFault);
    }
    m_nCameBack += TakeOut(&m_aLostNames, p->tOwner.sName);
    Remember(&m_aVersions, p->tHello.sAppVersion);
    AddEntry(*p);
    t.eState = Slot::Plays;
    t.pFromClient = std::make_unique<ClientStream>(ClientStream::Who::Guest, Logon{p->tOwner.sName, (uint8_t)p->tOwner.nClass});
    t.pFromServer = std::make_unique<ServerStream>();
    t.tServer.Open(std::move(tServer));
    Arrival tArrival;
    tArrival.nSocket = tServersEnd.Release();
    tArrival.nSeat = p->nSeat;
    tArrival.tBundle = std::move(*p->pZero);
    p->pZero.reset();
    m_aArrivals.push_back(std::move(tArrival));
    p->tLine.SetStage(Wire::Stage::Play);
    p->eAt = At::Play;
    m_nMostPlayers = std::max<int>(m_nMostPlayers, GameNow().nPlayers);
}

bool HostHalf::OnPlay(const CallerPtr& p) {
    Slot& t = m_aSlots[p->nSeat];
    const Bytes& a = p->tLine.Content();
    switch (p->tLine.Is()) {
        case Kind::Engine: {
            if (a.empty()) {
                return false;
            }
            if (t.bGone) {
                p->nThrownAway += Wire::kFrameHead + a.size();
                return true;
            }
            p->tPace.Count(a[0], Now());
            if (t.bLeaving) {
                return true;
            }
            const Phase eBefore = t.pFromClient->Now();
            const bool bOk = t.pFromClient->Take(a.data(), a.size(), [&t](const uint8_t* q, size_t n) { t.tServer.Send(q, n); });
            if (!bOk || !t.pFromClient->IsWhole()) {
                fprintf(stderr, "Win32Posix: a guest is removed: %s\n", t.pFromClient->Why() ? t.pFromClient->Why() : "half a message");
                return false;
            }
            if (eBefore != Phase::Playing && t.pFromClient->Now() == Phase::Playing) {
                m_bReason = true;
                Tell(Event::Joined, p->nSeat);
            }
            return true;
        }
        case Kind::Written: {
            Wire::Written tWritten;
            if (!Wire::Read(a.data(), a.size(), &tWritten)) {
                return false;
            }
            m_tSaves.Confirmed(p->nSeat, tWritten.nUpTo);
            m_tLook = Now();
            m_tNews.notify_all();
            return true;
        }
        case Kind::Failed: {
            Wire::Failed tFailed;
            if (!Wire::Read(a.data(), a.size(), &tFailed)) {
                return false;
            }
            m_nFailed++;
            m_tSaves.Failed(p->nSeat, tFailed.nNumber, tFailed.eWhy);
            return true;
        }
        case Kind::AskSave: {
            Wire::AskSave tAsk;
            if (!Wire::Read(a.data(), a.size(), &tAsk) || t.aAsks.size() >= kMostOpenAsks) {
                return false;
            }
            t.aAsks.push_back({tAsk.nAsk});
            if (t.bGone) {
                Answered(&t);
            }
            return true;
        }
        case Kind::Away: {
            Wire::Away tAway;
            if (!Wire::Read(a.data(), a.size(), &tAway)) {
                return false;
            }
            if (!std::exchange(t.bAway, true) && !t.Leaves() && Now() - m_aSaidAway[p->nSeat] >= kSavesBecomeOne) {
                m_aSaidAway[p->nSeat] = Now();
                for (const Slot& tOther : m_aSlots) {
                    if (&tOther != &t && tOther.pCaller && tOther.pCaller->eAt == At::Play) {
                        tOther.pCaller->tLine.Send(Wire::Notice{Wire::Notice::LeftApp, t.tOwner.sName});
                    }
                }
            }
            return true;
        }
        case Kind::Back: t.bAway = false; return true;
        default: return false;
    }
}

// tTurn is the time by which the ask was judged: read again, a jump of the clock would make the one who asks silent instead of refused.
void HostHalf::StepAlive(const CallerPtr& p, Time tTurn) {
    if (p->bBusy || p->eAt == At::Closing || p->eAt == At::Gone || p->eAt == At::Plain || p->eAt == At::Shake || p->eEntry == Tls::Entry::Collect) {
        return;
    }
    const Time tNow = Now();
    if (tNow >= p->tNextAlive) {
        p->tNextAlive = tNow + kAliveEvery;
        p->tLine.Send(Wire::Alive{Ms(tNow), p->nTheirs, p->bTheirs ? Ms(tNow) - Ms(p->tTheirs) : 0, p->bTheirs});
    }
    Until(p->tNextAlive);
    const auto tSilent = tTurn - p->tLine.Heard();
    if (tSilent >= kLostAfter) {
        return Drop(p);
    }
    Until(p->tLine.Heard() + (tSilent >= kWeakAfter ? kLostAfter : kWeakAfter));
    if (p->eAt == At::Play) {
        Slot& t = m_aSlots[p->nSeat];
        const bool bWeak = tSilent >= kWeakAfter;
        if (bWeak && !t.bWeak) {
            Tell(Event::Weak, p->nSeat);
        }
        t.bWeak = bWeak;
    }
}

template <class T> void HostHalf::SendAll(const T& tMessage) {
    for (const Slot& t : m_aSlots) {
        if (t.pCaller && t.pCaller->eAt == At::Play) {
            t.pCaller->tLine.Send(tMessage);
        }
    }
}

// ---- the end of a connection ----

void HostHalf::Refuse(const CallerPtr& p, Verdict eVerdict) {
    p->tLine.Send(Wire::Answer{eVerdict, GameNow()});
    Close(p);
}

void HostHalf::Close(const CallerPtr& p) {
    TryEnds(p);
    Detach(p);
    p->eAt = At::Closing;
    p->tEnd = Now() + kCloseTime;
    Until(Now());
}

void HostHalf::CloseNow(const CallerPtr& p) {
    Close(p);
    p->tLine.EndSending();
    p->bSaid = true;
    p->tEnd = Now() + kReadAfterFailure;
}

void HostHalf::TakenBack(const CallerPtr& p) {
    if (p->eAt == At::Asks) {
        KeepAway(p->tLine.Address());
    }
}

void HostHalf::End(const CallerPtr& p, Wire::Ended::Why eWhy) {
    TakenBack(p);
    if (p->eEntry != Tls::Entry::Collect) {
        p->tLine.Send(Wire::Ended{eWhy});
    }
    Close(p);
}

void HostHalf::Drop(const CallerPtr& p) {
    if (p->eAt == At::Gone) {
        return;
    }
    if (p->eAt == At::Play && !m_aSlots[p->nSeat].bLeaving && !m_aSlots[p->nSeat].bGone && m_aSlots[p->nSeat].pFromClient->Now() != Phase::Leaving) {
        m_nLost++;
        Remember(&m_aLostNames, p->tOwner.sName);
        Tell(Event::Lost, p->nSeat);
    }
    TakenBack(p);
    TryEnds(p);
    Detach(p);
    p->eAt = At::Gone;
}

void HostHalf::Detach(const CallerPtr& p) {
    if (p->nSeat < 0) {
        return;
    }
    const int nSeat = std::exchange(p->nSeat, -1);
    Slot& t = m_aSlots[nSeat];
    t.pCaller.reset();
    if (t.eState == Slot::Plays) {
        BeginLeave(nSeat);
    } else if (!t.bChecks) {
        Free(nSeat);
    }
}

// ---- the seats ----

void HostHalf::Free(int nSeat) {
    m_aSlots[nSeat] = {};
    Until(Now());  // somebody may wait for it
}

// The server sees the end of its socket, puts this player into one last frame, and ends its own side.
void HostHalf::BeginLeave(int nSeat) {
    Slot& t = m_aSlots[nSeat];
    if (std::exchange(t.bLeaving, true)) {
        return;
    }
    const auto it = std::find_if(m_aArrivals.begin(), m_aArrivals.end(), [nSeat](const Arrival& a) { return a.nSeat == nSeat; });
    if (it != m_aArrivals.end()) {
        Socket(it->nSocket).Close();
        m_aArrivals.erase(it);
        return OnServerEnded(nSeat);
    }
    t.tServer.EndSending();
}

void HostHalf::StepSlot(int nSeat) {
    Slot& t = m_aSlots[nSeat];
    if (t.eState != Slot::Plays && t.eState != Slot::Delivers) {
        return;
    }
    if (t.bClientReadable) {
        ReadClient(nSeat);
    }
    t.tServer.Flush();
    if (t.bServerReadable) {
        ReadServer(nSeat);
    }
    t.tClient.Flush();
    const Time tNow = Now();
    if (t.eState == Slot::Free || nSeat == 0) {
        return;
    }
    const bool bFull = t.tServer.Waiting() >= kMostQueued || (t.pCaller && t.pCaller->tLine.Waiting() >= kMostQueued);
    if (bFull && !t.bFull) {
        t.tFull = tNow;
    }
    t.bFull = bFull;
    if (bFull && t.pCaller) {
        if (tNow - t.tFull >= kQueueFullTime) {
            return End(CallerPtr(t.pCaller), Wire::Ended::TooSlow);
        }
        Until(t.tFull + kQueueFullTime);
    }
}

void HostHalf::ReadClient(int nSeat) {
    Slot& t = m_aSlots[nSeat];
    uint8_t a[kReadAtOnce];
    while (t.tServer.Waiting() < kMostQueued) {
        const int n = t.tClient.Read(a, sizeof a);
        if (n == 0) {
            t.bClientReadable = false;
            return;
        }
        const Phase eBefore = t.pFromClient->Now();
        const bool bOk = n > 0 && (t.bLeaving || t.pFromClient->Take(a, (size_t)n, [&t](const uint8_t* p, size_t nSize) { t.tServer.Send(p, nSize); }));
        if (!bOk) {
            if (n > 0) {
                fprintf(stderr, "Win32Posix: the own game's message is refused: %s\n", t.pFromClient->Why());
            }
            t.bClientReadable = false;
            t.tClient.Close();
            return BeginLeave(nSeat);
        }
        m_bReason |= eBefore != Phase::Playing && t.pFromClient->Now() == Phase::Playing;
    }
}

void HostHalf::ReadServer(int nSeat) {
    Slot& t = m_aSlots[nSeat];
    const Pass fnPass = [&t](const uint8_t* p, size_t n) {
        if (t.pCaller) {
            t.pCaller->tLine.SendEngine(Wire::Side::Host, p, n);
        } else if (t.tClient.IsOpen()) {
            t.tClient.Send(p, n);
        }
    };
    uint8_t a[kReadAtOnce];
    while (!(t.pCaller && t.pCaller->tLine.Waiting() >= kMostQueued) && t.tClient.Waiting() < kMostQueued) {
        const int n = t.tServer.Read(a, sizeof a);
        if (n == 0) {
            t.bServerReadable = false;
            return;
        }
        if (n < 0) {
            t.pFromServer->End(fnPass);
            return OnServerEnded(nSeat);
        }
        if (!t.pFromServer->Why() && !t.pFromServer->Take(a, (size_t)n, fnPass)) {
            fprintf(stderr, "Win32Posix: the server's message is refused: %s\n", t.pFromServer->Why());
            if (t.pCaller) {
                End(CallerPtr(t.pCaller), t.Reason(Wire::Ended::ServerFault));
            } else {
                BeginLeave(nSeat);
            }
        }
    }
}

// Whatever Commit has taken of this player before is the last there will be.
void HostHalf::OnServerEnded(int nSeat) {
    Slot& t = m_aSlots[nSeat];
    if (std::exchange(t.bGone, true)) {
        return;
    }
    const bool bExpected = t.bLeaving || t.pFromClient->Now() == Phase::Leaving || m_bEnding;
    t.tServer.Close();
    t.bServerReadable = false;
    t.tClient.EndSending();
    t.eState = Slot::Delivers;
    t.tDeliverEnd = Now() + kEndWaitsForSaves;
    m_tSaves.Leaves(nSeat);
    m_tLook = Now();
    if (nSeat == 0) {
        return;
    }
    Answered(&t);
    if (t.pCaller) {
        t.pCaller->tPace = {};  // their word for the last save may wait behind what the brake holds up
    }
    if (t.pCaller && !bExpected) {
        t.pCaller->tLine.Send(Wire::Ended{t.Reason(Wire::Ended::ServerFault)});
    }
    Tell(Event::Left, nSeat);
    if (!m_bEnding) {
        SendAll(Wire::Notice{Wire::Notice::Left, t.tOwner.sName});
    }
    if (!t.pCaller) {
        Free(nSeat);
    }
}

// With 0 if the last frame wasn't taken: what the player asked for isn't in any.
void HostHalf::Answered(Slot* ptSlot) {
    const uint32_t nNumber = ptSlot->bMissed ? 0 : ptSlot->nLast;
    for (const Ask& tAsk : ptSlot->aAsks) {
        if (ptSlot->pCaller) {
            ptSlot->pCaller->tLine.Send(Wire::Saved{tAsk.nAsk, nNumber});
        }
    }
    ptSlot->aAsks.clear();
}

// ---- saves ----

void HostHalf::StepSaves() {
    const Time tNow = Now();
    if (tNow < m_tLook) {
        return Until(m_tLook);
    }
    const bool bFull = m_tSaves.IsFull();
    if (bFull != m_bFull) {
        m_bFull = bFull;
        SendAll(Wire::Notice{bFull ? Wire::Notice::HostIsFull : Wire::Notice::HostHasSpace, ""});
        if (bFull) {
            Tell(Event::HostIsFull);
        }
        m_tNews.notify_all();
    }
    bool bSoon = false;
    for (int i = 0; i < kMostPlayers; i++) {
        Slot& t = m_aSlots[i];
        if (t.eState != Slot::Plays && t.eState != Slot::Delivers) {
            continue;
        }
        const bool bAll = m_tSaves.AllConfirmed(i);  // first: what StateOf says then is the last word about a leaver
        const SaveInfo tSave = m_tSaves.StateOf(i);
        bSoon |= tSave.nOnDisk < t.nLast && !bFull && tSave.eState != SaveState::TooLarge;
        if (i == 0 && tSave.nOnDisk != m_nSeenOnDisk) {
            m_nSeenOnDisk = tSave.nOnDisk;
            m_nSaved++;
            Tell(Event::Save);
            m_tNews.notify_all();
        }
        // After the older one has been written, else "saved" would be the last the player hears.
        if (tSave.eState == SaveState::TooLarge && t.pCaller && tSave.nWritten >= tSave.nOnDisk && std::exchange(t.nTooLarge, t.nLast) != t.nLast) {
            t.pCaller->tLine.Send(Wire::Notice{Wire::Notice::TooLarge, ""});
        }
        if (i == 0 || !t.pCaller || t.pCaller->eAt != At::Play) {
            continue;
        }
        if (!t.pCaller->tLine.HasPieces()) {
            SendBundle(i);
        }
        if (t.eState != Slot::Delivers) {
            continue;
        }
        if (bAll) {
            t.pCaller->tLine.Send(Wire::AllConfirmed{tSave.nWritten});
            m_nConfirmed += !t.bMissed;
            Close(CallerPtr(t.pCaller));
        } else if (tNow >= t.tDeliverEnd && !m_bEnding) {
            Close(CallerPtr(t.pCaller));
        } else {
            bSoon = true;
        }
    }
    m_tLook = tNow + (bSoon ? milliseconds(kLookForSaves) : milliseconds(kLookSeldom));
    Until(m_tLook);
}

void HostHalf::SendBundle(int nSeat) {
    const Packed t = m_tSaves.ToSend(nSeat);
    if (t.pa) {
        m_aSlots[nSeat].pCaller->tLine.Send(Wire::BundleHead{t.nNumber, (uint32_t)t.pa->size()});
        m_aSlots[nSeat].pCaller->tLine.SendPieces(t.pa);
    }
}

bool HostHalf::SaveWanted() {
    const std::lock_guard<std::mutex> tLock(m_t);
    if (!m_bOpen) {
        return false;
    }
    const Time tNow = Now();
    m_nTurn++;
    bool bOwnAsk = false, bAsk = false;
    std::array<bool, kMostPlayers> aAsks{};
    const auto Ripe = [this](Ask* pt, bool bDrained) {
        if (pt->nDrainedAt == 0 && bDrained) {
            pt->nDrainedAt = m_nTurn;
        }
        return pt->nDrainedAt != 0 && pt->nDrainedAt < m_nTurn;
    };
    const bool bAllDrained = std::all_of(m_aSlots.begin(), m_aSlots.end(), [](const Slot& t) { return t.tServer.IsDrained(); });
    for (Ask& t : m_aAsks) {
        bOwnAsk |= t.nNumber == 0 && !t.bTried && Ripe(&t, bAllDrained);
    }
    for (Slot& t : m_aSlots) {
        if (t.eState == Slot::Plays && t.pFromClient->Now() != Phase::Leaving) {
            for (Ask& tAsk : t.aAsks) {
                const bool bRipe = Ripe(&tAsk, t.tServer.IsDrained());
                bAsk |= bRipe;
                aAsks[&t - m_aSlots.data()] |= bRipe && tAsk.nNumber == 0;
            }
        }
    }
    const bool bRetry = m_bFull || m_bNotTaken;
    if (bRetry && tNow - m_tTried < kDiskFullRetry) {
        return bOwnAsk;
    }
    const bool bSettled = !m_bAnyCommit || tNow - m_tCommit >= kSavesBecomeOne;
    bool bHurry = false;
    for (int i = 0; i < kMostPlayers && !bSettled; i++) {
        if (aAsks[i] && m_aHurried[i] <= tNow + (kHurriedSaves - 1) * kSavesBecomeOne) {
            m_aHurried[i] = std::max(m_aHurried[i], tNow) + kSavesBecomeOne;
            bHurry = true;
        }
    }
    return bHurry || bOwnAsk || bRetry || ((bAsk || m_bReason) && bSettled) || tNow - m_tCommit >= kSaveEvery;
}

// On the server's thread. It asks for no memory, so what Frame has taken is always noted here as well.
uint32_t HostHalf::Commit(std::vector<Taken> aEverybody) {
    std::array<uint32_t, kMostPlayers> aThere{};  // nOrder by seat
    std::array<bool, kMostPlayers> aTaken{};
    {
        const std::lock_guard<std::mutex> tLock(m_t);
        for (const Taken& t : aEverybody) {
            if (t.nSeat >= 0 && t.nSeat < kMostPlayers) {
                aThere[t.nSeat] = m_aSlots[t.nSeat].nOrder;
                aTaken[t.nSeat] = true;
            }
        }
    }
    const uint32_t nNumber = m_tSaves.Frame(std::move(aEverybody));
    {
        const std::lock_guard<std::mutex> tLock(m_t);
        m_tTried = Now();
        m_bNotTaken = nNumber == 0;
        for (int i = 0; i < kMostPlayers; i++) {
            aTaken[i] = aTaken[i] && m_aSlots[i].eState != Slot::Free && m_aSlots[i].nOrder == aThere[i];
            if (aTaken[i]) {
                m_aSlots[i].bMissed = m_bNotTaken;
            }
        }
        if (m_bNotTaken) {
            for (Ask& tAsk : m_aAsks) {
                tAsk.bTried = true;
            }
            return 0;
        }
        m_nFrame = nNumber;
        m_tCommit = m_tTried;
        m_bAnyCommit = true;
        m_bReason = false;
        m_tLook = m_tTried;
        const bool bLast = m_eRest == Rest::Stopped || m_bEnding;  // nothing passes the gate any more
        for (int i = 0; i < kMostPlayers; i++) {
            if (!aTaken[i]) {
                continue;
            }
            Slot& t = m_aSlots[i];
            t.nLast = nNumber;
            for (Ask& tAsk : t.aAsks) {
                if (tAsk.nNumber == 0 && (bLast || (tAsk.nDrainedAt != 0 && tAsk.nDrainedAt < m_nTurn)) && t.pFromClient->Now() != Phase::Leaving) {
                    tAsk.nNumber = nNumber;
                }
            }
        }
        for (Ask& tAsk : m_aAsks) {
            if (tAsk.nNumber == 0 && (bLast || (tAsk.nDrainedAt != 0 && tAsk.nDrainedAt < m_nTurn))) {
                tAsk.nNumber = nNumber;
            }
        }
        m_bAsksDone = true;
    }
    Wake();
    return nNumber;
}

void HostHalf::AnswerAsks() {
    for (Slot& t : m_aSlots) {
        for (auto it = t.aAsks.begin(); it != t.aAsks.end();) {
            if (it->nNumber != 0 && t.pCaller) {
                t.pCaller->tLine.Send(Wire::Saved{it->nAsk, it->nNumber});
                it = t.aAsks.erase(it);
            } else {
                ++it;
            }
        }
    }
}

int HostHalf::AskSave() {
    int nAsk;
    {
        const std::lock_guard<std::mutex> tLock(m_t);
        if (!m_bOpen) {
            return 0;
        }
        nAsk = ++m_nAsks;
    }
    Post([this, nAsk] {
        if (m_aSlots[0].tClient.IsOpen()) {
            ReadClient(0);
        }
        Ask t;
        t.nAsk = (uint32_t)nAsk;
        t.nNumber = (m_bWorldStands || m_bServerStopped) && !m_bNotTaken ? m_nFrame : 0;
        m_aAsks.push_back(t);
        if (m_aAsks.size() > kMostOpenAsks) {
            m_aAsks.erase(m_aAsks.begin());
        }
    });
    return nAsk;
}

SaveState HostHalf::StateOfAsk(int nAsk) {
    if (nAsk <= 0 || nAsk > m_nAsks) {
        return SaveState::None;
    }
    const auto it = std::find_if(m_aAsks.begin(), m_aAsks.end(), [nAsk](const Ask& t) { return t.nAsk == (uint32_t)nAsk; });
    const uint32_t nNumber = it == m_aAsks.end() ? 0 : it->nNumber;
    const SaveInfo t = SaveOf(0);
    if (nNumber != 0 && t.nOnDisk >= nNumber) {
        return t.nWritten >= nNumber ? SaveState::Written : SaveState::OnHost;
    }
    if (nNumber != 0 && t.eState == SaveState::TooLarge) {
        return t.eState;
    }
    if (t.eState == SaveState::WriteFailed || t.eState == SaveState::HostIsFull) {
        return t.eState;
    }
    if (m_bFull) {
        return SaveState::HostIsFull;
    }
    return m_bOver ? SaveState::None : m_bNotTaken && (m_bWorldStands || m_bServerStopped) ? SaveState::WriteFailed : SaveState::Building;
}

SaveState HostHalf::WaitSave(int nAsk, int nMs) {
    std::unique_lock<std::mutex> tLock(m_t);
    m_tNews.wait_for(tLock, milliseconds(nMs), [&] { return StateOfAsk(nAsk) != SaveState::Building; });
    return StateOfAsk(nAsk);
}

// ---- pause ----

void HostHalf::Pause() {
    Post([this] {
        m_bRestAtOpen = !m_bAnswered;
        if (m_bOpen) {
            BeginRest();
        }
    });
}

void HostHalf::BeginRest() {
    if (m_bEnding || m_eRest != Rest::None) {
        return;
    }
    m_eRest = Rest::WaitsForJoin;
    m_tRestStep = Now() + kPauseWaitsForJoin;
    m_tAwayEnd = Now() + kHostAwayTime;
    m_bToldAllSaved = false;
    m_tWorker.Do([] { Device::Hold(Device::Holder::Host, Device::Need::Waiting, (int)seconds(kHostAwayTime).count()); });
}

void HostHalf::Resume() {
    Post([this] {
        m_bRestAtOpen = false;
        if (m_eRest == Rest::None || m_bEnding) {
            return;
        }
        m_eRest = Rest::None;
        m_bWorldStands = false;
        for (Slot& t : m_aSlots) {
            if (t.pFromClient) {
                t.pFromClient->SetPaused(false);
            }
        }
        SendAll(Wire::Back{});
        m_tWorker.Do([] { Device::Hold(Device::Holder::Host, Device::Need::Hosting, 0); });
    });
}

void HostHalf::SendAway() {
    const bool bAll = m_bWorldStands && !m_bNotTaken && std::all_of(m_aSlots.begin(), m_aSlots.end(), [this](const Slot& t) {
        const int i = (int)(&t - m_aSlots.data());
        const SaveInfo tSave = t.nLast ? m_tSaves.StateOf(i) : SaveInfo{};
        return (t.eState != Slot::Plays && t.eState != Slot::Delivers) || (i == 0 ? tSave.nOnDisk : tSave.nWritten) >= t.nLast;
    });
    if (m_bToldAllSaved && bAll) {
        return;
    }
    if (bAll || m_eRest == Rest::WaitsForJoin) {
        m_bToldAllSaved = bAll;
        SendAll(Wire::Away{(uint16_t)std::min<int64_t>(SecondsUntil(m_tAwayEnd, Now()), seconds(kHostAwayTime).count()), bAll});
    }
}

void HostHalf::StepPause() {
    if (m_eRest == Rest::None || m_bEnding) {
        return;
    }
    const Time tNow = Now();
    if (tNow >= m_tAwayEnd) {
        Tell(Event::Ended);
        return EndWorld(Wire::Ended::HostStayedAway);
    }
    Until(m_tAwayEnd);
    if (m_eRest == Rest::WaitsForJoin) {
        const auto IsComing = [](const Slot& t) {
            return t.eState == Slot::Asks || t.eState == Slot::Coming || (t.eState == Slot::Plays && !t.bLeaving && t.pCaller && t.pFromClient->Now() < Phase::Playing);
        };
        if (tNow < m_tRestStep && std::any_of(m_aSlots.begin() + 1, m_aSlots.end(), IsComing)) {
            return Until(m_tRestStep);
        }
        for (const Slot& t : m_aSlots) {
            if (t.pCaller && IsComing(t)) {
                const CallerPtr p = t.pCaller;
                if (t.eState == Slot::Plays) {
                    End(p, Wire::Ended::HostStayedAway);
                } else {
                    Refuse(p, Verdict::HostAway);
                }
            }
        }
        for (Slot& t : m_aSlots) {
            if (t.pFromClient) {
                t.pFromClient->SetPaused(true);
            }
        }
        SendAway();
        m_eRest = Rest::Drains;
        m_tRestStep = tNow + kCloseTime;
    }
    if (m_eRest == Rest::Drains) {
        if (tNow < m_tRestStep && !std::all_of(m_aSlots.begin(), m_aSlots.end(), [](const Slot& t) { return t.tServer.Waiting() == 0; })) {
            return Until(m_tRestStep);
        }
        m_eRest = Rest::Stopped;
    }
    if (m_bWorldStands && !m_bToldAllSaved) {
        SendAway();
        Until(tNow + kLookForKept);
    }
}

// ---- the end ----

void HostHalf::Close(Event eWhy) {
    Post([this, eWhy] {
        if (!m_bAnswered) {
            m_bEnding = true;
        } else if (m_bOpen) {
            EndWorld(eWhy == Event::HostAway ? Wire::Ended::HostStayedAway : Wire::Ended::HostEnded);
        }
    });
}

void HostHalf::EndWorld(Wire::Ended::Why eWhy) {
    if (std::exchange(m_bEnding, true)) {
        return;
    }
    const Time tNow = Now();
    m_tPlayedTo = tNow;
    for (int i = 0; i < kMostPlayers; i++) {
        const bool bWasIn = m_aSlots[i].eState == Slot::Plays || m_aSlots[i].eState == Slot::Delivers;
        m_aLastSeats.push_back(bWasIn ? SeatOf(i) : Seat{});
        m_aLastSeats.back().nSeat = i;
    }
    m_eRest = Rest::None;
    m_bWorldStands = false;
    m_tListen.Close();
    m_tWorker.Do([this] {
        m_tAnswerer.Stop();
        Device::Hold(Device::Holder::Host, Device::Need::Ending, 0);
    });
    for (Slot& t : m_aSlots) {
        if (t.pFromClient) {
            t.pFromClient->SetPaused(true);
        }
        m_nToConfirm += t.pCaller && (t.eState == Slot::Plays || t.eState == Slot::Delivers);
    }
    m_nConfirmed = 0;
    SendAll(Wire::Ended{eWhy});
    for (const CallerPtr& p : std::vector<CallerPtr>(m_aCallers)) {
        if (!p->bBusy && p->nSeat > 0 && p->eAt != At::Play) {
            Refuse(p, Verdict::HostAway);
        }
        p->bStale = true;
    }
    m_bServerStopped |= !m_bServerRuns;
    m_tEndLimit = tNow + kServerStops;
    Until(tNow);
}

void HostHalf::StepClosing() {
    if (!m_bEnding || m_bFinishing) {
        return;
    }
    const Time tNow = Now();
    if (!m_bLastSaves && !m_bServerStopped && tNow < m_tEndLimit && !m_bDontWait) {
        return Until(m_tEndLimit);
    }
    if (!std::exchange(m_bLastSaves, true)) {
        for (int i = 0; i < kMostPlayers; i++) {
            if (m_aSlots[i].eState == Slot::Plays) {
                m_aSlots[i].bLeaving = true;
                OnServerEnded(i);
            }
        }
        m_tEndLimit = tNow + kEndWaitsForSaves;
        m_tLook = tNow;
        return Until(tNow);
    }
    const bool bGuests = std::any_of(m_aSlots.begin() + 1, m_aSlots.end(), [](const Slot& t) { return t.pCaller != nullptr; });
    if ((bGuests || !m_tSaves.AllConfirmed(0)) && tNow < m_tEndLimit && !m_bDontWait) {
        return Until(std::min(m_tEndLimit, tNow + kLookForKept));
    }
    Finish();
}

void HostHalf::Finish() {
    if (m_bFinishing) {
        return;
    }
    for (int i = 0; i < kMostPlayers; i++) {
        m_aLastSaves[i] = m_tSaves.StateOf(i);
    }
    m_tLastSaves = Now();
    m_bFinishing = true;
    m_tListen.Close();
    for (const Arrival& t : m_aArrivals) {
        Socket(t.nSocket).Close();
    }
    m_aArrivals.clear();
    for (const CallerPtr& p : std::vector<CallerPtr>(m_aCallers)) {
        if (!p->bBusy && p->eAt != At::Closing && p->eAt != At::Gone) {
            Close(p);
        }
    }
    m_tWorker.Do([this] {
        m_tAnswerer.Stop();
        m_tSaves.End();
        Device::Hold(Device::Holder::Host, Device::Need::None, 0);
        Post([this] {
            m_bOver = true;
            m_bOpen = false;
            m_tNews.notify_all();
        });
    });
}

void HostHalf::Tell(Event eEvent, int nSeat) {
    m_aEvents.push_back({eEvent, nSeat});
    if (m_aEvents.size() > kMostEvents) {
        m_aEvents.pop_front();
    }
}

// ---- what others ask and say ----

bool HostHalf::Opened(Verdict* peVerdict, std::string* psWhy) {
    const std::lock_guard<std::mutex> tLock(m_t);
    if (m_bAnswered) {
        *peVerdict = m_eOpened;
        *psWhy = m_sWhy;
    }
    return m_bAnswered;
}
bool HostHalf::IsOpen() {
    const std::lock_guard<std::mutex> tLock(m_t);
    return m_bOpen;
}
bool HostHalf::IsOver() {
    const std::lock_guard<std::mutex> tLock(m_t);
    return m_bOver;
}
int HostHalf::TakeClientSocket() {
    const std::lock_guard<std::mutex> tLock(m_t);
    return m_tOwnClient.Release();
}
void HostHalf::ClientFault() {
    Post([this] {
        m_aSlots[0].tClient.Close();
        if (m_aSlots[0].eState == Slot::Plays) {
            BeginLeave(0);
        }
    });
}

Shown HostHalf::Show() {
    const std::lock_guard<std::mutex> tLock(m_t);
    Shown t;
    t.sPin = m_bPin ? m_tPins.Pin() : "";
    const in_addr tAddress{htonl(m_tGame.nAddress)};
    char sz[INET_ADDRSTRLEN] = "";
    inet_ntop(AF_INET, &tAddress, sz, sizeof sz);
    t.sAddress = sz;
    t.nPort = m_tGame.nPort;
    t.bClosed = m_bClosed;
    t.bFull = m_bOpen && FreeSlot() < 0;
    t.bAddressOnly = m_bAddressOnly;
    t.nAwayLeft = m_eRest == Rest::None ? 0 : SecondsUntil(m_tAwayEnd, Now());
    return t;
}

SaveInfo HostHalf::SaveOf(int nSeat) {
    if (!m_bFinishing) {
        return m_tSaves.StateOf(nSeat);
    }
    SaveInfo t = m_aLastSaves[nSeat];
    t.nSecondsAgo += (int)std::chrono::duration_cast<seconds>(Now() - m_tLastSaves).count();
    return t;
}

Seat HostHalf::SeatOf(int nSeat) {
    const Slot& t = m_aSlots[nSeat];
    Seat tSeat;
    tSeat.nSeat = nSeat;
    if (t.eState == Slot::Free) {
        return tSeat;
    }
    tSeat.sName = t.tOwner.sName;
    tSeat.nClass = (uint8_t)t.tOwner.nClass;
    tSeat.nLevel = t.nLevel;
    const bool bPlays = t.eState == Slot::Plays && t.pFromClient->Now() >= Phase::Playing;
    tSeat.eState = nSeat == 0 ? Seat::You : t.eState == Slot::Asks ? Seat::Asks : t.Leaves() ? Seat::Leaving : t.bAway ? Seat::Away
                   : !bPlays ? Seat::Joining : t.bWeak ? Seat::Weak : Seat::Playing;
    tSeat.nSecondsLeft = t.eState == Slot::Asks ? SecondsUntil(t.pCaller->tEnd, Now()) : 0;
    tSeat.nAsk = t.eState == Slot::Asks ? t.nOrder : 0;
    tSeat.tSave = t.eState == Slot::Plays || t.eState == Slot::Delivers ? SaveOf(nSeat) : SaveInfo{};
    return tSeat;
}

std::vector<Seat> HostHalf::Seats() {
    const std::lock_guard<std::mutex> tLock(m_t);
    std::vector<Seat> a = m_aLastSeats;
    for (Seat& t : a) {
        t.tSave = t.eState == Seat::Free ? SaveInfo{} : SaveOf(t.nSeat);
    }
    for (int i = (int)a.size(); i < kMostPlayers; i++) {
        a.push_back(SeatOf(i));
    }
    return a;
}

bool HostHalf::Next(Event* peEvent, int* pnSeat) {
    const std::lock_guard<std::mutex> tLock(m_t);
    if (m_aEvents.empty()) {
        return false;
    }
    *peEvent = m_aEvents.front().first;
    *pnSeat = m_aEvents.front().second;
    m_aEvents.pop_front();
    return true;
}

void HostHalf::Admit(int nSeat, bool bYes, uint32_t nAsk) {
    Post([this, nSeat, bYes, nAsk] {
        if (nSeat <= 0 || nSeat >= kMostPlayers || m_aSlots[nSeat].eState != Slot::Asks || (nAsk != 0 && nAsk != m_aSlots[nSeat].nOrder)) {
            return;
        }
        const CallerPtr p = m_aSlots[nSeat].pCaller;
        if (bYes) {
            return Welcome(p);
        }
        KeepAway(p->tLine.Address());
        Refuse(p, Verdict::HostSaidNo);
    });
}

void HostHalf::NewPin() {
    Post([this] { ChangePin(); });
}

void HostHalf::Remove(int nSeat) {
    Post([this, nSeat] {
        if (nSeat <= 0 || nSeat >= kMostPlayers || m_aSlots[nSeat].eState == Slot::Free) {
            return;
        }
        const Owner tOwner = m_aSlots[nSeat].tOwner;
        ForgetEntries(tOwner);
        ChangePin();
        for (const CallerPtr& p : m_aCallers) {
            if (p->eAt == At::Waits && IsSame(p->tOwner, tOwner)) {
                Refuse(p, Verdict::Removed);
            }
        }
        if (const CallerPtr p = m_aSlots[nSeat].pCaller) {
            if (p->eAt == At::Play) {
                End(p, Wire::Ended::Removed);
            } else {
                Refuse(p, Verdict::Removed);
            }
        }
        Tell(Event::Removed, nSeat);
    });
}

void HostHalf::SetClosed(bool bClosed) {
    Post([this, bClosed] {
        if (std::exchange(m_bClosed, bClosed) == bClosed) {
            return;
        }
        if (!bClosed) {
            return ChangePin();
        }
        for (const Slot& t : m_aSlots) {
            if (t.eState == Slot::Asks) {
                Refuse(CallerPtr(t.pCaller), Verdict::Closed);
            }
        }
    });
}

bool HostHalf::IsClosing(int* pnSaved, int* pnAll) {
    const std::lock_guard<std::mutex> tLock(m_t);
    *pnSaved = m_nConfirmed;
    *pnAll = m_nToConfirm;
    return m_bEnding && m_bOpen;
}
void HostHalf::DontWait() {
    Post([this] { m_bDontWait = true; });
}

Arrival HostHalf::TakeArrival() {
    const std::lock_guard<std::mutex> tLock(m_t);
    if (m_aArrivals.empty() || !m_bOpen) {
        return {};
    }
    m_bServerRuns = true;
    Arrival t = std::move(m_aArrivals.front());
    m_aArrivals.pop_front();
    return t;
}
World HostHalf::Wanted() {
    const std::lock_guard<std::mutex> tLock(m_t);
    return m_bEnding ? World::End : m_eRest == Rest::Stopped ? World::Stop : World::Runs;
}
void HostHalf::HasStopped() {
    Post([this] {
        m_bWorldStands = m_eRest == Rest::Stopped;
        m_bServerStopped |= m_bEnding;
        for (Ask& t : m_aAsks) {
            t.nNumber = t.nNumber || m_bNotTaken ? t.nNumber : m_nFrame;
        }
        m_tNews.notify_all();
    });
}
void HostHalf::CantLoad(int nSeat) {
    Post([this, nSeat] {
        if (nSeat > 0 && nSeat < kMostPlayers) {
            m_aSlots[nSeat].bCantLoad = true;
        }
    });
}

void HostHalf::Fault(int nSeat, const char* szRule) {
    fprintf(stderr, "Win32Posix: a player is removed: %s\n", szRule);
    if (nSeat < 0 || nSeat >= kMostPlayers) {
        return;
    }
    uint32_t nOrder;
    {
        const std::lock_guard<std::mutex> tLock(m_t);
        const Slot& t = m_aSlots[nSeat];
        const bool bNew = std::any_of(m_aArrivals.begin(), m_aArrivals.end(), [nSeat](const Arrival& a) { return a.nSeat == nSeat; });
        if (bNew || (t.eState != Slot::Plays && t.eState != Slot::Delivers)) {
            return;  // the server can't mean whoever has the seat now
        }
        nOrder = t.nOrder;
    }
    Post([this, nSeat, nOrder] {
        if (m_aSlots[nSeat].nOrder != nOrder) {
            return;
        }
        if (nSeat == 0 && m_aSlots[0].eState == Slot::Plays) {
            m_aSlots[0].tClient.Close();
            BeginLeave(0);
        } else if (nSeat > 0 && m_aSlots[nSeat].pCaller) {
            End(CallerPtr(m_aSlots[nSeat].pCaller), m_aSlots[nSeat].Reason(Wire::Ended::BadMessage));
        }
    });
}

void HostHalf::AddFacts(Facts* pt) {
    const std::lock_guard<std::mutex> tLock(m_t);
    pt->bHost = true;
    pt->bHotspot = m_bHotspot;
    pt->bByAddress = m_bAddressOnly;
    pt->aAppVersions.assign(m_aVersions.begin(), m_aVersions.end());
    pt->nPlayers = m_nMostPlayers;
    pt->nMinutes = m_tOpened == Time{} ? 0 : (int)std::chrono::duration_cast<minutes>((m_bEnding ? m_tPlayedTo : Now()) - m_tOpened).count();
    pt->nDelayMs = m_nDelay;
    pt->nWorstMs = m_nWorst;
    pt->nSaved = m_nSaved;
    pt->nFailed = m_nFailed;
    pt->nLost = m_nLost;
    pt->nCameBack = m_nCameBack;
    pt->nNotBack = m_nLost - m_nCameBack;
}

// ---- Collect ----

bool HostHalf::OnCollect(const CallerPtr& p) {
    const Bytes& a = p->tLine.Content();
    if (p->eAt == At::CollectAsk && p->tLine.Is() == Kind::CollectAsk) {
        Wire::CollectAsk t;
        const Reading eReading = Wire::Read(a.data(), a.size(), &t);
        if (eReading == Reading::Broken || t.nCollect != kCollect) {
            return false;
        }
        if (eReading == Reading::Newer) {
            AnswerCollect(p, Wire::CollectAnswer::Later);
            return true;
        }
        const Id aId = p->tLine.Channel().SecretId();
        for (const CallerPtr& pOther : std::vector<CallerPtr>(m_aCallers)) {
            const bool bPlays = pOther->eAt == At::Play && pOther->tCollect.aId == aId;
            const bool bCollects = pOther != p && (pOther->eAt == At::CollectLook || pOther->eAt == At::CollectDone) && !pOther->bBusy &&
                                   pOther->tLine.Channel().SecretId() == aId;
            if (bPlays || bCollects) {
                Drop(pOther);
            }
        }
        p->nWritten = t.nWritten;
        p->eAt = At::CollectLook;
        p->tLook = Now() + kLookForKeptFor;
        p->tEnd = p->tLook + kCloseTime;
        LookForKept(p);
        return true;
    }
    if (p->eAt == At::CollectDone && p->tLine.Is() == Kind::CollectDone) {
        Wire::CollectDone t;
        if (Wire::Read(a.data(), a.size(), &t) != Reading::Good || t.eWhat == Wire::CollectDone::Kept) {
            Close(p);
            return true;
        }
        p->nWritten = std::min(t.nUpTo, p->nGiven);
        m_tSaves.KeptDone(p->tLine.Channel().SecretId(), p->nWritten, t.eWhat == Wire::CollectDone::Dropped);
        p->bDone = true;
        p->eAt = At::CollectLook;
        p->tLook = Now() + kLookForKeptFor;
        p->tEnd = p->tLook + kCloseTime;
        LookForKept(p);
        return true;
    }
    return false;
}

void HostHalf::LookForKept(const CallerPtr& p) {
    Packed tPacked;
    switch (m_tSaves.Kept(p->tLine.Channel().SecretId(), p->nWritten, &tPacked)) {
        case Keeps::Nothing: return AnswerCollect(p, Wire::CollectAnswer::Nothing);
        case Keeps::Bundle:
            if (!p->bDone) {
                return AnswerCollect(p, Wire::CollectAnswer::Bundle, tPacked);
            }
            [[fallthrough]];
        case Keeps::Later:
            if (Now() >= p->tLook) {
                return AnswerCollect(p, Wire::CollectAnswer::Later);
            }
            Until(Now() + kLookForKept);
    }
}

void HostHalf::AnswerCollect(const CallerPtr& p, Wire::CollectAnswer::Has eHas, const Packed& tPacked) {
    if (eHas != Wire::CollectAnswer::Bundle) {
        p->tLine.Send(Wire::CollectAnswer{eHas, m_nHosting, 0});
        return Close(p);
    }
    p->nGiven = tPacked.nNumber;
    p->tLine.Send(Wire::CollectAnswer{Wire::CollectAnswer::Bundle, m_nHosting, (uint32_t)tPacked.pa->size()});
    p->tLine.SendPieces(tPacked.pa);
    p->eAt = At::CollectDone;
    p->tEnd = Now() + kCollectTime;
}

}  // namespace Win32Posix::Wifi::Half

#endif
