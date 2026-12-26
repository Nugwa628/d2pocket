// The bigger stash between client and server: the commands, the answers and the texts. Pure: no game header, no host header.
//
// ---- who uses it ----
// The client (StashTabs, the pad, touch) sends commands, the server (SharedStash) answers. Real items travel in the game's own
// packets; only tabs, counts, gold and texts are in ours. Bytes that make no sense are never decoded: both sides then do nothing.
#pragma once

#include <stddef.h>
#include <stdint.h>

namespace StashWire {

// ---- tabs and pages ----

enum Tab : uint8_t {
    kTabPersonal,  // the game's own page 4
    kTabShared,    // five pages; the only tab with a page number
    kTabGems,
    kTabMaterials,  // in Median its second page
    kTabRunes,
    kTabMedian,  // Median XL 2012 only, as is the next
    kTabOrbs,
    kTabCount,
};

constexpr int kSharedPages = 5;

// The tabs with stacks instead of a grid.
constexpr bool IsStackTab(Tab eTab) { return eTab >= kTabGems && eTab < kTabCount; }

// ---- commands, client to server ----
// Packet 0x4F, 7 bytes: a 16-bit number and 32 bits. The original's numbers end far below kFirstCommand.
// Send: D2GSSendShortShortShort(0x4F, eCommand, HighHalf(nBits), LowHalf(nBits)), the high half first as the game does for gold.
// ReceiveClickButton puts the halves back, so PlayerTrade::ClickButton already has nBits as it was packed here.

enum Command : uint16_t {
    kFirstCommand = 0x100,
    kCmdOpenTab = kFirstCommand,  // PackOpenTab. Also asks for the first kState after the stash opened: PackOpenTab(kTabPersonal, 0)
    kCmdMoveItem,                 // the item's unit number; the direction follows from where it lies
    kCmdTakeStack,                // PackTake
    kCmdPutOnStack,               // 0: the item on the pointer goes to its own stack
    kCmdStoreAll,                 // 0: gems, runes and materials from the bag onto their stacks
    kCmdGoldIn,                   // the amount, from the player to the shared gold
    kCmdGoldOut,                  // the amount, the other way
    kCmdFillQuiver,               // the unit number of arrows or bolts on the ground. Not of the stash: allowed everywhere, with it off too
    kEndCommand,                  // one past the last
};

constexpr bool IsCommand(uint32_t nCommand) { return nCommand >= kFirstCommand && nCommand < kEndCommand; }

constexpr uint16_t HighHalf(uint32_t nBits) { return static_cast<uint16_t>(nBits >> 16); }
constexpr uint16_t LowHalf(uint32_t nBits) { return static_cast<uint16_t>(nBits); }

// Where kCmdTakeStack puts the items.
enum Target : uint8_t {
    kToPointer,  // one only
    kToBag,
    kToCube,
    kTargetCount,
};

constexpr uint8_t kTakeMax = 255;  // as many as fit

struct OpenTab {
    Tab eTab;
    uint8_t nPage;  // 0 to kSharedPages - 1 on kTabShared, else 0
};
struct Take {
    uint16_t nItemNumber;  // the item's number in the running game's item table
    uint8_t nCount;        // 1, 3 or kTakeMax
    Target eTarget;
};

constexpr uint32_t PackOpenTab(OpenTab t) { return static_cast<uint32_t>(t.eTab) | static_cast<uint32_t>(t.nPage) << 8; }
constexpr uint32_t PackTake(Take t) {
    return t.nItemNumber | static_cast<uint32_t>(t.nCount) << 16 | static_cast<uint32_t>(t.eTarget) << 24;
}
// False, and nothing written, for a tab, page, count or target that does not exist. Whether this game has the tab or the item
// is the server's question.
constexpr bool UnpackOpenTab(uint32_t nBits, OpenTab* pt) {
    const uint32_t nTab = nBits & 0xFF, nPage = nBits >> 8;
    if (nTab >= kTabCount || nPage >= (nTab == kTabShared ? static_cast<uint32_t>(kSharedPages) : 1u)) {
        return false;
    }
    *pt = {static_cast<Tab>(nTab), static_cast<uint8_t>(nPage)};
    return true;
}
constexpr bool UnpackTake(uint32_t nBits, Take* pt) {
    const uint32_t nCount = nBits >> 16 & 0xFF, nTarget = nBits >> 24;
    if ((nCount != 1 && nCount != 3 && nCount != kTakeMax) || nTarget >= kTargetCount || (nTarget == kToPointer && nCount != 1)) {
        return false;
    }
    *pt = {static_cast<uint16_t>(nBits), static_cast<uint8_t>(nCount), static_cast<Target>(nTarget)};
    return true;
}

// ---- texts ----
// The number goes over the wire, the words are the client's (Words). %u stands for Packet::nValue.
// From kTextOverWire on they never go in a packet: the program that saves shows them. They fit the message box.

enum Text : uint16_t {
    kTextNone,
    // Why the shared tabs are closed (Packet kState). They stand in the panel.
    kTextDamaged,
    kTextTooNew,
    kTextOtherTables,  // the pages only: the stacks stay open
    kTextLeftAtHome,
    kTextClassic,
    // One message at the panel (Packet kMessage).
    kTextNotShown,      // items of the page stay in the file, %u of them
    kTextQuestItem,
    kTextCube,
    kTextOnlyOne,       // "carry only one", on the way out
    kTextPageFull,
    kTextBagFull,
    kTextCubeFull,
    kTextNoCube,
    kTextStackFull,
    kTextNoStack,       // the item belongs on no stack
    kTextLeftOver,      // Store all: %u did not fit
    kTextStashTooLarge,
    kTextCharacterTooLarge,
    kTextGoldFull,
    kTextPageStays,     // the page could not be put away and stays open
    kTextChanged,       // 5.4: the character is of another day than the stash
    kTextOverWire,
    kTextStashKept = kTextOverWire,  // Written::sKeptStash, which is for the log
    kTextCharacterKept,              // %s: the character's name. Written::sKeptCharacter
    kTextCount,
};

// The words for eText; "" for kTextNone and for a number that does not exist. One %u or %s at most, only where the list
// above says so.
constexpr const char* Words(uint32_t nText) {
    constexpr const char* kWords[] = {
        "",
        "The shared stash can't be read. The file was not changed. You can restore a backup in Files and Characters.",
        "This shared stash is from a newer D2Pocket. Please update.",
        "The shared pages were made with another version of this mod. The items are kept.",
        "You left your shared stash at home.",
        "Classic characters have no shared stash.",
        "Items that could not be shown: %u. They are kept.",
        "Quest items can't be shared.",
        "The Horadric Cube can't be shared.",
        "You can carry only one of these.",
        "This page is full.",
        "Your inventory is full.",
        "The cube is full.",
        "You need the Horadric Cube for that.",
        "This stack is full.",
        "This item can't be stacked.",
        "Items that did not fit: %u.",
        "The shared stash can't hold more.",
        "Your character can't hold more.",
        "No more gold fits.",
        "This page could not be put away and stays open.",
        "This character was changed or restored outside this game. Items moved to or from the shared stash since then may exist "
        "twice or be missing.",
        "The shared stash was changed outside the game. A copy was kept.",
        "%s was changed outside the game. A copy was kept.",
    };
    static_assert(sizeof(kWords) / sizeof(kWords[0]) == kTextCount, "kWords must match Text");
    return nText < kTextCount ? kWords[nText] : "";
}

// ---- answers, server to client ----

// The number of our packet in the game's table of 181: free in 1.14d. Its length is in NET_D2GS_CLIENT_INCOMING_SIZE; the entry
// in NET_D2GS_CLIENT_INCOMING (SCmd.cpp) needs the same length, or the client halts on the first one.
constexpr uint8_t kPacketId = 0x2B;
constexpr size_t kPacketSize = 16;

enum PacketKind : uint8_t {
    kState,    // ePlace, nPage: open now. nValue: the shared gold. nText: why the shared tabs are closed, or kTextNone
    kStack,    // nItemNumber, nCount: how many are on that stack now, 0 to 99
    kGold,     // nValue: the shared gold
    kMessage,  // nText, nValue
    kPacketKindCount,
};
// After the first kCmdOpenTab of a stash visit: one kStack for every stack that is not empty, then kState. After that whatever changed.

struct Packet {
    PacketKind eKind = kState;
    Tab ePlace = kTabPersonal;
    uint8_t nPage = 0;
    uint8_t nCount = 0;
    uint16_t nItemNumber = 0;
    uint16_t nText = kTextNone;
    uint32_t nValue = 0;
};

constexpr uint8_t kMaxCount = 99;

// Byte 0 the number, 1 kind, 2 tab, 3 page, 4 count, 5 zero, 6 item number, 8 text, 10 value, 14 zero. Little-endian.
constexpr void Encode(const Packet& t, uint8_t (&aBytes)[kPacketSize]) {
    const uint8_t aNew[kPacketSize] = {
        kPacketId, t.eKind, t.ePlace, t.nPage, t.nCount, 0,
        static_cast<uint8_t>(t.nItemNumber), static_cast<uint8_t>(t.nItemNumber >> 8),
        static_cast<uint8_t>(t.nText), static_cast<uint8_t>(t.nText >> 8),
        static_cast<uint8_t>(t.nValue), static_cast<uint8_t>(t.nValue >> 8), static_cast<uint8_t>(t.nValue >> 16),
        static_cast<uint8_t>(t.nValue >> 24), 0, 0};
    for (size_t i = 0; i < kPacketSize; i++) {
        aBytes[i] = aNew[i];
    }
}
// pBytes has kPacketSize bytes. False, and nothing written, for a kind, tab, page, count or text that does not exist.
constexpr bool Decode(const uint8_t* pBytes, Packet* pt) {
    const uint32_t nPages = pBytes[2] == kTabShared ? kSharedPages : 1;
    const uint32_t nText = pBytes[8] | static_cast<uint32_t>(pBytes[9]) << 8;
    if (pBytes[0] != kPacketId || pBytes[1] >= kPacketKindCount || pBytes[2] >= kTabCount || pBytes[3] >= nPages ||
        pBytes[4] > kMaxCount || nText >= kTextOverWire) {
        return false;
    }
    pt->eKind = static_cast<PacketKind>(pBytes[1]);
    pt->ePlace = static_cast<Tab>(pBytes[2]);
    pt->nPage = pBytes[3];
    pt->nCount = pBytes[4];
    pt->nItemNumber = static_cast<uint16_t>(pBytes[6] | pBytes[7] << 8);
    pt->nText = static_cast<uint16_t>(nText);
    pt->nValue = pBytes[10] | static_cast<uint32_t>(pBytes[11]) << 8 | static_cast<uint32_t>(pBytes[12]) << 16 |
                 static_cast<uint32_t>(pBytes[13]) << 24;
    return true;
}

}  // namespace StashWire
