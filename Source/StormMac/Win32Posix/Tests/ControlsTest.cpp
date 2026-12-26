// Tests of ControlsLogic.cpp: the words of the Controls screen, their places, and the first time it opens.
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "Source/StormMac/Win32Posix/Tests/PadTest.h"
#include "Source/StormMac/Win32Posix/Win32PosixControls.h"

using namespace Win32Posix::Pad;

namespace {

Settings Defaults() {
    Settings tSettings;
    DefaultSettings(&tSettings);
    return tSettings;
}

bool Same(const char* szIs, const char* szWanted) {
    if (strcmp(szIs, szWanted) != 0) {
        printf("  \"%s\", not \"%s\"\n", szIs, szWanted);
        return false;
    }
    return true;
}

bool Says(const ControlText& tText, const char* szFirst, const char* szSecond = "") {
    return Same(tText.szFirst, szFirst) && Same(tText.szSecond, szSecond);
}

bool ButtonSays(const Settings& tSettings, PadButton eButton, const char* szFirst, const char* szSecond = "") {
    ControlText tText;
    DescribeButton(tSettings, eButton, &tText);
    return Says(tText, szFirst, szSecond);
}

void TestDefaultWords() {
    const Settings tSettings = Defaults();
    PAD_CHECK(ButtonSays(tSettings, kPadA, "Talk, pick up, open", "else skill 1"));
    PAD_CHECK(ButtonSays(tSettings, kPadX, "Skill 2"));
    PAD_CHECK(ButtonSays(tSettings, kPadB, "Skill 3"));
    PAD_CHECK(ButtonSays(tSettings, kPadY, "Skill 4"));
    PAD_CHECK(ButtonSays(tSettings, kPadRB, "Skill 5"));
    PAD_CHECK(ButtonSays(tSettings, kPadRT, "Skill 6"));
    PAD_CHECK(ButtonSays(tSettings, kPadLT, "Second set (hold)", "see below"));
    PAD_CHECK(ButtonSays(tSettings, kPadLB, "Item names on / off"));
    PAD_CHECK(ButtonSays(tSettings, kPadView, "Map"));
    PAD_CHECK(ButtonSays(tSettings, kPadMenu, "Game menu"));
    ControlText tText;
    DescribeStick(tSettings, false, &tText);
    PAD_CHECK(Says(tText, "Move", "press: walk / run"));
    DescribeStick(tSettings, true, &tText);
    PAD_CHECK(Says(tText, "Aim, choose item", "press: swap weapons"));
    DescribeCross(tSettings, &tText);
    PAD_CHECK(Says(tText, "Potions 1-4", "left, up, right, down"));

    Combo aCombos[kMaxCombos];
    PAD_CHECK(ListCombos(tSettings, aCombos, kMaxCombos) == 4);
    PAD_CHECK(aCombos[0].eHolder == kPadLT && aCombos[0].bCross &&
              Same(aCombos[0].szText, "Inventory (up), character (left), skills (right), quests (down)"));
    PAD_CHECK(aCombos[1].eHolder == kPadLT && !aCombos[1].bCross && aCombos[1].nButtons == 6 && Same(aCombos[1].szText, "Skills 7-12"));
    constexpr PadButton kOrder[] = {kPadA, kPadX, kPadB, kPadY, kPadRB, kPadRT};
    for (int i = 0; i < 6; i++) {
        PAD_CHECK(aCombos[1].aButtons[i] == kOrder[i]);
    }
    PAD_CHECK(aCombos[2].eHolder == kPadLB && aCombos[2].bCross && Same(aCombos[2].szText, "Potion to mercenary"));
    PAD_CHECK(aCombos[3].eHolder == kPadLT && aCombos[3].aButtons[0] == kPadView && Same(aCombos[3].szText, "Choose skills"));
    PAD_CHECK(ListCombos(tSettings, aCombos, 2) == 2);
}

void TestChangedWords() {
    Settings tSettings = Defaults();
    tSettings.bLabelToggle = false;
    PAD_CHECK(ButtonSays(tSettings, kPadLB, "Item names (hold)"));

    SetBinding(&tSettings, kCmdSkill9, 0, {kPadY, kLayerBase});
    PAD_CHECK(ButtonSays(tSettings, kPadY, "Skill 9"));
    SetBinding(&tSettings, kCmdSkill3, 0, {});
    PAD_CHECK(ButtonSays(tSettings, kPadB, ""));
    SetBinding(&tSettings, kCmdInteract, 1, {kPadRT, kLayerBase});
    PAD_CHECK(ButtonSays(tSettings, kPadRT, "Talk, pick up, open", "else skill 1"));
    PAD_CHECK(ButtonSays(tSettings, kPadA, "Talk, pick up, open", "else skill 1"));

    SetBinding(&tSettings, kCmdToggleRun, 0, {});
    ControlText tText;
    DescribeStick(tSettings, false, &tText);
    PAD_CHECK(Says(tText, "Move"));
    tSettings.bSwapSticks = true;
    DescribeStick(tSettings, false, &tText);
    PAD_CHECK(Says(tText, "Aim, choose item"));
    tSettings.bStickPicks = false;
    DescribeStick(tSettings, false, &tText);
    PAD_CHECK(Says(tText, "Aim"));
    DescribeStick(tSettings, true, &tText);
    PAD_CHECK(Says(tText, "Move", "press: swap weapons"));

    SetBinding(&tSettings, kCmdMap, 0, {kPadUp, kLayerBase});
    DescribeCross(tSettings, &tText);
    PAD_CHECK(Says(tText, "Map (up), potion 1 (left)", "Potion 3 (right), potion 4 (down)"));
    PAD_CHECK(ButtonSays(tSettings, kPadView, ""));
    for (int i = kCmdBelt1; i <= kCmdBelt4; i++) {
        SetBinding(&tSettings, (Command)i, 0, {});
    }
    SetBinding(&tSettings, kCmdMap, 0, {});
    DescribeCross(tSettings, &tText);
    PAD_CHECK(Says(tText, ""));

    // The belt in another order still says which direction is which column.
    tSettings = Defaults();
    SetBinding(&tSettings, kCmdBelt1, 0, {kPadDown, kLayerBase});
    SetBinding(&tSettings, kCmdBelt4, 0, {kPadLeft, kLayerBase});
    DescribeCross(tSettings, &tText);
    PAD_CHECK(Says(tText, "Potions 1-4", "down, up, right, left"));

    // The longest names fit whole.
    constexpr PadButton kCross[] = {kPadLeft, kPadUp, kPadRight, kPadDown};
    for (int i = 0; i < 4; i++) {
        SetBinding(&tSettings, (Command)(kCmdMercBelt1 + i), 0, {kCross[i], kLayerBase});
    }
    DescribeCross(tSettings, &tText);
    PAD_CHECK(Says(tText, "Mercenary potion 2 (up), mercenary potion 1 (left)", "Mercenary potion 3 (right), mercenary potion 4 (down)"));
}

void TestChangedCombos() {
    Combo aCombos[kMaxCombos];
    // Skill 9 left the second set, so the numbers have a gap.
    Settings tSettings = Defaults();
    SetBinding(&tSettings, kCmdSkill9, 0, {});
    PAD_CHECK(ListCombos(tSettings, aCombos, kMaxCombos) == 4 && aCombos[1].nButtons == 5 && Same(aCombos[1].szText, "Skills 7, 8, 10, 11, 12"));

    // A paddle has no place on the drawing: it comes last, without a button to hold.
    SetBinding(&tSettings, kCmdQuests, 1, {kPadPaddle1, kLayerBase});
    PAD_CHECK(ListCombos(tSettings, aCombos, kMaxCombos) == 5 && aCombos[4].eHolder == kPadNone && aCombos[4].aButtons[0] == kPadPaddle1 &&
              Same(aCombos[4].szText, "Quests"));

    // The second set on another button.
    tSettings = Defaults();
    SetBinding(&tSettings, kCmdSecondBar, 0, {kPadL3, kLayerBase});
    ListCombos(tSettings, aCombos, kMaxCombos);
    PAD_CHECK(aCombos[0].eHolder == kPadL3 && ButtonSays(tSettings, kPadLT, ""));

    // Without a button for it, what it holds cannot be pressed: only the mercenary's potions are left.
    SetBinding(&tSettings, kCmdSecondBar, 0, {});
    PAD_CHECK(ListCombos(tSettings, aCombos, kMaxCombos) == 1 && aCombos[0].eHolder == kPadLB);
}

// About the overlay font's widths: narrow letters, wide ones, and the rest.
float RoughWidth(const char* szText, float fCap) {
    float fUnits = 0.0f;
    for (const char* p = szText; *p; p++) {
        fUnits += *p == ' ' ? 5.0f : strchr("iljt1,.()'/", *p) ? 5.0f : strchr("mwMWOCQG", *p) ? 12.0f : 9.3f;
    }
    return fUnits * fCap / 12.0f;
}

PageRect ItemRect(const PageItem& tItem) {
    if (tItem.eShape == kPageText) {
        return {tItem.fX, tItem.fY - 0.6f * tItem.fHeight, tItem.fX + tItem.fWidth, tItem.fY + 0.75f * tItem.fHeight};
    }
    const float fWidth = tItem.fWidth > 0.0f ? tItem.fWidth : tItem.fHeight;
    return {tItem.fX - 0.5f * fWidth, tItem.fY - 0.5f * tItem.fHeight, tItem.fX + 0.5f * fWidth, tItem.fY + 0.5f * tItem.fHeight};
}

bool Overlap(const PageRect& tA, const PageRect& tB) {
    constexpr float kSlack = 0.6f;
    return tA.fLeft < tB.fRight - kSlack && tA.fRight > tB.fLeft + kSlack && tA.fTop < tB.fBottom - kSlack && tA.fBottom > tB.fTop + kSlack;
}

bool HasText(const ControlsPage& tPage, const char* szText) {
    for (int i = 0; i < tPage.nItems; i++) {
        if (tPage.aItems[i].eShape == kPageText && !strcmp(tPage.aItems[i].szText, szText)) {
            return true;
        }
    }
    return false;
}

struct Case {
    const char* szName;
    int nWidth;
    int nHeight;
    PadRect rcSafe;
    PadRect rcPicture;
    float fPixelsPerMm;
};

constexpr Case kCases[] = {
    {"640x480", 640, 480, {0, 0, 640, 480}, {0, 0, 640, 480}, 3.78f},
    {"800x600", 800, 600, {0, 0, 800, 600}, {0, 0, 800, 600}, 3.78f},
    {"1068x600", 1068, 600, {0, 0, 1068, 600}, {0, 0, 1068, 600}, 3.78f},
    {"phone 3120x1440", 3120, 1440, {0, 0, 3120, 1440}, {278, 0, 2841, 1440}, 22.05f},
    {"phone 3120x1440, cut left", 3120, 1440, {145, 84, 3015, 1328}, {278, 0, 2841, 1440}, 22.05f},
    {"phone 3120x1440, cut right", 3120, 1440, {105, 84, 2975, 1328}, {278, 0, 2841, 1440}, 22.05f},
    {"phone 3120x1440, 4:3 picture", 3120, 1440, {0, 0, 3120, 1440}, {600, 0, 2520, 1440}, 22.05f},
    {"phone 3120x1440, 4:3 picture, cut left", 3120, 1440, {145, 84, 3015, 1328}, {600, 0, 2520, 1440}, 22.05f},
    {"phone 2400x1080", 2400, 1080, {0, 0, 2400, 1080}, {239, 0, 2161, 1080}, 15.94f},
    {"phone 2400x1080, 4:3 picture", 2400, 1080, {0, 0, 2400, 1080}, {480, 0, 1920, 1080}, 15.94f},
    {"tablet 2048x1536", 2048, 1536, {0, 0, 2048, 1536}, {0, 0, 2048, 1536}, 10.4f},
    {"tablet 2048x1536, wide picture", 2048, 1536, {0, 0, 2048, 1536}, {0, 193, 2048, 1343}, 10.4f},
    {"monitor 3120x1440", 3120, 1440, {0, 0, 3120, 1440}, {278, 0, 2841, 1440}, 3.78f},
    {"monitor 2400x1080", 2400, 1080, {0, 0, 2400, 1080}, {239, 0, 2161, 1080}, 3.78f},
    {"monitor 2048x1536", 2048, 1536, {0, 0, 2048, 1536}, {0, 0, 2048, 1536}, 3.78f},
    {"tablet 2560x1600", 2560, 1600, {0, 0, 2560, 1600}, {0, 81, 2560, 1519}, 11.8f},
};

// No text covers another text, a box, or one of nControls; all are on the screen.
void CheckPage(const ControlsPage& tPage, const Case& tCase, float fScale, const TouchControl* pControls, int nControls) {
    char szWhat[256];
    for (int i = 0; i < tPage.nItems; i++) {
        const PageItem& tItem = tPage.aItems[i];
        if (tItem.eShape != kPageText) {
            continue;
        }
        const PageRect rc = ItemRect(tItem);
        snprintf(szWhat, sizeof(szWhat), "%s at %.1f: \"%s\" is on the screen", tCase.szName, fScale, tItem.szText);
        PadCheck(rc.fLeft >= (float)tCase.rcSafe.nLeft && rc.fTop >= (float)tCase.rcSafe.nTop && rc.fRight <= (float)tCase.rcSafe.nRight &&
                     rc.fBottom <= (float)tCase.rcSafe.nBottom, __FILE__, __LINE__, szWhat);
        for (int j = 0; j < tPage.nItems; j++) {
            const PageItem& tOther = tPage.aItems[j];
            const bool bLater = tOther.eShape == kPageText && j > i;
            const bool bMark = tOther.eShape == kPageDashes || tOther.eShape == kPageTap || tOther.eShape == kPageButton || tOther.eShape == kPageStick;
            if (bLater || bMark) {
                snprintf(szWhat, sizeof(szWhat), "%s at %.1f: \"%s\" clear of item %d \"%s\"", tCase.szName, fScale, tItem.szText, j, tOther.szText);
                PadCheck(!Overlap(rc, ItemRect(tOther)), __FILE__, __LINE__, szWhat);
            }
        }
        for (int j = 0; j < nControls; j++) {
            const TouchControl& tControl = pControls[j];
            const float fDx = fmaxf(0.0f, fmaxf(rc.fLeft - tControl.fX, tControl.fX - rc.fRight));
            const float fDy = fmaxf(0.0f, fmaxf(rc.fTop - tControl.fY, tControl.fY - rc.fBottom));
            const bool bClear = tControl.eShape == kTouchCircle ? hypotf(fDx, fDy) >= tControl.fHalfWidth
                                                                : fDx >= tControl.fHalfWidth || fDy >= tControl.fHalfHeight;
            snprintf(szWhat, sizeof(szWhat), "%s at %.1f: \"%s\" clear of the control %s", tCase.szName, fScale, tItem.szText, tControl.szLabel);
            PadCheck(bClear, __FILE__, __LINE__, szWhat);
        }
    }
}

int ListGameControls(const Case& tCase, float fScale, TouchControl* pControls) {
    TouchLayout tLayout = {};
    tLayout.nWindowWidth = tCase.nWidth;
    tLayout.nWindowHeight = tCase.nHeight;
    tLayout.rcSafe = tCase.rcSafe;
    tLayout.rcPicture = tCase.rcPicture;
    tLayout.fPixelsPerMm = tCase.fPixelsPerMm;
    tLayout.fScale = fScale;
    tLayout.bControls = true;
    tLayout.nGameHeight = 600;
    TouchLogic* pLogic = CreateTouchLogic();
    SetTouchLayout(pLogic, tLayout);
    Intent tIntent;
    TouchPointer tPointer;
    StepTouchLogic(pLogic, kContextGame, 1, &tIntent, &tPointer);
    const int nControls = ListTouchControls(pLogic, pControls, kMaxTouchControls);
    DestroyTouchLogic(pLogic);
    return nControls;
}

bool Inside(const PageRect& rc, const PadRect& rcIn) {
    return rc.fLeft >= (float)rcIn.nLeft && rc.fTop >= (float)rcIn.nTop && rc.fRight <= (float)rcIn.nRight && rc.fBottom <= (float)rcIn.nBottom;
}

void TestTouchPage() {
    static ControlsPage s_tPage;
    static constexpr const char* kFirsts[] = {
        "CONTROLS", "Close", "Change buttons", "Game menu", "Map", "Inventory", "Item names on / off", "Walk / run", "Drink a potion", "Skills 2-6",
        "Move", "Tap the world", "In bags and menus: tap to select, hold to use",
    };
    static constexpr float kScales[] = {0.5f, 0.8f, 1.0f, 1.2f, 1.5f};
    const Settings tSettings = Defaults();
    for (const Case& tCase : kCases) {
        for (float fScale : kScales) {
            TouchControl aControls[kMaxTouchControls];
            const int nControls = ListGameControls(tCase, fScale, aControls);
            PAD_CHECK(nControls >= 16);
            LayoutTouchPage({tCase.nWidth, tCase.nHeight, tCase.rcSafe, &RoughWidth}, tCase.rcPicture, tSettings, aControls, nControls, &s_tPage);
            char szWhat[160];
            snprintf(szWhat, sizeof(szWhat), "%s at %.1f: every label has a place", tCase.szName, fScale);
            PadCheck(s_tPage.bComplete, __FILE__, __LINE__, szWhat);
            for (const char* szFirst : kFirsts) {
                snprintf(szWhat, sizeof(szWhat), "%s at %.1f: \"%s\"", tCase.szName, fScale, szFirst);
                PadCheck(HasText(s_tPage, szFirst), __FILE__, __LINE__, szWhat);
            }
            PAD_CHECK(HasText(s_tPage, "7-12") || HasText(s_tPage, "Skills 7-12"));
            PAD_CHECK(HasText(s_tPage, "Talk, pick up, open, else skill 1") || HasText(s_tPage, "Talk, pick up, open"));
            snprintf(szWhat, sizeof(szWhat), "%s at %.1f: the boxes are in the picture", tCase.szName, fScale);
            PadCheck(Inside(s_tPage.rcClose, tCase.rcPicture) && Inside(s_tPage.rcChange, tCase.rcPicture) && !Overlap(s_tPage.rcClose, s_tPage.rcChange),
                     __FILE__, __LINE__, szWhat);
            CheckPage(s_tPage, tCase, fScale, aControls, nControls);
        }
    }

    // The draft's size has room for the second lines too.
    TouchControl aControls[kMaxTouchControls];
    int nControls = ListGameControls(kCases[3], 1.0f, aControls);
    LayoutTouchPage({3120, 1440, kCases[3].rcSafe, &RoughWidth}, kCases[3].rcPicture, tSettings, aControls, nControls, &s_tPage);
    PAD_CHECK(HasText(s_tPage, "tap an empty one to choose") && HasText(s_tPage, "drag off it to aim") && HasText(s_tPage, "thumb down anywhere here") &&
              HasText(s_tPage, "walk, attack, talk, pick up"));
    Settings tHold = tSettings;
    tHold.bLabelToggle = false;
    LayoutTouchPage({3120, 1440, kCases[3].rcSafe, &RoughWidth}, kCases[3].rcPicture, tHold, aControls, nControls, &s_tPage);
    PAD_CHECK(HasText(s_tPage, "Item names (hold)") && !HasText(s_tPage, "Item names on / off"));

    // With the controls switched off only what a finger does in the world is left, and the ways out.
    LayoutTouchPage({3120, 1440, kCases[3].rcSafe, &RoughWidth}, kCases[3].rcPicture, tSettings, aControls, 0, &s_tPage);
    PAD_CHECK(s_tPage.bComplete && HasText(s_tPage, "Tap the world") && HasText(s_tPage, "Close") && !HasText(s_tPage, "Move") && !HasText(s_tPage, "Map"));
}

void TestPadPage() {
    static ControlsPage s_tPage;
    char aszNames[kPadButtonCount][16];
    for (int i = 0; i < kPadButtonCount; i++) {
        snprintf(aszNames[i], sizeof(aszNames[i]), "%s", ButtonName((PadButton)i));
    }
    Settings tFull = Defaults();  // more than the default has: paddles, stick directions and long words
    SetBinding(&tFull, kCmdSwapWeapons, 0, {kPadView, kLayerBase});
    SetBinding(&tFull, kCmdInteract, 1, {kPadMenu, kLayerBase});
    SetBinding(&tFull, kCmdEscape, 1, {kPadPaddle1, kLayerBase});
    SetBinding(&tFull, kCmdMap, 0, {kPadPaddle2, kLayerBase});
    SetBinding(&tFull, kCmdSkill13, 0, {kPadPaddle3, kLayerBase});
    SetBinding(&tFull, kCmdSkill14, 0, {kPadPaddle4, kLayerBase});
    SetBinding(&tFull, kCmdCharacter, 1, {kPadRightStickUp, kLayerBase});
    SetBinding(&tFull, kCmdMercBelt1, 1, {kPadL3, kLayerLabels});
    SetBinding(&tFull, kCmdSkill15, 0, {kPadY, kLayerLabels});
    const Settings aSettings[] = {Defaults(), tFull};
    for (const Case& tCase : kCases) {
        for (const Settings& tSettings : aSettings) {
            LayoutPadPage({tCase.nWidth, tCase.nHeight, tCase.rcSafe, &RoughWidth}, tSettings, aszNames, &s_tPage);
            CheckPage(s_tPage, tCase, 1.0f, nullptr, 0);
            PAD_CHECK(s_tPage.nItems < kMaxPageItems);
            PAD_CHECK(HasText(s_tPage, "CONTROLS") && HasText(s_tPage, "Close") && HasText(s_tPage, "Change buttons"));
            PAD_CHECK(Inside(s_tPage.rcClose, tCase.rcSafe) && Inside(s_tPage.rcChange, tCase.rcSafe) && !Overlap(s_tPage.rcClose, s_tPage.rcChange));
        }
    }
    LayoutPadPage({3120, 1440, {0, 0, 3120, 1440}, &RoughWidth}, Defaults(), aszNames, &s_tPage);
    PAD_CHECK(HasText(s_tPage, "Skill 4") && HasText(s_tPage, "X B Y RB RT") && HasText(s_tPage, "Skills 7-12"));
    LayoutPadPage({3120, 1440, {0, 0, 3120, 1440}, &RoughWidth}, tFull, aszNames, &s_tPage);
    PAD_CHECK(HasText(s_tPage, "Swap weapons") && !HasText(s_tPage, "Map (up)") && HasText(s_tPage, "Skill 13"));

    // The buttons at the foot are the bound ones: without Shift the way to the setup screen is the one that cannot be taken away.
    const auto FootButton = [](const Settings& tSettings, PadButton eButton) {
        char aszLocal[kPadButtonCount][16] = {};
        LayoutPadPage({1560, 720, {0, 0, 1560, 720}, &RoughWidth}, tSettings, aszLocal, &s_tPage);
        for (int i = 0; i < s_tPage.nItems; i++) {
            const PageItem& tItem = s_tPage.aItems[i];
            if (tItem.eShape == kPageButton && tItem.eButton == eButton && tItem.fY > 660.0f) {
                return true;
            }
        }
        return false;
    };
    Settings tSettings = Defaults();
    PAD_CHECK(FootButton(tSettings, kPadB) && FootButton(tSettings, kPadY) && !FootButton(tSettings, kPadView));
    SetBinding(&tSettings, kCmdMenuShift, 0, {});
    PAD_CHECK(FootButton(tSettings, kPadView) && !FootButton(tSettings, kPadY));
}

void TestFirstTime() {
    const FirstTimeView tGood = {kDevicePad, true, true, true, true, false};
    Settings tSettings = Defaults();
    const auto Opens = [&tSettings](const FirstTimeView& tView) {
        FirstTimeWait tWait = {};
        bool bOpens = false;
        for (uint64_t n = 1000; n <= 1000 + 2 * kFirstTimeMs; n += 20) {
            bOpens = bOpens || StepFirstTime(&tWait, tView, tSettings, n);
        }
        return bOpens;
    };
    FirstTimeView tTouch = tGood;
    tTouch.eDevice = kDeviceTouch;
    tTouch.bPadConnected = false;
    PAD_CHECK(Opens(tGood) && Opens(tTouch));

    FirstTimeView tView = tGood;
    tView.eDevice = kDeviceMouse;
    PAD_CHECK(!Opens(tView));
    tView.bPadConnected = false;
    PAD_CHECK(!Opens(tView));
    tView = tTouch;
    tView.bPadConnected = true;  // a tap while a pad is connected: there are no touch controls
    PAD_CHECK(!Opens(tView));
    tView = tGood;
    tView.bInTown = false;
    PAD_CHECK(!Opens(tView));
    tView = tGood;
    tView.bAlone = false;
    PAD_CHECK(!Opens(tView));
    tView = tGood;
    tView.bStanding = false;
    PAD_CHECK(!Opens(tView));
    tView = tGood;
    tView.bHeld = true;
    PAD_CHECK(!Opens(tView));

    tSettings.bControlsSeenPad = true;
    PAD_CHECK(!Opens(tGood) && Opens(tTouch));
    tSettings.bControlsSeenTouch = true;
    PAD_CHECK(!Opens(tGood) && !Opens(tTouch));
    tSettings = Defaults();
    tSettings.bShowControls = false;
    PAD_CHECK(!Opens(tGood) && !Opens(tTouch));

    // All has to be right for a while without a break.
    tSettings = Defaults();
    FirstTimeWait tWait = {};
    PAD_CHECK(!StepFirstTime(&tWait, tGood, tSettings, 1000));
    PAD_CHECK(!StepFirstTime(&tWait, tGood, tSettings, 1000 + kFirstTimeMs - 1));
    tView = tGood;
    tView.bStanding = false;
    PAD_CHECK(!StepFirstTime(&tWait, tView, tSettings, 1000 + kFirstTimeMs));
    PAD_CHECK(!StepFirstTime(&tWait, tGood, tSettings, 1000 + kFirstTimeMs + 1));
    PAD_CHECK(StepFirstTime(&tWait, tGood, tSettings, 1001 + 2 * kFirstTimeMs));
}

}  // namespace

void TestControls() {
    TestDefaultWords();
    TestChangedWords();
    TestChangedCombos();
    TestTouchPage();
    TestPadPage();
    TestFirstTime();
}
