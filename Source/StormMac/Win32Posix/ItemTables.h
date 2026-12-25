#pragma once
// Win32Posix: this phone's own copy of the item tables, for checking characters that come from another phone.

#include <array>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace Win32Posix::Check {

struct ItemRow {
    uint32_t nCode;
    int nType, nType2;
    uint16_t nVersion;
    uint8_t nWidth, nHeight, nGemSockets;
    bool bStackable, bHasInv, bQuest, bQuestDifficulty, bTwoHanded, bOneOrTwoHanded, bCompact;
};

struct TypeRow {
    int nShoots, nQuiver;
    uint8_t nBodyLoc1, nBodyLoc2, nPictures;
    uint8_t aMaxSockets[3];  // to item level 25, to 40, above
    bool bBeltable;
};

struct StatRow {
    uint8_t nSaveBits, nCharBits, nCharParamBits, nShift;
    uint8_t nEncode;  // 1: the parameter is a skill; 2 and 3: a skill with its level
    int nSaveAdd, nSaveParamBits;
};

struct RuneRow {
    int aRunes[6], aTypes[6], aNotTypes[3];
    size_t nGivenBits;  // the most its name and properties take in a saved item
};

struct HirelingRow {
    uint16_t nVersion;
    int nId, nClassId;
};

struct GridSize {
    uint8_t nWidth, nHeight;
};

// What the checks need of the tables, every number already looked at.
struct TableRows {
    bool IsA(const ItemRow& item, int nType) const;
    bool TypeIsA(int nType, int nParent) const;
    int FindItem(uint32_t nCode) const;  // -1: no such item
    static int Together(uint32_t nStat);  // how many numbers follow this property's id in an item

    std::vector<ItemRow> aItems;         // weapons, armor and misc in one numbering
    std::vector<std::pair<uint32_t, int>> aItemsByCode;
    std::vector<TypeRow> aTypes;
    std::vector<bool> aTypeIsA;          // type * types + parent
    std::vector<StatRow> aStats;
    std::vector<RuneRow> aRunes;         // only what the game has finished
    std::vector<HirelingRow> aHirelings;
    std::vector<GridSize> aGrids;        // by GetInventoryRecordId's number
    std::vector<int> aBaseMonsters;      // by monster, the one it is a kind of
    std::array<std::vector<uint8_t>, 7> aClassSkills;  // the highest level of each, in the save's order
    std::array<int, 7> aIronGolem;       // by class, that skill's place in aClassSkills; -1: the class doesn't have it
    std::array<uint32_t, 7> aMaxLevel;
    std::array<bool, 7> abClassicStart;  // by class, whether its first things are all there without the expansion
    std::vector<bool> abItemStates;      // by state, whether an item of this game can bring it
    size_t nSkills, nClassSkills, nStates, nMonsterTypes;
    size_t nMagicSuffixes, nMagicPrefixes, nAutoMagic, nRareNames;
    size_t nUniques, nSetItems, nBooks, nQualities, nLowQualities;
};

// Gives a file by its name in the archives ("DATA\\GLOBAL\\EXCEL\\weapons.bin").
enum class ReadResult { Read, Missing, Failed };
using ReadFile = std::function<ReadResult(const char* szName, std::vector<uint8_t>* paBytes)>;

// Never changes after Load, so several threads may read one without a lock.
class ItemTables {
public:
    // Null when a table is missing or wrong or there is no memory; never throws.
    static std::shared_ptr<const ItemTables> Load(const ReadFile& fnRead, std::string* psWhy);
    ~ItemTables();

    // The same on two phones only when every table file is the same.
    const std::array<uint8_t, 32>& DataSum() const { return m_aSum; }
    // The same number as SharedStash::TablesNow, which has the game's tables only while a game runs.
    uint32_t StashSum() const;
    const TableRows& Rows() const { return *m_pRows; }

private:
    ItemTables();

    std::unique_ptr<TableRows> m_pRows;
    std::array<uint8_t, 32> m_aSum = {};
};

}  // namespace Win32Posix::Check
