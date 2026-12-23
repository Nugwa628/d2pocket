// The mouse pointer in the world: with the pad or touch in use nothing points with it, so it and the labels under it are left out of the picture.
#include "Source/D2Client/Input/HidePointer.h"

#if !defined(_WIN32) && D2_BACKEND_POSIX

#include "Source/D2Client/D2Client.globals.h"
#include "Source/D2Client/Engine/Cursor.h"
#include "Source/D2Client/Input/PadGame.h"

namespace D2Client::Input {

namespace {

constexpr int kNowhere = -0x4000;  // left of and above everything drawn

bool s_bHidden;  // for the frame being drawn
bool s_bMoved;
int s_nMouseX;
int s_nMouseY;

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

}  // namespace D2Client::Input

#endif  // !defined(_WIN32) && D2_BACKEND_POSIX
