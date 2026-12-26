// Messages nobody honest sends, made from a seed for a game that steps, draws and plays sounds. Part of ServerMessagesTest.cpp.
#pragma once

#include <set>
#include <sstream>

namespace hunt {

using Bytes = std::vector<uint8_t>;

// What happens in front of one step, in this order: a message in hex, or "ui FLAG SET", "mouse X Y", "click X Y", "right X Y", "end" (a fault of this act stays one).
struct Act {
    char cAt;  // '#': the world's step nAt; '@': before the recording's message nAt
    uint32_t nAt;
    std::vector<std::string> aParts;
};

struct State {
    std::vector<Act> aInserted;
    size_t nNext = 0;
    double fSeconds = 0;  // of hunting; 0: only aInserted
    std::array<std::vector<Bytes>, 0xaf> aPool;
    std::mt19937 tRandom;
    FILE* pLog = nullptr;
    uint32_t nNextStep = 30, nSequences = 0;
    std::vector<int32_t> aTableSizes;
} g_t;

std::atomic<bool> g_bFast{false};
constexpr int kFast = 3;

uint64_t Clock(uint32_t nClock, uint64_t nValue, const void*) {
    static std::array<std::atomic<uint64_t>, 16> s_aBase;
    if (!g_bFast || nClock >= s_aBase.size()) {
        return nValue;
    }
    uint64_t nBase = 0;
    if (s_aBase[nClock].compare_exchange_strong(nBase, nValue)) {
        nBase = nValue;
    }
    return nValue < nBase ? nValue : nBase + (nValue - nBase) * kFast;
}

uint32_t Below(uint32_t n) { return g_t.tRandom() % n; }
bool OneIn(uint32_t n) { return Below(n) == 0; }

template <class T>
void Put(Bytes& a, size_t nAt, T n) {
    if (nAt + sizeof(n) <= a.size()) {
        memcpy(&a[nAt], &n, sizeof(n));
    }
}

const D2UnitStrc* SomeUnit(int nType) {
    std::vector<const D2UnitStrc*> a;
    for (const D2UnitStrc* p : CUnit::ServerSideUnitHashTables[nType]) {
        for (int n = 0; p && n < 600; p = p->pListNext, n++) {
            a.push_back(p);
        }
    }
    return a.empty() ? nullptr : a[Below((uint32_t)a.size())];
}

const D2UnitStrc* SomeUnit() {
    if (OneIn(3)) {
        return CUnit::pPlayerUnit;
    }
    for (int nTry = 0; nTry < 6; nTry++) {
        if (const D2UnitStrc* p = SomeUnit((int)Below(6))) {
            return p;
        }
    }
    return CUnit::pPlayerUnit;
}

// The places of a unit's type and id in a message; 0: none there. nPlace: two 16-bit coordinates.
struct Layout {
    uint8_t nType, nGuid, nPlace;
};
Layout LayoutOf(int nMessage) {
    switch (nMessage) {
        case 0x07: case 0x08: return {0, 0, 1};
        case 0x09: return {1, 2, 7};
        case 0x0d: return {1, 2, 7};
        case 0x0f: return {1, 2, 7};
        case 0x10: return {1, 2, 0x0c};
        case 0x15: return {1, 2, 6};
        case 0x16: return {4, 5, 9};
        case 0x19: case 0x1a: case 0x1b: case 0x1c: case 0x1d: case 0x1e: case 0x1f: return {0, 0, 0};
        case 0x20: case 0x57: case 0x5c: case 0x67: case 0x68: case 0x69: case 0x6a: case 0x6b: case 0x6c: case 0x6d: case 0x75: case 0x7f: case 0x8b: case 0x8c:
        case 0x8d: case 0x90: case 0x94: case 0x5b: case 0x65: case 0x40: return {0, 1, 0};
        case 0x22: case 0x60: return {0, 3, 0};
        case 0x3e: case 0x3f: case 0x9e: case 0x9f: case 0xa0: case 0xa1: case 0xa2: case 0x5a: return {0, 2, 0};
        case 0x4d: return {1, 2, 0x0b};
        case 0x51: return {0, 2, 8};
        case 0x59: return {0, 1, 0x16};
        case 0x9c: return {0, 4, 0};
        case 0x9d: return {8, 9, 0};
        case 0xac: return {0, 1, 7};
        case 0xa3: return {6, 7, 0};
        default: return {1, 2, 0};
    }
}

int32_t Telling() {
    static const int32_t s_a[] = {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 13, 15, 16, 20, 32, 0x3f, 0x40, 0x7f, 0x80, 0xfe, 0xff, 0x100, 0x7fff, 0x8000, 0xfffe, 0xffff, 0x7fffffff, (int32_t)0x80000000, -1, -2};
    if (OneIn(2)) {
        return s_a[Below(sizeof(s_a) / sizeof(s_a[0]))];
    }
    return g_t.aTableSizes[Below((uint32_t)g_t.aTableSizes.size())] + (int32_t)Below(3) - 1;
}

void Aim(Bytes& a) {
    const Layout t = LayoutOf(a[0]);
    const D2UnitStrc* p = SomeUnit();
    if (t.nGuid && p && !OneIn(8)) {
        if (t.nType) {
            Put(a, t.nType, (uint8_t)p->eUnitType);
        } else if (a[0] >= 0x67 && a[0] <= 0x6d) {
            p = SomeUnit(UNIT_MONSTER);
        } else if (a[0] == 0x9c || a[0] == 0x3f || a[0] == 0x3e) {
            p = SomeUnit(UNIT_ITEM);
        }
        if (p) {
            Put(a, t.nGuid, p->nUnitGUID);
        }
    }
    if (t.nPlace && CUnit::pPlayerUnit && !OneIn(5)) {
        Put(a, t.nPlace, (uint16_t)(D2Common::Units::GetXPosFromDynamicPathUnit(CUnit::pPlayerUnit) + (int)Below(9) - 4));
        Put(a, t.nPlace + 2u, (uint16_t)(D2Common::Units::GetYPosFromDynamicPathUnit(CUnit::pPlayerUnit) + (int)Below(9) - 4));
    }
    if ((a[0] == 0x10 || a[0] == 0x0e || a[0] == 0x4c || a[0] == 0x99) && OneIn(2)) {
        if (const D2UnitStrc* pTo = SomeUnit()) {
            const size_t nAt = a[0] == 0x4c || a[0] == 0x99 ? 9 : 7;
            Put(a, nAt, (uint8_t)pTo->eUnitType);
            Put(a, nAt + 1, pTo->nUnitGUID);
        }
    }
}

void Change(Bytes& a) {
    if (a.size() < 2) {
        return;
    }
    const size_t nAt = 1 + Below((uint32_t)a.size() - 1);
    switch (Below(5)) {
        case 0: a[nAt] = (uint8_t)g_t.tRandom(); break;
        case 1: a[nAt] ^= (uint8_t)(1u << Below(8)); break;
        case 2: Put(a, nAt, (uint8_t)Telling()); break;
        case 3: Put(a, nAt, (uint16_t)Telling()); break;
        case 4: Put(a, nAt, Telling()); break;
    }
}

Bytes Message(int nMessage) {
    for (int nTry = 0; nTry < 30; nTry++) {
        Bytes a;
        const auto& aKnown = g_t.aPool[(size_t)nMessage];
        const bool bKnown = !aKnown.empty() && !OneIn(5);
        if (bKnown) {
            a = aKnown[Below((uint32_t)aKnown.size())];
        } else {
            a.assign(512, 0);
            const uint32_t nMost = OneIn(2) ? 1 : OneIn(2) ? 12 : 256;
            for (uint8_t& n : a) {
                n = (uint8_t)Below(nMost);
            }
            a[0] = (uint8_t)nMessage;
        }
        if (!OneIn(6)) {
            Aim(a);
        }
        for (uint32_t n = Below(4); n; n--) {
            Change(a);
        }
        if (!bKnown) {
            int nSize = 0;
            D2Net::Game::Server::GetIncomingPacketSizeFromTableAndVariableSize((char*)a.data(), 512, &nSize);
            if (nSize < 1 || nSize > 511) {
                continue;
            }
            a.resize((size_t)nSize);
        }
        if (Allowed(a)) {
            return a;
        }
    }
    return {};
}

std::string Print(const char* szWhat, int a, int b) {
    char sz[48];
    snprintf(sz, sizeof(sz), "%s %d %d", szWhat, a, b);
    return sz;
}

Bytes Own(int nMessage, uint8_t nWhat) {
    Bytes a = {0x0d, 0, 0, 0, 0, 0, nWhat, 0, 0, 0, 0, 0, 0};
    a[0] = (uint8_t)nMessage;
    Aim(a);
    a[1] = UNIT_PLAYER;
    Put(a, 2, CUnit::pPlayerUnit->nUnitGUID);
    return a;
}

// The host's own ends: after them the game leaves, or waits for a click.
bool IsGoodbye(int nMessage) { return nMessage == 0x05 || nMessage == 0x06 || nMessage == 0x61; }

// A sequence: one to four things for one step.
Act Sequence(uint32_t nStep) {
    Act t = {'#', nStep, {}};
    const auto Say = [&t](const Bytes& a) {
        if (!a.empty()) {
            t.aParts.push_back(Hex(a));
        }
    };
    static const int s_aPanels[] = {UI_INVENTORY, UI_STATSCREEN, UI_SKILLTREE, UI_QUESTLOG, UI_WAYPOINT, UI_AUTOMAP, UI_PARTYSCREEN, UI_STASH, UI_CUBE, UI_MERCINV, UI_MSGLOG, UI_SKILLSELECT, UI_NPCSHOP, UI_MINIPANEL};
    if (OneIn(6)) {
        t.aParts.push_back(Print("ui", s_aPanels[Below(sizeof(s_aPanels) / sizeof(s_aPanels[0]))], OneIn(3) ? 1 : 0));
    }
    if (OneIn(4)) {
        t.aParts.push_back(Print(OneIn(12) ? "click" : OneIn(12) ? "right" : "mouse", (int)Below(800), (int)Below(600)));
    }
    if (OneIn(15)) {
        t.aParts.push_back(OneIn(8) ? "hire" : OneIn(2) ? "key 13" : "key 27");
    }
    if (OneIn(8000)) {
        t.aParts.push_back("end");
    }
    if (OneIn(60)) {
        Say(Own(0x0d, 8));
        if (OneIn(2)) {
            Say(Own(0x0d, 9));
        }
    }
    if (OneIn(8000)) {
        Say({0x5d, 0x17, 1, 0, 0, 0});
    } else if (OneIn(8000)) {
        Say(Message(0x50));
    }
    int nFirst = (int)Below(0xaf);
    while (IsGoodbye(nFirst) && !OneIn(5000)) {
        nFirst = (int)Below(0xaf);
    }
    Say(Message(nFirst));
    for (uint32_t n = OneIn(3) ? 1 + Below(2) : 0; n; n--) {
        const int nNext = OneIn(3) ? nFirst : (int)Below(0xaf);
        Say(IsGoodbye(nNext) ? Bytes() : Message(nNext));
    }
    return t;
}

void WriteDown(const Act& t) {
    fprintf(g_t.pLog, "%c%u", t.cAt, t.nAt);
    for (const std::string& s : t.aParts) {
        fprintf(g_t.pLog, ";%s", s.c_str());
    }
    fprintf(g_t.pLog, "\n");
    fflush(g_t.pLog);
}

void Load(const char* szInserted) {
    std::ifstream f(szInserted);
    std::string s;
    while (std::getline(f, s)) {
        std::stringstream tLine(s);
        std::string sPart;
        Act t = {s.empty() ? '#' : s[0], 0, {}};
        std::getline(tLine, sPart, ';');
        t.nAt = (uint32_t)strtoul(sPart.c_str() + 1, nullptr, 10);
        while (std::getline(tLine, sPart, ';')) {
            t.aParts.push_back(sPart);
        }
        if (!t.aParts.empty()) {
            g_t.aInserted.push_back(t);
        }
    }
}

// What the items' own pointers must hold after every message; else the end of the game frees through dead ones. Empty: all is well.
std::string BrokenItem() {
    std::set<const D2InventoryStrc*> aLiving;
    std::set<const D2UnitStrc*> aListed;
    for (int nType = 0; nType < 6; nType++) {
        for (const D2UnitStrc* p : CUnit::ServerSideUnitHashTables[nType]) {
            for (int n = 0; p && n < 600; p = p->pListNext, n++) {
                if (const D2InventoryStrc* pInventory = p->pInventory) {
                    aLiving.insert(pInventory);
                    aListed.insert(pInventory->pCursorItem);
                    int nItems = 0;
                    for (const D2UnitStrc* pItem = pInventory->pFirstItem; pItem; pItem = pItem->pUnitData.pUnitDataItem->sInvNode.pNextItem) {
                        if (++nItems > 5000) {
                            return "a list of items without an end";
                        }
                        aListed.insert(pItem);
                    }
                }
            }
        }
    }
    for (const D2UnitStrc* p : CUnit::ServerSideUnitHashTables[UNIT_ITEM]) {
        for (int n = 0; p && n < 600; p = p->pListNext, n++) {
            const D2InventoryStrc* pInventory = p->pUnitData.pUnitDataItem ? p->pUnitData.pUnitDataItem->sInvNode.pInventory : nullptr;
            if (pInventory && !aLiving.count(pInventory)) {
                return "an item in an inventory that is gone, item " + std::to_string(p->nUnitGUID);
            }
            if (pInventory && !aListed.count(p)) {
                return "an item its inventory doesn't list, item " + std::to_string(p->nUnitGUID);
            }
        }
    }
    return {};
}

// The size of every table a message's number can point into.
void ReadTableSizes() {
    const auto& t = *D2Common::ITEMS::Items::sgptDataTable;
    g_t.aTableSizes = {t.nTxtSkillsCount, t.nTxtStatesSize, t.nTxtItemStatCostSize, t.nTxtMonStatsSize, t.nTxtMissilesSize, t.nTxtOverlaySize, t.nTxtLevelsSize, t.nTxtSoundsSize, t.nTxtCharStatsSize,
                       D2Common::DATATBLS::ObjectTbls::nTxtObjectsSize, (int)ItemTbls::ItemsGetSize()->nSize, 41, 44, 19, 21, 128, 256};
}

}  // namespace hunt
