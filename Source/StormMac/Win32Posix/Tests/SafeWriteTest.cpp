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
#include "Source/D2Common/DataTbls/ItemTbls.h"
#include "Source/D2Common/Inventory/Inventory.h"
#include "Source/D2Common/Items/Items.h"
#include "Source/D2Common/Path/DynamicPath.h"
#include "Source/D2Game/Game/Clients.h"
#include "Source/D2Game/Game/Server.data.h"
#include "Source/D2Game/Items/ItemMode.h"
#include "Source/D2Game/Player/PlayerSave.h"
#include "Source/D2Game/Player/PlayerSave2.h"
#include "Source/D2Game/Player/SharedStash.h"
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
bool g_bFailFolderSync = false;
bool g_bFailRename = false;
int g_nRenamesLeft = -1;         // renames until the disk is full
int g_nRenameError = EIO;
bool g_bChoppyWrite = false;    // every other write is interrupted, the rest take 1000 bytes at most
int g_nReadsLeft = -1;          // reads until one finds the end of the file
int g_nReadFailsIn = -1;        // reads until one fails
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

time_t g_nNow = 0;  // what the game's clock says; 0: the real one

extern "C" time_t time(time_t* pn) noexcept {
    const time_t n = g_nNow ? g_nNow : (time_t)syscall(SYS_time, nullptr);
    if (pn) {
        *pn = n;
    }
    return n;
}

extern "C" ssize_t read(int fd, void* p, size_t n) {
    if (g_nReadFailsIn >= 0 && g_nReadFailsIn-- == 0) {
        errno = EIO;
        return -1;
    }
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
    if (g_bFailSync || (bFolder && g_bFailFolderSync)) {
        errno = g_nSyncError;
        return -1;
    }
    return g_bFastSync ? 0 : (int)syscall(SYS_fsync, fd);
}

#undef rename
extern "C" int rename(const char* szOld, const char* szNew) noexcept {
    g_sLog += 'n';
    if (g_bFailRename || g_nRenamesLeft == 0) {
        errno = g_nRenameError;
        return -1;
    }
    g_nRenamesLeft -= g_nRenamesLeft > 0;
    return (int)syscall(SYS_renameat2, AT_FDCWD, szOld, AT_FDCWD, szNew, 0);
}

// ---- stand-ins for the game ----

namespace {
int g_nAllocs = 0;
int g_nLogLines = 0;
std::string g_sGameSave;  // what CreateSaveFile makes
char g_szCharName[32];    // whose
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
char* __fastcall GetCharName(D2ClientStrc*) { return g_szCharName; }
uint32_t __fastcall GetCharacterStatus(D2ClientStrc*) { return 0; }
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
// No item is reached: the player has no inventory here.
namespace D2Common::INVENTORY::Inventory {
D2UnitStrc* __stdcall GetFirstItem(D2InventoryStrc*) { return nullptr; }
D2UnitStrc* __stdcall GetNextItem(D2UnitStrc*) { return nullptr; }
}  // namespace D2Common::INVENTORY::Inventory
static D2DataTableTxtStrc g_tNoTables;
namespace D2Common::ITEMS::Items {
D2DataTableTxtStrc* sgptDataTable = &g_tNoTables;
eInventoryPage __stdcall GetContainingInventoryPage(D2UnitStrc*) { return INVPAGE_None; }
uint32_t __stdcall GetItemsTxtCode(D2UnitStrc*) { return 0; }
void __stdcall GetItemsTxtWidthAndHeight(D2UnitStrc*, char*, char*, char*, int32_t) {}
int32_t __stdcall SerializeItem(D2UnitStrc*, uint8_t*, size_t, D2StatListExStrc*, BOOL, BOOL) { return 0; }
}  // namespace D2Common::ITEMS::Items
namespace D2Common::PATH::DynamicPath {
int32_t __stdcall GetXPos(D2DynamicPathStrc*) { return 0; }
int32_t __stdcall GetYPos(D2DynamicPathStrc*) { return 0; }
}  // namespace D2Common::PATH::DynamicPath
namespace D2Common::DATATBLS::ItemTbls {
D2ItemsTableStrc* __stdcall ItemsGetSize() {
    static D2ItemsTableStrc tNone;
    return &tNone;
}
D2ItemsTxt* __stdcall ItemsGetLine(uint32_t) { return nullptr; }
}  // namespace D2Common::DATATBLS::ItemTbls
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
    const double nMs = std::min(std::max(g_nReplaceMs, 0.1), 1000.0) * 3 * (rand() % 1000) / 1000;
    struct timespec tWait = {(time_t)(nMs / 1000), (long)(nMs * 1000) % 1000000 * 1000};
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
    strcpy(g_szCharName, szName);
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
    return szText && strstr(szText, szPart) && strstr(szText, " was not saved at ") && !Phone::TakeFailedSave();
}

void TestSaveSizes() {
    static ::SGAMEDATA tGame;
    static D2UnitStrc tUnit;
    memset((void*)&tGame, 0, sizeof(tGame));
    memset((void*)&tUnit, 0, sizeof(tUnit));
    tGame.nGameType = SGAMETYPE_SINGLEPLAYER;
    char szName[] = "Size";
    strcpy(g_szCharName, szName);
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

// ---- the character and the shared stash ----

namespace SharedStash = D2Game::PLAYER::SharedStash;

StashFile::Stash StashOn(const std::string& sFile) {
    const std::string s = ReadAll(sFile);
    StashFile::Stash t;
    CHECK(StashFile::Parse(StashFile::Bytes(s.begin(), s.end()), "", StashFile::Kind::Softcore, &t) == StashFile::State::Whole);
    return t;
}

std::string StashWithGold(uint32_t nGold) {
    StashFile::Stash t;
    t.nGold = nGold;
    StashFile::Bytes a;
    CHECK(StashFile::Build(t, "", StashFile::Kind::Softcore, &a));
    return std::string(a.begin(), a.end());
}

// The one text there is, or "-".
std::string Heard() {
    const char* szText = Phone::TakeFailedSave();
    return szText ? szText : "-";
}

void TestSavePair() {
    static ::SGAMEDATA tGame;
    static D2UnitStrc tUnit;
    memset((void*)&tGame, 0, sizeof(tGame));
    memset((void*)&tUnit, 0, sizeof(tUnit));
    tGame.nGameType = SGAMETYPE_SINGLEPLAYER;
    tGame.bExpansion = 1;
    char szName[] = "Pair";
    strcpy(g_szCharName, szName);
    const std::string sFile = g_sSave + "/Pair.d2s", sStash = g_sSave + "/SharedStash-Softcore.d2pstash";
    const auto Save = [&](uint32_t i) {
        g_sGameSave = NumberedSave(i);
        const uint32_t nCount = PlayerSave::GetReplacedSaveCount();
        PlayerSave::SaveGameAllGameTypes(&tGame, &tUnit, szName, 0);
        return PlayerSave::GetReplacedSaveCount() == nCount + 1;
    };
    const auto Has = [&](uint32_t i) { return ReadAll(sFile) == NumberedSave(i); };
    const auto SetGold = [&](uint32_t n) {
        SharedStash::StashOf(&tUnit)->nGold = n;
        SharedStash::NoteChanged(&tUnit);
    };

    // Without a stash: the character alone, and the bytes on the disk are the game's.
    CHECK(!SharedStash::StashOf(&tUnit) && !SharedStash::HasChanged(&tUnit) && Save(1) && Has(1) && !Exists(sStash));
    // A file system that can't sync a folder saves as well.
    g_bFailFolderSync = true;
    g_nSyncError = EINVAL;
    CHECK(Save(2) && Has(2) && Heard() == "-");
    g_bFailFolderSync = false;
    g_nSyncError = EIO;

    // Both.
    CHECK(SharedStash::Begin(&tGame, &tUnit, StashFile::State::Missing, {}, {}));
    CHECK(Save(3) && Has(3) && !Exists(sStash));
    SetGold(100);
    CHECK(SharedStash::HasChanged(&tUnit) && Save(4) && Has(4) && StashOn(sStash).nGold == 100 && !SharedStash::HasChanged(&tUnit));
    // Unchanged: the stash is not touched, whoever wrote it.
    WriteRaw(sStash, StashWithGold(7));
    CHECK(Save(5) && Has(5) && StashOn(sStash).nGold == 7 && Heard() == "-");

    // Changed outside: a copy of that is kept, ours is written in the same save, and the player hears it.
    SetGold(200);
    CHECK(Save(6) && Has(6) && StashOn(sStash).nGold == 200 && !SharedStash::HasChanged(&tUnit));
    CHECK(Heard() == StashWire::Words(StashWire::kTextStashKept) && Heard() == "-");
    CHECK(system(("grep -qF \"$(printf '\\007')\" '" + g_sSave + "'/SharedStash-Changed-Softcore-*").c_str()) == 0);
    // At the title menu it is told once more.
    Phone::NoteMenu();
    CHECK(Heard() == StashWire::Words(StashWire::kTextStashKept) && Heard() == "-");
    Phone::NoteOpened();
    CHECK(Save(7) && Has(7) && Heard() == "-");

    // A failed pair: both old, told, and still to be saved.
    SetGold(300);
    g_bFailSync = true;
    g_nSyncError = ENOSPC;
    CHECK(!Save(8));
    g_bFailSync = false;
    g_nSyncError = EIO;
    CHECK(Has(7) && StashOn(sStash).nGold == 200 && SharedStash::HasChanged(&tUnit) && Told("no free space"));
    CHECK(Save(9) && Has(9) && StashOn(sStash).nGold == 300 && !SharedStash::HasChanged(&tUnit));

    // Safe but not finished: it counts, and the full phone is told once.
    g_nRenameError = ENOSPC;
    for (uint32_t i : {10u, 11u}) {
        SetGold(300 + i);
        bool bSafe = false;
        for (int nLeft = 1; nLeft < 20 && !bSafe; ++nLeft) {  // the first that is enough for the save, but not to finish it
            g_nRenamesLeft = nLeft;
            bSafe = Save(i);
        }
        g_nRenamesLeft = -1;
        CHECK_AT(bSafe && !SharedStash::HasChanged(&tUnit) && Exists(g_sSave + "/SharedStash-Pending-Softcore.d2pstash"), i);
        CHECK_AT(Heard() == (i == 10 ? "Phone is full. The last save is kept and finished when there is space." : "-"), i);
    }
    g_nRenameError = EIO;
    // That unfinished save is of this character, whose file somebody changes: kept as well.
    WriteRaw(sFile, "somebody else's");
    SetGold(400);
    CHECK(Save(12) && Has(12) && StashOn(sStash).nGold == 400 && !SharedStash::HasChanged(&tUnit));
    CHECK(Heard() == "Pair was changed outside the game. A copy was kept." && Heard() == "-");

    // Too large: refused before anything is written.
    g_sGameSave = std::string(D2_SAVE_FILE_MAX + 1, 'x');
    SetGold(500);
    PlayerSave::SaveGameAllGameTypes(&tGame, &tUnit, szName, 0);
    CHECK(Has(12) && StashOn(sStash).nGold == 400 && SharedStash::HasChanged(&tUnit) && Told("too many items"));

    // Closed tabs never write the stash.
    for (StashFile::State e : {StashFile::State::Damaged, StashFile::State::TooNew, StashFile::State::NotNow}) {
        CHECK(SharedStash::Begin(&tGame, &tUnit, e, {}, {}) && !SharedStash::StashOf(&tUnit));
        SharedStash::NoteChanged(&tUnit);
        CHECK(Save(13) && Has(13) && StashOn(sStash).nGold == 400);
    }
    SharedStash::End(&tUnit);
    CHECK(!SharedStash::HasChanged(&tUnit) && Save(14) && Has(14) && StashOn(sStash).nGold == 400);
    Phone::NoteMenu();
    while (Phone::TakeFailedSave()) {
    }
    Phone::NoteOpened();
}

// A save waits, not finished, and one of its two files is changed outside. The next save fails somewhere. The one after it has to
// write both again, or what moved between them since is lost or there twice.
void TestSavePairPutAside() {
    static ::SGAMEDATA tGame;
    static D2UnitStrc tUnit;
    memset((void*)&tGame, 0, sizeof(tGame));
    memset((void*)&tUnit, 0, sizeof(tUnit));
    tGame.nGameType = SGAMETYPE_SINGLEPLAYER;
    tGame.bExpansion = 1;
    char szName[] = "Aside";
    strcpy(g_szCharName, szName);
    const std::string sFile = g_sSave + "/Aside.d2s", sStash = g_sSave + "/SharedStash-Softcore.d2pstash";
    const auto Save = [&](uint32_t i) {
        g_sGameSave = NumberedSave(i);
        const uint32_t nCount = PlayerSave::GetReplacedSaveCount();
        PlayerSave::SaveGameAllGameTypes(&tGame, &tUnit, szName, 0);
        return PlayerSave::GetReplacedSaveCount() == nCount + 1;
    };
    const auto SetGold = [&](uint32_t n) {
        SharedStash::StashOf(&tUnit)->nGold = n;
        SharedStash::NoteChanged(&tUnit);
    };
    g_bFastSync = true;
    int aRefused[3] = {};
    for (const std::string& sChanged : {sStash, sFile}) {
        for (int nKind = 0; nKind < 3; ++nKind) {
            for (int nAt = 0; nAt < (nKind == 1 ? 1 : 16); ++nAt) {
                const long nCase = (sChanged == sFile ? 1000 : 0) + nKind * 100 + nAt;
                CHECK(system(("rm -rf '" + g_sSave + "'/SharedStash*").c_str()) == 0);
                SharedStash::Begin(&tGame, &tUnit, StashFile::State::Missing, {}, {});
                SetGold(10);
                CHECK_AT(Save(1), nCase);
                SetGold(20);
                g_nRenameError = ENOSPC;
                bool bSafe = false;
                for (int nLeft = 1; nLeft < 20 && !bSafe; ++nLeft) {
                    g_nRenamesLeft = nLeft;
                    bSafe = Save(2);
                }
                g_nRenamesLeft = -1;
                CHECK_AT(bSafe && !SharedStash::HasChanged(&tUnit), nCase);
                WriteRaw(sChanged, sChanged == sFile ? "somebody else's" : StashWithGold(7));

                (nKind == 0 ? g_nReadFailsIn : g_nRenamesLeft) = nKind == 1 ? -1 : nAt;
                g_bFailFolderSync = nKind == 1;
                aRefused[nKind] += !Save(3);
                g_nReadFailsIn = g_nRenamesLeft = -1;
                g_bFailFolderSync = false;
                g_nRenameError = EIO;

                CHECK_AT(Save(4) && ReadAll(sFile) == NumberedSave(4) && StashOn(sStash).nGold == 20 && !SharedStash::HasChanged(&tUnit), nCase);
                SharedStash::End(&tUnit);
            }
        }
    }
    CHECK(aRefused[0] > 0 && aRefused[1] > 0 && aRefused[2] > 0);
    g_bFastSync = false;
    CHECK(system(("rm -rf '" + g_sSave + "'/SharedStash* '" + sFile + "'").c_str()) == 0);
    Phone::NoteMenu();
    while (Phone::TakeFailedSave()) {
    }
    Phone::NoteOpened();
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

// ---- told at the next start ----

// 2026-12-24 14:20:00 UTC.
constexpr time_t kXmasEve = 1798122000;

bool SaveAs(const char* szName, size_t nSize) {
    static ::SGAMEDATA tGame;
    static D2UnitStrc tUnit;
    tGame.nGameType = SGAMETYPE_SINGLEPLAYER;
    g_sGameSave = std::string(nSize, 's');
    char szCopy[32];
    snprintf(szCopy, sizeof(szCopy), "%s", szName);
    strcpy(g_szCharName, szCopy);
    const uint32_t nCount = PlayerSave::GetReplacedSaveCount();
    PlayerSave::SaveGameAllGameTypes(&tGame, &tUnit, szCopy, 0);
    return PlayerSave::GetReplacedSaveCount() != nCount;
}

// What a guest of another phone's game does with the save it is sent.
void SaveAsGuest(const char* szName) {
    static D2IniConfigStrc tConfig;
    D2Client::ClientModeInGame::D2IniData_client = &tConfig;
    std::string sData(5000, 'g');
    const uint32_t aPrefix[] = {0xaa55aa55, 96};
    memcpy(&sData[0], aPrefix, sizeof(aPrefix));
    D2Game::Save::pRawSaveBuffer = (uint8_t*)&sData[0];
    D2Game::Save::nRawSaveBufferSize = (uint32_t)sData.size();
    snprintf(D2Game::Save::szSaveCharacterName, sizeof(D2Game::Save::szSaveCharacterName), "%s", szName);
    D2Client::GAME::SCmd::SaveCharacter();
    D2Game::Save::pRawSaveBuffer = nullptr;
}

// One process of the game, as a list of steps; prints what the player is shown, one text to a line.
int PhoneChild(int nSteps, char** aszSteps) {
    signal(SIGXFSZ, SIG_IGN);
    g_nNow = kXmasEve + 15 * 60;
    for (int i = 0; i < nSteps; ++i) {
        const std::string sStep = aszSteps[i], sWhat = sStep.substr(0, sStep.find(':'));
        const std::string sArg = sStep.size() > sWhat.size() ? sStep.substr(sWhat.size() + 1) : "";
        if (sWhat == "at") {
            g_nNow = kXmasEve + atol(sArg.c_str()) * 60;
        } else if (sWhat == "start") {
            Phone::NoteStarting();
        } else if (sWhat == "load") {
            Phone::NoteLoading(sArg.c_str(), "", 0);
        } else if (sWhat == "world") {
            Phone::NoteOpened();
        } else if (sWhat == "save") {
            if (!SaveAs(sArg.c_str(), 1000)) {
                return 4;
            }
        } else if (sWhat == "try") {  // on whatever disk there is
            SaveAs(sArg.c_str(), 1000);
        } else if (sWhat == "stop") {  // the file can't grow
            SetFileLimit(500);
            SaveAs(sArg.c_str(), 1000);
            SetFileLimit(RLIM_INFINITY);
        } else if (sWhat == "full" || sWhat == "guest") {  // not even the note can be synced
            g_bFailSync = true;
            g_nSyncError = ENOSPC;
            sWhat == "full" ? (void)SaveAs(sArg.c_str(), 1000) : SaveAsGuest(sArg.c_str());
            g_bFailSync = false;
        } else if (sWhat == "large") {
            SaveAs(sArg.c_str(), D2_SAVE_FILE_MAX + 1);
        } else if (sWhat == "menu" || sWhat == "game") {
            if (sWhat == "menu") {
                Phone::NoteMenu();
            }
            const char* szText = sWhat == "menu" ? Phone::TakeMenuText() : Phone::TakeFailedSave();
            printf("%s\n", szText ? szText : "-");
        } else if (sWhat == "refused") {
            Phone::NoteRefused(atoi(sArg.c_str()));
        } else if (sWhat == "kill") {
            fflush(stdout);
            kill(getpid(), SIGKILL);
        } else {
            return 5;
        }
    }
    return 0;
}

// Runs PhoneChild in a new process and returns what it printed.
std::string Play(const std::string& sSteps, const char* szMod = "") {
    const std::string sCommand = std::string("exec env TZ=UTC D2_MOD=") + szMod + " /proc/" + std::to_string(getpid()) + "/exe phone " + sSteps;
    FILE* pPipe = popen(sCommand.c_str(), "r");
    std::string s;
    char aBuf[512];
    size_t n;
    while (pPipe && (n = fread(aBuf, 1, sizeof(aBuf), pPipe)) > 0) {
        s.append(aBuf, n);
    }
    const int nStatus = pPipe ? pclose(pPipe) : -1;
    const bool bKilled = WIFSIGNALED(nStatus) && WTERMSIG(nStatus) == SIGKILL;
    const bool bWantsKill = sSteps.find("kill") != std::string::npos;
    CHECK(bWantsKill ? bKilled : nStatus == 0);
    return s;
}

void CheckPlay(const std::string& sGot, const std::string& sWant, int nLine) {
    Check(sGot == sWant, ("got \"" + sGot + "\" wanted \"" + sWant + "\"").c_str(), nLine);
}
#define PLAY(want, ...) CheckPlay(Play(__VA_ARGS__), want, __LINE__)

int LinesOf(const std::string& s, size_t nWidth) {
    int nLines = 1;
    size_t nLine = 0;
    for (size_t nAt = 0; nAt < s.size();) {
        const size_t nEnd = std::min(s.find(' ', nAt), s.size()), nWord = nEnd - nAt;
        if (nWord > nWidth) {
            return 99;
        }
        if (nLine != 0 && nLine + 1 + nWord > nWidth) {
            ++nLines;
            nLine = 0;
        }
        nLine += nWord + (nLine != 0);
        nAt = nEnd + 1;
    }
    return nLines;
}

void TestToldAtNextStart() {
    const std::string sMods = g_sDir + "/Mods", sNote = sMods + "/lastsave.-", sModNote = sMods + "/lastsave.median";
    const std::string sBram = "Bram was not saved at 14:32: no free space. Last save: 14:20.\n";
    const std::string sFail = "start menu load:Bram world at:0 save:Bram at:12 full:Bram ";

    // Made once and beside games.ini; a kill right after the failure; told once.
    CHECK(!Exists(sNote));
    PLAY("-\n", "start menu");
    CHECK(Exists(sNote));
    const size_t nSize = ReadAll(sNote).size();
    PLAY("-\n", sFail + "kill");
    CHECK(nSize > 0 && ReadAll(sNote).size() == nSize);
    PLAY(sBram, "start menu");
    PLAY("-\n", "start menu");
    // A start that ends before its menu tells nobody.
    PLAY("-\n", sFail + "kill");
    PLAY("", "start kill");
    PLAY("", "start");
    PLAY(sBram + "-\n", "start menu menu");
    // Shown in the game is not told: the character is still not saved. The same game's title menu tells it too.
    PLAY("-\n" + sBram + "-\n", sFail + "game game kill");
    PLAY(sBram, "start menu");
    PLAY("-\n" + sBram + sBram + "-\n", sFail + "game menu menu");
    PLAY("-\n", "start menu");
    // A good save ends it.
    PLAY("-\n-\n", sFail + "save:Bram game kill");
    PLAY("-\n", "start menu");
    // Another day, and no good save that is known, or only another character's.
    PLAY("-\n", "start menu at:0 save:Bram at:1445 full:Bram kill");
    PLAY("Bram was not saved at 14:25: no free space. Last save: 24 Dec 14:20.\n", "at:1446 start menu");
    PLAY("-\n", "start menu at:0 save:Anna at:12 stop:Bram kill");
    PLAY("Bram was not saved at 14:32: writing failed.\n", "start menu");
    // Told on another day than the failure's.
    PLAY("-\n", sFail + "kill");
    PLAY("Bram was not saved on 24 Dec 14:32: no free space. Last save: 14:20.\n", "at:1445 start menu");
    PLAY("-\n", "start menu at:0 save:Bram at:1445 full:Bram kill");
    PLAY("Bram was not saved on 25 Dec 14:25: no free space. Last save: 24 Dec.\n", "at:2885 start menu");
    // A refused character comes first and takes nothing from the failure.
    const std::string sRefused = "This character could not be loaded. The file was not changed.\n";
    PLAY("-\n" + sRefused + sBram + "-\n", sFail + "load:Bram refused:9 menu menu menu", "median");
    PLAY("-\n" + sRefused, sFail + "load:Bram refused:9 menu kill", "median");
    PLAY(sBram, "start menu", "median");
    PLAY("-\nThis character seems to be from another game. The file was not changed.\n-\n", "start menu load:Bram refused:3 menu menu", "median");
    // The last good save is known over a start.
    PLAY("-\n", "start menu at:0 save:Bram kill");
    PLAY("-\n", "start menu at:12 large:Bram kill");
    PLAY("Bram was not saved at 14:32: too many items. Last save: 14:20.\n", "start menu");

    // A guest's own character, after a single player game of another; nothing loads it here.
    PLAY("-\n-\n", "start menu at:0 load:Bram world save:Bram menu world at:12 guest:Cora kill");
    PLAY("Cora was not saved at 14:32: no free space.\n", "start menu");
    PLAY("-\n-\nCora was not saved at 14:32: no free space.\n", "start menu load:Bram menu world at:12 guest:Cora game kill");
    PLAY("Cora was not saved at 14:32: no free space.\n", "start menu");

    // Each reason with the longest name in the title menu's box.
    for (const char* sz : {"full", "stop", "large"}) {
        PLAY("-\n", std::string("start menu at:0 save:Mwmwmwmwmwmwmwm at:1452 ") + sz + ":Mwmwmwmwmwmwmwm kill");
        const std::string sText = Play("at:1453 start menu");
        Check(sText.find("Last save: 24 Dec 14:20.") != std::string::npos && LinesOf(sText.substr(0, sText.size() - 1), 22) <= 4,
              sText.c_str(), __LINE__);
        for (const char* szFailed : {"1452", "12"}) {
            PLAY("-\n", std::string("start menu at:0 save:Mwmwmwmwmwmwmwm at:") + szFailed + " " + sz + ":Mwmwmwmwmwmwmwm kill");
            const std::string sLater = Play("at:2890 start menu");
            Check(sLater.find(" was not saved on 2") != std::string::npos && sLater.find("Last save: ") != std::string::npos &&
                      LinesOf(sLater.substr(0, sLater.size() - 1), 22) <= 4, sLater.c_str(), __LINE__);
        }
    }

    // Diablo II and a mod apart.
    PLAY("-\n", "start menu", "median");
    PLAY("-\n", sFail + "kill", "median");
    PLAY("-\n", "start menu");
    PLAY(sBram, "start menu", "median");
    PLAY("-\n", "start menu", "median");
    CHECK(Exists(sModNote));

    // A damaged note is no failure and stops no start, and the next save makes it whole again.
    PLAY("-\n", sFail + "kill");
    const std::string sGood = ReadAll(sNote);
    for (size_t i = 0; i < sGood.size(); ++i) {
        std::string sBad = sGood;
        sBad[i] ^= 1;
        WriteRaw(sNote, sBad);
        if (i % 7 == 0) {
            PLAY("-\n", "start menu");
        }
    }
    for (const std::string& sBad : {std::string(), sGood.substr(0, 20), std::string(200, '\xff'), std::string(48, '\0')}) {
        WriteRaw(sNote, sBad);
        PLAY("-\n", sFail + "kill");
        PLAY(sBram, "start menu");
    }
    unlink(sNote.c_str());
    mkdir(sNote.c_str(), 0755);
    PLAY("-\n" + sBram, sFail + "menu");
    rmdir(sNote.c_str());

    // Nothing of it is in Save.
    CHECK(system(("ls -A '" + g_sSave + "' | grep -q lastsave").c_str()) != 0);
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
    WriteRaw(g_sMap, g_sImage);
    const double tStart = Now();
    for (int i = 0; i < 10; ++i) {
        SaveEntry(MakeEntry(5, 60, 40));
    }
    // An entry has more steps than a replaced file, and a busy disk makes each of them slow.
    g_nReplaceMs = (Now() - tStart) / 10;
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
        const bool bMoved = aThree.size() + aFive.size() > 3;
        nMoved += bMoved;
        g_nReplaceMs *= bMoved ? 0.9 : 1.1;  // how busy the disk is changes while this runs: aim at half the kills after an entry
        // The last entry linked is not the last in the file: the kill came before the link.
        const uint32_t nLast = std::max(aThree.back(), aFive.back());
        nInside += nLast + 32 + Word(s, nLast + 16) + Word(s, nLast + 20) + Word(s, nLast + 24) + Word(s, nLast + 28) < s.size();
    }
    printf(".maN: 100 kills, %d after a new entry, %d before its link\n", nMoved, nInside);
    CHECK(nMoved > 0 && nInside > 0);
}

}  // namespace

int main(int argc, char** argv) {
    if (argc > 1 && strcmp(argv[1], "phone") == 0) {
        return PhoneChild(argc - 2, argv + 2);
    }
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
    TestSavePair();
    TestSavePairPutAside();
    TestSaveCharacter();
    TestToldAtNextStart();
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
