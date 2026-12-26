// One press moves an item between the bag and the open cube or original stash, by the game's own commands: any server takes them.
#pragma once

#include "Source/D2Headers/d2_platform.h"

#if !defined(_WIN32) && D2_BACKEND_POSIX

struct D2UnitStrc;

namespace D2Client::UI::QuickMove {

// Whether the cube's panel or the original stash is open. False with the bigger stash, which has StashTabs::MoveAt.
bool IsOffered();
// Touch's button: while it is on, a tap on an item moves it. It goes off when the panel closes.
bool IsOn();
void SetOn(bool bOn);
// Whether a click on an item moves it now: the button is on, or Ctrl is held.
bool TakesClicks();
// The hand is the move's: nothing the player presses may use it. Also once the item of a lift that took too long is there.
bool IsUnderWay();
// Not answered yet: the server may have the item in its hand while the player's is still empty. What takes whatever is there has to wait.
bool IsPending();
// An item with a lift or a put on its way: no other command may go out for it.
bool IsWaiting(D2UnitStrc* pItem);
// To the other side. An item that can't go there stays where it is, with the game's own sound for it.
void Move(D2UnitStrc* pItem);
// What is under this point in one of the two grids. False when nothing is there.
bool MoveAt(int nX, int nY);
// Every frame.
void Step(bool bPlaying);
// The game's own ping has gone out, its answer has come, and a new game begins.
void PingSent();
void PingAnswered();
void NewGame();

}  // namespace D2Client::UI::QuickMove

#endif  // !defined(_WIN32) && D2_BACKEND_POSIX
