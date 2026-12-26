// Tests of PadSettings.cpp.
#include <locale.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#ifdef __linux__
#include <sys/inotify.h>
#endif

#include <initializer_list>
#include <string>

#include "Source/StormMac/Win32Posix/Win32PosixHost.h"
#include "Source/StormMac/Win32Posix/Win32PosixKernelPriv.h"
#include "Source/StormMac/Win32Posix/Win32PosixPad.h"
#include "Source/StormMac/Win32Posix/Tests/PadTest.h"

using namespace Win32Posix::Pad;
namespace Loot = ::D2Client::Input;

namespace {

struct TempIni {
    char szPath[MAX_PATH] = {};

    TempIni() {
        char szDir[MAX_PATH] = {};
        if (GetTempPathA(sizeof(szDir), szDir) > 0) {
            // Not GetTempFileNameA: once a test has deleted its file, another run of the tests could get the same name.
            static int nFiles;
            snprintf(szPath, sizeof(szPath), "%sPAD%u-%d.ini", szDir, (unsigned)GetCurrentProcessId(), nFiles++);
        }
    }

    ~TempIni() {
        if (szPath[0] != '\0') {
            DeleteFileA(szPath);
        }
    }
};

bool NearFloat(float fA, float fB) {
    return fabsf(fA - fB) < 1e-5f;
}

void TestNames() {
    for (int i = 0; i < kCommandCount; ++i) {
        const Command eCmd = static_cast<Command>(i);
        const char* szKey = CommandKey(eCmd);
        const char* szTitle = CommandTitle(eCmd);
        PAD_CHECK(szKey && szKey[0] != '\0');
        PAD_CHECK(szTitle && szTitle[0] != '\0');
        for (int j = i + 1; j < kCommandCount; ++j) {
            PAD_CHECK(strcmp(szKey, CommandKey(static_cast<Command>(j))) != 0);
        }
    }
    PAD_CHECK(strcmp(CommandKey(kCmdSkill1), "Skill1") == 0);
    PAD_CHECK(strcmp(CommandTitle(kCmdSkill1), "Skill 1") == 0);
    PAD_CHECK(CommandKey(kNoCommand)[0] == '\0');
    PAD_CHECK(CommandTitle(kNoCommand)[0] == '\0');
    PAD_CHECK(CommandKey(kCommandCount)[0] == '\0');

    for (int i = 0; i < kPadButtonCount; ++i) {
        const PadButton eBtn = static_cast<PadButton>(i);
        const char* szName = ButtonName(eBtn);
        PAD_CHECK(szName && szName[0] != '\0');
        for (int j = i + 1; j < kPadButtonCount; ++j) {
            PAD_CHECK(strcmp(szName, ButtonName(static_cast<PadButton>(j))) != 0);
        }
    }
    PAD_CHECK(strcmp(ButtonName(kPadA), "A") == 0);
    PAD_CHECK(strcmp(ButtonName(kPadLeftStickUp), "LeftStickUp") == 0);
    PAD_CHECK(ButtonName(kPadNone)[0] == '\0');
    PAD_CHECK(ButtonName(kPadButtonCount)[0] == '\0');
}

void CheckDefaultBind(const Settings& tSettings, Command eCmd, PadButton eBtn, Layer eLayer) {
    const Binding tWant{eBtn, eLayer};
    PAD_CHECK(SameBinding(tSettings.aaBindings[eCmd][0], tWant));
    PAD_CHECK(tSettings.aaBindings[eCmd][1].eButton == kPadNone);
    if (eBtn != kPadNone) {
        PAD_CHECK(FindBinding(tSettings, ContextOf(eCmd), tWant) == eCmd);
    }
}

void TestDefaults() {
    Settings tSettings;
    tSettings.fLeftDeadZone = 0.77f;
    tSettings.bSwapSticks = true;
    tSettings.aaBindings[kCmdSkill1][0] = Binding{kPadPaddle1, kLayerBase};
    tSettings.aaBindings[kCmdInteract][1] = Binding{kPadPaddle2, kLayerSecond};

    DefaultSettings(&tSettings);
    PAD_CHECK(tSettings.fLeftDeadZone == 0.2f);
    PAD_CHECK(tSettings.fRightDeadZone == 0.2f);
    PAD_CHECK(tSettings.fTriggerPoint == 0.5f);
    PAD_CHECK(tSettings.fStickPress == 0.5f);
    PAD_CHECK(tSettings.nRepeatDelayMs == 400);
    PAD_CHECK(tSettings.nRepeatIntervalMs == 120);
    PAD_CHECK(tSettings.fPointerSpeed == 1.0f);
    PAD_CHECK(!tSettings.bSwapSticks);
    PAD_CHECK(tSettings.bLabelToggle);
    PAD_CHECK(tSettings.bLabelsShown);
    PAD_CHECK(tSettings.bAutoGold);
    PAD_CHECK(tSettings.bStickPicks);
    PAD_CHECK(tSettings.bHints);
    PAD_CHECK(tSettings.bShowControls && !tSettings.bControlsSeenPad && !tSettings.bControlsSeenTouch);
    PAD_CHECK(tSettings.bTouchControls);
    PAD_CHECK(tSettings.fTouchScale == 1.0f);
    PAD_CHECK(tSettings.fTouchOpacity == 0.6f);

    CheckDefaultBind(tSettings, kCmdInteract, kPadA, kLayerBase);
    CheckDefaultBind(tSettings, kCmdSkill1, kPadNone, kLayerBase);
    CheckDefaultBind(tSettings, kCmdSkill2, kPadX, kLayerBase);
    CheckDefaultBind(tSettings, kCmdSkill3, kPadB, kLayerBase);
    CheckDefaultBind(tSettings, kCmdSkill4, kPadY, kLayerBase);
    CheckDefaultBind(tSettings, kCmdSkill5, kPadRB, kLayerBase);
    CheckDefaultBind(tSettings, kCmdSkill6, kPadRT, kLayerBase);
    CheckDefaultBind(tSettings, kCmdSecondBar, kPadLT, kLayerBase);
    CheckDefaultBind(tSettings, kCmdItemLabels, kPadLB, kLayerBase);
    CheckDefaultBind(tSettings, kCmdToggleRun, kPadL3, kLayerBase);
    CheckDefaultBind(tSettings, kCmdSwapWeapons, kPadR3, kLayerBase);
    CheckDefaultBind(tSettings, kCmdBelt1, kPadLeft, kLayerBase);
    CheckDefaultBind(tSettings, kCmdBelt2, kPadUp, kLayerBase);
    CheckDefaultBind(tSettings, kCmdBelt3, kPadRight, kLayerBase);
    CheckDefaultBind(tSettings, kCmdBelt4, kPadDown, kLayerBase);
    CheckDefaultBind(tSettings, kCmdMap, kPadView, kLayerBase);
    CheckDefaultBind(tSettings, kCmdEscape, kPadMenu, kLayerBase);

    CheckDefaultBind(tSettings, kCmdSkill7, kPadA, kLayerSecond);
    CheckDefaultBind(tSettings, kCmdSkill8, kPadX, kLayerSecond);
    CheckDefaultBind(tSettings, kCmdSkill9, kPadB, kLayerSecond);
    CheckDefaultBind(tSettings, kCmdSkill10, kPadY, kLayerSecond);
    CheckDefaultBind(tSettings, kCmdSkill11, kPadRB, kLayerSecond);
    CheckDefaultBind(tSettings, kCmdSkill12, kPadRT, kLayerSecond);
    CheckDefaultBind(tSettings, kCmdInventory, kPadUp, kLayerSecond);
    CheckDefaultBind(tSettings, kCmdCharacter, kPadLeft, kLayerSecond);
    CheckDefaultBind(tSettings, kCmdSkillTree, kPadRight, kLayerSecond);
    CheckDefaultBind(tSettings, kCmdQuests, kPadDown, kLayerSecond);
    CheckDefaultBind(tSettings, kCmdSkillList, kPadView, kLayerSecond);

    CheckDefaultBind(tSettings, kCmdMercBelt1, kPadLeft, kLayerLabels);
    CheckDefaultBind(tSettings, kCmdMercBelt2, kPadUp, kLayerLabels);
    CheckDefaultBind(tSettings, kCmdMercBelt3, kPadRight, kLayerLabels);
    CheckDefaultBind(tSettings, kCmdMercBelt4, kPadDown, kLayerLabels);

    CheckDefaultBind(tSettings, kCmdSkill13, kPadNone, kLayerBase);
    CheckDefaultBind(tSettings, kCmdSkill14, kPadNone, kLayerBase);
    CheckDefaultBind(tSettings, kCmdSkill15, kPadNone, kLayerBase);
    CheckDefaultBind(tSettings, kCmdSkill16, kPadNone, kLayerBase);

    CheckDefaultBind(tSettings, kCmdMenuSelect, kPadA, kLayerBase);
    CheckDefaultBind(tSettings, kCmdMenuUse, kPadX, kLayerBase);
    CheckDefaultBind(tSettings, kCmdMenuBack, kPadB, kLayerBase);
    CheckDefaultBind(tSettings, kCmdMenuClose, kPadMenu, kLayerBase);
    CheckDefaultBind(tSettings, kCmdMenuPrevTab, kPadLB, kLayerBase);
    CheckDefaultBind(tSettings, kCmdMenuNextTab, kPadRB, kLayerBase);
    CheckDefaultBind(tSettings, kCmdMenuShift, kPadY, kLayerBase);
    CheckDefaultBind(tSettings, kCmdMenuUp, kPadUp, kLayerBase);
    CheckDefaultBind(tSettings, kCmdMenuDown, kPadDown, kLayerBase);
    CheckDefaultBind(tSettings, kCmdMenuLeft, kPadLeft, kLayerBase);
    CheckDefaultBind(tSettings, kCmdMenuRight, kPadRight, kLayerBase);
    CheckDefaultBind(tSettings, kCmdMenuRemap, kPadView, kLayerBase);
    CheckDefaultBind(tSettings, kCmdMenuSellDrop, kPadRT, kLayerBase);
    CheckDefaultBind(tSettings, kCmdMenuSecond, kPadLT, kLayerBase);

    PAD_CHECK(FindBinding(tSettings, kContextGame, Binding{kPadNone, kLayerBase}) == kNoCommand);
    PAD_CHECK(FindBinding(tSettings, kContextGame, Binding{kPadA, kLayerLabels}) == kNoCommand);
    PAD_CHECK(FindBinding(tSettings, kContextMenu, Binding{kPadA, kLayerSecond}) == kNoCommand);
}

void TestSetAndFindBinding() {
    Settings tSettings;
    DefaultSettings(&tSettings);

    SetBinding(&tSettings, kCmdSkill1, 0, Binding{kPadA, kLayerBase});
    PAD_CHECK(FindBinding(tSettings, kContextGame, Binding{kPadA, kLayerBase}) == kCmdSkill1);
    PAD_CHECK(tSettings.aaBindings[kCmdInteract][0].eButton == kPadNone);
    PAD_CHECK(FindBinding(tSettings, kContextMenu, Binding{kPadA, kLayerBase}) == kCmdMenuSelect);

    SetBinding(&tSettings, kCmdSkill1, 1, Binding{kPadPaddle1, kLayerSecond});
    PAD_CHECK(FindBinding(tSettings, kContextGame, Binding{kPadPaddle1, kLayerSecond}) == kCmdSkill1);
    SetBinding(&tSettings, kCmdSkill13, 0, Binding{kPadPaddle1, kLayerSecond});
    PAD_CHECK(tSettings.aaBindings[kCmdSkill1][1].eButton == kPadNone);
    PAD_CHECK(FindBinding(tSettings, kContextGame, Binding{kPadPaddle1, kLayerSecond}) == kCmdSkill13);

    SetBinding(&tSettings, kCmdMenuBack, 0, Binding{kPadA, kLayerBase});
    PAD_CHECK(FindBinding(tSettings, kContextMenu, Binding{kPadA, kLayerBase}) == kCmdMenuBack);
    PAD_CHECK(tSettings.aaBindings[kCmdMenuSelect][0].eButton == kPadNone);
    PAD_CHECK(FindBinding(tSettings, kContextGame, Binding{kPadA, kLayerBase}) == kCmdSkill1);

    SetBinding(&tSettings, kCmdSkill1, 0, Binding{kPadNone, kLayerBase});
    PAD_CHECK(tSettings.aaBindings[kCmdSkill1][0].eButton == kPadNone);
    PAD_CHECK(FindBinding(tSettings, kContextGame, Binding{kPadA, kLayerBase}) == kNoCommand);

    SetBinding(&tSettings, kCmdSkill2, 1, Binding{kPadX, kLayerBase});
    PAD_CHECK(tSettings.aaBindings[kCmdSkill2][0].eButton == kPadNone);
    PAD_CHECK(SameBinding(tSettings.aaBindings[kCmdSkill2][1], Binding{kPadX, kLayerBase}));
    PAD_CHECK(FindBinding(tSettings, kContextGame, Binding{kPadX, kLayerBase}) == kCmdSkill2);
}

void TestRoundTripAndOtherSection() {
    TempIni tIni;
    PAD_CHECK(tIni.szPath[0] != '\0');
    PAD_CHECK(WritePrivateProfileStringA("Video", "Scale", "smooth", tIni.szPath) != 0);
    PAD_CHECK(WritePrivateProfileStringA("Other", "KeepMe", "stay", tIni.szPath) != 0);

    Settings tOut;
    DefaultSettings(&tOut);
    tOut.fLeftDeadZone = 0.05f;
    tOut.fRightDeadZone = 0.45f;
    tOut.fTriggerPoint = 0.65f;
    tOut.fStickPress = 0.72f;
    tOut.nRepeatDelayMs = 550;
    tOut.nRepeatIntervalMs = 85;
    tOut.fPointerSpeed = 1.75f;
    tOut.bSwapSticks = true;
    tOut.bLabelToggle = false;
    tOut.bLabelsShown = false;
    tOut.bAutoGold = false;
    tOut.bHints = false;
    tOut.bShowControls = false;
    tOut.bControlsSeenPad = true;
    tOut.bControlsSeenTouch = true;
    tOut.bTouchControls = false;
    tOut.fTouchScale = 1.35f;
    tOut.fTouchOpacity = 0.85f;

    SetBinding(&tOut, kCmdInteract, 0, Binding{kPadNone, kLayerBase});
    SetBinding(&tOut, kCmdSkill1, 0, Binding{kPadPaddle1, kLayerBase});
    SetBinding(&tOut, kCmdSkill1, 1, Binding{kPadLeftStickUp, kLayerSecond});
    SetBinding(&tOut, kCmdSkill2, 0, Binding{kPadNone, kLayerBase});
    SetBinding(&tOut, kCmdSkill2, 1, Binding{kPadPaddle2, kLayerLabels});
    SetBinding(&tOut, kCmdMenuShift, 0, Binding{kPadNone, kLayerBase});
    SetBinding(&tOut, kCmdMenuUse, 1, Binding{kPadPaddle3, kLayerBase});

    PAD_CHECK(WriteSettingsFile(tIni.szPath, tOut));

    char szOther[64] = {};
    PAD_CHECK(GetPrivateProfileStringA("Video", "Scale", "", szOther, sizeof(szOther), tIni.szPath) == 6 &&
              strcmp(szOther, "smooth") == 0);
    PAD_CHECK(GetPrivateProfileStringA("Other", "KeepMe", "", szOther, sizeof(szOther), tIni.szPath) == 4 &&
              strcmp(szOther, "stay") == 0);

    Settings tIn;
    int nErrors = ReadSettingsFile(tIni.szPath, &tIn);
    PAD_CHECK(nErrors == 0);
    PAD_CHECK(NearFloat(tIn.fLeftDeadZone, 0.05f));
    PAD_CHECK(NearFloat(tIn.fRightDeadZone, 0.45f));
    PAD_CHECK(NearFloat(tIn.fTriggerPoint, 0.65f));
    PAD_CHECK(NearFloat(tIn.fStickPress, 0.72f));
    PAD_CHECK(tIn.nRepeatDelayMs == 550);
    PAD_CHECK(tIn.nRepeatIntervalMs == 85);
    PAD_CHECK(NearFloat(tIn.fPointerSpeed, 1.75f));
    PAD_CHECK(tIn.bSwapSticks);
    PAD_CHECK(!tIn.bLabelToggle);
    PAD_CHECK(!tIn.bLabelsShown);
    PAD_CHECK(!tIn.bAutoGold);
    PAD_CHECK(!tIn.bHints);
    PAD_CHECK(!tIn.bShowControls && tIn.bControlsSeenPad && tIn.bControlsSeenTouch);
    PAD_CHECK(!tIn.bTouchControls);
    PAD_CHECK(NearFloat(tIn.fTouchScale, 1.35f));
    PAD_CHECK(NearFloat(tIn.fTouchOpacity, 0.85f));

    for (int i = 0; i < kCommandCount; ++i) {
        for (int s = 0; s < kBindingsPerCommand; ++s) {
            PAD_CHECK(SameBinding(tIn.aaBindings[i][s], tOut.aaBindings[i][s]));
        }
    }
    PAD_CHECK(tIn.aaBindings[kCmdInteract][0].eButton == kPadNone);
    PAD_CHECK(tIn.aaBindings[kCmdMenuShift][0].eButton == kPadNone);
    PAD_CHECK(tIn.aaBindings[kCmdSkill2][0].eButton == kPadNone);
    PAD_CHECK(SameBinding(tIn.aaBindings[kCmdSkill2][1], Binding{kPadPaddle2, kLayerLabels}));
}

void TestOpacityMinimum() {
    TempIni tIni;
    Settings tIn;
    for (const char* szValue : {"0", "0.1", "0.2", "0.3"}) {
        WritePrivateProfileStringA("Touch", "Opacity", szValue, tIni.szPath);
        PAD_CHECK(ReadSettingsFile(tIni.szPath, &tIn) == 0);
        PAD_CHECK(NearFloat(tIn.fTouchOpacity, strcmp(szValue, "0.3") == 0 ? 0.3f : 0.2f));
    }
}

std::string ReadAll(const std::string& sPath) {
    std::string sText;
    if (FILE* pFile = fopen(sPath.c_str(), "rb")) {
        char aBuffer[4096];
        size_t n;
        while ((n = fread(aBuffer, 1, sizeof(aBuffer), pFile)) > 0) {
            sText.append(aBuffer, n);
        }
        fclose(pFile);
    }
    return sText;
}

// All keys go out in one write, by a second file that takes the first one's place.
void TestOneWrite() {
    TempIni tIni;
    const std::string sPath = Win32Posix::Path_ToPosix(tIni.szPath);
    if (FILE* pFile = fopen(sPath.c_str(), "wb")) {
        fputs("; first line\r\n\r\n[Video]\r\nScale=smooth\r\n; about the pad\r\n[Pad]\r\nMine=7\r\nautogold=0\r\n\r\n[Last]\r\nEnd=1\r\n", pFile);
        fclose(pFile);
    }
    Settings tOut;
    DefaultSettings(&tOut);
    tOut.bAutoGold = true;
#ifdef __linux__
    const size_t nSlash = sPath.rfind('/');
    const std::string sName = sPath.substr(nSlash + 1);
    const int nWatch = inotify_init1(IN_NONBLOCK);
    PAD_CHECK(inotify_add_watch(nWatch, sPath.substr(0, nSlash).c_str(), IN_MOVED_TO | IN_MODIFY | IN_CREATE) >= 0);
#endif
    PAD_CHECK(WriteSettingsFile(tIni.szPath, tOut));
#ifdef __linux__
    int nReplaced = 0, nTouched = 0;
    alignas(inotify_event) char aEvents[16384];
    ssize_t nRead;
    while ((nRead = read(nWatch, aEvents, sizeof(aEvents))) > 0) {
        for (ssize_t i = 0; i < nRead;) {
            const inotify_event* pEvent = reinterpret_cast<const inotify_event*>(aEvents + i);
            if (pEvent->len > 0 && sName == pEvent->name) {
                ++(pEvent->mask & IN_MOVED_TO ? nReplaced : nTouched);
            }
            i += static_cast<ssize_t>(sizeof(inotify_event) + pEvent->len);
        }
    }
    close(nWatch);
    PAD_CHECK(nReplaced == 1);
    PAD_CHECK(nTouched == 0);  // never written in place
#endif
    const std::string sText = ReadAll(sPath);
    PAD_CHECK(sText.find("; first line\r\n\r\n[Video]\r\nScale=smooth\r\n; about the pad\r\n[Pad]\r\nMine=7\r\nautogold=1\r\nLeftDeadZone=0.2\r\n") == 0);
    PAD_CHECK(sText.find("\r\n\r\n[Last]\r\nEnd=1\r\n") != std::string::npos);

    // The first one cannot be read: it is not written over.
    if (geteuid() == 0) {
        printf("PadSettingsTest: root reads every file, unreadable case skipped\n");
    } else {
        PAD_CHECK(chmod(sPath.c_str(), 0) == 0);
        PAD_CHECK(!WriteSettingsFile(tIni.szPath, tOut));
        PAD_CHECK(chmod(sPath.c_str(), 0600) == 0);
        PAD_CHECK(ReadAll(sPath) == sText);
    }

    // The second file cannot be made: the first one is as it was, to the byte.
    const std::string sBlock = sPath + ".tmp";
    PAD_CHECK(mkdir(sBlock.c_str(), 0700) == 0);
    tOut.bAutoGold = false;
    PAD_CHECK(!WriteSettingsFile(tIni.szPath, tOut));
    PAD_CHECK(ReadAll(sPath) == sText);
    rmdir(sBlock.c_str());
    PAD_CHECK(WriteSettingsFile(tIni.szPath, tOut) && ReadAll(sPath) != sText);
}

// An ini from before the Version key: the two new defaults once, nothing else touched, and the player's later choice kept.
void TestUpgrade() {
    TempIni tIni;
    const std::string sPath = Win32Posix::Path_ToPosix(tIni.szPath);
    if (FILE* pFile = fopen(sPath.c_str(), "wb")) {
        fputs("[Video]\r\nScale=smooth\r\n[Pad]\r\nLeftDeadZone=0.31\r\nLabelToggle=0\r\nAutoGold=0\r\nHints=0\r\nMine=7\r\n\r\n"
              "[PadGame]\r\nSkill2=Third+X\r\n", pFile);
        fclose(pFile);
    }
    PAD_CHECK(UpgradeSettingsFile(tIni.szPath));
    PAD_CHECK(ReadAll(sPath) == "[Video]\r\nScale=smooth\r\n[Pad]\r\nLeftDeadZone=0.31\r\nLabelToggle=1\r\nAutoGold=1\r\nHints=0\r\nMine=7\r\n"
                                "Version=1\r\n\r\n[PadGame]\r\nSkill2=Third+X\r\n");
    Settings tIn;
    ReadSettingsFile(tIni.szPath, &tIn);
    PAD_CHECK(tIn.bLabelToggle && tIn.bLabelsShown && tIn.bAutoGold && !tIn.bHints);

    tIn.bLabelToggle = false;
    tIn.bAutoGold = false;
    PAD_CHECK(WriteSettingsFile(tIni.szPath, tIn));
    const std::string sChosen = ReadAll(sPath);
    PAD_CHECK(UpgradeSettingsFile(tIni.szPath));
    PAD_CHECK(ReadAll(sPath) == sChosen);
    ReadSettingsFile(tIni.szPath, &tIn);
    PAD_CHECK(!tIn.bLabelToggle && !tIn.bAutoGold);

    // No file: none is made.
    remove(sPath.c_str());
    PAD_CHECK(UpgradeSettingsFile(tIni.szPath));
    PAD_CHECK(access(sPath.c_str(), F_OK) != 0);

    // It cannot be written: said, and left as it was.
    if (FILE* pFile = fopen(sPath.c_str(), "wb")) {
        fputs("[Pad]\r\nAutoGold=0\r\n", pFile);
        fclose(pFile);
    }
    const std::string sBlock = sPath + ".tmp";
    PAD_CHECK(mkdir(sBlock.c_str(), 0700) == 0);
    PAD_CHECK(!UpgradeSettingsFile(tIni.szPath));
    PAD_CHECK(ReadAll(sPath) == "[Pad]\r\nAutoGold=0\r\n");
    rmdir(sBlock.c_str());
}

// A whole file as 0.2.1 leaves it, with a section and a key it does not know.
constexpr char kIni021[] =
    "[Pad]\r\n"
    "ShowControls=0\r\n"
    "LabelToggle=0\r\n"
    "AutoGold=0\r\n"
    "Version=1\r\n"
    "LeftDeadZone=0.31\r\n"
    "RightDeadZone=0.2\r\n"
    "TriggerPoint=0.5\r\n"
    "StickPress=0.5\r\n"
    "RepeatDelayMs=400\r\n"
    "RepeatIntervalMs=120\r\n"
    "PointerSpeed=1\r\n"
    "SwapSticks=0\r\n"
    "LabelsShown=0\r\n"
    "Hints=1\r\n"
    "ControlsSeenPad=1\r\n"
    "ControlsSeenTouch=1\r\n"
    "Mine=7\r\n"
    "[Mac]\r\n"
    "CmdAsCtrl=1\r\n"
    "[Touch]\r\n"
    "Controls=1\r\n"
    "Scale=1\r\n"
    "Opacity=0.6\r\n"
    "[PadGame]\r\n"
    "Interact=A\r\n"
    "Skill1=None\r\n"
    "Skill2=X\r\n"
    "Skill3=B\r\n"
    "Skill4=Y\r\n"
    "Skill5=RB\r\n"
    "Skill6=RT\r\n"
    "Skill7=Second+A\r\n"
    "Skill8=Second+X\r\n"
    "Skill9=Second+B\r\n"
    "Skill10=Second+Y\r\n"
    "Skill11=Second+RB\r\n"
    "Skill12=Second+RT\r\n"
    "Skill13=None\r\n"
    "Skill14=None\r\n"
    "Skill15=None\r\n"
    "Skill16=None\r\n"
    "SecondBar=LT\r\n"
    "ItemLabels=LB\r\n"
    "ToggleRun=L3\r\n"
    "Belt1=Left\r\n"
    "Belt2=Up\r\n"
    "Belt3=Right\r\n"
    "Belt4=Down\r\n"
    "MercBelt1=Labels+Left\r\n"
    "MercBelt2=Labels+Up\r\n"
    "MercBelt3=Labels+Right\r\n"
    "MercBelt4=Labels+Down\r\n"
    "SwapWeapons=R3\r\n"
    "Map=View\r\n"
    "Escape=Menu\r\n"
    "Inventory=Second+Up\r\n"
    "Character=Second+Left\r\n"
    "SkillTree=Second+Right\r\n"
    "Quests=Second+Down\r\n"
    "SkillList=Second+View\r\n"
    "[PadMenu]\r\n"
    "MenuSelect=A\r\n"
    "MenuUse=X\r\n"
    "MenuBack=B\r\n"
    "MenuClose=Menu\r\n"
    "MenuPrevTab=LB\r\n"
    "MenuNextTab=RB\r\n"
    "MenuShift=Y\r\n"
    "MenuUp=Up\r\n"
    "MenuDown=Down\r\n"
    "MenuLeft=Left\r\n"
    "MenuRight=Right\r\n"
    "MenuRemap=View\r\n"
    "MenuSellDrop=RT\r\n";

void WriteAll(const std::string& sPath, const std::string& sText) {
    if (FILE* pFile = fopen(sPath.c_str(), "wb")) {
        fwrite(sText.data(), 1, sText.size(), pFile);
        fclose(pFile);
    }
}

bool SameLoot(const Loot::LootList& tA, const Loot::LootList& tB) {
    return memcmp(tA.anLeast, tB.anLeast, sizeof(tA.anLeast)) == 0;
}

void TestIniOf021() {
    TempIni tIni;
    const std::string sPath = Win32Posix::Path_ToPosix(tIni.szPath);
    WriteAll(sPath, kIni021);
    PAD_CHECK(UpgradeSettingsFile(tIni.szPath));
    PAD_CHECK(ReadAll(sPath) == kIni021);
    Settings tIn;
    PAD_CHECK(ReadSettingsFile(tIni.szPath, &tIn, "") == 0);
    PAD_CHECK(tIn.eLootFilter == Loot::kFilterOff && !tIn.bRefillScrolls && !tIn.bRefillAmmo && !tIn.bRefillPotions && tIn.bStickPicks && tIn.nPlayers == 1);
    PAD_CHECK(SameLoot(tIn.tOwnLoot, Loot::kHideJunkList));
    PAD_CHECK(!tIn.bAutoGold && !tIn.bLabelToggle && !tIn.bLabelsShown && NearFloat(tIn.fLeftDeadZone, 0.31f));
    // Saved again: the old text to the byte, then the bigger stash's button and the new sections.
    PAD_CHECK(WriteSettingsFile(tIni.szPath, tIn, ""));
    const std::string sText = ReadAll(sPath);
    PAD_CHECK(sText.compare(0, strlen(kIni021), kIni021) == 0);
    PAD_CHECK(sText.substr(strlen(kIni021)) ==
              "MenuSecond=LT\r\n"
              "[Items]\r\nFilter=Off\r\nStickPicks=1\r\nRefillScrolls=0\r\nRefillAmmo=0\r\nRefillPotions=0\r\n"
              "[LootFilter]\r\nLowQuality=Hide\r\nNormal=Hide\r\nSuperior=Show\r\nSockets=Show\r\nMagic=Show\r\nRare=Show\r\n"
              "MagicJewelry=Show\r\nHealingPotions=All\r\nManaPotions=All\r\nThrowingPotions=Hide\r\nOtherPotions=Hide\r\nScrolls=Show\r\n"
              "Keys=Show\r\nAmmo=Hide\r\nGems=Normal\r\nGold=100\r\n"
              "[Players]\r\nDiabloII=1\r\n");
}

void TestItemSettings() {
    TempIni tIni;
    Settings tOut, tIn;
    DefaultSettings(&tOut);
    tOut.bRefillScrolls = tOut.bRefillAmmo = tOut.bRefillPotions = true;
    tOut.bStickPicks = false;
    // Every value of every row comes back, whatever the filter: a preset leaves the player's own list alone.
    for (int nValue = 0; nValue < Loot::kMaxLootValues; ++nValue) {
        for (int i = 0; i < Loot::kLootKindCount; ++i) {
            tOut.tOwnLoot.anLeast[i] = static_cast<uint8_t>((nValue + i) % Loot::kLootKinds[i].nValues);
        }
        for (int nFilter = 0; nFilter < Loot::kLootFilterCount; ++nFilter) {
            tOut.eLootFilter = static_cast<Loot::LootFilter>(nFilter);
            PAD_CHECK(WriteSettingsFile(tIni.szPath, tOut));
            PAD_CHECK(ReadSettingsFile(tIni.szPath, &tIn) == 0);
            PAD_CHECK(tIn.eLootFilter == tOut.eLootFilter && SameLoot(tIn.tOwnLoot, tOut.tOwnLoot));
        }
    }
    PAD_CHECK(tIn.bRefillScrolls && tIn.bRefillAmmo && tIn.bRefillPotions && !tIn.bStickPicks);

    WritePrivateProfileStringA("Items", "Filter", "Everything", tIni.szPath);
    WritePrivateProfileStringA("Items", "RefillScrolls", "2", tIni.szPath);
    WritePrivateProfileStringA("Items", "RefillAmmo", nullptr, tIni.szPath);
    WritePrivateProfileStringA("LootFilter", "LowQuality", "Super", tIni.szPath);  // another row's word
    WritePrivateProfileStringA("LootFilter", "Gems", "", tIni.szPath);
    WritePrivateProfileStringA("LootFilter", "Gold", "250", tIni.szPath);
    WritePrivateProfileStringA("LootFilter", "Keys", nullptr, tIni.szPath);
    WritePrivateProfileStringA("LootFilter", "HealingPotions", "super", tIni.szPath);
    PAD_CHECK(ReadSettingsFile(tIni.szPath, &tIn) == 5);
    PAD_CHECK(tIn.eLootFilter == Loot::kFilterOff && !tIn.bRefillScrolls && !tIn.bRefillAmmo && tIn.bRefillPotions);
    for (const Loot::LootKind eKind : {Loot::kLootLowQuality, Loot::kLootGems, Loot::kLootGold, Loot::kLootKeys}) {
        PAD_CHECK(tIn.tOwnLoot.anLeast[eKind] == Loot::kHideJunkList.anLeast[eKind]);
    }
    PAD_CHECK(tIn.tOwnLoot.anLeast[Loot::kLootHealing] == 4);
}

void TestPlayers() {
    TempIni tIni;
    const std::string sPath = Win32Posix::Path_ToPosix(tIni.szPath);
    const auto Players = [&](const char* szModId, int nErrors = 0) {
        Settings tIn;
        PAD_CHECK(ReadSettingsFile(tIni.szPath, &tIn, szModId) == nErrors);
        return tIn.nPlayers;
    };
    const auto Save = [&](const char* szModId, uint32_t nPlayers) {
        Settings tOut;
        ReadSettingsFile(tIni.szPath, &tOut, szModId);
        tOut.nPlayers = nPlayers;
        PAD_CHECK(WriteSettingsFile(tIni.szPath, tOut, szModId));
    };
    // Each game its own; a mod may even be called as Diablo II's key is.
    Save("", 3);
    Save("median-xl", 8);
    Save("diabloii", 5);
    PAD_CHECK(Players("") == 3 && Players("median-xl") == 8 && Players("diabloii") == 5 && Players("other") == 1);
    PAD_CHECK(Players(nullptr) == 3);  // the tests run no mod
    Save("median-xl", 2);
    PAD_CHECK(Players("") == 3 && Players("median-xl") == 2 && Players("diabloii") == 5);

    // What is no id never becomes a key.
    for (const char* szBad : {"Median", "a=b", "x]\r\n[Pad", "../up", "-a", " ", "a23456789012345678901234567890123"}) {
        const std::string sBefore = ReadAll(sPath);
        Save(szBad, 7);
        PAD_CHECK(ReadAll(sPath) == sBefore);
        PAD_CHECK(Players(szBad) == 1);
    }
    for (const char* szValue : {"0", "9", "-1", "two", "", "3.5"}) {
        WritePrivateProfileStringA("Players", "DiabloII", szValue, tIni.szPath);
        PAD_CHECK(Players("", 1) == 1);
    }
    WritePrivateProfileStringA("Players", "DiabloII", "8", tIni.szPath);
    PAD_CHECK(Players("") == 8);
}

void TestScreenState() {
    PAD_CHECK(GetLabelsState() == kLabelsFiltered && !AreAllLabelsShown() && !ArePlayersFixed());
    SetLabelsState(kLabelsAll);
    SetPlayersFixed(true);
    PAD_CHECK(GetLabelsState() == kLabelsAll && AreAllLabelsShown() && ArePlayersFixed());
    SetLabelsState(kLabelsOff);
    PAD_CHECK(!AreAllLabelsShown());
    SetLabelsState(kLabelsFiltered);
    SetPlayersFixed(false);
}

void TestBadValuesAndDuplicates() {
    TempIni tIni;
    PAD_CHECK(tIni.szPath[0] != '\0');

    WritePrivateProfileStringA("Pad", "LeftDeadZone", "NaN", tIni.szPath);
    WritePrivateProfileStringA("Pad", "RightDeadZone", "0.95", tIni.szPath);
    WritePrivateProfileStringA("Pad", "TriggerPoint", "-0.1", tIni.szPath);
    WritePrivateProfileStringA("Pad", "StickPress", "0,5", tIni.szPath);
    WritePrivateProfileStringA("Pad", "RepeatDelayMs", "-5", tIni.szPath);
    WritePrivateProfileStringA("Pad", "RepeatIntervalMs", "0", tIni.szPath);
    WritePrivateProfileStringA("Pad", "PointerSpeed", "inf", tIni.szPath);
    WritePrivateProfileStringA("Pad", "SwapSticks", "maybe", tIni.szPath);
    WritePrivateProfileStringA("Pad", "LabelToggle", "0", tIni.szPath);
    WritePrivateProfileStringA("Pad", "LabelsShown", "yes?", tIni.szPath);
    WritePrivateProfileStringA("Pad", "AutoGold", "2", tIni.szPath);
    WritePrivateProfileStringA("Pad", "Hints", "off?", tIni.szPath);
    WritePrivateProfileStringA("Touch", "Controls", "nope", tIni.szPath);
    WritePrivateProfileStringA("Touch", "Scale", "0.05", tIni.szPath);
    WritePrivateProfileStringA("Touch", "Opacity", "1.5", tIni.szPath);
    WritePrivateProfileStringA("PadGame", "Interact", "NotAButton", tIni.szPath);
    WritePrivateProfileStringA("PadGame", "Skill2", "Third+X", tIni.szPath);
    WritePrivateProfileStringA("PadGame", "Skill3", "Second+None", tIni.szPath);
    WritePrivateProfileStringA("PadGame", "Skill4", "", tIni.szPath);
    WritePrivateProfileStringA("PadGame", "Skill5", "A, B, Y", tIni.szPath);
    WritePrivateProfileStringA("PadMenu", "MenuSelect", "Second+A", tIni.szPath);

    // Duplicate bindings within one context: earlier command keeps it, later is cleared and counted.
    WritePrivateProfileStringA("PadGame", "Skill13", "Paddle1", tIni.szPath);
    WritePrivateProfileStringA("PadGame", "Skill14", "Paddle1", tIni.szPath);
    WritePrivateProfileStringA("PadGame", "Skill15", "Paddle2, Paddle2", tIni.szPath);
    WritePrivateProfileStringA("PadMenu", "MenuUse", "Paddle1", tIni.szPath);

    Settings tIn;
    int nErrors = ReadSettingsFile(tIni.szPath, &tIn);
    PAD_CHECK(nErrors == 22);
    PAD_CHECK(tIn.fLeftDeadZone == 0.2f);
    PAD_CHECK(tIn.fRightDeadZone == 0.2f);
    PAD_CHECK(tIn.fTriggerPoint == 0.5f);
    PAD_CHECK(tIn.fStickPress == 0.5f);
    PAD_CHECK(tIn.nRepeatDelayMs == 400);
    PAD_CHECK(tIn.nRepeatIntervalMs == 120);
    PAD_CHECK(tIn.fPointerSpeed == 1.0f);
    PAD_CHECK(!tIn.bSwapSticks);
    PAD_CHECK(!tIn.bLabelToggle);
    PAD_CHECK(tIn.bLabelsShown);
    PAD_CHECK(tIn.bAutoGold);
    PAD_CHECK(tIn.bHints);
    PAD_CHECK(tIn.bTouchControls);
    PAD_CHECK(tIn.fTouchScale == 1.0f);
    PAD_CHECK(tIn.fTouchOpacity == 0.6f);

    PAD_CHECK(SameBinding(tIn.aaBindings[kCmdInteract][0], Binding{kPadA, kLayerBase}));
    PAD_CHECK(SameBinding(tIn.aaBindings[kCmdSkill2][0], Binding{kPadX, kLayerBase}));
    PAD_CHECK(SameBinding(tIn.aaBindings[kCmdSkill3][0], Binding{kPadB, kLayerBase}));
    PAD_CHECK(SameBinding(tIn.aaBindings[kCmdSkill4][0], Binding{kPadY, kLayerBase}));
    PAD_CHECK(SameBinding(tIn.aaBindings[kCmdSkill5][0], Binding{kPadRB, kLayerBase}));
    PAD_CHECK(SameBinding(tIn.aaBindings[kCmdMenuSelect][0], Binding{kPadA, kLayerBase}));

    PAD_CHECK(SameBinding(tIn.aaBindings[kCmdSkill13][0], Binding{kPadPaddle1, kLayerBase}));
    PAD_CHECK(tIn.aaBindings[kCmdSkill14][0].eButton == kPadNone);
    PAD_CHECK(SameBinding(tIn.aaBindings[kCmdSkill15][0], Binding{kPadPaddle2, kLayerBase}));
    PAD_CHECK(tIn.aaBindings[kCmdSkill15][1].eButton == kPadNone);
    PAD_CHECK(SameBinding(tIn.aaBindings[kCmdMenuUse][0], Binding{kPadPaddle1, kLayerBase}));
}

void TestMissingFileAndPartialIni() {
    TempIni tIni;
    DeleteFileA(tIni.szPath);

    Settings tDefaults;
    DefaultSettings(&tDefaults);
    Settings tMissing;
    PAD_CHECK(ReadSettingsFile(tIni.szPath, &tMissing) == 0);
    PAD_CHECK(tMissing.fLeftDeadZone == tDefaults.fLeftDeadZone);
    PAD_CHECK(SameBinding(tMissing.aaBindings[kCmdInteract][0], Binding{kPadA, kLayerBase}));

    // Partial INI claiming another command's default clears the unmentioned default without counting an error.
    WritePrivateProfileStringA("PadGame", "Skill1", "X", tIni.szPath);
    Settings tPartial;
    PAD_CHECK(ReadSettingsFile(tIni.szPath, &tPartial) == 0);
    PAD_CHECK(SameBinding(tPartial.aaBindings[kCmdSkill1][0], Binding{kPadX, kLayerBase}));
    PAD_CHECK(tPartial.aaBindings[kCmdSkill2][0].eButton == kPadNone);

    PAD_CHECK(!WriteSettingsFile("C:\\no_such_dir_padsettings_test\\bad.ini", tDefaults));
}

bool SameBindings(const Settings& tA, const Settings& tB, Context eContext) {
    for (int i = 0; i < kCommandCount; ++i) {
        for (int s = 0; s < kBindingsPerCommand; ++s) {
            if (ContextOf(static_cast<Command>(i)) == eContext && !SameBinding(tA.aaBindings[i][s], tB.aaBindings[i][s])) {
                return false;
            }
        }
    }
    return true;
}

// Writes tSettings as version 0.1.0 did: every key but MenuSellDrop.
void WriteOldIni(const TempIni& tIni, const Settings& tSettings) {
    PAD_CHECK(WriteSettingsFile(tIni.szPath, tSettings));
    PAD_CHECK(WritePrivateProfileStringA("PadMenu", "MenuSellDrop", nullptr, tIni.szPath) != 0);
    const std::string sText = ReadAll(Win32Posix::Path_ToPosix(tIni.szPath));
    PAD_CHECK(sText.find("MenuSellDrop") == std::string::npos);
    PAD_CHECK(sText.find("MenuRemap=") != std::string::npos && sText.find("Version=1\r\n") != std::string::npos);
}

std::string SellDropKey(const TempIni& tIni) {
    char szValue[64] = {};
    GetPrivateProfileStringA("PadMenu", "MenuSellDrop", "missing", szValue, sizeof(szValue), tIni.szPath);
    return szValue;
}

void TestSellDropFromOldIni() {
    const Binding tRT{kPadRT, kLayerBase};
    const Binding tNone{};

    // RT is free in the menus: the new command gets it, and the player's own changes stay.
    {
        TempIni tIni;
        Settings tOld;
        DefaultSettings(&tOld);
        SetBinding(&tOld, kCmdSkill1, 0, Binding{kPadPaddle1, kLayerSecond});
        SetBinding(&tOld, kCmdMenuUse, 1, Binding{kPadPaddle3, kLayerBase});
        SetBinding(&tOld, kCmdMenuShift, 0, tNone);
        WriteOldIni(tIni, tOld);
        PAD_CHECK(UpgradeSettingsFile(tIni.szPath));
        Settings tIn;
        PAD_CHECK(ReadSettingsFile(tIni.szPath, &tIn) == 0);
        PAD_CHECK(SameBindings(tIn, tOld, kContextGame) && SameBindings(tIn, tOld, kContextMenu));
        PAD_CHECK(SameBinding(tIn.aaBindings[kCmdMenuSellDrop][0], tRT));
        PAD_CHECK(tIn.aaBindings[kCmdMenuSellDrop][1].eButton == kPadNone);
        PAD_CHECK(FindBinding(tIn, kContextGame, tRT) == kCmdSkill6);

        PAD_CHECK(WriteSettingsFile(tIni.szPath, tIn));
        PAD_CHECK(SellDropKey(tIni) == "RT");

        SetBinding(&tIn, kCmdMenuSellDrop, 0, Binding{kPadR3, kLayerBase});
        SetBinding(&tIn, kCmdMenuSellDrop, 1, Binding{kPadPaddle2, kLayerBase});
        PAD_CHECK(WriteSettingsFile(tIni.szPath, tIn));
        PAD_CHECK(SellDropKey(tIni) == "R3, Paddle2");
        Settings tChanged;
        PAD_CHECK(ReadSettingsFile(tIni.szPath, &tChanged) == 0);
        PAD_CHECK(SameBindings(tChanged, tIn, kContextMenu));

        SetBinding(&tIn, kCmdMenuSellDrop, 0, tNone);
        SetBinding(&tIn, kCmdMenuSellDrop, 1, tNone);
        PAD_CHECK(WriteSettingsFile(tIni.szPath, tIn));
        PAD_CHECK(SellDropKey(tIni) == "None");
        Settings tCleared;
        PAD_CHECK(ReadSettingsFile(tIni.szPath, &tCleared) == 0);
        PAD_CHECK(SameBindings(tCleared, tIn, kContextMenu));
        PAD_CHECK(FindBinding(tCleared, kContextMenu, tRT) == kNoCommand);
    }

    // The player already has RT on another menu command, in either slot: it stays there.
    for (int nSlot = 0; nSlot < kBindingsPerCommand; ++nSlot) {
        TempIni tIni;
        Settings tOld;
        DefaultSettings(&tOld);
        SetBinding(&tOld, kCmdMenuNextTab, nSlot, tRT);
        WriteOldIni(tIni, tOld);
        PAD_CHECK(UpgradeSettingsFile(tIni.szPath));
        Settings tIn;
        PAD_CHECK(ReadSettingsFile(tIni.szPath, &tIn) == 0);
        PAD_CHECK(SameBindings(tIn, tOld, kContextGame) && SameBindings(tIn, tOld, kContextMenu));
        PAD_CHECK(FindBinding(tIn, kContextMenu, tRT) == kCmdMenuNextTab);
        PAD_CHECK(SameBinding(tIn.aaBindings[kCmdMenuSellDrop][0], tNone));
        PAD_CHECK(SameBinding(tIn.aaBindings[kCmdMenuSellDrop][1], tNone));

        PAD_CHECK(WriteSettingsFile(tIni.szPath, tIn));
        PAD_CHECK(SellDropKey(tIni) == "None");
        Settings tAgain;
        PAD_CHECK(ReadSettingsFile(tIni.szPath, &tAgain) == 0);
        PAD_CHECK(SameBindings(tAgain, tIn, kContextGame) && SameBindings(tAgain, tIn, kContextMenu));

        SetBinding(&tAgain, kCmdMenuSellDrop, 0, tRT);
        PAD_CHECK(FindBinding(tAgain, kContextMenu, tRT) == kCmdMenuSellDrop);
        PAD_CHECK(tAgain.aaBindings[kCmdMenuNextTab][nSlot].eButton == kPadNone);
        PAD_CHECK(WriteSettingsFile(tIni.szPath, tAgain));
        Settings tBound;
        PAD_CHECK(ReadSettingsFile(tIni.szPath, &tBound) == 0);
        PAD_CHECK(SameBindings(tBound, tAgain, kContextMenu));
    }
}

void TestMenuSecondFromOldIni() {
    const Binding tLT{kPadLT, kLayerBase};
    const Binding tNone{};
    const auto Write021 = [](const TempIni& tIni, const Settings& tSettings) {
        PAD_CHECK(WriteSettingsFile(tIni.szPath, tSettings));
        PAD_CHECK(WritePrivateProfileStringA("PadMenu", "MenuSecond", nullptr, tIni.szPath) != 0);
        PAD_CHECK(ReadAll(Win32Posix::Path_ToPosix(tIni.szPath)).find("MenuSecond") == std::string::npos);
    };

    // 0.2.1 with defaults: LT is free in menus, so MenuSecond gets LT.
    {
        TempIni tIni;
        Settings tOld;
        DefaultSettings(&tOld);
        Write021(tIni, tOld);
        PAD_CHECK(UpgradeSettingsFile(tIni.szPath));
        Settings tIn;
        PAD_CHECK(ReadSettingsFile(tIni.szPath, &tIn) == 0);
        PAD_CHECK(SameBinding(tIn.aaBindings[kCmdMenuSecond][0], tLT));
        PAD_CHECK(tIn.aaBindings[kCmdMenuSecond][1].eButton == kPadNone);
        PAD_CHECK(FindBinding(tIn, kContextGame, tLT) == kCmdSecondBar);
    }

    // 0.2.1 with LT already bound to another menu command (slot 0 or 1): MenuSecond starts unbound.
    for (int nSlot = 0; nSlot < kBindingsPerCommand; ++nSlot) {
        TempIni tIni;
        Settings tOld;
        DefaultSettings(&tOld);
        SetBinding(&tOld, kCmdMenuPrevTab, nSlot, tLT);
        Write021(tIni, tOld);
        Settings tIn;
        PAD_CHECK(ReadSettingsFile(tIni.szPath, &tIn) == 0);
        PAD_CHECK(FindBinding(tIn, kContextMenu, tLT) == kCmdMenuPrevTab);
        PAD_CHECK(SameBinding(tIn.aaBindings[kCmdMenuSecond][0], tNone));
        PAD_CHECK(SameBinding(tIn.aaBindings[kCmdMenuSecond][1], tNone));
    }

    // Damaged MenuSecond line: counted as an error; gets LT if free, or unbound if LT is taken.
    {
        TempIni tIni;
        Settings tOld;
        DefaultSettings(&tOld);
        PAD_CHECK(WriteSettingsFile(tIni.szPath, tOld));
        PAD_CHECK(WritePrivateProfileStringA("PadMenu", "MenuSecond", "NotAButton", tIni.szPath) != 0);
        Settings tIn;
        PAD_CHECK(ReadSettingsFile(tIni.szPath, &tIn) == 1);
        PAD_CHECK(SameBinding(tIn.aaBindings[kCmdMenuSecond][0], tLT));

        SetBinding(&tOld, kCmdMenuShift, 0, tLT);
        PAD_CHECK(WriteSettingsFile(tIni.szPath, tOld));
        PAD_CHECK(WritePrivateProfileStringA("PadMenu", "MenuSecond", "Second+LT", tIni.szPath) != 0);
        PAD_CHECK(ReadSettingsFile(tIni.szPath, &tIn) == 1);
        PAD_CHECK(FindBinding(tIn, kContextMenu, tLT) == kCmdMenuShift);
        PAD_CHECK(SameBinding(tIn.aaBindings[kCmdMenuSecond][0], tNone));
    }
}

// Whether the pad logic gives eCommand for one of its buttons, alone or pressed while any other one is held.
bool CanPress(const Settings& tSettings, Command eCommand) {
    for (const Binding& tBinding : tSettings.aaBindings[eCommand]) {
        for (int nHold = 0; tBinding.eButton != kPadNone && nHold < kPadButtonCount; ++nHold) {
            const uint32_t nButton = ButtonBit(tBinding.eButton), nHeld = ButtonBit(static_cast<PadButton>(nHold));
            const uint32_t anSteps[] = {0, nHeld & ~nButton, nHeld | nButton};
            PadLogic* pLogic = CreatePadLogic();
            Intent tIntent = {};
            for (int i = 0; i < 3; ++i) {
                PadState tState = {};
                tState.bConnected = true;
                tState.nButtons = anSteps[i];
                StepPadLogic(pLogic, tState, tSettings, ContextOf(eCommand), 1000 + 16 * i, &tIntent);
            }
            DestroyPadLogic(pLogic);
            if (IsPressed(tIntent, eCommand)) {
                return true;
            }
        }
    }
    return false;
}

// What a pad player needs to open the settings and to use them.
bool HasWayOut(const Settings& tSettings) {
    return CanPress(tSettings, kCmdEscape) && CanPress(tSettings, kCmdMenuSelect) && CanPress(tSettings, kCmdMenuBack) &&
           CanPress(tSettings, kCmdMenuRemap) && (CanPress(tSettings, kCmdMenuUp) || CanPress(tSettings, kCmdMenuDown));
}

// Reads a file of szText alone; it must be complete enough to get to the settings, count no error and stay as it was.
Settings ReadText(const char* szText) {
    TempIni tIni;
    const std::string sPath = Win32Posix::Path_ToPosix(tIni.szPath);
    if (FILE* pFile = fopen(sPath.c_str(), "wb")) {
        fputs(szText, pFile);
        fclose(pFile);
    }
    Settings tIn;
    PAD_CHECK(ReadSettingsFile(tIni.szPath, &tIn) == 0);
    PAD_CHECK(ReadAll(sPath) == szText);
    if (!HasWayOut(tIn)) {
        printf("no way to the settings with: %s\n", szText);
        PAD_CHECK(false);
    }
    return tIn;
}

// A file that takes away what the settings need gets it back when it is read.
void TestNeededCommands() {
    const Binding tNone = {}, tView = {kPadView, kLayerBase}, tMenu = {kPadMenu, kLayerBase};
    Settings tDefaults;
    DefaultSettings(&tDefaults);
    const auto Is = [](const Settings& tIn, Command eCommand, Binding tFirst, Binding tSecond) {
        return SameBinding(tIn.aaBindings[eCommand][0], tFirst) && SameBinding(tIn.aaBindings[eCommand][1], tSecond);
    };

    // Nothing holds the default button, or a command that can do without it.
    PAD_CHECK(SameBindings(ReadText("[PadMenu]\r\nMenuRemap=None\r\n"), tDefaults, kContextMenu));
    PAD_CHECK(SameBindings(ReadText("[PadGame]\r\nEscape=None\r\n"), tDefaults, kContextGame));
    Settings tIn = ReadText("[PadGame]\r\nInteract=Menu\r\n");
    PAD_CHECK(Is(tIn, kCmdEscape, tMenu, tNone) && Is(tIn, kCmdInteract, tNone, tNone));
    PAD_CHECK(Is(tIn, kCmdSkill2, {kPadX, kLayerBase}, tNone));
    tIn = ReadText("[PadMenu]\r\nMenuUse=View, X\r\nMenuShift=Paddle1\r\n");
    PAD_CHECK(Is(tIn, kCmdMenuRemap, tView, tNone) && Is(tIn, kCmdMenuUse, tNone, {kPadX, kLayerBase}));
    PAD_CHECK(Is(tIn, kCmdMenuShift, {kPadPaddle1, kLayerBase}, tNone));
    tIn = ReadText("[PadMenu]\r\nMenuSelect=View, A\r\nMenuShift=Paddle1\r\n");
    PAD_CHECK(Is(tIn, kCmdMenuRemap, tView, tNone) && Is(tIn, kCmdMenuSelect, tNone, {kPadA, kLayerBase}));
    PAD_CHECK(Is(tIn, kCmdMenuShift, {kPadPaddle1, kLayerBase}, tNone));

    // Two that need the same button: the menus go back to their defaults, the game's buttons stay.
    for (const char* szText : {"[PadMenu]\r\nMenuSelect=View\r\nMenuShift=Paddle1\r\n[PadGame]\r\nSkill1=Paddle2\r\n",
                               "[PadMenu]\r\nMenuSelect=None\r\nMenuBack=A\r\n[PadGame]\r\nSkill1=Paddle2\r\n",
                               "[PadMenu]\r\nMenuUp=View\r\nMenuDown=None\r\n[PadGame]\r\nSkill1=Paddle2\r\n"}) {
        tIn = ReadText(szText);
        PAD_CHECK(SameBindings(tIn, tDefaults, kContextMenu));
        PAD_CHECK(Is(tIn, kCmdSkill1, {kPadPaddle2, kLayerBase}, tNone));
    }

    // Up or Down: one is enough, and Down does when Up's button is needed.
    tIn = ReadText("[PadMenu]\r\nMenuUp=None\r\nMenuDown=None\r\n");
    PAD_CHECK(Is(tIn, kCmdMenuUp, {kPadUp, kLayerBase}, tNone) && Is(tIn, kCmdMenuDown, tNone, tNone));
    tIn = ReadText("[PadMenu]\r\nMenuUp=None\r\nMenuDown=None\r\nMenuSelect=Up\r\n");
    PAD_CHECK(Is(tIn, kCmdMenuUp, tNone, tNone) && Is(tIn, kCmdMenuDown, {kPadDown, kLayerBase}, tNone));
    PAD_CHECK(Is(tIn, kCmdMenuSelect, {kPadUp, kLayerBase}, tNone));
    tIn = ReadText("[PadMenu]\r\nMenuUp=None\r\n");
    PAD_CHECK(Is(tIn, kCmdMenuUp, tNone, tNone) && Is(tIn, kCmdMenuDown, {kPadDown, kLayerBase}, tNone));

    // On a layer nothing holds it is out of reach; what the file gave stays beside the default.
    const Binding tLayered = {kPadMenu, kLayerSecond};
    tIn = ReadText("[PadGame]\r\nEscape=Second+Menu\r\n");
    PAD_CHECK(Is(tIn, kCmdEscape, tLayered, tNone));
    tIn = ReadText("[PadGame]\r\nEscape=Second+Menu\r\nSecondBar=None\r\n");
    PAD_CHECK(Is(tIn, kCmdEscape, tLayered, tMenu) && Is(tIn, kCmdSecondBar, tNone, tNone));
    tIn = ReadText("[PadGame]\r\nEscape=Second+Menu, Second+X\r\nSecondBar=None\r\n");
    PAD_CHECK(Is(tIn, kCmdEscape, tMenu, {kPadX, kLayerSecond}));
}

// Files at random: one with a way to the settings loads as it is written, any other one gets a way.
void TestNeededAtRandom() {
    static constexpr Command kGame[] = {kCmdEscape, kCmdSecondBar, kCmdItemLabels, kCmdInteract};
    static constexpr Command kMenu[] = {kCmdMenuSelect, kCmdMenuBack, kCmdMenuRemap, kCmdMenuUp, kCmdMenuDown, kCmdMenuUse};
    static constexpr PadButton kPool[] = {kPadA, kPadB, kPadView, kPadMenu, kPadUp, kPadDown, kPadLT, kPadLB, kPadNone};
    TempIni tIni;
    uint32_t nSeed = 20261223;
    const auto Random = [&nSeed](size_t nBelow) {
        nSeed = nSeed * 1103515245u + 12345u;
        return static_cast<size_t>(nSeed >> 16) % nBelow;
    };
    int nKept = 0, nMended = 0, nWrong = 0;
    for (int i = 0; i < 1000; ++i) {
        Settings tOut;
        DefaultSettings(&tOut);
        for (size_t n = Random(8) + 1; n > 0; --n) {
            const bool bGame = Random(3) == 0;
            const Command eCommand = bGame ? kGame[Random(4)] : kMenu[Random(6)];
            const bool bLayer = eCommand == kCmdEscape && Random(2) == 0;
            SetBinding(&tOut, eCommand, static_cast<int>(Random(2)),
                       Binding{kPool[Random(9)], bLayer ? static_cast<Layer>(1 + Random(2)) : kLayerBase});
        }
        PAD_CHECK(WriteSettingsFile(tIni.szPath, tOut));
        Settings tIn;
        PAD_CHECK(ReadSettingsFile(tIni.szPath, &tIn) == 0);
        if (HasWayOut(tOut)) {
            ++nKept;
            nWrong += !SameBindings(tIn, tOut, kContextGame) || !SameBindings(tIn, tOut, kContextMenu);
        } else {
            ++nMended;
            nWrong += !HasWayOut(tIn);
        }
    }
    PAD_CHECK(nWrong == 0);
    PAD_CHECK(nKept > 100 && nMended > 100);
}

void TestLocaleIndependence() {
    TempIni tIni;
    PAD_CHECK(tIni.szPath[0] != '\0');

    const char* szPrev = setlocale(LC_NUMERIC, nullptr);
    std::string sSaved = szPrev ? szPrev : "C";
    const char* const aCommaLocales[] = {"de_DE.UTF-8", "de_DE.utf8", "fr_FR.UTF-8", "fr_FR.utf8"};
    bool bComma = false;
    for (const char* szLoc : aCommaLocales) {
        if (setlocale(LC_NUMERIC, szLoc) != nullptr) {
            bComma = true;
            break;
        }
    }
    if (!bComma) {
        printf("SKIPPED %s: no locale with a decimal comma on this machine, so settings were not tested with one\n", __FILE__);
        return;
    }

    Settings tOut;
    DefaultSettings(&tOut);
    tOut.fLeftDeadZone = 0.25f;
    tOut.fTouchOpacity = 0.75f;
    PAD_CHECK(WriteSettingsFile(tIni.szPath, tOut));

    char szRaw[64] = {};
    PAD_CHECK(GetPrivateProfileStringA("Pad", "LeftDeadZone", "", szRaw, sizeof(szRaw), tIni.szPath) > 0);
    PAD_CHECK(strcmp(szRaw, "0.25") == 0);

    Settings tIn;
    PAD_CHECK(ReadSettingsFile(tIni.szPath, &tIn) == 0);
    PAD_CHECK(NearFloat(tIn.fLeftDeadZone, 0.25f));
    PAD_CHECK(NearFloat(tIn.fTouchOpacity, 0.75f));

    setlocale(LC_NUMERIC, sSaved.c_str());
}

}  // namespace

void TestPadSettings() {
    TestNames();
    TestDefaults();
    TestSetAndFindBinding();
    TestRoundTripAndOtherSection();
    TestOpacityMinimum();
    TestOneWrite();
    TestUpgrade();
    TestIniOf021();
    TestItemSettings();
    TestPlayers();
    TestScreenState();
    TestBadValuesAndDuplicates();
    TestMissingFileAndPartialIni();
    TestSellDropFromOldIni();
    TestMenuSecondFromOldIni();
    TestNeededCommands();
    TestNeededAtRandom();
    TestLocaleIndependence();
}
