// Players 1-8 from the options (Settings::nPlayers), as /players sets it. A typed one lasts until the option changes or another game starts.
#include "Source/D2Client/Input/PadGame.h"

#if !defined(_WIN32) && D2_BACKEND_POSIX

#include "Source/D2Client/Game/Game.h"
#include "Source/D2Game/Player/Player.h"

namespace D2Client::Input {

namespace {

uint32_t s_nApplied;  // the option's value last given to the game

bool IsSinglePlayer() {
    const eD2GSGameType eType = GAME::Game::GetD2GSGameType();
    return eType == GAMETYPE_SINGLEPLAYER || eType == GAMETYPE_SINGLEPLAYER_UNCAPPED;
}

void Apply() {
    s_nApplied = Pad::GetSettings().nPlayers;
    // 0 is the game's own value for one player. It outlives a game, and a hosted one uses it too.
    D2Game::PLAYER::Player::CommandPlayersX(IsSinglePlayer() && s_nApplied > 1 ? s_nApplied : 0);
}

}  // namespace

void StartPlayersOption() {
    Apply();
    Pad::SetPlayersFixed(!IsSinglePlayer());
}

void StepPlayersOption(bool bPlaying) {
    Pad::SetPlayersFixed(bPlaying && !IsSinglePlayer());
    if (IsSinglePlayer() && Pad::GetSettings().nPlayers != s_nApplied) {
        Apply();
    }
}

}  // namespace D2Client::Input

#endif  // !defined(_WIN32) && D2_BACKEND_POSIX
