// PhoneSetup: the names, the archive check and the part files (PhoneSetup.h).
// The build looks for the next include to leave d2_platform.h out of this unit (_reads_host in cmake/*-modern.cmake):
// its Winsock names clash with the host's sockets.
#if 0
#include "Source/StormMac/Win32Posix/Win32PosixHost.h"
#endif
#if !defined(_WIN32)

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

bool ReadAt(int nFd, int64_t nOffset, void* pData, size_t nSize) {
    char* p = static_cast<char*>(pData);
    while (nSize > 0) {
        const ssize_t nGot = pread(nFd, p, nSize, static_cast<off_t>(nOffset));
        if (nGot < 0 && errno == EINTR) {
            continue;
        }
        if (nGot <= 0) {
            return false;
        }
        p += nGot;
        nOffset += nGot;
        nSize -= static_cast<size_t>(nGot);
    }
    return true;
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

FileState CheckListed(const std::string& sDataDir, const std::vector<std::string>& aNames, int nFile, int64_t* pnSize) {
    const std::string sExact = kFiles[nFile].szFile;
    const std::string* psFound = nullptr;
    for (const std::string& sName : aNames) {
        if (sName == sExact || (!psFound && strcasecmp(sName.c_str(), sExact.c_str()) == 0)) {
            psFound = &sName;
        }
    }
    if (!psFound) {
        return FileState::Missing;
    }
    return CheckArchive(sDataDir + "/" + *psFound, pnSize);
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

// ---- part files ----

uint32_t Crc32(uint32_t nCrc, const void* pData, size_t nSize) {
    const unsigned char* p = static_cast<const unsigned char*>(pData);
    nCrc = ~nCrc;
    while (nSize--) {
        nCrc ^= *p++;
        for (int i = 0; i < 8; i++) {
            nCrc = nCrc >> 1 ^ (nCrc & 1 ? 0xEDB88320u : 0);
        }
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

bool PartTail(const std::string& sDataDir, int nFile, int64_t nOffset, int* pnTail, uint32_t* pnCrc) {
    const int nTail = static_cast<int>(std::min<int64_t>(nOffset, kMaxTail));
    std::vector<char> aTail(static_cast<size_t>(nTail));
    const Fd tFd(OpenFile(PartPath(sDataDir, nFile), O_RDONLY | O_NOFOLLOW));
    if (tFd.n < 0 || !ReadAt(tFd.n, nOffset - nTail, aTail.data(), aTail.size())) {
        return false;
    }
    *pnTail = nTail;
    *pnCrc = Crc32(0, aTail.data(), aTail.size());
    return true;
}

PartResult FinishPart(const std::string& sDataDir, int nFile) {
    const std::string sPart = PartPath(sDataDir, nFile), sWhole = FilePath(sDataDir, nFile);
    if (CheckArchive(sPart) != FileState::Whole) {
        DropPart(sDataDir, nFile);
        return PartResult::Damaged;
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

void TidyPart(const std::string& sDataDir, int nFile) {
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
        FinishPart(sDataDir, nFile);
    }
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
