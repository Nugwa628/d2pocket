// Wi-Fi play: the stream readers (WifiStream.h) against the game's own tables, packer and unpacker, and against recorded games.
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <set>
#include <string>
#include <thread>
#include <vector>

#include "Source/StormMac/Win32Posix/Tests/WifiEmpty.h"
#include "Source/StormMac/Win32Posix/WifiLimits.h"
#include "Source/StormMac/Win32Posix/WifiStream.h"

// The game's own, from D2Net/Src/Server.cpp, Fog/Src/D2Net.cpp and Fog/Source/SSComp.cpp.
namespace D2Net::Game::Server {
size_t GetIncomingPacketSizeFromTableAndVariableSize(char* pBytes, size_t pBytesSize, int* pExpectedSize);
int32_t GetOutgoingPacketSizeFromTableAndVariableSize(char* pBytes, size_t nSize, int* pSize);
}
namespace Fog::Src::D2Net {
void SentPacketLogClear();
uint32_t CompressPacket(char* pBuffer, uint32_t nBufferSize, char* pBytes, uint32_t nBytesSize);
int32_t DecompressPacket(char* pBuffer, uint32_t nBufferSize, char* pBytes, uint32_t nBytesSize);
}
namespace Fog::Source::SSComp {
extern uint8_t gabHuffmanCodeLengths[256];
}

using namespace Win32Posix::Wifi;

namespace {

using Bytes = std::vector<uint8_t>;
using List = std::vector<Bytes>;
using Who = ClientStream::Who;

Bytes operator+(Bytes a, const Bytes& b) {
    a.insert(a.end(), b.begin(), b.end());
    return a;
}

int GameSize(bool bClient, const Bytes& a) {
    int nSize = 0;
    Bytes b = a;
    b.resize(b.size() + 0x300);  // the game's rule for 0x26 doesn't stop at the end
    char* p = reinterpret_cast<char*>(b.data());
    const bool bKnown = bClient ? D2Net::Game::Server::GetOutgoingPacketSizeFromTableAndVariableSize(p, a.size(), &nSize) != 0
                                : D2Net::Game::Server::GetIncomingPacketSizeFromTableAndVariableSize(p, a.size(), &nSize) != 0;
    return bKnown ? nSize : 0;
}

Bytes Frame(const Bytes& aPlain) {
    Bytes a(1100), b = aPlain;
    const uint32_t n = Fog::Src::D2Net::CompressPacket(reinterpret_cast<char*>(a.data()) + 2, 1032, reinterpret_cast<char*>(b.data()), uint32_t(b.size()));
    const uint32_t nHeader = n + 1 < 0xF0 ? 1 : 2, nAll = n + nHeader;
    a.resize(n + 2);
    if (nHeader == 1) {
        a.erase(a.begin());
        a[0] = uint8_t(nAll);
    } else {
        a[0] = uint8_t(nAll >> 8 | 0xF0);
        a[1] = uint8_t(nAll);
    }
    return a;
}

Bytes Message(int nNumber, size_t nSize) {
    Bytes a(nSize);
    a[0] = uint8_t(nNumber);
    return a;
}

const Bytes kJoin = [] {
    Bytes a = Message(0x68, 0x25);
    a[5] = 1;
    a[7] = 3;
    a[8] = 14;
    memcpy(&a[0x15], "Bram", 4);
    return a;
}();
const Bytes kCreate = [] {
    Bytes a = Message(0x67, 0x2E);
    a[0x12] = 3;
    memcpy(&a[0x15], "Bram", 4);
    return a;
}();
const Bytes kEnter{0x6B}, kLeave{0x69}, kPing = Message(0x6D, 13), kWalk{1, 1, 0, 2, 0}, kGreet{0xAF, 1};
const Bytes kChat = Bytes{0x15, 1, 0} + Bytes{'h', 'i', 0, 'M', 'a', 'i', 'r', 'a', 0, 0};
const Logon kBram{"Bram", 3};

// What came out of one reader, whichever way the bytes went in.
struct Out {
    List aPassed, aMessages;
    bool bFine = true, bWhole = false;
    std::string sWhy;
    uint32_t nDropped = 0;
    Phase ePhase{};
    bool operator==(const Out& o) const {
        return aPassed == o.aPassed && aMessages == o.aMessages && bFine == o.bFine && bWhole == o.bWhole && sWhy == o.sWhy && nDropped == o.nDropped && ePhase == o.ePhase;
    }
};

struct Reader {
    bool bClient;
    ClientStream tClient;
    ServerStream tServer;
    Out tOut;
    Reader(bool bFromClient, Who eWho, const Logon& tLogon) : bClient(bFromClient), tClient(eWho, tLogon) {}
    void Take(const uint8_t* p, size_t n) {
        const Bytes a(p, p + n);  // a block of its own, so that the address checker sees its end
        const Pass fnPass = [&](const uint8_t* q, size_t m) { tOut.aPassed.emplace_back(q, q + m); };
        const Pass fnMessage = [&](const uint8_t* q, size_t m) { tOut.aMessages.emplace_back(q, q + m); };
        const bool bNow = bClient ? tClient.Take(a.data(), n, fnPass) : tServer.Take(a.data(), n, fnPass, fnMessage);
        CHECK(tOut.bFine || !bNow);
        tOut.bFine = bNow;
    }
    Out End() {
        const Pass fnPass = [&](const uint8_t* q, size_t m) { tOut.aPassed.emplace_back(q, q + m); };
        const Pass fnMessage = [&](const uint8_t* q, size_t m) { tOut.aMessages.emplace_back(q, q + m); };
        tOut.bWhole = bClient ? tClient.IsWhole() : tServer.End(fnPass, fnMessage);
        const char* szWhy = bClient ? tClient.Why() : tServer.Why();
        tOut.sWhy = szWhy ? szWhy : "";
        tOut.nDropped = tClient.Dropped();
        tOut.ePhase = tClient.Now();
        return tOut;
    }
};

Out Read(bool bClient, const Bytes& a, size_t nPiece = SIZE_MAX, Who eWho = Who::Guest, const Logon& tLogon = kBram) {
    Reader t(bClient, eWho, tLogon);
    for (size_t nAt = 0; nAt < a.size(); nAt += std::min(nPiece, a.size() - nAt))
        t.Take(a.data() + nAt, std::min(nPiece, a.size() - nAt));
    return t.End();
}

Out ReadCut(bool bClient, const Bytes& a, size_t nCut, Who eWho = Who::Guest, const Logon& tLogon = kBram) {
    Reader t(bClient, eWho, tLogon);
    t.Take(a.data(), nCut);
    t.Take(a.data() + nCut, a.size() - nCut);
    return t.End();
}

// ---- against the game ----

void TestTables() {
    for (int n = 0; n < 0x100; n++) {
        const int nOurs = ClientMessageSize(uint8_t(n)), nGame = GameSize(true, Message(n, 0x200));
        if (n == 0xFF)
            CHECK(nOurs == 0 && nGame == 16);  // Battle.net's own; no table line, so refused
        else if (nOurs >= 0 ? nOurs != nGame : (n != 0x14 && n != 0x15 && n != 0x66 && n != 0x6C))
            Check(false, __FILE__, n, "a client message has another size in the game (line: its number)");
        Bytes a = Message(n, 0x200);
        const int nServer = ServerMessageSize(uint8_t(n));
        const int nFirst = GameSize(false, a);
        std::fill(a.begin() + 1, a.end(), uint8_t(n == 0xAE ? 1 : 0x55));  // 0xAE counts only up to 0x1FD
        a[0x1FE] = a[0x1FF] = 0;
        const int nSecond = GameSize(false, a);
        if (nServer >= 0 ? nServer != nFirst || nServer != nSecond : nFirst == nSecond && n != 0xB3)
            Check(false, __FILE__, n, "a server message has another size in the game (line: its number)");
        CHECK(PackedBits(uint8_t(n)) == Fog::Source::SSComp::gabHuffmanCodeLengths[n]);
    }
}

// The messages with a length, a count or a text inside: what passes is what the game takes AND what its handler reads. The limits stand in
// D2Client/Game/SCmd.cpp (the handlers) and D2Game/Game/SCmd.cpp (what a server builds).
Bytes Update(int nCount) {
    Bytes a = Message(0x16, size_t(13 + 9 * nCount));
    a[1] = uint8_t(a.size());
    a[2] = uint8_t(a.size() >> 8);
    a[3] = uint8_t(nCount);
    return a;
}
Bytes NewClient(size_t nName, size_t nTag, size_t nGuild) {
    Bytes a = Message(0x5B, 34) + Bytes(nTag, 't') + Bytes{0} + Bytes(nGuild, 'g') + Bytes{0};
    a[1] = uint8_t(a.size());
    a[2] = uint8_t(a.size() >> 8);
    std::fill(a.begin() + 8, a.begin() + 8 + ptrdiff_t(nName), uint8_t('n'));
    return a;
}
Bytes Said(size_t nName, size_t nText) { return Message(0x26, 10) + Bytes(nName, 'n') + Bytes{0} + Bytes(nText, 't') + Bytes{0}; }
Bytes Skills(int nCount) {
    Bytes a = Message(0x94, size_t(6 + 3 * nCount));
    a[1] = uint8_t(nCount);
    return a;
}
Bytes Sized(int nNumber, size_t nWhere, size_t nSize, uint8_t nAction = 0) {
    Bytes a = Message(nNumber, std::max<size_t>(nSize, nWhere + 1));
    a[1] = nAction;
    a[nWhere] = uint8_t(nSize);
    return a;
}

bool Passes(const Bytes& a) {
    if (a.size() > 0x204)
        return false;  // no frame has room for it; TestPacking
    const Out t = Read(false, kGreet + Frame(a));
    if (t.bFine)
        CHECK(t.aMessages.size() == 2 && t.aMessages[1] == a && GameSize(false, a) == int(a.size()));
    return t.bFine;
}

void TestInside() {
    for (int n = 0; n < 0x100; n++)
        if (Passes(Update(n)) != (n >= 1 && n <= 55))
            Check(false, __FILE__, n, "0x16: 1 to 55 units (line: the count)");
    for (const int nWrong : {-9, -1, 1, 9}) {
        Bytes a = Update(5);
        a[1] = uint8_t(a[1] + nWrong);
        a.resize(size_t(int(a.size()) + nWrong));
        CHECK(!Passes(a));
    }
    Bytes aFar = Update(1);
    aFar[3] = 255;  // the handler would read 1.8 KB past the buffer
    CHECK(!Passes(aFar));

    CHECK(Passes(NewClient(0, 0, 0)) && Passes(NewClient(15, 3, 27)));
    CHECK(!Passes(NewClient(16, 0, 0)));  // each is copied by strcpy into the roster: 16, 4 and 28 bytes
    CHECK(!Passes(NewClient(4, 4, 0)));
    CHECK(!Passes(NewClient(4, 0, 28)));
    CHECK(!Passes(NewClient(4, 200, 200)));
    for (const int nWrong : {-1, 1, 40}) {
        Bytes a = NewClient(4, 2, 5);
        a.resize(a.size() + size_t(std::max(nWrong, 0)));
        a[1] = uint8_t(a[1] + nWrong);
        CHECK(!Read(false, kGreet + Frame(a)).bFine);
    }

    CHECK(Passes(Said(0, 0)) && Passes(Said(15, 255)) && !Passes(Said(16, 0)) && !Passes(Said(0, 256)));
    const Bytes aChat = Said(4, 2);
    for (size_t n = 1; n < aChat.size(); n++)
        CHECK(!Read(false, kGreet + Frame(Bytes(aChat.begin(), aChat.begin() + ptrdiff_t(n)))).bFine);

    // A single message above 0x200 doesn't fit the client's buffer (D2Client/Game/Game.cpp); two together may fill a frame.
    for (int n = 0; n < 0x100; n++)
        if (Passes(Skills(n)) != (n >= 1 && n <= 168))
            Check(false, __FILE__, n, "0x94: 1 to 168 skills (line: the count)");
    CHECK(Read(false, kGreet + Frame(Skills(168) + Message(0x07, 6))).bFine);

    // The items: past the head there has to be something, the handler of 0x9C copies 252 bytes, and an unknown action halts the client.
    const std::set<int> aWorld = {0, 1, 2, 3, 4, 10, 11, 12, 13, 14, 15, 16, 18}, aOwned = {5, 6, 7, 8, 9, 17, 19, 20, 21, 22, 23};
    for (int n = 0; n < 0x100; n++) {
        if (Passes(Sized(0x9C, 2, 40, uint8_t(n))) != (aWorld.count(n) != 0) || Passes(Sized(0x9D, 2, 40, uint8_t(n))) != (aOwned.count(n) != 0))
            Check(false, __FILE__, n, "0x9C, 0x9D: other actions (line: the action)");
        const bool bWorld = n > 8 && n <= 252, bOwned = n > 13 && n <= 252;
        if (Passes(Sized(0x9C, 2, size_t(n))) != bWorld || Passes(Sized(0x9D, 2, size_t(n), 6)) != bOwned)
            Check(false, __FILE__, n, "0x9C, 0x9D: other sizes (line: the size)");
        // Bit streams: the least that says anything, 9 bits, 8 bits, 8 bits; 0x3E: 37 to 95 bits.
        if (Passes(Sized(0xA8, 6, size_t(n))) != (n >= 10) || Passes(Sized(0xAA, 6, size_t(n))) != (n >= 8) || Passes(Sized(0xAC, 12, size_t(n))) != (n >= 14) ||
            Passes(Sized(0x3E, 1, size_t(n))) != (n >= 7 && n <= 14))
            Check(false, __FILE__, n, "0x3E, 0xA8, 0xAA, 0xAC: other sizes (line: the size)");
    }
    for (const size_t n : {size_t(6), size_t(20), size_t(294)})  // 288 bytes into Runes.txt, whatever the size says; no server sends it
        CHECK(!Passes(Sized(0xA6, 2, n)));

    // A fixed size, but a count or a text inside.
    Bytes a = Message(0x27, 40);
    for (int n = 0; n < 0x100; n++) {
        a[6] = uint8_t(n);
        CHECK(Passes(a) == (n < 8));
    }
    const std::vector<std::pair<int, size_t>> aTexts = {{0x59, 6}, {0x5A, 8}, {0x5A, 24}, {0x78, 1}, {0x82, 5}};
    for (const auto& [nNumber, nAt] : aTexts)
        for (const size_t nLetters : {size_t(0), size_t(15), size_t(16)}) {
            a = Message(nNumber, size_t(ServerMessageSize(uint8_t(nNumber))));
            std::fill(a.begin() + ptrdiff_t(nAt), a.begin() + ptrdiff_t(nAt + nLetters), uint8_t('x'));
            CHECK(Passes(a) == (nLetters < 16));
        }
}

void TestPacking() {
    uint32_t nRandom = 1;
    const auto fnRandom = [&] { return (nRandom = nRandom * 1103515245 + 12345) >> 16; };
    for (int nRound = 0; nRound < 20000; nRound++) {
        // A pong repeated: 0x8F has 33 free bytes, so every byte value and every filling comes up.
        Bytes aPlain;
        for (uint32_t n = 1 + fnRandom() % 15; n > 0; n--) {
            Bytes a = Message(0x8F, 33);
            for (size_t i = 1; i < a.size(); i++)
                a[i] = uint8_t(fnRandom());
            aPlain = aPlain + a;
        }
        const Out t = Read(false, kGreet + Frame(aPlain));
        Bytes aBack;
        for (size_t i = 1; i < t.aMessages.size(); i++)
            aBack = aBack + t.aMessages[i];
        if (!t.bFine || aBack != aPlain) {
            CHECK(!"unpacked otherwise than packed");
            break;
        }
    }
    // The end of a frame: set bits, a whole byte too many, and more than a message's room.
    const Bytes aGood = Frame({0x05});
    CHECK(Read(false, kGreet + aGood).bFine);
    Bytes a = aGood;
    a.back() |= 1;
    CHECK(!Read(false, kGreet + a).bFine);
    a = aGood;
    a[0]++;
    a.push_back(0);
    CHECK(!Read(false, kGreet + a).bFine);
    CHECK(Read(false, kGreet + Frame(Bytes(0x204, 0))).bFine);
    CHECK(!Read(false, kGreet + Frame(Bytes(0x205, 0))).bFine);
}

// ---- client to server ----

// From MESSAGES.md of the recordings, not from the list under test: recorded, or with a place in the client that sends it.
const std::set<int> kPlay = {
    0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08, 0x09, 0x0A, 0x0C, 0x0D, 0x0E, 0x0F, 0x10, 0x11, 0x13, 0x14, 0x15, 0x16, 0x17, 0x18, 0x19, 0x1A, 0x1B, 0x1C,
    0x1D, 0x1E, 0x1F, 0x20, 0x21, 0x23, 0x24, 0x25, 0x26, 0x27, 0x28, 0x29, 0x2A, 0x2F, 0x30, 0x31, 0x32, 0x33, 0x34, 0x35, 0x36, 0x37, 0x38, 0x3A, 0x3B, 0x3C,
    0x3D, 0x3E, 0x3F, 0x40, 0x41, 0x44, 0x48, 0x49, 0x4B, 0x4C, 0x4D, 0x4F, 0x50, 0x51, 0x53, 0x54, 0x58, 0x59, 0x5D, 0x5E, 0x5F, 0x60, 0x61, 0x62, 0x63};

void TestEveryNumber() {
    enum { kAdmitted, kJoining, kPlaying, kPaused, kLeaving, kStates };
    for (const Who eWho : {Who::Guest, Who::Host})
        for (int nState = 0; nState < kStates; nState++)
            for (int n = 0; n < 0x100; n++) {
                Bytes a = n == 0x68 ? kJoin : n == 0x67 ? kCreate : Message(n, size_t(std::max(1, ClientMessageSize(uint8_t(n)))));
                if (n == 0x14 || n == 0x15)
                    a = Message(n, 6);
                if (n == 0x66 || n == 0x6C)
                    a = Message(n, 7);
                Reader t(true, eWho, kBram);
                const Bytes aBefore = (nState > kAdmitted ? (eWho == Who::Host ? kCreate : kJoin) : Bytes{}) + (nState > kJoining ? kEnter : Bytes{}) +
                                      (nState == kLeaving ? kLeave : Bytes{});
                t.Take(aBefore.data(), aBefore.size());
                t.tClient.SetPaused(nState == kPaused);
                CHECK(t.tOut.bFine);
                t.tOut.aPassed.clear();
                t.Take(a.data(), a.size());
                const Out o = t.End();
                const bool bPlay = kPlay.count(n) != 0;
                bool bFine = false, bPass = false;
                switch (nState) {
                case kAdmitted: bFine = bPass = n == (eWho == Who::Host ? 0x67 : 0x68); break;
                case kJoining: bFine = bPass = n == 0x6B || n == 0x6D || n == 0x69; break;
                case kPlaying: bFine = bPass = bPlay || n == 0x6D || n == 0x69; break;
                case kPaused: bFine = bPlay || n == 0x6D || n == 0x69; bPass = n == 0x6D || n == 0x69; break;
                case kLeaving: bFine = bPlay || n == 0x6D || n == 0x69; bPass = n == 0x6D; break;
                }
                if (o.bFine != bFine || o.aPassed != (bPass ? List{a} : List{}) || o.nDropped != uint32_t(bFine && !bPass) || o.sWhy.empty() != bFine) {
                    printf("number 0x%02X, state %d, %s: %s\n", n, nState, eWho == Who::Host ? "host" : "guest", o.sWhy.c_str());
                    CHECK(!"the list says something else");
                }
            }
}

// A number that isn't allowed now ends the stream at its first byte: nobody waits for the rest.
void TestFirstByte() {
    const std::pair<Bytes, uint8_t> aWrong[] = {{{}, 0x01}, {{}, 0x67}, {{}, 0x15}, {kJoin, 0x01}, {kJoin, 0x68}, {kJoin, 0x15}, {kJoin + kEnter, 0x68}, {kJoin + kEnter + kLeave, 0x68}};
    for (const auto& [aBefore, nByte] : aWrong) {
        const Out t = Read(true, aBefore + Bytes{nByte});
        CHECK(!t.bFine && !t.sWhy.empty());
    }
}

void TestLogon() {
    CHECK(Read(true, kJoin).bFine);
    const auto fnChanged = [](const Bytes& aFrom, size_t nAt, uint8_t nTo) { Bytes a = aFrom; a[nAt] = nTo; return a; };
    CHECK(!Read(true, fnChanged(kJoin, 0x15, 'b')).bFine);
    CHECK(!Read(true, fnChanged(kJoin, 0x19, 'x')).bFine);
    CHECK(!Read(true, fnChanged(kJoin, 0x18, 0)).bFine);
    CHECK(!Read(true, fnChanged(kJoin, 7, 4)).bFine);
    CHECK(!Read(true, fnChanged(kJoin, 8, 13)).bFine);
    CHECK(!Read(true, fnChanged(kJoin, 11, 1)).bFine);
    CHECK(!Read(true, fnChanged(kJoin, 5, 2)).bFine);
    CHECK(!Read(true, fnChanged(kJoin, 6, 1)).bFine);
    Bytes a = kJoin;
    std::fill(a.begin() + 0x15, a.end(), uint8_t('B'));
    CHECK(!Read(true, a, SIZE_MAX, Who::Guest, {std::string(16, 'B'), 3}).bFine);
    // Without an end inside the message, though the bytes behind it go on and end the name just as agreed.
    CHECK(Read(true, a + Bytes{'B', 'B', 'B', 0}, SIZE_MAX, Who::Guest, {std::string(19, 'B'), 3}).aPassed.empty());
    a = kCreate;
    std::fill(a.begin() + 0x15, a.begin() + 0x25, uint8_t('B'));
    CHECK(!Read(true, a, SIZE_MAX, Who::Host, {std::string(16, 'B'), 3}).bFine);
    CHECK(!Read(true, fnChanged(kJoin, 0x15, 0), SIZE_MAX, Who::Guest, {"", 3}).bFine);
    CHECK(Read(true, kCreate, SIZE_MAX, Who::Host).bFine);
    CHECK(!Read(true, fnChanged(kCreate, 0x12, 1), SIZE_MAX, Who::Host).bFine);
    CHECK(!Read(true, fnChanged(kCreate, 0x15, 'C'), SIZE_MAX, Who::Host).bFine);
    a = kCreate;
    std::fill(a.begin() + 1, a.begin() + 17, uint8_t('g'));
    CHECK(!Read(true, a, SIZE_MAX, Who::Host).bFine);
    // Each only once.
    CHECK(!Read(true, kJoin + kJoin).bFine);
    CHECK(!Read(true, kJoin + kEnter + kEnter).bFine);
}

void TestClientStream() {
    const Bytes aAll = kJoin + kPing + kEnter + kWalk + kChat + kPing + kWalk + kLeave + kPing + kWalk;
    const Out tWhole = Read(true, aAll);
    CHECK(tWhole.bFine && tWhole.bWhole && tWhole.nDropped == 1 && tWhole.ePhase == Phase::Leaving);
    CHECK((tWhole.aPassed == List{kJoin, kPing, kEnter, kWalk, kChat, kPing, kWalk, kLeave, kPing}));
    for (size_t n = 0; n <= aAll.size(); n++) {
        CHECK(ReadCut(true, aAll, n) == tWhole);
        CHECK(n == 0 || Read(true, aAll, n) == tWhole);
    }
    CHECK(!Read(true, kJoin + kEnter + Bytes(kWalk.begin(), kWalk.end() - 1)).bWhole);
    // Refused stays refused, and what came before it was passed.
    const Out t = Read(true, kJoin + kEnter + kWalk + Bytes{0x6C, 1, 1, 0, 0, 0, 0, 0} + kWalk, 1);
    CHECK(!t.bFine && (t.aPassed == List{kJoin, kEnter, kWalk}));
    // The game's own client copies 255 letters, a name of 15 and an empty third text (D2Client/Game/Msg.cpp); the server takes 0x113 of 0x14.
    const auto fnWords = [](int nNumber, size_t nWords, size_t nTo, size_t nMore) {
        return Bytes{uint8_t(nNumber), 1, 0} + Bytes(nWords, 'x') + Bytes{0} + Bytes(nTo, 'y') + Bytes{0} + Bytes(nMore, 'z') + Bytes{0};
    };
    const auto fnSays = [&](const Bytes& a) {
        const Out tAll = Read(true, kJoin + kEnter + a), tOne = Read(true, kJoin + kEnter + a, 1);
        CHECK(tAll == tOne && (!tAll.bFine || (tAll.aPassed.size() == 3 && tAll.aPassed[2] == a && GameSize(true, a) == int(a.size()))));
        return tAll.bFine;
    };
    for (const int nNumber : {0x14, 0x15}) {
        CHECK(fnSays(fnWords(nNumber, 0, 0, 0)));
        CHECK(fnSays(fnWords(nNumber, 255, 14, 0)));
        CHECK(fnSays(fnWords(nNumber, 255, 15, 0)) == (nNumber == 0x15));
        CHECK(!fnSays(fnWords(nNumber, 256, 0, 0)));
        CHECK(!fnSays(fnWords(nNumber, 5, 16, 0)));
        CHECK(!fnSays(fnWords(nNumber, 5, 5, 1)));
        CHECK(Read(true, kJoin + kEnter + Bytes{uint8_t(nNumber), 1, 0} + Bytes(255, 'x')).bFine);  // its end may still come
        CHECK(!Read(true, kJoin + kEnter + Bytes{uint8_t(nNumber), 1, 0} + Bytes(256, 'x')).bFine);
    }
    // After a refusal: nothing more passes, nothing is kept, and it isn't whole.
    ClientStream tRefused(Who::Guest, kBram);
    int nPassed = 0;
    const Pass fnCount = [&](const uint8_t*, size_t) { nPassed++; };
    const Bytes aHalf = kJoin + kEnter + Bytes(kWalk.begin(), kWalk.end() - 1);
    CHECK(tRefused.Take(aHalf.data(), aHalf.size(), fnCount) && tRefused.Room() > 0 && nPassed == 2);
    const Bytes aBad{0, 0xFF};
    CHECK(!tRefused.Take(aBad.data(), 2, fnCount) && nPassed == 3 && tRefused.Room() == 0 && !tRefused.IsWhole());
    CHECK(!tRefused.Take(kPing.data(), kPing.size(), fnCount) && nPassed == 3 && tRefused.Room() == 0 && !tRefused.IsWhole());
    CHECK(!tRefused.Take(nullptr, 0, fnCount));
    // The pause counts between messages, also when one is half here.
    Reader r(true, Who::Guest, kBram);
    const Bytes a = kJoin + kEnter + kWalk;
    r.Take(a.data(), a.size() - 2);
    r.tClient.SetPaused(true);
    r.Take(a.data() + a.size() - 2, 2);
    r.Take(kPing.data(), kPing.size());
    r.tClient.SetPaused(false);
    r.Take(kWalk.data(), kWalk.size());
    const Out o = r.End();
    CHECK(o.bFine && o.nDropped == 1 && (o.aPassed == List{kJoin, kEnter, kPing, kWalk}));
}

// ---- server to client ----

void TestServerStream() {
    const Bytes aPong = Message(0x8F, 33), aInit{0}, aNight{0x05};
    Bytes aBig = Said(15, 200);
    for (size_t i = 10; i < aBig.size(); i++)
        aBig[i] = aBig[i] ? 0xB7 : 0;
    const Bytes aFrames[] = {Frame(aPong), Frame(aBig), Frame(aInit + aNight + aPong)};
    CHECK(aFrames[1].size() > 0xF0);
    const Bytes aAll = kGreet + aFrames[0] + aFrames[1] + aFrames[2] + Bytes{0xB0};
    const Out tWhole = Read(false, aAll);
    CHECK(tWhole.bFine && tWhole.bWhole);
    CHECK((tWhole.aPassed == List{kGreet, aFrames[0], aFrames[1], aFrames[2], {0xB0}}));
    CHECK((tWhole.aMessages == List{kGreet, aPong, aBig, aInit, aNight, aPong, {0xB0}}));
    for (size_t n = 0; n <= aAll.size(); n++)
        CHECK(ReadCut(false, aAll, n) == tWhole);
    CHECK(Read(false, aAll, 1) == tWhole);
    // Another greeting: another compression, none, or no greeting.
    CHECK(!Read(false, Bytes{0xAF, 0x81} + Bytes(128, 0x77)).bFine);
    CHECK(!Read(false, {0xAF, 0}).bFine);
    CHECK(!Read(false, aFrames[0]).bFine);
    CHECK(!Read(false, {0xB0}).bFine);
    // Another table later on, and what must never reach a guest.
    Bytes aTable = Bytes{0xAF, 0x81} + Bytes(128, 0x77);
    for (const Bytes& a : {aTable, kGreet, Message(0xB3, 8), Message(0xB4, 5), Message(0xB2, 0x35), Message(0xAE, 3), Sized(0xA6, 2, 294), Message(0xB1, 1), Message(0xB5, 1), Message(0xFF, 16), Message(0x17, 9)}) {
        CHECK(!Read(false, kGreet + Frame(a)).bFine);
        const Out t = Read(false, kGreet + Frame(aPong) + Frame(aPong + a) + Frame(aPong));
        CHECK(!t.bFine && t.aPassed.size() == 2);
        char szNumber[8];
        snprintf(szNumber, sizeof szNumber, "0x%02X:", a[0]);
        CHECK((t.sWhy.compare(0, 5, szNumber) == 0) == (std::set<int>{0xA6, 0xAE, 0xAF, 0xB2, 0xB3, 0xB4}.count(a[0]) != 0));  // refused for its number, not for its length
    }
    // The packed goodbye is an ordinary message; the bare one is only the very last byte.
    CHECK(Read(false, kGreet + Frame({0xB0}) + Frame(aPong) + Bytes{0xB0}).bWhole);
    CHECK(!Read(false, kGreet + Bytes{0xB0, 1}).bWhole);
    CHECK(!Read(false, kGreet + Bytes{0xB1}).bWhole);
    CHECK(!Read(false, Bytes{0xAF}).bWhole);
    Reader r(false, Who::Guest, kBram);
    r.Take(kGreet.data(), 2);
    CHECK(r.End().bWhole);
    r.Take(aFrames[0].data(), 1);
    CHECK(!r.tOut.bFine);
    // Refused stays refused, and nothing is kept.
    ServerStream tRefused;
    int nPassed = 0;
    const Pass fnCount = [&](const uint8_t*, size_t) { nPassed++; };
    const Bytes aBad = kGreet + Frame({0xB4, 0, 0, 0, 0}) + aFrames[1];
    CHECK(!tRefused.Take(aBad.data(), aBad.size(), fnCount) && nPassed == 1 && tRefused.Room() == 0);
    CHECK(!tRefused.Take(aFrames[0].data(), aFrames[0].size(), fnCount) && !tRefused.Take(nullptr, 0, fnCount));
    CHECK(!tRefused.End(fnCount) && nPassed == 1 && tRefused.Room() == 0);
    // Frame headers: no content, two bytes where one does, longer than any frame can be.
    for (const Bytes& a : {Bytes{0}, Bytes{1}, Bytes{0xF0, 2}, Bytes{0xF0, 0}, Bytes{0xF0, 0xEF}, Bytes{0xF2, 0xC9}, Bytes{0xFF, 0xFF}})
        CHECK(!Read(false, kGreet + a).bFine);
    CHECK(Read(false, kGreet + Bytes{0xF2, 0xC8}).bFine);
    CHECK(!Read(false, kGreet + Frame({0x01, 0, 0, 0, 0, 0, 0})).bFine);  // one byte short
}

// ---- recorded games ----

struct Side {
    Bytes aAll;
    bool bCut = false;
};

// One line per piece, as Tests/wifi/relay.py writes them.
std::map<std::pair<int, char>, Side> LoadRecording(const std::filesystem::path& tPath) {
    std::map<std::pair<int, char>, Side> aSides;
    std::ifstream tFile(tPath);
    for (std::string s; std::getline(tFile, s);) {
        const size_t nConn = s.find("\"conn\": "), nWay = s.find("\"way\": \""), nHex = s.find("\"hex\": \"");
        if (nConn == std::string::npos || nWay == std::string::npos)
            continue;
        Side& tSide = aSides[{atoi(s.c_str() + nConn + 8), s[nWay + 8]}];
        if (nHex == std::string::npos) {
            tSide.bCut = s.find("\"end\": \"eof\"") == std::string::npos;
            continue;
        }
        for (size_t i = nHex + 8; s[i] != '"'; i += 2)
            tSide.aAll.push_back(uint8_t(std::stoi(s.substr(i, 2), nullptr, 16)));
    }
    return aSides;
}

struct Sums {
    int nStreams = 0, nMessages = 0, nOld = 0;
    size_t nCuts = 0;
};

// The game's own functions say what was in the stream; the old upload and the old saving are taken out, and must be refused.
void TestSide(bool bClient, const Side& tSide, Sums* ptSums) {
    Bytes aKept, aOld;
    List aMessages, aPassed;
    const Bytes& a = tSide.aAll;
    size_t nAt = 0;
    if (!bClient) {
        aPassed = aMessages = {kGreet};
        aKept = kGreet;
        nAt = 2;
    }
    while (nAt < a.size()) {
        if (bClient) {
            const Bytes aRest(a.begin() + ptrdiff_t(nAt), a.end());
            const int nSize = GameSize(true, aRest);
            if (nSize <= 0 || size_t(nSize) > aRest.size())
                break;
            const Bytes aOne(aRest.begin(), aRest.begin() + nSize);
            nAt += size_t(nSize);
            if (aOne[0] == 0x6C) {
                if (aOld.empty())
                    aOld = aKept + aOne;
                ptSums->nOld++;
                continue;
            }
            aKept = aKept + aOne;
            aMessages.push_back(aOne);
            aPassed.push_back(aOne);
            continue;
        }
        if (nAt + 1 == a.size() && a[nAt] == 0xB0) {
            aKept.push_back(0xB0);
            aMessages.push_back({0xB0});
            aPassed.push_back({0xB0});
            nAt++;
            break;
        }
        const size_t nHeader = a[nAt] < 0xF0 ? 1 : 2;
        const size_t nFrame = nHeader == 1 ? a[nAt] : size_t(a[nAt] & 0xF) << 8 | a[nAt + 1];
        if (nAt + nFrame > a.size())
            break;
        const Bytes aFrame(a.begin() + ptrdiff_t(nAt), a.begin() + ptrdiff_t(nAt + nFrame));
        nAt += nFrame;
        Bytes aPlain(0x1000), aIn = aFrame;
        const int nPlain = Fog::Src::D2Net::DecompressPacket(reinterpret_cast<char*>(aPlain.data()), 0x1000, reinterpret_cast<char*>(aIn.data() + nHeader), uint32_t(nFrame - nHeader));
        aPlain.resize(size_t(nPlain));
        List aInside;
        bool bOld = false;
        for (Bytes b = aPlain; !b.empty();) {
            const int nSize = GameSize(false, b);
            if (nSize <= 0 || size_t(nSize) > b.size()) {
                CHECK(!"the game can't split its own frame");
                return;
            }
            aInside.emplace_back(b.begin(), b.begin() + nSize);
            bOld |= b[0] == 0xB3;
            b.erase(b.begin(), b.begin() + nSize);
        }
        if (bOld) {
            CHECK(aInside.size() == 1);
            if (aOld.empty())
                aOld = aKept + aFrame;
            ptSums->nOld++;
            continue;
        }
        aKept = aKept + aFrame;
        aMessages.insert(aMessages.end(), aInside.begin(), aInside.end());
        aPassed.push_back(aFrame);
    }
    if (nAt != a.size()) {
        CHECK(tSide.bCut);  // only a killed process ends inside a message
        return;
    }
    if (a.empty())
        return;
    Who eWho = Who::Guest;
    Logon tLogon;
    if (bClient) {
        eWho = a[0] == 0x67 ? Who::Host : Who::Guest;
        tLogon = {reinterpret_cast<const char*>(&a[0x15]), a[eWho == Who::Host ? 0x12 : 7]};
    }
    const Out tWhole = Read(bClient, aKept, SIZE_MAX, eWho, tLogon);
    CHECK(tWhole.bFine && tWhole.bWhole && tWhole.nDropped == 0);
    CHECK(tWhole.aPassed == aPassed);
    CHECK(bClient || tWhole.aMessages == aMessages);
    CHECK(Read(bClient, aKept, 1, eWho, tLogon) == tWhole);
    CHECK(aOld.empty() || !Read(bClient, aOld, SIZE_MAX, eWho, tLogon).bFine);
    ptSums->nStreams++;
    ptSums->nMessages += int(aMessages.size());
    ptSums->nCuts += aKept.size() + 1;
    std::vector<std::thread> aThreads;
    for (size_t nThread = 0; nThread < 4; nThread++)
        aThreads.emplace_back([&, nThread] {
            for (size_t n = nThread; n <= aKept.size(); n += 4)
                if (!(ReadCut(bClient, aKept, n, eWho, tLogon) == tWhole)) {
                    CHECK(!"another result when cut");
                    return;
                }
        });
    for (std::thread& t : aThreads)
        t.join();
}

void TestRecordings() {
    const char* szFolder = getenv("D2_WIFI_RECORDINGS");
    if (!szFolder) {
        printf("recorded games skipped: D2_WIFI_RECORDINGS names no folder\n");
        return;
    }
    Sums tSums;
    int nFiles = 0;
    for (const auto& tEntry : std::filesystem::recursive_directory_iterator(szFolder)) {
        if (tEntry.path().filename() != "wire.jsonl")
            continue;
        nFiles++;
        const int nBefore = g_nFailures;
        for (const auto& [tKey, tSide] : LoadRecording(tEntry.path()))
            TestSide(tKey.second == 'C', tSide, &tSums);
        if (g_nFailures != nBefore)
            printf("in %s\n", tEntry.path().c_str());
    }
    printf("%d recordings: %d streams, %d messages, %zu cuts, %d messages of the old saving left out\n", nFiles, tSums.nStreams, tSums.nMessages, tSums.nCuts, tSums.nOld);
    CHECK(tSums.nStreams > 0);
}

}  // namespace

int main() {
    Fog::Src::D2Net::SentPacketLogClear();  // builds the game's tables
    TestTables();
    TestInside();
    TestPacking();
    TestEveryNumber();
    TestFirstByte();
    TestLogon();
    TestClientStream();
    TestServerStream();
    TestRecordings();
    return Result();
}
