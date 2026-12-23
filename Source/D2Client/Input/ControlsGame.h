// The game's side of the Controls screen: our lines in the Esc menu, and when the screen opens and closes. Ours, not reconstructed.
#pragma once

#include "Source/D2Headers/d2_platform.h"

#if !defined(_WIN32) && D2_BACKEND_POSIX

#include "Source/StormMac/Win32Posix/Win32PosixControls.h"

namespace D2Client::Input {

// Every frame, before the input is read: "Controls" by touch, "Change buttons" too with a pad, none for mouse and keyboard.
void PublishEscLines();
// A line of the Esc menu was chosen; the screen opens in the next StepControls.
void AskForControls(bool bChange);
// One frame of the Controls screen, while the setup screen is closed. bWasOpen: one of the two was open in the last frame.
void StepControls(const Win32Posix::Pad::Intent& tIntent, bool bPlaying, bool bWasOpen, uint64_t nNowMs);

}  // namespace D2Client::Input

namespace D2Client::UI::EscMenu {

// Puts nLines (0 to 2) of our lines above the three of the main page, if that is the one shown. The chosen line stays the same one.
void PadSetOwnLines(int nLines);

}  // namespace D2Client::UI::EscMenu

#endif  // !defined(_WIN32) && D2_BACKEND_POSIX
