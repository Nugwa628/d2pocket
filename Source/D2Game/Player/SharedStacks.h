// The stacks of the shared stash: which items may lie on one, making items from one, and what each stack tab shows. Ours, not
// reconstructed. The bodies are package 4's.
//
// ---- who calls, and when ----
//   SharedStash.cpp  May, Put, Take and StoreAll for the commands, on the server's thread. SharedStash has checked before that the
//                    stash is open and the item is the player's own. Each call is whole when it returns: item and count agree.
//   StashTabs.cpp    ListOf, on the client: the places of a tab. Tables only, so it needs no server.
#pragma once

#include "Source/D2Headers/d2_platform.h"

#if !defined(_WIN32) && D2_BACKEND_POSIX

#include <vector>

#include "Source/StormMac/Win32Posix/StashFile.h"
#include "Source/StormMac/Win32Posix/StashWire.h"

struct D2UnitStrc;
struct SGAMEDATA;

namespace D2Game::PLAYER::SharedStacks {

// ---- the lists (StackLists.cpp) ----

// One fixed place of a stack tab. Places are numbered from 0 in the order they are shown.
struct Place {
    StashFile::Code tCode{};    // in the file
    uint16_t nItemNumber = 0;   // in commands and packets: its number in the running game's item table
    uint8_t nMax = StashFile::kMaxStack;
};
// The places of a tab in this game, without codes its tables do not know. Empty for a tab this game does not have, and for
// kTabPersonal and kTabShared. Made once, when the tables are loaded; the reference stays valid.
const std::vector<Place>& ListOf(StashWire::Tab eTab);
// Where an item number belongs: its tab, and the number of its place in ListOf. False when it has none.
bool FindPlace(uint16_t nItemNumber, StashWire::Tab* peTab, int* pnPlace);

// ---- items ----

// Whether this very item may become a count: its saved bytes are those of a new one, by the two classes of section 6. Its place is
// *pnItemNumber's. Says nothing about whether the stack is full.
bool May(SGAMEDATA* pGame, D2UnitStrc* pItem, uint16_t* pnItemNumber);
// A new item as a stack gives it out, lying nowhere yet: the caller places or frees it. Null when it can't be made.
D2UnitStrc* Make(SGAMEDATA* pGame, D2UnitStrc* pPlayer, uint16_t nItemNumber);

// Raises the count, then deletes the item, from the pointer or from bag and Personal. On any other answer than kTextNone nothing
// has changed: kTextNoStack, kTextStackFull, kTextStashTooLarge.
StashWire::Text Put(SGAMEDATA* pGame, D2UnitStrc* pPlayer, D2UnitStrc* pItem);
// Per item: made, placed, then the count goes down. Stops at the first that has no place. *pnTaken: how many went. kTextNone when
// all did, or as many as fit for kTakeMax; else why it stopped.
StashWire::Text Take(SGAMEDATA* pGame, D2UnitStrc* pPlayer, const StashWire::Take& tTake, int* pnTaken);
// Gems, runes and materials from the bag onto their stacks; never rejuvenation potions, charms or tomes. How many had no room left.
int StoreAll(SGAMEDATA* pGame, D2UnitStrc* pPlayer);

// Whether a code belongs to the listed class (not compactsave; seed, ilvl, picture, version and place may differ).
bool IsListed(StashFile::Code tCode);
// Compares two save-serialized item byte streams under the simple or listed stack rules.
bool SavedBytesMatch(const uint8_t* pItem, size_t nItem, const uint8_t* pRef, size_t nRef, bool bListed);

// Direct stash operations used by Put, Take and StoreAll above and by unit tests before StashOf is wired.
using MakeFn = D2UnitStrc* (*)(SGAMEDATA*, D2UnitStrc*, uint16_t);
uint8_t CountOf(const StashFile::Stash& tStash, StashFile::Code tCode);
StashWire::Text PutInto(SGAMEDATA* pGame, D2UnitStrc* pPlayer, StashFile::Stash& tStash, D2UnitStrc* pItem);
StashWire::Text TakeFrom(SGAMEDATA* pGame, D2UnitStrc* pPlayer, StashFile::Stash& tStash, const StashWire::Take& tTake,
                         int* pnTaken, MakeFn pfnMake = &Make);
int StoreAllInto(SGAMEDATA* pGame, D2UnitStrc* pPlayer, StashFile::Stash& tStash, int* pnStored = nullptr);

}  // namespace D2Game::PLAYER::SharedStacks

#endif  // !defined(_WIN32) && D2_BACKEND_POSIX
