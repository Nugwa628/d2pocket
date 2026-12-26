// The controller and touch input's one call a frame, and the choice between game and menu.
#include "Source/D2Client/Input/PadGame.h"

#if !defined(_WIN32) && D2_BACKEND_POSIX

#include "Source/D2Client/D2Client.globals.h"
#include "Source/D2Client/Engine/Cursor.h"
#include "Source/D2Client/Game/Game.h"
#include "Source/D2Client/Input/Background.h"
#include "Source/D2Client/Input/ControlsGame.h"
#include "Source/D2Client/UI/Automap.data.h"
#include "Source/D2Client/UI/Dialog.h"
#include "Source/D2Client/UI/Path.h"
#include "Source/D2Client/UI/SpellSel.h"
#include "Source/D2Client/UI/StashTabs.h"
#include "Source/D2Client/UI/Text.h"
#include "Source/D2Client/UI/WifiBoxes.h"
#include "Source/D2Client/UI/npcmenu.h"
#include "Source/D2Client/UI/ui.h"
#include "Source/D2Client/Unit/Player.h"
#include "Source/D2Common/D2Common.globals.h"
#include "Source/D2Common/D2UnitStrc.h"
#include "Source/D2Common/DataTbls/DataTbls.h"
#include "Source/D2Headers/D2UnitAccess.h"
#include "Source/D2Headers/d2_enums.h"
#include "Source/D2Lang/D2Lang.h"
#include "Source/StormMac/Win32Posix/Phone.h"

namespace D2Client::Input {

namespace {

// What a change of ends every press.
struct Scene {
    bool bPlaying;  // a game is loaded and not being left
    bool bDead;
    int nAct;  // another act is loaded within one frame, with bPlaying true before and after
    Pad::Context eContext;
    Pad::InputDevice eDevice;
};

Scene s_tScene = {};
uint32_t s_nTick;
bool s_bPointerWaits;  // the stick walked the character into the menu and has not been centred since

bool IsDying(const D2UnitStrc* pPlayer) {
    return UnitGetMode(pPlayer) == eD2PlayerAnimMode_ns::Death || UnitGetMode(pPlayer) == eD2PlayerAnimMode_ns::Dead;
}

// Binds the skill under the pointer to the slot of the skill button pressed on the open skill list. False when the press means something else: the
// interact button binds nothing, and its click on a skill must not select it.
bool AssignSlot(const Pad::Intent& tIntent) {
    if (!tIntent.nPressedOther || !UI::ui::GetUIFlag(UI_SKILLSELECT)) {
        return false;
    }
    int nSlot = -1;
    for (int i = 0; i < Pad::kSkillSlots && nSlot < 0; i++) {
        if (tIntent.nPressedOther & Pad::CommandBit(static_cast<Pad::Command>(Pad::kCmdSkill1 + i))) {
            nSlot = i;
        }
    }
    Pad::SnapItem aIcons[60];
    const int nIcons = UI::SpellSel::PadListSkillList(aIcons, 60);
    // Without the expansion the game has keys for the first nine slots only.
    const bool bInteract = nSlot < 0 && tIntent.nPressedOther & Pad::CommandBit(Pad::kCmdInteract);
    if ((nSlot < 0 && !bInteract) || (nSlot > 8 && !GAME::Game::CheckExpansion()) ||
        Pad::SnapItemAt(aIcons, nIcons, static_cast<float>(Cursor::GetMouseX()), static_cast<float>(Cursor::GetMouseY())) < 0) {
        return false;
    }
    if (!bInteract) {
        UI::SpellSel::HandleSkillSelection(nSlot);
        UI::ui::SetUIFlag(UI_SKILLSELECT, UI_RESET, 0);
    }
    return true;
}

// The leaving game's own failure waits for the title menu.
void ShowFailedSave(uint64_t nNowMs) {
    if (GAME::Game::GetExitFlag2()) {
        return;
    }
    // Home saves twice; the first line stays for 10 s.
    static uint64_t s_nQuietUntilMs;
    const char* szText = Phone::TakeFailedSave();
    if (!szText || nNowMs < s_nQuietUntilMs) {
        return;
    }
    s_nQuietUntilMs = nNowMs + 10000;
    uint16_t awText[128];
    D2Lang::toUnicode(awText, const_cast<char*>(szText), 128);
    UI::Text::PrintGameString(awText, 1);
}

// The character is in the world: what the app's setup wants to know of it and of a mod's tables.
void NoteInWorld() {
    Phone::NoteOpened();
    uint32_t anMapCells[4];
    for (int i = 0; i < 4; i++) {
        anMapCells[i] = static_cast<uint32_t>(UI::Automap::nAutoMapDC6FrameCount[i]);
    }
    const D2DataTableTxtStrc* pTables = D2Common::ITEMS::Items::sgptDataTable;
    Phone::NoteLimits(static_cast<uint32_t>(pTables->nTxtSkillsCount), anMapCells, D2Common::DATATBLS::DataTbls::ExperienceGetMaxLevel(0),
                      static_cast<uint32_t>(pTables->nSkillCountMaxPerClass));
}

}  // namespace

void StartGame() {
    ResetDropped();
    ResetAutoPickup();
    StartPlayersOption();
}

void Frame() {
    StepBackground();
    PadTestCall();

    const Pad::Context eContext = GetContext();
    const uint64_t nNowMs = Pad::NowMs();
    const D2UnitStrc* pPlayer = UNIT::Player::GetPlayerUnitUI();
    const bool bPlaying = pPlayer && GAME::Game::ServerLoadingComplete && !GAME::Game::GetExitFlag3();
    PublishTouch(bPlaying);
    Pad::Intent tIntent;
    if (bPlaying && UI::StashTabs::IsShown()) {
        Pad::UseMenuSecond();
    }
    Pad::ReadIntent(eContext, nNowMs, &tIntent);
    StepLabels(tIntent, bPlaying);

    const Scene tScene = {bPlaying, bPlaying && IsDying(pPlayer), bPlaying ? static_cast<int>(pPlayer->nAct) : -1, eContext, tIntent.eDevice};
    if (!bPlaying || tScene.bPlaying != s_tScene.bPlaying || tScene.bDead != s_tScene.bDead || tScene.nAct != s_tScene.nAct ||
        tScene.eContext != s_tScene.eContext || tScene.eDevice != s_tScene.eDevice) {
        ReleaseActions();
    }
    if (bPlaying && !s_tScene.bPlaying) {
        NoteInWorld();
    }
    if (!bPlaying && s_tScene.bPlaying) {
        // Nothing held or waiting goes on in the front end. ReleasePointer first: it lets go where nothing takes the click, ResetTouch where the finger is.
        Pad::ReleasePointer();
        Pad::ResetTouch();
        Pad::ResetPad();
    }
    if (eContext != s_tScene.eContext) {
        s_bPointerWaits = eContext == Pad::kContextMenu;
    }
    s_tScene = tScene;
    if (bPlaying) {
        ShowFailedSave(nNowMs);
    }
    if (bPlaying) {
        StepDropped();
    }
    StepPlayersOption(bPlaying);
    StepTextEntry(bPlaying);
    StepHints(bPlaying);
    StepTouch(&tIntent, bPlaying, nNowMs);
    if (StepRemapping(tIntent, bPlaying, nNowMs)) {
        WatchAimStick();
        LeavePanels();
        return;
    }
    if (!bPlaying) {
        WatchAimStick();
        LeavePanels();
        return;
    }

    const uint32_t nTick = GAME::Game::GetEntryIndex();
    const bool bNewTick = nTick != s_nTick;
    s_nTick = nTick;
    if (eContext == Pad::kContextGame) {
        LeavePanels();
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
#if D2_WIFI_PLAY
    if (UI::WifiBoxes::StepPad(tIntent, nNowMs)) {
        LeavePanels();
        return;
    }
#endif
    GuardPanels(&tIntent, nNowMs);
    if (AssignSlotByTouch(tIntent) || AssignSlot(tIntent)) {
        tIntent.nPressed = 0;
    }
    StepPanels(tIntent, nNowMs);
}

bool IsOverlayOpen() {
    if (Pad::IsRemapScreenOpen() || Pad::IsControlsScreenOpen()) {
        return true;
    }
#if D2_WIFI_PLAY
    if (UI::WifiBoxes::IsOpen()) {
        return true;
    }
#endif
    static const eD2UIvars kMenus[] = {UI_ESCMENU, UI_CONFIG, UI_SKILLSELECT, UI_CHATBOX, UI_MSGLOG, UI_HELPSCREEN, UI_QUESTSCROLL, UI_NPCMENU, UI_MPTRADE};
    for (const eD2UIvars eFlag : kMenus) {
        if (UI::ui::GetUIFlag(eFlag)) {
            return true;
        }
    }
    return UI::npcmenu::IsAnyNpcDialogOpen() || UI::Text::IsScrollingTextActive() || UI::Dialog::GetDialogCounter() != 0;
}

Pad::Context GetContext() {
    return IsOverlayOpen() || UI::Path::DrawGetTypeOfBorder() != 0 ? Pad::kContextMenu : Pad::kContextGame;
}

bool IsTextEntryActive() {
    return UI::ui::GetUIFlag(UI_CHATBOX) || (UI::Dialog::GetDialogCounter() != 0 && UI::ui::gpDialogDefaultActionCallback);
}

}  // namespace D2Client::Input

#endif  // !defined(_WIN32) && D2_BACKEND_POSIX
