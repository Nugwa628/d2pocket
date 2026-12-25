// Wi-Fi play: the host's half of the gate, one object per hosting. Class Host in WifiPlay.h says what each call means.
#pragma once

#if D2_WIFI_PLAY

#include <array>
#include <deque>
#include <map>
#include <optional>

#include "Source/StormMac/Win32Posix/WifiAddresses.h"
#include "Source/StormMac/Win32Posix/WifiFind.h"
#include "Source/StormMac/Win32Posix/WifiLine.h"
#include "Source/StormMac/Win32Posix/WifiPace.h"
#include "Source/StormMac/Win32Posix/WifiPin.h"
#include "Source/StormMac/Win32Posix/WifiSaves.h"
#include "Source/StormMac/Win32Posix/WifiStream.h"

namespace Win32Posix::Wifi::Half {

class HostHalf : private Loop {
public:
    HostHalf(const Game& tGame, bool bPin, const std::string& sCharacter, bool bStash, std::function<Time()> fnNow = BootNow);
    ~HostHalf() override;

    // Any thread; nothing waits but WaitSave.
    bool Opened(Verdict* peVerdict, std::string* psWhy);
    bool IsOpen();  // from Welcome until it is over
    bool IsOver();  // nothing of it goes on any more
    int TakeClientSocket();
    void ClientFault();
    void NoteNetwork();
    Shown Show();
    std::vector<Seat> Seats();
    bool Next(Event* peEvent, int* pnSeat);
    void Admit(int nSeat, bool bYes, uint32_t nAsk = 0);
    void NewPin();
    void Remove(int nSeat);
    void SetClosed(bool bClosed);
    void Pause();
    void Resume();
    int AskSave();
    SaveState WaitSave(int nAsk, int nMs);
    void Close(Event eWhy);
    bool IsClosing(int* pnSaved, int* pnAll);
    void DontWait();
    void AddFacts(Facts* ptFacts);
    void ClockChanged() { Wake(); }  // for tests, whose clock jumps

    // The server thread.
    Arrival TakeArrival();
    bool SaveWanted();
    uint32_t Commit(std::vector<Taken> aEverybody);
    bool IsFull() { return m_tSaves.IsFull(); }
    World Wanted();
    void HasStopped();
    void CantLoad(int nSeat);
    void Fault(int nSeat, const char* szRule);

private:
    using Id = std::array<uint8_t, 16>;
    enum class At { Plain, Shake, Hello, Waits, Asks, Upload, Check, Ready, Play, CollectAsk, CollectLook, CollectDone, Closing, Gone };

    // One connection.
    struct Caller {
        Caller(Socket tSocket, uint32_t nAddress, Time tNow) : tLine(std::move(tSocket), nAddress, Wire::Side::Guest, tNow) {}
        Line tLine;
        At eAt = At::Plain;
        Time tEnd{};
        bool bBusy = false;  // a worker has it; nobody else may touch the line
        bool bReadable = false, bWantWrite = false, bCanWrite = false, bStale = false, bSaid = false;
        Tls::Entry eEntry = Tls::Entry::Pin;
        Tls::PinBook::Ticket tTicket;
        Wire::Hello tHello;
        Pieces tPieces;
        std::shared_ptr<Bundle> pZero;
        Owner tOwner;
        Secret tEntry, tCollect;
        int nSeat = -1;
        Pace tPace;
        size_t nThrownAway = 0;  // sent to a server that has let them go
        // Alive
        Time tNextAlive{}, tTheirs{};
        uint32_t nTheirs = 0;
        bool bTheirs = false;
        // Collect
        uint32_t nWritten = 0, nGiven = 0;
        Time tLook{};
        bool bDone = false;
    };
    using CallerPtr = std::shared_ptr<Caller>;

    struct Ask {
        uint32_t nAsk = 0, nNumber = 0;
        uint64_t nDrainedAt = 0;  // the server's turn in which everything before the ask had been read; 0: not yet
        bool bTried = false;      // the frame for it wasn't taken: it waits for the next regular try
    };

    struct Slot {
        enum State { Free, Asks, Coming, Plays, Delivers } eState = Free;
        CallerPtr pCaller;  // null for the host, and once the connection is gone
        Owner tOwner;
        uint32_t nOrder = 0;  // no two that ever took a seat have the same
        uint8_t nLevel = 0;
        Pipe tServer, tClient;  // tClient: the host's only
        bool bServerReadable = false, bClientReadable = false;
        std::unique_ptr<ClientStream> pFromClient;
        std::unique_ptr<ServerStream> pFromServer;
        bool bLeaving = false;  // the server has been told
        bool bServerEnded = false, bGone = false;
        bool bWeak = false, bAway = false, bSaidEnd = false;
        bool bChecks = false;  // a worker looks at the character: the seat stays taken
        bool bCantLoad = false;  // the server says so, and removes them
        bool Leaves() const { return eState == Delivers || bLeaving || (eState == Plays && pFromClient->Now() == Phase::Leaving); }
        Wire::Ended::Why Reason(Wire::Ended::Why eElse) const { return bCantLoad ? Wire::Ended::CantLoad : eElse; }
        bool bMissed = false;  // the last frame with this player wasn't taken
        uint32_t nLast = 0;      // of the last frame this player was in
        uint32_t nTooLarge = 0;  // the last one this player was told about
        std::vector<Ask> aAsks;
        Time tFull{}, tDeliverEnd{};
        bool bFull = false;
    };

    struct Entry {
        std::array<uint8_t, 32> aKey{};
        Owner tOwner;
        uint64_t nOrder = 0;
    };

    void Step() override;
    void Watched(std::vector<Watch>* pa) override;

    void OpenJob();  // these three on the worker
    bool Listen(const Interface& tInterface, std::string* psWhy);
    void LookAtNetwork();
    void Answer(Verdict eVerdict, const std::string& sWhy);
    Game GameNow();

    void StepAccept();
    void StepCaller(const CallerPtr& p);
    void AtDoor(const CallerPtr& p);
    Wire::Door JudgeDoor(const CallerPtr& p, const Wire::Plain& t);
    void Shake(const CallerPtr& p);
    void OnShaken(const CallerPtr& p, Tls::Channel::Step eStep);
    void OnIn(const CallerPtr& p);
    void ShakeFailed(const CallerPtr& p);
    void ReadLine(const CallerPtr& p);
    bool OnFrame(const CallerPtr& p);
    void OnHello(const CallerPtr& p);
    void GiveSeat(const CallerPtr& p);
    Verdict JudgeHello(const CallerPtr& p);
    void Welcome(const CallerPtr& p);
    void OnUpload(const CallerPtr& p);
    void OnChecked(const CallerPtr& p, Verdict eVerdict);
    void OnReady(const CallerPtr& p);
    bool OnPlay(const CallerPtr& p);
    bool OnCollect(const CallerPtr& p);
    void LookForKept(const CallerPtr& p);
    void AnswerCollect(const CallerPtr& p, Wire::CollectAnswer::Has eHas, const Packed& tPacked = {});
    void StepAlive(const CallerPtr& p, Time tTurn);
    void Refuse(const CallerPtr& p, Verdict eVerdict);
    void Close(const CallerPtr& p);
    void CloseNow(const CallerPtr& p);  // nothing that waits is sent
    void Drop(const CallerPtr& p);      // the connection is gone
    void End(const CallerPtr& p, Wire::Ended::Why eWhy);
    void Detach(const CallerPtr& p);
    void TakenBack(const CallerPtr& p);      // the guest ends its own question
    void TryEnds(const CallerPtr& p);        // not with the right PIN
    void ForgetOldPin();                     // whoever still tries it is sent away
    bool MayComeBack(Caller& t) const;

    int FreeSlot() const;
    Seat SeatOf(int nSeat);
    SaveInfo SaveOf(int nSeat);
    void StepSlot(int nSeat);
    void ReadServer(int nSeat);
    void ReadClient(int nSeat);
    void BeginLeave(int nSeat);
    void OnServerEnded(int nSeat);
    void Free(int nSeat);
    void StepSaves();
    void SendBundle(int nSeat);
    void BeginRest();
    void StepPause();
    void SendAway();
    void StepClosing();
    void EndWorld(Wire::Ended::Why eWhy);
    void Finish();
    void ChangePin();
    void Answered(Slot* ptSlot);
    void AnswerAsks();
    SaveState StateOfAsk(int nAsk);
    void Tell(Event eEvent, int nSeat = 0);
    template <class T> void SendAll(const T& t);
    bool IsWaiting(const Caller& t) const;  // takes one of the places at the door
    bool IsFree(const Owner& tOwner) const;
    bool IsLeaving(const Owner& tOwner) const;
    void KeepAway(uint32_t nAddress);
    bool IsKeptAway(uint32_t nAddress);
    void ForgetEntries(const Owner& tOwner);
    void AddEntry(const Caller& t);

    // The loop's, under the lock.
    Game m_tGame;
    const bool m_bPin;
    const std::string m_sCharacter;
    const bool m_bStash;
    uint64_t m_nHosting = 0;
    bool m_bAnswered = false;
    Verdict m_eOpened = Verdict::Failed;
    std::string m_sWhy;
    bool m_bOpen = false, m_bOver = false, m_bAddressOnly = false, m_bClosed = false, m_bHotspot = false;
    Interface m_tInterface;
    Socket m_tListen;
    bool m_bCanAccept = false;
    bool m_bListens = false;      // on m_tInterface; m_tListen follows as soon as the loop has it
    bool m_bListenFails = false;  // though there is a network
    Time m_tListenAgain{};
    double m_fTokens = kNewConnectionsAtOnce;
    Time m_tTokens{}, m_tOpened{}, m_tPlayedTo{};
    std::vector<CallerPtr> m_aCallers;
    std::array<Slot, kMostPlayers> m_aSlots;
    uint32_t m_nSeatsGiven = 0;
    std::map<Id, Entry> m_tEntries;
    uint64_t m_nEntries = 0;  // given out so far
    Addresses<Time> m_tRefused;
    Addresses<bool> m_aToldLonger;
    std::deque<std::pair<Event, int>> m_aEvents;
    Socket m_tOwnClient;
    std::deque<Arrival> m_aArrivals;

    // saves
    std::vector<Ask> m_aAsks;  // the host's own
    int m_nAsks = 0;
    uint64_t m_nTurn = 0;
    uint32_t m_nFrame = 0;
    bool m_bAsksDone = false;  // set by Commit
    bool m_bReason = false, m_bFull = false, m_bNotTaken = false, m_bAnyCommit = false;
    Time m_tCommit{}, m_tTried{}, m_tLook{};
    std::array<Time, kMostPlayers> m_aHurried{}, m_aSaidAway{};  // by seat, whoever has it: until when its hurried saves count, and the last notice
    uint32_t m_nSeenOnDisk = 0;
    int m_nSaved = 0, m_nFailed = 0;

    // pause and end
    enum class Rest { None, WaitsForJoin, Drains, Stopped } m_eRest = Rest::None;
    Time m_tRestStep{}, m_tAwayEnd{};
    bool m_bWorldStands = false, m_bToldAllSaved = false;
    bool m_bRestAtOpen = false;  // Pause came before Welcome
    bool m_bEnding = false, m_bServerRuns = false, m_bServerStopped = false, m_bDontWait = false, m_bLastSaves = false, m_bFinishing = false;
    Time m_tEndLimit{};
    int m_nToConfirm = 0, m_nConfirmed = 0;
    std::vector<Seat> m_aLastSeats;  // who was there when the end began; Seats() says so until the next Open
    std::array<SaveInfo, kMostPlayers> m_aLastSaves{};  // once m_bFinishing: m_tSaves forgets its own
    Time m_tLastSaves{};

    // for the report
    std::deque<std::string> m_aVersions, m_aLostNames;  // the newest last
    int m_nMostPlayers = 1, m_nLost = 0, m_nCameBack = 0, m_nDelay = 0, m_nWorst = 0;

    HostSaves m_tSaves;
    Tls::PinBook m_tPins;
    Answerer m_tAnswerer;
    Crew m_tShakers{kHandshakesAtOnce};
    Crew m_tWorker{1};
};

}  // namespace Win32Posix::Wifi::Half

#endif
