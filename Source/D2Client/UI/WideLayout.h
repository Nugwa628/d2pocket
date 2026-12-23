// WideLayout.h - where the 800-wide in-game art sits in the wide view (Source/D2gfx/Src/InGameSize.h). Ours, not reconstructed.
#pragma once

#include "Source/D2Client/D2Client.globals.h"
#include "Source/D2Headers/d2_platform.h"

namespace D2Client::UI {

// What to add to an x of the 800-wide layout to centre it in the in-game picture; 0 unless that is wide.
inline int WideArtOffsetX() {
#if !defined(_WIN32) && D2_BACKEND_POSIX
    return Inv::nScreenMode == 1 ? (ui::ScreenSizeX - 800) / 2 : 0;
#else
    return 0;
#endif
}

} // namespace D2Client::UI
