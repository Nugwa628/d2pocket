// The shared stash in a running game, server side: the one owner of player page 5. Ours, not reconstructed.
//
// ---- who calls, and when ---- (the bodies are package 3's; everything runs on the server's thread, inside a frame)
//   PlayerSave.cpp   Begin after a character is loaded, IsOnSharedPage for what stays out of the .d2s, Save in place of
//                    Win32Posix_ReplaceSave.
//   PlayerMsg.cpp    MayEnter, MayLeave, MayChange before anything moves; HandleCommand from ClickButton.
//   SUnit.cpp        Leave from SetInteractInfo and ClearInteractInfo.
//   Server.cpp       HasChanged, to cancel Home's skip of a second save in one frame. LeaveIfAway each frame, Leave before the save
//                    of a player who goes.
//   Player.cpp       End when the player is freed.
//   SharedStacks     StashOf and NoteChanged, for the counts.
//   Wi-Fi host       Begin with Whose::Guest at an arrival, TakePair and NoteTaken for each frame, TakePair and Empty for one who goes.
//
// The state belongs to a player, never to the program: a host has one stash per guest. A player without Begin has none; every
// question about page 5 is then answered with no, and Save writes the character alone.
#pragma once

#include "Source/D2Headers/d2_platform.h"

#if !defined(_WIN32) && D2_BACKEND_POSIX

#include <string>

#include "Source/StormMac/Win32Posix/StashFile.h"
#include "Source/StormMac/Win32Posix/StashWire.h"

struct D2UnitStrc;
struct SGAMEDATA;

namespace D2Game::PLAYER::SharedStash {

// The player's inventory page that is the open shared page, and only that. The other pages are bytes in StashOf.
constexpr int kPage = 5;

// ---- the state of one player ----

// Whose stash it is. ThisPhone: the tabs work while "Bigger stash" is on in this phone's Options. Guest: that player chose on the
// other phone, and one who left it at home has an eClosed; here it is in memory only, and Save refuses it.
enum class Whose { ThisPhone, Guest };

// Gives the player this stash, in place of an earlier one. eState: what StashFile::Read or Check answered. With Damaged and TooNew
// the shared tabs are closed and Save never touches the file; aBytes is then not looked at. Missing: an empty stash.
// NotNow counts as Damaged. eWhose: see there. tBase: from the same Read. Save hands it to WritePair and takes the next one over from Written.
// eClosed: another reason to keep the shared tabs closed (Wi-Fi, left at home, classic), else kTextNone.
// False when aBytes is not Whole: nothing changed.
bool Begin(SGAMEDATA* pGame, D2UnitStrc* pPlayer, StashFile::State eState, const StashFile::Bytes& aBytes, const StashFile::Fingerprint& tBase,
           StashWire::Text eClosed = StashWire::kTextNone, Whose eWhose = Whose::ThisPhone);
// Frees it, without saving. The player has left the stash before (Leave).
void End(D2UnitStrc* pPlayer);
// The items of the open page are freed and the stash with them, without saving and without a word to the client: for a player who
// goes, in the frame of the last TakePair and before body, trade or pointer are touched. After it the player has no stash.
void Empty(SGAMEDATA* pGame, D2UnitStrc* pPlayer);
// The table fingerprint of the running game, as StashFile::Stash::nTables has it. Only while a game runs: in the menus the game's tables
// are not loaded. There the Wi-Fi side takes the same number from its own (ItemTables::StashSum).
uint32_t TablesNow();
// The player's stash in memory, for package 4's counts and the gold. The items of the open page are not in it but on page 5. Null
// without a stash and while the shared tabs are closed.
StashFile::Stash* StashOf(D2UnitStrc* pPlayer);
// After every change to StashOf or to page 5.
void NoteChanged(D2UnitStrc* pPlayer);
// Whether something changed since the last save that was safe.
bool HasChanged(D2UnitStrc* pPlayer);
// One message for the next time the player opens the stash (kTextChanged).
void TellAtStash(D2UnitStrc* pPlayer, StashWire::Text eText);

// ---- page 5 ----

// Whether the item lies in the page 5 grid of the player: mode Container, page 5, and really in that grid's list. The page number
// alone is not enough. It is what the .d2s leaves out.
bool IsOnSharedPage(D2UnitStrc* pPlayer, D2UnitStrc* pItem);
// Whether the item may be put on page 5, taken off it, or changed on it now: in town, the stash object in use, a shared page open,
// the player's own item; entering also: no Horadric Cube and no quest item; leaving also: "carry only one". Asked before anything
// moves. On a no, nothing has changed and the player has been told why (kMessage).
// nX, nY: where it is to lie. Not on an item of this page that could not be shown (kTextNotShown), though the place looks empty.
bool MayEnter(SGAMEDATA* pGame, D2UnitStrc* pPlayer, D2UnitStrc* pItem, int nX, int nY);
bool MayLeave(SGAMEDATA* pGame, D2UnitStrc* pPlayer, D2UnitStrc* pItem);
bool MayChange(SGAMEDATA* pGame, D2UnitStrc* pPlayer, D2UnitStrc* pItem);

// The player's visit to the stash ends, whatever ended it: the open page becomes bytes, then its items are freed, then it is saved
// if something changed. Does nothing when no shared page is open. False: the page could not become bytes and stays open.
bool Leave(SGAMEDATA* pGame, D2UnitStrc* pPlayer);
// Each frame: Leave for a player who is no longer at the stash, however that came: dead, in another act, out of town.
void LeaveIfAway(SGAMEDATA* pGame, D2UnitStrc* pPlayer);

// ---- the Horadric Cube below the stacks ----

// The player's own cube, lying in the bag or in Personal.
bool IsOwnCube(D2UnitStrc* pPlayer, D2UnitStrc* pItem);
// The player has such a cube, and its grid is the 3x4 one that is drawn there.
bool HasCubeBelowStacks(SGAMEDATA* pGame, D2UnitStrc* pPlayer);

// ---- commands ----

// A command of StashWire.h with its 32 bits as they were packed. False for one that makes no sense or is not allowed here
// (SERVERSTATUS_BAD_PARAMS); a refusal the player can bring about, such as a full page, is true and a kMessage.
bool HandleCommand(SGAMEDATA* pGame, D2UnitStrc* pPlayer, uint16_t nCommand, uint32_t nBits);
// Sends the item changes that wait for the frame's end now, with the bigger stash off too.
void SendQueuedItems(SGAMEDATA* pGame, D2UnitStrc* pPlayer);

// ---- saving ----

struct Pair {
    StashFile::Kind eKind = StashFile::Kind::Softcore;
    std::string sName;
    StashFile::Bytes aCharacter;
    bool bStash = false;      // false: "unchanged"; aStash is empty then
    StashFile::Bytes aStash;  // with the open page's items in it, and without its checksum until StashFile::Seal
};
// The character and the stash from this frame, as bytes, for WritePair or the bundle. Works with a page open, which stays
// as it is, and before the player is cleaned up. False when one of them is too large; *peText says which.
bool TakePair(SGAMEDATA* pGame, D2UnitStrc* pPlayer, Pair* ptPair, StashWire::Text* peText);
// TakePair and StashFile::WritePair on this program's own disk. The answer goes to Phone::NoteSaved.
StashFile::Written Save(SGAMEDATA* pGame, D2UnitStrc* pPlayer);
// The last TakePair of this player is safe in a frame, and nothing happened in the game since: the stash has not changed any more.
void NoteTaken(D2UnitStrc* pPlayer);

}  // namespace D2Game::PLAYER::SharedStash

#endif  // !defined(_WIN32) && D2_BACKEND_POSIX
