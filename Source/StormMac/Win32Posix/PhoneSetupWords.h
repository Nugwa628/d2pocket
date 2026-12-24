// The words that the PC's way (PhoneSetupServer.cpp) and the folder's way (PhoneSetupFolder.cpp) have in common.
#pragma once

#include "Source/StormMac/Win32Posix/PhoneSetup.h"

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
void SayNoSpace(From eFrom, int64_t nNeed, int64_t nFree, bool bSomeHere, Words* ptWords);
// The folder's Patch_D2.mpq is not the original.
void SayForeignPatch(Words* ptWords);
extern const char* const kKeptPatch;  // the note when the phone kept its original
// nCurrent: the file that comes, -1 for none. bQuiet: nothing has come in for a while.
void SayCopying(From eFrom, int nCurrent, int64_t nBytes, int64_t nTotalBytes, bool bQuiet, Words* ptWords);

}  // namespace PhoneSetup
