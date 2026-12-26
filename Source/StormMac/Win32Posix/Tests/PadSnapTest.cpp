// Tests of SnapLogic.cpp and of the panels' own rules in PanelLogic.h.
#include "Source/D2Client/Input/PanelLogic.h"
#include "Source/StormMac/Win32Posix/Win32PosixPad.h"
#include "Source/StormMac/Win32Posix/Tests/PadTest.h"

#include <limits.h>
#include <math.h>

using namespace Win32Posix::Pad;

namespace {

SnapItem MakeItem(int nLeft, int nTop, int nRight, int nBottom, SnapGroup eGroup, int nId) {
    return {{nLeft, nTop, nRight, nBottom}, eGroup, nId};
}

float CenterX(const PadRect& rc) {
    return 0.5f * (static_cast<float>(rc.nLeft) + static_cast<float>(rc.nRight));
}

float CenterY(const PadRect& rc) {
    return 0.5f * (static_cast<float>(rc.nTop) + static_cast<float>(rc.nBottom));
}

Direction Opposite(Direction eDir) {
    switch (eDir) {
        case kDirUp:
            return kDirDown;
        case kDirDown:
            return kDirUp;
        case kDirLeft:
            return kDirRight;
        case kDirRight:
            return kDirLeft;
        default:
            return kDirNone;
    }
}

// The pixel of the item nearest to its middle that is the item's own, where the pointer lands on it.
void StandOn(const SnapItem* pItems, int nItems, int nItem, float* pfX, float* pfY) {
    const PadRect& rc = pItems[nItem].rc;
    *pfX = CenterX(rc);
    *pfY = CenterY(rc);
    if (SnapItemAt(pItems, nItems, *pfX, *pfY) == nItem) {
        return;
    }
    const float fMidX = *pfX, fMidY = *pfY;
    float fBest = INFINITY;
    for (int nY = rc.nTop; nY < rc.nBottom; ++nY) {
        for (int nX = rc.nLeft; nX < rc.nRight; ++nX) {
            const float fX = static_cast<float>(nX) + 0.5f, fY = static_cast<float>(nY) + 0.5f;
            const float fFar = (fX - fMidX) * (fX - fMidX) + (fY - fMidY) * (fY - fMidY);
            if (fFar < fBest && SnapItemAt(pItems, nItems, fX, fY) == nItem) {
                fBest = fFar;
                *pfX = fX;
                *pfY = fY;
            }
        }
    }
}

int Snap(const SnapItem* pItems, int nItems, int nFrom, Direction eDirection) {
    float fX, fY;
    StandOn(pItems, nItems, nFrom, &fX, &fY);
    return FindSnap(pItems, nItems, fX, fY, eDirection);
}

void CheckAllPairsReachable(const SnapItem* pItems, int nItems) {
    static const Direction kDirs[4] = {kDirUp, kDirDown, kDirLeft, kDirRight};
    PAD_CHECK(nItems > 0 && nItems <= kMaxSnapItems);
    for (int nStart = 0; nStart < nItems; ++nStart) {
        bool abVisited[kMaxSnapItems] = {};
        int anQueue[kMaxSnapItems];
        int nHead = 0;
        int nTail = 0;
        abVisited[nStart] = true;
        anQueue[nTail++] = nStart;
        while (nHead < nTail) {
            const int nCur = anQueue[nHead++];
            float fX, fY;
            StandOn(pItems, nItems, nCur, &fX, &fY);
            PAD_CHECK(SnapItemAt(pItems, nItems, fX, fY) == nCur);
            for (int d = 0; d < (int)(sizeof(kDirs) / sizeof(kDirs[0])); ++d) {
                const int nNext = FindSnap(pItems, nItems, fX, fY, kDirs[d]);
                if (nNext >= 0 && nNext < nItems && !abVisited[nNext]) {
                    abVisited[nNext] = true;
                    anQueue[nTail++] = nNext;
                }
            }
        }
        PAD_CHECK(nTail == nItems);
    }
}

void TestInvalidAndEdgeInputs() {
    const float fNan = NAN;
    const float fInf = INFINITY;
    const SnapItem aValid[2] = {
        MakeItem(0, 0, 20, 20, kSnapButton, 0),
        MakeItem(30, 0, 50, 20, kSnapButton, 1),
    };

    PAD_CHECK(SnapItemAt(nullptr, 2, 5.0f, 5.0f) == -1);
    PAD_CHECK(SnapItemAt(aValid, 0, 5.0f, 5.0f) == -1);
    PAD_CHECK(SnapItemAt(aValid, -3, 5.0f, 5.0f) == -1);
    PAD_CHECK(SnapItemAt(aValid, 2, fNan, 5.0f) == -1);
    PAD_CHECK(SnapItemAt(aValid, 2, 5.0f, fNan) == -1);
    PAD_CHECK(SnapItemAt(aValid, 2, fInf, 5.0f) == -1);
    PAD_CHECK(SnapItemAt(aValid, 2, 5.0f, -fInf) == -1);

    PAD_CHECK(FindSnap(nullptr, 2, 5.0f, 5.0f, kDirRight) == -1);
    PAD_CHECK(FindSnap(aValid, 0, 5.0f, 5.0f, kDirRight) == -1);
    PAD_CHECK(FindSnap(aValid, -1, 5.0f, 5.0f, kDirRight) == -1);
    PAD_CHECK(FindSnap(aValid, 2, 5.0f, 5.0f, kDirNone) == -1);
    PAD_CHECK(FindSnap(aValid, 2, 5.0f, 5.0f, static_cast<Direction>(99)) == -1);
    PAD_CHECK(FindSnap(aValid, 2, fNan, 5.0f, kDirRight) == -1);
    PAD_CHECK(FindSnap(aValid, 2, 5.0f, fNan, kDirRight) == -1);
    PAD_CHECK(FindSnap(aValid, 2, fInf, 5.0f, kDirLeft) == -1);

    PAD_CHECK(FindTab(nullptr, 2, 0, 1) == -1);
    PAD_CHECK(FindTab(aValid, 0, 0, 1) == -1);
    PAD_CHECK(FindTab(aValid, -1, 0, 1) == -1);
    PAD_CHECK(FindTab(aValid, 2, 0, 0) == -1);

    const SnapItem aHalfOpen[2] = {
        MakeItem(0, 0, 10, 10, kSnapGrid, 0),
        MakeItem(10, 0, 20, 10, kSnapGrid, 1),
    };
    PAD_CHECK(SnapItemAt(aHalfOpen, 2, 0.0f, 0.0f) == 0);
    PAD_CHECK(SnapItemAt(aHalfOpen, 2, 9.999f, 9.999f) == 0);
    PAD_CHECK(SnapItemAt(aHalfOpen, 2, 10.0f, 0.0f) == 1);
    PAD_CHECK(SnapItemAt(aHalfOpen, 2, 19.999f, 9.999f) == 1);
    PAD_CHECK(SnapItemAt(aHalfOpen, 2, 20.0f, 0.0f) == -1);
    PAD_CHECK(SnapItemAt(aHalfOpen, 2, 5.0f, 10.0f) == -1);
    PAD_CHECK(SnapItemAt(aHalfOpen, 2, -0.001f, 5.0f) == -1);

    const SnapItem aOverlap[2] = {
        MakeItem(0, 0, 20, 20, kSnapButton, 10),
        MakeItem(10, 10, 30, 30, kSnapButton, 20),
    };
    PAD_CHECK(SnapItemAt(aOverlap, 2, 15.0f, 15.0f) == 0);
    PAD_CHECK(SnapItemAt(aOverlap, 2, 25.0f, 25.0f) == 1);

    const SnapItem aDegenerate[6] = {
        MakeItem(0, 0, 20, 20, kSnapButton, 0),
        MakeItem(30, 0, 30, 20, kSnapButton, 1),
        MakeItem(30, 0, 50, 0, kSnapButton, 2),
        MakeItem(50, 0, 30, 20, kSnapButton, 3),
        MakeItem(30, 20, 50, 0, kSnapButton, 4),
        MakeItem(60, 0, 80, 20, kSnapButton, 5),
    };
    PAD_CHECK(SnapItemAt(aDegenerate, 6, 30.0f, 10.0f) == -1);
    PAD_CHECK(SnapItemAt(aDegenerate, 6, 40.0f, 10.0f) == -1);
    PAD_CHECK(FindSnap(aDegenerate, 6, 10.0f, 10.0f, kDirRight) == 5);
    PAD_CHECK(FindSnap(aDegenerate, 6, 70.0f, 10.0f, kDirLeft) == 0);

    const SnapItem aLarge[3] = {
        MakeItem(INT_MIN, -100, INT_MIN + 2000, 100, kSnapButton, 0),
        MakeItem(-500, -100, 500, 100, kSnapButton, 1),
        MakeItem(INT_MAX - 2000, -100, INT_MAX, 100, kSnapButton, 2),
    };
    PAD_CHECK(SnapItemAt(aLarge, 3, static_cast<float>(INT_MIN + 1000), 0.0f) == 0);
    PAD_CHECK(SnapItemAt(aLarge, 3, 0.0f, 0.0f) == 1);
    PAD_CHECK(SnapItemAt(aLarge, 3, static_cast<float>(INT_MAX - 1000), 0.0f) == 2);
    PAD_CHECK(FindSnap(aLarge, 3, static_cast<float>(INT_MIN + 1000), 0.0f, kDirRight) == 1);
    PAD_CHECK(FindSnap(aLarge, 3, 0.0f, 0.0f, kDirRight) == 2);
    PAD_CHECK(FindSnap(aLarge, 3, 0.0f, 0.0f, kDirLeft) == 0);
    PAD_CHECK(FindSnap(aLarge, 3, static_cast<float>(INT_MAX - 1000), 0.0f, kDirLeft) == 1);
    PAD_CHECK(FindSnap(aLarge, 3, static_cast<float>(INT_MAX - 1000), 0.0f, kDirRight) == -1);
    PAD_CHECK(FindSnap(aLarge, 3, static_cast<float>(INT_MIN + 1000), 0.0f, kDirLeft) == -1);
}

void TestDirectionAndScoring() {
    const SnapItem aSingle[1] = {MakeItem(100, 100, 140, 140, kSnapButton, 0)};
    PAD_CHECK(FindSnap(aSingle, 1, 120.0f, 120.0f, kDirUp) == -1);
    PAD_CHECK(FindSnap(aSingle, 1, 120.0f, 120.0f, kDirDown) == -1);
    PAD_CHECK(FindSnap(aSingle, 1, 120.0f, 120.0f, kDirLeft) == -1);
    PAD_CHECK(FindSnap(aSingle, 1, 120.0f, 120.0f, kDirRight) == -1);

    PAD_CHECK(FindSnap(aSingle, 1, 50.0f, 120.0f, kDirRight) == 0);
    PAD_CHECK(FindSnap(aSingle, 1, 50.0f, 120.0f, kDirLeft) == -1);
    PAD_CHECK(FindSnap(aSingle, 1, 140.0f, 120.0f, kDirLeft) == 0);
    PAD_CHECK(FindSnap(aSingle, 1, 140.0f, 120.0f, kDirRight) == -1);
    PAD_CHECK(FindSnap(aSingle, 1, 120.0f, 140.0f, kDirUp) == 0);
    PAD_CHECK(FindSnap(aSingle, 1, 120.0f, 140.0f, kDirDown) == -1);

    // Cross-overlapping item straight ahead must beat a closer item off to the side.
    const SnapItem aOverlapWins[3] = {
        MakeItem(0, 100, 40, 140, kSnapButton, 0),
        MakeItem(50, 160, 90, 200, kSnapButton, 1),
        MakeItem(120, 100, 160, 140, kSnapButton, 2),
    };
    PAD_CHECK(FindSnap(aOverlapWins, 3, 20.0f, 120.0f, kDirRight) == 2);

    // Off to the side, a pixel sideways counts as three ahead: 10 + 3 * 60 against 160 + 3 * 10, moved a pixel to either side of the tie.
    for (int nMore = -1; nMore <= 1; nMore += 2) {
        const SnapItem aWeight[3] = {
            MakeItem(0, 100, 40, 140, kSnapButton, 0),
            MakeItem(50, 0, 90, 40, kSnapButton, 1),
            MakeItem(200 + nMore, 150, 240 + nMore, 190, kSnapButton, 2),
        };
        PAD_CHECK(FindSnap(aWeight, 3, 20.0f, 120.0f, kDirRight) == (nMore < 0 ? 2 : 1));
    }

    // An item to the side counts up to 1.25 times the way ahead between the middles: 100 ahead, 125 to the side, and one more.
    for (int nSide = 125; nSide <= 126; ++nSide) {
        const SnapItem aLimit[2] = {
            MakeItem(0, 0, 40, 40, kSnapButton, 0),
            MakeItem(100, 40 + nSide, 140, 80 + nSide, kSnapButton, 1),
        };
        PAD_CHECK(FindSnap(aLimit, 2, 20.0f, 20.0f, kDirRight) == (nSide == 125 ? 1 : -1));
        PAD_CHECK(FindSnap(aLimit, 2, 20.0f, 20.0f, kDirDown) == 1);
    }

    // Order independence and determinism: reversing the list yields the same item by nId.
    const SnapItem aPerm1[4] = {
        MakeItem(100, 100, 130, 130, kSnapButton, 0),
        MakeItem(160, 100, 190, 130, kSnapButton, 1),
        MakeItem(220, 100, 250, 130, kSnapButton, 2),
        MakeItem(150, 200, 180, 230, kSnapButton, 3),
    };
    const SnapItem aPerm2[4] = {aPerm1[3], aPerm1[2], aPerm1[1], aPerm1[0]};
    const int nPick1 = FindSnap(aPerm1, 4, 115.0f, 115.0f, kDirRight);
    const int nPick2 = FindSnap(aPerm2, 4, 115.0f, 115.0f, kDirRight);
    PAD_CHECK(nPick1 >= 0 && nPick2 >= 0);
    PAD_CHECK(aPerm1[nPick1].nId == aPerm2[nPick2].nId);
    PAD_CHECK(FindSnap(aPerm1, 4, 115.0f, 115.0f, kDirRight) == nPick1);

    // Exact geometric tie goes to the first item in the list.
    const SnapItem aTie[3] = {
        MakeItem(100, 100, 140, 140, kSnapButton, 0),
        MakeItem(180, 40, 220, 80, kSnapButton, 1),
        MakeItem(180, 160, 220, 200, kSnapButton, 2),
    };
    PAD_CHECK(FindSnap(aTie, 3, 120.0f, 120.0f, kDirRight) == 1);
    const SnapItem aTieSwapped[3] = {aTie[0], aTie[2], aTie[1]};
    PAD_CHECK(FindSnap(aTieSwapped, 3, 120.0f, 120.0f, kDirRight) == 1);
    PAD_CHECK(aTieSwapped[1].nId == 2);

    // Side-by-side items of different heights do not hijack perpendicular edge presses.
    const SnapItem aSideHeights[2] = {
        MakeItem(0, 100, 58, 158, kSnapBody, 0),
        MakeItem(68, 100, 97, 129, kSnapBody, 1),
    };
    PAD_CHECK(FindSnap(aSideHeights, 2, 29.0f, 129.0f, kDirUp) == -1);
    PAD_CHECK(FindSnap(aSideHeights, 2, 82.0f, 114.0f, kDirDown) == -1);
    PAD_CHECK(FindSnap(aSideHeights, 2, 29.0f, 129.0f, kDirRight) == 1);
    PAD_CHECK(FindSnap(aSideHeights, 2, 82.0f, 114.0f, kDirLeft) == 0);

    // Slightly overlapping aligned buttons still snap in both directions.
    const SnapItem aSlightlyOverlap[2] = {
        MakeItem(0, 0, 50, 30, kSnapButton, 0),
        MakeItem(45, 0, 95, 30, kSnapButton, 1),
    };
    PAD_CHECK(FindSnap(aSlightlyOverlap, 2, 10.0f, 15.0f, kDirRight) == 1);
    PAD_CHECK(FindSnap(aSlightlyOverlap, 2, 80.0f, 15.0f, kDirLeft) == 0);
}

void TestRegularGrid() {
    constexpr int kCols = 5;
    constexpr int kRows = 4;
    constexpr int kCell = 29;
    SnapItem aGrid[kCols * kRows];
    for (int r = 0; r < kRows; ++r) {
        for (int c = 0; c < kCols; ++c) {
            aGrid[r * kCols + c] =
                MakeItem(100 + c * kCell, 50 + r * kCell, 100 + (c + 1) * kCell, 50 + (r + 1) * kCell, kSnapGrid,
                         r * kCols + c);
        }
    }

    const float afOffX[5] = {0.5f, 0.05f, 0.95f, 0.05f, 0.95f};
    const float afOffY[5] = {0.5f, 0.05f, 0.05f, 0.95f, 0.95f};
    static const Direction kDirs[4] = {kDirUp, kDirDown, kDirLeft, kDirRight};
    static const int kDr[4] = {-1, 1, 0, 0};
    static const int kDc[4] = {0, 0, -1, 1};

    for (int r = 0; r < kRows; ++r) {
        for (int c = 0; c < kCols; ++c) {
            const int nIdx = r * kCols + c;
            const PadRect& rc = aGrid[nIdx].rc;
            for (int o = 0; o < (int)(sizeof(afOffX) / sizeof(afOffX[0])); ++o) {
                const float fX = static_cast<float>(rc.nLeft) + afOffX[o] * static_cast<float>(kCell);
                const float fY = static_cast<float>(rc.nTop) + afOffY[o] * static_cast<float>(kCell);
                for (int d = 0; d < (int)(sizeof(kDr) / sizeof(kDr[0])); ++d) {
                    const int nNr = r + kDr[d];
                    const int nNc = c + kDc[d];
                    const int nWant = (nNr >= 0 && nNr < kRows && nNc >= 0 && nNc < kCols) ? (nNr * kCols + nNc) : -1;
                    const int nGot = FindSnap(aGrid, kCols * kRows, fX, fY, kDirs[d]);
                    PAD_CHECK(nGot == nWant);
                    if (nGot >= 0) {
                        const int nBack = FindSnap(aGrid, kCols * kRows, CenterX(aGrid[nGot].rc), CenterY(aGrid[nGot].rc),
                                                   Opposite(kDirs[d]));
                        PAD_CHECK(nBack == nIdx);
                    }
                }
            }
        }
    }
    CheckAllPairsReachable(aGrid, kCols * kRows);
}

void TestFindTab() {
    const SnapItem aNoTabs[2] = {
        MakeItem(0, 0, 40, 20, kSnapButton, 0),
        MakeItem(50, 0, 90, 20, kSnapGrid, 1),
    };
    PAD_CHECK(FindTab(aNoTabs, 2, 0, 1) == -1);
    PAD_CHECK(FindTab(aNoTabs, 2, 0, -1) == -1);

    const SnapItem aOneTab[2] = {
        MakeItem(0, 0, 40, 20, kSnapButton, 0),
        MakeItem(50, 0, 90, 20, kSnapTab, 4),
    };
    PAD_CHECK(FindTab(aOneTab, 2, 4, 1) == 1);
    PAD_CHECK(FindTab(aOneTab, 2, 4, -1) == 1);
    PAD_CHECK(FindTab(aOneTab, 2, 0, 1) == 1);
    PAD_CHECK(FindTab(aOneTab, 2, 99, -1) == 1);

    // Unordered by list position, interleaved with other groups and an invalid tab rect.
    const SnapItem aMixed[7] = {
        MakeItem(0, 0, 40, 20, kSnapButton, 15),
        MakeItem(100, 0, 140, 20, kSnapTab, 30),
        MakeItem(150, 0, 150, 20, kSnapTab, 25),
        MakeItem(0, 0, 40, 20, kSnapTab, 10),
        MakeItem(200, 0, 240, 20, kSnapRow, 5),
        MakeItem(50, 0, 90, 20, kSnapTab, 20),
        MakeItem(250, 0, 240, 20, kSnapTab, 12),
    };
    PAD_CHECK(FindTab(aMixed, 7, 10, 1) == 5);
    PAD_CHECK(FindTab(aMixed, 7, 20, 1) == 1);
    PAD_CHECK(FindTab(aMixed, 7, 30, 1) == 3);
    PAD_CHECK(FindTab(aMixed, 7, 10, -1) == 1);
    PAD_CHECK(FindTab(aMixed, 7, 30, -1) == 5);
    PAD_CHECK(FindTab(aMixed, 7, 20, -1) == 3);

    // nCurrent not in the list picks the next existing nId in nStep's direction, wrapping.
    PAD_CHECK(FindTab(aMixed, 7, 15, 1) == 5);
    PAD_CHECK(FindTab(aMixed, 7, 15, -1) == 3);
    PAD_CHECK(FindTab(aMixed, 7, 5, 1) == 3);
    PAD_CHECK(FindTab(aMixed, 7, 5, -1) == 1);
    PAD_CHECK(FindTab(aMixed, 7, 50, 1) == 3);
    PAD_CHECK(FindTab(aMixed, 7, 50, -1) == 1);

    const SnapItem aDupAndExtreme[3] = {
        MakeItem(0, 0, 20, 20, kSnapTab, INT_MIN),
        MakeItem(30, 0, 50, 20, kSnapTab, INT_MAX),
        MakeItem(60, 0, 80, 20, kSnapTab, INT_MIN),
    };
    PAD_CHECK(FindTab(aDupAndExtreme, 3, INT_MIN, 1) == 1);
    PAD_CHECK(FindTab(aDupAndExtreme, 3, INT_MAX, 1) == 0);
    PAD_CHECK(FindTab(aDupAndExtreme, 3, INT_MIN, -1) == 1);
    PAD_CHECK(FindTab(aDupAndExtreme, 3, INT_MAX, -1) == 0);
}

void TestLayoutInventoryEquipmentStash() {
    SnapItem aItems[kMaxSnapItems];
    int nCount = 0;
    constexpr int kCell = 29;

    // 10x4 inventory grid on the right.
    const int nInvBase = nCount;
    for (int r = 0; r < 4; ++r) {
        for (int c = 0; c < 10; ++c) {
            const int nX = 419 + c * kCell;
            const int nY = 315 + r * kCell;
            aItems[nCount++] = MakeItem(nX, nY, nX + kCell, nY + kCell, kSnapGrid, r * 10 + c);
        }
    }

    // Ten equipment slots of varied sizes above the inventory.
    const int nHelm = nCount;
    aItems[nCount++] = MakeItem(534, 75, 592, 133, kSnapBody, 1);
    const int nAmulet = nCount;
    aItems[nCount++] = MakeItem(604, 104, 633, 133, kSnapBody, 2);
    const int nArmor = nCount;
    aItems[nCount++] = MakeItem(534, 145, 592, 231, kSnapBody, 3);
    const int nWeapon = nCount;
    aItems[nCount++] = MakeItem(419, 115, 477, 231, kSnapBody, 4);
    const int nShield = nCount;
    aItems[nCount++] = MakeItem(651, 115, 709, 231, kSnapBody, 5);
    const int nRingL = nCount;
    aItems[nCount++] = MakeItem(489, 243, 518, 272, kSnapBody, 6);
    const int nRingR = nCount;
    aItems[nCount++] = MakeItem(604, 243, 633, 272, kSnapBody, 7);
    const int nBelt = nCount;
    aItems[nCount++] = MakeItem(534, 243, 592, 272, kSnapBody, 8);
    const int nBoots = nCount;
    aItems[nCount++] = MakeItem(651, 243, 709, 301, kSnapBody, 9);
    const int nGloves = nCount;
    aItems[nCount++] = MakeItem(419, 243, 477, 301, kSnapBody, 10);

    // 6x8 stash grid on the left.
    const int nStashBase = nCount;
    for (int r = 0; r < 8; ++r) {
        for (int c = 0; c < 6; ++c) {
            const int nX = 154 + c * kCell;
            const int nY = 143 + r * kCell;
            aItems[nCount++] = MakeItem(nX, nY, nX + kCell, nY + kCell, kSnapGrid, 100 + r * 6 + c);
        }
    }

    PAD_CHECK(FindSnap(aItems, nCount, CenterX(aItems[nWeapon].rc), CenterY(aItems[nWeapon].rc), kDirRight) == nArmor);
    PAD_CHECK(FindSnap(aItems, nCount, CenterX(aItems[nHelm].rc), CenterY(aItems[nHelm].rc), kDirRight) == nAmulet);
    PAD_CHECK(FindSnap(aItems, nCount, CenterX(aItems[nHelm].rc), CenterY(aItems[nHelm].rc), kDirDown) == nArmor);
    PAD_CHECK(FindSnap(aItems, nCount, CenterX(aItems[nArmor].rc), CenterY(aItems[nArmor].rc), kDirDown) == nBelt);
    PAD_CHECK(FindSnap(aItems, nCount, CenterX(aItems[nArmor].rc), CenterY(aItems[nArmor].rc), kDirLeft) == nWeapon);
    PAD_CHECK(FindSnap(aItems, nCount, CenterX(aItems[nArmor].rc), CenterY(aItems[nArmor].rc), kDirRight) == nShield);
    PAD_CHECK(FindSnap(aItems, nCount, CenterX(aItems[nRingL].rc), CenterY(aItems[nRingL].rc), kDirLeft) == nGloves);
    PAD_CHECK(FindSnap(aItems, nCount, CenterX(aItems[nRingR].rc), CenterY(aItems[nRingR].rc), kDirRight) == nBoots);
    PAD_CHECK(FindSnap(aItems, nCount, CenterX(aItems[nInvBase].rc), CenterY(aItems[nInvBase].rc), kDirUp) == nGloves);
    PAD_CHECK(FindSnap(aItems, nCount, CenterX(aItems[nInvBase].rc), CenterY(aItems[nInvBase].rc), kDirLeft) ==
              nStashBase + 6 * 6 + 5);
    PAD_CHECK(FindSnap(aItems, nCount, CenterX(aItems[nShield].rc), CenterY(aItems[nShield].rc), kDirLeft) == nAmulet);
    PAD_CHECK(FindSnap(aItems, nCount, CenterX(aItems[nAmulet].rc), CenterY(aItems[nAmulet].rc), kDirLeft) == nHelm);
    PAD_CHECK(FindSnap(aItems, nCount, CenterX(aItems[nAmulet].rc), CenterY(aItems[nAmulet].rc), kDirRight) == nShield);

    CheckAllPairsReachable(aItems, nCount);
}

void TestLayoutBelt() {
    SnapItem aBelt[16];
    constexpr int kCell = 29;
    for (int r = 0; r < 4; ++r) {
        for (int c = 0; c < 4; ++c) {
            const int nX = 422 + c * kCell;
            const int nY = 556 - r * kCell;
            aBelt[r * 4 + c] = MakeItem(nX, nY, nX + kCell, nY + kCell, kSnapBelt, r * 4 + c);
        }
    }

    for (int r = 0; r < 4; ++r) {
        for (int c = 0; c < 4; ++c) {
            const int nIdx = r * 4 + c;
            const float fX = CenterX(aBelt[nIdx].rc);
            const float fY = CenterY(aBelt[nIdx].rc);
            const int nUp = FindSnap(aBelt, 16, fX, fY, kDirUp);
            const int nDown = FindSnap(aBelt, 16, fX, fY, kDirDown);
            const int nLeft = FindSnap(aBelt, 16, fX, fY, kDirLeft);
            const int nRight = FindSnap(aBelt, 16, fX, fY, kDirRight);
            PAD_CHECK(nUp == (r < 3 ? (r + 1) * 4 + c : -1));
            PAD_CHECK(nDown == (r > 0 ? (r - 1) * 4 + c : -1));
            PAD_CHECK(nLeft == (c > 0 ? r * 4 + (c - 1) : -1));
            PAD_CHECK(nRight == (c < 3 ? r * 4 + (c + 1) : -1));
        }
    }
    CheckAllPairsReachable(aBelt, 16);
}

void TestLayoutSkillTree() {
    static const int kCoords[][2] = {
        {1, 0}, {2, 0},
        {0, 1},
        {0, 2}, {1, 2},
        {0, 3}, {2, 3},
        {1, 4},
        {1, 5}, {2, 5},
    };
    constexpr int kCount = static_cast<int>(sizeof(kCoords) / sizeof(kCoords[0]));
    SnapItem aSkills[kCount];
    for (int i = 0; i < kCount; ++i) {
        const int nX = 430 + kCoords[i][0] * 68;
        const int nY = 90 + kCoords[i][1] * 68;
        aSkills[i] = MakeItem(nX, nY, nX + 48, nY + 48, kSnapSkill, 100 + i);
    }

    // Pressing down from (1,0) jumps across the hole at (1,1) to (1,2), not sideways to (0,1).
    PAD_CHECK(FindSnap(aSkills, kCount, CenterX(aSkills[0].rc), CenterY(aSkills[0].rc), kDirDown) == 4);
    // Pressing down from (2,0) jumps across holes at (2,1) and (2,2) to (2,3).
    PAD_CHECK(FindSnap(aSkills, kCount, CenterX(aSkills[1].rc), CenterY(aSkills[1].rc), kDirDown) == 6);
    CheckAllPairsReachable(aSkills, kCount);
}

// Items inside or across one another: a press towards one from where the pointer is goes there, ahead of what lies beyond.
void TestOverlapping() {
    const SnapItem aInner[4] = {
        MakeItem(140, 140, 160, 160, kSnapButton, 0),
        MakeItem(240, 230, 260, 250, kSnapButton, 1),
        MakeItem(100, 100, 300, 300, kSnapButton, 2),
        MakeItem(320, 100, 420, 300, kSnapButton, 3),
    };
    PAD_CHECK(FindSnap(aInner, 4, 200.0f, 200.0f, kDirRight) == 1);
    PAD_CHECK(FindSnap(aInner, 4, 200.0f, 200.0f, kDirUp) == 0);
    PAD_CHECK(FindSnap(aInner, 4, 200.0f, 150.0f, kDirLeft) == 0);
    PAD_CHECK(FindSnap(aInner, 4, 270.0f, 200.0f, kDirRight) == 3);
    PAD_CHECK(FindSnap(aInner, 4, 250.0f, 240.0f, kDirRight) == 3);
    PAD_CHECK(FindSnap(aInner, 4, 250.0f, 240.0f, kDirDown) == 2);
    CheckAllPairsReachable(aInner, 4);

    // From any point of the outer item some direction leads to the one inside.
    const SnapItem aOne[2] = {aInner[0], aInner[2]};
    for (int nY = 100; nY < 300; nY += 3) {
        for (int nX = 100; nX < 300; nX += 3) {
            const float fX = static_cast<float>(nX), fY = static_cast<float>(nY);
            if (SnapItemAt(aOne, 2, fX, fY) == 1) {
                PAD_CHECK(FindSnap(aOne, 2, fX, fY, kDirUp) == 0 || FindSnap(aOne, 2, fX, fY, kDirDown) == 0 ||
                          FindSnap(aOne, 2, fX, fY, kDirLeft) == 0 || FindSnap(aOne, 2, fX, fY, kDirRight) == 0);
            }
        }
    }

    const SnapItem aCross[2] = {MakeItem(0, 40, 100, 60, kSnapButton, 0), MakeItem(40, 0, 60, 100, kSnapButton, 1)};
    CheckAllPairsReachable(aCross, 2);
}

template <int N>
void CheckLayout(const SnapItem (&aItems)[N]) {
    CheckAllPairsReachable(aItems, N);
}

// The front end's lists below are the game's own, from its form tables, in the order PadForms.cpp makes them.
void TestLayoutTitleMenu() {
    enum { kBattleNet, kGateway, kOther, kSingle, kCredits, kMovies, kExit };
    const SnapItem aMenu[] = {
        MakeItem(264, 366, 536, 391, kSnapButton, 0), MakeItem(264, 331, 536, 366, kSnapButton, 0),
        MakeItem(264, 398, 536, 433, kSnapButton, 0), MakeItem(264, 289, 536, 324, kSnapButton, 0),
        MakeItem(264, 503, 399, 528, kSnapButton, 0), MakeItem(402, 503, 537, 528, kSnapButton, 0),
        MakeItem(264, 533, 536, 568, kSnapButton, 0),
    };
    constexpr int kCount = static_cast<int>(sizeof(aMenu) / sizeof(aMenu[0]));
    PAD_CHECK(Snap(aMenu, kCount, kSingle, kDirDown) == kGateway);
    PAD_CHECK(Snap(aMenu, kCount, kGateway, kDirDown) == kBattleNet);
    PAD_CHECK(Snap(aMenu, kCount, kBattleNet, kDirDown) == kOther);
    PAD_CHECK(Snap(aMenu, kCount, kOther, kDirDown) == kMovies || Snap(aMenu, kCount, kOther, kDirDown) == kCredits);
    PAD_CHECK(Snap(aMenu, kCount, kCredits, kDirRight) == kMovies);
    PAD_CHECK(Snap(aMenu, kCount, kMovies, kDirLeft) == kCredits);
    PAD_CHECK(Snap(aMenu, kCount, kCredits, kDirDown) == kExit);
    PAD_CHECK(Snap(aMenu, kCount, kExit, kDirDown) == -1);
    PAD_CHECK(Snap(aMenu, kCount, kSingle, kDirUp) == -1);
    CheckLayout(aMenu);
}

void TestLayoutBoxes() {
    const SnapItem aDelete[] = {MakeItem(281, 305, 377, 337, kSnapButton, 0), MakeItem(421, 305, 517, 337, kSnapButton, 0)};
    PAD_CHECK(Snap(aDelete, 2, 0, kDirRight) == 1 && Snap(aDelete, 2, 1, kDirLeft) == 0);
    CheckLayout(aDelete);

    const SnapItem aDifficulty[] = {MakeItem(264, 262, 536, 297, kSnapButton, 0), MakeItem(264, 305, 536, 340, kSnapButton, 0),
                                    MakeItem(264, 348, 536, 383, kSnapButton, 0)};
    PAD_CHECK(Snap(aDifficulty, 3, 0, kDirDown) == 1 && Snap(aDifficulty, 3, 1, kDirDown) == 2);
    CheckLayout(aDifficulty);

    // The other multiplayer menu, whose Cancel is far to the lower left.
    const SnapItem aTcpIp[] = {MakeItem(265, 171, 537, 206, kSnapButton, 0), MakeItem(265, 229, 537, 264, kSnapButton, 0),
                               MakeItem(39, 536, 167, 571, kSnapButton, 0)};
    CheckLayout(aTcpIp);
}

void TestLayoutCharacterSelect() {
    enum { kOk, kExit, kNew, kDelete, kFirst };
    SnapItem aItems[14] = {
        MakeItem(627, 537, 755, 572, kSnapButton, 0),
        MakeItem(33, 537, 161, 572, kSnapButton, 0),
        MakeItem(33, 468, 201, 528, kSnapButton, 0),
        MakeItem(433, 468, 601, 528, kSnapButton, 0),
    };
    static const int kCharacters[] = {1, 3, 8};
    for (int nCharacters : kCharacters) {
        for (int i = 0; i < nCharacters; ++i) {
            const int nX = i % 2 ? 309 : 37, nY = 86 + i / 2 * 93;
            aItems[kFirst + i] = MakeItem(nX, nY, nX + 272, nY + 92, kSnapRow, 1);
        }
        CheckAllPairsReachable(aItems, kFirst + nCharacters);
        PAD_CHECK(Snap(aItems, kFirst + nCharacters, kFirst, kDirUp) == -1);
    }
    for (int nRow = 0; nRow < 3; ++nRow) {
        const int nAt = kFirst + nRow * 2;
        PAD_CHECK(Snap(aItems, 12, nAt, kDirRight) == nAt + 1 && Snap(aItems, 12, nAt + 1, kDirLeft) == nAt);
        PAD_CHECK(Snap(aItems, 12, nAt, kDirDown) == nAt + 2 && Snap(aItems, 12, nAt + 2, kDirUp) == nAt);
    }
    PAD_CHECK(Snap(aItems, 12, kFirst + 6, kDirDown) == kNew && Snap(aItems, 12, kFirst + 7, kDirDown) == kDelete);
    PAD_CHECK(Snap(aItems, 12, kDelete, kDirDown) == kOk && Snap(aItems, 12, kOk, kDirUp) == kDelete);

    // With the scroll bar its arrows come before the characters.
    for (int i = 13; i >= kFirst + 2; --i) {
        aItems[i] = aItems[i - 2];
    }
    const int kUpArrow = kFirst, kDownArrow = kFirst + 1, kTopLeft = kFirst + 2;
    aItems[kUpArrow] = MakeItem(585, 94, 595, 105, kSnapButton, 0);
    aItems[kDownArrow] = MakeItem(585, 448, 595, 457, kSnapButton, 0);
    CheckAllPairsReachable(aItems, 14);
    PAD_CHECK(Snap(aItems, 14, kTopLeft + 1, kDirRight) == kUpArrow);
    PAD_CHECK(Snap(aItems, 14, kTopLeft + 7, kDirRight) == kDownArrow);
    PAD_CHECK(Snap(aItems, 14, kUpArrow, kDirDown) == kDownArrow);
    // Up from anywhere on the character at the top left stays there: the arrow is far to the side.
    for (int nY = 86; nY < 178; ++nY) {
        PAD_CHECK(FindSnap(aItems, 14, 173.0f, static_cast<float>(nY), kDirUp) == -1);
    }
    // Nor does the arrow take a press from the gap between two characters, or from beside the list.
    PAD_CHECK(FindSnap(aItems, 14, 173.0f, 178.5f, kDirUp) == kTopLeft);
    PAD_CHECK(FindSnap(aItems, 14, 20.0f, 132.0f, kDirUp) == -1);
    CheckAllPairsReachable(aItems, 13);
}

void TestLayoutCreation() {
    enum { kExit, kName, kExpansion, kHardcore, kOk, kBarbarian, kSorceress, kPaladin, kNecromancer, kAmazon, kDruid, kAssassin };
    SnapItem aItems[] = {
        MakeItem(33, 537, 161, 572, kSnapButton, 0),  MakeItem(318, 494, 475, 510, kSnapOther, 0),
        MakeItem(319, 524, 334, 540, kSnapButton, 0), MakeItem(319, 544, 334, 560, kSnapButton, 0),
        MakeItem(627, 537, 755, 572, kSnapButton, 0), MakeItem(361, 198, 447, 381, kSnapOther, 0),
        MakeItem(565, 240, 654, 406, kSnapOther, 0),  MakeItem(486, 212, 568, 391, kSnapOther, 0),
        MakeItem(270, 213, 328, 396, kSnapOther, 0),  MakeItem(176, 229, 227, 418, kSnapOther, 0),
        MakeItem(25, 219, 143, 417, kSnapOther, 0),   MakeItem(680, 219, 767, 418, kSnapOther, 0),
    };
    constexpr int kCount = static_cast<int>(sizeof(aItems) / sizeof(aItems[0]));
    // As it stands, then with the figures that grow when chosen: the Necromancer's covers part of the Barbarian's.
    const PadRect rcNecromancer = aItems[kNecromancer].rc;
    for (int nChosen = 0; nChosen < 3; ++nChosen) {
        aItems[kNecromancer].rc = nChosen == 1 ? PadRect{250, 202, 379, 435} : rcNecromancer;
        aItems[kBarbarian].rc = nChosen == 2 ? PadRect{350, 196, 445, 397} : PadRect{361, 198, 447, 381};
        static const int kRow[] = {kDruid, kAmazon, kNecromancer, kBarbarian, kPaladin, kSorceress, kAssassin};
        for (int i = 0; i + 1 < 7; ++i) {
            PAD_CHECK(Snap(aItems, kCount, kRow[i], kDirRight) == kRow[i + 1]);
            PAD_CHECK(Snap(aItems, kCount, kRow[i + 1], kDirLeft) == kRow[i]);
        }
        PAD_CHECK(Snap(aItems, kCount, kBarbarian, kDirDown) == kName);
        PAD_CHECK(Snap(aItems, kCount, kPaladin, kDirDown) == kName);
        PAD_CHECK(Snap(aItems, kCount, kAssassin, kDirDown) == kOk);
        PAD_CHECK(Snap(aItems, kCount, kName, kDirDown) == kExpansion);
        CheckAllPairsReachable(aItems, kCount);

        // Before a class is chosen there is only Exit; then the name and its boxes; OK comes with the first letter.
        SnapItem aFirst[8] = {aItems[kExit]}, aNamed[11];
        for (int i = 0; i < 7; ++i) {
            aFirst[1 + i] = aItems[kBarbarian + i];
        }
        for (int i = 0; i < 11; ++i) {
            aNamed[i] = aItems[i < kOk ? i : i + 1];
        }
        CheckLayout(aFirst);
        CheckLayout(aNamed);
        PAD_CHECK(Snap(aNamed, 11, 10, kDirDown) == kName);
        PAD_CHECK(Snap(aFirst, 8, 3, kDirDown) == -1);
    }
}

using D2Client::Input::AnswerWait;
using D2Client::Input::FindFreePlace;
using D2Client::Input::ChooseSellDrop;
using D2Client::Input::ClickWait;
using D2Client::Input::DropWait;
using D2Client::Input::kClickMs;
using D2Client::Input::StepClick;
using D2Client::Input::GridItem;
using D2Client::Input::GridShape;
using D2Client::Input::kAnswerMs;
using D2Client::Input::kDropIdle;
using D2Client::Input::kDropNow;
using D2Client::Input::kDropWaits;
using D2Client::Input::kNewPanelMs;
using D2Client::Input::kSellDropDrop;
using D2Client::Input::kSellDropNone;
using D2Client::Input::kSellDropSell;
using D2Client::Input::ListGrid;
using D2Client::Input::ListGridPlaces;
using D2Client::Input::PanelGuard;
using D2Client::Input::kSocketHoldMs;
using D2Client::Input::kSocketStickMs;
using D2Client::Input::SellDropState;
using D2Client::Input::SocketWait;
using D2Client::Input::StepAmount;
using D2Client::Input::StepAnswer;
using D2Client::Input::StepDrop;
using D2Client::Input::StepGuard;
using D2Client::Input::StepSocket;

// The expansion's stash grid at 800x600, near enough.
constexpr GridShape kStash = {150, 140, 29, 29, 6, 8};

// The cell the game gives an item when the pointer is at nAt from the grid's edge (sCalcGridCellFromMouse); the item's picture is a pixel less a cell.
int GameCell(int nAt, int nSize, int nCells) {
    int nCell = nAt / 29;
    if (nSize % 2 == 0) {
        nCell = (nSize * 28 / 4 + nAt) / 29;
    }
    if (nSize == nCells) {
        nCell = nCells >> 1;
    }
    if (nSize > 1) {
        nCell = nCell - (nSize >> 1) > 0 ? nCell - (nSize >> 1) : 0;
    }
    return nCell;
}

void TestGridItems() {
    const GridItem aItems[] = {{0, 0, 2, 4}, {2, 0, 1, 1}, {4, 5, 2, 3}};
    SnapItem aOut[64];
    const int nOut = ListGrid(kStash, aItems, 3, aOut, 64);
    PAD_CHECK(nOut == 3 + 48 - 8 - 1 - 6);
    PAD_CHECK(aOut[0].nId == 0 && aOut[0].rc.nRight - aOut[0].rc.nLeft == 58 && aOut[0].rc.nBottom - aOut[0].rc.nTop == 116);
    PAD_CHECK(aOut[2].nId == 5 * 6 + 4 && aOut[2].rc.nRight == 150 + 6 * 29 && aOut[2].rc.nBottom == 140 + 8 * 29);
    // Every pixel of the grid belongs to exactly one place.
    for (int nY = 140; nY < 140 + 8 * 29; nY += 7) {
        for (int nX = 150; nX < 150 + 6 * 29; nX += 7) {
            int nHolding = 0;
            for (int i = 0; i < nOut; i++) {
                nHolding += SnapItemAt(aOut + i, 1, static_cast<float>(nX), static_cast<float>(nY)) == 0;
            }
            PAD_CHECK(nHolding == 1);
        }
    }
    // A step leaves a large item, whichever cell the pointer is on.
    for (float fY = 141.0f; fY < 140 + 4 * 29; fY += 28.0f) {
        const int iRight = FindSnap(aOut, nOut, 155.0f, fY, kDirRight);
        PAD_CHECK(iRight > 0 && aOut[iRight].rc.nLeft == 150 + 2 * 29);
        const int iDown = FindSnap(aOut, nOut, 155.0f, fY, kDirDown);
        PAD_CHECK(iDown > 0 && aOut[iDown].rc.nTop == 140 + 4 * 29);
    }
    CheckAllPairsReachable(aOut, nOut);
    PAD_CHECK(ListGrid(kStash, aItems, 3, aOut, 2) == 2);
    PAD_CHECK(ListGrid(kStash, aItems, 3, aOut, 10) == 10);
    PAD_CHECK(ListGrid(kStash, nullptr, 0, aOut, 64) == 48);
}

void TestGridPlaces() {
    SnapItem aOut[64];
    for (int nWidth = 1; nWidth <= 2; nWidth++) {
        for (int nHeight = 1; nHeight <= 4; nHeight++) {
            for (int nRows = 4; nRows <= 8; nRows += 4) {
                const GridShape tGrid = {150, 140, 29, 29, 6, nRows};
                const int nOut = ListGridPlaces(tGrid, nWidth, nHeight, aOut, 64);
                PAD_CHECK(nOut == (6 - nWidth + 1) * (nRows - nHeight + 1));
                for (int i = 0; i < nOut; i++) {
                    const float fX = CenterX(aOut[i].rc), fY = CenterY(aOut[i].rc);
                    PAD_CHECK(SnapItemAt(aOut, nOut, fX, fY) == i);
                    // The game puts it where the place says.
                    PAD_CHECK(GameCell(static_cast<int>(fX) - 150, nWidth, 6) == aOut[i].nId % 6);
                    PAD_CHECK(GameCell(static_cast<int>(fY) - 140, nHeight, nRows) == aOut[i].nId / 6);
                }
                CheckAllPairsReachable(aOut, nOut);
            }
        }
    }
    PAD_CHECK(ListGridPlaces(kStash, 7, 1, aOut, 64) == 0);
    PAD_CHECK(ListGridPlaces(kStash, 1, 1, aOut, 5) == 5);
}

Intent Pushing(uint64_t nPressed, float fMoveX = 0.0f, uint64_t nDown = 0) {
    Intent t = {};
    t.nPressed = nPressed;
    t.nDown = nDown;
    t.fMoveX = fMoveX;
    return t;
}

bool Clicks(PanelGuard* pGuard, uint64_t nScreen, bool bSpends, uint64_t nNowMs) {
    Intent t = Pushing(CommandBit(kCmdMenuSelect) | CommandBit(kCmdMenuUse) | CommandBit(kCmdMenuSellDrop) | CommandBit(kCmdMenuBack));
    StepGuard(pGuard, nScreen, bSpends, nNowMs, &t);
    PAD_CHECK(IsPressed(t, kCmdMenuBack));  // B always works
    PAD_CHECK(IsPressed(t, kCmdMenuSelect) == IsPressed(t, kCmdMenuUse));
    PAD_CHECK(IsPressed(t, kCmdMenuSelect) == IsPressed(t, kCmdMenuSellDrop));
    return IsPressed(t, kCmdMenuSelect);
}

void TestFreePlace() {
    const GridShape tGrid = {0, 0, 29, 29, 4, 3};
    PAD_CHECK(FindFreePlace(tGrid, nullptr, 0, 2, 2) == 0);  // an empty grid takes an item in its first cell
    const GridItem aItems[] = {{0, 0, 1, 1}, {2, 0, 2, 2}};
    PAD_CHECK(FindFreePlace(tGrid, aItems, 2, 1, 1) == 1);  // beside the first item
    PAD_CHECK(FindFreePlace(tGrid, aItems, 2, 2, 2) == 4);  // a large item goes a row lower, not over the small one
    PAD_CHECK(FindFreePlace(tGrid, aItems, 2, 1, 3) == 1);  // a tall item takes the free column
    PAD_CHECK(FindFreePlace(tGrid, aItems, 2, 3, 2) == -1);  // what fits only over an item has no place
    PAD_CHECK(FindFreePlace(tGrid, nullptr, 0, 5, 1) == -1);  // what is wider than the grid has none either
}

void TestAnswerWait() {
    AnswerWait tWait = {-1, 0};
    PAD_CHECK(!StepAnswer(&tWait, -1, 1000));  // nothing was sent for
    PAD_CHECK(StepAnswer(&tWait, 7, 1000) && StepAnswer(&tWait, 7, 1000 + kAnswerMs - 1));  // it waits for the answer
    PAD_CHECK(!StepAnswer(&tWait, 7, 1000 + kAnswerMs));  // but no longer than that
    PAD_CHECK(StepAnswer(&tWait, 8, 5000));  // another item waits anew
    PAD_CHECK(!StepAnswer(&tWait, -1, 5010));  // the answer ends it at once
}

void TestStepSocket() {
    // A swap leaves gem 7 in the hand over cap 3: nothing goes in for half a second, then A does it.
    SocketWait t = {-1};
    PAD_CHECK(StepSocket(&t, 3, -1, 10, 10, false, false, 1000));
    PAD_CHECK(!StepSocket(&t, 7, 3, 10, 10, false, false, 2000));
    PAD_CHECK(!StepSocket(&t, 7, 3, 10, 10, false, false, 2000 + kSocketHoldMs - 1));
    PAD_CHECK(StepSocket(&t, 7, 3, 10, 10, false, false, 2000 + kSocketHoldMs));
    // The cap that lands under the pointer a step later is no move; another cell of the same cap is none either, but away and back is one.
    t = {-1};
    PAD_CHECK(StepSocket(&t, 7, -1, 10, 10, false, false, 2000));
    PAD_CHECK(!StepSocket(&t, 7, 3, 10, 10, false, false, 2020));
    PAD_CHECK(!StepSocket(&t, 7, 3, 39, 10, false, true, 2040));
    PAD_CHECK(StepSocket(&t, 7, -1, 68, 10, false, true, 2060));
    PAD_CHECK(StepSocket(&t, 7, 3, 39, 10, false, true, 2080));
    // Lifted elsewhere, the D-pad goes to the cap at once.
    t = {-1};
    PAD_CHECK(StepSocket(&t, 7, -1, 10, 10, false, false, 2000));
    PAD_CHECK(StepSocket(&t, 7, 3, 10, 39, false, true, 2100));
    // Not while the stick moves, nor just after; a D-pad step ends that wait.
    PAD_CHECK(!StepSocket(&t, 7, 3, 12, 39, true, false, 5000));
    PAD_CHECK(!StepSocket(&t, 7, 3, 12, 39, false, false, 5000 + kSocketStickMs - 1));
    PAD_CHECK(StepSocket(&t, 7, 3, 12, 39, false, false, 5000 + kSocketStickMs));
    PAD_CHECK(!StepSocket(&t, 7, 3, 14, 39, true, false, 6000));
    PAD_CHECK(StepSocket(&t, 7, 3, 39, 39, false, true, 6020));
}

void TestStepAmount() {
    // Taps count ones from anywhere, and never leave 0 to the most.
    PAD_CHECK(StepAmount(0, 500, true, 0) == 1 && StepAmount(41, 500, true, 0) == 42 && StepAmount(42, 500, false, 0) == 41);
    PAD_CHECK(StepAmount(0, 500, false, 0) == 0 && StepAmount(500, 500, true, 0) == 500 && StepAmount(0, 0, true, 0) == 0);
    // Held, the steps grow and the amounts are round.
    PAD_CHECK(StepAmount(5, 500, true, 5) == 10 && StepAmount(90, 500, true, 14) == 100 && StepAmount(437, 500, false, 14) == 400);
    PAD_CHECK(StepAmount(400, 437, true, 14) == 437 && StepAmount(437, 437, false, 5) == 430 && StepAmount(7, 437, false, 5) == 0);
    int nAmount = 0, nSteps = 0;
    while (nAmount < 2500000 && nSteps < 1000) {
        const int nNext = StepAmount(nAmount, 2500000, true, nSteps++);
        PAD_CHECK(nNext > nAmount);
        nAmount = nNext;
    }
    PAD_CHECK(nAmount == 2500000 && nSteps < 300);
    for (nSteps = 0; nAmount > 0 && nSteps < 1000; nSteps++) {
        const int nNext = StepAmount(nAmount, 2500000, false, nSteps);
        PAD_CHECK(nNext < nAmount && nNext >= 0);
        nAmount = nNext;
    }
    PAD_CHECK(nAmount == 0);
}

// Every state: a sale only at a vendor, a drop only with the inventory alone, and never a quest item.
void TestChooseSellDrop() {
    int nSells = 0, nDrops = 0;
    for (int i = 0; i < 64; i++) {
        const SellDropState t = {(i & 1) != 0, (i & 2) != 0, (i & 4) != 0, (i & 8) != 0, (i & 16) != 0, (i & 32) != 0};
        const bool bMay = t.bFree && t.bItem && !t.bQuest;
        const bool bSells = bMay && t.bTrade && !t.bInventory && t.bSellable, bDrops = bMay && t.bInventory && !t.bTrade;
        PAD_CHECK(ChooseSellDrop(t) == (bSells ? kSellDropSell : bDrops ? kSellDropDrop : kSellDropNone));
        nSells += bSells;
        nDrops += bDrops;
    }
    PAD_CHECK(nSells == 1 && nDrops == 2);  // a drop asks for no buyer
}

void TestStepDrop() {
    DropWait t = {-1};
    PAD_CHECK(StepDrop(&t, 7, true, 1000) == kDropIdle);  // an item in the hand alone is no drop
    // lifted, in the hand, asked for once, gone
    t = {7, false, 1000};
    PAD_CHECK(StepDrop(&t, -1, true, 1000) == kDropWaits && StepDrop(&t, -1, true, 1100) == kDropWaits);
    PAD_CHECK(StepDrop(&t, 7, true, 1200) == kDropNow);
    PAD_CHECK(StepDrop(&t, 7, true, 1210) == kDropWaits && StepDrop(&t, 7, false, 1220) == kDropWaits);
    PAD_CHECK(StepDrop(&t, -1, true, 1300) == kDropIdle && t.nItem == -1);
    PAD_CHECK(StepDrop(&t, 7, true, 1400) == kDropIdle);  // picked up again it stays in the hand
    // straight from the hand
    t = {7, false, 2000};
    PAD_CHECK(StepDrop(&t, 7, true, 2000) == kDropNow && StepDrop(&t, 8, true, 2010) == kDropIdle);
    // what changed meanwhile ends it, also in the frame the item comes
    t = {7, false, 3000};
    PAD_CHECK(StepDrop(&t, 7, false, 3010) == kDropIdle && StepDrop(&t, 7, true, 3020) == kDropIdle);
    t = {7, false, 3000};
    PAD_CHECK(StepDrop(&t, -1, false, 3010) == kDropIdle && StepDrop(&t, 7, true, 3020) == kDropIdle);
    t = {7, false, 3000};
    PAD_CHECK(StepDrop(&t, 8, true, 3010) == kDropIdle && StepDrop(&t, 7, true, 3020) == kDropIdle);
    // no answer in time
    t = {7, false, 4000};
    PAD_CHECK(StepDrop(&t, -1, true, 4000 + kAnswerMs - 1) == kDropWaits && StepDrop(&t, 7, true, 4000 + kAnswerMs) == kDropIdle);
    t = {7, false, 5000};
    PAD_CHECK(StepDrop(&t, 7, true, 5100) == kDropNow);
    PAD_CHECK(StepDrop(&t, 7, true, 5100 + kAnswerMs - 1) == kDropWaits && StepDrop(&t, 7, true, 5100 + kAnswerMs) == kDropIdle);
}

void TestStepClick() {
    ClickWait t = {-1, 0};
    PAD_CHECK(!StepClick(&t, false, 7, 1000));  // nothing was clicked
    // put down with A: until the hand is empty or holds what lay there
    PAD_CHECK(StepClick(&t, true, 7, 1000) && StepClick(&t, false, 7, 1040) && !StepClick(&t, false, -1, 1080));
    PAD_CHECK(!StepClick(&t, false, 7, 1120));
    PAD_CHECK(StepClick(&t, true, 7, 2000) && !StepClick(&t, false, 9, 2040));
    // refused, or never answered: not for long
    PAD_CHECK(StepClick(&t, true, 7, 3000) && StepClick(&t, false, 7, 3000 + kClickMs - 1) && !StepClick(&t, false, 7, 3000 + kClickMs));
}

// The trigger gives one press however long it is held, and none when it is held over from the world or from panel to panel.
void TestSellDropPress() {
    Settings tSettings;
    DefaultSettings(&tSettings);
    PadLogic* pLogic = CreatePadLogic();
    PadState tPad = {};
    tPad.bConnected = true;
    const auto Presses = [&](Context eContext, bool bDown, uint64_t nFromMs, uint64_t nToMs) {
        tPad.nButtons = bDown ? ButtonBit(kPadRT) : 0u;
        int nPresses = 0;
        for (uint64_t nMs = nFromMs; nMs < nToMs; nMs += 20) {
            Intent t;
            StepPadLogic(pLogic, tPad, tSettings, eContext, nMs, &t);
            nPresses += IsPressed(t, kCmdMenuSellDrop) ? 1 : 0;
        }
        return nPresses;
    };
    PAD_CHECK(Presses(kContextMenu, false, 0, 100) == 0);
    PAD_CHECK(Presses(kContextMenu, true, 100, 3000) == 1);
    PAD_CHECK(Presses(kContextMenu, false, 3000, 3100) == 0 && Presses(kContextMenu, true, 3100, 3200) == 1);
    PAD_CHECK(Presses(kContextGame, true, 3200, 4000) == 0 && Presses(kContextMenu, true, 4000, 6000) == 0);
    PAD_CHECK(Presses(kContextMenu, false, 6000, 6100) == 0 && Presses(kContextMenu, true, 6100, 6200) == 1);
    DestroyPadLogic(pLogic);
}

void TestPanelGuard() {
    constexpr uint64_t kRight = CommandBit(kCmdMenuRight);
    // A new panel takes no clicks for the time, nor a panel that replaces another.
    PanelGuard tGuard = {};
    PAD_CHECK(!Clicks(&tGuard, 1, false, 1000));
    PAD_CHECK(!Clicks(&tGuard, 1, false, 1000 + kNewPanelMs - 1));
    PAD_CHECK(Clicks(&tGuard, 1, false, 1000 + kNewPanelMs));
    PAD_CHECK(!Clicks(&tGuard, 2, false, 3000));

    // A step with the D-pad ends it, the stick too.
    Intent t = Pushing(kRight);
    PAD_CHECK(!StepGuard(&tGuard, 2, false, 3010, &t) && t.nPressed == kRight);
    PAD_CHECK(Clicks(&tGuard, 2, false, 3020));
    PAD_CHECK(!Clicks(&tGuard, 3, false, 4000));
    t = Pushing(0, 1.0f);
    StepGuard(&tGuard, 3, false, 4010, &t);
    PAD_CHECK(t.fMoveX == 1.0f);
    PAD_CHECK(Clicks(&tGuard, 3, false, 4020));

    // Not a push from before the change, until it is let go; it still moves the pointer.
    t = Pushing(0, 1.0f);
    StepGuard(&tGuard, 3, false, 5000, &t);
    t = Pushing(CommandBit(kCmdMenuSelect), 1.0f);
    PAD_CHECK(StepGuard(&tGuard, 4, false, 5010, &t) && !t.nPressed && t.fMoveX == 1.0f);
    t = Pushing(CommandBit(kCmdMenuSelect), 1.0f);
    StepGuard(&tGuard, 4, false, 5020, &t);
    PAD_CHECK(!t.nPressed);
    PAD_CHECK(!Clicks(&tGuard, 4, false, 5030));
    t = Pushing(0, 1.0f);
    StepGuard(&tGuard, 4, false, 5040, &t);
    PAD_CHECK(Clicks(&tGuard, 4, false, 5050));

    // A box that spends ignores what was pushed before clicks count, until it is let go, each on its own.
    t = Pushing(kRight, 1.0f, kRight);
    StepGuard(&tGuard, 5, true, 6000, &t);
    PAD_CHECK(!t.nPressed && t.fMoveX == 0.0f);
    PAD_CHECK(!Clicks(&tGuard, 5, true, 6100));  // let go of both
    t = Pushing(kRight, 0.0f, kRight);
    StepGuard(&tGuard, 5, true, 6200, &t);
    PAD_CHECK(!t.nPressed);
    t = Pushing(kRight, 1.0f, kRight);  // the D-pad's repeat after the time, and a new push of the stick
    StepGuard(&tGuard, 5, true, 6000 + kNewPanelMs, &t);
    PAD_CHECK(!t.nPressed && t.fMoveX == 1.0f);
    PAD_CHECK(Clicks(&tGuard, 5, true, 6600));
    t = Pushing(kRight, 0.0f, kRight);
    StepGuard(&tGuard, 5, true, 6700, &t);
    PAD_CHECK(t.nPressed == kRight);
}

void TestNearestSnap() {
    const SnapItem aItems[4] = {
        MakeItem(0, 0, 64, 31, kSnapTab, 0),
        MakeItem(74, 81, 103, 110, kSnapGrid, 0),
        MakeItem(219, 284, 248, 313, kSnapGrid, 47),
        MakeItem(220, 385, 252, 417, kSnapButton, 10),
    };
    PAD_CHECK(NearestSnap(nullptr, 4, 10.0f, 10.0f) == -1);
    PAD_CHECK(NearestSnap(aItems, 0, 10.0f, 10.0f) == -1);
    PAD_CHECK(NearestSnap(aItems, 4, NAN, 10.0f) == -1);
    // Inside an item returns that exact item.
    PAD_CHECK(NearestSnap(aItems, 4, 30.0f, 15.0f) == 0);
    PAD_CHECK(NearestSnap(aItems, 4, 90.0f, 95.0f) == 1);
    PAD_CHECK(NearestSnap(aItems, 4, 230.0f, 300.0f) == 2);
    // Outside all items picks the nearest rectangle.
    PAD_CHECK(NearestSnap(aItems, 4, 290.0f, 330.0f) == 2);
    PAD_CHECK(NearestSnap(aItems, 4, 290.0f, 400.0f) == 3);
    PAD_CHECK(NearestSnap(aItems, 4, 20.0f, 50.0f) == 0);
}

// Bigger stash layouts: 5 and 7 tabs, grid/stack/chosen/cube/closed views, at 800x600 and 640x480.
void TestLayoutBiggerStash() {
    constexpr int kCell = 29;
    const auto TabLeft = [](int i, int nTabs) { return (i * 320 * 2 + nTabs) / (nTabs * 2); };

    const struct {
        int nPanelX, nPanelY, nInvX, nInvY;
    } kScreens[] = {
        {80, 61, 419, 315},  // 800x600
        {0, 1, 339, 255},    // 640x480
    };

    for (const auto& tScreen : kScreens) {
        const auto Rect = [&](int x, int y, int w, int h) {
            return PadRect{tScreen.nPanelX + x, tScreen.nPanelY + y, tScreen.nPanelX + x + w, tScreen.nPanelY + y + h};
        };
        const int anTabCounts[] = {5, 7};
        for (int nTabs : anTabCounts) {
            // 1. Personal (6x8 for 5 tabs, 10x10 for 7 tabs) + Gold + StoreAll + Close + 10x4 Inventory.
            {
                SnapItem aItems[kMaxSnapItems];
                int n = 0;
                for (int i = 0; i < nTabs; ++i) {
                    aItems[n++] = {Rect(TabLeft(i, nTabs), 0, TabLeft(i + 1, nTabs) - TabLeft(i, nTabs), 31), kSnapTab, i};
                }
                const int nCols = nTabs == 5 ? 6 : 10, nRows = nTabs == 5 ? 8 : 10;
                const int nGx = nTabs == 5 ? 74 : 16, nGy = nTabs == 5 ? 81 : 63;
                for (int r = 0; r < nRows; ++r) {
                    for (int c = 0; c < nCols; ++c) {
                        aItems[n++] = {Rect(nGx + c * kCell, nGy + r * kCell, kCell, kCell), kSnapGrid, r * nCols + c};
                    }
                }
                aItems[n++] = {Rect(14, 359, 188, 20), kSnapButton, 1};    // Gold
                aItems[n++] = {Rect(220, 385, 32, 32), kSnapButton, 2};    // Store all
                aItems[n++] = {Rect(272, 385, 32, 32), kSnapButton, 3};    // Close
                for (int r = 0; r < 4; ++r) {
                    for (int c = 0; c < 10; ++c) {
                        aItems[n++] = MakeItem(tScreen.nInvX + c * kCell, tScreen.nInvY + r * kCell,
                                               tScreen.nInvX + (c + 1) * kCell, tScreen.nInvY + (r + 1) * kCell, kSnapGrid, 200 + r * 10 + c);
                    }
                }
                CheckAllPairsReachable(aItems, n);
                // Down from a tab lands straight below: grid under tabs 1..3 (or all 7 in 10x10), Gold/Close under 5-tab outer tabs.
                PAD_CHECK(aItems[Snap(aItems, n, 1, kDirDown)].eGroup == kSnapGrid);
                PAD_CHECK(aItems[Snap(aItems, n, 0, kDirDown)].eGroup == (nTabs == 5 ? kSnapButton : kSnapGrid));
                PAD_CHECK(aItems[Snap(aItems, n, nTabs - 1, kDirDown)].eGroup == (nTabs == 5 ? kSnapButton : kSnapGrid));
            }

            // 2. Shared (10x10) + Prev/Next page arrows + Gold + StoreAll + Close.
            {
                SnapItem aItems[kMaxSnapItems];
                int n = 0;
                for (int i = 0; i < nTabs; ++i) {
                    aItems[n++] = {Rect(TabLeft(i, nTabs), 0, TabLeft(i + 1, nTabs) - TabLeft(i, nTabs), 31), kSnapTab, i};
                }
                for (int r = 0; r < 10; ++r) {
                    for (int c = 0; c < 10; ++c) {
                        aItems[n++] = {Rect(16 + c * kCell, 63 + r * kCell, kCell, kCell), kSnapGrid, r * 10 + c};
                    }
                }
                aItems[n++] = {Rect(14, 359, 188, 20), kSnapButton, 1};
                aItems[n++] = {Rect(116, 385, 32, 32), kSnapOther, 2};   // Prev page
                aItems[n++] = {Rect(168, 385, 32, 32), kSnapOther, 3};   // Next page
                aItems[n++] = {Rect(220, 385, 32, 32), kSnapButton, 4};  // Store all
                aItems[n++] = {Rect(272, 385, 32, 32), kSnapButton, 5};  // Close
                CheckAllPairsReachable(aItems, n);
            }

            // 3. Stack tab (4 rows of stacks + chosen stack row + Cube button or 3x4 Cube grid + Transmute + StoreAll + Close).
            {
                SnapItem aItems[kMaxSnapItems];
                int n = 0;
                for (int i = 0; i < nTabs; ++i) {
                    aItems[n++] = {Rect(TabLeft(i, nTabs), 0, TabLeft(i + 1, nTabs) - TabLeft(i, nTabs), 31), kSnapTab, i};
                }
                for (int r = 0; r < 4; ++r) {
                    for (int c = 0; c < 10; ++c) {
                        aItems[n++] = {Rect(16 + c * kCell, 63 + r * kCell, kCell, kCell), kSnapOther, 100 + r * 10 + c};
                    }
                }
                // Chosen stack buttons (ChosenAt(4)).
                aItems[n++] = {Rect(130, 252, 32, 32), kSnapButton, 10};  // 1
                aItems[n++] = {Rect(170, 252, 32, 32), kSnapButton, 11};  // 3
                aItems[n++] = {Rect(210, 252, 32, 32), kSnapButton, 12};  // Max
                aItems[n++] = {Rect(130, 298, 32, 32), kSnapButton, 13};  // To cube
                aItems[n++] = {Rect(210, 298, 32, 32), kSnapButton, 14};  // To bag
                if (nTabs == 5) {
                    // 3x4 Cube grid + Transmute.
                    for (int r = 0; r < 4; ++r) {
                        for (int c = 0; c < 3; ++c) {
                            aItems[n++] = {Rect(18 + c * kCell, 210 + r * kCell, kCell, kCell), kSnapGrid, 300 + r * 3 + c};
                        }
                    }
                    aItems[n++] = {Rect(45, 336, 32, 32), kSnapButton, 15};  // Transmute
                } else {
                    aItems[n++] = {Rect(50, 252, 32, 32), kSnapButton, 16};  // Median Cube button
                }
                aItems[n++] = {Rect(220, 385, 32, 32), kSnapButton, 2};  // Store all
                aItems[n++] = {Rect(272, 385, 32, 32), kSnapButton, 3};  // Close
                CheckAllPairsReachable(aItems, n);
            }

            // 4. Closed shared tab (tabs + StoreAll + Close).
            {
                SnapItem aItems[16];
                int n = 0;
                for (int i = 0; i < nTabs; ++i) {
                    aItems[n++] = {Rect(TabLeft(i, nTabs), 0, TabLeft(i + 1, nTabs) - TabLeft(i, nTabs), 31), kSnapTab, i};
                }
                aItems[n++] = {Rect(220, 385, 32, 32), kSnapButton, 2};
                aItems[n++] = {Rect(272, 385, 32, 32), kSnapButton, 3};
                CheckAllPairsReachable(aItems, n);
            }
        }
    }
}

void TestPortraitForFinger() {
    PadRect rcBefore = {};
    for (int i = 0; i < 4; ++i) {
        const int nLeft = D2Client::Input::kFirstPortraitX + i * 56;
        const PadRect rc = D2Client::Input::PortraitForFinger({nLeft, 24, nLeft + 47, 61});
        PAD_CHECK(rc.nTop == 0 && rc.nLeft <= nLeft && rc.nRight >= nLeft + 47 && rc.nBottom > 61);
        PAD_CHECK(rc.nRight - rc.nLeft >= 56 && rc.nBottom - rc.nTop >= 56);
        PAD_CHECK(i == 0 ? rc.nLeft == 0 : rc.nLeft == rcBefore.nRight);  // no pixel is two portraits'
        PAD_CHECK(rc.nRight <= nLeft + 56);
        rcBefore = rc;
    }
}

}  // namespace

void TestPadSnap() {
    TestPortraitForFinger();
    TestNearestSnap();
    TestLayoutBiggerStash();
    TestInvalidAndEdgeInputs();
    TestDirectionAndScoring();
    TestRegularGrid();
    TestFindTab();
    TestLayoutInventoryEquipmentStash();
    TestLayoutBelt();
    TestLayoutSkillTree();
    TestOverlapping();
    TestLayoutTitleMenu();
    TestLayoutBoxes();
    TestLayoutCharacterSelect();
    TestLayoutCreation();
    TestGridItems();
    TestGridPlaces();
    TestFreePlace();
    TestStepAmount();
    TestStepSocket();
    TestAnswerWait();
    TestChooseSellDrop();
    TestStepDrop();
    TestStepClick();
    TestSellDropPress();
    TestPanelGuard();
}
