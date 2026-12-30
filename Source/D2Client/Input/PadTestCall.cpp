// A scripted call of the pad entry and of targeting in a running game: D2_PAD_TEST lists the steps, as in "walk 10 0,left,npc" (kSteps).
#include "Source/D2Client/Input/PadGame.h"
#include "Source/D2Client/Input/Background.h"

#if !defined(_WIN32) && D2_BACKEND_POSIX

#include "Source/D2Client/D2Client.globals.h"
#include "Source/D2Client/D2ClientStrc.h"
#include "Source/D2Client/Engine/Cursor.h"
#include "Source/D2Client/Game/Game.h"
#include "Source/D2Client/Game/Game/SGAMEDATA.h"
#include "Source/D2Client/Game/Msg.h"
#include "Source/D2Client/Game/Select.h"
#include "Source/D2Client/UI/EscMenu.h"
#include "Source/D2Client/UI/Dialog.h"
#include "Source/D2Client/UI/Inv.h"
#include "Source/D2Client/UI/Path.h"
#include "Source/D2Client/UI/SpellSel.h"
#include "Source/D2Client/UI/Text.h"
#include "Source/D2Client/UI/npcmenu.data.h"
#include "Source/D2Client/UI/npcmenu.h"
#include "Source/D2Client/UI/ui.h"
#include "Source/D2Client/Unit/CUnit.h"
#include "Source/D2Client/Unit/Player.h"
#include "Source/D2Common/Collision.h"
#include "Source/D2Common/D2CharStatsTxt.h"
#include "Source/D2Common/D2DynamicPathStrc.h"
#include "Source/D2Common/D2MonStatsTxt.h"
#include "Source/D2Common/D2RoomStrc.h"
#include "Source/D2Common/D2SkillStrc.h"
#include "Source/D2Common/D2SkillsTxt.h"
#include "Source/D2Common/D2UnitStrc.h"
#include "Source/D2Common/DataTbls/ItemStats.h"
#include "Source/D2Common/DataTbls/ItemTbls.h"
#include "Source/D2Common/DataTbls/MonsterTbls.h"
#include "Source/D2Common/Dungeon/Dungeon.h"
#include "Source/D2Common/Inventory/Inventory.h"
#include "Source/D2Common/Items/Items.h"
#include "Source/D2Common/Path/DynamicPath.h"
#include "Source/D2Common/QuestRecord/QuestRecord.h"
#include "Source/D2Common/Skills/Skills.h"
#include "Source/D2Common/Stats/StatsEx.h"
#include "Source/D2Common/Units/Units.h"
#include "Source/D2Common/Waypoints.h"
#include "Source/D2gfx/D2gfx.public.h"
#include "Source/D2Game/D2Game.h"
#include "Source/D2Game/D2GameRoot.h"
#include "Source/D2Game/Game/Level.h"
#include "Source/D2Game/Game/SCmd.h"
#include "Source/D2Game/Game/Server.h"
#include "Source/D2Game/Game/Event.h"
#include "Source/D2Game/Items/ItemMode.h"
#include "Source/D2Game/Items/Items/Drop.h"
#include "Source/D2Game/Monster/MonsterMode.h"
#include "Source/D2Game/Monster/Monsters.h"
#include "Source/D2Game/Monsters/Spawn.h"
#include "Source/D2Game/Player/Player.h"
#include "Source/D2Game/Player/PlayerPets.h"
#include "Source/D2Game/Player/PlayerMsg.data.h"
#include "Source/D2Game/Player/PlayerMsg.h"
#include "Source/D2Game/Player/PlayerSave2.h"
#include "Source/D2Game/Quests/QUESTS.h"
#include "Source/D2Game/Player/PlayerMsg.inline.h"
#include "Source/D2Game/Quests/QUESTS.inline.h"
#include "Source/D2Game/Skills/SkillsServer.h"
#include "Source/D2Game/Unit/SUNITNPC.h"
#include "Source/D2Game/Unit/SUnit.h"
#include "Source/D2Game/Unit/sunitproxy.h"
#include "Source/D2Headers/D2PacketIds.h"
#include "Source/D2Headers/D2SaveSize.h"
#include "Source/D2Headers/D2UnitAccess.h"

#if !D2_TARGET_SERVER
#include <SDL3/SDL_events.h>
#endif
#include <algorithm>
#include <chrono>
#include <initializer_list>
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <string>
#include <thread>
#include <utility>
#include <vector>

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
    bool bActed;  // our own attack or cast was seen on the server
    int nOthers;  // blows by a pet or mercenary on the target
    int nStray;   // blows of ours on anyone but the target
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

// ---- the press, and what the server saw come of it ----

// The server runs in this program: its game and our unit there, held while this lives.
struct ServerPlayer {
    ::SGAMEDATA* pGame = D2Game::GAME::Server::QServerGetFirstActiveGame();
    D2UnitStrc* pUnit = D2Game::QServerFindUnitInFirstActiveGame(UNIT_PLAYER, UnitGetId(Player()));
    ~ServerPlayer() { D2Game::GAME::Server::LeaveCriticalSectionLastGameServer(); }
};

int SkillIdOf(D2SkillStrc* pSkill) {
    return pSkill ? (int)D2Common::Skills::GetSkillId(pSkill, (char*)"PadTestCall.cpp", 0) : -1;
}

const char* PressName(PadPressResult eResult) {
    return eResult == PAD_PRESS_DONE ? "DONE" : eResult == PAD_PRESS_BUSY ? "BUSY" : "NONE";
}

// A skill press: DOWN until one is taken, then HOLD; r.nTries: the press is open.
PadPressResult Press(Run& r, BOOL bLeftHand, D2UnitStrc* pTarget, int nX, int nY, BOOL bRun, BOOL bStandStill) {
    const PadPressResult eResult = PadSkill(bLeftHand, r.nTries ? PAD_HOLD : PAD_DOWN, pTarget, nX, nY, bRun, bStandStill);
    if (!r.nTries && eResult != PAD_PRESS_NONE) {
        Log("PadSkill DOWN: %s", PressName(eResult));
        r.nTries = 1;
    }
    return eResult;
}

// An attack, a cast, or a skill's own animation: not standing, walking or being hit.
bool IsAction(int nMode) {
    using namespace eD2PlayerAnimMode_ns;
    return nMode == Attack1 || nMode == Attack2 || nMode == Throw || nMode == Kick || nMode == Cast || nMode == Skill1 || nMode == Skill2 ||
           nMode == Skill3 || nMode == Skill4 || nMode == Sequence;
}

// The path's target pointer can be a freed unit's (an exit, after a change of act): only its stored type and id are read.
bool IsPathTarget(D2UnitStrc* pUnit, const UnitRef& tRef) {
    const D2DynamicPathStrc* pPath = pUnit->pPath.pDynamicPath;
    return pPath && pPath->pTargetUnit && pPath->eTargetType == tRef.nType && pPath->nTargetGUID == tRef.nGUID;
}

// Whether the server has the character attacking or casting at that unit now.
bool IsActingOn(const UnitRef& tRef) {
    ServerPlayer tServer;
    return IsAction(UnitGetMode(tServer.pUnit)) && IsPathTarget(tServer.pUnit, tRef);
}

enum By { kByNobody, kByUs, kByFriend, kByOther };

// A monster near, read from the server once a tick: its life, and who struck it since the tick before.
struct Watched {
    int nGUID;
    int nWas;
    int nLife;
    bool bDead;
    bool bFell;
    By eBy;
    int nBy;
};

constexpr int kMaxWatched = 128;
Watched g_aWatched[kMaxWatched];
int g_nWatched;  // entries made; the oldest is used again when the table is full

Watched* WatchOf(int nGUID) {
    for (int i = 0; i < g_nWatched && i < kMaxWatched; i++) {
        if (g_aWatched[i].nGUID == nGUID) {
            return &g_aWatched[i];
        }
    }
    return nullptr;
}

// The server keeps the last attacker for the kill's credit. Cleared here on the living, so what is there next tick is new.
void ReadBlow(const ServerPlayer& tServer, D2UnitStrc* pTheirs, Watched* pWatched) {
    pWatched->eBy = kByNobody;
    pWatched->nBy = -1;
    if (pTheirs->eUnitFlagsEx & UNITFLAGEX_STORELASTATTACKER) {
        pWatched->nBy = (int)pTheirs->nKillerGUID;
        D2UnitStrc* pBy = pTheirs->eKillerType == UNIT_MONSTER ? D2Game::UNIT::SUnit::FindUnitFromTable(tServer.pGame, UNIT_MONSTER, pWatched->nBy)
                                                             : nullptr;
        pWatched->eBy = pTheirs->eKillerType == UNIT_PLAYER && pWatched->nBy == (int)UnitGetId(tServer.pUnit) ? kByUs
                        : pBy && D2Common::Stats::StatsEx::StatsGetAlignment(pBy)                              ? kByFriend
                                                                                                              : kByOther;
        if (!pWatched->bDead) {
            D2Common::Units::StoreLastAttacker(pTheirs, nullptr);
        }
    }
}

void ReadLives() {
    D2RoomStrc* pRoom = D2Common::Units::UnitGetRoom(Player());
    if (!pRoom) {
        return;
    }
    ServerPlayer tServer;
    D2RoomStrc** ppRooms;
    int nRooms;
    D2Common::DUNGEON::Dungeon::DrlgRoomGetAdjacentRoomsList(pRoom, &ppRooms, &nRooms);
    for (int i = 0; i < nRooms; i++) {
        for (D2UnitStrc* pUnit = ppRooms[i]->pUnitList; pUnit; pUnit = pUnit->pRoomNext) {
            D2UnitStrc* pTheirs = UnitGetType(pUnit) == UNIT_MONSTER && !IsTownNpc(pUnit)
                                      ? D2Game::UNIT::SUnit::FindUnitFromTable(tServer.pGame, UNIT_MONSTER, UnitGetId(pUnit))
                                      : nullptr;
            if (!pTheirs) {
                continue;
            }
            const bool bDead = UNIT::CUnit::IsActive(pTheirs) != 0;
            const int nLife = bDead ? 0 : LifeOf(pTheirs);
            Watched* pWatched = WatchOf((int)UnitGetId(pUnit));
            const bool bNew = !pWatched;
            if (bNew) {
                pWatched = &g_aWatched[g_nWatched++ % kMaxWatched];
                *pWatched = {(int)UnitGetId(pUnit), nLife, nLife, bDead, false, kByNobody, -1};
            }
            pWatched->nWas = pWatched->nLife;
            pWatched->nLife = nLife;
            pWatched->bDead = bDead;
            pWatched->bFell = nLife < pWatched->nWas;
            ReadBlow(tServer, pTheirs, pWatched);
            pWatched->bFell &= !bNew;
        }
    }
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

// To within nNear of a world point, in stretches the path search can take, around what is in the way.
Result GoTowards(Run& r, Point tGoal, int nNear) {
    const Point tAt = PlaceOf(Player());
    const int nLeft = Distance(tAt, tGoal);
    if (nLeft <= nNear) {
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

// goto X Y: to that world point.
Result StepGoto(Run& r) {
    return GoTowards(r, {r.nArg[0], r.nArg[1]}, 2);
}

// ---- skills ----

// left, right: holds that hand's skill on the nearest enemy. Passes only when our own attack or cast at it was seen and a blow of ours took life.
Result StepAttack(Run& r, BOOL bLeftHand) {
    if (r.nPhase == 0) {
        D2UnitStrc* pEnemy = Nearest(IsEnemy);
        if (!pEnemy) {
            return r.nTicks > 100 ? kNotHere : kRunning;
        }
        D2SkillStrc* pSkill = bLeftHand ? D2Common::Units::GetLeftSkill(Player()) : D2Common::Units::GetRightSkill(Player());
        SetTarget(pEnemy);
        Log("skill %d", (int)D2Common::Skills::GetSkillId(pSkill, "PadTestCall.cpp", 0));
        NextPhase();
    }

    const auto End = [&](Result eResult) {
        PadSkill(bLeftHand, PAD_UP, nullptr, 0, 0, FALSE, FALSE);
        Log("our attack or cast at it %s, %d blows on it by pets or mercenaries", r.bActed ? "was seen" : "was NOT seen", r.nOthers);
        return eResult;
    };
    r.bActed |= IsActingOn(r.tTarget);
    const Watched* pWatched = WatchOf(r.tTarget.nGUID);
    if (pWatched && pWatched->bFell) {
        if (pWatched->eBy == kByUs && r.bActed) {
            Log("our blow: enemy life %d -> %d", pWatched->nWas, pWatched->nLife);
            return End(kPassed);
        }
        r.nOthers += pWatched->eBy == kByFriend;
    }
    D2UnitStrc* pEnemy = UnitOf(r.tTarget);
    if (!pEnemy || UNIT::CUnit::IsActive(pEnemy) || r.nTicks > 300) {
        return End(r.nOthers ? kNotHere : kFailed);
    }
    Press(r, bLeftHand, pEnemy, 0, 0, TRUE, FALSE);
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
        if (Press(r, bLeftHand, nullptr, r.tStart.nX + 10, r.tStart.nY, FALSE, TRUE) == PAD_PRESS_DONE) {
            NextPhase();
        }
        return r.nTicks > 50 ? kFailed : kRunning;
    }
    if (IsAction(UnitGetMode(Player()))) {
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

// drop: takes an item out of the inventory by packet, then holds the left hand's press until that drops it.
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
        const PadPressResult eDown = PadSkill(TRUE, PAD_DOWN, nullptr, r.tStart.nX + 5, r.tStart.nY, FALSE, FALSE);
        const PadPressResult eHold = PadSkill(TRUE, PAD_HOLD, nullptr, r.tStart.nX + 5, r.tStart.nY, FALSE, FALSE);
        Log("PadSkill DOWN: %s, HOLD: %s", PressName(eDown), PressName(eHold));
        NextPhase();
    } else if (r.nPhase == 2) {
        // Held on: the drop takes half a second of this and the item lands later still; after it the press must do nothing.
        PadSkill(TRUE, PAD_HOLD, nullptr, r.tStart.nX + 5, r.tStart.nY, FALSE, FALSE);
        if (PhaseTicks() == 60) {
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
        const PadPressResult eResult = PadInteract(PAD_DOWN, UnitOf(r.tTarget), FALSE);
        Log("PadInteract DOWN: %s", PressName(eResult));
        if (eResult == PAD_PRESS_BUSY) {
            PadInteract(PAD_UP, nullptr, FALSE);  // it acts on DOWN only
        } else if (eResult == PAD_PRESS_DONE) {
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

// cancel DX DY: presses on the nearest item on the ground, sees the walk to it begin, and moves elsewhere instead.
Result StepCancel(Run& r) {
    D2UnitStrc* pItem = r.nPhase ? UnitOf(r.tTarget) : Nearest(IsGroundItem);
    if (!pItem) {
        return r.nPhase ? kFailed : kNotHere;
    }
    if (r.nPhase == 0) {
        SetTarget(pItem);
        NextPhase();
    } else if (r.nPhase == 1) {
        const PadPressResult eResult = PadInteract(PAD_DOWN, pItem, FALSE);
        Log("PadInteract DOWN: %s", PressName(eResult));
        if (eResult == PAD_PRESS_BUSY) {
            PadInteract(PAD_UP, nullptr, FALSE);
        } else if (eResult == PAD_PRESS_DONE) {
            NextPhase();
        }
    } else if (r.nPhase == 2 && PhaseTicks() == 5) {
        // An item is walked to as a unit, without the queue objects and NPCs use.
        const bool bHeading = IsPathTarget(Player(), r.tTarget) || CheckPendingInteraction(r.tTarget.nType, r.tTarget.nGUID);
        Log("walking to the item %d, mode %d", bHeading, (int)UnitGetMode(Player()));
        PadInteract(PAD_UP, nullptr, FALSE);
        if (!IsGroundItem(pItem)) {
            Log("the item is taken: too near to call off");
            return kNotHere;
        }
        if (!bHeading || !IsMoving(Player())) {
            Log("the interaction did not begin");
            return kFailed;
        }
        r.tGoal = {r.tStart.nX + r.nArg[0], r.tStart.nY + r.nArg[1]};
        if (Move(r.tGoal, FALSE) != PAD_MOVE_SENT) {
            return kFailed;
        }
        NextPhase();
    } else if (r.nPhase == 3 && PhaseTicks() >= 5 && !IsMoving(Player())) {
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

// The zombies the steps made: number 1 is the first.
UnitRef g_aSpawned[16];
int g_nSpawned;
// Every monster a step put there, which `clear` spares.
int g_anOurs[64];
int g_nOurs;

// A zombie on the free place nearest to a world point; NULL when there is none.
D2UnitStrc* SpawnZombie(ServerPlayer& tServer, Point tAt) {
    D2UnitStrc* pMonster =
        D2Game::Monsters::Spawn::SpawnMonster(tServer.pGame, D2Common::Units::UnitGetRoom(tServer.pUnit), 5, tAt.nX, tAt.nY, 1);
    if (pMonster && g_nOurs < 64) {
        g_anOurs[g_nOurs++] = (int)UnitGetId(pMonster);
    }
    return pMonster;
}

bool Spawn(int nX, int nY) {
    if (g_nSpawned == 16) {
        return false;
    }
    ServerPlayer tServer;
    const Point tAt = PlaceOf(tServer.pUnit);
    D2UnitStrc* pMonster = SpawnZombie(tServer, {tAt.nX + nX, tAt.nY + nY});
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

// harrogath: to act 5's town.
Result StepHarrogath(Run& r) {
    if (r.nPhase == 0) {
        ServerPlayer tServer;
        D2Game::GAME::Level::InitLevel(tServer.pGame, tServer.pUnit, LEVEL_Harrogath, 0);
        NextPhase();
    }
    D2RoomStrc* pRoom = D2Common::Units::UnitGetRoom(Player());
    if (pRoom && D2Common::DUNGEON::Dungeon::DrlgRoomIsRoomInTown(pRoom) && PhaseTicks() > 50) {
        return kPassed;
    }
    return r.nTicks > 500 ? kFailed : kRunning;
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

    r.bActed |= IsActingOn(r.tTarget);
    D2UnitStrc* pHeld = UnitOf(r.tTarget);
    if (!pHeld || UNIT::CUnit::IsActive(pHeld)) {
        const Watched* pWatched = WatchOf(r.tTarget.nGUID);
        const By eBy = pWatched ? pWatched->eBy : kByNobody;
        const bool bOurs = r.bActed && eBy == kByUs;
        Log("%d is dead, %s", r.tTarget.nGUID, bOurs ? "by our blows" : eBy == kByFriend ? "by a pet or mercenary" : "not by us");
        LogList(tList);
        const bool bAgree = CheckPick(tList, tSkill, {}, {}, r.tTarget);
        return End(!bAgree ? kFailed : !bOurs ? (eBy == kByFriend ? kNotHere : kFailed) : r.nPhase == 3 ? kPassed : kNotHere);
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
    Press(r, TRUE, pHeld, 0, 0, TRUE, FALSE);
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

    for (int i = 0; i < g_nWatched && i < kMaxWatched && r.nPhase; i++) {
        r.nStray += g_aWatched[i].bFell && g_aWatched[i].eBy == kByUs && g_aWatched[i].nGUID != r.tTarget.nGUID;
    }
    if (r.nPhase == 1) {
        r.nMode += !GAME::Select::HasSelectedUnit();  // here: how often the selection was gone again
        r.bActed |= IsActingOn(r.tTarget);  // before the target's change: a blow that kills changes it in the same tick
        const Watched* pWatched = WatchOf(r.tTarget.nGUID);
        if (pWatched && pWatched->bFell) {
            if (pWatched->eBy == kByUs && r.bActed) {
                End(kPassed);
                Log("our blow: life of %d: %d -> %d; the same target for %d ticks, labels %s, the selection was gone again on %d of them; after "
                    "ClearTarget: %s",
                    r.tTarget.nGUID, pWatched->nWas, pWatched->nLife, PhaseTicks(), bLabels ? "held" : "off", r.nMode,
                    GAME::Select::HasSelectedUnit() ? "SET" : "none");
                NextPhase();
                return GAME::Select::HasSelectedUnit() ? kFailed : bLabels && !r.nMode ? kNotHere : kRunning;
            }
            r.nOthers += pWatched->eBy == kByFriend;
        }
        if (RefUnit(pTarget).nGUID != r.tTarget.nGUID) {
            Log("the target changed to %d", RefUnit(pTarget).nGUID);
            LogList(tList);
            // Right when it has left the range or the right stick's cone.
            return End(CheckPick(tList, tSkill, tLeft, tRight, r.tTarget) ? kNotHere : kFailed);
        }
        ShowTarget(pTarget);
        Press(r, TRUE, pTarget, 0, 0, TRUE, FALSE);
        return r.nTicks > 400 ? End(r.nOthers ? kNotHere : kFailed) : kRunning;
    }

    // Time for a blow at anyone else to arrive.
    if (PhaseTicks() < 15) {
        return kRunning;
    }
    for (int i = 0; i < r.tBefore.nCount; i++) {
        const Seen& t = r.tBefore.a[i];
        D2UnitStrc* pUnit = UnitOf(t.tRef);
        const int nLife = pUnit && !UNIT::CUnit::IsActive(pUnit) ? LifeOf(pUnit) : 0;
        const bool bTarget = t.tRef.nGUID == r.tTarget.nGUID;
        Log("  id %d life %d -> %d%s", t.tRef.nGUID, t.nLife, nLife, bTarget ? ", the target" : pUnit ? "" : ", GONE");
    }
    Log("%d blows of ours on others than the target", r.nStray);
    return r.nStray ? kFailed : kPassed;
}

// The rule for things to interact with: of those within kTieTiles of the nearest, the class decides among the ones faced about as much as the
// best; walled-off ones come last, and with bItems every item before anything else.
int ExpectInteractable(const SeenList& tList, Stick tLeft, bool bItems) {
    const auto fOff = [&](int i) { return OffStick(tList.a[i], tLeft); };
    const auto fFaced = [&](int i) { return fminf(fOff(i), 90.0f); };
    for (const bool bItemsOnly : {true, false}) {
        if (bItemsOnly && !bItems) {
            continue;
        }
        for (const bool bWall : {false, true}) {
            const auto bUse = [&](int i) {
                const Seen& t = tList.a[i];
                return t.bWall == bWall && (!bItemsOnly || t.eClass == kInteractItem) && t.fTiles <= kInteractRange;
            };
            int nNearest = -1;
            for (int i = 0; i < tList.nCount; i++) {
                if (bUse(i) && (nNearest < 0 || tList.a[i].fTiles < tList.a[nNearest].fTiles)) {
                    nNearest = i;
                }
            }
            if (nNearest < 0) {
                continue;
            }
            const float fFar = tList.a[nNearest].fTiles + kTieTiles;
            const auto bNear = [&](int i) { return bUse(i) && tList.a[i].fTiles <= fFar; };
            int nBest = nNearest;
            for (int i = 0; i < tList.nCount; i++) {
                if (bNear(i) && fOff(i) < fOff(nBest)) {
                    nBest = i;
                }
            }
            const float fLimit = fFaced(nBest) + kFacedDegrees;
            for (int i = 0; i < tList.nCount; i++) {
                const InteractClass eClass = tList.a[i].eClass;
                if (bNear(i) && fFaced(i) <= fLimit &&
                    (eClass < tList.a[nBest].eClass || (eClass == tList.a[nBest].eClass && fOff(i) < fOff(nBest)))) {
                    nBest = i;
                }
            }
            return nBest;
        }
    }
    return -1;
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
    const UnitRef tPick = RefUnit(FindInteractable({tLeft.fX, tLeft.fY, 0, 0}, bLabels, kInteractTiles));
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
            const PadPressResult eDown = Skill(PAD_DOWN);
            const PadPressResult eUp = Skill(PAD_UP);
            Log("DOWN %s, UP %s in one frame", PressName(eDown), PressName(eUp));
            NextPhase();
            break;
        }
        case 2:
            Log("DOWN %s", PressName(Skill(PAD_DOWN)));
            NextPhase();
            break;
        case 3:
            if (IsStanding(Player()) && PhaseTicks() > 5) {
                const PadPressResult eUp = Skill(PAD_UP);
                const PadPressResult eDown = Skill(PAD_DOWN);
                Log("UP %s, DOWN %s in one frame", PressName(eUp), PressName(eDown));
                if (eDown != PAD_PRESS_DONE || IsStanding(Player())) {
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

// ---- a character and a scene for the pad's skills ----

// Screen angles run clockwise from the right, as a stick's atan2(y, x): 0 right, 90 down.
int AngleOf(int nX, int nY) {
    Seen tSeen = {};
    tSeen.fX = (float)nX;
    tSeen.fY = (float)nY;
    return ScreenAngle(StickTo(tSeen));
}

// The point so many tiles from here at a screen angle.
Point Polar(Point tFrom, float fAngle, float fTiles) {
    const Direction2 tDir = ScreenToWorld(cosf(fAngle / kDegrees), sinf(fAngle / kDegrees));
    return {tFrom.nX + (int)lroundf(tDir.fX * fTiles), tFrom.nY + (int)lroundf(tDir.fY * fTiles)};
}

template <typename Fn>
void EachNear(Fn fn) {
    D2RoomStrc* pRoom = D2Common::Units::UnitGetRoom(Player());
    if (!pRoom) {
        return;
    }
    D2RoomStrc** ppRooms;
    int nRooms;
    D2Common::DUNGEON::Dungeon::DrlgRoomGetAdjacentRoomsList(pRoom, &ppRooms, &nRooms);
    for (int i = 0; i < nRooms; i++) {
        for (D2UnitStrc* pUnit = ppRooms[i]->pUnitList; pUnit; pUnit = pUnit->pRoomNext) {
            fn(pUnit);
        }
    }
}

enum Side { kSideNone, kSideEnemy, kSideFriend, kSideCorpse };

// A monster near, by the server's alignment: hostile ones have none, pets and mercenaries have one.
Side SideOf(const ServerPlayer& tServer, D2UnitStrc* pUnit) {
    if (UnitGetType(pUnit) != UNIT_MONSTER || IsTownNpc(pUnit)) {
        return kSideNone;
    }
    D2UnitStrc* pTheirs = D2Game::UNIT::SUnit::FindUnitFromTable(tServer.pGame, UNIT_MONSTER, UnitGetId(pUnit));
    if (!pTheirs) {
        return kSideNone;
    }
    const bool bDead = UNIT::CUnit::IsActive(pUnit);
    if (D2Common::Stats::StatsEx::StatsGetAlignment(pTheirs)) {
        return bDead ? kSideNone : kSideFriend;
    }
    return bDead ? kSideCorpse : IsEnemy(pUnit) ? kSideEnemy : kSideNone;
}

int CountSide(Side eSide) {
    ServerPlayer tServer;
    int nCount = 0;
    EachNear([&](D2UnitStrc* pUnit) { nCount += SideOf(tServer, pUnit) == eSide; });
    return nCount;
}

bool IsOurs(int nGUID) {
    for (int i = 0; i < g_nOurs; i++) {
        if (g_anOurs[i] == nGUID) {
            return true;
        }
    }
    return false;
}

int CountStrangers() {
    ServerPlayer tServer;
    int nCount = 0;
    EachNear([&](D2UnitStrc* pUnit) { nCount += SideOf(tServer, pUnit) == kSideEnemy && !IsOurs((int)UnitGetId(pUnit)); });
    return nCount;
}

// Takes the monsters the steps did not make out of the game, on both sides; bCorpses: the dead ones too.
int RemoveStrangers(bool bCorpses) {
    ServerPlayer tServer;
    int anGone[128];
    int nGone = 0;
    EachNear([&](D2UnitStrc* pUnit) {
        const Side eSide = SideOf(tServer, pUnit);
        if ((eSide == kSideEnemy || (bCorpses && eSide == kSideCorpse)) && nGone < 128 && !IsOurs((int)UnitGetId(pUnit))) {
            anGone[nGone++] = (int)UnitGetId(pUnit);
        }
    });
    for (int i = 0; i < nGone; i++) {
        D2UnitStrc* pTheirs = D2Game::UNIT::SUnit::FindUnitFromTable(tServer.pGame, UNIT_MONSTER, anGone[i]);
        if (pTheirs && D2Common::Units::UnitGetRoom(pTheirs)) {
            D2Common::DUNGEON::Dungeon::AllocDrlgDelete(D2Common::Units::UnitGetRoom(pTheirs), UNIT_MONSTER, anGone[i]);
            D2Game::UNIT::SUnit::FreeServerUnit(tServer.pGame, pTheirs);
        }
    }
    return nGone;
}

bool g_bClear;
// Monsters whose AI is put off every tick, so that they stand.
int g_anStill[16];
int g_nStill;

void KeepScene() {
    if (g_bClear) {
        RemoveStrangers(false);
    }
    if (!g_nStill) {
        return;
    }
    ServerPlayer tServer;
    for (int i = 0; i < g_nStill; i++) {
        D2UnitStrc* pMonster = D2Game::UNIT::SUnit::FindUnitFromTable(tServer.pGame, UNIT_MONSTER, g_anStill[i]);
        if (pMonster) {
            D2Game::GAME::Event::RemoveUnitTimersByType(tServer.pGame, pMonster, UNITEVENTCALLBACK_AITHINK, 0);
        }
    }
}

D2SkillStrc* OwnSkill(int nSkillId) {
    return D2Common::Skills::GetSkillByIdAndOwner(Player(), (eD2Skills)nSkillId, -1);
}

// hero [LEVEL]: that character level, with stats, life, mana and stamina for any skill and item.
Result StepHero(Run& r) {
    const int nLevel = r.nArgs ? r.nArg[0] : 60;
    if (r.nPhase == 0) {
        ServerPlayer tServer;
        const struct {
            eD2UnitStat eStat;
            int nValue;
        } aStats[] = {{UNITSTAT_level, nLevel},          {UNITSTAT_strength, 250},       {UNITSTAT_dexterity, 250},
                      {UNITSTAT_vitality, 200},          {UNITSTAT_energy, 200},         {UNITSTAT_maxhp, 3000 << 8},
                      {UNITSTAT_hitpoints, 3000 << 8},   {UNITSTAT_maxmana, 1500 << 8},  {UNITSTAT_mana, 1500 << 8},
                      {UNITSTAT_maxstamina, 1000 << 8},  {UNITSTAT_stamina, 1000 << 8}};
        for (const auto& t : aStats) {
            D2Common::Stats::StatsEx::SetUnitStat(tServer.pUnit, t.eStat, t.nValue, 0);
            D2Game::PLAYER::PlayerMsg::SendAttributeUpdate(tServer.pUnit, t.eStat, t.nValue, tServer.pUnit);
        }
        NextPhase();
        return kRunning;
    }
    const int nMana = D2Common::Stats::StatsEx::GetUnitStat(Player(), UNITSTAT_mana, 0) >> 8;
    if (D2Common::Stats::StatsEx::GetUnitStat(Player(), UNITSTAT_level, 0) == nLevel && nMana >= 1000) {
        Log("level %d, mana %d", nLevel, nMana);
        return kPassed;
    }
    return r.nTicks > 100 ? kFailed : kRunning;
}

// skill ID [LEVEL]: the character has it at that level (player_skills.tsv lists the ids).
Result StepSkill(Run& r) {
    const int nSkillId = r.nArg[0];
    const int nLevel = r.nArgs > 1 ? r.nArg[1] : 1;
    if (r.nPhase == 0) {
        ServerPlayer tServer;
        D2Game::SKILLS::SkillsServer::SetSkill(tServer.pUnit, (eD2Skills)nSkillId, nLevel, FALSE);
        D2Game::GAME::SCmd::SendSetSkillLevel(D2Game::UNIT::SUnit::UnitGetClient(tServer.pUnit, (char*)"PadTestCall.cpp", 0), tServer.pUnit, nSkillId,
                                              nLevel, 0);
        NextPhase();
        return kRunning;
    }
    D2SkillStrc* pSkill = OwnSkill(nSkillId);
    if (pSkill && pSkill->nLevel == nLevel) {
        SkillInfo tInfo = {};
        DescribeSkill(Player(), pSkill, &tInfo);
        Log("skill %d level %d: kind %d, targets 0x%x, range %d, %s hand", nSkillId, nLevel, (int)tInfo.eKind, (unsigned)tInfo.nTargets,
            tInfo.nRangeTiles, tInfo.bLeftHand ? "left" : "right");
        return kPassed;
    }
    return r.nTicks > 100 ? kFailed : kRunning;
}

// kinds: what every skill of the table is to the pad, with the weapon now worn.
Result StepKinds(Run&) {
    const int nSkills = D2Common::ITEMS::Items::sgptDataTable->nTxtSkillsCount;
    for (int i = 0; i < nSkills; i++) {
        D2SkillStrc tSkill = {};
        tSkill.pRecord = D2Common::Skills::GetLine((eD2Skills)i);
        tSkill.nOwnerGUID = -1;
        SkillInfo tInfo;
        DescribeSkill(Player(), &tSkill, &tInfo);
        fprintf(stderr, "PadKind %d: kind %d, targets 0x%x, range %d, %s hand, town %d, summon %d\n", i, (int)tInfo.eKind, (unsigned)tInfo.nTargets,
                tInfo.nRangeTiles, tInfo.bLeftHand ? "left" : "right", tInfo.bInTown, tInfo.bSummons);
    }
    return nSkills ? kPassed : kFailed;
}

// hotkey N ID [left]: slot N, 1 to 16, as assigning it from the right (or left) skill list does.
Result StepHotkey(Run& r) {
    const int nSlot = r.nArg[0] - 1;
    const int nSkillId = r.nArg[1];
    const bool bLeft = strstr(r.szStep, " left") != nullptr;
    if (nSlot < 0 || nSlot >= Pad::kSkillSlots || !OwnSkill(nSkillId)) {
        Log("no slot %d, or the character has no skill %d", nSlot + 1, nSkillId);
        return kFailed;
    }
    if (r.nPhase == 0) {
        for (int i = 0; i < Pad::kSkillSlots; i++) {
            UI::SpellSel::PadSkillSlot tSlot;
            UI::SpellSel::PadGetSkillSlot(i, &tSlot);
            if (i != nSlot && tSlot.nSkillId == nSkillId && tSlot.nOwnerGUID == -1) {
                UI::SpellSel::SetSkillSlot(i, -1, -1, -1);
                GAME::Msg::D2GSSendIntInt(0x51, i * 0x10000 + 0xffff, -1);
            }
        }
        UI::SpellSel::SetSkillSlot(nSlot, nSkillId, bLeft, -1);
        GAME::Msg::D2GSSendIntInt(0x51, nSlot * 0x10000 + (bLeft ? 0x8000 : 0) + nSkillId, -1);
        NextPhase();
        return kRunning;
    }
    UI::SpellSel::PadSkillSlot tSlot;
    const BOOL bUsable = UI::SpellSel::PadGetSkillSlot(nSlot, &tSlot);
    Log("slot %d holds skill %d, %s hand, usable %d", nSlot + 1, tSlot.nSkillId, tSlot.bLeftHand ? "left" : "right", bUsable);
    return bUsable && tSlot.nSkillId == nSkillId ? kPassed : kFailed;
}

constexpr struct {
    const char* szName;
    eD2BodyLoc eLoc;
} kBodyLocs[] = {{"head", BODYLOC_HEAD},     {"neck", BODYLOC_NECK},     {"torso", BODYLOC_TORSO},   {"rarm", BODYLOC_R_ARM},
                 {"larm", BODYLOC_L_ARM},    {"rring", BODYLOC_R_RING},  {"lring", BODYLOC_L_RING},  {"belt", BODYLOC_BELT},
                 {"feet", BODYLOC_FEET},     {"gloves", BODYLOC_GLOVES}};

int ItemClassAt(eD2BodyLoc eLoc) {
    D2UnitStrc* pItem = D2Common::INVENTORY::Inventory::GetItemByGridOffset(Player()->pInventory, eLoc);
    return pItem ? (int)UnitGetClass(pItem) : -1;
}

// equip CODE [LOC]: a new item of that code at a body slot (rarm when unnamed). rarm empties both hands first, another slot itself only.
// unequip LOC empties it.
Result StepEquipAt(Run& r, const char* szCode, const char* szLoc) {
    eD2BodyLoc eLoc = BODYLOC_NONE;
    for (const auto& t : kBodyLocs) {
        if (!strcmp(t.szName, szLoc)) {
            eLoc = t.eLoc;
        }
    }
    int nItemClass = -1;
    uint32_t nCode = 0x20202020;  // four spaces: a code is padded with them
    if (*szCode) {
        memcpy(&nCode, szCode, strlen(szCode));
        D2Common::DATATBLS::ItemTbls::ConvertItemCodeToClassIdAndGetItemsTxtLine(nCode, &nItemClass);
    }
    if (eLoc == BODYLOC_NONE || (*szCode && nItemClass < 0)) {
        Log("no body slot \"%s\", or no item \"%s\"", szLoc, szCode);
        return kFailed;
    }

    if (r.nPhase == 0) {
        ServerPlayer tServer;
        for (const eD2BodyLoc eEmptied : {eLoc, BODYLOC_L_ARM}) {
            if (eEmptied != eLoc && !(*szCode && eLoc == BODYLOC_R_ARM)) {
                continue;
            }
            D2UnitStrc* pOld = D2Common::INVENTORY::Inventory::GetItemByGridOffset(tServer.pUnit->pInventory, eEmptied);
            if (pOld) {
                D2Game::ITEMS::ItemMode::RemoveItemFromCurrentLocation(tServer.pGame, tServer.pUnit, pOld);
            }
        }
        NextPhase();
    } else if (r.nPhase == 1 && PhaseTicks() >= 5) {
        if (!*szCode) {
            return ItemClassAt(eLoc) < 0 ? kPassed : kFailed;
        }
        ServerPlayer tServer;
        D2CharItemStrc tItem = {};
        tItem.dwItemCode = (int)nCode;
        tItem.nBodyLoc = (char)eLoc;
        tItem.nItemCount = 1;
        D2CharStatsTxt* pStats = D2Common::ITEMS::Items::sgptDataTable->pTxtCharStats + UnitGetClass(tServer.pUnit);
        D2Game::PLAYER::Player::CreateStarterItems(tServer.pGame, tServer.pUnit, pStats, 1, &tItem);
        D2UnitStrc* pNew = D2Common::INVENTORY::Inventory::GetItemByGridOffset(tServer.pUnit->pInventory, eLoc);
        if (pNew && D2Common::ITEMS::Items::IsStackable(pNew)) {
            D2Common::Stats::StatsEx::SetUnitStat(pNew, UNITSTAT_quantity, D2Common::ITEMS::Items::GetMaxStack(pNew), 0);
        }
        NextPhase();
    } else if (r.nPhase == 2 && ItemClassAt(eLoc) == nItemClass) {
        D2UnitStrc* pItem = D2Common::INVENTORY::Inventory::GetItemByGridOffset(Player()->pInventory, eLoc);
        Log("\"%s\" worn at %s, quantity %d", szCode, szLoc, D2Common::Stats::StatsEx::GetUnitStat(pItem, UNITSTAT_quantity, 0));
        return kPassed;
    }
    return r.nTicks > 100 ? kFailed : kRunning;
}

Result StepEquip(Run& r) {
    char szCode[8] = "", szLoc[8] = "rarm";
    sscanf(r.szStep, "%*s %4s %7s", szCode, szLoc);
    return StepEquipAt(r, szCode, szLoc);
}

Result StepUnequip(Run& r) {
    char szLoc[8] = "";
    sscanf(r.szStep, "%*s %7s", szLoc);
    return StepEquipAt(r, "", szLoc);
}

// item CODE ANGLE TILES [unid]: a new item of that code on the ground there; unid: a magic one, not identified.
Result StepItem(Run& r) {
    if (r.nPhase == 0) {
        char szCode[8] = "", szUnid[8] = "";
        float fAngle = 0.0f, fTiles = 0.0f;
        sscanf(r.szStep, "%*s %4s %f %f %7s", szCode, &fAngle, &fTiles, szUnid);
        uint32_t nCode = 0x20202020;  // four spaces: a code is padded with them
        memcpy(&nCode, szCode, strlen(szCode));
        const bool bUnid = !strcmp(szUnid, "unid");

        ServerPlayer tServer;
        const Point tAt = Polar(PlaceOf(tServer.pUnit), fAngle, fTiles);
        D2ItemGenContextStrc tItem = {};
        tItem.nItemClassid = D2Common::DATATBLS::ItemTbls::ItemsConvertItemCodeToItemClassId(nCode);
        tItem.pDrlgRoom = D2Common::Collision::DungeonFindRoomGame(D2Common::Units::UnitGetRoom(tServer.pUnit), tAt.nX, tAt.nY);
        if (tItem.nItemClassid == -1 || !tItem.pDrlgRoom) {
            Log("no item \"%s\", or no room there", szCode);
            return kFailed;
        }
        tItem.wItemFormat = tServer.pGame->wItemFormat;
        tItem.pUnit = tServer.pUnit;
        tItem.pGame = tServer.pGame;
        tItem.dwMode = 3;  // on the ground
        tItem.nPosX = tAt.nX;
        tItem.nPosY = tAt.nY;
        tItem.eQuality = bUnid ? QUALITY_MAGIC : QUALITY_NORMAL;
        tItem.usually_one = 1;
        tItem.nItemLevel = 10;
        D2UnitStrc* pItem = D2Game::ITEMS::Items::Drop::CreateItemInstance(tServer.pGame, &tItem, 0);
        if (!pItem || !D2Common::ITEMS::Items::CheckItemFlag(pItem, ITEMFLAG_IDENTIFIED, 0, (char*)"PadTestCall.cpp") != bUnid) {
            return kFailed;
        }
        r.tTarget = {UNIT_ITEM, (int)UnitGetId(pItem)};
        NextPhase();
        return kRunning;
    }
    D2UnitStrc* pUnit = UnitOf(r.tTarget);
    if (pUnit && IsGroundItem(pUnit)) {
        SetTarget(pUnit);
        return kPassed;
    }
    return r.nTicks > 50 ? kFailed : kRunning;
}

// dummy ANGLE TILES [LIFE]: a zombie there that stands still, with that life (20000). boss: the same, but a unique one.
Result StepDummy(Run& r) {
    if (r.nPhase == 0) {
        ServerPlayer tServer;
        D2UnitStrc* pMonster = g_nStill < 16 && g_nSpawned < 16 ? SpawnZombie(tServer, Polar(PlaceOf(tServer.pUnit), r.fArg[0], r.fArg[1])) : nullptr;
        if (!pMonster) {
            return kFailed;
        }
        if (!strcmp(r.szVerb, "boss")) {
            D2Game::Monsters::PromoteToUnique(tServer.pGame, pMonster);
        }
        const int nLife = (r.nArgs > 2 ? r.nArg[2] : 20000) << 8;
        D2Common::Stats::StatsEx::SetUnitStat(pMonster, UNITSTAT_maxhp, nLife, 0);
        D2Common::Stats::StatsEx::SetUnitStat(pMonster, UNITSTAT_hitpoints, nLife, 0);
        g_aSpawned[g_nSpawned++] = {UNIT_MONSTER, (int)UnitGetId(pMonster)};
        g_anStill[g_nStill++] = (int)UnitGetId(pMonster);
        r.tTarget = g_aSpawned[g_nSpawned - 1];
        NextPhase();
        return kRunning;
    }
    D2UnitStrc* pUnit = UnitOf(r.tTarget);
    if (pUnit) {
        SetTarget(pUnit);
        return kPassed;
    }
    return r.nTicks > 50 ? kFailed : kRunning;
}

// thing CLASS ANGLE TILES: a new object of that class there (objects.txt's row: 5 a chest, 7 a barrel, 15 a door, 59 a town portal).
Result StepThing(Run& r) {
    if (r.nPhase == 0) {
        ServerPlayer tServer;
        const Point tAt = Polar(PlaceOf(tServer.pUnit), r.fArg[1], r.fArg[2]);
        D2RoomStrc* pRoom = D2Common::Collision::DungeonFindRoomGame(D2Common::Units::UnitGetRoom(tServer.pUnit), tAt.nX, tAt.nY);
        D2UnitStrc* pThing = pRoom ? D2Game::UNIT::SUnit::CreateUnit(UNIT_OBJECT, r.nArg[0], tAt.nX, tAt.nY, tServer.pGame, pRoom, 1, 0, 0) : nullptr;
        if (!pThing) {
            return kFailed;
        }
        r.tTarget = {UNIT_OBJECT, (int)UnitGetId(pThing)};
        NextPhase();
        return kRunning;
    }
    D2UnitStrc* pUnit = UnitOf(r.tTarget);
    if (pUnit) {
        SetTarget(pUnit);
        return kPassed;
    }
    return r.nTicks > 50 ? kFailed : kRunning;
}

// corpse [ANGLE TILES]: a dead zombie there (to the right, 5 tiles).
Result StepCorpse(Run& r) {
    if (r.nPhase == 0) {
        ServerPlayer tServer;
        const Point tAt = Polar(PlaceOf(tServer.pUnit), r.nArgs ? r.fArg[0] : 0.0f, r.nArgs > 1 ? r.fArg[1] : 5.0f);
        D2UnitStrc* pMonster = SpawnZombie(tServer, tAt);
        if (!pMonster) {
            return kFailed;
        }
        D2ModeChangeStrc tDeath = {};
        D2Game::Monster::MonsterMode::MonmodeInitModeChange(pMonster, eD2MonsterAnimMode_ns::Death, &tDeath);
        D2Game::Monster::MonsterMode::ExecuteLifecycleTransition(tServer.pGame, &tDeath, 1);
        r.tTarget = {UNIT_MONSTER, (int)UnitGetId(pMonster)};
        NextPhase();
        return kRunning;
    }
    D2UnitStrc* pUnit = UnitOf(r.tTarget);
    if (pUnit && UNIT::CUnit::IsActive(pUnit) && PhaseTicks() > 40) {
        SetTarget(pUnit);
        return kPassed;
    }
    return r.nTicks > 150 ? kFailed : kRunning;
}

// merc: the act 1 mercenary, as Kashya's reward gives it.
Result StepMerc(Run& r) {
    if (r.nPhase == 0) {
        r.nMode = CountSide(kSideFriend);
        ServerPlayer tServer;
        int nNpc;
        D2GameNpcStrc* pKashya = D2Game::UNIT::sunitproxy::GetGameNpcbyClassId(tServer.pGame, 150, &nNpc);
        if (!pKashya) {
            return kFailed;
        }
        D2Game::UNIT::SUNITNPC::InitNpcInventory(tServer.pGame, 150, pKashya);  // her hire list, else made when she is first talked to
        D2Game::UNIT::SUNITNPC::HireMercFromNpc(tServer.pGame, tServer.pUnit, 150);
        NextPhase();
        return kRunning;
    }
    if (CountSide(kSideFriend) > r.nMode) {
        return kPassed;
    }
    return r.nTicks > 150 ? kFailed : kRunning;
}

// cast ID [ANGLE TILES]: casts it once with the right hand and sees it done, on the nearest corpse when it takes one, else at that point (right, 4 tiles).
// This is how the steps make pets: skill ID, then cast ID.
Result StepCast(Run& r) {
    D2SkillStrc* pSkill = OwnSkill(r.nArg[0]);
    SkillInfo tInfo;
    if (!DescribeSkill(Player(), pSkill, &tInfo)) {
        Log("the character has no skill %d to cast", r.nArg[0]);
        return kFailed;
    }
    ServerPlayer tSeen;
    r.bActed |= r.nPhase && IsAction(UnitGetMode(tSeen.pUnit)) &&
                SkillIdOf(D2Common::Units::GetCurrentSkill(tSeen.pUnit)) == r.nArg[0];
    if (r.nPhase == 0) {
        r.nLife = CountSide(kSideFriend);
        GAME::Msg::D2GSSendIntInt(0x3c, r.nArg[0], -1);
        D2Common::Skills::SelectSkillRight(Player(), r.nArg[0], -1);
        NextPhase();
    } else if (r.nPhase == 1 && PhaseTicks() >= 3) {
        D2UnitStrc* pTarget = nullptr;
        if (tInfo.nTargets & kTargetCorpse) {
            pTarget = Nearest([](D2UnitStrc* pUnit) { return UnitGetType(pUnit) == UNIT_MONSTER && UNIT::CUnit::IsActive(pUnit) != 0; });
        }
        const Point tAt = Polar(PlaceOf(Player()), r.nArgs > 1 ? r.fArg[1] : 0.0f, r.nArgs > 2 ? r.fArg[2] : 4.0f);
        if (Press(r, FALSE, pTarget, tAt.nX, tAt.nY, FALSE, FALSE) == PAD_PRESS_DONE) {
            NextPhase();
        }
    } else if (r.nPhase == 2) {
        PadSkill(FALSE, PAD_UP, nullptr, 0, 0, FALSE, FALSE);
        NextPhase();
    } else if (r.nPhase == 3 && PhaseTicks() >= 40 && IsStanding(Player())) {
        const int nFriends = CountSide(kSideFriend);
        const bool bSummon = pSkill->pRecord->summon >= 0;
        const bool bDone = tInfo.eKind == kSkillAura ? SkillIdOf(D2Common::Units::GetRightSkill(tSeen.pUnit)) == r.nArg[0]
                                                     : r.bActed && (!bSummon || nFriends);
        Log("cast %d: %s, %d pets and mercenaries near, %d before", r.nArg[0], r.bActed ? "seen" : "NOT seen", nFriends, r.nLife);
        return bDone ? kPassed : kFailed;
    }
    return r.nTicks > 250 ? kFailed : kRunning;
}

// clear: removes every monster near that the steps did not make, and keeps the living ones away from then on.
Result StepClear(Run& r) {
    g_bClear = true;
    if (r.nPhase == 0) {
        Log("%d monsters removed", RemoveStrangers(true));
        NextPhase();
    }
    if (PhaseTicks() < 10) {
        return kRunning;
    }
    const int nLeft = CountStrangers();
    Log("%d enemies not of the steps are left", nLeft);
    return nLeft ? kFailed : kPassed;
}

// ---- a character with things to lose ----

constexpr struct {
    const char* szName;
    eInventoryPage ePage;
} kPages[] = {{"inv", INVPAGE_INVENTORY}, {"trade", INVPAGE_TRADEGRID1}, {"trade2", INVPAGE_TRADEGRID2}, {"cube", INVPAGE_CUBE}, {"stash", INVPAGE_STASH}};

// An item's code without the spaces that pad it to four.
void CodeOf(D2UnitStrc* pItem, char* szCode) {
    const D2ItemsTxt* pLine = D2Common::DATATBLS::ItemTbls::ItemsGetLine(UnitGetClass(pItem));
    memcpy(szCode, pLine ? (const char*)&pLine->dwCode : "?   ", sizeof(pLine->dwCode));
    szCode[4] = 0;
    szCode[strcspn(szCode, " ")] = 0;
}

void SetServerStat(const ServerPlayer& tServer, eD2UnitStat eStat, int nValue) {
    D2Common::Stats::StatsEx::SetUnitStat(tServer.pUnit, eStat, nValue, 0);
    D2Game::PLAYER::PlayerMsg::SendAttributeUpdate(tServer.pUnit, eStat, nValue, tServer.pUnit);
}

int StatOf(D2UnitStrc* pUnit, eD2UnitStat eStat) {
    return D2Common::Stats::StatsEx::GetUnitStat(pUnit, eStat, 0);
}

// gold N [stash]: N gold carried, or in the stash.
Result StepGold(Run& r) {
    const eD2UnitStat eStat = strstr(r.szStep, "stash") ? UNITSTAT_goldbank : UNITSTAT_gold;
    if (r.nPhase == 0) {
        ServerPlayer tServer;
        SetServerStat(tServer, eStat, r.nArg[0]);
        NextPhase();
        return kRunning;
    }
    return StatOf(Player(), eStat) == r.nArg[0] ? kPassed : r.nTicks > 50 ? kFailed : kRunning;
}

// points STAT SKILL: that many stat and skill points to spend.
Result StepPoints(Run& r) {
    if (r.nPhase == 0) {
        ServerPlayer tServer;
        SetServerStat(tServer, UNITSTAT_statpts, r.nArg[0]);
        SetServerStat(tServer, UNITSTAT_newskills, r.nArg[1]);
        NextPhase();
        return kRunning;
    }
    return StatOf(Player(), UNITSTAT_statpts) == r.nArg[0] && StatOf(Player(), UNITSTAT_newskills) == r.nArg[1] ? kPassed
           : r.nTicks > 50                                                                                      ? kFailed
                                                                                                                : kRunning;
}

// life N: N life left, for a hit that kills.
Result StepLife(Run& r) {
    ServerPlayer tServer;
    SetServerStat(tServer, UNITSTAT_hitpoints, r.nArg[0] << 8);
    return kPassed;
}

enum Placed { kPlaced, kNoRoom, kNoSuchItem };

// A new normal item of that code, into a page of the server's inventory or into the belt; bWorn: with 1 durability left,
// bSockets: with as many empty sockets as it takes.
Placed Give(const ServerPlayer& tServer, const char* szCode, const char* szWhere, bool bWorn, bool bSockets) {
    uint32_t nCode = 0x20202020;  // four spaces: a code is padded with them
    memcpy(&nCode, szCode, strnlen(szCode, sizeof(nCode)));
    int nClass = -1;
    D2Common::DATATBLS::ItemTbls::ConvertItemCodeToClassIdAndGetItemsTxtLine(nCode, &nClass);
    int nPage = -1;
    for (const auto& t : kPages) {
        if (!strcmp(t.szName, szWhere)) {
            nPage = t.ePage;
        }
    }
    const bool bBelt = !strcmp(szWhere, "belt");
    if (nClass < 0 || (nPage < 0 && !bBelt)) {
        return kNoSuchItem;
    }
    const int nLevel = D2Game::ITEMS::Items::Drop::GetLevel(tServer.pUnit, LEVEL_None);
    D2UnitStrc* pItem = D2Game::ITEMS::Items::Drop::CreateFromTemplate(tServer.pUnit, nClass, tServer.pGame, eD2ItemAnimMode_ns::Cursor,
                                                                      QUALITY_NORMAL, 1, 1, nLevel, 0, 0, 0);
    if (!pItem) {
        return kNoSuchItem;
    }
    if (D2Common::ITEMS::Items::IsStackable(pItem)) {
        D2Common::Stats::StatsEx::SetUnitStat(pItem, UNITSTAT_quantity, D2Common::ITEMS::Items::GetMaxStack(pItem), 0);
    }
    if (bWorn) {
        D2Common::Stats::StatsEx::SetUnitStat(pItem, UNITSTAT_durability, 1, 0);
    }
    if (bSockets) {
        D2Common::ITEMS::Items::SetSocketCount(pItem, 6);
    }
    D2Common::ITEMS::Items::SetItemDataPage(pItem, bBelt ? INVPAGE_INVENTORY : (eInventoryPage)nPage);
    bool bPlaced;
    if (bBelt) {
        BOOL bBad = FALSE;
        bPlaced = D2Common::ITEMS::Items::GetTxtItemTypesBeltable(pItem) &&
                  D2Game::ITEMS::ItemMode::TryPlaceInBelt(tServer.pGame, tServer.pUnit, UnitGetId(pItem), 0, 1, &bBad);
    } else {
        bPlaced = D2Game::ITEMS::ItemMode::ItemToInventory((char*)"PadTestCall.cpp", __LINE__, tServer.pGame, tServer.pUnit, UnitGetId(pItem), 0, 0, 1,
                                                           1, nullptr) != 0;
    }
    if (!bPlaced) {
        D2Game::UNIT::SUnit::FreeServerUnit(tServer.pGame, pItem);
        return kNoRoom;
    }
    return kPlaced;
}

// give CODE [inv|trade|trade2|cube|stash|belt] [COUNT] [worn] [sockets]: new items of that code there, worn: in need of repair. fill CODE [inv|stash|cube]: as many as there is room for.
Result StepGive(Run& r) {
    if (r.nPhase == 0) {
        char szCode[8] = "", szWhere[8] = "inv", szWord[16];
        int nCount = 1, nRead = 0;
        bool bWorn = false, bSockets = false;
        const char* szRest = r.szStep;
        sscanf(szRest, "%*s%n", &nRead);  // past the verb
        sscanf(szRest += nRead, "%4s%n", szCode, &nRead);
        while (sscanf(szRest += nRead, "%15s%n", szWord, &nRead) == 1) {
            const bool bPage = !strcmp(szWord, "belt") || std::any_of(std::begin(kPages), std::end(kPages),
                                                                      [&](const auto& t) { return !strcmp(t.szName, szWord); });
            if (bPage) {
                snprintf(szWhere, sizeof szWhere, "%s", szWord);
            } else if (!strcmp(szWord, "worn")) {
                bWorn = true;
            } else if (!strcmp(szWord, "sockets")) {
                bSockets = true;
            } else if (strspn(szWord, "0123456789") == strlen(szWord)) {
                nCount = atoi(szWord);
            } else {
                Log("\"%s\" is no word of this step", szWord);
                return kFailed;
            }
        }
        const bool bFill = !strcmp(r.szVerb, "fill");
        // Placing an item clears the server's cursor, so what is held there would be lost.
        if (D2Common::INVENTORY::Inventory::INVENTORYGetHandItem(Player()->pInventory)) {
            Log("an item is on the cursor: give and fill come before cursor");
            return kFailed;
        }
        r.nLife = CountItems();
        ServerPlayer tServer;
        int nPlaced = 0;
        Placed ePlaced = kPlaced;
        while (nPlaced < (bFill ? 200 : nCount) && (ePlaced = Give(tServer, szCode, szWhere, bWorn, bSockets)) == kPlaced) {
            nPlaced++;
        }
        Log("%d \"%s\" put in %s", nPlaced, szCode, szWhere);
        if (ePlaced == kNoSuchItem || (bFill ? ePlaced != kNoRoom : nPlaced != nCount)) {
            return kFailed;
        }
        r.nMode = r.nLife + nPlaced;
        NextPhase();
        return kRunning;
    }
    if (CountItems() == r.nMode) {
        return kPassed;
    }
    if (r.nTicks <= 100) {
        return kRunning;
    }
    Log("the client has %d items, not %d", CountItems(), r.nMode);
    return kFailed;
}

// cursor CODE: picks that item out of the inventory onto the cursor, by the packet a click sends.
Result StepCursor(Run& r) {
    D2UnitStrc* pHeld = D2Common::INVENTORY::Inventory::INVENTORYGetHandItem(Player()->pInventory);
    if (r.nPhase == 0) {
        char szWant[8] = "", szCode[8];
        sscanf(r.szStep, "%*s %4s", szWant);
        for (D2UnitStrc* pItem = D2Common::INVENTORY::Inventory::GetFirstItem(Player()->pInventory); pItem;
             pItem = D2Common::INVENTORY::Inventory::GetNextItem(pItem)) {
            CodeOf(pItem, szCode);
            if (UnitGetMode(pItem) == eD2ItemAnimMode_ns::Container && !strcmp(szCode, szWant) &&
                D2Common::ITEMS::Items::GetContainingInventoryPage(pItem) == INVPAGE_INVENTORY) {
                GAME::Msg::D2GSSendInt(0x19, UnitGetId(pItem));
                NextPhase();
                return kRunning;
            }
        }
        Log("no \"%s\" in the inventory", szWant);
        return kFailed;
    }
    return pHeld ? kPassed : r.nTicks > 100 ? kFailed : kRunning;
}

// waypoints: all of act 1's and Lut Gholein's, so that the panel has a second tab. waypoints all: every act's, so that it has all of them.
Result StepWaypoints(Run& r) {
    if (r.nPhase == 0) {
        const bool bAll = strstr(r.szStep, " all") != nullptr;
        ServerPlayer tServer;
        D2WaypointStrc* pWaypoint = D2Game::PLAYER::PlayerMsg::GetWaypointsForCurrentDifficulty(tServer.pGame, tServer.pUnit);
        for (int i = 0; i <= (bAll ? 38 : 9); i++) {  // 38: the last of act 5's
            D2Common::Waypoints::EnableWaypoint(pWaypoint, (uint16_t)i);
        }
        for (const eD2Quests eAct : {QUEST_AbleGoToAct2, QUEST_AbleGoToAct3, QUEST_AbleGoToAct4, QUEST_AbleGoToAct5}) {
            D2Common::QuestRecord::SetQuestState(D2Game::Quests::QUESTS::GetQuestBitBuffer(tServer.pGame, tServer.pUnit), eAct,
                                                 QUESTSTATE_Completed);
            if (!bAll) {
                break;
            }
        }
        D2Game::Quests::QUESTS::SendQuestInfoToUnit(tServer.pGame, tServer.pUnit);
        NextPhase();
        return kRunning;
    }
    return PhaseTicks() > 10 ? kPassed : kRunning;
}

// quest N: that quest (eD2Quests) done, as for Kashya's hire list; quest N pending: its reward waiting, as for Charsi's imbue.
Result StepQuest(Run& r) {
    if (r.nPhase == 0) {
        ServerPlayer tServer;
        D2Common::QuestRecord::SetQuestState(D2Game::Quests::QUESTS::GetQuestBitBuffer(tServer.pGame, tServer.pUnit), (eD2Quests)r.nArg[0],
                                             strstr(r.szStep, " pending") ? QUESTSTATE_RewardAwaits : QUESTSTATE_Completed);
        D2Game::Quests::QUESTS::SendQuestInfoToUnit(tServer.pGame, tServer.pUnit);
        NextPhase();
        return kRunning;
    }
    return PhaseTicks() > 10 ? kPassed : kRunning;
}

constexpr struct {
    const char* szName;
    eD2UnitType eType;
    int nClass;
} kPlaces[] = {{"stash", UNIT_OBJECT, 267}, {"waypoint", UNIT_OBJECT, 119}, {"akara", UNIT_MONSTER, 148},  {"charsi", UNIT_MONSTER, 154},
               {"gheed", UNIT_MONSTER, 147}, {"kashya", UNIT_MONSTER, 150}, {"warriv", UNIT_MONSTER, 155},
               {"larzuk", UNIT_MONSTER, 511}};

// near WHAT: walks up to the stash, the waypoint or that NPC of act 1's town, or to Larzuk after `harrogath`.
Result StepNear(Run& r) {
    char szWhat[12] = "";
    sscanf(r.szStep, "%*s %11s", szWhat);
    Point tGoal = {};
    bool bFound = false;
    for (const auto& t : kPlaces) {
        if (strcmp(t.szName, szWhat)) {
            continue;
        }
        ServerPlayer tServer;
        for (int i = 0; i < 128 && !bFound; i++) {
            for (D2UnitStrc* pUnit = tServer.pGame->pUnitList[t.eType][i]; pUnit && !bFound; pUnit = pUnit->pListNext) {
                if ((int)UnitGetClass(pUnit) == t.nClass) {
                    tGoal = PlaceOf(pUnit);
                    bFound = true;
                }
            }
        }
    }
    if (!bFound) {
        Log("no \"%s\" in this game", szWhat);
        return kFailed;
    }
    const Result eResult = GoTowards(r, tGoal, 4);
    if (eResult != kRunning) {
        Log("\"%s\" at %d,%d, %d tiles away", szWhat, tGoal.nX, tGoal.nY, Distance(PlaceOf(Player()), tGoal));
    }
    return eResult;
}

// ---- later: done while the pad script runs ----

struct Later {
    int nTicks;  // after the steps end
    char szWhat[48];
} g_aLater[8];
int g_nLater;
int g_nSinceEnd = -1;

// ---- the background: asking for the save as Android's pause and stop do ----

bool g_bWatchStill;

// asksave: from a thread of its own, which waits as onStop does.
Result StepAskSave(Run&) {
    g_bWatchStill = true;
    std::thread([] {
        const auto tStart = std::chrono::steady_clock::now();
        const int nAsk = AskSave();
        const bool bAnswered = WaitSaved(nAsk, 1500);
        const std::chrono::duration<double, std::milli> tTook = std::chrono::steady_clock::now() - tStart;
        fprintf(stderr, "PadTrace asksave %d: %s after %.1f ms\n", nAsk, bAnswered ? "answered" : "NO ANSWER", tTook.count());
    }).detach();
    return kPassed;
}

// savelimits: the character's save in a buffer of every size: whole where it fits, refused where not, and never a byte past the end.
Result StepSaveLimits(Run&) {
    ServerPlayer tServer;
    const auto Build = [&](std::vector<uint8_t>* paBytes) {
        int nSize = 0;
        D2Game::PLAYER::PlayerSave2::CreateSaveFile(tServer.pGame, tServer.pUnit, paBytes->data(), &nSize, (int)paBytes->size(), 0, 0);
        return nSize;
    };
    std::vector<uint8_t> aWhole(D2_SAVE_FILE_MAX);
    const int nWhole = Build(&aWhole);
    int nBad = nWhole <= 0;
    for (int n = 0; n <= nWhole + 8; n++) {
        std::vector<uint8_t> aBytes(n);
        const int nSize = Build(&aBytes);
        // The time and the checksum may differ.
        const bool bSame = nSize == nWhole && !memcmp(&aBytes[0x34], &aWhole[0x34], nWhole - 0x34);
        nBad += n < nWhole ? nSize != 0 : !bSame;
    }
    Log("savelimits: %d bytes, %d sizes wrong", nWhole, nBad);
    return nBad ? kFailed : kPassed;
}

// background: SDL's event for it, with what Android's thread does there left out: the game goes on.
Result StepEnterBackground(Run&) {
    g_bWatchStill = true;
#if !D2_TARGET_SERVER
    const int nAsk = AskSave();
    SDL_Event tEvent = {};
    tEvent.type = SDL_EVENT_WILL_ENTER_BACKGROUND;
    SDL_PushEvent(&tEvent);
    fprintf(stderr, "PadTrace background: ask %d %s when the event returns\n", nAsk, WaitSaved(nAsk, 0) ? "answered" : "NOT ANSWERED");
#endif
    return kPassed;
}

// Every frame: whether the server's frames stand still, and under which menu.
void WatchStill() {
    static uint32_t s_nFrame;
    static int s_nStill;
    ::SGAMEDATA* pGame = D2Game::GAME::Server::QServerGetFirstActiveGame();
    if (!pGame) {
        return;  // destroyed while leaving
    }
    const uint32_t nFrame = pGame->dwGameFrame;
    D2Game::GAME::Server::LeaveCriticalSectionLastGameServer();
    if (nFrame != s_nFrame) {
        if (s_nStill >= 100) {
            fprintf(stderr, "PadTrace still: goes on at frame %u\n", nFrame);
        }
        s_nFrame = nFrame;
        s_nStill = 0;
    } else if (++s_nStill == 100) {
        fprintf(stderr, "PadTrace still: frame %u for 100 calls, gold %d, act %d, esc menu %d, controls page %d, mode %d\n", nFrame,
                StatOf(Player(), UNITSTAT_gold), (int)Player()->nAct + 1,
                (int)UI::ui::GetUIFlag(UI_ESCMENU), (int)UI::ui::GetUIFlag(UI_CONFIG), (int)UnitGetMode(Player()));
        StepAskSave(g_tRun);  // as onStop after onPause: nothing more to write
    }
}

// later TICKS walk DX DY | moor | harrogath asksave | harrogath background | spawn DX DY | life N | gold N | points STAT SKILL | config | asksave | background | leave asksave | leave background
Result StepLater(Run& r) {
    if (g_nLater == 8) {
        return kFailed;
    }
    Later& t = g_aLater[g_nLater++];
    return sscanf(r.szStep, "%*s %d %47[^\n]", &t.nTicks, t.szWhat) == 2 ? kPassed : kFailed;
}

void DoLater(const char* szWhat) {
    char szVerb[16] = "";
    int nX = 0, nY = 0;
    sscanf(szWhat, "%15s %d %d", szVerb, &nX, &nY);
    if (!strcmp(szVerb, "walk")) {
        const Point tAt = PlaceOf(Player());
        Move({tAt.nX + nX, tAt.nY + nY}, FALSE);
    } else if (!strcmp(szVerb, "moor")) {
        ServerPlayer tServer;
        D2Game::GAME::Level::InitLevel(tServer.pGame, tServer.pUnit, LEVEL_BloodMoor, 0);
    } else if (!strcmp(szVerb, "harrogath")) {
        ServerPlayer tServer;
        D2Game::GAME::Level::InitLevel(tServer.pGame, tServer.pUnit, LEVEL_Harrogath, 0);
        // The act is loaded within one tick here, so no frame of ours begins in that state.
        fprintf(stderr, "PadTrace act: connection state %d\n", tServer.pGame->pClient->ConnectionState);
        strstr(szWhat, "background") ? StepEnterBackground(g_tRun) : StepAskSave(g_tRun);
    } else if (!strcmp(szVerb, "spawn")) {
        Spawn(nX, nY);
    } else if (!strcmp(szVerb, "life")) {
        ServerPlayer tServer;
        SetServerStat(tServer, UNITSTAT_hitpoints, nX << 8);
    } else if (!strcmp(szVerb, "gold")) {
        ServerPlayer tServer;
        SetServerStat(tServer, UNITSTAT_gold, nX);
    } else if (!strcmp(szVerb, "points")) {
        ServerPlayer tServer;
        SetServerStat(tServer, UNITSTAT_statpts, nX);
        SetServerStat(tServer, UNITSTAT_newskills, nY);
    } else if (!strcmp(szVerb, "config")) {
        UI::ui::SetUIFlag(UI_CONFIG, UI_SET, 0);
    } else if (!strcmp(szVerb, "asksave")) {
        StepAskSave(g_tRun);
    } else if (!strcmp(szVerb, "background")) {
        StepEnterBackground(g_tRun);
    } else if (!strcmp(szVerb, "leave")) {
        SendMessageA(D2gfx::D2GFX::GetHwnd(), WM_CLOSE, 0, 0);
        // The server handles it within this frame.
        strstr(szWhat, "background") ? StepEnterBackground(g_tRun) : StepAskSave(g_tRun);
    }
}

void RunLater() {
    g_nSinceEnd++;
    for (int i = 0; i < g_nLater; i++) {
        if (g_aLater[i].nTicks == g_nSinceEnd) {
            Log("later: %s", g_aLater[i].szWhat);
            DoLater(g_aLater[i].szWhat);
        }
    }
}

struct When {
    char szState[12];
    char szWhat[48];
} g_tWhen;

// when dying|dead|inv|stash|shop|npcmenu WHAT: once, in the first frame of that state, what `later` can do.
Result StepWhen(Run& r) {
    return sscanf(r.szStep, "%*s %11s %47[^\n]", g_tWhen.szState, g_tWhen.szWhat) == 2 ? kPassed : kFailed;
}

void RunWhen() {
    const int nMode = UnitGetMode(Player());
    const struct {
        const char* szState;
        bool bNow;
    } aStates[] = {{"dying", nMode == eD2PlayerAnimMode_ns::Death},
                   {"dead", nMode == eD2PlayerAnimMode_ns::Dead},
                   {"inv", UI::ui::GetUIFlag(UI_INVENTORY) != 0},
                   {"stash", UI::ui::GetUIFlag(UI_STASH) != 0},
                   {"shop", UI::ui::GetUIFlag(UI_NPCSHOP) != 0},
                   {"npcmenu", UI::ui::GetUIFlag(UI_NPCMENU) != 0}};
    for (const auto& t : aStates) {
        if (t.bNow && !strcmp(t.szState, g_tWhen.szState)) {
            g_tWhen.szState[0] = '\0';
            fprintf(stderr, "PadTrace when %s: %s\n", t.szState, g_tWhen.szWhat);
            DoLater(g_tWhen.szWhat);
        }
    }
}

// ---- trace: one line for each change, from the `trace` step on, also after the steps have ended ----

bool g_bTrace;

void Trace(const char* szFormat, ...) {
    char szText[768];
    va_list tArgs;
    va_start(tArgs, szFormat);
    vsnprintf(szText, sizeof(szText), szFormat, tArgs);
    va_end(tArgs);
    fprintf(stderr, "PadTrace t=%d %s\n", GAME::Game::GetEntryIndex(), szText);
}

struct Packet {
    uint8_t nId;
    const char* szName;
    char cShape;  // p: a point; u: a unit; s: a skill to select; h: a hotkey
};

constexpr Packet kPackets[] = {
    {0x01, "walk-to", 'p'},           {0x02, "walk-to-unit", 'u'},       {0x03, "run-to", 'p'},
    {0x04, "run-to-unit", 'u'},       {0x05, "left-at-point", 'p'},      {0x06, "left-on-unit", 'u'},
    {0x07, "left-on-unit-standing", 'u'}, {0x08, "left-held-point", 'p'}, {0x09, "left-held-unit", 'u'},
    {0x0a, "left-held-unit-standing", 'u'}, {0x0c, "right-at-point", 'p'}, {0x0d, "right-on-unit", 'u'},
    {0x0e, "right-on-unit-standing", 'u'}, {0x0f, "right-held-point", 'p'}, {0x10, "right-held-unit", 'u'},
    {0x11, "right-held-unit-standing", 'u'}, {0x12, "stop-channel", 0},  {0x13, "interact", 'u'},
    {0x16, "pick-up", 0},             {0x3c, "select", 's'},             {0x51, "hotkey", 'h'},
};

// Where a point or a unit lies from there: tiles and screen angle.
void Where(char* szText, size_t nSize, Point tFrom, Point tTo) {
    snprintf(szText, nSize, "%.1f tiles at angle %d", hypotf((float)(tTo.nX - tFrom.nX), (float)(tTo.nY - tFrom.nY)),
             AngleOf(tTo.nX - tFrom.nX, tTo.nY - tFrom.nY));
}

// The same packet again is counted, not printed, until it stops coming for half a second.
struct LastPacket {
    char aBytes[16];
    int nSize;
    int nTick;
    int nRepeats;
} g_tLastPacket;

void FlushRepeats() {
    if (g_tLastPacket.nRepeats) {
        Trace("packet repeated %d more times", g_tLastPacket.nRepeats);
        g_tLastPacket.nRepeats = 0;
    }
}

void TracePacket(D2UnitStrc* pUnit, const char* pBytes, uint32_t nSize) {
    const Packet* pPacket = nullptr;
    for (const Packet& t : kPackets) {
        if (t.nId == (uint8_t)pBytes[0]) {
            pPacket = &t;
        }
    }
    if (!pPacket) {
        return;
    }
    const int nTick = GAME::Game::GetEntryIndex();
    const int nKept = nSize < sizeof(g_tLastPacket.aBytes) ? (int)nSize : (int)sizeof(g_tLastPacket.aBytes);
    if (nKept == g_tLastPacket.nSize && nTick - g_tLastPacket.nTick <= 12 && !memcmp(pBytes, g_tLastPacket.aBytes, nKept)) {
        g_tLastPacket.nTick = nTick;
        g_tLastPacket.nRepeats++;
        return;
    }
    FlushRepeats();
    memcpy(g_tLastPacket.aBytes, pBytes, nKept);
    g_tLastPacket.nSize = nKept;
    g_tLastPacket.nTick = nTick;

    char szText[96] = "";
    const Point tFrom = PlaceOf(pUnit);
    if (pPacket->cShape == 'p' && nSize >= 5) {
        uint16_t aAt[2];
        memcpy(aAt, pBytes + 1, sizeof(aAt));
        char szWhere[48];
        Where(szWhere, sizeof(szWhere), tFrom, {aAt[0], aAt[1]});
        snprintf(szText, sizeof(szText), " %d,%d: %s", aAt[0], aAt[1], szWhere);
    } else if (pPacket->cShape == 'u' && nSize >= 9) {
        uint32_t aUnit[2];
        memcpy(aUnit, pBytes + 1, sizeof(aUnit));
        D2UnitStrc* pTarget = aUnit[0] <= UNIT_MONSTER ? UNIT::CUnit::UnitGetFromId(aUnit[1], (eD2UnitType)aUnit[0]) : nullptr;
        char szWhere[48] = "";
        if (pTarget) {
            Where(szWhere, sizeof(szWhere), tFrom, PlaceOf(pTarget));
        }
        snprintf(szText, sizeof(szText), " type %u id %u%s%s", aUnit[0], aUnit[1], pTarget ? ": " : "", szWhere);
    } else if (pPacket->cShape == 's' && nSize >= 9) {
        uint32_t aSkill[2];
        memcpy(aSkill, pBytes + 1, sizeof(aSkill));
        snprintf(szText, sizeof(szText), " %s skill %u, item %d", aSkill[0] >> 31 ? "left" : "right", aSkill[0] & 0x7fffffff, (int)aSkill[1]);
    } else if (pPacket->cShape == 'h' && nSize >= 9) {
        uint32_t nArg;
        memcpy(&nArg, pBytes + 1, sizeof(nArg));
        snprintf(szText, sizeof(szText), " slot %u skill %d", (nArg >> 16) + 1, (nArg & 0x7fff) == 0x7fff ? -1 : (int)(nArg & 0x7fff));
    }
    Trace("packet %s%s", pPacket->szName, szText);
}

D2NET_SERVER_CLTtoD2GS g_apfnPacket[CCMD_COUNT];

eD2ServerIncomingStatus __fastcall TracedPacket(::SGAMEDATA* pGame, D2UnitStrc* pUnit, char* pBytes, uint32_t nSize) {
    TracePacket(pUnit, pBytes, nSize);
    return g_apfnPacket[(uint8_t)pBytes[0]](pGame, pUnit, pBytes, nSize);
}

// The server runs in this program and on this thread: its handler table shows what reaches it.
void HookPackets() {
    for (const Packet& t : kPackets) {
        if (NET_D2GS_SERVER_INCOMING[t.nId].fpHandler && NET_D2GS_SERVER_INCOMING[t.nId].fpHandler != TracedPacket) {
            g_apfnPacket[t.nId] = NET_D2GS_SERVER_INCOMING[t.nId].fpHandler;
            NET_D2GS_SERVER_INCOMING[t.nId].fpHandler = TracedPacket;
        }
    }
}

const char* ModeName(int nMode) {
    static const char* const kNames[] = {"DT-death", "NU-neutral", "WL-walk", "RN-run", "GH-gethit", "TN-town-neutral", "TW-town-walk",
                                         "A1-attack", "A2-attack", "BL-block", "SC-cast", "TH-throw", "KK-kick", "S1-skill", "S2-skill",
                                         "S3-skill", "S4-skill", "DD-dead", "SQ-sequence", "KB-knockback"};
    return nMode >= 0 && nMode < 20 ? kNames[nMode] : "?";
}

int FacingAngle() {
    // The game's 64 directions go round the map, with world +y between 7 and 8.
    const float fFacing = (D2Common::Units::PathGetCurrentDirection(Player()) - 7.5f) * 5.625f / kDegrees;
    return AngleOf((int)lroundf(-sinf(fFacing) * 1000), (int)lroundf(cosf(fFacing) * 1000));
}

void AppendF(char* szText, size_t nSize, const char* szFormat, ...) {
    const size_t nLength = strlen(szText);
    va_list tArgs;
    va_start(tArgs, szFormat);
    vsnprintf(szText + nLength, nSize - nLength, szFormat, tArgs);
    va_end(tArgs);
}

// Who is there, for the start of a trace.
void TraceScene() {
    ServerPlayer tServer;
    const Point tAt = PlaceOf(Player());
    int nShown = 0;
    EachNear([&](D2UnitStrc* pUnit) {
        const Side eSide = SideOf(tServer, pUnit);
        if (eSide == kSideNone || nShown >= 40 || Distance(tAt, PlaceOf(pUnit)) > 30) {
            return;
        }
        nShown++;
        char szWhere[48];
        Where(szWhere, sizeof(szWhere), tAt, PlaceOf(pUnit));
        Trace("scene: %s id %d class %d, %s", eSide == kSideEnemy ? "enemy" : eSide == kSideFriend ? "friend" : "corpse", (int)UnitGetId(pUnit),
              (int)UnitGetClass(pUnit), szWhere);
    });
    Trace("scene: %d of them within 30 tiles", nShown);
}

// The life of every monster near, to report the hits.
struct Shown {
    int nGUID;
    int nLife;
    bool bDead;
};

Shown g_aShown[128];
int g_nShown;

void TraceLives() {
    EachNear([](D2UnitStrc* pUnit) {
        if (UnitGetType(pUnit) != UNIT_MONSTER || IsTownNpc(pUnit)) {
            return;
        }
        const int nGUID = (int)UnitGetId(pUnit);
        const bool bDead = UNIT::CUnit::IsActive(pUnit) != 0;
        const int nLife = bDead ? 0 : LifeOf(pUnit);
        int i = 0;
        while (i < g_nShown && g_aShown[i].nGUID != nGUID) {
            i++;
        }
        if (i == g_nShown) {
            if (g_nShown < 128) {
                g_aShown[g_nShown++] = {nGUID, nLife, bDead};
            }
            return;
        }
        Shown& t = g_aShown[i];
        if (bDead && !t.bDead) {
            Trace("monster %d died", nGUID);
        } else if (!bDead && nLife != t.nLife) {
            Trace("monster %d life %d -> %d (of the client's scale)", nGUID, t.nLife, nLife);
        }
        t.nLife = nLife;
        t.bDead = bDead;
    });
}

void TraceTick() {
    static char s_szLast[768];
    D2UnitStrc* pPlayer = Player();
    const Point tAt = PlaceOf(pPlayer);
    const int nMode = UnitGetMode(pPlayer);
    char szText[768] = "";
    AppendF(szText, sizeof(szText), "at %d,%d face %d mode %s left %d right %d", tAt.nX, tAt.nY, FacingAngle(), ModeName(nMode),
            SkillIdOf(D2Common::Units::GetLeftSkill(pPlayer)), SkillIdOf(D2Common::Units::GetRightSkill(pPlayer)));

    const bool bMoving = IsMoving(pPlayer);
    if (!IsStanding(pPlayer) && pPlayer->pPath.pDynamicPath) {
        const D2DynamicPathStrc* pPath = pPlayer->pPath.pDynamicPath;
        const Point tGoal = {pPath->tTargetCoord.nX, pPath->tTargetCoord.nY};
        if (!bMoving) {
            AppendF(szText, sizeof(szText), " use %d", SkillIdOf(D2Common::Units::GetCurrentSkill(pPlayer)));
        }
        char szWhere[48];
        if (pPath->pTargetUnit) {
            const UnitRef tRef = {pPath->eTargetType, pPath->nTargetGUID};
            D2UnitStrc* pTarget = nullptr;
            EachNear([&](D2UnitStrc* pUnit) {
                if ((int)UnitGetType(pUnit) == tRef.nType && (int)UnitGetId(pUnit) == tRef.nGUID) {
                    pTarget = pUnit;
                }
            });
            if (pTarget) {
                Where(szWhere, sizeof(szWhere), tAt, PlaceOf(pTarget));
                AppendF(szText, sizeof(szText), " target unit %d:%d, %s", tRef.nType, tRef.nGUID, szWhere);
            } else {
                AppendF(szText, sizeof(szText), " target unit %d:%d gone", tRef.nType, tRef.nGUID);
            }
        } else if (tGoal.nX || tGoal.nY) {
            Where(szWhere, sizeof(szWhere), tAt, tGoal);
            AppendF(szText, sizeof(szText), " %s %d,%d, %s", bMoving ? "heading to" : "target point", tGoal.nX, tGoal.nY, szWhere);
        }
    }

    AppendF(szText, sizeof(szText), " mana %d life %d", D2Common::Stats::StatsEx::GetUnitStat(pPlayer, UNITSTAT_mana, 0) >> 8, LifeOf(pPlayer) >> 8);

    const D2SkillStrc* pRight = D2Common::Units::GetRightSkill(pPlayer);
    const int nAura = pRight && pRight->pRecord ? pRight->pRecord->aurastate : -1;
    if (nAura > 0 && D2Common::DATATBLS::ItemStats::StatsGetState(pPlayer, (eD2States)nAura)) {
        AppendF(szText, sizeof(szText), " aura %d", nAura);
    } else {
        AppendF(szText, sizeof(szText), " aura -");
    }

    AppendF(szText, sizeof(szText), " states");
    bool bAny = false;
    for (int i = 1; i < D2Common::ITEMS::Items::sgptDataTable->nTxtStatesSize; i++) {
        if (D2Common::DATATBLS::ItemStats::StatsGetState(pPlayer, (eD2States)i)) {
            AppendF(szText, sizeof(szText), "%c%d", bAny ? ',' : ' ', i);
            bAny = true;
        }
    }
    AppendF(szText, sizeof(szText), "%s friends %d", bAny ? "" : " -", CountSide(kSideFriend));

    if (strcmp(szText, s_szLast)) {
        snprintf(s_szLast, sizeof(s_szLast), "%s", szText);
        Trace("%s", szText);
    }
    if (g_tLastPacket.nRepeats && GAME::Game::GetEntryIndex() - g_tLastPacket.nTick > 12) {
        FlushRepeats();
    }
    TraceLives();
}

// trace: turns the trace on; who is near is listed when the steps end.
Result StepTrace(Run&) {
    g_bTrace = true;
    HookPackets();
    return kPassed;
}

// ---- owns: everything that could be lost, from the server, one line whenever it changes ----

bool g_bOwns;
std::string g_sOwns;
int g_nPtrX = -1, g_nPtrY = -1;

void Add(std::string& s, const char* szFormat, ...) {
    char szText[96];
    va_list tArgs;
    va_start(tArgs, szFormat);
    vsnprintf(szText, sizeof(szText), szFormat, tArgs);
    va_end(tArgs);
    s += szText;
}

// id:code:where, then :q= quantity, :d= durability, :unid, :s= items in its sockets.
std::string ItemText(D2UnitStrc* pItem, const char* szCarrier) {
    char szCode[8];
    CodeOf(pItem, szCode);
    std::string s;
    Add(s, "%d:%s:", (int)UnitGetId(pItem), szCode);
    const int nMode = UnitGetMode(pItem);
    const int nX = D2Common::Units::GetXPosFromDynamicPathUnit(pItem);
    const int nY = D2Common::Units::GetYPosFromDynamicPathUnit(pItem);
    if (*szCarrier) {
        Add(s, "%s@%d", szCarrier, (int)D2Common::ITEMS::Items::GetBodyLocation(pItem));
    } else if (nMode == eD2ItemAnimMode_ns::Container) {
        const int nPage = D2Common::ITEMS::Items::GetContainingInventoryPage(pItem);
        const char* szPage = "page";
        for (const auto& t : kPages) {
            szPage = t.ePage == nPage ? t.szName : szPage;
        }
        Add(s, "%s@%d,%d", szPage, nX, nY);
    } else if (nMode == eD2ItemAnimMode_ns::Equipment) {
        Add(s, "body@%d", (int)D2Common::ITEMS::Items::GetBodyLocation(pItem));
    } else if (nMode == eD2ItemAnimMode_ns::Belt) {
        Add(s, "belt@%d", nX);
    } else if (nMode == eD2ItemAnimMode_ns::Cursor) {
        s += "cursor";
    } else if (nMode == eD2ItemAnimMode_ns::Ground || nMode == eD2ItemAnimMode_ns::Dropped) {
        s += "ground";
    } else {
        Add(s, "mode%d", nMode);
    }
    if (StatOf(pItem, UNITSTAT_quantity) > 0) {
        Add(s, ":q=%d", StatOf(pItem, UNITSTAT_quantity));
    }
    if (StatOf(pItem, UNITSTAT_gold) > 0) {
        Add(s, ":q=%d", StatOf(pItem, UNITSTAT_gold));
    }
    if (StatOf(pItem, UNITSTAT_durability) > 0) {
        Add(s, ":d=%d", StatOf(pItem, UNITSTAT_durability));
    }
    if (!D2Common::ITEMS::Items::CheckItemFlag(pItem, ITEMFLAG_IDENTIFIED, 0, (char*)"PadTestCall.cpp")) {
        s += ":unid";
    }
    if (pItem->pInventory) {
        int nIn = 0;
        for (D2UnitStrc* pIn = D2Common::INVENTORY::Inventory::GetFirstItem(pItem->pInventory); pIn;
             pIn = D2Common::INVENTORY::Inventory::GetNextItem(pIn)) {
            nIn++;
        }
        if (nIn) {
            Add(s, ":s=%d", nIn);
        }
    }
    return s;
}

// The items one unit carries, by id.
void ListCarried(D2UnitStrc* pUnit, const char* szCarrier, std::vector<std::pair<int, std::string>>* pList) {
    if (!pUnit || !pUnit->pInventory) {
        return;
    }
    D2UnitStrc* pHeld = D2Common::INVENTORY::Inventory::INVENTORYGetHandItem(pUnit->pInventory);
    for (D2UnitStrc* pItem = D2Common::INVENTORY::Inventory::GetFirstItem(pUnit->pInventory); pItem;
         pItem = D2Common::INVENTORY::Inventory::GetNextItem(pItem)) {
        if (pItem != pHeld) {
            pList->push_back({(int)UnitGetId(pItem), ItemText(pItem, szCarrier)});
        }
    }
    if (pHeld) {
        pList->push_back({(int)UnitGetId(pHeld), ItemText(pHeld, "")});
    }
}

void AppendSorted(std::string& s, const char* szName, std::vector<std::pair<int, std::string>>& tList) {
    std::sort(tList.begin(), tList.end());
    Add(s, " %s[%d:", szName, (int)tList.size());
    for (const auto& t : tList) {
        s += " " + t.second;
    }
    s += "]";
}

std::string Panels() {
    static const struct {
        eD2UIvars eFlag;
        const char* szName;
    } kFlags[] = {{UI_INVENTORY, "inv"},      {UI_STATSCREEN, "char"},  {UI_SKILLSELECT, "skilllist"}, {UI_SKILLTREE, "tree"},
                  {UI_CHATBOX, "chat"},       {UI_NPCMENU, "npcmenu"},  {UI_ESCMENU, "esc"},           {UI_NPCSHOP, "shop"},
                  {UI_ANVIL, "anvil"},        {UI_QUESTSCROLL, "scroll"}, {UI_QUESTSCREEN, "quests"},  {UI_HIREABLES, "hire"},
                  {UI_WAYPOINT, "waypoint"},  {UI_PARTYSCREEN, "party"}, {UI_STASH, "stash"},          {UI_CUBE, "cube"},
                  {UI_HELPSCREEN, "help"},    {UI_MERCINV, "merc"},     {UI_HOLDALT, "labels"}};
    std::string s;
    for (const auto& t : kFlags) {
        if (UI::ui::GetUIFlag(t.eFlag)) {
            Add(s, "%s%s", s.empty() ? "" : ",", t.szName);
        }
    }
    if (UI::npcmenu::IsAnyNpcDialogOpen()) {
        Add(s, "%snpcdialog", s.empty() ? "" : ",");
    }
    if (UI::Text::IsScrollingTextActive()) {
        Add(s, "%sspeech", s.empty() ? "" : ",");
    }
    if (UI::npcmenu::gNpcMenuState.pMercListDialog) {  // the list of mercenaries for hire sets no flag
        Add(s, "%smerclist", s.empty() ? "" : ",");
    }
    if (UI::npcmenu::gNpcMenuState.eNpcUiState != NPCUI_NONE) {
        Add(s, "%snpcui=%d", s.empty() ? "" : ",", (int)UI::npcmenu::gNpcMenuState.eNpcUiState);
    }
    if (UI::Dialog::GetDialogCounter() != 0) {
        Add(s, "%sdialog", s.empty() ? "" : ",");
        if (UI::ui::gpDialogDefaultActionCallback) {
            Add(s, ",goldbox=%d", UI::ui::gnGoldDialogTransactionType);
        }
    }
    return s.empty() ? "-" : s;
}

void OwnsTick() {
    std::string s;
    {
        ServerPlayer tServer;
        D2UnitStrc* pUnit = tServer.pUnit;
        if (!tServer.pGame || !pUnit) {
            return;
        }
        Add(s, "gold=%d stashgold=%d statpts=%d skillpts=%d", StatOf(pUnit, UNITSTAT_gold), StatOf(pUnit, UNITSTAT_goldbank),
            StatOf(pUnit, UNITSTAT_statpts), StatOf(pUnit, UNITSTAT_newskills));
        // Without what items add, so that only a spent point changes these.
        for (const auto& t : {std::pair<const char*, eD2UnitStat>{"str", UNITSTAT_strength}, {"dex", UNITSTAT_dexterity},
                              {"vit", UNITSTAT_vitality}, {"ene", UNITSTAT_energy}}) {
            Add(s, " %s=%d", t.first, StatOf(pUnit, t.second) - D2Common::Stats::StatsEx::GetStatBonusFromLists(pUnit, t.second, 0));
        }
        s += " skills=";
        std::vector<std::pair<int, int>> tSkills;
        for (D2SkillStrc* pSkill = pUnit->pSkillsList ? pUnit->pSkillsList->pFirstSkill : nullptr; pSkill; pSkill = pSkill->pNext) {
            if (pSkill->nOwnerGUID == -1 && pSkill->nLevel > 0) {
                tSkills.push_back({SkillIdOf(pSkill), pSkill->nLevel});
            }
        }
        std::sort(tSkills.begin(), tSkills.end());
        for (const auto& t : tSkills) {
            Add(s, "%d:%d,", t.first, t.second);
        }
        D2UnitStrc* pMerc = D2Game::PLAYER::PlayerPets::GetUnitPetByTypeId(tServer.pGame, pUnit, PETTYPE_hireable, 1);
        Add(s, " mercid=%d", pMerc ? (int)UnitGetId(pMerc) : 0);

        std::vector<std::pair<int, std::string>> tItems;
        ListCarried(pUnit, "", &tItems);
        ListCarried(pMerc, "merc", &tItems);
        AppendSorted(s, "items", tItems);

        std::vector<std::pair<int, std::string>> tGround;
        D2RoomStrc* pRoom = D2Common::Units::UnitGetRoom(pUnit);
        if (pRoom) {
            D2RoomStrc** ppRooms;
            int nRooms;
            D2Common::DUNGEON::Dungeon::DrlgRoomGetAdjacentRoomsList(pRoom, &ppRooms, &nRooms);
            for (int i = 0; i < nRooms; i++) {
                for (D2UnitStrc* pNear = ppRooms[i]->pUnitList; pNear; pNear = pNear->pRoomNext) {
                    if (UnitGetType(pNear) == UNIT_ITEM) {
                        tGround.push_back({(int)UnitGetId(pNear), ItemText(pNear, "")});
                    }
                }
            }
        }
        AppendSorted(s, "ground", tGround);

        std::vector<std::pair<int, std::string>> tCorpse;
        for (D2CorpseStrc* pBody = D2Common::INVENTORY::Inventory::GetCorpse(pUnit->pInventory); pBody;
             pBody = D2Common::INVENTORY::Inventory::GetNextCorpse(pBody)) {
            ListCarried(D2Game::UNIT::SUnit::FindUnitFromTable(tServer.pGame, UNIT_PLAYER, D2Common::INVENTORY::Inventory::RoomCorpseGetGUID(pBody)), "",
                        &tCorpse);
        }
        if (!tCorpse.empty()) {
            AppendSorted(s, "corpse", tCorpse);
        }
    }
    D2UnitStrc* pHeld = D2Common::INVENTORY::Inventory::INVENTORYGetHandItem(Player()->pInventory);
    Add(s, " hand=%d", pHeld ? (int)UnitGetId(pHeld) : 0);
    s += " panel=" + Panels();

    if (s != g_sOwns) {
        g_sOwns = s;
        fprintf(stderr, "PadTrace t=%d owns %s\n", GAME::Game::GetEntryIndex(), s.c_str());
    }
    if (Cursor::GetMouseX() != g_nPtrX || Cursor::GetMouseY() != g_nPtrY) {
        g_nPtrX = Cursor::GetMouseX();
        g_nPtrY = Cursor::GetMouseY();
        fprintf(stderr, "PadTrace t=%d ptr %d,%d\n", GAME::Game::GetEntryIndex(), g_nPtrX, g_nPtrY);
    }
}

// owns: turns that line on; it goes on through a save, a leave and the next game.
Result StepOwns(Run&) {
    g_bOwns = true;
    return kPassed;
}

// escmenu: one press opens the Esc menu while the label button is held and the labels are shown. All in one tick: the open menu stops the game.
Result StepEscMenu(Run&) {
    const uint32_t nTick = GAME::Game::GetEntryIndex();
    Pad::Intent tHeld = {};
    tHeld.eContext = Pad::kContextGame;
    tHeld.nDown = tHeld.nPressed = Pad::CommandBit(Pad::kCmdItemLabels);
    StepLabels(tHeld, true);
    StepActions(tHeld, nTick, false);
    const bool bLabels = AreLabelsShown();

    tHeld.nPressed = Pad::CommandBit(Pad::kCmdEscape);
    tHeld.nDown |= tHeld.nPressed;
    StepLabels(tHeld, true);
    StepActions(tHeld, nTick, false);
    const bool bOpen = UI::ui::GetUIFlag(UI_ESCMENU) != 0;
    if (bOpen) {
        UI::EscMenu::RestoreUIState(1);
    }

    Pad::Intent tReleased = {};
    tReleased.eContext = Pad::kContextGame;
    tReleased.nReleased = tHeld.nDown;
    StepLabels(tReleased, true);
    StepActions(tReleased, nTick, false);
    Log("labels %s before the press, menu %s after it", bLabels ? "shown" : "hidden", bOpen ? "open" : "closed");
    if (!bLabels) {
        return kNotHere;  // with the toggle setting the labels come on the release
    }
    return bOpen ? kPassed : kFailed;
}

struct StepEntry {
    const char* szVerb;
    Result (*pfnStep)(Run&);
};

constexpr StepEntry kSteps[] = {
    {"gold", StepGold}, {"points", StepPoints}, {"life", StepLife},     {"give", StepGive},     {"fill", StepGive},
    {"cursor", StepCursor}, {"waypoints", StepWaypoints}, {"near", StepNear}, {"later", StepLater}, {"when", StepWhen}, {"owns", StepOwns},
    {"quest", StepQuest}, {"savelimits", StepSaveLimits},
    {"walk", StepWalk}, {"run", StepRun},       {"replace", StepReplace}, {"wall", StepWall},     {"goto", StepGoto},
    {"left", StepLeft}, {"right", StepRight},   {"swing", StepSwing},     {"drop", StepDrop},     {"pickup", StepPickup},
    {"npc", StepNpc},   {"object", StepObject}, {"cancel", StepCancel},   {"press", StepPress},   {"wait", StepWait},
    {"moor", StepMoor}, {"harrogath", StepHarrogath}, {"spawn", StepSpawn},   {"aim", StepAim},         {"target", StepTarget}, {"hold", StepHold},
    {"hit", StepHit},   {"within", StepWithin}, {"finditem", StepFindItem}, {"findnpc", StepFindNpc},
    {"hero", StepHero}, {"skill", StepSkill},   {"kinds", StepKinds}, {"hotkey", StepHotkey},   {"equip", StepEquip},   {"unequip", StepUnequip},
    {"dummy", StepDummy}, {"corpse", StepCorpse}, {"thing", StepThing}, {"merc", StepMerc},     {"cast", StepCast},     {"clear", StepClear},
    {"trace", StepTrace}, {"escmenu", StepEscMenu}, {"asksave", StepAskSave}, {"background", StepEnterBackground}, {"item", StepItem},   {"boss", StepDummy},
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
    for (int i = 0; i < (int)(sizeof(g_tRun.nArg) / sizeof(g_tRun.nArg[0])); i++) {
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
    static int s_nGame = 1;
    if (!Player() && !s_bTriedWithoutPlayer) {
        s_bTriedWithoutPlayer = true;
        const PadPressResult eUp = PadSkill(TRUE, PAD_UP, nullptr, 0, 0, FALSE, FALSE);
        const PadPressResult eInteractUp = PadInteract(PAD_UP, nullptr, FALSE);
        const PadPressResult eDown = PadSkill(TRUE, PAD_DOWN, nullptr, 1, 1, FALSE, FALSE);
        const PadPressResult eInteract = PadInteract(PAD_DOWN, nullptr, FALSE);
        fprintf(stderr, "PadTest: without a player: UP %s and %s, DOWN %s, PadInteract DOWN %s, PadMove %s\n", PressName(eUp),
                PressName(eInteractUp), PressName(eDown), PressName(eInteract), MoveName(PadMove(1, 1, FALSE)));
    }
    if (Player()) {
        RunWhen();
        if (g_bWatchStill) {
            WatchStill();
        }
    }
    if (!GAME::Game::ServerLoadingComplete || !Player() || GAME::Game::GetEntryIndex() == s_nLastTick) {
        return;
    }
    if (GAME::Game::GetEntryIndex() < s_nLastTick) {  // another game, after a leave
        s_nGame++;
        g_sOwns.clear();
        g_nPtrX = -1;
        fprintf(stderr, "PadTrace t=%d game %d\n", GAME::Game::GetEntryIndex(), s_nGame);
    }
    s_nLastTick = GAME::Game::GetEntryIndex();
    if (!s_bStarted) {
        // The script needs a moment to park the cursor.
        if (s_nLastTick < 75) {
            return;
        }
        s_bStarted = true;
        fprintf(stderr, "PadTest: player class %d\n", (int)UnitGetClass(Player()));
        g_tRun.szNext = s_szTest;
        s_pStep = StartStep();
    }

    KeepScene();
    ReadLives();
    if (s_pStep) {
        const Result eResult = s_pStep->pfnStep(g_tRun);
        g_tRun.nTicks++;
        if (eResult != kRunning) {
            Log(eResult == kPassed ? "PASS" : eResult == kFailed ? "FAIL" : "not possible here");
            g_tRun.nFailed += eResult == kFailed;
            g_tRun.nNotHere += eResult == kNotHere;
            s_pStep = StartStep();
            if (!s_pStep && g_bTrace) {
                TraceScene();
            }
        }
    }
    if (!s_pStep && s_nGame == 1) {
        RunLater();
    }
    if (g_bTrace) {
        TraceTick();
    }
    if (g_bOwns) {
        OwnsTick();
    }
}

}  // namespace D2Client::Input

#endif  // !defined(_WIN32) && D2_BACKEND_POSIX
