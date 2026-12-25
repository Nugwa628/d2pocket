// Saving and standing still when the app goes to the background: the running game's side, SDL's event watch and the calls from Android.
#include "Source/D2Client/Input/Background.h"
#include "Source/D2Client/Input/WifiBackground.h"

#if !defined(_WIN32) && D2_BACKEND_POSIX

#include "Source/D2Client/D2Client.globals.h"
#include "Source/D2Client/Game/Game.data.h"
#include "Source/D2Client/Game/Game.h"
#include "Source/D2Client/UI/EscMenu.h"
#include "Source/D2Client/UI/Text.h"
#include "Source/D2Client/UI/npcmenu.h"
#include "Source/D2Client/UI/ui.h"
#include "Source/D2Client/Unit/CUnit.h"
#include "Source/D2Client/Unit/Player.h"
#include "Source/D2Common/D2UnitStrc.h"
#include "Source/D2Game/Game/Server.h"
#include "Source/D2Headers/D2UnitAccess.h"
#include "Source/D2Headers/d2_enums.h"

#if !D2_TARGET_SERVER
#include <SDL3/SDL_error.h>
#include <SDL3/SDL_events.h>
#include <SDL3/SDL_thread.h>
#endif
#ifdef __ANDROID__
#include <android/log.h>
#include <jni.h>
#endif

namespace D2Client::Input {

namespace {

// Never destroyed: Android's UI thread may still wait on it while the process exits.
Background& TheBackground() {
    static Background* s_pBackground = new Background;
    return *s_pBackground;
}

bool IsSinglePlayer() {
    return geGameType == GAMETYPE_SINGLEPLAYER || geGameType == GAMETYPE_SINGLEPLAYER_UNCAPPED;
}

void LogSave(bool bEntering, bool bSaved, std::chrono::steady_clock::time_point tStart) {
#ifdef __ANDROID__
    const std::chrono::duration<double, std::milli> tTook = std::chrono::steady_clock::now() - tStart;
    __android_log_print(bSaved ? ANDROID_LOG_INFO : ANDROID_LOG_ERROR, "D2Pocket", "Save: %s, %.1f ms, %s",
                        bEntering ? "entering the background" : "asked", tTook.count(), bSaved ? "saved" : "FAILED");
#else
    (void)bEntering, (void)bSaved, (void)tStart;
#endif
}

class RunningGame final : public BackgroundGame {
public:
    SaveOutcome Save(bool bEntering, uint32_t* pnFrame) override {
        const auto tStart = std::chrono::steady_clock::now();
        const auto eSave = D2Game::GAME::Server::SaveSinglePlayerGame(pnFrame);
        switch (eSave) {
            case D2Game::GAME::Server::SP_SAVE_DONE:
            case D2Game::GAME::Server::SP_SAVE_FAILED:
                LogSave(bEntering, eSave == D2Game::GAME::Server::SP_SAVE_DONE, tStart);
                return eSave == D2Game::GAME::Server::SP_SAVE_DONE ? SaveOutcome::kSaved : SaveOutcome::kFailed;
            case D2Game::GAME::Server::SP_SAVE_SAME_FRAME:
                return SaveOutcome::kSaved;
            case D2Game::GAME::Server::SP_SAVE_DEAD:
                return SaveOutcome::kNever;
            case D2Game::GAME::Server::SP_SAVE_DYING:
            case D2Game::GAME::Server::SP_SAVE_NO_CLIENT:
                break;
        }
        return SaveOutcome::kLater;
    }

    bool IsLeaving() override { return GAME::Game::GetExitFlag2() || GAME::Game::GetExitFlag3(); }

    bool IsLoaded() override {
        return GAME::Game::ServerLoadingComplete && UNIT::Player::GetPlayerUnitUI() && UNIT::CUnit::GetCurrentRoom() &&
               D2Game::GAME::Server::IsSinglePlayerInGame();
    }

    bool StandsStill() override { return UI::ui::GetUIFlag(UI_ESCMENU) || UI::ui::GetUIFlag(UI_CONFIG); }

    void OpenMenu() override {
        const eD2PlayerAnimMode eMode = UnitGetMode(UNIT::Player::GetPlayerUnitUI());
        if (StandsStill() || UI::npcmenu::IsAnyNpcDialogOpen() || UI::Text::IsScrollingTextActive() || UNIT::Player::IsPlayerDead() ||
            eMode == eD2PlayerAnimMode_ns::Death || eMode == eD2PlayerAnimMode_ns::Dead) {
            return;
        }
        // As the mini panel's menu button: closing a panel makes the game refuse Esc for 100 ms.
        UI::ui::CloseActivePanels(0, 0);
        UI::ui::ClearCursorAnimationState();
        UI::EscMenu::ShowMenu(1, 0);
        UI::ui::SetCursorAnimationFlag();
        UI::ui::UpdateCursorAnimationTimer();
    }

    void CloseMenu() override {
        if (GAME::Game::GetExitFlag3()) {
            return;  // the loop ends with this frame
        }
        if (UI::ui::GetUIFlag(UI_CONFIG)) {
            UI::ui::SetUIFlag(UI_CONFIG, UI_RESET, 0);
        }
        UI::EscMenu::RestoreUIState(1);
    }
};

RunningGame s_tGame;

#if !D2_TARGET_SERVER
SDL_ThreadID s_nGameThread;

bool SDLCALL WatchEvent(void*, SDL_Event* pEvent) {
    if (pEvent->type == SDL_EVENT_WILL_ENTER_BACKGROUND && SDL_GetCurrentThreadID() == s_nGameThread) {
        TheBackground().EnterBackground(s_tGame);
    }
    return true;
}

void WatchOnce() {
    static bool s_bTried;
    if (s_bTried) {
        return;
    }
    s_bTried = true;
    s_nGameThread = SDL_GetCurrentThreadID();
    if (!SDL_AddEventWatch(WatchEvent, nullptr)) {
        fprintf(stderr, "Background: no event watch: %s\n", SDL_GetError());
    }
}
#endif

}  // namespace

int AskSave() {
#if D2_WIFI_PLAY
    if (const auto nAsk = AskWifiSave()) {
        return *nAsk;
    }
#endif
    return TheBackground().Ask();
}

bool WaitSaved(int nAsk, int nMs) {
#if D2_WIFI_PLAY
    if (const auto bOver = WaitWifiSaved(nAsk, nMs)) {
        return *bOver;
    }
#endif
    return TheBackground().Wait(nAsk, nMs);
}

void StepBackground() {
#if !D2_TARGET_SERVER
    WatchOnce();
#endif
#if D2_WIFI_PLAY
    StepWifi();
#endif
    if (!IsSinglePlayer()) {
        return;
    }
    if (s_tGame.IsLoaded() && !GAME::Game::GetExitFlag3()) {
        TheBackground().SetLive(true);
    }
    TheBackground().Step(s_tGame);
}

void EndBackground() {
    TheBackground().SetLive(false);
}

}  // namespace D2Client::Input

#ifdef __ANDROID__
extern "C" {

JNIEXPORT jint JNICALL Java_com_d2pocket_app_D2PocketActivity_nativeAskSave(JNIEnv*, jclass) {
    return D2Client::Input::AskSave();
}

JNIEXPORT void JNICALL Java_com_d2pocket_app_D2PocketActivity_nativeWaitSaved(JNIEnv*, jclass, jint nAsk, jint nMs) {
    D2Client::Input::WaitSaved(nAsk, nMs);
}

}  // extern "C"
#endif

#endif  // !defined(_WIN32) && D2_BACKEND_POSIX
