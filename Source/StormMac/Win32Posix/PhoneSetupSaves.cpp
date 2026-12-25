// PhoneSetup: the characters (PhoneSetup.h).
// The build looks for the next include to leave d2_platform.h out of this unit (_reads_host in cmake/*-modern.cmake):
// its Winsock names clash with the host's sockets.
#if 0
#include "Source/StormMac/Win32Posix/Win32PosixHost.h"
#endif
#if !defined(_WIN32)

#include "Source/D2Headers/D2SaveSize.h"
#include "Source/StormMac/Win32Posix/PhoneSetup.h"
#include "Source/StormMac/Win32Posix/StashFile.h"

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include <algorithm>
#include <utility>

namespace PhoneSetup {

// For the test: asked before each change on the disk; an errno other than 0 makes that change fail.
int (*g_pfnSaveFault)() = nullptr;

namespace {

// The files the game keeps for a character. The .d2s is the last, and is put in place last.
const char* const kTypes[] = {"key", "map", "ma0", "ma1", "ma2", "ma3", "d2s"};
constexpr int kTypeCount = 7;
constexpr int kKey = 0;
constexpr int kMap = 1;
constexpr int kD2s = 6;

// What the game writes of the two of a fixed size.
constexpr size_t kKeySize = 0x476;
constexpr size_t kMapSize = 0x18;

// Neither ends as the game's "*.d2s" asks for.
const char* const kNewSuffix = ".d2pnew";
const char* const kOldSuffix = ".d2pold";

const char* const kClasses[] = {"Amazon", "Sorceress", "Necromancer", "Paladin", "Barbarian", "Druid", "Assassin"};
constexpr uint32_t kClassCount = 7;

bool IsLetter(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'); }
bool IsDigit(char c) { return c >= '0' && c <= '9'; }

uint32_t U8(const std::string& s, size_t n) { return (uint8_t)s[n]; }
uint32_t U16(const std::string& s, size_t n) { return U8(s, n) | U8(s, n + 1) << 8; }
uint32_t U32(const std::string& s, size_t n) { return U16(s, n) | U16(s, n + 2) << 16; }

// ---- what the game loads ----

struct SaveHeader {
    uint32_t nClass = 0;
    int nLevel = 0;
    bool bHardcore = false;
};

// CalcChecksum of Fog/Save.cpp, over a .d2s whose own checksum counts as 0.
uint32_t SaveChecksum(const std::string& sData) {
    uint32_t nSum = 0;
    for (size_t i = 0; i < sData.size(); i++) {
        nSum = nSum * 2 + (nSum >> 31) + (i >= 0x0C && i < 0x10 ? 0 : U8(sData, i));
    }
    return nSum;
}

// The game stops with an error at a skill it does not have. A hotkey can be empty, as can a hand of the second set.
bool SkillsAreSafe(const std::string& sData, const SaveLimits& tLimits) {
    for (size_t nAt = 0x38; nAt < 0x88; nAt += 4) {
        bool bInHand = nAt == 0x78 || nAt == 0x7C;
        uint32_t nSkill = U16(sData, nAt);
        if ((nSkill & 0xFFF) >= tLimits.nSkillCount && (nSkill != 0xFFFF || bInHand)) {
            return false;
        }
    }
    return true;
}

// A hand's skill in a save before 0x5C, with the number OldSaveGameLoadingPart gives it. 0xFF is none of the game's.
bool OldSkillIsSafe(uint32_t nSkill, const SaveLimits& tLimits) {
    return nSkill != 0xFF && (nSkill >= 156 && nSkill <= 216 ? nSkill + 65 : nSkill) < tLimits.nSkillCount;
}

// As ParseHeaderAndCreateUnit does, and OldSaveGameLoadingPart before 0x5C, where no size or checksum is kept.
bool ReadSaveHeader(const std::string& sData, const std::string& sName, const SaveLimits& tLimits,
                    SaveHeader* ptHeader) {
    if (sData.size() < 0x82 || sData.size() > D2_SAVE_FILE_MAX || U32(sData, 0) != 0xAA55AA55) {
        return false;
    }
    uint32_t nVersion = U32(sData, 4);
    size_t nNameAt;
    uint32_t nStatus;
    if (nVersion >= 0x5C && nVersion <= 0x60) {
        if (sData.size() < 0x14F || U32(sData, 0x08) != sData.size() || U32(sData, 0x0C) != SaveChecksum(sData)) {
            return false;
        }
        nNameAt = 0x14;
        nStatus = U32(sData, 0x24);
        ptHeader->nClass = U8(sData, 0x28);
        ptHeader->nLevel = (int)U8(sData, 0x2B);
        // A character that never played is a header and no more.
        bool bWhole = (nStatus & 1) ? sData.size() == 0x14F : U8(sData, 0x2A) == tLimits.nClassSkills;
        if (!bWhole || !SkillsAreSafe(sData, tLimits)) {
            return false;
        }
    } else if (nVersion >= 0x47 && nVersion < 0x5C) {
        nNameAt = 0x08;
        nStatus = U32(sData, 0x18);
        ptHeader->nClass = U16(sData, 0x22);
        ptHeader->nLevel = (int)U8(sData, 0x24);
        // Not looked at in a character that never played.
        uint32_t nPlace = U8(sData, 0x58);
        bool bPlaceOk = (nPlace & 0xF) < 5 && nPlace >> 4 < 3;
        bool bSkillsOk = U16(sData, 0x1C) <= tLimits.nSkillCount && U16(sData, 0x1E) <= 0x10 && OldSkillIsSafe(U8(sData, 0x56), tLimits) &&
                         OldSkillIsSafe(U8(sData, 0x57), tLimits);
        if (U16(sData, 0x20) != 0x82 || !((bPlaceOk && bSkillsOk) || (nStatus & 1))) {
            return false;
        }
    } else {
        return false;
    }
    ptHeader->bHardcore = (nStatus & 4) != 0;
    // The last two classes are the expansion's: without its mark the game throws them out while loading.
    bool bClassOk = ptHeader->nClass < ((nStatus & 0x20) ? kClassCount : kClassCount - 2);
    if (!bClassOk || ptHeader->nLevel < 1 || ptHeader->nLevel > tLimits.nMaxLevel) {
        return false;
    }
    std::string sInside = sData.substr(nNameAt, 15);
    sInside.resize(strlen(sInside.c_str()));
    return strcasecmp(sInside.c_str(), sName.c_str()) == 0;
}

// The game uses the commands in here as indexes without a look. A file of another size or version it ignores.
bool KeysAreSafe(const std::string& sData) {
    if (sData.size() != kKeySize || U16(sData, 0) != 0x25) {
        return sData.size() <= kKeySize;
    }
    for (size_t nAt = 2; nAt < sData.size(); nAt += 10) {
        if (U32(sData, nAt) >= 0x39) {
            return false;
        }
    }
    return true;
}

// The .map says which .ma0 to .ma3 belongs to which game; its second number is the one to use next.
bool MapListIsSafe(const std::string& sData) {
    return sData.size() < kMapSize || (sData.size() == kMapSize && (U32(sData, 0) != 0x0C || U32(sData, 4) < 4));
}

// The towns with a map of their own, by their layer in 1.14d's levels.txt: Lut Gholein, the Fortress, Harrogath.
uint32_t TownMapCells(uint32_t nLayer, const SaveLimits& tLimits) {
    return tLimits.aMapCells[nLayer == 27 ? 1 : nLayer == 77 ? 2 : nLayer == 79 ? 3 : 0];
}

// A .ma0 to .ma3 holds a chain of records for each of 100 layers. The game stops with an error at one that is cut off.
bool MapIsSafe(const std::string& sData, const SaveLimits& tLimits) {
    if (sData.size() < 400) {
        return true;
    }
    for (uint32_t nLayer = 0; nLayer < 100; nLayer++) {
        size_t nAt = U32(sData, nLayer * 4);
        while (nAt != 0) {
            if (nAt < 400 || nAt > sData.size() || sData.size() - nAt < 32) {
                return false;
            }
            size_t nNext = U32(sData, nAt);
            if (U32(sData, nAt + 4) != nLayer) {
                break;  // the game drops the rest of the chain
            }
            if (U32(sData, nAt + 8) > 3 || (nNext != 0 && nNext <= nAt)) {
                return false;
            }
            size_t nCellAt = nAt + 32;
            size_t nLeft = sData.size() - nCellAt;
            for (size_t i = 0; i < 4; i++) {
                size_t nSize = U32(sData, nAt + 16 + i * 4);
                if (nSize > nLeft || nSize % 6 != 0) {
                    return false;
                }
                nLeft -= nSize;
                // Only the fourth part is drawn from the town's own pictures.
                uint32_t nCells = i == 3 ? TownMapCells(nLayer, tLimits) : tLimits.aMapCells[0];
                for (size_t nEnd = nCellAt + nSize; nCellAt < nEnd; nCellAt += 6) {
                    if (U16(sData, nCellAt) >= nCells) {
                        return false;
                    }
                }
            }
            nAt = nNext;
        }
    }
    return true;
}

// ---- files ----

class Fd {
public:
    explicit Fd(int n) : m_n(n) {}
    ~Fd() {
        if (m_n >= 0) {
            close(m_n);
        }
    }
    Fd(const Fd&) = delete;
    Fd& operator=(const Fd&) = delete;
    int Get() const { return m_n; }
    bool Ok() const { return m_n >= 0; }
    bool Close() {
        int n = m_n;
        m_n = -1;
        return close(n) == 0;
    }

private:
    int m_n;
};

bool MayChange() {
    int nError = g_pfnSaveFault ? g_pfnSaveFault() : 0;
    if (nError != 0) {
        errno = nError;
    }
    return nError == 0;
}

int OpenFolder(const std::string& sDir) { return open(sDir.c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC); }

bool MakeFolder(const std::string& sDir) {
    if (!MayChange()) {
        return false;
    }
    if (mkdir(sDir.c_str(), 0777) == 0 || errno == EEXIST) {
        return true;
    }
    size_t nSlash = sDir.find_last_of('/');
    if (errno != ENOENT || nSlash == std::string::npos || nSlash == 0) {
        return false;
    }
    return MakeFolder(sDir.substr(0, nSlash)) && (mkdir(sDir.c_str(), 0777) == 0 || errno == EEXIST);
}

bool Rename(int nDir, const std::string& sFrom, const std::string& sTo) {
    return MayChange() && renameat(nDir, sFrom.c_str(), nDir, sTo.c_str()) == 0;
}

bool Remove(int nDir, const std::string& sFile) { return MayChange() && unlinkat(nDir, sFile.c_str(), 0) == 0; }

// Not every file system can sync a folder, so this can't fail the work.
void SyncFolder(int nDir) {
    if (MayChange()) {
        (void)fsync(nDir);
    }
}

bool WriteAll(int nFile, const char* p, size_t nSize) {
    while (nSize > 0) {
        ssize_t n = MayChange() ? write(nFile, p, nSize) : -1;
        if (n < 0 && errno == EINTR) {
            continue;
        }
        if (n <= 0) {
            return false;
        }
        p += n;
        nSize -= (size_t)n;
    }
    return true;
}

int CreateNew(int nDir, const std::string& sFile) {
    return MayChange() ? openat(nDir, sFile.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0666) : -1;
}

bool SyncAndClose(Fd& tFile) { return MayChange() && fsync(tFile.Get()) == 0 && tFile.Close(); }

bool WriteNew(int nDir, const std::string& sFile, const std::string& sData) {
    Fd tFile(CreateNew(nDir, sFile));
    return tFile.Ok() && WriteAll(tFile.Get(), sData.data(), sData.size()) && SyncAndClose(tFile);
}

// O_NONBLOCK: a pipe of that name must not hold the server up.
int OpenRegular(int nDir, const std::string& sFile, struct stat* ptStat) {
    int n = openat(nDir, sFile.c_str(), O_RDONLY | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC);
    if (n >= 0 && (fstat(n, ptStat) != 0 || !S_ISREG(ptStat->st_mode))) {
        close(n);
        errno = EINVAL;
        return -1;
    }
    return n;
}

bool ReadRegular(int nDir, const std::string& sFile, int64_t nMax, std::string* psData, struct stat* ptStat) {
    Fd tFile(OpenRegular(nDir, sFile, ptStat));
    if (!tFile.Ok() || ptStat->st_size > nMax) {
        return false;
    }
    psData->resize((size_t)ptStat->st_size);
    size_t nDone = 0;
    while (nDone < psData->size()) {
        ssize_t n = read(tFile.Get(), &(*psData)[nDone], psData->size() - nDone);
        if (n < 0 && errno == EINTR) {
            continue;
        }
        if (n <= 0) {
            return false;
        }
        nDone += (size_t)n;
    }
    return true;
}

bool CopyWithTime(int nFromDir, int nToDir, const std::string& sFile) {
    struct stat tStat;
    Fd tFrom(OpenRegular(nFromDir, sFile, &tStat));
    Fd tTo(tFrom.Ok() ? CreateNew(nToDir, sFile) : -1);
    if (!tTo.Ok()) {
        return false;
    }
    char aBuffer[16384];
    for (;;) {
        ssize_t n = read(tFrom.Get(), aBuffer, sizeof(aBuffer));
        if (n < 0 && errno == EINTR) {
            continue;
        }
        if (n < 0 || (n > 0 && !WriteAll(tTo.Get(), aBuffer, (size_t)n))) {
            return false;
        }
        if (n == 0) {
            break;
        }
    }
    struct timespec aTimes[2] = {};
    aTimes[0].tv_sec = aTimes[1].tv_sec = tStat.st_mtime;
    (void)futimens(tTo.Get(), aTimes);
    return SyncAndClose(tTo);
}

// ---- the save folder ----

struct Entry {
    std::string sFile;  // as it is in the folder
    std::string sName;  // before the dot
    int nType = 0;
};

// The characters' files in a folder, by name and then type. Leftovers of an import that was cut off go to pasLeft.
bool ListEntries(int nDir, std::vector<Entry>* paEntries, std::vector<std::string>* pasLeft = nullptr) {
    int nOwn = openat(nDir, ".", O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    DIR* pDir = nOwn >= 0 ? fdopendir(nOwn) : nullptr;
    if (!pDir) {
        if (nOwn >= 0) {
            close(nOwn);
        }
        return false;
    }
    for (;;) {
        errno = 0;
        struct dirent* pEntry = readdir(pDir);
        if (!pEntry) {
            break;
        }
        Entry tEntry;
        tEntry.sFile = pEntry->d_name;
        size_t nDot = tEntry.sFile.find('.');
        if (nDot == std::string::npos) {
            continue;
        }
        tEntry.sName = tEntry.sFile.substr(0, nDot);
        std::string sType = tEntry.sFile.substr(nDot + 1);
        size_t nSuffix = sType.find('.');
        bool bLeft = nSuffix != std::string::npos;
        if (bLeft) {
            if (sType.compare(nSuffix, std::string::npos, kNewSuffix) != 0 &&
                sType.compare(nSuffix, std::string::npos, kOldSuffix) != 0) {
                continue;
            }
            sType.resize(nSuffix);
        }
        while (tEntry.nType < kTypeCount && strcasecmp(sType.c_str(), kTypes[tEntry.nType]) != 0) {
            tEntry.nType++;
        }
        if (tEntry.nType == kTypeCount || !IsCharacterName(tEntry.sName)) {
            continue;
        }
        if (!bLeft) {
            paEntries->push_back(tEntry);
        } else if (pasLeft) {
            pasLeft->push_back(tEntry.sFile);
        }
    }
    bool bRead = errno == 0;
    closedir(pDir);
    std::sort(paEntries->begin(), paEntries->end(), [](const Entry& a, const Entry& b) {
        int n = strcasecmp(a.sName.c_str(), b.sName.c_str());
        n = n != 0 ? n : a.sName.compare(b.sName);
        return n != 0 ? n < 0 : a.nType != b.nType ? a.nType < b.nType : a.sFile < b.sFile;
    });
    return bRead;
}

ImportResult ResultOf(int nError) {
    return nError == ENOSPC || nError == EDQUOT ? ImportResult::NoSpace : ImportResult::Failed;
}

// A new folder for the old files. Empty on failure.
std::string MakeBackupFolder(const std::string& sBackupDir, const std::string& sName) {
    if (!MakeFolder(sBackupDir)) {
        return "";
    }
    time_t nNow = time(nullptr);
    struct tm tNow = {};
    localtime_r(&nNow, &tNow);
    char szTime[32];
    strftime(szTime, sizeof(szTime), "%Y%m%d-%H%M%S", &tNow);
    for (int i = 1; i < 1000; i++) {
        std::string sDir = sBackupDir + "/" + sName + " " + szTime + (i > 1 ? " " + std::to_string(i) : "");
        if (!MayChange()) {
            return "";
        }
        if (mkdir(sDir.c_str(), 0777) == 0) {
            return sDir;
        }
        if (errno != EEXIST) {
            return "";
        }
    }
    return "";
}

void DropBackup(const std::string& sDir, const std::vector<Entry>& aOld) {
    if (sDir.empty()) {
        return;
    }
    Fd tDir(OpenFolder(sDir));
    for (const Entry& tOld : aOld) {
        if (tDir.Ok()) {
            (void)Remove(tDir.Get(), tOld.sFile);
        }
    }
    (void)rmdir(sDir.c_str());
}

bool CopyToBackup(int nSaves, const std::string& sBackupDir, const std::string& sName, const std::vector<Entry>& aOld,
                  std::string* psFolder) {
    *psFolder = MakeBackupFolder(sBackupDir, sName);
    if (psFolder->empty()) {
        return false;
    }
    Fd tFolder(OpenFolder(*psFolder));
    if (!tFolder.Ok()) {
        return false;
    }
    for (const Entry& tOld : aOld) {
        if (!CopyWithTime(nSaves, tFolder.Get(), tOld.sFile)) {
            return false;
        }
    }
    SyncFolder(tFolder.Get());
    Fd tParent(OpenFolder(sBackupDir));
    if (tParent.Ok()) {
        SyncFolder(tParent.Get());
    }
    return true;
}

// ---- zip ----

uint32_t Crc32(const std::string& sData) {
    uint32_t nCrc = 0xFFFFFFFF;
    for (char c : sData) {
        nCrc ^= (uint8_t)c;
        for (int i = 0; i < 8; i++) {
            nCrc = nCrc >> 1 ^ (nCrc & 1 ? 0xEDB88320 : 0);
        }
    }
    return ~nCrc;
}

void Put(std::string* psOut, uint32_t n, int nBytes) {
    for (int i = 0; i < nBytes; i++) {
        psOut->push_back((char)(n >> i * 8 & 0xFF));
    }
}

// The date in the high half, the time in the low one. Zip knows the years from 1980 to 2107.
uint32_t DosTime(time_t nTime) {
    struct tm t = {};
    localtime_r(&nTime, &t);
    if (t.tm_year < 80 || t.tm_year > 207) {
        return (1 << 5 | 1) << 16;
    }
    uint32_t nDate = (uint32_t)((t.tm_year - 80) << 9 | (t.tm_mon + 1) << 5 | t.tm_mday);
    return nDate << 16 | (uint32_t)(t.tm_hour << 11 | t.tm_min << 5 | std::min(t.tm_sec, 59) / 2);
}

}  // namespace

// Wider than the rule for making a character (CheckCharacterNameCallback in MainMenus.cpp): the game also lists and plays
// names with digits or several marks, and a backup must not leave one out without a word.
bool IsCharacterName(const std::string& sName) {
    if (sName.empty() || sName.size() > 15 || !(IsLetter(sName.front()) || IsDigit(sName.front()))) {
        return false;
    }
    for (char c : sName) {
        if (!IsLetter(c) && !IsDigit(c) && c != '-' && c != '_') {
            return false;
        }
    }
    return true;
}

std::vector<Character> ListCharacters(const std::string& sSaveDir, const SaveLimits& tLimits) {
    std::vector<Character> aCharacters;
    Fd tDir(OpenFolder(sSaveDir));
    std::vector<Entry> aEntries;
    if (!tDir.Ok() || !ListEntries(tDir.Get(), &aEntries)) {
        return aCharacters;
    }
    for (const Entry& tEntry : aEntries) {
        std::string sData;
        struct stat tStat;
        SaveHeader tHeader;
        if (tEntry.nType != kD2s || !ReadRegular(tDir.Get(), tEntry.sFile, D2_SAVE_FILE_MAX, &sData, &tStat) ||
            !ReadSaveHeader(sData, tEntry.sName, tLimits, &tHeader)) {
            continue;
        }
        Character tCharacter;
        tCharacter.sName = tEntry.sName;
        tCharacter.sClass = kClasses[tHeader.nClass];
        tCharacter.nLevel = tHeader.nLevel;
        tCharacter.bHardcore = tHeader.bHardcore;
        tCharacter.nModifiedMs = (int64_t)tStat.st_mtime * 1000;
        aCharacters.push_back(tCharacter);
    }
    return aCharacters;
}

bool MakeBackup(const std::string& sSaveDir, int64_t nMaxBytes, std::string* psZip, const BackupLabel* ptLabel) {
    psZip->clear();
    std::vector<Entry> aEntries;
    Fd tDir(OpenFolder(sSaveDir));
    // The game makes the folder at its first start: before that there are no characters.
    if (!tDir.Ok() ? errno != ENOENT : !ListEntries(tDir.Get(), &aEntries)) {
        return false;
    }
    nMaxBytes = std::min<int64_t>(nMaxBytes, 0xFFFFFFFF);
    int64_t nTotal = 22;
    uint32_t nCount = 0;
    int nCharacters = 0;
    std::string sOut;
    std::string sCentral;
    std::string sFiles;  // the label's lines
    // How much a file of this name may hold; less than 0: there is no room for it.
    const auto RoomFor = [&](const std::string& sFile) {
        return nCount == 0xFFFF ? -1 : nMaxBytes - nTotal - 30 - 46 - 2 * (int64_t)sFile.size();
    };
    const auto Add = [&](const std::string& sFile, const std::string& sData, time_t nTime) {
        nTotal += 30 + 46 + 2 * (int64_t)sFile.size() + (int64_t)sData.size();
        nCount++;
        const uint32_t nCrc = Crc32(sData);
        char szLine[32];
        snprintf(szLine, sizeof(szLine), " %u %08x\n", (unsigned)sData.size(), nCrc);
        sFiles += "File=" + sFile + szLine;

        std::string sCommon;  // what the local and the central header both hold
        Put(&sCommon, 10, 2);
        Put(&sCommon, 0, 2);
        Put(&sCommon, 0, 2);
        Put(&sCommon, DosTime(nTime), 4);
        Put(&sCommon, nCrc, 4);
        Put(&sCommon, (uint32_t)sData.size(), 4);
        Put(&sCommon, (uint32_t)sData.size(), 4);
        Put(&sCommon, (uint32_t)sFile.size(), 2);
        Put(&sCommon, 0, 2);

        Put(&sCentral, 0x02014B50, 4);
        Put(&sCentral, 3 << 8 | 10, 2);
        sCentral += sCommon;
        Put(&sCentral, 0, 2);
        Put(&sCentral, 0, 2);
        Put(&sCentral, 0, 2);
        Put(&sCentral, (uint32_t)0100644 << 16, 4);
        Put(&sCentral, (uint32_t)sOut.size(), 4);
        sCentral += sFile;

        Put(&sOut, 0x04034B50, 4);
        sOut += sCommon + sFile + sData;
    };
    for (const Entry& tEntry : aEntries) {
        struct stat tStat;
        if (fstatat(tDir.Get(), tEntry.sFile.c_str(), &tStat, AT_SYMLINK_NOFOLLOW) != 0) {
            return false;
        }
        if (!S_ISREG(tStat.st_mode)) {
            continue;
        }
        std::string sData;
        const int64_t nRoom = RoomFor(tEntry.sFile);
        if (nRoom < 0 || !ReadRegular(tDir.Get(), tEntry.sFile, nRoom, &sData, &tStat)) {
            return false;
        }
        Add(tEntry.sFile, sData, tStat.st_mtime);
        nCharacters += tEntry.nType == kD2s;
    }
    if (ptLabel) {
        const std::string sText = "App=" + ptLabel->sApp + "\nGame=" + ptLabel->sGame + "\nPatchSha=" + ptLabel->sPatchSha +
                                  "\nCharacters=" + std::to_string(nCharacters) + "\n" + sFiles;
        if (RoomFor(kBackupLabelFile) < (int64_t)sText.size()) {
            return false;
        }
        Add(kBackupLabelFile, sText, time(nullptr));
    }
    if (nTotal > nMaxBytes) {
        return false;
    }
    uint32_t nCentralAt = (uint32_t)sOut.size();
    sOut += sCentral;
    Put(&sOut, 0x06054B50, 4);
    Put(&sOut, 0, 4);
    Put(&sOut, nCount, 2);
    Put(&sOut, nCount, 2);
    Put(&sOut, (uint32_t)sCentral.size(), 4);
    Put(&sOut, nCentralAt, 4);
    Put(&sOut, 0, 2);
    *psZip = std::move(sOut);
    return true;
}

ImportResult ImportCharacter(const std::string& sSaveDir, const std::string& sBackupDir, const std::string& sName,
                             const std::vector<SaveFile>& aFiles, bool bReplace, const SaveLimits& tLimits) {
    if (!IsCharacterName(sName)) {
        return ImportResult::BadSave;
    }
    const std::string* apNew[kTypeCount] = {};
    int64_t nTotal = 0;
    for (const SaveFile& tFile : aFiles) {
        int nType = 0;
        while (nType < kTypeCount && tFile.sType != kTypes[nType]) {
            nType++;
        }
        nTotal += (int64_t)tFile.sData.size();
        if (nType == kTypeCount || apNew[nType] || nTotal > kMaxCharacterBody) {
            return ImportResult::BadSave;
        }
        apNew[nType] = &tFile.sData;
        bool bSafe = nType == kKey   ? KeysAreSafe(tFile.sData)
                     : nType == kMap ? MapListIsSafe(tFile.sData)
                     : nType != kD2s ? MapIsSafe(tFile.sData, tLimits)
                                     : true;
        if (!bSafe) {
            return ImportResult::BadSave;
        }
    }
    SaveHeader tHeader;
    if (!apNew[kD2s] || !ReadSaveHeader(*apNew[kD2s], sName, tLimits, &tHeader)) {
        return ImportResult::BadSave;
    }

    if (!MakeFolder(sSaveDir)) {
        return ResultOf(errno);
    }
    Fd tDir(OpenFolder(sSaveDir));
    std::vector<Entry> aOld;
    std::vector<std::string> asLeft;
    if (!tDir.Ok() || !ListEntries(tDir.Get(), &aOld, &asLeft)) {
        return ResultOf(errno);
    }
    aOld.erase(std::remove_if(aOld.begin(), aOld.end(),
                              [&](const Entry& t) { return strcasecmp(t.sName.c_str(), sName.c_str()) != 0; }),
               aOld.end());
    if (!aOld.empty() && !bReplace) {
        return ImportResult::Exists;
    }
    // Nothing is lost here: an old file gets this suffix only once its copy is in the backup folder.
    for (const std::string& sLeft : asLeft) {
        (void)Remove(tDir.Get(), sLeft);
    }

    // Old files are whole in the backup, then new ones whole on the disk, before the renames, which need no space.
    std::string sFolder;
    if (!aOld.empty() && !CopyToBackup(tDir.Get(), sBackupDir, sName, aOld, &sFolder)) {
        int nError = errno;
        DropBackup(sFolder, aOld);
        return ResultOf(nError);
    }
    bool bDone = true;
    for (int i = 0; i < kTypeCount && bDone; i++) {
        bDone = !apNew[i] || WriteNew(tDir.Get(), sName + "." + kTypes[i] + kNewSuffix, *apNew[i]);
    }
    std::vector<std::pair<std::string, std::string>> aRenames;
    auto Swap = [&](const std::string& sFrom, const std::string& sTo) {
        bDone = bDone && Rename(tDir.Get(), sFrom, sTo);
        if (bDone) {
            aRenames.emplace_back(sFrom, sTo);
        }
    };
    for (int i = 0; i < kTypeCount; i++) {
        std::string sFinal = sName + "." + kTypes[i];
        for (const Entry& tOld : aOld) {
            // The new .d2s replaces one of the same name in a single step, so that the character is always there.
            if (tOld.nType == i && (i != kD2s || tOld.sFile != sFinal)) {
                Swap(tOld.sFile, tOld.sFile + kOldSuffix);
            }
        }
        if (apNew[i]) {
            Swap(sFinal + kNewSuffix, sFinal);
        }
    }
    if (!bDone) {
        int nError = errno;
        bool bBack = true;
        for (auto it = aRenames.rbegin(); it != aRenames.rend(); ++it) {
            bBack = Rename(tDir.Get(), it->second, it->first) && bBack;
        }
        for (int i = 0; i < kTypeCount; i++) {
            (void)Remove(tDir.Get(), sName + "." + kTypes[i] + kNewSuffix);
        }
        if (bBack) {
            DropBackup(sFolder, aOld);
        }
        return ResultOf(nError);
    }
    SyncFolder(tDir.Get());
    for (const auto& tRename : aRenames) {
        if (tRename.second == tRename.first + kOldSuffix) {
            (void)Remove(tDir.Get(), tRename.second);
        }
    }
    return aOld.empty() ? ImportResult::Saved : ImportResult::SavedAndKept;
}

RestoreFinish FinishRestore(const StashFile::Lock& tLock) {
    RestoreFinish t;
    if (!tLock.IsHeld()) {
        t.eIs = RestoreFinish::Is::NotNow;
        t.nError = tLock.Error();
    }
    return t;
}

}  // namespace PhoneSetup

#endif  // !defined(_WIN32)
