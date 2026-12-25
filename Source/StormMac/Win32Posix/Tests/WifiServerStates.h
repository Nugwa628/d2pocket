// States a player can be in, made on the server as the game makes them. Of each: the check that guests make takes the save, it arrives, and it loads
// again with the same in it. Part of WifiServerTest.cpp; "BED_GAME" chooses softcore, hardcore or classic.
#pragma once

#if D2_WIFI_PLAY

#include "Source/D2Common/Stats/StatsEx.h"
#include "Source/D2Game/Items/ItemMode.h"
#include "Source/D2Game/Player/Player.h"
#include "Source/D2Game/Player/PlayerModes.h"
#include "Source/D2Game/Player/PlayerMsg.h"
#include "Source/D2Game/Player/PlayerPets.h"
#include "Source/D2Game/Player/PlayerTrade.h"
#include "Source/D2Game/Skills/Items.h"
#include "Source/D2Game/Skills/SkillNec.h"
#include "Source/D2Game/Skills/SkillsServer.h"
#include "Source/D2Game/Unit/PlayerList.h"
#include "Source/D2Game/Unit/SUNITNPC.h"
#include "Source/D2Game/Unit/SUnitDmg.h"
#include "Source/D2Game/Unit/SUnitMsg.h"
#include "Source/D2Game/Unit/sunitproxy.h"
#include "Source/StormMac/Win32Posix/SaveCheck.h"
#include "Source/StormMac/Win32Posix/Tests/WifiServerBed.h"

namespace States {

using namespace Bed;
namespace Drop = D2Game::ITEMS::Items::Drop;
namespace Mode = D2Game::ITEMS::ItemMode;
namespace Stats = D2Common::Stats::StatsEx;
namespace Pets = D2Game::PLAYER::PlayerPets;
namespace SUnit = D2Game::UNIT::SUnit;

// Median XL has other codes, so what is made is chosen by its type; the numbers are ItemTypes.txt's.
enum Type { kShield = 2, kTorso = 3, kBowQuiver = 5, kCrossbowQuiver = 6, kRing = 10, kAmulet = 12, kBook = 18, kBelt = 19, kGem = 20, kBow = 27, kAxe = 28, kSword = 30, kCrossbow = 35, kHelm = 37, kJavelin = 44, kCharm = 13, kJewel = 58, kHead = 69, kRune = 74, kHealing = 76, kMana = 77, kRejuvenation = 78 };
constexpr int64_t kNotInThisGame = -77;
inline const Win32Posix::Check::TableRows& Rows() {
    static const auto s_pTables = Wifi::Tables();
    return s_pTables->Rows();
}
// Not in Median XL.
inline bool HasIronGolem() {
    const D2SkillsTxt* const p = D2Common::Skills::GetLine(SKILL_IronGolem);
    return p && p->charclass == 2;
}
// The first of this type that is no quest item and can have so many sockets, or -1. bMetal: fit for a golem.
inline int Kind(int nType, int nSockets = 0, bool bMetal = false) {
    const auto& t = Rows();
    for (size_t i = 0; i < t.aItems.size(); i++) {
        const auto& row = t.aItems[i];
        if (t.IsA(row, nType) && !row.bQuest && row.nWidth > 0 && row.nGemSockets >= nSockets && (!nSockets || t.aTypes[size_t(row.nType)].aMaxSockets[2] >= nSockets) &&
            (nType == kBow || nType == kCrossbow || !row.bTwoHanded) && (row.nVersion < 100 || !Plays("classic")) && (!bMetal || It::GetBitFieldAnd0x02(uint32_t(i))))
            return int(i);
    }
    return -1;
}
// Null when the game has no magic properties for it: it would halt over that.
inline D2UnitStrc* MakeAny(::SGAMEDATA* pGame, int nClassId, eD2ItemQuality eQuality, int nLevel, uint32_t nFlags) {
    if (Rows().IsA(Rows().aItems[size_t(nClassId)], kCharm) && !HasIronGolem()) {  // Median XL's charms have no magic properties, whatever the quality
        const auto Of = [&](const D2UniqueItemsTxt* pRow) { return uint32_t(pRow->dwItemCode) == Rows().aItems[size_t(nClassId)].nCode && pRow->enabled && !pRow->ladder && pRow->rarity > 0 && pRow->lvl <= nLevel; };
        bool bUnique = false;
        for (int i = 0; const D2UniqueItemsTxt* pRow = D2Common::DATATBLS::ItemTbls::InvGetUniqueItemsTxtLine(i); i++)
            bUnique |= Of(pRow);
        return bUnique && eQuality == QUALITY_UNIQUE ? MakeItem(pGame, nClassId, eQuality, nLevel, nFlags) : nullptr;
    }
    if (eQuality >= QUALITY_MAGIC && !Rows().aItems[size_t(nClassId)].bQuest) {  // what can't be a set or unique item becomes a magic or rare one
        D2UnitStrc* const p = MakeItem(pGame, nClassId, QUALITY_NORMAL, nLevel, nFlags);
        const bool b = p && (D2Game::SKILLS::Items::RollMagicAffixVersioned(p, 1, 1, 1, 1, 0) || D2Game::SKILLS::Items::RollMagicAffixVersioned(p, 1, 1, 1, 0, 0));
        if (p)
            D2Game::UNIT::SUnit::FreeServerUnit(pGame, p);
        if (!b)
            return nullptr;
    }
    return MakeItem(pGame, nClassId, eQuality, nLevel, nFlags);
}
inline D2UnitStrc* MakeKind(::SGAMEDATA* pGame, int nType, eD2ItemQuality eQuality = QUALITY_NORMAL, int nLevel = 1, uint32_t nFlags = 0) {
    const int nClassId = Kind(nType);
    return nClassId < 0 ? nullptr : MakeAny(pGame, nClassId, eQuality, nLevel, nFlags);
}

inline void Free(::SGAMEDATA* pGame, D2UnitStrc* p) { SUnit::FreeServerUnit(pGame, p); }
// Into the bag, or the stash, or away with it.
inline bool Keep(::SGAMEDATA* pGame, D2UnitStrc* pPlayer, D2UnitStrc* p) {
    if (!p)
        return false;
    if (PutAway(pGame, pPlayer, p) || PutAway(pGame, pPlayer, p, INVPAGE_STASH))
        return true;
    return Free(pGame, p), false;
}
inline void TakeOff(::SGAMEDATA* pGame, D2UnitStrc* pUnit, eD2BodyLoc eLoc) {
    if (D2UnitStrc* const pOld = Inv::GetItemByGridOffset(pUnit->pInventory, eLoc)) {
        Inv::RemoveItemFromInventory(pOld);
        Free(pGame, pOld);
    }
}
inline bool Wear(::SGAMEDATA* pGame, D2UnitStrc* pUnit, D2UnitStrc* p, eD2BodyLoc eLoc) {
    TakeOff(pGame, pUnit, eLoc);
    BOOL bBad = 0;
    return p && Mode::EquipItemToBodyLoc(pGame, pUnit, UnitGetId(p), eLoc, 1, &bBad);
}
inline bool Fill(::SGAMEDATA* pGame, D2UnitStrc* pItem, int nSockets, const std::vector<int>& anWith) {
    It::EditItemDataItemFlag(pItem, ITEMFLAG_SOCKETED, 1);
    Stats::SetUnitStat(pItem, UNITSTAT_item_numsockets, nSockets, 0);
    for (const int nClassId : anWith) {
        if (nClassId < 0)
            continue;  // classic has only gems
        D2UnitStrc* const p = MakeItem(pGame, nClassId, Rows().IsA(Rows().aItems[size_t(nClassId)], kJewel) ? QUALITY_MAGIC : QUALITY_NORMAL, 90);
        int32_t nResult = 0;
        if (!p)
            return false;
        if (!Mode::PutItemInItem(pGame, nullptr, UnitGetId(p), UnitGetId(pItem), &nResult, 0, 0, 0, 0))
            return Free(pGame, p), false;
    }
    return true;
}
inline void LevelTo(D2UnitStrc* p, int nLevel) {
    Stats::SetUnitStat(p, UNITSTAT_level, nLevel, 0);
    Stats::SetUnitStat(p, UNITSTAT_experience, int(D2Common::DATATBLS::DataTbls::ExperienceGetLineLevel(UnitGetClass(p), nLevel - 1)), 0);
}

// ---- items ----

inline int64_t OnPointer(::SGAMEDATA* pGame, const Args& t) {
    D2UnitStrc *const pPlayer = PlayerOf(pGame, t.sz), *const p = MakeKind(pGame, kAxe);
    return p ? (Inv::SetCursorItem(pPlayer->pInventory, p), 1) : -1;
}
// One of each quality; a[0]: 0 or 1, ordinary or ethereal.
inline int64_t Qualities(::SGAMEDATA* pGame, const Args& t) {
    int n = 0;
    for (const int nType : {kRing, kAmulet, kJewel, kCharm, kHelm, kAxe})
        for (uint32_t e = QUALITY_LOW; e <= QUALITY_CRAFTED; e++)
            n += Keep(pGame, PlayerOf(pGame, t.sz), MakeKind(pGame, nType, e, 90, t.a[0] ? 4 : 0));
    return n >= 20 ? 1 : -1;
}
// Rune word nRow of the table, in the first item that takes it; null: none does.
inline D2UnitStrc* MakeRuneWord(::SGAMEDATA* pGame, size_t nRow, uint32_t nFlags) {
    const auto& t = Rows();
    const auto& tRow = t.aRunes[nRow];
    std::vector<int> anRunes;
    for (const int nRune : tRow.aRunes)
        if (nRune > 0)
            anRunes.push_back(nRune);
    for (size_t i = 0, nTries = 0; i < t.aItems.size() && nTries < 40; i++) {
        const auto& row = t.aItems[i];
        const auto Is = [&](int nType) { return nType > 0 && t.IsA(row, nType); };
        if (row.bQuest || row.nGemSockets < anRunes.size() || !std::any_of(std::begin(tRow.aTypes), std::end(tRow.aTypes), Is) || std::any_of(std::begin(tRow.aNotTypes), std::end(tRow.aNotTypes), Is))
            continue;
        nTries++;
        D2UnitStrc* const p = MakeItem(pGame, int(i), QUALITY_NORMAL, 90, nFlags);
        if (p && size_t(It::GetMaxSockCount(p)) >= anRunes.size() && Fill(pGame, p, int(anRunes.size()), anRunes) && (It::GetItemDataD2ItemFlag(p) & ITEMFLAG_RUNEWORD))
            return p;
        if (p)
            Free(pGame, p);
    }
    return nullptr;
}
// Every third rune word from number a[0] on, as many as there is room for; each second one ethereal, each third one personalized.
inline int64_t RuneWords(::SGAMEDATA* pGame, const Args& t) {
    int n = 0;
    for (size_t i = size_t(t.a[0]); i < Rows().aRunes.size() && n < 14; i += 3) {
        D2UnitStrc* const p = MakeRuneWord(pGame, i, n % 2 ? 4 : 0);
        if (!p)
            continue;
        if (n % 3 == 0) {
            It::EditItemDataItemFlag(p, ITEMFLAG_PLAYERNAME, 1);
            It::SetPlayerName(p, (char*)"Abcdefghijklmno");
        }
        n += Keep(pGame, PlayerOf(pGame, t.sz), p);
    }
    fprintf(stderr, "    %d rune words\n", n);
    return n ? 1 : -1;
}
inline int64_t Sockets(::SGAMEDATA* pGame, const Args& t) {
    D2UnitStrc* const pPlayer = PlayerOf(pGame, t.sz);
    const int nJewel = Kind(kJewel), nGem = Kind(kGem), nRune = Kind(kRune), nBase = Kind(kTorso, 4);
    for (const auto& a : std::vector<std::vector<int>>{{}, {nGem}, {nGem, nRune}, {nGem, nRune, nJewel}, std::vector<int>(4, nJewel)}) {
        D2UnitStrc* const p = MakeItem(pGame, nBase, a.size() == 3 ? QUALITY_UNIQUE : QUALITY_NORMAL, 90);
        if (!p || !Fill(pGame, p, 4, a) || !Keep(pGame, pPlayer, p))
            return -1;
    }
    return 1;
}
inline int64_t Personalized(::SGAMEDATA* pGame, const Args& t) {
    for (const eD2ItemQuality e : {QUALITY_LOW, QUALITY_NORMAL, QUALITY_SUPERIOR, QUALITY_MAGIC, QUALITY_SET, QUALITY_RARE, QUALITY_UNIQUE, QUALITY_CRAFTED}) {
        D2UnitStrc* const p = MakeKind(pGame, kHelm, e, 90, e % 2 ? 4 : 0);
        It::EditItemDataItemFlag(p, ITEMFLAG_PLAYERNAME, 1);
        It::SetPlayerName(p, (char*)(e % 2 ? "Abcdefghijklmno" : "Ab"));
        if (!Keep(pGame, PlayerOf(pGame, t.sz), p))
            return -1;
    }
    return 1;
}
// Ears of every player in the game.
inline int64_t Ears(::SGAMEDATA* pGame, const Args& t) {
    for (D2ClientStrc* pClient = pGame->pClient; pClient; pClient = pClient->pNext) {
        D2UnitStrc* const pOf = Clients::ClientGetControlUnit(pClient, 0);
        if (pOf && !Keep(pGame, PlayerOf(pGame, t.sz), Drop::CreateFromTemplate(pOf, ClassOf("ear "), pGame, 4, QUALITY_NORMAL, 1, 1, Stats::StatsGetCurrentStat(pOf, UNITSTAT_level, 0), 0, 0, 0)))
            return -1;
    }
    return 1;
}
// The table's quest items, a[0] of them left out.
inline int64_t QuestItems(::SGAMEDATA* pGame, const Args& t) {
    int n = 0, nLeftOut = int(t.a[0]);
    for (int i = 0; const D2ItemsTxt* p = D2Common::DATATBLS::ItemTbls::ItemsGetLine(uint32_t(i)); i++)
        if (p->bQuest && nLeftOut-- <= 0)
            n += Keep(pGame, PlayerOf(pGame, t.sz), MakeItem(pGame, i, i % 2 ? QUALITY_NORMAL : QUALITY_UNIQUE, 90));
    fprintf(stderr, "    %d quest items\n", n);
    return 1;
}
inline int64_t Quivers(::SGAMEDATA* pGame, const Args& t) {
    D2UnitStrc* const pPlayer = PlayerOf(pGame, t.sz);
    const auto Full = [&](int nType, eD2ItemQuality e) {
        D2UnitStrc* const p = MakeKind(pGame, nType, e, 90);
        Stats::SetUnitStat(p, UNITSTAT_quantity, It::GetMaxStack(p), 0);
        return p;
    };
    TakeOff(pGame, pPlayer, BODYLOC_R_ARM), TakeOff(pGame, pPlayer, BODYLOC_L_ARM);
    const bool ab[] = {Wear(pGame, pPlayer, MakeKind(pGame, kBow), BODYLOC_R_ARM), Wear(pGame, pPlayer, Full(kBowQuiver, QUALITY_NORMAL), BODYLOC_L_ARM),
                       Wear(pGame, pPlayer, MakeKind(pGame, kCrossbow), BODYLOC_SWAPPED_R_ARM), Wear(pGame, pPlayer, Full(kCrossbowQuiver, QUALITY_NORMAL), BODYLOC_SWAPPED_L_ARM),
                       Keep(pGame, pPlayer, Full(kJavelin, QUALITY_NORMAL)), Keep(pGame, pPlayer, Full(kBook, QUALITY_NORMAL))};
    for (const bool b : ab)
        fprintf(stderr, " %d", b);
    fputs(" quivers\n", stderr);
    return std::find(std::begin(ab), std::end(ab), false) == std::end(ab) ? 1 : -1;
}
inline int64_t FullBelt(::SGAMEDATA* pGame, const Args& t) {
    D2UnitStrc* const pPlayer = PlayerOf(pGame, t.sz);
    if (!Wear(pGame, pPlayer, MakeKind(pGame, kBelt), BODYLOC_BELT))
        return -1;
    int n = 0;
    for (int i = 0; i < 16; i++) {
        D2UnitStrc* const p = MakeKind(pGame, std::array<int, 4>{kHealing, kMana, kRejuvenation, kHealing}[size_t(i % 4)]);
        BOOL bBad = 0;
        if (Mode::TryPlaceInBelt(pGame, pPlayer, UnitGetId(p), uint32_t(i), 0, &bBad))
            n++;
        else
            Free(pGame, p);
    }
    return n >= 12 ? 1 : -1;  // four were there from the start
}

// Made by the cube: a[0] 0 a rare helm goes up a kind, 1 the same with an axe, 2 an armor gets sockets. The recipes are the original game's.
inline int64_t Cube(::SGAMEDATA* pGame, const Args& t) {
    if (!HasIronGolem())
        return kNotInThisGame;  // Median XL
    static constexpr const char* kaszWith[3][3] = {{"r08 ", "r10 ", "gpv "}, {"r09 ", "r11 ", "gpb "}, {"r07 ", "r10 ", "gpy "}};
    D2UnitStrc *const pPlayer = PlayerOf(pGame, t.sz), *const pBox = MakeItem(pGame, ClassOf("box "));
    const auto New = [&] { return MakeItem(pGame, ClassOf(t.a[0] == 0 ? "cap " : t.a[0] == 1 ? "hax " : "qui "), t.a[0] == 2 ? QUALITY_NORMAL : QUALITY_RARE, 60); };
    D2UnitStrc* p = New();
    for (; p && t.a[0] == 2 && It::GetSocketsCount(p) > 0; p = New())  // the recipe takes only one without sockets
        Free(pGame, p);
    if (!Keep(pGame, pPlayer, pBox) || !PutAway(pGame, pPlayer, p, INVPAGE_CUBE))
        return -1;
    for (const char* szCode : kaszWith[t.a[0]])
        if (!PutAway(pGame, pPlayer, MakeItem(pGame, ClassOf(szCode)), INVPAGE_CUBE))
            return -1;
    const int nBefore = UnitGetClass(p);
    SUnit::SetInteractInfo(pPlayer, UNIT_ITEM, UnitGetId(pBox));
    D2Game::PLAYER::PlayerTrade::ClickButton(pGame, pPlayer, 0x18, 0);
    SUnit::ClearInteractInfo(pPlayer);
    int n = 0;
    bool bRight = false;
    for (D2UnitStrc* pIn = Inv::GetFirstItem(pPlayer->pInventory); pIn; pIn = Inv::GetNextItem(pIn))
        if (It::GetContainingInventoryPage(pIn) == INVPAGE_CUBE) {
            n++;
            bRight = t.a[0] == 2 ? It::GetSocketsCount(pIn) > 0 : UnitGetClass(pIn) != nBefore;
        }
    return n == 1 && bRight ? 1 : -1;
}

// ---- the character ----

inline int64_t Gold(::SGAMEDATA* pGame, const Args& t) {
    D2UnitStrc* const p = PlayerOf(pGame, t.sz);
    LevelTo(p, int(t.a[0]));
    Stats::SetUnitStat(p, UNITSTAT_gold, D2Common::Units::GetInventoryGoldLimit(p), 0);
    Stats::SetUnitStat(p, UNITSTAT_goldbank, int(D2Common::Units::GetStashGoldLimit(p)), 0);
    return 1;
}
// As high as it goes: level, experience, points spent and not spent, skills.
inline int64_t Highest(::SGAMEDATA* pGame, const Args& t) {
    D2UnitStrc* const p = PlayerOf(pGame, t.sz);
    const int nClass = UnitGetClass(p);
    LevelTo(p, D2Common::DATATBLS::DataTbls::ExperienceGetMaxLevel(nClass));
    for (const eD2UnitStat e : {UNITSTAT_strength, UNITSTAT_energy, UNITSTAT_dexterity, UNITSTAT_vitality})
        Stats::SetUnitStat(p, e, t.a[0] ? 1023 : 505, 0);
    Stats::SetUnitStat(p, UNITSTAT_statpts, t.a[0] ? 1023 : 505, 0);
    Stats::SetUnitStat(p, UNITSTAT_newskills, t.a[0] ? 255 : 110, 0);
    for (int i = 0; t.a[0] && i < D2Common::Skills::AmountOfSkillsByClassId(uint32_t(nClass)); i++) {
        const eD2Skills eSkill = D2Common::Skills::GetClassSkillByIndex(uint32_t(nClass), i);
        const int nMost = D2Common::ITEMS::Items::sgptDataTable->pTxtSkills[eSkill].maxlvl;
        D2Game::SKILLS::SkillsServer::SetSkill(p, eSkill, nMost > 0 ? nMost : 20, 1);
    }
    return 1;
}
inline int64_t Points(::SGAMEDATA* pGame, const Args& t) {
    for (int i = 0; i < 5; i++)
        D2Game::UNIT::SUnitMsg::PlayerStatsLevelUp(pGame, PlayerOf(pGame, t.sz));
    return 1;
}
inline int64_t WaypointsAndQuests(::SGAMEDATA* pGame, const Args& t) {
    D2UnitDataPlayerStrc* const p = D2Common::Units::GetPlayerData(PlayerOf(pGame, t.sz));
    for (int i = 0; i < 3; i++) {
        for (uint16_t n = 0; n < 39; n++)
            D2Common::Waypoints::EnableWaypoint(p->pWaypoint[i], n);
        for (uint32_t nQuest = 0; nQuest <= 41; nQuest++)
            for (uint32_t nState = 0; nState < 16; nState++)
                if (t.a[0] == 16 || nState == uint32_t(t.a[0]))
                    D2Common::QuestRecord::SetQuestState(p->pQuestRecord[i], eD2Quests(nQuest), eD2QuestState(nState));
    }
    return 1;
}
// All sixteen on skills that come from an item, both hands too; a[0]: then the item goes.
inline int64_t Hotkeys(::SGAMEDATA* pGame, const Args& t) {
    D2UnitStrc *const p = PlayerOf(pGame, t.sz), *const pBook = MakeKind(pGame, kBook), *const pCharm = MakeKind(pGame, kBook);
    if (!Keep(pGame, p, pBook) || !Keep(pGame, p, pCharm))
        return -1;
    for (int i = 0; i < 16; i++)
        D2Game::PLAYER::Player::SetHotkey(pGame, p, i, uint16_t(i % 3 ? SKILL_BookofTownportal : SKILL_BookofIdentify), i & 1, int32_t(UnitGetId(i % 3 ? pBook : pCharm)));
    D2Game::SKILLS::SkillsServer::SelectSkill(p, 0, SKILL_BookofTownportal, int32_t(UnitGetId(pBook)));
    if (t.a[0]) {
        Inv::RemoveItemFromInventory(pBook);
        Free(pGame, pBook);
    }
    return 1;
}
inline int64_t Swapped(::SGAMEDATA* pGame, const Args& t) {
    D2UnitStrc* const p = PlayerOf(pGame, t.sz);
    if (!Wear(pGame, p, MakeKind(pGame, kAxe), BODYLOC_SWAPPED_R_ARM) || !Wear(pGame, p, MakeKind(pGame, kShield), BODYLOC_SWAPPED_L_ARM))
        return -1;
    BOOL bDone = 0;
    return Mode::WeaponSwap(pGame, p, &bDone) ? 1 : -1;
}

// ---- death ----

inline int64_t Dress(::SGAMEDATA* pGame, const Args& t) {
    D2UnitStrc* const p = PlayerOf(pGame, t.sz);
    return Wear(pGame, p, MakeKind(pGame, kHelm, QUALITY_RARE, 20), BODYLOC_HEAD) && Wear(pGame, p, MakeKind(pGame, kTorso, QUALITY_MAGIC, 20), BODYLOC_TORSO) &&
                   Wear(pGame, p, MakeKind(pGame, kRing, QUALITY_MAGIC, 20), BODYLOC_R_RING) && Wear(pGame, p, MakeKind(pGame, kAxe), BODYLOC_SWAPPED_R_ARM)
               ? 1
               : -1;
}
inline int64_t Die(::SGAMEDATA* pGame, const Args& t) {
    D2UnitStrc* const p = PlayerOf(pGame, t.sz);
    return D2Game::PLAYER::PlayerModes::PlrModesDeath(pGame, p, 0, nullptr), 1;
}
inline int64_t IsDead(::SGAMEDATA* pGame, const Args& t) {
    D2UnitStrc* const p = PlayerOf(pGame, t.sz);
    if (!p)
        return -1;  // their game has ended by itself: it got a save that it refuses
    return UnitGetMode(p) == eD2PlayerAnimMode_ns::Dead;
}
inline int64_t Back(::SGAMEDATA* pGame, const Args& t) {
    uint8_t nBack = 0x41;
    return D2Game::PLAYER::PlayerMsg::ReceiveResurrect(pGame, PlayerOf(pGame, t.sz), reinterpret_cast<D2CCmdRestartStrc*>(&nBack), 1) == SERVERSTATUS_OK ? 1 : -1;
}
inline int64_t IsUp(::SGAMEDATA* pGame, const Args& t) { return UnitGetMode(PlayerOf(pGame, t.sz)) != eD2PlayerAnimMode_ns::Dead; }
// How many things lie in the bodies of this player.
inline int InBodies(::SGAMEDATA* pGame, D2UnitStrc* pPlayer, D2UnitStrc** ppBody = nullptr) {
    int n = 0;
    for (D2CorpseStrc* t = Inv::GetCorpse(pPlayer->pInventory); t; t = Inv::GetNextCorpse(t))
        if (D2UnitStrc* const p = SUnit::FindUnitFromTable(pGame, UNIT_PLAYER, uint32_t(Inv::RoomCorpseGetGUID(t)))) {
            n += int(Inv::ItemItemsInItem(p->pInventory));
            if (ppBody)
                *ppBody = p;
        }
    return n;
}
// The host takes what is in the body, with leave to do so; a[0]: with one free place in the bag, so that something stays.
inline int64_t Loot(::SGAMEDATA* pGame, const Args& t) {
    D2UnitStrc *const pDead = PlayerOf(pGame, t.sz), *const pHost = PlayerOf(pGame, "Aldric");
    for (D2UnitStrc *p = Inv::GetFirstItem(pHost->pInventory), *pNext; p; p = pNext) {
        pNext = Inv::GetNextItem(p);
        Inv::RemoveItemFromInventory(p);
        Free(pGame, p);
    }
    for (D2UnitStrc *pLast = nullptr, *p; t.a[0] != 0; pLast = p) {
        p = MakeKind(pGame, kRing);
        if (PutAway(pGame, pHost, p))
            continue;
        Free(pGame, p);
        Inv::RemoveItemFromInventory(pLast);
        Free(pGame, pLast);
        break;
    }
    D2UnitStrc* pBody = nullptr;
    const int nBefore = InBodies(pGame, pDead, &pBody);
    D2Game::UNIT::PlayerList::AddBothWays(pGame, pDead, pHost);
    D2Game::UNIT::PlayerList::SendRelationshipStatus(pGame, pDead, pHost, 1, 1);
    if (!pBody)
        return -1;
    D2Game::PLAYER::PlayerModes::PlrModesPickupCorpse(pGame, pHost, pBody);
    const int nAfter = InBodies(pGame, pDead);
    fprintf(stderr, "    in the body: %d, then %d\n", nBefore, nAfter);
    return nAfter < nBefore && (nAfter > 0) == (t.a[0] != 0) ? 1 : -1;
}

// ---- golem and mercenary ----

inline D2UnitStrc* GolemOf(::SGAMEDATA* pGame, D2UnitStrc* p) { return Pets::GetUnitPetByTypeId(pGame, p, PETTYPE_golem, 1); }
inline void TellGolem(::SGAMEDATA* pGame, D2UnitStrc* p) { fprintf(stderr, "    the golem is %s\n", GolemOf(pGame, p) ? "still there" : "gone"); }
// An axe on the ground becomes one; a[0]: one with filled sockets.
inline int64_t MakeGolem(::SGAMEDATA* pGame, const Args& t) {
    D2UnitStrc* const pPlayer = PlayerOf(pGame, t.sz);
    D2SkillStrc* const pSkill = D2Common::Skills::GetSkillByEnum(pPlayer, SKILL_IronGolem);
    if (!pSkill)
        return 0;  // the head's comes with the next step
    D2UnitStrc* const p = MakeItem(pGame, Kind(kSword, t.a[0] ? 3 : 0, true), t.a[0] ? QUALITY_NORMAL : QUALITY_MAGIC, 20);
    if (!p || (t.a[0] && !Fill(pGame, p, 3, {Kind(kRune), Kind(kJewel), Kind(kGem)})))
        return -1;
    POINT tPlayer, tSpot;
    D2Common::Units::GetCoords(pPlayer, &tPlayer);
    D2RoomStrc* const pRoom = Drop::FindBestSpotToSpawnItem(D2Common::Units::UnitGetRoom(pPlayer), &tPlayer, &tSpot, 1, 1);
    D2Common::Units::ChangeAnimMode(p, eD2ItemAnimMode_ns::Ground);
    Drop::DropItem(pGame, nullptr, p, pRoom, int32_t(tSpot.x), int32_t(tSpot.y));
    D2Common::Units::ChangeAnimMode(p, eD2ItemAnimMode_ns::Ground);
    D2Common::Units::SetTargetUnitForPlayerOrMonster(pPlayer, p);
    D2Common::Units::SetCurrentSkill(pPlayer, pSkill);
    const int nLevel = D2Common::Skills::GetSkillLevel(pPlayer, pSkill, 1);
    const bool b = D2Game::SKILLS::SkillNec::SrvDoFuncIronGolem(pGame, pPlayer, SKILL_IronGolem, nLevel);
    D2UnitStrc* const pGolem = GolemOf(pGame, pPlayer);
    return b && pGolem && pGolem->pInventory && Inv::GetFirstItem(pGolem->pInventory) ? 1 : -1;
}
inline int64_t OwnGolemPoint(::SGAMEDATA* pGame, const Args& t) {
    if (!HasIronGolem())
        return kNotInThisGame;
    return D2Game::SKILLS::SkillsServer::SetSkill(PlayerOf(pGame, t.sz), SKILL_IronGolem, 1, 1), 1;
}
// A head whose own properties give the skill, in the left hand.
inline int64_t GolemHead(::SGAMEDATA* pGame, const Args& t) {
    if (!HasIronGolem())
        return kNotInThisGame;
    for (int i = 0; i < 20000; i++) {
        D2UnitStrc* const p = MakeKind(pGame, kHead, QUALITY_NORMAL, 90);
        if (p && Stats::StatsGetCurrentStat(p, UNITSTAT_item_singleskill, SKILL_IronGolem) > 0)
            return Wear(pGame, PlayerOf(pGame, t.sz), p, BODYLOC_L_ARM) ? 1 : -1;
        if (p)
            Free(pGame, p);
    }
    return -1;
}
inline int64_t HeadToOtherHands(::SGAMEDATA* pGame, const Args& t) {
    BOOL bDone = 0;
    return Mode::WeaponSwap(pGame, PlayerOf(pGame, t.sz), &bDone) ? (TellGolem(pGame, PlayerOf(pGame, t.sz)), 1) : -1;
}
inline int64_t HeadOff(::SGAMEDATA* pGame, const Args& t) {
    D2UnitStrc *const pPlayer = PlayerOf(pGame, t.sz), *const p = Inv::GetItemByGridOffset(pPlayer->pInventory, BODYLOC_L_ARM);
    uint32_t nBad = 0;
    return p && Mode::TakeItemFromBodyLoc(pGame, pPlayer, BODYLOC_L_ARM, 0, &nBad) ? (TellGolem(pGame, pPlayer), 1) : -1;
}
// What Akara does.
inline int64_t Respec(::SGAMEDATA* pGame, const Args& t) {
    D2UnitStrc* const p = PlayerOf(pGame, t.sz);
    D2Game::SKILLS::SkillsServer::ClearSkills(pGame, p);
    D2Game::UNIT::SUnitMsg::ClearStats(pGame, p);
    return TellGolem(pGame, p), 1;
}
// a[0]: who sells them.
inline int64_t Hire(::SGAMEDATA* pGame, const Args& t) {
    D2UnitStrc* const p = PlayerOf(pGame, t.sz);
    int nIndex = 0;
    D2GameNpcStrc* const pNpc = D2Game::UNIT::sunitproxy::GetGameNpcbyClassId(pGame, int32_t(t.a[0]), &nIndex);
    if (!pNpc)
        return -1;
    D2Game::UNIT::SUNITNPC::InitNpcInventory(pGame, int32_t(t.a[0]), pNpc);
    D2Game::UNIT::SUNITNPC::HireMercFromNpc(pGame, p, int32_t(t.a[0]));
    return Pets::GetUnitPetByTypeId(pGame, p, PETTYPE_hireable, 1) ? 1 : -1;
}
inline int64_t DressMercenary(::SGAMEDATA* pGame, const Args& t) {
    D2UnitStrc* const p = Pets::GetUnitPetByTypeId(pGame, PlayerOf(pGame, t.sz), PETTYPE_hireable, 1);
    if (p && !p->pInventory)
        Inv::CreatePlayerInventory(nullptr, p);
    const bool a = Wear(pGame, p, MakeKind(pGame, kHelm, QUALITY_UNIQUE, 90), BODYLOC_HEAD), b = Wear(pGame, p, MakeKind(pGame, kTorso, QUALITY_SET, 90, 4), BODYLOC_TORSO);
    return a && b ? 1 : -1;
}
inline int64_t KillMercenary(::SGAMEDATA* pGame, const Args& t) {
    D2UnitStrc* const p = Pets::GetUnitPetByTypeId(pGame, PlayerOf(pGame, t.sz), PETTYPE_hireable, 1);
    return p ? (D2Game::UNIT::SUnitDmg::KillMonster(pGame, p, nullptr, 0), 1) : -1;
}

// ---- the check ----

// 1: taken. The save goes to taken.d2s in the host's folder.
inline int64_t Verdict(::SGAMEDATA* pGame, const Args& t) {
    Shared::Pair tPair;
    StashWire::Text eText;
    if (!Shared::TakePair(pGame, PlayerOf(pGame, t.sz), &tPair, &eText))
        return -1;
    WriteAll(std::string(getenv("D2_INSTALL_DIR")) + "/taken.d2s", tPair.aCharacter);
    Win32Posix::Check::SaveFacts tFacts;
    Win32Posix::Check::Fault tFault{};
    if (CheckSave(tPair.aCharacter.data(), tPair.aCharacter.size(), *Wifi::Tables(), Win32Posix::Check::Way::ComesBack, &tFacts, &tFault))
        return 1;
    fprintf(stderr, "    REFUSED: \"%s\" at 0x%zx of 0x%zx\n", tFault.szRule, tFault.nAt, tPair.aCharacter.size());
    return 0;
}
// p is in the bag for a moment. False: the check doesn't take the save.
inline bool IsTaken(::SGAMEDATA* pGame, D2UnitStrc* pPlayer, D2UnitStrc* p, const char* szWhat, int n) {
    if (!PutAway(pGame, pPlayer, p) && !PutAway(pGame, pPlayer, p, INVPAGE_STASH))
        return Free(pGame, p), true;
    Shared::Pair tPair;
    StashWire::Text eText;
    Win32Posix::Check::SaveFacts tFacts;
    Win32Posix::Check::Fault tFault{};
    const bool b = Shared::TakePair(pGame, pPlayer, &tPair, &eText) && CheckSave(tPair.aCharacter.data(), tPair.aCharacter.size(), *Wifi::Tables(), Win32Posix::Check::Way::ComesBack, &tFacts, &tFault);
    if (!b)
        fprintf(stderr, "    REFUSED: %s, %d: \"%s\"\n", szWhat, n, tFault.szRule);
    Check(b, "every item is taken", __LINE__);
    Inv::RemoveItemFromInventory(p);
    Free(pGame, p);
    return b;
}
inline void EveryRuneWord(::SGAMEDATA* pGame, D2UnitStrc* pPlayer) {
    int n = 0;
    for (size_t i = 0; i < Rows().aRunes.size(); i++)
        if (D2UnitStrc* const p = MakeRuneWord(pGame, i, 0))
            n += IsTaken(pGame, pPlayer, p, "rune word", int(i));
    fprintf(stderr, "    %d of %zu rune words\n", n, Rows().aRunes.size());
}
// Every item there is, in the bag alone, in all qualities: only the check. Not "0sc", which the game can't make without a cheat: nothing drops or gives it. From number a[0] on; the next one to look at, or -1 at the end.
inline int64_t EveryItem(::SGAMEDATA* pGame, const Args& t) {
    D2UnitStrc* const pPlayer = PlayerOf(pGame, t.sz);
    const auto tEnd = Clock::now() + std::chrono::seconds(5);
    int64_t i = t.a[0];
    for (; Clock::now() < tEnd; i++) {
        const int nClassId = int(i / 10);
        const uint32_t eQuality = uint32_t(i % 10);
        const D2ItemsTxt* const pRow = D2Common::DATATBLS::ItemTbls::ItemsGetLine(uint32_t(nClassId));
        if (!pRow)
            return EveryRuneWord(pGame, pPlayer), -1;
        if (memcmp(&pRow->dwCode, "0sc ", 4) == 0 || eQuality < QUALITY_LOW || eQuality > QUALITY_CRAFTED)
            continue;
        D2UnitStrc* const p = MakeAny(pGame, nClassId, eQuality, 90, nClassId % 2 ? 4 : 0);
        if (!p)
            continue;
        IsTaken(pGame, pPlayer, p, std::string(reinterpret_cast<const char*>(&pRow->dwCode), 4).c_str(), int(eQuality));
    }
    return i;
}

// Of a save, without what changes by itself: the parts between and behind the header's times, hit points and the like, and a body's place.
struct Parts {
    std::string sHeader, sRecords, sSkills, sItems;
};
inline bool Split(const Bytes& a, size_t nSkills, Parts* pt) {
    constexpr size_t kStats = 0x14F + 0x12A + 0x50 + 0x34;
    if (a.size() < kStats + 2)
        return false;
    const auto Part = [&](size_t nFrom, size_t nTo) { return std::string(a.begin() + long(nFrom), a.begin() + long(nTo)); };
    pt->sHeader = Part(0x24, 0x2C) + Part(0x38, 0x88) + Part(0xA8, 0xAB) + Part(0xB3, 0xC3);
    pt->sRecords = Part(0x14F, 0x14F + 0x12A + 0x50);
    for (size_t n = kStats + 2; n + 4 + nSkills <= a.size(); n++)
        if (a[n] == 'i' && a[n + 1] == 'f' && a[n + 2 + nSkills] == 'J' && a[n + 3 + nSkills] == 'M') {
            pt->sSkills = Part(n, n + 2 + nSkills);
            pt->sItems = Part(n + 2 + nSkills, a.size());
            for (size_t i = 0; i + 18 < pt->sItems.size(); i++)
                if (memcmp(&pt->sItems[i], "JM\1\0", 4) == 0 && memcmp(&pt->sItems[i + 16], "JM", 2) == 0)
                    memset(&pt->sItems[i + 4], 0, 12);  // where the body lies
            for (size_t i = 0; i + 8 < pt->sItems.size(); i++)
                if (pt->sItems[i] == 'J' && pt->sItems[i + 1] == 'M') {
                    pt->sItems[i + 2] &= ~0xE1, pt->sItems[i + 3] &= ~0x60;  // just put on, in the other hands, made, or not usable any more: until it is loaded
                    if ((uint8_t(pt->sItems[i + 7]) >> 2 & 7) == eD2ItemAnimMode_ns::Cursor)
                        pt->sItems[i + 7] &= ~0xE0, pt->sItems[i + 8] &= ~1;  // where it was worn before: means nothing on the pointer
                }
            return true;
        }
    return false;
}
inline bool Same(const char* szState, const Bytes& a, const Bytes& b, bool bRecords = true) {
    Parts tA, tB;
    const size_t nSkills = a.size() > 0x2A ? a[0x2A] : 0;
    if (!Split(a, nSkills, &tA) || !Split(b, nSkills, &tB))
        return fprintf(stderr, "    %s: can't be split\n", szState), false;
    bool bSame = true;
    const auto Look = [&](const char* szPart, const std::string& s, const std::string& t) {
        size_t n = 0;
        while (n < s.size() && n < t.size() && s[n] == t[n])
            n++;
        if (n == s.size() && n == t.size())
            return;
        fprintf(stderr, "    %s: %s differ from byte %zu on, %zu and %zu bytes, %02x %02x\n", szState, szPart, n, s.size(), t.size(), uint8_t(s[n]), uint8_t(t[n]));
        bSame = false;
    };
    Look("headers", tA.sHeader, tB.sHeader);
    if (bRecords)
        Look("quests and waypoints", tA.sRecords, tB.sRecords);
    Look("skills", tA.sSkills, tB.sSkills);
    Look("items", tA.sItems, tB.sItems);
    return bSame;
}

struct Step {
    OnServerFn fn;
    int64_t n = 0;
};
struct State {
    const char* szName;
    uint8_t nClass;
    std::vector<Step> aSteps;
    bool bRecords = true;  // false: the game puts quests in order when it loads
    bool bLoads = true;  // a dead hardcore character comes home, but into no game any more
    bool bCut = false;   // the connection goes while they are in it, and the save is fetched
};
inline const std::vector<Step> kDeath = {{Dress}, {Die}, {IsDead}};
template <class T> std::vector<T> operator+(std::vector<T> a, const std::vector<T>& b) {
    a.insert(a.end(), b.begin(), b.end());
    return a;
}

inline std::vector<State> All() {
    const std::vector<State> aEverywhere = {
        {"nothing yet", 1, {}},
        {"item on the pointer", 0, {{OnPointer}}},
        {"qualities", 3, {{Qualities}}},
        {"sockets", 3, {{Sockets}}},
        {"quest items", 1, {{QuestItems}}},
        {"ears", 0, {{Ears}}},
        {"quivers", 0, {{Quivers}}},
        {"belt", 1, {{FullBelt}}},
        {"gold at level 1", 1, {{Gold, 1}}},
        {"gold at level 99", 1, {{Gold, 99}}},
        {"points", 4, {{Points}}},
        {"highest", 2, {{Highest}}},
        {"no quest state", 1, {{WaypointsAndQuests, 17}}},
        {"every waypoint and quest state", 1, {{WaypointsAndQuests, 16}}, false},
        {"hotkeys on items", 1, {{Hotkeys}}},
        {"hotkeys on an item that is gone", 1, {{Hotkeys, 1}}},
        {"scout", 3, {{Hire, 0x96}}},
    };
    if (Plays("classic"))
        return aEverywhere + std::vector<State>{{"dead", 4, kDeath}};
    const std::vector<State> aHardcore = {
        {"dead", 4, kDeath, true, false},
        {"dead, cut off", 4, kDeath, true, false, true},
        {"dead, item on the pointer", 4, std::vector<Step>{{OnPointer}} + kDeath, true, false},
        {"dead, body emptied in part", 4, kDeath + std::vector<Step>{{Loot, 1}}, true, false},
        {"dead, body emptied", 4, kDeath + std::vector<Step>{{Loot, 0}}, true, false},
    };
    if (Plays("hardcore"))
        return aHardcore + std::vector<State>{{"nothing yet", 1, {}}, {"ears", 0, {{Ears}}}, {"mercenary dead", 3, {{Hire, 0x96}, {DressMercenary}, {KillMercenary}}}};
    const std::vector<Step> kBack = kDeath + std::vector<Step>{{Back}, {IsUp}};
    return aEverywhere + std::vector<State>{
        {"qualities, ethereal", 3, {{Qualities, 1}}},
        {"personalized", 3, {{Personalized}}},
        {"made by the cube", 1, {{Cube, 0}}},
        {"made by the cube, a weapon", 1, {{Cube, 1}}},
        {"made by the cube, sockets", 1, {{Cube, 2}}},
        {"rune words, first part", 3, {{RuneWords, 0}}},
        {"rune words, second part", 3, {{RuneWords, 1}}},
        {"rune words, third part", 3, {{RuneWords, 2}}},
        {"quest items, second part", 1, {{QuestItems, 20}}},
        {"highest, as far as the save goes", 2, {{Highest, 1}}},
        {"weapons swapped", 4, {{Swapped}}},
        {"dead", 4, kDeath},
        {"dead, item on the pointer", 4, std::vector<Step>{{OnPointer}} + kDeath},
        {"one body", 4, kBack},
        {"three bodies", 4, kBack + kBack + kBack},
        {"body emptied in part", 4, kBack + std::vector<Step>{{Loot, 1}}},
        {"body emptied", 4, kBack + std::vector<Step>{{Loot, 0}}},
        {"golem by own points", 2, {{OwnGolemPoint}, {MakeGolem}}},
        {"golem of an item with sockets", 2, {{OwnGolemPoint}, {MakeGolem, 1}}},
        {"golem by a head", 2, {{Highest}, {GolemHead}, {MakeGolem}}},
        {"golem by a head that is off now", 2, {{Highest}, {GolemHead}, {MakeGolem}, {HeadOff}}},
        {"golem by a head in the other hands now", 2, {{Highest}, {GolemHead}, {MakeGolem}, {HeadToOtherHands}}},
        {"respec with a golem", 2, {{OwnGolemPoint}, {MakeGolem}, {Respec}}},
        {"respec with a golem and a head", 2, {{Highest}, {GolemHead}, {OwnGolemPoint}, {MakeGolem}, {Respec}}},
        {"scout with items", 3, {{Hire, 0x96}, {DressMercenary}}},
        {"scout dead", 3, {{Hire, 0x96}, {DressMercenary}, {KillMercenary}}},
        {"desert mercenary", 3, {{Hire, 0xC6}, {DressMercenary}}},
        {"iron wolf", 3, {{Hire, 0xFC}, {DressMercenary}}},
        {"barbarian", 3, {{Hire, 0x203}, {DressMercenary}}},
    };
}

// Part nPart of nParts, so that they can run side by side.
inline void Run(const char* szGame, size_t nPart, size_t nParts) {
    setenv("BED_GAME", szGame, 1);
    Phone tHost("Aldric", true);
    tHost.Start();
    NEED(tHost.Host(false));
    const std::vector<State> aStates = All();
    std::unique_ptr<Phone> pNext;
    size_t nDone = 0;
    for (size_t i = nPart; i < aStates.size(); i += nParts) {
        const auto New = [](size_t n) { return std::make_unique<Phone>(std::string("S") + char('a' + n / 26) + char('a' + n % 26), false, All()[n].nClass); };
        const State& t = aStates[i];
        const std::unique_ptr<Phone> p = pNext ? std::move(pNext) : New(i);
        if (i + nParts < aStates.size())
            (pNext = New(i + nParts))->Start();  // loads meanwhile
        const int nBefore = g_nFailures;
        fprintf(stderr, "  %s\n", t.szName);
        const auto CutAndFetch = [&] {
            p->Kill();
            CHECK(Soon([&] { return tHost.OnServer([](::SGAMEDATA* pGame, const Args& t) -> int64_t { return PlayerOf(pGame, t.sz) == nullptr; }, 0, 0, 0, 0, p->Name()) == 1; }, 40000));
            const int64_t n = p->Collect(tHost);
            if (n < 1)
                fprintf(stderr, "    fetched: %d %s\n", int(n), p->Last().szWhy);
            CHECK(n >= 1);  // 2: the last game's note is there too when the host's word for it was cut off
        };
        const auto Do = [&] {
            CHECK(p->Join(tHost, false));
            for (const Step& tStep : t.aSteps) {
                int64_t n = 0;
                const bool bDone = Soon([&] { return (n = tHost.OnServer(tStep.fn, tStep.n, 0, 0, 0, p->Name())) != 0; });
                if (n == kNotInThisGame)
                    return void(fprintf(stderr, "    not in this game\n"));
                if (!bDone || n < 0) {
                    fprintf(stderr, "    step %d of %d; the game has %s\n", int(&tStep - t.aSteps.data()) + 1, int(t.aSteps.size()), p->Look().bEnded ? "ended" : "not ended");
                    return CHECK(!"the state can't be made");
                }
            }
            CHECK(tHost.OnServer(Verdict, 0, 0, 0, 0, p->Name()) == 1);
            const Bytes aTaken = ReadAll(g_sFolder + "/Aldric/taken.d2s");
            if (t.bCut) {
                CutAndFetch();
            } else {
                const Wifi::SaveState e = p->Leave();
                if (e != Wifi::SaveState::Written)
                    fprintf(stderr, "    the save is %d\n", int(e));
                CHECK(e == Wifi::SaveState::Written);
            }
            CHECK(Same("at home", aTaken, ReadAll(p->CharacterFile())));
            p->Kill();
            const bool bIn = p->Join(tHost, false);
            CHECK(bIn == t.bLoads);
            if (!bIn)
                return;
            CHECK(tHost.OnServer(Verdict, 0, 0, 0, 0, p->Name()) == 1);
            const Bytes aAgain = ReadAll(g_sFolder + "/Aldric/taken.d2s");
            CHECK(Same("loaded again", aTaken, aAgain, t.bRecords));
            CutAndFetch();
            CHECK(Same("fetched", aAgain, ReadAll(p->CharacterFile())));
        };
        Do();
        if (g_nFailures != nBefore) {
            fprintf(stderr, "  ^ %s\n", t.szName);
            std::error_code tError;
            std::filesystem::copy_file(g_sFolder + "/Aldric/taken.d2s", g_sFolder + "/state-" + std::to_string(i) + ".d2s", std::filesystem::copy_options::overwrite_existing, tError);
        }
        nDone++;
    }
    fprintf(stderr, "    %zu of %zu states\n", nDone, aStates.size());
    CHECK(tHost.End());
}
inline void EveryItemOnce() {
    Phone tHost("Aldric", true);
    NEED(tHost.Host(false));
    int64_t n = 0;
    for (int64_t nNow = 0; nNow >= 0; nNow = tHost.OnServer(EveryItem, nNow, 0, 0, 0, "Aldric"))
        n++;
    CHECK(tHost.OnServer([](::SGAMEDATA*, const Args&) -> int64_t { return g_nFailures; }) == 0);  // counted in the other process
    CHECK(n > 0);
    CHECK(tHost.End());
}

}  // namespace States

#endif
