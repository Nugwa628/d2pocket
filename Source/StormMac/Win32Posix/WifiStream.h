// Wi-Fi play: puts the game's stream together again, splits it into whole messages and passes on only what is allowed. Only the gate uses it.
#pragma once

#if D2_WIFI_PLAY

#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace Win32Posix::Wifi {

using Pass = std::function<void(const uint8_t* p, size_t n)>;

// What the hello agreed on; the client's first message has to say the same.
struct Logon {
    std::string sName;
    uint8_t nClass = 0;
};

// Where a player stands, by the messages of the player's own client.
enum class Phase : uint8_t { Admitted, Joining, Playing, Leaving };

// From a 1.14d client to the server. One thread at a time.
class ClientStream {
public:
    enum class Who : uint8_t { Guest, Host };  // Host: the host's own client
    enum class Rule : uint8_t;                 // of the allow-list, WifiStream.cpp

    ClientStream(Who eWho, Logon tLogon);

    // Passes every whole message that is allowed, in order. False: refused, now and for good; the connection has to end. n: at most one TLS record.
    bool Take(const uint8_t* p, size_t n, const Pass& fnPass);
    bool IsWhole() const { return !m_szWhy && m_aHeld.empty(); }  // false at the end of the stream: refused, or cut inside a message
    size_t Room() const { return m_aHeld.capacity(); }            // for the tests: what is kept, 0 after a refusal
    void SetPaused(bool bPaused) { m_bPaused = bPaused; }  // counts from the next message on
    Phase Now() const { return m_ePhase; }
    uint32_t Dropped() const { return m_nDropped; }  // play messages while paused or leaving
    const char* Why() const { return m_szWhy; }      // null: not refused

private:
    bool Refuse(const char* szWhy);
    const char* NotNow(Rule eRule) const;
    bool Judge(const uint8_t* p, size_t n, const Pass& fnPass);
    bool IsAgreedLogon(const uint8_t* p) const;

    const Who m_eWho;
    const Logon m_tLogon;
    std::vector<uint8_t> m_aHeld;
    Phase m_ePhase = Phase::Admitted;
    bool m_bPaused = false;
    uint32_t m_nDropped = 0;
    const char* m_szWhy = nullptr;
};

// From the server to a 1.14d client: a plain greeting, then packed frames, each holding whole messages. One thread at a time.
class ServerStream {
public:
    // Passes the greeting and every whole frame as they came. fnMessage sees each unpacked message before its frame is passed. n: as above.
    bool Take(const uint8_t* p, size_t n, const Pass& fnPass, const Pass& fnMessage = {});
    // The stream has ended. A leaving host's last byte is a bare 0xB0, which only the end tells from a frame. False: cut inside a frame.
    bool End(const Pass& fnPass, const Pass& fnMessage = {});
    const char* Why() const { return m_szWhy; }
    size_t Room() const { return m_aHeld.capacity(); }  // for the tests, as above

private:
    bool Refuse(const char* szWhy);
    bool Look(const uint8_t* p, size_t n, const Pass& fnMessage);

    std::vector<uint8_t> m_aHeld;
    bool m_bGreeted = false, m_bEnded = false;
    const char* m_szWhy = nullptr;
};

// For the tests, which compare them with the game's own tables. 0: no such message, -1: the length is inside the message.
int ClientMessageSize(uint8_t nNumber);
int ServerMessageSize(uint8_t nNumber);
int PackedBits(uint8_t nByte);

}  // namespace Win32Posix::Wifi

#endif
