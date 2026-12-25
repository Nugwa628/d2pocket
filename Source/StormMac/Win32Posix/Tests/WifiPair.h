// Wi-Fi play: two ends of an encrypted connection in one process, for tests and the fuzzer; a stranger in the middle is a function.
#pragma once

#if D2_WIFI_PLAY

#include <algorithm>
#include <cstdint>
#include <deque>
#include <functional>
#include <memory>
#include <vector>

#include "Source/StormMac/Win32Posix/WifiTls.h"

namespace Win32Posix::Wifi::Tls {

struct Wire {
    std::deque<uint8_t> aBytes;
    bool bEnded = false;
};

struct MemoryIo : Io {
    Wire& tIn;
    Wire& tOut;
    std::function<void(std::vector<uint8_t>&)> fnOut;
    MemoryIo(Wire& tFrom, Wire& tTo) : tIn(tFrom), tOut(tTo) {}
    int Recv(uint8_t* p, size_t n) override {
        if (tIn.aBytes.empty())
            return tIn.bEnded ? 0 : -1;
        n = std::min(n, tIn.aBytes.size());
        std::copy_n(tIn.aBytes.begin(), n, p);
        tIn.aBytes.erase(tIn.aBytes.begin(), tIn.aBytes.begin() + ptrdiff_t(n));
        return int(n);
    }
    int Send(const uint8_t* p, size_t n) override {
        std::vector<uint8_t> a(p, p + n);
        if (fnOut)
            fnOut(a);
        tOut.aBytes.insert(tOut.aBytes.end(), a.begin(), a.end());
        return int(n);
    }
};

struct Pair {
    Wire tToHost, tToGuest;
    MemoryIo tHostIo{tToHost, tToGuest}, tGuestIo{tToGuest, tToHost};
    std::unique_ptr<Channel> pHost, pGuest;

    // Until neither can go on.
    void Run() {
        using Step = Channel::Step;
        for (int nIdle = 0; nIdle < 2;) {
            const Step eGuest = pGuest ? pGuest->Handshake() : Step::Failed;
            const Step eHost = pHost ? pHost->Handshake() : Step::Failed;
            tToHost.bEnded |= eGuest == Step::Failed;
            tToGuest.bEnded |= eHost == Step::Failed;
            nIdle = eGuest != Step::More && eHost != Step::More ? nIdle + 1 : 0;
        }
    }
    bool AreBothIn() const { return pHost && pGuest && pHost->Done() && pGuest->Done(); }
};

}  // namespace Win32Posix::Wifi::Tls

#endif
