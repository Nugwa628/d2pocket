// For tests of the setup, which has no running game: what the gate would answer the saving part.
#if D2_WIFI_PLAY

#include "Source/StormMac/Win32Posix/WifiSaves.h"

namespace Win32Posix::Wifi {
std::shared_ptr<const Check::ItemTables> Tables() { return nullptr; }
}  // namespace Win32Posix::Wifi

#endif
