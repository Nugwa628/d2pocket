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

void SayModBad(From eFrom, const std::vector<int>& aBad, bool bUnsaved, bool bSomeHere, Words* ptWords) {
    SayBad(eFrom, aBad, bUnsaved, bSomeHere, ptWords);
    if (!bUnsaved) {
        const bool bOne = aBad.size() == 1;
        ptWords->sText = FileList(aBad) + (bOne ? " is damaged or not whole." : " are damaged or not whole.") +
                         (eFrom == From::Pc ? " Send " : " Copy ") + (bOne ? "it" : "them") +
                         " again. If it happens again, download the mod again.";
    }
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
        "needs the original file.";
    ptWords->sNote = "The original is in a Diablo II 1.14d folder without mods.";
}

const char* const kKeptPatch =
    "The Patch_D2.mpq in that folder is not the original, so the one on this phone was kept. To play the "
    "mod, use “Add a mod”.";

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

// ---- mods ----

const char* const kTooManyFiles = "That folder has too many files. Choose the mod's own folder.";
const char* const kPlayModFirst = "Play this mod once, then send its characters.";
const char* const kNameOnPhone = "Now give it a name on your phone.";

void SayModWaiting(Status* ptStatus) {
    ptStatus->sTitle = "Add a mod";
    ptStatus->aSteps[0] = "Open this address on your PC.";
    ptStatus->aSteps[1] = "Type the PIN.";
    ptStatus->aSteps[2] = "Drag in the mod's folder or its patch_d2.mpq.";
    ptStatus->sNote = "";
}

void SayModCopying(From eFrom, int nCurrent, int64_t nBytes, int64_t nTotalBytes, bool bQuiet, Words* ptWords) {
    SayCopying(eFrom, nCurrent, nBytes, nTotalBytes, bQuiet, ptWords);
    ptWords->sTitle = "Copying the mod";
}

void SayModFound(const IncomingMod& tMod, Words* ptWords) {
    int64_t nBytes = 0;
    for (const IncomingMod::File& tFile : tMod.aFiles) {
        nBytes += tFile.nSize;
    }
    ptWords->sTitle = "Mod found";
    ptWords->sText = Amount(nBytes, InGiga(nBytes), Round::Near, true) +
                     ". Your Diablo II files stay as they are.\nYou start with a new character. Your Diablo II characters "
                     "can't be used in a mod.";
    ptWords->sNote = "";
    const std::vector<std::string>& asUnknown = tMod.tNotes.asUnknown;
    if (!asUnknown.empty()) {
        ptWords->sNote = "It comes with ";
        for (size_t i = 0; i < asUnknown.size(); i++) {
            ptWords->sNote += (i == 0 ? "" : i + 1 == asUnknown.size() ? " and " : ", ") + asUnknown[i];
        }
        ptWords->sNote += std::string(", which can't run here. If the mod needs ") + (asUnknown.size() == 1 ? "it" : "them") +
                          ", it may not work properly.";
    }
    if (tMod.tNotes.bDataLeftOut) {
        ptWords->sNote += (asUnknown.empty() ? "" : "\n") + std::string("The loose files in its data folder are left out.");
    }
}

void SayModRefused(From eFrom, const ModVerdict& tVerdict, Words* ptWords) {
    ptWords->sNote = "Nothing was added.";
    if (tVerdict.eDo == ModVerdict::Do::Windows) {
        ptWords->sTitle = "This mod needs Windows";
        ptWords->sText = "It has its own program file (" + tVerdict.sWhat + "), which can't run on Android.";
        ptWords->sNote = "Mods made only of data files work, such as Median XL 2012. Nothing was added.";
        return;
    }
    ptWords->sTitle = "This mod is not supported yet";
    switch (tVerdict.eWhy) {
        case ModVerdict::Why::OwnArchives:
            ptWords->sText = "It has archives of its own beside its patch, which D2Pocket can't open yet.";
            break;
        case ModVerdict::Why::OldCore:
            ptWords->sText = "It is made for a version of Diablo II before 1.10.";
            break;
        case ModVerdict::Why::OnlyData:
            ptWords->sText = "It has only a loose data folder and no patch_d2.mpq. D2Pocket can't read loose files yet.";
            break;
        case ModVerdict::Why::Zip:
            ptWords->sTitle = "This is a .zip file";
            ptWords->sText = std::string("Unpack it first, then ") + (eFrom == From::Pc ? "drag in" : "choose") + " the folder.";
            break;
        case ModVerdict::Why::None:
        case ModVerdict::Why::NoMod:
            ptWords->sTitle = "No mod found in there";
            ptWords->sText = "Look for the folder with patch_d2.mpq in it.";
            break;
    }
}

const char* ModNameProblem(ModName eName) {
    switch (eName) {
        case ModName::Ok: return "";
        case ModName::Empty: return "Give the mod a name.";
        case ModName::TooLong: return "This name is too long. 40 letters are the most.";
        case ModName::BadLetter: return "This name has a character in it that can't be used.";
        case ModName::Taken: return "You already have a mod with this name.";
    }
    return "";
}

const char* ModAddProblem(ModResult eResult) {
    switch (eResult) {
        case ModResult::Ok: return "";
        case ModResult::BadName: return "This name can't be used.";
        case ModResult::NotThere:
        case ModResult::NothingLeft: return "The mod's files are not here any more. Send them again.";
        case ModResult::Damaged: return "One of the mod's files is damaged. Send the mod again.";
        case ModResult::Full: return "There is not enough space on this phone. Delete something you don't need, then try again.";
        case ModResult::Failed: return "This phone could not save the mod. Restart the phone, then try again.";
    }
    return "";
}

}  // namespace PhoneSetup

#endif  // !defined(_WIN32)
