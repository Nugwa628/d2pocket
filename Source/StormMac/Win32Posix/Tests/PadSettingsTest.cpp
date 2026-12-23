// Tests of PadSettings.cpp.
#include "Source/StormMac/Win32Posix/Win32PosixPad.h"
#include "Source/StormMac/Win32Posix/Tests/PadTest.h"

#include <string.h>

using namespace Win32Posix::Pad;

namespace {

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
    PAD_CHECK(!tSettings.bLabelToggle);
    PAD_CHECK(!tSettings.bAutoGold);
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

}  // namespace

void TestPadSettings() {
    TestNames();
    TestDefaults();
    TestSetAndFindBinding();
}
