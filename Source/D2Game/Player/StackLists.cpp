// What lies on which stack tab, and where (SharedStacks.h). Empty until package 4.
#include "Source/D2Game/Player/SharedStacks.h"

#if !defined(_WIN32) && D2_BACKEND_POSIX

namespace D2Game::PLAYER::SharedStacks {

const std::vector<Place>& ListOf(StashWire::Tab) {
    static const std::vector<Place> s_aNone;
    return s_aNone;
}
bool FindPlace(uint16_t, StashWire::Tab*, int*) { return false; }

}  // namespace D2Game::PLAYER::SharedStacks

#endif  // !defined(_WIN32) && D2_BACKEND_POSIX
