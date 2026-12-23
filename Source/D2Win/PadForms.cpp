// The front end under the pad: the places its controls accept a click, and the character list's arrow keys.
#include "Source/D2Win/PadForms.h"

#if !defined(_WIN32) && D2_BACKEND_POSIX

#include <string.h>

#include "Source/D2CMP/D2CMP.h"
#include "Source/D2Client/D2ControlStrc.h"
#include "Source/D2Client/D2GfxDataStrc.h"
#include "Source/D2Lang/D2Lang.h"
#include "Source/D2Launch/Src/MainMenus.h"
#include "Source/D2Multi/Src/ChatDlg.h"
#include "Source/D2Win/D2Win.globals.h"
#include "Source/D2Win/D2WinAccountList.h"
#include "Source/D2Win/D2WinAnimImage.h"
#include "Source/D2Win/D2WinImageEx.h"
#include "Source/D2Win/D2WinList.h"
#include "Source/D2Win/D2WinImage.h"
#include "Source/D2Win/D2WinPopup.h"
#include "Source/D2Win/D2WinScrollbar.h"
#include "Source/D2Win/Src/D2WinAccountList.h"
#include "Source/D2Win/Src/D2WinFont.h"
#include "Source/D2Win/Src/D2WinImage.h"
#include "Source/D2Win/Src/D2WinList.h"
#include "Source/D2Win/Src/D2WinPopup.h"
#include "Source/D2Win/Src/D2WinTextBox.h"
#include "Source/D2gfx/D2gfx.public.h"
#include "Source/Fog/Fog.h"
#include "Source/StormMac/Win32Posix/Win32PosixPad.h"

namespace D2Win::PadForms {

namespace {

namespace Pad = Win32Posix::Pad;

constexpr int kMaxFrames = 4;
// The hints' row, below every control of the menus, and their places either side of the middle.
constexpr int kHintAboveBottom = 11;
constexpr int kSelectHintLeft = 60;
constexpr int kBackHintRight = 40;
constexpr int kVkEscape = 0x1B;
constexpr uint16_t kExitGameString = 0x13F5;  // "Exit Diablo II", on the main menu's button alone
constexpr uint16_t kCancelString = 0x13EF;
constexpr uint16_t kNoString = 0x142F;
constexpr uint16_t kSinglePlayerString = 0x13F2;
constexpr uint16_t kCreateCharString = 0x2A50;  // "Create New Character", on the character list alone
// A menu loop draws within this of its first turn: it draws every 40 ms.
constexpr uint64_t kFirstDrawMs = 50;
// A held stick reports again well within this.
constexpr uint64_t kStickRestMs = 200;
// Windows' double-click time: a second press sooner than that was meant for the screen before.
constexpr uint64_t kNewScreenMs = 500;
constexpr uint64_t kClicks = Pad::CommandBit(Pad::kCmdMenuSelect) | Pad::CommandBit(Pad::kCmdMenuUse);
constexpr uint64_t kBacks = Pad::CommandBit(Pad::kCmdMenuBack) | Pad::CommandBit(Pad::kCmdMenuClose);
constexpr uint64_t kDirections = Pad::CommandBit(Pad::kCmdMenuUp) | Pad::CommandBit(Pad::kCmdMenuDown) |
                                 Pad::CommandBit(Pad::kCmdMenuLeft) | Pad::CommandBit(Pad::kCmdMenuRight);

// The controls of this call that take a click, in the game's own order: the first one under a point gets it.
struct Forms {
    Pad::SnapItem aItems[Pad::kMaxSnapItems];
    const D2ControlStrc* apControls[Pad::kMaxSnapItems];
    bool abBlank[Pad::kMaxSnapItems];  // a text box showing no text
    bool abSlot[Pad::kMaxSnapItems];   // a character of the character list
    int nItems;
    const D2ControlStrc* apFrames[kMaxFrames];  // the character list's selection frames
    int nFrames;
    const ::D2WinScrollbar* pScrollbar;
    int nWidth;
    int nHeight;
};

Forms gForms;

// What the character list shows, to see whether an arrow key changed anything.
struct ListView {
    bool bSelected;
    int nX;
    int nY;
    int nScroll;
    uint32_t nText;
};

// An arrow key we tapped: the game handles the message before the next call.
struct Tap {
    const D2ControlStrc* pFrame;  // nullptr: none pending
    Pad::Direction eDirection;
    ListView tBefore;
};

Tap gTap;

// The screen as the pad last found it; all zero while another device is active.
struct Screen {
    bool bKnown;
    uint64_t nForms;
    uint64_t nPopup;
    uint64_t nHoldUntilMs;  // no clicks before this
    uint64_t nDrawnByMs;    // nonzero after a game until the new screen has had time to be drawn
    bool bModal;            // a box was up
    // The stick and the D-pad each on its own: a worn stick that never rests must not take the D-pad with it.
    bool bStick, bDpad;        // used in the last step
    bool bOldStick, bOldDpad;  // since before the change, in a modal box since before clicks count: no answer to what the screen shows
};

Screen gScreen;

// Set by Leave: a menu loop has ended, so a game lies between the last screen and the next.
bool gbAfterLoop;
bool gbStickWaits;  // the stick has not rested since
uint64_t gnStickMovedMs;

// The controls that get input: the modal box to the list's end, or all of them.
D2ControlStrc* ActiveForms() {
    return Src::D2WinMain::pFormImage ? Src::D2WinMain::pFormImage : Src::D2WinMain::pFormsList;
}

bool IsUsable(const D2ControlStrc* pControl) {
    const uint32_t dwState = (uint32_t)pControl->dwState;
    return (dwState & Fog::BitBuffer::gadwBitMasks[0]) && (dwState & Fog::BitBuffer::gadwBitMasks[2]);
}

// The area MessagePump's click test uses; a control's y is its bottom edge.
Pad::PadRect ControlRect(const D2ControlStrc* pControl) {
    return {pControl->dwPosX, pControl->dwPosY - pControl->dwSizeY, pControl->dwPosX + pControl->dwSizeX, pControl->dwPosY};
}

Pad::PadRect Intersect(const Pad::PadRect& a, const Pad::PadRect& b) {
    return {a.nLeft > b.nLeft ? a.nLeft : b.nLeft, a.nTop > b.nTop ? a.nTop : b.nTop, a.nRight < b.nRight ? a.nRight : b.nRight,
            a.nBottom < b.nBottom ? a.nBottom : b.nBottom};
}

void Add(const D2ControlStrc* pControl, const Pad::PadRect& rcArea, Pad::SnapGroup eGroup, bool bBlank = false) {
    const Pad::PadRect rc = Intersect(rcArea, {0, 0, gForms.nWidth, gForms.nHeight});
    if (rc.nLeft >= rc.nRight || rc.nTop >= rc.nBottom || gForms.nItems == Pad::kMaxSnapItems) {
        return;
    }
    // An earlier control over all of it takes every click there.
    for (int i = 0; i < gForms.nItems; i++) {
        const Pad::PadRect& rcEarlier = gForms.aItems[i].rc;
        if (rcEarlier.nLeft <= rc.nLeft && rcEarlier.nTop <= rc.nTop && rcEarlier.nRight >= rc.nRight && rcEarlier.nBottom >= rc.nBottom) {
            return;
        }
    }
    const int i = gForms.nItems++;
    gForms.aItems[i] = {rc, eGroup, i};
    gForms.apControls[i] = pControl;
    gForms.abBlank[i] = bBlank;
    gForms.abSlot[i] = false;
}

bool HasText(const ::D2WinTextBox* pTextBox) {
    for (const D2WinTextBoxLineStrc* pLine = pTextBox->sListState.pLineHead; pLine; pLine = pLine->pNext) {
        for (const uint16_t* wszCell : pLine->apwszCells) {
            for (; wszCell && *wszCell; wszCell++) {
                if (*wszCell != ' ') {
                    return true;
                }
            }
        }
    }
    return false;
}

// A selectable text box takes a click per line (D2WinTextBox::Push), any other one only with a callback.
void AddTextBox(D2ControlStrc* pControl) {
    ::D2WinTextBox* pTextBox = (::D2WinTextBox*)pControl;
    const D2WinTextBoxListStateStrc& tList = pTextBox->sListState;
    if (tList.nLineCount < 1) {
        return;
    }
    if (!(tList.dwStyleFlags & 1)) {
        if (pControl->fpOnPress) {
            Add(pControl, ControlRect(pControl), Pad::kSnapRow, !HasText(pTextBox));
        }
        return;
    }
    const int32_t nOldFont = Src::D2WinFont::SetAndReturnLastFont(pTextBox->nScrollWidth);
    const int nRowHeight = (int)Src::D2WinFont::GetCurrentFontHeight() + pTextBox->pLineSpacingGlobal;
    const int nVisible = Src::D2WinTextBox::GetVisibleLineCount(pTextBox);
    Src::D2WinFont::SetAndReturnLastFont(nOldFont);
    const Pad::PadRect rcBox = ControlRect(pControl);
    for (int nRow = 0; nRow < nVisible && tList.nTopLineIndex + nRow < tList.nLineCount && nRowHeight > 0; nRow++) {
        const int nTop = rcBox.nTop + tList.nTextOffsetY + nRow * nRowHeight;
        Add(pControl, Intersect(rcBox, {rcBox.nLeft, nTop, rcBox.nRight, nTop + nRowHeight}), Pad::kSnapRow);
    }
}

// An animated image tests the frame of its current state (D2Win::HitTest).
Pad::PadRect AnimRect(const D2ControlStrc* pControl) {
    const ::D2WinAnimImage* pAnimImage = (const ::D2WinAnimImage*)pControl;
    DC6** ppImage = pAnimImage->pAnimFrames[pAnimImage->nAnimState].ppBaseImage;
    D2GfxDataStrc sGfxData;
    memset(&sGfxData, 0, sizeof(sGfxData));
    sGfxData.pDC6 = ppImage ? *ppImage : nullptr;
    DC6Block* pBlock = D2CMP::SRC::CelCmp::GetDC6BlockFromGfxData(&sGfxData);
    const int nLeft = pControl->dwPosX + D2CMP::SRC::CelCmp::GetDC6OffsetX(pBlock);
    const int nBottom = pControl->dwPosY + D2CMP::SRC::CelCmp::GetDC6OffsetY(pBlock);
    return {nLeft, nBottom - D2CMP::SRC::CelCmp::GetDC6Height(pBlock), nLeft + D2CMP::SRC::CelCmp::GetDC6Width(pBlock), nBottom};
}

// Images and animated images share a form type; their click handlers tell them apart.
void AddImage(D2ControlStrc* pControl) {
    if (pControl->fpPush == D2Win::Push) {
        if (pControl->fpOnPress) {
            Add(pControl, pControl->fpHitTest ? AnimRect(pControl) : ControlRect(pControl), Pad::kSnapOther);
        }
        return;
    }
    if (pControl->fpPush != Src::D2WinImage::Push) {
        return;
    }
    const ::D2WinImage* pImage = (const ::D2WinImage*)pControl;
    const Pad::PadRect rcImage = ControlRect(pControl);
    for (const D2WinImageHitArea* pArea = pImage->pHitAreas; pArea && pArea->pfnOnHit; pArea++) {
        const int nLeft = rcImage.nLeft + pArea->nX;
        const int nBottom = rcImage.nTop + pArea->nY;
        Add(pControl, Intersect(rcImage, {nLeft, nBottom - pArea->nHeight, nLeft + pArea->nWidth, nBottom}), Pad::kSnapOther);
    }
    if (pControl->fpOnPress) {
        Add(pControl, rcImage, Pad::kSnapOther);
    } else if (pControl->fpKey && !pImage->pHitAreas && gForms.nFrames < kMaxFrames) {
        gForms.apFrames[gForms.nFrames++] = pControl;
    }
}

void AddControl(D2ControlStrc* pControl) {
    // A selection frame counts while hidden: the list is there though its selection is scrolled out of view.
    if (pControl->neD2FormType == FORM_Image) {
        if (IsUsable(pControl) || (pControl->fpKey && !pControl->fpOnPress)) {
            AddImage(pControl);
        }
        return;
    }
    if (!IsUsable(pControl) || !pControl->fpPush) {
        return;
    }
    const Pad::PadRect rc = ControlRect(pControl);
    switch (pControl->neD2FormType) {
        case FORM_Button: {
            // Without a callback only a toggle does anything.
            if (pControl->fpOnPress || (((const ::D2WinButton*)pControl)->nButtonFlags & 2)) {
                Add(pControl, rc, Pad::kSnapButton);
            }
            break;
        }
        case FORM_EditBox:
            Add(pControl, rc, Pad::kSnapOther);
            break;
        case FORM_Smack:
            if (pControl->fpOnPress) {
                Add(pControl, rc, Pad::kSnapOther);
            }
            break;
        case FORM_TextBox:
            AddTextBox(pControl);
            break;
        case FORM_Scrollbar: {
            // Its two arrows: the rows D2WinScrollbar::Push takes as a step.
            const ::D2WinScrollbar* pScrollbar = (const ::D2WinScrollbar*)pControl;
            if (pScrollbar->nMaxValue > 0) {
                gForms.pScrollbar = pScrollbar;
                Add(pControl, {rc.nLeft, rc.nTop, rc.nRight, rc.nTop + 11}, Pad::kSnapButton);
                Add(pControl, {rc.nLeft, rc.nBottom - 9, rc.nRight, rc.nBottom}, Pad::kSnapButton);
            }
            break;
        }
        case FORM_List: {
            const ::D2WinList* pList = (const ::D2WinList*)pControl;
            for (const D2WinListEntry* pEntry = pList->sEntriesControl.pFirstEntry; pEntry; pEntry = pEntry->pNext) {
                Add(pControl, Intersect(rc, {pEntry->nLeft + 1, pEntry->nTop + 1, pEntry->nRight, pEntry->nBottom}), Pad::kSnapRow);
            }
            break;
        }
        case FORM_AccountList: {
            // Cells of 6 columns, as D2WinAccountList::Push counts them.
            const ::D2WinAccountList* pList = (const ::D2WinAccountList*)pControl;
            int nEntry = 0;
            for (const D2WinAccountListEntry* pEntry = pList->pFirstEntry; pEntry; pEntry = pEntry->pNext, nEntry++) {
                const int nLeft = rc.nLeft + nEntry % 6 * 0x78;
                const int nTop = rc.nTop - 4 + nEntry / 6 * 0x14;
                Add(pControl, Intersect(rc, {nLeft, nTop, nLeft + 0x78, nTop + 0x14}), Pad::kSnapRow);
            }
            break;
        }
        default:
            break;
    }
}

// An open popup takes the next click before any form does.
void AddPopup() {
    for (D2ControlStrc* pControl = Src::D2WinMain::pFormsList; pControl; pControl = pControl->pNext) {
        if (pControl->neD2FormType != FORM_Popup || !IsUsable(pControl)) {
            continue;
        }
        const ::D2WinPopup* pPopup = (const ::D2WinPopup*)pControl;
        const Pad::PadRect rc = ControlRect(pControl);
        for (int i = 0; i < pPopup->nMessageCount; i++) {
            if (pPopup->wszMessages[i].pfnOnClick) {
                Add(pControl, {rc.nLeft, rc.nTop + i * 0x14, rc.nRight, rc.nTop + (i + 1) * 0x14}, Pad::kSnapRow);
            }
        }
    }
}

// A text box without text is no target of its own: it widens the one on its left with the same callback (a character's icons), else goes.
void JoinBlankBoxes() {
    int nKept = 0;
    for (int i = 0; i < gForms.nItems; i++) {
        if (!gForms.abBlank[i]) {
            continue;
        }
        const D2ControlStrc* pBlank = gForms.apControls[i];
        for (int j = 0; j < gForms.nItems; j++) {
            Pad::PadRect& rc = gForms.aItems[j].rc;
            if (!gForms.abBlank[j] && gForms.apControls[j]->fpOnPress == pBlank->fpOnPress &&
                gForms.apControls[j]->dwPosY == pBlank->dwPosY && rc.nRight == gForms.aItems[i].rc.nLeft) {
                rc.nRight = gForms.aItems[i].rc.nRight;
                break;
            }
        }
    }
    for (int i = 0; i < gForms.nItems; i++) {
        if (gForms.abBlank[i]) {
            continue;
        }
        gForms.aItems[nKept] = gForms.aItems[i];
        gForms.aItems[nKept].nId = nKept;
        gForms.apControls[nKept] = gForms.apControls[i];
        gForms.abBlank[nKept] = false;
        nKept++;
    }
    gForms.nItems = nKept;
}

// A character is a text box of its selection frame's height, no wider than it.
void MarkSlots() {
    for (int i = 0; i < gForms.nItems; i++) {
        const D2ControlStrc* pControl = gForms.apControls[i];
        gForms.abSlot[i] = false;
        for (int j = 0; j < gForms.nFrames && pControl->neD2FormType == FORM_TextBox; j++) {
            const int nDiff = pControl->dwSizeY - gForms.apFrames[j]->dwSizeY;
            if (nDiff >= -2 && nDiff <= 2 && pControl->dwSizeX <= gForms.apFrames[j]->dwSizeX) {
                gForms.abSlot[i] = true;
            }
        }
    }
}

void ReadForms() {
    gForms.nItems = 0;
    gForms.nFrames = 0;
    gForms.pScrollbar = nullptr;
    D2gfx::D2GFX::GetScreenSize(&gForms.nWidth, &gForms.nHeight);
    if (Src::D2WinPopup::IsActiveAndVisible()) {
        AddPopup();
        return;
    }
    for (D2ControlStrc* pControl = ActiveForms(); pControl; pControl = pControl->pNext) {
        AddControl(pControl);
    }
    JoinBlankBoxes();
    MarkSlots();
}

bool HasCharList() {
    for (int i = 0; i < gForms.nItems; i++) {
        if (gForms.abSlot[i]) {
            return true;
        }
    }
    return false;
}

// The slot a shown selection frame lies on, or -1.
int SelectedSlot() {
    for (int i = 0; i < gForms.nItems; i++) {
        for (int j = 0; j < gForms.nFrames && gForms.abSlot[i]; j++) {
            const D2ControlStrc* pFrame = gForms.apFrames[j];
            if (IsUsable(pFrame) && pFrame->dwPosX == gForms.aItems[i].rc.nLeft && pFrame->dwPosY == gForms.aItems[i].rc.nBottom) {
                return i;
            }
        }
    }
    return -1;
}

ListView ReadListView() {
    ListView tView = {false, 0, 0, gForms.pScrollbar ? gForms.pScrollbar->nPosition : 0, 2166136261u};
    const int iSelected = SelectedSlot();
    if (iSelected >= 0) {
        tView.bSelected = true;
        tView.nX = gForms.aItems[iSelected].rc.nLeft;
        tView.nY = gForms.aItems[iSelected].rc.nBottom;
    }
    for (int i = 0; i < gForms.nItems; i++) {
        if (!gForms.abSlot[i]) {
            continue;
        }
        const ::D2WinTextBox* pTextBox = (const ::D2WinTextBox*)gForms.apControls[i];
        for (const D2WinTextBoxLineStrc* pLine = pTextBox->sListState.pLineHead; pLine; pLine = pLine->pNext) {
            for (const uint16_t* wszCell : pLine->apwszCells) {
                for (; wszCell && *wszCell; wszCell++) {
                    tView.nText = (tView.nText ^ *wszCell) * 16777619u;
                }
            }
        }
    }
    return tView;
}

bool SameListView(const ListView& a, const ListView& b) {
    return a.bSelected == b.bSelected && a.nX == b.nX && a.nY == b.nY && a.nScroll == b.nScroll && a.nText == b.nText;
}

void PointAt(const Pad::PadRect& rc) {
    Pad::SetPointer((float)((rc.nLeft + rc.nRight) / 2), (float)((rc.nTop + rc.nBottom) / 2));
}

// From the list to what lies that way beside it, if anything does.
void LeaveList(Pad::Direction eDirection) {
    static Pad::SnapItem aOthers[Pad::kMaxSnapItems];
    int nOthers = 0;
    for (int i = 0; i < gForms.nItems; i++) {
        if (!gForms.abSlot[i]) {
            aOthers[nOthers++] = gForms.aItems[i];
        }
    }
    float fX, fY;
    Pad::GetPointer(&fX, &fY);
    const int iSelected = SelectedSlot();
    if (iSelected >= 0) {
        const Pad::PadRect& rc = gForms.aItems[iSelected].rc;
        fX = (float)((rc.nLeft + rc.nRight) / 2);
        fY = (float)((rc.nTop + rc.nBottom) / 2);
    }
    const int iTarget = Pad::FindSnap(aOthers, nOthers, fX, fY, eDirection);
    if (iTarget >= 0) {
        PointAt(aOthers[iTarget].rc);
    }
}

Pad::Direction PressedDirection(const Pad::Intent& tIntent) {
    if (Pad::IsPressed(tIntent, Pad::kCmdMenuUp)) {
        return Pad::kDirUp;
    }
    if (Pad::IsPressed(tIntent, Pad::kCmdMenuDown)) {
        return Pad::kDirDown;
    }
    if (Pad::IsPressed(tIntent, Pad::kCmdMenuLeft)) {
        return Pad::kDirLeft;
    }
    return Pad::IsPressed(tIntent, Pad::kCmdMenuRight) ? Pad::kDirRight : Pad::kDirNone;
}

Pad::PadKey ArrowKey(Pad::Direction eDirection) {
    switch (eDirection) {
        case Pad::kDirUp:
            return Pad::kKeyUp;
        case Pad::kDirDown:
            return Pad::kKeyDown;
        case Pad::kDirLeft:
            return Pad::kKeyLeft;
        default:
            return Pad::kKeyRight;
    }
}

// In the character list the D-pad is the arrow keys and A on the selected character is Enter; beside the list it snaps.
void StepCharList(Pad::Intent* pIntent, Pad::MenuView* pView) {
    const Tap tTap = gTap;
    gTap.pFrame = nullptr;
    if (tTap.pFrame == gForms.apFrames[0] && pIntent->fMoveX == 0 && pIntent->fMoveY == 0) {
        if (SameListView(tTap.tBefore, ReadListView())) {
            LeaveList(tTap.eDirection);  // the arrow could not move the selection that way
        } else if (SelectedSlot() >= 0) {
            PointAt(gForms.aItems[SelectedSlot()].rc);
        }
    }

    float fX, fY;
    Pad::GetPointer(&fX, &fY);
    const int iUnder = Pad::SnapItemAt(gForms.aItems, gForms.nItems, fX, fY);
    const int iSelected = SelectedSlot();
    const Pad::Direction eDirection = PressedDirection(*pIntent);
    if (iUnder >= 0 && gForms.abSlot[iUnder]) {
        pView->eDpad = Pad::kDpadNone;
        pView->bSelectIsEnter = iUnder == iSelected;
        if (eDirection != Pad::kDirNone) {
            gTap = {gForms.apFrames[0], eDirection, ReadListView()};
            Pad::TapKey(ArrowKey(eDirection));
            pIntent->nPressed &= ~kClicks;  // the selection moves only with the message: a click would still take the old one
        }
    } else if (eDirection != Pad::kDirNone) {
        const int iTarget = Pad::FindSnap(gForms.aItems, gForms.nItems, fX, fY, eDirection);
        if (iTarget >= 0 && gForms.abSlot[iTarget]) {
            pView->eDpad = Pad::kDpadNone;
            PointAt(gForms.aItems[iSelected >= 0 ? iSelected : iTarget].rc);
        }
    }
}

uint64_t Mix(uint64_t nHash, uint64_t nValue) {
    return (nHash ^ nValue) * 1099511628211u;
}

uint64_t MixControl(uint64_t nHash, const D2ControlStrc* pControl) {
    const uint64_t anParts[] = {(uint64_t)(uintptr_t)pControl, pControl->neD2FormType, (uint64_t)pControl->dwPosX, (uint64_t)pControl->dwPosY,
                                (uint64_t)pControl->dwSizeX, (uint64_t)pControl->dwSizeY, (uint64_t)(uintptr_t)pControl->fpOnPress};
    for (uint64_t nPart : anParts) {
        nHash = Mix(nHash, nPart);
    }
    return nHash;
}

// Not a plain image or text: the character list moves its selection frame about. Nor whether it is shown: that changes within a screen.
bool TellsScreen(const D2ControlStrc* pControl) {
    return pControl->fpOnPress || pControl->neD2FormType == FORM_Button || pControl->neD2FormType == FORM_EditBox;
}

struct ScreenHash {
    uint64_t nForms;
    uint64_t nPopup;
};

ScreenHash HashScreen() {
    ScreenHash tHash = {Mix(14695981039346656037u, Src::D2WinMain::pFormImage != nullptr), 0};
    for (const D2ControlStrc* pControl = ActiveForms(); pControl; pControl = pControl->pNext) {
        if (pControl->neD2FormType == FORM_Popup) {
            tHash.nPopup = IsUsable(pControl) ? MixControl(tHash.nPopup, pControl) : tHash.nPopup;
        } else if (TellsScreen(pControl)) {
            tHash.nForms = MixControl(tHash.nForms, pControl);
        }
    }
    return tHash;
}

// How the screen under the pad changed since the last step.
enum Change {
    kSameScreen,  // also when a box has closed
    kNewScreen,
    kNewBox,
    kPadTakesOver,  // the mouse or a finger had the screen until now
};

// Looks for a new screen, and starts or ends the time without clicks.
Change StepScreen(const Pad::Intent& tIntent, uint64_t nNowMs, bool bAfterLoop) {
    const auto [nForms, nPopup] = HashScreen();
    const bool bModal = Src::D2WinMain::pFormImage != nullptr;
    const bool bNewForms = bAfterLoop || (gScreen.bKnown && nForms != gScreen.nForms);
    Change eChange = gScreen.bKnown ? kSameScreen : kPadTakesOver;
    if (bNewForms) {
        eChange = bModal ? kNewBox : gScreen.bModal && !bAfterLoop ? kSameScreen : kNewScreen;
    }
    if (bNewForms || (gScreen.bKnown && nPopup != gScreen.nPopup)) {
        gScreen.nHoldUntilMs = nNowMs + kNewScreenMs;
        gScreen.bOldStick = gScreen.bStick;
        gScreen.bOldDpad = gScreen.bDpad;
        gTap.pFrame = nullptr;
    }
    // After a game the first draw can take long, and a press made during it must not answer a screen nobody has seen.
    const bool bUnseen = bAfterLoop || gScreen.nDrawnByMs != 0;  // what arrives now may predate the draw, so a push ends no hold
    if (bAfterLoop) {
        gScreen.nDrawnByMs = nNowMs + kFirstDrawMs;
    } else if (gScreen.nDrawnByMs && nNowMs >= gScreen.nDrawnByMs) {
        gScreen.nDrawnByMs = 0;
        gScreen.nHoldUntilMs = nNowMs + kNewScreenMs;
    }
    gScreen.bKnown = true;
    gScreen.bModal = bModal;
    gScreen.nForms = nForms;
    gScreen.nPopup = nPopup;
    // In a modal box a slip could go from No to Yes: a push neither ends the time nor counts when it began in it.
    const bool bHeldBack = bUnseen || (bModal && nNowMs < gScreen.nHoldUntilMs);
    gScreen.bStick = tIntent.fMoveX != 0 || tIntent.fMoveY != 0;
    gScreen.bDpad = ((tIntent.nDown | tIntent.nPressed) & kDirections) != 0;
    gScreen.bOldStick = gScreen.bStick && (gScreen.bOldStick || bHeldBack);
    gScreen.bOldDpad = gScreen.bDpad && (gScreen.bOldDpad || bHeldBack);
    if (!bModal && ((gScreen.bStick && !gScreen.bOldStick) || (gScreen.bDpad && !gScreen.bOldDpad))) {
        gScreen.nHoldUntilMs = 0;
    }
    return eChange;
}

// The button the Escape key presses (InputFormEscapeKey, then the buttons' hotkeys), or nullptr.
const D2ControlStrc* EscapeButton() {
    const D2ControlStrc* pByHotkey = nullptr;
    for (const D2ControlStrc* pControl = ActiveForms(); pControl; pControl = pControl->pNext) {
        if (pControl->neD2FormType != FORM_Button || !IsUsable(pControl)) {
            continue;
        }
        if (pControl == Src::D2WinMain::gpEscapeButton) {
            return pControl;
        }
        if (!pByHotkey && ((const ::D2WinButton*)pControl)->nHotkeyVK == kVkEscape) {
            pByHotkey = pControl;
        }
    }
    return pByHotkey;
}

// A button keeps its label's text, not the string's number.
bool HasLabel(const D2ControlStrc* pButton, uint16_t nString) {
    const uint16_t* wszLabel = ((const ::D2WinButton*)pButton)->wszLabel;
    const uint16_t* wszString = D2Lang::StrTable::strtable::GetLocaleString(nString);
    int i = 0;
    while (wszLabel[i] && wszLabel[i] == wszString[i]) {
        i++;
    }
    return i > 0 && wszLabel[i] == wszString[i];
}

bool IsRefusal(const D2ControlStrc* pButton) {
    return HasLabel(pButton, kCancelString) || HasLabel(pButton, kNoString);
}

// The one button among the items, or the one that passes the test; -1 for none or several.
int OnlyButton(bool (*pfnTest)(const D2ControlStrc*)) {
    int iOnly = -1;
    for (int i = 0; i < gForms.nItems; i++) {
        if (gForms.apControls[i]->neD2FormType == FORM_Button && (!pfnTest || pfnTest(gForms.apControls[i]))) {
            if (iOnly >= 0) {
                return -1;
            }
            iOnly = i;
        }
    }
    return iOnly;
}

// The usual first choice of a screen that has one, or -1: Single Player on the main menu; on the character list the chosen character,
// else the button for a new one. Never a button that deletes.
int FirstChoice() {
    int iCreate = -1;
    for (int i = 0; i < gForms.nItems; i++) {
        if (gForms.apControls[i]->neD2FormType != FORM_Button) {
            continue;
        }
        if (HasLabel(gForms.apControls[i], kSinglePlayerString)) {
            return i;
        }
        iCreate = HasLabel(gForms.apControls[i], kCreateCharString) ? i : iCreate;
    }
    return iCreate >= 0 && SelectedSlot() >= 0 ? SelectedSlot() : iCreate;
}

// A new box's safe answer: its Escape button, or without one its only No or Cancel. An Escape button off the screen (the difficulty box's) is no item.
void PointAtSafeAnswer() {
    const D2ControlStrc* pEscape = EscapeButton();
    int iSafe = pEscape ? -1 : OnlyButton(IsRefusal);
    for (int i = 0; i < gForms.nItems && pEscape; i++) {
        if (gForms.apControls[i] == pEscape) {
            iSafe = i;
            break;
        }
    }
    if (iSafe >= 0) {
        PointAt(gForms.aItems[iSafe].rc);
    }
}

// Whether Escape on pEscape would quit the game: the main menu's Exit button.
bool EscapeQuits(const D2ControlStrc* pEscape) {
    return pEscape && HasLabel(pEscape, kExitGameString);
}

// Whether B does something here, as StepBack has it: an Escape that does not quit, or without one a box's only No or Cancel, or only button.
bool BackActs() {
    if (const D2ControlStrc* pEscape = EscapeButton()) {
        return !EscapeQuits(pEscape);
    }
    int nButtons = 0;
    int nRefusals = 0;
    for (const D2ControlStrc* pControl = Src::D2WinMain::pFormImage; pControl; pControl = pControl->pNext) {
        if (pControl->neD2FormType == FORM_Button && IsUsable(pControl)) {
            nButtons++;
            nRefusals += IsRefusal(pControl);
        }
    }
    return nButtons == 1 || nRefusals == 1;
}

// B is Escape, but it never quits the game, and in a box without a key for it it clicks the only No or Cancel, or the only button.
void StepBack(Pad::Intent* pIntent) {
    if (!(pIntent->nPressed & kBacks)) {
        return;
    }
    if (const D2ControlStrc* pEscape = EscapeButton()) {
        if (EscapeQuits(pEscape)) {
            pIntent->nPressed &= ~kBacks;
        }
        return;
    }
    if (!Src::D2WinMain::pFormImage) {
        return;
    }
    const int iRefusal = OnlyButton(IsRefusal);
    const int iButton = iRefusal >= 0 ? iRefusal : OnlyButton(nullptr);
    if (iButton >= 0) {
        const Pad::PadRect& rc = gForms.aItems[iButton].rc;
        pIntent->nPressed &= ~kBacks;
        Pad::ClickAt(Pad::kPointerLeft, (float)((rc.nLeft + rc.nRight) / 2), (float)((rc.nTop + rc.nBottom) / 2));
    }
}

// The edit box that gets the keys (InputFormKeyDown): the focused one, while it is among the controls that get input. Android's keyboard is up for it.
void StepTextEntry() {
    for (const D2ControlStrc* pControl = ActiveForms(); pControl; pControl = pControl->pNext) {
        if (pControl == (const D2ControlStrc*)Src::D2WinMain::pFormTextAndEditBox && IsUsable(pControl)) {
            const Pad::PadRect rcBox = ControlRect(pControl);
            Pad::SetTextEntry(true, &rcBox);
            return;
        }
    }
    Pad::SetTextEntry(false);
}

}  // namespace

int ListHints(Pad::Hint (&aHints)[kMaxHints]) {
    int nWidth = 0;
    int nHeight = 0;
    D2gfx::D2GFX::GetScreenSize(&nWidth, &nHeight);
    const int nY = nHeight - kHintAboveBottom;
    int nHints = 0;
    aHints[nHints++] = {Pad::kCmdMenuSelect, nWidth / 2 - kSelectHintLeft, nY, "Select"};
    if (BackActs()) {
        aHints[nHints++] = {Pad::kCmdMenuBack, nWidth / 2 + kBackHintRight, nY, "Back"};
    }
    return nHints;
}

uint64_t ScreenNumber() {
    const ScreenHash tHash = HashScreen();
    return Mix(tHash.nForms, tHash.nPopup);
}

void Frame() {
    const uint64_t nNowMs = Pad::NowMs();
    Pad::Intent tIntent;
    Pad::SetTouchScreen(ScreenNumber());
    const bool bInput = Pad::ReadIntent(Pad::kContextMenu, nNowMs, &tIntent);
    const bool bAfterLoop = gbAfterLoop;
    gbAfterLoop = false;
    // A stick still held from the game does not drive the menus. It counts again once it has rested a while: the game lets go of the pad as it
    // ends, and a held stick then reads as centred until it next reports.
    if (bAfterLoop || tIntent.fMoveX != 0 || tIntent.fMoveY != 0) {
        gnStickMovedMs = nNowMs;
    }
    gbStickWaits = gbStickWaits && nNowMs - gnStickMovedMs < kStickRestMs;
    if (gbStickWaits) {
        tIntent.fMoveX = tIntent.fMoveY = 0;
    }
    StepTextEntry();
    const bool bRemap = Pad::IsRemapScreenOpen();
    Pad::SetBackQuits(!bRemap && EscapeQuits(EscapeButton()));  // while the remapping screen is open, Escape closes that
    Pad::Hint aHints[kMaxHints];
    Pad::SetHints(aHints, bRemap ? 0 : ListHints(aHints));
    if (bRemap) {
        gTap.pFrame = nullptr;
        Pad::StepRemapScreen(tIntent, nNowMs);
        return;
    }
    Pad::MenuView tView = {"front end", Pad::kDpadSnap, false, nullptr, 0, -1};
    Change eChange = kSameScreen;
    if (tIntent.eDevice == Pad::kDevicePad) {
        eChange = StepScreen(tIntent, nNowMs, bAfterLoop);
        if (nNowMs < gScreen.nHoldUntilMs) {
            tIntent.nPressed &= ~kClicks;
        }
        if (Src::D2WinMain::pFormImage && gScreen.bOldDpad) {
            tIntent.nPressed &= ~kDirections;
        }
        if (Src::D2WinMain::pFormImage && gScreen.bOldStick) {
            tIntent.fMoveX = tIntent.fMoveY = 0;
        }
    } else {
        gScreen = {};
    }
    // This runs on every idle loop turn: at rest StepMenu sends nothing and needs no items, so the forms are not read.
    if (bInput || gTap.pFrame || eChange != kSameScreen) {
        ReadForms();
        if (eChange == kNewBox) {
            PointAtSafeAnswer();
        }
        const int iFirst = eChange == kNewScreen || eChange == kPadTakesOver ? FirstChoice() : -1;
        if (iFirst >= 0) {
            float fX, fY;
            Pad::GetPointer(&fX, &fY);
            // A pointer that the mouse or a finger left on something stays; off everything, the pad's first press only brings it back.
            if (eChange == kNewScreen) {
                PointAt(gForms.aItems[iFirst].rc);
            } else if (Pad::SnapItemAt(gForms.aItems, gForms.nItems, fX, fY) < 0) {
                PointAt(gForms.aItems[iFirst].rc);
                tIntent.nPressed &= ~(kClicks | kDirections);
            }
        }
        StepBack(&tIntent);
        tView.pItems = gForms.aItems;
        tView.nItems = gForms.nItems;
        if (HasCharList()) {
            StepCharList(&tIntent, &tView);
        } else {
            gTap.pFrame = nullptr;
        }
    }
    Pad::StepMenu(tIntent, tView, nNowMs);
}

void Leave() {
    Pad::SetHints(nullptr, 0);
    gbAfterLoop = true;
    gbStickWaits = true;
}

void OnMouseUp(uint32_t nWParam) {
    if (!(nWParam & Pad::kOwnReleaseFlag)) {
        return;
    }
    const POINT pt = Src::D2WinMain::gptMouse;
    for (D2ControlStrc* pControl = ActiveForms(); pControl; pControl = pControl->pNext) {
        ::D2WinButton* pButton = (::D2WinButton*)pControl;
        if (pControl->neD2FormType != FORM_Button || (pButton->nButtonFlags & 3)) {
            continue;
        }
        const Pad::PadRect rc = ControlRect(pControl);
        // Also without a press: a hotkey's click animation leaves the flag set on a button that stays on the screen.
        pButton->bPressedInside = pButton->bPressed && pt.x >= rc.nLeft && pt.x < rc.nRight && pt.y >= rc.nTop && pt.y < rc.nBottom;
    }
}

}  // namespace D2Win::PadForms

#endif  // !defined(_WIN32) && D2_BACKEND_POSIX
