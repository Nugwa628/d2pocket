// Win32Posix: the pad and touch settings and bindings, kept in Win32Posix.ini. No SDL: the server build compiles it too.
#if !defined(_WIN32) && D2_BACKEND_POSIX

#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>

#include "Source/StormMac/Win32Posix/ModId.h"
#include "Source/StormMac/Win32Posix/Win32PosixHost.h"
#include "Source/StormMac/Win32Posix/Win32PosixKernelPriv.h"
#include "Source/StormMac/Win32Posix/Win32PosixPad.h"

namespace Win32Posix::Pad {

namespace {

namespace Loot = ::D2Client::Input;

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
    {"MenuSellDrop", "Sell or Drop"},
    {"MenuSecond", "More in Stash"},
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
    {kCmdMenuSellDrop, kPadRT, kLayerBase},
    {kCmdMenuSecond, kPadLT, kLayerBase},
};

constexpr char kMissingSentinel[] = "\x01";
constexpr char kVersionKey[] = "Version";  // in [Pad]; missing in an ini from before the labels were always shown
constexpr uint32_t kVersion = 1;
constexpr const char* kUnboundToken = "None";
constexpr const char* kPlayersDiablo = "DiabloII";

Settings s_tSettings;
bool s_bLoaded = false;
LabelsState s_eLabelsState = kLabelsFiltered;
bool s_bPlayersFixed = false;

std::string Trim(const char* szBegin, const char* szEnd) {
    while (szBegin < szEnd && (*szBegin == ' ' || *szBegin == '\t')) {
        ++szBegin;
    }
    while (szEnd > szBegin && (szEnd[-1] == ' ' || szEnd[-1] == '\t')) {
        --szEnd;
    }
    return std::string(szBegin, static_cast<size_t>(szEnd - szBegin));
}

bool ReadIniKey(const char* szIniFile, const char* szSection, const char* szKey, char* szOut, size_t nSize) {
    DWORD nRead = GetPrivateProfileStringA(szSection, szKey, kMissingSentinel, szOut, static_cast<DWORD>(nSize), szIniFile);
    if (nRead == 1 && szOut[0] == kMissingSentinel[0]) {
        return false;
    }
    return true;
}

void LogInvalid(const char* szSection, const char* szKey, const char* szValue) {
    fprintf(stderr, "Win32Posix: [%s] %s: ignoring invalid value \"%s\"\n", szSection, szKey, szValue);
}

// Parses a finite ASCII decimal float with '.' only, independent of LC_NUMERIC.
bool ParseFloatAscii(const char* szText, float* pfOut) {
    if (!szText || !*szText) {
        return false;
    }
    const char* p = szText;
    bool bNeg = false;
    if (*p == '-') {
        bNeg = true;
        ++p;
    } else if (*p == '+') {
        ++p;
    }
    uint64_t uMantissa = 0;
    int nDigits = 0;
    int nSigDigits = 0;
    int nExpAdjust = 0;
    while (*p >= '0' && *p <= '9') {
        ++nDigits;
        if (uMantissa != 0 || *p != '0') {
            if (nSigDigits < 18) {
                uMantissa = uMantissa * 10u + static_cast<uint64_t>(*p - '0');
                ++nSigDigits;
            } else {
                ++nExpAdjust;
            }
        }
        ++p;
    }
    if (*p == '.') {
        ++p;
        while (*p >= '0' && *p <= '9') {
            ++nDigits;
            if (nSigDigits < 18) {
                if (uMantissa != 0 || *p != '0') {
                    uMantissa = uMantissa * 10u + static_cast<uint64_t>(*p - '0');
                    ++nSigDigits;
                }
                if (nExpAdjust > -10000) {
                    --nExpAdjust;
                }
            }
            ++p;
        }
    }
    if (nDigits == 0) {
        return false;
    }
    int nExp = 0;
    if (*p == 'e' || *p == 'E') {
        ++p;
        bool bExpNeg = false;
        if (*p == '-') {
            bExpNeg = true;
            ++p;
        } else if (*p == '+') {
            ++p;
        }
        if (*p < '0' || *p > '9') {
            return false;
        }
        while (*p >= '0' && *p <= '9') {
            if (nExp < 10000) {
                nExp = nExp * 10 + (*p - '0');
            }
            ++p;
        }
        if (bExpNeg) {
            nExp = -nExp;
        }
    }
    if (*p != '\0') {
        return false;
    }
    double dVal = static_cast<double>(uMantissa);
    if (dVal != 0.0) {
        int nTotalExp = nExp + nExpAdjust;
        if (nTotalExp > 308) {
            return false;
        }
        if (nTotalExp < -324) {
            dVal = 0.0;
        } else {
            dVal *= pow(10.0, static_cast<double>(nTotalExp));
        }
    }
    if (bNeg) {
        dVal = -dVal;
    }
    float fVal = static_cast<float>(dVal);
    if (!isfinite(fVal)) {
        return false;
    }
    *pfOut = fVal;
    return true;
}

// Formats a finite float with '.' and up to 6 fractional digits, independent of LC_NUMERIC.
void FormatFloatAscii(float fVal, char* szOut, size_t nSize) {
    if (!isfinite(fVal)) {
        snprintf(szOut, nSize, "NaN");
        return;
    }
    bool bNeg = fVal < 0.0f;
    double dAbs = bNeg ? -static_cast<double>(fVal) : static_cast<double>(fVal);
    uint64_t nScaled = static_cast<uint64_t>(dAbs * 1000000.0 + 0.5);
    uint64_t nWhole = nScaled / 1000000u;
    uint64_t nFrac = nScaled % 1000000u;
    if (nScaled == 0) {
        bNeg = false;
    }
    if (nFrac == 0) {
        snprintf(szOut, nSize, "%s%llu", bNeg ? "-" : "", static_cast<unsigned long long>(nWhole));
        return;
    }
    char szFrac[16];
    snprintf(szFrac, sizeof(szFrac), "%06llu", static_cast<unsigned long long>(nFrac));
    int nEnd = 6;
    while (nEnd > 0 && szFrac[nEnd - 1] == '0') {
        --nEnd;
    }
    szFrac[nEnd] = '\0';
    snprintf(szOut, nSize, "%s%llu.%s", bNeg ? "-" : "", static_cast<unsigned long long>(nWhole), szFrac);
}

bool ParseUint32Ascii(const char* szText, uint32_t nMin, uint32_t nMax, uint32_t* pnOut) {
    if (!szText || !*szText) {
        return false;
    }
    uint64_t nVal = 0;
    for (const char* p = szText; *p; ++p) {
        if (*p < '0' || *p > '9') {
            return false;
        }
        nVal = nVal * 10u + static_cast<uint64_t>(*p - '0');
        if (nVal > nMax) {
            return false;
        }
    }
    if (nVal < nMin) {
        return false;
    }
    *pnOut = static_cast<uint32_t>(nVal);
    return true;
}

bool ParseBoolAscii(const char* szText, bool* pbOut) {
    if (!szText || !*szText) {
        return false;
    }
    if (strcmp(szText, "1") == 0 || strcasecmp(szText, "true") == 0) {
        *pbOut = true;
        return true;
    }
    if (strcmp(szText, "0") == 0 || strcasecmp(szText, "false") == 0) {
        *pbOut = false;
        return true;
    }
    return false;
}

PadButton ParseButtonName(const char* szName) {
    for (int i = 0; i < kPadButtonCount; ++i) {
        if (strcasecmp(szName, kButtonNames[i]) == 0) {
            return static_cast<PadButton>(i);
        }
    }
    return kPadNone;
}

// Binding format: "None", "<Button>", or "Second+<Button>" / "Labels+<Button>"; a second slot follows ", ".
bool ParseOneBinding(const std::string& sToken, Context eContext, Binding* pOut) {
    if (sToken.empty()) {
        return false;
    }
    if (strcasecmp(sToken.c_str(), kUnboundToken) == 0) {
        *pOut = Binding{};
        return true;
    }
    Layer eLayer = kLayerBase;
    std::string sBtn = sToken;
    size_t nPlus = sToken.find('+');
    if (nPlus != std::string::npos) {
        if (eContext == kContextMenu || sToken.find('+', nPlus + 1) != std::string::npos) {
            return false;
        }
        std::string sLayer = Trim(sToken.c_str(), sToken.c_str() + nPlus);
        sBtn = Trim(sToken.c_str() + nPlus + 1, sToken.c_str() + sToken.size());
        if (strcasecmp(sLayer.c_str(), "Second") == 0) {
            eLayer = kLayerSecond;
        } else if (strcasecmp(sLayer.c_str(), "Labels") == 0) {
            eLayer = kLayerLabels;
        } else {
            return false;
        }
    }
    PadButton eButton = ParseButtonName(sBtn.c_str());
    if (eButton == kPadNone) {
        return false;
    }
    *pOut = Binding{eButton, eLayer};
    return true;
}

bool ParseBindingPair(const char* szValue, Context eContext, Binding aOut[kBindingsPerCommand]) {
    aOut[0] = Binding{};
    aOut[1] = Binding{};
    if (!szValue || !*szValue) {
        return false;
    }
    const char* szComma = strchr(szValue, ',');
    if (!szComma) {
        return ParseOneBinding(Trim(szValue, szValue + strlen(szValue)), eContext, &aOut[0]);
    }
    if (strchr(szComma + 1, ',') != nullptr) {
        return false;
    }
    std::string sFirst = Trim(szValue, szComma);
    std::string sSecond = Trim(szComma + 1, szValue + strlen(szValue));
    return ParseOneBinding(sFirst, eContext, &aOut[0]) && ParseOneBinding(sSecond, eContext, &aOut[1]);
}

std::string FormatOneBinding(Binding tBind, Context eContext) {
    if (tBind.eButton >= kPadButtonCount || tBind.eLayer >= kLayerCount) {
        return kUnboundToken;
    }
    const char* szBtn = kButtonNames[tBind.eButton];
    if (eContext == kContextGame && tBind.eLayer == kLayerSecond) {
        return std::string("Second+") + szBtn;
    }
    if (eContext == kContextGame && tBind.eLayer == kLayerLabels) {
        return std::string("Labels+") + szBtn;
    }
    return szBtn;
}

std::string FormatBindingPair(const Binding aBinds[kBindingsPerCommand], Context eContext) {
    std::string sFirst = FormatOneBinding(aBinds[0], eContext);
    if (aBinds[1].eButton >= kPadButtonCount || aBinds[1].eLayer >= kLayerCount) {
        return sFirst;
    }
    return sFirst + ", " + FormatOneBinding(aBinds[1], eContext);
}

void ReadFloatKey(const char* szIniFile, const char* szSection, const char* szKey, float fMin, float fMax,
                  float* pfTarget, int* pnErrors) {
    char szValue[128];
    if (!ReadIniKey(szIniFile, szSection, szKey, szValue, sizeof(szValue))) {
        return;
    }
    float fVal = 0.0f;
    if (!ParseFloatAscii(szValue, &fVal) || fVal < fMin || fVal > fMax) {
        LogInvalid(szSection, szKey, szValue);
        ++(*pnErrors);
        return;
    }
    *pfTarget = fVal;
}

void ReadUint32Key(const char* szIniFile, const char* szSection, const char* szKey, uint32_t nMin, uint32_t nMax,
                   uint32_t* pnTarget, int* pnErrors) {
    char szValue[128];
    if (!ReadIniKey(szIniFile, szSection, szKey, szValue, sizeof(szValue))) {
        return;
    }
    uint32_t nVal = 0;
    if (!ParseUint32Ascii(szValue, nMin, nMax, &nVal)) {
        LogInvalid(szSection, szKey, szValue);
        ++(*pnErrors);
        return;
    }
    *pnTarget = nVal;
}

void ReadBoolKey(const char* szIniFile, const char* szSection, const char* szKey, bool* pbTarget, int* pnErrors) {
    char szValue[128];
    if (!ReadIniKey(szIniFile, szSection, szKey, szValue, sizeof(szValue))) {
        return;
    }
    bool bVal = false;
    if (!ParseBoolAscii(szValue, &bVal)) {
        LogInvalid(szSection, szKey, szValue);
        ++(*pnErrors);
        return;
    }
    *pbTarget = bVal;
}

// Reads one of nValues words into *pnTarget, its index.
void ReadWordKey(const char* szIniFile, const char* szSection, const char* szKey, const Loot::LootValue* pValues, int nValues,
                 uint8_t* pnTarget, int* pnErrors) {
    char szValue[128];
    if (!ReadIniKey(szIniFile, szSection, szKey, szValue, sizeof(szValue))) {
        return;
    }
    for (int i = 0; i < nValues; ++i) {
        if (strcasecmp(szValue, pValues[i].szKey) == 0) {
            *pnTarget = static_cast<uint8_t>(i);
            return;
        }
    }
    LogInvalid(szSection, szKey, szValue);
    ++(*pnErrors);
}

// The key in [Players] of a mod, of Diablo II ("") or of the running game (NULL); empty for what is no mod's id.
std::string PlayersKey(const char* szModId) {
    const std::string sId = szModId ? szModId : ModId();
    if (sId.empty()) {
        return kPlayersDiablo;
    }
    if (!PhoneSetup::IsModId(sId)) {
        return std::string();
    }
    // Keys have no case. No id has a dot, so this is no other mod's.
    return strcasecmp(sId.c_str(), kPlayersDiablo) == 0 ? sId + ".mod" : sId;
}

// Sets a key as WritePrivateProfileString does: a new one goes after the section's last, ahead of the blank lines that close it.
void SetKey(IniFile* pIni, const char* szSection, const char* szKey, const std::string& sValue) {
    IniFile::Section& tSection = pIni->Get(szSection);
    if (IniFile::Entry* pEntry = IniFile::Find(tSection, szKey)) {
        pEntry->sValue = sValue;
        return;
    }
    auto& aEntries = tSection.aEntries;
    size_t nAt = aEntries.size();
    while (nAt > 0 && aEntries[nAt - 1].sKey.empty() && aEntries[nAt - 1].sLine.find_first_not_of(" \t") == std::string::npos) {
        --nAt;
    }
    aEntries.insert(aEntries.begin() + static_cast<long>(nAt), IniFile::Entry{szKey, sValue, std::string()});
}

void SetFloatKey(IniFile* pIni, const char* szSection, const char* szKey, float fVal) {
    char szValue[64];
    FormatFloatAscii(fVal, szValue, sizeof(szValue));
    SetKey(pIni, szSection, szKey, szValue);
}

void SetUint32Key(IniFile* pIni, const char* szSection, const char* szKey, uint32_t nVal) {
    SetKey(pIni, szSection, szKey, std::to_string(nVal));
}

void SetBoolKey(IniFile* pIni, const char* szSection, const char* szKey, bool bVal) {
    SetKey(pIni, szSection, szKey, bVal ? "1" : "0");
}

void ReadContextBindings(const char* szIniFile, const char* szSection, Context eContext, Settings* pSettings,
                         int* pnErrors) {
    Binding aaParsed[kCommandCount][kBindingsPerCommand];
    bool abPresent[kCommandCount] = {};
    for (int i = 0; i < kCommandCount; ++i) {
        const Command eCmd = static_cast<Command>(i);
        if (ContextOf(eCmd) != eContext) {
            continue;
        }
        char szValue[128];
        if (!ReadIniKey(szIniFile, szSection, kCommands[i].szKey, szValue, sizeof(szValue))) {
            continue;
        }
        if (!ParseBindingPair(szValue, eContext, aaParsed[i])) {
            LogInvalid(szSection, kCommands[i].szKey, szValue);
            ++(*pnErrors);
            continue;
        }
        abPresent[i] = true;
    }

    // Earlier command in Command order keeps a duplicate binding; later duplicates are cleared and counted.
    bool aClaimed[kLayerCount][kPadButtonCount] = {};
    for (int i = 0; i < kCommandCount; ++i) {
        const Command eCmd = static_cast<Command>(i);
        if (ContextOf(eCmd) != eContext || !abPresent[i]) {
            continue;
        }
        for (int s = 0; s < kBindingsPerCommand; ++s) {
            Binding tBind = aaParsed[i][s];
            if (tBind.eButton != kPadNone) {
                if (aClaimed[tBind.eLayer][tBind.eButton]) {
                    std::string sText = FormatOneBinding(tBind, eContext);
                    fprintf(stderr, "Win32Posix: [%s] %s: duplicate binding \"%s\", cleared\n", szSection,
                            kCommands[i].szKey, sText.c_str());
                    ++(*pnErrors);
                    tBind = Binding{};
                } else {
                    aClaimed[tBind.eLayer][tBind.eButton] = true;
                }
            }
            pSettings->aaBindings[i][s] = tBind;
        }
    }

    for (int i = 0; i < kCommandCount; ++i) {
        const Command eCmd = static_cast<Command>(i);
        if (ContextOf(eCmd) != eContext || abPresent[i]) {
            continue;
        }
        for (int s = 0; s < kBindingsPerCommand; ++s) {
            const Binding tBind = pSettings->aaBindings[i][s];
            if (tBind.eButton != kPadNone && aClaimed[tBind.eLayer][tBind.eButton]) {
                pSettings->aaBindings[i][s] = Binding{};
            }
        }
    }
}

const char* SectionOf(Context eContext) {
    return eContext == kContextGame ? "PadGame" : "PadMenu";
}

// Whether a pad can give eCommand: with a button alone, or in the game with one while another holds its layer. A button that
// holds the layer itself always gives its own command; the other layer's button gives what is bound to it on this one.
bool IsReachable(const Settings& tSettings, Command eCommand) {
    for (const Binding& tBinding : tSettings.aaBindings[eCommand]) {
        if (tBinding.eButton == kPadNone) {
            continue;
        }
        if (tBinding.eLayer == kLayerBase) {
            return true;
        }
        if (ContextOf(eCommand) != kContextGame) {
            continue;  // menus have no layers
        }
        bool bHeld = false, bHolds = false;
        for (const Binding& tHold : tSettings.aaBindings[tBinding.eLayer == kLayerSecond ? kCmdSecondBar : kCmdItemLabels]) {
            if (tHold.eButton != kPadNone && tHold.eLayer == kLayerBase) {
                (tHold.eButton == tBinding.eButton ? bHolds : bHeld) = true;
            }
        }
        if (bHeld && !bHolds) {
            return true;
        }
    }
    return false;
}

// What the menus, and the way to the remapping screen, cannot do without. kCmdMenuUp stands for Up or Down: either one gets to
// every row, as the lists go round; left and right do not.
constexpr Command kNeeded[] = {kCmdMenuSelect, kCmdMenuBack, kCmdMenuRemap, kCmdEscape, kCmdMenuUp};

bool IsNeedMet(const Settings& tSettings, Command eNeeded) {
    return IsReachable(tSettings, eNeeded) || (eNeeded == kCmdMenuUp && IsReachable(tSettings, kCmdMenuDown));
}

// Gives eCommand its default button, in a free slot if it has one. False, and nothing changed, when that takes away something needed.
bool RestoreDefault(Settings* pSettings, Command eCommand, const Settings& tDefaults) {
    const Binding tBinding = tDefaults.aaBindings[eCommand][0];
    const Binding* pBindings = pSettings->aaBindings[eCommand];
    const int nSlot = pBindings[0].eButton != kPadNone && pBindings[1].eButton == kPadNone ? 1 : 0;
    Settings tNew = *pSettings;
    SetBinding(&tNew, eCommand, nSlot, tBinding);
    if (FindLostCommand(*pSettings, tNew) != kNoCommand) {
        return false;
    }
    const Command eOld = FindBinding(*pSettings, ContextOf(eCommand), tBinding);
    fprintf(stderr, "Win32Posix: [%s] %s: out of a pad's reach, given its default \"%s\"%s%s\n", SectionOf(ContextOf(eCommand)),
            CommandKey(eCommand), ButtonName(tBinding.eButton), eOld != kNoCommand ? ", taken from " : "", CommandKey(eOld));
    *pSettings = tNew;
    return true;
}

// Gives back what a file took away of kNeeded; a context where single buttons cannot do it goes back to its defaults.
void RestoreNeeded(Settings* pSettings) {
    Settings tDefaults;
    DefaultSettings(&tDefaults);
    for (Command eNeeded : kNeeded) {
        if (IsNeedMet(*pSettings, eNeeded) || RestoreDefault(pSettings, eNeeded, tDefaults) ||
            (eNeeded == kCmdMenuUp && RestoreDefault(pSettings, kCmdMenuDown, tDefaults))) {
            continue;
        }
        const Context eContext = ContextOf(eNeeded);
        fprintf(stderr, "Win32Posix: [%s] %s: out of a pad's reach and its default is needed elsewhere, all of the section set to defaults\n",
                SectionOf(eContext), CommandKey(eNeeded));
        for (int i = 0; i < kCommandCount; ++i) {
            for (int s = 0; ContextOf(static_cast<Command>(i)) == eContext && s < kBindingsPerCommand; ++s) {
                pSettings->aaBindings[i][s] = tDefaults.aaBindings[i][s];
            }
        }
    }
}

}  // namespace

const Settings& GetSettings() {
    if (!s_bLoaded) {
        UpgradeSettingsFile(POSIX_SettingsFile());
        ReadSettingsFile(POSIX_SettingsFile(), &s_tSettings);
        s_bLoaded = true;
    }
    return s_tSettings;
}

bool SaveSettings(const Settings& tSettings) {
    s_tSettings = tSettings;
    s_bLoaded = true;
    return WriteSettingsFile(POSIX_SettingsFile(), s_tSettings);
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

bool UpgradeSettingsFile(const char* szIniFile) {
    if (!szIniFile || !*szIniFile) {
        return false;
    }
    const std::string sPath = Path_ToPosix(szIniFile);
    IniFile tIni;
    if (!tIni.Load(sPath) || IniFile::Find(tIni.Get("Pad"), kVersionKey)) {
        return true;
    }
    const Settings tNew;
    SetBoolKey(&tIni, "Pad", "LabelToggle", tNew.bLabelToggle);
    SetBoolKey(&tIni, "Pad", "AutoGold", tNew.bAutoGold);
    SetUint32Key(&tIni, "Pad", kVersionKey, kVersion);
    if (!tIni.Save(sPath)) {
        fprintf(stderr, "Win32Posix: cannot write the upgraded settings to %s\n", sPath.c_str());
        return false;
    }
    return true;
}

int ReadSettingsFile(const char* szIniFile, Settings* pSettings, const char* szModId) {
    if (!pSettings) {
        return 0;
    }
    DefaultSettings(pSettings);
    if (!szIniFile || !*szIniFile) {
        return 0;
    }
    int nErrors = 0;
    ReadFloatKey(szIniFile, "Pad", "LeftDeadZone", 0.0f, 0.9f, &pSettings->fLeftDeadZone, &nErrors);
    ReadFloatKey(szIniFile, "Pad", "RightDeadZone", 0.0f, 0.9f, &pSettings->fRightDeadZone, &nErrors);
    ReadFloatKey(szIniFile, "Pad", "TriggerPoint", 0.01f, 1.0f, &pSettings->fTriggerPoint, &nErrors);
    ReadFloatKey(szIniFile, "Pad", "StickPress", 0.01f, 1.0f, &pSettings->fStickPress, &nErrors);
    ReadUint32Key(szIniFile, "Pad", "RepeatDelayMs", 0, 10000, &pSettings->nRepeatDelayMs, &nErrors);
    ReadUint32Key(szIniFile, "Pad", "RepeatIntervalMs", 1, 10000, &pSettings->nRepeatIntervalMs, &nErrors);
    ReadFloatKey(szIniFile, "Pad", "PointerSpeed", 0.1f, 10.0f, &pSettings->fPointerSpeed, &nErrors);
    ReadBoolKey(szIniFile, "Pad", "SwapSticks", &pSettings->bSwapSticks, &nErrors);
    ReadBoolKey(szIniFile, "Pad", "LabelToggle", &pSettings->bLabelToggle, &nErrors);
    ReadBoolKey(szIniFile, "Pad", "LabelsShown", &pSettings->bLabelsShown, &nErrors);
    ReadBoolKey(szIniFile, "Pad", "AutoGold", &pSettings->bAutoGold, &nErrors);
    ReadBoolKey(szIniFile, "Pad", "Hints", &pSettings->bHints, &nErrors);
    ReadBoolKey(szIniFile, "Pad", "ShowControls", &pSettings->bShowControls, &nErrors);
    ReadBoolKey(szIniFile, "Pad", "ControlsSeenPad", &pSettings->bControlsSeenPad, &nErrors);
    ReadBoolKey(szIniFile, "Pad", "ControlsSeenTouch", &pSettings->bControlsSeenTouch, &nErrors);

    ReadBoolKey(szIniFile, "Touch", "Controls", &pSettings->bTouchControls, &nErrors);
    ReadFloatKey(szIniFile, "Touch", "Scale", 0.25f, 4.0f, &pSettings->fTouchScale, &nErrors);
    ReadFloatKey(szIniFile, "Touch", "Opacity", 0.0f, 1.0f, &pSettings->fTouchOpacity, &nErrors);
    pSettings->fTouchOpacity = fmaxf(pSettings->fTouchOpacity, 0.2f);  // a fainter one could not be found again

    uint8_t nFilter = pSettings->eLootFilter;
    ReadWordKey(szIniFile, "Items", "Filter", Loot::kLootFilters, Loot::kLootFilterCount, &nFilter, &nErrors);
    pSettings->eLootFilter = static_cast<Loot::LootFilter>(nFilter);
    ReadBoolKey(szIniFile, "Items", "StickPicks", &pSettings->bStickPicks, &nErrors);
    ReadBoolKey(szIniFile, "Items", "RefillScrolls", &pSettings->bRefillScrolls, &nErrors);
    ReadBoolKey(szIniFile, "Items", "RefillAmmo", &pSettings->bRefillAmmo, &nErrors);
    ReadBoolKey(szIniFile, "Items", "RefillPotions", &pSettings->bRefillPotions, &nErrors);
    for (int i = 0; i < Loot::kLootKindCount; ++i) {
        const Loot::LootKindInfo& tKind = Loot::kLootKinds[i];
        ReadWordKey(szIniFile, "LootFilter", tKind.szKey, tKind.pValues, tKind.nValues, &pSettings->tOwnLoot.anLeast[i], &nErrors);
    }
    const std::string sPlayersKey = PlayersKey(szModId);
    if (!sPlayersKey.empty()) {
        ReadUint32Key(szIniFile, "Players", sPlayersKey.c_str(), 1, kMaxPlayersOption, &pSettings->nPlayers, &nErrors);
    }

    ReadContextBindings(szIniFile, SectionOf(kContextGame), kContextGame, pSettings, &nErrors);
    ReadContextBindings(szIniFile, SectionOf(kContextMenu), kContextMenu, pSettings, &nErrors);
    RestoreNeeded(pSettings);
    return nErrors;
}

bool WriteSettingsFile(const char* szIniFile, const Settings& tSettings, const char* szModId) {
    if (!szIniFile || !*szIniFile) {
        return false;
    }
    // One write for all keys: IniFile::Save replaces the file by a finished one, so it is the old or the new, never a part.
    const std::string sPath = Path_ToPosix(szIniFile);
    IniFile tIni;
    if (!tIni.Load(sPath) && access(sPath.c_str(), F_OK) == 0) {
        return false;  // there, but not readable: writing would lose the other sections
    }
    SetFloatKey(&tIni, "Pad", "LeftDeadZone", tSettings.fLeftDeadZone);
    SetFloatKey(&tIni, "Pad", "RightDeadZone", tSettings.fRightDeadZone);
    SetFloatKey(&tIni, "Pad", "TriggerPoint", tSettings.fTriggerPoint);
    SetFloatKey(&tIni, "Pad", "StickPress", tSettings.fStickPress);
    SetUint32Key(&tIni, "Pad", "RepeatDelayMs", tSettings.nRepeatDelayMs);
    SetUint32Key(&tIni, "Pad", "RepeatIntervalMs", tSettings.nRepeatIntervalMs);
    SetFloatKey(&tIni, "Pad", "PointerSpeed", tSettings.fPointerSpeed);
    SetBoolKey(&tIni, "Pad", "SwapSticks", tSettings.bSwapSticks);
    SetBoolKey(&tIni, "Pad", "LabelToggle", tSettings.bLabelToggle);
    SetBoolKey(&tIni, "Pad", "LabelsShown", tSettings.bLabelsShown);
    SetBoolKey(&tIni, "Pad", "AutoGold", tSettings.bAutoGold);
    SetBoolKey(&tIni, "Pad", "Hints", tSettings.bHints);
    SetBoolKey(&tIni, "Pad", "ShowControls", tSettings.bShowControls);
    SetBoolKey(&tIni, "Pad", "ControlsSeenPad", tSettings.bControlsSeenPad);
    SetBoolKey(&tIni, "Pad", "ControlsSeenTouch", tSettings.bControlsSeenTouch);
    SetUint32Key(&tIni, "Pad", kVersionKey, kVersion);
    SetBoolKey(&tIni, "Touch", "Controls", tSettings.bTouchControls);
    SetFloatKey(&tIni, "Touch", "Scale", tSettings.fTouchScale);
    SetFloatKey(&tIni, "Touch", "Opacity", tSettings.fTouchOpacity);
    for (int i = 0; i < kCommandCount; ++i) {
        const Context eContext = ContextOf(static_cast<Command>(i));
        SetKey(&tIni, SectionOf(eContext), kCommands[i].szKey, FormatBindingPair(tSettings.aaBindings[i], eContext));
    }
    SetKey(&tIni, "Items", "Filter", Loot::kLootFilters[tSettings.eLootFilter].szKey);
    SetBoolKey(&tIni, "Items", "StickPicks", tSettings.bStickPicks);
    SetBoolKey(&tIni, "Items", "RefillScrolls", tSettings.bRefillScrolls);
    SetBoolKey(&tIni, "Items", "RefillAmmo", tSettings.bRefillAmmo);
    SetBoolKey(&tIni, "Items", "RefillPotions", tSettings.bRefillPotions);
    for (int i = 0; i < Loot::kLootKindCount; ++i) {
        const Loot::LootKindInfo& tKind = Loot::kLootKinds[i];
        SetKey(&tIni, "LootFilter", tKind.szKey, tKind.pValues[tSettings.tOwnLoot.anLeast[i]].szKey);
    }
    const std::string sPlayersKey = PlayersKey(szModId);
    if (!sPlayersKey.empty()) {
        SetUint32Key(&tIni, "Players", sPlayersKey.c_str(), tSettings.nPlayers);
    }
    return tIni.Save(sPath);
}

void SetLabelsState(LabelsState eState) {
    s_eLabelsState = eState;
}

LabelsState GetLabelsState() {
    return s_eLabelsState;
}

void SetPlayersFixed(bool bFixed) {
    s_bPlayersFixed = bFixed;
}

bool ArePlayersFixed() {
    return s_bPlayersFixed;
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

Command FindLostCommand(const Settings& tOld, const Settings& tNew) {
    for (Command eNeeded : kNeeded) {
        if (IsNeedMet(tOld, eNeeded) && !IsNeedMet(tNew, eNeeded)) {
            return eNeeded;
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
