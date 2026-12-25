// The setup page and the saves of Wi-Fi games: nothing changes while a game holds them, and nothing is lost unsaid. The game is a
// second process with the real HostSaves and GuestSaves; all of it stays on this machine.
#if D2_WIFI_PLAY

#include "Source/StormMac/Win32Posix/Tests/WifiSavesMade.h"

#include <arpa/inet.h>
#include <netinet/in.h>
#include <poll.h>
#include <sys/file.h>
#include <sys/socket.h>

#include <regex>

#include "Source/StormMac/Win32Posix/ModLibrary.h"
#include "Source/StormMac/Win32Posix/PhoneSetup.h"
#include "Source/StormMac/Win32Posix/PhoneSetupInternal.h"
#include "Source/StormMac/Win32Posix/PhoneSetupWords.h"
#include "Source/StormMac/Win32Posix/StashFile.h"

namespace {

using namespace PhoneSetup;

bool Has(const std::string& s, const std::string& sPart) { return s.find(sPart) != std::string::npos; }
std::string Text(const Bytes& a) { return std::string(a.begin(), a.end()); }
// As the setup knows Diablo II's: 30 skills for each class, not the 5 of the made tables.
constexpr size_t kSkillsHere = 30;
Bytes Summed(Bytes a) {
    Made::Put(&a, 12, 0, 4);
    uint32_t n = 0;
    for (const uint8_t c : a) {
        n = (n << 1 | n >> 31) + c;
    }
    Made::Put(&a, 12, n, 4);
    return a;
}
Bytes Hero(uint32_t nGold, const std::string& sName = "Bram", uint32_t nMade = 0x5F000001) {
    Bytes a = C(nGold, sName, nMade);
    const uint8_t aMark[] = {'i', 'f', 1, 2, 3, 4, 20};
    const auto it = std::search(a.begin(), a.end(), std::begin(aMark), std::end(aMark));
    CHECK(it != a.end());
    a.insert(it + sizeof(aMark), kSkillsHere - Made::kClassSkills, 0);
    a[0x2A] = kSkillsHere;
    Made::Put(&a, 8, a.size(), 4);
    return Summed(std::move(a));
}
void MakeTables() {
    static Made::Files s_aFiles = Made::MakeTables();
    Made::MadeTable tSkills(300, 0x23C);
    for (int i = 0; i < 300; i++) {
        tSkills.Set(i, 0xC, i < 7 * (int)kSkillsHere ? i / (int)kSkillsHere : 0xFF, 1).Set(i, 300, 20, 2);
    }
    s_aFiles["skills.bin"] = tSkills;
    std::string sWhy;
    g_pTables = Win32Posix::Check::ItemTables::Load(Made::ReadFrom(s_aFiles), &sWhy);
    CHECK(g_pTables != nullptr);
}
Bytes Host(uint32_t nGold) { return Hero(nGold, "Maira", 0x5F000000); }
void PutMaira() {
    Put("Save/Maira.d2s", Host(0));
    Put(kStashFile, S(4));
}
void PutBram() {
    Put("Save/Bram.d2s", Hero(0));
    Put(kStashFile, S(3));
}
void JoinBram(HostSaves* pt) {
    const Bundle tZero = Zero(Hero(0), S(3));
    Owner tOwner;
    Verdict e;
    CHECK(pt->Check(tZero, &tOwner, &e) && e == Verdict::Welcome);
    CHECK(pt->Joined(1, tOwner, tZero, SecretOf(1)));
}

void Put32(std::string* ps, size_t nAt, uint32_t n) {
    for (int i = 0; i < 4; i++) {
        (*ps)[nAt + static_cast<size_t>(i)] = static_cast<char>(n >> (8 * i));
    }
}

// As in PhoneSetupTest.cpp.
std::string MakeArchive(size_t nSize, unsigned nSeed) {
    std::string s(nSize, '\0');
    unsigned nNext = nSeed;
    for (char& c : s) {
        nNext = nNext * 1103515245u + 12345u;
        c = static_cast<char>(nNext >> 16);
    }
    const uint32_t nHashAt = static_cast<uint32_t>(nSize - 512);
    memcpy(&s[0], "MPQ\x1a", sizeof("MPQ\x1a") - 1);
    Put32(&s, 4, 32);
    Put32(&s, 8, static_cast<uint32_t>(nSize));
    Put32(&s, 12, 3u << 16);
    Put32(&s, 16, nHashAt);
    Put32(&s, 20, nHashAt + 256);
    Put32(&s, 24, 16);
    Put32(&s, 28, 16);
    uint32_t aCrypt[0x500], nState = 0x00100001;
    for (int nColumn = 0; nColumn < 0x100; nColumn++) {
        for (int nRow = 0; nRow < 5; nRow++) {
            nState = (nState * 125 + 3) % 0x2AAAAB;
            const uint32_t nHigh = (nState & 0xFFFF) << 16;
            nState = (nState * 125 + 3) % 0x2AAAAB;
            aCrypt[nRow * 0x100 + nColumn] = nHigh | (nState & 0xFFFF);
        }
    }
    uint32_t nKey = 0xC3AF3770u, nMix = 0xEEEEEEEEu;
    for (uint32_t i = 0; i < 64; i++) {
        constexpr uint32_t nPlain = 0xFFFFFFFFu;
        nMix += aCrypt[0x400 + (nKey & 0xFF)];
        Put32(&s, nHashAt + i * 4, nPlain ^ (nKey + nMix));
        nKey = ((~nKey << 21) + 0x11111111u) | (nKey >> 11);
        nMix = nPlain + nMix + (nMix << 5) + 3;
    }
    return s;
}


// ---- the page's side ----

struct Reply {
    int nCode = 0;
    std::string sHead, sBody;
};

bool Say(bool bOk, int nLine, const Reply& r) {
    if (!bOk) {
        printf("FAIL line %d: %d %s\n", nLine, r.nCode, r.sBody.substr(0, 1500).c_str());
        g_nFailures++;
    }
    return bOk;
}
#define CHECK_REPLY(r, nWant, sPart)                                   \
    do {                                                               \
        const Reply& tReply = (r);                                     \
        Say(tReply.nCode == (nWant) && Has(tReply.sBody, sPart), __LINE__, tReply); \
    } while (false)

struct Page {
    Config tConfig;
    Server tServer;
    std::string sToken;

    Page() {
        mkdir(Path("data").c_str(), 0755);
        tConfig.sDataDir = Path("data");
        tConfig.sSaveDir = Path("Save");
        tConfig.sBackupDir = Path("Save backup");
        tConfig.sSharedDir = g_sRoot;
        in_addr tHere{};
        tHere.s_addr = htonl(INADDR_LOOPBACK);
        char szHere[INET_ADDRSTRLEN];
        tConfig.sAddress = inet_ntop(AF_INET, &tHere, szHere, sizeof(szHere));
        tConfig.nPort = 0;
        CHECK(tServer.Start(tConfig));
        const Reply r = Send("/api/pin", tServer.GetStatus().sPin);
        const size_t n = r.sBody.find("\"token\":\"");
        if (Say(r.nCode == 200 && n != std::string::npos, __LINE__, r)) {
            sToken = r.sBody.substr(n + 9, 32);
        }
    }
    Reply Ask(const std::string& sFirst, const std::string& sRest) {
        Reply t;
        const std::string sAddress = tServer.GetStatus().sAddress;
        const std::string sAll = sFirst + " HTTP/1.1\r\nHost: " + sAddress + "\r\nOrigin: http://" + sAddress + "\r\nConnection: close\r\n" +
                                 (sToken.empty() ? "" : "X-D2P-Token: " + sToken + "\r\n") + sRest;
        const int nFd = socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, 0);
        sockaddr_in tTo{};
        tTo.sin_family = AF_INET;
        tTo.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        tTo.sin_port = htons((uint16_t)atoi(sAddress.c_str() + sAddress.find(':') + 1));
        std::string s;
        if (connect(nFd, (const sockaddr*)&tTo, sizeof(tTo)) == 0) {
            for (size_t n = 0; n < sAll.size();) {
                const ssize_t nPut = send(nFd, sAll.data() + n, sAll.size() - n, MSG_NOSIGNAL);
                if (nPut <= 0) {
                    break;
                }
                n += (size_t)nPut;
            }
            pollfd tPoll = {nFd, POLLIN, 0};
            char a[65536];
            for (ssize_t n; poll(&tPoll, 1, 60000) > 0 && (n = recv(nFd, a, sizeof(a), 0)) > 0;) {
                s.append(a, (size_t)n);
            }
        }
        close(nFd);
        const size_t nHead = s.find("\r\n\r\n");
        if (nHead != std::string::npos) {
            t.nCode = atoi(s.c_str() + 9);
            t.sHead = s.substr(0, nHead + 2);
            t.sBody = s.substr(nHead + 4);
        }
        return t;
    }
    Reply Get(const std::string& s) { return Ask("GET " + s, "\r\n"); }
    Reply Send(const std::string& s, const std::string& sBody = "") {
        return Ask("POST " + s, "Content-Length: " + std::to_string(sBody.size()) + "\r\n\r\n" + sBody);
    }
    Reply Upload(const std::string& sName, const Bytes& a, bool bReplace, const std::string& sGame = "") {
        return Send("/api/character?n=" + sName + "&r=" + (bReplace ? "1" : "0") + (sGame.empty() ? "" : "&g=" + sGame),
                    "d2s " + std::to_string(a.size()) + "\n\n" + Text(a));
    }
};

// The number of the n-th entry of a list in /api/kept.
std::string IdIn(const std::string& sBody, const std::string& sList, int n = 0) {
    size_t nAt = sBody.find("\"" + sList + "\":[");
    for (int i = 0; i <= n && nAt != std::string::npos; i++) {
        nAt = sBody.find("{\"id\":", nAt + 1);
    }
    return nAt == std::string::npos ? "0" : std::to_string(atoi(sBody.c_str() + nAt + 6));
}

// ---- the game's side ----

// Runs until Close; the constructor returns once fnPlay has called what it was given.
class OtherProcess {
public:
    template <class Fn>
    explicit OtherProcess(Fn fnPlay) {
        int aReady[2], aClose[2];
        CHECK(pipe(aReady) == 0 && pipe(aClose) == 0);
        fflush(nullptr);
        m_nPid = fork();
        if (!m_nPid) {
            close(aReady[0]);
            close(aClose[1]);
            alarm(300);
            g_nFailures = 0;
            setenv("D2_INSTALL_DIR", g_sRoot.c_str(), 1);
            fnPlay([&] {
                char c = 0;
                CHECK(write(aReady[1], &c, 1) == 1);
                (void)!read(aClose[0], &c, 1);
            });
            fflush(nullptr);
            _exit(std::min(g_nFailures, 100));
        }
        close(aReady[1]);
        close(aClose[0]);
        m_nClose = aClose[1];
        char c;
        CHECK(read(aReady[0], &c, 1) == 1);
        close(aReady[0]);
    }
    ~OtherProcess() { Close(); }
    void Close() {
        if (m_nPid <= 0) {
            return;
        }
        close(m_nClose);
        int nStatus = 0;
        waitpid(m_nPid, &nStatus, 0);
        m_nPid = 0;
        CHECK(WIFEXITED(nStatus) && WEXITSTATUS(nStatus) == 0);
    }

private:
    pid_t m_nPid = 0;
    int m_nClose = -1;
};

// ---- what lies on the phone ----

FrameFile::Kept OwnPair(const Bytes& aNew, const Bytes& aNewStash, const Bytes& aOld, const Bytes& aOldStash) {
    Bundle t;
    t.nHosting = kHosting;
    t.nNumber = t.nFrame = 1;
    t.aCharacter = aNew;
    t.eStash = aNewStash.empty() ? StashKind::None : StashKind::Whole;
    t.aStash = aNewStash;
    FrameFile::Kept tOwn;
    tOwn.bOwn = true;
    tOwn.tOwner.sName = tOwn.sHost = "Maira";
    tOwn.aBase = {{P(aOld), P(aOldStash)}};
    tOwn.tAge.nSeen = time(nullptr);
    CHECK(FrameFile::Fill(&tOwn, t));
    return tOwn;
}
FrameFile::Kept GuestSave(int nSecret, const std::string& sName, int nDays) {
    FrameFile::Kept t;
    t.tOwner = {sName, 1, 2};
    t.sHost = "Maira";
    t.tCollect = SecretOf(nSecret);
    t.tAge.nSeen = time(nullptr);
    Bundle tHis = Zero(Hero(3, sName), S(2));
    tHis.nNumber = tHis.nFrame = tHis.nSeat = 1;
    CHECK(FrameFile::Fill(&t, tHis));
    t.nSaved = time(nullptr) - nDays * kDay - 60;
    return t;
}
Bytes FrameOf(const std::vector<FrameFile::Kept>& a, const std::string& sGame = "") {
    FrameFile::Frame t;
    t.aKept = a;
    Bytes aFile;
    CHECK(FrameFile::Build(t, sGame, &aFile));
    return aFile;
}
size_t KeptHere() {
    std::vector<Undelivered> a;
    CHECK(ListUndelivered(&a) == KeptState::All);
    return a.size();
}
const char kFrame[] = "private/WifiFrame.d2pframe";

struct Files {
    Bytes aHost = Get("Save/Maira.d2s"), aGuest = Get("Save/Bram.d2s"), aStash = Get(kStashFile), aFrame = Get(kFrame);
    std::vector<std::string> asSave = List("Save"), asPrivate = List("private"), asBackup = List("Save backup");
    bool operator==(const Files& t) const {
        return aHost == t.aHost && aGuest == t.aGuest && aStash == t.aStash && aFrame == t.aFrame && asSave == t.asSave && asPrivate == t.asPrivate &&
               asBackup == t.asBackup;
    }
};

void InstallMod(const std::string& sId, const std::string& sSha) {
    const ModPlace tPlace = {Path("data"), g_sRoot};
    const std::string sPatch = MakeArchive(9000, 2);
    ModIni tIni;
    tIni.sName = "Other game";
    tIni.aArchives = {{FindFile("patch_d2"), 9000}};
    tIni.sPatchSha = sSha;
    const std::string sIni = ModIniText(tIni);
    for (const std::string& s : {std::string("data"), std::string("data/Mods"), "data/Mods/" + sId, std::string("Mods"), "Mods/" + sId, "Mods/" + sId + "/Save"}) {
        mkdir(Path(s).c_str(), 0755);
    }
    Put("data/Mods/" + sId + "/Patch_D2.mpq", B(sPatch));
    Put("data/Mods/" + sId + "/mod.ini", B(sIni));
    ModState tState;
    tState.sName = tIni.sName;
    tState.bHasLimits = true;
    CHECK(WriteModState(tPlace, sId, tState) && IsInstalled(tPlace, sId));
}

// ---- tests ----

// Everything that could change a file, while a game has them.
void AllRefused(Page* pt, const std::string& sZip, const std::string& sName, int nLine) {
    const Files tBefore;
    const Reply tList = pt->Get("/api/kept");
    Say(tList.nCode == 200 && Has(tList.sBody, "\"kept\":[],\"aside\":[]"), nLine, tList);
    for (const Reply& r : {pt->Upload(sName, Hero(9, sName), false), pt->Upload(sName, Hero(9, sName), true), pt->Upload("Newcomer", Hero(9, "Newcomer"), false),
                           pt->Send("/api/restore?r=0", sZip), pt->Send("/api/restore?r=1", sZip), pt->Send("/api/kept/delete?k=1"),
                           pt->Send("/api/aside?k=1&r=0"), pt->Send("/api/aside?k=1&r=1"), pt->Send("/api/aside/delete?k=1")}) {
        Say(r.nCode == 409 && Has(r.sBody, "\"error\":\"unfinished\"") && Has(r.sBody, "The game is still open.") && Has(r.sBody, "“Join again” is open"), nLine, r);
    }
    const Reply tCharacters = pt->Get("/api/characters"), tOne = pt->Get("/api/backup?n=" + sName);
    Say(Has(tCharacters.sBody, "\"name\":\"" + sName + "\"") && Has(tCharacters.sBody, "\"problem\":\"The game is still open."), nLine, tCharacters);
    Say(tOne.nCode == 200 && Has(tOne.sBody, sName + ".d2s"), nLine, {tOne.nCode, "", ""});
    Check(Files() == tBefore, __FILE__, nLine, "a file has changed");
}

// The page learns the numbers first, as one that was open before the game started.
void TestHosting() {
    NewPhone();
    PutMaira();
    Put(kFrame, FrameOf({GuestSave(2, "Cara", 2)}));
    Put("private/WifiFrame-Aside-1700000000.d2pframe", FrameOf({OwnPair(Host(5), S(5), Host(4), S(6))}));
    std::string sZip;
    int aGo[2], aDone[2];
    CHECK(pipe(aGo) == 0 && pipe(aDone) == 0);
    fflush(nullptr);
    // The games start from a process without threads.
    const pid_t nPid = fork();
    if (!nPid) {
        g_nFailures = 0;
        char c;
        close(aGo[1]);
        const auto Turn = [&](auto fn) {
            (void)!read(aGo[0], &c, 1);
            OtherProcess tGame(fn);
            (void)!write(aDone[1], "x", 1);
            (void)!read(aGo[0], &c, 1);
            tGame.Close();
            (void)!write(aDone[1], "x", 1);
        };
        Turn([](auto fnWait) {  // it only hosts, and nobody has joined
            HostSaves t;
            CHECK(Begin(&t));
            fnWait();
        });
        Turn([](auto fnWait) {
            HostSaves t;
            CHECK(Begin(&t));
            JoinBram(&t);
            CHECK(t.Frame({T(0, Host(0), S(4), false), T(1, Hero(1), S(3), false)}) == 1 && OnDiskNow(&t, 1, 1) && OwnDone(&t));
            t.Leaves(1);
            fnWait();
            t.End();
        });
        _exit(std::min(g_nFailures, 100));
    }
    close(aGo[0]);
    const auto Next = [&] {
        char c;
        CHECK(write(aGo[1], "x", 1) == 1 && read(aDone[0], &c, 1) == 1);
    };
    {
        Page t;
        const Reply tAll = t.Get("/api/backup"), tKept = t.Get("/api/kept");
        sZip = tAll.sBody;
        CHECK(tAll.nCode == 200);
        CHECK(IdIn(tKept.sBody, "kept") == "1" && IdIn(tKept.sBody, "aside") == "1");
        for (int i = 0; i < 2; i++) {
            Next();
            CHECK_REPLY(t.Get("/api/kept"), 200, "\"problem\":\"Your phone may also keep saves from Wi-Fi games. Close the game");
            AllRefused(&t, sZip, "Maira", __LINE__);
            Next();
            CHECK_REPLY(t.Get("/api/characters"), 200, "Maira");
            CHECK(!Has(t.Get("/api/characters").sBody, "problem"));
        }
        // What the guest left without having it is there now.
        const Reply r = t.Get("/api/kept");
        CHECK_REPLY(r, 200, "Bram, for Maira’s guest in Diablo II. Less than an hour old.");
        CHECK_REPLY(r, 200, "Cara, for Maira’s guest in Diablo II. 2 days old.");
        CHECK_REPLY(t.Upload("Maira", Host(9), true), 200, "\"kept\":true");
    }
    close(aGo[1]);
    int nStatus = 0;
    waitpid(nPid, &nStatus, 0);
    CHECK(WIFEXITED(nStatus) && WEXITSTATUS(nStatus) == 0);
}

// "Join again" open: the guest's saves have not ended. Then a game alone.
void TestGuest() {
    for (const bool bAlone : {false, true}) {
        NewPhone();
        PutBram();
        std::string sZip;
        {
            Page t;
            sZip = t.Get("/api/backup").sBody;
        }
        On([&] {
            OtherProcess tGame([&](auto fnWait) {
                if (bAlone) {
                    const StashFile::Lock tLock(Path("Save"), "");
                    CHECK(tLock.IsHeld());
                    fnWait();
                    return;
                }
                GuestSaves t;
                Joined(&t);
                CHECK(t.Arrived(Returned(1, Hero(1), StashKind::Whole, S(4))) == SaveState::Written);
                fnWait();
            });
            Page t;
            const Files tBefore;
            for (const Reply& r : {t.Upload("Bram", Hero(9), false), t.Upload("Bram", Hero(9), true), t.Send("/api/restore?r=0", sZip),
                                   t.Send("/api/restore?r=1", sZip)}) {
                Say(r.nCode == 409 && Has(r.sBody, "also while you play over Wi-Fi or while “Join again” is open."), __LINE__, r);
            }
            CHECK(Files() == tBefore);
            CHECK_REPLY(t.Get("/api/backup?n=Bram"), 200, "Bram.d2s");
            CHECK_REPLY(t.Get("/api/backup"), 409, "The game is still open.");
            CHECK(!Has(t.Get("/api/kept").sBody, "problem"));  // nothing is kept here
            tGame.Close();
            CHECK_REPLY(t.Send("/api/restore?r=1", sZip), 200, "The characters and the shared stash are back.");
            CHECK(Get("Save/Bram.d2s") == Hero(0) && Get(kStashFile) == S(3));
        });
    }
}

// The game's screens hold the files through "Join again", when the guest's saves have ended: the page may change nothing, the game itself may.
void TestJoinAgain() {
    NewPhone();
    PutBram();
    std::string sZip;
    {
        Page t;
        sZip = t.Get("/api/backup").sBody;
    }
    On([&] {
        OtherProcess tGame([&](auto fnWait) {
            const StashFile::Lock tLock(Path("Save"), "");
            CHECK(tLock.IsHeld());
            {
                GuestSaves t;
                Joined(&t);
                t.End();
            }
            CHECK(PhoneSetup::FinishRestore(tLock).nError == 0);
            CHECK(PhoneSetup::OpenSaves(tLock.Dir(), "").IsWhole());
            {
                GuestSaves t;  // Join again
                Joined(&t);
                t.End();
            }
            {
                HostSaves t;  // a game of one's own
                Bundle tOwn;
                Verdict e;
                std::string sWhy;
                CHECK(t.Begin(kHosting + 1, "Bram", true, &tOwn, &e, &sWhy) && e == Verdict::Welcome);
                t.End();
            }
            fnWait();
        });
        Page t;
        const Files tBefore;
        for (const Reply& r : {t.Upload("Bram", Hero(9), true), t.Send("/api/restore?r=0", sZip), t.Send("/api/restore?r=1", sZip)}) {
            Say(r.nCode == 409 && Has(r.sBody, "Go back to it and leave to the title menu, or close it."), __LINE__, r);
        }
        CHECK(Files() == tBefore);
        tGame.Close();
        CHECK_REPLY(t.Send("/api/restore?r=1", sZip), 200, "The characters and the shared stash are back.");
    });
}

// The page changes something just now: joining, hosting and fetching say that, and a note that is gone is still the note's own fault.
void TestBusy() {
    NewPhone();
    PutBram();
    On([] {
        GuestSaves tFirst;
        Joined(&tFirst);
        tFirst.End();
        std::vector<NoteInfo> aNotes;
        CHECK(LookAtNotes(GameOfMaira().sPatchSha, &aNotes) == NotesState::Read && aNotes.size() == 1);
        const std::string sBusy = "Files and Characters is open. Close it, then try again.";
        Secret tSecret;
        uint32_t nWritten;
        Print tCharacter, tStash;
        Bundle tOwn;
        Verdict e;
        std::string sWhy;
        const int nFd = open(Path("Save/SharedStash.lock").c_str(), O_RDWR | O_CREAT | O_CLOEXEC, 0644);
        CHECK(nFd >= 0 && flock(nFd, LOCK_EX | LOCK_NB) == 0);
        GuestSaves tGuest;
        CHECK(!aNotes.empty() && !tGuest.Open(aNotes[0].nId, &tSecret, &nWritten, &tCharacter, &tStash, &sWhy) && sWhy == sBusy);
        sWhy.clear();
        CHECK(!tGuest.Begin("Bram", true, &tOwn, &e, &sWhy) && e == Verdict::Failed && sWhy == sBusy);
        sWhy.clear();
        HostSaves tHost;
        CHECK(!tHost.Begin(kHosting + 1, "Bram", true, &tOwn, &e, &sWhy) && e == Verdict::Failed && sWhy == sBusy);
        close(nFd);
        CHECK(!aNotes.empty() && tGuest.Open(aNotes[0].nId, &tSecret, &nWritten, &tCharacter, &tStash, &sWhy) && sWhy.empty());
        CHECK(!tGuest.Open(12345, &tSecret, &nWritten, &tCharacter, &tStash, &sWhy) && sWhy.empty());
    });
}

void TestKept() {
    NewPhone();
    PutMaira();
    Put(kFrame, FrameOf({GuestSave(0xAB, "Bram", 0), GuestSave(0xCD, "Cara", 1), GuestSave(0xEF, "Dora", 12)}));
    On([] {
        Page t;
        const Reply r = t.Get("/api/kept");
        CHECK_REPLY(r, 200, "Bram, for Maira’s guest in Diablo II. Less than an hour old.");
        CHECK(Has(r.sBody, "Cara, for Maira’s guest in Diablo II. 1 day old.") && Has(r.sBody, "Dora, for Maira’s guest in Diablo II. 12 days old."));
        CHECK(Has(r.sBody, "that player keeps their older Cara and loses what Cara won since then.") && Has(r.sBody, "This can’t be undone."));
        const std::string sOne = "\\{\"id\":[0-9]{1,3},\"text\":\"[^\"]*\",\"ask\":\"[^\"]*\"\\}";
        CHECK(std::regex_match(r.sBody, std::regex("\\{\"kept\":\\[" + sOne + "," + sOne + "," + sOne + "\\],\"aside\":\\[\\]\\}")));
        // Neither a secret nor an id, in no spelling that a program would use, no file and no address.
        for (const char* sz : {"abab", "ABAB", "cdcd", "CDCD", "171", "WifiFrame", "d2pframe", "private", "Level", "level", "gold"}) {
            CHECK(!Has(r.sBody, sz));
        }
        const std::string sAddress = t.tServer.GetStatus().sAddress, sPin = t.tServer.GetStatus().sPin;
        CHECK(!Has(r.sBody, sPin) && !Has(r.sBody, sAddress.substr(0, sAddress.find(':'))));
        // Not in a download, neither of all nor of one.
        const Reply tAll = t.Get("/api/backup"), tOne = t.Get("/api/backup?n=Maira");
        CHECK(tAll.nCode == 200 && tOne.nCode == 200 && Has(tAll.sBody, "Maira.d2s"));
        for (const std::string& s : {tAll.sBody, tOne.sBody}) {
            CHECK(!Has(s, "Bram") && !Has(s, "Cara") && !Has(s, "Dora") && !Has(s, "WifiFrame"));
        }
        CHECK_REPLY(t.Get("/api/backup?n=Bram"), 404, "character");

        const Files tBefore;
        for (const char* sz : {"", "?k=", "?k=0", "?k=4", "?k=-1", "?k=99999999999999999999", "?k=1&k=2", "?x=1", "?k=../Save"}) {
            CHECK_REPLY(t.Send(std::string("/api/kept/delete") + sz), 404, "This save is not on your phone any more.");
        }
        CHECK(t.Get("/api/kept/delete?k=1").nCode == 405);
        CHECK(Files() == tBefore);
        const std::string sToken = t.sToken;
        t.sToken = "";
        CHECK(t.Get("/api/kept").nCode == 401 && t.Send("/api/kept/delete?k=1").nCode == 401 && t.Send("/api/aside?k=1&r=1").nCode == 401 &&
              t.Send("/api/aside/delete?k=1").nCode == 401);
        t.sToken = sToken;

        const std::string sCara = IdIn(r.sBody, "kept", Has(r.sBody.substr(0, r.sBody.find("Bram, for")), "Cara, for") ? 0 : 1);
        CHECK_REPLY(t.Send("/api/kept/delete?k=" + sCara), 200, "{}");
        const Reply tLeft = t.Get("/api/kept");
        CHECK(!Has(tLeft.sBody, "Cara") && Has(tLeft.sBody, "Bram") && Has(tLeft.sBody, "Dora"));
        CHECK_REPLY(t.Send("/api/kept/delete?k=" + sCara), 404, "This save is not on your phone any more.");  // and no other one instead
        CHECK(t.Get("/api/kept").sBody == tLeft.sBody);

        // The disk refuses: it is still there, and that is what the page says.
        const std::string sDora = IdIn(tLeft.sBody, "kept", Has(tLeft.sBody.substr(0, tLeft.sBody.find("Dora, for")), "Bram, for") ? 1 : 0);
        if (geteuid() != 0) {
            CHECK(chmod(Path("private").c_str(), 0500) == 0);
            CHECK_REPLY(t.Send("/api/kept/delete?k=" + sDora), 500, "It may have no free space left.");
            CHECK(chmod(Path("private").c_str(), 0755) == 0);
            CHECK(Has(t.Get("/api/kept").sBody, "Dora, for"));
        }
        CHECK_REPLY(t.Send("/api/kept/delete?k=" + sDora), 200, "{}");
    });
    On([] { CHECK(KeptHere() == 1 && Get("Save/Maira.d2s") == Hero(0, "Maira", 0x5F000000)); });
}

// Killed while hosting: the pair in the frame file is the newest. A restore on top of it has to finish it first, or it would
// come back over what was restored.
void TestFrameFirst() {
    for (const bool bNewer : {false, true}) {
        NewPhone();
        PutMaira();
        Put("Save/Maira.d2s", Host(7));
        Put(kStashFile, S(7));
        std::string sZip;
        On([&] {
            Page t;
            Put("zip", B(t.Get("/api/backup").sBody));
        });
        sZip = Text(Get("zip"));
        Put("Save/Maira.d2s", Host(0));
        Put(kStashFile, S(4));
        Bytes aFrame = FrameOf({OwnPair(Host(1), S(5), Host(0), S(4)), GuestSave(1, "Bram", 0)});
        if (bNewer) {
            aFrame[8] = 2;
            const uint32_t nSum = Crc32(0, aFrame.data(), aFrame.size() - 4);
            for (int i = 0; i < 4; i++) {
                aFrame[aFrame.size() - 4 + (size_t)i] = (uint8_t)(nSum >> (8 * i));
            }
        }
        Put(kFrame, aFrame);
        Bytes aHard = Hero(0, "Cora");
        aHard[0x24] |= 4;
        Put("Save/Cora.d2s", Summed(std::move(aHard)));
        if (!bNewer) {
            On([&] {
                Page t;
                CHECK(Has(t.Get("/api/backup?n=Maira").sBody, Text(Host(1))));
            });
            Put("Save/Maira.d2s", Host(0));
            Put(kStashFile, S(4));
            Put(kFrame, aFrame);
        }
        On([&] {
            Page t;
            if (bNewer) {
                CHECK_REPLY(t.Get("/api/backup?n=Maira"), 409, "\"error\":\"unfinished\",\"text\":\"Please update D2Pocket.");
                CHECK_REPLY(t.Get("/api/backup?n=Cora"), 200, "Cora.d2s");  // hardcore: nothing of that kind waits
                const Files tBefore;
                for (const Reply& r : {t.Send("/api/restore?r=0", sZip), t.Send("/api/restore?r=1", sZip), t.Upload("Maira", Host(9), true)}) {
                    Say(r.nCode == 409 && Has(r.sBody, "Please update D2Pocket."), __LINE__, r);
                }
                CHECK_REPLY(t.Get("/api/characters"), 200, "\"problem\":\"Please update D2Pocket.");
                CHECK(Files() == tBefore);
                return;
            }
            CHECK_REPLY(t.Send("/api/restore?r=0", sZip), 200, "\"whole\"");
            CHECK(Get("Save/Maira.d2s") == Host(1) && Get(kStashFile) == S(5));
            CHECK_REPLY(t.Send("/api/restore?r=1", sZip), 200, "are back.");
            CHECK(Get("Save/Maira.d2s") == Host(7) && Get(kStashFile) == S(7));
            const std::string sKept = "Save backup/" + (List("Save backup").empty() ? "" : List("Save backup")[0]);
            CHECK(Get(sKept + "/Maira.d2s") == Host(1) && Get(sKept + "/SharedStash-Softcore.d2pstash") == S(5));
        });
        On([&] {  // and the next start of the game leaves it so
            if (!bNewer) {
                CHECK(FinishFrameFile(Path("Save"), false) == Recovered::Nothing);
                CHECK(Get("Save/Maira.d2s") == Host(7) && Get(kStashFile) == S(7) && KeptHere() == 1);
            }
        });
    }
}

// The character comes in another spelling than the pair that waits in the frame file has: that is finished first and then copied.
// With two spellings on the phone nobody can tell which one goes: neither does, nor the pair.
void TestSpelling() {
    std::string sZip;
    NewPhone();
    Put("Save/maira.d2s", Hero(7, "maira"));
    Put(kStashFile, S(7));
    On([] {
        Page t;
        Put("zip", B(t.Get("/api/backup").sBody));
    });
    sZip = Text(Get("zip"));
    for (const bool bTwo : {false, true}) {
        for (const bool bRestore : {false, true}) {
            NewPhone();
            PutMaira();
            Put(kFrame, FrameOf({OwnPair(Host(1), S(5), Host(0), S(4)), GuestSave(1, "Bram", 0)}));
            if (bTwo) {
                Put("Save/MAIRA.d2s", Hero(3, "MAIRA"));
            }
            On([&] {
                Page t;
                for (const bool bDo : {false, true}) {
                    const Reply r = bRestore ? t.Send(bDo ? "/api/restore?r=1" : "/api/restore?r=0", sZip) : t.Upload("maira", Hero(7, "maira"), bDo);
                    if (bTwo) {
                        Say(r.nCode == (bRestore ? 422 : 409) && Has(r.sBody, "Your phone has MAIRA and Maira, "), __LINE__, r);
                    } else {
                        Say(r.nCode == (bRestore || bDo ? 200 : 409), __LINE__, r);
                    }
                }
            });
            const std::vector<std::string> asBackup = List("Save backup");
            if (bTwo) {
                On([] { (void)FinishFrameFile(Path("Save"), false); });  // as the next start does, if the question didn't
                CHECK(Get("Save/Maira.d2s") == Host(1) && Get("Save/MAIRA.d2s") == Hero(3, "MAIRA") && List("Save", ".d2s").size() == 2);
                CHECK(Get(kStashFile) == S(5) && asBackup.empty());
            } else {
                CHECK(Get("Save/maira.d2s") == Hero(7, "maira") && List("Save", ".d2s").size() == 1 && Get(kStashFile) == (bRestore ? S(7) : S(5)));
                CHECK(asBackup.size() == 1 && Get("Save backup/" + asBackup[0] + "/Maira.d2s") == Host(1));
            }
            On([] { CHECK(FinishFrameFile(Path("Save"), false) == Recovered::Nothing && KeptHere() == 1 && List("private", "Aside").empty()); });
            CHECK(bTwo || Get("Save/maira.d2s") == Hero(7, "maira"));
        }
    }
    // What a restore has to tell is still there after a Wi-Fi game, which writes to the same note.
    NewPhone();
    PutMaira();
    const std::string sFolder = "Save restore aside 2026-01-01";
    Put("Save set aside", B("Restore\nFolder=" + sFolder + "\n"));
    On([] {
        HostSaves t;
        Bundle tZero;
        Verdict e;
        std::string sWhy;
        CHECK(t.Begin(kHosting, "Maira", true, &tZero, &e, &sWhy));
    });
    On([&] {
        (void)OpenSaves(Path("Save"), "").IsWhole();
        KeptNote t;
        CHECK(KeptSaves(Path("Save"), &t) && t.bRestore && t.asNames == std::vector<std::string>{sFolder} && Has(SaveKeptText(sFolder), "It was kept in the folder " + sFolder));
    });
}

void TestAside() {
    for (const bool bStash : {true, false}) {
        NewPhone();
        PutMaira();
        Put("Save/Maira.key", B("keys"));
        Put("private/WifiFrame-Aside-1700000000.d2pframe", FrameOf({OwnPair(Host(5), bStash ? S(5) : Bytes(), Host(4), S(6))}));
        On([&] {
            Page t;
            const Reply r = t.Get("/api/kept");
            CHECK_REPLY(r, 200, bStash ? "\"text\":\"Maira and the shared stash, from a Wi-Fi game you hosted. " : "\"text\":\"Maira, from a Wi-Fi game you hosted. ");
            CHECK(Has(r.sBody, "\"kept\":[]") && Has(r.sBody, "a copy of what is there now is kept on the phone") && !Has(r.sBody, "1700000000"));
            CHECK(!Has(t.Get("/api/backup").sBody, Text(Host(5)).substr(0, 0x100)));
            const Files tBefore;
            CHECK(t.Send("/api/aside?k=1").nCode == 400 && t.Send("/api/aside?k=1&r=2").nCode == 400 && t.Send("/api/aside?k=2&r=1").nCode == 404);
            CHECK_REPLY(t.Send("/api/aside?k=1&r=0"), 200, "{\"notes\":[]}");
            CHECK(Files() == tBefore);
            CHECK(Has(r.sBody, "Put aside, because the files on your phone had changed.") && !Has(r.sBody, "Not used"));
            const Reply tBack = t.Send("/api/aside?k=1&r=1");
            CHECK_REPLY(tBack, 200, bStash ? "The characters and the shared stash are back." : "The characters are back.");
            CHECK(Has(tBack.sBody, "\"delete\":\"Delete the save that was put aside?"));
            CHECK(Has(r.sBody, "If you brought it back before, items that you moved or traded since then may exist twice."));
            CHECK(Get("Save/Maira.d2s") == Host(5) && Get(kStashFile) == (bStash ? S(5) : S(4)) && Get("Save/Maira.key") == B("keys"));
            CHECK(List("Save backup").size() == 1);
            const std::string sKept = "Save backup/" + (List("Save backup").empty() ? "" : List("Save backup")[0]);
            CHECK(Get(sKept + "/Maira.d2s") == Host(0) && Get(sKept + "/SharedStash-Softcore.d2pstash") == S(4));
            // It stays until the player deletes it.
            CHECK(t.Get("/api/kept").sBody == r.sBody && List("private").size() == 1);
            CHECK_REPLY(t.Send("/api/aside/delete?k=1"), 200, "{}");
            CHECK_REPLY(t.Send("/api/aside/delete?k=1"), 404, "gone");
            CHECK_REPLY(t.Send("/api/aside?k=1&r=1"), 404, "gone");
            CHECK(List("private").empty() && Get("Save/Maira.d2s") == Host(5));
        });
    }
    // Of a mod that is gone, and one that the game could not load.
    NewPhone();
    PutMaira();
    FrameFile::Frame tFrame;
    tFrame.aKept = {OwnPair(Host(5), Bytes(), Host(4), S(6))};
    Bytes aFile;
    CHECK(FrameFile::Build(tFrame, "other", &aFile));
    Put("private/WifiFrame-other-Aside-1700000000.d2pframe", aFile);
    Bytes aBad = Host(5);
    aBad[0x100] ^= 1;
    Put("private/WifiFrame-Aside-1700000001.d2pframe", FrameOf({OwnPair(aBad, S(5), Host(4), S(6))}));
    On([] {
        Page t;
        CHECK_REPLY(t.Get("/api/kept"), 200, "\"text\":\"Maira of other, from");
        const Files tBefore;
        CHECK_REPLY(t.Send("/api/aside?k=1&r=1"), 409, "Add the mod again first.");
        CHECK_REPLY(t.Send("/api/aside?k=2&r=1"), 422, "can’t use this save, so nothing was changed.");
        CHECK(Files() == tBefore);
    });
}

void TestNotes() {
    const std::string sSha(64, 'a');
    NewPhone();
    PutBram();
    Put("Save/Cora.d2s", Hero(0, "Cora"));
    InstallMod("other", "");
    Put("Mods/other/Save/Bram.d2s", Hero(0));
    On([&] {
        Bundle tZero;
        Verdict e;
        std::string sWhy;
        GuestSaves t;
        CHECK(t.Begin("Bram", true, &tZero, &e, &sWhy));
        ::Win32Posix::Wifi::Game tGame;
        tGame.sHost = "Maira";
        CHECK(t.MakeNote(tGame, kHosting, kSeat, SecretOf(0xAB)));
        const uint8_t aOpen[] = {0x4F, 0x00, 0x01, 0x00, 0x00, 0x01, 0x00};
        CHECK(t.BeforeSending(aOpen, sizeof(aOpen)));
    });
    CHECK(List("private", ".d2pnote").size() == 1);
    On([&] {
        Page t;
        const std::string sNewer = "Maira’s phone may still keep a newer Bram and a newer shared stash. Join Maira’s game again first to get them.";
        CHECK_REPLY(t.Upload("Bram", Hero(9), false), 409, "{\"error\":\"exists\",\"text\":\"" + sNewer);
        CHECK(t.Upload("Cora", Hero(9, "Cora"), false).sBody == "{\"error\":\"exists\"}");
        const Reply tMod = t.Upload("Bram", Hero(9), false, "other");
        CHECK_REPLY(tMod, 409, "{\"error\":\"exists\"}");  // another game's Bram
        const std::string sZip = t.Get("/api/backup").sBody;
        const Reply tAsk = t.Send("/api/restore?r=0", sZip);
        CHECK_REPLY(tAsk, 200, sNewer);
        // The same words for the app's own screens.
        const ModPlace tPlace = {Path("data"), g_sRoot};
        CHECK(Has(NewerElsewhereText(tPlace, "", "Bram"), sNewer) && Has(NewerElsewhereText(tPlace, "", "bRAM"), sNewer));
        CHECK(NewerElsewhereText(tPlace, "", "Cora").empty() && NewerElsewhereText(tPlace, "other", "Bram").empty());
        CHECK(!Has(tAsk.sBody, "abab") && Get("Save/Bram.d2s") == Hero(0));
        // One that can't be read is said too.
        Put("private/WifiNote-0123456789abcdef.d2pnote", B("damaged"));
        CHECK_REPLY(t.Upload("Cora", Hero(9, "Cora"), false), 409, "Your phone can’t read all of its notes about Wi-Fi games.");
        CHECK_REPLY(t.Upload("Bram", Hero(9), false), 409, sNewer);
        // The player goes on all the same.
        CHECK_REPLY(t.Upload("Bram", Hero(9), true), 200, "\"kept\":true");
        CHECK(Get("Save/Bram.d2s") == Hero(9) && List("private", ".d2pnote").size() == 2);
    });
}

// A game of a mod runs: nothing that belongs to all games changes, nor any pair, but a new character of Diablo II may come.
void TestOtherGame() {
    NewPhone();
    PutMaira();
    InstallMod("other", std::string(64, 'a'));
    Put(kFrame, FrameOf({GuestSave(1, "Bram", 0)}));
    On([] {
        OtherProcess tGame([](auto fnWait) {
            const StashFile::Lock tLock(Path("Mods/other/Save"), "other");
            CHECK(tLock.IsHeld());
            fnWait();
        });
        Page t;
        const std::string sZip = t.Get("/api/backup").sBody;
        CHECK_REPLY(t.Get("/api/kept"), 200, "\"problem\":\"Your phone may also keep");
        for (const Reply& r : {t.Send("/api/restore?r=0", sZip), t.Send("/api/restore?r=1", sZip), t.Upload("Maira", Host(9), false),
                               t.Upload("Newcomer", Hero(9, "Newcomer"), false, "other")}) {
            Say(r.nCode == 409 && Has(r.sBody, "The game is still open."), __LINE__, r);
        }
        CHECK_REPLY(t.Upload("Newcomer", Hero(9, "Newcomer"), false), 200, "\"saved\":\"Newcomer\"");
        tGame.Close();
        CHECK_REPLY(t.Get("/api/kept"), 200, "Bram, for Maira’s guest in Diablo II.");
        CHECK_REPLY(t.Send("/api/restore?r=1", sZip), 200, "are back.");
    });
}

// What can't be read is said, and nothing is called gone that may still be there.
void TestUnread() {
    const Bytes aGuests = FrameOf({GuestSave(1, "Bram", 0), GuestSave(2, "Cara", 1)});
    Bytes aDamaged = aGuests;
    aDamaged[aDamaged.size() / 2] ^= 1;
    // Damaged: Diablo II's is put aside by the recovery of the first request, a mod's still lies in its place.
    NewPhone();
    PutMaira();
    Put(kFrame, aDamaged);
    On([] {
        Page t;
        CHECK_REPLY(t.Get("/api/characters"), 200, "Maira");
        CHECK(Get(kFrame).empty() && List("private").size() == 1);
        const Reply r = t.Get("/api/kept");
        CHECK_REPLY(r, 200, "\"text\":\"A damaged file with saves from Wi-Fi games in Diablo II. Less than an hour old.");
        CHECK(!Has(r.sBody, "\"restore\"") && !Has(r.sBody, "WifiFrame"));
        CHECK_REPLY(t.Send("/api/aside?k=1&r=1"), 422, "can’t use this save, so nothing was changed.");
        CHECK(List("private").size() == 1);
        CHECK_REPLY(t.Send("/api/aside/delete?k=1"), 200, "{}");
        CHECK(List("private").empty() && t.Get("/api/kept").sBody == "{\"kept\":[],\"aside\":[]}");
    });
    NewPhone();
    PutMaira();
    InstallMod("other", std::string(64, 'a'));
    Put("private/WifiFrame-other.d2pframe", aDamaged);
    On([] {
        Page t;
        CHECK_REPLY(t.Get("/api/kept"), 200, "\"problem\":\"A file with saves from Wi-Fi games is damaged.");
    });
    if (geteuid() == 0) {
        printf("skipped as root: files without rights\n");
        return;
    }
    // Unreadable just now, and only while a save is to be deleted.
    NewPhone();
    PutMaira();
    Put(kFrame, aGuests);
    On([] {
        Page t;
        CHECK_REPLY(t.Get("/api/kept"), 200, "Cara, for");
        CHECK(chmod(Path(kFrame).c_str(), 0) == 0);
        CHECK_REPLY(t.Get("/api/kept"), 200, "\"problem\":\"Your phone may also keep saves from Wi-Fi games, but can’t read them now.");
        CHECK_REPLY(t.Send("/api/kept/delete?k=1"), 500, "Your phone could not delete this save.");
        CHECK(chmod(Path(kFrame).c_str(), 0644) == 0);
        CHECK(!Has(t.Get("/api/kept").sBody, "problem"));
        CHECK_REPLY(t.Send("/api/kept/delete?k=1"), 200, "{}");
    });
    // The host's own pair beside one that can be read; then the whole folder.
    NewPhone();
    PutMaira();
    const std::string sFirst = "private/WifiFrame-Aside-1700000000.d2pframe", sSecond = "private/WifiFrame-Aside-1700000001.d2pframe";
    Put(sFirst, FrameOf({OwnPair(Host(5), S(5), Host(4), S(6))}));
    Put(sSecond, FrameOf({OwnPair(Host(6), S(6), Host(4), S(6))}));
    On([&] {
        Page t;
        CHECK(!Has(t.Get("/api/kept").sBody, "problem"));
        CHECK(chmod(Path(sSecond).c_str(), 0) == 0);
        const Reply r = t.Get("/api/kept");
        CHECK_REPLY(r, 200, "\"problem\":\"Your phone may also keep saves from Wi-Fi games, but can’t read them now.");
        CHECK(IdIn(r.sBody, "aside") == "1" && IdIn(r.sBody, "aside", 1) == "0");
        CHECK_REPLY(t.Send("/api/aside?k=2&r=1"), 500, "Your phone can’t read this save now.");
        CHECK(Get("Save/Maira.d2s") == Host(0));
        CHECK(chmod(Path("private").c_str(), 0) == 0);
        CHECK_REPLY(t.Get("/api/kept"), 200, "\"problem\":\"Your phone may also keep");
        CHECK_REPLY(t.Send("/api/aside/delete?k=1"), 500, "Your phone could not delete this save.");
        CHECK_REPLY(t.Send("/api/aside?k=1&r=1"), 500, "Your phone can’t read this save now.");
        CHECK(chmod(Path("private").c_str(), 0755) == 0);
        CHECK(List("private").size() == 2);
    });
}

// Another game's folder can't be opened: Diablo II's saves can still be brought back and replaced, and the notes count as unread.
void TestBroken() {
    if (geteuid() == 0) {
        printf("skipped as root: folders without rights\n");
        return;
    }
    const std::string sUnread = "Your phone can’t read all of its notes about Wi-Fi games.";
    for (const char* szFolder : {"Mods/other/Save", "Mods", "data/Mods"}) {
        for (const int nMode : {0, 0444}) {
            NewPhone();
            PutMaira();
            InstallMod("other", std::string(64, 'a'));
            Put(kFrame, FrameOf({GuestSave(1, "Bram", 0)}));
            Put("private/WifiFrame-Aside-1700000000.d2pframe", FrameOf({OwnPair(Host(5), S(5), Host(4), S(6))}));
            Put("private/WifiFrame-other-Aside-1700000000.d2pframe", FrameOf({OwnPair(Host(6), Bytes(), Host(4), S(6))}, "other"));
            On([&] {
                CHECK(chmod(Path(szFolder).c_str(), (mode_t)nMode) == 0);
                Page t;  // opened with the folder broken already
                const std::string sZip = t.Get("/api/backup").sBody;
                const Reply tKept = t.Get("/api/kept");
                CHECK_REPLY(tKept, 200, "\"aside\":[{\"id\":1,\"text\":\"Maira and the shared stash, from");
                CHECK_REPLY(tKept, 200, "{\"kept\":[{\"id\":1,\"text\":\"Bram, for Maira’s guest in Diablo II.");
                CHECK(Has(tKept.sBody, "\"problem\":\"Your phone may also keep"));
                if (strcmp(szFolder, "data/Mods") == 0) {  // its saves are fine, the mod itself can't be seen
                    CHECK_REPLY(t.Send("/api/aside?k=2&r=1"), 409, "\"error\":\"unfinished\"");
                } else {
                    CHECK(!Has(tKept.sBody, "of Other game") && !Has(tKept.sBody, "of other"));
                }
                CHECK_REPLY(t.Send("/api/restore?r=0", sZip), 200, sUnread);
                CHECK_REPLY(t.Upload("Maira", Host(9), false), 409, "{\"error\":\"exists\",\"text\":\"" + sUnread);
                CHECK_REPLY(t.Send("/api/aside?k=1&r=0"), 200, sUnread);
                CHECK(Has(NewerElsewhereText({Path("data"), g_sRoot}, "", "Maira"), sUnread));
                CHECK_REPLY(t.Upload("Maira", Host(9), true), 200, "\"saved\"");
                CHECK_REPLY(t.Send("/api/restore?r=1", sZip), 200, "are back.");
                CHECK(Get("Save/Maira.d2s") == Host(0));
                CHECK_REPLY(t.Send("/api/aside?k=1&r=1"), 200, "are back.");
                CHECK(Get("Save/Maira.d2s") == Host(5));
                CHECK_REPLY(t.Send("/api/aside/delete?k=1"), 200, "{}");
                CHECK_REPLY(t.Send("/api/kept/delete?k=1"), 200, "{}");
                CHECK_REPLY(t.Send("/api/kept/delete?k=1"), 404, "gone");
                CHECK(Get(kFrame).empty());
                CHECK(chmod(Path(szFolder).c_str(), 0755) == 0);
                const Reply tAll = t.Get("/api/kept");
                CHECK(!Has(tAll.sBody, "Bram, for") && !Has(tAll.sBody, "Maira and the shared stash") && Has(tAll.sBody, "Maira of Other game, from"));
            });
        }
    }
    // A guest's save of the broken game itself: neither listed nor deleted, and its file is not touched.
    for (const bool bUnseen : {false, true}) {  // with both of the mods' folders gone, nothing tells that there is such a mod
        const char* const szFolder = bUnseen ? "Mods" : "Mods/other/Save";
        NewPhone();
        PutMaira();
        InstallMod("other", std::string(64, 'a'));
        const std::string sFrame = "private/WifiFrame-other.d2pframe";
        Put(sFrame, FrameOf({GuestSave(1, "Bram", 0)}, "other"));
        On([&] {
            Page t;
            CHECK_REPLY(t.Get("/api/kept"), 200, "Bram, for Maira’s guest in Other game.");
            const Bytes aBefore = Get(sFrame);
            CHECK(chmod(Path(szFolder).c_str(), 0) == 0 && (!bUnseen || chmod(Path("data/Mods").c_str(), 0) == 0));
            CHECK_REPLY(t.Get("/api/kept"), 200, "{\"kept\":[],\"aside\":[],\"problem\":\"Your phone may also keep");
            CHECK_REPLY(t.Send("/api/kept/delete?k=1"), 409, "\"error\":\"unfinished\"");
            CHECK(Get(sFrame) == aBefore);
            CHECK(chmod(Path(szFolder).c_str(), 0755) == 0 && chmod(Path("data/Mods").c_str(), 0755) == 0);
            CHECK_REPLY(t.Send("/api/kept/delete?k=1"), 200, "{}");
        });
    }
    // Its own folder, or a game that runs beside a broken one: nothing.
    NewPhone();
    PutMaira();
    InstallMod("other", std::string(64, 'a'));
    InstallMod("second", std::string(64, 'b'));
    On([] {
        OtherProcess tGame([](auto fnWait) {
            const StashFile::Lock tLock(Path("Mods/second/Save"), "second");
            CHECK(tLock.IsHeld());
            fnWait();
        });
        Page t;
        const std::string sZip = t.Get("/api/backup").sBody;
        CHECK(chmod(Path("Mods/other/Save").c_str(), 0) == 0);
        CHECK_REPLY(t.Send("/api/restore?r=1", sZip), 409, "The game is still open.");
        CHECK_REPLY(t.Upload("Maira", Host(9), false), 409, "The game is still open.");
        tGame.Close();
        CHECK(chmod(Path("Save").c_str(), 0) == 0);
        CHECK_REPLY(t.Send("/api/restore?r=1", sZip), 409, "\"error\":\"unfinished\"");
        CHECK(chmod(Path("Save").c_str(), 0755) == 0 && chmod(Path("Mods/other/Save").c_str(), 0755) == 0);
        CHECK(Get("Save/Maira.d2s") == Host(0));
    });
}

// A kept save says whose game it needs, and what only answers a guest is no save.
void TestWords() {
    NewPhone();
    PutMaira();
    InstallMod("other", std::string(64, 'a'));
    FrameFile::Frame tFrame;
    tFrame.aKept = {GuestSave(1, "Bram", 0)};
    Bytes aFile;
    CHECK(FrameFile::Build(tFrame, "other", &aFile));
    Put("private/WifiFrame-other.d2pframe", aFile);
    On([] {
        Page t;
        CHECK_REPLY(t.Get("/api/kept"), 200, "Bram, for Maira’s guest in Other game. Less than an hour old.");
    });
    CHECK(Has(kPage, "game or mod") && !Has(kPage, "your next Wi-Fi game."));
    CHECK(Has(kPage, "done.answer.delete"));
    for (const int nError : {EWOULDBLOCK, EACCES}) {
        CHECK(Has(KeptUnknownText(nError), "may also keep"));
    }
}

// A mod starts after the page has listed a guest's save of Diablo II: no delete until it ends.
void TestStarts() {
    NewPhone();
    PutMaira();
    InstallMod("other", std::string(64, 'a'));
    Put(kFrame, FrameOf({GuestSave(1, "Bram", 0)}));
    On([] {
        int aGo[2], aDone[2];
        CHECK(pipe(aGo) == 0 && pipe(aDone) == 0);
        fflush(nullptr);
        const pid_t nPid = fork();  // before the page has threads
        char c = 0;
        if (!nPid) {
            close(aGo[1]);
            (void)!read(aGo[0], &c, 1);
            const StashFile::Lock tLock(Path("Mods/other/Save"), "other");
            (void)!write(aDone[1], "x", 1);
            (void)!read(aGo[0], &c, 1);
            _exit(tLock.IsHeld() ? 0 : 1);
        }
        close(aGo[0]);
        Page t;
        CHECK(IdIn(t.Get("/api/kept").sBody, "kept") == "1");
        CHECK(write(aGo[1], "x", 1) == 1 && read(aDone[0], &c, 1) == 1);
        const Bytes aBefore = Get(kFrame);
        CHECK_REPLY(t.Send("/api/kept/delete?k=1"), 409, "The game is still open.");
        CHECK(Get(kFrame) == aBefore);
        close(aGo[1]);
        int nStatus = 0;
        waitpid(nPid, &nStatus, 0);
        CHECK(WIFEXITED(nStatus) && WEXITSTATUS(nStatus) == 0);
        CHECK_REPLY(t.Send("/api/kept/delete?k=1"), 200, "{}");
    });
}

void TestPage() {
    for (const char* sz : {"id=\"kept\"", "\"/api/kept\"", "\"/api/kept/delete\"", "\"/api/aside/delete\"", "\"/api/aside?k=\"", "ask(name, body, game, answer.text)"}) {
        CHECK(Has(kPage, sz));
    }
}

}  // namespace

int main(int argc, char** argv) {
    const struct {
        const char* szName;
        void (*pfn)();
    } aTests[] = {{"hosting", TestHosting}, {"guest", TestGuest}, {"again", TestJoinAgain}, {"busy", TestBusy}, {"kept", TestKept}, {"frame", TestFrameFirst}, {"spelling", TestSpelling},
                  {"aside", TestAside}, {"notes", TestNotes}, {"other", TestOtherGame}, {"unread", TestUnread}, {"broken", TestBroken}, {"words", TestWords}, {"starts", TestStarts}, {"page", TestPage}};
    MakeWorld("phone_setup_wifi_test");
    MakeTables();
    for (const auto& t : aTests) {
        if (argc < 2 || std::any_of(argv + 1, argv + argc, [&](const char* sz) { return strcmp(sz, t.szName) == 0; })) {
            t.pfn();
        }
    }
    return EndWorld();
}

#else
int main() { return 0; }
#endif
