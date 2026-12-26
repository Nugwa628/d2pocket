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
#include <iterator>
#include <mutex>
#include <set>
#include <utility>

namespace PhoneSetup {

// For the test: asked before each change on the disk; an errno other than 0 makes that change fail.
int (*g_pfnSaveFault)() = nullptr;

static ListOtherAsides g_pfnOtherAsides = nullptr;
void SetOtherAsides(ListOtherAsides pfnList) { g_pfnOtherAsides = pfnList; }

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

bool FileIsSafe(int nType, const std::string& s, const SaveLimits& tLimits) {
    return nType == kKey ? KeysAreSafe(s) : nType == kMap ? MapListIsSafe(s) : nType == kD2s || MapIsSafe(s, tLimits);
}

bool CharacterIsSafe(const std::string& sName, const ByType& apFiles, const SaveLimits& tLimits, SaveHeader* ptHeader) {
    int64_t nTotal = 0;
    for (int i = 0; i < kTypeCount; i++) {
        if (!apFiles[i]) {
            continue;
        }
        const std::string& s = *apFiles[i];
        nTotal += (int64_t)s.size();
        if (!FileIsSafe(i, s, tLimits)) {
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
    if (n < 0) {
        return -1;
    }
    const int nError = fstat(n, ptStat) != 0 ? errno : S_ISREG(ptStat->st_mode) ? 0 : EINVAL;
    if (nError != 0) {
        close(n);
        errno = nError;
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

// Whether the phone lets nobody read it, which no other try changes.
bool IsRefused(int nDir, const std::string& sFile) {
    struct stat tStat;
    Fd tFile(OpenRegular(nDir, sFile, &tStat));
    return !tFile.Ok() && (errno == EACCES || errno == EPERM);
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
        const int nError = errno;
        if (nOwn >= 0) {
            close(nOwn);
        }
        errno = nError;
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
    const int nError = errno;
    closedir(pDir);
    std::sort(paEntries->begin(), paEntries->end(), [](const Entry& a, const Entry& b) {
        int n = strcasecmp(a.sName.c_str(), b.sName.c_str());
        n = n != 0 ? n : a.sName.compare(b.sName);
        return n != 0 ? n < 0 : a.nType != b.nType ? a.nType < b.nType : a.sFile < b.sFile;
    });
    errno = nError;
    return nError == 0;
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

std::vector<Character> ListCharacters(const std::string& sSaveDir, const SaveLimits& tLimits, bool* pbRead) {
    std::vector<Character> aCharacters;
    Fd tDir(OpenFolder(sSaveDir));
    std::vector<Entry> aEntries;
    const bool bRead = tDir.Ok() ? ListEntries(tDir.Get(), &aEntries) : errno == ENOENT;
    if (pbRead) {
        *pbRead = bRead;
    }
    if (!bRead) {
        return aCharacters;
    }
    for (const Entry& tEntry : aEntries) {
        std::string sData;
        struct stat tStat;
        SaveHeader tHeader;
        if (tEntry.nType != kD2s) {
            continue;
        }
        if (!ReadRegular(tDir.Get(), tEntry.sFile, D2_SAVE_FILE_MAX, &sData, &tStat)) {
            // Too large, or no file, or gone meanwhile: that is an answer.
            if (pbRead && errno != EFBIG && errno != EINVAL && errno != ELOOP && errno != ENOENT && errno != EACCES) {
                *pbRead = false;
            }
            continue;
        }
        if (!ReadSaveHeader(sData, tEntry.sName, tLimits, &tHeader)) {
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
                const std::string& sOnly, std::vector<std::string>* pasTwice, time_t nAsOf) {
    psZip->clear();
    if (pasTwice) {
        pasTwice->clear();
    }
    std::vector<Entry> aEntries;
    Fd tDir(OpenFolder(sSaveDir));
    // The game makes the folder at its first start: before that there are no characters.
    if (!tDir.Ok() ? errno != ENOENT : !ListEntries(tDir.Get(), &aEntries)) {
        return false;
    }
    // By the .d2s: "Bram" and "BRAM" are two characters, but a zip holds one of a name. All of them for one name.
    std::vector<std::string> asNames, asOthers;
    for (const Entry& t : aEntries) {
        if (t.nType == kD2s && (sOnly.empty() || SameText(t.sName, sOnly))) {
            asNames.push_back(t.sName);
        }
    }
    if (sOnly.empty()) {
        for (size_t i = 1; i < asNames.size(); i++) {
            if (SameText(asNames[i - 1], asNames[i])) {
                if (pasTwice) {
                    *pasTwice = {asNames[i - 1], asNames[i]};
                }
                return false;
            }
        }
    } else if (std::find(asNames.begin(), asNames.end(), sOnly) != asNames.end()) {
        asOthers = asNames;
        asOthers.erase(std::find(asOthers.begin(), asOthers.end(), sOnly));
        asNames = {sOnly};
    }
    // A small file that is there under two spellings: the character's own, else the first one.
    const auto IsLeft = [&](const Entry& t) {
        const bool bOwn = std::find(asNames.begin(), asNames.end(), t.sName) != asNames.end();
        if (std::find(asOthers.begin(), asOthers.end(), t.sName) != asOthers.end()) {
            return true;
        }
        return !bOwn && std::any_of(aEntries.begin(), aEntries.end(), [&](const Entry& tOther) {
            return tOther.nType == t.nType && tOther.sFile != t.sFile && SameText(tOther.sName, t.sName) &&
                   (std::find(asNames.begin(), asNames.end(), tOther.sName) != asNames.end() || tOther.sFile < t.sFile);
        });
    };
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
        if (!S_ISREG(tStat.st_mode) || (!sOnly.empty() && !SameText(tEntry.sName, sOnly)) || IsLeft(tEntry)) {
            continue;
        }
        std::string sData;
        const int64_t nRoom = RoomFor(tEntry.sFile);
        if (nRoom < 0 || !ReadRegular(tDir.Get(), tEntry.sFile, nRoom, &sData, &tStat)) {
            return false;
        }
        Add(tEntry.sFile, sData, nAsOf ? nAsOf : tStat.st_mtime);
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
            Add(sFile, sData, nAsOf ? nAsOf : tStat.st_mtime);
        }
        sStashes += std::string("\n") + kStashKeys[i] + (bThere ? "=file" : "=none");
    }
    if (ptLabel) {
        const std::string sText = "App=" + ptLabel->sApp + "\nGame=" + ptLabel->sGame + "\nPatchSha=" + ptLabel->sPatchSha +
                                  "\nId=" + ptLabel->sId + sStashes + "\nCharacters=" + std::to_string(nCharacters) + "\n" + sFiles;
        if (RoomFor(kBackupLabelFile) < (int64_t)sText.size()) {
            return false;
        }
        Add(kBackupLabelFile, sText, nAsOf ? nAsOf : time(nullptr));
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

namespace {

// *pb: whether the character sHere of Save is one of as. Another spelling is the same one, but not where the file system has both as
// two files (as StashFile has it). False with errno when that can't be told.
bool IsOneOf(int nDir, const std::vector<std::string>& as, const std::string& sHere, bool* pb) {
    *pb = std::find(as.begin(), as.end(), sHere) != as.end();
    for (size_t i = 0; i < as.size() && !*pb; i++) {
        if (SameText(as[i], sHere)) {
            struct stat tA, tB;
            const bool bA = fstatat(nDir, (as[i] + ".d2s").c_str(), &tA, AT_SYMLINK_NOFOLLOW) == 0;
            if (!bA && errno != ENOENT) {
                return false;
            }
            const bool bB = fstatat(nDir, (sHere + ".d2s").c_str(), &tB, AT_SYMLINK_NOFOLLOW) == 0;
            if (!bB && errno != ENOENT) {
                return false;
            }
            *pb = !bA || !bB || (tA.st_ino == tB.st_ino && tA.st_dev == tB.st_dev);
        }
    }
    return true;
}

// See SeveralHere. aHere: all of Save.
std::vector<std::string> Several(const std::vector<Entry>& aHere, const std::string& sName) {
    std::vector<std::string> as = {sName};
    for (const Entry& t : aHere) {
        if (t.nType == kD2s && SameText(t.sName, sName)) {
            if (t.sName == sName) {
                return {};
            }
            as.push_back(t.sName);
        }
    }
    return as.size() > 2 ? as : std::vector<std::string>();
}

}  // namespace

std::vector<std::string> SeveralHere(const std::string& sSaveDir, const std::string& sName) {
    Fd tDir(OpenFolder(sSaveDir));
    std::vector<Entry> aHere;
    return tDir.Ok() && ListEntries(tDir.Get(), &aHere) ? Several(aHere, sName) : std::vector<std::string>();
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
    std::vector<Entry> aHere;
    aHere.swap(aOld);
    for (const Entry& t : aHere) {
        bool bSame;
        if (!IsOneOf(tDir.Get(), {sName}, t.sName, &bSame)) {
            return ResultOf(errno);
        }
        if (bSame) {
            aOld.push_back(t);
        }
    }
    if (!aOld.empty() && !bReplace) {
        return ImportResult::Exists;
    }
    if (!Several(aHere, sName).empty()) {
        return ImportResult::Failed;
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
            if (tOld.nType == i && i != kD2s) {
                Swap(tOld.sFile, tOld.sFile + kOldSuffix);
            }
        }
        if (apNew[i] && i != kD2s) {
            Swap(sFinal + kNewSuffix, sFinal);
        }
    }
    // The new .d2s replaces the old one in a single step, or comes before that goes, so that a whole one is always there.
    const std::string sFinal = sName + "." + kTypes[kD2s];
    const auto itOther = std::find_if(aOld.begin(), aOld.end(), [&](const Entry& t) { return t.nType == kD2s && t.sFile != sFinal; });
    const bool bExact = std::any_of(aOld.begin(), aOld.end(), [&](const Entry& t) { return t.sFile == sFinal; });
    struct stat tThere;
    const auto nD2s = std::count_if(aOld.begin(), aOld.end(), [](const Entry& t) { return t.nType == kD2s; });
    const bool bAny = bDone && itOther != aOld.end() && !bExact &&
                      (fstatat(tDir.Get(), sFinal.c_str(), &tThere, AT_SYMLINK_NOFOLLOW) == 0 || (errno == ENOENT && nD2s == 1));
    if (bAny) {
        // In one step, so that there are never two of them.
        Swap(sFinal + kNewSuffix, itOther->sFile);
        if (bDone) {
            // Where this does nothing the character keeps the old file name, which the setup and the game take as well.
            (void)Rename(tDir.Get(), itOther->sFile, sFinal);
        }
    } else {
        bDone = bDone && (itOther == aOld.end() || bExact || errno == ENOENT);
        Swap(sFinal + kNewSuffix, sFinal);
        for (const Entry& tOld : aOld) {
            if (tOld.nType == kD2s && tOld.sFile != sFinal) {
                Swap(tOld.sFile, tOld.sFile + kOldSuffix);
            }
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
// that was put aside (RestoreFinish::Is::SetAside) and not told yet. "Folder=<name>" for one that a file was kept in.
// "Playing=<whose>" since a Wi-Fi game began, and "Before=<file>" for each kept file of then. "Played=<whose>": there was a new one.
const char* const kKeptSuffix = " set aside";
const char* const kNewKeptSuffix = " set aside.new";

// Beside Save, on the same file system: a restore that is not finished. See FinishRestore.
const char* const kRestoreSuffix = " restore";
const char* const kRestoreList = "list";
const char* const kNewRestoreList = "list.new";
const char* const kRestoreMark = "D2Pocket restore";  // the first file in it: the folder is ours, and not one of the player's
const char* const kAsideStart = " restore aside ";
const char* const kOldStart = "old ";                 // before the name of a file of Save that is put away there
const char* const kKeptStart = "kept ";               // of one that somebody put into Save meanwhile

struct KeptList {
    std::vector<std::string> asNames;  // as KeptNote has them
    bool bWatch = false;
    std::vector<std::string> asHad;
    bool bRestore = false;
    std::string sPlaying;
    std::vector<std::string> asBefore;
    std::vector<std::string> asOther;  // OtherAside::sFile of those that are in asNames or were told, as long as they are there
};

// As StashFile::Lock has it, so that a Save folder has one note by whatever path it comes. "" where that can't be told.
std::string RealDir(const std::string& sSaveDir) {
    char* const sz = realpath(sSaveDir.c_str(), nullptr);
    const std::string s = sz ? sz : errno == ENOENT ? sSaveDir : "";
    free(sz);
    return s;
}

// False when it can't be read; no note is an empty one.
bool ReadKept(const std::string& sSaveDir, KeptList* pt) {
    KeptList& t = *pt;
    std::string sText;
    struct stat tStat;
    t = KeptList();
    if (sSaveDir.empty()) {
        return false;
    }
    if (!ReadRegular(AT_FDCWD, sSaveDir + kKeptSuffix, 1 << 20, &sText, &tStat)) {
        return errno == ENOENT;
    }
    (void)StashFile::FailsForGood(sSaveDir + kKeptSuffix, 0);
    for (size_t nAt = 0, nEnd; (nEnd = sText.find('\n', nAt)) != std::string::npos; nAt = nEnd + 1) {
        const std::string sLine = sText.substr(nAt, nEnd - nAt);
        if (sLine == "Watch") {
            t.bWatch = true;
        } else if (sLine == "Restore") {
            t.bRestore = true;
        } else if (sLine.compare(0, 4, "Had=") == 0) {
            t.asHad.push_back(sLine.substr(4));
        } else if (sLine.compare(0, 6, "Other=") == 0) {
            t.asOther.push_back(sLine.substr(6));
        } else if (sLine.compare(0, 7, "Before=") == 0) {
            t.asBefore.push_back(sLine.substr(7));
        } else if (sLine.compare(0, 8, "Playing=") == 0 && IsCharacterName(sLine.substr(8))) {
            t.sPlaying = sLine.substr(8);
        } else if (sLine.compare(0, 7, "Played=") == 0 && IsCharacterName(sLine.substr(7))) {
            t.asNames.push_back("+" + sLine.substr(7));
        } else if (sLine.compare(0, 5, "Name=") == 0 && (sLine.size() == 5 || IsCharacterName(sLine.substr(5)))) {
            t.asNames.push_back(sLine.substr(5));
        } else if (sLine.compare(0, 7, "Folder=") == 0 && IsKeptFolder(sLine.substr(7))) {
            t.asNames.push_back(sLine.substr(7));
        }
    }
    return true;
}

bool WriteKept(const std::string& sSaveDir, const KeptList& t) {
    const std::string sPath = sSaveDir + kKeptSuffix, sNew = sSaveDir + kNewKeptSuffix;
    if (t.asNames.empty() && !t.bWatch && !t.bRestore && t.asOther.empty() && t.sPlaying.empty()) {
        return MayChange() && (unlink(sPath.c_str()) == 0 || errno == ENOENT);
    }
    std::string sText = std::string(t.bRestore ? "Restore\n" : "") + (t.bWatch ? "Watch\n" : "");
    for (const std::string& s : t.asHad) {
        sText += "Had=" + s + "\n";
    }
    for (const std::string& s : t.asOther) {
        sText += "Other=" + s + "\n";
    }
    if (!t.sPlaying.empty()) {
        sText += "Playing=" + t.sPlaying + "\n";
    }
    for (const std::string& s : t.asBefore) {
        sText += "Before=" + s + "\n";
    }
    for (const std::string& s : t.asNames) {
        sText += (IsKeptInPlay(s) ? "Played=" + s.substr(1) : (IsKeptFolder(s) ? "Folder=" : "Name=") + s) + "\n";
    }
    (void)unlink(sNew.c_str());
    if (WriteNew(AT_FDCWD, sNew, sText) && Rename(AT_FDCWD, sNew, sPath)) {
        return true;
    }
    const int nError = errno;
    (void)unlink(sNew.c_str());
    errno = nError;
    return false;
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

bool StartsWith(const std::string& s, const char* szStart) { return s.compare(0, strlen(szStart), szStart) == 0; }

// What StashFile set aside or copied in the Save folder.
std::vector<std::string> KeptFiles(const std::vector<std::string>& asFiles) {
    std::vector<std::string> as;
    std::copy_if(asFiles.begin(), asFiles.end(), std::back_inserter(as),
                 [](const std::string& s) { return StartsWith(s, "SharedStash-Aside-") || StartsWith(s, "SharedStash-Changed-"); });
    std::sort(as.begin(), as.end());
    return as;
}
void AddOnce(std::vector<std::string>* pas, const std::string& s) {
    if (std::find(pas->begin(), pas->end(), s) == pas->end()) {
        pas->push_back(s);
    }
}

std::mutex g_tPlayingLock;  // nothing else is taken while it is held
std::multiset<std::string> g_asPlaying;  // the folders of the PlayWatches
bool IsPlaying(const std::string& sDir) {
    const std::lock_guard<std::mutex> tGuard(g_tPlayingLock);
    return g_asPlaying.count(sDir) != 0;
}

}  // namespace

PlayWatch::PlayWatch(const std::string& sSaveDir, const std::string& sName) : m_sDir(RealDir(sSaveDir)), m_sName(sName) {
    const std::lock_guard<std::recursive_mutex> tGuard(g_tSaves);
    std::vector<std::string> asFiles;
    Fd tDir(OpenFolder(m_sDir));
    KeptList t;
    bool bOk = tDir.Ok() && FileNames(tDir.Get(), &asFiles) && ReadKept(m_sDir, &t);
    if (bOk) {
        t.sPlaying = sName;
        t.asBefore = KeptFiles(asFiles);
        bOk = WriteKept(m_sDir, t);
    }
    m_nError = bOk ? 0 : errno ? errno : EIO;
    const std::lock_guard<std::mutex> tPlaying(g_tPlayingLock);
    g_asPlaying.insert(m_sDir);
}
PlayWatch::~PlayWatch() {
    const std::lock_guard<std::mutex> tGuard(g_tPlayingLock);
    const auto it = g_asPlaying.find(m_sDir);
    if (it != g_asPlaying.end()) {
        g_asPlaying.erase(it);
    }
}
int PlayWatch::Note() const {
    const std::lock_guard<std::recursive_mutex> tGuard(g_tSaves);
    KeptList t;
    if (!ReadKept(m_sDir, &t)) {
        return errno ? errno : EIO;
    }
    AddOnce(&t.asNames, "+" + m_sName);
    return WriteKept(m_sDir, t) ? 0 : errno ? errno : EIO;
}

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
    const std::string& sDir = m_ptLock->Dir();
    std::vector<std::string> asFiles, asAside;
    std::array<bool, 2> abPending = {{false, false}};
    Fd tDir(OpenFolder(sDir));
    if (!tDir.Ok() || !FileNames(tDir.Get(), &asFiles)) {
        m_nError = errno;
        m_abWhole = {{false, false}};
        return;
    }
    for (const std::string& s : asFiles) {
        if (StartsWith(s, "SharedStash-Aside-")) {
            asAside.push_back(s);
        }
        abPending[0] = abPending[0] || StartsWith(s, "SharedStash-Pending-Softcore");
        abPending[1] = abPending[1] || StartsWith(s, "SharedStash-Pending-Hardcore");
    }
    // Without the note a save that is set aside would not be told, so it has to be there first.
    const bool bPending = abPending[0] || abPending[1];
    KeptList tKept;
    bool bNote = ReadKept(sDir, &tKept);
    const bool bPlayed = bNote && !tKept.sPlaying.empty(), bStillPlaying = bPlayed && IsPlaying(sDir);
    bool bPlayNote = bPlayed && !bStillPlaying;
    if (bPlayed) {
        std::vector<std::string> asNow = KeptFiles(asFiles);
        if (!std::includes(tKept.asBefore.begin(), tKept.asBefore.end(), asNow.begin(), asNow.end())) {
            AddOnce(&tKept.asNames, "+" + tKept.sPlaying);
            tKept.asBefore = std::move(asNow);
            bPlayNote = true;
        }
    }
    const bool bWatch = bNote && (tKept.bWatch || bPending);
    if (bWatch) {
        if (tKept.bWatch) {
            for (const std::string& s : asAside) {
                if (std::find(tKept.asHad.begin(), tKept.asHad.end(), s) == tKept.asHad.end()) {
                    tKept.asNames.push_back("");
                }
            }
        }
        tKept.bWatch = true;
        tKept.asHad = asAside;
        bNote = WriteKept(sDir, tKept);
    }
    const int nNoteError = errno;
    for (int i = 0; i < 2; i++) {
        if (!bNote && abPending[i]) {
            m_abWhole[i] = false;
            m_nError = nNoteError;
            continue;
        }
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
    bool bOther = false;
    std::vector<OtherAside> aOther;
    if (bNote && g_pfnOtherAsides && g_pfnOtherAsides(sDir, tKept.asOther, &aOther)) {
        std::vector<std::string> asNow;
        for (const OtherAside& t : aOther) {
            asNow.push_back(t.sFile);
            if (std::find(tKept.asOther.begin(), tKept.asOther.end(), t.sFile) == tKept.asOther.end()) {
                tKept.asNames.push_back(IsCharacterName(t.sName) ? t.sName : "");
            }
        }
        bOther = asNow != tKept.asOther;
        tKept.asOther = std::move(asNow);
    }
    if (bPlayed && !bStillPlaying) {
        tKept.sPlaying.clear();
        tKept.asBefore.clear();
    } else if (asFiles.clear(); bPlayed && bWatch && FileNames(tDir.Get(), &asFiles)) {
        tKept.asBefore = KeptFiles(asFiles);  // what Recover set aside just now is told by itself
    }
    if (bNote && (bWatch || bOther || bPlayNote)) {
        tKept.bWatch = false;
        tKept.asHad.clear();
        (void)WriteKept(sDir, tKept);  // else the next one finds the aside file, and tells it without the name
    }
}

bool IsKeptInPlay(const std::string& sName) { return !sName.empty() && sName[0] == '+' && IsCharacterName(sName.substr(1)); }
bool IsKeptFolder(const std::string& sName) {
    return sName.find(kAsideStart) != std::string::npos && sName.find('/') == std::string::npos;
}

bool KeptSaves(const std::string& sSaveDir, KeptNote* ptNote) {
    const std::lock_guard<std::recursive_mutex> tGuard(g_tSaves);
    KeptList t;
    if (!ReadKept(RealDir(sSaveDir), &t)) {
        return false;
    }
    ptNote->asNames = t.asNames;
    ptNote->bRestore = t.bRestore;
    return true;
}

bool ForgetKeptSaves(const std::string& sSaveDir, const KeptNote& tTold) {
    const std::lock_guard<std::recursive_mutex> tGuard(g_tSaves);
    const std::string sDir = RealDir(sSaveDir);
    KeptList t;
    if (!ReadKept(sDir, &t)) {
        return false;
    }
    for (const std::string& s : tTold.asNames) {
        const auto it = std::find(t.asNames.begin(), t.asNames.end(), s);
        if (it != t.asNames.end()) {
            t.asNames.erase(it);
        }
    }
    t.bRestore = t.bRestore && !tTold.bRestore;
    return WriteKept(sDir, t);
}

std::vector<std::string> KeptSaves(const std::string& sSaveDir) {
    KeptNote t;
    (void)KeptSaves(sSaveDir, &t);
    return t.asNames;
}

bool ForgetKeptSaves(const std::string& sSaveDir) {
    KeptNote t;
    if (!KeptSaves(sSaveDir, &t)) {
        return false;
    }
    t.bRestore = false;
    return ForgetKeptSaves(sSaveDir, t);
}

const char* const kRestoreSetAside = "A restore could not be finished and was taken back. Look at your characters and shared stash, "
                                     "or restore the backup again.";

bool ForgetSetAside(const StashFile::Lock& tLock) {
    const std::lock_guard<std::recursive_mutex> tGuard(g_tSaves);
    KeptList t;
    if (!ReadKept(tLock.Dir(), &t)) {
        return false;
    }
    if (!t.bRestore) {
        return true;
    }
    t.bRestore = false;
    return WriteKept(tLock.Dir(), t);
}

bool HasStash(const std::string& sSaveDir) {
    struct stat tStat;
    return std::any_of(std::begin(kStashFiles), std::end(kStashFiles),
                       [&](const char* sz) {
        return lstat((sSaveDir + "/" + sz).c_str(), &tStat) == 0 || (errno != ENOENT && errno != ENOTDIR);
    });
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

bool SmallFileIsSafe(const std::string& sType, const std::string& sData, const SaveLimits& tLimits) {
    const int nType = (int)(std::find(std::begin(kTypes), std::end(kTypes), sType) - std::begin(kTypes));
    return nType != kD2s && nType < kTypeCount && FileIsSafe(nType, sData, tLimits);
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

bool LookBeside(const std::string& sSaveDir, const Backup& tBackup, Beside* ptBeside) {
    Beside t;
    *ptBeside = t;
    Fd tDir(OpenFolder(sSaveDir));
    if (!tDir.Ok()) {
        return errno == ENOENT;
    }
    std::vector<Entry> aEntries;
    if (!ListEntries(tDir.Get(), &aEntries)) {
        return false;
    }
    for (size_t i = 0; i < tBackup.asNames.size() && t.asSeveral.empty(); i++) {
        t.asSeveral = Several(aEntries, tBackup.asNames[i]);
    }
    struct stat tStat;
    for (int i = 0; i < 2; i++) {
        t.abStash[i] = fstatat(tDir.Get(), kStashFiles[i], &tStat, AT_SYMLINK_NOFOLLOW) == 0;
        if (!t.abStash[i] && errno != ENOENT) {
            return false;
        }
        t.abNoAccess[i] = t.abStash[i] && IsRefused(tDir.Get(), kStashFiles[i]);
    }
    const auto Changes = [&](int nKind) {
        return tBackup.aeStash[nKind] == StashThen::File || (tBackup.aeStash[nKind] == StashThen::None && t.abStash[nKind]);
    };
    for (const Entry& tEntry : aEntries) {
        if (tEntry.nType != kD2s) {
            continue;
        }
        bool bReplaced, bLeftOut;
        if (!IsOneOf(tDir.Get(), tBackup.asNames, tEntry.sName, &bReplaced) ||
            !IsOneOf(tDir.Get(), tBackup.asLeftOut, tEntry.sName, &bLeftOut)) {
            return false;
        }
        if (bReplaced) {
            continue;
        }
        // Only the kind counts here, which is at one place since 1.09's saves and at another before.
        std::string sData;
        const bool bRead = ReadRegular(tDir.Get(), tEntry.sFile, D2_SAVE_FILE_MAX, &sData, &tStat) && sData.size() >= 0x28;
        const int nKind = !bRead ? -1 : (U32(sData, U32(sData, 4) >= 0x5C ? 0x24 : 0x18) & 4) != 0;
        if (nKind < 0 ? !Changes(0) && !Changes(1) : !Changes(nKind)) {
            continue;
        }
        (bLeftOut ? t.asLeftOut : t.asNewer).push_back(tEntry.sName);
    }
    *ptBeside = t;
    return true;
}

// ---- restoring it ----
//
// "Save restore", beside Save: our mark, the new files, and "list", which makes them count. Without a list the folder is a leftover;
// without the mark too it is not ours, and nobody touches it. While the list is worked off, what the new files replace is put away
// in there as "old <file>". So all of it can be taken back by renaming when a new file is gone or damaged, and at any point of that
// the list can still be gone through in either direction. The old files go last, with the folder.
//   Version=1
//   Aside=<file>                    a stash that nobody can read: gets another name in Save, before its Put
//   Delete=<file> <SHA-256>         goes from Save, if it is still that
//   Put=<file> <SHA-256>            moves from here into Save, over an old one
//   New=<file>                      a Put of which there was no old one
//   Old=<file> <SHA-256>            the old one of a Put
//   Name=<character>                its .d2s is a known one now (StashFile::Seen)
//   Sum=<CRC-32 of all lines before>
// Somebody can put another file into Save while the restore waits. One whose place is needed, and that is none of these, becomes
// "kept <date> <file>" in here, and the folder gets another name at the end instead of going.
// No CRC for a file: a stash ends with its own, so all of one size have the same.
// The first line and the last are these in every version, so that an older app knows a newer list from a damaged one.

namespace {

std::string HashOf(const std::string& sData) {
    Sha256Sum tSum;
    tSum.Add(sData.data(), sData.size());
    std::string s;
    for (const uint8_t n : tSum.End()) {
        char sz[4];
        snprintf(sz, sizeof(sz), "%02x", n);
        s += sz;
    }
    return s;
}

struct RestoreList {
    struct File {
        std::string sFile;
        std::string sHash;
        bool Is(const std::string& s) const { return HashOf(s) == sHash; }
    };
    std::vector<std::string> asAside;
    std::vector<File> aDelete;
    std::vector<File> aPut;
    std::vector<std::string> asNew;
    std::vector<File> aOld;
    std::vector<std::string> asNames;
};

std::string Hex(uint32_t n) {
    char sz[16];
    snprintf(sz, sizeof(sz), "%08x", n);
    return sz;
}

std::string RestoreListText(const RestoreList& t) {
    std::string s = "Version=1\n";
    const auto Add = [&](const char* szKey, const RestoreList::File& tFile) {
        s += szKey + tFile.sFile + " " + tFile.sHash + "\n";
    };
    for (const std::string& sFile : t.asAside) {
        s += "Aside=" + sFile + "\n";
    }
    for (const auto& tFile : t.aDelete) {
        Add("Delete=", tFile);
    }
    for (const auto& tFile : t.aPut) {
        Add("Put=", tFile);
    }
    for (const std::string& sFile : t.asNew) {
        s += "New=" + sFile + "\n";
    }
    for (const auto& tFile : t.aOld) {
        Add("Old=", tFile);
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
        } else if (sKey == "Aside" && (sValue == kStashFiles[0] || sValue == kStashFiles[1])) {
            pt->asAside.push_back(sValue);
        } else if (sKey == "New" && IsSaveFile(sValue)) {
            pt->asNew.push_back(sValue);
        } else if (sKey == "Name" && IsCharacterName(sValue)) {
            pt->asNames.push_back(sValue);
        } else if (sKey == "Delete" || sKey == "Put" || sKey == "Old") {
            RestoreList::File t;
            const size_t nSpace = sValue.find(' ');
            t.sFile = sValue.substr(0, nSpace);
            t.sHash = nSpace == std::string::npos ? "" : sValue.substr(nSpace + 1);
            if (!IsSaveFile(t.sFile) || t.sHash.size() != 64 || t.sHash.find_first_not_of("0123456789abcdef") != std::string::npos) {
                return EBADMSG;
            }
            (sKey == "Put" ? pt->aPut : sKey == "Old" ? pt->aOld : pt->aDelete).push_back(t);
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

// The file of Save that "old <file>" was; "" for another name.
std::string OldFile(const std::string& s) {
    const std::string sFile = s.compare(0, strlen(kOldStart), kOldStart) == 0 ? s.substr(strlen(kOldStart)) : "";
    return IsSaveFile(sFile) ? sFile : "";
}

// 1: it is there. 0: it is not. -1: can't be told.
int IsThere(int nDir, const std::string& sFile) {
    struct stat tStat;
    return fstatat(nDir, sFile.c_str(), &tStat, AT_SYMLINK_NOFOLLOW) == 0 ? 1 : errno == ENOENT ? 0 : -1;
}

// "<start><date><end>", with a number where that is taken. "" with errno.
std::string FreeName(int nDir, const std::string& sStart, const std::string& sEnd) {
    const time_t nNow = time(nullptr);
    struct tm tNow = {};
    localtime_r(&nNow, &tNow);
    char szTime[32];
    strftime(szTime, sizeof(szTime), "%Y%m%d-%H%M%S", &tNow);
    for (int i = 1; i < 1000; i++) {
        const std::string s = sStart + szTime + (i > 1 ? "-" + std::to_string(i) : "") + sEnd;
        const int nThere = IsThere(nDir, s);
        if (nThere <= 0) {
            return nThere == 0 ? s : "";
        }
    }
    errno = EEXIST;
    return "";
}

// The note, before a folder gets another name. One that can never be read stays as it is, and *pbNever says so: then nothing can be
// noted, and that must not hold up every restore. False with errno: not now.
bool ReadKeptOrNever(const std::string& sSaveDir, KeptList* pt, bool* pbNever) {
    const bool bRead = ReadKept(sSaveDir, pt);
    const int nError = bRead ? 0 : errno;
    *pbNever = StashFile::FailsForGood(sSaveDir + kKeptSuffix, nError);
    errno = nError;
    return bRead || *pbNever;
}

// Another name for "Save restore". *pbNoted: it was noted before, and then cut off, so that name is still free. "" with errno.
std::string AsideName(const std::string& sSaveDir, const KeptList& tKept, bool* pbNoted) {
    const std::string sBeside = sSaveDir.substr(0, sSaveDir.rfind('/') + 1);
    const auto it = std::find_if(tKept.asNames.begin(), tKept.asNames.end(),
                                 [&](const std::string& s) { return IsKeptFolder(s) && IsThere(AT_FDCWD, sBeside + s) == 0; });
    *pbNoted = it != tKept.asNames.end();
    return *pbNoted ? sBeside + *it : FreeName(AT_FDCWD, sSaveDir + kAsideStart, "");
}

// "Save restore" with a file that was in the way gets another name, once it is noted that this has to be told. False: it stays.
bool NameKeptFolder(const std::string& sSaveDir) {
    const size_t nName = sSaveDir.rfind('/') + 1;
    KeptList tKept;
    bool bNever, bNoted;
    if (!ReadKeptOrNever(sSaveDir, &tKept, &bNever)) {
        return false;
    }
    const std::string sAside = AsideName(sSaveDir, tKept, &bNoted);
    bNoted = bNoted || bNever;
    if (sAside.empty()) {
        return false;
    }
    if (!bNoted) {
        tKept.asNames.push_back(sAside.substr(nName));
        if (!WriteKept(sSaveDir, tKept)) {
            return false;
        }
    }
    if (SyncParentOf(sSaveDir) && Rename(AT_FDCWD, sSaveDir + kRestoreSuffix, sAside)) {
        (void)SyncParentOf(sSaveDir);
        return true;
    }
    if (!bNoted) {
        tKept.asNames.pop_back();
        (void)WriteKept(sSaveDir, tKept);  // else the next time takes that name
    }
    return false;
}

// Only of a folder that is ours, and once no list is in it, on the disk too. What stays, or can't be listed, is a leftover, for the
// next time. A file that we did not put there stays. With a "kept" one in it the folder gets another name.
void RemoveStaging(int nStage, const std::string& sSaveDir) {
    const std::string sStage = sSaveDir + kRestoreSuffix;
    std::vector<std::string> as;
    if (!FileNames(nStage, &as)) {
        return;
    }
    bool bAll = true, bKept = false;
    for (const std::string& s : as) {
        bKept = bKept || StartsWith(s, kKeptStart);
        if (IsSaveFile(s) || !OldFile(s).empty() || s == kNewRestoreList) {
            bAll = (Remove(nStage, s) || errno == ENOENT) && bAll;
        }
    }
    if (bAll && bKept) {
        bAll = NameKeptFolder(sSaveDir);
    }
    if (bAll && Remove(nStage, kRestoreMark) && MayChange()) {
        (void)rmdir(sStage.c_str());
    }
}

enum class Worked { Done, NotNow, Never };  // NotNow: errno says why. Never: what is missing can't come any more

// Whether every file that is to come is here, or was moved before. Nothing is changed until that is certain.
Worked CanFinish(const RestoreList& tList, int nSave, const std::string& sSave, int nStage) {
    const std::string sStage = sSave + kRestoreSuffix;
    for (const auto& t : tList.aPut) {
        std::string sData;
        struct stat tStat;
        const bool bStaged = ReadRegular(nStage, t.sFile, kMaxBackup, &sData, &tStat);
        const bool bGone = !bStaged && errno == ENOENT;
        if (!bStaged && !bGone) {
            const int nError = errno;
            const bool bNever = StashFile::FailsForGood(sStage + "/" + t.sFile, nError);
            errno = nError;
            return bNever ? Worked::Never : Worked::NotNow;
        }
        (void)StashFile::FailsForGood(sStage + "/" + t.sFile, 0);
        if (bGone && !ReadRegular(nSave, t.sFile, kMaxBackup, &sData, &tStat)) {
            const int nError = errno;
            const bool bNever = nError == ENOENT || StashFile::FailsForGood(sSave + "/" + t.sFile, nError);
            errno = nError;
            return bNever ? Worked::Never : Worked::NotNow;
        }
        if (bGone) {
            (void)StashFile::FailsForGood(sSave + "/" + t.sFile, 0);
        }
        if (!t.Is(sData)) {
            return Worked::Never;
        }
        if (fstatat(nSave, t.sFile.c_str(), &tStat, AT_SYMLINK_NOFOLLOW) != 0) {
            if (errno != ENOENT) {
                return Worked::NotNow;
            }
        } else if (S_ISDIR(tStat.st_mode)) {
            return Worked::Never;  // no file can take its place
        }
    }
    return Worked::Done;
}

bool Move(int nFrom, const std::string& sFrom, int nTo, const std::string& sTo) {
    return MayChange() && renameat(nFrom, sFrom.c_str(), nTo, sTo.c_str()) == 0;
}

// Out of Save, into "Save restore". True also when it is there already, or when there was none.
bool PutAway(int nSave, int nStage, const std::string& sFile) {
    const int nAway = IsThere(nStage, kOldStart + sFile), nHere = nAway == 0 ? IsThere(nSave, sFile) : 0;
    return nAway >= 0 && nHere >= 0 && (nHere == 0 || Move(nSave, sFile, nStage, kOldStart + sFile));
}

// A file of sDir (nDir), the place of sFile in Save or where that was put away: when it is neither the old one nor the new one of the
// list it becomes a "kept" one. False with errno when that failed, or can't be told now.
bool KeepOther(const RestoreList& tList, int nDir, const std::string& sDir, const std::string& sName, const std::string& sFile, int nStage) {
    std::string sData;
    struct stat tStat;
    const std::string sPath = sDir + "/" + sName;
    if (ReadRegular(nDir, sName, kMaxBackup, &sData, &tStat)) {
        (void)StashFile::FailsForGood(sPath, 0);
        for (const auto* pa : {&tList.aOld, &tList.aDelete, &tList.aPut}) {
            // In any spelling: the folder's own can be another one.
            if (std::any_of(pa->begin(), pa->end(), [&](const auto& t) { return SameText(t.sFile, sFile) && t.Is(sData); })) {
                return true;
            }
        }
    } else {
        const int nError = errno;
        if (nError == ENOENT) {
            return true;
        }
        const bool bRefused = nError == EINVAL || nError == ELOOP || nError == EFBIG || nError == EACCES || nError == EPERM;
        if (!bRefused && !StashFile::FailsForGood(sPath, nError)) {
            errno = nError;
            return false;
        }
    }
    const std::string sKept = FreeName(nStage, kKeptStart, " " + sFile);
    return !sKept.empty() && Move(nDir, sName, nStage, sKept);
}

// Deletes, moves and notes what the list says; each step may have been done before.
Worked WorkOff(const RestoreList& tList, const StashFile::Lock& tLock, int nStage) {
    Fd tSave(OpenFolder(tLock.Dir()));
    std::vector<std::string> asThere;
    if (!tSave.Ok() || !FileNames(tSave.Get(), &asThere)) {
        return Worked::NotNow;
    }
    const Worked eCan = CanFinish(tList, tSave.Get(), tLock.Dir(), nStage);
    if (eCan != Worked::Done) {
        return eCan;
    }
    for (const std::string& sFile : tList.asAside) {
        // Once its Put was moved, the one in Save is the new one.
        const bool bPut = std::any_of(tList.aPut.begin(), tList.aPut.end(), [&](const auto& t) { return t.sFile == sFile; });
        const int nStaged = bPut ? IsThere(nStage, sFile) : 1;
        if (nStaged < 0 || (nStaged > 0 && !PutAway(tSave.Get(), nStage, sFile))) {
            return Worked::NotNow;
        }
    }
    for (const auto& t : tList.aDelete) {
        // By the folder's own spelling: some file systems would find "Bram.d2s" for "BRAM.d2s".
        if (std::find(asThere.begin(), asThere.end(), t.sFile) == asThere.end()) {
            continue;
        }
        std::string sData;
        struct stat tStat;
        if (fstatat(tSave.Get(), t.sFile.c_str(), &tStat, AT_SYMLINK_NOFOLLOW) != 0) {
            if (errno == ENOENT) {
                continue;
            }
            return Worked::NotNow;
        }
        if (!S_ISREG(tStat.st_mode) || tStat.st_size > kMaxBackup) {
            continue;  // another one
        }
        if (!ReadRegular(tSave.Get(), t.sFile, kMaxBackup, &sData, &tStat) || (t.Is(sData) && !PutAway(tSave.Get(), nStage, t.sFile))) {
            return Worked::NotNow;
        }
    }
    for (const auto& t : tList.aPut) {
        const int nStaged = IsThere(nStage, t.sFile);  // not: moved before, as CanFinish saw
        // One that is still in Save after PutAway came when the old one was away.
        if (nStaged < 0 || (nStaged > 0 && (!PutAway(tSave.Get(), nStage, t.sFile) ||
                                            !KeepOther(tList, tSave.Get(), tLock.Dir(), t.sFile, t.sFile, nStage) ||
                                            !Move(nStage, t.sFile, tSave.Get(), t.sFile)))) {
            return Worked::NotNow;
        }
    }
    // From here on nothing is taken back: all the new files are in Save.
    for (const std::string& sFile : tList.asAside) {
        const int nAway = IsThere(nStage, kOldStart + sFile);
        const std::string sAside = nAway > 0 ? FreeName(tSave.Get(), "SharedStash-Unreadable-", ".d2pstash") : "";
        if (nAway < 0 || (nAway > 0 && (sAside.empty() || !Move(nStage, kOldStart + sFile, tSave.Get(), sAside)))) {
            return Worked::NotNow;
        }
    }
    std::vector<std::string> asStage;
    if (!FileNames(nStage, &asStage)) {
        return Worked::NotNow;
    }
    for (const std::string& s : asStage) {
        const std::string sFile = OldFile(s);
        if (!sFile.empty() && !KeepOther(tList, nStage, tLock.Dir() + kRestoreSuffix, s, sFile, nStage)) {
            return Worked::NotNow;
        }
    }
    // Without the list the old ones go, so the names have to be on the disk before that.
    return SyncFolderSafely(tSave.Get()) && SyncFolderSafely(nStage) && StashFile::Seen::MakeNew(tLock, tList.asNames) ? Worked::Done
                                                                                                                       : Worked::NotNow;
}

// The other way, for a list that can never be finished: the new files go back into "Save restore", then the old ones into Save. A
// file that somebody else put into Save since then stays, and the old one of that name with the rest. With an empty list, of one
// that nobody can read, only what is missing in Save comes back. False with errno: the next call goes on.
bool TakeBack(const RestoreList& tList, const StashFile::Lock& tLock, int nStage) {
    Fd tSave(OpenFolder(tLock.Dir()));
    std::vector<std::string> asStage;
    if (!tSave.Ok() || !FileNames(nStage, &asStage)) {
        return false;
    }
    for (const auto& t : tList.aPut) {
        const int nStaged = IsThere(nStage, t.sFile), nAway = IsThere(nStage, kOldStart + t.sFile), nHere = IsThere(tSave.Get(), t.sFile);
        if (nStaged < 0 || nAway < 0 || nHere < 0) {
            return false;
        }
        const bool bNew = std::find(tList.asNew.begin(), tList.asNew.end(), t.sFile) != tList.asNew.end();
        if (nStaged > 0 || nHere == 0 || (nAway == 0 && !bNew)) {
            continue;  // it was not moved
        }
        std::string sData;
        struct stat tStat;
        if (!ReadRegular(tSave.Get(), t.sFile, kMaxBackup, &sData, &tStat)) {
            const int nError = errno;
            if (nError == EINVAL || nError == ELOOP || nError == EFBIG) {
                continue;  // another one
            }
            if (!StashFile::FailsForGood(tLock.Dir() + "/" + t.sFile, nError)) {
                errno = nError;
                return false;
            }
        } else if (!t.Is(sData)) {
            continue;
        }
        if (!Move(tSave.Get(), t.sFile, nStage, t.sFile)) {
            return false;
        }
    }
    for (const std::string& s : asStage) {
        const std::string sFile = OldFile(s);
        const int nHere = sFile.empty() ? 1 : IsThere(tSave.Get(), sFile);
        if (nHere < 0 || (nHere == 0 && !Move(nStage, s, tSave.Get(), sFile))) {
            return false;
        }
    }
    return SyncFolderSafely(tSave.Get()) && SyncFolderSafely(nStage) && StashFile::Seen::MakeNew(tLock, tList.asNames);
}

// All of "Save restore", with the new files, gets another name, once it is noted that this has to be told. False with errno: nothing
// was changed.
bool PutStagingAside(const StashFile::Lock& tLock) {
    const std::string& sDir = tLock.Dir();
    KeptList tKept;
    bool bNever, bNamed;
    std::vector<std::string> as;
    Fd tStage(OpenFolder(sDir + kRestoreSuffix));
    if (!ReadKeptOrNever(sDir, &tKept, &bNever) || !tStage.Ok() || !FileNames(tStage.Get(), &as)) {
        return false;
    }
    const std::string sAside = AsideName(sDir, tKept, &bNamed);
    if (sAside.empty()) {
        return false;
    }
    // A file that was in the way is in there too, and is told with the folder's name.
    const KeptList tBefore = tKept;
    const bool bKept = std::any_of(as.begin(), as.end(), [](const std::string& s) { return StartsWith(s, kKeptStart); });
    const bool bNoted = bNever || (tKept.bRestore && (bNamed || !bKept));
    tKept.bRestore = true;
    if (bKept && !bNamed) {
        tKept.asNames.push_back(sAside.substr(sDir.rfind('/') + 1));
    }
    if (!bNoted && (!WriteKept(sDir, tKept) || !SyncParentOf(sDir))) {
        const int nError = errno;
        (void)WriteKept(sDir, tBefore);
        errno = nError;
        return false;
    }
    if (!Rename(AT_FDCWD, sDir + kRestoreSuffix, sAside)) {
        const int nError = errno;
        if (!bNoted) {
            (void)WriteKept(sDir, tBefore);  // else it is told twice
        }
        errno = nError;
        return false;
    }
    (void)SyncParentOf(sDir);  // lost again it is put aside again
    return true;
}

}  // namespace

RestoreFinish FinishRestore(const StashFile::Lock& tLock) {
    const auto Answer = [](RestoreFinish::Is eIs, int nError = 0) {
        RestoreFinish t;
        t.eIs = eIs;
        t.nError = nError;
        return t;
    };
    const auto NotNow = [&](int nError) { return Answer(RestoreFinish::Is::NotNow, nError ? nError : EIO); };
    if (!tLock.IsHeld()) {
        return NotNow(tLock.Error());
    }
    const std::lock_guard<std::recursive_mutex> tGuard(g_tSaves);
    const std::string sStage = tLock.Dir() + kRestoreSuffix;
    Fd tStage(open(sStage.c_str(), O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC));
    if (!tStage.Ok()) {
        return errno == ENOENT || errno == ENOTDIR || errno == ELOOP ? RestoreFinish() : NotNow(errno);
    }
    RestoreList tList;
    const auto Never = [&] {
        return TakeBack(tList, tLock, tStage.Get()) && PutStagingAside(tLock) ? Answer(RestoreFinish::Is::SetAside) : NotNow(errno);
    };
    const int nMark = IsThere(tStage.Get(), kRestoreMark);
    if (nMark < 0) {
        return NotNow(errno);
    }
    std::string sText;
    struct stat tStat;
    const std::string sListPath = sStage + "/" + kRestoreList;
    const bool bList = ReadRegular(tStage.Get(), kRestoreList, kMaxBackup, &sText, &tStat);
    const int nListError = bList || errno == ENOENT ? 0 : errno;
    if (nListError != 0 && nMark == 0) {
        return RestoreFinish();
    }
    const bool bNeverRead = StashFile::FailsForGood(sListPath, nListError);
    if (nListError != 0) {
        return bNeverRead ? Never() : NotNow(nListError);
    }
    if (bList) {
        const int nError = ParseRestoreList(sText, &tList);
        if (nError == EBADMSG) {
            tList = RestoreList();
            return nMark ? Never() : RestoreFinish();
        }
        if (nError != 0) {
            return NotNow(nError);
        }
    } else if (nMark == 0) {
        return RestoreFinish();
    }
    // With a list it counts from here on, without one it never does: a power loss must not change that afterwards.
    if (!SyncFolderSafely(tStage.Get()) || (bList && !SyncParentOf(sStage))) {
        return NotNow(errno);
    }
    if (bList) {
        const Worked eWorked = WorkOff(tList, tLock, tStage.Get());
        if (eWorked == Worked::Never) {
            return Never();
        }
        if (eWorked != Worked::Done || !Remove(tStage.Get(), kRestoreList) || !SyncFolderSafely(tStage.Get())) {
            return NotNow(errno);
        }
    }
    RemoveStaging(tStage.Get(), tLock.Dir());
    return Answer(bList ? RestoreFinish::Is::Finished : RestoreFinish::Is::Nothing);
}

RestoreResult RestoreBackup(const OpenSaves& tSaves, const std::string& sBackupDir, const Backup& tBackup) {
    if (!tSaves.IsWhole() || !tSaves.Lock()) {
        return RestoreResult::Failed;
    }
    const std::string& sSaveDir = tSaves.Lock()->Dir();
    const std::string sStage = sSaveDir + kRestoreSuffix;
    std::string sKept;                 // the folder with the present files
    std::vector<std::string> asKept;   // in it
    bool bStage = false;               // sStage is ours
    const auto Undo = [&](int nError) {
        Fd tStage(bStage ? open(sStage.c_str(), O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC) : -1);
        if (tStage.Ok()) {
            RemoveStaging(tStage.Get(), sSaveDir);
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
    if (std::any_of(tBackup.asNames.begin(), tBackup.asNames.end(), [&](const std::string& s) { return !Several(aHere, s).empty(); })) {
        return RestoreResult::Failed;
    }
    RestoreList tList;
    tList.asNames = tBackup.asNames;
    if (!MayChange() || (mkdir(sStage.c_str(), 0777) != 0 && errno != EEXIST)) {
        return Undo(errno);
    }
    Fd tStage(open(sStage.c_str(), O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC));
    std::vector<std::string> asTheirs;
    if (!tStage.Ok() || !FileNames(tStage.Get(), &asTheirs)) {
        return Undo(errno);
    }
    if (!asTheirs.empty()) {
        return Undo(EEXIST);  // the player's own folder
    }
    bStage = true;
    if (!WriteNew(tStage.Get(), kRestoreMark, "") || !SyncFolderSafely(tStage.Get())) {
        return Undo(errno);
    }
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
        tList.aPut.push_back({tFile.first, HashOf(tFile.second)});
        const int nThere = IsThere(tSave.Get(), tFile.first);
        if (nThere < 0) {
            return Undo(errno);
        }
        if (nThere == 0) {
            tList.asNew.push_back(tFile.first);
        }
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
        bool bOurs;
        if (!IsOneOf(tSave.Get(), tBackup.asNames, t.sName, &bOurs)) {
            return Undo(errno);
        }
        const bool bOver = std::any_of(tList.aPut.begin(), tList.aPut.end(), [&](const auto& tPut) { return tPut.sFile == t.sFile; });
        if (S_ISREG(tStat.st_mode)) {
            aOld.push_back({t.sFile, bOurs && !bOver});
        } else if (bOurs) {
            return Undo(EINVAL);
        }
    }
    for (int i = 0; i < 2; i++) {
        struct stat tStat;
        if (fstatat(tSave.Get(), kStashFiles[i], &tStat, AT_SYMLINK_NOFOLLOW) == 0) {
            const bool bGoes = tBackup.aeStash[i] == StashThen::None;
            if (!IsRefused(tSave.Get(), kStashFiles[i])) {
                aOld.push_back({kStashFiles[i], bGoes});
            } else if (bGoes || tBackup.aeStash[i] == StashThen::File) {
                tList.asAside.push_back(kStashFiles[i]);  // there is no copying it, so the file itself is kept
            }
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
                tList.aDelete.push_back({t.sFile, HashOf(sHere)});
            } else if (std::any_of(tList.aPut.begin(), tList.aPut.end(), [&](const auto& tPut) { return tPut.sFile == t.sFile; })) {
                tList.aOld.push_back({t.sFile, HashOf(sHere)});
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
    switch (FinishRestore(*tSaves.Lock()).eIs) {
        case RestoreFinish::Is::Finished:
            (void)ForgetSetAside(*tSaves.Lock());  // "Restore the backup again." is done
            return RestoreResult::Done;
        case RestoreFinish::Is::SetAside:
            // A staged file changed since it was read back: seen before anything in Save was.
            (void)ForgetSetAside(*tSaves.Lock());
            return RestoreResult::Failed;
        default: return RestoreResult::Later;
    }
}

}  // namespace PhoneSetup

#endif  // !defined(_WIN32)
