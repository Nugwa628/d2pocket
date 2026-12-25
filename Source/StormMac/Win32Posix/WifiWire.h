// Wi-Fi play: every byte the phones say to each other: eight plain ones, then frames inside TLS. No sockets, no threads.
#pragma once

#if D2_WIFI_PLAY

#include "Source/StormMac/Win32Posix/WifiBundle.h"

namespace Win32Posix::Wifi::Wire {

// NEVER CHANGES after release, or a kept save can't be fetched after an update. Everything else may change with kProtocol:
// - Plain, the frame's head, Kind 1 to 4, the three Collect messages, the packed bundle (WifiBundle.h);
// - for Collect number 1: kBundlePiece, kMostCollect, kMostBundleHead, kMostCharacter, kMostStash, kMostPacked;
// - TLS of Case::Collect (WifiTls.cpp): TLS 1.3, its suite, its group, the secret with fresh keys, the 17 bytes that name the secret;
// - the search's question, and in its answer the mark, the numbers, the port and the texts (WifiFind.cpp).
// What a later version adds:
// - a new StashKind, a use of the bundle's three zero bytes or another format inside needs a bit in the bundle's "needs";
// - a larger bundle needs a new Collect number, since the size is checked before "needs";
// - a bit in "needs" is set only for a phone known to understand it: with a higher kProtocol in the game, a higher Collect number in Collect.

// ---- eight plain bytes before TLS, first the guest's, then the host's ----
//  0 "D2P"   3 u16 protocol   5 u8 Collect number   6 u8 case   7 u8 answer (the guest's: 0)

enum class Case : uint8_t { Pin = 1, Again = 2, Collect = 3, HostAsks = 4 };
enum class Door : uint8_t { GoOn = 0, OtherProtocol, OtherCollect, OtherCase, EightDigits, TooManyPins, Wait, Full, Closed, HostAway };

struct Plain {
    uint16_t nProtocol = kProtocol;  // with Case::Collect neither side compares it
    uint8_t nCollect = kCollect;     // compared only with Case::Collect; a host that still knows an older number may go on with it, and names it
    Case eCase = Case::Pin;          // may hold a number that is not in the list: the host answers OtherCase
    Door eAnswer = Door::GoOn;       // the same: anything but GoOn is a no
};
constexpr size_t kPlainSize = 8;
void Write(const Plain& tPlain, uint8_t* pEight);
bool Read(const uint8_t* pEight, Plain* ptPlain);  // false: the mark is another; close without an answer

// ---- frames ----
//  0 u8 kind   1 u32 size of the content   5 the content

enum class Kind : uint8_t {
    CollectAsk = 1, CollectAnswer = 2, CollectDone = 3, Piece = 4,
    Hello = 16, Answer, Seat, Ready, Engine, Bundle, Written, Failed, AllConfirmed, AskSave, Saved, Away, Back, Notice, Ended, Alive
};
constexpr size_t kFrameHead = 5;

enum class Side { Host, Guest };

// Door:    Hello; Answer. Welcome means "send bundle 0" and leads to Upload, anything else ends the join.
// Upload:  Bundle and its Pieces; Answer (only a no), or Seat; Ready. After Ready both sides are in Play.
// Play:    all the rest, also after the player has left the world, until AllConfirmed or the end.
// Collect: its own connection. CollectAsk; CollectAnswer, with Has::Bundle its Pieces; CollectDone; CollectAnswer once more, for the note.
enum class Stage { Door, Upload, Play, Collect };

// The most bytes of content this kind may have from this side now. -1: it may not come at all.
int Most(Kind eKind, Side eFrom, Stage eStage);

// Cuts what arrives into frames. The head is checked before any room is made, and room is made only for what has arrived.
class Frames {
public:
    enum class Got { More, Frame, Broken };

    explicit Frames(Side eFrom) : m_eFrom(eFrom) {}
    void SetStage(Stage eStage) { m_eStage = eStage; }  // from the next frame's head on, so set it before the next Add
    Got Add(const uint8_t** pp, size_t* pn);  // moves both on, and stops behind the first whole frame; Broken stays Broken
    Kind Is() const { return (Kind)m_aHead[0]; }            // after Frame, until the next Add
    const Bytes& Content() const { return m_aContent; }     // the same

private:
    Side m_eFrom;
    Stage m_eStage = Stage::Door;
    uint8_t m_aHead[kFrameHead] = {};
    size_t m_nHead = 0, m_nContent = 0;
    Bytes m_aContent;
    bool m_bWhole = false, m_bBroken = false;
};

// ---- the messages ----
// Write adds a whole frame to *pa; false, and nothing added: a field that Read would refuse. Read takes the content of one frame,
// exactly as long as it must be; false: broken, and *pt isn't changed. Texts are UTF-8 without control characters and colour codes.

struct Hello {
    uint32_t nProtocol = kProtocol, nRules = kRules;  // again, since anybody on the way can change the plain bytes
    std::string sPatchSha, sAppVersion;               // sPatchSha: 64 small hex digits, or "" for Diablo II
    Print tData{};
    std::string sName;                                // 1 to kMostCharacterName bytes, not judged here
    uint8_t nClass = 0, nLevel = 1;
    uint32_t nMade = 0, nStatus = 0;                  // as in the .d2s; the host compares all of it with bundle 0
    bool bStash = false;
};
struct Answer {
    Verdict eVerdict = Verdict::Failed;
    Game tGame;  // nAddress doesn't travel: 0 here, the guest knows whom it asked
};
struct SeatGiven {
    uint64_t nHosting = 0;
    uint32_t nSeat = 0;
    Secret tEntry, tCollect;
};
struct Ready {};
struct BundleHead {
    uint32_t nNumber = 0;  // the bundle's; 0 the one a guest brings
    uint32_t nPacked = 0;  // bytes to come in Pieces
};
struct Written {
    uint32_t nUpTo = 0;
};
struct Failed {
    uint32_t nNumber = 0;
    SaveState eWhy = SaveState::WriteFailed;  // NoSpace, WriteFailed or Refused
};
struct AllConfirmed {
    uint32_t nUpTo = 0;  // so that one sent before a newer bundle can't take the note away
};
struct AskSave {
    uint32_t nAsk = 0;
};
struct Saved {
    uint32_t nAsk = 0, nNumber = 0;  // the bundle that answers it
};
struct Away {
    uint16_t nSecondsLeft = 0;
    bool bAllSaved = false;
};
struct Back {};
struct Notice {
    enum What : uint8_t { Left, LeftApp, HostIsFull, HostHasSpace, TooLarge };
    What eWhat = Left;
    std::string sWho;  // for Left and LeftApp; else ""
};
struct Ended {
    enum Why : uint8_t { Leaves, HostEnded, HostStayedAway, Removed, BadMessage, TooSlow, TooMany, BadSave, CantWriteNote, ServerFault, CantLoad };
    Why eWhy = Leaves;
};
struct Alive {
    uint32_t nMine = 0;   // the sender's clock in ms, may wrap
    uint32_t nYours = 0;  // the last nMine it got
    uint32_t nHeld = 0;   // ms since then: delay = now - nYours - nHeld, without comparing two clocks
    bool bYours = false;  // false: got none yet
};

#define D2_WIFI_MESSAGE(type) \
    bool Write(const type& t, Bytes* pa); \
    bool Read(const uint8_t* p, size_t n, type* pt);
D2_WIFI_MESSAGE(Hello)
D2_WIFI_MESSAGE(Answer)
D2_WIFI_MESSAGE(SeatGiven)
D2_WIFI_MESSAGE(Ready)
D2_WIFI_MESSAGE(BundleHead)
D2_WIFI_MESSAGE(Written)
D2_WIFI_MESSAGE(Failed)
D2_WIFI_MESSAGE(AllConfirmed)
D2_WIFI_MESSAGE(AskSave)
D2_WIFI_MESSAGE(Saved)
D2_WIFI_MESSAGE(Away)
D2_WIFI_MESSAGE(Back)
D2_WIFI_MESSAGE(Notice)
D2_WIFI_MESSAGE(Ended)
D2_WIFI_MESSAGE(Alive)
#undef D2_WIFI_MESSAGE

// Their content is the bytes themselves, so there is no struct and no Read. False: empty or too long.
bool WriteEngine(Side eFrom, const uint8_t* p, size_t n, Bytes* pa);  // one 1.14d message; from the host one packet as packed, or its bare last B0
bool WritePiece(const uint8_t* p, size_t n, Bytes* pa);

// ---- Collect ----
// Each begins with u8 needs: bits a reader must know, none so far. A later version adds fields at the end: readers skip up to
// kMostCollect bytes, and a bit in needs says "don't skip". Newer: nothing is known of the rest, so both sides keep what they have.

struct CollectAsk {
    uint8_t nCollect = kCollect;  // again, inside TLS: the one in the plain bytes could have been changed to an older one
    uint32_t nWritten = 0;        // the last number this phone has written
    Print tCharacter{}, tStash{};  // what is on its disk now
};
struct CollectAnswer {
    enum Has : uint8_t {
        Later = 0,    // something is kept but can't be given yet (host's disk full), or the host couldn't look: the note stays
        Nothing = 1,  // the note may go; only this value may take it away
        Bundle = 2    // nPacked bytes follow in Pieces
    };
    Has eHas = Later;
    uint64_t nHostingNow = 0;  // the host's present one, for "Drop it"; 0: it hosts nothing
    uint32_t nPacked = 0;      // 0 unless Bundle
};
struct CollectDone {
    enum What : uint8_t { Kept = 0, Taken = 1, Dropped = 2 };  // a number that is not in the list reads as Kept: the host drops nothing
    What eWhat = Kept;
    uint32_t nUpTo = 0;
};
bool Write(const CollectAsk& t, Bytes* pa);
bool Write(const CollectAnswer& t, Bytes* pa);
bool Write(const CollectDone& t, Bytes* pa);
Reading Read(const uint8_t* p, size_t n, CollectAsk* pt);
Reading Read(const uint8_t* p, size_t n, CollectAnswer* pt);  // a value of Has that is not in the list: Newer
Reading Read(const uint8_t* p, size_t n, CollectDone* pt);

}  // namespace Win32Posix::Wifi::Wire

#endif
