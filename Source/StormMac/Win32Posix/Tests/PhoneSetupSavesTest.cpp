// The characters of PhoneSetup (PhoneSetupSaves.cpp), on made-up saves in a folder of its own.
#if 0
#include "Source/StormMac/Win32Posix/Win32PosixHost.h"
#endif
#if !defined(_WIN32)

#include "Source/D2Headers/D2SaveSize.h"
#include "Source/StormMac/Win32Posix/PhoneSetup.h"

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#include <algorithm>
#include <map>

int PhoneSetupSavesTests();

namespace PhoneSetup {
extern int (*g_pfnSaveFault)();
}

using namespace PhoneSetup;

namespace {

int g_nFailures = 0;

void Check(bool bOk, int nLine, const std::string& sWhat) {
    if (!bOk) {
        printf("FAIL PhoneSetupSavesTest.cpp:%d: %s\n", nLine, sWhat.c_str());
        g_nFailures++;
    }
}
#define CHECK(bCondition) Check((bCondition), __LINE__, #bCondition)
#define CHECK_FOR(bCondition, sFor) Check((bCondition), __LINE__, std::string(#bCondition) + " for " + (sFor))

typedef std::map<std::string, std::string> Files;  // name and contents

std::string g_sRoot;
std::string g_sSaves;
std::string g_sBackups;

// ---- files ----

void WriteFile(const std::string& sPath, const std::string& sData) {
    FILE* p = fopen(sPath.c_str(), "wb");
    if (!p || fwrite(sData.data(), 1, sData.size(), p) != sData.size() || fclose(p) != 0) {
        Check(false, __LINE__, "write " + sPath);
    }
}

std::string ReadFile(const std::string& sPath) {
    std::string sData;
    if (FILE* p = fopen(sPath.c_str(), "rb")) {
        char a[4096];
        for (size_t n; (n = fread(a, 1, sizeof(a), p)) > 0;) {
            sData.append(a, n);
        }
        fclose(p);
    }
    return sData;
}

// Without the lock of StashFile.h, which stays in a Save folder.
std::vector<std::string> Names(const std::string& sDir) {
    std::vector<std::string> as;
    if (DIR* p = opendir(sDir.c_str())) {
        while (struct dirent* pEntry = readdir(p)) {
            std::string s = pEntry->d_name;
            if (s != "." && s != ".." && s != "SharedStash.lock") {
                as.push_back(s);
            }
        }
        closedir(p);
    }
    return as;
}

Files ReadFolder(const std::string& sDir) {
    Files aFiles;
    for (const std::string& s : Names(sDir)) {
        aFiles[s] = ReadFile(sDir + "/" + s);
    }
    return aFiles;
}

void RemoveTree(const std::string& sPath) {
    struct stat t;
    if (lstat(sPath.c_str(), &t) != 0) {
        return;
    }
    if (S_ISDIR(t.st_mode)) {
        for (const std::string& s : Names(sPath)) {
            RemoveTree(sPath + "/" + s);
        }
        unlink((sPath + "/SharedStash.lock").c_str());
        rmdir(sPath.c_str());
    } else {
        unlink(sPath.c_str());
    }
}

void Fresh(const Files& aFiles = {}) {
    RemoveTree(g_sSaves);
    RemoveTree(g_sBackups);
    mkdir(g_sSaves.c_str(), 0755);
    for (const auto& t : aFiles) {
        WriteFile(g_sSaves + "/" + t.first, t.second);
    }
}

// ---- made-up saves ----

void Set(std::string* ps, size_t nAt, uint32_t n, int nBytes) {
    for (int i = 0; i < nBytes; i++) {
        (*ps)[nAt + (size_t)i] = (char)(n >> i * 8 & 0xFF);
    }
}

uint32_t Get(const std::string& s, size_t nAt, int nBytes) {
    uint32_t n = 0;
    for (int i = 0; i < nBytes; i++) {
        n |= (uint32_t)(uint8_t)s[nAt + (size_t)i] << i * 8;
    }
    return n;
}

// A sum that turns left by a bit before each byte.
void Seal(std::string* ps, size_t nSaidSize = 0) {
    Set(ps, 0x08, (uint32_t)(nSaidSize ? nSaidSize : ps->size()), 4);
    Set(ps, 0x0C, 0, 4);
    uint32_t n = 0;
    for (char c : *ps) {
        n = (n << 1 | n >> 31) + (uint8_t)c;
    }
    Set(ps, 0x0C, n, 4);
}

std::string MakeD2s(const std::string& sName, int nClass = 1, int nLevel = 42, uint32_t nStatus = 0x20,
                    size_t nSize = 1000, uint32_t nVersion = 0x60) {
    std::string s(nSize, '\0');
    for (size_t i = 0x14F; i < nSize; i++) {
        s[i] = (char)(i * 37 + (size_t)nLevel);
    }
    Set(&s, 0, 0xAA55AA55, 4);
    Set(&s, 4, nVersion, 4);
    sName.copy(&s[0x14], 16);
    Set(&s, 0x24, nStatus, 4);
    Set(&s, 0x28, (uint32_t)nClass, 1);
    Set(&s, 0x2A, 30, 1);
    Set(&s, 0x2B, (uint32_t)nLevel, 1);
    Seal(&s);
    return s;
}

std::string MakeOldD2s(const std::string& sName, uint32_t nVersion = 0x57) {
    std::string s(500, '\0');
    Set(&s, 0, 0xAA55AA55, 4);
    Set(&s, 4, nVersion, 4);
    sName.copy(&s[8], 15);
    Set(&s, 0x18, 4, 4);
    Set(&s, 0x1C, 357, 2);
    Set(&s, 0x1E, 0x10, 2);
    Set(&s, 0x20, 0x82, 2);
    Set(&s, 0x22, 4, 2);
    Set(&s, 0x24, 17, 1);
    Set(&s, 0x58, 0x24, 1);
    return s;
}

std::string MakeKey(uint32_t nBadCommand = 0) {
    std::string s(0x476, '\0');
    Set(&s, 0, 0x25, 2);
    for (size_t i = 0; i < 114; i++) {
        Set(&s, 2 + i * 10, (uint32_t)i / 2, 4);
        Set(&s, 6 + i * 10, 0xFFFF, 2);
        Set(&s, 8 + i * 10, i & 1, 4);
    }
    if (nBadCommand) {
        Set(&s, 2 + 50 * 10, nBadCommand, 4);
    }
    return s;
}

std::string MakeMapList(uint32_t nNext = 1) {
    std::string s(24, '\0');
    Set(&s, 0, 12, 4);
    Set(&s, 4, nNext, 4);
    Set(&s, 8, 12345, 4);
    return s;
}

// Two records of layer 3 in a chain, 12 and 6 bytes of cells.
std::string MakeMap() {
    std::string s(400 + 32 + 12 + 32 + 6, '\0');
    Set(&s, 3 * 4, 400, 4);
    Set(&s, 400, 444, 4);
    Set(&s, 404, 3, 4);
    Set(&s, 416, 12, 4);
    Set(&s, 448, 3, 4);
    Set(&s, 444 + 28, 6, 4);
    return s;
}

// One cell in a layer; nPart is 0 to 3: floors, walls, objects, and what a town's own map is made of.
std::string MakeCell(uint32_t nCell, uint32_t nLayer = 0, size_t nPart = 0, uint32_t nSet = 0) {
    std::string s(400 + 32 + 6, '\0');
    Set(&s, nLayer * 4, 400, 4);
    Set(&s, 404, nLayer, 4);
    Set(&s, 408, nSet, 4);
    Set(&s, 416 + nPart * 4, 6, 4);
    Set(&s, 432, nCell, 2);
    return s;
}

std::vector<SaveFile> Only(const std::string& sD2s) { return {{"d2s", sD2s}}; }

ImportResult Import(const std::string& sName, const std::vector<SaveFile>& aFiles, bool bReplace = false) {
    return ImportCharacter(g_sSaves, g_sBackups, sName, aFiles, bReplace);
}

std::string Change(std::string s, size_t nAt, uint32_t n, int nBytes, bool bSeal = true) {
    Set(&s, nAt, n, nBytes);
    if (bSeal) {
        Seal(&s);
    }
    return s;
}

// ---- the tests ----

void TestNames() {
    for (const char* sz : {"Ab", "Hero", "He-ro", "He_ro", "ABCDEFGHIJKLMNO", "A", "Hero1", "1Hero", "Hero-", "H-e_ro"}) {
        CHECK_FOR(IsCharacterName(sz), sz);
    }
    for (const std::string& s : {std::string(), std::string("ABCDEFGHIJKLMNOP"), std::string("-Hero"), std::string("_Hero"),
                                 std::string("He ro"), std::string("Hero."),
                                 std::string(".."), std::string("../Hero"), std::string("He/ro"), std::string("He\\ro"),
                                 std::string("/Hero"), std::string("C:Hero"), std::string("Hero\n"),
                                 std::string("He%2Fro"),
                                 std::string("H\xC3\xA9ro"), std::string("Hero\0", 5), std::string("He\0ro", 5)}) {
        CHECK_FOR(!IsCharacterName(s), s);
        Fresh();
        CHECK_FOR(Import(s, Only(MakeD2s(s))) == ImportResult::BadSave, s);
        CHECK_FOR(Names(g_sSaves).empty() && Names(g_sRoot).size() == 1, s);
    }
}

void TestRefusals() {
    const std::string sGood = MakeD2s("Hero");
    const std::string sOld = MakeOldD2s("Hero");
    std::string sWrongSize = sGood;
    Seal(&sWrongSize, 999);
    struct {
        const char* szWhat;
        std::vector<SaveFile> aFiles;
    } const aCases[] = {
        {"no files", {}},
        {"no d2s", {{"key", MakeKey()}}},
        {"two d2s", {{"d2s", sGood}, {"d2s", sGood}}},
        {"two keys", {{"d2s", sGood}, {"key", MakeKey()}, {"key", MakeKey()}}},
        {"a type that is none", {{"d2s", sGood}, {"exe", "x"}}},
        {"type ma4", {{"d2s", sGood}, {"ma4", ""}}},
        {"an empty type", {{"d2s", sGood}, {"", ""}}},
        {"a path as type", {{"d2s", sGood}, {"key/../../x", ""}}},
        {"a type with a NUL", {{"d2s", sGood}, {std::string("key\0x", 5), ""}}},
        {"an empty d2s", Only("")},
        {"wrong magic", Only(Change(sGood, 0, 0xAA55AA54, 4))},
        {"version 0x46", Only(Change(sOld, 4, 0x46, 4, false))},
        {"version 0x61", Only(Change(sGood, 4, 0x61, 4))},
        {"bad checksum", Only(Change(sGood, 0x0C, 1, 4, false))},
        {"another size inside", Only(sWrongSize)},
        {"a changed byte", Only(Change(sGood, 900, 0x55, 1, false))},
        {"cut off", Only(sGood.substr(0, 999))},
        {"one byte more", Only(sGood + "x")},
        {"shorter than its header", Only(MakeD2s("Hero").substr(0, 0x14E))},
        {"another name inside", Only(MakeD2s("Hera"))},
        {"a longer name inside", Only(MakeD2s("Heroes"))},
        {"no name inside", Only(MakeD2s(""))},
        {"class 7", Only(MakeD2s("Hero", 7))},
        {"class 255", Only(MakeD2s("Hero", 255))},
        {"too long", Only(MakeD2s("Hero", 1, 42, 0x20, D2_SAVE_FILE_MAX + 1))},
        {"old, cut off", Only(sOld.substr(0, 0x81))},
        {"old, another name inside", Only(MakeOldD2s("Hera"))},
        {"old, header size", Only(Change(sOld, 0x20, 0x83, 2, false))},
        {"old, class", Only(Change(sOld, 0x22, 0x104, 2, false))},
        {"old, act", Only(Change(sOld, 0x58, 0x05, 1, false))},
        {"old, difficulty", Only(Change(sOld, 0x58, 0x30, 1, false))},
        {"long key", {{"d2s", sGood}, {"key", MakeKey() + "x"}}},
        {"key with command 57", {{"d2s", sGood}, {"key", MakeKey(57)}}},
        {"key with command -1", {{"d2s", sGood}, {"key", MakeKey(0xFFFFFFFF)}}},
        {"long map", {{"d2s", sGood}, {"map", MakeMapList() + "x"}}},
        {"map with slot 4", {{"d2s", sGood}, {"map", MakeMapList(4)}}},
        {"map with slot -1", {{"d2s", sGood}, {"map", MakeMapList(0xFFFFFFFF)}}},
        {"ma0 cut off", {{"d2s", sGood}, {"ma0", MakeMap().substr(0, 481)}}},
        {"ma1 with a chain that leads out", {{"d2s", sGood}, {"ma1", Change(MakeMap(), 400, 0xFFFFFFF0, 4, false)}}},
        {"ma1 with a chain to its last bytes", {{"d2s", sGood}, {"ma1", Change(MakeMap(), 400, 470, 4, false)}}},
        {"ma2 with a chain in a circle", {{"d2s", sGood}, {"ma2", Change(MakeMap(), 444, 400, 4, false)}}},
        {"ma3 with a huge record", {{"d2s", sGood}, {"ma3", Change(MakeMap(), 416, 0xFFFFFFFC, 4, false)}}},
        {"ma3 with half a cell", {{"d2s", sGood}, {"ma3", Change(MakeMap(), 416, 10, 4, false)}}},
        {"too much in all", {{"d2s", sGood}, {"ma0", std::string((size_t)kMaxCharacterBody - 999, '\0')}}},
    };
    const Files aOther = {{"Other.d2s", "other"}};
    for (const auto& t : aCases) {
        for (bool bReplace : {false, true}) {
            Fresh(aOther);
            CHECK_FOR(Import("Hero", t.aFiles, bReplace) == ImportResult::BadSave, t.szWhat);
            CHECK_FOR(ReadFolder(g_sSaves) == aOther && Names(g_sBackups).empty(), t.szWhat);
        }
    }
}

// What the game stops at with an error, or throws the character out for, though size and checksum are right.
void TestContents() {
    const std::string sNew = MakeD2s("Hero");
    const std::string sOld = MakeOldD2s("Hero");
    struct {
        bool bOk;
        std::string sWhat;
        std::string sD2s;
        std::string sMap;
    } const aHeaders[] = {
        {false, "level 0", MakeD2s("Hero", 1, 0), ""},
        {true, "level 1", MakeD2s("Hero", 1, 1), ""},
        {true, "level 99", MakeD2s("Hero", 1, 99), ""},
        {false, "level 100", MakeD2s("Hero", 1, 100), ""},
        {false, "Druid without the expansion", MakeD2s("Hero", 5, 42, 0), ""},
        {false, "Assassin without the expansion", MakeD2s("Hero", 6, 42, 0), ""},
        {true, "Barbarian without the expansion", MakeD2s("Hero", 4, 42, 0), ""},
        {false, "29 skills", Change(sNew, 0x2A, 29, 1), ""},
        {false, "31 skills", Change(sNew, 0x2A, 31, 1), ""},
        {false, "never played, with more than a header", MakeD2s("Hero", 1, 1, 0x21), ""},
        {false, "old, level 0", Change(sOld, 0x24, 0, 1, false), ""},
        {false, "old, level 100", Change(sOld, 0x24, 100, 1, false), ""},
        {false, "old, left skill", Change(sOld, 0x56, 0xFF, 1, false), ""},
        {false, "old, right skill", Change(sOld, 0x57, 0xFF, 1, false), ""},
        {true, "old, skill 254", Change(sOld, 0x56, 0xFEFE, 2, false), ""},
        {true, "old, empty hotkeys", Change(sOld, 0x46, 0xFFFFFFFF, 4, false), ""},
        {false, "old, 358 skills", Change(sOld, 0x1C, 358, 2, false), ""},
        {false, "floor -1", sNew, MakeCell(0xFFFF)},
        {false, "floor -32768", sNew, MakeCell(0x8000)},
        {false, "wall -1", sNew, MakeCell(0xFFFF, 57, 1)},
        {false, "object -1", sNew, MakeCell(0xFFFF, 99, 2)},
        {false, "town -1", sNew, MakeCell(0xFFFF, 0, 3)},
        {true, "floor 1498", sNew, MakeCell(1498)},
        {false, "floor 1499", sNew, MakeCell(1499)},
        {true, "floor 1498 in Harrogath", sNew, MakeCell(1498, 79, 0, 3)},
        {true, "town 39 in Lut Gholein", sNew, MakeCell(39, 27, 3, 1)},
        {false, "town 40 in Lut Gholein", sNew, MakeCell(40, 27, 3, 1)},
        {true, "town 3 in the Fortress", sNew, MakeCell(3, 77, 3, 2)},
        {false, "town 4 in the Fortress", sNew, MakeCell(4, 77, 3, 2)},
        {true, "town 5 in Harrogath", sNew, MakeCell(5, 79, 3, 3)},
        {false, "town 6 in Harrogath, as another set", sNew, MakeCell(6, 79, 3, 0)},
        {false, "the second cell -1", sNew, Change(MakeMap(), 438, 0xFFFF, 2, false)},
        {false, "the second record's cell -1", sNew, Change(MakeMap(), 476, 0xFFFF, 2, false)},
    };
    auto Try = [](bool bOk, const std::string& sWhat, const std::string& sD2s, const std::string& sMap) {
        Fresh();
        ImportResult eResult = Import("Hero", {{"d2s", sD2s}, {"ma0", sMap}});
        CHECK_FOR(eResult == (bOk ? ImportResult::Saved : ImportResult::BadSave), sWhat);
        CHECK_FOR(ListCharacters(g_sSaves).size() == (bOk ? 1u : 0u) && Names(g_sSaves).empty() == !bOk, sWhat);
    };
    for (const auto& t : aHeaders) {
        Try(t.bOk, t.sWhat, t.sD2s, t.sMap);
    }
    // The 16 hotkeys, the left and the right hand, and those of the second set. The top bit says which hand.
    for (size_t nAt = 0x38; nAt < 0x88; nAt += 4) {
        const std::string sAt = " at " + std::to_string(nAt);
        Try(true, "skill 356" + sAt, Change(sNew, nAt, 356, 2), "");
        Try(true, "skill 356 of the left hand" + sAt, Change(sNew, nAt, 0x8000 | 356, 2), "");
        Try(false, "skill 357" + sAt, Change(sNew, nAt, 357, 2), "");
        Try(false, "skill 0xFFE" + sAt, Change(sNew, nAt, 0xFFE, 2), "");
        Try(false, "skill 0xFFF" + sAt, Change(sNew, nAt, 0xFFF, 2), "");
        Try(nAt != 0x78 && nAt != 0x7C, "no skill" + sAt, Change(sNew, nAt, 0xFFFF, 2), "");
    }
}

// A character of a mod: Diablo II's limits refuse it, and the mod's own take it, but no more than that.
void TestLimits() {
    SaveLimits tMod;
    tMod.nSkillCount = 700;
    tMod.nMaxLevel = 105;
    tMod.aMapCells = {{1600, 50, 14, 16}};
    tMod.nClassSkills = 31;
    const std::string sNew = Change(MakeD2s("Hero"), 0x2A, 31, 1);
    struct {
        std::string sWhat;
        std::string sInside, sOutside;
        std::string sMapInside, sMapOutside;
    } const aCases[] = {
        {"skill 614", Change(sNew, 0x38, 614, 2), Change(sNew, 0x38, 700, 2), "", ""},
        {"level 105", Change(sNew, 0x2B, 105, 1), Change(sNew, 0x2B, 106, 1), "", ""},
        {"31 skills in a class", sNew, MakeD2s("Hero"), "", ""},
        {"floor 1599", sNew, sNew, MakeCell(1599), MakeCell(1600)},
        {"town 49 in Lut Gholein", sNew, sNew, MakeCell(49, 27, 3, 1), MakeCell(50, 27, 3, 1)},
        {"town 13 in the Fortress", sNew, sNew, MakeCell(13, 77, 3, 2), MakeCell(14, 77, 3, 2)},
        {"town 15 in Harrogath", sNew, sNew, MakeCell(15, 79, 3, 3), MakeCell(16, 79, 3, 3)},
    };
    auto Try = [](const std::string& sD2s, const std::string& sMap, const SaveLimits& tLimits) {
        Fresh();
        std::vector<SaveFile> aFiles = {{"d2s", sD2s}};
        if (!sMap.empty()) {
            aFiles.push_back({"ma0", sMap});
        }
        const ImportResult eResult = ImportCharacter(g_sSaves, g_sBackups, "Hero", aFiles, false, tLimits);
        CHECK(ListCharacters(g_sSaves, tLimits).size() == (eResult == ImportResult::Saved ? 1u : 0u));
        return eResult;
    };
    for (const auto& t : aCases) {
        CHECK_FOR(Try(t.sInside, t.sMapInside, SaveLimits()) == ImportResult::BadSave, t.sWhat);
        CHECK_FOR(Try(t.sOutside, t.sMapOutside, tMod) == ImportResult::BadSave, t.sWhat);
        CHECK_FOR(Try(t.sInside, t.sMapInside, tMod) == ImportResult::Saved, t.sWhat);
    }
    // Before 0x5C a skill is a byte, and the game adds 65 to those from 156 to 216.
    SaveLimits tFew;
    tFew.nSkillCount = 250;
    const std::string sOld = Change(MakeOldD2s("Hero"), 0x1C, 250, 2, false);
    for (const size_t nAt : {0x56, 0x57}) {
        for (const uint32_t nSkill : {0u, 155u, 156u, 184u, 217u, 249u}) {
            CHECK_FOR(Try(Change(sOld, nAt, nSkill, 1, false), "", tFew) == ImportResult::Saved, std::to_string(nSkill));
        }
        for (const uint32_t nSkill : {185u, 216u, 250u, 254u, 255u}) {
            CHECK_FOR(Try(Change(sOld, nAt, nSkill, 1, false), "", tFew) == ImportResult::BadSave, std::to_string(nSkill));
        }
    }
    Fresh();
    WriteFile(g_sSaves + "/Hero.d2s", Change(sNew, 0x2B, 105, 1));
    CHECK(ListCharacters(g_sSaves).empty() && ListCharacters(g_sSaves, tMod).size() == 1);
}

void TestImport() {
    // Everything the game writes, in a folder that is not there yet.
    Fresh();
    RemoveTree(g_sSaves);
    const std::string sHero = MakeD2s("hERO", 6, 99, 0x24, D2_SAVE_FILE_MAX);
    const std::string sMapRest = std::string(399, 'x');
    time_t nBefore = time(nullptr);
    CHECK(Import("Hero", {{"ma3", MakeMap()}, {"d2s", sHero}, {"ma1", ""}, {"ma2", sMapRest}, {"map", MakeMapList(3)},
                          {"key", MakeKey()}, {"ma0", MakeMap()}}) == ImportResult::Saved);
    CHECK((ReadFolder(g_sSaves) == Files{{"Hero.d2s", sHero}, {"Hero.key", MakeKey()}, {"Hero.map", MakeMapList(3)},
                                         {"Hero.ma0", MakeMap()}, {"Hero.ma1", ""}, {"Hero.ma2", sMapRest},
                                         {"Hero.ma3", MakeMap()}}));
    CHECK(Names(g_sBackups).empty());
    std::vector<Character> a = ListCharacters(g_sSaves);
    CHECK(a.size() == 1 && a[0].sName == "Hero" && a[0].sClass == "Assassin" && a[0].nLevel == 99 && a[0].bHardcore);
    CHECK(a.size() == 1 && a[0].nModifiedMs >= (int64_t)(nBefore - 2) * 1000 &&
          a[0].nModifiedMs <= (int64_t)(time(nullptr) + 2) * 1000);

    for (const size_t nSize : {8191, 8192, 8193, 9766, D2_SAVE_FILE_MAX - 1}) {
        const std::string sSized = MakeD2s("Sized", 6, 99, 0x24, nSize);
        unlink((g_sSaves + "/Sized.d2s").c_str());
        CHECK_FOR(Import("Sized", Only(sSized)) == ImportResult::Saved && ReadFile(g_sSaves + "/Sized.d2s") == sSized &&
                  ListCharacters(g_sSaves).size() == 2, std::to_string(nSize));
    }
    CHECK(Import("Sized", Only(MakeD2s("Sized", 6, 99, 0x24, D2_SAVE_FILE_MAX + 1)), true) == ImportResult::BadSave);
    WriteFile(g_sSaves + "/Sized.d2s", MakeD2s("Sized", 6, 99, 0x24, D2_SAVE_FILE_MAX + 1));
    CHECK(ListCharacters(g_sSaves).size() == 1);
    unlink((g_sSaves + "/Sized.d2s").c_str());

    // The largest body and the edges of the versions.
    CHECK(Import("Max", {{"d2s", MakeD2s("Max")}, {"ma0", std::string((size_t)kMaxCharacterBody - 1000, '\0')}}) ==
          ImportResult::Saved);
    CHECK(Import("OldA", Only(MakeOldD2s("OldA", 0x47))) == ImportResult::Saved);
    CHECK(Import("OldB", Only(MakeOldD2s("OldB", 0x5B))) == ImportResult::Saved);
    CHECK(Import("NewA", Only(MakeD2s("NewA", 0, 1, 1, 0x14F, 0x5C))) == ImportResult::Saved);

    // In order of name, without the damaged ones.
    WriteFile(g_sSaves + "/Broken.d2s", MakeD2s("Broken") + "x");
    WriteFile(g_sSaves + "/Renamed.d2s", MakeD2s("Before"));
    WriteFile(g_sSaves + "/Huge.d2s", std::string(100000, 'x'));
    WriteFile(g_sSaves + "/Empty.d2s", "");
    WriteFile(g_sSaves + "/abel.D2S", MakeD2s("Abel", 5));
    std::string sList;
    for (const Character& t : ListCharacters(g_sSaves)) {
        sList += t.sName + " " + t.sClass + " " + std::to_string(t.nLevel) + (t.bHardcore ? " hc;" : ";");
    }
    CHECK_FOR(sList == "abel Druid 42;Hero Assassin 99 hc;Max Sorceress 42;NewA Amazon 1;OldA Barbarian 17 hc;"
                       "OldB Barbarian 17 hc;", sList);
}

const Files kOldHero = {{"Hero.d2s", MakeD2s("Hero", 2, 10)}, {"HERO.Key", "old keys"}, {"Hero.ma1", MakeMap()}};
const Files kOther = {{"Heroes.d2s", "not the same name"}, {"Hero.txt", "not a type"}, {"Other.key", "x"}};
const std::vector<SaveFile> kNewHero = {{"d2s", MakeD2s("Hero", 3, 77)}, {"key", MakeKey()}, {"ma0", MakeMap()}};
const Files kNewFiles = {{"Hero.d2s", MakeD2s("Hero", 3, 77)}, {"Hero.key", MakeKey()}, {"Hero.ma0", MakeMap()}};

Files Both(Files a, const Files& b) {
    a.insert(b.begin(), b.end());
    return a;
}

void TestReplace() {
    const Files aBefore = Both(kOldHero, kOther);
    Fresh(aBefore);
    struct timespec aTimes[2] = {{1000000000, 0}, {1000000000, 0}};
    CHECK(utimensat(AT_FDCWD, (g_sSaves + "/Hero.d2s").c_str(), aTimes, 0) == 0);

    CHECK(Import("Hero", kNewHero) == ImportResult::Exists);
    CHECK(Import("hero", Only(MakeD2s("Hero"))) == ImportResult::Exists);
    CHECK(ReadFolder(g_sSaves) == aBefore && Names(g_sBackups).empty());

    CHECK(Import("Hero", kNewHero, true) == ImportResult::SavedAndKept);
    CHECK(ReadFolder(g_sSaves) == Both(kNewFiles, kOther));
    std::vector<std::string> as = Names(g_sBackups);
    CHECK(as.size() == 1 && as[0].size() == strlen("Hero 20260102-030405") && as[0].compare(0, 5, "Hero ") == 0);
    if (as.size() == 1) {
        CHECK(ReadFolder(g_sBackups + "/" + as[0]) == kOldHero);
        struct stat t;
        CHECK(stat((g_sBackups + "/" + as[0] + "/Hero.d2s").c_str(), &t) == 0 && t.st_mtime == 1000000000);
        CHECK(stat((g_sSaves + "/Hero.d2s").c_str(), &t) == 0 && t.st_mtime > 1000000000);
    }

    // More in the same second, under another spelling: each gets a folder of its own, and one character is left.
    CHECK(Import("HERO", Only(MakeD2s("Hero")), true) == ImportResult::SavedAndKept);
    CHECK(Import("Hero", Only(MakeD2s("Hero")), true) == ImportResult::SavedAndKept);
    CHECK(Names(g_sBackups).size() == 3);
    CHECK((ReadFolder(g_sSaves) == Both({{"Hero.d2s", MakeD2s("Hero")}}, kOther)));

    // A lone other file of the name counts as well.
    Fresh({{"hero.MA2", "x"}});
    CHECK(Import("Hero", kNewHero) == ImportResult::Exists);
    CHECK(Import("Hero", kNewHero, true) == ImportResult::SavedAndKept);
    CHECK(ReadFolder(g_sSaves) == kNewFiles);
}

void TestLinks() {
    const std::string sOutside = g_sRoot + "/outside";
    WriteFile(sOutside, MakeD2s("Hero"));
    for (const char* szType : {"d2s", "key"}) {
        Fresh();
        const std::string sLink = g_sSaves + "/Hero." + szType;
        CHECK(symlink(sOutside.c_str(), sLink.c_str()) == 0);
        CHECK(ListCharacters(g_sSaves).empty());
        std::string sZip;
        CHECK(MakeBackup(g_sSaves, 1 << 20, &sZip) && sZip.size() == 22);
        CHECK(Import("Hero", kNewHero) == ImportResult::Exists);
        CHECK(Import("Hero", kNewHero, true) == ImportResult::Failed);
        struct stat t;
        CHECK(lstat(sLink.c_str(), &t) == 0 && S_ISLNK(t.st_mode));
        CHECK(Names(g_sSaves).size() == 1 && Names(g_sBackups).empty());
    }
    // A link in the way of a name that is only used for a moment.
    Fresh();
    CHECK(symlink(sOutside.c_str(), (g_sSaves + "/Hero.d2s.d2pnew").c_str()) == 0);
    CHECK(Import("Hero", kNewHero) == ImportResult::Saved);
    CHECK(ReadFolder(g_sSaves) == kNewFiles);
    CHECK(ReadFile(sOutside) == MakeD2s("Hero"));
    unlink(sOutside.c_str());
    // A folder and a pipe with the name of a save.
    Fresh();
    CHECK(mkdir((g_sSaves + "/Dir.d2s").c_str(), 0755) == 0 && mkfifo((g_sSaves + "/Pipe.d2s").c_str(), 0644) == 0);
    std::string sZip;
    CHECK(ListCharacters(g_sSaves).empty() && MakeBackup(g_sSaves, 1 << 20, &sZip) && sZip.size() == 22);
}

// The files in a zip, with every number in it looked at.
Files Unzip(const std::string& sZip) {
    size_t nEnd = sZip.size() < 22 ? 0 : sZip.size() - 22;
    CHECK(sZip.size() > 22 && Get(sZip, nEnd, 4) == 0x06054B50);
    size_t nAt = Get(sZip, nEnd + 16, 4);
    CHECK(nAt + Get(sZip, nEnd + 12, 4) == nEnd);
    Files aOut;
    while (nAt + 46 <= nEnd && Get(sZip, nAt, 4) == 0x02014B50) {
        size_t nSize = Get(sZip, nAt + 24, 4);
        size_t nName = Get(sZip, nAt + 28, 2);
        size_t nLocal = Get(sZip, nAt + 42, 4);
        std::string sName = sZip.substr(nAt + 46, nName);
        CHECK(Get(sZip, nLocal, 4) == 0x04034B50 && sZip.substr(nLocal + 30, nName) == sName);
        CHECK(sZip.compare(nLocal + 4, 26, sZip, nAt + 6, 26) == 0 && Get(sZip, nAt + 20, 4) == nSize);
        aOut[sName] = sZip.substr(nLocal + 30 + nName, nSize);
        if (sName == "Hero.key") {
            CHECK(Get(sZip, nAt + 16, 4) == 0xCBF43926);
            CHECK(Get(sZip, nAt + 12, 2) == (13 << 11 | 14 << 5 | 8));
            CHECK(Get(sZip, nAt + 14, 2) == (46 << 9 | 12 << 5 | 24));
        }
        nAt += 46 + nName;
    }
    CHECK(nAt == nEnd && Get(sZip, nEnd + 10, 2) == aOut.size() && Get(sZip, nEnd + 8, 2) == aOut.size());
    return aOut;
}

void TestBackup() {
    std::string sZip = "x";
    Fresh();
    CHECK(MakeBackup(g_sSaves, 22, &sZip) && sZip.size() == 22 && ListCharacters(g_sSaves).empty());
    CHECK(!MakeBackup(g_sSaves, 21, &sZip) && sZip.empty());
    RemoveTree(g_sSaves);
    CHECK(MakeBackup(g_sSaves, 22, &sZip) && sZip.size() == 22 && ListCharacters(g_sSaves).empty());
    WriteFile(g_sSaves, "a file, not a folder");
    CHECK(!MakeBackup(g_sSaves, 1 << 20, &sZip) && ListCharacters(g_sSaves).empty());
    CHECK(Import("Hero", kNewHero) == ImportResult::Failed);

    const Files aIn = {
        {"Hero.d2s", MakeD2s("Hero")}, {"Hero.key", "123456789"}, {"Hero.ma0", ""}, {"Ab.D2S", "damaged"}};
    Fresh(Both(aIn, {{"Hero.txt", "x"}, {"He ro.d2s", "x"}, {"Hero.d2s.d2pnew", "x"}, {"Hero", "x"}, {".d2s", "x"}}));
    struct tm tTime = {};
    tTime.tm_year = 126;
    tTime.tm_mon = 11;
    tTime.tm_mday = 24;
    tTime.tm_hour = 13;
    tTime.tm_min = 14;
    tTime.tm_sec = 16;
    tTime.tm_isdst = -1;
    struct timespec aTimes[2] = {};
    aTimes[0].tv_sec = aTimes[1].tv_sec = mktime(&tTime);
    CHECK(utimensat(AT_FDCWD, (g_sSaves + "/Hero.key").c_str(), aTimes, 0) == 0);
    CHECK(MakeBackup(g_sSaves, 1 << 20, &sZip));
    CHECK(Unzip(sZip) == aIn);
    std::string sSame;
    CHECK(MakeBackup(g_sSaves, (int64_t)sZip.size(), &sSame) && sSame == sZip);
    CHECK(!MakeBackup(g_sSaves, (int64_t)sZip.size() - 1, &sSame) && sSame.empty());

    // The label comes last, and has every file with its size and CRC-32. The damaged character counts.
    const BackupLabel tLabel = {kBackupApp, "Méd ian", std::string(64, 'a'), "median"};
    CHECK(MakeBackup(g_sSaves, 1 << 20, &sZip, &tLabel));
    Files aLabelled = Unzip(sZip);
    const std::string sText = aLabelled[kBackupLabelFile];
    CHECK_FOR(sText.find("App=com.d2pocket.app\nGame=Méd ian\nPatchSha=" + std::string(64, 'a') +
                         "\nId=median\nStashSoftcore=none\nStashHardcore=none\nCharacters=2\nFile=Ab.D2S 7 ") == 0, sText);
    CHECK_FOR(sText.find("\nFile=Hero.key 9 cbf43926\n") != std::string::npos, sText);
    CHECK_FOR(sText.find("\nFile=Hero.ma0 0 00000000\n") != std::string::npos, sText);
    CHECK_FOR(std::count(sText.begin(), sText.end(), '\n') == 7 + (long)aIn.size() && sText.back() == '\n', sText);
    CHECK(sZip.rfind(kBackupLabelFile) + strlen(kBackupLabelFile) + 22 == sZip.size());
    aLabelled.erase(kBackupLabelFile);
    CHECK(aLabelled == aIn);
    CHECK(MakeBackup(g_sSaves, (int64_t)sZip.size(), &sSame, &tLabel) && sSame.size() == sZip.size());
    CHECK(!MakeBackup(g_sSaves, (int64_t)sZip.size() - 1, &sSame, &tLabel) && sSame.empty());
    Fresh();
    CHECK(MakeBackup(g_sSaves, 1 << 20, &sZip, &tLabel) && Unzip(sZip).size() == 1);
}

// ---- cut off, and out of space, at every step ----

int g_nStep = 0;
int g_nFaultAt = 0;
int g_nFaults = 1;
bool g_bCrash = false;

int Fault() {
    g_nStep++;
    if (g_nFaultAt == 0 || g_nStep < g_nFaultAt || g_nStep >= g_nFaultAt + g_nFaults) {
        return 0;
    }
    if (g_bCrash) {
        _exit(9);
    }
    return ENOSPC;
}

Files WithoutLeftovers(const Files& aFiles) {
    Files aOut;
    for (const auto& t : aFiles) {
        if (t.first.find(".d2p") == std::string::npos) {
            aOut.insert(t);
        }
    }
    return aOut;
}

// The old character whole in one of the two places, or the new one.
bool IsWhole(const Files& aSaves) {
    if (aSaves == kOldHero || aSaves == kNewFiles) {
        return true;
    }
    for (const std::string& s : Names(g_sBackups)) {
        if (ReadFolder(g_sBackups + "/" + s) == kOldHero) {
            return true;
        }
    }
    return false;
}

void TestFaults() {
    g_pfnSaveFault = Fault;
    g_nFaultAt = 0;
    g_nStep = 0;
    Fresh(kOldHero);
    CHECK(Import("Hero", kNewHero, true) == ImportResult::SavedAndKept);
    const int nSteps = g_nStep;
    CHECK(nSteps > 20);

    int nRefused = 0;
    for (int i = 1; i <= nSteps; i++) {
        const std::string sStep = "step " + std::to_string(i);
        g_nFaultAt = i;

        // The disk is full for one step: the old character is back, or the step was not needed.
        Fresh(kOldHero);
        g_nStep = 0;
        ImportResult eResult = Import("Hero", kNewHero, true);
        Files aSaves = ReadFolder(g_sSaves);
        if (eResult == ImportResult::NoSpace) {
            nRefused++;
            CHECK_FOR(aSaves == kOldHero && Names(g_sBackups).empty(), sStep);
        } else {
            CHECK_FOR(eResult == ImportResult::SavedAndKept && WithoutLeftovers(aSaves) == kNewFiles, sStep);
        }

        // It fails again while the old files are put back, or nothing works any more from this step on.
        for (int nFaults : {2, 1000}) {
            Fresh(kOldHero);
            g_nStep = 0;
            g_nFaults = nFaults;
            Import("Hero", kNewHero, true);
            g_nFaults = 1;
            CHECK_FOR(IsWhole(WithoutLeftovers(ReadFolder(g_sSaves))), sStep);
        }

        // The app is killed at this step. The next import works and clears up.
        Fresh(kOldHero);
        g_nStep = 0;
        g_bCrash = true;
        fflush(stdout);
        pid_t nChild = fork();
        if (nChild == 0) {
            Import("Hero", kNewHero, true);
            _exit(0);
        }
        g_bCrash = false;
        int nStatus = 0;
        CHECK_FOR(nChild > 0 && waitpid(nChild, &nStatus, 0) == nChild && WEXITSTATUS(nStatus) == 9, sStep);
        aSaves = ReadFolder(g_sSaves);
        CHECK_FOR(IsWhole(WithoutLeftovers(aSaves)), sStep);
        CHECK_FOR(ListCharacters(g_sSaves).size() == 1, sStep);
        g_nFaultAt = 0;
        CHECK_FOR(Import("Hero", kNewHero, true) == ImportResult::SavedAndKept, sStep);
        CHECK_FOR(ReadFolder(g_sSaves) == kNewFiles, sStep);
    }
    CHECK(nRefused > 15);

    // A new character that does not fit leaves nothing behind.
    for (int i = 2; i <= 10; i++) {
        Fresh();
        g_nStep = 0;
        g_nFaultAt = i;
        CHECK_FOR(Import("Hero", kNewHero) == ImportResult::NoSpace && Names(g_sSaves).empty(), std::to_string(i));
    }
    g_pfnSaveFault = nullptr;
}

}  // namespace

int PhoneSetupSavesTests() {
    g_nFailures = 0;
    const char* szTemp = getenv("TMPDIR");
#if defined(__ANDROID__)
    std::string sRoot = std::string(szTemp ? szTemp : "/data/local/tmp") + "/d2setupsaves.XXXXXX";
#else
    std::string sRoot = std::string(szTemp ? szTemp : "/tmp") + "/d2setupsaves.XXXXXX";
#endif
    if (!mkdtemp(&sRoot[0])) {
        printf("FAIL PhoneSetupSavesTest.cpp: no temporary folder\n");
        return 1;
    }
    g_sRoot = sRoot;
    g_sSaves = g_sRoot + "/Save";
    g_sBackups = g_sRoot + "/Replaced";
    TestNames();
    TestRefusals();
    TestContents();
    TestLimits();
    TestImport();
    TestReplace();
    TestLinks();
    TestBackup();
    TestFaults();
    RemoveTree(g_sRoot);
    return g_nFailures;
}

#endif  // !defined(_WIN32)
