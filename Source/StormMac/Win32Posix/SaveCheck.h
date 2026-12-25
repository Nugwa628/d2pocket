#pragma once
// Win32Posix: whether a whole .d2s is safe for the 1.14d loader. "Well-formed", not "honestly earned".

#include <cstddef>
#include <cstdint>
#include <string>

#include "Source/StormMac/Win32Posix/ItemCheck.h"

namespace Win32Posix::Check {

struct SaveFacts {
    std::string sName;
    uint32_t nClass, nLevel, nStatus;
    uint32_t nMade;   // when the character was made
    uint32_t nSeed;
    bool bNeverPlayed;
};

// GoesIn: joins or hosts. ComesBack: what the game's server wrote; there a hardcore character may be dead.
enum class Way { GoesIn, ComesBack };

bool CheckSave(const uint8_t* pBytes, size_t nBytes, const ItemTables& tables, Way eWay, SaveFacts* pFacts, Fault* pFault);

}  // namespace Win32Posix::Check
