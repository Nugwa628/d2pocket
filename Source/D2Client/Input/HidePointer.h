// The mouse pointer in the world, for InGameDraw. Ours, not reconstructed.
#pragma once

#include "Source/D2Headers/d2_platform.h"

#if !defined(_WIN32) && D2_BACKEND_POSIX

namespace D2Client::Input {

// InGameDraw calls these around everything it draws before the pointer. With the pad or touch in use in the game context the mouse position is
// off the picture in between, so nothing shows as under the pointer.
void BeginPointerDraw();
// Puts the position back. Whether to draw the pointer: always one that holds an item.
bool EndPointerDraw();

// Around DrawAltItems, which clears the selection and the tooltip: with the labels always shown they come back when no label is under the pointer.
void BeginLabelDraw();
void EndLabelDraw();

}  // namespace D2Client::Input

#endif  // !defined(_WIN32) && D2_BACKEND_POSIX
