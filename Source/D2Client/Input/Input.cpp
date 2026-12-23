// The controller and touch input's one call a frame, and the choice between game and menu.
#include "Source/D2Client/Input/PadGame.h"

#if !defined(_WIN32) && D2_BACKEND_POSIX

#include "Source/D2Client/D2Client.globals.h"
#include "Source/D2Client/Game/Game.h"
#include "Source/D2Client/UI/Dialog.h"
#include "Source/D2Client/UI/Path.h"
#include "Source/D2Client/UI/Text.h"
#include "Source/D2Client/UI/npcmenu.h"
#include "Source/D2Client/UI/ui.h"
#include "Source/D2Client/Unit/Player.h"
#include "Source/D2Common/D2UnitStrc.h"
#include "Source/D2Headers/D2UnitAccess.h"
#include "Source/D2Headers/d2_enums.h"

namespace D2Client::Input {

namespace {

// What a change of ends every press.
struct Scene {
    bool bPlaying;  // a game is loaded and not being left
    bool bDead;
    Pad::Context eContext;
    Pad::InputDevice eDevice;
};

Scene s_tScene = {};
uint32_t s_nTick;
bool s_bPointerWaits;  // the stick walked the character into the menu and has not been centred since

bool IsDying(const D2UnitStrc* pPlayer) {
    return UnitGetMode(pPlayer) == eD2PlayerAnimMode_ns::Death || UnitGetMode(pPlayer) == eD2PlayerAnimMode_ns::Dead;
}

}  // namespace

void Frame() {
    PadTestCall();

    const Pad::Context eContext = GetContext();
    const uint64_t nNowMs = Pad::NowMs();
    Pad::Intent tIntent;
    Pad::ReadIntent(eContext, nNowMs, &tIntent);
    StepLabels(tIntent);

    const D2UnitStrc* pPlayer = UNIT::Player::GetPlayerUnitUI();
    const bool bPlaying = pPlayer && GAME::Game::ServerLoadingComplete && !GAME::Game::GetExitFlag3();
    const Scene tScene = {bPlaying, bPlaying && IsDying(pPlayer), eContext, tIntent.eDevice};
    if (!bPlaying || tScene.bPlaying != s_tScene.bPlaying || tScene.bDead != s_tScene.bDead || tScene.eContext != s_tScene.eContext ||
        tScene.eDevice != s_tScene.eDevice) {
        ReleaseActions();
    }
    if (eContext != s_tScene.eContext) {
        s_bPointerWaits = eContext == Pad::kContextMenu;
    }
    s_tScene = tScene;
    if (!bPlaying) {
        return;
    }

    const uint32_t nTick = GAME::Game::GetEntryIndex();
    const bool bNewTick = nTick != s_nTick;
    s_nTick = nTick;
    if (eContext == Pad::kContextGame) {
        StepActions(tIntent, nTick, bNewTick);
        return;
    }

    // The world goes on under a panel, so the character still has to be stopped.
    Pad::Intent tRest = {};
    tRest.eDevice = tIntent.eDevice;
    tRest.eContext = eContext;
    StepActions(tRest, nTick, bNewTick);

    s_bPointerWaits = s_bPointerWaits && (tIntent.fMoveX != 0.0f || tIntent.fMoveY != 0.0f);
    if (s_bPointerWaits) {
        tIntent.fMoveX = 0.0f;
        tIntent.fMoveY = 0.0f;
    }
    StepPanels(tIntent, nNowMs);
}

Pad::Context GetContext() {
    static const eD2UIvars kMenus[] = {UI_ESCMENU, UI_CONFIG, UI_SKILLSELECT, UI_CHATBOX, UI_MSGLOG, UI_HELPSCREEN, UI_QUESTSCROLL, UI_NPCMENU, UI_MPTRADE};
    for (const eD2UIvars eFlag : kMenus) {
        if (UI::ui::GetUIFlag(eFlag)) {
            return Pad::kContextMenu;
        }
    }
    const bool bMenu = UI::Path::DrawGetTypeOfBorder() != 0 || UI::npcmenu::IsAnyNpcDialogOpen() || UI::Text::IsScrollingTextActive() || UI::Dialog::GetDialogCounter() != 0;
    return bMenu ? Pad::kContextMenu : Pad::kContextGame;
}

bool IsTextEntryActive() {
    return UI::ui::GetUIFlag(UI_CHATBOX) != 0;
}

}  // namespace D2Client::Input

#endif  // !defined(_WIN32) && D2_BACKEND_POSIX
