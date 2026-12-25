// PhoneSetup: the characters (PhoneSetup.h).
// The build looks for the next include to leave d2_platform.h out of this unit (_reads_host in cmake/*-modern.cmake):
// its Winsock names clash with the host's sockets.
#if 0
#include "Source/StormMac/Win32Posix/Win32PosixHost.h"
#endif
#if !defined(_WIN32)

#include "Source/D2Headers/D2SaveSize.h"
#include "Source/StormMac/Win32Posix/PhoneSetupInternal.h"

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

const char* const kStashFiles[2] = {"SharedStash-Softcore.d2pstash", "SharedStash-Hardcore.d2pstash"};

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

// The label's lines for the shared stashes.
const char* const kStashKeys[] = {"StashSoftcore", "StashHardcore"};

const char* const kClasses[] = {"Amazon", "Sorceress", "Necromancer", "Paladin", "Barbarian", "Druid", "Assassin"};
constexpr uint32_t kClassCount = 7;

bool IsLetter(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'); }
bool IsDigit(char c) { return c >= '0' && c <= '9'; }
bool SameText(const std::string& a, const std::string& b) { return strcasecmp(a.c_str(), b.c_str()) == 0; }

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

// The files of one character by type; null: it has none of that type.
using ByType = std::array<const std::string*, kTypeCount>;

bool CharacterIsSafe(const std::string& sName, const ByType& apFiles, const SaveLimits& tLimits, SaveHeader* ptHeader) {
    int64_t nTotal = 0;
    for (int i = 0; i < kTypeCount; i++) {
        if (!apFiles[i]) {
            continue;
        }
        const std::string& s = *apFiles[i];
        nTotal += (int64_t)s.size();
        if (!(i == kKey ? KeysAreSafe(s) : i == kMap ? MapListIsSafe(s) : i == kD2s || MapIsSafe(s, tLimits))) {
            return false;
        }
    }
    return nTotal <= kMaxCharacterBody && apFiles[kD2s] && ReadSaveHeader(*apFiles[kD2s], sName, tLimits, ptHeader);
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
    if (!tFile.Ok()) {
        return false;
    }
    if (ptStat->st_size > nMax) {
        errno = EFBIG;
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
            errno = n == 0 ? EIO : errno;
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

uint32_t CrcOf(const std::string& sData) { return Crc32(0, sData.data(), sData.size()); }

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
        tCharacter.nSize = (int64_t)tStat.st_size;
        aCharacters.push_back(tCharacter);
    }
    return aCharacters;
}

bool MakeBackup(const std::string& sSaveDir, int64_t nMaxBytes, std::string* psZip, const BackupLabel* ptLabel,
                const std::string& sOnly) {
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
        const uint32_t nCrc = CrcOf(sData);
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
        if (!S_ISREG(tStat.st_mode) || (!sOnly.empty() && !SameText(tEntry.sName, sOnly))) {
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
    std::string sStashes;  // the label's lines
    for (int i = 0; i < 2 && sOnly.empty(); i++) {
        const std::string sFile = kStashFiles[i];
        struct stat tStat;
        const bool bThere = tDir.Ok() && fstatat(tDir.Get(), sFile.c_str(), &tStat, AT_SYMLINK_NOFOLLOW) == 0;
        if (!bThere && tDir.Ok() && errno != ENOENT) {
            return false;
        }
        if (bThere) {
            std::string sData;
            const int64_t nRoom = RoomFor(sFile);
            if (nRoom < 0 || !ReadRegular(tDir.Get(), sFile, nRoom, &sData, &tStat)) {
                return false;
            }
            Add(sFile, sData, tStat.st_mtime);
        }
        sStashes += std::string("\n") + kStashKeys[i] + (bThere ? "=file" : "=none");
    }
    if (ptLabel) {
        const std::string sText = "App=" + ptLabel->sApp + "\nGame=" + ptLabel->sGame + "\nPatchSha=" + ptLabel->sPatchSha +
                                  "\nId=" + ptLabel->sId + sStashes + "\nCharacters=" + std::to_string(nCharacters) + "\n" + sFiles;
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
                             const std::vector<SaveFile>& aFiles, bool bReplace, const SaveLimits& tLimits,
                             const std::string& sGame) {
    if (!IsCharacterName(sName)) {
        return ImportResult::BadSave;
    }
    ByType apNew = {};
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
    }
    SaveHeader tHeader;
    if (!CharacterIsSafe(sName, apNew, tLimits, &tHeader)) {
        return ImportResult::BadSave;
    }

    if (!MakeFolder(sSaveDir)) {
        return ResultOf(errno);
    }
    const OpenSaves tSaves(sSaveDir, sGame);
    if (!tSaves.IsWhole(tHeader.bHardcore ? StashFile::Kind::Hardcore : StashFile::Kind::Softcore)) {
        return ResultOf(tSaves.Error());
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
    // The one that is replaced can be of the other kind, or not readable.
    if (!tSaves.IsWhole() && !aOld.empty()) {
        for (const Entry& tOld : aOld) {
            std::string sData;
            struct stat tStat;
            SaveHeader tThere;
            if (tOld.nType == kD2s && (!ReadRegular(tDir.Get(), tOld.sFile, D2_SAVE_FILE_MAX, &sData, &tStat) ||
                                       !ReadSaveHeader(sData, tOld.sName, tLimits, &tThere) || tThere.bHardcore != tHeader.bHardcore)) {
                return ResultOf(tSaves.Error());
            }
        }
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

// ---- the Save folder, with what was cut off finished ----

namespace {

std::recursive_mutex g_tSaves;

// Beside Save: "Name=<whose>" for each save that was set aside and not told yet. While a last save is being finished also
// "Watch" and "Had=<aside file>" for each one before: a new one then is of a save that nobody told of. "Restore" for a restore
// that was put aside (RestoreFinish::Is::SetAside) and not told yet.
const char* const kKeptSuffix = " set aside";
const char* const kNewKeptSuffix = " set aside.new";

// Beside Save, on the same file system: a restore that is not finished. See FinishRestore.
const char* const kRestoreSuffix = " restore";
const char* const kRestoreList = "list";
const char* const kNewRestoreList = "list.new";

struct KeptList {
    std::vector<std::string> asNames;
    bool bWatch = false;
    std::vector<std::string> asHad;
    bool bRestore = false;
};

KeptList ReadKept(const std::string& sSaveDir) {
    KeptList t;
    std::string sText;
    struct stat tStat;
    if (!ReadRegular(AT_FDCWD, sSaveDir + kKeptSuffix, 1 << 20, &sText, &tStat)) {
        return t;
    }
    for (size_t nAt = 0, nEnd; (nEnd = sText.find('\n', nAt)) != std::string::npos; nAt = nEnd + 1) {
        const std::string sLine = sText.substr(nAt, nEnd - nAt);
        if (sLine == "Watch") {
            t.bWatch = true;
        } else if (sLine == "Restore") {
            t.bRestore = true;
        } else if (sLine.compare(0, 4, "Had=") == 0) {
            t.asHad.push_back(sLine.substr(4));
        } else if (sLine.compare(0, 5, "Name=") == 0 && (sLine.size() == 5 || IsCharacterName(sLine.substr(5)))) {
            t.asNames.push_back(sLine.substr(5));
        }
    }
    return t;
}

bool WriteKept(const std::string& sSaveDir, const KeptList& t) {
    const std::string sPath = sSaveDir + kKeptSuffix, sNew = sSaveDir + kNewKeptSuffix;
    if (t.asNames.empty() && !t.bWatch && !t.bRestore) {
        return MayChange() && (unlink(sPath.c_str()) == 0 || errno == ENOENT);
    }
    std::string sText = std::string(t.bRestore ? "Restore\n" : "") + (t.bWatch ? "Watch\n" : "");
    for (const std::string& s : t.asHad) {
        sText += "Had=" + s + "\n";
    }
    for (const std::string& s : t.asNames) {
        sText += "Name=" + s + "\n";
    }
    (void)unlink(sNew.c_str());
    if (WriteNew(AT_FDCWD, sNew, sText) && Rename(AT_FDCWD, sNew, sPath)) {
        return true;
    }
    (void)unlink(sNew.c_str());
    return false;
}

std::vector<std::string> SharedStashFiles(const std::string& sSaveDir, const char* szStart) {
    std::vector<std::string> as;
    if (DIR* const pDir = opendir(sSaveDir.c_str())) {
        while (const struct dirent* pEntry = readdir(pDir)) {
            if (strncmp(pEntry->d_name, szStart, strlen(szStart)) == 0) {
                as.push_back(pEntry->d_name);
            }
        }
        closedir(pDir);
    }
    return as;
}
std::vector<std::string> AsideFiles(const std::string& sSaveDir) { return SharedStashFiles(sSaveDir, "SharedStash-Aside-"); }
bool HasPending(const std::string& sSaveDir) { return !SharedStashFiles(sSaveDir, "SharedStash-Pending-").empty(); }

}  // namespace

OpenSaves::OpenSaves(const std::string& sSaveDir, const std::string& sGame, bool bMake) : m_tGuard(g_tSaves) {
    struct stat tStat;
    if (bMake ? !MakeFolder(sSaveDir) : false) {
        m_nError = errno;
        m_abWhole = {{false, false}};
        return;
    }
    if (stat(sSaveDir.c_str(), &tStat) != 0 && errno == ENOENT &&
        stat((sSaveDir + kRestoreSuffix + "/" + kRestoreList).c_str(), &tStat) != 0 && errno == ENOENT) {
        return;
    }
    m_ptLock.reset(new StashFile::Lock(sSaveDir, sGame));
    const RestoreFinish tFinish = FinishRestore(*m_ptLock);
    if (!tFinish.MayLoad()) {
        m_nError = tFinish.nError;
        m_abWhole = {{false, false}};
        return;
    }
    KeptList tKept = ReadKept(sSaveDir);
    const std::vector<std::string> asAside = tKept.bWatch || HasPending(sSaveDir) ? AsideFiles(sSaveDir) : std::vector<std::string>();
    if (tKept.bWatch) {
        for (const std::string& s : asAside) {
            if (std::find(tKept.asHad.begin(), tKept.asHad.end(), s) == tKept.asHad.end()) {
                tKept.asNames.push_back("");
            }
        }
    }
    const bool bWatch = tKept.bWatch || HasPending(sSaveDir);
    if (bWatch) {
        tKept.bWatch = true;
        tKept.asHad = asAside;
        (void)WriteKept(sSaveDir, tKept);  // on a full disk the setting aside may work all the same, and is told below
    }
    for (int i = 0; i < 2; i++) {
        const StashFile::Recovered t = StashFile::Recover(*m_ptLock, static_cast<StashFile::Kind>(i));
        if (!t.sFile.empty()) {
            tKept.asNames.push_back(t.sName);
        }
        if (!t.MayLoad()) {
            m_abWhole[i] = false;
            // Space can be made at once, so that is what the player is told of the two.
            if (t.eAnswer != StashFile::Recovery::TooNew) {
                m_nError = t.nError;
            }
            m_bTooNew = m_nError == 0;
        }
    }
    if (bWatch) {
        tKept.bWatch = false;
        tKept.asHad.clear();
        (void)WriteKept(sSaveDir, tKept);  // else the next one finds the aside file, and tells it without the name
    }
}

std::vector<std::string> KeptSaves(const std::string& sSaveDir) {
    const std::lock_guard<std::recursive_mutex> tGuard(g_tSaves);
    return ReadKept(sSaveDir).asNames;
}

bool ForgetKeptSaves(const std::string& sSaveDir) {
    const std::lock_guard<std::recursive_mutex> tGuard(g_tSaves);
    KeptList t = ReadKept(sSaveDir);
    t.asNames.clear();
    return WriteKept(sSaveDir, t);
}

const char* const kRestoreSetAside = "A restore could not be finished. Characters and shared stash may be from different days. "
                                     "Restore the backup again.";

bool ForgetSetAside(const StashFile::Lock& tLock) {
    const std::lock_guard<std::recursive_mutex> tGuard(g_tSaves);
    KeptList t = ReadKept(tLock.Dir());
    if (!t.bRestore) {
        return true;
    }
    t.bRestore = false;
    return WriteKept(tLock.Dir(), t);
}

bool HasStash(const std::string& sSaveDir) {
    struct stat tStat;
    return std::any_of(std::begin(kStashFiles), std::end(kStashFiles),
                       [&](const char* sz) { return lstat((sSaveDir + "/" + sz).c_str(), &tStat) == 0; });
}

StashCount CountStash(const OpenSaves& tSaves) {
    StashCount t;
    for (int i = 0; i < 2 && tSaves.Lock(); i++) {
        StashFile::Stash tStash;
        const StashFile::State eState = StashFile::Read(*tSaves.Lock(), static_cast<StashFile::Kind>(i), &tStash);
        if (eState == StashFile::State::Missing) {
            continue;
        }
        const bool bRead = eState == StashFile::State::Whole;
        t.bRead = t.bRead && bRead;
        t.bThere = t.bThere || !bRead || !StashFile::IsEmpty(tStash);
        for (const auto& aPage : tStash.aPages) {
            t.nItems += (int64_t)aPage.size();
        }
        for (const StashFile::Stack& tStack : tStash.aStacks) {
            t.nItems += tStack.nCount;
        }
        t.nGold += tStash.nGold;
    }
    return t;
}

// ---- reading a backup ----

bool ReadZip(const std::string& s, std::vector<ZipEntry>* paEntries) {
    constexpr size_t kLocalSize = 30, kCentralSize = 46, kEndSize = 22;
    if (s.size() < kEndSize) {
        return false;
    }
    const size_t nEnd = s.size() - kEndSize;
    const size_t nCount = U16(s, nEnd + 8), nDirSize = U32(s, nEnd + 12), nDir = U32(s, nEnd + 16);
    if (U32(s, nEnd) != 0x06054B50 || U32(s, nEnd + 4) != 0 || U16(s, nEnd + 10) != nCount || U16(s, nEnd + 20) != 0 ||
        nDir > nEnd || nDirSize != nEnd - nDir) {
        return false;
    }
    size_t nCentral = nDir, nLocal = 0;
    for (size_t i = 0; i < nCount; i++) {
        if (nEnd - nCentral < kCentralSize || U32(s, nCentral) != 0x02014B50) {
            return false;
        }
        ZipEntry t;
        t.nTime = U32(s, nCentral + 12);
        t.nCrc = U32(s, nCentral + 16);
        t.nSize = U32(s, nCentral + 24);
        const size_t nName = U16(s, nCentral + 28);
        const bool bPlain = U16(s, nCentral + 8) == 0 && U16(s, nCentral + 10) == 0 && U32(s, nCentral + 20) == t.nSize &&
                            U16(s, nCentral + 30) == 0 && U16(s, nCentral + 32) == 0;
        if (!bPlain || nEnd - nCentral - kCentralSize < nName || U32(s, nCentral + 42) != nLocal) {
            return false;
        }
        t.sName = s.substr(nCentral + kCentralSize, nName);
        // The local header says the same, from the version to the length of the extra field.
        if (nDir - nLocal < kLocalSize || U32(s, nLocal) != 0x04034B50 ||
            s.compare(nLocal + 4, 26, s, nCentral + 6, 26) != 0 || nDir - nLocal - kLocalSize < nName ||
            s.compare(nLocal + kLocalSize, nName, t.sName) != 0) {
            return false;
        }
        t.nAt = nLocal + kLocalSize + nName;
        if (nDir - t.nAt < t.nSize || Crc32(0, s.data() + t.nAt, t.nSize) != t.nCrc) {
            return false;
        }
        nLocal = t.nAt + t.nSize;
        nCentral += kCentralSize + nName;
        paEntries->push_back(t);
    }
    return nCentral == nEnd && nLocal == nDir;
}

bool ReadZipLabel(const std::string& sZip, std::vector<ZipEntry>* paEntries, ZipLabel* ptLabel) {
    if (paEntries->empty() || paEntries->back().sName != kBackupLabelFile) {
        return false;
    }
    const std::string sText = sZip.substr(paEntries->back().nAt, paEntries->back().nSize);
    paEntries->pop_back();
    size_t nAt = 0;
    while (nAt < sText.size()) {
        const size_t nEnd = sText.find('\n', nAt), nIs = sText.find('=', nAt);
        if (nEnd == std::string::npos) {
            return false;  // cut short
        }
        if (nIs < nEnd) {
            const std::string sKey = sText.substr(nAt, nIs - nAt), sValue = sText.substr(nIs + 1, nEnd - nIs - 1);
            if (sKey == "File") {
                ptLabel->asFiles.push_back(sValue);
            } else if (!ptLabel->aValues.emplace(sKey, sValue).second) {
                return false;
            }
        }
        nAt = nEnd + 1;
    }
    std::vector<std::string> asFiles;
    for (const ZipEntry& t : *paEntries) {
        char szLine[32];
        snprintf(szLine, sizeof(szLine), " %u %08x", (unsigned)t.nSize, t.nCrc);
        asFiles.push_back(t.sName + szLine);
    }
    std::sort(asFiles.begin(), asFiles.end());
    std::sort(ptLabel->asFiles.begin(), ptLabel->asFiles.end());
    return ptLabel->asFiles == asFiles;
}

bool SplitSaveName(const std::string& sFile, std::string* psName, std::string* psType) {
    const size_t nDot = sFile.find('.');
    if (nDot == std::string::npos) {
        return false;
    }
    *psName = sFile.substr(0, nDot);
    *psType = sFile.substr(nDot + 1);
    for (char& c : *psType) {
        c = c >= 'A' && c <= 'Z' ? static_cast<char>(c + 32) : c;
    }
    return IsCharacterName(*psName) &&
           std::any_of(std::begin(kTypes), std::end(kTypes), [&](const char* sz) { return *psType == sz; });
}

BackupFault CheckBackup(const std::string& sZip, const RequestedGame& tGame, Backup* ptBackup) {
    *ptBackup = Backup();
    std::vector<ZipEntry> aEntries;
    ZipLabel tLabel;
    if ((int64_t)sZip.size() > kMaxBackup || !ReadZip(sZip, &aEntries) || aEntries.empty()) {
        return BackupFault::Broken;
    }
    Backup t;
    t.nTime = aEntries.back().nTime;
    if (!ReadZipLabel(sZip, &aEntries, &tLabel) || tLabel.aValues["App"] != kBackupApp) {
        return BackupFault::Broken;
    }

    struct Group {
        std::string sName;
        std::array<std::string, kTypeCount> aData;
        ByType apFiles = {};
    };
    std::vector<Group> aGroups;
    std::array<const ZipEntry*, 2> apStash = {};
    int nD2s = 0;
    for (const ZipEntry& tEntry : aEntries) {
        const int nStash = tEntry.sName == kStashFiles[0] ? 0 : tEntry.sName == kStashFiles[1] ? 1 : -1;
        if (nStash >= 0) {
            if (apStash[nStash]) {
                return BackupFault::Broken;
            }
            apStash[nStash] = &tEntry;
            continue;
        }
        std::string sName, sType;
        if (!SplitSaveName(tEntry.sName, &sName, &sType)) {
            return BackupFault::Broken;
        }
        auto it = std::find_if(aGroups.begin(), aGroups.end(), [&](const Group& tGroup) { return SameText(tGroup.sName, sName); });
        if (it == aGroups.end()) {
            aGroups.emplace_back();
            it = aGroups.end() - 1;
            it->sName = sName;
        }
        const int nType = (int)(std::find(std::begin(kTypes), std::end(kTypes), sType) - std::begin(kTypes));
        if (it->apFiles[nType]) {
            return BackupFault::Broken;
        }
        if (nType == kD2s) {
            it->sName = sName;
            nD2s++;
        }
        it->aData[nType] = sZip.substr(tEntry.nAt, tEntry.nSize);
        it->apFiles[nType] = &it->aData[nType];
    }
    if (tLabel.aValues["Characters"] != std::to_string(nD2s)) {
        return BackupFault::Broken;
    }

    // A mod is known by its patch, as for single characters: the player may have named it otherwise on another phone.
    const std::string sId = tLabel.aValues["Id"], sSha = tLabel.aValues["PatchSha"];
    const bool bMod = !tGame.sId.empty();
    if ((!sId.empty() && !IsModId(sId)) || sSha != tGame.tLabel.sPatchSha ||
        (bMod ? sSha.empty() && sId != tGame.sId : !sId.empty() || tLabel.aValues["Game"] != tGame.tLabel.sGame)) {
        return BackupFault::OtherGame;
    }

    std::array<bool, 2> abKind = {{false, false}};
    for (Group& tGroup : aGroups) {
        if (!tGroup.apFiles[kD2s]) {
            continue;  // no character, and the game lists none
        }
        for (int i = 0; i < kTypeCount; i++) {
            tGroup.apFiles[i] = tGroup.apFiles[i] ? &tGroup.aData[i] : nullptr;  // the vector may have moved it
        }
        SaveHeader tHeader;
        if (!CharacterIsSafe(tGroup.sName, tGroup.apFiles, tGame.tLimits, &tHeader)) {
            t.asLeftOut.push_back(tGroup.sName);
            continue;
        }
        abKind[tHeader.bHardcore] = true;
        t.asNames.push_back(tGroup.sName);
        for (int i = 0; i < kTypeCount; i++) {
            if (tGroup.apFiles[i]) {
                t.aFiles.emplace_back(tGroup.sName + "." + kTypes[i], std::move(tGroup.aData[i]));
            }
        }
    }
    if (t.asNames.empty() && !t.asLeftOut.empty()) {
        return BackupFault::NoCharacters;
    }

    bool bAny = false;
    for (int i = 0; i < 2; i++) {
        const auto itSaid = tLabel.aValues.find(kStashKeys[i]);
        const std::string sSaid = itSaid == tLabel.aValues.end() ? "" : itSaid->second;
        if (itSaid != tLabel.aValues.end() && sSaid != (apStash[i] ? "file" : "none")) {
            return BackupFault::Broken;
        }
        if (!apStash[i]) {
            t.aeStash[i] = !abKind[i] ? StashThen::Unknown : sSaid.empty() ? StashThen::Unsaid : StashThen::None;
            bAny = bAny || t.aeStash[i] == StashThen::None;
            continue;
        }
        if (apStash[i]->nSize > StashFile::kMaxStashBytes) {
            return BackupFault::StashTooLarge;
        }
        const char* const p = sZip.data() + apStash[i]->nAt;
        StashFile::Bytes aBytes(p, p + apStash[i]->nSize);
        StashFile::Stash tStash;
        const StashFile::Kind eKind = static_cast<StashFile::Kind>(i);
        const StashFile::State eState = StashFile::Parse(aBytes, sId, eKind, &tStash);
        if (eState != StashFile::State::Whole) {
            return eState == StashFile::State::TooNew ? BackupFault::StashTooNew : BackupFault::StashDamaged;
        }
        // The same mod under another id: the file says whose it is.
        if (sId != tGame.sId && !StashFile::Build(tStash, tGame.sId, eKind, &aBytes)) {
            return BackupFault::StashDamaged;
        }
        t.aeStash[i] = StashThen::File;
        t.aFiles.emplace_back(kStashFiles[i], std::string(aBytes.begin(), aBytes.end()));
        bAny = true;
    }
    if (!bAny) {
        return BackupFault::NoStash;
    }
    *ptBackup = std::move(t);
    return BackupFault::None;
}

Beside LookBeside(const std::string& sSaveDir, const Backup& tBackup) {
    Beside t;
    Fd tDir(OpenFolder(sSaveDir));
    std::vector<Entry> aEntries;
    if (!tDir.Ok() || !ListEntries(tDir.Get(), &aEntries)) {
        return t;
    }
    struct stat tStat;
    for (int i = 0; i < 2; i++) {
        t.abStash[i] = fstatat(tDir.Get(), kStashFiles[i], &tStat, AT_SYMLINK_NOFOLLOW) == 0;
    }
    const auto IsIn = [](const std::vector<std::string>& as, const std::string& sName) {
        return std::any_of(as.begin(), as.end(), [&](const std::string& s) { return SameText(s, sName); });
    };
    const auto Changes = [&](int nKind) {
        return tBackup.aeStash[nKind] == StashThen::File || (tBackup.aeStash[nKind] == StashThen::None && t.abStash[nKind]);
    };
    for (const Entry& tEntry : aEntries) {
        if (tEntry.nType != kD2s || IsIn(tBackup.asNames, tEntry.sName)) {
            continue;
        }
        // Only the kind counts here, which is at one place since 1.09's saves and at another before.
        std::string sData;
        const bool bRead = ReadRegular(tDir.Get(), tEntry.sFile, D2_SAVE_FILE_MAX, &sData, &tStat) && sData.size() >= 0x28;
        const int nKind = !bRead ? -1 : (U32(sData, U32(sData, 4) >= 0x5C ? 0x24 : 0x18) & 4) != 0;
        if (nKind < 0 ? !Changes(0) && !Changes(1) : !Changes(nKind)) {
            continue;
        }
        (IsIn(tBackup.asLeftOut, tEntry.sName) ? t.asLeftOut : t.asNewer).push_back(tEntry.sName);
    }
    return t;
}

// ---- restoring it ----
//
// "Save restore", beside Save: the new files, and "list", which makes them count. Without a list the folder is a leftover.
//   Version=1
//   Delete=<file> <size> <CRC-32>   goes from Save, if it is still that
//   Put=<file>                      moves from here into Save, over an old one
//   Name=<character>                its .d2s is a known one now (StashFile::Seen)
//   Sum=<CRC-32 of all lines before>

namespace {

struct RestoreList {
    struct Delete {
        std::string sFile;
        uint32_t nSize = 0;
        uint32_t nCrc = 0;
    };
    std::vector<Delete> aDelete;
    std::vector<std::string> asPut;
    std::vector<std::string> asNames;
};

std::string Hex(uint32_t n) {
    char sz[16];
    snprintf(sz, sizeof(sz), "%08x", n);
    return sz;
}

std::string RestoreListText(const RestoreList& t) {
    std::string s = "Version=1\n";
    for (const auto& tDelete : t.aDelete) {
        s += "Delete=" + tDelete.sFile + " " + std::to_string(tDelete.nSize) + " " + Hex(tDelete.nCrc) + "\n";
    }
    for (const std::string& sFile : t.asPut) {
        s += "Put=" + sFile + "\n";
    }
    for (const std::string& sName : t.asNames) {
        s += "Name=" + sName + "\n";
    }
    return s + "Sum=" + Hex(CrcOf(s)) + "\n";
}

bool IsSaveFile(const std::string& sFile) {
    std::string sName, sType;
    return sFile == kStashFiles[0] || sFile == kStashFiles[1] || SplitSaveName(sFile, &sName, &sType);
}

// 0, or the errno that says why not.
int ParseRestoreList(const std::string& sText, RestoreList* pt) {
    const size_t nSum = sText.rfind("Sum=");
    if (nSum == std::string::npos || sText.substr(nSum) != "Sum=" + Hex(CrcOf(sText.substr(0, nSum))) + "\n") {
        return EBADMSG;
    }
    size_t nAt = 0;
    while (nAt < nSum) {
        const size_t nEnd = sText.find('\n', nAt), nIs = sText.find('=', nAt);
        if (nIs >= nEnd) {
            return EBADMSG;
        }
        const std::string sKey = sText.substr(nAt, nIs - nAt), sValue = sText.substr(nIs + 1, nEnd - nIs - 1);
        if (nAt == 0) {
            if (sKey != "Version" || sValue != "1") {
                return ENOTSUP;
            }
        } else if (sKey == "Put" && IsSaveFile(sValue)) {
            pt->asPut.push_back(sValue);
        } else if (sKey == "Name" && IsCharacterName(sValue)) {
            pt->asNames.push_back(sValue);
        } else if (sKey == "Delete") {
            RestoreList::Delete t;
            char szFile[64];
            unsigned nSize = 0, nCrc = 0;
            if (sscanf(sValue.c_str(), "%63s %u %8x", szFile, &nSize, &nCrc) != 3 || !IsSaveFile(szFile)) {
                return EBADMSG;
            }
            t.sFile = szFile;
            t.nSize = nSize;
            t.nCrc = nCrc;
            pt->aDelete.push_back(t);
        } else {
            return EBADMSG;
        }
        nAt = nEnd + 1;
    }
    return 0;
}

// False for a real error; a file system that can't sync a folder is none.
bool SyncFolderSafely(int nDir) {
    return MayChange() && (fsync(nDir) == 0 || errno == EINVAL || errno == ENOTSUP || errno == EOPNOTSUPP || errno == ENOSYS);
}

bool SyncParentOf(const std::string& sDir) {
    const size_t nSlash = sDir.rfind('/');
    Fd tParent(OpenFolder(nSlash == std::string::npos ? "." : nSlash == 0 ? "/" : sDir.substr(0, nSlash)));
    return tParent.Ok() && SyncFolderSafely(tParent.Get());
}

bool FileNames(int nDir, std::vector<std::string>* pas) {
    const int nOwn = openat(nDir, ".", O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    DIR* const pDir = nOwn >= 0 ? fdopendir(nOwn) : nullptr;
    if (!pDir) {
        const int nError = errno;
        if (nOwn >= 0) {
            close(nOwn);
        }
        errno = nError;
        return false;
    }
    errno = 0;
    while (const struct dirent* pEntry = readdir(pDir)) {
        const std::string s = pEntry->d_name;
        if (s != "." && s != "..") {
            pas->push_back(s);
        }
        errno = 0;
    }
    const int nError = errno;
    closedir(pDir);
    errno = nError;
    return nError == 0;
}

// Only once no list is in it, on the disk too. What stays is a leftover, for the next time.
void RemoveStaging(int nStage, const std::string& sStage) {
    std::vector<std::string> as;
    (void)FileNames(nStage, &as);
    for (const std::string& s : as) {
        (void)Remove(nStage, s);
    }
    if (MayChange()) {
        (void)rmdir(sStage.c_str());
    }
}

// Deletes, moves and notes what the list says; each step may have been done before.
bool WorkOff(const RestoreList& tList, const StashFile::Lock& tLock, int nStage) {
    Fd tSave(OpenFolder(tLock.Dir()));
    std::vector<std::string> asThere;
    if (!tSave.Ok() || !FileNames(tSave.Get(), &asThere)) {
        return false;
    }
    for (const auto& t : tList.aDelete) {
        // By the folder's own spelling: some file systems would find "Bram.d2s" for "BRAM.d2s".
        if (std::find(asThere.begin(), asThere.end(), t.sFile) == asThere.end()) {
            continue;
        }
        std::string sData;
        struct stat tStat;
        if (!ReadRegular(tSave.Get(), t.sFile, kMaxBackup, &sData, &tStat)) {
            if (errno == ENOENT || errno == EFBIG) {
                continue;
            }
            return false;
        }
        if (sData.size() == t.nSize && CrcOf(sData) == t.nCrc && !Remove(tSave.Get(), t.sFile)) {
            return false;
        }
    }
    for (const std::string& sFile : tList.asPut) {
        if (!MayChange() || (renameat(nStage, sFile.c_str(), tSave.Get(), sFile.c_str()) != 0 && errno != ENOENT)) {
            return false;
        }
    }
    if (!SyncFolderSafely(tSave.Get())) {
        return false;
    }
    StashFile::Seen::MakeNew(tLock, tList.asNames);
    return true;
}

}  // namespace

RestoreFinish FinishRestore(const StashFile::Lock& tLock) {
    const auto NotNow = [](int nError) {
        RestoreFinish t;
        t.eIs = RestoreFinish::Is::NotNow;
        t.nError = nError;
        return t;
    };
    if (!tLock.IsHeld()) {
        return NotNow(tLock.Error());
    }
    const std::string sStage = tLock.Dir() + kRestoreSuffix;
    Fd tStage(open(sStage.c_str(), O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC));
    if (!tStage.Ok()) {
        return errno == ENOENT || errno == ENOTDIR || errno == ELOOP ? RestoreFinish() : NotNow(errno);
    }
    std::string sText;
    struct stat tStat;
    const bool bList = ReadRegular(tStage.Get(), kRestoreList, kMaxBackup, &sText, &tStat);
    if (!bList && errno != ENOENT) {
        return NotNow(errno);
    }
    RestoreList tList;
    if (bList) {
        const int nError = ParseRestoreList(sText, &tList);
        if (nError != 0) {
            return NotNow(nError);
        }
    }
    // With a list it counts from here on, without one it never does: a power loss must not change that afterwards.
    if (!SyncFolderSafely(tStage.Get()) || (bList && !SyncParentOf(sStage))) {
        return NotNow(errno);
    }
    if (bList && (!WorkOff(tList, tLock, tStage.Get()) || !Remove(tStage.Get(), kRestoreList) || !SyncFolderSafely(tStage.Get()))) {
        return NotNow(errno);
    }
    RemoveStaging(tStage.Get(), sStage);
    RestoreFinish t;
    t.eIs = bList ? RestoreFinish::Is::Finished : RestoreFinish::Is::Nothing;
    return t;
}

RestoreResult RestoreBackup(const OpenSaves& tSaves, const std::string& sBackupDir, const Backup& tBackup) {
    if (!tSaves.IsWhole() || !tSaves.Lock()) {
        return RestoreResult::Failed;
    }
    const std::string& sSaveDir = tSaves.Lock()->Dir();
    const std::string sStage = sSaveDir + kRestoreSuffix;
    std::string sKept;                 // the folder with the present files
    std::vector<std::string> asKept;   // in it
    const auto Undo = [&](int nError) {
        Fd tStage(open(sStage.c_str(), O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC));
        if (tStage.Ok()) {
            RemoveStaging(tStage.Get(), sStage);
        }
        Fd tKept(sKept.empty() ? -1 : OpenFolder(sKept));
        if (tKept.Ok()) {
            for (const std::string& s : asKept) {
                (void)Remove(tKept.Get(), s);
            }
            (void)rmdir(sKept.c_str());
        }
        return nError == ENOSPC || nError == EDQUOT ? RestoreResult::NoSpace : RestoreResult::Failed;
    };

    Fd tSave(OpenFolder(sSaveDir));
    std::vector<Entry> aHere;
    if (!tSave.Ok() || !ListEntries(tSave.Get(), &aHere)) {
        return Undo(errno);
    }
    RestoreList tList;
    tList.asNames = tBackup.asNames;
    if (!MayChange() || mkdir(sStage.c_str(), 0777) != 0) {
        return Undo(errno);
    }
    Fd tStage(open(sStage.c_str(), O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC));
    struct stat tSaveStat, tStageStat;
    if (!tStage.Ok() || fstat(tSave.Get(), &tSaveStat) != 0 || fstat(tStage.Get(), &tStageStat) != 0) {
        return Undo(errno);
    }
    if (tSaveStat.st_dev != tStageStat.st_dev) {
        return Undo(EXDEV);  // the moves would never work
    }
    for (const auto& tFile : tBackup.aFiles) {
        std::string sBack;
        struct stat tStat;
        if (!WriteNew(tStage.Get(), tFile.first, tFile.second) ||
            !ReadRegular(tStage.Get(), tFile.first, kMaxBackup, &sBack, &tStat)) {
            return Undo(errno);
        }
        if (sBack != tFile.second) {
            return Undo(EIO);
        }
        tList.asPut.push_back(tFile.first);
    }

    struct Old {
        std::string sFile;
        bool bGoes = false;
    };
    std::vector<Old> aOld;
    for (const Entry& t : aHere) {
        struct stat tStat;
        if (fstatat(tSave.Get(), t.sFile.c_str(), &tStat, AT_SYMLINK_NOFOLLOW) != 0) {
            return Undo(errno);
        }
        const bool bOurs = std::any_of(tBackup.asNames.begin(), tBackup.asNames.end(), [&](const std::string& s) { return SameText(s, t.sName); });
        const bool bOver = std::find(tList.asPut.begin(), tList.asPut.end(), t.sFile) != tList.asPut.end();
        if (S_ISREG(tStat.st_mode)) {
            aOld.push_back({t.sFile, bOurs && !bOver});
        } else if (bOurs) {
            return Undo(EINVAL);
        }
    }
    for (int i = 0; i < 2; i++) {
        struct stat tStat;
        if (fstatat(tSave.Get(), kStashFiles[i], &tStat, AT_SYMLINK_NOFOLLOW) == 0) {
            aOld.push_back({kStashFiles[i], tBackup.aeStash[i] == StashThen::None});
        } else if (errno != ENOENT) {
            return Undo(errno);
        }
    }
    if (!aOld.empty()) {
        sKept = MakeBackupFolder(sBackupDir, "Before restore");
        if (sKept.empty()) {
            return Undo(errno);
        }
        Fd tKept(OpenFolder(sKept));
        if (!tKept.Ok()) {
            return Undo(errno);
        }
        for (const Old& t : aOld) {
            std::string sHere, sThere;
            struct stat tStat;
            asKept.push_back(t.sFile);
            if (!CopyWithTime(tSave.Get(), tKept.Get(), t.sFile) || !ReadRegular(tSave.Get(), t.sFile, kMaxBackup, &sHere, &tStat) ||
                !ReadRegular(tKept.Get(), t.sFile, kMaxBackup, &sThere, &tStat)) {
                return Undo(errno);
            }
            if (sHere != sThere) {
                return Undo(EIO);
            }
            if (t.bGoes) {
                tList.aDelete.push_back({t.sFile, (uint32_t)sHere.size(), CrcOf(sHere)});
            }
        }
        if (!SyncFolderSafely(tKept.Get()) || !SyncParentOf(sKept) || !SyncParentOf(sBackupDir)) {
            return Undo(errno);
        }
    }

    if (!WriteNew(tStage.Get(), kNewRestoreList, RestoreListText(tList)) || !SyncFolderSafely(tStage.Get()) ||
        !Rename(tStage.Get(), kNewRestoreList, kRestoreList)) {
        return Undo(errno);
    }
    return FinishRestore(*tSaves.Lock()).eIs == RestoreFinish::Is::Finished ? RestoreResult::Done : RestoreResult::Later;
}

}  // namespace PhoneSetup

#endif  // !defined(_WIN32)
