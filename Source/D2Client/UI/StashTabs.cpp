// The bigger stash on the screen (StashTabs.h), drawn from the pictures in the player's own game files.
#include "Source/D2Client/UI/StashTabs.h"

#if !defined(_WIN32) && D2_BACKEND_POSIX

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <algorithm>
#include <map>
#include <random>
#include <string>
#include <vector>

#include "Source/D2CMP/Src/CelCmp.h"
#include "Source/D2Client/Core/Archive.h"
#include "Source/D2Client/D2Client.globals.h"
#include "Source/D2Client/D2GfxDataStrc.h"
#include "Source/D2Client/Engine/Cursor.h"
#include "Source/D2Client/Engine/Gfx.h"
#include "Source/D2Client/Game/Game.h"
#include "Source/D2Client/Game/Msg.h"
#include "Source/D2Client/Sound/Sound.h"
#include "Source/D2Client/UI/Dialog.h"
#include "Source/D2Client/UI/Inv.data.h"
#include "Source/D2Client/UI/Inv.h"
#include "Source/D2Client/UI/StashCube.h"
#include "Source/D2Client/UI/ui.h"
#include "Source/D2Client/Unit/Player.h"
#include "Source/D2Client/Unit/UnitSnd.h"
#include "Source/D2Common/D2UnitStrc.h"
#include "Source/D2Common/D2Common.h"
#include "Source/D2Common/DataTbls/ItemTbls.h"
#include "Source/D2Common/Inventory/Inventory.h"
#include "Source/D2Common/Items/Items.h"
#include "Source/D2Common/Stats/StatsEx.h"
#include "Source/D2Common/Units/Units.h"
#include "Source/D2Game/Player/SharedStacks.h"
#include "Source/D2Headers/D2UnitAccess.h"
#include "Source/D2Headers/d2_enums.h"
#include "Source/D2Lang/D2Lang.h"
#include "Source/D2Win/D2Win.h"
#include "Source/D2gfx/D2gfx.public.h"
#include "Source/Fog/Fog.h"
#include "Source/StormMac/Win32Posix/StashFile.h"
#include "Source/StormMac/Win32Posix/Win32PosixKernelPriv.h"

#define D2_ALLOC_AT(size, szFile, nLine) Fog::Memory::AllocClientMemory((size), (szFile), (nLine), 0)

namespace D2Client::UI::Inv {
// Inv.cpp's, for this file alone.
void DrawStashPage(uint8_t nPage);
bool OpenStashCube();
}  // namespace D2Client::UI::Inv

namespace D2Client::UI::StashTabs {

namespace Pad = ::Win32Posix::Pad;
namespace Font = D2Win::Src::D2WinFont;
using D2Game::PLAYER::SharedStacks::Place;
using StashWire::Tab;

namespace {

// ---- the panel, in its own pixels ----

constexpr int kPanelWidth = 320, kPanelHeight = 432;
constexpr int kCell = 29, kGridColumns = 10, kGridRows = 10;
constexpr int kGridX = 16, kGridY = 63;
constexpr int kSmallGridX = 74, kSmallGridY = 81;  // Personal in Diablo II: 6x8, where the game draws its items
constexpr int kTabHeight = 31;
constexpr int kButtonSize = 32;
constexpr int kSocketY = 385;
constexpr int kSocketX[4] = {116, 168, 220, 272};
constexpr int kGoldRight = 202;
constexpr int kRowMonster = 5;  // of inventory.txt: the shop panel's grid
constexpr int kRowBank = 0xc;
constexpr uint8_t kPagePersonal = 4, kPageShared = 5;

constexpr int kFont8 = 0, kFont16 = 1, kFontFormal10 = 4;
constexpr int kWhite = 0, kGold = 4, kOrange = 8;

constexpr uint16_t kSoundCannot = 0x13;
constexpr int kKeyShift = 0x10, kKeyCtrl = 0x11;  // Windows' numbers
constexpr uint32_t kMessageMs = 6000;

// buysellbtn.dc6: each with its pressed picture after it.
constexpr int kButtonBlank = 0, kButtonClose = 10, kButtonLeft = 12, kButtonRight = 14;

struct Picture {
    int nWidth = 0, nHeight = 0;
    std::vector<int16_t> aPixels;  // -1: nothing there

    Picture(int w, int h) : nWidth(w), nHeight(h), aPixels(static_cast<size_t>(w) * h, -1) {}
    int16_t& At(int x, int y) { return aPixels[static_cast<size_t>(y) * nWidth + x]; }
    int16_t At(int x, int y) const { return aPixels[static_cast<size_t>(y) * nWidth + x]; }
};

struct Rect {
    int x0, y0, x1, y1;
};

// The part rc of tFrom, to nX,nY.
void Paste(Picture& tTo, const Picture& tFrom, Rect rc, int nX, int nY, bool bFlip = false) {
    for (int y = rc.y0; y < rc.y1; y++) {
        for (int x = rc.x0; x < rc.x1; x++) {
            const int nToX = nX + x - rc.x0, nToY = nY + (bFlip ? rc.y1 - 1 - y : y - rc.y0);
            if (x < 0 || y < 0 || x >= tFrom.nWidth || y >= tFrom.nHeight || nToX < 0 || nToY < 0 || nToX >= tTo.nWidth || nToY >= tTo.nHeight) {
                continue;
            }
            if (const int16_t n = tFrom.At(x, y); n >= 0) {
                tTo.At(nToX, nToY) = n;
            }
        }
    }
}

Picture Decode(const DC6* pImage, int nFrame) {
    const DC6Block* pBlock = pImage->pBlocks[nFrame];
    Picture t(pBlock->nWidth, pBlock->nHeight);
    const uint8_t* p = reinterpret_cast<const uint8_t*>(pBlock->data);
    const uint8_t* const pEnd = p + pBlock->nLength;
    for (int x = 0, y = t.nHeight - 1; p < pEnd && y >= 0;) {
        const int n = *p++;
        if (n == 0x80) {
            x = 0;
            y--;
        } else if (n & 0x80) {
            x += n & 0x7f;
        } else {
            for (int i = 0; i < n && p < pEnd; i++, x++, p++) {
                if (x < t.nWidth) {
                    t.At(x, y) = *p;
                }
            }
        }
    }
    return t;
}

void AddInt(std::vector<uint8_t>& a, int32_t n) {
    for (int i = 0; i < 4; i++) {
        a.push_back(static_cast<uint8_t>(static_cast<uint32_t>(n) >> 8 * i));
    }
}

// The four frames of a panel as the game's own have them, so both renderers take it like one.
constexpr Rect kFrames[4] = {{0, 0, 256, 256}, {256, 0, 320, 256}, {0, 256, 256, 432}, {256, 256, 320, 432}};

DC6* Encode(const Picture& t) {
    std::vector<uint8_t> aBlocks[4];
    for (int i = 0; i < 4; i++) {
        const Rect& rc = kFrames[i];
        std::vector<uint8_t> aData;
        for (int y = rc.y1 - 1; y >= rc.y0; y--) {
            for (int x = rc.x0; x < rc.x1;) {
                const bool bEmpty = t.At(x, y) < 0;
                int n = 1;
                while (n < 0x7f && x + n < rc.x1 && (t.At(x + n, y) < 0) == bEmpty) {
                    n++;
                }
                aData.push_back(static_cast<uint8_t>(bEmpty ? 0x80 | n : n));
                for (int k = 0; !bEmpty && k < n; k++) {
                    aData.push_back(static_cast<uint8_t>(t.At(x + k, y)));
                }
                x += n;
            }
            aData.push_back(0x80);
        }
        const int32_t aHead[] = {0, rc.x1 - rc.x0, rc.y1 - rc.y0, 0, 0, 0, 0, static_cast<int32_t>(aData.size())};
        for (const int32_t n : aHead) {
            AddInt(aBlocks[i], n);
        }
        aBlocks[i].insert(aBlocks[i].end(), aData.begin(), aData.end());
        aBlocks[i].insert(aBlocks[i].end(), 3, 0xee);
    }
    std::vector<uint8_t> aFile;
    for (const int32_t n : {6, 1, 0, static_cast<int32_t>(0xeeeeeeee), 1, 4}) {
        AddInt(aFile, n);
    }
    size_t nAt = aFile.size() + 4 * 4;
    for (const auto& a : aBlocks) {
        AddInt(aFile, static_cast<int32_t>(nAt));
        nAt += a.size();
    }
    for (const auto& a : aBlocks) {
        aFile.insert(aFile.end(), a.begin(), a.end());
    }
    void* pFile = D2_ALLOC_AT(aFile.size(), __FILE__, __LINE__);
    memcpy(pFile, aFile.data(), aFile.size());
    DC6* pImage = nullptr;
    char szFile[] = "StashTabs.cpp", szName[] = "stash panel";
    D2CMP::SRC::CelCmp::FixupPointersAndPrepare(static_cast<DC6*>(pFile), &pImage, szFile, __LINE__, -1, szName);
    return pImage;
}

// ---- the player's files ----

// The loader halts on a file that is not there.
DC6* Load(const std::string& sName) {
    std::string sFile = "DATA\\GLOBAL\\" + sName + ".dc6";
    D2MPQFileStrc* pFile = nullptr;
    if (!Fog::Source::SFile::SFileOpenFileThunk(sFile.data(), &pFile)) {
        return nullptr;
    }
    Fog::Source::SFile::ErrorManagerFCloseFile(pFile);
    sFile.resize(sFile.size() - 4);
    return Core::Archive::ImageLoadDC6Ex(sFile.data(), 0);
}

struct Pieces {
    Picture tShop{kPanelWidth, kPanelHeight}, tStone{kPanelWidth, kPanelHeight};
    Picture tTabLit{0, 0}, tTabDark{0, 0};
};

bool LoadPanel(const char* szName, Picture* pt) {
    DC6* p = Load(szName);
    const bool bGood = p && p->nFrames >= 4;
    for (int i = 0; bGood && i < 4; i++) {
        const Picture t = Decode(p, i);
        Paste(*pt, t, {0, 0, t.nWidth, t.nHeight}, kFrames[i].x0, kFrames[i].y0);
    }
    Core::Archive::DC6FreeAndDelete(p);
    return bGood;
}

bool LoadPieces(Pieces* pt) {
    DC6* p = Load("ui\\panel\\buyselltabs");
    const bool bTabs = p && p->nFrames > 4;
    if (bTabs) {
        pt->tTabLit = Decode(p, 0);
        pt->tTabDark = Decode(p, 4);
    }
    Core::Archive::DC6FreeAndDelete(p);
    return bTabs && LoadPanel("ui\\panel\\buysell", &pt->tShop) && LoadPanel("ui\\menu\\questbackground", &pt->tStone);
}

// ---- the state ----

// Where a stack lies in the grid.
struct Spot {
    Place tPlace;
    int nColumn, nRow, nWidth, nHeight;
};
struct StackPage {
    std::vector<Spot> aSpots;
    int nRows = 0;  // of the grid drawn: 4, 6 or 10
};

struct Visit {
    Pieces* pPieces = nullptr;
    DC6* apPanel[StashWire::kTabCount][2] = {};  // [1]: closed, with the reason instead of the grid
    DC6 *pCoin = nullptr, *pSpinner = nullptr;
    std::map<std::string, DC6*> tItems;  // null: the picture is in none of the archives
    std::map<Tab, StackPage> tPages;
    std::map<uint16_t, uint8_t> tCounts;
    Tab eTab = StashWire::kTabPersonal;
    uint32_t nGold = 0;
    StashWire::Text eReason = StashWire::kTextNone;
    std::string sMessage;
    uint32_t nMessageStart = 0;
    int nChosen = -1;
    uint8_t nAmount = 1;
    bool bMove = false;
    bool bPressed = false;
    Target tPressed = {};
};

Visit* s_pVisit;  // null: closed, or the original panel is open
// Until the program ends.
Tab s_eLastTab = StashWire::kTabPersonal;
int s_nLastPage;

// ---- test data ----

bool IsTest() {
    static const bool s_bTest = getenv("D2_STASH_TEST") != nullptr;
    return s_bTest;
}

const std::vector<Place>& TestList(Tab eTab) {
    static std::map<Tab, std::vector<Place>> s_tLists;
    auto [it, bNew] = s_tLists.try_emplace(eTab);
    if (!bNew) {
        return it->second;
    }
    const auto Add = [&](const std::string& s) {
        uint32_t nCode;
        memcpy(&nCode, (s + "    ").data(), 4);
        const int nItem = D2Common::DATATBLS::ItemTbls::ItemsConvertItemCodeToItemClassId(nCode);
        if (nItem >= 0 && D2Common::DATATBLS::ItemTbls::ItemsGetLine(nItem)) {
            it->second.push_back({{}, static_cast<uint16_t>(nItem), 99});
        }
    };
    const auto Words = [&](const char* sz) {
        for (std::string s; *sz; sz += *sz != 0) {
            s.clear();
            while (*sz && *sz != ' ') {
                s += *sz++;
            }
            Add(s);
        }
    };
    char sz[8];
    const bool bMedian = !Win32Posix::ModId().empty();
    if (eTab == StashWire::kTabGems) {
        Words("gcv gfv gsv gzv gpv gcy gfy gsy gly gpy gcb gfb gsb glb gpb gcg gfg gsg glg gpg gcr gfr gsr glr gpr gcw gfw gsw glw gpw skc skf sku skl skz");
    } else if (eTab == StashWire::kTabMaterials) {
        Words("pk1 pk2 pk3 dhn bey mbr tes ceh bet fed toa rvs rvl");
    } else if (eTab == StashWire::kTabRunes) {
        for (int i = 1; i <= (bMedian ? 56 : 33); i++) {
            snprintf(sz, sizeof sz, "r%02d", i);
            Add(sz);
        }
    } else if (eTab == StashWire::kTabMedian && bMedian) {
        Words("eo7 eo8 eo9 ey1 ey2 ey3 ey4 ey5 ey6 ey7 ey8 ey9 et1 0g7 0g8 0g0 0g1 0g2 0g3 0g4 0g5 0g6 b@b zkw zku zkq zkx zky zkr zka zkb zkc "
              "zkd zke zkf quz zog zoh c@c !@B dog");
        for (int i = 1; i < 15; i++) {
            snprintf(sz, sizeof sz, "\xb5%02d", i);
            Add(sz);
        }
        for (int i = 0; i < 20; i++) {
            snprintf(sz, sizeof sz, "%c0+", 'A' + i);
            Add(sz);
        }
    } else if (eTab == StashWire::kTabOrbs && bMedian) {
        it->second = TestList(StashWire::kTabMedian);
    }
    return it->second;
}

void TestAnswer(StashWire::Command eCommand, uint32_t nBits) {
    static bool s_bFilled;
    static uint32_t s_nGold = 3415900;
    static std::map<uint16_t, uint8_t> s_tCounts;
    const auto Send = [](const StashWire::Packet& t) {
        uint8_t a[StashWire::kPacketSize];
        StashWire::Encode(t, a);
        HandlePacket(a);
    };
    const auto SendStack = [&](uint16_t nItem) { Send({StashWire::kStack, StashWire::kTabPersonal, 0, s_tCounts[nItem], nItem}); };
    const char* const szTest = getenv("D2_STASH_TEST");
    fprintf(stderr, "StashTest: command %x bits %08x\n", eCommand, nBits);
    if (!s_bFilled) {
        s_bFilled = true;
        constexpr uint8_t kRunes[] = {31, 24, 40, 17, 22, 12, 35, 28, 19, 14, 16, 11, 9, 7, 13, 5, 6, 4, 3, 5, 2, 2, 1, 1, 0, 1};
        for (int e = StashWire::kTabGems; e < StashWire::kTabCount; e++) {
            const auto& a = TestList(static_cast<Tab>(e));
            for (size_t i = 0; i < a.size() && e != StashWire::kTabOrbs; i++) {
                s_tCounts[a[i].nItemNumber] = e == StashWire::kTabRunes ? (i < sizeof kRunes ? kRunes[i] : 0) : i % 3 ? (i * 7 + 3) % 12 : 0;
            }
        }
    }
    StashWire::OpenTab tOpen;
    StashWire::Take tTake;
    if (eCommand == StashWire::kCmdOpenTab && StashWire::UnpackOpenTab(nBits, &tOpen)) {
        for (const auto& [nItem, nCount] : s_tCounts) {
            SendStack(nItem);
        }
        const auto eReason = static_cast<StashWire::Text>(atoi(szTest));
        Send({StashWire::kState, tOpen.eTab, tOpen.nPage, 0, 0, eReason, s_nGold});
        if (strstr(szTest, "message")) {
            Send({StashWire::kMessage, StashWire::kTabPersonal, 0, 0, 0, StashWire::kTextChanged, 0});
        }
        if (strstr(szTest, "fuzz")) {
            std::mt19937 tRandom(7);
            for (int i = 0; i < 2000000; i++) {
                uint8_t a[StashWire::kPacketSize];
                for (uint8_t& n : a) {
                    n = static_cast<uint8_t>(tRandom() >> (tRandom() % 6 + 2));
                }
                a[0] = StashWire::kPacketId;
                HandlePacket(a);
            }
            fprintf(stderr, "StashTest: fuzz done, tab %d page %d\n", CurrentTab(), CurrentPage());
        }
    } else if (eCommand == StashWire::kCmdTakeStack && StashWire::UnpackTake(nBits, &tTake)) {
        uint8_t& n = s_tCounts[tTake.nItemNumber];
        n -= std::min(n, tTake.nCount);
        SendStack(tTake.nItemNumber);
    } else if (eCommand == StashWire::kCmdGoldIn || eCommand == StashWire::kCmdGoldOut) {
        s_nGold += eCommand == StashWire::kCmdGoldIn ? nBits : 0u - nBits;
        Send({StashWire::kGold, StashWire::kTabPersonal, 0, 0, 0, 0, s_nGold});
    } else if (eCommand == StashWire::kCmdPutOnStack) {
        Send({StashWire::kMessage, StashWire::kTabPersonal, 0, 0, 0, StashWire::kTextNoStack, 0});
    }
}

const std::vector<Place>& ListOf(Tab eTab) {
    const auto& a = D2Game::PLAYER::SharedStacks::ListOf(eTab);
    return IsTest() && a.empty() ? TestList(eTab) : a;
}

// ---- small helpers ----

void Send(StashWire::Command eCommand, uint32_t nBits) {
    if (IsTest()) {
        TestAnswer(eCommand, nBits);
        return;
    }
    GAME::Msg::D2GSSendShortShortShort(0x4f, eCommand, static_cast<int16_t>(StashWire::HighHalf(nBits)), static_cast<int16_t>(StashWire::LowHalf(nBits)));
}

int PanelX() { return Inv::gnPanelOffsetX; }
int PanelY() { return Inv::ScreenSizeY + Inv::gnPanelOffsetY - 479; }

D2UnitStrc* HandItem() {
    D2UnitStrc* pPlayer = UNIT::Player::GetPlayerUnitUI();
    return pPlayer && pPlayer->pInventory ? D2Common::INVENTORY::Inventory::INVENTORYGetHandItem(pPlayer->pInventory) : nullptr;
}

bool IsMedian() { return !ListOf(StashWire::kTabMedian).empty(); }

// The grid of the game's own items in this tab: Personal's, or the shared page's.
bool HasItemGrid() {
    return s_pVisit->eTab == StashWire::kTabPersonal || (s_pVisit->eTab == StashWire::kTabShared && s_pVisit->eReason == StashWire::kTextNone);
}
bool IsBigGrid() {
    D2GridScreenCoordinates t;
    D2Common::DATATBLS::TokTbls::GetGridDimensions(kRowBank, 0, &t);
    return t.nGridCols == kGridColumns && t.nGridRows == kGridRows;
}
bool IsSmallPersonal() { return s_pVisit->eTab == StashWire::kTabPersonal && !IsBigGrid(); }
bool AreStacksOpen() { return s_pVisit->eReason == StashWire::kTextNone || s_pVisit->eReason == StashWire::kTextOtherTables; }
bool IsClosed() {
    return StashWire::IsStackTab(s_pVisit->eTab) ? !AreStacksOpen() : s_pVisit->eTab == StashWire::kTabShared && !HasItemGrid();
}

const StackPage& PageOf(Tab eTab) {
    auto [it, bNew] = s_pVisit->tPages.try_emplace(eTab);
    StackPage& t = it->second;
    if (!bNew) {
        return t;
    }
    int nColumn = 0, nRow = 0, nHeight = 0;
    for (const Place& tPlace : ListOf(eTab)) {
        const D2ItemsTxt* pLine = D2Common::DATATBLS::ItemTbls::ItemsGetLine(tPlace.nItemNumber);
        if (!pLine) {
            continue;
        }
        if (nColumn && (pLine->bInvHeight != nHeight || nColumn + pLine->bInvWidth > kGridColumns)) {
            nColumn = 0;
            nRow += nHeight;
        }
        nHeight = pLine->bInvHeight;
        if (nRow + nHeight > kGridRows) {
            fprintf(stderr, "stash: no room on tab %d for item %u\n", eTab, tPlace.nItemNumber);
            break;
        }
        t.aSpots.push_back({tPlace, nColumn, nRow, pLine->bInvWidth, pLine->bInvHeight});
        nColumn += pLine->bInvWidth;
    }
    const int nUsed = t.aSpots.empty() ? 0 : nRow + nHeight;
    t.nRows = nUsed <= 4 ? 4 : nUsed <= 6 ? 6 : kGridRows;
    return t;
}

const Spot* FindSpot(int nItemNumber) {
    if (!StashWire::IsStackTab(s_pVisit->eTab)) {
        return nullptr;
    }
    for (const Spot& t : PageOf(s_pVisit->eTab).aSpots) {
        if (t.tPlace.nItemNumber == nItemNumber) {
            return &t;
        }
    }
    return nullptr;
}

// Where the chosen stack's name, count and buttons are: beside the cube, or below a high grid.
struct ChosenLayout {
    int nNameX, nNameY, nStoredX, nStoredY;
    int nTakeX, nTakeY, nTakeStep;
    int nCubeX, nBagX, nArrowY;
    bool bWords;
};
ChosenLayout ChosenAt(int nRows) {
    if (nRows == kGridRows) {
        return {14, 373, 306, 373, 14, kSocketY, 34, 122, 156, kSocketY, false};
    }
    const int nDown = nRows == 4 ? 0 : 39;
    return {130, 222 + nDown, 130, 240 + nDown, 130, 252 + nDown, 40, 130, 210, 298 + nDown, true};
}

// ---- pictures ----

void PasteStone(Picture& t, Rect rc) {
    constexpr int kHeight = 188;
    int k = 0;
    for (int y = rc.y0; y < rc.y1; y += kHeight, k++) {
        const int h = std::min(kHeight, rc.y1 - y);
        const int nTop = k % 2 ? 34 + kHeight - h : 34;
        Paste(t, s_pVisit->pPieces->tStone, {rc.x0, nTop, rc.x1, nTop + h}, rc.x0, y, k % 2);
    }
}

int TabLeft(int i, int nTabs) { return (i * kPanelWidth * 2 + nTabs) / (nTabs * 2); }

DC6* MakePanel(bool bClosed) {
    const Tab eTab = s_pVisit->eTab;
    const Picture &tShop = s_pVisit->pPieces->tShop, &tStone = s_pVisit->pPieces->tStone;
    Picture t = tShop;
    if (bClosed) {
        PasteStone(t, {2, 32, 318, 383});
    } else if (IsSmallPersonal()) {
        constexpr int W = 6 * kCell, H = 8 * kCell, X = kSmallGridX, Y = kSmallGridY;
        PasteStone(t, {2, 32, 318, 356});
        Paste(t, tShop, {14, 61, 16 + W, 63 + H}, X - 2, Y - 2);
        Paste(t, tShop, {305, 61, 308, 63 + H}, X + W - 1, Y - 2);
        Paste(t, tShop, {14, 351, 16 + W, 356}, X - 2, Y + H - 2);
        Paste(t, tShop, {305, 351, 308, 356}, X + W - 1, Y + H - 2);
    } else if (StashWire::IsStackTab(eTab)) {
        const int nRows = PageOf(eTab).nRows;
        if (nRows == kGridRows) {
            PasteStone(t, {2, 356, 318, 383});
        } else {
            PasteStone(t, {2, 32, 318, 383});
            Paste(t, tShop, {14, 61, 308, 63 + nRows * kCell}, 14, 61);
            Paste(t, tShop, {14, 351, 308, 356}, 14, 62 + nRows * kCell);
        }
    }
    for (int i = 0; i < 2 && (eTab != StashWire::kTabShared || bClosed); i++) {
        Paste(t, tStone, {40, 120, 80, 160}, kSocketX[i] - 4, kSocketY - 3);
    }
    Tab aeTabs[StashWire::kTabCount];
    const int nTabs = ListTabs(aeTabs);
    for (int i = 0; i < nTabs; i++) {
        const Picture& tTab = aeTabs[i] == eTab ? s_pVisit->pPieces->tTabLit : s_pVisit->pPieces->tTabDark;
        const int x = TabLeft(i, nTabs), w = TabLeft(i + 1, nTabs) - x, nLeft = w / 2;
        Paste(t, tTab, {0, 0, nLeft, kTabHeight}, x, 0);
        Paste(t, tTab, {tTab.nWidth - (w - nLeft), 0, tTab.nWidth, kTabHeight}, x + nLeft, 0);
    }
    return Encode(t);
}

DC6* ItemImage(const D2ItemsTxt* pLine) {
    const std::string sName(pLine->szInvFile, strnlen(pLine->szInvFile, sizeof pLine->szInvFile));
    auto [it, bNew] = s_pVisit->tItems.try_emplace(sName);
    if (bNew && !sName.empty()) {
        it->second = Load("items\\" + sName);
    }
    return it->second;
}

// ---- drawing ----

void DrawFrame(DC6* pImage, int nFrame, int nX, int nY, DRAWMODE eMode = DRAW_SOLID) {
    if (!pImage || nFrame >= pImage->nFrames) {
        return;
    }
    D2GfxDataStrc t;
    memset(&t, 0, sizeof t);
    t.pDC6 = pImage;
    t.nFrameNumber = nFrame;
    D2gfx::D2GFX::DrawImage(&t, PanelX() + nX, PanelY() + nY + pImage->pBlocks[nFrame]->nHeight - 1, -1, eMode, nullptr);
}

using Wide = uint16_t[256];

void Widen(const std::string& s, Wide& wsz) {
    std::string sCopy = s.substr(0, 255);
    memset(wsz, 0, sizeof wsz);
    D2Lang::Unicode::UNISYS::win2Unicode(wsz, sCopy.data(), 255);
}

enum Align { kLeft, kCentre, kRight };

int WidthOf(uint16_t* wsz, int nFont) {
    const int nOld = Font::SetAndReturnLastFont(nFont);
    const int nWidth = Font::DrawText0(wsz);
    Font::SetAndReturnLastFont(nOld);
    return nWidth;
}
int WidthOf(const std::string& s, int nFont) {
    Wide wsz;
    Widen(s, wsz);
    return WidthOf(wsz, nFont);
}

void DrawText(uint16_t* wsz, int nX, int nBase, int nColor, int nFont, Align eAlign = kLeft) {
    const int nOld = Font::SetAndReturnLastFont(nFont);
    const int nWidth = eAlign == kLeft ? 0 : Font::DrawText0(wsz);
    Font::D2WinFontDrawText(wsz, PanelX() + nX - (eAlign == kCentre ? nWidth / 2 : nWidth), PanelY() + nBase, nColor, 0);
    Font::SetAndReturnLastFont(nOld);
}
void DrawText(const std::string& s, int nX, int nBase, int nColor, int nFont, Align eAlign = kLeft) {
    Wide wsz;
    Widen(s, wsz);
    DrawText(wsz, nX, nBase, nColor, nFont, eAlign);
}

std::vector<std::string> Wrap(const std::string& s, int nWidth, int nFont) {
    std::vector<std::string> aLines(1);
    for (size_t i = 0; i < s.size();) {
        const size_t nEnd = std::min(s.find(' ', i), s.size());
        const std::string sWord = s.substr(i, nEnd - i);
        std::string& sLine = aLines.back();
        if (!sLine.empty() && WidthOf(sLine + " " + sWord, nFont) > nWidth) {
            aLines.push_back(sWord);
        } else {
            sLine += (sLine.empty() ? "" : " ") + sWord;
        }
        i = nEnd + 1;
    }
    return aLines;
}

const char* TabName(Tab eTab) {
    constexpr const char* kNames[] = {"Personal", "Shared", "Gems", "Materials", "Runes", "Median", "Orbs"};
    static_assert(std::size(kNames) == StashWire::kTabCount);
    return kNames[eTab];
}

// The item's name, one line, without the game's colour marks.
void ItemName(uint16_t nItemNumber, Wide& wsz) {
    const D2ItemsTxt* pLine = D2Common::DATATBLS::ItemTbls::ItemsGetLine(nItemNumber);
    const uint16_t* pwsz = D2Lang::StrTable::strtable::GetLocaleString(static_cast<uint16_t>(pLine->wNameStr));
    size_t n = 0;
    for (; *pwsz && n + 1 < std::size(wsz); pwsz++) {
        if (*pwsz == 0xff && pwsz[1] == 'c' && pwsz[2]) {
            pwsz += 2;
        } else {
            wsz[n++] = *pwsz == '\n' ? ' ' : *pwsz;
        }
    }
    wsz[n] = 0;
}

std::string Format(const char* szFormat, ...) __attribute__((format(printf, 1, 2)));
std::string Format(const char* szFormat, ...) {
    char sz[256];
    va_list va;
    va_start(va, szFormat);
    vsnprintf(sz, sizeof sz, szFormat, va);
    va_end(va);
    return sz;
}

bool IsHeldDown(TargetKind eKind) { return s_pVisit->bPressed && s_pVisit->tPressed.eKind == eKind; }

void DrawButton(TargetKind eKind, int nFrame, int nX, int nY, const char* szLabel = nullptr, bool bLit = false) {
    const bool bDown = bLit || IsHeldDown(eKind);
    DrawFrame(ui::GetBuySellBtnDC6(), nFrame + bDown, nX, nY);
    if (szLabel) {
        DrawText(szLabel, nX + 16, nY + 21, bLit ? kGold : kWhite, strlen(szLabel) > 1 ? kFont8 : kFont16, kCentre);
    }
}

void DrawTabs() {
    Tab aeTabs[StashWire::kTabCount];
    const int nTabs = ListTabs(aeTabs);
    const int nFont = nTabs < 6 ? kFont8 : kFontFormal10;
    for (int i = 0; i < nTabs; i++) {
        const int x = TabLeft(i, nTabs), w = TabLeft(i + 1, nTabs) - x;
        const char* szName = TabName(aeTabs[i]);
        if (WidthOf(szName, nFont) > w - 2) {
            szName = aeTabs[i] == StashWire::kTabMaterials ? "Mats" : aeTabs[i] == StashWire::kTabPersonal ? "Person" : szName;
        }
        DrawText(szName, x + w / 2, 21, aeTabs[i] == s_pVisit->eTab ? kGold : kWhite, nFont, kCentre);
    }
}

void DrawStacks() {
    const StackPage& tPage = PageOf(s_pVisit->eTab);
    for (const Spot& t : tPage.aSpots) {
        const D2ItemsTxt* pLine = D2Common::DATATBLS::ItemTbls::ItemsGetLine(t.tPlace.nItemNumber);
        const int x = kGridX + t.nColumn * kCell, y = kGridY + t.nRow * kCell, w = t.nWidth * kCell, h = t.nHeight * kCell;
        const int nCount = CountOf(t.tPlace.nItemNumber);
        if (t.tPlace.nItemNumber == s_pVisit->nChosen) {
            Engine::Gfx::DrawSolidRectExBySize(PanelX() + x, PanelY() + y, w, h, Inv::gaInvHighlightColors[1], DRAW_VERYTRANSPARENT);
        }
        if (DC6* pImage = ItemImage(pLine)) {
            const DC6Block* pBlock = pImage->pBlocks[0];
            DrawFrame(pImage, 0, x + (w - pBlock->nWidth) / 2, y + (h - pBlock->nHeight) / 2, nCount ? DRAW_SOLID : DRAW_VERYTRANSPARENT);
        } else {
            Wide wsz;
            ItemName(t.tPlace.nItemNumber, wsz);
            int nBase = y + 11;
            for (uint16_t* p = wsz; *p && nBase <= y + h;) {
                uint16_t* pEnd = p;
                while (*pEnd && *pEnd != ' ') {
                    pEnd++;
                }
                const uint16_t cEnd = *pEnd;
                *pEnd = 0;
                DrawText(p, x + 1, nBase, kWhite, kFontFormal10);
                nBase += 10;
                p = cEnd ? pEnd + 1 : pEnd;
            }
        }
        if (nCount) {
            DrawText(Format("%d", nCount), x + w - 2, y + h - 2, kWhite, kFont8, kRight);
        }
    }
}

void DrawChosen() {
    if (s_pVisit->nChosen < 0) {
        return;
    }
    const auto nItem = static_cast<uint16_t>(s_pVisit->nChosen);
    const ChosenLayout t = ChosenAt(PageOf(s_pVisit->eTab).nRows);
    const std::string sStored = Format("%d stored", CountOf(nItem));
    DrawText(sStored, t.nStoredX, t.nStoredY, kWhite, kFont8, t.bWords ? kLeft : kRight);
    Wide wsz;
    ItemName(nItem, wsz);
    const int nRoom = 306 - t.nNameX - (t.bWords ? 0 : WidthOf(sStored, kFont8) + 8);
    DrawText(wsz, t.nNameX, t.nNameY, kOrange, WidthOf(wsz, kFont16) <= nRoom ? kFont16 : WidthOf(wsz, kFont8) <= nRoom ? kFont8 : kFontFormal10);
    const struct {
        TargetKind eKind;
        const char* szLabel;
        uint8_t nCount;
    } aTakes[] = {{kTargetTakeOne, "1", 1}, {kTargetTakeThree, "3", 3}, {kTargetTakeMax, "Max", StashWire::kTakeMax}};
    for (int i = 0; i < 3; i++) {
        DrawButton(aTakes[i].eKind, kButtonBlank, t.nTakeX + i * t.nTakeStep, t.nTakeY, aTakes[i].szLabel, s_pVisit->nAmount == aTakes[i].nCount);
    }
    DrawButton(kTargetToCube, kButtonLeft, t.nCubeX, t.nArrowY);
    DrawButton(kTargetToBag, kButtonRight, t.nBagX, t.nArrowY);
    if (t.bWords) {
        DrawText("Cube", t.nCubeX + 36, t.nArrowY + 20, kWhite, kFont8);
        DrawText("Bag", t.nBagX + 36, t.nArrowY + 20, kWhite, kFont8);
    }
}

void DrawGoldLine() {
    const bool bShared = s_pVisit->eTab == StashWire::kTabShared;
    const uint32_t nGold = bShared ? s_pVisit->nGold : D2Common::Stats::StatsEx::StatsGetCurrentStat(UNIT::Player::GetPlayerUnitUI(), UNITSTAT_goldbank, 0);
    DrawFrame(s_pVisit->pCoin, IsHeldDown(kTargetGold), 17, 362 + IsHeldDown(kTargetGold));
    DrawText(Format("%u", nGold), 40, 377, kWhite, kFont16);
    if (bShared) {
        DrawText(Format("Max: %u", StashFile::kMaxGold), 306, 377, kWhite, kFont8, kRight);
        return;
    }
    DrawText(Format("Gold Max: %u", D2Common::Units::GetStashGoldLimit(UNIT::Player::GetPlayerUnitUI())), 160, 56, kWhite, kFont8, kCentre);
}

// Not over a tooltip of the game's own: that belongs to an item.
void DrawTip() {
    Target aTargets[kMaxTargets];
    const int nTargets = ListTargets(aTargets, kMaxTargets);
    const int nX = Cursor::GetMouseX(), nY = Cursor::GetMouseY();
    for (const Target& t : std::vector<Target>(aTargets, aTargets + nTargets)) {
        if (nX < t.rc.nLeft || nX >= t.rc.nRight || nY < t.rc.nTop || nY >= t.rc.nBottom) {
            continue;
        }
        Wide wsz;
        const char* sz = t.eKind == kTargetStoreAll ? "Store all"
                         : t.eKind == kTargetClose  ? "Close"
                         : t.eKind == kTargetToBag  ? "To the bag"
                         : t.eKind == kTargetToCube ? "To the cube"
                                                    : nullptr;
        if (sz) {
            Widen(sz, wsz);
        } else if (t.eKind == kTargetStack && !HandItem()) {
            ItemName(static_cast<uint16_t>(t.nCode), wsz);
        } else {
            return;
        }
        const int nOld = Font::SetAndReturnLastFont(kFont16);
        const int nLeft = (t.rc.nLeft + t.rc.nRight - Font::DrawText0(wsz)) / 2;
        Font::TextTooltipSetAttributes(wsz, std::max(nLeft, PanelX()), t.rc.nTop, 0, 0);
        Font::SetAndReturnLastFont(nOld);
        return;
    }
}

void DrawMessage() {
    if (s_pVisit->sMessage.empty() || GetTickCount() - s_pVisit->nMessageStart > kMessageMs) {
        return;
    }
    const std::vector<std::string> aLines = Wrap(s_pVisit->sMessage, 270, kFont8);
    const int nHeight = static_cast<int>(aLines.size()) * 16 + 12;
    int nBase = 208 - nHeight / 2;
    Engine::Gfx::DrawSolidRectExBySize(PanelX() + 16, PanelY() + nBase, 290, nHeight, 0, DRAW_LESSTRANSPARENT);
    for (const std::string& s : aLines) {
        DrawText(s, 161, nBase += 16, kWhite, kFont8, kCentre);
    }
}

// ---- what can be pressed ----

Pad::PadRect ScreenRect(int nX, int nY, int nWidth, int nHeight) {
    return {PanelX() + nX, PanelY() + nY, PanelX() + nX + nWidth, PanelY() + nY + nHeight};
}

bool IsIn(const Pad::PadRect& rc, int nX, int nY) { return nX >= rc.nLeft && nX < rc.nRight && nY >= rc.nTop && nY < rc.nBottom; }

bool TargetAt(int nX, int nY, Target* pt) {
    Target aTargets[kMaxTargets];
    const int nTargets = ListTargets(aTargets, kMaxTargets);
    for (int i = 0; i < nTargets; i++) {
        if (IsIn(aTargets[i].rc, nX, nY)) {
            *pt = aTargets[i];
            return true;
        }
    }
    return false;
}

bool IsKeyDown(int nKey) { return (GetAsyncKeyState(nKey) & 0x8000) != 0; }

void CannotSound() { UNIT::UnitSnd::PlayPlayerSound(UNIT::Player::GetPlayerUnitUI(), kSoundCannot); }

D2UnitStrc* ItemAt(const D2GridScreenCoordinates& t, uint8_t nPage, int nX, int nY) {
    const int nColumn = (nX - t.nPixelLeft) / kCell, nRow = (nY - t.nTop) / kCell;
    if (nX < t.nPixelLeft || nY < t.nTop || nColumn >= t.nGridCols || nRow >= t.nGridRows) {
        return nullptr;
    }
    D2UnitStrc* pPlayer = UNIT::Player::GetPlayerUnitUI();
    const int nRecord = D2Common::Units::GetInventoryRecordId(pPlayer, nPage, GAME::Game::CheckExpansion());
    int nItemX, nItemY;
    return D2Common::INVENTORY::Inventory::GetUnitAndXAndY(pPlayer->pInventory, nColumn, nRow, &nItemX, &nItemY, nRecord, nPage);
}

void SetTab(Tab eTab, int nPage) {
    if (s_pVisit->eTab == eTab && s_nLastPage == nPage) {
        return;
    }
    if (Dialog::GetDialogCounter()) {
        ui::CloseCurrentDialog();
    }
    s_pVisit->eTab = eTab;
    s_pVisit->nChosen = -1;
    s_pVisit->bPressed = false;
    if (eTab == StashWire::kTabShared) {
        s_nLastPage = nPage;
    }
    Inv::ResetHoverAndContextState();
    ui::SendMouseMoveMessage();
}

bool IsRefusal(uint16_t nText) {
    return nText != StashWire::kTextNotShown && nText != StashWire::kTextLeftOver && nText != StashWire::kTextChanged;
}

void EndVisit() {
    if (!s_pVisit) {
        return;
    }
    Visit* p = s_pVisit;
    s_pVisit = nullptr;
    for (auto& apPanel : p->apPanel) {
        for (DC6* pPanel : apPanel) {
            Core::Archive::DC6FreeAndDelete(pPanel);
        }
    }
    for (const auto& [sName, pImage] : p->tItems) {
        Core::Archive::DC6FreeAndDelete(pImage);
    }
    Core::Archive::DC6FreeAndDelete(p->pCoin);
    Core::Archive::DC6FreeAndDelete(p->pSpinner);
    delete p->pPieces;
    delete p;
}

}  // namespace

// ---- what is open ----

bool IsShown() { return s_pVisit != nullptr; }
Tab CurrentTab() { return s_pVisit ? s_pVisit->eTab : StashWire::kTabPersonal; }
int CurrentPage() { return s_nLastPage; }
StashWire::Text ClosedReason() { return s_pVisit ? s_pVisit->eReason : StashWire::kTextNone; }

int ListTabs(Tab (&aeTabs)[StashWire::kTabCount]) {
    int n = 0;
    for (int e = 0; e < StashWire::kTabCount; e++) {
        const auto eTab = static_cast<Tab>(e);
        if (eTab < StashWire::kTabMedian || !ListOf(eTab).empty()) {
            aeTabs[n++] = eTab;
        }
    }
    return n;
}

// ---- changing it ----

bool OpenTab(Tab eTab, int nPage) {
    Tab aeTabs[StashWire::kTabCount];
    const int nTabs = ListTabs(aeTabs);
    if (!s_pVisit || std::find(aeTabs, aeTabs + nTabs, eTab) == aeTabs + nTabs || nPage < 0 ||
        nPage >= (eTab == StashWire::kTabShared ? StashWire::kSharedPages : 1)) {
        return false;
    }
    Send(StashWire::kCmdOpenTab, StashWire::PackOpenTab({eTab, static_cast<uint8_t>(nPage)}));
    return true;
}

bool StepTab(int nStep) {
    if (!s_pVisit) {
        return false;
    }
    Tab aeTabs[StashWire::kTabCount];
    const int nTabs = ListTabs(aeTabs);
    const int i = static_cast<int>(std::find(aeTabs, aeTabs + nTabs, s_pVisit->eTab) - aeTabs);
    const Tab eTab = aeTabs[(i + nStep + nTabs) % nTabs];
    return OpenTab(eTab, eTab == StashWire::kTabShared ? s_nLastPage : 0);
}

bool StepPage(int nStep) {
    if (!s_pVisit || s_pVisit->eTab != StashWire::kTabShared || IsClosed()) {
        return false;
    }
    return OpenTab(StashWire::kTabShared, (s_nLastPage + nStep + StashWire::kSharedPages) % StashWire::kSharedPages);
}

// ---- what can be pressed ----

int ListTargets(Target* pTargets, int nMax) {
    if (!s_pVisit) {
        return 0;
    }
    int n = 0;
    const auto Add = [&](TargetKind eKind, uint32_t nCode, int nX, int nY, int nWidth = kButtonSize, int nHeight = kButtonSize) {
        if (n < nMax) {
            pTargets[n++] = {ScreenRect(nX, nY, nWidth, nHeight), eKind, nCode};
        }
    };
    const Tab eTab = s_pVisit->eTab;
    Tab aeTabs[StashWire::kTabCount];
    const int nTabs = ListTabs(aeTabs);
    for (int i = 0; i < nTabs; i++) {
        Add(kTargetTab, aeTabs[i], TabLeft(i, nTabs), 0, TabLeft(i + 1, nTabs) - TabLeft(i, nTabs), kTabHeight);
    }
    if (HasItemGrid()) {
        Inv::InitializeiInventoryPages();
        const D2GridScreenCoordinates& t = Inv::pBigBankPageGridScreenCoordinates;
        Add(kTargetGrid, eTab == StashWire::kTabShared ? kPageShared : kPagePersonal, t.nPixelLeft - PanelX(), t.nTop - PanelY(), t.nGridCols * kCell,
            t.nGridRows * kCell);
        Add(kTargetGold, 0, 14, 359, kGoldRight - 14, 20);
    }
    if (eTab == StashWire::kTabShared && !IsClosed()) {
        Add(kTargetPrevPage, 0, kSocketX[0], kSocketY);
        Add(kTargetNextPage, 0, kSocketX[1], kSocketY);
    }
    if (StashWire::IsStackTab(eTab) && !IsClosed()) {
        const StackPage& tPage = PageOf(eTab);
        for (const Spot& t : tPage.aSpots) {
            Add(kTargetStack, t.tPlace.nItemNumber, kGridX + t.nColumn * kCell, kGridY + t.nRow * kCell, t.nWidth * kCell, t.nHeight * kCell);
        }
        const ChosenLayout tAt = ChosenAt(tPage.nRows);
        if (s_pVisit->nChosen >= 0) {
            Add(kTargetTakeOne, 0, tAt.nTakeX, tAt.nTakeY);
            Add(kTargetTakeThree, 0, tAt.nTakeX + tAt.nTakeStep, tAt.nTakeY);
            Add(kTargetTakeMax, 0, tAt.nTakeX + 2 * tAt.nTakeStep, tAt.nTakeY);
            Add(kTargetToCube, 0, tAt.nCubeX, tAt.nArrowY);
            Add(kTargetToBag, 0, tAt.nBagX, tAt.nArrowY);
        }
        if (eTab < StashWire::kTabMedian) {
            if (StashCube::IsShown()) {
                n += StashCube::ListTargets(pTargets + n, nMax - n);
            } else if (IsMedian()) {
                Add(kTargetCube, 0, 50, tAt.nTakeY);
            }
        }
    }
    Add(kTargetStoreAll, 0, kSocketX[2], kSocketY);
    Add(kTargetClose, 0, kSocketX[3], kSocketY);
    return n;
}

void Press(const Target& tTarget) {
    if (!s_pVisit) {
        return;
    }
    const bool bHand = HandItem() != nullptr;
    switch (tTarget.eKind) {
        case kTargetTab:
            OpenTab(static_cast<Tab>(tTarget.nCode), tTarget.nCode == StashWire::kTabShared ? s_nLastPage : 0);
            break;
        case kTargetPrevPage:
            StepPage(-1);
            break;
        case kTargetNextPage:
            StepPage(1);
            break;
        case kTargetStack:
            if (bHand) {
                Send(StashWire::kCmdPutOnStack, 0);
                break;
            }
            s_pVisit->nChosen = static_cast<int>(tTarget.nCode);
            if (!Pad::IsTouchInUse() && CountOf(static_cast<uint16_t>(tTarget.nCode))) {
                TakeFrom(static_cast<uint16_t>(tTarget.nCode), 1, StashWire::kToPointer);
            }
            break;
        case kTargetTakeOne:
            s_pVisit->nAmount = 1;
            break;
        case kTargetTakeThree:
            s_pVisit->nAmount = 3;
            break;
        case kTargetTakeMax:
            s_pVisit->nAmount = StashWire::kTakeMax;
            break;
        case kTargetToBag:
        case kTargetToCube:
            if (s_pVisit->nChosen >= 0) {
                TakeFrom(static_cast<uint16_t>(s_pVisit->nChosen), s_pVisit->nAmount, tTarget.eKind == kTargetToBag ? StashWire::kToBag : StashWire::kToCube);
            }
            break;
        case kTargetStoreAll:
            Send(StashWire::kCmdStoreAll, 0);
            break;
        case kTargetGold:
            if (!bHand && !Dialog::GetDialogCounter()) {
                ui::ShowGoldTransactionDialog(4);
            }
            break;
        case kTargetClose:
            Inv::CloseStash3();
            break;
        case kTargetCube:
            if (!Inv::OpenStashCube()) {
                CannotSound();
            }
            break;
        case kTargetTransmute:
            StashCube::Transmute();
            break;
        case kTargetGrid:
        case kTargetCubeGrid:
            break;
    }
}

bool ChosenStack(uint16_t* pnItemNumber) {
    if (!s_pVisit || s_pVisit->nChosen < 0) {
        return false;
    }
    *pnItemNumber = static_cast<uint16_t>(s_pVisit->nChosen);
    return true;
}

void TakeFrom(uint16_t nItemNumber, uint8_t nCount, StashWire::Target eTarget) {
    if (!s_pVisit || !FindSpot(nItemNumber)) {
        return;
    }
    if (!CountOf(nItemNumber)) {
        CannotSound();
        return;
    }
    Send(StashWire::kCmdTakeStack, StashWire::PackTake({nItemNumber, nCount, eTarget}));
}

// ---- Move ----

bool IsMoveOn() { return s_pVisit && s_pVisit->bMove; }
void SetMove(bool bOn) {
    if (s_pVisit) {
        s_pVisit->bMove = bOn;
    }
}

bool MoveAt(int nX, int nY) {
    if (!s_pVisit) {
        return false;
    }
    Target t;
    if (TargetAt(nX, nY, &t) && t.eKind == kTargetStack) {
        TakeFrom(static_cast<uint16_t>(t.nCode), 1, StashWire::kToBag);
        return true;
    }
    D2UnitStrc* pItem = ItemAt(Inv::pInventoryGridScreenCoordinated, 0, nX, nY);
    if (!pItem && HasItemGrid()) {
        pItem = ItemAt(Inv::pBigBankPageGridScreenCoordinates, s_pVisit->eTab == StashWire::kTabShared ? kPageShared : kPagePersonal, nX, nY);
    }
    if (!pItem) {
        return false;
    }
    Send(StashWire::kCmdMoveItem, UnitGetId(pItem));
    return true;
}

// ---- for the game's own code ----

int InventoryRow(int nPage, int nRow) { return s_pVisit && (nPage == kPageShared || (nPage == kPagePersonal && IsBigGrid())) ? kRowMonster : nRow; }

void Draw() {
    if (!s_pVisit) {
        return;
    }
    const bool bClosed = IsClosed();
    DC6*& pPanel = s_pVisit->apPanel[s_pVisit->eTab][bClosed];
    if (!pPanel) {
        pPanel = MakePanel(bClosed);
    }
    for (int i = 0; i < 4; i++) {
        DrawFrame(pPanel, i, kFrames[i].x0, kFrames[i].y0);
    }
    DrawTabs();
    const Tab eTab = s_pVisit->eTab;
    if (bClosed) {
        int nBase = 180;
        for (const std::string& s : Wrap(StashWire::Words(s_pVisit->eReason), 270, kFont16)) {
            DrawText(s, 160, nBase, kWhite, kFont16, kCentre);
            nBase += 20;
        }
    } else if (HasItemGrid()) {
        if (eTab == StashWire::kTabShared) {
            DrawText(Format("Page %d of %d", s_nLastPage + 1, StashWire::kSharedPages), 160, 52, kGold, kFont16, kCentre);
            DrawButton(kTargetPrevPage, kButtonLeft, kSocketX[0], kSocketY);
            DrawButton(kTargetNextPage, kButtonRight, kSocketX[1], kSocketY);
        }
        DrawGoldLine();
        Inv::DrawStashPage(eTab == StashWire::kTabShared ? kPageShared : kPagePersonal);
    } else {
        DrawText(eTab == StashWire::kTabMedian ? "Median XL" : TabName(eTab), 160, 52, kGold, kFont16, kCentre);
        DrawStacks();
        DrawChosen();
        if (eTab < StashWire::kTabMedian) {
            if (StashCube::IsShown()) {
                StashCube::Draw();
            } else if (IsMedian()) {
                DrawButton(kTargetCube, kButtonBlank, 50, ChosenAt(PageOf(eTab).nRows).nTakeY, "Cube");
            }
        }
    }
    DrawButton(kTargetStoreAll, kButtonBlank, kSocketX[2], kSocketY);
    DrawFrame(s_pVisit->pSpinner, 1, kSocketX[2] + 9, kSocketY + 6);
    DrawFrame(s_pVisit->pSpinner, 1, kSocketX[2] + 9, kSocketY + 15);
    DrawButton(kTargetClose, kButtonClose, kSocketX[3], kSocketY);
    DrawMessage();
    DrawTip();
}

bool Click(int nX, int nY, Pad::PointerButton eButton, bool bDown) {
    if (!s_pVisit) {
        return false;
    }
    const bool bCtrl = IsKeyDown(kKeyCtrl), bPanel = IsIn(ScreenRect(0, 0, kPanelWidth, kPanelHeight), nX, nY);
    Target t;
    const bool bHit = bPanel && TargetAt(nX, nY, &t);
    if (bHit && (t.eKind == kTargetCubeGrid || t.eKind == kTargetTransmute)) {
        return StashCube::Click(nX, nY, eButton, bDown);
    }
    if (eButton == Pad::kPointerRight) {
        if (bDown && bHit && t.eKind == kTargetStack && bCtrl && IsKeyDown(kKeyShift)) {
            TakeFrom(static_cast<uint16_t>(t.nCode), 3, StashWire::kToCube);
        }
        return bPanel && !(bHit && t.eKind == kTargetGrid);
    }
    if (!bDown) {
        const bool bWas = s_pVisit->bPressed;
        const Target tWas = s_pVisit->tPressed;
        s_pVisit->bPressed = false;
        if (bWas && bHit && t.eKind == tWas.eKind && t.nCode == tWas.nCode) {
            Press(t);
        }
        return bWas || (bPanel && !(bHit && t.eKind == kTargetGrid));
    }
    if ((bCtrl || s_pVisit->bMove) && !HandItem() && MoveAt(nX, nY)) {
        return true;
    }
    if (!bPanel || (bHit && t.eKind == kTargetGrid)) {
        return false;
    }
    if (bHit) {
        s_pVisit->bPressed = true;
        s_pVisit->tPressed = t;
        Sound::SoundPlaySound(SOUND_CURSOR_BUTTON_CLICK, nullptr, 0, 0, 0);
    } else if (HandItem() && StashWire::IsStackTab(s_pVisit->eTab) && !IsClosed()) {
        Send(StashWire::kCmdPutOnStack, 0);
    }
    return true;
}

void NoteOpen(bool bOpen) {
    EndVisit();
    if (!bOpen || !GAME::Game::CheckExpansion() || !StashFile::IsOn(::Win32Posix::ModId())) {
        return;
    }
    D2GridScreenCoordinates t;
    D2Common::DATATBLS::TokTbls::GetGridDimensions(kRowMonster, 0, &t);
    if (t.nGridCols != kGridColumns || t.nGridRows != kGridRows) {
        return;
    }
    s_pVisit = new Visit;
    s_pVisit->pPieces = new Pieces;
    s_pVisit->pCoin = Load("ui\\panel\\goldcoinbtn");
    s_pVisit->pSpinner = Load("ui\\menu\\spinner");
    if (!LoadPieces(s_pVisit->pPieces) || !s_pVisit->pCoin || !s_pVisit->pSpinner) {
        fprintf(stderr, "stash: a picture of the bigger stash is missing, the original one opens\n");
        EndVisit();
        return;
    }
    if (!OpenTab(s_eLastTab, s_eLastTab == StashWire::kTabShared ? s_nLastPage : 0)) {
        OpenTab(StashWire::kTabPersonal, 0);
    }
}

void HandlePacket(const uint8_t* pBytes) {
    StashWire::Packet t;
    if (!s_pVisit || !StashWire::Decode(pBytes, &t)) {
        return;
    }
    switch (t.eKind) {
        case StashWire::kState: {
            Tab aeTabs[StashWire::kTabCount];
            const int nTabs = ListTabs(aeTabs);
            if (std::find(aeTabs, aeTabs + nTabs, t.ePlace) == aeTabs + nTabs || t.nValue > StashFile::kMaxGold) {
                break;
            }
            s_pVisit->nGold = t.nValue;
            s_pVisit->eReason = static_cast<StashWire::Text>(t.nText);
            SetTab(t.ePlace, t.ePlace == StashWire::kTabShared ? t.nPage : s_nLastPage);
            s_eLastTab = t.ePlace;
            break;
        }
        case StashWire::kStack:
            s_pVisit->tCounts[t.nItemNumber] = t.nCount;
            break;
        case StashWire::kGold:
            if (t.nValue <= StashFile::kMaxGold) {
                s_pVisit->nGold = t.nValue;
            }
            break;
        case StashWire::kMessage:
            s_pVisit->sMessage = StashWire::Words(t.nText);
            if (const size_t n = s_pVisit->sMessage.find("%u"); n != std::string::npos) {
                s_pVisit->sMessage.replace(n, 2, std::to_string(t.nValue));
            }
            s_pVisit->nMessageStart = GetTickCount();
            if (t.nText != StashWire::kTextNone && IsRefusal(t.nText)) {
                CannotSound();
            }
            break;
        case StashWire::kPacketKindCount:
            break;
    }
}

int CountOf(uint16_t nItemNumber) {
    if (!s_pVisit) {
        return 0;
    }
    const auto it = s_pVisit->tCounts.find(nItemNumber);
    return it == s_pVisit->tCounts.end() ? 0 : it->second;
}
uint32_t SharedGold() { return s_pVisit ? s_pVisit->nGold : 0; }

}  // namespace D2Client::UI::StashTabs

#endif  // !defined(_WIN32) && D2_BACKEND_POSIX
