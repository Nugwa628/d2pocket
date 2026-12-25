// The loot filter's rules (D2Client/Input/LootRules.h): every kind under both presets, and what is never hidden.
#include <string.h>

#include <initializer_list>

#include "Source/D2Client/Input/LootRules.h"
#include "Source/StormMac/Win32Posix/Tests/PadTest.h"

using namespace D2Client::Input;

namespace {

// Hides all a list can hide.
LootList HideAll() {
    LootList tList = {};
    for (int i = 0; i < kLootKindCount; ++i) {
        tList.anLeast[i] = static_cast<uint8_t>(kLootKinds[i].nValues - 1);
    }
    return tList;
}

LootItem Small(const char* szCode, int nQuality = kQualityNormal) {
    LootItem tItem;
    tItem.nCode = LootCode(szCode);
    tItem.nQuality = nQuality;
    return tItem;
}

LootItem Gear(int nQuality, bool bWeapon = true) {
    LootItem tItem = Small("xyz", nQuality);
    tItem.bWeapon = bWeapon;
    tItem.bArmor = !bWeapon;
    return tItem;
}

LootItem Gold(uint32_t nGold) {
    LootItem tItem = Small("gld");
    tItem.nGold = nGold;
    return tItem;
}

LootItem Quest(LootItem tItem) {
    tItem.bQuest = true;
    return tItem;
}

bool IsShown(const LootItem& tItem, LootFilter eFilter) {
    return IsLootShown(tItem, eFilter, HideAll());
}

// Its kind, and what Hide junk and Good stuff do with it; Off shows it, and the hardest list of the player's own hides it.
void CheckKind(const LootItem& tItem, LootKind eKind, bool bJunk, bool bGood) {
    PAD_CHECK(GradeLoot(tItem).eKind == eKind);
    PAD_CHECK(IsShown(tItem, kFilterOff));
    PAD_CHECK(IsShown(tItem, kFilterHideJunk) == bJunk);
    PAD_CHECK(IsShown(tItem, kFilterGoodStuff) == bGood);
    PAD_CHECK(!IsShown(tItem, kFilterMyOwn));
    PAD_CHECK(IsLootShown(tItem, kFilterMyOwn, LootList{}));
}

void CheckAlwaysShown(const LootItem& tItem) {
    for (const LootFilter eFilter : {kFilterOff, kFilterHideJunk, kFilterGoodStuff, kFilterMyOwn}) {
        PAD_CHECK(IsShown(tItem, eFilter));
    }
}

void TestKinds() {
    for (const bool bWeapon : {true, false}) {
        CheckKind(Gear(kQualityLow, bWeapon), kLootLowQuality, false, false);
        CheckKind(Gear(kQualityNormal, bWeapon), kLootNormal, false, false);
        CheckKind(Gear(kQualitySuperior, bWeapon), kLootSuperior, true, false);
        CheckKind(Gear(kQualityMagic, bWeapon), kLootMagic, true, false);
        CheckKind(Gear(kQualityRare, bWeapon), kLootRare, true, true);
    }
    for (const char* szCode : {"rin", "amu"}) {
        CheckKind(Small(szCode, kQualityMagic), kLootMagicJewelry, true, true);
    }
    const char* aszHealing[] = {"hp1", "hp2", "hp3", "hp4", "hp5"};
    const char* aszMana[] = {"mp1", "mp2", "mp3", "mp4", "mp5"};
    for (int i = 0; i < 5; ++i) {
        CheckKind(Small(aszHealing[i]), kLootHealing, true, i == 4);
        CheckKind(Small(aszMana[i]), kLootMana, true, i == 4);
    }
    for (const char* szCode : {"opl", "opm", "ops", "gpl", "gpm", "gps"}) {
        LootItem tPotion = Small(szCode);
        tPotion.bWeapon = true;  // as the game's item types have it
        CheckKind(tPotion, kLootThrowingPotions, false, false);
    }
    for (const char* szCode : {"vps", "yps", "wms"}) {
        CheckKind(Small(szCode), kLootOtherPotions, false, false);
    }
    for (const char* szCode : {"tsc", "isc"}) {
        CheckKind(Small(szCode), kLootScrolls, true, false);
    }
    CheckKind(Small("key"), kLootKeys, true, false);
    for (const char* szCode : {"aqv", "cqv"}) {
        CheckKind(Small(szCode), kLootAmmo, false, false);
    }
    const char* aaszGems[5][7] = {
        {"gcv", "gcy", "gcb", "gcg", "gcr", "gcw", "skc"},
        {"gfv", "gfy", "gfb", "gfg", "gfr", "gfw", "skf"},
        {"gsv", "gsy", "gsb", "gsg", "gsr", "gsw", "sku"},
        {"gzv", "gly", "glb", "glg", "glr", "glw", "skl"},
        {"gpv", "gpy", "gpb", "gpg", "gpr", "gpw", "skz"},
    };
    for (int nGrade = 0; nGrade < 5; ++nGrade) {
        for (const char* szCode : aaszGems[nGrade]) {
            CheckKind(Small(szCode), kLootGems, nGrade >= 2, nGrade >= 3);
        }
    }
    for (const uint32_t nGold : {1u, 99u, 100u, 999u, 1000u, 4999u, 5000u, 200000u}) {
        CheckKind(Gold(nGold), kLootGold, nGold >= 100, nGold >= 1000);
    }
    CheckKind(Small("hp1", 0), kLootHealing, true, false);  // small things may come without a quality
}

// Each value of the rows with grades shows its own grade and the ones above.
void TestGrades() {
    const char* aszHealing[] = {"hp1", "hp2", "hp3", "hp4", "hp5"};
    const uint32_t anGold[] = {99, 100, 500, 1000, 5000};
    for (int nValue = 0; nValue < kMaxLootValues; ++nValue) {
        LootList tList = {};
        tList.anLeast[kLootHealing] = static_cast<uint8_t>(nValue);
        tList.anLeast[kLootGold] = static_cast<uint8_t>(nValue);
        for (int nGrade = 0; nGrade < 5; ++nGrade) {
            PAD_CHECK(IsLootShown(Small(aszHealing[nGrade]), kFilterMyOwn, tList) == (nGrade >= nValue));
            PAD_CHECK(IsLootShown(Gold(anGold[nGrade]), kFilterMyOwn, tList) == (nGrade >= nValue));
        }
    }
}

void TestSocketsFirst() {
    LootList tOwn = HideAll();
    tOwn.anLeast[kLootSockets] = 0;
    for (const int nQuality : {kQualityLow, kQualityNormal, kQualitySuperior}) {
        for (const bool bEthereal : {false, true}) {
            LootItem tItem = Gear(nQuality);
            tItem.bSockets = !bEthereal;
            tItem.bEthereal = bEthereal;
            CheckKind(tItem, kLootSockets, true, true);
            PAD_CHECK(IsLootShown(tItem, kFilterMyOwn, tOwn));
        }
        PAD_CHECK(!IsLootShown(Gear(nQuality), kFilterMyOwn, tOwn));
    }
    LootItem tMagic = Gear(kQualityMagic);
    tMagic.bSockets = true;
    PAD_CHECK(GradeLoot(tMagic).eKind == kLootMagic);
}

void TestAlwaysShown() {
    for (const int nQuality : {static_cast<int>(kQualitySet), static_cast<int>(kQualityUnique), static_cast<int>(kQualityCrafted),
                               static_cast<int>(kQualityTempered), 0, 10, -1}) {
        CheckAlwaysShown(Gear(nQuality));
        CheckAlwaysShown(Gear(nQuality, false));
    }
    for (const int nQuality : {kQualitySet, kQualityUnique, kQualityCrafted, kQualityRare}) {
        CheckAlwaysShown(Small("rin", nQuality));
        CheckAlwaysShown(Small("amu", nQuality));
    }
    // Runes, charms, jewels, rejuvenation, books, boss keys, essences, a code nobody knows and none.
    for (const char* szCode : {"r01", "r33", "cm1", "cm3", "jew", "rvs", "rvl", "tbk", "ibk", "pk1", "tes", "toa", "zzz", ""}) {
        for (int nQuality = 0; nQuality <= kQualityTempered; ++nQuality) {
            CheckAlwaysShown(Small(szCode, nQuality));
        }
    }
    // Quest weapons are plain ones but for the quest mark; Wirt's Leg drops in normal quality.
    for (const char* szCode : {"leg", "d33", "g33", "hdm", "hfh", "hst", "msf", "qf1", "qf2"}) {
        LootItem tWeapon = Small(szCode);
        tWeapon.bWeapon = true;
        CheckKind(tWeapon, kLootNormal, false, false);
        CheckAlwaysShown(Quest(tWeapon));
    }
    for (const int nQuality : {kQualityLow, kQualityNormal, kQualitySuperior}) {
        for (const bool bWeapon : {true, false}) {
            LootItem tRuneword = Gear(nQuality, bWeapon);
            tRuneword.bSockets = true;
            CheckKind(tRuneword, kLootSockets, true, true);
            tRuneword.bRuneword = true;
            CheckAlwaysShown(tRuneword);
        }
    }
    for (const LootItem& tItem : {Gear(kQualityLow), Gear(kQualityNormal, false), Small("hp1"), Small("key"), Gold(1)}) {
        CheckAlwaysShown(Quest(tItem));
        LootItem tDropped = tItem;
        tDropped.bDropped = true;
        CheckAlwaysShown(tDropped);
    }
}

void TestMedian() {
    PAD_CHECK(IsSacredName(reinterpret_cast<const uint16_t*>(u"Balrog Blade (Sacred)")));
    PAD_CHECK(IsSacredName(reinterpret_cast<const uint16_t*>(u"((Sacred) Cap")));
    PAD_CHECK(!IsSacredName(reinterpret_cast<const uint16_t*>(u"Sacred Armor")));
    PAD_CHECK(!IsSacredName(reinterpret_cast<const uint16_t*>(u"Sacred Globe")));
    PAD_CHECK(!IsSacredName(reinterpret_cast<const uint16_t*>(u"Cap (Sacre")));
    PAD_CHECK(!IsSacredName(reinterpret_cast<const uint16_t*>(u"")));
    PAD_CHECK(!IsSacredName(nullptr));
    for (int nQuality = 0; nQuality <= kQualityTempered; ++nQuality) {
        LootItem tSacred = Gear(nQuality);
        tSacred.bSacred = true;
        CheckAlwaysShown(tSacred);
    }
    for (const char* szCode : {"aqv", "cqv"}) {
        CheckAlwaysShown(Small(szCode, kQualityMagic));
        CheckAlwaysShown(Small(szCode, kQualityRare));
    }
    for (const char* szCode : {"aqv", "cqv"}) {
        for (const int nQuality : {0, static_cast<int>(kQualitySet), static_cast<int>(kQualityUnique), static_cast<int>(kQualityCrafted), static_cast<int>(kQualityTempered)}) {
            CheckAlwaysShown(Small(szCode, nQuality));
        }
        CheckKind(Small(szCode, kQualityLow), kLootAmmo, false, false);
        CheckKind(Small(szCode, kQualitySuperior), kLootAmmo, false, false);
    }
    CheckAlwaysShown(Small("qqv"));                 // sacred arrows
    CheckAlwaysShown(Small("dr1", kQualityMagic));  // a reward of the type amulet
    CheckAlwaysShown(Small("elx"));                 // an elixir of the type healing potion
}

void TestTexts() {
    for (int i = 0; i < kLootKindCount; ++i) {
        const LootKindInfo& tKind = kLootKinds[i];
        PAD_CHECK(tKind.szKey[0] && tKind.szTitle[0] && tKind.nValues >= 2 && tKind.nValues <= kMaxLootValues);
        PAD_CHECK(kHideJunkList.anLeast[i] < tKind.nValues && kGoodStuffList.anLeast[i] < tKind.nValues);
        for (int j = 0; j < i; ++j) {
            PAD_CHECK(strcmp(tKind.szKey, kLootKinds[j].szKey) != 0);
        }
    }
    const auto Title = [](const LootList& tList, LootKind eKind) { return kLootKinds[eKind].pValues[tList.anLeast[eKind]].szTitle; };
    PAD_CHECK(strcmp(Title(kHideJunkList, kLootHealing), "All") == 0 && strcmp(Title(kGoodStuffList, kLootMana), "Super only") == 0);
    PAD_CHECK(strcmp(Title(kHideJunkList, kLootGems), "Normal and up") == 0 && strcmp(Title(kGoodStuffList, kLootGems), "Flawless and up") == 0);
    PAD_CHECK(strcmp(Title(kHideJunkList, kLootGold), "100 and up") == 0 && strcmp(Title(kGoodStuffList, kLootGold), "1000 and up") == 0);
    const LootList tOwn = HideAll();
    PAD_CHECK(&LootListOf(kFilterMyOwn, tOwn) == &tOwn && &LootListOf(kFilterHideJunk, tOwn) == &kHideJunkList &&
              &LootListOf(kFilterGoodStuff, tOwn) == &kGoodStuffList);
    for (int i = 0; i < kLootKindCount; ++i) {
        PAD_CHECK(LootListOf(kFilterOff, tOwn).anLeast[i] == 0);  // Off reads as shown, whatever My own says
    }
}

}  // namespace

void TestLootRules() {
    TestKinds();
    TestGrades();
    TestSocketsFirst();
    TestAlwaysShown();
    TestMedian();
    TestTexts();
}
