// The mouse pointer in the world: with the pad or touch in use nothing points with it, so it and the labels under it are left out of the picture.
#include "Source/D2Client/Input/HidePointer.h"

#if !defined(_WIN32) && D2_BACKEND_POSIX

#include "Source/D2Client/D2Client.globals.h"
#include "Source/D2Client/Engine/Cursor.h"
#include "Source/D2Client/Game/Game.h"
#include "Source/D2Client/Game/Select.data.h"
#include "Source/D2Client/Input/PadGame.h"
#include "Source/D2Win/Src/D2WinFont.h"

namespace D2Client::Input {

namespace {

constexpr int kNowhere = -0x4000;  // left of and above everything drawn

bool s_bHidden;  // for the frame being drawn
bool s_bMoved;
int s_nMouseX;
int s_nMouseY;

// The selection and the tooltip as DrawAltItems found them.
struct Kept {
    bool bKept;
    bool bHeld;  // a mouse button or a finger is down on the world
    int nMouseX;
    int nMouseY;
    BOOL bHasUnit;
    BOOL bLocked;
    eD2UnitType eType;
    int nGUID;
    D2TooltipTextStrc tTooltip;
};

Kept s_tKept;
UnitRef s_tNamed;  // the item whose label under the pointer made the selection

}  // namespace

void BeginPointerDraw() {
    s_bHidden = Pad::ActiveDevice() != Pad::kDeviceMouse && GetContext() == Pad::kContextGame;
    // A finger on the world still points: the item label under it is selected while the labels are drawn.
    s_bMoved = s_bHidden && !Pad::IsTouchPointerDown();
    if (s_bMoved) {
        s_nMouseX = Cursor::MouseX;
        s_nMouseY = Cursor::MouseY;
        Cursor::MouseX = kNowhere;
        Cursor::MouseY = kNowhere;
    }
}

bool EndPointerDraw() {
    if (s_bMoved) {
        Cursor::MouseX = s_nMouseX;
        Cursor::MouseY = s_nMouseY;
        s_bMoved = false;
    }
    return !s_bHidden || Cursor::GetCursorItem();
}

void BeginLabelDraw() {
    s_tKept.bKept = AreLabelsAlways();
    if (!s_tKept.bKept) {
        return;
    }
    s_tKept.bHasUnit = _Selection::bHasSelectedUnit;
    s_tKept.bLocked = _Selection::bCanSelectUnit;
    s_tKept.eType = _Selection::eSelectedUnitType;
    s_tKept.nGUID = _Selection::nSelectedUnitGUID;
    s_tKept.tTooltip = D2Win::Src::D2WinFont::DisplayedTooltip;
    s_tKept.bHeld = GAME::Game::GetQueuedPrimaryClick() || GAME::Game::GetQueuedSecondaryClick();
    s_tKept.nMouseX = Cursor::MouseX;
    s_tKept.nMouseY = Cursor::MouseY;
    if (s_tKept.bHeld) {
        Cursor::MouseX = kNowhere;
        Cursor::MouseY = kNowhere;
    }
}

void EndLabelDraw() {
    if (!s_tKept.bKept) {
        return;
    }
    if (s_tKept.bHeld) {
        Cursor::MouseX = s_tKept.nMouseX;
        Cursor::MouseY = s_tKept.nMouseY;
    }
    if (_Selection::bHasSelectedUnit) {
        s_tNamed = {static_cast<int>(_Selection::eSelectedUnitType), _Selection::nSelectedUnitGUID};
        return;
    }
    const bool bWasNamed = s_tKept.bHasUnit && static_cast<int>(s_tKept.eType) == s_tNamed.nType && s_tKept.nGUID == s_tNamed.nGUID;
    if (bWasNamed && !s_tKept.bHeld) {  // the pointer has left the label
        s_tNamed = {};
        return;
    }
    _Selection::bHasSelectedUnit = s_tKept.bHasUnit;
    _Selection::bCanSelectUnit = s_tKept.bLocked;
    _Selection::eSelectedUnitType = s_tKept.eType;
    _Selection::nSelectedUnitGUID = s_tKept.nGUID;
    D2Win::Src::D2WinFont::DisplayedTooltip = s_tKept.tTooltip;
}

}  // namespace D2Client::Input

#endif  // !defined(_WIN32) && D2_BACKEND_POSIX
