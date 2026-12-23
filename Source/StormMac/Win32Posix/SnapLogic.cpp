// Win32Posix: which place the D-pad jumps to next. Pure: rectangles in, an index out.
#include "Source/StormMac/Win32Posix/Win32PosixPad.h"

#if !defined(_WIN32) && D2_BACKEND_POSIX

#include <cmath>

namespace Win32Posix::Pad {

namespace {

// Tier 2 weights cross-axis separation so near-axis targets beat closer ones far off to the side.
constexpr double kSideCrossWeight = 3.0;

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

int FindSnap(const SnapItem* pItems, int nItems, float fX, float fY, Direction eDirection) {
    if (!pItems || nItems <= 0 || !std::isfinite(fX) || !std::isfinite(fY)) {
        return -1;
    }
    if (eDirection != kDirUp && eDirection != kDirDown && eDirection != kDirLeft && eDirection != kDirRight) {
        return -1;
    }

    const int nStart = SnapItemAt(pItems, nItems, fX, fY);
    const bool bHasStartRect = nStart >= 0;
    const ProjectedRect tStart = bHasStartRect
                                     ? ProjectRect(pItems[nStart].rc, eDirection)
                                     : ProjectPoint(static_cast<double>(fX), static_cast<double>(fY), eDirection);
    const double dStartAlongC = 0.5 * (tStart.dAlongMin + tStart.dAlongMax);
    const double dStartCrossC = 0.5 * (tStart.dCrossMin + tStart.dCrossMax);

    int nBest = -1;
    bool bBestOverlap = false;
    double dBestPrimary = 0.0;
    double dBestCrossCenter = 0.0;
    double dBestAlongCenter = 0.0;

    for (int i = 0; i < nItems; ++i) {
        if (i == nStart || !IsValidRect(pItems[i].rc)) {
            continue;
        }
        const ProjectedRect tCand = ProjectRect(pItems[i].rc, eDirection);
        const bool bOverlap = bHasStartRect
                                  ? ((tStart.dCrossMax < tCand.dCrossMax ? tStart.dCrossMax : tCand.dCrossMax) >
                                     (tStart.dCrossMin > tCand.dCrossMin ? tStart.dCrossMin : tCand.dCrossMin))
                                  : (tStart.dCrossMin >= tCand.dCrossMin && tStart.dCrossMin < tCand.dCrossMax);

        // Allow slight along-axis overlap only for cross-aligned items that strictly advance past the start.
        const bool bAhead = (tCand.dAlongMin >= tStart.dAlongMax) ||
                            (bHasStartRect && bOverlap && tCand.dAlongMin > tStart.dAlongMin &&
                             tCand.dAlongMax > tStart.dAlongMax);
        if (!bAhead) {
            continue;
        }

        const double dAlongGap = tCand.dAlongMin > tStart.dAlongMax ? (tCand.dAlongMin - tStart.dAlongMax) : 0.0;
        const double dCandAlongC = 0.5 * (tCand.dAlongMin + tCand.dAlongMax);
        const double dCandCrossC = 0.5 * (tCand.dCrossMin + tCand.dCrossMax);
        const double dCrossCenter = std::fabs(dCandCrossC - dStartCrossC);
        const double dAlongCenter = dCandAlongC - dStartAlongC;

        double dPrimary = dAlongGap;
        if (!bOverlap) {
            double dCrossGap = 0.0;
            if (tCand.dCrossMin >= tStart.dCrossMax) {
                dCrossGap = tCand.dCrossMin - tStart.dCrossMax;
            } else if (tStart.dCrossMin > tCand.dCrossMax) {
                dCrossGap = tStart.dCrossMin - tCand.dCrossMax;
            }
            dPrimary = dAlongGap + kSideCrossWeight * dCrossGap;
        }

        bool bBetter = false;
        if (nBest < 0) {
            bBetter = true;
        } else if (bOverlap != bBestOverlap) {
            bBetter = bOverlap;
        } else if (dPrimary != dBestPrimary) {
            bBetter = dPrimary < dBestPrimary;
        } else if (dCrossCenter != dBestCrossCenter) {
            bBetter = dCrossCenter < dBestCrossCenter;
        } else if (dAlongCenter < dBestAlongCenter) {
            bBetter = true;
        }

        if (bBetter) {
            nBest = i;
            bBestOverlap = bOverlap;
            dBestPrimary = dPrimary;
            dBestCrossCenter = dCrossCenter;
            dBestAlongCenter = dAlongCenter;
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
