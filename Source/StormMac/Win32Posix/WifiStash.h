// Wi-Fi play: a guest's shared stash, judged on the guest's own phone. Pure: no files, no sockets, no game header; any thread.
//
// ---- who calls, and when ----
//   WifiSaves.cpp  MayChange for every whole play message, before it leaves the phone. FaultToBring when a stash comes along: on the
//                  guest before sending, on the host before use. FaultBack for a Whole stash that came back. LossOf after it was written.
#pragma once

#if D2_WIFI_PLAY

#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>

#include "Source/StormMac/Win32Posix/StashFile.h"
#include "Source/StormMac/Win32Posix/StashWire.h"
#include "Source/StormMac/Win32Posix/WifiNote.h"
#include "Source/StormMac/Win32Posix/WifiPlay.h"

namespace Win32Posix::Wifi {

// What one whole play message of this phone may change in its shared stash (7.4); add it to the note before the message is sent.
// The item messages 0x18, 0x19, 0x1F, 0x21 and 0x27 reach only the page that is open, and that one is in the record since its kCmdOpenTab.
// fnCode gives an item's code by its number in the tables, all zero for none.
NoteFile::Record MayChange(const uint8_t* pMessage, size_t nSize, const std::function<NoteFile::Code(uint16_t)>& fnCode);

struct StashRules {
    std::string sGame;  // as StashFile has it: "" for Diablo II, else the mod's id
    StashFile::Kind eKind = StashFile::Kind::Softcore;
    uint32_t nTables = 0;  // the running game's table fingerprint, as the server puts it into a stash
    StashFile::ItemCheck pfnItem = nullptr;  // the strict reader
    bool (*pfnCode)(const StashFile::Code& tCode, void* pUser) = nullptr;  // whether the game has such an item
    void* pUser = nullptr;
};

// More items than this on one page are refused when a stash comes along: an honest page has 100 at most, and a few that lie on others.
constexpr size_t kMostOnPage = 400;

// Both give null when all is right, else the broken rule, for the log. Stricter than StashFile::Parse, but items that lie on each other
// are no fault where the player had them so before: StashFile::Check would refuse such a stash.
const char* FaultToBring(const StashFile::Bytes& aBytes, const StashRules& tRules);
// aBrought: the stash as it came along; empty: there was no file. tRecord: the whole one of the note.
const char* FaultBack(const StashFile::Bytes& aBrought, const StashFile::Bytes& aBack, const NoteFile::Record& tRecord, const StashRules& tRules);

// Loss is in WifiPlay.h.
Loss LossOf(const StashFile::Bytes& aBrought, const StashFile::Bytes& aBack, const std::string& sGame, StashFile::Kind eKind);
std::string Words(const Loss& tLoss);  // for the player, after the game; "" for Nothing

// Why this phone's own stash stayed at home, by what StashFile::Read says of it. The host only knows that it did not come along.
StashWire::Text WhyAtHome(StashFile::State eOwn);

}  // namespace Win32Posix::Wifi

#endif
