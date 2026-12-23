// The front end's side of the controller and touch input. Ours, not reconstructed.
#pragma once

#include "Source/D2Headers/d2_platform.h"

#if !defined(_WIN32) && D2_BACKEND_POSIX

namespace D2Win::PadForms {

// The one call from the menus' message loop (MessagePump), on each turn that finds no message, before the frame is drawn: many times
// between two drawn frames. The loop draws only on such a turn, so a message posted by every call halves the turns that can draw.
void Frame();

}  // namespace D2Win::PadForms

#endif  // !defined(_WIN32) && D2_BACKEND_POSIX
