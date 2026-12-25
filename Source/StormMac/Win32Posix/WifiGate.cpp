// Wi-Fi play: the gate, the only owner of the connection (WifiPlay.h). The halves are WifiHost.cpp and WifiGuest.cpp.
#if 0  // the build looks for this include and then leaves d2_platform.h out (_reads_host in cmake/linux-modern.cmake)
#include "Source/StormMac/Win32Posix/Win32PosixHost.h"
#endif
#if D2_WIFI_PLAY

// Threads: any may call this; each half has its Loop for sockets and state, and Crews for handshakes and for files, which run without a lock.

#include <atomic>
#include <cstdio>
#include <map>
#include <mutex>
#include <thread>
#include <utility>

#include "Source/StormMac/Win32Posix/WifiGuest.h"
#include "Source/StormMac/Win32Posix/WifiHost.h"
#include "Source/StormMac/Win32Posix/WifiTables.h"

#ifndef D2_APP_VERSION
#error "D2_APP_VERSION is missing: cmake/mbedtls/mbedtls.cmake takes it from android/app/build.gradle"
#endif

namespace Win32Posix::Wifi {

static_assert(sizeof(D2_APP_VERSION) - 1 <= kMostAppVersion);

namespace {

using Half::GuestHalf;
using Half::HostHalf;
using Guard = std::lock_guard<std::mutex>;

struct Readiness {
    std::mutex t;
    std::thread tThread;
    bool bBegun = false, bDone = false;
    std::string sWhy;
    std::shared_ptr<const Check::ItemTables> pTables;
    ~Readiness() {
        if (tThread.joinable()) {
            tThread.join();
        }
    }
};
Readiness& Ready() {
    static Readiness s_t;
    return s_t;
}

void PrepareNow() {
    std::string sWhy;
    std::shared_ptr<const Check::ItemTables> pTables;
    if (!WhatIsPlayed().sWhyNot.empty()) {
        sWhy = WhatIsPlayed().sWhyNot;
    } else if (!Tls::StartCrypto()) {
        sWhy = "This phone can't encrypt the connection.";
    } else {
        pTables = LoadTables(&sWhy);
        if (!pTables && sWhy.empty()) {
            sWhy = "The game's tables can't be read.";
        }
    }
    Readiness& s = Ready();
    const Guard tLock(s.t);
    s.pTables = std::move(pTables);
    s.sWhy = std::move(sWhy);
    s.bDone = true;
}

std::atomic<uint32_t> g_nLongestStep{0};
std::atomic<bool> g_bJoinedLast{false};  // after the last hosting

struct HeldHost {
    std::mutex t;
    std::shared_ptr<HostHalf> p;
    bool bRefused = false;  // the last game was still being closed
    std::shared_ptr<HostHalf> Half() {
        const Guard tLock(t);
        return p;
    }
};

struct HeldGuest {
    std::mutex t;
    std::shared_ptr<GuestHalf> pCollect, pJoin;
    std::shared_ptr<GuestHalf> pPlayed;  // the last game that was put away, for the report
    std::vector<std::shared_ptr<GuestHalf>> aOld;  // still closing
    std::optional<Secret> tEntry;

    std::shared_ptr<GuestHalf> Join() {
        const Guard tLock(t);
        return pJoin;
    }
    std::shared_ptr<GuestHalf> Collect() {
        const Guard tLock(t);
        return pCollect;
    }
    // Ends what runs; returns the one that a new one has to wait for, each waits for the one before.
    std::shared_ptr<GuestHalf> PutAway() {
        if (const std::optional<Secret> tNew = pJoin ? pJoin->EntrySecret() : std::nullopt) {
            tEntry = tNew;
        }
        if (pJoin && pJoin->HasPlayed()) {
            pPlayed = pJoin;
        }
        for (std::shared_ptr<GuestHalf>* pp : {&pCollect, &pJoin}) {
            if (*pp) {
                (*pp)->Leave();
                aOld.push_back(std::move(*pp));
                pp->reset();
            }
        }
        while (!aOld.empty() && aOld.front()->IsOver()) {
            aOld.erase(aOld.begin());
        }
        return aOld.empty() ? nullptr : aOld.back();
    }
};

HeldHost* g_ptHost = nullptr;  // TheHost()'s and TheGuest()'s, set when they are made
HeldGuest* g_ptGuest = nullptr;

std::shared_ptr<HostHalf> AnyHost() {
    TheHost();
    return g_ptHost->Half();
}
std::shared_ptr<HostHalf> OpenHost() {
    const auto p = AnyHost();
    return p && p->IsOpen() ? p : nullptr;
}
std::shared_ptr<GuestHalf> AnyGuest() {
    TheGuest();
    return g_ptGuest->Join();
}
std::shared_ptr<GuestHalf> LastGuest() {
    TheGuest();
    const Guard tLock(g_ptGuest->t);
    return g_ptGuest->pJoin ? g_ptGuest->pJoin : g_ptGuest->pPlayed;
}

}  // namespace

void Prepare() {
    Readiness& s = Ready();
    const Guard tLock(s.t);
    if (s.bBegun && !(s.bDone && !s.pTables)) {
        return;
    }
    if (s.tThread.joinable()) {
        s.tThread.join();  // it has ended
    }
    s.bBegun = true;
    s.bDone = false;
    s.sWhy.clear();
    s.tThread = std::thread(PrepareNow);
}

bool IsReady(std::string* psWhy) {
    Readiness& s = Ready();
    const Guard tLock(s.t);
    *psWhy = s.bDone ? s.sWhy : "";
    return s.pTables != nullptr;
}

std::shared_ptr<const Check::ItemTables> Tables() {
    Readiness& s = Ready();
    const Guard tLock(s.t);
    return s.pTables;
}

bool Ours(Game* pt) {
    const auto pTables = Tables();
    if (!pTables) {
        return false;
    }
    const Played& tPlayed = WhatIsPlayed();
    pt->sGame = tPlayed.sGame;
    pt->sPatchSha = tPlayed.sPatchSha;
    pt->sAppVersion = D2_APP_VERSION;
    pt->nProtocol = kProtocol;
    pt->nRules = kRules;
    pt->tData = SumOf(*pTables);
    return true;
}

// ---- host ----

struct Host::Impl : HeldHost {};
Host::Host() : m_p(std::make_unique<Impl>()) { g_ptHost = m_p.get(); }
Host::~Host() = default;

void Host::Open(const Game& tGame, bool bPin, const std::string& sCharacter, bool bStash) {
    std::shared_ptr<HostHalf> pOld;
    const Guard tLock(m_p->t);
    m_p->bRefused = m_p->p && !m_p->p->IsOver();
    if (!m_p->bRefused) {
        pOld = std::exchange(m_p->p, std::make_shared<HostHalf>(tGame, bPin, sCharacter, bStash));
        g_bJoinedLast = false;
    }
}
bool Host::Opened(Verdict* peVerdict, std::string* psWhy) {
    const std::shared_ptr<HostHalf> p = m_p->Half();
    const Guard tLock(m_p->t);
    if (!p || m_p->bRefused) {
        *peVerdict = Verdict::Failed;
        *psWhy = p ? "The last game is still being saved." : "";
        return true;
    }
    return p->Opened(peVerdict, psWhy);
}
Shown Host::Show() {
    const auto p = m_p->Half();
    return p ? p->Show() : Shown{};
}
std::vector<Seat> Host::Seats() {
    const auto p = m_p->Half();
    return p ? p->Seats() : std::vector<Seat>{};
}
bool Host::Next(Event* peEvent, int* pnSeat) {
    const auto p = m_p->Half();
    return p && p->Next(peEvent, pnSeat);
}
void Host::Admit(int nSeat, bool bYes, uint32_t nAsk) {
    if (const auto p = m_p->Half()) {
        p->Admit(nSeat, bYes, nAsk);
    }
}
void Host::NewPin() {
    if (const auto p = m_p->Half()) {
        p->NewPin();
    }
}
void Host::Remove(int nSeat) {
    if (const auto p = m_p->Half()) {
        p->Remove(nSeat);
    }
}
void Host::SetClosed(bool bClosed) {
    if (const auto p = m_p->Half()) {
        p->SetClosed(bClosed);
    }
}
void Host::Pause() {
    if (const auto p = m_p->Half()) {
        p->Pause();
    }
}
void Host::Resume() {
    if (const auto p = m_p->Half()) {
        p->Resume();
    }
}
int Host::AskSave() {
    const auto p = m_p->Half();
    return p ? p->AskSave() : 0;
}
SaveState Host::WaitSave(int nAsk, int nMs) {
    const auto p = m_p->Half();
    return p ? p->WaitSave(nAsk, nMs) : SaveState::None;
}
void Host::Close(Event eWhy) {
    if (const auto p = m_p->Half()) {
        p->Close(eWhy);
    }
}
bool Host::IsClosing(int* pnSaved, int* pnAll) {
    *pnSaved = *pnAll = 0;
    const auto p = m_p->Half();
    return p && p->IsClosing(pnSaved, pnAll);
}
void Host::DontWait() {
    if (const auto p = m_p->Half()) {
        p->DontWait();
    }
}
Arrival Host::TakeArrival() {
    const auto p = m_p->Half();
    return p ? p->TakeArrival() : Arrival{};
}
bool Host::SaveWanted() {
    const auto p = m_p->Half();
    return p && p->SaveWanted();
}
uint32_t Host::Commit(std::vector<Taken> aEverybody) {
    const auto p = m_p->Half();
    return p ? p->Commit(std::move(aEverybody)) : 0;
}
bool Host::IsFull() {
    const auto p = m_p->Half();
    return p && p->IsFull();
}
World Host::Wanted() {
    const auto p = m_p->Half();
    return p ? p->Wanted() : World::Runs;
}
void Host::HasStopped() {
    if (const auto p = m_p->Half()) {
        p->HasStopped();
    }
}
void Host::CantLoad(int nSeat) {
    if (const auto p = m_p->Half()) {
        p->CantLoad(nSeat);
    }
}
void Host::Fault(int nSeat, const char* szRule) {
    if (const auto p = m_p->Half()) {
        p->Fault(nSeat, szRule);
    }
}

// ---- guest ----

struct Guest::Impl : HeldGuest {};
Guest::Guest() : m_p(std::make_unique<Impl>()) { g_ptGuest = m_p.get(); }
Guest::~Guest() = default;

void Guest::Collect(const Game& tGame, uint64_t nNote) {
    GuestHalf::Wish t;
    t.tGame = tGame;
    t.bCollect = true;
    t.nNote = nNote;
    Ours(&t.tOwn);
    const Guard tLock(m_p->t);
    t.pBefore = m_p->PutAway();
    m_p->pCollect = std::make_shared<GuestHalf>(std::move(t));
}
bool Guest::CollectResult(Collected* pt) {
    const auto p = m_p->Collect();
    return p ? p->CollectResult(pt) : (*pt = {}, true);
}
void Guest::Choose(Choice eChoice) {
    if (const auto p = m_p->Collect()) {
        p->Choose(eChoice);
    }
}
void Guest::Join(const Game& tGame, Entry eEntry, const std::string& sPin, const std::string& sCharacter, bool bStash) {
    GuestHalf::Wish t;
    t.tGame = tGame;
    t.eEntry = eEntry;
    t.sPin.reserve(32);  // outside of the object: moving it then leaves no copy behind
    t.sPin = sPin;
    t.sCharacter = sCharacter;
    t.bStash = bStash;
    Ours(&t.tOwn);
    const Guard tLock(m_p->t);
    t.pBefore = m_p->PutAway();
    if (eEntry == Entry::Again && m_p->tEntry) {
        t.tEntry = *m_p->tEntry;
    }
    m_p->pJoin = std::make_shared<GuestHalf>(std::move(t));
    g_bJoinedLast = true;
}
bool Guest::Result(Verdict* peVerdict, std::string* psWhy) {
    if (const auto p = m_p->Join()) {
        return p->Result(peVerdict, psWhy);
    }
    *peVerdict = Verdict::Failed;
    psWhy->clear();
    return true;
}
int Guest::AskSave() {
    const auto p = m_p->Join();
    return p ? p->AskSave() : 0;
}
SaveState Guest::WaitSave(int nAsk, int nMs) {
    const auto p = m_p->Join();
    return p ? p->WaitSave(nAsk, nMs) : SaveState::None;
}
void Guest::Leave() {
    for (const auto& p : {m_p->Collect(), m_p->Join()}) {
        if (p) {
            p->Leave();
        }
    }
}
void Guest::Pause() {
    if (const auto p = m_p->Join()) {
        p->SetAway(true);
    }
}
void Guest::Resume() {
    if (const auto p = m_p->Join()) {
        p->SetAway(false);
    }
}
SaveInfo Guest::LastSave() {
    const auto p = m_p->Join();
    return p ? p->LastSave() : SaveInfo{};
}
Loss Guest::LastLoss() {
    const auto pJoin = m_p->Join();
    const auto p = pJoin ? pJoin : m_p->Collect();
    return p ? p->LastLoss() : Loss{};
}
bool Guest::Joined(Game* pt) {
    const auto p = m_p->Join();
    return p && p->Joined(pt);
}
int Guest::HostAwayLeft() {
    const auto p = m_p->Join();
    return p ? p->HostAwayLeft() : 0;
}
bool Guest::EverybodySaved() {
    const auto p = m_p->Join();
    return p && p->EverybodySaved();
}
bool Guest::Next(Event* peEvent, std::string* psWho) {
    const auto p = m_p->Join();
    return p && p->Next(peEvent, psWho);
}

// ---- both ----

Host& TheHost() {
    static Host s_t;
    return s_t;
}
Guest& TheGuest() {
    static Guest s_t;
    return s_t;
}

Role Now() {
    const auto pGuest = AnyGuest();
    return OpenHost() ? Role::Host : pGuest && pGuest->IsIn() ? Role::Guest : Role::None;
}
int TakeClientSocket() {
    if (const auto pHost = OpenHost()) {
        return pHost->TakeClientSocket();
    }
    const auto pGuest = AnyGuest();
    return pGuest && pGuest->IsIn() ? pGuest->TakeClientSocket() : -1;
}
void ClientFault(const char* szRule) {
    fprintf(stderr, "Win32Posix: the connection ends: %s\n", szRule);
    if (const auto pHost = OpenHost()) {
        pHost->ClientFault();
    } else if (const auto pGuest = AnyGuest()) {
        pGuest->ClientFault();
    }
}
void NoteNetwork() {
    if (const auto pHost = OpenHost()) {
        pHost->NoteNetwork();
    }
}
void NoteEndGame() { TheHost().Close(Event::Ended); }
void NoteStep(uint32_t nMicros) {
    uint32_t n = g_nLongestStep;
    while (nMicros > n && !g_nLongestStep.compare_exchange_weak(n, nMicros)) {
    }
}

Facts Report() {
    Facts t;
    if (const auto pGuest = LastGuest(); pGuest && (!AnyHost() || (g_bJoinedLast && pGuest->HasPlayed()))) {
        pGuest->AddFacts(&t);
    } else if (const auto pHost = AnyHost()) {
        pHost->AddFacts(&t);
    }
    t.sAppVersion = D2_APP_VERSION;
    t.sPatchSha = WhatIsPlayed().sPatchSha;
    t.nLongestStep = g_nLongestStep;
    return t;
}

}  // namespace Win32Posix::Wifi

#endif
