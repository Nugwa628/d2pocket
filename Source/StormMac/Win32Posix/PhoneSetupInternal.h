// What the units of PhoneSetup share with each other and with their tests; PhoneSetup.h has the rest.
#pragma once

#include "Source/StormMac/Win32Posix/ModLibrary.h"
#include "Source/StormMac/Win32Posix/PhoneSetup.h"
#include "Source/StormMac/Win32Posix/StashFile.h"

#include <stddef.h>

#include <array>
#include <map>
#include <memory>
#include <mutex>
#include <utility>

namespace PhoneSetup {

constexpr int64_t kSpareSpace = 200000000;  // to be left when all is there
constexpr int64_t kLeastSpace = 20000000;   // something else is filling the phone: stop before it is full
constexpr int64_t kQuietMs = 10000;         // no file is coming in any more

// ---- small helpers (PhoneSetupFiles.cpp) ----

// A clock that runs while the phone sleeps.
int64_t ClockMs();
// -1 when the system does not say; then a write that fails has to tell.
int64_t FreeBytes(const std::string& sPath);
// All nSize bytes. False at the end of the file, with errno 0, or on an error.
bool ReadAt(int nFd, int64_t nOffset, void* pData, size_t nSize);

// The folder copy holds this for each step that writes; whoever has ended it takes it once, to wait for the last one.
// It is held for everything that ModLibrary.h marks WRITES too. Never taken twice by one thread.
extern std::mutex g_tDataFolder;
// Whether nFd is one of the folder's own files, under any name.
bool IsInFolder(const std::string& sDataDir, int nFd);

// ---- the patch (PhoneSetupFiles.cpp) ----
// Patch_D2.mpq as Diablo II 1.14d has it is the original; a mod's, or an older one, is foreign. The player may take a
// foreign one, but it never replaces the original on the phone.

using Sha256 = std::array<uint8_t, 32>;
class Sha256Sum {
public:
    void Add(const void* pData, size_t nSize);
    Sha256 End();

private:
    void Block(const uint8_t* p);

    uint32_t m_aState[8] = {0x6A09E667, 0xBB67AE85, 0x3C6EF372, 0xA54FF53A,
                            0x510E527F, 0x9B05688C, 0x1F83D9AB, 0x5BE0CD19};
    uint8_t m_aRest[64] = {};
    uint64_t m_nSize = 0;
};

struct PatchId {
    int64_t nSize;
    Sha256 aHash;
};
// The tests put a small stand-in here.
extern PatchId g_tOriginalPatch;
extern const int kPatchFile;  // its index in kFiles

enum class PatchKind { Original, Foreign };
PatchKind KindOfPatch(const std::string& sPath);
// Whether the folder has the original, whole, under any spelling.
bool HasOriginalPatch(const std::string& sDataDir);

enum class PatchChoice {
    Same,     // it is here
    Copy,
    Keep,     // the phone's original stays, and this one is left out
    Ask,      // only with the player's yes
};
// The phone's own patch. Where there are two spellings of the name, the game opens only one of them.
struct PatchHere {
    bool bWhole = false;     // the one the game opens
    int64_t nSize = 0;       // of that one
    bool bInUse = false;     // that one is the original
    bool bOriginal = false;  // the original is there, under any spelling
};
PatchHere LookAtPatch(const std::string& sDataDir);
// What to do about a patch of nSize.
PatchChoice ChoosePatch(int64_t nSize, bool bYes, const PatchHere& tHere);

// ---- part files (PhoneSetupFiles.cpp) ----
// "d2data.mpq.part" is as much of the file as came in; "d2data.mpq.part.info" beside it holds the size and the
// modification time the file has on the PC, so that only the same file is gone on with, and how much of the part is
// known to be on the disk: after a power loss, what comes behind that can be anything.

struct Part {
    int64_t nSize = 0;
    int64_t nModifiedMs = 0;
    int64_t nSynced = 0;
    int64_t nHave = 0;
};
// False when there is none to go on with.
bool FindPart(const std::string& sDataDir, int nFile, Part* ptPart);
void DropPart(const std::string& sDataDir, int nFile);
// The file itself, where FinishPart put it.
void DropWhole(const std::string& sDataDir, int nFile);
// The CRC-32 of the last bytes before nOffset, at most kMaxTail of them; false when they can't be read.
constexpr int kMaxTail = 65536;
bool PartTail(const std::string& sDataDir, int nFile, int64_t nOffset, int* pnTail, uint32_t* pnCrc);
uint32_t Crc32(uint32_t nCrc, const void* pData, size_t nSize);
// The same of the end of a whole archive: kFiles[nFile] in the folder, under any spelling, with its size. False when it
// is missing or damaged, or can't be read.
bool ArchiveTail(const std::string& sDataDir, int nFile, int64_t* pnSize, int* pnTail, uint32_t* pnCrc);

// NotMoved: the part is whole and on the disk, but could not take the file's place. It is kept.
// Ask: the same for a patch that is not the original. Left: such a one was removed, as the original is here.
enum class PartResult { Ok, Damaged, Full, Failed, NotMoved, Ask, Left };
// Checks a part that is complete and puts it in place of the file. One that is damaged or can't be synced is removed.
// bForeignToo: the player said yes to a patch that is not the original.
PartResult FinishPart(const std::string& sDataDir, int nFile, bool bForeignToo = false);
// Once before anything goes on with it: cuts the part back to what was synced, finishes one that is complete, and
// removes one that nobody will go on with. bForeignToo as in FinishPart: always for a mod's own folder (IncomingDir), as
// there a finished patch would otherwise stay a part after a crash; never for the originals.
void TidyPart(const std::string& sDataDir, int nFile, bool bForeignToo = false);

// What there is to do about a file of this size and time.
struct FilePlan {
    enum class Do {
        Skip,     // it is here
        Bad,      // no archive has such a size
        Unsaved,  // all of it came, but it could not be put in place
        Copy,     // from nOffset on
        Ask,      // a patch that is not the original: only with the player's yes
        Keep,     // such a one, and the phone keeps its original
    };
    Do eDo = Do::Copy;
    int64_t nOffset = 0;
    // The CRC-32 of the nTail bytes before nOffset: where the source differs there, start again at 0.
    int nTail = 0;
    uint32_t nCrc = 0;
};
// Drops a part that is of no use, and puts one that is complete in place. Of a patch that turned out not to be the
// original, nothing is used without the yes: the file on the other side can be another one by now, or have been
// misread. An original that the game does not open for its spelling is put where it does.
FilePlan PlanFile(const std::string& sDataDir, int nFile, int64_t nSize, int64_t nModifiedMs, bool bForeignToo = false);

class PartWriter {
public:
    PartWriter() = default;
    PartWriter(const PartWriter&) = delete;
    PartWriter& operator=(const PartWriter&) = delete;
    ~PartWriter() { Close(); }
    // Opens the part file to go on at nOffset; what it has after that is dropped.
    PartResult Open(const std::string& sDataDir, int nFile, int64_t nSize, int64_t nModifiedMs, int64_t nOffset);
    PartResult Write(const char* pData, size_t nSize);
    // Puts what was written on the disk and notes how far that is. Where the disk refuses, the part is cut back.
    PartResult Sync();
    void Close();
    bool IsOpen() const { return m_nFd >= 0; }
    int64_t Offset() const { return m_nOffset; }

private:
    int m_nFd = -1;
    std::string m_sDataDir;
    int m_nFile = -1;
    Part m_tPart;
    int64_t m_nOffset = 0;
};

// ---- the Save folder (PhoneSetupSaves.cpp) ----

// The Save folder of one game, for as long as this lives, with what was cut off finished first: a restore, then the last save of
// each kind. Whatever lists, copies or changes characters in the setup makes one; one inside another of the same thread is fine,
// other threads wait. Take g_tDataFolder before it, never after. A folder that is not there is whole and empty; only bMake makes it.
class OpenSaves {
public:
    OpenSaves(const std::string& sSaveDir, const std::string& sGame, bool bMake = false);
    // False: a restore or a last save can't be finished now, so the files may be of two states.
    bool IsWhole() const { return m_abWhole[0] && m_abWhole[1]; }
    bool IsWhole(StashFile::Kind eKind) const { return m_abWhole[static_cast<int>(eKind)]; }
    bool IsTooNew() const { return m_bTooNew; }  // why not whole: it is of a newer D2Pocket. Else Error() has the errno
    int Error() const { return m_nError; }
    const StashFile::Lock* Lock() const { return m_ptLock.get(); }  // null for a folder that is not there

private:
    std::unique_lock<std::recursive_mutex> m_tGuard;
    std::unique_ptr<StashFile::Lock> m_ptLock;
    std::array<bool, 2> m_abWhole = {{true, true}};
    bool m_bTooNew = false;
    int m_nError = 0;
};
// What the player has to be told. It is in a small file beside Save, also when the program ends right after it, until the player
// has seen it and somebody says so.
struct KeptNote {
    std::vector<std::string> asNames;  // whose saves were set aside, once each (SaveKeptText); "" where it is not known. Or the
                                       // folder with a file that was in a restore's way (IsKeptFolder), or "+" and the name of
                                       // one whose files were changed during a Wi-Fi game (IsKeptInPlay), for the same text
    bool bRestore = false;             // a restore was put aside (kRestoreSetAside)
};
bool IsKeptFolder(const std::string& sName);
bool IsKeptInPlay(const std::string& sName);
// For as long as a Wi-Fi game has the Save folder: what is set aside or kept there meanwhile is told by the next OpenSaves, also
// after the program was ended and on a full disk, since the note is written before the game. Make it inside of the Lock.
class PlayWatch {
public:
    PlayWatch(const std::string& sSaveDir, const std::string& sName);
    ~PlayWatch();
    PlayWatch(const PlayWatch&) = delete;
    PlayWatch& operator=(const PlayWatch&) = delete;
    int Error() const { return m_nError; }  // 0, or why it can't be noted
    int Note() const;                       // tell it, for what leaves no file in the Save folder. 0 or the errno

private:
    std::string m_sDir, m_sName;
    int m_nError = 0;
};
// Saves that are set aside outside the Save folder: the host's of Wi-Fi games. OpenSaves notes each one once, by the files
// themselves, so it does not matter who set it aside, or whether the program ended right after that.
struct OtherAside {
    std::string sFile;
    std::string sName;  // whose; "" where that is not known, or sFile is in asKnown
};
// Gives those that belong to this Save folder, sorted by file. False when they can't be listed now.
using ListOtherAsides = bool (*)(const std::string& sSaveDir, const std::vector<std::string>& asKnown, std::vector<OtherAside>* pa);
void SetOtherAsides(ListOtherAsides pfnList);  // null, as at the start: there are none. Before there are other threads
// False when it can't be read now: it is told later.
bool KeptSaves(const std::string& sSaveDir, KeptNote* ptNote);
// tTold: what KeptSaves gave; what came after it stays. False when it could not be written: then it is told again.
bool ForgetKeptSaves(const std::string& sSaveDir, const KeptNote& tTold);
// For the game, which holds the lock: the names alone, none while they can't be read, and that all of them were told.
std::vector<std::string> KeptSaves(const std::string& sSaveDir);
bool ForgetKeptSaves(const std::string& sSaveDir);

extern const char* const kStashFiles[2];  // by StashFile::Kind
// True as well where that can't be told.
bool HasStash(const std::string& sSaveDir);
struct StashCount {
    bool bThere = false;  // there is something in it, or it can't be read
    bool bRead = true;
    int64_t nItems = 0;   // on the pages of both kinds, and each one of a stack
    int64_t nGold = 0;
};
StashCount CountStash(const OpenSaves& tSaves);

// ---- a backup's zip (PhoneSetupSaves.cpp) ----

// As MakeBackup writes it: stored, one entry behind the other. False for any other zip, and for one that is damaged.
struct ZipEntry {
    std::string sName;
    size_t nAt = 0;
    size_t nSize = 0;
    uint32_t nCrc = 0;
    uint32_t nTime = 0;  // DOS: the date in the high half
};
bool ReadZip(const std::string& sZip, std::vector<ZipEntry>* paEntries);
struct ZipLabel {
    std::map<std::string, std::string> aValues;
    std::vector<std::string> asFiles;  // sorted
};
// Takes the label off the entries. False when it is not the last of them, or does not list just the others.
bool ReadZipLabel(const std::string& sZip, std::vector<ZipEntry>* paEntries, ZipLabel* ptLabel);
// "Hero.D2S" into "Hero" and "d2s"; false for every name that is no character's file.
bool SplitSaveName(const std::string& sFile, std::string* psName, std::string* psType);

// ---- restoring a backup as a whole (PhoneSetupSaves.cpp) ----

// What is known of one kind's stash on the day of the backup.
enum class StashThen {
    Unknown,  // the backup has nothing of this kind: the phone's stays
    File,     // it is in the backup
    None,     // there was none, and it has characters of this kind: the phone's is put away
    Unsaid,   // it has characters of this kind, and does not say whether there was one: the phone's stays
};
struct Backup {
    std::vector<std::pair<std::string, std::string>> aFiles;  // the name in Save, and the contents
    std::vector<std::string> asNames;
    std::vector<std::string> asLeftOut;  // characters that the game could not load
    std::array<StashThen, 2> aeStash = {{StashThen::Unknown, StashThen::Unknown}};
    uint32_t nTime = 0;  // DOS, when it was made
};
enum class BackupFault { None, Broken, OtherGame, NoStash, NoCharacters, StashDamaged, StashTooNew, StashTooLarge };
struct RequestedGame;
// Whether the game can load this file beside a character's .d2s: "key", "map" or "ma0" to "ma3".
bool SmallFileIsSafe(const std::string& sType, const std::string& sData, const SaveLimits& tLimits);
// Looks at all of the zip, which can be anybody's, and at nothing on the phone. *ptBackup is only for None.
BackupFault CheckBackup(const std::string& sZip, const RequestedGame& tGame, Backup* ptBackup);
// What stays beside it on the phone.
struct Beside {
    std::vector<std::string> asNewer;    // characters that are not in the backup
    std::vector<std::string> asLeftOut;  // of Backup::asLeftOut those that are on the phone
    std::vector<std::string> asSeveral;  // SeveralHere for the first of the backup that has any: it can't be restored then
    std::array<bool, 2> abStash = {{false, false}};
    std::array<bool, 2> abNoAccess = {{false, false}};  // it is there, and the phone does not let anybody read it
};
// False when the folder can't be read: nothing is known then.
bool LookBeside(const std::string& sSaveDir, const Backup& tBackup, Beside* ptBeside);
// sName and its other spellings in Save, when there are more than one and not sName itself: nobody can tell which of them it
// replaces. Else, and where that can't be told, empty.
std::vector<std::string> SeveralHere(const std::string& sSaveDir, const std::string& sName);
enum class RestoreResult {
    Done,
    Later,    // it counts, and FinishRestore puts the rest in place
    NoSpace,  // nothing changed
    Failed,   // the same
};
// WRITES. All of the backup, or nothing: the files are written beside Save, the present ones copied to a new folder under
// sBackupDir, then a list makes it count and FinishRestore goes through that. Failed when tSaves is not whole.
RestoreResult RestoreBackup(const OpenSaves& tSaves, const std::string& sBackupDir, const Backup& tBackup);
// WRITES. The same with ForgetOpened before it, for tGame's folders.
RestoreResult RestoreIntoGame(const ModPlace& tPlace, const RequestedGame& tGame, const OpenSaves& tSaves, const Backup& tBackup);

// ---- the network (PhoneSetupServer.cpp) ---- addresses in the host's byte order

struct Interface {
    std::string sName;
    uint32_t nAddress = 0;
    uint32_t nMask = 0;
    bool bUp = false;
};
// The Wi-Fi's, else a hotspot's or a cable's, or nullptr. While the one with nCurrent is there, it stays.
const Interface* PickInterface(const std::vector<Interface>& aInterfaces, uint32_t nCurrent);
bool InSubnet(uint32_t nPeer, uint32_t nAddress, uint32_t nMask);

// ---- HTTP (PhoneSetupServer.cpp) ----

struct Request {
    bool bPost = false;
    std::string sPath;
    std::string sQuery;
    std::string sHost;
    std::string sOrigin;
    std::string sSite;  // Sec-Fetch-Site
    std::string sToken;
    bool bHasOrigin = false;
    bool bHasSite = false;
    bool bHasToken = false;
    bool bHasLength = false;
    bool bExpect = false;  // waits for "100 Continue"
    bool bKeepAlive = true;
    int64_t nLength = 0;
};
constexpr size_t kMaxHead = 8192;
// The length of the request line and the headers at pData with the empty line; 0: more to come; -1: not HTTP.
int HeadLength(const char* pData, size_t nSize);
// 0, or the status code to refuse the request with.
int ParseRequest(const char* pData, size_t nHead, Request* ptRequest);

// ---- the server's part for mods (PhoneSetupServerMods.cpp) ---- called by the server on its own thread; the protocol
// is in PhoneSetup.h. None of these writes; for AddMod's writes the server takes g_tDataFolder for each step.

constexpr int64_t kMaxModList = 65536;  // the body of /api/mod/begin

// The game that g=<id> of a request names, "" for Diablo II.
struct RequestedGame {
    std::string sId;
    std::string sSaveDir;
    std::string sBackupDir;
    BackupLabel tLabel;
    bool bHasLimits = false;  // false: "playfirst"
    SaveLimits tLimits;
};
// False: no id, or no mod that is installed. Without Config::sSharedDir there is only Diablo II.
bool FindGame(const Config& tConfig, const std::string& sId, RequestedGame* ptGame);
#if D2_WIFI_PLAY
// What the player has to know before sName is replaced by sSave, a .d2s, in this game: that another phone may keep a newer one, or
// that nobody can tell; and of a hardcore character's death. "" for nothing. The same words as the page has, for the app's own screens. Reads files; takes g_tDataFolder itself.
std::string BeforeReplaceText(const ModPlace& tPlace, const std::string& sId, const std::string& sName, const std::string& sSave);
#endif
// A string in JSON, with its quotes (PhoneSetupServer.cpp).
std::string Json(const std::string& s);
// The value of "games" in /api/status. It opens archives, so the server keeps it and asks again when a mod may have come
// or gone: at its start, at each change of the task, and after a character came in.
std::string GamesJson(const Config& tConfig);
// The body of /api/mod/begin. False: it is not what the protocol says, or a "=" or "!" names no file of the list.
bool ParseModList(const std::string& sBody, ModSource* ptSource, std::vector<int>* paSame);
// The answer for a verdict that asks for something: "ini" or "compare". Empty for the others.
std::string ModAskJson(const ModSource& tSource, const ModVerdict& tVerdict);

}  // namespace PhoneSetup
