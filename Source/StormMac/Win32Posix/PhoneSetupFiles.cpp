// PhoneSetup: the names, the archive check and the part files (PhoneSetup.h).
// The build looks for the next include to leave d2_platform.h out of this unit (_reads_host in cmake/*-modern.cmake):
// its Winsock names clash with the host's sockets.
#if 0
#include "Source/StormMac/Win32Posix/Win32PosixHost.h"
#endif
#if !defined(_WIN32)

#include "Source/StormMac/Win32Posix/PhoneSetupInternal.h"

#include <array>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <time.h>
#include <unistd.h>

#include <algorithm>

namespace PhoneSetup {

const FileInfo kFiles[kFileCount] = {
    {"d2data", "d2data.mpq", "Game data", false},
    {"d2char", "d2char.mpq", "Characters", false},
    {"d2sfx", "d2sfx.mpq", "Sound effects", false},
    {"d2speech", "d2speech.mpq", "Speech", false},
    {"d2music", "d2music.mpq", "Music", false},
    {"d2exp", "d2exp.mpq", "Lord of Destruction", false},
    {"d2xmusic", "d2xmusic.mpq", "Expansion music", false},
    {"d2xtalk", "d2xtalk.mpq", "Expansion speech", false},
    {"patch_d2", "Patch_D2.mpq", "Patch", false},
    {"d2video", "d2video.mpq", "Cutscene videos", true},
    {"d2xvideo", "d2xvideo.mpq", "Expansion videos", true},
};
const char* const kPartSuffix = ".part";
const int kPatchFile = 8;

PatchId g_tOriginalPatch = {5727413, {0x53, 0x1B, 0xAD, 0x76, 0xD5, 0x20, 0xEE, 0xA8, 0xCB, 0x06, 0x01,
                                      0xBE, 0xA5, 0xA4, 0x0E, 0x1E, 0xC5, 0x2F, 0x51, 0xFE, 0x7B, 0x94,
                                      0xA6, 0x89, 0x2D, 0xC4, 0x83, 0xD1, 0x81, 0x70, 0xC6, 0x07}};

namespace {

const char* const kInfoSuffix = ".part.info";
const char* const kNewSuffix = ".new";
constexpr int64_t kStalePartSeconds = 7 * 24 * 3600;

struct Fd {
    int n;
    explicit Fd(int nFd) : n(nFd) {}
    Fd(const Fd&) = delete;
    Fd& operator=(const Fd&) = delete;
    ~Fd() {
        if (n >= 0) {
            close(n);
        }
    }
};

int OpenFile(const std::string& sPath, int nFlags) {
    int nFd;
    do {
        nFd = open(sPath.c_str(), nFlags | O_CLOEXEC, 0644);
    } while (nFd < 0 && errno == EINTR);
    return nFd;
}

// EFBIG: over what the file system or a limit lets one file have, which to the player is the same thing.
PartResult WriteError(int nError) {
    return nError == ENOSPC || nError == EDQUOT || nError == EFBIG ? PartResult::Full : PartResult::Failed;
}

PartResult WriteAll(int nFd, const char* pData, size_t nSize, int64_t* pnWritten) {
    while (nSize > 0) {
        const ssize_t nPut = write(nFd, pData, nSize);
        if (nPut < 0 && errno == EINTR) {
            continue;
        }
        if (nPut <= 0) {
            return nPut < 0 ? WriteError(errno) : PartResult::Failed;
        }
        pData += nPut;
        nSize -= static_cast<size_t>(nPut);
        *pnWritten += nPut;
    }
    return PartResult::Ok;
}

uint32_t Little32(const unsigned char* p) {
    return p[0] | static_cast<uint32_t>(p[1]) << 8 | static_cast<uint32_t>(p[2]) << 16 |
           static_cast<uint32_t>(p[3]) << 24;
}

std::string FilePath(const std::string& sDataDir, int nFile) { return sDataDir + "/" + kFiles[nFile].szFile; }
std::string PartPath(const std::string& sDataDir, int nFile) { return FilePath(sDataDir, nFile) + kPartSuffix; }
std::string InfoPath(const std::string& sDataDir, int nFile) { return FilePath(sDataDir, nFile) + kInfoSuffix; }

std::vector<std::string> ListFolder(const std::string& sDir) {
    std::vector<std::string> aNames;
    if (DIR* pDir = opendir(sDir.c_str())) {
        while (const dirent* pEntry = readdir(pDir)) {
            aNames.push_back(pEntry->d_name);
        }
        closedir(pDir);
    }
    // The same one of two spellings each time, as the game's own lookup has it.
    std::sort(aNames.begin(), aNames.end());
    return aNames;
}

// The path of kFiles[nFile] under the spelling it has; empty: not there.
std::string FindSpelling(const std::string& sDataDir, const std::vector<std::string>& aNames, int nFile) {
    const std::string sExact = kFiles[nFile].szFile;
    const std::string* psFound = nullptr;
    for (const std::string& sName : aNames) {
        if (sName == sExact || (!psFound && strcasecmp(sName.c_str(), sExact.c_str()) == 0)) {
            psFound = &sName;
        }
    }
    return psFound ? sDataDir + "/" + *psFound : "";
}

FileState CheckListed(const std::string& sDataDir, const std::vector<std::string>& aNames, int nFile, int64_t* pnSize) {
    const std::string sPath = FindSpelling(sDataDir, aNames, nFile);
    return sPath.empty() ? FileState::Missing : CheckArchive(sPath, pnSize);
}

// An MPQ's hash table is encrypted with a key made from its name; this is that key and the format's own number series.
constexpr uint32_t kHashTableKey = 0xC3AF3770u;
constexpr uint32_t kDecryptRow = 0x400;

struct CryptTable {
    uint32_t aValues[0x500];
    CryptTable() {
        uint32_t nSeed = 0x00100001;
        for (int nColumn = 0; nColumn < 0x100; nColumn++) {
            for (int nRow = 0; nRow < 5; nRow++) {
                nSeed = (nSeed * 125 + 3) % 0x2AAAAB;
                const uint32_t nHigh = (nSeed & 0xFFFF) << 16;
                nSeed = (nSeed * 125 + 3) % 0x2AAAAB;
                aValues[nRow * 0x100 + nColumn] = nHigh | (nSeed & 0xFFFF);
            }
        }
    }
};

// Whether the first entries of the hash table make sense: each is unused, or names a block there is.
bool HashTableStartsWell(int nFd, int64_t nOffset, uint32_t nHashes, uint32_t nBlocks) {
    static const CryptTable tCrypt;
    unsigned char aRaw[16 * 16];
    const uint32_t nLook = std::min<uint32_t>(nHashes, 16);
    if (!ReadAt(nFd, nOffset, aRaw, nLook * 16)) {
        return false;
    }
    uint32_t nKey = kHashTableKey;
    uint32_t nSeed = 0xEEEEEEEEu;
    for (uint32_t i = 0; i < nLook * 4; i++) {
        nSeed += tCrypt.aValues[kDecryptRow + (nKey & 0xFF)];
        const uint32_t nPlain = Little32(aRaw + i * 4) ^ (nKey + nSeed);
        nKey = ((~nKey << 21) + 0x11111111u) | (nKey >> 11);
        nSeed = nPlain + nSeed + (nSeed << 5) + 3;
        if (i % 4 == 3 && nPlain >= nBlocks && nPlain < 0xFFFFFFFEu) {
            return false;
        }
    }
    return true;
}

int SyncFile(int nFd) {
    int nResult;
    do {
#if defined(__APPLE__)
        nResult = fcntl(nFd, F_FULLFSYNC);
#else
        nResult = fdatasync(nFd);
#endif
    } while (nResult != 0 && errno == EINTR);
    return nResult;
}

// Not every file system syncs a folder; one that does not has no better way either.
void SyncFolder(const std::string& sDir) {
    const Fd tDir(OpenFile(sDir, O_RDONLY | O_DIRECTORY));
    if (tDir.n >= 0) {
        fsync(tDir.n);
    }
}

// By way of a second file, so that a break leaves the old note or the new one.
PartResult WriteInfo(const std::string& sDataDir, int nFile, const Part& tPart) {
    char szLine[80];
    const int nLine = snprintf(szLine, sizeof(szLine), "%lld %lld %lld\n", static_cast<long long>(tPart.nSize),
                               static_cast<long long>(tPart.nModifiedMs), static_cast<long long>(tPart.nSynced));
    const std::string sNew = InfoPath(sDataDir, nFile) + kNewSuffix;
    PartResult eResult = PartResult::Ok;
    {
        const Fd tFd(OpenFile(sNew, O_WRONLY | O_CREAT | O_TRUNC | O_NOFOLLOW));
        int64_t nWritten = 0;
        if (tFd.n < 0) {
            return WriteError(errno);
        }
        eResult = WriteAll(tFd.n, szLine, static_cast<size_t>(nLine), &nWritten);
        if (eResult == PartResult::Ok && SyncFile(tFd.n) != 0) {
            eResult = WriteError(errno);
        }
    }
    if (eResult == PartResult::Ok && rename(sNew.c_str(), InfoPath(sDataDir, nFile).c_str()) != 0) {
        eResult = WriteError(errno);
    }
    if (eResult != PartResult::Ok) {
        unlink(sNew.c_str());
    }
    return eResult;
}

}  // namespace

std::mutex g_tDataFolder;

int64_t ClockMs() {
    timespec tNow;
#if defined(CLOCK_BOOTTIME)
    clock_gettime(CLOCK_BOOTTIME, &tNow);
#else
    clock_gettime(CLOCK_MONOTONIC, &tNow);
#endif
    return static_cast<int64_t>(tNow.tv_sec) * 1000 + tNow.tv_nsec / 1000000;
}

int64_t FreeBytes(const std::string& sPath) {
    struct statvfs tStat;
    if (statvfs(sPath.c_str(), &tStat) != 0) {
        return -1;
    }
    return static_cast<int64_t>(tStat.f_bavail) * static_cast<int64_t>(tStat.f_frsize);
}

bool ReadAt(int nFd, int64_t nOffset, void* pData, size_t nSize) {
    char* p = static_cast<char*>(pData);
    while (nSize > 0) {
        const ssize_t nGot = pread(nFd, p, nSize, static_cast<off_t>(nOffset));
        if (nGot < 0 && errno == EINTR) {
            continue;
        }
        if (nGot <= 0) {
            errno = nGot == 0 ? 0 : errno;
            return false;
        }
        p += nGot;
        nOffset += nGot;
        nSize -= static_cast<size_t>(nGot);
    }
    return true;
}

bool IsInFolder(const std::string& sDataDir, int nFd) {
    struct stat tFile, tOwn;
    if (fstat(nFd, &tFile) != 0 || !S_ISREG(tFile.st_mode)) {
        return false;
    }
    const std::vector<std::string> aNames = ListFolder(sDataDir);
    return std::any_of(aNames.begin(), aNames.end(), [&](const std::string& sName) {
        return stat((sDataDir + "/" + sName).c_str(), &tOwn) == 0 && tOwn.st_dev == tFile.st_dev &&
               tOwn.st_ino == tFile.st_ino;
    });
}

int FindFile(const std::string& sName) {
    for (int i = 0; i < kFileCount; i++) {
        if (sName.size() == strlen(kFiles[i].szName) && strcasecmp(sName.c_str(), kFiles[i].szName) == 0) {
            return i;
        }
    }
    return -1;
}

FileState CheckArchive(const std::string& sPath, int64_t* pnSize) {
    const Fd tFd(OpenFile(sPath, O_RDONLY | O_NONBLOCK));
    if (tFd.n < 0) {
        return errno == ENOENT ? FileState::Missing : FileState::Damaged;
    }
    struct stat tStat;
    if (fstat(tFd.n, &tStat) != 0 || !S_ISREG(tStat.st_mode)) {
        return FileState::Damaged;
    }
    if (pnSize) {
        *pnSize = tStat.st_size;
    }
    unsigned char aHead[32];
    if (!ReadAt(tFd.n, 0, aHead, sizeof(aHead)) || memcmp(aHead, "MPQ\x1a", 4) != 0) {
        return FileState::Damaged;
    }
    const uint32_t nHeadSize = Little32(aHead + 4);
    const int64_t nArchive = Little32(aHead + 8);
    const uint32_t nFormat = aHead[12] | aHead[13] << 8;
    const uint32_t nSectorShift = aHead[14] | aHead[15] << 8;
    const int64_t nHashAt = Little32(aHead + 16);
    const int64_t nBlockAt = Little32(aHead + 20);
    const uint32_t nHashes = Little32(aHead + 24);
    const uint32_t nBlocks = Little32(aHead + 28);
    constexpr uint32_t kMaxEntries = 1u << 20;
    if (nHeadSize != sizeof(aHead) || nFormat != 0 || nSectorShift > 15 || nArchive > tStat.st_size) {
        return FileState::Damaged;
    }
    if (nHashes == 0 || nHashes > kMaxEntries || (nHashes & (nHashes - 1)) != 0 || nBlocks == 0 || nBlocks > nHashes) {
        return FileState::Damaged;
    }
    if (nHashAt < nHeadSize || nHashAt + nHashes * 16LL > nArchive || nBlockAt < nHeadSize ||
        nBlockAt + nBlocks * 16LL > nArchive) {
        return FileState::Damaged;
    }
    return HashTableStartsWell(tFd.n, nHashAt, nHashes, nBlocks) ? FileState::Whole : FileState::Damaged;
}

FileState CheckFile(const std::string& sDataDir, int nFile, int64_t* pnSize) {
    return CheckListed(sDataDir, ListFolder(sDataDir), nFile, pnSize);
}

bool HasAllFiles(const std::string& sDataDir) {
    const std::vector<std::string> aNames = ListFolder(sDataDir);
    for (int i = 0; i < kFileCount; i++) {
        if (!kFiles[i].bOptional && CheckListed(sDataDir, aNames, i, nullptr) != FileState::Whole) {
            return false;
        }
    }
    return true;
}

// ---- the patch ----

void Sha256Sum::Block(const uint8_t* p) {
    static const uint32_t kRounds[64] = {
        0x428A2F98, 0x71374491, 0xB5C0FBCF, 0xE9B5DBA5, 0x3956C25B, 0x59F111F1, 0x923F82A4, 0xAB1C5ED5,
        0xD807AA98, 0x12835B01, 0x243185BE, 0x550C7DC3, 0x72BE5D74, 0x80DEB1FE, 0x9BDC06A7, 0xC19BF174,
        0xE49B69C1, 0xEFBE4786, 0x0FC19DC6, 0x240CA1CC, 0x2DE92C6F, 0x4A7484AA, 0x5CB0A9DC, 0x76F988DA,
        0x983E5152, 0xA831C66D, 0xB00327C8, 0xBF597FC7, 0xC6E00BF3, 0xD5A79147, 0x06CA6351, 0x14292967,
        0x27B70A85, 0x2E1B2138, 0x4D2C6DFC, 0x53380D13, 0x650A7354, 0x766A0ABB, 0x81C2C92E, 0x92722C85,
        0xA2BFE8A1, 0xA81A664B, 0xC24B8B70, 0xC76C51A3, 0xD192E819, 0xD6990624, 0xF40E3585, 0x106AA070,
        0x19A4C116, 0x1E376C08, 0x2748774C, 0x34B0BCB5, 0x391C0CB3, 0x4ED8AA4A, 0x5B9CCA4F, 0x682E6FF3,
        0x748F82EE, 0x78A5636F, 0x84C87814, 0x8CC70208, 0x90BEFFFA, 0xA4506CEB, 0xBEF9A3F7, 0xC67178F2};
    const auto Turn = [](uint32_t n, int nBits) { return n >> nBits | n << (32 - nBits); };
    uint32_t w[64], s[8];
    for (int i = 0; i < 16; i++) {
        w[i] = static_cast<uint32_t>(p[i * 4]) << 24 | static_cast<uint32_t>(p[i * 4 + 1]) << 16 |
               static_cast<uint32_t>(p[i * 4 + 2]) << 8 | p[i * 4 + 3];
    }
    for (int i = 16; i < 64; i++) {
        const uint32_t a = w[i - 15], b = w[i - 2];
        w[i] = w[i - 16] + (Turn(a, 7) ^ Turn(a, 18) ^ a >> 3) + w[i - 7] + (Turn(b, 17) ^ Turn(b, 19) ^ b >> 10);
    }
    memcpy(s, m_aState, sizeof(s));
    for (int i = 0; i < 64; i++) {
        const uint32_t nOne = s[7] + (Turn(s[4], 6) ^ Turn(s[4], 11) ^ Turn(s[4], 25)) +
                              ((s[4] & s[5]) ^ (~s[4] & s[6])) + kRounds[i] + w[i];
        const uint32_t nTwo =
            (Turn(s[0], 2) ^ Turn(s[0], 13) ^ Turn(s[0], 22)) + ((s[0] & s[1]) ^ (s[0] & s[2]) ^ (s[1] & s[2]));
        memmove(s + 1, s, 7 * sizeof(s[0]));
        s[4] += nOne;
        s[0] = nOne + nTwo;
    }
    for (int i = 0; i < 8; i++) {
        m_aState[i] += s[i];
    }
}

void Sha256Sum::Add(const void* pData, size_t nSize) {
    const uint8_t* p = static_cast<const uint8_t*>(pData);
    while (nSize > 0) {
        const size_t nAt = m_nSize % 64;
        const size_t nTake = std::min(nSize, 64 - nAt);
        memcpy(m_aRest + nAt, p, nTake);
        m_nSize += nTake;
        p += nTake;
        nSize -= nTake;
        if (m_nSize % 64 == 0) {
            Block(m_aRest);
        }
    }
}

Sha256 Sha256Sum::End() {
    const uint64_t nBits = m_nSize * 8;
    const uint8_t aEnd[64] = {0x80};
    Add(aEnd, 1 + (119 - m_nSize % 64) % 64);
    uint8_t aBits[8];
    for (int i = 0; i < 8; i++) {
        aBits[i] = static_cast<uint8_t>(nBits >> (56 - 8 * i));
    }
    Add(aBits, sizeof(aBits));
    Sha256 aHash;
    for (size_t i = 0; i < aHash.size(); i++) {
        aHash[i] = static_cast<uint8_t>(m_aState[i / 4] >> (24 - 8 * (i % 4)));
    }
    return aHash;
}

// False when it can't be read.
static bool SumFile(const std::string& sPath, int64_t nSize, Sha256* paHash) {
    const Fd tFd(OpenFile(sPath, O_RDONLY | O_NONBLOCK));
    struct stat tStat;
    if (tFd.n < 0 || fstat(tFd.n, &tStat) != 0 || !S_ISREG(tStat.st_mode) || tStat.st_size != nSize) {
        return false;
    }
    Sha256Sum tSum;
    std::vector<char> aBuffer(kMaxTail);
    for (int64_t nAt = 0; nAt < nSize;) {
        const size_t nPiece = static_cast<size_t>(std::min<int64_t>(kMaxTail, nSize - nAt));
        if (!ReadAt(tFd.n, nAt, aBuffer.data(), nPiece)) {
            return false;
        }
        tSum.Add(aBuffer.data(), nPiece);
        nAt += static_cast<int64_t>(nPiece);
    }
    *paHash = tSum.End();
    return true;
}

PatchKind KindOfPatch(const std::string& sPath) {
    Sha256 aHash;
    const bool bOriginal = SumFile(sPath, g_tOriginalPatch.nSize, &aHash) && aHash == g_tOriginalPatch.aHash;
    return bOriginal ? PatchKind::Original : PatchKind::Foreign;
}

bool HasOriginalPatch(const std::string& sDataDir) {
    const std::vector<std::string> aNames = ListFolder(sDataDir);
    return std::any_of(aNames.begin(), aNames.end(), [&](const std::string& sName) {
        const std::string sPath = sDataDir + "/" + sName;
        return strcasecmp(sName.c_str(), kFiles[kPatchFile].szFile) == 0 && KindOfPatch(sPath) == PatchKind::Original &&
               CheckArchive(sPath) == FileState::Whole;
    });
}

PatchHere LookAtPatch(const std::string& sDataDir) {
    PatchHere t;
    const std::string sPath = FindSpelling(sDataDir, ListFolder(sDataDir), kPatchFile);
    t.bWhole = !sPath.empty() && CheckArchive(sPath, &t.nSize) == FileState::Whole;
    t.bInUse = t.bWhole && KindOfPatch(sPath) == PatchKind::Original;
    t.bOriginal = t.bInUse || HasOriginalPatch(sDataDir);
    return t;
}

// The original takes the name that the game opens first, in one step: a break leaves it under one name or the other.
static void PutOriginalInUse(const std::string& sDataDir) {
    const std::string sExact = FilePath(sDataDir, kPatchFile);
    for (const std::string& sName : ListFolder(sDataDir)) {
        const std::string sPath = sDataDir + "/" + sName;
        if (strcasecmp(sName.c_str(), kFiles[kPatchFile].szFile) == 0 && KindOfPatch(sPath) == PatchKind::Original &&
            CheckArchive(sPath) == FileState::Whole) {
            if (rename(sPath.c_str(), sExact.c_str()) == 0) {
                SyncFolder(sDataDir);
            }
            return;
        }
    }
}

PatchChoice ChoosePatch(int64_t nSize, bool bYes, const PatchHere& tHere) {
    if (nSize == g_tOriginalPatch.nSize) {
        // In a mod's folder one of this size can be the mod's own.
        const bool bHere = tHere.bInUse || (bYes && tHere.bWhole && tHere.nSize == nSize);
        return bHere ? PatchChoice::Same : PatchChoice::Copy;
    }
    if (tHere.bOriginal) {
        return PatchChoice::Keep;
    }
    return tHere.bWhole && tHere.nSize == nSize ? PatchChoice::Same : bYes ? PatchChoice::Copy : PatchChoice::Ask;
}

// ---- part files ----

uint32_t Crc32(uint32_t nCrc, const void* pData, size_t nSize) {
    static constexpr auto s_aTable = [] {
        std::array<uint32_t, 256> a{};
        for (uint32_t n = 0; n < a.size(); n++) {
            uint32_t nValue = n;
            for (int i = 0; i < 8; i++) {
                nValue = nValue >> 1 ^ (nValue & 1 ? 0xEDB88320u : 0);
            }
            a[n] = nValue;
        }
        return a;
    }();
    const uint32_t* const pTable = s_aTable.data();
    const unsigned char* p = static_cast<const unsigned char*>(pData);
    nCrc = ~nCrc;
    while (nSize--) {
        nCrc = nCrc >> 8 ^ pTable[(nCrc ^ *p++) & 0xFF];
    }
    return ~nCrc;
}

bool FindPart(const std::string& sDataDir, int nFile, Part* ptPart) {
    char szLine[80] = {};
    {
        const Fd tFd(OpenFile(InfoPath(sDataDir, nFile), O_RDONLY | O_NONBLOCK | O_NOFOLLOW));
        if (tFd.n < 0 || read(tFd.n, szLine, sizeof(szLine) - 1) <= 0) {
            return false;
        }
    }
    long long nSize, nModifiedMs, nSynced;
    char cEnd;
    if (sscanf(szLine, "%18lld %19lld %18lld%c", &nSize, &nModifiedMs, &nSynced, &cEnd) != 4 || cEnd != '\n' ||
        nSynced < 0) {
        return false;
    }
    struct stat tStat;
    if (lstat(PartPath(sDataDir, nFile).c_str(), &tStat) != 0 || !S_ISREG(tStat.st_mode) || tStat.st_size > nSize) {
        return false;
    }
    ptPart->nSize = nSize;
    ptPart->nModifiedMs = nModifiedMs;
    ptPart->nSynced = nSynced;
    ptPart->nHave = tStat.st_size;
    return true;
}

void DropPart(const std::string& sDataDir, int nFile) {
    unlink(PartPath(sDataDir, nFile).c_str());
    unlink(InfoPath(sDataDir, nFile).c_str());
    unlink((InfoPath(sDataDir, nFile) + kNewSuffix).c_str());
}

void DropWhole(const std::string& sDataDir, int nFile) {
    unlink(FilePath(sDataDir, nFile).c_str());
    SyncFolder(sDataDir);
}

static bool TailBefore(int nFd, int64_t nOffset, int* pnTail, uint32_t* pnCrc) {
    const int nTail = static_cast<int>(std::min<int64_t>(nOffset, kMaxTail));
    std::vector<char> aTail(static_cast<size_t>(nTail));
    if (nFd < 0 || !ReadAt(nFd, nOffset - nTail, aTail.data(), aTail.size())) {
        return false;
    }
    *pnTail = nTail;
    *pnCrc = Crc32(0, aTail.data(), aTail.size());
    return true;
}

bool PartTail(const std::string& sDataDir, int nFile, int64_t nOffset, int* pnTail, uint32_t* pnCrc) {
    const Fd tFd(OpenFile(PartPath(sDataDir, nFile), O_RDONLY | O_NOFOLLOW));
    return TailBefore(tFd.n, nOffset, pnTail, pnCrc);
}

bool ArchiveTail(const std::string& sDataDir, int nFile, int64_t* pnSize, int* pnTail, uint32_t* pnCrc) {
    const std::string sPath = FindSpelling(sDataDir, ListFolder(sDataDir), nFile);
    if (sPath.empty() || CheckArchive(sPath, pnSize) != FileState::Whole) {
        return false;
    }
    const Fd tFd(OpenFile(sPath, O_RDONLY | O_NONBLOCK));
    return TailBefore(tFd.n, *pnSize, pnTail, pnCrc);
}

// Whether the whole part holds the same bytes as the file that is in place.
static bool IsHereAlready(const std::string& sDataDir, int nFile) {
    int64_t nHere = 0, nPart = 0;
    Sha256 aHere, aPart;
    const std::string sHere = FindSpelling(sDataDir, ListFolder(sDataDir), nFile), sPart = PartPath(sDataDir, nFile);
    return !sHere.empty() && CheckArchive(sHere, &nHere) == FileState::Whole &&
           CheckArchive(sPart, &nPart) == FileState::Whole && nHere == nPart && SumFile(sHere, nHere, &aHere) &&
           SumFile(sPart, nPart, &aPart) && aHere == aPart;
}

PartResult FinishPart(const std::string& sDataDir, int nFile, bool bForeignToo) {
    const std::string sPart = PartPath(sDataDir, nFile), sWhole = FilePath(sDataDir, nFile);
    if (CheckArchive(sPart) != FileState::Whole) {
        DropPart(sDataDir, nFile);
        return PartResult::Damaged;
    }
    if (nFile == kPatchFile && KindOfPatch(sPart) == PatchKind::Foreign) {
        if (HasOriginalPatch(sDataDir)) {
            DropPart(sDataDir, nFile);
            return PartResult::Left;
        }
        if (!bForeignToo && IsHereAlready(sDataDir, nFile)) {
            DropPart(sDataDir, nFile);
            return PartResult::Ok;
        }
        if (!bForeignToo) {
            return PartResult::Ask;
        }
    }
    {
        const Fd tFd(OpenFile(sPart, O_RDWR | O_NOFOLLOW));
        if (tFd.n < 0 || SyncFile(tFd.n) != 0) {
            DropPart(sDataDir, nFile);
            return PartResult::Failed;
        }
    }
    if (rename(sPart.c_str(), sWhole.c_str()) != 0) {
        return PartResult::NotMoved;
    }
    // Other spellings go only now that the new file is there. Where the storage ignores case, one can be the new file.
    struct stat tWhole, tOther;
    const bool bKnown = stat(sWhole.c_str(), &tWhole) == 0;
    for (const std::string& sName : ListFolder(sDataDir)) {
        const std::string sOther = sDataDir + "/" + sName;
        if (bKnown && sName != kFiles[nFile].szFile && strcasecmp(sName.c_str(), kFiles[nFile].szFile) == 0 &&
            stat(sOther.c_str(), &tOther) == 0 && (tOther.st_dev != tWhole.st_dev || tOther.st_ino != tWhole.st_ino)) {
            unlink(sOther.c_str());
        }
    }
    SyncFolder(sDataDir);
    DropPart(sDataDir, nFile);
    return PartResult::Ok;
}

void TidyPart(const std::string& sDataDir, int nFile, bool bForeignToo) {
    Part tPart;
    struct stat tStat;
    if (!FindPart(sDataDir, nFile, &tPart) || lstat(PartPath(sDataDir, nFile).c_str(), &tStat) != 0 ||
        time(nullptr) - tStat.st_mtime > kStalePartSeconds) {
        return DropPart(sDataDir, nFile);
    }
    if (tPart.nHave > tPart.nSynced) {
        const Fd tFd(OpenFile(PartPath(sDataDir, nFile), O_WRONLY | O_NOFOLLOW));
        if (tFd.n < 0 || ftruncate(tFd.n, static_cast<off_t>(tPart.nSynced)) != 0) {
            DropPart(sDataDir, nFile);
        }
    } else if (tPart.nHave == tPart.nSize) {
        FinishPart(sDataDir, nFile, bForeignToo);
    }
}

FilePlan PlanFile(const std::string& sDataDir, int nFile, int64_t nSize, int64_t nModifiedMs, bool bForeignToo) {
    FilePlan tPlan;
    PatchChoice eChoice;
    if (nFile == kPatchFile) {
        PatchHere tHere = LookAtPatch(sDataDir);
        if (tHere.bOriginal && !tHere.bInUse) {
            PutOriginalInUse(sDataDir);
            tHere = LookAtPatch(sDataDir);
        }
        eChoice = ChoosePatch(nSize, bForeignToo, tHere);
    } else {
        int64_t nHere = 0;
        const bool bWhole = CheckFile(sDataDir, nFile, &nHere) == FileState::Whole;
        eChoice = bWhole && nHere == nSize ? PatchChoice::Same : PatchChoice::Copy;
    }
    if (eChoice == PatchChoice::Same) {
        DropPart(sDataDir, nFile);
        tPlan.eDo = FilePlan::Do::Skip;
        return tPlan;
    }
    if (nSize < 32 || nSize > kMaxFileSize) {
        tPlan.eDo = FilePlan::Do::Bad;
        return tPlan;
    }
    if (eChoice == PatchChoice::Keep) {
        DropPart(sDataDir, nFile);
        tPlan.eDo = FilePlan::Do::Keep;
        return tPlan;
    }
    if (eChoice == PatchChoice::Ask) {
        tPlan.eDo = FilePlan::Do::Ask;
        return tPlan;
    }
    Part tPart;
    if (!FindPart(sDataDir, nFile, &tPart) || tPart.nSize != nSize || tPart.nModifiedMs != nModifiedMs) {
        tPart.nHave = 0;
    } else if (tPart.nHave == tPart.nSize) {
        // Complete, but the phone went off before it was in place.
        switch (FinishPart(sDataDir, nFile, bForeignToo)) {
            case PartResult::Ok: tPlan.eDo = FilePlan::Do::Skip; return tPlan;
            case PartResult::NotMoved: tPlan.eDo = FilePlan::Do::Unsaved; return tPlan;
            case PartResult::Left: tPlan.eDo = FilePlan::Do::Keep; return tPlan;
            default: break;  // also Ask: a new copy may well be the original
        }
        tPart.nHave = 0;
    }
    if (tPart.nHave == 0 || !PartTail(sDataDir, nFile, tPart.nHave, &tPlan.nTail, &tPlan.nCrc)) {
        DropPart(sDataDir, nFile);
        return tPlan;
    }
    tPlan.nOffset = tPart.nHave;
    return tPlan;
}

void PartWriter::Close() {
    if (m_nFd >= 0) {
        close(m_nFd);
        m_nFd = -1;
    }
}

PartResult PartWriter::Open(const std::string& sDataDir, int nFile, int64_t nSize, int64_t nModifiedMs,
                            int64_t nOffset) {
    Close();
    m_sDataDir = sDataDir;
    m_nFile = nFile;
    m_nOffset = nOffset;
    if (nOffset == 0) {
        // The old part has to be gone from the disk too: a power loss must not bring it back beside the new note.
        DropPart(sDataDir, nFile);
        SyncFolder(sDataDir);
        m_tPart = Part();
        m_tPart.nSize = nSize;
        m_tPart.nModifiedMs = nModifiedMs;
        const PartResult eResult = WriteInfo(sDataDir, nFile, m_tPart);
        if (eResult != PartResult::Ok) {
            return eResult;
        }
    } else if (!FindPart(sDataDir, nFile, &m_tPart) || m_tPart.nHave < nOffset) {
        return PartResult::Failed;
    }
    m_nFd = OpenFile(PartPath(sDataDir, nFile), O_WRONLY | O_CREAT | O_NOFOLLOW);
    if (m_nFd < 0 || ftruncate(m_nFd, static_cast<off_t>(nOffset)) != 0 ||
        lseek(m_nFd, static_cast<off_t>(nOffset), SEEK_SET) < 0) {
        return WriteError(errno);
    }
    return PartResult::Ok;
}

PartResult PartWriter::Write(const char* pData, size_t nSize) { return WriteAll(m_nFd, pData, nSize, &m_nOffset); }

PartResult PartWriter::Sync() {
    if (m_nOffset == m_tPart.nSynced) {
        return PartResult::Ok;
    }
    if (SyncFile(m_nFd) != 0) {
        // What the disk refused once is lost, though later syncs may say otherwise.
        const PartResult eResult = WriteError(errno);
        m_nOffset = std::min(m_nOffset, m_tPart.nSynced);
        return ftruncate(m_nFd, static_cast<off_t>(m_nOffset)) == 0 ? eResult : PartResult::Failed;
    }
    Part tNew = m_tPart;
    tNew.nSynced = m_nOffset;
    const PartResult eResult = WriteInfo(m_sDataDir, m_nFile, tNew);
    if (eResult == PartResult::Ok) {
        m_tPart = tNew;
    }
    return eResult;
}

}  // namespace PhoneSetup

#endif  // !defined(_WIN32)
