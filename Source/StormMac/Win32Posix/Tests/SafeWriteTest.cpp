// Files that are whole after a kill, a full disk or a failing disk: Win32Posix_ReplaceFile (Win32PosixCrt.h), and the game's
// own writers of the .d2s, the .key files and the automap's .maN file. The game's units are the real ones; what they reach
// beyond those files is the stand-ins below. A read, write, fsync or rename goes through the functions here, which log it and
// can make it fail; the full disk is RLIMIT_FSIZE. The files lie under the current directory, on a real disk for the times.
//
//   ninja -C <modern build> d2_safe_write_test && <modern build>/d2_safe_write_test
#if !defined(_WIN32) && D2_BACKEND_POSIX

#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#include <algorithm>
#include <set>
#include <string>
#include <tuple>
#include <vector>

// The save buffer and the table of keys are static.
#include "Source/D2Client/Game/SCmd.cpp"
#include "Source/D2Client/UI/CmdTbl.cpp"

#include "Source/D2Client/D2AutomapCellStrc.h"
#include "Source/D2Client/D2AutomapLayerStrc.h"
#include "Source/D2Client/UI/Automap.data.h"
#include "Source/D2Client/UI/Automap.h"
#include "Source/D2Game/Game/Clients.h"
#include "Source/D2Game/Game/Server.data.h"
#include "Source/D2Game/Items/ItemMode.h"
#include "Source/D2Game/Player/PlayerSave.h"
#include "Source/D2Game/Player/PlayerSave2.h"
#include "Source/D2Game/Unit/SUnit.h"
#include "Source/D2Headers/D2SaveSize.h"
#include "Source/D2Hell/D2Hell.h"
#include "Source/Storm/Source/SErr.h"
#include "Source/Storm/Source/SReg.h"
#include "Source/StormMac/Win32Posix/Phone.h"

namespace {

int g_nChecks = 0;
int g_nFailures = 0;

void Check(bool bOk, const char* szWhat, int nLine, long nCase = -1) {
    ++g_nChecks;
    if (!bOk && ++g_nFailures <= 40) {
        fprintf(stderr, "FAIL line %d: %s (case %ld)\n", nLine, szWhat, nCase);
    }
}
#define CHECK(x) Check((x), #x, __LINE__)
#define CHECK_AT(x, n) Check((x), #x, __LINE__, (long)(n))

// ---- the calls, logged and made to fail ----

std::string g_sLog;             // w, s (a file), d (a folder), n (rename) in the order they came
size_t g_nLastWrite = 0;
bool g_bFastSync = false;       // the loops over every byte do not wait for the disk
bool g_bFailSync = false;
int g_nSyncError = EIO;
bool g_bFailRename = false;
int g_nRenameError = EIO;
bool g_bChoppyWrite = false;    // every other write is interrupted, the rest take 1000 bytes at most
int g_nReadsLeft = -1;          // reads until one finds the end of the file
void (*g_pfnAtSync)() = nullptr;

}  // namespace

extern "C" ssize_t write(int fd, const void* p, size_t n) {
    if (g_bChoppyWrite) {
        static bool s_bInterrupt;
        s_bInterrupt = !s_bInterrupt;
        if (s_bInterrupt) {
            errno = EINTR;
            return -1;
        }
        n = std::min<size_t>(n, 1000);
    }
    g_sLog += 'w';
    g_nLastWrite = n;
    return syscall(SYS_write, fd, p, n);
}

extern "C" ssize_t read(int fd, void* p, size_t n) {
    if (g_nReadsLeft >= 0 && g_nReadsLeft-- == 0) {
        return 0;
    }
    return syscall(SYS_read, fd, p, n);
}

extern "C" int fsync(int fd) {
    struct stat tStat;
    bool bFolder = fstat(fd, &tStat) == 0 && S_ISDIR(tStat.st_mode);
    g_sLog += bFolder ? 'd' : 's';
    if (g_pfnAtSync) {
        g_pfnAtSync();
    }
    if (g_bFailSync) {
        errno = g_nSyncError;
        return -1;
    }
    return g_bFastSync ? 0 : (int)syscall(SYS_fsync, fd);
}

#undef rename
extern "C" int rename(const char* szOld, const char* szNew) noexcept {
    g_sLog += 'n';
    if (g_bFailRename) {
        errno = g_nRenameError;
        return -1;
    }
    return (int)syscall(SYS_renameat2, AT_FDCWD, szOld, AT_FDCWD, szNew, 0);
}

// ---- stand-ins for the game ----

namespace {
int g_nAllocs = 0;
int g_nLogLines = 0;
std::string g_sGameSave;  // what CreateSaveFile makes
}  // namespace

D2BattleNetEventCallbackTable* BattleNetServerService = nullptr;
char RealmName[32] = {};
namespace D2Game::Save {
char szSaveCharacterName[16] = "Hero";
}
namespace D2Client::ClientModeInGame {
D2IniConfigStrc* D2IniData_client = nullptr;
}
extern "C" void LogFileWriteStringToFile(char*, ...) { ++g_nLogLines; }
namespace Fog::Memory {
void* __fastcall AllocClientMemory(size_t nSize, char*, int32_t, int32_t) {
    ++g_nAllocs;
    return malloc(nSize);
}
BOOL __fastcall FreeClientMemory(void* p, char*, int32_t, int32_t) {
    --g_nAllocs;
    free(p);
    return TRUE;
}
}  // namespace Fog::Memory
namespace Fog::Src::ErrorManager {
void* __stdcall GetInstructionPointer() { return nullptr; }
void UnrecoverableInternalErrorHalt(char*, void*, int nLine) {
    fprintf(stderr, "FAIL: the game halted at its line 0x%x\n", nLine);
    _exit(3);
}
}  // namespace Fog::Src::ErrorManager
namespace Storm::Source::SErr {
void __stdcall SErrSetLastError(DWORD) {}
}
namespace Storm::Source::SReg {
BOOL __stdcall SRegLoadString(char*, char*, int32_t, LPSTR, DWORD) { return FALSE; }
BOOL __stdcall SRegSaveString(char*, LPCSTR, int32_t, char*) { return TRUE; }
}  // namespace Storm::Source::SReg
namespace D2Hell {
uint32_t __fastcall CRC32Calc(uint8_t*, int) { return 0; }
}
namespace D2Game::GAME::Clients {
int __fastcall AccumulateSaveData(uint32_t, void*, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t) { return 0; }
void __fastcall CopySafeBuffer(D2ClientStrc*, void*, uint32_t) {}
void __fastcall DeleteCurrentSave(D2ClientStrc*) {}
void __fastcall GetAccountName(D2ClientStrc*, char* szText) { *szText = 0; }
char* __fastcall GetCharName(D2ClientStrc*) { return nullptr; }
void __fastcall GetClientContainer(D2ClientStrc*, uint32_t* p) { *p = 0; }
int32_t __fastcall GetClientNo(D2ClientStrc*) { return 0; }
void __fastcall GetRealm(D2ClientStrc*, uint32_t* p) { *p = 0; }
D2SaveFileHeaderStrc* __fastcall GetSaveGame(D2ClientStrc*) { return nullptr; }
uint32_t __fastcall GetSaveGameSize(D2ClientStrc*) { return 0; }
void __fastcall ResetSaveTransferState(D2ClientStrc*) {}
void __fastcall SetRealm(D2ClientStrc*, uint32_t) {}
}  // namespace D2Game::GAME::Clients
namespace D2Game::ITEMS::ItemMode {
int32_t __fastcall GetSaveChecksum(D2ClientStrc*) { return 0; }
void __fastcall SetSaveChecksum(D2ClientStrc*, int32_t) {}
}  // namespace D2Game::ITEMS::ItemMode
namespace D2Game::UNIT::SUnit {
D2ClientStrc* __fastcall UnitGetClient(D2UnitStrc*, char*, int32_t) { return nullptr; }
BOOL __stdcall GetInteractInfo(D2UnitStrc*, eD2UnitType*, uint32_t*) { return FALSE; }
}  // namespace D2Game::UNIT::SUnit
namespace D2Game::PLAYER::PlayerSave2 {
int __fastcall CreateSaveFile(::SGAMEDATA*, D2UnitStrc*, uint8_t* pBuffer, int* pnSize, int32_t nBufferSize, int32_t, int32_t) {
    *pnSize = 0;
    if (g_sGameSave.size() > (size_t)nBufferSize) {
        return 1;
    }
    memcpy(pBuffer, g_sGameSave.data(), g_sGameSave.size());
    *pnSize = (int)g_sGameSave.size();
    return 0;
}
}  // namespace D2Game::PLAYER::PlayerSave2
namespace D2Game::PLAYER::PlayerSave {
extern void (*gpfnSaveFileHook)(const char*, const void*, uint32_t);
}

namespace {

// ---- helpers ----

namespace Map = D2Client::UI::Automap;
namespace PlayerSave = D2Game::PLAYER::PlayerSave;

std::string g_sDir;   // the install directory, which is the save directory's parent
std::string g_sSave;  // the save directory

bool Exists(const std::string& sPath) {
    struct stat tStat;
    return lstat(sPath.c_str(), &tStat) == 0;
}

std::string ReadAll(const std::string& sPath) {
    std::string s;
    int fd = open(sPath.c_str(), O_RDONLY);
    char aBuf[16384];
    ssize_t n;
    while (fd >= 0 && (n = syscall(SYS_read, fd, aBuf, sizeof(aBuf))) > 0) {
        s.append(aBuf, (size_t)n);
    }
    if (fd >= 0) {
        close(fd);
    }
    return s;
}

void WriteRaw(const std::string& sPath, const std::string& sData) {
    int fd = open(sPath.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0644);
    CHECK(fd >= 0 && syscall(SYS_write, fd, sData.data(), sData.size()) == (long)sData.size());
    close(fd);
}

BOOL Replace(const std::string& sPath, const std::string& sData) {
    return Win32Posix_ReplaceFile(sPath.c_str(), sData.data(), sData.size());
}

// A disk that is full once a file has nBytes; RLIM_INFINITY ends it.
void SetFileLimit(rlim_t nBytes) {
    struct rlimit tLimit;
    getrlimit(RLIMIT_FSIZE, &tLimit);
    tLimit.rlim_cur = nBytes;
    CHECK(setrlimit(RLIMIT_FSIZE, &tLimit) == 0);
}

int OpenFiles() {
    int n = 0;
    for (int fd = 0; fd < 256; ++fd) {
        n += fcntl(fd, F_GETFD) >= 0;
    }
    return n;
}

double Now() {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (double)t.tv_sec * 1e3 + (double)t.tv_nsec / 1e6;
}

// ---- Win32Posix_ReplaceFile ----

void TestReplace() {
    const std::string sDir = g_sDir + "/r";
    const std::string sFile = sDir + "/Hero.d2s";
    const std::string sNew = sFile + ".d2pnew";
    const std::string sOld(3000, 'o'), sNext(8192, 'n');

    // The folder is made; the bytes are on the disk before the name is.
    g_sLog.clear();
    CHECK(Replace("r\\Hero.d2s", sOld) && ReadAll(sFile) == sOld && !Exists(sNew));
    CHECK(g_sLog == "wsnd");
    CHECK(Replace(sFile, sNext) && ReadAll(sFile) == sNext);
    CHECK(Replace(sFile, "") && Exists(sFile) && ReadAll(sFile).empty());
    CHECK(Replace(sFile, sOld) && ReadAll(sFile) == sOld);

    // A leftover, longer than the file, does not show through.
    WriteRaw(sNew, std::string(20000, 'x'));
    CHECK(Replace(sFile, sNext) && ReadAll(sFile) == sNext && !Exists(sNew));

    g_bChoppyWrite = true;
    CHECK(Replace(sFile, sOld) && ReadAll(sFile) == sOld);
    g_bChoppyWrite = false;

    // The file keeps its mode, and one that is read-only is refused as fopen refuses it.
    struct stat tStat;
    chmod(sFile.c_str(), 0600);
    CHECK(Replace(sFile, sOld) && lstat(sFile.c_str(), &tStat) == 0 && (tStat.st_mode & 0777) == 0600);
    if (geteuid() != 0) {
        chmod(sFile.c_str(), 0400);
        CHECK(!Replace(sFile, sNext) && errno == EACCES && ReadAll(sFile) == sOld && !Exists(sNew));
    }
    chmod(sFile.c_str(), 0644);

    // A writable file in a folder that takes no new one is written over, as fopen writes it; a new file is refused.
    if (geteuid() != 0) {
        chmod(sDir.c_str(), 0555);
        CHECK(Replace(sFile, sNext) && ReadAll(sFile) == sNext);
        CHECK(!Replace(sDir + "/None.d2s", sNext) && errno == EACCES && !Exists(sDir + "/None.d2s"));
        chmod(sDir.c_str(), 0755);
        CHECK(Replace(sFile, sOld) && ReadAll(sFile) == sOld && !Exists(sNew));
    }

    // Another case takes the file that is there; with both there, each spelling has its own.
    CHECK(Replace("R\\hero.D2S", sNext) && ReadAll(sFile) == sNext && !Exists(sDir + "/hero.D2S"));
    WriteRaw(sDir + "/HERO.d2s", "other");
    CHECK(Replace("r\\Hero.d2s", sOld) && ReadAll(sFile) == sOld && ReadAll(sDir + "/HERO.d2s") == "other");
    CHECK(Replace("r\\HERO.d2s", sNext) && ReadAll(sFile) == sOld && ReadAll(sDir + "/HERO.d2s") == sNext);
    unlink((sDir + "/HERO.d2s").c_str());

    // A linked file stays linked, and its new bytes are written beside the file it leads to.
    mkdir((sDir + "/far").c_str(), 0755);
    WriteRaw(sDir + "/far/Real.d2s", sOld);
    CHECK(symlink("far/Real.d2s", (sDir + "/Link.d2s").c_str()) == 0);
    CHECK(Replace("r\\Link.d2s", sNext) && ReadAll(sDir + "/far/Real.d2s") == sNext);
    CHECK(lstat((sDir + "/Link.d2s").c_str(), &tStat) == 0 && S_ISLNK(tStat.st_mode));

    // A link in the leftover's place is not followed.
    WriteRaw(sDir + "/outside", "mine");
    CHECK(symlink("outside", sNew.c_str()) == 0);
    CHECK(!Replace(sFile, sNext) && errno == ELOOP && ReadAll(sFile) == sOld && ReadAll(sDir + "/outside") == "mine");
    unlink(sNew.c_str());

    CHECK(!Replace(sDir + "/far", sNext) && errno == EISDIR && !Exists(sDir + "/far.d2pnew"));
    CHECK(!Win32Posix_ReplaceFile(nullptr, "", 0) && errno == EINVAL);

    // A disk that fails, or is full after any part of the bytes.
    g_bFailSync = true;
    CHECK(!Replace(sFile, sNext) && errno == EIO && ReadAll(sFile) == sOld && !Exists(sNew));
    g_bFailSync = false;
    g_bFailRename = true;
    CHECK(!Replace(sFile, sNext) && errno == EIO && ReadAll(sFile) == sOld && !Exists(sNew));
    g_bFailRename = false;
    for (rlim_t nLimit : {0, 1, 2999, 3000, 4096, 8191}) {
        SetFileLimit(nLimit);
        bool bReplaced = Replace(sFile, sNext) != 0;
        int nError = errno;
        SetFileLimit(RLIM_INFINITY);
        CHECK_AT(!bReplaced && nError == EFBIG && ReadAll(sFile) == sOld && !Exists(sNew), nLimit);
    }
    CHECK(Replace(sFile, sNext) && ReadAll(sFile) == sNext);
}

// A character in a folder that takes no new file: refused, where another file is written over, and told.
void TestReplaceSave() {
    const std::string sDir = g_sDir + "/r", sFile = sDir + "/Kept.d2s", sOld(3000, 'o'), sNext(8192, 'n');
    const auto Save = [&] { return Win32Posix_ReplaceSave(sFile.c_str(), sNext.data(), sNext.size()); };
    for (int nError : {EACCES, EPERM, EROFS, EBUSY}) {
        WriteRaw(sFile, sOld);
        g_bFailRename = true;
        g_nRenameError = nError;
        CHECK_AT(!Save() && errno == nError && ReadAll(sFile) == sOld && !Exists(sFile + ".d2pnew"), nError);
        CHECK_AT(Replace(sFile, sNext) && ReadAll(sFile) == sNext, nError);
        g_bFailRename = false;
        g_nRenameError = EIO;
    }
    WriteRaw(sFile, sOld);
    if (geteuid() != 0) {
        chmod(sDir.c_str(), 0555);
        CHECK(!Save() && errno == EACCES && ReadAll(sFile) == sOld);
        chmod(sDir.c_str(), 0755);
    }
    CHECK(Save() && ReadAll(sFile) == sNext && !Exists(sFile + ".d2pnew"));
}

double g_nReplaceMs = 0;  // the median

void TimeReplace() {
    const std::string sFile = g_sDir + "/r/Time.d2s";
    std::vector<double> aMs;
    for (int i = 0; i < 200; ++i) {
        std::string sData(8192, (char)i);
        double t = Now();
        CHECK(Replace(sFile, sData));
        aMs.push_back(Now() - t);
    }
    std::sort(aMs.begin(), aMs.end());
    g_nReplaceMs = aMs[aMs.size() / 2];
    printf("one 8 KB replace: median %.2f ms, worst %.2f ms of %zu\n", g_nReplaceMs, aMs.back(), aMs.size());
}

// ---- SIGKILL ----

// Runs pfnWork(i) for i = 0, 1, 2 ... in a child and kills it before it has done about three.
void KillWhile(void (*pfnWork)(uint32_t), uint32_t nFirst) {
    int aPipe[2];
    CHECK(pipe(aPipe) == 0);
    pid_t nPid = fork();
    if (nPid == 0) {
        syscall(SYS_write, aPipe[1], "", 1);
        for (uint32_t i = nFirst;; ++i) {
            pfnWork(i);
        }
    }
    char c;
    CHECK(nPid > 0 && syscall(SYS_read, aPipe[0], &c, 1) == 1);
    const double nMs = std::min(std::max(g_nReplaceMs, 0.1), 100.0) * 3 * (rand() % 1000) / 1000;
    struct timespec tWait = {0, (long)(nMs * 1e6)};
    nanosleep(&tWait, nullptr);
    kill(nPid, SIGKILL);
    int nStatus = 0;
    CHECK(waitpid(nPid, &nStatus, 0) == nPid && WIFSIGNALED(nStatus) && WTERMSIG(nStatus) == SIGKILL);
    close(aPipe[0]);
    close(aPipe[1]);
}

// Save number i: its size and every word of it say so.
std::string NumberedSave(uint32_t i) {
    std::vector<uint32_t> aWords(i % 2 ? 2048 : 750, i);
    return std::string((const char*)aWords.data(), aWords.size() * 4);
}

void TestKillReplace() {
    const std::string sFile = g_sDir + "/r/Kill.d2s";
    CHECK(Replace(sFile, NumberedSave(0)));
    uint32_t nLast = 0;
    int nMoved = 0, nInside = 0;
    for (int nKill = 0; nKill < 250; ++nKill) {
        KillWhile([](uint32_t i) { Replace("r\\Kill.d2s", NumberedSave(i)); }, nLast + 1);
        std::string s = ReadAll(sFile);
        uint32_t nNow = 0;
        CHECK_AT(s.size() >= 4, nKill);
        memcpy(&nNow, s.data(), std::min<size_t>(4, s.size()));
        CHECK_AT(nNow >= nLast && s == NumberedSave(nNow), nKill);
        nMoved += nNow > nLast;
        nInside += Exists(sFile + ".d2pnew");
        nLast = nNow;
    }
    printf("replace: 250 kills, %d after a new save, %d with a save half made\n", nMoved, nInside);
    CHECK(nMoved > 0 && nInside > 0);
}

// ---- SaveToFile, SaveCharacter, WriteKeyFile ----

std::string g_sHookPath, g_sHookBytes;

void TestSaveToFile() {
    static ::SGAMEDATA tGame;
    static D2UnitStrc tUnit;
    memset((void*)&tGame, 0, sizeof(tGame));
    memset((void*)&tUnit, 0, sizeof(tUnit));
    tGame.nGameType = SGAMETYPE_SINGLEPLAYER;
    char szName[] = "Hero";
    auto Save = [&] { PlayerSave::SaveGameAllGameTypes(&tGame, &tUnit, szName, 0); };
    const std::string sFile = g_sSave + "/Hero.d2s";
    const std::string sFirst = NumberedSave(1), sSecond = NumberedSave(2);
    const uint32_t nCount = PlayerSave::GetReplacedSaveCount();

    g_sGameSave = sFirst;
    Save();
    CHECK(ReadAll(sFile) == sFirst && PlayerSave::GetReplacedSaveCount() == nCount + 1);
    g_sGameSave = sSecond;
    SetFileLimit(1000);
    Save();
    SetFileLimit(RLIM_INFINITY);
    CHECK(ReadAll(sFile) == sFirst && PlayerSave::GetReplacedSaveCount() == nCount + 1 && g_nLogLines == 1);
    PlayerSave::gpfnSaveFileHook = [](const char* szPath, const void* p, uint32_t n) {
        g_sHookPath = szPath;
        g_sHookBytes.assign((const char*)p, n);
    };
    Save();
    PlayerSave::gpfnSaveFileHook = nullptr;
    CHECK(g_sHookBytes == sSecond && g_sHookPath.find("Hero.d2s") != std::string::npos);
    CHECK(ReadAll(sFile) == sFirst && PlayerSave::GetReplacedSaveCount() == nCount + 1);
    Save();
    CHECK(ReadAll(sFile) == sSecond && PlayerSave::GetReplacedSaveCount() == nCount + 2 && g_nLogLines == 1);
}

bool Told(const char* szPart) {
    const char* szText = Phone::TakeFailedSave();
    return szText && strstr(szText, szPart) && strstr(szText, "The last save was not changed.") && !Phone::TakeFailedSave();
}

void TestSaveSizes() {
    static ::SGAMEDATA tGame;
    static D2UnitStrc tUnit;
    memset((void*)&tGame, 0, sizeof(tGame));
    memset((void*)&tUnit, 0, sizeof(tUnit));
    tGame.nGameType = SGAMETYPE_SINGLEPLAYER;
    char szName[] = "Size";
    auto Save = [&] { PlayerSave::SaveGameAllGameTypes(&tGame, &tUnit, szName, 0); };
    const std::string sFile = g_sSave + "/Size.d2s";
    Phone::TakeFailedSave();
    for (size_t n : {0x14f, 8191, 8192, 8193, 9766, D2_SAVE_FILE_MAX - 1, D2_SAVE_FILE_MAX}) {
        g_sGameSave = std::string(n, (char)('a' + n % 7));
        Save();
        CHECK_AT(ReadAll(sFile) == g_sGameSave && !Phone::TakeFailedSave(), n);
    }
    const std::string sLast = g_sGameSave;
    g_sGameSave = std::string(D2_SAVE_FILE_MAX + 1, 'x');
    Save();
    CHECK(ReadAll(sFile) == sLast && !Exists(sFile + ".d2pnew") && Told("too many items"));

    g_sGameSave = std::string(9000, 'y');
    SetFileLimit(8192);
    Save();
    SetFileLimit(RLIM_INFINITY);
    CHECK(ReadAll(sFile) == sLast && !Exists(sFile + ".d2pnew") && Told("writing failed"));
    g_bFailSync = true;
    g_nSyncError = ENOSPC;
    Save();
    g_bFailSync = false;
    g_nSyncError = EIO;
    CHECK(ReadAll(sFile) == sLast && !Exists(sFile + ".d2pnew") && Told("no free space"));
    if (geteuid() != 0) {
        chmod(g_sSave.c_str(), 0555);
        Save();
        chmod(g_sSave.c_str(), 0755);
        CHECK(ReadAll(sFile) == sLast && Told("writing failed"));
    }
    // A good save takes back what was not told yet.
    SetFileLimit(8192);
    Save();
    SetFileLimit(RLIM_INFINITY);
    Save();
    CHECK(ReadAll(sFile) == g_sGameSave && !Phone::TakeFailedSave());
}

void TestSaveCharacter() {
    static D2IniConfigStrc tConfig;
    D2Client::ClientModeInGame::D2IniData_client = &tConfig;
    const std::string sFile = g_sSave + "/Hero.d2s";
    std::string sData(5000, 'c');
    const uint32_t aPrefix[] = {0xaa55aa55, 96};
    memcpy(&sData[0], aPrefix, sizeof(aPrefix));
    D2Game::Save::pRawSaveBuffer = (uint8_t*)&sData[0];
    D2Game::Save::nRawSaveBufferSize = (uint32_t)sData.size();
    const std::string sBefore = ReadAll(sFile);
    SetFileLimit(4999);
    D2Client::GAME::SCmd::SaveCharacter();
    SetFileLimit(RLIM_INFINITY);
    CHECK(!sBefore.empty() && ReadAll(sFile) == sBefore && Told("writing failed"));
    if (geteuid() != 0) {
        chmod(g_sSave.c_str(), 0555);
        D2Client::GAME::SCmd::SaveCharacter();
        chmod(g_sSave.c_str(), 0755);
        CHECK(ReadAll(sFile) == sBefore && Told("writing failed"));
    }
    D2Client::GAME::SCmd::SaveCharacter();
    CHECK(ReadAll(sFile) == sData && !Phone::TakeFailedSave());
    D2Game::Save::pRawSaveBuffer = nullptr;
}

void TestKeyFile() {
    const std::string sKey = g_sSave + "/Hero.key", sDefault = g_sDir + "/default.key";
    for (size_t i = 0; i < sizeof(g_KeyBindingsTable); ++i) {
        ((uint8_t*)g_KeyBindingsTable)[i] = (uint8_t)(i * 7);
    }
    D2Client::UI::CmdTbl::WriteKeyFile();
    const std::string sKeyBytes = ReadAll(sKey), sDefaultBytes = ReadAll(sDefault);
    CHECK(sKeyBytes.size() == 0x476 && sKeyBytes.compare(0, 2, std::string("\x25\0", 2)) == 0);
    CHECK(sDefaultBytes.size() == 0x47a && sDefaultBytes.compare(0, 6, std::string("\x57\x53\x25\0\x7a\x04", 6)) == 0);
    const std::string sTable((const char*)g_KeyBindingsTable, sizeof(g_KeyBindingsTable));
    CHECK(sKeyBytes.substr(2) == sTable && sDefaultBytes.substr(6) == sTable);

    WriteRaw(sKey, "old");
    WriteRaw(sDefault, "old default");
    SetFileLimit(0x475);
    D2Client::UI::CmdTbl::WriteKeyFile();
    CHECK(ReadAll(sKey) == "old" && ReadAll(sDefault) == "old default");
    SetFileLimit(0x479);
    D2Client::UI::CmdTbl::WriteKeyFile();
    SetFileLimit(RLIM_INFINITY);
    CHECK(ReadAll(sKey) == sKeyBytes && ReadAll(sDefault) == "old default");

    // A realm's character has its keys in the realm's folder.
    WriteRaw(sKey, "old");
    strcpy(RealmName, "Realm");
    D2Client::UI::CmdTbl::WriteKeyFile();
    RealmName[0] = 0;
    CHECK(ReadAll(g_sSave + "/Realm/Hero.key") == sKeyBytes && ReadAll(sKey) == "old" && ReadAll(sDefault) == sDefaultBytes);
}

// ---- the automap's .maN file ----

typedef std::tuple<int, int, int> Cell;  // picture, x, y
typedef std::set<Cell> Cells;

struct Entry {
    int nLayer;
    Cells aBlocks[4];
};

Entry MakeEntry(int nLayer, int nSeed, int nCells) {
    Entry t;
    t.nLayer = nLayer;
    for (int nBlock = 0; nBlock < 4; ++nBlock) {
        for (int i = 0; i < nCells + nBlock; ++i) {
            t.aBlocks[nBlock].insert({nSeed + nBlock, nSeed * 50 + i, nBlock * 10 + i % 3});
        }
    }
    return t;
}

uint32_t Word(const std::string& s, size_t nAt) {
    uint32_t n;
    memcpy(&n, &s[nAt], 4);
    return n;
}

// Every offset a list holds; false when one leads outside the file or to an entry it does not hold whole.
bool WalkList(const std::string& s, int nLayer, std::vector<uint32_t>* paOffsets) {
    paOffsets->clear();
    if (s.size() < 400) {
        return true;
    }
    uint32_t nLast = 399;
    for (uint32_t nAt = Word(s, (size_t)nLayer * 4); nAt; nAt = Word(s, nAt)) {
        if (nAt <= nLast || (uint64_t)nAt + 32 > s.size()) {
            return false;
        }
        uint64_t nEnd = (uint64_t)nAt + 32;
        for (int i = 0; i < 4; ++i) {
            nEnd += Word(s, nAt + 16 + (size_t)i * 4);
        }
        if (nEnd > s.size() || Word(s, nAt + 4) != (uint32_t)nLayer) {
            return false;
        }
        paOffsets->push_back(nAt);
        nLast = nAt;
    }
    return true;
}

bool AllListsWhole(const std::string& s) {
    std::vector<uint32_t> aOffsets;
    for (int nLayer = 0; nLayer < 100; ++nLayer) {
        if (!WalkList(s, nLayer, &aOffsets)) {
            return false;
        }
    }
    return true;
}

std::string g_sMap;  // the .ma0 file

void SaveEntry(const Entry& tEntry) {
    D2AutomapLayerStrc tLayer = {};
    tLayer.nLayer = tEntry.nLayer;
    Map::SwitchLayer(&tLayer);
    D2AutomapCellStrc** apTrees[] = {&tLayer.pFloors, &tLayer.pWalls, &tLayer.pObjects, &tLayer.pExtras};
    for (int i = 0; i < 4; ++i) {
        for (const Cell& t : tEntry.aBlocks[i]) {
            Map::AddCellByCoords((int16_t)std::get<0>(t), (int16_t)std::get<1>(t), (int16_t)std::get<2>(t), apTrees[i], 0);
        }
    }
    Map::SwitchLayer(nullptr);
}

void Collect(const D2AutomapCellStrc* p, Cells* paCells) {
    if (p) {
        Collect(p->pLess, paCells);
        paCells->insert({p->nCellNo, p->xPixel, p->yPixel});
        Collect(p->pMore, paCells);
    }
}

// What the game shows of a layer: all four blocks' cells, whose pictures differ.
Cells LoadCells(int nLayer) {
    D2AutomapLayerStrc tLayer = {};
    tLayer.nLayer = nLayer;
    Map::SwitchLayer(&tLayer);
    Cells aCells;
    for (const D2AutomapCellStrc* p : {tLayer.pFloors, tLayer.pWalls, tLayer.pObjects, tLayer.pExtras}) {
        Collect(p, &aCells);
    }
    Map::SwitchLayer(nullptr);
    return aCells;
}

Cells CellsOf(std::initializer_list<const Entry*> apEntries) {
    Cells aAll;
    for (const Entry* p : apEntries) {
        for (const Cells& a : p->aBlocks) {
            aAll.insert(a.begin(), a.end());
        }
    }
    return aAll;
}

const Entry g_tA = MakeEntry(3, 10, 4), g_tB = MakeEntry(5, 20, 3), g_tC = MakeEntry(3, 30, 5), g_tNew = MakeEntry(3, 40, 6);
std::string g_sImage;  // A, B and C, all linked

std::string g_sAtSync;

void TestMapOrder() {
    unlink(g_sMap.c_str());
    g_sLog.clear();
    SaveEntry(g_tA);
    CHECK(AllListsWhole(ReadAll(g_sMap)) && LoadCells(3) == CellsOf({&g_tA}));
    SaveEntry(g_tB);
    SaveEntry(g_tC);
    g_sImage = ReadAll(g_sMap);
    std::vector<uint32_t> aThree, aFive;
    CHECK(WalkList(g_sImage, 3, &aThree) && WalkList(g_sImage, 5, &aFive) && AllListsWhole(g_sImage));
    CHECK(aThree.size() == 2 && aFive.size() == 1 && aThree[0] == 400 && aThree[0] < aFive[0] && aFive[0] < aThree[1]);
    CHECK(LoadCells(3) == CellsOf({&g_tA, &g_tC}) && LoadCells(5) == CellsOf({&g_tB}) && LoadCells(4).empty());

    // At the fsync the whole entry is there and nothing leads to it; one write of the link follows, and that is all.
    g_pfnAtSync = [] { g_sAtSync = ReadAll(g_sMap); };
    g_sLog.clear();
    SaveEntry(g_tNew);
    g_pfnAtSync = nullptr;
    const std::string sAfter = ReadAll(g_sMap);
    CHECK(g_sAtSync.size() == sAfter.size() && g_sAtSync.compare(0, g_sImage.size(), g_sImage) == 0);
    CHECK(g_sLog == "wwwwwsw" && g_nLastWrite == 4);
    std::string sLinked = g_sAtSync;
    const uint32_t nLink = (uint32_t)g_sImage.size();
    memcpy(&sLinked[aThree[1]], &nLink, 4);
    CHECK(sAfter == sLinked && LoadCells(3) == CellsOf({&g_tA, &g_tC, &g_tNew}));

    // Bytes the disk did not take are not linked.
    WriteRaw(g_sMap, g_sImage);
    g_bFailSync = true;
    SaveEntry(g_tNew);
    g_bFailSync = false;
    CHECK(ReadAll(g_sMap).compare(0, g_sImage.size(), g_sImage) == 0 && LoadCells(3) == CellsOf({&g_tA, &g_tC}));
}

// 0.1.1 linked an entry, then wrote it: g_sImage cut anywhere is what a kill of it left.
void TestMapCut() {
    std::vector<uint32_t> aThree, aFive;
    WalkList(g_sImage, 3, &aThree);
    WalkList(g_sImage, 5, &aFive);
    const Entry tSeven = MakeEntry(7, 50, 5);
    const int nAllocs = g_nAllocs, nFiles = OpenFiles();
    for (size_t n = 0; n <= g_sImage.size(); ++n) {
        WriteRaw(g_sMap, g_sImage.substr(0, n));
        Cells aWantThree = n == g_sImage.size() ? CellsOf({&g_tA, &g_tC}) : n >= aFive[0] ? CellsOf({&g_tA}) : Cells();
        Cells aWantFive = n >= aThree[1] ? CellsOf({&g_tB}) : Cells();
        CHECK_AT(LoadCells(3) == aWantThree && LoadCells(5) == aWantFive, n);
        // The next save, of another layer, must not fill in what was cut off.
        SaveEntry(tSeven);
        CHECK_AT(AllListsWhole(ReadAll(g_sMap)), n);
        CHECK_AT(LoadCells(3) == aWantThree && LoadCells(5) == aWantFive && LoadCells(7) == CellsOf({&tSeven}), n);
        CHECK_AT(g_nAllocs == nAllocs && OpenFiles() == nFiles, n);
    }
    printf(".maN: cut at each of %zu bytes\n", g_sImage.size() + 1);

    // A list that runs back into itself ends.
    std::string sLoop = g_sImage;
    const uint32_t nBack = aThree[0];
    memcpy(&sLoop[aThree[1]], &nBack, 4);
    WriteRaw(g_sMap, sLoop);
    CHECK(LoadCells(3) == CellsOf({&g_tA}));
    SaveEntry(g_tNew);
    CHECK(AllListsWhole(ReadAll(g_sMap)) && LoadCells(3) == CellsOf({&g_tA, &g_tNew}));
}

void TestMapFullDisk() {
    WriteRaw(g_sMap, g_sImage);
    SaveEntry(g_tNew);
    const std::string sFull = ReadAll(g_sMap);
    for (size_t nLimit = 400; nLimit <= sFull.size(); ++nLimit) {
        WriteRaw(g_sMap, g_sImage);
        SetFileLimit(nLimit);
        SaveEntry(g_tNew);
        SetFileLimit(RLIM_INFINITY);
        const std::string s = ReadAll(g_sMap);
        CHECK_AT(AllListsWhole(s) && s.compare(400, g_sImage.size() - 400, g_sImage, 400, std::string::npos) == 0
                     || nLimit == sFull.size(), nLimit);
        CHECK_AT(LoadCells(3) == (nLimit == sFull.size() ? CellsOf({&g_tA, &g_tC, &g_tNew}) : CellsOf({&g_tA, &g_tC})), nLimit);
        // With room again the entry goes where the part of it went.
        if (nLimit < sFull.size()) {
            SaveEntry(g_tNew);
            CHECK_AT(ReadAll(g_sMap) == sFull, nLimit);
        }
    }
    // The first table too: 24 bytes are the .map file's.
    unlink(g_sMap.c_str());
    SaveEntry(g_tA);
    const size_t nFirst = ReadAll(g_sMap).size();
    for (size_t nLimit = 24; nLimit <= nFirst; ++nLimit) {
        unlink(g_sMap.c_str());
        SetFileLimit(nLimit);
        SaveEntry(g_tA);
        SetFileLimit(RLIM_INFINITY);
        const std::string s = ReadAll(g_sMap);
        CHECK_AT(s.size() <= nLimit && AllListsWhole(s), nLimit);
        CHECK_AT(LoadCells(3) == (nLimit == nFirst ? CellsOf({&g_tA}) : Cells()), nLimit);
    }
}

// Any read of the loader finding the end of the file too early: no halt, no buffer or handle left.
void TestMapShortRead() {
    const int nAllocs = g_nAllocs, nFiles = OpenFiles();
    int nRead = 0;
    for (bool bAll = false; !bAll; ++nRead) {
        WriteRaw(g_sMap, g_sImage);
        g_nReadsLeft = nRead;
        const Cells aGot = LoadCells(3);
        bAll = g_nReadsLeft >= 0;
        g_nReadsLeft = -1;
        const Cells aAll = CellsOf({&g_tA, &g_tC});
        CHECK_AT(std::includes(aAll.begin(), aAll.end(), aGot.begin(), aGot.end()) && (aGot == aAll) == bAll, nRead);
        CHECK_AT(g_nAllocs == nAllocs && OpenFiles() == nFiles, nRead);
    }
    CHECK(nRead == 13);  // .map, the table, a header and four blocks twice, and the round that reads them all
}

void TestMapKill() {
    int nMoved = 0, nInside = 0;
    for (int nKill = 0; nKill < 100; ++nKill) {
        WriteRaw(g_sMap, g_sImage);
        KillWhile([](uint32_t i) { SaveEntry(MakeEntry(i % 2 ? 3 : 5, 60 + (int)i % 100, 1 + (int)i % 40)); }, 0);
        const std::string s = ReadAll(g_sMap);
        CHECK_AT(AllListsWhole(s), nKill);
        std::vector<uint32_t> aThree, aFive;
        WalkList(s, 3, &aThree);
        WalkList(s, 5, &aFive);
        const Cells aGot = LoadCells(3), aOld = CellsOf({&g_tA, &g_tC});
        CHECK_AT(aThree.size() >= 2 && aFive.size() >= 1 && std::includes(aGot.begin(), aGot.end(), aOld.begin(), aOld.end()), nKill);
        nMoved += aThree.size() + aFive.size() > 3;
        // The last entry linked is not the last in the file: the kill came before the link.
        const uint32_t nLast = std::max(aThree.back(), aFive.back());
        nInside += nLast + 32 + Word(s, nLast + 16) + Word(s, nLast + 20) + Word(s, nLast + 24) + Word(s, nLast + 28) < s.size();
    }
    printf(".maN: 100 kills, %d after a new entry, %d before its link\n", nMoved, nInside);
    CHECK(nMoved > 0 && nInside > 0);
}

}  // namespace

int main() {
    setvbuf(stdout, nullptr, _IOLBF, 0);
    signal(SIGXFSZ, SIG_IGN);
    char aCwd[PATH_MAX];
    std::string sTmp = std::string(getcwd(aCwd, sizeof(aCwd)) ? aCwd : "/tmp") + "/safewriteXXXXXX";
    if (!mkdtemp(&sTmp[0])) {
        perror("mkdtemp");
        return 2;
    }
    setenv("D2_INSTALL_DIR", (sTmp + "/install").c_str(), 1);
    char szSave[MAX_PATH];
    Fog::Source::SFile::GetAndCreateSavePath(szSave, sizeof(szSave));
    g_sDir = sTmp + "/install";
    g_sSave = szSave + 2;
    std::replace(g_sSave.begin(), g_sSave.end(), '\\', '/');
    g_sSave.pop_back();
    CHECK(g_sSave.compare(0, sTmp.size(), sTmp) == 0);
    g_sMap = g_sSave + "/Hero.ma0";

    TestReplace();
    TestReplaceSave();
    TimeReplace();
    TestKillReplace();
    TestSaveToFile();
    TestSaveSizes();
    TestSaveCharacter();
    TestKeyFile();

    static D2Game_Line0x546 tMapGame = {1234, 1};
    D2Client::GAME::Game::D2GameGame0x546 = &tMapGame;
    std::fill_n(Map::nAutoMapDC6FrameCount, 4, 1000);
    g_bFastSync = true;
    TestMapOrder();
    TestMapCut();
    TestMapFullDisk();
    TestMapShortRead();
    g_bFastSync = false;
    TestMapKill();

    printf("%d checks, %d failures\n", g_nChecks, g_nFailures);
    if (g_nFailures == 0) {
        (void)system(("rm -rf '" + sTmp + "'").c_str());
    }
    return g_nFailures ? 1 : 0;
}

#endif  // !defined(_WIN32) && D2_BACKEND_POSIX
