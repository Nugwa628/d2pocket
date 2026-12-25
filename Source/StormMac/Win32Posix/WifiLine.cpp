// Wi-Fi play: connections, sockets and threads of the gate (WifiLine.h).
#if 0  // the build looks for this include and then leaves d2_platform.h out (_reads_host in cmake/linux-modern.cmake)
#include "Source/StormMac/Win32Posix/Win32PosixHost.h"
#endif
#if D2_WIFI_PLAY

#include "Source/StormMac/Win32Posix/WifiLine.h"
#include "Source/StormMac/Win32Posix/WifiKill.h"

#include <errno.h>
#include <linux/sockios.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

#include <algorithm>
#include <utility>

namespace Win32Posix::Wifi::Half {

namespace {

constexpr size_t kReadAtOnce = 0x4000;
constexpr int kUnsentInKernel = 0x4000;  // so that a waiting bundle doesn't stand in front of play messages there
constexpr hours kLongest{1};

bool IsLater(int nError) { return nError == EAGAIN || nError == EWOULDBLOCK || nError == EINTR; }

}  // namespace

Time BootNow() {
    timespec t{};
    clock_gettime(CLOCK_BOOTTIME, &t);
    return Time(std::chrono::duration_cast<Time::duration>(seconds(t.tv_sec) + std::chrono::nanoseconds(t.tv_nsec)));
}

bool RandomNumber(uint64_t* pn) {
    do {
        if (!Tls::Random((uint8_t*)pn, sizeof *pn)) {
            return false;
        }
    } while (*pn == 0);
    return true;
}

// ---- Crew ----

Crew::Crew(int nThreads) {
    for (int i = 0; i < nThreads; i++) {
        m_aThreads.emplace_back([this] { Run(); });
    }
}

Crew::~Crew() {
    {
        const std::lock_guard<std::mutex> tLock(m_t);
        m_bEnd = true;
    }
    m_tNews.notify_all();
    for (std::thread& t : m_aThreads) {
        t.join();
    }
}

void Crew::Do(std::function<void()> fnJob) {
    {
        const std::lock_guard<std::mutex> tLock(m_t);
        m_aJobs.push_back(std::move(fnJob));
    }
    m_tNews.notify_one();
}

void Crew::Run() {
    std::unique_lock<std::mutex> tLock(m_t);
    for (;;) {
        m_tNews.wait(tLock, [this] { return m_bEnd || !m_aJobs.empty(); });
        if (m_aJobs.empty()) {
            return;
        }
        std::function<void()> fnJob = std::move(m_aJobs.front());
        m_aJobs.pop_front();
        tLock.unlock();
        fnJob();
        fnJob = nullptr;
        tLock.lock();
    }
}

// ---- Socket ----

Socket& Socket::operator=(Socket&& t) noexcept {
    if (this != &t) {
        Close();
        m_n = t.Release();
    }
    return *this;
}
int Socket::Release() { return std::exchange(m_n, -1); }
void Socket::Close() {
    if (m_n >= 0) {
        close(Release());
    }
}

bool MakePair(Socket* ptOne, Socket* ptOther) {
    int a[2];
    if (socketpair(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0, a) != 0) {
        return false;
    }
    *ptOne = Socket(a[0]);
    *ptOther = Socket(a[1]);
    return true;
}

// ---- Queue ----

void Queue::Drop(size_t n) {
    m_nAt += n;
    if (m_nAt == m_a.size()) {
        Clear();
    } else if (m_nAt > m_a.size() / 2) {
        m_a.erase(m_a.begin(), m_a.begin() + (ptrdiff_t)m_nAt);
        m_nAt = 0;
    }
}
void Queue::Clear() {
    m_a.clear();
    m_nAt = 0;
}

// ---- Pipe ----

int Pipe::Read(uint8_t* p, size_t n) {
    if (!IsOpen()) {
        return -1;
    }
    const ssize_t nGot = recv(Get(), p, n, MSG_DONTWAIT);
    return nGot > 0 ? (int)nGot : nGot < 0 && IsLater(errno) ? 0 : -1;
}

bool Pipe::Flush() {
    while (IsOpen() && !m_bEnded && m_tOut.Size() != 0) {
        const ssize_t n = send(Get(), m_tOut.Data(), m_tOut.Size(), MSG_DONTWAIT | MSG_NOSIGNAL);
        if (n < 0 && IsLater(errno)) {
            return true;
        }
        if (n <= 0) {
            m_bEnded = true;
            m_tOut.Clear();
            return false;
        }
        m_tOut.Drop((size_t)n);
    }
    if (IsOpen() && m_bEnding && !m_bEnded) {
        m_bEnded = true;
        shutdown(Get(), SHUT_WR);
    }
    return IsOpen();
}

bool Pipe::IsDrained() const {
    int n = 0;
    return !IsOpen() || (m_tOut.Size() == 0 && ioctl(Get(), SIOCOUTQ, &n) == 0 && n == 0);
}

void Pipe::EndSending() {
    m_bEnding = true;
    Flush();
}
void Pipe::Close() {
    m_tSocket.Close();
    m_tOut.Clear();
}
short Pipe::Wants(bool bRead) const { return (short)((bRead ? POLLIN : 0) | (m_tOut.Size() != 0 ? POLLOUT : 0)); }

// ---- Line ----

int Line::SocketIo::Recv(uint8_t* p, size_t n) {
    const ssize_t nGot = recv(tSocket.Get(), p, n, MSG_DONTWAIT);
    return nGot >= 0 ? (int)nGot : IsLater(errno) ? -1 : -2;
}
int Line::SocketIo::Send(const uint8_t* p, size_t n) {
    const ssize_t nSent = send(tSocket.Get(), p, n, MSG_DONTWAIT | MSG_NOSIGNAL);
    return nSent > 0 ? (int)nSent : nSent < 0 && IsLater(errno) ? -1 : -2;
}

Line::Line(Socket tSocket, uint32_t nAddress, Wire::Side eFrom, Time tNow) : m_nAddress(nAddress), m_tFrames(eFrom), m_tHeard(tNow) {
    m_tIo.tSocket = std::move(tSocket);
    const int nOne = 1;
    setsockopt(Get(), IPPROTO_TCP, TCP_NODELAY, &nOne, sizeof nOne);
    setsockopt(Get(), IPPROTO_TCP, TCP_NOTSENT_LOWAT, &kUnsentInKernel, sizeof kUnsentInKernel);
}

int Line::ReadPlain(Wire::Plain* pt) {
    while (m_nPlain < sizeof m_aPlain) {
        const int n = m_tIo.Recv(m_aPlain + m_nPlain, sizeof m_aPlain - m_nPlain);
        if (n <= 0) {
            return n == -1 ? 0 : -1;
        }
        m_nPlain += (size_t)n;
    }
    return Wire::Read(m_aPlain, pt) ? 1 : -1;
}

bool Line::SendPlain(const Wire::Plain& t) {
    uint8_t a[Wire::kPlainSize];
    Wire::Write(t, a);
    return m_tIo.Send(a, sizeof a) == (int)sizeof a;
}

bool Line::Begin(Tls::HostSide tSide, Tls::Limits tLimits) {
    m_pChannel = Tls::Channel::ForHost(std::move(tSide), m_tIo, tLimits);
    return m_pChannel != nullptr;
}
bool Line::Begin(Tls::GuestSide tSide, Tls::Limits tLimits) {
    m_pChannel = Tls::Channel::ForGuest(std::move(tSide), m_tIo, tLimits);
    return m_pChannel != nullptr;
}

Line::Got Line::Next(size_t* pnBudget, Time tNow) {
    for (;;) {
        if (m_nInAt < m_nIn) {
            const uint8_t* p = m_aIn.data() + m_nInAt;
            size_t n = m_nIn - m_nInAt;
            const Wire::Frames::Got eGot = m_tFrames.Add(&p, &n);
            m_nInAt = m_nIn - n;
            if (eGot != Wire::Frames::Got::More) {
                return eGot == Wire::Frames::Got::Frame ? Got::Frame : Got::Broken;
            }
            continue;
        }
        if (*pnBudget == 0) {
            return Got::More;
        }
        m_aIn.resize(kReadAtOnce);
        m_nIn = m_nInAt = 0;
        const int n = m_pChannel->Read(m_aIn.data(), m_aIn.size());
        if (n <= 0) {
            return n == 0 ? Got::Nothing : Got::Over;
        }
        m_nIn = (size_t)n;
        *pnBudget -= std::min(*pnBudget, m_nIn);
        m_tHeard = tNow;
    }
}

void Line::SendPieces(std::shared_ptr<const Bytes> pPacked) {
    m_pPacked = std::move(pPacked);
    m_nPacked = 0;
    m_nBefore = m_aOut.size();
}

size_t Line::Waiting() const { return m_aOut.size() + (m_bNowIsPiece ? 0 : m_aNow.size() - m_nNow); }

// Frames first, but one piece after each lot of them, so that a bundle gets through on a busy connection as well.
bool Line::Fill() {
    const bool bPiece = m_pPacked && m_nBefore == 0 && (m_aOut.empty() || !m_bNowIsPiece);
    m_aNow.clear();
    m_nNow = 0;
    m_szNow = bPiece ? "Piece" : nullptr;
    m_bNowIsPiece = bPiece;
    if (bPiece) {
        const size_t n = std::min(kBundlePiece, m_pPacked->size() - m_nPacked);
        Wire::WritePiece(m_pPacked->data() + m_nPacked, n, &m_aNow);
        m_nPacked += n;
        if (m_nPacked == m_pPacked->size()) {
            m_pPacked.reset();
        }
    } else {
        size_t n = m_aOut.size();
        if (!m_aNamed.empty()) {
            n = m_aNamed.front().nAt;
            if (n == 0) {
                n = m_aNamed.front().nEnd;
                m_szNow = m_aNamed.front().szName;
                m_aNamed.pop_front();
            }
        }
        if (n == m_aOut.size()) {
            m_aNow.swap(m_aOut);
        } else {
            m_aNow.assign(m_aOut.begin(), m_aOut.begin() + (ptrdiff_t)n);
            m_aOut.erase(m_aOut.begin(), m_aOut.begin() + (ptrdiff_t)n);
        }
        for (Named& t : m_aNamed) {
            t.nAt -= n;
            t.nEnd -= n;
        }
        m_nBefore -= std::min(m_nBefore, n);
    }
    return !m_aNow.empty();
}

bool Line::Flush() {
    if (!m_pChannel) {
        return true;
    }
    m_bBlocked = false;
    while (m_nNow < m_aNow.size() || Fill()) {
        const auto Write = [this] { return m_pChannel->Write(m_aNow.data() + m_nNow, m_aNow.size() - m_nNow); };
        const char* const szName = std::exchange(m_szNow, nullptr);
        const int n = szName ? KillPoint::Moment(KillPoint::Kind::Message, szName, Write) : Write();
        if (n <= 0) {
            m_bBlocked = n == 0;
            return n == 0;
        }
        m_nNow += (size_t)n;
    }
    return true;
}

void Line::EndSending() {
    if (m_pChannel) {
        m_pChannel->Close();
    }
    shutdown(Get(), SHUT_WR);
}

bool Line::Drain() {
    uint8_t a[1024];
    int n = 0;
    while (m_nDrained < kMostDrained && (n = m_tIo.Recv(a, sizeof a)) > 0) {
        m_nDrained += (size_t)n;
    }
    return m_nDrained >= kMostDrained || n == -1;
}

short Line::Wants(bool bRead) const { return (short)((bRead && m_nDrained < kMostDrained ? POLLIN : 0) | (m_bBlocked ? POLLOUT : 0)); }

// ---- Loop ----

Loop::Loop(std::function<Time()> fnNow) : m_fnNow(std::move(fnNow)) {}
Loop::~Loop() { Stop(); }

void Loop::Start() {
    if (!MakePair(&m_tWakeUp, &m_tWoken)) {
        abort();
    }
    m_tThread = std::thread([this] { Run(); });
}

void Loop::Stop() {
    {
        const std::lock_guard<std::mutex> tLock(m_t);
        m_bStop = true;
    }
    Wake();
    if (m_tThread.joinable()) {
        m_tThread.join();
    }
}

void Loop::Wake() {
    const uint8_t n = 0;
    (void)!send(m_tWakeUp.Get(), &n, 1, MSG_DONTWAIT | MSG_NOSIGNAL);
}

void Loop::Post(std::function<void()> fnJob) {
    {
        const std::lock_guard<std::mutex> tLock(m_t);
        PostLocked(std::move(fnJob));
    }
    Wake();
}

void Loop::Breathe() {
    m_pLock->unlock();
    m_pLock->lock();
}

void Loop::Run() {
    std::unique_lock<std::mutex> tLock(m_t);
    m_pLock = &tLock;
    std::vector<Watch> aWatched;
    std::vector<pollfd> aPoll;
    while (!m_bStop) {
        m_tNext = Now() + kLongest;
        for (const std::function<void()>& fnJob : std::exchange(m_aPosted, {})) {
            fnJob();
        }  // none outlives this: a job may hold an open port
        Step();
        if (!m_aPosted.empty()) {
            continue;
        }
        aWatched.clear();
        Watched(&aWatched);
        aPoll.assign(1, {m_tWoken.Get(), POLLIN, 0});
        for (const Watch& t : aWatched) {
            aPoll.push_back({t.nSocket, t.nEvents, 0});
        }
        const auto tLeft = std::chrono::ceil<milliseconds>(m_tNext - Now()).count();
        tLock.unlock();
        poll(aPoll.data(), (nfds_t)aPoll.size(), (int)std::max<int64_t>(tLeft, 0));
        uint8_t a[64];
        while (recv(m_tWoken.Get(), a, sizeof a, MSG_DONTWAIT) > 0) {
        }
        tLock.lock();
        for (size_t i = 0; i < aWatched.size(); i++) {
            if (aPoll[i + 1].revents != 0) {
                aWatched[i].fnReady(aPoll[i + 1].revents);
            }
        }
    }
}

}  // namespace Win32Posix::Wifi::Half

#endif
