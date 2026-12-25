// The Wi-Fi game's panel, boxes and end screen, drawn in the game with the player's own graphics. Ours, not reconstructed.
#pragma once

#if D2_WIFI_PLAY

#include <cstdint>
#include <string>

#include "Source/StormMac/Win32Posix/WifiPlay.h"
#include "Source/StormMac/Win32Posix/Win32PosixPad.h"

namespace D2Client::UI::WifiBoxes {

// ---- the game loop ----

// A game is loading. True: it is a Wi-Fi game, until the next Begin.
bool Begin();
bool IsOurs();
// Once a frame, before the input: takes the gate's news.
void Frame();
// Save and Exit was chosen. True: a host with others in the game is asked first, and nothing leaves yet.
bool AskToLeave();
bool AsksToLeave();  // the question is open
// Stay: nothing. Leave: the player wants out of a game that still stands. Out: the game is over, and the player knows why or will be told.
enum class Way { Stay, Leave, Out };
Way WayOut(bool bConnected, bool bWorld);  // bConnected: the client's socket; bWorld: there is a world to draw a box over
// The loop has ended; before the wait for the server's thread, which ends only once the gate is told. bChosen: the client has sent its 0x69.
void EndGame(bool bChosen);
// After the loop, without a player or an act: the box nobody could answer yet, the own last save, the saving on everybody's phone.
bool HasEndScreen();
uint32_t __stdcall StepEndScreen(uint32_t nTurn);  // for MessageGameLoop; not 0 when done
// Over the finished frame, under the pointer.
void Draw();

// ---- the panel ----

void OpenPanel();  // from the Esc menu

// ---- the game's input ----

// A box with buttons is open: menu context, no touch controls, StepPad has the controller. Not for the strip, which leaves the world to the player.
bool IsOpen();
// Changes with the box, 0 without one: for Pad::SetTouchScreen. Not with the strip, whose coming must not drop a tap meant for the world.
uint64_t ScreenNumber();
// One frame of the controller: directions, A, B and Menu. False: no box is open. The mouse, fingers, Escape and Android's Back come here by themselves.
bool StepPad(const Win32Posix::Pad::Intent& tIntent, uint64_t nNowMs);

// The last box when the host's game can't take the character.
std::string CantLoadText(const std::string& sHost, const std::string& sMe);

// To the guest, when their phone's check refuses a save from the host.
std::string BadSaveText(const std::string& sHost, const std::string& sMe);

// ---- the report ----

struct PhoneFacts {
    std::string sModel, sSystem;  // "Pixel 6 Pro", "Android 16"
    std::string sGame;            // "Diablo II" or the mod's name
};
// Only what is in tFacts and tPhone; what another phone sent is let through as a version number or not at all.
std::string ReportText(const Win32Posix::Wifi::Facts& tFacts, const PhoneFacts& tPhone);

std::string OpenedText(const std::string& sPin);  // to the host, once the game is open; no PIN: empty
std::string RemoveText(const std::string& sName, bool bPin);

}  // namespace D2Client::UI::WifiBoxes

#endif  // D2_WIFI_PLAY
