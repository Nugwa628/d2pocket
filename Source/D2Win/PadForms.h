// The front end's side of the controller and touch input. Ours, not reconstructed.
#pragma once

#include "Source/D2Headers/d2_platform.h"

#if !defined(_WIN32) && D2_BACKEND_POSIX

namespace Win32Posix::Pad {
struct Hint;
}

namespace D2Win::PadForms {

constexpr int kMaxHints = 2;

// The one call from the menus' message loop (MessagePump), on each turn that finds no message, before the frame is drawn: many times
// between two drawn frames. The loop draws only on such a turn, so a message posted by every call halves the turns that can draw.
void Frame();

// After a message loop, before its last draw, which a loading screen keeps up: no hint of the menu stays on it. The next screen comes after a
// game: the stick counts once it has rested, and no press made before that screen is drawn answers it.
void Leave();

// Changes when another form, or a box over it, comes up, and not while a screen stays up. Each frame's goes to Pad::SetTouchScreen.
uint64_t ScreenNumber();

// The button hints of the screen as it stands, along its bottom edge: Select, and Back where B does something. Returns their number.
int ListHints(Win32Posix::Pad::Hint (&aHints)[kMaxHints]);

// Before the controls get a button release (InputFormMouseHandler), with the message's wParam. A button acts on the release by what its last
// draw saw of the pointer; for a release our own code made this looks again. A real mouse's is left as 1.14d has it.
void OnMouseUp(uint32_t nWParam);

}  // namespace D2Win::PadForms

#endif  // !defined(_WIN32) && D2_BACKEND_POSIX
