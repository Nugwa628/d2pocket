// Win32Posix: which place the D-pad jumps to next. Pure: rectangles in, an index out.
#include "Source/StormMac/Win32Posix/Win32PosixPad.h"

#if !defined(_WIN32) && D2_BACKEND_POSIX

#include <cmath>

namespace Win32Posix::Pad {

namespace {

// Among items off to the side, a step sideways counts as this many ahead: the one nearest to the direction wins, not the nearest.
constexpr double kSideCrossWeight = 3.0;
// Up to this many times as far to the side as ahead (middles): 1.12 is down from the last class figure to the name, 1.28 a jump to Exit.
constexpr double kSideLimit = 1.25;

struct ProjectedRect {
    double dAlongMin;
    double dAlongMax;
    double dCrossMin;
    double dCrossMax;
};

bool IsValidRect(const PadRect& rc) {
    return rc.nLeft < rc.nRight && rc.nTop < rc.nBottom;
}

ProjectedRect ProjectRect(const PadRect& rc, Direction eDirection) {
    const double dL = static_cast<double>(rc.nLeft);
    const double dT = static_cast<double>(rc.nTop);
    const double dR = static_cast<double>(rc.nRight);
    const double dB = static_cast<double>(rc.nBottom);
    switch (eDirection) {
        case kDirRight:
            return {dL, dR, dT, dB};
        case kDirLeft:
            return {-dR, -dL, dT, dB};
        case kDirDown:
            return {dT, dB, dL, dR};
        case kDirUp:
            return {-dB, -dT, dL, dR};
        default:
            return {0.0, 0.0, 0.0, 0.0};
    }
}

ProjectedRect ProjectPoint(double dX, double dY, Direction eDirection) {
    switch (eDirection) {
        case kDirRight:
            return {dX, dX, dY, dY};
        case kDirLeft:
            return {-dX, -dX, dY, dY};
        case kDirDown:
            return {dY, dY, dX, dX};
        case kDirUp:
            return {-dY, -dY, dX, dX};
        default:
            return {0.0, 0.0, 0.0, 0.0};
    }
}

// How far two ranges overlap; negative is the gap between them.
double Overlap(double dMinA, double dMaxA, double dMinB, double dMaxB) {
    return (dMaxA < dMaxB ? dMaxA : dMaxB) - (dMinA > dMinB ? dMinA : dMinB);
}

// What a candidate is to the item the pointer is on, the best first.
enum Tier : int {
    kTierInside,    // overlaps that item and lies ahead of the pointer
    kTierAhead,     // straight ahead
    kTierSide,      // ahead, off to the side
    kTierAround,    // lies around the pointer too, under that item
    kTierNone,
};

struct Score {
    Tier eTier;
    double dPrimary;
    double dCrossCenter;
    double dAlongCenter;
};

bool IsBetter(const Score& a, const Score& b) {
    if (a.eTier != b.eTier) {
        return a.eTier < b.eTier;
    }
    if (a.dPrimary != b.dPrimary) {
        return a.dPrimary < b.dPrimary;
    }
    if (a.dCrossCenter != b.dCrossCenter) {
        return a.dCrossCenter < b.dCrossCenter;
    }
    return a.dAlongCenter < b.dAlongCenter;
}

// tStart is the item the pointer is on, or the pointer itself; tPoint is the pointer.
Score ScoreItem(const ProjectedRect& tStart, const ProjectedRect& tPoint, const ProjectedRect& tCand) {
    const double dCrossC = 0.5 * (tCand.dCrossMin + tCand.dCrossMax);
    const double dAlongC = 0.5 * (tCand.dAlongMin + tCand.dAlongMax);
    Score t = {kTierNone, 0.0, std::fabs(dCrossC - 0.5 * (tStart.dCrossMin + tStart.dCrossMax)),
               dAlongC - 0.5 * (tStart.dAlongMin + tStart.dAlongMax)};
    const double dCross = Overlap(tStart.dCrossMin, tStart.dCrossMax, tCand.dCrossMin, tCand.dCrossMax);
    const double dAlong = Overlap(tStart.dAlongMin, tStart.dAlongMax, tCand.dAlongMin, tCand.dAlongMax);
    // A point has no width: it is in line with what holds it, the far edge not included.
    const bool bInLine = dCross > 0 || (tStart.dCrossMin == tStart.dCrossMax && tStart.dCrossMin >= tCand.dCrossMin &&
                                        tStart.dCrossMin < tCand.dCrossMax);

    if (tCand.dAlongMin >= tStart.dAlongMax) {
        if (bInLine) {
            t.eTier = kTierAhead;
            t.dPrimary = -dAlong;
        } else if (-dCross <= kSideLimit * t.dAlongCenter) {
            t.eTier = kTierSide;
            t.dPrimary = -dAlong - kSideCrossWeight * dCross;
        }
        return t;
    }
    if (!(dCross > 0 && dAlong > 0)) {
        return t;
    }

    // The two overlap. They are neighbours along the axis on which they overlap less, if the candidate reaches further at both ends.
    if (dAlong <= dCross && tCand.dAlongMin > tStart.dAlongMin && tCand.dAlongMax > tStart.dAlongMax) {
        t.eTier = kTierAhead;
        return t;
    }
    const double dAhead = tCand.dAlongMin - tPoint.dAlongMin;
    const double dSide = -Overlap(tPoint.dCrossMin, tPoint.dCrossMax, tCand.dCrossMin, tCand.dCrossMax);
    if (dAhead >= 0) {
        // Not further to the side than ahead: of the directions towards it, this always leaves one.
        if (dSide <= dAhead) {
            t.eTier = kTierInside;
            t.dPrimary = dAhead + (dSide > 0 ? kSideCrossWeight * dSide : 0.0);
        }
    } else if (dSide <= 0 && tCand.dAlongMax > tStart.dAlongMax) {
        t.eTier = kTierAround;
    }
    return t;
}

}  // namespace

int SnapItemAt(const SnapItem* pItems, int nItems, float fX, float fY) {
    if (!pItems || nItems <= 0 || !std::isfinite(fX) || !std::isfinite(fY)) {
        return -1;
    }
    const double dX = static_cast<double>(fX);
    const double dY = static_cast<double>(fY);
    for (int i = 0; i < nItems; ++i) {
        const PadRect& rc = pItems[i].rc;
        if (!IsValidRect(rc)) {
            continue;
        }
        if (dX >= static_cast<double>(rc.nLeft) && dX < static_cast<double>(rc.nRight) &&
            dY >= static_cast<double>(rc.nTop) && dY < static_cast<double>(rc.nBottom)) {
            return i;
        }
    }
    return -1;
}

int NearestSnap(const SnapItem* pItems, int nItems, float fX, float fY) {
    if (!pItems || nItems <= 0 || !std::isfinite(fX) || !std::isfinite(fY)) {
        return -1;
    }
    const int nAt = SnapItemAt(pItems, nItems, fX, fY);
    if (nAt >= 0) {
        return nAt;
    }
    const double dX = static_cast<double>(fX);
    const double dY = static_cast<double>(fY);
    int nBest = -1;
    double dBestBox = 0.0;
    double dBestCenter = 0.0;
    for (int i = 0; i < nItems; ++i) {
        const PadRect& rc = pItems[i].rc;
        if (!IsValidRect(rc)) {
            continue;
        }
        const double dL = static_cast<double>(rc.nLeft);
        const double dT = static_cast<double>(rc.nTop);
        const double dR = static_cast<double>(rc.nRight);
        const double dB = static_cast<double>(rc.nBottom);
        const double dDx = dX < dL ? dL - dX : dX > dR ? dX - dR : 0.0;
        const double dDy = dY < dT ? dT - dY : dY > dB ? dY - dB : 0.0;
        const double dBox = dDx * dDx + dDy * dDy;
        const double dCx = 0.5 * (dL + dR) - dX;
        const double dCy = 0.5 * (dT + dB) - dY;
        const double dCenter = dCx * dCx + dCy * dCy;
        if (nBest < 0 || dBox < dBestBox || (dBox == dBestBox && dCenter < dBestCenter)) {
            nBest = i;
            dBestBox = dBox;
            dBestCenter = dCenter;
        }
    }
    return nBest;
}

int FindSnap(const SnapItem* pItems, int nItems, float fX, float fY, Direction eDirection) {
    if (!pItems || nItems <= 0 || !std::isfinite(fX) || !std::isfinite(fY)) {
        return -1;
    }
    if (eDirection != kDirUp && eDirection != kDirDown && eDirection != kDirLeft && eDirection != kDirRight) {
        return -1;
    }

    const int nStart = SnapItemAt(pItems, nItems, fX, fY);
    const ProjectedRect tPoint = ProjectPoint(static_cast<double>(fX), static_cast<double>(fY), eDirection);
    const ProjectedRect tStart = nStart >= 0 ? ProjectRect(pItems[nStart].rc, eDirection) : tPoint;

    int nBest = -1;
    Score tBest = {kTierNone, 0.0, 0.0, 0.0};
    for (int i = 0; i < nItems; ++i) {
        if (i == nStart || !IsValidRect(pItems[i].rc)) {
            continue;
        }
        const Score t = ScoreItem(tStart, tPoint, ProjectRect(pItems[i].rc, eDirection));
        if (t.eTier != kTierNone && (nBest < 0 || IsBetter(t, tBest))) {
            nBest = i;
            tBest = t;
        }
    }
    return nBest;
}

int FindTab(const SnapItem* pItems, int nItems, int nCurrent, int nStep) {
    if (!pItems || nItems <= 0 || nStep == 0) {
        return -1;
    }
    const bool bForward = nStep > 0;
    int nNextIdx = -1;
    int nNextId = 0;
    int nWrapIdx = -1;
    int nWrapId = 0;

    for (int i = 0; i < nItems; ++i) {
        if (pItems[i].eGroup != kSnapTab || !IsValidRect(pItems[i].rc)) {
            continue;
        }
        const int nId = pItems[i].nId;
        if (bForward) {
            if (nId > nCurrent && (nNextIdx < 0 || nId < nNextId)) {
                nNextIdx = i;
                nNextId = nId;
            }
            if (nWrapIdx < 0 || nId < nWrapId) {
                nWrapIdx = i;
                nWrapId = nId;
            }
        } else {
            if (nId < nCurrent && (nNextIdx < 0 || nId > nNextId)) {
                nNextIdx = i;
                nNextId = nId;
            }
            if (nWrapIdx < 0 || nId > nWrapId) {
                nWrapIdx = i;
                nWrapId = nId;
            }
        }
    }

    return nNextIdx >= 0 ? nNextIdx : nWrapIdx;
}

}  // namespace Win32Posix::Pad

#endif  // !defined(_WIN32) && D2_BACKEND_POSIX
