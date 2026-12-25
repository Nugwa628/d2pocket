// Stand-ins for the Wi-Fi parts, to see every screen without a network, a second phone or a save (cmake -DD2_WIFI_STAND_IN=ON).
// In place of WifiGate.cpp, WifiFind.cpp and WifiSaves.cpp; never in a normal build or an APK.
//
// D2_WIFI_SCRIPT names a file; without it nothing is found and nothing answers. One line is one step:
//   [<ms>|+<ms>] <verb> [word...] [name=value...]     "..." around a value with spaces; '#' starts a comment
// <ms> counts from the first call of any function here, which is the title menu's Notes(), just before the first message
// pump that D2_POSIX_SCRIPT counts from. Without a time: at once. The file is read again while the game runs, whole lines
// only, so lines can be appended; +<ms> counts from when the line is read. A line that makes no sense ends the program.
//
// What the screens did goes to stderr, a line each, beginning "standin: ". A PIN is never printed.
//
// Before a game
//   own [game="Diablo II"] [sha=<text>] [app=<text>] [protocol=1] [rules=1] [data=<n>]   this phone, in Ours() and Report().
//        Before that: sha=own app=0.4.0 data=1. Ours() says false until IsReady says yes
//   ready [after=<ms>] [why=<text>]    from Prepare() on: IsReady says yes after this time, or fails with the text. after=never
//   notes [after=<ms>] [unreadable]    Notes() says NotYet for this long after its first call (after=never), then Read, or Unreadable
//   note <id> host=Maira character=Bram [stash] [remind] | note <id> gone
//   undelivered character=Bram owner=Maira [days=3] | undelivered none
//   finder Looking|NoWifi|Off          what the search says once started. Before that: Looking
//   game <id> [host=Maira] [game="Diablo II"] [sha=<text>] [app=0.4.0] [address=192.0.2.24] [port=41140] [difficulty=0..2]
//        [players=1] [most=8] [pin=0|4|8] [classic|expansion] [hardcore|softcore] [protocol=1] [rules=1] [data=<n>]
//        [session=<n>]: the id otherwise. Two games may have the same one
//        What is left out is as own's when the line is read
//        A second line for the same id changes only what it names. game <id> gone
//   games <n>                          n games at once, ids 101 and up, hosts with names of 15 letters
//   asked <Verdict> [game=<id>] [after=<ms>]        the answers to Ask, one after the other; the last one stays
//   opened <Verdict> [why=<text>] [after=<ms>]      the same for Host::Open
//   collect <What> [host=] [character=] [stash] [maydrop] [died] [why=] [after=]        for Collect
//   choose <What> [the same]           for Choose; without a line: Take Delivered, NotNow NotNow, Drop Dropped
//   join <Verdict> [why=] [after=]     for Join. Without a line for one of these four: no answer ever comes
//   pin <digits>                       Join with Entry::Pin and another PIN gets WrongPin, before any join line is used up
//
// In a game (a Host or Guest that got Welcome is in it by itself; "role" is for a game begun as single player)
//   role None|Host|Guest [game=<id>]
//   shown [pin=4072] [address=192.0.2.24] [port=41140] [closed=0|1] [full=0|1] [addressonly=0|1] [away=<seconds>]
//   seat <n> [state=Free|You|Asks|Joining|Playing|Weak|Away] [name=] [class=0..6] [level=] [left=<seconds>]
//        [save=<SaveState>] [number=] [ondisk=] [written=] [ago=<seconds>]
//   save [state=None|Building|OnHost|Sent|Written|HostIsFull|NoSpace|WriteFailed|TooLarge|Refused|KeptForLater]
//        [number=] [ondisk=] [written=] [ago=<seconds>]        Guest::LastSave
//   loss Nothing|Items|OnStacks|Stacks [before=] [now=]        Guest::LastLoss
//   event <Event> [seat=<n>] [who=Bram]        goes to Host::Next and Guest::Next, whichever is asked
//   hostaway <seconds> [everybody=0|1]         Guest::HostAwayLeft and EverybodySaved
//   closing <saved> <all> | closing none       Host::IsClosing
//   waitsave <SaveState> [after=<ms>]          AskSave gives a number, and WaitSave says this then, or Building if asked for less
//   world Runs|Stop|End                        Host::Wanted
//   savewanted                                 Host::SaveWanted says yes once
//   facts [host] [byaddress] [hotspot] [players=] [minutes=] [delay=] [worst=] [saved=] [failed=] [lost=] [back=] [notback=]
//         [step=] [other=<app version>]
// Seconds count down by themselves (away, left, hostaway) or up (ago).
// By itself a call changes only this: Admit makes the seat Playing or Free, Remove makes it Free, SetClosed sets closed,
// NewPin counts the PIN up, Pause and Resume set the world to Stop and Runs, Close to End, Leave and Close end the role.
// TakeClientSocket and TakeArrival give nothing: no game is played over this. Commit counts the frames.
#if !D2_WIFI_PLAY
#error "the stand-ins need Wi-Fi play (D2_MBEDTLS_DIR)"
#endif

#include <algorithm>
#include <chrono>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <deque>
#include <map>
#include <mutex>
#include <thread>
#include <utility>

#include <unistd.h>

#include "Source/StormMac/Win32Posix/WifiLimits.h"
#include "Source/StormMac/Win32Posix/WifiSaves.h"

namespace Win32Posix::Wifi {

namespace {

constexpr int64_t kNever = INT64_MAX / 4;
constexpr int64_t kRereadMs = 50;

int64_t NowMs() {
    return std::chrono::duration_cast<milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

[[gnu::format(printf, 1, 2)]] void Say(const char* szFormat, ...) {
    char szLine[512];
    va_list args;
    va_start(args, szFormat);
    vsnprintf(szLine, sizeof szLine, szFormat, args);
    va_end(args);
    fprintf(stderr, "standin: %s\n", szLine);
}

template <typename T>
struct Name {
    const char* szName;
    T eValue;
};

#define N(e) {#e, Verdict::e}
constexpr Name<Verdict> kVerdicts[] = {N(Welcome), N(WrongPin), N(WaitAMinute), N(EightDigits), N(TooManyPins), N(HostSaidNo), N(Full),
    N(Closed), N(HostAway), N(OldGuest), N(OldHost), N(OtherGame), N(OtherData), N(Hardcore), N(NotHardcore), N(NeedsExpansion),
    N(NeedsClassic), N(OldSave), N(NameTaken), N(BadSave), N(BadStash), N(StashUnreadable), N(CollectFirst), N(CantCollect), N(HostIsFull),
    N(NoSpaceHere), N(Silent), N(NoWifi), N(Removed), N(NotLocal), N(Failed)};
#undef N
#define N(e) {#e, Event::e}
constexpr Name<Event> kEvents[] = {N(Asks), N(Joined), N(Left), N(HostAway), N(HostBack), N(Weak), N(Lost), N(Ended), N(Removed), N(Save),
    N(PinIsLonger), N(PinsUsedUp), N(HostIsFull), N(CantLoad), N(LeftApp), N(BadSave)};
#undef N
#define N(e) {#e, SaveState::e}
constexpr Name<SaveState> kSaveStates[] = {N(None), N(Building), N(OnHost), N(Sent), N(Written), N(HostIsFull), N(NoSpace), N(WriteFailed),
    N(TooLarge), N(Refused), N(KeptForLater)};
#undef N
#define N(e) {#e, Loss::e}
constexpr Name<Loss::What> kLosses[] = {N(Nothing), N(Items), N(OnStacks), N(Stacks)};
#undef N
#define N(e) {#e, Seat::e}
constexpr Name<Seat::State> kSeatStates[] = {N(Free), N(You), N(Asks), N(Joining), N(Playing), N(Weak), N(Away), N(Leaving)};
#undef N
#define N(e) {#e, Collected::e}
constexpr Name<Collected::What> kWhats[] = {N(Nothing), N(Delivered), N(AskStash), N(AskCharacter), N(NotNow), N(Dropped), N(Unknown),
    N(OtherVersion), N(Failed)};
#undef N
constexpr Name<Finder::State> kFinders[] = {{"Looking", Finder::Looking}, {"NoWifi", Finder::NoWifi}, {"Off", Finder::Off}};
constexpr Name<Role> kRoles[] = {{"None", Role::None}, {"Host", Role::Host}, {"Guest", Role::Guest}};
constexpr Name<World> kWorlds[] = {{"Runs", World::Runs}, {"Stop", World::Stop}, {"End", World::End}};

template <typename T, size_t kCount>
const char* NameOf(const Name<T> (&aNames)[kCount], T eValue) {
    for (const auto& tName : aNames) {
        if (tName.eValue == eValue) {
            return tName.szName;
        }
    }
    return "?";
}

struct Line {
    std::string sText, sVerb;
    std::deque<std::string> asWords;
    std::map<std::string, std::string> tValues;

    [[noreturn]] void Bad(const char* szWhy) const {
        Say("bad line \"%s\": %s", sText.c_str(), szWhy);
        exit(3);
    }
    std::string Word() {
        if (asWords.empty()) {
            Bad("a word is missing");
        }
        std::string sWord = asWords.front();
        asWords.pop_front();
        return sWord;
    }
    bool Flag(const char* szName) {
        for (auto it = asWords.begin(); it != asWords.end(); ++it) {
            if (*it == szName) {
                asWords.erase(it);
                return true;
            }
        }
        return false;
    }
    bool Take(const char* szName, std::string* psValue) {
        const auto it = tValues.find(szName);
        if (it == tValues.end()) {
            return false;
        }
        *psValue = it->second;
        tValues.erase(it);
        return true;
    }
    int64_t ToNumber(const std::string& sText) const {
        char* pEnd = nullptr;
        const long long nValue = strtoll(sText.c_str(), &pEnd, 10);
        if (sText.empty() || *pEnd) {
            Bad("not a number");
        }
        return nValue;
    }
    template <typename T>
    void Number(const char* szName, T* pnValue) {
        std::string sValue;
        if (Take(szName, &sValue)) {
            *pnValue = (T)ToNumber(sValue);
        }
    }
    int64_t Ms(const char* szName) {
        std::string sValue;
        return !Take(szName, &sValue) ? 0 : sValue == "never" ? kNever : ToNumber(sValue);
    }
    template <typename T, size_t kCount>
    T Named(const Name<T> (&aNames)[kCount], const std::string& sName) const {
        for (const auto& tName : aNames) {
            if (sName == tName.szName) {
                return tName.eValue;
            }
        }
        Bad("no such name");
    }
};

template <typename T>
struct Answer {
    T tWhat{};
    std::string sWhy;
    int64_t nAfterMs = 0;
};

// The answers a script gives to one kind of question, in turn, and the question that waits.
template <typename T>
struct Answers {
    std::deque<Answer<T>> aNext;
    Answer<T> tNow;
    bool bAsked = false, bAnswer = false;
    int64_t nAtMs = 0;

    void Ask() {
        bAsked = true;
        bAnswer = !aNext.empty();
        if (bAnswer) {
            Give(aNext.front());
            if (aNext.size() > 1) {
                aNext.pop_front();
            }
        }
    }
    void Give(const Answer<T>& tAnswer) {
        tNow = tAnswer;
        bAsked = bAnswer = true;
        nAtMs = NowMs() + tAnswer.nAfterMs;
    }
    bool IsHere() const { return bAsked && bAnswer && NowMs() >= nAtMs; }
};

struct SeatHere {
    Seat tSeat;
    int64_t nLeftUntilMs = 0, nSavedAtMs = 0;
};

struct Event1 {
    Event eEvent;
    int nSeat;
    std::string sWho;
};

Game FirstOwn() {
    Game tOwn;
    tOwn.sGame = "Diablo II";
    tOwn.sPatchSha = "own";
    tOwn.sAppVersion = "0.4.0";
    tOwn.nProtocol = kProtocol;
    tOwn.nRules = kRules;
    tOwn.tData[0] = 1;
    return tOwn;
}

struct State {
    std::mutex tLock;
    bool bStarted = false;
    int64_t nStartMs = 0, nReadMs = 0;
    std::string sPath;
    long nRead = 0;
    std::multimap<int64_t, Line> tSteps;

    Game tOwn = FirstOwn();
    int64_t nReadyAfterMs = 0, nPreparedMs = -1, nNotesAfterMs = 0, nNotesAskedMs = -1;
    bool bNotesUnreadable = false;
    std::string sNotReady;
    std::map<uint64_t, NoteInfo> tNotes;
    std::vector<Undelivered> aUndelivered;
    Finder::State eFinder = Finder::Looking;
    bool bLooking = false;
    std::map<uint64_t, Game> tGames;
    Answers<std::pair<Verdict, uint64_t>> tAsked;
    Answers<Verdict> tOpened, tJoin;
    Answers<Collected> tCollect, tChoose;
    std::string sPin;

    Role eRole = Role::None;
    Game tOpening, tJoining, tJoined;
    Shown tShown;
    int64_t nAwayUntilMs = 0, nHostAwayUntilMs = 0, nSavedAtMs = 0;
    bool bEverybody = false, bClosing = false, bSaveWanted = false;
    int nClosingSaved = 0, nClosingAll = 0, nAsks = 0;
    uint32_t nFrames = 0, nSeatAsks = 0;
    std::map<int, SeatHere> tSeats;
    SaveInfo tSave;
    Loss tLoss;
    std::deque<Event1> aEvents;
    Answer<SaveState> tWaitSave{SaveState::Written, "", 0};
    World eWorld = World::Runs;
    Facts tFacts;
};

State& TheState() {
    static State s_tState;
    return s_tState;
}

int SecondsLeft(int64_t nUntilMs) {
    const int64_t nLeft = nUntilMs - NowMs();
    return nLeft > 0 ? (int)((nLeft + 999) / 1000) : 0;
}

Line ParseLine(const std::string& sText) {
    Line tLine;
    tLine.sText = sText;
    std::string sToken;
    size_t nEquals = std::string::npos;
    bool bAny = false, bQuoted = false;
    const auto End = [&] {
        if (!bAny) {
            return;
        }
        if (nEquals != std::string::npos) {
            tLine.tValues[sToken.substr(0, nEquals)] = sToken.substr(nEquals);
        } else if (tLine.sVerb.empty()) {
            tLine.sVerb = sToken;
        } else {
            tLine.asWords.push_back(sToken);
        }
        sToken.clear();
        nEquals = std::string::npos;
        bAny = false;
    };
    for (const char c : sText) {
        if (c == '"') {
            bQuoted = !bQuoted;
            bAny = true;
        } else if (!bQuoted && (c == ' ' || c == '\t' || c == '\r')) {
            End();
        } else if (!bQuoted && c == '#') {
            break;
        } else if (!bQuoted && c == '=' && nEquals == std::string::npos) {
            nEquals = sToken.size();
        } else {
            sToken += c;
            bAny = true;
        }
    }
    if (bQuoted) {
        tLine.Bad("a \" is missing");
    }
    End();
    return tLine;
}

void ReadScript(State& s, int64_t nNow) {
    FILE* pFile = fopen(s.sPath.c_str(), "rb");
    if (!pFile) {
        Say("cannot open %s", s.sPath.c_str());
        exit(3);
    }
    fseek(pFile, s.nRead, SEEK_SET);
    std::string sNew;
    char aBytes[4096];
    for (size_t n; (n = fread(aBytes, 1, sizeof aBytes, pFile)) > 0;) {
        sNew.append(aBytes, n);
    }
    fclose(pFile);
    for (size_t nEnd; (nEnd = sNew.find('\n')) != std::string::npos; sNew.erase(0, nEnd + 1)) {
        s.nRead += (long)nEnd + 1;
        Line tLine = ParseLine(sNew.substr(0, nEnd));
        if (tLine.sVerb.empty()) {
            continue;
        }
        int64_t nAt = s.nStartMs;
        const bool bRelative = tLine.sVerb[0] == '+';
        if (bRelative || (tLine.sVerb[0] >= '0' && tLine.sVerb[0] <= '9')) {
            nAt = (bRelative ? nNow : s.nStartMs) + tLine.ToNumber(tLine.sVerb.substr(bRelative));
            tLine.sVerb = tLine.Word();
        }
        s.tSteps.emplace(nAt, tLine);
    }
}

uint32_t ToAddress(const Line& tLine, const std::string& sText) {
    unsigned a, b, c, d;
    char cMore;
    if (sscanf(sText.c_str(), "%u.%u.%u.%u%c", &a, &b, &c, &d, &cMore) != 4 || (a | b | c | d) > 255) {
        tLine.Bad("not an address");
    }
    return a << 24 | b << 16 | c << 8 | d;
}

Game NewGame(const State& s, uint64_t nId) {
    Game tGame = s.tOwn;
    tGame.nSession = nId;
    tGame.nAddress = 0xC0000218;
    tGame.nPort = kPort;
    tGame.sHost = "Maira";
    tGame.nPlayers = 1;
    tGame.nMaxPlayers = kMostPlayers;
    tGame.nPinDigits = kPinDigits;
    tGame.bExpansion = true;
    return tGame;
}

// What tells whether two phones play the same.
void SetWhatIsPlayed(Line& t, Game* ptGame) {
    t.Take("game", &ptGame->sGame);
    t.Take("sha", &ptGame->sPatchSha);
    t.Take("app", &ptGame->sAppVersion);
    t.Number("protocol", &ptGame->nProtocol);
    t.Number("rules", &ptGame->nRules);
    t.Number("data", &ptGame->tData[0]);
}

void SetGame(State& s, Line& t) {
    const uint64_t nId = (uint64_t)t.ToNumber(t.Word());
    if (t.Flag("gone")) {
        s.tGames.erase(nId);
        return;
    }
    Game& tGame = s.tGames.try_emplace(nId, NewGame(s, nId)).first->second;
    std::string sAddress;
    t.Take("host", &tGame.sHost);
    SetWhatIsPlayed(t, &tGame);
    if (t.Take("address", &sAddress)) {
        tGame.nAddress = ToAddress(t, sAddress);
    }
    t.Number("session", &tGame.nSession);
    t.Number("port", &tGame.nPort);
    t.Number("difficulty", &tGame.nDifficulty);
    t.Number("players", &tGame.nPlayers);
    t.Number("most", &tGame.nMaxPlayers);
    t.Number("pin", &tGame.nPinDigits);
    tGame.bExpansion = t.Flag("expansion") || (!t.Flag("classic") && tGame.bExpansion);
    tGame.bHardcore = t.Flag("hardcore") || (!t.Flag("softcore") && tGame.bHardcore);
}

void SetManyGames(State& s, int nCount) {
    for (int i = 0; i < nCount; i++) {
        Game tGame = NewGame(s, 101 + i);
        char szHost[16];
        snprintf(szHost, sizeof szHost, "Wmmmmmmmmmmmm%02d", (i + 1) % 100);
        tGame.sHost = szHost;
        tGame.nAddress += i;
        tGame.nDifficulty = i % 3;
        tGame.nPlayers = 1 + i % kMostPlayers;
        tGame.nPinDigits = i % 4 ? kPinDigits : 0;
        s.tGames[101 + i] = tGame;
    }
}

void SetSave(Line& t, SaveInfo* ptSave, int64_t* pnSavedAtMs, const char* szState) {
    std::string sState;
    if (t.Take(szState, &sState)) {
        ptSave->eState = t.Named(kSaveStates, sState);
    }
    t.Number("number", &ptSave->nNumber);
    t.Number("ondisk", &ptSave->nOnDisk);
    t.Number("written", &ptSave->nWritten);
    int64_t nAgo = -1;
    t.Number("ago", &nAgo);
    if (nAgo >= 0) {
        *pnSavedAtMs = NowMs() - nAgo * 1000;
    }
}

Answer<Collected> ToCollected(Line& t) {
    Answer<Collected> tAnswer;
    tAnswer.tWhat.eWhat = t.Named(kWhats, t.Word());
    t.Take("host", &tAnswer.tWhat.tNote.sHost);
    t.Take("character", &tAnswer.tWhat.tNote.sCharacter);
    t.Take("why", &tAnswer.tWhat.sWhy);
    tAnswer.tWhat.bStash = tAnswer.tWhat.tNote.bStash = t.Flag("stash");
    tAnswer.tWhat.bMayDrop = t.Flag("maydrop");
    tAnswer.tWhat.bDied = t.Flag("died");
    tAnswer.nAfterMs = t.Ms("after");
    return tAnswer;
}

Answer<Verdict> ToVerdict(Line& t) {
    Answer<Verdict> tAnswer;
    tAnswer.tWhat = t.Named(kVerdicts, t.Word());
    t.Take("why", &tAnswer.sWhy);
    tAnswer.nAfterMs = t.Ms("after");
    return tAnswer;
}

const Game& GameById(const State& s, const Line& t, uint64_t nId) {
    const auto it = s.tGames.find(nId);
    if (it == s.tGames.end()) {
        t.Bad("no such game");
    }
    return it->second;
}

void DoStep(State& s, Line& t) {
    const int64_t nNow = NowMs();
    if (t.sVerb == "own") {
        SetWhatIsPlayed(t, &s.tOwn);
    } else if (t.sVerb == "ready") {
        s.nReadyAfterMs = t.Ms("after");
        s.sNotReady.clear();
        t.Take("why", &s.sNotReady);
    } else if (t.sVerb == "notes") {
        s.nNotesAfterMs = t.Ms("after");
        s.bNotesUnreadable = t.Flag("unreadable");
    } else if (t.sVerb == "note") {
        const uint64_t nId = (uint64_t)t.ToNumber(t.Word());
        if (t.Flag("gone")) {
            s.tNotes.erase(nId);
        } else {
            NoteInfo& tNote = s.tNotes[nId];
            tNote.nId = nId;
            t.Take("host", &tNote.sHost);
            t.Take("character", &tNote.sCharacter);
            tNote.bStash = t.Flag("stash");
            tNote.bRemind = t.Flag("remind");
        }
    } else if (t.sVerb == "undelivered") {
        if (t.Flag("none")) {
            s.aUndelivered.clear();
        } else {
            Undelivered tOne;
            int64_t nDays = 0;
            tOne.aId[0] = (uint8_t)(s.aUndelivered.size() + 1);
            t.Take("character", &tOne.sCharacter);
            t.Take("owner", &tOne.sOwner);
            t.Number("days", &nDays);
            tOne.nSince = std::chrono::duration_cast<seconds>(std::chrono::system_clock::now().time_since_epoch()).count() - nDays * 86400;
            s.aUndelivered.push_back(tOne);
        }
    } else if (t.sVerb == "finder") {
        s.eFinder = t.Named(kFinders, t.Word());
    } else if (t.sVerb == "game") {
        SetGame(s, t);
    } else if (t.sVerb == "games") {
        SetManyGames(s, (int)t.ToNumber(t.Word()));
    } else if (t.sVerb == "asked") {
        const Answer<Verdict> tVerdict = ToVerdict(t);
        uint64_t nId = 0;
        t.Number("game", &nId);
        if (nId) {
            GameById(s, t, nId);
        }
        s.tAsked.aNext.push_back({{tVerdict.tWhat, nId}, "", tVerdict.nAfterMs});
    } else if (t.sVerb == "opened") {
        s.tOpened.aNext.push_back(ToVerdict(t));
    } else if (t.sVerb == "join") {
        s.tJoin.aNext.push_back(ToVerdict(t));
    } else if (t.sVerb == "collect") {
        s.tCollect.aNext.push_back(ToCollected(t));
    } else if (t.sVerb == "choose") {
        s.tChoose.aNext.push_back(ToCollected(t));
    } else if (t.sVerb == "pin") {
        s.sPin = t.Word();
    } else if (t.sVerb == "role") {
        s.eRole = t.Named(kRoles, t.Word());
        uint64_t nId = 0;
        t.Number("game", &nId);
        s.tJoined = nId ? GameById(s, t, nId) : NewGame(s, 1);
    } else if (t.sVerb == "shown") {
        int nAway = -1;
        t.Take("pin", &s.tShown.sPin);
        t.Take("address", &s.tShown.sAddress);
        t.Number("port", &s.tShown.nPort);
        t.Number("closed", &s.tShown.bClosed);
        t.Number("full", &s.tShown.bFull);
        t.Number("addressonly", &s.tShown.bAddressOnly);
        t.Number("away", &nAway);
        if (nAway >= 0) {
            s.nAwayUntilMs = nNow + nAway * 1000;
        }
    } else if (t.sVerb == "seat") {
        const int nSeat = (int)t.ToNumber(t.Word());
        SeatHere& tHere = s.tSeats[nSeat];
        tHere.tSeat.nSeat = nSeat;
        std::string sState;
        if (t.Take("state", &sState)) {
            tHere.tSeat.eState = t.Named(kSeatStates, sState);
            tHere.tSeat.nAsk = tHere.tSeat.eState == Seat::Asks ? ++s.nSeatAsks : 0;
        }
        t.Take("name", &tHere.tSeat.sName);
        t.Number("class", &tHere.tSeat.nClass);
        t.Number("level", &tHere.tSeat.nLevel);
        int64_t nLeft = -1;
        t.Number("left", &nLeft);
        if (nLeft >= 0) {
            tHere.nLeftUntilMs = nNow + nLeft * 1000;
        }
        SetSave(t, &tHere.tSeat.tSave, &tHere.nSavedAtMs, "save");
    } else if (t.sVerb == "save") {
        SetSave(t, &s.tSave, &s.nSavedAtMs, "state");
    } else if (t.sVerb == "loss") {
        s.tLoss = {t.Named(kLosses, t.Word()), 0, 0};
        t.Number("before", &s.tLoss.nBefore);
        t.Number("now", &s.tLoss.nNow);
    } else if (t.sVerb == "event") {
        Event1 tEvent{t.Named(kEvents, t.Word()), 0, ""};
        t.Number("seat", &tEvent.nSeat);
        t.Take("who", &tEvent.sWho);
        s.aEvents.push_back(tEvent);
    } else if (t.sVerb == "hostaway") {
        s.nHostAwayUntilMs = nNow + t.ToNumber(t.Word()) * 1000;
        t.Number("everybody", &s.bEverybody);
    } else if (t.sVerb == "closing") {
        s.bClosing = !t.Flag("none");
        if (s.bClosing) {
            s.nClosingSaved = (int)t.ToNumber(t.Word());
            s.nClosingAll = (int)t.ToNumber(t.Word());
        }
    } else if (t.sVerb == "waitsave") {
        s.tWaitSave.tWhat = t.Named(kSaveStates, t.Word());
        s.tWaitSave.nAfterMs = t.Ms("after");
    } else if (t.sVerb == "world") {
        s.eWorld = t.Named(kWorlds, t.Word());
    } else if (t.sVerb == "savewanted") {
        s.bSaveWanted = true;
    } else if (t.sVerb == "facts") {
        Facts& f = s.tFacts;
        f.bHost = t.Flag("host");
        f.bByAddress = t.Flag("byaddress");
        f.bHotspot = t.Flag("hotspot");
        t.Number("players", &f.nPlayers);
        t.Number("minutes", &f.nMinutes);
        t.Number("delay", &f.nDelayMs);
        t.Number("worst", &f.nWorstMs);
        t.Number("saved", &f.nSaved);
        t.Number("failed", &f.nFailed);
        t.Number("lost", &f.nLost);
        t.Number("back", &f.nCameBack);
        t.Number("notback", &f.nNotBack);
        t.Number("step", &f.nLongestStep);
        std::string sOther;
        if (t.Take("other", &sOther)) {
            f.aAppVersions.push_back(sOther);
        }
    } else {
        t.Bad("no such verb");
    }
    if (!t.asWords.empty() || !t.tValues.empty()) {
        t.Bad("a word or name too many");
    }
}

// Every call goes through here: the lock, and the steps whose time has come.
class Here {
public:
    Here() : m_tLock(TheState().tLock) {
        State& s = TheState();
        const int64_t nNow = NowMs();
        if (!s.bStarted) {
            s.bStarted = true;
            s.nStartMs = nNow;
            const char* szPath = getenv("D2_WIFI_SCRIPT");
            s.sPath = szPath ? szPath : "";
            Say("the Wi-Fi parts are stand-ins; %s", szPath ? szPath : "no D2_WIFI_SCRIPT, so nothing is found and nothing answers");
        }
        if (!s.sPath.empty() && (!s.nReadMs || nNow - s.nReadMs >= kRereadMs)) {
            s.nReadMs = nNow;
            ReadScript(s, nNow);
        }
        while (!s.tSteps.empty() && s.tSteps.begin()->first <= nNow) {
            Line tLine = s.tSteps.begin()->second;
            s.tSteps.erase(s.tSteps.begin());
            DoStep(s, tLine);
        }
    }
    State* operator->() const { return &TheState(); }

private:
    std::unique_lock<std::mutex> m_tLock;
};

int AskSaveHere() {
    Here s;
    return s->eRole == Role::None ? 0 : ++s->nAsks;
}

SaveState WaitSaveHere(int nMs) {
    Answer<SaveState> tAnswer;
    {
        Here s;
        tAnswer = s->tWaitSave;
    }
    const int64_t nWait = std::min<int64_t>(nMs, tAnswer.nAfterMs);
    std::this_thread::sleep_for(milliseconds(nWait));
    return tAnswer.nAfterMs <= nMs ? tAnswer.tWhat : SaveState::Building;
}

}  // namespace

Role Now() {
    Here s;
    return s->eRole;
}
void Prepare() {
    Here s;
    if (s->nPreparedMs < 0) {
        s->nPreparedMs = NowMs();
        Say("Prepare");
    }
}
bool Ours(Game* ptGame) {
    std::string sWhy;
    if (!IsReady(&sWhy)) {
        return false;
    }
    Here s;
    *ptGame = s->tOwn;
    return true;
}
bool IsReady(std::string* psWhy) {
    Here s;
    psWhy->clear();
    if (s->nPreparedMs < 0 || NowMs() - s->nPreparedMs < s->nReadyAfterMs) {
        return false;
    }
    *psWhy = s->sNotReady;
    return s->sNotReady.empty();
}
int TakeClientSocket() { return -1; }
void ClientFault(const char* szRule) { Say("ClientFault %s", szRule); }
void NoteNetwork() { Say("NoteNetwork"); }
void NoteEndGame() { Say("NoteEndGame"); }
void NoteStep(uint32_t) {}

NotesState Notes(const std::string&, std::vector<NoteInfo>* paNotes) {
    Here s;
    paNotes->clear();
    if (s->nNotesAskedMs < 0) {
        s->nNotesAskedMs = NowMs();
        Say("Notes");
    }
    if (NowMs() - s->nNotesAskedMs < s->nNotesAfterMs) {
        return NotesState::NotYet;
    }
    for (const auto& [nId, tNote] : s->tNotes) {
        paNotes->push_back(tNote);
    }
    return s->bNotesUnreadable ? NotesState::Unreadable : NotesState::Read;
}
void DontRemind(uint64_t nNote) {
    Here s;
    Say("DontRemind note %llu", (unsigned long long)nNote);
    const auto it = s->tNotes.find(nNote);
    if (it != s->tNotes.end()) {
        it->second.bRemind = false;
    }
}

// A script's "exit" comes in the middle of a game, whose server thread must not see the destructors.
static void ExitAtOnce() {
    static const int s_nFailed = on_exit([](int nStatus, void*) {
        fflush(nullptr);
        _exit(nStatus);
    }, nullptr);
    if (s_nFailed) {
        Say("no on_exit");
        abort();
    }
}

struct Host::Impl {};
Host::Host() = default;
Host::~Host() = default;

void Host::Open(const Game& tGame, bool bPin, const std::string& sCharacter, bool bStash) {
    Here s;
    Say("Host::Open character=%s difficulty=%d expansion=%d hardcore=%d pin=%d stash=%d", sCharacter.c_str(), tGame.nDifficulty,
        tGame.bExpansion, tGame.bHardcore, bPin, bStash);
    s->tOpening = tGame;
    s->tOpened.Ask();
    if (bPin && s->tShown.sPin.empty()) {
        s->tShown.sPin = "4072";
    } else if (!bPin) {
        s->tShown.sPin.clear();
    }
    if (s->tShown.sAddress.empty()) {
        s->tShown.sAddress = "192.0.2.24";
        s->tShown.nPort = kPort;
    }
}
bool Host::Opened(Verdict* peVerdict, std::string* psWhy) {
    Here s;
    if (!s->tOpened.IsHere()) {
        return false;
    }
    *peVerdict = s->tOpened.tNow.tWhat;
    *psWhy = s->tOpened.tNow.sWhy;
    if (*peVerdict == Verdict::Welcome && s->eRole == Role::None) {
        ExitAtOnce();
        s->eRole = Role::Host;
        s->tJoined = s->tOpening;
        s->eWorld = World::Runs;
    }
    return true;
}
Shown Host::Show() {
    Here s;
    Shown tShown = s->tShown;
    tShown.nAwayLeft = SecondsLeft(s->nAwayUntilMs);
    return tShown;
}
std::vector<Seat> Host::Seats() {
    Here s;
    std::vector<Seat> aSeats(kMostPlayers);
    for (int i = 0; i < kMostPlayers; i++) {
        aSeats[i].nSeat = i;
    }
    for (const auto& [nSeat, tHere] : s->tSeats) {
        if (nSeat < 0 || nSeat >= kMostPlayers) {
            continue;
        }
        aSeats[nSeat] = tHere.tSeat;
        aSeats[nSeat].nSecondsLeft = SecondsLeft(tHere.nLeftUntilMs);
        aSeats[nSeat].tSave.nSecondsAgo = tHere.nSavedAtMs ? (int)((NowMs() - tHere.nSavedAtMs) / 1000) : 0;
    }
    return aSeats;
}
bool Host::Next(Event* peEvent, int* pnSeat) {
    Here s;
    if (s->aEvents.empty()) {
        return false;
    }
    *peEvent = s->aEvents.front().eEvent;
    *pnSeat = s->aEvents.front().nSeat;
    s->aEvents.pop_front();
    return true;
}
void Host::Admit(int nSeat, bool bYes, uint32_t nAsk) {
    Here s;
    Say("Host::Admit seat=%d yes=%d ask=%u", nSeat, bYes, nAsk);
    SeatHere& tHere = s->tSeats[nSeat];
    if (nAsk != 0 && nAsk != tHere.tSeat.nAsk) {
        return;
    }
    tHere.tSeat.nAsk = 0;
    tHere.tSeat.nSeat = nSeat;
    tHere.tSeat.eState = bYes ? Seat::Playing : Seat::Free;
    tHere.nLeftUntilMs = 0;
}
void Host::NewPin() {
    Here s;
    Say("Host::NewPin");
    std::string& sPin = s->tShown.sPin;
    for (size_t i = sPin.size(); i-- > 0;) {
        sPin[i] = sPin[i] == '9' ? '0' : (char)(sPin[i] + 1);
        if (sPin[i] != '0') {
            break;
        }
    }
}
void Host::Remove(int nSeat) {
    Here s;
    Say("Host::Remove seat=%d", nSeat);
    s->tSeats.erase(nSeat);
}
void Host::SetClosed(bool bClosed) {
    Here s;
    Say("Host::SetClosed %d", bClosed);
    s->tShown.bClosed = bClosed;
}
void Host::Pause() {
    Here s;
    Say("Host::Pause");
    s->eWorld = World::Stop;
}
void Host::Resume() {
    Here s;
    Say("Host::Resume");
    s->eWorld = World::Runs;
}
int Host::AskSave() { return AskSaveHere(); }
SaveState Host::WaitSave(int, int nMs) { return WaitSaveHere(nMs); }
void Host::Close(Event eWhy) {
    Here s;
    Say("Host::Close %s", NameOf(kEvents, eWhy));
    s->eWorld = World::End;
    s->eRole = Role::None;
    s->tOpened.bAsked = false;
}
bool Host::IsClosing(int* pnSaved, int* pnAll) {
    Here s;
    *pnSaved = s->nClosingSaved;
    *pnAll = s->nClosingAll;
    return s->bClosing;
}
void Host::DontWait() {
    Here s;
    Say("Host::DontWait");
    s->bClosing = false;
}
Arrival Host::TakeArrival() { return {}; }
bool Host::SaveWanted() {
    Here s;
    return std::exchange(s->bSaveWanted, false);
}
uint32_t Host::Commit(std::vector<Taken> aEverybody) {
    Here s;
    Say("Host::Commit %zu players", aEverybody.size());
    return ++s->nFrames;
}
bool Host::IsFull() { return false; }
World Host::Wanted() {
    Here s;
    return s->eWorld;
}
void Host::HasStopped() { Say("Host::HasStopped"); }
void Host::CantLoad(int nSeat) { Say("Host::CantLoad seat=%d", nSeat); }
void Host::Fault(int nSeat, const char* szRule) { Say("Host::Fault seat=%d %s", nSeat, szRule); }

struct Guest::Impl {};
Guest::Guest() = default;
Guest::~Guest() = default;

void Guest::Collect(const Game& tGame, uint64_t nNote) {
    Here s;
    Say("Guest::Collect game=%llu note=%llu", (unsigned long long)tGame.nSession, (unsigned long long)nNote);
    s->tChoose.bAsked = false;
    s->tCollect.Ask();
}
bool Guest::CollectResult(Collected* ptCollected) {
    Here s;
    Answers<Collected>& tAnswers = s->tChoose.bAsked ? s->tChoose : s->tCollect;
    if (!tAnswers.IsHere()) {
        return false;
    }
    *ptCollected = tAnswers.tNow.tWhat;
    ptCollected->sWhy = tAnswers.tNow.tWhat.sWhy;
    return true;
}
void Guest::Choose(Choice eChoice) {
    Here s;
    Say("Guest::Choose %s", eChoice == Choice::Take ? "Take" : eChoice == Choice::Drop ? "Drop" : "NotNow");
    if (!s->tChoose.aNext.empty()) {
        s->tChoose.Ask();
        return;
    }
    Answer<Collected> tAnswer = s->tCollect.tNow;
    tAnswer.tWhat.eWhat = eChoice == Choice::Take ? Collected::Delivered : eChoice == Choice::Drop ? Collected::Dropped : Collected::NotNow;
    tAnswer.nAfterMs = 0;
    s->tChoose.Give(tAnswer);
}
void Guest::Join(const Game& tGame, Entry eEntry, const std::string& sPin, const std::string& sCharacter, bool bStash) {
    Here s;
    const bool bRight = eEntry != Entry::Pin || s->sPin.empty() || sPin == s->sPin;
    Say("Guest::Join game=%llu entry=%s digits=%zu%s character=%s stash=%d", (unsigned long long)tGame.nSession,
        eEntry == Entry::Pin ? "Pin" : eEntry == Entry::Again ? "Again" : "HostAsks", sPin.size(), bRight ? "" : " (wrong)",
        sCharacter.c_str(), bStash);
    s->tJoining = tGame;
    if (bRight) {
        s->tJoin.Ask();
    } else {
        s->tJoin.Give({Verdict::WrongPin, "", 0});
    }
}
bool Guest::Result(Verdict* peVerdict, std::string* psWhy) {
    Here s;
    if (!s->tJoin.IsHere()) {
        return false;
    }
    *peVerdict = s->tJoin.tNow.tWhat;
    *psWhy = s->tJoin.tNow.sWhy;
    if (*peVerdict == Verdict::Welcome && s->eRole == Role::None) {
        s->eRole = Role::Guest;
        s->tJoined = s->tJoining;
    }
    return true;
}
int Guest::AskSave() { return AskSaveHere(); }
SaveState Guest::WaitSave(int, int nMs) { return WaitSaveHere(nMs); }
void Guest::Leave() {
    Here s;
    Say("Guest::Leave");
    s->eRole = Role::None;
    s->tJoin.bAsked = s->tCollect.bAsked = s->tChoose.bAsked = false;
}
void Guest::Pause() { Say("Guest::Pause"); }
void Guest::Resume() { Say("Guest::Resume"); }
SaveInfo Guest::LastSave() {
    Here s;
    SaveInfo tSave = s->tSave;
    tSave.nSecondsAgo = s->nSavedAtMs ? (int)((NowMs() - s->nSavedAtMs) / 1000) : 0;
    return tSave;
}
Loss Guest::LastLoss() {
    Here s;
    return s->tLoss;
}
bool Guest::Joined(Game* ptGame) {
    Here s;
    if (s->eRole != Role::Guest) {
        return false;
    }
    *ptGame = s->tJoined;
    return true;
}
int Guest::HostAwayLeft() {
    Here s;
    return SecondsLeft(s->nHostAwayUntilMs);
}
bool Guest::EverybodySaved() {
    Here s;
    return s->bEverybody;
}
bool Guest::Next(Event* peEvent, std::string* psWho) {
    Here s;
    if (s->aEvents.empty()) {
        return false;
    }
    *peEvent = s->aEvents.front().eEvent;
    *psWho = s->aEvents.front().sWho;
    s->aEvents.pop_front();
    return true;
}

struct Finder::Impl {};
Finder::Finder() = default;
Finder::~Finder() = default;

Finder::State Finder::Start() {
    Here s;
    Say("Finder::Start");
    s->bLooking = true;
    return s->eFinder;
}
Finder::State Finder::Current() {
    Here s;
    return s->bLooking ? s->eFinder : Off;
}
void Finder::Stop() {
    Here s;
    Say("Finder::Stop");
    s->bLooking = false;
}
void Finder::Pause() { Say("Finder::Pause"); }
void Finder::Resume() { Say("Finder::Resume"); }

std::vector<Game> Finder::List() {
    Here s;
    std::vector<Game> aGames;
    for (const auto& [nId, tGame] : s->tGames) {
        if (s->bLooking && s->eFinder == Looking) {
            aGames.push_back(tGame);
        }
    }
    return aGames;
}
void Finder::Ask(const std::string& sAddress) {
    Here s;
    Say("Finder::Ask %s", sAddress.c_str());
    s->tAsked.Ask();
}
bool Finder::Asked(Verdict* peVerdict, Game* ptGame) {
    Here s;
    if (!s->tAsked.IsHere()) {
        return false;
    }
    const auto [eVerdict, nGame] = s->tAsked.tNow.tWhat;
    *peVerdict = eVerdict;
    const auto it = s->tGames.find(nGame);
    if (eVerdict == Verdict::Welcome) {
        *ptGame = it != s->tGames.end() ? it->second : NewGame(TheState(), 1);
    }
    return true;
}

Host& TheHost() {
    static Host s_tHost;
    return s_tHost;
}
Guest& TheGuest() {
    static Guest s_tGuest;
    return s_tGuest;
}
Finder& TheFinder() {
    static Finder s_tFinder;
    return s_tFinder;
}

Facts Report() {
    Here s;
    Facts tFacts = s->tFacts;
    tFacts.sAppVersion = s->tOwn.sAppVersion;
    tFacts.sPatchSha = s->tOwn.sPatchSha;
    return tFacts;
}

KeptState ListUndelivered(std::vector<Undelivered>* pa, const std::string* psGame) {
    Here s;
    pa->clear();
    for (const Undelivered& t : s->aUndelivered) {
        if (!psGame || t.sGame == *psGame) {
            pa->push_back(t);
        }
    }
    return KeptState::All;
}
bool DeleteUndelivered(const std::array<uint8_t, 16>& aId, const std::string& sGame) {
    Here s;
    for (auto it = s->aUndelivered.begin(); it != s->aUndelivered.end(); ++it) {
        if (it->aId == aId && it->sGame == sGame) {
            Say("DeleteUndelivered %s", it->sCharacter.c_str());
            s->aUndelivered.erase(it);
            return true;
        }
    }
    return false;
}
bool IsCopyName(const std::string&, PairCopy*) { return false; }
PairCopy ReadCopy(const std::string&, const std::string&) { return {}; }
std::vector<PairCopy> ListCopies(const std::string&, size_t, bool* pbAll, bool* pbMore) {
    *pbAll = true;
    *pbMore = false;
    return {};
}
Recovered FinishFrameFile(const std::string&, bool) { return Recovered::Nothing; }
NotesState LookAtNotes(const std::string& sPatchSha, std::vector<NoteInfo>* paNotes) { return Notes(sPatchSha, paNotes); }
void HookRecover() {}

}  // namespace Win32Posix::Wifi
