// Win32Posix: fingers to controls, commands and the pointer. Pure: no SDL, no clock.
#include "Source/StormMac/Win32Posix/Win32PosixPad.h"

#if !defined(_WIN32) && D2_BACKEND_POSIX

#include <math.h>
#include <initializer_list>
#include <stdint.h>
#include <string.h>

namespace Win32Posix::Pad {

namespace {

constexpr int kMaxFingers = 16;
constexpr int kMaxPointerEdges = 8;  // the game pointer's presses and releases not yet reported
constexpr int kMaxStaticControls = 20;  // 18 in the game; Esc, Shift, the gear and the slots in a menu
constexpr float kPi = 3.14159265358979323846f;
constexpr float kDegToRad = kPi / 180.0f;
constexpr float kStickRadiusMm = 9.0f;
constexpr float kStickDeadZone = 0.15f;
constexpr float kMenuMoveThresholdMm = 2.5f;
constexpr uint64_t kMenuLongPressMs = 400;
constexpr float kStickDragMm = 2.0f;  // a finger in the stick's zone that moves this far is the stick
constexpr uint64_t kStickHoldMs = 250;  // as is one that stays this long; sooner it is a tap in the world
constexpr float kBarColumnMaxYFrac = 0.70f;  // how far down the left black bar a column may reach into the stick's zone
constexpr float kBarButtonMinMm = 5.0f;  // buttons made smaller to fit a black bar keep this size
constexpr float kBarEdgeMm = 0.3f;  // and this much free on both sides
constexpr float kTouchSlopMm = 0.5f;  // a control's hit area reaches this far past its edge: half the smallest gap
constexpr float kSlotWidthMm = 20.0f;  // room for a skill's name in two short lines
constexpr float kSlotHeightMm = 10.0f;
constexpr int kSlotsInRow = 6;
constexpr float kMaxMenuScale = 1.5f;  // the remapping screen's largest; larger Esc and gear would squeeze the slot row between them
// UI/SpellSel.cpp DrawSkillGrid: rows of 48 from 86 above the bottom, at most five (four ListRows and the charged skills).
constexpr float kSkillListReach = 86.0f + 5.0f * 48.0f;  // game pixels from the bottom
constexpr int kDefaultGameHeight = 600;
constexpr float kLevelUpWidthMm = 10.0f;  // "+Stat" and "+Skill"
constexpr float kLevelUpHeightMm = 7.2f;
constexpr float kMonsterNameHalfWidth = 110.0f;  // game pixels either side of the middle that a long monster's name takes
constexpr float kLevelUpMaxYFrac = 0.36f;  // "+Stat" and "+Skill" end above this much of the picture

enum ControlId : int {
    kIdStick = 1,
    kIdMain = 2,
    kIdSkill2 = 3,
    kIdSkill3 = 4,
    kIdSkill4 = 5,
    kIdSkill5 = 6,
    kIdSkill6 = 7,
    kIdSecondBar = 8,
    kIdBelt1 = 9,
    kIdBelt2 = 10,
    kIdBelt3 = 11,
    kIdBelt4 = 12,
    kIdEscape = 13,
    kIdMap = 14,
    kIdInventory = 15,
    kIdItemLabels = 16,
    kIdToggleRun = 17,
    kIdMenuBack = 18,
    kIdMenuShift = 19,
    kIdMenuRemap = 20,
    kIdSlot1 = 21,  // to kIdSlot1 + kTouchSlots - 1
    kIdNewStats = kIdSlot1 + kTouchSlots,
    kIdNewSkills,
    kIdMenuMove,
};

enum FingerOwner : uint8_t {
    kOwnerNone,
    kOwnerControl,
    kOwnerStick,
    kOwnerPending,  // in the stick's zone: not yet the stick or a tap
    kOwnerPointer,
    kOwnerIgnored,
};

struct RectF {
    float fLeft;
    float fTop;
    float fRight;
    float fBottom;
};

// One press or release of the game's left button, waiting for its step.
struct PointerEdge {
    bool bDown;
    uint64_t nSeq;  // the touch it comes from: FingerSlot::nPressSeq
    float fX;
    float fY;
    uint64_t nDownMs;  // of a press: when that finger came down
};

struct FingerSlot {
    bool bUsed;
    uint64_t nFinger;
    FingerOwner eOwner;
    int nControlId;
    Command eBoundCmd;
    bool bCanAim;
    bool bNoTap;  // another finger was the pointer when this one came down
    bool bPressQueued;  // the pointer finger's press is queued or reported, so its release must follow
    uint64_t nPressSeq;
    float fX;
    float fY;
    float fDownX;
    float fDownY;
    float fAnchorX;
    float fAnchorY;
    float fAnchorRadius;
    uint64_t nDownTimeMs;
};

struct CommandTrack {
    bool bOutDown;
    bool bLiveDown;
    uint8_t nPendingEdges;
    uint32_t nCancelledEdges;  // bit n: the n-th pending edge is a release that was taken away, not let go
};

static bool IsFiniteCoord(float fX, float fY) {
    return isfinite(fX) && isfinite(fY);
}

static bool SameRect(const PadRect& tA, const PadRect& tB) {
    return tA.nLeft == tB.nLeft && tA.nTop == tB.nTop && tA.nRight == tB.nRight && tA.nBottom == tB.nBottom;
}

static bool SameLayout(const TouchLayout& tA, const TouchLayout& tB) {
    return tA.nWindowWidth == tB.nWindowWidth && tA.nWindowHeight == tB.nWindowHeight &&
           SameRect(tA.rcSafe, tB.rcSafe) && SameRect(tA.rcPicture, tB.rcPicture) &&
           tA.fPixelsPerMm == tB.fPixelsPerMm && tA.fScale == tB.fScale && tA.bControls == tB.bControls &&
           tA.bMenuKeys == tB.bMenuKeys && tA.bGear == tB.bGear && tA.bSlots == tB.bSlots &&
           tA.nGameHeight == tB.nGameHeight && tA.bNewStats == tB.bNewStats && tA.bNewSkills == tB.bNewSkills &&
           tA.bMove == tB.bMove && tA.bMoveOn == tB.bMoveOn;
}

static RectF ClampRectToWindow(const PadRect& rc, int nW, int nH) {
    float fL = (float)rc.nLeft;
    float fT = (float)rc.nTop;
    float fR = (float)rc.nRight;
    float fB = (float)rc.nBottom;
    if (fL < 0.0f) fL = 0.0f;
    if (fT < 0.0f) fT = 0.0f;
    if (fR > (float)nW) fR = (float)nW;
    if (fB > (float)nH) fB = (float)nH;
    return {fL, fT, fR, fB};
}

static bool RectValid(const RectF& rc) {
    return rc.fRight > rc.fLeft && rc.fBottom > rc.fTop;
}

static bool PointInRect(float fX, float fY, const RectF& rc) {
    return fX >= rc.fLeft && fX < rc.fRight && fY >= rc.fTop && fY < rc.fBottom;
}

static RectF ControlRect(const TouchControl& tCtrl) {
    return {tCtrl.fX - tCtrl.fHalfWidth, tCtrl.fY - tCtrl.fHalfHeight,
            tCtrl.fX + tCtrl.fHalfWidth, tCtrl.fY + tCtrl.fHalfHeight};
}

static bool RectsOverlap(const RectF& tA, const RectF& tB) {
    return tA.fLeft < tB.fRight && tA.fRight > tB.fLeft && tA.fTop < tB.fBottom && tA.fBottom > tB.fTop;
}

static bool RectInside(const RectF& tInner, const RectF& tOuter) {
    constexpr float kEps = 0.01f;
    return tInner.fLeft >= tOuter.fLeft - kEps && tInner.fRight <= tOuter.fRight + kEps &&
           tInner.fTop >= tOuter.fTop - kEps && tInner.fBottom <= tOuter.fBottom + kEps;
}

static bool ControlsTooClose(const TouchControl& tA, const TouchControl& tB, float fMinGap) {
    const bool bCircleA = tA.eShape == kTouchCircle || tA.eShape == kTouchGear;
    const bool bCircleB = tB.eShape == kTouchCircle || tB.eShape == kTouchGear;
    if (bCircleA && bCircleB) {
        return hypotf(tA.fX - tB.fX, tA.fY - tB.fY) < tA.fHalfWidth + tB.fHalfWidth + fMinGap;
    }
    if (bCircleA || bCircleB) {
        const TouchControl& tC = bCircleA ? tA : tB;
        const RectF rc = ControlRect(bCircleA ? tB : tA);
        const float fDx = fmaxf(0.0f, fmaxf(rc.fLeft - tC.fX, tC.fX - rc.fRight));
        const float fDy = fmaxf(0.0f, fmaxf(rc.fTop - tC.fY, tC.fY - rc.fBottom));
        return hypotf(fDx, fDy) < tC.fHalfWidth + fMinGap;
    }
    const RectF rcA = ControlRect(tA);
    const RectF rcB = ControlRect(tB);
    const float fDx = fmaxf(0.0f, fmaxf(rcA.fLeft - rcB.fRight, rcB.fLeft - rcA.fRight));
    const float fDy = fmaxf(0.0f, fmaxf(rcA.fTop - rcB.fBottom, rcB.fTop - rcA.fBottom));
    if (fDx == 0.0f && fDy == 0.0f) {
        return true;
    }
    return hypotf(fDx, fDy) < fMinGap;
}

struct ForbiddenSet {
    RectF aZones[4];
    int nCount;
    RectF rcBottomBar;
    RectF rcLeftGlobe;
    RectF rcRightGlobe;
    bool bHasBottom;
};

static float GameHeight(const TouchLayout& tLayout) {
    return (float)(tLayout.nGameHeight > 0 ? tLayout.nGameHeight : kDefaultGameHeight);
}

// The panel at the bottom is as many game pixels high at any game height; fGameHeight turns them into the picture's.
static ForbiddenSet ComputeForbidden(const RectF& rcPic, float fGameHeight) {
    ForbiddenSet tSet = {};
    if (!RectValid(rcPic)) {
        return tSet;
    }
    const float fPicW = rcPic.fRight - rcPic.fLeft;
    const float fPicH = rcPic.fBottom - rcPic.fTop;
    const float fS = fPicH / fGameHeight;
    tSet.rcBottomBar = {rcPic.fLeft, rcPic.fBottom - 56.0f * fS, rcPic.fRight, rcPic.fBottom};
    tSet.rcLeftGlobe = {rcPic.fLeft, rcPic.fBottom - 104.0f * fS, rcPic.fLeft + 120.0f * fS, rcPic.fBottom};
    tSet.rcRightGlobe = {rcPic.fRight - 120.0f * fS, rcPic.fBottom - 104.0f * fS, rcPic.fRight, rcPic.fBottom};
    const float fCx = 0.5f * (rcPic.fLeft + rcPic.fRight);
    const float fCy = 0.5f * (rcPic.fTop + rcPic.fBottom);
    const RectF rcCenter = {fCx - 0.14f * fPicW, fCy - 0.14f * fPicH, fCx + 0.14f * fPicW, fCy + 0.14f * fPicH};
    tSet.aZones[0] = tSet.rcBottomBar;
    tSet.aZones[1] = tSet.rcLeftGlobe;
    tSet.aZones[2] = tSet.rcRightGlobe;
    tSet.aZones[3] = rcCenter;
    tSet.nCount = 4;
    tSet.bHasBottom = true;
    return tSet;
}

static bool HitsForbidden(const RectF& rc, const ForbiddenSet& tForb, float fPad) {
    const RectF rcExpanded = {rc.fLeft - fPad, rc.fTop - fPad, rc.fRight + fPad, rc.fBottom + fPad};
    for (int i = 0; i < tForb.nCount; ++i) {
        if (RectsOverlap(rcExpanded, tForb.aZones[i])) {
            return true;
        }
    }
    return false;
}

static void CopyLabel(char (&szDst)[8], const char* szSrc) {
    if (szDst == szSrc) {
        return;
    }
    memset(szDst, 0, sizeof(szDst));
    if (!szSrc) {
        return;
    }
    for (size_t i = 0; i + 1 < sizeof(szDst) && szSrc[i] != '\0'; ++i) {
        szDst[i] = szSrc[i];
    }
}

static TouchControl MakeControl(int nId, TouchShape eShape, Command eCmd, float fX, float fY, float fHalfW,
                                float fHalfH, const char* szLabel) {
    TouchControl tCtrl = {};
    tCtrl.nId = nId;
    tCtrl.bMain = nId == kIdMain;
    tCtrl.eShape = eShape;
    tCtrl.eCommand = eCmd;
    tCtrl.fX = fX;
    tCtrl.fY = fY;
    tCtrl.fHalfWidth = fHalfW;
    tCtrl.fHalfHeight = fHalfH;
    CopyLabel(tCtrl.szLabel, szLabel);
    return tCtrl;
}

static bool ValidateControls(const TouchControl* pCtrls, int nCount, const RectF& rcBounds, const ForbiddenSet& tForb,
                             const RectF* pStickZone, float fBarRight, float fMinGap) {
    for (int i = 0; i < nCount; ++i) {
        const RectF rc = ControlRect(pCtrls[i]);
        if (!RectInside(rc, rcBounds)) {
            return false;
        }
        if (HitsForbidden(rc, tForb, 0.0f)) {
            return false;
        }
        // On the black bar left of the picture a control may stand in the stick's zone: it takes its fingers first.
        if (pStickZone && rc.fRight > fBarRight && RectsOverlap(rc, *pStickZone)) {
            return false;
        }
        for (int j = i + 1; j < nCount; ++j) {
            if (ControlsTooClose(pCtrls[i], pCtrls[j], fMinGap)) {
                return false;
            }
        }
    }
    return true;
}

// A column of buttons made to fit a black bar: Android's gesture strips and the cutout leave little of it.
struct BarColumn {
    float fX;
    float fTop;
    float fHalfW;
    float fHalfH;
    float fPitch;
};

static bool FitBarColumn(const RectF& rcBar, int nCount, float fWidth, float fHeight, float fGap, float fMinGap,
                         float fPixelsPerMm, BarColumn* pOut) {
    const float fMinSize = kBarButtonMinMm * fPixelsPerMm;
    const float fSpace = rcBar.fBottom - rcBar.fTop;
    const float fW = fminf(fWidth, rcBar.fRight - rcBar.fLeft - 2.0f * kBarEdgeMm * fPixelsPerMm);
    const float fH = fminf(fHeight, (fSpace - (float)(nCount - 1) * fMinGap) / (float)nCount);
    if (fW < fminf(fWidth, fMinSize) || fH < fminf(fHeight, fMinSize)) {
        return false;
    }
    const float fFreeGap = (fSpace - (float)nCount * fH) / (float)(nCount - 1);
    *pOut = {0.5f * (rcBar.fLeft + rcBar.fRight), rcBar.fTop, 0.5f * fW, 0.5f * fH, fH + fminf(fGap, fFreeGap)};
    return true;
}

static bool TryLayoutGame(const TouchLayout& tLayout, const RectF& rcBounds, const RectF& rcPic,
                          const ForbiddenSet& tForb, float fEffScale, TouchControl* pOut, int* pnOut) {
    const float fPx = tLayout.fPixelsPerMm * fEffScale;
    const float fMargin = 1.6f * fPx;
    const float fGap = 1.5f * fPx;
    const float fMinGap = fmaxf(1.0f, 1.0f * fPx);

    const RectF rcInner = {rcBounds.fLeft + fMargin, rcBounds.fTop + fMargin,
                           rcBounds.fRight - fMargin, rcBounds.fBottom - fMargin};
    if (!RectValid(rcInner)) {
        return false;
    }

    const RectF rcStickKeepOut = {0.0f, kStickZoneMinYFrac * (float)tLayout.nWindowHeight,
                                  kStickZoneMaxXFrac * (float)tLayout.nWindowWidth, (float)tLayout.nWindowHeight};

    const float fBigR = 5.5f * fPx;
    const float fSkillR = 4.25f * fPx;
    const float fSecondR = 3.6f * fPx;
    const float fArcR = 14.0f * fPx;
    const float fSecondDist = 12.4f * fPx;

    static const float kSkillAnglesDeg[5] = {167.0f, 208.5f, 250.0f, 291.5f, 333.0f};
    static const int kSkillIds[5] = {kIdSkill2, kIdSkill3, kIdSkill4, kIdSkill5, kIdSkill6};
    static const Command kSkillCmds[5] = {kCmdSkill2, kCmdSkill3, kCmdSkill4, kCmdSkill5, kCmdSkill6};
    static const char* const kSkillLabels[5] = {"2", "3", "4", "5", "6"};

    // Compute right-thumb cluster relative offsets around the main button.
    float fMaxRight = fBigR;
    float fMaxBottom = fBigR;
    for (int i = 0; i < (int)(sizeof(kSkillAnglesDeg) / sizeof(kSkillAnglesDeg[0])); ++i) {
        const float fRad = kSkillAnglesDeg[i] * kDegToRad;
        const float fDx = cosf(fRad) * fArcR;
        const float fDy = sinf(fRad) * fArcR;
        if (fDx + fSkillR > fMaxRight) fMaxRight = fDx + fSkillR;
        if (fDy + fSkillR > fMaxBottom) fMaxBottom = fDy + fSkillR;
    }
    const float fSecondDx = cosf(12.0f * kDegToRad) * fSecondDist;
    const float fSecondDy = sinf(12.0f * kDegToRad) * fSecondDist;
    if (fSecondDx + fSecondR > fMaxRight) fMaxRight = fSecondDx + fSecondR;
    if (fSecondDy + fSecondR > fMaxBottom) fMaxBottom = fSecondDy + fSecondR;

    const float fBigX = rcInner.fRight - fMaxRight;
    float fBigY = rcInner.fBottom - fMaxBottom;

    TouchControl aCluster[7];
    auto BuildCluster = [&](float fY) {
        aCluster[0] = MakeControl(kIdMain, kTouchCircle, kCmdInteract, fBigX, fY, fBigR, fBigR, "Act");
        for (int i = 0; i < (int)(sizeof(kSkillAnglesDeg) / sizeof(kSkillAnglesDeg[0])); ++i) {
            const float fRad = kSkillAnglesDeg[i] * kDegToRad;
            aCluster[1 + i] = MakeControl(kSkillIds[i], kTouchCircle, kSkillCmds[i], fBigX + cosf(fRad) * fArcR,
                                          fY + sinf(fRad) * fArcR, fSkillR, fSkillR, kSkillLabels[i]);
        }
        aCluster[6] = MakeControl(kIdSecondBar, kTouchCircle, kCmdSecondBar, fBigX + fSecondDx, fY + fSecondDy,
                                  fSecondR, fSecondR, "II");
    };

    BuildCluster(fBigY);
    if (tForb.bHasBottom) {
        float fLift = 0.0f;
        const float fClear = 0.5f * fPx;
        for (int i = 0; i < (int)(sizeof(aCluster) / sizeof(aCluster[0])); ++i) {
            const RectF rc = ControlRect(aCluster[i]);
            const RectF aBottom[3] = {tForb.rcBottomBar, tForb.rcLeftGlobe, tForb.rcRightGlobe};
            for (int z = 0; z < (int)(sizeof(aBottom) / sizeof(aBottom[0])); ++z) {
                if (rc.fLeft < aBottom[z].fRight && rc.fRight > aBottom[z].fLeft && rc.fBottom > aBottom[z].fTop - fClear) {
                    const float fNeed = rc.fBottom - (aBottom[z].fTop - fClear);
                    if (fNeed > fLift) {
                        fLift = fNeed;
                    }
                }
            }
        }
        if (fLift > 0.0f) {
            fBigY -= fLift;
            BuildCluster(fBigY);
        }
    }

    int nCount = 0;
    for (int i = 0; i < (int)(sizeof(aCluster) / sizeof(aCluster[0])); ++i) {
        pOut[nCount++] = aCluster[i];
    }

    // Left utility buttons: Esc, Map, Inv, Item, Run.
    static const int kUtilIds[5] = {kIdEscape, kIdMap, kIdInventory, kIdItemLabels, kIdToggleRun};
    static const Command kUtilCmds[5] = {kCmdEscape, kCmdMap, kCmdInventory, kCmdItemLabels, kCmdToggleRun};
    static const char* const kUtilLabels[5] = {"Esc", "Map", "Inv", "Item", "Run"};
    const float fUtilW = 8.8f * fPx;
    const float fUtilH = 7.2f * fPx;
    const float fUtilHalfW = 0.5f * fUtilW;
    const float fUtilHalfH = 0.5f * fUtilH;

    const float fLeftBarRight = RectValid(rcPic) ? fminf(rcPic.fLeft, rcInner.fRight) : rcInner.fLeft;
    const float fLeftBarW = fLeftBarRight - rcInner.fLeft;
    const float fAboveStickH = rcStickKeepOut.fTop - rcInner.fTop;
    const float fColH = 5.0f * fUtilH + 4.0f * fGap;
    const bool bGrid = fLeftBarW >= 2.0f * fUtilW + fGap && fAboveStickH >= 3.0f * fUtilH + 2.0f * fGap;
    const bool bColumn = fLeftBarW >= fUtilW &&
                         (fAboveStickH >= fColH || (!bGrid && rcInner.fTop + fColH <= kBarColumnMaxYFrac * (float)tLayout.nWindowHeight));

    BarColumn tBar;
    if (bColumn) {
        const float fColX = rcInner.fLeft + 0.5f * fLeftBarW;
        for (int i = 0; i < (int)(sizeof(kUtilIds) / sizeof(kUtilIds[0])); ++i) {
            pOut[nCount++] = MakeControl(kUtilIds[i], kTouchBar, kUtilCmds[i], fColX,
                                         rcInner.fTop + fUtilHalfH + (float)i * (fUtilH + fGap), fUtilHalfW,
                                         fUtilHalfH, kUtilLabels[i]);
        }
    } else if (bGrid) {
        const float fGridW = 2.0f * fUtilW + fGap;
        const float fStartX = rcInner.fLeft + 0.5f * (fLeftBarW - fGridW) + fUtilHalfW;
        for (int i = 0; i < (int)(sizeof(kUtilIds) / sizeof(kUtilIds[0])); ++i) {
            const int nRow = i / 2;
            const int nCol = i % 2;
            pOut[nCount++] = MakeControl(kUtilIds[i], kTouchBar, kUtilCmds[i],
                                         fStartX + (float)nCol * (fUtilW + fGap),
                                         rcInner.fTop + fUtilHalfH + (float)nRow * (fUtilH + fGap), fUtilHalfW,
                                         fUtilHalfH, kUtilLabels[i]);
        }
    } else if (RectValid(rcPic) &&
               FitBarColumn({rcBounds.fLeft, rcInner.fTop, rcPic.fLeft, kBarColumnMaxYFrac * (float)tLayout.nWindowHeight}, 5,
                            fUtilW, fUtilH, fGap, 1.05f * fMinGap, tLayout.fPixelsPerMm, &tBar)) {
        for (int i = 0; i < (int)(sizeof(kUtilIds) / sizeof(kUtilIds[0])); ++i) {
            pOut[nCount++] = MakeControl(kUtilIds[i], kTouchBar, kUtilCmds[i], tBar.fX,
                                         tBar.fTop + tBar.fHalfH + (float)i * tBar.fPitch, tBar.fHalfW, tBar.fHalfH,
                                         kUtilLabels[i]);
        }
    } else {
        const float fRowY = rcInner.fTop + fUtilHalfH;
        for (int i = 0; i < (int)(sizeof(kUtilIds) / sizeof(kUtilIds[0])); ++i) {
            pOut[nCount++] = MakeControl(kUtilIds[i], kTouchBar, kUtilCmds[i],
                                         rcInner.fLeft + fUtilHalfW + (float)i * (fUtilW + fGap), fRowY, fUtilHalfW,
                                         fUtilHalfH, kUtilLabels[i]);
        }
    }

    // Belt buttons: 1..4 on the right bar (column or 2x2) or top-right row.
    static const int kBeltIds[4] = {kIdBelt1, kIdBelt2, kIdBelt3, kIdBelt4};
    static const Command kBeltCmds[4] = {kCmdBelt1, kCmdBelt2, kCmdBelt3, kCmdBelt4};
    static const char* const kBeltLabels[4] = {"1", "2", "3", "4"};
    const float fBeltW = 7.2f * fPx;
    const float fBeltH = 7.2f * fPx;
    const float fBeltHalfW = 0.5f * fBeltW;
    const float fBeltHalfH = 0.5f * fBeltH;
    const float fBeltGap = 1.3f * fPx;

    const float fRightBarLeft = RectValid(rcPic) ? fmaxf(rcPic.fRight, rcInner.fLeft) : rcInner.fRight;
    const float fRightBarW = rcInner.fRight - fRightBarLeft;

    auto ClusterClearForBelt = [&](const TouchControl* pBelt, int nBelt) {
        for (int i = 0; i < nBelt; ++i) {
            const RectF rc = ControlRect(pBelt[i]);
            if (!RectInside(rc, rcBounds) || HitsForbidden(rc, tForb, 0.0f) || RectsOverlap(rc, rcStickKeepOut)) {
                return false;
            }
            for (int j = 0; j < nCount; ++j) {
                if (ControlsTooClose(pBelt[i], pOut[j], fMinGap)) {
                    return false;
                }
            }
        }
        return true;
    };

    TouchControl aBelt[4];
    bool bBeltPlaced = false;

    if (fRightBarW >= fBeltW) {
        const float fColX = (fRightBarW >= 2.0f * fBeltW + fGap) ? (fRightBarLeft + 0.5f * fRightBarW)
                                                                 : (rcInner.fRight - fBeltHalfW);
        for (int i = 0; i < (int)(sizeof(aBelt) / sizeof(aBelt[0])); ++i) {
            aBelt[i] = MakeControl(kBeltIds[i], kTouchBar, kBeltCmds[i], fColX,
                                   rcInner.fTop + fBeltHalfH + (float)i * (fBeltH + fBeltGap), fBeltHalfW, fBeltHalfH,
                                   kBeltLabels[i]);
        }
        if (ClusterClearForBelt(aBelt, 4)) {
            bBeltPlaced = true;
        }
    }

    if (!bBeltPlaced && fRightBarW >= 2.0f * fBeltW + fGap) {
        const float fGridW = 2.0f * fBeltW + fGap;
        const float fStartX = fRightBarLeft + 0.5f * (fRightBarW - fGridW) + fBeltHalfW;
        for (int i = 0; i < (int)(sizeof(aBelt) / sizeof(aBelt[0])); ++i) {
            const int nRow = i / 2;
            const int nCol = i % 2;
            aBelt[i] = MakeControl(kBeltIds[i], kTouchBar, kBeltCmds[i],
                                   fStartX + (float)nCol * (fBeltW + fGap),
                                   rcInner.fTop + fBeltHalfH + (float)nRow * (fBeltH + fGap), fBeltHalfW, fBeltHalfH,
                                   kBeltLabels[i]);
        }
        if (ClusterClearForBelt(aBelt, 4)) {
            bBeltPlaced = true;
        }
    }

    if (!bBeltPlaced && RectValid(rcPic)) {
        // Down to the highest button of the cluster that reaches into the bar.
        float fBottom = rcInner.fBottom;
        for (int i = 0; i < (int)(sizeof(aCluster) / sizeof(aCluster[0])); ++i) {
            const RectF rc = ControlRect(aCluster[i]);
            if (rc.fRight > rcPic.fRight) {
                fBottom = fminf(fBottom, rc.fTop - 1.05f * fMinGap);
            }
        }
        if (FitBarColumn({rcPic.fRight, rcInner.fTop, rcBounds.fRight, fBottom}, 4, fBeltW, fBeltH, fBeltGap, 1.05f * fMinGap,
                         tLayout.fPixelsPerMm, &tBar)) {
            for (int i = 0; i < (int)(sizeof(aBelt) / sizeof(aBelt[0])); ++i) {
                aBelt[i] = MakeControl(kBeltIds[i], kTouchBar, kBeltCmds[i], tBar.fX,
                                       tBar.fTop + tBar.fHalfH + (float)i * tBar.fPitch, tBar.fHalfW, tBar.fHalfH,
                                       kBeltLabels[i]);
            }
            bBeltPlaced = ClusterClearForBelt(aBelt, 4);
        }
    }

    if (!bBeltPlaced) {
        const float fRowY = rcInner.fTop + fBeltHalfH;
        for (int i = 0; i < (int)(sizeof(aBelt) / sizeof(aBelt[0])); ++i) {
            aBelt[i] = MakeControl(kBeltIds[i], kTouchBar, kBeltCmds[i],
                                   rcInner.fRight - fBeltHalfW - (float)(3 - i) * (fBeltW + fGap), fRowY, fBeltHalfW,
                                   fBeltHalfH, kBeltLabels[i]);
        }
        bBeltPlaced = true;
    }

    for (int i = 0; i < (int)(sizeof(aBelt) / sizeof(aBelt[0])); ++i) {
        pOut[nCount++] = aBelt[i];
    }

    // "+Stat" and "+Skill": a pair in the highest clear spot right of the middle, away from the chat lines at the top left (UI/Text.cpp).
    const RectF rcTop = RectValid(rcPic) ? rcPic : rcInner;
    const float fPicH = rcTop.fBottom - rcTop.fTop;
    const float fMiddle = 0.5f * (rcTop.fLeft + rcTop.fRight);
    // Best just right of a monster's name (UI/ui.cpp DrawMonsterHealthBar), else as near to that as there is room.
    const float fBestLeft = fMiddle + kMonsterNameHalfWidth * fPicH / GameHeight(tLayout);
    float fUpW = kLevelUpWidthMm * fPx;
    float fUpH = kLevelUpHeightMm * fPx;
    float fRowLeft = 0.0f;
    float fRowTop = 0.0f;
    bool bStacked = false;
    // The highest spot, and in that the nearest to the best, is at the top or just under a control, and beside one or at an end.
    auto FindSpot = [&]() {
        const float fRowW = bStacked ? fUpW : 2.0f * fUpW + fGap;
        const float fRowH = bStacked ? 2.0f * fUpH + fGap : fUpH;
        const float fMostLeft = fminf(rcTop.fRight, rcInner.fRight) - fRowW;
        const float fLowest = rcTop.fTop + kLevelUpMaxYFrac * fPicH - fRowH;
        const float fAway = 1.02f * fMinGap;
        bool bFound = false;
        for (int i = -1; i < nCount; ++i) {
            const float fTop = i < 0 ? rcInner.fTop : ControlRect(pOut[i]).fBottom + fAway;
            if (fTop < rcInner.fTop || fTop > fLowest || (bFound && fTop > fRowTop)) {
                continue;
            }
            for (int j = -2; j < 2 * nCount; ++j) {
                float fLeft = j == -2 ? fminf(fBestLeft, fMostLeft) : fMiddle;
                if (j >= 0) {
                    const RectF rc = ControlRect(pOut[j / 2]);
                    fLeft = j % 2 ? rc.fRight + fAway : rc.fLeft - fAway - fRowW;
                }
                const RectF rcRow = {fLeft, fTop, fLeft + fRowW, fTop + fRowH};
                bool bClear = fLeft >= fMiddle && fLeft <= fMostLeft && RectInside(rcRow, rcBounds) &&
                              !HitsForbidden(rcRow, tForb, 0.0f);
                for (int k = 0; bClear && k < nCount; ++k) {
                    const RectF rc = ControlRect(pOut[k]);
                    bClear = !RectsOverlap({rc.fLeft - fMinGap, rc.fTop - fMinGap, rc.fRight + fMinGap, rc.fBottom + fMinGap}, rcRow);
                }
                if (bClear && (!bFound || fTop < fRowTop || fabsf(fLeft - fBestLeft) < fabsf(fRowLeft - fBestLeft))) {
                    fRowLeft = fLeft;
                    fRowTop = fTop;
                    bFound = true;
                }
            }
        }
        return bFound;
    };
    auto FindEither = [&]() {
        bStacked = false;
        if (FindSpot()) {
            return true;
        }
        bStacked = true;
        return FindSpot();
    };
    // Where a large control scale leaves no room for a row or a stack, these two alone give way: square first, then down to their
    // height at scale 1.
    const float fLeastH = fminf(fUpH, kLevelUpHeightMm * tLayout.fPixelsPerMm);
    while (!FindEither()) {
        if (fUpW > fUpH) {
            fUpW = fmaxf(0.95f * fUpW, fUpH);
        } else if (fUpH > fLeastH) {
            fUpW = fUpH = fmaxf(0.95f * fUpH, fLeastH);
        } else {
            return false;
        }
    }
    pOut[nCount++] = MakeControl(kIdNewStats, kTouchBar, kCmdCharacter, fRowLeft + 0.5f * fUpW, fRowTop + 0.5f * fUpH,
                                 0.5f * fUpW, 0.5f * fUpH, "+Stat");
    pOut[nCount++] = MakeControl(kIdNewSkills, kTouchBar, kCmdSkillTree, fRowLeft + (bStacked ? 0.5f * fUpW : 1.5f * fUpW + fGap),
                                 fRowTop + (bStacked ? 1.5f * fUpH + fGap : 0.5f * fUpH), 0.5f * fUpW, 0.5f * fUpH, "+Skill");

    if (!ValidateControls(pOut, nCount, rcBounds, tForb, &rcStickKeepOut, rcPic.fLeft, fMinGap)) {
        return false;
    }
    *pnOut = nCount;
    return true;
}

static bool TryLayoutMenu(const TouchLayout& tLayout, const RectF& rcBounds, const RectF& rcPic,
                          const ForbiddenSet& tForb, float fEffScale, TouchControl* pOut, int* pnOut) {
    const float fPx = tLayout.fPixelsPerMm * fEffScale;
    const float fMargin = 1.6f * fPx;
    const float fMinGap = fmaxf(1.0f, 1.0f * fPx);

    const RectF rcInner = {rcBounds.fLeft + fMargin, rcBounds.fTop + fMargin,
                           rcBounds.fRight - fMargin, rcBounds.fBottom - fMargin};
    if (!RectValid(rcInner)) {
        return false;
    }

    const float fEscW = 9.5f * fPx;
    const float fEscH = 7.5f * fPx;
    const float fShiftW = 10.5f * fPx;
    const float fShiftH = 7.5f * fPx;
    const float fGearR = 4.0f * fPx;

    const float fLeftBarRight = RectValid(rcPic) ? fminf(rcPic.fLeft, rcInner.fRight) : rcInner.fLeft;
    const float fLeftBarW = fLeftBarRight - rcInner.fLeft;
    const float fRightBarLeft = RectValid(rcPic) ? fmaxf(rcPic.fRight, rcInner.fLeft) : rcInner.fRight;
    const float fRightBarW = rcInner.fRight - fRightBarLeft;

    const float fEscX = (fLeftBarW >= fEscW) ? (rcInner.fLeft + 0.5f * fLeftBarW) : (rcInner.fLeft + 0.5f * fEscW);
    const float fEscY = rcInner.fTop + 0.5f * fEscH;

    const float fShiftX = (fLeftBarW >= fShiftW) ? (rcInner.fLeft + 0.5f * fLeftBarW)
                                                 : (rcInner.fLeft + 0.5f * fShiftW);
    float fShiftY = rcInner.fBottom - 0.5f * fShiftH;

    const float fGearX = (fRightBarW >= 2.0f * fGearR) ? (fRightBarLeft + 0.5f * fRightBarW)
                                                       : (rcInner.fRight - fGearR);
    const float fGearY = rcInner.fTop + fGearR;

    TouchControl tShift = MakeControl(kIdMenuShift, kTouchBar, kCmdMenuShift, fShiftX, fShiftY, 0.5f * fShiftW,
                                      0.5f * fShiftH, "Shift");
    if (tForb.bHasBottom) {
        const RectF rc = ControlRect(tShift);
        const RectF aBottom[3] = {tForb.rcBottomBar, tForb.rcLeftGlobe, tForb.rcRightGlobe};
        const float fClear = 0.5f * fPx;
        float fLift = 0.0f;
        for (int z = 0; z < (int)(sizeof(aBottom) / sizeof(aBottom[0])); ++z) {
            if (rc.fLeft < aBottom[z].fRight && rc.fRight > aBottom[z].fLeft && rc.fBottom > aBottom[z].fTop - fClear) {
                const float fNeed = rc.fBottom - (aBottom[z].fTop - fClear);
                if (fNeed > fLift) {
                    fLift = fNeed;
                }
            }
        }
        tShift.fY -= fLift;
    }

    pOut[0] = MakeControl(kIdMenuBack, kTouchBar, kCmdMenuBack, fEscX, fEscY, 0.5f * fEscW, 0.5f * fEscH, "Esc");
    pOut[1] = tShift;
    pOut[2] = MakeControl(kIdMenuRemap, kTouchGear, kCmdMenuRemap, fGearX, fGearY, fGearR, fGearR, "");
    int nCount = 3;
    if (tLayout.bControls && tLayout.bMove) {
        const float fMoveGap = 2.5f * fPx;
        pOut[nCount++] = MakeControl(kIdMenuMove, kTouchBar, kNoCommand, tShift.fX, tShift.fY - fShiftH - fMoveGap,
                                     0.5f * fShiftW, 0.5f * fShiftH, "Move");
    }

    if (!ValidateControls(pOut, nCount, rcBounds, tForb, nullptr, 0.0f, fMinGap)) {
        return false;
    }
    *pnOut = nCount;
    return true;
}

// The skill slots: two rows at the top of the picture, between Esc and the gear, ending above the open skill list.
static int LayoutSlots(const TouchLayout& tLayout, const RectF& rcBounds, const RectF& rcPic, float fEffScale,
                       const TouchControl& tEsc, const TouchControl& tGear, TouchControl* pOut) {
    const float fPx = tLayout.fPixelsPerMm * fEffScale;
    const float fGap = 1.1f * fPx;  // more than two hit areas' reach
    const RectF rcArea = RectValid(rcPic) ? rcPic : rcBounds;
    const float fCx = 0.5f * (rcArea.fLeft + rcArea.fRight);
    const float fLeft = fmaxf(fmaxf(rcArea.fLeft, rcBounds.fLeft), tEsc.fX + tEsc.fHalfWidth) + fGap;
    const float fRight = fminf(fminf(rcArea.fRight, rcBounds.fRight), tGear.fX - tGear.fHalfWidth) - fGap;
    const float fTop = fmaxf(rcArea.fTop + fGap, rcBounds.fTop + kTouchSlopMm * fPx);  // a small margin: height is short at 480
    const float fListTop = fmaxf(0.0f, 1.0f - kSkillListReach / GameHeight(tLayout));  // of the picture's height
    const float fEnd = rcArea.fTop + fListTop * (rcArea.fBottom - rcArea.fTop) - fGap;
    const float fWidth = fminf(kSlotWidthMm * fPx,
                               (2.0f * fminf(fCx - fLeft, fRight - fCx) - (float)(kSlotsInRow - 1) * fGap) / (float)kSlotsInRow);
    const float fHeight = fminf(kSlotHeightMm * fPx, 0.5f * (fEnd - fTop - fGap));
    if (!(fWidth > 0.0f && fHeight > 0.0f)) {
        return 0;
    }
    const float fFirstX = fCx - 0.5f * ((float)(kSlotsInRow - 1) * (fWidth + fGap));
    for (int i = 0; i < kTouchSlots; ++i) {
        char szNumber[8] = {};
        const int nNumber = i + 1;
        int nLength = 0;
        if (nNumber >= 10) {
            szNumber[nLength++] = (char)('0' + nNumber / 10);
        }
        szNumber[nLength] = (char)('0' + nNumber % 10);
        pOut[i] = MakeControl(kIdSlot1 + i, kTouchSlot, (Command)(kCmdSkill1 + i),
                              fFirstX + (float)(i % kSlotsInRow) * (fWidth + fGap),
                              fTop + 0.5f * fHeight + (float)(i / kSlotsInRow) * (fHeight + fGap), 0.5f * fWidth, 0.5f * fHeight,
                              szNumber);
    }
    return kTouchSlots;
}

static bool IsSlotControl(int nId) {
    return nId >= kIdSlot1 && nId < kIdSlot1 + kTouchSlots;
}

static bool IsAimableControl(int nId) {
    return nId >= kIdMain && nId <= kIdSkill6;
}

static bool HitTestControl(const TouchControl& tCtrl, float fX, float fY, float fSlop) {
    if (tCtrl.eShape == kTouchCircle || tCtrl.eShape == kTouchGear) {
        const float fDx = fX - tCtrl.fX;
        const float fDy = fY - tCtrl.fY;
        const float fReach = tCtrl.fHalfWidth + fSlop;
        return fDx * fDx + fDy * fDy <= fReach * fReach;
    }
    return fabsf(fX - tCtrl.fX) <= tCtrl.fHalfWidth + fSlop && fabsf(fY - tCtrl.fY) <= tCtrl.fHalfHeight + fSlop;
}

}  // namespace

struct TouchLogic {
    Context eContext = kContextMenu;

    bool bHasLayout = false;
    bool bLayoutValid = false;
    TouchLayout tLayout = {};
    RectF rcBounds = {};
    RectF rcPic = {};
    ForbiddenSet tForb = {};
    float fGameScale = 1.0f;
    float fMenuScale = 1.0f;

    TouchControl aGameControls[kMaxStaticControls] = {};
    int nGameControls = 0;
    TouchControl aMenuControls[kMaxStaticControls] = {};
    int nMenuControls = 0;

    FingerSlot aFingers[kMaxFingers] = {};
    uint64_t nNextPressSeq = 1;

    bool bSecondBarLatched = false;
    bool bMenuShiftLatched = false;
    bool bMoveTapped = false;
    int nArmedSlot = -1;

    bool bStickActive = false;
    float fStickX = 0.0f;
    float fStickY = 0.0f;
    float fStickKnobX = 0.0f;
    float fStickKnobY = 0.0f;
    float fMoveX = 0.0f;
    float fMoveY = 0.0f;

    CommandTrack aCommands[kCommandCount] = {};

    // Game pointer alternating press/release queue and Menu tap/long-press state.
    bool bPtrHeld = false;
    bool bPtrOutDown = false;
    PointerEdge aPtrEdges[kMaxPointerEdges] = {};  // a ring, oldest at nPtrFirst
    int nPtrFirst = 0;
    int nPtrEdges = 0;
    float fPtrCurX = 0.0f;
    float fPtrCurY = 0.0f;
    float fPtrGivenX = 0.0f;  // where the last step put the game pointer: a release nobody made goes there
    float fPtrGivenY = 0.0f;
    float fPtrDownX = 0.0f;
    float fPtrDownY = 0.0f;
    uint64_t nPtrSeq = 0;  // the pointer finger's nPressSeq
    float fPtrUpX = 0.0f;
    float fPtrUpY = 0.0f;
    uint64_t nPtrDownTimeMs = 0;
    bool bPtrMoved = false;
    bool bPtrRightClicked = false;
    bool bPendingMenuClick = false;
    bool bPendingMenuRightClick = false;
    bool bPendingMenuReleasePos = false;
    float fMenuClickX = 0.0f;
    float fMenuClickY = 0.0f;
    uint64_t nMenuClickDownMs = 0;  // the waiting click's own, as the finger may have come down again
};

namespace {

static const TouchControl* CurrentControls(const TouchLogic* pLogic, int* pnCount) {
    if (!pLogic->bLayoutValid) {
        *pnCount = 0;
        return nullptr;
    }
    if (pLogic->eContext == kContextGame) {
        *pnCount = pLogic->nGameControls;
        return pLogic->aGameControls;
    }
    *pnCount = pLogic->nMenuControls;
    return pLogic->aMenuControls;
}

static const TouchControl* FindControlById(const TouchLogic* pLogic, int nId) {
    int nCount = 0;
    const TouchControl* pCtrls = CurrentControls(pLogic, &nCount);
    for (int i = 0; i < nCount; ++i) {
        if (pCtrls[i].nId == nId) {
            return &pCtrls[i];
        }
    }
    return nullptr;
}

static Command EffectiveCommandForControl(const TouchLogic* pLogic, const TouchControl& tCtrl) {
    if (pLogic->bSecondBarLatched) {
        switch (tCtrl.nId) {
            case kIdMain: return kCmdSkill7;
            case kIdSkill2: return kCmdSkill8;
            case kIdSkill3: return kCmdSkill9;
            case kIdSkill4: return kCmdSkill10;
            case kIdSkill5: return kCmdSkill11;
            case kIdSkill6: return kCmdSkill12;
            default: break;
        }
    }
    return tCtrl.eCommand;
}

static const char* EffectiveLabelForControl(const TouchLogic* pLogic, const TouchControl& tCtrl) {
    if (pLogic->bSecondBarLatched) {
        switch (tCtrl.nId) {
            case kIdMain: return "7";
            case kIdSkill2: return "8";
            case kIdSkill3: return "9";
            case kIdSkill4: return "10";
            case kIdSkill5: return "11";
            case kIdSkill6: return "12";
            default: break;
        }
    }
    return tCtrl.szLabel;
}

static void TakeEdges(CommandTrack* pTrack, int nEdges) {
    pTrack->nPendingEdges = (uint8_t)(pTrack->nPendingEdges - nEdges);
    pTrack->nCancelledEdges >>= nEdges;
}

static void SetCommandLive(TouchLogic* pLogic, Command eCmd, bool bLive) {
    if (eCmd >= kCommandCount) {
        return;
    }
    CommandTrack& tTrack = pLogic->aCommands[eCmd];
    if (tTrack.bLiveDown == bLive) {
        return;
    }
    tTrack.bLiveDown = bLive;
    if (tTrack.nPendingEdges >= 16) {
        TakeEdges(&tTrack, 2);
    }
    tTrack.nPendingEdges++;
}

static void RecomputeLiveCommands(TouchLogic* pLogic) {
    uint64_t nLiveMask = 0;
    if (pLogic->bSecondBarLatched) {
        nLiveMask |= CommandBit(kCmdSecondBar);
    }
    if (pLogic->bMenuShiftLatched) {
        nLiveMask |= CommandBit(kCmdMenuShift);
    }
    for (int i = 0; i < kMaxFingers; ++i) {
        const FingerSlot& tSlot = pLogic->aFingers[i];
        if (!tSlot.bUsed || tSlot.eOwner != kOwnerControl) {
            continue;
        }
        if (tSlot.eBoundCmd == kCmdSecondBar || tSlot.eBoundCmd == kCmdMenuShift) {
            continue;
        }
        nLiveMask |= CommandBit(tSlot.eBoundCmd);
    }
    for (int c = 0; c < kCommandCount; ++c) {
        const Command eCmd = (Command)c;
        SetCommandLive(pLogic, eCmd, (nLiveMask & CommandBit(eCmd)) != 0);
    }
}

// The same after fingers or latches were taken away: what goes up by it is marked as cancelled.
static void RecomputeAfterCancel(TouchLogic* pLogic) {
    uint64_t nWasLive = 0;
    for (int c = 0; c < kCommandCount; ++c) {
        if (pLogic->aCommands[c].bLiveDown) {
            nWasLive |= CommandBit((Command)c);
        }
    }
    RecomputeLiveCommands(pLogic);
    for (int c = 0; c < kCommandCount; ++c) {
        CommandTrack& tTrack = pLogic->aCommands[c];
        if (!tTrack.bLiveDown && (nWasLive & CommandBit((Command)c))) {
            tTrack.nCancelledEdges |= 1u << (tTrack.nPendingEdges - 1);
        }
    }
}

static void PushPointerEdge(TouchLogic* pLogic, bool bDown, uint64_t nSeq, float fX, float fY, uint64_t nDownMs = 0) {
    if (pLogic->nPtrEdges < kMaxPointerEdges) {
        pLogic->aPtrEdges[(pLogic->nPtrFirst + pLogic->nPtrEdges) % kMaxPointerEdges] = {bDown, nSeq, fX, fY, nDownMs};
        pLogic->nPtrEdges++;
    }
}

// A press is taken only with room for its release too, so a full ring loses whole presses and never leaves the button down.
static bool PushPointerPress(TouchLogic* pLogic, uint64_t nSeq, float fX, float fY, uint64_t nDownMs) {
    if (pLogic->nPtrEdges + 2 > kMaxPointerEdges) {
        return false;
    }
    PushPointerEdge(pLogic, true, nSeq, fX, fY, nDownMs);
    return true;
}

// Takes back a press nobody has seen; it is the newest edge, as nothing is queued behind a finger that is down.
static bool DropPointerPress(TouchLogic* pLogic, uint64_t nSeq) {
    if (pLogic->nPtrEdges == 0) {
        return false;
    }
    const PointerEdge& tLast = pLogic->aPtrEdges[(pLogic->nPtrFirst + pLogic->nPtrEdges - 1) % kMaxPointerEdges];
    if (!tLast.bDown || tLast.nSeq != nSeq) {
        return false;
    }
    pLogic->nPtrEdges--;
    return true;
}

static void ClearStick(TouchLogic* pLogic) {
    pLogic->bStickActive = false;
    pLogic->fStickX = 0.0f;
    pLogic->fStickY = 0.0f;
    pLogic->fStickKnobX = 0.0f;
    pLogic->fStickKnobY = 0.0f;
    pLogic->fMoveX = 0.0f;
    pLogic->fMoveY = 0.0f;
}

static void UpdateStickFromFinger(TouchLogic* pLogic, float fX, float fY) {
    const float fRadius = kStickRadiusMm * pLogic->tLayout.fPixelsPerMm * pLogic->fGameScale;
    if (fRadius <= 0.0f) {
        pLogic->fStickKnobX = 0.0f;
        pLogic->fStickKnobY = 0.0f;
        pLogic->fMoveX = 0.0f;
        pLogic->fMoveY = 0.0f;
        return;
    }
    const float fDx = fX - pLogic->fStickX;
    const float fDy = fY - pLogic->fStickY;
    const float fDist = hypotf(fDx, fDy);
    const float fLen = fDist / fRadius;
    if (fDist <= 1e-6f) {
        pLogic->fStickKnobX = 0.0f;
        pLogic->fStickKnobY = 0.0f;
        pLogic->fMoveX = 0.0f;
        pLogic->fMoveY = 0.0f;
        return;
    }
    const float fUx = fDx / fDist;
    const float fUy = fDy / fDist;
    const float fKnobMag = fLen > 1.0f ? 1.0f : fLen;
    pLogic->fStickKnobX = fUx * fKnobMag;
    pLogic->fStickKnobY = fUy * fKnobMag;

    if (fLen <= kStickDeadZone) {
        pLogic->fMoveX = 0.0f;
        pLogic->fMoveY = 0.0f;
    } else {
        const float fClamped = fLen > 1.0f ? 1.0f : fLen;
        const float fMag = (fClamped - kStickDeadZone) / (1.0f - kStickDeadZone);
        pLogic->fMoveX = fUx * fMag;
        pLogic->fMoveY = fUy * fMag;
    }
}

static bool InStickZone(const TouchLogic* pLogic, float fX, float fY) {
    if (!pLogic->bLayoutValid || !pLogic->tLayout.bControls || pLogic->eContext != kContextGame) {
        return false;
    }
    const float fW = (float)pLogic->tLayout.nWindowWidth;
    const float fH = (float)pLogic->tLayout.nWindowHeight;
    if (fX < 0.0f || fX > kStickZoneMaxXFrac * fW || fY < kStickZoneMinYFrac * fH || fY > fH) {
        return false;
    }
    if (pLogic->tForb.bHasBottom) {
        if (PointInRect(fX, fY, pLogic->tForb.rcBottomBar) ||
            PointInRect(fX, fY, pLogic->tForb.rcLeftGlobe) ||
            PointInRect(fX, fY, pLogic->tForb.rcRightGlobe)) {
            return false;
        }
    }
    return true;
}

static bool DraggedPast(const TouchLogic* pLogic, const FingerSlot& tSlot, float fX, float fY) {
    return hypotf(fX - tSlot.fDownX, fY - tSlot.fDownY) > kStickDragMm * pLogic->tLayout.fPixelsPerMm;
}

static void BecomeStick(TouchLogic* pLogic, FingerSlot* pSlot) {
    pSlot->eOwner = kOwnerStick;
    pLogic->bStickActive = true;
    pLogic->fStickX = pSlot->fDownX;
    pLogic->fStickY = pSlot->fDownY;
    UpdateStickFromFinger(pLogic, pSlot->fX, pSlot->fY);
}

// A press and a release at one point, in two steps, for a finger that has already lifted.
static void QueuePointerTap(TouchLogic* pLogic, uint64_t nSeq, float fX, float fY, uint64_t nDownMs) {
    if (PushPointerPress(pLogic, nSeq, fX, fY, nDownMs)) {
        PushPointerEdge(pLogic, false, nSeq, fX, fY);
    }
}

static void LiftControlFingers(TouchLogic* pLogic) {
    for (int i = 0; i < kMaxFingers; ++i) {
        FingerSlot& tSlot = pLogic->aFingers[i];
        if (!tSlot.bUsed) {
            continue;
        }
        if (tSlot.eOwner == kOwnerControl || tSlot.eOwner == kOwnerStick || tSlot.eOwner == kOwnerPending) {
            tSlot.eOwner = kOwnerIgnored;
            tSlot.nControlId = 0;
            tSlot.eBoundCmd = kNoCommand;
            tSlot.bCanAim = false;
        }
    }
    ClearStick(pLogic);
    pLogic->bSecondBarLatched = false;
    pLogic->bMenuShiftLatched = false;
    pLogic->bMoveTapped = false;
    RecomputeAfterCancel(pLogic);
}

static void ReleaseAllForContextOrReset(TouchLogic* pLogic, bool bClearSlots) {
    for (int i = 0; i < kMaxFingers; ++i) {
        if (bClearSlots) {
            pLogic->aFingers[i] = {};
        } else if (pLogic->aFingers[i].bUsed) {
            pLogic->aFingers[i].eOwner = kOwnerIgnored;
            pLogic->aFingers[i].nControlId = 0;
            pLogic->aFingers[i].eBoundCmd = kNoCommand;
            pLogic->aFingers[i].bCanAim = false;
        }
    }
    ClearStick(pLogic);
    pLogic->bSecondBarLatched = false;
    pLogic->bMenuShiftLatched = false;
    pLogic->bMoveTapped = false;

    for (int c = 0; c < kCommandCount; ++c) {
        CommandTrack& tTrack = pLogic->aCommands[c];
        // One release is left of a press that was reported: taken away now, or as the last one waiting was. Without one, nothing is.
        const bool bCancelled = tTrack.bLiveDown || (tTrack.nPendingEdges > 0 && (tTrack.nCancelledEdges >> (tTrack.nPendingEdges - 1)) != 0);
        tTrack.bLiveDown = false;
        tTrack.nPendingEdges = tTrack.bOutDown ? 1 : 0;
        tTrack.nCancelledEdges = tTrack.bOutDown && bCancelled ? 1u : 0u;
    }

    pLogic->bPtrHeld = false;
    pLogic->nPtrEdges = 0;
    if (pLogic->bPtrOutDown) {
        PushPointerEdge(pLogic, false, 0, pLogic->fPtrGivenX, pLogic->fPtrGivenY);
    }
    pLogic->fPtrUpX = pLogic->fPtrCurX;
    pLogic->fPtrUpY = pLogic->fPtrCurY;
    pLogic->bPtrMoved = false;
    pLogic->bPtrRightClicked = false;
    pLogic->bPendingMenuClick = false;
    pLogic->bPendingMenuRightClick = false;
    pLogic->bPendingMenuReleasePos = false;
}

static FingerSlot* FindFinger(TouchLogic* pLogic, uint64_t nFinger) {
    for (int i = 0; i < kMaxFingers; ++i) {
        if (pLogic->aFingers[i].bUsed && pLogic->aFingers[i].nFinger == nFinger) {
            return &pLogic->aFingers[i];
        }
    }
    return nullptr;
}

static bool HasPendingFinger(const TouchLogic* pLogic) {
    for (int i = 0; i < kMaxFingers; ++i) {
        if (pLogic->aFingers[i].bUsed && pLogic->aFingers[i].eOwner == kOwnerPending) {
            return true;
        }
    }
    return false;
}

static float TouchSlop(const TouchLogic* pLogic) {
    return kTouchSlopMm * pLogic->tLayout.fPixelsPerMm *
           (pLogic->eContext == kContextGame ? pLogic->fGameScale : pLogic->fMenuScale);
}

static bool HasSlots(const TouchLogic* pLogic) {
    return pLogic->bLayoutValid && pLogic->tLayout.bControls && pLogic->tLayout.bSlots;
}

static bool HasFingerOnControl(const TouchLogic* pLogic, int nId) {
    for (int i = 0; i < kMaxFingers; ++i) {
        const FingerSlot& tSlot = pLogic->aFingers[i];
        if (tSlot.bUsed && tSlot.eOwner == kOwnerControl && tSlot.nControlId == nId) {
            return true;
        }
    }
    return false;
}

static FingerSlot* AllocFinger(TouchLogic* pLogic) {
    for (int i = 0; i < kMaxFingers; ++i) {
        if (!pLogic->aFingers[i].bUsed) {
            return &pLogic->aFingers[i];
        }
    }
    return nullptr;
}

static float SearchScale(const TouchLayout& tLayout, const RectF& rcBounds, const RectF& rcPic,
                         const ForbiddenSet& tForb, bool bGame, TouchControl* pOut, int* pnOut) {
    auto Try = [&](float fScale) {
        if (bGame) {
            return TryLayoutGame(tLayout, rcBounds, rcPic, tForb, fScale, pOut, pnOut);
        }
        return TryLayoutMenu(tLayout, rcBounds, rcPic, tForb, fScale, pOut, pnOut);
    };
    if (Try(tLayout.fScale)) {
        return tLayout.fScale;
    }
    float fLo = 0.0f;
    float fHi = tLayout.fScale;
    float fBest = 0.0f;
    for (int nIter = 0; nIter < 24; ++nIter) {
        const float fMid = 0.5f * (fLo + fHi);
        if (fMid <= 1e-4f) {
            break;
        }
        if (Try(fMid)) {
            fBest = fMid;
            fLo = fMid;
        } else {
            fHi = fMid;
        }
    }
    if (fBest > 0.0f) {
        Try(fBest);
    } else {
        *pnOut = 0;
    }
    return fBest;
}

static void CheckMenuMoveThreshold(TouchLogic* pLogic, float fX, float fY) {
    if (pLogic->bPtrMoved) {
        return;
    }
    const float fPxPerMm = (pLogic->bLayoutValid && pLogic->tLayout.fPixelsPerMm > 0.0f)
                               ? pLogic->tLayout.fPixelsPerMm
                               : 10.0f;
    const float fThresh = kMenuMoveThresholdMm * fPxPerMm;
    if (hypotf(fX - pLogic->fPtrDownX, fY - pLogic->fPtrDownY) > fThresh) {
        pLogic->bPtrMoved = true;
    }
}

}  // namespace

TouchLogic* CreateTouchLogic() {
    return new TouchLogic;
}

void DestroyTouchLogic(TouchLogic* pLogic) {
    delete pLogic;
}

void SetTouchLayout(TouchLogic* pLogic, const TouchLayout& tLayout) {
    if (!pLogic) {
        return;
    }
    if (pLogic->bHasLayout && SameLayout(pLogic->tLayout, tLayout)) {
        return;
    }
    const bool bWasControls = pLogic->bLayoutValid && pLogic->tLayout.bControls;
    const bool bWasMoveOn = pLogic->bHasLayout && pLogic->tLayout.bMoveOn;
    pLogic->bHasLayout = true;
    pLogic->tLayout = tLayout;
    if (!tLayout.bControls || !tLayout.bSlots) {
        pLogic->nArmedSlot = -1;
    }
    if (!tLayout.bControls || !tLayout.bMove) {
        pLogic->bMoveTapped = false;
    }
    if (tLayout.bControls && tLayout.bMove && tLayout.bMoveOn && !bWasMoveOn && pLogic->bMenuShiftLatched) {
        pLogic->bMenuShiftLatched = false;
        RecomputeLiveCommands(pLogic);
    }

    const bool bGoodDims = tLayout.nWindowWidth > 0 && tLayout.nWindowHeight > 0 &&
                           isfinite(tLayout.fPixelsPerMm) && tLayout.fPixelsPerMm > 0.0f &&
                           isfinite(tLayout.fScale) && tLayout.fScale > 0.0f;
    if (!bGoodDims) {
        pLogic->bLayoutValid = false;
        pLogic->nArmedSlot = -1;
        pLogic->rcBounds = {};
        pLogic->rcPic = {};
        pLogic->tForb = {};
        pLogic->nGameControls = 0;
        pLogic->nMenuControls = 0;
        LiftControlFingers(pLogic);
        return;
    }

    pLogic->rcBounds = ClampRectToWindow(tLayout.rcSafe, tLayout.nWindowWidth, tLayout.nWindowHeight);
    pLogic->rcPic = ClampRectToWindow(tLayout.rcPicture, tLayout.nWindowWidth, tLayout.nWindowHeight);
    pLogic->tForb = ComputeForbidden(pLogic->rcPic, GameHeight(tLayout));
    pLogic->bLayoutValid = true;

    if ((!tLayout.bControls && !tLayout.bMenuKeys) || !RectValid(pLogic->rcBounds)) {
        pLogic->nGameControls = 0;
        pLogic->nMenuControls = 0;
        if (bWasControls || !tLayout.bControls) {
            LiftControlFingers(pLogic);
        }
        return;
    }

    pLogic->nGameControls = 0;
    if (tLayout.bControls) {
        pLogic->fGameScale = SearchScale(tLayout, pLogic->rcBounds, pLogic->rcPic, pLogic->tForb, true,
                                         pLogic->aGameControls, &pLogic->nGameControls);
        // Laid out with both, then filtered: nothing else moves as they come and go.
        int nShown = 0;
        for (int i = 0; i < pLogic->nGameControls; ++i) {
            const int nId = pLogic->aGameControls[i].nId;
            if ((nId != kIdNewStats || tLayout.bNewStats) && (nId != kIdNewSkills || tLayout.bNewSkills)) {
                pLogic->aGameControls[nShown++] = pLogic->aGameControls[i];
            }
        }
        pLogic->nGameControls = nShown;
    } else if (bWasControls) {
        LiftControlFingers(pLogic);
    }
    TouchLayout tMenu = tLayout;
    tMenu.fScale = fminf(tLayout.fScale, kMaxMenuScale);
    pLogic->fMenuScale = SearchScale(tMenu, pLogic->rcBounds, pLogic->rcPic, pLogic->tForb, false,
                                     pLogic->aMenuControls, &pLogic->nMenuControls);
    // Laid out with all three, then filtered, so that Esc and Shift stay put as the gear comes and goes.
    TouchControl aSlots[kTouchSlots];
    int nSlots = 0;
    if (tLayout.bControls && tLayout.bSlots && pLogic->nMenuControls >= 3) {
        nSlots = LayoutSlots(tLayout, pLogic->rcBounds, pLogic->rcPic, pLogic->fMenuScale, pLogic->aMenuControls[0],
                             pLogic->aMenuControls[2], aSlots);
    }
    int nKept = 0;
    for (int i = 0; i < pLogic->nMenuControls; ++i) {
        const int nId = pLogic->aMenuControls[i].nId;
        if ((nId != kIdMenuShift || tLayout.bControls) && (nId != kIdMenuRemap || tLayout.bGear) &&
            (nId != kIdMenuMove || (tLayout.bControls && tLayout.bMove))) {
            pLogic->aMenuControls[nKept++] = pLogic->aMenuControls[i];
        }
    }
    for (int i = 0; i < nSlots; ++i) {
        pLogic->aMenuControls[nKept++] = aSlots[i];
    }
    pLogic->nMenuControls = nKept;

    if (pLogic->nGameControls == 0 && pLogic->eContext == kContextGame) {
        LiftControlFingers(pLogic);
    } else if (pLogic->nMenuControls == 0 && pLogic->eContext == kContextMenu) {
        LiftControlFingers(pLogic);
    } else {
        bool bLost = false;
        for (int i = 0; i < kMaxFingers; ++i) {
            FingerSlot& tSlot = pLogic->aFingers[i];
            if (tSlot.bUsed && tSlot.eOwner == kOwnerControl) {
                const TouchControl* pCtrl = FindControlById(pLogic, tSlot.nControlId);
                if (pCtrl) {
                    tSlot.fAnchorX = pCtrl->fX;
                    tSlot.fAnchorY = pCtrl->fY;
                    tSlot.fAnchorRadius = pCtrl->fHalfWidth;
                } else {
                    tSlot.eOwner = kOwnerIgnored;  // its control is gone: taken away, and nothing else is pressed
                    tSlot.eBoundCmd = kNoCommand;
                    bLost = true;
                }
            }
        }
        if (bLost) {
            RecomputeAfterCancel(pLogic);
        }
        if (pLogic->bStickActive) {
            for (int i = 0; i < kMaxFingers; ++i) {
                if (pLogic->aFingers[i].bUsed && pLogic->aFingers[i].eOwner == kOwnerStick) {
                    UpdateStickFromFinger(pLogic, pLogic->aFingers[i].fX, pLogic->aFingers[i].fY);
                    break;
                }
            }
        }
    }
}

bool IsFingerTaken(const TouchLogic* pLogic, uint64_t nFinger) {
    for (int i = 0; i < kMaxFingers; ++i) {
        const FingerSlot& tSlot = pLogic->aFingers[i];
        if (tSlot.bUsed && tSlot.nFinger == nFinger) {
            return tSlot.eOwner != kOwnerIgnored;
        }
    }
    return false;
}

bool FeedFinger(TouchLogic* pLogic, const FingerEvent& tEvent) {
    if (!pLogic) {
        return false;
    }
    const bool bCoordsOk = IsFiniteCoord(tEvent.fX, tEvent.fY);

    if (tEvent.ePhase == kFingerDown) {
        if (!bCoordsOk) {
            return false;
        }
        FingerSlot* pExisting = FindFinger(pLogic, tEvent.nFinger);
        if (pExisting) {
            // Its up was lost: the old touch was taken away, and this is a new one.
            FeedFinger(pLogic, {tEvent.nFinger, kFingerCancel, pExisting->fX, pExisting->fY, tEvent.nTimeMs});
        }
        FingerSlot* pSlot = AllocFinger(pLogic);
        if (!pSlot) {
            return false;
        }
        *pSlot = {};
        pSlot->bUsed = true;
        pSlot->nFinger = tEvent.nFinger;
        pSlot->fX = tEvent.fX;
        pSlot->fY = tEvent.fY;
        pSlot->fDownX = tEvent.fX;
        pSlot->fDownY = tEvent.fY;
        pSlot->nDownTimeMs = tEvent.nTimeMs;
        pSlot->nPressSeq = pLogic->nNextPressSeq++;

        int nControls = 0;
        const TouchControl* pControls = CurrentControls(pLogic, &nControls);
        const float fSlop = TouchSlop(pLogic);
        for (int i = 0; i < nControls; ++i) {
            if (HitTestControl(pControls[i], tEvent.fX, tEvent.fY, fSlop)) {
                const bool bHadFinger = HasFingerOnControl(pLogic, pControls[i].nId);
                pSlot->eOwner = kOwnerControl;
                pSlot->nControlId = pControls[i].nId;
                pSlot->eBoundCmd = pControls[i].eShape == kTouchSlot ? kNoCommand
                                                                     : EffectiveCommandForControl(pLogic, pControls[i]);
                pSlot->bCanAim = IsAimableControl(pControls[i].nId);
                pSlot->fAnchorX = pControls[i].fX;
                pSlot->fAnchorY = pControls[i].fY;
                pSlot->fAnchorRadius = pControls[i].fHalfWidth;

                if (pControls[i].nId == kIdSecondBar) {
                    pLogic->bSecondBarLatched = !pLogic->bSecondBarLatched;
                } else if (pControls[i].nId == kIdMenuShift) {
                    pLogic->bMenuShiftLatched = !pLogic->bMenuShiftLatched;
                    if (pLogic->bMenuShiftLatched) {
                        pLogic->bMoveTapped = false;
                    }
                } else if (pControls[i].nId == kIdMenuMove && !bHadFinger) {
                    pLogic->bMoveTapped = !pLogic->bMoveTapped;
                    if (pLogic->tLayout.bMoveOn != pLogic->bMoveTapped) {
                        pLogic->bMenuShiftLatched = false;
                    }
                }
                RecomputeLiveCommands(pLogic);
                return true;
            }
        }

        if (!pLogic->bStickActive && !HasPendingFinger(pLogic) && InStickZone(pLogic, tEvent.fX, tEvent.fY)) {
            pSlot->eOwner = kOwnerPending;
            pSlot->bNoTap = pLogic->bPtrHeld;
            return true;
        }

        if (!pLogic->bPtrHeld && pLogic->bLayoutValid && PointInRect(tEvent.fX, tEvent.fY, pLogic->rcPic)) {
            pSlot->eOwner = kOwnerPointer;
            pLogic->bPtrHeld = true;
            pLogic->fPtrCurX = tEvent.fX;
            pLogic->fPtrCurY = tEvent.fY;
            pLogic->fPtrDownX = tEvent.fX;
            pLogic->fPtrDownY = tEvent.fY;
            pLogic->nPtrDownTimeMs = tEvent.nTimeMs;
            pLogic->bPtrMoved = false;
            pLogic->bPtrRightClicked = false;
            pLogic->nPtrSeq = pSlot->nPressSeq;
            if (pLogic->eContext == kContextGame) {
                pSlot->bPressQueued = PushPointerPress(pLogic, pSlot->nPressSeq, tEvent.fX, tEvent.fY, tEvent.nTimeMs);
            }
            return false;
        }

        pSlot->eOwner = kOwnerIgnored;
        return false;
    }

    FingerSlot* pSlot = FindFinger(pLogic, tEvent.nFinger);
    if (!pSlot) {
        return false;
    }
    const bool bOwnedByControl =
        pSlot->eOwner == kOwnerControl || pSlot->eOwner == kOwnerStick || pSlot->eOwner == kOwnerPending;

    if (tEvent.ePhase == kFingerMove) {
        if (!bCoordsOk) {
            return bOwnedByControl;
        }
        pSlot->fX = tEvent.fX;
        pSlot->fY = tEvent.fY;
        if (pSlot->eOwner == kOwnerPending && (DraggedPast(pLogic, *pSlot, tEvent.fX, tEvent.fY) ||
                                               tEvent.nTimeMs >= pSlot->nDownTimeMs + kStickHoldMs)) {
            BecomeStick(pLogic, pSlot);
        }
        if (pSlot->eOwner == kOwnerStick) {
            UpdateStickFromFinger(pLogic, tEvent.fX, tEvent.fY);
        } else if (pSlot->eOwner == kOwnerPointer) {
            pLogic->fPtrCurX = tEvent.fX;
            pLogic->fPtrCurY = tEvent.fY;
            if (pLogic->eContext == kContextMenu) {
                CheckMenuMoveThreshold(pLogic, tEvent.fX, tEvent.fY);
            }
        }
        return bOwnedByControl;
    }

    if (tEvent.ePhase == kFingerUp || tEvent.ePhase == kFingerCancel) {
        const bool bCancel = tEvent.ePhase == kFingerCancel;
        const float fEndX = bCoordsOk ? tEvent.fX : pSlot->fX;
        const float fEndY = bCoordsOk ? tEvent.fY : pSlot->fY;

        if (pSlot->eOwner == kOwnerControl) {
            const int nId = pSlot->nControlId;
            *pSlot = {};
            // A slot is armed by a tap: it lifts on the slot, and no other finger is left there.
            if (!bCancel && IsSlotControl(nId) && !HasFingerOnControl(pLogic, nId)) {
                const TouchControl* pCtrl = FindControlById(pLogic, nId);
                if (pCtrl && HitTestControl(*pCtrl, fEndX, fEndY, TouchSlop(pLogic))) {
                    pLogic->nArmedSlot = pLogic->nArmedSlot == nId - kIdSlot1 ? -1 : nId - kIdSlot1;
                }
            }
            if (bCancel) {
                RecomputeAfterCancel(pLogic);
            } else {
                RecomputeLiveCommands(pLogic);
            }
            return true;
        }
        if (pSlot->eOwner == kOwnerStick) {
            *pSlot = {};
            ClearStick(pLogic);
            return true;
        }
        if (pSlot->eOwner == kOwnerPending) {
            const FingerSlot tWas = *pSlot;
            *pSlot = {};
            if (!bCancel && !tWas.bNoTap && !pLogic->bPtrHeld && !DraggedPast(pLogic, tWas, fEndX, fEndY) &&
                tEvent.nTimeMs < tWas.nDownTimeMs + kStickHoldMs &&
                PointInRect(tWas.fDownX, tWas.fDownY, pLogic->rcPic)) {
                QueuePointerTap(pLogic, tWas.nPressSeq, tWas.fDownX, tWas.fDownY, tWas.nDownTimeMs);
            }
            return true;
        }
        if (pSlot->eOwner == kOwnerPointer) {
            const FingerSlot tWas = *pSlot;
            *pSlot = {};
            pLogic->bPtrHeld = false;
            pLogic->fPtrCurX = fEndX;
            pLogic->fPtrCurY = fEndY;
            pLogic->fPtrUpX = fEndX;
            pLogic->fPtrUpY = fEndY;

            if (pLogic->eContext == kContextGame) {
                if (tWas.bPressQueued && !(bCancel && DropPointerPress(pLogic, tWas.nPressSeq))) {
                    PushPointerEdge(pLogic, false, tWas.nPressSeq, fEndX, fEndY);
                }
            } else if (!bCancel) {
                CheckMenuMoveThreshold(pLogic, fEndX, fEndY);
                if (!pLogic->bPtrMoved && !pLogic->bPtrRightClicked) {
                    const uint64_t nHeldMs =
                        tEvent.nTimeMs >= pLogic->nPtrDownTimeMs ? (tEvent.nTimeMs - pLogic->nPtrDownTimeMs) : 0;
                    pLogic->nMenuClickDownMs = tWas.nDownTimeMs;
                    if (nHeldMs < kMenuLongPressMs) {
                        pLogic->bPendingMenuClick = true;
                        pLogic->fMenuClickX = fEndX;
                        pLogic->fMenuClickY = fEndY;
                    } else {
                        pLogic->bPendingMenuRightClick = true;
                        pLogic->bPtrRightClicked = true;
                        pLogic->fMenuClickX = fEndX;
                        pLogic->fMenuClickY = fEndY;
                    }
                } else {
                    pLogic->bPendingMenuReleasePos = true;
                }
            }
            return false;
        }

        *pSlot = {};
        return false;
    }

    return false;
}

void StepTouchLogic(TouchLogic* pLogic, Context eContext, uint64_t nNowMs, Intent* pIntent, TouchPointer* pPointer) {
    if (pIntent) {
        *pIntent = {};
        pIntent->eDevice = kDeviceTouch;
        pIntent->eContext = eContext;
    }
    if (pPointer) {
        *pPointer = {};
    }
    if (!pLogic) {
        return;
    }
    if (eContext != kContextGame && eContext != kContextMenu) {
        eContext = kContextMenu;
        if (pIntent) {
            pIntent->eContext = eContext;
        }
    }

    if (eContext != pLogic->eContext) {
        ReleaseAllForContextOrReset(pLogic, false);
        pLogic->eContext = eContext;
    }

    for (int i = 0; i < kMaxFingers; ++i) {
        FingerSlot& tSlot = pLogic->aFingers[i];
        if (tSlot.bUsed && tSlot.eOwner == kOwnerPending && nNowMs >= tSlot.nDownTimeMs + kStickHoldMs) {
            BecomeStick(pLogic, &tSlot);
        }
    }

    // Consume at most R+P (from down) or P (from up) per command so nReleased precedes nPressed.
    uint64_t nDown = 0;
    uint64_t nPressed = 0;
    uint64_t nReleased = 0;
    uint64_t nCancelled = 0;
    for (int c = 0; c < kCommandCount; ++c) {
        CommandTrack& tTrack = pLogic->aCommands[c];
        const uint64_t nBit = CommandBit((Command)c);
        if (!tTrack.bOutDown) {
            if (tTrack.nPendingEdges >= 1) {
                nPressed |= nBit;
                tTrack.bOutDown = true;
                TakeEdges(&tTrack, 1);
            }
        } else if (tTrack.nPendingEdges >= 1) {
            nReleased |= nBit;
            nCancelled |= tTrack.nCancelledEdges & 1u ? nBit : 0;
            if (tTrack.nPendingEdges >= 2) {
                nPressed |= nBit;
                TakeEdges(&tTrack, 2);
            } else {
                tTrack.bOutDown = false;
                TakeEdges(&tTrack, 1);
            }
        }
        if (tTrack.bOutDown) {
            nDown |= nBit;
        }
    }

    float fAimX = 0.0f;
    float fAimY = 0.0f;
    if (pLogic->eContext == kContextGame) {
        const FingerSlot* pBestAim = nullptr;
        for (int i = 0; i < kMaxFingers; ++i) {
            const FingerSlot& tSlot = pLogic->aFingers[i];
            if (tSlot.bUsed && tSlot.eOwner == kOwnerControl && tSlot.bCanAim) {
                if (!pBestAim || tSlot.nPressSeq > pBestAim->nPressSeq) {
                    pBestAim = &tSlot;
                }
            }
        }
        if (pBestAim) {
            const float fDx = pBestAim->fX - pBestAim->fAnchorX;
            const float fDy = pBestAim->fY - pBestAim->fAnchorY;
            const float fDist = hypotf(fDx, fDy);
            if (fDist > pBestAim->fAnchorRadius && fDist > 1e-6f) {
                fAimX = fDx / fDist;
                fAimY = fDy / fDist;
            }
        }
    }

    if (pIntent) {
        pIntent->eDevice = kDeviceTouch;
        pIntent->eContext = pLogic->eContext;
        pIntent->fMoveX = pLogic->bStickActive ? pLogic->fMoveX : 0.0f;
        pIntent->fMoveY = pLogic->bStickActive ? pLogic->fMoveY : 0.0f;
        pIntent->fAimX = fAimX;
        pIntent->fAimY = fAimY;
        pIntent->nDown = nDown;
        pIntent->nPressed = nPressed;
        pIntent->nReleased = nReleased;
        pIntent->nCancelled = nCancelled;
        pIntent->nPressedOther = 0;
    }

    // One edge a step, each at its own point.
    TouchPointer tPtr = {};
    if (pLogic->nPtrEdges > 0) {
        const PointerEdge tEdge = pLogic->aPtrEdges[pLogic->nPtrFirst];
        pLogic->nPtrFirst = (pLogic->nPtrFirst + 1) % kMaxPointerEdges;
        pLogic->nPtrEdges--;
        // The press of a finger still down is where that finger is now.
        const bool bHere = tEdge.bDown && pLogic->bPtrHeld && tEdge.nSeq == pLogic->nPtrSeq;
        tPtr.bActive = true;
        tPtr.bPressed = tEdge.bDown;
        tPtr.nDownMs = tEdge.nDownMs;
        tPtr.bReleased = !tEdge.bDown;
        tPtr.fX = bHere ? pLogic->fPtrCurX : tEdge.fX;
        tPtr.fY = bHere ? pLogic->fPtrCurY : tEdge.fY;
        pLogic->fPtrGivenX = tPtr.fX;
        pLogic->fPtrGivenY = tPtr.fY;
        pLogic->bPtrOutDown = tEdge.bDown;
    } else if (pLogic->bPtrOutDown) {
        tPtr.bActive = true;
        tPtr.fX = pLogic->fPtrGivenX = pLogic->fPtrCurX;
        tPtr.fY = pLogic->fPtrGivenY = pLogic->fPtrCurY;
    } else if (pLogic->eContext == kContextMenu) {
        if (pLogic->bPendingMenuClick) {
            tPtr.bActive = true;
            tPtr.fX = pLogic->fMenuClickX;
            tPtr.fY = pLogic->fMenuClickY;
            tPtr.bClick = true;
            tPtr.nDownMs = pLogic->nMenuClickDownMs;
            pLogic->bPendingMenuClick = false;
            pLogic->bPendingMenuReleasePos = false;
        } else if (pLogic->bPendingMenuRightClick) {
            tPtr.bActive = true;
            tPtr.fX = pLogic->fMenuClickX;
            tPtr.fY = pLogic->fMenuClickY;
            tPtr.bRightClick = true;
            tPtr.nDownMs = pLogic->nMenuClickDownMs;
            pLogic->bPendingMenuRightClick = false;
            pLogic->bPendingMenuReleasePos = false;
        } else if (pLogic->bPtrHeld) {
            tPtr.bActive = true;
            tPtr.fX = pLogic->fPtrCurX;
            tPtr.fY = pLogic->fPtrCurY;
            if (!pLogic->bPtrMoved && !pLogic->bPtrRightClicked && nNowMs >= pLogic->nPtrDownTimeMs &&
                (nNowMs - pLogic->nPtrDownTimeMs) >= kMenuLongPressMs) {
                tPtr.bRightClick = true;
                tPtr.nDownMs = pLogic->nPtrDownTimeMs;
                pLogic->bPtrRightClicked = true;
            }
        } else if (pLogic->bPendingMenuReleasePos) {
            tPtr.bActive = true;
            tPtr.fX = pLogic->fPtrUpX;
            tPtr.fY = pLogic->fPtrUpY;
            pLogic->bPendingMenuReleasePos = false;
        }
    }

    if (pPointer) {
        *pPointer = tPtr;
    }
}

void ResetTouchLogic(TouchLogic* pLogic) {
    if (!pLogic) {
        return;
    }
    ReleaseAllForContextOrReset(pLogic, true);
    pLogic->nArmedSlot = -1;
}

void ArmTouchSlot(TouchLogic* pLogic, int nSlot) {
    if (pLogic) {
        pLogic->nArmedSlot = HasSlots(pLogic) && nSlot >= 0 && nSlot < kTouchSlots ? nSlot : -1;
    }
}

int ArmedTouchSlot(const TouchLogic* pLogic) {
    return pLogic && HasSlots(pLogic) ? pLogic->nArmedSlot : -1;
}

bool TakeTouchMove(TouchLogic* pLogic) {
    if (!pLogic || !pLogic->bMoveTapped) {
        return false;
    }
    pLogic->bMoveTapped = false;
    return true;
}

int PickTouchTarget(const PadRect* pTargets, int nTargets, float fX, float fY, float fSlop) {
    if (!pTargets || nTargets <= 0 || !IsFiniteCoord(fX, fY) || !isfinite(fSlop) || fSlop < 0.0f) {
        return -1;
    }
    for (int i = 0; i < nTargets; ++i) {
        const PadRect& rc = pTargets[i];
        if (rc.nLeft < rc.nRight && rc.nTop < rc.nBottom && fX >= (float)rc.nLeft && fX < (float)rc.nRight &&
            fY >= (float)rc.nTop && fY < (float)rc.nBottom) {
            return i;
        }
    }
    if (fSlop <= 0.0f) {
        return -1;
    }
    const float fMaxDistSq = fSlop * fSlop;
    int nBest = -1;
    float fBestDistSq = fMaxDistSq;
    float fBestCenterSq = INFINITY;
    for (int i = 0; i < nTargets; ++i) {
        const PadRect& rc = pTargets[i];
        if (rc.nLeft >= rc.nRight || rc.nTop >= rc.nBottom) {
            continue;
        }
        const float fDx = fX < (float)rc.nLeft ? (float)rc.nLeft - fX
                          : fX > (float)rc.nRight ? fX - (float)rc.nRight
                                                  : 0.0f;
        const float fDy = fY < (float)rc.nTop ? (float)rc.nTop - fY
                          : fY > (float)rc.nBottom ? fY - (float)rc.nBottom
                                                   : 0.0f;
        const float fDistSq = fDx * fDx + fDy * fDy;
        if (fDistSq > fMaxDistSq) {
            continue;
        }
        const float fCx = 0.5f * (float)(rc.nLeft + rc.nRight);
        const float fCy = 0.5f * (float)(rc.nTop + rc.nBottom);
        const float fCenterSq = (fX - fCx) * (fX - fCx) + (fY - fCy) * (fY - fCy);
        if (nBest < 0 || fDistSq < fBestDistSq || (fDistSq == fBestDistSq && fCenterSq < fBestCenterSq)) {
            nBest = i;
            fBestDistSq = fDistSq;
            fBestCenterSq = fCenterSq;
        }
    }
    return nBest;
}

int ListTouchControls(const TouchLogic* pLogic, TouchControl* pControls, int nMax) {
    if (!pLogic || !pControls || nMax <= 0) {
        return 0;
    }
    int nStatic = 0;
    const TouchControl* pStatic = CurrentControls(pLogic, &nStatic);
    int nWritten = 0;

    for (int i = 0; i < nStatic && nWritten < nMax; ++i) {
        TouchControl tOut = pStatic[i];
        tOut.eCommand = EffectiveCommandForControl(pLogic, pStatic[i]);
        CopyLabel(tOut.szLabel, EffectiveLabelForControl(pLogic, pStatic[i]));

        tOut.bFinger = false;
        for (int f = 0; f < kMaxFingers; ++f) {
            if (pLogic->aFingers[f].bUsed && pLogic->aFingers[f].eOwner == kOwnerControl &&
                pLogic->aFingers[f].nControlId == tOut.nId) {
                tOut.bFinger = true;
                break;
            }
        }
        const bool bMoveOn = (pLogic->tLayout.bMoveOn != pLogic->bMoveTapped) && !pLogic->bMenuShiftLatched;
        tOut.bPressed = tOut.bFinger || (tOut.nId == kIdSecondBar && pLogic->bSecondBarLatched) ||
                        (tOut.nId == kIdMenuShift && pLogic->bMenuShiftLatched) ||
                        (tOut.nId == kIdMenuMove && bMoveOn) ||
                        (IsSlotControl(tOut.nId) && pLogic->nArmedSlot == tOut.nId - kIdSlot1);
        if (tOut.nId == kIdItemLabels && AreAllLabelsShown()) {
            tOut.bPressed = true;
            CopyLabel(tOut.szLabel, "All");
        }
        tOut.fKnobX = 0.0f;
        tOut.fKnobY = 0.0f;
        pControls[nWritten++] = tOut;
    }

    if (pLogic->eContext == kContextGame && pLogic->bLayoutValid && pLogic->tLayout.bControls &&
        pLogic->bStickActive && nWritten < nMax) {
        const float fStickR = kStickRadiusMm * pLogic->tLayout.fPixelsPerMm * pLogic->fGameScale;
        TouchControl tStick = MakeControl(kIdStick, kTouchStick, kNoCommand, pLogic->fStickX, pLogic->fStickY,
                                          fStickR, fStickR, "");
        tStick.bPressed = true;
        tStick.bFinger = true;
        tStick.fKnobX = pLogic->fStickKnobX;
        tStick.fKnobY = pLogic->fStickKnobY;
        pControls[nWritten++] = tStick;
    }

    return nWritten;
}

}  // namespace Win32Posix::Pad

#endif  // !defined(_WIN32) && D2_BACKEND_POSIX
