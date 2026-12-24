// The arithmetic behind Targeting.cpp. Pure: numbers in, an index or a direction out.
#include "Source/D2Client/Input/TargetScore.h"

#if !defined(_WIN32) && D2_BACKEND_POSIX

#include <initializer_list>
#include <math.h>

namespace D2Client::Input {

namespace {

constexpr float kDegree = 3.14159265f / 180.0f;
// These cross the crowd to a place; aimed at a monster beside the player, Whirlwind is one plain attack and Leap gets nowhere.
constexpr int kLeapId = 132;
constexpr int kWhirlwindId = 151;
constexpr int kAttractId = 86;

bool IsZero(Direction2 tDir) {
    return tDir.fX == 0.0f && tDir.fY == 0.0f;
}

float Distance(const Candidate& tCandidate) {
    return hypotf(tCandidate.fX, tCandidate.fY);
}

// A world direction as it lies on the screen, where a tile is twice as wide as high.
Direction2 WorldToScreen(float fX, float fY) {
    return {fX - fY, (fX + fY) / 2.0f};
}

// The cosine of the angle between a candidate and a direction as the player sees it; on the map, 20 degrees to the right would be 10 on the
// screen. 1 for one on the player's own tile, and for no direction.
float Alignment(const Candidate& tCandidate, Direction2 tDir) {
    const Direction2 tTo = WorldToScreen(tCandidate.fX, tCandidate.fY);
    const Direction2 tAlong = WorldToScreen(tDir.fX, tDir.fY);
    const float fLength = hypotf(tTo.fX, tTo.fY) * hypotf(tAlong.fX, tAlong.fY);
    return fLength > 0.0f ? (tTo.fX * tAlong.fX + tTo.fY * tAlong.fY) / fLength : 1.0f;
}

bool IsAllowed(const Candidate& tCandidate, const ScoreInput& tInput) {
    return Distance(tCandidate) <= tInput.fRangeTiles && (IsZero(tInput.tAim) || Alignment(tCandidate, tInput.tAim) >= cosf(tInput.fConeDegrees * kDegree));
}

// Of the candidates bUse accepts: the nearest, or the one bBetter prefers among those within fTieTiles of it. -1 for none.
template <typename Use, typename Better>
int PickNear(const Candidate* pCandidates, int nCandidates, float fTieTiles, Use bUse, Better bBetter) {
    int nBest = -1;
    for (int i = 0; i < nCandidates; i++) {
        if (bUse(pCandidates[i]) && (nBest < 0 || Distance(pCandidates[i]) < Distance(pCandidates[nBest]))) {
            nBest = i;
        }
    }
    if (nBest < 0) {
        return -1;
    }

    const float fLimit = Distance(pCandidates[nBest]) + fTieTiles;
    for (int i = 0; i < nCandidates; i++) {
        if (bUse(pCandidates[i]) && Distance(pCandidates[i]) <= fLimit && bBetter(pCandidates[i], pCandidates[nBest])) {
            nBest = i;
        }
    }
    return nBest;
}

}  // namespace

SkillKind ClassifySkill(const SkillFlags& tFlags) {
    if (tFlags.bPassive) {
        return kSkillNone;
    }
    if (tFlags.bAura) {
        return kSkillAura;
    }
    // A left skill for friends is an attack, as Holy Bolt is, unless it needs a pet to work at all or is allowed in town, where nothing can be attacked.
    const bool bNotAttack = !tFlags.bLeftSkill || tFlags.bInTown || (tFlags.bTargetPet && tFlags.bTargetableOnly);
    // Before the warp, which can also lead to a pet.
    if ((tFlags.bTargetPet || tFlags.bTargetAlly) && bNotAttack) {
        return kSkillOnTarget;
    }
    // Teleport; Dragon Flight warps too, but to an enemy, and is a left skill.
    if ((tFlags.bWarp && !tFlags.bLeftSkill) || tFlags.nSkillId == kLeapId || tFlags.nSkillId == kWhirlwindId) {
        return kSkillOpenGround;
    }
    // Attract without a target would have the game take the nearest monster, also one that it does not work on; Kick takes items but is a melee attack.
    if (tFlags.nSkillId == kAttractId || tFlags.bTargetCorpse || (tFlags.bTargetItem && tFlags.nRange == 0)) {
        return kSkillOnTarget;
    }
    // Bone Prison and Taunt do nothing without a unit, though one of them looks like a ground spell.
    if (tFlags.nRange == 0 && tFlags.bSearchEnemyNear) {
        return kSkillRanged;
    }
    // Before the range, since Mind Blast and the assassin's sentries say "ranged".
    if (tFlags.nRange == 4 || tFlags.bSearchOpenXY || (tFlags.nRange == 2 && tFlags.bSearchEnemyXY)) {
        return kSkillGround;
    }
    // A summon allowed in town follows its owner, wherever it appears. Sight alone is not enough for the rest: Static Field asks for it and needs no aim.
    if (!tFlags.bLeftSkill && ((tFlags.bSummons && !tFlags.bInTown) || (tFlags.bNeedsSight && tFlags.bClientEffect && tFlags.nRange == 0))) {
        return kSkillGround;
    }

    switch (tFlags.nRange) {
        case 1:
            return kSkillMelee;
        case 2:
            return kSkillRanged;
        case 3:
            return tFlags.bWeaponIsRanged ? kSkillRanged : kSkillMelee;
    }
    // The left hand takes attacks only.
    return tFlags.bLeftSkill ? kSkillRanged : kSkillSelf;
}

uint32_t SkillTargets(const SkillFlags& tFlags) {
    const uint32_t nOthers = (tFlags.bTargetCorpse ? kTargetCorpse : 0) | (tFlags.bTargetPet ? kTargetPet : 0) | (tFlags.bTargetAlly ? kTargetAlly : 0) | (tFlags.bTargetItem ? kTargetItem : 0);
    switch (ClassifySkill(tFlags)) {
        case kSkillMelee:
        case kSkillGround:
            return kTargetEnemy;
        case kSkillRanged:
            return kTargetEnemy | nOthers;
        case kSkillOnTarget:
            // Telekinesis works on whatever it reaches, Iron Golem on an item alone.
            return nOthers | (tFlags.nSkillId == kAttractId ? kTargetEnemy : 0) | (tFlags.bTargetAlly ? kTargetSelf : 0) | (tFlags.bTargetItem && !tFlags.bSummons ? kTargetEnemy | kTargetObject : 0);
        default:
            return 0;
    }
}

int SkillRangeTiles(const SkillFlags& tFlags) {
    switch (ClassifySkill(tFlags)) {
        case kSkillMelee:
            return kMeleeTiles;
        case kSkillRanged:
            // Charge and Leap Attack carry the character to the enemy, as a melee attack does.
            return tFlags.nRange == 0 && tFlags.bTargetableOnly ? kMeleeTiles : kRangedTiles;
        case kSkillGround:
            return kRangedTiles;
        case kSkillOnTarget:
            return tFlags.nRange == 1 ? kMeleeTiles : kRangedTiles;
        default:
            return 0;
    }
}

bool IsTownSummon(const SkillFlags& tFlags) {
    return tFlags.bSummons && tFlags.bInTown && ClassifySkill(tFlags) == kSkillSelf;
}

Direction2 ScreenToWorld(float fScreenX, float fScreenY) {
    const float fX = fScreenX + 2.0f * fScreenY;
    const float fY = 2.0f * fScreenY - fScreenX;
    const float fLength = hypotf(fX, fY);
    return fLength > 0.0f ? Direction2{fX / fLength, fY / fLength} : Direction2{0.0f, 0.0f};
}

Direction2 TurnDirection(Direction2 tDir, float fDegrees) {
    // World x runs down-right on the screen and world y down-left, so x towards y is clockwise.
    const float fSin = sinf(fDegrees * kDegree);
    const float fCos = cosf(fDegrees * kDegree);
    return {tDir.fX * fCos - tDir.fY * fSin, tDir.fX * fSin + tDir.fY * fCos};
}

int PickTarget(const Candidate* pCandidates, int nCandidates, const ScoreInput& tInput) {
    if (tInput.nCurrent >= 0 && tInput.nCurrent < nCandidates && IsAllowed(pCandidates[tInput.nCurrent], tInput)) {
        return tInput.nCurrent;
    }

    // The right stick has said which way, so facing decides nothing then.
    const float fTieTiles = IsZero(tInput.tAim) ? tInput.fTieTiles : 0.0f;
    const auto bBetter = [&](const Candidate& a, const Candidate& b) { return Alignment(a, tInput.tFacing) > Alignment(b, tInput.tFacing); };
    for (int nRank = 0; nRank < kRankCount; nRank++) {
        for (const bool bBlocked : {false, true}) {
            const auto bUse = [&](const Candidate& c) { return c.eRank == nRank && c.bBlocked == bBlocked && IsAllowed(c, tInput); };
            const int nBest = PickNear(pCandidates, nCandidates, fTieTiles, bUse, bBetter);
            if (nBest >= 0) {
                return nBest;
            }
        }
    }
    return -1;
}

int PickInteractable(const Candidate* pCandidates, int nCandidates, const ScoreInput& tInput) {
    const auto bFacedMore = [&](const Candidate& a, const Candidate& b) { return Alignment(a, tInput.tFacing) > Alignment(b, tInput.tFacing); };
    // How far off the facing it lies. Whatever is beside or behind the character is not faced at all, so it counts the same.
    const auto fOffFacing = [&](const Candidate& c) { return acosf(fminf(fmaxf(Alignment(c, tInput.tFacing), 0.0f), 1.0f)); };
    // With the labels on: the items, then everything else.
    for (const bool bItemsOnly : {true, false}) {
        if (bItemsOnly && !tInput.bItemsFirst) {
            continue;
        }
        for (const bool bBlocked : {false, true}) {
            const auto bUse = [&](const Candidate& c) {
                return c.bBlocked == bBlocked && (!bItemsOnly || c.eClass == kInteractItem) && Distance(c) <= tInput.fRangeTiles;
            };
            int nBest = PickNear(pCandidates, nCandidates, tInput.fTieTiles, bUse, bFacedMore);
            if (nBest < 0) {
                continue;
            }
            // The class decides only among those the character faces about as much as the best.
            const float fNearest = Distance(pCandidates[PickNear(pCandidates, nCandidates, 0.0f, bUse, bFacedMore)]);
            const float fLimit = fOffFacing(pCandidates[nBest]) + kFacedDegrees * kDegree;
            for (int i = 0; i < nCandidates; i++) {
                const Candidate& c = pCandidates[i];
                if (bUse(c) && Distance(c) <= fNearest + tInput.fTieTiles && fOffFacing(c) <= fLimit &&
                    (c.eClass < pCandidates[nBest].eClass || (c.eClass == pCandidates[nBest].eClass && bFacedMore(c, pCandidates[nBest])))) {
                    nBest = i;
                }
            }
            return nBest;
        }
    }
    return -1;
}

}  // namespace D2Client::Input

#endif  // !defined(_WIN32) && D2_BACKEND_POSIX
