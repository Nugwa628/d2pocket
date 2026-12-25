// The MPQ directory's lookup order (Win32PosixKernelPriv.h, MpqDir): D2_MPQ_DIR, the directory
// holding the .app, the install directory, the folder kept in Win32Posix.ini, and the fallback
// to the install directory; and MpqDir_Store, the folder picker's choice kept for the next
// launch; and InstallPath_Record, the game's InstallPath pointed at the MPQ directory while the
// saves stay in the install directory. With a mod (D2_MOD): where the game finds and writes what.
// MpqDir is worked out once per process, so each case is a child process: this test's
// own executable, copied into a scratch Diablo II.app and started with the case's environment.
// No window, no SDL.
//
//   ninja -C <modern build> d2_mpqdir_test && <modern build>/d2_mpqdir_test
#if !defined(_WIN32) && D2_BACKEND_POSIX

#include <limits.h>
#if defined(__APPLE__)
#include <mach-o/dyld.h>
#endif
#include <spawn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

#include <algorithm>
#include <string>
#include <vector>

#include "Source/StormMac/Win32Posix/Tests/TestArchive.h"
#include "Source/StormMac/Win32Posix/Win32PosixKernelPriv.h"
#if defined(D2_MPQDIR_TEST_GAMEDATA)
#include "Source/StormMac/Win32Posix/GameStuck.h"
#include "Source/StormMac/Win32Posix/ModLibrary.h"
#include "Source/StormMac/Win32Posix/Phone.h"
#include "Source/StormMac/Win32Posix/PhoneSetupInternal.h"
#include "Source/StormMac/Win32Posix/Tests/TestSave.h"
#include "Source/StormMac/Win32Posix/Win32PosixShell.h"
#endif

extern char** environ;

namespace {

int g_nChecks = 0;
int g_nFailures = 0;

void Check(bool bOk, const char* szWhat, int nLine) {
    ++g_nChecks;
    if (!bOk) {
        ++g_nFailures;
        fprintf(stderr, "FAIL line %d: %s\n", nLine, szWhat);
    }
}
#define CHECK(x) Check((x), #x, __LINE__)

std::string g_sRoot;    // the scratch directory, real path
std::string g_sApp;     // the copied test executable inside <root>/beside/Diablo II.app
std::string g_sResult;  // where a child writes its answer

void Touch(const std::string& sPath) {
    FILE* pFile = fopen(sPath.c_str(), "wb");
    if (pFile) {
        fclose(pFile);
    }
}

std::string ReadAll(const std::string& sPath) {
    std::string s;
    FILE* pFile = fopen(sPath.c_str(), "rb");
    if (pFile) {
        char aBuffer[4096];
        size_t n = fread(aBuffer, 1, sizeof(aBuffer), pFile);
        s.assign(aBuffer, n);
        fclose(pFile);
    }
    return s;
}

void Write(const std::string& sPath, const std::string& sData) {
    FILE* pFile = fopen(sPath.c_str(), "wb");
    if (pFile) {
        fwrite(sData.data(), 1, sData.size(), pFile);
        fclose(pFile);
    }
}

int Spawn(const char* szWhat, std::vector<std::string> aEnv) {
    std::vector<char*> aEnvp;
    for (std::string& s : aEnv) {
        aEnvp.push_back(&s[0]);
    }
    aEnvp.push_back(nullptr);
    std::string sWhat = szWhat;
    char* aArgv[] = {&g_sApp[0], &sWhat[0], nullptr};
    pid_t nPid;
    int nStatus = 0;
    if (posix_spawn(&nPid, g_sApp.c_str(), nullptr, nullptr, aArgv, aEnvp.data()) != 0 ||
        waitpid(nPid, &nStatus, 0) != nPid || !WIFEXITED(nStatus)) {
        return -1;
    }
    return WEXITSTATUS(nStatus);
}

// Runs the bundled copy as a child with the case's install directory and D2_MPQ_DIR (empty:
// unset); `store` makes the child call MpqDir_Store(sStore) first. The child's MpqDir().
std::string RunCase(const std::string& sInstall, const std::string& sMpqEnv, const std::string& sStore = "") {
    unlink(g_sResult.c_str());
    std::vector<std::string> aEnv = {"D2_INSTALL_DIR=" + sInstall, "D2_MPQDIR_TEST_OUT=" + g_sResult,
                                     "HOME=" + g_sRoot, "D2_REGISTRY=" + g_sRoot + "/Registry.ini"};
    if (!sMpqEnv.empty()) {
        aEnv.push_back("D2_MPQ_DIR=" + sMpqEnv);
    }
    if (!sStore.empty()) {
        aEnv.push_back("D2_MPQDIR_TEST_STORE=" + sStore);
    }
    if (Spawn("child", aEnv) < 0) {
        return "<spawn failed>";
    }
    return ReadAll(g_sResult);
}

// Every path the game and the layer use, one "name=path" to a line; then it tries to write into the archives.
int PathsChild() {
    using namespace Win32Posix;
    if (!InstallPath_Record()) {
        return 1;
    }
    char szInstallPath[MAX_PATH] = "";
    DWORD cbInstallPath = sizeof(szInstallPath);
    HKEY hKey = nullptr;
    if (RegOpenKeyExA(HKEY_CURRENT_USER, "Software\\Blizzard Entertainment\\Diablo II", 0, 0x20019, &hKey) != 0 ||
        RegQueryValueExA(hKey, "InstallPath", nullptr, nullptr, (LPBYTE)szInstallPath, &cbInstallPath) != 0) {
        return 1;
    }
    RegCloseKey(hKey);
    char szModule[MAX_PATH] = "";
    GetModuleFileNameA(nullptr, szModule, sizeof(szModule));
    std::string sModule = Path_ToPosix(szModule);
    const std::string sInstallPath = szInstallPath;
    std::string s = "id=" + ModId() + "\nshared=" + SharedDir() + "\ninstall=" + InstallDir() + "\nmpq=" + MpqDir() +
                    "\nmodmpq=" + ModMpqDir() + "\nsettings=" + Path_ToPosix(POSIX_SettingsFile()) +
                    "\nmodule=" + sModule + "\ndefaultkey=" + Path_ToPosixForRead((sInstallPath + "default.key").c_str()) +
                    "\n";
    for (const char* sz : {"D2DATA.MPQ", "patch_d2.mpq", "d2exp.mpq", "d2none.mpq"}) {
        s += std::string(sz) + "=" + Path_ToPosixForRead((sInstallPath + sz).c_str()) + "\n";
    }
    for (const char* sz : {"d2data.mpq", "patch_d2.mpq", "d2exp.mpq"}) {
        const std::string sPath = sInstallPath + sz;
        const HANDLE hFile = CreateFileA(sPath.c_str(), 0xC0000000, 0, nullptr, 3 /* OPEN_EXISTING */, 0, nullptr);
        if (hFile != INVALID_HANDLE_VALUE) {
            DWORD nWritten = 0;
            WriteFile(hFile, "bad", 3, &nWritten, nullptr);
            CloseHandle(hFile);
            s += std::string("created=") + sz + "\n";
        }
        if (FILE* pFile = Win32Posix_fopen(sPath.c_str(), "r+b")) {
            fputs("bad", pFile);
            fclose(pFile);
            s += std::string("opened=") + sz + "\n";
        }
    }
    Write(getenv("D2_MPQDIR_TEST_OUT"), s);
    return 0;
}

#if defined(D2_MPQDIR_TEST_GAMEDATA)
int StartChild() { return POSIX_LocateGameData() ? 10 : 20; }

// What the game notes of a character that came from the separate app, in the mod "median": moved.ini after each step.
int NotesChild() {
    using namespace PhoneSetup;
    const ModPlace tPlace = {Win32Posix::MpqDir(), Win32Posix::SharedDir()};
    const std::string sHome = GamePlayerDir(tPlace, "median"), sFile = sHome + "/moved.ini";
    const std::string sCopied = TestSave::Make({"Hero", 100}), sNew = TestSave::Make({"Hero", 300, 300, 1, 1, 0x21});
    const uint32_t nCrc = Crc32(0, sCopied.data(), sCopied.size());
    const auto Put = [&](bool bOpened) { CHECK(MergeMoved(tPlace, "median", {{"Hero", nCrc, bOpened, MovedHow::Brought}})); };
    const auto IsOpened = [&] {
        const std::vector<MovedCharacter> a = ReadMoved(tPlace, "median");
        return !a.empty() && a[0].bOpened;
    };
    const auto Load = [](const std::string& s) { Phone::NoteLoading("Hero", s.data(), s.size()); };
    // Away before the menu is not a failed start; a crash after coming back is one.
    const auto IsStarting = [&] {
        ModState tState;
        return ReadModState(tPlace, "median", &tState) && tState.bStarting;
    };
    CHECK(IsStarting());  // left by "start"; not this start's to clear
    // Left before the game's thread notes its start.
    Phone::NoteAway(true);
    CHECK(IsStarting());
    Phone::NoteStarting();
    CHECK(!IsStarting());
    Phone::NoteAway(false);
    CHECK(IsStarting());
    Phone::NoteStarting();
    CHECK(IsStarting());
    Phone::NoteAway(true);
    CHECK(!IsStarting());
    Phone::NoteAway(false);
    CHECK(IsStarting());
    // Left with a message box open, or when nothing was drawn for some seconds: that start failed.
    {
        const Win32Posix::BoxOpen tOpen;
        Phone::NoteAway(true);
        CHECK(IsStarting());
    }
    Phone::NoteAway(false);
    for (const int nMs : {1000, 4000, 6000, 60000}) {
        Win32Posix::g_nLastFrameMs = Win32Posix::SteadyMs() - nMs;
        Phone::NoteAway(true);
        CHECK(IsStarting() == (nMs > 5000));
        // Coming back begins the time anew: nothing is drawn while it is away.
        Phone::NoteAway(false);
        CHECK(IsStarting());
        Phone::NoteAway(true);
        CHECK(!IsStarting());
        Phone::NoteAway(false);
    }
    Phone::NoteMenu();
    CHECK(!IsStarting());
    Phone::NoteAway(true);
    Phone::NoteAway(false);
    CHECK(!IsStarting());
    Put(false);
    Load(sCopied);
    CHECK(!IsOpened());
    Phone::NoteMenu();  // refused
    Phone::NoteOpened();
    CHECK(!IsOpened());
    Load(sCopied);
    Phone::NoteOpened();
    CHECK(IsOpened());
    const std::string sPlayed = TestSave::Make({"Hero", 200});
    Load(sPlayed);
    Phone::NoteOpened();
    CHECK(IsOpened());
    // A new one of that name: noted when it is read, before anything can save it.
    Load(sNew);
    CHECK(!IsOpened());
    Phone::NoteOpened();
    CHECK(!IsOpened());
    // Made in the menu and never read by this game, as for a game of somebody else's: noted before it is written.
    Put(true);
    Phone::NoteNew("hero", sNew.data(), sNew.size());
    CHECK(!IsOpened());
    // moved.ini can't be written: it goes.
    Put(true);
    mkdir((sFile + ".new").c_str(), 0755);
    Load(sNew);
    CHECK(access(sFile.c_str(), F_OK) != 0);
    rmdir((sFile + ".new").c_str());
    // Nothing at all can be written there: kept, and done as soon as it can be.
    Put(true);
    chmod(sHome.c_str(), 0555);
    Load(sNew);
    CHECK(IsOpened());
    chmod(sHome.c_str(), 0755);
    Phone::NoteMenu();
    CHECK(!IsOpened());
    Put(true);
    mkdir((sFile + ".new").c_str(), 0755);
    Phone::NoteNew("Hero", sNew.data(), sNew.size());
    CHECK(access(sFile.c_str(), F_OK) != 0);
    rmdir((sFile + ".new").c_str());
    // One that came over before it was ever played.
    CHECK(MergeMoved(tPlace, "median", {{"Hero", Crc32(0, sNew.data(), sNew.size()), false, MovedHow::Brought}}));
    Load(sNew);
    Phone::NoteOpened();
    CHECK(IsOpened());
    return g_nFailures ? 1 : 0;
}
#endif

int Child() {
    const char* szStore = getenv("D2_MPQDIR_TEST_STORE");
    if (szStore && !Win32Posix::MpqDir_Store(szStore)) {
        return 1;
    }
    FILE* pFile = fopen(getenv("D2_MPQDIR_TEST_OUT"), "wb");
    if (!pFile) {
        return 1;
    }
    fputs(Win32Posix::MpqDir().c_str(), pFile);
    fclose(pFile);
    // The game's view: InstallPath as Storm's SRegLoadString reads it, and the module whose
    // folder Fog's save path is made from.
    if (!Win32Posix::InstallPath_Record()) {
        return 1;
    }
    char szInstallPath[MAX_PATH] = "";
    DWORD cbInstallPath = sizeof(szInstallPath);
    HKEY hKey = nullptr;
    if (RegOpenKeyExA(HKEY_CURRENT_USER, "Software\\Blizzard Entertainment\\Diablo II", 0, 0x20019, &hKey) != 0 ||
        RegQueryValueExA(hKey, "InstallPath", nullptr, nullptr, (LPBYTE)szInstallPath, &cbInstallPath) != 0) {
        return 1;
    }
    RegCloseKey(hKey);
    char szModule[MAX_PATH] = "";
    GetModuleFileNameA(nullptr, szModule, sizeof(szModule));
    pFile = fopen((std::string(getenv("D2_MPQDIR_TEST_OUT")) + ".game").c_str(), "wb");
    if (!pFile) {
        return 1;
    }
    fprintf(pFile, "%s|%s", szInstallPath, szModule);
    fclose(pFile);
    return 0;
}

// The Windows spelling of a POSIX directory, with the separator.
std::string WinDir(const std::string& sPosix) {
    std::string s = "C:" + sPosix + "\\";
    for (char& c : s) {
        if (c == '/') {
            c = '\\';
        }
    }
    return s;
}

std::vector<std::string> ModEnv(const std::string& sInstall, const std::string& sMpq, const char* szMod) {
    std::vector<std::string> aEnv = {"D2_INSTALL_DIR=" + sInstall, "D2_MPQDIR_TEST_OUT=" + g_sResult, "HOME=" + g_sRoot,
                                     "D2_REGISTRY=" + g_sRoot + "/ModRegistry.ini", "SDL_VIDEO_DRIVER=dummy"};
    if (!sMpq.empty()) {
        aEnv.push_back("D2_MPQ_DIR=" + sMpq);
    }
    if (szMod) {
        aEnv.push_back(std::string("D2_MOD=") + szMod);
    }
    return aEnv;
}

std::string Paths(const std::string& sInstall, const std::string& sMpq, const char* szMod) {
    unlink(g_sResult.c_str());
    CHECK(Spawn("paths", ModEnv(sInstall, sMpq, szMod)) == 0);
    return ReadAll(g_sResult);
}

void CheckText(const std::string& sGot, const std::string& sWant, int nLine) {
    Check(sGot == sWant, ("got:\n" + sGot + "wanted:\n" + sWant).c_str(), nLine);
}

// The two layouts: the originals in a folder of their own, and in the shared one (no external storage, the desktop).
void TestMods() {
    const std::string sOwn = g_sRoot + "/originals", sShared = g_sRoot + "/shared", sOne = g_sRoot + "/one";
    for (const std::string& sBoth : {sOwn, sShared, sOne}) {
        mkdir(sBoth.c_str(), 0755);
        mkdir((sBoth + "/Mods").c_str(), 0755);
    }
    const std::string sData = TestArchive::Make(2000, 1), sPatch = TestArchive::Make(2000, 2), sMod = TestArchive::Make(3000, 3);
    for (const std::string& sMpq : {sOwn, sOne}) {
        const std::string sInstall = sMpq == sOwn ? sShared : sOne;
        const std::string sEnv = sMpq == sOwn ? sOwn : "";
        const std::string sInMod = sMpq + "/Mods/median";
        mkdir(sInMod.c_str(), 0755);
        Write(sMpq + "/d2data.mpq", sData);
        Write(sMpq + "/Patch_D2.mpq", sPatch);
        Write(sMpq + "/d2exp.mpq", sData);
        Write(sInMod + "/PATCH_d2.MPQ", sMod);
        const std::string sEnd = "settings=" + sInstall + "/Win32Posix.ini\n";
        // The paths of today, with no mod and with what is no id.
        const std::string sPlain = "id=\nshared=" + sInstall + "\ninstall=" + sInstall + "\nmpq=" + sMpq + "\nmodmpq=\n" +
                                   sEnd + "module=" + sInstall + "/Game.exe\ndefaultkey=" + sMpq + "/default.key\n";
        const bool bOne = sMpq == sInstall;
        const std::string sPlainOpen = "D2DATA.MPQ=" + sMpq + "/d2data.mpq\npatch_d2.mpq=" + sMpq +
                                       "/Patch_D2.mpq\nd2exp.mpq=" + sMpq + "/d2exp.mpq\nd2none.mpq=" + sMpq +
                                       "/d2none.mpq\n";
        const std::string sLong(200, 'a');
        for (const char* sz : {static_cast<const char*>(nullptr), "", "..", "a/b", "../Mods/median", "MEDIAN", sLong.c_str()}) {
            std::string s = Paths(sInstall, sEnv, sz);
            s.resize(std::min(s.find("created="), std::min(s.find("opened="), s.size())));
            CheckText(s, sPlain + sPlainOpen, __LINE__);
            // InstallPath is the originals' folder here, as on Windows; the child's writes went there.
            Write(sMpq + "/d2data.mpq", sData);
            Write(sMpq + "/Patch_D2.mpq", sPatch);
            Write(sMpq + "/d2exp.mpq", sData);
        }
        CHECK(access((sInstall + "/Mods/median/default.key").c_str(), F_OK) != 0);
        if (!bOne) {
            CHECK(access((sInstall + "/Mods/median").c_str(), F_OK) != 0);
        }
        // The mod: its own folder, then its archives, then the originals; settings and originals are shared.
        const std::string sHome = sInstall + "/Mods/median";
        const std::string sWith = "id=median\nshared=" + sInstall + "\ninstall=" + sHome + "\nmpq=" + sMpq +
                                  "\nmodmpq=" + sInMod + "\n" + sEnd + "module=" + sHome + "/Game.exe\ndefaultkey=" +
                                  sHome + "/default.key\nD2DATA.MPQ=" + sMpq + "/d2data.mpq\npatch_d2.mpq=" + sInMod +
                                  "/PATCH_d2.MPQ\nd2exp.mpq=" + sMpq + "/d2exp.mpq\nd2none.mpq=" + sMpq + "/d2none.mpq\n";
        // In the one folder the mod's patch is where the mod writes, and only that can be written.
        CheckText(Paths(sInstall, sEnv, "median"),
                  sWith + (bOne ? "created=patch_d2.mpq\nopened=patch_d2.mpq\n" : ""), __LINE__);
        CHECK(ReadAll(sMpq + "/d2data.mpq") == sData && ReadAll(sMpq + "/Patch_D2.mpq") == sPatch);
        CHECK(ReadAll(sMpq + "/d2exp.mpq") == sData);
#if defined(D2_MPQDIR_TEST_GAMEDATA)
        const std::string sIni = "Version=1\nName=Median\nArchives=patch_d2:3000\nPatchSha=\n";
        Write(sInMod + "/PATCH_d2.MPQ", sMod);
        const std::string sNote = sInstall + "/Mods/lastsave.-", sModNote = sInstall + "/Mods/lastsave.median";
        CHECK(Spawn("start", ModEnv(sInstall, sEnv, nullptr)) == 10);
        const std::string sFirst = ReadAll(sNote);
        CHECK(!sFirst.empty() && access(sModNote.c_str(), F_OK) != 0);
        CHECK(Spawn("start", ModEnv(sInstall, sEnv, "median")) == 20);  // no mod.ini
        Write(sInMod + "/mod.ini", sIni);
        CHECK(Spawn("start", ModEnv(sInstall, sEnv, "median")) == 10);
        CHECK(ReadAll(sModNote) == sFirst);  // of one size, and nothing in it yet
        CHECK(Spawn("notes", ModEnv(sInstall, sEnv, "median")) == 0);
        CHECK(ReadAll(sNote) == sFirst);
        CHECK(Spawn("start", ModEnv(sInstall, sEnv, "other")) == 20);
        unlink((sInMod + "/PATCH_d2.MPQ").c_str());
        CHECK(Spawn("start", ModEnv(sInstall, sEnv, "median")) == 20);
        CHECK(Spawn("start", ModEnv(sInstall, sEnv, nullptr)) == 10);
#endif
    }
}

}  // namespace

int main(int argc, char** argv) {
    if (argc > 1 && strcmp(argv[1], "child") == 0) {
        return Child();
    }
    if (argc > 1 && strcmp(argv[1], "paths") == 0) {
        return PathsChild();
    }
#if defined(D2_MPQDIR_TEST_GAMEDATA)
    if (argc > 1 && strcmp(argv[1], "start") == 0) {
        return StartChild();
    }
    if (argc > 1 && strcmp(argv[1], "notes") == 0) {
        return NotesChild();
    }
#endif
    char szTemplate[] = "/tmp/win32posix-mpqdir-XXXXXX";
    char* szDir = mkdtemp(szTemplate);
    char szReal[PATH_MAX];
    if (!szDir || !realpath(szDir, szReal)) {
        perror("mkdtemp");
        return 2;
    }
    g_sRoot = szReal;
    g_sResult = g_sRoot + "/result.txt";
    const std::string sBeside = g_sRoot + "/beside";
    const std::string sInstall = g_sRoot + "/install";
    const std::string sPicked = g_sRoot + "/picked";
    const std::string sEnv = g_sRoot + "/env";
    for (const std::string& s : {sBeside, sBeside + "/Diablo II.app", sBeside + "/Diablo II.app/Contents",
                                 sBeside + "/Diablo II.app/Contents/MacOS", sInstall, sPicked, sEnv}) {
        mkdir(s.c_str(), 0755);
    }
    char szSelf[PATH_MAX];
#if defined(__APPLE__)
    uint32_t nSelf = sizeof(szSelf);
    if (_NSGetExecutablePath(szSelf, &nSelf) != 0) {
        return 2;
    }
#else
    // Linux: the layer reads a bundle's layout the same way there, so the case runs as it is.
    ssize_t nSelf = readlink("/proc/self/exe", szSelf, sizeof(szSelf) - 1);
    if (nSelf <= 0) {
        return 2;
    }
    szSelf[nSelf] = '\0';
#endif
    g_sApp = sBeside + "/Diablo II.app/Contents/MacOS/Diablo II";
    std::string sCopy = "cp '" + std::string(szSelf) + "' '" + g_sApp + "'";
    if (system(sCopy.c_str()) != 0) {
        return 2;
    }
    Touch(sPicked + "/D2DATA.MPQ");  // matched without case

    // Nothing anywhere: the install directory.
    CHECK(RunCase(sInstall, "") == sInstall);
    // D2_MPQ_DIR first, data or not.
    CHECK(RunCase(sInstall, sEnv) == sEnv);
    // The picker's choice: kept in Win32Posix.ini and read back on the next launch.
    CHECK(RunCase(sInstall, "", sPicked) == sPicked);
    CHECK(Win32Posix::HasGameData(sPicked) && !Win32Posix::HasGameData(sInstall));
    CHECK(ReadAll(sInstall + "/Win32Posix.ini").find("MpqDir=" + sPicked) != std::string::npos);
    CHECK(RunCase(sInstall, "") == sPicked);
    // The install directory with the data comes before the kept choice.
    Touch(sInstall + "/d2data.mpq");
    CHECK(RunCase(sInstall, "") == sInstall);
    // The directory holding the .app comes before both.
    Touch(sBeside + "/d2data.mpq");
    CHECK(RunCase(sInstall, "") == sBeside);
    // And D2_MPQ_DIR before that.
    CHECK(RunCase(sInstall, sEnv) == sEnv);
    // InstallPath follows the data, written over an earlier run's value; the module, and with it
    // the save folder, stays in the install directory.
    const std::string sGame = WinDir(sEnv) + "|" + WinDir(sInstall) + "Game.exe";
    CHECK(ReadAll(g_sResult + ".game") == sGame);
    CHECK(RunCase(sInstall, "") == sBeside);
    CHECK(ReadAll(g_sResult + ".game") == WinDir(sBeside) + "|" + WinDir(sInstall) + "Game.exe");
    CHECK(ReadAll(g_sRoot + "/Registry.ini").find("InstallPath=sz:" + WinDir(sBeside)) != std::string::npos);

    unlink((sBeside + "/d2data.mpq").c_str());
    TestMods();

    printf("mpqdir: %d checks, %d failed (%s)\n", g_nChecks, g_nFailures, g_sRoot.c_str());
    if (g_nFailures == 0) {
        std::string sCommand = "rm -rf '" + g_sRoot + "'";
        if (system(sCommand.c_str()) != 0) {
            fprintf(stderr, "could not remove %s\n", g_sRoot.c_str());
        }
    }
    return g_nFailures ? 1 : 0;
}

#endif  // !defined(_WIN32) && D2_BACKEND_POSIX
