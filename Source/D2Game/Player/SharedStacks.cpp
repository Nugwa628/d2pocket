// The stacks of the shared stash (SharedStacks.h). Empty until package 4: nothing may be stacked, and nothing is taken.
#include "Source/D2Game/Player/SharedStacks.h"

#if !defined(_WIN32) && D2_BACKEND_POSIX

namespace D2Game::PLAYER::SharedStacks {

bool May(SGAMEDATA*, D2UnitStrc*, uint16_t*) { return false; }
D2UnitStrc* Make(SGAMEDATA*, D2UnitStrc*, uint16_t) { return nullptr; }
StashWire::Text Put(SGAMEDATA*, D2UnitStrc*, D2UnitStrc*) { return StashWire::kTextNoStack; }
StashWire::Text Take(SGAMEDATA*, D2UnitStrc*, const StashWire::Take&, int* pnTaken) {
    *pnTaken = 0;
    return StashWire::kTextNoStack;
}
int StoreAll(SGAMEDATA*, D2UnitStrc*) { return 0; }

}  // namespace D2Game::PLAYER::SharedStacks

#endif  // !defined(_WIN32) && D2_BACKEND_POSIX
