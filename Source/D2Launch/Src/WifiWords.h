// Wi-Fi play: what the title screens (WifiScreens.cpp) say and decide. Pure: no game, no file, no picture.
#pragma once

#if D2_WIFI_PLAY

#include <functional>
#include <set>
#include <string>
#include <vector>

#include "Source/StormMac/Win32Posix/WifiPlay.h"

namespace D2Launch::Src::WifiWords {

namespace Wifi = Win32Posix::Wifi;

// The digits typed for a PIN or an address, from the buttons or a keyboard alike.
class NumberPad {
public:
    enum Kind { Pin, Address };
    NumberPad(Kind eKind = Pin, int nDigits = 4) : m_eKind(eKind), m_nDigits(nDigits) {}
    bool Type(char c);  // false: it can't stand there, and nothing changed
    void Delete();
    void Clear() { m_sText.clear(); }
    bool IsWhole() const;
    const std::string& Text() const { return m_sText; }
    int Digits() const { return m_nDigits; }

private:
    Kind m_eKind;
    int m_nDigits;
    std::string m_sText;
};

// The part of a long list that is shown.
struct Window {
    int nTop = 0, nVisible = 4;

    void Move(int nBy, int nCount);  // stays inside; Move(0, nCount) after the list has changed
    bool IsMoreAbove() const { return nTop > 0; }
    bool IsMoreBelow(int nCount) const { return nTop + nVisible < nCount; }
};

// The same host's same game: a stranger can copy a session number, but not have it at the host's address.
bool IsSame(const Wifi::Game& a, const Wifi::Game& b);
// It says it is: its phone may have a new address. Only the key of the player's seat can prove it.
bool IsSameHosting(const Wifi::Game& a, const Wifi::Game& b);
// Join again: the game left, else the only one that says it is at a new address, else the only one from the old address,
// else the only one with its host's name; -1: none, or several.
int FindAgain(const std::vector<Wifi::Game>& aGames, const Wifi::Game& tLeft);
int Follow(const std::vector<Wifi::Game>& aWas, int nWas, const std::vector<Wifi::Game>& aNow);  // where that game is now; -1: gone

// A finger on the list: a tap until it has moved far enough, then a drag.
struct Drag {
    bool bDown = false, bMoved = false;
    int nFromY = 0, nFromTop = 0;

    void Press(int nY, int nTop);
    int Top(int nY, int nStep);  // where the window should be now
};

// The pad after the mouse or a finger.
struct PadTurn {
    bool bPad = false;

    bool ComesBack(bool bPadNow, bool bOnPart);  // each frame. True: the pointer lies on nothing, and goes where the pad begins
};

struct Character {
    std::string sName;
    int nClass = 0, nLevel = 0;
    uint32_t nFlags = 0;  // eD2PlayerStatus, with the progress through the titles from bit 8 on
    bool bHardcore = false, bExpansion = false, bDead = false;
    int nMostDifficulty = 0;
    std::string sWhyNot;  // a few words, when a save of its kind isn't finished; else empty
};

int MostDifficulty(int nProgress, bool bExpansion);  // 0 to 2

// Welcome: this phone can join it. In the order of the design: protocol, rules, mod, data, kind, room.
Wifi::Verdict Fits(const Wifi::Game& tGame, const Wifi::Game& tOwn, bool bExpansionHere);
std::string RowReason(Wifi::Verdict eVerdict, bool bMod);  // bMod: this phone plays one; a few words, for the list

std::string WhyNot(const Character& tCharacter, const Wifi::Game& tGame);  // a few words, for the list; empty: can join
std::string FinalDeath(const Character& tCharacter);                        // for a Hardcore one who joins; else empty
std::string KindOf(const Wifi::Game& tGame);                               // "Expansion characters, not Hardcore"

// The shared stash's first choice, nRemembered being -1 before the first one; and what is remembered after one.
bool FirstStash(bool bPin, int nRemembered);
int RememberStash(bool bPin, bool bStash, int nRemembered);

// A text cut to a width, with dots at its end if something is gone.
std::string Shorten(const std::string& sText, int nWidth, const std::function<int(const std::string&)>& fnWidth);

std::string AddressText(uint32_t nAddress, uint16_t nPort);  // the port only if it isn't the usual one

struct Names {
    std::string sHost, sCharacter, sAddress, sWhy;
    std::string sHostGame, sOwnGame, sKind;  // sKind: KindOf the host's game
    bool bStash = false;
};

struct Words {
    std::string sTitle;
    std::vector<std::string> aText;  // paragraphs
};
Words JoinWords(Wifi::Verdict eVerdict, const Names& tNames);
Words HostWords(Wifi::Verdict eVerdict, const Names& tNames);
Words CollectWords(const Wifi::Collected& tCollected);
// The host's phone doesn't know of the save it was to keep, and the player can say that no other phone has it either.
bool AsksForNoteToGo(const Wifi::Collected& tCollected, const Wifi::NoteInfo& tNote, const Wifi::Game& tGame);
Words UnknownThereWords(const Wifi::NoteInfo& tNote);
bool IsSettled(const Wifi::Collected& tCollected);  // nothing of that note can wait on the other phone any more

// Before a character is played alone. Empty text: nothing to say. A note about the shared stash concerns every character.
Words AloneWords(Wifi::NotesState eState, const std::vector<Wifi::NoteInfo>& aNotes, const std::string& sCharacter, Wifi::NoteInfo* ptNote);
// The notes that still matter before joining: all but those the game's host has answered for good.
std::vector<Wifi::NoteInfo> OpenNotes(std::vector<Wifi::NoteInfo> aNotes, const std::set<uint64_t>& aSettled);
std::vector<Wifi::NoteInfo> WithoutStash(std::vector<Wifi::NoteInfo> aNotes);  // for a game the shared stash stays out of
Words DiedWords(const Wifi::Collected& tCollected);  // of tNote.sCharacter, after a Collect or without one
Words FetchedWords(const Names& tNames, bool bDelivered);  // after CollectFirst; not delivered: the player dropped it

}  // namespace D2Launch::Src::WifiWords

#endif
