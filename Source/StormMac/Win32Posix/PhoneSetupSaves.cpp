// PhoneSetup: the characters (PhoneSetup.h).
// The build looks for the next include to leave d2_platform.h out of this unit (_reads_host in cmake/*-modern.cmake):
// its Winsock names clash with the host's sockets.
#if 0
#include "Source/StormMac/Win32Posix/Win32PosixHost.h"
#endif
#if !defined(_WIN32)

#include "Source/StormMac/Win32Posix/PhoneSetup.h"

namespace PhoneSetup {

bool IsCharacterName(const std::string&) { return false; }
std::vector<Character> ListCharacters(const std::string&) { return {}; }
bool MakeBackup(const std::string&, int64_t, std::string*) { return false; }
ImportResult ImportCharacter(const std::string&, const std::string&, const std::string&, const std::vector<SaveFile>&,
                             bool) {
    return ImportResult::Failed;
}

}  // namespace PhoneSetup

#endif  // !defined(_WIN32)
