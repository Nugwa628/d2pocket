// Whether the game goes on: noted by what draws a frame and by what opens a message box, asked by Phone.cpp when the player
// leaves. All of it in this header, so that no test of the layer has to link Phone.cpp.
#pragma once

#if !defined(_WIN32) && D2_BACKEND_POSIX

#include <stdint.h>

#include <atomic>
#include <chrono>

namespace Win32Posix {

inline std::atomic<int> g_nBoxes{0};
inline std::atomic<int64_t> g_nLastFrameMs{0};

inline int64_t SteadyMs() {
    using namespace std::chrono;
    return duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count();
}

// A frame is on the screen, or the time before the next one begins anew.
inline void NoteFrame() { g_nLastFrameMs = SteadyMs(); }

// Lives as long as a message box is open.
class BoxOpen {
public:
    BoxOpen() { ++g_nBoxes; }
    ~BoxOpen() { --g_nBoxes; }
    BoxOpen(const BoxOpen&) = delete;
    BoxOpen& operator=(const BoxOpen&) = delete;
};

// A message box is open, or no frame came for nMs. Not before the first NoteFrame, as nothing has begun then.
inline bool IsGameStuck(int64_t nMs) {
    const int64_t nLast = g_nLastFrameMs;
    return g_nBoxes > 0 || (nLast != 0 && SteadyMs() - nLast >= nMs);
}

}  // namespace Win32Posix

#endif  // !defined(_WIN32) && D2_BACKEND_POSIX
