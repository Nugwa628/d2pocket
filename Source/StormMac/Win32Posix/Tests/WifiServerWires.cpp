// The system's sockets for WifiServerBed.h, which can't have their header beside the game's own.
#include "Source/StormMac/Win32Posix/Tests/WifiServerWires.h"

#include <errno.h>
#include <net/if.h>
#include <poll.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <unistd.h>

namespace Bed::Wires {

bool Pair(int* pnSockets) { return socketpair(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC, 0, pnSockets) == 0; }

bool Send(int nSocket, const void* p, size_t n) { return nSocket >= 0 && send(nSocket, p, n, MSG_NOSIGNAL) == ssize_t(n); }

long Receive(int nSocket, void* p, size_t n, bool bWait) {
    const ssize_t nGot = recv(nSocket, p, n, bWait ? 0 : MSG_DONTWAIT);
    return nGot < 0 && (errno == EAGAIN || errno == EINTR) ? -1 : nGot < 0 ? 0 : long(nGot);
}

bool Wait(int nSocket, int nOther, int nMs) {
    pollfd a[2] = {{nSocket, POLLIN, 0}, {nOther, POLLIN, 0}};
    return poll(a, 2, nMs) > 0 && a[0].revents;
}

int Inherited(int nSocket) { return dup(nSocket); }

bool RaiseLoopback() {
    ifreq t{};
    strcpy(t.ifr_name, "lo");
    const int n = socket(AF_INET, SOCK_DGRAM | SOCK_CLOEXEC, 0);
    bool b = ioctl(n, SIOCGIFFLAGS, &t) == 0;
    if (b && !(t.ifr_flags & IFF_UP)) {
        t.ifr_flags |= IFF_UP;
        b = ioctl(n, SIOCSIFFLAGS, &t) == 0;
    }
    close(n);
    return b;
}

}  // namespace Bed::Wires
