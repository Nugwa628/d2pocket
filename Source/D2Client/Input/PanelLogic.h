// The panels' rules without the game: item grids as places to jump to, and the wait after a panel opens. Pure.
#pragma once

#include "Source/D2Headers/d2_platform.h"

#if !defined(_WIN32) && D2_BACKEND_POSIX

#include "Source/StormMac/Win32Posix/Win32PosixPad.h"

namespace D2Client::Input {

// ---- the mercenary's portrait ----

constexpr int kFirstPortraitX = 15;  // where DrawHireableIcons starts, a portrait every 56 pixels

// The portrait's area for a finger: to the edges of the screen, else half way to the next portrait, and over the space for the names below.
inline ::Win32Posix::Pad::PadRect PortraitForFinger(const ::Win32Posix::Pad::PadRect& rc) {
    return {rc.nLeft <= kFirstPortraitX ? 0 : rc.nLeft - 4, 0, rc.nRight + 5, rc.nBottom + 19};
}

// ---- item grids ----

struct GridShape {
    int nLeft, nTop;  // game pixels
    int nCellWidth, nCellHeight;
    int nCols, nRows;
};

struct GridItem {
    int nCol, nRow;  // its top left cell
    int nWidth, nHeight;
};

inline ::Win32Posix::Pad::SnapItem GridRect(const GridShape& tGrid, const GridItem& tItem) {
    const int nLeft = tGrid.nLeft + tItem.nCol * tGrid.nCellWidth, nTop = tGrid.nTop + tItem.nRow * tGrid.nCellHeight;
    return {{nLeft, nTop, nLeft + tItem.nWidth * tGrid.nCellWidth, nTop + tItem.nHeight * tGrid.nCellHeight},
            ::Win32Posix::Pad::kSnapGrid, tItem.nRow * tGrid.nCols + tItem.nCol};
}

// One snap item for each item, over all its cells, so that a step leaves it; then one for each empty cell. How many were written.
inline int ListGrid(const GridShape& tGrid, const GridItem* pItems, int nItems, ::Win32Posix::Pad::SnapItem* pOut, int nMax) {
    int nOut = 0;
    for (int i = 0; i < nItems && nOut < nMax; i++) {
        pOut[nOut++] = GridRect(tGrid, pItems[i]);
    }
    for (int nRow = 0; nRow < tGrid.nRows; nRow++) {
        for (int nCol = 0; nCol < tGrid.nCols && nOut < nMax; nCol++) {
            bool bTaken = false;
            for (int i = 0; i < nItems && !bTaken; i++) {
                bTaken = nCol >= pItems[i].nCol && nCol < pItems[i].nCol + pItems[i].nWidth && nRow >= pItems[i].nRow &&
                         nRow < pItems[i].nRow + pItems[i].nHeight;
            }
            if (!bTaken) {
                pOut[nOut++] = GridRect(tGrid, {nCol, nRow, 1, 1});
            }
        }
    }
    return nOut;
}

// Where the pointer has to be, along one axis, for an item nSize cells long to go to cell nAt (sCalcGridCellFromMouse): the first pixel of a cell's length.
inline int PlaceStart(int nAt, int nSize, int nCells, int nCell) {
    if (nSize >= nCells) {
        return (nCells - 1) * nCell / 2;  // it fits in one way only
    }
    return nAt * nCell + (nSize % 2 ? nSize / 2 * nCell : nSize * nCell / 4);
}

// The places for a held item of nWidth by nHeight cells: a rect of one cell each, side by side, with the pointer places that put it there.
inline int ListGridPlaces(const GridShape& tGrid, int nWidth, int nHeight, ::Win32Posix::Pad::SnapItem* pOut, int nMax) {
    int nOut = 0;
    for (int nRow = 0; nRow + nHeight <= tGrid.nRows; nRow++) {
        for (int nCol = 0; nCol + nWidth <= tGrid.nCols && nOut < nMax; nCol++) {
            const int nLeft = tGrid.nLeft + PlaceStart(nCol, nWidth, tGrid.nCols, tGrid.nCellWidth);
            const int nTop = tGrid.nTop + PlaceStart(nRow, nHeight, tGrid.nRows, tGrid.nCellHeight);
            pOut[nOut++] = {{nLeft, nTop, nLeft + tGrid.nCellWidth, nTop + tGrid.nCellHeight}, ::Win32Posix::Pad::kSnapGrid,
                            nRow * tGrid.nCols + nCol};
        }
    }
    return nOut;
}

// The first place where a held item of nWidth by nHeight cells lies on nothing, by rows: the nId ListGridPlaces gives it, -1 for none.
inline int FindFreePlace(const GridShape& tGrid, const GridItem* pItems, int nItems, int nWidth, int nHeight) {
    for (int nRow = 0; nRow + nHeight <= tGrid.nRows; nRow++) {
        for (int nCol = 0; nCol + nWidth <= tGrid.nCols; nCol++) {
            bool bTaken = false;
            for (int i = 0; i < nItems && !bTaken; i++) {
                bTaken = nCol < pItems[i].nCol + pItems[i].nWidth && pItems[i].nCol < nCol + nWidth && nRow < pItems[i].nRow + pItems[i].nHeight &&
                         pItems[i].nRow < nRow + nHeight;
            }
            if (!bTaken) {
                return nRow * tGrid.nCols + nCol;
            }
        }
    }
    return -1;
}

// ---- an item on its way ----

constexpr uint64_t kAnswerMs = 3000;  // the longest wait for the server's answer

struct AnswerWait {
    int nItem;  // the item that waits, -1 for none
    uint64_t nSinceMs;
};

// Whether nItem, -1 for none, still waits for the server's answer; one that got none in time counts no more.
inline bool StepAnswer(AnswerWait* pWait, int nItem, uint64_t nNowMs) {
    if (nItem != pWait->nItem) {
        *pWait = {nItem, nNowMs};
    }
    return nItem != -1 && nNowMs - pWait->nSinceMs < kAnswerMs;
}

// ---- sell or drop ----

enum SellDrop {
    kSellDropNone,
    kSellDropSell,
    kSellDropDrop,
};

// What kCmdMenuSellDrop finds: the item is the one in the hand, else the player's own one under the pointer.
struct SellDropState {
    bool bTrade;      // a vendor's goods are open and nothing else, no gambling
    bool bInventory;  // only the inventory is open, with the world beside it
    bool bFree;       // no box, text, transaction or death, no cursor that uses, repairs or identifies, no item on its way
    bool bItem;       // in the hand or in the inventory's grid
    bool bQuest;
    bool bSellable;   // the vendor takes it
};

inline SellDrop ChooseSellDrop(const SellDropState& t) {
    if (!t.bFree || !t.bItem || t.bQuest || t.bTrade == t.bInventory) {
        return kSellDropNone;
    }
    return t.bInventory ? kSellDropDrop : t.bSellable ? kSellDropSell : kSellDropNone;
}

// The server drops only what is in the hand, so an item is lifted first.
struct DropWait {
    int nItem;  // -1 for none
    bool bSent;  // the drop is asked for, and the item is still in the hand
    uint64_t nSinceMs;
};

enum DropStep {
    kDropIdle,
    kDropWaits,
    kDropNow,  // nItem is in the hand: ask for the drop
};

// One frame of a drop. nHand: the item in the hand, -1 for none. bMay: an item may still be dropped here; else what was lifted stays in the hand.
inline DropStep StepDrop(DropWait* pWait, int nHand, bool bMay, uint64_t nNowMs) {
    DropWait& t = *pWait;
    if (t.nItem == -1) {
        return kDropIdle;
    }
    const bool bOther = nHand != t.nItem && (t.bSent || nHand != -1);
    if (bOther || (!bMay && !t.bSent) || nNowMs - t.nSinceMs >= kAnswerMs) {
        t = {-1, false, 0};
        return kDropIdle;
    }
    if (t.bSent || nHand == -1) {
        return kDropWaits;
    }
    t.bSent = true;
    t.nSinceMs = nNowMs;
    return kDropNow;
}

constexpr uint64_t kClickMs = 500;  // the longest an item waits for the server after a click on it, or with it in the hand

struct ClickWait {
    int nHand;  // the item in the hand at the click, -1 for none
    uint64_t nUntilMs;
};

// Whether a click with or on an item still waits for its answer: the server may have put the item elsewhere, or used it up. The hand changes with the answer.
inline bool StepClick(ClickWait* pWait, bool bClick, int nHand, uint64_t nNowMs) {
    if (bClick) {
        *pWait = {nHand, nNowMs + kClickMs};
    } else if (nHand != pWait->nHand) {
        pWait->nUntilMs = 0;
    }
    return nNowMs < pWait->nUntilMs;
}

// ---- a gem over a socket ----

constexpr uint64_t kSocketHoldMs = 500;   // after the item came to the hand
constexpr uint64_t kSocketStickMs = 150;  // after the stick stopped

struct SocketWait {
    int nHand;  // the item in the hand, -1 for none
    uint64_t nSinceMs;
    float fX, fY;  // the pointer then
    int nInto;     // what was under it, -1 for nothing with a free socket
    bool bMoved;   // it has been on something else since
    uint64_t nStickUntilMs;
};

// Whether A may use up nHand in nInto, the item with a free socket under the pointer. Not where nHand has just come to the hand, unless the player has
// been elsewhere in between, and not on the way of the stick; the D-pad steps are deliberate.
inline bool StepSocket(SocketWait* pWait, int nHand, int nInto, float fX, float fY, bool bStick, bool bDpad, uint64_t nNowMs) {
    SocketWait& t = *pWait;
    if (nHand != t.nHand) {
        t = {nHand, nNowMs, fX, fY, nInto, false, t.nStickUntilMs};
    } else if (!t.bMoved && fX == t.fX && fY == t.fY) {
        t.nInto = nInto;
    } else if (nInto != t.nInto) {
        t.bMoved = true;
    }
    t.nStickUntilMs = bStick ? nNowMs + kSocketStickMs : bDpad ? 0 : t.nStickUntilMs;
    return nInto == -1 || (nNowMs >= t.nStickUntilMs && (t.bMoved || t.nInto == -1 || nNowMs - t.nSinceMs >= kSocketHoldMs));
}

// ---- gold amounts ----

// The amount after one more step of a held D-pad, its nStep-th from 0 on: ones, then tens, hundreds, thousands and ten thousands, always round.
inline int StepAmount(int nAmount, int nMax, bool bUp, int nStep) {
    int nUnit = 1;
    for (int i = 5; i <= nStep && nUnit < 10000; i += 9) {
        nUnit *= 10;
    }
    if (bUp) {
        return nAmount / nUnit >= nMax / nUnit ? nMax : (nAmount / nUnit + 1) * nUnit;
    }
    return nAmount <= nUnit ? 0 : (nAmount - 1) / nUnit * nUnit;
}

// ---- after a panel or box opens ----

// Windows' double-click time, as in PadForms.cpp: a second press sooner than that was meant for what was there before.
constexpr uint64_t kNewPanelMs = 500;

struct PanelGuard {
    bool bKnown;
    uint64_t nScreen;       // what was open at the last step
    uint64_t nHoldUntilMs;  // no clicks before this
    bool bStick, bDpad;     // pushed at the last step
    bool bOldStick, bOldDpad;  // since before the change, in a spending box since before clicks count
};

// Takes the clicks out of the intent for kNewPanelMs after nScreen changes, or until a new push; in a box that spends or gives up something
// (bSpends) also every push that began in that time. True when nScreen changed.
inline bool StepGuard(PanelGuard* pGuard, uint64_t nScreen, bool bSpends, uint64_t nNowMs, ::Win32Posix::Pad::Intent* pIntent) {
    namespace Pad = ::Win32Posix::Pad;
    constexpr uint64_t kDirections = Pad::CommandBit(Pad::kCmdMenuUp) | Pad::CommandBit(Pad::kCmdMenuDown) |
                                     Pad::CommandBit(Pad::kCmdMenuLeft) | Pad::CommandBit(Pad::kCmdMenuRight);
    PanelGuard& t = *pGuard;
    const bool bNew = !t.bKnown || t.nScreen != nScreen;
    if (bNew) {
        t.bKnown = true;
        t.nScreen = nScreen;
        t.nHoldUntilMs = nNowMs + kNewPanelMs;
        t.bOldStick = t.bStick;
        t.bOldDpad = t.bDpad;
    }
    const bool bHeldBack = bSpends && nNowMs < t.nHoldUntilMs;
    t.bStick = pIntent->fMoveX != 0.0f || pIntent->fMoveY != 0.0f;
    t.bDpad = ((pIntent->nDown | pIntent->nPressed) & kDirections) != 0;
    t.bOldStick = t.bStick && (t.bOldStick || bHeldBack);
    t.bOldDpad = t.bDpad && (t.bOldDpad || bHeldBack);
    if (!bSpends && ((t.bStick && !t.bOldStick) || (t.bDpad && !t.bOldDpad))) {
        t.nHoldUntilMs = 0;
    }
    if (nNowMs < t.nHoldUntilMs) {
        pIntent->nPressed &= ~(Pad::CommandBit(Pad::kCmdMenuSelect) | Pad::CommandBit(Pad::kCmdMenuUse) | Pad::CommandBit(Pad::kCmdMenuSellDrop));
        pIntent->nPressedOther = 0;
    }
    if (bSpends && t.bOldDpad) {
        pIntent->nPressed &= ~kDirections;
    }
    if (bSpends && t.bOldStick) {
        pIntent->fMoveX = 0.0f;
        pIntent->fMoveY = 0.0f;
    }
    return bNew;
}

}  // namespace D2Client::Input

#endif  // !defined(_WIN32) && D2_BACKEND_POSIX
