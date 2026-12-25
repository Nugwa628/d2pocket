// Wi-Fi play: the host's frame file, one per game or mod in Device::PrivateFolder(), and the host's rules without files.
#pragma once

#if D2_WIFI_PLAY

#include <array>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include "Source/StormMac/Win32Posix/WifiBundle.h"
#include "Source/StormMac/Win32Posix/WifiBytes.h"
#include "Source/StormMac/Win32Posix/WifiSaves.h"

namespace Win32Posix::Wifi {

// ---- for the frame file and the guest's note alike ----
namespace OnDisk {

enum class State {
    Missing,
    Whole,
    Damaged,  // also: not a file, or larger than any of ours
    TooNew,   // of a later D2Pocket: never written over
    NotNow    // could not be read or synced just now, which says nothing about what is in it
};

// One byte of length, then the letters.
bool PutText(ByteWriter* pw, const std::string& s);  // false: too long
std::string GetText(ByteReader* pr);
void PutSecret(ByteWriter* pw, const Secret& t);
void GetSecret(ByteReader* pr, Secret* pt);
bool GetFlag(ByteReader* pr, bool* pb);  // false: neither 0 nor 1

// Whole here only means that all of it was read, and Damaged that it has more than nMost bytes or is no file.
// No memory for it: NotNow with ENOMEM. The size is checked before any is taken.
State ReadAll(const std::string& sPath, size_t nMost, Bytes* pa, int* pnError);

// These four give 0 or the errno.
int SyncFolderOf(const std::string& sPath);  // 0 too where a file system can't sync folders at all
int SyncFile(const std::string& sPath);      // 0 too if there is none
int WriteInPlace(const std::string& sPath, const uint8_t* p, size_t n, size_t nAt);  // synced; the file is there already
// Before anything is decided because of what lies in the Save folder: a program that was killed may not have synced what is seen.
// What nobody may read or sync, as a file without rights, is no error here: Found says Refused.
int SyncPair(const std::string& sSaveFolder, const std::string& sName, bool bHardcore);

// Held by every function that reads or writes a frame file or a note, for Load writes too: what it has read, to make it safe. Whoever
// loads, changes and saves holds it from the first to the last of these.
std::recursive_mutex& OneAtATime();

// How long something has been kept, in seconds. The clock may be wrong by years, so it counts for a day at most each time.
struct Age {
    uint32_t nAll = 0;   // since the save was made
    uint32_t nKept = 0;  // since the start of kKeptFor, which KeepLonger moves
    int64_t nSeen = 0;   // the clock when this was counted, in seconds since 1970; start with the present time, or the first count is a day
};
void Grow(Age* pt, int64_t nNow);  // once after each start of the app, and after each day that it runs
bool IsOver(const Age& t);

}  // namespace OnDisk

// What is on the disk now; a print of all zero: there is no such file.
struct Found {
    enum class Is {
        NotNow,   // it could not be read just now
        Refused,  // nobody will ever read it, as a folder in its place
        Known
    };
    Is eIs = Is::NotNow;
    Print tPrint{};

    Found() = default;
    Found(const Print& t) : eIs(Is::Known), tPrint(t) {}
    explicit operator bool() const { return eIs == Is::Known; }
    const Print& operator*() const { return tPrint; }
};

struct PairPrint {
    Print tCharacter{}, tStash{};
};

namespace FrameFile {

struct Kept {
    bool bOwn = false;  // the host's own pair, at most one of each kind; all others wait for their owners
    bool bHardcore = false;
    Owner tOwner;
    std::string sHost;  // the host's character of that game
    Secret tCollect;    // guests only
    int64_t nSaved = 0;  // seconds since 1970, only to be shown
    OnDisk::Age tAge;
    uint64_t nHosting = 0;
    uint32_t nSeat = 0, nNumber = 0;
    std::shared_ptr<const Bytes> pPacked;
    std::shared_ptr<const Bundle> pBundle;  // null: a later D2Pocket made it (Reading::Newer). It is kept as it is
    std::vector<PairPrint> aBase;  // own only: what the last safe WritePair left, then what AddBase added
};

// A guest of whom nothing is kept any more, and who may not have heard of it: for kKeptFor their note still gets its answer.
struct Done {
    Secret tCollect;
    OnDisk::Age tAge;
};

struct Frame {
    uint64_t nHosting = 0;
    uint32_t nFrame = 0;
    std::vector<Kept> aKept;
    std::vector<Done> aDone;  // the oldest first
};

constexpr size_t kMostBytes = 64 << 20;  // of the file: more than fifty of the largest bundles
constexpr size_t kMostBases = 32;

// Before a WritePair: a pair it may leave. Each counts once. False: the list is full. None makes room for another, for the next start
// may find any of them until the files are known to be safe.
bool AddBase(std::vector<PairPrint>* pa, const PairPrint& tOnDisk);

void AddDone(std::vector<Done>* pa, const Secret& tCollect, int64_t nNow);  // with kMostDoneSecrets there the oldest goes

// Takes hosting, seat and number over from the bundle and packs it. False: the bundle breaks a limit.
bool Fill(Kept* ptKept, Bundle tBundle);

struct Loaded {
    OnDisk::State eState = OnDisk::State::Missing;
    int nError = 0;                 // NotNow
    std::array<bool, 2> abOwn{};    // TooNew: whether a pair of the host's waits in it, softcore and hardcore
    Frame tFrame;                   // Whole; without what MarkDone has marked
};

// sGame: "" for Diablo II, else the mod's id.
std::string PathOf(const std::string& sFolder, const std::string& sGame);
bool Build(const Frame& tFrame, const std::string& sGame, Bytes* pa);  // false: a text, a list or the whole is too long, or two own pairs of one kind
Loaded Parse(const Bytes& a, const std::string& sGame);
Loaded Load(const std::string& sPath, const std::string& sGame);  // what it gives, or that there is none, also outlives a power cut

// These four give 0 or the errno.
// 0: synced and in place, folder too. Else the old one is there for certain, unless *pbMayBeThere: then either may be, and nothing may
// be sent, confirmed, dropped or called finished until a later Save gives 0. That holds on if the next Save fails and says "certain":
// the old one is then either of the two. Until it gives 0 no WritePair and no MarkDone either, which could hit the new frame's own pair.
int Save(const std::string& sPath, const Bytes& aBuilt, bool* pbMayBeThere = nullptr);
int MarkDone(const std::string& sPath, bool bHardcore);   // the own pair is out of the file; in place, so also on a full disk
int PutAside(const std::string& sPath, int64_t nNow);     // a damaged file
int PutOwnAside(const std::string& sPath, const std::string& sGame, const Kept& tOwn, int64_t nNow);  // copies it, then MarkDone

// ---- what PutOwnAside has put aside, for the file page. It goes only when the player deletes it. Damaged files aren't among them ----
struct Aside {
    std::string sFile;  // names it for the next two
    std::string sGame, sCharacter;
    bool bHardcore = false;
    int64_t nSince = 0;  // seconds since 1970
};
std::vector<Aside> ListAside(const std::string& sFolder);
// For telling the player: every file put aside of this game, damaged ones too, sorted. False: the folder can't be read now.
bool AsideFiles(const std::string& sFolder, const std::string& sGame, std::vector<std::string>* pasFiles);
std::string WhoseAside(const std::string& sFolder, const std::string& sFile);  // "": not known
bool ReadAside(const std::string& sFolder, const Aside& t, Bundle* ptPair);  // its stash is Whole, or the pair is the character alone
bool DeleteAside(const std::string& sFolder, const Aside& t);  // false: it is still there, or there was none

// ---- the host's rules ----

// bFile: the owner is known to have a stash file; without one there is nothing that Same could name.
// bChanged: the stash is not the one of this player's last bundle. nLastWhole: number of the last bundle made with a Whole stash,
// 0 for bundle 0, also when it was never sent.
StashKind SameOrWhole(bool bAlong, bool bFile, bool bChanged, uint32_t nLastWhole, uint32_t nWritten);

enum class OwnDo {
    Write,    // with WritePair, then MarkDone
    Drop,     // it was written: MarkDone, and nothing else is touched
    Aside,    // the files were changed outside, or one can never be read: they stay, message 1
    CantTell  // a file can't be read now: nothing is touched, and nothing may be played
};
// The table for the next start, after SyncPair. The stash counts only if the entry has a Whole one.
OwnDo DecideOwn(const Kept& tOwn, const Found& tCharacter, const Found& tStash);

}  // namespace FrameFile

}  // namespace Win32Posix::Wifi

#endif
