// PhoneSetup: the mods (ModLibrary.h).
// The build looks for the next include to leave d2_platform.h out of this unit (_reads_host in cmake/*-modern.cmake):
// its Winsock names clash with the host's sockets.
#if 0
#include "Source/StormMac/Win32Posix/Win32PosixHost.h"
#endif
#if !defined(_WIN32)

#include "Source/StormMac/Win32Posix/ModLibrary.h"
#include "Source/StormMac/Win32Posix/PhoneSetupInternal.h"

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>

namespace PhoneSetup {

namespace {

constexpr int64_t kMaxSmallFile = 65536;

// False when it is not there, is no plain file or is too large for one of ours.
bool ReadSmallFile(const std::string& sPath, std::string* psText) {
    int nFd;
    do {
        nFd = open(sPath.c_str(), O_RDONLY | O_NONBLOCK | O_NOFOLLOW | O_CLOEXEC);
    } while (nFd < 0 && errno == EINTR);
    if (nFd < 0) {
        return false;
    }
    struct stat tStat;
    bool bOk = fstat(nFd, &tStat) == 0 && S_ISREG(tStat.st_mode) && tStat.st_size <= kMaxSmallFile;
    if (bOk) {
        psText->resize(static_cast<size_t>(tStat.st_size));
        bOk = ReadAt(nFd, 0, &(*psText)[0], psText->size());
    }
    close(nFd);
    return bOk;
}

// The next line of the form "Key=value"; others are passed over. False at the end, and at a line that was cut off.
bool NextValue(const std::string& sText, size_t* pnAt, std::string* psKey, std::string* psValue) {
    for (;;) {
        const size_t nEnd = sText.find('\n', *pnAt);
        if (nEnd == std::string::npos) {
            return false;
        }
        const std::string sLine = sText.substr(*pnAt, nEnd - *pnAt);
        *pnAt = nEnd + 1;
        const size_t nEquals = sLine.find('=');
        if (nEquals != std::string::npos) {
            *psKey = sLine.substr(0, nEquals);
            *psValue = sLine.substr(nEquals + 1);
            return true;
        }
    }
}

bool ParseSize(const std::string& s, int64_t* pn) {
    if (s.empty() || s.size() > 18 || s.find_first_not_of("0123456789") != std::string::npos) {
        return false;
    }
    *pn = 0;
    for (const char c : s) {
        *pn = *pn * 10 + (c - '0');
    }
    return true;
}

bool IsHash(const std::string& s) { return s.size() == 64 && s.find_first_not_of("0123456789abcdef") == std::string::npos; }

bool ParseArchives(const std::string& sList, std::vector<ModIni::Archive>* paArchives) {
    for (size_t nAt = 0; nAt <= sList.size();) {
        const size_t nEnd = std::min(sList.find(',', nAt), sList.size());
        const std::string sOne = sList.substr(nAt, nEnd - nAt);
        const size_t nColon = sOne.find(':');
        nAt = nEnd + 1;
        ModIni::Archive tOne;
        tOne.nFile = FindFile(sOne.substr(0, nColon));
        const bool bTwice = std::any_of(paArchives->begin(), paArchives->end(),
                                        [&](const ModIni::Archive& t) { return t.nFile == tOne.nFile; });
        if (nColon == std::string::npos || tOne.nFile < 0 || bTwice || !ParseSize(sOne.substr(nColon + 1), &tOne.nSize)) {
            return false;
        }
        paArchives->push_back(tOne);
    }
    return true;
}

}  // namespace

// ---- places ----

std::string GameDataDir(const ModPlace& tPlace, const std::string& sId) {
    return sId.empty() ? tPlace.sDataDir : IsModId(sId) ? tPlace.sDataDir + "/" + kModsFolder + "/" + sId : "";
}

std::string GamePlayerDir(const ModPlace& tPlace, const std::string& sId) {
    return sId.empty() ? tPlace.sSharedDir : IsModId(sId) ? tPlace.sSharedDir + "/" + kModsFolder + "/" + sId : "";
}

std::string GameSaveDir(const ModPlace& tPlace, const std::string& sId) {
    const std::string sDir = GamePlayerDir(tPlace, sId);
    return sDir.empty() ? "" : sDir + "/Save";
}

std::string GameBackupDir(const ModPlace& tPlace, const std::string& sId) {
    const std::string sDir = GamePlayerDir(tPlace, sId);
    return sDir.empty() ? "" : sDir + "/Save backup";
}

std::string IncomingDir(const ModPlace& tPlace) { return tPlace.sDataDir + "/" + kModsFolder + "/.new"; }

// ---- the small files ----

bool ParseModIni(const std::string& sText, ModIni* ptIni) {
    ModIni tNew;
    bool bVersion = false, bArchives = false, bSha = false;
    std::string sKey, sValue;
    for (size_t nAt = 0; NextValue(sText, &nAt, &sKey, &sValue);) {
        if (sKey == "Version") {
            bVersion = sValue == "1";
        } else if (sKey == "Name") {
            tNew.sName = sValue;
        } else if (sKey == "Archives") {
            tNew.aArchives.clear();
            bArchives = ParseArchives(sValue, &tNew.aArchives);
        } else if (sKey == "PatchSha") {
            tNew.sPatchSha = sValue;
            bSha = sValue.empty() || IsHash(sValue);
        }
    }
    if (!bVersion || tNew.sName.empty() || !bArchives || !bSha) {
        return false;
    }
    *ptIni = tNew;
    return true;
}

std::string ModIniText(const ModIni& tIni) {
    std::string sArchives;
    for (const ModIni::Archive& tOne : tIni.aArchives) {
        sArchives += (sArchives.empty() ? "" : ",") + std::string(kFiles[tOne.nFile].szName) + ":" +
                     std::to_string(tOne.nSize);
    }
    return "Version=1\nName=" + tIni.sName + "\nArchives=" + sArchives + "\nPatchSha=" + tIni.sPatchSha + "\n";
}

bool ReadModIni(const ModPlace& tPlace, const std::string& sId, ModIni* ptIni) {
    std::string sText;
    return IsModId(sId) && ReadSmallFile(GameDataDir(tPlace, sId) + "/mod.ini", &sText) && ParseModIni(sText, ptIni);
}

// ---- the list ----

int CountCharacters(const std::string& sSaveDir) {
    int nCount = 0;
    if (DIR* pDir = opendir(sSaveDir.c_str())) {
        while (const dirent* pEntry = readdir(pDir)) {
            const size_t nLength = strlen(pEntry->d_name);
            nCount += nLength > 4 && strcasecmp(pEntry->d_name + nLength - 4, ".d2s") == 0;
        }
        closedir(pDir);
    }
    return nCount;
}

bool IsInstalled(const ModPlace& tPlace, const std::string& sId) {
    ModIni tIni;
    const std::string sDir = GameDataDir(tPlace, sId);
    return ReadModIni(tPlace, sId, &tIni) &&
           std::all_of(tIni.aArchives.begin(), tIni.aArchives.end(), [&](const ModIni::Archive& tOne) {
               int64_t nSize = 0;
               return CheckFile(sDir, tOne.nFile, &nSize) == FileState::Whole && nSize == tOne.nSize;
           });
}

bool MayStart(const ModPlace& tPlace, const std::string& sChoice) {
    if (!sChoice.empty()) {
        return sChoice == kDiablo2Choice || IsInstalled(tPlace, sChoice);
    }
    const std::vector<GameInfo> aGames = ListGames(tPlace);
    return std::none_of(aGames.begin(), aGames.end(),
                        [](const GameInfo& t) { return !t.sId.empty() && t.bInstalled; });
}

OriginalsHere LookAtOriginals(const std::string& sDataDir) {
    OriginalsHere aHere;
    for (int i = 0; i < kFileCount; i++) {
        OriginalHere& t = aHere[static_cast<size_t>(i)];
        t.bWhole = ArchiveTail(sDataDir, i, &t.nSize, &t.nTail, &t.nCrc);
    }
    return aHere;
}

// ---- stubs, W1's to fill ---- with them there are no mods, none can be added, and nothing is written

bool ReadModState(const ModPlace& /*tPlace*/, const std::string& /*sId*/, ModState* ptState) {
    *ptState = ModState();
    return false;
}

bool WriteModState(const ModPlace& /*tPlace*/, const std::string& /*sId*/, const ModState& /*tState*/) { return false; }

bool NotePlayed(const ModPlace& /*tPlace*/, const std::string& /*sId*/) { return true; }

std::vector<GameInfo> ListGames(const ModPlace& tPlace) {
    GameInfo tDiablo;
    tDiablo.sName = "Diablo II";
    tDiablo.nCharacters = CountCharacters(GameSaveDir(tPlace, ""));
    return {tDiablo};
}

const KnownPatch* FindKnownPatch(const std::string& /*sSha*/) { return nullptr; }

bool LimitsOf(const ModPlace& /*tPlace*/, const std::string& sId, SaveLimits* ptLimits) {
    *ptLimits = SaveLimits();
    return sId.empty();
}

BackupLabel LabelOf(const ModPlace& /*tPlace*/, const std::string& /*sId*/) { return {kBackupApp, "Diablo II", ""}; }

ModVerdict JudgeMod(const ModSource& /*tSource*/, const std::vector<int>& /*aSame*/, const OriginalsHere& /*aHere*/) {
    return ModVerdict();
}

Incoming LookAtIncoming(const ModPlace& /*tPlace*/, IncomingMod* /*ptMod*/) { return Incoming::None; }

ModResult StartIncoming(const ModPlace& /*tPlace*/, const IncomingMod& /*tMod*/) { return ModResult::Failed; }

ModResult FinishIncoming(const ModPlace& /*tPlace*/) { return ModResult::NotThere; }

ModResult DropIncoming(const ModPlace& /*tPlace*/) { return ModResult::NotThere; }

ModName CheckModName(const ModPlace& /*tPlace*/, const std::string& sName) {
    return sName.empty() ? ModName::Empty : ModName::Ok;
}

std::string SuggestModName(const IncomingMod& tMod) { return tMod.tNotes.sName.empty() ? "My mod" : tMod.tNotes.sName; }

std::string MakeModId(const ModPlace& /*tPlace*/, const std::string& /*sName*/) { return "mod"; }

ModResult AddMod(const ModPlace& /*tPlace*/, const std::string& /*sName*/, std::string* /*psId*/) {
    return ModResult::NotThere;
}

bool RemoveMod(const ModPlace& /*tPlace*/, const std::string& /*sId*/) { return false; }

void TidyMods(const ModPlace& /*tPlace*/) {}

std::vector<MovedCharacter> ReadMoved(const ModPlace& /*tPlace*/, const std::string& /*sId*/) { return {}; }

bool MergeMoved(const ModPlace& /*tPlace*/, const std::string& /*sId*/, const std::vector<MovedCharacter>& /*aMoved*/) {
    return false;
}

bool MarkOpened(const ModPlace& /*tPlace*/, const std::string& /*sId*/, const std::string& /*sName*/, uint32_t /*nCrc*/) {
    return true;
}

}  // namespace PhoneSetup

#endif  // !defined(_WIN32)
