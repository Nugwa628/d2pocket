// Wi-Fi play: what the gate (WifiGate.cpp) and the file page call in the saving part (WifiSaves.cpp).
#pragma once

#if D2_WIFI_PLAY

#include "Source/StormMac/Win32Posix/SaveCheck.h"
#include "Source/StormMac/Win32Posix/WifiBundle.h"
#include "Source/StormMac/Win32Posix/WifiPlay.h"

namespace Win32Posix::Wifi {

// The game's tables for checking characters, answered by the gate; any thread. Null until IsReady, then always the same.
std::shared_ptr<const Check::ItemTables> Tables();

struct Owner {
    std::string sName;
    uint32_t nClass = 0, nMade = 0;  // nMade: when the character was made
};

// Later: something is kept but can't be given yet, or a confirmed save is still in the file; ask again.
enum class Keeps { Later, Nothing, Bundle };

// A bundle as it goes to its owner: the very bytes that were kept, so one from an older D2Pocket is never packed again.
struct Packed {
    uint32_t nNumber = 0;
    std::shared_ptr<const Bytes> pa;  // null: there is none
};

// Any thread; it has its own disk thread, so only Begin and End wait.
class HostSaves {
public:
    HostSaves();
    ~HostSaves();
    HostSaves(const HostSaves&) = delete;
    HostSaves& operator=(const HostSaves&) = delete;

    bool Begin(uint64_t nHosting, const std::string& sCharacter, bool bStash, Bundle* ptOwn, Verdict* peVerdict,
               std::string* psWhy);  // lock, copy, check
    bool Check(const Bundle& tZero, Owner* ptOwner, Verdict* peVerdict);  // a guest's bundle 0
    bool Joined(int nSeat, const Owner& tOwner, const Bundle& tZero, const Secret& tCollect);  // false: no memory, and nobody has the seat
    uint32_t Frame(std::vector<Taken> aEverybody);  // decides Same or Whole, gives the number; 0: not taken
    void Leaves(int nSeat);  // its last bundle goes into the next frame that can be written
    Packed ToSend(int nSeat);  // the newest on disk and not yet sent
    void Confirmed(int nSeat, uint32_t nUpTo);
    void Failed(int nSeat, uint32_t nNumber, SaveState eWhy);
    SaveInfo StateOf(int nSeat);
    bool IsFull();
    bool AllConfirmed(int nSeat);  // and nothing of it is left in the file

    // Kept saves, also of earlier hostings.
    bool FindKey(const std::array<uint8_t, 16>& aId, std::array<uint8_t, 32>* paKey);
    Keeps Kept(const std::array<uint8_t, 16>& aId, uint32_t nWritten, Packed* ptPacked);  // drops up to nWritten; never waits
    void KeptDone(const std::array<uint8_t, 16>& aId, uint32_t nUpTo, bool bDrop);
    bool HasNewer(const Owner& tOwner);
    void KeepLonger();  // Collect refused for its version: kKeptFor starts again for all, never beyond kKeptAtMost after the save
    void End();

private:
    struct Impl;
    std::unique_ptr<Impl> m_p;
};

// On the gate's worker thread; may wait for the disk.
class GuestSaves {
public:
    GuestSaves();
    ~GuestSaves();
    GuestSaves(const GuestSaves&) = delete;
    GuestSaves& operator=(const GuestSaves&) = delete;

    bool Begin(const std::string& sCharacter, bool bStash, Bundle* ptZero, Verdict* peVerdict,
               std::string* psWhy);  // lock, copy, check
    bool MakeNote(const Game& tGame, uint64_t nHosting, uint32_t nSeat, const Secret& tCollect);  // synced; false: don't join
    bool BeforeSending(const uint8_t* pMessage, size_t nSize);  // every whole play message; synced if it touches something new; false: don't send
    SaveState Arrived(const Bundle& tBundle);  // checks, note, WritePair, note
    bool Open(uint64_t nNote, Secret* ptCollect, uint32_t* pnWritten, Print* ptCharacter,
              Print* ptStash);  // for collecting; the prints are of the files on disk now
    Collected Weigh(const Bundle& tBundle, uint64_t nHostingNow);  // bMayDrop only if the host now hosts another game than the bundle's
    Collected Decide(Choice eChoice);  // writes
    void KeepLonger(uint64_t nNote);   // as HostSaves::KeepLonger
    void AllConfirmed(uint32_t nUpTo);  // the note goes, unless a bundle above nUpTo was written here
    void End();

private:
    struct Impl;
    std::unique_ptr<Impl> m_p;
};

// A save this phone keeps for a guest who hasn't confirmed it. Both read or change files, and need no running game.
struct Undelivered {
    std::array<uint8_t, 16> aId{};
    std::string sCharacter;  // the guest's
    std::string sOwner;      // the host's, in whose game it was: "Bram, for Maira's guest"
    int64_t nSince = 0;  // seconds since 1970
};
std::vector<Undelivered> ListUndelivered();
bool DeleteUndelivered(const std::array<uint8_t, 16>& aId);  // false: it is still there, or there was none

enum class Recovered { Nothing, Finished, SetAside, NoSpace, TooNew };
Recovered FinishFrameFile(const std::string& sSaveFolder, bool bHardcore);  // the hook at the end of StashFile::Recover

}  // namespace Win32Posix::Wifi

#endif
