// Win32Posix: button hints and touch controls, drawn over the finished frame.
#include "Source/StormMac/Win32Posix/UserInternal.h"

#if !defined(_WIN32) && D2_BACKEND_POSIX

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

namespace Win32Posix {

namespace {

// ---- colours: warm bone and gold over near black ----

constexpr SDL_FColor kBone = {0.93f, 0.87f, 0.73f, 1.0f};
constexpr SDL_FColor kGold = {0.79f, 0.67f, 0.44f, 1.0f};
constexpr SDL_FColor kBright = {1.0f, 0.91f, 0.67f, 1.0f};
constexpr SDL_FColor kDark = {0.07f, 0.055f, 0.04f, 1.0f};
constexpr SDL_FColor kPressedFill = {0.55f, 0.40f, 0.19f, 1.0f};
constexpr SDL_FColor kKnobFill = {0.30f, 0.23f, 0.15f, 1.0f};
constexpr SDL_FColor kInk = {0.0f, 0.0f, 0.0f, 1.0f};
constexpr SDL_FColor kSoft = {0.76f, 0.69f, 0.53f, 1.0f};
constexpr SDL_FColor kPageFill = {0.051f, 0.039f, 0.031f, 1.0f};
constexpr SDL_FColor kPageBoxFill = {0.09f, 0.067f, 0.047f, 1.0f};
constexpr SDL_FColor kPageRim = {0.62f, 0.478f, 0.24f, 1.0f};
constexpr SDL_FColor kBodyFill = {0.114f, 0.086f, 0.063f, 1.0f};

SDL_FColor Fade(SDL_FColor tColor, float fAlpha) {
    tColor.a *= SDL_clamp(fAlpha, 0.0f, 1.0f);
    return tColor;
}

// ---- paths: what a sprite is rasterised from ----
// Every edge is anti-aliased in the sprite itself: SDL's software renderer cuts vertex positions to whole pixels, so
// feathered triangles would come out uneven there.

constexpr int kMaxPoints = 1024;
constexpr int kMaxParts = 64;

struct Part {
    int nFirst;
    int nCount;
    bool bFill;  // a closed polygon to fill; else a line to stroke
    bool bHole;  // cut out of everything else
};

struct Path {
    SDL_FPoint aPoints[kMaxPoints];
    Part aParts[kMaxParts];
    int nPoints;
    int nParts;

    void Clear() { nPoints = nParts = 0; }
    void Begin(bool bFill = false, bool bHole = false) {
        if (nParts < kMaxParts) {
            aParts[nParts++] = {nPoints, 0, bFill, bHole};
        }
    }
    void Add(float fX, float fY) {
        if (nParts > 0 && nPoints < kMaxPoints) {
            aPoints[nPoints++] = {fX, fY};
            aParts[nParts - 1].nCount++;
        }
    }
    // Angles in degrees, 0 to the right and 90 down, from fFrom to fTo in either direction.
    void Arc(float fCx, float fCy, float fRx, float fRy, float fFrom, float fTo) {
        int nSteps = (int)ceilf(fabsf(fTo - fFrom) / 9.0f);
        nSteps = nSteps < 1 ? 1 : nSteps;
        for (int i = 0; i <= nSteps; i++) {
            float fAngle = (fFrom + (fTo - fFrom) * (float)i / (float)nSteps) * (SDL_PI_F / 180.0f);
            Add(fCx + fRx * cosf(fAngle), fCy + fRy * sinf(fAngle));
        }
    }
};

Path s_tPath;

// A number of the path language; no locale.
const char* ReadNumber(const char* sz, float* pf) {
    while (*sz == ' ') {
        sz++;
    }
    float fSign = 1.0f;
    if (*sz == '-') {
        fSign = -1.0f;
        sz++;
    }
    float f = 0.0f;
    while (*sz >= '0' && *sz <= '9') {
        f = f * 10.0f + (float)(*sz++ - '0');
    }
    if (*sz == '.') {
        float fPlace = 0.1f;
        for (sz++; *sz >= '0' && *sz <= '9'; fPlace *= 0.1f) {
            f += fPlace * (float)(*sz++ - '0');
        }
    }
    *pf = fSign * f;
    return sz;
}

// "x y x y | x y": points of a line, '|' starts the next; "@ cx cy rx ry from to" adds an arc; "F" and "H" before a
// line's points make it a filled polygon or a hole.
void ParsePath(const char* sz, Path* pPath) {
    pPath->Clear();
    bool bOpen = false;
    bool bFill = false, bHole = false;
    while (*sz) {
        if (*sz == ' ') {
            sz++;
        } else if (*sz == '|') {
            sz++;
            bOpen = bFill = bHole = false;
        } else if (*sz == 'F') {
            sz++;
            bFill = true;
        } else if (*sz == 'H') {
            sz++;
            bFill = bHole = true;
        } else {
            if (!bOpen) {
                pPath->Begin(bFill, bHole);
                bOpen = true;
            }
            if (*sz == '@') {
                float af[6];
                sz++;
                for (float& f : af) {
                    sz = ReadNumber(sz, &f);
                }
                pPath->Arc(af[0], af[1], af[2], af[3], af[4], af[5]);
            } else {
                float fX, fY;
                const char* szNext = ReadNumber(ReadNumber(sz, &fX), &fY);
                if (szNext == sz) {
                    break;
                }
                sz = szNext;
                pPath->Add(fX, fY);
            }
        }
    }
}

float SegmentDistance(float fX, float fY, SDL_FPoint tA, SDL_FPoint tB) {
    float fDx = tB.x - tA.x, fDy = tB.y - tA.y;
    float fLength = fDx * fDx + fDy * fDy;
    float fT = fLength > 0.0f ? ((fX - tA.x) * fDx + (fY - tA.y) * fDy) / fLength : 0.0f;
    fT = SDL_clamp(fT, 0.0f, 1.0f);
    float fPx = fX - tA.x - fT * fDx, fPy = fY - tA.y - fT * fDy;
    return sqrtf(fPx * fPx + fPy * fPy);
}

// A polygon's signed distance, negative inside.
float PolygonDistance(float fX, float fY, const SDL_FPoint* pPoints, int nCount) {
    float fBest = 1e9f;
    bool bInside = false;
    for (int i = 0, j = nCount - 1; i < nCount; j = i++) {
        SDL_FPoint tA = pPoints[i], tB = pPoints[j];
        float fD = SegmentDistance(fX, fY, tA, tB);
        fBest = fD < fBest ? fD : fBest;
        if ((tA.y > fY) != (tB.y > fY) && fX < (tB.x - tA.x) * (fY - tA.y) / (tB.y - tA.y) + tA.x) {
            bInside = !bInside;
        }
    }
    return bInside ? -fBest : fBest;
}

float Coverage(float fSigned) {
    return SDL_clamp(0.5f - fSigned, 0.0f, 1.0f);
}

// ---- the sprite atlas ----

constexpr int kAtlasSize = 2048;  // a power of two: texture coordinates stay exact
constexpr int kMaxSprite = 1024;
constexpr int kSpriteSlots = 2048;
constexpr const char* kAtlasProperty = "d2pocket.overlay.atlas";

enum SpriteKind : uint8_t {
    kSpriteNone,
    kSpriteDisc,       // a: radius
    kSpriteRing,       // a: outer radius, b: width
    kSpriteShade,      // a: radius; a highlight that fades out
    kSpriteBox,        // a: width, b: height, c: corner radius
    kSpriteBoxLine,    // the same, d: width of the line
    kSpriteGlyph,      // a: codepoint, b: cap height, c: half stroke
    kSpriteIcon,       // a: icon, b: size, c: half stroke
    kSpriteLine,       // a: width, b: height, c: half stroke; from the top left to the bottom right
    kSpriteBody,       // a: width, b: 1 for its line; the left half of a pad's outline
};

struct Sprite {
    uint64_t nKey;  // 0: free
    int16_t nX, nY, nWidth, nHeight;
};

struct Atlas {
    SDL_Renderer* pRenderer;
    SDL_Texture* pTexture;
    Sprite aSprites[kSpriteSlots];
    int nSprites;
    int nShelfX, nShelfY, nShelfHeight;
};

Atlas s_tAtlas;
uint32_t s_anPixels[kMaxSprite * kMaxSprite];

constexpr int kMaxQuads = 2048;
SDL_Vertex s_aVertices[kMaxQuads * 4];
int s_anIndices[kMaxQuads * 6];
int s_nQuads;

void Flush() {
    if (s_nQuads > 0 && s_tAtlas.pTexture) {
        SDL_RenderGeometry(s_tAtlas.pRenderer, s_tAtlas.pTexture, s_aVertices, s_nQuads * 4, s_anIndices,
                           s_nQuads * 6);
    }
    s_nQuads = 0;
}

void EmptyAtlas() {
    memset(s_tAtlas.aSprites, 0, sizeof(s_tAtlas.aSprites));
    s_tAtlas.nSprites = 0;
    s_tAtlas.nShelfX = s_tAtlas.nShelfY = s_tAtlas.nShelfHeight = 0;
}

// The atlas of this renderer. The texture goes with its renderer; the renderer's property tells whether it still does.
bool UseRenderer(SDL_Renderer* pRenderer) {
    if (!pRenderer) {
        return false;
    }
    SDL_PropertiesID nProperties = SDL_GetRendererProperties(pRenderer);
    if (s_tAtlas.pRenderer == pRenderer && s_tAtlas.pTexture &&
        SDL_GetPointerProperty(nProperties, kAtlasProperty, nullptr) == s_tAtlas.pTexture) {
        return true;
    }
    s_nQuads = 0;
    s_tAtlas.pRenderer = pRenderer;
    s_tAtlas.pTexture = SDL_CreateTexture(pRenderer, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STATIC, kAtlasSize,
                                          kAtlasSize);
    if (!s_tAtlas.pTexture) {
        static bool s_bLogged;
        if (!s_bLogged) {
            fprintf(stderr, "Win32Posix: overlay texture: %s\n", SDL_GetError());
            s_bLogged = true;
        }
        return false;
    }
    SDL_SetTextureBlendMode(s_tAtlas.pTexture, SDL_BLENDMODE_BLEND);
    SDL_SetTextureScaleMode(s_tAtlas.pTexture, SDL_SCALEMODE_NEAREST);
    SDL_SetPointerProperty(nProperties, kAtlasProperty, s_tAtlas.pTexture);
    for (int i = 0; i < kMaxQuads; i++) {
        const int anQuad[6] = {0, 1, 2, 0, 2, 3};
        for (int k = 0; k < (int)(sizeof(anQuad) / sizeof(anQuad[0])); k++) {
            s_anIndices[i * 6 + k] = i * 4 + anQuad[k];
        }
    }
    EmptyAtlas();
    return true;
}

uint64_t SpriteKey(SpriteKind eKind, int nA, int nB, int nC, int nD) {
    return (uint64_t)eKind << 56 | (uint64_t)(nA & 0x3FFF) << 42 | (uint64_t)(nB & 0x3FFF) << 28 |
           (uint64_t)(nC & 0x3FFF) << 14 | (uint64_t)(nD & 0x3FFF);
}

// The cached sprite, or NULL; *ppSlot is then where it goes.
const Sprite* FindSprite(uint64_t nKey, Sprite** ppSlot) {
    uint32_t n = (uint32_t)((nKey * 0x9E3779B97F4A7C15ull) >> 40);
    for (int i = 0; i < kSpriteSlots; i++) {
        Sprite& tSprite = s_tAtlas.aSprites[(n + (uint32_t)i) % kSpriteSlots];
        if (tSprite.nKey == nKey) {
            return &tSprite;
        }
        if (!tSprite.nKey) {
            *ppSlot = &tSprite;
            return nullptr;
        }
    }
    *ppSlot = nullptr;
    return nullptr;
}

// Room for the sprite, after emptying a full atlas; its pixels are s_anPixels.
const Sprite* AddSprite(uint64_t nKey, int nWidth, int nHeight) {
    if (s_tAtlas.nShelfX + nWidth > kAtlasSize) {
        s_tAtlas.nShelfY += s_tAtlas.nShelfHeight;
        s_tAtlas.nShelfX = s_tAtlas.nShelfHeight = 0;
    }
    if (s_tAtlas.nShelfY + nHeight > kAtlasSize || s_tAtlas.nSprites >= kSpriteSlots * 3 / 4) {
        Flush();  // the quads waiting still show the old sprites
        EmptyAtlas();
    }
    Sprite* pSlot = nullptr;
    FindSprite(nKey, &pSlot);
    if (!pSlot) {
        return nullptr;
    }
    *pSlot = {nKey, (int16_t)s_tAtlas.nShelfX, (int16_t)s_tAtlas.nShelfY, (int16_t)nWidth, (int16_t)nHeight};
    s_tAtlas.nShelfX += nWidth + 1;
    s_tAtlas.nShelfHeight = SDL_max(s_tAtlas.nShelfHeight, nHeight + 1);
    s_tAtlas.nSprites++;
    const SDL_Rect tRect = {pSlot->nX, pSlot->nY, nWidth, nHeight};
    SDL_UpdateTexture(s_tAtlas.pTexture, &tRect, s_anPixels, nWidth * (int)sizeof(uint32_t));
    return pSlot;
}

void PutPixel(int nIndex, float fAlpha) {
    s_anPixels[nIndex] = (uint32_t)(SDL_clamp(fAlpha, 0.0f, 1.0f) * 255.0f + 0.5f) << 24 | 0x00FFFFFFu;
}

// The strokes (half width fHalf) and polygons of s_tPath, already in the sprite's pixels.
void RasterPath(int nWidth, int nHeight, float fHalf) {
    for (int nY = 0; nY < nHeight; nY++) {
        for (int nX = 0; nX < nWidth; nX++) {
            float fX = (float)nX + 0.5f, fY = (float)nY + 0.5f;
            float fLine = 1e9f, fFill = 1e9f, fHole = 1e9f;
            for (int i = 0; i < s_tPath.nParts; i++) {
                const Part& tPart = s_tPath.aParts[i];
                const SDL_FPoint* pPoints = s_tPath.aPoints + tPart.nFirst;
                if (tPart.nCount <= 0) {
                    continue;
                }
                if (tPart.bFill) {
                    float fD = PolygonDistance(fX, fY, pPoints, tPart.nCount);
                    float& fInto = tPart.bHole ? fHole : fFill;
                    fInto = fD < fInto ? fD : fInto;
                    continue;
                }
                if (tPart.nCount == 1) {
                    float fD = SegmentDistance(fX, fY, pPoints[0], pPoints[0]) - fHalf;
                    fLine = fD < fLine ? fD : fLine;
                }
                for (int k = 1; k < tPart.nCount; k++) {
                    float fD = SegmentDistance(fX, fY, pPoints[k - 1], pPoints[k]) - fHalf;
                    fLine = fD < fLine ? fD : fLine;
                }
            }
            float fAlpha = Coverage(fLine < fFill ? fLine : fFill);
            PutPixel(nY * nWidth + nX, fAlpha * (1.0f - Coverage(fHole)));
        }
    }
}

// The part tFrom of the sprite over tTo, whole pixels.
void Piece(const Sprite& tSprite, SDL_Rect tFrom, SDL_Rect tTo, SDL_FColor tColor, bool bMirrorX, bool bMirrorY) {
    if (s_nQuads >= kMaxQuads) {
        Flush();
    }
    SDL_Vertex* p = s_aVertices + s_nQuads * 4;
    float fLeft = (float)tTo.x, fTop = (float)tTo.y;
    float fRight = (float)(tTo.x + tTo.w), fBottom = (float)(tTo.y + tTo.h);
    float fU0 = (float)(tSprite.nX + tFrom.x) / kAtlasSize, fV0 = (float)(tSprite.nY + tFrom.y) / kAtlasSize;
    float fU1 = (float)(tSprite.nX + tFrom.x + tFrom.w) / kAtlasSize;
    float fV1 = (float)(tSprite.nY + tFrom.y + tFrom.h) / kAtlasSize;
    if (bMirrorX) {
        float f = fU0;
        fU0 = fU1, fU1 = f;
    }
    if (bMirrorY) {
        float f = fV0;
        fV0 = fV1, fV1 = f;
    }
    p[0] = {{fLeft, fTop}, tColor, {fU0, fV0}};
    p[1] = {{fRight, fTop}, tColor, {fU1, fV0}};
    p[2] = {{fRight, fBottom}, tColor, {fU1, fV1}};
    p[3] = {{fLeft, fBottom}, tColor, {fU0, fV1}};
    s_nQuads++;
}

// One textured quad; nX,nY is its top left, whole pixels.
void Quad(const Sprite& tSprite, int nX, int nY, SDL_FColor tColor, bool bMirrorX = false, bool bMirrorY = false) {
    Piece(tSprite, {0, 0, tSprite.nWidth, tSprite.nHeight}, {nX, nY, tSprite.nWidth, tSprite.nHeight}, tColor,
          bMirrorX, bMirrorY);
}

int Round(float f) {
    return (int)floorf(f + 0.5f);
}

// Sizes are kept in quarter pixels.
int Quarters(float f) {
    return Round(f * 4.0f);
}

// ---- round shapes and boxes, centred ----
// All but the shade are symmetric both ways: their sprite is the top left quarter, which keeps the atlas small.

const Sprite* ShapeSprite(SpriteKind eKind, int nA, int nB, int nC, int nD) {
    uint64_t nKey = SpriteKey(eKind, nA, nB, nC, nD);
    Sprite* pSlot = nullptr;
    if (const Sprite* pFound = FindSprite(nKey, &pSlot)) {
        return pFound;
    }
    float fA = (float)nA / 4.0f, fB = (float)nB / 4.0f, fC = (float)nC / 4.0f, fD = (float)nD / 4.0f;
    bool bBox = eKind == kSpriteBox || eKind == kSpriteBoxLine;
    // The centre is a pixel corner, so the mirrored quarters meet exactly.
    int nHalfWidth = (int)ceilf(bBox ? fA / 2.0f : fA) + 1;
    int nHalfHeight = (int)ceilf(bBox ? fB / 2.0f : fA) + 1;
    int nWidth = eKind == kSpriteShade ? 2 * nHalfWidth : nHalfWidth;
    int nHeight = eKind == kSpriteShade ? 2 * nHalfHeight : nHalfHeight;
    if (nWidth > kMaxSprite || nHeight > kMaxSprite) {
        return nullptr;
    }
    float fCx = (float)nHalfWidth, fCy = (float)nHalfHeight;
    for (int nY = 0; nY < nHeight; nY++) {
        for (int nX = 0; nX < nWidth; nX++) {
            float fX = (float)nX + 0.5f - fCx, fY = (float)nY + 0.5f - fCy;
            float fAlpha = 0.0f;
            if (bBox) {
                float fQx = fabsf(fX) - (fA / 2.0f - fC), fQy = fabsf(fY) - (fB / 2.0f - fC);
                float fOutX = fQx > 0.0f ? fQx : 0.0f, fOutY = fQy > 0.0f ? fQy : 0.0f;
                float fInner = fQx > fQy ? fQx : fQy;
                float fDistance = sqrtf(fOutX * fOutX + fOutY * fOutY) + (fInner < 0.0f ? fInner : 0.0f) - fC;
                fAlpha = Coverage(fDistance);
                if (eKind == kSpriteBoxLine) {
                    fAlpha *= Coverage(-fD - fDistance);
                }
            } else {
                float fLength = sqrtf(fX * fX + fY * fY);
                fAlpha = Coverage(fLength - fA);
                if (eKind == kSpriteRing) {
                    fAlpha *= Coverage(fA - fB - fLength);
                } else if (eKind == kSpriteShade) {
                    // Brightest up and left of the middle, as a lamp over the shoulder would light a knob.
                    float fHx = fX + 0.28f * fA, fHy = fY + 0.32f * fA;
                    float fT = 1.0f - sqrtf(fHx * fHx + fHy * fHy) / (1.05f * fA);
                    fT = SDL_clamp(fT, 0.0f, 1.0f);
                    fAlpha *= fT * fT * (3.0f - 2.0f * fT);
                }
            }
            PutPixel(nY * nWidth + nX, fAlpha);
        }
    }
    return AddSprite(nKey, nWidth, nHeight);
}

void Centred(const Sprite* pSprite, float fX, float fY, SDL_FColor tColor) {
    if (pSprite && tColor.a > 0.0f) {
        Quad(*pSprite, Round(fX - (float)pSprite->nWidth / 2.0f), Round(fY - (float)pSprite->nHeight / 2.0f), tColor);
    }
}

void Mirrored(const Sprite* pSprite, float fX, float fY, SDL_FColor tColor) {
    if (!pSprite || !(tColor.a > 0.0f)) {
        return;
    }
    int nX = Round(fX), nY = Round(fY);
    Quad(*pSprite, nX - pSprite->nWidth, nY - pSprite->nHeight, tColor);
    Quad(*pSprite, nX, nY - pSprite->nHeight, tColor, true, false);
    Quad(*pSprite, nX - pSprite->nWidth, nY, tColor, false, true);
    Quad(*pSprite, nX, nY, tColor, true, true);
}

void Disc(float fX, float fY, float fRadius, SDL_FColor tColor) {
    Mirrored(ShapeSprite(kSpriteDisc, Quarters(fRadius), 0, 0, 0), fX, fY, tColor);
}

void Ring(float fX, float fY, float fRadius, float fWidth, SDL_FColor tColor) {
    Mirrored(ShapeSprite(kSpriteRing, Quarters(fRadius), Quarters(fWidth), 0, 0), fX, fY, tColor);
}

void Shade(float fX, float fY, float fRadius, SDL_FColor tColor) {
    Centred(ShapeSprite(kSpriteShade, Quarters(fRadius), 0, 0, 0), fX, fY, tColor);
}

// A box too large for one sprite: its corners, and their inner pixels stretched between them.
void LargeBox(SpriteKind eKind, float fX, float fY, float fWidth, float fHeight, float fCorner, float fLine,
              SDL_FColor tColor) {
    int nCutX = SDL_max((int)(fWidth / 2.0f - fCorner - fLine) - 2, 0);
    int nCutY = SDL_max((int)(fHeight / 2.0f - fCorner - fLine) - 2, 0);
    const Sprite* pSprite = ShapeSprite(eKind, Quarters(fWidth - 2.0f * (float)nCutX),
                                        Quarters(fHeight - 2.0f * (float)nCutY), Quarters(fCorner), Quarters(fLine));
    if (!pSprite || !(tColor.a > 0.0f)) {
        return;
    }
    int nX = Round(fX), nY = Round(fY), nWide = pSprite->nWidth, nHigh = pSprite->nHeight;
    const int anX[4] = {nX - nCutX - nWide, nX - nCutX, nX + nCutX, nX + nCutX + nWide};
    const int anY[4] = {nY - nCutY - nHigh, nY - nCutY, nY + nCutY, nY + nCutY + nHigh};
    for (int nRow = 0; nRow < 3; nRow++) {
        for (int nColumn = 0; nColumn < 3; nColumn++) {
            SDL_Rect tTo = {anX[nColumn], anY[nRow], anX[nColumn + 1] - anX[nColumn], anY[nRow + 1] - anY[nRow]};
            bool bMiddle = nRow == 1 && nColumn == 1;
            if (tTo.w <= 0 || tTo.h <= 0 || (bMiddle && eKind == kSpriteBoxLine)) {
                continue;
            }
            SDL_Rect tFrom = {nColumn == 1 ? nWide - 1 : 0, nRow == 1 ? nHigh - 1 : 0, nColumn == 1 ? 1 : nWide,
                              nRow == 1 ? 1 : nHigh};
            Piece(*pSprite, tFrom, tTo, tColor, nColumn == 2, nRow == 2);
        }
    }
}

constexpr float kLargeBox = 512.0f;

void Box(float fX, float fY, float fWidth, float fHeight, float fCorner, SDL_FColor tColor) {
    if (fWidth > kLargeBox || fHeight > kLargeBox) {
        LargeBox(kSpriteBox, fX, fY, fWidth, fHeight, fCorner, 0.0f, tColor);
        return;
    }
    Mirrored(ShapeSprite(kSpriteBox, Quarters(fWidth), Quarters(fHeight), Quarters(fCorner), 0), fX, fY, tColor);
}

void BoxLine(float fX, float fY, float fWidth, float fHeight, float fCorner, float fLine, SDL_FColor tColor) {
    if (fWidth > kLargeBox || fHeight > kLargeBox) {
        LargeBox(kSpriteBoxLine, fX, fY, fWidth, fHeight, fCorner, fLine, tColor);
        return;
    }
    Mirrored(ShapeSprite(kSpriteBoxLine, Quarters(fWidth), Quarters(fHeight), Quarters(fCorner), Quarters(fLine)), fX,
             fY, tColor);
}

// ---- the stroke font ----
// Cap height 12 units: caps from y 0 to the baseline at 12, small letters from 4, descenders to 15.5.

struct Glyph {
    float fWidth;
    const char* szPath;
};

constexpr float kCapUnits = 12.0f;
constexpr float kGapUnits = 3.1f;
constexpr float kSpaceUnits = 5.0f;

// ASCII 32 to 126.
constexpr Glyph kFont[] = {
    {0, ""},  // space
    {0, "0 0 0 8|0 12"},
    {3, "0 0 0 3|3 0 3 3"},
    {7.5f, "2.8 1 1.6 11|6 1 4.8 11|0.6 4 7.5 4|0 8 6.9 8"},
    {6, "@3 3.6 2.8 2.4 -20 -270 @3 8.4 3 2.4 -90 160|3 -0.8 3 12.8"},
    {8.5f, "@1.9 2.6 1.9 2.6 0 360|@6.6 9.4 1.9 2.6 0 360|7.8 0 0.7 12"},
    {8, "8 12 2.3 4.4 @3.6 2.5 1.9 2.5 138 405 1.6 6.9 @3.4 9 3.4 3 225 40 8 6.3"},
    {0, "0 0 0 3"},
    {2, "@5 6 5 8.6 133 227"},
    {2, "@-3 6 5 8.6 -47 47"},
    {5, "2.5 1 2.5 6.6|0.2 2.3 4.8 5.3|4.8 2.3 0.2 5.3"},
    {6.5f, "3.25 3.5 3.25 10|0 6.75 6.5 6.75"},
    {1, "1 11.6 0 14.2"},
    {4, "0 7.2 4 7.2"},
    {0, "0 12"},
    {5, "5 0 0 12.5"},
    {6.5f, "@3.25 6 3.25 6 0 360"},  // 0
    {3.2f, "0 2.4 3.2 0 3.2 12"},
    {6.5f, "@3.25 3.4 3.1 3.4 175 395 0 12 6.5 12"},
    {6.5f, "@3.1 3 2.9 3 205 450|@3.1 9 3.4 3 270 515"},
    {7, "5.2 12 5.2 0 0 8.6 7 8.6"},
    {6.5f, "5.9 0 0.9 0 0.4 5.8 @3.2 8.2 3.3 3.8 222 510"},
    {6.5f, "5.6 0.2 @5 8.3 5 8.3 -92 -180|@3.25 8.3 3.25 3.7 0 360"},
    {6.5f, "0 0 6.5 0 2.2 12"},
    {6.5f, "@3.25 2.9 2.8 2.9 0 360|@3.25 8.9 3.25 3.1 0 360"},
    {6.5f, "@3.25 3.7 3.25 3.7 0 360|@1.5 3.7 5 8.3 0 88 0.9 11.8"},
    {0, "0 5|0 12"},  // :
    {1, "1 5|1 11.6 0 14.2"},
    {5.5f, "5.5 2.8 0 7 5.5 11.2"},
    {6, "0 5 6 5|0 9 6 9"},
    {5.5f, "0 2.8 5.5 7 0 11.2"},
    {6, "@3 3 3 3 180 450 3 8.4|3 12"},
    {10, "@5 6.6 2.2 2.6 0 360|7.2 4 7.2 7.6 @8.6 7.6 1.4 1.6 180 0 @5 6 5 6.4 4 -301"},
    {8, "0 12 4 0 8 12|1.45 8 6.55 8"},  // A
    {7, "0 0 0 12|0 0 3.8 0 @3.8 3 2.8 3 -90 90 0 6|3.8 6 @3.9 9 3.1 3 -90 90 0 12"},
    {8, "@4.5 6 4.5 6 48 312"},
    {8, "0 0 0 12|0 0 2.5 0 @2.5 6 5.5 6 -90 90 0 12"},
    {6, "6 0 0 0 0 12 6 12|0 6 5 6"},
    {6, "6 0 0 0 0 12|0 6 5 6"},
    {8.8f, "@4.5 6 4.5 6 -50 -360 5.2 6"},
    {7.5f, "0 0 0 12|7.5 0 7.5 12|0 6 7.5 6"},
    {0, "0 0 0 12"},
    {5, "5 0 5 9 @2.5 9 2.5 3 0 180"},
    {7, "0 0 0 12|6.6 0 0 7.2|2.7 4.6 7 12"},
    {6, "0 0 0 12 6 12"},
    {9.5f, "0 12 0 0 4.75 8 9.5 0 9.5 12"},
    {7.8f, "0 12 0 0 7.8 12 7.8 0"},
    {9, "@4.5 6 4.5 6 0 360"},
    {7, "0 12 0 0 3.8 0 @3.8 3.3 3.2 3.3 -90 90 0 6.6"},
    {9, "@4.5 6 4.5 6 0 360|5.4 8.6 9 12.6"},
    {7, "0 12 0 0 3.8 0 @3.8 3.3 3.2 3.3 -90 90 0 6.6|3.6 6.6 7 12"},
    {7, "@3.5 3 3.3 3 -18 -270 @3.5 9 3.5 3 -90 162"},
    {7.4f, "0 0 7.4 0|3.7 0 3.7 12"},
    {7.6f, "0 0 0 8.2 @3.8 8.2 3.8 3.8 180 0 7.6 0"},
    {8, "0 0 4 12 8 0"},
    {11, "0 0 2.75 12 5.5 2.5 8.25 12 11 0"},
    {7.4f, "0 0 7.4 12|7.4 0 0 12"},
    {8, "0 0 4 6 8 0|4 6 4 12"},
    {7, "0 0 7 0 0 12 7 12"},
    {2, "2 -0.5 0 -0.5 0 13 2 13"},  // [
    {5, "0 0 5 12.5"},
    {2, "0 -0.5 2 -0.5 2 13 0 13"},
    {5, "0 4.5 2.5 0 5 4.5"},
    {6, "0 14 6 14"},
    {2, "0 0 2 2.6"},
    {6, "@3 8 3 4 0 360|6 4 6 12"},  // a
    {6, "0 0 0 12|@3 8 3 4 0 360"},
    {5.4f, "@3.2 8 3.2 4 47 313"},
    {6, "@3 8 3 4 0 360|6 0 6 12"},
    {6, "0 8 6 8 @3 8 3 4 0 -312"},
    {3.8f, "3.8 0.1 @3.2 2.4 1.7 2.3 -90 -180 1.5 12|0 4.3 3.6 4.3"},
    {6, "@3 8 3 4 0 360|6 4 6 12.6 @3.1 12.6 2.9 2.9 0 145"},
    {5.6f, "0 0 0 12|@2.8 7.1 2.8 3.1 180 360 5.6 12"},
    {0, "0 4.2 0 12|0 1"},
    {2.6f, "2.6 4.2 2.6 13.4 @0.8 13.4 1.8 2.1 0 130|2.6 1"},
    {5.6f, "0 0 0 12|5.1 4.1 0 9.1|1.9 7.4 5.6 12"},
    {1.8f, "0 0 0 10.4 @1.8 10.4 1.8 1.6 180 90"},
    {9.2f, "0 4 0 12|@2.3 6.8 2.3 2.8 180 360 4.6 12|@6.9 6.8 2.3 2.8 180 360 9.2 12"},
    {5.6f, "0 4 0 12|@2.8 7.1 2.8 3.1 180 360 5.6 12"},
    {6.4f, "@3.2 8 3.2 4 0 360"},
    {6, "0 4 0 15.5|@3 8 3 4 0 360"},
    {6, "@3 8 3 4 0 360|6 4 6 15.5"},
    {4.2f, "0 4 0 12|@3.3 7.6 3.3 3.5 180 286"},
    {5.2f, "@2.7 6 2.4 2 -22 -270 @2.6 10 2.6 2 -90 158"},
    {4.2f, "1.5 1.4 1.5 10 @3.3 10 1.8 2 180 75|0 4.3 4 4.3"},
    {5.6f, "0 4 0 8.9 @2.8 8.9 2.8 3.1 180 0|5.6 4 5.6 12"},
    {6, "0 4 3 12 6 4"},
    {9, "0 4 2.2 12 4.5 5.5 6.8 12 9 4"},
    {5.6f, "0 4 5.6 12|5.6 4 0 12"},
    {6, "0 4 3.2 12|6 4 2 15.5"},
    {5.2f, "0 4 5.2 4 0 12 5.2 12"},
    {3, "3 -0.5 @3 1.2 1.5 1.7 -90 -180 1.5 4.6 0 6.25 1.5 7.9 1.5 11.3 @3 11.3 1.5 1.7 180 90"},  // {
    {0, "0 -0.5 0 13.5"},
    {3, "0 -0.5 @0 1.2 1.5 1.7 -90 0 1.5 4.6 3 6.25 1.5 7.9 1.5 11.3 @0 11.3 1.5 1.7 0 90"},
    {7, "0 8 1 6.5 2.4 6.3 4.6 7.7 6 7.5 7 6"},
};
static_assert(sizeof(kFont) / sizeof(kFont[0]) == 95, "one glyph for each printable ASCII character");

constexpr Glyph kBoxGlyph = {5, "0 0.5 5 0.5 5 12 0 12 0 0.5"};

// The next codepoint of UTF-8 text; U+FFFD for a byte that is part of none.
uint32_t NextCodepoint(const char** psz) {
    const unsigned char* p = (const unsigned char*)*psz;
    uint32_t nCode = p[0];
    int nMore = 0;
    uint32_t nLeast = 0;
    if (nCode >= 0xF0 && nCode <= 0xF4) {
        nCode &= 0x07, nMore = 3, nLeast = 0x10000;
    } else if (nCode >= 0xE0 && nCode <= 0xEF) {
        nCode &= 0x0F, nMore = 2, nLeast = 0x800;
    } else if (nCode >= 0xC2 && nCode <= 0xDF) {
        nCode &= 0x1F, nMore = 1, nLeast = 0x80;
    } else {
        *psz += 1;
        return nCode < 0x80 ? nCode : 0xFFFD;
    }
    for (int i = 1; i <= nMore; i++) {
        if ((p[i] & 0xC0) != 0x80) {
            *psz += 1;
            return 0xFFFD;
        }
        nCode = nCode << 6 | (p[i] & 0x3F);
    }
    if (nCode < nLeast || nCode > 0x10FFFF || (nCode >= 0xD800 && nCode <= 0xDFFF)) {
        *psz += 1;
        return 0xFFFD;
    }
    *psz += nMore + 1;
    return nCode;
}

// The font is ASCII: an accented Latin-1 letter (a translated skill's name) is drawn as its plain one, anything else as a box.
uint32_t Plain(uint32_t nCode) {
    static constexpr char kLatin1[] = "AAAAAAACEEEEIIIIDNOOOOOxOUUUUYPsaaaaaaaceeeeiiiidnooooo/ouuuuypy";  // from U+00C0
    static_assert(sizeof(kLatin1) == 65, "one letter for each of U+00C0 to U+00FF");
    if (nCode >= 0xC0 && nCode <= 0xFF) {
        return (uint32_t)kLatin1[nCode - 0xC0];
    }
    return nCode == 0x2019 ? '\'' : nCode;
}

const Glyph& GlyphOf(uint32_t nCode) {
    return nCode >= 32 && nCode < 127 ? kFont[nCode - 32] : kBoxGlyph;
}

struct TextStyle {
    float fScale;    // pixels per font unit
    float fHalf;     // half the stroke
    float fOutline;  // added round it, dark
};

TextStyle StyleFor(float fCap) {
    float fStroke = SDL_max(1.5f, fCap * 0.118f);
    return {fCap / kCapUnits, fStroke / 2.0f, SDL_max(1.0f, fCap * 0.075f)};
}

float Advance(uint32_t nCode, const TextStyle& tStyle) {
    if (nCode == ' ') {
        return (float)Round(kSpaceUnits * tStyle.fScale);
    }
    float fWidth = (float)Round(GlyphOf(nCode).fWidth * tStyle.fScale);
    return fWidth + (float)Round(SDL_max(kGapUnits * tStyle.fScale, 2.0f * tStyle.fHalf + 1.0f));
}

float TextWidth(const char* sz, float fCap) {
    if (!sz || !(fCap > 0.0f)) {
        return 0.0f;
    }
    TextStyle tStyle = StyleFor(fCap);
    float fWidth = 0.0f, fLast = 0.0f;
    while (*sz) {
        uint32_t nCode = Plain(NextCodepoint(&sz));
        float fAdvance = Advance(nCode, tStyle);
        fWidth += fAdvance;
        fLast = nCode == ' ' ? 0.0f : fAdvance - (float)Round(GlyphOf(nCode).fWidth * tStyle.fScale);
    }
    // The gap after the last letter gives way to the stroke's own overhang.
    return fWidth - fLast + (fWidth > 0.0f ? 2.0f * tStyle.fHalf : 0.0f);
}

// A font y in pixels below the cap line; cap line, x height, middle and baseline fall on whole pixels, for sharp bars.
float GlyphY(float fY, float fScale) {
    constexpr float kAnchors[] = {0.0f, 4.0f, 6.0f, 12.0f, 15.5f};
    int i = 1;
    while (i < 4 && fY > kAnchors[i]) {
        i++;
    }
    float fFrom = (float)Round(kAnchors[i - 1] * fScale), fTo = (float)Round(kAnchors[i] * fScale);
    return fFrom + (fY - kAnchors[i - 1]) / (kAnchors[i] - kAnchors[i - 1]) * (fTo - fFrom);
}

int GlyphPad(const TextStyle& tStyle) {
    return (int)ceilf(tStyle.fHalf + tStyle.fOutline + 1.0f + tStyle.fScale);
}

const Sprite* GlyphSprite(uint32_t nCode, float fCap, const TextStyle& tStyle, float fHalf) {
    if (nCode < 32 || nCode >= 127) {
        nCode = 127;
    }
    uint64_t nKey = SpriteKey(kSpriteGlyph, (int)nCode, Quarters(fCap), Round(fHalf * 16.0f), 0);
    Sprite* pSlot = nullptr;
    if (const Sprite* pFound = FindSprite(nKey, &pSlot)) {
        return pFound;
    }
    const Glyph& tGlyph = GlyphOf(nCode);
    int nPad = GlyphPad(tStyle);
    int nBody = Round(tGlyph.fWidth * tStyle.fScale);
    int nWidth = nBody + 2 * nPad;
    int nHeight = Round(15.5f * tStyle.fScale) + 2 * nPad;
    if (nWidth > kMaxSprite || nHeight > kMaxSprite) {
        return nullptr;
    }
    // A stroke an odd number of pixels wide sits on pixel centres, an even one between them.
    float fSnap = (Round(2.0f * tStyle.fHalf) & 1) ? 0.5f : 0.0f;
    float fScaleX = tGlyph.fWidth > 0.0f ? (float)nBody / tGlyph.fWidth : tStyle.fScale;
    ParsePath(tGlyph.szPath, &s_tPath);
    for (int i = 0; i < s_tPath.nPoints; i++) {
        SDL_FPoint& tPoint = s_tPath.aPoints[i];
        tPoint.x = (float)nPad + fSnap + tPoint.x * fScaleX;
        tPoint.y = (float)nPad + fSnap + GlyphY(tPoint.y, tStyle.fScale);
    }
    RasterPath(nWidth, nHeight, fHalf);
    return AddSprite(nKey, nWidth, nHeight);
}

// The text from its left edge fX, its capitals centred on fY. tColor is the letters'; the outline is dark.
float Text(const char* sz, float fX, float fY, float fCap, SDL_FColor tColor) {
    float fWidth = TextWidth(sz, fCap);
    if (fWidth <= 0.0f || !(tColor.a > 0.0f)) {
        return fWidth;
    }
    TextStyle tStyle = StyleFor(fCap);
    int nPad = GlyphPad(tStyle);
    int nTop = Round(fY - (float)Round(fCap) / 2.0f) - nPad;
    // All outlines first, so none lies over its neighbour's letter.
    for (int nPass = 0; nPass < 2; nPass++) {
        float fPen = (float)Round(fX);
        const char* p = sz;
        while (*p) {
            uint32_t nCode = Plain(NextCodepoint(&p));
            if (nCode != ' ') {
                float fHalf = nPass ? tStyle.fHalf : tStyle.fHalf + tStyle.fOutline;
                if (const Sprite* pSprite = GlyphSprite(nCode, fCap, tStyle, fHalf)) {
                    Quad(*pSprite, (int)fPen - nPad, nTop, nPass ? tColor : Fade(kInk, tColor.a * 0.8f));
                }
            }
            fPen += Advance(nCode, tStyle);
        }
    }
    return fWidth;
}

// Centred on fX, made smaller where it is wider than fMost.
void CentredText(const char* sz, float fX, float fY, float fCap, float fMost, SDL_FColor tColor) {
    float fWidth = TextWidth(sz, fCap);
    if (fWidth > fMost && fWidth > 0.0f) {
        fCap *= fMost / fWidth;
        fWidth = TextWidth(sz, fCap);
    }
    Text(sz, fX - fWidth / 2.0f, fY, fCap, tColor);
}

// ---- icons, in a square from -1 to 1 ----

enum Icon : uint8_t {
    kIconPotion,
    kIconSecond,  // the Roman two: the letters alone read as a pause sign
    kIconMap,
    kIconBag,
    kIconGear,
    kIconPlus,  // the D-pad's cross, filled
    kIconPlusLine,
    kIconArmUp,
    kIconArmDown,
    kIconArmLeft,
    kIconArmRight,
    kIconPointUp,
    kIconPointDown,
    kIconPointLeft,
    kIconPointRight,
    kIconPsCross,
    kIconPsCircle,
    kIconPsSquare,
    kIconPsTriangle,
    kIconView,
    kIconMenu,
    kIconCount,
};

#define D2_PLUS                                                                                  \
    "-0.34 -1 0.34 -1 0.34 -0.34 1 -0.34 1 0.34 0.34 0.34 0.34 1 -0.34 1 -0.34 0.34 -1 0.34 -1 -0.34 -0.34 -0.34"

constexpr const char* kIcons[] = {
    "-0.3 -0.95 0.3 -0.95|-0.2 -0.95 -0.2 -0.37 @0 0.3 0.68 0.68 -107 -433 0.2 -0.37 0.2 -0.95",
    "-0.62 -0.8 0.62 -0.8|-0.62 0.8 0.62 0.8|-0.28 -0.8 -0.28 0.8|0.28 -0.8 0.28 0.8",
    "-0.95 -0.62 -0.32 -0.85 0.32 -0.62 0.95 -0.85 0.95 0.62 0.32 0.85 -0.32 0.62 -0.95 0.85 -0.95 -0.62|"
    "-0.32 -0.85 -0.32 0.62|0.32 -0.62 0.32 0.85",
    // a sack tied at the neck
    "-0.25 -0.48 -0.48 -0.9 -0.16 -0.76 0 -0.95 0.16 -0.76 0.48 -0.9 0.25 -0.48 0.66 -0.1 0.9 0.4 0.86 0.72 "
    "0.62 0.9 -0.62 0.9 -0.86 0.72 -0.9 0.4 -0.66 -0.1 -0.25 -0.48|-0.36 -0.45 0.36 -0.45",
    "",  // the gear is made in GearPath
    "F " D2_PLUS,
    D2_PLUS " -0.34 -1",
    "F -0.34 -1 0.34 -1 0.34 -0.3 -0.34 -0.3",
    "F -0.34 1 0.34 1 0.34 0.3 -0.34 0.3",
    "F -1 -0.34 -0.3 -0.34 -0.3 0.34 -1 0.34",
    "F 1 -0.34 0.3 -0.34 0.3 0.34 1 0.34",
    "F 0 -1 0.95 0.55 -0.95 0.55",
    "F 0 1 0.95 -0.55 -0.95 -0.55",
    "F -1 0 0.55 -0.95 0.55 0.95",
    "F 1 0 -0.55 -0.95 -0.55 0.95",
    "-0.8 -0.8 0.8 0.8|0.8 -0.8 -0.8 0.8",
    "@0 0 0.95 0.95 0 360",
    "-0.82 -0.82 0.82 -0.82 0.82 0.82 -0.82 0.82 -0.82 -0.82",
    "0 -0.98 0.92 0.64 -0.92 0.64 0 -0.98",
    "0.33 -0.22 0.33 -0.89 -1 -0.89 -1 0.22 -0.33 0.22|-0.33 -0.22 1 -0.22 1 0.89 -0.33 0.89 -0.33 -0.22",
    "-1 -0.67 1 -0.67|-1 0 1 0|-1 0.67 1 0.67",
};
static_assert(sizeof(kIcons) / sizeof(kIcons[0]) == kIconCount, "one path for each icon");

#undef D2_PLUS

void GearPath(Path* pPath) {
    constexpr int kTeeth = 8;
    pPath->Clear();
    pPath->Begin(true);
    for (int i = 0; i < kTeeth; i++) {
        float fAt = 360.0f * (float)i / kTeeth;
        pPath->Arc(0, 0, 1.0f, 1.0f, fAt - 10.0f, fAt + 10.0f);
        pPath->Arc(0, 0, 0.72f, 0.72f, fAt + 16.0f, fAt + 29.0f);
    }
    pPath->Begin(true, true);
    pPath->Arc(0, 0, 0.32f, 0.32f, 0, 350);
}

// fRadius is half the icon's side, fHalf half its line; a filled shape grows by fHalf.
void DrawIcon(Icon eIcon, float fX, float fY, float fRadius, float fHalf, SDL_FColor tColor) {
    uint64_t nKey = SpriteKey(kSpriteIcon, eIcon, Quarters(fRadius), Round(fHalf * 16.0f), 0);
    Sprite* pSlot = nullptr;
    const Sprite* pSprite = FindSprite(nKey, &pSlot);
    if (!pSprite) {
        int nSide = (int)ceilf(2.0f * (fRadius + fHalf)) + 2;
        if (nSide > kMaxSprite) {
            return;
        }
        if (eIcon == kIconGear) {
            GearPath(&s_tPath);
            // The teeth's outline as a line too, to grow the shape by fHalf.
            int nFirst = s_tPath.aParts[0].nFirst, nCount = s_tPath.aParts[0].nCount;
            if (fHalf > 0.0f) {
                s_tPath.Begin();
                for (int i = 0; i <= nCount; i++) {
                    s_tPath.Add(s_tPath.aPoints[nFirst + i % nCount].x, s_tPath.aPoints[nFirst + i % nCount].y);
                }
            }
        } else {
            ParsePath(kIcons[eIcon], &s_tPath);
        }
        for (int i = 0; i < s_tPath.nPoints; i++) {
            SDL_FPoint& tPoint = s_tPath.aPoints[i];
            tPoint.x = (float)nSide / 2.0f + tPoint.x * fRadius;
            tPoint.y = (float)nSide / 2.0f + tPoint.y * fRadius;
        }
        RasterPath(nSide, nSide, fHalf);
        pSprite = AddSprite(nKey, nSide, nSide);
    }
    Centred(pSprite, fX, fY, tColor);
}

// ---- button labels ----

// A label's width at height fHeight.
float LabelWidth(const Pad::ButtonLabel& tLabel, float fHeight) {
    if (tLabel.eShape == Pad::kLabelNone) {
        return 0.0f;
    }
    if (tLabel.eShape != Pad::kLabelBar) {
        return fHeight;
    }
    return SDL_max(fHeight * 1.5f, TextWidth(tLabel.szText, fHeight * 0.5f) + fHeight * 0.66f);
}

void Label(const Pad::ButtonLabel& tLabel, float fX, float fY, float fHeight) {
    const float fR = fHeight / 2.0f;
    const float fLine = SDL_max(1.25f, fHeight * 0.065f);
    const float fEdge = SDL_max(1.0f, fHeight * 0.04f);
    const float fStroke = SDL_max(0.7f, fHeight * 0.042f);
    const SDL_FColor tFill = Fade(kDark, 0.86f);
    const SDL_FColor tRim = kGold;
    const SDL_FColor tInk = Fade(kInk, 0.75f);
    switch (tLabel.eShape) {
    case Pad::kLabelNone:
        return;
    case Pad::kLabelBar: {
        float fWidth = LabelWidth(tLabel, fHeight);
        float fTall = fHeight * 0.88f;
        Box(fX, fY, fWidth, fTall, fTall * 0.34f, tInk);
        Box(fX, fY, fWidth - 2 * fEdge, fTall - 2 * fEdge, fTall * 0.34f - fEdge, tFill);
        BoxLine(fX, fY, fWidth - 2 * fEdge, fTall - 2 * fEdge, fTall * 0.34f - fEdge, fLine, tRim);
        CentredText(tLabel.szText, fX, fY, fHeight * 0.48f, fWidth - fHeight * 0.4f, kBone);
        return;
    }
    case Pad::kLabelCross: {
        float fSize = fR * 0.94f;
        DrawIcon(kIconPlus, fX, fY, fSize, fEdge + fLine * 0.5f, tInk);
        DrawIcon(kIconPlus, fX, fY, fSize, 0.0f, Fade(kDark, 0.92f));
        if (tLabel.eDirection != Pad::kDirNone) {
            Icon eArm = tLabel.eDirection == Pad::kDirUp     ? kIconArmUp
                        : tLabel.eDirection == Pad::kDirDown ? kIconArmDown
                        : tLabel.eDirection == Pad::kDirLeft ? kIconArmLeft
                                                             : kIconArmRight;
            DrawIcon(eArm, fX, fY, fSize, 0.0f, kBright);
        }
        DrawIcon(kIconPlusLine, fX, fY, fSize, fLine * 0.5f, tRim);
        return;
    }
    default:
        break;
    }
    Disc(fX, fY, fR, tInk);
    Disc(fX, fY, fR - fEdge, tFill);
    Ring(fX, fY, fR - fEdge, fLine, tRim);
    switch (tLabel.eShape) {
    case Pad::kLabelCircle:
        CentredText(tLabel.szText, fX, fY, fHeight * 0.5f, fHeight * 0.74f, kBone);
        break;
    case Pad::kLabelStick: {
        if (tLabel.eDirection == Pad::kDirNone) {
            Ring(fX, fY, fR * 0.68f, SDL_max(1.0f, fLine * 0.6f), Fade(tRim, 0.6f));
            CentredText(tLabel.szText, fX, fY, fHeight * (tLabel.szText[1] ? 0.3f : 0.38f), fR * 1.1f, kBone);
        } else {
            float fDx = tLabel.eDirection == Pad::kDirLeft ? -1.0f : tLabel.eDirection == Pad::kDirRight ? 1.0f : 0.0f;
            float fDy = tLabel.eDirection == Pad::kDirUp ? -1.0f : tLabel.eDirection == Pad::kDirDown ? 1.0f : 0.0f;
            Icon ePoint = tLabel.eDirection == Pad::kDirUp     ? kIconPointUp
                          : tLabel.eDirection == Pad::kDirDown ? kIconPointDown
                          : tLabel.eDirection == Pad::kDirLeft ? kIconPointLeft
                                                               : kIconPointRight;
            // The letter gives way to the arrow.
            CentredText(tLabel.szText, fX - fDx * fR * 0.2f, fY - fDy * fR * 0.24f, fHeight * 0.32f, fR, kBone);
            DrawIcon(ePoint, fX + fDx * fR * 0.48f, fY + fDy * fR * 0.48f, fR * 0.26f, 0.0f, kBright);
        }
        break;
    }
    case Pad::kLabelPsCross:
        DrawIcon(kIconPsCross, fX, fY, fR * 0.42f, fStroke, kBone);
        break;
    case Pad::kLabelPsCircle:
        DrawIcon(kIconPsCircle, fX, fY, fR * 0.46f, fStroke, kBone);
        break;
    case Pad::kLabelPsSquare:
        DrawIcon(kIconPsSquare, fX, fY, fR * 0.46f, fStroke, kBone);
        break;
    case Pad::kLabelPsTriangle:
        DrawIcon(kIconPsTriangle, fX, fY + fR * 0.06f, fR * 0.52f, fStroke, kBone);
        break;
    default:
        break;
    }
}

// View and Menu carry a picture on the pad, not a word.
bool IsPictured(Pad::PadButton eButton) {
    return eButton == Pad::kPadView || eButton == Pad::kPadMenu;
}

float ButtonWidth(Pad::PadButton eButton, float fHeight) {
    Pad::ButtonLabel tLabel;
    Pad::GetButtonLabel(eButton, &tLabel);
    return IsPictured(eButton) ? fHeight : LabelWidth(tLabel, fHeight);
}

void ButtonFace(Pad::PadButton eButton, float fX, float fY, float fHeight) {
    if (!IsPictured(eButton)) {
        Pad::ButtonLabel tLabel;
        Pad::GetButtonLabel(eButton, &tLabel);
        Label(tLabel, fX, fY, fHeight);
        return;
    }
    const float fR = fHeight / 2.0f, fEdge = SDL_max(1.0f, fHeight * 0.04f);
    Disc(fX, fY, fR, Fade(kInk, 0.75f));
    Disc(fX, fY, fR - fEdge, Fade(kDark, 0.86f));
    Ring(fX, fY, fR - fEdge, SDL_max(1.25f, fHeight * 0.065f), kGold);
    DrawIcon(eButton == Pad::kPadView ? kIconView : kIconMenu, fX, fY, fR * 0.46f, SDL_max(0.6f, fHeight * 0.032f), kBone);
}

// ---- touch controls ----

struct Look {
    float fRim;   // the light rim's width
    float fEdge;  // the dark line beside it
    float fFill;  // alphas, at rest or pressed
    float fRimAlpha;
    float fInkAlpha;
    float fText;
    bool bPressed;
};

// One weight of line for every control of a frame, by the drawable's height.
Look LookFor(int nOutputHeight, float fOpacity, bool bPressed) {
    float o = SDL_clamp(fOpacity, 0.0f, 1.0f);
    float fLit = SDL_min(1.0f, o * 1.5f);
    return {SDL_max(1.25f, (float)nOutputHeight * 0.0024f),
            SDL_max(1.0f, (float)nOutputHeight * 0.0015f),
            o * (bPressed ? 1.3f : 0.85f),
            bPressed ? fLit : SDL_min(1.0f, o * 1.3f),
            o,
            bPressed ? fLit : SDL_min(1.0f, o * 1.55f),
            bPressed};
}

// A round face: fill, then the rim with a dark line on each side of it.
void Face(float fX, float fY, float fRadius, float fRim, const Look& tLook) {
    Disc(fX, fY, fRadius - tLook.fEdge, Fade(tLook.bPressed ? kPressedFill : kDark, tLook.fFill));
    Ring(fX, fY, fRadius, fRim + 2.0f * tLook.fEdge, Fade(kInk, tLook.fInkAlpha));
    Ring(fX, fY, fRadius - tLook.fEdge, fRim, Fade(tLook.bPressed ? kBright : kGold, tLook.fRimAlpha));
}

// An icon or a filled shape with its dark surround.
void Emblem(Icon eIcon, float fX, float fY, float fRadius, float fHalf, float fEdge, SDL_FColor tColor) {
    DrawIcon(eIcon, fX, fY, fRadius, fHalf + fEdge, Fade(kInk, tColor.a * 0.8f));
    DrawIcon(eIcon, fX, fY, fRadius, fHalf, tColor);
}

// The commands drawn as a picture instead of their word.
bool DrawCommandIcon(const Pad::TouchControl& tControl, float fRadius, const Look& tLook) {
    const float fX = tControl.fX, fY = tControl.fY;
    const float fHalf = tLook.fRim * 0.55f;
    const SDL_FColor tColor = Fade(kBone, tLook.fText);
    if (tControl.eCommand >= Pad::kCmdBelt1 && tControl.eCommand <= Pad::kCmdBelt4) {
        const char szColumn[2] = {(char)('1' + (tControl.eCommand - Pad::kCmdBelt1)), 0};
        float fSize = fRadius * 0.74f;
        Emblem(kIconPotion, fX, fY, fSize, fHalf, tLook.fEdge, tColor);
        CentredText(szColumn, fX, fY + fSize * 0.3f, fSize * 0.6f, fSize, tColor);
        return true;
    }
    if (tControl.eCommand == Pad::kCmdSecondBar) {
        Emblem(kIconSecond, fX, fY, fRadius * 0.46f, fHalf, tLook.fEdge, tColor);
        return true;
    }
    if (tControl.eCommand == Pad::kCmdMap) {
        Emblem(kIconMap, fX, fY, fRadius * 0.6f, fHalf, tLook.fEdge, tColor);
        return true;
    }
    if (tControl.eCommand == Pad::kCmdInventory) {
        Emblem(kIconBag, fX, fY, fRadius * 0.6f, fHalf, tLook.fEdge, tColor);
        return true;
    }
    return false;
}

// ---- skill slots ----

constexpr int kNameBytes = 48;

// The longest start of sz[0..nLength), cut between letters and ended with a dot, that fits fMost.
void CutName(const char* sz, int nLength, float fCap, float fMost, char (&szOut)[kNameBytes]) {
    szOut[0] = 0;
    const char* p = sz;
    while (*p && p < sz + nLength) {
        NextCodepoint(&p);
        const int nBytes = (int)(p - sz);
        if (nBytes + 2 > kNameBytes) {
            break;
        }
        char szTry[kNameBytes];
        memcpy(szTry, sz, (size_t)nBytes);
        memcpy(szTry + nBytes, ".", sizeof("."));
        if (TextWidth(szTry, fCap) > fMost) {
            break;
        }
        memcpy(szOut, szTry, (size_t)nBytes + sizeof("."));
    }
}

// Words on two lines no wider than fMost; false when letters had to be cut.
bool WrapName(const char* szName, float fCap, float fMost, char (&aszLines)[2][kNameBytes]) {
    char szAll[kNameBytes];
    snprintf(szAll, sizeof(szAll), "%s", szName);
    aszLines[0][0] = aszLines[1][0] = 0;
    if (TextWidth(szAll, fCap) <= fMost) {
        memcpy(aszLines[0], szAll, sizeof(szAll));
        return true;
    }
    // As many whole words as fit the first line.
    int nBreak = 0;
    for (int i = 1; szAll[i]; i++) {
        if (szAll[i] == ' ') {
            char szTry[kNameBytes];
            memcpy(szTry, szAll, (size_t)i);
            szTry[i] = 0;
            if (TextWidth(szTry, fCap) <= fMost) {
                nBreak = i;
            }
        }
    }
    bool bWhole = nBreak > 0;
    if (bWhole) {
        memcpy(aszLines[0], szAll, (size_t)nBreak);
        aszLines[0][nBreak] = 0;
    } else {
        const char* szSpace = strchr(szAll, ' ');
        nBreak = szSpace ? (int)(szSpace - szAll) : (int)strlen(szAll);
        CutName(szAll, nBreak, fCap, fMost, aszLines[0]);
    }
    const char* szRest = szAll + nBreak;
    while (*szRest == ' ') {
        szRest++;
    }
    if (TextWidth(szRest, fCap) <= fMost) {
        snprintf(aszLines[1], kNameBytes, "%s", szRest);
        return bWhole;
    }
    CutName(szRest, (int)strlen(szRest), fCap, fMost, aszLines[1]);
    return false;
}

// A rounded box with the slot's number and its skill's name; the armed one is lit, with a wide bright rim.
void Slot(const Pad::TouchControl& tControl, const char* szName, const Look& tLook, float fOpacity) {
    const float fX = tControl.fX, fY = tControl.fY;
    const float fWidth = 2.0f * tControl.fHalfWidth, fHeight = 2.0f * tControl.fHalfHeight;
    const float fCorner = fHeight * 0.18f;
    const float fInWidth = fWidth - 2.0f * tLook.fEdge, fInHeight = fHeight - 2.0f * tLook.fEdge;
    constexpr float kArmedRim = 2.6f;  // times a resting rim
    const float fRim = tLook.bPressed ? tLook.fRim * kArmedRim : tLook.fRim;
    // Names are read over the scenery, so the face is denser than a button's.
    Box(fX, fY, fInWidth, fInHeight, fCorner - tLook.fEdge,
        Fade(tLook.bPressed ? kPressedFill : kDark, SDL_min(1.0f, fOpacity * (tLook.bPressed ? 1.6f : 1.3f))));
    BoxLine(fX, fY, fWidth, fHeight, fCorner, fRim + 2.0f * tLook.fEdge, Fade(kInk, tLook.fInkAlpha));
    BoxLine(fX, fY, fInWidth, fInHeight, fCorner - tLook.fEdge, fRim,
            Fade(tLook.bPressed ? kBright : kGold, tLook.fRimAlpha));

    const SDL_FColor tInk = Fade(kBone, tLook.fText);
    if (!szName || !*szName) {
        CentredText(tControl.szLabel, fX, fY, fHeight * 0.27f, fWidth * 0.8f, tInk);
        return;
    }
    // The number stands above the name in a tall box and left of it in a flat one.
    const bool bStacked = fWidth < 1.8f * fHeight;
    const float fCap = SDL_min(fHeight * (bStacked ? 0.19f : 0.24f), fWidth * 0.125f);
    const float fLeft = fX - tControl.fHalfWidth, fPad = SDL_min(fHeight, fWidth) * 0.07f + tLook.fRim;
    float fMiddle = fX, fMost = fWidth - 2.0f * fPad, fNameY = fY + fHeight * 0.14f, fStep = fHeight * 0.135f;
    const SDL_FColor tNumber = tLook.bPressed ? tInk : Fade(kGold, tLook.fText);  // gold is lost on the armed face
    if (bStacked) {
        CentredText(tControl.szLabel, fX, fY - fHeight * 0.28f, fCap * 0.9f, fMost, tNumber);
    } else {
        // Inside the armed rim (a box's line lies inward) and a letter's stroke, armed or not, so that nothing moves as a slot is armed.
        const TextStyle tStyle = StyleFor(fCap);
        const float fFrame = kArmedRim * tLook.fRim + 2.0f * tLook.fEdge + tStyle.fHalf + tStyle.fOutline;
        const float fDigits = TextWidth("12", fCap);
        const float fColumn = fFrame + fDigits + fPad;
        CentredText(tControl.szLabel, fLeft + fFrame + 0.5f * fDigits, fY, fCap, fDigits, tNumber);
        fMost = fWidth - fColumn - fPad;
        fMiddle = fLeft + fColumn + fMost * 0.5f;
        fNameY = fY;
        fStep = fHeight * 0.18f;
    }
    char aszLines[2][kNameBytes];
    float fNameCap = fCap;
    for (int nTry = 0; !WrapName(szName, fNameCap, fMost, aszLines) && nTry < 2; nTry++) {
        fNameCap *= 0.85f;  // a little smaller before any letter goes
    }
    if (aszLines[1][0]) {
        CentredText(aszLines[0], fMiddle, fNameY - fStep, fNameCap, fMost, tInk);
        CentredText(aszLines[1], fMiddle, fNameY + fStep, fNameCap, fMost, tInk);
    } else {
        CentredText(aszLines[0], fMiddle, fNameY, fNameCap, fMost, tInk);
    }
}

void Control(const Pad::TouchControl& tControl, int nOutputHeight, float fOpacity, const char* szName) {
    const Look tLook = LookFor(nOutputHeight, fOpacity, tControl.bPressed);
    const float fX = tControl.fX, fY = tControl.fY;
    const float fR = tControl.fHalfWidth;
    switch (tControl.eShape) {
    case Pad::kTouchCircle: {
        const bool bMain = tControl.bMain;
        Face(fX, fY, fR, bMain ? tLook.fRim * 1.8f : tLook.fRim, tLook);
        if (bMain) {
            Ring(fX, fY, fR * 0.83f, SDL_max(1.0f, tLook.fRim * 0.6f), Fade(kGold, tLook.fRimAlpha * 0.65f));
        }
        if (!DrawCommandIcon(tControl, fR, tLook)) {
            CentredText(tControl.szLabel, fX, fY, fR * (bMain ? 0.42f : 0.5f), fR * 1.55f, Fade(kBone, tLook.fText));
        }
        break;
    }
    case Pad::kTouchBar: {
        float fWidth = 2.0f * tControl.fHalfWidth, fHeight = 2.0f * tControl.fHalfHeight;
        float fCorner = fHeight * 0.32f;
        float fInWidth = fWidth - 2.0f * tLook.fEdge, fInHeight = fHeight - 2.0f * tLook.fEdge;
        Box(fX, fY, fInWidth, fInHeight, fCorner - tLook.fEdge,
            Fade(tLook.bPressed ? kPressedFill : kDark, tLook.fFill));
        BoxLine(fX, fY, fWidth, fHeight, fCorner, tLook.fRim + 2.0f * tLook.fEdge, Fade(kInk, tLook.fInkAlpha));
        BoxLine(fX, fY, fInWidth, fInHeight, fCorner - tLook.fEdge, tLook.fRim,
                Fade(tLook.bPressed ? kBright : kGold, tLook.fRimAlpha));
        if (!DrawCommandIcon(tControl, SDL_min(tControl.fHalfWidth, tControl.fHalfHeight), tLook)) {
            // A square bar's words are as large as a circle's of its size.
            const bool bAll = tControl.eCommand == Pad::kCmdItemLabels && Pad::AreAllLabelsShown();
            CentredText(tControl.szLabel, fX, fY, SDL_min(tControl.fHalfHeight * 0.72f, tControl.fHalfWidth * 0.5f),
                        fWidth * 0.82f, Fade(bAll ? kBright : kBone, tLook.fText));
        }
        break;
    }
    case Pad::kTouchStick: {
        Disc(fX, fY, fR - tLook.fEdge, Fade(kDark, tLook.fFill * 0.6f));
        Ring(fX, fY, fR, tLook.fRim + 2.0f * tLook.fEdge, Fade(kInk, tLook.fInkAlpha));
        Ring(fX, fY, fR - tLook.fEdge, tLook.fRim, Fade(kGold, tLook.fRimAlpha));
        Ring(fX, fY, fR * 0.56f, SDL_max(1.0f, tLook.fRim * 0.5f), Fade(kGold, tLook.fRimAlpha * 0.3f));
        float fKnob = fR * 0.42f;
        float fKx = fX + tControl.fKnobX * fR, fKy = fY + tControl.fKnobY * fR;
        Disc(fKx, fKy, fKnob, Fade(kInk, tLook.fInkAlpha));
        Disc(fKx, fKy, fKnob - tLook.fEdge, Fade(kKnobFill, fOpacity * 1.45f));
        Shade(fKx, fKy, fKnob - tLook.fEdge, Fade(kBone, fOpacity * 0.75f));
        Ring(fKx, fKy, fKnob - tLook.fEdge, tLook.fRim, Fade(kGold, tLook.fText));
        break;
    }
    case Pad::kTouchGear:
        Face(fX, fY, fR, tLook.fRim, tLook);
        Emblem(kIconGear, fX, fY, fR * 0.62f, 0.0f, tLook.fEdge, Fade(kBone, tLook.fText));
        break;
    case Pad::kTouchSlot:
        Slot(tControl, szName, tLook, fOpacity);
        break;
    }
}

// Names for the forced view's slots: short, long, one word too long for a line, accented, outside Latin, and an empty slot.
constexpr const char* kSampleSkills[Pad::kTouchSlots] = {
    "Attack",    "Blessed Hammer",  "Lightning Sentry", "Raise Skeletal Mage", "",
    "Teleport",  "Frozen Orb",      "Eisr\xC3\xBCstung", "Blitzschlagfallenmeister",
    "\xE6\x8A\x80\xE8\x83\xBD", "Fire Claws",       "Scroll of Town Portal",
};

// The forced touch views have no real fingers: a TouchLogic of their own, fed two in the game view.
int ForcedControls(Pad::OverlayView eView, Pad::TouchControl* pControls, int nMax) {
    static Pad::TouchLogic* s_pLogic;
    static Pad::OverlayView s_eFed;
    static int s_nFedWidth, s_nFedHeight;
    Pad::TouchLayout tLayout;
    if (!Pad::GetTouchLayout(&tLayout)) {
        return 0;
    }
#ifndef __ANDROID__
    tLayout.fPixelsPerMm = (float)tLayout.nWindowHeight / 71.0f;  // a phone 71 mm high; no real screen here
#endif
    const bool bFresh = !s_pLogic || s_eFed != eView || s_nFedWidth != tLayout.nWindowWidth ||
                        s_nFedHeight != tLayout.nWindowHeight;
    if (!s_pLogic) {
        s_pLogic = Pad::CreateTouchLogic();
    }
    if (bFresh) {
        Pad::ResetTouchLogic(s_pLogic);
        s_eFed = eView;
        s_nFedWidth = tLayout.nWindowWidth;
        s_nFedHeight = tLayout.nWindowHeight;
    }
    const Pad::Context eContext = eView == Pad::kOverlayTouchGame ? Pad::kContextGame : Pad::kContextMenu;
    tLayout.bGear = true;  // the views show all a menu and the game can have
    tLayout.bSlots = true;
    tLayout.bNewStats = true;
    tLayout.bNewSkills = true;
    int nGameWidth = 0;
    Pad::GetGameSize(&nGameWidth, &tLayout.nGameHeight);
    const uint64_t nNow = Pad::NowMs();
    Pad::Intent tIntent;
    Pad::TouchPointer tPointer;
    Pad::SetTouchLayout(s_pLogic, tLayout);
    if (bFresh) {
        Pad::ArmTouchSlot(s_pLogic, 1);
    }
    Pad::StepTouchLogic(s_pLogic, eContext, nNow, &tIntent, &tPointer);
    if (bFresh && eContext == Pad::kContextGame) {
        const Pad::PadRect& rc = tLayout.rcSafe;
        float fX = (float)rc.nLeft + 0.14f * (float)(rc.nRight - rc.nLeft);
        float fY = (float)rc.nTop + 0.70f * (float)(rc.nBottom - rc.nTop);
        Pad::FeedFinger(s_pLogic, {1, Pad::kFingerDown, fX, fY, nNow});
        Pad::FeedFinger(s_pLogic, {1, Pad::kFingerMove, fX + 3.5f * tLayout.fPixelsPerMm,
                                   fY - 4.0f * tLayout.fPixelsPerMm, nNow});
        int n = Pad::ListTouchControls(s_pLogic, pControls, nMax);
        for (int i = 0; i < n; i++) {
            if (pControls[i].eCommand >= Pad::kCmdSkill2 && pControls[i].eCommand <= Pad::kCmdSkill16) {
                Pad::FeedFinger(s_pLogic, {2, Pad::kFingerDown, pControls[i].fX, pControls[i].fY, nNow});
                break;
            }
        }
        Pad::StepTouchLogic(s_pLogic, eContext, nNow, &tIntent, &tPointer);
    }
    return Pad::ListTouchControls(s_pLogic, pControls, nMax);
}

// ---- the Controls screen's page ----

void Stroke(float fX, float fY, float fToX, float fToY, float fWidth, SDL_FColor tColor) {
    const float fHalf = 0.5f * fWidth;
    const int nWidth = Quarters(fabsf(fToX - fX)), nHeight = Quarters(fabsf(fToY - fY));
    const uint64_t nKey = SpriteKey(kSpriteLine, nWidth, nHeight, Round(fHalf * 16.0f), 0);
    Sprite* pSlot = nullptr;
    const Sprite* pSprite = FindSprite(nKey, &pSlot);
    if (!pSprite) {
        const float fW = (float)nWidth / 4.0f, fH = (float)nHeight / 4.0f;
        const int nAcross = (int)ceilf(fW + 2.0f * fHalf) + 2, nDown = (int)ceilf(fH + 2.0f * fHalf) + 2;
        if (nAcross > kMaxSprite || nDown > kMaxSprite) {
            const float fMidX = 0.5f * (fX + fToX), fMidY = 0.5f * (fY + fToY);
            Stroke(fX, fY, fMidX, fMidY, fWidth, tColor);
            Stroke(fMidX, fMidY, fToX, fToY, fWidth, tColor);
            return;
        }
        s_tPath.Clear();
        s_tPath.Begin();
        s_tPath.Add(0.5f * ((float)nAcross - fW), 0.5f * ((float)nDown - fH));
        s_tPath.Add(0.5f * ((float)nAcross + fW), 0.5f * ((float)nDown + fH));
        RasterPath(nAcross, nDown, fHalf);
        pSprite = AddSprite(nKey, nAcross, nDown);
    }
    if (pSprite) {
        Quad(*pSprite, Round(0.5f * (fX + fToX - (float)pSprite->nWidth)), Round(0.5f * (fY + fToY - (float)pSprite->nHeight)), tColor,
             (fToX - fX) * (fToY - fY) < 0.0f);
    }
}

// The outline's left half, a unit being its whole width of 604: cubic curves, from the top's middle round to the bottom's.
constexpr SDL_FPoint kBodyStart = {302, 12};
constexpr SDL_FPoint kBodyCurves[][3] = {
    {{280, 12}, {260, 12}, {238, 12}}, {{202, -2}, {122, 0}, {82, 30}},       {{30, 76}, {-6, 212}, {0, 280}},
    {{4, 332}, {56, 340}, {92, 302}},  {{124, 268}, {152, 244}, {186, 242}}, {{225, 242}, {264, 242}, {302, 242}},
};
constexpr float kBodyWidth = 604.0f;
constexpr float kBodyHeight = 330.0f;

const Sprite* BodySprite(float fWidth, bool bLine) {
    const uint64_t nKey = SpriteKey(kSpriteBody, Quarters(fWidth), bLine, 0, 0);
    Sprite* pSlot = nullptr;
    if (const Sprite* pFound = FindSprite(nKey, &pSlot)) {
        return pFound;
    }
    const float fUnit = fWidth / kBodyWidth, fHalf = bLine ? SDL_max(0.75f, 2.0f * fUnit) : 0.0f;
    const int nPad = (int)ceilf(fHalf) + 2;
    const int nWidth = (int)ceilf(0.5f * fWidth) + nPad, nHeight = (int)ceilf(kBodyHeight * fUnit) + 2 * nPad;
    if (nWidth > kMaxSprite || nHeight > kMaxSprite) {
        return nullptr;
    }
    constexpr int kSteps = 24;
    SDL_FPoint aPoints[SDL_arraysize(kBodyCurves) * kSteps + 1];
    int nPoints = 0;
    const auto Put = [&](float fX, float fY) { aPoints[nPoints++] = {(float)nWidth - 0.5f * fWidth + fX * fUnit, (float)nPad + (fY + 1.0f) * fUnit}; };
    SDL_FPoint tFrom = kBodyStart;
    Put(tFrom.x, tFrom.y);
    for (const SDL_FPoint (&aCurve)[3] : kBodyCurves) {
        for (int i = 1; i <= kSteps; i++) {
            const float t = (float)i / kSteps, k = 1.0f - t;
            const float a = k * k * k, b = 3.0f * k * k * t, c = 3.0f * k * t * t, d = t * t * t;
            Put(a * tFrom.x + b * aCurve[0].x + c * aCurve[1].x + d * aCurve[2].x, a * tFrom.y + b * aCurve[0].y + c * aCurve[1].y + d * aCurve[2].y);
        }
        tFrom = aCurve[2];
    }
    // The distance is taken only near the line: the sprite is too large to ask every segment for every pixel.
    static float s_afNear[kMaxSprite * kMaxSprite];
    constexpr float kFar = 1e9f;
    for (int i = 0; i < nWidth * nHeight; i++) {
        s_afNear[i] = kFar;
    }
    for (int i = 1; i < nPoints; i++) {
        const SDL_FPoint tA = aPoints[i - 1], tB = aPoints[i];
        const int nLeft = SDL_max(0, (int)(SDL_min(tA.x, tB.x) - fHalf) - 2), nRight = SDL_min(nWidth - 1, (int)(SDL_max(tA.x, tB.x) + fHalf) + 2);
        const int nTop = SDL_max(0, (int)(SDL_min(tA.y, tB.y) - fHalf) - 2), nBottom = SDL_min(nHeight - 1, (int)(SDL_max(tA.y, tB.y) + fHalf) + 2);
        for (int nY = nTop; nY <= nBottom; nY++) {
            for (int nX = nLeft; nX <= nRight; nX++) {
                float& fNear = s_afNear[nY * nWidth + nX];
                fNear = SDL_min(fNear, SegmentDistance((float)nX + 0.5f, (float)nY + 0.5f, tA, tB));
            }
        }
    }
    for (int nY = 0; nY < nHeight; nY++) {
        const float fY = (float)nY + 0.5f;
        float afCross[SDL_arraysize(aPoints)];
        int nCross = 0;
        for (int i = 1; i < nPoints; i++) {
            const SDL_FPoint tA = aPoints[i - 1], tB = aPoints[i];
            if ((tA.y > fY) != (tB.y > fY)) {
                afCross[nCross++] = tA.x + (fY - tA.y) * (tB.x - tA.x) / (tB.y - tA.y);
            }
        }
        for (int nX = 0; nX < nWidth; nX++) {
            const float fNear = s_afNear[nY * nWidth + nX];
            // Counted to the left: the right side is open, where the other half goes on.
            int nLeftOf = 0;
            for (int i = 0; i < nCross; i++) {
                nLeftOf += afCross[i] < (float)nX + 0.5f;
            }
            const bool bInside = (nLeftOf & 1) != 0;
            PutPixel(nY * nWidth + nX, Coverage(bLine ? fNear - fHalf : bInside ? -fNear : fNear));
        }
    }
    return AddSprite(nKey, nWidth, nHeight);
}

void Body(float fX, float fY, float fWidth) {
    for (int i = 0; i < 2; i++) {
        if (const Sprite* pSprite = BodySprite(fWidth, i == 1)) {
            const int nX = Round(fX), nY = Round(fY - 0.5f * (float)pSprite->nHeight);
            const SDL_FColor tColor = i ? kGold : kBodyFill;
            Quad(*pSprite, nX - pSprite->nWidth, nY, tColor);
            Quad(*pSprite, nX, nY, tColor, true);
        }
    }
}

// A box with a gold rim, as the drawing's keys have it.
void RimmedBox(float fX, float fY, float fWidth, float fHeight, float fCorner, float fLine, SDL_FColor tFill, SDL_FColor tRim) {
    Box(fX, fY, fWidth, fHeight, fCorner, tFill);
    BoxLine(fX, fY, fWidth, fHeight, fCorner, fLine, tRim);
}

void Item(const Pad::PageItem& tItem, float fUnit) {
    static constexpr SDL_FColor kInks[] = {kBone, kSoft, kGold, kBright};
    const float fX = tItem.fX, fY = tItem.fY, fLine = SDL_max(1.25f, 3.0f * fUnit);
    switch (tItem.eShape) {
    case Pad::kPageText:
        Text(tItem.szText, fX, fY, tItem.fHeight, kInks[tItem.eInk]);
        break;
    case Pad::kPageLine:
        Stroke(fX, fY, tItem.fToX, tItem.fToY, tItem.fHeight, Fade(kGold, 0.75f));
        break;
    case Pad::kPageBox:
        Box(fX, fY, tItem.fWidth, tItem.fHeight, 12.0f * fUnit, kPageBoxFill);
        break;
    case Pad::kPageFrame:
        RimmedBox(fX, fY, tItem.fWidth, tItem.fHeight, 13.0f * fUnit, fLine, kDark, kGold);
        break;
    case Pad::kPageRim:
        BoxLine(fX, fY, tItem.fWidth, tItem.fHeight, 10.0f * fUnit, fLine, kPageRim);
        break;
    case Pad::kPageBody:
        Body(fX, fY, tItem.fWidth);
        break;
    case Pad::kPageStick: {
        const float fR = 0.5f * tItem.fHeight;
        Disc(fX, fY, fR, kDark);
        Ring(fX, fY, fR, fLine, kGold);
        Disc(fX, fY, fR * 0.6f, kKnobFill);
        Ring(fX, fY, fR * 0.6f, SDL_max(1.0f, 2.0f * fUnit), kGold);
        break;
    }
    case Pad::kPageCross:
        DrawIcon(kIconPlus, fX, fY, 0.5f * tItem.fHeight, 0.0f, kDark);
        DrawIcon(kIconPlusLine, fX, fY, 0.5f * tItem.fHeight, 0.5f * fLine, kGold);
        break;
    case Pad::kPageButton: {
        Pad::ButtonLabel tLabel;
        Pad::GetButtonLabel(tItem.eButton, &tLabel);
        if (tItem.fWidth > 0.0f && tLabel.eShape == Pad::kLabelBar) {
            RimmedBox(fX, fY, tItem.fWidth, tItem.fHeight, tItem.fHeight * 0.32f, fLine, kDark, kGold);
            CentredText(tLabel.szText, fX, fY, tItem.fHeight * 0.42f, tItem.fWidth * 0.8f, kBone);
        } else {
            ButtonFace(tItem.eButton, fX, fY, tItem.fHeight);
        }
        break;
    }
    case Pad::kPageDashes: {
        constexpr int kDashes = 26;
        const float fR = 0.5f * tItem.fHeight;
        for (int i = 0; i < kDashes; i++) {
            const float fFrom = 2.0f * SDL_PI_F * (float)i / kDashes, fTo = fFrom + SDL_PI_F / kDashes;
            Stroke(fX + fR * cosf(fFrom), fY + fR * sinf(fFrom), fX + fR * cosf(fTo), fY + fR * sinf(fTo), fLine, kGold);
        }
        const float fKx = fX + 0.23f * fR, fKy = fY - 0.18f * fR;
        Disc(fKx, fKy, 0.44f * fR, kKnobFill);
        Ring(fKx, fKy, 0.44f * fR, fLine, kGold);
        break;
    }
    case Pad::kPageTap: {
        const float fR = 0.5f * tItem.fHeight;
        Disc(fX, fY, fR * 0.46f, kBright);
        Ring(fX, fY, fR, fLine, Fade(kBright, 0.7f));
        break;
    }
    }
}

}  // namespace

float OverlayTextWidth(const char* szText, float fHeight) {
    return TextWidth(szText, fHeight);
}

void DrawControlsPage(SDL_Renderer* pRenderer, const Pad::ControlsPage& tPage, const Pad::TouchControl* pControls, int nControls, bool bDimmed) {
    int nWidth = 0, nHeight = 0;
    if (!SDL_GetCurrentRenderOutputSize(pRenderer, &nWidth, &nHeight) || !UseRenderer(pRenderer)) {
        return;
    }
    const SDL_FColor tFill = bDimmed ? Fade(kInk, 0.62f) : kPageFill;
    const float fRight = (float)nWidth, fBottom = (float)nHeight;
    const SDL_Vertex aCorners[4] = {{{0, 0}, tFill, {}}, {{fRight, 0}, tFill, {}}, {{fRight, fBottom}, tFill, {}}, {{0, fBottom}, tFill, {}}};
    constexpr int kFan[6] = {0, 1, 2, 0, 2, 3};
    SDL_BlendMode eBlend = SDL_BLENDMODE_NONE;
    SDL_GetRenderDrawBlendMode(pRenderer, &eBlend);
    SDL_SetRenderDrawBlendMode(pRenderer, SDL_BLENDMODE_BLEND);
    SDL_RenderGeometry(pRenderer, nullptr, aCorners, 4, kFan, 6);
    SDL_SetRenderDrawBlendMode(pRenderer, eBlend);
    for (int i = 0; i < nControls; i++) {
        Control(pControls[i], nHeight, 1.0f, nullptr);  // at full strength: nothing of the dimmed game shows through
    }
    for (int i = 0; i < tPage.nItems; i++) {
        Item(tPage.aItems[i], tPage.fUnit);
    }
    Flush();
}

void DrawButtonLabel(SDL_Renderer* pRenderer, const Pad::ButtonLabel& tLabel, float fX, float fY, float fHeight) {
    if (fHeight > 0.0f && UseRenderer(pRenderer)) {
        Label(tLabel, fX, fY, fHeight);
        Flush();
    }
}

float DrawOverlayText(SDL_Renderer* pRenderer, const char* szText, float fX, float fY, float fHeight, SDL_FColor tColor) {
    float fWidth = TextWidth(szText, fHeight);
    if (fWidth > 0.0f && tColor.a > 0.0f && UseRenderer(pRenderer)) {
        Text(szText, fX, fY, fHeight, tColor);
        Flush();
    }
    return fWidth;
}

namespace Pad {

static OverlayView s_eForced = kOverlayAuto;
static Hint s_aHints[kMaxHints];
static int s_nHints;
static bool s_bHintBox;

void SetHints(const Hint* pHints, int nHints, bool bBox) {
    s_bHintBox = bBox;
    s_nHints = pHints ? SDL_clamp(nHints, 0, kMaxHints) : 0;
    if (s_nHints > 0) {
        memcpy(s_aHints, pHints, (size_t)s_nHints * sizeof(Hint));
    }
}

// The picture's rectangle in window pixels and the game's size; false without a main window.
static bool Picture(SDL_Rect* pView, int* pnWidth, int* pnHeight) {
    HWND hWnd = MainWindow();
    Wnd* pWnd = hWnd ? WndFromHandle(hWnd) : nullptr;
    if (!pWnd || pWnd->nClientWidth <= 0 || pWnd->nClientHeight <= 0 ||
        !Win32Posix_GetViewport(hWnd, &pView->x, &pView->y, &pView->w, &pView->h) || pView->w <= 0 || pView->h <= 0) {
        return false;
    }
    *pnWidth = pWnd->nClientWidth;
    *pnHeight = pWnd->nClientHeight;
    return true;
}

bool GetPictureSize(int* pnWidth, int* pnHeight) {
    SDL_Rect tView;
    return Picture(&tView, pnWidth, pnHeight);
}

bool GameToWindow(float fX, float fY, float* pfX, float* pfY) {
    SDL_Rect tView;
    int nWidth, nHeight;
    if (!Picture(&tView, &nWidth, &nHeight)) {
        return false;
    }
    *pfX = (float)tView.x + fX * (float)tView.w / (float)nWidth;
    *pfY = (float)tView.y + fY * (float)tView.h / (float)nHeight;
    return true;
}

bool WindowToGame(float fX, float fY, float* pfX, float* pfY) {
    SDL_Rect tView;
    int nWidth, nHeight;
    if (!Picture(&tView, &nWidth, &nHeight)) {
        return false;
    }
    *pfX = (fX - (float)tView.x) * (float)nWidth / (float)tView.w;
    *pfY = (fY - (float)tView.y) * (float)nHeight / (float)tView.h;
    return fX >= (float)tView.x && fY >= (float)tView.y && fX < (float)(tView.x + tView.w) &&
           fY < (float)(tView.y + tView.h);
}

void ForceOverlay(OverlayView eView) {
    s_eForced = eView;
}

static OverlayView EnvironmentView() {
    const char* sz = getenv("D2_PAD_OVERLAY");
    if (!sz || !*sz) {
        return kOverlayAuto;
    }
    static constexpr const char* kNames[] = {"touchgame", "touchmenu", "hints", "remap", "controlspad", "controlstouch"};
    static constexpr OverlayView kViews[] = {kOverlayTouchGame, kOverlayTouchMenu,   kOverlayHints,
                                             kOverlayRemap,     kOverlayControlsPad, kOverlayControlsTouch};
    for (int i = 0; i < (int)SDL_arraysize(kViews); i++) {
        if (!strcmp(sz, kNames[i])) {
            return kViews[i];
        }
    }
    fprintf(stderr, "Win32Posix: D2_PAD_OVERLAY: no view \"%s\"\n", sz);
    return kOverlayAuto;
}

OverlayView ForcedOverlay() {
    static const OverlayView s_eEnvironment = EnvironmentView();
    return s_eForced != kOverlayAuto ? s_eForced : s_eEnvironment;
}

// ---- hints ----

// The first binding of a command, in its own context.
static Binding FirstBinding(const Settings& tSettings, Command eCommand) {
    for (const Binding& tBinding : tSettings.aaBindings[eCommand]) {
        if (tBinding.eButton != kPadNone) {
            return tBinding;
        }
    }
    return {};
}

// A label centred on fX, the layer's button before it, the text after it. ePictured: View or Menu, drawn as on the pad.
static void HintAt(const ButtonLabel& tLabel, const ButtonLabel* pLayer, const char* szText, float fX, float fY,
                   float fHeight, PadButton ePictured = kPadNone, PadButton eLayerPictured = kPadNone) {
    float fHalf = (IsPictured(ePictured) ? fHeight : LabelWidth(tLabel, fHeight)) / 2.0f;
    if (pLayer) {
        float fLayerWidth = IsPictured(eLayerPictured) ? fHeight : LabelWidth(*pLayer, fHeight);
        float fLayerX = fX - fHalf - fHeight * 0.1f - fLayerWidth / 2.0f;
        if (IsPictured(eLayerPictured)) {
            ButtonFace(eLayerPictured, fLayerX, fY, fHeight);
        } else {
            Label(*pLayer, fLayerX, fY, fHeight);
        }
    }
    if (IsPictured(ePictured)) {
        ButtonFace(ePictured, fX, fY, fHeight);
    } else {
        Label(tLabel, fX, fY, fHeight);
    }
    Text(szText, fX + fHalf + fHeight * 0.24f, fY, fHeight * 0.52f, kBone);
}

// Every label shape in the middle of the picture: the forced view with no hints set.
static void SampleHints(const SDL_Rect& tView, float fHeight) {
    struct Sample {
        ButtonLabel tLayer;
        ButtonLabel tLabel;
        const char* szText;
    };
    static constexpr Sample kSamples[] = {
        {{}, {kLabelCircle, kDirNone, "A"}, "Attack"},
        {{kLabelBar, kDirNone, "LT"}, {kLabelCircle, kDirNone, "X"}, "Nova"},
        {{}, {kLabelBar, kDirNone, "View"}, "Map"},
        {{}, {kLabelCross, kDirUp, ""}, "Belt 2"},
        {{}, {kLabelCross, kDirLeft, ""}, "Belt 1"},
        {{}, {kLabelStick, kDirNone, "R3"}, "Swap"},
        {{}, {kLabelStick, kDirRight, "R"}, "Aim"},
        {{}, {kLabelPsCross, kDirNone, ""}, "Select"},
        {{}, {kLabelPsCircle, kDirNone, ""}, "Back"},
        {{}, {kLabelPsSquare, kDirNone, ""}, "Use"},
        {{}, {kLabelPsTriangle, kDirNone, ""}, "Quests"},
    };
    const float fGap = fHeight * 0.9f;
    float fRight = (float)(tView.x + tView.w) - fGap;
    float fX = (float)tView.x + fGap, fY = (float)tView.y + (float)tView.h * 0.45f;
    for (const Sample& tSample : kSamples) {
        float fBefore = tSample.tLayer.eShape == kLabelNone ? 0.0f
                                                            : LabelWidth(tSample.tLayer, fHeight) + fHeight * 0.1f;
        float fLabel = LabelWidth(tSample.tLabel, fHeight);
        float fAll = fBefore + fLabel + fHeight * 0.24f + TextWidth(tSample.szText, fHeight * 0.52f);
        if (fX + fAll > fRight) {
            fX = (float)tView.x + fGap;
            fY += fHeight * 1.7f;
        }
        HintAt(tSample.tLabel, fBefore > 0.0f ? &tSample.tLayer : nullptr, tSample.szText, fX + fBefore + fLabel / 2.0f,
               fY, fHeight);
        fX += fAll + fGap;
    }
}

static void DrawHints(SDL_Renderer* pRenderer, bool bForced) {
    SDL_Rect tView;
    int nWidth, nHeight;
    if ((!bForced && (s_nHints == 0 || !GetSettings().bHints)) || !Picture(&tView, &nWidth, &nHeight) || !UseRenderer(pRenderer)) {
        return;
    }
    const float fHeight = 22.0f * (float)tView.w / (float)nWidth;
    if (s_nHints == 0) {
        SampleHints(tView, fHeight);
    }
    const Settings& tSettings = GetSettings();
    if (s_nHints > 0 && s_bHintBox) {
        const Hint& tLast = s_aHints[s_nHints - 1];
        float fLeft, fRight, fY;
        if (GameToWindow((float)s_aHints[0].nX, (float)s_aHints[0].nY, &fLeft, &fY) && GameToWindow((float)tLast.nX, (float)tLast.nY, &fRight, &fY)) {
            fLeft -= fHeight * (s_aHints[0].eBefore < kCommandCount ? 2.55f : 0.95f);
            fRight += fHeight * 1.2f + TextWidth(tLast.szText, fHeight * 0.52f);
            Box(0.5f * (fLeft + fRight), fY, fRight - fLeft, fHeight * 1.5f, fHeight * 0.4f, Fade(kInk, 0.55f));
        }
    }
    for (int i = 0; i < s_nHints; i++) {
        const Hint& tHint = s_aHints[i];
        Binding tBinding = tHint.eCommand < kCommandCount ? FirstBinding(tSettings, tHint.eCommand) : Binding{};
        float fX, fY;
        if (tBinding.eButton == kPadNone || !GameToWindow((float)tHint.nX, (float)tHint.nY, &fX, &fY)) {
            continue;
        }
        ButtonLabel tLabel, tLayer = {};
        PadButton eLayerButton = kPadNone;
        GetButtonLabel(tBinding.eButton, &tLabel);
        if (tHint.eBefore < kCommandCount) {
            Binding tBefore = FirstBinding(tSettings, tHint.eBefore);
            if (tBefore.eButton == kPadNone) {
                continue;
            }
            eLayerButton = tBefore.eButton;
            GetButtonLabel(eLayerButton, &tLayer);
        } else if (tBinding.eLayer != kLayerBase) {
            Command eHolds = tBinding.eLayer == kLayerSecond ? kCmdSecondBar : kCmdItemLabels;
            Binding tHeld = FirstBinding(tSettings, eHolds);
            if (tHeld.eButton != kPadNone) {
                eLayerButton = tHeld.eButton;
                GetButtonLabel(eLayerButton, &tLayer);
            }
        }
        HintAt(tLabel, tLayer.eShape != kLabelNone ? &tLayer : nullptr, tHint.szText, fX, fY, fHeight, tBinding.eButton, eLayerButton);
    }
    Flush();
}

void DrawOverlay() {
    const OverlayView eView = ForcedOverlay();
    HWND hWnd = MainWindow();
    SDL_Window* pWindow = hWnd ? Win32Posix_GetSdlWindow(hWnd) : nullptr;
    SDL_Renderer* pRenderer = pWindow ? SDL_GetRenderer(pWindow) : nullptr;
    if (!pRenderer) {
        return;
    }
    NoteFrameDrawn();  // every path from here on ends with the game's picture on the screen
    if (IsRemapScreenOpen() || eView == kOverlayRemap) {
        DrawRemapScreen(pRenderer);
        return;
    }
    if (IsControlsScreenOpen() || eView == kOverlayControlsPad || eView == kOverlayControlsTouch) {
        DrawControlsScreen(pRenderer);
        return;
    }
    if (eView == kOverlayHints || (eView == kOverlayAuto && ActiveDevice() == kDevicePad)) {
        DrawHints(pRenderer, eView == kOverlayHints);
        return;
    }
    TouchControl aControls[kMaxTouchControls];
    int nControls = eView == kOverlayAuto ? GetTouchControls(aControls, kMaxTouchControls)
                                          : ForcedControls(eView, aControls, kMaxTouchControls);
    int nOutputWidth = 0, nOutputHeight = 0;
    if (nControls <= 0 || !SDL_GetCurrentRenderOutputSize(pRenderer, &nOutputWidth, &nOutputHeight) ||
        !UseRenderer(pRenderer)) {
        return;
    }
    const float fOpacity = GetSettings().fTouchOpacity;
    for (int i = 0; i < nControls; i++) {
        const char* szName = nullptr;
        if (aControls[i].eShape == kTouchSlot) {
            const int nSlot = aControls[i].eCommand - kCmdSkill1;
            szName = eView == kOverlayAuto ? TouchSlotName(nSlot) : kSampleSkills[nSlot];
        }
        Control(aControls[i], nOutputHeight, fOpacity, szName);
    }
    Flush();
}

}  // namespace Pad

}  // namespace Win32Posix

#endif  // !defined(_WIN32) && D2_BACKEND_POSIX
