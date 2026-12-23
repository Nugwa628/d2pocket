// A scripted call of the pad entry and of targeting in a running game: D2_PAD_TEST lists the steps, as in "walk 10 0,left,npc" (kSteps).
#include "Source/D2Client/Input/PadGame.h"

#if !defined(_WIN32) && D2_BACKEND_POSIX

#include "Source/D2Client/D2Client.globals.h"
#include "Source/D2Client/Engine/Cursor.h"
#include "Source/D2Client/Game/Game.h"
#include "Source/D2Client/Game/Msg.h"
#include "Source/D2Client/Game/Select.h"
#include "Source/D2Client/UI/Text.h"
#include "Source/D2Client/UI/ui.h"
#include "Source/D2Client/Unit/CUnit.h"
#include "Source/D2Client/Unit/Player.h"
#include "Source/D2Common/D2MonStatsTxt.h"
#include "Source/D2Common/D2RoomStrc.h"
#include "Source/D2Common/D2UnitStrc.h"
#include "Source/D2Common/DataTbls/MonsterTbls.h"
#include "Source/D2Common/Dungeon/Dungeon.h"
#include "Source/D2Common/Inventory/Inventory.h"
#include "Source/D2Common/Skills/Skills.h"
#include "Source/D2Common/Stats/StatsEx.h"
#include "Source/D2Common/Units/Units.h"
#include "Source/D2Headers/D2UnitAccess.h"

#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

namespace D2Client::Input {

namespace {

using namespace UNIT::Player;

enum Result { kRunning, kPassed, kFailed };

struct Point {
    int nX;
    int nY;
};

// The step running now; everything after nArg is zero when it starts.
struct Run {
    const char* szNext;  // the rest of the list
    int nFailed;
    char szStep[64];
    char szVerb[16];
    int nArg[2];
    int nArgs;
    int nTicks;  // since it started
    int nPhase;
    int nPhaseTick;
    int nTries;
    int nLife;
    int nMode;
    Point tStart;
    Point tGoal;
    UnitRef tTarget;
};

Run g_tRun;

D2UnitStrc* Player() {
    return GetPlayerUnitUI();
}

Point PlaceOf(D2UnitStrc* pUnit) {
    return {D2Common::Units::GetXPosFromDynamicPathUnit(pUnit), D2Common::Units::GetYPosFromDynamicPathUnit(pUnit)};
}

int Distance(Point tA, Point tB) {
    const int nX = abs(tA.nX - tB.nX);
    const int nY = abs(tA.nY - tB.nY);
    return nX > nY ? nX : nY;
}

int LifeOf(D2UnitStrc* pUnit) {
    return D2Common::Stats::StatsEx::GetUnitStat(pUnit, UNITSTAT_hitpoints, 0);
}

bool IsMoving(D2UnitStrc* pUnit) {
    const int nMode = UnitGetMode(pUnit);
    return nMode == eD2PlayerAnimMode_ns::Walk || nMode == eD2PlayerAnimMode_ns::Run || nMode == eD2PlayerAnimMode_ns::TownWalk;
}

bool IsStanding(D2UnitStrc* pUnit) {
    const int nMode = UnitGetMode(pUnit);
    return nMode == eD2PlayerAnimMode_ns::Neutral || nMode == eD2PlayerAnimMode_ns::TownNeutral;
}

// One log line: the step, the tick, where the player is and what it does, whether the cursor is on the control bar.
void Log(const char* szFormat, ...) {
    char szText[256];
    va_list tArgs;
    va_start(tArgs, szFormat);
    vsnprintf(szText, sizeof(szText), szFormat, tArgs);
    va_end(tArgs);
    const Point tAt = PlaceOf(Player());
    fprintf(stderr, "PadTest [%s] tick %d at %d,%d mode %d life %d%s: %s\n", g_tRun.szStep, GAME::Game::GetEntryIndex(), tAt.nX, tAt.nY,
            (int)UnitGetMode(Player()), LifeOf(Player()) >> 8,
            Cursor::GetMouseY() > UI::ui::DrawGetBottomPanelY() ? "" : " CURSOR OFF THE BAR", szText);
}

void NextPhase() {
    g_tRun.nPhase++;
    g_tRun.nPhaseTick = g_tRun.nTicks;
}

int PhaseTicks() {
    return g_tRun.nTicks - g_tRun.nPhaseTick;
}

const char* MoveName(PadMoveResult eResult) {
    return eResult == PAD_MOVE_SENT ? "SENT" : eResult == PAD_MOVE_NO_PATH ? "NO_PATH" : "BUSY";
}

PadMoveResult Move(Point tTo, BOOL bRun) {
    const PadMoveResult eResult = PadMove(tTo.nX, tTo.nY, bRun);
    Log("PadMove to %d,%d%s: %s", tTo.nX, tTo.nY, bRun ? " running" : "", MoveName(eResult));
    return eResult;
}

// ---- units: the nearest of a kind in the rooms around ----

D2UnitStrc* UnitOf(const UnitRef& tRef) {
    return tRef.nType < 0 ? nullptr : UNIT::CUnit::UnitGetFromId(tRef.nGUID, (eD2UnitType)tRef.nType);
}

bool IsTownNpc(D2UnitStrc* pUnit) {
    if (UnitGetType(pUnit) != UNIT_MONSTER) {
        return false;
    }
    const D2MonStatsTxt* pStats = D2Common::DATATBLS::MonsterTbls::MonStatsGetLine(UnitGetClass(pUnit));
    return pStats && (pStats->aFlagBytes[1] & 3) == 3;  // npc and interact
}

bool IsEnemy(D2UnitStrc* pUnit) {
    return UnitGetType(pUnit) == UNIT_MONSTER && !UNIT::CUnit::IsActive(pUnit) && (pUnit->eUnitFlags & UNITFLAG_CANBEATTACKED) &&
           !IsTownNpc(pUnit) && UNIT::CUnit::CanInteractWith(Player(), pUnit);
}

bool IsGroundItem(D2UnitStrc* pUnit) {
    return UnitGetType(pUnit) == UNIT_ITEM && (pUnit->eUnitFlags & UNITFLAG_TARGETABLE);
}

bool IsObject(D2UnitStrc* pUnit) {
    return UnitGetType(pUnit) == UNIT_OBJECT && (pUnit->eUnitFlags & UNITFLAG_TARGETABLE) &&
           (!g_tRun.nArgs || (int)UnitGetClass(pUnit) == g_tRun.nArg[0]);
}

D2UnitStrc* Nearest(bool (*pfnWanted)(D2UnitStrc*)) {
    D2UnitStrc* pBest = nullptr;
    const Point tAt = PlaceOf(Player());
    D2RoomStrc* pRoom = D2Common::Units::UnitGetRoom(Player());
    if (!pRoom) {
        return nullptr;
    }
    D2RoomStrc** ppRooms;
    int nRooms;
    D2Common::DUNGEON::Dungeon::DrlgRoomGetAdjacentRoomsList(pRoom, &ppRooms, &nRooms);
    for (int i = 0; i < nRooms; i++) {
        for (D2UnitStrc* pUnit = ppRooms[i]->pUnitList; pUnit; pUnit = pUnit->pRoomNext) {
            if (pfnWanted(pUnit) && (!pBest || Distance(tAt, PlaceOf(pUnit)) < Distance(tAt, PlaceOf(pBest)))) {
                pBest = pUnit;
            }
        }
    }
    return pBest;
}

void SetTarget(D2UnitStrc* pUnit) {
    g_tRun.tTarget = {(int)UnitGetType(pUnit), (int)UnitGetId(pUnit)};
    const Point tAt = PlaceOf(pUnit);
    Log("target type %d class %d id %d at %d,%d mode %d, %d tiles away", (int)UnitGetType(pUnit), (int)UnitGetClass(pUnit), (int)UnitGetId(pUnit),
        tAt.nX, tAt.nY, (int)UnitGetMode(pUnit), Distance(PlaceOf(Player()), tAt));
}

// ---- moving ----

// walk DX DY, run DX DY: to a point that far from here.
Result StepMove(Run& r, BOOL bRun) {
    D2UnitStrc* pPlayer = Player();
    if (r.nPhase == 0) {
        r.tGoal = {r.tStart.nX + r.nArg[0], r.tStart.nY + r.nArg[1]};
        if (Move(r.tGoal, bRun) == PAD_MOVE_SENT) {
            NextPhase();
        }
        return r.nTicks > 50 ? kFailed : kRunning;
    }
    if (PhaseTicks() == 5) {
        Log("under way");
    }
    if (PhaseTicks() < 5 || (IsMoving(pPlayer) && PhaseTicks() < 250)) {
        return kRunning;
    }
    Log("stopped, asked for %d,%d", r.tGoal.nX, r.tGoal.nY);
    return Distance(PlaceOf(pPlayer), r.tGoal) <= 1 ? kPassed : kFailed;
}

Result StepWalk(Run& r) {
    return StepMove(r, FALSE);
}

Result StepRun(Run& r) {
    return StepMove(r, TRUE);
}

// replace DX DY: sets out that way, then after 8 ticks to the opposite side.
Result StepReplace(Run& r) {
    if (r.nPhase == 0) {
        Move({r.tStart.nX + r.nArg[0], r.tStart.nY + r.nArg[1]}, FALSE);
        NextPhase();
    } else if (r.nPhase == 1 && PhaseTicks() == 8) {
        r.tGoal = {r.tStart.nX - r.nArg[0], r.tStart.nY - r.nArg[1]};
        if (Move(r.tGoal, FALSE) != PAD_MOVE_SENT) {
            return kFailed;
        }
        NextPhase();
    } else if (r.nPhase == 2 && PhaseTicks() >= 5 && !IsMoving(Player())) {
        Log("stopped, the second point was %d,%d", r.tGoal.nX, r.tGoal.nY);
        return Distance(PlaceOf(Player()), r.tGoal) <= 1 ? kPassed : kFailed;
    }
    return r.nTicks > 250 ? kFailed : kRunning;
}

// wall DX DY: on that way until there is no path.
Result StepWall(Run& r) {
    if (IsMoving(Player()) && PhaseTicks() < 100) {
        return kRunning;
    }
    r.nPhaseTick = r.nTicks;
    const Point tAt = PlaceOf(Player());
    const PadMoveResult eResult = Move({tAt.nX + r.nArg[0], tAt.nY + r.nArg[1]}, FALSE);
    return eResult == PAD_MOVE_NO_PATH ? kPassed : ++r.nTries > 60 ? kFailed : kRunning;
}

// goto X Y: to a world point, in stretches the path search can take, around what is in the way.
Result StepGoto(Run& r) {
    const Point tAt = PlaceOf(Player());
    const Point tGoal = {r.nArg[0], r.nArg[1]};
    const int nLeft = Distance(tAt, tGoal);
    if (nLeft <= 2) {
        return kPassed;
    }
    if (IsMoving(Player()) && PhaseTicks() < 20) {
        return kRunning;
    }
    r.nPhaseTick = r.nTicks;
    const int nHop = nLeft < 14 ? nLeft : 14;
    static const float kTurns[] = {0, 30, -30, 60, -60, 90, -90};
    const Direction2 tDir = {(float)(tGoal.nX - tAt.nX) / nLeft, (float)(tGoal.nY - tAt.nY) / nLeft};
    for (float fTurn : kTurns) {
        const float fSin = sinf(fTurn * 0.01745329f);
        const float fCos = cosf(fTurn * 0.01745329f);
        const Point tTo = {tAt.nX + (int)lroundf((tDir.fX * fCos - tDir.fY * fSin) * nHop),
                           tAt.nY + (int)lroundf((tDir.fX * fSin + tDir.fY * fCos) * nHop)};
        if (Move(tTo, TRUE) != PAD_MOVE_NO_PATH) {
            break;
        }
    }
    return ++r.nTries > 80 ? kFailed : kRunning;
}

// ---- skills ----

// left, right: holds that hand's skill on the nearest enemy until its life falls. The target is lost only when it dies.
Result StepAttack(Run& r, BOOL bLeftHand) {
    if (r.nPhase == 0) {
        D2UnitStrc* pEnemy = Nearest(IsEnemy);
        if (!pEnemy) {
            return r.nTicks > 100 ? kFailed : kRunning;
        }
        D2SkillStrc* pSkill = bLeftHand ? D2Common::Units::GetLeftSkill(Player()) : D2Common::Units::GetRightSkill(Player());
        SetTarget(pEnemy);
        r.nLife = LifeOf(pEnemy);
        Log("skill %d, enemy life %d", (int)D2Common::Skills::GetSkillId(pSkill, "PadTestCall.cpp", 0), r.nLife);
        NextPhase();
    }

    D2UnitStrc* pEnemy = UnitOf(r.tTarget);
    const int nLife = pEnemy && !UNIT::CUnit::IsActive(pEnemy) ? LifeOf(pEnemy) : 0;
    if (nLife < r.nLife) {
        PadSkill(bLeftHand, PAD_UP, nullptr, 0, 0, FALSE, FALSE);
        Log("enemy life %d -> %d, %d tiles away, %d ticks after the press", r.nLife, nLife,
            pEnemy ? Distance(PlaceOf(Player()), PlaceOf(pEnemy)) : -1, PhaseTicks());
        return kPassed;
    }
    if (r.nTicks > 300) {
        PadSkill(bLeftHand, PAD_UP, nullptr, 0, 0, FALSE, FALSE);
        Log("enemy life still %d", nLife);
        return kFailed;
    }

    const PadPhase ePhase = r.nPhase == 1 ? PAD_DOWN : PAD_HOLD;
    const BOOL bDone = PadSkill(bLeftHand, ePhase, pEnemy, 0, 0, TRUE, FALSE);
    if ((ePhase == PAD_DOWN && (bDone || !r.nTries)) || (ePhase == PAD_HOLD && r.nMode != (int)UnitGetMode(Player()))) {
        Log("PadSkill %s: %d", ePhase == PAD_DOWN ? "DOWN" : "HOLD", bDone);
    }
    r.nTries++;
    r.nMode = UnitGetMode(Player());
    if (ePhase == PAD_DOWN && bDone) {
        r.nPhase++;
    }
    return kRunning;
}

Result StepLeft(Run& r) {
    return StepAttack(r, TRUE);
}

Result StepRight(Run& r) {
    return StepAttack(r, FALSE);
}

// swing HAND (0 right, 1 left): standing still at a point 10 tiles off, with no target.
Result StepSwing(Run& r) {
    const BOOL bLeftHand = r.nArg[0];
    if (r.nPhase == 0) {
        const BOOL bDone = PadSkill(bLeftHand, PAD_DOWN, nullptr, r.tStart.nX + 10, r.tStart.nY, FALSE, TRUE);
        Log("PadSkill DOWN in place: %d", bDone);
        if (bDone) {
            NextPhase();
        }
        return r.nTicks > 50 ? kFailed : kRunning;
    }
    if (!IsStanding(Player()) && !IsMoving(Player())) {
        r.nMode = UnitGetMode(Player());
    }
    if (PhaseTicks() == 1) {
        PadSkill(bLeftHand, PAD_UP, nullptr, 0, 0, FALSE, FALSE);
    }
    if (PhaseTicks() < 30) {
        return kRunning;
    }
    Log("swung in mode %d, was at %d,%d", r.nMode, r.tStart.nX, r.tStart.nY);
    return r.nMode && Distance(PlaceOf(Player()), r.tStart) == 0 ? kPassed : kFailed;
}

// ---- interacting ----

int CountItems() {
    int nItems = 0;
    for (D2UnitStrc* pItem = D2Common::INVENTORY::Inventory::GetFirstItem(Player()->pInventory); pItem;
         pItem = D2Common::INVENTORY::Inventory::GetNextItem(pItem)) {
        nItems++;
    }
    return nItems;
}

bool HasItem(int nGUID) {
    for (D2UnitStrc* pItem = D2Common::INVENTORY::Inventory::GetFirstItem(Player()->pInventory); pItem;
         pItem = D2Common::INVENTORY::Inventory::GetNextItem(pItem)) {
        if ((int)UnitGetId(pItem) == nGUID) {
            return true;
        }
    }
    return false;
}

// drop: takes an item out of the inventory by packet, then drops it with the left hand's press.
Result StepDrop(Run& r) {
    D2UnitStrc* pHeld = D2Common::INVENTORY::Inventory::INVENTORYGetHandItem(Player()->pInventory);
    if (r.nPhase == 0) {
        D2UnitStrc* pItem = D2Common::INVENTORY::Inventory::GetFirstItem(Player()->pInventory);
        while (pItem && UnitGetMode(pItem) != 0) {  // 0: stored in the grid
            pItem = D2Common::INVENTORY::Inventory::GetNextItem(pItem);
        }
        if (!pItem) {
            return kFailed;
        }
        SetTarget(pItem);
        GAME::Msg::D2GSSendInt(0x19, UnitGetId(pItem));
        NextPhase();
    } else if (r.nPhase == 1 && pHeld) {
        Log("item %d on the cursor, PadMove: %s", (int)UnitGetId(pHeld), MoveName(PadMove(r.tStart.nX + 5, r.tStart.nY, FALSE)));
        const BOOL bDone = PadSkill(TRUE, PAD_DOWN, nullptr, r.tStart.nX + 5, r.tStart.nY, FALSE, FALSE);
        const BOOL bHeld = PadSkill(TRUE, PAD_HOLD, nullptr, r.tStart.nX + 5, r.tStart.nY, FALSE, FALSE);
        Log("PadSkill DOWN: %d, HOLD: %d", bDone, bHeld);
        NextPhase();
    } else if (r.nPhase == 2) {
        // Held on: the press ended with the drop, so this must do nothing.
        PadSkill(TRUE, PAD_HOLD, nullptr, r.tStart.nX + 5, r.tStart.nY, FALSE, FALSE);
        if (PhaseTicks() == 30) {
            PadSkill(TRUE, PAD_UP, nullptr, 0, 0, FALSE, FALSE);
            D2UnitStrc* pItem = UnitOf(r.tTarget);
            Log("cursor %s, item %s", pHeld ? "still holds it" : "empty", pItem && IsGroundItem(pItem) ? "on the ground" : "not on the ground");
            return !pHeld && pItem && IsGroundItem(pItem) && Distance(PlaceOf(Player()), r.tStart) == 0 ? kPassed : kFailed;
        }
    }
    return r.nTicks > 200 ? kFailed : kRunning;
}

// Presses on the nearest unit of a kind, lets go the tick after, and waits for pfnDone.
Result StepInteract(Run& r, bool (*pfnWanted)(D2UnitStrc*), bool (*pfnDone)(Run&)) {
    if (r.nPhase == 0) {
        D2UnitStrc* pUnit = Nearest(pfnWanted);
        if (!pUnit) {
            Log("nothing to interact with");
            return kFailed;
        }
        SetTarget(pUnit);
        r.nMode = UnitGetMode(pUnit);
        Log("%d items carried", CountItems());
        NextPhase();
    }
    if (r.nPhase == 1) {
        const BOOL bDone = PadInteract(PAD_DOWN, UnitOf(r.tTarget), FALSE);
        Log("PadInteract DOWN: %d", bDone);
        if (bDone) {
            NextPhase();
        }
    } else {
        if (PhaseTicks() == 1) {
            PadInteract(PAD_UP, nullptr, FALSE);
        }
        if (pfnDone(r)) {
            return kPassed;
        }
    }
    return r.nTicks > 250 ? kFailed : kRunning;
}

// pickup: the nearest item on the ground.
Result StepPickup(Run& r) {
    return StepInteract(r, IsGroundItem, [](Run& rNow) {
        const bool bHas = HasItem(rNow.tTarget.nGUID);
        if (bHas) {
            Log("item %d in the inventory, %d items carried", rNow.tTarget.nGUID, CountItems());
        }
        return bHas;
    });
}

// cancel DX DY: presses on the nearest item on the ground and, on the way there, moves elsewhere instead.
Result StepCancel(Run& r) {
    D2UnitStrc* pItem = r.nPhase ? UnitOf(r.tTarget) : Nearest(IsGroundItem);
    if (!pItem) {
        return kFailed;
    }
    if (r.nPhase == 0) {
        SetTarget(pItem);
        Log("PadInteract DOWN: %d", PadInteract(PAD_DOWN, pItem, FALSE));
        NextPhase();
    } else if (r.nPhase == 1 && PhaseTicks() == 5) {
        Log("under way, interaction queued: %d", CheckPendingInteraction(r.tTarget.nType, r.tTarget.nGUID));
        PadInteract(PAD_UP, nullptr, FALSE);
        r.tGoal = {r.tStart.nX + r.nArg[0], r.tStart.nY + r.nArg[1]};
        if (Move(r.tGoal, FALSE) != PAD_MOVE_SENT) {
            return kFailed;
        }
        NextPhase();
    } else if (r.nPhase == 2 && PhaseTicks() >= 5 && !IsMoving(Player())) {
        Log("stopped, asked for %d,%d, item %s", r.tGoal.nX, r.tGoal.nY, IsGroundItem(pItem) ? "still on the ground" : "taken");
        return Distance(PlaceOf(Player()), r.tGoal) <= 1 && IsGroundItem(pItem) ? kPassed : kFailed;
    }
    return r.nTicks > 250 ? kFailed : kRunning;
}

// object [CLASS]: the nearest one, of that class.
Result StepObject(Run& r) {
    return StepInteract(r, IsObject, [](Run& rNow) {
        D2UnitStrc* pObject = UnitOf(rNow.tTarget);
        const bool bWaypoint = UI::ui::GetUIFlag(UI_WAYPOINT);
        const bool bChanged = pObject && (int)UnitGetMode(pObject) != rNow.nMode;
        if (bWaypoint || bChanged) {
            Log("object mode %d -> %d, waypoint panel %d", rNow.nMode, pObject ? (int)UnitGetMode(pObject) : -1, bWaypoint);
        }
        return bWaypoint || bChanged;
    });
}

// npc: the nearest one in town.
Result StepNpc(Run& r) {
    return StepInteract(r, IsTownNpc, [](Run&) {
        // The first talk is a scrolling text, without the menu.
        const bool bMenu = UI::ui::GetUIFlag(UI_NPCMENU);
        const bool bSpeech = UI::Text::IsScrollingTextActive();
        if (bMenu || bSpeech) {
            Log("the NPC answers: menu %d, speech %d", bMenu, bSpeech);
        }
        return bMenu || bSpeech;
    });
}

// ---- the press state ----

// press: DOWN and UP in one frame, then UP and DOWN in one frame. A HOLD after the last UP would swing if a press were still open.
Result StepPress(Run& r) {
    const auto Skill = [&](PadPhase ePhase) { return PadSkill(TRUE, ePhase, nullptr, r.tStart.nX + 10, r.tStart.nY, FALSE, TRUE); };
    switch (r.nPhase) {
        case 0: {
            const BOOL bDown = Skill(PAD_DOWN);
            const BOOL bUp = Skill(PAD_UP);
            Log("DOWN %d, UP %d in one frame", bDown, bUp);
            NextPhase();
            break;
        }
        case 2:
            Log("DOWN %d", Skill(PAD_DOWN));
            NextPhase();
            break;
        case 3:
            if (IsStanding(Player()) && PhaseTicks() > 5) {
                const BOOL bUp = Skill(PAD_UP);
                const BOOL bDown = Skill(PAD_DOWN);
                Log("UP %d, DOWN %d in one frame", bUp, bDown);
                if (!bDown || IsStanding(Player())) {
                    return kFailed;
                }
                Skill(PAD_UP);
                NextPhase();
            }
            break;
        default:  // 1 and 4: the swing ends, then 25 ticks of HOLD do nothing
            if (!r.nTries && !IsStanding(Player())) {
                break;
            }
            Skill(PAD_HOLD);
            if (!IsStanding(Player())) {
                Log("HOLD after UP acted");
                return kFailed;
            }
            if (++r.nTries > 25) {
                Log("25 HOLDs after UP did nothing, a unit selection is %s", GAME::Select::HasSelectedUnit() ? "set" : "not set");
                r.nTries = 0;
                if (r.nPhase == 4) {
                    return kPassed;
                }
                NextPhase();
            }
            break;
    }
    return r.nTicks > 400 ? kFailed : kRunning;
}

// wait TICKS: logs what goes on meanwhile, for a script that uses the mouse.
Result StepWait(Run& r) {
    if (r.nTicks % 10 == 0) {
        D2UnitStrc* pSelected = GAME::Select::GetSelectedUnit();
        Log("selected type %d class %d life %d", pSelected ? (int)UnitGetType(pSelected) : -1, pSelected ? (int)UnitGetClass(pSelected) : -1,
            pSelected ? LifeOf(pSelected) : 0);
    }
    return r.nTicks >= r.nArg[0] ? kPassed : kRunning;
}

struct StepEntry {
    const char* szVerb;
    Result (*pfnStep)(Run&);
};

constexpr StepEntry kSteps[] = {
    {"walk", StepWalk}, {"run", StepRun},       {"replace", StepReplace}, {"wall", StepWall},     {"goto", StepGoto},
    {"left", StepLeft}, {"right", StepRight},   {"swing", StepSwing},     {"drop", StepDrop},     {"pickup", StepPickup},
    {"npc", StepNpc},   {"object", StepObject}, {"cancel", StepCancel},   {"press", StepPress},   {"wait", StepWait},
};

const StepEntry* FindStep(const char* szVerb) {
    for (const StepEntry& tEntry : kSteps) {
        if (!strcmp(tEntry.szVerb, szVerb)) {
            return &tEntry;
        }
    }
    return nullptr;
}

// Takes the next step off the list. NULL at its end, which it logs, and for a name it does not know.
const StepEntry* StartStep() {
    const char* szNext = g_tRun.szNext;
    const int nFailed = g_tRun.nFailed;
    g_tRun = {};
    g_tRun.nFailed = nFailed;
    const size_t nLength = strcspn(szNext, ",");
    snprintf(g_tRun.szStep, sizeof(g_tRun.szStep), "%.*s", (int)nLength, szNext);
    g_tRun.szNext = szNext[nLength] ? szNext + nLength + 1 : "";
    const int nRead = sscanf(g_tRun.szStep, "%15s %d %d", g_tRun.szVerb, &g_tRun.nArg[0], &g_tRun.nArg[1]);
    if (nRead < 1) {
        snprintf(g_tRun.szStep, sizeof(g_tRun.szStep), "end");
        Log("%d steps failed", nFailed);
        return nullptr;
    }
    g_tRun.nArgs = nRead - 1;
    g_tRun.tStart = PlaceOf(Player());
    const StepEntry* pEntry = FindStep(g_tRun.szVerb);
    Log(pEntry ? "starts" : "no such step: the run stops here");
    return pEntry;
}

}  // namespace

void PadTestCall() {
    static const char* s_szTest = getenv("D2_PAD_TEST");
    if (!s_szTest || !*s_szTest) {
        return;
    }

    static bool s_bStarted;
    static const StepEntry* s_pStep;
    static int s_nLastTick;
    static bool s_bTriedWithoutPlayer;
    if (!Player() && !s_bTriedWithoutPlayer) {
        s_bTriedWithoutPlayer = true;
        const BOOL bUp = PadSkill(TRUE, PAD_UP, nullptr, 0, 0, FALSE, FALSE) && PadInteract(PAD_UP, nullptr, FALSE);
        fprintf(stderr, "PadTest: without a player: UP %d, DOWN %d, PadInteract DOWN %d, PadMove %s\n", bUp,
                PadSkill(TRUE, PAD_DOWN, nullptr, 1, 1, FALSE, FALSE), PadInteract(PAD_DOWN, nullptr, FALSE), MoveName(PadMove(1, 1, FALSE)));
    }
    if (!GAME::Game::ServerLoadingComplete || !Player() || GAME::Game::GetEntryIndex() == s_nLastTick) {
        return;
    }
    s_nLastTick = GAME::Game::GetEntryIndex();
    if (!s_bStarted) {
        // The script needs a moment to park the cursor.
        if (s_nLastTick < 75) {
            return;
        }
        s_bStarted = true;
        g_tRun.szNext = s_szTest;
        s_pStep = StartStep();
    }
    if (!s_pStep) {
        return;
    }

    const Result eResult = s_pStep->pfnStep(g_tRun);
    g_tRun.nTicks++;
    if (eResult != kRunning) {
        Log(eResult == kPassed ? "PASS" : "FAIL");
        g_tRun.nFailed += eResult == kFailed;
        s_pStep = StartStep();
    }
}

}  // namespace D2Client::Input

#endif  // !defined(_WIN32) && D2_BACKEND_POSIX
