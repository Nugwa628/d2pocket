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

// Between choosing a character for single player and loading it: waits for the notes, warns if one names it, then calls one of the two, from
// the menu's frame and with this screen still open.
void BeforePlayingAlone(const char* szCharacter, void (*pfnPlay)(), void (*pfnBack)());

}  // namespace D2Launch::Src::WifiScreens

namespace D2Launch::MainMenus {
D2ControlStrc* AddScreenForm(FORMS_PredefinedFormStrc* ptForm);  // freed with the screen, by FormsFreeLists
}

#endif
