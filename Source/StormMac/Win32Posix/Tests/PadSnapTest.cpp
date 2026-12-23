// Tests of SnapLogic.cpp.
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
            const float fX = CenterX(pItems[nCur].rc);
            const float fY = CenterY(pItems[nCur].rc);
            for (int d = 0; d < 4; ++d) {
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

    // When nothing overlaps across the direction, near-axis beats far off to the side, and side is reachable alone.
    const SnapItem aSideChoice[3] = {
        MakeItem(0, 0, 30, 30, kSnapButton, 0),
        MakeItem(40, 220, 70, 250, kSnapButton, 1),
        MakeItem(100, 40, 130, 70, kSnapButton, 2),
    };
    PAD_CHECK(FindSnap(aSideChoice, 3, 15.0f, 15.0f, kDirRight) == 2);
    PAD_CHECK(FindSnap(aSideChoice, 2, 15.0f, 15.0f, kDirRight) == 1);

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
            for (int o = 0; o < 5; ++o) {
                const float fX = static_cast<float>(rc.nLeft) + afOffX[o] * static_cast<float>(kCell);
                const float fY = static_cast<float>(rc.nTop) + afOffY[o] * static_cast<float>(kCell);
                for (int d = 0; d < 4; ++d) {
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

void TestLayoutTitleMenu() {
    SnapItem aMenu[7];
    for (int i = 0; i < 5; ++i) {
        const int nY = 200 + i * 45;
        aMenu[i] = MakeItem(264, nY, 536, nY + 35, kSnapButton, i);
    }
    aMenu[5] = MakeItem(20, 540, 120, 575, kSnapButton, 100);
    aMenu[6] = MakeItem(680, 540, 780, 575, kSnapButton, 101);

    for (int i = 0; i < 4; ++i) {
        PAD_CHECK(FindSnap(aMenu, 7, CenterX(aMenu[i].rc), CenterY(aMenu[i].rc), kDirDown) == i + 1);
        PAD_CHECK(FindSnap(aMenu, 7, CenterX(aMenu[i + 1].rc), CenterY(aMenu[i + 1].rc), kDirUp) == i);
    }
    PAD_CHECK(FindSnap(aMenu, 7, CenterX(aMenu[4].rc), CenterY(aMenu[4].rc), kDirLeft) == 5);
    PAD_CHECK(FindSnap(aMenu, 7, CenterX(aMenu[4].rc), CenterY(aMenu[4].rc), kDirRight) == 6);
    PAD_CHECK(FindSnap(aMenu, 7, CenterX(aMenu[5].rc), CenterY(aMenu[5].rc), kDirRight) == 6);
    PAD_CHECK(FindSnap(aMenu, 7, CenterX(aMenu[6].rc), CenterY(aMenu[6].rc), kDirLeft) == 5);
    PAD_CHECK(FindSnap(aMenu, 7, CenterX(aMenu[5].rc), CenterY(aMenu[5].rc), kDirUp) == 4);
    PAD_CHECK(FindSnap(aMenu, 7, CenterX(aMenu[6].rc), CenterY(aMenu[6].rc), kDirUp) == 4);

    CheckAllPairsReachable(aMenu, 7);
}

}  // namespace

void TestPadSnap() {
    TestInvalidAndEdgeInputs();
    TestDirectionAndScoring();
    TestRegularGrid();
    TestFindTab();
    TestLayoutInventoryEquipmentStash();
    TestLayoutBelt();
    TestLayoutSkillTree();
    TestLayoutTitleMenu();
}
