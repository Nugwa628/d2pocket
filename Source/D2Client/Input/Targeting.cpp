// Which unit or place a skill or an interaction from the pad goes to.
#include "Source/D2Client/Input/PadGame.h"

#if !defined(_WIN32) && D2_BACKEND_POSIX

namespace D2Client::Input {

UnitRef RefUnit(const D2UnitStrc* pUnit) {
    return {};
}

D2UnitStrc* FindUnit(const UnitRef& tRef) {
    return nullptr;
}

bool DescribeSkill(D2UnitStrc* pUnit, D2SkillStrc* pSkill, SkillInfo* pInfo) {
    *pInfo = {};
    return false;
}

D2UnitStrc* FindSkillTarget(const SkillInfo& tSkill, const Aim& tAim, const UnitRef& tCurrent) {
    return nullptr;
}

D2UnitStrc* FindInteractable(const Aim& tAim, bool bLabelsShown) {
    return nullptr;
}

bool IsEnemyWithin(int nTiles) {
    return false;
}

int TilesToPlayer(D2UnitStrc* pUnit) {
    return 0;
}

Direction2 AimDirection(const Aim& tAim) {
    return {1.0f, 0.0f};
}

bool AimPoint(const Aim& tAim, int nTiles, int nMaxTiles, int* pnX, int* pnY) {
    return false;
}

void ShowTarget(D2UnitStrc* pUnit) {
}

void ClearTarget() {
}

}  // namespace D2Client::Input

#endif  // !defined(_WIN32) && D2_BACKEND_POSIX
