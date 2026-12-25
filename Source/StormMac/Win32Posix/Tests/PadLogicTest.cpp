// Tests of PadLogic.cpp.
#include "Source/D2Client/Input/LabelFlip.h"
#include "Source/StormMac/Win32Posix/Win32PosixPad.h"
#include "Source/StormMac/Win32Posix/Tests/PadTest.h"

#include <cmath>
#include <initializer_list>
#include <limits>

using namespace Win32Posix::Pad;

namespace {

bool Near(float fA, float fB, float fEps = 1e-4f) {
    return std::fabs(fA - fB) < fEps;
}

Settings MakeTestSettings() {
    Settings t;
    t.aaBindings[kCmdInteract][0] = {kPadA, kLayerBase};
    t.aaBindings[kCmdSkill2][0] = {kPadX, kLayerBase};
    t.aaBindings[kCmdSkill3][0] = {kPadB, kLayerBase};
    t.aaBindings[kCmdSkill6][0] = {kPadRT, kLayerBase};
    t.aaBindings[kCmdSkill7][0] = {kPadA, kLayerSecond};
    t.aaBindings[kCmdSkill8][0] = {kPadX, kLayerSecond};
    t.aaBindings[kCmdSecondBar][0] = {kPadLT, kLayerBase};
    t.aaBindings[kCmdItemLabels][0] = {kPadLB, kLayerBase};
    t.aaBindings[kCmdBelt1][0] = {kPadLeft, kLayerBase};
    t.aaBindings[kCmdMercBelt1][0] = {kPadLeft, kLayerLabels};
    t.aaBindings[kCmdMap][0] = {kPadView, kLayerBase};
    t.aaBindings[kCmdInventory][0] = {kPadUp, kLayerSecond};
    t.aaBindings[kCmdMenuSelect][0] = {kPadA, kLayerBase};
    t.aaBindings[kCmdMenuBack][0] = {kPadB, kLayerBase};
    t.aaBindings[kCmdMenuUse][0] = {kPadX, kLayerBase};
    t.aaBindings[kCmdMenuPrevTab][0] = {kPadLB, kLayerBase};
    t.aaBindings[kCmdMenuNextTab][0] = {kPadRB, kLayerBase};
    t.aaBindings[kCmdMenuUp][0] = {kPadUp, kLayerBase};
    t.aaBindings[kCmdMenuUp][1] = {kPadLeftStickUp, kLayerBase};
    t.aaBindings[kCmdMenuDown][0] = {kPadDown, kLayerBase};
    t.aaBindings[kCmdMenuDown][1] = {kPadLeftStickDown, kLayerBase};
    t.aaBindings[kCmdMenuLeft][0] = {kPadLeft, kLayerBase};
    t.aaBindings[kCmdMenuLeft][1] = {kPadLeftStickLeft, kLayerBase};
    t.aaBindings[kCmdMenuRight][0] = {kPadRight, kLayerBase};
    t.aaBindings[kCmdMenuRight][1] = {kPadLeftStickRight, kLayerBase};
    return t;
}

PadRaw ConnectedRaw() {
    PadRaw tRaw = {};
    tRaw.bConnected = true;
    return tRaw;
}

Intent StepRaw(PadLogic* pLogic, const PadRaw& tRaw, const Settings& tSettings, Context eContext, uint64_t nNowMs,
               bool bMenuSecond = false) {
    PadState tState = {};
    NormalizePad(tRaw, tSettings, &tState);
    Intent tIntent = {};
    StepPadLogic(pLogic, tState, tSettings, eContext, nNowMs, &tIntent, bMenuSecond);
    return tIntent;
}

void TestButtonBitsMask() {
    const PadButton aeButtons[16] = {
        kPadA, kPadB, kPadX, kPadY, kPadLB, kPadRB, kPadLT, kPadRT,
        kPadView, kPadMenu, kPadL3, kPadR3, kPadUp, kPadDown, kPadLeft, kPadRight,
    };
    for (int i = 0; i < (int)(sizeof(aeButtons) / sizeof(aeButtons[0])); ++i) {
        PAD_CHECK(ButtonBit(aeButtons[i]) == (1u << i));
    }

    const Settings tSettings = MakeTestSettings();
    PadRaw tRaw = ConnectedRaw();
    tRaw.nButtons = ButtonBit(kPadA) | ButtonBit(kPadRight) | ButtonBit(kPadR3) | 0xF0000000u;
    PadState tState = {};
    NormalizePad(tRaw, tSettings, &tState);
    PAD_CHECK(tState.nButtons == (ButtonBit(kPadA) | ButtonBit(kPadRight) | ButtonBit(kPadR3)));

    tRaw.nButtons &= ~ButtonBit(kPadA);
    NormalizePad(tRaw, tSettings, &tState);
    PAD_CHECK(tState.nButtons == (ButtonBit(kPadRight) | ButtonBit(kPadR3)));
}

void TestStickDeadzoneAndRescale() {
    Settings tSettings = MakeTestSettings();
    PadState tState = {};

    PadRaw tRaw = ConnectedRaw();
    tRaw.afAxes[kAxisLeftX] = 0.1f;
    tRaw.afAxes[kAxisLeftY] = 0.1f;
    NormalizePad(tRaw, tSettings, &tState);
    PAD_CHECK(tState.fLeftX == 0.0f && tState.fLeftY == 0.0f);

    tRaw.afAxes[kAxisLeftX] = 0.2f;
    tRaw.afAxes[kAxisLeftY] = 0.0f;
    NormalizePad(tRaw, tSettings, &tState);
    PAD_CHECK(tState.fLeftX == 0.0f && tState.fLeftY == 0.0f);

    tRaw.afAxes[kAxisLeftX] = -0.6f;
    tRaw.afAxes[kAxisLeftY] = 0.0f;
    tRaw.afAxes[kAxisRightY] = 1.0f;
    NormalizePad(tRaw, tSettings, &tState);
    PAD_CHECK(Near(tState.fLeftX, -0.5f) && tState.fLeftY == 0.0f);
    PAD_CHECK(Near(tState.fRightY, 1.0f) && tState.fRightX == 0.0f);

    tRaw.afAxes[kAxisLeftX] = 1.0f;
    tRaw.afAxes[kAxisLeftY] = 1.0f;
    NormalizePad(tRaw, tSettings, &tState);
    const float fLen = std::hypot(tState.fLeftX, tState.fLeftY);
    PAD_CHECK(fLen <= 1.0f + 1e-6f && Near(fLen, 1.0f) && Near(tState.fLeftX, tState.fLeftY));

    const float fNaN = std::numeric_limits<float>::quiet_NaN();
    const float fInf = std::numeric_limits<float>::infinity();
    tRaw.afAxes[kAxisLeftX] = fNaN;
    tRaw.afAxes[kAxisLeftY] = 0.5f;
    tRaw.afAxes[kAxisRightX] = 0.5f;
    tRaw.afAxes[kAxisRightY] = fInf;
    NormalizePad(tRaw, tSettings, &tState);
    PAD_CHECK(tState.fLeftX == 0.0f && tState.fLeftY == 0.0f);
    PAD_CHECK(tState.fRightX == 0.0f && tState.fRightY == 0.0f);

    tSettings.fLeftDeadZone = 0.0f;
    tRaw = ConnectedRaw();
    tRaw.afAxes[kAxisLeftX] = 5.0f;
    NormalizePad(tRaw, tSettings, &tState);
    PAD_CHECK(Near(tState.fLeftX, 1.0f) && tState.fLeftY == 0.0f);
}

void TestTriggersAndStickDirections() {
    const Settings tSettings = MakeTestSettings();
    PadState tState = {};
    PadRaw tRaw = ConnectedRaw();

    const float fNaN = std::numeric_limits<float>::quiet_NaN();
    tRaw.afAxes[kAxisLeftTrigger] = -0.2f;
    tRaw.afAxes[kAxisRightTrigger] = fNaN;
    NormalizePad(tRaw, tSettings, &tState);
    PAD_CHECK(tState.fLeftTrigger == 0.0f && tState.fRightTrigger == 0.0f);
    PAD_CHECK((tState.nButtons & (ButtonBit(kPadLT) | ButtonBit(kPadRT))) == 0u);

    tRaw.afAxes[kAxisLeftTrigger] = 1.5f;
    tRaw.afAxes[kAxisRightTrigger] = 0.3f;
    NormalizePad(tRaw, tSettings, &tState);
    PAD_CHECK(tState.fLeftTrigger == 1.0f && Near(tState.fRightTrigger, 0.3f));
    PAD_CHECK((tState.nButtons & ButtonBit(kPadLT)) != 0u);
    PAD_CHECK((tState.nButtons & ButtonBit(kPadRT)) == 0u);

    tRaw.afAxes[kAxisRightTrigger] = 0.8f;
    NormalizePad(tRaw, tSettings, &tState);
    PAD_CHECK((tState.nButtons & ButtonBit(kPadRT)) != 0u);

    tRaw.afAxes[kAxisRightTrigger] = 0.0f;
    NormalizePad(tRaw, tSettings, &tState);
    PAD_CHECK((tState.nButtons & ButtonBit(kPadRT)) == 0u);

    // Stronger axis only, and never two direction bits on an exact diagonal.
    tRaw = ConnectedRaw();
    tRaw.afAxes[kAxisLeftX] = 0.95f;
    tRaw.afAxes[kAxisLeftY] = 0.55f;
    tRaw.afAxes[kAxisRightX] = -0.9f;
    tRaw.afAxes[kAxisRightY] = -0.9f;
    NormalizePad(tRaw, tSettings, &tState);
    PAD_CHECK((tState.nButtons & ButtonBit(kPadLeftStickRight)) != 0u);
    PAD_CHECK((tState.nButtons & ButtonBit(kPadLeftStickDown)) == 0u);
    const uint32_t nRightDirs = tState.nButtons & (ButtonBit(kPadRightStickUp) | ButtonBit(kPadRightStickDown) |
                                                   ButtonBit(kPadRightStickLeft) | ButtonBit(kPadRightStickRight));
    PAD_CHECK(nRightDirs != 0u && (nRightDirs & (nRightDirs - 1u)) == 0u);
}

void TestNormalizeDoesNotSwapSticks() {
    Settings tSettings = MakeTestSettings();
    tSettings.bSwapSticks = true;
    PadRaw tRaw = ConnectedRaw();
    tRaw.afAxes[kAxisLeftX] = 1.0f;
    tRaw.afAxes[kAxisRightY] = -1.0f;
    PadState tState = {};
    NormalizePad(tRaw, tSettings, &tState);
    PAD_CHECK(Near(tState.fLeftX, 1.0f) && tState.fLeftY == 0.0f);
    PAD_CHECK(tState.fRightX == 0.0f && Near(tState.fRightY, -1.0f));
    PAD_CHECK((tState.nButtons & ButtonBit(kPadLeftStickRight)) != 0u);
    PAD_CHECK((tState.nButtons & ButtonBit(kPadRightStickUp)) != 0u);
}

void TestDisconnectedPadRests() {
    const Settings tSettings = MakeTestSettings();
    PadLogic* pLogic = CreatePadLogic();

    PadRaw tRaw = ConnectedRaw();
    tRaw.nButtons = ButtonBit(kPadA);
    tRaw.afAxes[kAxisLeftX] = 1.0f;
    Intent tIntent = StepRaw(pLogic, tRaw, tSettings, kContextGame, 0);
    PAD_CHECK(IsDown(tIntent, kCmdInteract) && Near(tIntent.fMoveX, 1.0f));

    tRaw.bConnected = false;
    PadState tState = {};
    NormalizePad(tRaw, tSettings, &tState);
    PAD_CHECK(!tState.bConnected && tState.nButtons == 0u && tState.fLeftX == 0.0f);

    StepPadLogic(pLogic, tState, tSettings, kContextGame, 16, &tIntent);
    PAD_CHECK(tIntent.nDown == 0u && tIntent.nPressed == 0u && tIntent.nPressedOther == 0u);
    PAD_CHECK(tIntent.nReleased == CommandBit(kCmdInteract));
    PAD_CHECK(tIntent.fMoveX == 0.0f && tIntent.fMoveY == 0.0f && tIntent.fAimX == 0.0f && tIntent.fAimY == 0.0f);

    StepPadLogic(pLogic, tState, tSettings, kContextGame, 32, &tIntent);
    PAD_CHECK(tIntent.nDown == 0u && tIntent.nPressed == 0u && tIntent.nReleased == 0u);

    DestroyPadLogic(pLogic);
}

void TestGameEdgesWithTriggerAndButton() {
    const Settings tSettings = MakeTestSettings();
    PadLogic* pLogic = CreatePadLogic();

    PadRaw tRaw = ConnectedRaw();
    tRaw.afAxes[kAxisRightTrigger] = 1.0f;
    tRaw.nButtons = ButtonBit(kPadView);
    Intent tIntent = StepRaw(pLogic, tRaw, tSettings, kContextGame, 16);
    PAD_CHECK(tIntent.nPressed == (CommandBit(kCmdSkill6) | CommandBit(kCmdMap)));
    PAD_CHECK(tIntent.nDown == (CommandBit(kCmdSkill6) | CommandBit(kCmdMap)));
    PAD_CHECK(tIntent.nReleased == 0u);

    tIntent = StepRaw(pLogic, tRaw, tSettings, kContextGame, 32);
    PAD_CHECK(tIntent.nPressed == 0u && tIntent.nReleased == 0u);
    PAD_CHECK(tIntent.nDown == (CommandBit(kCmdSkill6) | CommandBit(kCmdMap)));

    tRaw.afAxes[kAxisRightTrigger] = 0.0f;
    tIntent = StepRaw(pLogic, tRaw, tSettings, kContextGame, 48);
    PAD_CHECK(tIntent.nReleased == CommandBit(kCmdSkill6));
    PAD_CHECK(tIntent.nDown == CommandBit(kCmdMap));
    PAD_CHECK(tIntent.nPressed == 0u);

    DestroyPadLogic(pLogic);
}

void TestMenuCommandsOncePerPress() {
    const Settings tSettings = MakeTestSettings();
    PadLogic* pLogic = CreatePadLogic();

    PadRaw tRaw = ConnectedRaw();
    tRaw.nButtons = ButtonBit(kPadA) | ButtonBit(kPadRB);
    Intent tIntent = StepRaw(pLogic, tRaw, tSettings, kContextMenu, 16);
    PAD_CHECK(tIntent.nPressed == (CommandBit(kCmdMenuSelect) | CommandBit(kCmdMenuNextTab)));
    PAD_CHECK(tIntent.nDown == (CommandBit(kCmdMenuSelect) | CommandBit(kCmdMenuNextTab)));

    tIntent = StepRaw(pLogic, tRaw, tSettings, kContextMenu, 32);
    PAD_CHECK(tIntent.nPressed == 0u && tIntent.nReleased == 0u);

    tRaw.nButtons = 0u;
    tIntent = StepRaw(pLogic, tRaw, tSettings, kContextMenu, 48);
    PAD_CHECK(tIntent.nReleased == (CommandBit(kCmdMenuSelect) | CommandBit(kCmdMenuNextTab)));

    tRaw.nButtons = ButtonBit(kPadB) | ButtonBit(kPadLB);
    tIntent = StepRaw(pLogic, tRaw, tSettings, kContextMenu, 64);
    PAD_CHECK(tIntent.nPressed == (CommandBit(kCmdMenuBack) | CommandBit(kCmdMenuPrevTab)));

    DestroyPadLogic(pLogic);
}

void TestMenuDirectionRepeatAndLongFrame() {
    const Settings tSettings = MakeTestSettings();
    PadLogic* pLogic = CreatePadLogic();

    PadRaw tRaw = ConnectedRaw();
    tRaw.nButtons = ButtonBit(kPadDown);
    uint64_t nNow = 1000;
    Intent tIntent = StepRaw(pLogic, tRaw, tSettings, kContextMenu, nNow);
    PAD_CHECK(tIntent.nPressed == CommandBit(kCmdMenuDown));

    uint64_t anFired[16] = {};
    int nFired = 0;
    for (int i = 0; i < 80; ++i) {
        nNow += 16;
        tIntent = StepRaw(pLogic, tRaw, tSettings, kContextMenu, nNow);
        if (IsPressed(tIntent, kCmdMenuDown) && nFired < 16) {
            anFired[nFired++] = nNow - 1000;
        }
    }
    PAD_CHECK(nFired >= 7);
    PAD_CHECK(anFired[0] >= 400 && anFired[0] < 416);
    for (int i = 1; i < nFired; ++i) {
        const uint64_t nGap = anFired[i] - anFired[i - 1];
        PAD_CHECK(nGap >= 104 && nGap <= 136);
    }

    tRaw.nButtons = 0u;
    nNow += 16;
    StepRaw(pLogic, tRaw, tSettings, kContextMenu, nNow);
    nNow += 5000;
    tIntent = StepRaw(pLogic, tRaw, tSettings, kContextMenu, nNow);
    PAD_CHECK(tIntent.nPressed == 0u);

    tRaw.nButtons = ButtonBit(kPadDown);
    nNow += 16;
    tIntent = StepRaw(pLogic, tRaw, tSettings, kContextMenu, nNow);
    PAD_CHECK(tIntent.nPressed == CommandBit(kCmdMenuDown));
    nNow += 200;
    tIntent = StepRaw(pLogic, tRaw, tSettings, kContextMenu, nNow);
    PAD_CHECK(tIntent.nPressed == 0u);

    // Long frame gives one repeat, not a burst on the next normal frame.
    tRaw.nButtons = ButtonBit(kPadUp);
    nNow += 16;
    tIntent = StepRaw(pLogic, tRaw, tSettings, kContextMenu, nNow);
    PAD_CHECK(IsPressed(tIntent, kCmdMenuUp));
    nNow += 3000;
    tIntent = StepRaw(pLogic, tRaw, tSettings, kContextMenu, nNow);
    PAD_CHECK(tIntent.nPressed == CommandBit(kCmdMenuUp));
    nNow += 16;
    tIntent = StepRaw(pLogic, tRaw, tSettings, kContextMenu, nNow);
    PAD_CHECK(tIntent.nPressed == 0u);
    nNow += 3000;
    tIntent = StepRaw(pLogic, tRaw, tSettings, kContextMenu, nNow);
    PAD_CHECK(tIntent.nPressed == CommandBit(kCmdMenuUp));

    DestroyPadLogic(pLogic);
}

void TestLeftStickMenuNavigationAndRepeat() {
    const Settings tSettings = MakeTestSettings();
    PadLogic* pLogic = CreatePadLogic();

    PadRaw tRaw = ConnectedRaw();
    tRaw.afAxes[kAxisLeftX] = 0.3f;
    Intent tIntent = StepRaw(pLogic, tRaw, tSettings, kContextMenu, 16);
    PAD_CHECK(tIntent.nPressed == 0u);

    tRaw.afAxes[kAxisLeftX] = 0.95f;
    tRaw.afAxes[kAxisLeftY] = 0.55f;
    tIntent = StepRaw(pLogic, tRaw, tSettings, kContextMenu, 32);
    PAD_CHECK(tIntent.nPressed == CommandBit(kCmdMenuRight));

    tRaw.afAxes[kAxisLeftX] = 0.0f;
    tRaw.afAxes[kAxisLeftY] = -1.0f;
    tIntent = StepRaw(pLogic, tRaw, tSettings, kContextMenu, 48);
    PAD_CHECK(tIntent.nPressed == CommandBit(kCmdMenuUp));

    tIntent = StepRaw(pLogic, tRaw, tSettings, kContextMenu, 548);
    PAD_CHECK(tIntent.nPressed == CommandBit(kCmdMenuUp));

    DestroyPadLogic(pLogic);
}

// What was taken away and what was let go.
void TestCancelledReleases() {
    const Settings tSettings = MakeTestSettings();
    PadLogic* pLogic = CreatePadLogic();
    const uint64_t nBit = CommandBit(kCmdInteract);
    PadRaw tDown = ConnectedRaw(), tUp = ConnectedRaw();
    tDown.nButtons = ButtonBit(kPadA);
    uint64_t nNow = 0;
    const auto Take = [&](const PadRaw& tRaw, Context eContext) { return StepRaw(pLogic, tRaw, tSettings, eContext, nNow += 16); };
    const auto IsRelease = [&](const Intent& t, bool bCancelled) { return t.nReleased == nBit && t.nCancelled == (bCancelled ? nBit : 0u); };

    Take(tDown, kContextGame);
    PAD_CHECK(IsRelease(Take(tUp, kContextGame), false));  // let go
    PAD_CHECK(Take(tUp, kContextGame).nCancelled == 0u);

    Take(tDown, kContextGame);
    ResetPadLogic(pLogic);  // the focus is lost, and the button goes up before the next step
    PAD_CHECK(IsRelease(Take(tUp, kContextGame), true));
    PAD_CHECK(Take(tUp, kContextGame).nCancelled == 0u);

    Take(tDown, kContextGame);
    PAD_CHECK(IsRelease(Take(tDown, kContextMenu), true));
    Take(tUp, kContextMenu);
    Take(tUp, kContextGame);

    Take(tDown, kContextGame);
    PAD_CHECK(IsRelease(Take(PadRaw{}, kContextGame), true));  // unplugged
    DestroyPadLogic(pLogic);
}

void TestContextChangeRequiresRelease() {
    const Settings tSettings = MakeTestSettings();
    PadLogic* pLogic = CreatePadLogic();

    PadRaw tRaw = ConnectedRaw();
    tRaw.nButtons = ButtonBit(kPadA);
    Intent tIntent = StepRaw(pLogic, tRaw, tSettings, kContextGame, 16);
    PAD_CHECK(tIntent.nPressed == CommandBit(kCmdInteract));

    tIntent = StepRaw(pLogic, tRaw, tSettings, kContextMenu, 32);
    PAD_CHECK(tIntent.nReleased == CommandBit(kCmdInteract));
    PAD_CHECK(tIntent.nPressed == 0u && tIntent.nDown == 0u && tIntent.nPressedOther == 0u);

    tIntent = StepRaw(pLogic, tRaw, tSettings, kContextMenu, 48);
    PAD_CHECK(tIntent.nPressed == 0u && tIntent.nDown == 0u && tIntent.nReleased == 0u);

    tRaw.nButtons = 0u;
    tIntent = StepRaw(pLogic, tRaw, tSettings, kContextMenu, 64);
    PAD_CHECK(tIntent.nPressed == 0u && tIntent.nDown == 0u);

    tRaw.nButtons = ButtonBit(kPadA);
    tIntent = StepRaw(pLogic, tRaw, tSettings, kContextMenu, 80);
    PAD_CHECK(tIntent.nPressed == CommandBit(kCmdMenuSelect));

    DestroyPadLogic(pLogic);
}

void TestRebindingAndSettingsApply() {
    Settings tSettings = MakeTestSettings();
    tSettings.aaBindings[kCmdMenuSelect][0] = {kPadX, kLayerBase};
    tSettings.aaBindings[kCmdMenuUse][0] = {kPadNone, kLayerBase};

    PadLogic* pLogic = CreatePadLogic();
    PadRaw tRaw = ConnectedRaw();
    tRaw.nButtons = ButtonBit(kPadA);
    Intent tIntent = StepRaw(pLogic, tRaw, tSettings, kContextMenu, 16);
    PAD_CHECK(tIntent.nPressed == 0u);

    tRaw.nButtons = 0u;
    StepRaw(pLogic, tRaw, tSettings, kContextMenu, 32);

    tRaw.nButtons = ButtonBit(kPadX);
    tIntent = StepRaw(pLogic, tRaw, tSettings, kContextMenu, 48);
    PAD_CHECK(tIntent.nPressed == CommandBit(kCmdMenuSelect));

    tRaw.nButtons = 0u;
    tRaw.afAxes[kAxisRightX] = 0.4f;
    tSettings.fRightDeadZone = 0.5f;
    PadState tState = {};
    NormalizePad(tRaw, tSettings, &tState);
    PAD_CHECK(tState.fRightX == 0.0f);

    tSettings.fRightDeadZone = 0.1f;
    NormalizePad(tRaw, tSettings, &tState);
    PAD_CHECK(tState.fRightX > 0.0f);

    DestroyPadLogic(pLogic);
}

void TestLayersPriorityFallbackAndMenus() {
    Settings tSettings = MakeTestSettings();
    tSettings.aaBindings[kCmdMercBelt1][0] = {kPadX, kLayerLabels};
    // Put a non-base binding on a menu command to confirm menus ignore layers.
    tSettings.aaBindings[kCmdMenuRemap][0] = {kPadY, kLayerSecond};

    PadLogic* pLogic = CreatePadLogic();
    PadRaw tRaw = ConnectedRaw();

    // Both layer buttons held: kLayerSecond wins over kLayerLabels.
    tRaw.afAxes[kAxisLeftTrigger] = 1.0f;
    tRaw.nButtons = ButtonBit(kPadLB);
    StepRaw(pLogic, tRaw, tSettings, kContextGame, 16);
    tRaw.nButtons = ButtonBit(kPadLB) | ButtonBit(kPadX);
    Intent tIntent = StepRaw(pLogic, tRaw, tSettings, kContextGame, 32);
    PAD_CHECK(tIntent.nPressed == CommandBit(kCmdSkill8));

    // Unbound button on held layer falls back to base layer.
    tRaw.nButtons = ButtonBit(kPadLB) | ButtonBit(kPadX) | ButtonBit(kPadView);
    tIntent = StepRaw(pLogic, tRaw, tSettings, kContextGame, 48);
    PAD_CHECK(tIntent.nPressed == CommandBit(kCmdMap));

    // Release LT and X, keep LB held: kLayerLabels applies.
    tRaw.afAxes[kAxisLeftTrigger] = 0.0f;
    tRaw.nButtons = ButtonBit(kPadLB);
    StepRaw(pLogic, tRaw, tSettings, kContextGame, 64);
    tRaw.nButtons = ButtonBit(kPadLB) | ButtonBit(kPadX);
    tIntent = StepRaw(pLogic, tRaw, tSettings, kContextGame, 80);
    PAD_CHECK(tIntent.nPressed == CommandBit(kCmdMercBelt1));

    // Menus have only the base layer.
    tRaw = ConnectedRaw();
    StepRaw(pLogic, tRaw, tSettings, kContextMenu, 96);
    tRaw.afAxes[kAxisLeftTrigger] = 1.0f;
    StepRaw(pLogic, tRaw, tSettings, kContextMenu, 112);
    tRaw.nButtons = ButtonBit(kPadY);
    tIntent = StepRaw(pLogic, tRaw, tSettings, kContextMenu, 128);
    PAD_CHECK(tIntent.nPressed == 0u && tIntent.nDown == 0u);

    DestroyPadLogic(pLogic);
}

void TestCommandStaysDownAcrossLayerChanges() {
    const Settings tSettings = MakeTestSettings();
    PadLogic* pLogic = CreatePadLogic();

    // Start on second layer, release LT while A stays held: kCmdSkill7 stays down.
    PadRaw tRaw = ConnectedRaw();
    tRaw.afAxes[kAxisLeftTrigger] = 1.0f;
    StepRaw(pLogic, tRaw, tSettings, kContextGame, 16);

    tRaw.nButtons = ButtonBit(kPadA);
    Intent tIntent = StepRaw(pLogic, tRaw, tSettings, kContextGame, 32);
    PAD_CHECK(tIntent.nPressed == CommandBit(kCmdSkill7));
    PAD_CHECK(IsDown(tIntent, kCmdSkill7));

    tRaw.afAxes[kAxisLeftTrigger] = 0.0f;
    tIntent = StepRaw(pLogic, tRaw, tSettings, kContextGame, 48);
    PAD_CHECK(IsDown(tIntent, kCmdSkill7));
    PAD_CHECK(!IsDown(tIntent, kCmdInteract));
    PAD_CHECK(tIntent.nPressed == 0u);
    PAD_CHECK(tIntent.nReleased == CommandBit(kCmdSecondBar));

    tRaw.nButtons = 0u;
    tIntent = StepRaw(pLogic, tRaw, tSettings, kContextGame, 64);
    PAD_CHECK(tIntent.nReleased == CommandBit(kCmdSkill7));
    PAD_CHECK(tIntent.nDown == 0u);

    // Start on base layer, then press LT while A stays held: kCmdInteract stays down.
    tRaw.nButtons = ButtonBit(kPadA);
    tIntent = StepRaw(pLogic, tRaw, tSettings, kContextGame, 80);
    PAD_CHECK(tIntent.nPressed == CommandBit(kCmdInteract));

    tRaw.afAxes[kAxisLeftTrigger] = 1.0f;
    tIntent = StepRaw(pLogic, tRaw, tSettings, kContextGame, 96);
    PAD_CHECK(IsDown(tIntent, kCmdInteract) && !IsDown(tIntent, kCmdSkill7));
    PAD_CHECK(tIntent.nPressed == CommandBit(kCmdSecondBar));
    PAD_CHECK(tIntent.nReleased == 0u);

    DestroyPadLogic(pLogic);
}

void TestTwoButtonsOneCommand() {
    Settings tSettings = MakeTestSettings();
    tSettings.aaBindings[kCmdSkill1][0] = {kPadY, kLayerBase};
    tSettings.aaBindings[kCmdSkill1][1] = {kPadRB, kLayerBase};

    PadLogic* pLogic = CreatePadLogic();
    PadRaw tRaw = ConnectedRaw();

    tRaw.nButtons = ButtonBit(kPadY);
    Intent tIntent = StepRaw(pLogic, tRaw, tSettings, kContextGame, 16);
    PAD_CHECK(tIntent.nPressed == CommandBit(kCmdSkill1) && IsDown(tIntent, kCmdSkill1));

    tRaw.nButtons = ButtonBit(kPadY) | ButtonBit(kPadRB);
    tIntent = StepRaw(pLogic, tRaw, tSettings, kContextGame, 32);
    PAD_CHECK(tIntent.nPressed == 0u && tIntent.nReleased == 0u && IsDown(tIntent, kCmdSkill1));

    tRaw.nButtons = ButtonBit(kPadRB);
    tIntent = StepRaw(pLogic, tRaw, tSettings, kContextGame, 48);
    PAD_CHECK(tIntent.nPressed == 0u && tIntent.nReleased == 0u && IsDown(tIntent, kCmdSkill1));

    tRaw.nButtons = 0u;
    tIntent = StepRaw(pLogic, tRaw, tSettings, kContextGame, 64);
    PAD_CHECK(tIntent.nReleased == CommandBit(kCmdSkill1) && tIntent.nDown == 0u);

    DestroyPadLogic(pLogic);
}

void TestPressedOtherUsesOtherContextLayers() {
    const Settings tSettings = MakeTestSettings();
    PadLogic* pLogic = CreatePadLogic();

    // In menu context, holding LT + pressing A fires menu select and game's second-layer Skill7.
    PadRaw tRaw = ConnectedRaw();
    tRaw.afAxes[kAxisLeftTrigger] = 1.0f;
    Intent tIntent = StepRaw(pLogic, tRaw, tSettings, kContextMenu, 16);
    PAD_CHECK(tIntent.nPressed == 0u);
    PAD_CHECK(tIntent.nPressedOther == CommandBit(kCmdSecondBar));

    tRaw.nButtons = ButtonBit(kPadA);
    tIntent = StepRaw(pLogic, tRaw, tSettings, kContextMenu, 32);
    PAD_CHECK(tIntent.nPressed == CommandBit(kCmdMenuSelect));
    PAD_CHECK(tIntent.nPressedOther == CommandBit(kCmdSkill7));

    // Holding A does not repeat nPressedOther.
    tIntent = StepRaw(pLogic, tRaw, tSettings, kContextMenu, 48);
    PAD_CHECK(tIntent.nPressedOther == 0u);

    // RT is unbound in menus, but reports kCmdSkill6 in nPressedOther.
    tRaw = ConnectedRaw();
    tRaw.afAxes[kAxisRightTrigger] = 1.0f;
    tIntent = StepRaw(pLogic, tRaw, tSettings, kContextMenu, 64);
    PAD_CHECK(tIntent.nPressed == 0u);
    PAD_CHECK(tIntent.nPressedOther == CommandBit(kCmdSkill6));

    // In game context, pressing A reports kCmdMenuSelect in nPressedOther.
    tRaw = ConnectedRaw();
    StepRaw(pLogic, tRaw, tSettings, kContextGame, 80);
    tRaw.nButtons = ButtonBit(kPadA);
    tIntent = StepRaw(pLogic, tRaw, tSettings, kContextGame, 96);
    PAD_CHECK(tIntent.nPressed == CommandBit(kCmdInteract));
    PAD_CHECK(tIntent.nPressedOther == CommandBit(kCmdMenuSelect));

    DestroyPadLogic(pLogic);
}

void TestLayerHeldAcrossContextChange() {
    const Settings tSettings = MakeTestSettings();
    PadLogic* pLogic = CreatePadLogic();

    // LT opens a menu and stays down: it gives no command there, but the game's layers still count it.
    PadRaw tRaw = ConnectedRaw();
    tRaw.afAxes[kAxisLeftTrigger] = 1.0f;
    StepRaw(pLogic, tRaw, tSettings, kContextGame, 16);
    Intent tIntent = StepRaw(pLogic, tRaw, tSettings, kContextMenu, 32);
    PAD_CHECK(tIntent.nReleased == CommandBit(kCmdSecondBar) && tIntent.nPressedOther == 0u);
    tRaw.nButtons = ButtonBit(kPadX);
    tIntent = StepRaw(pLogic, tRaw, tSettings, kContextMenu, 48);
    PAD_CHECK(tIntent.nPressed == CommandBit(kCmdMenuUse));
    PAD_CHECK(tIntent.nPressedOther == CommandBit(kCmdSkill8));

    // Once it is up the base layer counts again.
    tRaw = ConnectedRaw();
    StepRaw(pLogic, tRaw, tSettings, kContextMenu, 64);
    tRaw.nButtons = ButtonBit(kPadX);
    tIntent = StepRaw(pLogic, tRaw, tSettings, kContextMenu, 80);
    PAD_CHECK(tIntent.nPressedOther == CommandBit(kCmdSkill2));

    DestroyPadLogic(pLogic);
}

void TestLayerButtonBoundOnOtherLayer() {
    Settings tSettings = MakeTestSettings();
    tSettings.aaBindings[kCmdSkill13][0] = {kPadLT, kLayerLabels};
    tSettings.aaBindings[kCmdSkill14][0] = {kPadLB, kLayerSecond};
    PadLogic* pLogic = CreatePadLogic();

    PadRaw tRaw = ConnectedRaw();
    tRaw.nButtons = ButtonBit(kPadLB);
    StepRaw(pLogic, tRaw, tSettings, kContextGame, 16);
    tRaw.afAxes[kAxisLeftTrigger] = 1.0f;
    Intent tIntent = StepRaw(pLogic, tRaw, tSettings, kContextGame, 32);
    PAD_CHECK(tIntent.nPressed == CommandBit(kCmdSkill13));

    tRaw = ConnectedRaw();
    StepRaw(pLogic, tRaw, tSettings, kContextGame, 48);
    tRaw.afAxes[kAxisLeftTrigger] = 1.0f;
    tIntent = StepRaw(pLogic, tRaw, tSettings, kContextGame, 64);
    PAD_CHECK(tIntent.nPressed == CommandBit(kCmdSecondBar));
    tRaw.nButtons = ButtonBit(kPadLB);
    tIntent = StepRaw(pLogic, tRaw, tSettings, kContextGame, 80);
    PAD_CHECK(tIntent.nPressed == CommandBit(kCmdSkill14));

    DestroyPadLogic(pLogic);
}

void TestSwapSticksMoveAndAimOnly() {
    Settings tSettings = MakeTestSettings();
    tSettings.bSwapSticks = true;
    PadLogic* pLogic = CreatePadLogic();

    PadRaw tRaw = ConnectedRaw();
    tRaw.afAxes[kAxisLeftX] = 1.0f;
    tRaw.afAxes[kAxisRightY] = -1.0f;
    Intent tIntent = StepRaw(pLogic, tRaw, tSettings, kContextMenu, 16);
    PAD_CHECK(tIntent.fMoveX == 0.0f && Near(tIntent.fMoveY, -1.0f));
    PAD_CHECK(Near(tIntent.fAimX, 1.0f) && tIntent.fAimY == 0.0f);
    // Physical left stick right still triggers kPadLeftStickRight -> kCmdMenuRight.
    PAD_CHECK(tIntent.nPressed == CommandBit(kCmdMenuRight));

    DestroyPadLogic(pLogic);
}

void TestResetPadLogic() {
    const Settings tSettings = MakeTestSettings();
    PadLogic* pLogic = CreatePadLogic();

    PadRaw tRaw = ConnectedRaw();
    tRaw.nButtons = ButtonBit(kPadA);
    Intent tIntent = StepRaw(pLogic, tRaw, tSettings, kContextGame, 16);
    PAD_CHECK(IsDown(tIntent, kCmdInteract));

    ResetPadLogic(pLogic);
    tIntent = StepRaw(pLogic, tRaw, tSettings, kContextGame, 32);
    PAD_CHECK(tIntent.nReleased == CommandBit(kCmdInteract));
    PAD_CHECK(tIntent.nDown == 0u && tIntent.nPressed == 0u);

    tIntent = StepRaw(pLogic, tRaw, tSettings, kContextGame, 48);
    PAD_CHECK(tIntent.nDown == 0u && tIntent.nPressed == 0u && tIntent.nReleased == 0u);

    tRaw.nButtons = 0u;
    StepRaw(pLogic, tRaw, tSettings, kContextGame, 64);
    tRaw.nButtons = ButtonBit(kPadA);
    tIntent = StepRaw(pLogic, tRaw, tSettings, kContextGame, 80);
    PAD_CHECK(tIntent.nPressed == CommandBit(kCmdInteract) && IsDown(tIntent, kCmdInteract));

    DestroyPadLogic(pLogic);
}

void TestStepCapture() {
    Settings tSettings = MakeTestSettings();
    PadState tState = {};
    Binding tOut = {};

    // Disconnect cancels capture.
    CaptureState tCap = {};
    PAD_CHECK(StepCapture(&tCap, tState, tSettings, kContextGame, &tOut) == kCaptureCancelled);

    // Must see all buttons up before arming.
    tCap = {};
    tState.bConnected = true;
    tState.nButtons = ButtonBit(kPadA);
    PAD_CHECK(StepCapture(&tCap, tState, tSettings, kContextGame, &tOut) == kCaptureWaiting);
    PAD_CHECK(!tCap.bArmed);

    tState.nButtons = 0u;
    PAD_CHECK(StepCapture(&tCap, tState, tSettings, kContextGame, &tOut) == kCaptureWaiting);
    PAD_CHECK(tCap.bArmed);

    // Plain button captures immediately on base layer.
    tState.nButtons = ButtonBit(kPadX);
    PAD_CHECK(StepCapture(&tCap, tState, tSettings, kContextGame, &tOut) == kCaptureDone);
    PAD_CHECK(SameBinding(tOut, {kPadX, kLayerBase}));

    // Layer button held + another button captures on that layer (second wins over labels).
    tCap = {};
    tState.nButtons = 0u;
    PAD_CHECK(StepCapture(&tCap, tState, tSettings, kContextGame, &tOut) == kCaptureWaiting);
    tState.nButtons = ButtonBit(kPadLT);
    PAD_CHECK(StepCapture(&tCap, tState, tSettings, kContextGame, &tOut) == kCaptureWaiting);
    tState.nButtons = ButtonBit(kPadLT) | ButtonBit(kPadLB) | ButtonBit(kPadA);
    PAD_CHECK(StepCapture(&tCap, tState, tSettings, kContextGame, &tOut) == kCaptureDone);
    PAD_CHECK(SameBinding(tOut, {kPadA, kLayerSecond}));

    // Labels layer button + another button captures on kLayerLabels.
    tCap = {};
    tState.nButtons = 0u;
    StepCapture(&tCap, tState, tSettings, kContextGame, &tOut);
    tState.nButtons = ButtonBit(kPadLB);
    PAD_CHECK(StepCapture(&tCap, tState, tSettings, kContextGame, &tOut) == kCaptureWaiting);
    tState.nButtons = ButtonBit(kPadLB) | ButtonBit(kPadLeft);
    PAD_CHECK(StepCapture(&tCap, tState, tSettings, kContextGame, &tOut) == kCaptureDone);
    PAD_CHECK(SameBinding(tOut, {kPadLeft, kLayerLabels}));

    // Layer button pressed and released alone captures itself on base layer.
    tCap = {};
    tState.nButtons = 0u;
    StepCapture(&tCap, tState, tSettings, kContextGame, &tOut);
    tState.nButtons = ButtonBit(kPadLT);
    PAD_CHECK(StepCapture(&tCap, tState, tSettings, kContextGame, &tOut) == kCaptureWaiting);
    tState.nButtons = 0u;
    PAD_CHECK(StepCapture(&tCap, tState, tSettings, kContextGame, &tOut) == kCaptureDone);
    PAD_CHECK(SameBinding(tOut, {kPadLT, kLayerBase}));

    // Menu context has no layers: LB captures immediately on press.
    tCap = {};
    tState.nButtons = 0u;
    StepCapture(&tCap, tState, tSettings, kContextMenu, &tOut);
    tState.nButtons = ButtonBit(kPadLB);
    PAD_CHECK(StepCapture(&tCap, tState, tSettings, kContextMenu, &tOut) == kCaptureDone);
    PAD_CHECK(SameBinding(tOut, {kPadLB, kLayerBase}));

    // Layer buttons follow tSettings, not hard-coded LT/LB.
    tSettings.aaBindings[kCmdSecondBar][0] = {kPadRB, kLayerBase};
    tCap = {};
    tState.nButtons = 0u;
    StepCapture(&tCap, tState, tSettings, kContextGame, &tOut);
    tState.nButtons = ButtonBit(kPadRB);
    PAD_CHECK(StepCapture(&tCap, tState, tSettings, kContextGame, &tOut) == kCaptureWaiting);
    tState.nButtons = ButtonBit(kPadRB) | ButtonBit(kPadA);
    PAD_CHECK(StepCapture(&tCap, tState, tSettings, kContextGame, &tOut) == kCaptureDone);
    PAD_CHECK(SameBinding(tOut, {kPadA, kLayerSecond}));
}

// A push counts by its length, so a diagonal presses at any point the ini allows.
void TestStickPressByLength() {
    Settings tSettings = MakeTestSettings();
    tSettings.fStickPress = 1.0f;
    PadRaw tRaw = ConnectedRaw();
    PadState tState = {};
    tRaw.afAxes[kAxisLeftX] = 1.0f;
    tRaw.afAxes[kAxisLeftY] = 1.0f;
    NormalizePad(tRaw, tSettings, &tState);
    PAD_CHECK(tState.nButtons == ButtonBit(kPadLeftStickRight));
    tRaw.afAxes[kAxisLeftX] = -0.7f;
    tRaw.afAxes[kAxisLeftY] = -0.75f;
    NormalizePad(tRaw, tSettings, &tState);
    PAD_CHECK(tState.nButtons == ButtonBit(kPadLeftStickUp));
    int nMissed = 0;
    for (int nDegrees = 0; nDegrees < 360; ++nDegrees) {
        const float fAngle = nDegrees * 3.14159265f / 180.0f;
        tRaw.afAxes[kAxisLeftX] = std::cos(fAngle);
        tRaw.afAxes[kAxisLeftY] = std::sin(fAngle);
        NormalizePad(tRaw, tSettings, &tState);
        nMissed += tState.nButtons == 0u;
    }
    PAD_CHECK(nMissed == 0);
}

// The buttons of tRaw after those of the call before.
uint32_t Again(const PadRaw& tRaw, const Settings& tSettings, PadState* pState) {
    NormalizePad(tRaw, tSettings, pState, pState->nButtons);
    return pState->nButtons;
}

void TestThresholdHysteresis() {
    const Settings tSettings = MakeTestSettings();  // presses at 0.5, so lets go below 0.4
    PadState tStick = {}, tTrigger = {};
    PadRaw tRaw = ConnectedRaw();
    const auto Pull = [&](float fValue) {
        tRaw = ConnectedRaw();
        tRaw.afAxes[kAxisRightTrigger] = fValue;
        return Again(tRaw, tSettings, &tTrigger) == ButtonBit(kPadRT);
    };
    const auto Tilt = [&](float fValue) {  // fValue past the dead zone
        tRaw = ConnectedRaw();
        tRaw.afAxes[kAxisLeftX] = 0.2f + 0.8f * fValue;
        return Again(tRaw, tSettings, &tStick) == ButtonBit(kPadLeftStickRight);
    };
    for (int i = 0; i < 2; ++i) {
        const bool bStick = i != 0;
        const auto Is = [&](float fValue) { return bStick ? Tilt(fValue) : Pull(fValue); };
        PAD_CHECK(!Is(0.48f));
        PAD_CHECK(Is(0.52f));
        PAD_CHECK(Is(0.48f) && Is(0.52f) && Is(0.45f) && Is(0.51f));  // trembling
        PAD_CHECK(Is(0.47f) && Is(0.44f) && Is(0.41f));               // let go slowly
        PAD_CHECK(!Is(0.39f));
        PAD_CHECK(!Is(0.41f) && !Is(0.48f));  // and once up, the press point counts again
        PAD_CHECK(Is(0.52f));
        PAD_CHECK(!Is(0.0f));
    }
}

// Selling cannot be undone, so one pull of the trigger is one command and no other context's pull counts.
void TestSellDropOncePerPull() {
    Settings tSettings;
    DefaultSettings(&tSettings);
    const uint64_t nSellDrop = CommandBit(kCmdMenuSellDrop), nSkill6 = CommandBit(kCmdSkill6);
    PadLogic* pLogic = CreatePadLogic();
    PadState tState = {};
    uint64_t nNow = 1000;
    float fLeft = 0.0f;
    const auto Pull = [&](float fRight, Context eContext) {
        PadRaw tRaw = ConnectedRaw();
        tRaw.afAxes[kAxisLeftTrigger] = fLeft;
        tRaw.afAxes[kAxisRightTrigger] = fRight;
        Again(tRaw, tSettings, &tState);
        Intent tIntent = {};
        StepPadLogic(pLogic, tState, tSettings, eContext, nNow += 16, &tIntent);
        return tIntent;
    };

    PAD_CHECK(Pull(0.3f, kContextMenu).nPressed == 0u);
    Intent tIntent = Pull(1.0f, kContextMenu);
    PAD_CHECK(tIntent.nPressed == nSellDrop && tIntent.nDown == nSellDrop);
    int nAgain = 0;
    for (int i = 0; i < 300; ++i) {  // well past the menus' repeat delay
        nAgain += Pull(1.0f, kContextMenu).nPressed != 0u;
    }
    PAD_CHECK(nAgain == 0);
    PAD_CHECK(Pull(0.0f, kContextMenu).nReleased == nSellDrop);

    PAD_CHECK(Pull(0.52f, kContextMenu).nPressed == nSellDrop);
    for (int i = 0; i < 40; ++i) {  // trembling around the press point
        tIntent = Pull(i & 1 ? 0.52f : 0.45f, kContextMenu);
        PAD_CHECK(tIntent.nPressed == 0u && tIntent.nReleased == 0u && tIntent.nDown == nSellDrop);
    }
    PAD_CHECK(Pull(0.39f, kContextMenu).nReleased == nSellDrop);
    PAD_CHECK(Pull(0.48f, kContextMenu).nPressed == 0u);
    PAD_CHECK(Pull(0.52f, kContextMenu).nPressed == nSellDrop);
    Pull(0.0f, kContextMenu);

    // Held while a panel opens, then while it closes.
    const auto Cross = [&](Context eFrom, uint64_t nFrom, Context eTo, uint64_t nTo) {
        Pull(0.0f, eFrom);
        PAD_CHECK(Pull(1.0f, eFrom).nPressed == nFrom);
        tIntent = Pull(1.0f, eTo);
        PAD_CHECK(tIntent.nReleased == nFrom && tIntent.nCancelled == nFrom);
        PAD_CHECK(tIntent.nPressed == 0u && tIntent.nDown == 0u && tIntent.nPressedOther == 0u);
        for (int i = 0; i < 40; ++i) {
            tIntent = Pull(i & 1 ? 0.45f : 1.0f, eTo);
            PAD_CHECK(tIntent.nPressed == 0u && tIntent.nDown == 0u && tIntent.nPressedOther == 0u);
        }
        tIntent = Pull(0.0f, eTo);
        PAD_CHECK(tIntent.nPressed == 0u && tIntent.nReleased == 0u);
        PAD_CHECK(Pull(1.0f, eTo).nPressed == nTo);
        Pull(0.0f, eTo);
    };
    Cross(kContextGame, nSkill6, kContextMenu, nSellDrop);
    Cross(kContextMenu, nSellDrop, kContextGame, nSkill6);

    // Menus have no layers.
    Pull(0.0f, kContextMenu);
    fLeft = 1.0f;
    Pull(0.0f, kContextMenu);
    PAD_CHECK(Pull(1.0f, kContextMenu).nPressed == nSellDrop);

    DestroyPadLogic(pLogic);
}

void TestHeldDirectionResistsWobble() {
    const Settings tSettings = MakeTestSettings();
    PadRaw tRaw = ConnectedRaw();
    PadState tState = {};
    const auto At = [&](float fDegrees) {  // from right, down positive
        const float fAngle = fDegrees * 3.14159265f / 180.0f;
        tRaw.afAxes[kAxisLeftX] = std::cos(fAngle);
        tRaw.afAxes[kAxisLeftY] = std::sin(fAngle);
        return Again(tRaw, tSettings, &tState);
    };
    const uint32_t nDown = ButtonBit(kPadLeftStickDown), nRight = ButtonBit(kPadLeftStickRight);
    PAD_CHECK(At(90.0f) == nDown);
    PAD_CHECK(At(47.0f) == nDown && At(43.0f) == nDown && At(46.0f) == nDown && At(42.0f) == nDown);
    PAD_CHECK(At(25.0f) == nRight);  // a clear turn
    PAD_CHECK(At(43.0f) == nRight && At(47.0f) == nRight && At(44.0f) == nRight && At(48.0f) == nRight);
    PAD_CHECK(At(65.0f) == nDown);
    PAD_CHECK(At(270.0f) == ButtonBit(kPadLeftStickUp));
}

void TestLowestPointsAtRest() {
    Settings tSettings = MakeTestSettings();
    tSettings.fStickPress = 0.01f;
    tSettings.fTriggerPoint = 0.01f;
    PadRaw tRaw = ConnectedRaw();
    const float afDeadZones[] = {0.0f, 0.9f};
    for (const float fDeadZone : afDeadZones) {
        tSettings.fLeftDeadZone = fDeadZone;
        tSettings.fRightDeadZone = fDeadZone;
        tRaw.afAxes[kAxisLeftX] = fDeadZone;  // at the edge of the dead zone
        tRaw.afAxes[kAxisRightY] = -fDeadZone;
        PadState tState = {};
        tState.nButtons = ~0u;  // as if all had been down
        PAD_CHECK(Again(tRaw, tSettings, &tState) == 0u);
    }
}

Intent LabelIntent(uint64_t nPressed, uint64_t nDown, uint64_t nReleased, Context eContext = kContextGame) {
    Intent tIntent = {};
    tIntent.eContext = eContext;
    tIntent.nPressed = nPressed;
    tIntent.nDown = nDown;
    tIntent.nReleased = nReleased;
    return tIntent;
}

void TestLabelButtonFlips() {
    constexpr uint64_t kLabels = CommandBit(kCmdItemLabels), kMerc = CommandBit(kCmdMercBelt1);
    D2Client::Input::LabelButton tButton;
    const auto Press = [&] { PAD_CHECK(!tButton.Step(LabelIntent(kLabels, kLabels, 0))); };
    Press();
    PAD_CHECK(!tButton.Step(LabelIntent(0, kLabels, 0)));
    PAD_CHECK(tButton.Step(LabelIntent(0, 0, kLabels)));
    PAD_CHECK(!tButton.Step(LabelIntent(0, 0, 0)));

    // With a belt button: the mercenary's potion, no flip. The next press flips again.
    Press();
    PAD_CHECK(!tButton.Step(LabelIntent(kMerc, kLabels | kMerc, 0)));
    PAD_CHECK(!tButton.Step(LabelIntent(0, 0, kLabels | kMerc)));
    Press();
    PAD_CHECK(!tButton.Step(LabelIntent(kMerc, kMerc, kLabels)));
    Press();
    PAD_CHECK(tButton.Step(LabelIntent(0, 0, kLabels)));

    // With any other button, whether it does something in that layer or not.
    for (const Command eOther : {kCmdSkill13, kCmdSkill2, kCmdSwapWeapons, kCmdMap, kCmdSecondBar, kCmdInteract}) {
        Press();
        PAD_CHECK(!tButton.Step(LabelIntent(CommandBit(eOther), kLabels | CommandBit(eOther), 0)));
        PAD_CHECK(!tButton.Step(LabelIntent(0, 0, kLabels | CommandBit(eOther))));
    }

    // Taken away by a panel, or cancelled.
    Press();
    PAD_CHECK(!tButton.Step(LabelIntent(0, 0, kLabels, kContextMenu)));
    Press();
    Intent tCancelled = LabelIntent(0, 0, kLabels);
    tCancelled.nCancelled = kLabels;
    PAD_CHECK(!tButton.Step(tCancelled));

    // Let go and pressed again within one step: one flip, and another on the next release.
    Press();
    PAD_CHECK(tButton.Step(LabelIntent(kLabels, kLabels, kLabels)));
    PAD_CHECK(tButton.Step(LabelIntent(0, 0, kLabels)));
}

void TestLabelKeyFlips() {
    D2Client::Input::LabelKey tKey;
    PAD_CHECK(!tKey.Step(true));
    tKey.Down();
    PAD_CHECK(!tKey.Step(true));
    tKey.Up();
    PAD_CHECK(tKey.Step(true));
    PAD_CHECK(!tKey.Step(true));

    // Down and up between two frames.
    tKey.Down();
    tKey.Up();
    PAD_CHECK(tKey.Step(true));

    // Alt+Tab: the release comes with the loss of the focus.
    tKey.Down();
    PAD_CHECK(!tKey.Step(true));
    tKey.Up();
    PAD_CHECK(!tKey.Step(false));
    PAD_CHECK(!tKey.Step(true));

    // Let go while another window has the focus.
    tKey.Down();
    PAD_CHECK(!tKey.Step(false));
    tKey.Up();
    PAD_CHECK(!tKey.Step(true));
}

void TestMenuSecondLayer() {
    Settings tSettings;
    DefaultSettings(&tSettings);
    // Ensure LT is bound to MenuSecond even before DefaultSettings adds it, so this test specifically tests PadLogic.
    tSettings.aaBindings[kCmdMenuSecond][0] = {kPadLT, kLayerBase};

    struct Pair {
        PadButton eButton;
        Command eCommand;
    };
    static constexpr Pair kSecondPairs[] = {
        {kPadLB, kCmdMenuPrevTab},
        {kPadRB, kCmdMenuNextTab},
        {kPadX, kCmdMenuUse},
        {kPadY, kCmdMenuShift},
    };
    const uint64_t nSecond = CommandBit(kCmdMenuSecond);

    for (const Pair& tPair : kSecondPairs) {
        const uint32_t nBtn = ButtonBit(tPair.eButton);
        const uint64_t nCmd = CommandBit(tPair.eCommand);
        PadLogic* pLogic = CreatePadLogic();
        uint64_t nNow = 1000;
        const auto Step = [&](bool bLT, uint32_t nButtons, Context eContext = kContextMenu) {
            PadRaw tRaw = ConnectedRaw();
            tRaw.afAxes[kAxisLeftTrigger] = bLT ? 1.0f : 0.0f;
            tRaw.nButtons = nButtons;
            return StepRaw(pLogic, tRaw, tSettings, eContext, nNow += 16, true);
        };

        // 1. LT down -> B down -> B up -> LT up.
        Intent t = Step(true, 0);
        PAD_CHECK(t.nPressed == nSecond && t.nDown == nSecond && t.nSecondPressed == 0u && t.nSecondDown == 0u);
        t = Step(true, nBtn);
        PAD_CHECK(t.nPressed == 0u && t.nDown == nSecond && t.nSecondPressed == nCmd && t.nSecondDown == nCmd);
        t = Step(true, nBtn);
        PAD_CHECK(t.nPressed == 0u && t.nSecondPressed == 0u && t.nDown == nSecond && t.nSecondDown == nCmd);
        t = Step(true, 0);
        PAD_CHECK(t.nReleased == 0u && t.nSecondReleased == nCmd && t.nDown == nSecond && t.nSecondDown == 0u);
        t = Step(false, 0);
        PAD_CHECK(t.nReleased == nSecond && t.nSecondReleased == 0u && t.nDown == 0u && t.nSecondDown == 0u);

        // 2. LT down -> B down -> LT up -> B up: letting go of LT first must not fire B's first meaning.
        Step(true, 0);
        t = Step(true, nBtn);
        PAD_CHECK(t.nPressed == 0u && t.nSecondPressed == nCmd);
        t = Step(false, nBtn);
        PAD_CHECK(t.nPressed == 0u && t.nDown == 0u && t.nReleased == nSecond);
        PAD_CHECK(t.nSecondPressed == 0u && t.nSecondDown == nCmd && t.nSecondReleased == 0u);
        t = Step(false, nBtn);
        PAD_CHECK(t.nPressed == 0u && t.nDown == 0u && t.nSecondDown == nCmd);
        t = Step(false, 0);
        PAD_CHECK(t.nPressed == 0u && t.nReleased == 0u && t.nSecondReleased == nCmd && t.nSecondDown == 0u);
        // Pressing B alone afterwards gives its first meaning again.
        t = Step(false, nBtn);
        PAD_CHECK(t.nPressed == nCmd && t.nDown == nCmd && t.nSecondPressed == 0u && t.nSecondDown == 0u);
        Step(false, 0);

        // 3. LT and B down in the same step -> LT up -> B up.
        t = Step(true, nBtn);
        PAD_CHECK(t.nPressed == nSecond && t.nDown == nSecond && t.nSecondPressed == nCmd && t.nSecondDown == nCmd);
        t = Step(false, nBtn);
        PAD_CHECK(t.nPressed == 0u && t.nReleased == nSecond && t.nSecondDown == nCmd);
        t = Step(false, 0);
        PAD_CHECK(t.nPressed == 0u && t.nReleased == 0u && t.nSecondReleased == nCmd);

        // 4. LT and B down in the same step -> LT and B up in the same step.
        t = Step(true, nBtn);
        PAD_CHECK(t.nPressed == nSecond && t.nSecondPressed == nCmd);
        t = Step(false, 0);
        PAD_CHECK(t.nPressed == 0u && t.nReleased == nSecond && t.nSecondReleased == nCmd);

        // 5. B down first -> LT down -> B up -> LT up: first meaning stays, second does not fire.
        t = Step(false, nBtn);
        PAD_CHECK(t.nPressed == nCmd && t.nSecondPressed == 0u);
        t = Step(true, nBtn);
        PAD_CHECK(t.nPressed == nSecond && t.nDown == (nCmd | nSecond) && t.nSecondPressed == 0u && t.nSecondDown == 0u);
        t = Step(true, 0);
        PAD_CHECK(t.nReleased == nCmd && t.nDown == nSecond && t.nSecondPressed == 0u && t.nSecondReleased == 0u);
        // Pressing B again while LT is still held gives its second meaning.
        t = Step(true, nBtn);
        PAD_CHECK(t.nPressed == 0u && t.nSecondPressed == nCmd);
        Step(false, 0);

        // 6. B down first -> LT down -> LT up -> B up.
        Step(false, nBtn);
        Step(true, nBtn);
        t = Step(false, nBtn);
        PAD_CHECK(t.nReleased == nSecond && t.nDown == nCmd && t.nSecondDown == 0u);
        t = Step(false, 0);
        PAD_CHECK(t.nReleased == nCmd && t.nSecondReleased == 0u);

        // 7. Context change and reset release held second-layer commands cleanly.
        Step(true, nBtn);
        t = Step(true, nBtn, kContextGame);
        PAD_CHECK(t.nReleased == nSecond && t.nSecondReleased == nCmd && t.nSecondDown == 0u);
        Step(false, 0, kContextMenu);
        Step(true, nBtn);
        ResetPadLogic(pLogic);
        t = Step(true, nBtn);
        PAD_CHECK(t.nReleased == nSecond && t.nSecondReleased == nCmd && t.nSecondDown == 0u && t.nPressed == 0u && t.nSecondPressed == 0u);
        Step(false, 0);

        DestroyPadLogic(pLogic);
    }

    // Other menu buttons are unchanged while LT is held.
    {
        PadLogic* pLogic = CreatePadLogic();
        uint64_t nNow = 2000;
        PadRaw tRaw = ConnectedRaw();
        tRaw.afAxes[kAxisLeftTrigger] = 1.0f;
        StepRaw(pLogic, tRaw, tSettings, kContextMenu, nNow += 16, true);
        tRaw.nButtons = ButtonBit(kPadA) | ButtonBit(kPadB) | ButtonBit(kPadUp);
        tRaw.afAxes[kAxisRightTrigger] = 1.0f;
        Intent t = StepRaw(pLogic, tRaw, tSettings, kContextMenu, nNow += 16, true);
        const uint64_t nOther = CommandBit(kCmdMenuSelect) | CommandBit(kCmdMenuBack) | CommandBit(kCmdMenuUp) | CommandBit(kCmdMenuSellDrop);
        PAD_CHECK(t.nPressed == nOther && t.nSecondPressed == 0u && t.nSecondDown == 0u);
        DestroyPadLogic(pLogic);
    }

    // Follows tSettings: unbound MenuSecond disables the layer; remapped MenuSecond uses the new button.
    {
        Settings tUnbound = tSettings;
        tUnbound.aaBindings[kCmdMenuSecond][0] = {};
        PadLogic* pLogic = CreatePadLogic();
        PadRaw tRaw = ConnectedRaw();
        tRaw.afAxes[kAxisLeftTrigger] = 1.0f;
        StepRaw(pLogic, tRaw, tUnbound, kContextMenu, 3016, true);
        tRaw.nButtons = ButtonBit(kPadY);
        Intent t = StepRaw(pLogic, tRaw, tUnbound, kContextMenu, 3032, true);
        PAD_CHECK(t.nPressed == CommandBit(kCmdMenuShift) && t.nSecondPressed == 0u);
        DestroyPadLogic(pLogic);

        Settings tRemapped = tSettings;
        tRemapped.aaBindings[kCmdMenuSecond][0] = {kPadPaddle1, kLayerBase};
        pLogic = CreatePadLogic();
        tRaw = ConnectedRaw();
        tRaw.nButtons = ButtonBit(kPadPaddle1);
        StepRaw(pLogic, tRaw, tRemapped, kContextMenu, 4016, true);
        tRaw.nButtons = ButtonBit(kPadPaddle1) | ButtonBit(kPadX);
        t = StepRaw(pLogic, tRaw, tRemapped, kContextMenu, 4032, true);
        PAD_CHECK(t.nPressed == 0u && t.nSecondPressed == CommandBit(kCmdMenuUse));
        DestroyPadLogic(pLogic);
    }

    // Where nothing has a second meaning, LT held takes nothing away.
    for (const Pair& tPair : kSecondPairs) {
        PadLogic* pLogic = CreatePadLogic();
        PadRaw tRaw = ConnectedRaw();
        tRaw.afAxes[kAxisLeftTrigger] = 1.0f;
        StepRaw(pLogic, tRaw, tSettings, kContextMenu, 5016);
        tRaw.nButtons = ButtonBit(tPair.eButton);
        Intent t = StepRaw(pLogic, tRaw, tSettings, kContextMenu, 5032);
        PAD_CHECK(t.nPressed == CommandBit(tPair.eCommand) && t.nDown == (nSecond | CommandBit(tPair.eCommand)) && t.nSecondPressed == 0u);
        // Nor does a button that is down get another meaning when the stash opens or closes.
        t = StepRaw(pLogic, tRaw, tSettings, kContextMenu, 5048, true);
        PAD_CHECK(t.nPressed == 0u && t.nReleased == 0u && t.nSecondPressed == 0u && t.nSecondDown == 0u);
        tRaw.nButtons = 0;
        StepRaw(pLogic, tRaw, tSettings, kContextMenu, 5064, true);
        tRaw.nButtons = ButtonBit(tPair.eButton);
        t = StepRaw(pLogic, tRaw, tSettings, kContextMenu, 5080, true);
        PAD_CHECK(t.nPressed == 0u && t.nSecondPressed == CommandBit(tPair.eCommand));
        t = StepRaw(pLogic, tRaw, tSettings, kContextMenu, 5096);
        PAD_CHECK(t.nPressed == 0u && t.nSecondReleased == 0u && t.nSecondDown == CommandBit(tPair.eCommand));
        DestroyPadLogic(pLogic);
    }
}

// A LabelSteps with its settings; Press and Hold are one frame, 20 ms after the last.
struct LabelBench {
    D2Client::Input::LabelSteps tSteps;
    D2Client::Input::LabelSteps::Input tInput = {false, false, true, true, true, 1000};
    bool bShown = true;

    LabelsState Frame(bool bPress = false, uint64_t nLaterMs = 20) {
        tInput.bPress = bPress;
        tInput.nNowMs += nLaterMs;
        return tSteps.Step(tInput, &bShown);
    }
    LabelsState Press() { return Frame(true); }
    // Down for nMs, then let go; what is shown after it.
    LabelsState Hold(uint64_t nMs) {
        tInput.bHeld = true;
        Frame();
        Frame(false, nMs);
        tInput.bHeld = false;
        return Frame(true, 0);
    }
};

void TestLabelStepsFiltered() {
    LabelBench t;
    PAD_CHECK(t.Frame() == kLabelsFiltered && t.bShown);
    PAD_CHECK(t.Press() == kLabelsAll && t.bShown);  // never saved
    PAD_CHECK(t.Frame(false, 9900) == kLabelsAll);
    PAD_CHECK(t.Frame(false, 99) == kLabelsAll);
    PAD_CHECK(t.Frame(false, 1) == kLabelsFiltered && t.bShown);
    PAD_CHECK(t.Frame(false, 60000) == kLabelsFiltered);

    PAD_CHECK(t.Press() == kLabelsAll);
    PAD_CHECK(t.Press() == kLabelsOff && !t.bShown);
    PAD_CHECK(t.Frame(false, 60000) == kLabelsOff);
    PAD_CHECK(t.Press() == kLabelsFiltered && t.bShown);
    PAD_CHECK(t.Press() == kLabelsAll);
    // Each All has its own 10 seconds.
    PAD_CHECK(t.Frame(false, 9999) == kLabelsAll && t.Frame(false, 1) == kLabelsFiltered);
}

void TestLabelStepsEndOfAll() {
    // The end of the game and death.
    LabelBench t;
    PAD_CHECK(t.Press() == kLabelsAll);
    t.tInput.bAlive = false;
    PAD_CHECK(t.Frame() == kLabelsFiltered);
    PAD_CHECK(t.Press() == kLabelsFiltered && t.bShown);
    t.tInput.bAlive = true;
    PAD_CHECK(t.Frame() == kLabelsFiltered);

    // The filter set to Off, and on again.
    PAD_CHECK(t.Press() == kLabelsAll);
    t.tInput.bFilter = false;
    PAD_CHECK(t.Frame() == kLabelsFiltered && t.bShown);
    t.tInput.bFilter = true;
    PAD_CHECK(t.Frame() == kLabelsFiltered);

    // Item names set to Hold, and back.
    PAD_CHECK(t.Press() == kLabelsAll);
    t.tInput.bAlways = false;
    PAD_CHECK(t.Frame() == kLabelsOff && t.bShown);
    PAD_CHECK(t.Hold(100) == kLabelsAll);
    t.tInput.bAlways = true;
    PAD_CHECK(t.Frame() == kLabelsFiltered && t.bShown);
}

void TestLabelStepsHoldMode() {
    LabelBench t;
    t.tInput.bAlways = false;
    PAD_CHECK(t.Frame() == kLabelsOff);
    // A long hold: the filtered names, and nothing after it.
    t.tInput.bHeld = true;
    PAD_CHECK(t.Frame() == kLabelsFiltered && t.Frame(false, 5000) == kLabelsFiltered);
    t.tInput.bHeld = false;
    PAD_CHECK(t.Press() == kLabelsOff);
    PAD_CHECK(t.Hold(D2Client::Input::kShortPressMs) == kLabelsOff);

    // A short press: all for 10 seconds, without a frame in between.
    PAD_CHECK(t.Hold(D2Client::Input::kShortPressMs - 1) == kLabelsAll);
    PAD_CHECK(t.Frame(false, 9999) == kLabelsAll && t.Frame(false, 1) == kLabelsOff);
    // Down and up between two frames.
    PAD_CHECK(t.Press() == kLabelsAll);
    // Another one ends it; a long hold does not.
    PAD_CHECK(t.Hold(1000) == kLabelsAll);
    PAD_CHECK(t.Hold(100) == kLabelsOff);
    // Over while held: filtered until it is let go.
    PAD_CHECK(t.Hold(100) == kLabelsAll);
    t.tInput.bHeld = true;
    PAD_CHECK(t.Frame(false, 9000) == kLabelsAll && t.Frame(false, 1000) == kLabelsFiltered);
    t.tInput.bHeld = false;
    PAD_CHECK(t.Press() == kLabelsOff);
    // Let go without a press, as LB used with another button is.
    t.tInput.bHeld = true;
    t.Frame();
    t.tInput.bHeld = false;
    PAD_CHECK(t.Frame() == kLabelsOff);
    PAD_CHECK(t.bShown);
}

void TestLabelStepsFilterOff() {
    LabelBench t;
    t.tInput.bFilter = false;
    PAD_CHECK(t.Frame() == kLabelsFiltered);
    PAD_CHECK(t.Press() == kLabelsOff && !t.bShown);
    PAD_CHECK(t.Press() == kLabelsFiltered && t.bShown);
    t.Press();
    t.tInput.bAlways = false;
    PAD_CHECK(t.Hold(100) == kLabelsOff && !t.bShown);
    t.tInput.bHeld = true;
    PAD_CHECK(t.Frame() == kLabelsFiltered);
    t.tInput.bHeld = false;
    // Chosen in the options again, the names come back.
    t.tInput.bAlways = true;
    PAD_CHECK(t.Frame() == kLabelsFiltered && t.bShown);
}

void TestLabelButtonWithSteps() {
    constexpr uint64_t kLabels = CommandBit(kCmdItemLabels), kMerc = CommandBit(kCmdMercBelt1);
    D2Client::Input::LabelButton tButton;
    LabelBench t;
    for (const bool bAlways : {true, false}) {
        t.tInput.bAlways = bAlways;
        const LabelsState eRest = bAlways ? kLabelsFiltered : kLabelsOff;
        const auto Step = [&](const Intent& tIntent) {
            t.tInput.bHeld = IsDown(tIntent, kCmdItemLabels);
            return t.Frame(tButton.Step(tIntent));
        };
        PAD_CHECK(Step(LabelIntent(0, 0, 0)) == eRest);
        PAD_CHECK(Step(LabelIntent(kLabels, kLabels, 0)) == kLabelsFiltered);
        PAD_CHECK(Step(LabelIntent(kMerc, kLabels | kMerc, 0)) == kLabelsFiltered);
        PAD_CHECK(Step(LabelIntent(0, 0, kLabels | kMerc)) == eRest);
        PAD_CHECK(Step(LabelIntent(kLabels, kLabels, 0)) == kLabelsFiltered);
        PAD_CHECK(Step(LabelIntent(0, 0, kLabels)) == kLabelsAll);
    }
}

}  // namespace

void TestPadLogic() {
    TestMenuSecondLayer();
    TestLabelStepsFiltered();
    TestLabelStepsEndOfAll();
    TestLabelStepsHoldMode();
    TestLabelStepsFilterOff();
    TestLabelButtonWithSteps();
    TestLabelButtonFlips();
    TestLabelKeyFlips();
    TestStickPressByLength();
    TestThresholdHysteresis();
    TestSellDropOncePerPull();
    TestHeldDirectionResistsWobble();
    TestLowestPointsAtRest();
    TestButtonBitsMask();
    TestStickDeadzoneAndRescale();
    TestTriggersAndStickDirections();
    TestNormalizeDoesNotSwapSticks();
    TestDisconnectedPadRests();
    TestGameEdgesWithTriggerAndButton();
    TestMenuCommandsOncePerPress();
    TestMenuDirectionRepeatAndLongFrame();
    TestLeftStickMenuNavigationAndRepeat();
    TestCancelledReleases();
    TestContextChangeRequiresRelease();
    TestRebindingAndSettingsApply();
    TestLayersPriorityFallbackAndMenus();
    TestCommandStaysDownAcrossLayerChanges();
    TestTwoButtonsOneCommand();
    TestPressedOtherUsesOtherContextLayers();
    TestLayerHeldAcrossContextChange();
    TestLayerButtonBoundOnOtherLayer();
    TestSwapSticksMoveAndAimOnly();
    TestResetPadLogic();
    TestStepCapture();
}
