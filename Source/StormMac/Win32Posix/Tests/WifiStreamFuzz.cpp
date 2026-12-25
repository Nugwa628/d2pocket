// Wi-Fi play: fuzzes the stream readers (WifiStream.h). Our unpacker against the game's, and any cut gives the same.
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

#include "Source/StormMac/Win32Posix/WifiLimits.h"
#include "Source/StormMac/Win32Posix/WifiStream.h"

namespace Fog::Src::D2Net {
void SentPacketLogClear();
int32_t DecompressPacket(char* pBuffer, uint32_t nBufferSize, char* pBytes, uint32_t nBytesSize);
}

using namespace Win32Posix::Wifi;
using Bytes = std::vector<uint8_t>;

namespace {

#define MUST(bCondition) ((bCondition) ? (void)0 : (fprintf(stderr, "broken: %s\n", #bCondition), abort()))

struct Out {
    Bytes aPassed, aMessages;
    bool bFine = true, bEnd = false;
    const char* szWhy = nullptr;
    uint32_t nDropped = 0;
    Phase ePhase{};
    bool operator==(const Out& o) const {
        return aPassed == o.aPassed && aMessages == o.aMessages && bFine == o.bFine && bEnd == o.bEnd && szWhy == o.szWhy && nDropped == o.nDropped && ePhase == o.ePhase;
    }
};

// Pieces of nPiece bytes, each in a block of its own.
template <class Take> void Feed(const Bytes& a, size_t nPiece, Out* pt, Take fnTake) {
    for (size_t nAt = 0; nAt < a.size(); nAt += nPiece) {
        const Bytes aPiece(a.begin() + ptrdiff_t(nAt), a.begin() + ptrdiff_t(std::min(a.size(), nAt + nPiece)));
        const size_t nBefore = pt->aPassed.size();
        const bool bNow = fnTake(aPiece.data(), aPiece.size());
        MUST(pt->bFine || (!bNow && pt->aPassed.size() == nBefore));
        pt->bFine = bNow;
    }
}

void Append(Bytes* pa, const uint8_t* p, size_t n) { pa->insert(pa->end(), p, p + n); }

// nTurn: after so many bytes the pause begins or ends, also inside a message; 0: never.
Out ReadClient(const Bytes& a, size_t nPiece, ClientStream::Who eWho, bool bPaused, size_t nTurn) {
    Out t;
    ClientStream tStream(eWho, {"Bram", 3});
    tStream.SetPaused(bPaused);
    const auto fnTake = [&](const uint8_t* p, size_t n) {
        return tStream.Take(p, n, [&](const uint8_t* q, size_t m) {
            MUST(!bPaused || q[0] >= 0x67);
            MUST(m > 0 && m <= kMostGameMessage);
            MUST(ClientMessageSize(q[0]) == int(m) || ClientMessageSize(q[0]) == -1);
            MUST(!t.aPassed.empty() || q[0] == (eWho == ClientStream::Who::Host ? 0x67 : 0x68));
            MUST(q[0] != 0x66 && q[0] != 0x6C && q[0] < 0x6E);
            Append(&t.aPassed, q, m);
        });
    };
    for (size_t nAt = 0; nAt < a.size(); nAt += nTurn) {
        nTurn = nTurn ? nTurn : a.size();
        Feed(Bytes(a.begin() + ptrdiff_t(nAt), a.begin() + ptrdiff_t(std::min(a.size(), nAt + nTurn))), nPiece, &t, fnTake);
        bPaused = !bPaused;
        tStream.SetPaused(bPaused);
    }
    t.szWhy = tStream.Why();
    t.bEnd = tStream.IsWhole();
    MUST(!t.szWhy || (!t.bEnd && tStream.Room() == 0));
    t.nDropped = tStream.Dropped();
    t.ePhase = tStream.Now();
    if (t.nDropped == 0)
        MUST(std::equal(t.aPassed.begin(), t.aPassed.end(), a.begin()));
    return t;
}

Out ReadServer(const Bytes& a, size_t nPiece) {
    Out t;
    ServerStream tStream;
    Bytes aInside;
    const Pass fnMessage = [&](const uint8_t* p, size_t n) {
        MUST(n > 0 && n <= 0x200 && p[0] < 0xB2 && p[0] != 0xA6 && p[0] != 0xAE);
        MUST(ServerMessageSize(p[0]) == int(n) || ServerMessageSize(p[0]) == -1);
        Append(&t.aMessages, p, n);
        Append(&aInside, p, n);
    };
    const Pass fnPass = [&](const uint8_t* p, size_t n) {
        if (!t.aPassed.empty() && n > 1) {
            const uint32_t nHead = p[0] < 0xF0 ? 1 : 2;
            char aPlain[0x1000];
            Bytes aFrame(p, p + n);
            const int nPlain = Fog::Src::D2Net::DecompressPacket(aPlain, sizeof aPlain, reinterpret_cast<char*>(aFrame.data()) + nHead, uint32_t(n) - nHead);
            MUST(nPlain == int(aInside.size()) && memcmp(aPlain, aInside.data(), aInside.size()) == 0);
        }
        aInside.clear();
        Append(&t.aPassed, p, n);
    };
    Feed(a, nPiece, &t, [&](const uint8_t* p, size_t n) { return tStream.Take(p, n, fnPass, fnMessage); });
    t.bEnd = tStream.End(fnPass, fnMessage);
    t.szWhy = tStream.Why();
    MUST(std::equal(t.aPassed.begin(), t.aPassed.end(), a.begin()));
    MUST(!t.bEnd || t.aPassed.size() == a.size());
    return t;
}

}  // namespace

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* p, size_t n) {
    static const bool s_bReady = (Fog::Src::D2Net::SentPacketLogClear(), true);  // builds the game's tables
    if (n < 2 || !s_bReady)
        return 0;
    const uint8_t nHow = p[0];
    const size_t nPiece = 1 + p[1] % 64;
    Bytes a(p + 2, p + n);
    if (nHow & 1) {
        if (nHow & 2)
            a.insert(a.begin(), {0xAF, 1});
        MUST(ReadServer(a, a.size() + 1) == ReadServer(a, nPiece));
        return 0;
    }
    const auto eWho = nHow & 4 ? ClientStream::Who::Host : ClientStream::Who::Guest;
    if (nHow & 2) {
        // Past the logon, into the game.
        Bytes aBefore(eWho == ClientStream::Who::Host ? 46 : 37);
        aBefore[0] = eWho == ClientStream::Who::Host ? 0x67 : 0x68;
        aBefore[eWho == ClientStream::Who::Host ? 0x12 : 7] = 3;
        if (eWho == ClientStream::Who::Guest) {
            aBefore[5] = 1;
            aBefore[8] = 14;
        }
        memcpy(&aBefore[0x15], "Bram", 4);
        aBefore.push_back(0x6B);
        a.insert(a.begin(), aBefore.begin(), aBefore.end());
    }
    const size_t nTurn = nHow & 16 ? 1 + p[1] : 0;
    MUST(ReadClient(a, a.size() + 1, eWho, nHow & 8, nTurn) == ReadClient(a, nPiece, eWho, nHow & 8, nTurn));
    return 0;
}
