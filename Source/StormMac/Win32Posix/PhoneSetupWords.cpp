// PhoneSetup: the words for the player that both ways of getting the files use (PhoneSetupWords.h).
// The build looks for the next include to leave d2_platform.h out of this unit (_reads_host in cmake/*-modern.cmake):
// its Winsock names clash with the host's sockets.
#if 0
#include "Source/StormMac/Win32Posix/Win32PosixHost.h"
#endif
#if !defined(_WIN32)

#include "Source/StormMac/Win32Posix/PhoneSetupWords.h"

#include <errno.h>
#include <stdio.h>
#include <strings.h>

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

// ---- characters and the shared stash ----

namespace {

// 9766 as "9,766".
std::string Number(int64_t n) {
    std::string s = std::to_string(n);
    for (int nAt = static_cast<int>(s.size()) - 3; nAt > 0; nAt -= 3) {
        s.insert(static_cast<size_t>(nAt), ",");
    }
    return s;
}

// "Bram", "Bram and Cora", "Bram, Cora and Dora"
std::string NameList(const std::vector<std::string>& as) {
    std::string s;
    for (size_t i = 0; i < as.size(); i++) {
        s += (i == 0 ? "" : i + 1 == as.size() ? " and " : ", ") + as[i];
    }
    return s;
}

struct Day {
    std::string sOn;     // "as on Monday"
    std::string sSince;  // "since Monday"
};

Day DayOf(uint32_t nDos, time_t nNow) {
    static const char* const kDays[] = {"Sunday", "Monday", "Tuesday", "Wednesday", "Thursday", "Friday", "Saturday"};
    static const char* const kMonths[] = {"January", "February", "March",     "April",   "May",      "June",
                                          "July",    "August",   "September", "October", "November", "December"};
    struct tm t = {}, tNow = {};
    const uint32_t nDate = nDos >> 16, nMonth = nDate >> 5 & 15, nDay = nDate & 31;
    if (nMonth < 1 || nMonth > 12 || nDay < 1 || !localtime_r(&nNow, &tNow)) {
        return {"on the day of the backup", "then"};
    }
    t.tm_year = static_cast<int>(nDate >> 9) + 80;
    t.tm_mon = static_cast<int>(nMonth) - 1;
    t.tm_mday = static_cast<int>(nDay);
    t.tm_hour = tNow.tm_hour = 12;  // whole days apart, whatever the clock was changed by
    tNow.tm_min = tNow.tm_sec = 0;
    t.tm_isdst = tNow.tm_isdst = -1;
    const std::string sDate = std::to_string(nDay) + " " + kMonths[nMonth - 1] + " " + std::to_string(t.tm_year + 1900);
    const double dDays = difftime(mktime(&tNow), mktime(&t)) / 86400;
    if (dDays > -0.5 && dDays < 0.5) {
        char szTime[16];
        snprintf(szTime, sizeof(szTime), "%u:%02u", nDos >> 11 & 31, nDos >> 5 & 63);
        return {std::string("at ") + szTime + " today", std::string(szTime) + " today"};
    }
    if (dDays > 0 && dDays < 6.5) {
        return {std::string("on ") + kDays[t.tm_wday], kDays[t.tm_wday]};
    }
    return {"on " + sDate, sDate};
}

}  // namespace

std::string SaveKeptText(const std::string& sName) {
    if (IsKeptFolder(sName)) {
        return "A file that was put into the save folder while a restore was waiting was in its way. It was kept in the folder " + sName + ".";
    }
    if (IsKeptInPlay(sName)) {
        return "The files of " + sName.substr(1) + " or the shared stash were changed outside the game during a Wi-Fi game. What was there was kept. "
               "The game may have saved over it since.";
    }
    return "The last save" + (sName.empty() ? "" : " of " + sName) +
           " could not be completed, because its files can't be read or were changed outside the game. The files are as you left them. "
           "The unfinished save was kept.";
}

std::string UnfinishedText(const OpenSaves& tSaves) {
    if (tSaves.IsWhole()) {
        return "";
    }
    if (tSaves.IsTooNew()) {
        return "Please update D2Pocket. The last save was made with a newer version. Nothing is lost.";
    }
    return UnfinishedText(tSaves.Error());
}

std::string UnfinishedText(int nError) {
    switch (nError) {
        case ENOSPC:
        case EDQUOT: return "There is not enough free space to finish the last save. Free some space and try again. Nothing is lost.";
#if D2_WIFI_PLAY
        case EWOULDBLOCK:
            return "The game is still open. Go back to it and leave to the title menu, or close it. Until then characters and the shared stash "
                   "can’t be changed, also while you play over Wi-Fi or while “Join again” is open.";
#else
        case EWOULDBLOCK: return "The game is still running. Close it and try again.";
#endif
        case ENOTSUP: return "Please update D2Pocket. A backup was being restored with a newer version. Nothing is lost.";
    }
    return "The last save could not be finished, because this phone could not write or read its files. Restart the phone and try "
           "again. Nothing is lost.";
}

std::string MayBeOlderText(const std::string& sName, const OpenSaves& tSaves) {
    const int nError = tSaves.Error();
    if (tSaves.IsTooNew() || nError == ENOTSUP) {
        return UnfinishedText(tSaves);
    }
    const bool bSpace = nError == ENOSPC || nError == EDQUOT;
    return sName + " can’t be downloaded yet: the last save or a restore is not finished, so this could be an older save. " +
           (bSpace ? "Free some space, then start the game once: that finishes it. Nothing is lost."
                   : "Start the game once: that finishes it. If it doesn’t help, restart the phone and try again. Nothing is lost.");
}

std::string PcSizeText(int64_t nBytes) {
    return nBytes <= 8192 ? "" : "Too large for a PC: " + Number(nBytes) + " bytes, the original opens up to 8,192. Moving items "
                                 "to the shared stash makes it smaller.";
}

std::string BackupFaultText(BackupFault eFault, const std::string& sGame) {
    switch (eFault) {
        case BackupFault::None:
        case BackupFault::NoStash: return "";
        case BackupFault::Broken: return "This backup is damaged or was changed, so nothing was taken from it.";
        case BackupFault::OtherGame: return "This backup is not from " + sGame + ", so it can’t be restored.";
        case BackupFault::NoCharacters: return "None of the characters in this backup can be read, so nothing was taken from it.";
        case BackupFault::StashDamaged: return "The shared stash in this backup is damaged, so it can’t be restored.";
        case BackupFault::StashTooNew:
            return "The shared stash in this backup was saved by a newer D2Pocket. Update D2Pocket on your phone to restore it.";
        case BackupFault::StashTooLarge: return "The shared stash in this backup is too large, so it can’t be restored.";
    }
    return "";
}

static const char* const kKinds[] = {"softcore", "hardcore"};

RestoreWords AskRestore(const Backup& tBackup, const Beside& tBeside, time_t nNow) {
    const Day tDay = DayOf(tBackup.nTime, nNow);
    RestoreWords t;
    bool bStash = false, bReplaced = false;
    std::vector<std::string> asKinds;
    for (int i = 0; i < 2; i++) {
        const std::string sKind = kKinds[i];
        const bool bThere = tBeside.abStash[static_cast<size_t>(i)];
        switch (tBackup.aeStash[static_cast<size_t>(i)]) {
            case StashThen::Unknown: break;
            case StashThen::File:
                bStash = true;
                bReplaced = bReplaced || bThere;
                if (tBeside.abNoAccess[static_cast<size_t>(i)]) {
                    t.asNotes.push_back("The shared stash on your phone for " + sKind + " characters can’t be read. It is replaced.");
                }
                break;
            case StashThen::None:
                if (bThere) {
                    t.asNotes.push_back("There was no shared stash for " + sKind + " characters " + tDay.sOn +
                                        ". The one on your phone is removed, with all its items.");
                }
                break;
            case StashThen::Unsaid:
                if (bThere) {
                    t.asNotes.push_back("This backup does not say whether there was a shared stash for " + sKind +
                                        " characters, so the one on your phone stays as it is.");
                }
                break;
        }
    }
    t.sWhole = std::string("The characters in this backup") + (bStash ? " and the shared stash are as " : " are as ") + tDay.sOn + "." +
               (bReplaced ? " What you put into the shared stash since " + tDay.sSince + " is replaced." : "");
    t.sOnly = "The shared stash stays as it is now. Items you moved between a character and the shared stash since " + tDay.sSince +
              " may then exist twice or be missing.";
    const auto Warning = [](const std::vector<std::string>& as) {
        const std::string sWho = as.size() == 1 ? as[0] : "they";
        return " Items that " + sWho + " took from the shared stash may then exist twice, and items " + sWho + " put there may be missing.";
    };
    if (!tBeside.asNewer.empty()) {
        const bool bOne = tBeside.asNewer.size() == 1;
        t.asNotes.push_back(NameList(tBeside.asNewer) + (bOne ? " is newer than this backup and stays as is." : " are newer than this backup and stay as they are.") +
                            Warning(tBeside.asNewer));
    }
    std::vector<std::string> asGone;
    for (const std::string& s : tBackup.asLeftOut) {
        if (std::none_of(tBeside.asLeftOut.begin(), tBeside.asLeftOut.end(), [&](const std::string& sHere) { return strcasecmp(s.c_str(), sHere.c_str()) == 0; })) {
            asGone.push_back(s);
        }
    }
    if (!tBeside.asLeftOut.empty()) {
        t.asNotes.push_back(NameList(tBeside.asLeftOut) + " can’t be read in this backup, so " +
                            (tBeside.asLeftOut.size() == 1 ? "the one on your phone stays as is." : "the ones on your phone stay as they are.") +
                            Warning(tBeside.asLeftOut));
    }
    if (!asGone.empty()) {
        t.asNotes.push_back(NameList(asGone) + " can’t be read in this backup and " + (asGone.size() == 1 ? "is" : "are") + " left out.");
    }
    return t;
}

std::string TwiceText(const std::vector<std::string>& asTwice) {
    return asTwice.empty() ? "" : NameList(asTwice) + " are the same name to a backup, so it can’t hold both. Download them one by one, "
                                  "then delete one of them in the game.";
}

std::string SeveralText(const std::vector<std::string>& asSeveral) {
    if (asSeveral.empty()) {
        return "";
    }
    return "Your phone has " + NameList({asSeveral.begin() + 1, asSeveral.end()}) + ", and it is not clear which of them " + asSeveral[0] +
           " would replace. Nothing was changed. Download them one by one, then delete all but one of them in the game.";
}

std::string NotTakenText(const OpenSaves& tSaves, const std::string& sSaveDir, const std::string& sName) {
    const std::string s = UnfinishedText(tSaves);
    return s.empty() ? SeveralText(SeveralHere(sSaveDir, sName)) : s;
}

std::string RestoreResultText(RestoreResult eResult, const Backup& tBackup, const Beside& tBeside) {
    switch (eResult) {
        case RestoreResult::Done: {
            const bool bStash = tBackup.aeStash[0] == StashThen::File || tBackup.aeStash[1] == StashThen::File;
            std::string s = tBackup.asNames.empty() ? "The shared stash is back."
                            : bStash                ? "The characters and the shared stash are back."
                                                    : "The characters are back.";
            for (size_t i = 0; i < 2; i++) {
                if (tBackup.aeStash[i] == StashThen::None && tBeside.abStash[i]) {
                    s += std::string(" There was no shared stash for ") + kKinds[i] + " characters then, so the one on your phone was removed.";
                }
            }
            return s;
        }
        case RestoreResult::Later:
            return "The backup is on your phone, but not everything could be put in place yet. That is done when you next open D2Pocket. "
                   "Until then no character can be played.";
        case RestoreResult::NoSpace: return "There is not enough room on your phone, so nothing was changed.";
        case RestoreResult::Failed: return "Your phone could not read or write the files, so nothing was changed.";
    }
    return "";
}

std::string LossText(int nCharacters, const StashCount& tStash) {
    std::string s = nCharacters < 0 ? "characters that can’t be counted" : nCharacters == 0 ? "" : Number(nCharacters) + (nCharacters == 1 ? " character" : " characters");
    if (!tStash.bThere) {
        return s;
    }
    s += (s.empty() ? "" : " and ") + std::string("a shared stash");
    if (tStash.bRead) {
        s += tStash.nItems > 0 ? " with " + Number(tStash.nItems) + (tStash.nItems == 1 ? " item" : " items")
                               : " with " + Number(tStash.nGold) + " gold";
    }
    return s;
}

#if D2_WIFI_PLAY
// ---- saves of Wi-Fi games ----

static std::string AgeText(int64_t nSince, int64_t nNow) {
    const int64_t nHours = std::max<int64_t>(nNow - nSince, 0) / 3600, nDays = nHours / 24;
    if (nHours == 0) {
        return "Less than an hour old";
    }
    const int64_t n = nDays ? nDays : nHours;
    return Number(n) + (nDays ? " day" : " hour") + (n == 1 ? "" : "s") + " old";
}

std::string KeptText(const std::string& sName, const std::string& sHost, const std::string& sGame, int64_t nSince, int64_t nNow) {
    return sName + ", for " + sHost + "’s guest in " + sGame + ". " + AgeText(nSince, nNow) + ".";
}

std::string AskDeleteKept(const std::string& sName, const std::string& sHost) {
    return "Delete the save of " + sName + "? It belongs to the player who was " + sHost + "’s guest, and may not have reached their phone yet. "
           "Without it that player keeps their older " + sName + " and loses what " + sName + " won since then. Items that were traded in that "
           "time may then exist twice or be gone. This can’t be undone.";
}

std::string KeptUnknownText(int nError) {
    return nError == EWOULDBLOCK ? "Your phone may also keep saves from Wi-Fi games. Close the game to see them here."
                                 : "Your phone may also keep saves from Wi-Fi games, but can’t read them now. Restart the phone and try again. If that "
                                   "doesn’t help, update D2Pocket.";
}

const char* const kKeptDamaged =
    "A file with saves from Wi-Fi games is damaged. Players who were your guests may not get their newest save from it.";
const char* const kKeptGone = "This save is not on your phone any more.";
const char* const kKeptStays = "Your phone could not delete this save. It may have no free space left. Free some space or restart the phone, then try again.";

std::string NoteText(const std::string& sHost, const std::string& sName, bool bStash) {
    return sHost + "’s phone may still keep a newer " + sName + (bStash ? " and a newer shared stash" : "") + ". Join " + sHost +
           "’s game again first to get " + (bStash ? "them" : "it") + ". Otherwise items may exist twice or be missing.";
}

const char* const kNotesUnread =
    "Your phone can’t read all of its notes about Wi-Fi games. Another phone may still keep a newer save of your characters.";

AsideWords SayAside(const std::string& sName, const std::string& sGame, bool bStash, int64_t nSince, int64_t nNow) {
    const std::string sWhat = sName + (bStash ? " and the shared stash" : "");
    AsideWords t;
    t.sText = sWhat + (sGame.empty() ? "" : " of " + sGame) + ", from a Wi-Fi game you hosted. " + AgeText(nSince, nNow) +
              ". Put aside, because the files on your phone had changed.";
    t.sRestore = "Bring back " + sWhat + " from this save? " + (bStash ? "They replace the ones" : "It replaces the one") +
                 " on your phone, and a copy of what is there now is kept inside D2Pocket, where a file manager or a cable can’t get to it. "
                 "Use “Download all” first if you may want it back. " +
                 (bStash ? "Items that other characters moved to or from the shared stash since then may exist twice or be missing."
                         : "The shared stash stays as it is now, so items that " + sName + " moved to or from it since then may exist twice or be missing.") +
                 " If you brought it back before, items that you moved or traded since then may exist twice.";
    t.sDelete = "Delete this save of " + sWhat + "? You lose what is only in this save. The files you play with stay as they are. This can’t be undone.";
    return t;
}

AsideWords SayDamagedAside(const std::string& sGame, int64_t nSince, int64_t nNow) {
    AsideWords t;
    t.sText = "A damaged file with saves from Wi-Fi games in " + sGame + ". " + AgeText(nSince, nNow) +
              ". Your phone can’t read it. Your newest save from that game, or a guest’s, may be missing.";
    t.sDelete = "Delete this damaged file? Then nobody can try to repair it any more. The files you play with stay as they are. This can’t be undone.";
    return t;
}

static std::string LocalTime(int64_t nWhen, const char* szFormat) {
    const time_t n = static_cast<time_t>(nWhen);
    struct tm t = {};
    char sz[64];
    return localtime_r(&n, &t) && strftime(sz, sizeof(sz), szFormat, &t) ? sz : "";
}
AsideWords SayCopy(const CopyFacts& t) {
    const std::string sKind = std::string("the shared stash for ") + kKinds[t.bHardcore] + " characters";
    const std::string sWhat = !t.bCharacter ? sKind : t.sName + (t.bStash ? " and " + sKind : "");
    const std::string sOf = t.sGame.empty() ? "" : " of " + t.sGame, sDay = LocalTime(t.nWhen, "%d %B %Y, %H:%M");
    const std::string sWhen = sDay.substr(sDay[0] == '0');
    AsideWords tWords;
    if (!t.bWhole) {
        tWords.sText = t.sName + sOf + ", " + sWhen + ". This copy is damaged or not complete, so it can’t be brought back.";
        return tWords;
    }
    tWords.sText = (t.bCharacter ? sWhat : "T" + sWhat.substr(1)) + sOf + ", " + sWhen + "." +
                   (!t.bCharacter ? " " + t.sName + " was not on your phone then." : t.bStash ? "" : " Without a shared stash.");
    const std::string sTwice = " may exist twice or be missing.";
    tWords.sRestore = "Bring back " + sWhat + " as of " + sWhen + "? " + (t.bCharacter && t.bStash ? "They replace the ones" : "It replaces the one") +
                      " on your phone, and a copy of what is there now is kept inside D2Pocket, where a file manager or a cable can’t get to it. "
                 "Use “Download all” first if you may want it back. " +
                      (!t.bCharacter ? "Your characters stay as they are now, so items that they moved to or from the shared stash since then" + sTwice
                       : t.bStash    ? "Items that other characters moved to or from the shared stash since then" + sTwice
                                     : "The shared stash stays as it is now, so items that " + t.sName + " moved to or from it since then" + sTwice) +
                      " So may items that were traded in Wi-Fi games since then.";
    return tWords;
}
const char* const kOlderCopies = "Only the newest 100 copies are shown. Older ones are still on your phone.";
std::string CopyFileName(const CopyFacts& t) {
    return (t.bCharacter ? t.sName : "Shared stash") + " " + LocalTime(t.nWhen, "%Y-%m-%d %H%M") + ".zip";
}
std::string AliveAgainText(const std::vector<std::string>& as) {
    return NameList(as) + (as.size() == 1 ? " has" : " have") + " died since this save was made. Death is final for a hardcore character: if you go on, you bring " +
           (as.size() == 1 ? as[0] : "them") + " back to life.";
}
std::string DeadInItText(const std::vector<std::string>& as) {
    return "In this save " + NameList(as) + (as.size() == 1 ? " is" : " are") + " dead, and can’t play.";
}
std::string MayHaveDiedText(const std::vector<std::string>& as) {
    return "If " + (as.size() == 1 ? as[0] : "one of " + NameList(as)) + " has died since this save was made, that death was final.";
}

const char* const kAskDeleteUsed =
    "Delete the save that was put aside? You have brought it back, so you don’t need it any more. If you keep it and bring it back again later, "
    "items may exist twice. Deleting can’t be undone.";
const char* const kAsideNoGame = "The mod of this save is not on your phone any more. Add the mod again first.";
const char* const kAsideUnread = "This D2Pocket can’t use this save, so nothing was changed.";
const char* const kAsideNotNow = "Your phone can’t read this save now. Nothing was changed. Restart the phone and try again.";
#endif

}  // namespace PhoneSetup

#endif  // !defined(_WIN32)
