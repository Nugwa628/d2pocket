// The mods on the phone: which there are, what may become one, adding and removing them, and the small files that go
// with them. Portable C++ like PhoneSetup.h: no SDL, no game header, no platform call.
//
// ---- on the disk ---- (<data> is ModPlace::sDataDir, <shared> is ModPlace::sSharedDir; they can be the same folder)
//   <data>/Mods/<id>/             the mod's archives and mod.ini
//   <data>/Mods/.new/             a mod that is coming in: archives, part files, "source" and, while it is added, "commit"
//   <data>/Mods/.gone-<id>-<n>/   an old half on its way out
//   <shared>/Mods/<id>/           Save, "Save backup", default.key, logs, state.ini, moved.ini
//   <shared>/Mods/games.ini       the game played last
//
// ---- who calls, and when ----
// Two processes use this, never at once: the setup, and the game. Whichever holds the app's lock (OpenLock.java) may
// call. In the setup every function marked WRITES is called with g_tDataFolder (PhoneSetupInternal.h) held, which is
// not taken here: FolderCopy::Write holds it already, the server's thread and PhoneSetupJni.cpp take it. The others may
// be called from any thread without it; what they say can be old by the time it is used, and each WRITES function looks
// again for itself. The game has no such lock and calls from its main thread, unless a function says otherwise.
//
// ---- errors ----
// Nothing throws. A small file that is missing, cut short or makes no sense counts as absent, and never stops anything.
// Each is written as a new file that is synced and renamed over the old one: after a break there is the old or the new.
// All are UTF-8 lines "Key=value" ending in \n; unknown keys are skipped, and the order does not matter.
#pragma once

#include <array>

#include "Source/StormMac/Win32Posix/ModId.h"
#include "Source/StormMac/Win32Posix/PhoneSetup.h"

namespace PhoneSetup {

// ---- places ----

struct ModPlace {
    std::string sDataDir;    // the originals: Config::sDataDir, in the game Win32Posix::MpqDir()
    std::string sSharedDir;  // "Diablo II" of the app's own storage: Config::sSharedDir, in the game Win32Posix::SharedDir()
};
// Only paths: nothing is looked at or made. sId is "" for Diablo II, or passes IsModId; for anything else they give "".
std::string GameDataDir(const ModPlace& tPlace, const std::string& sId);    // the archives; for "" the originals
std::string GamePlayerDir(const ModPlace& tPlace, const std::string& sId);  // the other half; for "" sSharedDir
std::string GameSaveDir(const ModPlace& tPlace, const std::string& sId);    // GamePlayerDir + "/Save"
std::string GameBackupDir(const ModPlace& tPlace, const std::string& sId);  // GamePlayerDir + "/Save backup"
// <data>/Mods/.new: the folder to give PlanFile, PartWriter, FinishPart (always with the yes) and TidyPart (too).
std::string IncomingDir(const ModPlace& tPlace);

// ---- the small files ----

// mod.ini, written once, by AddMod: "Version=1", "Name=", "Archives=patch_d2:168375551,d2exp:9" (names of kFiles and
// sizes in bytes), "PatchSha=" (64 small hex digits, or empty when the mod has no patch).
struct ModIni {
    struct Archive {
        int nFile = -1;     // in kFiles
        int64_t nSize = 0;
    };
    std::string sName;
    std::vector<Archive> aArchives;
    std::string sPatchSha;
};
// False, and *ptIni is left alone, unless all of it makes sense: Version 1, a name, at least one archive and none twice.
bool ParseModIni(const std::string& sText, ModIni* ptIni);
std::string ModIniText(const ModIni& tIni);
// <data>/Mods/<sId>/mod.ini.
bool ReadModIni(const ModPlace& tPlace, const std::string& sId, ModIni* ptIni);

// state.ini: "Name=" (a copy, for when the archives are gone), "Starting=0|1", "SkillCount=", "MapCells=a,b,c,d",
// "MaxLevel=", "ClassSkills=". AddMod writes the name, and drops the limits when it takes over an old half: the new
// files may be another version of the mod. The game writes the rest (Phone.cpp).
struct ModState {
    std::string sName;
    bool bStarting = false;   // the game was started and has not reached its title menu
    bool bHasLimits = false;  // the last four are there, all of them
    SaveLimits tLimits;
};
// <shared>/Mods/<sId>/state.ini. False when it is absent; then *ptState is as new.
bool ReadModState(const ModPlace& tPlace, const std::string& sId, ModState* ptState);
// WRITES state.ini, all of it: read it first and change what is yours. False: the old one is still there.
bool WriteModState(const ModPlace& tPlace, const std::string& sId, const ModState& tState);

// The game as start.next, games.ini and MayStart name it: an id, or this for Diablo II. Never empty.
constexpr const char* kDiablo2Choice = "-";
// WRITES games.ini: "Last=<choice>". Called by the game on its way in, with ModId(). Does nothing, and says true, while
// there is no <shared>/Mods folder: a player without mods gets no new file.
bool NotePlayed(const ModPlace& tPlace, const std::string& sId);

// ---- the list ----

struct GameInfo {
    std::string sId;           // "" for Diablo II
    std::string sName;         // "Diablo II", or the player's name for the mod
    bool bInstalled = true;    // false: only its characters are left ("Its files are missing. Add the mod again.")
    int nCharacters = 0;       // CountCharacters of its save folder
    bool bStash = false;       // there is a shared stash beside them (HasStash)
    int64_t nBytes = 0;        // its archives; 0 for Diablo II, which is not looked at for whole files (HasAllFiles is)
    std::string sPatchSha;     // as in mod.ini; "" for Diablo II
    bool bStarting = false;    // it did not reach its menu last time; never set for Diablo II
    bool bPlayedLast = false;  // of one game at most; none before the first start with a mod
};
// Diablo II first, then the mods by name without case. A mod is here when it is installed, or when its internal half has
// a state.ini, a character or a shared stash. Any other folder in Mods is left out and left alone. Opens each archive (CheckArchive),
// so it takes some milliseconds: for a worker, or once when a page opens, not for each drawing.
std::vector<GameInfo> ListGames(const ModPlace& tPlace);
// The number of .d2s files, whether ListCharacters knows them or not. 0 for a folder that is not there, -1 where it can't be
// read.
int CountCharacters(const std::string& sSaveDir);
// mod.ini reads, and every archive in it is whole and of the size it says. False for "" and for what is no id.
bool IsInstalled(const ModPlace& tPlace, const std::string& sId);
// Whether the game may start with this choice: kDiablo2Choice always, an id when it is installed, "" (nobody has
// chosen) when no mod is installed. Whether the originals are there is another question: HasAllFiles.
bool MayStart(const ModPlace& tPlace, const std::string& sChoice);

// ---- known patches and limits ----

struct KnownPatch {
    const char* szSha;     // of its patch_d2.mpq, 64 small hex digits
    const char* szName;    // the name to suggest
    SaveLimits tLimits;    // measured from its tables
};
// nullptr for one that is not in the table.
const KnownPatch* FindKnownPatch(const std::string& sSha);
// What a character may have to be let into this game: vanilla's for "", else the known patch's, else state.ini's.
// False: not known before the mod has been played once, and nothing may be imported; the words are kPlayModFirst.
bool LimitsOf(const ModPlace& tPlace, const std::string& sId, SaveLimits* ptLimits);
// What MakeBackup writes into the zip of this game. For Diablo II the hash is empty.
BackupLabel LabelOf(const ModPlace& tPlace, const std::string& sId);

// ---- which mods are taken ---- (section 4 of the design; the rules are in JudgeMod alone)

// What the sender sees: the PC's page, or the folder job. sPath is relative and starts with the name of the folder that
// was picked or dragged: "Median XL/MODS/x/patch_d2.mpq". A single file has no '/'. A loose data folder that has files in
// it is an entry of its own whose path ends in '/': "Median XL/data/", size 0. Other files than .mpq, .dll, .exe, .zip
// and D2SE_SETUP.ini may be left out or not; they change nothing.
struct ModFile {
    std::string sPath;
    int64_t nSize = 0;
    int64_t nModifiedMs = 0;
};
struct ModSource {
    std::vector<ModFile> aFiles;
    int nIni = -1;     // the entry in aFiles that sIni is the text of; -1: none was read
    std::string sIni;  // of one that could not be read: empty, with nIni set all the same
    std::vector<int> aDifferent;  // the entries that were compared and are not the same, of all rounds
};
// The phone's originals, by kFiles. LookAtOriginals reads the last 64 KB of each: not on the UI thread.
struct OriginalHere {
    bool bWhole = false;
    int64_t nSize = 0;
    int nTail = 0;
    uint32_t nCrc = 0;
};
using OriginalsHere = std::array<OriginalHere, kFileCount>;
OriginalsHere LookAtOriginals(const std::string& sDataDir);

// What the player is told on "Mod found"; kept in .new/source until the mod is added.
struct ModNotes {
    std::string sName;                   // the suggestion without the patch's hash: D2SE_SETUP.ini's, else the folder's
    std::vector<std::string> asUnknown;  // DLLs beside it that nobody knows: "It comes with …"
    bool bDataLeftOut = false;           // "The loose files in its data folder are left out."
};
struct ModVerdict {
    enum class Do {
        ReadIni,  // not decided: ask again with the text of aFiles[nIni]
        Compare,  // not decided: ask again with those of aCompare that are the same
        Take,     // copy aTake
        Windows,  // it needs a program of its own: sWhat
        NotYet,   // eWhy
        Nothing,  // eWhy
    };
    enum class Why {
        None,
        OwnArchives,  // NotYet: ModMPQ1 to 3 in D2SE_SETUP.ini
        OldCore,      // NotYet: made for a version before 1.10
        OnlyData,     // NotYet: a loose data folder and no archive
        Zip,          // Nothing: a .zip, which has to be unpacked first
        NoMod,        // Nothing: no mod in there
    };
    // The sender takes the CRC-32 (zlib's) of the last nTail bytes of its file; equal to nCrc, it is the same.
    struct Tail {
        int nEntry;  // in ModSource::aFiles
        int nTail;
        uint32_t nCrc;
    };
    struct File {
        int nFile;   // in kFiles; each at most once
        int nEntry;  // in ModSource::aFiles
    };
    Do eDo = Do::Nothing;
    Why eWhy = Why::NoMod;     // of NotYet and Nothing
    int nIni = -1;             // of ReadIni
    std::vector<Tail> aCompare;
    std::vector<File> aTake;
    ModNotes tNotes;           // of Take
    std::string sWhat;         // of Windows: the file's name, "D2Sigma.dll"; for a switch of D2SE the file it stands for
};
// Pure: reads no file. The sender calls it again, with the same list, until it is none of the first two; aSame and
// ModSource::aDifferent grow from round to round: each entry that was asked about goes into one of them. An entry in
// either is never asked about again, so it ends.
// patch_d2 is never in aCompare. The patch can still turn out to be the original after the copy: FinishIncoming.
ModVerdict JudgeMod(const ModSource& tSource, const std::vector<int>& aSame, const OriginalsHere& aHere);

// ---- a mod that is coming in: .new ----

// .new/source: "Name=", "Unknown=" (one line for each), "DataLeftOut=0|1", "PatchSha=" (empty until FinishIncoming), and
// "File=<name in kFiles> <size> <modified, ms>" for each.
struct IncomingMod {
    struct File {
        int nFile = -1;
        int64_t nSize = 0;
        int64_t nModifiedMs = 0;
    };
    std::vector<File> aFiles;
    ModNotes tNotes;
    std::string sPatchSha;
};
enum class Incoming {
    None,     // no .new, or no source in it that reads
    Coming,   // files are still to come, or FinishIncoming has not been called
    Found,    // all is there: "Mod found", until AddMod or DropIncoming
    Adding,   // the player has said yes and a break came: AddMod or TidyMods finishes it, and it can't be dropped
};
// Looks at the sizes and the archives' tables, not at all their bytes.
Incoming LookAtIncoming(const ModPlace& tPlace, IncomingMod* ptMod = nullptr);

enum class ModResult {
    Ok,
    BadName,      // CheckModName says why
    NotThere,     // the state on the disk is not the one this is for; nothing was changed
    NothingLeft,  // FinishIncoming alone
    Damaged,      // an archive is not whole any more
    Full,         // no room; what is there stays
    Failed,       // the phone could not write it; what is there stays
};
// WRITES. Before the first file of a verdict's aTake is planned: makes .new and writes source. When .new already holds a
// mod whose files have the same names, sizes and times, all that came in of it stays, to go on from; any other is deleted
// first. Ok, NotThere (Incoming::Adding), Full or Failed.
ModResult StartIncoming(const ModPlace& tPlace, const IncomingMod& tMod);
// WRITES. Once every file is whole in .new: takes the patch's hash, which reads all of it (a second or more), and puts it
// into source. A patch that is 1.14d's original is removed and struck from source; when no archive but videos is left
// then, .new goes too and it is NothingLeft (ModVerdict::Why::NoMod has the words). Ok: it is Found now. NotThere: a file
// is still missing. Damaged: that file was removed, and has to come again.
ModResult FinishIncoming(const ModPlace& tPlace);
// WRITES. The player's Cancel on "Mod found": deletes .new. NotThere unless it is Found; so it never takes the folder
// from under a copy that has begun since.
ModResult DropIncoming(const ModPlace& tPlace);
// WRITES. For the task for the originals when room is short, so that a mod that came half can't block them: deletes .new
// only when it is Coming, never Found or Adding, and not when Mods or .new is a link. True when it deleted something.
// The caller holds g_tDataFolder.
bool DropComing(const ModPlace& tPlace);

// ---- the name, adding and removing ----

constexpr size_t kMaxModName = 40;  // characters, not bytes
enum class ModName { Ok, Empty, TooLong, BadLetter, Taken };
// Trims first. Taken: an installed mod has it, compared without case. One whose files are missing does not count:
// adding a mod under that name gives it its characters back.
ModName CheckModName(const ModPlace& tPlace, const std::string& sName);
// The name to fill in: the known patch's, else tNotes.sName, else "My mod"; cut to what CheckModName allows. It can be
// Taken.
std::string SuggestModName(const IncomingMod& tMod);
// The id for a new mod of that name: free in both halves. Not for a name whose old half is taken over.
std::string MakeModId(const ModPlace& tPlace, const std::string& sName);
// WRITES. The player's "Add mod": only when it is Found or Adding. Checks every archive again, writes mod.ini and
// state.ini and puts the folder in place in one step; where both halves are one folder, by way of .new/commit, and Save
// is never moved. Ok: *psId is its id, new or taken over. After BadName,
// Full or Failed it is Found or Adding as before. After Damaged it is Coming: the damaged file is removed and has to come
// again; from Adding, the archives go back to .new and commit is deleted first.
ModResult AddMod(const ModPlace& tPlace, const std::string& sName, std::string* psId);
// WRITES. Both halves, with the characters and their old copies; links in them are removed, not followed. The server and
// any folder job have been stopped by the caller. False: something is left, which ListGames still shows, or TidyMods
// removes; or its last save can't be finished now (OpenSaves), and then nothing was touched.
bool RemoveMod(const ModPlace& tPlace, const std::string& sId);
// WRITES. After TidyMods: finishes in every game what was cut off, a restore or a last save. What can't be finished waits.
void FinishSaves(const ModPlace& tPlace);
// What KeptSaves has of all games. Forget: the player has seen what the last AllKeptSaves of this process gave.
struct KeptNote;
KeptNote AllKeptSaves(const ModPlace& tPlace);
bool ForgetAllKeptSaves(const ModPlace& tPlace);
// WRITES. Once when the setup starts, before anything is listed and before the server or a folder job starts: finishes
// an adding that was cut off, then deletes .gone-* and a .new that nothing came into for 7 days. Does nothing without a
// Mods folder. Can take seconds, so not on the UI thread.
void TidyMods(const ModPlace& tPlace);

// ---- characters from the separate app: moved.ini ---- (section 13 of the design)

// <shared>/Mods/<id>/moved.ini, "<character>=<CRC-32, 8 small hex digits> <0|1> <how>" with the words in this order:
enum class MovedHow {
    Brought,     // "brought"
    WithoutMap,  // "withoutmap": its map failed the check and was left out
    KeptBack,    // "keptback": the player kept the one that was here
    Refused,     // "refused": the importer or the phone did not take it
};
struct MovedCharacter {
    std::string sName;     // passes IsCharacterName, so it can be a key
    uint32_t nCrc = 0;     // of the .d2s in the other app
    bool bOpened = false;  // it was in the world here, from just those bytes
    MovedHow eHow = MovedHow::Brought;
};
// Empty when there is none: nothing was ever brought over.
std::vector<MovedCharacter> ReadMoved(const ModPlace& tPlace, const std::string& sId);
// WRITES. Puts these lines in the place of those with the same names, compared without case, and keeps the others.
bool MergeMoved(const ModPlace& tPlace, const std::string& sId, const std::vector<MovedCharacter>& aMoved);
// WRITES; for the game, from Phone::NoteOpened. Sets bOpened where both the name and the CRC are the line's; else it
// changes nothing, and without a moved.ini it makes none. False only when it could not be written.
bool MarkOpened(const ModPlace& tPlace, const std::string& sId, const std::string& sName, uint32_t nCrc);
// WRITES. Before another .d2s takes this name, or is played under it: takes bOpened back, unless nCrc, of that file, is
// the line's. A played character says nothing of when it was made (0x2C is 0), so nobody could tell them apart later.
// False only when it could not be written: then the other file must not come.
bool ForgetOpened(const ModPlace& tPlace, const std::string& sId, const std::string& sName, uint32_t nCrc);
// WRITES. For a caller that can't keep the other file away: moved.ini goes, which needs no room, and nothing counts as
// brought over any more. False when it is still there.
bool DropMoved(const ModPlace& tPlace, const std::string& sId);
// WRITES. ImportCharacter into the folders of the game sId, with ForgetOpened before it: for every import but the one of
// characters from the separate app, which writes its lines itself. When it fails and the .d2s is what it was, bOpened
// comes back.
ImportResult ImportIntoGame(const ModPlace& tPlace, const std::string& sId, const std::string& sName,
                            const std::vector<SaveFile>& aFiles, bool bReplace, const SaveLimits& tLimits);

}  // namespace PhoneSetup
