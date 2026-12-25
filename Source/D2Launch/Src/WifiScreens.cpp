// Wi-Fi play: the title screens (WifiScreens.h). In 800x600, as the title menu; drawn with the game's own pictures.
#include "Source/D2Headers/d2_platform.h"
#if D2_WIFI_PLAY

#include "Source/D2Launch/Src/WifiScreens.h"

#include <errno.h>
#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <memory>
#include <mutex>
#include <new>
#include <set>
#include <stdexcept>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include "Source/D2Lang/D2Lang.h"
#include "Source/D2Launch/D2Launch.globals.h"
#include "Source/D2Launch/Launcher.h"
#include "Source/D2Launch/Src/MainMenus.data.h"
#include "Source/D2Launch/Src/MainMenus.h"
#include "Source/D2Launch/Src/WifiWords.h"
#include "Source/D2Client/D2GfxDataStrc.h"
#include "Source/D2Client/D2IniConfigStrc.h"
#include "Source/D2Launch/Src/CharSel.h"
#include "Source/D2Multi/Src/ChatDlg.h"
#include "Source/D2Win/D2Win.h"
#include "Source/D2Win/Src/D2WinButton.h"
#include "Source/D2Win/Src/D2WinFont.h"
#include "Source/D2gfx/D2gfx.public.h"
#include "Source/D2gfx/Src/D2GFX.h"
#include "Source/Fog/Fog.h"
#include "Source/Fog/Save.h"
#include "Source/Storm/Source/SReg.h"
#include "Source/StormMac/Win32Posix/Phone.h"
#include "Source/StormMac/Win32Posix/PhoneSetupInternal.h"
#include "Source/StormMac/Win32Posix/StashFile.h"
#include "Source/StormMac/Win32Posix/WifiDevice.h"
#include "Source/StormMac/Win32Posix/WifiLimits.h"
#include "Source/StormMac/Win32Posix/WifiPlay.h"
#include "Source/StormMac/Win32Posix/WifiStash.h"
#include "Source/StormMac/Win32Posix/Win32PosixPad.h"


namespace Win32Posix { const std::string& ModId(); }  // its header clashes with d2_platform.h

namespace D2Launch::Src::WifiScreens {

namespace {

namespace Wifi = Win32Posix::Wifi;
namespace Pad = Win32Posix::Pad;
using WifiWords::Words;
using Wifi::Collected;
using Wifi::Entry;
using Wifi::Verdict;

int64_t NowMs() {
    return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

// ---- drawing ----

enum Font { kTitleFont = 2, kTextFont = 5, kButtonFont = 9 };
enum Color { kWhite = 0, kRed = 1, kGreen = 2, kGold = 7, kGrey = 5 };
enum Align { kLeft, kCenter, kRight };

struct Box {
    int nX, nY, nWidth, nHeight;  // the upper left corner
};

std::vector<uint16_t> Wide(const std::string& sText) {
    std::vector<uint16_t> aText(sText.size() + 1);
    D2Lang::toUnicode(aText.data(), const_cast<char*>(sText.c_str()), int32_t(aText.size()));
    // 0xFF begins a colour code: a player's name must not carry one.
    std::replace_if(aText.begin(), aText.end() - 1, [](uint16_t c) { return c && (c < ' ' || c == 0xff); }, uint16_t('?'));
    return aText;
}

int TextWidth(int nFont, const std::string& sText) {
    D2Win::Src::D2WinFont::SetAndReturnLastFont(nFont);
    return D2Win::Src::D2WinFont::DrawText0(Wide(sText).data());
}

// nX is the left end, the middle or the right end; nY the upper edge of the line.
void DrawLine(int nX, int nY, Font eFont, Color eColor, Align eAlign, const std::string& sText) {
    D2Win::Src::D2WinFont::SetAndReturnLastFont(eFont);
    std::vector<uint16_t> aText = Wide(sText);
    const int nWidth = D2Win::Src::D2WinFont::DrawText0(aText.data());
    nX -= eAlign == kCenter ? nWidth / 2 : eAlign == kRight ? nWidth : 0;
    const int nHeight = D2Win::Src::D2WinFont::GetCurrentFontHeight();
    D2Win::Src::D2WinFont::D2WinFontDrawText(aText.data(), nX, nY + nHeight, eColor, 0);
}

void DrawShort(int nX, int nY, int nWidth, Font eFont, Color eColor, Align eAlign, const std::string& sText) {
    DrawLine(nX, nY, eFont, eColor, eAlign, WifiWords::Shorten(sText, nWidth, [eFont](const std::string& s) { return TextWidth(eFont, s); }));
}

constexpr int kLineHeight = 22;

// Breaks at spaces, and inside a word only if it is wider than a line.
std::vector<std::string> Wrap(const std::string& sText, int nWidth) {
    std::vector<std::string> aLines;
    size_t nFrom = 0;
    while (nFrom < sText.size()) {
        size_t nTo = sText.size();
        while (TextWidth(kTextFont, sText.substr(nFrom, nTo - nFrom)) > nWidth) {
            const size_t nSpace = sText.rfind(' ', nTo - 1);
            nTo = nSpace == std::string::npos || nSpace <= nFrom ? nTo - 1 : nSpace;
        }
        aLines.push_back(sText.substr(nFrom, nTo - nFrom));
        nFrom = nTo + (nTo < sText.size() && sText[nTo] == ' ');
    }
    return aLines;
}

// The height used.
int DrawText(const Box& tBox, Color eColor, Align eAlign, const std::string& sText) {
    const int nX = tBox.nX + (eAlign == kCenter ? tBox.nWidth / 2 : eAlign == kRight ? tBox.nWidth : 0);
    int nY = tBox.nY;
    for (const std::string& sLine : Wrap(sText, tBox.nWidth)) {
        DrawLine(nX, nY, kTextFont, eColor, eAlign, sLine);
        nY += kLineHeight;
    }
    return nY - tBox.nY;
}

uint8_t Palette(uint8_t nRed, uint8_t nGreen, uint8_t nBlue) {
    return D2Win::Src::D2WinPalette::GetColorFromCurrentPallete(nRed, nGreen, nBlue);
}

void Fill(const Box& tBox, uint8_t nColor, int nAlpha) {
    D2gfx::D2GFX::DrawSolidRectAlpha(tBox.nX, tBox.nY, tBox.nX + tBox.nWidth, tBox.nY + tBox.nHeight, nColor, nAlpha);
}

void Frame(const Box& tBox, uint8_t nColor, int nThick) {
    Fill({tBox.nX, tBox.nY, tBox.nWidth, nThick}, nColor, 255);
    Fill({tBox.nX, tBox.nY + tBox.nHeight - nThick, tBox.nWidth, nThick}, nColor, 255);
    Fill({tBox.nX, tBox.nY + nThick, nThick, tBox.nHeight - 2 * nThick}, nColor, 255);
    Fill({tBox.nX + tBox.nWidth - nThick, tBox.nY + nThick, nThick, tBox.nHeight - 2 * nThick}, nColor, 255);
}

// The part of a picture from (nFromX, nFromY) on, as large as tBox. nBottom: the picture's height.
void DrawPart(DC6* pDC6, int nFrame, const Box& tBox, int nFromX, int nFromY, int nBottom) {
    D2GfxDataStrc tData{};
    tData.pDC6 = pDC6;
    tData.nFrameNumber = nFrame;
    D2GfxTileRectStrc tClip = {tBox.nX, tBox.nX + tBox.nWidth, tBox.nY, tBox.nY + tBox.nHeight};
    D2gfx::D2GFX::DrawSprite6(&tData, tBox.nX - nFromX, tBox.nY - nFromY + nBottom - 1, &tClip, DRAW_SOLID);
}

// The game's dialog picture, 256x256, in any size: corners and edges as they are, the middle repeated.
void DrawPanel(const Box& tBox) {
    constexpr int kSize = 256;
    constexpr int kEdge = 16;
    for (int nY = 0; nY < tBox.nHeight;) {
        const bool bTop = nY == 0, bBottom = nY >= tBox.nHeight - kEdge;
        const int nHigh = bTop || bBottom ? kEdge : std::min(kSize - 2 * kEdge, tBox.nHeight - kEdge - nY);
        const int nFromY = bTop ? 0 : bBottom ? kSize - kEdge : kEdge;
        for (int nX = 0; nX < tBox.nWidth;) {
            const bool bFirst = nX == 0, bLast = nX >= tBox.nWidth - kEdge;
            const int nWide = bFirst || bLast ? kEdge : std::min(kSize - 2 * kEdge, tBox.nWidth - kEdge - nX);
            const int nFromX = bFirst ? 0 : bLast ? kSize - kEdge : kEdge;
            DrawPart(DC6_FrontEnd_TileableDialog, 0, {tBox.nX + nX, tBox.nY + nY, nWide, nHigh}, nFromX, nFromY, kSize);
            nX += nWide;
        }
        nY += nHigh;
    }
}

// ---- the parts of a screen ----

struct Part {
    enum Kind { kButton, kRow, kChoice, kKey, kArea };  // kArea: only a place to drag
    Kind eKind = kButton;
    Box tBox{};
    std::string sName, sDetails, sRight, sRightBelow;
    Color eRightBelow = kWhite;
    bool bOff = false, bDim = false, bChosen = false, bHidden = false;  // bDim: looks off, but a tap says why
    std::function<void()> fnPress;
    int nWhich = 0;
    D2ControlStrc* pControl = nullptr;
};

struct Screen {
    std::string sTitle;
    bool bNew = true;
    int64_t nDeafUntilMs = 0;  // no press is taken before; it outlasts a change of the screen
    bool bStalePress = false;  // nor one that began before
    void (*pfnDraw)() = nullptr;  // text and panels below the parts
    void (*pfnTick)() = nullptr;
    void (*pfnType)(char) = nullptr;  // from a keyboard: a character, 8 to delete, 13 for Return
    std::vector<std::unique_ptr<Part>> aParts;
    Part* pFirst = nullptr;  // where the pad begins
    Part* pBack = nullptr;
    BOOL(__fastcall* pfnDrawBackground)(D2ControlStrc*) = nullptr;

    // A list or text longer than its place.
    WifiWords::Window tWindow;
    WifiWords::Drag tDrag;
    Part* pHeld = nullptr;     // the row under the finger or the pressed mouse
    int nFingerTicks = 0;      // since a finger came down
    bool bFingerDrags = false;  // it came down on something that scrolls
    int nCount = 0, nStep = 0;
    Part *pUp = nullptr, *pDown = nullptr;
    Part* pPadWasOn = nullptr;
    WifiWords::PadTurn tPadTurn;
};
Screen gScreen;
std::function<void()> gfnNext;  // opened by the next tick, never from inside a press

void Go(std::function<void()> fnNext) { gfnNext = std::move(fnNext); }

Part* PartOf(const D2ControlStrc* pControl) {
    for (const auto& pPart : gScreen.aParts) {
        if (pPart->pControl == pControl) {
            return pPart.get();
        }
    }
    return nullptr;
}

bool IsUnderPointer(const Part& tPart) {
    const POINT& tAt = D2Win::Src::D2WinMain::gptMouse;
    return tAt.x >= tPart.tBox.nX && tAt.x < tPart.tBox.nX + tPart.tBox.nWidth && tAt.y >= tPart.tBox.nY &&
           tAt.y < tPart.tBox.nY + tPart.tBox.nHeight;
}

void Show(Part* pPart, bool bShown) {
    D2Win::Src::D2WinMain::SetControlActive(pPart->pControl, bShown);
    D2Win::Src::D2WinMain::SetControlVisible(pPart->pControl, bShown);
    pPart->bHidden = !bShown;
}

// The same frame on everything the pointer or the pad is on.
void DrawFocus(const Part& tPart, const Box& t) {
    if (IsUnderPointer(tPart)) {
        Frame({t.nX - 3, t.nY - 3, t.nWidth + 6, t.nHeight + 6}, Palette(255, 233, 168), 3);
    }
}

void DrawButton(const Part& tPart, bool bDown) {
    constexpr int kHeight = 35;
    const int nWidth = tPart.tBox.nWidth;
    const int nY = tPart.tBox.nY + (tPart.tBox.nHeight - kHeight) / 2;
    D2GfxDataStrc tData{};
    const bool bWide = nWidth > 128;
    tData.pDC6 = bWide ? DC6_FrontEnd_WideButtonBlank : DC6_FrontEnd_MediumButtonBlank;
    const int nColumns = bWide ? 2 : 1;
    for (int i = 0; i < nColumns; ++i) {
        tData.nFrameNumber = i + (bDown ? nColumns : 0);
        D2gfx::D2GFX::DrawImage(&tData, tPart.tBox.nX + 256 * i, nY + kHeight - 1, -1, tPart.bOff ? DRAW_TRANSPARENT : DRAW_SOLID, nullptr);
    }
    DrawFocus(tPart, {tPart.tBox.nX, nY, nWidth, kHeight});
    D2Win::Src::D2WinFont::SetAndReturnLastFont(kButtonFont);
    const int nHeight = D2Win::Src::D2WinFont::GetCurrentFontHeight();
    std::vector<uint16_t> aText = Wide(tPart.sName);
    const int nX = tPart.tBox.nX + (nWidth - D2Win::Src::D2WinFont::DrawText0(aText.data())) / 2 - (bDown ? 2 : 0);
    D2Win::Src::D2WinFont::DrawTextWithOptionalBackground(aText.data(), nX, nY + kHeight - (kHeight - nHeight) / 2 + 3 + (bDown ? 2 : 0), 0, 0,
                                                          DRAW_DARKTRANSPARENT);
}

void DrawRow(const Part& tPart) {
    const Box& t = tPart.tBox;
    const bool bDim = tPart.bOff || tPart.bDim;
    DrawPanel(t);
    if (bDim) {
        Fill({t.nX + 3, t.nY + 3, t.nWidth - 6, t.nHeight - 6}, Palette(0, 0, 0), 0x80);
    } else if (tPart.bChosen) {
        Fill({t.nX + 3, t.nY + 3, t.nWidth - 6, t.nHeight - 6}, Palette(72, 44, 12), 0x40);
        Frame(t, Palette(227, 189, 116), 3);
    }
    DrawFocus(tPart, {t.nX + 3, t.nY + 3, t.nWidth - 6, t.nHeight - 6});
    constexpr int kInset = 18;
    const int nTop = t.nY + (t.nHeight - 2 * kLineHeight - 4) / 2;
    const int nBelow = nTop + kLineHeight + 4;
    const int nRight = t.nX + t.nWidth - kInset;
    const auto Room = [&](const std::string& sRight) { return t.nWidth - 2 * kInset - (sRight.empty() ? 0 : TextWidth(kTextFont, sRight) + 16); };
    DrawShort(t.nX + kInset, nTop, Room(tPart.sRight), kTextFont, bDim ? kGrey : kGold, kLeft, tPart.sName);
    DrawShort(t.nX + kInset, nBelow, Room(tPart.sRightBelow), kTextFont, bDim ? kGrey : kWhite, kLeft, tPart.sDetails);
    DrawLine(nRight, nTop, kTextFont, bDim ? kGrey : kGold, kRight, tPart.sRight);
    DrawLine(nRight, nBelow, kTextFont, tPart.eRightBelow, kRight, tPart.sRightBelow);
}

void DrawChoice(const Part& tPart, bool bDown) {
    const Box& t = tPart.tBox;
    const bool bKey = tPart.eKind == Part::kKey;
    Fill(t, Palette(0, 0, 0), 0x80);
    if (tPart.bChosen || bDown) {
        Fill(t, Palette(120, 80, 24), 0x80);
    }
    Frame(t, tPart.bChosen ? Palette(227, 189, 116) : Palette(96, 76, 44), tPart.bChosen ? 3 : 2);
    DrawFocus(tPart, {t.nX + 1, t.nY + 1, t.nWidth - 2, t.nHeight - 2});
    DrawLine(t.nX + t.nWidth / 2, t.nY + (t.nHeight - 20) / 2, kTextFont, tPart.bOff ? kGrey : bKey ? kGold : kWhite, kCenter, tPart.sName);
}

BOOL __fastcall DrawControl(D2ControlStrc* pControl) {
    const Part* pPart = PartOf(pControl);
    if (!pPart || pPart->bHidden || pPart->eKind == Part::kArea) {
        return FALSE;
    }
    D2WinButton* pButton = reinterpret_cast<D2WinButton*>(pControl);
    if (pButton->bPressed) {
        pButton->bPressedInside = IsUnderPointer(*pPart);
    }
    const bool bDown = (pButton->bPressed && pButton->bPressedInside) || pButton->nClickAnimState;
    if (pPart->eKind == Part::kButton) {
        DrawButton(*pPart, bDown);
    } else if (pPart->eKind == Part::kRow) {
        DrawRow(*pPart);
    } else {
        DrawChoice(*pPart, bDown);
    }
    pButton->nClickAnimState = pButton->nClickAnimState == 2 ? 0 : pButton->nClickAnimState ? 2 : 0;
    return TRUE;
}

BOOL __fastcall DrawBackground(D2ControlStrc* pControl) {
    gScreen.pfnDrawBackground(pControl);
    DrawLine(400, 22, kTitleFont, kWhite, kCenter, gScreen.sTitle);
    if (gScreen.pfnDraw) {
        gScreen.pfnDraw();
    }
    return TRUE;
}

// ---- waiting ----

// Something that answers later. The screen stays as it is for half a second, then "Please wait" comes with Cancel.
struct Wait {
    void (*pfnPoll)() = nullptr;  // each frame; calls Done when the answer is there
    std::function<void()> fnCancel;
    std::string sText;
    int64_t nSinceMs = 0;
    bool bShown = false;  // "Please wait" is the screen now
};
Wait gWait;
int64_t gnWaitEndedMs = 0;

constexpr int kPleaseWaitAfterMs = 500;
constexpr int kDeafMs = 400;

void StartWait(void (*pfnPoll)(), std::function<void()> fnCancel, std::string sText = "") {
    const int64_t nNow = NowMs();
    // One wait after the other is one for the player.
    const int64_t nSince = gWait.nSinceMs && nNow - gnWaitEndedMs < 100 ? gWait.nSinceMs : nNow;
    gWait = {pfnPoll, std::move(fnCancel), std::move(sText), nSince, gWait.bShown};
}

void Done() {
    gWait.pfnPoll = nullptr;
    gnWaitEndedMs = NowMs();
}

void CancelWait() {
    const std::function<void()> fnCancel = std::move(gWait.fnCancel);
    gWait = {};
    gScreen.nDeafUntilMs = NowMs() + kDeafMs;  // the second tap of two would cancel what comes next as well
    fnCancel();
}

void ShowWait();

// ---- a screen's life ----

constexpr WPARAM kKeyBack = 0x08, kKeyReturn = 0x0d, kKeyDelete = 0x2e, kKeyEscape = 0x1b;

BOOL __stdcall OnPart(D2ControlMsg* pMsg) {
    const Part* pPart = PartOf(pMsg->pControl);
    if (!pPart || gfnNext || gScreen.tDrag.bMoved) {
        return 1;
    }
    if (gWait.pfnPoll) {
        if (gWait.bShown || pPart == gScreen.pBack) {
            CancelWait();
        }
    } else if (!pPart->bOff && pPart->fnPress) {
        const std::function<void()> fnPress = pPart->fnPress;
        fnPress();
    }
    return 1;
}

// Every press begins here: the mouse's, a finger's, the pad's and Escape's.
BOOL __stdcall OnPush(D2ControlMsg* pMsg) {
    return MainMenus::IsBoxOpen() || NowMs() < gScreen.nDeafUntilMs || gScreen.bStalePress || D2Win::Src::D2WinButton::Push(pMsg);
}

void TickDeaf() {
    const bool bHeld = GetKeyState(kKeyEscape) < 0 || Pad::IsTouchPointerDown();
    gScreen.bStalePress = bHeld && (gScreen.bStalePress || NowMs() < gScreen.nDeafUntilMs);
}

void Scroll(int nBy) { gScreen.tWindow.Move(nBy, gScreen.nCount); }

void TickArrows() {
    if (gScreen.pUp) {
        Show(gScreen.pUp, gScreen.nCount > gScreen.tWindow.nVisible);
        Show(gScreen.pDown, gScreen.nCount > gScreen.tWindow.nVisible);
        gScreen.pUp->bOff = !gScreen.tWindow.IsMoreAbove();
        gScreen.pDown->bOff = !gScreen.tWindow.IsMoreBelow(gScreen.nCount);
    }
}

void PadTo(const Part& t) { Pad::SetPointer(float(t.tBox.nX + t.tBox.nWidth / 2), float(t.tBox.nY + t.tBox.nHeight / 2)); }

// The part whose middle the pointer is on: where the D-pad puts it.
Part* PadIsOn() {
    float fX, fY;
    Pad::GetPointer(&fX, &fY);
    for (const auto& pPart : gScreen.aParts) {
        const Box& t = pPart->tBox;
        if (!pPart->bHidden && int(fX) == t.nX + t.nWidth / 2 && int(fY) == t.nY + t.nHeight / 2) {
            return pPart.get();
        }
    }
    return nullptr;
}

bool IsPointerOnPart() {
    float fX, fY;
    Pad::GetPointer(&fX, &fY);
    return std::any_of(gScreen.aParts.begin(), gScreen.aParts.end(), [&](const auto& pPart) {
        const Box& t = pPart->tBox;
        return !pPart->bHidden && pPart->eKind != Part::kArea && fX >= t.nX && fX < t.nX + t.nWidth && fY >= t.nY && fY < t.nY + t.nHeight;
    });
}

// A step of the D-pad out of a list that goes on that way scrolls it instead.
void TickPad() {
    const bool bPad = Pad::ActiveDevice() == Pad::kDevicePad, bComesBack = gScreen.tPadTurn.ComesBack(bPad, IsPointerOnPart());
    if (!bPad) {
        gScreen.pPadWasOn = nullptr;
        return;
    }
    if ((gScreen.bNew || bComesBack) && gScreen.pFirst && !gScreen.pFirst->bHidden) {
        PadTo(*gScreen.pFirst);
        gScreen.pPadWasOn = gScreen.pFirst;
        return;
    }
    Part* const pNow = PadIsOn();
    Part* const pWas = gScreen.pPadWasOn;
    if (pNow && pWas && pNow != pWas && pWas->eKind == Part::kRow && !pWas->bHidden) {
        const bool bDown = pNow->tBox.nY >= pWas->tBox.nY + pWas->tBox.nHeight, bUp = pNow->tBox.nY + pNow->tBox.nHeight <= pWas->tBox.nY;
        const WifiWords::Window& t = gScreen.tWindow;
        if ((bDown && pWas->nWhich == t.nVisible - 1 && t.IsMoreBelow(gScreen.nCount)) || (bUp && pWas->nWhich == 0 && t.IsMoreAbove())) {
            Scroll(bDown ? 1 : -1);
            PadTo(*pWas);
            return;
        }
    }
    gScreen.pPadWasOn = pNow;
}

void TickDrag() {
    if (!gScreen.nStep) {
        return;
    }
    WifiWords::Drag& t = gScreen.tDrag;
    const int nX = D2Win::Src::D2WinMain::gptMouse.x, nY = D2Win::Src::D2WinMain::gptMouse.y;
    // A finger in the menus presses nothing until it lifts. The pointer is where it is a frame after it came down.
    gScreen.nFingerTicks = Pad::IsTouchPointerDown() ? gScreen.nFingerTicks + 1 : 0;
    if (gScreen.nFingerTicks < 2) {
        gScreen.bFingerDrags = false;
    }
    bool bDown = false;
    for (const auto& pPart : gScreen.aParts) {
        if (pPart->eKind != Part::kRow && pPart->eKind != Part::kArea) {
            continue;
        }
        const Box& t = pPart->tBox;
        if (gScreen.nFingerTicks == 2 && !pPart->bHidden && nX >= t.nX && nX < t.nX + t.nWidth && nY >= t.nY && nY < t.nY + t.nHeight) {
            gScreen.bFingerDrags = true;
            gScreen.pHeld = pPart.get();
        }
        if (reinterpret_cast<D2WinButton*>(pPart->pControl)->bPressed) {
            bDown = true;
            gScreen.pHeld = pPart.get();
        }
    }
    bDown = bDown || gScreen.bFingerDrags;
    if (!bDown) {
        t = {};
        gScreen.pHeld = nullptr;
    } else if (!t.bDown) {
        t.Press(nY, gScreen.tWindow.nTop);
    } else {
        gScreen.tWindow.nTop = t.Top(nY, gScreen.nStep);
    }
}

// Each frame, before anything is drawn. Not a D2WinTimer: those share one time, which another screen's slower timer has moved on.
BOOL __fastcall Tick(D2ControlStrc*) {
    TickDeaf();
    if (gWait.pfnPoll && !gfnNext) {
        gWait.pfnPoll();
        if (gWait.pfnPoll && !gWait.bShown && !gfnNext && NowMs() - gWait.nSinceMs >= kPleaseWaitAfterMs) {
            gfnNext = ShowWait;
        }
    }
    if (gfnNext) {
        const std::function<void()> fnNext = std::move(gfnNext);
        gfnNext = nullptr;
        fnNext();
        return 1;
    }
    if (gWait.pfnPoll) {
        if (gWait.bShown) {
            TickPad();
            gScreen.bNew = false;
        }
        return 1;
    }
    if (MainMenus::IsBoxOpen()) {
        return 1;
    }
    TickDrag();
    TickPad();
    Scroll(0);
    if (gScreen.pfnTick) {
        gScreen.pfnTick();
    }
    TickArrows();
#if D2_WIFI_STAND_IN
    for (size_t i = 0; gScreen.bNew && i < gScreen.aParts.size(); ++i) {
        for (size_t j = 0; j < i; ++j) {
            const Part &a = *gScreen.aParts[i], &b = *gScreen.aParts[j];
            if (!a.bHidden && !b.bHidden && a.tBox.nX < b.tBox.nX + b.tBox.nWidth && b.tBox.nX < a.tBox.nX + a.tBox.nWidth &&
                a.tBox.nY < b.tBox.nY + b.tBox.nHeight && b.tBox.nY < a.tBox.nY + a.tBox.nHeight) {
                fprintf(stderr, "OVERLAP on \"%s\": \"%s\" and \"%s\"\n", gScreen.sTitle.c_str(), a.sName.c_str(), b.sName.c_str());
            }
        }
    }
#endif
    gScreen.bNew = false;
    return 1;
}

// Digits and points come as characters, the rest as keys.
BOOL __stdcall OnChar(D2ControlMsg* pMsg) {
    const char c = char(pMsg->wParam);
    if (!gScreen.pfnType || gWait.pfnPoll || gfnNext || MainMenus::IsBoxOpen() || c < ' ') {
        return FALSE;
    }
    gScreen.pfnType(c);
    return TRUE;
}

BOOL __stdcall OnKey(D2ControlMsg* pMsg) {
    const auto nKey = pMsg->wParam;
    if (!gScreen.pfnType || gWait.pfnPoll || gfnNext || MainMenus::IsBoxOpen() || (nKey != kKeyBack && nKey != kKeyDelete && nKey != kKeyReturn)) {
        return FALSE;
    }
    gScreen.pfnType(nKey == kKeyReturn ? '\r' : '\b');
    return TRUE;
}

void Begin(const std::string& sTitle, void (*pfnDraw)(), void (*pfnTick)()) {
    MainMenus::FormsFreeLists();
    MainMenus::SetPaletteForDraw(const_cast<char*>("palette\\sky\\pal.dat"), const_cast<char*>("palette\\sky\\pal.pl2"));
    const int64_t nDeafUntilMs = gScreen.nDeafUntilMs;
    gScreen = Screen{};
    gScreen.nDeafUntilMs = nDeafUntilMs;
    gWait.bShown = false;
    Pad::ShowTouchMenuKeys(false);  // until FormsFreeLists: each screen has its own Back, and at 4:3 they would lie on it
    gScreen.sTitle = sTitle;
    gScreen.pfnDraw = pfnDraw;
    gScreen.pfnTick = pfnTick;
    FORMS_PredefinedFormStrc tForm = {FORM_Image, {0, 0x257, 800, 600}, 0, 0, &DC6_FrontEnd_tcpipbckg_or_tcpipscreen, nullptr, nullptr, nullptr, 0};
    D2ControlStrc* pBackground = MainMenus::AddScreenForm(&tForm);
    gScreen.pfnDrawBackground = pBackground->fpDraw;
    pBackground->fpDraw = DrawBackground;
    pBackground->fpDrawEx = Tick;
    pBackground->fpListCheck = OnChar;
    pBackground->fpKey = OnKey;
}

Part* Add(Part::Kind eKind, const Box& tBox, const std::string& sName, std::function<void()> fnPress, int nWhich = 0) {
    auto pPart = std::make_unique<Part>();
    pPart->eKind = eKind;
    pPart->tBox = tBox;
    pPart->sName = sName;
    pPart->fnPress = std::move(fnPress);
    pPart->nWhich = nWhich;
    FORMS_PredefinedFormStrc tForm = {FORM_Button, {tBox.nX, tBox.nY + tBox.nHeight, tBox.nWidth, tBox.nHeight}, 0, 0, nullptr,
                                      eKind == Part::kArea ? nullptr : OnPart, nullptr, nullptr, 0};
    pPart->pControl = MainMenus::AddScreenForm(&tForm);
    pPart->pControl->fpDraw = DrawControl;
    pPart->pControl->fpPush = OnPush;
    if (eKind == Part::kArea) {
        reinterpret_cast<D2WinButton*>(pPart->pControl)->nButtonFlags |= 4;  // no sound
    }
    gScreen.aParts.push_back(std::move(pPart));
    return gScreen.aParts.back().get();
}

constexpr int kButtonsY = 534;  // the pad's hints stand below
constexpr int kButtonHeight = 47;
constexpr int kRowX = 20, kRowWidth = 760;
constexpr int kArrowWidth = 60;
constexpr Box kWholePanel = {kRowX, 78, kRowWidth, 450};

// Escape and the pad's B press it.
Part* AddBack(const std::string& sName, std::function<void()> fnPress, bool bWide = false) {
    Part* const pPart = Add(Part::kButton, {kRowX, kButtonsY, bWide ? 272 : 128, kButtonHeight}, sName, std::move(fnPress));
    D2Win::Src::D2WinMain::ControlSetEscapeButton(pPart->pControl);
    return gScreen.pFirst = gScreen.pBack = pPart;
}

Part* AddNext(const std::string& sName, std::function<void()> fnPress) {
    return Add(Part::kButton, {508, kButtonsY, 272, kButtonHeight}, sName, std::move(fnPress));
}

// Up and down at the right end, for the mouse's wheel too.
void AddScroll(int nTop, int nBottom, int nVisible, int nStep, int nPage) {
    gScreen.tWindow = {0, nVisible};
    gScreen.nStep = nStep;
    const int nX = kRowX + kRowWidth - kArrowWidth, nHeight = (nBottom - nTop) / 2 - 3;
    gScreen.pUp = Add(Part::kKey, {nX, nTop, kArrowWidth, nHeight}, "Up", [nPage] { Scroll(-nPage); });
    gScreen.pDown = Add(Part::kKey, {nX, nBottom - nHeight, kArrowWidth, nHeight}, "Down", [nPage] { Scroll(nPage); });
    reinterpret_cast<D2WinButton*>(gScreen.pUp->pControl)->nButtonFlags |= 8;
    reinterpret_cast<D2WinButton*>(gScreen.pDown->pControl)->nButtonFlags |= 0x10;
}

// The arrows take their place from the rows only when they are there.
void WidenRow(Part* pPart) {
    pPart->tBox.nWidth = kRowWidth - (gScreen.nCount > gScreen.tWindow.nVisible ? kArrowWidth + 6 : 0);
    pPart->pControl->dwSizeX = pPart->tBox.nWidth;
}

void DrawWait() {
    DrawPanel({150, 200, 500, 170});
    DrawLine(400, 225, kTextFont, kGold, kCenter, "Please wait");
    DrawText({180, 265, 440, 90}, kWhite, kCenter, gWait.sText);
}

void ShowWait() {
    Begin(std::string(gScreen.sTitle), DrawWait, nullptr);
    gWait.bShown = true;
    Part* const pCancel = Add(Part::kButton, {264, 400, 272, kButtonHeight}, "CANCEL", [] {});  // OnPart cancels
    D2Win::Src::D2WinMain::ControlSetEscapeButton(pCancel->pControl);
    gScreen.pFirst = gScreen.pBack = pCancel;
}

// ---- boxes ----

struct Choice {
    std::string sName;
    std::function<void()> fnPress;
};

struct Asking {
    Words tWords;
    std::string sBack = "BACK";
    std::function<void()> fnBack;
    Choice tNext;                    // the button at the right
    std::vector<Choice> aInPanel;    // answers too long for a button
    std::vector<std::string> aSides[2];  // two phones beside each other: whose, game or version, more
    std::string sBelow;                  // under them
};
Asking gAsking;

void DrawAsking() {
    DrawPanel(kWholePanel);
    int nHeight = gAsking.aSides[0].empty() ? -12 : 180;
    for (const std::string& sText : gAsking.tWords.aText) {
        nHeight += int(Wrap(sText, 660).size()) * kLineHeight + 12;
    }
    int nY = kWholePanel.nY + std::max(20, (kWholePanel.nHeight - 56 * int(gAsking.aInPanel.size()) - nHeight) / 2);
    for (const std::string& sText : gAsking.tWords.aText) {
        nY += DrawText({70, nY, 660, 0}, kWhite, kCenter, sText) + 12;
    }
    if (gAsking.aSides[0].empty()) {
        return;
    }
    nY += 14;
    for (int i = 0; i < 2; ++i) {
        const Box t = {50 + 360 * i, nY, 340, 130};
        Fill(t, Palette(0, 0, 0), 0x80);
        Frame(t, Palette(96, 76, 44), 2);
        for (size_t n = 0; n < gAsking.aSides[i].size(); ++n) {
            DrawShort(t.nX + t.nWidth / 2, t.nY + 18 + 36 * int(n), t.nWidth - 20, kTextFont, n == 1 ? kGold : kWhite, kCenter, gAsking.aSides[i][n]);
        }
    }
    DrawText({70, nY + 150, 660, 0}, kWhite, kCenter, gAsking.sBelow);
}

void ShowAsking() {
    Begin(gAsking.tWords.sTitle, DrawAsking, nullptr);
    const int nInPanel = int(gAsking.aInPanel.size());
    for (int i = 0; i < nInPanel; ++i) {
        Add(Part::kKey, {60, kWholePanel.nY + kWholePanel.nHeight - 18 - 56 * (nInPanel - i), 680, 48}, gAsking.aInPanel[i].sName, gAsking.aInPanel[i].fnPress);
    }
    AddBack(gAsking.sBack, gAsking.fnBack, gAsking.sBack.size() > 7);
    if (gAsking.tNext.fnPress) {
        AddNext(gAsking.tNext.sName, gAsking.tNext.fnPress);
    }
    gScreen.nDeafUntilMs = NowMs() + kDeafMs;
}

void Ask(Asking tAsking) {
    gAsking = std::move(tAsking);
    Go(ShowAsking);
}

// Words with Back alone.
void Tell(Words tWords, std::function<void()> fnBack) {
    Asking tAsking;
    tAsking.tWords = std::move(tWords);
    tAsking.fnBack = std::move(fnBack);
    Ask(std::move(tAsking));
}

// ---- what is remembered ----

const char* const kStashKey = "Wi-Fi Shared Stash";
const char* const kToldKey = "Wi-Fi Test Told";
const char* const kNotificationsKey = "Wi-Fi Notifications Asked";

int Remembered(const char* szKey) {
    int32_t nValue = -1;
    return Storm::Source::SReg::SRegLoadValue(const_cast<char*>("Diablo II"), const_cast<char*>(szKey), 0, &nValue) ? nValue : -1;
}

void Remember(const char* szKey, int nValue) { Storm::Source::SReg::SRegSaveValue(const_cast<char*>("Diablo II"), szKey, 0, nValue); }

// ---- characters ----

using WifiWords::Character;

const char* const kDifficulties[] = {"Normal", "Nightmare", "Hell"};
const char* const kClasses[] = {"Amazon", "Sorceress", "Necromancer", "Paladin", "Barbarian", "Druid", "Assassin"};

// Why no character of a kind may play now, short enough for its row; "" if it may.
std::string WhyUnfinished(const PhoneSetup::OpenSaves& tSaves, bool bHardcore) {
    if (tSaves.IsWhole(bHardcore ? StashFile::Kind::Hardcore : StashFile::Kind::Softcore)) {
        return "";
    }
    const int nError = tSaves.Error();
    return tSaves.IsTooNew() || nError == ENOTSUP ? "Update D2Pocket first" : nError == ENOSPC || nError == EDQUOT ? "No free space" :
           nError == EWOULDBLOCK ? "In use elsewhere" : "Last save unfinished";
}

bool gbStashOn = true;  // "Bigger stash" in Options, as of the last read

bool HasStash(const Character& t) { return t.bExpansion && gbStashOn; }

// The saves as the character screen lists them, the last played first. Not by EnumLocalSaves: that draws into that screen's own controls.
// *pbTell: a save or a restore was put aside, and the player has to be told.
std::vector<Character> ReadCharacters(bool* pbTell) {
    char szFolder[1024];
    Fog::Source::SFile::GetAndCreateSavePath(szFolder, sizeof szFolder);
    std::string asWhyNot[2];
    {
        const StashFile::Lock tLock(szFolder, ::Win32Posix::ModId());
        const PhoneSetup::OpenSaves tSaves(tLock.Dir(), tLock.Game());  // finishes what was cut off, before anybody looks
        asWhyNot[0] = WhyUnfinished(tSaves, false);
        asWhyNot[1] = WhyUnfinished(tSaves, true);
        PhoneSetup::KeptNote tKept;
        *pbTell = PhoneSetup::KeptSaves(tLock.Dir(), &tKept) && (tKept.bRestore || !tKept.asNames.empty());
    }
    std::vector<std::pair<uint64_t, Character>> aFound;
    WIN32_FIND_DATAA tFind;
    const HANDLE hFind = FindFirstFileA((std::string(szFolder) + "*.d2s").c_str(), &tFind);
    if (hFind == INVALID_HANDLE_VALUE) {
        if (const DWORD nError = GetLastError(); nError != 2 && nError != 3) {  // no such file, no such folder
            throw std::runtime_error("the folder can't be read");
        }
        return {};
    }
    do {
        std::string sName = tFind.cFileName;
        sName.resize(std::min(sName.size(), sName.find('.')));
        uint8_t aLook[256] = {};
        if (sName.size() < 2 || sName.size() > 15 || sName.back() == '-' || sName[0] == '_' ||
            !Launcher::LoadCharacterAppearanceFromD2s(sName.data(), aLook)) {
            continue;
        }
        Character t;
        t.sName = sName;
        t.nClass = std::min(std::max(aLook[13] - 1, 0), 6);
        t.nLevel = aLook[25];
        t.nFlags = Fog::Save::ReadEncodedInt14Bit(aLook + 26);
        t.bHardcore = (t.nFlags & PLAYERSTATUS_Hardcore) != 0;
        t.bExpansion = (t.nFlags & PLAYERSTATUS_Expansion) != 0;
        t.bDead = t.bHardcore && (t.nFlags & PLAYERSTATUS_Died);
        t.sWhyNot = asWhyNot[t.bHardcore];
        t.nMostDifficulty = WifiWords::MostDifficulty(t.nFlags >> 8 & 0x1f, t.bExpansion);
        aFound.push_back({uint64_t(tFind.ftLastWriteTime.dwHighDateTime) << 32 | tFind.ftLastWriteTime.dwLowDateTime, t});
    } while (FindNextFileA(hFind, &tFind));
    FindClose(hFind);
    std::stable_sort(aFound.begin(), aFound.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
    std::vector<Character> aCharacters;
    for (auto& [nTime, tCharacter] : aFound) {
        if (!tCharacter.bExpansion || Fog::D2CheckExpansionGame()) {
            aCharacters.push_back(std::move(tCharacter));
        }
    }
    return aCharacters;
}

// The readers still at work. The end of the app waits for them: they use what it takes down.
struct Readers {
    std::mutex tLock;
    std::condition_variable tNone;
    int nRunning = 0;

    void Add(int nBy) {
        const std::lock_guard<std::mutex> tGuard(tLock);
        nRunning += nBy;
        tNone.notify_all();
    }
};

Readers& TheReaders() {
    static Readers* const s_p = [] {
        std::atexit([] {
            std::unique_lock<std::mutex> tGuard(TheReaders().tLock);
            TheReaders().tNone.wait_for(tGuard, std::chrono::seconds(5), [] { return TheReaders().nRunning == 0; });
        });
        return new Readers;  // never deleted: a reader may be later than that
    }();
    return *s_p;
}

// Read on a thread of its own, for a phone's slow storage. A cancelled read ends by itself and nobody takes what it found.
struct Reading {
    std::mutex tLock;
    bool bDone = false, bFailed = false, bTell = false;
    std::vector<Character> aCharacters;
};
bool gbTellKept = false;
std::shared_ptr<Reading> gpReading;
std::function<void(std::vector<Character>)> gfnRead;
std::function<void()> gfnNotRead;

void PollReading() {
    std::vector<Character> aCharacters;
    bool bFailed;
    {
        const std::lock_guard<std::mutex> tGuard(gpReading->tLock);
        if (!gpReading->bDone) {
            return;
        }
        bFailed = gpReading->bFailed;
        gbTellKept = gpReading->bTell;
        aCharacters = std::move(gpReading->aCharacters);
    }
    Done();
    gpReading = nullptr;
    const auto fnRead = std::move(gfnRead);
    if (bFailed) {
        return Tell({"Your characters", {"Your characters could not be read. Try again."}}, std::move(gfnNotRead));
    }
    fnRead(std::move(aCharacters));
}

#if D2_WIFI_STAND_IN
// D2_WIFI_READ_FAILS=thread or memory, to see what the player is told.
void FailRead(const char* szWhere) {
    const char* const szFails = getenv("D2_WIFI_READ_FAILS");
    if (szFails && !strcmp(szFails, szWhere)) {
        throw std::bad_alloc();
    }
}
#endif

// Last on a screen with characters: in the boxes of the character screen, one after the other, each once.
void TellKept() {
    if (std::exchange(gbTellKept, false)) {
        TickArrows();  // the screen stands still under a box
        Launcher::FinishSaves();
        Launcher::ShowSavesPutAside();
    }
}

void ReadThen(std::function<void(std::vector<Character>)> fnRead, std::function<void()> fnCancel) {
    gbStashOn = StashFile::IsOn(::Win32Posix::ModId());
    gpReading = std::make_shared<Reading>();
    gfnRead = std::move(fnRead);
    gfnNotRead = fnCancel;
    const auto Reads = [pReading = gpReading] {
        std::vector<Character> aCharacters;
        bool bFailed = false, bTell = false;
        try {
#if D2_WIFI_STAND_IN
            if (const char* szMs = getenv("D2_WIFI_SLOW_READ")) {
                std::this_thread::sleep_for(std::chrono::milliseconds(atoi(szMs)));
            }
            FailRead("memory");
#endif
            aCharacters = ReadCharacters(&bTell);
        } catch (const std::exception&) {
            bFailed = true;
        }
        {
            const std::lock_guard<std::mutex> tGuard(pReading->tLock);
            pReading->aCharacters = std::move(aCharacters);
            pReading->bFailed = bFailed;
            pReading->bTell = bTell;
            pReading->bDone = true;
        }
        TheReaders().Add(-1);
    };
    TheReaders().Add(1);
    try {
#if D2_WIFI_STAND_IN
        FailRead("thread");
#endif
        std::thread(Reads).detach();
    } catch (const std::exception&) {  // no thread or no memory now
        TheReaders().Add(-1);
        gpReading->bFailed = gpReading->bDone = true;
    }
    StartWait(PollReading, std::move(fnCancel), "Reading your characters.");
}

const Words kNoCharacter = {"Your characters", {"There is no character on this phone yet that can play here. Make one in Single Player first."}};

std::string LevelAndClass(const Character& t) { return "level " + std::to_string(t.nLevel) + " " + kClasses[t.nClass]; }

constexpr int kCharacterTop = 72, kCharacterStep = 72, kCharacterHeight = 66;

// The rows of a list of characters. fnWhyNot: empty if one can be chosen.
void AddCharacters(int nVisible, int nCount, const std::function<void(int)>& fnPress) {
    for (int i = 0; i < nVisible; ++i) {
        Add(Part::kRow, {kRowX, kCharacterTop + kCharacterStep * i, kRowWidth, kCharacterHeight}, "",
            [fnPress, i] { fnPress(gScreen.tWindow.nTop + i); }, i);
    }
    AddScroll(kCharacterTop, kCharacterTop + kCharacterStep * nVisible - 6, nVisible, kCharacterStep, 1);
    gScreen.nCount = nCount;
}

void FillCharacters(const std::vector<Character>& aCharacters, int nChosen, const std::string& sGood, std::string (*pfnWhyNot)(const Character&)) {
    for (const auto& pPart : gScreen.aParts) {
        if (pPart->eKind != Part::kRow) {
            continue;
        }
        const int nWhich = gScreen.tWindow.nTop + pPart->nWhich;
        Show(pPart.get(), nWhich < int(aCharacters.size()));
        if (pPart->bHidden) {
            continue;
        }
        WidenRow(pPart.get());
        const Character& t = aCharacters[nWhich];
        const std::string sWhy = pfnWhyNot(t);
        pPart->sName = t.sName;
        pPart->sDetails = "Level " + std::to_string(t.nLevel) + " " + kClasses[t.nClass] + (t.bExpansion ? " \xc2\xb7 Expansion" : " \xc2\xb7 Classic") +
                          (t.bHardcore ? " \xc2\xb7 Hardcore" : "");
        pPart->bOff = !sWhy.empty();
        pPart->bChosen = nWhich == nChosen;
        pPart->sRightBelow = pPart->bOff ? sWhy : sGood;
        pPart->eRightBelow = pPart->bOff ? kRed : kGreen;
    }
}

// The one with this name if it can be chosen, else the first that can; -1: none.
int FirstThatFits(const std::vector<Character>& aCharacters, const std::string& sName, std::string (*pfnWhyNot)(const Character&)) {
    int nFirst = -1;
    for (int i = int(aCharacters.size()); i-- > 0;) {
        if (pfnWhyNot(aCharacters[i]).empty()) {
            nFirst = i;
            if (aCharacters[i].sName == sName) {
                break;
            }
        }
    }
    return nFirst;
}

// ---- into the game ----

struct Joining {
    Wifi::Game tGame;
    std::string sAddress;  // as the player entered it
    WifiWords::NumberPad tPad;
    std::string sPin, sPadSays;
    std::vector<Character> aCharacters;
    int nChosen = -1;
    std::string sCharacter;
    std::string sLastTime;  // who played in this host's last game
    bool bStash = true, bStashChosen = false;
    bool bAgain = false;  // Join again: no PIN, the same character
    bool bMoved = false;  // and its host seems to have a new address

    std::vector<Wifi::NoteInfo> aNotes;
    size_t nNote = 0;
    bool bTaken = false, bDropped = false;  // a kept save came, or was dropped
    Collected tDied;                        // the last answer about a character that has died
    std::set<uint64_t> aSettled;        // notes this host has answered for good; any other may still mean a newer save
    std::set<std::string> aStayOut;     // characters whose newer save was not taken
    void (*pfnCollected)() = nullptr;   // what goes on after the last note
};
Joining gJoining;

struct Hosting {
    std::vector<Character> aCharacters;
    int nChosen = -1, nDifficulty = 0;
    bool bPin = true, bStash = true;
};
Hosting gHosting;

// The game joined last, for Join again.
struct Last {
    bool bThere = false, bOurs = false, bAgain = false;  // bOurs: the game that runs or has just ended was begun here
    Wifi::Game tGame;
    std::string sCharacter;
    bool bStash = false;
};
Last gLast;

// From the guest's game through "Join again": the file page may change nothing meanwhile.
std::unique_ptr<StashFile::Lock> gpFiles;

void HoldFiles() {
    char szFolder[1024];
    Fog::Source::SFile::GetAndCreateSavePath(szFolder, sizeof szFolder);
    gpFiles = std::make_unique<StashFile::Lock>(szFolder, ::Win32Posix::ModId());
}

void ShowGames();
void ShowPin();
void ShowCharacters();
void ShowHost();
void NextNote();
void SendJoin();
void JoinAnew(Wifi::Game tGame);

void StartGame(eD2GSGameType eType, const Character& tCharacter, const std::string& sServer) {
    Wifi::TheFinder().Stop();
    Pad::ShowTouchMenuKeys(true);
    D2IniConfigStrc* const pIni = MainMenus::D2IniData_launcher;
    pIni->nGAMETYPE = eType;
    if (eType == GAMETYPE_LAN_JOIN) {
        pIni->nJOINID = 1;
    }
    snprintf(pIni->szSERVERIP, sizeof pIni->szSERVERIP, "%s", sServer.c_str());
    MainMenus::OogCurrentCharSelectionMode = CHAR_SELECTION_TCP_IP;
    D2CharSelStrc tChosen{};
    snprintf(tChosen.szCharname, sizeof tChosen.szCharname, "%s", tCharacter.sName.c_str());
    char szNoRealm[] = "";
    gLast.bOurs = true;
    MainMenus::SelectedCharBnetSingleTcpIp(&tChosen, eD2PlayerStatus(tCharacter.nFlags), eD2PlayerClassID(tCharacter.nClass), szNoRealm);
}

WifiWords::Names JoinNames() {
    WifiWords::Names n;
    Wifi::Game tOwn;
    Wifi::Ours(&tOwn);
    n.sHost = gJoining.tGame.sHost;
    n.sCharacter = gJoining.sCharacter;
    n.sAddress = gJoining.sAddress.empty() ? WifiWords::AddressText(gJoining.tGame.nAddress, gJoining.tGame.nPort) : gJoining.sAddress;
    n.sHostGame = gJoining.tGame.sGame;
    n.sOwnGame = tOwn.sGame;
    n.sKind = WifiWords::KindOf(gJoining.tGame);
    return n;
}

void ToTitle() {
    gLast.bAgain = false;
    gpFiles.reset();
    Wifi::TheFinder().Stop();
    Go(MainMenus::UIMenuMainMenu);
}

void ToGames() {
    gJoining = {};
    gpFiles.reset();
    if (Wifi::TheFinder().Current() == Wifi::Finder::Off) {
        Wifi::TheFinder().Start();
    }
    Go(ShowGames);
}

// Pictures 09 and 10: two phones that can't play together, and what helps.
void AskOther(Verdict eVerdict) {
    const Wifi::Game& t = gJoining.tGame;
    Wifi::Game tOwn;
    Wifi::Ours(&tOwn);
    Asking tAsking;
    tAsking.tWords = WifiWords::JoinWords(eVerdict, JoinNames());
    tAsking.fnBack = ToGames;
    const std::string sTheirs = t.sHost + "'s phone";
    if (eVerdict == Verdict::OldGuest || eVerdict == Verdict::OldHost) {
        const bool bOwnIsOld = eVerdict == Verdict::OldGuest;
        tAsking.aSides[0] = {sTheirs, "D2Pocket " + t.sAppVersion, bOwnIsOld ? "Newer" : "Update this one"};
        tAsking.aSides[1] = {"Your phone", "D2Pocket " + tOwn.sAppVersion, bOwnIsOld ? "Update this one" : "Newer"};
        tAsking.sBelow = "Update D2Pocket on " + (bOwnIsOld ? "your phone" : sTheirs) + ", then join again.";
    } else {
        const auto Kind = [&](const Wifi::Game& tOne) { return std::string(tOne.sGame == "Diablo II" ? "No mod" : "Mod"); };
        const bool bSame = tAsking.tWords.sTitle != "Not the same game";
        tAsking.aSides[0] = {sTheirs, t.sGame, Kind(t)};
        tAsking.aSides[1] = {"Your phone", tOwn.sGame, Kind(tOwn)};
        tAsking.sBelow = bSame ? (tOwn.sGame == "Diablo II" ? "" : "Install the same version on both phones.") : "Open Mods to switch. Your characters stay as they are.";
        if (!bSame || tOwn.sGame != "Diablo II") {
            tAsking.tNext = {"OPEN MODS", [] { Phone::Open(Phone::Page::Mods); }};
        }
    }
    Ask(std::move(tAsking));
}

// ---- fetching kept saves ----

void CancelJoin() {
    Wifi::TheGuest().Leave();
    ToGames();
}

std::string LossText() { return Win32Posix::Wifi::Words(Wifi::TheGuest().LastLoss()); }

void EndNote(bool bStaysOut) {
    if (bStaysOut) {
        gJoining.aStayOut.insert(gJoining.aNotes[gJoining.nNote].sCharacter);
    }
    ++gJoining.nNote;
    NextNote();
}

void PollCollect();
void AfterAskedCollect();

void Choose(Wifi::Choice eChoice) {
    Wifi::TheGuest().Choose(eChoice);
    StartWait(PollCollect, CancelJoin, "Asking " + gJoining.tGame.sHost + "'s phone for newer saves.");
}

void PollCollect() {
    Collected t;
    if (!Wifi::TheGuest().CollectResult(&t)) {
        return;
    }
    Done();
    const Wifi::NoteInfo& tNote = gJoining.aNotes[gJoining.nNote];
    t.tNote.sHost = t.tNote.sHost.empty() ? tNote.sHost : t.tNote.sHost;
    t.tNote.sCharacter = t.tNote.sCharacter.empty() ? tNote.sCharacter : t.tNote.sCharacter;
    t.tNote.bStash |= tNote.bStash;
    if (t.bDied) {
        gJoining.tDied = t;
    }
    const bool bSettled = WifiWords::IsSettled(t);
    if (bSettled) {
        gJoining.aSettled.insert(tNote.nId);
    } else {
        gJoining.aSettled.erase(tNote.nId);
    }
    const auto StaysOpen = [&] {
        Asking tAsking;
        tAsking.tWords = WifiWords::CollectWords(t);
        if (const std::string sLoss = t.eWhat == Collected::Delivered ? LossText() : ""; !sLoss.empty()) {
            tAsking.tWords.aText.push_back(sLoss);
        }
        tAsking.fnBack = CancelJoin;
        tAsking.tNext = {"CONTINUE", [] { EndNote(true); }};
        Ask(std::move(tAsking));
    };
    switch (t.eWhat) {
        case Collected::Delivered:
            gJoining.bTaken = true;
            if (const std::string sLoss = LossText(); bSettled && !sLoss.empty()) {
                Asking tAsking;
                tAsking.tWords = {"Your shared stash", {sLoss}};
                tAsking.fnBack = CancelJoin;
                tAsking.tNext = {"CONTINUE", [] { EndNote(false); }};
                return Ask(std::move(tAsking));
            }
            return bSettled ? EndNote(false) : StaysOpen();
        case Collected::Dropped:
            gJoining.bDropped = true;
            return bSettled ? EndNote(false) : StaysOpen();
        case Collected::Nothing: return EndNote(false);
        case Collected::Unknown: {
            // After CollectFirst the host does keep one, only not for this phone, and CantCollect says so.
            if (gJoining.pfnCollected == AfterAskedCollect || !WifiWords::AsksForNoteToGo(t, tNote, gJoining.tGame)) {
                return EndNote(false);
            }
            gJoining.aSettled.insert(tNote.nId);  // this box is the warning before joining
            Asking tUnknown;
            tUnknown.tWords = WifiWords::UnknownThereWords(tNote);
            tUnknown.fnBack = CancelJoin;
            tUnknown.aInPanel = {{"Yes, don't remind me again", [nId = tNote.nId] {
                                      Wifi::DontRemind(nId);
                                      EndNote(false);
                                  }}};
            tUnknown.tNext = {"CONTINUE", [] { EndNote(false); }};
            return Ask(std::move(tUnknown));
        }
        case Collected::NotNow: return EndNote(true);
        case Collected::OtherVersion:
        case Collected::Failed: return StaysOpen();
        case Collected::AskStash:
        case Collected::AskCharacter: break;
    }
    Asking tAsking;
    tAsking.tWords = WifiWords::CollectWords(t);
    tAsking.sBack = "NOT NOW";
    tAsking.fnBack = [] { Choose(Wifi::Choice::NotNow); };
    if (t.bMayDrop) {
        tAsking.aInPanel.push_back({"Drop it", [] { Choose(Wifi::Choice::Drop); }});
    }
    if (t.eWhat == Collected::AskStash) {
        tAsking.tNext = {t.bDied ? "TAKE THE STASH" : "TAKE BOTH", [] { Choose(Wifi::Choice::Take); }};
    } else {
        tAsking.aInPanel.push_back({"Take the " + t.tNote.sCharacter + " from " + t.tNote.sHost + "'s game", [] { Choose(Wifi::Choice::Take); }});
    }
    Ask(std::move(tAsking));
}

void NextNote() {
    if (gJoining.nNote >= gJoining.aNotes.size()) {
        gJoining.pfnCollected();
        return;
    }
    Wifi::TheGuest().Collect(gJoining.tGame, gJoining.aNotes[gJoining.nNote].nId);
    StartWait(PollCollect, CancelJoin, "Asking " + gJoining.tGame.sHost + "'s phone for newer saves.");
}

void PollNotes() {
    // A note that can't be read asks nothing here: the host knows by itself that it keeps a newer save.
    if (Wifi::Notes(Wifi::Report().sPatchSha, &gJoining.aNotes) == Wifi::NotesState::NotYet) {
        return;
    }
    Done();
    if (!gJoining.sCharacter.empty()) {  // only for the one who joins
        auto& a = gJoining.aNotes;
        a.erase(std::remove_if(a.begin(), a.end(), [](const auto& t) { return t.sCharacter != gJoining.sCharacter; }), a.end());
    }
    gJoining.nNote = 0;
    gJoining.bTaken = gJoining.bDropped = false;
    gJoining.tDied = {};
    NextNote();
}

void CollectThen(void (*pfnCollected)()) {
    gJoining.pfnCollected = pfnCollected;
    StartWait(PollNotes, CancelJoin, "Checking for newer saves from your last Wi-Fi games.");
}

// ---- joining ----

std::string WhyNotJoin(const Character& t) {
    const std::string sWhy = WifiWords::WhyNot(t, gJoining.tGame);
    return !sWhy.empty() ? sWhy : !t.sWhyNot.empty() ? t.sWhyNot : gJoining.aStayOut.count(t.sName) ? "Newer save on " + gJoining.tGame.sHost + "'s phone" : "";
}

void ToPin(const std::string& sSays) {
    gJoining.tPad = WifiWords::NumberPad(WifiWords::NumberPad::Pin, gJoining.tGame.nPinDigits);
    gJoining.sPin.clear();
    gJoining.sPadSays = sSays;
    Go(ShowPin);
}

void ToCharacters() {
    gpFiles.reset();
    ReadThen([](std::vector<Character> aCharacters) {
        gJoining.aCharacters = std::move(aCharacters);
        Go(ShowCharacters);
    }, gJoining.tGame.nPinDigits ? [] { ToPin(""); } : ToGames);
}

void AfterFirstCollect() {
    if (gJoining.tGame.nPinDigits) {
        ToPin("");
    } else {
        ToCharacters();
    }
}

// Goes on with the character as it is on the disk now. If it can't join any more, the player is told.
void ReadJoinerThen(void (*pfnThen)()) {
    void (*const pfnBack)() = gJoining.bAgain ? ToGames : ToCharacters;
    ReadThen([pfnThen, pfnBack](std::vector<Character> aCharacters) {
        gJoining.aCharacters = std::move(aCharacters);
        const auto& a = gJoining.aCharacters;
        Collected tDied = gJoining.tDied.tNote.sCharacter == gJoining.sCharacter ? gJoining.tDied : Collected();
        if (tDied.bDied || std::any_of(a.begin(), a.end(), [](const Character& t) { return t.sName == gJoining.sCharacter && t.bDead; })) {
            tDied.tNote.sHost = gJoining.tGame.sHost;
            tDied.tNote.sCharacter = gJoining.sCharacter;
            return Tell(WifiWords::DiedWords(tDied), pfnBack);
        }
        gJoining.nChosen = FirstThatFits(gJoining.aCharacters, gJoining.sCharacter, WhyNotJoin);
        if (gJoining.nChosen >= 0 && gJoining.aCharacters[gJoining.nChosen].sName == gJoining.sCharacter) {
            gJoining.bStash = gJoining.bStash && HasStash(gJoining.aCharacters[gJoining.nChosen]);
            return pfnThen();
        }
        Tell({gJoining.tGame.sHost + "'s game", {gJoining.sCharacter + " can't join this game any more."}}, pfnBack);
    }, pfnBack);
}

void AskFetched() {
    Asking tAsking;
    tAsking.tWords = WifiWords::FetchedWords(JoinNames(), gJoining.bTaken);
    tAsking.fnBack = gJoining.bAgain ? ToGames : ToCharacters;
    tAsking.tNext = {"JOIN", SendJoin};
    Ask(std::move(tAsking));
}

// The PIN goes out again only by the player's own tap.
void AfterAskedCollect() {
    if (gJoining.aStayOut.count(gJoining.sCharacter)) {
        return gJoining.bAgain ? ToGames() : ToCharacters();
    }
    if (!gJoining.bTaken && !gJoining.bDropped) {
        return Tell(WifiWords::JoinWords(Verdict::CantCollect, JoinNames()), gJoining.bAgain ? ToGames : ToCharacters);
    }
    ReadJoinerThen(AskFetched);
}

void OnJoinVerdict(Verdict eVerdict, const std::string& sWhy) {
    WifiWords::Names n = JoinNames();
    n.sWhy = sWhy;
    const Words tWords = WifiWords::JoinWords(eVerdict, n);
    void (*const pfnBack)() = gJoining.bAgain ? ToGames : ToCharacters;
    switch (eVerdict) {
        case Verdict::EightDigits: gJoining.tGame.nPinDigits = Wifi::kLongPinDigits; [[fallthrough]];
        case Verdict::WrongPin:
        case Verdict::WaitAMinute:
        case Verdict::TooManyPins:
            for (const Wifi::Game& t : Wifi::TheFinder().List()) {
                if (WifiWords::IsSame(t, gJoining.tGame) && t.nPinDigits > gJoining.tGame.nPinDigits) {
                    gJoining.tGame.nPinDigits = t.nPinDigits;
                }
            }
            if (gJoining.tGame.nPinDigits) {
                gJoining.bAgain = false;
                gpFiles.reset();
                return ToPin(tWords.aText[0]);
            }
            return Tell(tWords, ToGames);
        case Verdict::OldGuest:
        case Verdict::OldHost:
        case Verdict::OtherGame:
        case Verdict::OtherData: return AskOther(eVerdict);
        case Verdict::CollectFirst: {
            Asking tAsking;
            tAsking.tWords = tWords;
            tAsking.fnBack = pfnBack;
            tAsking.tNext = {"FETCH IT", [] { CollectThen(AfterAskedCollect); }};
            return Ask(std::move(tAsking));
        }
        case Verdict::BadStash:
        case Verdict::StashUnreadable: {
            Asking tAsking;
            tAsking.tWords = tWords;
            tAsking.fnBack = pfnBack;
            tAsking.tNext = {"JOIN WITHOUT IT", [] {
                                 gJoining.bStash = false;
                                 gJoining.bStashChosen = false;  // for this join only, not the player's own choice to remember
                                 SendJoin();
                             }};
            return Ask(std::move(tAsking));
        }
        case Verdict::Hardcore:
        case Verdict::NotHardcore:
        case Verdict::NeedsExpansion:
        case Verdict::NeedsClassic:
        case Verdict::OldSave:
        case Verdict::NameTaken:
        case Verdict::BadSave:
        case Verdict::CantCollect:
        case Verdict::NoSpaceHere: return Tell(tWords, pfnBack);
        case Verdict::Removed:
            if (gJoining.bMoved) {  // no word of the host's: any phone can say it is that game, and doesn't know the key
                return JoinAnew(gJoining.tGame);
            }
            [[fallthrough]];
        default: return Tell(tWords, ToGames);
    }
}

void PollJoin() {
    Verdict eVerdict;
    std::string sWhy;
    if (!Wifi::TheGuest().Result(&eVerdict, &sWhy)) {
        return;
    }
    Done();
    if (eVerdict != Verdict::Welcome) {
        return OnJoinVerdict(eVerdict, sWhy);
    }
    gLast = {true, true, false, gJoining.tGame, gJoining.sCharacter, gJoining.bStash};
    HoldFiles();
    StartGame(GAMETYPE_LAN_JOIN, gJoining.aCharacters[gJoining.nChosen], WifiWords::AddressText(gJoining.tGame.nAddress, Wifi::kPort));
}

void SendJoin() {
    const Entry eEntry = gJoining.bAgain ? Entry::Again : gJoining.tGame.nPinDigits ? Entry::Pin : Entry::HostAsks;
    Wifi::TheGuest().Join(gJoining.tGame, eEntry, eEntry == Entry::Pin ? gJoining.sPin : "", gJoining.sCharacter, gJoining.bStash);
    StartWait(PollJoin, [] {
        Wifi::TheGuest().Leave();
        gJoining.bAgain ? ToGames() : ToCharacters();
    }, eEntry == Entry::HostAsks ? gJoining.tGame.sHost + " is being asked to let " + gJoining.sCharacter + " in." : "Joining " + gJoining.tGame.sHost + "'s game.");
}

// ---- before a character with a note plays anywhere but with the phone that keeps the newer one ----

struct Alone {
    std::string sCharacter;
    std::function<void()> fnPlay, fnBack, fnJoinThat;
    bool bJoining = false;  // only the notes this host didn't know
    bool bStash = true;     // the shared stash comes along
    bool bDontRemind = false;  // that was the last answer: with nothing more to ask, back to where the question came from
};
Alone gAlone;

void AskAboutNotes();

// False: not read yet. No words: nothing to ask.
bool LookAtNotes(Words* ptWords, Wifi::NoteInfo* ptNote) {
    std::vector<Wifi::NoteInfo> aNotes;
    const Wifi::NotesState eState = Wifi::Notes(Wifi::Report().sPatchSha, &aNotes);
    if (eState == Wifi::NotesState::NotYet) {
        return false;
    }
    if (gAlone.bJoining) {
        aNotes = WifiWords::OpenNotes(std::move(aNotes), gJoining.aSettled);
    }
    if (!gAlone.bStash) {
        aNotes = WifiWords::WithoutStash(std::move(aNotes));
    }
    *ptWords = WifiWords::AloneWords(eState, aNotes, gAlone.sCharacter, ptNote);
    return true;
}

void PollAlone() {
    Words tWords;
    Wifi::NoteInfo tNote;
    if (!LookAtNotes(&tWords, &tNote)) {
        return;
    }
    Done();
    if (tWords.aText.empty()) {
        return gAlone.bDontRemind ? gAlone.fnBack() : gAlone.fnPlay();
    }
    Asking tAsking;
    tAsking.tWords = tWords;
    tAsking.fnBack = gAlone.fnBack;
    tAsking.tNext = {"PLAY ANYWAY", gAlone.fnPlay};
    if (tNote.nId) {
        tAsking.aInPanel = {{"Join " + tNote.sHost + "'s game", gAlone.fnJoinThat},
                            {"Don't remind me", [nId = tNote.nId] {
                                 Wifi::DontRemind(nId);
                                 gAlone.bDontRemind = true;
                                 AskAboutNotes();
                             }}};
    }
    Ask(std::move(tAsking));
}

void AskAboutNotes() { StartWait(PollAlone, gAlone.fnBack, "Checking for newer saves from your last Wi-Fi games."); }

void AskThenJoin() {
    gAlone = {gJoining.sCharacter, SendJoin, [] { gJoining.bAgain ? ToGames() : ToCharacters(); }, ToGames, true, gJoining.bStash};
    AskAboutNotes();
}

// ---- who joins ----

constexpr int kStashTop = 366;

const char* const kStashIsOff = "Bigger stash is off in the game's Options, so your shared stash stays on this phone.";

bool ChosenIsClassic() { return gJoining.nChosen >= 0 && !gJoining.aCharacters[gJoining.nChosen].bExpansion; }
bool StashStays() { return ChosenIsClassic() || !gbStashOn; }

void DrawCharacters() {
    const bool bPin = gJoining.tGame.nPinDigits != 0;
    DrawPanel({kRowX, kStashTop, kRowWidth, 168});
    DrawLine(kRowX + 18, kStashTop + 25, kTextFont, kGold, kLeft, "Your shared stash");
    int nY = kStashTop + 68;
    if (const std::string sFinal = gJoining.nChosen < 0 ? "" : WifiWords::FinalDeath(gJoining.aCharacters[gJoining.nChosen]); !sFinal.empty()) {
        nY += DrawText({kRowX + 18, nY, kRowWidth - 36, 0}, kRed, kLeft, sFinal) + 4;
    }
    if (!bPin) {
        nY += DrawText({kRowX + 18, nY, kRowWidth - 36, 0}, kGold, kLeft, "Without a PIN, this phone can't check who is hosting.") + 4;
    }
    DrawText({kRowX + 18, nY, kRowWidth - 36, 0}, kWhite, kLeft,
             ChosenIsClassic() ? "Classic characters have no shared stash."
             : !gbStashOn      ? kStashIsOff
             : gJoining.bStash ? "You can use its items. Files and Characters has copies from before the game."
                               : "It stays on this phone, untouched. In this game only the Personal tab opens.");
}

void TickCharacters() {
    FillCharacters(gJoining.aCharacters, gJoining.nChosen, "Can join", WhyNotJoin);
    for (const auto& pPart : gScreen.aParts) {
        if (pPart->eKind == Part::kChoice) {
            pPart->bOff = StashStays();
            pPart->bChosen = !pPart->bOff && (pPart->nWhich != 0) == gJoining.bStash;
        }
    }
}

void OnJoin() {
    if (gJoining.nChosen < 0) {
        return;
    }
    const bool bPin = gJoining.tGame.nPinDigits != 0;
    if (gJoining.bStashChosen) {
        Remember(kStashKey, WifiWords::RememberStash(bPin, gJoining.bStash, Remembered(kStashKey)));
    }
    gJoining.sCharacter = gJoining.aCharacters[gJoining.nChosen].sName;
    gJoining.bStash = gJoining.bStash && !StashStays();
    AskThenJoin();
}

void ShowCharacters() {
    gJoining.nChosen = FirstThatFits(gJoining.aCharacters, gJoining.sCharacter.empty() ? gJoining.sLastTime : gJoining.sCharacter, WhyNotJoin);
    gJoining.sCharacter.clear();
    if (!gJoining.bStashChosen) {
        gJoining.bStash = WifiWords::FirstStash(gJoining.tGame.nPinDigits != 0, Remembered(kStashKey));
    }
    if (gJoining.aCharacters.empty()) {
        return Tell(kNoCharacter, ToGames);
    }
    Begin("Who joins " + gJoining.tGame.sHost + "'s game?", DrawCharacters, TickCharacters);
    AddCharacters(4, int(gJoining.aCharacters.size()), [](int nWhich) { gJoining.nChosen = nWhich; });
    Scroll(gJoining.nChosen - 3);
    for (const int nAlong : {1, 0}) {
        Add(Part::kChoice, {nAlong ? 300 : 538, kStashTop + 12, 226, 47}, nAlong ? "Bring it along" : "Leave it at home", [nAlong] {
            gJoining.bStash = nAlong != 0;
            gJoining.bStashChosen = true;
        }, nAlong);
    }
    AddBack("BACK", gJoining.tGame.nPinDigits ? [] { ToPin(""); } : ToGames);
    Part* const pJoin = AddNext("JOIN", OnJoin);
    pJoin->bOff = gJoining.nChosen < 0;
    gScreen.pFirst = pJoin->bOff ? gScreen.pFirst : pJoin;
    TickCharacters();
    TellKept();
}

// ---- the number pad ----

constexpr int kKeyWidth = 96, kKeyHeight = 66, kKeyGap = 10;

void TypeInPad(char c) {
    if (c == '\b') {
        gJoining.tPad.Delete();
    } else {
        gJoining.tPad.Type(c);
    }
    gJoining.sPadSays.clear();
}

// szKeys: rows of the pad, '<' for Delete.
void AddKeys(int nX, int nY, int nColumns, const char* szKeys) {
    for (int i = 0; szKeys[i]; ++i) {
        const char c = szKeys[i] == '<' ? '\b' : szKeys[i];
        if (c == ' ') {
            continue;
        }
        int nWide = 1;  // a key takes the empty places after it, so the D-pad finds it from all above
        for (; szKeys[i + nWide] == ' '; ++nWide) {
        }
        Part* const pKey = Add(Part::kKey, {nX + (kKeyWidth + kKeyGap) * (i % nColumns), nY + (kKeyHeight + kKeyGap) * (i / nColumns),
                                            (kKeyWidth + kKeyGap) * nWide - kKeyGap, kKeyHeight},
                               c == '\b' ? "Delete" : std::string(1, c), [c] { TypeInPad(c); });
        gScreen.pFirst = i ? gScreen.pFirst : pKey;
    }
}

void DrawPin() {
    DrawPanel(kWholePanel);
    const std::string& sHost = gJoining.tGame.sHost;
    int nY = 118;
    nY += DrawText({50, nY, 350, 0}, kWhite, kLeft, "Ask " + sHost + " for the PIN. It is in " + sHost + "'s game menu, under Wi-Fi game.") + 16;
    const std::string& sText = gJoining.tPad.Text();
    for (int i = 0; i < gJoining.tPad.Digits(); ++i) {
        const Box t = {50 + 74 * (i % 4), nY + 66 * (i / 4), 62, 58};
        Fill(t, Palette(0, 0, 0), 255);
        Frame(t, i == int(sText.size()) ? Palette(227, 189, 116) : Palette(96, 76, 44), 2);
        if (i < int(sText.size())) {
            DrawLine(t.nX + t.nWidth / 2, t.nY + 19, kTextFont, kWhite, kCenter, sText.substr(i, 1));  // the title font's 1 looks like !
        }
    }
    nY += 66 * ((gJoining.tPad.Digits() + 3) / 4) + 12;
    if (!gJoining.sPadSays.empty()) {
        nY += DrawText({50, nY, 350, 0}, kRed, kLeft, gJoining.sPadSays) + 10;
    }
    nY += DrawText({50, nY, 350, 0}, kGold, kLeft, kDifficulties[std::min<int>(gJoining.tGame.nDifficulty, 2)]);
    nY += DrawText({50, nY, 350, 0}, kGold, kLeft, WifiWords::KindOf(gJoining.tGame)) + 12;
    DrawText({50, nY, 350, 0}, kWhite, kLeft, "Next you choose your character.");
}

void OnPinEntered() {
    if (gJoining.tPad.IsWhole()) {
        gJoining.sPin = gJoining.tPad.Text();
        ToCharacters();
    }
}

void ShowPin() {
    Begin(gJoining.tGame.sHost + "'s game", DrawPin, [] { gScreen.aParts.back()->bOff = !gJoining.tPad.IsWhole(); });
    AddKeys(440, 128, 3, "1234567890 <");
    Part* const pFirst = gScreen.pFirst;
    AddBack("BACK", ToGames);
    gScreen.pFirst = pFirst;
    gScreen.pfnType = [](char c) { c == '\r' ? OnPinEntered() : TypeInPad(c); };
    AddNext("NEXT", OnPinEntered)->bOff = true;
}

// ---- the address ----

void OnFoundGame(const Wifi::Game& tGame);

void DrawAddress() {
    DrawPanel(kWholePanel);
    int nY = 118;
    nY += DrawText({50, nY, 280, 0}, kWhite, kLeft, "Enter the address of the host's phone.") + 16;
    const Box t = {50, nY, 280, 48};
    Fill(t, Palette(0, 0, 0), 255);
    Frame(t, Palette(227, 189, 116), 2);
    DrawLine(t.nX + 12, t.nY + 14, kTextFont, kGold, kLeft, gJoining.tPad.Text());
    nY += 64;
    if (!gJoining.sPadSays.empty()) {
        nY += DrawText({50, nY, 280, 0}, kRed, kLeft, gJoining.sPadSays) + 10;
    }
    nY += DrawText({50, nY, 280, 0}, kWhite, kLeft, "The host finds it in the game menu, under Wi-Fi game.") + 10;
    DrawText({50, nY, 280, 0}, kWhite, kLeft, "It is four numbers with dots between them.");
}

void ShowAddress();

void PollAsked() {
    Verdict eVerdict;
    Wifi::Game tGame;
    if (!Wifi::TheFinder().Asked(&eVerdict, &tGame)) {
        return;
    }
    Done();
    if (eVerdict == Verdict::Welcome) {
        return OnFoundGame(tGame);
    }
    gJoining.sPadSays = WifiWords::JoinWords(eVerdict, JoinNames()).aText[0];
    Go(ShowAddress);
}

void OnAddressEntered() {
    if (gJoining.tPad.IsWhole()) {
        gJoining.sAddress = gJoining.tPad.Text();
        gJoining.sPadSays.clear();
        Wifi::TheFinder().Ask(gJoining.sAddress);
        StartWait(PollAsked, [] { Go(ShowAddress); }, "Looking for a game at " + gJoining.sAddress + " ...");
    }
}

void ShowAddress() {
    Begin("Enter address", DrawAddress, [] { gScreen.aParts.back()->bOff = !gJoining.tPad.IsWhole(); });
    AddKeys(344, 128, 4, "123<456.789:0  ");
    Part* const pFirst = gScreen.pFirst;
    AddBack("BACK", ToGames);
    gScreen.pFirst = pFirst;
    gScreen.pfnType = [](char c) { c == '\r' ? OnAddressEntered() : TypeInPad(c); };
    AddNext("NEXT", OnAddressEntered)->bOff = true;
}

// ---- the list of games ----

constexpr int kVisibleGames = 4;
constexpr int kGameTop = 78, kGameStep = 82, kGameHeight = 76;

struct Games {
    std::vector<Wifi::Game> aGames;
    bool bReady = false;
    std::string sNotReady;
    int64_t nEmptySinceMs = 0;
    std::vector<Wifi::Game> aHeld;  // the game the finger came down on; empty: none
};
Games gGames;

void OnFoundGame(const Wifi::Game& tGame) {
    const std::string sAddress = gJoining.sAddress;
    gJoining = {};
    gJoining.tGame = tGame;
    gJoining.sAddress = sAddress;
    Wifi::Game tOwn;
    if (!Wifi::Ours(&tOwn)) {
        return ToGames();
    }
    const Verdict eFits = WifiWords::Fits(tGame, tOwn, Fog::D2CheckExpansionGame());
    if (eFits == Verdict::Welcome) {
        CollectThen(AfterFirstCollect);
    } else if (eFits == Verdict::Full || eFits == Verdict::NeedsExpansion) {
        Tell(WifiWords::JoinWords(eFits, JoinNames()), ToGames);
    } else {
        AskOther(eFits);
    }
}

void DrawGames() {
    const Wifi::Finder::State eState = Wifi::TheFinder().Current();
    const auto Whole = [](const char* szTitle, const std::vector<std::string>& aText, Align eAlign) {
        DrawPanel(kWholePanel);
        DrawLine(400, 106, kTextFont, kGold, kCenter, szTitle);
        int nY = 150;
        for (const std::string& sText : aText) {
            nY += DrawText({60, nY, 680, 0}, kWhite, eAlign, sText) + 14;
        }
        return nY;
    };
    if (!gGames.bReady && !gGames.sNotReady.empty()) {
        Whole("Playing together does not work now", {gGames.sNotReady}, kCenter);
    } else if (eState == Wifi::Finder::NoWifi) {
        Whole("No Wi-Fi", {"You are not on a Wi-Fi. Connect both phones to the same one, or use one phone's hotspot."}, kCenter);
    } else if (eState == Wifi::Finder::Off) {
        Whole("No search", {"The search for games could not begin. Choose Enter address. The host finds the address in the game menu, under Wi-Fi game."}, kCenter);
    } else if (gGames.aGames.empty() && NowMs() - gGames.nEmptySinceMs < std::chrono::milliseconds(Wifi::kNothingFoundAfter).count()) {
        Whole("Looking for games ...", {"The other player opens Multiplayer on their phone and chooses Host a game.", "Both phones must be on the same Wi-Fi.",
                                        gGames.bReady ? "" : "Loading ..."}, kCenter);
    } else if (gGames.aGames.empty()) {
        const int nY = Whole("No game found yet", {"1. Is your friend in the game already? It can be found once they have pressed Start the game.",
                                    "2. Are both phones on the same Wi-Fi? Mobile data never works, a guest network often doesn't.",
                                    "3. Hotels and schools often keep phones apart. Then let one phone open its hotspot and connect the other to it.",
                                    "4. Or choose Enter address. The host finds the address in the game menu, under Wi-Fi game."}, kLeft);
        DrawLine(400, nY + 6, kTextFont, kGold, kCenter, "Still looking ...");
    } else {
        Wifi::Game tOwn;
        const bool bOurs = Wifi::Ours(&tOwn);
        DrawPanel({kRowX, 408, kRowWidth, 122});
        DrawText({kRowX + 18, 434, kRowWidth - 36, 0}, kWhite, kCenter,
                 bOurs ? "You are playing " + tOwn.sGame + ". Choose a game to join it." : "Loading ...");
        const int nCount = int(gGames.aGames.size());
        DrawLine(400, 482, kTextFont, kGold, kCenter, nCount > kVisibleGames ? "Games " + std::to_string(gScreen.tWindow.nTop + 1) + " to " +
                 std::to_string(gScreen.tWindow.nTop + kVisibleGames) + " of " + std::to_string(nCount) + ". Still looking ..." : "Still looking ...");
    }
}

// The list has changed: the game the player has in hand, or else the first one shown, keeps its row as far as the list reaches.
void KeepRow(const std::vector<Wifi::Game>& aWas) {
    Part* const pPad = gScreen.pPadWasOn && gScreen.pPadWasOn->eKind == Part::kRow && !gScreen.pPadWasOn->bHidden ? gScreen.pPadWasOn : nullptr;
    const Part* const pInHand = gScreen.pHeld ? gScreen.pHeld : pPad;
    int& nTop = gScreen.tWindow.nTop;
    if (!pInHand && !nTop) {
        return;
    }
    const int nWas = nTop + (pInHand ? pInHand->nWhich : 0), nNow = WifiWords::Follow(aWas, nWas, gGames.aGames);
    if (nNow < 0 || nNow == nWas) {
        return;
    }
    const int nWasTop = nTop;
    gScreen.tWindow.Move(nNow - nWas, int(gGames.aGames.size()));
    gScreen.tDrag.nFromTop += nTop - nWasTop;
    const int nRow = nNow - nTop;
    if (pInHand == pPad && nRow != pPad->nWhich) {
        for (const auto& pPart : gScreen.aParts) {
            if (pPart->eKind == Part::kRow && pPart->nWhich == nRow) {
                PadTo(*pPart);
                gScreen.pPadWasOn = pPart.get();
            }
        }
    }
}

void TickGames() {
    const std::vector<Wifi::Game> aWas = std::move(gGames.aGames);
    if (!gScreen.pHeld) {
        gGames.aHeld.clear();
    } else if (gGames.aHeld.empty() && gScreen.tWindow.nTop + gScreen.pHeld->nWhich < int(aWas.size())) {
        gGames.aHeld = {aWas[gScreen.tWindow.nTop + gScreen.pHeld->nWhich]};
    }
    gGames.aGames = Wifi::TheFinder().List();
    gGames.bReady = Wifi::IsReady(&gGames.sNotReady);
    if (!gGames.bReady && !gGames.sNotReady.empty()) {
        gGames.aGames.clear();
    }
    KeepRow(aWas);
    if (!gGames.aGames.empty()) {
        gGames.nEmptySinceMs = NowMs();
    }
    gScreen.nCount = int(gGames.aGames.size());
    Scroll(0);
    Wifi::Game tOwn;
    const bool bOurs = Wifi::Ours(&tOwn);
    for (const auto& pPart : gScreen.aParts) {
        if (pPart->eKind == Part::kButton && pPart->nWhich == 1) {
            pPart->bOff = !gGames.bReady;
        }
        if (pPart->eKind != Part::kRow) {
            continue;
        }
        const int nGame = gScreen.tWindow.nTop + pPart->nWhich;
        Show(pPart.get(), nGame < gScreen.nCount);
        if (pPart->bHidden) {
            continue;
        }
        WidenRow(pPart.get());
        const Wifi::Game& t = gGames.aGames[nGame];
        const Verdict eFits = bOurs ? WifiWords::Fits(t, tOwn, Fog::D2CheckExpansionGame()) : Verdict::Welcome;
        pPart->sName = t.sHost + "'s game";
        pPart->sDetails = t.sGame + " \xc2\xb7 " + kDifficulties[std::min<int>(t.nDifficulty, 2)] + (t.bExpansion ? " \xc2\xb7 Expansion" : " \xc2\xb7 Classic") +
                          (t.bHardcore ? " \xc2\xb7 Hardcore" : "");
        pPart->sRight = std::to_string(t.nPlayers) + " of " + std::to_string(t.nMaxPlayers);
        pPart->bOff = !bOurs;
        pPart->bDim = eFits != Verdict::Welcome;
        pPart->sRightBelow = !bOurs ? "Loading ..." : pPart->bDim ? WifiWords::RowReason(eFits, tOwn.sGame != "Diablo II") : t.nPinDigits ? "PIN" : "Host lets you in";
        pPart->eRightBelow = pPart->bDim ? kRed : kWhite;
    }
}

// ---- licences ----

std::vector<std::string> gaLicence;
constexpr int kLicenceLines = 19;

void DrawLicences() {
    DrawPanel({kRowX, 78, kRowWidth - kArrowWidth - 6, 450});
    for (int i = 0; i < kLicenceLines && gScreen.tWindow.nTop + i < int(gaLicence.size()); ++i) {
        DrawLine(kRowX + 20, 92 + kLineHeight * i, kTextFont, gScreen.tWindow.nTop + i ? kWhite : kGold, kLeft, gaLicence[gScreen.tWindow.nTop + i]);
    }
}

// The pad has nothing to choose here: its D-pad and stick turn the text, and it stays on Back.
void TickLicences() {
    if (Pad::ActiveDevice() != Pad::kDevicePad) {
        return;
    }
    static int64_t s_nNextMs = 0;
    Pad::PadRaw tRaw{};
    Pad::GetPadRaw(&tRaw);
    const float fStick = tRaw.afAxes[Pad::kAxisLeftY] + tRaw.afAxes[Pad::kAxisRightY];
    const bool bUp = tRaw.nButtons & Pad::ButtonBit(Pad::kPadUp) || fStick < -0.5f, bDown = tRaw.nButtons & Pad::ButtonBit(Pad::kPadDown) || fStick > 0.5f;
    if ((bUp || bDown) && NowMs() >= s_nNextMs) {
        Scroll(bDown ? 2 : -2);
        s_nNextMs = NowMs() + 80;
    }
    PadTo(*gScreen.pFirst);
}

void ShowLicences() {
    if (gaLicence.empty()) {
        const std::string sAll = std::string(Wifi::LicenceCredit()) + "\n\n" + Wifi::LicenceText();
        for (size_t nFrom = 0, nTo; nFrom < sAll.size(); nFrom = nTo + 1) {
            nTo = std::min(sAll.find('\n', nFrom), sAll.size());
            const std::vector<std::string> aLines = Wrap(sAll.substr(nFrom, nTo - nFrom), kRowWidth - kArrowWidth - 46);
            gaLicence.insert(gaLicence.end(), aLines.begin(), aLines.end());
            if (aLines.empty()) {
                gaLicence.push_back("");
            }
        }
    }
    Begin("Licenses", DrawLicences, TickLicences);
    AddScroll(78, 528, kLicenceLines, kLineHeight, kLicenceLines - 2);
    Add(Part::kArea, {kRowX, 78, kRowWidth - kArrowWidth - 6, 450}, "", nullptr);
    gScreen.nCount = int(gaLicence.size());
    AddBack("BACK", [] { Go(ShowGames); });
}

void ToHost();

void ShowGames() {
    Begin("Games on this Wi-Fi", DrawGames, TickGames);
    gGames.nEmptySinceMs = NowMs();
    gGames.aHeld.clear();
    for (int i = 0; i < kVisibleGames; ++i) {
        Add(Part::kRow, {kRowX, kGameTop + kGameStep * i, kRowWidth, kGameHeight}, "", [i] {
            const int nGame = gScreen.tWindow.nTop + i;
            const bool bAnother = !gGames.aHeld.empty() && nGame < int(gGames.aGames.size()) && !WifiWords::IsSame(gGames.aHeld[0], gGames.aGames[nGame]);
            if (nGame < int(gGames.aGames.size()) && !bAnother) {  // the rows may have moved under the finger
                gJoining = {};
                OnFoundGame(gGames.aGames[nGame]);
            }
        }, i);
    }
    AddScroll(kGameTop, kGameTop + kGameStep * kVisibleGames - 6, kVisibleGames, kGameStep, 1);
    AddBack("BACK", ToTitle);
    Add(Part::kButton, {kRowX, 14, 128, kButtonHeight}, "LICENSES", [] { Go(ShowLicences); });
    Add(Part::kButton, {192, kButtonsY, 272, kButtonHeight}, "ENTER ADDRESS", [] {
        gJoining = {};
        gJoining.tPad = WifiWords::NumberPad(WifiWords::NumberPad::Address);
        Go(ShowAddress);
    }, 1);
    gScreen.pFirst = AddNext("HOST A GAME", ToHost);
    gScreen.pFirst->nWhich = 1;
    TickGames();
    for (const auto& pPart : gScreen.aParts) {
        if (pPart->eKind == Part::kRow && pPart->nWhich == 0 && !pPart->bHidden) {
            gScreen.pFirst = pPart.get();
        }
    }
}

// ---- hosting ----

std::string WhyNotHost(const Character& t) { return t.bDead ? "Is dead" : t.sWhyNot; }

const Character& HostCharacter() { return gHosting.aCharacters[gHosting.nChosen]; }

constexpr int kLabelX = 42, kValueX = 200;
bool gbBatteryRestricted = false;
int64_t gnBatteryAskedMs = 0;

void ReadBatterySetting() {
    gnBatteryAskedMs = NowMs();
    gbBatteryRestricted = Wifi::Device::IsBatteryRestricted();
#if D2_WIFI_STAND_IN
    gbBatteryRestricted = getenv("D2_WIFI_RESTRICTED") != nullptr;
#endif
}

void DrawHost() {
    const Character& t = HostCharacter();
    Wifi::Game tKind;
    tKind.bExpansion = t.bExpansion;
    tKind.bHardcore = t.bHardcore;
    DrawPanel(kWholePanel);
    DrawLine(kLabelX, 104, kTextFont, kGold, kLeft, "Character");
    DrawLine(kValueX, 104, kTextFont, kWhite, kLeft, t.sName + ", " + LevelAndClass(t));
    DrawLine(kValueX, 142, kTextFont, kGold, kLeft, "For " + WifiWords::KindOf(tKind) + ".");
    DrawLine(kLabelX, 190, kTextFont, kGold, kLeft, "Difficulty");
    DrawLine(kLabelX, 250, kTextFont, kGold, kLeft, "Who can join");
    DrawLine(kLabelX, 310, kTextFont, kGold, kLeft, "Shared stash");
    DrawLine(kLabelX, 370, kTextFont, kGold, kLeft, "PIN");
    DrawText({kValueX, 370, 560, 0}, kWhite, kLeft, gHosting.bPin ? "A new one each time. In the game: game menu, Wi-Fi game."
                                                                 : "None. Your phone asks you about each player.");
    int nY = 415;
    nY += DrawText({kLabelX, nY, 716, 0}, kWhite, kCenter,
                   HasStash(t)    ? "A copy of " + t.sName + " and of your shared stash from before the game is kept in Files and Characters."
                   : t.bExpansion ? "Your shared stash stays at home, because Bigger stash is off in Options. A copy of " + t.sName + " from before the game is kept in Files and Characters."
                                  : "A copy of " + t.sName + " from before the game is kept in Files and Characters.") + 6;
    DrawText({kLabelX, nY, 716, 0}, kWhite, kCenter, gbBatteryRestricted
             ? "Android limits D2Pocket's battery use: if you leave the app, the game ends after about a minute. You can change that in Android's settings."
             : "When you leave the app, the game waits 2 minutes for you.");
}

enum HostChoice { kDifficulty = 0, kPinOn = 10, kPinOff, kStashAlong, kStashHome };

void TickHost() {
    if (NowMs() - gnBatteryAskedMs >= 1000) {  // the player may come back from Android's settings
        ReadBatterySetting();
    }
    const Character& t = HostCharacter();
    for (const auto& pPart : gScreen.aParts) {
        if (pPart->eKind != Part::kChoice) {
            continue;
        }
        switch (pPart->nWhich) {
            case kPinOn: pPart->bChosen = gHosting.bPin; break;
            case kPinOff: pPart->bChosen = !gHosting.bPin; break;
            case kStashAlong:
            case kStashHome:
                pPart->bOff = !HasStash(t);
                pPart->bChosen = HasStash(t) && gHosting.bStash == (pPart->nWhich == kStashAlong);
                break;
            default:
                pPart->bOff = pPart->nWhich > t.nMostDifficulty;
                pPart->bChosen = pPart->nWhich == gHosting.nDifficulty;
                pPart->sName = std::string(kDifficulties[pPart->nWhich]) + (pPart->bOff ? " (locked)" : "");
        }
    }
}

void OpenHost();

void PollOpened() {
    Verdict eVerdict;
    WifiWords::Names n;
    if (!Wifi::TheHost().Opened(&eVerdict, &n.sWhy)) {
        return;
    }
    Done();
    n.sCharacter = HostCharacter().sName;
    if (eVerdict == Verdict::Welcome) {
        gLast.bThere = false;
        MainMenus::D2IniData_launcher->nDifficulty = uint8_t(gHosting.nDifficulty);
        StartGame(GAMETYPE_LAN_HOST, HostCharacter(), Wifi::TheHost().Show().sAddress);
        return;
    }
    Asking tAsking;
    tAsking.tWords = WifiWords::HostWords(eVerdict, n);
    tAsking.fnBack = [] { Go(ShowHost); };
    if (eVerdict == Verdict::BadStash || eVerdict == Verdict::StashUnreadable) {
        tAsking.tNext = {"HOST WITHOUT IT", [] {
                             gHosting.bStash = false;
                             OpenHost();
                         }};
    }
    Ask(std::move(tAsking));
}

void OpenHost() {
    const Character& t = HostCharacter();
    Wifi::Game tGame;
    if (!Wifi::Ours(&tGame)) {
        return ToGames();
    }
    tGame.sHost = t.sName;
    tGame.nDifficulty = uint8_t(gHosting.nDifficulty);
    tGame.bExpansion = t.bExpansion;
    tGame.bHardcore = t.bHardcore;
    tGame.nMaxPlayers = Wifi::kMostPlayers;
    Wifi::TheHost().Open(tGame, gHosting.bPin, t.sName, gHosting.bStash && HasStash(t));
    StartWait(PollOpened, [] {
        Wifi::TheHost().Close(Wifi::Event::Ended);
        Go(ShowHost);
    }, "The game is being opened.");
}

void AskThenHost() {
    gAlone = {HostCharacter().sName, OpenHost, [] { Go(ShowHost); }, ToGames, false, gHosting.bStash && HasStash(HostCharacter())};
    AskAboutNotes();
}

void OnStartGame() {
    if (Remembered(kNotificationsKey) == 1) {
        return AskThenHost();
    }
    Asking tAsking;
    tAsking.tWords = {"Host a game", {"When you leave the app, a notification can show how long your game still waits. Android may ask you to allow it. "
                                      "Hosting works without it, too."}};
    tAsking.fnBack = [] { Go(ShowHost); };
    tAsking.tNext = {"CONTINUE", [] {
                         Remember(kNotificationsKey, 1);
                         Wifi::Device::AskNotifications();
                         AskThenHost();
                     }};
    Ask(std::move(tAsking));
}

void ChooseHostCharacter(int nWhich) {
    gHosting.nChosen = nWhich;
    gHosting.nDifficulty = HostCharacter().nMostDifficulty;
}

void ShowHostCharacters() {
    Begin("Who hosts the game?", nullptr, [] { FillCharacters(gHosting.aCharacters, gHosting.nChosen, "Can host", WhyNotHost); });
    AddCharacters(6, int(gHosting.aCharacters.size()), [](int nWhich) {
        ChooseHostCharacter(nWhich);
        Go(ShowHost);
    });
    Scroll(gHosting.nChosen - 5);
    AddBack("BACK", [] { Go(ShowHost); });
    gScreen.pfnTick();
    for (const auto& pPart : gScreen.aParts) {
        gScreen.pFirst = pPart->bChosen ? pPart.get() : gScreen.pFirst;
    }
}

void ToHost() {
    ReadThen([](std::vector<Character> aCharacters) {
        gHosting = {};
        gHosting.aCharacters = std::move(aCharacters);
        const int nFirst = FirstThatFits(gHosting.aCharacters, "", WhyNotHost);
        if (nFirst < 0) {
            for (const Character& t : gHosting.aCharacters) {
                if (!t.sWhyNot.empty()) {
                    return Tell({"Your characters", {"The last save or restore is not finished yet: " + t.sWhyNot + ". Nothing is lost.",
                                                     "Try again, or start a character in Single Player to read more."}}, ToGames);
                }
            }
            return Tell(kNoCharacter, ToGames);
        }
        ChooseHostCharacter(nFirst);
        Go(ShowHost);
    }, ToGames);
}

void ShowHost() {
    ReadBatterySetting();
    Begin("Host a game", DrawHost, TickHost);
    Add(Part::kKey, {622, 90, 140, 47}, "Change", [] { Go(ShowHostCharacters); });
    for (int i = 0; i < 3; ++i) {
        Add(Part::kChoice, {kValueX + 191 * i, 176, 180, 47}, "", [i] { gHosting.nDifficulty = i; }, kDifficulty + i);
    }
    Add(Part::kChoice, {kValueX, 236, 276, 47}, "Only with the PIN", [] { gHosting.bPin = true; }, kPinOn);
    Add(Part::kChoice, {kValueX + 286, 236, 276, 47}, "No PIN, ask me", [] { gHosting.bPin = false; }, kPinOff);
    Add(Part::kChoice, {kValueX, 296, 276, 47}, "Bring it along", [] { gHosting.bStash = true; }, kStashAlong);
    Add(Part::kChoice, {kValueX + 286, 296, 276, 47}, "Leave it at home", [] { gHosting.bStash = false; }, kStashHome);
    AddBack("BACK", ToGames);
    gScreen.pFirst = AddNext("START THE GAME", OnStartGame);
    TickHost();
    TellKept();
}

// ---- Join again ----

void SendAgain() {
    if (gJoining.aStayOut.count(gJoining.sCharacter)) {
        return ToGames();
    }
    ReadJoinerThen(AskThenJoin);
}

// As from the list, with its PIN if it has one, but the same character is chosen.
void JoinAnew(Wifi::Game tGame) {
    const std::string sCharacter = gJoining.sCharacter;
    OnFoundGame(tGame);
    gJoining.sLastTime = sCharacter;
}

constexpr int kLookAgainMs = 4000;  // the search asks every second, and a new hosting takes a moment
int64_t gnLookAgainUntilMs = 0;

void PollAgain() {
    std::vector<Wifi::Game> aGames = Wifi::TheFinder().List();
    Verdict eAsked = Verdict::Silent;
    Wifi::Game tAsked;
    const bool bAsked = Wifi::TheFinder().Asked(&eAsked, &tAsked);
    if (bAsked && eAsked == Verdict::Welcome && std::none_of(aGames.begin(), aGames.end(), [&](const auto& t) { return WifiWords::IsSame(t, tAsked); })) {
        aGames.push_back(tAsked);  // some networks hide it from the search
    }
    const int nFound = WifiWords::FindAgain(aGames, gJoining.tGame);
    const bool bSame = nFound >= 0 && WifiWords::IsSame(aGames[nFound], gJoining.tGame);
    Wifi::Game tOwn;
    if (!Wifi::Ours(&tOwn) || (!bSame && (NowMs() < gnLookAgainUntilMs || (nFound < 0 && !bAsked)))) {
        return;
    }
    Done();
    if (nFound < 0) {
        return Tell(WifiWords::JoinWords(eAsked == Verdict::NoWifi ? eAsked : Verdict::Silent, JoinNames()), ToGames);
    }
    if (!bSame && !WifiWords::IsSameHosting(aGames[nFound], gJoining.tGame)) {
        return JoinAnew(aGames[nFound]);
    }
    gJoining.bMoved = !bSame;
    gJoining.tGame = aGames[nFound];
    CollectThen(SendAgain);
}

void ShowAgain() {
    Begin(gJoining.tGame.sHost + "'s game", nullptr, nullptr);
    if (Wifi::TheFinder().Current() == Wifi::Finder::Off) {
        Wifi::TheFinder().Start();
    }
    Wifi::TheFinder().Ask(WifiWords::AddressText(gJoining.tGame.nAddress, gJoining.tGame.nPort));
    gnLookAgainUntilMs = NowMs() + kLookAgainMs;
    StartWait(PollAgain, ToGames, "Looking for " + gJoining.tGame.sHost + "'s game.");
}

#if D2_WIFI_STAND_IN
bool gbAgainSeen = false;
#endif

}  // namespace

void NoteTitleMenu() {
    std::vector<Wifi::NoteInfo> aNotes;
    Wifi::Notes(Wifi::Report().sPatchSha, &aNotes);  // has them read
}

void OpenGames() {
    gWait = {};
    Wifi::Prepare();
#if D2_WIFI_STAND_IN
    // To see Join again without a game: the script's "role Guest game=<id>" is the one that was left.
    if (const char* szAgain = std::exchange(gbAgainSeen, true) ? nullptr : getenv("D2_WIFI_AGAIN")) {
        gLast = {true, true, false, {}, szAgain, true};
        Wifi::TheGuest().Joined(&gLast.tGame);
        if (!getenv("D2_WIFI_NO_AGAIN")) {  // Title menu was chosen
            JoinAgain();
        }
        AfterGame();
        return;
    }
#endif
    if (Remembered(kToldKey) != 1) {
        gAsking = {};
        gAsking.tWords = {"Playing together", {"All phones need the same Wi-Fi, the same D2Pocket and the same game or mod.",
                                               "Download your characters once before the first game, in Files and Characters."}};
        gAsking.fnBack = ToTitle;
        gAsking.tNext = {"CONTINUE", [] {
                             Remember(kToldKey, 1);
                             ToGames();
                         }};
        ShowAsking();
        return;
    }
    gJoining = {};
    Wifi::TheFinder().Start();
    ShowGames();
}

bool MayPlayAlone(const char* szCharacter, bool bExpansion, void (*pfnPlay)(), void (*pfnBack)()) {
    const bool bStash = bExpansion && StashFile::IsOn(::Win32Posix::ModId());
    if (!*szCharacter && !bStash) {
        return true;
    }
    gAlone = {szCharacter, [pfnPlay] { Go(pfnPlay); }, [pfnBack] { Go(pfnBack); }, [] { Go(OpenGames); }, false, bStash};
    Words tWords;
    Wifi::NoteInfo tNote;
    if (LookAtNotes(&tWords, &tNote) && tWords.aText.empty()) {
        return true;
    }
    gWait = {};
    Begin("Single Player", nullptr, nullptr);
    AskAboutNotes();
    return false;
}

bool JoinAgain() {
    gLast.bAgain = gLast.bThere;
    return gLast.bThere;
}

bool AfterGame() {
    if (!std::exchange(gLast.bOurs, false)) {
        return false;
    }
    if (!gLast.bAgain) {
        gpFiles.reset();
    }
    MainMenus::OogCurrentCharSelectionMode = CHAR_SELECTION_SP;
    gWait = {};
    const bool bAgain = std::exchange(gLast.bAgain, false);
    if (bAgain) {
        gJoining = {};
        gJoining.tGame = gLast.tGame;
        gJoining.sCharacter = gLast.sCharacter;
        gJoining.bStash = gLast.bStash;
        gJoining.bAgain = true;
    }
    if (const std::string sLoss = gLast.bThere ? LossText() : ""; !sLoss.empty()) {  // a host's own stash never leaves its phone
        gAsking = {};
        gAsking.tWords = {"Your shared stash", {sLoss}};
        gAsking.sBack = "TITLE MENU";
        gAsking.fnBack = ToTitle;
        if (bAgain) {
            gAsking.tNext = {"JOIN AGAIN", [] { Go(ShowAgain); }};
        }
        ShowAsking();
    } else if (bAgain) {
        ShowAgain();
    } else {
        MainMenus::UIMenuMainMenu();
    }
    return true;
}

}  // namespace D2Launch::Src::WifiScreens

#endif
