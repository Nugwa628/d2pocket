// LoadHardSkills (PlayerSave2.cpp, the real one) at the end of a save: the skills' bytes have to be there. The game around it
// is the stand-ins below. Built with ASan, a byte read past the end is also reported.
#if !defined(_WIN32) && D2_BACKEND_POSIX

#include <stdio.h>
#include <string.h>

#include <vector>

#include "Source/D2Common/Skills/Skills.h"
#include "Source/D2Game/Game/Clients.h"
#include "Source/D2Game/Game/SCmd.h"
#include "Source/D2Game/Player/PlayerSave2.h"
#include "Source/D2Game/Skills/SkillsServer.h"
#include "Source/D2Game/Unit/SUnit.h"

namespace {
int g_nFailures = 0;
int g_nSet = 0;
char g_acClient[1];

void Check(bool bOk, const char* szWhat, int nSkills, int nBytes) {
    if (!bOk) {
        ++g_nFailures;
        fprintf(stderr, "FAIL: %s (%d skills, %d bytes)\n", szWhat, nSkills, nBytes);
    }
}
}  // namespace

namespace D2Common::Skills {
eD2Skills __stdcall GetClassSkillByIndex(uint32_t, int32_t nIndex) { return (eD2Skills)nIndex; }
int32_t __stdcall AmountOfSkillsByClassId(uint32_t) { return 255; }
}  // namespace D2Common::Skills
namespace D2Game::GAME::Clients {
uint32_t __fastcall GetPlayerClassId(D2ClientStrc*) { return 0; }
}
namespace D2Game::GAME::SCmd {
void __fastcall SendSetAllSkills(D2ClientStrc*, D2UnitStrc*) {}
}
namespace D2Game::SKILLS::SkillsServer {
void __fastcall SetSkill(D2UnitStrc*, eD2Skills, int32_t, BOOL) { ++g_nSet; }
void __fastcall UpdatePassivesAndPets(D2UnitStrc*) {}
}  // namespace D2Game::SKILLS::SkillsServer
namespace D2Game::UNIT::SUnit {
D2ClientStrc* __fastcall UnitGetClient(D2UnitStrc*, char*, int32_t) { return (D2ClientStrc*)g_acClient; }
}

int main() {
    for (int nSkills : {0, 1, 30, 255}) {
        for (int nBytes : {0, 1, nSkills - 1, nSkills, nSkills + 1}) {
            if (nBytes < 0) {
                continue;
            }
            std::vector<uint8_t> aSave(2 + nBytes, 1);
            memcpy(aSave.data(), "if", 2);
            short* pRead = (short*)aSave.data();
            g_nSet = 0;
            const int nError = D2Game::PLAYER::PlayerSave2::LoadHardSkills(nullptr, nullptr, &pRead, (short*)(aSave.data() + aSave.size()),
                                                                         0x60, nSkills);
            const bool bWhole = nBytes >= nSkills;
            Check(nError == (bWhole ? 0 : 0x13), "the result", nSkills, nBytes);
            Check(g_nSet == (bWhole ? nSkills : 0), "the skills set", nSkills, nBytes);
            Check((uint8_t*)pRead == aSave.data() + (bWhole ? 2 + nSkills : 0), "where it goes on", nSkills, nBytes);
        }
    }
    printf("save skills: %d failures\n", g_nFailures);
    return g_nFailures ? 1 : 0;
}

#endif  // !defined(_WIN32) && D2_BACKEND_POSIX
