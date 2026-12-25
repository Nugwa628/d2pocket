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
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include <algorithm>
#include <map>
#include <mutex>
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
    if (!bOk) {
        errno = EIO;  // never ENOENT, which says that there is none
    }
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

// Exists, or can't be told: for a step that would lose something if it were there.
bool MayExist(const std::string& sPath) { return Exists(sPath) || (errno != ENOENT && errno != ENOTDIR); }

bool IsFolder(const std::string& sPath) {
    struct stat tStat;
    return stat(sPath.c_str(), &tStat) == 0 && S_ISDIR(tStat.st_mode);
}

// False, with errno, when it can't be listed to its end.
bool ListFolder(const std::string& sDir, std::vector<std::string>* pasNames) {
    DIR* pDir = opendir(sDir.c_str());
    if (!pDir) {
        return false;
    }
    errno = 0;
    while (const dirent* pEntry = readdir(pDir)) {
        if (strcmp(pEntry->d_name, ".") != 0 && strcmp(pEntry->d_name, "..") != 0) {
            pasNames->push_back(pEntry->d_name);
        }
        errno = 0;
    }
    const int nError = errno;
    closedir(pDir);
    std::sort(pasNames->begin(), pasNames->end());
    errno = nError;
    return nError == 0;
}

// Where nothing is lost by what is not seen.
std::vector<std::string> ListFolder(const std::string& sDir) {
    std::vector<std::string> asNames;
    (void)ListFolder(sDir, &asNames);
    return asNames;
}

bool MakeFolder(const std::string& sDir) {
    if (IsFolder(sDir)) {
        return true;
    }
    const size_t nSlash = sDir.find_last_of('/');
    const std::string sParent = nSlash == std::string::npos ? "" : sDir.substr(0, nSlash);
    if ((!sParent.empty() && !MakeFolder(sParent)) || !MayChange() || mkdir(sDir.c_str(), 0777) != 0) {
        return false;
    }
    SyncFolder(sParent);
    return true;
}

// A file, or a folder with all that is in it. A link is removed, not followed. True when nothing is left.
bool RemoveAt(int nDir, const std::string& sName) {
    struct stat tStat;
    if (fstatat(nDir, sName.c_str(), &tStat, AT_SYMLINK_NOFOLLOW) != 0) {
        return errno == ENOENT;
    }
    if (!S_ISDIR(tStat.st_mode)) {
        return MayChange() && unlinkat(nDir, sName.c_str(), 0) == 0;
    }
    const int nFd = openat(nDir, sName.c_str(), O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
    DIR* pDir = nFd >= 0 ? fdopendir(nFd) : nullptr;
    if (!pDir) {
        if (nFd >= 0) {
            close(nFd);
        }
        return false;
    }
    std::vector<std::string> asNames;
    while (const dirent* pEntry = readdir(pDir)) {
        if (strcmp(pEntry->d_name, ".") != 0 && strcmp(pEntry->d_name, "..") != 0) {
            asNames.push_back(pEntry->d_name);
        }
    }
    bool bGone = true;
    for (const std::string& sOne : asNames) {
        bGone = RemoveAt(dirfd(pDir), sOne) && bGone;
    }
    closedir(pDir);
    return bGone && MayChange() && unlinkat(nDir, sName.c_str(), AT_REMOVEDIR) == 0;
}

bool RemoveTree(const std::string& sPath) { return RemoveAt(AT_FDCWD, sPath); }

bool Rename(const std::string& sFrom, const std::string& sTo) {
    return MayChange() && rename(sFrom.c_str(), sTo.c_str()) == 0;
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
    tDiablo.bStash = HasStash(GameSaveDir(tPlace, ""));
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
        t.bStash = HasStash(GameSaveDir(tPlace, sId));
        if (!t.bInstalled && !bState && t.nCharacters == 0 && !t.bStash) {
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
    std::vector<std::string> asFiles;
    if (!ListFolder(sSaveDir, &asFiles)) {
        return errno == ENOENT ? 0 : -1;
    }
    return static_cast<int>(std::count_if(asFiles.begin(), asFiles.end(), [](const std::string& s) {
        return s.size() > 4 && SameText(s.substr(s.size() - 4), ".d2s");
    }));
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
        return {kBackupApp, "Diablo II", "", ""};
    }
    ModIni tIni;
    ReadModIni(tPlace, sId, &tIni);
    return {kBackupApp, NameOf(tPlace, sId), tIni.sPatchSha, sId};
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

// A mod's own folder in a D2SE installation. These are judged first.
bool IsSetup(const SentFolder& t) { return t.nIni >= 0 && t.nArchives > 0; }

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
    // The root's patch can be an older original.
    std::stable_sort(aFolders.begin(), aFolders.end(), [](const SentFolder& a, const SentFolder& b) {
        if (IsSetup(a) != IsSetup(b)) {
            return IsSetup(a);
        }
        if (IsSetup(a) && a.nArchives == b.nArchives && a.nDepth == b.nDepth) {
            return a.sDir < b.sDir;
        }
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

// Do::Take when the ini has nothing against it.
ModVerdict JudgeIni(const SetupIni& tIni) {
    using Do = ModVerdict::Do;
    using Why = ModVerdict::Why;
    return !tIni.sNeeds.empty() ? Refuse(Do::Windows, Why::None, tIni.sNeeds)
           : tIni.bOwnArchives  ? Refuse(Do::NotYet, Why::OwnArchives)
           : tIni.bOldCore      ? Refuse(Do::NotYet, Why::OldCore)
                                : Refuse(Do::Take, Why::None);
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
    ModVerdict tRefused;
    bool bRefused = false;
    const auto AskIni = [](int nIni) {
        ModVerdict tAsk = Refuse(Do::ReadIni, Why::None);
        tAsk.nIni = nIni;
        return tAsk;
    };
    // Only one ini's text comes along. A folder is asked for its own only when those before it were refused.
    const auto ptRead = std::find_if(aFolders.begin(), aFolders.end(), [&](const SentFolder& t) {
        return IsSetup(t) && t.nIni == tSource.nIni;
    });
    const SentFolder* const ptLast = ptRead == aFolders.end() ? nullptr : &*ptRead;
    for (const SentFolder& tFolder : aFolders) {
        if (bRefused && !IsSetup(tFolder)) {
            break;
        }
        ModVerdict tAsk;
        std::vector<ModVerdict::File> aLeft;
        bool bSure = false;
        for (int i = 0; i < kFileCount; i++) {
            const int nEntry = tFolder.aArchive[static_cast<size_t>(i)];
            const OriginalHere& tHere = aHere[static_cast<size_t>(i)];
            // No video plays in the app, so none is taken.
            if (nEntry < 0 || kFiles[i].bOptional) {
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
            bSure = bSure || i != kPatchFile || SizeOf(nEntry) != g_tOriginalPatch.nSize;
        }
        if (!tAsk.aCompare.empty()) {
            tAsk.eDo = Do::Compare;
            tAsk.eWhy = Why::None;
            return tAsk;
        }
        if (bSure && IsSetup(tFolder)) {
            ModVerdict tVerdict = Refuse(Do::Take, Why::None);
            if (!tFolder.asNeeded.empty()) {
                tVerdict = Refuse(Do::Windows, Why::None, tFolder.asNeeded[0]);
            } else if (ptLast && &tFolder < ptLast) {
                continue;
            } else if (&tFolder != ptLast) {
                return AskIni(tFolder.nIni);
            } else {
                tVerdict = JudgeIni(ParseSetupIni(tSource.sIni));
            }
            if (tVerdict.eDo != Do::Take) {
                tRefused = bRefused ? tRefused : tVerdict;
                bRefused = true;
                continue;
            }
        }
        if (bSure) {
            ptMod = &tFolder;
            aTake = aLeft;
            break;
        }
        if (!aLeft.empty() && !ptMaybe) {
            ptMaybe = &tFolder;
            aMaybe = aLeft;
        }
    }

    if (!ptMod && bRefused) {
        return tRefused;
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
            return AskIni(ptIni->nIni);
        }
        tIni = ParseSetupIni(tSource.sIni);
    }
    const ModVerdict tVerdict = JudgeIni(tIni);
    if (tVerdict.eDo == Do::Windows) {
        return tVerdict;
    }
    if (ptNeeds && !ptNeeds->asNeeded.empty()) {
        return Refuse(Do::Windows, Why::None, ptNeeds->asNeeded[0]);
    }
    if (tVerdict.eDo != Do::Take) {
        return tVerdict;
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

// ---- a mod that is coming in ----

namespace {

constexpr const char* kGone = ".gone-";
constexpr int64_t kStaleSeconds = 7 * 24 * 3600;
constexpr size_t kMaxFileName = 260;

ModResult ErrorOf(int nError) {
    return nError == ENOSPC || nError == EDQUOT || nError == EFBIG ? ModResult::Full : ModResult::Failed;
}

// kFiles[nFile] in the folder, whole and of this size.
bool IsWhole(const std::string& sDir, int nFile, int64_t nSize) {
    int64_t nHere = 0;
    return CheckFile(sDir, nFile, &nHere) == FileState::Whole && nHere == nSize;
}

bool IsThere(const std::string& sDir, int nFile) { return CheckFile(sDir, nFile) != FileState::Missing; }

// Under every spelling.
bool RemoveArchive(const std::string& sDir, int nFile) {
    std::vector<std::string> asNames;
    bool bGone = ListFolder(sDir, &asNames) || errno == ENOENT;
    for (const std::string& sName : asNames) {
        if (SameText(sName, kFiles[nFile].szFile)) {
            bGone = RemoveTree(sDir + "/" + sName) && bGone;
        }
    }
    return bGone;
}

// Puts one that is whole in the place of whatever has its name there.
bool MoveArchive(const std::string& sFrom, const std::string& sTo, int nFile) {
    for (const std::string& sName : ListFolder(sFrom)) {
        if (SameText(sName, kFiles[nFile].szFile)) {
            return RemoveArchive(sTo, nFile) && Rename(sFrom + "/" + sName, sTo + "/" + kFiles[nFile].szFile);
        }
    }
    errno = ENOENT;
    return false;
}

// Out of the way in one step, to be deleted at leisure. *psGone is its new path.
bool MoveAway(const std::string& sMods, const std::string& sName, const std::string& sTag, std::string* psGone) {
    int i = 1;
    do {
        *psGone = sMods + "/" + kGone + sTag + "-" + std::to_string(i++);
    } while (Exists(*psGone));
    if (!Rename(sMods + "/" + sName, *psGone)) {
        return false;
    }
    SyncFolder(sMods);
    return true;
}

// What can't be deleted now goes with TidyMods.
bool DropNew(const ModPlace& tPlace) {
    std::string sGone;
    if (!MoveAway(DataMods(tPlace), ".new", "new", &sGone)) {
        return false;
    }
    RemoveTree(sGone);
    return true;
}

bool ReadSource(const ModPlace& tPlace, IncomingMod* ptMod) {
    std::string sText, sKey, sValue;
    if (!ReadSmallFile(IncomingDir(tPlace) + "/source", &sText)) {
        return false;
    }
    IncomingMod t;
    std::set<int> aFiles;
    for (size_t nAt = 0; NextValue(sText, &nAt, &sKey, &sValue);) {
        if (sKey == "Name") {
            t.tNotes.sName = sValue;
        } else if (sKey == "Unknown") {
            t.tNotes.asUnknown.push_back(sValue);
        } else if (sKey == "DataLeftOut") {
            t.tNotes.bDataLeftOut = sValue == "1";
        } else if (sKey == "PatchSha") {
            t.sPatchSha = IsHash(sValue) ? sValue : "";
        } else if (sKey == "File") {
            const size_t nFirst = sValue.find(' '), nLast = sValue.rfind(' ');
            IncomingMod::File tFile;
            tFile.nFile = FindFile(sValue.substr(0, nFirst));
            const std::string sTime = sValue.substr(nLast + 1);
            const bool bBefore1970 = sTime[0] == '-';
            if (tFile.nFile < 0 || nFirst == nLast || !aFiles.insert(tFile.nFile).second ||
                !ParseSize(sValue.substr(nFirst + 1, nLast - nFirst - 1), &tFile.nSize) ||
                !ParseSize(sTime.substr(bBefore1970), &tFile.nModifiedMs)) {
                return false;
            }
            tFile.nModifiedMs = bBefore1970 ? -tFile.nModifiedMs : tFile.nModifiedMs;
            t.aFiles.push_back(tFile);
        }
    }
    if (t.aFiles.empty()) {
        return false;
    }
    *ptMod = t;
    return true;
}

bool WriteSource(const ModPlace& tPlace, const IncomingMod& tMod) {
    std::string s = "Name=" + CleanName(tMod.tNotes.sName, kMaxFileName) + "\n";
    for (const std::string& sUnknown : tMod.tNotes.asUnknown) {
        s += "Unknown=" + CleanName(sUnknown, kMaxFileName) + "\n";
    }
    s += std::string("DataLeftOut=") + (tMod.tNotes.bDataLeftOut ? "1" : "0") + "\nPatchSha=" + tMod.sPatchSha + "\n";
    for (const IncomingMod::File& t : tMod.aFiles) {
        s += std::string("File=") + kFiles[t.nFile].szName + " " + std::to_string(t.nSize) + " " +
             std::to_string(t.nModifiedMs) + "\n";
    }
    return WriteSmallFile(IncomingDir(tPlace) + "/source", s);
}

// .new/commit: "Id=" and the text of the coming mod.ini.
bool ReadCommit(const ModPlace& tPlace, std::string* psId, ModIni* ptIni) {
    std::string sText, sKey, sValue, sId;
    if (!ReadSmallFile(IncomingDir(tPlace) + "/commit", &sText) || !ParseModIni(sText, ptIni)) {
        return false;
    }
    for (size_t nAt = 0; NextValue(sText, &nAt, &sKey, &sValue);) {
        sId = sKey == "Id" ? sValue : sId;
    }
    *psId = sId;
    return IsModId(sId);
}

bool HasPatch(const IncomingMod& tMod) {
    return std::any_of(tMod.aFiles.begin(), tMod.aFiles.end(),
                       [](const IncomingMod::File& t) { return t.nFile == kPatchFile; });
}

// The files that did not come through whole have to come again, and the hash has to be taken again.
ModResult DropDamaged(const ModPlace& tPlace, const std::vector<int>& aBad) {
    IncomingMod tMod;
    if (ReadSource(tPlace, &tMod) && !tMod.sPatchSha.empty()) {
        tMod.sPatchSha.clear();
        if (!WriteSource(tPlace, tMod)) {
            return ErrorOf(errno);
        }
    }
    for (const int nFile : aBad) {
        if (!RemoveArchive(IncomingDir(tPlace), nFile)) {
            return ErrorOf(errno);
        }
    }
    return ModResult::Damaged;
}

// Ok when all are there and whole; NotThere when one is missing.
ModResult CheckIncoming(const ModPlace& tPlace, const IncomingMod& tMod) {
    std::vector<int> aBad;
    bool bMissing = false;
    for (const IncomingMod::File& t : tMod.aFiles) {
        if (!IsThere(IncomingDir(tPlace), t.nFile)) {
            bMissing = true;
        } else if (!IsWhole(IncomingDir(tPlace), t.nFile, t.nSize)) {
            aBad.push_back(t.nFile);
        }
    }
    return !aBad.empty() ? DropDamaged(tPlace, aBad) : bMissing ? ModResult::NotThere : ModResult::Ok;
}

bool HashFile(const std::string& sPath, std::string* psSha, Sha256* paHash) {
    const int nFd = open(sPath.c_str(), O_RDONLY | O_NONBLOCK | O_CLOEXEC);
    struct stat tStat;
    bool bOk = nFd >= 0 && fstat(nFd, &tStat) == 0;
    Sha256Sum tSum;
    std::vector<char> aBuffer(1 << 18);
    for (int64_t nAt = 0; bOk && nAt < tStat.st_size;) {
        const size_t nPiece = static_cast<size_t>(std::min<int64_t>(static_cast<int64_t>(aBuffer.size()), tStat.st_size - nAt));
        bOk = ReadAt(nFd, nAt, aBuffer.data(), nPiece);
        tSum.Add(aBuffer.data(), nPiece);
        nAt += static_cast<int64_t>(nPiece);
    }
    if (nFd >= 0) {
        close(nFd);
    }
    *paHash = tSum.End();
    psSha->clear();
    for (const uint8_t n : *paHash) {
        *psSha += {"0123456789abcdef"[n >> 4], "0123456789abcdef"[n & 15]};
    }
    return bOk;
}

}  // namespace

Incoming LookAtIncoming(const ModPlace& tPlace, IncomingMod* ptMod) {
    IncomingMod tMod;
    std::string sId;
    ModIni tIni;
    const bool bSource = ReadSource(tPlace, &tMod);
    Incoming eIncoming = Incoming::Coming;
    if (ReadCommit(tPlace, &sId, &tIni)) {
        eIncoming = Incoming::Adding;
        if (!bSource) {
            tMod.tNotes.sName = tIni.sName;
            tMod.sPatchSha = tIni.sPatchSha;
            for (const ModIni::Archive& t : tIni.aArchives) {
                tMod.aFiles.push_back({t.nFile, t.nSize, 0});
            }
        }
    } else if (!bSource) {
        return Incoming::None;
    } else if ((!HasPatch(tMod) || !tMod.sPatchSha.empty()) &&
               std::all_of(tMod.aFiles.begin(), tMod.aFiles.end(), [&](const IncomingMod::File& t) {
                   return IsWhole(IncomingDir(tPlace), t.nFile, t.nSize);
               })) {
        eIncoming = Incoming::Found;
    }
    if (ptMod) {
        *ptMod = tMod;
    }
    return eIncoming;
}

ModResult StartIncoming(const ModPlace& tPlace, const IncomingMod& tMod) {
    IncomingMod tOld;
    const Incoming eOld = LookAtIncoming(tPlace, &tOld);
    if (eOld == Incoming::Adding) {
        return ModResult::NotThere;
    }
    const auto Files = [](const IncomingMod& t) {
        std::set<std::array<int64_t, 3>> a;
        for (const IncomingMod::File& tFile : t.aFiles) {
            a.insert({tFile.nFile, tFile.nSize, tFile.nModifiedMs});
        }
        return a;
    };
    IncomingMod tNew = tMod;
    tNew.sPatchSha = eOld == Incoming::Found ? tOld.sPatchSha : "";
    if (eOld == Incoming::None || Files(tOld) != Files(tNew)) {
        tNew.sPatchSha.clear();
        if ((Exists(IncomingDir(tPlace)) && !DropNew(tPlace)) || !MakeFolder(IncomingDir(tPlace))) {
            return ErrorOf(errno);
        }
    }
    return WriteSource(tPlace, tNew) ? ModResult::Ok : ErrorOf(errno);
}

ModResult FinishIncoming(const ModPlace& tPlace) {
    IncomingMod tMod;
    const Incoming eIncoming = LookAtIncoming(tPlace, &tMod);
    if (eIncoming != Incoming::Coming && eIncoming != Incoming::Found) {
        return ModResult::NotThere;
    }
    const ModResult eCheck = CheckIncoming(tPlace, tMod);
    if (eCheck != ModResult::Ok || !HasPatch(tMod)) {
        return eCheck;
    }
    const std::string sPatch = IncomingDir(tPlace) + "/" + kFiles[kPatchFile].szFile;
    Sha256 aHash;
    std::string sSha;
    if (!HashFile(sPatch, &sSha, &aHash)) {
        return ModResult::Failed;
    }
    if (aHash != g_tOriginalPatch.aHash) {
        const bool bKnown = tMod.sPatchSha == sSha;
        tMod.sPatchSha = sSha;
        return bKnown || WriteSource(tPlace, tMod) ? ModResult::Ok : ErrorOf(errno);
    }
    tMod.sPatchSha.clear();
    tMod.aFiles.erase(std::remove_if(tMod.aFiles.begin(), tMod.aFiles.end(),
                                     [](const IncomingMod::File& t) { return t.nFile == kPatchFile; }),
                      tMod.aFiles.end());
    if (std::all_of(tMod.aFiles.begin(), tMod.aFiles.end(),
                    [](const IncomingMod::File& t) { return kFiles[t.nFile].bOptional; })) {
        return DropNew(tPlace) ? ModResult::NothingLeft : ErrorOf(errno);
    }
    return WriteSource(tPlace, tMod) && RemoveArchive(IncomingDir(tPlace), kPatchFile) ? ModResult::Ok : ErrorOf(errno);
}

ModResult DropIncoming(const ModPlace& tPlace) {
    if (LookAtIncoming(tPlace) != Incoming::Found) {
        return ModResult::NotThere;
    }
    return DropNew(tPlace) ? ModResult::Ok : ErrorOf(errno);
}

bool DropComing(const ModPlace& tPlace) {
    for (const std::string& sDir : {DataMods(tPlace), IncomingDir(tPlace)}) {
        struct stat tStat;
        if (lstat(sDir.c_str(), &tStat) != 0 || !S_ISDIR(tStat.st_mode)) {
            return false;
        }
    }
    return LookAtIncoming(tPlace) == Incoming::Coming && DropNew(tPlace);
}

// ---- adding and removing ----

namespace {

bool IsOneFolder(const ModPlace& tPlace) {
    struct stat tData, tShared;
    return tPlace.sDataDir == tPlace.sSharedDir ||
           (stat(tPlace.sDataDir.c_str(), &tData) == 0 && stat(tPlace.sSharedDir.c_str(), &tShared) == 0 &&
            tData.st_dev == tShared.st_dev && tData.st_ino == tShared.st_ino);
}

// An archive can't be used any more: those that were moved go back to .new, and Save is not touched.
ModResult UndoCommit(const ModPlace& tPlace, const std::string& sId, const ModIni& tIni, const std::vector<int>& aBad) {
    const std::string sNew = IncomingDir(tPlace), sDir = GameDataDir(tPlace, sId);
    for (const ModIni::Archive& t : tIni.aArchives) {
        if (!IsThere(sNew, t.nFile) && IsWhole(sDir, t.nFile, t.nSize) && !MoveArchive(sDir, sNew, t.nFile)) {
            return ErrorOf(errno);
        }
    }
    SyncFolder(sNew);
    if (!RemoveTree(sNew + "/commit")) {
        return ErrorOf(errno);
    }
    SyncFolder(sNew);
    for (const int nFile : aBad) {
        RemoveArchive(sDir, nFile);
    }
    return DropDamaged(tPlace, aBad);
}

// Any number of times, from wherever the last one was cut off. mod.ini comes last: with it the mod is there.
ModResult FinishCommit(const ModPlace& tPlace, const std::string& sId, const ModIni& tIni) {
    const std::string sNew = IncomingDir(tPlace), sDir = GameDataDir(tPlace, sId);
    ModIni tHere;
    if (!IsInstalled(tPlace, sId) || !ReadModIni(tPlace, sId, &tHere) || ModIniText(tHere) != ModIniText(tIni)) {
        std::vector<int> aBad;
        std::set<int> aListed;
        for (const ModIni::Archive& t : tIni.aArchives) {
            aListed.insert(t.nFile);
            if (!IsWhole(IsThere(sNew, t.nFile) ? sNew : sDir, t.nFile, t.nSize)) {
                aBad.push_back(t.nFile);
            }
        }
        if (!aBad.empty()) {
            return UndoCommit(tPlace, sId, tIni, aBad);
        }
        if (!MakeFolder(sDir) || !MakeFolder(GamePlayerDir(tPlace, sId)) || !RemoveTree(sDir + "/mod.ini")) {
            return ErrorOf(errno);
        }
        SyncFolder(sDir);
        for (int i = 0; i < kFileCount; i++) {
            const bool bOk = !aListed.count(i) ? RemoveArchive(sDir, i) : !IsThere(sNew, i) || MoveArchive(sNew, sDir, i);
            if (!bOk) {
                return ErrorOf(errno);
            }
        }
        SyncFolder(sDir);
        SyncFolder(sNew);
        ModState tState;
        tState.sName = tIni.sName;
        if (!WriteModState(tPlace, sId, tState) || !WriteSmallFile(sDir + "/mod.ini", ModIniText(tIni))) {
            return ErrorOf(errno);
        }
    }
    DropNew(tPlace);
    return ModResult::Ok;
}

// The two halves apart: one rename puts the archives and mod.ini in place.
ModResult AddApart(const ModPlace& tPlace, const std::string& sId, const ModIni& tIni) {
    const std::string sNew = IncomingDir(tPlace), sDir = GameDataDir(tPlace, sId), sPlayer = GamePlayerDir(tPlace, sId);
    for (const std::string& sName : ListFolder(sNew)) {
        const bool bListed = std::any_of(tIni.aArchives.begin(), tIni.aArchives.end(), [&](const ModIni::Archive& t) {
            return SameText(sName, kFiles[t.nFile].szFile);
        });
        if (!bListed && sName != "source" && !RemoveTree(sNew + "/" + sName)) {
            return ErrorOf(errno);
        }
    }
    if (!WriteSmallFile(sNew + "/mod.ini", ModIniText(tIni))) {
        return ErrorOf(errno);
    }
    const bool bNewHalf = !Exists(sPlayer);
    ModState tState;
    tState.sName = tIni.sName;
    std::string sGone;
    if (!MakeFolder(sPlayer) || !WriteModState(tPlace, sId, tState) ||
        (Exists(sDir) && !MoveAway(DataMods(tPlace), sId, sId, &sGone)) || !Rename(sNew, sDir)) {
        const int nError = errno;
        if (bNewHalf) {
            unlink((sPlayer + "/state.ini").c_str());
            rmdir(sPlayer.c_str());
        }
        return ErrorOf(nError);
    }
    SyncFolder(DataMods(tPlace));
    RemoveTree(sDir + "/source");
    if (!sGone.empty()) {
        RemoveTree(sGone);
    }
    return ModResult::Ok;
}

}  // namespace

ModResult AddMod(const ModPlace& tPlace, const std::string& sName, std::string* psId) {
    std::string sId;
    ModIni tIni;
    ModResult eResult;
    if (ReadCommit(tPlace, &sId, &tIni)) {
        eResult = FinishCommit(tPlace, sId, tIni);
    } else {
        IncomingMod tMod;
        if (!ReadSource(tPlace, &tMod) || (HasPatch(tMod) && tMod.sPatchSha.empty())) {
            return ModResult::NotThere;
        }
        eResult = CheckIncoming(tPlace, tMod);
        if (eResult != ModResult::Ok) {
            return eResult;
        }
        if (CheckModName(tPlace, sName) != ModName::Ok) {
            return ModResult::BadName;
        }
        tIni.sName = Trimmed(sName);
        tIni.sPatchSha = tMod.sPatchSha;
        for (const IncomingMod::File& t : tMod.aFiles) {
            tIni.aArchives.push_back({t.nFile, t.nSize});
        }
        // One of that name whose files are missing gets them back, and keeps its characters.
        for (const GameInfo& t : ListGames(tPlace)) {
            if (sId.empty() && !t.bInstalled && SameText(t.sName, tIni.sName)) {
                sId = t.sId;
            }
        }
        sId = sId.empty() ? MakeModId(tPlace, tIni.sName) : sId;
        // A folder with characters in it is never moved, wherever it is.
        if (!IsOneFolder(tPlace) && !MayExist(GameDataDir(tPlace, sId) + "/Save")) {
            eResult = AddApart(tPlace, sId, tIni);
        } else if (!WriteSmallFile(IncomingDir(tPlace) + "/commit", "Id=" + sId + "\n" + ModIniText(tIni))) {
            eResult = ErrorOf(errno);
        } else {
            eResult = FinishCommit(tPlace, sId, tIni);
        }
    }
    if (eResult == ModResult::Ok) {
        *psId = sId;
    }
    return eResult;
}

bool RemoveMod(const ModPlace& tPlace, const std::string& sId) {
    std::string sAdding;
    ModIni tIni;
    if (!IsModId(sId) || (ReadCommit(tPlace, &sAdding, &tIni) && sAdding == sId && !DropNew(tPlace))) {
        return false;
    }
    const OpenSaves tSaves(GameSaveDir(tPlace, sId), sId);
    if (!tSaves.IsWhole()) {
        return false;
    }
    // The game's note of the last save (Phone.cpp): the next mod of this id would be told it.
    if (!MayChange() || (unlink((SharedMods(tPlace) + "/lastsave." + sId).c_str()) != 0 && errno != ENOENT && errno != ENOTDIR)) {
        return false;
    }
    // The archives first: a break after them leaves the characters where they are, and the list shows them.
    std::vector<std::string> asGone;
    bool bOk = true;
    for (const std::string& sMods : {DataMods(tPlace), SharedMods(tPlace)}) {
        std::string sGone;
        if (bOk && MayExist(sMods + "/" + sId)) {
            bOk = MoveAway(sMods, sId, sId, &sGone);
            if (bOk) {
                asGone.push_back(sGone);
            }
        }
    }
    for (const std::string& sGone : asGone) {
        bOk = RemoveTree(sGone) && bOk;
    }
    return bOk;
}

// Diablo II and the mods that have a Save folder.
static std::vector<std::string> GamesWithSaves(const ModPlace& tPlace) {
    std::vector<std::string> asIds = {""};
    for (const std::string& sId : ModFolders(tPlace)) {
        if (MayExist(GameSaveDir(tPlace, sId)) || MayExist(GameSaveDir(tPlace, sId) + " restore")) {
            asIds.push_back(sId);
        }
    }
    return asIds;
}

void FinishSaves(const ModPlace& tPlace) {
    for (const std::string& sId : GamesWithSaves(tPlace)) {
        const OpenSaves tSaves(GameSaveDir(tPlace, sId), sId);
    }
}

// What AllKeptSaves gave, by Save folder.
static std::mutex g_tToldLock;
static std::map<std::string, KeptNote> g_aTold;

KeptNote AllKeptSaves(const ModPlace& tPlace) {
    const std::lock_guard<std::mutex> tGuard(g_tToldLock);
    KeptNote tAll;
    g_aTold.clear();
    for (const std::string& sId : GamesWithSaves(tPlace)) {
        const std::string sDir = GameSaveDir(tPlace, sId);
        KeptNote t;
        if (KeptSaves(sDir, &t)) {
            tAll.asNames.insert(tAll.asNames.end(), t.asNames.begin(), t.asNames.end());
            tAll.bRestore = tAll.bRestore || t.bRestore;
            g_aTold[sDir] = t;
        }
    }
    return tAll;
}

bool ForgetAllKeptSaves(const ModPlace& tPlace) {
    const std::lock_guard<std::mutex> tGuard(g_tToldLock);
    bool bOk = true;
    for (const std::string& sId : GamesWithSaves(tPlace)) {
        const auto it = g_aTold.find(GameSaveDir(tPlace, sId));
        if (it != g_aTold.end() && ForgetKeptSaves(it->first, it->second)) {
            g_aTold.erase(it);
        } else {
            bOk = bOk && it == g_aTold.end();
        }
    }
    return bOk;
}

void TidyMods(const ModPlace& tPlace) {
    std::string sId;
    ModIni tIni;
    if (ReadCommit(tPlace, &sId, &tIni)) {
        FinishCommit(tPlace, sId, tIni);
    }
    for (const std::string& sMods : {DataMods(tPlace), SharedMods(tPlace)}) {
        for (const std::string& sName : ListFolder(sMods)) {
            if (sName.compare(0, strlen(kGone), kGone) == 0) {
                RemoveTree(sMods + "/" + sName);
            }
        }
    }
    const std::string sNew = IncomingDir(tPlace);
    struct stat tStat;
    if (lstat(sNew.c_str(), &tStat) != 0 || LookAtIncoming(tPlace) == Incoming::Adding) {
        return;
    }
    time_t nLast = tStat.st_mtime;
    for (const std::string& sName : ListFolder(sNew)) {
        nLast = lstat((sNew + "/" + sName).c_str(), &tStat) == 0 ? std::max(nLast, tStat.st_mtime) : nLast;
    }
    if (time(nullptr) - nLast > kStaleSeconds) {
        DropNew(tPlace);
    }
}

// ---- characters from the separate app ----

static const char* const kMovedHow[] = {"brought", "withoutmap", "keptback", "refused"};

static std::string MovedPath(const ModPlace& tPlace, const std::string& sId) {
    return GamePlayerDir(tPlace, sId) + "/moved.ini";
}

static std::vector<MovedCharacter>::iterator FindMoved(std::vector<MovedCharacter>* paMoved, const std::string& sName) {
    return std::find_if(paMoved->begin(), paMoved->end(), [&](const MovedCharacter& t) { return SameText(t.sName, sName); });
}

static bool WriteMoved(const ModPlace& tPlace, const std::string& sId, const std::vector<MovedCharacter>& aMoved) {
    std::string s;
    for (const MovedCharacter& t : aMoved) {
        char szCrc[16];
        snprintf(szCrc, sizeof(szCrc), "%08x", t.nCrc);
        s += t.sName + "=" + szCrc + (t.bOpened ? " 1 " : " 0 ") + kMovedHow[static_cast<int>(t.eHow)] + "\n";
    }
    return WriteSmallFile(MovedPath(tPlace, sId), s);
}

// False when it is there and can't be read now: what is written then would lose its lines.
static bool LoadMoved(const ModPlace& tPlace, const std::string& sId, std::vector<MovedCharacter>* paMoved) {
    std::vector<MovedCharacter>& aMoved = *paMoved;
    std::string sText, sKey, sValue;
    if (!IsModId(sId)) {
        return true;
    }
    if (!ReadSmallFile(MovedPath(tPlace, sId), &sText)) {
        return errno == ENOENT || errno == ENOTDIR;
    }
    for (size_t nAt = 0; NextValue(sText, &nAt, &sKey, &sValue);) {
        const std::string sHow = sValue.size() > 11 ? sValue.substr(11) : "";
        const auto pHow = std::find(std::begin(kMovedHow), std::end(kMovedHow), sHow);
        if (!IsCharacterName(sKey) || pHow == std::end(kMovedHow) ||
            sValue.find_first_not_of("0123456789abcdef") != 8 || sValue[8] != ' ' || (sValue[9] != '0' && sValue[9] != '1') ||
            sValue[10] != ' ' || FindMoved(&aMoved, sKey) != aMoved.end()) {
            continue;
        }
        MovedCharacter t;
        t.sName = sKey;
        t.nCrc = static_cast<uint32_t>(strtoul(sValue.substr(0, 8).c_str(), nullptr, 16));
        t.bOpened = sValue[9] == '1';
        t.eHow = static_cast<MovedHow>(pHow - std::begin(kMovedHow));
        aMoved.push_back(t);
    }
    return true;
}

// A line that makes no sense is left out: its character then counts as never brought over, and is offered again.
std::vector<MovedCharacter> ReadMoved(const ModPlace& tPlace, const std::string& sId) {
    std::vector<MovedCharacter> aMoved;
    (void)LoadMoved(tPlace, sId, &aMoved);
    return aMoved;
}

bool MergeMoved(const ModPlace& tPlace, const std::string& sId, const std::vector<MovedCharacter>& aMoved) {
    if (!IsModId(sId) || !std::all_of(aMoved.begin(), aMoved.end(),
                                      [](const MovedCharacter& t) { return IsCharacterName(t.sName); })) {
        return false;
    }
    std::vector<MovedCharacter> aAll;
    if (!LoadMoved(tPlace, sId, &aAll)) {
        return false;
    }
    for (const MovedCharacter& t : aMoved) {
        const auto it = FindMoved(&aAll, t.sName);
        if (it == aAll.end()) {
            aAll.push_back(t);
        } else {
            *it = t;
        }
    }
    return aMoved.empty() || WriteMoved(tPlace, sId, aAll);
}

bool MarkOpened(const ModPlace& tPlace, const std::string& sId, const std::string& sName, uint32_t nCrc) {
    std::vector<MovedCharacter> aAll;
    if (!LoadMoved(tPlace, sId, &aAll)) {
        return false;
    }
    const auto it = FindMoved(&aAll, sName);
    if (it == aAll.end() || it->nCrc != nCrc || it->bOpened) {
        return true;
    }
    it->bOpened = true;
    return WriteMoved(tPlace, sId, aAll);
}

bool ForgetOpened(const ModPlace& tPlace, const std::string& sId, const std::string& sName, uint32_t nCrc) {
    std::vector<MovedCharacter> aAll;
    if (!LoadMoved(tPlace, sId, &aAll)) {
        return false;  // one that can't be read now may be read later
    }
    const auto it = FindMoved(&aAll, sName);
    if (it == aAll.end() || it->nCrc == nCrc || !it->bOpened) {
        return true;
    }
    it->bOpened = false;
    return WriteMoved(tPlace, sId, aAll);
}

bool DropMoved(const ModPlace& tPlace, const std::string& sId) {
    if (!IsModId(sId)) {
        return false;
    }
    if (MayChange() && unlink(MovedPath(tPlace, sId).c_str()) == 0) {
        SyncFolder(GamePlayerDir(tPlace, sId));
        return true;
    }
    return errno == ENOENT;
}

// What is under this name, by file name. False when that can't be told. *pbThere is right also when only the listing worked.
static bool ReadCharacter(const std::string& sSaveDir, const std::string& sName, std::map<std::string, std::string>* paFiles,
                          bool* pbThere) {
    *pbThere = false;
    DIR* pDir = opendir(sSaveDir.c_str());
    if (!pDir) {
        return errno == ENOENT;
    }
    bool bOk = true;
    errno = 0;
    while (const dirent* pEntry = readdir(pDir)) {
        const std::string sFile = pEntry->d_name;
        if (SameText(sFile, sName + ".d2s")) {
            *pbThere = true;
            bOk = ReadSmallFile(sSaveDir + "/" + sFile, &(*paFiles)[sFile]) && bOk;
        }
        errno = 0;
    }
    bOk = errno == 0 && bOk;
    closedir(pDir);
    return bOk;
}

ImportResult ImportIntoGame(const ModPlace& tPlace, const std::string& sId, const std::string& sName,
                            const std::vector<SaveFile>& aFiles, bool bReplace, const SaveLimits& tLimits) {
    const std::string sSaveDir = GameSaveDir(tPlace, sId);
    if (sSaveDir.empty()) {
        return ImportResult::Failed;
    }
    const std::vector<MovedCharacter> aMoved = ReadMoved(tPlace, sId);
    std::map<std::string, std::string> aBefore, aAfter;
    bool bThere = false;
    const bool bKnown = ReadCharacter(sSaveDir, sName, &aBefore, &bThere);
    if (!bKnown && !bThere) {
        return ImportResult::Failed;
    }
    // One that is there and not to be replaced stays: nothing is written then.
    if (!sId.empty() && (bReplace || !bThere)) {
        for (const SaveFile& t : aFiles) {
            if (t.sType == "d2s" && !ForgetOpened(tPlace, sId, sName, Crc32(0, t.sData.data(), t.sData.size()))) {
                return errno == ENOSPC || errno == EDQUOT ? ImportResult::NoSpace : ImportResult::Failed;
            }
        }
    }
    const ImportResult eResult = ImportCharacter(sSaveDir, GameBackupDir(tPlace, sId), sName, aFiles, bReplace, tLimits, sId);
    if (eResult != ImportResult::Saved && eResult != ImportResult::SavedAndKept && bKnown &&
        ReadCharacter(sSaveDir, sName, &aAfter, &bThere) && aAfter == aBefore) {
        for (const MovedCharacter& t : aMoved) {
            if (t.bOpened && SameText(t.sName, sName)) {
                (void)MarkOpened(tPlace, sId, t.sName, t.nCrc);  // where that fails it only has to be opened again
            }
        }
    }
    return eResult;
}

RestoreResult RestoreIntoGame(const ModPlace& tPlace, const RequestedGame& tGame, const OpenSaves& tSaves, const Backup& tBackup) {
    std::vector<MovedCharacter> aOpened;
    const auto Undo = [&] {
        for (const MovedCharacter& t : aOpened) {
            (void)MarkOpened(tPlace, tGame.sId, t.sName, t.nCrc);  // where that fails it only has to be opened again
        }
    };
    if (!tGame.sId.empty()) {
        std::vector<MovedCharacter> aMoved;
        if (!LoadMoved(tPlace, tGame.sId, &aMoved)) {
            return RestoreResult::Failed;
        }
        for (const MovedCharacter& t : aMoved) {
            const auto it = std::find_if(tBackup.aFiles.begin(), tBackup.aFiles.end(),
                                         [&](const auto& tFile) { return SameText(tFile.first, t.sName + ".d2s"); });
            if (!t.bOpened || it == tBackup.aFiles.end()) {
                continue;
            }
            aOpened.push_back(t);
            if (!ForgetOpened(tPlace, tGame.sId, t.sName, Crc32(0, it->second.data(), it->second.size()))) {
                const int nError = errno;
                Undo();
                return nError == ENOSPC || nError == EDQUOT ? RestoreResult::NoSpace : RestoreResult::Failed;
            }
        }
    }
    const RestoreResult eResult = RestoreBackup(tSaves, tGame.sBackupDir, tBackup);
    if (eResult == RestoreResult::NoSpace || eResult == RestoreResult::Failed) {
        Undo();
    }
    return eResult;
}

}  // namespace PhoneSetup

#endif  // !defined(_WIN32)
