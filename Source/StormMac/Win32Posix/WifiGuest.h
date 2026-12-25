// Wi-Fi play: the guest's half of the gate, one object per join or fetched save. Class Guest in WifiPlay.h says what each call means.
#pragma once

#if D2_WIFI_PLAY

#include <deque>
#include <optional>

#include "Source/StormMac/Win32Posix/WifiDevice.h"
#include "Source/StormMac/Win32Posix/WifiLine.h"
#include "Source/StormMac/Win32Posix/WifiSaves.h"
#include "Source/StormMac/Win32Posix/WifiStream.h"

namespace Win32Posix::Wifi::Half {

class GuestHalf : private Loop {
public:
    struct Wish {
        Game tGame, tOwn;
        bool bCollect = false;
        uint64_t nNote = 0;  // Collect's
        Entry eEntry = Entry::Pin;
        std::string sPin, sCharacter;
        bool bStash = false;
        Secret tEntry;                      // Entry::Again's
        std::shared_ptr<GuestHalf> pBefore;  // has to be over first, since it holds the character's lock
    };

    explicit GuestHalf(Wish tWish, std::function<Time()> fnNow = BootNow);
    ~GuestHalf() override;

    // Any thread; nothing waits but WaitSave and WaitOver.
    bool CollectResult(Collected* ptCollected);
    void Choose(Choice eChoice);
    bool Result(Verdict* peVerdict, std::string* psWhy);
    bool IsIn();  // from Welcome until Leave
    bool HasPlayed();
    bool IsOver();
    void WaitOver();
    int TakeClientSocket();
    void ClientFault();
    int AskSave();
    SaveState WaitSave(int nAsk, int nMs);
    void SetAway(bool bAway);  // the app is in the background, or back
    void Leave();
    SaveInfo LastSave();
    Loss LastLoss();
    bool Joined(Game* ptGame);
    std::optional<Secret> EntrySecret();
    int HostAwayLeft();
    bool EverybodySaved();
    bool Next(Event* peEvent, std::string* psWho);
    void AddFacts(Facts* ptFacts);
    void ClockChanged() { Wake(); }  // for tests, whose clock jumps

private:
    enum class At { Prepares, Connects, Plain, Shake, Answer, Seat, Notes, Play, CollectAnswer, CollectPieces, Weighs, Asks, Decides, CollectNote, Closing, Over };

    // In the order in which they go to the host.
    struct Outgoing {
        Bytes aMessage;     // empty: an ask
        uint32_t nAsk = 0;
    };
    struct Ask {
        uint32_t nAsk = 0, nNumber = 0;
        bool bAnswered = false;
        int nTroubles = 0;  // m_nTroubles when it was asked
    };

    void Step() override;
    void Watched(std::vector<Watch>* pa) override;

    void PrepareJob();  // on the worker
    void Connect();
    void OnConnected();
    void OnPlain();
    void Shake();
    void OnShaken(Tls::Channel::Step eStep);
    void OnIn();
    void ReadLine();
    bool OnFrame();
    bool OnAnswer(const Bytes& a);
    Verdict JudgeGame(const Game& t, std::string* psWhy) const;
    void OnNoted(bool bOk);
    bool OnPlay();
    void OnBundle();
    void OnArrived(uint32_t nNumber, SaveState eState);
    void LeaveForClient();
    bool OnCollectFrame();
    void OnWeighed(const Collected& t);
    void OnDecided(const Collected& t, Choice eChoice);
    void Collects(Collected t);
    void CollectsUnconfirmed(Collected t);
    void StepAlive();
    void StepPipe();
    void ReadClient();
    void SendMessages();
    void OnChecked(const std::vector<Outgoing>& a, size_t nGood);

    void Refused(Verdict eVerdict, const std::string& sWhy = "");
    void Failed(const std::string& sWhy);  // a join or a fetch, before it has a result
    void Lost();
    void Over(std::optional<Event> eEvent);  // the game is over for this player
    bool IsFull() const { return m_tClient.Waiting() >= kMostQueued || m_nArriving >= kMostArriving; }  // then the host waits
    void EndClient();
    void Close();
    void Gone();  // the connection is over
    void Finish();
    void StepLeaving();
    SaveState StateOfAsk(int nAsk);
    void SayAway();
    void Trouble(SaveState eState);
    void Tell(Event eEvent, const std::string& sWho = "");

    // The loop's, under the lock.
    Wish m_tWish;
    At m_eAt = At::Prepares;
    std::unique_ptr<Line> m_pLine;
    Socket m_tConnecting;
    Interface m_tInterface;
    Time m_tEnd{}, m_tNextAlive{}, m_tTheirs{};
    bool m_bBusy = false, m_bReadable = false, m_bWantWrite = false, m_bCanWrite = false, m_bSaid = false, m_bTriedTwice = false;
    uint32_t m_nTheirs = 0;
    bool m_bTheirs = false, m_bWeak = false;
    Pieces m_tPieces;
    uint32_t m_nComing = 0;
    std::shared_ptr<const Bytes> m_pZero;  // packed
    Wire::Hello m_tHello;
    std::optional<Secret> m_tEntry;
    Game m_tGame;

    bool m_bAnswered = false;
    Verdict m_eVerdict = Verdict::Failed;
    std::string m_sWhy;
    bool m_bIn = false, m_bLeft = false, m_bWorldOver = false, m_bOver = false, m_bAllDone = false;
    std::deque<std::pair<Event, std::string>> m_aEvents;

    // the 1.14d client
    Socket m_tClientsEnd;
    Pipe m_tClient;
    bool m_bClientReadable = false;
    std::unique_ptr<ClientStream> m_pFromClient;
    std::unique_ptr<ServerStream> m_pFromServer;
    std::vector<Outgoing> m_aOutgoing;
    size_t m_nOutgoing = 0;  // bytes
    bool m_bChecking = false;

    // saves
    SaveInfo m_tSave;
    Loss m_tLoss;
    Time m_tWritten{}, m_tLeaveEnd{};
    std::vector<Ask> m_aAsks;
    int m_nAsks = 0, m_nTroubles = 0;
    static constexpr int kMostArriving = 4;
    int m_nArriving = 0;     // saves the disk hasn't got yet
    uint32_t m_nNewest = 0;  // the last bundle that has come
    bool m_bNewestFailed = false;  // the host sends it once more
    bool m_bPlayed = false;        // maybe: from Ready on, unless the host gives up before the server has said anything
    bool m_bAnyEngine = false;
    bool m_bNoted = false;         // the worker's
    Time m_tAwayEnd{};
    bool m_bHostAway = false, m_bEverybody = false;
    bool m_bAway = false;  // this phone's app

    // Collect
    bool m_bCollected = false;
    Collected m_tCollected;
    Secret m_tCollect;
    uint32_t m_nWritten = 0;
    Print m_tCharacterNow{}, m_tStashNow{};
    uint64_t m_nHostingNow = 0;
    uint32_t m_nGiven = 0;

    // for the report
    Time m_tJoined{}, m_tPlayedTo{};
    int m_nDelay = 0, m_nWorst = 0, m_nSaved = 0, m_nFailed = 0, m_nLost = 0;

    GuestSaves m_tSaves;
    Crew m_tShaker{1};
    Crew m_tWorker{1};
};

}  // namespace Win32Posix::Wifi::Half

#endif
