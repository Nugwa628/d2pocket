// What a Wi-Fi game takes from its host: every message is looked at before the original code gets it. Ours, not reconstructed.
#pragma once

#if D2_WIFI_PLAY

#include <cstdint>

namespace D2Client::GAME::HostMessages {

// In a Wi-Fi game: the game ends with this step, and the answer is true. Otherwise false, and the original goes on as it always did.
bool Fault(const char* szRule);
bool Stopped();
// A new connection.
void Reset();

// False: the message would halt the game or lead it out of its tables; the fault is noted.
bool Accepts(const uint8_t* pBytes);

// The message changes the player at play, whose own kept messages came before it: death, then the life that revives only the dead.
bool ComesAfterKept(const uint8_t* pBytes);

struct HostItem {
    uint32_t nFlags;
    int nMode;           // eD2ItemAnimMode
    int nX, nY;
    int nPage;           // -1 on none, or when it lies on the ground
    int nBodyLoc;
    int nClass;
};
// The rule an item's bytes break, or null: the original's readers can take them.
const char* WrongItem(const uint8_t* pStream, int nBytes, HostItem* pItem);

// A rune word's name comes as the number of any text of the game, a speech too.
bool IsName(uint16_t nText);

// Calls a handler. A halt nobody foresaw ends the Wi-Fi game instead of the app.
void Handle(void (*pfn)(void*, void*), void* pFirst, void* pSecond);
// The same for messages kept for a unit, which the world's step hands out: the whole step ends with them.
void StepWorld(void(__stdcall* pfnStep)());

}  // namespace D2Client::GAME::HostMessages

#define D2_HOST_FAULT(szRule, ...)                       \
    if (::D2Client::GAME::HostMessages::Fault(szRule)) { \
      return __VA_ARGS__;                                \
    }
#else
#define D2_HOST_FAULT(szRule, ...)
#endif
