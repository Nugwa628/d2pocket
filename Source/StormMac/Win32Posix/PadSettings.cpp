// Win32Posix: the pad and touch settings and bindings, kept in Win32Posix.ini. No SDL: the server build compiles it too.
#include "Source/StormMac/Win32Posix/Win32PosixPad.h"

#if !defined(_WIN32) && D2_BACKEND_POSIX

namespace Win32Posix::Pad {

namespace {

struct CommandMeta {
    const char* szKey;
    const char* szTitle;
};

constexpr CommandMeta kCommands[] = {
    {"Interact", "Interact"},
    {"Skill1", "Skill 1"},
    {"Skill2", "Skill 2"},
    {"Skill3", "Skill 3"},
    {"Skill4", "Skill 4"},
    {"Skill5", "Skill 5"},
    {"Skill6", "Skill 6"},
    {"Skill7", "Skill 7"},
    {"Skill8", "Skill 8"},
    {"Skill9", "Skill 9"},
    {"Skill10", "Skill 10"},
    {"Skill11", "Skill 11"},
    {"Skill12", "Skill 12"},
    {"Skill13", "Skill 13"},
    {"Skill14", "Skill 14"},
    {"Skill15", "Skill 15"},
    {"Skill16", "Skill 16"},
    {"SecondBar", "Second Bar"},
    {"ItemLabels", "Item Labels"},
    {"ToggleRun", "Toggle Run"},
    {"Belt1", "Belt 1"},
    {"Belt2", "Belt 2"},
    {"Belt3", "Belt 3"},
    {"Belt4", "Belt 4"},
    {"MercBelt1", "Merc Belt 1"},
    {"MercBelt2", "Merc Belt 2"},
    {"MercBelt3", "Merc Belt 3"},
    {"MercBelt4", "Merc Belt 4"},
    {"SwapWeapons", "Swap Weapons"},
    {"Map", "Map"},
    {"Escape", "Escape"},
    {"Inventory", "Inventory"},
    {"Character", "Character"},
    {"SkillTree", "Skill Tree"},
    {"Quests", "Quests"},
    {"SkillList", "Skill List"},
    {"MenuSelect", "Menu Select"},
    {"MenuUse", "Menu Use"},
    {"MenuBack", "Menu Back"},
    {"MenuClose", "Menu Close"},
    {"MenuPrevTab", "Previous Tab"},
    {"MenuNextTab", "Next Tab"},
    {"MenuShift", "Menu Shift"},
    {"MenuUp", "Menu Up"},
    {"MenuDown", "Menu Down"},
    {"MenuLeft", "Menu Left"},
    {"MenuRight", "Menu Right"},
    {"MenuRemap", "Remap Controls"},
};
static_assert(sizeof(kCommands) / sizeof(kCommands[0]) == kCommandCount, "kCommands must match Command");

constexpr const char* kButtonNames[] = {
    "A",
    "B",
    "X",
    "Y",
    "LB",
    "RB",
    "LT",
    "RT",
    "View",
    "Menu",
    "L3",
    "R3",
    "Up",
    "Down",
    "Left",
    "Right",
    "Paddle1",
    "Paddle2",
    "Paddle3",
    "Paddle4",
    "LeftStickUp",
    "LeftStickDown",
    "LeftStickLeft",
    "LeftStickRight",
    "RightStickUp",
    "RightStickDown",
    "RightStickLeft",
    "RightStickRight",
};
static_assert(sizeof(kButtonNames) / sizeof(kButtonNames[0]) == kPadButtonCount, "kButtonNames must match PadButton");

struct DefaultBind {
    Command eCommand;
    PadButton eButton;
    Layer eLayer;
};

constexpr DefaultBind kDefaultBindings[] = {
    {kCmdInteract, kPadA, kLayerBase},
    {kCmdSkill2, kPadX, kLayerBase},
    {kCmdSkill3, kPadB, kLayerBase},
    {kCmdSkill4, kPadY, kLayerBase},
    {kCmdSkill5, kPadRB, kLayerBase},
    {kCmdSkill6, kPadRT, kLayerBase},
    {kCmdSecondBar, kPadLT, kLayerBase},
    {kCmdItemLabels, kPadLB, kLayerBase},
    {kCmdToggleRun, kPadL3, kLayerBase},
    {kCmdSwapWeapons, kPadR3, kLayerBase},
    {kCmdBelt1, kPadLeft, kLayerBase},
    {kCmdBelt2, kPadUp, kLayerBase},
    {kCmdBelt3, kPadRight, kLayerBase},
    {kCmdBelt4, kPadDown, kLayerBase},
    {kCmdMap, kPadView, kLayerBase},
    {kCmdEscape, kPadMenu, kLayerBase},
    {kCmdSkill7, kPadA, kLayerSecond},
    {kCmdSkill8, kPadX, kLayerSecond},
    {kCmdSkill9, kPadB, kLayerSecond},
    {kCmdSkill10, kPadY, kLayerSecond},
    {kCmdSkill11, kPadRB, kLayerSecond},
    {kCmdSkill12, kPadRT, kLayerSecond},
    {kCmdInventory, kPadUp, kLayerSecond},
    {kCmdCharacter, kPadLeft, kLayerSecond},
    {kCmdSkillTree, kPadRight, kLayerSecond},
    {kCmdQuests, kPadDown, kLayerSecond},
    {kCmdSkillList, kPadView, kLayerSecond},
    {kCmdMercBelt1, kPadLeft, kLayerLabels},
    {kCmdMercBelt2, kPadUp, kLayerLabels},
    {kCmdMercBelt3, kPadRight, kLayerLabels},
    {kCmdMercBelt4, kPadDown, kLayerLabels},
    {kCmdMenuSelect, kPadA, kLayerBase},
    {kCmdMenuUse, kPadX, kLayerBase},
    {kCmdMenuBack, kPadB, kLayerBase},
    {kCmdMenuClose, kPadMenu, kLayerBase},
    {kCmdMenuPrevTab, kPadLB, kLayerBase},
    {kCmdMenuNextTab, kPadRB, kLayerBase},
    {kCmdMenuShift, kPadY, kLayerBase},
    {kCmdMenuUp, kPadUp, kLayerBase},
    {kCmdMenuDown, kPadDown, kLayerBase},
    {kCmdMenuLeft, kPadLeft, kLayerBase},
    {kCmdMenuRight, kPadRight, kLayerBase},
    {kCmdMenuRemap, kPadView, kLayerBase},
};

Settings s_tSettings;

}  // namespace

const Settings& GetSettings() {
    return s_tSettings;
}

bool SaveSettings(const Settings& tSettings) {
    s_tSettings = tSettings;
    return false;
}

void DefaultSettings(Settings* pSettings) {
    if (!pSettings) {
        return;
    }
    *pSettings = Settings();
    for (const DefaultBind& tBind : kDefaultBindings) {
        pSettings->aaBindings[tBind.eCommand][0] = Binding{tBind.eButton, tBind.eLayer};
    }
}

int ReadSettingsFile(const char* szIniFile, Settings* pSettings) {
    (void)szIniFile;
    DefaultSettings(pSettings);
    return 0;
}

bool WriteSettingsFile(const char* szIniFile, const Settings& tSettings) {
    (void)szIniFile;
    (void)tSettings;
    return false;
}

void SetBinding(Settings* pSettings, Command eCommand, int nSlot, Binding tBinding) {
    if (!pSettings || eCommand >= kCommandCount || nSlot < 0 || nSlot >= kBindingsPerCommand) {
        return;
    }
    if (tBinding.eButton >= kPadButtonCount || tBinding.eLayer >= kLayerCount) {
        pSettings->aaBindings[eCommand][nSlot] = Binding{};
        return;
    }
    const Context eContext = ContextOf(eCommand);
    if (eContext == kContextMenu) {
        tBinding.eLayer = kLayerBase;
    }
    for (int i = 0; i < kCommandCount; ++i) {
        if (ContextOf(static_cast<Command>(i)) != eContext) {
            continue;
        }
        for (int s = 0; s < kBindingsPerCommand; ++s) {
            if (SameBinding(pSettings->aaBindings[i][s], tBinding)) {
                pSettings->aaBindings[i][s] = Binding{};
            }
        }
    }
    pSettings->aaBindings[eCommand][nSlot] = tBinding;
}

Command FindBinding(const Settings& tSettings, Context eContext, Binding tBinding) {
    if (eContext >= kContextCount || tBinding.eButton >= kPadButtonCount || tBinding.eLayer >= kLayerCount) {
        return kNoCommand;
    }
    for (int i = 0; i < kCommandCount; ++i) {
        if (ContextOf(static_cast<Command>(i)) != eContext) {
            continue;
        }
        for (int s = 0; s < kBindingsPerCommand; ++s) {
            if (SameBinding(tSettings.aaBindings[i][s], tBinding)) {
                return static_cast<Command>(i);
            }
        }
    }
    return kNoCommand;
}

const char* CommandKey(Command eCommand) {
    return eCommand < kCommandCount ? kCommands[eCommand].szKey : "";
}

const char* CommandTitle(Command eCommand) {
    return eCommand < kCommandCount ? kCommands[eCommand].szTitle : "";
}

const char* ButtonName(PadButton eButton) {
    return eButton < kPadButtonCount ? kButtonNames[eButton] : "";
}

}  // namespace Win32Posix::Pad

#endif  // !defined(_WIN32) && D2_BACKEND_POSIX
