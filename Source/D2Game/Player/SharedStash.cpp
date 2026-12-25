// The shared stash in a running game (SharedStash.h). Empty until package 3: there is no stash, and page 5 is closed.
#include "Source/D2Game/Player/SharedStash.h"

#if !defined(_WIN32) && D2_BACKEND_POSIX

namespace D2Game::PLAYER::SharedStash {

bool Begin(SGAMEDATA*, D2UnitStrc*, StashFile::State, const StashFile::Bytes&, const StashFile::Fingerprint&, StashWire::Text) { return false; }
void End(D2UnitStrc*) {}
StashFile::Stash* StashOf(D2UnitStrc*) { return nullptr; }
void NoteChanged(D2UnitStrc*) {}
bool HasChanged(D2UnitStrc*) { return false; }

bool IsOnSharedPage(D2UnitStrc*, D2UnitStrc*) { return false; }
bool MayEnter(SGAMEDATA*, D2UnitStrc*, D2UnitStrc*) { return false; }
bool MayLeave(SGAMEDATA*, D2UnitStrc*, D2UnitStrc*) { return false; }
bool MayChange(SGAMEDATA*, D2UnitStrc*, D2UnitStrc*) { return false; }
bool Leave(SGAMEDATA*, D2UnitStrc*) { return true; }

bool HandleCommand(SGAMEDATA*, D2UnitStrc*, uint16_t, uint32_t) { return false; }

bool TakePair(SGAMEDATA*, D2UnitStrc*, Pair*, StashWire::Text* peText) {
    *peText = StashWire::kTextNone;
    return false;
}
StashFile::Written Save(SGAMEDATA*, D2UnitStrc*) {
    StashFile::Written tWritten;
    tWritten.eWhy = StashFile::Why::NotLocked;
    return tWritten;
}

}  // namespace D2Game::PLAYER::SharedStash

#endif  // !defined(_WIN32) && D2_BACKEND_POSIX
