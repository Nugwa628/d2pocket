// Wi-Fi play: what this phone plays, and the game's tables for checking characters. Apart from the gate, so that tests can do without a game.
#pragma once

#if D2_WIFI_PLAY

#include <memory>
#include <string>

#include "Source/StormMac/Win32Posix/WifiPlay.h"

namespace Win32Posix::Check {
class ItemTables;
}

namespace Win32Posix::Wifi {

struct Played {
    std::string sGame, sPatchSha;  // the game's or the mod's name; "" for Diablo II, else the mod's
    std::string sWhyNot;           // "": all is known
};
const Played& WhatIsPlayed();  // read once, a few hundred bytes; any thread

std::shared_ptr<const Check::ItemTables> LoadTables(std::string* psWhy);  // from the open archives, some seconds on a phone; null: why not
Print SumOf(const Check::ItemTables& tTables);

}  // namespace Win32Posix::Wifi

#endif
