// Wi-Fi play: fuzzes the encrypted connection (WifiTls.h), one end under test, the other a real one whose messages are spoiled.
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

#include <psa/crypto.h>

#include "Source/StormMac/Win32Posix/Tests/WifiPair.h"

namespace Win32Posix::Wifi::Tls {
namespace {

struct Input {
    const uint8_t* p;
    size_t n;
    uint8_t Byte() { return n > 0 ? (n--, *p++) : uint8_t(0); }
    uint16_t Word() {
        const int nHigh = Byte();
        return uint16_t(nHigh << 8 | Byte());
    }
};

struct Spoil {
    uint8_t nMessage, nHow;
    uint16_t nAt;
    uint8_t nWhat, nLength;
};

uint64_t g_nRandom = 1;
Secret g_tSecret;
bool g_bPeerRuns = false;
std::vector<Spoil> g_aPlain;
int g_nPlain = 0;
struct Reached {
    long nOpened, nPeerDone, nRead;
};
Reached g_aReached[2][5];
long g_nRuns, g_aEnded[2][5][32];

void Apply(std::vector<uint8_t>& a, const Spoil& t) {
    if (a.empty())
        return;
    const size_t nAt = t.nAt % a.size(), nEnd = std::min(a.size(), nAt + t.nLength);
    const auto tAt = a.begin() + ptrdiff_t(nAt), tEnd = a.begin() + ptrdiff_t(nEnd);
    switch (t.nHow % 6) {
    case 0: *tAt ^= uint8_t(1 << (t.nWhat & 7)); break;
    case 1: *tAt = t.nWhat; break;
    case 2: a.resize(nAt); break;
    case 3: a.insert(tAt, t.nLength, t.nWhat); break;
    case 4: a.erase(tAt, tEnd); break;
    case 5: std::fill(tAt, tEnd, t.nWhat); break;
    }
}

// Keeps the record's own length right, so that the change reaches the parsers behind it.
void FixRecord(std::vector<uint8_t>& a) {
    if (a.size() > 5) {
        a[3] = uint8_t((a.size() - 5) >> 8);
        a[4] = uint8_t(a.size() - 5);
    }
}

void Report() {
    printf("runs %ld\n", g_nRuns);
    for (int nHost = 0; nHost < 2; nHost++)
        for (int nEntry = 1; nEntry < 5; nEntry++) {
            const Reached& t = g_aReached[nHost][nEntry];
            printf("%s, entry %d, opened %ld, the peer too %ld, read data %ld, ended in state:", nHost ? "host" : "guest", nEntry, t.nOpened, t.nPeerDone, t.nRead);
            for (int nState = 0; nState < 32; nState++)
                if (g_aEnded[nHost][nEntry][nState])
                    printf(" %d:%ld", nState, g_aEnded[nHost][nEntry][nState]);
            puts("");
        }
}

void RunOne(const uint8_t* pBytes, size_t nBytes) {
    Input tInput{pBytes, nBytes};
    const uint8_t nKind = tInput.Byte();
    const Entry eEntry = Entry(1 + (nKind & 3));
    const bool bTestHost = nKind & 4, bRaw = (nKind & 0x18) == 0x18, bRightPin = nKind & 0x20;
    // A recorded handshake has to meet other random numbers, as it would in life.
    g_nRandom = uint64_t(1 + tInput.Byte() + (bRaw ? 1000 : 0));
    g_aPlain.clear();
    g_nPlain = 0;
    std::vector<Spoil> aWire;
    for (int n = bRaw ? 0 : tInput.Byte() % 5; n > 0; n--) {
        const uint8_t nMessage = tInput.Byte();
        Spoil t;
        t.nMessage = nMessage & 0x7F;
        t.nHow = tInput.Byte();
        t.nAt = tInput.Word();
        t.nWhat = tInput.Byte();
        t.nLength = tInput.Byte();
        (nMessage & 0x80 ? g_aPlain : aWire).push_back(t);
    }

    Pair tPair;
    HostSide tHost;
    tHost.eEntry = eEntry;
    tHost.sPin = "4711";
    bool bCounted = false;
    tHost.fnCountTry = [&] { return bCounted = true; };
    tHost.fnFind = [&](Entry eAsked, const std::array<uint8_t, 16>& aId, std::array<uint8_t, 32>* paKey) { return eAsked == eEntry && aId == g_tSecret.aId && (*paKey = g_tSecret.aKey, true); };
    int nWire = 0;
    (bTestHost ? tPair.tGuestIo : tPair.tHostIo).fnOut = [&](std::vector<uint8_t>& a) {
        if (g_nPlain)
            return;
        for (const Spoil& t : aWire)
            if (t.nMessage % 6 == nWire) {
                Apply(a, t);
                if (!(t.nMessage & 0x40))
                    FixRecord(a);
            }
        nWire++;
    };
    if (bTestHost || !bRaw)
        tPair.pHost = Channel::ForHost(tHost, tPair.tHostIo);
    if (!bTestHost || !bRaw)
        tPair.pGuest = Channel::ForGuest({eEntry, bRightPin || bRaw ? "4711" : "4712", g_tSecret}, tPair.tGuestIo);
    Channel& tMine = bTestHost ? *tPair.pHost : *tPair.pGuest;
    Channel* pPeer = (bTestHost ? tPair.pGuest : tPair.pHost).get();
    Wire& tToMine = bTestHost ? tPair.tToHost : tPair.tToGuest;
    if (bRaw) {
        tToMine.aBytes.assign(tInput.p, tInput.p + tInput.n);
        tToMine.bEnded = true;
    }

    using Step = Channel::Step;
    Step eMine = Step::More;
    for (int nIdle = 0; nIdle < 2 && !tMine.Done() && eMine != Step::Failed;) {
        Step ePeer = Step::Failed;
        if (pPeer) {
            g_bPeerRuns = true;
            ePeer = pPeer->Handshake();
            g_bPeerRuns = false;
            tToMine.bEnded |= ePeer == Step::Failed;
        }
        eMine = tMine.Handshake();
        nIdle = eMine != Step::More && ePeer != Step::More ? nIdle + 1 : 0;
    }
    g_nRuns++;
    g_aEnded[bTestHost][int(eEntry)][tMine.StateForTest() & 31]++;
    if (!tMine.Done())
        return;
    Reached& tReached = g_aReached[bTestHost][int(eEntry)];
    tReached.nOpened++;
    // Never without the PIN, never without counting the try, never for a recording.
    if (bRaw || (eEntry == Entry::Pin && (!bRightPin || (bTestHost && !bCounted))))
        abort();
    g_bPeerRuns = true;
    while (pPeer && pPeer->Handshake() == Step::More) {}
    g_bPeerRuns = false;
    if (pPeer && pPeer->Done()) {
        tReached.nPeerDone++;
        g_bPeerRuns = true;
        for (int i = 0; i < 3; i++)
            pPeer->Write(pBytes, std::min<size_t>(nBytes, 600));
        g_bPeerRuns = false;
    }
    tToMine.aBytes.insert(tToMine.aBytes.end(), tInput.p, tInput.p + tInput.n);
    uint8_t aPiece[700] = {};
    int nPieces = 0;
    while (nPieces < 50 && tMine.Read(aPiece, sizeof aPiece) > 0)
        nPieces++;
    tReached.nRead += nPieces > 0;
    tMine.Write(aPiece, 100);
    tMine.Close();
}

}  // namespace
}  // namespace Win32Posix::Wifi::Tls

using namespace Win32Posix::Wifi::Tls;

// The same numbers for the same input, so that a finding can be repeated.
extern "C" psa_status_t mbedtls_psa_external_get_random(mbedtls_psa_external_random_context_t*, uint8_t* p, size_t n, size_t* pnDone) {
    for (size_t i = 0; i < n; i++) {
        g_nRandom = g_nRandom * 6364136223846793005u + 1442695040888963407u;
        p[i] = uint8_t(g_nRandom >> 56);
    }
    *pnDone = n;
    return PSA_SUCCESS;
}

extern "C" psa_status_t __real_psa_aead_encrypt(mbedtls_svc_key_id_t, psa_algorithm_t, const uint8_t*, size_t, const uint8_t*, size_t, const uint8_t*, size_t, uint8_t*, size_t, size_t*);

// Linked with -Wl,--wrap=psa_aead_encrypt: the peer's messages are spoiled before they are sealed, their length kept.
extern "C" psa_status_t __wrap_psa_aead_encrypt(mbedtls_svc_key_id_t tKey, psa_algorithm_t eAlgorithm, const uint8_t* pNonce, size_t nNonce, const uint8_t* pExtra, size_t nExtra,
                                                const uint8_t* p, size_t n, uint8_t* pOut, size_t nOut, size_t* pnDone) {
    std::vector<uint8_t> a(p, p + n);
    if (g_bPeerRuns) {
        for (const Spoil& t : g_aPlain)
            if (t.nMessage % 6 == g_nPlain) {
                Apply(a, t);
                a.resize(n);
            }
        g_nPlain++;
    }
    return __real_psa_aead_encrypt(tKey, eAlgorithm, pNonce, nNonce, pExtra, nExtra, a.data(), n, pOut, nOut, pnDone);
}

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* p, size_t n) {
    static const bool s_bReady = [] {
        if (!StartCrypto())
            abort();
        g_tSecret = *NewSecret();
        return atexit(Report) == 0;
    }();
    if (!s_bReady)
        abort();
    RunOne(p, n);
    return 0;
}
