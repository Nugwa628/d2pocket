// PhoneSetup: the names, the archive check and the part files (PhoneSetup.h).
// The build looks for the next include to leave d2_platform.h out of this unit (_reads_host in cmake/*-modern.cmake):
// its Winsock names clash with the host's sockets.
#if 0
#include "Source/StormMac/Win32Posix/Win32PosixHost.h"
#endif
#if !defined(_WIN32)

#include "Source/StormMac/Win32Posix/PhoneSetup.h"

namespace PhoneSetup {

const FileInfo kFiles[kFileCount] = {
    {"d2data", "d2data.mpq", "Game data", false},
    {"d2char", "d2char.mpq", "Characters", false},
    {"d2sfx", "d2sfx.mpq", "Sound effects", false},
    {"d2speech", "d2speech.mpq", "Speech", false},
    {"d2music", "d2music.mpq", "Music", false},
    {"d2exp", "d2exp.mpq", "Lord of Destruction", false},
    {"d2xmusic", "d2xmusic.mpq", "Expansion music", false},
    {"d2xtalk", "d2xtalk.mpq", "Expansion speech", false},
    {"patch_d2", "Patch_D2.mpq", "Patch", false},
    {"d2video", "d2video.mpq", "Cutscene videos", true},
    {"d2xvideo", "d2xvideo.mpq", "Expansion videos", true},
};
const char* const kPartSuffix = ".part";

int FindFile(const std::string&) { return -1; }
FileState CheckArchive(const std::string&, int64_t*) { return FileState::Whole; }
FileState CheckFile(const std::string&, int, int64_t*) { return FileState::Whole; }
bool HasAllFiles(const std::string&) { return true; }

}  // namespace PhoneSetup

#endif  // !defined(_WIN32)
