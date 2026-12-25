// Wi-Fi play: a guest's note, one file per character and hosting in Device::PrivateFolder(), and the guest's rules without files.
#pragma once

#if D2_WIFI_PLAY

#include <array>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include "Source/StormMac/Win32Posix/WifiFrameFile.h"

namespace Win32Posix::Wifi::NoteFile {

using Code = std::array<char, 4>;  // of an item, as the tables have it

constexpr size_t kMostSingles = 32;  // more single stacks than this count as all
constexpr size_t kMostTries = 4;

// What the commands sent so far may have changed in the shared stash. It only grows.
struct Record {
    std::array<bool, 5> abPages{};
    bool bAllStacks = false, bGold = false, bEverything = false;
    std::vector<Code> aSingles;

    bool IsEmpty() const;
};
bool Add(Record* pt, const Record& tMore);  // false: nothing new

struct Pair {
    uint32_t nNumber = 0;
    PairPrint tPrints;  // tStash all zero: no file, or the stash stayed at home
};

struct Note {
    uint64_t nId = 0;
    OnDisk::Age tAge;  // starts again with every pair written
    bool bRemind = true;
    Secret tCollect;
    std::string sHost, sGame, sPatchSha;  // sGame: "" for Diablo II, else the mod's id
    Owner tOwner;
    bool bHardcore = false, bExpansion = false;
    uint32_t nLevel = 0, nSeed = 0;  // of the last pair written
    uint64_t nHosting = 0;
    uint32_t nSeat = 0;
    bool bStash = false;  // it came along
    Pair tWritten;
    std::vector<Pair> aTries;  // being written, oldest first; a failed one stays, since it may still get on the disk
    Record tRecord;
};

// Where the next copy goes. Of the two in the file, the newest whole one is never written over.
struct Place {
    std::string sPath;
    uint64_t nRun = 0;
    int nNext = 0;
};

std::string PathOf(const std::string& sFolder, uint64_t nId);
// These two give 0 or the errno. 0: synced, and in the folder too.
int Make(const std::string& sPath, const Note& tNote, Place* ptPlace);  // after an error it may be there all the same: delete it
int Write(Place* ptPlace, const Note& tNote);  // in place, so also on a full disk; after an error the note on the disk is the old or the new one
OnDisk::State Load(const std::string& sPath, Note* ptNote, Place* ptPlace, int* pnError);  // what it gives also outlives a power cut

// ---- the guest's rules ----

// What one whole play message may change. fnCode gives an item's code by its number in the tables, all zero for none.
Record Touched(const uint8_t* pMessage, size_t nSize, const std::function<Code(uint16_t)>& fnCode);

// tCharacter, tStash: the files before it. A try that they show stays in the list, however long that is.
void BeginTry(Note* ptNote, const Bundle& tBundle, const Found& tCharacter, const Found& tStash);
// It is safe: the last one written now, and the older tries are gone. tStash: the file after it, which is not the bundle's if that
// one is empty and there was none (WritePair makes no file then).
void EndTry(Note* ptNote, uint32_t nNumber, const Print& tStash);
// After a kill, and after SyncPair: a try that is on the disk was written. False: none is, and the note stays as it is.
bool Settle(Note* ptNote, const Found& tCharacter, const Found& tStash);

enum class Weight {
    Write,
    CharacterAlone,  // the stash was changed at home, and the bundle moves nothing between the two
    AskStash,
    AskCharacter,
    CantTell  // a file can't be read
};
// The table for collecting; in a game the same rule, where it must say Write.
Weight Weigh(const Note& tNote, StashKind eStash, const Found& tCharacter, const Found& tStash);

}  // namespace Win32Posix::Wifi::NoteFile

#endif
