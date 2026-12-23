// Win32Posix: which place the D-pad jumps to next. Pure: rectangles in, an index out.
#include "Source/StormMac/Win32Posix/Win32PosixPad.h"

#if !defined(_WIN32) && D2_BACKEND_POSIX

namespace Win32Posix::Pad {

int FindSnap(const SnapItem* pItems, int nItems, float fX, float fY, Direction eDirection) {
    return -1;
}

int SnapItemAt(const SnapItem* pItems, int nItems, float fX, float fY) {
    return -1;
}

int FindTab(const SnapItem* pItems, int nItems, int nCurrent, int nStep) {
    return -1;
}

}  // namespace Win32Posix::Pad

#endif  // !defined(_WIN32) && D2_BACKEND_POSIX
