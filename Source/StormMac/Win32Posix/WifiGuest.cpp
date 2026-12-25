// Wi-Fi play: the guest's half of the gate (WifiGuest.h).
#if 0  // the build looks for this include and then leaves d2_platform.h out (_reads_host in cmake/linux-modern.cmake)
#include "Source/StormMac/Win32Posix/Win32PosixHost.h"
#endif
#if D2_WIFI_PLAY

#include "Source/StormMac/Win32Posix/WifiGuest.h"

#include <errno.h>
#include <netinet/in.h>
#include <poll.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>

#include <algorithm>
#include <utility>

namespace Win32Posix::Wifi::Half {

namespace {

constexpr size_t kReadAtOnce = 0x4000;
static_assert(kReadAtOnce <= 0x4000);  // one TLS record: the most that the streams' Take may be given
constexpr seconds kCloseTime{2};
constexpr seconds kNoteTime{3};  // after leaving, for the word that nothing is kept any more
constexpr seconds kSeatTime{75};  // the upload and the host's check
constexpr seconds kCollectTime{75};
// On the worker, after a save was written.
Loss LossIn(GuestSaves& tSaves) { return tSaves.LastLoss(); }

constexpr size_t kLeastSave = 0x14F;
constexpr const char* kUnconfirmed = "The other phone has not confirmed it yet, so the note about it stays.";
constexpr const char* kCut = "The connection to the other phone broke off.";

using Tls::Channel;
using Wire::Door;
using Wire::Kind;

uint32_t Ms(Time t) { return (uint32_t)std::chrono::duration_cast<milliseconds>(t.time_since_epoch()).count(); }

uint32_t U32(const Bytes& a, size_t n) { return (uint32_t)a[n] | (uint32_t)a[n + 1] << 8 | (uint32_t)a[n + 2] << 16 | (uint32_t)a[n + 3] << 24; }

bool IsPlayMessage(uint8_t n) { return n < 0x66; }

// Walking, skills, words, the belt and the ping can't touch the stash. What isn't sure waits for its note, as does all that comes after it.
bool NeedsNoNote(const Bytes& a) {
    return !a.empty() && ((a[0] >= 0x01 && a[0] <= 0x11) || a[0] == 0x14 || a[0] == 0x15 || a[0] == 0x26 || a[0] == 0x3C || a[0] == 0x6D);
}

}  // namespace

GuestHalf::GuestHalf(Wish tWish, std::function<Time()> fnNow) : Loop(std::move(fnNow)), m_tWish(std::move(tWish)) {
    Start();
    m_tWorker.Do([this] { PrepareJob(); });
}

GuestHalf::~GuestHalf() { Stop(); }

// ---- before the connection ----

void GuestHalf::PrepareJob() {
    if (m_tWish.pBefore) {
        m_tWish.pBefore->WaitOver();
        m_tWish.pBefore.reset();
    }
    const std::vector<Interface> aInterfaces = Device::Interfaces();
    const auto it = std::find_if(aInterfaces.begin(), aInterfaces.end(), [this](const Interface& t) { return ((t.nAddress ^ m_tWish.tGame.nAddress) & t.nMask) == 0; });
    if (it == aInterfaces.end()) {
        return Post([this, bNone = aInterfaces.empty()] { Refused(bNone ? Verdict::NoWifi : Verdict::NotLocal); });
    }
    {
        const std::lock_guard<std::mutex> tLock(m_t);
        m_tInterface = *it;
    }
    if (m_tWish.bCollect) {
        std::string sNoteWhy;
        if (!m_tSaves.Open(m_tWish.nNote, &m_tCollect, &m_nWritten, &m_tCharacterNow, &m_tStashNow, &sNoteWhy)) {
            return Post([this, sNoteWhy] { Failed(sNoteWhy.empty() ? "This phone can't read its note about that game." : sNoteWhy); });
        }
        return Post([this] { Connect(); });
    }
    Bundle tZero;
    Verdict eVerdict = Verdict::Failed;
    std::string sWhy;
    if (!m_tSaves.Begin(m_tWish.sCharacter, m_tWish.bStash, &tZero, &eVerdict, &sWhy)) {
        return Post([this, eVerdict, sWhy] { Refused(eVerdict, sWhy); });
    }
    const auto pPacked = std::make_shared<Bytes>();
    if (tZero.aCharacter.size() < kLeastSave || !Pack(&tZero, pPacked.get())) {
        return Post([this] { Refused(Verdict::BadSave); });
    }
    const Bytes& a = tZero.aCharacter;
    m_tHello.nRules = m_tWish.tOwn.nRules;
    m_tHello.sPatchSha = m_tWish.tOwn.sPatchSha;
    m_tHello.sAppVersion = m_tWish.tOwn.sAppVersion;
    m_tHello.tData = m_tWish.tOwn.tData;
    m_tHello.sName.assign((const char*)a.data() + 0x14, strnlen((const char*)a.data() + 0x14, kMostCharacterName));
    m_tHello.nStatus = U32(a, 0x24);
    m_tHello.nClass = a[0x28];
    m_tHello.nLevel = a[0x2B];
    m_tHello.nMade = U32(a, 0x2C);
    m_tHello.bStash = tZero.eStash == StashKind::Whole;
    m_pZero = pPacked;
    Post([this] { Connect(); });
}

void GuestHalf::Connect() {
    if (m_eAt == At::Over) {
        return;
    }
    m_tConnecting = Socket(socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0));
    if (!m_tConnecting.IsOpen() || !Device::Bind(m_tConnecting.Get(), m_tInterface)) {
        return Failed(strerror(errno));
    }
    sockaddr_in t{};
    t.sin_family = AF_INET;
    t.sin_addr.s_addr = htonl(m_tWish.tGame.nAddress);
    t.sin_port = htons(m_tWish.tGame.nPort);
    if (connect(m_tConnecting.Get(), (const sockaddr*)&t, sizeof t) != 0 && errno != EINPROGRESS) {
        return Refused(Verdict::Silent);
    }
    m_eAt = At::Connects;
    m_tEnd = Now() + kAddressSilentAfter;
    m_bCanWrite = false;
}

void GuestHalf::OnConnected() {
    int nError = 0;
    socklen_t n = sizeof nError;
    if (getsockopt(m_tConnecting.Get(), SOL_SOCKET, SO_ERROR, &nError, &n) != 0 || nError != 0) {
        return Refused(Verdict::Silent);
    }
    m_pLine = std::make_unique<Line>(std::move(m_tConnecting), m_tWish.tGame.nAddress, Wire::Side::Host, Now());
    Wire::Plain t;
    t.eCase = m_tWish.bCollect ? Wire::Case::Collect : m_tWish.eEntry == Entry::Pin ? Wire::Case::Pin : m_tWish.eEntry == Entry::Again ? Wire::Case::Again : Wire::Case::HostAsks;
    if (!m_pLine->SendPlain(t)) {
        return Failed(kCut);
    }
    m_eAt = At::Plain;
    m_tEnd = Now() + kHandshakeTime;
}

void GuestHalf::OnPlain() {
    Wire::Plain t;
    const int n = m_pLine->ReadPlain(&t);
    if (n < 0) {
        return Failed("The other phone is busy with other connections. Try again in a moment.");
    }
    if (n == 0) {
        return;
    }
    const bool bPin = !m_tWish.bCollect && m_tWish.eEntry == Entry::Pin;
    switch (t.eAnswer) {
        case Door::GoOn: break;
        case Door::OtherProtocol: return Refused(t.nProtocol > kProtocol ? Verdict::OldGuest : Verdict::OldHost);
        case Door::OtherCollect: {
            m_tWorker.Do([this] { m_tSaves.KeepLonger(m_tWish.nNote); });
            Collected tCollected;
            tCollected.eWhat = Collected::OtherVersion;
            return Collects(tCollected);
        }
        case Door::EightDigits:
            if (bPin && m_tWish.sPin.size() == kLongPinDigits && !std::exchange(m_bTriedTwice, true)) {
                m_pLine.reset();  // nothing of the PIN was tried
                return Connect();
            }
            return Refused(Verdict::EightDigits);
        case Door::TooManyPins: return Refused(Verdict::TooManyPins);
        case Door::Wait: return Refused(Verdict::WaitAMinute);
        case Door::Full: return Refused(Verdict::Full);
        case Door::Closed: return Refused(Verdict::Closed);
        case Door::HostAway: return Refused(Verdict::HostAway);
        default: return Failed("The other phone lets players in another way now. Look for the game again.");
    }
    Tls::GuestSide tSide;
    tSide.eEntry = m_tWish.bCollect ? Tls::Entry::Collect : bPin ? Tls::Entry::Pin : m_tWish.eEntry == Entry::Again ? Tls::Entry::Again : Tls::Entry::HostAsks;
    if ((uint8_t)t.eCase != (uint8_t)tSide.eEntry) {
        return Failed("The other phone's answer makes no sense.");
    }
    tSide.sPin = m_tWish.sPin;
    Tls::Wipe(&m_tWish.sPin);
    tSide.secret = m_tWish.bCollect ? m_tCollect : m_tWish.tEntry;
    if (!m_pLine->Begin(std::move(tSide), {})) {
        return bPin ? Refused(Verdict::WrongPin) : Failed("The connection can't be encrypted.");
    }
    m_eAt = At::Shake;
    m_tEnd = Now() + kHandshakeTime;
    Shake();
}

void GuestHalf::Shake() {
    m_bBusy = true;
    m_bReadable = m_bWantWrite = m_bCanWrite = false;
    m_tShaker.Do([this] {
        Channel::Step eStep;
        do {
            eStep = m_pLine->Channel().Handshake();
        } while (eStep == Channel::Step::More);
        Post([this, eStep] {
            m_bBusy = false;
            OnShaken(eStep);
        });
    });
}

void GuestHalf::OnShaken(Channel::Step eStep) {
    if (m_eAt != At::Shake || eStep == Channel::Step::WantRead) {
        return;
    }
    if (eStep == Channel::Step::WantWrite) {
        m_bWantWrite = true;
        return;
    }
    if (eStep == Channel::Step::Done) {
        return OnIn();
    }
    switch (m_pLine->Channel().Why()) {
        case Tls::Fault::WrongPin: return Refused(Verdict::WrongPin);
        case Tls::Fault::TooManyPins: return Refused(Verdict::TooManyPins);
        case Tls::Fault::UnknownSecret: {
            if (!m_tWish.bCollect) {
                return Refused(Verdict::Removed);
            }
            Collected t;
            t.eWhat = Collected::Unknown;
            return Collects(t);
        }
        default: return Failed(kCut);
    }
}

void GuestHalf::OnIn() {
    m_bReadable = true;
    const Time tNow = Now();
    m_pLine->SetHeard(tNow);
    if (m_tWish.bCollect) {
        m_pLine->SetStage(Wire::Stage::Collect);
        Wire::CollectAsk t;
        t.nWritten = m_nWritten;
        t.tCharacter = m_tCharacterNow;
        t.tStash = m_tStashNow;
        m_pLine->Send(t);
        m_eAt = At::CollectAnswer;
        m_tEnd = tNow + kHandshakeTime;
        return;
    }
    m_pLine->Send(m_tHello);
    m_eAt = At::Answer;
    m_tEnd = tNow + (m_tWish.eEntry == Entry::HostAsks ? kAskTime + kHandshakeTime : kHandshakeTime);
}

// ---- the loop ----

void GuestHalf::Watched(std::vector<Watch>* pa) {
    const Time tNow = Now();
    if (m_eAt == At::Connects) {
        pa->push_back({m_tConnecting.Get(), POLLOUT, [this](short) { m_bCanWrite = true; }});
    }
    if (m_pLine && !m_bBusy) {
        if (m_bReadable && !IsFull()) {
            Until(tNow);
        }
        const bool bRead = !m_bReadable && !m_bWantWrite && (m_eAt != At::Closing || m_bSaid);
        if (const short nEvents = (short)(m_pLine->Wants(bRead) | (m_bWantWrite ? POLLOUT : 0))) {
            pa->push_back({m_pLine->Get(), nEvents, [this](short n) {
                               m_bReadable |= (n & (POLLIN | POLLHUP | POLLERR)) != 0;
                               m_bCanWrite |= (n & POLLOUT) != 0;
                           }});
        }
    }
    if (m_tClient.IsOpen() && m_pLine) {
        const bool bRead = m_nOutgoing + m_pLine->Waiting() < kMostQueued;
        if (m_bClientReadable && bRead) {
            Until(tNow);
        }
        if (const short nEvents = m_tClient.Wants(!m_bClientReadable && bRead)) {
            pa->push_back({m_tClient.Get(), nEvents, [this](short n) { m_bClientReadable |= (n & (POLLIN | POLLHUP | POLLERR)) != 0; }});
        }
    }
}

void GuestHalf::Step() {
    if (m_bBusy || m_eAt == At::Over) {
        return;
    }
    const Time tNow = Now();
    if (m_eAt == At::Closing) {
        m_bReadable = false;
        if (!m_bSaid && (!m_pLine->Flush() || m_pLine->IsIdle())) {
            m_pLine->EndSending();
            m_bSaid = true;
            m_tEnd = tNow + kReadAfterFailure;
        }
        if ((m_bSaid && !m_pLine->Drain()) || tNow >= m_tEnd) {
            return Gone();
        }
        return Until(m_tEnd);
    }
    StepLeaving();
    if (m_eAt == At::Closing || m_eAt == At::Over) {
        return;
    }
    if (m_eAt != At::Prepares && m_eAt != At::Notes && m_eAt != At::Play && m_eAt != At::Weighs && m_eAt != At::Asks && m_eAt != At::Decides) {
        if (tNow >= m_tEnd) {
            return m_eAt == At::Connects ? Refused(Verdict::Silent) : m_eAt == At::Answer && m_tWish.eEntry == Entry::HostAsks ? Refused(Verdict::HostSaidNo) : Failed(kCut);
        }
        Until(m_tEnd);
    }
    if (m_eAt == At::Connects) {
        if (std::exchange(m_bCanWrite, false)) {
            OnConnected();
            Until(tNow);
        }
        return;
    }
    if (!m_pLine) {
        return;
    }
    if (m_eAt == At::Plain) {
        if (std::exchange(m_bReadable, false)) {
            OnPlain();
        }
        return;
    }
    if (m_eAt == At::Shake) {
        if (m_bReadable || std::exchange(m_bCanWrite, false)) {
            Shake();
        }
        return;
    }
    if (m_bReadable) {
        ReadLine();
    }
    if (m_pLine) {
        StepPipe();
    }
    if (m_pLine) {
        StepAlive();
    }
    if (m_pLine && m_eAt != At::Closing && !m_pLine->Flush()) {
        Gone();
    }
}

void GuestHalf::StepAlive() {
    if (m_tWish.bCollect || m_eAt == At::Closing) {
        return;
    }
    const Time tNow = Now();
    if (tNow >= m_tNextAlive) {
        m_tNextAlive = tNow + kAliveEvery;
        m_pLine->Send(Wire::Alive{Ms(tNow), m_nTheirs, m_bTheirs ? Ms(tNow) - Ms(m_tTheirs) : 0, m_bTheirs});
    }
    Until(m_tNextAlive);
    const auto tSilent = tNow - m_pLine->Heard();
    if (tSilent >= kLostAfter) {
        return Gone();
    }
    Until(m_pLine->Heard() + (tSilent >= kWeakAfter ? kLostAfter : kWeakAfter));
    const bool bWeak = tSilent >= kWeakAfter;
    if (bWeak && !m_bWeak && m_eAt == At::Play) {
        Tell(Event::Weak);
    }
    m_bWeak = bWeak;
}

void GuestHalf::ReadLine() {
    size_t nBudget = kReadAtOnce;
    while (m_pLine && !m_bBusy && m_eAt != At::Closing && m_eAt != At::Over) {
        if (IsFull()) {
            m_pLine->SetHeard(Now());
            return;
        }
        switch (m_pLine->Next(&nBudget, Now())) {
            case Line::Got::Nothing: m_bReadable = false; return;
            case Line::Got::More: return;
            case Line::Got::Over: return Gone();
            case Line::Got::Broken: break;
            case Line::Got::Frame:
                if (OnFrame()) {
                    continue;
                }
                break;
        }
        if (m_eAt == At::Play) {
            m_pLine->Send(Wire::Ended{Wire::Ended::BadMessage});
            Over(Event::Lost);
            return Close();
        }
        return Failed("The other phone's answer makes no sense.");
    }
}

bool GuestHalf::OnFrame() {
    const Bytes& a = m_pLine->Content();
    const Kind eKind = m_pLine->Is();
    if (m_tWish.bCollect) {
        return OnCollectFrame();
    }
    if (eKind == Kind::Alive) {
        Wire::Alive t;
        if (!Wire::Read(a.data(), a.size(), &t)) {
            return false;
        }
        const Time tNow = Now();
        m_nTheirs = t.nMine;
        m_tTheirs = tNow;
        m_bTheirs = true;
        if (t.bYours) {
            m_nDelay = (int)std::min<uint32_t>(Ms(tNow) - t.nYours - t.nHeld, 60000);
            m_nWorst = std::max(m_nWorst, m_nDelay);
        }
        return true;
    }
    if (eKind == Kind::Ended) {
        Wire::Ended t;
        if (!Wire::Read(a.data(), a.size(), &t)) {
            return false;
        }
        if (m_eAt != At::Play) {
            Refused(t.eWhy == Wire::Ended::Removed ? Verdict::Removed : Verdict::Closed);
            return true;
        }
        const bool bCantLoad = t.eWhy == Wire::Ended::CantLoad && m_nComing == 0;  // with a save they were in the game
        m_bPlayed &= !bCantLoad && (t.eWhy != Wire::Ended::ServerFault || m_bAnyEngine);
        const bool bEnded = t.eWhy == Wire::Ended::HostEnded || t.eWhy == Wire::Ended::HostStayedAway || t.eWhy == Wire::Ended::Leaves;
        Over(bEnded ? Event::Ended : bCantLoad ? Event::CantLoad : t.eWhy == Wire::Ended::Removed ? Event::Removed : Event::Lost);
        return true;
    }
    switch (m_eAt) {
        case At::Answer:
        case At::Seat: {
            if (eKind == Kind::Answer) {
                return OnAnswer(a);
            }
            Wire::SeatGiven t;
            if (m_eAt != At::Seat || eKind != Kind::Seat || !Wire::Read(a.data(), a.size(), &t)) {
                return false;
            }
            m_eAt = At::Notes;
            m_tWorker.Do([this, t, tGame = m_tGame] {
                const bool bOk = m_tSaves.MakeNote(tGame, t.nHosting, t.nSeat, t.tCollect);
                m_bNoted = bOk;
                Post([this, bOk, tEntry = t.tEntry] {
                    m_tEntry = tEntry;
                    OnNoted(bOk);
                });
            });
            return true;
        }
        case At::Play: return OnPlay();
        default: return false;
    }
}

// What the search has said was open to everybody on the Wi-Fi; only this is the host's word.
Verdict GuestHalf::JudgeGame(const Game& t, std::string* psWhy) const {
    const Game &tOwn = m_tWish.tOwn, &tChosen = m_tWish.tGame;
    if (t.nProtocol != kProtocol || t.nRules != tOwn.nRules) {
        const bool bNewer = t.nProtocol != kProtocol ? t.nProtocol > kProtocol : t.nRules > tOwn.nRules;
        return bNewer ? Verdict::OldGuest : Verdict::OldHost;
    }
    if (t.sPatchSha != tOwn.sPatchSha) {
        return t.sGame == tOwn.sGame ? Verdict::OtherData : Verdict::OtherGame;
    }
    if (t.tData != tOwn.tData) {
        return Verdict::OtherData;
    }
    const bool bSameSession = tChosen.nSession == 0 || t.nSession == tChosen.nSession;
    if (!bSameSession || t.nDifficulty != tChosen.nDifficulty || t.bExpansion != tChosen.bExpansion || t.bHardcore != tChosen.bHardcore) {
        *psWhy = "The other phone has another game open now. Look for the game again.";
        return Verdict::Failed;
    }
    return Verdict::Welcome;
}

bool GuestHalf::OnAnswer(const Bytes& a) {
    Wire::Answer t;
    if (!Wire::Read(a.data(), a.size(), &t) || (m_eAt == At::Seat && t.eVerdict == Verdict::Welcome)) {
        return false;
    }
    if (t.eVerdict != Verdict::Welcome) {
        const bool bSameName = t.eVerdict == Verdict::OtherGame && t.tGame.sGame == m_tWish.tOwn.sGame;
        Refused(bSameName ? Verdict::OtherData : t.eVerdict);
        return true;
    }
    std::string sWhy;
    const Verdict eGame = JudgeGame(t.tGame, &sWhy);
    if (eGame != Verdict::Welcome) {
        Refused(eGame, sWhy);
        return true;
    }
    m_tGame = t.tGame;
    m_tGame.nAddress = m_tWish.tGame.nAddress;
    m_pLine->SetStage(Wire::Stage::Upload);
    m_pLine->Send(Wire::BundleHead{0, (uint32_t)m_pZero->size()});
    m_pLine->SendPieces(std::exchange(m_pZero, nullptr));
    m_eAt = At::Seat;
    m_tEnd = Now() + kSeatTime;
    return true;
}

void GuestHalf::OnNoted(bool bOk) {
    if (m_eAt != At::Notes) {
        return;
    }
    if (m_bLeft) {
        m_pLine->Send(Wire::Ended{Wire::Ended::Leaves});
        return Close();
    }
    Socket tMine;
    if (!bOk || !MakePair(&m_tClientsEnd, &tMine)) {
        m_pLine->Send(Wire::Ended{Wire::Ended::CantWriteNote});
        return Refused(Verdict::NoSpaceHere);
    }
    m_tClient.Open(std::move(tMine));
    m_pFromClient = std::make_unique<ClientStream>(ClientStream::Who::Guest, Logon{m_tHello.sName, m_tHello.nClass});
    m_pFromServer = std::make_unique<ServerStream>();
    m_bPlayed = true;
    m_pLine->Send(Wire::Ready{});
    m_pLine->SetStage(Wire::Stage::Play);
    m_eAt = At::Play;
    if (m_bAway) {
        SayAway();
    }
    m_tJoined = m_tWritten = Now();
    m_bIn = m_bAnswered = true;
    m_eVerdict = Verdict::Welcome;
    m_tWorker.Do([] { Device::Hold(Device::Holder::Guest, Device::Need::Playing, 0); });
}

// ---- in the game ----

bool GuestHalf::OnPlay() {
    const Bytes& a = m_pLine->Content();
    switch (m_pLine->Is()) {
        case Kind::Engine:
            m_bAnyEngine = true;
            if (!m_tClient.IsOpen() || m_bWorldOver) {
                return true;
            }
            if (!m_pFromServer->Take(a.data(), a.size(), [this](const uint8_t* p, size_t n) { m_tClient.Send(p, n); })) {
                fprintf(stderr, "Win32Posix: the host's message is refused: %s\n", m_pFromServer->Why());
                return false;
            }
            return true;
        case Kind::Bundle: {
            Wire::BundleHead t;
            m_tSave.eState = SaveState::Sent;
            if (!Wire::Read(a.data(), a.size(), &t) || !(t.nNumber > m_nNewest || (t.nNumber == m_nNewest && m_bNewestFailed)) || !m_tPieces.Begin(t.nPacked)) {
                return false;
            }
            m_nComing = t.nNumber;
            m_bNewestFailed = false;
            return true;
        }
        case Kind::Piece:
            if (!m_tPieces.Add(a.data(), a.size())) {
                return false;
            }
            if (m_tPieces.IsWhole()) {
                OnBundle();
            }
            return true;
        case Kind::Saved: {
            Wire::Saved t;
            if (!Wire::Read(a.data(), a.size(), &t)) {
                return false;
            }
            for (Ask& tAsk : m_aAsks) {
                if (tAsk.nAsk == t.nAsk) {
                    tAsk.nNumber = t.nNumber;
                    tAsk.bAnswered = true;
                }
            }
            m_tNews.notify_all();
            return true;
        }
        case Kind::AllConfirmed: {
            Wire::AllConfirmed t;
            if (!Wire::Read(a.data(), a.size(), &t)) {
                return false;
            }
            if (t.nUpTo >= m_nNewest && !m_bAllDone) {
                m_tWorker.Do([this, nUpTo = t.nUpTo] { m_tSaves.AllConfirmed(nUpTo); });
                m_bAllDone = true;
                m_tNews.notify_all();
            }
            return true;
        }
        case Kind::Away: {
            Wire::Away t;
            if (!Wire::Read(a.data(), a.size(), &t)) {
                return false;
            }
            m_tAwayEnd = Now() + seconds(t.nSecondsLeft);
            m_bEverybody = t.bAllSaved;
            if (!std::exchange(m_bHostAway, true)) {
                Tell(Event::HostAway);
            }
            return true;
        }
        case Kind::Back:
            if (std::exchange(m_bHostAway, false)) {
                Tell(Event::HostBack);
            }
            m_bEverybody = false;
            return true;
        case Kind::Notice: {
            Wire::Notice t;
            if (!Wire::Read(a.data(), a.size(), &t)) {
                return false;
            }
            switch (t.eWhat) {
                case Wire::Notice::Left: Tell(Event::Left, t.sWho); break;
                case Wire::Notice::LeftApp: Tell(Event::LeftApp, t.sWho); break;
                case Wire::Notice::HostIsFull:
                    m_tSave.eState = SaveState::HostIsFull;
                    Tell(Event::HostIsFull);
                    break;
                case Wire::Notice::HostHasSpace: m_tSave.eState = m_tSave.nWritten ? SaveState::Written : SaveState::None; break;
                case Wire::Notice::TooLarge: Trouble(SaveState::TooLarge); break;
            }
            m_tNews.notify_all();
            return true;
        }
        default: return false;
    }
}

void GuestHalf::OnBundle() {
    m_nArriving++;
    m_nNewest = m_nComing;
    m_tSave.nNumber = m_tSave.nOnDisk = m_nComing;
    m_tWorker.Do([this, nNumber = m_nComing, pPacked = std::make_shared<const Bytes>(m_tPieces.Take())] {
        Bundle t;
        const bool bGood = Unpack(pPacked->data(), pPacked->size(), &t) == Reading::Good && t.nNumber == nNumber;
        const SaveState eState = bGood ? m_tSaves.Arrived(t) : SaveState::Refused;
        Post([this, nNumber, eState, tLoss = LossIn(m_tSaves)] {
            m_tLoss = tLoss;
            OnArrived(nNumber, eState);
        });
    });
}

void GuestHalf::OnArrived(uint32_t nNumber, SaveState eState) {
    m_nArriving--;
    if (eState == SaveState::Written) {
        m_tSave.eState = eState;
        m_nSaved++;
        m_tSave.nWritten = nNumber;
        m_tWritten = Now();
        Tell(Event::Save);
    } else {
        Trouble(eState);
        m_nFailed++;
        m_bNewestFailed = nNumber == m_nNewest && m_nArriving == 0 && m_nComing == m_nNewest;
    }
    m_tNews.notify_all();
    if (!m_pLine || m_eAt != At::Play) {
        return;
    }
    if (eState == SaveState::Written) {
        m_pLine->Send(Wire::Written{nNumber});
        return;
    }
    m_pLine->Send(Wire::Failed{nNumber, eState});
    if (eState == SaveState::Refused) {
        m_pLine->Send(Wire::Ended{Wire::Ended::BadSave});
        Over(Event::BadSave);
        Close();
    }
}

void GuestHalf::StepPipe() {
    if (m_eAt != At::Play) {
        return;
    }
    m_tClient.Flush();
    if (m_bClientReadable) {
        ReadClient();
    }
    SendMessages();
}

void GuestHalf::ReadClient() {
    uint8_t a[kReadAtOnce];
    const Pass fnPass = [this](const uint8_t* p, size_t n) {
        m_aOutgoing.push_back({Bytes(p, p + n)});
        m_nOutgoing += n;
    };
    while (m_tClient.IsOpen() && m_nOutgoing + m_pLine->Waiting() < kMostQueued) {
        const int n = m_tClient.Read(a, sizeof a);
        if (n == 0) {
            m_bClientReadable = false;
            return;
        }
        if (n > 0 && m_pFromClient->Take(a, (size_t)n, fnPass)) {
            continue;
        }
        if (n > 0) {
            fprintf(stderr, "Win32Posix: the own game's message is refused: %s\n", m_pFromClient->Why());
        }
        m_bClientReadable = false;
        LeaveForClient();
    }
}

// The client is gone without a word, so the server is told in the client's place and still sends the last save.
void GuestHalf::LeaveForClient() {
    m_tClient.Close();
    if (m_pFromClient->Now() == Phase::Leaving || m_bWorldOver) {
        return;
    }
    if (m_pFromClient->Now() == Phase::Admitted) {
        m_pLine->Send(Wire::Ended{Wire::Ended::Leaves});
        Over(Event::Lost);
        return Close();
    }
    m_aOutgoing.push_back({Bytes{0x69}});
    Over(Event::Lost);
}

void GuestHalf::SendMessages() {
    if (m_bChecking || m_aOutgoing.empty()) {
        return;
    }
    if (std::all_of(m_aOutgoing.begin(), m_aOutgoing.end(), [](const Outgoing& t) { return NeedsNoNote(t.aMessage); })) {
        const std::vector<Outgoing> a = std::exchange(m_aOutgoing, {});
        return OnChecked(a, a.size());  // now, although the worker may be writing a save
    }
    m_bChecking = true;
    m_tWorker.Do([this, pa = std::make_shared<std::vector<Outgoing>>(std::exchange(m_aOutgoing, {}))] {
        size_t nGood = 0;
        for (const Outgoing& t : *pa) {
            if (!t.aMessage.empty() && IsPlayMessage(t.aMessage[0]) && !m_tSaves.BeforeSending(t.aMessage.data(), t.aMessage.size())) {
                break;
            }
            nGood++;
        }
        Post([this, pa, nGood] {
            m_bChecking = false;
            OnChecked(*pa, nGood);
        });
    });
}

void GuestHalf::OnChecked(const std::vector<Outgoing>& a, size_t nGood) {
    for (const Outgoing& t : a) {
        m_nOutgoing -= t.aMessage.size();
    }
    if (!m_pLine || m_eAt != At::Play) {
        return;
    }
    for (size_t i = 0; i < nGood; i++) {
        if (a[i].aMessage.empty()) {
            m_pLine->Send(Wire::AskSave{a[i].nAsk});
        } else {
            m_pLine->SendEngine(Wire::Side::Guest, a[i].aMessage.data(), a[i].aMessage.size());
        }
    }
    if (nGood < a.size()) {
        Trouble(SaveState::WriteFailed);
        m_pLine->Send(Wire::Ended{Wire::Ended::CantWriteNote});
        Over(Event::Lost);
        Close();
    }
}

// ---- saves ----

int GuestHalf::AskSave() {
    int nAsk;
    {
        const std::lock_guard<std::mutex> tLock(m_t);
        if (!m_bIn) {
            return 0;
        }
        nAsk = ++m_nAsks;
        m_aAsks.push_back({(uint32_t)nAsk, 0, false, m_nTroubles});
        if (m_aAsks.size() > 32) {
            m_aAsks.erase(m_aAsks.begin());
        }
    }
    Post([this, nAsk] {
        if (m_eAt != At::Play || m_bAllDone) {
            m_tNews.notify_all();
            return;
        }
        if (m_tClient.IsOpen()) {
            ReadClient();
        }
        m_aOutgoing.push_back({{}, (uint32_t)nAsk});
        SendMessages();
    });
    return nAsk;
}

void GuestHalf::Trouble(SaveState eState) {
    m_tSave.eState = eState;
    m_nTroubles++;
}

// Trouble from before an ask is no answer to it, but a full host is still full.
SaveState GuestHalf::StateOfAsk(int nAsk) {
    const auto it = std::find_if(m_aAsks.begin(), m_aAsks.end(), [nAsk](const Ask& t) { return t.nAsk == (uint32_t)nAsk; });
    if (it == m_aAsks.end()) {
        return SaveState::None;
    }
    if (m_bAllDone || it->bAnswered) {
        const uint32_t nNumber = it->bAnswered ? it->nNumber : m_nNewest;
        if (nNumber == 0) {
            return m_tSave.eState == SaveState::HostIsFull ? m_tSave.eState : SaveState::None;
        }
        if (m_tSave.nWritten >= nNumber) {
            return SaveState::Written;
        }
    }
    if (m_eAt == At::Play && m_tSave.eState != SaveState::HostIsFull && it->nTroubles == m_nTroubles) {
        return SaveState::Building;
    }
    switch (m_tSave.eState) {
        case SaveState::NoSpace:
        case SaveState::WriteFailed:
        case SaveState::TooLarge:
        case SaveState::HostIsFull:
        case SaveState::Refused: return m_tSave.eState;
        default: return m_eAt == At::Play ? SaveState::Building : SaveState::KeptForLater;
    }
}

SaveState GuestHalf::WaitSave(int nAsk, int nMs) {
    std::unique_lock<std::mutex> tLock(m_t);
    m_tNews.wait_for(tLock, milliseconds(nMs), [&] { return StateOfAsk(nAsk) != SaveState::Building; });
    return StateOfAsk(nAsk);
}

Loss GuestHalf::LastLoss() {
    const std::lock_guard<std::mutex> tLock(m_t);
    return m_tLoss;
}

void GuestHalf::SetAway(bool bAway) {
    Post([this, bAway] {
        if (std::exchange(m_bAway, bAway) != bAway) {
            SayAway();
        }
    });
}

void GuestHalf::SayAway() {
    if (m_eAt != At::Play) {
        return;
    }
    if (m_bAway) {
        m_pLine->Send(Wire::Away{});
    } else {
        m_pLine->Send(Wire::Back{});
    }
}

SaveInfo GuestHalf::LastSave() {
    const std::lock_guard<std::mutex> tLock(m_t);
    SaveInfo t = m_tSave;
    t.nSecondsAgo = m_tWritten == Time{} ? 0 : (int)std::chrono::duration_cast<seconds>(Now() - m_tWritten).count();
    return t;
}

// ---- Collect ----

bool GuestHalf::OnCollectFrame() {
    const Bytes& a = m_pLine->Content();
    if (m_eAt == At::CollectAnswer || m_eAt == At::CollectNote) {
        Wire::CollectAnswer t;
        if (m_pLine->Is() != Kind::CollectAnswer) {
            return false;
        }
        const Reading eReading = Wire::Read(a.data(), a.size(), &t);
        const bool bAgain = m_eAt == At::CollectNote;
        if (eReading == Reading::Broken || (bAgain && t.eHas == Wire::CollectAnswer::Bundle)) {
            return false;
        }
        Collected tCollected;
        if (eReading == Reading::Newer) {
            tCollected.eWhat = Collected::OtherVersion;
        } else if (t.eHas == Wire::CollectAnswer::Nothing) {
            m_tWorker.Do([this, nUpTo = bAgain ? m_nGiven : m_nWritten] { m_tSaves.AllConfirmed(nUpTo); });
            tCollected.eWhat = Collected::Nothing;
        } else if (t.eHas == Wire::CollectAnswer::Later) {
            tCollected.sWhy = "The other phone can't give it now. If its storage is full, it needs some space first. Then try again.";
        } else {
            m_nHostingNow = t.nHostingNow;
            m_eAt = At::CollectPieces;
            m_tEnd = Now() + kCollectTime;
            return m_tPieces.Begin(t.nPacked);
        }
        if (!bAgain) {
            Collects(tCollected);
        } else if (tCollected.eWhat == Collected::Nothing) {
            Collects(m_tCollected);
        } else {
            CollectsUnconfirmed(m_tCollected);
        }
        return true;
    }
    if (m_eAt != At::CollectPieces || m_pLine->Is() != Kind::Piece || !m_tPieces.Add(a.data(), a.size())) {
        return false;
    }
    if (!m_tPieces.IsWhole()) {
        return true;
    }
    m_eAt = At::Weighs;
    m_tWorker.Do([this, pPacked = std::make_shared<const Bytes>(m_tPieces.Take()), nHostingNow = m_nHostingNow] {
        Bundle t;
        Collected tCollected;
        switch (Unpack(pPacked->data(), pPacked->size(), &t)) {
            case Reading::Good: tCollected = m_tSaves.Weigh(t, nHostingNow); break;
            case Reading::Newer:
                tCollected.eWhat = Collected::OtherVersion;
                m_tSaves.KeepLonger(m_tWish.nNote);
                break;
            case Reading::Broken: tCollected.sWhy = "The other phone sent a save that is not right."; break;
        }
        Post([this, tCollected, nNumber = t.nNumber, tLoss = LossIn(m_tSaves)] {
            m_tLoss = tLoss;
            m_nGiven = nNumber;
            OnWeighed(tCollected);
        });
    });
    return true;
}

void GuestHalf::OnWeighed(const Collected& t) {
    if (t.eWhat == Collected::AskStash || t.eWhat == Collected::AskCharacter) {
        m_tCollected = t;
        m_bCollected = true;
        m_eAt = At::Asks;
        return;
    }
    OnDecided(t, Choice::NotNow);
}

void GuestHalf::Choose(Choice eChoice) {
    {
        const std::lock_guard<std::mutex> tLock(m_t);
        if (m_eAt != At::Asks) {
            return;
        }
        m_bCollected = false;
        m_eAt = At::Decides;
    }
    m_tWorker.Do([this, eChoice] {
        const Collected t = m_tSaves.Decide(eChoice);
        Post([this, t, eChoice, tLoss = LossIn(m_tSaves)] {
            m_tLoss = tLoss;
            OnDecided(t, eChoice);
        });
    });
}

void GuestHalf::OnDecided(const Collected& t, Choice) {
    Wire::CollectDone tDone;
    tDone.eWhat = t.eWhat == Collected::Delivered ? Wire::CollectDone::Taken : t.eWhat == Collected::Dropped ? Wire::CollectDone::Dropped : Wire::CollectDone::Kept;
    tDone.nUpTo = tDone.eWhat == Wire::CollectDone::Kept ? 0 : m_nGiven;
    if (!m_pLine) {
        return tDone.eWhat == Wire::CollectDone::Kept ? Collects(t) : CollectsUnconfirmed(t);
    }
    m_pLine->Send(tDone);
    if (tDone.eWhat == Wire::CollectDone::Kept) {
        return Collects(t);
    }
    m_tCollected = t;
    m_eAt = At::CollectNote;
    m_tEnd = Now() + kHandshakeTime;
}

// It is written, or dropped, here; but the other phone still has it, or even a newer one.
void GuestHalf::CollectsUnconfirmed(Collected t) {
    t.sWhy = kUnconfirmed;
    Collects(std::move(t));
}

void GuestHalf::Collects(Collected t) {
    m_tCollected = std::move(t);
    m_bCollected = true;
    m_pLine ? Close() : Finish();
}

bool GuestHalf::CollectResult(Collected* pt) {
    const std::lock_guard<std::mutex> tLock(m_t);
    if (m_bCollected) {
        *pt = m_tCollected;
    }
    return m_bCollected;
}

// ---- its end ----

void GuestHalf::Refused(Verdict eVerdict, const std::string& sWhy) {
    if (m_tWish.bCollect) {
        const char* const szWhy = eVerdict == Verdict::NoWifi ? "This phone is not on a Wi-Fi." : eVerdict == Verdict::NotLocal ? "The other phone is not on this Wi-Fi."
                                  : eVerdict == Verdict::Silent ? "The other phone does not answer." : "The other phone's game is just ending. Try again in a moment.";
        Collected t;
        t.sWhy = szWhy;
        return Collects(t);
    }
    Tls::Wipe(&m_tWish.sPin);
    if (!m_bAnswered) {
        m_eVerdict = eVerdict;
        m_sWhy = sWhy;
        m_bAnswered = true;
    }
    m_pLine ? Close() : Finish();
}

void GuestHalf::Failed(const std::string& sWhy) {
    if (!m_tWish.bCollect) {
        return Refused(Verdict::Failed, sWhy);
    }
    if (m_eAt == At::CollectNote) {
        return CollectsUnconfirmed(m_tCollected);  // the host hears of it the next time
    }
    Collected t;
    t.sWhy = sWhy;
    Collects(t);
}

void GuestHalf::Tell(Event eEvent, const std::string& sWho) {
    m_aEvents.push_back({eEvent, sWho});
    if (m_aEvents.size() > kMostEvents) {
        m_aEvents.pop_front();
    }
}

void GuestHalf::EndClient() {
    if (m_tClient.IsOpen()) {
        m_pFromServer->End([this](const uint8_t* p, size_t n) { m_tClient.Send(p, n); });
        m_tClient.EndSending();
    }
}

void GuestHalf::Over(std::optional<Event> eEvent) {
    if (std::exchange(m_bWorldOver, true)) {
        return;
    }
    m_tPlayedTo = Now();
    m_nLost += eEvent == Event::Lost;
    if (eEvent) {
        Tell(*eEvent);
    }
    EndClient();
}

void GuestHalf::Close() {
    if (m_eAt == At::Closing || m_eAt == At::Over) {
        return;
    }
    m_eAt = At::Closing;
    m_tEnd = Now() + kCloseTime;
    m_bSaid = false;
    if (!m_pLine->HasChannel() || !m_pLine->Channel().Done()) {
        m_pLine->EndSending();
        m_bSaid = true;
        m_tEnd = Now() + kReadAfterFailure;
    }
    m_tNews.notify_all();
    Until(Now());
}

void GuestHalf::Gone() {
    const At eAt = m_eAt;
    m_pLine.reset();
    m_bReadable = false;
    if (eAt == At::Weighs || eAt == At::Asks || eAt == At::Decides) {
        return;
    }
    if (eAt == At::Play) {
        Over(m_bAllDone ? std::nullopt : std::optional<Event>(Event::Lost));
    } else if (eAt != At::Closing) {
        return Failed(kCut);
    }
    Finish();
}

void GuestHalf::Finish() {
    if (m_eAt == At::Over) {
        return;
    }
    m_eAt = At::Over;
    Tls::Wipe(&m_tWish.sPin);
    m_tConnecting.Close();
    m_tClient.Flush();
    m_tClientsEnd.Close();
    m_tWorker.Do([this, bPlayed = m_bPlayed] {
        if (m_bNoted && !bPlayed) {
            m_tSaves.AllConfirmed(0);
        }
        m_tSaves.End();
        if (!m_tWish.bCollect) {
            Device::Hold(Device::Holder::Guest, Device::Need::None, 0);
        }
        Post([this] {
            m_bOver = true;
            m_tNews.notify_all();
        });
    });
    m_tNews.notify_all();
}

void GuestHalf::Leave() {
    {
        const std::lock_guard<std::mutex> tLock(m_t);
        m_bIn = false;
        m_bLeft = true;
        m_tLeaveEnd = Now() + kNoteTime;
    }
    Wake();
}

void GuestHalf::StepLeaving() {
    if (!m_bLeft || m_eAt == At::Closing || m_eAt == At::Over) {
        return;
    }
    if (m_eAt != At::Play) {
        if (m_eAt == At::Weighs || m_eAt == At::Decides || m_eAt == At::Notes) {
            return;  // the worker is writing; its answer comes first
        }
        return m_pLine ? Close() : Finish();
    }
    const bool bSaved = !m_aAsks.empty() && StateOfAsk((int)m_aAsks.back().nAsk) == SaveState::Written;
    if (bSaved && !m_bAllDone && Now() < m_tLeaveEnd) {
        return Until(m_tLeaveEnd);
    }
    Over(std::nullopt);
    m_pLine->Send(Wire::Ended{Wire::Ended::Leaves});
    Close();
}

bool GuestHalf::Result(Verdict* peVerdict, std::string* psWhy) {
    const std::lock_guard<std::mutex> tLock(m_t);
    if (m_bAnswered) {
        *peVerdict = m_eVerdict;
        *psWhy = m_sWhy;
    }
    return m_bAnswered;
}
bool GuestHalf::IsIn() {
    const std::lock_guard<std::mutex> tLock(m_t);
    return m_bIn;
}
bool GuestHalf::HasPlayed() {
    const std::lock_guard<std::mutex> tLock(m_t);
    return m_tJoined != Time{};
}
bool GuestHalf::IsOver() {
    const std::lock_guard<std::mutex> tLock(m_t);
    return m_bOver;
}
void GuestHalf::WaitOver() {
    std::unique_lock<std::mutex> tLock(m_t);
    m_tNews.wait(tLock, [this] { return m_bOver; });
}
int GuestHalf::TakeClientSocket() {
    const std::lock_guard<std::mutex> tLock(m_t);
    return m_tClientsEnd.Release();
}
void GuestHalf::ClientFault() {
    Post([this] {
        if (m_eAt == At::Play && m_tClient.IsOpen()) {
            LeaveForClient();
        }
    });
}
bool GuestHalf::Joined(Game* pt) {
    const std::lock_guard<std::mutex> tLock(m_t);
    if (m_bIn) {
        *pt = m_tGame;
    }
    return m_bIn;
}
std::optional<Secret> GuestHalf::EntrySecret() {
    const std::lock_guard<std::mutex> tLock(m_t);
    return m_eVerdict == Verdict::Welcome ? m_tEntry : std::nullopt;
}
int GuestHalf::HostAwayLeft() {
    const std::lock_guard<std::mutex> tLock(m_t);
    const Time tNow = Now();
    return !m_bHostAway || m_tAwayEnd <= tNow ? 0 : (int)std::chrono::ceil<seconds>(m_tAwayEnd - tNow).count();
}
bool GuestHalf::EverybodySaved() {
    const std::lock_guard<std::mutex> tLock(m_t);
    return m_bEverybody;
}
bool GuestHalf::Next(Event* peEvent, std::string* psWho) {
    const std::lock_guard<std::mutex> tLock(m_t);
    if (m_aEvents.empty()) {
        return false;
    }
    *peEvent = m_aEvents.front().first;
    *psWho = m_aEvents.front().second;
    m_aEvents.pop_front();
    return true;
}
void GuestHalf::AddFacts(Facts* pt) {
    const std::lock_guard<std::mutex> tLock(m_t);
    pt->bHotspot = m_tInterface.bHotspot;
    if (!m_tGame.sAppVersion.empty()) {
        pt->aAppVersions.assign(1, m_tGame.sAppVersion);
    }
    pt->nPlayers = m_tGame.nPlayers;
    pt->nMinutes = m_tJoined == Time{} ? 0 : (int)std::chrono::duration_cast<minutes>((m_bWorldOver ? m_tPlayedTo : Now()) - m_tJoined).count();
    pt->nDelayMs = m_nDelay;
    pt->nWorstMs = m_nWorst;
    pt->nSaved = m_nSaved;
    pt->nFailed = m_nFailed;
    pt->nLost = m_nLost;
}

}  // namespace Win32Posix::Wifi::Half

#endif
