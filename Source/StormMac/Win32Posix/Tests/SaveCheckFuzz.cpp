// Throws broken characters at SaveCheck.h (libFuzzer); size and checksum are made right again, or nothing gets past the header.
#include "Source/StormMac/Win32Posix/Tests/SaveCheckMade.h"

#include <stdio.h>
#include <stdlib.h>
#include <strings.h>

#include <algorithm>
#include <random>

using namespace SaveCheckMade;
using namespace Win32Posix::Check;

extern "C" size_t LLVMFuzzerMutate(uint8_t* pData, size_t nSize, size_t nMaxSize);

namespace {

// From D2_SAVE_CHECK_TABLES, a folder with a game's .bin tables by lower-case names, else the made-up ones.
std::shared_ptr<const ItemTables> LoadTables() {
    std::string sWhy;
    std::shared_ptr<const ItemTables> p;
    if (const char* szFolder = getenv("D2_SAVE_CHECK_TABLES")) {
        auto Read = [szFolder](const char* szName, Bytes* pa) {
            std::string sFile = strrchr(szName, '\\') + 1;
            std::transform(sFile.begin(), sFile.end(), sFile.begin(), [](unsigned char c) { return (char)tolower(c); });
            FILE* f = fopen((std::string(szFolder) + "/" + sFile).c_str(), "rb");
            if (!f) {
                return ReadResult::Missing;
            }
            uint8_t aPart[4096];
            for (size_t n; (n = fread(aPart, 1, sizeof(aPart), f)) > 0;) {
                pa->insert(pa->end(), aPart, aPart + n);
            }
            fclose(f);
            return ReadResult::Read;
        };
        p = ItemTables::Load(Read, &sWhy);
    } else {
        const Files aFiles = MakeTables();
        p = ItemTables::Load(ReadFrom(aFiles), &sWhy);
    }
    if (!p) {
        fprintf(stderr, "no tables: %s\n", sWhy.c_str());
        exit(1);
    }
    return p;
}

const ItemTables& Tables() {
    static const std::shared_ptr<const ItemTables> p = LoadTables();
    return *p;
}

// Characters that pass go to the folder D2_SAVE_CHECK_KEEP, for d2_save_load_test.
void Keep(const Bytes& a) {
    static const char* const szFolder = getenv("D2_SAVE_CHECK_KEEP");
    if (!szFolder) {
        return;
    }
    char szName[32];
    snprintf(szName, sizeof(szName), "/%08x-%zu.d2s", Checksum(a), a.size());
    FILE* f = fopen((std::string(szFolder) + szName).c_str(), "wb");
    if (!f || fwrite(a.data(), 1, a.size(), f) != a.size() || fclose(f) != 0) {
        abort();
    }
}

bool GetBit(const Bytes& a, size_t n) { return a[n / 8] >> (n % 8) & 1; }
void SetBit(Bytes* pa, size_t n, bool b) { (*pa)[n / 8] = (uint8_t)(((*pa)[n / 8] & ~(1 << n % 8)) | (b << n % 8)); }

}  // namespace

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* pData, size_t nSize) {
    Bytes a(pData, pData + nSize);
    Repair(&a);
    std::unique_ptr<uint8_t[]> p(new uint8_t[nSize]);
    std::copy(a.begin(), a.end(), p.get());
    SaveFacts facts;
    Fault fault = {nullptr, 0};
    const bool bOk = CheckSave(p.get(), nSize, Tables(), Way::ComesBack, &facts, &fault);
    if (!std::equal(a.begin(), a.end(), p.get()) || (!bOk && (!fault.szRule || !*fault.szRule || fault.nAt > nSize))) {
        abort();
    }
    if (bOk) {
        Keep(a);
        return 0;
    }
    ItemFacts item;
    for (size_t nAt = 0x14F; nAt + 1 < nSize; nAt++) {
        if (p[nAt] == 'J' && p[nAt + 1] == 'M' && CheckItem(p.get() + nAt, nSize - nAt, Tables(), &item, &fault) && item.nBytes > nSize - nAt) {
            abort();
        }
    }
    return 0;
}

// Items are fields of bits, so half of the changes are too.
extern "C" size_t LLVMFuzzerCustomMutator(uint8_t* pData, size_t nSize, size_t nMaxSize, unsigned nSeed) {
    std::minstd_rand rng(nSeed);
    if (nSize < 0x150 || rng() % 2) {
        return LLVMFuzzerMutate(pData, nSize, nMaxSize);
    }
    Bytes a(pData, pData + nSize);
    const size_t nBits = nSize * 8;
    const size_t nAt = rng() % 8 ? 0x14F * 8 + rng() % (nBits - 0x14F * 8) : rng() % nBits;
    const size_t nWidth = std::min<size_t>(1 + rng() % 16, nBits - nAt);
    switch (rng() % 4) {
        case 0:
            SetBit(&a, nAt, !GetBit(a, nAt));
            break;
        case 1:
            for (size_t i = 0; i < nWidth; i++) {
                SetBit(&a, nAt + i, rng() % 2);
            }
            break;
        case 2:  // some bits less
            for (size_t i = nAt; i + nWidth < nBits; i++) {
                SetBit(&a, i, GetBit(a, i + nWidth));
            }
            break;
        default:  // some bits more
            for (size_t i = nBits; i-- > nAt + nWidth;) {
                SetBit(&a, i, GetBit(a, i - nWidth));
            }
    }
    std::copy(a.begin(), a.end(), pData);
    return nSize;
}
