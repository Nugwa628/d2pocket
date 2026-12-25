// Wi-Fi play: the real server, gate and saves without a screen, for one source file of a program that is linked from the whole game (cmake/wifi/p6.cmake).
// Every phone is a process with a folder of its own. The test itself has no threads; it tells each phone what to do and reads their files.
//   Bed::Begin(argc, argv);  if (!Bed::Open(szMpqs, sFolder)) ...;  Bed::Phone tHost("Aldric", true), tGuest("Bram", false);  tHost.Host(true);  tGuest.Join(tHost, true);
//   tHost.OnServer(fn, 1, 2)       fn on the server's thread, between two turns, with the game locked; no captures
//   tGuest.Send({0x4F, ...})       what the 1.14d client sends
//   Bed::Count({&tHost, &tGuest})  every item with a seed, in the characters and stashes of all of them, and how often it is there
#pragma once

#if D2_WIFI_PLAY

#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sched.h>
#include <sys/mount.h>
#include <sys/prctl.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

#include <atomic>
#include <chrono>
#pragma push_macro("rename")
#undef rename
#include <filesystem>
#pragma pop_macro("rename")
#include <functional>
#include <map>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "Source/D2Client/D2ClientStrc.h"
#include "Source/D2Client/Game/Game/SGAMEDATA.h"
#include "Source/D2Common/D2Common.h"
#include "Source/D2Common/D2UnitStrc.h"
#include "Source/D2Common/DataTbls/DataTbls.h"
#include "Source/D2Common/DataTbls/ItemTbls.h"
#include "Source/D2Common/Inventory/Inventory.h"
#include "Source/D2Common/Items/Items.h"
#include "Source/D2Common/Units/Units.h"
#include "Source/D2Game/Game/Clients.h"
#include "Source/D2Game/Game/Server.h"
#include "Source/D2Game/Items/Items/Drop.h"
#include "Source/D2Game/Player/SharedStash.h"
#include "Source/D2Game/Unit/SUnit.h"
#include "Source/D2Headers/D2UnitAccess.h"
#include "Source/D2Hell/D2Hell.h"
#include "Source/D2Lang/D2Lang.h"
#include "Source/D2Net/D2Net.h"
#include "Source/Fog/Fog.h"
#include "Source/Fog/Memory.h"
#include "Source/Fog/Save.h"
#include "Source/Storm/H/stpl.h"
#include "Source/StormMac/Win32Posix/ItemCheck.h"
#include "Source/StormMac/Win32Posix/StashFile.h"
#include "Source/StormMac/Win32Posix/StashWire.h"
#include "Source/StormMac/Win32Posix/Tests/WifiServerWires.h"
#include "Source/StormMac/Win32Posix/WifiKill.h"
#include "Source/StormMac/Win32Posix/WifiPlay.h"
#include "Source/StormMac/Win32Posix/WifiSaves.h"
#include "Source/StormMac/Win32Posix/WifiStream.h"
#include "Source/globals/globals.h"

namespace Win32Posix {
const std::string& SharedDir();
}
namespace Fog::Src::D2Net {
void __stdcall SentPacketLogClear();
}
namespace D2Win::Src::D2WinArchive {
extern D2FogArchiveStrc* MPQ_d2data;
extern D2FogArchiveStrc* MPQ_patch_d2;
extern D2FogArchiveStrc* MPQ_d2exp;
}  // namespace D2Win::Src::D2WinArchive

namespace Bed {

namespace Wifi = Win32Posix::Wifi;
namespace Inv = D2Common::INVENTORY::Inventory;
namespace It = D2Common::ITEMS::Items;
namespace Clients = D2Game::GAME::Clients;
namespace Server = D2Game::GAME::Server;
namespace Shared = D2Game::PLAYER::SharedStash;
using Bytes = std::vector<uint8_t>;
using Clock = std::chrono::steady_clock;

inline int g_nFailures = 0;
inline void Check(bool b, const char* sz, int nLine) {
    if (!b && ++g_nFailures <= 40)
        fprintf(stderr, "FAIL line %d: %s\n", nLine, sz);
}
#undef CHECK
#define CHECK(x) Bed::Check((x), #x, __LINE__)
// Without this the rest of the test says nothing.
#define NEED(x)                             \
    do {                                    \
        const bool bNeeded = (x);           \
        Bed::Check(bNeeded, #x, __LINE__);  \
        if (!bNeeded)                       \
            exit(1);                        \
    } while (0)

template <class F> bool Soon(const F& fn, int nMs = 20000) {
    for (const auto tEnd = Clock::now() + std::chrono::milliseconds(nMs); Clock::now() < tEnd; usleep(5000))
        if (fn())
            return true;
    return fn();
}

// ---- what the test and a phone say to each other ----

enum class Do : int { Host, Join, Send, Leave, Collect, Run, Pause, Resume, End, Look, Quit, Flood };
struct Args {
    int64_t a[6];
    char sz[16];
};
using OnServerFn = int64_t (*)(::SGAMEDATA* pGame, const Args& t);
struct Order {
    Do eDo;
    Args t;
    intptr_t nFn;  // from Anchor on: every phone is this program, but at another address
    uint32_t nBytes;
    uint8_t aBytes[1024];
};
struct Reply {
    int64_t n;
    int nVerdict, nRefused, anSeen[0xB5];  // nRefused: the reason in 0xB4, -1 without one
    bool bEnded;                           // the server has closed the client's connection
    int nServerMs;                         // Do::End: until the server had stopped; the guests' last saves come after it
    char szWhy[200];
    int nEvent;  // the last one of the guest's gate, -1 without one
};

inline void Anchor() {}
inline intptr_t Pack(OnServerFn fn) { return fn ? reinterpret_cast<intptr_t>(fn) - reinterpret_cast<intptr_t>(&Anchor) : 0; }
inline OnServerFn Unpack(intptr_t n) { return reinterpret_cast<OnServerFn>(n + reinterpret_cast<intptr_t>(&Anchor)); }

inline std::string g_sFolder;  // of all phones
inline std::string HomeOf() { return g_sFolder + "/home"; }  // where every phone finds its own
inline const char kPhone[] = "bed-phone";
inline const char kGameName[] = "bed";
// What kind of game all phones play: "hardcore", "classic" or nothing. Set before the first of them starts.
inline bool Plays(const char* szKind) {
    const char* const sz = getenv("BED_GAME");
    return sz && strcmp(sz, szKind) == 0;
}

// ---- inside a phone ----

struct Inside {
    // the 1.14d client
    int nSocket = -1;
    Wifi::ServerStream tStream;
    int anSeen[0xB5] = {};
    int nRefused = -1, nEvent = -1;
    bool bEnded = false, bDeaf = false;
    // the server
    std::thread tServer;
    std::mutex tLock;
    OnServerFn fn = nullptr;
    Args tArgs{};
    int64_t nResult = 0;
    std::atomic<bool> bWaits{false};
};
inline Inside in;

inline void Read(Wifi::ServerStream* pt) {
    uint8_t a[8192];
    while (in.nSocket >= 0 && !in.bEnded && !in.bDeaf) {
        const long n = Wires::Receive(in.nSocket, a, sizeof a, false);
        if (n < 0)
            return;
        const auto fnMessage = [](const uint8_t* p, size_t nSize) {
            in.anSeen[p[0] % 0xB5]++;
            if (p[0] == 0xB4 && nSize >= 2)
                in.nRefused = p[1];
        };
        if (n == 0) {
            in.bEnded = true;
            (void)pt->End([](const uint8_t*, size_t) {}, fnMessage);
        } else if (!pt->Take(a, size_t(n), [](const uint8_t*, size_t) {}, fnMessage)) {
            fprintf(stderr, "    the client can't read the server: %s\n", pt->Why());
            in.bEnded = true;
        }
    }
}
inline void Pump() { Read(&in.tStream); }
inline bool Say(const uint8_t* p, size_t n) { return Wires::Send(in.nSocket, p, n); }

enum Upto : int { kLoaded, kWelcome, kLogon };  // how far a guest comes before they leave again
// As the client does it: greeting, logon, "loading", 0x6B, "loaded".
inline bool LogOn(const std::string& sName, uint8_t nClass, bool bHost, Upto eUpto = kLoaded) {
    in.tStream = {};
    memset(in.anSeen, 0, sizeof in.anSeen);
    in.nRefused = in.nEvent = -1;
    in.bEnded = false;
    in.nSocket = Wifi::TakeClientSocket();
    const auto fnSeen = [](int n) { return Soon([n] { return Pump(), in.anSeen[n] > 0 || in.bEnded; }) && in.anSeen[n] > 0; };
    if (in.nSocket < 0 || !fnSeen(0xAF))
        return false;
    Bytes a(bHost ? 46 : 37);
    a[0] = bHost ? 0x67 : 0x68;
    memcpy(&a[0x15], sName.data(), sName.size());
    if (bHost) {
        strcpy((char*)&a[1], kGameName);
        a[0x11] = 2;
        a[0x12] = nClass;
        const uint32_t nFlags = ARENAFLAG_ClientUpdate | (Plays("classic") ? 0 : ARENAFLAG_Expansion) | (Plays("hardcore") ? ARENAFLAG_Hardcore : 0);
        memcpy(&a[0x27], &nFlags, 4);
    } else {
        a[5] = 1;
        a[7] = nClass;
        a[8] = 14;
    }
    const uint8_t nEnter = 0x6B;
    return Say(a.data(), a.size()) && fnSeen(2) && (eUpto == kLogon || (Say(&nEnter, 1) && fnSeen(4)));
}

inline void ServeGame() {
    while (!Server::WifiTurn(false)) {
        if (in.bWaits) {
            const std::lock_guard<std::mutex> tLock(in.tLock);
            char szName[] = "bed";
            ::SGAMEDATA* const pGame = Server::QServerFindAndLockGame(Server::QServerFindGameTokenByName(szName));
            in.nResult = pGame ? in.fn(pGame, in.tArgs) : -1;
            if (pGame)
                Server::Unlock(pGame);
            in.bWaits = false;
        }
        usleep(10000);
    }
    Server::QServerShutdownAllGames();
    Server::QServerDispatchAndCleanup(nullptr, 1);
}
inline int64_t RunOnServer(OnServerFn fn, const Args& t) {
    {
        const std::lock_guard<std::mutex> tLock(in.tLock);
        in.fn = fn;
        in.tArgs = t;
        in.bWaits = true;
    }
    const bool bDone = Soon([] { return Pump(), !in.bWaits; });
    const std::lock_guard<std::mutex> tLock(in.tLock);
    in.bWaits = false;
    return bDone ? in.nResult : -2;
}

inline void Answer(const Order& o, Reply* pr, const std::string& sName, uint8_t nClass) {
    Wifi::Verdict eVerdict = Wifi::Verdict::Silent;
    std::string sWhy;
    pr->nVerdict = -1;
    switch (o.eDo) {
    case Do::Host: {
        Wifi::Game tGame;
        CHECK(Wifi::Ours(&tGame));
        tGame.sHost = sName;
        tGame.bExpansion = !Plays("classic");
        tGame.bHardcore = Plays("hardcore");
        tGame.nMaxPlayers = 8;
        Wifi::TheHost().Open(tGame, false, sName, o.t.a[0] != 0);
        if (!Soon([&] { return Wifi::TheHost().Opened(&eVerdict, &sWhy); }) || eVerdict != Wifi::Verdict::Welcome)
            break;
        static TSExportTableSync<::SGAMEDATA, HSGAMEDATA__*, HSGAMEDATALOCK__*, CCritSect, 0> s_tGames;
        static int s_nInitState = 0;
        D2Net::Game::Server::QServerCreateAndInit(CONNECTIONTYPE_SERVER, GAMETYPE_SINGLEPLAYER_UNCAPPED);
        D2Net::Game::Server::SetPlayersCount(8);
        D2Net::Game::Server::SetUseQServerHack(0);
        Server::QServerSetGlobalInstance(&s_tGames, &s_nInitState);
        Server::QServerInitServerState();
        in.tServer = std::thread(ServeGame);
        pr->n = LogOn(sName, nClass, true) ? Wifi::TheHost().Show().nPort : 0;
        break;
    }
    case Do::Join: {
        Wifi::Game tGame;
        CHECK(Wifi::Ours(&tGame));
        tGame.sHost = o.t.sz;
        tGame.bExpansion = !Plays("classic");
        tGame.bHardcore = Plays("hardcore");
        tGame.nAddress = 0x7F000001;
        tGame.nPort = uint16_t(o.t.a[0]);
        Wifi::TheGuest().Join(tGame, Wifi::Entry::HostAsks, "", sName, o.t.a[1] != 0);
        if (Soon([&] { return Wifi::TheGuest().Result(&eVerdict, &sWhy); }) && eVerdict == Wifi::Verdict::Welcome)
            pr->n = o.t.a[2] == kWelcome || LogOn(sName, nClass, false, Upto(o.t.a[2]));
        if (o.t.a[2] != kLoaded)
            Wifi::TheGuest().Leave();
        break;
    }
    case Do::Send: pr->n = Say(o.aBytes, o.nBytes); break;
    case Do::Leave: {
        const uint8_t nLeave = 0x69;
        Say(&nLeave, 1);
        pr->n = int(Wifi::TheGuest().WaitSave(Wifi::TheGuest().AskSave(), 45000));  // builds beside this one can hold the disk up for seconds
        Wifi::TheGuest().Leave();
        CHECK(Soon([] { return Pump(), in.bEnded; }, 5000));
        break;
    }
    case Do::Collect: {
        std::vector<Wifi::NoteInfo> a;
        Soon([&] { return Wifi::Notes("", &a) != Wifi::NotesState::NotYet; });
        pr->n = int(a.size());
        Wifi::Game tGame;
        CHECK(Wifi::Ours(&tGame));
        tGame.nAddress = 0x7F000001;
        tGame.nPort = uint16_t(o.t.a[0]);
        for (const Wifi::NoteInfo& t : a) {
            Wifi::Collected tResult;
            Wifi::TheGuest().Collect(tGame, t.nId);
            // Nothing: the guest had written the last save already, only the host's word for it was missing.
            if (!Soon([&] { return Wifi::TheGuest().CollectResult(&tResult); }) || (tResult.eWhat != Wifi::Collected::Delivered && tResult.eWhat != Wifi::Collected::Nothing)) {
                pr->n = -1 - int(tResult.eWhat);
                sWhy = tResult.sWhy;
            }
        }
        break;
    }
    case Do::Run: pr->n = in.tServer.joinable() ? RunOnServer(Unpack(o.nFn), o.t) : Unpack(o.nFn)(nullptr, o.t); break;
    case Do::Pause: Wifi::TheHost().Pause(); break;
    case Do::Resume: Wifi::TheHost().Resume(); break;
    case Do::End: {
        const Clock::time_point tStart = Clock::now();
        Wifi::TheHost().Close(Wifi::Event::Ended);
        in.tServer.join();
        pr->nServerMs = int(std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - tStart).count());
        Pump();
        Server::FreeServer();
        D2Net::Game::Server::QServerFreeAndSend0xB0ToEveryone();
        int nSaved, nAll;
        pr->n = Soon([&] { return !Wifi::TheHost().IsClosing(&nSaved, &nAll); }, 25000);
        break;
    }
    case Do::Look:
        for (Wifi::Event e; Wifi::TheGuest().Next(&e, &sWhy);)
            fprintf(stderr, "    the guest's gate: event %d %s\n", in.nEvent = int(e), sWhy.c_str());
        in.bDeaf = o.t.a[0] != 0;
        Pump();
        break;
    case Do::Quit: _exit(0);
    case Do::Flood:  // pings for a[0] ms, with a[1] us between them
        std::thread([nSocket = in.nSocket, nMs = o.t.a[0], nGap = o.t.a[1]] {
            uint8_t a[8 * 13] = {};
            for (int i = 0; i < 8; i++)
                a[13 * i] = 0x6D;
            for (const auto tEnd = Clock::now() + std::chrono::milliseconds(nMs); Clock::now() < tEnd;) {
                (void)Wires::Send(nSocket, a, nGap ? 13 : sizeof a);
                if (nGap)
                    usleep(useconds_t(nGap));
            }
        }).detach();
        pr->n = 1;
        break;
    }
    pr->nVerdict = int(eVerdict);
    snprintf(pr->szWhy, sizeof pr->szWhy, "%s", sWhy.c_str());
    pr->nRefused = in.nRefused;
    pr->nEvent = in.nEvent;
    pr->bEnded = in.bEnded;
    memcpy(pr->anSeen, in.anSeen, sizeof pr->anSeen);
}

[[noreturn]] inline void Live(int nSocket, const std::string& sName, uint8_t nClass) {
    for (;;) {
        const bool bOrder = Wires::Wait(nSocket, in.bEnded || in.bDeaf ? -1 : in.nSocket, 50);
        Pump();
        for (const Wifi::Seat& t : Wifi::Now() == Wifi::Role::Host ? Wifi::TheHost().Seats() : std::vector<Wifi::Seat>{})
            if (t.eState == Wifi::Seat::Asks)
                Wifi::TheHost().Admit(t.nSeat, true, t.nAsk);
        if (!bOrder)
            continue;
        Order o;
        if (Wires::Receive(nSocket, &o, sizeof o, true) != long(sizeof o))
            _exit(0);
        Reply r{};
        const int nBefore = g_nFailures;
        Answer(o, &r, sName, nClass);
        if (g_nFailures != nBefore)
            r.n = -100;
        if (!Wires::Send(nSocket, &r, sizeof r))
            _exit(0);
    }
}

// ---- files ----

inline Bytes ReadAll(const std::string& sPath) {
    Bytes a;
    if (FILE* p = fopen(sPath.c_str(), "rb")) {
        uint8_t aPart[4096];
        for (size_t n; (n = fread(aPart, 1, sizeof aPart, p)) > 0;)
            a.insert(a.end(), aPart, aPart + n);
        fclose(p);
    }
    return a;
}
inline void WriteAll(const std::string& sPath, const Bytes& a) {
    FILE* const p = fopen(sPath.c_str(), "wb");
    CHECK(p && fwrite(a.data(), 1, a.size(), p) == a.size());
    if (p)
        fclose(p);
}

inline Bytes NewCharacter(const std::string& sName, uint8_t nClass) {
    Bytes a(0x14F);
    const uint32_t nMagic = 0xAA55AA55, nVersion = 0x60, nStatus = Plays("classic") ? 1 : Plays("hardcore") ? 0x25 : 0x21, nSize = uint32_t(a.size()), nMade = 0x5F000000 + uint32_t(std::hash<std::string>()(sName) % 0xFFFFFF);
    memcpy(&a[0], &nMagic, 4);
    memcpy(&a[4], &nVersion, 4);
    memcpy(&a[8], &nSize, 4);
    memcpy(&a[0x14], sName.data(), sName.size());
    memcpy(&a[0x24], &nStatus, 4);
    a[0x28] = nClass;
    a[0x29] = 0x10;
    a[0x2A] = 0x1E;
    a[0x2B] = 1;
    memcpy(&a[0x2C], &nMade, 4);
    for (size_t i = 0; i < 16; i++)
        a[0x38 + 4 * i] = a[0x39 + 4 * i] = 0xFF;
    const uint32_t nSum = Fog::Save::CalcChecksum(a.data(), int32_t(a.size()));
    memcpy(&a[0xC], &nSum, 4);
    return a;
}
inline Bytes NewStash(uint32_t nGold, uint8_t nRunes = 0) {
    StashFile::Stash t;
    t.nTables = Wifi::Tables()->StashSum();
    t.nGold = nGold;
    if (nRunes)
        t.aStacks.push_back({{'r', '0', '1', ' '}, nRunes});
    Bytes a;
    CHECK(StashFile::Build(t, "", StashFile::Kind::Softcore, &a));
    return a;
}

struct Content {
    std::map<uint32_t, int> aItems;  // by seed: those the file has a seed of
    uint32_t nGold = 0;
    std::map<StashFile::Code, int> aStacks;
    int nAll = 0;
    bool bGood = true;
};
inline uint32_t SeedOf(const uint8_t* p, size_t n) {
    constexpr size_t kAt = 111;  // head, flags, version, place, code, sockets
    uint32_t nFlags = 0, nSeed = 0;
    if (n < 18)
        return 0;
    memcpy(&nFlags, p + 2, 4);
    if (nFlags & ITEMFLAG_COMPACT)
        return 0;
    for (size_t i = 0; i < 32; i++)
        nSeed |= uint32_t(p[(kAt + i) / 8] >> (kAt + i) % 8 & 1) << i;
    return nSeed;
}
inline void Add(Content* pt, const uint8_t* p, size_t n) {
    pt->nAll++;
    if (const uint32_t nSeed = SeedOf(p, n))
        pt->aItems[nSeed]++;
}
inline void AddCharacter(Content* pt, const Bytes& a) {
    // The bag's list is the first one that can be read to its end, with the list of bodies behind it.
    for (size_t nAt = 0x14F; nAt + 4 <= a.size(); nAt++) {
        if (a[nAt] != 'J' || a[nAt + 1] != 'M')
            continue;
        size_t n = nAt + 4;
        int nLeft = a[nAt + 2] | a[nAt + 3] << 8;
        std::vector<std::pair<size_t, size_t>> aFound;
        for (; nLeft > 0; nLeft--) {
            Win32Posix::Check::ItemFacts tFacts;
            Win32Posix::Check::Fault tFault;
            if (n >= a.size() || !CheckItem(a.data() + n, a.size() - n, *Wifi::Tables(), &tFacts, &tFault))
                break;
            aFound.push_back({n, tFacts.nBytes});
            n += tFacts.nBytes;
        }
        if (nLeft == 0 && n + 4 <= a.size() && a[n] == 'J' && a[n + 1] == 'M') {
            for (const auto& t : aFound)
                Add(pt, a.data() + t.first, t.second);
            return;
        }
    }
    pt->bGood = a.size() == 0x14F;  // never played: it has none
}
inline void AddStash(Content* pt, const Bytes& a) {
    StashFile::Stash t;
    if (a.empty())
        return;
    if (StashFile::Parse(a, "", StashFile::Kind::Softcore, &t) != StashFile::State::Whole) {
        pt->bGood = false;
        return;
    }
    for (const auto& aPage : t.aPages)
        for (const StashFile::Item& tItem : aPage) {
            Win32Posix::Check::ItemFacts tFacts;
            Win32Posix::Check::Fault tFault;
            if (!CheckItem(tItem.aBytes.data(), tItem.aBytes.size(), *Wifi::Tables(), &tFacts, &tFault)) {
                fprintf(stderr, "    an item of the stash is bad: %s\n", tFault.szRule);
                pt->bGood = false;
            }
            Add(pt, tItem.aBytes.data(), tItem.aBytes.size());
        }
    pt->nGold += t.nGold;
    for (const StashFile::Stack& tStack : t.aStacks)
        pt->aStacks[tStack.tCode] += tStack.nCount;
}

// ---- a phone, seen from the test ----

class Phone {
public:
    Phone(const std::string& sName, bool bHost, uint8_t nClass = 1) : m_sName(sName), m_bHost(bHost), m_nClass(nClass), m_sRoot(g_sFolder + "/" + sName) {
        std::filesystem::create_directories(m_sRoot + "/Save");
        WriteAll(CharacterFile(), NewCharacter(sName, nClass));
    }
    ~Phone() { Kill(); }
    Phone(const Phone&) = delete;
    Phone& operator=(const Phone&) = delete;

    const std::string& Name() const { return m_sName; }
    std::string CharacterFile() const { return m_sRoot + "/Save/" + m_sName + ".d2s"; }
    std::string StashPath() const { return m_sRoot + "/Save/SharedStash-Softcore.d2pstash"; }
    // Before Start: one more line of the environment, for example D2_WIFI_KILL.
    void Set(const std::string& sName, const std::string& sValue) { m_aEnvironment[sName] = sValue; }

    void Start() {
        Kill();
        int a[2];
        CHECK(Wires::Pair(a));
        fflush(nullptr);
        m_nPid = fork();
        if (m_nPid == 0) {
            prctl(PR_SET_PDEATHSIG, SIGKILL);
            for (const auto& t : m_aEnvironment)
                setenv(t.first.c_str(), t.second.c_str(), 1);
            if (unshare(CLONE_NEWNS) != 0 || mount(nullptr, "/", nullptr, MS_REC | MS_PRIVATE, nullptr) != 0 || mount(m_sRoot.c_str(), HomeOf().c_str(), nullptr, MS_BIND, nullptr) != 0) {
                fprintf(stderr, "a phone needs its own folder: run this with unshare -rn\n");
                _exit(2);
            }
            // Not only a copy of this process: the threads that read the archives would be missing in it.
            const std::string sSocket = std::to_string(Wires::Inherited(a[1])), sClass = std::to_string(m_nClass);
            execl("/proc/self/exe", kPhone, sSocket.c_str(), m_sName.c_str(), sClass.c_str(), nullptr);
            _exit(2);
        }
        close(a[1]);
        m_nSocket = a[0];
    }
    void Kill() {
        if (m_nPid <= 0)
            return;
        kill(m_nPid, SIGKILL);
        Wait();
    }
    // The phone is gone, however: true if a signal did it.
    bool Wait() {
        int nStatus = 0;
        waitpid(m_nPid, &nStatus, 0);
        close(m_nSocket);
        m_nPid = m_nSocket = -1;
        return WIFSIGNALED(nStatus);
    }
    void Freeze() { kill(m_nPid, SIGSTOP); }
    void Thaw() { kill(m_nPid, SIGCONT); }

    // Without waiting for the answer: for a phone that is killed at it.
    bool Say(Do eDo, Args t = {}, const Bytes& a = {}, OnServerFn fn = nullptr) {
        if (m_nPid <= 0 && (eDo == Do::Host || eDo == Do::Join || eDo == Do::Collect))
            Start();
        Order o{};
        o.eDo = eDo;
        o.t = t;
        o.nFn = Pack(fn);
        o.nBytes = uint32_t(a.size());
        CHECK(a.size() <= sizeof o.aBytes);
        if (!a.empty())
            memcpy(o.aBytes, a.data(), a.size());
        return Wires::Send(m_nSocket, &o, sizeof o);
    }
    // The phone's answer; n is -1000 when it has ended or doesn't answer.
    // To an order given with Say.
    Reply Answer() {
        Reply r{};
        if (!Wires::Wait(m_nSocket, -1, 60000) || Wires::Receive(m_nSocket, &r, sizeof r, true) != long(sizeof r))
            r.n = -1000;
        return r;
    }
    Reply Tell(Do eDo, Args t = {}, const Bytes& a = {}, OnServerFn fn = nullptr) {
        Reply r{};
        r.n = -1000;
        if (!Say(eDo, t, a, fn) || !Wires::Wait(m_nSocket, -1, 60000) || Wires::Receive(m_nSocket, &r, sizeof r, true) != long(sizeof r))
            r.n = -1000;
        if (r.n == -1000 || ((eDo == Do::Host || eDo == Do::Join) && r.n <= 0))
        {
            std::string sSeen;
            for (int i = 0; i < 0xB5; i++)
                if (r.anSeen[i])
                    sSeen += " " + std::to_string(i) + ":" + std::to_string(r.anSeen[i]);
            fprintf(stderr, "    %s, order %d: answer %d, verdict %d %s, refused %d, ended %d, messages (number:times)%s\n", m_sName.c_str(), int(eDo), int(r.n), r.nVerdict, r.szWhy,
                    r.nRefused, r.bEnded, sSeen.c_str());
        }
        return m_tLast = r;
    }
    bool Host(bool bStash) {
        Args t{};
        t.a[0] = bStash;
        m_nPort = Tell(Do::Host, t).n;
        return m_nPort > 0;
    }
    static Args JoinOf(const Phone& tHost, bool bStash, Upto eUpto = kLoaded) {
        Args t{};
        t.a[0] = tHost.m_nPort;
        t.a[1] = bStash;
        t.a[2] = eUpto;
        snprintf(t.sz, sizeof t.sz, "%s", tHost.m_sName.c_str());
        return t;
    }
    bool Join(const Phone& tHost, bool bStash, Upto eUpto = kLoaded) { return Tell(Do::Join, JoinOf(tHost, bStash, eUpto)).n == 1; }
    // How many games were asked about; below 0: one could not be.
    int64_t Collect(const Phone& tHost) {
        Args t{};
        t.a[0] = tHost.m_nPort;
        return Tell(Do::Collect, t).n;
    }
    bool Send(const Bytes& a) { return Tell(Do::Send, {}, a).n == 1; }
    bool Send(uint8_t nId, const std::vector<uint32_t>& anWords) {
        Bytes a(1 + 4 * anWords.size());
        a[0] = nId;
        memcpy(a.data() + 1, anWords.data(), 4 * anWords.size());
        return Send(a);
    }
    bool Stash(uint16_t nCommand, uint32_t nBits) {
        const uint16_t aWords[3] = {nCommand, StashWire::HighHalf(nBits), StashWire::LowHalf(nBits)};
        Bytes a(7);
        a[0] = 0x4F;
        memcpy(&a[1], aWords, 6);
        return Send(a);
    }
    Wifi::SaveState Leave() { return Wifi::SaveState(Tell(Do::Leave).n); }
    bool End() { return Tell(Do::End).n == 1; }
    // bDeaf: from now on the client reads nothing.
    Reply Look(bool bDeaf = false) {
        Args t{};
        t.a[0] = bDeaf;
        return Tell(Do::Look, t);
    }
    int64_t OnServer(OnServerFn fn, int64_t n0 = 0, int64_t n1 = 0, int64_t n2 = 0, int64_t n3 = 0, const std::string& s = "") {
        Args t{{n0, n1, n2, n3}, {}};
        snprintf(t.sz, sizeof t.sz, "%s", s.c_str());
        return Tell(Do::Run, t, {}, fn).n;
    }
    const Reply& Last() const { return m_tLast; }

private:
    const std::string m_sName;
    const bool m_bHost;
    const uint8_t m_nClass;
    const std::string m_sRoot;
    std::map<std::string, std::string> m_aEnvironment;
    pid_t m_nPid = -1;
    int m_nSocket = -1;
    int64_t m_nPort = 0;
    Reply m_tLast{};
};

inline Content Count(const std::vector<const Phone*>& ap) {
    Content t;
    for (const Phone* p : ap) {
        AddCharacter(&t, ReadAll(p->CharacterFile()));
        AddStash(&t, ReadAll(p->StashPath()));
    }
    return t;
}

// ---- for functions on the server ----

#if D2_WIFI_KILL_POINTS
// The host dies at the nth moment from now: a frame is one ("server-frame"), then each leaver's end ("server-leaver").
inline void DieAt(int n, bool bAfter) {
    auto& t = Wifi::KillPoint::The();
    const std::lock_guard<std::mutex> tLock(t.tLock);
    t.eKind = Wifi::KillPoint::Kind::Message;
    t.eWhen = bAfter ? Wifi::KillPoint::State::When::After : Wifi::KillPoint::State::When::Before;
    t.nAt = t.anNow[int(t.eKind)] + n;
    t.bKill = true;
}
#endif

inline D2UnitStrc* PlayerOf(::SGAMEDATA* pGame, const char* szName) {
    for (D2ClientStrc* p = pGame->pClient; p; p = p->pNext)
        if (strcmp(Clients::GetCharName(p), szName) == 0)
            return Clients::ClientGetControlUnit(p, 0);
    return nullptr;
}
inline D2UnitStrc* ItemOf(D2UnitStrc* pPlayer, uint32_t nSeed) {
    for (D2UnitStrc* p = pPlayer ? Inv::GetFirstItem(pPlayer->pInventory) : nullptr; p; p = Inv::GetNextItem(p))
        if (p->nInitSeed == nSeed)
            return p;
    D2UnitStrc* const pHeld = pPlayer ? Inv::INVENTORYGetHandItem(pPlayer->pInventory) : nullptr;
    return pHeld && pHeld->nInitSeed == nSeed ? pHeld : nullptr;
}
inline int ClassOf(const char* szCode) {
    uint32_t nCode;
    memcpy(&nCode, szCode, 4);
    return int(D2Common::DATATBLS::ItemTbls::ItemsConvertItemCodeToItemClassId(nCode));
}
// A new item that is nowhere yet, identified. nFlags: 4 for an ethereal one.
inline D2UnitStrc* MakeItem(::SGAMEDATA* pGame, int nClassId, eD2ItemQuality eQuality = QUALITY_NORMAL, int nLevel = 1, uint32_t nFlags = 0) {
    D2ItemGenContextStrc t = {};
    t.pGame = pGame;
    t.nItemClassid = nClassId;
    t.wItemFormat = pGame->wItemFormat;
    t.dwMode = eD2ItemAnimMode_ns::Cursor;
    t.usually_one = 1;
    t.nItemLevel = nLevel;
    t.eQuality = eQuality;
    t.nFlags = eD2ItemFlag(nFlags);
    D2UnitStrc* const p = D2Game::ITEMS::Items::Drop::CreateItemInstance(pGame, &t, 0);
    if (p) {
        It::EditItemDataItemFlag(p, ITEMFLAG_NEW, 0);
        It::EditItemDataItemFlag(p, ITEMFLAG_IDENTIFIED, 1);
    }
    return p;
}
inline bool PutAway(::SGAMEDATA* pGame, D2UnitStrc* pPlayer, D2UnitStrc* p, eInventoryPage ePage = INVPAGE_INVENTORY) {
    const int32_t nRecord = D2Common::Units::GetInventoryRecordId(pPlayer, ePage, pGame->bExpansion);
    if (!Inv::AutoPlaceItemInGrid(pPlayer->pInventory, p, nRecord, 0, ePage, (char*)__FILE__, __LINE__) || !Inv::PutItemInInventory(pPlayer->pInventory, p, 1))
        return false;
    It::SetItemDataPage(p, ePage);
    D2Common::Units::ChangeAnimMode(p, eD2ItemAnimMode_ns::Container);
    return true;
}
// A new item with this seed in the player's bag, saved with it. False: no room.
inline bool GiveItem(::SGAMEDATA* pGame, D2UnitStrc* pPlayer, int nClassId, uint32_t nSeed) {
    D2UnitStrc* const p = nClassId < 0 ? nullptr : MakeItem(pGame, nClassId);
    if (!p)
        return false;
    p->nInitSeed = nSeed;
    if (PutAway(pGame, pPlayer, p))
        return true;
    D2Game::UNIT::SUnit::FreeServerUnit(pGame, p);
    return false;
}
// The item goes from one bag to another at once, as in a trade. False: no room, or it isn't there.
inline bool HandOver(::SGAMEDATA* pGame, const char* szFrom, const char* szTo, uint32_t nSeed) {
    D2UnitStrc *const pFrom = PlayerOf(pGame, szFrom), *const pTo = PlayerOf(pGame, szTo), *const p = ItemOf(pFrom, nSeed);
    if (!p || !pTo || pFrom == pTo || !Inv::RemoveItemFromInventory(p))
        return false;
    for (D2UnitStrc* pOwner : {pTo, pFrom}) {
        const int32_t nRecord = D2Common::Units::GetInventoryRecordId(pOwner, INVPAGE_INVENTORY, pGame->bExpansion);
        if (Inv::AutoPlaceItemInGrid(pOwner->pInventory, p, nRecord, 0, INVPAGE_INVENTORY, (char*)__FILE__, __LINE__) && Inv::PutItemInInventory(pOwner->pInventory, p, 1)) {
            It::SetItemDataPage(p, INVPAGE_INVENTORY);
            D2Common::Units::ChangeAnimMode(p, eD2ItemAnimMode_ns::Container);
            return pOwner == pTo;
        }
    }
    fprintf(stderr, "    the bench lost an item\n");
    abort();
}
// The town's stash comes with a room that nobody is in yet; this one stands beside the player, who uses it.
inline bool OpenStash(::SGAMEDATA* pGame, D2UnitStrc* pPlayer) {
    D2RoomStrc* const pRoom = D2Common::Units::UnitGetRoom(pPlayer);
    const int nX = int(D2Common::Units::GetXPosFromDynamicPathUnit(pPlayer)), nY = int(D2Common::Units::GetYPosFromDynamicPathUnit(pPlayer));
    D2UnitStrc* const p = D2Game::UNIT::SUnit::CreateUnit(UNIT_OBJECT, 0x10B, nX, nY, pGame, pRoom, 1, 0, 0);
    if (p)
        D2Game::UNIT::SUnit::SetInteractInfo(pPlayer, UNIT_OBJECT, UnitGetId(p));
    return p != nullptr;
}

// ---- the world ----

inline bool Load() {
    signal(SIGPIPE, SIG_IGN);
    D2Win::Src::D2WinArchive::MPQ_d2data = D2Hell::ArchiveLoadMPQ((char*)"d2data.mpq", 0, nullptr, 1000);
    D2Win::Src::D2WinArchive::MPQ_d2exp = D2Hell::ArchiveLoadMPQ((char*)"d2exp.mpq", 0, nullptr, 3000);
    D2Win::Src::D2WinArchive::MPQ_patch_d2 = D2Hell::ArchiveLoadMPQ((char*)"patch_d2.mpq", 0, nullptr, 5000);
    if (!D2Win::Src::D2WinArchive::MPQ_d2data || !D2Win::Src::D2WinArchive::MPQ_d2exp)
        return false;
    Fog::Src::D2Net::SentPacketLogClear();  // the packing's table
    Fog::Memory::InitMemoryManagers(nullptr);
    Fog::Memory::SetPoolIdForMemoryManager(nullptr, 1);
    D2Common::DATATBLS::DataTbls::SgtDataTableSetupIfUseTxt(1);
    if (!D2Lang::StrTable::strtable::TablesLoadStrings(nullptr, nullptr, Fog::D2CheckExpansionGame()))
        return false;
    D2Common::DATATBLS::DataTbls::InitTxtFiles(nullptr, 0, 1);
    Wifi::Prepare();
    std::string sWhy;
    const bool bReady = Soon([&] { return Wifi::IsReady(&sWhy) || !sWhy.empty(); }, 60000) && sWhy.empty();
    if (!bReady)
        fprintf(stderr, "%s\n", sWhy.c_str());
    return bReady;
}
// First in main: in a phone's process it never returns.
inline void Begin(int nArgs, char** aszArgs) {
    if (nArgs != 4 || strcmp(aszArgs[0], kPhone) != 0)
        return;
    prctl(PR_SET_PDEATHSIG, SIGKILL);
    if (!Load())
        _exit(2);
    Live(atoi(aszArgs[1]), aszArgs[2], uint8_t(atoi(aszArgs[3])));
}
// szData: the folder of the MPQs.
inline bool Open(const char* szData, const std::string& sFolder) {
    g_sFolder = std::filesystem::absolute(sFolder).string();
    std::filesystem::create_directories(HomeOf());
    setenv("D2_INSTALL_DIR", HomeOf().c_str(), 1);
    setenv("D2_WIFI_PRIVATE", (HomeOf() + "/private").c_str(), 1);
    setenv("D2_MPQ_DIR", szData, 1);
    setenv("D2_WIFI_LOOPBACK", "1", 1);
    if (Win32Posix::SharedDir() != std::filesystem::canonical(HomeOf()).string()) {
        fprintf(stderr, "the game has looked for its folder already\n");
        return false;
    }
    CHECK(Wires::RaiseLoopback());
    return Load();
}
inline int Close() {
    if (!g_nFailures)
        std::filesystem::remove_all(g_sFolder);
    printf(g_nFailures ? "%d failures\n" : "all passed\n", g_nFailures);
    fflush(nullptr);
    return g_nFailures ? 1 : 0;
}

}  // namespace Bed

#endif
