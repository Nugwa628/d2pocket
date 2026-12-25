// Tests of TouchLogic.cpp.
#include "Source/StormMac/Win32Posix/Win32PosixPad.h"
#include "Source/StormMac/Win32Posix/Tests/PadTest.h"

#if !defined(_WIN32) && D2_BACKEND_POSIX

#include <math.h>
#include <initializer_list>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

using namespace Win32Posix::Pad;

namespace {

static bool Near(float fA, float fB, float fEps = 0.02f) {
    return fabsf(fA - fB) <= fEps;
}

static TouchLayout MakePhoneWideLayout(bool bControls = true) {
    TouchLayout tL = {};
    tL.nWindowWidth = 3120;
    tL.nWindowHeight = 1440;
    tL.rcSafe = {0, 0, 3120, 1440};
    tL.rcPicture = {278, 0, 278 + 2563, 1440};
    tL.fPixelsPerMm = 20.2f;
    tL.fScale = 1.0f;
    tL.bControls = bControls;
    tL.bGear = true;
    return tL;
}

static const TouchControl* FindByCmd(const TouchControl* pCtrls, int nCount, Command eCmd) {
    for (int i = 0; i < nCount; ++i) {
        if (pCtrls[i].eCommand == eCmd) {
            return &pCtrls[i];
        }
    }
    return nullptr;
}

static const TouchControl* FindByShape(const TouchControl* pCtrls, int nCount, TouchShape eShape) {
    for (int i = 0; i < nCount; ++i) {
        if (pCtrls[i].eShape == eShape) {
            return &pCtrls[i];
        }
    }
    return nullptr;
}

static const char* ShapeName(TouchShape eShape) {
    switch (eShape) {
        case kTouchCircle: return "circle";
        case kTouchBar: return "bar";
        case kTouchStick: return "stick";
        case kTouchGear: return "gear";
        case kTouchSlot: return "slot";
    }
    return "unknown";
}

static bool RectsOverlapF(float fAL, float fAT, float fAR, float fAB, float fBL, float fBT, float fBR, float fBB) {
    return fAL < fBR && fAR > fBL && fAT < fBB && fAB > fBT;
}

static bool ControlsOverlap(const TouchControl& tA, const TouchControl& tB) {
    const bool bCircleA = tA.eShape == kTouchCircle || tA.eShape == kTouchGear;
    const bool bCircleB = tB.eShape == kTouchCircle || tB.eShape == kTouchGear;
    if (bCircleA && bCircleB) {
        return hypotf(tA.fX - tB.fX, tA.fY - tB.fY) < tA.fHalfWidth + tB.fHalfWidth;
    }
    if (bCircleA || bCircleB) {
        const TouchControl& tC = bCircleA ? tA : tB;
        const TouchControl& tR = bCircleA ? tB : tA;
        const float fDx = fmaxf(0.0f, fmaxf((tR.fX - tR.fHalfWidth) - tC.fX, tC.fX - (tR.fX + tR.fHalfWidth)));
        const float fDy = fmaxf(0.0f, fmaxf((tR.fY - tR.fHalfHeight) - tC.fY, tC.fY - (tR.fY + tR.fHalfHeight)));
        return hypotf(fDx, fDy) < tC.fHalfWidth;
    }
    return RectsOverlapF(tA.fX - tA.fHalfWidth, tA.fY - tA.fHalfHeight, tA.fX + tA.fHalfWidth, tA.fY + tA.fHalfHeight,
                         tB.fX - tB.fHalfWidth, tB.fY - tB.fHalfHeight, tB.fX + tB.fHalfWidth, tB.fY + tB.fHalfHeight);
}

static void CheckLayoutInvariants(const TouchLayout& tLayout, Context eCtx, const char* szName, bool bDump) {
    TouchLogic* pA = CreateTouchLogic();
    TouchLogic* pB = CreateTouchLogic();
    SetTouchLayout(pA, tLayout);
    SetTouchLayout(pB, tLayout);
    Intent tIntent = {};
    TouchPointer tPtr = {};
    StepTouchLogic(pA, eCtx, 0, &tIntent, &tPtr);
    StepTouchLogic(pB, eCtx, 0, &tIntent, &tPtr);

    TouchControl aCtrls[kMaxTouchControls];
    TouchControl aCtrlsB[kMaxTouchControls];
    const int nA = ListTouchControls(pA, aCtrls, kMaxTouchControls);
    const int nB = ListTouchControls(pB, aCtrlsB, kMaxTouchControls);

    const int nExpected = (eCtx == kContextGame) ? 16 : 3;
    PAD_CHECK(nA == nExpected);
    PAD_CHECK(nA == nB);

    for (int i = 0; i < nA && i < nB; ++i) {
        PAD_CHECK(aCtrls[i].nId == aCtrlsB[i].nId);
        PAD_CHECK(aCtrls[i].eShape == aCtrlsB[i].eShape);
        PAD_CHECK(aCtrls[i].eCommand == aCtrlsB[i].eCommand);
        PAD_CHECK(aCtrls[i].fX == aCtrlsB[i].fX && aCtrls[i].fY == aCtrlsB[i].fY);
        PAD_CHECK(aCtrls[i].fHalfWidth == aCtrlsB[i].fHalfWidth && aCtrls[i].fHalfHeight == aCtrlsB[i].fHalfHeight);
    }

    const float fPicW = (float)(tLayout.rcPicture.nRight - tLayout.rcPicture.nLeft);
    const float fPicH = (float)(tLayout.rcPicture.nBottom - tLayout.rcPicture.nTop);
    const float fS = fPicH / 600.0f;
    const float fPicCx = 0.5f * (float)(tLayout.rcPicture.nLeft + tLayout.rcPicture.nRight);
    const float fPicCy = 0.5f * (float)(tLayout.rcPicture.nTop + tLayout.rcPicture.nBottom);

    for (int i = 0; i < nA; ++i) {
        const float fL = aCtrls[i].fX - aCtrls[i].fHalfWidth;
        const float fT = aCtrls[i].fY - aCtrls[i].fHalfHeight;
        const float fR = aCtrls[i].fX + aCtrls[i].fHalfWidth;
        const float fB = aCtrls[i].fY + aCtrls[i].fHalfHeight;

        PAD_CHECK(fL >= (float)tLayout.rcSafe.nLeft - 0.1f);
        PAD_CHECK(fT >= (float)tLayout.rcSafe.nTop - 0.1f);
        PAD_CHECK(fR <= (float)tLayout.rcSafe.nRight + 0.1f);
        PAD_CHECK(fB <= (float)tLayout.rcSafe.nBottom + 0.1f);
        PAD_CHECK(fL >= -0.1f && fT >= -0.1f && fR <= (float)tLayout.nWindowWidth + 0.1f &&
                  fB <= (float)tLayout.nWindowHeight + 0.1f);

        if (fPicW > 0.0f && fPicH > 0.0f) {
            PAD_CHECK(!RectsOverlapF(fL, fT, fR, fB, (float)tLayout.rcPicture.nLeft,
                                     (float)tLayout.rcPicture.nBottom - 56.0f * fS, (float)tLayout.rcPicture.nRight,
                                     (float)tLayout.rcPicture.nBottom));
            PAD_CHECK(!RectsOverlapF(fL, fT, fR, fB, (float)tLayout.rcPicture.nLeft,
                                     (float)tLayout.rcPicture.nBottom - 104.0f * fS,
                                     (float)tLayout.rcPicture.nLeft + 120.0f * fS, (float)tLayout.rcPicture.nBottom));
            PAD_CHECK(!RectsOverlapF(fL, fT, fR, fB, (float)tLayout.rcPicture.nRight - 120.0f * fS,
                                     (float)tLayout.rcPicture.nBottom - 104.0f * fS, (float)tLayout.rcPicture.nRight,
                                     (float)tLayout.rcPicture.nBottom));
            PAD_CHECK(!RectsOverlapF(fL, fT, fR, fB, fPicCx - 0.10f * fPicW, fPicCy - 0.10f * fPicH,
                                     fPicCx + 0.10f * fPicW, fPicCy + 0.10f * fPicH));
        }

        for (int j = i + 1; j < nA; ++j) {
            PAD_CHECK(!ControlsOverlap(aCtrls[i], aCtrls[j]));
        }
    }

    if (bDump) {
        printf("LAYOUT %s %s %d %d %d %d %d %d %d %d %d %d %.2f %.2f\n", szName,
               eCtx == kContextGame ? "game" : "menu", tLayout.nWindowWidth, tLayout.nWindowHeight,
               tLayout.rcSafe.nLeft, tLayout.rcSafe.nTop, tLayout.rcSafe.nRight, tLayout.rcSafe.nBottom,
               tLayout.rcPicture.nLeft, tLayout.rcPicture.nTop, tLayout.rcPicture.nRight, tLayout.rcPicture.nBottom,
               tLayout.fPixelsPerMm, tLayout.fScale);
        for (int i = 0; i < nA; ++i) {
            const char* szLbl = aCtrls[i].szLabel[0] ? aCtrls[i].szLabel : "-";
            printf("%d %s %s %.1f %.1f %.1f %.1f\n", aCtrls[i].nId, ShapeName(aCtrls[i].eShape), szLbl,
                   aCtrls[i].fX, aCtrls[i].fY, aCtrls[i].fHalfWidth, aCtrls[i].fHalfHeight);
        }
    }

    DestroyTouchLogic(pA);
    DestroyTouchLogic(pB);
}

static void TestLayoutTable() {
    const char* szDump = getenv("PAD_TOUCH_DUMP");
    const bool bDump = szDump && szDump[0] != '\0';

    struct LayoutRow {
        const char* szName;
        int nW;
        int nH;
        PadRect rcSafe;
        PadRect rcPic;
        float fPxPerMm;
    };

    static const LayoutRow kRows[] = {
        {"phone_wide_full", 3120, 1440, {0, 0, 3120, 1440}, {278, 0, 278 + 2563, 1440}, 20.2f},
        {"phone_wide_cutL", 3120, 1440, {140, 0, 3120, 1440}, {278, 0, 278 + 2563, 1440}, 20.2f},
        {"phone_wide_cutR", 3120, 1440, {0, 0, 3120 - 140, 1440}, {278, 0, 278 + 2563, 1440}, 20.2f},
        {"phone_wide_rot90", 3120, 1440, {145, 84, 3015, 1328}, {278, 0, 2841, 1440}, 22.05f},  // measured on Android
        {"phone_wide_rot270", 3120, 1440, {105, 84, 2975, 1328}, {278, 0, 2841, 1440}, 22.05f},
        {"phone_4x3_full", 3120, 1440, {0, 0, 3120, 1440}, {600, 0, 600 + 1920, 1440}, 20.2f},
        {"phone_4x3_cutL", 3120, 1440, {140, 0, 3120, 1440}, {600, 0, 600 + 1920, 1440}, 20.2f},
        {"phone_4x3_cutR", 3120, 1440, {0, 0, 3120 - 140, 1440}, {600, 0, 600 + 1920, 1440}, 20.2f},
        {"hd720_full", 1280, 720, {0, 0, 1280, 720}, {0, 0, 1280, 720}, 10.1f},
        {"hd720_4x3", 1280, 720, {0, 0, 1280, 720}, {160, 0, 160 + 960, 720}, 10.1f},
        {"phone1080_wide", 2400, 1080, {0, 0, 2400, 1080}, {239, 0, 239 + 1922, 1080}, 16.5f},
        {"tablet_full", 2560, 1600, {0, 0, 2560, 1600}, {0, 0, 2560, 1600}, 10.4f},
        {"tablet_4x3", 2560, 1600, {0, 0, 2560, 1600}, {213, 0, 213 + 2134, 1600}, 10.4f},
        {"phone_wide_cutL_dense", 3120, 1440, {140, 0, 3120, 1440}, {278, 0, 2841, 1440}, 22.05f},
        {"desk800", 800, 600, {0, 0, 800, 600}, {0, 0, 800, 600}, 3.78f},
    };
    static const float kScales[3] = {0.7f, 1.0f, 1.5f};

    for (size_t r = 0; r < sizeof(kRows) / sizeof(kRows[0]); ++r) {
        for (int s = 0; s < (int)(sizeof(kScales) / sizeof(kScales[0])); ++s) {
            TouchLayout tL = {};
            tL.nWindowWidth = kRows[r].nW;
            tL.nWindowHeight = kRows[r].nH;
            tL.rcSafe = kRows[r].rcSafe;
            tL.rcPicture = kRows[r].rcPic;
            tL.fPixelsPerMm = kRows[r].fPxPerMm;
            tL.fScale = kScales[s];
            tL.bControls = true;
            tL.bGear = true;

            char szTag[64];
            snprintf(szTag, sizeof(szTag), "%s_s%.1f", kRows[r].szName, kScales[s]);
            CheckLayoutInvariants(tL, kContextGame, szTag, bDump);
            CheckLayoutInvariants(tL, kContextMenu, szTag, bDump && s == 1);
        }
    }

    // Small window forces even shrink and still lays out cleanly without overlap.
    TouchLayout tTiny = {};
    tTiny.nWindowWidth = 480;
    tTiny.nWindowHeight = 320;
    tTiny.rcSafe = {0, 0, 480, 320};
    tTiny.rcPicture = {0, 0, 480, 320};
    tTiny.fPixelsPerMm = 12.0f;
    tTiny.fScale = 1.5f;
    tTiny.bControls = true;
    tTiny.bGear = true;
    CheckLayoutInvariants(tTiny, kContextGame, "tiny_shrink", false);
    CheckLayoutInvariants(tTiny, kContextMenu, "tiny_shrink", false);
}

static void TestTapWithinOneStepAndUpDownInOneStep() {
    TouchLogic* pLogic = CreateTouchLogic();
    SetTouchLayout(pLogic, MakePhoneWideLayout());
    Intent tIntent = {};
    TouchPointer tPtr = {};
    StepTouchLogic(pLogic, kContextGame, 0, &tIntent, &tPtr);

    TouchControl aCtrls[kMaxTouchControls];
    const int nCtrls = ListTouchControls(pLogic, aCtrls, kMaxTouchControls);
    const TouchControl* pBelt1 = FindByCmd(aCtrls, nCtrls, kCmdBelt1);
    PAD_CHECK(pBelt1 != nullptr);
    if (!pBelt1) {
        DestroyTouchLogic(pLogic);
        return;
    }

    // Tap within one step: pressed+down first step, released on next step.
    PAD_CHECK(FeedFinger(pLogic, {1, kFingerDown, pBelt1->fX, pBelt1->fY, 10}));
    PAD_CHECK(FeedFinger(pLogic, {1, kFingerUp, pBelt1->fX, pBelt1->fY, 20}));
    StepTouchLogic(pLogic, kContextGame, 25, &tIntent, &tPtr);
    PAD_CHECK(IsPressed(tIntent, kCmdBelt1));
    PAD_CHECK(IsDown(tIntent, kCmdBelt1));
    PAD_CHECK(!IsReleased(tIntent, kCmdBelt1));
    PAD_CHECK(tIntent.nPressedOther == 0);

    StepTouchLogic(pLogic, kContextGame, 40, &tIntent, &tPtr);
    PAD_CHECK(!IsPressed(tIntent, kCmdBelt1));
    PAD_CHECK(!IsDown(tIntent, kCmdBelt1));
    PAD_CHECK(IsReleased(tIntent, kCmdBelt1));

    StepTouchLogic(pLogic, kContextGame, 55, &tIntent, &tPtr);
    PAD_CHECK(tIntent.nDown == 0 && tIntent.nPressed == 0 && tIntent.nReleased == 0);

    // Up followed by a new down in one step emits both released and pressed.
    FeedFinger(pLogic, {2, kFingerDown, pBelt1->fX, pBelt1->fY, 60});
    StepTouchLogic(pLogic, kContextGame, 65, &tIntent, &tPtr);
    PAD_CHECK(IsPressed(tIntent, kCmdBelt1) && IsDown(tIntent, kCmdBelt1) && !IsReleased(tIntent, kCmdBelt1));

    FeedFinger(pLogic, {2, kFingerUp, pBelt1->fX, pBelt1->fY, 70});
    FeedFinger(pLogic, {3, kFingerDown, pBelt1->fX, pBelt1->fY, 75});
    StepTouchLogic(pLogic, kContextGame, 80, &tIntent, &tPtr);
    PAD_CHECK(IsReleased(tIntent, kCmdBelt1));
    PAD_CHECK(IsPressed(tIntent, kCmdBelt1));
    PAD_CHECK(IsDown(tIntent, kCmdBelt1));

    FeedFinger(pLogic, {3, kFingerUp, pBelt1->fX, pBelt1->fY, 90});
    StepTouchLogic(pLogic, kContextGame, 95, &tIntent, &tPtr);
    PAD_CHECK(IsReleased(tIntent, kCmdBelt1) && !IsDown(tIntent, kCmdBelt1));

    // Game pointer tap within one step: bPressed first step, bReleased next step.
    PAD_CHECK(!FeedFinger(pLogic, {4, kFingerDown, 1560.0f, 600.0f, 100}));
    PAD_CHECK(!FeedFinger(pLogic, {4, kFingerUp, 1570.0f, 605.0f, 110}));
    StepTouchLogic(pLogic, kContextGame, 115, &tIntent, &tPtr);
    PAD_CHECK(tPtr.bActive && tPtr.bPressed && !tPtr.bReleased);
    PAD_CHECK(Near(tPtr.fX, 1560.0f) && Near(tPtr.fY, 600.0f));

    StepTouchLogic(pLogic, kContextGame, 130, &tIntent, &tPtr);
    PAD_CHECK(tPtr.bActive && !tPtr.bPressed && tPtr.bReleased);
    PAD_CHECK(Near(tPtr.fX, 1570.0f) && Near(tPtr.fY, 605.0f));

    StepTouchLogic(pLogic, kContextGame, 145, &tIntent, &tPtr);
    PAD_CHECK(!tPtr.bActive && !tPtr.bPressed && !tPtr.bReleased);

    // Game pointer up followed by new down in one step gives both bReleased and bPressed.
    FeedFinger(pLogic, {5, kFingerDown, 1500.0f, 500.0f, 150});
    StepTouchLogic(pLogic, kContextGame, 155, &tIntent, &tPtr);
    PAD_CHECK(tPtr.bPressed && !tPtr.bReleased);

    FeedFinger(pLogic, {5, kFingerUp, 1500.0f, 500.0f, 160});
    FeedFinger(pLogic, {6, kFingerDown, 1650.0f, 520.0f, 165});
    StepTouchLogic(pLogic, kContextGame, 170, &tIntent, &tPtr);
    PAD_CHECK(tPtr.bActive && tPtr.bReleased && !tPtr.bPressed);
    PAD_CHECK(Near(tPtr.fX, 1500.0f) && Near(tPtr.fY, 500.0f));
    StepTouchLogic(pLogic, kContextGame, 185, &tIntent, &tPtr);
    PAD_CHECK(tPtr.bActive && !tPtr.bReleased && tPtr.bPressed);
    PAD_CHECK(Near(tPtr.fX, 1650.0f) && Near(tPtr.fY, 520.0f));

    DestroyTouchLogic(pLogic);
}

// The left buttons stand on the black bar where it holds them, the stick has what is left of its zone, and a near miss still hits.
static void TestBarColumnAndSlop() {
    const TouchLayout tL = MakePhoneWideLayout();
    TouchLogic* pLogic = CreateTouchLogic();
    SetTouchLayout(pLogic, tL);
    Intent tIntent = {};
    TouchPointer tPtr = {};
    StepTouchLogic(pLogic, kContextGame, 0, &tIntent, &tPtr);
    TouchControl aCtrls[kMaxTouchControls];
    const int nCtrls = ListTouchControls(pLogic, aCtrls, kMaxTouchControls);
    static const Command kLeft[5] = {kCmdEscape, kCmdMap, kCmdInventory, kCmdItemLabels, kCmdToggleRun};
    for (Command eCommand : kLeft) {
        const TouchControl* pCtrl = FindByCmd(aCtrls, nCtrls, eCommand);
        PAD_CHECK(pCtrl && pCtrl->fX + pCtrl->fHalfWidth <= (float)tL.rcPicture.nLeft);
        PAD_CHECK(pCtrl && pCtrl->fY + pCtrl->fHalfHeight <= 0.7f * (float)tL.nWindowHeight);
    }
    const TouchControl* pRun = FindByCmd(aCtrls, nCtrls, kCmdToggleRun);
    if (pRun) {
        PAD_CHECK(FeedFinger(pLogic, {1, kFingerDown, pRun->fX, pRun->fY, 10}));
        PAD_CHECK(FeedFinger(pLogic, {2, kFingerDown, pRun->fX, 1300.0f, 10}));  // below it, still on the bar: the stick
        StepTouchLogic(pLogic, kContextGame, 400, &tIntent, &tPtr);  // a hold: the stick
        PAD_CHECK(tIntent.nPressed == CommandBit(kCmdToggleRun));
        PAD_CHECK(ListTouchControls(pLogic, aCtrls, kMaxTouchControls) == nCtrls + 1);
        ResetTouchLogic(pLogic);
        StepTouchLogic(pLogic, kContextGame, 30, &tIntent, &tPtr);
    }
    const TouchControl* pMain = FindByCmd(aCtrls, nCtrls, kCmdInteract);
    if (pMain) {
        const float fMm = tL.fPixelsPerMm;
        PAD_CHECK(FeedFinger(pLogic, {3, kFingerDown, pMain->fX, pMain->fY + pMain->fHalfWidth + 0.4f * fMm, 40}));
        PAD_CHECK(!FeedFinger(pLogic, {4, kFingerDown, pMain->fX, pMain->fY + pMain->fHalfWidth + 0.6f * fMm, 40}));
    }
    DestroyTouchLogic(pLogic);
}

// With the cutout and the gesture strips of a real phone off both sides, the bars still take the left buttons and the belt.
static void TestBarColumnsOnPhone() {
    static const PadRect kSafe[2] = {{145, 84, 3015, 1328}, {105, 84, 2975, 1328}};
    static const Command kLeft[5] = {kCmdEscape, kCmdMap, kCmdInventory, kCmdItemLabels, kCmdToggleRun};
    static const Command kRight[4] = {kCmdBelt1, kCmdBelt2, kCmdBelt3, kCmdBelt4};
    for (const PadRect& rcSafe : kSafe) {
        TouchLayout tL = MakePhoneWideLayout();
        tL.rcSafe = rcSafe;
        tL.fPixelsPerMm = 22.05f;
        TouchLogic* pLogic = CreateTouchLogic();
        SetTouchLayout(pLogic, tL);
        Intent tIntent = {};
        TouchPointer tPtr = {};
        StepTouchLogic(pLogic, kContextGame, 0, &tIntent, &tPtr);
        TouchControl aCtrls[kMaxTouchControls];
        const int nCtrls = ListTouchControls(pLogic, aCtrls, kMaxTouchControls);
        const float fMinHalf = 0.5f * 5.0f * tL.fPixelsPerMm;
        for (Command eCommand : kLeft) {
            const TouchControl* pCtrl = FindByCmd(aCtrls, nCtrls, eCommand);
            PAD_CHECK(pCtrl && pCtrl->fX + pCtrl->fHalfWidth <= (float)tL.rcPicture.nLeft);
            PAD_CHECK(pCtrl && pCtrl->fHalfWidth >= fMinHalf && pCtrl->fHalfHeight >= fMinHalf);
        }
        for (Command eCommand : kRight) {
            const TouchControl* pCtrl = FindByCmd(aCtrls, nCtrls, eCommand);
            PAD_CHECK(pCtrl && pCtrl->fX - pCtrl->fHalfWidth >= (float)tL.rcPicture.nRight);
            PAD_CHECK(pCtrl && pCtrl->fHalfWidth >= fMinHalf && pCtrl->fHalfHeight >= fMinHalf);
        }
        DestroyTouchLogic(pLogic);
    }
}

static void TestStickAndMultiFinger() {
    TouchLogic* pLogic = CreateTouchLogic();
    const TouchLayout tL = MakePhoneWideLayout();
    SetTouchLayout(pLogic, tL);
    Intent tIntent = {};
    TouchPointer tPtr = {};
    StepTouchLogic(pLogic, kContextGame, 0, &tIntent, &tPtr);

    TouchControl aCtrls[kMaxTouchControls];
    const int nBase = ListTouchControls(pLogic, aCtrls, kMaxTouchControls);
    PAD_CHECK(FindByShape(aCtrls, nBase, kTouchStick) == nullptr);
    const TouchControl* pSkill2 = FindByCmd(aCtrls, nBase, kCmdSkill2);
    PAD_CHECK(pSkill2 != nullptr);

    // Stick in left black bar lower half; dead zone rescaling and knob clamp.
    const float fSx = 120.0f;
    const float fSy = 1100.0f;
    const float fStickR = 9.0f * tL.fPixelsPerMm;
    PAD_CHECK(FeedFinger(pLogic, {10, kFingerDown, fSx, fSy, 10}));
    StepTouchLogic(pLogic, kContextGame, 400, &tIntent, &tPtr);  // a hold: the stick

    TouchControl aWithStick[kMaxTouchControls];
    const int nWithStick = ListTouchControls(pLogic, aWithStick, kMaxTouchControls);
    PAD_CHECK(nWithStick == nBase + 1);
    const TouchControl* pStick = FindByShape(aWithStick, nWithStick, kTouchStick);
    PAD_CHECK(pStick != nullptr && pStick->eCommand == kNoCommand && pStick->bPressed);
    if (pStick) {
        PAD_CHECK(Near(pStick->fX, fSx) && Near(pStick->fY, fSy));
    }

    // Inside dead zone (10% of radius): fMove is 0,0.
    FeedFinger(pLogic, {10, kFingerMove, fSx + 0.10f * fStickR, fSy, 20});
    StepTouchLogic(pLogic, kContextGame, 25, &tIntent, &tPtr);
    PAD_CHECK(Near(tIntent.fMoveX, 0.0f) && Near(tIntent.fMoveY, 0.0f));

    // Past dead zone (57.5% of radius -> rescaled to 0.5) plus skill 2 simultaneously.
    FeedFinger(pLogic, {10, kFingerMove, fSx + 0.575f * fStickR, fSy, 30});
    if (pSkill2) {
        PAD_CHECK(FeedFinger(pLogic, {11, kFingerDown, pSkill2->fX, pSkill2->fY, 32}));
    }
    StepTouchLogic(pLogic, kContextGame, 35, &tIntent, &tPtr);
    PAD_CHECK(Near(tIntent.fMoveX, 0.5f, 0.03f) && Near(tIntent.fMoveY, 0.0f, 0.03f));
    PAD_CHECK(IsPressed(tIntent, kCmdSkill2) && IsDown(tIntent, kCmdSkill2));

    // Far pull clamps fMove and knob to length 1.
    FeedFinger(pLogic, {10, kFingerMove, fSx, fSy - 3.0f * fStickR, 40});
    StepTouchLogic(pLogic, kContextGame, 45, &tIntent, &tPtr);
    PAD_CHECK(Near(tIntent.fMoveX, 0.0f) && Near(tIntent.fMoveY, -1.0f));
    const int nS2 = ListTouchControls(pLogic, aWithStick, kMaxTouchControls);
    pStick = FindByShape(aWithStick, nS2, kTouchStick);
    PAD_CHECK(pStick != nullptr && Near(pStick->fKnobX, 0.0f) && Near(pStick->fKnobY, -1.0f));

    // Two fingers on the same control: released only when the last lifts.
    if (pSkill2) {
        PAD_CHECK(FeedFinger(pLogic, {12, kFingerDown, pSkill2->fX, pSkill2->fY, 50}));
        FeedFinger(pLogic, {11, kFingerUp, pSkill2->fX, pSkill2->fY, 55});
        StepTouchLogic(pLogic, kContextGame, 60, &tIntent, &tPtr);
        PAD_CHECK(IsDown(tIntent, kCmdSkill2) && !IsReleased(tIntent, kCmdSkill2));
        FeedFinger(pLogic, {12, kFingerUp, pSkill2->fX, pSkill2->fY, 65});
        StepTouchLogic(pLogic, kContextGame, 70, &tIntent, &tPtr);
        PAD_CHECK(!IsDown(tIntent, kCmdSkill2) && IsReleased(tIntent, kCmdSkill2));
    }

    // Stick lifts and disappears from ListTouchControls.
    FeedFinger(pLogic, {10, kFingerUp, fSx, fSy, 75});
    StepTouchLogic(pLogic, kContextGame, 80, &tIntent, &tPtr);
    PAD_CHECK(Near(tIntent.fMoveX, 0.0f) && Near(tIntent.fMoveY, 0.0f));
    const int nAfter = ListTouchControls(pLogic, aCtrls, kMaxTouchControls);
    PAD_CHECK(FindByShape(aCtrls, nAfter, kTouchStick) == nullptr);

    // Touching the health globe inside rcPicture must NOT spawn the stick; it is a pointer touch.
    PAD_CHECK(!FeedFinger(pLogic, {13, kFingerDown, 350.0f, 1350.0f, 90}));
    StepTouchLogic(pLogic, kContextGame, 95, &tIntent, &tPtr);
    PAD_CHECK(tPtr.bPressed && tPtr.bActive);
    PAD_CHECK(FindByShape(aCtrls, ListTouchControls(pLogic, aCtrls, kMaxTouchControls), kTouchStick) == nullptr);

    DestroyTouchLogic(pLogic);
}

static void TestSlideToAimAndSecondBarLatch() {
    TouchLogic* pLogic = CreateTouchLogic();
    SetTouchLayout(pLogic, MakePhoneWideLayout());
    Intent tIntent = {};
    TouchPointer tPtr = {};
    StepTouchLogic(pLogic, kContextGame, 0, &tIntent, &tPtr);

    TouchControl aCtrls[kMaxTouchControls];
    const int nCtrls = ListTouchControls(pLogic, aCtrls, kMaxTouchControls);
    const TouchControl* pAct = FindByCmd(aCtrls, nCtrls, kCmdInteract);
    const TouchControl* pSkill2 = FindByCmd(aCtrls, nCtrls, kCmdSkill2);
    const TouchControl* pSecond = FindByCmd(aCtrls, nCtrls, kCmdSecondBar);
    PAD_CHECK(pAct != nullptr && pSkill2 != nullptr && pSecond != nullptr);
    if (!pAct || !pSkill2 || !pSecond) {
        DestroyTouchLogic(pLogic);
        return;
    }
    PAD_CHECK(strcmp(pAct->szLabel, "Act") == 0);
    PAD_CHECK(strcmp(pSkill2->szLabel, "2") == 0);
    PAD_CHECK(strcmp(pSecond->szLabel, "II") == 0);

    // On button: aim is 0,0. Slide off: unit vector from centre.
    FeedFinger(pLogic, {20, kFingerDown, pAct->fX, pAct->fY, 10});
    StepTouchLogic(pLogic, kContextGame, 15, &tIntent, &tPtr);
    PAD_CHECK(IsDown(tIntent, kCmdInteract));
    PAD_CHECK(Near(tIntent.fAimX, 0.0f) && Near(tIntent.fAimY, 0.0f));

    FeedFinger(pLogic, {20, kFingerMove, pAct->fX - 2.0f * pAct->fHalfWidth, pAct->fY, 20});
    StepTouchLogic(pLogic, kContextGame, 25, &tIntent, &tPtr);
    PAD_CHECK(IsDown(tIntent, kCmdInteract));
    PAD_CHECK(Near(tIntent.fAimX, -1.0f) && Near(tIntent.fAimY, 0.0f));

    // Second aimable finger pressed later wins aim.
    FeedFinger(pLogic, {21, kFingerDown, pSkill2->fX, pSkill2->fY, 30});
    FeedFinger(pLogic, {21, kFingerMove, pSkill2->fX, pSkill2->fY - 2.5f * pSkill2->fHalfWidth, 35});
    StepTouchLogic(pLogic, kContextGame, 40, &tIntent, &tPtr);
    PAD_CHECK(Near(tIntent.fAimX, 0.0f) && Near(tIntent.fAimY, -1.0f));

    // Release finger 21 -> finger 20 resumes aim.
    FeedFinger(pLogic, {21, kFingerUp, pSkill2->fX, pSkill2->fY - 2.5f * pSkill2->fHalfWidth, 45});
    StepTouchLogic(pLogic, kContextGame, 50, &tIntent, &tPtr);
    PAD_CHECK(Near(tIntent.fAimX, -1.0f) && Near(tIntent.fAimY, 0.0f));

    // Toggle second bar latch WHILE finger 20 still holds Interact: Interact stays bound!
    FeedFinger(pLogic, {22, kFingerDown, pSecond->fX, pSecond->fY, 55});
    FeedFinger(pLogic, {22, kFingerUp, pSecond->fX, pSecond->fY, 60});
    StepTouchLogic(pLogic, kContextGame, 65, &tIntent, &tPtr);
    PAD_CHECK(IsDown(tIntent, kCmdSecondBar) && IsPressed(tIntent, kCmdSecondBar));
    PAD_CHECK(IsDown(tIntent, kCmdInteract) && !IsDown(tIntent, kCmdSkill7));

    // Check updated labels and commands while latched.
    TouchControl aLatched[kMaxTouchControls];
    const int nLatched = ListTouchControls(pLogic, aLatched, kMaxTouchControls);
    const TouchControl* pS7 = FindByCmd(aLatched, nLatched, kCmdSkill7);
    const TouchControl* pS8 = FindByCmd(aLatched, nLatched, kCmdSkill8);
    const TouchControl* pSecNow = FindByCmd(aLatched, nLatched, kCmdSecondBar);
    PAD_CHECK(pS7 != nullptr && strcmp(pS7->szLabel, "7") == 0);
    PAD_CHECK(pS8 != nullptr && strcmp(pS8->szLabel, "8") == 0);
    PAD_CHECK(pSecNow != nullptr && pSecNow->bPressed);

    // New finger on the big button now fires Skill 7 while finger 20 still releases Interact.
    FeedFinger(pLogic, {23, kFingerDown, pAct->fX, pAct->fY, 70});
    FeedFinger(pLogic, {20, kFingerUp, pAct->fX, pAct->fY, 75});
    StepTouchLogic(pLogic, kContextGame, 80, &tIntent, &tPtr);
    PAD_CHECK(IsReleased(tIntent, kCmdInteract) && !IsDown(tIntent, kCmdInteract));
    PAD_CHECK(IsPressed(tIntent, kCmdSkill7) && IsDown(tIntent, kCmdSkill7));
    PAD_CHECK(IsDown(tIntent, kCmdSecondBar));

    // Unlatch second bar while Skill 7 is held -> Skill 7 stays down until finger 23 lifts.
    FeedFinger(pLogic, {24, kFingerDown, pSecond->fX, pSecond->fY, 85});
    FeedFinger(pLogic, {24, kFingerUp, pSecond->fX, pSecond->fY, 90});
    StepTouchLogic(pLogic, kContextGame, 95, &tIntent, &tPtr);
    PAD_CHECK(IsReleased(tIntent, kCmdSecondBar) && !IsDown(tIntent, kCmdSecondBar));
    PAD_CHECK(IsDown(tIntent, kCmdSkill7));

    FeedFinger(pLogic, {23, kFingerUp, pAct->fX, pAct->fY, 100});
    StepTouchLogic(pLogic, kContextGame, 105, &tIntent, &tPtr);
    PAD_CHECK(IsReleased(tIntent, kCmdSkill7) && tIntent.nDown == 0);

    DestroyTouchLogic(pLogic);
}

static void TestCancelResetContextAndControlsOff() {
    TouchLogic* pLogic = CreateTouchLogic();
    SetTouchLayout(pLogic, MakePhoneWideLayout());
    Intent tIntent = {};
    TouchPointer tPtr = {};
    StepTouchLogic(pLogic, kContextGame, 0, &tIntent, &tPtr);

    TouchControl aCtrls[kMaxTouchControls];
    const int nCtrls = ListTouchControls(pLogic, aCtrls, kMaxTouchControls);
    const TouchControl* pMap = FindByCmd(aCtrls, nCtrls, kCmdMap);
    const TouchControl* pSecond = FindByCmd(aCtrls, nCtrls, kCmdSecondBar);
    PAD_CHECK(pMap != nullptr && pSecond != nullptr);
    if (!pMap || !pSecond) {
        DestroyTouchLogic(pLogic);
        return;
    }

    // Context change with control finger, latch, and pointer finger down.
    FeedFinger(pLogic, {30, kFingerDown, pMap->fX, pMap->fY, 10});
    FeedFinger(pLogic, {31, kFingerDown, pSecond->fX, pSecond->fY, 11});
    FeedFinger(pLogic, {31, kFingerUp, pSecond->fX, pSecond->fY, 12});
    FeedFinger(pLogic, {32, kFingerDown, 1560.0f, 600.0f, 13});
    StepTouchLogic(pLogic, kContextGame, 20, &tIntent, &tPtr);
    PAD_CHECK(IsDown(tIntent, kCmdMap) && IsDown(tIntent, kCmdSecondBar) && tPtr.bPressed);

    // Switch to Menu: everything releases and stays ignored while still held.
    StepTouchLogic(pLogic, kContextMenu, 30, &tIntent, &tPtr);
    PAD_CHECK(tIntent.eContext == kContextMenu);
    PAD_CHECK(IsReleased(tIntent, kCmdMap) && IsReleased(tIntent, kCmdSecondBar));
    PAD_CHECK(tIntent.nDown == 0 && tIntent.nPressed == 0);
    PAD_CHECK(tPtr.bReleased && !tPtr.bPressed && !tPtr.bClick && !tPtr.bRightClick);

    FeedFinger(pLogic, {32, kFingerMove, 1565.0f, 605.0f, 40});
    FeedFinger(pLogic, {32, kFingerUp, 1565.0f, 605.0f, 50});
    FeedFinger(pLogic, {30, kFingerUp, pMap->fX, pMap->fY, 55});
    StepTouchLogic(pLogic, kContextMenu, 60, &tIntent, &tPtr);
    PAD_CHECK(tIntent.nDown == 0 && !tPtr.bActive && !tPtr.bClick && !tPtr.bRightClick);

    // ResetTouchLogic (focus loss) with menu Shift latched and finger down.
    TouchControl aMenu[kMaxTouchControls];
    const int nMenu = ListTouchControls(pLogic, aMenu, kMaxTouchControls);
    const TouchControl* pShift = FindByCmd(aMenu, nMenu, kCmdMenuShift);
    const TouchControl* pEsc = FindByCmd(aMenu, nMenu, kCmdMenuBack);
    PAD_CHECK(pShift != nullptr && pEsc != nullptr);
    if (pShift && pEsc) {
        FeedFinger(pLogic, {33, kFingerDown, pShift->fX, pShift->fY, 70});
        FeedFinger(pLogic, {33, kFingerUp, pShift->fX, pShift->fY, 75});
        FeedFinger(pLogic, {34, kFingerDown, pEsc->fX, pEsc->fY, 80});
        StepTouchLogic(pLogic, kContextMenu, 85, &tIntent, &tPtr);
        PAD_CHECK(IsDown(tIntent, kCmdMenuShift) && IsDown(tIntent, kCmdMenuBack));

        ResetTouchLogic(pLogic);
        StepTouchLogic(pLogic, kContextMenu, 90, &tIntent, &tPtr);
        PAD_CHECK(IsReleased(tIntent, kCmdMenuShift) && IsReleased(tIntent, kCmdMenuBack));
        PAD_CHECK(tIntent.nDown == 0 && tIntent.nPressed == 0);
    }

    // kFingerCancel in menu ends without a click; in game releases control, stick, and pointer.
    FeedFinger(pLogic, {35, kFingerDown, 1200.0f, 600.0f, 100});
    StepTouchLogic(pLogic, kContextMenu, 150, &tIntent, &tPtr);
    PAD_CHECK(tPtr.bActive && !tPtr.bClick && !tPtr.bRightClick);
    FeedFinger(pLogic, {35, kFingerCancel, 1200.0f, 600.0f, 200});
    StepTouchLogic(pLogic, kContextMenu, 205, &tIntent, &tPtr);
    PAD_CHECK(!tPtr.bClick && !tPtr.bRightClick);

    StepTouchLogic(pLogic, kContextGame, 210, &tIntent, &tPtr);
    const TouchControl* pItemLbl = FindByCmd(aCtrls, nCtrls, kCmdItemLabels);
    PAD_CHECK(pItemLbl != nullptr);
    if (pItemLbl) {
        FeedFinger(pLogic, {38, kFingerDown, pItemLbl->fX, pItemLbl->fY, 215});
        FeedFinger(pLogic, {39, kFingerDown, 120.0f, 1100.0f, 216});
        FeedFinger(pLogic, {39, kFingerMove, 300.0f, 1100.0f, 217});
        FeedFinger(pLogic, {40, kFingerDown, 1560.0f, 600.0f, 218});
        StepTouchLogic(pLogic, kContextGame, 220, &tIntent, &tPtr);
        PAD_CHECK(IsDown(tIntent, kCmdItemLabels) && tIntent.fMoveX > 0.5f && tPtr.bPressed);

        FeedFinger(pLogic, {38, kFingerCancel, pItemLbl->fX, pItemLbl->fY, 225});
        FeedFinger(pLogic, {39, kFingerCancel, 300.0f, 1100.0f, 226});
        FeedFinger(pLogic, {40, kFingerCancel, 1560.0f, 600.0f, 227});
        StepTouchLogic(pLogic, kContextGame, 230, &tIntent, &tPtr);
        PAD_CHECK(IsReleased(tIntent, kCmdItemLabels) && !IsDown(tIntent, kCmdItemLabels));
        PAD_CHECK(Near(tIntent.fMoveX, 0.0f) && Near(tIntent.fMoveY, 0.0f));
        PAD_CHECK(tPtr.bReleased && !tPtr.bPressed);
    }

    // ResetTouchLogic in game releases pointer and lets the same finger id be reused without up.
    FeedFinger(pLogic, {41, kFingerDown, 1560.0f, 600.0f, 240});
    StepTouchLogic(pLogic, kContextGame, 245, &tIntent, &tPtr);
    PAD_CHECK(tPtr.bPressed);
    ResetTouchLogic(pLogic);
    StepTouchLogic(pLogic, kContextGame, 250, &tIntent, &tPtr);
    PAD_CHECK(tPtr.bReleased && !tPtr.bPressed);
    FeedFinger(pLogic, {41, kFingerDown, 1600.0f, 620.0f, 255});
    StepTouchLogic(pLogic, kContextGame, 260, &tIntent, &tPtr);
    PAD_CHECK(tPtr.bPressed && Near(tPtr.fX, 1600.0f));
    FeedFinger(pLogic, {41, kFingerUp, 1600.0f, 620.0f, 265});
    StepTouchLogic(pLogic, kContextGame, 270, &tIntent, &tPtr);
    PAD_CHECK(tPtr.bReleased);

    // bControls switched off with control finger and pointer finger down: lifts control, keeps pointer.
    StepTouchLogic(pLogic, kContextGame, 300, &tIntent, &tPtr);
    FeedFinger(pLogic, {36, kFingerDown, pMap->fX, pMap->fY, 310});
    FeedFinger(pLogic, {37, kFingerDown, 1560.0f, 600.0f, 315});
    StepTouchLogic(pLogic, kContextGame, 320, &tIntent, &tPtr);
    PAD_CHECK(IsDown(tIntent, kCmdMap) && tPtr.bPressed);

    SetTouchLayout(pLogic, MakePhoneWideLayout(false));
    PAD_CHECK(ListTouchControls(pLogic, aCtrls, kMaxTouchControls) == 0);
    StepTouchLogic(pLogic, kContextGame, 330, &tIntent, &tPtr);
    PAD_CHECK(IsReleased(tIntent, kCmdMap) && !IsDown(tIntent, kCmdMap));
    PAD_CHECK(tPtr.bActive && !tPtr.bReleased);

    FeedFinger(pLogic, {37, kFingerUp, 1560.0f, 600.0f, 340});
    StepTouchLogic(pLogic, kContextGame, 345, &tIntent, &tPtr);
    PAD_CHECK(tPtr.bReleased);

    DestroyTouchLogic(pLogic);
}

// The Item button while every item is shown for a moment: lit and "All", without a finger on it. Nothing else changes.
static void TestAllLabelsButton() {
    TouchLogic* pLogic = CreateTouchLogic();
    SetTouchLayout(pLogic, MakePhoneWideLayout());
    Intent tIntent = {};
    TouchPointer tPtr = {};
    StepTouchLogic(pLogic, kContextGame, 0, &tIntent, &tPtr);
    TouchControl aRest[kMaxTouchControls], aAll[kMaxTouchControls];
    const int nRest = ListTouchControls(pLogic, aRest, kMaxTouchControls);
    SetLabelsState(kLabelsAll);
    const int nAll = ListTouchControls(pLogic, aAll, kMaxTouchControls);
    PAD_CHECK(nAll == nRest);
    for (int i = 0; i < nAll && i < nRest; i++) {
        const bool bItem = aAll[i].eCommand == kCmdItemLabels;
        PAD_CHECK(!strcmp(aAll[i].szLabel, bItem ? "All" : aRest[i].szLabel) && !aAll[i].bFinger);
        PAD_CHECK(aAll[i].bPressed == (bItem || aRest[i].bPressed));
        PAD_CHECK(aAll[i].nId == aRest[i].nId && Near(aAll[i].fX, aRest[i].fX) && Near(aAll[i].fHalfWidth, aRest[i].fHalfWidth));
    }
    for (const LabelsState eState : {kLabelsOff, kLabelsFiltered}) {
        SetLabelsState(eState);
        const TouchControl* pItem = FindByCmd(aAll, ListTouchControls(pLogic, aAll, kMaxTouchControls), kCmdItemLabels);
        PAD_CHECK(pItem && !strcmp(pItem->szLabel, "Item") && !pItem->bPressed);
    }
    DestroyTouchLogic(pLogic);
}

// nCancelled: the releases nobody made, each reported once and together with its release.
static void TestCancelledReleases() {
    TouchLogic* pLogic = CreateTouchLogic();
    SetTouchLayout(pLogic, MakePhoneWideLayout());
    Intent tIntent = {};
    TouchPointer tPtr = {};
    StepTouchLogic(pLogic, kContextGame, 0, &tIntent, &tPtr);
    TouchControl aCtrls[kMaxTouchControls];
    const int nCtrls = ListTouchControls(pLogic, aCtrls, kMaxTouchControls);
    const TouchControl* pItem = FindByCmd(aCtrls, nCtrls, kCmdItemLabels);
    const TouchControl* pSecond = FindByCmd(aCtrls, nCtrls, kCmdSecondBar);
    PAD_CHECK(pItem && pSecond);
    if (!pItem || !pSecond) {
        DestroyTouchLogic(pLogic);
        return;
    }
    const uint64_t nItem = CommandBit(kCmdItemLabels);
    const uint64_t nSecond = CommandBit(kCmdSecondBar);
    const float fX = pItem->fX, fY = pItem->fY;
    auto Down = [&](uint64_t nId) { FeedFinger(pLogic, {nId, kFingerDown, fX, fY, 0}); };
    auto Up = [&](uint64_t nId, FingerPhase ePhase = kFingerUp) { FeedFinger(pLogic, {nId, ePhase, fX, fY, 0}); };
    auto Step = [&](Context eContext = kContextGame) {
        StepTouchLogic(pLogic, eContext, 0, &tIntent, &tPtr);
        PAD_CHECK((tIntent.nCancelled & ~tIntent.nReleased) == 0);
    };
    auto Gives = [&](uint64_t nReleased, uint64_t nCancelled) {
        return tIntent.nReleased == nReleased && tIntent.nCancelled == nCancelled;
    };

    // Let go: not cancelled, also with a reset right behind it in the same step.
    Down(1), Step(), Up(1), Step();
    PAD_CHECK(Gives(nItem, 0));
    Down(1), Step(), Up(1), ResetTouchLogic(pLogic), Step();
    PAD_CHECK(Gives(nItem, 0));

    // The same with a context change and with the controls switched off.
    Down(1), Step(), Up(1), Step(kContextMenu);
    PAD_CHECK(Gives(nItem, 0));
    Step();
    Down(1), Step(), Up(1), SetTouchLayout(pLogic, MakePhoneWideLayout(false)), Step();
    PAD_CHECK(Gives(nItem, 0));
    SetTouchLayout(pLogic, MakePhoneWideLayout()), Step();

    // Focus lost while held, and only once.
    Down(1), Step(), ResetTouchLogic(pLogic), Step();
    PAD_CHECK(Gives(nItem, nItem));
    Step();
    PAD_CHECK(Gives(0, 0));
    // The next use of the button is an ordinary one.
    Down(1), Step(), Up(1), Step();
    PAD_CHECK(Gives(nItem, 0));

    // Android takes the finger away; the second finger on the control keeps it down.
    Down(1), Down(2), Step(), Up(1, kFingerCancel), Step();
    PAD_CHECK(Gives(0, 0) && tIntent.nDown == nItem);
    Up(2, kFingerCancel), Step();
    PAD_CHECK(Gives(nItem, nItem));

    // Down and taken away within one step: the press comes first, then the cancelled release.
    Down(1), Up(1, kFingerCancel), Step();
    PAD_CHECK(tIntent.nPressed == nItem && Gives(0, 0));
    Step();
    PAD_CHECK(Gives(nItem, nItem));

    // Taken away and touched again in one step: that release was taken away, the next one is let go.
    Down(1), Step(), Up(1, kFingerCancel), Down(1), Step();
    PAD_CHECK(Gives(nItem, nItem) && tIntent.nPressed == nItem && tIntent.nDown == nItem);
    Up(1), Step();
    PAD_CHECK(Gives(nItem, 0));

    // The same with a down whose up was lost: a cancel and a new down.
    Down(1), Step(), Down(1), Step();
    PAD_CHECK(Gives(nItem, nItem) && tIntent.nPressed == nItem && tIntent.nDown == nItem);
    Up(1), Step();
    PAD_CHECK(Gives(nItem, 0) && tIntent.nDown == 0);

    // Taken away, then tapped again, all before a step: the last release is the tap's.
    Down(1), Step(), Up(1, kFingerCancel), Down(1), Up(1), Step();
    PAD_CHECK(Gives(nItem, nItem));
    while (tIntent.nDown != 0 || tIntent.nPressed != 0) {
        Step();
    }
    PAD_CHECK(Gives(nItem, 0));

    // Down and taken away, then a reset before any step: nothing was reported, so nothing is left over for the next use.
    Down(1), Up(1, kFingerCancel), ResetTouchLogic(pLogic), Step();
    PAD_CHECK(tIntent.nPressed == 0 && Gives(0, 0));
    Down(1), Step(), Up(1), Step();
    PAD_CHECK(Gives(nItem, 0));

    // A context change takes the held button and the latch.
    FeedFinger(pLogic, {3, kFingerDown, pSecond->fX, pSecond->fY, 0});
    FeedFinger(pLogic, {3, kFingerUp, pSecond->fX, pSecond->fY, 0});
    Down(1), Step();
    PAD_CHECK(tIntent.nDown == (nItem | nSecond));
    Step(kContextMenu);
    PAD_CHECK(Gives(nItem | nSecond, nItem | nSecond));
    Up(1), Step(), Step();
    PAD_CHECK(Gives(0, 0));

    // A latch tapped off is let go; the controls going away take what is held.
    for (int i = 0; i < 2; ++i) {
        FeedFinger(pLogic, {3, kFingerDown, pSecond->fX, pSecond->fY, 0});
        FeedFinger(pLogic, {3, kFingerUp, pSecond->fX, pSecond->fY, 0});
        Step();
    }
    PAD_CHECK(Gives(nSecond, 0));
    Down(1), Step(), SetTouchLayout(pLogic, MakePhoneWideLayout(false)), Step();
    PAD_CHECK(Gives(nItem, nItem));
    DestroyTouchLogic(pLogic);
}

// Nothing walks on after the stick's finger was taken away.
static void TestStickStops() {
    const float fX = 200.0f, fY = 1000.0f;
    for (int nCase = 0; nCase < 4; ++nCase) {
        TouchLogic* pLogic = CreateTouchLogic();
        SetTouchLayout(pLogic, MakePhoneWideLayout());
        Intent tIntent = {};
        TouchPointer tPtr = {};
        StepTouchLogic(pLogic, kContextGame, 0, &tIntent, &tPtr);
        FeedFinger(pLogic, {1, kFingerDown, fX, fY, 0});
        FeedFinger(pLogic, {1, kFingerMove, fX + 100.0f, fY - 100.0f, 0});
        StepTouchLogic(pLogic, kContextGame, 0, &tIntent, &tPtr);
        PAD_CHECK(tIntent.fMoveX > 0.0f && tIntent.fMoveY < 0.0f);

        Context eContext = kContextGame;
        if (nCase == 0) {
            ResetTouchLogic(pLogic);  // focus loss
        } else if (nCase == 1) {
            eContext = kContextMenu;
        } else if (nCase == 2) {
            SetTouchLayout(pLogic, MakePhoneWideLayout(false));
        } else {
            FeedFinger(pLogic, {1, kFingerDown, fX, fY, 0});  // its up was lost: from the new place, at rest
        }
        StepTouchLogic(pLogic, eContext, 0, &tIntent, &tPtr);
        PAD_CHECK(tIntent.fMoveX == 0.0f && tIntent.fMoveY == 0.0f);
        // Back in the game with the controls on, and the finger still down.
        SetTouchLayout(pLogic, MakePhoneWideLayout());
        StepTouchLogic(pLogic, kContextGame, 0, &tIntent, &tPtr);
        PAD_CHECK(tIntent.fMoveX == 0.0f && tIntent.fMoveY == 0.0f);
        DestroyTouchLogic(pLogic);
    }
}

// The controls switched off by the player: Esc and the gear stay in menus, and nothing in the game.
static void TestMenuKeysOnly() {
    TouchLogic* pLogic = CreateTouchLogic();
    TouchLayout tL = MakePhoneWideLayout();
    SetTouchLayout(pLogic, tL);
    Intent tIntent = {};
    TouchPointer tPtr = {};
    TouchControl aCtrls[kMaxTouchControls], aAll[kMaxTouchControls];
    auto Step = [&](Context eContext) {
        StepTouchLogic(pLogic, eContext, 0, &tIntent, &tPtr);
        return ListTouchControls(pLogic, aCtrls, kMaxTouchControls);
    };
    Step(kContextMenu);
    const int nAll = ListTouchControls(pLogic, aAll, kMaxTouchControls);
    const TouchControl* pShift = FindByCmd(aAll, nAll, kCmdMenuShift);
    PAD_CHECK(pShift && nAll == 3);

    // Held in the game as they go off.
    Step(kContextGame);
    const TouchControl* pMap = FindByCmd(aCtrls, ListTouchControls(pLogic, aCtrls, kMaxTouchControls), kCmdMap);
    PAD_CHECK(pMap && FeedFinger(pLogic, {1, kFingerDown, pMap->fX, pMap->fY, 0}));
    Step(kContextGame);
    tL.bControls = false;
    tL.bMenuKeys = true;
    SetTouchLayout(pLogic, tL);
    PAD_CHECK(Step(kContextGame) == 0);
    PAD_CHECK(tIntent.nReleased == CommandBit(kCmdMap) && tIntent.nCancelled == tIntent.nReleased);
    PAD_CHECK(!FeedFinger(pLogic, {2, kFingerDown, 200.0f, 1000.0f, 0}));  // no stick either
    FeedFinger(pLogic, {1, kFingerUp, 0.0f, 0.0f, 0});
    FeedFinger(pLogic, {2, kFingerUp, 0.0f, 0.0f, 0});

    const int nKeys = Step(kContextMenu);
    PAD_CHECK(nKeys == 2 && !FindByCmd(aCtrls, nKeys, kCmdMenuShift));
    for (Command eCommand : {kCmdMenuBack, kCmdMenuRemap}) {
        const TouchControl* pKey = FindByCmd(aCtrls, nKeys, eCommand);
        const TouchControl* pOld = FindByCmd(aAll, nAll, eCommand);
        PAD_CHECK(pKey && pOld && pKey->fX == pOld->fX && pKey->fY == pOld->fY);
        if (pKey) {
            const float fX = pKey->fX, fY = pKey->fY;
            PAD_CHECK(FeedFinger(pLogic, {3, kFingerDown, fX, fY, 0}));
            SetTouchLayout(pLogic, tL);
            Step(kContextMenu);
            PAD_CHECK(tIntent.nPressed == CommandBit(eCommand));
            FeedFinger(pLogic, {3, kFingerUp, fX, fY, 0});
            Step(kContextMenu);
            PAD_CHECK(tIntent.nReleased == CommandBit(eCommand) && tIntent.nCancelled == 0);
        }
    }
    if (pShift) {
        PAD_CHECK(!FeedFinger(pLogic, {4, kFingerDown, pShift->fX, pShift->fY, 0}));
        FeedFinger(pLogic, {4, kFingerUp, pShift->fX, pShift->fY, 0});
    }
    // Switched off on a menu's own screen, with Shift latched: Shift is let go with the control that could.
    tL.bControls = true;
    tL.bMenuKeys = false;
    SetTouchLayout(pLogic, tL);
    if (pShift) {
        FeedFinger(pLogic, {6, kFingerDown, pShift->fX, pShift->fY, 0});
        FeedFinger(pLogic, {6, kFingerUp, pShift->fX, pShift->fY, 0});
    }
    Step(kContextMenu);
    PAD_CHECK(tIntent.nDown == CommandBit(kCmdMenuShift));
    tL.bControls = false;
    tL.bMenuKeys = true;
    SetTouchLayout(pLogic, tL);
    Step(kContextMenu);
    PAD_CHECK(tIntent.nDown == 0 && tIntent.nCancelled == CommandBit(kCmdMenuShift));

    // Another device takes over: none are left, and none are hit.
    tL.bMenuKeys = false;
    SetTouchLayout(pLogic, tL);
    PAD_CHECK(Step(kContextMenu) == 0);
    for (int i = 0; i < nAll; ++i) {
        PAD_CHECK(!FeedFinger(pLogic, {5, kFingerDown, aAll[i].fX, aAll[i].fY, 0}));
        FeedFinger(pLogic, {5, kFingerUp, aAll[i].fX, aAll[i].fY, 0});
    }
    DestroyTouchLogic(pLogic);
}

// A latch is pressed without a finger, and only a finger keeps the other devices out.
static void TestFingerAndLatch() {
    TouchLogic* pLogic = CreateTouchLogic();
    SetTouchLayout(pLogic, MakePhoneWideLayout());
    Intent tIntent = {};
    TouchPointer tPtr = {};
    TouchControl aCtrls[kMaxTouchControls];
    for (Context eContext : {kContextGame, kContextMenu}) {
        const Command eLatch = eContext == kContextGame ? kCmdSecondBar : kCmdMenuShift;
        StepTouchLogic(pLogic, eContext, 0, &tIntent, &tPtr);
        auto Look = [&] { return FindByCmd(aCtrls, ListTouchControls(pLogic, aCtrls, kMaxTouchControls), eLatch); };
        const TouchControl* pLatch = Look();
        PAD_CHECK(pLatch && !pLatch->bPressed && !pLatch->bFinger);
        if (!pLatch) {
            continue;
        }
        const float fX = pLatch->fX, fY = pLatch->fY;
        FeedFinger(pLogic, {1, kFingerDown, fX, fY, 0});
        pLatch = Look();
        PAD_CHECK(pLatch && pLatch->bPressed && pLatch->bFinger);
        FeedFinger(pLogic, {1, kFingerUp, fX, fY, 0});
        pLatch = Look();
        PAD_CHECK(pLatch && pLatch->bPressed && !pLatch->bFinger);
        ResetTouchLogic(pLogic);
        pLatch = Look();
        PAD_CHECK(pLatch && !pLatch->bPressed);
    }
    StepTouchLogic(pLogic, kContextGame, 0, &tIntent, &tPtr);
    FeedFinger(pLogic, {2, kFingerDown, 200.0f, 1000.0f, 0});
    StepTouchLogic(pLogic, kContextGame, 400, &tIntent, &tPtr);
    const TouchControl* pStick = FindByShape(aCtrls, ListTouchControls(pLogic, aCtrls, kMaxTouchControls), kTouchStick);
    PAD_CHECK(pStick && pStick->bFinger);
    DestroyTouchLogic(pLogic);
}

static void TestMenuPointerAndBlackBars() {
    TouchLogic* pLogic = CreateTouchLogic();
    const TouchLayout tL = MakePhoneWideLayout();
    SetTouchLayout(pLogic, tL);
    Intent tIntent = {};
    TouchPointer tPtr = {};
    StepTouchLogic(pLogic, kContextMenu, 0, &tIntent, &tPtr);

    // Tap under 400 ms (399 ms) without moving > 2.5 mm -> bClick.
    FeedFinger(pLogic, {40, kFingerDown, 1500.0f, 700.0f, 1000});
    StepTouchLogic(pLogic, kContextMenu, 1200, &tIntent, &tPtr);
    PAD_CHECK(tPtr.bActive && !tPtr.bClick && !tPtr.bRightClick);
    FeedFinger(pLogic, {40, kFingerMove, 1500.0f + 1.5f * tL.fPixelsPerMm, 700.0f, 1300});
    FeedFinger(pLogic, {40, kFingerUp, 1500.0f + 1.5f * tL.fPixelsPerMm, 700.0f, 1399});
    StepTouchLogic(pLogic, kContextMenu, 1399, &tIntent, &tPtr);
    PAD_CHECK(tPtr.bActive && tPtr.bClick && !tPtr.bRightClick);

    StepTouchLogic(pLogic, kContextMenu, 1410, &tIntent, &tPtr);
    PAD_CHECK(!tPtr.bActive && !tPtr.bClick && !tPtr.bRightClick);

    // Long press: 399 ms -> no right click; 400 ms -> bRightClick once; release -> nothing.
    FeedFinger(pLogic, {41, kFingerDown, 1600.0f, 700.0f, 2000});
    StepTouchLogic(pLogic, kContextMenu, 2399, &tIntent, &tPtr);
    PAD_CHECK(tPtr.bActive && !tPtr.bRightClick && !tPtr.bClick);
    StepTouchLogic(pLogic, kContextMenu, 2400, &tIntent, &tPtr);
    PAD_CHECK(tPtr.bActive && tPtr.bRightClick && !tPtr.bClick);
    StepTouchLogic(pLogic, kContextMenu, 2500, &tIntent, &tPtr);
    PAD_CHECK(tPtr.bActive && !tPtr.bRightClick && !tPtr.bClick);
    FeedFinger(pLogic, {41, kFingerUp, 1600.0f, 700.0f, 2600});
    StepTouchLogic(pLogic, kContextMenu, 2600, &tIntent, &tPtr);
    PAD_CHECK(!tPtr.bClick && !tPtr.bRightClick);

    // Moving further than 2.5 mm disables both click and right-click, even if moving back.
    FeedFinger(pLogic, {42, kFingerDown, 1600.0f, 700.0f, 3000});
    FeedFinger(pLogic, {42, kFingerMove, 1600.0f + 3.0f * tL.fPixelsPerMm, 700.0f, 3100});
    FeedFinger(pLogic, {42, kFingerMove, 1600.0f, 700.0f, 3150});
    StepTouchLogic(pLogic, kContextMenu, 3500, &tIntent, &tPtr);
    PAD_CHECK(tPtr.bActive && !tPtr.bRightClick && !tPtr.bClick);
    FeedFinger(pLogic, {42, kFingerUp, 1600.0f, 700.0f, 3550});
    StepTouchLogic(pLogic, kContextMenu, 3550, &tIntent, &tPtr);
    PAD_CHECK(!tPtr.bClick && !tPtr.bRightClick);

    // Start on black bar (x = 100 < rcPicture.nLeft 278, not on any control): ignored, does not block real pointer.
    PAD_CHECK(!FeedFinger(pLogic, {43, kFingerDown, 100.0f, 700.0f, 4000}));
    StepTouchLogic(pLogic, kContextMenu, 4010, &tIntent, &tPtr);
    PAD_CHECK(!tPtr.bActive);

    // Second finger inside rcPicture STILL becomes pointer because black-bar finger was ignored.
    PAD_CHECK(!FeedFinger(pLogic, {44, kFingerDown, 1500.0f, 700.0f, 4020}));
    // Third finger inside rcPicture is ignored while pointer 44 is held.
    PAD_CHECK(!FeedFinger(pLogic, {45, kFingerDown, 1800.0f, 700.0f, 4030}));
    StepTouchLogic(pLogic, kContextMenu, 4040, &tIntent, &tPtr);
    PAD_CHECK(tPtr.bActive && Near(tPtr.fX, 1500.0f));

    // Sliding finger 44 from rcPicture onto the left black bar keeps tracking it!
    FeedFinger(pLogic, {44, kFingerMove, 50.0f, 700.0f, 4050});
    StepTouchLogic(pLogic, kContextMenu, 4060, &tIntent, &tPtr);
    PAD_CHECK(tPtr.bActive && Near(tPtr.fX, 50.0f) && Near(tPtr.fY, 700.0f));

    // Lifting pointer 44 does NOT promote finger 45 (ignored until it lifts).
    FeedFinger(pLogic, {44, kFingerUp, 50.0f, 700.0f, 4070});
    StepTouchLogic(pLogic, kContextMenu, 4075, &tIntent, &tPtr);
    FeedFinger(pLogic, {45, kFingerMove, 1820.0f, 700.0f, 4080});
    StepTouchLogic(pLogic, kContextMenu, 4090, &tIntent, &tPtr);
    PAD_CHECK(!tPtr.bActive);

    FeedFinger(pLogic, {43, kFingerUp, 100.0f, 700.0f, 4100});
    FeedFinger(pLogic, {45, kFingerUp, 1820.0f, 700.0f, 4100});

    // Game context: start on right black bar (no control) is ignored; slide from picture onto bar stays active.
    StepTouchLogic(pLogic, kContextGame, 4200, &tIntent, &tPtr);
    PAD_CHECK(!FeedFinger(pLogic, {46, kFingerDown, 3050.0f, 1400.0f, 4210}));
    StepTouchLogic(pLogic, kContextGame, 4215, &tIntent, &tPtr);
    PAD_CHECK(!tPtr.bActive && !tPtr.bPressed);
    PAD_CHECK(!FeedFinger(pLogic, {47, kFingerDown, 1600.0f, 700.0f, 4220}));
    StepTouchLogic(pLogic, kContextGame, 4225, &tIntent, &tPtr);
    PAD_CHECK(tPtr.bActive && tPtr.bPressed);
    FeedFinger(pLogic, {47, kFingerMove, 3090.0f, 700.0f, 4230});
    StepTouchLogic(pLogic, kContextGame, 4235, &tIntent, &tPtr);
    PAD_CHECK(tPtr.bActive && !tPtr.bPressed && !tPtr.bReleased && Near(tPtr.fX, 3090.0f));
    FeedFinger(pLogic, {47, kFingerUp, 3090.0f, 700.0f, 4240});
    StepTouchLogic(pLogic, kContextGame, 4245, &tIntent, &tPtr);
    PAD_CHECK(tPtr.bActive && tPtr.bReleased && Near(tPtr.fX, 3090.0f));
    FeedFinger(pLogic, {46, kFingerUp, 3050.0f, 1400.0f, 4250});

    DestroyTouchLogic(pLogic);
}

static void TestBadInput() {
    TouchLogic* pLogic = CreateTouchLogic();
    Intent tIntent = {};
    TouchPointer tPtr = {};

    // Zero-size and NaN layouts must be harmless.
    TouchLayout tZero = {};
    SetTouchLayout(pLogic, tZero);
    StepTouchLogic(pLogic, kContextGame, 0, &tIntent, &tPtr);
    TouchControl aCtrls[kMaxTouchControls];
    PAD_CHECK(ListTouchControls(pLogic, aCtrls, kMaxTouchControls) == 0);

    TouchLayout tNan = MakePhoneWideLayout();
    tNan.fScale = NAN;
    SetTouchLayout(pLogic, tNan);
    PAD_CHECK(ListTouchControls(pLogic, aCtrls, kMaxTouchControls) == 0);

    SetTouchLayout(pLogic, MakePhoneWideLayout());
    StepTouchLogic(pLogic, kContextGame, 10, &tIntent, &tPtr);

    // NaN coordinates on down/move/up.
    PAD_CHECK(!FeedFinger(pLogic, {100, kFingerDown, NAN, 100.0f, 10}));
    PAD_CHECK(!FeedFinger(pLogic, {100, kFingerMove, 100.0f, INFINITY, 15}));
    PAD_CHECK(!FeedFinger(pLogic, {100, kFingerUp, NAN, NAN, 20}));

    // Unknown finger ids on move/up/cancel.
    PAD_CHECK(!FeedFinger(pLogic, {999, kFingerMove, 500.0f, 500.0f, 25}));
    PAD_CHECK(!FeedFinger(pLogic, {999, kFingerUp, 500.0f, 500.0f, 30}));
    PAD_CHECK(!FeedFinger(pLogic, {999, kFingerCancel, 500.0f, 500.0f, 35}));

    // A second down of the same id is a new touch at its place, and NaN on move and on up still lifts it cleanly.
    PAD_CHECK(!FeedFinger(pLogic, {101, kFingerDown, 1560.0f, 600.0f, 40}));
    PAD_CHECK(!FeedFinger(pLogic, {101, kFingerDown, 1660.0f, 600.0f, 45}));
    StepTouchLogic(pLogic, kContextGame, 50, &tIntent, &tPtr);
    PAD_CHECK(tPtr.bPressed && Near(tPtr.fX, 1660.0f));
    FeedFinger(pLogic, {101, kFingerMove, NAN, 600.0f, 55});
    FeedFinger(pLogic, {101, kFingerUp, NAN, NAN, 60});
    StepTouchLogic(pLogic, kContextGame, 65, &tIntent, &tPtr);
    PAD_CHECK(tPtr.bReleased && Near(tPtr.fX, 1660.0f));

    // More fingers than slots (32 fingers at once) must be harmless.
    for (uint64_t f = 200; f < 232; ++f) {
        FeedFinger(pLogic, {f, kFingerDown, 1560.0f + (float)(f - 200), 600.0f, 100 + f});
    }
    StepTouchLogic(pLogic, kContextGame, 400, &tIntent, &tPtr);
    PAD_CHECK(tPtr.bPressed);
    for (uint64_t f = 200; f < 232; ++f) {
        FeedFinger(pLogic, {f, kFingerUp, 1560.0f, 600.0f, 500 + f});
    }
    StepTouchLogic(pLogic, kContextGame, 600, &tIntent, &tPtr);
    PAD_CHECK(tPtr.bReleased);

    DestroyTouchLogic(pLogic);
}

// One logic, its last step's output and the time: what the tap, gear and slot tests drive.
struct Rig {
    TouchLogic* pLogic = CreateTouchLogic();
    Intent tIntent = {};
    TouchPointer tPtr = {};
    TouchControl aCtrls[kMaxTouchControls] = {};
    int nCtrls = 0;
    uint64_t nNow = 1000;
    Context eContext = kContextGame;

    explicit Rig(const TouchLayout& tLayout, Context eStart = kContextGame) : eContext(eStart) {
        SetTouchLayout(pLogic, tLayout);
        Step();
    }
    ~Rig() {
        DestroyTouchLogic(pLogic);
    }
    void Step(uint64_t nAfterMs = 16) {
        nNow += nAfterMs;
        StepTouchLogic(pLogic, eContext, nNow, &tIntent, &tPtr);
        nCtrls = ListTouchControls(pLogic, aCtrls, kMaxTouchControls);
    }
    bool Down(uint64_t nId, float fX, float fY) {
        return FeedFinger(pLogic, {nId, kFingerDown, fX, fY, nNow});
    }
    void Move(uint64_t nId, float fX, float fY) {
        FeedFinger(pLogic, {nId, kFingerMove, fX, fY, nNow});
    }
    void Up(uint64_t nId, float fX, float fY) {
        FeedFinger(pLogic, {nId, kFingerUp, fX, fY, nNow});
    }
    void Cancel(uint64_t nId, float fX, float fY) {
        FeedFinger(pLogic, {nId, kFingerCancel, fX, fY, nNow});
    }
    void Layout(const TouchLayout& tLayout) {
        SetTouchLayout(pLogic, tLayout);
        nCtrls = ListTouchControls(pLogic, aCtrls, kMaxTouchControls);
    }
    const TouchControl* Find(Command eCommand) const {
        return FindByCmd(aCtrls, nCtrls, eCommand);
    }
    bool Stick() const {
        return FindByShape(aCtrls, nCtrls, kTouchStick) != nullptr;
    }
    bool Still() const {
        return tIntent.fMoveX == 0.0f && tIntent.fMoveY == 0.0f;
    }
    bool NoPointer() const {
        return !tPtr.bActive && !tPtr.bPressed && !tPtr.bReleased && !tPtr.bClick && !tPtr.bRightClick;
    }
    // The next two steps are a press at the point and then its release, and then nothing.
    bool Tapped(float fX, float fY) {
        Step();
        bool bOk = tPtr.bActive && tPtr.bPressed && !tPtr.bReleased && Near(tPtr.fX, fX) && Near(tPtr.fY, fY) && Still();
        Step();
        bOk = bOk && tPtr.bActive && !tPtr.bPressed && tPtr.bReleased && Near(tPtr.fX, fX) && Near(tPtr.fY, fY) && Still();
        Step();
        return bOk && NoPointer() && Still() && !Stick();
    }
    // Two steps with nothing from the pointer or the stick.
    bool Silent() {
        bool bOk = true;
        for (int i = 0; i < 2; ++i) {
            Step();
            bOk = bOk && NoPointer() && Still() && !Stick();
        }
        return bOk;
    }
};

// A finger in the stick's zone that lifts soon and in place is a tap in the world; only a drag or a hold makes the stick.
static void TestStickZoneTap() {
    const TouchLayout tL = MakePhoneWideLayout();
    const float fMm = tL.fPixelsPerMm;
    const float fX = 700.0f, fY = 1000.0f;    // in the zone and in the picture
    const float fPx = 1600.0f, fPy = 600.0f;  // a pointer finger elsewhere

    {
        Rig t(tL);
        PAD_CHECK(t.Down(1, fX, fY));
        PAD_CHECK(t.Silent());  // undecided: nothing yet, and no ring
        t.Up(1, fX, fY);
        PAD_CHECK(t.Tapped(fX, fY));
        // Down and up before any step, and with a finger that trembles: at the landing point.
        t.Down(2, fX, fY);
        t.Move(2, fX + 1.5f * fMm, fY);
        t.Up(2, fX + 1.0f * fMm, fY);
        PAD_CHECK(t.Tapped(fX, fY));
        // Just short of a hold.
        t.Down(3, fX, fY);
        t.Step(249);
        PAD_CHECK(!t.Stick() && t.NoPointer());
        t.nNow -= 1;
        t.Up(3, fX, fY);
        PAD_CHECK(t.Tapped(fX, fY));
    }
    {
        // A drag is the stick at once, anchored where the finger landed, and never a tap.
        Rig t(tL);
        t.Down(1, fX, fY);
        t.Move(1, fX + 3.0f * fMm, fY);
        t.Step(1);
        PAD_CHECK(t.Stick() && t.tIntent.fMoveX > 0.0f && t.NoPointer());
        const TouchControl* pStick = FindByShape(t.aCtrls, t.nCtrls, kTouchStick);
        PAD_CHECK(pStick && Near(pStick->fX, fX) && Near(pStick->fY, fY) && pStick->bFinger);
        t.Move(1, fX, fY);  // back to where it began: still the stick
        t.Up(1, fX, fY);
        PAD_CHECK(t.Silent());
    }
    {
        // A hold is the stick at rest.
        Rig t(tL);
        t.Down(1, fX, fY);
        t.Step(250);
        PAD_CHECK(t.Stick() && t.Still() && t.NoPointer());
        t.Up(1, fX, fY);
        PAD_CHECK(t.Silent());
        // Held but lifted before any step saw it, and swiped away without a move event: neither taps.
        t.Down(2, fX, fY);
        t.nNow += 300;
        t.Up(2, fX, fY);
        PAD_CHECK(t.Silent());
        t.Down(3, fX, fY);
        t.Up(3, fX + 10.0f * fMm, fY);
        PAD_CHECK(t.Silent());
    }
    {
        // A cancelled finger never taps.
        Rig t(tL);
        t.Down(1, fX, fY);
        t.Cancel(1, fX, fY);
        PAD_CHECK(t.Silent());
        t.Down(1, fX, fY);
        t.Step();
        t.Cancel(1, fX, fY);
        PAD_CHECK(t.Silent());
        // Nor one whose up was lost; the new touch is a tap of its own.
        t.Down(1, fX, fY);
        t.Down(1, fX + 100.0f, fY);
        PAD_CHECK(t.Silent());
        t.Up(1, fX + 100.0f, fY);
        PAD_CHECK(t.Tapped(fX + 100.0f, fY));
    }
    {
        // Another finger is the pointer: the tap is dropped, also when that one lifts first.
        Rig t(tL);
        t.Down(1, fPx, fPy);
        t.Step();
        t.Down(2, fX, fY);
        t.Up(2, fX, fY);
        t.Step();
        PAD_CHECK(t.tPtr.bActive && !t.tPtr.bPressed && !t.tPtr.bReleased && Near(t.tPtr.fX, fPx));
        t.Down(3, fX, fY);
        t.Up(1, fPx, fPy);
        t.Step();
        PAD_CHECK(t.tPtr.bReleased && !t.tPtr.bPressed);
        t.Up(3, fX, fY);
        PAD_CHECK(t.Silent());
    }
    {
        // A second finger while the first is undecided, in the zone too, is the pointer and drops the first one's tap.
        Rig t(tL);
        t.Down(1, fX, fY);
        PAD_CHECK(!t.Down(2, fX + 200.0f, fY));
        t.Step();
        PAD_CHECK(t.tPtr.bPressed && Near(t.tPtr.fX, fX + 200.0f));
        t.Up(1, fX, fY);
        t.Step();
        PAD_CHECK(!t.tPtr.bPressed && !t.tPtr.bReleased && Near(t.tPtr.fX, fX + 200.0f));
        t.Up(2, fX + 200.0f, fY);
        t.Step();
        PAD_CHECK(t.tPtr.bReleased);
        PAD_CHECK(t.Silent());
        // The second one taken away before it was reported: nothing of it is left, and the first still taps.
        t.Down(1, fX, fY);
        t.Down(2, fPx, fPy);
        t.Cancel(2, fPx, fPy);
        t.Up(1, fX, fY);
        PAD_CHECK(t.Tapped(fX, fY));
    }
    {
        // The second finger on a button does not: the tap goes through, and the button works.
        Rig t(tL);
        const TouchControl* pBelt = t.Find(kCmdBelt1);
        PAD_CHECK(pBelt != nullptr);
        if (pBelt) {
            const float fBx = pBelt->fX, fBy = pBelt->fY;
            t.Down(1, fX, fY);
            t.Down(2, fBx, fBy);
            t.Up(1, fX, fY);
            t.Step();
            PAD_CHECK(IsPressed(t.tIntent, kCmdBelt1) && t.tPtr.bPressed && Near(t.tPtr.fX, fX));
            t.Up(2, fBx, fBy);
            t.Step();
            PAD_CHECK(IsReleased(t.tIntent, kCmdBelt1) && t.tPtr.bReleased);
        }
    }
    {
        // A finger on the bar part of the zone has nothing in the world under it.
        Rig t(tL);
        PAD_CHECK(t.Down(1, 120.0f, 1100.0f));
        t.Up(1, 120.0f, 1100.0f);
        PAD_CHECK(t.Silent());
    }
    // Taken away while undecided, and lifted or dragged before it could count as a hold.
    for (int nCase = 0; nCase < 6; ++nCase) {
        Rig t(tL);
        t.Down(1, fX, fY);
        if (nCase % 3 == 0) {
            ResetTouchLogic(t.pLogic);
        } else if (nCase % 3 == 1) {
            t.eContext = kContextMenu;
            t.Step();
        } else {
            t.Layout(MakePhoneWideLayout(false));
        }
        if (nCase >= 3) {
            t.Move(1, fX + 3.0f * fMm, fY);
            t.Step();
            PAD_CHECK(t.NoPointer() && t.Still() && !t.Stick());
        }
        t.Up(1, fX, fY);
        PAD_CHECK(t.Silent());
    }
    // The same, seen only after the time of a hold.
    for (int nCase = 0; nCase < 3; ++nCase) {
        Rig t(tL);
        t.Down(1, fX, fY);
        if (nCase == 0) {
            ResetTouchLogic(t.pLogic);
        } else if (nCase == 1) {
            t.eContext = kContextMenu;
        } else {
            t.Layout(MakePhoneWideLayout(false));
        }
        t.Step(400);
        PAD_CHECK(t.NoPointer() && t.Still() && !t.Stick());
        t.eContext = kContextGame;
        t.Layout(tL);
        t.Up(1, fX, fY);
        PAD_CHECK(t.Silent());
    }
}

// What the next step's pointer does: a press or a release, at the point.
static bool Presses(Rig& t, float fX, float fY) {
    t.Step();
    return t.tPtr.bActive && t.tPtr.bPressed && !t.tPtr.bReleased && Near(t.tPtr.fX, fX) && Near(t.tPtr.fY, fY);
}
static bool Releases(Rig& t, float fX, float fY) {
    t.Step();
    return t.tPtr.bActive && !t.tPtr.bPressed && t.tPtr.bReleased && Near(t.tPtr.fX, fX) && Near(t.tPtr.fY, fY);
}

// Presses and releases that wait for their step keep their own points, and a cancel takes only its own finger's.
static void TestPointerQueue() {
    const TouchLayout tL = MakePhoneWideLayout();
    const float fX = 700.0f, fY = 1000.0f;    // in the stick's zone
    const float fPx = 1600.0f, fPy = 600.0f;  // elsewhere
    {
        // A zone tap, and another finger down before the tap's step.
        Rig t(tL);
        t.Down(1, fX, fY);
        t.Step();
        t.Up(1, fX, fY);
        t.Down(2, fPx, fPy);
        PAD_CHECK(Presses(t, fX, fY));
        PAD_CHECK(Releases(t, fX, fY));
        PAD_CHECK(Presses(t, fPx, fPy));
        t.Move(2, fPx + 50.0f, fPy);
        t.Step();
        PAD_CHECK(t.tPtr.bActive && !t.tPtr.bPressed && !t.tPtr.bReleased && Near(t.tPtr.fX, fPx + 50.0f));
        t.Up(2, fPx + 50.0f, fPy);
        PAD_CHECK(Releases(t, fPx + 50.0f, fPy));
        PAD_CHECK(t.Silent());
    }
    {
        // (a) The other finger is cancelled before the step: the tap survives.
        Rig t(tL);
        t.Down(1, fX, fY);
        t.Up(1, fX, fY);
        t.Down(2, fPx, fPy);
        t.Cancel(2, fPx, fPy);
        PAD_CHECK(t.Tapped(fX, fY));
    }
    {
        // (b) The same after the tap's press was reported.
        Rig t(tL);
        t.Down(1, fX, fY);
        t.Up(1, fX, fY);
        PAD_CHECK(Presses(t, fX, fY));
        t.Down(2, fPx, fPy);
        t.Cancel(2, fPx, fPy);
        PAD_CHECK(Releases(t, fX, fY));
        PAD_CHECK(t.Silent());
    }
    {
        // (c) Undecided and a tap elsewhere, both lifted within one step: one press at each point.
        Rig t(tL);
        t.Down(1, fX, fY);
        t.Down(2, fPx, fPy);
        t.Up(2, fPx, fPy);
        t.Up(1, fX, fY);
        PAD_CHECK(Presses(t, fPx, fPy));
        PAD_CHECK(Releases(t, fPx, fPy));
        PAD_CHECK(Presses(t, fX, fY));
        PAD_CHECK(Releases(t, fX, fY));
        PAD_CHECK(t.Silent());
    }
    {
        // More taps than the ring holds: the newest are lost whole, and the button ends up.
        Rig t(tL);
        for (int i = 0; i < 10; ++i) {
            t.Down(1, fX + 10.0f * (float)i, fY);
            t.Up(1, fX + 10.0f * (float)i, fY);
        }
        for (int i = 0; i < 4; ++i) {
            PAD_CHECK(Presses(t, fX + 10.0f * (float)i, fY));
            PAD_CHECK(Releases(t, fX + 10.0f * (float)i, fY));
        }
        PAD_CHECK(t.Silent());
        // A finger that is down when the ring is full gets neither press nor release; with room for both it gets both.
        for (int nTaps = 3; nTaps <= 4; ++nTaps) {
            for (int i = 0; i < nTaps; ++i) {
                t.Down(1, fX, fY);
                t.Up(1, fX, fY);
            }
            t.Down(2, fPx, fPy);
            for (int i = 0; i < nTaps; ++i) {
                PAD_CHECK(Presses(t, fX, fY));
                PAD_CHECK(Releases(t, fX, fY));
            }
            if (nTaps == 3) {
                PAD_CHECK(Presses(t, fPx, fPy));
            } else {
                t.Step();
                PAD_CHECK(!t.tPtr.bPressed && !t.tPtr.bReleased);
            }
            t.Up(2, fPx, fPy);
            if (nTaps == 3) {
                PAD_CHECK(Releases(t, fPx, fPy));
            }
            PAD_CHECK(t.Silent());
        }
        // One reported press leaves an odd place free, which takes no new press.
        for (bool bCancel : {true, false}) {
            for (int i = 0; i < 4; ++i) {
                t.Down(1, fX, fY);
                t.Up(1, fX, fY);
            }
            PAD_CHECK(Presses(t, fX, fY));
            t.Down(2, fPx, fPy);
            if (bCancel) {
                t.Cancel(2, fPx, fPy);
            } else {
                t.Up(2, fPx, fPy);
            }
            for (int i = 0; i < 3; ++i) {
                PAD_CHECK(Releases(t, fX, fY));
                PAD_CHECK(Presses(t, fX, fY));
            }
            PAD_CHECK(Releases(t, fX, fY));
            PAD_CHECK(t.Silent());
        }
    }
}

// A release nobody made goes where the pointer was last put; waiting edges go with the screen; a waiting press follows its finger.
static void TestPointerQueueLeftovers() {
    const TouchLayout tL = MakePhoneWideLayout();
    const float fX = 700.0f, fY = 1000.0f;
    for (bool bReset : {false, true}) {
        Rig t(tL);
        t.Down(1, fX, fY);
        t.Up(1, fX, fY);
        PAD_CHECK(Presses(t, fX, fY));
        if (bReset) {
            ResetTouchLogic(t.pLogic);
        } else {
            t.eContext = kContextMenu;
        }
        PAD_CHECK(Releases(t, fX, fY));
        PAD_CHECK(t.Silent());
    }
    {
        // A finger held and moved: the release is where it was moved to.
        Rig t(tL);
        t.Down(1, 1600.0f, 600.0f);
        PAD_CHECK(Presses(t, 1600.0f, 600.0f));
        t.Move(1, 1700.0f, 650.0f);
        t.Step();
        t.eContext = kContextMenu;
        PAD_CHECK(Releases(t, 1700.0f, 650.0f));
    }
    for (bool bGiven : {false, true}) {
        // Two taps waiting as the menu comes: no press of theirs, and at most the one release owed.
        Rig t(tL);
        t.Down(1, fX, fY);
        t.Up(1, fX, fY);
        t.Down(1, fX + 100.0f, fY);
        t.Up(1, fX + 100.0f, fY);
        if (bGiven) {
            PAD_CHECK(Presses(t, fX, fY));
        }
        t.eContext = kContextMenu;
        if (bGiven) {
            PAD_CHECK(Releases(t, fX, fY));
        }
        PAD_CHECK(t.Silent());
    }
    {
        // The finger moved before the press's step: the press is where it is now.
        Rig t(tL);
        t.Down(1, 1600.0f, 600.0f);
        t.Move(1, 1700.0f, 650.0f);
        PAD_CHECK(Presses(t, 1700.0f, 650.0f));
    }
}

static TouchLayout MakeSmallLayout() {
    TouchLayout tL = {};
    tL.nWindowWidth = 800;
    tL.nWindowHeight = 600;
    tL.rcSafe = {0, 0, 800, 600};
    tL.rcPicture = {0, 0, 800, 600};
    tL.fPixelsPerMm = 3.78f;
    tL.fScale = 1.0f;
    tL.bControls = true;
    tL.bGear = true;
    return tL;
}

// The gear is there only with bGear, and Esc and Shift do not move for it.
static void TestGear() {
    TouchLayout tL = MakePhoneWideLayout();
    Rig t(tL, kContextMenu);
    const TouchControl* pGear = t.Find(kCmdMenuRemap);
    const TouchControl* pEsc = t.Find(kCmdMenuBack);
    PAD_CHECK(t.nCtrls == 3 && pGear && pEsc && pGear->eShape == kTouchGear);
    if (!pGear || !pEsc) {
        return;
    }
    const float fGx = pGear->fX, fGy = pGear->fY, fEx = pEsc->fX, fEy = pEsc->fY;

    tL.bGear = false;
    t.Layout(tL);
    PAD_CHECK(t.nCtrls == 2 && !t.Find(kCmdMenuRemap) && t.Find(kCmdMenuShift));
    PAD_CHECK(t.Find(kCmdMenuBack) && t.Find(kCmdMenuBack)->fX == fEx && t.Find(kCmdMenuBack)->fY == fEy);
    PAD_CHECK(!t.Down(1, fGx, fGy));
    t.Step();
    PAD_CHECK(t.tIntent.nPressed == 0);
    t.Up(1, fGx, fGy);
    t.Step();

    // Controls off: Esc alone, with the gear again only with bGear.
    tL.bControls = false;
    tL.bMenuKeys = true;
    t.Layout(tL);
    PAD_CHECK(t.nCtrls == 1 && t.Find(kCmdMenuBack));
    tL.bGear = true;
    t.Layout(tL);
    PAD_CHECK(t.nCtrls == 2 && t.Find(kCmdMenuBack) && t.Find(kCmdMenuRemap));

    // The gear goes while a finger is on it: taken away, Esc under the other finger stays down.
    tL.bControls = true;
    tL.bMenuKeys = false;
    t.Layout(tL);
    t.Down(2, fGx, fGy);
    t.Down(3, fEx, fEy);
    t.Step();
    PAD_CHECK(t.tIntent.nPressed == (CommandBit(kCmdMenuRemap) | CommandBit(kCmdMenuBack)));
    tL.bGear = false;
    t.Layout(tL);
    t.Step();
    PAD_CHECK(t.tIntent.nReleased == CommandBit(kCmdMenuRemap) && t.tIntent.nCancelled == t.tIntent.nReleased);
    PAD_CHECK(t.tIntent.nDown == CommandBit(kCmdMenuBack) && t.NoPointer());
    tL.bGear = true;
    t.Layout(tL);
    t.Step();
    PAD_CHECK(t.tIntent.nPressed == 0 && t.tIntent.nDown == CommandBit(kCmdMenuBack));  // the old finger presses nothing
    t.Up(2, fGx, fGy);
    t.Cancel(3, fEx, fEy);
    t.Step();
    PAD_CHECK(t.tIntent.nReleased == CommandBit(kCmdMenuBack) && t.tIntent.nCancelled == t.tIntent.nReleased);
    t.Down(4, fGx, fGy);
    t.Cancel(4, fGx, fGy);
    t.Step();
    t.Step();
    PAD_CHECK(t.tIntent.nDown == 0);

    // The gear comes under a pointer finger: it stays the pointer. The small window has the gear over the picture.
    TouchLayout tSmall = MakeSmallLayout();
    Rig s(tSmall, kContextMenu);
    const TouchControl* pOver = s.Find(kCmdMenuRemap);
    PAD_CHECK(pOver != nullptr);
    if (!pOver) {
        return;
    }
    const float fSx = pOver->fX, fSy = pOver->fY;
    tSmall.bGear = false;
    s.Layout(tSmall);
    s.Down(1, fSx, fSy);
    tSmall.bGear = true;
    s.Layout(tSmall);
    s.Step();
    PAD_CHECK(s.tIntent.nPressed == 0 && s.tPtr.bActive);
    s.Up(1, fSx, fSy);
    s.Step();
    PAD_CHECK(s.tIntent.nPressed == 0 && s.tPtr.bClick);
}

// The skill slots: laid out above the open skill list, armed by a tap, never a command.
static void TestSkillSlots() {
    struct Row {
        TouchLayout tLayout;
        float fScale;
    };
    TouchLayout tPhone = MakePhoneWideLayout();
    tPhone.fPixelsPerMm = 22.05f;
    TouchLayout tCutLeft = tPhone, tCutRight = tPhone, tMeasured = tPhone, tMeasured270 = tPhone;
    tCutLeft.rcSafe = {140, 0, 3120, 1440};
    tCutRight.rcSafe = {0, 0, 2980, 1440};
    tMeasured.rcSafe = {145, 84, 3015, 1328};
    tMeasured270.rcSafe = {105, 84, 2975, 1328};
    for (TouchLayout tL : {tPhone, tCutLeft, tCutRight, tMeasured, tMeasured270, MakeSmallLayout()}) {
        for (int nCase = 0; nCase < 9; ++nCase) {
            const float fScale = nCase % 3 == 0 ? 0.7f : nCase % 3 == 1 ? 1.0f : 1.5f;
            const int nGameHeight = nCase / 3 == 0 ? 0 : nCase / 3 == 1 ? 600 : 480;  // 0 is taken as 600
            tL.nGameHeight = nGameHeight;
            tL.fScale = fScale;
            tL.bSlots = false;
            Rig t(tL, kContextMenu);
            PAD_CHECK(t.nCtrls == 3);
            const TouchControl tEsc = *t.Find(kCmdMenuBack);
            tL.bSlots = true;
            t.Layout(tL);
            PAD_CHECK(t.nCtrls == 3 + kTouchSlots);
            PAD_CHECK(t.Find(kCmdMenuBack) && t.Find(kCmdMenuBack)->fX == tEsc.fX && t.Find(kCmdMenuBack)->fY == tEsc.fY);
            // The list's highest icons, in window pixels: five rows of 48 from 86 above the bottom of a 600 high game.
            const float fPicH = (float)(tL.rcPicture.nBottom - tL.rcPicture.nTop);
            const float fGame = nGameHeight ? (float)nGameHeight : 600.0f;
            const float fListTop = (float)tL.rcPicture.nTop + (fGame - 86.0f - 5.0f * 48.0f) * fPicH / fGame;
            int nSlots = 0;
            for (int i = 0; i < t.nCtrls; ++i) {
                const TouchControl& c = t.aCtrls[i];
                for (int j = i + 1; j < t.nCtrls; ++j) {
                    PAD_CHECK(!ControlsOverlap(c, t.aCtrls[j]));
                    PAD_CHECK(c.nId != t.aCtrls[j].nId);
                }
                if (c.eShape != kTouchSlot) {
                    continue;
                }
                char szNumber[8];
                snprintf(szNumber, sizeof(szNumber), "%d", nSlots + 1);
                PAD_CHECK(strcmp(c.szLabel, szNumber) == 0 && c.eCommand == (Command)(kCmdSkill1 + nSlots) && !c.bPressed);
                PAD_CHECK(c.fY + c.fHalfHeight < fListTop);
                PAD_CHECK(c.fX - c.fHalfWidth >= (float)tL.rcPicture.nLeft && c.fX - c.fHalfWidth >= (float)tL.rcSafe.nLeft);
                PAD_CHECK(c.fX + c.fHalfWidth <= (float)tL.rcPicture.nRight && c.fX + c.fHalfWidth <= (float)tL.rcSafe.nRight);
                PAD_CHECK(c.fY - c.fHalfHeight >= (float)tL.rcPicture.nTop && c.fY - c.fHalfHeight >= (float)tL.rcSafe.nTop);
                if (fScale >= 1.0f) {  // two short lines of a name; a larger Esc and gear leave the row a little less
                    PAD_CHECK(2.0f * c.fHalfWidth >= (fScale > 1.0f ? 13.5f : 16.0f) * tL.fPixelsPerMm);
                    PAD_CHECK(2.0f * c.fHalfHeight >= (nGameHeight == 480 ? 6.5f : 8.0f) * tL.fPixelsPerMm);
                }
                nSlots++;
            }
            PAD_CHECK(nSlots == kTouchSlots);
        }
    }

    // However large the controls are set, a slot is as wide as at 1.5 at least.
    for (TouchLayout tL : {tPhone, tCutLeft, tMeasured, MakeSmallLayout()}) {
        tL.bSlots = true;
        tL.fScale = 1.5f;
        Rig h(tL, kContextMenu);
        const TouchControl tAt = *h.Find(kCmdSkill1);
        for (float fScale : {2.0f, 3.0f, 4.0f}) {
            tL.fScale = fScale;
            h.Layout(tL);
            const TouchControl* pSlot = h.Find(kCmdSkill1);
            PAD_CHECK(pSlot && pSlot->fHalfWidth >= tAt.fHalfWidth && pSlot->fHalfHeight >= tAt.fHalfHeight);
        }
    }

    // Without a height the game is 600 high, and a change of height alone lays out again.
    {
        TouchLayout tHigh = tMeasured;
        tHigh.bSlots = true;
        Rig h(tHigh, kContextMenu);
        const TouchControl tDefault = *h.Find(kCmdSkill12);
        tHigh.nGameHeight = 600;
        h.Layout(tHigh);
        PAD_CHECK(h.Find(kCmdSkill12)->fY == tDefault.fY && h.Find(kCmdSkill12)->fHalfHeight == tDefault.fHalfHeight);
        tHigh.nGameHeight = 480;
        h.Layout(tHigh);
        PAD_CHECK(h.Find(kCmdSkill12)->fHalfHeight < tDefault.fHalfHeight);
    }

    TouchLayout tL = tPhone;
    tL.bSlots = true;
    Rig t(tL, kContextMenu);
    float afX[kTouchSlots], afY[kTouchSlots];
    for (int i = 0; i < kTouchSlots; ++i) {
        const TouchControl* pSlot = t.Find((Command)(kCmdSkill1 + i));
        PAD_CHECK(pSlot != nullptr);
        if (!pSlot) {
            return;
        }
        afX[i] = pSlot->fX;
        afY[i] = pSlot->fY;
    }
    // The only one armed is shown pressed, and the slots give no command.
    auto Shows = [&](int nArmed) {
        t.Step();
        bool bOk = ArmedTouchSlot(t.pLogic) == nArmed && t.tIntent.nDown == 0 && t.tIntent.nPressed == 0 &&
                   t.tIntent.nReleased == 0 && t.NoPointer();
        for (int i = 0; i < kTouchSlots; ++i) {
            const TouchControl* pSlot = t.Find((Command)(kCmdSkill1 + i));
            bOk = bOk && pSlot && pSlot->bPressed == (i == nArmed) && !pSlot->bFinger;
        }
        return bOk;
    };
    auto Tap = [&](int nSlot) {
        PAD_CHECK(t.Down(1, afX[nSlot], afY[nSlot]));
        t.Step();
        PAD_CHECK(t.tIntent.nDown == 0 && t.NoPointer());
        t.Up(1, afX[nSlot], afY[nSlot]);
    };
    PAD_CHECK(Shows(-1));
    Tap(0);
    PAD_CHECK(Shows(0));
    Tap(7);
    PAD_CHECK(Shows(7));
    Tap(7);
    PAD_CHECK(Shows(-1));
    Tap(11);
    PAD_CHECK(Shows(11));

    // Cancelled, or lifted elsewhere: nothing changes.
    t.Down(1, afX[2], afY[2]);
    t.Cancel(1, afX[2], afY[2]);
    PAD_CHECK(Shows(11));
    t.Down(1, afX[11], afY[11]);
    t.Cancel(1, afX[11], afY[11]);
    PAD_CHECK(Shows(11));
    t.Down(1, afX[2], afY[2]);
    t.Up(1, afX[3], afY[3]);
    PAD_CHECK(Shows(11));
    // Two fingers on one slot are one tap; a cancel of one of them leaves the other's.
    t.Down(1, afX[2], afY[2]);
    t.Down(2, afX[2], afY[2]);
    t.Up(1, afX[2], afY[2]);
    PAD_CHECK(ArmedTouchSlot(t.pLogic) == 11);
    t.Up(2, afX[2], afY[2]);
    PAD_CHECK(Shows(2));
    t.Down(1, afX[4], afY[4]);
    t.Down(2, afX[4], afY[4]);
    t.Cancel(1, afX[4], afY[4]);
    t.Up(2, afX[4], afY[4]);
    PAD_CHECK(Shows(4));
    // A second finger beside it: another slot, and the pointer on a skill of the list.
    t.Down(1, afX[5], afY[5]);
    t.Down(2, 1500.0f, 1000.0f);
    t.Up(1, afX[5], afY[5]);
    t.Up(2, 1500.0f, 1000.0f);
    t.Step();
    PAD_CHECK(t.tPtr.bClick && ArmedTouchSlot(t.pLogic) == 5 && t.tIntent.nPressed == 0);
    t.Step();

    // Armed by the game, in the step that opens the list: before the context changes or after, and before or after the layout.
    for (bool bStepFirst : {false, true}) {
        TouchLayout tGame = tPhone;
        Rig s(tGame);
        ArmTouchSlot(s.pLogic, 3);  // no slots yet
        PAD_CHECK(ArmedTouchSlot(s.pLogic) == -1);
        tGame.bSlots = true;
        s.eContext = kContextMenu;
        if (bStepFirst) {
            s.Step();
        }
        s.Layout(tGame);
        ArmTouchSlot(s.pLogic, 3);
        s.Step();
        s.Step();
        PAD_CHECK(ArmedTouchSlot(s.pLogic) == 3 && s.Find(kCmdSkill4) && s.Find(kCmdSkill4)->bPressed);
        s.Layout(tGame);
        PAD_CHECK(ArmedTouchSlot(s.pLogic) == 3);
        ArmTouchSlot(s.pLogic, kTouchSlots);
        PAD_CHECK(ArmedTouchSlot(s.pLogic) == -1);
        ArmTouchSlot(s.pLogic, 3);
        ArmTouchSlot(s.pLogic, -1);
        PAD_CHECK(ArmedTouchSlot(s.pLogic) == -1);

        // Gone with the slots, and it does not come back with them.
        ArmTouchSlot(s.pLogic, 3);
        tGame.bSlots = false;
        s.Layout(tGame);
        PAD_CHECK(ArmedTouchSlot(s.pLogic) == -1 && !s.Find(kCmdSkill4));
        tGame.bSlots = true;
        s.Layout(tGame);
        PAD_CHECK(ArmedTouchSlot(s.pLogic) == -1);
        ArmTouchSlot(s.pLogic, 3);
        ResetTouchLogic(s.pLogic);
        PAD_CHECK(ArmedTouchSlot(s.pLogic) == -1);
        // And with the controls.
        ArmTouchSlot(s.pLogic, 3);
        tGame.bControls = false;
        tGame.bMenuKeys = true;
        s.Layout(tGame);
        PAD_CHECK(ArmedTouchSlot(s.pLogic) == -1);
        ArmTouchSlot(s.pLogic, 3);
        PAD_CHECK(ArmedTouchSlot(s.pLogic) == -1 && !s.Find(kCmdSkill4));
    }

    // The slots go while a finger is on one: it arms nothing and presses nothing when they are back.
    t.Down(1, afX[0], afY[0]);
    tL.bSlots = false;
    t.Layout(tL);
    tL.bSlots = true;
    t.Layout(tL);
    t.Up(1, afX[0], afY[0]);
    PAD_CHECK(Shows(-1));
    // They appear under a pointer finger: it stays the pointer.
    tL.bSlots = false;
    t.Layout(tL);
    t.Down(1, afX[1], afY[1]);
    tL.bSlots = true;
    t.Layout(tL);
    t.Up(1, afX[1], afY[1]);
    t.Step();
    PAD_CHECK(t.tPtr.bClick && ArmedTouchSlot(t.pLogic) == -1);
}

// The large button is marked as such whatever it does, with and without II.
static void TestMainButton() {
    Rig t(MakePhoneWideLayout());
    const TouchControl* pAct = t.Find(kCmdInteract);
    const TouchControl* pSecond = t.Find(kCmdSecondBar);
    PAD_CHECK(pAct && pSecond && pAct->bMain);
    if (!pAct || !pSecond) {
        return;
    }
    const float fMx = pAct->fX, fMy = pAct->fY, fSx = pSecond->fX, fSy = pSecond->fY;
    for (int nRound = 0; nRound < 3; ++nRound) {  // as laid out, with II, without it again
        int nMain = 0;
        for (int i = 0; i < t.nCtrls; ++i) {
            if (t.aCtrls[i].bMain) {
                ++nMain;
                PAD_CHECK(t.aCtrls[i].fX == fMx && t.aCtrls[i].fY == fMy);
                PAD_CHECK((t.aCtrls[i].eCommand == kCmdInteract) == (nRound != 1));
            }
        }
        PAD_CHECK(nMain == 1);
        t.Down(1, fSx, fSy);
        t.Step();
        t.Up(1, fSx, fSy);
        t.Step();
    }
    t.eContext = kContextMenu;
    t.Step();
    for (int i = 0; i < t.nCtrls; ++i) {
        PAD_CHECK(!t.aCtrls[i].bMain);
    }
}

// A press or a click says when its own finger came down, also after another came down before it was reported.
static void TestPointerDownTimes() {
    const TouchLayout tL = MakePhoneWideLayout();
    const float fX = 700.0f, fY = 1000.0f;    // in the stick's zone and in the picture
    const float fPx = 1600.0f, fPy = 600.0f;  // a pointer finger elsewhere
    {
        Rig t(tL);
        const uint64_t nFirst = t.nNow += 100;
        t.Down(1, fPx, fPy);
        t.nNow += 40;
        t.Up(1, fPx, fPy);
        const uint64_t nSecond = t.nNow += 40;
        t.Down(2, fPx + 50.0f, fPy);
        t.Step();
        PAD_CHECK(t.tPtr.bPressed && t.tPtr.nDownMs == nFirst);
        t.Step();
        PAD_CHECK(t.tPtr.bReleased);
        t.Step();
        PAD_CHECK(t.tPtr.bPressed && t.tPtr.nDownMs == nSecond);
        t.Up(2, fPx, fPy);
        t.Step();

        // A tap in the stick's zone has the time it came down, not when it lifted or was reported.
        const uint64_t nZone = t.nNow += 100;
        t.Down(3, fX, fY);
        t.nNow += 80;
        t.Up(3, fX, fY);
        const uint64_t nAfter = t.nNow += 20;
        t.Down(4, fPx, fPy);
        t.Step();
        PAD_CHECK(t.tPtr.bPressed && t.tPtr.nDownMs == nZone);
        t.Step();
        t.Step();
        PAD_CHECK(t.tPtr.bPressed && t.tPtr.nDownMs == nAfter);
        t.Cancel(4, fPx, fPy);
        t.Step();
    }
    {
        Rig t(tL, kContextMenu);
        const uint64_t nClick = t.nNow += 100;
        t.Down(1, fPx, fPy);
        t.nNow += 50;
        t.Up(1, fPx, fPy);
        t.nNow += 50;
        t.Down(2, fPx + 50.0f, fPy);
        t.Step();
        PAD_CHECK(t.tPtr.bClick && t.tPtr.nDownMs == nClick);
        t.Cancel(2, fPx + 50.0f, fPy);
        t.Step();

        // Held long enough, and lifted before any step: the same for the right click.
        const uint64_t nHeld = t.nNow += 100;
        t.Down(3, fPx, fPy);
        t.nNow += 450;
        t.Up(3, fPx, fPy);
        t.nNow += 50;
        t.Down(4, fPx + 50.0f, fPy);
        t.Step();
        PAD_CHECK(t.tPtr.bRightClick && t.tPtr.nDownMs == nHeld);
        t.Up(4, fPx + 50.0f, fPy);
        t.Step();
        t.Step();

        // A long press still down, with a second finger on the glass: the time it started.
        const uint64_t nStart = t.nNow += 100;
        t.Down(5, fPx, fPy);
        t.nNow += 200;
        t.Down(6, fPx + 200.0f, fPy);
        t.Step();
        PAD_CHECK(!t.tPtr.bRightClick);
        t.Step(300);
        PAD_CHECK(t.tPtr.bRightClick && t.tPtr.nDownMs == nStart);
        t.Cancel(5, fPx, fPy);
        t.Cancel(6, fPx + 200.0f, fPy);
        t.Step();
    }
}

// "+Stat" and "+Skill": finger-sized at the top, clear of everything, and nothing else moves as they come and go.
static void TestLevelUpPlaces() {
    struct Row {
        int nW;
        int nH;
        PadRect rcSafe;
        PadRect rcPic;
        float fPxPerMm;
    };
    static const Row kRows[] = {
        {800, 600, {0, 0, 800, 600}, {0, 0, 800, 600}, 3.78f},
        {1068, 600, {0, 0, 1068, 600}, {0, 0, 1068, 600}, 3.78f},
        {3120, 1440, {0, 0, 3120, 1440}, {600, 0, 2520, 1440}, 22.05f},
        {3120, 1440, {0, 0, 3120, 1440}, {278, 0, 2841, 1440}, 22.05f},
        {3120, 1440, {145, 84, 3015, 1328}, {278, 0, 2841, 1440}, 22.05f},
        {3120, 1440, {105, 84, 2975, 1328}, {600, 0, 2520, 1440}, 22.05f},
    };
    for (const Row& tRow : kRows) {
        for (int nTenths = 5; nTenths <= 15; ++nTenths) {
            TouchLayout tL = {};
            tL.nWindowWidth = tRow.nW;
            tL.nWindowHeight = tRow.nH;
            tL.rcSafe = tRow.rcSafe;
            tL.rcPicture = tRow.rcPic;
            tL.fPixelsPerMm = tRow.fPxPerMm;
            tL.fScale = 0.1f * (float)nTenths;
            tL.bControls = true;
            tL.bNewStats = tL.bNewSkills = true;
            Rig t(tL);
            const TouchControl* pStat = t.Find(kCmdCharacter);
            const TouchControl* pSkill = t.Find(kCmdSkillTree);
            PAD_CHECK(t.nCtrls == 18 && pStat && pSkill);
            if (!pStat || !pSkill) {
                continue;
            }
            PAD_CHECK(pStat->nId != pSkill->nId && strcmp(pStat->szLabel, "+Stat") == 0 && strcmp(pSkill->szLabel, "+Skill") == 0);
            const float fMm = tL.fPixelsPerMm * tL.fScale;
            const float fMiddle = 0.5f * (float)(tL.rcPicture.nLeft + tL.rcPicture.nRight);
            for (const TouchControl* p : {pStat, pSkill}) {
                PAD_CHECK(p->eShape == kTouchBar && p->fHalfWidth == (p == pStat ? pSkill : pStat)->fHalfWidth);
                // Their full size to scale 1; above that the room may run out, but they stay as tall as at scale 1.
                PAD_CHECK(p->fHalfHeight >= 3.55f * tL.fPixelsPerMm * fminf(tL.fScale, 1.0f));
                PAD_CHECK(p->fHalfWidth >= p->fHalfHeight - 0.01f);
                PAD_CHECK(tL.fScale > 1.0f || p->fHalfWidth >= 4.9f * fMm);
                PAD_CHECK(p->fY + p->fHalfHeight <= 0.36f * (float)tL.nWindowHeight);  // near the top
                PAD_CHECK(p->fX - p->fHalfWidth >= fMiddle);  // the chat lines start at the left
                PAD_CHECK(p->fX + p->fHalfWidth <= (float)tL.rcPicture.nRight);
                PAD_CHECK(p->fX - p->fHalfWidth >= (float)tL.rcSafe.nLeft && p->fY - p->fHalfHeight >= (float)tL.rcSafe.nTop);
                for (int i = 0; i < t.nCtrls; ++i) {
                    PAD_CHECK(&t.aCtrls[i] == p || !ControlsOverlap(t.aCtrls[i], *p));
                }
            }

            // Shown or hidden, every place stays what it is.
            TouchControl aAll[kMaxTouchControls];
            const int nAll = t.nCtrls;
            memcpy(aAll, t.aCtrls, sizeof(aAll));
            for (int nMask = 0; nMask < 4; ++nMask) {
                tL.bNewStats = (nMask & 1) != 0;
                tL.bNewSkills = (nMask & 2) != 0;
                t.Layout(tL);
                PAD_CHECK(t.nCtrls == 16 + (nMask & 1) + (nMask >> 1));
                PAD_CHECK((t.Find(kCmdCharacter) != nullptr) == tL.bNewStats);
                PAD_CHECK((t.Find(kCmdSkillTree) != nullptr) == tL.bNewSkills);
                for (int i = 0; i < t.nCtrls; ++i) {
                    bool bSame = false;
                    for (int j = 0; j < nAll; ++j) {
                        bSame = bSame || (t.aCtrls[i].nId == aAll[j].nId && t.aCtrls[i].fX == aAll[j].fX &&
                                          t.aCtrls[i].fY == aAll[j].fY && t.aCtrls[i].fHalfWidth == aAll[j].fHalfWidth &&
                                          t.aCtrls[i].fHalfHeight == aAll[j].fHalfHeight);
                    }
                    PAD_CHECK(bSame);
                }
            }
        }
    }
}

static void TestLevelUpFingers() {
    for (TouchLayout tL : {MakePhoneWideLayout(), MakeSmallLayout()}) {
        tL.bNewStats = tL.bNewSkills = true;
        Rig t(tL);
        const TouchControl* pStat = t.Find(kCmdCharacter);
        const TouchControl* pSkill = t.Find(kCmdSkillTree);
        const TouchControl* pAct = t.Find(kCmdInteract);
        PAD_CHECK(pStat && pSkill && pAct);
        if (!pStat || !pSkill || !pAct) {
            continue;
        }
        const float fAx = pStat->fX, fAy = pStat->fY, fKx = pSkill->fX, fKy = pSkill->fY, fBx = pAct->fX, fBy = pAct->fY;
        const float fStickX = 0.14f * (float)tL.nWindowWidth, fStickY = 0.70f * (float)tL.nWindowHeight;
        const float fPtrX = 0.7f * (float)tL.nWindowWidth, fPtrY = 0.3f * (float)tL.nWindowHeight;

        // A press and a lift, with a second finger on the other button.
        t.Down(1, fAx, fAy);
        t.Step();
        PAD_CHECK(t.tIntent.nPressed == CommandBit(kCmdCharacter) && t.NoPointer());
        t.Down(2, fKx, fKy);
        t.Step();
        PAD_CHECK(t.tIntent.nPressed == CommandBit(kCmdSkillTree));
        t.Up(1, fAx, fAy);
        t.Step();
        PAD_CHECK(t.tIntent.nReleased == CommandBit(kCmdCharacter) && t.tIntent.nCancelled == 0);
        t.Cancel(2, fKx, fKy);
        t.Step();
        PAD_CHECK(t.tIntent.nReleased == CommandBit(kCmdSkillTree) && t.tIntent.nCancelled == t.tIntent.nReleased);

        // With II on both stay, and do the same.
        const TouchControl* pSecond = t.Find(kCmdSecondBar);
        PAD_CHECK(pSecond != nullptr);
        if (!pSecond) {
            continue;
        }
        const float fSx = pSecond->fX, fSy = pSecond->fY;
        for (int nRound = 0; nRound < 2; ++nRound) {  // II on, then off again
            t.Down(8, fSx, fSy);
            t.Step();
            t.Up(8, fSx, fSy);
            t.Step();
            PAD_CHECK(t.Find(kCmdCharacter) && t.Find(kCmdSkillTree));
            t.Down(9, fAx, fAy);
            t.Down(10, fKx, fKy);
            t.Step();
            PAD_CHECK(t.tIntent.nPressed == (CommandBit(kCmdCharacter) | CommandBit(kCmdSkillTree)));
            t.Up(9, fAx, fAy);
            t.Cancel(10, fKx, fKy);
            t.Step();
            PAD_CHECK(t.tIntent.nReleased == (CommandBit(kCmdCharacter) | CommandBit(kCmdSkillTree)));
            PAD_CHECK(t.tIntent.nCancelled == CommandBit(kCmdSkillTree));
        }

        // The button goes under a finger: cancelled. The stick, the pointer and Act go on as they were.
        t.Down(3, fStickX, fStickY);
        t.Move(3, fStickX + 5.0f * tL.fPixelsPerMm, fStickY);
        t.Down(4, fPtrX, fPtrY);
        t.Down(5, fBx, fBy);
        t.Down(6, fAx, fAy);
        t.Step();
        PAD_CHECK(t.tIntent.nPressed == (CommandBit(kCmdInteract) | CommandBit(kCmdCharacter)) && t.tPtr.bPressed);
        const float fMoveX = t.tIntent.fMoveX;
        PAD_CHECK(fMoveX > 0.0f);
        tL.bNewStats = false;
        t.Layout(tL);
        t.Step();
        PAD_CHECK(t.tIntent.nReleased == CommandBit(kCmdCharacter) && t.tIntent.nCancelled == t.tIntent.nReleased);
        PAD_CHECK(t.tIntent.nDown == CommandBit(kCmdInteract) && t.tIntent.fMoveX == fMoveX);
        PAD_CHECK(t.tPtr.bActive && !t.tPtr.bReleased);
        tL.bNewStats = true;
        t.Layout(tL);
        t.Step();
        PAD_CHECK(t.tIntent.nPressed == 0 && t.tIntent.nDown == CommandBit(kCmdInteract));  // the old finger presses nothing
        t.Up(6, fAx, fAy);
        t.Up(3, fStickX, fStickY);
        t.Up(4, fPtrX, fPtrY);
        t.Up(5, fBx, fBy);
        t.Step();
        PAD_CHECK(t.tIntent.nReleased == CommandBit(kCmdInteract) && t.tPtr.bReleased);

        // It comes under a finger already down there: that one stays the pointer.
        tL.bNewStats = false;
        t.Layout(tL);
        t.Down(7, fAx, fAy);
        t.Step();
        PAD_CHECK(t.tPtr.bPressed);
        tL.bNewStats = true;
        t.Layout(tL);
        t.Step();
        PAD_CHECK(t.tIntent.nDown == 0 && t.tPtr.bActive && !t.tPtr.bReleased);
        t.Cancel(7, fAx, fAy);
        t.Step();
        PAD_CHECK(t.tPtr.bReleased);

        // None in a menu, and none without the controls.
        t.eContext = kContextMenu;
        t.Step();
        PAD_CHECK(!t.Find(kCmdCharacter) && !t.Find(kCmdSkillTree));
        t.eContext = kContextGame;
        tL.bControls = false;
        t.Layout(tL);
        t.Step();
        PAD_CHECK(t.nCtrls == 0);
    }
}

// The panel at the bottom takes more of a 640x480 game's picture: no control lies on it there either.
static void TestKeepOutAtGameHeight() {
    struct Row {
        int nW;
        int nH;
        PadRect rcSafe;
        PadRect rcPic;
        float fPxPerMm;
    };
    static const Row kRows[] = {
        {640, 480, {0, 0, 640, 480}, {0, 0, 640, 480}, 3.78f},
        {800, 600, {0, 0, 800, 600}, {0, 0, 800, 600}, 3.78f},
        {3120, 1440, {0, 0, 3120, 1440}, {600, 0, 2520, 1440}, 22.05f},
        {3120, 1440, {145, 84, 3015, 1328}, {600, 0, 2520, 1440}, 22.05f},
        {3120, 1440, {105, 84, 2975, 1328}, {600, 0, 2520, 1440}, 22.05f},
        {1280, 720, {0, 0, 1280, 720}, {160, 0, 1120, 720}, 10.1f},
        {2560, 1600, {0, 0, 2560, 1600}, {213, 0, 2347, 1600}, 10.4f},
    };
    for (const Row& tRow : kRows) {
        for (int nTenths = 5; nTenths <= 15; ++nTenths) {
            TouchLayout tL = {};
            tL.nWindowWidth = tRow.nW;
            tL.nWindowHeight = tRow.nH;
            tL.rcSafe = tRow.rcSafe;
            tL.rcPicture = tRow.rcPic;
            tL.fPixelsPerMm = tRow.fPxPerMm;
            tL.fScale = 0.1f * (float)nTenths;
            tL.bControls = tL.bGear = tL.bSlots = tL.bNewStats = tL.bNewSkills = true;
            tL.nGameHeight = 480;
            Rig t(tL);
            const float fS = (float)(tL.rcPicture.nBottom - tL.rcPicture.nTop) / 480.0f;
            const float fLeft = (float)tL.rcPicture.nLeft, fRight = (float)tL.rcPicture.nRight;
            const float fBottom = (float)tL.rcPicture.nBottom;
            for (int nContext = 0; nContext < 2; ++nContext) {
                t.eContext = nContext ? kContextMenu : kContextGame;
                t.Step();
                PAD_CHECK(t.nCtrls == (nContext ? 15 : 18));
                for (int i = 0; i < t.nCtrls; ++i) {
                    const TouchControl& c = t.aCtrls[i];
                    const float fL = c.fX - c.fHalfWidth, fR = c.fX + c.fHalfWidth;
                    const float fT = c.fY - c.fHalfHeight, fB = c.fY + c.fHalfHeight;
                    PAD_CHECK(!RectsOverlapF(fL, fT, fR, fB, fLeft, fBottom - 56.0f * fS, fRight, fBottom));
                    PAD_CHECK(!RectsOverlapF(fL, fT, fR, fB, fLeft, fBottom - 104.0f * fS, fLeft + 120.0f * fS, fBottom));
                    PAD_CHECK(!RectsOverlapF(fL, fT, fR, fB, fRight - 120.0f * fS, fBottom - 104.0f * fS, fRight, fBottom));
                }
            }
        }
    }
}

static const TouchControl* FindByLabel(const TouchControl* pCtrls, int nCount, const char* szLabel) {
    for (int i = 0; i < nCount; ++i) {
        if (strcmp(pCtrls[i].szLabel, szLabel) == 0) {
            return &pCtrls[i];
        }
    }
    return nullptr;
}

static void TestStashMoveLayout() {
    struct Row {
        int nW;
        int nH;
        PadRect rcSafe;
        PadRect rcPic;
        float fPxPerMm;
    };
    static const Row kRows[] = {
        {3120, 1440, {0, 0, 3120, 1440}, {278, 0, 278 + 2563, 1440}, 20.2f},
        {3120, 1440, {145, 84, 3015, 1328}, {278, 0, 2841, 1440}, 22.05f},
        {3120, 1440, {105, 84, 2975, 1328}, {278, 0, 2841, 1440}, 22.05f},
        {3120, 1440, {0, 0, 3120, 1440}, {600, 0, 600 + 1920, 1440}, 20.2f},
        {3120, 1440, {140, 0, 3120, 1440}, {600, 0, 600 + 1920, 1440}, 20.2f},
        {1280, 720, {0, 0, 1280, 720}, {160, 0, 160 + 960, 720}, 10.1f},
        {2560, 1600, {0, 0, 2560, 1600}, {213, 0, 213 + 2134, 1600}, 10.4f},
        {800, 600, {0, 0, 800, 600}, {0, 0, 800, 600}, 3.78f},
        {640, 480, {0, 0, 640, 480}, {0, 0, 640, 480}, 3.78f},
    };
    static const float kScales[3] = {0.7f, 1.0f, 1.5f};

    for (const Row& tRow : kRows) {
        for (float fScale : kScales) {
            TouchLayout tL = {};
            tL.nWindowWidth = tRow.nW;
            tL.nWindowHeight = tRow.nH;
            tL.rcSafe = tRow.rcSafe;
            tL.rcPicture = tRow.rcPic;
            tL.fPixelsPerMm = tRow.fPxPerMm;
            tL.fScale = fScale;
            tL.bControls = true;
            tL.bGear = true;
            tL.nGameHeight = tRow.nH == 480 ? 480 : 600;

            // Bigger stash off: no Move button.
            Rig t(tL, kContextMenu);
            PAD_CHECK(t.nCtrls == 3 && FindByLabel(t.aCtrls, t.nCtrls, "Move") == nullptr);
            const TouchControl* pEscBefore = t.Find(kCmdMenuBack);
            const TouchControl* pShiftBefore = t.Find(kCmdMenuShift);
            PAD_CHECK(pEscBefore && pShiftBefore);
            if (!pEscBefore || !pShiftBefore) {
                continue;
            }
            const TouchControl tEsc0 = *pEscBefore;
            const TouchControl tShift0 = *pShiftBefore;

            // Bigger stash open: Move button above Shift, same size, clear of everything.
            tL.bMove = true;
            t.Layout(tL);
            PAD_CHECK(t.nCtrls == 4);
            const TouchControl* pMove = FindByLabel(t.aCtrls, t.nCtrls, "Move");
            const TouchControl* pShift = t.Find(kCmdMenuShift);
            const TouchControl* pEsc = t.Find(kCmdMenuBack);
            PAD_CHECK(pMove != nullptr && pShift != nullptr && pEsc != nullptr);
            if (!pMove || !pShift || !pEsc) {
                continue;
            }
            PAD_CHECK(pMove->eShape == kTouchBar && pMove->eCommand == kNoCommand);
            PAD_CHECK(!pMove->bPressed && !pMove->bFinger);
            PAD_CHECK(Near(pMove->fX, pShift->fX));
            PAD_CHECK(Near(pMove->fHalfWidth, pShift->fHalfWidth) && Near(pMove->fHalfHeight, pShift->fHalfHeight));
            PAD_CHECK(pMove->fY + pMove->fHalfHeight < pShift->fY - pShift->fHalfHeight);
            PAD_CHECK(Near(pEsc->fX, tEsc0.fX) && Near(pEsc->fY, tEsc0.fY));
            PAD_CHECK(Near(pShift->fX, tShift0.fX) && Near(pShift->fY, tShift0.fY));

            const float fL = pMove->fX - pMove->fHalfWidth;
            const float fT = pMove->fY - pMove->fHalfHeight;
            const float fR = pMove->fX + pMove->fHalfWidth;
            const float fB = pMove->fY + pMove->fHalfHeight;
            PAD_CHECK(fL >= (float)tL.rcSafe.nLeft - 0.1f && fT >= (float)tL.rcSafe.nTop - 0.1f &&
                      fR <= (float)tL.rcSafe.nRight + 0.1f && fB <= (float)tL.rcSafe.nBottom + 0.1f);
            for (int i = 0; i < t.nCtrls; ++i) {
                PAD_CHECK(&t.aCtrls[i] == pMove || (!ControlsOverlap(t.aCtrls[i], *pMove) && t.aCtrls[i].nId != pMove->nId));
            }

            // Drawn pressed when bMoveOn is set; gone in game context and when controls are off.
            tL.bMoveOn = true;
            t.Layout(tL);
            pMove = FindByLabel(t.aCtrls, t.nCtrls, "Move");
            PAD_CHECK(pMove && pMove->bPressed && !pMove->bFinger);

            t.eContext = kContextGame;
            t.Step();
            PAD_CHECK(FindByLabel(t.aCtrls, t.nCtrls, "Move") == nullptr);

            t.eContext = kContextMenu;
            tL.bControls = false;
            tL.bMenuKeys = true;
            t.Layout(tL);
            t.Step();
            PAD_CHECK(FindByLabel(t.aCtrls, t.nCtrls, "Move") == nullptr);
        }
    }
}

static void TestStashMoveBehavior() {
    TouchLayout tL = MakePhoneWideLayout();
    tL.bMove = true;
    Rig t(tL, kContextMenu);

    const TouchControl* pMove = FindByLabel(t.aCtrls, t.nCtrls, "Move");
    const TouchControl* pShift = t.Find(kCmdMenuShift);
    PAD_CHECK(pMove != nullptr && pShift != nullptr);
    if (!pMove || !pShift) {
        return;
    }
    const float fMx = pMove->fX, fMy = pMove->fY;
    const float fSx = pShift->fX, fSy = pShift->fY;

    auto SyncGame = [&]() {
        if (TakeTouchMove(t.pLogic) && tL.bMove) {
            tL.bMoveOn = !tL.bMoveOn;
            t.Layout(tL);
        }
        if (tL.bMove && IsDown(t.tIntent, kCmdMenuShift)) {
            tL.bMoveOn = false;
            t.Layout(tL);
        }
    };

    // Tap on, then tap off.
    PAD_CHECK(!TakeTouchMove(t.pLogic));
    PAD_CHECK(t.Down(1, fMx, fMy));
    t.Step();
    PAD_CHECK(t.NoPointer() && t.tIntent.nDown == 0 && t.tIntent.nPressed == 0);
    PAD_CHECK(TakeTouchMove(t.pLogic));
    PAD_CHECK(!TakeTouchMove(t.pLogic));
    tL.bMoveOn = true;
    t.Layout(tL);
    t.Up(1, fMx, fMy);
    t.Step();
    pMove = FindByLabel(t.aCtrls, t.nCtrls, "Move");
    PAD_CHECK(pMove && pMove->bPressed && !pMove->bFinger && !TakeTouchMove(t.pLogic));

    PAD_CHECK(t.Down(2, fMx, fMy));
    t.Up(2, fMx, fMy);
    t.Step();
    PAD_CHECK(TakeTouchMove(t.pLogic));
    tL.bMoveOn = false;
    t.Layout(tL);
    pMove = FindByLabel(t.aCtrls, t.nCtrls, "Move");
    PAD_CHECK(pMove && !pMove->bPressed);

    // Move against Shift: Move on -> tap Shift -> Move goes off, Shift goes on.
    t.Down(3, fMx, fMy);
    t.Up(3, fMx, fMy);
    t.Step();
    SyncGame();
    PAD_CHECK(tL.bMoveOn && !IsDown(t.tIntent, kCmdMenuShift));

    t.Down(4, fSx, fSy);
    t.Up(4, fSx, fSy);
    t.Step();
    PAD_CHECK(IsPressed(t.tIntent, kCmdMenuShift) && IsDown(t.tIntent, kCmdMenuShift) && !TakeTouchMove(t.pLogic));
    pMove = FindByLabel(t.aCtrls, t.nCtrls, "Move");
    PAD_CHECK(pMove && !pMove->bPressed);
    SyncGame();
    PAD_CHECK(!tL.bMoveOn);

    // Shift on -> tap Move -> Shift goes off, Move goes on.
    t.Down(5, fMx, fMy);
    t.Up(5, fMx, fMy);
    t.Step();
    PAD_CHECK(IsReleased(t.tIntent, kCmdMenuShift) && !IsDown(t.tIntent, kCmdMenuShift));
    SyncGame();
    PAD_CHECK(tL.bMoveOn);
    pShift = t.Find(kCmdMenuShift);
    pMove = FindByLabel(t.aCtrls, t.nCtrls, "Move");
    PAD_CHECK(pShift && !pShift->bPressed && pMove && pMove->bPressed);

    // Stash closes while Move is on: button goes away, pending tap cleared, reopens off.
    t.Down(6, fMx, fMy);
    tL.bMove = false;
    tL.bMoveOn = false;
    t.Layout(tL);
    t.Step();
    PAD_CHECK(FindByLabel(t.aCtrls, t.nCtrls, "Move") == nullptr && !TakeTouchMove(t.pLogic));
    t.Up(6, fMx, fMy);
    t.Step();
    tL.bMove = true;
    tL.bMoveOn = false;
    t.Layout(tL);
    pMove = FindByLabel(t.aCtrls, t.nCtrls, "Move");
    PAD_CHECK(pMove && !pMove->bPressed && !TakeTouchMove(t.pLogic));

    // Second finger: holding Move while tapping an item in the picture, and two fingers on Move.
    t.Down(7, fMx, fMy);
    t.Down(8, fMx + 2.0f, fMy);  // second finger on Move must not double-toggle
    t.Step();
    PAD_CHECK(TakeTouchMove(t.pLogic));
    tL.bMoveOn = true;
    t.Layout(tL);
    t.Up(8, fMx + 2.0f, fMy);
    t.Down(9, 1500.0f, 700.0f);
    t.Up(9, 1500.0f, 700.0f);
    t.Step();
    PAD_CHECK(t.tPtr.bActive && t.tPtr.bClick && !TakeTouchMove(t.pLogic));
    t.Up(7, fMx, fMy);
    t.Step();
    PAD_CHECK(!TakeTouchMove(t.pLogic));

    // Drag in the menu with Move on stays a drag (no click).
    t.Down(10, 1500.0f, 700.0f);
    t.Move(10, 1500.0f + 4.0f * tL.fPixelsPerMm, 700.0f);
    t.Step();
    PAD_CHECK(t.tPtr.bActive && !t.tPtr.bClick && !t.tPtr.bRightClick);
    t.Up(10, 1500.0f + 4.0f * tL.fPixelsPerMm, 700.0f);
    t.Step();
    PAD_CHECK(!t.tPtr.bClick && !t.tPtr.bRightClick);

    // Same-frame Move then Shift: Shift wins and cancels the Move tap.
    tL.bMoveOn = true;
    t.Layout(tL);
    t.Down(11, fMx, fMy);
    t.Up(11, fMx, fMy);
    t.Down(12, fSx, fSy);
    t.Up(12, fSx, fSy);
    t.Step();
    PAD_CHECK(IsDown(t.tIntent, kCmdMenuShift) && !TakeTouchMove(t.pLogic));
    SyncGame();
    PAD_CHECK(!tL.bMoveOn);

    // Reset clears any pending Move tap.
    t.Down(13, fMx, fMy);
    t.Up(13, fMx, fMy);
    ResetTouchLogic(t.pLogic);
    t.Step();
    PAD_CHECK(!TakeTouchMove(t.pLogic));
}

static void TestStashTouchTargets() {
    // Seven tabs of Median XL across 320 game pixels (TabLeft(i, 7) = (i * 640 + 7) / 14).
    PadRect aTabs[7];
    for (int i = 0; i < 7; ++i) {
        const int nLeft = (i * 640 + 7) / 14;
        const int nRight = ((i + 1) * 640 + 7) / 14;
        aTabs[i] = {nLeft, 0, nRight, 31};
    }
    for (int i = 0; i < 7; ++i) {
        const float fMidX = 0.5f * (float)(aTabs[i].nLeft + aTabs[i].nRight);
        PAD_CHECK(PickTouchTarget(aTabs, 7, fMidX, 15.0f, 5.0f) == i);
    }
    // Boundary pixels between adjacent tabs belong to the tab that contains them.
    for (int i = 0; i < 6; ++i) {
        const float fEdge = (float)aTabs[i].nRight;
        PAD_CHECK(PickTouchTarget(aTabs, 7, fEdge - 0.1f, 15.0f, 5.0f) == i);
        PAD_CHECK(PickTouchTarget(aTabs, 7, fEdge, 15.0f, 5.0f) == i + 1);
        // Tap just below the border between two of seven tabs: the nearer one wins.
        PAD_CHECK(PickTouchTarget(aTabs, 7, fEdge - 0.5f, 33.0f, 5.0f) == i);
        PAD_CHECK(PickTouchTarget(aTabs, 7, fEdge + 0.5f, 33.0f, 5.0f) == i + 1);
    }
    // Beyond slop: miss.
    PAD_CHECK(PickTouchTarget(aTabs, 7, 100.0f, 37.0f, 5.0f) == -1);
    PAD_CHECK(PickTouchTarget(aTabs, 7, -6.0f, 15.0f, 5.0f) == -1);

    // Close buttons (1 / 3 / Max on 10-row stack tab: 2px gaps; on 4-row: 8px gaps).
    const PadRect aTight[3] = {{14, 385, 46, 417}, {48, 385, 80, 417}, {82, 385, 114, 417}};
    PAD_CHECK(PickTouchTarget(aTight, 3, 46.4f, 400.0f, 5.0f) == 0);
    PAD_CHECK(PickTouchTarget(aTight, 3, 47.6f, 400.0f, 5.0f) == 1);
    PAD_CHECK(PickTouchTarget(aTight, 3, 80.4f, 400.0f, 5.0f) == 1);
    PAD_CHECK(PickTouchTarget(aTight, 3, 81.6f, 400.0f, 5.0f) == 2);

    const PadRect aWide[3] = {{130, 252, 162, 284}, {170, 252, 202, 284}, {210, 252, 242, 284}};
    PAD_CHECK(PickTouchTarget(aWide, 3, 165.0f, 268.0f, 5.0f) == 0);
    PAD_CHECK(PickTouchTarget(aWide, 3, 167.0f, 268.0f, 5.0f) == 1);
    PAD_CHECK(PickTouchTarget(aWide, 3, 166.0f, 295.0f, 5.0f) == -1);

    // Bad inputs return -1.
    PAD_CHECK(PickTouchTarget(nullptr, 3, 10.0f, 10.0f, 5.0f) == -1);
    PAD_CHECK(PickTouchTarget(aTabs, 0, 10.0f, 10.0f, 5.0f) == -1);
    PAD_CHECK(PickTouchTarget(aTabs, 7, NAN, 10.0f, 5.0f) == -1);
    PAD_CHECK(PickTouchTarget(aTabs, 7, 10.0f, 10.0f, -1.0f) == -1);
}

}  // namespace

void TestPadTouch() {
    TestLayoutTable();
    TestTapWithinOneStepAndUpDownInOneStep();
    TestBarColumnAndSlop();
    TestBarColumnsOnPhone();
    TestStickAndMultiFinger();
    TestSlideToAimAndSecondBarLatch();
    TestCancelResetContextAndControlsOff();
    TestAllLabelsButton();
    TestCancelledReleases();
    TestStickStops();
    TestMenuKeysOnly();
    TestFingerAndLatch();
    TestMenuPointerAndBlackBars();
    TestBadInput();
    TestStickZoneTap();
    TestPointerQueue();
    TestPointerQueueLeftovers();
    TestGear();
    TestSkillSlots();
    TestMainButton();
    TestPointerDownTimes();
    TestLevelUpPlaces();
    TestLevelUpFingers();
    TestKeepOutAtGameHeight();
    TestStashMoveLayout();
    TestStashMoveBehavior();
    TestStashTouchTargets();
}

#else

void TestPadTouch() {
}

#endif
