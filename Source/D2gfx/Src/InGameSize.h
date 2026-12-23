// InGameSize.h - the size of the picture in a game: resolution mode 2. The mode keeps its number;
// the 1.14d size is 800x600, and the Win32Posix builds' software renderer can also draw it at
// 1068x600 (16:9 at the same zoom). The menus (mode 1) stay 800x600.
//
// Ours, not reconstructed. This is the one definition of the size: D2gfx's
// GetWindowSizeByResolutionMode(2, ...) answers with it, and D2Uni's SDL back end makes its surface
// from it. The game code asks GetWindowSizeByResolutionMode, or reads ScreenSizeX in a game.
//
// Wide is the default on Android and off elsewhere. "-wide" on the command line turns it on and
// "-nowide" turns it off; "-nowide" wins.
#pragma once

#include "Source/D2Headers/d2_platform.h"

#if !defined(_WIN32) && D2_BACKEND_POSIX

#include <string.h>
#include <strings.h>

namespace D2gfx::InGameSize {

constexpr int kNarrowWidth = 800;
constexpr int kWideWidth = 1068;
constexpr int kHeight = 600;

// Whether szLine holds szArg as a word of its own, in any case.
inline bool HasArg(const char * szLine, const char * szArg) {
    const size_t nArg = strlen(szArg);
    for (const char * p = szLine; p && *p; p++) {
        const bool bStart = p == szLine || p[-1] == ' ' || p[-1] == '\t' || p[-1] == '"';
        if (bStart && strncasecmp(p, szArg, nArg) == 0 &&
            (p[nArg] == '\0' || p[nArg] == ' ' || p[nArg] == '\t' || p[nArg] == '"')) {
            return true;
        }
    }
    return false;
}

inline bool IsWideCommandLine(const char * szLine) {
    if (HasArg(szLine, "-nowide")) {
        return false;
    }
#ifdef __ANDROID__
    return true;
#else
    return HasArg(szLine, "-wide");
#endif
}

// Read each time, not kept: Android can run main again in the same process with other arguments.
inline bool IsWide() {
    return IsWideCommandLine(GetCommandLineA());
}

inline void Get(int * pnWidth, int * pnHeight) {
    *pnWidth = IsWide() ? kWideWidth : kNarrowWidth;
    *pnHeight = kHeight;
}

} // namespace D2gfx::InGameSize

#endif // !defined(_WIN32) && D2_BACKEND_POSIX
