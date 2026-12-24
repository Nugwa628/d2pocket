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
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <map>
#include <set>
#include <utility>

namespace PhoneSetup {

// For the test: asked before each change on the disk; an errno other than 0 makes that change fail.
int (*g_pfnModFault)() = nullptr;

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

bool MayChange() {
    const int nError = g_pfnModFault ? g_pfnModFault() : 0;
    if (nError != 0) {
        errno = nError;
    }
    return nError == 0;
}

// Not every file system syncs a folder; one that does not has no better way either.
void SyncFolder(const std::string& sDir) {
    const int nFd = MayChange() ? open(sDir.c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC) : -1;
    if (nFd >= 0) {
        fsync(nFd);
        close(nFd);
    }
}

bool WriteAndSync(int nFd, const std::string& sText) {
    for (size_t nAt = 0; nAt < sText.size();) {
        const ssize_t n = MayChange() ? write(nFd, sText.data() + nAt, sText.size() - nAt) : -1;
        if (n < 0 && errno == EINTR) {
            continue;
        }
        if (n <= 0) {
            return false;
        }
        nAt += static_cast<size_t>(n);
    }
    return MayChange() && fsync(nFd) == 0;
}

// By way of a second file, so that a break leaves the old one or the new one. False, with errno: the old one is there.
bool WriteSmallFile(const std::string& sPath, const std::string& sText) {
    const std::string sNew = sPath + ".new";
    if (sText.size() > static_cast<size_t>(kMaxSmallFile)) {
        errno = EFBIG;
        return false;
    }
    unlink(sNew.c_str());
    const int nFd = MayChange() ? open(sNew.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0644) : -1;
    if (nFd < 0) {
        return false;
    }
    bool bOk = WriteAndSync(nFd, sText);
    int nError = errno;
    close(nFd);
    if (bOk) {
        bOk = MayChange() && rename(sNew.c_str(), sPath.c_str()) == 0;
        nError = errno;
    }
    if (!bOk) {
        unlink(sNew.c_str());
        errno = nError;
        return false;
    }
    SyncFolder(sPath.substr(0, sPath.find_last_of('/')));
    return true;
}

bool Exists(const std::string& sPath) {
    struct stat tStat;
    return lstat(sPath.c_str(), &tStat) == 0;
}

bool IsFolder(const std::string& sPath) {
    struct stat tStat;
    return stat(sPath.c_str(), &tStat) == 0 && S_ISDIR(tStat.st_mode);
}

std::vector<std::string> ListFolder(const std::string& sDir) {
    std::vector<std::string> asNames;
    if (DIR* pDir = opendir(sDir.c_str())) {
        while (const dirent* pEntry = readdir(pDir)) {
            if (strcmp(pEntry->d_name, ".") != 0 && strcmp(pEntry->d_name, "..") != 0) {
                asNames.push_back(pEntry->d_name);
            }
        }
        closedir(pDir);
    }
    std::sort(asNames.begin(), asNames.end());
    return asNames;
}

std::string DataMods(const ModPlace& tPlace) { return tPlace.sDataDir + "/" + kModsFolder; }
std::string SharedMods(const ModPlace& tPlace) { return tPlace.sSharedDir + "/" + kModsFolder; }

bool SameText(const std::string& a, const std::string& b) {
    return a.size() == b.size() && strcasecmp(a.c_str(), b.c_str()) == 0;
}

// The next character of UTF-8, or -1 for a byte that is none, which is passed over.
int32_t NextLetter(const std::string& s, size_t* pnAt) {
    const auto Byte = [&](size_t n) { return n < s.size() ? static_cast<uint8_t>(s[n]) : 0; };
    const uint8_t nFirst = Byte((*pnAt)++);
    const int nMore = nFirst < 0x80 ? 0 : nFirst >> 5 == 6 ? 1 : nFirst >> 4 == 14 ? 2 : nFirst >> 3 == 30 ? 3 : -1;
    if (nMore <= 0) {
        return nMore == 0 ? nFirst : -1;
    }
    int32_t nLetter = nFirst & (0x3F >> nMore);
    for (int i = 0; i < nMore; i++) {
        const uint8_t nByte = Byte(*pnAt + static_cast<size_t>(i));
        if (nByte >> 6 != 2) {
            return -1;
        }
        nLetter = nLetter << 6 | (nByte & 0x3F);
    }
    const int32_t nLeast = nMore == 1 ? 0x80 : nMore == 2 ? 0x800 : 0x10000;
    if (nLetter < nLeast || nLetter > 0x10FFFF || (nLetter >= 0xD800 && nLetter < 0xE000)) {
        return -1;
    }
    *pnAt += static_cast<size_t>(nMore);
    return nLetter;
}

bool IsControl(int32_t nLetter) {
    return nLetter < 0x20 || (nLetter >= 0x7F && nLetter < 0xA0) || nLetter == 0x2028 || nLetter == 0x2029;
}

std::string Trimmed(const std::string& s) {
    const size_t nFirst = s.find_first_not_of(" \t\r\n");
    return nFirst == std::string::npos ? "" : s.substr(nFirst, s.find_last_not_of(" \t\r\n") + 1 - nFirst);
}

// A name from outside, made into UTF-8 without control characters and at most nMax characters long. A byte that is no
// UTF-8 is taken for Latin-1, as D2SE_SETUP.ini has it.
std::string CleanName(const std::string& s, size_t nMax) {
    std::string sOut;
    size_t nCount = 0;
    const std::string sIn = Trimmed(s);
    for (size_t nAt = 0; nAt < sIn.size() && nCount < nMax; nCount++) {
        const size_t nFrom = nAt;
        const int32_t nLetter = NextLetter(sIn, &nAt);
        const uint8_t nByte = static_cast<uint8_t>(sIn[nFrom]);
        if (nLetter < 0 && nByte >= 0xA0) {
            sOut += {static_cast<char>(0xC0 | nByte >> 6), static_cast<char>(0x80 | (nByte & 0x3F))};
        } else {
            sOut += IsControl(nLetter) ? " " : sIn.substr(nFrom, nAt - nFrom);
        }
    }
    return Trimmed(sOut);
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

// The game keeps skills and pictures in 15 bits.
bool ParseLimit(const std::string& s, int64_t nLeast, int64_t* pn) {
    int64_t n;
    if (!ParseSize(s, &n) || n < nLeast || n > 0x7FFF) {
        return false;
    }
    *pn = n;
    return true;
}

bool ParseCells(const std::string& s, std::array<uint32_t, 4>* paCells) {
    size_t nAt = 0;
    for (size_t i = 0; i < 4; i++) {
        const size_t nEnd = i < 3 ? s.find(',', nAt) : s.size();
        int64_t n;
        if (nEnd == std::string::npos || !ParseLimit(s.substr(nAt, nEnd - nAt), 0, &n)) {
            return false;
        }
        (*paCells)[i] = static_cast<uint32_t>(n);
        nAt = nEnd + 1;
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

bool ReadModState(const ModPlace& tPlace, const std::string& sId, ModState* ptState) {
    *ptState = ModState();
    std::string sText, sKey, sValue;
    if (!IsModId(sId) || !ReadSmallFile(GamePlayerDir(tPlace, sId) + "/state.ini", &sText)) {
        return false;
    }
    ModState t;
    bool bName = false, bStarting = false;
    int64_t nSkills = 0, nLevel = 0, nClassSkills = 0;
    bool bCells = false;
    for (size_t nAt = 0; NextValue(sText, &nAt, &sKey, &sValue);) {
        if (sKey == "Name") {
            bName = true;
            t.sName = sValue;
        } else if (sKey == "Starting") {
            bStarting = sValue == "0" || sValue == "1";
            t.bStarting = sValue == "1";
        } else if (sKey == "SkillCount") {
            ParseLimit(sValue, 1, &nSkills);
        } else if (sKey == "MapCells") {
            bCells = ParseCells(sValue, &t.tLimits.aMapCells);
        } else if (sKey == "MaxLevel") {
            ParseLimit(sValue, 1, &nLevel);
        } else if (sKey == "ClassSkills") {
            ParseLimit(sValue, 1, &nClassSkills);
        }
    }
    if (!bName || !bStarting) {
        return false;
    }
    t.bHasLimits = nSkills > 0 && bCells && nLevel > 0 && nLevel <= 255 && nClassSkills > 0 && nClassSkills <= 255;
    if (t.bHasLimits) {
        t.tLimits.nSkillCount = static_cast<uint32_t>(nSkills);
        t.tLimits.nMaxLevel = static_cast<int>(nLevel);
        t.tLimits.nClassSkills = static_cast<uint32_t>(nClassSkills);
    } else {
        t.tLimits = SaveLimits();
    }
    *ptState = t;
    return true;
}

bool WriteModState(const ModPlace& tPlace, const std::string& sId, const ModState& tState) {
    if (!IsModId(sId) || tState.sName.find('\n') != std::string::npos) {
        return false;
    }
    std::string s = "Name=" + tState.sName + "\nStarting=" + (tState.bStarting ? "1" : "0") + "\n";
    if (tState.bHasLimits) {
        const SaveLimits& t = tState.tLimits;
        s += "SkillCount=" + std::to_string(t.nSkillCount) + "\nMapCells=" + std::to_string(t.aMapCells[0]) + "," +
             std::to_string(t.aMapCells[1]) + "," + std::to_string(t.aMapCells[2]) + "," +
             std::to_string(t.aMapCells[3]) + "\nMaxLevel=" + std::to_string(t.nMaxLevel) +
             "\nClassSkills=" + std::to_string(t.nClassSkills) + "\n";
    }
    return WriteSmallFile(GamePlayerDir(tPlace, sId) + "/state.ini", s);
}

// The choice that games.ini names, or "".
static std::string ReadPlayed(const ModPlace& tPlace) {
    std::string sText, sKey, sValue, sLast;
    if (ReadSmallFile(SharedMods(tPlace) + "/games.ini", &sText)) {
        for (size_t nAt = 0; NextValue(sText, &nAt, &sKey, &sValue);) {
            if (sKey == "Last") {
                sLast = sValue == kDiablo2Choice || IsModId(sValue) ? sValue : "";
            }
        }
    }
    return sLast;
}

bool NotePlayed(const ModPlace& tPlace, const std::string& sId) {
    if (!sId.empty() && !IsModId(sId)) {
        return false;
    }
    const std::string sChoice = sId.empty() ? kDiablo2Choice : sId;
    return !IsFolder(SharedMods(tPlace)) || ReadPlayed(tPlace) == sChoice ||
           WriteSmallFile(SharedMods(tPlace) + "/games.ini", "Last=" + sChoice + "\n");
}

// ---- the list ----

// The ids that have a folder in either half, in order.
static std::set<std::string> ModFolders(const ModPlace& tPlace) {
    std::set<std::string> asIds;
    for (const std::string& sMods : {DataMods(tPlace), SharedMods(tPlace)}) {
        for (const std::string& sName : ListFolder(sMods)) {
            if (IsModId(sName) && IsFolder(sMods + "/" + sName)) {
                asIds.insert(sName);
            }
        }
    }
    return asIds;
}

// The player's name for it; the id when no file has it any more.
static std::string NameOf(const ModPlace& tPlace, const std::string& sId) {
    ModIni tIni;
    ModState tState;
    if (ReadModIni(tPlace, sId, &tIni)) {
        return tIni.sName;
    }
    return ReadModState(tPlace, sId, &tState) && !tState.sName.empty() ? tState.sName : sId;
}

std::vector<GameInfo> ListGames(const ModPlace& tPlace) {
    const std::string sLast = ReadPlayed(tPlace);
    GameInfo tDiablo;
    tDiablo.sName = "Diablo II";
    tDiablo.nCharacters = CountCharacters(GameSaveDir(tPlace, ""));
    tDiablo.bPlayedLast = sLast == kDiablo2Choice;
    std::vector<GameInfo> aGames = {tDiablo};
    for (const std::string& sId : ModFolders(tPlace)) {
        GameInfo t;
        ModState tState;
        ModIni tIni;
        const bool bState = ReadModState(tPlace, sId, &tState);
        t.sId = sId;
        t.bInstalled = IsInstalled(tPlace, sId);
        t.nCharacters = CountCharacters(GameSaveDir(tPlace, sId));
        if (!t.bInstalled && !bState && t.nCharacters == 0) {
            continue;
        }
        t.sName = NameOf(tPlace, sId);
        if (t.bInstalled && ReadModIni(tPlace, sId, &tIni)) {
            t.sPatchSha = tIni.sPatchSha;
            for (const ModIni::Archive& tOne : tIni.aArchives) {
                t.nBytes += tOne.nSize;
            }
        }
        t.bStarting = tState.bStarting;
        t.bPlayedLast = sLast == sId;
        aGames.push_back(t);
    }
    std::stable_sort(aGames.begin() + 1, aGames.end(), [](const GameInfo& a, const GameInfo& b) {
        return strcasecmp(a.sName.c_str(), b.sName.c_str()) < 0;
    });
    return aGames;
}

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

// ---- known patches and limits ----

const KnownPatch* FindKnownPatch(const std::string& sSha) {
    // skills.txt has 1038 rows and the row MaxLvl of experience.txt says 120; the map's pictures are the originals' own.
    static const KnownPatch kKnown[] = {
        {"5a9da6ea9aa0cf229a011407a1ece89f56652fb7079c4328ffb4e6b7696b1f9b",
         "Median XL 2012",
         {1038, {{1499, 40, 4, 6}}, 120, 30}},
    };
    for (const KnownPatch& t : kKnown) {
        if (sSha == t.szSha) {
            return &t;
        }
    }
    return nullptr;
}

bool LimitsOf(const ModPlace& tPlace, const std::string& sId, SaveLimits* ptLimits) {
    *ptLimits = SaveLimits();
    if (sId.empty()) {
        return true;
    }
    ModIni tIni;
    if (ReadModIni(tPlace, sId, &tIni)) {
        if (const KnownPatch* ptKnown = FindKnownPatch(tIni.sPatchSha)) {
            *ptLimits = ptKnown->tLimits;
            return true;
        }
    }
    ModState tState;
    if (!ReadModState(tPlace, sId, &tState) || !tState.bHasLimits) {
        return false;
    }
    *ptLimits = tState.tLimits;
    return true;
}

BackupLabel LabelOf(const ModPlace& tPlace, const std::string& sId) {
    if (sId.empty()) {
        return {kBackupApp, "Diablo II", ""};
    }
    ModIni tIni;
    ReadModIni(tPlace, sId, &tIni);
    return {kBackupApp, NameOf(tPlace, sId), tIni.sPatchSha};
}

OriginalsHere LookAtOriginals(const std::string& sDataDir) {
    OriginalsHere aHere;
    for (int i = 0; i < kFileCount; i++) {
        OriginalHere& t = aHere[static_cast<size_t>(i)];
        t.bWhole = ArchiveTail(sDataDir, i, &t.nSize, &t.nTail, &t.nCrc);
    }
    return aHere;
}

// ---- which mods are taken ----

namespace {

// The programs a mod can't do without.
const char* const kNeeded[] = {"D2Sigma.dll", "D2Mod.dll", "D2Extra.dll", "Nefex.dll"};
// The game's own, of any version, and the two that D2GL puts in their place.
const char* const kGamePrograms[] = {
    "Game.exe",       "Diablo II.exe",    "Diablo II Launcher.exe", "BlizzardError.exe", "BNUpdate.exe",
    "D2VidTst.exe",   "SystemSurvey.exe", "Uninst.exe",             "Uninstall.exe",     "D2Client.dll",
    "D2Common.dll",   "D2Game.dll",       "D2CMP.dll",              "D2DDraw.dll",       "D2Direct3D.dll",
    "D2Gdi.dll",      "D2gfx.dll",        "D2Glide.dll",            "D2Lang.dll",        "D2Launch.dll",
    "D2MCPClient.dll", "D2Multi.dll",     "D2Net.dll",              "D2sound.dll",       "D2Win.dll",
    "Bnclient.dll",   "Fog.dll",          "Storm.dll",              "binkw32.dll",       "ijl11.dll",
    "SmackW32.dll",   "dbghelp.dll",      "glide3x.dll",            "ddraw.dll",
};
// PlugY, D2GL, SGD2FreeRes, BH, D2HD and D2MultiRes, whatever comes after.
const char* const kHelpers[] = {"PlugY", "D2GL", "SGD2FreeRes", "BH.", "D2HD", "D2MultiRes"};
constexpr size_t kMaxUnknown = 10;

bool EndsWith(const std::string& s, const char* szEnd) {
    const size_t nEnd = strlen(szEnd);
    return s.size() >= nEnd && strcasecmp(s.c_str() + s.size() - nEnd, szEnd) == 0;
}

bool IsProgram(const std::string& sName) { return EndsWith(sName, ".dll") || EndsWith(sName, ".exe"); }

bool IsNeeded(const std::string& sName) {
    return std::any_of(std::begin(kNeeded), std::end(kNeeded), [&](const char* sz) { return SameText(sName, sz); });
}

bool IsIgnored(const std::string& sName) {
    return std::any_of(std::begin(kGamePrograms), std::end(kGamePrograms),
                       [&](const char* sz) { return SameText(sName, sz); }) ||
           std::any_of(std::begin(kHelpers), std::end(kHelpers),
                       [&](const char* sz) { return strncasecmp(sName.c_str(), sz, strlen(sz)) == 0; });
}

// One folder of what was sent; the numbers are entries of ModSource::aFiles.
struct SentFolder {
    std::string sDir;
    long nDepth = 0;
    int nArchives = 0;
    std::array<int, kFileCount> aArchive;
    int nIni = -1;
    std::vector<std::string> asNeeded, asUnknown;
    bool bData = false;
};

std::vector<SentFolder> SortFolders(const std::vector<ModFile>& aFiles, bool* pbZip) {
    std::vector<SentFolder> aFolders;
    std::map<std::string, size_t> aIndex;
    for (size_t i = 0; i < aFiles.size(); i++) {
        std::string sPath = aFiles[i].sPath;
        const bool bFolder = !sPath.empty() && sPath.back() == '/';
        sPath.resize(sPath.size() - bFolder);
        const size_t nSlash = sPath.find_last_of('/');
        const std::string sDir = nSlash == std::string::npos ? "" : sPath.substr(0, nSlash);
        const std::string sName = sPath.substr(nSlash == std::string::npos ? 0 : nSlash + 1);
        const auto tAdded = aIndex.emplace(sDir, aFolders.size());
        if (tAdded.second) {
            aFolders.emplace_back();
            aFolders.back().sDir = sDir;
            aFolders.back().nDepth = std::count(sPath.begin(), sPath.end(), '/');
            aFolders.back().aArchive.fill(-1);
        }
        SentFolder& t = aFolders[tAdded.first->second];
        const int nFile = EndsWith(sName, ".mpq") ? FindFile(sName.substr(0, sName.size() - 4)) : -1;
        if (bFolder) {
            t.bData = t.bData || SameText(sName, "data");
        } else if (nFile >= 0 && t.aArchive[static_cast<size_t>(nFile)] < 0) {
            t.aArchive[static_cast<size_t>(nFile)] = static_cast<int>(i);
            t.nArchives++;
        } else if (SameText(sName, "D2SE_SETUP.ini")) {
            t.nIni = t.nIni < 0 ? static_cast<int>(i) : t.nIni;
        } else if (IsProgram(sName) && !IsIgnored(sName)) {
            (IsNeeded(sName) ? t.asNeeded : t.asUnknown).push_back(sName);
        }
        *pbZip = *pbZip || EndsWith(sName, ".zip");
    }
    std::stable_sort(aFolders.begin(), aFolders.end(), [](const SentFolder& a, const SentFolder& b) {
        return a.nArchives != b.nArchives ? a.nArchives > b.nArchives : a.nDepth < b.nDepth;
    });
    return aFolders;
}

// What D2SE_SETUP.ini says of the mod.
struct SetupIni {
    std::string sNeeds;  // a program it asks for
    bool bOwnArchives = false;
    bool bOldCore = false;
    std::string sName;
};

SetupIni ParseSetupIni(const std::string& sText) {
    std::map<std::string, std::string> aValues;
    for (size_t nAt = 0; nAt < sText.size();) {
        const size_t nEnd = std::min(sText.find('\n', nAt), sText.size());
        const std::string sLine = Trimmed(sText.substr(nAt, nEnd - nAt));
        nAt = nEnd + 1;
        const size_t nEquals = sLine.find('=');
        if (nEquals != std::string::npos && sLine[0] != '#') {
            std::string sKey = Trimmed(sLine.substr(0, nEquals));
            std::transform(sKey.begin(), sKey.end(), sKey.begin(),
                           [](char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c + 32) : c; });
            aValues[sKey] = Trimmed(sLine.substr(nEquals + 1));
        }
    }
    const auto Value = [&](const std::string& sKey) {
        const auto it = aValues.find(sKey);
        return it == aValues.end() ? std::string() : it->second;
    };
    SetupIni t;
    for (const char* szKey : {"moddll1", "moddll2", "moddll3"}) {
        t.sNeeds = t.sNeeds.empty() ? CleanName(Value(szKey), 260) : t.sNeeds;
    }
    const std::string sOwn = CleanName(Value("d2sedllname"), 260);
    const std::pair<const char*, std::string> aSwitches[] = {
        {"modused2se", sOwn.empty() ? "D2SE.dll" : sOwn}, {"modused2mod", "D2Mod.dll"}, {"modused2extra", "D2Extra.dll"},
        {"modusenefex", "Nefex.dll"},                        {"modused2seutility", "D2SEUtility.dll"},
    };
    for (const auto& tSwitch : aSwitches) {
        if (t.sNeeds.empty() && Value(tSwitch.first) == "1") {
            t.sNeeds = tSwitch.second;
        }
    }
    t.bOwnArchives = !Value("modmpq1").empty() || !Value("modmpq2").empty() || !Value("modmpq3").empty();
    const std::string sCore = Value("d2core");  // "1.09b"
    t.bOldCore = sCore.compare(0, 2, "1.") == 0 && sCore.size() > 2 && atoi(sCore.c_str() + 2) < 10;
    t.sName = Value("modname");
    if (!t.sName.empty() && !Value("modmajorversion").empty()) {
        t.sName += " " + Value("modmajorversion");
    }
    return t;
}

bool Has(const std::vector<int>& a, int n) { return std::find(a.begin(), a.end(), n) != a.end(); }

ModVerdict Refuse(ModVerdict::Do eDo, ModVerdict::Why eWhy, const std::string& sWhat = "") {
    ModVerdict t;
    t.eDo = eDo;
    t.eWhy = eWhy;
    t.sWhat = sWhat;
    return t;
}

}  // namespace

ModVerdict JudgeMod(const ModSource& tSource, const std::vector<int>& aSame, const OriginalsHere& aHere) {
    using Do = ModVerdict::Do;
    using Why = ModVerdict::Why;
    bool bZip = false;
    const std::vector<SentFolder> aFolders = SortFolders(tSource.aFiles, &bZip);
    const auto SizeOf = [&](int nEntry) { return tSource.aFiles[static_cast<size_t>(nEntry)].nSize; };

    // The first folder with something of a mod's own. One that has only a patch as large as the original comes last:
    // that will most likely be the original, and only its hash can tell, after the copy.
    const SentFolder *ptMod = nullptr, *ptMaybe = nullptr;
    std::vector<ModVerdict::File> aTake, aMaybe;
    for (const SentFolder& tFolder : aFolders) {
        ModVerdict tAsk;
        std::vector<ModVerdict::File> aLeft;
        bool bSure = false, bAny = false;
        for (int i = 0; i < kFileCount; i++) {
            const int nEntry = tFolder.aArchive[static_cast<size_t>(i)];
            const OriginalHere& tHere = aHere[static_cast<size_t>(i)];
            if (nEntry < 0) {
                continue;
            }
            if (i != kPatchFile && tHere.bWhole && tHere.nSize == SizeOf(nEntry)) {
                if (Has(aSame, nEntry)) {
                    continue;
                }
                if (!Has(tSource.aDifferent, nEntry)) {
                    tAsk.aCompare.push_back({nEntry, tHere.nTail, tHere.nCrc});
                }
            }
            aLeft.push_back({i, nEntry});
            bAny = bAny || !kFiles[i].bOptional;
            bSure = bSure || (!kFiles[i].bOptional && (i != kPatchFile || SizeOf(nEntry) != g_tOriginalPatch.nSize));
        }
        if (!tAsk.aCompare.empty()) {
            tAsk.eDo = Do::Compare;
            tAsk.eWhy = Why::None;
            return tAsk;
        }
        if (bSure) {
            ptMod = &tFolder;
            aTake = aLeft;
            break;
        }
        if (bAny && !ptMaybe) {
            ptMaybe = &tFolder;
            aMaybe = aLeft;
        }
    }

    // Without one, any folder can still show what kind of mod it is.
    const SentFolder* ptIni = ptMod ? ptMod : ptMaybe && ptMaybe->nIni >= 0 ? ptMaybe : nullptr;
    const SentFolder* ptNeeds = ptMod;
    if (!ptMod) {
        for (const SentFolder& t : aFolders) {
            ptIni = !ptIni && t.nIni >= 0 ? &t : ptIni;
            ptNeeds = !ptNeeds && !t.asNeeded.empty() ? &t : ptNeeds;
        }
    }
    SetupIni tIni;
    if (ptIni && ptIni->nIni >= 0) {
        if (tSource.nIni != ptIni->nIni) {
            ModVerdict tAsk = Refuse(Do::ReadIni, Why::None);
            tAsk.nIni = ptIni->nIni;
            return tAsk;
        }
        tIni = ParseSetupIni(tSource.sIni);
    }
    if (!tIni.sNeeds.empty()) {
        return Refuse(Do::Windows, Why::None, tIni.sNeeds);
    }
    if (ptNeeds && !ptNeeds->asNeeded.empty()) {
        return Refuse(Do::Windows, Why::None, ptNeeds->asNeeded[0]);
    }
    if (tIni.bOwnArchives) {
        return Refuse(Do::NotYet, Why::OwnArchives);
    }
    if (tIni.bOldCore) {
        return Refuse(Do::NotYet, Why::OldCore);
    }
    if (!ptMod) {
        ptMod = ptMaybe;
        aTake = aMaybe;
    }
    if (ptMod) {
        ModVerdict tTake = Refuse(Do::Take, Why::None);
        const std::string sFolder = ptMod->sDir.substr(ptMod->sDir.find_last_of('/') + 1);
        tTake.aTake = aTake;
        tTake.tNotes.sName = CleanName(!tIni.sName.empty() ? tIni.sName : SameText(sFolder, "Diablo II") ? "" : sFolder,
                                       kMaxModName);
        for (const std::string& sName : ptMod->asUnknown) {
            if (EndsWith(sName, ".dll") && tTake.tNotes.asUnknown.size() < kMaxUnknown) {
                tTake.tNotes.asUnknown.push_back(CleanName(sName, 260));
            }
        }
        tTake.tNotes.bDataLeftOut = ptMod->bData;
        return tTake;
    }
    // Where there are archives, only the programs beside them count.
    const bool bArchives = !aFolders.empty() && aFolders[0].nArchives > 0;
    bool bData = false;
    std::string sProgram;
    for (const SentFolder& t : aFolders) {
        bData = bData || t.bData;
        if (sProgram.empty() && !t.asUnknown.empty() && (!bArchives || &t == &aFolders[0])) {
            sProgram = t.asUnknown[0];
        }
    }
    return !sProgram.empty() ? Refuse(Do::Windows, Why::None, sProgram)
           : bData           ? Refuse(Do::NotYet, Why::OnlyData)
           : bZip            ? Refuse(Do::Nothing, Why::Zip)
                             : Refuse(Do::Nothing, Why::NoMod);
}

// ---- the name ----

ModName CheckModName(const ModPlace& tPlace, const std::string& sName) {
    const std::string sTrimmed = Trimmed(sName);
    size_t nCount = 0;
    if (sTrimmed.empty()) {
        return ModName::Empty;
    }
    for (size_t nAt = 0; nAt < sTrimmed.size(); nCount++) {
        if (IsControl(NextLetter(sTrimmed, &nAt))) {
            return ModName::BadLetter;
        }
    }
    if (nCount > kMaxModName) {
        return ModName::TooLong;
    }
    for (const std::string& sId : ModFolders(tPlace)) {
        if (SameText(NameOf(tPlace, sId), sTrimmed) && IsInstalled(tPlace, sId)) {
            return ModName::Taken;
        }
    }
    return ModName::Ok;
}

std::string SuggestModName(const IncomingMod& tMod) {
    const KnownPatch* ptKnown = FindKnownPatch(tMod.sPatchSha);
    const std::string sName = CleanName(ptKnown ? ptKnown->szName : tMod.tNotes.sName, kMaxModName);
    return sName.empty() ? "My mod" : sName;
}

std::string MakeModId(const ModPlace& tPlace, const std::string& sName) {
    std::string sBase;
    for (const char c : sName) {
        const char cLow = c >= 'A' && c <= 'Z' ? static_cast<char>(c + 32) : c;
        if ((cLow >= 'a' && cLow <= 'z') || (cLow >= '0' && cLow <= '9')) {
            sBase += cLow;
        } else if (!sBase.empty() && sBase.back() != '-') {
            sBase += '-';
        }
    }
    const auto Cut = [&](size_t nMax) {
        std::string s = sBase.substr(0, nMax);
        s.resize(s.find_last_not_of('-') + 1);
        return s.empty() ? std::string("mod") : s;
    };
    std::string sId = Cut(kMaxModId);
    for (int i = 2; Exists(DataMods(tPlace) + "/" + sId) || Exists(SharedMods(tPlace) + "/" + sId); i++) {
        const std::string sEnd = "-" + std::to_string(i);
        sId = Cut(kMaxModId - sEnd.size()) + sEnd;
    }
    return sId;
}

// ---- stubs, W1's to fill ---- with them no mod can be added

Incoming LookAtIncoming(const ModPlace& /*tPlace*/, IncomingMod* /*ptMod*/) { return Incoming::None; }

ModResult StartIncoming(const ModPlace& /*tPlace*/, const IncomingMod& /*tMod*/) { return ModResult::Failed; }

ModResult FinishIncoming(const ModPlace& /*tPlace*/) { return ModResult::NotThere; }

ModResult DropIncoming(const ModPlace& /*tPlace*/) { return ModResult::NotThere; }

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
