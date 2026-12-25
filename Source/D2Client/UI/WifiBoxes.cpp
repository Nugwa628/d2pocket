// The Wi-Fi game's panel, boxes and end screen (WifiBoxes.h).
#include "Source/D2Client/UI/WifiBoxes.h"

#if D2_WIFI_PLAY

#include <string.h>
#include <time.h>

#include <algorithm>
#include <utility>
#include <vector>

#if defined(__ANDROID__)
#include <sys/system_properties.h>
#endif

#include "Source/D2CMP/D2CMP.h"
#include "Source/D2Client/ClientModeInGame.h"
#include "Source/D2Client/Core/Archive.h"
#include "Source/D2Client/D2Client.globals.h"
#include "Source/D2Client/D2GfxDataStrc.h"
#include "Source/D2Client/D2IniConfigStrc.h"
#include "Source/D2Client/Engine/Cursor.h"
#include "Source/D2Client/Engine/Gfx.h"
#include "Source/D2Client/UI/EscMenu.h"
#include "Source/D2Client/Game/Game.h"
#include "Source/D2Client/Input/PadGame.h"
#include "Source/D2Client/Message.h"
#include "Source/D2Client/UI/ui.h"
#include "Source/D2Launch/Src/WifiScreens.h"
#include "Source/D2Lang/D2Lang.h"
#include "Source/D2Win/D2Win.h"
#include "Source/D2gfx/D2gfx.public.h"
#include "Source/Storm/Storm.h"
#include "Source/StormMac/Win32Posix/ModLibrary.h"
#include "Source/StormMac/Win32Posix/Win32PosixPad.h"
#include "Source/StormMac/Win32Posix/WifiLimits.h"
#include "Source/StormMac/Win32Posix/WifiSaves.h"

namespace Win32Posix { const std::string& ModId(); }  // its header clashes with d2_platform.h

namespace D2Win::Src::D2WinEditBox {
BOOL __fastcall SetClipboardText(char* szText);
}

namespace D2Client::UI::WifiBoxes {

namespace Wifi = ::Win32Posix::Wifi;
namespace Pad = ::Win32Posix::Pad;
using Wifi::Event;
using Wifi::SaveInfo;
using Wifi::SaveState;
using Wifi::Seat;

// ---- the report: std only, tested without a game ----

namespace {

bool IsDigit(char c) { return c >= '0' && c <= '9'; }

// "0.3.0" or "0.3.0-test1". Four numbers are an address, and any other text could be a name.
bool IsVersion(const std::string& s) {
    size_t i = 0;
    int nNumbers = 0;
    while (true) {
        const size_t iStart = i;
        while (i < s.size() && IsDigit(s[i])) {
            i++;
        }
        if (i == iStart || i - iStart > 3) {
            return false;
        }
        nNumbers++;
        if (i == s.size() || s[i] != '.') {
            break;
        }
        i++;
    }
    if (nNumbers < 2 || nNumbers > 3) {
        return false;
    }
    if (i == s.size()) {
        return true;
    }
    constexpr const char* kTest = "-test";
    if (s.compare(i, strlen(kTest), kTest) != 0) {
        return false;
    }
    const std::string sNumber = s.substr(i + strlen(kTest));
    return sNumber.size() <= 3 && std::all_of(sNumber.begin(), sNumber.end(), IsDigit);
}

std::string VersionOr(const std::string& s) { return IsVersion(s) ? s : "unknown"; }

std::string Count(int n, const char* szOne, const char* szMany) { return std::to_string(n) + " " + (n == 1 ? szOne : szMany); }

std::string SpacedPin(const std::string& sPin) { return sPin.size() == 8 ? sPin.substr(0, 4) + " " + sPin.substr(4) : sPin; }

}  // namespace

std::string CantLoadText(const std::string& sHost, const std::string& sMe) { return sHost + "'s phone could not load " + sMe + ". " + sMe + " is unchanged."; }

std::string BadSaveText(const std::string& sHost, const std::string& sMe) {
    return sHost + "'s phone sent a save of " + sMe + " that is not right. It was not used, and the " + sMe + " on this phone is unchanged.";
}

std::string OpenedText(const std::string& sPin) {
    return sPin.empty() ? "Your game is open. Your phone asks you when somebody wants to join."
                        : "PIN: " + SpacedPin(sPin) + ". You find it again in the game menu, under Wi-Fi game.";
}

std::string RemoveText(const std::string& sName, bool bPin) {
    return bPin ? sName + " leaves the game and needs the new PIN to come back." : sName + " leaves the game. If " + sName + " asks to join again, you decide.";
}

std::string ReportText(const Wifi::Facts& t, const PhoneFacts& tPhone) {
    std::string sOthers;
    for (const std::string& s : t.aAppVersions) {
        sOthers += (sOthers.empty() ? "" : ", ") + VersionOr(s);
    }
    const uint32_t nTenths = (t.nLongestStep + 50) / 100;
    std::string s = "D2Pocket Wi-Fi report\n";
    s += "App: " + VersionOr(t.sAppVersion) + "\n";
    s += "Phone: " + tPhone.sModel + ", " + tPhone.sSystem + "\n";
    s += "Other phones' app: " + (sOthers.empty() ? "none" : sOthers) + "\n";
    s += "Game: " + tPhone.sGame + "\n";
    s += std::string("Role: ") + (t.bHost ? "host" : "guest") + "\n";
    if (!t.bHost) {
        s += std::string("Found by: ") + (t.bByAddress ? "address" : "search") + "\n";
    }
    s += std::string("Network: ") + (t.bHotspot ? "hotspot" : "Wi-Fi") + "\n";
    s += "Players: " + std::to_string(t.nPlayers) + "\n";
    s += "Played: " + Count(t.nMinutes, "minute", "minutes") + "\n";
    s += "Delay: " + std::to_string(t.nDelayMs) + " ms in the middle, " + std::to_string(t.nWorstMs) + " ms at worst\n";
    s += "Lost connections: " + std::to_string(t.nLost) + " (" + std::to_string(t.nCameBack) + " came back, " + std::to_string(t.nNotBack) + " did not)\n";
    if (t.bHost) {
        s += "Longest server step: " + std::to_string(nTenths / 10) + "." + std::to_string(nTenths % 10) + " ms\n";
    }
    s += "Saves: " + std::to_string(t.nSaved) + " confirmed, " + std::to_string(t.nFailed) + " failed\n";
    return s;
}

namespace {

// ---- what is shown ----

enum class Act { None, Return, Remove, RemoveYes, RemoveNo, NoMore, NewPin, Copy, LetIn, Refuse, NoRequests, TitleMenu, JoinAgain, SaveAndLeave, DontWait, EndForAll, GoOn };

struct Rect {
    int nLeft, nTop, nRight, nBottom;
};

// Something to choose. A seat has nSeat and no eAct.
struct Place {
    Rect rc;
    Act eAct;
    int nSeat;
};

struct Para {
    std::string sText;  // *...* is shown in gold
    int nColor;
};

struct Button {
    std::string sText;
    Act eAct;
};

struct Box {
    std::string sTitle;
    std::vector<Para> aText;
    std::vector<Button> aButtons;
    int iFocus = 0;  // -1: the controller is on nothing until a direction is pressed
};

// The fonts and colours by the numbers the game's own code uses.
enum Font { kFontSmall = 1, kFontTitle = 2, kFontPin = 3, kFontText = 5, kFontButton = 9 };
enum Color { kWhite = 0, kRed = 1, kGrey = 5, kBlack = 6, kTan = 7, kGold = 9 };

enum class Final { None, Lost, Ended, NotBack, Removed, Closed, CantLoad, BadSave };

enum Shown { kShownNone, kShownStrip, kShownPanel, kShownRemove, kShownAskLeave, kShownAway, kShownFinal, kShownLeaving, kShownClosing };

// A line at the top that nobody has to answer. Its time runs only while it can be seen.
struct Notice {
    std::string sText;
    int64_t nLeftMs = 0;
    bool bWeak = false;  // no longer true once there is other news
};
constexpr int64_t kNoticeMs = 8000;

// A seat can go to somebody else from one frame to the next: only with the name is it still the same player,
// and only with its number the same question.
struct Who {
    int nSeat = -1;
    std::string sName;
    uint32_t nAsk = 0;
};

bool IsWho(const Seat& t, const Who& tWho) {
    return t.nSeat == tWho.nSeat && t.eState != Seat::Free && t.sName == tWho.sName && (t.eState != Seat::Asks || t.nAsk == tWho.nAsk);
}

struct State {
    bool bOurs = false;
    bool bHost = false;
    std::string sMe, sHost;

    // what the gate says
    Final eFinal = Final::None;
    SaveInfo tSave;  // the own character's
    time_t nWritten = 0;
    bool bAway = false;
    std::vector<Seat> aSeats;  // the host's, the last ones while there were any
    std::vector<std::string> asGoneKept;  // whose save waits here, though they had left before the end
    bool bKeptRead = false;
    uint64_t nGoneMs = 0;      // since when the connection is gone without a reason

    // what the player wants
    bool bPanel = false;
    Who tChosen;  // in the panel
    bool bAskRemove = false;
    uint64_t nCopiedMs = 0;
    bool bAskLeave = false;  // the host has others to think of
    bool bLeave = false;     // out of the game
    bool bAnswered = false;  // the last box is read

    // after the world
    bool bEnded = false;    // EndGame was called
    bool bLeaving = false;  // a guest left by choice, and the last save is on its way
    bool bGaveUp = false;   // ... and is not waited for any longer
    bool bLate = false;     // ... but came after all
    int nAsk = 0;
    uint64_t nLeftMs = 0;
    bool bGateLeft = false;

    bool bToldOpen = false;  // the host knows the PIN and where it is
    std::vector<Notice> aNotices;
    uint64_t nDrawnMs = 0;
    bool bStashOpen = false, bTradeOpen = false;
    uint64_t nMarkUntilMs = 0;  // a save that begins before this is worth a mark
    bool bMark = false;

    // what is on the screen
    int nShown = kShownNone;
    Who tShown;              // the strip's
    uint64_t nShownMs = 0;   // since when
    std::vector<Place> aPlaces;  // what the last draw offered
    Place tFocus{};          // where the controller is; seats have no eAct
    bool bFocus = false;
    bool bStickFree = false;  // the stick was let go since the box came: before that it is still walking
    Rect rcCover{};          // the box itself
    bool bHandlers = false;
    Place tDown{};           // where the button went down
    bool bDown = false;      // ... on a place
    bool bTaken = false;     // ... on something of ours
    int nBelt = -1;          // ... by a finger, in this column of the belt
};
State s;

// A character's name came over the network: letters, digits and the game's two signs, so that nothing in it means anything to Draw.
std::string Plain(const std::string& sName) {
    std::string sPlain;
    for (const char c : sName) {
        const bool bLetter = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z');
        if ((bLetter || IsDigit(c) || c == '-' || c == '_') && sPlain.size() < 15) {
            sPlain += c;
        }
    }
    return sPlain.empty() ? "?" : sPlain;
}

std::string Age(int nSeconds) {
    return nSeconds < 120 ? Count(nSeconds, "second", "seconds") : nSeconds < 7200 ? Count(nSeconds / 60, "minute", "minutes") : Count(nSeconds / 3600, "hour", "hours");
}

std::string Clock(time_t nAt) {
    tm t;
    char sz[8];
    localtime_r(&nAt, &t);
    strftime(sz, sizeof(sz), "%H:%M", &t);
    return sz;
}

std::string AsOf() { return s.nWritten ? "The last save of " + s.sMe + " on this phone is from *" + Clock(s.nWritten) + "*." : "On this phone, " + s.sMe + " is as before this game."; }

bool IsSaving(SaveState eState) { return eState == SaveState::Building || eState == SaveState::OnHost || eState == SaveState::Sent; }

// "is saved" only for a save this phone has written.
std::string SaveLine() {
    switch (s.tSave.eState) {
    case SaveState::Written: return s.sMe + " is saved.";
    case SaveState::HostIsFull: return s.sHost + "'s phone is full. " + AsOf();
    case SaveState::NoSpace: return "Your phone has no free space. " + s.sMe + " can't be saved here; " + s.sHost + "'s phone keeps the newest save of " + s.sMe + " until there is space.";
    case SaveState::WriteFailed: return "Your phone can't write to its storage. " + AsOf();
    case SaveState::TooLarge: return s.sMe + " carries too much to be saved. Drop or sell something. " + AsOf();
    case SaveState::Refused: return BadSaveText(s.sHost, s.sMe) + " " + AsOf();
    case SaveState::KeptForLater: return "The newest save of " + s.sMe + " is still on " + s.sHost + "'s phone. Choose " + s.sHost + "'s game again to get it.";
    case SaveState::Building:
    case SaveState::OnHost:
    case SaveState::Sent: return "Saving ...";
    case SaveState::None: break;
    }
    return AsOf();
}

std::string CopyLabel() { return s.nCopiedMs && Pad::NowMs() - s.nCopiedMs < 3000 ? "Copied" : "Copy report"; }

Box FinalBox() {
    Box t;
    t.aButtons = {{"Title menu", Act::TitleMenu}};
    switch (s.eFinal) {
    case Final::Lost: {
        t.sTitle = "Connection lost";
        const int nOld = s.nWritten ? static_cast<int>(time(nullptr) - s.nWritten) : 0;
        const std::string sOld = s.nWritten ? s.sMe + " on this phone is *" + Age(nOld) + "* old. " : AsOf() + " ";
        t.aText = {{"Your phone can no longer reach " + s.sHost + "'s game.", kWhite},
                   {sOld + s.sHost + "'s phone may have a newer save of " + s.sMe + ".", kWhite},
                   {"Join again gets the newest save of " + s.sMe + ", as soon as both phones are on the same Wi-Fi.", kTan}};
        t.aButtons.push_back({"Join again", Act::JoinAgain});
        t.aButtons.push_back({CopyLabel(), Act::Copy});
        t.iFocus = 1;
        break;
    }
    case Final::NotBack:
        t.sTitle = "The game has ended";
        t.aText = {{s.sHost + " did not come back.", kWhite}, {SaveLine(), kWhite}};
        break;
    case Final::Closed: {
        std::string sSaved, sSaving, sKept, sNot;
        int nSaved, nAll;
        const bool bClosing = Wifi::TheHost().IsClosing(&nSaved, &nAll);
        for (const Seat& tSeat : s.aSeats) {
            if (tSeat.eState != Seat::Free && tSeat.eState != Seat::You && tSeat.eState != Seat::Asks) {
                const SaveInfo& t = tSeat.tSave;
                const bool bKept = t.nNumber != 0 && t.nOnDisk == t.nNumber;
                std::string& sList = t.eState == SaveState::Written ? sSaved : bClosing && IsSaving(t.eState) ? sSaving : bKept ? sKept : sNot;
                sList += (sList.empty() ? "" : ", ") + Plain(tSeat.sName);
            }
        }
        for (const std::string& sName : s.asGoneKept) {
            sKept += (sKept.empty() ? "" : ", ") + sName;
        }
        t.sTitle = "The game has ended";
        t.aText = {{"The Wi-Fi game was closed because you were away.", kWhite}};
        if (!sSaved.empty()) {
            t.aText.push_back({"Saved on their own phones: " + sSaved + ".", kWhite});
        }
        if (!sSaving.empty()) {
            t.aText.push_back({"Still being saved: " + sSaving + ".", kTan});
        }
        if (!sKept.empty()) {
            t.aText.push_back({"Kept on this phone until they fetch it: " + sKept + ".", kTan});
        }
        if (!sNot.empty()) {
            t.aText.push_back({"The end of the game could not be saved for " + sNot + ".", kTan});
        }
        break;
    }
    case Final::CantLoad:
        t.sTitle = "The game has ended";
        t.aText = {{CantLoadText(s.sHost, s.sMe), kWhite}};
        break;
    case Final::BadSave:
        t.sTitle = "The game has ended";
        t.aText = {{BadSaveText(s.sHost, s.sMe), kWhite}, {AsOf(), kWhite}};
        t.aButtons.push_back({CopyLabel(), Act::Copy});
        break;
    case Final::Removed:
        t.sTitle = "Removed from the game";
        t.aText = {{s.sHost + " has removed " + s.sMe + " from the game.", kWhite}, {SaveLine(), kWhite}};
        break;
    default:
        t.sTitle = "The game has ended";
        t.aText = {{s.sHost + " has ended the game.", kWhite}, {SaveLine(), kWhite}};
        break;
    }
    return t;
}

Box AwayBox() {
    const int nLeft = std::max(0, Wifi::TheGuest().HostAwayLeft());
    char szLeft[16];
    snprintf(szLeft, sizeof(szLeft), "%d:%02d", nLeft / 60, nLeft % 60);
    const bool bAll = Wifi::TheGuest().EverybodySaved();
    Box t;
    t.sTitle = "The game is waiting";
    t.aText = {{s.sHost + " has left the app for a moment. Nothing moves until " + s.sHost + " is back.", kWhite},
               {std::string(bAll ? "Everybody's phone has saved." : "Saving on everybody's phone ...") + " If " + s.sHost + " is not back in *" + szLeft + "*, the game ends" +
                    (bAll ? " and nobody loses anything." : "."),
                kTan}};
    t.aButtons = {{"Save and leave", Act::SaveAndLeave}};
    t.iFocus = -1;
    return t;
}

Box ClosingBox(int nSaved, int nAll) {
    Box t;
    t.sTitle = "The game is ending";
    t.aText = {{"Saving on everybody's phone ... *" + std::to_string(nSaved) + " of " + std::to_string(nAll) + "*", kWhite}};
    t.aButtons = {{"Don't wait", Act::DontWait}};
    t.iFocus = -1;
    return t;
}

// After the guest's own Save and Exit.
Box LeavingBox() {
    Box t;
    t.sTitle = "You have left the game";
    if (s.bGaveUp && !s.bLate) {
        t.aText = {{AsOf() + " " + s.sHost + "'s phone may have a newer save of " + s.sMe + ".", kWhite}, {"Choose " + s.sHost + "'s game again later to get it.", kTan}};
        t.aButtons = {{"Title menu", Act::TitleMenu}};
    } else if (IsSaving(s.tSave.eState)) {
        t.aText = {{"Saving " + s.sMe + " ...", kWhite}};
        t.aButtons = {{"Don't wait", Act::DontWait}};
        t.iFocus = -1;
    } else {
        t.aText = {{SaveLine(), kWhite}};
        t.aButtons = {{"Title menu", Act::TitleMenu}};
    }
    return t;
}

int OthersPlaying() {
    return static_cast<int>(std::count_if(s.aSeats.begin(), s.aSeats.end(), [](const Seat& t) { return t.eState == Seat::Joining || t.eState == Seat::Playing || t.eState == Seat::Weak || t.eState == Seat::Away; }));
}

Box AskLeaveBox() {
    const int nOthers = OthersPlaying();
    Box t;
    t.sTitle = "End the game?";
    t.aText = {{nOthers == 0 ? "Nobody else is playing now. End the game?" : std::to_string(nOthers) + (nOthers == 1 ? " other is" : " others are") + " playing. End the game for everyone?", kWhite}};
    t.aButtons = {{nOthers == 0 ? "End the game" : "End for everyone", Act::EndForAll}, {"Keep playing", Act::GoOn}};
    t.iFocus = 1;
    return t;
}

std::string SeatNote(const Seat& t) {
    switch (t.eState) {
    case Seat::You: return "You";
    case Seat::Asks: return "Wants to join";
    case Seat::Joining: return "Joining ...";
    case Seat::Weak: return "Weak Wi-Fi";
    case Seat::Away: return "Away";
    case Seat::Leaving: return "Leaving";
    case Seat::Free: return "";
    case Seat::Playing: break;
    }
    switch (t.tSave.eState) {
    case SaveState::Written: return "Saved";
    case SaveState::None: return "";
    case SaveState::Building:
    case SaveState::OnHost:
    case SaveState::Sent: return "Saving ...";
    default: return "Not saved";
    }
}

Box RemoveBox(const std::string& sName, bool bPin) {
    Box t;
    t.sTitle = "Remove " + sName + "?";
    t.aText = {{RemoveText(sName, bPin), kWhite}};
    t.aButtons = {{"Remove " + sName, Act::RemoveYes}, {"Keep playing", Act::RemoveNo}};
    t.iFocus = 1;
    return t;
}

// ---- drawing ----

using Wide = std::vector<uint16_t>;

Wide Widen(const std::string& sText) {
    Wide aw(sText.begin(), sText.end());  // our own words and Plain names: ASCII
    aw.push_back(0);
    return aw;
}

int Measure(int nFont, Wide aw) {
    const int nLast = D2Win::Src::D2WinFont::SetAndReturnLastFont(nFont);
    const int nWidth = D2Win::Src::D2WinFont::DrawText0(aw.data());
    D2Win::Src::D2WinFont::SetAndReturnLastFont(nLast);
    return nWidth;
}

void Print(int nFont, int nColor, int nX, int nBase, Wide aw) {
    const int nLast = D2Win::Src::D2WinFont::SetAndReturnLastFont(nFont);
    D2Win::Src::D2WinFont::D2WinFontDrawText(aw.data(), nX, nBase, nColor, 0);
    D2Win::Src::D2WinFont::SetAndReturnLastFont(nLast);
}

void Print(int nFont, int nColor, int nX, int nBase, const std::string& sText) { Print(nFont, nColor, nX, nBase, Widen(sText)); }

void PrintRight(int nFont, int nColor, int nRight, int nBase, const std::string& sText) { Print(nFont, nColor, nRight - Measure(nFont, Widen(sText)), nBase, sText); }

void PrintCentred(int nFont, int nColor, int nMiddle, int nBase, const std::string& sText) { Print(nFont, nColor, nMiddle - Measure(nFont, Widen(sText)) / 2, nBase, sText); }

struct Word {
    std::string sText;
    int nColor, nWidth;
    bool bSpace;  // before it
};

// Breaks sText into lines no wider than nWidth and draws them; without bDraw it only counts. How many lines.
int PrintWrapped(int nFont, int nColor, const Rect& rc, int nBase, int nLine, bool bCentred, const std::string& sText, bool bDraw) {
    std::vector<Word> aWords;
    bool bGold = false, bSpace = false;
    std::string sWord;
    const auto Flush = [&] {
        if (!sWord.empty()) {
            aWords.push_back({sWord, bGold ? static_cast<int>(kGold) : nColor, Measure(nFont, Widen(sWord)), bSpace});
            sWord.clear();
            bSpace = false;
        }
    };
    for (const char c : sText) {
        if (c == '*' || c == ' ') {
            Flush();
            bGold = bGold != (c == '*');
            bSpace |= c == ' ';
        } else {
            sWord += c;
        }
    }
    Flush();

    const int nSpace = Measure(nFont, Widen(" ")), nWidth = rc.nRight - rc.nLeft;
    int nLines = 0;
    for (size_t i = 0; i < aWords.size();) {
        size_t iEnd = i;
        int nUsed = 0;
        while (iEnd < aWords.size()) {
            // What follows without a space, as a full stop after gold, stays with its word.
            size_t iNext = iEnd + 1;
            int nMore = (iEnd > i && aWords[iEnd].bSpace ? nSpace : 0) + aWords[iEnd].nWidth;
            while (iNext < aWords.size() && !aWords[iNext].bSpace) {
                nMore += aWords[iNext++].nWidth;
            }
            if (iEnd > i && nUsed + nMore > nWidth) {
                break;
            }
            nUsed += nMore;
            iEnd = iNext;
        }
        int nX = bCentred ? rc.nLeft + (nWidth - nUsed) / 2 : rc.nLeft;
        for (size_t j = i; j < iEnd; j++) {
            nX += j > i && aWords[j].bSpace ? nSpace : 0;
            if (bDraw) {
                Print(nFont, aWords[j].nColor, nX, nBase + nLines * nLine, aWords[j].sText);
            }
            nX += aWords[j].nWidth;
        }
        nLines++;
        i = iEnd;
    }
    return nLines;
}

void Fill(const Rect& rc, int nRed, int nGreen, int nBlue, DRAWMODE eMode) {
    D2gfx::D2GFX::DrawSolidRectEx(rc.nLeft, rc.nTop, rc.nRight, rc.nBottom, D2Win::Src::D2WinPalette::GetColorFromCurrentPallete(nRed, nGreen, nBlue), eMode);
}

// The gold frame of the game's own dialogs.
void Frame(const Rect& rc) {
    RECT r;
    r.left = rc.nLeft;
    r.top = rc.nTop;
    r.right = rc.nRight - 1;
    r.bottom = rc.nBottom - 1;
    ui::DrawDirectRectFrame(&r);
}

void Outline(const Rect& rc, int nWidth, int nRed, int nGreen, int nBlue) {
    Fill({rc.nLeft, rc.nTop, rc.nRight, rc.nTop + nWidth}, nRed, nGreen, nBlue, DRAW_SOLID);
    Fill({rc.nLeft, rc.nBottom - nWidth, rc.nRight, rc.nBottom}, nRed, nGreen, nBlue, DRAW_SOLID);
    Fill({rc.nLeft, rc.nTop, rc.nLeft + nWidth, rc.nBottom}, nRed, nGreen, nBlue, DRAW_SOLID);
    Fill({rc.nRight - nWidth, rc.nTop, rc.nRight, rc.nBottom}, nRed, nGreen, nBlue, DRAW_SOLID);
}

void Ground(const Rect& rc) {
    s.rcCover = rc;
    Fill(rc, 0, 0, 0, DRAW_VERYTRANSPARENT);
    Fill(rc, 0, 0, 0, DRAW_LESSTRANSPARENT);
    Frame(rc);
}

// The title menu's buttons, from the player's files; a mod's own look comes with them.
enum Blank { kBlankWide, kBlankMedium, kBlankCount };
constexpr const char* kBlankFiles[kBlankCount] = {"DATA\\GLOBAL\\ui\\FrontEnd\\3WideButtonBlank", "DATA\\GLOBAL\\ui\\FrontEnd\\MediumButtonBlank"};
constexpr int kBlankWidths[kBlankCount] = {272, 128};
constexpr int kButtonHeight = 35;
constexpr int kTouchHeight = 48;  // what a tap may miss the picture by
DC6* s_apBlanks[kBlankCount];

void FreeBlanks() {
    for (DC6*& p : s_apBlanks) {
        if (p) {
            Core::Archive::DC6FreeAndDelete(p);
            p = nullptr;
        }
    }
}

void DrawButton(Blank eBlank, int nX, int nY, const std::string& sText, Act eAct, bool bOn = true) {
    if (!s_apBlanks[eBlank]) {
        s_apBlanks[eBlank] = Core::Archive::ImageLoadDC6Ex(const_cast<char*>(kBlankFiles[eBlank]), 0);
    }
    const int nWidth = kBlankWidths[eBlank], nPieces = eBlank == kBlankWide ? 2 : 1;
    const bool bDown = bOn && s.bDown && s.tDown.eAct == eAct;
    const int nState = !bOn && eBlank == kBlankWide ? 2 : bDown ? 1 : 0;
    D2GfxDataStrc t;
    memset(&t, 0, sizeof(t));
    t.pDC6 = s_apBlanks[eBlank];
    for (int i = 0; i < nPieces; i++) {
        t.nFrameNumber = nState * nPieces + i;
        D2gfx::D2GFX::DrawImage(&t, nX + i * 256, nY + kButtonHeight, -1, DRAW_SOLID, nullptr);
    }
    const int nFont = Measure(kFontButton, Widen(sText)) > nWidth - 44 ? kFontSmall : kFontButton;
    PrintCentred(nFont, bOn ? kBlack : kGrey, nX + nWidth / 2 - (bDown ? 2 : 0), nY + 23 + (bDown ? 2 : 0), sText);
    if (bOn) {
        const int nMore = (kTouchHeight - kButtonHeight) / 2;
        s.aPlaces.push_back({{nX, nY - nMore, nX + nWidth, nY + kButtonHeight + nMore}, eAct, -1});
    }
}

bool IsSame(const Place& a, const Place& b) { return a.eAct == b.eAct && a.nSeat == b.nSeat; }

void DrawFocus() {
    if (Pad::ActiveDevice() != Pad::kDevicePad || !s.bFocus) {
        return;
    }
    for (const Place& t : s.aPlaces) {
        if (IsSame(t, s.tFocus)) {
            const int nMore = t.eAct == Act::None ? 2 : 4;
            Outline({t.rc.nLeft - nMore, t.rc.nTop + nMore - 2, t.rc.nRight + nMore, t.rc.nBottom - nMore + 2}, 2, 255, 230, 150);
        }
    }
}

// Where the controller starts: the harmless answer, or nowhere (None). Also when its place went away.
void Focus(Act eAct) {
    if (s.bFocus && std::any_of(s.aPlaces.begin(), s.aPlaces.end(), [](const Place& t) { return IsSame(t, s.tFocus); })) {
        return;
    }
    s.tFocus = {{}, eAct, -1};
    s.bFocus = eAct != Act::None;
}

constexpr int kBodyLine = 22;

// The large box in the middle: title, paragraphs, one or two buttons; a third stands above them.
void DrawBox(const Box& t) {
    constexpr int kWidth = 620;
    const int nMiddle = ui::ScreenSizeX / 2;
    const Rect rcText = {nMiddle - kWidth / 2 + 28, 0, nMiddle + kWidth / 2 - 28, 0};
    int nLines = 0;
    for (const Para& tPara : t.aText) {
        nLines += PrintWrapped(kFontText, tPara.nColor, rcText, 0, kBodyLine, true, tPara.sText, false);
    }
    const int nGaps = static_cast<int>(t.aText.size());
    const int nButtons = static_cast<int>(t.aButtons.size());
    const int nHeight = 72 + nLines * kBodyLine + nGaps * 16 + 74 + (nButtons > 2 ? kTouchHeight + 4 : 0);
    const int nTop = std::max(8, (Inv::ScreenSizeY - 80 - nHeight) / 2);
    const Rect rc = {nMiddle - kWidth / 2, nTop, nMiddle + kWidth / 2, nTop + nHeight};
    Ground(rc);
    PrintCentred(kFontTitle, kWhite, nMiddle, nTop + 50, t.sTitle);
    int nBase = nTop + 72 + kBodyLine;
    for (const Para& tPara : t.aText) {
        nBase += PrintWrapped(kFontText, tPara.nColor, rcText, nBase, kBodyLine, true, tPara.sText, true) * kBodyLine + 16;
    }
    const int nY = rc.nBottom - 56;
    for (int i = 0; i < nButtons; i++) {
        if (i == 2) {
            DrawButton(kBlankWide, nMiddle - 136, nY - kTouchHeight - 4, t.aButtons[i].sText, t.aButtons[i].eAct);
            continue;
        }
        const int nX = nButtons == 1 ? nMiddle - 136 : i == 0 ? nMiddle - 272 - 10 : nMiddle + 10;
        DrawButton(kBlankWide, nX, nY, t.aButtons[i].sText, t.aButtons[i].eAct);
    }
    Focus(t.iFocus < 0 ? Act::None : t.aButtons[t.iFocus].eAct);
    DrawFocus();
}

Wide ClassAndLevel(const Seat& t) {
    static constexpr int kClasses[] = {0xfab, 0xfaa, 0xfa9, 0xfa8, 0xfa7, 0x2771, 0x2772};
    Wide aw = Widen("Level " + std::to_string(t.nLevel) + " ");
    if (t.nClass < std::size(kClasses)) {
        aw.pop_back();
        for (const uint16_t* p = D2Lang::StrTable::strtable::GetLocaleString(kClasses[t.nClass]); *p; p++) {
            aw.push_back(*p);
        }
        aw.push_back(0);
    }
    return aw;
}

void DrawSeat(const Seat& t, const Rect& rc) {
    const bool bFree = t.eState == Seat::Free, bChosen = IsWho(t, s.tChosen);
    if (bChosen) {
        Fill(rc, 70, 48, 16, DRAW_LESSTRANSPARENT);
        Outline(rc, 2, 215, 180, 100);
    } else {
        Outline(rc, 1, 90, 70, 36);
    }
    const int nX = rc.nLeft + 14;
    if (bFree) {
        Print(kFontText, kGrey, nX, rc.nTop + 36, std::string("Free"));
        return;
    }
    Print(kFontText, kGold, nX, rc.nTop + 27, Plain(t.sName));
    Print(kFontText, kTan, nX, rc.nTop + 48, ClassAndLevel(t));
    const std::string sNote = SeatNote(t);
    PrintRight(kFontText, sNote == "Not saved" ? kRed : kWhite, rc.nRight - 14, rc.nTop + 36, sNote);
    s.aPlaces.push_back({rc, Act::None, t.nSeat});
}

void DrawHostPanel() {
    const std::vector<Seat> aSeats = Wifi::TheHost().Seats();
    const auto itChosen = std::find_if(aSeats.begin(), aSeats.end(), [](const Seat& t) { return IsWho(t, s.tChosen); });
    if (s.bAskRemove && itChosen != aSeats.end()) {
        DrawBox(RemoveBox(Plain(itChosen->sName), !Wifi::TheHost().Show().sPin.empty()));
        return;
    }
    s.bAskRemove = false;
    const int nLeft = (ui::ScreenSizeX - 736) / 2, nTop = 8;
    const Rect rc = {nLeft, nTop, nLeft + 736, nTop + 500};
    const int nInner = nLeft + 24, nSecond = nInner + 348;
    const Wifi::Shown tShown = Wifi::TheHost().Show();
    Ground(rc);
    PrintCentred(kFontTitle, kWhite, nLeft + 368, nTop + 42, "Wi-Fi game");

    Print(kFontText, kTan, nInner, nTop + 74, std::string("PIN"));
    if (tShown.sPin.empty()) {
        Print(kFontText, kGold, nInner, nTop + 110, std::string("You let each player in"));
    } else {
        int nX = nInner;
        for (const char c : tShown.sPin) {
            const int nCell = tShown.sPin.size() > 4 ? 25 : 36;
            PrintCentred(kFontPin, kWhite, nX + nCell / 2, nTop + 114, std::string(1, c));
            nX += nCell;
        }
        DrawButton(kBlankMedium, nInner + 208, nTop + 78, "New PIN", Act::NewPin);
    }
    Print(kFontText, kTan, nSecond, nTop + 74, std::string(tShown.bAddressOnly ? "Friends must enter this address" : "Address, if the game is not found"));
    const bool bOtherPort = !tShown.sAddress.empty() && tShown.nPort != Wifi::kPort;  // then the guest has to type it too
    Print(kFontText, kGold, nSecond, nTop + 110, tShown.sAddress + (bOtherPort ? ":" + std::to_string(tShown.nPort) : ""));

    const std::string sChosen = itChosen != aSeats.end() && itChosen->eState != Seat::You ? Plain(itChosen->sName) : "";
    for (int i = 0; i < Wifi::kMostPlayers; i++) {
        const int nX = i % 2 ? nSecond : nInner, nY = nTop + 128 + i / 2 * 62;
        const auto it = std::find_if(aSeats.begin(), aSeats.end(), [i](const Seat& t) { return t.nSeat == i; });
        const Seat t = it == aSeats.end() ? Seat{} : *it;
        DrawSeat(t, {nX, nY, nX + 340, nY + 58});
    }

    const bool bAsks = itChosen != aSeats.end() && itChosen->eState == Seat::Asks;
    std::string sHint = sChosen.empty() ? "Choose a player to remove." : "";
    if (bAsks) {
        sHint = sChosen + " wants to join.";
    } else if (tShown.bFull) {
        sHint = "The game is full.";
    } else if (tShown.bClosed) {
        sHint = "Nobody else can join.";
    }
    Print(kFontText, kTan, nInner, nTop + 418, sHint);
    DrawButton(kBlankWide, nInner + 416, nTop + 394, CopyLabel(), Act::Copy);
    const int nY = nTop + 448;
    if (bAsks) {
        DrawButton(kBlankWide, nInner, nY, "Let in", Act::LetIn);
        DrawButton(kBlankWide, nInner + 280, nY, "Refuse", Act::Refuse);
    } else {
        DrawButton(kBlankWide, nInner, nY, sChosen.empty() ? "Remove" : "Remove " + sChosen, Act::Remove, !sChosen.empty());
        DrawButton(kBlankWide, nInner + 280, nY, tShown.bClosed ? "Let players in" : "No more players", Act::NoMore);
    }
    DrawButton(kBlankMedium, nInner + 560, nY, "Return", Act::Return);
    Focus(Act::Return);
    DrawFocus();
}

void DrawGuestPanel() {
    Wifi::Game tGame;
    const bool bJoined = Wifi::TheGuest().Joined(&tGame);
    Box t;
    t.sTitle = "Wi-Fi game";
    t.aText = {{"You are in *" + s.sHost + "*'s game.", kWhite}, {SaveLine(), kWhite}};
    if (bJoined) {
        t.aText.push_back({Count(tGame.nPlayers, "player", "players") + " of " + std::to_string(tGame.nMaxPlayers), kTan});
    }
    t.aButtons = {{CopyLabel(), Act::Copy}, {"Return", Act::Return}};
    t.iFocus = 1;
    DrawBox(t);
}

// Over the top of the picture; the world stays in play below it.
bool DrawStrip() {
    const std::vector<Seat> aSeats = Wifi::TheHost().Seats();
    const auto it = std::find_if(aSeats.begin(), aSeats.end(), [](const Seat& t) { return t.eState == Seat::Asks; });
    if (it == aSeats.end()) {
        return false;
    }
    const int nLeft = (ui::ScreenSizeX - 660) / 2, nTop = 8;
    const Rect rc = {nLeft, nTop, nLeft + 660, nTop + 164};
    Ground(rc);
    const Rect rcText = {nLeft + 20, 0, nLeft + 356, 0};
    const int nLines = PrintWrapped(kFontText, kWhite, rcText, nTop + 36, kBodyLine, false, "Someone calls themselves *" + Plain(it->sName) + "* and wants to join.", true);
    Print(kFontText, kTan, rcText.nLeft, nTop + 36 + nLines * kBodyLine, ClassAndLevel(*it));
    Print(kFontText, kTan, rcText.nLeft, nTop + 148, "Refused by itself in " + std::to_string(it->nSecondsLeft) + " s.");
    const int nX = nLeft + 370;
    DrawButton(kBlankWide, nX, nTop + 14, "Let in", Act::LetIn);
    DrawButton(kBlankWide, nX, nTop + 64, "Refuse", Act::Refuse);
    DrawButton(kBlankWide, nX, nTop + 114, "No more requests", Act::NoRequests);
    return true;
}

// ---- answers ----

// No seat: nobody asks.
Who NextAsker() {
    for (const Seat& t : Wifi::TheHost().Seats()) {
        if (t.eState == Seat::Asks) {
            return {t.nSeat, t.sName, t.nAsk};
        }
    }
    return {};
}

std::string PhoneModel() {
#if defined(__ANDROID__)
    char sz[PROP_VALUE_MAX] = "";
    __system_property_get("ro.product.model", sz);
    return sz;
#else
    return "PC";
#endif
}

std::string PhoneSystem() {
#if defined(__ANDROID__)
    char sz[PROP_VALUE_MAX] = "";
    __system_property_get("ro.build.version.release", sz);
    return std::string("Android ") + sz;
#else
    return "Linux";
#endif
}

void Say(const std::string& sText, bool bWeak = false) {
    constexpr int64_t kWeakMs = std::chrono::milliseconds(Wifi::kLostAfter - Wifi::kWeakAfter).count();
    const int64_t nMs = bWeak ? kWeakMs : kNoticeMs;
    s.aNotices.erase(std::remove_if(s.aNotices.begin(), s.aNotices.end(), [](const Notice& t) { return t.bWeak; }), s.aNotices.end());
    for (Notice& t : s.aNotices) {
        if (t.sText == sText) {
            t.nLeftMs = nMs;
            return;
        }
    }
    s.aNotices.push_back({sText, nMs, bWeak});
}

void CopyReport() {
    const Wifi::Facts tFacts = Wifi::Report();
    PhoneFacts tPhone = {PhoneModel(), PhoneSystem(), "Diablo II"};
    if (!tFacts.sPatchSha.empty()) {
        const PhoneSetup::KnownPatch* ptKnown = PhoneSetup::FindKnownPatch(tFacts.sPatchSha);
        tPhone.sGame = ptKnown ? ptKnown->szName : "a mod that D2Pocket does not know";
    }
    std::string sText = ReportText(tFacts, tPhone);
    D2Win::Src::D2WinEditBox::SetClipboardText(sText.data());
}

// Only whom the player has seen: not the next one in the same seat.
void Admit(bool bYes) {
    const Who& tWho = s.nShown == kShownStrip ? s.tShown : s.tChosen;
    const std::vector<Seat> aSeats = Wifi::TheHost().Seats();
    if (std::any_of(aSeats.begin(), aSeats.end(), [&tWho](const Seat& t) { return t.eState == Seat::Asks && IsWho(t, tWho); })) {
        Wifi::TheHost().Admit(tWho.nSeat, bYes, tWho.nAsk);
    }
}

void RemoveChosen() {
    const std::vector<Seat> aSeats = Wifi::TheHost().Seats();
    if (std::any_of(aSeats.begin(), aSeats.end(), [](const Seat& t) { return IsWho(t, s.tChosen); })) {
        Wifi::TheHost().Remove(s.tChosen.nSeat);
    }
}

void Do(const Place& t) {
    Wifi::Host& tHost = Wifi::TheHost();
#if D2_WIFI_STAND_IN
    fprintf(stderr, "wifiboxes: answer act %d seat %d after %d ms\n", static_cast<int>(t.eAct), t.nSeat, static_cast<int>(Pad::NowMs() - s.nShownMs));
#endif
    switch (t.eAct) {
    case Act::None:
        for (const Seat& tSeat : tHost.Seats()) {
            if (tSeat.nSeat == t.nSeat) {
                s.tChosen = {tSeat.nSeat, tSeat.sName, tSeat.nAsk};
            }
        }
        break;
    case Act::Return: s.bPanel = false; break;
    case Act::Remove: s.bAskRemove = true; break;
    case Act::RemoveYes: RemoveChosen(); [[fallthrough]];
    case Act::RemoveNo:
        s.bAskRemove = false;
        s.tChosen = {};
        break;
    case Act::NoMore: tHost.SetClosed(!tHost.Show().bClosed); break;
    case Act::NewPin: tHost.NewPin(); break;
    case Act::Copy:
        CopyReport();
        s.nCopiedMs = Pad::NowMs();
        break;
    case Act::LetIn: Admit(true); break;
    case Act::Refuse: Admit(false); break;
    case Act::NoRequests: tHost.SetClosed(true); break;
    case Act::EndForAll:
        s.bAskLeave = false;
        s.bLeave = true;
        break;
    case Act::GoOn: s.bAskLeave = false; break;
    case Act::SaveAndLeave: s.bLeave = true; break;
    case Act::JoinAgain: D2Launch::Src::WifiScreens::JoinAgain(); [[fallthrough]];
    case Act::TitleMenu: s.bAnswered = true; break;
    case Act::DontWait:
        if (s.bHost) {
            tHost.DontWait();
        } else {
            s.bGaveUp = true;
        }
        break;
    }
}

// Escape, Back and B: the harmless answer, or nothing where there is none.
void Back() {
    switch (s.nShown) {
    case kShownPanel: s.bPanel = false; break;
    case kShownRemove: Do({{}, Act::RemoveNo, -1}); break;
    case kShownAskLeave: s.bAskLeave = false; break;
    default: break;
    }
}

// ---- the gate's news ----

SaveState OwnSave(SaveInfo* ptSave) {
    if (!s.bHost) {
        *ptSave = Wifi::TheGuest().LastSave();
    } else {
        for (const Seat& t : s.aSeats) {
            if (t.eState == Seat::You) {
                *ptSave = t.tSave;
            }
        }
    }
    return ptSave->eState;
}

void NoteSave() {
    SaveInfo t;
    if (OwnSave(&t) == SaveState::None) {
        return;
    }
    const bool bNew = t.eState != s.tSave.eState;
    s.tSave = t;
    s.nWritten = t.nWritten ? time(nullptr) - t.nSecondsAgo : 0;
    if (!bNew || t.eState == SaveState::Written || IsSaving(t.eState)) {
        return;
    }
    if (s.bHost && t.eState == SaveState::WriteFailed) {
        Say("Your phone can't save. Nobody's progress is saved until it can.");
    } else if (s.bHost && (t.eState == SaveState::HostIsFull || t.eState == SaveState::NoSpace)) {
        Say("Your phone is full. Nobody's progress is saved until there is space.");
    } else if (!s.bHost || t.eState != SaveState::KeptForLater) {  // the host's own is on its disk
        Say(SaveLine() + (t.eState == SaveState::HostIsFull ? " Trading is off until it can save again." : ""));
    }
}

void ReadGuest() {
    Wifi::Game tGame;
    if (Wifi::TheGuest().Joined(&tGame)) {
        s.sHost = Plain(tGame.sHost);
    }
    NoteSave();
    Event eEvent;
    std::string sWho;
    while (Wifi::TheGuest().Next(&eEvent, &sWho)) {
        Final eFinal = Final::None;
        switch (eEvent) {
        case Event::HostAway: s.bAway = true; break;
        case Event::HostBack:
            s.bAway = false;
            Say(s.sHost + " is back.");
            break;
        case Event::LeftApp: Say(Plain(sWho) + " has left the app."); break;
        case Event::Weak: Say("The connection is weak ...", true); break;
        case Event::Lost: eFinal = Final::Lost; break;
        case Event::Removed: eFinal = Final::Removed; break;
        case Event::CantLoad: eFinal = Final::CantLoad; break;
        case Event::BadSave: eFinal = Final::BadSave; break;
        case Event::Ended: eFinal = s.bAway ? Final::NotBack : Final::Ended; break;
        default: break;
        }
        if (eFinal != Final::None && s.bLeaving) {
            s.bGaveUp |= eFinal == Final::Lost;
        } else if (eFinal != Final::None) {
            s.eFinal = eFinal;
        }
    }
}

const Seat* FindSeat(const std::vector<Seat>& aSeats, int nSeat) {
    const auto it = std::find_if(aSeats.begin(), aSeats.end(), [nSeat](const Seat& t) { return t.nSeat == nSeat; });
    return it == aSeats.end() ? nullptr : &*it;
}

void ReadHost() {
    if (!std::exchange(s.bToldOpen, true)) {
        Say(OpenedText(Wifi::TheHost().Show().sPin));
    }
    std::vector<Seat> aSeats = Wifi::TheHost().Seats();
    // After the end the seats go free, and the last box still tells who was saved.
    if (std::any_of(aSeats.begin(), aSeats.end(), [](const Seat& t) { return t.eState != Seat::Free; })) {
        for (const Seat& t : aSeats) {
            const Seat* ptOld = FindSeat(s.aSeats, t.nSeat);
            if (ptOld && ptOld->eState == Seat::Playing && t.eState == Seat::Weak) {
                Say(Plain(t.sName) + "'s connection is weak ...", true);
            } else if (ptOld && ptOld->eState != Seat::Away && t.eState == Seat::Away) {
                Say(Plain(t.sName) + " has left the app.");
            }
        }
        s.aSeats = std::move(aSeats);
    }
    NoteSave();
    Event eEvent;
    int nSeat;
    while (Wifi::TheHost().Next(&eEvent, &nSeat)) {
        switch (eEvent) {
        case Event::Left:
            if (nSeat == s.tChosen.nSeat) {
                s.tChosen = {};
            }
            break;
        case Event::PinIsLonger: Say("Someone tried many PINs. New PIN: " + SpacedPin(Wifi::TheHost().Show().sPin) + "."); break;
        case Event::PinsUsedUp: Say("Someone tried many PINs, so this one is closed. Make a new one in the game menu, under Wi-Fi game."); break;
        case Event::HostIsFull: Say("Your phone is full. Nobody's progress is saved until there is space."); break;
        case Event::Ended:
            if (!s.bLeave && !s.bEnded) {
                s.eFinal = Final::Closed;
            }
            break;
        default: break;
        }
    }
    int nSaved, nAll;
    if (s.eFinal == Final::Closed && !s.bKeptRead && !Wifi::TheHost().IsClosing(&nSaved, &nAll)) {
        s.bKeptRead = true;
        std::vector<Wifi::Undelivered> aKept;
        const std::string sGame = ::Win32Posix::ModId();
        Wifi::ListUndelivered(&aKept, &sGame);
        for (const Wifi::Undelivered& t : aKept) {
            const std::string sName = Plain(t.sCharacter);
            if (std::none_of(s.aSeats.begin(), s.aSeats.end(), [&](const Seat& tSeat) { return tSeat.eState != Seat::Free && Plain(tSeat.sName) == sName; }) &&
                std::find(s.asGoneKept.begin(), s.asGoneKept.end(), sName) == s.asGoneKept.end()) {
                s.asGoneKept.push_back(sName);
            }
        }
    }
}

// A trade or the stash was closed: a save that begins now is this player's own doing, and gets a mark until it is done.
void StepMark(uint64_t nNowMs) {
    const bool bStash = ui::GetUIFlag(UI_STASH) != 0, bTrade = ui::GetUIFlag(UI_MPTRADE) != 0;
    if ((s.bStashOpen && !bStash) || (s.bTradeOpen && !bTrade)) {
        s.nMarkUntilMs = nNowMs + 2 * std::chrono::milliseconds(Wifi::kSavesBecomeOne).count();
    }
    s.bStashOpen = bStash;
    s.bTradeOpen = bTrade;
    s.bMark = IsSaving(s.tSave.eState) && (s.bMark || nNowMs < s.nMarkUntilMs);
}

void ReadNews() {
    if (s.bHost) {
        ReadHost();
    } else {
        ReadGuest();
    }
    if (s.bLeaving) {
        const SaveState eState = Wifi::TheGuest().WaitSave(s.nAsk, 0);
        s.tSave.eState = eState;
        if (s.bGaveUp) {
            s.bLate = eState != SaveState::None && !IsSaving(eState);
            return;
        }
        s.bAnswered |= eState == SaveState::Written;  // None too is news: nothing of this game was saved
        s.bGaveUp = IsSaving(eState) && Pad::NowMs() - s.nLeftMs >= static_cast<uint64_t>(std::chrono::milliseconds(Wifi::kEndWaitsForSaves).count());
    }
}

// ---- what is on the screen ----

bool IsBox(int nShown) { return nShown != kShownNone && nShown != kShownStrip; }

// The world stands still, or is gone: the potions are of no use.
bool IsStill(int nShown) { return nShown == kShownAway || nShown == kShownFinal || nShown == kShownLeaving || nShown == kShownClosing; }

int WhatToShow() {
    int nSaved, nAll;
    if (s.bHost && s.bEnded && Wifi::TheHost().IsClosing(&nSaved, &nAll)) {
        return kShownClosing;
    }
    if (s.eFinal != Final::None) {
        return s.bAnswered ? kShownNone : kShownFinal;
    }
    if (s.bEnded) {
        return s.bLeaving && !s.bAnswered ? kShownLeaving : kShownNone;
    }
    if (s.bLeave) {
        return kShownNone;
    }
    if (s.bAskLeave) {
        return kShownAskLeave;
    }
    if (s.bAway) {
        return kShownAway;
    }
    if (s.bPanel) {
        return s.bAskRemove ? kShownRemove : kShownPanel;
    }
    return s.bHost && NextAsker().nSeat >= 0 ? kShownStrip : kShownNone;
}

// Something new must not be answered by a finger that was there before it.
bool IsNew() { return Pad::NowMs() < s.nShownMs + Pad::kNewScreenMs; }

void DrawNotices(int nTop) {
    const uint64_t nNowMs = Pad::NowMs();
    const int64_t nSince = std::min<int64_t>(static_cast<int64_t>(nNowMs - s.nDrawnMs), 100);
    s.nDrawnMs = nNowMs;
    const int nMiddle = ui::ScreenSizeX / 2;
    const Rect rcText = {nMiddle - 270, 0, nMiddle + 270, 0};
    if (!s.aNotices.empty()) {
        Notice& t = s.aNotices.front();
        const int nLines = PrintWrapped(kFontText, kWhite, rcText, 0, kBodyLine, true, t.sText, false);
        const Rect rc = {nMiddle - 284, nTop, nMiddle + 284, nTop + 12 + nLines * kBodyLine};
        Fill(rc, 0, 0, 0, DRAW_LESSTRANSPARENT);
        PrintWrapped(kFontText, kWhite, rcText, nTop + 22, kBodyLine, true, t.sText, true);
        nTop = rc.nBottom + 4;
        t.nLeftMs -= nSince;
        if (t.nLeftMs <= 0) {
            s.aNotices.erase(s.aNotices.begin());
        }
    }
    if (s.bMark) {
        PrintCentred(kFontText, kTan, nMiddle, nTop + 18, "Saving ...");
    }
}

void Listen(bool bOn);

void DrawShown() {
    const int nShown = WhatToShow();
    const Who tWho = nShown == kShownStrip || nShown == kShownPanel ? NextAsker() : Who{};
    const bool bOther = nShown == kShownStrip && (tWho.nSeat != s.tShown.nSeat || tWho.sName != s.tShown.sName || tWho.nAsk != s.tShown.nAsk);
    if (nShown != s.nShown || bOther) {
        s.nShown = nShown;
        s.tShown = tWho;
        s.nShownMs = Pad::NowMs();
        s.bFocus = false;
        s.bDown = false;
        s.bStickFree = false;
        if (nShown == kShownPanel && tWho.nSeat >= 0) {
            s.tChosen = tWho;  // the strip's question, for a controller
        }
    }
    s.aPlaces.clear();
    s.rcCover = {};
    int nTop = 8;
    switch (nShown) {
    case kShownPanel:
    case kShownRemove:
        if (s.bHost) {
            DrawHostPanel();
        } else {
            DrawGuestPanel();
        }
        break;
    case kShownAskLeave: DrawBox(AskLeaveBox()); break;
    case kShownFinal: DrawBox(FinalBox()); break;
    case kShownLeaving: DrawBox(LeavingBox()); break;
    case kShownAway: DrawBox(AwayBox()); break;
    case kShownStrip:
        DrawStrip();
        nTop = s.rcCover.nBottom + 4;
        break;
    case kShownClosing: {
        int nSaved = 0, nAll = 0;
        Wifi::TheHost().IsClosing(&nSaved, &nAll);
        DrawBox(ClosingBox(nSaved, nAll));
        break;
    }
    default: FreeBlanks(); break;
    }
    if (!IsBox(nShown)) {
        DrawNotices(nTop);
    }
    Listen(nShown != kShownNone);
}

// ---- the pointer and the keys: a mouse, a finger or a pad, which all end as the game's messages ----

// The potions are still usable: a finger's tap on the belt drinks, which Tap does.
bool KeepsBelt() { return IsOpen() && !IsStill(s.nShown); }

// The game's own click there takes the potion into the hand; a finger drinks it, as it does without a box.
int BeltAt(int nX, int nY) {
    Pad::SnapItem aBoxes[16];
    const int nBoxes = KeepsBelt() && Pad::ActiveDevice() == Pad::kDeviceTouch ? Panel::PadListBeltBoxes(aBoxes, 16) : 0;
    for (int i = 0; i < nBoxes; i++) {
        const Pad::PadRect& rc = aBoxes[i].rc;
        if (aBoxes[i].nId < 4 && nX >= rc.nLeft && nX < rc.nRight && nY >= rc.nTop && nY < rc.nBottom) {
            return aBoxes[i].nId;
        }
    }
    return -1;
}

int PlaceAt(int nX, int nY) {
    for (size_t i = 0; i < s.aPlaces.size(); i++) {
        const Rect& rc = s.aPlaces[i].rc;
        if (nX >= rc.nLeft && nX < rc.nRight && nY >= rc.nTop && nY < rc.nBottom) {
            return static_cast<int>(i);
        }
    }
    return -1;
}

// In game pixels: ours, and not the world's. The strip takes none in its first half second.
bool TakesTap(int nX, int nY) {
    if (!s.bOurs || s.nShown == kShownNone) {
        return false;
    }
    const Rect& rc = s.rcCover;
    const bool bOnIt = nX >= rc.nLeft && nX < rc.nRight && nY >= rc.nTop && nY < rc.nBottom;
    if (s.nShown == kShownStrip) {
        return bOnIt && !IsNew();
    }
    return bOnIt || IsStill(s.nShown) || nY < Inv::ScreenSizeY - 0x2f;
}

enum TapPhase { kTapDown, kTapUp, kTapCancel };

// True: ours.
bool Tap(TapPhase ePhase, int nX, int nY) {
    if (ePhase == kTapDown) {
        s.bTaken = TakesTap(nX, nY);
        s.nBelt = s.bTaken ? -1 : BeltAt(nX, nY);
        if (s.nBelt >= 0) {
            s.bTaken = true;
        }
        const int i = s.bTaken && s.nBelt < 0 && !IsNew() ? PlaceAt(nX, nY) : -1;
        s.bDown = i >= 0;
        if (s.bDown) {
            s.tDown = s.aPlaces[i];
        }
        return s.bTaken;
    }
    if (s.nBelt >= 0 && ePhase == kTapUp && s.nBelt == BeltAt(nX, nY)) {
        Panel::PadUseBelt(s.nBelt, FALSE);
    }
    s.nBelt = -1;
    const int i = s.bDown && ePhase == kTapUp ? PlaceAt(nX, nY) : -1;
    s.bDown = false;
    if (i >= 0 && IsSame(s.aPlaces[i], s.tDown)) {
        Do(s.tDown);
    }
    return std::exchange(s.bTaken, false);
}

void Take(D2UIMouseMsgStrc* pMsg) {
    pMsg->bHandled = 1;
    pMsg->dwResult = 0;
    Storm::SMsgBreakHandlerChain(pMsg);
}

void OnTap(D2UIMouseMsgStrc* pMsg, TapPhase ePhase) {
    if (Tap(ePhase, pMsg->uLParam.sMousePos.nMouseX, pMsg->uLParam.sMousePos.nMouseY)) {
        Take(pMsg);
    }
}

void __stdcall OnDown(D2UIMouseMsgStrc* pMsg) { OnTap(pMsg, kTapDown); }
void __stdcall OnUp(D2UIMouseMsgStrc* pMsg) { OnTap(pMsg, pMsg->nWParam & Pad::kOwnCancelFlag ? kTapCancel : kTapUp); }

void __stdcall OnRight(D2UIMouseMsgStrc* pMsg) {
    if (TakesTap(pMsg->uLParam.sMousePos.nMouseX, pMsg->uLParam.sMousePos.nMouseY)) {
        if (Pad::ActiveDevice() == Pad::kDeviceTouch) {  // a finger's long press is a tap here
            Tap(kTapDown, pMsg->uLParam.sMousePos.nMouseX, pMsg->uLParam.sMousePos.nMouseY);
            Tap(kTapUp, pMsg->uLParam.sMousePos.nMouseX, pMsg->uLParam.sMousePos.nMouseY);
        }
        Take(pMsg);
    }
}

// The game's commands hang on the message, its panels on the key, and both are asked: one goes back, the other only takes it.
void __stdcall OnKey(D2UIMouseMsgStrc* pMsg) {
    if (pMsg->nWParam == 0x1b && IsOpen()) {
        Take(pMsg);
        Back();
    }
}

void __stdcall OnEscape(D2UIMouseMsgStrc* pMsg) {
    if (IsOpen()) {
        Take(pMsg);
    }
}

D2UIFlagInitStrc s_aHandlers[] = {
    {0, 0x201, &OnDown},
    {0, 0x202, &OnUp},
    {0, 0x204, &OnRight},
    {0, 0x100, &OnKey},
    {3, 0x1b, &OnEscape},
};

void Listen(bool bOn) {
    if (bOn == s.bHandlers) {
        return;
    }
    s.bHandlers = bOn;
    s.bDown = s.bTaken = false;
    (bOn ? _Message::RegisterEventHandlerBatch : _Message::UnregisterEventHandlerBatch)(D2gfx::D2GFX::GetHwnd(), s_aHandlers, static_cast<int32_t>(std::size(s_aHandlers)));
}

void MoveFocus(Pad::Direction eDirection) {
    if (!s.bFocus) {
        // A press meant for the world before the box came is no choice yet.
        if (!IsNew() && !s.aPlaces.empty()) {
            s.tFocus = s.aPlaces.front();
            s.bFocus = true;
        }
        return;
    }
    std::vector<Pad::SnapItem> aItems;
    float fX = 0.0f, fY = 0.0f;
    for (const Place& t : s.aPlaces) {
        aItems.push_back({{t.rc.nLeft, t.rc.nTop, t.rc.nRight, t.rc.nBottom}, Pad::kSnapButton, static_cast<int>(aItems.size())});
        if (IsSame(t, s.tFocus)) {
            fX = 0.5f * static_cast<float>(t.rc.nLeft + t.rc.nRight);
            fY = 0.5f * static_cast<float>(t.rc.nTop + t.rc.nBottom);
        }
    }
    const int i = Pad::FindSnap(aItems.data(), static_cast<int>(aItems.size()), fX, fY, eDirection);
    if (i >= 0) {
        s.tFocus = s.aPlaces[i];
    }
}

// Nothing more to show: our handlers and pictures go, and a guest's gate is told.
void PutAway() {
    Listen(false);
    FreeBlanks();
    if (!s.bHost && !s.bGateLeft) {
        s.bGateLeft = true;
        Wifi::TheGuest().Leave();
    }
    s.bOurs = false;  // the next game can be refused before its Begin
}

#if D2_WIFI_STAND_IN
// D2_WIFI_KEYS names a file: U D L R A B are the controller's, S its stick with the pointer on the first button, P opens the panel. Read on as the file grows.
void StepTestKeys() {
    static const char* s_szFile = getenv("D2_WIFI_KEYS");
    static long s_nRead;
    FILE* pFile = s_szFile ? fopen(s_szFile, "r") : nullptr;
    if (!pFile) {
        return;
    }
    fseek(pFile, s_nRead, SEEK_SET);
    const int c = fgetc(pFile);
    fclose(pFile);
    if (c == EOF) {
        return;
    }
    s_nRead++;
    static constexpr struct {
        char c;
        Pad::Command eCommand;
    } kKeys[] = {{'U', Pad::kCmdMenuUp}, {'D', Pad::kCmdMenuDown}, {'L', Pad::kCmdMenuLeft}, {'R', Pad::kCmdMenuRight}, {'A', Pad::kCmdMenuSelect}, {'B', Pad::kCmdMenuBack}, {'S', Pad::kNoCommand}};
    if (c == 'P') {
        OpenPanel();
    }
    for (const auto& t : kKeys) {
        if (t.c == c) {
            Pad::NoteDeviceUse(Pad::kDevicePad);
            Pad::Intent tIntent = {};
            tIntent.eDevice = Pad::kDevicePad;
            if (c != 'S') {
                tIntent.nPressed = Pad::CommandBit(t.eCommand);
            } else if (!s.aPlaces.empty()) {
                const Rect& rc = s.aPlaces.front().rc;
                Pad::SetPointer(static_cast<float>(rc.nLeft + rc.nRight) / 2, static_cast<float>(rc.nTop + rc.nBottom) / 2);
                tIntent.fMoveX = 0.01f;
            }
            fprintf(stderr, "wifiboxes: key %c open %d act %d seat %d belt %d\n", c, StepPad(tIntent, Pad::NowMs()), s.bFocus ? static_cast<int>(s.tFocus.eAct) : -1, s.tFocus.nSeat, KeepsBelt());
        }
    }
}
#endif

}  // namespace

// ---- for the game's input ----

bool IsOpen() { return s.bOurs && IsBox(s.nShown); }

uint64_t ScreenNumber() { return IsOpen() ? static_cast<uint64_t>(s.nShown) * 0x9E3779B97F4A7C15 : 0; }

bool StepPad(const Pad::Intent& tIntent, uint64_t nNowMs) {
    if (!IsOpen()) {
        return false;
    }
    static constexpr struct {
        Pad::Command eCommand;
        Pad::Direction eDirection;
    } kWays[] = {{Pad::kCmdMenuUp, Pad::kDirUp}, {Pad::kCmdMenuDown, Pad::kDirDown}, {Pad::kCmdMenuLeft, Pad::kDirLeft}, {Pad::kCmdMenuRight, Pad::kDirRight}};
    for (const auto& tWay : kWays) {
        if (Pad::IsPressed(tIntent, tWay.eCommand)) {
            MoveFocus(tWay.eDirection);
        }
    }
    Pad::StepPointer(tIntent.fMoveX, tIntent.fMoveY, nNowMs);
    const bool bMoves = tIntent.fMoveX != 0.0f || tIntent.fMoveY != 0.0f;
    s.bStickFree |= !bMoves;
    if (bMoves && s.bStickFree) {
        float fX, fY;
        Pad::GetPointer(&fX, &fY);
        const int i = PlaceAt(static_cast<int>(fX), static_cast<int>(fY));
        if (i >= 0) {
            s.tFocus = s.aPlaces[i];
            s.bFocus = true;
        }
    }
    if (IsNew()) {
        return true;
    }
    if (Pad::IsPressed(tIntent, Pad::kCmdMenuSelect)) {
        for (const Place& t : std::vector<Place>(s.aPlaces)) {
            if (s.bFocus && IsSame(t, s.tFocus)) {
                Do(t);
            }
        }
    } else if (Pad::IsPressed(tIntent, Pad::kCmdMenuBack) || Pad::IsPressed(tIntent, Pad::kCmdMenuClose)) {
        Back();
    }
    return true;
}

// ---- the game loop ----

bool Begin() {
    Listen(false);
    FreeBlanks();
    s = State();
    const Wifi::Role eRole = Wifi::Now();
    s.bOurs = eRole != Wifi::Role::None;
    s.bHost = eRole == Wifi::Role::Host;
    s.sMe = Plain(ClientModeInGame::D2IniData_client->szNAME);
    s.sHost = "The host";
#if D2_WIFI_STAND_IN
    if (getenv("D2_WIFI_OLD_WAY")) {
        return false;  // over the old TCP/IP, which has no gate to bring the character
    }
#endif
    return s.bOurs;
}

bool IsOurs() { return s.bOurs; }

void Frame() {
    if (!s.bOurs) {
        return;
    }
#if D2_WIFI_STAND_IN
    StepTestKeys();
#endif
    ReadNews();
    StepMark(Pad::NowMs());
}

bool AsksToLeave() { return s.bOurs && s.bAskLeave; }

bool AskToLeave() {
    if (!s.bOurs || !s.bHost || s.bAskLeave || s.bLeave || s.eFinal != Final::None || OthersPlaying() == 0) {
        s.bAskLeave = false;
        return false;
    }
    s.bPanel = false;
    s.bAskLeave = true;
    return true;
}

Way WayOut(bool bConnected, bool bWorld) {
    if (s.eFinal != Final::None) {
        return s.bAnswered || !bWorld ? Way::Out : Way::Stay;
    }
    if (s.bLeave) {
        return Way::Leave;
    }
    if (bConnected) {
        s.nGoneMs = 0;
        return Way::Stay;
    }
    // The reason can come a moment after the end.
    const uint64_t nNowMs = Pad::NowMs();
    if (!s.nGoneMs) {
        s.nGoneMs = nNowMs;
    }
    if (nNowMs - s.nGoneMs < Pad::kNewScreenMs) {
        return Way::Stay;
    }
    if (s.bHost) {
        return Way::Out;
    }
    s.eFinal = Final::Lost;
    return Way::Stay;
}

void EndGame(bool bChosen) {
    if (!s.bOurs || s.bEnded) {
        return;
    }
    ReadNews();
    s.bEnded = true;
    s.bPanel = s.bAskLeave = false;
    s.bMark = false;
    if (s.bHost) {
        Wifi::TheHost().Close(Event::Ended);
    } else if (s.eFinal == Final::None && bChosen) {
        s.nAsk = Wifi::TheGuest().AskSave();
        s.bLeaving = s.nAsk != 0;
        s.nLeftMs = Pad::NowMs();
        ReadNews();
    } else if (s.eFinal == Final::None) {
        s.eFinal = Final::Lost;
    }
    if (WhatToShow() == kShownNone) {
        PutAway();
    }
}

bool HasEndScreen() { return s.bOurs && WhatToShow() != kShownNone; }

uint32_t __stdcall StepEndScreen(uint32_t nTurn) {
    ReadNews();
#if D2_WIFI_STAND_IN
    StepTestKeys();
#endif
    Pad::SetTouchScreen(ScreenNumber());
    Pad::Intent tIntent;
    const uint64_t nNowMs = Pad::NowMs();
    Pad::ReadIntent(Pad::kContextMenu, nNowMs, &tIntent);
    StepPad(tIntent, nNowMs);
    if (D2gfx::D2GFX::BeginScene(1, 0, 0, 0)) {
        D2Win::Src::D2WinPalette::DrawSetOrReloadPalleteMain();
        Fill({0, 0, ui::ScreenSizeX, Inv::ScreenSizeY}, 0, 0, 0, DRAW_SOLID);
        DrawShown();
        Cursor::DrawCursor();
        D2gfx::D2GFX::EndScene();
    }
    if (WhatToShow() != kShownNone) {
        return 0;
    }
    PutAway();
    Pad::ReleasePointer();
    Pad::ResetTouch();
    Pad::ResetPad();
    return 1;
}

void Draw() {
    if (s.bOurs) {
        DrawShown();
    }
}

void OpenPanel() { s.bPanel = s.bOurs; }

}  // namespace D2Client::UI::WifiBoxes

#endif  // D2_WIFI_PLAY
