// Wi-Fi play: what the gate's tests put in the place of the disk, the phone, the search, the 1.14d server and its clients. For one source file of a program.
#pragma once

#if D2_WIFI_PLAY

#include <arpa/inet.h>
#include <net/if.h>
#include <poll.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <cstring>
#include <map>
#include <mutex>
#include <set>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include "Source/StormMac/Win32Posix/Tests/WifiEmpty.h"
#include "Source/StormMac/Win32Posix/WifiGuest.h"
#include "Source/StormMac/Win32Posix/WifiHost.h"
#include "Source/StormMac/Win32Posix/WifiTables.h"

// Win32Posix::Check is a namespace.
#undef CHECK
#define CHECK(bCondition) ::Check((bCondition), __FILE__, __LINE__, #bCondition)

// The game's own, Fog/Src/D2Net.cpp.
namespace Fog::Src::D2Net {
void SentPacketLogClear();
uint32_t CompressPacket(char* pBuffer, uint32_t nBufferSize, char* pBytes, uint32_t nBytesSize);
int32_t DecompressPacket(char* pBuffer, uint32_t nBufferSize, char* pBytes, uint32_t nBytesSize);
}  // namespace Fog::Src::D2Net

namespace Win32Posix::Wifi::Half {
inline std::atomic<int64_t> g_nJump{0};  // ms
inline std::atomic<int> g_nReadings{0};  // from this many readings on, the clock is a minute further
inline Time TestNow() {
    if (g_nReadings > 0 && --g_nReadings == 0)
        g_nJump += 60500;
    return BootNow() + milliseconds(g_nJump);
}
}  // namespace Win32Posix::Wifi::Half

namespace Win32Posix::Wifi {

constexpr uint32_t kHere = 0x7F000001;
using Id = std::array<uint8_t, 16>;

inline uint32_t Number(const Bytes& a, size_t n) { return uint32_t(a[n]) | uint32_t(a[n + 1]) << 8 | uint32_t(a[n + 2]) << 16 | uint32_t(a[n + 3]) << 24; }
inline void SetNumber(Bytes* pa, size_t n, uint32_t nValue) {
    for (size_t i = 0; i < 4; i++)
        (*pa)[n + i] = uint8_t(nValue >> 8 * i);
}

// A character: the fields the gate reads, and one number that stands for all it has.
constexpr size_t kValueAt = 0x140;
inline Bytes Character(const std::string& sName, uint32_t nValue = 0) {
    Bytes a(0x150);
    memcpy(a.data() + 0x14, sName.data(), sName.size());
    a[0x24] = 0x20;
    a[0x28] = 3;
    a[0x2B] = 30;
    SetNumber(&a, 0x2C, uint32_t(1000 + sName.size()));
    SetNumber(&a, kValueAt, nValue);
    return a;
}
inline Owner OwnerOf(const Bytes& a) { return {reinterpret_cast<const char*>(a.data()) + 0x14, a[0x28], Number(a, 0x2C)}; }

// While it is above 0 on a thread, the n-th "new" there finds no memory; WifiGateTest.cpp has the "new" for it.
inline thread_local long t_nNoMemoryAt = 0;

// ---- the disks of all phones, and what goes wrong with them ----

struct Disks {
    std::mutex t;
    // guests
    struct Note {
        Secret tCollect;
        uint32_t nWritten = 0;
        std::string sCharacter;
        uint64_t nHosting = 1;
        uint32_t nSeat = 1;
    };
    std::map<std::string, Bytes> aFiles;
    std::map<uint64_t, Note> aNotes;  // by hosting and character
    std::set<std::string> aLocked;
    std::map<std::string, int> aLocks;
    int nBeforeSending = 0, nFailSendingAt = 0, nWriteMs = 0, nNoteMs = 0, nKeptLonger = 0, nAllConfirmed = 0;
    Loss tLoss;
    bool bCantNote = false;
    SaveState eArrives = SaveState::Written;
    Collected::What eWeighs = Collected::Delivered;
    // hosts
    struct Kept {
        Secret tCollect;
        Owner tOwner;
        Packed tPacked;
    };
    std::map<Id, Kept> aKept;
    bool bFull = false, bTakesNone = false, bHoldDisk = false, bHasNewer = false, bNeverConfirmed = false, bNoMemory = false, bTakenLater = false;
    int nLater = 0, nNotTaken = 0, nCheckMs = 0;
    std::atomic<int> nFrameMs{0};
    std::vector<std::pair<uint32_t, uint32_t>> aFrames;  // number, seats
    // the phone
    std::vector<Interface> aInterfaces{{"lo", kHere, 0xFF000000, false, 0}};
    std::vector<std::pair<Device::Need, int>> aHolds;  // the host's
    int nGuestHolds = 0;
    std::atomic<uint32_t> nNextAddress{0x7F010001}, nFixedAddress{0};
    std::atomic<int> nAnswerers{0};
    std::atomic<bool> bHoldNetwork{false}, bPortTaken{false}, bNoPortAnswers{false}, bHoldAnswerer{false};
    // the tables
    std::atomic<int> nLoads{0}, nFailingLoads{0};
};
inline Disks g;
using Guard = std::lock_guard<std::mutex>;

inline uint64_t NoteId(uint64_t nHosting, const std::string& sName) { return nHosting ^ std::hash<std::string>()(sName); }

inline uint32_t FileValue(const std::string& sName) {
    const Guard tLock(g.t);
    return g.aFiles.count(sName) ? Number(g.aFiles[sName], kValueAt) : 0;
}
inline size_t Notes() {
    const Guard tLock(g.t);
    return g.aNotes.size();
}
inline size_t KeptSaves() {
    const Guard tLock(g.t);
    return g.aKept.size();
}

#if !D2_WIFI_GATE_SAVES  // else the real ones are there

// ---- HostSaves ----

struct HostSaves::Impl {
    struct Seat {
        bool bUsed = false, bLeft = false;
        Owner tOwner;
        Secret tCollect;
        Packed tNewest;
        uint32_t nLast = 0, nSent = 0, nWritten = 0;
        bool bTooLarge = false;
        SaveState eFail = SaveState::None;
        Half::Time tFail{};
    } aSeats[kMostPlayers];
    uint64_t nHosting = 0;
    uint32_t nFrame = 0;
    std::string sOwn;
    bool bEnded = false;  // from then on it answers nothing and takes nothing
};
HostSaves::HostSaves() : m_p(std::make_unique<Impl>()) {}
HostSaves::~HostSaves() = default;
bool HostSaves::Begin(uint64_t nHosting, const std::string& sCharacter, bool, Bundle* ptOwn, Verdict* peVerdict, std::string*) {
    const Guard tLock(g.t);
    if (!g.aFiles.count(sCharacter)) {
        *peVerdict = Verdict::BadSave;
        return false;
    }
    m_p->nHosting = nHosting;
    m_p->sOwn = sCharacter;
    ptOwn->aCharacter = g.aFiles[sCharacter];
    m_p->aSeats[0].bUsed = true;
    return true;
}
bool HostSaves::Check(const Bundle& t, Owner* ptOwner, Verdict* peVerdict) {
    CHECK(t.aCharacter.size() >= 0x14F);
    int nMs;
    {
        const Guard tLock(g.t);
        nMs = g.nCheckMs;
    }
    usleep(useconds_t(nMs) * 1000);
    *ptOwner = OwnerOf(t.aCharacter);
    *peVerdict = Verdict::BadSave;
    return Number(t.aCharacter, kValueAt) != 0xBAD;
}
bool HostSaves::Joined(int nSeat, const Owner& tOwner, const Bundle&, const Secret& tCollect) {
    const Guard tLock(g.t);
    if (g.bNoMemory)
        return false;
    m_p->aSeats[nSeat] = {};
    m_p->aSeats[nSeat].bUsed = true;
    m_p->aSeats[nSeat].tOwner = tOwner;
    m_p->aSeats[nSeat].tCollect = tCollect;
    return true;
}
uint32_t HostSaves::Frame(std::vector<Taken> aEverybody) {
    struct Untouched {  // the real one looks after itself
        const long nWas = std::exchange(t_nNoMemoryAt, 0);
        ~Untouched() { t_nNoMemoryAt = nWas; }
    } const tUntouched;
    usleep(useconds_t(1000 * g.nFrameMs));
    const Guard tLock(g.t);
    if (m_p->bEnded || g.bTakesNone)
        return 0;
    if (g.bFull) {
        g.nNotTaken++;
        return 0;
    }
    m_p->nFrame++;
    uint32_t nSeats = 0;
    for (Taken& t : aEverybody) {
        Impl::Seat& s = m_p->aSeats[t.nSeat];
        if (!s.bUsed || s.bLeft)
            continue;
        nSeats |= 1u << t.nSeat;
        s.bTooLarge = t.bTooLarge;
        if (t.bTooLarge)
            continue;
        s.nLast = m_p->nFrame;
        if (t.nSeat == 0) {
            g.aFiles[m_p->sOwn] = t.aCharacter;
            continue;
        }
        Bundle b;
        b.nHosting = m_p->nHosting;
        b.nSeat = uint32_t(t.nSeat);
        b.nNumber = b.nFrame = m_p->nFrame;
        b.aCharacter = std::move(t.aCharacter);
        const auto pa = std::make_shared<Bytes>();
        CHECK(Pack(&b, pa.get()));
        s.tNewest = {b.nNumber, pa};
        g.aKept[s.tCollect.aId] = {s.tCollect, s.tOwner, s.tNewest};
    }
    g.aFrames.push_back({m_p->nFrame, nSeats});
    return m_p->nFrame;
}
void HostSaves::Leaves(int nSeat) {
    const Guard tLock(g.t);
    Impl::Seat& s = m_p->aSeats[nSeat];
    s.bLeft = true;
    Bundle b;
    if (g.bTakenLater && s.tNewest.pa && Unpack(s.tNewest.pa->data(), s.tNewest.pa->size(), &b) == Reading::Good) {
        b.nNumber = b.nFrame = s.nLast = ++m_p->nFrame;
        const auto pa = std::make_shared<Bytes>();
        CHECK(Pack(&b, pa.get()));
        s.tNewest = {b.nNumber, pa};
        g.aKept[s.tCollect.aId] = {s.tCollect, s.tOwner, s.tNewest};
    }
}
Packed HostSaves::ToSend(int nSeat) {
    const Guard tLock(g.t);
    Impl::Seat& s = m_p->aSeats[nSeat];
    const bool bAgain = (s.eFail == SaveState::NoSpace || s.eFail == SaveState::WriteFailed) && Half::TestNow() - s.tFail >= kDiskFullRetry;
    if (g.bHoldDisk || !s.tNewest.pa || s.nWritten >= s.tNewest.nNumber || (s.nSent >= s.tNewest.nNumber && !bAgain))
        return {};
    s.eFail = SaveState::None;
    s.nSent = s.tNewest.nNumber;
    return s.tNewest;
}
void HostSaves::Confirmed(int nSeat, uint32_t nUpTo) {
    const Guard tLock(g.t);
    Impl::Seat& s = m_p->aSeats[nSeat];
    s.nWritten = std::max(s.nWritten, std::min(nUpTo, s.nSent));
    if (s.nWritten >= s.nLast && !g.bNeverConfirmed)
        g.aKept.erase(s.tCollect.aId);
}
void HostSaves::Failed(int nSeat, uint32_t nNumber, SaveState eWhy) {
    const Guard tLock(g.t);
    Impl::Seat& s = m_p->aSeats[nSeat];
    if (nNumber > s.nWritten && nNumber <= s.nSent) {
        s.eFail = eWhy;
        s.tFail = Half::TestNow();
    }
}
SaveInfo HostSaves::StateOf(int nSeat) {
    const Guard tLock(g.t);
    const Impl::Seat& s = m_p->aSeats[nSeat];
    SaveInfo t;
    if (m_p->bEnded)
        return t;
    t.nNumber = s.nLast;
    t.nOnDisk = g.bHoldDisk ? 0 : s.nLast;
    t.nWritten = nSeat == 0 ? t.nOnDisk : s.nWritten;
    t.eState = s.bTooLarge ? SaveState::TooLarge : g.bFull ? SaveState::HostIsFull : !s.nLast ? SaveState::None : t.nWritten >= s.nLast ? SaveState::Written : SaveState::OnHost;
    return t;
}
bool HostSaves::IsFull() {
    const Guard tLock(g.t);
    return g.bFull;
}
bool HostSaves::AllConfirmed(int nSeat) {
    const Guard tLock(g.t);
    const Impl::Seat& s = m_p->aSeats[nSeat];
    return !m_p->bEnded && !g.bNeverConfirmed && !g.bHoldDisk && (nSeat == 0 || s.nWritten >= s.nLast);
}
bool HostSaves::FindKey(const Id& aId, std::array<uint8_t, 32>* paKey) {
    const Guard tLock(g.t);
    for (const Impl::Seat& s : m_p->aSeats)
        if (s.bUsed && s.tCollect.aId == aId && aId != Id{})
            return *paKey = s.tCollect.aKey, true;
    const auto it = g.aKept.find(aId);
    return it != g.aKept.end() && (*paKey = it->second.tCollect.aKey, true);
}
Keeps HostSaves::Kept(const Id& aId, uint32_t nWritten, Packed* ptPacked) {
    const Guard tLock(g.t);
    if (g.nLater != 0) {
        g.nLater -= g.nLater > 0;
        return Keeps::Later;
    }
    const auto it = g.aKept.find(aId);
    if (it == g.aKept.end())
        return Keeps::Nothing;
    if (it->second.tPacked.nNumber <= nWritten)
        return g.aKept.erase(it), Keeps::Nothing;
    *ptPacked = it->second.tPacked;
    return Keeps::Bundle;
}
void HostSaves::KeptDone(const Id& aId, uint32_t nUpTo, bool) {
    const Guard tLock(g.t);
    const auto it = g.aKept.find(aId);
    if (it != g.aKept.end() && it->second.tPacked.nNumber <= nUpTo)
        g.aKept.erase(it);
}
bool HostSaves::HasNewer(const Owner&) {
    const Guard tLock(g.t);
    return g.bHasNewer;
}
void HostSaves::KeepLonger() {
    const Guard tLock(g.t);
    g.nKeptLonger++;
}
void HostSaves::End() {
    const Guard tLock(g.t);
    m_p->bEnded = true;
    for (Impl::Seat& s : m_p->aSeats)
        s = {};
}

// ---- GuestSaves ----

struct GuestSaves::Impl {
    std::string sCharacter;
    uint64_t nNote = 0;
    Bundle tWeighed;
};
GuestSaves::GuestSaves() : m_p(std::make_unique<Impl>()) {}
GuestSaves::~GuestSaves() = default;
bool GuestSaves::Begin(const std::string& sCharacter, bool, Bundle* ptZero, Verdict* peVerdict, std::string* psWhy) {
    const Guard tLock(g.t);
    *peVerdict = Verdict::BadSave;
    if (!g.aFiles.count(sCharacter))
        return false;
    if (!g.aLocked.insert(sCharacter).second) {
        *peVerdict = Verdict::Failed;
        *psWhy = "locked";
        return false;
    }
    g.aLocks[sCharacter]++;
    m_p->sCharacter = sCharacter;
    ptZero->aCharacter = g.aFiles[sCharacter];
    return true;
}
bool GuestSaves::MakeNote(const Game&, uint64_t nHosting, uint32_t nSeat, const Secret& tCollect) {
    int nMs;
    {
        const Guard tLock(g.t);
        nMs = g.nNoteMs;
    }
    usleep(useconds_t(nMs) * 1000);
    const Guard tLock(g.t);
    if (g.bCantNote)
        return false;
    m_p->nNote = NoteId(nHosting, m_p->sCharacter);
    g.aNotes[m_p->nNote] = {tCollect, 0, m_p->sCharacter, nHosting, nSeat};
    return true;
}
bool GuestSaves::BeforeSending(const uint8_t*, size_t) {
    const Guard tLock(g.t);
    return ++g.nBeforeSending != g.nFailSendingAt;
}
SaveState GuestSaves::Arrived(const Bundle& t) {
    int nMs;
    {
        const Guard tLock(g.t);
        nMs = g.nWriteMs;
    }
    usleep(useconds_t(nMs) * 1000);
    const Guard tLock(g.t);
    if (g.eArrives != SaveState::Written)
        return g.eArrives;
    const Disks::Note& tNote = g.aNotes[m_p->nNote];
    if (t.aCharacter.size() < 0x150 || OwnerOf(t.aCharacter).sName != m_p->sCharacter || t.nHosting != tNote.nHosting || t.nSeat != tNote.nSeat)
        return SaveState::Refused;
    CHECK(t.nNumber > g.aNotes[m_p->nNote].nWritten);
    g.aFiles[m_p->sCharacter] = t.aCharacter;
    g.aNotes[m_p->nNote].nWritten = t.nNumber;
    return SaveState::Written;
}
bool GuestSaves::Open(uint64_t nNote, Secret* ptCollect, uint32_t* pnWritten, Print*, Print*, std::string*) {
    const Guard tLock(g.t);
    const auto it = g.aNotes.find(nNote);
    if (it == g.aNotes.end())
        return false;
    m_p->nNote = nNote;
    m_p->sCharacter = it->second.sCharacter;
    *ptCollect = it->second.tCollect;
    *pnWritten = it->second.nWritten;
    return true;
}
Collected GuestSaves::Weigh(const Bundle& t, uint64_t) {
    m_p->tWeighed = t;
    Collected tResult;
    {
        const Guard tLock(g.t);
        const Disks::Note& tNote = g.aNotes[m_p->nNote];
        tResult.eWhat = t.nHosting == tNote.nHosting && t.nSeat == tNote.nSeat ? g.eWeighs : Collected::Failed;
    }
    return tResult.eWhat == Collected::Delivered ? Decide(Choice::Take) : tResult;
}
Collected GuestSaves::Decide(Choice eChoice) {
    const Guard tLock(g.t);
    Collected t;
    t.eWhat = eChoice == Choice::Take ? Collected::Delivered : eChoice == Choice::Drop ? Collected::Dropped : Collected::NotNow;
    if (eChoice == Choice::Take) {
        g.aFiles[m_p->sCharacter] = m_p->tWeighed.aCharacter;
        g.aNotes[m_p->nNote].nWritten = m_p->tWeighed.nNumber;
    }
    return t;
}
Loss GuestSaves::LastLoss() {
    const Guard tLock(g.t);
    return g.tLoss;
}
void GuestSaves::KeepLonger(uint64_t) {
    const Guard tLock(g.t);
    g.nKeptLonger++;
}
void GuestSaves::AllConfirmed(uint32_t nUpTo) {
    const Guard tLock(g.t);
    g.nAllConfirmed++;
    const auto it = g.aNotes.find(m_p->nNote);
    if (it != g.aNotes.end() && it->second.nWritten <= nUpTo)
        g.aNotes.erase(it);
}
void GuestSaves::End() {
    const Guard tLock(g.t);
    if (g.aLocks[m_p->sCharacter] > 0) {
        g.aLocks[m_p->sCharacter]--;
        g.aLocked.erase(m_p->sCharacter);
    }
}

#endif

// ---- the phone, the search, the tables ----

std::vector<Interface> Device::Interfaces() {
    while (g.bHoldNetwork)
        usleep(500);
    const Guard tLock(g.t);
    return g.aInterfaces;
}
inline bool BindTo(int nSocket, uint32_t nAddress) {
    sockaddr_in t{};
    t.sin_family = AF_INET;
    t.sin_addr.s_addr = htonl(nAddress);
    return bind(nSocket, reinterpret_cast<const sockaddr*>(&t), sizeof t) == 0;
}
// Every connection comes from an address of its own, unless a test wants one.
bool Device::Bind(int nSocket, const Interface&) {
    const uint32_t nFixed = g.nFixedAddress;
    return BindTo(nSocket, nFixed ? nFixed : g.nNextAddress++);
}
void Device::Hold(Holder eWho, Need eNeed, int nSeconds) {
    const Guard tLock(g.t);
    if (eWho == Holder::Finder)
        return;
    CHECK((eWho == Holder::Guest) == (eNeed == Need::Playing) || eNeed == Need::None);
    if (eWho == Holder::Guest) {
        g.nGuestHolds += eNeed == Need::Playing;
        return;
    }
    g.aHolds.push_back({eNeed, nSeconds});
}
#if !D2_WIFI_GATE_FINDS  // else the real search is there
struct Answerer::Impl {
    bool bRuns = false;
};
Answerer::Answerer() : m_p(std::make_unique<Impl>()) {}
Answerer::~Answerer() { Stop(); }
uint16_t Answerer::Start(const Interface&, std::function<Game()> fnNow, uint16_t nOther) {
    CHECK(fnNow().nPort == nOther && nOther != 0);
    while (g.bHoldAnswerer)
        usleep(500);
    const uint16_t nPort = g.bNoPortAnswers || (g.bPortTaken && nOther == kPort) ? 0 : g.bPortTaken ? nOther : kPort;
    if (nPort != 0)
        g.nAnswerers += !std::exchange(m_p->bRuns, true);
    return nPort;
}
void Answerer::Stop() { g.nAnswerers -= std::exchange(m_p->bRuns, false); }
#endif

const Played& WhatIsPlayed() {
    static const Played s_t{"Diablo II", "", ""};
    return s_t;
}
std::shared_ptr<const Check::ItemTables> LoadTables(std::string* psWhy) {
    g.nLoads++;
    usleep(20000);
    if (g.nFailingLoads > 0) {
        g.nFailingLoads--;
        *psWhy = "no tables";
        return nullptr;
    }
    const auto p = std::make_shared<int>(7);
    return {p, reinterpret_cast<const Check::ItemTables*>(p.get())};
}
Print SumOf(const Check::ItemTables& t) {
    Print a{};
    a[0] = uint8_t(reinterpret_cast<const int&>(t));
    return a;
}

}  // namespace Win32Posix::Wifi

namespace Win32Posix::Wifi::Half {

template <class F> bool Soon(const F& fn, int nMs = 8000) {
    for (const Time tEnd = BootNow() + milliseconds(nMs); BootNow() < tEnd; usleep(1000))
        if (fn())
            return true;
    return fn();
}

// ---- the 1.14d server, as the engine will use the gate ----

inline Bytes Frame(Bytes aPlain) {
    Bytes a(1100);
    const uint32_t n = Fog::Src::D2Net::CompressPacket(reinterpret_cast<char*>(a.data()) + 2, 1032, reinterpret_cast<char*>(aPlain.data()), uint32_t(aPlain.size()));
    a.resize(n + 2);
    if (n + 1 < 0xF0) {
        a.erase(a.begin());
        a[0] = uint8_t(n + 1);
    } else {
        a[0] = uint8_t((n + 2) >> 8 | 0xF0);
        a[1] = uint8_t(n + 2);
    }
    return a;
}

// Chat from the server, with a text of nText letters.
inline Bytes Said(const std::string& sText) {
    Bytes a(10);
    a[0] = 0x26;
    for (const char c : std::string("Bram"))
        a.push_back(uint8_t(c));
    a.push_back(0);
    a.insert(a.end(), sText.begin(), sText.end());
    a.push_back(0);
    return a;
}

class Server {
public:
    struct Player {
        int nSeat;
        Socket t;
        Bytes aCharacter, aIn;
        bool bIn = false, bBlocked = false;
        int nMessages = 0;
        Bytes aOut;
    };

    explicit Server(HostHalf& tHost) : m_tHost(tHost), m_tThread([this] { Run(), m_bOver = true; }) {}
    ~Server() {
        m_bQuit = true;
        m_tThread.join();
    }
    std::atomic<bool> m_bEcho{false}, m_bQuit{false}, m_bOver{false}, m_bEnded{false}, m_bStuck{false}, m_bDeaf{false};  // deaf: it saves, but reads nothing
    std::atomic<int> m_nPlayers{0}, m_nIn{0}, m_nStops{0}, m_nCommits{0}, m_nLeft{0}, m_nTooLargeSeat{-1}, m_nKickSeat{-1}, m_nRefuseSeat{-1}, m_nNoMemoryAt{0};
    std::atomic<bool> m_bAskedForMemory{false};
    std::atomic<int> m_nRefusedMs{0}, m_nStuckTurns{0};
    // Returns once the turn that was under way is over.
    void Stick() {
        const int nBefore = m_nStuckTurns;
        m_bStuck = true;
        CHECK(Soon([&] { return m_nStuckTurns > nBefore; }));
    }
    std::atomic<bool> m_bWordFirst{false}, m_bSaysSo{false};
    std::atomic<int> m_nFlood{0};  // chat lines for everybody at once
    static inline std::function<void(Bytes*, uint32_t)> m_fnPlay = [](Bytes* pa, uint32_t n) { SetNumber(pa, kValueAt, n); };
    int SocketOf(const std::string& sName) {
        const Guard tLock(m_t);
        for (const Player& p : m_a)
            if (OwnerOf(p.aCharacter).sName == sName)
                return p.t.Get();
        return -1;
    }
    uint32_t ValueOf(const std::string& sName) {
        const Guard tLock(m_t);
        for (const Player& p : m_a)
            if (OwnerOf(p.aCharacter).sName == sName)
                return Number(p.aCharacter, kValueAt);
        return 0;
    }

private:
    void Say(Player* pt, const Bytes& a) {
        pt->aOut.insert(pt->aOut.end(), a.begin(), a.end());
        while (!pt->aOut.empty()) {
            const ssize_t n = send(pt->t.Get(), pt->aOut.data(), pt->aOut.size(), MSG_DONTWAIT | MSG_NOSIGNAL);
            if (n <= 0)
                return;
            pt->aOut.erase(pt->aOut.begin(), pt->aOut.begin() + n);
        }
    }
    void Commit() {
        std::vector<Taken> a;
        for (const Player& p : m_a) {
            Taken t;
            t.nSeat = p.nSeat;
            t.aCharacter = p.aCharacter;
            if ((t.bTooLarge = m_nTooLargeSeat == p.nSeat))
                t.aCharacter.clear();
            a.push_back(std::move(t));
        }
        t_nNoMemoryAt = m_nNoMemoryAt;
        const uint32_t nNumber = m_tHost.Commit(std::move(a));
        m_bAskedForMemory = m_bAskedForMemory || t_nNoMemoryAt != m_nNoMemoryAt;
        t_nNoMemoryAt = 0;
        m_nCommits += nNumber != 0;
    }
    // As the server does it when the game can't load a character; the gate may see the refusal, the closed socket or the word first.
    void Refuse(std::vector<Player>::iterator it) {
        const int nSeat = m_nRefuseSeat.exchange(-1);
        m_tHost.CantLoad(nSeat);
        if (m_bSaysSo)
            Say(&*it, Frame({0xB4, 1, 0, 0, 0}));
        if (m_bWordFirst) {
            m_tHost.Fault(nSeat, "test");
            usleep(50000);
        }
        m_a.erase(it);
        usleep(useconds_t(m_nRefusedMs * 1000));
        if (!m_bWordFirst)
            m_tHost.Fault(nSeat, "test");
    }
    // False: this player leaves.
    bool Read(Player* pt) {
        uint8_t a[4096];
        for (;;) {
            const ssize_t n = recv(pt->t.Get(), a, sizeof a, MSG_DONTWAIT);
            if (n == 0)
                return false;
            if (n < 0)
                return errno == EAGAIN;
            pt->aIn.insert(pt->aIn.end(), a, a + n);
            while (!pt->aIn.empty()) {
                const uint8_t nKind = pt->aIn[0];
                const size_t nSize = nKind == 0x67 ? 46 : nKind == 0x68 ? 37 : nKind == 0x6D ? 13 : nKind == 1 || nKind == 0x17 ? 5 : 1;
                if (pt->aIn.size() < nSize)
                    break;
                pt->nMessages++;
                if (nKind == 0x67 || nKind == 0x68)
                    Say(pt, Frame(Said("welcome")));
                if (nKind == 0x6B && !std::exchange(pt->bIn, true))
                    m_nIn++;
                if (nKind == 1 || nKind == 0x17) {
                    m_fnPlay(&pt->aCharacter, Number(pt->aIn, 1));
                    if (m_bEcho)
                        Say(pt, Frame(Said(std::to_string(Number(pt->aIn, 1)))));
                }
                pt->aIn.erase(pt->aIn.begin(), pt->aIn.begin() + ptrdiff_t(nSize));
                if (nKind == 0x69) {
                    Say(pt, {0xB0});
                    return false;
                }
            }
        }
    }
    void Run() {
        World eBefore = World::Runs;
        while (!m_bQuit) {
            usleep(2000);
            if (m_bStuck) {
                m_nStuckTurns++;
                continue;
            }
            const World eNow = m_tHost.Wanted();
            const Guard tLock(m_t);
            for (Arrival t = m_tHost.TakeArrival(); t.nSocket >= 0; t = m_tHost.TakeArrival()) {
                m_a.push_back({t.nSeat, Socket(t.nSocket), std::move(t.tBundle.aCharacter), {}, false, false, 0, {}});
                m_nPlayers++;
                Say(&m_a.back(), {0xAF, 1});
            }
            if (eNow != World::Stop || eBefore != World::Stop) {
                if (const auto it = std::find_if(m_a.begin(), m_a.end(), [this](Player& p) { return p.nSeat == m_nRefuseSeat && Read(&p) && p.bIn; }); it != m_a.end())
                    Refuse(it);
                std::vector<int> aLeave;
                for (Player& p : m_a)
                    if ((!m_bDeaf && !Read(&p)) || m_nKickSeat == p.nSeat)
                        aLeave.push_back(p.nSeat);
                if (!aLeave.empty())
                    Commit();
                for (const int n : aLeave) {
                    const auto it = std::find_if(m_a.begin(), m_a.end(), [n](const Player& p) { return p.nSeat == n; });
                    m_a.erase(it);
                    m_nLeft++;
                }
            }
            for (int i = 0, nFlood = m_nFlood.exchange(0); i < nFlood; i++)
                for (Player& p : m_a)
                    Say(&p, Frame(Said(std::string(200, 'x'))));
            for (Player& p : m_a)
                Say(&p, {});
            if (eNow == World::Runs) {
                if (m_tHost.SaveWanted())
                    Commit();
            } else if (eNow != eBefore) {
                Commit();
                if (eNow == World::End)
                    m_a.clear();
                m_nStops++;
                m_tHost.HasStopped();
                if (eNow == World::End) {
                    m_bEnded = true;
                    return;
                }
            }
            eBefore = eNow;
        }
    }

    HostHalf& m_tHost;
    std::mutex m_t;
    std::vector<Player> m_a;
    std::thread m_tThread;
};

// ---- a 1.14d client ----

class Client {
public:
    void Open(int nSocket) {
        m_t = Socket(nSocket);
        m_tStream = ServerStream();
        m_aSaid.clear();
        m_bEnded = false;
    }
    bool IsOpen() const { return m_t.IsOpen(); }
    void Close() { m_t.Close(); }
    bool Send(const Bytes& a) { return send(m_t.Get(), a.data(), a.size(), MSG_NOSIGNAL) == ssize_t(a.size()); }
    bool Logon(const std::string& sName, bool bHost) {
        Bytes a(bHost ? 46 : 37);
        a[0] = bHost ? 0x67 : 0x68;
        if (bHost) {
            a[0x12] = 3;
        } else {
            a[5] = 1;
            a[7] = 3;
            a[8] = 14;
        }
        memcpy(&a[0x15], sName.data(), sName.size());
        return Send(a);
    }
    bool Enter() { return Send({0x6B}); }
    bool Walk(uint32_t n) { return Say(1, n); }
    bool Drop(uint32_t n) { return Say(0x17, n); }  // as a walk, but an item moves
    bool Say(uint8_t nKind, uint32_t n) {
        Bytes a(5);
        a[0] = nKind;
        SetNumber(&a, 1, n);
        return Send(a);
    }
    bool Leave() { return Send({0x69}); }
    // What came since; a refused or cut stream is a failure of the gate.
    void Pump() {
        uint8_t a[4096];
        ssize_t n;
        while (m_t.IsOpen() && !m_bEnded && (n = recv(m_t.Get(), a, sizeof a, MSG_DONTWAIT)) >= 0) {
            const auto fnMessage = [this](const uint8_t* p, size_t nSize) {
                if (nSize > 15 && p[0] == 0x26)
                    m_aSaid.push_back(reinterpret_cast<const char*>(p) + 15);
            };
            if (n == 0) {
                m_bEnded = true;
                CHECK(m_tStream.End([](const uint8_t*, size_t) {}, fnMessage));
            } else {
                CHECK(m_tStream.Take(a, size_t(n), [](const uint8_t*, size_t) {}, fnMessage));
            }
        }
    }
    bool Heard(const std::string& s) {
        Pump();
        return std::find(m_aSaid.begin(), m_aSaid.end(), s) != m_aSaid.end();
    }
    bool HasEnded() {
        Pump();
        return m_bEnded;
    }
    std::vector<std::string> m_aSaid;

private:
    Socket m_t;
    ServerStream m_tStream;
    bool m_bEnded = false;
};

// ---- the way between two phones, which can break ----

class Relay {
public:
    explicit Relay(uint16_t nTo) : m_nTo(nTo) {
        m_tListen = Socket(socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0));
        CHECK(BindTo(m_tListen.Get(), kHere) && listen(m_tListen.Get(), 16) == 0);
        sockaddr_in t{};
        socklen_t n = sizeof t;
        CHECK(getsockname(m_tListen.Get(), reinterpret_cast<sockaddr*>(&t), &n) == 0);
        m_nPort = ntohs(t.sin_port);
        m_tThread = std::thread([this] { Run(); });
    }
    ~Relay() {
        m_bQuit = true;
        m_tThread.join();
    }
    uint16_t Port() const { return m_nPort; }
    std::atomic<int64_t> m_aCutAt[2]{{-1}, {-1}};  // bytes, 0: to the host, 1: to the guest; -1: never
    std::atomic<int64_t> m_aPassed[2]{{0}, {0}};
    std::mutex m_tTape;
    Bytes m_aTape;                     // what guests sent
    std::atomic<bool> m_bHang{false};  // a cut is silence, not an end
    std::atomic<bool> m_bCutNow{false}, m_bStopGuest{false};
    std::atomic<int> m_nCut{0}, m_nOpened{0}, m_nForged{0};
    // A stranger in the middle keeps the guest's handshake message of this kind, and sends an alert in the other side's name.
    std::atomic<int> m_nForgeAt{0}, m_nAlert{0};
    std::atomic<bool> m_bForgeToHost{false};

private:
    struct Way {
        Socket a[2];  // from the guest, to the host
        bool bCut = false;
    };
    void Run() {
        std::vector<Way> aWays;
        while (!m_bQuit) {
            std::vector<pollfd> aPoll{{m_tListen.Get(), POLLIN, 0}};
            for (const Way& w : aWays)
                for (int i = 0; i < 2; i++)
                    aPoll.push_back({w.bCut || (i == 1 && m_bStopGuest) ? -1 : w.a[i].Get(), POLLIN, 0});
            poll(aPoll.data(), aPoll.size(), 2);
            const size_t nWays = aWays.size();
            if (aPoll[0].revents) {
                Way w;
                w.a[0] = Socket(accept4(m_tListen.Get(), nullptr, nullptr, SOCK_CLOEXEC));
                w.a[1] = Socket(socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, 0));
                sockaddr_in t{};
                t.sin_family = AF_INET;
                t.sin_addr.s_addr = htonl(kHere);
                t.sin_port = htons(m_nTo);
                CHECK(BindTo(w.a[1].Get(), g.nNextAddress++));
                if (connect(w.a[1].Get(), reinterpret_cast<const sockaddr*>(&t), sizeof t) == 0) {
                    m_nOpened++;
                    aWays.push_back(std::move(w));
                }
            }
            const bool bAll = m_bCutNow.exchange(false);
            for (size_t i = 0; i < nWays; i++) {
                Way& w = aWays[i];
                if (bAll)
                    Cut(&w);
                for (int nFrom = 0; nFrom < 2 && !w.bCut; nFrom++)
                    if (aPoll[1 + 2 * i + size_t(nFrom)].revents)
                        PassOn(&w, nFrom);
            }
        }
    }
    void Cut(Way* pw) {
        if (std::exchange(pw->bCut, true))
            return;
        m_nCut++;
        if (!m_bHang)
            for (Socket& t : pw->a)
                t.Close();
    }
    static bool Has(const uint8_t* p, size_t n, uint8_t nMessage) {
        for (size_t i = 0; i + 5 < n; i++)
            if (p[i] == 0x16 && p[i + 1] == 3 && p[i + 2] <= 3 && p[i + 5] == nMessage)
                return true;
        return false;
    }
    void PassOn(Way* pw, int nFrom) {
        uint8_t a[8192];
        const int64_t nCutAt = m_aCutAt[nFrom], nRoom = nCutAt < 0 ? int64_t(sizeof a) : nCutAt - m_aPassed[nFrom];
        if (nRoom <= 0)
            return Cut(pw);
        const ssize_t n = recv(pw->a[nFrom].Get(), a, size_t(std::min<int64_t>(nRoom, sizeof a)), 0);
        if (n <= 0) {
            shutdown(pw->a[1 - nFrom].Get(), SHUT_WR);
            pw->a[nFrom].Close();
            pw->bCut |= !pw->a[1 - nFrom].IsOpen();
            return;
        }
        m_aPassed[nFrom] += n;
        if (nFrom == 0 && m_nForgeAt != 0 && Has(a, size_t(n), uint8_t(m_nForgeAt))) {
            const uint8_t aAlert[] = {0x15, 3, 3, 0, 2, 2, uint8_t(m_nAlert)};
            CHECK(send(pw->a[m_bForgeToHost ? 1 : 0].Get(), aAlert, sizeof aAlert, MSG_NOSIGNAL) == sizeof aAlert);
            pw->a[m_bForgeToHost ? 0 : 1].Close();
            pw->bCut = true;
            m_nForged++;
            return;
        }
        if (nFrom == 0) {
            const Guard tLock(m_tTape);
            m_aTape.insert(m_aTape.end(), a, a + n);
        }
        for (ssize_t nAt = 0; nAt < n;) {
            const ssize_t nSent = send(pw->a[1 - nFrom].Get(), a + nAt, size_t(n - nAt), MSG_NOSIGNAL);
            if (nSent <= 0)
                return Cut(pw);
            nAt += nSent;
        }
    }
    const uint16_t m_nTo;
    uint16_t m_nPort = 0;
    Socket m_tListen;
    std::atomic<bool> m_bQuit{false};
    std::thread m_tThread;
};

// ---- the two halves ----

inline Game OurGame() {
    Game t;
    t.sHost = "Bram";
    t.sGame = "Diablo II";
    t.sAppVersion = "1.2.3";
    t.nProtocol = kProtocol;
    t.nRules = kRules;
    t.tData[0] = 7;
    t.nMaxPlayers = 8;
    t.bExpansion = true;
    return t;
}

// The host's phone, from Open on.
struct Hosting {
    std::unique_ptr<HostHalf> p;
    std::unique_ptr<Server> pServer;
    Client tOwn;
    Verdict eOpened = Verdict::Failed;
    std::vector<Event> aEvents;

    const std::string sName;

    explicit Hosting(bool bPin = true, Game tGame = OurGame(), const std::string& s = "Bram") : sName(s) {
        {
            const Guard tLock(g.t);
            g.aFiles[sName] = Character(sName, 1);
        }
        p = std::make_unique<HostHalf>(tGame, bPin, sName, false, TestNow);
        std::string sWhy;
        CHECK(Soon([&] { return p->Opened(&eOpened, &sWhy); }));
    }
    void Start() {
        pServer = std::make_unique<Server>(*p);
        tOwn.Open(p->TakeClientSocket());
        CHECK(tOwn.Logon(sName, true) && Soon([&] { return tOwn.Heard("welcome"); }) && tOwn.Enter());
        CHECK(Soon([&] { return pServer->m_nIn == 1; }));
    }
    ~Hosting() {
        if (!p)
            return;
        p->Close(Event::Ended);
        p->DontWait();
        CHECK(Soon([&] { return p->IsOver(); }));
        pServer.reset();
    }
    Shown Show() { return p->Show(); }
    bool Got(Event eEvent) {
        Event e;
        int nSeat;
        while (p->Next(&e, &nSeat))
            aEvents.push_back(e);
        return std::find(aEvents.begin(), aEvents.end(), eEvent) != aEvents.end();
    }
    int Seated() {
        int n = 0;
        for (const Seat& t : p->Seats())
            n += t.eState != Seat::Free;
        return n;
    }
    Seat::State StateOf(const std::string& sName) {
        for (const Seat& t : p->Seats())
            if (t.sName == sName)
                return t.eState;
        return Seat::Free;
    }
    void Jump(milliseconds t) {
        g_nJump += t.count();
        p->ClockChanged();
    }
};

// A guest's phone.
struct Phone {
    std::string sName;
    std::shared_ptr<GuestHalf> p;
    Client tClient;
    Verdict eResult = Verdict::Failed;
    std::string sWhy;
    std::vector<Event> aEvents;
    Game tOwn = OurGame();
    std::function<Time()> fnNow = TestNow;

    explicit Phone(const std::string& s, uint32_t nValue = 5) : sName(s) {
        const Guard tLock(g.t);
        g.aFiles[s] = Character(s, nValue);
    }
    ~Phone() {
        if (p) {
            p->Leave();
            CHECK(Soon([&] { return p->IsOver() || (p->ClockChanged(), false); }));
        }
    }
    GuestHalf::Wish Wish(uint16_t nPort) const {
        GuestHalf::Wish t;
        t.tGame = OurGame();
        t.tGame.nAddress = kHere;
        t.tGame.nPort = nPort;
        t.tOwn = tOwn;
        return t;
    }
    void Begin(uint16_t nPort, Entry eEntry, const std::string& sPin = "", const Secret& tEntry = {}) {
        GuestHalf::Wish t = Wish(nPort);
        t.eEntry = eEntry;
        t.sPin = sPin;
        t.sCharacter = sName;
        t.tEntry = tEntry;
        t.pBefore = p;
        aEvents.clear();
        p = std::make_shared<GuestHalf>(std::move(t), fnNow);
    }
    Verdict Result(int nMs = 8000) {
        CHECK(Soon([&] { return p->Result(&eResult, &sWhy); }, nMs));
        return eResult;
    }
    Verdict Try(uint16_t nPort, Entry eEntry, const std::string& sPin = "", const Secret& tEntry = {}) {
        Begin(nPort, eEntry, sPin, tEntry);
        return Result();
    }
    // After Welcome: the client's part, up to playing.
    bool Enter() {
        tClient.Open(p->TakeClientSocket());
        return tClient.IsOpen() && tClient.Logon(sName, false) && Soon([&] { return tClient.Heard("welcome") || tClient.HasEnded(); }) && !tClient.HasEnded() && tClient.Enter();
    }
    bool Join(Hosting& tHost, uint16_t nPort = 0) {
        const Shown t = tHost.Show();
        const int nIn = tHost.pServer->m_nIn;
        return Try(nPort ? nPort : t.nPort, t.sPin.empty() ? Entry::HostAsks : Entry::Pin, t.sPin) == Verdict::Welcome && Enter() &&
               Soon([&] { return tHost.pServer->m_nIn > nIn; });
    }
    bool Got(Event eEvent) {
        Event e;
        std::string s;
        while (p->Next(&e, &s))
            aEvents.push_back(e);
        return std::find(aEvents.begin(), aEvents.end(), eEvent) != aEvents.end();
    }
    // As the screens do it, which wait as long as this.
    SaveState Leave(uint32_t nLastValue = 0, milliseconds tWait = kEndWaitsForSaves) {
        if (nLastValue)
            tClient.Walk(nLastValue);
        tClient.Leave();
        const SaveState e = p->WaitSave(p->AskSave(), int(tWait.count()));
        p->Leave();
        CHECK(Soon([&] { return p->IsOver(); }));
        return e;
    }
    Collected Collect(uint16_t nPort, uint64_t nNote) {
        GuestHalf::Wish t = Wish(nPort);
        t.bCollect = true;
        t.nNote = nNote;
        t.pBefore = p;
        p = std::make_shared<GuestHalf>(std::move(t), TestNow);
        Collected tResult;
        CHECK(Soon([&] { return p->CollectResult(&tResult); }));
        return tResult;
    }
};

// A phone made by hand, for what an honest one never does: a guest, or a host for one guest. Blocks, up to some seconds.
struct Stranger {
    std::unique_ptr<Line> p;
    Wire::Plain tAnswer;

    explicit Stranger(uint16_t nPort, uint32_t nFrom = 0) {
        Socket t(socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, 0));
        sockaddr_in tTo{};
        tTo.sin_family = AF_INET;
        tTo.sin_addr.s_addr = htonl(kHere);
        tTo.sin_port = htons(nPort);
        CHECK(BindTo(t.Get(), nFrom ? nFrom : g.nNextAddress++));
        if (connect(t.Get(), reinterpret_cast<const sockaddr*>(&tTo), sizeof tTo) != 0) {
            CHECK(errno == EINTR);  // the fuzzer's alarm; it goes on connecting
            pollfd tPoll{t.Get(), POLLOUT, 0};
            while (poll(&tPoll, 1, 5000) < 0) {}
        }
        p = std::make_unique<Line>(std::move(t), kHere, Wire::Side::Host, BootNow());
    }
    // The host's side of the next connection.
    explicit Stranger(const Socket& tListen) {
        pollfd tPoll{tListen.Get(), POLLIN, 0};
        CHECK(Soon([&] { return poll(&tPoll, 1, 100) == 1; }));
        p = std::make_unique<Line>(Socket(accept4(tListen.Get(), nullptr, nullptr, SOCK_CLOEXEC | SOCK_NONBLOCK)), kHere, Wire::Side::Guest, BootNow());
    }
    bool Send(const Bytes& a) { return send(p->Get(), a.data(), a.size(), MSG_NOSIGNAL) == ssize_t(a.size()); }
    void Wait() {
        pollfd t{p->Get(), POLLIN, 0};
        poll(&t, 1, 100);
    }
    bool Door(const Wire::Plain& t) {
        p->SendPlain(t);
        int n = 0;
        Soon([&] { return Wait(), (n = p->ReadPlain(&tAnswer)) != 0; });
        return n == 1;
    }
    template <class Side> bool Shake(Side t) {
        if (!p->Begin(std::move(t), {}))
            return false;
        Tls::Channel::Step e;
        while ((e = p->Channel().Handshake()) != Tls::Channel::Step::Done) {
            if (e == Tls::Channel::Step::Failed)
                return false;
            if (e == Tls::Channel::Step::WantRead)
                Wait();
        }
        return true;
    }
    bool In(Wire::Case eCase, Tls::GuestSide t) {
        Wire::Plain tPlain;
        tPlain.eCase = eCase;
        return Door(tPlain) && tAnswer.eAnswer == Wire::Door::GoOn && Shake(std::move(t));
    }
    // As a host: hears what the guest wants; and lets it in, whose secret is tSecret.
    bool Asked(Wire::Plain* pt) {
        int n = 0;
        Soon([&] { return Wait(), (n = p->ReadPlain(pt)) != 0; });
        return n == 1;
    }
    bool LetIn(const Secret& tSecret = {}) {
        Wire::Plain t;
        if (!Asked(&t))
            return false;
        t.eAnswer = Wire::Door::GoOn;
        p->SendPlain(t);
        Tls::HostSide tSide;
        tSide.eEntry = Tls::Entry(t.eCase);
        tSide.fnCountTry = [] { return true; };
        tSide.fnFind = [&tSecret](Tls::Entry, const Id& aId, std::array<uint8_t, 32>* paKey) { return *paKey = tSecret.aKey, aId == tSecret.aId; };
        return Shake(std::move(tSide));
    }
    // As a host, up to the game.
    void AsHost() {
        Wire::Hello tHello;
        CHECK(LetIn() && Get(Wire::Kind::Hello, &tHello));
        p->SetStage(Wire::Stage::Upload);
        Say(Wire::Answer{Verdict::Welcome, OurGame()});
        Say(Wire::SeatGiven{1, 1, {}, {}});
        Wire::Kind e;
        while (Next(&e) && e != Wire::Kind::Ready) {}
        CHECK(e == Wire::Kind::Ready);
        p->SetStage(Wire::Stage::Play);
    }
    void SayBundle(const Bytes& aCharacter, uint32_t nNumber) {
        Bundle b;
        b.nNumber = b.nFrame = nNumber;
        b.nSeat = nNumber != 0;
        b.nHosting = nNumber != 0;
        b.aCharacter = aCharacter;
        const auto pa = std::make_shared<Bytes>();
        CHECK(Pack(&b, pa.get()));
        p->Send(Wire::BundleHead{nNumber, uint32_t(pa->size())});
        p->SendPieces(pa);
        CHECK(Soon([&] { return !p->Flush() || p->IsIdle(); }));
    }
    bool InWithPin(const std::string& sPin) { return In(Wire::Case::Pin, {Tls::Entry::Pin, sPin, {}}); }
    // The PIN's proof goes out, the last word not yet: Shake goes on with it.
    bool InHalf(const std::string& sPin) {
        constexpr int kProofSent = 9;  // the library's state after it
        if (!Door({}) || tAnswer.eAnswer != Wire::Door::GoOn || !p->Begin(Tls::GuestSide{Tls::Entry::Pin, sPin, {}}, {}))
            return false;
        return Soon([&] {
            const Tls::Channel::Step e = p->Channel().StateForTest() < kProofSent ? p->Channel().Handshake() : Tls::Channel::Step::Done;
            if (e == Tls::Channel::Step::WantRead)
                Wait();
            return e == Tls::Channel::Step::Done || e == Tls::Channel::Step::Failed;
        }) && p->Channel().StateForTest() == kProofSent && (usleep(50000), true);
    }
    bool GoOn() {
        Tls::Channel::Step e;
        while ((e = p->Channel().Handshake()) != Tls::Channel::Step::Done && e != Tls::Channel::Step::Failed)
            if (e == Tls::Channel::Step::WantRead)
                Wait();
        return e == Tls::Channel::Step::Done;
    }
    // A frame that Wire::Write would refuse.
    void SayEmpty(Wire::Kind e) {
        const uint8_t a[Wire::kFrameHead] = {uint8_t(e)};
        CHECK(Soon([&] { return !p->Flush() || p->IsIdle(); }) && p->Channel().Write(a, sizeof a) == int(sizeof a));
    }
    // Reads until the connection is over; the last frame's kind.
    bool Over(Wire::Kind* pe) {
        Wire::Kind e{};
        *pe = e;
        for (int i = 0; i < 200 && Next(&e, 1500); i++)
            *pe = e;
        size_t nBudget = 1;
        return p->Next(&nBudget, BootNow()) == Line::Got::Over;
    }
    template <class T> void Say(const T& t) {
        CHECK(p->Send(t));
        CHECK(Soon([&] { return p->Flush() && p->IsIdle(); }));
    }
    static Wire::Hello Hello(const std::string& sName) {
        Wire::Hello t;
        t.sAppVersion = "1.2.3";
        t.tData[0] = 7;
        t.sName = sName;
        t.nClass = 3;
        t.nLevel = 30;
        t.nMade = uint32_t(1000 + sName.size());
        t.nStatus = 0x20;
        return t;
    }
    // The next frame that isn't Alive; false: the connection is over.
    bool Next(Wire::Kind* pe, int nMs = 5000) {
        Line::Got e = Line::Got::Nothing;
        Soon([&] {
            size_t nBudget = 0x10000;
            e = p->Next(&nBudget, BootNow());
            if (e == Line::Got::Frame && p->Is() == Wire::Kind::Alive)
                e = Line::Got::Nothing;
            if (e == Line::Got::Nothing)
                Wait();
            return e != Line::Got::Nothing;
        }, nMs);
        *pe = p->Is();
        return e == Line::Got::Frame;
    }
    template <class T> bool Get(Wire::Kind eKind, T* pt) {
        Wire::Kind e;
        return Next(&e) && e == eKind && Wire::Read(p->Content().data(), p->Content().size(), pt);
    }
    Verdict Answer() {
        Wire::Answer t;
        return Get(Wire::Kind::Answer, &t) ? t.eVerdict : Verdict::Silent;
    }
    // From the welcome to the seat's secrets, with the character as bundle 0.
    bool Upload(const Bytes& aCharacter, Wire::SeatGiven* pt) {
        p->SetStage(Wire::Stage::Upload);
        SayBundle(aCharacter, 0);
        return Get(Wire::Kind::Seat, pt);
    }
};

// Where a Stranger is the host.
inline Socket ListenHere(uint16_t* pnPort) {
    Socket tListen(socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, 0));
    CHECK(BindTo(tListen.Get(), kHere) && listen(tListen.Get(), 4) == 0);
    sockaddr_in t{};
    socklen_t n = sizeof t;
    CHECK(getsockname(tListen.Get(), reinterpret_cast<sockaddr*>(&t), &n) == 0);
    *pnPort = ntohs(t.sin_port);
    return tListen;
}

inline bool RaiseLoopback(bool bUp = true) {
    const Socket t(socket(AF_INET, SOCK_DGRAM | SOCK_CLOEXEC, 0));
    ifreq r{};
    strcpy(r.ifr_name, "lo");
    if (ioctl(t.Get(), SIOCGIFFLAGS, &r) != 0)
        return false;
    r.ifr_flags = short(bUp ? r.ifr_flags | IFF_UP : r.ifr_flags & ~IFF_UP);
    return ioctl(t.Get(), SIOCSIFFLAGS, &r) == 0;
}

}  // namespace Win32Posix::Wifi::Half

#endif
