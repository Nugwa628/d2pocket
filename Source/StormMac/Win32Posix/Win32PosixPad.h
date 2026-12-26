// Win32Posix: controller and touch input - the declarations the pad, touch, overlay and game units share. No SDL and no game types.
#pragma once

#if !defined(_WIN32) && D2_BACKEND_POSIX

#include <stdint.h>

#include "Source/D2Client/Input/LootRules.h"

namespace Win32Posix::Pad {

// Every function runs on the main thread; strings returned are static, and arrays passed in stay the caller's.

// ---- buttons ----

// A button's bit in a mask is 1 << its value. Stick directions count as buttons, so they can be bound.
enum PadButton : uint8_t {
    kPadA,  // by place: the bottom face button, whatever its label
    kPadB,  // right
    kPadX,  // left
    kPadY,  // top
    kPadLB,
    kPadRB,
    kPadLT,  // the trigger past Settings::fTriggerPoint
    kPadRT,
    kPadView,
    kPadMenu,
    kPadL3,
    kPadR3,
    kPadUp,
    kPadDown,
    kPadLeft,
    kPadRight,
    kPadPaddle1,  // upper right
    kPadPaddle2,  // upper left
    kPadPaddle3,  // lower right
    kPadPaddle4,  // lower left
    kPadLeftStickUp,  // the pad's left stick, also under bSwapSticks; down when the tilt is as long as fStickPress, towards its stronger axis
    kPadLeftStickDown,
    kPadLeftStickLeft,
    kPadLeftStickRight,
    kPadRightStickUp,
    kPadRightStickDown,
    kPadRightStickLeft,
    kPadRightStickRight,
    kPadButtonCount,
    kPadNone = 0xFF,
};

constexpr uint32_t ButtonBit(PadButton eButton) {
    return eButton < kPadButtonCount ? 1u << eButton : 0u;
}

enum PadAxis : uint8_t {
    kAxisLeftX,
    kAxisLeftY,
    kAxisRightX,
    kAxisRightY,
    kAxisLeftTrigger,
    kAxisRightTrigger,
    kPadAxisCount,
};

// The active pad as SDL reports it, before dead zones.
struct PadRaw {
    bool bConnected;
    uint32_t nButtons;            // ButtonBit mask, without the triggers and the stick directions
    float afAxes[kPadAxisCount];  // sticks -1 to 1, right and down positive; triggers 0 to 1
};

// The same pad after NormalizePad. Left and right are the pad's own: bSwapSticks has no effect here, so labels and bindings stay right.
struct PadState {
    bool bConnected;
    uint32_t nButtons;  // ButtonBit mask, with the triggers and the stick directions
    float fLeftX;       // radial dead zone taken off and rescaled: 0 at its edge, length 1 at full travel
    float fLeftY;
    float fRightX;
    float fRightY;
    float fLeftTrigger;  // 0 to 1
    float fRightTrigger;
};

// ---- commands and bindings ----

enum Context : uint8_t {
    kContextGame,  // the world: walking and casting
    kContextMenu,  // the front end, or a panel, dialog or menu in a game
    kContextCount,
};

// What a button asks for. A command belongs to one context (ContextOf) and only fires in it.
enum Command : uint8_t {
    kCmdInteract,  // interact with what is in reach; by touch else skill 1
    kCmdSkill1,    // kCmdSkill1 + n casts hotkey slot n of the game's 16
    kCmdSkill2,    // on the controller slot 1's skill, else the left hand's, while its own slot is empty
    kCmdSkill3,
    kCmdSkill4,
    kCmdSkill5,
    kCmdSkill6,
    kCmdSkill7,
    kCmdSkill8,
    kCmdSkill9,
    kCmdSkill10,
    kCmdSkill11,
    kCmdSkill12,
    kCmdSkill13,
    kCmdSkill14,
    kCmdSkill15,
    kCmdSkill16,
    kCmdSecondBar,   // held: kLayerSecond (LT)
    kCmdItemLabels,  // held: kLayerLabels, and the item labels (LB)
    kCmdToggleRun,
    kCmdBelt1,  // kCmdBelt1 + n drinks from belt column n
    kCmdBelt2,
    kCmdBelt3,
    kCmdBelt4,
    kCmdMercBelt1,  // the same for the mercenary
    kCmdMercBelt2,
    kCmdMercBelt3,
    kCmdMercBelt4,
    kCmdSwapWeapons,
    kCmdMap,
    kCmdEscape,  // close the panels, else open the Esc menu
    kCmdInventory,
    kCmdCharacter,
    kCmdSkillTree,
    kCmdQuests,
    kCmdSkillList,
    kCmdMenuSelect,  // left click, held as long as the button is
    kCmdMenuUse,     // right click
    kCmdMenuBack,    // Escape
    kCmdMenuClose,   // Escape too, on the Menu button that opened the menu
    kCmdMenuPrevTab,
    kCmdMenuNextTab,
    kCmdMenuShift,  // Shift while held
    kCmdMenuUp,     // the four directions repeat while held
    kCmdMenuDown,
    kCmdMenuLeft,
    kCmdMenuRight,
    kCmdMenuRemap,  // the Controls screen, from the Esc menu only, and from there the remapping screen
    kCmdMenuSellDrop,  // sells the item under the pointer or in the hand while a vendor trades, else drops it
    kCmdMenuSecond,    // held: LB, RB, X and Y have their second meaning in the bigger stash (LT)
    kCommandCount,
    kFirstMenuCommand = kCmdMenuSelect,
    kNoCommand = 0xFF,
};

constexpr int kSkillSlots = 16;
constexpr int kBeltColumns = 4;

constexpr Context ContextOf(Command eCommand) {
    return eCommand < kFirstMenuCommand ? kContextGame : kContextMenu;
}

constexpr uint64_t CommandBit(Command eCommand) {
    return eCommand < kCommandCount ? 1ull << eCommand : 0ull;
}

// The layer a button is pressed on; kLayerSecond wins when both are held. Menus have only the base layer.
enum Layer : uint8_t {
    kLayerBase,
    kLayerSecond,  // while kCmdSecondBar is held
    kLayerLabels,  // while kCmdItemLabels is held
    kLayerCount,
};

// A button on a layer. One with nothing bound on the held layer acts as on the base layer.
struct Binding {
    PadButton eButton = kPadNone;  // kPadNone: not bound
    Layer eLayer = kLayerBase;
};

constexpr bool SameBinding(Binding tA, Binding tB) {
    return tA.eButton == tB.eButton && tA.eLayer == tB.eLayer;
}

constexpr int kBindingsPerCommand = 2;

// ---- settings (PadSettings.cpp; no SDL there, the server build compiles it) ----

constexpr uint32_t kMaxPlayersOption = 8;

// Win32Posix.ini: [Pad], [PadGame] and [PadMenu] (the bindings by context), [Touch], [Items], [LootFilter] and [Players].
struct Settings {
    float fLeftDeadZone = 0.2f;  // of the stick's travel, 0 to 0.9
    float fRightDeadZone = 0.2f;
    float fTriggerPoint = 0.5f;  // how far a trigger is pulled to count as a button
    float fStickPress = 0.5f;    // how far a stick is tilted to count as a button
    uint32_t nRepeatDelayMs = 400;
    uint32_t nRepeatIntervalMs = 120;
    float fPointerSpeed = 1.0f;  // a factor on the menu pointer's speed
    bool bSwapSticks = false;    // the right stick walks and moves the menu pointer, the left aims; bindings are not swapped
    bool bLabelToggle = true;    // the labels are shown until kCmdItemLabels flips them; false: only while it is held
    bool bLabelsShown = true;    // what the last flip left
    bool bAutoGold = true;
    bool bHints = true;  // the button hints (SetHints) while the pad is in use
    bool bShowControls = true;  // the Controls screen opens by itself once for the pad and once for touch
    bool bControlsSeenPad = false;  // it has
    bool bControlsSeenTouch = false;
    bool bTouchControls = true;  // false: no touch controls, the first finger is the mouse
    float fTouchScale = 1.0f;    // a factor on the controls' size
    float fTouchOpacity = 0.6f;  // 0.2 to 1: never out of sight
    D2Client::Input::LootFilter eLootFilter = D2Client::Input::kFilterOff;
    D2Client::Input::LootList tOwnLoot = D2Client::Input::kHideJunkList;  // "My own": only its rows change it, never another filter
    bool bRefillScrolls = false;
    bool bRefillAmmo = false;  // arrows, bolts, throwing weapons and keys
    bool bRefillPotions = false;
    bool bStickPicks = true;  // the right stick chooses an item on the ground while no enemy is on screen
    uint32_t nPlayers = 1;  // 1 to kMaxPlayersOption, of the running game: Diablo II and each mod have their own
    Binding aaBindings[kCommandCount][kBindingsPerCommand];
};

// The settings in use, read from the ini (POSIX_SettingsFile), upgraded first, on the first call. The reference stays valid and follows SaveSettings.
const Settings& GetSettings();
// Makes tSettings the ones in use and writes the ini; false when it could not be written (they are in use anyway).
bool SaveSettings(const Settings& tSettings);
// The defaults, bindings included.
void DefaultSettings(Settings* pSettings);
// Gives an ini from before the Version key the new LabelToggle and AutoGold, once; every other key stays. False when it could not be written.
bool UpgradeSettingsFile(const char* szIniFile);
// Reads szIniFile over the defaults; the count of unknown values, each logged with its key and left at its default.
// szModId: whose nPlayers, "" for Diablo II, NULL for the running game's; of what is no mod's id none is read or written.
int ReadSettingsFile(const char* szIniFile, Settings* pSettings, const char* szModId = nullptr);
// Writes szIniFile (a Windows path, as POSIX_SettingsFile gives); false on failure. Other sections, and the other games' nPlayers, are kept.
bool WriteSettingsFile(const char* szIniFile, const Settings& tSettings, const char* szModId = nullptr);
// Binds nSlot (0 or 1) of eCommand, and takes tBinding from any other command of the same context.
void SetBinding(Settings* pSettings, Command eCommand, int nSlot, Binding tBinding);
// The command tBinding is bound to in eContext, exact layer only, or kNoCommand.
Command FindBinding(const Settings& tSettings, Context eContext, Binding tBinding);
// The first command that the menus, or the way to the remapping screen, cannot do without and that a pad could give with tOld but not
// with tNew; kCmdMenuUp for both Up and Down. kNoCommand when there is none. ReadSettingsFile gives such a command its default back.
Command FindLostCommand(const Settings& tOld, const Settings& tNew);
// A command's ini key ("Skill1"), and its English name for the remapping screen ("Skill 1").
const char* CommandKey(Command eCommand);
const char* CommandTitle(Command eCommand);
// A button's ini name ("A", "LeftStickUp"); the letter to draw comes from GetButtonLabel.
const char* ButtonName(PadButton eButton);

// ---- what the game tells the screens (PadSettings.cpp) ----

enum LabelsState : uint8_t {
    kLabelsFiltered,  // the state at the start: the names the loot filter shows; all of them with the filter off
    kLabelsAll,       // everything for a moment: hidden items are shown and can be picked up
    kLabelsOff,
};
// StepLabels sets it; the loot filter, the touch button and the hints read it.
void SetLabelsState(LabelsState eState);
LabelsState GetLabelsState();
inline bool AreAllLabelsShown() {
    return GetLabelsState() == kLabelsAll;
}
// Whether Settings::nPlayers has no effect now, as in a game that is not single player: its row is grey. StepPlayersOption sets it.
void SetPlayersFixed(bool bFixed);
bool ArePlayersFixed();

// ---- what a source asks for ----

enum InputDevice : uint8_t {
    kDeviceMouse,  // mouse and keyboard: the state at the start
    kDevicePad,
    kDeviceTouch,
};

// One step of one source, or of the active one (ReadIntent). A zeroed Intent is "at rest". Handle nReleased before nPressed: in a step
// where the device changes they come from different devices, and a command can be in both.
struct Intent {
    InputDevice eDevice;
    Context eContext;    // the one it was made for
    float fMoveX;        // screen direction (right and down positive, length 0 to 1): walking, or the pointer's speed in menus
    float fMoveY;
    float fAimX;         // screen direction: the right stick, or a finger slid off a skill button; 0,0 at rest
    float fAimY;
    uint64_t nDown;      // CommandBit masks: held now
    uint64_t nPressed;   // went down in this step; for the menu directions, their repeats too
    uint64_t nReleased;  // went up in this step, or was taken away by a context change, a reset or a disconnect
    uint64_t nCancelled;  // the part of nReleased that was taken away, not let go: 0 when nReleased is. To end a press or a walk both are the
                          // same; a toggle that acts on the release ignores a cancelled one
    uint64_t nPressedOther;  // commands of the other context whose button went down, by that context's own layers: the skill list assigns by these
    uint64_t nSecondDown;    // CommandBit masks: held on the menu's second layer (kCmdMenuSecond)
    uint64_t nSecondPressed;
    uint64_t nSecondReleased;
};

constexpr bool IsDown(const Intent& tIntent, Command eCommand) {
    return (tIntent.nDown & CommandBit(eCommand)) != 0;
}
constexpr bool IsPressed(const Intent& tIntent, Command eCommand) {
    return (tIntent.nPressed & CommandBit(eCommand)) != 0;
}
constexpr bool IsReleased(const Intent& tIntent, Command eCommand) {
    return (tIntent.nReleased & CommandBit(eCommand)) != 0;
}
constexpr bool IsSecondDown(const Intent& tIntent, Command eCommand) {
    return (tIntent.nSecondDown & CommandBit(eCommand)) != 0;
}
constexpr bool IsSecondPressed(const Intent& tIntent, Command eCommand) {
    return (tIntent.nSecondPressed & CommandBit(eCommand)) != 0;
}
constexpr bool IsSecondReleased(const Intent& tIntent, Command eCommand) {
    return (tIntent.nSecondReleased & CommandBit(eCommand)) != 0;
}

// ---- pad logic (PadLogic.cpp: pure, the time comes in as an argument) ----

// The held commands, repeat timers and context of one pad; defined in PadLogic.cpp.
struct PadLogic;

PadLogic* CreatePadLogic();  // at rest; never NULL
void DestroyPadLogic(PadLogic* pLogic);
// Dead zones, and the trigger and stick directions as buttons. Sticks are not swapped here. NaN and a disconnected pad give rest.
// nWas: what was down before. Such a stick or trigger lets go below 0.8 of its press point (never at rest) and resists a small turn.
void NormalizePad(const PadRaw& tRaw, const Settings& tSettings, PadState* pState, uint32_t nWas = 0);
// One step. A button down when the context changes must be released first; a command stays down until its button is up, whatever the layer.
// bSwapSticks takes effect here, on fMove and fAim only. bMenuSecond: whether the held kCmdMenuSecond gives buttons pressed now their second
// meaning; without it they keep the first.
void StepPadLogic(PadLogic* pLogic, const PadState& tState, const Settings& tSettings, Context eContext, uint64_t nNowMs,
                  Intent* pIntent, bool bMenuSecond = false);
// Lets go of everything: the next step reports it in nReleased, and buttons still down must be released first.
void ResetPadLogic(PadLogic* pLogic);

enum CaptureResult : uint8_t {
    kCaptureOff,      // none is running
    kCaptureWaiting,  // nothing chosen yet
    kCaptureDone,     // *pBinding holds the choice; the capture is over
    kCaptureCancelled,  // the pad left; the capture is over
};

// A capture's memory: zero it to start one.
struct CaptureState {
    bool bArmed;     // every button has been up once
    uint32_t nHeld;  // ButtonBit mask of the layer buttons held
};

// Takes the next button pressed. A layer button (by tSettings) counts on its release, or as the layer of the one pressed with it.
CaptureResult StepCapture(CaptureState* pCapture, const PadState& tState, const Settings& tSettings, Context eContext,
                          Binding* pBinding);

// ---- devices (UserGamepad.cpp) ----

// SDL's millisecond clock: the nNowMs of every call here. Pure code never reads it.
uint64_t NowMs();
// The device last used; the mouse again when the active pad leaves. Only real use changes it: input this layer makes itself does not
// (SendSyntheticEvent, UserInternal.h).
InputDevice ActiveDevice();
// Real use of a device: called by the event switch for mouse, keys and fingers, by UserGamepad.cpp for a button or a tilted stick.
// Another device's use is ignored while a pad button is down, a stick is tilted or a finger is on a touch control, so mouse jitter does
// not stop a character. The mouse, the keyboard and a tap work in the game all the same.
void NoteDeviceUse(InputDevice eDevice);
// The context of the last ReadIntent; kContextMenu before the first.
Context CurrentContext();
bool IsPadConnected();  // any pad, used or not
// The active pad: the first one used, until it leaves. All zero without one.
void GetPadRaw(PadRaw* pRaw);
// Where its aiming stick was last reported, also after a ResetPad, which GetPadRaw reads as rest. False without an active pad.
bool GetAimStick(float* pfX, float* pfY);
// One step of the pad alone, for ReadIntent and nobody else: a second call would take the edges. Without a pad, or during a capture, it
// gives rest (and first the releases).
void ReadPadIntent(Context eContext, uint64_t nNowMs, Intent* pIntent);
// One step of pad and touch, once a frame from Input::Frame or PadForms::Frame: the active device's intent. False when all at rest.
// A step where the device changes gives the old one's releases together with the new one's first press; eDevice is the new one. When the
// context or the device changed since the last call, it calls ReleasePointer first, before ReadTouchIntent.
bool ReadIntent(Context eContext, uint64_t nNowMs, Intent* pIntent);
// bMenuSecond of the next ReadIntent only.
void UseMenuSecond();
// Lets go of everything the pad holds: called on focus loss, and by whoever opens a modal screen.
void ResetPad();

// Raw capture for remapping: between Start and a result other than waiting the pad gives no commands.
void StartCapture(Context eContext);
CaptureResult PollCapture(Binding* pBinding);  // once a frame
void CancelCapture();

enum LabelShape : uint8_t {
    kLabelNone,     // kPadNone
    kLabelCircle,   // a face button: szText in a circle
    kLabelBar,      // a shoulder, trigger, View, Menu or paddle: szText in a rounded bar
    kLabelCross,    // a D-pad cross with eDirection marked
    kLabelStick,    // a stick ring with szText in it, and eDirection marked for a stick direction
    kLabelPsCross,  // a face button's symbol in a circle
    kLabelPsCircle,
    kLabelPsSquare,
    kLabelPsTriangle,
};

enum Direction : uint8_t {
    kDirNone,
    kDirUp,
    kDirDown,
    kDirLeft,
    kDirRight,
};

// How to draw a button of the active pad (SDL_GetGamepadButtonLabel); an Xbox pad's without one.
struct ButtonLabel {
    LabelShape eShape;
    Direction eDirection;
    char szText[8];  // UTF-8
};
void GetButtonLabel(PadButton eButton, ButtonLabel* pLabel);

// ---- snapping (SnapLogic.cpp: pure) ----

// In game pixels unless said otherwise: the main window's client pixels, which the game draws in and its mouse code compares with.
struct PadRect {
    int nLeft;
    int nTop;
    int nRight;  // one past the last pixel
    int nBottom;
};

// What a snap item is; SnapItem::nId's meaning follows from it.
enum SnapGroup : uint8_t {
    kSnapOther,      // nId: the panel's own
    kSnapGrid,       // a cell of an item grid; nId: row * columns + column
    kSnapBody,       // an equipment slot; nId: the eD2BodyLoc
    kSnapBelt,       // a belt box; nId: 0 to 15, 0 to 3 the lowest row
    kSnapSkill,      // a skill of the tree or the skill list; nId: the skill id
    kSnapTab,        // a tab; nId: 0 from the left
    kSnapRow,        // a row of a list; nId: 0 from the top
    kSnapButton,     // a button; nId: the panel's own
};

// A place the pointer can jump to. Lists are made anew each frame from the panel's own layout variables.
struct SnapItem {
    PadRect rc;  // game pixels: the area its click code accepts
    SnapGroup eGroup;
    int nId;
};

constexpr int kMaxSnapItems = 512;

// The item to jump to from fX,fY (game pixels) in eDirection, as an index; -1 when there is none that way.
int FindSnap(const SnapItem* pItems, int nItems, float fX, float fY, Direction eDirection);
// The item under fX,fY; -1 for none. The first in the list wins where two overlap.
int SnapItemAt(const SnapItem* pItems, int nItems, float fX, float fY);
// The item under fX,fY, else the one nearest to it; -1 without valid items.
int NearestSnap(const SnapItem* pItems, int nItems, float fX, float fY);
// The tab before (nStep -1) or after (1) nCurrent (a kSnapTab nId) in the list, wrapping, as an index; -1 without tabs.
int FindTab(const SnapItem* pItems, int nItems, int nCurrent, int nStep);

// ---- the pointer (PadPointer.cpp) ----

enum PointerButton : uint8_t {
    kPointerLeft,
    kPointerRight,
};

// Set in wParam of every button release our own code posts; real mouse releases never have it. No MK_ flag uses the bit.
constexpr uint32_t kOwnReleaseFlag = 0x40000000;
// Set as well when the release takes a press away, as when a panel opens under it: the game forgets the press and does nothing for it.
constexpr uint32_t kOwnCancelFlag = 0x20000000;

// The keys menus are driven with.
enum PadKey : uint8_t {
    kKeyEscape,
    kKeyEnter,
    kKeyUp,
    kKeyDown,
    kKeyLeft,
    kKeyRight,
    kKeyTab,
    kKeyShift,
    kKeyBackspace,
    kPadKeyCount,
};

// Everything below makes synthetic input: it reaches the game as window messages, and ActiveDevice does not change.

// The size of the game's picture in game pixels; false without a main window.
bool GetGameSize(int* pnWidth, int* pnHeight);
// The pointer in game pixels, fractions kept here: GetCursorPos can be a frame behind on desktop, where a warp comes back late.
void GetPointer(float* pfX, float* pfY);
// Puts the pointer there, held inside the picture, with SetCursorPos: hover follows by itself. Does nothing but keep the fraction when the
// cursor (GetCursorPos) is on that whole pixel already: SetCursorPos posts a message each time, and the menus draw only without one.
void SetPointer(float fX, float fY);
// Moves the pointer by a stick's screen direction for the time since the last call; 0,0 stops the clock.
void StepPointer(float fX, float fY, uint64_t nNowMs);
// Presses or releases a mouse button at the pointer. Pressing one that is down, or releasing one that is not down from here, does nothing.
void SetPointerButton(PointerButton eButton, bool bDown);
// Goes to a point in game pixels and presses and releases the button there.
void ClickAt(PointerButton eButton, float fX, float fY);
// Presses or releases a key; TapKey does both.
void SetKey(PadKey eKey, bool bDown);
void TapKey(PadKey eKey);
// Releases every button and key still held from here; none held, nothing sent. ReadIntent calls it on a context or device change, the event
// switch on focus loss.
void ReleasePointer();

enum DpadMode : uint8_t {
    kDpadSnap,    // jump between pItems
    kDpadArrows,  // tap the arrow keys: menus that already have them
    kDpadNone,    // the caller handles the directions
};

// A menu as the pad sees it this frame.
struct MenuView {
    const char* szName;  // for the log line when kDpadSnap has no items; the D-pad then moves the pointer in steps
    DpadMode eDpad;
    bool bSelectIsEnter;  // kCmdMenuSelect taps Enter instead of clicking
    const SnapItem* pItems;  // read during the call only
    int nItems;
    int nCurrentTab;  // the open tab's nId for kCmdMenuPrevTab and kCmdMenuNextTab, -1 when the caller handles them
};

// One frame of a menu, for PadForms and PanelSnap: pointer, D-pad and every menu command but kCmdMenuRemap, which the caller handles.
void StepMenu(const Intent& tIntent, const MenuView& tView, uint64_t nNowMs);

// ---- touch logic (TouchLogic.cpp: pure) ----

// Touch and overlay work in window pixels: the drawable's, picture and black bars, as Win32Posix_GetViewport has them.

enum FingerPhase : uint8_t {
    kFingerDown,
    kFingerMove,
    kFingerUp,
    kFingerCancel,  // lifts without a click
};

struct FingerEvent {
    uint64_t nFinger;  // SDL's finger id: the same from down to up
    FingerPhase ePhase;
    float fX;  // window pixels
    float fY;
    uint64_t nTimeMs;
};

enum TouchShape : uint8_t {
    kTouchCircle,
    kTouchBar,
    kTouchStick,  // a ring with a knob
    kTouchGear,   // opens the Controls screen
    kTouchSlot,   // a skill slot above the open skill list; eCommand kCmdSkill1 + n, which it never gives as a command
};

// A control on the screen, as TouchLogic lays it out and Overlay draws it.
struct TouchControl {
    int nId;            // the same for a control as long as the layout lives
    TouchShape eShape;
    Command eCommand;   // what it does; kNoCommand for the stick
    float fX;           // its centre, window pixels
    float fY;
    float fHalfWidth;   // the radius of a circle or stick
    float fHalfHeight;
    char szLabel[8];    // UTF-8
    bool bPressed;      // a finger is on it, or it is latched
    bool bFinger;       // a finger is on it: only that keeps the other devices out
    float fKnobX;       // the stick's knob from the centre, -1 to 1
    float fKnobY;
    bool bMain;         // the large button, whatever it does now: with the second bar on it is a skill
};

constexpr int kMaxTouchControls = 32;
constexpr float kStickZoneMaxXFrac = 0.40f;  // of the window: a thumb left of this and below the next is the stick
constexpr float kStickZoneMinYFrac = 0.40f;
constexpr int kTouchSlots = 12;  // the skills on the screen's buttons: 1 to 6, and 7 to 12 on the second bar

// What the layout is made for; the same input gives the same layout.
struct TouchLayout {
    int nWindowWidth;  // window pixels
    int nWindowHeight;
    PadRect rcSafe;     // what the display cutout leaves, window pixels
    PadRect rcPicture;  // where the game's picture is, window pixels
    float fPixelsPerMm;
    float fScale;    // Settings::fTouchScale
    bool bControls;  // false: no controls, so every finger is free for the pointer (a pad is connected, or they are switched off)
    // Without bControls: still Esc and the gear in menus, the way back to the setting. Whoever calls SetTouchLayout for the real fingers sets
    // it (ReadTouchIntent), while Settings::bTouchControls is off and touch is the active device; GetTouchLayout leaves it false.
    bool bMenuKeys;
    bool bGear;   // menus: the gear is there, as in the Esc menu
    bool bSlots;  // menus, with bControls: the skill slots are there, as while the skill list is open
    bool bNewStats;   // game, with bControls: a button for the character sheet, as points wait to be spent
    bool bNewSkills;  // the same for the skill tree. Neither moves another control
    int nGameHeight;  // the game's own height, game pixels: the slots stay above its skill list. 0 is taken as 600
    bool bMove;    // menus: the Move button of the bigger stash is there, above Shift: a kTouchBar with kNoCommand (package 8)
    bool bMoveOn;  // it is on, drawn as Shift is when it is latched
};

// What the first finger off the controls does as the mouse, in this step. One that comes down outside rcPicture is ignored until it lifts.
struct TouchPointer {
    bool bActive;   // fX,fY is where it is, or was when it lifted
    float fX;       // window pixels
    float fY;
    bool bPressed;   // game: press the left button now
    bool bReleased;  // release it now: the finger lifted, was taken away, or the context changed under it (it is then ignored until it lifts)
    bool bClick;       // menu: a tap, on its release
    bool bRightClick;  // menu: held 0.4 s
    uint64_t nDownMs;  // with bPressed, bClick and bRightClick: when the finger they belong to came down
};

// The fingers, latches and layout of one screen; defined in TouchLogic.cpp.
struct TouchLogic;

TouchLogic* CreateTouchLogic();  // no fingers, no layout; never NULL
void DestroyTouchLogic(TouchLogic* pLogic);
// Lays the controls out; cheap when nothing changed. Fingers on controls stay with them; when bControls goes false they are lifted.
void SetTouchLayout(TouchLogic* pLogic, const TouchLayout& tLayout);
// A finger's event, in the order they come. True when a control owns the finger.
bool FeedFinger(TouchLogic* pLogic, const FingerEvent& tEvent);
// Whether a finger that is down is on a control, the stick or the pointer. One that is ignored until it lifts is not.
bool IsFingerTaken(const TouchLogic* pLogic, uint64_t nFinger);
// One step: what the controls ask for (eDevice kDeviceTouch) and what the pointer finger does. Contexts change as in StepPadLogic.
void StepTouchLogic(TouchLogic* pLogic, Context eContext, uint64_t nNowMs, Intent* pIntent, TouchPointer* pPointer);
// Lifts every finger and clears the latches; the next step reports the releases.
void ResetTouchLogic(TouchLogic* pLogic);
// Copies the controls of the last step's context, at most nMax; how many. The stick is there only while a thumb is on it.
int ListTouchControls(const TouchLogic* pLogic, TouchControl* pControls, int nMax);
// The slot the next skill tapped goes to: a tap on a slot arms it, one more disarms it. -1 for none, and always without bSlots.
void ArmTouchSlot(TouchLogic* pLogic, int nSlot);
int ArmedTouchSlot(const TouchLogic* pLogic);
// True once after a tap on the Move button; clears the flag.
bool TakeTouchMove(TouchLogic* pLogic);
// Nearest rectangle reaching fX,fY within fSlop; -1 for none. A point inside any rectangle wins at distance 0.
int PickTouchTarget(const PadRect* pTargets, int nTargets, float fX, float fY, float fSlop);

// ---- touch (TouchControls.cpp) ----

// One step of the touch controls, called by every ReadIntent, also while the pad is active: taps still work then. Pointer fingers are
// turned into synthetic mouse input in here.
void ReadTouchIntent(Context eContext, uint64_t nNowMs, Intent* pIntent);
// The controls to draw now, for Overlay: none while a pad is connected or they are switched off, none after the mouse was used until the
// next finger, and none on a desktop before the first. Fingers get none of them then either. A forced view does not change it: Overlay lays
// that one out with a TouchLogic of its own.
int GetTouchControls(TouchControl* pControls, int nMax);
// Whether a control for eCommand is on the screen now: the game then hides its own small button for the same, or one that lies under it.
inline bool IsTouchCommandShown(Command eCommand) {
    TouchControl aControls[kMaxTouchControls];
    const int nControls = GetTouchControls(aControls, kMaxTouchControls);
    for (int i = 0; i < nControls; i++) {
        if (aControls[i].eCommand == eCommand) {
            return true;
        }
    }
    return false;
}
// Whether the large button is on the screen now: the game then hides what lies under it.
inline bool IsTouchMainShown() {
    TouchControl aControls[kMaxTouchControls];
    const int nControls = GetTouchControls(aControls, kMaxTouchControls);
    for (int i = 0; i < nControls; i++) {
        if (aControls[i].bMain) {
            return true;
        }
    }
    return false;
}
// Whether the touch controls are the player's: not before the first finger on a desktop, nor after the mouse was used until the next finger.
bool IsTouchInUse();
// Whether a finger off the controls is the mouse now: the game's own selection and clicks then apply, as with a mouse.
bool IsTouchPointerDown();
// A real mouse moved, clicked or turned its wheel: the controls go. A key is no reason, as Android's screen keyboard sends keys too. Called
// after NoteDeviceUse.
void NoteMouseUse();
// Lifts every finger: called on focus loss.
void ResetTouch();

// What the game shows that the controls follow.
struct TouchView {
    bool bEscMenu;
    bool bSkillList;
    bool bNewStats;   // the game would show its own button for them
    bool bNewSkills;
    bool bCarrying;  // an item is in the hand
    bool bLoading;   // the game's loop runs without a game, while it loads or is left: no finger is the mouse, nor its tap a click later
    int nArmSlot;  // the slot to arm when the list opens, -1 for none
    PadRect rcUse;  // game pixels, the belt while no panel is open: a tap in it is the right button's click, which drinks. Empty for none
    char aszSlots[kTouchSlots][32];  // the name of the skill in each slot, UTF-8; empty for an empty slot
    bool bMove;    // the bigger stash is open: StashTabs::IsShown
    bool bMoveOn;  // StashTabs::IsMoveOn; the game has the state, the button shows it
    PadRect aButtons[4];  // game pixels, the trade's buttons, Accept first: a finger held long on one is a tap too
    int nButtons;
    uint32_t nOffer;  // a tap on Accept counts only if the finger came down after this last changed
};
// Both this and SetTouchScreen come before ReadIntent, so that the step has what is open now and not what was in the frame before.
// Holds for the next ReadTouchIntent and no longer, so the game sets it every frame and the front end has none of it.
void SetTouchView(const TouchView& tView);
// Which screens, boxes and menus are open, as any number that changes with them; the game and the front end set it every frame. A finger's click
// counts only on the screen the finger came down on, and in menus, or with an item in the hand, not in the first kNewScreenMs
// of one.
constexpr uint64_t kNewScreenMs = 500;
void SetTouchScreen(uint64_t nScreen);
// True once after a tap on the Move button: the game then turns Move on or off. Move on lifts the Shift latch, and Shift turns Move off.
// Declared for packages 7 and 8; the body comes with package 8.
bool TakeTouchMove();
// Whether Esc and Shift are on the menus' screens, as they are until this says otherwise: a screen with a Back button of its own needs neither.
void ShowTouchMenuKeys(bool bShown);
// The game's picture was drawn, so what the game finds while it draws (item labels) goes with where the pointer is; DrawOverlay calls it.
void NoteFrameDrawn();
const char* TouchSlotName(int nSlot);  // of the last view; never NULL
int GetTouchSlot();  // the armed slot, -1 for none
// A menu tap in the step that moves the pointer to it (game pixels); its click comes in the next one. bTake: no click follows.
bool GetTouchTap(float* pfX, float* pfY, bool bTake);

// ---- overlay (Overlay.cpp) ----

// A button to show next to something the game draws.
struct Hint {
    Command eCommand;  // its first binding is drawn, with the layer's button before it
    int nX;            // the label's centre, game pixels
    int nY;
    char szText[24];   // UTF-8, right of the label; may be empty
    Command eBefore = kNoCommand;  // optional button drawn before eCommand; if unbound, the hint is skipped
};

constexpr int kMaxHints = 48;

// The hints to show from now on, copied; NULL, 0 for none. They are drawn only while the pad is the active device and
// Settings::bHints is on; bBox: with one dark box behind them all; fSize: smaller or larger than usual, around their places.
void SetHints(const Hint* pHints, int nHints, bool bBox = false, float fSize = 1.0f);
// Draws the touch controls, the hints, the Controls screen or the remapping screen over the finished frame. Called by D2Uni before each present.
void DrawOverlay();
// Between game and window pixels, through Win32Posix_GetViewport; false, with nothing written, without a main window. WindowToGame is also
// false for a point outside the picture, on the black bars: *pfX,*pfY then lie outside the game's size, not moved to its edge. A finger that
// slides there from inside may still use them, as SetPointer holds the pointer inside.
bool GameToWindow(float fX, float fY, float* pfX, float* pfY);
bool WindowToGame(float fX, float fY, float* pfX, float* pfY);

// The main window's layout for SetTouchLayout, with bControls true (the caller clears it); false without a main window.
bool GetTouchLayout(TouchLayout* pLayout);

// Draws one view whatever the devices are, for screenshots without a pad or a touch screen.
enum OverlayView : uint8_t {
    kOverlayAuto,  // the default: by device and context
    kOverlayTouchGame,
    kOverlayTouchMenu,
    kOverlayHints,
    kOverlayRemap,
    kOverlayControlsPad,
    kOverlayControlsTouch,
};
void ForceOverlay(OverlayView eView);
// The view in force: ForceOverlay's, else D2_PAD_OVERLAY's ("touchgame", "touchmenu", "hints", "remap", "controlspad", "controlstouch"), else auto.
OverlayView ForcedOverlay();

// ---- the remapping screen (RemapScreen.cpp) ----

void OpenRemapScreen();
void CloseRemapScreen();  // cancels a running capture
bool IsRemapScreenOpen();
// One frame while it is open: the caller gives it the menu intent and runs no menu of its own.
void StepRemapScreen(const Intent& tIntent, uint64_t nNowMs);
// A tap in window pixels, from TouchControls while it is open.
void TapRemapScreen(float fX, float fY);
// Whether a tap at A and one at B would hit the same control.
bool IsSameRemapControl(float fAX, float fAY, float fBX, float fBY);

// ---- text entry (UserWindow.cpp) ----

// Android's screen keyboard while an edit box has the focus; call every frame. The view moves to keep pBox (game pixels, unused when off) above it.
void SetTextEntry(bool bOn, const PadRect* pBox = nullptr);

// ---- Android's Back (UserMessages.cpp) ----

// Whether Escape would quit the game now, as in the main menu: Back, which is Escape elsewhere, then does nothing. Set every front-end frame: a
// true ends by itself after ten turns of the message loop without a call, so none is left over in a game and a stall does not end it.
void SetBackQuits(bool bQuits);
void HoldBack();  // a game has ended: Back does nothing until the front end speaks, or for 5 s after a loop has run idle

}  // namespace Win32Posix::Pad

#endif  // !defined(_WIN32) && D2_BACKEND_POSIX
