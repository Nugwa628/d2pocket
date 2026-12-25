// PhoneSetup: gets the game files from the player's PC onto the phone, over the local network, before
// the game runs. The phone shows an address and a PIN; the PC's browser opens the address, and the page it
// gets (PhoneSetupPage.cpp) sends the .mpq files, and characters both ways. PhoneSetupFolder.h gets them
// from a folder on the phone instead.
//
// Portable C++ and POSIX sockets: no SDL, no game header, no platform call. A platform adds only the screen
// that draws Status (Android: SetupActivity.java through PhoneSetupJni.cpp).
//
//   PhoneSetupFiles.cpp   the list of names, the archive check, part files
//   PhoneSetupServer.cpp  the HTTP server, the PIN and the token, the state
//   PhoneSetupServerMods.cpp  what the server says and takes for mods
//   PhoneSetupSaves.cpp   the characters: list, backup, import
//   PhoneSetupPage.cpp    the page
//   PhoneSetupWords.cpp   the words that both ways share
//   PhoneSetupFolder.cpp  the copy from a folder on the phone
//   ModLibrary.cpp        the mods on the phone (ModLibrary.h)
//
// ---- The protocol ----
// HTTP/1.1, Content-Length bodies only. Every answer except the page and the backup is JSON; an error is
// {"error":"<word>", ...}. Every request but GET / and POST /api/pin carries the token in the header
// X-D2P-Token: another site's page cannot send that header without a preflight, which is never answered.
//
// GET  /            the page
// POST /api/pin     body: the six digits. 200 {"token":"..."}; 403 {"error":"pin","wait":<ms until the next
//                   try>}; 429 {"error":"wait","wait":<ms>} for a try that came too early and was not looked at.
//                   429 {"error":"locked"}: too many wrong ones; no PIN is taken any more, only the session goes on.
//                   A right PIN ends the session before it, whose requests then get 401.
// (any)             401 {"error":"token"}: ask for the PIN again.
// GET  /api/status  200 {"state":"waiting|copying|missing|ready|nospace|badfile|foreignpatch",
//                        "title":"","text":"","note":"",          what the phone shows
//                        "files":[{"name":"d2data","label":"Game data","optional":false,"have":true,"size":n}],
//                        "current":"d2music","done":6,"count":9,"bytes":n,"totalBytes":n,
//                        "missing":["d2exp"],"bad":["d2sfx"]}
// POST /api/begin   What the page is about to send, a line each: "<name> <size> <modified, ms>\n". Names are
//                   the short ones of kFiles. An empty body says that the folder held none of them.
//                   200 {"files":[{"name":"d2data","skip":true},
//                                 {"name":"d2exp","skip":false,"offset":n,"tail":t,"crc":c}]}
//                   skip: the phone has this file, whole and of this size. offset: where to go on. crc is the
//                   CRC-32 (zlib's) of the t bytes before offset; when the page's own file differs there it
//                   starts again at 0. 507 {"error":"space","need":n,"free":n}. 400 {"error":"request"}.
//                   A patch_d2 that is not the original of 1.14d: {"name":"patch_d2","skip":true,"foreign":true} when
//                   the player has to say yes to it first, or "kept":true when the phone has the original and keeps it.
// POST /api/chunk?f=<name>&o=<offset>
//                   Body: 1 to kMaxChunk bytes of the file from offset, which is where the part file ends, or 0 to
//                   start again. 200 {"offset":n,"done":false}; done: that was the end, and the file is checked and
//                   in place. 409 {"error":"offset","offset":n}: go on from there. 409 {"error":"cancelled"}: Cancel
//                   on the phone; POST /api/begin starts again. 422 {"error":"bad"}: not a whole archive; nothing is
//                   kept, go on with the next file. 507 {"error":"space",...}. 409 {"error":"foreign"}: all of the
//                   patch came, and it is not the original; go on with the next file and ask the player at the end.
//                   When the connection breaks in a body, what came in counts: begin says how far it got.
// GET  /api/characters        200 {"characters":[{"name":"","class":"","level":n,"hardcore":false,"modified":ms}]}
// GET  /api/backup            200 application/zip: every character's files, stored without compression
// POST /api/character?n=<name>&r=<0|1>
//                   Body: a line "<type> <size>\n" for each file ("d2s 1234"), an empty line, then the files' bytes
//                   in that order; one of them is the d2s. 200 {"saved":"<name>","kept":true}; kept: the old
//                   character was moved to the backup folder. 409 {"error":"exists"} when r is 0 and there is one.
//                   422 {"error":"badsave"}. 507 {"error":"space"}.
//
// ---- The protocol for mods ----
// GET  /api/status  has also "task":"game|mod", the states "modwaiting|modcopying|modfound|modwindows|modnotyet|modnone",
//                   and "games":[{"id":"","name":"Diablo II","characters":5,"patch":""},
//                                {"id":"median-xl-2012","name":"Median XL 2012","characters":2,"patch":"<PatchSha>"}]
//                   with Diablo II first, and of the mods those that are installed. characters counts the .d2s files.
// POST /api/task?t=mod|game  200 {"task":"mod"}. Ends what was asked or said before, as Cancel does; what came in stays.
//                   409 {"error":"busy"} while a file is being written. The task that is set already: 200, and no change.
// POST /api/mod/begin  Only in the task mod, else 409 {"error":"task"}. At most kMaxModList bytes, else 413
//                   {"error":"toomany"} (kTooManyFiles). Lines, each ending in \n, in this order:
//                     <path>\t<size>\t<modified, ms>    each .mpq, .dll, .exe, .zip and D2SE_SETUP.ini; ModFile::sPath
//                     <path of a loose data folder>/\t0\t0
//                     =<path>                           a file from the list that was found the same, in any round so far
//                     !<path>                           one that was compared and is not the same, or could not be read
//                   then, when the text of a D2SE_SETUP.ini was asked for: an empty line, its <path>, and its bytes. A
//                   text that does not fit into kMaxModList with the rest is left out, as one that can't be read.
//                   200, one of:
//                   {"ini":"<path>"}  send the same again with the text of this one; nothing after its path when it
//                     can't be read
//                   {"compare":[{"path":"","tail":n,"crc":c}]}  send the same again with "=<path>" for each file whose
//                     last tail bytes have this CRC-32, and "!<path>" for each of the others
//                   {"state":"modcopying|modfound|modwindows|modnotyet|modnone","title":"","text":"","note":"",
//                    "files":[{"path":"","name":"patch_d2","skip":false,"offset":n,"tail":t,"crc":c}]}
//                     files only with modcopying and modfound; skip, offset, tail and crc as in /api/begin.
//                   507 {"error":"space","need":n,"free":n}. 400 {"error":"request"}.
// POST /api/mod/chunk?f=<name>&o=<offset>  As /api/chunk, without "foreign"; f is a name of kFiles. 409 {"error":"task"}.
//                   After the last file the state is modfound, or modnone when nothing is left of the mod.
// GET  /api/characters, GET /api/backup, POST /api/character  take g=<id>, after the other parameters; none means Diablo
//                   II. 404 {"error":"game"}: there is no such mod installed. The list has also "files":n, the number of
//                   .d2s files, known or not. A backup's file name begins with the game's name.
//                   409 {"error":"playfirst"} for a character: the mod's limits are not known yet (kPlayModFirst).
//
// ---- The protocol for the shared stash ---- (g=<id> as above)
// GET  /api/characters  has also, only when there is something to say: "stash":true, there is a shared stash;
//                   "problem":"<text>": a last save or a restore can't be finished now, and only the list works, and the
//                   backup of one character of the other kind; and for a character "note":"<text>".
// GET  /api/characters  500 {"error":"read"}: the folder can't be read.
// GET  /api/backup  409 {"error":"unfinished","text":""} while there is a problem, "twice" for two characters whose names
//                   differ only in upper and lower case. X-D2P-Stash: damaged when the stash in it is.
// GET  /api/backup?n=<name>  One listed character's files. 409 "unfinished" while its own kind has a problem, but not while
//                   the game is open. 404 {"error":"character"}.
// POST /api/character  409 {"error":"unfinished","text":""} as well.
// POST /api/restore?r=<0|1>  The body is a zip from /api/backup. r=0 changes nothing: 200 {"whole":"","only":"","notes":[""]},
//                   the texts for the question, or {"nothing":true} when only its characters matter. r=1 restores all of
//                   it: 200 {"text":""}. 422 {"error":"backup","text":"","characters":true}: not as a whole; characters: its
//                   characters can still go in one by one. 409 "unfinished" and "playfirst", 507 "space", 500 "write" or "read", with a "text": nothing was changed.
//
// ---- The protocol for saves of Wi-Fi games ---- (only with D2_WIFI_PLAY; for all games at once)
// While a game runs, its characters can't be changed, and nothing of any game be restored or deleted: 409 "unfinished" with
// its "text". Lists and single downloads work. A folder of another game that can't be opened keeps away only what
// belongs to that game.
// GET  /api/kept    200 {"kept":[{"id":n,"text":"","ask":""}],"aside":[{"id":n,"text":"","restore":"","ask":""}],
//                   "copies":[{"id":n,"text":"","restore":"","file":""}],"problem":""}.
//                   copies: of the player's own from before Wi-Fi games, the newest first. One without "restore" is damaged.
//                   kept: saves for guests; aside: the host's own that were not used, and damaged files, which have no "restore".
//                   problem: only if something can't be read; the lists have the rest. ask: the question before deleting.
//                   An id is good until the server ends.
// POST /api/kept/delete?k=<id>, POST /api/aside/delete?k=<id>  200 {}. 404 {"error":"gone","text":""}. 500 "write".
// POST /api/aside?k=<id>&r=<0|1>  As /api/restore: r=0 changes nothing, 200 {"notes":[""]}; r=1 restores, 200 {"text":"",
//                   "delete":""}: delete, if any, is the question whether the pair is to go now.
// POST /api/copy?k=<id>&r=<0|1>  As /api/aside, without "delete". GET /api/copy/file?k=<id>  It as a zip of /api/backup.
// POST /api/character  409 {"error":"exists","text":""}: text, if any, says that another phone may keep a newer one.
// Every string from the disk goes out as JSON, and no path from a request is ever used on the phone.
#pragma once

#include <stdint.h>

#include <array>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

namespace StashFile {
class Lock;
}

namespace PhoneSetup {

// ---- the files (PhoneSetupFiles.cpp) ----

struct FileInfo {
    const char* szName;    // in requests: "d2data"
    const char* szFile;    // on the phone: "d2data.mpq". The only names ever opened, never one from a request.
    const char* szLabel;   // for the player: "Game data"
    bool bOptional;        // the videos: the game runs without them
};
constexpr int kFileCount = 11;
extern const FileInfo kFiles[kFileCount];
constexpr int64_t kMaxFileSize = 1LL << 30;
constexpr int64_t kMaxChunk = 8LL << 20;
// The part file is szFile + kPartSuffix, beside it. Nothing takes that for the archive.
extern const char* const kPartSuffix;

// The index in kFiles for a name in a request ("d2data", any case); -1 for anything else.
int FindFile(const std::string& sName);

enum class FileState { Missing, Damaged, Whole };
// A whole archive has an MPQ header, is at least as long as the header says, and its hash and block tables lie
// inside it. pnSize, when given, gets the file's size.
FileState CheckArchive(const std::string& sPath, int64_t* pnSize = nullptr);
// kFiles[nFile] in the folder, under any spelling of its case.
FileState CheckFile(const std::string& sDataDir, int nFile, int64_t* pnSize = nullptr);
// Whether the folder holds every file the game needs, whole: the game can start.
bool HasAllFiles(const std::string& sDataDir);

// ---- the characters (PhoneSetupSaves.cpp) ----

struct Character {
    std::string sName;
    std::string sClass;    // "Sorceress"
    int nLevel = 0;
    bool bHardcore = false;
    int64_t nModifiedMs = 0;
    int64_t nSize = 0;     // of the .d2s
};
struct SaveFile {
    std::string sType;     // "d2s", "key", "map", "ma0" to "ma3"
    std::string sData;
};
constexpr int64_t kMaxCharacterBody = 1LL << 20;
constexpr int64_t kMaxBackup = 64LL << 20;  // the largest zip that is made or taken

// What the game at hand has in its tables. The game stops with an error at a save that goes beyond them, so the importer
// refuses it first. These are Diablo II 1.14d's; a mod's come from LimitsOf (ModLibrary.h).
struct SaveLimits {
    uint32_t nSkillCount = 357;                              // the rows of skills.txt
    std::array<uint32_t, 4> aMapCells = {{1499, 40, 4, 6}};  // the pictures in MaxiMap, Act2Map, Act4Map and ExTnMap
    int nMaxLevel = 99;
    uint32_t nClassSkills = 30;  // the most skills that one class has; the save's byte 0x2A
};

// "d2pocket.txt" in a backup: which game it is from. The last entry of the zip, UTF-8 lines ending in \n:
//   App=<kBackupApp, or the id of the app that made it>
//   Game=<name for the player>
//   PatchSha=<64 small hex digits; empty for Diablo II>
//   Id=<the mod's id on that phone; empty for Diablo II>
//   StashSoftcore=<none|file>, StashHardcore=<none|file>            whether there was a shared stash; not for a single character
//   Characters=<number of .d2s files in the zip>
//   File=<name in the zip> <size> <CRC-32, 8 small hex digits>      for each other entry
// A reader skips lines that it does not know.
struct BackupLabel {
    std::string sApp;
    std::string sGame;
    std::string sPatchSha;
    std::string sId;
};
constexpr const char* kBackupLabelFile = "d2pocket.txt";
constexpr const char* kBackupApp = "com.d2pocket.app";

enum class ImportResult { Saved, SavedAndKept, Exists, BadSave, NoSpace, Failed };

// Letters, digits, - and _, at most 15, a letter or digit first: every name the game makes, and safe in a path.
bool IsCharacterName(const std::string& sName);
// The characters that the game with these limits can open; one it can't is left out.
// *pbRead: false when the folder can't be read; the empty list then says nothing.
std::vector<Character> ListCharacters(const std::string& sSaveDir, const SaveLimits& tLimits = SaveLimits(), bool* pbRead = nullptr);
// All the characters' files as one zip, also of those that ListCharacters leaves out, and the shared stashes as they are, also
// damaged ones. False when they can't be read or come to more than nMaxBytes. ptLabel: goes in as kBackupLabelFile and counts
// too; without one the zip has no label. sOnly: this character alone, without a stash. The caller has the folder open
// (OpenSaves in PhoneSetupInternal.h) and whole; for a single character its own kind is enough. *pasTwice: two characters whose
// names differ only in upper and lower case; no backup can hold both, so there is none. nAsOf: the day that the files are of, when it isn't now.
bool MakeBackup(const std::string& sSaveDir, int64_t nMaxBytes, std::string* psZip, const BackupLabel* ptLabel = nullptr,
                const std::string& sOnly = "", std::vector<std::string>* pasTwice = nullptr, time_t nAsOf = 0);
// Puts a character in the save folder. One that is there already is left alone unless bReplace; then all its
// files go to a new folder under sBackupDir first. BadSave for one that goes beyond the limits. With a mod's folders its
// own limits and its id have to be given: the defaults are Diablo II's. Failed when it is not clear which one it replaces. Finishes first what was cut off (OpenSaves); while
// that can't be done for its kind, it is NoSpace or Failed.
ImportResult ImportCharacter(const std::string& sSaveDir, const std::string& sBackupDir, const std::string& sName,
                             const std::vector<SaveFile>& aFiles, bool bReplace,
                             const SaveLimits& tLimits = SaveLimits(), const std::string& sGame = "");

// ---- a restore under way (PhoneSetupSaves.cpp) ----

struct RestoreFinish {
    enum class Is : uint8_t {
        Nothing,   // there was no restore under way
        Finished,  // there was one, and all its files are in place now. Nothing to tell
        NotNow,    // it can't be finished now; nothing is lost, and the next call goes on. nError says why
        SetAside,  // it can never be finished, so the files are as before it, but for one that was changed since, and the new ones
                   // were put aside. Given once, by the call that did it: show kRestoreSetAside, then ForgetSetAside. Without
                   // that the setup tells it at its next start
    };
    Is eIs = Is::Nothing;
    int nError = 0;
    // False: no character of this game, of neither kind, may be loaded, made, converted or deleted. The list still shows them.
    bool MayLoad() const { return eIs != Is::NotNow; }
};
// Finishes a restore of characters and shared stash that was cut off. tLock: of the game's Save folder; one that is not held
// changes nothing and gives NotNow with its Error(). Call it each time before StashFile::Recover, and not Recover after NotNow:
// the files are of two days until it is done. May be called at any time and as often as wanted.
RestoreFinish FinishRestore(const StashFile::Lock& tLock);
extern const char* const kRestoreSetAside;  // the words for SetAside
// The player has seen them. False when that could not be written: then they are told again.
bool ForgetSetAside(const StashFile::Lock& tLock);

// ---- the page (PhoneSetupPage.cpp) ----

// The whole page. "@NONCE@" in it stands for the nonce of the answer's Content-Security-Policy.
extern const char* const kPage;

// ---- the server (PhoneSetupServer.cpp) ----

// What the files that come in are for: the originals, or a mod (ModLibrary.h).
enum class Task { Game, AddMod };

enum class State {
    Stopped,     // not started, or stopped in the background: Start again
    NoNetwork,   // no Wi-Fi (or hotspot) address to listen on; goes on by itself when there is one
    Waiting,     // address and PIN
    Copying,
    Missing,     // the PC's folder lacked something
    NoSpace,
    BadFile,
    Ready,       // everything came
    Locked,      // too many wrong PINs: nothing listens until the next Start
    ForeignPatch,  // the PC's Patch_D2.mpq is not the original; the player answers on the PC
    // Only in Task::AddMod, which has Copying's, Missing's and Ready's place taken by these; NoSpace and BadFile stay.
    ModWaiting,  // address and PIN, and what to send
    ModCopying,
    ModFound,    // all of it is in .new; the phone asks for the name (LookAtIncoming)
    ModWindows,  // it needs a program of its own
    ModNotYet,   // a kind that is not supported yet
    ModNone,     // no mod in what was sent
};

// The words for a state; empty where the screen has none.
struct Words {
    std::string sTitle;
    std::string sText;
    std::string sNote;          // the smaller line under it
    std::string sCurrent;       // while copying: "Music"
    std::string sProgress;      // while copying: "0.9 of 1.5 GB"
};

struct Status : Words {
    State eState = State::Stopped;
    Task eTask = Task::Game;
    bool bHaveAll = false;      // the game can start
    std::string aSteps[3];      // Waiting
    std::string sAddress;       // "<address>:8080"
    std::string sPin;           // "482915"; empty when no PIN is taken any more
    int nDone = 0;              // Copying: "6 of 9 files"
    int nCount = 0;
    int64_t nBytes = 0;
    int64_t nTotalBytes = 0;
};

struct Config {
    std::string sDataDir;       // the .mpq files
    std::string sSaveDir;       // the game's save folder
    std::string sBackupDir;     // replaced characters
    // The app's own "Diablo II" folder, with the mods' other halves (ModPlace). Empty: there are no mods, and AddMod
    // can't be the task.
    std::string sSharedDir;
    Task eTask = Task::Game;    // the first one; Server::SetTask changes it
    // For tests. Empty: the local network's address, looked up again as networks come and go.
    std::string sAddress;
    int nPort = 8080;           // the next free one of ten; 0 for any
    std::function<int64_t()> pfnNowMs;                            // a clock that runs while the phone sleeps
    std::function<int64_t(const std::string&)> pfnFreeBytes;      // the space left at a path
};

// All calls are safe from any thread; the server has one of its own. Start and Stop wait for each other and for the
// server's thread, the others never do. What is asked for while no server runs is forgotten.
class Server {
public:
    Server();
    ~Server();              // stops
    bool Start(const Config& tConfig);      // a new PIN each time
    void AskToStop();                       // returns at once; Stop or Start waits for the end of it
    void Stop();                            // returns once nothing listens
    // Out of the foreground the server stops: at once, or a minute later while files are coming in.
    void SetForeground(bool bForeground);
    // From Copying to Waiting and from ModCopying to ModWaiting; what came in stays, to go on from.
    void Cancel();
    // From Missing, NoSpace, BadFile, ForeignPatch or Ready to Waiting; in the task mod from ModWindows, ModNotYet,
    // ModNone, NoSpace or BadFile to ModWaiting.
    void SendAgain();
    // The phone's change of task, with the PIN and the session as they are; the page's is POST /api/task. Returns at
    // once, and GetStatus says when it is done. It does nothing while a file is being written, or for the task that is
    // set already. AddMod goes to ModWaiting, or to ModFound when that is what .new is; Game goes to Waiting.
    void SetTask(Task eTask);
    Status GetStatus();

private:
    struct Impl;
    std::shared_ptr<Impl> Get();

    std::mutex m_tStartStop;        // held for all of Start and Stop
    std::mutex m_tLock;             // m_pImpl, for a moment
    std::shared_ptr<Impl> m_pImpl;  // whoever uses it holds on to it: Start puts a new one here
};

}  // namespace PhoneSetup
