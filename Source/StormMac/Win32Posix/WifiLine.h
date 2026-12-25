// Wi-Fi play: what both halves of the gate are made of: a connection to the other phone, a socket to the game, threads and the clock.
#pragma once

#if D2_WIFI_PLAY

#include <condition_variable>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <type_traits>
#include <vector>

#include "Source/StormMac/Win32Posix/WifiTls.h"
#include "Source/StormMac/Win32Posix/WifiWire.h"

namespace Win32Posix::Wifi::Half {

using Time = std::chrono::steady_clock::time_point;

Time BootNow();  // goes on while the phone sleeps
bool RandomNumber(uint64_t* pn);  // never 0

// Runs jobs in order, on nThreads threads. The end waits until all are done.
class Crew {
public:
    explicit Crew(int nThreads);
    ~Crew();
    void Do(std::function<void()> fnJob);

private:
    void Run();
    std::mutex m_t;
    std::condition_variable m_tNews;
    std::deque<std::function<void()>> m_aJobs;
    bool m_bEnd = false;
    std::vector<std::thread> m_aThreads;
};

class Socket {
public:
    Socket() = default;
    explicit Socket(int n) : m_n(n) {}
    ~Socket() { Close(); }
    Socket(Socket&& t) noexcept : m_n(t.Release()) {}
    Socket& operator=(Socket&& t) noexcept;
    int Get() const { return m_n; }
    bool IsOpen() const { return m_n >= 0; }
    int Release();
    void Close();

private:
    int m_n = -1;
};
bool MakePair(Socket* ptOne, Socket* ptOther);  // non-blocking, both ways

// Bytes that wait for a socket.
class Queue {
public:
    void Add(const uint8_t* p, size_t n) { m_a.insert(m_a.end(), p, p + n); }
    size_t Size() const { return m_a.size() - m_nAt; }
    const uint8_t* Data() const { return m_a.data() + m_nAt; }
    void Drop(size_t n);
    void Clear();

private:
    Bytes m_a;
    size_t m_nAt = 0;
};

// The gate's end of a socket pair; a 1.14d client or server has the other one.
class Pipe {
public:
    void Open(Socket t) { m_tSocket = std::move(t); }
    bool IsOpen() const { return m_tSocket.IsOpen(); }
    int Get() const { return m_tSocket.Get(); }
    int Read(uint8_t* p, size_t n);  // above 0 bytes, 0 nothing now, -1 over
    void Send(const uint8_t* p, size_t n) { m_tOut.Add(p, n); }
    bool Flush();  // false: nobody reads any more
    size_t Waiting() const { return m_tOut.Size(); }
    bool IsDrained() const;  // all of it was taken by the other end
    void EndSending();       // once everything is out
    void Close();
    short Wants(bool bRead) const;

private:
    Socket m_tSocket;
    Queue m_tOut;
    bool m_bEnding = false, m_bEnded = false;
};

// One connection to another phone. One thread at a time.
class Line {
public:
    enum class Got { Nothing, More, Frame, Broken, Over };  // More: there is more, but it is somebody else's turn

    Line(Socket tSocket, uint32_t nAddress, Wire::Side eFrom, Time tNow);

    // ---- the eight plain bytes ----
    int ReadPlain(Wire::Plain* pt);  // 1 there, 0 not yet, -1 over or not ours
    bool SendPlain(const Wire::Plain& t);

    // ---- TLS ----
    bool Begin(Tls::HostSide tSide, Tls::Limits tLimits);
    bool Begin(Tls::GuestSide tSide, Tls::Limits tLimits);
    Tls::Channel& Channel() { return *m_pChannel; }
    bool HasChannel() const { return m_pChannel != nullptr; }

    // ---- frames ----
    void SetStage(Wire::Stage e) { m_tFrames.SetStage(e); }
    Got Next(size_t* pnBudget, Time tNow);
    Wire::Kind Is() const { return m_tFrames.Is(); }
    const Bytes& Content() const { return m_tFrames.Content(); }
    template <class T> bool Send(const T& t) {
        const size_t nAt = m_aOut.size();
        const bool bOk = Wire::Write(t, &m_aOut);
        if (const char* const sz = NameOf<T>(); sz && bOk) {
            m_aNamed.push_back({nAt, m_aOut.size(), sz});
        }
        return bOk;
    }
    bool SendEngine(Wire::Side eFrom, const uint8_t* p, size_t n) { return Wire::WriteEngine(eFrom, p, n, &m_aOut); }
    void SendPieces(std::shared_ptr<const Bytes> pPacked);  // right after the frame that announces them; one bundle at a time
    bool HasPieces() const { return m_pPacked != nullptr; }
    bool Flush();  // false: over
    size_t Waiting() const;  // bytes of frames, pieces not counted
    bool IsIdle() const { return Waiting() == 0 && !m_pPacked && m_nNow == m_aNow.size(); }

    // ---- its end ----
    void EndSending();  // says goodbye; then only Drain
    bool Drain();       // false: the other side has ended too; after kMostDrained it only waits, as closing now would take back what was said
    short Wants(bool bRead) const;
    int Get() const { return m_tIo.tSocket.Get(); }
    uint32_t Address() const { return m_nAddress; }
    Time Heard() const { return m_tHeard; }
    void SetHeard(Time t) { m_tHeard = t; }

private:
    // The messages that saving depends on; each goes out alone, as a kill point (WifiKill.h).
    template <class T> static constexpr const char* NameOf() {
        return std::is_same_v<T, Wire::SeatGiven> ? "SeatGiven" : std::is_same_v<T, Wire::BundleHead> ? "Bundle" : std::is_same_v<T, Wire::Saved> ? "Saved"
               : std::is_same_v<T, Wire::AllConfirmed> ? "AllConfirmed" : std::is_same_v<T, Wire::CollectAnswer> ? "CollectAnswer"
               : std::is_same_v<T, Wire::Ready> ? "Ready" : std::is_same_v<T, Wire::Written> ? "Written" : std::is_same_v<T, Wire::Failed> ? "Failed"
               : std::is_same_v<T, Wire::CollectDone> ? "CollectDone" : nullptr;
    }
    struct Named {
        size_t nAt, nEnd;  // in m_aOut
        const char* szName;
    };
    struct SocketIo : Tls::Io {
        Socket tSocket;
        int Recv(uint8_t* p, size_t n) override;
        int Send(const uint8_t* p, size_t n) override;
    };
    bool Fill();

    SocketIo m_tIo;
    const uint32_t m_nAddress;
    std::unique_ptr<Tls::Channel> m_pChannel;
    Wire::Frames m_tFrames;
    Time m_tHeard;
    uint8_t m_aPlain[Wire::kPlainSize];
    size_t m_nPlain = 0;
    Bytes m_aIn;
    size_t m_nIn = 0, m_nInAt = 0;
    Bytes m_aOut;               // whole frames
    Bytes m_aNow;               // being written; must not change until it is out
    size_t m_nNow = 0;
    std::deque<Named> m_aNamed;
    const char* m_szNow = nullptr;  // m_aNow's name, until it is tried
    size_t m_nBefore = 0;           // bytes of m_aOut that go before the first piece
    bool m_bNowIsPiece = false, m_bBlocked = false;
    std::shared_ptr<const Bytes> m_pPacked;
    size_t m_nPacked = 0;
    size_t m_nDrained = 0;
};

// One thread that owns a half's state and sleeps in poll. The others leave it jobs with Post, or read under the lock.
class Loop {
public:
    explicit Loop(std::function<Time()> fnNow);
    virtual ~Loop();

    void Wake();

protected:
    struct Watch {
        int nSocket;
        short nEvents;
        std::function<void(short)> fnReady;
    };

    void Start();
    void Stop();  // before anything that Step uses goes away; never on the loop's own thread
    void Post(std::function<void()> fnJob);  // done by the loop with the lock held
    void PostLocked(std::function<void()> fnJob) { m_aPosted.push_back(std::move(fnJob)); }  // for who has the lock; Wake() after it
    void Until(Time t) { m_tNext = std::min(m_tNext, t); }  // from Step: the next one no later than this
    void Breathe();  // from Step: lets the others have the lock
    Time Now() const { return m_fnNow(); }
    virtual void Step() = 0;                            // with the lock held
    virtual void Watched(std::vector<Watch>* pa) = 0;  // the same

    std::mutex m_t;
    std::condition_variable m_tNews;

private:
    void Run();
    const std::function<Time()> m_fnNow;
    Socket m_tWakeUp, m_tWoken;
    std::vector<std::function<void()>> m_aPosted;
    Time m_tNext{};
    bool m_bStop = false;
    std::unique_lock<std::mutex>* m_pLock = nullptr;
    std::thread m_tThread;
};

}  // namespace Win32Posix::Wifi::Half

#endif
