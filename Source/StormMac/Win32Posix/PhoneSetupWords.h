// The words that the PC's way (PhoneSetupServer.cpp) and the folder's way (PhoneSetupFolder.cpp) have in common.
#pragma once

#include "Source/StormMac/Win32Posix/ModLibrary.h"
#include "Source/StormMac/Win32Posix/PhoneSetup.h"
#include "Source/StormMac/Win32Posix/PhoneSetupInternal.h"

#include <time.h>

namespace PhoneSetup {

// Where the files come from.
enum class From { Pc, Folder };
enum class Round { Near, Up, Down };

// "d2exp.mpq, d2xmusic.mpq and d2xtalk.mpq"
std::string FileList(const std::vector<int>& aFiles);
// "1.5 GB", or "49 MB" for less than one; the unit is left out for "0.9 of 1.5 GB".
std::string Amount(int64_t nBytes, bool bGiga, Round eRound, bool bUnit);
bool InGiga(int64_t nBytes);

// bSomeHere: the phone has files already, and the note says that they are saved.
void SayMissing(From eFrom, const std::vector<int>& aMissing, bool bFoundNone, bool bSomeHere, Words* ptWords);
void SayBad(From eFrom, const std::vector<int>& aBad, bool bUnsaved, bool bSomeHere, Words* ptWords);
// The same for the archives of a mod.
void SayModBad(From eFrom, const std::vector<int>& aBad, bool bUnsaved, bool bSomeHere, Words* ptWords);
void SayNoSpace(From eFrom, int64_t nNeed, int64_t nFree, bool bSomeHere, Words* ptWords);
// The folder's Patch_D2.mpq is not the original.
void SayForeignPatch(Words* ptWords);
extern const char* const kKeptPatch;  // the note when the phone kept its original
// nCurrent: the file that comes, -1 for none. bQuiet: nothing has come in for a while.
void SayCopying(From eFrom, int nCurrent, int64_t nBytes, int64_t nTotalBytes, bool bQuiet, Words* ptWords);

// ---- mods ---- the texts with several lines have \n between them
void SayModWaiting(Status* ptStatus);  // the title and the steps
void SayModCopying(From eFrom, int nCurrent, int64_t nBytes, int64_t nTotalBytes, bool bQuiet, Words* ptWords);
void SayModFound(const IncomingMod& tMod, Words* ptWords);
// For Windows, NotYet and Nothing, and for FinishIncoming's NothingLeft with a new ModVerdict.
void SayModRefused(From eFrom, const ModVerdict& tVerdict, Words* ptWords);
const char* ModNameProblem(ModName eName);     // "" for Ok
const char* ModAddProblem(ModResult eResult);  // the same; for BadName ModNameProblem knows more
extern const char* const kTooManyFiles;        // the page, at 413
extern const char* const kPlayModFirst;        // an import before the mod's limits are known
extern const char* const kNameOnPhone;         // the page, at ModFound

// ---- characters and the shared stash ----

// Message 1 of a save that was set aside. sName is empty where nobody knows it.
std::string SaveKeptText(const std::string& sName);
// Why a Save folder is not whole (OpenSaves). "" for one that is.
std::string UnfinishedText(const OpenSaves& tSaves);
// The same for a lock that nobody gave (StashFile::Lock::Error).
std::string UnfinishedText(int nError);
// Why one character can't be downloaded while a last save or a restore waits: its file may be the older one.
std::string MayBeOlderText(const std::string& sName, const OpenSaves& tSaves);
// "" up to the 8,192 bytes that the original opens on a PC.
std::string PcSizeText(int64_t nBytes);
// Why a backup is not restored as a whole. "" for None and NoStash, which have nothing to say.
std::string BackupFaultText(BackupFault eFault, const std::string& sGame);
struct RestoreWords {
    std::string sWhole;  // under "Characters and shared stash"
    std::string sOnly;   // under "Only characters"
    std::vector<std::string> asNotes;  // what "Characters and shared stash" leaves or takes away besides
};
// nNow: for the day, which is a weekday's name for the last six.
RestoreWords AskRestore(const Backup& tBackup, const Beside& tBeside, time_t nNow);
std::string RestoreResultText(RestoreResult eResult, const Backup& tBackup, const Beside& tBeside);
// Of two characters that no backup can hold together (MakeBackup).
std::string TwiceText(const std::vector<std::string>& asTwice);
// Of what SeveralHere gave. "" for nothing.
std::string SeveralText(const std::vector<std::string>& asSeveral);

// Why a character of this name was not taken, for tSaves of sSaveDir. "" when it was something else.
std::string NotTakenText(const OpenSaves& tSaves, const std::string& sSaveDir, const std::string& sName);
// What goes with a mod: "3 characters and a shared stash with 212 items". "" for nothing.
std::string LossText(int nCharacters, const StashCount& tStash);

#if D2_WIFI_PLAY
// ---- saves of Wi-Fi games ---- the days are counted up to nNow

// A save that this phone keeps for a guest: their character sName, from a game that sHost hosted here.
std::string KeptText(const std::string& sName, const std::string& sHost, const std::string& sGame, int64_t nSince, int64_t nNow);
std::string AskDeleteKept(const std::string& sName, const std::string& sHost);
// There may be some, and nError keeps them from being looked at.
std::string KeptUnknownText(int nError);
extern const char* const kKeptDamaged;  // the file that has them, before it is put aside
extern const char* const kKeptGone;
extern const char* const kKeptStays;  // it could not be deleted
// A newer sName may lie on another phone.
std::string NoteText(const std::string& sHost, const std::string& sName, bool bStash);
extern const char* const kNotesUnread;
// The host's own save that was put aside. sGame: the mod's name, "" for Diablo II.
struct AsideWords {
    std::string sText, sRestore, sDelete;
};
AsideWords SayAside(const std::string& sName, const std::string& sGame, bool bStash, int64_t nSince, int64_t nNow);
// A damaged file that was put aside; there is nothing to bring back.
AsideWords SayDamagedAside(const std::string& sGame, int64_t nSince, int64_t nNow);
// A copy from before a Wi-Fi game. Without a character it is the stash alone, and sName is whose copy it would have been.
struct CopyFacts {
    std::string sName, sGame;  // sGame: as for SayAside
    bool bCharacter = false, bStash = false, bHardcore = false, bWhole = false;
    int64_t nWhen = 0;
};
AsideWords SayCopy(const CopyFacts& t);  // sRestore is "" for one that can't be used; sDelete never set
std::string CopyFileName(const CopyFacts& t);
extern const char* const kOlderCopies;  // the list has the newest only
// The hardcore character died: on the phone since the save was made, or in the save already.
std::string AliveAgainText(const std::vector<std::string>& as);
std::string DeadInItText(const std::vector<std::string>& as);
std::string MayHaveDiedText(const std::vector<std::string>& as);  // not on the phone, so nobody knows
extern const char* const kAskDeleteUsed;  // after it was brought back
extern const char* const kAsideNoGame;
extern const char* const kAsideNotNow;
extern const char* const kAsideUnread;
#endif

}  // namespace PhoneSetup
