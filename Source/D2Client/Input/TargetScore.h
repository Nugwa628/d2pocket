// Which target the pad picks and what kind a skill is: the arithmetic, on plain numbers. Read through PadGame.h; no game header here.
#pragma once

#if !defined(_WIN32) && D2_BACKEND_POSIX

#include <stdint.h>

namespace D2Client::Input {

// A tile is one path coordinate, the unit FindTargetInFacingDirection counts in; world x and y are in tiles.

struct Direction2 {
    float fX;
    float fY;
};

// ---- skills ----

// The skill record's fields that say what kind it is (names as in skills.txt).
struct SkillFlags {
    int nRange;  // 0 none, 1 melee, 2 ranged, 3 by the weapon, 4 location
    bool bPassive;
    bool bAura;
    bool bLeftSkill;
    bool bSearchEnemyXY;
    bool bSearchEnemyNear;
    bool bSearchOpenXY;
    bool bTargetableOnly;
    bool bTargetCorpse;
    bool bTargetPet;
    bool bTargetAlly;
    bool bTargetItem;
    bool bAttackNoMana;
    bool bInTown;
    bool bStartsOnPet;     // cltstfunc: does not start without an own pet
    bool bEnchants;        // srvdofunc: enchants a friend, or else the caster
    bool bWeaponIsRanged;  // the player's: decides nRange 3
    bool bWarp;            // moves the caster at once
    bool bNeedsSight;      // LineOfSight: the place aimed at must be in sight
    bool bSummons;         // names a monster to summon
    bool bClientEffect;    // cltdofunc: draws something where it lands, as the curses do
    int nSkillId;          // only for the two skills no flag tells apart
};

enum SkillKind : uint8_t {
    kSkillNone,        // no such skill, or a passive one: nothing to cast
    kSkillMelee,
    kSkillRanged,
    kSkillGround,      // aimed at the ground (Blizzard, Meteor)
    kSkillOpenGround,  // moves the caster to open ground (Teleport, Leap, Whirlwind): enemies are ignored
    kSkillSelf,        // cast at once, no target
    kSkillOnTarget,    // needs a corpse, pet, ally, object or item (SkillInfo::nTargets)
    kSkillAura,        // selected only
};

// SkillInfo::nTargets.
enum TargetFlag : uint32_t {
    kTargetEnemy = 1,
    kTargetCorpse = 2,
    kTargetPet = 4,
    kTargetAlly = 8,
    kTargetSelf = 16,  // the caster will do when no ally is near
    kTargetItem = 32,
    kTargetObject = 64,
};

constexpr int kRangedTiles = 24;
constexpr int kMeleeTiles = 10;
constexpr int kInteractTiles = 8;
constexpr float kTieTiles = 2.0f;
constexpr float kConeDegrees = 20.0f;
constexpr float kFacedDegrees = 15.0f;  // two things to interact with whose directions differ by less are faced alike

// The row of the skill table in phase2-input.md, section 4, that the flags fall in.
// Most spells have nRange 0 in the real data, so the other flags decide for them.
SkillKind ClassifySkill(const SkillFlags& tFlags);
// Its SkillInfo::nTargets and nRangeTiles; both 0 for a kind that takes no target.
uint32_t SkillTargets(const SkillFlags& tFlags);
int SkillRangeTiles(const SkillFlags& tFlags);
// Its SkillInfo::bSummons. Iron Golem is none: it is made from the item it is cast on.
bool IsTownSummon(const SkillFlags& tFlags);

// ---- choosing ----

// A screen direction (right and down positive) as a world direction of length 1; 0,0 stays 0,0.
Direction2 ScreenToWorld(float fScreenX, float fScreenY);
// The world direction turned by fDegrees; positive is clockwise on the screen. For sliding along walls.
Direction2 TurnDirection(Direction2 tDir, float fDegrees);

enum InteractClass : uint8_t {  // breaks a near-tie the facing does not
    kInteractNpc,
    kInteractObject,  // the player's own corpse too
    kInteractExit,
    kInteractItem,
};

enum TargetRank : uint8_t {  // for a skill that takes several kinds: any of an earlier one goes before all later ones
    kRankEnemy,
    kRankObject,
    kRankOther,  // a corpse, pet, ally or item
    kRankCount,
};

struct Candidate {
    float fX;  // from the player, tiles
    float fY;
    bool bBlocked;           // a wall is between
    InteractClass eClass;    // for PickInteractable only
    TargetRank eRank = kRankEnemy;  // for PickTarget only
};

struct ScoreInput {
    Direction2 tFacing;    // world: the left stick if tilted, else where the character faces
    Direction2 tAim;       // world: the right stick; 0,0 at rest
    int nCurrent;          // the index of the target held so far, -1 for none
    float fRangeTiles;
    float fTieTiles;       // how much farther than the nearest still counts as near
    float fConeDegrees;    // to either side of tAim, on the screen
    bool bItemsFirst;      // item labels are held
};

// The unit to use a skill on, by index; -1 for none in range, or none in tAim's cone. nCurrent is kept while it is allowed, whatever its rank.
int PickTarget(const Candidate* pCandidates, int nCandidates, const ScoreInput& tInput);
// The same for things to interact with; tAim, fConeDegrees and nCurrent are not read.
int PickInteractable(const Candidate* pCandidates, int nCandidates, const ScoreInput& tInput);

}  // namespace D2Client::Input

#endif  // !defined(_WIN32) && D2_BACKEND_POSIX
