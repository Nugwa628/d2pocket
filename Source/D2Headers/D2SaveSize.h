// The largest .d2s the game writes and loads. The original's 8 KB is too little for a mod's big bag, stash and cube.
#pragma once

#if !defined(_WIN32) && D2_BACKEND_POSIX
#define D2_SAVE_FILE_MAX 0x10000
#else
#define D2_SAVE_FILE_MAX 0x2000
#endif
