// A scripted call of the pad entry and of targeting in a running game: D2_PAD_TEST lists the steps, as in "walk 10 0,left,npc" (kSteps).
#include "Source/D2Client/Input/PadGame.h"

#if !defined(_WIN32) && D2_BACKEND_POSIX

#include "Source/D2Client/D2Client.globals.h"
#include "Source/D2Client/Engine/Cursor.h"
#include "Source/D2Client/Game/Game.h"
#include "Source/D2Client/Game/Msg.h"
#include "Source/D2Client/Game/Select.h"
#include "Source/D2Client/UI/Inv.h"
#include "Source/D2Client/UI/Path.h"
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
#include "Source/D2Game/D2GameRoot.h"
#include "Source/D2Game/Game/Level.h"
#include "Source/D2Game/Game/Server.h"
#include "Source/D2Game/Monsters/Spawn.h"
#include "Source/D2Headers/D2UnitAccess.h"

#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

namespace D2Client::Input {

namespace {

using namespace UNIT::Player;

enum Result { kRunning, kPassed, kFailed, kNotHere };  // kNotHere: the scene does not offer the case, which is no pass

struct Point {
    int nX;
    int nY;
};

constexpr int kMaxSeen = 64;

// A unit on screen, as the steps list it for themselves.
struct Seen {
    UnitRef tRef;
    int nClass;
    InteractClass eClass;
    float fX;  // from the player, tiles
    float fY;
    float fTiles;
    bool bWall;
    int nLife;
};

struct SeenList {
    Seen a[kMaxSeen];
    int nCount;
};

// The step running now; everything after fArg is zero when it starts.
struct Run {
    const char* szNext;  // the rest of the list
    int nFailed;
    int nNotHere;
    char szStep[64];
    char szVerb[16];
    float fArg[5];
    int nArg[4];  // the first four as whole numbers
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
    SeenList tBefore;  // the enemies when the press began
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

// ---- targeting: each step lists the units and works out the choice for itself, to hold it against Targeting.cpp's ----

constexpr float kDegrees = 57.29578f;
constexpr int kInteractRange = 8;

struct Stick {
    float fX;  // right on the screen
    float fY;  // down
};

bool IsTilted(Stick tStick) {
    return tStick.fX != 0.0f || tStick.fY != 0.0f;
}

// Tiles lie at 2 to 1 on the screen.
Stick StickTo(const Seen& tSeen) {
    const float fX = tSeen.fX - tSeen.fY;
    const float fY = (tSeen.fX + tSeen.fY) / 2;
    const float fLength = hypotf(fX, fY);
    return fLength > 0.0f ? Stick{fX / fLength, fY / fLength} : Stick{1.0f, 0.0f};
}

// Clockwise on the screen from the right, 0 to 359.
int ScreenAngle(Stick tStick) {
    return ((int)lroundf(atan2f(tStick.fY, tStick.fX) * kDegrees) + 360) % 360;
}

float Apart(float fA, float fB) {
    return fabsf(remainderf(fA - fB, 360.0f));
}

// Degrees between a unit and the stick on the screen; without a stick, from where the character faces.
float OffStick(const Seen& tSeen, Stick tStick) {
    if (!IsTilted(tStick)) {
        // The game's 64 directions go round the map, with world +y between 7 and 8.
        const float fFacing = (D2Common::Units::PathGetCurrentDirection(Player()) - 7.5f) * 5.625f / kDegrees;
        Seen tAhead = {};
        tAhead.fX = -sinf(fFacing);
        tAhead.fY = cosf(fFacing);
        tStick = StickTo(tAhead);
    }
    const Stick tTo = StickTo(tSeen);
    return Apart(atan2f(tTo.fY, tTo.fX) * kDegrees, atan2f(tStick.fY, tStick.fX) * kDegrees);
}

bool IsOnScreen(D2UnitStrc* pUnit) {
    const int nX = D2Common::Units::GetScreenX(pUnit) - UI::Path::DrawGetWorldOffsetX();
    const int nY = D2Common::Units::GetScreenY(pUnit) - UI::Path::DrawGetWorldOffsetY();
    return nX >= 0 && nX < UI::ui::ScreenSizeX && nY >= 0 && nY < UI::Inv::ScreenSizeY;
}

bool IsInteractable(D2UnitStrc* pUnit) {
    return IsTownNpc(pUnit) || UnitGetType(pUnit) == UNIT_OBJECT || UnitGetType(pUnit) == UNIT_WARP || UnitGetType(pUnit) == UNIT_ITEM;
}

InteractClass ClassOf(D2UnitStrc* pUnit) {
    const int nType = UnitGetType(pUnit);
    return nType == UNIT_MONSTER ? kInteractNpc : nType == UNIT_OBJECT ? kInteractObject : nType == UNIT_WARP ? kInteractExit : kInteractItem;
}

// The units of a kind on screen that a click could select.
void List(bool (*pfnWanted)(D2UnitStrc*), SeenList* pList) {
    pList->nCount = 0;
    D2RoomStrc* pRoom = D2Common::Units::UnitGetRoom(Player());
    if (!pRoom) {
        return;
    }
    const Point tAt = PlaceOf(Player());
    D2RoomStrc** ppRooms;
    int nRooms;
    D2Common::DUNGEON::Dungeon::DrlgRoomGetAdjacentRoomsList(pRoom, &ppRooms, &nRooms);
    for (int i = 0; i < nRooms; i++) {
        for (D2UnitStrc* pUnit = ppRooms[i]->pUnitList; pUnit && pList->nCount < kMaxSeen; pUnit = pUnit->pRoomNext) {
            if (!pfnWanted(pUnit) || !UNIT::CUnit::HitTestScreen(pUnit, 0, 0, nullptr) || !IsOnScreen(pUnit)) {
                continue;
            }
            Seen& tSeen = pList->a[pList->nCount++];
            tSeen.tRef = {(int)UnitGetType(pUnit), (int)UnitGetId(pUnit)};
            tSeen.nClass = UnitGetClass(pUnit);
            tSeen.eClass = ClassOf(pUnit);
            tSeen.fX = (float)(PlaceOf(pUnit).nX - tAt.nX);
            tSeen.fY = (float)(PlaceOf(pUnit).nY - tAt.nY);
            tSeen.fTiles = hypotf(tSeen.fX, tSeen.fY);
            tSeen.bWall = D2Common::Units::TestCollisionBetweenInteractingUnits(Player(), pUnit, COLLIDE_WALL | COLLIDE_DOOR);
            tSeen.nLife = LifeOf(pUnit);
        }
    }
}

void LogList(const SeenList& tList) {
    Log("%d on screen", tList.nCount);
    for (int i = 0; i < tList.nCount; i++) {
        const Seen& t = tList.a[i];
        Log("  type %d class %d id %d: %.1f tiles away at %+.0f,%+.0f, screen angle %d, %s, life %d", t.tRef.nType, t.nClass, t.tRef.nGUID, t.fTiles,
            t.fX, t.fY, ScreenAngle(StickTo(t)), t.bWall ? "WALL between" : "no wall", t.nLife);
    }
}

int IndexOf(const SeenList& tList, const UnitRef& tRef) {
    for (int i = 0; i < tList.nCount; i++) {
        if (tList.a[i].tRef.nType == tRef.nType && tList.a[i].tRef.nGUID == tRef.nGUID) {
            return i;
        }
    }
    return -1;
}

// The nearest in range, -1 for none; those behind a wall only when there is no other.
int NearestSeen(const SeenList& tList, int nRange, Stick tRight) {
    int nBest = -1;
    for (int i = 0; i < tList.nCount; i++) {
        const Seen& t = tList.a[i];
        if (t.fTiles > nRange || (IsTilted(tRight) && OffStick(t, tRight) > 20.0f)) {
            continue;
        }
        if (nBest < 0 || (t.bWall != tList.a[nBest].bWall ? !t.bWall : t.fTiles < tList.a[nBest].fTiles)) {
            nBest = i;
        }
    }
    return nBest;
}

// The rule for enemies: the held one; else the nearest, and of those within 2 tiles of it the one the left stick points at most.
int ExpectEnemy(const SeenList& tList, int nRange, Stick tLeft, Stick tRight, const UnitRef& tHeld) {
    const int nHeld = IndexOf(tList, tHeld);
    if (nHeld >= 0 && tList.a[nHeld].fTiles <= nRange && (!IsTilted(tRight) || OffStick(tList.a[nHeld], tRight) <= 20.0f)) {
        return nHeld;
    }
    const int nNearest = NearestSeen(tList, nRange, tRight);
    int nBest = nNearest;
    for (int i = 0; i < tList.nCount && nNearest >= 0 && !IsTilted(tRight); i++) {
        const Seen& t = tList.a[i];
        if (t.fTiles <= nRange && t.bWall == tList.a[nNearest].bWall && t.fTiles <= tList.a[nNearest].fTiles + 2.0f &&
            OffStick(t, tLeft) < OffStick(tList.a[nBest], tLeft)) {
            nBest = i;
        }
    }
    return nBest;
}

// The left hand's skill as the actions will describe it; a RANGE in the step replaces its own, for scenes wider than an attack reaches.
bool LeftSkill(int nRange, SkillInfo* pSkill) {
    if (!DescribeSkill(Player(), D2Common::Units::GetLeftSkill(Player()), pSkill) || !(pSkill->nTargets & kTargetEnemy)) {
        Log("the left hand's skill takes no enemy");
        return false;
    }
    if (nRange) {
        pSkill->nRangeTiles = nRange;
    }
    return true;
}

// Asks FindSkillTarget and logs its choice beside the one expected from the list; whether they agree.
bool CheckPick(const SeenList& tList, const SkillInfo& tSkill, Stick tLeft, Stick tRight, const UnitRef& tHeld) {
    const UnitRef tPick = RefUnit(FindSkillTarget(tSkill, {tLeft.fX, tLeft.fY, tRight.fX, tRight.fY}, tHeld));
    const int nExpected = ExpectEnemy(tList, tSkill.nRangeTiles, tLeft, tRight, tHeld);
    const int nWant = nExpected < 0 ? -1 : tList.a[nExpected].tRef.nGUID;
    if (nExpected >= 0) {
        Log("expected %d: %.1f tiles away, %.0f degrees off the %s", nWant, tList.a[nExpected].fTiles, OffStick(tList.a[nExpected], tLeft),
            IsTilted(tLeft) ? "left stick" : "way the character faces");
    }
    Log("skill %d range %d, left stick %.2f,%.2f, right stick %.2f,%.2f, held %d: chosen %d, expected %d", tSkill.nSkillId, tSkill.nRangeTiles,
        tLeft.fX, tLeft.fY, tRight.fX, tRight.fY, tHeld.nGUID, tPick.nGUID, nWant);
    return tPick.nGUID == nWant;
}

// ---- a scene for them: the server runs in this program ----

struct ServerPlayer {
    ::SGAMEDATA* pGame = D2Game::GAME::Server::QServerGetFirstActiveGame();
    D2UnitStrc* pUnit = D2Game::QServerFindUnitInFirstActiveGame(UNIT_PLAYER, UnitGetId(Player()));
    ~ServerPlayer() { D2Game::GAME::Server::LeaveCriticalSectionLastGameServer(); }
};

// The zombies the steps made: number 1 is the first.
UnitRef g_aSpawned[16];
int g_nSpawned;

bool Spawn(int nX, int nY) {
    if (g_nSpawned == 16) {
        return false;
    }
    ServerPlayer tServer;
    const Point tAt = PlaceOf(tServer.pUnit);
    D2UnitStrc* pMonster = D2Game::Monsters::Spawn::SpawnMonster(tServer.pGame, D2Common::Units::UnitGetRoom(tServer.pUnit), 5, tAt.nX + nX, tAt.nY + nY, 1);
    if (pMonster) {
        g_aSpawned[g_nSpawned++] = {UNIT_MONSTER, (int)UnitGetId(pMonster)};
        Log("zombie %d is id %d", g_nSpawned, (int)UnitGetId(pMonster));
    }
    return pMonster != nullptr;
}

UnitRef Zombie(int nNumber) {
    return nNumber > 0 && nNumber <= g_nSpawned ? g_aSpawned[nNumber - 1] : UnitRef{};
}

// N: towards zombie N, -N: away from it, 0: at rest.
Stick StickOf(const SeenList& tList, int nZombie) {
    const int i = IndexOf(tList, Zombie(abs(nZombie)));
    if (i < 0) {
        return {};
    }
    const Stick tStick = StickTo(tList.a[i]);
    return nZombie < 0 ? Stick{-tStick.fX, -tStick.fY} : tStick;
}

// moor: to the Blood Moor.
Result StepMoor(Run& r) {
    if (r.nPhase == 0) {
        ServerPlayer tServer;
        D2Game::GAME::Level::InitLevel(tServer.pGame, tServer.pUnit, LEVEL_BloodMoor, 0);
        NextPhase();
    }
    D2RoomStrc* pRoom = D2Common::Units::UnitGetRoom(Player());
    if (pRoom && !D2Common::DUNGEON::Dungeon::DrlgRoomIsRoomInTown(pRoom) && PhaseTicks() > 25) {
        return kPassed;
    }
    return r.nTicks > 200 ? kFailed : kRunning;
}

// spawn DX DY: a zombie on the free place nearest to there.
Result StepSpawn(Run& r) {
    if (r.nTicks == 0 && !Spawn(r.nArg[0], r.nArg[1])) {
        return kFailed;
    }
    SeenList tList;
    List(IsEnemy, &tList);
    return IndexOf(tList, g_aSpawned[g_nSpawned - 1]) >= 0 ? kPassed : r.nTicks > 50 ? kFailed : kRunning;
}

// ---- choosing ----

// aim LX LY RX RY [RANGE]: one choice with these sticks.
Result StepAim(Run& r) {
    SkillInfo tSkill;
    SeenList tList;
    List(IsEnemy, &tList);
    LogList(tList);
    if (!LeftSkill((int)r.fArg[4], &tSkill) || !CheckPick(tList, tSkill, {r.fArg[0], r.fArg[1]}, {r.fArg[2], r.fArg[3]}, {})) {
        return kFailed;
    }
    return tList.nCount ? kPassed : kNotHere;
}

// target LEFT RIGHT N [RANGE]: with the sticks at those zombies (StickOf) the choice is zombie N, 0 for none.
Result StepTarget(Run& r) {
    SkillInfo tSkill;
    SeenList tList;
    List(IsEnemy, &tList);
    LogList(tList);
    const Stick tLeft = StickOf(tList, r.nArg[0]);
    const Stick tRight = StickOf(tList, r.nArg[1]);
    if (!LeftSkill(r.nArg[3], &tSkill) || !CheckPick(tList, tSkill, tLeft, tRight, {})) {
        return kFailed;
    }
    // Both agree; the zombies may still have moved out of the case.
    const int nExpected = ExpectEnemy(tList, tSkill.nRangeTiles, tLeft, tRight, {});
    return nExpected == IndexOf(tList, Zombie(r.nArg[2])) && tList.nCount ? kPassed : kNotHere;
}

// Holds the left hand's skill on a unit: a DOWN until one is taken, HOLD after it.
void PressLeft(Run& r, D2UnitStrc* pTarget) {
    if (PadSkill(TRUE, r.nTries ? PAD_HOLD : PAD_DOWN, pTarget, 0, 0, TRUE, FALSE) && !r.nTries) {
        Log("PadSkill DOWN on %d", RefUnit(pTarget).nGUID);
        r.nTries = 1;
    }
}

// hold DX DY: takes the nearest enemy, puts a zombie there, nearer than it, and attacks the held one until it dies.
Result StepHold(Run& r) {
    SkillInfo tSkill;
    SeenList tList;
    List(IsEnemy, &tList);
    if (!LeftSkill(0, &tSkill)) {
        return kFailed;
    }
    const auto End = [&](Result eResult) {
        PadSkill(TRUE, PAD_UP, nullptr, 0, 0, FALSE, FALSE);
        return eResult;
    };
    const int nNearest = NearestSeen(tList, tSkill.nRangeTiles, {});
    if (r.nPhase == 0) {
        LogList(tList);
        if (nNearest < 0) {
            return kNotHere;
        }
        r.tTarget = tList.a[nNearest].tRef;
        NextPhase();
        return CheckPick(tList, tSkill, StickTo(tList.a[nNearest]), {}, {}) && Spawn(r.nArg[0], r.nArg[1]) ? kRunning : kFailed;
    }

    D2UnitStrc* pHeld = UnitOf(r.tTarget);
    if (!pHeld || UNIT::CUnit::IsActive(pHeld)) {
        Log("%d is dead", r.tTarget.nGUID);
        LogList(tList);
        const bool bAgree = CheckPick(tList, tSkill, {}, {}, r.tTarget);
        return End(!bAgree ? kFailed : r.nPhase == 3 ? kPassed : kNotHere);
    }
    const int nHeld = IndexOf(tList, r.tTarget);
    if (nHeld < 0 || tList.a[nHeld].fTiles > tSkill.nRangeTiles) {
        Log("%d is out of reach", r.tTarget.nGUID);
        return End(kNotHere);
    }

    const bool bNearer = tList.a[nNearest].fTiles < tList.a[nHeld].fTiles;
    // The left stick on the nearest: a held target does not follow it.
    const Stick tLeft = StickTo(tList.a[nNearest]);
    if (RefUnit(FindSkillTarget(tSkill, {tLeft.fX, tLeft.fY, 0, 0}, r.tTarget)).nGUID != r.tTarget.nGUID || (r.nPhase == 1 && bNearer)) {
        LogList(tList);
        if (!CheckPick(tList, tSkill, tLeft, {}, r.tTarget)) {
            return End(kFailed);
        }
        NextPhase();
    }
    if (r.nPhase == 1) {
        return r.nTicks > 50 ? kNotHere : kRunning;  // the new zombie is not nearer
    }
    PressLeft(r, pHeld);
    if (r.nPhase == 2 && PhaseTicks() >= 10 && bNearer) {
        Log("%d still held, %.1f tiles away, %d is %.1f", r.tTarget.nGUID, tList.a[nHeld].fTiles, tList.a[nNearest].tRef.nGUID, tList.a[nNearest].fTiles);
        NextPhase();
    }
    return r.nTicks > 900 ? End(kFailed) : kRunning;
}

// hit LEFT RIGHT N [LABELS]: a whole press as the actions will make it, on zombie N; LABELS 1 holds the item labels meanwhile.
Result StepHit(Run& r) {
    SkillInfo tSkill;
    SeenList tList;
    List(IsEnemy, &tList);
    if (!LeftSkill(0, &tSkill)) {
        return kFailed;
    }
    const bool bLabels = r.nArg[3];
    const Stick tLeft = StickOf(tList, r.nArg[0]);
    const Stick tRight = StickOf(tList, r.nArg[1]);
    D2UnitStrc* pTarget = r.nPhase < 2 ? FindSkillTarget(tSkill, {tLeft.fX, tLeft.fY, tRight.fX, tRight.fY}, r.tTarget) : nullptr;
    const auto End = [&](Result eResult) {
        PadSkill(TRUE, PAD_UP, nullptr, 0, 0, FALSE, FALSE);
        ClearTarget();
        if (bLabels) {
            UI::ui::SetUIFlag(UI_HOLDALT, UI_RESET, 0);
        }
        return eResult;
    };

    if (r.nPhase == 0) {
        LogList(tList);
        if (!CheckPick(tList, tSkill, tLeft, tRight, {})) {
            return kFailed;
        }
        if (!pTarget || RefUnit(pTarget).nGUID != Zombie(r.nArg[2]).nGUID) {
            return kNotHere;
        }
        r.tTarget = RefUnit(pTarget);
        r.tBefore = tList;
        r.nLife = LifeOf(pTarget);
        if (bLabels) {
            UI::ui::SetUIFlag(UI_HOLDALT, UI_SET, 0);
        }
        ShowTarget(pTarget);
        Log("target %d shown", r.tTarget.nGUID);
        NextPhase();
        return kRunning;
    }

    if (r.nPhase == 1) {
        r.nMode += !GAME::Select::HasSelectedUnit();  // here: how often the selection was gone again
        if (RefUnit(pTarget).nGUID != r.tTarget.nGUID) {
            Log("the target changed to %d", RefUnit(pTarget).nGUID);
            LogList(tList);
            // Right when it has left the range or the right stick's cone.
            return End(CheckPick(tList, tSkill, tLeft, tRight, r.tTarget) ? kNotHere : kFailed);
        }
        ShowTarget(pTarget);
        PressLeft(r, pTarget);
        const int nLife = LifeOf(pTarget);
        if (nLife < r.nLife) {
            End(kPassed);
            Log("life of %d: %d -> %d; the same target for %d ticks, labels %s, the selection was gone again on %d of them; after ClearTarget: %s",
                r.tTarget.nGUID, r.nLife, nLife, PhaseTicks(), bLabels ? "held" : "off", r.nMode, GAME::Select::HasSelectedUnit() ? "SET" : "none");
            NextPhase();
            return GAME::Select::HasSelectedUnit() ? kFailed : bLabels && !r.nMode ? kNotHere : kRunning;
        }
        return r.nTicks > 400 ? End(kFailed) : kRunning;
    }

    // Time for a blow at anyone else to arrive.
    if (PhaseTicks() < 15) {
        return kRunning;
    }
    bool bOthers = false;
    for (int i = 0; i < r.tBefore.nCount; i++) {
        const Seen& t = r.tBefore.a[i];
        D2UnitStrc* pUnit = UnitOf(t.tRef);
        const int nLife = pUnit && !UNIT::CUnit::IsActive(pUnit) ? LifeOf(pUnit) : 0;
        const bool bTarget = t.tRef.nGUID == r.tTarget.nGUID;
        Log("  id %d life %d -> %d%s", t.tRef.nGUID, t.nLife, nLife, bTarget ? ", the target" : pUnit ? "" : ", GONE");
        bOthers |= !bTarget && nLife < t.nLife;
    }
    return bOthers ? kFailed : kPassed;
}

// The rule for things to interact with: the nearest, and within 2 tiles of it by class, then by the left stick. bItems: only items count.
int ExpectInteractable(const SeenList& tAll, Stick tLeft, bool bItems) {
    SeenList tList = tAll;
    for (int i = 0; i < tList.nCount; i++) {
        if (bItems && tList.a[i].eClass != kInteractItem) {
            tList.a[i].fTiles = 1000.0f;
        }
    }
    const int nNearest = NearestSeen(tList, kInteractRange, {});
    int nBest = nNearest;
    for (int i = 0; i < tList.nCount && nNearest >= 0; i++) {
        const Seen& t = tList.a[i];
        const Seen& tBest = tList.a[nBest];
        if (t.fTiles <= kInteractRange && t.bWall == tList.a[nNearest].bWall && t.fTiles <= tList.a[nNearest].fTiles + 2.0f &&
            (t.eClass != tBest.eClass ? t.eClass < tBest.eClass : OffStick(t, tLeft) < OffStick(tBest, tLeft))) {
            nBest = i;
        }
    }
    return nBest;
}

// The left stick points at the nearest of a kind, and FindInteractable must take it.
Result StepFind(InteractClass eClass, bool bLabels) {
    SeenList tList;
    List(IsInteractable, &tList);
    LogList(tList);
    int nWanted = -1;
    for (int i = 0; i < tList.nCount; i++) {
        if (tList.a[i].eClass == eClass && (nWanted < 0 || tList.a[i].fTiles < tList.a[nWanted].fTiles)) {
            nWanted = i;
        }
    }
    if (nWanted < 0) {
        return kNotHere;
    }
    const Stick tLeft = StickTo(tList.a[nWanted]);
    const int nExpected = ExpectInteractable(tList, tLeft, bLabels);
    const UnitRef tPick = RefUnit(FindInteractable({tLeft.fX, tLeft.fY, 0, 0}, bLabels));
    const UnitRef tWant = nExpected < 0 ? UnitRef{} : tList.a[nExpected].tRef;
    Log("left stick %.2f,%.2f, labels %s: chosen type %d id %d, expected type %d id %d", tLeft.fX, tLeft.fY, bLabels ? "on" : "off", tPick.nType, tPick.nGUID,
        tWant.nType, tWant.nGUID);
    return tPick.nType != tWant.nType || tPick.nGUID != tWant.nGUID ? kFailed : nExpected >= 0 && tList.a[nExpected].eClass == eClass ? kPassed : kNotHere;
}

// finditem: an item on the ground, with the item labels on.
Result StepFindItem(Run&) {
    return StepFind(kInteractItem, true);
}

// findnpc: one in town.
Result StepFindNpc(Run&) {
    return StepFind(kInteractNpc, false);
}

// within: IsEnemyWithin for 1 to 24 tiles, and TilesToPlayer of every enemy, against the list.
Result StepWithin(Run&) {
    SeenList tList;
    List(IsEnemy, &tList);
    if (NearestSeen(tList, 24, {}) < 0) {
        return kNotHere;
    }
    LogList(tList);
    float fNearest = 1000.0f;
    bool bAgree = true;
    for (int i = 0; i < tList.nCount; i++) {
        const int nTiles = TilesToPlayer(UnitOf(tList.a[i].tRef));
        Log("TilesToPlayer of %d: %d", tList.a[i].tRef.nGUID, nTiles);
        bAgree &= nTiles == (int)lroundf(tList.a[i].fTiles);
        fNearest = fminf(fNearest, tList.a[i].fTiles);
    }
    int nFirst = 0;
    for (int nTiles = 1; nTiles <= 24; nTiles++) {
        const bool bWithin = IsEnemyWithin(nTiles);
        nFirst = bWithin && !nFirst ? nTiles : nFirst;
        bAgree &= bWithin == (fNearest <= nTiles);
    }
    Log("IsEnemyWithin is true from %d tiles on, the nearest is %.1f away", nFirst, fNearest);
    return bAgree ? kPassed : kFailed;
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
    {"moor", StepMoor}, {"spawn", StepSpawn},   {"aim", StepAim},         {"target", StepTarget}, {"hold", StepHold},
    {"hit", StepHit},   {"within", StepWithin}, {"finditem", StepFindItem}, {"findnpc", StepFindNpc},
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
    const int nNotHere = g_tRun.nNotHere;
    g_tRun = {};
    g_tRun.nFailed = nFailed;
    g_tRun.nNotHere = nNotHere;
    const size_t nLength = strcspn(szNext, ",");
    snprintf(g_tRun.szStep, sizeof(g_tRun.szStep), "%.*s", (int)nLength, szNext);
    g_tRun.szNext = szNext[nLength] ? szNext + nLength + 1 : "";
    float* fArg = g_tRun.fArg;
    const int nRead = sscanf(g_tRun.szStep, "%15s %f %f %f %f %f", g_tRun.szVerb, &fArg[0], &fArg[1], &fArg[2], &fArg[3], &fArg[4]);
    if (nRead < 1) {
        snprintf(g_tRun.szStep, sizeof(g_tRun.szStep), "end");
        Log("%d steps failed, %d not possible here", nFailed, nNotHere);
        return nullptr;
    }
    for (int i = 0; i < 4; i++) {
        g_tRun.nArg[i] = (int)fArg[i];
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
        Log(eResult == kPassed ? "PASS" : eResult == kFailed ? "FAIL" : "not possible here");
        g_tRun.nFailed += eResult == kFailed;
        g_tRun.nNotHere += eResult == kNotHere;
        s_pStep = StartStep();
    }
}

}  // namespace D2Client::Input

#endif  // !defined(_WIN32) && D2_BACKEND_POSIX
