// Walking, skills, belt and panel keys from the pad and the touch controls.
#include "Source/D2Client/Input/PadGame.h"

#if !defined(_WIN32) && D2_BACKEND_POSIX

#include <iterator>
#include <math.h>
#include <stdlib.h>

#include "Source/D2Client/D2Client.globals.h"
#include "Source/D2Client/D2ClientRoot.h"
#include "Source/D2Client/Game/Game.h"
#include "Source/D2Client/Game/Msg.h"
#include "Source/D2Client/Game/Select.h"
#include "Source/D2Client/Input/GroundPick.h"
#include "Source/D2Client/UI/CmdTbl.h"
#include "Source/D2Client/UI/Path.h"
#include "Source/D2Client/UI/ShowItems.h"
#include "Source/D2Client/UI/ui.h"
#include "Source/D2Client/Unit/CUnit.h"
#include "Source/D2Client/Unit/Player.h"
#include "Source/D2Client/Unit/PlrSkills.h"
#include "Source/D2Client/Unit/UnitMode.h"
#include "Source/D2Client/Unit/UnitSnd.h"
#include "Source/D2Common/Collision.h"
#include "Source/D2Common/D2DynamicPathStrc.h"
#include "Source/D2Common/D2RoomStrc.h"
#include "Source/D2Common/D2SkillsTxt.h"
#include "Source/D2Common/D2UnitStrc.h"
#include "Source/D2Common/DataTbls/MonsterTbls.h"
#include "Source/D2Common/Dungeon/Dungeon.h"
#include "Source/D2Common/Inventory/Inventory.h"
#include "Source/D2Common/Skills/Skills.h"
#include "Source/D2Common/Units/Units.h"
#include "Source/D2Headers/D2UnitAccess.h"
#include "Source/D2Headers/d2_enums.h"

namespace D2Client::Input {

namespace {

using namespace UNIT::Player;

constexpr int kWalkTiles = 8;  // how far ahead of the character a held stick sends it
constexpr int kRunTiles = 12;
constexpr float kStopTiles = 2.0f;
constexpr float kMaxStopTiles = 3.0f;  // a stop that leads around something is longer: it is no stop
constexpr uint32_t kMoveTicks = 7;  // the game's own interval for a held mouse button
constexpr uint32_t kMinMoveTicks = 2;
constexpr float kTurnDegrees = 11.0f;
constexpr float kNewWayDegrees = 30.0f;   // so far off, the stick means something else than it did at the press
constexpr uint32_t kApproachTicks = 75;   // the longest a tilted stick waits for a walk that a tap began
constexpr uint32_t kBufferTicks = 10;     // how long a tap waits for the character to be free
constexpr uint32_t kAuraTicks = 2;        // after the cast is sent, the character is busy with it
constexpr int kInteractFirstTiles = 4;    // the interact button's reach with an enemy on screen; by touch, so near a thing goes before skill 1
constexpr int kEnemyFirstTiles = 6;       // by touch, an enemy so near goes before any thing
constexpr int kPointTiles = 10;    // where a skill lands with nothing to aim at
constexpr int kMaxPointTiles = 18;
constexpr uint16_t kSoundCannot = 0x14;  // PlayPlayerSound's "impossible"
constexpr int kCannotUseYet = 8;         // CanUseSkillCheck's answer during a skill's cast delay

struct SkillRef {
    int nSkillId = -1;
    int nOwnerGUID = -1;
};

bool SameSkill(const SkillRef& tA, const SkillRef& tB) {
    return tA.nSkillId == tB.nSkillId && tA.nOwnerGUID == tB.nOwnerGUID;
}

enum PressKind { kPressNone, kPressSkill, kPressInteract };

// The one press there is; the game can have no more than one open.
struct Press {
    PressKind eKind = kPressNone;
    Pad::Command eCommand = Pad::kNoCommand;
    Pad::InputDevice eDevice = Pad::kDeviceMouse;
    UnitRef tTarget;
    uint32_t nTick = 0;      // when the button went down
    bool bTicked = false;    // nTick is set
    bool bLeftHand = false;
    bool bOpen = false;      // its PAD_DOWN is in: PAD_HOLD from here on
    bool bTaken = false;     // it has acted
    bool bRefused = false;   // the game turned its last try down: the left stick walks on
    bool bReleased = false;
    bool bPicked = false;    // its target is the item the right stick chose
    bool bDrop = false;      // it began with an item in the hand: held, it drops that and does nothing else
};

// Where the character was last told to go; what the path search made of it can lie elsewhere.
struct Goal {
    int nX;
    int nY;
};

// What the left stick last asked for.
struct Walk {
    bool bActive = false;  // a stop is owed once the stick rests
    bool bSent = false;    // the last PadMove found a way
    Goal tGoal = {};       // of the last PadMove: with another goal it is no longer the stick's walk
    Goal tEnd = {};        // where its way ends; the game walks on to there when stamina runs out
    bool bRun = false;
    Direction2 tDir = {};
    Direction2 tWay = {};  // where the character was really sent: along a wall it is not tDir
    uint32_t nTick = 0;
    uint32_t nStopTick = 0;  // the last tick that tried to stop
    float fSide = 1.0f;  // the side that last led along a wall
};

// The walk to a target that a tap left behind: the stick held since then must not cancel it.
struct Approach {
    Direction2 tDir = {};  // 0,0: none
    uint32_t nTick = 0;
};

// The walk to an item that the right stick chose: an enemy on screen ends it.
struct PickWalk {
    UnitRef tItem;  // none: no such walk
    Goal tGoal = {};
};

// The aura that a cast with the right hand put out; it comes back after the cast.
struct AuraReturn {
    SkillRef tAura;  // none: nothing to bring back
    SkillRef tCast;  // the skill in its place: another one there is the player's own choice
    uint32_t nTick = 0;
};

Press s_tPress;
AuraReturn s_tAuraReturn;
Walk s_tWalk;
Approach s_tApproach;
bool s_bShowing;  // the selection is ours
PickStick s_tPickStick;
UnitRef s_tPicked;  // the item on the ground that the right stick chose
PickWalk s_tPickWalk;
UnitRef s_tOffer;  // what the interact button would take now, or is taking

bool IsZero(Direction2 tDir) {
    return tDir.fX == 0.0f && tDir.fY == 0.0f;
}

float DegreesBetween(Direction2 tA, Direction2 tB) {
    return fabsf(atan2f(tA.fX * tB.fY - tA.fY * tB.fX, tA.fX * tB.fX + tA.fY * tB.fY)) * 57.29578f;
}

int PlayerX(D2UnitStrc* pPlayer) {
    return D2Common::Units::GetXPosFromDynamicPathUnit(pPlayer);
}

int PlayerY(D2UnitStrc* pPlayer) {
    return D2Common::Units::GetYPosFromDynamicPathUnit(pPlayer);
}

bool IsWalking(const D2UnitStrc* pPlayer) {
    const auto eMode = UnitGetMode(pPlayer);
    return eMode == eD2PlayerAnimMode_ns::Walk || eMode == eD2PlayerAnimMode_ns::Run || eMode == eD2PlayerAnimMode_ns::TownWalk;
}

bool IsStanding(const D2UnitStrc* pPlayer) {
    const auto eMode = UnitGetMode(pPlayer);
    return eMode == eD2PlayerAnimMode_ns::Neutral || eMode == eD2PlayerAnimMode_ns::TownNeutral;
}

Goal WalkGoal(const D2UnitStrc* pPlayer) {
    const D2DynamicPathStrc* pPath = pPlayer->pPath.pDynamicPath;
    return {pPath->tPrevTargetCoord.nX, pPath->tPrevTargetCoord.nY};
}

Goal WalkEnd(const D2UnitStrc* pPlayer) {
    const D2DynamicPathStrc* pPath = pPlayer->pPath.pDynamicPath;
    return {pPath->tTargetCoord.nX, pPath->tTargetCoord.nY};
}

bool SameGoal(const Goal& tA, const Goal& tB) {
    return tA.nX == tB.nX && tA.nY == tB.nY;
}

bool IsActionQueued(const D2UnitStrc* pPlayer) {
    return pPlayer->pUnitData.pUnitDataPlayer && pPlayer->pUnitData.pUnitDataPlayer->bHasPendingInteract;
}

bool IsMouseButtonHeld() {
    return GAME::Game::GetQueuedPrimaryClick() || GAME::Game::GetQueuedSecondaryClick();
}

// A held mouse button that attacks or casts. One that walks is none: a walk goes on past what is picked up.
bool IsMouseActing() {
    return GAME::Game::GetQueuedSecondaryClick() || (GAME::Game::GetQueuedPrimaryClick() && (GAME::Select::HasSelectedUnit() || GAME::Game::GetClickModifierDown()));
}

bool HoldsItem(const D2UnitStrc* pPlayer) {
    return D2Common::INVENTORY::Inventory::INVENTORYGetHandItem(pPlayer->pInventory) != nullptr;
}

bool IsPathTarget(const D2UnitStrc* pPlayer, const UnitRef& tRef) {
    const D2DynamicPathStrc* pPath = pPlayer->pPath.pDynamicPath;
    return tRef.nType >= 0 && pPath->pTargetUnit && pPath->eTargetType == tRef.nType && pPath->nTargetGUID == tRef.nGUID;
}

// Whether the character does something else since tBefore was its goal: an action, or another walk. A refusal is silent.
bool HasActed(const D2UnitStrc* pPlayer, const Goal& tBefore) {
    return IsActionQueued(pPlayer) || !(IsWalking(pPlayer) || IsStanding(pPlayer)) || !SameGoal(WalkGoal(pPlayer), tBefore);
}

// As PadSkill and PadInteract test it.
bool CanAct(D2UnitStrc* pPlayer, D2SkillStrc* pSkill) {
    return UNIT::CUnit::PlayerCanBeInterrupted(pPlayer, pSkill) && UNIT::UnitMode::UNITMODE_CanInterruptSkill_Extern(pPlayer);
}

// ---- the press ----

void EndPress() {
    if (!s_tPress.bOpen) {
        s_tPress = {};
        return;
    }
    if (s_tPress.eKind == kPressSkill) {
        PadSkill(s_tPress.bLeftHand, PAD_UP, nullptr, 0, 0, FALSE, FALSE);
    } else if (s_tPress.eKind == kPressInteract) {
        PadInteract(PAD_UP, nullptr, FALSE);
    }
    s_tPress = {};
}

D2SkillStrc* HandSkill(D2UnitStrc* pPlayer, bool bLeftHand) {
    return bLeftHand ? D2Common::Units::GetLeftSkill(pPlayer) : D2Common::Units::GetRightSkill(pPlayer);
}

SkillRef SelectedSkill(D2UnitStrc* pPlayer, bool bLeftHand) {
    D2SkillStrc* pSkill = HandSkill(pPlayer, bLeftHand);
    return pSkill ? SkillRef{static_cast<int>(D2Common::Skills::GetSkillId(pSkill, __FILE__, __LINE__)), D2Common::Skills::GetOwnerGUID(pSkill)} : SkillRef{};
}

// The packet and the immediate change of ActivateSkillSlot, for the hand the pad chose.
void SelectSkill(D2UnitStrc* pPlayer, const SkillRef& tSkill, bool bLeftHand) {
    if (SameSkill(SelectedSkill(pPlayer, bLeftHand), tSkill)) {
        return;
    }
    GAME::Msg::D2GSSendIntInt(0x3c, (bLeftHand ? 0x80000000 : 0) + tSkill.nSkillId, tSkill.nOwnerGUID);
    if (bLeftHand) {
        D2Common::Skills::SelectSkillLeft(pPlayer, tSkill.nSkillId, tSkill.nOwnerGUID);
    } else {
        D2Common::Skills::SelectSkillRight(pPlayer, tSkill.nSkillId, tSkill.nOwnerGUID);
    }
}

bool IsAura(D2UnitStrc* pPlayer, const SkillRef& tSkill) {
    SkillInfo tInfo;
    return DescribeSkill(pPlayer, D2Common::Skills::GetSkillByIdAndOwner(pPlayer, tSkill.nSkillId, tSkill.nOwnerGUID), &tInfo) && tInfo.eKind == kSkillAura;
}

// Before the right hand's skill changes to tSkill.
void NoteRightSkill(D2UnitStrc* pPlayer, const SkillRef& tSkill, bool bAura, uint32_t nTick) {
    const SkillRef tNow = SelectedSkill(pPlayer, false);
    if (bAura) {
        s_tAuraReturn = {};
    } else if (IsAura(pPlayer, tNow)) {
        s_tAuraReturn = {tNow, tSkill, nTick};
    } else if (s_tAuraReturn.tAura.nSkillId != -1 && SameSkill(tNow, s_tAuraReturn.tCast)) {
        s_tAuraReturn = {s_tAuraReturn.tAura, tSkill, nTick};
    } else {
        s_tAuraReturn = {};
    }
}

// Slot 1's skill, else the left hand's own: a new character has no slot set.
bool FirstSkill(D2UnitStrc* pPlayer, SkillRef* pSkill, SkillInfo* pInfo) {
    UI::SpellSel::PadSkillSlot tSlot;
    const bool bUsable = UI::SpellSel::PadGetSkillSlot(0, &tSlot);
    *pSkill = bUsable ? SkillRef{tSlot.nSkillId, tSlot.nOwnerGUID} : SelectedSkill(pPlayer, true);
    if (!DescribeSkill(pPlayer, D2Common::Skills::GetSkillByIdAndOwner(pPlayer, pSkill->nSkillId, pSkill->nOwnerGUID), pInfo)) {
        return false;
    }
    pInfo->bLeftHand = pInfo->bLeftHand || !bUsable;
    return true;
}

// Whether a button uses FirstSkill: by touch the interact button, on the controller, whose interact button uses no skill, the one of an empty slot 2.
bool UsesFirstSkill(Pad::InputDevice eDevice, Pad::Command eCommand) {
    if (eDevice != Pad::kDevicePad) {
        return eCommand == Pad::kCmdInteract;
    }
    UI::SpellSel::PadSkillSlot tSlot;
    return eCommand == Pad::kCmdSkill2 && !UI::SpellSel::PadGetSkillSlot(1, &tSlot) && tSlot.nSkillId == -1;
}

// The skill a button casts, false for none.
bool SkillOf(D2UnitStrc* pPlayer, Pad::InputDevice eDevice, Pad::Command eCommand, SkillRef* pSkill, SkillInfo* pInfo) {
    if (UsesFirstSkill(eDevice, eCommand)) {
        return FirstSkill(pPlayer, pSkill, pInfo);
    }
    UI::SpellSel::PadSkillSlot tSlot;
    if (eCommand == Pad::kCmdInteract || !UI::SpellSel::PadGetSkillSlot(eCommand - Pad::kCmdSkill1, &tSlot)) {
        return false;
    }
    *pSkill = {tSlot.nSkillId, tSlot.nOwnerGUID};
    return DescribeSkill(pPlayer, D2Common::Skills::GetSkillByIdAndOwner(pPlayer, tSlot.nSkillId, tSlot.nOwnerGUID), pInfo);
}

// Whether the press is or will be a cast with the right hand.
bool IsRightHandPress(D2UnitStrc* pPlayer) {
    SkillRef tSkill;
    SkillInfo tInfo;
    return s_tPress.eKind == kPressSkill && (s_tPress.bOpen ? !s_tPress.bLeftHand : SkillOf(pPlayer, s_tPress.eDevice, s_tPress.eCommand, &tSkill, &tInfo) && !tInfo.bLeftHand);
}

void StepAuraReturn(D2UnitStrc* pPlayer, uint32_t nTick) {
    const SkillRef tAura = s_tAuraReturn.tAura;
    if (tAura.nSkillId == -1 || IsRightHandPress(pPlayer)) {
        return;
    }
    D2SkillStrc* pAura = D2Common::Skills::GetSkillByIdAndOwner(pPlayer, tAura.nSkillId, tAura.nOwnerGUID);
    if (!pAura || !SameSkill(SelectedSkill(pPlayer, false), s_tAuraReturn.tCast)) {
        s_tAuraReturn = {};
        return;
    }
    if (nTick - s_tAuraReturn.nTick >= kAuraTicks && CanAct(pPlayer, pAura) && !IsActionQueued(pPlayer)) {
        SelectSkill(pPlayer, tAura, false);
        s_tAuraReturn = {};
    }
}

// Where a skill goes: a unit, or with pUnit NULL a point.
struct SkillPlace {
    D2UnitStrc* pUnit;
    int nX;
    int nY;
};

// Whether the server finds a free place for a new monster at a point: its search in Monster/Create.cpp, squares 3 apart up to 12 tiles away in the point's room.
bool CanMonsterStandNear(D2UnitStrc* pPlayer, int nClassId, int nX, int nY) {
    const D2MonStats2Txt* pStats = D2Common::DATATBLS::MonsterTbls::MonStatsGetMonStats2(nClassId);
    D2RoomStrc* pRoom = D2Common::Collision::DungeonFindRoomGame(D2Common::Units::UnitGetRoom(pPlayer), nX, nY);
    if (!pStats || !pRoom) {
        return false;
    }
    if (pStats->spawnCol == 1) {
        return true;
    }
    const int nMask = pStats->spawnCol == 2 ? 0x3f11 : pStats->spawnCol == 3 ? 0 : 0x3c01;
    const D2DrlgRoomCoordsStrc& tRoom = pRoom->sCoords;
    for (int nRadius = 0; nRadius <= 12; nRadius += 3) {
        for (int nDX = -nRadius; nDX <= nRadius; nDX++) {
            for (int nDY = -nRadius; nDY <= nRadius; nDY += abs(nDX) == nRadius ? 1 : 2 * nRadius) {
                const int nCellX = nX + nDX - tRoom.dwXStart;
                const int nCellY = nY + nDY - tRoom.dwYStart;
                if (nCellX >= 0 && nCellX < tRoom.dwXSize && nCellY >= 0 && nCellY < tRoom.dwYSize &&
                    D2Common::Collision::CheckCollisionBlockAllWidth(pRoom, nX + nDX, nY + nDY, static_cast<eD2CollisionUnitSize>(pStats->SizeX), nMask) == 0) {
                    return true;
                }
            }
        }
    }
    return false;
}

// Whether the game makes a summon that is cast at a point: its own sight test, by the skill's lineofsight value (without one it asks for no sight), and a free place.
bool CanSummonAt(D2UnitStrc* pPlayer, int nSkillId, int nX, int nY) {
    static constexpr int32_t kSightMasks[] = {0, 0x4, 0x1c09, 0x180, 0x804, 0x805};
    const D2SkillsTxt* pRecord = D2Common::Skills::GetLine(static_cast<eD2Skills>(nSkillId));
    if (!pRecord || pRecord->lineofsight >= std::size(kSightMasks)) {
        return false;
    }
    return (pRecord->lineofsight == 0 || D2Common::Skills::HasLineOfSightToUnit(nX, nY, pPlayer, kSightMasks[pRecord->lineofsight])) &&
           CanMonsterStandNear(pPlayer, pRecord->summon, nX, nY);
}

// False when there is nothing to use it on. The skill must be selected.
bool PlaceSkill(D2UnitStrc* pPlayer, const SkillInfo& tSkill, const Aim& tAim, UnitRef* pTarget, SkillPlace* pPlace) {
    *pPlace = {nullptr, PlayerX(pPlayer), PlayerY(pPlayer)};
    if (tSkill.bSummons && (tAim.fAimX != 0.0f || tAim.fAimY != 0.0f)) {
        int nX, nY;
        if (AimPoint(tAim, kMaxPointTiles, kMaxPointTiles, &nX, &nY) && CanSummonAt(pPlayer, tSkill.nSkillId, nX, nY)) {
            pPlace->nX = nX;
            pPlace->nY = nY;
        }
        return true;
    }
    if (tSkill.eKind == kSkillSelf) {
        return true;
    }
    if (tSkill.eKind == kSkillOpenGround) {
        return AimPoint(tAim, kMaxPointTiles, kMaxPointTiles, &pPlace->nX, &pPlace->nY);
    }

    D2UnitStrc* pUnit = FindSkillTarget(tSkill, tAim, *pTarget);
    *pTarget = RefUnit(pUnit);
    if (pUnit == pPlayer && pUnit) {
        return true;
    }
    if (!pUnit) {
        return tSkill.eKind != kSkillOnTarget && AimPoint(tAim, kPointTiles, kMaxPointTiles, &pPlace->nX, &pPlace->nY);
    }
    if (tSkill.eKind == kSkillGround) {
        // Given the unit itself, a skill of range 4 would walk up to it.
        pPlace->nX = PlayerX(pUnit);
        pPlace->nY = PlayerY(pUnit);
        return true;
    }
    pPlace->pUnit = pUnit;
    return true;
}

enum UseResult {
    kUseWait,  // the character is busy: try again next tick
    kUseTaken,
    kUseRefused,  // not here or not now, by the game's rules: try again next tick, and walk meanwhile
    kUseOver,  // nothing more to do for this press
};

UseResult UseDrop(D2UnitStrc* pPlayer) {
    const PadPressResult eResult = PadSkill(TRUE, s_tPress.bOpen ? PAD_HOLD : PAD_DOWN, nullptr, PlayerX(pPlayer), PlayerY(pPlayer), FALSE, TRUE);
    s_tPress.bOpen = s_tPress.bOpen || eResult != PAD_PRESS_NONE;
    return eResult == PAD_PRESS_DONE ? kUseOver : kUseWait;
}

UseResult UseSkill(D2UnitStrc* pPlayer, const Aim& tAim, uint32_t nTick) {
    if (s_tPress.bDrop) {
        return UseDrop(pPlayer);
    }
    if (HoldsItem(pPlayer)) {
        return kUseWait;
    }

    SkillRef tSkill;
    SkillInfo tInfo;
    if (!SkillOf(pPlayer, s_tPress.eDevice, s_tPress.eCommand, &tSkill, &tInfo)) {
        return kUseOver;
    }
    // Nothing may be selected while the character is busy.
    if (!CanAct(pPlayer, D2Common::Skills::GetSkillByIdAndOwner(pPlayer, tSkill.nSkillId, tSkill.nOwnerGUID))) {
        return kUseWait;
    }

    if (!tInfo.bLeftHand) {
        NoteRightSkill(pPlayer, tSkill, tInfo.eKind == kSkillAura, nTick);
    }
    SelectSkill(pPlayer, tSkill, tInfo.bLeftHand);
    if (tInfo.eKind == kSkillAura) {
        return kUseOver;
    }
    SkillPlace tPlace;
    const UnitRef tBefore = s_tPress.tTarget;
    const bool bPlaced = PlaceSkill(pPlayer, tInfo, tAim, &s_tPress.tTarget, &tPlace);
    // A press used on an item or object ends with it: held Telekinesis must not go on to an enemy.
    if (s_tPress.bTaken && (tBefore.nType == UNIT_ITEM || tBefore.nType == UNIT_OBJECT) &&
        (s_tPress.tTarget.nType != tBefore.nType || s_tPress.tTarget.nGUID != tBefore.nGUID)) {
        return kUseOver;
    }
    if (!bPlaced) {
        if (!s_tPress.bTaken) {
            UNIT::UnitSnd::PlayPlayerSound(pPlayer, kSoundCannot);
        }
        return kUseOver;
    }
    s_tPress.bLeftHand = tInfo.bLeftHand;
    const Goal tGoal = WalkGoal(pPlayer);
    const bool bApproaching = s_tPress.bTaken && !s_tPress.bRefused && IsWalking(pPlayer);
    // Without a target a left-hand skill must stand still, or Leap, Charge and Inferno turn into a walk.
    const PadPressResult eResult = PadSkill(tInfo.bLeftHand, s_tPress.bOpen ? PAD_HOLD : PAD_DOWN, tPlace.pUnit, tPlace.nX, tPlace.nY, GAME::Game::GetGlobalAlwaysRun(), tPlace.pUnit == nullptr);
    s_tPress.bOpen = s_tPress.bOpen || eResult != PAD_PRESS_NONE;
    if (eResult != PAD_PRESS_DONE) {
        return kUseWait;
    }
    if (bApproaching || HasActed(pPlayer, tGoal)) {
        return kUseTaken;
    }
    // Held on after a cast, the button waits for the next one; the character stands meanwhile.
    if (s_tPress.bTaken && !s_tPress.bRefused && UNIT::PlrSkills::CanUseSkillCheck(pPlayer, HandSkill(pPlayer, tInfo.bLeftHand)) == kCannotUseYet) {
        return kUseWait;
    }
    // Closed, so that the next try is a PAD_DOWN again: PAD_HOLD on a unit does nothing while the character walks.
    PadSkill(tInfo.bLeftHand, PAD_UP, nullptr, 0, 0, FALSE, FALSE);
    s_tPress.bOpen = false;
    return kUseRefused;
}

UseResult UseInteract(D2UnitStrc* pPlayer) {
    D2UnitStrc* pTarget = FindUnit(s_tPress.tTarget);
    if (!pTarget) {
        return kUseOver;
    }
    // Only its PAD_DOWN acts, so that one waits until the character is free.
    if (!s_tPress.bOpen && !CanAct(pPlayer, D2Common::Units::GetLeftSkill(pPlayer))) {
        return kUseWait;
    }
    const PadPressResult eResult = PadInteract(s_tPress.bOpen ? PAD_HOLD : PAD_DOWN, pTarget, GAME::Game::GetGlobalAlwaysRun());
    if (eResult == PAD_PRESS_BUSY && !s_tPress.bOpen) {
        PadInteract(PAD_UP, nullptr, FALSE);
        return kUseWait;
    }
    s_tPress.bOpen = s_tPress.bOpen || eResult == PAD_PRESS_DONE;
    return eResult == PAD_PRESS_DONE ? kUseTaken : kUseWait;
}

D2UnitStrc* FindInteractFirst(const Pad::Intent& tIntent);
void AimInteract(D2UnitStrc* pThing);

void StepPress(D2UnitStrc* pPlayer, const Pad::Intent& tIntent, uint32_t nTick) {
    if (s_tPress.eKind == kPressNone) {
        return;
    }
    if (!s_tPress.bTicked) {
        s_tPress.bTicked = true;
        s_tPress.nTick = nTick;
    }
    if (s_tPress.bReleased && nTick - s_tPress.nTick > kBufferTicks) {
        EndPress();
        return;
    }
    // The character was busy, and an enemy came before the walk to the chosen item began.
    if (s_tPress.bPicked && !s_tPress.bOpen && IsEnemyOnScreen()) {
        AimInteract(FindInteractFirst(tIntent));
        if (s_tPress.eKind != kPressInteract) {
            EndPress();
            return;
        }
    }

    const Goal tGoal = WalkGoal(pPlayer);
    const UseResult eResult = s_tPress.eKind == kPressInteract ? UseInteract(pPlayer) : UseSkill(pPlayer, AimOf(tIntent), nTick);
    if (eResult == kUseTaken) {
        // One in reach is taken in passing: the walk to another item goes on, and so does its record.
        if (!s_tPress.bTaken && IsPathTarget(pPlayer, s_tPress.tTarget)) {
            s_tPickWalk = s_tPress.bPicked ? PickWalk{s_tPress.tTarget, WalkGoal(pPlayer)} : PickWalk{};
        }
        s_tPress.bTaken = true;
        // An interaction in reach leaves the character walking: its stop is still owed.
        s_tWalk.bActive = s_tWalk.bActive && !HasActed(pPlayer, tGoal);
        s_tApproach = {ScreenToWorld(tIntent.fMoveX, tIntent.fMoveY), nTick};
    }
    s_tPress.bRefused = eResult == kUseRefused;
    if (eResult == kUseOver || ((s_tPress.bTaken || s_tPress.bRefused) && s_tPress.bReleased)) {
        EndPress();
    }
}

// What the interact button would interact with now. NULL: it does nothing on the controller, and is skill 1 by touch.
D2UnitStrc* FindInteractFirst(const Pad::Intent& tIntent) {
    if (D2UnitStrc* pPicked = FindUnit(s_tPicked)) {
        return pPicked;
    }
    const bool bItemsFirst = AreLabelsShown() && !AreLabelsAlways();
    if (tIntent.eDevice == Pad::kDevicePad) {
        return FindInteractable(AimOf(tIntent), bItemsFirst, IsEnemyOnScreen() ? kInteractFirstTiles + 0.5f : kInteractTiles);  // rounded, as TilesToPlayer is
    }
    D2UnitStrc* pThing = FindInteractable(AimOf(tIntent), bItemsFirst, kInteractTiles);
    // Attack does nothing in a town, so there a thing goes before skill 1 from as far as it can be reached.
    const bool bInTown = pThing && D2Common::DUNGEON::Dungeon::DrlgRoomIsRoomInTown(D2Common::Units::UnitGetRoom(GetPlayerUnitUI()));
    const bool bNear = pThing && (bInTown || TilesToPlayer(pThing) <= kInteractFirstTiles);
    return bNear && !IsEnemyWithin(kEnemyFirstTiles) ? pThing : nullptr;
}

// Gives the interact button's press its target.
void AimInteract(D2UnitStrc* pThing) {
    s_tPress.eKind = pThing ? kPressInteract : kPressSkill;
    s_tPress.tTarget = RefUnit(pThing);
    s_tPress.bPicked = pThing && s_tPicked.nType >= 0;
    s_tPicked = {};
}

void BeginPress(D2UnitStrc* pPlayer, const Pad::Intent& tIntent, Pad::Command eCommand) {
    const bool bInteract = eCommand == Pad::kCmdInteract;
    const bool bDrop = bInteract && HoldsItem(pPlayer);
    D2UnitStrc* pThing = bInteract && !bDrop ? FindInteractFirst(tIntent) : nullptr;
    if (bInteract && !bDrop && !pThing && !UsesFirstSkill(tIntent.eDevice, eCommand)) {
        return;  // another button held goes on
    }
    EndPress();
    s_tPress.eKind = kPressSkill;
    s_tPress.eCommand = eCommand;
    s_tPress.eDevice = tIntent.eDevice;
    s_tPress.bReleased = !IsDown(tIntent, eCommand);
    if (bDrop) {
        s_tPress.bDrop = true;
        s_tPress.bLeftHand = true;
        UseDrop(pPlayer);  // now, not in the next tick: a tap can be over by then
        if (s_tPress.bReleased) {
            EndPress();
        }
        return;
    }
    if (bInteract) {
        AimInteract(pThing);
    }
}

// ---- walking ----

struct WayPoint {
    int nX;
    int nY;
};

// The point fTiles ahead on the character's path, or the path's end when that is nearer.
WayPoint PathAhead(D2UnitStrc* pPlayer, float fTiles) {
    const D2DynamicPathStrc* pPath = pPlayer->pPath.pDynamicPath;
    float fX = static_cast<float>(PlayerX(pPlayer));
    float fY = static_cast<float>(PlayerY(pPlayer));
    float fDone = 0.0f;
    for (int i = pPath->nPathPointIndex; i < pPath->dwPathPoints && fDone < fTiles; i++) {
        const float fDX = pPath->PathPoints[i].nX - fX;
        const float fDY = pPath->PathPoints[i].nY - fY;
        const float fLength = sqrtf(fDX * fDX + fDY * fDY);
        const float fPart = fLength > fTiles - fDone ? (fTiles - fDone) / fLength : 1.0f;
        fX += fDX * fPart;
        fY += fDY * fPart;
        fDone += fLength * fPart;
    }
    return {static_cast<int>(lroundf(fX)), static_cast<int>(lroundf(fY))};
}

// A move to a point close ahead, on the path first, takes the place of the long one, but never of what a click has begun.
// While there is no way to any of them, the character walks on and the stop is still owed.
void StopWalk(D2UnitStrc* pPlayer, bool bWalking, uint32_t nTick) {
    const Goal tGoal = WalkGoal(pPlayer);
    if (!bWalking || IsActionQueued(pPlayer) || !(SameGoal(tGoal, s_tWalk.tGoal) || SameGoal(tGoal, s_tWalk.tEnd))) {
        s_tWalk.bActive = false;
        return;
    }
    if (s_tWalk.nStopTick == nTick) {
        return;
    }
    s_tWalk.nStopTick = nTick;
    const WayPoint tStraight = {PlayerX(pPlayer) + static_cast<int>(lroundf(s_tWalk.tWay.fX * kStopTiles)),
                                PlayerY(pPlayer) + static_cast<int>(lroundf(s_tWalk.tWay.fY * kStopTiles))};
    const WayPoint aPoints[] = {PathAhead(pPlayer, kStopTiles), PathAhead(pPlayer, kStopTiles / 2), tStraight, PathAhead(pPlayer, kMaxStopTiles)};
    for (const WayPoint& tPoint : aPoints) {
        const PadMoveResult eResult = PadMove(tPoint.nX, tPoint.nY, GAME::Game::GetGlobalAlwaysRun(), kMaxStopTiles);
        if (eResult == PAD_MOVE_BUSY) {
            return;
        }
        if (eResult == PAD_MOVE_SENT) {
            s_tWalk.bActive = false;
            return;
        }
    }
}

// The walk under way becomes one whose stop is owed.
void OweStop(D2UnitStrc* pPlayer) {
    s_tWalk = {};
    s_tWalk.bActive = true;
    s_tWalk.tGoal = WalkGoal(pPlayer);
    s_tWalk.tEnd = WalkEnd(pPlayer);
    const float fX = static_cast<float>(s_tWalk.tGoal.nX - PlayerX(pPlayer));
    const float fY = static_cast<float>(s_tWalk.tGoal.nY - PlayerY(pPlayer));
    const float fLength = hypotf(fX, fY);
    if (fLength > 0.0f) {
        s_tWalk.tWay = {fX / fLength, fY / fLength};
    }
}

void SendWalk(D2UnitStrc* pPlayer, Direction2 tDir, bool bWalking, uint32_t nTick) {
    const BOOL bRun = GAME::Game::GetGlobalAlwaysRun();
    const int nTiles = bRun ? kRunTiles : kWalkTiles;
    const float afTurns[] = {0.0f, 30.0f * s_tWalk.fSide, -30.0f * s_tWalk.fSide, 60.0f * s_tWalk.fSide, -60.0f * s_tWalk.fSide};
    PadMoveResult eResult = PAD_MOVE_NO_PATH;
    for (const float fTurn : afTurns) {
        const Direction2 tWay = TurnDirection(tDir, fTurn);
        eResult = PadMove(PlayerX(pPlayer) + static_cast<int>(lroundf(tWay.fX * nTiles)), PlayerY(pPlayer) + static_cast<int>(lroundf(tWay.fY * nTiles)), bRun);
        if (eResult == PAD_MOVE_BUSY) {
            return;
        }
        if (eResult == PAD_MOVE_SENT) {
            s_tWalk.tWay = tWay;
            s_tWalk.tGoal = WalkGoal(pPlayer);
            s_tWalk.tEnd = WalkEnd(pPlayer);
            s_tWalk.fSide = fTurn == 0.0f ? s_tWalk.fSide : fTurn > 0.0f ? 1.0f : -1.0f;
            break;
        }
    }
    // No way there: the walk still under way led somewhere else.
    if (eResult == PAD_MOVE_NO_PATH && s_tWalk.bActive) {
        StopWalk(pPlayer, bWalking, nTick);
    }
    s_tWalk.bActive = true;
    s_tWalk.bSent = eResult == PAD_MOVE_SENT;
    s_tWalk.bRun = bRun != 0;
    s_tWalk.tDir = tDir;
    s_tWalk.nTick = nTick;
}

// bWalking: when the tick began. A refused press can stop the client's character alone, until the next tick.
void StepWalk(D2UnitStrc* pPlayer, const Pad::Intent& tIntent, bool bWalking, uint32_t nTick) {
    const Direction2 tDir = ScreenToWorld(tIntent.fMoveX, tIntent.fMoveY);
    if (IsZero(tDir)) {
        s_tApproach = {};
        if (s_tWalk.bActive) {
            StopWalk(pPlayer, bWalking, nTick);
        }
        return;
    }
    // While a button acts, the stick only aims.
    if (s_tPress.eKind != kPressNone && !s_tPress.bRefused) {
        return;
    }

    if (!IsZero(s_tApproach.tDir)) {
        if (IsActionQueued(pPlayer) && DegreesBetween(s_tApproach.tDir, tDir) < kNewWayDegrees && nTick - s_tApproach.nTick < kApproachTicks) {
            return;
        }
        s_tApproach = {};
    }

    const uint32_t nSince = nTick - s_tWalk.nTick;
    const bool bChanged = DegreesBetween(s_tWalk.tDir, tDir) > kTurnDegrees || s_tWalk.bRun != (GAME::Game::GetGlobalAlwaysRun() != 0) ||
                          (s_tWalk.bSent && !bWalking);
    if (!s_tWalk.bActive || nSince >= kMoveTicks || (bChanged && nSince >= kMinMoveTicks)) {
        SendWalk(pPlayer, tDir, bWalking, nTick);
    }
}

// ---- the item the right stick chooses ----

struct GroundNames {
    Pad::SnapItem aItems[32];  // nId: the item's GUID
    int nCount = 0;
    int IndexOf(const UnitRef& tItem) const {
        for (int i = 0; i < nCount; i++) {
            if (tItem.nType == UNIT_ITEM && aItems[i].nId == tItem.nGUID) {
                return i;
            }
        }
        return -1;
    }
};

// The names last drawn whose items A could take now.
GroundNames ListGroundNames() {
    GroundNames tNames;
    const int nDrawn = UI::ShowItems::ListLabels(tNames.aItems, static_cast<int>(std::size(tNames.aItems)));
    for (int i = 0; i < nDrawn; i++) {
        D2UnitStrc* pItem = FindUnit({UNIT_ITEM, tNames.aItems[i].nId});
        if (pItem && UNIT::CUnit::HitTestScreen(pItem, 0, 0, nullptr) && !IsItemHidden(pItem) && TilesToPlayer(pItem) <= kInteractTiles) {
            tNames.aItems[tNames.nCount++] = tNames.aItems[i];
        }
    }
    return tNames;
}

// Whether the right stick may choose, as far as that can be told without looking for enemies.
bool CanPick(const D2UnitStrc* pPlayer, const Pad::Intent& tIntent) {
    constexpr uint64_t kSkills = (Pad::CommandBit(Pad::kCmdSkill16) << 1) - Pad::CommandBit(Pad::kCmdSkill1);
    return CanStickPick(Pad::GetSettings()) && tIntent.eDevice == Pad::kDevicePad && tIntent.eContext == Pad::kContextGame && AreLabelsShown() &&
           tIntent.fMoveX == 0.0f && tIntent.fMoveY == 0.0f && !(tIntent.nPressed & kSkills) && s_tPress.eKind == kPressNone &&
           !IsActionQueued(pPlayer) && !IsMouseButtonHeld() && !HoldsItem(pPlayer);
}

// Pressing the stick to swap weapons tilts it too.
bool IsAimStickPressed() {
    Pad::PadRaw tRaw;
    Pad::GetPadRaw(&tRaw);
    return (tRaw.nButtons & Pad::ButtonBit(Pad::GetSettings().bSwapSticks ? Pad::kPadL3 : Pad::kPadR3)) != 0;
}

// The real stick, also where no intent of it arrives. While another device is in use only its rest counts: the tilt that takes over begins there.
Pad::Direction StepPickStick(bool bAllowed) {
    float fX, fY;
    if (!Pad::GetAimStick(&fX, &fY) || (Pad::ActiveDevice() != Pad::kDevicePad && PickStick::IsTilted(fX, fY))) {
        return Pad::kDirNone;
    }
    return s_tPickStick.Step(fX, fY, Pad::NowMs(), bAllowed);
}

// Every tick, after the press: what that orders goes first. A new order to the same item clears the record itself, any other one has another goal or target.
void StepPickWalk(D2UnitStrc* pPlayer) {
    if (!IsWalking(pPlayer) || !IsPathTarget(pPlayer, s_tPickWalk.tItem) || !SameGoal(WalkGoal(pPlayer), s_tPickWalk.tGoal)) {
        s_tPickWalk = {};
    } else if (IsEnemyOnScreen()) {
        if (s_tPress.bPicked && s_tPress.tTarget.nType == s_tPickWalk.tItem.nType && s_tPress.tTarget.nGUID == s_tPickWalk.tItem.nGUID) {
            EndPress();  // still held: over with its walk
        }
        s_tPickWalk = {};
        OweStop(pPlayer);
    }
}

// Every frame, before the buttons: only reads the stick, which goes on aiming.
void StepGroundPick(D2UnitStrc* pPlayer, const Pad::Intent& tIntent) {
    const bool bLooks = s_tPicked.nType >= 0 || PickStick::IsTilted(tIntent.fAimX, tIntent.fAimY);
    const bool bAllowed = CanPick(pPlayer, tIntent) && !(bLooks && IsEnemyOnScreen());
    const GroundNames tNames = bAllowed && bLooks ? ListGroundNames() : GroundNames();
    int nFrom = tNames.IndexOf(s_tPicked);
    if (nFrom < 0) {
        s_tPicked = {};
    }
    const bool bStickOnly = bAllowed && !IsPressed(tIntent, Pad::kCmdInteract) && !IsAimStickPressed();
    const Pad::Direction eWay = StepPickStick(bStickOnly && PickStick::IsTilted(tIntent.fAimX, tIntent.fAimY));
    if (eWay == Pad::kDirNone) {
        return;
    }

    if (nFrom < 0) {
        nFrom = tNames.IndexOf(RefUnit(FindInteractFirst(tIntent)));
    }
    float fX = static_cast<float>(D2Common::Units::GetScreenX(pPlayer) - UI::Path::DrawGetWorldOffsetX());
    float fY = static_cast<float>(D2Common::Units::GetScreenY(pPlayer) - UI::Path::DrawGetWorldOffsetY());
    if (nFrom >= 0) {
        const Pad::PadRect& rc = tNames.aItems[nFrom].rc;
        fX = (rc.nLeft + rc.nRight) * 0.5f;
        fY = (rc.nTop + rc.nBottom) * 0.5f;
    }
    const int nNext = Pad::FindSnap(tNames.aItems, tNames.nCount, fX, fY, eWay);
    if (nNext >= 0) {
        s_tPicked = {UNIT_ITEM, tNames.aItems[nNext].nId};
    }
}

// ---- the name bar ----

// Waits while a mouse button is held: its target is the mouse's own.
void HideTarget() {
    if (s_bShowing && !IsMouseButtonHeld()) {
        ClearTarget();
        s_bShowing = false;
    }
}

// Shows what the press goes to, else what a press of the interact button would take now, else skill 1's target: it holds on to no earlier one.
void StepShownTarget(D2UnitStrc* pPlayer, const Pad::Intent& tIntent) {
    const bool bOurs = tIntent.eContext == Pad::kContextGame && tIntent.eDevice != Pad::kDeviceMouse && !Pad::IsTouchPointerDown();
    if (!bOurs) {
        s_tOffer = {};
        HideTarget();
        return;
    }

    D2UnitStrc* pTarget = FindUnit(s_tPress.tTarget);
    const bool bHolds = HoldsItem(pPlayer);
    D2UnitStrc* pOffer = bHolds ? nullptr : s_tPress.eKind == kPressInteract ? pTarget : FindInteractFirst(tIntent);
    s_tOffer = RefUnit(pOffer);
    if (s_tPress.eKind == kPressNone && !bHolds) {
        SkillRef tSkill;
        SkillInfo tInfo;
        pTarget = pOffer;
        if (!pTarget && FirstSkill(pPlayer, &tSkill, &tInfo)) {
            pTarget = FindSkillTarget(tInfo, AimOf(tIntent), {});
        }
    }
    pTarget = pTarget == pPlayer ? nullptr : pTarget;
    ShowTarget(pTarget);
    s_bShowing = true;
}

// ---- buttons ----

void PressCommand(D2UnitStrc* pPlayer, const Pad::Intent& tIntent, Pad::Command eCommand) {
    if (eCommand == Pad::kCmdInteract) {
        BeginPress(pPlayer, tIntent, eCommand);
        return;
    }
    if (eCommand >= Pad::kCmdSkill1 && eCommand <= Pad::kCmdSkill16) {
        UI::SpellSel::PadSkillSlot tSlot;
        if (UI::SpellSel::PadGetSkillSlot(eCommand - Pad::kCmdSkill1, &tSlot) || UsesFirstSkill(tIntent.eDevice, eCommand)) {
            BeginPress(pPlayer, tIntent, eCommand);
        } else if (tSlot.nSkillId == -1 && !UI::ui::GetUIFlag(UI_SKILLSELECT)) {  // open already: another empty button pressed in this step did it
            CmdToggleSkillSelect();
        }
        return;
    }
    if (eCommand >= Pad::kCmdBelt1 && eCommand <= Pad::kCmdBelt4) {
        UI::Panel::PadUseBelt(eCommand - Pad::kCmdBelt1, FALSE);
        return;
    }
    if (eCommand >= Pad::kCmdMercBelt1 && eCommand <= Pad::kCmdMercBelt4) {
        UI::Panel::PadUseBelt(eCommand - Pad::kCmdMercBelt1, TRUE);
        return;
    }
    switch (eCommand) {
        case Pad::kCmdToggleRun:
            UI::CmdTbl::ToggleAlwaysRun();
            break;
        case Pad::kCmdSwapWeapons:
            UI::CmdTbl::SwapWeaponSet();
            break;
        case Pad::kCmdMap:
            CmdToggleAutomap();
            break;
        case Pad::kCmdInventory:
            CmdToggleInventory();
            break;
        case Pad::kCmdCharacter:
            CmdToggleCharScreen();
            break;
        case Pad::kCmdSkillTree:
            CmdToggleSkillTree();
            break;
        case Pad::kCmdQuests:
            CmdToggleQuestLog();
            break;
        case Pad::kCmdSkillList:
            CmdToggleSkillSelect();
            break;
        case Pad::kCmdEscape:
            // Shown labels count as an open panel: the game would only hide them, and a held label button shows them again at once.
            if (AreLabelsShown()) {
                CmdReleaseHoldAltAndClearSelection();
            }
            UI::CmdTbl::ShowEscMenu();
            break;
        default:
            break;
    }
}

// False from the moment the game is being left until the next one is loaded.
bool IsPlaying() {
    return GetPlayerUnitUI() && GAME::Game::ServerLoadingComplete && !GAME::Game::GetExitFlag3();
}

// A finger's walk ends when a menu takes the finger away, as the stick's does: it becomes a walk whose stop is owed.
void TakeFingerWalk() {
    D2UnitStrc* pPlayer = GetPlayerUnitUI();
    if (!IsPlaying() || Pad::ActiveDevice() != Pad::kDeviceTouch || GetContext() != Pad::kContextMenu || !GAME::Game::GetQueuedPrimaryClick()) {
        return;
    }
    GAME::Game::ClearQueuedClicks();  // the release comes only after this frame
    if (!IsWalking(pPlayer) || IsActionQueued(pPlayer)) {
        return;
    }
    OweStop(pPlayer);
}

}  // namespace

bool IsStickPicked(const D2UnitStrc* pItem) {
    return s_tPicked.nType >= 0 && pItem && s_tPicked.nType == static_cast<int>(UnitGetType(pItem)) && s_tPicked.nGUID == static_cast<int>(UnitGetId(pItem));
}

void NoteItemClick(const D2UnitStrc* pUnit) {
    const UnitRef tUnit = RefUnit(pUnit);
    if (tUnit.nType == s_tPickWalk.tItem.nType && tUnit.nGUID == s_tPickWalk.tItem.nGUID) {
        s_tPickWalk = {};
    }
}

const char* InteractWord() {
    const D2UnitStrc* pThing = FindUnit(s_tOffer);
    return IsPlayerDead() ? "Interact" : !pThing ? nullptr : UnitGetType(pThing) == UNIT_ITEM ? "Pick up" : "Interact";
}

int PadButtonSkill(Pad::Command eCommand) {
    D2UnitStrc* pPlayer = GetPlayerUnitUI();
    SkillRef tSkill;
    SkillInfo tInfo;
    return pPlayer && SkillOf(pPlayer, Pad::kDevicePad, eCommand, &tSkill, &tInfo) ? tSkill.nSkillId : -1;
}

void WatchAimStick() {
    StepPickStick(false);
}

bool IsDropOffered() {
    return IsPlaying() && !IsPlayerDead() && GetContext() == Pad::kContextGame && HoldsItem(GetPlayerUnitUI());
}

void StepActions(const Pad::Intent& tIntent, uint32_t nTick, bool bNewTick) {
    D2UnitStrc* pPlayer = GetPlayerUnitUI();
    if (!pPlayer) {
        ReleaseActions();
        return;
    }
    if (UnitGetMode(pPlayer) == eD2PlayerAnimMode_ns::Death || IsPlayerDead()) {
        if (IsPlayerDead() && (IsPressed(tIntent, Pad::kCmdInteract) || IsPressed(tIntent, Pad::kCmdEscape))) {
            Pad::TapKey(Pad::kKeyEscape);
        }
        WatchAimStick();
        return;
    }

    if (s_tPress.eKind != kPressNone && (tIntent.nCancelled & Pad::CommandBit(s_tPress.eCommand))) {
        EndPress();  // taken away, not let go: a press still waiting must not act later
    } else if (s_tPress.eKind != kPressNone && !s_tPress.bReleased && IsReleased(tIntent, s_tPress.eCommand)) {
        s_tPress.bReleased = true;
        if (s_tPress.bTaken || s_tPress.bDrop) {
            EndPress();
        }
    }
    StepGroundPick(pPlayer, tIntent);
    for (int nCommand = 0; nCommand < Pad::kFirstMenuCommand; nCommand++) {
        if (IsPressed(tIntent, static_cast<Pad::Command>(nCommand))) {
            PressCommand(pPlayer, tIntent, static_cast<Pad::Command>(nCommand));
        }
    }
    // A button has opened a menu, which pauses single player: the next frame steps it, and the stop still owed.
    if (tIntent.eContext == Pad::kContextGame && GetContext() != Pad::kContextGame) {
        ReleaseActions();
        return;
    }
    // At once, not with the next tick: a frame drawn before that selects the item label under the finger, and this would clear it.
    if (Pad::IsTouchPointerDown()) {
        HideTarget();
    }
    const bool bWalking = IsWalking(pPlayer);
    if (!bNewTick) {
        // The stick can be let go in any frame of a tick; a stop that waits for the next one costs a tile at a run.
        // A character that stands now may be one that a refused press stopped: only the next tick can tell.
        if (tIntent.eContext == Pad::kContextGame && bWalking && IsZero(ScreenToWorld(tIntent.fMoveX, tIntent.fMoveY))) {
            StepWalk(pPlayer, tIntent, bWalking, nTick);
        }
        return;
    }

    StepAuraReturn(pPlayer, nTick);  // before a waiting press opens
    StepPress(pPlayer, tIntent, nTick);
    StepPickWalk(pPlayer);
    StepWalk(pPlayer, tIntent, bWalking, nTick);
    StepShownTarget(pPlayer, tIntent);
    if (tIntent.eContext == Pad::kContextGame) {
        StepAutoPickup(nTick, s_tPress.eKind != kPressNone || IsActionQueued(pPlayer) || IsMouseActing());
    }
}

void ReleaseActions() {
    EndPress();
    s_tApproach = {};
    s_tPickStick.Interrupt();
    s_tPicked = {};
    s_tOffer = {};
    HideTarget();
    TakeFingerWalk();
    // Ticks start again in the next game. The mouse taking over leaves the stop owed: the character would walk on by itself.
    if (!IsPlaying()) {
        s_tWalk = {};
        s_tPickWalk = {};
    }
    // Death, a menu and another act only put the aura off. With the mouse in charge, the selected skill is the player's own choice.
    if (!IsPlaying() || Pad::ActiveDevice() == Pad::kDeviceMouse) {
        s_tAuraReturn = {};
    }
}

}  // namespace D2Client::Input

#endif  // !defined(_WIN32) && D2_BACKEND_POSIX
