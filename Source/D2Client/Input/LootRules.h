// Which items on the ground the loot filter shows: the kinds, the two presets and the texts, on plain numbers. No game header here.
#pragma once

#if !defined(_WIN32) && D2_BACKEND_POSIX

#include <stdint.h>

namespace D2Client::Input {

// The rows of the filter's list, in the screen's order.
enum LootKind : uint8_t {
    kLootLowQuality,  // the first six: weapons and armour
    kLootNormal,
    kLootSuperior,
    kLootSockets,  // or ethereal, low to superior: comes before those three
    kLootMagic,
    kLootRare,
    kLootMagicJewelry,
    kLootHealing,
    kLootMana,
    kLootThrowingPotions,
    kLootOtherPotions,
    kLootScrolls,
    kLootKeys,
    kLootAmmo,
    kLootGems,
    kLootGold,
    kLootKindCount,
    kLootNoKind = 0xFF,  // always shown
};

// A row's value is the least grade shown; the last one shows none. A kind without grades has 0, Show, and 1, Hide.
struct LootList {
    uint8_t anLeast[kLootKindCount];
};

enum LootFilter : uint8_t {
    kFilterOff,
    kFilterHideJunk,
    kFilterGoodStuff,
    kFilterMyOwn,
    kLootFilterCount,
};

inline constexpr LootList kHideJunkList = {{1, 1, 0, 0, 0, 0, 0, 0, 0, 1, 1, 0, 0, 1, 2, 1}};
inline constexpr LootList kGoodStuffList = {{1, 1, 1, 0, 1, 0, 0, 4, 4, 1, 1, 1, 1, 1, 3, 3}};

// ---- texts ----

constexpr int kMaxLootValues = 6;

struct LootValue {
    const char* szKey;    // in the ini
    const char* szTitle;  // on the screen
};

struct LootKindInfo {
    const char* szKey;
    const char* szTitle;
    int nValues;
    const LootValue* pValues;
};

inline constexpr LootValue kLootSwitch[] = {{"Show", "Show"}, {"Hide", "Hide"}};
inline constexpr LootValue kLootPotionGrades[kMaxLootValues] = {
    {"All", "All"}, {"Light", "Light and up"}, {"Normal", "Normal and up"}, {"Greater", "Greater and up"}, {"Super", "Super only"}, {"None", "None"}};
inline constexpr LootValue kLootGemGrades[kMaxLootValues] = {
    {"All", "All"}, {"Flawed", "Flawed and up"}, {"Normal", "Normal and up"}, {"Flawless", "Flawless and up"}, {"Perfect", "Perfect only"}, {"None", "None"}};
inline constexpr LootValue kLootGoldGrades[kMaxLootValues] = {
    {"All", "All"}, {"100", "100 and up"}, {"500", "500 and up"}, {"1000", "1000 and up"}, {"5000", "5000 and up"}, {"None", "None"}};
inline constexpr uint32_t kLootGoldAmounts[] = {100, 500, 1000, 5000};  // where grades 1 to 4 begin

inline constexpr LootKindInfo kLootKinds[] = {
    {"LowQuality", "Low quality", 2, kLootSwitch},
    {"Normal", "Normal", 2, kLootSwitch},
    {"Superior", "Superior", 2, kLootSwitch},
    {"Sockets", "Sockets or ethereal", 2, kLootSwitch},
    {"Magic", "Magic (blue)", 2, kLootSwitch},
    {"Rare", "Rare (yellow)", 2, kLootSwitch},
    {"MagicJewelry", "Magic rings and amulets", 2, kLootSwitch},
    {"HealingPotions", "Healing potions", kMaxLootValues, kLootPotionGrades},
    {"ManaPotions", "Mana potions", kMaxLootValues, kLootPotionGrades},
    {"ThrowingPotions", "Throwing potions", 2, kLootSwitch},
    {"OtherPotions", "Stamina, antidote, thawing", 2, kLootSwitch},
    {"Scrolls", "Scrolls", 2, kLootSwitch},
    {"Keys", "Keys", 2, kLootSwitch},
    {"Ammo", "Arrows and bolts", 2, kLootSwitch},
    {"Gems", "Gems", kMaxLootValues, kLootGemGrades},
    {"Gold", "Gold", kMaxLootValues, kLootGoldGrades},
};
static_assert(sizeof(kLootKinds) / sizeof(kLootKinds[0]) == kLootKindCount, "kLootKinds must match LootKind");

inline constexpr LootValue kLootFilters[] = {{"Off", "Off"}, {"HideJunk", "Hide junk"}, {"GoodStuff", "Good stuff"}, {"MyOwn", "My own"}};
static_assert(sizeof(kLootFilters) / sizeof(kLootFilters[0]) == kLootFilterCount, "kLootFilters must match LootFilter");

// ---- an item ----

// The game's item qualities, by its numbers.
enum LootQuality : uint8_t {
    kQualityLow = 1,
    kQualityNormal,
    kQualitySuperior,
    kQualityMagic,
    kQualitySet,
    kQualityRare,
    kQualityUnique,
    kQualityCrafted,
    kQualityTempered,
};

struct LootItem {
    uint32_t nCode = 0;  // ItemsTxt's dwCode
    int nQuality = 0;    // LootQuality, or 0 when the game sets none, as it may for small things
    bool bWeapon = false;  // by item type; a quiver is neither
    bool bArmor = false;
    bool bSockets = false;
    bool bEthereal = false;
    bool bSacred = false;  // IsSacredName of the base name
    bool bQuest = false;    // the item table's quest field is not 0 (IsQuestItem), or the item type is Quest: Wirt's Leg is a plain weapon otherwise
    bool bRuneword = false;  // finished
    bool bDropped = false;  // by the player
    uint32_t nGold = 0;
};

// An item code as the game's tables keep it: four letters, filled up with blanks.
constexpr uint32_t LootCode(const char* szCode) {
    uint32_t nCode = 0;
    for (int i = 0; i < 4; i++) {
        const char c = *szCode ? *szCode++ : ' ';
        nCode |= static_cast<uint32_t>(static_cast<uint8_t>(c)) << (8 * i);
    }
    return nCode;
}

// Median's sacred items: the item types miss some of them, the name does not. pwName: the game's 16-bit text, or NULL.
constexpr bool IsSacredName(const uint16_t* pwName) {
    constexpr char kSacred[] = "(Sacred)";
    for (; pwName && *pwName; pwName++) {
        int i = 0;
        while (kSacred[i] && pwName[i] == static_cast<uint16_t>(kSacred[i])) {
            i++;
        }
        if (!kSacred[i]) {
            return true;
        }
    }
    return false;
}

struct LootGrade {
    LootKind eKind;
    uint8_t nGrade;
};

struct LootCodeGrade {
    char szCode[4];
    LootGrade tGrade;
};

// Small things go by their exact code: Median gives its own valuables the item types of potions and amulets.
inline constexpr LootCodeGrade kLootCodes[] = {
    {"hp1", {kLootHealing, 0}}, {"hp2", {kLootHealing, 1}}, {"hp3", {kLootHealing, 2}}, {"hp4", {kLootHealing, 3}}, {"hp5", {kLootHealing, 4}},
    {"mp1", {kLootMana, 0}}, {"mp2", {kLootMana, 1}}, {"mp3", {kLootMana, 2}}, {"mp4", {kLootMana, 3}}, {"mp5", {kLootMana, 4}},
    {"opl", {kLootThrowingPotions, 0}}, {"opm", {kLootThrowingPotions, 0}}, {"ops", {kLootThrowingPotions, 0}},
    {"gpl", {kLootThrowingPotions, 0}}, {"gpm", {kLootThrowingPotions, 0}}, {"gps", {kLootThrowingPotions, 0}},
    {"vps", {kLootOtherPotions, 0}}, {"yps", {kLootOtherPotions, 0}}, {"wms", {kLootOtherPotions, 0}},
    {"tsc", {kLootScrolls, 0}}, {"isc", {kLootScrolls, 0}},
    {"key", {kLootKeys, 0}},
    {"aqv", {kLootAmmo, 0}}, {"cqv", {kLootAmmo, 0}},
    {"rin", {kLootMagicJewelry, 0}}, {"amu", {kLootMagicJewelry, 0}},
    {"gcv", {kLootGems, 0}}, {"gcy", {kLootGems, 0}}, {"gcb", {kLootGems, 0}}, {"gcg", {kLootGems, 0}}, {"gcr", {kLootGems, 0}}, {"gcw", {kLootGems, 0}}, {"skc", {kLootGems, 0}},
    {"gfv", {kLootGems, 1}}, {"gfy", {kLootGems, 1}}, {"gfb", {kLootGems, 1}}, {"gfg", {kLootGems, 1}}, {"gfr", {kLootGems, 1}}, {"gfw", {kLootGems, 1}}, {"skf", {kLootGems, 1}},
    {"gsv", {kLootGems, 2}}, {"gsy", {kLootGems, 2}}, {"gsb", {kLootGems, 2}}, {"gsg", {kLootGems, 2}}, {"gsr", {kLootGems, 2}}, {"gsw", {kLootGems, 2}}, {"sku", {kLootGems, 2}},
    {"gzv", {kLootGems, 3}}, {"gly", {kLootGems, 3}}, {"glb", {kLootGems, 3}}, {"glg", {kLootGems, 3}}, {"glr", {kLootGems, 3}}, {"glw", {kLootGems, 3}}, {"skl", {kLootGems, 3}},
    {"gpv", {kLootGems, 4}}, {"gpy", {kLootGems, 4}}, {"gpb", {kLootGems, 4}}, {"gpg", {kLootGems, 4}}, {"gpr", {kLootGems, 4}}, {"gpw", {kLootGems, 4}}, {"skz", {kLootGems, 4}},
    {"gld", {kLootGold, 0}},
};

// The item's row and its grade there; kLootNoKind for everything the filter does not know or never hides.
constexpr LootGrade GradeLoot(const LootItem& tItem) {
    constexpr LootGrade kShown = {kLootNoKind, 0};
    const bool bPlain = tItem.nQuality >= 0 && tItem.nQuality <= kQualitySuperior;
    if (tItem.bDropped || tItem.bQuest || tItem.bRuneword || tItem.bSacred ||
        (!bPlain && tItem.nQuality != kQualityMagic && tItem.nQuality != kQualityRare)) {
        return kShown;
    }
    for (const LootCodeGrade& tCode : kLootCodes) {
        if (LootCode(tCode.szCode) != tItem.nCode) {
            continue;
        }
        LootGrade tGrade = tCode.tGrade;
        if (tGrade.eKind == kLootMagicJewelry ? tItem.nQuality != kQualityMagic : !bPlain || (tGrade.eKind == kLootAmmo && tItem.nQuality == 0)) {
            return kShown;
        }
        if (tGrade.eKind == kLootGold) {
            for (const uint32_t nAmount : kLootGoldAmounts) {
                tGrade.nGrade += tItem.nGold >= nAmount;
            }
        }
        return tGrade;
    }
    if ((!tItem.bWeapon && !tItem.bArmor) || tItem.nQuality == 0) {
        return kShown;
    }
    if (!bPlain) {
        return {tItem.nQuality == kQualityMagic ? kLootMagic : kLootRare, 0};
    }
    if (tItem.bSockets || tItem.bEthereal) {
        return {kLootSockets, 0};
    }
    return {tItem.nQuality == kQualityLow ? kLootLowQuality : tItem.nQuality == kQualityNormal ? kLootNormal : kLootSuperior, 0};
}

inline constexpr LootList kShowAllList = {};

// The list a filter goes by, for the screen too; tOwn for kFilterMyOwn.
constexpr const LootList& LootListOf(LootFilter eFilter, const LootList& tOwn) {
    return eFilter == kFilterHideJunk    ? kHideJunkList
           : eFilter == kFilterGoodStuff ? kGoodStuffList
           : eFilter == kFilterMyOwn     ? tOwn
                                         : kShowAllList;
}

constexpr bool IsLootShown(const LootItem& tItem, LootFilter eFilter, const LootList& tOwn) {
    if (eFilter == kFilterOff) {
        return true;
    }
    const LootGrade tGrade = GradeLoot(tItem);
    return tGrade.eKind == kLootNoKind || tGrade.nGrade >= LootListOf(eFilter, tOwn).anLeast[tGrade.eKind];
}

}  // namespace D2Client::Input

#endif  // !defined(_WIN32) && D2_BACKEND_POSIX
