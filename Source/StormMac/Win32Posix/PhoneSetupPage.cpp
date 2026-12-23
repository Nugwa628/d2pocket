// PhoneSetup: the page the PC's browser gets (PhoneSetup.h).
// The build looks for the next include to leave d2_platform.h out of this unit (_reads_host in cmake/*-modern.cmake):
// its Winsock names clash with the host's sockets.
#if 0
#include "Source/StormMac/Win32Posix/Win32PosixHost.h"
#endif
#if !defined(_WIN32)

#include "Source/StormMac/Win32Posix/PhoneSetup.h"

namespace PhoneSetup {

const char* const kPage = "<!doctype html><title>D2Pocket</title>";

}  // namespace PhoneSetup

#endif  // !defined(_WIN32)
