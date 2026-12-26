// Win32Posix: the screen that changes the pad's bindings and the touch settings.
#include "Source/StormMac/Win32Posix/UserInternal.h"

#if !defined(_WIN32) && D2_BACKEND_POSIX

#include <math.h>
#include <stdio.h>

namespace Win32Posix {

namespace {

using namespace Pad;
using namespace D2Client::Input;

enum Tab : uint8_t { kTabGame, kTabMenus, kTabItems, kTabOptions, kTabCount };

// The rows of Options, then those of Items.
enum Option : uint8_t {
    kOptPlayers,
    kOptLeftDeadZone,
    kOptRightDeadZone,
    kOptTriggerPoint,
    kOptPointerSpeed,
    kOptSwapSticks,
    kOptHints,
    kOptShowControls,
    kOptTouchControls,
    kOptTouchSize,
    kOptTouchOpacity,
    kOptReset,
    kOptItemLabels,
    kOptLootFilter,
    kOptAutoGold,
    kOptRefillScrolls,
    kOptRefillAmmo,
    kOptRefillPotions,
    kOptStickPicks,
    kOptFirstKind,  // + a LootKind
    kOptionCount = kOptFirstKind + kLootKindCount,
};

constexpr const char* kTabTitles[kTabCount] = {"Game", "Menus", "Items", "Options"};
constexpr const char* kOptionTitles[kOptFirstKind] = {
    "Players",
    "Left stick dead zone",
    "Right stick dead zone",
    "Trigger point",
    "Pointer speed",
    "Swap sticks",
    "Button hints",
    "Show controls the first time",
    "Touch controls",
    "Touch control size",
    "Touch control opacity",
    "Reset to defaults",
    "Item names",
    "Loot filter",
    "Pick up gold",
    "Pick up scrolls",
    "Pick up arrows, throwables, keys",
    "Pick up belt potions",
    "Right stick picks items",
};

constexpr int kRows = 6;  // of a list, on the screen at once
constexpr int kTabRow = -1;  // Screen::nRow when the tabs themselves are chosen
constexpr uint64_t kCaptureMs = 5000;
constexpr uint64_t kMessageMs = 4000;

struct Screen {
    bool bOpen;
    bool bPad;  // one was connected at the last step
    Tab eTab;
    int nRow;
    int nSlot;
    int nTop;  // the first row shown
    bool bCapture;  // for the chosen row and slot
    bool bConfirm;  // the question before the reset
    bool bConfirmYes;
    uint64_t nCaptureEnd;
    uint32_t nCaptureHeld;  // the pad's buttons at the last look: a new one restarts the wait
    char szMessage[96];
    uint64_t nMessageEnd;
};

Screen s_tScreen;

int RowCount(Tab eTab) {
    if (eTab == kTabOptions) {
        return kOptItemLabels;
    }
    if (eTab == kTabItems) {
        return kOptionCount - kOptItemLabels;
    }
    return eTab == kTabGame ? (int)kFirstMenuCommand : (int)kCommandCount - (int)kFirstMenuCommand;
}

Command CommandOfRow(Tab eTab, int nRow) {
    return (Command)(eTab == kTabGame ? nRow : (int)kFirstMenuCommand + nRow);
}

bool HasOptions(Tab eTab) {
    return eTab == kTabItems || eTab == kTabOptions;
}

int OptionOfRow(Tab eTab, int nRow) {
    return eTab == kTabItems ? kOptItemLabels + nRow : nRow;
}

const char* OptionTitle(int nOption) {
    return nOption < kOptFirstKind ? kOptionTitles[nOption] : kLootKinds[nOption - kOptFirstKind].szTitle;
}

// The options with a minus and a plus; the others are one button.
bool IsNumber(int nOption) {
    return nOption <= kOptPointerSpeed || nOption == kOptTouchSize || nOption == kOptTouchOpacity || nOption == kOptLootFilter ||
           (nOption >= kOptFirstKind && kLootKinds[nOption - kOptFirstKind].nValues > 2);
}

// Only the filter's own list can be changed, and the players only where they count.
bool IsReadOnly(int nOption) {
    return nOption == kOptPlayers ? ArePlayersFixed() : nOption >= kOptFirstKind && GetSettings().eLootFilter != kFilterMyOwn;
}

// ---- layout: drawing and tapping read the same rectangles ----

enum Part : uint8_t {
    kPartTab,  // nIndex: the Tab
    kPartDone,
    kPartRow,   // nIndex: the row, as for the four below
    kPartSlot,  // nSlot
    kPartClear,
    kPartMinus,
    kPartValue,
    kPartPlus,
    kPartPageUp,
    kPartPageDown,
    kPartCancel,  // in a question's box
    kPartReset,
};

struct Widget {
    SDL_FRect rc;
    Part ePart;
    int nIndex;
    int nSlot;
};

struct Layout {
    SDL_FRect rcPicture;
    SDL_FRect rcPanel;
    SDL_FRect rcColumns;  // the column titles
    SDL_FRect rcStatus;   // messages and the legend
    SDL_FRect rcPage;     // the page count, between the arrows
    SDL_FRect rcBox;      // the question's box, while there is one
    float fUnit;          // the picture's height
    Widget aWidgets[48];
    int nWidgets;
    int nFirstLive;  // taps reach the widgets from here on
};

void Add(Layout* pLayout, Part ePart, float fX, float fY, float fW, float fH, int nIndex = 0, int nSlot = 0) {
    if (pLayout->nWidgets < (int)SDL_arraysize(pLayout->aWidgets)) {
        pLayout->aWidgets[pLayout->nWidgets++] = {{fX, fY, fW, fH}, ePart, nIndex, nSlot};
    }
}

bool BuildLayout(const Screen& tScreen, Layout* pLayout) {
    int nX, nY, nWidth, nHeight;
    if (!Win32Posix_GetViewport(MainWindow(), &nX, &nY, &nWidth, &nHeight) || nWidth <= 0 || nHeight <= 0) {
        return false;
    }
    *pLayout = {};
    float u = (float)nHeight;
    pLayout->fUnit = u;
    pLayout->rcPicture = {(float)nX, (float)nY, (float)nWidth, (float)nHeight};
    float fWidth = SDL_min((float)nWidth * 0.96f, u * 1.4f);
    float fLeft = (float)nX + ((float)nWidth - fWidth) * 0.5f;
    float fTop = (float)nY;
    pLayout->rcPanel = {fLeft, fTop + u * 0.03f, fWidth, u * 0.94f};
    float x = fLeft + u * 0.025f;
    float w = fWidth - u * 0.05f;
    float fRight = x + w;

    for (int i = 0; i < kTabCount; ++i) {
        Add(pLayout, kPartTab, x + (float)i * u * 0.25f, fTop + u * 0.045f, u * 0.24f, u * 0.1f, i);
    }
    Add(pLayout, kPartDone, fRight - u * 0.2f, fTop + u * 0.045f, u * 0.2f, u * 0.1f);
    pLayout->rcColumns = {x, fTop + u * 0.162f, w, u * 0.048f};

    float fSlot = SDL_min(u * 0.32f, (w - u * 0.62f) * 0.5f);
    float fClear = u * 0.1f;
    float afSlotX[kBindingsPerCommand] = {fRight - 2.0f * (fSlot + fClear) - u * 0.02f, fRight - fSlot - fClear};
    int nRows = RowCount(tScreen.eTab);
    for (int i = 0; i < kRows && tScreen.nTop + i < nRows; ++i) {
        int nRow = tScreen.nTop + i;
        float y = fTop + u * (0.215f + 0.1f * (float)i);
        Add(pLayout, kPartRow, x, y, w, u * 0.1f, nRow);
        if (!HasOptions(tScreen.eTab)) {
            const Binding* pBindings = GetSettings().aaBindings[CommandOfRow(tScreen.eTab, nRow)];
            for (int s = 0; s < kBindingsPerCommand; ++s) {
                Add(pLayout, kPartSlot, afSlotX[s], y, fSlot, u * 0.1f, nRow, s);
                if (pBindings[s].eButton != kPadNone) {
                    Add(pLayout, kPartClear, afSlotX[s] + fSlot, y, fClear, u * 0.1f, nRow, s);
                }
            }
        } else if (!IsNumber(OptionOfRow(tScreen.eTab, nRow)) || IsReadOnly(OptionOfRow(tScreen.eTab, nRow))) {
            Add(pLayout, kPartValue, fRight - u * 0.44f, y, u * 0.44f, u * 0.1f, nRow);
        } else {
            Add(pLayout, kPartMinus, fRight - u * 0.44f, y, u * 0.1f, u * 0.1f, nRow);
            Add(pLayout, kPartValue, fRight - u * 0.34f, y, u * 0.24f, u * 0.1f, nRow);
            Add(pLayout, kPartPlus, fRight - u * 0.1f, y, u * 0.1f, u * 0.1f, nRow);
        }
    }

    float fFoot = fTop + u * 0.845f;
    bool bPages = nRows > kRows;
    if (bPages) {
        Add(pLayout, kPartPageUp, fRight - u * 0.44f, fFoot, u * 0.1f, u * 0.1f);
        pLayout->rcPage = {fRight - u * 0.34f, fFoot, u * 0.24f, u * 0.1f};
        Add(pLayout, kPartPageDown, fRight - u * 0.1f, fFoot, u * 0.1f, u * 0.1f);
    }
    pLayout->rcStatus = {x, fFoot, w - (bPages ? u * 0.47f : 0.0f), u * 0.1f};

    if (tScreen.bCapture || tScreen.bConfirm) {
        pLayout->nFirstLive = pLayout->nWidgets;
        float fBoxW = SDL_min(u * 1.0f, fWidth - u * 0.1f);
        float fBoxX = fLeft + (fWidth - fBoxW) * 0.5f;
        pLayout->rcBox = {fBoxX, fTop + u * 0.3f, fBoxW, u * 0.4f};
        float fY = fTop + u * 0.565f;
        float fMid = fBoxX + fBoxW * 0.5f;
        if (tScreen.bCapture) {
            Add(pLayout, kPartCancel, fMid - u * 0.17f, fY, u * 0.34f, u * 0.1f);
        } else {
            Add(pLayout, kPartReset, fMid - u * 0.36f, fY, u * 0.34f, u * 0.1f);
            Add(pLayout, kPartCancel, fMid + u * 0.02f, fY, u * 0.34f, u * 0.1f);
        }
    }
    return true;
}

// ---- what the screen does ----

void Say(const char* szFormat, const char* szArg = "") {
    snprintf(s_tScreen.szMessage, sizeof(s_tScreen.szMessage), szFormat, szArg);
    s_tScreen.nMessageEnd = NowMs() + kMessageMs;
}

bool IsBound(const Settings& tSettings, Command eCommand) {
    for (const Binding& tBinding : tSettings.aaBindings[eCommand]) {
        if (tBinding.eButton != kPadNone) {
            return true;
        }
    }
    return false;
}

// The command whose button holds eLayer.
Command LayerCommand(Layer eLayer) {
    return eLayer == kLayerSecond ? kCmdSecondBar : kCmdItemLabels;
}

// Saves tNew unless it takes away what the menus, or the way back to this screen, cannot do without; false when it was refused.
bool Accept(const Settings& tNew) {
    const Command eLost = FindLostCommand(GetSettings(), tNew);
    if (eLost == kCmdMenuUp) {
        Say("Refused: the menus need Up or Down");
        return false;
    }
    if (eLost != kNoCommand) {
        Say(IsBound(tNew, eLost) ? "Refused: %s could not be pressed" : "Refused: %s needs a button", CommandTitle(eLost));
        return false;
    }
    s_tScreen.szMessage[0] = '\0';
    if (!SaveSettings(tNew)) {
        Say("Could not save: this lasts until you quit");
    }
    return true;
}

void Assign(Binding tBinding) {
    Command eCommand = CommandOfRow(s_tScreen.eTab, s_tScreen.nRow);
    if (eCommand == kCmdSecondBar || eCommand == kCmdItemLabels) {
        tBinding.eLayer = kLayerBase;  // on a layer it could hold none
    }
    if (SameBinding(GetSettings().aaBindings[eCommand][s_tScreen.nSlot], tBinding)) {
        return;
    }
    Settings tNew = GetSettings();
    Command eOld = FindBinding(tNew, ContextOf(eCommand), tBinding);
    SetBinding(&tNew, eCommand, s_tScreen.nSlot, tBinding);
    if (Accept(tNew) && !s_tScreen.szMessage[0] && eOld != kNoCommand && eOld != eCommand) {
        Say("Taken from %s", CommandTitle(eOld));
    }
}

void ClearSlot() {
    Command eCommand = CommandOfRow(s_tScreen.eTab, s_tScreen.nRow);
    if (GetSettings().aaBindings[eCommand][s_tScreen.nSlot].eButton == kPadNone) {
        return;
    }
    Settings tNew = GetSettings();
    tNew.aaBindings[eCommand][s_tScreen.nSlot] = Binding{};
    Accept(tNew);
}

// As the capture reads them: with the stick directions, and a trigger held until it is well below its press point.
uint32_t HeldButtons(uint32_t nWas) {
    PadRaw tRaw;
    GetPadRaw(&tRaw);
    PadState tState;
    NormalizePad(tRaw, GetSettings(), &tState, nWas);
    return tState.nButtons;
}

void BeginCapture() {
    if (!IsPadConnected()) {
        Say("Connect a controller to set a button");
        return;
    }
    StartCapture(ContextOf(CommandOfRow(s_tScreen.eTab, s_tScreen.nRow)));
    s_tScreen.bCapture = true;
    s_tScreen.nCaptureEnd = NowMs() + kCaptureMs;
    s_tScreen.nCaptureHeld = HeldButtons(0);
    s_tScreen.szMessage[0] = '\0';
}

void EndCapture() {
    CancelCapture();
    s_tScreen.bCapture = false;
}

void StepCaptureWait(uint64_t nNowMs) {
    Binding tBinding;
    switch (PollCapture(&tBinding)) {
        case kCaptureWaiting: {
            uint32_t nHeld = HeldButtons(s_tScreen.nCaptureHeld);
            if (nHeld & ~s_tScreen.nCaptureHeld) {
                s_tScreen.nCaptureEnd = nNowMs + kCaptureMs;
            }
            s_tScreen.nCaptureHeld = nHeld;
            if (nNowMs >= s_tScreen.nCaptureEnd) {
                EndCapture();
                Say("No button pressed");
            }
            break;
        }
        case kCaptureDone:
            s_tScreen.bCapture = false;
            ResetPad();  // the chosen button is still down and must not act as a menu command
            Assign(tBinding);
            break;
        case kCaptureCancelled:
            s_tScreen.bCapture = false;
            Say("The controller was disconnected");
            break;
        case kCaptureOff:
            s_tScreen.bCapture = false;
            break;
    }
}

struct Number {
    float* pfValue;
    float fPerUnit;  // a value is its steps divided by this: 18 / 20 is exactly the ini's limit 0.9f, 18 * 0.05f is above it
    int nMin;        // in steps
    int nMax;
};

Number NumberOf(Settings* pSettings, int nOption) {
    switch (nOption) {
        case kOptLeftDeadZone:
            return {&pSettings->fLeftDeadZone, 20.0f, 0, 18};
        case kOptRightDeadZone:
            return {&pSettings->fRightDeadZone, 20.0f, 0, 18};
        case kOptTriggerPoint:
            return {&pSettings->fTriggerPoint, 20.0f, 2, 18};
        case kOptPointerSpeed:
            return {&pSettings->fPointerSpeed, 4.0f, 1, 12};
        case kOptTouchSize:
            return {&pSettings->fTouchScale, 10.0f, 5, 15};
        case kOptTouchOpacity:
            return {&pSettings->fTouchOpacity, 10.0f, 2, 10};
        default:
            return {};
    }
}

bool* FlagOf(Settings* pSettings, int nOption) {
    switch (nOption) {
        case kOptSwapSticks:
            return &pSettings->bSwapSticks;
        case kOptItemLabels:
            return &pSettings->bLabelToggle;
        case kOptHints:
            return &pSettings->bHints;
        case kOptShowControls:
            return &pSettings->bShowControls;
        case kOptAutoGold:
            return &pSettings->bAutoGold;
        case kOptRefillScrolls:
            return &pSettings->bRefillScrolls;
        case kOptRefillAmmo:
            return &pSettings->bRefillAmmo;
        case kOptRefillPotions:
            return &pSettings->bRefillPotions;
        case kOptStickPicks:
            return &pSettings->bStickPicks;
        case kOptTouchControls:
            return &pSettings->bTouchControls;
        default:
            return nullptr;
    }
}

// An option that is one of a few whole values, 0 to nLast; nLast is 0 for the others.
struct Choice {
    int nValue;
    int nLast;
};

Choice ChoiceOf(const Settings& tSettings, int nOption) {
    if (nOption == kOptPlayers) {
        return {(int)tSettings.nPlayers - 1, (int)kMaxPlayersOption - 1};
    }
    if (nOption == kOptLootFilter) {
        return {tSettings.eLootFilter, kLootFilterCount - 1};
    }
    if (nOption >= kOptFirstKind) {
        const int nKind = nOption - kOptFirstKind;
        return {LootListOf(tSettings.eLootFilter, tSettings.tOwnLoot).anLeast[nKind], kLootKinds[nKind].nValues - 1};
    }
    return {};
}

void SetChoice(Settings* pSettings, int nOption, int nValue) {
    if (nOption == kOptPlayers) {
        pSettings->nPlayers = (uint32_t)nValue + 1;
    } else if (nOption == kOptLootFilter) {
        pSettings->eLootFilter = (LootFilter)nValue;
    } else {
        pSettings->tOwnLoot.anLeast[nOption - kOptFirstKind] = (uint8_t)nValue;
    }
}

// One step of a number (bWrap: past the last comes the first); a switch flips whatever nStep is.
void ChangeOption(int nOption, int nStep, bool bWrap = false) {
    if (IsReadOnly(nOption)) {
        return;
    }
    Settings tNew = GetSettings();
    if (bool* pbValue = FlagOf(&tNew, nOption)) {
        *pbValue = !*pbValue;
        Accept(tNew);
        return;
    }
    const Choice tChoice = ChoiceOf(tNew, nOption);
    if (tChoice.nLast > 0) {
        const int nNew = bWrap && tChoice.nValue + nStep > tChoice.nLast ? 0 : SDL_clamp(tChoice.nValue + nStep, 0, tChoice.nLast);
        if (nNew != tChoice.nValue) {
            SetChoice(&tNew, nOption, nNew);
            Accept(tNew);
        }
        return;
    }
    Number tNumber = NumberOf(&tNew, nOption);
    if (!tNumber.pfValue) {
        return;
    }
    float fSteps = *tNumber.pfValue * tNumber.fPerUnit;
    int nSteps = (int)(nStep > 0 ? floorf(fSteps + 0.01f) : ceilf(fSteps - 0.01f)) + nStep;
    if (bWrap && nSteps > tNumber.nMax) {
        nSteps = tNumber.nMin;
    }
    float fValue = (float)SDL_clamp(nSteps, tNumber.nMin, tNumber.nMax) / tNumber.fPerUnit;
    if (fabsf(fValue - *tNumber.pfValue) > 0.001f) {
        *tNumber.pfValue = fValue;
        Accept(tNew);
    }
}

void AskReset() {
    s_tScreen.bConfirm = true;
    s_tScreen.bConfirmYes = false;
}

void ResetAll() {
    Settings tNew;
    DefaultSettings(&tNew);
    s_tScreen.bConfirm = false;
    if (Accept(tNew) && !s_tScreen.szMessage[0]) {
        Say("Defaults restored");
    }
}

void ShowRow() {
    if (s_tScreen.nRow == kTabRow) {
        return;
    }
    s_tScreen.nTop = SDL_clamp(s_tScreen.nTop, s_tScreen.nRow - kRows + 1, s_tScreen.nRow);
}

void SwitchTab(int nTab) {
    s_tScreen.eTab = (Tab)((nTab + kTabCount) % kTabCount);
    s_tScreen.nRow = s_tScreen.nRow == kTabRow ? kTabRow : 0;
    s_tScreen.nSlot = 0;
    s_tScreen.nTop = 0;
}

void TurnPage(int nStep) {
    const int nRows = RowCount(s_tScreen.eTab);
    // The kinds keep their places on the pages, so the last page of Items is a short one.
    const int nLast = s_tScreen.eTab == kTabItems ? (nRows - 1) / kRows * kRows : SDL_max(nRows - kRows, 0);
    s_tScreen.nTop = SDL_clamp(s_tScreen.nTop + nStep * kRows, 0, nLast);
    if (s_tScreen.nRow != kTabRow) {
        s_tScreen.nRow = SDL_clamp(s_tScreen.nRow, s_tScreen.nTop, s_tScreen.nTop + kRows - 1);
    }
}

// What Select does on the chosen row.
void Activate() {
    if (s_tScreen.nRow == kTabRow) {
        SwitchTab(s_tScreen.eTab + 1);
    } else if (!HasOptions(s_tScreen.eTab)) {
        BeginCapture();
    } else if (OptionOfRow(s_tScreen.eTab, s_tScreen.nRow) == kOptReset) {
        AskReset();
    } else {
        ChangeOption(OptionOfRow(s_tScreen.eTab, s_tScreen.nRow), 1, true);
    }
}

void Sideways(int nStep) {
    if (s_tScreen.nRow == kTabRow) {
        SwitchTab(s_tScreen.eTab + nStep);
    } else if (!HasOptions(s_tScreen.eTab)) {
        s_tScreen.nSlot = SDL_clamp(s_tScreen.nSlot + nStep, 0, kBindingsPerCommand - 1);
    } else {
        // Off (or hold) is to the left of on (or toggle), so a switch already on that side stays.
        Settings tSettings = GetSettings();
        const int nOption = OptionOfRow(s_tScreen.eTab, s_tScreen.nRow);
        const bool* pbValue = FlagOf(&tSettings, nOption);
        if (!pbValue || *pbValue != (nStep > 0)) {
            ChangeOption(nOption, nStep);
        }
    }
}

// ---- drawing ----

constexpr SDL_FColor kShade = {0.0f, 0.0f, 0.0f, 0.65f};
constexpr SDL_FColor kPanel = {0.055f, 0.043f, 0.033f, 0.96f};
constexpr SDL_FColor kBronze = {0.62f, 0.48f, 0.24f, 1.0f};
constexpr SDL_FColor kBronzeFaint = {0.62f, 0.48f, 0.24f, 0.38f};
constexpr SDL_FColor kGold = {0.96f, 0.80f, 0.43f, 1.0f};
constexpr SDL_FColor kBone = {0.86f, 0.81f, 0.69f, 1.0f};
constexpr SDL_FColor kDim = {0.56f, 0.51f, 0.42f, 1.0f};
constexpr SDL_FColor kOff = {0.40f, 0.36f, 0.29f, 1.0f};
constexpr SDL_FColor kChosen = {0.50f, 0.32f, 0.08f, 0.42f};
constexpr SDL_FColor kStripe = {1.0f, 0.90f, 0.68f, 0.035f};

void Fill(SDL_Renderer* pRenderer, const SDL_FRect& rc, SDL_FColor tColor) {
    SDL_SetRenderDrawColorFloat(pRenderer, tColor.r, tColor.g, tColor.b, tColor.a);
    SDL_RenderFillRect(pRenderer, &rc);
}

void Border(SDL_Renderer* pRenderer, const SDL_FRect& rc, float t, SDL_FColor tColor) {
    Fill(pRenderer, {rc.x, rc.y, rc.w, t}, tColor);
    Fill(pRenderer, {rc.x, rc.y + rc.h - t, rc.w, t}, tColor);
    Fill(pRenderer, {rc.x, rc.y + t, t, rc.h - 2 * t}, tColor);
    Fill(pRenderer, {rc.x + rc.w - t, rc.y + t, t, rc.h - 2 * t}, tColor);
}

SDL_FRect Inset(const SDL_FRect& rc, float f) {
    return {rc.x + f, rc.y + f, rc.w - 2 * f, rc.h - 2 * f};
}

float TextWidth(SDL_Renderer* pRenderer, const char* szText, float fHeight) {
    return DrawOverlayText(pRenderer, szText, 0, 0, fHeight, {0, 0, 0, 0});
}

// Left aligned at fX, made smaller when it would be wider than fMax.
void Text(SDL_Renderer* pRenderer, const char* szText, float fX, float fY, float fHeight, float fMax, SDL_FColor tColor) {
    float fWidth = TextWidth(pRenderer, szText, fHeight);
    if (fWidth > fMax && fWidth > 0) {
        fHeight *= fMax / fWidth;
    }
    DrawOverlayText(pRenderer, szText, fX, fY, fHeight, tColor);
}

void TextCentred(SDL_Renderer* pRenderer, const char* szText, const SDL_FRect& rc, float fHeight, SDL_FColor tColor) {
    float fMax = rc.w * 0.92f;
    float fWidth = TextWidth(pRenderer, szText, fHeight);
    if (fWidth > fMax && fWidth > 0) {
        fHeight *= fMax / fWidth;
        fWidth = TextWidth(pRenderer, szText, fHeight);
    }
    DrawOverlayText(pRenderer, szText, rc.x + (rc.w - fWidth) * 0.5f, rc.y + rc.h * 0.5f, fHeight, tColor);
}

void Triangle(SDL_Renderer* pRenderer, SDL_FPoint a, SDL_FPoint b, SDL_FPoint c, SDL_FColor tColor) {
    SDL_Vertex aVertices[3] = {{a, tColor, {0, 0}}, {b, tColor, {0, 0}}, {c, tColor, {0, 0}}};
    SDL_RenderGeometry(pRenderer, nullptr, aVertices, 3, nullptr, 0);
}

void Line(SDL_Renderer* pRenderer, SDL_FPoint a, SDL_FPoint b, float fThick, SDL_FColor tColor) {
    float dx = b.x - a.x, dy = b.y - a.y;
    float fLength = sqrtf(dx * dx + dy * dy);
    float nx = -dy / fLength * fThick * 0.5f, ny = dx / fLength * fThick * 0.5f;
    Triangle(pRenderer, {a.x + nx, a.y + ny}, {b.x + nx, b.y + ny}, {b.x - nx, b.y - ny}, tColor);
    Triangle(pRenderer, {a.x + nx, a.y + ny}, {b.x - nx, b.y - ny}, {a.x - nx, a.y - ny}, tColor);
}

void Button(SDL_Renderer* pRenderer, const SDL_FRect& rc, const char* szText, float u, bool bChosen, SDL_FColor tText = kBone) {
    SDL_FRect rcIn = Inset(rc, u * 0.01f);
    Fill(pRenderer, rcIn, bChosen ? kChosen : kStripe);
    Border(pRenderer, rcIn, SDL_max(1.0f, u * (bChosen ? 0.004f : 0.002f)), bChosen ? kGold : kBronzeFaint);
    TextCentred(pRenderer, szText, rc, u * 0.028f, bChosen ? kGold : tText);
}

// The button of the command that holds eLayer; kPadNone when it has none.
PadButton LayerButton(Layer eLayer) {
    for (const Binding& tBinding : GetSettings().aaBindings[LayerCommand(eLayer)]) {
        if (tBinding.eButton != kPadNone) {
            return tBinding.eButton;
        }
    }
    return kPadNone;
}

void DrawBinding(SDL_Renderer* pRenderer, Binding tBinding, const SDL_FRect& rc, float u) {
    if (tBinding.eButton == kPadNone) {
        TextCentred(pRenderer, "not set", rc, u * 0.022f, kOff);
        return;
    }
    float fHeight = u * 0.052f;
    float cx = rc.x + rc.w * 0.5f, cy = rc.y + rc.h * 0.5f;
    ButtonLabel tLabel;
    GetButtonLabel(tBinding.eButton, &tLabel);
    if (tBinding.eLayer == kLayerBase) {
        DrawButtonLabel(pRenderer, tLabel, cx, cy, fHeight);
        return;
    }
    DrawButtonLabel(pRenderer, tLabel, cx + u * 0.075f, cy, fHeight);
    PadButton eHold = LayerButton(tBinding.eLayer);
    if (eHold == kPadNone) {
        // The layer cannot be reached until its command has a button again.
        SDL_FRect rcLeft = {rc.x, rc.y, rc.w * 0.5f, rc.h};
        TextCentred(pRenderer, "no hold", rcLeft, u * 0.02f, kOff);
        return;
    }
    ButtonLabel tHold;
    GetButtonLabel(eHold, &tHold);
    DrawButtonLabel(pRenderer, tHold, cx - u * 0.075f, cy, fHeight);
    Fill(pRenderer, {cx - u * 0.012f, cy - u * 0.002f, u * 0.024f, u * 0.004f}, kDim);
    Fill(pRenderer, {cx - u * 0.002f, cy - u * 0.012f, u * 0.004f, u * 0.024f}, kDim);
}

void DrawValue(SDL_Renderer* pRenderer, int nOption, const SDL_FRect& rc, float u, bool bChosen) {
    Settings tSettings = GetSettings();
    char szValue[24];
    if (nOption == kOptReset) {
        Button(pRenderer, rc, "Reset", u, bChosen);
        return;
    }
    if (bool* pbValue = FlagOf(&tSettings, nOption)) {
        const char* szValueName = nOption == kOptItemLabels ? (*pbValue ? "Always" : "Hold") : (*pbValue ? "On" : "Off");
        Button(pRenderer, rc, szValueName, u, bChosen);
        return;
    }
    const Choice tChoice = ChoiceOf(tSettings, nOption);
    if (tChoice.nLast > 0) {
        const bool bReadOnly = IsReadOnly(nOption);
        const bool bHides = nOption >= kOptFirstKind && tChoice.nValue == tChoice.nLast;
        const char* szText = szValue;
        if (nOption >= kOptFirstKind) {
            szText = kLootKinds[nOption - kOptFirstKind].pValues[tChoice.nValue].szTitle;
        } else if (nOption == kOptLootFilter) {
            szText = kLootFilters[tChoice.nValue].szTitle;
        } else if (bReadOnly) {
            szText = "Single player only";
        } else {
            snprintf(szValue, sizeof(szValue), "%d", tChoice.nValue + 1);
        }
        if (bReadOnly) {
            TextCentred(pRenderer, szText, rc, u * 0.028f, bHides ? kOff : kDim);
        } else if (IsNumber(nOption)) {
            TextCentred(pRenderer, szText, rc, u * 0.028f, bChosen ? kGold : bHides ? kDim : kBone);
        } else {
            Button(pRenderer, rc, szText, u, bChosen, bHides ? kDim : kBone);
        }
        return;
    }
    snprintf(szValue, sizeof(szValue), "%d%%", (int)lroundf(*NumberOf(&tSettings, nOption).pfValue * 100.0f));
    TextCentred(pRenderer, szValue, rc, u * 0.028f, bChosen ? kGold : kBone);
}

// What the footer says about the chosen row, in one line or two.
struct Note {
    const char* szFirst;
    const char* szSecond;
};

Note NoteOf(const Screen& tScreen) {
    if (!HasOptions(tScreen.eTab) || tScreen.nRow == kTabRow) {
        return {};
    }
    const int nOption = OptionOfRow(tScreen.eTab, tScreen.nRow);
    const LootFilter eFilter = GetSettings().eLootFilter;
    if (nOption >= kOptFirstKind) {
        static constexpr Note kKindNotes[kLootFilterCount] = {{"Off, all shown. To change these,", "set Loot filter to My own"},
                                                              {"Hide junk. To change these,", "set Loot filter to My own"},
                                                              {"Good stuff. To change these,", "set Loot filter to My own"},
                                                              {"My own", nullptr}};
        return kKindNotes[eFilter];
    }
    if (nOption == kOptPlayers && !ArePlayersFixed()) {
        return {"Stronger monsters, more loot", "in places not yet entered"};
    }
    if (nOption == kOptLootFilter && eFilter != kFilterOff) {
        return {"Kinds shown and hidden:", "next pages"};
    }
    if (nOption == kOptRefillAmmo) {
        return {"Throwing weapons and keys fill", "only a stack in the bag"};
    }
    return {};
}

// Two lines, or with a pad one line above the legend.
void DrawNote(SDL_Renderer* pRenderer, const Note& tNote, const SDL_FRect& rcStatus, float u, bool bPad) {
    if (!tNote.szFirst) {
        return;
    }
    const float x = rcStatus.x + u * 0.025f, cy = rcStatus.y + rcStatus.h * 0.5f, fMax = rcStatus.w - u * 0.05f;
    if (bPad) {
        char szLine[96];
        snprintf(szLine, sizeof(szLine), "%s%s%s", tNote.szFirst, tNote.szSecond ? " " : "", tNote.szSecond ? tNote.szSecond : "");
        Text(pRenderer, szLine, x, cy - u * 0.033f, u * 0.02f, fMax, kDim);
        return;
    }
    Text(pRenderer, tNote.szFirst, x, tNote.szSecond ? cy - u * 0.023f : cy, u * 0.02f, fMax, kDim);
    if (tNote.szSecond) {
        Text(pRenderer, tNote.szSecond, x, cy + u * 0.022f, u * 0.02f, fMax, kDim);
    }
}

// The pad's buttons and what they do here, from fX; returns the width, which is in proportion to u.
float Legend(SDL_Renderer* pRenderer, const Screen& tScreen, float fX, float cy, float u, bool bDraw) {
    struct Entry {
        Command eFirst;
        Command eSecond;  // drawn beside the first, or kNoCommand
        const char* szText;
    };
    static constexpr Entry kBindingKeys[] = {{kCmdMenuSelect, kNoCommand, "Change"},
                                             {kCmdMenuUse, kNoCommand, "Clear"},
                                             {kCmdMenuPrevTab, kCmdMenuNextTab, "Tabs"},
                                             {kCmdMenuBack, kNoCommand, "Back"}};
    static constexpr Entry kOptionKeys[] = {{kCmdMenuSelect, kNoCommand, "Change"},
                                            {kCmdMenuLeft, kCmdMenuRight, "Adjust"},
                                            {kCmdMenuPrevTab, kCmdMenuNextTab, "Tabs"},
                                            {kCmdMenuBack, kNoCommand, "Back"}};
    float x = fX;
    for (const Entry& tEntry : HasOptions(tScreen.eTab) ? kOptionKeys : kBindingKeys) {
        const Command aeDrawn[] = {tEntry.eFirst, tEntry.eSecond};
        for (Command eCommand : aeDrawn) {
            if (eCommand == kNoCommand) {
                continue;
            }
            const Binding* pBindings = GetSettings().aaBindings[eCommand];
            PadButton eButton = pBindings[0].eButton != kPadNone ? pBindings[0].eButton : pBindings[1].eButton;
            if (eButton == kPadNone) {
                continue;
            }
            ButtonLabel tLabel;
            GetButtonLabel(eButton, &tLabel);
            float fWidth = u * (tLabel.eShape == kLabelBar ? 0.08f : 0.042f);  // room for a bar as wide as "View"
            if (bDraw) {
                DrawButtonLabel(pRenderer, tLabel, x + fWidth * 0.5f, cy, u * 0.04f);
            }
            x += fWidth + u * 0.006f;
        }
        x += u * 0.006f;
        x += bDraw ? DrawOverlayText(pRenderer, tEntry.szText, x, cy, u * 0.022f, kDim) : TextWidth(pRenderer, tEntry.szText, u * 0.022f);
        x += u * 0.03f;
    }
    return x - fX - u * 0.03f;
}

void DrawList(SDL_Renderer* pRenderer, const Screen& tScreen, const Layout& tLayout) {
    float u = tLayout.fUnit;
    float fThin = SDL_max(1.0f, u * 0.002f);
    float fThick = SDL_max(2.0f, u * 0.004f);
    for (int i = 0; i < tLayout.nWidgets; ++i) {
        const Widget& tWidget = tLayout.aWidgets[i];
        const SDL_FRect& rc = tWidget.rc;
        float cx = rc.x + rc.w * 0.5f, cy = rc.y + rc.h * 0.5f;
        bool bRow = tWidget.nIndex == tScreen.nRow;
        bool bSlot = bRow && tWidget.nSlot == tScreen.nSlot;
        switch (tWidget.ePart) {
            case kPartTab: {
                bool bOpenTab = tWidget.nIndex == tScreen.eTab;
                SDL_FRect rcIn = Inset(rc, u * 0.008f);
                Fill(pRenderer, rcIn, bOpenTab ? kChosen : kStripe);
                if (bOpenTab) {
                    Fill(pRenderer, {rcIn.x, rcIn.y + rcIn.h - fThick, rcIn.w, fThick}, kGold);
                    if (tScreen.nRow == kTabRow) {
                        Border(pRenderer, rcIn, fThick, kGold);
                    }
                }
                TextCentred(pRenderer, kTabTitles[tWidget.nIndex], rc, u * 0.032f, bOpenTab ? kGold : kDim);
                break;
            }
            case kPartDone:
                Button(pRenderer, rc, "Done", u, false);
                break;
            case kPartRow: {
                SDL_FRect rcIn = {rc.x, rc.y + u * 0.003f, rc.w, rc.h - u * 0.006f};
                if (bRow) {
                    Fill(pRenderer, rcIn, kChosen);
                    Fill(pRenderer, {rcIn.x, rcIn.y, u * 0.008f, rcIn.h}, kGold);
                } else if (tWidget.nIndex & 1) {
                    Fill(pRenderer, rcIn, kStripe);
                }
                const bool bOptions = HasOptions(tScreen.eTab);
                const int nOption = OptionOfRow(tScreen.eTab, tWidget.nIndex);
                const char* szTitle = bOptions ? OptionTitle(nOption) : CommandTitle(CommandOfRow(tScreen.eTab, tWidget.nIndex));
                float fMax = bOptions ? rc.w - u * 0.5f : rc.w - u * 0.89f;
                Text(pRenderer, szTitle, rc.x + u * 0.025f, cy, u * 0.028f, fMax, bRow ? kGold : bOptions && IsReadOnly(nOption) ? kDim : kBone);
                break;
            }
            case kPartSlot: {
                SDL_FRect rcIn = Inset(rc, u * 0.01f);
                Border(pRenderer, rcIn, bSlot ? fThick : fThin, bSlot ? kGold : kBronzeFaint);
                DrawBinding(pRenderer, GetSettings().aaBindings[CommandOfRow(tScreen.eTab, tWidget.nIndex)][tWidget.nSlot], rc, u);
                break;
            }
            case kPartClear: {
                float r = u * 0.014f;
                Line(pRenderer, {cx - r, cy - r}, {cx + r, cy + r}, u * 0.005f, kDim);
                Line(pRenderer, {cx - r, cy + r}, {cx + r, cy - r}, u * 0.005f, kDim);
                break;
            }
            case kPartMinus:
            case kPartPlus: {
                SDL_FRect rcIn = Inset(rc, u * 0.01f);
                Fill(pRenderer, rcIn, kStripe);
                Border(pRenderer, rcIn, fThin, kBronzeFaint);
                Fill(pRenderer, {cx - u * 0.02f, cy - u * 0.003f, u * 0.04f, u * 0.006f}, kBone);
                if (tWidget.ePart == kPartPlus) {
                    Fill(pRenderer, {cx - u * 0.003f, cy - u * 0.02f, u * 0.006f, u * 0.04f}, kBone);
                }
                break;
            }
            case kPartValue:
                DrawValue(pRenderer, OptionOfRow(tScreen.eTab, tWidget.nIndex), rc, u, bRow);
                break;
            case kPartPageUp:
            case kPartPageDown: {
                bool bUp = tWidget.ePart == kPartPageUp;
                bool bMore = bUp ? tScreen.nTop > 0 : tScreen.nTop + kRows < RowCount(tScreen.eTab);
                SDL_FRect rcIn = Inset(rc, u * 0.01f);
                Fill(pRenderer, rcIn, kStripe);
                Border(pRenderer, rcIn, fThin, kBronzeFaint);
                float d = bUp ? -1.0f : 1.0f;
                Triangle(pRenderer, {cx + d * u * 0.015f, cy}, {cx - d * u * 0.012f, cy - u * 0.022f},
                         {cx - d * u * 0.012f, cy + u * 0.022f}, bMore ? kBone : kOff);
                break;
            }
            case kPartCancel:
            case kPartReset:
                break;
        }
    }
    const SDL_FRect& rcColumns = tLayout.rcColumns;
    float fColumnsY = rcColumns.y + rcColumns.h * 0.5f;
    const bool bOptions = HasOptions(tScreen.eTab);
    const bool bKinds = bOptions && OptionOfRow(tScreen.eTab, tScreen.nTop) >= kOptFirstKind;
    Text(pRenderer, bKinds ? "On the ground" : bOptions ? "Option" : "Action", rcColumns.x + u * 0.025f, fColumnsY, u * 0.02f, rcColumns.w, kDim);
    if (bOptions) {
        SDL_FRect rcHead = {rcColumns.x + rcColumns.w - u * 0.44f, rcColumns.y, u * 0.44f, rcColumns.h};
        TextCentred(pRenderer, bKinds ? "Name" : "Value", rcHead, u * 0.02f, kDim);
    } else {
        for (int i = 0; i < tLayout.nWidgets; ++i) {
            const Widget& tWidget = tLayout.aWidgets[i];
            if (tWidget.ePart == kPartSlot && tWidget.nIndex == tScreen.nTop) {
                SDL_FRect rcHead = {tWidget.rc.x, rcColumns.y, tWidget.rc.w, rcColumns.h};
                TextCentred(pRenderer, tWidget.nSlot ? "Second button" : "Button", rcHead, u * 0.02f, kDim);
            }
        }
    }
    if (tLayout.rcPage.w > 0) {
        char szPage[32];
        int nRows = RowCount(tScreen.eTab);
        snprintf(szPage, sizeof(szPage), "%d-%d of %d", tScreen.nTop + 1, SDL_min(tScreen.nTop + kRows, nRows), nRows);
        TextCentred(pRenderer, szPage, tLayout.rcPage, u * 0.022f, kDim);
    }
}

void DrawBox(SDL_Renderer* pRenderer, const Screen& tScreen, const Layout& tLayout) {
    float u = tLayout.fUnit;
    const SDL_FRect& rcBox = tLayout.rcBox;
    Fill(pRenderer, tLayout.rcPanel, kShade);
    Fill(pRenderer, rcBox, kPanel);
    Border(pRenderer, rcBox, SDL_max(2.0f, u * 0.004f), kBronze);
    Border(pRenderer, Inset(rcBox, u * 0.01f), SDL_max(1.0f, u * 0.0015f), kBronzeFaint);
    auto Row = [&](float fY, const char* szText, float fHeight, SDL_FColor tColor) {
        TextCentred(pRenderer, szText, {rcBox.x, rcBox.y + u * fY, rcBox.w, u * 0.05f}, u * fHeight, tColor);
    };
    if (tScreen.bCapture) {
        Command eCommand = CommandOfRow(tScreen.eTab, tScreen.nRow);
        Row(0.035f, "Press a button for", 0.028f, kBone);
        Row(0.1f, CommandTitle(eCommand), 0.038f, kGold);
        if (ContextOf(eCommand) == kContextGame) {
            Row(0.17f, "Hold the second bar or item labels button first to use that layer", 0.02f, kDim);
        }
        uint64_t nNow = NowMs();
        char szLeft[32];
        snprintf(szLeft, sizeof(szLeft), "Cancel (%d)",
                 tScreen.nCaptureEnd > nNow ? (int)((tScreen.nCaptureEnd - nNow + 999) / 1000) : 0);
        Button(pRenderer, tLayout.aWidgets[tLayout.nFirstLive].rc, szLeft, u, false);
    } else {
        Row(0.06f, "Reset to defaults?", 0.038f, kGold);
        Row(0.15f, "Every option and every button goes back", 0.024f, kBone);
        for (int i = tLayout.nFirstLive; i < tLayout.nWidgets; ++i) {
            bool bReset = tLayout.aWidgets[i].ePart == kPartReset;
            Button(pRenderer, tLayout.aWidgets[i].rc, bReset ? "Reset" : "Cancel", u, bReset == tScreen.bConfirmYes);
        }
    }
}

}  // namespace

void DrawRemapScreen(SDL_Renderer* pRenderer) {
    static const Screen kFresh = {};
    if (!s_tScreen.bOpen && ForcedOverlay() != kOverlayRemap) {
        return;
    }
    const Screen& tScreen = s_tScreen.bOpen ? s_tScreen : kFresh;
    Layout tLayout;
    if (!BuildLayout(tScreen, &tLayout)) {
        return;
    }
    SDL_BlendMode eBlend = SDL_BLENDMODE_NONE;
    SDL_GetRenderDrawBlendMode(pRenderer, &eBlend);
    SDL_FColor tDrawColor = {0, 0, 0, 1};
    SDL_GetRenderDrawColorFloat(pRenderer, &tDrawColor.r, &tDrawColor.g, &tDrawColor.b, &tDrawColor.a);
    SDL_SetRenderDrawBlendMode(pRenderer, SDL_BLENDMODE_BLEND);
    float u = tLayout.fUnit;
    const SDL_FRect& rcPanel = tLayout.rcPanel;
    Fill(pRenderer, tLayout.rcPicture, kShade);
    Fill(pRenderer, rcPanel, kPanel);
    Border(pRenderer, rcPanel, SDL_max(2.0f, u * 0.004f), kBronze);
    Border(pRenderer, Inset(rcPanel, u * 0.01f), SDL_max(1.0f, u * 0.0015f), kBronzeFaint);
    static constexpr float kRules[] = {0.155f, 0.83f};
    for (float fY : kRules) {
        Fill(pRenderer, {rcPanel.x + u * 0.025f, tLayout.rcPicture.y + u * fY, rcPanel.w - u * 0.05f, SDL_max(1.0f, u * 0.002f)},
             kBronzeFaint);
    }
    DrawList(pRenderer, tScreen, tLayout);
    const SDL_FRect& rcStatus = tLayout.rcStatus;
    const bool bMessage = tScreen.szMessage[0] && NowMs() < tScreen.nMessageEnd;
    if (bMessage) {
        Text(pRenderer, tScreen.szMessage, rcStatus.x + u * 0.025f, rcStatus.y + rcStatus.h * 0.5f, u * 0.028f, rcStatus.w - u * 0.05f,
             kGold);
    } else {
        DrawNote(pRenderer, NoteOf(tScreen), rcStatus, u, ActiveDevice() == kDevicePad);
    }
    if (!bMessage && ActiveDevice() == kDevicePad) {
        float x = rcStatus.x + u * 0.01f, cy = rcStatus.y + rcStatus.h * 0.5f + (HasOptions(tScreen.eTab) ? u * 0.023f : 0.0f);
        float fWidth = Legend(pRenderer, tScreen, x, cy, u, false);
        float fMax = rcStatus.w - u * 0.02f;
        Legend(pRenderer, tScreen, x, cy, fWidth > fMax ? u * fMax / fWidth : u, true);
    }
    if (tScreen.bCapture || tScreen.bConfirm) {
        DrawBox(pRenderer, tScreen, tLayout);
    }
    SDL_SetRenderDrawBlendMode(pRenderer, eBlend);
    SDL_SetRenderDrawColorFloat(pRenderer, tDrawColor.r, tDrawColor.g, tDrawColor.b, tDrawColor.a);
}

namespace Pad {

// Lets go of all that is held on both sides of the screen: a menu's button or key while it opens, a control while it closes.
static void LetGo() {
    ResetPad();
    ResetTouch();
    ReleasePointer();
}

void OpenRemapScreen() {
    if (s_tScreen.bCapture) {
        EndCapture();
    }
    s_tScreen = {};
    s_tScreen.bOpen = true;
    s_tScreen.bPad = IsPadConnected();
    LetGo();
}

void CloseRemapScreen() {
    if (!s_tScreen.bOpen) {
        return;
    }
    if (s_tScreen.bCapture) {
        EndCapture();
    }
    s_tScreen.bOpen = false;
    LetGo();
}

bool IsRemapScreenOpen() {
    return s_tScreen.bOpen;
}

void StepRemapScreen(const Intent& tIntent, uint64_t nNowMs) {
    if (!s_tScreen.bOpen) {
        return;
    }
    bool bPad = IsPadConnected();
    if (s_tScreen.bPad && !bPad && ActiveDevice() != kDeviceTouch) {
        CloseRemapScreen();  // nothing is left that works it
        return;
    }
    s_tScreen.bPad = bPad;
    if (s_tScreen.bCapture) {
        StepCaptureWait(nNowMs);
        return;
    }
    bool bBack = IsPressed(tIntent, kCmdMenuBack) || IsPressed(tIntent, kCmdMenuClose);
    bool bUp = IsPressed(tIntent, kCmdMenuUp), bDown = IsPressed(tIntent, kCmdMenuDown);
    bool bLeft = IsPressed(tIntent, kCmdMenuLeft), bRight = IsPressed(tIntent, kCmdMenuRight);
    bool bSelect = IsPressed(tIntent, kCmdMenuSelect);
    if (s_tScreen.bConfirm) {
        if (bBack) {
            s_tScreen.bConfirm = false;
        } else if (bUp || bDown || bLeft || bRight) {
            s_tScreen.bConfirmYes = !s_tScreen.bConfirmYes;
        } else if (bSelect) {
            if (s_tScreen.bConfirmYes) {
                ResetAll();
            } else {
                s_tScreen.bConfirm = false;
            }
        }
        return;
    }
    if (bBack) {
        CloseRemapScreen();
    } else if (IsPressed(tIntent, kCmdMenuPrevTab)) {
        SwitchTab(s_tScreen.eTab - 1);
    } else if (IsPressed(tIntent, kCmdMenuNextTab)) {
        SwitchTab(s_tScreen.eTab + 1);
    } else if (bUp || bDown) {
        // The tabs are the row above the first, and the list goes round.
        int nRows = RowCount(s_tScreen.eTab) + 1;
        s_tScreen.nRow = (s_tScreen.nRow - kTabRow + (bDown ? 1 : nRows - 1)) % nRows + kTabRow;
        ShowRow();
    } else if (bLeft || bRight) {
        Sideways(bRight ? 1 : -1);
    } else if (bSelect) {
        Activate();
    } else if (IsPressed(tIntent, kCmdMenuUse) && !HasOptions(s_tScreen.eTab) && s_tScreen.nRow != kTabRow) {
        ClearSlot();
    }
}

static const Widget* HitWidget(const Layout& tLayout, float fX, float fY) {
    SDL_FPoint tPoint = {fX, fY};
    // The last one added lies on top: a slot over its row.
    for (int i = tLayout.nWidgets - 1; i >= tLayout.nFirstLive; --i) {
        if (SDL_PointInRectFloat(&tPoint, &tLayout.aWidgets[i].rc)) {
            return &tLayout.aWidgets[i];
        }
    }
    return nullptr;
}

bool IsSameRemapControl(float fAX, float fAY, float fBX, float fBY) {
    Layout tLayout;
    if (!s_tScreen.bOpen || !BuildLayout(s_tScreen, &tLayout)) {
        return false;
    }
    const Widget* pHit = HitWidget(tLayout, fAX, fAY);
    return pHit && pHit == HitWidget(tLayout, fBX, fBY);
}

void TapRemapScreen(float fX, float fY) {
    Layout tLayout;
    if (!s_tScreen.bOpen || !BuildLayout(s_tScreen, &tLayout)) {
        return;
    }
    const Widget* pHit = HitWidget(tLayout, fX, fY);
    if (!pHit) {
        return;
    }
    switch (pHit->ePart) {
        case kPartTab:
            SwitchTab(pHit->nIndex);
            break;
        case kPartDone:
            CloseRemapScreen();
            break;
        case kPartRow:
            s_tScreen.nRow = pHit->nIndex;
            break;
        case kPartSlot:
        case kPartClear:
            s_tScreen.nRow = pHit->nIndex;
            s_tScreen.nSlot = pHit->nSlot;
            if (pHit->ePart == kPartSlot) {
                BeginCapture();
            } else {
                ClearSlot();
            }
            break;
        case kPartMinus:
        case kPartPlus:
            s_tScreen.nRow = pHit->nIndex;
            ChangeOption(OptionOfRow(s_tScreen.eTab, pHit->nIndex), pHit->ePart == kPartPlus ? 1 : -1);
            break;
        case kPartValue:
            s_tScreen.nRow = pHit->nIndex;
            if (OptionOfRow(s_tScreen.eTab, pHit->nIndex) == kOptReset) {
                AskReset();
            } else if (!IsNumber(OptionOfRow(s_tScreen.eTab, pHit->nIndex))) {
                ChangeOption(OptionOfRow(s_tScreen.eTab, pHit->nIndex), 1, true);
            }
            break;
        case kPartPageUp:
        case kPartPageDown:
            TurnPage(pHit->ePart == kPartPageUp ? -1 : 1);
            break;
        case kPartCancel:
            if (s_tScreen.bCapture) {
                EndCapture();
            }
            s_tScreen.bConfirm = false;
            break;
        case kPartReset:
            ResetAll();
            break;
    }
}

}  // namespace Pad

}  // namespace Win32Posix

#endif  // !defined(_WIN32) && D2_BACKEND_POSIX
