// Win32Posix: what the Controls screen says and where it says it. Pure: no SDL, no clock.
#include "Source/StormMac/Win32Posix/Win32PosixControls.h"

#if !defined(_WIN32) && D2_BACKEND_POSIX

#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "Source/D2Client/Input/GroundPick.h"

namespace Win32Posix::Pad {

namespace {

// The drawing is made for 1560 by 720 units; a cap is 0.7 of its type size there.
constexpr float kPageWidth = 1560.0f;
constexpr float kPageHeight = 720.0f;
constexpr float kFirstCap = 19.6f;
constexpr float kSecondCap = 15.4f;
constexpr float kTitleCap = 23.8f;
constexpr float kTallPage = 1000.0f;  // units: from here on, as on a 4:3 screen, the words are larger

Binding FirstBinding(const Settings& tSettings, Command eCommand, Layer eLayer) {
    for (const Binding& tBinding : tSettings.aaBindings[eCommand]) {
        if (tBinding.eButton != kPadNone && tBinding.eLayer == eLayer) {
            return tBinding;
        }
    }
    return {};
}

bool IsSkill(Command eCommand) {
    return eCommand >= kCmdSkill1 && eCommand <= kCmdSkill16;
}

bool IsCross(PadButton eButton) {
    return eButton >= kPadUp && eButton <= kPadRight;
}

void Append(char* szText, size_t nSize, const char* szMore) {
    const size_t nLength = strlen(szText);
    snprintf(szText + nLength, nSize - nLength, "%s", szMore);
}

void AppendLower(char* szText, size_t nSize, const char* szMore) {
    const size_t nLength = strlen(szText);
    Append(szText, nSize, szMore);
    szText[nLength] = (char)tolower((unsigned char)szText[nLength]);
}

struct CrossNames {
    Command aCommands[4];  // up, left, right, down
};

constexpr PadButton kCrossOrder[4] = {kPadUp, kPadLeft, kPadRight, kPadDown};
constexpr const char* kCrossWords[4] = {"up", "left", "right", "down"};

CrossNames ReadCross(const Settings& tSettings, Layer eLayer) {
    CrossNames tCross;
    for (int i = 0; i < (int)(sizeof(tCross.aCommands) / sizeof(tCross.aCommands[0])); i++) {
        tCross.aCommands[i] = FindBinding(tSettings, kContextGame, {kCrossOrder[i], eLayer});
    }
    return tCross;
}

// Whether the four directions have the four commands from eFirst on; szOrder then gets the directions in the commands' order.
bool HasFour(const CrossNames& tCross, Command eFirst, char* szOrder, size_t nSize) {
    szOrder[0] = 0;
    for (int n = 0; n < 4; n++) {
        int nAt = -1;
        for (int i = 0; i < (int)(sizeof(tCross.aCommands) / sizeof(tCross.aCommands[0])); i++) {
            if (tCross.aCommands[i] == eFirst + n) {
                nAt = i;
            }
        }
        if (nAt < 0) {
            return false;
        }
        Append(szOrder, nSize, n ? ", " : "");
        Append(szOrder, nSize, kCrossWords[nAt]);
    }
    return true;
}

// "Inventory (up), character (left)": the bound ones of nFirst to nLast.
void NameCross(const Settings& tSettings, const CrossNames& tCross, int nFirst, int nLast, char* szText, size_t nSize) {
    for (int i = nFirst; i <= nLast; i++) {
        ControlText tText;
        DescribeCommand(tSettings, tCross.aCommands[i], &tText);
        if (!tText.szFirst[0]) {
            continue;
        }
        const char* szName = tCross.aCommands[i] == kCmdInteract ? "Talk and pick up" : tText.szFirst;
        if (szText[0]) {
            Append(szText, nSize, ", ");
            AppendLower(szText, nSize, szName);
        } else {
            Append(szText, nSize, szName);
        }
        Append(szText, nSize, " (");
        Append(szText, nSize, kCrossWords[i]);
        Append(szText, nSize, ")");
    }
}

struct ComboList {
    Combo* pCombos;
    int nMax;
    int nCount;

    Combo* Add(PadButton eHolder) {
        if (nCount == nMax) {
            return nullptr;
        }
        Combo* pCombo = &pCombos[nCount++];
        *pCombo = {};
        pCombo->eHolder = eHolder;
        return pCombo;
    }
};

Command HolderOf(Layer eLayer) {
    return eLayer == kLayerSecond ? kCmdSecondBar : kCmdItemLabels;
}

bool HoldsLayer(const Settings& tSettings, Layer eLayer, PadButton eButton) {
    for (const Binding& tBinding : tSettings.aaBindings[HolderOf(eLayer)]) {
        if (tBinding.eLayer == kLayerBase && tBinding.eButton == eButton) {
            return true;
        }
    }
    return false;
}

void AddCrossCombo(const Settings& tSettings, Layer eLayer, PadButton eHolder, ComboList* pList) {
    const CrossNames tCross = ReadCross(tSettings, eLayer);
    char szText[sizeof(Combo::szText)] = "";
    char szOrder[48];
    if (HasFour(tCross, kCmdMercBelt1, szOrder, sizeof(szOrder))) {
        snprintf(szText, sizeof(szText), "Potion to mercenary");
    } else if (HasFour(tCross, kCmdBelt1, szOrder, sizeof(szOrder))) {
        snprintf(szText, sizeof(szText), "Potions 1-4 (%s)", szOrder);
    } else {
        NameCross(tSettings, tCross, 0, 3, szText, sizeof(szText));
    }
    if (Combo* pCombo = szText[0] ? pList->Add(eHolder) : nullptr) {
        pCombo->bCross = true;
        memcpy(pCombo->szText, szText, sizeof(szText));
    }
}

// The skills of a layer in one entry, by number; a skill's second button gets an entry of its own.
void AddSkillCombo(const Settings& tSettings, Layer eLayer, PadButton eHolder, ComboList* pList) {
    int anSkills[kSkillSlots];
    PadButton aButtons[kSkillSlots];
    int nSkills = 0;
    for (int i = 0; i < kSkillSlots; i++) {
        const PadButton eButton = FirstBinding(tSettings, (Command)(kCmdSkill1 + i), eLayer).eButton;
        if (eButton != kPadNone && !IsCross(eButton) && !HoldsLayer(tSettings, eLayer, eButton)) {
            anSkills[nSkills] = i + 1;
            aButtons[nSkills++] = eButton;
        }
    }
    Combo* pCombo = nSkills ? pList->Add(eHolder) : nullptr;
    if (!pCombo) {
        return;
    }
    pCombo->nButtons = nSkills;
    memcpy(pCombo->aButtons, aButtons, sizeof(aButtons[0]) * (size_t)nSkills);
    if (nSkills > 1 && anSkills[nSkills - 1] - anSkills[0] == nSkills - 1) {
        snprintf(pCombo->szText, sizeof(pCombo->szText), "Skills %d-%d", anSkills[0], anSkills[nSkills - 1]);
        return;
    }
    snprintf(pCombo->szText, sizeof(pCombo->szText), nSkills > 1 ? "Skills" : "Skill");
    for (int i = 0; i < nSkills; i++) {
        char szNumber[12];
        snprintf(szNumber, sizeof(szNumber), i ? ", %d" : " %d", anSkills[i]);
        Append(pCombo->szText, sizeof(pCombo->szText), szNumber);
    }
}

void AddSingleCombos(const Settings& tSettings, Layer eLayer, PadButton eHolder, ComboList* pList) {
    for (int i = 0; i < kPadButtonCount; i++) {
        const PadButton eButton = (PadButton)i;
        const bool bDrawn = eLayer == kLayerBase && eButton < kPadPaddle1;  // the drawing itself says it
        const Command eCommand = FindBinding(tSettings, kContextGame, {eButton, eLayer});
        if (bDrawn || eCommand == kNoCommand || (eLayer != kLayerBase && (IsCross(eButton) || HoldsLayer(tSettings, eLayer, eButton))) ||
            (eLayer != kLayerBase && IsSkill(eCommand) && FirstBinding(tSettings, eCommand, eLayer).eButton == eButton)) {
            continue;
        }
        ControlText tText;
        DescribeCommand(tSettings, eCommand, &tText);
        if (Combo* pCombo = pList->Add(eHolder)) {
            pCombo->aButtons[0] = eButton;
            pCombo->nButtons = 1;
            snprintf(pCombo->szText, sizeof(pCombo->szText), "%s", tText.szFirst);
        }
    }
}

// ---- drawing with units ----

struct Canvas {
    ControlsPage* pPage;
    TextWidthFn pfnWidth;
    float fLeft;  // of the drawing, pixels
    float fTop;
    float fUnit;

    float X(float f) const { return fLeft + f * fUnit; }
    float Y(float f) const { return fTop + f * fUnit; }

    PageItem* Add(PageShape eShape, float fX, float fY, float fWidth, float fHeight) const {
        static PageItem s_tSpare;
        PageItem* pItem = pPage->nItems < kMaxPageItems ? &pPage->aItems[pPage->nItems++] : &s_tSpare;
        *pItem = {};
        pItem->eShape = eShape;
        pItem->eButton = kPadNone;
        pItem->fX = fX;
        pItem->fY = fY;
        pItem->fWidth = fWidth;
        pItem->fHeight = fHeight;
        return pItem;
    }
    void Shape(PageShape eShape, float fX, float fY, float fWidth, float fHeight) const {
        Add(eShape, X(fX), Y(fY), fWidth * fUnit, fHeight * fUnit);
    }
    void Button(PadButton eButton, float fX, float fY, float fHeight, float fWidth = 0.0f) const {
        Add(kPageButton, X(fX), Y(fY), fWidth * fUnit, fHeight * fUnit)->eButton = eButton;
    }
    void Line(float fX, float fY, float fToX, float fToY) const {
        PageItem* pItem = Add(kPageLine, X(fX), Y(fY), 0.0f, fmaxf(1.0f, 2.0f * fUnit));
        pItem->fToX = X(fToX);
        pItem->fToY = Y(fToY);
        pItem->eInk = kInkGold;
    }
    float Width(const char* szText, float fCap) const { return pfnWidth(szText, fCap * fUnit) / fUnit; }
    // Smaller where it is wider than fMost; nAlign -1: fX is its left edge, 0: its middle, 1: its right edge. Its width.
    float Text(const char* szText, float fX, float fY, float fCap, float fMost, int nAlign, PageInk eInk) const {
        if (!szText[0]) {
            return 0.0f;
        }
        float fWidth = Width(szText, fCap);
        for (int i = 0; i < 4 && fWidth > fMost; i++) {
            fCap *= fMost / fWidth * 0.995f;
            fWidth = Width(szText, fCap);
        }
        const float fStart = nAlign < 0 ? fX : nAlign > 0 ? fX - fWidth : fX - fWidth * 0.5f;
        PageItem* pItem = Add(kPageText, X(fStart), Y(fY), fWidth * fUnit, fCap * fUnit);
        pItem->eInk = eInk;
        snprintf(pItem->szText, sizeof(pItem->szText), "%s", szText);
        return fWidth;
    }
};

// ---- the box with the combinations ----

constexpr float kBoxLeft = 40.0f;
constexpr float kBoxWidth = 1480.0f;
constexpr float kBoxPad = 21.0f;
constexpr float kBoxEdge = 36.0f;  // from the box's edge to the middle of a row
constexpr float kRowPitch = 62.0f;
constexpr float kComboGap = 54.0f;
constexpr float kComboCap = 18.2f;
constexpr float kComboKey = 38.0f;
constexpr float kComboBar = 62.0f;

float ButtonRoom(PadButton eButton) {
    const bool bBar = (eButton >= kPadLB && eButton <= kPadRT) || (eButton >= kPadPaddle1 && eButton <= kPadPaddle4);
    return bBar ? kComboBar : kComboKey;
}

// Draws an entry from fX on at a scale, or only measures it; its width.
float DrawCombo(const Canvas& tCanvas, const Combo& tCombo, const char (*aszButtons)[16], float fX, float fY, float fScale, bool bDraw) {
    const float s = fScale;
    float fPen = fX;
    if (tCombo.eHolder != kPadNone) {
        if (bDraw) {
            tCanvas.Button(tCombo.eHolder, fPen + 0.5f * kComboBar * s, fY, kComboKey * s, kComboBar * s);
            tCanvas.Text("+", fPen + 80.0f * s, fY, kFirstCap * s, 40.0f, 0, kInkBone);
        }
        fPen += 98.0f * s;
    }
    if (tCombo.bCross) {
        if (bDraw) {
            tCanvas.Shape(kPageCross, fPen + 29.0f * s, fY, 44.0f * s, 44.0f * s);
        }
        fPen += 67.0f * s;
    } else {
        const float fRoom = ButtonRoom(tCombo.aButtons[0]) * s;
        if (bDraw) {
            tCanvas.Button(tCombo.aButtons[0], fPen + 0.5f * fRoom, fY, kComboKey * s, fRoom > kComboKey * s ? fRoom : 0.0f);
        }
        fPen += fRoom + 11.0f * s;
        char szMore[128] = "";
        for (int i = 1; i < tCombo.nButtons; i++) {
            Append(szMore, sizeof(szMore), i > 1 ? " " : "");
            Append(szMore, sizeof(szMore), aszButtons[tCombo.aButtons[i]]);
        }
        if (szMore[0]) {
            const float fWidth = tCanvas.Width(szMore, 16.8f * s);
            if (bDraw) {
                tCanvas.Text(szMore, fPen, fY, 16.8f * s, kBoxWidth, -1, kInkGold);
            }
            fPen += fWidth + 28.0f * s;
        }
    }
    const float fWidth = fminf(tCanvas.Width(tCombo.szText, kComboCap * s), kBoxWidth - 2.0f * kBoxPad - (fPen - fX));
    if (bDraw) {
        tCanvas.Text(tCombo.szText, fPen, fY, kComboCap * s, fWidth, -1, kInkBone);
    }
    return fPen + fWidth - fX;
}

// Lays the entries out in rows from fTop (the box's top) on; the rows. An entry wider than half the box has its row alone.
int FlowCombos(const Canvas& tCanvas, const Combo* pCombos, int nCombos, const char (*aszButtons)[16], float fTop, float fScale, bool bDraw) {
    const float fLeft = kBoxLeft + kBoxPad, fRight = kBoxLeft + kBoxWidth - kBoxPad;
    float fX = fLeft;
    int nRow = 0;
    bool bAlone = false;
    for (int i = 0; i < nCombos; i++) {
        const float fWidth = DrawCombo(tCanvas, pCombos[i], aszButtons, fX, 0.0f, fScale, false);
        const bool bWide = fWidth > 0.5f * kBoxWidth;
        if (fX > fLeft && (bWide || bAlone || fX + fWidth > fRight)) {
            nRow++;
            fX = fLeft;
        }
        if (bDraw) {
            DrawCombo(tCanvas, pCombos[i], aszButtons, fX, fTop + (kBoxEdge + (float)nRow * kRowPitch) * fScale, fScale, true);
        }
        fX += fWidth + kComboGap * fScale;
        bAlone = bWide;
    }
    return nCombos ? nRow + 1 : 0;
}

float BoxHeight(int nRows, float fScale) {
    return nRows ? (2.0f * kBoxEdge + (float)(nRows - 1) * kRowPitch) * fScale : 0.0f;
}

// ---- finding room between the touch controls ----

constexpr int kMaxTaken = 96;

struct Room {
    PageRect rcBounds;
    const TouchControl* pControls;
    int nControls;
    PageRect aTaken[kMaxTaken];
    int nTaken;
    float fMargin;

    bool IsFree(const PageRect& rc) const {
        if (rc.fLeft < rcBounds.fLeft || rc.fTop < rcBounds.fTop || rc.fRight > rcBounds.fRight || rc.fBottom > rcBounds.fBottom) {
            return false;
        }
        for (int i = 0; i < nTaken; i++) {
            const PageRect& rcOther = aTaken[i];
            if (rc.fLeft < rcOther.fRight && rc.fRight > rcOther.fLeft && rc.fTop < rcOther.fBottom && rc.fBottom > rcOther.fTop) {
                return false;
            }
        }
        for (int i = 0; i < nControls; i++) {
            const TouchControl& tControl = pControls[i];
            const float fDx = fmaxf(0.0f, fmaxf(rc.fLeft - tControl.fX, tControl.fX - rc.fRight));
            const float fDy = fmaxf(0.0f, fmaxf(rc.fTop - tControl.fY, tControl.fY - rc.fBottom));
            const bool bHit = tControl.eShape == kTouchCircle ? hypotf(fDx, fDy) < tControl.fHalfWidth + fMargin
                                                              : fDx < tControl.fHalfWidth + fMargin && fDy < tControl.fHalfHeight + fMargin;
            if (bHit) {
                return false;
            }
        }
        return true;
    }
    void Take(const PageRect& rc) {
        if (nTaken < kMaxTaken) {
            aTaken[nTaken++] = rc;
        }
    }
};

struct SpotAt {
    float fX;
    float fY;
};

struct TextLine {
    const char* szText;
    PageInk eInk;
    float fCap;     // pixels
    float fOffset;  // of its middle below the first line's
};

// A label of up to three lines, the later ones less needed than the first.
struct TextBlock {
    TextLine aLines[3];
    int nLines;
    int nAlign;
};

struct TouchPage {
    ControlsPage* pPage;
    TextWidthFn pfnWidth;
    Room tRoom;
    float u;       // pixels
    float fWords;  // a factor on every text
    bool bSeconds;

    float First() const { return kFirstCap * fWords * u; }
    float Second() const { return kSecondCap * fWords * u; }

    PageRect LineRect(const TextBlock& tBlock, int nLine, float fX, float fY) const {
        const TextLine& tLine = tBlock.aLines[nLine];
        const float fWidth = pfnWidth(tLine.szText, tLine.fCap);
        const float fLeft = tBlock.nAlign < 0 ? fX : tBlock.nAlign > 0 ? fX - fWidth : fX - 0.5f * fWidth;
        const float fMiddle = fY + tLine.fOffset;
        return {fLeft, fMiddle - 0.65f * tLine.fCap, fLeft + fWidth, fMiddle + 0.85f * tLine.fCap};
    }
    bool Fits(const TextBlock& tBlock, int nLines, float fX, float fY) const {
        for (int i = 0; i < nLines; i++) {
            if (!tRoom.IsFree(LineRect(tBlock, i, fX, fY))) {
                return false;
            }
        }
        return true;
    }
    void Write(const TextBlock& tBlock, int nLines, float fX, float fY) {
        const Canvas tCanvas = {pPage, pfnWidth, 0.0f, 0.0f, 1.0f};
        for (int i = 0; i < nLines; i++) {
            const PageRect rc = LineRect(tBlock, i, fX, fY);
            const TextLine& tLine = tBlock.aLines[i];
            tCanvas.Text(tLine.szText, rc.fLeft, fY + tLine.fOffset, tLine.fCap, rc.fRight - rc.fLeft + 1.0f, -1, tLine.eInk);
            tRoom.Take(rc);
        }
    }
    // At the first of nPlaces where the whole block fits, else at the first for its first line alone; -1 when there is none.
    template <class PlaceAt>
    int Place(const TextBlock& tBlock, int nPlaces, PlaceAt fnAt) {
        for (int nLines = bSeconds ? tBlock.nLines : 1; nLines > 0; nLines--) {
            for (int i = 0; i < nPlaces; i++) {
                const SpotAt tAt = fnAt(i);
                if (Fits(tBlock, nLines, tAt.fX, tAt.fY)) {
                    Write(tBlock, nLines, tAt.fX, tAt.fY);
                    return i;
                }
            }
        }
        pPage->bComplete = false;
        return -1;
    }
    void Line(float fX, float fY, float fToX, float fToY) {
        const Canvas tCanvas = {pPage, pfnWidth, 0.0f, 0.0f, 1.0f};
        const float fThick = fmaxf(1.0f, 2.0f * u);
        PageItem* pItem = tCanvas.Add(kPageLine, fX, fY, 0.0f, fThick);
        pItem->fToX = fToX;
        pItem->fToY = fToY;
        pItem->eInk = kInkGold;
        tRoom.Take({fminf(fX, fToX) - fThick, fminf(fY, fToY) - fThick, fmaxf(fX, fToX) + fThick, fmaxf(fY, fToY) + fThick});
    }
};

const TouchControl* FindControl(const Room& tRoom, Command eCommand) {
    for (int i = 0; i < tRoom.nControls; i++) {
        if (tRoom.pControls[i].eCommand == eCommand) {
            return &tRoom.pControls[i];
        }
    }
    return nullptr;
}

// The n-th of 0, 1, -1, 2, -2, ...
float Alternate(int n) {
    return n & 1 ? (float)(n / 2 + 1) : (float)(-n / 2);
}

struct SideLabel {
    const TouchControl* pControl;
    const char* szText;
};

// Buttons in one row: each label stands lower than the next button's, on a line of its own.
void LabelRow(TouchPage* pPage, const SideLabel* pLabels, int nLabels) {
    const float fCap = pPage->First();
    for (int i = nLabels - 1; i >= 0; i--) {
        const TouchControl& tControl = *pLabels[i].pControl;
        const float fBottom = tControl.fY + tControl.fHalfHeight;
        const float fY = fBottom + fCap * (1.3f + 1.75f * (float)(nLabels - 1 - i));
        const TextBlock tBlock = {{{pLabels[i].szText, kInkBone, fCap, 0.0f}}, 1, -1};
        pPage->Place(tBlock, 1, [&](int) { return SpotAt{tControl.fX + 0.9f * fCap, fY}; });
        pPage->Line(tControl.fX, fBottom + 2.0f * pPage->u, tControl.fX, fY);
        pPage->Line(tControl.fX, fY, tControl.fX + 0.5f * fCap, fY);
    }
}

// Buttons in one or two columns: the labels stand right of them, with a line where one is not beside its button.
void LabelColumns(TouchPage* pPage, const SideLabel* pLabels, int nLabels) {
    struct Exit {
        const SideLabel* pLabel;
        bool bOpen;  // nothing is right of the button
        float fY;
        float fTextY;
    };
    const float u = pPage->u, fCap = pPage->First();
    Exit aExits[8];
    float fRight = 0.0f;
    for (int i = 0; i < nLabels; i++) {
        const TouchControl& tControl = *pLabels[i].pControl;
        fRight = fmaxf(fRight, tControl.fX + tControl.fHalfWidth);
        bool bOpen = true;
        float fNext = tControl.fY + tControl.fHalfHeight + 12.0f * u;
        for (int j = 0; j < nLabels; j++) {
            const TouchControl& tOther = *pLabels[j].pControl;
            bOpen = bOpen && !(fabsf(tOther.fY - tControl.fY) < 1.0f && tOther.fX > tControl.fX);
            if (tOther.fY > tControl.fY + 1.0f) {
                fNext = fminf(fNext, tOther.fY - tOther.fHalfHeight);
            }
        }
        aExits[i] = {&pLabels[i], bOpen, bOpen ? tControl.fY : 0.5f * (tControl.fY + tControl.fHalfHeight + fNext), 0.0f};
        for (int k = i; k > 0 && aExits[k].fY < aExits[k - 1].fY; k--) {
            const Exit tSwap = aExits[k];
            aExits[k] = aExits[k - 1];
            aExits[k - 1] = tSwap;
        }
    }
    bool bLines = false;
    for (int i = 0; i < nLabels; i++) {
        const TouchControl& tControl = *aExits[i].pLabel->pControl;
        // The first word's own top may not leave the screen where its button is smaller.
        const float fMinY = i ? aExits[i - 1].fTextY + 1.6f * fCap : pPage->tRoom.rcBounds.fTop + 0.65f * fCap + 1.0f;
        aExits[i].fTextY = fmaxf(aExits[i].fY, fMinY);
        bLines = bLines || !aExits[i].bOpen || aExits[i].fTextY > aExits[i].fY + 1.0f || tControl.fX + tControl.fHalfWidth < fRight - 1.0f;
    }
    const float fTextX = fRight + (bLines ? 60.0f : 17.0f) * u;
    for (int i = 0; i < nLabels; i++) {
        const Exit& tExit = aExits[i];
        const TouchControl& tControl = *tExit.pLabel->pControl;
        const TextBlock tBlock = {{{tExit.pLabel->szText, kInkBone, fCap, 0.0f}}, 1, -1};
        pPage->Place(tBlock, 1, [&](int) { return SpotAt{fTextX, tExit.fTextY}; });
        if (!bLines) {
            continue;
        }
        float fFrom = tControl.fX + tControl.fHalfWidth + 3.0f * u;
        if (!tExit.bOpen) {
            fFrom = tControl.fX;
            pPage->Line(fFrom, tControl.fY + tControl.fHalfHeight, fFrom, tExit.fY);
        }
        pPage->Line(fFrom, tExit.fY, fRight + 12.0f * u, tExit.fY);
        pPage->Line(fRight + 12.0f * u, tExit.fY, fTextX - 10.0f * u, tExit.fTextY);
    }
}

void LabelSide(TouchPage* pPage, const Settings& tSettings) {
    static constexpr Command kSide[] = {kCmdEscape, kCmdMap, kCmdInventory, kCmdItemLabels, kCmdToggleRun};
    ControlText aTexts[5];
    SideLabel aLabels[5];
    int nLabels = 0;
    bool bRow = true;
    for (Command eCommand : kSide) {
        if (const TouchControl* pControl = FindControl(pPage->tRoom, eCommand)) {
            DescribeCommand(tSettings, eCommand, &aTexts[nLabels]);
            aLabels[nLabels] = {pControl, aTexts[nLabels].szFirst};
            bRow = bRow && fabsf(pControl->fY - aLabels[0].pControl->fY) < 1.0f;
            nLabels++;
        }
    }
    if (bRow) {
        LabelRow(pPage, aLabels, nLabels);
    } else {
        LabelColumns(pPage, aLabels, nLabels);
    }
}

void LabelBelt(TouchPage* pPage) {
    const float u = pPage->u, fCap = pPage->First();
    PageRect rc = {1e9f, 1e9f, -1e9f, -1e9f};
    for (int i = 0; i < kBeltColumns; i++) {
        const TouchControl* pControl = FindControl(pPage->tRoom, (Command)(kCmdBelt1 + i));
        if (!pControl) {
            return;
        }
        rc.fLeft = fminf(rc.fLeft, pControl->fX - pControl->fHalfWidth);
        rc.fTop = fminf(rc.fTop, pControl->fY - pControl->fHalfHeight);
        rc.fRight = fmaxf(rc.fRight, pControl->fX + pControl->fHalfWidth);
        rc.fBottom = fmaxf(rc.fBottom, pControl->fY + pControl->fHalfHeight);
    }
    const TextBlock tBlock = {{{"Drink a potion", kInkBone, fCap, 0.0f}}, 1, 1};
    if (rc.fRight - rc.fLeft < 1.5f * (rc.fBottom - rc.fTop)) {
        const float fIn = rc.fLeft - 4.0f * u, fOut = rc.fLeft - 11.0f * u;
        pPage->Line(fIn, rc.fTop + 4.0f * u, fOut, rc.fTop + 4.0f * u);
        pPage->Line(fOut, rc.fTop + 4.0f * u, fOut, rc.fBottom - 4.0f * u);
        pPage->Line(fIn, rc.fBottom - 4.0f * u, fOut, rc.fBottom - 4.0f * u);
        const float fMiddle = rc.fTop + 0.4f * (rc.fBottom - rc.fTop), fStep = 0.02f * (rc.fBottom - rc.fTop);
        pPage->Place(tBlock, 41, [&](int i) { return SpotAt{fOut - 16.0f * u, fMiddle + fStep * Alternate(i)}; });
        return;
    }
    const float fIn = rc.fBottom + 4.0f * u, fOut = rc.fBottom + 11.0f * u;
    pPage->Line(rc.fLeft + 4.0f * u, fIn, rc.fLeft + 4.0f * u, fOut);
    pPage->Line(rc.fLeft + 4.0f * u, fOut, rc.fRight - 4.0f * u, fOut);
    pPage->Line(rc.fRight - 4.0f * u, fIn, rc.fRight - 4.0f * u, fOut);
    pPage->Place(tBlock, 60, [&](int i) { return SpotAt{rc.fRight - (float)(i % 6) * 10.0f * u, fOut + 1.1f * fCap + (float)(i / 6) * 6.0f * u}; });
}

void LabelSkills(TouchPage* pPage) {
    const TouchControl* pHigh = FindControl(pPage->tRoom, kCmdSkill3);
    if (!pHigh) {
        return;
    }
    const float u = pPage->u, fCap = pPage->First(), fStep = 31.0f * u * pPage->fWords;
    const TextBlock tBlock = {{{"Skills 2-6", kInkBone, fCap, 0.0f},
                               {"tap an empty one to choose", kInkSoft, pPage->Second(), 1.05f * fStep},
                               {"drag off it to aim", kInkSoft, pPage->Second(), 1.97f * fStep}},
                              3, 1};
    const float fStart = pHigh->fY - pHigh->fHalfHeight - 18.0f * u;
    pPage->Place(tBlock, 121, [&](int i) {
        const float fY = fStart + 5.0f * u * Alternate(i);
        const int nLines = pPage->bSeconds ? 3 : 1;
        float fLeft = pHigh->fX;
        for (int k = 0; k < pPage->tRoom.nControls; k++) {
            const TouchControl& tControl = pPage->tRoom.pControls[k];
            const bool bOfThem = tControl.eCommand == kCmdInteract || (tControl.eCommand >= kCmdSkill2 && tControl.eCommand <= kCmdSkill6);
            if (bOfThem && tControl.fY - tControl.fHalfHeight < fY + tBlock.aLines[nLines - 1].fOffset + fCap && tControl.fY + tControl.fHalfHeight > fY - fCap) {
                fLeft = fminf(fLeft, tControl.fX - tControl.fHalfWidth);
            }
        }
        return SpotAt{fLeft - 24.0f * u, fY};
    });
}

// Under the large button and beside the one for the second set; false, with nothing written, when there is no room.
bool LabelMainUnder(TouchPage* pPage, const TouchControl& tMain, const TouchControl& tSecond) {
    const int nItems = pPage->pPage->nItems, nTaken = pPage->tRoom.nTaken;
    const Room& tRoom = pPage->tRoom;
    const float u = pPage->u, fWords = pPage->fWords;
    const auto Try = [&](const TextBlock& tBlock, int nLines, int nPlaces, auto fnAt) {
        for (int i = 0; i < nPlaces; i++) {
            const SpotAt tAt = fnAt(i);
            if (pPage->Fits(tBlock, nLines, tAt.fX, tAt.fY)) {
                pPage->Write(tBlock, nLines, tAt.fX, tAt.fY);
                return true;
            }
        }
        return false;
    };
    const float fSmall = 16.8f * fWords * u, fR = tSecond.fHalfWidth;
    const TextLine tLine = {"7-12", kInkBone, fSmall, 0.0f};
    const float fMostX = tRoom.rcBounds.fRight - 0.5f * pPage->pfnWidth(tLine.szText, fSmall);
    const bool bSecond = Try({{tLine}, 1, -1}, 1, 1, [&](int) { return SpotAt{tSecond.fX + fR + 14.0f * u, tSecond.fY}; }) ||
                         Try({{tLine}, 1, 0}, 1, 20, [&](int i) { return SpotAt{fminf(tSecond.fX, fMostX), tSecond.fY + fR + fSmall + (6.0f + 3.0f * (float)i) * u}; });
    const float fCap = 18.2f * fWords * u;
    const auto Under = [&](const TextBlock& tBlock) {
        const float fMost = tRoom.rcBounds.fRight - 0.5f * pPage->pfnWidth(tBlock.aLines[0].szText, fCap) - 2.0f;
        const float fBottom = tMain.fY + tMain.fHalfHeight + 0.8f * fCap;
        return Try(tBlock, tBlock.nLines, 40, [&](int i) { return SpotAt{fminf(tMain.fX, fMost), fBottom + 3.0f * u * (float)i}; });
    };
    const TextBlock tLong = {{{"Talk, pick up, open, else skill 1", kInkBone, fCap, 0.0f}}, 1, 0};
    const TextBlock tShort = {{{"Talk, pick up, open", kInkBone, fCap, 0.0f}, {"else skill 1", kInkSoft, pPage->Second(), 29.0f * fWords * u}}, 2, 0};
    if (bSecond && (Under(tLong) || Under(tShort))) {
        return true;
    }
    pPage->pPage->nItems = nItems;
    pPage->tRoom.nTaken = nTaken;
    return false;
}

void LabelMain(TouchPage* pPage) {
    const Room& tRoom = pPage->tRoom;
    const TouchControl* pMain = FindControl(tRoom, kCmdInteract);
    const TouchControl* pSecond = FindControl(tRoom, kCmdSecondBar);
    if (!pMain || !pSecond || LabelMainUnder(pPage, *pMain, *pSecond)) {
        return;
    }
    // The buttons stand at the bottom edge: lines run out under them to words on their left.
    const float u = pPage->u, fCap = 18.2f * pPage->fWords * u;
    float fLeft = pMain->fX, fBottom = pMain->fY;
    for (int i = 0; i < tRoom.nControls; i++) {
        const TouchControl& tControl = tRoom.pControls[i];
        if (tControl.eCommand == kCmdSecondBar || (tControl.eCommand >= kCmdSkill2 && tControl.eCommand <= kCmdSkill6)) {
            fLeft = fminf(fLeft, tControl.fX - tControl.fHalfWidth);
            fBottom = fmaxf(fBottom, tControl.fY + tControl.fHalfHeight);
        }
    }
    const float fTextX = fLeft - 36.0f * u;
    float fY = fminf(fBottom, tRoom.rcBounds.fBottom - fCap);
    struct Row {
        const TouchControl* pControl;
        const char* szText;
        float fLineY;
    };
    const Row aRows[] = {{pSecond, "Skills 7-12", fBottom + 6.0f * u}, {pMain, "Talk, pick up, open, else skill 1", fBottom + 2.0f * u}};
    for (const Row& tRow : aRows) {
        const TextBlock tBlock = {{{tRow.szText, kInkBone, fCap, 0.0f}}, 1, 1};
        const int nAt = pPage->Place(tBlock, 40, [&](int i) { return SpotAt{fTextX, fY - 3.0f * u * (float)i}; });
        fY -= 3.0f * u * (float)(nAt < 0 ? 0 : nAt);
        pPage->Line(tRow.pControl->fX, tRow.pControl->fY + tRow.pControl->fHalfHeight, tRow.pControl->fX, tRow.fLineY);
        pPage->Line(tRow.pControl->fX, tRow.fLineY, fLeft - 4.0f * u, tRow.fLineY);
        pPage->Line(fLeft - 4.0f * u, tRow.fLineY, fTextX + 10.0f * u, fY);
        fY -= 1.7f * fCap;
    }
}

// The title, and the two boxes to tap, which stay inside the picture: a finger beside it is nobody's.
void PlaceTop(TouchPage* pPage, const PadRect& rcPicture) {
    const float u = pPage->u, fWords = pPage->fWords;
    const float fMiddle = 0.5f * (float)(rcPicture.nLeft + rcPicture.nRight), fTop = pPage->tRoom.rcBounds.fTop;
    const TextBlock tTitle = {{{"CONTROLS", kInkBright, kTitleCap * fWords * u, 0.0f}}, 1, 0};
    const int nTitle = pPage->Place(tTitle, 200, [&](int i) { return SpotAt{fMiddle, fTop + (38.0f + 3.0f * (float)i) * u}; });
    const float fCap = 17.5f * fWords * u, fPad = 72.0f * fWords * u, fHeight = 52.0f * fWords * u, fGap = 50.0f * u;
    const float fClose = pPage->pfnWidth("Close", fCap) + fPad, fChange = pPage->pfnWidth("Change buttons", fCap) + fPad;
    const float fLeft = fMiddle - 0.5f * (fClose + fGap + fChange);
    for (int i = nTitle < 0 ? 0 : nTitle; i < 200; i++) {
        const float fY = fTop + (112.0f * fWords + 3.0f * (float)i) * u;
        const PageRect rcClose = {fLeft, fY - 0.5f * fHeight, fLeft + fClose, fY + 0.5f * fHeight};
        const PageRect rcChange = {rcClose.fRight + fGap, rcClose.fTop, rcClose.fRight + fGap + fChange, rcClose.fBottom};
        const bool bInside = rcClose.fLeft >= (float)rcPicture.nLeft && rcChange.fRight <= (float)rcPicture.nRight &&
                             rcClose.fTop >= (float)rcPicture.nTop && rcClose.fBottom <= (float)rcPicture.nBottom;
        if (!bInside || !pPage->tRoom.IsFree(rcClose) || !pPage->tRoom.IsFree(rcChange)) {
            continue;
        }
        const Canvas tCanvas = {pPage->pPage, pPage->pfnWidth, 0.0f, 0.0f, 1.0f};
        const PageRect* const apRects[] = {&rcClose, &rcChange};
        for (const PageRect* pRect : apRects) {
            const float fX = 0.5f * (pRect->fLeft + pRect->fRight), fWidth = pRect->fRight - pRect->fLeft;
            tCanvas.Add(kPageFrame, fX, fY, fWidth, fHeight);
            tCanvas.Text(pRect == &rcClose ? "Close" : "Change buttons", fX, fY, fCap, fWidth, 0, kInkBone);
            pPage->tRoom.Take(*pRect);
        }
        pPage->pPage->rcClose = rcClose;
        pPage->pPage->rcChange = rcChange;
        return;
    }
    pPage->pPage->bComplete = false;
}

// Marks with a drawing of their own: the tap on the world, and the stick that comes wherever the thumb goes down.
void PlaceMarks(TouchPage* pPage, const PageView& tView, const PadRect& rcPicture, bool bStick) {
    const float u = pPage->u, fCap = pPage->First(), fStep = 31.0f * pPage->fWords * u;
    const Canvas tCanvas = {pPage->pPage, pPage->pfnWidth, 0.0f, 0.0f, 1.0f};
    const float fMiddle = 0.5f * (float)(rcPicture.nLeft + rcPicture.nRight), fTop = pPage->tRoom.rcBounds.fTop;
    {
        const float fR = 26.0f * u;
        const TextBlock tBlock = {{{"Tap the world", kInkBone, fCap, 0.0f}, {"walk, attack, talk, pick up", kInkSoft, pPage->Second(), fStep}}, 2, 0};
        const int nAt = pPage->Place(tBlock, 700, [&](int i) {
            const SpotAt tAt = {fMiddle + 40.0f * u * Alternate(i % 7), fTop + (258.0f + 4.0f * (float)(i / 7)) * u};
            const float fY = tAt.fY - fR - 1.3f * fCap;
            const bool bFree = pPage->tRoom.IsFree({tAt.fX - fR, fY - fR, tAt.fX + fR, fY + fR});
            return bFree ? tAt : SpotAt{-1e6f, 0.0f};
        });
        if (nAt >= 0) {
            const SpotAt tAt = {fMiddle + 40.0f * u * Alternate(nAt % 7), fTop + (258.0f + 4.0f * (float)(nAt / 7)) * u};
            const float fY = tAt.fY - fR - 1.3f * fCap;
            tCanvas.Add(kPageTap, tAt.fX, fY, 0.0f, 2.0f * fR);
            pPage->tRoom.Take({tAt.fX - fR, fY - fR, tAt.fX + fR, fY + fR});
        }
    }
    if (!bStick) {
        return;
    }
    const float fW = (float)tView.nWidth, fH = (float)tView.nHeight;
    const TextBlock tBlock = {{{"Move", kInkBone, fCap, 0.0f}, {"thumb down anywhere here", kInkSoft, pPage->Second(), fStep}}, 2, -1};
    constexpr float kSizes[] = {78.0f, 60.0f, 46.0f};
    for (int nLines = pPage->bSeconds ? 2 : 1; nLines > 0; nLines--) {
        for (float fSize : kSizes) {
            const float fR = fSize * u;
            for (int i = 0; i < 21 * 21; i++) {
                const float fX = 0.256f * fW + 0.012f * fW * Alternate(i % 21), fY = 0.79f * fH + 0.02f * fH * Alternate(i / 21);
                const SpotAt tAt = {fX + fR + 18.0f * u, fY - (nLines > 1 ? 0.5f * fStep : 0.0f)};
                const PageRect rc = {fX - fR, fY - fR, fX + fR, fY + fR};
                if (rc.fRight > kStickZoneMaxXFrac * fW || rc.fTop < kStickZoneMinYFrac * fH || !pPage->tRoom.IsFree(rc) ||
                    !pPage->Fits(tBlock, nLines, tAt.fX, tAt.fY)) {
                    continue;
                }
                tCanvas.Add(kPageDashes, fX, fY, 0.0f, 2.0f * fR);
                pPage->tRoom.Take(rc);
                pPage->Write(tBlock, nLines, tAt.fX, tAt.fY);
                return;
            }
        }
    }
    pPage->pPage->bComplete = false;
}

}  // namespace

// ---- words ----

void DescribeCommand(const Settings& tSettings, Command eCommand, ControlText* pText) {
    *pText = {};
    const auto Say = [pText](const char* szFirst, const char* szSecond = "") {
        snprintf(pText->szFirst, sizeof(pText->szFirst), "%s", szFirst);
        snprintf(pText->szSecond, sizeof(pText->szSecond), "%s", szSecond);
    };
    if (IsSkill(eCommand)) {
        snprintf(pText->szFirst, sizeof(pText->szFirst), "Skill %d", eCommand - kCmdSkill1 + 1);
    } else if (eCommand >= kCmdBelt1 && eCommand <= kCmdBelt4) {
        snprintf(pText->szFirst, sizeof(pText->szFirst), "Potion %d", eCommand - kCmdBelt1 + 1);
    } else if (eCommand >= kCmdMercBelt1 && eCommand <= kCmdMercBelt4) {
        snprintf(pText->szFirst, sizeof(pText->szFirst), "Mercenary potion %d", eCommand - kCmdMercBelt1 + 1);
    }
    switch (eCommand) {
    case kCmdInteract:
        Say("Talk, pick up, open");
        break;
    case kCmdSkill2:
        Say("Skill 2", "else attack");
        break;
    case kCmdSecondBar:
        Say("Second set (hold)", "see below");
        break;
    case kCmdItemLabels:
        Say(tSettings.bLabelToggle ? "Item names on / off" : "Item names (hold)");
        break;
    case kCmdToggleRun:
        Say("Walk / run");
        break;
    case kCmdSwapWeapons:
        Say("Swap weapons");
        break;
    case kCmdMap:
        Say("Map");
        break;
    case kCmdEscape:
        Say("Game menu");
        break;
    case kCmdInventory:
        Say("Inventory");
        break;
    case kCmdCharacter:
        Say("Character");
        break;
    case kCmdSkillTree:
        Say("Skills");
        break;
    case kCmdQuests:
        Say("Quests");
        break;
    case kCmdSkillList:
        Say("Choose skills");
        break;
    default:
        break;
    }
}

void DescribeButton(const Settings& tSettings, PadButton eButton, ControlText* pText) {
    DescribeCommand(tSettings, FindBinding(tSettings, kContextGame, {eButton, kLayerBase}), pText);
}

void DescribeStick(const Settings& tSettings, bool bRight, ControlText* pText) {
    ControlText tPress;
    DescribeButton(tSettings, bRight ? kPadR3 : kPadL3, &tPress);
    *pText = {};
    snprintf(pText->szFirst, sizeof(pText->szFirst), bRight == tSettings.bSwapSticks ? "Move" : D2Client::Input::CanStickPick(tSettings) ? "Aim, choose item" : "Aim");
    if (tPress.szFirst[0]) {
        Append(pText->szSecond, sizeof(pText->szSecond), "press: ");
        AppendLower(pText->szSecond, sizeof(pText->szSecond), tPress.szFirst);
    }
}

void DescribeCross(const Settings& tSettings, ControlText* pText) {
    *pText = {};
    const CrossNames tCross = ReadCross(tSettings, kLayerBase);
    if (HasFour(tCross, kCmdBelt1, pText->szSecond, sizeof(pText->szSecond))) {
        snprintf(pText->szFirst, sizeof(pText->szFirst), "Potions 1-4");
        return;
    }
    pText->szSecond[0] = 0;
    NameCross(tSettings, tCross, 0, 1, pText->szFirst, sizeof(pText->szFirst));
    char* szRest = pText->szFirst[0] ? pText->szSecond : pText->szFirst;
    NameCross(tSettings, tCross, 2, 3, szRest, pText->szFirst[0] ? sizeof(pText->szSecond) : sizeof(pText->szFirst));
}

int ListCombos(const Settings& tSettings, Combo* pCombos, int nMax) {
    ComboList tList = {pCombos, nMax, 0};
    constexpr Layer kLayers[] = {kLayerSecond, kLayerLabels};
    PadButton aHolders[2];
    for (int i = 0; i < (int)(sizeof(aHolders) / sizeof(aHolders[0])); i++) {
        aHolders[i] = FirstBinding(tSettings, HolderOf(kLayers[i]), kLayerBase).eButton;
        if (aHolders[i] != kPadNone) {
            AddCrossCombo(tSettings, kLayers[i], aHolders[i], &tList);
            AddSkillCombo(tSettings, kLayers[i], aHolders[i], &tList);
        }
    }
    for (int i = 0; i < (int)(sizeof(aHolders) / sizeof(aHolders[0])); i++) {
        if (aHolders[i] != kPadNone) {
            AddSingleCombos(tSettings, kLayers[i], aHolders[i], &tList);
        }
    }
    AddSingleCombos(tSettings, kLayerBase, kPadNone, &tList);
    return tList.nCount;
}

// ---- pages ----

void LayoutPadPage(const PageView& tView, const Settings& tSettings, const char (*aszButtons)[16], ControlsPage* pPage) {
    pPage->nItems = 0;
    pPage->bComplete = true;
    const PadRect& rcSafe = tView.rcSafe;
    const float fWidth = (float)(rcSafe.nRight - rcSafe.nLeft), fHeight = (float)(rcSafe.nBottom - rcSafe.nTop);
    const float u = fminf(fWidth / kPageWidth, fHeight / kPageHeight);
    pPage->fUnit = u;
    const float fTall = fHeight / u;
    const float f = fTall >= kTallPage ? 1.3f : 1.0f;
    Canvas tCanvas = {pPage, tView.pfnWidth, (float)rcSafe.nLeft + 0.5f * (fWidth - kPageWidth * u), (float)rcSafe.nTop, u};

    tCanvas.Add(kPageRim, 0.5f * (float)(rcSafe.nLeft + rcSafe.nRight), 0.5f * (float)(rcSafe.nTop + rcSafe.nBottom), fWidth - 16.0f * u,
                fHeight - 16.0f * u);
    tCanvas.Text("CONTROLS", 780.0f, 44.0f * f, kTitleCap * f, 1400.0f, 0, kInkBright);

    // The box is as large as the page leaves it; what is left over goes between the parts.
    static Combo s_aCombos[kMaxCombos];
    const int nCombos = ListCombos(tSettings, s_aCombos, kMaxCombos);
    const float fFoot = 66.0f * f, fDrawing = 520.0f;
    float fScale = f, fBox = 0.0f;
    for (;; fScale *= 0.94f) {
        fBox = BoxHeight(FlowCombos(tCanvas, s_aCombos, nCombos, aszButtons, 0.0f, fScale, false), fScale);
        if (fDrawing + fBox + fFoot <= fTall + 0.5f || fScale < 0.4f) {
            break;
        }
    }
    const float fSpare = fmaxf(0.0f, fTall - fDrawing - fBox - fFoot);
    const float fDown = 0.35f * fSpare;
    const float fBoxTop = fDrawing + 0.65f * fSpare;
    if (nCombos) {
        tCanvas.Shape(kPageBox, kBoxLeft + 0.5f * kBoxWidth, fBoxTop + 0.5f * fBox, kBoxWidth, fBox);
        FlowCombos(tCanvas, s_aCombos, nCombos, aszButtons, fBoxTop, fScale, true);
    }

    Canvas tPad = tCanvas;
    tPad.fTop += fDown * u;
    tPad.Shape(kPageBody, 780.0f, 324.0f, 604.0f, 330.0f);
    tPad.Button(kPadLT, 610.0f, 132.0f, 40.0f, 84.0f);
    tPad.Button(kPadRT, 950.0f, 132.0f, 40.0f, 84.0f);
    tPad.Button(kPadLB, 610.0f, 184.0f, 36.0f, 104.0f);
    tPad.Button(kPadRB, 950.0f, 184.0f, 36.0f, 104.0f);
    tPad.Shape(kPageStick, 592.0f, 268.0f, 0.0f, 74.0f);
    tPad.Shape(kPageStick, 860.0f, 350.0f, 0.0f, 74.0f);
    tPad.Shape(kPageCross, 690.0f, 350.0f, 68.0f, 68.0f);
    tPad.Button(kPadView, 728.0f, 258.0f, 36.0f);
    tPad.Button(kPadMenu, 832.0f, 258.0f, 36.0f);
    tPad.Button(kPadY, 968.0f, 226.0f, 42.0f);
    tPad.Button(kPadA, 968.0f, 314.0f, 42.0f);
    tPad.Button(kPadX, 924.0f, 270.0f, 42.0f);
    tPad.Button(kPadB, 1012.0f, 270.0f, 42.0f);

    struct Spot {
        float fX;
        float fY;
    };
    struct Callout {
        PadButton eButton;
        int nWhat;  // 0: the button, 1: the left stick, 2: the right one, 3: the D-pad
        bool bRight;
        float fY;
        Spot aLine[3];
        int nLine;
    };
    static constexpr Callout kCallouts[] = {
        {kPadLT, 0, false, 116, {{500, 108}, {566, 128}}, 2},
        {kPadLB, 0, false, 190, {{556, 182}}, 1},
        {kPadNone, 1, false, 258, {{553, 262}}, 1},
        {kPadNone, 3, false, 338, {{470, 330}, {520, 350}, {654, 350}}, 3},
        {kPadRT, 0, true, 116, {{994, 128}}, 1},
        {kPadRB, 0, true, 168, {{1120, 160}, {1004, 182}}, 2},
        {kPadY, 0, true, 220, {{1100, 212}, {991, 224}}, 2},
        {kPadB, 0, true, 272, {{1035, 268}}, 1},
        {kPadA, 0, true, 324, {{1080, 316}, {991, 314}}, 2},
        {kPadNone, 2, true, 396, {{1100, 388}, {1040, 352}, {899, 350}}, 3},
    };
    constexpr float kColumn = 362.0f;
    const float fSpread = f > 1.0f ? 1.25f : 1.0f;  // larger words stand further apart
    for (const Callout& tCallout : kCallouts) {
        ControlText tText;
        if (tCallout.nWhat == 0) {
            DescribeButton(tSettings, tCallout.eButton, &tText);
        } else if (tCallout.nWhat == 3) {
            DescribeCross(tSettings, &tText);
        } else {
            DescribeStick(tSettings, tCallout.nWhat == 2, &tText);
        }
        if (!tText.szFirst[0]) {
            continue;
        }
        const float fY = 256.0f + (tCallout.fY - 256.0f) * fSpread;
        const float fTextX = tCallout.bRight ? 1174.0f : 386.0f, fTextY = fY - 9.0f;
        const int nAlign = tCallout.bRight ? -1 : 1;
        tPad.Text(tText.szFirst, fTextX, fTextY, kFirstCap * f, kColumn, nAlign, kInkBone);
        tPad.Text(tText.szSecond, fTextX, fTextY + 31.0f * f, kSecondCap * f, kColumn, nAlign, kInkSoft);
        Spot tFrom = {tCallout.bRight ? 1162.0f : 398.0f, fY - 8.0f};
        for (int i = 0; i < tCallout.nLine; i++) {
            const bool bLevel = tCallout.nLine > 1 && i == 0;  // the first part runs level with the words
            const Spot tTo = {tCallout.aLine[i].fX, bLevel ? tFrom.fY : tCallout.aLine[i].fY};
            tPad.Line(tFrom.fX, tFrom.fY, tTo.fX, tTo.fY);
            tFrom = tTo;
        }
    }

    // X has its words under the pad, View and Menu theirs above them.
    ControlText tText;
    DescribeButton(tSettings, kPadX, &tText);
    if (tText.szFirst[0]) {
        tPad.Text(tText.szFirst, 780.0f, 442.0f, kFirstCap * f, 380.0f, 0, kInkBone);
        tPad.Text(tText.szSecond, 780.0f, 442.0f + 31.0f * f, kSecondCap * f, 380.0f, 0, kInkSoft);
        tPad.Line(780.0f, 424.0f, 780.0f, 300.0f);
        tPad.Line(780.0f, 300.0f, 901.0f, 274.0f);
    }
    ControlText tMenu;
    DescribeButton(tSettings, kPadView, &tText);
    DescribeButton(tSettings, kPadMenu, &tMenu);
    constexpr float kFrom = 645.0f, kTo = 935.0f, kApart = 16.0f;
    float fCap = kSecondCap;
    float fView = tPad.Width(tText.szFirst, fCap), fMenu = tPad.Width(tMenu.szFirst, fCap);
    while (fView + fMenu + kApart > kTo - kFrom) {
        fCap *= 0.95f;
        fView = tPad.Width(tText.szFirst, fCap);
        fMenu = tPad.Width(tMenu.szFirst, fCap);
    }
    float fViewX = 722.0f, fMenuX = 832.0f;
    const float fOver = fViewX + 0.5f * fView + kApart - (fMenuX - 0.5f * fMenu);
    if (fOver > 0.0f && fView > 0.0f && fMenu > 0.0f) {
        fViewX -= 0.5f * fOver;
        fMenuX += 0.5f * fOver;
        const float fOut = fmaxf(kFrom - (fViewX - 0.5f * fView), 0.0f) - fmaxf(fMenuX + 0.5f * fMenu - kTo, 0.0f);
        fViewX += fOut;
        fMenuX += fOut;
    }
    tPad.Text(tText.szFirst, fViewX, 218.0f, fCap, kTo - kFrom, 0, kInkBone);
    tPad.Text(tMenu.szFirst, fMenuX, 218.0f, fCap, kTo - kFrom, 0, kInkBone);

    // The two ways on, by button or by tap.
    const PadButton eClose = FirstBinding(tSettings, kCmdMenuBack, kLayerBase).eButton;
    PadButton eChange = FirstBinding(tSettings, kCmdMenuShift, kLayerBase).eButton;
    if (eChange == kPadNone) {
        eChange = FirstBinding(tSettings, kCmdMenuRemap, kLayerBase).eButton;
    }
    const float fFootY = fTall - 36.0f * f, fFootCap = 16.8f * f, fKey = 34.0f * f, fApart = 68.0f * f;
    const float fCloseRoom = ButtonRoom(eClose) / kComboKey * fKey + 9.0f * f, fChangeRoom = ButtonRoom(eChange) / kComboKey * fKey + 9.0f * f;
    const float fCloseText = tCanvas.Width("Close", fFootCap), fChangeText = tCanvas.Width("Change buttons", fFootCap);
    float fX = 780.0f - 0.5f * (fCloseRoom + fCloseText + fApart + fChangeRoom + fChangeText);
    const auto Foot = [&](PadButton eButton, const char* szText, float fRoom, float fText) {
        const float fBar = fRoom - 9.0f * f;
        tCanvas.Button(eButton, fX + 0.5f * fBar, fFootY, fKey, fBar > fKey + 1.0f ? fBar : 0.0f);
        tCanvas.Text(szText, fX + fRoom, fFootY, fFootCap, kPageWidth, -1, kInkBone);
        const PageRect rc = {tCanvas.X(fX - 14.0f), tCanvas.Y(fFootY - 27.0f * f), tCanvas.X(fX + fRoom + fText + 14.0f), tCanvas.Y(fFootY + 27.0f * f)};
        fX += fRoom + fText + fApart;
        return rc;
    };
    pPage->rcClose = Foot(eClose, "Close", fCloseRoom, fCloseText);
    pPage->rcChange = Foot(eChange, "Change buttons", fChangeRoom, fChangeText);
}

void LayoutTouchPage(const PageView& tView, const PadRect& rcPicture, const Settings& tSettings, const TouchControl* pControls, int nControls,
                     ControlsPage* pPage) {
    const PadRect& rcSafe = tView.rcSafe;
    const float fWidth = (float)(rcSafe.nRight - rcSafe.nLeft), fHeight = (float)(rcSafe.nBottom - rcSafe.nTop);
    const float u = fminf(fWidth / kPageWidth, fHeight / kPageHeight);
    const float fWords = fHeight / u >= kTallPage ? 1.25f : 1.0f;
    const float fEdge = 6.0f * u;
    static TouchPage s_tPage;
    // The second lines go before any word gets smaller.
    constexpr float kSizes[] = {1.0f, 0.9f, 0.8f, 0.7f, 0.6f};
    for (int i = 0; i < 2 * (int)(sizeof(kSizes) / sizeof(kSizes[0])); i++) {
        pPage->nItems = 0;
        pPage->bComplete = true;
        pPage->fUnit = u;
        pPage->rcClose = pPage->rcChange = {};
        s_tPage = {};
        s_tPage.pPage = pPage;
        s_tPage.pfnWidth = tView.pfnWidth;
        s_tPage.tRoom.rcBounds = {(float)rcSafe.nLeft + fEdge, (float)rcSafe.nTop + fEdge, (float)rcSafe.nRight - fEdge, (float)rcSafe.nBottom - fEdge};
        s_tPage.tRoom.pControls = pControls;
        s_tPage.tRoom.nControls = nControls;
        s_tPage.tRoom.fMargin = 4.0f * u;
        s_tPage.u = u;
        s_tPage.fWords = fWords * kSizes[i / 2];
        s_tPage.bSeconds = !(i & 1);
        if (nControls > 0) {
            LabelSide(&s_tPage, tSettings);
            LabelBelt(&s_tPage);
            LabelMain(&s_tPage);
            LabelSkills(&s_tPage);
        }
        PlaceTop(&s_tPage, rcPicture);
        PlaceMarks(&s_tPage, tView, rcPicture, nControls > 0);
        const TextBlock tFoot = {{{"In bags and menus: tap to select, hold to use", kInkBright, 18.2f * s_tPage.fWords * u, 0.0f}}, 1, 0};
        s_tPage.Place(tFoot, 120, [&](int n) { return SpotAt{0.5f * (float)(rcPicture.nLeft + rcPicture.nRight), (float)rcSafe.nBottom - (45.0f + 3.0f * (float)n) * u}; });
        if (pPage->bComplete) {
            return;
        }
    }
}

bool IsInRect(const PageRect& rc, float fX, float fY) {
    return fX >= rc.fLeft && fX < rc.fRight && fY >= rc.fTop && fY < rc.fBottom;
}

// ---- the first time ----

bool IsFirstTime(const Settings& tSettings, InputDevice eDevice, bool bPadConnected) {
    if (!tSettings.bShowControls) {
        return false;
    }
    // With a pad connected there are no touch controls to show, whatever taps the screen.
    return bPadConnected ? eDevice == kDevicePad && !tSettings.bControlsSeenPad : eDevice == kDeviceTouch && !tSettings.bControlsSeenTouch;
}

bool StepFirstTime(FirstTimeWait* pWait, const FirstTimeView& tView, const Settings& tSettings, uint64_t nNowMs) {
    if (!IsFirstTime(tSettings, tView.eDevice, tView.bPadConnected) || !tView.bInTown || !tView.bAlone || !tView.bStanding || tView.bHeld) {
        *pWait = {};
        return false;
    }
    if (!pWait->nSinceMs) {
        pWait->nSinceMs = nNowMs;
    }
    return nNowMs - pWait->nSinceMs >= kFirstTimeMs;
}

}  // namespace Win32Posix::Pad

#endif  // !defined(_WIN32) && D2_BACKEND_POSIX
