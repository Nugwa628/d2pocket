// The arithmetic behind Targeting.cpp. Pure: numbers in, an index or a direction out.
#include "Source/D2Client/Input/TargetScore.h"

#if !defined(_WIN32) && D2_BACKEND_POSIX

namespace D2Client::Input {

SkillKind ClassifySkill(const SkillFlags& tFlags) {
    return kSkillNone;
}

Direction2 ScreenToWorld(float fScreenX, float fScreenY) {
    return {0, 0};
}

Direction2 TurnDirection(Direction2 tDir, float fDegrees) {
    return tDir;
}

int PickEnemy(const Candidate* pCandidates, int nCandidates, const ScoreInput& tInput) {
    return -1;
}

int PickInteractable(const Candidate* pCandidates, int nCandidates, const ScoreInput& tInput) {
    return -1;
}

}  // namespace D2Client::Input

#endif  // !defined(_WIN32) && D2_BACKEND_POSIX
