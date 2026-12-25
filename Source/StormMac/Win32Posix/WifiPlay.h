// Wi-Fi play, for the screens, the game and Android. Any thread may call anything here and nothing waits; the exceptions are marked.
#pragma once

#if D2_WIFI_PLAY

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace Win32Posix::Wifi {

using Print = std::array<uint8_t, 32>;  // SHA-256

// Never logged.
struct Secret {
    std::array<uint8_t, 16> aId{};
    std::array<uint8_t, 32> aKey{};
};

enum class Verdict {
    Welcome, WrongPin, WaitAMinute, EightDigits, TooManyPins, HostSaidNo, Full, Closed, HostAway,
    OldGuest, OldHost, OtherGame, OtherData, Hardcore, NotHardcore, NeedsExpansion, NeedsClassic, OldSave,
    NameTaken, BadSave, BadStash, StashUnreadable, CollectFirst, CantCollect, HostIsFull, NoSpaceHere,
    Silent, NoWifi, Removed, NotLocal, Failed
};

enum class Entry { Pin, Again, HostAsks };  // Collect is a step of its own

struct Game {
    uint64_t nSession = 0;
    uint32_t nAddress = 0;  // as a number, the first part of the address in the highest byte
    uint16_t nPort = 0;
    std::string sHost, sGame, sPatchSha, sAppVersion;
    uint32_t nProtocol = 0, nRules = 0;
    Print tData{};
    uint8_t nDifficulty = 0, nPlayers = 0, nMaxPlayers = 0;
    uint8_t nPinDigits = 0;  // 0, 4, 8
    bool bExpansion = false, bHardcore = false;
};

enum class Role { None, Host, Guest };

Role Now();                         // any thread: is this a game of ours, and which side
void Prepare();                     // tables, data checksum, crypto; from the first tap on Multiplayer
bool IsReady(std::string* psWhy);   // false with an empty *psWhy: still at it; with a text: failed
bool Ours(Game* ptGame);             // what this phone plays: sGame, sPatchSha, sAppVersion, nProtocol, nRules, tData; false until IsReady
int TakeClientSocket();             // the 1.14d client's end, host's own client and guest alike; -1: none
void ClientFault(const char* szRule);  // the client met something impossible: the connection ends, not the app
void NoteNetwork();                 // from Android: the network changed
void NoteEndGame();                 // from Android: End game in the notification
void NoteStep(uint32_t nMicros);    // server thread, each step, for the report

const char* LicenceCredit();        // one line, for the licence page
const char* LicenceText();          // the whole licence of Mbed TLS, lines ending in \n

// ---- saves ----

enum class StashKind : uint8_t { None, Whole, Same };

struct Bundle {
    uint64_t nHosting = 0;
    uint32_t nSeat = 0, nNumber = 0, nFrame = 0;
    std::vector<uint8_t> aCharacter;  // <= D2_SAVE_FILE_MAX
    StashKind eStash = StashKind::None;
    std::vector<uint8_t> aStash;
    Print tStash{}, tBaseCharacter{}, tBaseStash{}, tAll{};
};

// From the server thread; the gate makes the Bundle.
struct Taken {
    enum Stash { None, Whole, Unchanged };
    int nSeat = 0;
    std::vector<uint8_t> aCharacter;
    Stash eStash = None;
    std::vector<uint8_t> aStash;  // may still lack its checksum (StashFile::Seal)
    bool bTooLarge = false;  // no character: it did not fit; the others are saved, and this player is told
};

enum class SaveState { None, Building, OnHost, Sent, Written, HostIsFull, NoSpace, WriteFailed, TooLarge, Refused, KeptForLater };

struct SaveInfo {
    SaveState eState = SaveState::None;  // of nNumber
    uint32_t nNumber = 0;
    uint32_t nOnDisk = 0;   // the last one on the host's disk
    uint32_t nWritten = 0;  // the last one its owner confirmed
    int nSecondsAgo = 0;    // since that
};

struct NoteInfo {
    uint64_t nId = 0;
    std::string sHost, sCharacter;
    bool bStash = false;  // a Whole one may be waiting
    bool bRemind = false;
};

// For the warning in single player and before joining. The first call has them read on another thread; NotYet: ask again.
// Then from memory; never waits. Unreadable: what could be read is in the list, but a newer save may lie on another phone.
enum class NotesState { NotYet, Read, Unreadable };
NotesState Notes(const std::string& sPatchSha, std::vector<NoteInfo>* paNotes);
void DontRemind(uint64_t nNote);

// ---- host ----

enum class Event { Asks, Joined, Left, HostAway, HostBack, Weak, Lost, Ended, Removed, Save, PinIsLonger, PinsUsedUp, HostIsFull, CantLoad, LeftApp, BadSave };  // BadSave: the host sent one that is not right

struct Seat {
    enum State { Free, You, Asks, Joining, Playing, Weak, Away, Leaving };  // Away: their app is; Leaving: out of the game, the last save isn't there yet
    int nSeat = 0;
    State eState = Free;
    std::string sName;
    uint8_t nClass = 0, nLevel = 0;
    int nSecondsLeft = 0;  // of an ask
    uint32_t nAsk = 0;     // its number, for Admit
    SaveInfo tSave;
};

struct Shown {
    std::string sPin, sAddress;
    uint16_t nPort = 0;
    bool bClosed = false;
    bool bFull = false;         // eight players; a full disk is Event::HostIsFull
    bool bAddressOnly = false;  // the search can't find this game: its port was taken
    int nAwayLeft = 0;
};

struct Arrival {
    int nSocket = -1;  // -1: none waiting
    int nSeat = 0;
    Bundle tBundle;  // checked
};

enum class World { Runs, Stop, End };

class Host {
public:
    Host();
    ~Host();
    Host(const Host&) = delete;
    Host& operator=(const Host&) = delete;

    void Open(const Game& tGame, bool bPin, const std::string& sCharacter, bool bStash);
    bool Opened(Verdict* peVerdict, std::string* psWhy);  // false: no answer yet; true: Welcome, or why not
    Shown Show();
    std::vector<Seat> Seats();
    bool Next(Event* peEvent, int* pnSeat);  // false: nothing new
    void Admit(int nSeat, bool bYes, uint32_t nAsk = 0);  // nAsk: nothing happens if the seat has another ask by now; 0: whichever
    void NewPin();
    void Remove(int nSeat);
    void SetClosed(bool bClosed);
    void Pause();   // leaving the app
    void Resume();  // and coming back
    int AskSave();  // the ask's number; 0: no game to save
    SaveState WaitSave(int nAsk, int nMs);  // waits; never on the server thread
    void Close(Event eWhy);
    bool IsClosing(int* pnSaved, int* pnAll);
    void DontWait();

    // Only the server thread.
    Arrival TakeArrival();  // the host's own client comes first, seat 0
    bool SaveWanted();      // once a frame: time, a join, an ask, a new try
    uint32_t Commit(std::vector<Taken> aEverybody);  // one frame, all or none; its number, 0: not taken
    bool IsFull();  // nothing can be saved, so no trade; often the host's disk
    World Wanted();
    void HasStopped();  // after Stop and End
    void CantLoad(int nSeat);  // why this player is going to be removed: the game can't take the character
    void Fault(int nSeat, const char* szRule);  // this player is removed

private:
    struct Impl;
    std::unique_ptr<Impl> m_p;
};

// ---- guest ----

struct Collected {
    enum What { Nothing, Delivered, AskStash, AskCharacter, NotNow, Dropped, Unknown, OtherVersion, Failed };
    What eWhat = Failed;
    NoteInfo tNote;
    bool bStash = false, bMayDrop = false;
    bool bDied = false;  // here or in that game: the character is settled, and a question is about the shared stash alone
    std::string sWhy;  // with Delivered or Dropped: the host hasn't confirmed it, a still newer save may wait there, the note stays
};

enum class Choice { Take, NotNow, Drop };

// How the shared stash came back: more than half of its items, of its stacks, or of what is on them is gone. Words: WifiStash.h.
struct Loss {
    enum What { Nothing, Items, OnStacks, Stacks };
    What eWhat = Nothing;
    size_t nBefore = 0, nNow = 0;
};

class Guest {
public:
    Guest();
    ~Guest();
    Guest(const Guest&) = delete;
    Guest& operator=(const Guest&) = delete;

    void Collect(const Game& tGame, uint64_t nNote);
    bool CollectResult(Collected* ptCollected);  // false: no answer yet
    void Choose(Choice eChoice);                 // then CollectResult again
    void Join(const Game& tGame, Entry eEntry, const std::string& sPin, const std::string& sCharacter, bool bStash);
    bool Result(Verdict* peVerdict, std::string* psWhy);  // false: no answer yet; true: Welcome, or why not
    // To leave with everything saved: the client's 0x69, AskSave, WaitSave, Leave. What the client has sent before an ask goes to the host
    // before it, so an ask after 0x69 means the last save of all. WaitSave and LastSave answer until the next Join or Collect, after Leave too.
    int AskSave();  // the ask's number; 0: no game to save
    SaveState WaitSave(int nAsk, int nMs);  // waits; never on the server thread
    void Leave();
    void Pause();  // the app goes to the background: the others hear it
    void Resume();
    SaveInfo LastSave();
    Loss LastLoss();  // the stash written last, by a game or by Collect, against the one that went out; answers as long as LastSave
    bool Joined(Game* ptGame);  // the game this phone is in; false: in none
    int HostAwayLeft();
    bool EverybodySaved();  // while the host is away: every phone has written the last save
    bool Next(Event* peEvent, std::string* psWho);  // false: nothing new

private:
    struct Impl;
    std::unique_ptr<Impl> m_p;
};

class Finder {
public:
    enum State { Looking, NoWifi, Off };

    Finder();
    ~Finder();
    Finder(const Finder&) = delete;
    Finder& operator=(const Finder&) = delete;

    State Start();
    State Current();  // cheap enough for every frame
    void Stop();
    void Pause();   // the app is in the background: nothing is sent and no lock held. Any thread, never waits; so does Resume
    void Resume();  // looks again at once. Neither does anything to a stopped one
    std::vector<Game> List();
    void Ask(const std::string& sAddress);
    bool Asked(Verdict* peVerdict, Game* ptGame);  // false: no answer yet; Welcome with the game (on the port typed), Silent after 5 s, NotLocal, NoWifi

private:
    struct Impl;
    std::unique_ptr<Impl> m_p;
};

// One each, for the whole process.
Host& TheHost();
Guest& TheGuest();
Finder& TheFinder();

// For Copy report; no names, addresses, PIN or Wi-Fi name.
struct Facts {
    bool bHost = false, bByAddress = false, bHotspot = false;
    std::string sAppVersion, sPatchSha;     // this phone's; sPatchSha tells the game from a mod
    std::vector<std::string> aAppVersions;  // the other phones', one each
    int nPlayers = 0, nMinutes = 0, nDelayMs = 0, nWorstMs = 0, nSaved = 0, nFailed = 0;
    int nLost = 0, nCameBack = 0, nNotBack = 0;  // lost connections, and how they ended
    uint32_t nLongestStep = 0;  // microseconds
};
Facts Report();  // from memory, no file

}  // namespace Win32Posix::Wifi

#endif
