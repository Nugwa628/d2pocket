// Wi-Fi play: a host and two guests, each a process with a disk of its own, joined by sockets, play with numbered items. One of them
// ends at every write, sync, rename, delete and message; then all start again and collect. No item may be lost or be there twice.
// What is allowed: all fall back together to a frame that is not older than the last one told to be on the host. Who left before that
// frame is as in the last frame that had them.
#if D2_WIFI_PLAY

#include "Source/StormMac/Win32Posix/Tests/WifiDisk.h"

#include <poll.h>
#include <sys/mman.h>
#include <sys/prctl.h>
#include <sys/socket.h>
#include <time.h>

#include <filesystem>
#include <random>

#include "Source/StormMac/Win32Posix/Tests/SaveCheckMade.h"
#include "Source/StormMac/Win32Posix/Tests/WifiEmpty.h"
#include "Source/StormMac/Win32Posix/WifiBundle.h"
#include "Source/StormMac/Win32Posix/WifiDevice.h"
#include "Source/StormMac/Win32Posix/WifiSaves.h"
#include "Source/StormMac/Win32Posix/StashFile.h"

namespace Made = SaveCheckMade;
using namespace Win32Posix::Wifi;

namespace {

constexpr int kPlayers = 3, kItems = 15, kMostFrames = 32;
const char* const kNames[kPlayers] = {"Maira", "Bram", "Cara"};
std::shared_ptr<const Win32Posix::Check::ItemTables> g_pTables;
bool g_bAllWorks = true;  // nobody is killed and no disk is full: everything has to be delivered

// ---- the world ----

struct Where {
    int8_t nPlayer;  // -1: on the ground
    int8_t nPage;    // of the shared stash; -1: the character has it
};
struct World {
    Where aItems[kItems];
    int8_t anGems[kPlayers];    // that the character has
    int8_t anStack[kPlayers];   // and the stack in the shared stash
    bool abIn[kPlayers];
};
struct Shared {  // of all processes of a round
    World aFrames[kMostFrames];  // by their number
    uint32_t nFrames;
    uint32_t nOnHost;  // the last one that was told to be there
    uint32_t anTold[kPlayers];  // the last one each was told to be written
    int anSteps[kPlayers];      // of who was not killed
};
Shared* g_p;

World Start() {
    World t{};
    for (int i = 0; i < kItems; i++) {
        t.aItems[i] = {(int8_t)(i / 5), (int8_t)(i % 5 < 2 ? -1 : i % 5 == 4 ? 1 : 0)};
    }
    for (int p = 0; p < kPlayers; p++) {
        t.anGems[p] = 1;
        t.anStack[p] = 3;
        t.abIn[p] = true;
    }
    return t;
}

Made::Item ItemOf(int i) {
    Made::Item t = Made::At("ear ", 0, i % 10, i / 10);
    t.sName = std::string("Item") + (char)('a' + i);
    return t;
}
// The gold says which frame it is.
Bytes CharacterOf(const World& t, int p, uint32_t nFrame) {
    Made::Save s;
    memset(&s.aHeader[0x14], 0, 16);
    memcpy(&s.aHeader[0x14], kNames[p], strlen(kNames[p]));
    Made::Put(&s.aHeader, 0x2C, 0x5F000000 + (uint32_t)p, 4);
    for (auto& tStat : s.aStats) {
        if (tStat.first == 14) {
            tStat.second = 1000 + nFrame;
        }
    }
    for (int i = 0; i < kItems; i++) {
        if (t.aItems[i].nPlayer == p && t.aItems[i].nPage < 0) {
            s.aItems.push_back(ItemOf(i));
        }
    }
    for (int i = 0; i < t.anGems[p]; i++) {
        s.aItems.push_back(Made::At("r01 ", 0, i, 3));
    }
    return s.Write();
}
Bytes StashOf(const World& t, int p) {
    StashFile::Stash s;
    s.nTables = g_pTables->StashSum();
    for (int i = 0; i < kItems; i++) {
        if (t.aItems[i].nPlayer == p && t.aItems[i].nPage >= 0) {
            s.aPages[(size_t)t.aItems[i].nPage].push_back({{'e', 'a', 'r', ' '}, 1, 1, (uint8_t)(i % 10), (uint8_t)(i / 10), ItemOf(i).Write()});
        }
    }
    if (t.anStack[p]) {
        s.aStacks.push_back({{'r', '0', '1', ' '}, (uint8_t)t.anStack[p]});
    }
    Bytes a;
    if (!StashFile::Build(s, "", StashFile::Kind::Softcore, &a)) {
        abort();
    }
    return a;
}

// ---- what they do ----

struct Op {
    enum What { Move, Give, Drop, PickUp, GemIn, GemOut, Save, Leave } eWhat;
    int nPlayer = 0;
    int nItem = 0, nTo = -1;  // Move: the page or -1; Give: to whom. Save: 1: what the guests answer is not read yet
};
using Play = std::vector<Op>;

// Out of the stash and to the host; in and out before the first Written (REVIEW-3 S1, both ways); somebody leaves after a drop.
const Play kPlay = {
    {Op::Move, 1, 7, -1}, {Op::Give, 1, 7, 0},  {Op::Save},
    {Op::Move, 0, 0, 1},  {Op::Give, 2, 10, 1}, {Op::GemIn, 1}, {Op::Save, 0, 0, 1}, {Op::GemOut, 1}, {Op::Save, 0, 0, 1},
    {Op::GemOut, 1},      {Op::Save, 0, 0, 1},  {Op::GemIn, 1}, {Op::Save},
    {Op::Move, 1, 10, 1}, {Op::Drop, 2, 11},    {Op::PickUp, 1, 11}, {Op::Leave, 2},
    {Op::Move, 0, 7, 0},  {Op::Save},           {Op::Give, 1, 11, 0}, {Op::Move, 1, 9, -1}, {Op::Save},
};

bool CanDo(const World& t, const Op& o) {
    if (o.eWhat == Op::Save) {
        return true;
    }
    const Where& tItem = t.aItems[o.nItem];
    const bool bHas = tItem.nPlayer == o.nPlayer;
    if (!t.abIn[o.nPlayer]) {
        return false;
    }
    switch (o.eWhat) {
    case Op::Move: return bHas && tItem.nPage != o.nTo && (tItem.nPage < 0 || o.nTo < 0);
    case Op::Give: return bHas && tItem.nPage < 0 && t.abIn[o.nTo] && o.nTo != o.nPlayer;
    case Op::Drop: return bHas && tItem.nPage < 0;
    case Op::PickUp: return tItem.nPlayer < 0;
    case Op::GemIn: return t.anGems[o.nPlayer] > 0;
    case Op::GemOut: return t.anStack[o.nPlayer] > 0;
    default: return true;
    }
}
void Apply(World* pt, const Op& o) {
    switch (o.eWhat) {
    case Op::Move: pt->aItems[o.nItem].nPage = (int8_t)o.nTo; break;
    case Op::Give: pt->aItems[o.nItem].nPlayer = (int8_t)o.nTo; break;
    case Op::Drop: pt->aItems[o.nItem].nPlayer = -1; break;
    case Op::PickUp: pt->aItems[o.nItem].nPlayer = (int8_t)o.nPlayer; break;
    case Op::GemIn: pt->anGems[o.nPlayer]--, pt->anStack[o.nPlayer]++; break;
    case Op::GemOut: pt->anGems[o.nPlayer]++, pt->anStack[o.nPlayer]--; break;
    default: break;
    }
}
// What the guest's client sends for it: opening the tab, then the move.
std::vector<Bytes> CommandsOf(const World& t, const Op& o) {
    const auto Command = [](uint32_t nCommand, uint32_t nBits) {
        return Bytes{0x4F, (uint8_t)nCommand, (uint8_t)(nCommand >> 8), (uint8_t)(nBits >> 16), (uint8_t)(nBits >> 24), (uint8_t)nBits, (uint8_t)(nBits >> 8)};
    };
    switch (o.eWhat) {
    case Op::Move: return {Command(0x100, 1 | (uint32_t)std::max<int>(o.nTo, t.aItems[o.nItem].nPage) << 8), Command(0x101, (uint32_t)o.nItem)};
    case Op::GemIn: return {Command(0x100, 2), Command(0x103, 0)};
    case Op::GemOut: return {Command(0x100, 2), Command(0x102, 1)};
    default: return {Bytes{0x17, 1, 0, 0, 0}};
    }
}

// ---- messages ----

enum Message : uint8_t { kZero, kJoined, kReady, kDo, kCommand, kDone, kBundle, kWritten, kFailed, kAll, kLeave, kCollect, kKept, kLater, kNothing, kUnknown, kGot };

bool Send(int nSocket, Message e, const Bytes& a = {}) {
    Bytes aAll = {(uint8_t)e};
    aAll.insert(aAll.end(), a.begin(), a.end());
    static const char* const kWhat[] = {"zero", "joined", "ready", "do", "command", "done", "bundle", "written", "failed", "all", "leave", "collect", "kept", "later", "nothing", "unknown", "got"};
    if (Disk::Step(std::string("message ") + kWhat[e], false, [&] { return (long)send(nSocket, aAll.data(), aAll.size(), MSG_NOSIGNAL); }) == (long)aAll.size()) {
        return true;
    }
    shutdown(nSocket, SHUT_RDWR);  // as the gate does: a connection that lost something is closed
    return false;
}
bool Receive(int nSocket, Message* pe, Bytes* pa) {
    pa->resize(kMostPacked + 1);
    const ssize_t n = recv(nSocket, pa->data(), pa->size(), 0);
    if (n <= 0) {
        return false;
    }
    *pe = (Message)(*pa)[0];
    pa->erase(pa->begin());
    pa->resize((size_t)n - 1);
    return true;
}
template <class T>
Bytes Raw(const T& t) {
    return Bytes((const uint8_t*)&t, (const uint8_t*)&t + sizeof(t));
}
template <class T>
T As(const Bytes& a) {
    T t{};
    memcpy(&t, a.data(), std::min(a.size(), sizeof(t)));
    return t;
}
struct Joining {
    uint64_t nHosting;
    uint32_t nSeat;
    Secret tCollect;
};
struct Asking {
    std::array<uint8_t, 16> aId;
    uint32_t nWritten;
};

// ---- the host ----

bool g_bOverlap = false;
constexpr int kStrange = 77;  // the exit of a process that met something the design excludes
[[noreturn]] void Strange(const std::string& s) {
    fprintf(stderr, "%s\n", s.c_str());
    _exit(kStrange);
}
template <class Fn>
void Until(const char* szWhat, Fn fn) {
    for (int i = 0; !fn(); i++) {
        if (i > 100000) {
            Strange(std::string("waited in vain: ") + szWhat);
        }
        const timespec tLittle = {0, 100000};
        nanosleep(&tLittle, nullptr);
    }
}

class HostSide {
public:
    HostSide(const int (&anSocket)[kPlayers]) { memcpy(m_anSocket, anSocket, sizeof(m_anSocket)); }

    int Run(uint64_t nHosting, const Play& aPlay) {
        Bundle tOwn;
        Verdict eVerdict;
        std::string sWhy;
        if (!m_t.Begin(nHosting, kNames[0], true, &tOwn, &eVerdict, &sWhy)) {
            return Refused(eVerdict, sWhy);
        }
        m_tWorld = Start();
        for (int p = 1; p < kPlayers; p++) {
            Message e;
            Bytes a;
            Bundle tZero;
            Owner tOwner;
            if (!Receive(m_anSocket[p], &e, &a) || e != kZero || Unpack(a.data(), a.size(), &tZero) != Reading::Good) {
                m_tWorld.abIn[p] = false;
                continue;
            }
            if (!m_t.Check(tZero, &tOwner, &eVerdict)) {
                Strange("a guest is refused");
            }
            Joining tJoining{nHosting, (uint32_t)p, {}};
            tJoining.tCollect.aId.fill((uint8_t)(nHosting * 16 + (uint64_t)p));
            tJoining.tCollect.aKey.fill((uint8_t)p);
            m_t.Joined(p, tOwner, tZero, tJoining.tCollect);
            // Somebody who is lost before "ready" was never in the world.
            m_tWorld.abIn[p] = Send(m_anSocket[p], kJoined, Raw(tJoining)) && Receive(m_anSocket[p], &e, &a) && e == kReady;
            if (!m_tWorld.abIn[p]) {
                m_t.Leaves(p);
            }
        }
        for (size_t i = 0; i < aPlay.size(); i++) {
            const Op& o = aPlay[i];
            if (!CanDo(m_tWorld, o)) {
                continue;
            }
            if (o.eWhat == Op::Save) {
                Save(o.nTo == 1);
            } else if (o.eWhat == Op::Leave) {
                Lose(o.nPlayer);  // without waiting for the last bundle: it is kept
            } else if (o.nPlayer == 0 || Ask(o, i)) {
                Apply(&m_tWorld, o);
            }
        }
        Save(false, true);
        for (int p = 1; p < kPlayers; p++) {
            if (m_tWorld.abIn[p] && m_t.AllConfirmed(p)) {
                (void)Send(m_anSocket[p], kAll, Raw(m_t.StateOf(p).nWritten));
            }
        }
        m_t.End();
        return 0;
    }

    // Another hosting later: whoever has a note collects.
    int Collect(uint64_t nHosting) {
        Bundle tOwn;
        Verdict eVerdict;
        std::string sWhy;
        if (!m_t.Begin(nHosting, kNames[0], true, &tOwn, &eVerdict, &sWhy)) {
            return Refused(eVerdict, sWhy);
        }
        for (int p = 1; p < kPlayers; p++) {
            Message e;
            Bytes a;
            while (Receive(m_anSocket[p], &e, &a)) {
                const Asking t = As<Asking>(a);
                std::array<uint8_t, 32> aKey;
                if (e == kGot) {
                    m_t.KeptDone(t.aId, t.nWritten, false);
                    continue;
                }
                if (!m_t.FindKey(t.aId, &aKey)) {
                    (void)Send(m_anSocket[p], kUnknown);
                    continue;
                }
                Packed tPacked;
                Keeps eKeeps = Keeps::Later;
                Until("an answer about a kept save", [&] { return (eKeeps = m_t.Kept(t.aId, t.nWritten, &tPacked)) != Keeps::Later || m_t.IsFull(); });
                (void)Send(m_anSocket[p], eKeeps == Keeps::Bundle ? kKept : eKeeps == Keeps::Nothing ? kNothing : kLater, tPacked.pa ? *tPacked.pa : Bytes());
            }
            // Whoever is done, or has no note, must be let in: by name nothing newer may be left.
            const Owner tOwner = {kNames[p], 1, 0x5F000000 + (uint32_t)p};
            if (g_bAllWorks && m_t.HasNewer(tOwner)) {
                Strange(std::string(kNames[p]) + " is locked out");
            }
        }
        m_t.End();
        return 0;
    }

private:
    static int Refused(Verdict eVerdict, const std::string& sWhy) {
        if (eVerdict != Verdict::NoSpaceHere && eVerdict != Verdict::Failed) {
            Strange("the host's own pair is refused: " + std::to_string((int)eVerdict) + " " + sWhy);
        }
        return 5;
    }
    void Save(bool bHold, bool bLast = false) {
        std::vector<Taken> a;
        for (int p = 0; p < kPlayers; p++) {
            if (m_tWorld.abIn[p]) {
                Taken t;
                t.nSeat = p;
                t.aCharacter = CharacterOf(m_tWorld, p, g_p->nFrames + 1);
                Bytes aStash = StashOf(m_tWorld, p);
                t.eStash = aStash == m_aLast[p] ? Taken::Unchanged : Taken::Whole;
                if (t.eStash == Taken::Whole) {
                    m_aLast[p] = std::move(aStash);
                    t.aStash = m_aLast[p];
                    std::fill(t.aStash.end() - 4, t.aStash.end(), (uint8_t)0);  // as the game's step hands it over
                }
                a.push_back(std::move(t));
            }
        }
        g_p->aFrames[g_p->nFrames + 1] = m_tWorld;
        g_p->nFrames++;
        const uint32_t nFrame = m_t.Frame(std::move(a));
        if (nFrame != g_p->nFrames) {
            Strange("a frame is not taken");
        }
        if (g_bOverlap && !bLast && nFrame % 3) {
            return;  // the next one comes while this one is written
        }
        SaveInfo t;
        Until("the frame and the host's own pair", [&] {
            t = m_t.StateOf(0);
            return t.nWritten >= nFrame || t.eState == SaveState::HostIsFull || t.eState == SaveState::NoSpace || t.eState == SaveState::WriteFailed;
        });
        g_p->nOnHost = t.nOnDisk;
        g_p->anTold[0] = t.nWritten;
        for (int p = 1; p < kPlayers; p++) {
            const Packed tPacked = m_tWorld.abIn[p] ? m_t.ToSend(p) : Packed();
            if (tPacked.pa) {
                m_anWaiting[p] += Send(m_anSocket[p], kBundle, *tPacked.pa);
            }
            if (!bHold) {
                Answers(p);
            }
        }
        if (!bHold) {  // what was confirmed leaves the file now
            Until("the confirmed saves to leave the file", [&] {
                for (int p = 1; p < kPlayers; p++) {
                    const SaveInfo i = m_t.StateOf(p);
                    if (i.nNumber && i.nWritten == i.nNumber && !m_t.AllConfirmed(p) && !m_t.IsFull()) {
                        return false;
                    }
                }
                return true;
            });
        }
    }
    void Answers(int p) {
        while (m_anWaiting[p] > 0) {
            Message e;
            Bytes a;
            if (!Receive(m_anSocket[p], &e, &a)) {
                m_anWaiting[p] = 0;
                Lose(p);
                return;
            }
            m_anWaiting[p]--;
            Answer(p, e, a);
        }
    }
    void Answer(int p, Message e, const Bytes& a) {
        const uint32_t n = As<uint32_t>(a);
        if (e == kWritten) {
            m_t.Confirmed(p, n);
        } else if (e == kFailed) {
            m_t.Failed(p, n, SaveState::NoSpace);
        }
    }
    // The guest sends the commands; only when they have come does it happen here.
    bool Ask(const Op& o, size_t nOp) {
        const int p = o.nPlayer;
        if (Send(m_anSocket[p], kDo, Raw(std::make_pair((uint32_t)nOp, m_tWorld)))) {
            Message e;
            Bytes a;
            while (Receive(m_anSocket[p], &e, &a)) {
                if (e == kDone) {
                    return true;
                }
                if (e == kWritten || e == kFailed) {
                    m_anWaiting[p]--;
                    Answer(p, e, a);
                }
            }
        }
        Lose(p);
        return false;
    }
    void Lose(int p) {
        if (!m_tWorld.abIn[p]) {
            return;
        }
        (void)Send(m_anSocket[p], kLeave);
        Save(true);  // everybody, with the one who goes
        m_tWorld.abIn[p] = false;
        m_t.Leaves(p);
    }

    HostSaves m_t;
    World m_tWorld{};
    Bytes m_aLast[kPlayers];
    int m_anSocket[kPlayers];
    int m_anWaiting[kPlayers] = {};
};

// ---- a guest ----

int GuestPlays(int p, int nSocket, const Play& aPlay) {
    GuestSaves t;
    Bundle tZero;
    Verdict eVerdict;
    std::string sWhy;
    if (!t.Begin(kNames[p], true, &tZero, &eVerdict, &sWhy)) {
        return eVerdict == Verdict::NoSpaceHere || eVerdict == Verdict::Failed ? 5 : (fprintf(stderr, "guest refused: %s\n", sWhy.c_str()), kStrange);
    }
    Bytes a;
    Message e;
    Game tGame;
    tGame.sHost = kNames[0];
    if (!Pack(&tZero, &a) || !Send(nSocket, kZero, a) || !Receive(nSocket, &e, &a) || e != kJoined) {
        return 0;
    }
    const Joining tJoining = As<Joining>(a);
    if (!t.MakeNote(tGame, tJoining.nHosting, tJoining.nSeat, tJoining.tCollect) || !Send(nSocket, kReady)) {
        return 0;
    }
    while (Receive(nSocket, &e, &a)) {
        if (e == kDo) {
            const auto tDo = As<std::pair<uint32_t, World>>(a);
            for (const Bytes& aCommand : CommandsOf(tDo.second, aPlay[tDo.first])) {
                if (!t.BeforeSending(aCommand.data(), aCommand.size())) {
                    return 0;  // leaves the game
                }
                (void)Send(nSocket, kCommand, aCommand);
            }
            (void)Send(nSocket, kDone);
        } else if (e == kBundle) {
            Bundle tBundle;
            if (Unpack(a.data(), a.size(), &tBundle) != Reading::Good) {
                Strange("a bundle that can't be read");
            }
            const SaveState eState = t.Arrived(tBundle);
            if (getenv("TRACE")) {
                fprintf(stderr, "%s: number %u, stash %d, at step %d: state %d\n", kNames[p], tBundle.nNumber, (int)tBundle.eStash, Disk::The().nSteps, (int)eState);
            }
            if (eState == SaveState::Refused) {
                Strange("a guest refuses number " + std::to_string(tBundle.nNumber));
            }
            if (eState == SaveState::Written) {
                g_p->anTold[p] = tBundle.nNumber;
            }
            (void)Send(nSocket, eState == SaveState::Written ? kWritten : kFailed, Raw(tBundle.nNumber));
        } else if (e == kAll) {
            t.AllConfirmed(As<uint32_t>(a));
        } else if (e == kLeave) {
            break;
        }
    }
    t.End();
    return 0;
}

int GuestCollects(int nSocket) {
    std::vector<NoteInfo> aNotes;
    NotesState eState = NotesState::NotYet;
    Until("the notes", [&] { return (eState = Notes("", &aNotes)) != NotesState::NotYet; });
    if (eState == NotesState::Unreadable) {
        Strange("a note can't be read");
    }
    for (const NoteInfo& tNote : aNotes) {
        GuestSaves t;
        Secret tCollect;
        uint32_t nWritten;
        Print tCharacter, tStash;
        if (!t.Open(tNote.nId, &tCollect, &nWritten, &tCharacter, &tStash)) {
            Strange("a note can't be opened");
        }
        Message e = kLater;
        Bytes a;
        while (Send(nSocket, kCollect, Raw(Asking{tCollect.aId, nWritten})) && Receive(nSocket, &e, &a) && e == kKept) {
            Bundle tBundle;
            (void)Unpack(a.data(), a.size(), &tBundle);
            const Collected tCollected = t.Weigh(tBundle, 0);
            if (tCollected.eWhat != Collected::Delivered) {
                Strange("collecting asks or fails: " + std::to_string((int)tCollected.eWhat) + " " + tCollected.sWhy);
            }
            nWritten = tBundle.nNumber;
            (void)Send(nSocket, kGot, Raw(Asking{tCollect.aId, nWritten}));
        }
        if (e == kNothing) {  // not for kUnknown: anybody could say that
            t.AllConfirmed(nWritten);
        }
        t.End();
    }
    return 0;
}

// ---- a round ----

struct Kill {
    int nWho = -1;  // -1: nobody
    Disk::Do eDo = Disk::Do::Nothing;
    int nAt = 0;
    Disk::Do eThen = Disk::Do::Nothing;  // after a failure: the end, nLater steps after it
    int nLater = 0;

    bool IsCut() const { return std::max(eDo, eThen) >= Disk::Do::Power; }
};
std::string g_sBase;
uint32_t g_nSeed = 2;
int g_nMostFailures = 20;
std::string RootOf(int p) { return g_sBase + "/" + kNames[p]; }

struct Ended {
    bool abKilled[kPlayers] = {};
    int anExit[kPlayers] = {};
};
// All three as processes. abGoOn: what a killed one had not synced may still be lost.
Ended Together(const Kill& tKill, const bool (&abGoOn)[kPlayers], bool bLoad, const std::function<int(int, const int (&)[kPlayers])>& fnRun) {
    int aanPair[kPlayers][2];
    for (int p = 1; p < kPlayers; p++) {
        if (socketpair(AF_UNIX, SOCK_SEQPACKET, 0, aanPair[p]) != 0) {
            abort();
        }
    }
    g_bAllWorks = tKill.nWho < 0;
    fflush(nullptr);
    Disk::Random(g_nSeed);
    pid_t anPid[kPlayers];
    for (int p = 0; p < kPlayers; p++) {
        anPid[p] = fork();
        if (anPid[p]) {
            continue;
        }
        prctl(PR_SET_PDEATHSIG, SIGKILL);
        alarm(120);
        int anSocket[kPlayers] = {-1, -1, -1};
        for (int i = 1; i < kPlayers; i++) {
            if (p == 0 || p == i) {
                anSocket[p == 0 ? i : 0] = aanPair[i][p == 0 ? 0 : 1];
            }
            if (p != 0) {
                close(aanPair[i][0]);
            }
            if (p != i) {
                close(aanPair[i][1]);
            }
        }
        Disk::The().sRoot = RootOf(p);
        setenv("D2_INSTALL_DIR", RootOf(p).c_str(), 1);
        const bool bMe = tKill.nWho == p;
        Disk::Arm(bMe ? tKill.eDo : Disk::Do::Nothing, bMe ? tKill.nAt : -1, tKill.eDo == Disk::Do::FailAll ? EIO : ENOSPC, abGoOn[p]);
        if (bMe && tKill.eThen != Disk::Do::Nothing) {
            Disk::The().eThen = tKill.eThen;
            Disk::The().nThen = tKill.nAt + tKill.nLater;
        }
        int nExit = fnRun(p, anSocket);
        if (nExit == 0 && bLoad) {  // the next start of the app, which may still have to finish the stash's own pending file
            const StashFile::Lock tLock(RootOf(p) + "/Save", "");
            nExit = tLock.IsHeld() && StashFile::Recover(tLock, StashFile::Kind::Softcore).MayLoad() ? 0 : kStrange + 1;
        }
        Disk::PutSure();
        if (getenv("TRACE")) {
            std::string s;
            for (size_t i = 0; i < Disk::The().aLog.size(); i++) {
                s += std::string(kNames[p]) + " " + std::to_string(i) + " " + Disk::The().aLog[i] + "\n";
            }
            printf("%s", s.c_str());
            fflush(stdout);
        }
        g_p->anSteps[p] = Disk::The().nSteps;
        _exit(nExit);
    }
    for (int p = 1; p < kPlayers; p++) {
        close(aanPair[p][0]);
        close(aanPair[p][1]);
    }
    Ended t;
    for (int p = 0; p < kPlayers; p++) {
        int nStatus = 0;
        while (waitpid(anPid[p], &nStatus, 0) < 0 && errno == EINTR) {
        }
        t.abKilled[p] = WIFSIGNALED(nStatus) && WTERMSIG(nStatus) == SIGKILL;
        t.anExit[p] = WIFEXITED(nStatus) ? WEXITSTATUS(nStatus) : -WTERMSIG(nStatus);
    }
    return t;
}

void SetUp() {
    memset(g_p, 0, sizeof(*g_p));
    const World t = g_p->aFrames[0] = Start();
    for (int p = 0; p < kPlayers; p++) {
        Disk::The().sRoot = RootOf(p);
        const Bytes a = CharacterOf(t, p, 0), aStash = StashOf(t, p);
        Disk::SetAll({{"Save/" + std::string(kNames[p]) + ".d2s", std::string(a.begin(), a.end())},
                      {"Save/SharedStash-Softcore.d2pstash", std::string(aStash.begin(), aStash.end())}});
    }
}

// Which frame each phone holds, and whether it holds exactly that. "" when all is well.
std::string Look() {
    int anFrame[kPlayers];
    std::string sAll;
    Bytes aCharacter[kPlayers], aStash[kPlayers];
    for (int p = 0; p < kPlayers; p++) {
        const std::string s = Disk::Get(RootOf(p) + "/Save/" + kNames[p] + ".d2s"), sStash = Disk::Get(RootOf(p) + "/Save/SharedStash-Softcore.d2pstash");
        aCharacter[p].assign(s.begin(), s.end());
        aStash[p].assign(sStash.begin(), sStash.end());
        anFrame[p] = -1;
        for (uint32_t n = 0; n <= g_p->nFrames; n++) {
            if (g_p->aFrames[n].abIn[p] && aCharacter[p] == CharacterOf(g_p->aFrames[n], p, n)) {
                anFrame[p] = (int)n;
            }
        }
        sAll += " " + std::to_string(anFrame[p]);
    }
    if (anFrame[0] < 0 || (uint32_t)anFrame[0] < g_p->nOnHost) {
        return "the host has frame" + sAll + ", and " + std::to_string(g_p->nOnHost) + " was told to be there";
    }
    for (int p = 0; p < kPlayers; p++) {
        int n = anFrame[0];
        while (!g_p->aFrames[n].abIn[p]) {
            n--;
        }
        if (anFrame[p] != n) {
            return "frames" + sAll + ": " + kNames[p] + " should have " + std::to_string(n);
        }
        if (aStash[p] != StashOf(g_p->aFrames[n], p)) {
            return "frames" + sAll + ": the stash of " + kNames[p] + " is another one";
        }
        if ((uint32_t)n < g_p->anTold[p]) {
            return "frames" + sAll + ": " + kNames[p] + " was told " + std::to_string(g_p->anTold[p]);
        }
    }
    return "";
}

// False: the step was never reached.
bool Round(const Kill& tKill, const Play& aPlay, const Kill& tSecond = {}) {
    SetUp();
    const bool abFresh[kPlayers] = {};
    const Ended t = Together(tKill, abFresh, false, [&](int p, const int (&anSocket)[kPlayers]) {
        return p ? GuestPlays(p, anSocket[0], aPlay) : HostSide(anSocket).Run(1, aPlay);
    });
    const bool bReached = tKill.nWho >= 0 && (t.abKilled[tKill.nWho] || (tKill.eDo < Disk::Do::KillBefore && g_p->anSteps[tKill.nWho] > tKill.nAt));
    std::string sWrong;
    for (int p = 0; p < kPlayers; p++) {
        if ((t.anExit[p] != 0 && t.anExit[p] != 5 && !t.abKilled[p]) || (t.abKilled[p] && tKill.nWho != p)) {
            sWrong += std::string(kNames[p]) + " ended with " + std::to_string(t.anExit[p]) + "; ";
        }
    }
    const auto Again = [&](const Kill& tNow, uint64_t nHosting, bool bFirst) {
        bool abGoOn[kPlayers];
        for (int p = 0; p < kPlayers; p++) {
            abGoOn[p] = !(bFirst && t.abKilled[p] && tKill.IsCut());
        }
        const Ended e = Together(tNow, abGoOn, tNow.nWho < 0, [&](int p, const int (&anSocket)[kPlayers]) {
            return p ? GuestCollects(anSocket[0]) : HostSide(anSocket).Collect(nHosting);
        });
        for (int p = 0; p < kPlayers; p++) {
            if (e.anExit[p] != 0 && !(tNow.nWho >= 0)) {
                sWrong += std::string(kNames[p]) + " collecting ended with " + std::to_string(e.anExit[p]) + "; ";
            }
        }
        return e.abKilled[std::max(0, tNow.nWho)];
    };
    if (tSecond.nWho >= 0) {
        const bool bCut = Again(tSecond, 2, true) && tSecond.IsCut();
        bool abGoOn[kPlayers];
        for (int p = 0; p < kPlayers; p++) {
            abGoOn[p] = !(bCut && p == tSecond.nWho);
        }
        const Ended e = Together({}, abGoOn, true, [&](int p, const int (&anSocket)[kPlayers]) { return p ? GuestCollects(anSocket[0]) : HostSide(anSocket).Collect(3); });
        for (int p = 0; p < kPlayers; p++) {
            if (e.anExit[p] != 0) {
                sWrong += std::string(kNames[p]) + " the second time ended with " + std::to_string(e.anExit[p]) + "; ";
            }
        }
    } else {
        Again({}, 2, true);
    }
    sWrong += Look();
    if (!sWrong.empty()) {
        g_nFailures++;
        if (g_nFailures <= g_nMostFailures) {
            printf("FAIL who %d do %d at %d, then who %d do %d at %d: %s\n", tKill.nWho, (int)tKill.eDo, tKill.nAt, tSecond.nWho, (int)tSecond.eDo, tSecond.nAt,
                   sWrong.c_str());
        }
    }
    return bReached;
}

int Sweep(int nWho, Disk::Do eDo, int nFirst, int nEvery) {
    int nAt = nFirst, n = 0;
    while (g_nFailures < g_nMostFailures && Round({nWho, eDo, nAt}, kPlay)) {
        nAt += nEvery;
        n++;
    }
    return n;
}

Play RandomPlay(std::mt19937* pt) {
    const auto Up = [&](int n) { return (int)((*pt)() % (uint32_t)n); };
    Play a;
    for (int i = 0, nSaves = 0, n = 8 + Up(50); i < n; i++) {
        Op o{(Op::What)Up(Op::Save), Up(kPlayers), Up(kItems)};
        if (Up(4) == 0 && nSaves++ < 14) {
            o = {Op::Save, 0, 0, Up(2)};
        } else if (Up(40) == 0) {
            o = {Op::Leave, 1 + Up(kPlayers - 1)};
        }
        o.nTo = o.eWhat == Op::Move ? Up(6) - 1 : o.eWhat == Op::Give ? Up(kPlayers) : o.nTo;
        if (o.eWhat == Op::Move && o.nTo > 4) {
            o.nTo = 4;
        }
        a.push_back(o);
    }
    return a;
}
// Any end of anybody at any moment, also some steps after a write that failed, and in half of the rounds a second one while they collect.
int Random(uint32_t nFirst, uint32_t nRounds) {
    int nReached = 0;
    for (uint32_t n = nFirst; n < nFirst + nRounds && g_nFailures < g_nMostFailures; n++) {
        std::mt19937 t(n);
        g_nSeed = n + 1;
        const auto Any = [&](int nMost) {
            Kill tKill{(int)(t() % kPlayers), (Disk::Do)(1 + t() % (uint32_t)Disk::Do::PowerMix), (int)(t() % (1 + t() % (uint32_t)nMost))};
            if (tKill.eDo < Disk::Do::KillBefore && t() % 4) {
                tKill.eThen = Disk::kKills[t() % std::size(Disk::kKills)];
                tKill.nLater = 1 + (int)(t() % (1 + t() % 40));
            }
            return tKill;
        };
        const Play aPlay = RandomPlay(&t);
        const Kill tFirst = Any(400), tSecond = t() % 2 ? Any(60) : Kill{};
        const int nBefore = g_nFailures;
        nReached += Round(tFirst, aPlay, tSecond);
        if (g_nFailures != nBefore) {
            printf("  that was: random %u 1, then do %d %d steps later\n", n, (int)tFirst.eThen, tFirst.nLater);
        }
    }
    return nReached;
}

}  // namespace

namespace Win32Posix::Wifi {
std::shared_ptr<const Check::ItemTables> Tables() { return g_pTables; }
namespace Device {
std::string PrivateFolder() { return Disk::The().sRoot + "/private"; }
}  // namespace Device
}  // namespace Win32Posix::Wifi

// Without a word: nobody is killed. "sweep WHO DO [FIRST EVERY]": that one at every step, or a part of them. "round WHO DO AT [WHO DO AT]": one round.
// "part WHO [I N]": a fifth of all its sweeps, or the I-th of N parts of that. "random FIRST N": N rounds made from the numbers FIRST and up;
// "overlap FIRST N": the same with two of three frames coming before the one before is written.
int main(int nArgs, char** aszArgs) {
    const Made::Files aFiles = Made::MakeTables();
    std::string sWhy;
    g_pTables = Win32Posix::Check::ItemTables::Load(Made::ReadFrom(aFiles), &sWhy);
    CHECK(g_pTables != nullptr);
    g_p = (Shared*)mmap(nullptr, sizeof(Shared), PROT_READ | PROT_WRITE, MAP_SHARED | MAP_ANONYMOUS, -1, 0);
    char szHere[PATH_MAX];
    g_sBase = std::string(getcwd(szHere, sizeof(szHere))) + "/wifi-kill-test-" + std::to_string(getpid());
    mkdir(g_sBase.c_str(), 0755);
    for (int p = 0; p < kPlayers; p++) {
        mkdir(RootOf(p).c_str(), 0755);
        for (const char* sz : {"/Save", "/private", "/Save backup"}) {
            mkdir((RootOf(p) + sz).c_str(), 0755);
        }
    }
    if (const char* sz = getenv("MOST")) {
        g_nMostFailures = atoi(sz);
    }
    const std::string sWhat = nArgs > 1 ? aszArgs[1] : "";
    const auto Arg = [&](int n) { return nArgs > n ? atoi(aszArgs[n]) : -1; };
    if (sWhat == "sweep") {
        printf("%d steps\n", Sweep(Arg(2), (Disk::Do)Arg(3), std::max(0, Arg(4)), std::max(1, Arg(5))));
    } else if (sWhat == "part") {  // for CTest: every kind of end, at every fifth step each, and all steps over the kinds
        int n = 0;
        for (int i = 1; i <= (int)Disk::Do::PowerMix; i++) {
            n += Sweep(Arg(2), (Disk::Do)i, i % 5 + 5 * std::max(0, Arg(3)), 5 * std::max(1, Arg(4)));
        }
        printf("%d rounds\n", n);
    } else if (sWhat == "random" || sWhat == "overlap") {
        g_bOverlap = sWhat == "overlap";
        printf("%d of %d ended early\n", Random((uint32_t)Arg(2), (uint32_t)Arg(3)), Arg(3));
    } else if (sWhat == "round") {
        (void)Round({Arg(2), (Disk::Do)Arg(3), Arg(4)}, kPlay, {Arg(5), (Disk::Do)std::max(0, Arg(6)), Arg(7)});
    } else {
        (void)Round({}, kPlay);
        printf("%u frames\n", g_p->nFrames);
    }
    if (!g_nFailures) {
        std::filesystem::remove_all(g_sBase);
    }
    return Result();
}

#endif
