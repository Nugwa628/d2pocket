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
//   PhoneSetupSaves.cpp   the characters: list, backup, import
//   PhoneSetupPage.cpp    the page
//   PhoneSetupWords.cpp   the words that both ways share
//   PhoneSetupFolder.cpp  the copy from a folder on the phone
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
// POST /api/begin?m=1  The same list once more: the player said yes to the patch that was asked about.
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
#pragma once

#include <stdint.h>

#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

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
};
struct SaveFile {
    std::string sType;     // "d2s", "key", "map", "ma0" to "ma3"
    std::string sData;
};
constexpr int64_t kMaxCharacterBody = 1LL << 20;

enum class ImportResult { Saved, SavedAndKept, Exists, BadSave, NoSpace, Failed };

// Letters, digits, - and _, at most 15, a letter or digit first: every name the game makes, and safe in a path.
bool IsCharacterName(const std::string& sName);
std::vector<Character> ListCharacters(const std::string& sSaveDir);
// All the characters' files as one zip. False when they can't be read or come to more than nMaxBytes.
bool MakeBackup(const std::string& sSaveDir, int64_t nMaxBytes, std::string* psZip);
// Puts a character in the save folder. One that is there already is left alone unless bReplace; then all its
// files go to a new folder under sBackupDir first.
ImportResult ImportCharacter(const std::string& sSaveDir, const std::string& sBackupDir, const std::string& sName,
                             const std::vector<SaveFile>& aFiles, bool bReplace);

// ---- the page (PhoneSetupPage.cpp) ----

// The whole page. "@NONCE@" in it stands for the nonce of the answer's Content-Security-Policy.
extern const char* const kPage;

// ---- the server (PhoneSetupServer.cpp) ----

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
    void Cancel();          // from Copying to Waiting; what came in stays, to go on from
    void SendAgain();       // from Missing, NoSpace, BadFile, ForeignPatch or Ready to Waiting
    Status GetStatus();

private:
    struct Impl;
    std::shared_ptr<Impl> Get();

    std::mutex m_tStartStop;        // held for all of Start and Stop
    std::mutex m_tLock;             // m_pImpl, for a moment
    std::shared_ptr<Impl> m_pImpl;  // whoever uses it holds on to it: Start puts a new one here
};

}  // namespace PhoneSetup
