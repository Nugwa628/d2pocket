// Wi-Fi play: a guest's note and the guest's rules (WifiNote.h).
#if 0  // the build looks for this include and then leaves d2_platform.h out (_reads_host in cmake/linux-modern.cmake)
#include "Source/StormMac/Win32Posix/Win32PosixHost.h"
#endif
#if D2_WIFI_PLAY

#include "Source/StormMac/Win32Posix/WifiNote.h"

#include <errno.h>
#include <stdio.h>
#include <string.h>

#include <algorithm>

#include "Source/StormMac/Win32Posix/PhoneSetupInternal.h"

namespace Win32Posix::Wifi::NoteFile {

namespace {

using OnDisk::State;

// Two copies of this size. Every later version keeps the size, the mark, the version and the CRC-32 at the end of each copy.
//   0  "D2PNOTE."   8 u32 version   12 u64 run   20 the content, zeros   kCopy - 4 the CRC-32 of all before it
constexpr size_t kCopy = 0x4000;  // no page of a disk or of memory holds parts of both
constexpr char kMark[] = "D2PNOTE.";
constexpr uint32_t kVersion = 1;

void PutPair(ByteWriter* pw, const Pair& t) {
    pw->U32(t.nNumber);
    pw->Raw(t.tPrints.tCharacter.data(), t.tPrints.tCharacter.size());
    pw->Raw(t.tPrints.tStash.data(), t.tPrints.tStash.size());
}
void GetPair(ByteReader* pr, Pair* pt) {
    pt->nNumber = pr->U32();
    pr->Raw(pt->tPrints.tCharacter.data(), pt->tPrints.tCharacter.size());
    pr->Raw(pt->tPrints.tStash.data(), pt->tPrints.tStash.size());
}

bool Build(const Note& t, uint64_t nRun, Bytes* paBuilt) {
    if (t.aTries.size() > kMostTries || t.tRecord.aSingles.size() > kMostSingles) {
        return false;
    }
    Bytes a;
    ByteWriter w(&a);
    w.Raw((const uint8_t*)kMark, 8);
    w.U32(kVersion);
    w.U64(nRun);
    w.U64(t.nId);
    w.U32(t.tAge.nAll);
    w.U32(t.tAge.nKept);
    w.U64((uint64_t)t.tAge.nSeen);
    w.U8(t.bRemind);
    OnDisk::PutSecret(&w, t.tCollect);
    bool bOk = OnDisk::PutText(&w, t.sHost);
    bOk = OnDisk::PutText(&w, t.sGame) && bOk;
    bOk = OnDisk::PutText(&w, t.sPatchSha) && bOk;
    bOk = OnDisk::PutText(&w, t.tOwner.sName) && bOk;
    w.U32(t.tOwner.nClass);
    w.U32(t.tOwner.nMade);
    w.U8(t.bHardcore);
    w.U8(t.bExpansion);
    w.U32(t.nLevel);
    w.U32(t.nSeed);
    w.U64(t.nHosting);
    w.U32(t.nSeat);
    w.U8(t.bStash);
    PutPair(&w, t.tWritten);
    w.U8((uint8_t)t.aTries.size());
    for (const Pair& tTry : t.aTries) {
        PutPair(&w, tTry);
    }
    for (const bool b : t.tRecord.abPages) {
        w.U8(b);
    }
    w.U8(t.tRecord.bAllStacks);
    w.U8(t.tRecord.bGold);
    w.U8(t.tRecord.bEverything);
    w.U8((uint8_t)t.tRecord.aSingles.size());
    for (const Code& tCode : t.tRecord.aSingles) {
        w.Raw((const uint8_t*)tCode.data(), tCode.size());
    }
    if (!bOk || a.size() > kCopy - 4) {
        return false;
    }
    a.resize(kCopy - 4);
    w.U32(PhoneSetup::Crc32(0, a.data(), a.size()));
    *paBuilt = std::move(a);
    return true;
}

State Parse(const uint8_t* p, Note* pt, uint64_t* pnRun) {
    if (memcmp(p, kMark, 8) != 0 || ByteReader(p + kCopy - 4, 4).U32() != PhoneSetup::Crc32(0, p, kCopy - 4)) {
        return State::Damaged;
    }
    ByteReader r(p + 8, kCopy - 12);
    const uint32_t nVersion = r.U32();
    if (nVersion != kVersion) {
        return nVersion > kVersion ? State::TooNew : State::Damaged;
    }
    *pnRun = r.U64();
    pt->nId = r.U64();
    pt->tAge.nAll = r.U32();
    pt->tAge.nKept = r.U32();
    pt->tAge.nSeen = (int64_t)r.U64();
    bool bOk = OnDisk::GetFlag(&r, &pt->bRemind);
    OnDisk::GetSecret(&r, &pt->tCollect);
    pt->sHost = OnDisk::GetText(&r);
    pt->sGame = OnDisk::GetText(&r);
    pt->sPatchSha = OnDisk::GetText(&r);
    pt->tOwner.sName = OnDisk::GetText(&r);
    pt->tOwner.nClass = r.U32();
    pt->tOwner.nMade = r.U32();
    bOk = OnDisk::GetFlag(&r, &pt->bHardcore) && bOk;
    bOk = OnDisk::GetFlag(&r, &pt->bExpansion) && bOk;
    pt->nLevel = r.U32();
    pt->nSeed = r.U32();
    pt->nHosting = r.U64();
    pt->nSeat = r.U32();
    bOk = OnDisk::GetFlag(&r, &pt->bStash) && bOk;
    GetPair(&r, &pt->tWritten);
    const size_t nTries = r.U8();
    bOk = bOk && nTries <= kMostTries;
    pt->aTries.resize(bOk ? nTries : 0);
    for (Pair& tTry : pt->aTries) {
        GetPair(&r, &tTry);
    }
    for (bool& b : pt->tRecord.abPages) {
        bOk = OnDisk::GetFlag(&r, &b) && bOk;
    }
    bOk = OnDisk::GetFlag(&r, &pt->tRecord.bAllStacks) && bOk;
    bOk = OnDisk::GetFlag(&r, &pt->tRecord.bGold) && bOk;
    bOk = OnDisk::GetFlag(&r, &pt->tRecord.bEverything) && bOk;
    const size_t nSingles = r.U8();
    bOk = bOk && nSingles <= kMostSingles;
    pt->tRecord.aSingles.resize(bOk ? nSingles : 0);
    for (Code& tCode : pt->tRecord.aSingles) {
        r.Raw((uint8_t*)tCode.data(), tCode.size());
    }
    return bOk && r.Ok() ? State::Whole : State::Damaged;
}

}  // namespace

// ---- the file ----

std::string PathOf(const std::string& sFolder, uint64_t nId) {
    char szName[48];
    snprintf(szName, sizeof(szName), "/WifiNote-%016llx.d2pnote", (unsigned long long)nId);
    return sFolder + szName;
}

int Make(const std::string& sPath, const Note& t, Place* ptPlace) {
    const std::lock_guard<std::recursive_mutex> tGuard(OnDisk::OneAtATime());
    Bytes a, aTwo;
    if (!Build(t, 1, &a) || !Build(t, 2, &aTwo)) {
        return EINVAL;
    }
    a.insert(a.end(), aTwo.begin(), aTwo.end());
    *ptPlace = {sPath, 2, 0};
    return FrameFile::Save(sPath, a);
}

int Write(Place* pt, const Note& t) {
    const std::lock_guard<std::recursive_mutex> tGuard(OnDisk::OneAtATime());
    Bytes a;
    if (!Build(t, pt->nRun + 1, &a)) {
        return EINVAL;
    }
    const int nError = OnDisk::WriteInPlace(pt->sPath, a.data(), a.size(), (size_t)pt->nNext * kCopy);
    if (!nError) {
        pt->nRun++;
        pt->nNext = 1 - pt->nNext;
    }
    return nError;  // after an error the next one goes to the same place: the other copy is the one that is certain
}

State Load(const std::string& sPath, Note* ptNote, Place* ptPlace, int* pnError) {
    const std::lock_guard<std::recursive_mutex> tGuard(OnDisk::OneAtATime());
    Bytes a;
    const State eRead = OnDisk::ReadAll(sPath, 2 * kCopy, &a, pnError);
    if (eRead != State::Whole) {
        return eRead;
    }
    a.resize(2 * kCopy);
    Note atNote[2];
    uint64_t anRun[2] = {};
    State aeState[2];
    for (int i = 0; i < 2; i++) {
        aeState[i] = Parse(a.data() + i * kCopy, &atNote[i], &anRun[i]);
        if (aeState[i] == State::TooNew) {
            return State::TooNew;
        }
    }
    if (aeState[0] != State::Whole && aeState[1] != State::Whole) {
        return State::Damaged;
    }
    const int nBest = aeState[1] == State::Whole && (aeState[0] != State::Whole || anRun[1] > anRun[0]) ? 1 : 0;
    // It may be in memory only, after a kill or a failed sync, and the next write goes over the other one. Syncing alone is not enough:
    // after a failure the system takes the pages for written.
    *pnError = OnDisk::WriteInPlace(sPath, a.data() + nBest * kCopy, kCopy, nBest * kCopy);
    *pnError = *pnError ? *pnError : OnDisk::SyncFolderOf(sPath);
    if (*pnError) {
        return State::NotNow;
    }
    *ptNote = std::move(atNote[nBest]);
    *ptPlace = {sPath, anRun[nBest], 1 - nBest};
    return State::Whole;
}

// ---- the record ----

bool Record::IsEmpty() const {
    return !bAllStacks && !bGold && !bEverything && aSingles.empty() && std::none_of(abPages.begin(), abPages.end(), [](bool b) { return b; });
}

bool Add(Record* pt, const Record& tMore) {
    bool bNew = false;
    const auto Turn = [&](bool* pb, bool b) {
        bNew = bNew || (b && !*pb);
        *pb = *pb || b;
    };
    for (size_t i = 0; i < pt->abPages.size(); i++) {
        Turn(&pt->abPages[i], tMore.abPages[i]);
    }
    Turn(&pt->bAllStacks, tMore.bAllStacks);
    Turn(&pt->bGold, tMore.bGold);
    Turn(&pt->bEverything, tMore.bEverything);
    for (const Code& tCode : tMore.aSingles) {
        if (pt->bAllStacks || std::find(pt->aSingles.begin(), pt->aSingles.end(), tCode) != pt->aSingles.end()) {
            continue;
        }
        bNew = true;
        if (pt->aSingles.size() == kMostSingles) {
            pt->bAllStacks = true;
        } else {
            pt->aSingles.push_back(tCode);
        }
    }
    return bNew;
}

namespace {

// The stash's commands (StashWire.h), until that header is in this tree.
enum Command : uint32_t { kOpenTab = 0x100, kMoveItem, kTakeStack, kPutOnStack, kStoreAll, kGoldIn, kGoldOut };
constexpr uint32_t kTabPersonal = 0, kTabShared = 1, kTabCount = 7;

}  // namespace

Record Touched(const uint8_t* p, size_t nSize, const std::function<Code(uint16_t)>& fnCode) {
    constexpr uint8_t kClickButton = 0x4F;
    Record t;
    if (!nSize || p[0] != kClickButton) {
        return t;  // of the others, 0x18, 0x19, 0x1F, 0x21 and 0x27 reach the open page, which is in the record since its kOpenTab
    }
    if (nSize != 7) {
        t.bEverything = true;
        return t;
    }
    ByteReader r(p + 1, nSize - 1);
    const uint32_t nCommand = r.U16(), nHigh = r.U16(), nBits = nHigh << 16 | r.U16();
    if (nCommand < kOpenTab) {
        return t;  // the original's own buttons
    }
    switch (nCommand) {
    case kOpenTab: {
        const uint32_t nTab = nBits & 0xFF, nPage = nBits >> 8;
        if (nTab == kTabShared && nPage < t.abPages.size()) {
            t.abPages[nPage] = true;
        } else if (nTab >= kTabCount || nPage) {
            t.bEverything = true;
        } else {
            t.bAllStacks = nTab != kTabPersonal;
        }
        break;
    }
    case kTakeStack: {
        const Code tCode = fnCode((uint16_t)nBits);
        if (tCode == Code{}) {
            t.bAllStacks = true;
        } else {
            t.aSingles.push_back(tCode);
        }
        break;
    }
    case kMoveItem:  // an item that stacks goes to its stack from any tab, and the command doesn't say which it is
    case kPutOnStack:
    case kStoreAll:
        t.bAllStacks = true;
        break;
    case kGoldIn:
    case kGoldOut:
        t.bGold = true;
        break;
    default:
        t.bEverything = true;
    }
    return t;
}

// ---- pairs ----

namespace {

// "As expected": the last one written, or one that was being written. pBut: as if that one were not in the list.
bool Expects(const Note& t, Print PairPrint::*pt, const Print& tNow, const Pair* pBut = nullptr) {
    return t.tWritten.tPrints.*pt == tNow ||
           std::any_of(t.aTries.begin(), t.aTries.end(), [&](const Pair& tTry) { return &tTry != pBut && tTry.tPrints.*pt == tNow; });
}

}  // namespace

void BeginTry(Note* pt, const Bundle& tBundle, const Found& tCharacter, const Found& tStash) {
    Pair tPair;
    tPair.nNumber = tBundle.nNumber;
    tPair.tPrints.tCharacter = PrintOf(tBundle.aCharacter.data(), tBundle.aCharacter.size());
    tPair.tPrints.tStash = tBundle.eStash != StashKind::Whole ? pt->tWritten.tPrints.tStash : tBundle.tStash;
    std::vector<Pair>& a = pt->aTries;
    a.erase(std::remove_if(a.begin(), a.end(), [&](const Pair& t) { return t.nNumber == tPair.nNumber; }), a.end());
    if (a.size() == kMostTries) {
        // At most three are needed: one for each file, and one for both together.
        const auto IsNeeded = [&](const Pair& t) {
            const bool bCharacter = tCharacter && t.tPrints.tCharacter == *tCharacter, bStash = tStash && t.tPrints.tStash == *tStash;
            return (bCharacter && bStash) || (bCharacter && !Expects(*pt, &PairPrint::tCharacter, *tCharacter, &t)) ||
                   (bStash && !Expects(*pt, &PairPrint::tStash, *tStash, &t));
        };
        const auto it = std::find_if(a.begin(), a.end(), [&](const Pair& t) { return !IsNeeded(t); });
        a.erase(it == a.end() ? a.begin() : it);
    }
    a.push_back(tPair);
}

void EndTry(Note* pt, uint32_t nNumber, const Print& tStash) {
    std::vector<Pair>& a = pt->aTries;
    const auto it = std::find_if(a.begin(), a.end(), [&](const Pair& t) { return t.nNumber == nNumber; });
    if (it != a.end()) {
        const bool bNoFile = tStash == Print{} && pt->tWritten.tPrints.tStash == Print{};
        pt->tWritten = *it;
        if (bNoFile) {
            pt->tWritten.tPrints.tStash = Print{};
        }
        a.erase(a.begin(), it + 1);
    }
}

bool Settle(Note* pt, const Found& tCharacter, const Found& tStash) {
    if (!tCharacter) {
        return false;
    }
    for (auto it = pt->aTries.rbegin(); it != pt->aTries.rend(); ++it) {
        if (it->tPrints.tCharacter == *tCharacter && (!pt->bStash || (tStash && it->tPrints.tStash == *tStash))) {
            EndTry(pt, it->nNumber, it->tPrints.tStash);
            return true;
        }
    }
    // The stash was changed at home since. Only a character of its own shows the try, and of several with the same one the oldest counts.
    if (pt->tWritten.tPrints.tCharacter == *tCharacter) {
        return false;
    }
    for (const Pair& tTry : pt->aTries) {
        if (tTry.tPrints.tCharacter == *tCharacter) {
            // An empty stash makes no file.
            const bool bNoFile = tStash && *tStash == Print{} && pt->tWritten.tPrints.tStash == Print{};
            EndTry(pt, tTry.nNumber, bNoFile ? Print{} : tTry.tPrints.tStash);
            return true;
        }
    }
    return false;
}

Weight Weigh(const Note& t, StashKind eStash, const Found& tCharacter, const Found& tStash) {
    if (!tCharacter || (!tStash && eStash == StashKind::Whole)) {
        return Weight::CantTell;
    }
    if (!Expects(t, &PairPrint::tCharacter, *tCharacter)) {
        return Weight::AskCharacter;
    }
    if (eStash == StashKind::None || (tStash && Expects(t, &PairPrint::tStash, *tStash))) {
        return Weight::Write;
    }
    return eStash == StashKind::Whole ? Weight::AskStash : Weight::CharacterAlone;
}

}  // namespace Win32Posix::Wifi::NoteFile

#endif
