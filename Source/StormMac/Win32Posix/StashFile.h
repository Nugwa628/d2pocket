// The shared stash on the disk, and saving it together with a character: no game header, no SDL. The game, the setup, the tests
// and the Wi-Fi gate use it.
//
// ---- on the disk ---- (all in the game's own Save folder; "Hardcore" for the other kind)
//   SharedStash-Softcore.d2pstash          S, the shared stash
//   SharedStash-Pending-Softcore.d2pstash  P, a save under way: the whole new character A and the whole new S. Normally absent
//   SharedStash-Aside-<date>.d2pstash      a P that could not be used, kept for the player
//   SharedStash-Changed-Softcore-<date>.d2pstash, SharedStash-Changed-<name>-<date>.d2pkept
//                                          an S or A changed outside during a game, copied before a save replaced it
//   SharedStash-Seen                       per character: the last .d2s known to be on the disk, and the one being written
//   SharedStash.lock                       one program at a time. Nobody ever deletes it, no clean-up and no restore either: a
//                                          second program would get a new one while the first still holds the old
//
// ---- who calls, and when ----
//   Lock       first, by everybody who changes something here or in a .d2s. The game holds one from before its first character
//              list until it ends, the setup one for each change.
//   Recover    for both kinds before every character list, new character, delete, conversion, backup, import, restore and mod
//              removal; for the character's kind before every load. With the bigger stash off too.
//   Read       after Recover, when a character loads (package 3), and to count for the setup's words (package 6).
//   Seen::...  Compare when a character loads; Forget at a delete and at a new character; MakeNew after a restore as a whole.
//   WritePair  for every .d2s the game writes, with or without the stash. It does the noting of Seen by itself.
//
// ---- rules ----
// Every function may be called from any thread: they wait for each other. There is no state in here but the lock and the one hook
// of Recover. A call with a Lock that is not held changes nothing and says that it failed.
// Without memory any of them may throw std::bad_alloc, and nothing else. The files are then as after a kill at that point: the
// next Recover finishes or undoes it. A caller that goes on without catching it ends the program, which is as safe.
// An S that is damaged or too new, and a P that is too new, are never written over, whoever asks.
// A Save folder that is not there is not an empty one: every function then changes nothing and says "not now". Only a new Lock
// makes it, and only when this program holds no other on it.
#pragma once

#if !defined(_WIN32)

#include <stddef.h>
#include <stdint.h>

#include <array>
#include <string>
#include <vector>

namespace StashFile {

using Bytes = std::vector<uint8_t>;

enum class Kind : uint8_t { Softcore = 0, Hardcore = 1 };

constexpr int kPages = 5;
constexpr int kPageSide = 10;               // a page is 10x10
constexpr uint8_t kMaxStack = 99;
constexpr uint32_t kMaxGold = 12500000;     // of the shared stash
constexpr size_t kMaxStashBytes = 1 << 20;  // until package 11 has measured full Median stashes
constexpr size_t kMaxName = 15;             // letters of a character's name

// ---- the lock ----

// Holds the folder for one program from construction to destruction. A second Lock of the same program on the same folder shares
// it, so the game, a load and the Wi-Fi gate each make their own. It never waits. The first one makes a missing folder.
// On a file system that has no locks at all (flock says ENOSYS, EOPNOTSUPP, ENOTSUP, EINVAL or ENOLCK) it counts as held, and is
// shared within this program as always; only a second program is then not kept out. Any other error: not held.
class Lock {
public:
    // sSaveDir: the Save folder, as a POSIX path or as the game spells it, with or without the last slash.
    // sGame: "" for Diablo II, else the mod's id (Win32Posix::ModId(), PhoneSetup's sId). A stash of another game is damaged.
    Lock(const std::string& sSaveDir, const std::string& sGame);
    ~Lock();
    Lock(const Lock&) = delete;
    Lock& operator=(const Lock&) = delete;

    bool IsHeld() const { return m_bHeld; }
    int Error() const { return m_nError; }  // why not: EWOULDBLOCK when another program has it
    const std::string& Dir() const { return m_sDir; }  // POSIX, without the last slash
    const std::string& Game() const { return m_sGame; }

private:
    std::string m_sDir;
    std::string m_sGame;
    bool m_bHeld = false;
    int m_nError = 0;
};

// ---- a file that can never be read ----

// For a start that waits for a file. nError: why the look at it failed, 0 when it worked. True when it has failed at every look for
// ten seconds or more, three times at least, in this run of the program, and not for want of memory or file handles. The player was
// then told to try again and did: the file goes aside, unread, instead of keeping all characters locked for ever.
bool FailsForGood(const std::string& sPath, int nError);

// ---- what is in it ----

// A code as the item table has it, four bytes filled up with spaces: "r01 ". Median has codes with the byte 0xB5.
using Code = std::array<char, 4>;

struct Item {
    Code tCode{};
    uint8_t nWidth = 1;  // in squares, 1 or more
    uint8_t nHeight = 1;
    uint8_t nX = 0;  // the upper left square on its page
    uint8_t nY = 0;
    Bytes aBytes;  // the item as a .d2s has it, with what is in its sockets; 1 to 65,535 bytes
};
struct Stack {
    Code tCode{};
    uint8_t nCount = 0;  // 1 to kMaxStack; an empty stack is not in the list
};
struct Stash {
    uint32_t nTables = 0;  // the table fingerprint of 5.1, made by the server. Another one than the game's: the pages stay closed
    uint32_t nGold = 0;    // up to kMaxGold
    std::array<std::vector<Item>, kPages> aPages;
    std::vector<Stack> aStacks;  // each code once. One the game does not know is kept as it is
};

// No item, no stack, no gold.
bool IsEmpty(const Stash& tStash);
// Whether every item lies inside its page and on no other. False is no damage: such an item stays in the file (5.1).
bool AllFit(const std::vector<Item>& aPage);

// The four answers of 5.1, and one that is none.
enum class State : uint8_t {
    Missing,  // no file: the tabs are open and empty
    Whole,    // the tabs are open
    Damaged,  // cut, changed, of another game or kind, or not readable at all: the shared tabs are closed (kTextDamaged)
    TooNew,   // of a newer D2Pocket: the shared tabs are closed (kTextTooNew)
    // Only from Read: nobody could look. The Save folder is not there, the lock is not held, or the program has no file handle or
    // memory left. It says nothing about the stash: the shared tabs are closed (kTextDamaged), and a later Read may answer.
    NotNow,
};

// The bytes of a stash, for WritePair and for the bundle. False, and nothing written, when it is more than kMaxStashBytes or
// breaks a limit above: ask before an item is moved in, and refuse the move.
bool Build(const Stash& tStash, const std::string& sGame, Kind eKind, Bytes* paBytes);
// The same without the checksum, for a caller with little time: whoever reads or writes the bytes calls Seal first, which needs no
// memory and may come twice. Bytes that are no stash stay as they are. ptOpen: page nOpen is this one, not the one in tStash.
bool BuildUnsealed(const Stash& tStash, const std::string& sGame, Kind eKind, Bytes* paBytes, int nOpen = -1, const std::vector<Item>* ptOpen = nullptr);
void Seal(Bytes* paBytes);
// The other way: Whole, Damaged or TooNew. *ptStash is written for Whole only. ptStash may be null.
State Parse(const Bytes& aBytes, const std::string& sGame, Kind eKind, Stash* ptStash);
// ---- fingerprints ----

struct Fingerprint {
    enum class Is : uint8_t {
        Missing,     // there is no file: a value of its own
        There,
        Unreadable,  // there is one that can't be read: the same as nothing, not even as itself
    };
    Is eIs = Is::Missing;
    uint32_t nSize = 0;
    std::array<uint8_t, 32> aHash{};
};
bool Same(const Fingerprint& tA, const Fingerprint& tB);
Fingerprint FingerprintOf(const void* pBytes, size_t nSize);

// What is on the disk now. *ptStash is written for Whole, and made empty for Missing. Call Recover first. Each may be null.
// *ptBase: the S that *ptStash was made from. Keep it with the stash in memory for as long as that lives: WritePair asks for it.
State Read(const Lock& tLock, Kind eKind, Stash* ptStash, Fingerprint* ptBase = nullptr, Bytes* paBytes = nullptr);

struct Pair {
    Fingerprint tCharacter;
    Fingerprint tStash;
};
// Both files as they are on the disk now, for "Join again" (package W). sName: without ".d2s". Both are Unreadable, not Missing,
// when the folder is not there.
Pair Fingerprints(const Lock& tLock, Kind eKind, const std::string& sName);

// ---- finishing the last save ----

enum class Recovery : uint8_t {
    Nothing,   // there was no save under way
    Finished,  // there was one, and both files are whole now. Nothing to tell
    // The files were changed outside the game. They are as they were, and the save is in sFile. Say message 1 once, with sName:
    // "The last save of Bram could not be completed, because its files can't be read or were changed outside the game. The files are
    // as you left them. The unfinished save was kept." sName is empty when the file did not tell it. Also for a save, or one of its two files,
    // that can never be read (FailsForGood).
    SetAside,
    // It can't be finished now; nothing is lost, and the next call tries again. Until then no character of this kind is loaded,
    // made, converted or deleted; the list still shows them. nError says why, nearly always ENOSPC: "There is not enough free
    // space to finish the last save. Free some space and try again. Nothing is lost." ENOENT: the Save folder is not there.
    // Also when a file or the folder could not be read just now (EIO, EMFILE ...): that says nothing about what is in it.
    // Choose the words by nError: only ENOSPC and EDQUOT mean "free some space".
    NoSpace,
    // The save is of a newer D2Pocket. Nothing was touched, and no character of this kind loads: "Please update D2Pocket".
    TooNew,
};
// What the hook answers. nError: the errno, for NoSpace.
struct HookAnswer {
    Recovery eAnswer = Recovery::Nothing;
    int nError = 0;
    std::string sName;  // whose save it was, for SetAside
};
struct Recovered {
    Recovery eAnswer = Recovery::Nothing;
    std::string sName;  // whose save it was. Empty where P did not tell it, and with NoSpace also when no save may replace that P
    // The name of the file it is kept in. Not empty: message 1 is due, also when eAnswer is no longer SetAside because of the hook.
    std::string sFile;
    int nError = 0;    // NoSpace: the errno, the stash's or the hook's
    HookAnswer tHook;  // the hook's own answer, whatever became of eAnswer: what the caller tells the player about its file
    bool MayLoad() const { return eAnswer != Recovery::NoSpace && eAnswer != Recovery::TooNew; }
};
// The first table of 5.3, for one kind. May be called at any time and as often as wanted.
Recovered Recover(const Lock& tLock, Kind eKind);

// One function that Recover calls at its very end, each time it runs and with every answer, also Nothing, NoSpace and TooNew and
// with a Lock that is not held: for another part of the app that has a file to finish before a character is listed or loaded.
// The stash's own files are as they will stay. It gets the caller's Lock (Dir() is the Save folder), the kind and the stash's own
// answer.
//
// It can stop a load but never allow one: where the stash's answer lets characters load, NoSpace and TooNew from the hook become
// Recover's answer. Its Nothing, Finished and SetAside change nothing, and no name or file of the stash is lost by any.
//
// The folder is still locked, by Recover's caller, unless tLock.IsHeld() says no; the functions here do not wait for it, so it may
// call Read, Fingerprints and WritePair with tLock, but never Recover. Two threads that call Recover may be in the hook at the
// same time: it keeps them apart by itself. WritePair never calls it, nor does the recovery that WritePair does.
using RecoverHook = HookAnswer (*)(const Lock& tLock, Kind eKind, const Recovered& tAnswer);
// Null, as at the start: none. Once, when the program starts and before it has other threads; there is only one.
void SetRecoverHook(RecoverHook pfnHook);

// ---- saving ----

enum class Why : uint8_t {
    None,
    TooLarge,        // the character is over D2_SAVE_FILE_MAX: "too many items"
    NoSpace,         // choose the words by nError: only ENOSPC and EDQUOT mean "free some space"
    WriteFailed,     // "writing failed", or a file could not be read; nError has the errno. ENOENT: the Save folder is not there
    OtherPending,    // the last save of another character, sOther, can't be finished; nError says why
    StashDamaged,    // S can't be read or is damaged, and there is a stash to write
    StashTooNew,     // S, or the save under way, is of a newer D2Pocket
    BadStash,        // pStash is not Whole for this game and kind, or its base is Unreadable: a fault of the caller
    BadName,         // the same
    // pStash was null, and the save that had the stash has just gone aside. Nothing is saved: call again at once, in the same
    // frame, with the bytes. A caller whose stash is not open has none and calls again with null; it works then.
    ChangedOutside,
    NotLocked,
};
struct Written {
    // True: the save counts, also for Home's "saved" and as "written" to a Wi-Fi host. It is synced under its own name, or whole
    // in P, and survives the end of the program and a power loss. False: eWhy says why; try again at the next save. A and S are as
    // before, or, when the disk fails to sync, the new ones are there and may not last.
    bool bSafe = false;
    Why eWhy = Why::None;
    int nError = 0;
    // With bSafe: false when it is still in P, as on a full disk. Say "Phone is full" once; the next save or Recover finishes it.
    bool bFinished = false;
    std::string sOther;  // OtherPending: whose
    // The base for the next WritePair. Take it over after every call, safe or not.
    Fingerprint tBase;
    // Not empty: S (kTextStashKept) or this character's A (kTextCharacterKept) was changed outside during the game, and that file
    // was copied to this name, for the log, before the save went on. Tell it, whether the save worked or not.
    std::string sKeptStash;
    std::string sKeptCharacter;
    // An earlier save that could not be finished went aside to this file, and whose it was. For the log: message 1 is for
    // Recover only, its "the files are as you left them" is not true once this save has replaced them.
    std::string sAsideFile;
    std::string sAsideName;
};
// Steps 2 to 4 of 5.2: the one way a .d2s of a running game gets on the disk. Both parts are from the same server frame.
//
// pStash: the bytes of Build, whether they changed or not; when the disk has the same, only the character is written.
//         null: the player's stash has not changed since it was read or last written safely, or is not open at all (the switch is
//         off, classic, damaged, too new). Then only the character is written, and S is not touched, whatever it is.
//         While the player's stash is open, null is not allowed after ChangedOutside, nor after any answer with sAsideFile, until a
//         save with the bytes was safe, also when the stash has not changed since: the disk may hold another one than the memory.
//         Both are right while a P is waiting: with null the stash is taken from this character's own P.
// tBase:  the S that the stash in memory was made from: Read's, then the tBase of the last Written. Not used with null.
// A P of another character is never replaced: this save fails with OtherPending.
//
// The stash in memory wins over one that was changed outside: an S that is neither tBase, nor pStash, nor in this character's own
// P is copied first, and so is an A that this character's P does not know. If the copy fails, so does the save, and nothing
// changed. Without a P a changed A is written over, as a .d2s always was. An S that was deleted outside is made again.
Written WritePair(const Lock& tLock, Kind eKind, const std::string& sName, const Bytes& aCharacter, const Bytes* pStash,
                  const Fingerprint& tBase);

// ---- noticing files of different days (5.4) ----

// A list that can't be read just now is left alone, with all its entries. One that can't be written any more is deleted when it
// would give a false alarm: a lost list counts as empty. There is none before the first shared stash. A name is a file: "Aldric" and
// "aldric" have an entry each where both files can be there.
namespace Seen {
// When a character loads, after Recover and before its first save. True once: the file is neither the last one known nor the one
// that was being written, and the shared stash of its kind has something in it. Tell kTextChanged and go on. A character without an
// entry gets one, without a message; so does one whose entry says that there was no file yet.
bool Compare(const Lock& tLock, Kind eKind, const std::string& sName);
// Before a .d2s is written by anybody but WritePair: what is on the disk now, and what comes. Both stay known until the next
// Compare; after WritePair only the new one is, so an older save that is put back is noticed.
void NoteWrite(const Lock& tLock, const std::string& sName, const Bytes& aCharacter);
// At a delete, and before a new character is written.
void Forget(const Lock& tLock, const std::string& sName);
// After characters and stash were restored together: the files as they are now are the known ones. A list that can't be read or
// written is deleted, whatever it says of others: old entries would give a false alarm. False with errno when that failed too.
bool MakeNew(const Lock& tLock, const std::vector<std::string>& aNames);
}  // namespace Seen

// ---- for Wi-Fi games (package W) ----

// Whether one item's bytes are an item of this code: the strict reader of the Wi-Fi work. Without one only the frame is checked.
using ItemCheck = bool (*)(const Item& tItem, void* pUser);
// A stash from elsewhere: size, checksum, lengths, codes, places (AllFit), counts, gold, game and kind, then pfnItem for each item.
// Stricter than Parse on purpose, by which our own stash keeps an item that lies on another one.
State Check(const Bytes& aBytes, const std::string& sGame, Kind eKind, ItemCheck pfnItem = nullptr, void* pUser = nullptr);

// What the player opened, by the phone's own record.
struct Opened {
    std::array<bool, kPages> abPages{};
    std::vector<Code> aStacks;
    bool bGold = false;
};
// True when everything the player did not open is the same, byte for byte. False too when one of them is not Whole.
bool SameExcept(const Bytes& aOld, const Bytes& aNew, const std::string& sGame, Kind eKind, const Opened& tOpened);

// ---- the switch ----

// "Bigger stash" in Options, per game, in Win32Posix.ini. Off until package 11. Read when the stash opens.
bool IsOn(const std::string& sGame);
// False when it could not be written; it is then as before.
bool SetOn(const std::string& sGame, bool bOn);

}  // namespace StashFile

#endif  // !defined(_WIN32)
