// Which unit or place a skill or an interaction from the pad goes to.
#include "Source/D2Client/Input/PadGame.h"

#if !defined(_WIN32) && D2_BACKEND_POSIX

#include <algorithm>
#include <math.h>

#include "Source/D2Client/D2Client.globals.h"
#include "Source/D2Client/D2ClientRoot.h"
#include "Source/D2Client/Game/Game.h"
#include "Source/D2Client/Game/Roster.h"
#include "Source/D2Client/Game/RosterPets.h"
#include "Source/D2Client/Game/Select.h"
#include "Source/D2Client/Game/View.h"
#include "Source/D2Client/UI/Inv.h"
#include "Source/D2Client/UI/Path.h"
#include "Source/D2Client/UI/ShowItems.h"
#include "Source/D2Client/UI/ui.h"
#include "Source/D2Client/Unit/CUnit.h"
#include "Source/D2Client/Unit/Monster.h"
#include "Source/D2Client/Unit/Player.h"
#include "Source/D2Common/D2SkillStrc.h"
#include "Source/D2Common/D2SkillsTxt.h"
#include "Source/D2Common/D2UnitStrc.h"
#include "Source/D2Common/DataTbls/ItemStats.h"
#include "Source/D2Common/DataTbls/MonsterTbls.h"
#include "Source/D2Common/DataTbls/ObjectTbls.h"
#include "Source/D2Common/Dungeon/Dungeon.h"
#include "Source/D2Common/Items/Items.h"
#include "Source/D2Common/Skills/Skills.h"
#include "Source/D2Common/Units/Units.h"
#include "Source/D2Headers/D2UnitAccess.h"
#include "Source/D2Headers/d2_enums.h"

namespace D2Client::Input {

namespace {

// More than fit on a screen; the ones beyond are left out.
constexpr int kMaxCandidates = 256;
// What stops the character and its missiles, as the interaction code tests it: a wall or a closed door.
constexpr int32_t kBlocking = COLLIDE_WALL | COLLIDE_DOOR;
constexpr float kTurn = 6.2831853f;
// The skill table's cltstfunc for CltStFuncCheckTargetIsPetWithFlag, the start of Unsummon and of a mod's skills used on a pet.
constexpr int kStartsOnPet = 3;
// The skill table's srvdofunc for SrvDoFuncEnchant.
constexpr int kEnchants = 25;

struct CandidateList {
    Candidate aCandidates[kMaxCandidates];
    D2UnitStrc* apUnits[kMaxCandidates];
    int nCount = 0;
};

D2UnitStrc* GetPlayer() {
    D2UnitStrc* pPlayer = UNIT::Player::GetPlayerUnitUI();
    return pPlayer && D2Common::Units::UnitGetRoom(pPlayer) ? pPlayer : nullptr;
}

bool IsInTown(D2UnitStrc* pUnit) {
    return D2Common::DUNGEON::Dungeon::DrlgRoomIsRoomInTown(D2Common::Units::UnitGetRoom(pUnit));
}

// HitTestScreen's flag stays set on a unit that has left the screen, so the place is tested here.
bool IsOnScreen(D2UnitStrc* pUnit) {
    const int nX = D2Common::Units::GetScreenX(pUnit) - UI::Path::DrawGetWorldOffsetX();
    const int nY = D2Common::Units::GetScreenY(pUnit) - UI::Path::DrawGetWorldOffsetY();
    return nX >= 0 && nX < UI::ui::ScreenSizeX && nY >= 0 && nY < UI::Inv::ScreenSizeY;
}

Direction2 OffsetTo(D2UnitStrc* pPlayer, D2UnitStrc* pUnit) {
    return {static_cast<float>(D2Common::Units::GetXPosFromDynamicPathUnit(pUnit) - D2Common::Units::GetXPosFromDynamicPathUnit(pPlayer)),
            static_cast<float>(D2Common::Units::GetYPosFromDynamicPathUnit(pUnit) - D2Common::Units::GetYPosFromDynamicPathUnit(pPlayer))};
}

bool IsTownNpc(D2UnitStrc* pUnit) {
    const D2MonStatsTxt* pStats = D2Common::DATATBLS::MonsterTbls::MonStatsGetLine(UnitGetClass(pUnit));
    return pStats && (pStats->npc || pStats->interact);
}

bool IsEnemy(D2UnitStrc* pPlayer, D2UnitStrc* pUnit) {
    if (UnitGetType(pUnit) != UNIT_MONSTER && UnitGetType(pUnit) != UNIT_PLAYER) {
        return false;
    }
    if (!(pUnit->eUnitFlags & UNITFLAG_CANBEATTACKED) || UNIT::CUnit::IsActive(pUnit) || !UNIT::CUnit::CanInteractWith(pPlayer, pUnit)) {
        return false;
    }
    // Nothing hurts a unit that stands in the town, so a hostile player there is no enemy to someone outside.
    return !IsInTown(pUnit) && (UnitGetType(pUnit) == UNIT_PLAYER || !IsTownNpc(pUnit));
}

// Attract refuses bosses and monsters that are attracted already, as the server's CheckCorpseTarget tests it.
bool CanBeAttracted(D2UnitStrc* pMonster) {
    return UNIT::Monster::CanBeConverted(pMonster) && !D2Common::Stats::StatsEx::StatsGetAlignment(pMonster) && !D2Common::DATATBLS::ItemStats::StatsGetState(pMonster, STATE_uninterruptable);
}

// The record's SelectProc, which HitTestScreen asks too, but there of both hands' skills.
bool IsUsableCorpse(int nSelectProc, D2UnitStrc* pPlayer, D2UnitStrc* pUnit) {
    if (UnitGetType(pUnit) != UNIT_MONSTER) {
        return false;
    }
    switch (nSelectProc) {
        case 1:
            return SkillSelectProcIsSelectableCorpse2(pPlayer, pUnit);
        case 2:
            return SkillSelectProcIsCorpseConsumableBasic(pPlayer, pUnit);
        case 3:
            return SkillSelectProcIsConvertibleCorpse(pPlayer, pUnit);
        case 4:
            return SkillSelectProcIsCorpseValidForRevive(pPlayer, pUnit);
        case 5:
            return SkillSelectProcIsSelectableCorpse(pPlayer, pUnit);
        case 6:
            return SkillSelectProcCanReviveMonster(pPlayer, pUnit);
    }
    return false;
}

// Such a skill refuses the mercenary, ravens, traps and hydras.
bool CanStartOnPet(D2UnitStrc* pPet) {
    const auto* pTables = D2Common::ITEMS::Items::sgptDataTable;
    const int nPetType = GAME::RosterPets::GetSkillId(UnitGetId(pPet));
    return nPetType >= 0 && nPetType < pTables->nTxtPetTypeSize && pTables->pTxtPetType[nPetType].aFlagBytes[0] & Fog::BitBuffer::gadwBitMasks[3];
}

bool IsFriend(uint32_t nTargets, D2UnitStrc* pPlayer, D2UnitStrc* pUnit) {
    if (UnitGetType(pUnit) != UNIT_MONSTER && UnitGetType(pUnit) != UNIT_PLAYER || UNIT::CUnit::IsActive(pUnit)) {
        return false;
    }
    return (nTargets & kTargetPet && UNIT::CUnit::SkillIsTargetOwnedPet(pPlayer, pUnit)) || (nTargets & kTargetAlly && UNIT::CUnit::SkillIsTargetAlliedUnit(pPlayer, pUnit));
}

// Iron Golem takes what CltStFuncCheckTargetIsUnclaimedGroundItem does; Telekinesis picks up only what SrvDoFuncTelekenis lists.
bool IsUsableItem(int nSkillId, D2UnitStrc* pUnit) {
    if (UnitGetType(pUnit) != UNIT_ITEM) {
        return false;
    }
    if (nSkillId == SKILL_IronGolem) {
        return D2Common::ITEMS::Items::GetBitFieldAnd0x02(UnitGetClass(pUnit)) && UnitGetMode(pUnit) == eD2ItemAnimMode_ns::Ground &&
               D2Common::ITEMS::Items::CheckItemFlag(pUnit, ITEMFLAG_IDENTIFIED, 0, (char*)"Targeting.cpp") && !D2Common::Stats::StatsEx::SeverItemGetOwner(pUnit, nullptr);
    }
    if (nSkillId == SKILL_Telekinesis) {
        const auto eTypes = {ITEMTYPE_Scroll, ITEMTYPE_Gold, ITEMTYPE_MissilePotion, ITEMTYPE_Missile, ITEMTYPE_Potion, ITEMTYPE_Key};
        return std::any_of(eTypes.begin(), eTypes.end(), [&](auto eType) { return D2Common::ITEMS::Items::ITEMSIsA(pUnit, eType); });
    }
    return true;
}

// The own body, or another player's with leave to loot it. The dead player, who lies there too, has the roster's own number and holds nothing.
bool IsLootableBody(D2UnitStrc* pPlayer, D2UnitStrc* pUnit) {
    D2RosterStrc* pRoster = GAME::Roster::GetRosterByGUID(UnitGetId(pUnit));
    return pRoster && UNIT::CUnit::IsActive(pUnit) && GAME::Roster::GetRosterGUID(pRoster) != static_cast<int32_t>(UnitGetId(pUnit)) &&
           GAME::Roster::CheckPlayerCanLoot(UnitGetId(pPlayer), UnitGetId(pUnit));
}

// Another living player, while both are in a town: interacting asks for a trade.
bool IsTradePartner(D2UnitStrc* pPlayer, D2UnitStrc* pUnit) {
    return UnitGetType(pUnit) == UNIT_PLAYER && !UNIT::CUnit::IsActive(pUnit) && IsInTown(pPlayer) && IsInTown(pUnit);
}

// What a unit is to PickInteractable; false when it is nothing to interact with.
bool ClassifyInteractable(D2UnitStrc* pPlayer, D2UnitStrc* pUnit, InteractClass* pClass) {
    switch (UnitGetType(pUnit)) {
        case UNIT_PLAYER:
            *pClass = kInteractObject;
            return IsLootableBody(pPlayer, pUnit);
        case UNIT_MONSTER: {
            const D2MonStatsTxt* pStats = D2Common::DATATBLS::MonsterTbls::MonStatsGetLine(UnitGetClass(pUnit));
            *pClass = kInteractNpc;
            return pStats && pStats->interact && !UNIT::CUnit::IsActive(pUnit);
        }
        case UNIT_OBJECT: {
            const D2ObjectsTxt* pObject = D2Common::DATATBLS::ObjectTbls::ObjectsGetLine(UnitGetClass(pUnit));
            const bool bPortal = pObject && pObject->SubClass & 4;
            *pClass = bPortal ? kInteractExit : kInteractObject;
            return true;
        }
        case UNIT_WARP:
            *pClass = kInteractExit;
            return true;
        case UNIT_ITEM:
            *pClass = kInteractItem;
            return true;
    }
    return false;
}

// What UpdateSelectedUnit passes over besides what HitTestScreen refuses: a rider, for the beast under it, items under /nopickup without labels, and
// what the loot filter hides.
bool IsPassedOver(D2UnitStrc* pUnit) {
    if (UnitGetType(pUnit) == UNIT_ITEM) {
        return (GAME::Select::gbSuppressItemSelection && !AreLabelsShown()) || IsItemHidden(pUnit);
    }
    return UnitGetType(pUnit) == UNIT_MONSTER && D2Common::DATATBLS::ItemStats::StatsGetState(pUnit, STATE_attached);
}

// Lists the units around the player that pfnAccept takes, that the game would let a click select, and that are on screen in range.
template <typename Accept>
void ListCandidates(D2UnitStrc* pPlayer, float fRangeTiles, CandidateList* pList, Accept bAccept) {
    D2RoomStrc** ppRooms = nullptr;
    int nRooms = 0;
    D2Common::DUNGEON::Dungeon::DrlgRoomGetAdjacentRoomsList(D2Common::Units::UnitGetRoom(pPlayer), &ppRooms, &nRooms);
    for (int nRoom = 0; nRoom < nRooms; nRoom++) {
        for (D2UnitStrc* pUnit = ppRooms[nRoom]->pUnitList; pUnit; pUnit = pUnit->pRoomNext) {
            if (pUnit == pPlayer || UnitGetType(pUnit) == UNIT_MISSILE || IsPassedOver(pUnit) || pList->nCount == kMaxCandidates) {
                continue;
            }
            Candidate tCandidate = {};
            const Direction2 tOffset = OffsetTo(pPlayer, pUnit);
            if (hypotf(tOffset.fX, tOffset.fY) > fRangeTiles || !bAccept(pUnit, &tCandidate) || !UNIT::CUnit::HitTestScreen(pUnit, 0, 0, nullptr) || !IsOnScreen(pUnit)) {
                continue;
            }
            tCandidate.fX = tOffset.fX;
            tCandidate.fY = tOffset.fY;
            // An exit lies inside the wall it leads through.
            tCandidate.bBlocked = UnitGetType(pUnit) != UNIT_WARP && D2Common::Units::TestCollisionBetweenInteractingUnits(pPlayer, pUnit, kBlocking);
            pList->aCandidates[pList->nCount] = tCandidate;
            pList->apUnits[pList->nCount++] = pUnit;
        }
    }
}

// Where the character faces, as a world direction. The game's 64 directions run clockwise on the screen, with world +y between 7 and 8.
Direction2 FacingDirection(D2UnitStrc* pPlayer) {
    const float fAngle = (D2Common::Units::PathGetCurrentDirection(pPlayer) + 0.5f - 8.0f) * kTurn / 64.0f;
    return {-sinf(fAngle), cosf(fAngle)};
}

// The left stick, else where the character faces.
Direction2 MoveOrFacing(D2UnitStrc* pPlayer, const Aim& tAim) {
    const Direction2 tMove = ScreenToWorld(tAim.fMoveX, tAim.fMoveY);
    return tMove.fX != 0.0f || tMove.fY != 0.0f ? tMove : FacingDirection(pPlayer);
}

// The exit whose tiles ShowTarget lit up.
UnitRef s_tLitExit;

bool s_bShown;     // ShowTarget made the selection, and ClearTarget has not ended it
UnitRef s_tShown;  // none: it showed that there is no target

// Clearing the selection leaves an exit's tiles lit; only selecting something else in its place puts them out.
void PutOutExit(const D2UnitStrc* pNext) {
    D2UnitStrc* pExit = FindUnit(s_tLitExit);
    if (pExit && pExit != pNext && D2Common::Units::UnitGetRoom(pExit)) {
        D2Common::DUNGEON::Dungeon::UpdateWarpRoomDeselect(D2Common::Units::UnitGetRoom(pExit), UnitGetClass(pExit));
        GAME::View::SetFlag0x1(GAME::Game::D2GameView);
    }
    s_tLitExit = pNext && UnitGetType(pNext) == UNIT_WARP ? RefUnit(pNext) : UnitRef{};
}

}  // namespace

UnitRef RefUnit(const D2UnitStrc* pUnit) {
    return pUnit ? UnitRef{static_cast<int>(UnitGetType(pUnit)), static_cast<int>(UnitGetId(pUnit))} : UnitRef{};
}

D2UnitStrc* FindUnit(const UnitRef& tRef) {
    return tRef.nType < 0 ? nullptr : UNIT::CUnit::UnitGetFromId(tRef.nGUID, static_cast<eD2UnitType>(tRef.nType));
}

bool DescribeSkill(D2UnitStrc* pUnit, D2SkillStrc* pSkill, SkillInfo* pInfo) {
    *pInfo = {};
    const D2SkillsTxt* pRecord = pSkill ? D2Common::Skills::GetSkillsTxt(pSkill) : nullptr;
    if (!pRecord) {
        return false;
    }

    SkillFlags tFlags = {};
    tFlags.nRange = pRecord->range;
    tFlags.bPassive = pRecord->passive;
    tFlags.bAura = pRecord->aura;
    tFlags.bLeftSkill = pRecord->leftskill;
    tFlags.bSearchEnemyXY = pRecord->SearchEnemyXY;
    tFlags.bSearchEnemyNear = pRecord->SearchEnemyNear;
    tFlags.bSearchOpenXY = pRecord->SearchOpenXY;
    tFlags.bTargetableOnly = pRecord->TargetableOnly;
    tFlags.bTargetCorpse = pRecord->TargetCorpse;
    tFlags.bTargetPet = pRecord->TargetPet;
    tFlags.bTargetAlly = pRecord->TargetAlly;
    tFlags.bTargetItem = pRecord->TargetItem;
    tFlags.bAttackNoMana = pRecord->AttackNoMana;
    tFlags.bInTown = pRecord->InTown;
    tFlags.bStartsOnPet = pRecord->cltstfunc == kStartsOnPet;
    tFlags.bEnchants = pRecord->srvdofunc == kEnchants;
    tFlags.bWeaponIsRanged = D2Common::Skills::GetSkillWeaponClass(pUnit, pSkill) == 2;
    tFlags.bWarp = pRecord->warp;
    tFlags.bNeedsSight = pRecord->lineofsight != 0;
    tFlags.bSummons = pRecord->summon >= 0;
    tFlags.bClientEffect = pRecord->cltdofunc != 0;
    tFlags.nSkillId = pRecord->skill;

    pInfo->nSkillId = pRecord->skill;
    pInfo->eKind = ClassifySkill(tFlags);
    pInfo->nTargets = SkillTargets(tFlags);
    pInfo->nRangeTiles = SkillRangeTiles(tFlags);
    pInfo->bLeftHand = tFlags.bLeftSkill && D2Common::Skills::GetOwnerGUID(pSkill) == -1;
    pInfo->bInTown = tFlags.bInTown;
    pInfo->bSummons = IsTownSummon(tFlags);
    return pInfo->eKind != kSkillNone;
}

D2UnitStrc* FindSkillTarget(const SkillInfo& tSkill, const Aim& tAim, const UnitRef& tCurrent) {
    D2UnitStrc* pPlayer = GetPlayer();
    if (!pPlayer || !tSkill.nTargets) {
        return nullptr;
    }

    ScoreInput tInput = {};
    tInput.tFacing = MoveOrFacing(pPlayer, tAim);
    tInput.tAim = ScreenToWorld(tAim.fAimX, tAim.fAimY);
    const D2UnitStrc* pCurrent = FindUnit(tCurrent);
    if (pCurrent == pPlayer && tSkill.nTargets & kTargetSelf && tInput.tAim.fX == 0.0f && tInput.tAim.fY == 0.0f) {
        return pPlayer;
    }

    // A town lets nobody be attacked, but its other players pass for enemies in CanInteractWith.
    const bool bEnemies = tSkill.nTargets & kTargetEnemy && !IsInTown(pPlayer);
    const D2SkillsTxt* pRecord = D2Common::Skills::GetLine(static_cast<eD2Skills>(tSkill.nSkillId));
    const int nSelectProc = tSkill.nTargets & kTargetCorpse && pRecord ? pRecord->SelectProc : 0;
    const bool bStartsOnPet = pRecord && pRecord->cltstfunc == kStartsOnPet;
    CandidateList tList;
    ListCandidates(pPlayer, static_cast<float>(tSkill.nRangeTiles), &tList, [&](D2UnitStrc* pUnit, Candidate* pCandidate) {
        if (bEnemies && IsEnemy(pPlayer, pUnit) && (tSkill.nSkillId != SKILL_Attract || CanBeAttracted(pUnit))) {
            pCandidate->eRank = kRankEnemy;
            return true;
        }
        if (tSkill.nTargets & kTargetObject && UnitGetType(pUnit) == UNIT_OBJECT) {
            pCandidate->eRank = kRankObject;
            return true;
        }
        pCandidate->eRank = kRankOther;
        return IsUsableCorpse(nSelectProc, pPlayer, pUnit) ||
               (IsFriend(tSkill.nTargets, pPlayer, pUnit) && (!bStartsOnPet || CanStartOnPet(pUnit))) ||
               (tSkill.nTargets & kTargetItem && IsUsableItem(tSkill.nSkillId, pUnit));
    });

    tInput.nCurrent = static_cast<int>(std::find(tList.apUnits, tList.apUnits + tList.nCount, pCurrent) - tList.apUnits);
    tInput.fRangeTiles = static_cast<float>(tSkill.nRangeTiles);
    tInput.fTieTiles = kTieTiles;
    tInput.fConeDegrees = kConeDegrees;
    const int nPick = PickTarget(tList.aCandidates, tList.nCount, tInput);
    if (nPick >= 0) {
        return tList.apUnits[nPick];
    }
    return tSkill.nTargets & kTargetSelf ? pPlayer : nullptr;
}

D2UnitStrc* FindInteractable(const Aim& tAim, bool bItemsFirst, float fTiles) {
    D2UnitStrc* pPlayer = GetPlayer();
    if (!pPlayer) {
        return nullptr;
    }

    CandidateList tList;
    ListCandidates(pPlayer, fTiles, &tList, [&](D2UnitStrc* pUnit, Candidate* pCandidate) { return ClassifyInteractable(pPlayer, pUnit, &pCandidate->eClass); });
    ScoreInput tInput = {};
    tInput.tFacing = MoveOrFacing(pPlayer, tAim);
    tInput.nCurrent = -1;
    tInput.fRangeTiles = fTiles;
    tInput.fTieTiles = kTieTiles;
    tInput.bItemsFirst = bItemsFirst;
    const int nPick = PickInteractable(tList.aCandidates, tList.nCount, tInput);
    D2UnitStrc* pThing = nPick < 0 ? nullptr : tList.apUnits[nPick];

    // Players stand around the same trader: one of them counts only without anything else in reach, or when the character faces that player alone.
    CandidateList tPlayers;
    ListCandidates(pPlayer, kInteractTiles, &tPlayers, [&](D2UnitStrc* pUnit, Candidate*) { return IsTradePartner(pPlayer, pUnit); });
    if (!tPlayers.nCount || (pThing && bItemsFirst && UnitGetType(pThing) == UNIT_ITEM)) {
        return pThing;
    }
    if (!pThing) {
        const int nPlayer = PickInteractable(tPlayers.aCandidates, tPlayers.nCount, tInput);
        return nPlayer < 0 ? nullptr : tPlayers.apUnits[nPlayer];
    }
    tInput.tAim = tInput.tFacing;
    tInput.fConeDegrees = kConeDegrees;
    if (PickTarget(tList.aCandidates, tList.nCount, tInput) >= 0) {
        return pThing;
    }
    const int nFaced = PickTarget(tPlayers.aCandidates, tPlayers.nCount, tInput);
    return nFaced < 0 || tPlayers.aCandidates[nFaced].bBlocked ? pThing : tPlayers.apUnits[nFaced];
}

bool IsEnemyWithin(int nTiles) {
    D2UnitStrc* pPlayer = GetPlayer();
    if (!pPlayer || IsInTown(pPlayer)) {
        return false;
    }
    CandidateList tList;
    ListCandidates(pPlayer, static_cast<float>(nTiles), &tList, [&](D2UnitStrc* pUnit, Candidate*) { return IsEnemy(pPlayer, pUnit); });
    return tList.nCount > 0;
}

// HitTestScreen refuses every unit while the pointer is over an open side panel, so its flags are read here.
bool IsEnemyOnScreen() {
    D2UnitStrc* pPlayer = GetPlayer();
    if (!pPlayer || IsInTown(pPlayer)) {
        return false;
    }
    D2RoomStrc** ppRooms = nullptr;
    int nRooms = 0;
    D2Common::DUNGEON::Dungeon::DrlgRoomGetAdjacentRoomsList(D2Common::Units::UnitGetRoom(pPlayer), &ppRooms, &nRooms);
    for (int nRoom = 0; nRoom < nRooms; nRoom++) {
        for (D2UnitStrc* pUnit = ppRooms[nRoom]->pUnitList; pUnit; pUnit = pUnit->pRoomNext) {
            const bool bSelectable = pUnit->eUnitFlags & UNITFLAG_TARGETABLE && !(pUnit->eUnitFlags & UNITFLAG_ISASYNC) && pUnit->eUnitFlagsEx & UNITFLAGEX_ISINLOS;
            if (pUnit != pPlayer && bSelectable && !IsPassedOver(pUnit) && IsEnemy(pPlayer, pUnit) && IsOnScreen(pUnit)) {
                return true;
            }
        }
    }
    return false;
}

int TilesToPlayer(D2UnitStrc* pUnit) {
    D2UnitStrc* pPlayer = GetPlayer();
    if (!pPlayer || !pUnit) {
        return 0;
    }
    const Direction2 tOffset = OffsetTo(pPlayer, pUnit);
    return static_cast<int>(lroundf(hypotf(tOffset.fX, tOffset.fY)));
}

Direction2 AimDirection(const Aim& tAim) {
    const Direction2 tStick = ScreenToWorld(tAim.fAimX, tAim.fAimY);
    if (tStick.fX != 0.0f || tStick.fY != 0.0f) {
        return tStick;
    }
    D2UnitStrc* pPlayer = GetPlayer();
    return pPlayer ? MoveOrFacing(pPlayer, tAim) : Direction2{1.0f, 0.0f};
}

bool AimPoint(const Aim& tAim, int nTiles, int nMaxTiles, int* pnX, int* pnY) {
    D2UnitStrc* pPlayer = GetPlayer();
    if (!pPlayer) {
        return false;
    }
    const float fTilt = std::min(hypotf(tAim.fAimX, tAim.fAimY), 1.0f);
    const float fTiles = fTilt > 0.0f ? 1.0f + fTilt * (nMaxTiles - 1) : static_cast<float>(nTiles);
    const Direction2 tDir = AimDirection(tAim);
    *pnX = D2Common::Units::GetXPosFromDynamicPathUnit(pPlayer) + static_cast<int>(lroundf(tDir.fX * fTiles));
    *pnY = D2Common::Units::GetYPosFromDynamicPathUnit(pPlayer) + static_cast<int>(lroundf(tDir.fY * fTiles));
    return true;
}

void ShowTarget(D2UnitStrc* pUnit) {
    // A held mouse button acts on the selection: it keeps the one its press took, also while a stick is tilted.
    if (GAME::Game::GetQueuedPrimaryClick() || GAME::Game::GetQueuedSecondaryClick()) {
        return;
    }
    PutOutExit(pUnit);
    GAME::Select::UpdateUnitSelection(pUnit);
    s_bShown = true;
    s_tShown = RefUnit(pUnit);
}

void ClearTarget() {
    PutOutExit(nullptr);
    GAME::Select::ClearSelectedUnit();
    s_bShown = false;
}

// Whether the right hand's skill can be used on an item, as Telekinesis is.
static bool TakesItems(D2UnitStrc* pPlayer) {
    D2SkillStrc* pSkill = pPlayer ? D2Common::Units::GetRightSkill(pPlayer) : nullptr;
    const D2SkillsTxt* pRecord = pSkill ? D2Common::Skills::GetSkillsTxt(pSkill) : nullptr;
    return pRecord && pRecord->TargetItem;
}

static void SelectUnderPointer(bool bRightHand) {
    const bool bAlways = AreLabelsShown() && AreLabelsAlways();
    if (!s_bShown && !bAlways) {
        return;
    }
    const bool bShown = s_bShown;
    s_bShown = false;
    if (IsItemHidden(GAME::Select::GetSelectedUnit())) {
        GAME::Select::ClearSelectedUnit();
    }
    D2UnitStrc* pNow = GAME::Select::GetSelectedUnit();
    const UnitRef tNow = RefUnit(pNow);
    // While labels are shown UpdateSelectedUnit passes over items, so it would not find the one whose label was clicked.
    const bool bItem = pNow && UnitGetType(pNow) == UNIT_ITEM;
    const bool bNamed = bItem && AreLabelsShown() && UI::ShowItems::IsPointerOnLabel(pNow);
    if (bAlways) {
        if (bShown) {
            ClearTarget();
        } else if (bItem) {
            GAME::Select::ClearSelectedUnit();
        }
        // The labels were not asked for: an item's picture can be clicked as without them, and an enemy goes before a label over it.
        BOOL& bFlag = UI::Draw::GFX_bShowUIFlag.AltShowItems;
        const BOOL bWas = bFlag;
        bFlag = 0;
        GAME::Select::UpdateSelectedUnit();
        bFlag = bWas;
        D2UnitStrc* pUnder = GAME::Select::GetSelectedUnit();
        // A right click on a name aims at the ground there unless its skill takes items: the game would cast at the item, away from the pointer.
        if (bNamed && (!bRightHand || TakesItems(GetPlayer())) && !(pUnder && IsEnemy(GetPlayer(), pUnder))) {
            GAME::Select::UpdateUnitSelection(pNow);
        }
        return;
    }
    // Another unit was selected since then, as the item label under the pointer is while it is drawn.
    if (bNamed || (tNow.nType != -1 && (tNow.nType != s_tShown.nType || tNow.nGUID != s_tShown.nGUID))) {
        return;
    }
    ClearTarget();
    GAME::Select::UpdateSelectedUnit();
}

void SelectForClick(bool bRightHand) {
    SelectUnderPointer(bRightHand);
    if (!bRightHand || TakesItems(GetPlayer())) {
        NoteItemClick(GAME::Select::GetSelectedUnit());
    }
}

}  // namespace D2Client::Input

#endif  // !defined(_WIN32) && D2_BACKEND_POSIX
