// Wi-Fi play: the title screens.
#pragma once

#if D2_WIFI_PLAY

struct D2ControlStrc;
struct FORMS_PredefinedFormStrc;

namespace D2Launch::Src::WifiScreens {

void NoteTitleMenu();  // the title menu opens: has the notes about kept saves read
void OpenGames();      // from the title menu's button Multiplayer
bool JoinAgain();      // from the game: the next title menu opens Join for the game joined last; false: there is none
bool AfterGame();      // instead of the old TCP/IP screen; false: the game that ended was not begun here

// Between choosing a character for single player and loading it. True: nothing to ask, and the screen is as it was. False: a screen of its own
// waits for the notes or warns, then calls one of the two from the menu's frame, still open. szCharacter: "" for one just made.
bool MayPlayAlone(const char* szCharacter, bool bExpansion, void (*pfnPlay)(), void (*pfnBack)());

}  // namespace D2Launch::Src::WifiScreens

namespace D2Launch::MainMenus {
D2ControlStrc* AddScreenForm(FORMS_PredefinedFormStrc* ptForm);  // freed with the screen, by FormsFreeLists
bool IsBoxOpen();  // one of the original's boxes lies over the screen
void ShowTextBox(const char* szText);  // such a box, with OK
void IgnorePressesFirst();  // for 400 ms, and until Escape and the finger are up, on the screen and box as they are now
}

#endif
