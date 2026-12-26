// Wi-Fi play: what may have changed in a guest's shared stash, and whether that is all that did (WifiStash.h).
#if 0  // the build looks for this include and then leaves d2_platform.h out (_reads_host in cmake/linux-modern.cmake)
#include "Source/StormMac/Win32Posix/Win32PosixHost.h"
#endif
#if D2_WIFI_PLAY

#include "Source/StormMac/Win32Posix/WifiStash.h"

#include <algorithm>
#include <array>
#include <map>
#include <set>
#include <vector>

#include "Source/StormMac/Win32Posix/StashWire.h"
#include "Source/StormMac/Win32Posix/WifiBytes.h"
#include "Source/StormMac/Win32Posix/WifiLimits.h"

namespace Win32Posix::Wifi {

namespace {

using StashFile::Bytes;
using StashFile::Item;
using StashFile::Stash;
using StashFile::State;
using Page = std::vector<Item>;

static_assert(kMostStash == StashFile::kMaxStashBytes && StashWire::kSharedPages == StashFile::kPages);

// ---- places ----

using Lying = std::array<uint8_t, 8>;  // which item, how large and where
Lying LyingOf(const Item& t) {
    return {(uint8_t)t.tCode[0], (uint8_t)t.tCode[1], (uint8_t)t.tCode[2], (uint8_t)t.tCode[3], t.nWidth, t.nHeight, t.nX, t.nY};
}

bool IsInside(const Item& t) {
    return t.nWidth && t.nHeight && t.nX + t.nWidth <= StashFile::kPageSide && t.nY + t.nHeight <= StashFile::kPageSide;
}

// Whether every item that lies on another one lay there before, and so did the other. All items are inside their page.
bool HasNoNewOverlap(const Page& aBrought, const Page& aBack) {
    int aanOn[StashFile::kPageSide][StashFile::kPageSide] = {};
    const auto Any = [&](const Item& t, const auto& fn) {
        for (int y = t.nY; y < t.nY + t.nHeight; y++) {
            for (int x = t.nX; x < t.nX + t.nWidth; x++) {
                if (fn(aanOn[y][x])) {
                    return true;
                }
            }
        }
        return false;
    };
    for (const Item& t : aBack) {
        (void)Any(t, [](int& n) { return ++n == 0; });
    }
    std::map<Lying, int> tLeft;
    for (const Item& t : aBrought) {
        tLeft[LyingOf(t)]++;
    }
    return std::all_of(aBack.begin(), aBack.end(), [&](const Item& t) {
        return !Any(t, [](int n) { return n > 1; }) || --tLeft[LyingOf(t)] >= 0;
    });
}

// ---- both ways ----

const char* FaultOf(const Bytes& aBytes, const StashRules& tRules, Stash* ptStash) {
    if (StashFile::Parse(aBytes, tRules.sGame, tRules.eKind, ptStash) != State::Whole) {
        return "stash: not whole";
    }
    for (const Page& aPage : ptStash->aPages) {
        if (!std::all_of(aPage.begin(), aPage.end(), IsInside)) {
            return "stash: an item outside its page";
        }
        if (tRules.pfnItem && !std::all_of(aPage.begin(), aPage.end(), [&](const Item& t) { return tRules.pfnItem(t, tRules.pUser); })) {
            return "stash: a bad item";
        }
    }
    return nullptr;
}

size_t ItemsIn(const Stash& t) {
    size_t n = 0;
    for (const Page& aPage : t.aPages) {
        n += aPage.size();
    }
    return n;
}
size_t OnStacksOf(const Stash& t) {
    size_t n = 0;
    for (const StashFile::Stack& tStack : t.aStacks) {
        n += tStack.nCount;
    }
    return n;
}

}  // namespace

// ---- the record ----

NoteFile::Record MayChange(const uint8_t* p, size_t nSize, const std::function<NoteFile::Code(uint16_t)>& fnCode) {
    constexpr uint8_t kClickButton = 0x4F;
    NoteFile::Record t;
    if (!nSize || p[0] != kClickButton) {
        return t;
    }
    if (nSize != 7) {
        t.bEverything = true;
        return t;
    }
    ByteReader r(p + 1, nSize - 1);
    const uint32_t nCommand = r.U16(), nHigh = r.U16(), nBits = nHigh << 16 | r.U16();
    if (nCommand < StashWire::kFirstCommand) {
        return t;  // the original's own buttons
    }
    switch (nCommand) {
    case StashWire::kCmdOpenTab: {
        StashWire::OpenTab tTo{};
        if (!StashWire::UnpackOpenTab(nBits, &tTo)) {
            t.bEverything = true;
        } else if (tTo.eTab == StashWire::kTabShared) {
            t.abPages[tTo.nPage] = true;
        } else {
            t.bAllStacks = StashWire::IsStackTab(tTo.eTab);  // item moves and Transmute there don't name their stack
        }
        break;
    }
    case StashWire::kCmdTakeStack: {
        const NoteFile::Code tCode = fnCode((uint16_t)nBits);
        if (tCode == NoteFile::Code{}) {
            t.bAllStacks = true;
        } else {
            t.aSingles.push_back(tCode);
        }
        break;
    }
    case StashWire::kCmdMoveItem:  // an item that stacks goes to its stack from any tab, and the command doesn't say which it is
    case StashWire::kCmdPutOnStack:
    case StashWire::kCmdStoreAll:
        t.bAllStacks = true;
        break;
    case StashWire::kCmdGoldIn:
    case StashWire::kCmdGoldOut:
        t.bGold = true;
        break;
    case StashWire::kCmdFillQuiver:  // from the ground into the quiver; only single player sends it
        break;
    default:
        t.bEverything = true;
    }
    return t;
}

// ---- the checks ----

const char* FaultToBring(const Bytes& aBytes, const StashRules& tRules) {
    Stash t;
    if (const char* szFault = FaultOf(aBytes, tRules, &t)) {
        return szFault;
    }
    const bool bFew = std::all_of(t.aPages.begin(), t.aPages.end(), [](const Page& a) { return a.size() <= kMostOnPage; });
    return bFew ? nullptr : "stash: too many items on a page";
}

const char* FaultBack(const Bytes& aBrought, const Bytes& aBack, const NoteFile::Record& tRecord, const StashRules& tRules) {
    Stash tOld, tNew;
    if (!aBrought.empty() && StashFile::Parse(aBrought, tRules.sGame, tRules.eKind, &tOld) != State::Whole) {
        return "stash: the one that came along isn't whole";
    }
    if (const char* szFault = FaultOf(aBack, tRules, &tNew)) {
        return szFault;
    }
    if (tNew.nTables != tOld.nTables) {
        // The server renews it only in a stash without items. A wrong one would close the pages for good.
        if (ItemsIn(tOld) || tNew.nTables != tRules.nTables) {
            return "stash: made with other tables";
        }
        tOld.nTables = tNew.nTables;
    }
    for (size_t i = 0; i < tNew.aPages.size(); i++) {
        if (!HasNoNewOverlap(tOld.aPages[i], tNew.aPages[i])) {
            return "stash: an item lies on another one";
        }
    }
    std::set<StashFile::Code> tKnown;
    for (const StashFile::Stack& t : tOld.aStacks) {
        tKnown.insert(t.tCode);
    }
    for (const StashFile::Stack& t : tNew.aStacks) {
        if (tRules.pfnCode && !tKnown.count(t.tCode) && !tRules.pfnCode(t.tCode, tRules.pUser)) {
            return "stash: a stack of nothing";
        }
    }
    if (tRecord.bEverything) {
        return nullptr;
    }
    StashFile::Opened tOpened;
    tOpened.abPages = tRecord.abPages;
    tOpened.aStacks = tRecord.aSingles;
    tOpened.bGold = tRecord.bGold;
    if (tRecord.bAllStacks) {  // left out on both sides: the list of all codes can be long
        tOld.aStacks.clear();
        tNew.aStacks.clear();
    }
    Bytes aOld, aNew;
    if (!StashFile::Build(tOld, tRules.sGame, tRules.eKind, &aOld) || !StashFile::Build(tNew, tRules.sGame, tRules.eKind, &aNew)) {
        return "stash: can't be compared";
    }
    return StashFile::SameExcept(aOld, aNew, tRules.sGame, tRules.eKind, tOpened) ? nullptr : "stash: something changed that was never opened";
}

// ---- much is gone ----

Loss LossOf(const Bytes& aBrought, const Bytes& aBack, const std::string& sGame, StashFile::Kind eKind) {
    Stash tOld, tNew;
    if (StashFile::Parse(aBrought, sGame, eKind, &tOld) != State::Whole || StashFile::Parse(aBack, sGame, eKind, &tNew) != State::Whole) {
        return {};
    }
    for (const Loss& t : {Loss{Loss::Items, ItemsIn(tOld), ItemsIn(tNew)}, Loss{Loss::OnStacks, OnStacksOf(tOld), OnStacksOf(tNew)},
                          Loss{Loss::Stacks, tOld.aStacks.size(), tNew.aStacks.size()}}) {
        if (t.nBefore > t.nNow && (t.nBefore - t.nNow) * 100 > t.nBefore * kMuchGonePercent) {
            return t;
        }
    }
    return {};
}

StashWire::Text WhyAtHome(StashFile::State eOwn) {
    switch (eOwn) {
        case StashFile::State::Damaged: return StashWire::kTextDamaged;
        case StashFile::State::TooNew: return StashWire::kTextTooNew;
        case StashFile::State::Missing:
        case StashFile::State::Whole:
        case StashFile::State::NotNow: break;
    }
    return StashWire::kTextLeftAtHome;
}

std::string Words(const Loss& t) {
    if (t.eWhat == Loss::Nothing) {
        return "";
    }
    const char* szWhat = t.eWhat == Loss::Items ? "item" : t.eWhat == Loss::OnStacks ? "stacked item" : "stack";
    return "Your shared stash came back with " + std::to_string(t.nNow) + " " + szWhat + (t.nNow == 1 ? "" : "s") + "; it had " +
           std::to_string(t.nBefore) + ". The copy from before is in Files and Characters.";
}

}  // namespace Win32Posix::Wifi

#endif
