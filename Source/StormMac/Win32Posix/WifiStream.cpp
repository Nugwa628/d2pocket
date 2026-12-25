// Wi-Fi play: the game's stream as whole messages, and what may pass (WifiStream.h).
#if 0  // the build looks for this include and then leaves d2_platform.h out (_reads_host in cmake/linux-modern.cmake)
#include "Source/StormMac/Win32Posix/Win32PosixHost.h"
#endif
#if D2_WIFI_PLAY

#include "Source/StormMac/Win32Posix/WifiStream.h"

#include <algorithm>
#include <array>
#include <cstring>
#include <utility>

#include "Source/StormMac/Win32Posix/WifiLimits.h"

namespace Win32Posix::Wifi {

// Create, Join: once, first. Enter: once, while joining. Play: while playing. Ping: any time after the logon. Leave: too; what follows it is dropped.
enum class ClientStream::Rule : uint8_t { No, Create, Join, Enter, Play, Ping, Leave };

namespace {

using Rule = ClientStream::Rule;
constexpr int kInside = -1;  // the length is inside the message

struct Line {
    uint8_t nNumber;
    int16_t nSize;
    Rule eRule;
    const char* szWhat;
};

// The allow-list from client to server. Sizes: GetOutgoingPacketSizeFromTableAndVariableSize; senders and recordings: Tests/wifi/messages.py.
constexpr Line kFromClient[] = {
    {0x00, 0, Rule::No, "no such message"},
    {0x01, 5, Rule::Play, "walk to a place"},
    {0x02, 9, Rule::Play, "walk to a unit"},
    {0x03, 5, Rule::Play, "run to a place"},
    {0x04, 9, Rule::Play, "run to a unit"},
    {0x05, 5, Rule::Play, "left skill on a place"},
    {0x06, 9, Rule::Play, "left skill on a unit"},
    {0x07, 9, Rule::Play, "left skill on a unit, standing still"},
    {0x08, 5, Rule::Play, "left skill on a place, held"},
    {0x09, 9, Rule::Play, "left skill on a unit, held"},
    {0x0A, 9, Rule::Play, "left skill on a unit, held, standing still"},
    {0x0B, 1, Rule::No, "the client halts before it could send it"},
    {0x0C, 5, Rule::Play, "right skill on a place"},
    {0x0D, 9, Rule::Play, "right skill on a unit"},
    {0x0E, 9, Rule::Play, "right skill on a unit, standing still"},
    {0x0F, 5, Rule::Play, "right skill on a place, held"},
    {0x10, 9, Rule::Play, "right skill on a unit, held"},
    {0x11, 9, Rule::Play, "right skill on a unit, held, standing still"},
    {0x12, 1, Rule::No, "the client halts before it could send it"},
    {0x13, 9, Rule::Play, "touch a unit: person, chest, portal, player"},
    {0x14, kInside, Rule::Play, "words over the head"},
    {0x15, kInside, Rule::Play, "chat"},
    {0x16, 13, Rule::Play, "pick up an item from the ground"},
    {0x17, 5, Rule::Play, "drop the held item"},
    {0x18, 17, Rule::Play, "held item into a grid"},
    {0x19, 5, Rule::Play, "item out of a grid"},
    {0x1A, 9, Rule::Play, "held item onto the body"},
    {0x1B, 9, Rule::Play, "held item onto the body, both hands"},
    {0x1C, 3, Rule::Play, "item off the body"},
    {0x1D, 9, Rule::Play, "swap the held item with one on the body"},
    {0x1E, 9, Rule::Play, "swap the held item with both hands"},
    {0x1F, 17, Rule::Play, "swap the held item with one in a grid"},
    {0x20, 13, Rule::Play, "use an item in a grid"},
    {0x21, 9, Rule::Play, "stack items"},
    {0x22, 5, Rule::No, "nothing in the client sends it"},
    {0x23, 9, Rule::Play, "held item into the belt"},
    {0x24, 5, Rule::Play, "item out of the belt"},
    {0x25, 9, Rule::Play, "swap the held item with one in the belt"},
    {0x26, 13, Rule::Play, "use an item in the belt"},
    {0x27, 9, Rule::Play, "use an item on an item"},
    {0x28, 9, Rule::Play, "item into a socket"},
    {0x29, 9, Rule::Play, "scroll into a book"},
    {0x2A, 9, Rule::Play, "item into the cube"},
    {0x2B, 0, Rule::No, "no such message"},
    {0x2C, 0, Rule::No, "no such message"},
    {0x2D, 1, Rule::No, "nothing in the client sends it"},
    {0x2E, 3, Rule::No, "nothing in the client sends it"},
    {0x2F, 9, Rule::Play, "start talking to a person"},
    {0x30, 9, Rule::Play, "stop talking to a person"},
    {0x31, 9, Rule::Play, "a person's quest words"},
    {0x32, 17, Rule::Play, "buy"},
    {0x33, 17, Rule::Play, "sell"},
    {0x34, 5, Rule::Play, "have Cain identify"},
    {0x35, 17, Rule::Play, "repair"},
    {0x36, 9, Rule::Play, "hire a mercenary"},
    {0x37, 5, Rule::Play, "identify a gambled item"},
    {0x38, 13, Rule::Play, "a person's menu: trade, gamble, hire"},
    {0x39, 5, Rule::No, "nothing in the client sends it"},
    {0x3A, 3, Rule::Play, "a point into an attribute"},
    {0x3B, 3, Rule::Play, "a point into a skill"},
    {0x3C, 9, Rule::Play, "choose a skill"},
    {0x3D, 5, Rule::Play, "a door in the way"},
    {0x3E, 5, Rule::Play, "a quest scroll was read"},
    {0x3F, 3, Rule::Play, "call out (help, follow me)"},
    {0x40, 1, Rule::Play, "ask for the quest log"},
    {0x41, 1, Rule::Play, "back to town after death"},
    {0x42, 1, Rule::No, "nothing in the client sends it"},
    {0x43, 1, Rule::No, "nothing in the client sends it"},
    {0x44, 17, Rule::Play, "quest item into an object"},
    {0x45, 9, Rule::No, "nothing in the client sends it"},
    {0x46, 13, Rule::No, "nothing in the client sends it"},
    {0x47, 13, Rule::No, "nothing in the client sends it"},
    {0x48, 1, Rule::Play, "a film has ended"},
    {0x49, 9, Rule::Play, "take a waypoint"},
    {0x4A, 0, Rule::No, "no such message"},
    {0x4B, 9, Rule::Play, "ask for a unit's state again"},
    {0x4C, 5, Rule::Play, "choose an item for one that changes others, or none"},
    {0x4D, 3, Rule::Play, "heard a person's welcome"},
    {0x4E, 0, Rule::No, "no such message"},
    {0x4F, 7, Rule::Play, "a button: trade, stash, cube"},
    {0x50, 9, Rule::Play, "drop gold"},
    {0x51, 9, Rule::Play, "set a hotkey"},
    {0x52, 5, Rule::No, "nothing in the client sends it"},
    {0x53, 1, Rule::Play, "start running"},
    {0x54, 1, Rule::Play, "stop running"},
    {0x55, 0, Rule::No, "no such message"},
    {0x56, 0, Rule::No, "no such message"},
    {0x57, 0, Rule::No, "no such message"},
    {0x58, 3, Rule::Play, "saw that a quest is done"},
    {0x59, 17, Rule::Play, "send a person to a place"},
    {0x5A, 0, Rule::No, "no such message"},
    {0x5B, 0, Rule::No, "no such message"},
    {0x5C, 0, Rule::No, "no such message"},
    {0x5D, 7, Rule::Play, "party screen: loot, mute, hostile"},
    {0x5E, 6, Rule::Play, "party: invite, accept, leave"},
    {0x5F, 5, Rule::Play, "own place, after a correction"},
    {0x60, 1, Rule::Play, "swap weapons"},
    {0x61, 3, Rule::Play, "item onto the mercenary"},
    {0x62, 5, Rule::Play, "bring the mercenary back"},
    {0x63, 5, Rule::Play, "item from a grid into the belt"},
    {0x64, 0, Rule::No, "no such message"},
    {0x65, 0, Rule::No, "no such message"},
    {0x66, kInside, Rule::No, "Battle.net's Warden only"},
    {0x67, 46, Rule::Create, "the host's own client makes the game"},
    {0x68, 37, Rule::Join, "a guest's client joins"},
    {0x69, 1, Rule::Leave, "leave the game"},
    {0x6A, 1, Rule::No, "asks for a list of games"},
    {0x6B, 1, Rule::Enter, "ready to enter the world"},
    {0x6C, kInside, Rule::No, "the old upload: the character comes as a bundle"},
    {0x6D, 13, Rule::Ping, "ping"},
    {0x6E, 1, Rule::No, "nothing in the client sends it"},
    {0x6F, 0, Rule::No, "no such message"},
    {0x70, 1, Rule::No, "the server's own mark for a lost client"},
};

// Sizes from server to client: GetIncomingPacketSizeFromTableAndVariableSize.
constexpr int16_t kFromServer[] = {
    1, 8, 1, 12, 1, 1, 1, 6, 6, 11, 6, 6, 9, 13, 12, 16,  // 0x00
    16, 8, 26, 14, 18, 11, -1, 0, 15, 2, 2, 3, 5, 3, 4, 6,  // 0x10
    10, 12, 12, 13, 90, 90, -1, 40, 103, 97, 15, 16, 8, 0, 0, 0,  // 0x20; 0x2B is the shared stash's (StashWire.h), and its handler reads nothing wrong
    0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, -1, 8,  // 0x30
    13, 0, 6, 0, 0, 13, 0, 11, 11, 0, 0, 0, 16, 17, 7, 1,  // 0x40
    15, 14, 42, 10, 3, 0, 0, 14, 7, 26, 40, -1, 5, 6, 38, 5,  // 0x50
    7, 2, 7, 21, 0, 7, 7, 16, 21, 12, 12, 16, 16, 10, 1, 1,  // 0x60
    1, 1, 1, 32, 10, 13, 6, 2, 21, 6, 13, 8, 6, 18, 5, 10,  // 0x70
    0, 20, 29, 0, 0, 0, 0, 0, 0, 2, 6, 6, 11, 7, 10, 33,  // 0x80
    13, 26, 6, 8, -1, 13, 9, 1, 7, 16, 17, 7, -1, -1, 7, 8,  // 0x90
    10, 7, 8, 24, 3, 8, -1, 7, -1, 7, -1, 7, -1, 0, -1, -1,  // 0xA0
    1, 0, 53, -1, 5,  // 0xB0
};

// The standard compression, the only one accepted: how many bits each byte takes (gabHuffmanCodeLengths).
constexpr uint8_t kBits[256] = {
    1, 4, 6, 7, 7, 6, 7, 7, 7, 8, 7, 8, 8, 7, 9, 8,  // 0x00
    8, 8, 7, 6, 6, 7, 8, 8, 8, 9, 9, 10, 10, 8, 7, 8,  // 0x10
    8, 10, 10, 10, 10, 9, 10, 10, 9, 10, 10, 10, 10, 10, 10, 11,  // 0x20
    9, 9, 10, 10, 10, 10, 10, 10, 10, 10, 10, 9, 10, 10, 10, 10,  // 0x30
    9, 10, 10, 9, 10, 9, 10, 10, 10, 10, 10, 10, 9, 9, 10, 11,  // 0x40
    9, 8, 9, 10, 11, 9, 9, 10, 9, 10, 10, 10, 11, 10, 10, 10,  // 0x50
    10, 10, 9, 9, 9, 10, 10, 7, 7, 7, 10, 9, 8, 7, 10, 10,  // 0x60
    10, 11, 10, 10, 10, 10, 10, 10, 10, 10, 10, 11, 10, 10, 10, 10,  // 0x70
    7, 10, 10, 10, 11, 11, 11, 11, 11, 10, 10, 11, 11, 11, 11, 10,  // 0x80
    9, 11, 11, 10, 11, 9, 9, 9, 10, 11, 11, 11, 11, 11, 11, 11,  // 0x90
    10, 11, 10, 11, 11, 11, 11, 11, 11, 11, 11, 11, 11, 11, 11, 11,  // 0xA0
    10, 11, 11, 11, 11, 11, 11, 11, 10, 11, 11, 11, 11, 11, 11, 11,  // 0xB0
    10, 11, 10, 11, 11, 11, 11, 11, 11, 11, 11, 11, 11, 11, 10, 11,  // 0xC0
    11, 11, 11, 11, 11, 11, 11, 11, 11, 11, 11, 11, 11, 11, 11, 11,  // 0xD0
    10, 11, 10, 11, 11, 11, 11, 11, 10, 11, 11, 11, 11, 11, 11, 11,  // 0xE0
    10, 11, 11, 11, 11, 11, 11, 11, 10, 11, 11, 11, 11, 11, 11, 6,  // 0xF0
};
constexpr int kMostBits = 11;

constexpr size_t kMostFrame = 2 + (kMostGameMessage * kMostBits + 7) / 8;
constexpr uint32_t kGameVersion = 14;
constexpr uint8_t kGreeting = 0xAF, kPacked = 1, kGoodbye = 0xB0;

constexpr bool IsInOrder() {
    size_t nAt = 0;
    for (const Line& tLine : kFromClient)
        if (tLine.nNumber != nAt++ || (tLine.nSize == 0 && tLine.eRule != Rule::No))
            return false;
    return nAt == 0x71;
}
static_assert(IsInOrder(), "one line for each number, and none allowed without a size");
static_assert(sizeof kFromServer / sizeof kFromServer[0] == 0xB5);

uint32_t Word(const uint8_t* p) { return p[0] | p[1] << 8; }
uint32_t Long(const uint8_t* p) { return Word(p) | Word(p + 2) << 16; }

bool IsText(const uint8_t* p, size_t n) { return memchr(p, 0, n) != nullptr; }

constexpr size_t kMostFromServer = 0x200;                       // the client takes each message into so much (D2Client/Game/Game.cpp)
constexpr size_t kName = 16, kWords = 256, kTag = 4, kGuild = 28;  // room for a text with its end, in both the messages and the client

constexpr uint32_t kWorldActions = 0x5FC1F, kOwnedActions = 0xFA03E0;  // of 0x9C and 0x9D; any other halts the client

bool IsAction(uint32_t nSet, uint8_t nAction) { return nAction < 32 && (nSet >> nAction & 1) != 0; }

// Where the text at nAt ends, if that is inside the n bytes and inside its nRoom; else 0.
size_t AfterText(const uint8_t* p, size_t n, size_t nAt, size_t nRoom) {
    const void* pEnd = nAt < n ? memchr(p + nAt, 0, std::min(nRoom, n - nAt)) : nullptr;
    return pEnd ? size_t(static_cast<const uint8_t*>(pEnd) - p) + 1 : 0;
}
size_t AfterTwo(const uint8_t* p, size_t n, size_t nAt, size_t nRoom1, size_t nRoom2) {
    nAt = AfterText(p, n, nAt, nRoom1);
    return nAt ? AfterText(p, n, nAt, nRoom2) : 0;
}

// Length of the server's message at p, of which n bytes are here. 0: not whole, or not one that its handler in D2Client/Game/SCmd.cpp can read.
size_t ServerLength(const uint8_t* p, size_t n) {
    const auto fnSize = [&](size_t nHead, size_t nSize, size_t nLeast, size_t nMost) { return n >= nHead && nSize >= nLeast && nSize <= nMost ? nSize : 0; };
    const int nFixed = ServerMessageSize(p[0]);
    if (nFixed != kInside && size_t(nFixed) > n)
        return 0;
    switch (p[0]) {
    case 0x16:  // count at 3, nine bytes each from 4; a server puts nine empty ones behind them (SendNearbyUnitPositionPacket)
        return n >= 13 && p[3] > 0 && Word(p + 1) == size_t(13 + 9 * p[3]) ? Word(p + 1) : 0;
    case 0x26: return AfterTwo(p, n, 10, kName, kWords);
    case 0x27: return p[6] < 8 ? size_t(nFixed) : 0;
    case 0x3E: return fnSize(2, n < 2 ? 0 : p[1], 7, 14);
    case 0x59: return IsText(p + 6, kName) ? size_t(nFixed) : 0;
    case 0x5A: return IsText(p + 8, kName) && IsText(p + 24, kName) ? size_t(nFixed) : 0;
    case 0x5B: {
        const size_t nEnd = AfterTwo(p, n, 34, kTag, kGuild);
        return nEnd > 0 && IsText(p + 8, kName) && Word(p + 1) == nEnd ? nEnd : 0;
    }
    case 0x78: return IsText(p + 1, kName) ? size_t(nFixed) : 0;
    case 0x82: return IsText(p + 5, kName) ? size_t(nFixed) : 0;
    case 0x94: return fnSize(2, n < 2 ? 0 : size_t(3 * (p[1] + 2)), 9, 3 * (255 + 2));
    case 0x9C: return n > 2 && IsAction(kWorldActions, p[1]) ? fnSize(3, p[2], 9, 252) : 0;
    case 0x9D: return n > 2 && IsAction(kOwnedActions, p[1]) ? fnSize(3, p[2], 14, 252) : 0;
    case 0xA8: return fnSize(7, n < 7 ? 0 : p[6], 10, 255);
    case 0xAA: return fnSize(7, n < 7 ? 0 : p[6], 8, 255);
    case 0xAC: return fnSize(13, n < 13 ? 0 : p[12], 14, 255);
    }
    return nFixed == kInside ? 0 : size_t(nFixed);
}

// Numbers with a size that no host of ours sends, or that must never reach a guest. Null: may pass.
const char* RefusedFromServer(uint8_t nNumber) {
    switch (nNumber) {
    case 0xA6: return "0xA6: a new Runes.txt; no server of ours sends it";
    case 0xAE: return "0xAE: Battle.net's Warden only";
    case 0xAF: return "0xAF: a second greeting, or another compression";
    case 0xB2: return "0xB2: answers a question no guest may ask";
    case 0xB3: return "0xB3: the old saving; a save comes as a bundle";
    case 0xB4: return "0xB4: the server refused the player";
    }
    return nullptr;
}

// Length of the client's words at p: what D2GSSendChat writes. 0: the end isn't here yet, -1: it can't come any more.
int WordsLength(const uint8_t* p, size_t n) {
    size_t nAt = 3;
    for (const size_t nRoom : {kWords, kName, size_t(1)}) {
        const size_t nEnd = AfterText(p, n, nAt, nRoom);
        if (nEnd == 0)
            return n >= nAt + nRoom ? -1 : 0;
        nAt = nEnd;
    }
    return p[0] == 0x14 && nAt > 0x113 ? -1 : int(nAt);  // ReceiveOverheadMessage takes one less
}

struct Symbol {
    uint8_t nByte, nBits;
};

// The codes count up from the longest; every run of kMostBits bits leads to exactly one byte.
std::array<Symbol, 1 << kMostBits> MakeSymbols() {
    std::array<Symbol, 1 << kMostBits> aSymbols{};
    size_t nAt = 0;
    for (int nBits = kMostBits; nBits > 0; nBits--)
        for (int nByte = 0; nByte < 256; nByte++)
            if (kBits[nByte] == nBits)
                for (int n = 1 << (kMostBits - nBits); n > 0; n--)
                    aSymbols[nAt++] = {uint8_t(nByte), uint8_t(nBits)};
    return aSymbols;
}

constexpr bool IsWholeCode() {
    int nTaken = 0;
    for (const uint8_t nBits : kBits)
        nTaken += nBits < 1 || nBits > kMostBits ? 1 << 16 : 1 << (kMostBits - nBits);
    return nTaken == 1 << kMostBits;
}
static_assert(IsWholeCode(), "every row of bits is a byte's code, or begins with one");

// False: more than one message's room, or an end that is no filling.
bool Unpack(const uint8_t* p, size_t n, uint8_t (&aOut)[kMostGameMessage], size_t* pnOut) {
    static const auto s_aSymbols = MakeSymbols();
    uint32_t nHeld = 0;
    int nBits = 0;
    size_t nOut = 0;
    for (;;) {
        for (; nBits < kMostBits && n > 0; n--, nBits += 8)
            nHeld = nHeld << 8 | *p++;
        const uint32_t nNext = nBits >= kMostBits ? nHeld >> (nBits - kMostBits) : nHeld << (kMostBits - nBits);
        const Symbol tSymbol = s_aSymbols[nNext & ((1 << kMostBits) - 1)];
        if (tSymbol.nBits > nBits)
            break;
        if (nOut == kMostGameMessage)
            return false;
        aOut[nOut++] = tSymbol.nByte;
        nBits -= tSymbol.nBits;
        nHeld &= (1u << nBits) - 1;
    }
    *pnOut = nOut;
    return nOut > 0 && nBits < 8 && nHeld == 0;
}

}  // namespace

int ClientMessageSize(uint8_t nNumber) { return nNumber <= 0x70 ? kFromClient[nNumber].nSize : 0; }
int ServerMessageSize(uint8_t nNumber) { return nNumber < sizeof kFromServer / sizeof kFromServer[0] ? kFromServer[nNumber] : 0; }
int PackedBits(uint8_t nByte) { return kBits[nByte]; }

// ---- client to server ----

ClientStream::ClientStream(Who eWho, Logon tLogon) : m_eWho(eWho), m_tLogon(std::move(tLogon)) {}

bool ClientStream::Refuse(const char* szWhy) {
    m_szWhy = szWhy;
    std::vector<uint8_t>().swap(m_aHeld);
    return false;
}

bool ClientStream::Take(const uint8_t* p, size_t n, const Pass& fnPass) {
    if (m_szWhy)
        return false;
    m_aHeld.insert(m_aHeld.end(), p, p + n);
    size_t nAt = 0;
    while (nAt < m_aHeld.size()) {
        const uint8_t* pMessage = m_aHeld.data() + nAt;
        const size_t nLeft = m_aHeld.size() - nAt;
        if (pMessage[0] > 0x70)
            return Refuse("a number above 0x70");
        const Line& tLine = kFromClient[pMessage[0]];
        if (tLine.eRule == Rule::No)
            return Refuse(tLine.szWhat);
        if (const char* szWhy = NotNow(tLine.eRule))
            return Refuse(szWhy);
        const int nSize = tLine.nSize == kInside ? WordsLength(pMessage, nLeft) : tLine.nSize;
        if (nSize < 0)
            return Refuse("words longer than the game's");
        if (nSize == 0 || size_t(nSize) > nLeft)
            break;
        if (!Judge(pMessage, size_t(nSize), fnPass))
            return false;
        nAt += size_t(nSize);
    }
    m_aHeld.erase(m_aHeld.begin(), m_aHeld.begin() + ptrdiff_t(nAt));
    return true;
}

// The table of the phases. NotNow: why a message of this kind may not come now, null: it may.
const char* ClientStream::NotNow(Rule eRule) const {
    const bool bAnyTime = eRule == Rule::Ping || eRule == Rule::Leave;
    switch (m_ePhase) {
    case Phase::Admitted: return eRule == (m_eWho == Who::Host ? Rule::Create : Rule::Join) ? nullptr : "something else before the logon";
    case Phase::Joining: return bAnyTime || eRule == Rule::Enter ? nullptr : "not allowed while joining";
    case Phase::Playing: return bAnyTime || eRule == Rule::Play ? nullptr : "not allowed while playing";
    case Phase::Leaving: return bAnyTime || eRule == Rule::Play ? nullptr : "not allowed while leaving";
    }
    return "no such phase";
}

bool ClientStream::Judge(const uint8_t* p, size_t n, const Pass& fnPass) {
    const Rule eRule = kFromClient[p[0]].eRule;
    bool bPass = true;
    switch (m_ePhase) {
    case Phase::Admitted:
        if (!IsAgreedLogon(p))
            return Refuse("a logon other than agreed");
        m_ePhase = Phase::Joining;
        break;
    case Phase::Joining:
        if (eRule == Rule::Enter)
            m_ePhase = Phase::Playing;
        break;
    case Phase::Playing: bPass = eRule != Rule::Play || !m_bPaused; break;
    case Phase::Leaving: bPass = eRule == Rule::Ping; break;
    }
    if (eRule == Rule::Leave)
        m_ePhase = Phase::Leaving;
    if (bPass)
        fnPass(p, n);
    else
        m_nDropped++;
    return true;
}

// The fields of D2CltSysNewGameStrc and D2CltSysJoinGameStrc (D2Client/Game/Msg.h).
bool ClientStream::IsAgreedLogon(const uint8_t* p) const {
    const bool bCreate = p[0] == 0x67;
    const uint8_t* pName = p + 0x15;
    if (!IsText(pName, 16) || m_tLogon.sName.empty() || m_tLogon.sName != reinterpret_cast<const char*>(pName))
        return false;
    if (bCreate)
        return p[0x12] == m_tLogon.nClass && IsText(p + 1, 16);
    return p[7] == m_tLogon.nClass && Word(p + 5) == 1 && Long(p + 8) == kGameVersion;
}

// ---- server to client ----

bool ServerStream::Refuse(const char* szWhy) {
    m_szWhy = szWhy;
    std::vector<uint8_t>().swap(m_aHeld);
    return false;
}

bool ServerStream::Take(const uint8_t* p, size_t n, const Pass& fnPass, const Pass& fnMessage) {
    if (m_szWhy)
        return false;
    if (m_bEnded && n > 0)
        return Refuse("something after the end");
    m_aHeld.insert(m_aHeld.end(), p, p + n);
    size_t nAt = 0;
    while (nAt < m_aHeld.size()) {
        const uint8_t* pFrame = m_aHeld.data() + nAt;
        const size_t nLeft = m_aHeld.size() - nAt;
        size_t nSize = 2;
        if (!m_bGreeted) {
            if (pFrame[0] != kGreeting || (nLeft > 1 && pFrame[1] != kPacked))
                return Refuse("another greeting than 0xAF 0x01");
            if (nLeft < nSize)
                break;
            m_bGreeted = true;
            if (fnMessage)
                fnMessage(pFrame, nSize);
        } else {
            const size_t nHeader = pFrame[0] < 0xF0 ? 1 : 2;
            if (nLeft < nHeader)
                break;
            nSize = nHeader == 1 ? pFrame[0] : size_t(pFrame[0] & 0xF) << 8 | pFrame[1];
            if (nSize <= nHeader || (nHeader == 2 && nSize < 0xF0) || nSize > kMostFrame)
                return Refuse("a frame with a wrong length");
            if (nLeft < nSize)
                break;
            if (!Look(pFrame + nHeader, nSize - nHeader, fnMessage))
                return false;
        }
        fnPass(pFrame, nSize);
        nAt += nSize;
    }
    m_aHeld.erase(m_aHeld.begin(), m_aHeld.begin() + ptrdiff_t(nAt));
    return true;
}

bool ServerStream::Look(const uint8_t* p, size_t n, const Pass& fnMessage) {
    uint8_t aPlain[kMostGameMessage];
    size_t nPlain = 0;
    if (!Unpack(p, n, aPlain, &nPlain))
        return Refuse("a frame that can't be unpacked");
    for (size_t nAt = 0; nAt < nPlain;) {
        if (const char* szWhy = RefusedFromServer(aPlain[nAt]))
            return Refuse(szWhy);
        const size_t nSize = ServerLength(aPlain + nAt, nPlain - nAt);
        if (nSize == 0 || nSize > std::min(nPlain - nAt, kMostFromServer))
            return Refuse("a message with a wrong length");
        if (fnMessage)
            fnMessage(aPlain + nAt, nSize);
        nAt += nSize;
    }
    return true;
}

bool ServerStream::End(const Pass& fnPass, const Pass& fnMessage) {
    if (m_szWhy)
        return false;
    m_bEnded = true;
    if (m_aHeld.empty())
        return true;
    if (m_aHeld.size() != 1 || m_aHeld[0] != kGoodbye)
        return Refuse("cut inside a frame");
    m_aHeld.clear();
    const uint8_t nGoodbye = kGoodbye;
    if (fnMessage)
        fnMessage(&nGoodbye, 1);
    fnPass(&nGoodbye, 1);
    return true;
}

}  // namespace Win32Posix::Wifi

#endif
