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
// What goes with a mod: "3 characters and a shared stash with 212 items". "" for nothing.
std::string LossText(int nCharacters, const StashCount& tStash);

}  // namespace PhoneSetup
