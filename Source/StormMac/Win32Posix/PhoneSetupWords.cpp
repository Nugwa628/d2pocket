// PhoneSetup: the words for the player that both ways of getting the files use (PhoneSetupWords.h).
// The build looks for the next include to leave d2_platform.h out of this unit (_reads_host in cmake/*-modern.cmake):
// its Winsock names clash with the host's sockets.
#if 0
#include "Source/StormMac/Win32Posix/Win32PosixHost.h"
#endif
#if !defined(_WIN32)

#include "Source/StormMac/Win32Posix/PhoneSetupWords.h"

#include <algorithm>

namespace PhoneSetup {

namespace {

bool FromExpansion(int nFile) {
    const std::string sName = kFiles[nFile].szName;
    return sName == "d2exp" || sName == "d2xmusic" || sName == "d2xtalk";
}

}  // namespace

std::string FileList(const std::vector<int>& aFiles) {
    std::string sOut;
    for (size_t i = 0; i < aFiles.size(); i++) {
        sOut += i == 0 ? "" : i + 1 == aFiles.size() ? " and " : ", ";
        sOut += kFiles[aFiles[i]].szFile;
    }
    return sOut;
}

std::string Amount(int64_t nBytes, bool bGiga, Round eRound, bool bUnit) {
    const int64_t nStep = bGiga ? 100000000 : 1000000;
    const int64_t nAdd = eRound == Round::Near ? nStep / 2 : eRound == Round::Up ? nStep - 1 : 0;
    const int64_t nSteps = (std::max<int64_t>(nBytes, 0) + nAdd) / nStep;
    std::string sOut = bGiga ? std::to_string(nSteps / 10) + "." + std::to_string(nSteps % 10) : std::to_string(nSteps);
    return bUnit ? sOut + (bGiga ? " GB" : " MB") : sOut;
}

bool InGiga(int64_t nBytes) { return nBytes >= 1000000000; }

void SayMissing(From eFrom, const std::vector<int>& aMissing, bool bFoundNone, bool bSomeHere, Words* ptWords) {
    const bool bPc = eFrom == From::Pc;
    const bool bOne = aMissing.size() == 1;
    if (bFoundNone) {
        ptWords->sTitle = "No Diablo II files found";
        ptWords->sText =
            "That folder has none of the game's files, so it may be the wrong one. Look for the folder with "
            "d2data.mpq in it.";
        ptWords->sNote = bSomeHere ? "The files that came before are saved." : "";
        return;
    }
    const auto nExpansion = std::count_if(aMissing.begin(), aMissing.end(), FromExpansion);
    ptWords->sTitle = bOne ? "One file is missing" : std::to_string(aMissing.size()) + " files are missing";
    ptWords->sText = "Your folder has no " + FileList(aMissing) + ". ";
    if (nExpansion > 0) {
        ptWords->sText += bOne                                                  ? "That file comes"
                          : nExpansion == static_cast<int64_t>(aMissing.size()) ? "Those files come"
                                                                                : "Some of them come";
        ptWords->sText += bPc ? " with Lord of Destruction, so the expansion may not be installed on your PC."
                              : " with Lord of Destruction, so the folder may be from a PC without the expansion.";
    } else {
        ptWords->sText += bPc ? "Diablo II may not be fully installed on your PC, or this is not its main folder."
                              : "Not all of Diablo II may have been copied there, or this is not its main folder.";
    }
    if (bSomeHere) {
        const std::string sNeed = std::string("The other files are saved. You only need to ") + (bPc ? "send" : "copy");
        ptWords->sNote = sNeed + (bOne ? " this one." : " these.");
    }
}

void SayBad(From eFrom, const std::vector<int>& aBad, bool bUnsaved, bool bSomeHere, Words* ptWords) {
    const bool bOne = aBad.size() == 1;
    const std::string sFiles = FileList(aBad);
    const std::string sAgain = std::string(eFrom == From::Pc ? " Send " : " Copy ") + (bOne ? "it" : "them") +
                               " again. If it happens again, ";
    if (bUnsaved) {
        ptWords->sTitle = bOne ? "One file was not saved" : std::to_string(aBad.size()) + " files were not saved";
        ptWords->sText = "This phone could not save " + sFiles + "." + sAgain + "restart the phone.";
    } else {
        ptWords->sTitle = bOne ? "One file is damaged" : std::to_string(aBad.size()) + " files are damaged";
        ptWords->sText =
            sFiles +
            (bOne ? " is damaged or not a whole Diablo II file." : " are damaged or not whole Diablo II files.") +
            sAgain + "repair or reinstall Diablo II on your PC.";
    }
    ptWords->sNote = bSomeHere ? "The other files are saved." : "";
}

void SayNoSpace(From eFrom, int64_t nNeed, int64_t nFree, bool bSomeHere, Words* ptWords) {
    ptWords->sTitle = "Not enough space";
    ptWords->sText = "The files need " + Amount(nNeed, InGiga(nNeed), Round::Up, true) + " and this phone has " +
                     Amount(nFree, InGiga(nFree), Round::Down, true) + " free. Delete something you don't need, then " +
                     (eFrom == From::Pc ? "send" : "copy") + " them again.";
    ptWords->sNote = bSomeHere ? "What came in already is saved." : "";
}

void SayForeignPatch(Words* ptWords) {
    ptWords->sTitle = "This patch file is not the original";
    ptWords->sText =
        "The Patch_D2.mpq in your folder is not the one from Diablo II 1.14d. It probably belongs to a mod. D2Pocket "
        "needs the original file. With this one, your normal characters may not open.";
    ptWords->sNote = "The original is in a Diablo II 1.14d folder without mods.";
}

const char* const kKeptPatch =
    "The Patch_D2.mpq in that folder is not the original, so the one on this phone was kept.";

void SayCopying(From eFrom, int nCurrent, int64_t nBytes, int64_t nTotalBytes, bool bQuiet, Words* ptWords) {
    const bool bPc = eFrom == From::Pc;
    const bool bGiga = InGiga(nTotalBytes);
    ptWords->sTitle = bPc ? "Copying from your PC" : "Copying from your folder";
    ptWords->sNote = !bQuiet ? "Keep this screen open until it is done."
                     : bPc   ? "Waiting for your PC…"
                             : "Waiting for the folder…";
    ptWords->sCurrent = nCurrent >= 0 ? kFiles[nCurrent].szLabel : "";
    ptWords->sProgress =
        Amount(nBytes, bGiga, Round::Near, false) + " of " + Amount(nTotalBytes, bGiga, Round::Near, true);
}

}  // namespace PhoneSetup

#endif  // !defined(_WIN32)
