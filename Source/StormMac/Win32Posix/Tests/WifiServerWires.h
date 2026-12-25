// The system's sockets for WifiServerBed.h.
#pragma once

#include <stddef.h>

namespace Bed::Wires {

bool Pair(int* pnSockets);  // two ends that keep messages apart
bool Send(int nSocket, const void* p, size_t n);
long Receive(int nSocket, void* p, size_t n, bool bWait);  // -1: nothing yet; 0: the other end is gone
bool Wait(int nSocket, int nOther, int nMs);                // until one of them has something; whether it is the first
int Inherited(int nSocket);  // stays open in the next program
bool RaiseLoopback();

}  // namespace Bed::Wires
