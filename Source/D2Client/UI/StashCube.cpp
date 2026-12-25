// The Horadric Cube below the stacks (StashCube.h).
#include "Source/D2Client/UI/StashCube.h"

#if !defined(_WIN32) && D2_BACKEND_POSIX

#include <string.h>

#include <algorithm>
#include <string>
#include <vector>

#include "Source/D2CMP/Src/CelCmp.h"
#include "Source/D2Client/Core/Archive.h"
#include "Source/D2Client/D2Client.globals.h"
#include "Source/D2Client/D2GfxDataStrc.h"
#include "Source/D2Client/Engine/Cursor.h"
#include "Source/D2Client/Game/Msg.h"
#include "Source/D2Client/Sound/Sound.h"
#include "Source/D2Client/UI/Inv.data.h"
#include "Source/D2Client/UI/Inv.h"
#include "Source/D2Client/Unit/Player.h"
#include "Source/D2Client/Unit/UnitSnd.h"
#include "Source/D2Common/D2Common.h"
#include "Source/D2Common/D2UnitStrc.h"
#include "Source/D2Common/Inventory/Inventory.h"
#include "Source/D2Common/Items/Items.h"
#include "Source/D2Headers/D2UnitAccess.h"
#include "Source/D2Headers/d2_enums.h"
#include "Source/D2Win/D2Win.h"
#include "Source/D2gfx/D2gfx.public.h"
#include "Source/Fog/Fog.h"

#define D2_ALLOC_AT(size, szFile, nLine) Fog::Memory::AllocClientMemory((size), (szFile), (nLine), 0)

namespace D2Client::UI::Inv {
void DrawStashPage(uint8_t nPage);
}  // namespace D2Client::UI::Inv

namespace D2Client::UI::StashCube {

namespace Pad = ::Win32Posix::Pad;

namespace {

constexpr int kPanelWidth = 320, kPanelHeight = 432;
constexpr int kFrameX = 18, kFrameY = 206;
constexpr int kCropX0 = 114, kCropY0 = 135, kCropX1 = 210, kCropY1 = 257;
constexpr int kGridX = 22, kGridY = 210, kGridCols = 3, kGridRows = 4, kCell = 29;
constexpr int kTransmuteX = 50, kTransmuteY = 340, kButtonSize = 32;
constexpr int kRowCube = 9;
constexpr uint32_t kCubeCode = 0x20786f62;
constexpr uint16_t kSoundCannot = 0x13;

struct Rect {
    int x0, y0, x1, y1;
};

constexpr Rect kPanelFrames[4] = {{0, 0, 256, 256}, {256, 0, 320, 256}, {0, 256, 256, 432}, {256, 256, 320, 432}};

struct Picture {
    int nWidth = 0, nHeight = 0;
    std::vector<int16_t> aPixels;

    Picture(int w, int h) : nWidth(w), nHeight(h), aPixels(static_cast<size_t>(w) * h, -1) {}
    int16_t& At(int x, int y) { return aPixels[static_cast<size_t>(y) * nWidth + x]; }
    int16_t At(int x, int y) const { return aPixels[static_cast<size_t>(y) * nWidth + x]; }
};

DC6* s_pFrame = nullptr;
DC6* s_pTransmute = nullptr;
bool s_bTriedLoad = false;
bool s_bPressed = false;

int PanelX() { return Inv::gnPanelOffsetX; }
int PanelY() { return Inv::ScreenSizeY + Inv::gnPanelOffsetY - 479; }

Pad::PadRect ScreenRect(int nX, int nY, int nWidth, int nHeight) {
    return {PanelX() + nX, PanelY() + nY, PanelX() + nX + nWidth, PanelY() + nY + nHeight};
}

bool IsIn(const Pad::PadRect& rc, int nX, int nY) {
    return nX >= rc.nLeft && nX < rc.nRight && nY >= rc.nTop && nY < rc.nBottom;
}

D2UnitStrc* HandItem() {
    D2UnitStrc* pPlayer = UNIT::Player::GetPlayerUnitUI();
    return pPlayer && pPlayer->pInventory ? D2Common::INVENTORY::Inventory::INVENTORYGetHandItem(pPlayer->pInventory) : nullptr;
}

void Paste(Picture& tTo, const Picture& tFrom, Rect rc, int nX, int nY) {
    for (int y = rc.y0; y < rc.y1; y++) {
        for (int x = rc.x0; x < rc.x1; x++) {
            const int nToX = nX + x - rc.x0, nToY = nY + y - rc.y0;
            if (x < 0 || y < 0 || x >= tFrom.nWidth || y >= tFrom.nHeight || nToX < 0 || nToY < 0 || nToX >= tTo.nWidth ||
                nToY >= tTo.nHeight) {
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

DC6* EncodeSingleFrame(const Picture& t) {
    std::vector<uint8_t> aData;
    for (int y = t.nHeight - 1; y >= 0; y--) {
        for (int x = 0; x < t.nWidth;) {
            const bool bEmpty = t.At(x, y) < 0;
            int n = 1;
            while (n < 0x7f && x + n < t.nWidth && (t.At(x + n, y) < 0) == bEmpty) {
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
    std::vector<uint8_t> aBlock;
    const int32_t aHead[] = {0, t.nWidth, t.nHeight, 0, 0, 0, 0, static_cast<int32_t>(aData.size())};
    for (const int32_t n : aHead) {
        AddInt(aBlock, n);
    }
    aBlock.insert(aBlock.end(), aData.begin(), aData.end());
    aBlock.insert(aBlock.end(), 3, 0xee);

    std::vector<uint8_t> aFile;
    for (const int32_t n : {6, 1, 0, static_cast<int32_t>(0xeeeeeeee), 1, 1}) {
        AddInt(aFile, n);
    }
    AddInt(aFile, static_cast<int32_t>(aFile.size() + 4));
    aFile.insert(aFile.end(), aBlock.begin(), aBlock.end());

    void* pFile = D2_ALLOC_AT(aFile.size(), __FILE__, __LINE__);
    memcpy(pFile, aFile.data(), aFile.size());
    DC6* pImage = nullptr;
    char szFile[] = "StashCube.cpp", szName[] = "stash cube";
    D2CMP::SRC::CelCmp::FixupPointersAndPrepare(static_cast<DC6*>(pFile), &pImage, szFile, __LINE__, -1, szName);
    return pImage;
}

// Check existence first because ImageLoadDC6Ex halts on a missing file.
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

DC6* MakeCubeFrame() {
    DC6* pPanel = Load("ui\\panel\\supertransmogrifier");
    if (!pPanel || pPanel->nFrames < 4) {
        Core::Archive::DC6FreeAndDelete(pPanel);
        return nullptr;
    }
    Picture tFull(kPanelWidth, kPanelHeight);
    for (int i = 0; i < 4; i++) {
        const Picture tPart = Decode(pPanel, i);
        Paste(tFull, tPart, {0, 0, tPart.nWidth, tPart.nHeight}, kPanelFrames[i].x0, kPanelFrames[i].y0);
    }
    Core::Archive::DC6FreeAndDelete(pPanel);

    Picture tCrop(kCropX1 - kCropX0, kCropY1 - kCropY0);
    Paste(tCrop, tFull, {kCropX0, kCropY0, kCropX1, kCropY1}, 0, 0);
    return EncodeSingleFrame(tCrop);
}

void EnsureImages() {
    if (s_bTriedLoad) {
        return;
    }
    s_bTriedLoad = true;
    s_pFrame = MakeCubeFrame();
    s_pTransmute = Load("ui\\panel\\miniconvert");
}

void DrawFrame(DC6* pImage, int nFrame, int nX, int nY) {
    if (!pImage || nFrame >= pImage->nFrames || !pImage->pBlocks[nFrame]) {
        return;
    }
    D2GfxDataStrc t = {};
    t.pDC6 = pImage;
    t.nFrameNumber = nFrame;
    D2gfx::D2GFX::DrawImage(&t, PanelX() + nX, PanelY() + nY + pImage->pBlocks[nFrame]->nHeight - 1, -1, DRAW_SOLID, nullptr);
}

Pad::PadRect TransmuteRect() {
    EnsureImages();
    int nWidth = kButtonSize, nHeight = kButtonSize;
    if (s_pTransmute && s_pTransmute->nFrames > 0 && s_pTransmute->pBlocks[0]) {
        nWidth = std::max(nWidth, static_cast<int>(s_pTransmute->pBlocks[0]->nWidth));
        nHeight = std::max(nHeight, static_cast<int>(s_pTransmute->pBlocks[0]->nHeight));
    }
    return ScreenRect(kTransmuteX, kTransmuteY, nWidth, nHeight);
}

}  // namespace

bool HasCube() {
    D2UnitStrc* pPlayer = UNIT::Player::GetPlayerUnitUI();
    if (!pPlayer || !pPlayer->pInventory) {
        return false;
    }
    for (D2UnitStrc* pNode = D2Common::INVENTORY::Inventory::GetFirstItem(pPlayer->pInventory); pNode;
         pNode = D2Common::INVENTORY::Inventory::GetNextItem(pNode)) {
        D2UnitStrc* pItem = D2Common::INVENTORY::Inventory::GetCarriedItem(pNode);
        if (!pItem || UnitGetType(pItem) != UNIT_ITEM || UnitGetMode(pItem) != eD2ItemAnimMode_ns::Container ||
            D2Common::ITEMS::Items::GetItemsTxtCode(pItem) != kCubeCode) {
            continue;
        }
        const eInventoryPage ePage = D2Common::ITEMS::Items::GetContainingInventoryPage(pItem);
        if (ePage == INVPAGE_INVENTORY || ePage == INVPAGE_STASH) {
            return true;
        }
    }
    return false;
}

bool IsShown() {
    if (!StashTabs::IsShown()) {
        return false;
    }
    const StashWire::Tab eTab = StashTabs::CurrentTab();
    if (eTab < StashWire::kTabGems || eTab > StashWire::kTabRunes) {
        return false;
    }
    const StashWire::Text eReason = StashTabs::ClosedReason();
    if (eReason != StashWire::kTextNone && eReason != StashWire::kTextOtherTables) {
        return false;
    }
    D2GridScreenCoordinates tCube = {};
    D2Common::DATATBLS::TokTbls::GetGridDimensions(kRowCube, 0, &tCube);
    return tCube.nGridCols == kGridCols && tCube.nGridRows == kGridRows && HasCube();
}

Pad::PadRect GridRect() { return ScreenRect(kGridX, kGridY, kGridCols * kCell, kGridRows * kCell); }

D2GridScreenCoordinates Grid() {
    const Pad::PadRect rc = GridRect();
    D2GridScreenCoordinates t = {};
    t.nGridCols = kGridCols;
    t.nGridRows = kGridRows;
    t.nPixelLeft = rc.nLeft;
    t.nRight = rc.nRight;
    t.nTop = rc.nTop;
    t.nBottom = rc.nBottom;
    t.nCellWidth = kCell;
    t.nCellHeight = kCell;
    return t;
}

void Draw() {
    if (!IsShown()) {
        return;
    }
    EnsureImages();
    DrawFrame(s_pFrame, 0, kFrameX, kFrameY);
    Inv::DrawStashPage(INVPAGE_CUBE);
    const int nFrame = s_bPressed && s_pTransmute && s_pTransmute->nFrames > 1 ? 1 : 0;
    DrawFrame(s_pTransmute, nFrame, kTransmuteX, kTransmuteY);
}

int ListTargets(StashTabs::Target* pTargets, int nMax) {
    if (!IsShown() || nMax <= 0) {
        return 0;
    }
    int n = 0;
    if (n < nMax) {
        pTargets[n++] = {GridRect(), StashTabs::kTargetCubeGrid, INVPAGE_CUBE};
    }
    if (n < nMax) {
        pTargets[n++] = {TransmuteRect(), StashTabs::kTargetTransmute, 0};
    }
    return n;
}

bool Click(int nX, int nY, Pad::PointerButton eButton, bool bDown) {
    if (!IsShown()) {
        s_bPressed = false;
        return false;
    }
    const bool bOnGrid = IsIn(GridRect(), nX, nY);
    const bool bOnTransmute = IsIn(TransmuteRect(), nX, nY);
    if (eButton == Pad::kPointerRight) {
        if (bDown && bOnGrid) {
            if (Cursor::GetItemType() == 6 || Cursor::GetItemType() == 8) {
                return false;
            }
            if (!HandItem()) {
                UNIT::UnitSnd::PlayPlayerSound(UNIT::Player::GetPlayerUnitUI(), kSoundCannot);
            }
            return true;
        }
        return bOnTransmute;
    }
    if (!bDown) {
        const bool bWas = s_bPressed;
        s_bPressed = false;
        if (bWas && bOnTransmute) {
            Transmute();
        }
        return bWas || bOnGrid || bOnTransmute;
    }
    if (bOnTransmute) {
        if (!HandItem()) {
            s_bPressed = true;
            Sound::SoundPlaySound(SOUND_CURSOR_BUTTON_CLICK, nullptr, 0, 0, 0);
        }
        return true;
    }
    return false;
}

void Transmute() {
    if (!IsShown() || HandItem()) {
        return;
    }
    GAME::Msg::D2GSSendShortShortShort(0x4f, 0x18, 0, 0);
}

void NoteOpen(bool bOpen) {
    s_bPressed = false;
    if (bOpen) {
        return;
    }
    Core::Archive::DC6FreeAndDelete(s_pFrame);
    s_pFrame = nullptr;
    Core::Archive::DC6FreeAndDelete(s_pTransmute);
    s_pTransmute = nullptr;
    s_bTriedLoad = false;
}

void CancelPress() { s_bPressed = false; }

}  // namespace D2Client::UI::StashCube

#endif  // !defined(_WIN32) && D2_BACKEND_POSIX
