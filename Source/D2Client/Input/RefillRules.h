// When auto-refill may pick something up: the belt, the stacks and one pickup at a time, on plain numbers. No game header here.
#pragma once

#if !defined(_WIN32) && D2_BACKEND_POSIX

#include <stdint.h>

namespace D2Client::Input {

enum PotionKind : uint8_t {
    kPotionNone,  // anything else, also a mod's own drinks
    kPotionHealing,
    kPotionMana,
    kPotionRejuvenation,
};

// nCode: an item's code as the item table has it, "hp1 " with the first letter lowest.
constexpr PotionKind PotionKindOf(uint32_t nCode) {
    const char a = static_cast<char>(nCode), b = static_cast<char>(nCode >> 8), c = static_cast<char>(nCode >> 16), d = static_cast<char>(nCode >> 24);
    if (d != ' ') {
        return kPotionNone;
    }
    if (b == 'p' && c >= '1' && c <= '5') {
        return a == 'h' ? kPotionHealing : a == 'm' ? kPotionMana : kPotionNone;
    }
    return a == 'r' && b == 'v' && (c == 's' || c == 'l') ? kPotionRejuvenation : kPotionNone;
}

constexpr int kBeltColumns = 4;

struct BeltColumn {
    bool bEmpty = true;        // in every row
    bool bBottomEmpty = true;  // also for a moment while the potions above move down
    PotionKind eBottom = kPotionNone;  // the server goes by the lowest potion alone
};

// What each belt column last held in this game.
class BeltMemory {
public:
    void Note(const BeltColumn (&aColumns)[kBeltColumns]) {
        for (int i = 0; i < kBeltColumns; ++i) {
            if (!aColumns[i].bBottomEmpty) {
                m_aHeld[i] = aColumns[i].eBottom;
            }
        }
    }

    // nSlot: where the server puts a potion of eKind, -1 for not in the belt.
    bool Accepts(const BeltColumn (&aColumns)[kBeltColumns], int nSlot, PotionKind eKind) const {
        if (nSlot < 0 || eKind == kPotionNone) {
            return false;
        }
        const BeltColumn& tColumn = aColumns[nSlot % kBeltColumns];
        if (!tColumn.bBottomEmpty) {
            return tColumn.eBottom == eKind;
        }
        return tColumn.bEmpty && m_aHeld[nSlot % kBeltColumns] == eKind;
    }

private:
    PotionKind m_aHeld[kBeltColumns] = {};
};

// Whether nGround pieces go into equal stacks to the last one. nWornRoom and nBagRoom: the free room in the equal stacks worn (either weapon set)
// and in the bag. The server fills the worn quivers, then every stack in the bag; other things it adds to the bag's only.
constexpr bool FitsStacks(int nGround, bool bQuiver, int nWornRoom, int nBagRoom) {
    return nGround > 0 && nGround <= nBagRoom + (bQuiver ? nWornRoom : 0);
}

// Whether a worn quiver is filled from a stack that doesn't fit whole: a quarter is free, so that it is not done after every shot.
constexpr bool IsQuiverLow(int nQuantity, int nMax) {
    return nQuantity < nMax && (nMax - nQuantity) * 4 >= nMax;
}

// One pickup at a time, and none while the player's own last commands may still be on their way to the server.
class PickupGate {
public:
    // Every tick the game is played; bBusy: the player does something that can change what is carried. nLagTicks: the way there and back.
    // True once for a pickup that had no result in time.
    bool Step(uint32_t nTick, bool bBusy, uint32_t nLagTicks) {
        if (bBusy || !m_bStepped || nTick < m_nLastTick || nTick - m_nLastTick > kGapTicks) {
            m_nBusyTick = nTick;
        }
        m_bStepped = true;
        m_nLastTick = nTick;
        m_nLagTicks = nLagTicks;
        if (m_bUnderWay && (nTick < m_nSentTick || nTick - m_nSentTick >= kLimitTicks + nLagTicks)) {
            m_bUnderWay = false;
            return true;
        }
        return false;
    }

    bool IsQuiet() const { return m_bStepped && m_nLastTick - m_nBusyTick >= kQuietTicks + m_nLagTicks; }

    void Sent(uint32_t nTick) {
        m_bUnderWay = true;
        m_nSentTick = nTick;
    }
    void Done() { m_bUnderWay = false; }
    bool IsUnderWay() const { return m_bUnderWay; }

    static constexpr uint32_t kQuietTicks = 10;
    static constexpr uint32_t kLimitTicks = 50;
    static constexpr uint32_t kRefusedTicks = 250;  // outlasts the wait, so that others get their turn
    static constexpr uint32_t kGapTicks = 5;  // a panel was open; fewer are a slow frame

private:
    bool m_bStepped = false;
    bool m_bUnderWay = false;
    uint32_t m_nLastTick = 0;
    uint32_t m_nBusyTick = 0;
    uint32_t m_nSentTick = 0;
    uint32_t m_nLagTicks = 0;
};

}  // namespace D2Client::Input

#endif  // !defined(_WIN32) && D2_BACKEND_POSIX
