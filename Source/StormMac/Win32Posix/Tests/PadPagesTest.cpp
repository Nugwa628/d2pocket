// The pages of the pad where several play: the ring with the party screen, the trade screen's stops, the chat box and the message log.
#include "Source/D2Client/D2Client.globals.h"
#include "Source/D2Client/Game/Game.h"
#include "Source/D2Client/Input/PadGame.h"
#include "Source/D2Client/Input/PagePlaces.h"
#include "Source/D2Client/Input/PanelPages.h"
#include "Source/D2Client/Input/PanelTravel.h"
#include "Source/D2Client/UI/Dialog.h"
#include "Source/D2Client/UI/Inv.data.h"
#include "Source/D2Client/UI/QuestLog.h"
#include "Source/D2Client/UI/StashTabs.h"
#include "Source/D2Client/UI/Text.h"
#include "Source/D2Client/UI/npcmenu.h"
#include "Source/D2Client/UI/ui.h"
#include "Source/D2Client/Unit/Player.h"
#include "Source/D2Client/Unit/UnitSnd.h"
#include "Source/D2Common/Stats/StatsEx.h"
#include "Source/D2Headers/d2_enums.h"
#include "Source/StormMac/Win32Posix/Tests/PadTest.h"

#include <string.h>

#include <vector>

namespace Pad = Win32Posix::Pad;
using D2Client::Input::PanelList;

int g_nPadChecks;
int g_nPadFailures;

// ---- the game around the pages ----

static bool s_abOpen[64];
static eD2GSGameType s_eGame;
static bool s_bStash;
static int s_nTabSteps, s_nPageSteps;
static float s_fX, s_fY;
static std::vector<Pad::PadKey> s_aKeys;

namespace D2Client {
namespace GAME::Game {
eD2GSGameType __stdcall GetD2GSGameType() { return s_eGame; }
}  // namespace GAME::Game
namespace UI::ui {
int ScreenSizeX = 1068;
BOOL __fastcall GetUIFlag(eD2UIvars eUI) { return s_abOpen[eUI]; }
DWORD __fastcall SetUIFlag(eD2UIvars eUI, eD2UIvarsSetType eSet, DWORD) {
    s_abOpen[eUI] = eSet == UI_SET;
    return 1;
}
BOOL PadIsBindingKey() { return 0; }
BOOL PadIsLastConfigRow() { return 0; }
int PadListKeyConfig(Pad::SnapItem*, int) { return 0; }
int PadListStatScreen(Pad::SnapItem*, int) { return 0; }
}  // namespace UI::ui
namespace UI::Inv {
int ScreenSizeY = 600, gnPanelOffsetX = 214, gnPanelOffsetY = -60;
}  // namespace UI::Inv
namespace UI::Text {
uint32_t __stdcall IsScrollingTextActive() { return 0; }
}  // namespace UI::Text
namespace UI::Dialog {
int __stdcall GetDialogCounter() { return 0; }
}  // namespace UI::Dialog
namespace UI::npcmenu {
int __stdcall IsAnyNpcDialogOpen() { return 0; }
}  // namespace UI::npcmenu
namespace UI::QuestLog {
void __fastcall ToggleQuestScreen(DWORD) { s_abOpen[UI_QUESTSCREEN] = !s_abOpen[UI_QUESTSCREEN]; }
}  // namespace UI::QuestLog
namespace UI::Party {
int PadListParty(Pad::SnapItem*, int) { return 0; }
}  // namespace UI::Party
namespace UI::SpellSel {
int PadListSkillList(Pad::SnapItem*, int) { return 0; }
int PadListSkillTree(Pad::SnapItem*, int) { return 0; }
int PadGetSkillTreeTab() { return 0; }
}  // namespace UI::SpellSel
namespace UI::StashTabs {
bool IsShown() { return s_bStash; }
bool StepTab(int nStep) { s_nTabSteps += nStep; return true; }
bool StepPage(int nStep) { s_nPageSteps += nStep; return true; }
}  // namespace UI::StashTabs
namespace UNIT::Player {
struct D2UnitStrc* __stdcall GetPlayerUnitUI() { return nullptr; }
}  // namespace UNIT::Player
namespace UNIT::UnitSnd {
void __fastcall PlayPlayerSound(struct D2UnitStrc*, uint16_t) {}
}  // namespace UNIT::UnitSnd
namespace Input {
void Add(PanelList*, const Pad::PadRect&, Pad::SnapGroup, int) {}
void PointAt(const Pad::PadRect& rc) {
    s_fX = static_cast<float>(rc.nLeft + rc.nRight) * 0.5f;
    s_fY = static_cast<float>(rc.nTop + rc.nBottom) * 0.5f;
}
void PointAt(const PanelList& tList, int iItem) { PointAt(tList.aItems[iItem].rc); }
void AddTravel(PanelList*) {}
bool StepTravelTab(int) { return false; }
uint64_t TravelKey() { return 0; }
uint64_t ScreenKey(bool) { return 1; }
}  // namespace Input
}  // namespace D2Client

namespace D2Common::Stats::StatsEx {
int32_t __stdcall GetUnitStat(struct D2UnitStrc*, eD2UnitStat, uint16_t) { return 0; }
}  // namespace D2Common::Stats::StatsEx

namespace Win32Posix::Pad {
void GetPointer(float* pfX, float* pfY) { *pfX = s_fX, *pfY = s_fY; }
void ReleasePointer() {}
void SetKey(PadKey, bool) {}
void TapKey(PadKey eKey) { s_aKeys.push_back(eKey); }
void ClickAt(PointerButton, float, float) {}
}  // namespace Win32Posix::Pad

// ---- the tests ----

static PanelList s_tList;

static void Open(std::initializer_list<eD2UIvars> aScreens) {
    memset(s_abOpen, 0, sizeof(s_abOpen));
    for (const eD2UIvars e : aScreens) {
        s_abOpen[e] = true;
    }
    s_aKeys.clear();
}

static void List(std::initializer_list<Pad::SnapItem> aItems, int iFirst = -1, int iOffer = -1) {
    s_tList.nItems = 0;
    for (const Pad::SnapItem& t : aItems) {
        s_tList.aItems[s_tList.nItems++] = t;
    }
    s_tList.iFirst = iFirst;
    s_tList.iOffer = iOffer;
}

static uint64_t Press(Pad::Command eCommand, bool bHandBusy = false, bool bSecond = false) {
    Pad::Intent tIntent = {};
    tIntent.eDevice = Pad::kDevicePad;
    (bSecond ? tIntent.nSecondPressed : tIntent.nPressed) = Pad::CommandBit(eCommand);
    Pad::MenuView tView = {};
    tView.nCurrentTab = -1;
    D2Client::Input::StepPages(&tIntent, s_tList, bHandBusy, &tView, 1000);
    return tIntent.nPressed;
}

static bool Only(eD2UIvars eScreen) {
    int nOpen = 0;
    for (const bool b : s_abOpen) {
        nOpen += b;
    }
    return nOpen == 1 && s_abOpen[eScreen];
}

static void TestRing() {
    List({});
    s_fX = 300.0f, s_fY = 300.0f;
    for (const eD2GSGameType eGame : {GAMETYPE_LAN_HOST, GAMETYPE_LAN_JOIN, GAMETYPE_OBNET_HOST, GAMETYPE_OBNET_JOIN, GAMETYPE_BNET}) {
        s_eGame = eGame;
        Open({UI_QUESTSCREEN});
        for (const eD2UIvars e : {UI_PARTYSCREEN, UI_STATSCREEN, UI_INVENTORY, UI_SKILLTREE, UI_QUESTSCREEN}) {
            Press(Pad::kCmdMenuNextTab);
            PAD_CHECK(Only(e));
        }
        Press(Pad::kCmdMenuNextTab);
        Press(Pad::kCmdMenuPrevTab);
        PAD_CHECK(Only(UI_QUESTSCREEN));
        Open({UI_PARTYSCREEN});
        Press(Pad::kCmdMenuNextTab, true);
        PAD_CHECK(Only(UI_PARTYSCREEN));
    }
    for (const eD2GSGameType eGame : {GAMETYPE_SINGLEPLAYER, GAMETYPE_SINGLEPLAYER_UNCAPPED}) {
        s_eGame = eGame;
        Open({UI_QUESTSCREEN});
        Press(Pad::kCmdMenuNextTab);
        PAD_CHECK(Only(UI_STATSCREEN));
        Press(Pad::kCmdMenuPrevTab);
        PAD_CHECK(Only(UI_QUESTSCREEN));
    }
}

// The portraits' flag stays set with a mercenary, a pet or a party: no panel, unlike the mercenary's page.
static void TestRingBesidePortraits() {
    List({});
    s_fX = 300.0f, s_fY = 300.0f;
    const eD2UIvars aRing[] = {UI_STATSCREEN, UI_INVENTORY, UI_SKILLTREE, UI_QUESTSCREEN, UI_PARTYSCREEN};
    for (const eD2GSGameType eGame : {GAMETYPE_SINGLEPLAYER, GAMETYPE_LAN_HOST}) {
        s_eGame = eGame;
        const int nPanels = eGame == GAMETYPE_LAN_HOST ? 5 : 4;
        Open({UI_HIREABLES, UI_STATSCREEN});
        for (int i = 1; i <= nPanels; i++) {
            Press(Pad::kCmdMenuNextTab);
            PAD_CHECK(s_abOpen[aRing[i % nPanels]] && !s_abOpen[aRing[i - 1]] && s_abOpen[UI_HIREABLES]);
        }
        for (int i = nPanels; i > 0; i--) {
            Press(Pad::kCmdMenuPrevTab);
            PAD_CHECK(s_abOpen[aRing[i - 1]] && !s_abOpen[aRing[i % nPanels]] && s_abOpen[UI_HIREABLES]);
        }
        for (const eD2UIvars eLock : {UI_MERCINV, UI_NPCMENU, UI_NPCSHOP, UI_STASH, UI_CUBE}) {
            Open({UI_HIREABLES, UI_INVENTORY, eLock});
            Press(Pad::kCmdMenuNextTab);
            PAD_CHECK(s_abOpen[UI_INVENTORY] && s_abOpen[eLock] && !s_abOpen[UI_SKILLTREE]);
        }
    }
}

static void TestStash() {
    s_eGame = GAMETYPE_LAN_HOST;
    s_bStash = true;
    Open({UI_STASH, UI_INVENTORY});
    Press(Pad::kCmdMenuNextTab, true);
    PAD_CHECK(s_nTabSteps == 1 && s_nPageSteps == 0);
    Press(Pad::kCmdMenuPrevTab, false, true);
    PAD_CHECK(s_nTabSteps == 1 && s_nPageSteps == -1);
    PAD_CHECK(s_abOpen[UI_STASH] && s_abOpen[UI_INVENTORY] && !s_abOpen[UI_PARTYSCREEN]);
    s_bStash = false;
}

// The places of a trade at 1068x600 as the game listed them: an item, the first cell offered, accept, close, gold, the other's item.
static const Pad::SnapItem kInventory = {{814, 373, 843, 402}, Pad::kSnapGrid, 29};
static const Pad::SnapItem kOffer = {{234, 315, 263, 344}, Pad::kSnapGrid, 0};
static const Pad::SnapItem kAccept = {{438, 445, 469, 476}, Pad::kSnapButton, 20};
static const Pad::SnapItem kClose = {{490, 445, 521, 476}, Pad::kSnapButton, 21};
static const Pad::SnapItem kGold = {{617, 453, 638, 472}, Pad::kSnapButton, 22};
static const Pad::SnapItem kTheirs = {{235, 101, 263, 130}, Pad::kSnapOther, 0};

static bool IsAt(const Pad::SnapItem& t) {
    return s_fX >= static_cast<float>(t.rc.nLeft) && s_fX < static_cast<float>(t.rc.nRight) && s_fY >= static_cast<float>(t.rc.nTop) &&
           s_fY < static_cast<float>(t.rc.nBottom);
}

static void TestTrade() {
    s_eGame = GAMETYPE_LAN_HOST;
    Open({UI_MPTRADE, UI_INVENTORY});
    List({kInventory, kOffer, kAccept, kClose, kGold, kTheirs}, 0, 1);
    D2Client::Input::PointAt(kInventory.rc);
    for (const Pad::SnapItem& t : {kOffer, kTheirs, kAccept, kInventory}) {
        Press(Pad::kCmdMenuNextTab);
        PAD_CHECK(IsAt(t));
    }
    for (const Pad::SnapItem& t : {kAccept, kTheirs, kOffer, kInventory}) {
        Press(Pad::kCmdMenuPrevTab);
        PAD_CHECK(IsAt(t));
    }
    PAD_CHECK(s_abOpen[UI_MPTRADE] && s_abOpen[UI_INVENTORY] && !s_abOpen[UI_PARTYSCREEN]);

    const uint64_t nSelect = Pad::CommandBit(Pad::kCmdMenuSelect), nUse = Pad::CommandBit(Pad::kCmdMenuUse);
    D2Client::Input::PointAt(kTheirs.rc);
    PAD_CHECK(Press(Pad::kCmdMenuSelect) == 0);
    PAD_CHECK(Press(Pad::kCmdMenuUse) == 0);
    for (const Pad::SnapItem& t : {kInventory, kOffer, kAccept, kClose, kGold}) {
        D2Client::Input::PointAt(t.rc);
        PAD_CHECK(Press(Pad::kCmdMenuSelect) == nSelect);
    }
    D2Client::Input::PointAt(kInventory.rc);
    PAD_CHECK(Press(Pad::kCmdMenuUse) == nUse);

    // With an item in the hand only the two grids are there.
    List({kInventory, kOffer}, 0, 1);
    Press(Pad::kCmdMenuNextTab, true);
    PAD_CHECK(IsAt(kOffer));
    Press(Pad::kCmdMenuNextTab, true);
    PAD_CHECK(IsAt(kInventory));
    Press(Pad::kCmdMenuPrevTab, true);
    PAD_CHECK(IsAt(kOffer));
}

static void TestChat() {
    List({});
    Open({UI_CHATBOX});
    PAD_CHECK(Press(Pad::kCmdMenuSelect) == 0 && s_aKeys == std::vector<Pad::PadKey>{Pad::kKeyEnter});
    s_aKeys.clear();
    PAD_CHECK(Press(Pad::kCmdMenuUp) == 0 && s_aKeys == std::vector<Pad::PadKey>{Pad::kKeyUp});
    s_aKeys.clear();
    PAD_CHECK(Press(Pad::kCmdMenuDown) == 0 && s_aKeys == std::vector<Pad::PadKey>{Pad::kKeyDown});
    s_aKeys.clear();
    for (const Pad::Command e : {Pad::kCmdMenuUse, Pad::kCmdMenuLeft, Pad::kCmdMenuRight, Pad::kCmdMenuPrevTab, Pad::kCmdMenuNextTab, Pad::kCmdMenuShift}) {
        PAD_CHECK(Press(e) == 0 && s_aKeys.empty() && Only(UI_CHATBOX));
    }
    PAD_CHECK(Press(Pad::kCmdMenuBack) == Pad::CommandBit(Pad::kCmdMenuBack));
}

static void TestMessageLog() {
    const uint64_t nSelect = Pad::CommandBit(Pad::kCmdMenuSelect), nBack = Pad::CommandBit(Pad::kCmdMenuBack);
    const Pad::SnapItem tWrite = {{21, 452, 1038, 466}, Pad::kSnapRow, 1}, tClose = {{21, 476, 1038, 490}, Pad::kSnapRow, 2};
    Open({UI_MSGLOG});
    List({tWrite, tClose}, 0);
    for (const Pad::SnapItem& t : {tWrite, tClose}) {
        D2Client::Input::PointAt(t.rc);
        PAD_CHECK(Press(Pad::kCmdMenuSelect) == nSelect);
    }
    s_fX = 500.0f, s_fY = 200.0f;
    PAD_CHECK(Press(Pad::kCmdMenuSelect) == nBack);
    List({tClose}, 0);
    D2Client::Input::PointAt(tClose.rc);
    PAD_CHECK(Press(Pad::kCmdMenuSelect) == nBack);
}

// Every place is reached from the first by the D-pad alone, and leads back.
static void CheckReached(const char* szWhat) {
    std::vector<std::vector<int>> aTo(s_tList.nItems);
    for (int i = 0; i < s_tList.nItems; i++) {
        D2Client::Input::PointAt(s_tList, i);
        for (const Pad::Direction eDir : {Pad::kDirUp, Pad::kDirDown, Pad::kDirLeft, Pad::kDirRight}) {
            const int iTo = Pad::FindSnap(s_tList.aItems, s_tList.nItems, s_fX, s_fY, eDir);
            if (iTo >= 0) {
                aTo[i].push_back(iTo);
            }
        }
    }
    for (int iFrom = 0; iFrom < s_tList.nItems; iFrom++) {
        std::vector<bool> abSeen(s_tList.nItems);
        std::vector<int> aNext = {iFrom};
        abSeen[iFrom] = true;
        for (size_t i = 0; i < aNext.size(); i++) {
            for (const int iTo : aTo[aNext[i]]) {
                if (!abSeen[iTo]) {
                    abSeen[iTo] = true;
                    aNext.push_back(iTo);
                }
            }
        }
        const bool bAll = static_cast<int>(aNext.size()) == s_tList.nItems;
        if (!bAll) {
            printf("%s: from place %d only %d of %d\n", szWhat, iFrom, static_cast<int>(aNext.size()), s_tList.nItems);
        }
        PAD_CHECK(bAll);
    }
}

static void Put(const Pad::SnapItem& t) {
    s_tList.aItems[s_tList.nItems++] = t;
}

// As the game listed them with seven others, in a hardcore game and one without the loot button, in and out of a party.
static void TestPartyReached() {
    for (int nRows = 1; nRows <= 7; nRows++) {
        for (const bool bHardcore : {false, true}) {
            for (const bool bLeave : {false, true}) {
                List({{{492, 449, 525, 482}, Pad::kSnapButton, 0}});
                if (bLeave) {
                    Put({{441, 75, 495, 96}, Pad::kSnapButton, 1});
                }
                for (int i = 0; i < nRows; i++) {
                    const int nTop = 130 + 38 * i;
                    Put({{404, nTop, 458, nTop + 21}, Pad::kSnapOther, 0});
                    Put({{228, nTop + 7, 249, nTop + 28}, Pad::kSnapOther, 1});
                    if (bHardcore) {
                        Put({{459, nTop, 480, nTop + 21}, Pad::kSnapOther, 2});
                    }
                    Put({{480, nTop, 501, nTop + 21}, Pad::kSnapOther, 3});
                    Put({{501, nTop, 522, nTop + 21}, Pad::kSnapOther, 4});
                }
                CheckReached("party");
            }
        }
    }
}

static void TestTradeReached() {
    List({kAccept, kClose, kGold});
    for (int nRow = 0; nRow < 4; nRow++) {
        for (int nCol = 0; nCol < 10; nCol++) {
            const int nX = 29 * nCol, nY = 29 * nRow, nId = nRow * 10 + nCol;
            Put({{553 + nX, 315 + nY, 582 + nX, 344 + nY}, Pad::kSnapGrid, nId});
            Put({{234 + nX, 315 + nY, 263 + nX, 344 + nY}, Pad::kSnapGrid, nId});
        }
    }
    Put({{552, 444, 585, 477}, Pad::kSnapButton, 1});
    for (const int nCol : {0, 4, 9}) {
        Put({{235 + 29 * nCol, 101, 263 + 29 * nCol, 130}, Pad::kSnapOther, nCol});
        Put({{235 + 29 * nCol, 188, 263 + 29 * nCol, 217}, Pad::kSnapOther, 30 + nCol});
    }
    CheckReached("trade");
}

int main() {
    TestRing();
    TestRingBesidePortraits();
    TestStash();
    TestTrade();
    TestChat();
    TestMessageLog();
    TestPartyReached();
    TestTradeReached();
    printf("%d checks, %d failed\n", g_nPadChecks, g_nPadFailures);
    return g_nPadFailures != 0;
}
