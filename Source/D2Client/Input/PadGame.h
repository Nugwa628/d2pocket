// The game's side of the controller and touch input: what D2Client/Input, Player.cpp and the panels' files share. Ours, not reconstructed.
#pragma once

#include "Source/D2Headers/d2_platform.h"

#if !defined(_WIN32) && D2_BACKEND_POSIX

#include "Source/D2Client/Input/PanelLogic.h"
#include "Source/D2Client/Input/TargetScore.h"
#include "Source/StormMac/Win32Posix/Win32PosixPad.h"

struct D2SkillStrc;
struct D2UnitStrc;

// World x and y are path coordinates (tiles), as sMovePlayerToPosition takes them. A tick is GAME::Game::GetEntryIndex's.

// ---- Player.cpp (W5) ----

namespace D2Client::UNIT::Player {

enum PadPhase {
    PAD_DOWN,
    PAD_HOLD,  // every tick while the button is held
    PAD_UP,    // always sent once after PAD_DOWN, with the same hand; see below
};

// PAD_UP only ends the press: it reads no target, point or run flag, never moves the character (stopping is a PadMove), and is safe without a
// player. It neither checks nor sets the one-click-per-frame guard, so a PAD_DOWN may follow it in the same frame.
// The game keeps one press state for both hands: one press is open at a time across PadSkill (either hand) and PadInteract, and its PAD_UP
// goes out before the next PAD_DOWN.

enum PadMoveResult {
    PAD_MOVE_SENT,
    PAD_MOVE_NO_PATH,  // try another direction
    PAD_MOVE_BUSY,     // the character cannot move now: try again next tick
};

enum PadPressResult {
    PAD_PRESS_NONE,  // nothing was done: this frame's click is used, or there is no player to act. A PAD_DOWN opened no press: send it again
    PAD_PRESS_BUSY,  // the press is open, but the character is busy: send PAD_HOLD
    PAD_PRESS_DONE,  // PAD_UP always; also a PAD_HOLD that dropped the item in the hand, which ends its press
};

// Clears a pending interaction and walks or runs to a world point; bRun counts only with stamina left. No repeat timer in here.
// fMaxTiles: a longer way there is none; 0 takes any. Unless it is PAD_MOVE_SENT, nothing was sent and the character goes on as before.
PadMoveResult PadMove(int nX, int nY, BOOL bRun, float fMaxTiles = 0.0f);
// Uses a hand's selected skill.
// With an item in the hand the left hand uses nothing: a press that began so drops that item after half a second of PAD_HOLD, and a shorter one
// only says at its PAD_UP that it can't. An item that comes to the hand during a press is not dropped by it.
PadPressResult PadSkill(BOOL bLeftHand,
                        PadPhase ePhase,
                        D2UnitStrc* pTarget,  // NULL: at the world point nX,nY
                        int nX, int nY, BOOL bRun,
                        BOOL bStandStill);  // never turns into a walk
// Interacts with pTarget, walking there first when it is far; objects and items act on PAD_DOWN only, NPCs too: after PAD_PRESS_BUSY they
// need a new press. PAD_UP takes NULL.
PadPressResult PadInteract(PadPhase ePhase, D2UnitStrc* pTarget, BOOL bRun);

}  // namespace D2Client::UNIT::Player

namespace D2Client::UI::StashTabs {
struct Target;
}

namespace D2Client::Input {

namespace Pad = ::Win32Posix::Pad;

// ---- units and aim, shared by targeting, actions and assists ----

// A unit kept between frames: a pointer is good for the current frame only.
struct UnitRef {
    int nType = -1;  // eD2UnitType; -1 for none
    int nGUID = -1;
};

// The sticks as values, from an Intent or from a test call. Screen directions, 0,0 at rest.
struct Aim {
    float fMoveX;  // left stick
    float fMoveY;
    float fAimX;   // right stick; its length is the tilt
    float fAimY;
};

inline Aim AimOf(const Pad::Intent& tIntent) {
    return {tIntent.fMoveX, tIntent.fMoveY, tIntent.fAimX, tIntent.fAimY};
}

// What targeting and actions know about a skill.
struct SkillInfo {
    int nSkillId;
    SkillKind eKind;
    uint32_t nTargets;  // TargetFlag mask: what it can be used on
    int nRangeTiles;    // how far to look for a target; 0 when it takes none
    bool bLeftHand;     // cast from the left hand (its left-skill flag, and not from an item's charges)
    bool bInTown;       // allowed in town
    bool bSummons;      // a summon that may be cast in town: it goes to the aim point with the right stick tilted, else to the character
};

// ---- Targeting.cpp (W6) ----

UnitRef RefUnit(const D2UnitStrc* pUnit);  // of NULL: none
// The unit, or NULL when it is gone.
D2UnitStrc* FindUnit(const UnitRef& tRef);
// Reads a skill's record, and the weapon pUnit holds. False (and eKind kSkillNone) without a skill.
bool DescribeSkill(D2UnitStrc* pUnit, D2SkillStrc* pSkill, SkillInfo* pInfo);
// The unit to use a skill on, NULL for none. Select the skill first: HitTestScreen asks the selected ones.
D2UnitStrc* FindSkillTarget(const SkillInfo& tSkill,  // open-ground, self and aura kinds: NULL; kTargetSelf with no ally near: the player
                            const Aim& tAim,
                            const UnitRef& tCurrent);  // the target held so far, kept while it is valid
// What A uses within fTiles, NULL for none: also a body that may be looted and, in town, another player. bItemsFirst: items before anything else.
D2UnitStrc* FindInteractable(const Aim& tAim, bool bItemsFirst, float fTiles);
// Whether a living enemy is on screen within nTiles of the player.
bool IsEnemyWithin(int nTiles);
// The same at any distance, also under a side panel.
bool IsEnemyOnScreen();
// The distance between a unit and the player, tiles.
int TilesToPlayer(D2UnitStrc* pUnit);
// The world direction to aim in: the right stick, else the left, else where the character faces. Never 0,0.
Direction2 AimDirection(const Aim& tAim);
// The world point nTiles that way; with the right stick tilted, 1 to nMaxTiles by its tilt. False without a player.
bool AimPoint(const Aim& tAim, int nTiles, int nMaxTiles, int* pnX, int* pnY);
// Shows a target with the game's own name bar and highlight: every tick with the current one. NULL shows none.
void ShowTarget(D2UnitStrc* pUnit);
// Gives the selection back to the mouse: once on release, and once when the mouse takes over.
void ClearTarget();
// Before a mouse button's or a finger's press reads the selection: a target shown here is no choice of the pointer's, so the game looks under it now.
void SelectForClick(bool bRightHand);

// ---- Input.cpp (W7, then W10, W13) ----

// Once for each game, of any type, before the server hears of it: no monster exists yet.
void StartGame();
// The one call from GameLoopFrame, before everything else in it: every frame, also paused and while loading.
void Frame();
// Game or menu, from the panels, dialogs and flags open now (section 6 of the spec).
Pad::Context GetContext();
// Whether something other than a side panel lies over the world: a menu, a list, a box or a text.
bool IsOverlayOpen();
// Whether an edit box has the keyboard: chat, or a gold amount.
bool IsTextEntryActive();

// ---- Actions.cpp (W7) ----

// One frame of the game context: latches the edges, which come once a frame, and acts once a tick. bNewTick: GetEntryIndex moved.
void StepActions(const Pad::Intent& tIntent, uint32_t nTick, bool bNewTick);
// Instead of StepActions in a frame without it: a stick tilted meanwhile chooses no item before it has rested.
void WatchAimStick();
// Whether holding the interact button now would drop the item in the hand.
bool IsDropOffered();
// Whether the right stick chose pItem on the ground: the interact button takes that one.
bool IsStickPicked(const D2UnitStrc* pItem);
// What the controller's interact button would do now, for its hint; NULL for nothing.
const char* InteractWord();
// The skill that a skill button of the controller uses now, -1 for none.
int PadButtonSkill(Pad::Command eCommand);
// A click on pUnit, NULL for none: when it is the item the character walks to by such a choice, the walk is the click's from here on.
void NoteItemClick(const D2UnitStrc* pUnit);
// Sends PAD_UP for what is held and clears the target and the press buffer: on a context or device change, death and leaving.
void ReleaseActions();

// ---- PanelSnap.cpp (W10) ----

// The menu context's first step in a game: takes out the presses meant for what was there before a panel or box opened, and with a pad puts the
// pointer on the new panel's first item.
void GuardPanels(Pad::Intent* pIntent, uint64_t nNowMs);
// Whenever GuardPanels is not called: the next panel is a new one.
void LeavePanels();
// Another number for each state of what is open: panels, box, text, the Esc menu's page and a panel's page. Without bTabs an open tab does not count.
uint64_t ScreenKey(bool bTabs = true);
// Whether the pointer is on the mercenary's portrait beside an open panel. *pbGives: A gives the mercenary the item in the hand now; without one in the
// hand A and X open the mercenary's inventory.
bool IsOnMercenary(bool* pbGives);
// What kCmdMenuSecond would do now, for the button and its hint: with only the player's inventory open, the mercenary's beside it, and back.
enum MercenaryKey {
    kMercenaryNone,
    kMercenaryOpen,
    kMercenaryClose,
};
MercenaryKey MercenaryKeyOffered();
// The bigger stash: what is under the pointer, and the stack that X and Y take from: that one, or the chosen one on its buttons.
bool StashTargetAtPointer(UI::StashTabs::Target* ptTarget);
bool StashStackAtPointer(uint16_t* pnItem);
// What kCmdMenuSellDrop would do now, for the button and its hint.
SellDrop SellDropOffered();
// One frame of the menu context in a game: picks the open panel's view and runs Pad::StepMenu, or the remapping screen.
void StepPanels(const Pad::Intent& tIntent, uint64_t nNowMs);
// The snap items of the panels open now, at most nMax; how many.
int ListPanelItems(Pad::SnapItem* pItems, int nMax);

// ---- Hints.cpp (W10, W11) ----

// The hints for what is open now, in either context, at most nMax; how many.
int ListGameHints(Pad::Hint* pHints, int nMax);
// Gives them to Pad::SetHints, every frame; none while no game is played.
void StepHints(bool bPlaying);

// ---- Assist.cpp (W14) ----

// The item labels, after every ReadIntent: always shown and flipped by the label button or Alt (AreLabelsAlways), else shown while it is held.
void StepLabels(const Pad::Intent& tIntent, bool bPlaying);
// Settings::bLabelToggle.
bool AreLabelsAlways();
// Whether the labels are on: the game's own flag (UI_HOLDALT), never a copy.
bool AreLabelsShown();

// ---- AutoPickup.cpp ----

// Picks up gold near the player under bAutoGold: once a tick in the game context, never while a skill or interaction is held.
void StepAutoPickup(uint32_t nTick, bool bBusy);
// Forgets what belongs to one game; from StartGame.
void ResetAutoPickup();

// ---- LootFilter.cpp ----

// Whether the loot filter hides pItem, an item on the ground, now: it then has no name and cannot be chosen by A, a tap or a click. Never
// while all labels are shown (Pad::AreAllLabelsShown).
bool IsItemHidden(D2UnitStrc* pItem);
// The player puts an item on the ground: it is never hidden nor picked up by itself until the game ends. Call it before the drop is sent: what is in
// a dropped cube is noted too.
void NoteDropped(D2UnitStrc* pItem);
bool WasDropped(int nItemGUID);
// Every frame of a game, before anything can take the client's items away: learns where the noted ones lie.
void StepDropped();
// From StartGame.
void ResetDropped();

// ---- PlayersOption.cpp ----

// From StartGame, whatever the game's type: Settings::nPlayers for single player, none for any other.
void StartPlayersOption();
// Every frame, also while loading and once after the game: applies a changed Settings::nPlayers, and says whether it can be (Pad::SetPlayersFixed).
void StepPlayersOption(bool bPlaying);

// ---- TouchGame.cpp (W12, W13) ----

// Frame calls these with a pad or without one: the text entry, the touch step and the remapping every frame, in that order.

// Tells the touch controls what is open, in the hand and in the slots. Before ReadIntent, so that no tap acts on what was there a frame ago; also
// while loading.
void PublishTouch(bool bPlaying);
// The touch step, after ReadIntent and the labels and before anything acts on the intent, which it may change. Also while loading (bPlaying false).
void StepTouch(Pad::Intent* pIntent, bool bPlaying, uint64_t nNowMs);
// The remapping screen: opens it (kCmdMenuRemap in the Esc menu, or the gear) and runs it while it is open, also while loading. True while it is
// open: Frame then runs no actions and no panels, and GetContext gives the menu.
bool StepRemapping(const Pad::Intent& tIntent, bool bPlaying, uint64_t nNowMs);
// Android's screen keyboard for the chat line and the gold amounts (IsTextEntryActive): Pad::SetTextEntry, on or off. PadForms does the menus'.
void StepTextEntry(bool bPlaying);
// In the menu context: binds a skill of the open list to an on-screen skill button. nPressedOther is always 0 for touch, so the pad's way
// can't. True when it used this step's press: the panels then don't get it.
bool AssignSlotByTouch(const Pad::Intent& tIntent);
// The congratulations screen after a game, where Frame no longer runs: before each draw, nTurn counting from 0, and once with bOver when its loop
// has ended. A, B, Start, a tap on OK and Android's Back become Escape.
void StepCongratz(uint32_t nTurn, bool bOver);

// ---- PadTestCall.cpp (W5, W6) ----

// Calls the pad entry and targeting in a running game before the rest exists. Does nothing unless D2_PAD_TEST is set.
void PadTestCall();

}  // namespace D2Client::Input

// ---- declared for W4, which defines them beside the click code they answer for; do not call them before W4 is in ----

// Each accessor writes at most nMax items, as the click code tests them, and returns how many: 0 when its panel is not open.

namespace D2Client::UI::Inv {
// The equipment slots of the open inventory (bMercenary: of the mercenary's); kSnapBody.
int PadListBodySlots(::Win32Posix::Pad::SnapItem* pItems, int nMax, BOOL bMercenary);
// Whether a click with pItem in the hand uses it up in a free socket of pInto.
BOOL PadGoesIntoSocket(D2UnitStrc* pItem, D2UnitStrc* pInto);
// The tabs of the open shop that have goods (kSnapTab), then its buttons (kSnapButton).
int PadListShop(::Win32Posix::Pad::SnapItem* pItems, int nMax);
// The open tab's nId, -1 while no shop is open.
int PadGetShopTab();
// Whether only the inventory's own mode is on, or a vendor's buying and selling without gambling: no cursor that sells or repairs, no transaction.
BOOL PadIsInventoryMode();
BOOL PadIsTradeMode();
// Whether the vendor of the open shop buys pItem.
BOOL PadCanSell(D2UnitStrc* pItem);
// Sells pItem, in the hand or in the inventory, as a click on the goods or Ctrl and a click does. FALSE when it was refused and stays.
BOOL PadSellItem(D2UnitStrc* pItem);
// Lifts pItem from the inventory as a click does. FALSE when it stays.
BOOL PadLiftItem(D2UnitStrc* pItem);
// Drops pItem from the hand to the ground, as a click on the world does.
void PadDropItem(D2UnitStrc* pItem);
}  // namespace D2Client::UI::Inv

namespace D2Client::UI::Hireables {
// The mercenary's portrait; FALSE while it is not on the screen.
BOOL PadGetMercenaryIcon(::Win32Posix::Pad::PadRect* pRect);
// Whether there is a living one here, whose inventory can be opened.
BOOL PadHasMercenary();
// True once after a finger without an item was put on the portrait and lifted.
bool TakeFingerTap();
}  // namespace D2Client::UI::Hireables

namespace D2Client::UI::MiniPanel {
// The mini panel's buttons (kSnapButton, nId: what sHandleButtonClick calls it).
int PadListMiniPanel(::Win32Posix::Pad::SnapItem* pItems, int nMax);
}  // namespace D2Client::UI::MiniPanel

namespace D2Client::UI::Panel {
// The belt boxes shown now, the upper rows only while the belt is open; kSnapBelt.
int PadListBeltBoxes(::Win32Posix::Pad::SnapItem* pItems, int nMax);
// Drinks from belt column nColumn (0 to 3) as CmdUseBeltSlot does, or gives it to the mercenary, without reading the keyboard.
void PadUseBelt(int nColumn, BOOL bToMercenary);
}  // namespace D2Client::UI::Panel

namespace D2Client::UI::SpellSel {
// The skills of the open tab of the skill tree (kSnapSkill), then its tabs (kSnapTab).
int PadListSkillTree(::Win32Posix::Pad::SnapItem* pItems, int nMax);
// The open tab's nId, -1 while the tree is closed.
int PadGetSkillTreeTab();
// The icons of the open skill list; kSnapSkill. HandleSkillSelection binds the one under the pointer.
int PadListSkillList(::Win32Posix::Pad::SnapItem* pItems, int nMax);

// A skill hotkey slot, as F1 to F8 use it.
struct PadSkillSlot {
    int nSkillId;     // -1 for an empty slot
    int nOwnerGUID;   // the item whose charges it uses, -1 for the character's own skill
    BOOL bLeftHand;   // the hand it was assigned to; the pad chooses its own (SkillInfo::bLeftHand)
};
// Slot nSlot, 0 to 15. FALSE when it is empty or cannot be used now (sIsSkillSlotValid); *pSlot is filled either way.
BOOL PadGetSkillSlot(int nSlot, PadSkillSlot* pSlot);
}  // namespace D2Client::UI::SpellSel

namespace D2Client::UI::Waypoint {
// The waypoints that can be used on the open act's page (kSnapRow), the act tabs (kSnapTab) and the close button (kSnapButton, nId 0).
int PadListWaypoints(::Win32Posix::Pad::SnapItem* pItems, int nMax);
// The open act tab's nId, -1 while the panel is closed.
int PadGetWaypointTab();
}  // namespace D2Client::UI::Waypoint

namespace D2Client::UI::EscMenu {
// The rows of the open page of the Esc menu that can be chosen; kSnapRow, nId its index. None before the page's first draw.
int PadListEscMenu(::Win32Posix::Pad::SnapItem* pItems, int nMax);
// The chosen row's index, -1 while the Esc menu is closed, and which page is open.
int PadGetEscMenuItem(const void** ppPage);
}  // namespace D2Client::UI::EscMenu

#endif  // !defined(_WIN32) && D2_BACKEND_POSIX
