#pragma once
// Win32Posix: whether an item's bytes are safe for the 1.14d loader. "Well-formed", not "honestly earned".

#include <cstddef>
#include <cstdint>

#include "Source/StormMac/Win32Posix/ItemTables.h"

namespace Win32Posix::Check {

// For the log and the tests, not for the player; nAt is a byte offset into what was checked.
struct Fault {
    const char* szRule;
    size_t nAt;
};

struct ItemFacts {
    size_t nBytes;    // with what sits in its sockets
    uint32_t nCode;
    int nRow;         // in TableRows::aItems
    int nMode;        // eD2ItemAnimMode
    int nPage;        // eInventoryPage; -1 when it lies on no page
    int nX, nY;
    int nWidth, nHeight;
    int nBodyLoc;     // 0 when not worn
    int nSockets;
    bool bExpansion;  // it or a thing in its sockets comes from the expansion
};

// One item at the start of pBytes; more bytes may follow it.
bool CheckItem(const uint8_t* pBytes, size_t nBytes, const ItemTables& tables, ItemFacts* pFacts, Fault* pFault);

}  // namespace Win32Posix::Check
