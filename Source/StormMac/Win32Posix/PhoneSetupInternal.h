// What the units of PhoneSetup share with each other and with their tests; PhoneSetup.h has the rest.
#pragma once

#include "Source/StormMac/Win32Posix/ModLibrary.h"
#include "Source/StormMac/Win32Posix/PhoneSetup.h"

#include <stddef.h>

#include <array>
#include <mutex>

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
    std::string sSaveDir;
    std::string sBackupDir;
    BackupLabel tLabel;
    bool bHasLimits = false;  // false: "playfirst"
    SaveLimits tLimits;
};
// False: no id, or no mod that is installed. Without Config::sSharedDir there is only Diablo II.
bool FindGame(const Config& tConfig, const std::string& sId, RequestedGame* ptGame);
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
