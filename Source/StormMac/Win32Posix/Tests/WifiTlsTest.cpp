// Wi-Fi play: the encrypted connection (WifiTls.h), both ends in memory. d2_wifi_tls_test GROUP [PART/PARTS]: one group, or a share of its tries.
#include <cstdio>
#include <cstring>
#include <map>
#include <string>
#include <thread>
#include <vector>

#include <mbedtls/ssl.h>
#include <psa/crypto.h>

#include "Source/StormMac/Win32Posix/Tests/WifiEmpty.h"
#include "Source/StormMac/Win32Posix/Tests/WifiHeap.h"
#include "Source/StormMac/Win32Posix/Tests/WifiPair.h"

using namespace std::chrono_literals;

namespace Win32Posix::Wifi::Tls {
namespace {

using Bytes = std::vector<uint8_t>;
using Step = Channel::Step;

constexpr Entry kAll[] = {Entry::Pin, Entry::Again, Entry::Collect, Entry::HostAsks};
constexpr const char* kNames[] = {"", "PIN", "again", "collect", "host asks"};
size_t g_nPart = 0, g_nParts = 1;

struct Bed {
    Secret tSecret = *NewSecret();
    int nCounted = 0;
    HostSide Host(Entry eEntry) {
        HostSide t;
        t.eEntry = eEntry;
        t.sPin = "4711";
        t.fnCountTry = [this] { return ++nCounted, true; };
        t.fnFind = [this, eEntry](Entry eAsked, const std::array<uint8_t, 16>& aId, std::array<uint8_t, 32>* paKey) {
            return eAsked == eEntry && aId == tSecret.aId && (*paKey = tSecret.aKey, true);
        };
        return t;
    }
    std::unique_ptr<Pair> Make(Entry eHost, GuestSide tGuest, Limits tLimits = {}) {
        auto p = std::make_unique<Pair>();
        p->pHost = Channel::ForHost(Host(eHost), p->tHostIo, tLimits);
        p->pGuest = Channel::ForGuest(std::move(tGuest), p->tGuestIo, tLimits);
        CHECK(p->pHost && p->pGuest);
        return p;
    }
    std::unique_ptr<Pair> Make(Entry eEntry, Limits tLimits = {}) { return Make(eEntry, {eEntry, "4711", tSecret}, tLimits); }
    std::unique_ptr<Pair> Open(Entry eEntry) {
        auto p = Make(eEntry);
        p->Run();
        CHECK(p->AreBothIn());
        return p;
    }
};

// A guest written straight against the library, for what an honest one never does.
struct RawGuest {
    Pair& tPair;
    mbedtls_ssl_config tConfig;
    mbedtls_ssl_context tSsl;

    RawGuest(Pair& t, const char* szPin) : RawGuest(t) {
        static const int kSuite[] = {MBEDTLS_TLS_ECJPAKE_WITH_AES_128_CCM_8, 0};
        mbedtls_ssl_conf_max_tls_version(&tConfig, MBEDTLS_SSL_VERSION_TLS1_2);
        mbedtls_ssl_conf_ciphersuites(&tConfig, kSuite);
        Begin();
        CHECK(mbedtls_ssl_set_hs_ecjpake_password(&tSsl, reinterpret_cast<const uint8_t*>(szPin), strlen(szPin)) == 0);
    }
    RawGuest(Pair& t, const Bytes& aKey, const Bytes& aId) : RawGuest(t) {
        static const int kSuite[] = {MBEDTLS_TLS1_3_AES_128_CCM_SHA256, 0};
        mbedtls_ssl_conf_min_tls_version(&tConfig, MBEDTLS_SSL_VERSION_TLS1_3);
        mbedtls_ssl_conf_ciphersuites(&tConfig, kSuite);
        mbedtls_ssl_conf_tls13_key_exchange_modes(&tConfig, MBEDTLS_SSL_TLS1_3_KEY_EXCHANGE_MODE_PSK_EPHEMERAL);
        CHECK(mbedtls_ssl_conf_psk(&tConfig, aKey.data(), aKey.size(), aId.data(), aId.size()) == 0);
        Begin();
    }
    RawGuest(const RawGuest&) = delete;
    ~RawGuest() {
        mbedtls_ssl_free(&tSsl);
        mbedtls_ssl_config_free(&tConfig);
    }

    bool Shake() {
        int nResult = 1;
        for (int i = 0; i < 100 && nResult != 0; i++) {
            nResult = mbedtls_ssl_handshake(&tSsl);
            while (tPair.pHost->Handshake() == Step::More) {}
            tPair.tToGuest.bEnded |= tPair.pHost->Why() != Fault::None;
            if (nResult != 0 && nResult != MBEDTLS_ERR_SSL_WANT_READ)
                break;
        }
        return tPair.pHost->Done();
    }

private:
    explicit RawGuest(Pair& t) : tPair(t) {
        mbedtls_ssl_init(&tSsl);
        mbedtls_ssl_config_init(&tConfig);
        CHECK(mbedtls_ssl_config_defaults(&tConfig, MBEDTLS_SSL_IS_CLIENT, MBEDTLS_SSL_TRANSPORT_STREAM, MBEDTLS_SSL_PRESET_DEFAULT) == 0);
    }
    void Begin() {
        CHECK(mbedtls_ssl_setup(&tSsl, &tConfig) == 0);
        mbedtls_ssl_set_bio(&tSsl, &tPair.tGuestIo,
            [](void* pIo, const uint8_t* pBytes, size_t n) { return static_cast<MemoryIo*>(pIo)->Send(pBytes, n); },
            [](void* pIo, uint8_t* pBytes, size_t n) {
                const int nGot = static_cast<MemoryIo*>(pIo)->Recv(pBytes, n);
                return nGot == -1 ? MBEDTLS_ERR_SSL_WANT_READ : nGot;
            }, nullptr);
    }
};

// What each side sent in a good handshake.
struct Tape {
    Bytes aGuest, aHost;
};

Tape Record(Bed& tBed, Entry eEntry) {
    Tape t;
    auto p = tBed.Make(eEntry);
    p->tGuestIo.fnOut = [&](Bytes& a) { t.aGuest.insert(t.aGuest.end(), a.begin(), a.end()); };
    p->tHostIo.fnOut = [&](Bytes& a) { t.aHost.insert(t.aHost.end(), a.begin(), a.end()); };
    p->Run();
    CHECK(p->AreBothIn());
    return t;
}

// ---- who gets in ----

void TestDoors() {
    Bed tBed;
    for (const Entry eEntry : kAll) {
        auto p = tBed.Open(eEntry);
        if (eEntry == Entry::Again || eEntry == Entry::Collect)
            CHECK(p->pHost->SecretId() == tBed.tSecret.aId);
        // Both ways, in one piece larger than a record.
        Bytes aSent(40000), aGot;
        CHECK(Random(aSent.data(), aSent.size()));
        for (Channel* pFrom : {p->pHost.get(), p->pGuest.get()}) {
            Channel* pTo = pFrom == p->pHost.get() ? p->pGuest.get() : p->pHost.get();
            for (size_t nAt = 0; nAt < aSent.size();) {
                const int n = pFrom->Write(aSent.data() + nAt, aSent.size() - nAt);
                CHECK(n > 0);
                if (n <= 0)
                    return;
                nAt += size_t(n);
            }
            aGot.clear();
            uint8_t aPiece[3000];
            for (int n; (n = pTo->Read(aPiece, sizeof aPiece)) > 0;)
                aGot.insert(aGot.end(), aPiece, aPiece + n);
            CHECK(aGot == aSent && pTo->Why() == Fault::None);
        }
    }
    // Nothing goes through before the handshake is over.
    auto p = tBed.Make(Entry::Pin);
    uint8_t aFew[4] = {};
    CHECK(p->pGuest->Write(aFew, 4) == -1 && p->pHost->Read(aFew, 4) == -1 && p->tToHost.aBytes.empty());
    // Each kind of door only with its own kind of guest.
    for (const Entry eHost : kAll)
        for (const Entry eGuest : kAll) {
            p = tBed.Make(eHost, {eGuest, "4711", tBed.tSecret});
            p->Run();
            CHECK(p->pHost->Done() == (eHost == eGuest) && p->pGuest->Done() == (eHost == eGuest));
        }
    p = tBed.Make(Entry::Pin, {Entry::Pin, "4712", {}});
    p->Run();
    CHECK(!p->pGuest->Done() && !p->pHost->Done() && p->pGuest->Why() == Fault::WrongPin && p->pHost->Why() == Fault::WrongPin);
    for (const Entry eEntry : {Entry::Again, Entry::Collect})
        for (int nWhat = 0; nWhat < 3; nWhat++) {
            Secret tWrong = tBed.tSecret;
            if (nWhat == 0)
                tWrong.aKey[31] ^= 1;
            else if (nWhat == 1)
                tWrong.aId[0] ^= 1;
            else
                tWrong = *NewSecret();
            p = tBed.Make(eEntry, {eEntry, "", tWrong});
            p->Run();
            CHECK(!p->pGuest->Done() && !p->pHost->Done() && p->pGuest->Why() == Fault::UnknownSecret);
            CHECK(p->pHost->Why() == (nWhat == 0 ? Fault::Broken : Fault::UnknownSecret));
        }
    // A host that finds nothing, and one without the functions to ask.
    HostSide tNothing;
    for (const Entry eEntry : {Entry::Pin, Entry::Again, Entry::Collect}) {
        tNothing.eEntry = eEntry;
        tNothing.sPin = "4711";
        p = std::make_unique<Pair>();
        p->pHost = Channel::ForHost(tNothing, p->tHostIo);
        p->pGuest = Channel::ForGuest({eEntry, "4711", tBed.tSecret}, p->tGuestIo);
        p->Run();
        CHECK(!p->pHost->Done() && !p->pGuest->Done());
    }
}

// One table holds the secrets of both kinds: each opens only its own door, whatever its holder claims.
void TestKinds() {
    Bed tBed;
    for (const Entry eOwn : {Entry::Again, Entry::Collect})
        for (const Entry eDoor : {Entry::Again, Entry::Collect}) {
            std::vector<Entry> aAsked;
            HostSide tHost = tBed.Host(eDoor);
            tHost.fnFind = [&](Entry eEntry, const std::array<uint8_t, 16>& aId, std::array<uint8_t, 32>* paKey) {
                aAsked.push_back(eEntry);
                return eEntry == eOwn && aId == tBed.tSecret.aId && (*paKey = tBed.tSecret.aKey, true);
            };
            Pair t;
            t.pHost = Channel::ForHost(tHost, t.tHostIo);
            t.pGuest = Channel::ForGuest({eDoor, "", tBed.tSecret}, t.tGuestIo);
            t.Run();
            CHECK(aAsked == std::vector<Entry>{eDoor} && t.pHost->Done() == (eOwn == eDoor));
        }
}

// What goes over the wire is fixed: another build has to find the same key and the same name.
void TestNames() {
    Bed tBed;
    const auto fnOpens = [&](Entry eEntry, const Bytes& aKey, const Bytes& aId) {
        Pair t;
        t.pHost = Channel::ForHost(tBed.Host(eEntry), t.tHostIo);
        return RawGuest(t, aKey, aId).Shake();
    };
    const std::string sPublic = "D2Pocket PIN off";
    Bytes aKey(sPublic.begin(), sPublic.end()), aId(17);
    aKey.resize(32);
    aId[0] = 4;
    CHECK(fnOpens(Entry::HostAsks, aKey, aId));
    aKey[0] ^= 1;
    CHECK(!fnOpens(Entry::HostAsks, aKey, aId));
    aKey.assign(tBed.tSecret.aKey.begin(), tBed.tSecret.aKey.end());
    for (const Entry eEntry : {Entry::Again, Entry::Collect}) {
        aId = {uint8_t(eEntry)};
        aId.insert(aId.end(), tBed.tSecret.aId.begin(), tBed.tSecret.aId.end());
        CHECK(fnOpens(eEntry, aKey, aId));
        for (const size_t nLength : {1, 16, 18, 40}) {
            Bytes aOther = aId;
            aOther.resize(nLength);
            CHECK(!fnOpens(eEntry, aKey, aOther));
        }
    }
}

bool g_bNoRandom = false;

void TestRandom() {
    std::array<uint8_t, 16> aNoId{};
    std::array<uint8_t, 32> aNoKey{};
    const auto tOne = NewSecret(), tTwo = NewSecret();
    CHECK(tOne && tTwo && tOne->aId != tTwo->aId && tOne->aKey != tTwo->aKey && tOne->aId != aNoId && tOne->aKey != aNoKey);
    g_bNoRandom = true;
    CHECK(!Random(aNoId.data(), aNoId.size()) && !NewSecret());
    g_bNoRandom = false;
}

// Anyone can send a plain alert: only the one an honest host sends for it says "wrong PIN", and only after the proof.
void TestAlerts() {
    Bed tBed;
    for (const bool bProofSent : {false, true})
        for (int nAlert = 0; nAlert < 256; nAlert++) {
            if (nAlert == MBEDTLS_SSL_ALERT_MSG_CLOSE_NOTIFY)
                continue;
            auto p = tBed.Make(Entry::Pin);
            while (p->pGuest->Handshake() == Step::More) {}
            if (bProofSent) {
                while (p->pHost->Handshake() == Step::More) {}
                while (p->pGuest->Handshake() == Step::More) {}
            }
            p->tToGuest.aBytes = {21, 3, 3, 0, 2, 2, uint8_t(nAlert)};
            while (p->pGuest->Handshake() == Step::More) {}
            CHECK(p->pGuest->Why() == (bProofSent && nAlert == MBEDTLS_SSL_ALERT_MSG_BAD_RECORD_MAC ? Fault::WrongPin : Fault::Broken));
            if (!bProofSent && nAlert == 24)
                nAlert = 253;
        }
}

// A slow network: a few bytes at a time, and "not now" in between, each way.
struct SlowIo : Io {
    MemoryIo tIo;
    size_t nPiece;
    int nTurn = 0, nRefused = 0;
    SlowIo(Wire& tFrom, Wire& tTo, size_t n) : tIo(tFrom, tTo), nPiece(n) {}
    int Recv(uint8_t* p, size_t n) override { return ++nTurn % 2 ? (nRefused++, -1) : tIo.Recv(p, std::min(n, nPiece)); }
    int Send(const uint8_t* p, size_t n) override { return ++nTurn % 2 ? (nRefused++, -1) : tIo.Send(p, std::min(n, nPiece)); }
};

void TestSlow() {
    Bed tBed;
    Bytes aSent(5000);
    CHECK(Random(aSent.data(), aSent.size()));
    for (const Entry eEntry : kAll)
        for (const size_t nPiece : {1, 7, 1000}) {
            Wire tToHost, tToGuest;
            SlowIo tHostIo(tToHost, tToGuest, nPiece), tGuestIo(tToGuest, tToHost, nPiece);
            tBed.nCounted = 0;
            auto pHost = Channel::ForHost(tBed.Host(eEntry), tHostIo);
            auto pGuest = Channel::ForGuest({eEntry, "4711", tBed.tSecret}, tGuestIo);
            for (int i = 0; i < 20000 && !(pHost->Done() && pGuest->Done()); i++) {
                CHECK(pHost->Handshake() != Step::Failed && pGuest->Handshake() != Step::Failed);
                if (pHost->Why() != Fault::None || pGuest->Why() != Fault::None)
                    return;
            }
            CHECK(pHost->Done() && pGuest->Done() && tBed.nCounted == (eEntry == Entry::Pin));
            for (Channel* pFrom : {pHost.get(), pGuest.get()}) {
                Channel* pTo = pFrom == pHost.get() ? pGuest.get() : pHost.get();
                Bytes aGot;
                size_t nAt = 0;
                for (int i = 0; i < 100000 && aGot.size() < aSent.size(); i++) {
                    if (nAt < aSent.size()) {
                        const int n = pFrom->Write(aSent.data() + nAt, std::min<size_t>(aSent.size() - nAt, 700));
                        CHECK(n >= 0);
                        nAt += size_t(std::max(n, 0));
                    }
                    uint8_t aPiece[300];
                    const int nGot = pTo->Read(aPiece, sizeof aPiece);
                    CHECK(nGot >= 0);
                    if (nGot < 0)
                        return;
                    aGot.insert(aGot.end(), aPiece, aPiece + nGot);
                }
                CHECK(aGot == aSent);
            }
            CHECK(tHostIo.nRefused > 10 && tGuestIo.nRefused > 10);
        }
}

// A try counts when the guest's proof arrives, not before, and once.
void TestCount() {
    Bed tBed;
    auto p = tBed.Make(Entry::Pin);
    int nSent = 0;
    p->tGuestIo.fnOut = [&](Bytes& a) {
        if (++nSent > 1)
            a.clear();
    };
    p->Run();
    CHECK(!p->AreBothIn() && tBed.nCounted == 0 && !p->tToGuest.bEnded);
    // Split over two records.
    p = tBed.Make(Entry::Pin);
    bool bSplit = false;
    p->tGuestIo.fnOut = [&](Bytes& a) {
        if (a.size() <= 14 || a[0] != 22 || a[5] != 16)
            return;
        const size_t nRest = a.size() - 14;
        Bytes aTwo = {22, 3, 3, 0, 9};
        aTwo.insert(aTwo.end(), a.begin() + 5, a.begin() + 14);
        aTwo.insert(aTwo.end(), {22, 3, 3, uint8_t(nRest >> 8), uint8_t(nRest)});
        aTwo.insert(aTwo.end(), a.begin() + 14, a.end());
        a = aTwo;
        bSplit = true;
    };
    p->Run();
    CHECK(bSplit && tBed.nCounted == 1);
    // Packed into one record with the greeting: a guess all the same.
    const Tape tTape = Record(tBed, Entry::Pin);
    const auto fnBody = [&](uint8_t nType) {
        for (size_t nAt = 0;; nAt += 5 + size_t(tTape.aGuest[nAt + 3] << 8 | tTape.aGuest[nAt + 4]))
            if (tTape.aGuest[nAt + 5] == nType)
                return Bytes(tTape.aGuest.begin() + ptrdiff_t(nAt + 5), tTape.aGuest.begin() + ptrdiff_t(nAt + 5 + size_t(tTape.aGuest[nAt + 3] << 8 | tTape.aGuest[nAt + 4])));
    };
    Bytes aBoth = fnBody(1);
    const Bytes aProof = fnBody(16);
    aBoth.insert(aBoth.end(), aProof.begin(), aProof.end());
    Bytes aRecord = {22, 3, 3, uint8_t(aBoth.size() >> 8), uint8_t(aBoth.size())};
    aRecord.insert(aRecord.end(), aBoth.begin(), aBoth.end());
    tBed.nCounted = 0;
    p = std::make_unique<Pair>();
    p->pHost = Channel::ForHost(tBed.Host(Entry::Pin), p->tHostIo);
    p->tToHost.aBytes.assign(aRecord.begin(), aRecord.end());
    p->Run();
    printf("  greeting and proof in one record: counted %d, state %d, %s\n", tBed.nCounted, p->pHost->StateForTest(), Name(p->pHost->Why()));
    CHECK(!p->pHost->Done() && tBed.nCounted == 1);
    // Refused when counted: the proof is never looked at.
    p = std::make_unique<Pair>();
    HostSide tHost = tBed.Host(Entry::Pin);
    tHost.fnCountTry = [] { return false; };
    p->pHost = Channel::ForHost(tHost, p->tHostIo);
    p->pGuest = Channel::ForGuest({Entry::Pin, "4711", {}}, p->tGuestIo);
    p->Run();
    CHECK(!p->pHost->Done() && !p->pGuest->Done() && p->pHost->Why() == Fault::TooManyPins && p->pGuest->Why() != Fault::WrongPin);
}

// ---- the limits of WifiLimits.h ----

void TestLimits() {
    Bed tBed;
    size_t nMost = 0, nMostRecord = 0;
    for (const Entry eEntry : kAll) {
        const Tape t = Record(tBed, eEntry);
        for (const Bytes* pa : {&t.aGuest, &t.aHost}) {
            nMost = std::max(nMost, pa->size());
            for (size_t nAt = 0; nAt + 5 <= pa->size(); nAt += 5 + size_t((*pa)[nAt + 3] << 8 | (*pa)[nAt + 4]))
                nMostRecord = std::max(nMostRecord, size_t((*pa)[nAt + 3] << 8 | (*pa)[nAt + 4]));
        }
    }
    printf("  a handshake's largest direction %zu bytes of %zu, largest record %zu of %zu\n", nMost, kMostHandshakeBytes, nMostRecord, kMostBeforeAdmission);
    const auto fnFeed = [&](Entry eEntry, const Bytes& a, Limits tLimits = {}) {
        Pair t;
        t.pHost = Channel::ForHost(tBed.Host(eEntry), t.tHostIo, tLimits);
        t.tToHost.aBytes.assign(a.begin(), a.end());
        t.Run();
        CHECK(!t.pHost->Done());
        return std::make_pair(t.pHost->Why(), a.size() - t.tToHost.aBytes.size());
    };
    using Got = std::pair<Fault, size_t>;
    for (const Entry eEntry : kAll) {
        // Too big or empty: refused with the head alone, nothing of the rest was read.
        for (const Bytes& aHead : {Bytes{22, 3, 3, 0x40, 0}, Bytes{22, 3, 3, 4, 1}, Bytes{22, 3, 3, 0, 0}, Bytes{23, 3, 3, 0xFF, 0xFF}}) {
            Bytes a = aHead;
            a.resize(3000, 1);
            CHECK(fnFeed(eEntry, a) == Got(Fault::TooBig, 5));
        }
        // A greeting of 1019 bytes, nearly all of it one byte in a record.
        Bytes aTiny = {22, 3, 3, 0, 4, 1, 0, 3, 0xFB};
        for (int i = 0; i < 1019; i++)
            aTiny.insert(aTiny.end(), {22, 3, 3, 0, 1, 0});
        const auto [eFault, nRead] = fnFeed(eEntry, aTiny);
        CHECK(eFault == Fault::TooBig && nRead > kMostHandshakeBytes && nRead <= kMostHandshakeBytes + 6);
        Limits tNoTime;
        tNoTime.tHandshake = 0ms;
        CHECK(fnFeed(eEntry, Record(tBed, eEntry).aGuest, tNoTime) == Got(Fault::Late, 0));
    }
    // A drip doesn't lengthen the time.
    Limits tShort;
    tShort.tHandshake = 200ms;
    auto p = tBed.Make(Entry::Pin, tShort);
    p->pGuest.reset();
    const auto tStart = Clock::now();
    for (const uint8_t n : {22, 3, 3, 1, 0, 1, 0, 0, 0xFC, 3, 3}) {
        p->tToHost.aBytes.push_back(n);
        Step eStep;
        while ((eStep = p->pHost->Handshake()) == Step::More) {}
        CHECK(eStep == Step::WantRead || Clock::now() - tStart >= 200ms);
        std::this_thread::sleep_for(15ms);
    }
    std::this_thread::sleep_until(tStart + 200ms);
    CHECK(p->pHost->Handshake() == Step::Failed && p->pHost->Why() == Fault::Late);
}

// ---- the stranger in the middle ----

void TestReplay() {
    Bed tBed;
    for (const Entry eEntry : kAll) {
        const Tape tTape = Record(tBed, eEntry);
        for (int i = 0; i < 20; i++) {
            Pair tHost;
            tHost.pHost = Channel::ForHost(tBed.Host(eEntry), tHost.tHostIo);
            tHost.tToHost.aBytes.assign(tTape.aGuest.begin(), tTape.aGuest.end());
            tHost.Run();
            Pair tGuest;
            tGuest.pGuest = Channel::ForGuest({eEntry, "4711", tBed.tSecret}, tGuest.tGuestIo);
            tGuest.tToGuest.aBytes.assign(tTape.aHost.begin(), tTape.aHost.end());
            tGuest.Run();
            CHECK(!tHost.pHost->Done() && !tGuest.pGuest->Done());
        }
    }
}

// Cut at every byte, both ways: the side that misses something never opens, and nothing stays on the heap.
void TestCut() {
    Bed tBed;
    for (const Entry eEntry : kAll) {
        const Tape tTape = Record(tBed, eEntry);
        tBed.Open(eEntry);
        const int64_t nBefore = g_nHeap;
        int nCuts = 0;
        for (const bool bHost : {false, true})
            for (size_t nCut = g_nPart; nCut < (bHost ? tTape.aHost : tTape.aGuest).size(); nCut += g_nParts)
                for (const bool bHang : {false, true}) {
                    auto p = tBed.Make(eEntry);
                    size_t nAt = 0, nAll = 0;
                    MemoryIo& tIo = bHost ? p->tHostIo : p->tGuestIo;
                    tIo.fnOut = [&](Bytes& a) {
                        nAll += a.size();
                        const size_t nKeep = std::min(a.size(), nCut - std::min(nCut, nAt));
                        tIo.tOut.bEnded |= nKeep < a.size() && !bHang;
                        a.resize(nKeep);
                        nAt += nKeep;
                    };
                    p->Run();
                    CHECK(nAt < nAll && !(bHost ? p->pGuest : p->pHost)->Done());
                    nCuts++;
                }
        CHECK(g_nHeap == nBefore);
        printf("  %-10s %d cuts\n", kNames[int(eEntry)], nCuts);
    }
}

// Every byte changed, both ways: only the record's version, which TLS tells everyone to ignore, may still open.
void TestFlip() {
    Bed tBed;
    for (const Entry eEntry : kAll) {
        const Tape tTape = Record(tBed, eEntry);
        int nChanged = 0, nIgnored = 0;
        for (const bool bHost : {false, true})
            for (size_t nAt = g_nPart; nAt < (bHost ? tTape.aHost : tTape.aGuest).size(); nAt += g_nParts) {
                auto p = tBed.Make(eEntry);
                size_t nSeen = 0;
                bool bVersion = false, bChanged = false;
                (bHost ? p->tHostIo : p->tGuestIo).fnOut = [&](Bytes& a) {
                    if (nAt >= nSeen && nAt < nSeen + a.size()) {
                        const size_t nIn = nAt - nSeen;
                        size_t nRecord = 0, nNext;
                        while ((nNext = nRecord + 5 + size_t(a[nRecord + 3] << 8 | a[nRecord + 4])) <= nIn)
                            nRecord = nNext;
                        bVersion = nIn - nRecord == 1 || nIn - nRecord == 2;
                        a[nIn] ^= uint8_t(1 << (nAt % 8));
                        bChanged = true;
                    }
                    nSeen += a.size();
                };
                p->Run();
                CHECK(bChanged && (!p->AreBothIn() || bVersion));
                nChanged += bChanged;
                nIgnored += p->AreBothIn();
            }
        printf("  %-10s %d bytes changed, %d record versions ignored\n", kNames[int(eEntry)], nChanged, nIgnored);
    }
}

// During the game: a cut is no goodbye, and nothing repeated or changed gets through.
void TestInGame() {
    Bed tBed;
    uint8_t aFew[8];
    for (const Entry eEntry : kAll) {
        auto p = tBed.Open(eEntry);
        p->tToGuest.bEnded = true;
        CHECK(p->pGuest->Read(aFew, 8) == -1 && p->pGuest->Why() == Fault::Lost);
        p = tBed.Open(eEntry);
        p->pHost->Close();
        p->tToGuest.bEnded = true;
        CHECK(p->pGuest->Read(aFew, 8) == -1 && p->pGuest->Why() == Fault::Ended);
        CHECK(p->pGuest->Read(aFew, 8) == -1 && p->pGuest->Write(aFew, 8) == -1);
        for (const bool bChange : {false, true}) {
            p = tBed.Open(eEntry);
            Bytes aRecord;
            p->tGuestIo.fnOut = [&](Bytes& a) {
                aRecord = a;
                a.back() ^= bChange;
            };
            CHECK(p->pGuest->Write(reinterpret_cast<const uint8_t*>("abcd"), 4) == 4);
            if (!bChange) {
                CHECK(p->pHost->Read(aFew, 8) == 4 && memcmp(aFew, "abcd", 4) == 0);
                p->tToHost.aBytes.insert(p->tToHost.aBytes.end(), aRecord.begin(), aRecord.end());
            }
            CHECK(p->pHost->Read(aFew, 8) == -1 && p->pHost->Why() == Fault::Broken);
        }
    }
}

// A guest that is in sends what only costs the host time: soon the connection is over, not the host's thread busy.
void TestBusy() {
    Bed tBed;
    uint8_t aFew[8];
    for (const Entry eEntry : {Entry::Pin, Entry::HostAsks}) {
        Bytes aKey(32), aId(17);
        memcpy(aKey.data(), "D2Pocket PIN off", 16);
        aId[0] = 4;
        Pair p;
        p.pHost = Channel::ForHost(tBed.Host(eEntry), p.tHostIo);
        auto pRaw = eEntry == Entry::Pin ? std::make_unique<RawGuest>(p, "4711") : std::make_unique<RawGuest>(p, aKey, aId);
        CHECK(pRaw->Shake() && p.tToHost.aBytes.empty());
        size_t nOne = 0;
        for (int i = 0; i < 1000; i++) {
            CHECK(mbedtls_ssl_send_alert_message(&pRaw->tSsl, MBEDTLS_SSL_ALERT_LEVEL_WARNING, MBEDTLS_SSL_ALERT_MSG_USER_CANCELED) == 0);
            nOne = i == 0 ? p.tToHost.aBytes.size() : nOne;
        }
        CHECK(p.pHost->Read(aFew, 8) == -1 && p.pHost->Why() == Fault::Broken);
        CHECK(p.tToHost.aBytes.size() >= 990 * nOne);
    }
    // A new greeting, on either side: refused with its head alone, and not a byte is answered.
    for (const Entry eEntry : kAll)
        for (const bool bHost : {false, true}) {
            auto p = tBed.Open(eEntry);
            Wire& tTo = bHost ? p->tToHost : p->tToGuest;
            Wire& tBack = bHost ? p->tToGuest : p->tToHost;
            tTo.aBytes = {22, 3, 3, 0, 40};
            tTo.aBytes.resize(45, 1);
            tBack.aBytes.clear();
            Channel& tChannel = bHost ? *p->pHost : *p->pGuest;
            CHECK(tChannel.Read(aFew, 8) == -1 && tChannel.Why() == Fault::Broken);
            CHECK(tTo.aBytes.size() == 40 && tBack.aBytes.empty());
        }
    // Many small messages are no such thing.
    auto p = tBed.Open(Entry::Pin);
    for (int i = 0; i < 100; i++)
        CHECK(p->pGuest->Write(aFew, 1) == 1);
    for (int i = 0; i < 100; i++)
        CHECK(p->pHost->Read(aFew, 8) == 1);
    CHECK(p->pHost->Read(aFew, 8) == 0 && p->pHost->Why() == Fault::None);
}

// A guest written straight against the library offers its old session again: it still has to prove the PIN.
void TestResume() {
    Bed tBed;
    mbedtls_ssl_session tSession;
    mbedtls_ssl_session_init(&tSession);
    for (int nRound = 0; nRound < 3; nRound++) {
        tBed.nCounted = 0;
        Pair p;
        p.pHost = Channel::ForHost(tBed.Host(Entry::Pin), p.tHostIo);
        RawGuest tRaw(p, nRound == 1 ? "9999" : "4711");
        if (nRound > 0)
            CHECK(mbedtls_ssl_set_session(&tRaw.tSsl, &tSession) == 0);
        CHECK(tRaw.Shake() == (nRound != 1) && tBed.nCounted == 1);
        if (nRound == 0)
            CHECK(mbedtls_ssl_get_session(&tRaw.tSsl, &tSession) == 0);
    }
    mbedtls_ssl_session_free(&tSession);
}

// ---- the phone's own troubles ----

// Every allocation failing once: never open, never a crash, nothing left behind.
void TestNoMemory() {
    Bed tBed;
    for (const Entry eEntry : kAll) {
        tBed.Open(eEntry);  // the library keeps its grown table of keys
        const int64_t nBefore = g_nHeap;
        int nTried = 0;
        for (int64_t n = 1 + int64_t(g_nPart);; n += int64_t(g_nParts), nTried++) {
            const int64_t nAt = g_nHeapCalls + n;
            g_nHeapFailsAt = nAt;
            {
                Pair p;
                p.pHost = Channel::ForHost(tBed.Host(eEntry), p.tHostIo);
                p.pGuest = Channel::ForGuest({eEntry, "4711", tBed.tSecret}, p.tGuestIo);
                p.Run();
                if (g_nHeapCalls < nAt) {
                    CHECK(p.AreBothIn());
                    break;
                }
            }
            CHECK(g_nHeap == nBefore);
        }
        g_nHeapFailsAt = 0;
        CHECK(nTried > 100 / int(g_nParts));
        printf("  %-10s %d allocations failed\n", kNames[int(eEntry)], nTried);
    }
}

void TestThreads() {
    std::vector<std::thread> aThreads;
    std::atomic<int> nIn{0};
    for (int nThread = 0; nThread < 4; nThread++)
        aThreads.emplace_back([&, nThread] {
            Bed tBed;
            for (int i = 0; i < 20; i++) {
                auto p = tBed.Make(kAll[(nThread + i) % 4]);
                p->Run();
                nIn += p->AreBothIn();
            }
        });
    for (std::thread& t : aThreads)
        t.join();
    CHECK(nIn == 80);
}

}  // namespace
}  // namespace Win32Posix::Wifi::Tls

extern "C" psa_status_t __real_psa_generate_random(uint8_t* p, size_t n);
extern "C" psa_status_t __wrap_psa_generate_random(uint8_t* p, size_t n) {
    return Win32Posix::Wifi::Tls::g_bNoRandom ? PSA_ERROR_INSUFFICIENT_ENTROPY : __real_psa_generate_random(p, n);
}

using namespace Win32Posix::Wifi::Tls;

int main(int nArgs, char** aszArgs) {
    constexpr struct {
        const char* szName;
        void (*fnTest)();
    } kGroups[] = {{"doors", TestDoors}, {"kinds", TestKinds}, {"names", TestNames}, {"random", TestRandom},
                   {"alerts", TestAlerts}, {"slow", TestSlow}, {"busy", TestBusy}, {"count", TestCount}, {"limits", TestLimits}, {"replay", TestReplay}, {"cut", TestCut}, {"flip", TestFlip},
                   {"ingame", TestInGame}, {"resume", TestResume}, {"nomemory", TestNoMemory}, {"threads", TestThreads}};
    CHECK(StartCrypto());
    if (nArgs > 2 && (sscanf(aszArgs[2], "%zu/%zu", &g_nPart, &g_nParts) != 2 || g_nPart >= g_nParts))
        return 2;
    int nRun = 0;
    for (const auto& tGroup : kGroups)
        if (nArgs > 1 && strcmp(aszArgs[1], tGroup.szName) == 0) {
            tGroup.fnTest();
            nRun++;
        }
    CHECK(nRun == 1);
    return Result();
}
