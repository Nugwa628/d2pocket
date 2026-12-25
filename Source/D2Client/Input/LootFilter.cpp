// The loot filter's side of the game: what an item on the ground is, and which ones the player dropped.
#include "Source/D2Client/Input/PadGame.h"

#if !defined(_WIN32) && D2_BACKEND_POSIX

#include <unordered_set>

namespace D2Client::Input {

namespace {

std::unordered_set<int> s_aDropped;  // GUIDs

}  // namespace

bool IsItemHidden(D2UnitStrc* pItem) {
    (void)pItem;
    return false;
}

void NoteDropped(int nItemGUID) {
    s_aDropped.insert(nItemGUID);
}

bool WasDropped(int nItemGUID) {
    return s_aDropped.count(nItemGUID) != 0;
}

void ResetDropped() {
    s_aDropped.clear();
}

}  // namespace D2Client::Input

#endif  // !defined(_WIN32) && D2_BACKEND_POSIX
