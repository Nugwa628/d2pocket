// Wi-Fi play: a character and its shared stash as bytes (WifiBundle.h).
#if 0  // the build looks for this include and then leaves d2_platform.h out (_reads_host in cmake/linux-modern.cmake)
#include "Source/StormMac/Win32Posix/Win32PosixHost.h"
#endif
#if D2_WIFI_PLAY

#include "Source/StormMac/Win32Posix/WifiBundle.h"

#include <algorithm>
#include <cstring>
#include <utility>

#include "Source/StormMac/Win32Posix/PhoneSetupInternal.h"
#include "Source/StormMac/Win32Posix/WifiBytes.h"

namespace Win32Posix::Wifi {

namespace {

constexpr uint8_t kMark[4] = {'D', '2', 'P', 'B'};
constexpr size_t kPrint = sizeof(Print);

bool Fits(StashKind eStash, size_t nStash, const Print& tStash) {
    switch (eStash) {
        case StashKind::None: return nStash == 0 && tStash == Print{};
        case StashKind::Whole: return nStash >= 1 && nStash <= kMostStash;
        case StashKind::Same: return nStash == 0 && tStash != Print{};
    }
    return false;
}

}  // namespace

Print PrintOf(const uint8_t* p, size_t n) {
    PhoneSetup::Sha256Sum tSum;
    tSum.Add(p, n);
    return tSum.End();
}

bool Pack(Bundle* ptBundle, Bytes* paPacked) {
    const Bundle& t = *ptBundle;
    if (t.aCharacter.empty() || t.aCharacter.size() > kMostCharacter || !Fits(t.eStash, t.aStash.size(), t.tStash)) {
        return false;
    }
    const Print tStash = t.eStash == StashKind::Whole ? PrintOf(t.aStash.data(), t.aStash.size()) : t.tStash;
    Bytes a;
    a.reserve(kBundleHead + t.aCharacter.size() + t.aStash.size() + kPrint);
    ByteWriter w(&a);
    w.Raw(kMark, sizeof kMark);
    w.U16(0);
    w.U16((uint16_t)kBundleHead);
    w.U64(t.nHosting);
    w.U32(t.nSeat);
    w.U32(t.nNumber);
    w.U32(t.nFrame);
    w.U32((uint32_t)t.aCharacter.size());
    w.U32((uint32_t)t.eStash);  // StashKind and the three zeros
    w.U32((uint32_t)t.aStash.size());
    w.Raw(tStash.data(), kPrint);
    w.Raw(t.tBaseCharacter.data(), kPrint);
    w.Raw(t.tBaseStash.data(), kPrint);
    w.Raw(t.aCharacter.data(), t.aCharacter.size());
    w.Raw(t.aStash.data(), t.aStash.size());
    const Print tAll = PrintOf(a.data(), a.size());
    w.Raw(tAll.data(), kPrint);
    ptBundle->tStash = tStash;
    ptBundle->tAll = tAll;
    *paPacked = std::move(a);
    return true;
}

Reading Unpack(const uint8_t* p, size_t n, Bundle* ptBundle) {
    if (n < sizeof kMark + 4 + kPrint || n > kMostPacked || memcmp(p, kMark, sizeof kMark) != 0) {
        return Reading::Broken;
    }
    const size_t nBody = n - kPrint;
    Bundle t;
    ByteReader r(p + sizeof kMark, nBody - sizeof kMark);
    const uint16_t nNeeds = r.U16();
    const size_t nHead = r.U16();
    t.nHosting = r.U64();
    t.nSeat = r.U32();
    t.nNumber = r.U32();
    t.nFrame = r.U32();
    const size_t nCharacter = r.U32();
    const uint32_t nKind = r.U32();
    const size_t nStash = r.U32();
    r.Raw(t.tStash.data(), kPrint);
    r.Raw(t.tBaseCharacter.data(), kPrint);
    r.Raw(t.tBaseStash.data(), kPrint);
    memcpy(t.tAll.data(), p + nBody, kPrint);
    if (nNeeds == 0) {
        if (!r.Ok() || nHead < kBundleHead || nHead > kMostBundleHead || nCharacter < 1 || nCharacter > kMostCharacter ||
            nStash > kMostStash || nHead + nCharacter + nStash != nBody || nKind > (uint32_t)StashKind::Same ||
            !Fits((StashKind)nKind, nStash, t.tStash)) {
            return Reading::Broken;
        }
    }
    if (PrintOf(p, nBody) != t.tAll) {
        return Reading::Broken;
    }
    if (nNeeds != 0) {
        return Reading::Newer;
    }
    const uint8_t* const pCharacter = p + nHead;
    const uint8_t* const pStash = pCharacter + nCharacter;
    t.eStash = (StashKind)nKind;
    if (t.eStash == StashKind::Whole && PrintOf(pStash, nStash) != t.tStash) {
        return Reading::Broken;
    }
    t.aCharacter.assign(pCharacter, pStash);
    t.aStash.assign(pStash, pStash + nStash);
    *ptBundle = std::move(t);
    return Reading::Good;
}

bool Pieces::Begin(size_t nAll) {
    if (nAll == 0 || nAll > kMostPacked || m_nAll != 0) {
        return false;
    }
    m_nAll = nAll;
    return true;
}

bool Pieces::Add(const uint8_t* p, size_t n) {
    if (m_nAll == 0 || IsWhole() || n != std::min(kBundlePiece, m_nAll - m_a.size())) {
        Drop();
        return false;
    }
    m_a.insert(m_a.end(), p, p + n);
    return true;
}

Bytes Pieces::Take() {
    if (!IsWhole()) {
        return {};
    }
    m_nAll = 0;
    return std::exchange(m_a, {});
}

void Pieces::Drop() {
    m_nAll = 0;
    m_a = {};
}

}  // namespace Win32Posix::Wifi

#endif
