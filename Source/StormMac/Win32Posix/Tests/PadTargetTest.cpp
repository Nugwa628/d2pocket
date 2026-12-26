// Tests of D2Client/Input/TargetScore.cpp and GroundPick.h.
#include "Source/D2Client/Input/GroundPick.h"
#include "Source/D2Client/Input/TargetScore.h"
#include "Source/StormMac/Win32Posix/Tests/PadTest.h"

#include <initializer_list>
#include <math.h>

using namespace D2Client::Input;
namespace Pad = Win32Posix::Pad;

namespace {

constexpr Direction2 kNoStick = {0.0f, 0.0f};
constexpr Direction2 kPlusX = {1.0f, 0.0f};
constexpr Direction2 kPlusY = {0.0f, 1.0f};

Candidate At(float fX, float fY, bool bBlocked = false) {
    return {fX, fY, bBlocked, kInteractNpc};
}

Candidate Thing(float fX, float fY, InteractClass eClass, bool bBlocked = false) {
    return {fX, fY, bBlocked, eClass};
}

ScoreInput Input(Direction2 tFacing, Direction2 tAim = kNoStick, int nCurrent = -1, float fRange = kRangedTiles) {
    return {tFacing, tAim, nCurrent, fRange, kTieTiles, kConeDegrees, false};
}

template <int N>
int Enemy(const Candidate (&aCandidates)[N], const ScoreInput& tInput) {
    return PickTarget(aCandidates, N, tInput);
}

template <int N>
int Interactable(const Candidate (&aCandidates)[N], Direction2 tFacing, bool bItemsFirst = false) {
    ScoreInput tInput = Input(tFacing, kNoStick, -1, kInteractTiles);
    tInput.bItemsFirst = bItemsFirst;
    return PickInteractable(aCandidates, N, tInput);
}

bool IsNear(Direction2 tDir, float fX, float fY) {
    return fabsf(tDir.fX - fX) < 0.001f && fabsf(tDir.fY - fY) < 0.001f;
}

// The world direction a stick gives, by its angle on the screen: 0 is right, 90 down.
Direction2 OnScreen(int nDegrees) {
    const float fAngle = nDegrees * 3.14159265f / 180.0f;
    return ScreenToWorld(cosf(fAngle), sinf(fAngle));
}

void TestDirections() {
    const float fHalf = sqrtf(0.5f), fNear = 1.0f / sqrtf(10.0f), fFar = 3.0f / sqrtf(10.0f);
    PAD_CHECK(IsNear(ScreenToWorld(0, 1), fHalf, fHalf));     // down
    PAD_CHECK(IsNear(ScreenToWorld(0, -1), -fHalf, -fHalf));  // up
    PAD_CHECK(IsNear(ScreenToWorld(1, 0), fHalf, -fHalf));    // right
    PAD_CHECK(IsNear(ScreenToWorld(-1, 0), -fHalf, fHalf));   // left
    PAD_CHECK(IsNear(ScreenToWorld(1, 1), fFar, fNear));      // down right
    PAD_CHECK(IsNear(ScreenToWorld(-1, 1), fNear, fFar));     // down left
    PAD_CHECK(IsNear(ScreenToWorld(1, -1), -fNear, -fFar));   // up right
    PAD_CHECK(IsNear(ScreenToWorld(-1, -1), -fFar, -fNear));  // up left
    PAD_CHECK(IsNear(ScreenToWorld(0.2f, 0), fHalf, -fHalf));  // the tilt does not matter
    PAD_CHECK(IsNear(ScreenToWorld(0, 0), 0, 0));

    // Clockwise on the screen: right, down, left, up.
    PAD_CHECK(IsNear(TurnDirection(ScreenToWorld(1, 0), 90), fHalf, fHalf));
    PAD_CHECK(IsNear(TurnDirection(ScreenToWorld(0, 1), 90), -fHalf, fHalf));
    PAD_CHECK(IsNear(TurnDirection(ScreenToWorld(1, 0), -90), -fHalf, -fHalf));
    PAD_CHECK(IsNear(TurnDirection(kPlusX, 30), sqrtf(0.75f), 0.5f));
}

void TestNearestEnemy() {
    const Candidate aBehindAndAhead[] = {At(6, 0), At(-3, 0)};
    PAD_CHECK(Enemy(aBehindAndAhead, Input(kPlusX)) == 1);
    PAD_CHECK(Enemy(aBehindAndAhead, Input({-1, 0})) == 1);

    const Candidate aTie[] = {At(-3, 0), At(4.5f, 0)};
    PAD_CHECK(Enemy(aTie, Input(kPlusX)) == 1);
    PAD_CHECK(Enemy(aTie, Input({-1, 0})) == 0);
    PAD_CHECK(Enemy(aTie, Input(kNoStick)) == 0);

    const Candidate aTieEdge[] = {At(-3, 0), At(5, 0)};
    PAD_CHECK(Enemy(aTieEdge, Input(kPlusX)) == 1);
    const Candidate aPastTie[] = {At(-3, 0), At(5.1f, 0)};
    PAD_CHECK(Enemy(aPastTie, Input(kPlusX)) == 0);

    // A chain of near-ties must not carry the choice away from the nearest.
    const Candidate aChain[] = {At(-3, 0), At(0, 4.5f), At(6, 0)};
    PAD_CHECK(Enemy(aChain, Input(kPlusX)) == 1);

    const Candidate aRange[] = {At(11, 0)};
    PAD_CHECK(Enemy(aRange, Input(kPlusX, kNoStick, -1, kRangedTiles)) == 0);
    PAD_CHECK(Enemy(aRange, Input(kPlusX, kNoStick, -1, kMeleeTiles)) == -1);
    PAD_CHECK(PickTarget(nullptr, 0, Input(kPlusX)) == -1);

    const Candidate aOnTop[] = {At(0, 0), At(1, 1)};
    PAD_CHECK(Enemy(aOnTop, Input(kPlusX)) == 0);
}

void TestBlockedEnemy() {
    const Candidate aBlockedNear[] = {At(2, 0, true), At(-15, 0)};
    PAD_CHECK(Enemy(aBlockedNear, Input(kPlusX)) == 1);
    const Candidate aAlone[] = {At(2, 0, true)};
    PAD_CHECK(Enemy(aAlone, Input(kPlusX)) == 0);
    const Candidate aClearTooFar[] = {At(2, 0, true), At(-15, 0)};
    PAD_CHECK(Enemy(aClearTooFar, Input(kPlusX, kNoStick, -1, kMeleeTiles)) == 0);
}

void TestRightStick() {
    // Behind at 3, faced at 4: the stick wants the one at 12 to the side.
    const Candidate aAround[] = {At(-3, 0), At(4, 0), At(0, 12)};
    PAD_CHECK(Enemy(aAround, Input(kPlusX, kPlusY)) == 2);
    PAD_CHECK(Enemy(aAround, Input(kPlusX)) == 1);
    PAD_CHECK(Enemy(aAround, Input(kPlusX, {0, -1})) == -1);

    // The cone is as wide on the screen whichever way the stick points.
    for (int nStick = 0; nStick < 360; nStick += 45) {
        const ScoreInput tInput = Input(kPlusY, OnScreen(nStick));
        for (const int nSide : {-1, 1}) {
            const Direction2 tInside = OnScreen(nStick + nSide * 19), tOutside = OnScreen(nStick + nSide * 21);
            const Candidate aInside[] = {At(10 * tInside.fX, 10 * tInside.fY)};
            const Candidate aOutside[] = {At(10 * tOutside.fX, 10 * tOutside.fY)};
            PAD_CHECK(Enemy(aInside, tInput) == 0);
            PAD_CHECK(Enemy(aOutside, tInput) == -1);
        }
    }

    // In the cone it is the nearest, not the best centred, whatever the character faces.
    const Direction2 tMiddle = OnScreen(0), tEdge = OnScreen(15);
    const Candidate aCone[] = {At(6 * tMiddle.fX, 6 * tMiddle.fY), At(5 * tEdge.fX, 5 * tEdge.fY)};
    PAD_CHECK(Enemy(aCone, Input(tMiddle, tMiddle)) == 1);
    const Candidate aConeBlocked[] = {At(5, 0, true), At(9, 0)};
    PAD_CHECK(Enemy(aConeBlocked, Input(kPlusX, kPlusX)) == 1);
}

void TestHeldEnemy() {
    const Candidate aNewcomer[] = {At(8, 0), At(2, 0)};
    PAD_CHECK(Enemy(aNewcomer, Input(kPlusX, kNoStick, 0)) == 0);
    PAD_CHECK(Enemy(aNewcomer, Input(kPlusX)) == 1);
    const Candidate aWentBehindWall[] = {At(8, 0, true), At(2, 0)};
    PAD_CHECK(Enemy(aWentBehindWall, Input(kPlusX, kNoStick, 0)) == 0);
    const Candidate aLeftRange[] = {At(25, 0), At(9, 0)};
    PAD_CHECK(Enemy(aLeftRange, Input(kPlusX, kNoStick, 0)) == 1);
    const Candidate aAlone[] = {At(25, 0)};
    PAD_CHECK(Enemy(aAlone, Input(kPlusX, kNoStick, 0)) == -1);

    const Candidate aAround[] = {At(8, 0), At(0, 8)};
    PAD_CHECK(Enemy(aAround, Input(kPlusX, kPlusX, 0)) == 0);
    PAD_CHECK(Enemy(aAround, Input(kPlusX, kPlusY, 0)) == 1);
    PAD_CHECK(Enemy(aNewcomer, Input(kPlusX, kNoStick, 2)) == 1);  // an index past the list is no target
}

// Telekinesis takes enemies, objects and items, in that order; one held so far stays, whatever comes near.
void TestHeldOther() {
    const auto Ranked = [](Candidate tCandidate, TargetRank eRank) {
        tCandidate.eRank = eRank;
        return tCandidate;
    };
    const Candidate aAround[] = {Ranked(At(8, 0), kRankObject), Ranked(At(0, 6), kRankOther), Ranked(At(9, 9), kRankEnemy)};
    PAD_CHECK(Enemy(aAround, Input(kPlusX)) == 2);
    PAD_CHECK(Enemy(aAround, Input(kPlusX, kNoStick, 0)) == 0);
    PAD_CHECK(Enemy(aAround, Input(kPlusX, kNoStick, 1)) == 1);
    PAD_CHECK(Enemy(aAround, Input(kPlusX, OnScreen(90), 0)) == 2);          // the right stick points at the enemy
    PAD_CHECK(Enemy(aAround, Input(kPlusX, kNoStick, 0, 7)) == 1);           // the object has left the range
    PAD_CHECK(PickTarget(aAround, 2, Input(kPlusY)) == 0);                   // an object goes before a nearer item
    const Candidate aWall[] = {Ranked(At(3, 0), kRankOther), Ranked(At(9, 0, true), kRankEnemy)};
    PAD_CHECK(Enemy(aWall, Input(kPlusX)) == 1);
    PAD_CHECK(Enemy(aWall, Input(kPlusX, kNoStick, 0)) == 0);
}

void TestInteractables() {
    const Candidate aNearest[] = {Thing(6, 0, kInteractNpc), Thing(-3, 0, kInteractItem)};
    PAD_CHECK(Interactable(aNearest, kPlusX) == 1);
    const Candidate aFaced[] = {Thing(-3, 0, kInteractObject), Thing(4, 0, kInteractObject)};
    PAD_CHECK(Interactable(aFaced, kPlusX) == 1);
    PAD_CHECK(Interactable(aFaced, {-1, 0}) == 0);
    const Candidate aFar[] = {Thing(8.5f, 0, kInteractNpc)};
    PAD_CHECK(Interactable(aFar, kPlusX) == -1);

    // The one faced wins a near-tie, whatever its class.
    const Candidate aTown[] = {Thing(3, 0, kInteractNpc), Thing(0, 3, kInteractObject)};
    PAD_CHECK(Interactable(aTown, kPlusX) == 0);
    PAD_CHECK(Interactable(aTown, {0, 1}) == 1);
    const Candidate aCloserNpc[] = {Thing(1.5f, 0, kInteractNpc), Thing(0, 3, kInteractObject)};
    PAD_CHECK(Interactable(aCloserNpc, {0, 1}) == 1);

    // Faced alike, the class decides: NPC, object, exit, item. The same when none of them is in front.
    const Candidate aClasses[] = {Thing(3, 0, kInteractItem), Thing(3, 0.2f, kInteractExit), Thing(4, 0, kInteractObject), Thing(4, 0.2f, kInteractNpc)};
    for (const Direction2 tFacing : {kPlusX, Direction2{-1, 0}}) {
        PAD_CHECK(PickInteractable(aClasses, 4, Input(tFacing, kNoStick, -1, kInteractTiles)) == 3);
        PAD_CHECK(PickInteractable(aClasses, 3, Input(tFacing, kNoStick, -1, kInteractTiles)) == 2);
        PAD_CHECK(PickInteractable(aClasses, 2, Input(tFacing, kNoStick, -1, kInteractTiles)) == 1);
        PAD_CHECK(PickInteractable(aClasses, 1, Input(tFacing, kNoStick, -1, kInteractTiles)) == 0);
    }
    // An NPC faced alike but past the near-tie does not count.
    const Candidate aPast[] = {Thing(2, 0, kInteractObject), Thing(4.5f, 0, kInteractNpc), Thing(0, 1, kInteractItem)};
    PAD_CHECK(Interactable(aPast, kPlusX) == 0);

    const Candidate aLoot[] = {Thing(1, 0, kInteractNpc), Thing(-6, 0, kInteractItem), Thing(7, 0, kInteractItem)};
    PAD_CHECK(Interactable(aLoot, kPlusX) == 0);
    PAD_CHECK(Interactable(aLoot, kPlusX, true) == 2);
    const Candidate aNoLoot[] = {Thing(1, 0, kInteractNpc)};
    PAD_CHECK(Interactable(aNoLoot, kPlusX, true) == 0);

    const Candidate aBlocked[] = {Thing(1, 0, kInteractObject, true), Thing(-6, 0, kInteractObject)};
    PAD_CHECK(Interactable(aBlocked, kPlusX) == 1);
}

// Checks a skill's row, targets and range together.
bool IsSkill(const SkillFlags& tFlags, SkillKind eKind, uint32_t nTargets, int nRangeTiles) {
    return ClassifySkill(tFlags) == eKind && SkillTargets(tFlags) == nTargets && SkillRangeTiles(tFlags) == nRangeTiles;
}

// The flags are those of the skill named, as the game's own table has them.
void TestSkillKinds() {
    PAD_CHECK(IsSkill({.nRange = 2, .bPassive = true, .bLeftSkill = true}, kSkillNone, 0, 0));  // Critical Strike
    PAD_CHECK(IsSkill({.bAura = true, .bInTown = true}, kSkillAura, 0, 0));                     // Might

    PAD_CHECK(IsSkill({.nRange = 1, .bLeftSkill = true, .bSearchEnemyXY = true, .bTargetableOnly = true, .bClientEffect = true}, kSkillMelee, kTargetEnemy, kMeleeTiles));  // Zeal
    SkillFlags tAttack = {.nRange = 3, .bLeftSkill = true, .bSearchEnemyXY = true, .bTargetableOnly = true, .bClientEffect = true};
    PAD_CHECK(IsSkill(tAttack, kSkillMelee, kTargetEnemy, kMeleeTiles));
    tAttack.bWeaponIsRanged = true;
    PAD_CHECK(IsSkill(tAttack, kSkillRanged, kTargetEnemy, kRangedTiles));

    PAD_CHECK(IsSkill({.nRange = 1, .bSearchEnemyXY = true, .bTargetableOnly = true, .bTargetItem = true}, kSkillMelee, kTargetEnemy, kMeleeTiles));  // Kick

    PAD_CHECK(IsSkill({.nRange = 2, .bLeftSkill = true}, kSkillRanged, kTargetEnemy, kRangedTiles));                                              // Magic Arrow
    PAD_CHECK(IsSkill({.bLeftSkill = true}, kSkillRanged, kTargetEnemy, kRangedTiles));                                                           // Fire Bolt
    PAD_CHECK(IsSkill({.bLeftSkill = true, .bNeedsSight = true, .bClientEffect = true}, kSkillRanged, kTargetEnemy, kRangedTiles));               // Tornado
    PAD_CHECK(IsSkill({.bLeftSkill = true, .bTargetPet = true, .bTargetAlly = true}, kSkillRanged, kTargetEnemy | kTargetPet | kTargetAlly, kRangedTiles));  // Holy Bolt
    PAD_CHECK(IsSkill({.bSearchEnemyNear = true}, kSkillRanged, kTargetEnemy, kRangedTiles));                                                     // Taunt
    PAD_CHECK(IsSkill({.bSearchEnemyNear = true, .bNeedsSight = true, .bSummons = true}, kSkillRanged, kTargetEnemy, kRangedTiles));               // Bone Prison
    PAD_CHECK(IsSkill({.bSearchEnemyNear = true, .bNeedsSight = true, .bClientEffect = true, .nSkillId = 86}, kSkillOnTarget, kTargetEnemy, kRangedTiles));  // Attract
    PAD_CHECK(IsSkill({.nRange = 2, .bSearchEnemyNear = true, .bTargetableOnly = true, .bNeedsSight = true, .bClientEffect = true}, kSkillRanged, kTargetEnemy, kRangedTiles));  // Psychic Hammer
    PAD_CHECK(IsSkill({.nRange = 2, .bLeftSkill = true, .bSearchEnemyNear = true, .bWarp = true}, kSkillRanged, kTargetEnemy, kRangedTiles));     // Dragon Flight
    PAD_CHECK(IsSkill({.bLeftSkill = true, .bSearchEnemyXY = true, .bTargetableOnly = true, .bClientEffect = true, .nSkillId = 107}, kSkillRanged, kTargetEnemy, kMeleeTiles));  // Charge

    PAD_CHECK(IsSkill({.bSearchOpenXY = true, .bNeedsSight = true, .bClientEffect = true}, kSkillGround, kTargetEnemy, kRangedTiles));  // Blizzard
    PAD_CHECK(IsSkill({.bNeedsSight = true, .bClientEffect = true}, kSkillGround, kTargetEnemy, kRangedTiles));                         // Decrepify
    PAD_CHECK(IsSkill({.bNeedsSight = true, .bSummons = true}, kSkillGround, kTargetEnemy, kRangedTiles));                              // Hydra
    PAD_CHECK(IsSkill({.nRange = 2, .bNeedsSight = true, .bSummons = true}, kSkillGround, kTargetEnemy, kRangedTiles));                 // Death Sentry
    PAD_CHECK(IsSkill({.nRange = 2, .bSearchEnemyXY = true, .bClientEffect = true}, kSkillGround, kTargetEnemy, kRangedTiles));          // Mind Blast

    PAD_CHECK(IsSkill({.bWarp = true}, kSkillOpenGround, 0, 0));                                                                             // Teleport
    PAD_CHECK(IsSkill({.bLeftSkill = true, .bTargetableOnly = true, .bClientEffect = true, .nSkillId = 151}, kSkillOpenGround, 0, 0));       // Whirlwind
    PAD_CHECK(IsSkill({.bLeftSkill = true, .bClientEffect = true, .nSkillId = 132}, kSkillOpenGround, 0, 0));                                // Leap

    PAD_CHECK(IsSkill({.bClientEffect = true}, kSkillSelf, 0, 0));  // Nova
    PAD_CHECK(IsSkill({.bInTown = true}, kSkillSelf, 0, 0));        // Frozen Armor
    PAD_CHECK(IsSkill({.bNeedsSight = true}, kSkillSelf, 0, 0));    // Static Field
    PAD_CHECK(IsSkill({.bInTown = true, .bNeedsSight = true, .bSummons = true}, kSkillSelf, 0, 0));  // Valkyrie
    PAD_CHECK(IsSkill({.bInTown = true, .bSummons = true}, kSkillSelf, 0, 0));                      // Shadow Master

    PAD_CHECK(IsSkill({.bSearchEnemyNear = true, .bTargetCorpse = true, .bSummons = true, .bClientEffect = true}, kSkillOnTarget, kTargetCorpse, kRangedTiles));  // Raise Skeleton
    PAD_CHECK(IsSkill({.nRange = 1, .bSearchEnemyNear = true, .bTargetCorpse = true}, kSkillOnTarget, kTargetCorpse, kMeleeTiles));                              // Find Item
    PAD_CHECK(IsSkill({.bTargetPet = true, .bTargetAlly = true, .bInTown = true}, kSkillOnTarget, kTargetPet | kTargetAlly | kTargetSelf, kRangedTiles));        // Enchant
    PAD_CHECK(IsSkill({.nRange = 2, .bTargetableOnly = true, .bTargetPet = true}, kSkillOnTarget, kTargetPet, kRangedTiles));                                    // Unsummon
    // No vanilla skill is like these: a left one or a warp that starts on a pet, a left one that enchants, and a warp that only may go to a friend.
    PAD_CHECK(IsSkill({.nRange = 2, .bLeftSkill = true, .bTargetableOnly = true, .bTargetPet = true, .bStartsOnPet = true, .bClientEffect = true}, kSkillOnTarget, kTargetPet, kRangedTiles));
    PAD_CHECK(IsSkill({.bLeftSkill = true, .bTargetableOnly = true, .bTargetPet = true, .bStartsOnPet = true, .bClientEffect = true}, kSkillOnTarget, kTargetPet, kRangedTiles));
    PAD_CHECK(IsSkill({.bTargetableOnly = true, .bTargetPet = true, .bStartsOnPet = true, .bWarp = true}, kSkillOnTarget, kTargetPet, kRangedTiles));
    PAD_CHECK(IsSkill({.bLeftSkill = true, .bTargetPet = true, .bTargetAlly = true, .bEnchants = true}, kSkillOnTarget, kTargetPet | kTargetAlly | kTargetSelf, kRangedTiles));
    PAD_CHECK(IsSkill({.bLeftSkill = true, .bTargetPet = true, .bTargetAlly = true, .bInTown = true}, kSkillRanged, kTargetEnemy | kTargetPet | kTargetAlly, kRangedTiles));
    PAD_CHECK(IsSkill({.bTargetPet = true, .bTargetAlly = true, .bWarp = true}, kSkillOpenGround, 0, 0));
    PAD_CHECK(IsSkill({.bLeftSkill = true, .bTargetableOnly = true}, kSkillRanged, kTargetEnemy, kMeleeTiles));  // needs a target, but no pet
    PAD_CHECK(IsSkill({.bSearchEnemyNear = true, .bTargetItem = true, .bNeedsSight = true, .bSummons = true}, kSkillOnTarget, kTargetItem, kRangedTiles));       // Iron Golem
    PAD_CHECK(IsSkill({.bTargetItem = true, .bInTown = true}, kSkillOnTarget, kTargetEnemy | kTargetObject | kTargetItem, kRangedTiles));                         // Telekinesis
}

void TestTownSummons() {
    PAD_CHECK(IsTownSummon({.bInTown = true, .bNeedsSight = true, .bSummons = true}));   // Valkyrie
    PAD_CHECK(IsTownSummon({.bInTown = true, .bSummons = true}));                        // Shadow Master
    PAD_CHECK(!IsTownSummon({.bNeedsSight = true, .bSummons = true}));                   // Hydra: aimed at the ground
    PAD_CHECK(!IsTownSummon({.bSearchEnemyNear = true, .bTargetItem = true, .bInTown = true, .bNeedsSight = true, .bSummons = true}));  // Iron Golem
    PAD_CHECK(!IsTownSummon({.bTargetPet = true, .bTargetAlly = true, .bInTown = true}));  // Enchant
    PAD_CHECK(!IsTownSummon({.bInTown = true}));                                         // Frozen Armor
    PAD_CHECK(!IsTownSummon({.bClientEffect = true}));                                   // Battle Orders
}

// A stick that has rested while choosing was allowed, then one frame of this tilt at 1000 ms.
Pad::Direction FirstStep(float fX, float fY) {
    PickStick tStick;
    tStick.Step(0, 0, 0, true);
    return tStick.Step(fX, fY, 1000, true);
}

void TestPickStick() {
    // one tilt is one step, until it is let go
    PickStick tStick;
    PAD_CHECK(tStick.Step(0, 0, 0, true) == Pad::kDirNone);
    PAD_CHECK(tStick.Step(1, 0, 10, true) == Pad::kDirRight);
    PAD_CHECK(tStick.Step(1, 0, 20, true) == Pad::kDirNone);
    PAD_CHECK(tStick.Step(0.4f, 0, 30, true) == Pad::kDirNone);
    PAD_CHECK(tStick.Step(1, 0, 40, true) == Pad::kDirNone);  // not back in the middle in between
    PAD_CHECK(tStick.Step(0.2f, 0, 50, true) == Pad::kDirNone);
    PAD_CHECK(tStick.Step(1, 0, 60, true) == Pad::kDirRight);

    // held, it goes on
    PAD_CHECK(tStick.Step(1, 0, 409, true) == Pad::kDirNone);
    PAD_CHECK(tStick.Step(0, 1, 410, true) == Pad::kDirDown);
    PAD_CHECK(tStick.Step(0, 1, 609, true) == Pad::kDirNone);
    PAD_CHECK(tStick.Step(0.5f, 0, 610, true) == Pad::kDirNone);
    PAD_CHECK(tStick.Step(0, 1, 620, true) == Pad::kDirDown);

    // the stronger axis, and how far
    PAD_CHECK(FirstStep(0.7f, 0.6f) == Pad::kDirRight);
    PAD_CHECK(FirstStep(-0.7f, 0.6f) == Pad::kDirLeft);
    PAD_CHECK(FirstStep(-0.6f, 0.7f) == Pad::kDirDown);
    PAD_CHECK(FirstStep(0.6f, -0.7f) == Pad::kDirUp);
    PAD_CHECK(FirstStep(0.5f, 0) == Pad::kDirNone);
    PAD_CHECK(FirstStep(0.45f, 0.45f) == Pad::kDirRight);  // its length is 0.64

    // the tilt that makes the pad the active device steps: no frame before it saw the stick
    PickStick tFirst;
    PAD_CHECK(tFirst.Step(1, 0, 0, true) == Pad::kDirRight);
}

void TestPickStickForbidden() {
    // tilted before it was allowed, as through the last enemy's death: first back to the middle
    PickStick tStick;
    PAD_CHECK(tStick.Step(0, 0, 0, true) == Pad::kDirNone);
    PAD_CHECK(tStick.Step(1, 0, 10, false) == Pad::kDirNone);
    PAD_CHECK(tStick.Step(1, 0, 20, true) == Pad::kDirNone);
    PAD_CHECK(tStick.Step(1, 0, 5000, true) == Pad::kDirNone);
    PAD_CHECK(tStick.Step(0.3f, 0, 5010, true) == Pad::kDirNone);  // drift is no rest
    PAD_CHECK(tStick.Step(1, 0, 5020, true) == Pad::kDirNone);
    PAD_CHECK(tStick.Step(0, 0, 5030, false) == Pad::kDirNone);  // while it was forbidden, as with the mouse in use
    PAD_CHECK(tStick.Step(1, 0, 5040, true) == Pad::kDirRight);

    // forbidden for one frame of a tilt that steps, as by a skill button
    PAD_CHECK(tStick.Step(1, 0, 5050, false) == Pad::kDirNone);
    PAD_CHECK(tStick.Step(1, 0, 9000, true) == Pad::kDirNone);

    // held while a panel opens and closes: the change itself is no rest, before or after the frames under it
    tStick = {};
    PAD_CHECK(tStick.Step(1, 0, 0, true) == Pad::kDirRight);
    tStick.Interrupt();
    PAD_CHECK(tStick.Step(1, 0, 1000, false) == Pad::kDirNone);
    tStick.Interrupt();
    PAD_CHECK(tStick.Step(1, 0, 2000, true) == Pad::kDirNone);
    PAD_CHECK(tStick.Step(0, 0, 2010, true) == Pad::kDirNone);
    PAD_CHECK(tStick.Step(1, 0, 2020, true) == Pad::kDirRight);

    // two changes with no frame in between that forbids it
    tStick.Interrupt();
    PAD_CHECK(tStick.Step(1, 0, 9000, true) == Pad::kDirNone);

    // at rest at the change: the next tilt steps, as the one that wakes a pad
    PAD_CHECK(tStick.Step(0, 0, 9010, true) == Pad::kDirNone);
    tStick.Interrupt();
    PAD_CHECK(tStick.Step(1, 0, 9020, true) == Pad::kDirRight);
}

void TestPickSettings() {
    Pad::Settings tSettings;
    PAD_CHECK(CanStickPick(tSettings));
    tSettings.aaBindings[Pad::kCmdMap][1] = {Pad::kPadLeftStickRight, Pad::kLayerBase};
    PAD_CHECK(CanStickPick(tSettings));
    tSettings.bSwapSticks = true;
    PAD_CHECK(!CanStickPick(tSettings));
    tSettings.aaBindings[Pad::kCmdMap][1] = {Pad::kPadRightStickUp, Pad::kLayerSecond};
    PAD_CHECK(CanStickPick(tSettings));
    tSettings.bSwapSticks = false;
    PAD_CHECK(!CanStickPick(tSettings));
    tSettings.aaBindings[Pad::kCmdMap][1] = {};
    tSettings.bStickPicks = false;
    PAD_CHECK(!CanStickPick(tSettings));
}

// The names of ten items in one place, as DrawAltItems stacks them: each is reached, up and down.
void TestPickStackedNames() {
    constexpr int kNames = 10;
    Pad::SnapItem aNames[kNames];
    for (int i = 0; i < kNames; i++) {
        const int nHalf = 20 + 13 * (i * 7 % 5), nTop = 100 + 19 * i;
        aNames[i] = {{400 - nHalf, nTop, 400 + nHalf, nTop + 16}, Pad::kSnapOther, i};
    }
    PickStick tStick;
    uint64_t nNowMs = 0;
    int nAt = 0;
    const auto Walk = [&](float fY, int nStep) {
        tStick.Step(0, 0, nNowMs, true);
        for (int i = 1; i < kNames; i++, nNowMs += kPickDelayMs) {
            const Pad::Direction eWay = tStick.Step(0, fY, nNowMs, true);
            const Pad::PadRect& rc = aNames[nAt].rc;
            const int nNext = Pad::FindSnap(aNames, kNames, (rc.nLeft + rc.nRight) * 0.5f, (rc.nTop + rc.nBottom) * 0.5f, eWay);
            PAD_CHECK(nNext == nAt + nStep);
            nAt = nNext < 0 ? nAt : nNext;
        }
    };
    Walk(1, 1);
    PAD_CHECK(nAt == kNames - 1);
    Walk(-1, -1);
    PAD_CHECK(nAt == 0);
}

}  // namespace

void TestPadTarget() {
    TestPickStick();
    TestPickStickForbidden();
    TestPickSettings();
    TestPickStackedNames();
    TestDirections();
    TestNearestEnemy();
    TestBlockedEnemy();
    TestRightStick();
    TestHeldEnemy();
    TestHeldOther();
    TestInteractables();
    TestSkillKinds();
    TestTownSummons();
}
