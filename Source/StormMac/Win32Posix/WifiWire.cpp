// Wi-Fi play: every message between the phones, written and read (WifiWire.h).
#if 0  // the build looks for this include and then leaves d2_platform.h out (_reads_host in cmake/linux-modern.cmake)
#include "Source/StormMac/Win32Posix/Win32PosixHost.h"
#endif
#if D2_WIFI_PLAY

#include "Source/StormMac/Win32Posix/WifiWire.h"

#include <algorithm>
#include <utility>

#include "Source/StormMac/Win32Posix/WifiBytes.h"

namespace Win32Posix::Wifi::Wire {

namespace {

constexpr uint8_t kMark[3] = {'D', '2', 'P'};
constexpr size_t kPatchSha = 64;
constexpr uint8_t kMostClass = 6, kMostDifficulty = 2;
static_assert(kProtocol <= 0xFFFF && kCollect <= 0xFF);

// No control characters, and no U+00FF, which starts a colour code in the game.
bool IsText(const std::string& s) {
    for (size_t i = 0; i < s.size();) {
        const uint8_t c = (uint8_t)s[i];
        const size_t nMore = c < 0x80 ? 0 : c >= 0xC2 && c < 0xE0 ? 1 : c >= 0xE0 && c < 0xF0 ? 2 : c >= 0xF0 && c < 0xF5 ? 3 : s.size();
        if (nMore >= s.size() - i) {
            return false;
        }
        uint32_t n = nMore == 0 ? c : c & (0x3F >> nMore);
        for (size_t k = 1; k <= nMore; k++) {
            const uint8_t cMore = (uint8_t)s[i + k];
            if ((cMore & 0xC0) != 0x80) {
                return false;
            }
            n = n << 6 | (cMore & 0x3F);
        }
        if (n < 0x20 || (n >= 0x7F && n < 0xA0) || n == 0xFF || (nMore == 2 && n < 0x800) || (nMore == 3 && (n < 0x10000 || n > 0x10FFFF)) ||
            (n >= 0xD800 && n < 0xE000)) {
            return false;
        }
        i += nMore + 1;
    }
    return true;
}

bool IsPatchSha(const std::string& s) {
    return s.empty() || (s.size() == kPatchSha && s.find_first_not_of("0123456789abcdef") == std::string::npos);
}

// One list of fields per message (Fields, below) serves both ways, so writing and reading can't differ.
struct Out {
    static constexpr bool kReads = false;
    ByteWriter w;
    bool bOk = true;

    void N(const uint8_t& n) { w.U8(n); }
    void N(const uint16_t& n) { w.U16(n); }
    void N(const uint32_t& n) { w.U32(n); }
    void N(const uint64_t& n) { w.U64(n); }
    void Flag(const bool& b) { w.U8(b); }
    template <class E> void Enum(const E& e, uint32_t nMost) { Check((uint32_t)e <= nMost), w.U8((uint8_t)e); }
    template <size_t n> void Raw(const std::array<uint8_t, n>& a) { w.Raw(a.data(), n); }
    void Text(const std::string& s, size_t nLeast, size_t nMost) {
        Check(s.size() >= nLeast && s.size() <= nMost && IsText(s));
        w.U8((uint8_t)s.size());
        w.Raw((const uint8_t*)s.data(), s.size());
    }
    void Check(bool b) { bOk = bOk && b; }
};

struct In {
    static constexpr bool kReads = true;
    ByteReader r;
    bool bOk = true;

    void N(uint8_t& n) { n = r.U8(); }
    void N(uint16_t& n) { n = r.U16(); }
    void N(uint32_t& n) { n = r.U32(); }
    void N(uint64_t& n) { n = r.U64(); }
    void Flag(bool& b) {
        const uint8_t n = r.U8();
        Check(n <= 1);
        b = n == 1;
    }
    template <class E> void Enum(E& e, uint32_t nMost) {
        const uint8_t n = r.U8();
        Check(n <= nMost);
        e = n <= nMost ? (E)n : E{};
    }
    template <size_t n> void Raw(std::array<uint8_t, n>& a) { r.Raw(a.data(), n); }
    void Text(std::string& s, size_t nLeast, size_t nMost) {
        const size_t n = r.U8();
        Check(n >= nLeast && n <= nMost && n <= r.Left());
        if (bOk) {
            s.resize(n);
            r.Raw((uint8_t*)s.data(), n);
            Check(IsText(s));
        }
    }
    void Check(bool b) { bOk = bOk && b; }
};

template <class A, class T> void Fields(A& a, T& t);

template <class A> void GameFields(A& a, std::conditional_t<A::kReads, Game, const Game>& t) {
    a.N(t.nSession);
    a.N(t.nPort);
    a.Text(t.sHost, 1, kMostCharacterName);
    a.Text(t.sGame, 0, kMostGameNameBytes);
    a.Text(t.sPatchSha, 0, kPatchSha);
    a.Check(IsPatchSha(t.sPatchSha));
    a.Text(t.sAppVersion, 0, kMostAppVersion);
    a.N(t.nProtocol);
    a.N(t.nRules);
    a.Raw(t.tData);
    a.N(t.nDifficulty);
    a.N(t.nPlayers);
    a.N(t.nMaxPlayers);
    a.N(t.nPinDigits);
    a.Check(t.nDifficulty <= kMostDifficulty && t.nPlayers <= kMostPlayers && t.nMaxPlayers <= kMostPlayers);
    a.Check(t.nPinDigits == 0 || t.nPinDigits == kPinDigits || t.nPinDigits == kLongPinDigits);
    a.Flag(t.bExpansion);
    a.Flag(t.bHardcore);
}

template <class A, class T> void Fields(A& a, T& t) {
    using M = std::remove_const_t<T>;
    if constexpr (std::is_same_v<M, Hello>) {
        a.N(t.nProtocol);
        a.N(t.nRules);
        a.Text(t.sPatchSha, 0, kPatchSha);
        a.Check(IsPatchSha(t.sPatchSha));
        a.Text(t.sAppVersion, 0, kMostAppVersion);
        a.Raw(t.tData);
        a.Text(t.sName, 1, kMostCharacterName);
        a.N(t.nClass);
        a.N(t.nLevel);
        a.Check(t.nClass <= kMostClass && t.nLevel >= 1);
        a.N(t.nMade);
        a.N(t.nStatus);
        a.Flag(t.bStash);
    } else if constexpr (std::is_same_v<M, Answer>) {
        a.Enum(t.eVerdict, (uint32_t)Verdict::Failed);
        GameFields(a, t.tGame);
    } else if constexpr (std::is_same_v<M, SeatGiven>) {
        a.N(t.nHosting);
        a.N(t.nSeat);
        a.Raw(t.tEntry.aId);
        a.Raw(t.tEntry.aKey);
        a.Raw(t.tCollect.aId);
        a.Raw(t.tCollect.aKey);
    } else if constexpr (std::is_same_v<M, BundleHead>) {
        a.N(t.nNumber);
        a.N(t.nPacked);
        a.Check(t.nPacked >= 1 && t.nPacked <= kMostPacked);
    } else if constexpr (std::is_same_v<M, Written> || std::is_same_v<M, AllConfirmed>) {
        a.N(t.nUpTo);
    } else if constexpr (std::is_same_v<M, Failed>) {
        a.N(t.nNumber);
        a.Enum(t.eWhy, (uint32_t)SaveState::KeptForLater);
        a.Check(t.eWhy == SaveState::NoSpace || t.eWhy == SaveState::WriteFailed || t.eWhy == SaveState::Refused);
    } else if constexpr (std::is_same_v<M, AskSave>) {
        a.N(t.nAsk);
    } else if constexpr (std::is_same_v<M, Saved>) {
        a.N(t.nAsk);
        a.N(t.nNumber);
    } else if constexpr (std::is_same_v<M, Away>) {
        a.N(t.nSecondsLeft);
        a.Check(std::chrono::seconds(t.nSecondsLeft) <= kHostAwayTime);
        a.Flag(t.bAllSaved);
    } else if constexpr (std::is_same_v<M, Notice>) {
        a.Enum(t.eWhat, Notice::TooLarge);
        a.Text(t.sWho, 0, kMostCharacterName);
        a.Check((t.eWhat == Notice::Left || t.eWhat == Notice::LeftApp) != t.sWho.empty());
    } else if constexpr (std::is_same_v<M, Ended>) {
        a.Enum(t.eWhy, Ended::ServerFault);
    } else if constexpr (std::is_same_v<M, Alive>) {
        a.N(t.nMine);
        a.N(t.nYours);
        a.N(t.nHeld);
        a.Flag(t.bYours);
    } else {
        static_assert(std::is_empty_v<M>);
    }
}

// Size 0 for now; Close puts the right one in, or takes the frame away again.
size_t OpenFrame(Kind eKind, Bytes* pa) {
    const size_t nAt = pa->size();
    pa->push_back((uint8_t)eKind);
    pa->insert(pa->end(), 4, 0);
    return nAt;
}

bool CloseFrame(size_t nAt, bool bOk, Bytes* pa) {
    if (!bOk) {
        pa->resize(nAt);
        return false;
    }
    const size_t n = pa->size() - nAt - kFrameHead;
    for (int i = 0; i < 4; i++) {
        (*pa)[nAt + 1 + i] = (uint8_t)(n >> (8 * i));
    }
    return true;
}

template <class T> bool WriteOne(Kind eKind, const T& t, Bytes* pa) {
    const size_t nAt = OpenFrame(eKind, pa);
    Out tOut{ByteWriter(pa)};
    Fields(tOut, t);
    return CloseFrame(nAt, tOut.bOk, pa);
}

template <class T> bool ReadOne(const uint8_t* p, size_t n, T* pt) {
    T t;
    In tIn{ByteReader(p, n)};
    Fields(tIn, t);
    if (!tIn.bOk || !tIn.r.Ok() || tIn.r.Left() != 0) {
        return false;
    }
    *pt = std::move(t);
    return true;
}

bool WriteRaw(Kind eKind, const uint8_t* p, size_t n, size_t nMost, Bytes* pa) {
    if (n == 0 || n > nMost) {
        return false;
    }
    const size_t nAt = OpenFrame(eKind, pa);
    pa->insert(pa->end(), p, p + n);
    return CloseFrame(nAt, true, pa);
}

constexpr size_t kGameMost = 8 + 2 + (1 + kMostCharacterName) + (1 + kMostGameNameBytes) + (1 + kPatchSha) + (1 + kMostAppVersion) + 4 + 4 + 32 + 6;
constexpr size_t kSecretSize = 16 + 32;

}  // namespace

#define D2_WIFI_MESSAGE(type, kind) \
    bool Write(const type& t, Bytes* pa) { return WriteOne(Kind::kind, t, pa); } \
    bool Read(const uint8_t* p, size_t n, type* pt) { return ReadOne(p, n, pt); }
D2_WIFI_MESSAGE(Hello, Hello)
D2_WIFI_MESSAGE(Answer, Answer)
D2_WIFI_MESSAGE(SeatGiven, Seat)
D2_WIFI_MESSAGE(Ready, Ready)
D2_WIFI_MESSAGE(BundleHead, Bundle)
D2_WIFI_MESSAGE(Written, Written)
D2_WIFI_MESSAGE(Failed, Failed)
D2_WIFI_MESSAGE(AllConfirmed, AllConfirmed)
D2_WIFI_MESSAGE(AskSave, AskSave)
D2_WIFI_MESSAGE(Saved, Saved)
D2_WIFI_MESSAGE(Away, Away)
D2_WIFI_MESSAGE(Back, Back)
D2_WIFI_MESSAGE(Notice, Notice)
D2_WIFI_MESSAGE(Ended, Ended)
D2_WIFI_MESSAGE(Alive, Alive)
#undef D2_WIFI_MESSAGE

bool WriteEngine(Side eFrom, const uint8_t* p, size_t n, Bytes* pa) {
    return WriteRaw(Kind::Engine, p, n, eFrom == Side::Host ? kMostGamePacket : kMostGameMessage, pa);
}

bool WritePiece(const uint8_t* p, size_t n, Bytes* pa) { return WriteRaw(Kind::Piece, p, n, kBundlePiece, pa); }

// ---- plain ----

void Write(const Plain& t, uint8_t* pEight) {
    memcpy(pEight, kMark, sizeof kMark);
    pEight[3] = (uint8_t)t.nProtocol;
    pEight[4] = (uint8_t)(t.nProtocol >> 8);
    pEight[5] = t.nCollect;
    pEight[6] = (uint8_t)t.eCase;
    pEight[7] = (uint8_t)t.eAnswer;
}

bool Read(const uint8_t* pEight, Plain* pt) {
    if (memcmp(pEight, kMark, sizeof kMark) != 0) {
        return false;
    }
    pt->nProtocol = (uint16_t)(pEight[3] | pEight[4] << 8);
    pt->nCollect = pEight[5];
    pt->eCase = (Case)pEight[6];
    pt->eAnswer = (Door)pEight[7];
    return true;
}

// ---- frames ----

int Most(Kind eKind, Side eFrom, Stage eStage) {
    const bool bHost = eFrom == Side::Host, bGuest = !bHost;
    const bool bDoor = eStage == Stage::Door, bUpload = eStage == Stage::Upload, bPlay = eStage == Stage::Play;
    const auto If = [](bool b, size_t n) { return b ? (int)n : -1; };
    if (eStage == Stage::Collect) {
        switch (eKind) {
            case Kind::CollectAsk:
            case Kind::CollectDone: return If(bGuest, kMostCollect);
            case Kind::CollectAnswer: return If(bHost, kMostCollect);
            case Kind::Piece: return If(bHost, kBundlePiece);
            default: return -1;
        }
    }
    switch (eKind) {
        case Kind::CollectAsk:
        case Kind::CollectAnswer:
        case Kind::CollectDone: return -1;
        case Kind::Hello: return If(bGuest && bDoor, 4 + 4 + (1 + kPatchSha) + (1 + kMostAppVersion) + 32 + (1 + kMostCharacterName) + 2 + 8 + 1);
        case Kind::Answer: return If(bHost && (bDoor || bUpload), 1 + kGameMost);
        case Kind::Seat: return If(bHost && bUpload, 8 + 4 + 2 * kSecretSize);
        case Kind::Ready: return If(bGuest && bUpload, 0);
        case Kind::Bundle: return If((bGuest && bUpload) || (bHost && bPlay), 8);
        case Kind::Piece: return If((bGuest && bUpload) || (bHost && bPlay), kBundlePiece);
        case Kind::Engine: return If(bPlay, bHost ? kMostGamePacket : kMostGameMessage);
        case Kind::Written:
        case Kind::AskSave: return If(bGuest && bPlay, 4);
        case Kind::Failed: return If(bGuest && bPlay, 5);
        case Kind::AllConfirmed: return If(bHost && bPlay, 4);
        case Kind::Saved: return If(bHost && bPlay, 8);
        case Kind::Away: return If(bPlay, 3);
        case Kind::Back: return If(bPlay, 0);
        case Kind::Notice: return If(bHost && bPlay, 1 + 1 + kMostCharacterName);
        case Kind::Ended: return 1;
        case Kind::Alive: return 13;
    }
    return -1;
}

Frames::Got Frames::Add(const uint8_t** pp, size_t* pn) {
    if (m_bBroken) {
        return Got::Broken;
    }
    if (m_bWhole) {
        m_bWhole = false;
        m_nHead = m_nContent = 0;
        m_aContent.clear();
    }
    while (m_nHead < kFrameHead) {
        if (*pn == 0) {
            return Got::More;
        }
        m_aHead[m_nHead++] = *(*pp)++;
        --*pn;
        if (m_nHead < kFrameHead) {
            continue;
        }
        m_nContent = ByteReader(m_aHead + 1, 4).U32();
        const int nMost = Most(Is(), m_eFrom, m_eStage);
        const bool bEmpty = m_nContent == 0 && (Is() == Kind::Engine || Is() == Kind::Piece);
        if (nMost < 0 || m_nContent > (size_t)nMost || bEmpty) {
            m_bBroken = true;
            return Got::Broken;
        }
    }
    const size_t nTake = std::min(*pn, m_nContent - m_aContent.size());
    m_aContent.insert(m_aContent.end(), *pp, *pp + nTake);
    *pp += nTake;
    *pn -= nTake;
    m_bWhole = m_aContent.size() == m_nContent;
    return m_bWhole ? Got::Frame : Got::More;
}

// ---- Collect ----

bool Write(const CollectAsk& t, Bytes* pa) {
    const size_t nAt = OpenFrame(Kind::CollectAsk, pa);
    ByteWriter w(pa);
    w.U8(0);
    w.U8(t.nCollect);
    w.U32(t.nWritten);
    w.Raw(t.tCharacter.data(), t.tCharacter.size());
    w.Raw(t.tStash.data(), t.tStash.size());
    return CloseFrame(nAt, true, pa);
}

Reading Read(const uint8_t* p, size_t n, CollectAsk* pt) {
    if (n > kMostCollect) {
        return Reading::Broken;
    }
    ByteReader r(p, n);
    CollectAsk t;
    const uint8_t nNeeds = r.U8();
    if (r.Ok() && nNeeds != 0) {
        return Reading::Newer;
    }
    t.nCollect = r.U8();
    t.nWritten = r.U32();
    r.Raw(t.tCharacter.data(), t.tCharacter.size());
    r.Raw(t.tStash.data(), t.tStash.size());
    if (!r.Ok()) {
        return Reading::Broken;
    }
    *pt = t;
    return Reading::Good;
}

namespace {
bool Fits(const CollectAnswer& t) { return t.eHas == CollectAnswer::Bundle ? t.nPacked >= 1 && t.nPacked <= kMostPacked : t.nPacked == 0; }
}  // namespace

bool Write(const CollectAnswer& t, Bytes* pa) {
    if (t.eHas > CollectAnswer::Bundle || !Fits(t)) {
        return false;
    }
    const size_t nAt = OpenFrame(Kind::CollectAnswer, pa);
    ByteWriter w(pa);
    w.U8(0);
    w.U8(t.eHas);
    w.U64(t.nHostingNow);
    w.U32(t.nPacked);
    return CloseFrame(nAt, true, pa);
}

Reading Read(const uint8_t* p, size_t n, CollectAnswer* pt) {
    if (n > kMostCollect) {
        return Reading::Broken;
    }
    ByteReader r(p, n);
    CollectAnswer t;
    const uint8_t nNeeds = r.U8(), nHas = r.U8();
    t.nHostingNow = r.U64();
    t.nPacked = r.U32();
    if ((n >= 1 && nNeeds != 0) || (r.Ok() && nHas > CollectAnswer::Bundle)) {
        return Reading::Newer;
    }
    t.eHas = (CollectAnswer::Has)nHas;
    if (!r.Ok() || !Fits(t)) {
        return Reading::Broken;
    }
    *pt = t;
    return Reading::Good;
}

bool Write(const CollectDone& t, Bytes* pa) {
    if (t.eWhat > CollectDone::Dropped) {
        return false;
    }
    const size_t nAt = OpenFrame(Kind::CollectDone, pa);
    ByteWriter w(pa);
    w.U8(0);
    w.U8(t.eWhat);
    w.U32(t.nUpTo);
    return CloseFrame(nAt, true, pa);
}

Reading Read(const uint8_t* p, size_t n, CollectDone* pt) {
    if (n > kMostCollect) {
        return Reading::Broken;
    }
    ByteReader r(p, n);
    CollectDone t;
    const uint8_t nNeeds = r.U8(), nWhat = r.U8();
    t.nUpTo = r.U32();
    if (n >= 1 && nNeeds != 0) {
        return Reading::Newer;
    }
    if (!r.Ok()) {
        return Reading::Broken;
    }
    t.eWhat = nWhat <= CollectDone::Dropped ? (CollectDone::What)nWhat : CollectDone::Kept;
    *pt = t;
    return Reading::Good;
}

}  // namespace Win32Posix::Wifi::Wire

#endif
