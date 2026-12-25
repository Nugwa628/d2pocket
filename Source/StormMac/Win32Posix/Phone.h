// What the game and the app around it tell each other on a phone: the title menu's way to the mods and files, a character
// that was refused, and what a mod's state.ini and moved.ini record (ModLibrary.h). For D2Launch, D2Client and D2Game,
// so with no header of the host's in it.
//
// Every call but NoteNew, NoteLoading and NoteAway is for the game's main thread. All of them return quickly and none fails: what can't be
// written is left out. games.ini and lastsave.<choice> beside it (the last save, and why it failed) are written for Diablo II
// too; the other files are a mod's alone (ModId() is not empty), and Diablo II's own start touches no file of a mod.
#pragma once

#if !defined(_WIN32) && D2_BACKEND_POSIX

#include <stddef.h>
#include <stdint.h>

namespace Phone {

// ---- the title menu (MainMenus.cpp) ----

// Whether the app has pages for mods and files, and the title menu buttons for them. On Android, and anywhere with
// D2_PHONE_MENU=1 in the environment, for tests. False gives the menu of the PC. The same for the whole process.
bool HasLibrary();
enum class Page { Mods = 0, Files = 1 };
// Leaves the game for that page. Android: calls the static D2PocketActivity.openLibrary(int page), which ends this
// process. Elsewhere it writes one line to stderr, "phone: open mods" or "phone: open files", for the tests, and returns.
void Open(Page ePage);

// ---- a character that was refused ----

// From the client's handler of packet 0xB4 in a single player game: keeps the reason for the next title menu.
void NoteRefused(int nReason);
// From the title menu, before its early return: true once after each NoteRefused, with the reason. 3: another game's.
bool TakeRefused(int* pnReason);

// ---- a character that could not be saved ----

// From the game's writers of a .d2s, right after each Win32Posix_ReplaceSave: errno tells why it failed.
// szName: the character's, without the ending; null or empty when it is not known. Writes lastsave.<choice> in place.
void NoteSaved(bool bSaved, const char* szName);
// From SaveToFile, when the character is more than D2_SAVE_FILE_MAX.
void NoteTooLarge(const char* szName);
// For the running game and the title menu: the text to show, once in each after a failed save, unless a good one followed; else null.
// Only a good save or the title menu ends the failure: until then the next start tells it too. The text lives until the next call.
// The menu's box takes four lines of about 22 letters.
const char* TakeFailedSave();
// For the title menu: the words for a refused character, else TakeFailedSave's, which then waits for the next title menu.
const char* TakeMenuText();

// ---- other words for the player ----

// From the server: words that TakeFailedSave gives out as well, in the running game and at the title menu, one text at a time.
void NoteWords(const char* szText);
// From the server, before it refuses a load: why. The title menu then shows this in place of its own words for a refused character.
void NoteNotLoaded(const char* szWhy);

// ---- the start ----

// From POSIX_LocateGameData, once, when the game is going to start: reads lastsave.<choice>, or makes it; writes games.ini (NotePlayed) and Starting=1.
void NoteStarting();
// From the title menu, each time it comes up, before TakeFailedSave: writes Starting=0, the first time only.
void NoteMenu();
// From the activity, on any thread, when the player leaves the app and comes back: a mod left before its menu
// did not fail to start, unless it had stopped drawing or a message box was open.
void NoteAway(bool bAway);
// From the first frame in the world, when the tables are loaded: writes them into state.ini when they are not what is there.
// anMapCells: the pictures in MaxiMap, Act2Map, Act4Map and ExTnMap. nClassSkills: nSkillCountMaxPerClass.
void NoteLimits(uint32_t nSkillCount, const uint32_t (&anMapCells)[4], int nMaxLevel, uint32_t nClassSkills);

// ---- characters from the separate app ----

// From where the menu writes a new character's .d2s, before it does: writes at once that no other one of this name was
// opened (ForgetOpened). szName: without the ending.
void NoteNew(const char* szName, const void* pData, size_t nSize);
// From where the game reads a character's .d2s, before anything can save it; from any thread. Keeps the name and the
// CRC-32 of these bytes for NoteOpened. A character that never played goes through NoteNew too.
void NoteLoading(const char* szName, const void* pData, size_t nSize);
// From the first live frame in the world, Input::Frame: writes Opened=1 for what NoteLoading kept (MarkOpened), once
// for each loading.
void NoteOpened();

}  // namespace Phone

#endif  // !defined(_WIN32) && D2_BACKEND_POSIX
