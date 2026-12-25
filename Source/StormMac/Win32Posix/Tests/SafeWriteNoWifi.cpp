// d2_safe_write_test links PlayerSave.cpp without the server: there is no hosted game in it.
#if D2_WIFI_PLAY
#include "Source/D2Game/Game/Server.h"
#include "Source/D2Net/D2Net.h"

namespace D2Net::Game::Server {
bool QServerIsWifi() { return false; }
}  // namespace D2Net::Game::Server
namespace D2Game::GAME::Server {
void WifiAskFrame() {}
}  // namespace D2Game::GAME::Server
#endif
