// For test programs that link the whole layer without the game: WifiTables.cpp's calls into Storm, which they never make.
#include <cstdio>
#include <cstdlib>

struct D2ArchiveStrc;
struct D2MPQFileStrc;
struct _OVERLAPPED;

#define D2_NEVER(call) \
    __attribute__((weak)) int call { \
        fprintf(stderr, "a test without the game's archives reads from them\n"); \
        abort(); \
    }

namespace Storm::Source::SFile {
D2_NEVER(SFileOpenFileEx(D2ArchiveStrc*, char*, unsigned int, void**))
D2_NEVER(SFileGetFileSize(D2MPQFileStrc*, unsigned int*))
D2_NEVER(SFileReadFile(D2MPQFileStrc*, void*, unsigned int, unsigned int*, _OVERLAPPED*))
D2_NEVER(SFileCloseFile(D2MPQFileStrc*))
}  // namespace Storm::Source::SFile
