// Throws broken bytes at every reader of WifiWire.h and WifiBundle.h (libFuzzer). D2_WIFI_FUZZ names one of kReaders alone.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <algorithm>
#include <memory>

#include "Source/StormMac/Win32Posix/Tests/WifiSamples.h"

using namespace WifiSamples;
using namespace Wire;

extern "C" size_t LLVMFuzzerMutate(uint8_t* pData, size_t nSize, size_t nMaxSize);

namespace {

void Must(bool b, const char* szWhat) {
    if (!b) {
        fprintf(stderr, "broken promise: %s\n", szWhat);
        abort();
    }
}

// A copy of exactly this size, so that one byte too far is noticed.
struct Exact {
    std::unique_ptr<uint8_t[]> p;
    size_t n;
    Exact(const uint8_t* pFrom, size_t nFrom) : p(new uint8_t[nFrom]), n(nFrom) { std::copy(pFrom, pFrom + nFrom, p.get()); }
};

// What was read must write the same bytes again.
template <class T> void Message(const uint8_t* p, size_t n) {
    T t;
    if (Read(p, n, &t)) {
        Bytes a;
        Must(Write(t, &a) && a.size() == n + kFrameHead && std::equal(p, p + n, a.begin() + kFrameHead), "there and back");
    }
}

template <class T> void Collecting(const uint8_t* p, size_t n) {
    T t;
    const Reading eReading = Read(p, n, &t);
    if (eReading == Reading::Good) {
        Bytes a;
        Must(Write(t, &a) && a.size() <= n + kFrameHead, "collect there");
        Must(Read(a.data() + kFrameHead, a.size() - kFrameHead, &t) == Reading::Good, "and back");
        Bytes aAgain;
        Must(Write(t, &aAgain) && aAgain == a, "the same");
    }
    Must(eReading != Reading::Newer || (n >= 1 && (p[0] != 0 || (n >= 2 && p[1] > 2))), "newer for a reason");
}

void Content(Kind eKind, const uint8_t* p, size_t n) {
    switch (eKind) {
        case Kind::Hello: return Message<Hello>(p, n);
        case Kind::Answer: return Message<Answer>(p, n);
        case Kind::Seat: return Message<SeatGiven>(p, n);
        case Kind::Ready: return Message<Ready>(p, n);
        case Kind::Bundle: return Message<BundleHead>(p, n);
        case Kind::Written: return Message<Written>(p, n);
        case Kind::Failed: return Message<Failed>(p, n);
        case Kind::AllConfirmed: return Message<AllConfirmed>(p, n);
        case Kind::AskSave: return Message<AskSave>(p, n);
        case Kind::Saved: return Message<Saved>(p, n);
        case Kind::Away: return Message<Away>(p, n);
        case Kind::Back: return Message<Back>(p, n);
        case Kind::Notice: return Message<Notice>(p, n);
        case Kind::Ended: return Message<Ended>(p, n);
        case Kind::Alive: return Message<Alive>(p, n);
        case Kind::CollectAsk: return Collecting<CollectAsk>(p, n);
        case Kind::CollectAnswer: return Collecting<CollectAnswer>(p, n);
        case Kind::CollectDone: return Collecting<CollectDone>(p, n);
        case Kind::Engine:
        case Kind::Piece: return;
    }
}

void ReadPlain(const uint8_t* p, size_t n) {
    Plain t;
    uint8_t a[kPlainSize];
    if (n >= kPlainSize && Read(p, &t)) {
        Write(t, a);
        Must(memcmp(a, p, kPlainSize) == 0, "plain");
    }
}

// First byte: which kind. The rest is its content.
void ReadMessage(const uint8_t* p, size_t n) {
    static constexpr Kind kAll[] = {Kind::CollectAsk, Kind::CollectAnswer, Kind::CollectDone, Kind::Hello, Kind::Answer, Kind::Seat, Kind::Ready,
                                    Kind::Bundle, Kind::Written, Kind::Failed, Kind::AllConfirmed, Kind::AskSave, Kind::Saved, Kind::Away, Kind::Back,
                                    Kind::Notice, Kind::Ended, Kind::Alive};
    if (n >= 1) {
        const Exact t(p + 1, n - 1);
        Content(kAll[p[0] % (sizeof kAll / sizeof kAll[0])], t.p.get(), t.n);
    }
}

// First byte: side, phase, and how the rest is cut. The same bytes in one go must give the same frames.
void ReadFrames(const uint8_t* p, size_t n) {
    if (n < 1) {
        return;
    }
    const auto Run = [&](size_t nStep) {
        Frames t((p[0] & 1) ? Side::Host : Side::Guest);
        t.SetStage((Stage)(p[0] >> 1 & 3));
        Bytes aAll;
        for (size_t nAt = 1; nAt < n; nAt += nStep) {
            const uint8_t* pPart = p + nAt;
            size_t nPart = std::min(nStep, n - nAt);
            Frames::Got eGot;
            while ((eGot = t.Add(&pPart, &nPart)) == Frames::Got::Frame) {
                Must((int)t.Content().size() <= Most(t.Is(), (p[0] & 1) ? Side::Host : Side::Guest, (Stage)(p[0] >> 1 & 3)), "size of a frame");
                Content(t.Is(), t.Content().data(), t.Content().size());
                aAll.push_back((uint8_t)t.Is());
                aAll.insert(aAll.end(), t.Content().begin(), t.Content().end());
            }
            if (eGot == Frames::Got::Broken) {
                aAll.push_back(0);
                break;
            }
            Must(nPart == 0, "everything taken");
        }
        return aAll;
    };
    Must(Run(n) == Run(1 + (p[0] >> 3)), "cut or not");
}

void ReadBundle(const uint8_t* p, size_t n) {
    const Exact tExact(p, n);
    Bundle t;
    if (Unpack(tExact.p.get(), n, &t) == Reading::Good) {
        Bytes a;
        Must(Pack(&t, &a) && a.size() <= n, "pack again");
        Must(a.size() != n || std::equal(a.begin(), a.end(), p), "bundle there and back");
    }
}

// First three bytes: the size announced. Then, one byte each, sizes of pieces.
void ReadPieces(const uint8_t* p, size_t n) {
    if (n < 3) {
        return;
    }
    Pieces t;
    const size_t nAll = p[0] | p[1] << 8 | p[2] << 16;
    Must(t.Begin(nAll) == (nAll >= 1 && nAll <= kMostPacked), "begin");
    static const Bytes s_aPiece(kBundlePiece + 1, 7);
    size_t nSum = 0;
    for (size_t i = 3; i < n; i++) {
        const size_t nPiece = p[i] & 1 ? kBundlePiece : nAll % kBundlePiece + (p[i] >> 1) % 3;
        nSum += nPiece;
        if (!t.Add(s_aPiece.data(), std::min(nPiece, s_aPiece.size()))) {
            Must(t.Take().empty(), "nothing after a wrong piece");
            return;
        }
        Must(t.IsWhole() == (nSum == nAll) && nSum <= nAll, "whole only at the end");
    }
}

struct Reader {
    const char* szName;
    void (*fnRead)(const uint8_t*, size_t);
};
constexpr Reader kReaders[] = {{"plain", ReadPlain}, {"message", ReadMessage}, {"frames", ReadFrames}, {"bundle", ReadBundle}, {"pieces", ReadPieces}};
constexpr size_t kReaderCount = sizeof kReaders / sizeof kReaders[0];

int OnlyReader() {
    const char* const sz = getenv("D2_WIFI_FUZZ");
    for (size_t i = 0; sz && i < kReaderCount; i++) {
        if (strcmp(sz, kReaders[i].szName) == 0) {
            return (int)i;
        }
    }
    Must(!sz, "D2_WIFI_FUZZ names a reader");
    return -1;
}

int Which(uint8_t n) {
    static const int s_nOnly = OnlyReader();
    return s_nOnly >= 0 ? s_nOnly : n % (int)kReaderCount;
}

template <class T> Bytes Framed(const T& t) {
    Bytes a;
    Must(Write(t, &a), "sample");
    return a;
}

Bytes Sample(int nReader, unsigned nSeed) {
    Bytes a;
    if (nReader == 0) {
        a.resize(kPlainSize);
        Write(Plain{}, a.data());
    } else if (nReader == 1 || nReader == 2) {
        const Bytes aSamples[] = {Framed(ACollectAsk()), Framed(ACollectAnswer()), Framed(ACollectDone()), Framed(AHello()), Framed(AnAnswer()), Framed(ASeat()),
                                  Framed(Ready{}), Framed(BundleHead{1, 9000}), Framed(Written{1}), Framed(Failed{}), Framed(AllConfirmed{}), Framed(AskSave{}),
                                  Framed(Saved{}), Framed(Away{9, true}), Framed(Back{}), Framed(Notice{Notice::Left, "Bram"}), Framed(Ended{}), Framed(Alive{})};
        const unsigned nSample = nSeed % 18;
        a = aSamples[nSample];
        if (nReader == 1) {
            a.erase(a.begin(), a.begin() + kFrameHead);
            a.insert(a.begin(), (uint8_t)nSample);
        } else {
            a.insert(a.begin(), (uint8_t)(nSeed >> 8));
        }
    } else if (nReader == 3) {
        const StashKind eStash = (StashKind)(nSeed % 3);
        Bundle t = ABundle(eStash, 1 + nSeed % 300, eStash == StashKind::Whole ? 1 + (nSeed >> 8) % 300 : 0);
        Must(Pack(&t, &a), "sample bundle");
    } else {
        a = {0x10, 0x27, 0x00, 1, 0, 1, 0};
    }
    return a;
}

}  // namespace

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* p, size_t n) {
    if (n >= 1) {
        const Exact t(p + 1, n - 1);
        kReaders[Which(p[0])].fnRead(t.p.get(), t.n);
    }
    return 0;
}

// Now and then a good sample, and a bundle's prints made right again, or nothing gets past them.
extern "C" size_t LLVMFuzzerCustomMutator(uint8_t* p, size_t nSize, size_t nMax, unsigned nSeed) {
    const int nReader = Which(nSize ? p[0] : (uint8_t)(nSeed >> 3));
    if (nSize < 2 || nSeed % 16 == 0) {
        const int nNew = Which((uint8_t)(nSeed >> 4));
        const Bytes a = Sample(nNew, nSeed >> 7);
        if (a.size() + 1 <= nMax) {
            p[0] = (uint8_t)nNew;
            std::copy(a.begin(), a.end(), p + 1);
            nSize = a.size() + 1;
        }
    }
    nSize = LLVMFuzzerMutate(p, nSize, nMax);
    const size_t nBundle = nSize - 1;
    if (nReader == 3 && nSize > 1 + kBundleHead + 32 && nSeed % 8 != 1) {
        uint8_t* const pBundle = p + 1;
        const auto U32 = [&](size_t nAt) { return (size_t)(pBundle[nAt] | pBundle[nAt + 1] << 8 | pBundle[nAt + 2] << 16 | (uint32_t)pBundle[nAt + 3] << 24); };
        const size_t nStash = U32(36);
        if (nSeed % 8 != 2 && pBundle[32] == 1 && nStash > 0 && nStash + kBundleHead + 32 < nBundle) {
            const Print tStash = PrintOf(pBundle + nBundle - 32 - nStash, nStash);
            std::copy(tStash.begin(), tStash.end(), pBundle + 40);
        }
        const Print tAll = PrintOf(pBundle, nBundle - 32);
        std::copy(tAll.begin(), tAll.end(), pBundle + nBundle - 32);
    }
    return nSize;
}
