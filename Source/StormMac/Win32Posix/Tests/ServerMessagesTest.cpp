// What a hostile host can send a guest (D2Client's SCmd.cpp, Item.cpp, Roster.cpp). The client's code is the real one; without arguments the tables are made up.
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

#include <array>
#include <atomic>
#include <csignal>
#include <chrono>
#include <fstream>
#include <functional>
#include <map>
#include <random>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include "Source/D2Client/D2Client.globals.h"
#include "Source/D2Client/D2ClientRoot.h"
#include "Source/D2Client/D2LightMapStrc.h"
#include "Source/D2Client/Draw/dLightMap.h"
#include "Source/D2Client/Engine/Cursor.data.h"
#include "Source/D2Client/Engine/Cursor.h"
#include "Source/D2Client/Game/HostMessages.h"
#include "Source/D2Client/Game/SCmd.h"
#include "Source/D2Client/UI/Dialog.h"
#include "Source/D2Client/UI/Text.h"
#include "Source/D2Client/SkillHelpers.h"
#include "Source/D2Client/UI/SpellSel.h"
#include "Source/D2Client/UI/npcmenu.h"
#include "Source/D2Client/UI/npcmenu/Merc.h"
#include "Source/D2Client/UI/ui.h"
#include "Source/D2Client/Unit/CUnit.h"
#include "Source/D2Client/Unit/Monster.h"
#include "Source/D2Common/D2Common.globals.h"
#include "Source/D2Common/D2DynamicPathStrc.h"
#include "Source/D2Common/D2RoomStrc.h"
#include "Source/D2Common/D2UnitStrc.h"
#include "Source/D2Common/DataTbls/DataTbls.h"
#include "Source/D2Common/Inventory/Inventory.h"
#include "Source/D2Common/Path/Path.h"
#include "Source/D2Common/DataTbls/ItemTbls.h"
#include "Source/D2Common/DataTbls/MonsterTbls.h"
#include "Source/D2Common/DataTbls/ObjectTbls.h"
#include "Source/D2Common/Items/Items.h"
#include "Source/D2Common/Stats/StatsEx.h"
#include "Source/D2Common/Units/Units.h"
#include "Source/D2Game/D2CreateMonsterUnitStrc.h"
#include "Source/D2Lang/Unicode/UNISYS.h"
#include "Source/D2Net/Src/Client.h"
#include "Source/D2Net/Src/Server.h"
#include "Source/D2Win/DC6.h"
#include "Source/D2gfx/Src/D2GFX.h"
#include "Source/Fog/BitBuffer.h"
#include "Source/Fog/Fog.globals.h"
#include "Source/Fog/Memory.h"
#include "Source/Fog/Src/D2Net.h"
#include "Source/Fog/Src/ErrorManager.h"
#include "Source/Fog/Src/Excel/Excel.h"
#include "Source/StormMac/Win32Posix/WifiPlay.h"
#include "Source/StormMac/Win32Posix/WifiStream.h"
#include "Source/StormMac/Win32Posix/Win32PosixClock.h"
#include "Source/StormMac/Win32Posix/Win32PosixKernel.h"

#if __has_feature(address_sanitizer)
#include <sanitizer/common_interface_defs.h>
#endif

using Win32Posix::Wifi::Role;

extern HWND hwndD2GFX_Window;

namespace {
Role g_eRole = Role::None;
std::string g_sFault;
void (*g_pfnBeforeEnd)() = nullptr;
// D2_PLANT=WHERE FILE plays the real game, and once FILE is there one handler halts: WHERE is a message's number in hex, "step" for a kept message, "monster" for the middle of 0xAC.
const char* const g_szPlant = getenv("D2_PLANT");
// D2_RECORD=FILE plays the real game too, and writes what its host sends as a recording.
const char* const g_szRecord = getenv("D2_RECORD");
const bool g_bReal = g_szPlant || g_szRecord;
}  // namespace

extern "C" {
Role __real__ZN10Win32Posix4Wifi3NowEv();
std::vector<int>* g_pDrawnAt;  // where pictures would be drawn, for the tests without a screen
DC6* __real__ZN8D2Client2UI2ui33ArchiveLoadOverlayImageUsedInGameEPc(char* szName);
DC6* __wrap__ZN8D2Client2UI2ui33ArchiveLoadOverlayImageUsedInGameEPc(char* szName) {
    static DC6 s_tOne;
    s_tOne.nFrames = 1;
    return g_pDrawnAt ? &s_tOne : __real__ZN8D2Client2UI2ui33ArchiveLoadOverlayImageUsedInGameEPc(szName);
}
void __real__ZN5D2gfx5D2GFX16DrawShiftedImageEP13D2GfxDataStrciiijj(D2GfxDataStrc* pData, int nX, int nY, int nGamma, uint32_t nMode, uint32_t nPalette);
void __wrap__ZN5D2gfx5D2GFX16DrawShiftedImageEP13D2GfxDataStrciiijj(D2GfxDataStrc* pData, int nX, int nY, int nGamma, uint32_t nMode, uint32_t nPalette) {
    if (g_pDrawnAt) {
        g_pDrawnAt->push_back(nX);
        return;
    }
    __real__ZN5D2gfx5D2GFX16DrawShiftedImageEP13D2GfxDataStrciiijj(pData, nX, nY, nGamma, nMode, nPalette);
}
void __real__ZN10Win32Posix4Wifi11ClientFaultEPKc(const char* szRule);
void __real_D2CRASH_ReportHalt(int nLine, void* nAddress);
const uint16_t* g_pwszText;  // for the tests without the game's texts
int g_nTextOf = -1;          // the only number it stands for, others are empty; -1: for all
uint16_t* __real__ZN6D2Lang8StrTable8strtable15GetLocaleStringEt(uint16_t nText);
uint16_t* __wrap__ZN6D2Lang8StrTable8strtable15GetLocaleStringEt(uint16_t nText) {
    static uint16_t s_wszEmpty[1];
    if (g_pwszText && g_nTextOf >= 0 && nText != g_nTextOf) {
        return s_wszEmpty;
    }
    return g_pwszText ? const_cast<uint16_t*>(g_pwszText) : __real__ZN6D2Lang8StrTable8strtable15GetLocaleStringEt(nText);
}
Role __wrap__ZN10Win32Posix4Wifi3NowEv() { return g_bReal ? __real__ZN10Win32Posix4Wifi3NowEv() : g_eRole; }
void __wrap__ZN10Win32Posix4Wifi11ClientFaultEPKc(const char* szRule) {
    if (g_bReal) {
        __real__ZN10Win32Posix4Wifi11ClientFaultEPKc(szRule);
        return;
    }
    if (g_sFault.empty()) {
        g_sFault = szRule;
    }
}
void __wrap_D2CRASH_ReportHalt(int nLine, void* nAddress) {
    if (g_bReal) {
        __real_D2CRASH_ReportHalt(nLine, nAddress);
        return;
    }
    fprintf(stderr, "    the game halts, line 0x%x\n", nLine);
#if __has_feature(address_sanitizer)
    if (g_pfnBeforeEnd) {
        fprintf(stderr, "ERROR: AddressSanitizer: halt 0x%x %s on\n", nLine, Fog::Src::ErrorManager::gpfnHostHalt ? "under the net" : "without the net");
        __sanitizer_print_stack_trace();
    }
#endif
    if (Fog::Src::ErrorManager::gpfnHostHalt) {
        return;  // the net's turn
    }
    if (g_pfnBeforeEnd) {
        g_pfnBeforeEnd();
    }
    fflush(stderr);
    _exit(3);
}
}

namespace {

namespace CUnit = D2Client::UNIT::CUnit;
namespace SCmd = D2Client::GAME::SCmd;
namespace StatsEx = D2Common::Stats::StatsEx;
namespace HostMessages = D2Client::GAME::HostMessages;
namespace Items = D2Common::ITEMS::Items;
namespace ItemTbls = D2Common::DATATBLS::ItemTbls;

constexpr int kStats = 400, kStates = 150, kMonsters = 60;
constexpr int kSounds = 50, kMaxLevel = 99, kNoPlayersSkill = 33;
constexpr int kStat = 200, kState = 9, kGuid = 7;
constexpr int kTypes = 128, kSkills = 100, kAffixes = 30, kFew = 4;
constexpr eD2ItemTypes kSwordType = 30, kMailType = 3;
const struct { char szCode[5]; int nType; } kItems[] = {
    {"swo ", kSwordType}, {"mai ", kMailType}, {"cha ", ITEMTYPE_Charm}, {"scr ", ITEMTYPE_Scroll}, {"boo ", ITEMTYPE_Book},
    {"bod ", ITEMTYPE_BodyPart}, {"gld ", ITEMTYPE_Gold}, {"ear ", ITEMTYPE_PlayerBodyPart}, {"run ", ITEMTYPE_Rune}};
constexpr int kClasses = sizeof(kItems) / sizeof(kItems[0]);

int g_nFailures = 0;
D2UnitStrc* g_pMonster;

struct Made {
    int nTimes = 0, nClassId = -1, nBossId = -1;
    std::vector<uint8_t> aMods;
} g_tMade;

void Check(bool b, const std::string& sWhat) {
    if (!b) {
        ++g_nFailures;
        fprintf(stderr, "    FAIL: %s\n", sWhat.c_str());
    }
}

template <class T>
T* Zeroed(size_t n = 1) {
    return (T*)calloc(n, sizeof(T));
}

void MakeItemTables(D2DataTableTxtStrc& t) {
    t.nTxtItemTypesSize = kTypes;
    t.nItemTypesEquivRowDwords = kTypes / 32;
    t.pTxtItemTypes = Zeroed<D2ItemTypesTxt>(kTypes);
    auto* pEquals = Zeroed<uint32_t>(kTypes * kTypes / 32);
    const auto Is = [pEquals](int nType, int nParent) { pEquals[nType * kTypes / 32 + nParent / 32] |= 1u << nParent % 32; };
    for (int i = 0; i < kTypes; i++) {
        Is(i, i);
        t.pTxtItemTypes[i]._class = 7;
    }
    Is(kSwordType, ITEMTYPE_Weapon);
    Is(kMailType, ITEMTYPE_AnyArmor);
    Is(ITEMTYPE_PlayerBodyPart, ITEMTYPE_BodyPart);
    t.pTxtItemTypesUnknown = pEquals;
    t.pTxtItemTypes[kSwordType].varinvgfx = 3;

    t.nTxtSkillsCount = kSkills;
    t.pTxtSkills = Zeroed<D2SkillsTxt>(kSkills);
    t.nChargedSkillLevelBits = 6;
    t.dwChargedSkillLevelMask = 0x3f;
    t.nTxtMonTypeSize = kFew;
    t.nTxtSetItemsSize = kFew;
    t.pTxtSetItems = Zeroed<D2SetItemsTxt>(kFew);
    auto* pAffixes = ItemTbls::MagicAffixesGetTableInfo();
    pAffixes->nSize = 3 * kAffixes;
    pAffixes->pTable = pAffixes->pSuffixStart = Zeroed<D2MagicAffixTxt>(3 * kAffixes);
    pAffixes->pPrefixStart = pAffixes->pTable + kAffixes;
    pAffixes->pAutoMagicStart = pAffixes->pTable + 2 * kAffixes;
    auto* pRare = ItemTbls::RareAffixesGetTableInfo();
    pRare->nSize = kFew;
    pRare->pTable = pRare->pSuffixStart = pRare->pPrefixStart = Zeroed<D2RareAffixTxt>(kFew);
    auto* pBooks = ItemTbls::BooksGetTableInfo();
    pBooks->nSize = kFew;
    pBooks->pTable = Zeroed<D2BooksTxt>(kFew);
    auto* pLow = ItemTbls::LowQualityItemsGetTableInfo();
    pLow->nSize = kFew;
    pLow->pTable = Zeroed<D2LowQualityItemsTxt>(kFew);
    auto* pHigh = ItemTbls::QualityItemsGetTableInfo();
    pHigh->nSize = kFew;
    pHigh->pTable = Zeroed<D2QualityItemsTxt>(kFew);

    D2ItemsTableStrc* pItems = ItemTbls::ItemsGetSize();
    pItems->nSize = kClasses;
    pItems->pItems = Zeroed<D2ItemsTxt>(kClasses);
    t.sTxtItemsLink = Fog::Src::Excel::CreateTxtLinkStrc((char*)"test", 0);
    for (int i = 0; i < kClasses; i++) {
        D2ItemsTxt& tItem = pItems->pItems[i];
        memcpy(&tItem.dwCode, kItems[i].szCode, 4);
        tItem.wType = (short)kItems[i].nType;
        tItem.bInvWidth = tItem.bInvHeight = 1;
        tItem.bStackable = i == 4;
        tItem.bQuest = tItem.bQuestDiffCheck = i == 8;
        Fog::Src::Excel::AddTxtLinkRecord(t.sTxtItemsLink, (uint32_t)tItem.dwCode);
    }
}

void MakeTables() {
    auto& t = D2Common::DATATBLS::MonsterTbls::sgtDataTable;
    D2Common::ITEMS::Items::sgptDataTable = &t;
    MakeItemTables(t);
    for (auto& p : t.pSingleStateDataTbl) {
        p = Zeroed<D2StatesDataTbls>();
    }
    auto* pRoom = Zeroed<D2RoomStrc>();
    pRoom->sCoords.dwXSize = pRoom->sCoords.dwYSize = 1000;
    D2Client::GAME::Game::sgpDrlgAct = Zeroed<D2DrlgActStrc>();
    D2Client::GAME::Game::sgpDrlgAct->pRoom = pRoom;
    t.nTxtItemStatCostSize = kStats;
    t.pTxtItemStatCost = Zeroed<D2ItemStatCostTxt>(kStats);
    for (int i = 0; i < kStats; i++) {
        t.pTxtItemStatCost[i].stat = (uint16_t)i;
        t.pTxtItemStatCost[i].sendBits = 8;
        t.pTxtItemStatCost[i].saveBits[0] = 8;
        t.pTxtItemStatCost[i].saveParamBits = i % 5 == 4 ? 9 : 0;
        t.pTxtItemStatCost[i].encode = i % 25 == 4 ? 1 : i % 25 == 9 ? 2 : i % 25 == 14 ? 3 : 0;
    }
    t.nTxtStatesSize = kStates;
    t.pTxtStates = Zeroed<D2StatesTxt>(kStates);
    for (int i = 0; i < kStates; i++) {
        D2StatesTxt& s = t.pTxtStates[i];
        s.overlay[0] = s.overlay[1] = s.overlay[2] = s.overlay[3] = s.pgsvoverlay = s.castoverlay = s.removerlay = -1;
        s.onsound = s.offsound = s.cltevent = -1;
        s.nooverlays = 1;
    }
    t.nTxtMonStatsSize = kMonsters;
    t.pTxtMonStats = Zeroed<D2MonStatsTxt>(kMonsters);
    t.nTxtMonStatsExSize = kMonsters;
    t.pTxtMonStatsEx = Zeroed<D2MonStats2Txt>(kMonsters);
    for (int i = 0; i < kMonsters; i++) {
        t.pTxtMonStats[i].MonStatsEx = (short)i;
    }
    t.nTxtSoundsSize = kSounds;
    t.pTxtExperience = Zeroed<D2ExperienceTxt>(kMaxLevel + 3) + 1;
    for (int nClass = 0; nClass < 7; nClass++) {
        t.pTxtExperience[-1].Class[nClass] = 0x55;
        t.pTxtExperience[0].Class[nClass] = kMaxLevel;
    }
    for (int i = 0; i < kSkills; i++) {
        t.pTxtSkills[i].anim = i == kNoPlayersSkill ? 20 : i == kNoPlayersSkill + 1 ? -1 : 10;
    }
}

D2UnitStrc* MakeMonster(uint32_t nGuid) {
    auto* p = Zeroed<D2UnitStrc>();
    p->eUnitType = UNIT_MONSTER;
    p->nUnitGUID = nGuid;
    p->pPath.pDynamicPath = Zeroed<D2DynamicPathStrc>();
    StatsEx::AllocStatListEx(p, 0, nullptr, nullptr);
    CUnit::ServerSideUnitHashTables[UNIT_MONSTER][nGuid & 0x7f] = p;
    return p;
}

class Bits {
public:
    explicit Bits(std::vector<uint8_t> aHead) : m_a(std::move(aHead)), m_nHead(m_a.size()) {}
    Bits& Put(uint32_t n, int nBits) {
        for (int i = 0; i < nBits; i++, m_n++) {
            if (m_n % 8 == 0) {
                m_a.push_back(0);
            }
            m_a.back() |= (uint8_t)((n >> i & 1) << m_n % 8);
        }
        return *this;
    }
    std::vector<uint8_t> Bytes() const { return m_a; }
    // nSizeAt: where the message holds its own size.
    std::vector<uint8_t> Done(size_t nSizeAt) {
        m_a[nSizeAt] = (uint8_t)m_a.size();
        return m_a;
    }

private:
    std::vector<uint8_t> m_a;
    size_t m_nHead, m_n = 0;
};

Bits StateOn() { return Bits({0xa8, UNIT_MONSTER, kGuid, 0, 0, 0, 0, kState}); }
Bits StatesAll() { return Bits({0xaa, UNIT_MONSTER, kGuid, 0, 0, 0, 0}); }
Bits NewMonster(int nClass) {
    return Bits({0xac, kGuid + 1, 0, 0, 0, (uint8_t)nClass, (uint8_t)(nClass >> 8), 100, 0, 100, 0, 0x80, 0});
}

void Send(std::vector<uint8_t> a) {
    a.resize(512);
    int nSize = 0;
    D2Net::Game::Server::GetIncomingPacketSizeFromTableAndVariableSize((char*)a.data(), 512, &nSize);
    SCmd::D2GSPacketHandleTo0xAF((char*)a.data(), (uint32_t)nSize);
}

int StatOf(int nStat) { return StatsEx::StatsGetCurrentStat(g_pMonster, nStat, 0); }

// Each case is a process of its own: a halt, a crash or a loop ends only that one.
void Case(const char* szName, Role eRole, const std::function<void()>& fn) {
    fflush(nullptr);
    const pid_t nPid = fork();
    if (nPid == 0) {
        alarm(10);
        g_eRole = eRole;
        g_nFailures = 0;
        fn();
        fflush(nullptr);
        _exit(g_nFailures ? 1 : 0);
    }
    int nStatus = 0;
    waitpid(nPid, &nStatus, 0);
    const bool bGood = WIFEXITED(nStatus) && WEXITSTATUS(nStatus) == 0;
    const bool bLoops = WIFSIGNALED(nStatus) && WTERMSIG(nStatus) == SIGALRM;
    printf("%s  %s%s\n", bGood ? "ok  " : "FAIL", szName, bLoops ? " (never ends)" : WIFSIGNALED(nStatus) ? " (crash)" : "");
    g_nFailures += !bGood;
}

// An item as 0x9C holds it, lying in the inventory; its code, quality and properties follow.
Bits Item(const char* szCode, uint32_t nFlags = ITEMFLAG_IDENTIFIED, int nMode = 0) {
    uint32_t nCode;
    memcpy(&nCode, szCode, 4);
    Bits t({});
    t.Put(nFlags, 32).Put(100, 10).Put((uint32_t)nMode, 3).Put(0, 4).Put(1, 4).Put(2, 4).Put(1, 3).Put(nCode, 32);
    return t.Put(0, 3).Put(5, 7);
}

D2UnitStrc* MakeItem() {
    auto* p = Zeroed<D2UnitStrc>();
    p->eUnitType = UNIT_ITEM;
    p->nUnitGUID = 100;
    p->pPath.pStaticPath = Zeroed<D2StaticPathStrc>();
    Items::CreateDataItem(nullptr, p);
    StatsEx::AllocStatListEx(p, 0, nullptr, nullptr);
    return p;
}

// What the check lets through, the original's own reader takes, and sees the same in it. Null: refused by szRule.
bool ReadsTheSame(const uint8_t* pBytes, size_t nBytes, const char** pszRule) {
    HostMessages::HostItem tItem = {};
    *pszRule = HostMessages::WrongItem(pBytes, (int)nBytes, &tItem);
    if (*pszRule) {
        return true;
    }
    D2UnitDataItemDetailsStrc tDetails;
    Items::ExtractItemDetails((uint8_t*)pBytes, nBytes, 0, &tDetails);
    D2UnitStrc* p = MakeItem();
    p->nClassId = (int)tDetails.classId;
    int nBad = 0;
    Items::LoadFromSaveData(p, (uint8_t*)pBytes, nBytes, 0, nullptr, 0x60, &nBad);
    const bool bSame = !nBad && p->nClassId == tItem.nClass && (int)p->eAnimMode.eItemMode == tItem.nMode &&
                       D2Common::Units::GetXPosFromDynamicPathUnit(p) == tItem.nX && D2Common::Units::GetYPosFromDynamicPathUnit(p) == tItem.nY;
    StatsEx::FreeStatListMemory(p);
    Items::Free(nullptr, p);
    free(p->pPath.pStaticPath);
    free(p);
    return bSame;
}

void ItemIs(Bits t, const char* szRule) {
    std::vector<uint8_t> a = t.Bytes();
    const char* szGot = nullptr;
    Check(ReadsTheSame(a.data(), a.size(), &szGot), "the original reads another item");
    Check(std::string(szGot ? szGot : "") == (szRule ? szRule : ""), std::string("expected '") + (szRule ? szRule : "") + "', got '" + (szGot ? szGot : "") + "'");
}

void Refused(const std::vector<uint8_t>& a, const char* szRule) {
    Send(a);
    Check(g_sFault == szRule, "expected the fault " + std::string(szRule) + ", got '" + g_sFault + "'");
}

void Passes(const std::vector<uint8_t>& a) {
    Send(a);
    Check(g_sFault.empty(), "an honest message is refused: " + g_sFault);
}

}  // namespace

// The rest of making a monster needs the game's files.
void HaltHere(void*, void*) { Fog::Src::ErrorManager::UnrecoverableInternalErrorHalt((char*)"", nullptr, 0x77); }

// Once, and only when the file is there.
bool Planted(const std::string& sWhere) {
    static bool s_bDone;
    const size_t n = sWhere.size();
    if (!g_szPlant || s_bDone || strncmp(g_szPlant, sWhere.c_str(), n) != 0 || g_szPlant[n] != ' ' || access(g_szPlant + n + 1, F_OK) != 0) {
        return false;
    }
    s_bDone = true;
    return true;
}

bool g_bInStep;
std::atomic<uint32_t> g_nSteps{0};

extern "C" {
void __real__ZN8D2Client4GAME12HostMessages6HandleEPFvPvS2_ES2_S2_(void (*pfn)(void*, void*), void* pFirst, void* pSecond);
void __wrap__ZN8D2Client4GAME12HostMessages6HandleEPFvPvS2_ES2_S2_(void (*pfn)(void*, void*), void* pFirst, void* pSecond) {
    char szNumber[8] = "step";
    if (g_szPlant && !g_bInStep) {
        snprintf(szNumber, sizeof(szNumber), "%02x", *(const uint8_t*)pSecond);
    }
    __real__ZN8D2Client4GAME12HostMessages6HandleEPFvPvS2_ES2_S2_(Planted(szNumber) ? HaltHere : pfn, pFirst, pSecond);
}
void __real__ZN8D2Client4GAME12HostMessages9StepWorldEPFvvE(void(__stdcall* pfnStep)());
void __wrap__ZN8D2Client4GAME12HostMessages9StepWorldEPFvvE(void(__stdcall* pfnStep)()) {
    g_bInStep = true;
    __real__ZN8D2Client4GAME12HostMessages9StepWorldEPFvvE(pfnStep);
    g_bInStep = false;
    g_nSteps++;
}
}

extern "C" D2UnitStrc* __wrap__ZN8D2Client4UNIT5CUnit13CreateMonsterEP23D2CreateMonsterUnitStrcPhS4_tsi(
    D2CreateMonsterUnitStrc* pData, uint8_t* pComponents, uint8_t* pMods, uint16_t nName, int16_t nBoss, int32_t bClient);
extern "C" D2UnitStrc* __real__ZN8D2Client4UNIT5CUnit13CreateMonsterEP23D2CreateMonsterUnitStrcPhS4_tsi(
    D2CreateMonsterUnitStrc* pData, uint8_t* pComponents, uint8_t* pMods, uint16_t nName, int16_t nBoss, int32_t bClient);
D2UnitStrc* __wrap__ZN8D2Client4UNIT5CUnit13CreateMonsterEP23D2CreateMonsterUnitStrcPhS4_tsi(
    D2CreateMonsterUnitStrc* pData, uint8_t* pComponents, uint8_t* pMods, uint16_t nName, int16_t nBoss, int32_t bClient) {
    if (Planted("monster")) {
        HaltHere(nullptr, nullptr);
    }
    if (!g_pMonster) {
        return __real__ZN8D2Client4UNIT5CUnit13CreateMonsterEP23D2CreateMonsterUnitStrcPhS4_tsi(pData, pComponents, pMods, nName, nBoss, bClient);
    }
    g_tMade.nTimes++;
    g_tMade.nClassId = pData->nMonstatId;
    g_tMade.nBossId = nBoss;
    if (pMods) {
        g_tMade.aMods.assign(pMods, pMods + 9);
    }
    return nullptr;
}

void SavePiece(uint8_t nSize, uint32_t nTotal, bool bFirst) {
    std::vector<uint8_t> a = {0xb3, nSize, bFirst, 0, 0, 0, 0};
    memcpy(a.data() + 3, &nTotal, 4);
    a.resize(7 + nSize, 0x55);
    SCmd::SCmdConnectionState(a.data(), (uint32_t)a.size());
}

bool s_bAfter;

void ItemCases() {
    printf("items:\n");
    const auto Item1 = [](const char* szName, Bits t, const char* szRule) { Case(szName, Role::Guest, [&] { ItemIs(t, szRule); }); };
    const auto Sword = [] { return Item("swo ").Put(QUALITY_NORMAL, 4).Put(0, 2).Put(20, 8).Put(20, 8); };
    Item1("a sword", Sword().Put(0x1ff, 9), nullptr);
    Item1("a sword with properties", Sword().Put(200, 9).Put(9, 8).Put(0, 9).Put(3, 8).Put(48, 9).Put(1, 16).Put(0x1ff, 9), nullptr);
    Item1("properties without an end", Sword().Put(200, 9).Put(9, 8), "item.cut");
    Item1("a property past the table", Sword().Put(kStats, 9).Put(9, 8).Put(0x1ff, 9), "item.property");
    Item1("a skill past the table", Sword().Put(104, 9).Put(kSkills, 9).Put(1, 8).Put(0x1ff, 9), "item.property");
    Item1("strength twice", Sword().Put(0, 9).Put(1, 8).Put(0, 9).Put(1, 8).Put(0x1ff, 9), "item.property");
    Item1("an unknown code", Item("zzz ").Put(QUALITY_NORMAL, 4), "item.code");
    Item1("a mode that isn't there", Item("swo ", ITEMFLAG_IDENTIFIED, 7).Put(QUALITY_NORMAL, 4), "item.place");
    Item1("a magic sword", Item("swo ").Put(QUALITY_MAGIC, 4).Put(0, 2).Put(kAffixes, 11).Put(kAffixes, 11).Put(20, 8).Put(20, 8).Put(0x1ff, 9), nullptr);
    Item1("a prefix past the table", Item("swo ").Put(QUALITY_MAGIC, 4).Put(0, 2).Put(2000, 11).Put(1, 11).Put(20, 8).Put(20, 8).Put(0x1ff, 9), "item.affix");
    Item1("a set past the table", Item("swo ").Put(QUALITY_SET, 4).Put(0, 2).Put(kFew, 12).Put(20, 8).Put(20, 8).Put(0, 5).Put(0x1ff, 9), "item.set");
    Item1("a picture past the type's", Item("swo ").Put(QUALITY_NORMAL, 4).Put(1, 1).Put(3, 3).Put(0, 1).Put(20, 8).Put(20, 8).Put(0x1ff, 9), "item.picture");
    Item1("a poor quality past the table", Item("swo ").Put(QUALITY_LOW, 4).Put(0, 2).Put(kFew, 3).Put(20, 16).Put(0x1ff, 9), "item.quality");
    Item1("a superior quality past the table", Item("swo ").Put(QUALITY_SUPERIOR, 4).Put(0, 2).Put(kFew, 3).Put(20, 16).Put(0x1ff, 9), "item.quality");
    Item1("a charm's affix past the table", Item("cha ").Put(QUALITY_NORMAL, 4).Put(0, 2).Put(1, 1).Put(2000, 11).Put(0x1ff, 9), "item.affix");
    Item1("a body part of no monster", Item("bod ").Put(QUALITY_NORMAL, 4).Put(0, 2).Put(kMonsters, 10).Put(0x1ff, 9), "item.monster");
    Item1("a scroll of no book", Item("scr ").Put(QUALITY_NORMAL, 4).Put(0, 2).Put(kFew, 5).Put(0x1ff, 9), "item.book");
    Item1("a rare name past the table", Item("swo ").Put(QUALITY_RARE, 4).Put(0, 2).Put(kFew + 1, 8).Put(1, 8).Put(0, 60), "item.affix");
    Item1("a rare item's affix past the table", Item("swo ").Put(QUALITY_RARE, 4).Put(0, 2).Put(1, 16).Put(1, 1).Put(2000, 11).Put(0, 60), "item.affix");
    Item1("an affix of the type past the table", Item("swo ").Put(QUALITY_NORMAL, 4).Put(0, 1).Put(1, 1).Put(2000, 11).Put(20, 16).Put(0x1ff, 9), "item.affix");
    Item1("a quality that isn't there", Item("swo ").Put(15, 4).Put(0, 2).Put(0, 40), "item.quality");
    Item1("nothing at all", Bits({}), "item.cut");
    for (size_t nLetters : {100, 101}) {
        std::vector<uint16_t> aText(nLetters, 'a');
        aText.push_back(0);
        g_pwszText = aText.data();
        Item1("a rune word's name of so many letters", Item("swo ", ITEMFLAG_IDENTIFIED | ITEMFLAG_RUNEWORD).Put(QUALITY_NORMAL, 4).Put(0, 2).Put(7, 16).Put(20, 8).Put(20, 8).Put(0x1ff, 9).Put(0x1ff, 9), nLetters > 100 ? "item.runeword" : nullptr);
        g_pwszText = nullptr;
    }
    // A name nobody sent is the text of number 0, a speech.
    Item1("a rune word that is a small item", Item("swo ", ITEMFLAG_IDENTIFIED | ITEMFLAG_RUNEWORD | ITEMFLAG_COMPACT).Put(0, 32), "item.runeword");
    Item1("a rune word that is a crude item", Item("swo ", ITEMFLAG_IDENTIFIED | ITEMFLAG_RUNEWORD | ITEMFLAG_CRUDE).Put(0, 32), "item.runeword");
}

void NetCases() {
    printf("the net under the handlers:\n");
    const auto Hook = [] { return Fog::Src::ErrorManager::gpfnHostHalt; };
    for (Role eRole : {Role::Guest, Role::Host}) {
        Case("a halt in a handler", eRole, [&] {
            HostMessages::Handle(HaltHere, nullptr, nullptr);
            Check(g_sFault == "scmd.halt" && HostMessages::Stopped(), "no fault, but '" + g_sFault + "'");
            Check(!Hook(), "the net stays out");
        });
        Case("a step without a player", eRole, [&] {
            HostMessages::StepWorld([] { s_bAfter = true; });
            Check(g_sFault == "scmd.no_player" && !s_bAfter, "the world is stepped");
        });
        CUnit::pPlayerUnit = MakeMonster(99);
        Case("a halt in a kept message ends the whole step", eRole, [&] {
            HostMessages::StepWorld([] {
                HostMessages::Handle(HaltHere, nullptr, nullptr);
                s_bAfter = true;
            });
            Check(g_sFault == "scmd.halt" && !s_bAfter, "the step went on");
            Check(!Hook(), "the net stays out");
            g_sFault.clear();
            HostMessages::Handle(HaltHere, nullptr, nullptr);
            Check(!Hook(), "the step is never over");
        });
        Case("no net in the step's own code", eRole, [&] {
            HostMessages::StepWorld([] { s_bAfter = Fog::Src::ErrorManager::gpfnHostHalt != nullptr; });
            Check(!s_bAfter, "a halt of the world's step would be caught");
        });
        CUnit::pPlayerUnit = nullptr;
        Case("no net for another thread, and none under a held section", eRole, [&] {
            HostMessages::Handle([](void*, void*) {
                std::thread([] { Check(!Fog::Src::ErrorManager::gpfnHostHalt, "the net reaches another thread"); }).join();
                CRITICAL_SECTION t;
                InitializeCriticalSection(&t);
                EnterCriticalSection(&t);
                Fog::Src::ErrorManager::gpfnHostHalt(1);
                s_bAfter = true;
                LeaveCriticalSection(&t);
                Fog::Src::ErrorManager::gpfnHostHalt(1);
                Check(false, "nothing is thrown");
            }, nullptr, nullptr);
            Check(s_bAfter, "it unwinds past a held section");
        });
        Case("a section held before the handler doesn't count", eRole, [&] {
            CRITICAL_SECTION t;
            InitializeCriticalSection(&t);
            EnterCriticalSection(&t);
            HostMessages::Handle([](void*, void*) { HostMessages::Handle(HaltHere, nullptr, nullptr); }, nullptr, nullptr);
            Check(g_sFault == "scmd.halt" && Win32Posix_SectionsHeld() == 1, "the count is off");
            LeaveCriticalSection(&t);
        });
    }
    Case("no net outside Wi-Fi play", Role::None, [&] {
        HostMessages::Handle([](void*, void*) { s_bAfter = Fog::Src::ErrorManager::gpfnHostHalt != nullptr; }, nullptr, nullptr);
        Check(!s_bAfter, "there is one");
    });
    Case("the count of held sections", Role::None, [] {
        CRITICAL_SECTION a, b;
        InitializeCriticalSection(&a);
        InitializeCriticalSection(&b);
        EnterCriticalSection(&a);
        EnterCriticalSection(&a);
        EnterCriticalSection(&b);
        Check(Win32Posix_SectionsHeld() == 3, "nested entries don't count");
        std::thread([] {
            CRITICAL_SECTION c;
            InitializeCriticalSection(&c);
            Check(Win32Posix_SectionsHeld() == 0, "another thread's sections count");
            EnterCriticalSection(&c);
            Check(Win32Posix_SectionsHeld() == 1, "a thread doesn't count its own");
            LeaveCriticalSection(&c);
        }).join();
        LeaveCriticalSection(&b);
        LeaveCriticalSection(&a);
        LeaveCriticalSection(&a);
        Check(Win32Posix_SectionsHeld() == 0, "leaving doesn't count");
    });
}

int UnitCases() {
    Fog::Memory::InitMemoryManagers(nullptr);
    Fog::Memory::SetPoolIdForMemoryManager(nullptr, 1);
    MakeTables();
    g_pMonster = MakeMonster(kGuid);

    const auto StatsUntilTheEnd = [](Bits t) {
        for (int i = 0; i < 20; i++) {
            t.Put(kStat + i, 9).Put(5, 8);
        }
        return t;
    };
    const auto Mods = [](int nMods) {
        Bits t = NewMonster(5);
        t.Put(1, 4).Put(0, 1).Put(1, 1).Put(0, 5);
        for (int i = 0; i < nMods; i++) {
            t.Put((uint32_t)i + 1, 8);
        }
        return t.Put(0, 8).Put(3, 16).Put(0, 1).Put(0, 1).Put(0, 1).Done(12);
    };

    for (Role eRole : {Role::None, Role::Guest, Role::Host}) {
        printf("%s\n", eRole == Role::None ? "outside Wi-Fi play:" : eRole == Role::Guest ? "guest:" : "host:");
        const bool bOurs = eRole != Role::None;
        const auto Bad = [bOurs](const std::vector<uint8_t>& a, const char* szRule) {
            if (bOurs) {
                Refused(a, szRule);
            } else {
                Passes(a);
            }
        };
        Case("0xA8 with its end", eRole, [] {
            Passes(StateOn().Put(kStat, 9).Put(77, 8).Put(0x1ff, 9).Done(6));
            Check(StatOf(kStat) == 77, "the stat isn't set");
        });
        Case("0xA8 without its end", eRole, [&] { Bad(StatsUntilTheEnd(StateOn()).Done(6), "scmd.stats"); });
        Case("0xAA with its end", eRole, [] {
            Passes(StatesAll().Put(kState, 8).Put(1, 1).Put(kStat, 9).Put(66, 8).Put(0x1ff, 9).Put(0xff, 8).Done(6));
            Check(StatOf(kStat) == 66, "the stat isn't set");
        });
        Case("0xAA with stats without an end", eRole, [&] { Bad(StatsUntilTheEnd(StatesAll().Put(kState, 8).Put(1, 1)).Done(6), "scmd.stats"); });
        Case("0xAA without its last state", eRole, [&] { Bad(StatesAll().Put(kState, 8).Put(0, 1).Done(6), "scmd.stats"); });
        Case("0xAC with nine modifiers", eRole, [&] {
            Passes(Mods(9));
            Check(g_tMade.nTimes == 1 && g_tMade.nClassId == 5, "no monster");
            Check(g_tMade.aMods == std::vector<uint8_t>({1, 2, 3, 4, 5, 6, 7, 8, 9}), "other modifiers");
        });
        Case("0xAC with ten modifiers", eRole, [&] { Bad(Mods(10), "scmd.monster_mods"); });
        Case("0xAC with two hundred modifiers", eRole, [&] { Bad(Mods(200), "scmd.monster_mods"); });
        Case("0xB3 with more than its first piece said", eRole, [&] {
            SavePiece(100, 101, true);
            for (int i = 0; i < 2000; i++) {
                SavePiece(0xff, 100000000, false);
            }
            Check(g_sFault == (bOurs ? "scmd.old_save" : ""), "fault '" + g_sFault + "'");
        });
        if (!bOurs) {
            continue;
        }
        const auto Msg = [](int nMessage, std::vector<uint8_t> a) {
            a.insert(a.begin(), (uint8_t)nMessage);
            return a;
        };
        Case("0x0A with a type past the tables", eRole, [&] { Refused(Msg(0x0a, {6, kGuid, 0, 0, 0}), "scmd.unit_type"); });
        Case("0x01 with a fourth difficulty", eRole, [&] {
            D2Client::GAME::Game::sgpDrlgAct = nullptr;
            Refused(Msg(0x01, {3, 0, 0, 0, 0, 0, 0}), "scmd.difficulty");
        });
        const std::vector<uint8_t> aNewGame = Msg(0x01, {0, 4, 0, 0, 0, 1, 0});
        Case("the first 0x01", eRole, [&] {
            D2Client::GAME::Game::sgpDrlgAct = nullptr;
            Check(HostMessages::Accepts(aNewGame.data()) && !HostMessages::Stopped(), "it is refused");
        });
        Case("0x01 while a world is there", eRole, [&] { Refused(aNewGame, "scmd.game"); });
        Case("0x01 while there is a player", eRole, [&] {
            D2Client::GAME::Game::sgpDrlgAct = nullptr;
            CUnit::pPlayerUnit = MakeMonster(77);
            Refused(aNewGame, "scmd.game");
        });
        Case("0x01 while a dialog is open", eRole, [&] {
            D2Client::GAME::Game::sgpDrlgAct = nullptr;
            D2Client::UI::Dialog::gnDialogCounter_b = 1;
            Refused(aNewGame, "scmd.game");
        });
        Case("0x61 with a cutscene that isn't there", eRole, [&] { Refused(Msg(0x61, {8}), "scmd.cutscene"); });
        Case("0x23 with a skill past the table", eRole, [&] { Refused(Msg(0x23, {0, kGuid, 0, 0, 0, 0, kSkills, 0, 0, 0, 0, 0}), "scmd.skill"); });
        const auto Holds = [](std::vector<uint8_t> a, const char* sz) { Check(HostMessages::Accepts(a.data()) && !HostMessages::Stopped(), std::string(sz) + " is refused"); };
        const auto Quests = [&Msg](int nAt, uint8_t nStep) {
            std::vector<uint8_t> a(41);
            a[nAt] = nStep;
            return Msg(0x52, a);
        };
        const auto Waypoints = [&Msg](int nSignature) {
            std::vector<uint8_t> a(20);
            a[4] = (uint8_t)nSignature;
            a[5] = (uint8_t)(nSignature >> 8);
            return Msg(0x63, a);
        };
        const auto Cube = [&Msg](uint8_t nWhat) { return Msg(0x58, {0, 0, 0, 0, nWhat, 0}); };
        const auto Texts = [&Msg](uint8_t nType, uint8_t nCount) {
            std::vector<uint8_t> a(39);
            a[0] = nType;
            a[5] = nCount;
            return Msg(0x27, a);
        };
        const auto Npc = [&Msg](uint8_t nType) {
            std::vector<uint8_t> a(102);
            a[0] = nType;
            return Msg(0x28, a);
        };
        Case("0x51 of an object past the table", eRole, [&] { Refused(Msg(0x51, {2, kGuid, 0, 0, 0, 0xff, 0xff, 5, 0, 5, 0, 0, 0}), "scmd.object"); });
        Case("0x52 with a quest's step past its texts", eRole, [&] { Refused(Quests(0, 15), "scmd.quest"); });
        Case("0x52 with the last quest's step past its texts", eRole, [&] { Refused(Quests(40, 0xff), "scmd.quest"); });
        Case("0x5D with a quest's step past its texts", eRole, [&] { Refused(Msg(0x5d, {1, 0, 15, 0, 0}), "scmd.quest"); });
        Case("0x63 with another signature", eRole, [&] { Refused(Waypoints(0x103), "scmd.waypoint"); });
        Case("0x58 with a message it doesn't know", eRole, [&] { Refused(Cube(2), "scmd.cube"); });
        Case("0x27 with eight texts of a monster", eRole, [&] { Refused(Texts(1, 8), "scmd.text"); });
        Case("0x27 of a player, with no texts there", eRole, [&] { Refused(Texts(0, 1), "scmd.text"); });
        Case("0x7C with a type past the tables", eRole, [&] { Refused(Msg(0x7c, {6, kGuid, 0, 0, 0}), "scmd.unit_type"); });
        Case("0xA5 with a type past the tables", eRole, [&] { Refused(Msg(0xa5, {6, kGuid, 0, 0, 0, 0, 0}), "scmd.unit_type"); });
        const auto Chat = [&Msg](uint8_t nType, uint8_t nColor) { return Msg(0x26, {nType, 0, 2, 0, 0, 0, 0, nColor, 0, 'a', 0, 'b', 0}); };
        Case("0x26 with a colour past the tables", eRole, [&] { Refused(Chat(1, 19), "scmd.color"); });
        Case("0x0A of the player at play", eRole, [&] {
            D2UnitStrc* pPlayer = MakeMonster(77);
            pPlayer->eUnitType = UNIT_PLAYER;
            CUnit::pPlayerUnit = pPlayer;
            const std::vector<uint8_t> a = Msg(0x0a, {UNIT_PLAYER, 77, 0, 0, 0});
            Holds(a, "the player's end while the act loads");
            D2Client::GAME::Game::ServerLoadingComplete = 1;
            Refused(a, "scmd.no_player");
        });
        const auto Event = [&Msg](uint8_t nType, uint8_t nColor) {
            std::vector<uint8_t> a(39);
            a[0] = nType;
            a[1] = nColor;
            return Msg(0x5a, a);
        };
        Case("0x5A with a colour past the tables", eRole, [&] { Refused(Event(2, 19), "scmd.color"); });
        const auto SlainBy = [&Event](int nClass) {
            std::vector<uint8_t> a = Event(6, 1);
            a[3] = (uint8_t)nClass, a[4] = (uint8_t)(nClass >> 8), a[5] = (uint8_t)(nClass >> 16), a[6] = (uint8_t)(nClass >> 24);
            a[7] = UNIT_OBJECT;
            return a;
        };
        Case("0x5A of a killer past the objects", eRole, [&] { Refused(SlainBy(0x7fffffff), "scmd.object"); });
        Case("0x5A of a killer before the objects", eRole, [&] { Refused(SlainBy(-1), "scmd.object"); });
        for (int nMessage = 0x6e; nMessage <= 0x72; nMessage++) {
            Case("0x6E to 0x72, a byte alone with a unit read behind it", eRole, [&] { Refused(Msg(nMessage, {0x8f, 1, 2, 3, 4}), "scmd.unused"); });
        }
        const auto Picture = [&Msg](uint8_t nFrame, uint16_t nSkill) { return Msg(0x3f, {nFrame, 100, 0, 0, 0, (uint8_t)nSkill, (uint8_t)(nSkill >> 8)}); };
        const auto WithPictures = [] {
            auto* pFile = Zeroed<DC6>();
            pFile->nVersion = 6;
            pFile->nDirections = 1;
            pFile->nFrames = 9;
            D2Client::Cursor::pCursorsDC6[6] = pFile;
        };
        Case("0x3F with a picture past the file's", eRole, [&] { WithPictures(); Refused(Picture(9, 5), "scmd.picture"); });
        Case("0x3F with the emptied hand's picture and a skill", eRole, [&] { WithPictures(); Refused(Picture(0xff, 5), "scmd.picture"); });
        Case("0x3F as an honest host sends it", eRole, [&] {
            WithPictures();
            Holds(Picture(8, 5), "the last picture");
            Holds(Picture(0, 0xffff), "a picture without a skill");
            Holds(Picture(0xff, 0xffff), "the emptied hand");
        });
        const auto Player = [] {
            D2UnitStrc* pPlayer = MakeMonster(77);
            pPlayer->eUnitType = UNIT_PLAYER;
            CUnit::ServerSideUnitHashTables[UNIT_PLAYER][77] = pPlayer;
            CUnit::pPlayerUnit = pPlayer;
        };
        const auto Casts = [&Msg](int nMessage, uint8_t nType, uint8_t nGuid, uint8_t nSkill) {
            std::vector<uint8_t> a(nMessage == 0x4c || nMessage == 0x4d ? 16 : nMessage == 0x99 ? 15 : 16);
            a[0] = nType;
            a[1] = nGuid;
            a[5] = nSkill;
            return Msg(nMessage, a);
        };
        for (int nMessage : {0x4c, 0x4d}) {
            Case("a player casts what only monsters can", eRole, [&] { Player(); Refused(Casts(nMessage, UNIT_PLAYER, 77, kNoPlayersSkill), "scmd.skill"); });
            Case("a player casts a skill without a movement", eRole, [&] { Player(); Refused(Casts(nMessage, UNIT_PLAYER, 77, kNoPlayersSkill + 1), "scmd.skill"); });
        }
        for (int nMessage : {0x99, 0x9a}) {
            Case("an item's skill that also moves its player, as only monsters can", eRole, [&] {
                Player();
                D2Common::ITEMS::Items::sgptDataTable->pTxtSkills[kNoPlayersSkill].aFlagBytes[4] = 4;
                Refused(Casts(nMessage, UNIT_PLAYER, 77, kNoPlayersSkill), "scmd.skill");
            });
        }
        for (int nMessage : {0x4c, 0x4d, 0x99, 0x9a}) {
            Case("the casts of an honest host", eRole, [&] {
                Player();
                Holds(Casts(nMessage, UNIT_PLAYER, 77, 32), "a player's skill");
                Holds(Casts(nMessage, UNIT_MONSTER, kGuid, kNoPlayersSkill), "a monster's skill");
                Check(nMessage < 0x99 || HostMessages::Accepts(Casts(nMessage, UNIT_PLAYER, 77, kNoPlayersSkill).data()), "an item's skill, which moves nobody, is refused");
            });
        }
        Case("a shrine with the number of the player who used it", eRole, [&] {
            const auto Shrine = [&Msg](uint8_t nGuid, int nPlayer) {
                std::vector<uint8_t> a(16);
                a[0] = UNIT_OBJECT;
                a[1] = nGuid;
                memcpy(&a[5], &nPlayer, 4);
                return Msg(0x4d, a);
            };
            D2UnitStrc* pShrine = MakeItem();
            pShrine->eUnitType = UNIT_OBJECT;
            CUnit::ServerSideUnitHashTables[UNIT_OBJECT][100] = pShrine;
            for (int nPlayer : {0, 357, 358, 1038, 1039, 0x12345678, -2}) {
                Holds(Shrine(100, nPlayer), "one that is here");
                Holds(Shrine(101, nPlayer), "one that isn't here");
            }
        });
        Case("the end of a talk that was none", eRole, [&] { Holds(Msg(0x62, {UNIT_COUNT, 0, 0, 0, 0, 0}), "it"); });
        const auto Level = [&Msg](int nMessage, int32_t n) {
            std::vector<uint8_t> a = nMessage == 0x20 ? std::vector<uint8_t>{77, 0, 0, 0, UNITSTAT_level} : nMessage >= 0x9e ? std::vector<uint8_t>{UNITSTAT_level, kGuid, 0, 0, 0} : std::vector<uint8_t>{UNITSTAT_level};
            const int nBytes = nMessage == 0x1d || nMessage == 0x9e || nMessage == 0xa1 ? 1 : nMessage == 0x1e || nMessage == 0x9f || nMessage == 0xa2 ? 2 : 4;
            for (int i = 0; i < nBytes; i++) {
                a.push_back((uint8_t)(n >> 8 * i));
            }
            return Msg(nMessage, a);
        };
        for (int nMessage : {0x1d, 0x1e, 0x1f, 0x20, 0x9e, 0x9f, 0xa0, 0xa1, 0xa2}) {
            char szName[40];
            snprintf(szName, sizeof(szName), "0x%02X with a level past the table", nMessage);
            Case(szName, eRole, [&] { Player(); Refused(Level(nMessage, kMaxLevel + 1), "scmd.level_stat"); });
            Case("the highest level", eRole, [&] { Player(); Holds(Level(nMessage, kMaxLevel), "it"); });
        }
        for (int nMessage : {0x1f, 0x20, 0xa0}) {
            Case("a level below none", eRole, [&] { Player(); Refused(Level(nMessage, (int32_t)0x80000000), "scmd.level_stat"); });
        }
        Case("levels that add up past the table", eRole, [&] {
            StatsEx::SetUnitStat(g_pMonster, UNITSTAT_level, kMaxLevel - 1, 0);
            Holds(Level(0xa1, 1), "one more level");
            Refused(Level(0xa1, 2), "scmd.level_stat");
        });
        const auto QuestSound = [&Msg](uint8_t nQuest, uint16_t nSound) { return Msg(0x5d, {nQuest, 0x10, 0, (uint8_t)nSound, (uint8_t)(nSound >> 8)}); };
        Case("0x5D with a sound past the table", eRole, [&] { Refused(QuestSound(0x21, kSounds), "scmd.sound"); });
        Case("0x5D with sounds of an honest host", eRole, [&] {
            Holds(QuestSound(0x21, kSounds - 1), "the last sound");
            Holds(QuestSound(0x21, 0), "no sound");
            Holds(QuestSound(0x20, kSounds), "a number that is no sound");
        });
        Case("a stopped world isn't stepped", eRole, [&] {
            Player();
            Refused(Msg(0x61, {8}), "scmd.cutscene");
            HostMessages::StepWorld([] { s_bAfter = true; });
            Check(!s_bAfter, "it is");
        });
        const auto OnItem = [](int nSetFunc) {
            CUnit::ServerSideUnitHashTables[UNIT_ITEM][100] = MakeItem();
            D2Common::ITEMS::Items::sgptDataTable->pTxtStates[kState].setfunc = (short)nSetFunc;
        };
        for (int nSetFunc = 1; nSetFunc < 20; nSetFunc++) {
            Case(("a state with the setfunc " + std::to_string(nSetFunc) + " on an item").c_str(), eRole, [&] { OnItem(nSetFunc); Refused(Msg(0xa7, {UNIT_ITEM, 100, 0, 0, 0, kState}), "scmd.state"); });
        }
        Case("0xA8 with a state's function on an item", eRole, [&] {
            OnItem(18);
            Refused(Bits({0xa8, UNIT_ITEM, 100, 0, 0, 0, 0, kState}).Put(0x1ff, 9).Done(6), "scmd.state");
        });
        Case("a state that changes the look, on an item", eRole, [&] {
            OnItem(0);
            Holds(Msg(0xa7, {UNIT_ITEM, 100, 0, 0, 0, kState}), "a plain state on an item");
            D2Common::ITEMS::Items::sgptDataTable->pTxtStates[kState].aFlagBytes[0] = 8;
            Refused(Msg(0xa9, {UNIT_ITEM, 100, 0, 0, 0, kState}), "scmd.state");
        });
        Case("states on an object", eRole, [&] {
            D2UnitStrc* pObject = MakeItem();
            pObject->eUnitType = UNIT_OBJECT;
            CUnit::ServerSideUnitHashTables[UNIT_OBJECT][100] = pObject;
            Refused(Msg(0xa7, {UNIT_OBJECT, 100, 0, 0, 0, kState}), "scmd.unit_type");
        });
        Case("0x09 of something that is no warp", eRole, [&] { Refused(Msg(0x09, {UNIT_OBJECT, 5, 0, 0, 0, 1, 9, 0, 9, 0}), "scmd.unit_type"); });
        Case("new units with the id that means none", eRole, [&] {
            const std::vector<uint8_t> aWarp = Msg(0x09, {UNIT_WARP, 0xff, 0xff, 0xff, 0xff, 1, 9, 0, 9, 0});
            Refused(aWarp, "scmd.guid");
        });
        Case("0x5B with the id that means none", eRole, [&] {
            std::vector<uint8_t> a(36);
            a[0] = 37;
            memset(&a[2], 0xff, 4);
            Refused(Msg(0x5b, a), "scmd.guid");
        });
        Case("0x5C with the id that means none", eRole, [&] { Refused(Msg(0x5c, {0xff, 0xff, 0xff, 0xff}), "scmd.guid"); });
        const auto ItemMessage = [](int nMessage, uint8_t nAction, uint8_t nOwnerType, uint8_t nOwner, uint8_t nMode, uint8_t nBodyLoc, bool bRuneword = false) {
            std::vector<uint8_t> a = {(uint8_t)nMessage, nAction, 0, 7, 100, 0, 0, 0};
            if (nMessage == 0x9d) {
                a.insert(a.end(), {nOwnerType, nOwner, 0, 0, 0});
            }
            uint32_t nCode;
            memcpy(&nCode, "swo ", 4);
            Bits t(a);
            t.Put(ITEMFLAG_IDENTIFIED | (bRuneword ? ITEMFLAG_RUNEWORD : 0), 32).Put(100, 10).Put(nMode, 3).Put(nBodyLoc, 4).Put(1, 4).Put(2, 4).Put(1, 3).Put(nCode, 32).Put(0, 3).Put(5, 7);
            t.Put(QUALITY_NORMAL, 4).Put(0, 2);
            if (bRuneword) {
                t.Put(7, 16);
            }
            t.Put(20, 8).Put(20, 8).Put(0x1ff, 9);
            return (bRuneword ? t.Put(0x1ff, 9) : t).Done(2);
        };
        const auto WithInventory = [&Player] {
            Player();
            CUnit::pPlayerUnit->pInventory = D2Common::INVENTORY::Inventory::CreatePlayerInventory(nullptr, CUnit::pPlayerUnit);
        };
        Case("an item worn past the body's places", eRole, [&] {
            WithInventory();
            Holds(ItemMessage(0x9d, 6, UNIT_PLAYER, 77, 1, 12), "the last place");
            Refused(ItemMessage(0x9d, 6, UNIT_PLAYER, 77, 1, 13), "item.place");
        });
        Case("an item here becomes a rune word without a name", eRole, [&] {
            WithInventory();
            std::vector<uint16_t> aSpeech(101, 'a');
            aSpeech.push_back(0);
            g_pwszText = aSpeech.data();
            g_nTextOf = 0;
            const std::vector<uint8_t> a = ItemMessage(0x9c, 4, 0, 0, 0, 0, true);
            Holds(a, "a new one");
            D2UnitStrc* pItem = CUnit::ServerSideUnitHashTables[UNIT_ITEM][100] = MakeItem();
            pItem->pUnitData.pUnitDataItem->wMagicPrefix[0] = 7;
            Holds(a, "one with a name");
            pItem->pUnitData.pUnitDataItem->wMagicPrefix[0] = 0;
            Refused(a, "item.runeword");
        });
        Case("an item put into itself", eRole, [&] { WithInventory(); Refused(ItemMessage(0x9d, 0x13, UNIT_ITEM, 100, 6, 0), "item.owner"); });
        Case("an item that holds others, put into one", eRole, [&] {
            WithInventory();
            D2UnitStrc* pItem = MakeItem();
            CUnit::ServerSideUnitHashTables[UNIT_ITEM][100] = pItem;
            Holds(ItemMessage(0x9d, 0x13, UNIT_ITEM, 90, 6, 0), "an empty one");
            pItem->pInventory = D2Common::INVENTORY::Inventory::CreatePlayerInventory(nullptr, pItem);
            pItem->pInventory->pFirstItem = MakeItem();
            Refused(ItemMessage(0x9d, 0x13, UNIT_ITEM, 90, 6, 0), "item.owner");
        });
        Case("0x7B with the first skill past the table", eRole, [&] {
            Holds(Msg(0x7b, {15, kSkills - 1, 0, 0, 0, 0, 0, 0}), "the last skill on the last key");
            Refused(Msg(0x7b, {15, kSkills, 0, 0, 0, 0, 0, 0}), "scmd.hotkey");
        });
        Case("0x7B with a seventeenth key", eRole, [&] { Refused(Msg(0x7b, {16, 1, 0, 0, 0, 0, 0, 0}), "scmd.hotkey"); });
        Case("0x60 of an object that is no portal", eRole, [&] {
            Player();
            D2UnitStrc* pObject = MakeItem();
            pObject->eUnitType = UNIT_OBJECT;
            CUnit::ServerSideUnitHashTables[UNIT_OBJECT][100] = pObject;
            for (int nClass : {0x3b, 0x3c}) {
                pObject->nClassId = nClass;
                Holds(Msg(0x60, {0, 0, 100, 0, 0, 0}), "a portal");
            }
            pObject->nClassId = 0x3a;
            Refused(Msg(0x60, {0, 0, 100, 0, 0, 0}), "scmd.portal");
        });
        Case("0x58 empties the hand and the pointer", eRole, [&] {
            WithInventory();
            D2UnitStrc* pItem = MakeItem();
            D2Client::Cursor::ItemSetItemOnHand(pItem);
            Send(Msg(0x58, {0, 0, 0, 0, 5, 0}));
            Check(!D2Client::Cursor::GetCursorItem(), "the pointer still shows an item");
        });
        Case("0x92 with an item in the hand", eRole, [&] {
            WithInventory();
            D2UnitStrc* pItem = MakeItem();
            D2InventoryStrc* pInventory = CUnit::pPlayerUnit->pInventory;
            pInventory->pCursorItem = pItem;
            pItem->pUnitData.pUnitDataItem->sInvNode.pInventory = pInventory;
            Send(Msg(0x92, {UNIT_PLAYER, 77, 0, 0, 0}));
            Check(!pInventory->pCursorItem && !pItem->pUnitData.pUnitDataItem->sInvNode.pInventory, "the item still names the inventory");
        });
        const auto Light = [&Msg](uint8_t nCycle, uint8_t nTop) { return Msg(0x53, {nCycle, 0, 0, 0, 0, 0, 0, nTop, 0}); };
        Case("0x53 with a time of day that isn't there", eRole, [&] {
            Player();
            Holds(Light(5, 0), "the last one");
            Refused(Light(6, 0), "scmd.environment");
        });
        Case("0x53 with a time before the day's start", eRole, [&] { Player(); Refused(Light(0, 0x80), "scmd.environment"); });
        Case("0x28 of an object", eRole, [&] { Refused(Npc(2), "scmd.unit_type"); });
        const auto At = [](int nMessage, std::initializer_list<std::pair<int, int>> aSet) {
            std::vector<uint8_t> a(48);
            a[0] = (uint8_t)nMessage;
            for (auto [i, n] : aSet) {
                a[i] = (uint8_t)n;
            }
            return a;
        };
        const auto Standing = [](eD2UnitType eType) {
            D2UnitStrc* p = MakeItem();
            p->eUnitType = eType;
            p->pListNext = CUnit::ServerSideUnitHashTables[eType][100];
            CUnit::ServerSideUnitHashTables[eType][100] = p;
        };
        const auto SevenClasses = [] { D2Common::ITEMS::Items::sgptDataTable->nTxtCharStatsSize = 7; };
        const auto WithLevels = [] {
            D2Common::ITEMS::Items::sgptDataTable->nTxtLevelsSize = 137;
            auto* pLevel = Zeroed<D2DrlgLevelStrc>();
            pLevel->eD2LevelId = 2;
            pLevel->pRoomExFirst = Zeroed<D2RoomExStrc>();
            pLevel->pRoomExFirst->sCoords.WorldSize.x = pLevel->pRoomExFirst->sCoords.WorldSize.y = 100;
            auto* pDrlg = Zeroed<D2DrlgStrc>();
            pDrlg->pLevel = pLevel;
            D2Client::GAME::Game::sgpDrlgAct->pDrlg = pDrlg;
        };
        const auto None = [] {};
        const auto Rule = [&](const char* szName, const std::function<void()>& fnBefore, const std::vector<uint8_t>& a, const char* szRule) {
            Case(szName, eRole, [&] { fnBefore(); Refused(a, szRule); });
        };
        Rule("a room before the act", [] { D2Client::GAME::Game::sgpDrlgAct = nullptr; }, At(0x07, {{1, 5}, {3, 5}, {5, 2}}), "scmd.no_act");
        Rule("a room of no level", WithLevels, At(0x07, {{1, 5}, {3, 5}}), "scmd.level");
        Rule("a room of a level past the table", WithLevels, At(0x08, {{1, 5}, {3, 5}, {5, 137}}), "scmd.level");
        Rule("a room of another act's level", WithLevels, At(0x07, {{1, 5}, {3, 5}, {5, 50}}), "scmd.level");
        Rule("a room outside of its level", WithLevels, At(0x07, {{1, 200}, {3, 5}, {5, 2}}), "scmd.room");
        Case("a room of its level", eRole, [&] { WithLevels(); Holds(At(0x07, {{1, 5}, {3, 5}, {5, 2}}), "it"); });
        Rule("an object walks", [&] { Standing(UNIT_OBJECT); }, At(0x0f, {{1, UNIT_OBJECT}, {2, 100}, {6, 3}}), "scmd.unit_type");
        Rule("a player's message that isn't there", Player, At(0x0d, {{1, UNIT_PLAYER}, {2, 77}, {6, 5}}), "scmd.message");
        Rule("a kick of a player who can't", Player, At(0x0d, {{1, UNIT_PLAYER}, {2, 77}, {6, 2}}), "scmd.message");
        Rule("a monster's message past the table", None, At(0x0d, {{1, UNIT_MONSTER}, {2, kGuid}, {6, 30}}), "scmd.message");
        Rule("a monster's cast without a skill", None, At(0x0d, {{1, UNIT_MONSTER}, {2, kGuid}, {6, 0x15}}), "scmd.message");
        Rule("an object's message that isn't there", [&] { Standing(UNIT_OBJECT); }, At(0x0e, {{1, UNIT_OBJECT}, {2, 100}, {6, 1}}), "scmd.message");
        Rule("an item's mode from a message without one", [&] { Standing(UNIT_ITEM); }, At(0x0d, {{1, UNIT_ITEM}, {2, 100}, {6, 2}}), "scmd.message");
        Rule("an item's mode past the last", [&] { Standing(UNIT_ITEM); }, At(0x0e, {{1, UNIT_ITEM}, {2, 100}, {6, 2}, {8, 7}}), "scmd.message");
        Rule("a monster goes to a unit of no type", None, At(0x0e, {{1, UNIT_MONSTER}, {2, kGuid}, {6, 1}, {7, 6}}), "scmd.target_type");
        Rule("0x67 with a message past the table", None, At(0x67, {{1, kGuid}, {5, 30}}), "scmd.message");
        Rule("0x68 to a unit of no type", None, At(0x68, {{1, kGuid}, {5, 1}, {0x0a, 6}}), "scmd.target_type");
        for (int nPath : {4, 10, 14, 17, 0xff}) {
            Rule("a way of walking that isn't there", None, At(0x67, {{1, kGuid}, {5, 1}, {0x0c, nPath}}), "scmd.path_type");
        }
        Rule("an object is moved", [&] { Standing(UNIT_OBJECT); }, At(0x15, {{1, UNIT_OBJECT}, {2, 100}, {6, 5}, {8, 5}}), "scmd.unit_type");
        Rule("a monster is moved out of the world", None, At(0x15, {{1, UNIT_MONSTER}, {2, kGuid}, {6, 5}, {8, 5}, {9, 0x40}}), "scmd.place");
        Rule("more units than one chain may hold", [&] {
            for (int i = 0; i < 512; i++) {
                Standing(UNIT_WARP);
            }
        }, At(0x09, {{1, UNIT_WARP}, {2, 100}, {7, 5}, {9, 5}}), "scmd.units");
        Rule("an item without a player", None, ItemMessage(0x9c, 4, 0, 0, 0, 0), "scmd.no_player");
        Case("an item with the id that means none", eRole, [&] {
            WithInventory();
            std::vector<uint8_t> a = ItemMessage(0x9c, 4, 0, 0, 0, 0);
            memset(&a[4], 0xff, 4);
            Refused(a, "scmd.units");
        });
        Case("an item dropped outside of every room", eRole, [&] {
            WithInventory();
            Holds(ItemMessage(0x9c, 0, 0, 0, 0, 0), "one inside");
            D2Client::GAME::Game::sgpDrlgAct->pRoom->sCoords.dwXSize = 0;
            Refused(ItemMessage(0x9c, 0, 0, 0, 0, 0), "item.place");
        });
        Rule("an item read anew that isn't there", WithInventory, ItemMessage(0x9c, 10, 0, 0, 0, 0), "item.code");
        Rule("an item an object owns", WithInventory, ItemMessage(0x9d, 6, UNIT_OBJECT, 77, 1, 1), "item.owner");
        Rule("0xA8 of a state past the table", None, Bits({0xa8, UNIT_MONSTER, kGuid, 0, 0, 0, 0, kStates}).Put(0x1ff, 9).Done(6), "scmd.state");
        const auto Talks = At(0x28, {{1, UNIT_MONSTER}, {2, kGuid}});
        Rule("0x28 without a player", None, Talks, "scmd.no_player");
        Rule("0x28 with nobody to talk to", WithInventory, Talks, "scmd.npc");
        Rule("0x58 without a player", None, Cube(5), "scmd.no_player");
        Rule("a sixth act", [] { D2Common::ITEMS::Items::sgptDataTable->nTxtLevelsSize = 137; }, At(0x03, {{1, 5}, {6, 1}}), "scmd.act");
        Rule("an act's level past the table", [] { D2Common::ITEMS::Items::sgptDataTable->nTxtLevelsSize = 137; }, At(0x03, {{1, 0}, {6, 137}}), "scmd.act");
        Case("a new act over the open one", eRole, [&] {
            D2Common::ITEMS::Items::sgptDataTable->nTxtLevelsSize = 137;
            const std::vector<uint8_t> aAct = At(0x03, {{1, 0}, {6, 1}});
            D2Client::GAME::Game::ServerLoadingComplete = 0;
            Holds(aAct, "one after the old act's end");
            D2UnitStrc* pMonster = MakeMonster(78);
            Holds(aAct, "one with a unit in no room");
            pMonster->pPath.pDynamicPath->pRoom = D2Client::GAME::Game::sgpDrlgAct->pRoom;
            Check(!HostMessages::Accepts(aAct.data()), "one with a unit still in a room is taken");
            pMonster->pPath.pDynamicPath->pRoom = nullptr;
            D2Client::GAME::Game::ServerLoadingComplete = 1;
            Refused(aAct, "scmd.act_units");
        });
        Rule("an object that wants to talk", None, At(0x8a, {{1, UNIT_OBJECT}, {2, 7}}), "scmd.unit_type");
        Rule("a level's exit that turns", None, At(0x11, {{1, UNIT_WARP}, {2, 7}}), "scmd.unit_type");
        Case("a level's exit goes", eRole, [&] { Holds(At(0x0a, {{1, UNIT_WARP}, {2, 7}}), "it"); });
        Rule("0x40, any flag for any item", None, At(0x40, {{1, 7}, {5, 1}}), "scmd.unused");
        Rule("0x04 without a room", None, At(0x04, {}), "scmd.no_room");
        Rule("0x0B of a second own player", Player, At(0x0b, {{1, UNIT_PLAYER}, {2, 77}}), "scmd.own_player");
        Rule("0x0B of a monster", None, At(0x0b, {{1, UNIT_MONSTER}, {2, kGuid}}), "scmd.unit_type");
        Rule("0x16 with a unit of no type", None, At(0x16, {{1, 13}, {3, 1}, {4, 6}}), "scmd.unit_type");
        Rule("0x16 with an object", [&] { Standing(UNIT_OBJECT); }, At(0x16, {{1, 13}, {3, 1}, {4, UNIT_OBJECT}, {5, 100}}), "scmd.unit_type");
        for (int nMessage : {0x19, 0x1a, 0x1b, 0x1c, 0x1d, 0x1e, 0x1f, 0x53, 0x5f, 0x60, 0x63, 0x74, 0x77, 0x7e}) {
            char szName[40];
            snprintf(szName, sizeof(szName), "0x%02X without a player", nMessage);
            Rule(szName, None, At(nMessage, {}), "scmd.no_player");
        }
        Rule("0x7E of a player in no room", Player, At(0x7e, {}), "scmd.no_player");
        Rule("0x73 without a player", None, At(0x73, {}), "scmd.missile");
        Rule("a missile of a unit of no type", Player, At(0x73, {{0x19, 6}}), "scmd.missile");
        Rule("0x21 with a skill past the table", None, At(0x21, {{1, UNIT_PLAYER}, {7, kSkills}}), "scmd.skill");
        Rule("0x22 of a skill the player hasn't got", Player, At(0x22, {{3, 77}, {7, 5}}), "scmd.skill");
        Rule("0x26 of a unit of no type", None, Msg(0x26, {1, 0, 6, 0, 0, 0, 0, 0, 0, 'a', 0, 'b', 0}), "scmd.unit_type");
        Rule("a cast at a unit of no type", None, At(0x4c, {{1, UNIT_MONSTER}, {2, kGuid}, {6, 1}, {9, 6}}), "scmd.target_type");
        Rule("an object casts at a unit", [&] { Standing(UNIT_OBJECT); }, At(0x4c, {{1, UNIT_OBJECT}, {2, 100}, {6, 1}}), "scmd.unit_type");
        Rule("an item casts at a place", [&] { Standing(UNIT_ITEM); }, At(0x4d, {{1, UNIT_ITEM}, {2, 100}, {6, 1}}), "scmd.unit_type");
        Rule("0x51 of something that is no object", None, At(0x51, {{1, UNIT_MONSTER}, {2, 5}}), "scmd.unit_type");
        for (int i : {8, 9, 10}) {
            Rule("0x57 with a modifier past the table", None, At(0x57, {{i, 44}}), "scmd.monster_mods");
        }
        Rule("the own player made anew", Player, At(0x59, {{1, 77}}), "scmd.own_player");
        Rule("a new player of no class", SevenClasses, At(0x59, {{1, 5}, {5, 7}}), "scmd.class");
        Rule("a joining player of no class", SevenClasses, At(0x5b, {{1, 36}, {3, 5}, {7, 7}}), "scmd.class");
        const auto Filled = [&](const char* szName, const std::vector<uint8_t>& a, const char* szRule) {
            Case(szName, eRole, [&] {
                SevenClasses();
                for (int i = 0; i < 4096 && !HostMessages::Stopped(); i++) {
                    HostMessages::Accepts(a.data());
                }
                Check(!HostMessages::Stopped(), "refused too early");
                Refused(a, szRule);
            });
        };
        Filled("players without an end", At(0x5b, {{1, 36}, {3, 5}}), "scmd.players");
        Filled("pets without an end", At(0x7a, {{1, 1}}), "scmd.pets");
        Filled("hirelings without an end", At(0x81, {}), "scmd.pets");
        Filled("bodies without an end", At(0x8e, {{1, 1}}), "scmd.bodies");
        Rule("0x89 past the last event", None, At(0x89, {{1, 20}}), "scmd.quest");
        Rule("0x93, which no server sends", None, At(0x93, {}), "scmd.skill_tab");
        Rule("0x94 with a skill past the table", None, At(0x94, {{1, 1}, {6, kSkills}}), "scmd.skill");
        Rule("an object with an item's skill", [&] { Standing(UNIT_OBJECT); }, At(0x99, {{1, UNIT_OBJECT}, {2, 100}, {6, 1}}), "scmd.unit_type");
        Rule("an item's skill at a unit of no type", None, At(0x99, {{1, UNIT_MONSTER}, {2, kGuid}, {6, 1}, {9, 6}}), "scmd.target_type");
        Rule("0xA3 of a unit of no type", None, At(0xa3, {{1, 1}, {6, 6}}), "scmd.unit_type");
        Rule("0xA3 at a unit of no type", None, At(0xa3, {{1, 1}, {6, 1}, {0x0b, 6}}), "scmd.unit_type");
        const auto Charging = [] { D2Common::ITEMS::Items::sgptDataTable->pTxtSkills[5].aFlagBytes[0] = 4; };
        Rule("0xA3 with a fourth charge", Charging, At(0xa3, {{1, 4}, {2, 5}, {6, 1}}), "scmd.skill");
        Rule("0xA3 with no charge", Charging, At(0xa3, {{2, 5}, {6, 1}}), "scmd.skill");
        Case("0xA3 as an honest host sends it", eRole, [&] {
            Charging();
            Holds(At(0xa3, {{1, 3}, {2, 5}, {6, 1}}), "the third charge");
            Holds(At(0xa3, {{2, 6}, {6, 1}}), "a skill without charges");
        });
        Rule("0xA3 of an object", [&] { Standing(UNIT_OBJECT); }, At(0xa3, {{1, 1}, {6, UNIT_OBJECT}, {7, 100}}), "scmd.unit_type");
        Rule("0xA5 of an object", [&] { Standing(UNIT_OBJECT); }, At(0xa5, {{1, UNIT_OBJECT}, {2, 100}}), "scmd.unit_type");
        Case("the same messages from an honest host", eRole, [&] {
            Holds(Quests(40, 14), "a quest's last step");
            Holds(Msg(0x5d, {1, 0, 12, 0, 0}), "a quest's alert");
            Holds(Chat(1, 12), "a colour of the font");
            Holds(Chat(5, 200), "a colour nobody uses");
            Holds(Event(7, 9), "a colour of the font for an event");
            int& nObjects = D2Common::DATATBLS::ObjectTbls::nTxtObjectsSize;
            const int nBefore = std::exchange(nObjects, 1);
            Holds(SlainBy(0), "a killer among the objects");
            nObjects = nBefore;
            Holds(Cube(6), "the cube's message 6");
            Holds(Texts(1, 7), "seven texts");
            Holds(Texts(2, 0xff), "an object's text");
            Holds(Npc(6), "the quests alone");
            Holds(Npc(1), "a monster that isn't here");
        });
        Case("0xAC of a monster past the table", eRole, [&] { Refused(NewMonster(kMonsters).Put(1, 4).Put(0, 64).Done(12), "scmd.monster"); });
        Case("0xAC outside of every room", eRole, [&] {
            std::vector<uint8_t> a = Mods(1);
            a[8] = 0xff;
            Refused(a, "scmd.place");
        });
        Case("nothing after a fault", eRole, [&] {
            Refused(Msg(0x61, {8}), "scmd.cutscene");
            Send(StateOn().Put(kStat, 9).Put(77, 8).Put(0x1ff, 9).Done(6));
            Check(HostMessages::Stopped() && StatOf(kStat) == 0, "a message is taken after a fault");
            uint8_t aGreeting[2] = {0xaf, 1};
            SCmd::SCmdConnectionState(aGreeting, 2);
            Send(StateOn().Put(kStat, 9).Put(77, 8).Put(0x1ff, 9).Done(6));
            Check(StatOf(kStat) == 77, "the next connection is refused too");
        });
    }
    Case("a unit of a type past the tables", Role::None, [] {
        for (int nType : {6, 0x7fff, -1}) {
            Check(!CUnit::UnitGetFromId(kGuid, (eD2UnitType)nType), "it is looked up behind them");
        }
    });
    Case("the experience of a level below none", Role::None, [] {
        for (int nLevel : {-1, -2, (int)0x80000000}) {
            Check(D2Common::DATATBLS::DataTbls::ExperienceGetLineLevel(0, nLevel) == kMaxLevel, "read before the table");
        }
    });
    Case("a name of no letters on an item", Role::None, [] {
        uint16_t wszOwner[2] = {'s', 0}, wszName[4] = {'a', 0}, wszBoth[64] = {};
        D2Lang::Unicode::UNISYS::Personalize(wszBoth, wszOwner + 1, wszName, 64, 0);
        Check(wszBoth[0] == '\'' && wszBoth[1] == 's', "the letter before the name is read");
    });
    Case("the way between two points far apart", Role::None, [] {
        const auto Direction = [](int nX, int nY) {
            POINT tVector;
            uint32_t nDirection = 0;
            D2Common::PATH::Path::DrlgPathCalcDirectionVector(&tVector, &nDirection, POINT{0, 0}, POINT{nX, nY});
            return std::array<int, 3>{(int)tVector.x, (int)tVector.y, (int)nDirection};
        };
        Check(Direction(0x1800000, 0x1900000) == Direction(0x1800, 0x1900), "it is read before the table");
        Check(Direction(0x1900000, 0x1800000) == Direction(0x1900, 0x1800), "it is read before the table, the other way round");
        Direction((int)0x90000000, 0x10);
        Direction(0x7fffffff, (int)0x80000000);
    });
    Case("the light of a unit in no room", Role::None, [] {
        CUnit::pPlayerUnit = MakeMonster(99);
        D2UnitStrc* pUnit = MakeMonster(78);
        pUnit->pPath.pDynamicPath->pRoom = nullptr;
        D2LightMapStrc* pLight = D2Client::Draw::LightMap::AllocLightMap(pUnit, 2, 8, 8, 255, 255, 255);
        D2Client::Draw::LightMap::dLightMapUpdate();
        Check(pLight->pPixelMap && !pLight->bPixelMapReady, "its light counts as ready");
    });
    Case("a room's light that pulses for a player in no room", Role::None, [] {
        CUnit::pPlayerUnit = MakeMonster(99);
        CUnit::pPlayerUnit->pPath.pDynamicPath->pRoom = nullptr;
        D2Client::gRoomLightPulse = {};
        D2Client::gRoomLightPulse.bRoomLightPulseActive = 1;
        D2Client::gRoomLightPulse.nTotalDuration = 100;
        D2Client::UpdateRoomLightPulse();
        Check(!D2Client::gRoomLightPulse.bRoomLightPulseActive, "it goes on");
    });
    Case("the direction of a level's exit", Role::None, [] {
        D2UnitStrc* p = MakeItem();
        p->eUnitType = UNIT_WARP;
        Check(!D2Common::Units::GetDirection(p), "it is read behind its path");
    });
    Case("more skills than the pointer's list holds", Role::None, [] {
        auto& t = *D2Common::ITEMS::Items::sgptDataTable;
        t.pTxtSkills[1].skill = 1;
        t.pTxtSkills[1].skilldesc = 0;
        t.pTxtSkills[1].aFlagBytes[3] = 0x40;
        t.nTxtSkillDescSize = 1;
        t.pTxtSkillDesc = Zeroed<D2SkillDescTxt>();
        D2UnitStrc* pPlayer = MakeMonster(99);
        pPlayer->pSkillsList = Zeroed<D2SkillListStrc>();
        for (int i = 0; i < 70; i++) {
            auto* p = Zeroed<D2SkillStrc>();
            p->pRecord = &t.pTxtSkills[1];
            p->nOwnerGUID = -1;
            p->pNext = std::exchange(pPlayer->pSkillsList->pFirstSkill, p);
        }
        for (int nStep : {0x30, -0x30}) {
            std::vector<int> aPlaces;
            g_pDrawnAt = &aPlaces;
            D2Client::UI::SpellSel::DrawSkillGrid(pPlayer, 5000, nStep > 0, 0, 0);
            g_pDrawnAt = nullptr;
            Check(aPlaces.size() == 70, "not every one is drawn");
            for (size_t i = 1; i < aPlaces.size(); i++) {
                Check(aPlaces[i] == aPlaces[i - 1] + nStep, "two lie on each other");
            }
        }
    });
    Case("an item's name without its first word", Role::None, [] {
        struct { uint16_t wszBefore[4], wszText[16]; } tName = {{}, {'%', '0', ' ', 'a', 0}};
        uint16_t wszNone[1] = {};
        D2Client::_SkillHelpers::InvSubstituteFormatToken(tName.wszText, 0, wszNone);
        Check(tName.wszText[0] == ' ' && tName.wszText[1] == 'a' && !tName.wszText[2], "the rest is not what was there");
    });
    Case("a click into the hire list whose menu is gone", Role::None, [] { Check(!D2Client::UI::npcmenu::Merc::ShowMercResurrectDialog(), "it hires"); });
    Case("a second dialog", Role::None, [] {
        namespace Dialog = D2Client::UI::Dialog;
        hwndD2GFX_Window = (HWND)1;
        Dialog::gnDialogCounter_b = 1;
        auto* p = Dialog::AllocDialogStrc(0, 0, [] { return 0; }, nullptr, 0, 0, 1, 0, 0, 0, 1);
        Check(!p, "it opens");
        uint16_t wszLine[] = {'a', 0};
        Dialog::SetHighlightStyle(nullptr, 1);
        Dialog::AddStringData(nullptr, wszLine, 15, 0, 0, 1, nullptr, 0);
        Dialog::SetSelectedLine(nullptr, 1);
        Dialog::FreeDialogStrc(nullptr);
        Check(Dialog::gnDialogCounter_b == 1, "it ends the first");
        Dialog::gnDialogCounter_b = 0;
    });
    Case("a dialog still open at the game's end", Role::None, [] {
        hwndD2GFX_Window = (HWND)1;
        D2Client::UI::Dialog::gnDialogCounter_b = 1;
        D2Client::UI::Dialog::ShutdownSystem();
        Check(!D2Client::UI::Dialog::gnDialogCounter_b, "the next game's first one counts as the second");
    });
    Case("the message log over an open dialog", Role::None, [] {
        D2Client::UI::Dialog::gnDialogCounter_b = 1;
        D2Client::UI::Draw::GFX_bShowUIFlag.MessageLog = 1;
        D2Client::UI::Text::OpenMessageLogDialog();
        Check(!D2Client::UI::ui::GetUIFlag(UI_MSGLOG), "it counts as open");
    });
    Case("blood of something without a way", Role::None, [] {
        auto& t = *D2Common::ITEMS::Items::sgptDataTable;
        t.pTxtMonStatsEx->byBleed = 1;
        D2UnitStrc* p = MakeItem();
        p->eUnitType = UNIT_OBJECT;
        D2Client::UNIT::Monster::SpawnBloodParticles(p, 1, 0);
    });
    ItemCases();
    NetCases();
    printf("%d failure(s)\n", g_nFailures);
    fflush(stdout);
    return g_nFailures ? 1 : 0;
}

// ---- a recording played to the whole game ----

// The game's own main (Source/Game/Main.cpp), built as D2GameMain.
int D2GameMain(int argc, char** argv);

namespace {

struct Recorded {
    uint32_t nMs;
    std::vector<uint8_t> a;
};

struct Playing {
    std::vector<Recorded> aAll;
    size_t nNext = 0;
    double fSpeed = 1;
    int nPercent = 0;  // of the messages that are changed on the way
    std::mt19937 tRandom;
    uint32_t nStart = 0;
    int nChanged = 0, nMadeUp = 0, nEnd = 0;
    std::atomic<uint32_t> nAsked{0};  // when the game last asked for a message
    std::vector<std::array<uint8_t, 5>> aUnits;  // type and id of units the recording names
    std::map<std::string, int> aFaults;
    std::vector<std::string> aLast;
    bool bInserts = false, bOver = false, bLastWord = false;
    std::vector<std::vector<uint8_t>> aNow;  // the rest of an act
    double fClock = 0;                       // the recording's, in ms
    uint32_t nClockStep = 0, nClockMs = 0;
} g_tPlaying;

uint32_t RealMs() {
    timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (uint32_t)(t.tv_sec * 1000 + t.tv_nsec / 1000000);
}

std::string Hex(const std::vector<uint8_t>& a) {
    std::string s;
    char sz[4];
    for (uint8_t n : a) {
        snprintf(sz, sizeof(sz), "%02x", n);
        s += sz;
    }
    return s;
}

void PrintLast() {
    fprintf(stderr, "the last messages:\n");
    for (const std::string& s : g_tPlaying.aLast) {
        fprintf(stderr, "    %s\n", s.c_str());
    }
    fflush(stderr);
}

void NoteFault(const std::vector<uint8_t>& a) {
    if (g_sFault.empty()) {
        return;
    }
    auto& t = g_tPlaying;
    char sz[8];
    snprintf(sz, sizeof(sz), "%02x ", a[0]);
    if (!t.aFaults[sz + g_sFault]++) {
        printf("fault %s at %s\n", g_sFault.c_str(), Hex(a).c_str());
        fflush(stdout);
    }
    if (t.bInserts && (t.bLastWord || g_sFault == "scmd.halt")) {
        t.bOver = true;  // the game goes its own way out, as it does for a player
        return;
    }
    g_sFault.clear();
    uint8_t aGreeting[2] = {0xaf, 1};
    SCmd::SCmdConnectionState(aGreeting, 2);
}

// Only what the gate's filter lets through reaches the client.
bool Allowed(const std::vector<uint8_t>& a) {
    static const uint8_t s_aGreeting[] = {0xaf, 1};
    static const bool s_bReady = (Fog::Source::SSComp::CompressBuildHuffmanDecodeTable(Fog::Source::SSComp::gabHuffmanCodeLengths), true);
    (void)s_bReady;
    std::vector<uint8_t> aIn = a, aOut(2048);
    const uint32_t n = Fog::Src::D2Net::CompressPacket((char*)aOut.data() + 2, 2040, (char*)aIn.data(), (uint32_t)aIn.size());
    const size_t nFrame = n + 1 < 0xf0 ? n + 1 : n + 2;
    uint8_t* pFrame = aOut.data() + 2 - (nFrame - n);
    if (nFrame - n == 1) {
        pFrame[0] = (uint8_t)nFrame;
    } else {
        pFrame[0] = (uint8_t)(0xf0 | nFrame >> 8);
        pFrame[1] = (uint8_t)nFrame;
    }
    Win32Posix::Wifi::ServerStream tStream;
    const auto Nothing = [](const uint8_t*, size_t) {};
    return a[0] == 0xaf || a[0] == 0xb0 || (tStream.Take(s_aGreeting, 2, Nothing) && tStream.Take(pFrame, nFrame, Nothing));
}

}  // namespace

#include "ServerMessagesHunt.h"

namespace {

std::vector<uint8_t> Changed(const std::vector<uint8_t>& a) {
    auto& t = g_tPlaying;
    static const uint8_t s_aEdges[] = {0, 1, 5, 6, 0x7f, 0x80, 0xfe, 0xff};
    for (int nTry = 0; nTry < 8 && a.size() > 1; nTry++) {
        std::vector<uint8_t> b = a;
        for (int n = 1 + (int)(t.tRandom() % 3); n; n--) {
            uint8_t& nByte = b[1 + t.tRandom() % (b.size() - 1)];
            switch (t.tRandom() % 3) {
                case 0: nByte = (uint8_t)t.tRandom(); break;
                case 1: nByte = s_aEdges[t.tRandom() % sizeof(s_aEdges)]; break;
                case 2: nByte ^= (uint8_t)(1u << t.tRandom() % 8); break;
            }
        }
        if (b != a && Allowed(b)) {
            return b;
        }
    }
    return a;
}

// A message of any number the filter knows, at random, about units that are there.
std::vector<uint8_t> MadeUp() {
    auto& t = g_tPlaying;
    for (int nTry = 0; nTry < 50; nTry++) {
        std::vector<uint8_t> a(512);
        const bool bSmall = t.tRandom() % 2;
        for (uint8_t& n : a) {
            n = (uint8_t)(bSmall ? t.tRandom() % 12 : t.tRandom());
        }
        a[0] = (uint8_t)(t.tRandom() % 0xaf);
        if (!t.aUnits.empty()) {
            const auto& tUnit = t.aUnits[t.tRandom() % t.aUnits.size()];
            const bool bTyped = t.tRandom() % 3 != 0;
            memcpy(&a[1], tUnit.data() + !bTyped, bTyped ? 5 : 4);
        }
        int nSize = 0;
        D2Net::Game::Server::GetIncomingPacketSizeFromTableAndVariableSize((char*)a.data(), 512, &nSize);
        if (nSize > 1 && nSize < 512) {
            a.resize((size_t)nSize);
            if (Allowed(a)) {
                return a;
            }
        }
    }
    return {};
}

std::atomic<bool> g_bGoodbye{false};
pthread_t g_hGame;

int Summary() {
    auto& t = g_tPlaying;
    printf("played %zu of %zu messages, %d changed, %d made up, %u sequences, %u steps\n", t.nNext, t.aAll.size(), t.nChanged, t.nMadeUp, hunt::g_t.nSequences, g_nSteps.load());
    int nFaults = 0;
    for (const auto& [sWhat, n] : t.aFaults) {
        printf("  %6d  %s\n", n, sWhat.c_str());
        nFaults += n;
    }
    return nFaults;
}

// A game that no longer asks for messages has ended, or never comes back from one.
void Watch() {
    auto& t = g_tPlaying;
    for (;;) {
        std::this_thread::sleep_for(std::chrono::seconds(1));
        if (!t.nAsked || RealMs() - t.nAsked < (t.bOver ? 5000 : 12000)) {
            continue;
        }
        const int nFaults = Summary();
        if (t.bOver) {
            printf("ended after a fault\n");
            fflush(nullptr);
            _exit(0);
        }
        printf("no message asked for in 12 s, last fault '%s'\n", g_sFault.c_str());
        fflush(nullptr);
        if (hunt::g_t.fSeconds > 0 && g_bGoodbye) {
            _exit(0);
        }
        const bool bFault = nFaults || !g_sFault.empty();
        if ((hunt::g_t.fSeconds > 0 ? g_sFault.empty() : !bFault) && t.nNext + 4 > t.aAll.size()) {
            _exit(0);  // a recording ends with the host's own goodbye
        }
        PrintLast();
        fflush(nullptr);
        pthread_kill(g_hGame, SIGQUIT);  // a frozen game says where it stands
        std::this_thread::sleep_for(std::chrono::seconds(3));
        _exit(bFault ? 5 : 6);
    }
}

uint32_t Give(char* pBytes, const std::vector<uint8_t>& a, const char* szWhat, std::vector<uint8_t>* pBefore) {
    auto& t = g_tPlaying;
    t.aLast.push_back(szWhat + Hex(a));
    if (t.aLast.size() > 60) {
        t.aLast.erase(t.aLast.begin());
    }
    g_bGoodbye = g_bGoodbye || hunt::IsGoodbye(a[0]);
    *pBefore = a;
    memset(pBytes, 0, 512);
    memcpy(pBytes, a.data(), a.size());
    return (uint32_t)a.size();
}

// While the world is stepped its steps are the clock, so that a seed gives the same game again.
void MoveClock() {
    auto& t = g_tPlaying;
    const uint32_t nMs = GetTickCount(), nStep = g_nSteps;
    if (t.bInserts && D2Client::GAME::Game::ServerLoadingComplete) {
        t.fClock += (nStep - t.nClockStep) * 40 * t.fSpeed;
    } else {
        t.fClock += (nMs - t.nClockMs) * t.fSpeed;
    }
    t.nClockMs = nMs;
    t.nClockStep = nStep;
}

void Play(const hunt::Act& tAct) {
    auto& t = g_tPlaying;
    t.bLastWord = false;
    for (const std::string& s : tAct.aParts) {
        int a = 0, b = 0;
        const HWND hWnd = D2gfx::D2GFX::GetHwnd();
        if (s == "end") {
            t.bLastWord = true;
        } else if (sscanf(s.c_str(), "ui %d %d", &a, &b) == 2) {
            if (D2Client::UI::Dialog::gnDialogCounter_b) {
                continue;  // an open dialog takes the keys
            }
            D2Client::UI::ui::SetUIFlag((eD2UIvars)a, (eD2UIvarsSetType)b, 0);
        } else if (s == "hire") {
            D2Client::UI::npcmenu::BuildMercHireMenu();
        } else if (sscanf(s.c_str(), "key %d", &a) == 1) {
            PostMessageA(hWnd, 0x100, (WPARAM)a, 0);
            PostMessageA(hWnd, 0x101, (WPARAM)a, 0);
        } else if (sscanf(s.c_str(), "mouse %d %d", &a, &b) == 2) {
            PostMessageA(hWnd, 0x200, 0, MAKELPARAM(a, b));
        } else if (sscanf(s.c_str(), "click %d %d", &a, &b) == 2) {
            PostMessageA(hWnd, 0x201, 0, MAKELPARAM(a, b));
            PostMessageA(hWnd, 0x202, 0, MAKELPARAM(a, b));
        } else if (sscanf(s.c_str(), "right %d %d", &a, &b) == 2) {
            PostMessageA(hWnd, 0x204, 0, MAKELPARAM(a, b));
            PostMessageA(hWnd, 0x205, 0, MAKELPARAM(a, b));
        } else {
            std::vector<uint8_t> aBytes;
            for (size_t i = 0; i + 1 < s.size(); i += 2) {
                aBytes.push_back((uint8_t)strtoul(s.substr(i, 2).c_str(), nullptr, 16));
            }
            t.aNow.push_back(aBytes);
        }
    }
}

// What the hunt or a file puts between the recorded messages now.
bool Insert() {
    auto& t = g_tPlaying;
    auto& h = hunt::g_t;
    const bool bPlaying = D2Client::GAME::Game::ServerLoadingComplete && CUnit::pPlayerUnit;
    if (h.nNext < h.aInserted.size()) {
        const hunt::Act& tAct = h.aInserted[h.nNext];
        if (tAct.cAt == '@' ? t.nNext >= tAct.nAt : bPlaying && g_nSteps >= tAct.nAt) {
            h.nNext++;
            Play(tAct);
            return true;
        }
    }
    if (h.fSeconds == 0 || !bPlaying || g_nSteps < h.nNextStep) {
        return false;
    }
    if (h.aTableSizes.empty()) {
        hunt::ReadTableSizes();
        hunt::g_bFast = true;
    }
    const hunt::Act tAct = hunt::Sequence(g_nSteps);
    h.nNextStep = g_nSteps + 1 + hunt::Below(2);
    h.nSequences++;
    hunt::WriteDown(tAct);
    Play(tAct);
    return true;
}

uint32_t NextRecorded(char* pBytes, bool bFrom0xAF) {
    auto& t = g_tPlaying;
    static std::vector<uint8_t> s_aBefore;
    if (!t.nStart) {
        t.nStart = RealMs();
        t.nClockMs = GetTickCount();
    }
    if (t.bOver) {
        return (uint32_t)-1;
    }
    if (!bFrom0xAF) {
        t.nAsked = RealMs();  // the greeting is the menu's
        g_eRole = Role::Guest;
    }
    static bool s_bBroken = false;
    if (t.bInserts && !s_bBroken && !s_aBefore.empty() && D2Client::GAME::Game::ServerLoadingComplete) {
        const std::string sWhat = hunt::BrokenItem();
        if (!sWhat.empty()) {
            s_bBroken = true;
            printf("broken after %s: %s\n", Hex(s_aBefore).c_str(), sWhat.c_str());
            fflush(stdout);
        }
    }
    if (!s_aBefore.empty()) {
        NoteFault(s_aBefore);
        if (t.bOver) {
            return (uint32_t)-1;
        }
    }
    MoveClock();
    const bool bHunts = hunt::g_t.fSeconds > 0;
    if (bHunts && RealMs() - t.nStart > hunt::g_t.fSeconds * 1000) {
        Summary();
        fflush(nullptr);
        _exit(0);
    }
    if (t.bInserts && !bFrom0xAF) {
        if (t.aNow.empty()) {
            Insert();
        }
        if (!t.aNow.empty()) {
            const std::vector<uint8_t> a = t.aNow.front();
            t.aNow.erase(t.aNow.begin());
            return Give(pBytes, a, "inserted ", &s_aBefore);
        }
    }
    const bool bStays = bHunts || hunt::g_t.nNext < hunt::g_t.aInserted.size();
    while (bStays && t.nNext < t.aAll.size() && t.nNext > 40 && (t.aAll[t.nNext].a[0] == 5 || t.aAll[t.nNext].a[0] == 6 || t.aAll[t.nNext].a[0] == 0xb0)) {
        t.nNext++;  // the host stays
    }
    if (t.nNext == t.aAll.size()) {
        if (bStays) {
            return (uint32_t)-1;
        }
        if (!t.nEnd) {
            t.nEnd = (int)RealMs();
        } else if (RealMs() - (uint32_t)t.nEnd > 3000) {
            const int nFaults = Summary();
            fflush(nullptr);
            _exit(t.nPercent == 0 && nFaults ? 1 : 0);
        }
        return (uint32_t)-1;
    }
    const Recorded& r = t.aAll[t.nNext];
    static bool s_bMenuGreeted;
    if (bFrom0xAF && t.nNext == 0 && !s_bMenuGreeted) {
        s_bMenuGreeted = true;  // the menu looks for a greeting, and the game waits for one again
        memcpy(pBytes, r.a.data(), r.a.size());
        return (uint32_t)r.a.size();
    }
    static bool s_bMadeUp;
    if (!bFrom0xAF && t.nPercent && t.nNext > 40 && !s_bMadeUp && (int)(t.tRandom() % 100) < t.nPercent) {
        const std::vector<uint8_t> a = MadeUp();
        if (!a.empty()) {
            s_bMadeUp = true;
            t.nMadeUp++;
            return Give(pBytes, a, "made up ", &s_aBefore);
        }
    }
    s_bMadeUp = false;
    if ((r.a[0] >= 0xaf) != bFrom0xAF || t.fClock < r.nMs) {
        return (uint32_t)-1;
    }
    std::vector<uint8_t> a = r.a;
    // The way into the game stays honest.
    if (t.nPercent && t.nNext > 40 && (int)(t.tRandom() % 100) < t.nPercent) {
        a = Changed(a);
        t.nChanged += a != r.a;
    }
    t.nNext++;
    return Give(pBytes, a, a != r.a ? "changed " : "        ", &s_aBefore);
}

uint32_t Record(const char* pBytes, uint32_t nSize) {
    static FILE* s_pFile = g_szRecord ? fopen(g_szRecord, "wb") : nullptr;
    static uint32_t s_nStart = 0;
    if (s_pFile && nSize != (uint32_t)-1 && nSize) {
        s_nStart = s_nStart ? s_nStart : RealMs();
        const uint32_t nMs = RealMs() - s_nStart;
        const uint16_t nShort = (uint16_t)nSize;
        fwrite(&nMs, 4, 1, s_pFile);
        fwrite(&nShort, 2, 1, s_pFile);
        fwrite(pBytes, 1, nSize, s_pFile);
        fflush(s_pFile);
    }
    return nSize;
}

std::vector<Recorded> ReadRecording(const char* szFile) {
    std::vector<Recorded> aAll;
    std::ifstream f(szFile, std::ios::binary);
    Recorded r;
    uint16_t nSize;
    while (f.read((char*)&r.nMs, 4) && f.read((char*)&nSize, 2)) {
        r.a.resize(nSize);
        f.read((char*)r.a.data(), nSize);
        if (r.a[0] != 0xb3) {  // the old saving, which a host in Wi-Fi play doesn't send and the filter doesn't take
            aAll.push_back(r);
        }
    }
    return aAll;
}

// "AT:LENGTH,...", in the recording's ms: what was due in between comes at once at its end.
void Stutter(const char* sz) {
    while (sz && *sz) {
        unsigned nAt = 0, nLength = 0;
        sscanf(sz, "%u:%u", &nAt, &nLength);
        for (Recorded& r : g_tPlaying.aAll) {
            if (r.nMs >= nAt && r.nMs < nAt + nLength) {
                r.nMs = nAt + nLength;
            }
        }
        sz = strchr(sz, ',');
        sz += sz != nullptr;
    }
}

// D2_INSERT: a file with acts to play again. D2_HUNT=SECONDS LOG POOL...: makes acts from the seed and writes them to LOG; POOL are recordings.
void ReadInserts(unsigned nSeed) {
    auto& h = hunt::g_t;
    if (const char* sz = getenv("D2_INSERT")) {
        hunt::Load(sz);
        g_tPlaying.bInserts = true;
        g_tPlaying.bLastWord = true;
        hunt::g_bFast = getenv("D2_INSERT_FAST") != nullptr;
    }
    if (const char* sz = getenv("D2_HUNT")) {
        std::stringstream t(sz);
        std::string s;
        t >> h.fSeconds >> s;
        h.pLog = fopen(s.c_str(), "w");
        h.tRandom.seed(nSeed);
        while (t >> s) {
            for (const Recorded& r : ReadRecording(s.c_str())) {
                if (r.a[0] < h.aPool.size()) {
                    h.aPool[r.a[0]].push_back(r.a);
                }
            }
        }
        g_tPlaying.bInserts = true;
    }
    gpfnWin32PosixClockHook = hunt::Clock;
}

// RECORDING SPEED PERCENT SEED [the game's arguments]; RECORDING holds for each message its time (4 bytes, ms), its size (2) and the message.
int PlayRecording(int argc, char** argv) {
    auto& t = g_tPlaying;
    t.aAll = ReadRecording(argv[1]);
    for (const Recorded& r : t.aAll) {
        const size_t nAt = r.a[0] == 0x9d ? 8 : r.a[0] >= 0x0a && r.a[0] <= 0x11 ? 1 : 0;
        if (nAt || r.a[0] == 0x9c || r.a[0] == 0xac || r.a[0] == 0x51) {
            std::array<uint8_t, 5> tUnit = {};
            const bool bNoType = r.a[0] == 0x9c || r.a[0] == 0xac;
            tUnit[0] = r.a[0] == 0x9c ? UNIT_ITEM : UNIT_MONSTER;
            memcpy(tUnit.data() + bNoType, r.a.data() + (r.a[0] == 0x9c ? 4 : nAt ? nAt : 1), bNoType ? 4 : 5);
            t.aUnits.push_back(tUnit);
        }
    }
    if (t.aAll.empty() || argc < 5) {
        fprintf(stderr, "no recording\n");
        return 2;
    }
    for (const Recorded& tOne : t.aAll) {
        if (!Allowed(tOne.a)) {
            printf("the filter refuses %s\n", Hex(tOne.a).c_str());
        }
    }
    t.fSpeed = atof(argv[2]);
    t.nPercent = atoi(argv[3]);
    t.tRandom.seed((unsigned)atoi(argv[4]));
    Stutter(getenv("D2_STUTTER"));
    ReadInserts((unsigned)atoi(argv[4]));
    g_pfnBeforeEnd = PrintLast;
#if __has_feature(address_sanitizer)
    __sanitizer_set_death_callback(PrintLast);
    signal(SIGQUIT, [](int) { __sanitizer_print_stack_trace(); });
#else
    signal(SIGSEGV, [](int) { fprintf(stderr, "crash\n"); PrintLast(); _exit(4); });
#endif
    g_hGame = pthread_self();
    std::thread(Watch).detach();
    argv[4] = argv[0];
    return D2GameMain(argc - 4, argv + 4);
}

}  // namespace

extern "C" {
int32_t __real__ZN5D2Net3SRC6Client11IsConnectedEv();
int32_t __wrap__ZN5D2Net3SRC6Client11IsConnectedEv() {
    auto& t = g_tPlaying;
    if (t.aAll.empty()) {
        return __real__ZN5D2Net3SRC6Client11IsConnectedEv();
    }
    return 1;
}
uint32_t __real__ZN5D2Net3SRC6Client23ExtractPacketSizeTo0xAEEPcj(char* pBytes, uint32_t nSize);
uint32_t __wrap__ZN5D2Net3SRC6Client23ExtractPacketSizeTo0xAEEPcj(char* pBytes, uint32_t nSize) {
    return !g_tPlaying.aAll.empty() ? NextRecorded(pBytes, false) : Record(pBytes, __real__ZN5D2Net3SRC6Client23ExtractPacketSizeTo0xAEEPcj(pBytes, nSize));
}
uint32_t __real__ZN5D2Net3SRC6Client25ExtractPacketSizeFrom0xAEEPcj(char* pBytes, uint32_t nSize);
uint32_t __wrap__ZN5D2Net3SRC6Client25ExtractPacketSizeFrom0xAEEPcj(char* pBytes, uint32_t nSize) {
    return !g_tPlaying.aAll.empty() ? NextRecorded(pBytes, true) : Record(pBytes, __real__ZN5D2Net3SRC6Client25ExtractPacketSizeFrom0xAEEPcj(pBytes, nSize));
}
}

#if D2_SERVER_MESSAGES_FUZZ
// The first byte chooses: an item, or a message with a bit stream, or the look at any message.
extern "C" int LLVMFuzzerTestOneInput(const uint8_t* pData, size_t nSize) {
    static const bool s_bReady = [] {
        Fog::Memory::InitMemoryManagers(nullptr);
        Fog::Memory::SetPoolIdForMemoryManager(nullptr, 1);
        MakeTables();
        g_eRole = Role::Guest;
        return true;
    }();
    if (!s_bReady || nSize < 2 || nSize > 260) {
        return 0;
    }
    if (pData[0] % 4 == 0) {
        const std::vector<uint8_t> a(pData + 1, pData + nSize);
        const char* szRule;
        if (!ReadsTheSame(a.data(), a.size(), &szRule)) {
            abort();
        }
        return 0;
    }
    std::vector<uint8_t> a(512);
    memcpy(a.data(), pData + 1, nSize - 1);
    D2UnitStrc*& pSlot = CUnit::ServerSideUnitHashTables[UNIT_MONSTER][kGuid];
    pSlot = g_pMonster = MakeMonster(kGuid);
    if (pData[0] % 4 == 1) {
        int nMessage = 0;
        D2Net::Game::Server::GetIncomingPacketSizeFromTableAndVariableSize((char*)a.data(), 512, &nMessage);
        std::vector<uint8_t> aExact(a.begin(), a.begin() + std::min(std::max(nMessage, 1), 512));
        if (Allowed(aExact)) {
            HostMessages::Accepts(aExact.data());
        }
    } else {
        static const uint8_t s_aStreams[] = {0xa8, 0xaa, 0xac};
        a[0] = s_aStreams[a[0] % 3];
        const size_t nSizeAt = a[0] == 0xac ? 12 : 6;
        const size_t nLeast = a[0] == 0xac ? 14 : a[0] == 0xaa ? 8 : 10;
        if (a[0] != 0xac) {
            a[1] = UNIT_MONSTER;
            const uint32_t nGuid = kGuid;
            memcpy(a.data() + 2, &nGuid, 4);
        }
        a[nSizeAt] = (uint8_t)std::max(nLeast, std::min<size_t>(nSize - 1, 255));
        std::vector<uint8_t> aExact(a.begin(), a.begin() + a[nSizeAt]);
        SCmd::D2GSPacketHandleTo0xAF((char*)aExact.data(), (uint32_t)aExact.size());
    }
    StatsEx::FreeStatListMemory(g_pMonster);
    free(g_pMonster->pPath.pDynamicPath);
    free(g_pMonster);
    pSlot = nullptr;
    HostMessages::Reset();
    g_sFault.clear();
    return 0;
}
#else
int main(int argc, char** argv) {
    if (g_bReal) {
        return D2GameMain(argc, argv);
    }
    if (argc > 1) {
        return PlayRecording(argc, argv);
    }
    const int nResult = UnitCases();
    _exit(nResult);  // the made-up tables are never freed
}
#endif
