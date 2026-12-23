// PhoneSetup: the HTTP server, the PIN and the token, and the state (PhoneSetup.h).
// The build looks for the next include to leave d2_platform.h out of this unit (_reads_host in cmake/*-modern.cmake):
// its Winsock names clash with the host's sockets.
#if 0
#include "Source/StormMac/Win32Posix/Win32PosixHost.h"
#endif
#if !defined(_WIN32)

#include "Source/StormMac/Win32Posix/PhoneSetup.h"

namespace PhoneSetup {

struct Server::Impl {
    Status tStatus;
};

Server::Server() : m_pImpl(new Impl) {}
Server::~Server() {}
bool Server::Start(const Config&) { return false; }
void Server::Stop() {}
void Server::SetForeground(bool) {}
void Server::Cancel() {}
void Server::SendAgain() {}
Status Server::GetStatus() { return m_pImpl->tStatus; }

}  // namespace PhoneSetup

#endif  // !defined(_WIN32)
