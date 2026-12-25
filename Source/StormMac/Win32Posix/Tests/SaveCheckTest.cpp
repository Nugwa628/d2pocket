// Tests SaveCheck.h and ItemCheck.h on made-up tables and characters; with D2_SAVE_CHECK_REAL on the game's own (Real).
#include "Source/StormMac/Win32Posix/Tests/SaveCheckMade.h"

#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <strings.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <ctime>
#include <functional>
#include <set>
#include <thread>
#include <tuple>

#if D2_SAVE_CHECK_REAL
#include "Source/Storm/Source/SComp.h"
#include "Source/StormMac/Win32Posix/ItemTablesArchive.h"
#endif

using namespace SaveCheckMade;
using namespace Win32Posix::Check;

namespace {

int g_nFailed = 0;

#define CHECK(b, ...) ((b) ? (void)0 : (void)(g_nFailed++, printf("FAILED %s:%d: ", __FILE__, __LINE__), printf(__VA_ARGS__), printf("\n")))

std::set<std::string> g_aNamed;

// Exact copies on the heap, so that a read past the end is seen by the address checker.
bool Run(const Bytes& a, const ItemTables& t, SaveFacts* pFacts, Fault* pFault, Way eWay = Way::GoesIn) {
    std::unique_ptr<uint8_t[]> p(new uint8_t[a.size()]);
    std::copy(a.begin(), a.end(), p.get());
    return CheckSave(p.get(), a.size(), t, eWay, pFacts, pFault);
}

void Passes(const char* szWhat, const Bytes& a, const ItemTables& t) {
    Fault f = {"", 0};
    for (const Way eWay : {Way::GoesIn, Way::ComesBack}) {
        CHECK(Run(a, t, nullptr, &f, eWay), "%s: refused for '%s' at %zu of %zu", szWhat, f.szRule, f.nAt, a.size());
    }
}

void Breaks(const char* szRule, const Bytes& a, const ItemTables& t, int nLine) {
    Fault f = {"", 0};
    const bool bOk = Run(a, t, nullptr, &f);
    g_aNamed.insert(szRule);
    CHECK(!bOk && !strcmp(f.szRule, szRule), "line %d: '%s' expected, was %s'%s'", nLine, szRule, bOk ? "accepted " : "", f.szRule);
    CHECK(bOk || f.nAt <= a.size(), "line %d: '%s' named at %zu of %zu", nLine, szRule, f.nAt, a.size());
    Fault tBack = {"", 0};
    const bool bBack = Run(a, t, nullptr, &tBack, Way::ComesBack);  // only being dead makes a difference
    CHECK(strcmp(szRule, "dead") ? !bBack && !strcmp(tBack.szRule, szRule) : bBack, "line %d: '%s' in a save that comes back: '%s'", nLine, szRule, tBack.szRule);
}

using Change = std::function<void(Save&)>;

const ItemTables* g_pTables;

void BreakSave(const char* szRule, int nLine, const Change& fnChange) {
    Save s = FullSave();
    fnChange(s);
    Breaks(szRule, s.Write(), *g_pTables, nLine);
}
void PassSave(const char* szWhat, const Change& fnChange) {
    Save s = FullSave();
    fnChange(s);
    Passes(szWhat, s.Write(), *g_pTables);
}
// One item alone in a stash of its own.
void BreakItem(const char* szRule, int nLine, Item item) {
    Save s;
    s.aItems = {item};
    Breaks(szRule, s.Write(), *g_pTables, nLine);
}
void PassItem(const char* szWhat, Item item) {
    Save s;
    s.aItems = {item};
    Passes(szWhat, s.Write(), *g_pTables);
}
#define BREAK_SAVE(szRule, ...) BreakSave(szRule, __LINE__, [](Save& s) { __VA_ARGS__; })
#define BREAK_ITEM(szRule, item, ...) [&] { Item i = item; __VA_ARGS__; BreakItem(szRule, __LINE__, i); }()
#define PASS_SAVE(szWhat, ...) PassSave(szWhat, [](Save& s) { __VA_ARGS__; })
#define PASS_ITEM(szWhat, item, ...) [&] { Item i = item; __VA_ARGS__; PassItem(szWhat, i); }()

void HeaderRules() {
    PASS_SAVE("everything", (void)s);
    PASS_SAVE("a plain one", s = Save());
    Save never;
    never.bNeverPlayed = true;
    never.aHeader[0x24] |= 1;
    SaveFacts facts;
    Fault f;
    CHECK(Run(never.Write(), *g_pTables, &facts, &f) && facts.bNeverPlayed, "never played");
    CHECK(Run(FullSave().Write(), *g_pTables, &facts, &f), "facts");
    CHECK(facts.sName == "Some-body" && facts.nClass == 1 && facts.nLevel == 40 && facts.nStatus == 0x20 && facts.nMade == 0x5F000000 &&
              facts.nSeed == 0x11223344 && !facts.bNeverPlayed, "wrong facts");

    never.aHeader[0x24] = 1;
    Passes("never played, before the expansion", never.Write(), *g_pTables);
    never.aHeader[0x28] = 3;
    Breaks("expansion item", never.Write(), *g_pTables, __LINE__);
    never.aHeader[0x24] |= 0x20;
    Passes("never played, with things of the expansion", never.Write(), *g_pTables);

    Breaks("file size", {}, *g_pTables, __LINE__);
    BREAK_SAVE("file size", s.aTail.resize(0x10000));
    BREAK_SAVE("header mark", s.aHeader[0]++);
    BREAK_SAVE("header version", s.aHeader[4] = 0x5C);
    Bytes a = FullSave().Write();
    a[8]++;
    Put(&a, 0xC, Checksum(a), 4);
    Breaks("header size", a, *g_pTables, __LINE__);
    a = FullSave().Write();
    a[0xC]++;
    Breaks("header checksum", a, *g_pTables, __LINE__);
    for (const char* sz : {"", "A", "-abc", "abc_", "abc-", "a-b_c", "ab c", "ab3", "ab{", "ab[", "abcdefghijklmnop", "ab\xE9", "a%s"}) {
        Save s;
        memset(&s.aHeader[0x14], 0, 16);
        memcpy(&s.aHeader[0x14], sz, strlen(sz));
        Breaks("header name", s.Write(), *g_pTables, __LINE__);
    }
    BREAK_SAVE("header status", s.aHeader[0x24] |= 0x80);
    BREAK_SAVE("dead", s.aHeader[0x24] |= 0xC);
    BREAK_SAVE("header status", s.aHeader[0x24] |= 0x8C);
    PASS_SAVE("hardcore", s.aHeader[0x24] |= 4);
    PASS_SAVE("has died", s.aHeader[0x24] |= 8);
    BREAK_SAVE("header class", s.aHeader[0x28] = 7);
    BREAK_SAVE("header class", s.aHeader[0x24] = 0; s.aHeader[0x28] = 5);
    BREAK_SAVE("header level", s.aHeader[0x2B] = 0);
    BREAK_SAVE("header level", s.aHeader[0x2B] = 100);
    BREAK_SAVE("header weapon set", s.aHeader[0x10] = 2);
    BREAK_SAVE("header counts", s.aHeader[0x29] = 0x11);
    BREAK_SAVE("header counts", s.aHeader[0x2A] = 6);
    BREAK_SAVE("header skill", Put(&s.aHeader, 0x38, 0x8000 | kSkills, 2));
    BREAK_SAVE("header skill", Put(&s.aHeader, 0x7C, 0xFFFF, 2));
    BREAK_SAVE("header skill", Put(&s.aHeader, 0x78, 0xFFFF, 2));
    PASS_SAVE("the last skill on a key", Put(&s.aHeader, 0x74, 0x8000 | (kSkills - 1), 2));
    PASS_SAVE("an empty second hand", Put(&s.aHeader, 0x80, 0xFFFF, 2));
    BREAK_SAVE("header act", s.aHeader[0xA8] = 0x85);
    BREAK_SAVE("header act", s.aHeader[0xAA] = 1);
    PASS_SAVE("the fifth act", s.aHeader[0xA8] = 0x84);
    PASS_SAVE("the fourth act before the expansion", s = Save(); s.bExpansion = false; s.aHeader[0x24] = 0; s.aHeader[0xA8] = 0x83);
    BREAK_SAVE("header act", s = Save(); s.bExpansion = false; s.aHeader[0x24] = 0; s.aHeader[0xA8] = 0x84);
    BREAK_SAVE("header mercenary", Put(&s.aHeader, 0xB9, 3, 2));
    BREAK_SAVE("header mercenary", Put(&s.aHeader, 0xB9, 0, 2));
    BREAK_SAVE("header mercenary", Put(&s.aHeader, 0xB7, 0xFFFF, 2));
    BREAK_SAVE("header mercenary", Put(&s.aHeader, 0xB7, 0x100, 2));
    // One of seed, name and experience is enough for the game to look for it.
    BREAK_SAVE("header mercenary", s = Save(); s.aHeader[0xB9] = 3; s.aHeader[0xB3] = 1);
    BREAK_SAVE("header mercenary", s = Save(); s.aHeader[0xB9] = 3; s.aHeader[0xB7] = 1);
    BREAK_SAVE("header mercenary", s = Save(); s.aHeader[0xB9] = 3; s.aHeader[0xBB] = 1);
    PASS_SAVE("no mercenary", s = Save(); s.aHeader[0xB9] = 3);
    PASS_SAVE("a paladin who has played, before the expansion", s = Save(); s.bExpansion = false; s.aHeader[0x24] = 0; s.aHeader[0x28] = 3);
    PASS_SAVE("a mark in the name", memcpy(&s.aHeader[0x14], "Some_body", 9));
}

void PartRules() {
    BREAK_SAVE("quests", s.aQuests[0]++);
    BREAK_SAVE("quests", s.aQuests[4]++);
    BREAK_SAVE("quests", s.aQuests[8]++);
    BREAK_SAVE("waypoints", s.aWaypoints[0]++);
    BREAK_SAVE("waypoints", s.aWaypoints[2]++);
    BREAK_SAVE("waypoints", s.aWaypoints[6]++);
    BREAK_SAVE("waypoint mark", s.aWaypoints[0x38] = 3);
    BREAK_SAVE("npcs", s.aNpcs[0]++);
    BREAK_SAVE("npcs", s.aNpcs[2]++);
    BREAK_SAVE("stats mark", s.nStatsMark++);
    BREAK_SAVE("stats cut short", s.bStatsEnd = false);
    BREAK_SAVE("stats number", s.aStats.push_back({400, 0}));
    BREAK_SAVE("stats number", s.aStats.push_back({17, 0}));
    BREAK_SAVE("stats order", s.aStats.push_back({15, 5}));
    BREAK_SAVE("stats order", s.aStats.push_back({7, 5}));
    BREAK_SAVE("stats level", s.aStats[2].second = 41);
    BREAK_SAVE("stats level", s.aStats.erase(s.aStats.begin() + 2));
    BREAK_SAVE("stats gold", s.aStats[4].second = 400001);
    PASS_SAVE("all the gold", s.aStats[4].second = 400000; s.aStats[5].second = 2500000);
    BREAK_SAVE("stats gold", s.aStats[5].second = 2500001);
    BREAK_SAVE("skills", s.aSkills[0]++);
    BREAK_SAVE("skill level", s.aSkills[6] = 21);
    BREAK_SAVE("body", s.nBodies = 2);
    Save dead;
    dead.nBodies = 1;
    dead.aHeader[0x24] = 0;
    dead.bExpansion = false;
    Bytes aDead = dead.Write();
    aDead.resize(aDead.size() - 5);
    Repair(&aDead);
    Breaks("body", aDead, *g_pTables, __LINE__);
    Save alive;
    alive.aHeader[0x24] = 0;
    alive.bExpansion = false;
    Bytes aAlive = alive.Write();
    aAlive[aAlive.size() - 4] ^= 1;
    Repair(&aAlive);
    Breaks("body", aAlive, *g_pTables, __LINE__);
    Save poor;
    poor.aStats = {{15, 0}};
    poor.bStatsEnd = false;
    Bytes aPoor = poor.Write();
    aPoor.pop_back();
    Repair(&aPoor);
    Breaks("stats cut short", aPoor, *g_pTables, __LINE__);
    BREAK_SAVE("mercenary mark", s.sMercenary = "jg");
    BREAK_SAVE("golem", s.sGolem = "kg");
    BREAK_SAVE("golem", s.nGolem = 2);
    // The skill may come from what is worn.
    PASS_SAVE("a golem without a point in its skill", s.aSkills[6] = 0);
    PASS_SAVE("a golem of another class", Save golem = s; s = Save(); s.aHeader[0x28] = 2; s.nGolem = 1; s.aGolem = golem.aGolem);
    BREAK_SAVE("item code", s.aSkills[6] = 0; s.aGolem[0].szCode = "zzz ");
    PASS_SAVE("a golem and nothing else", Save golem = s; s = Save(); s.nGolem = 1; s.aGolem = golem.aGolem);
    BREAK_SAVE("bytes left over", s.aTail = {0});
    BREAK_SAVE("bytes left over", s.nGolem = 0);
    PASS_SAVE("before the expansion", s = Save(); s.bExpansion = false; s.aHeader[0x24] = 0);
    BREAK_SAVE("bytes left over", s = Save(); s.aHeader[0x24] = 0);
}

void PlaceRules() {
    BREAK_SAVE("items mark", s.nItemsMark++);
    BREAK_SAVE("expansion item", s = Save(); s.bExpansion = false; s.aHeader[0x24] = 0; s.aItems = {At("new ", 0, 0, 0)});
    BREAK_SAVE("expansion item", s = Save(); s.bExpansion = false; s.aHeader[0x24] = 0; s.aItems = {At("hlm ", 0, 0, 0)}; s.aItems[0].nSockets = 2;
               s.aItems[0].aFillers = {In("jew "), In("njw ")});
    PASS_SAVE("an old jewel in an old helmet", s = Save(); s.bExpansion = false; s.aHeader[0x24] = 0; s.aItems = {At("hlm ", 0, 0, 0)}; s.aItems[0].nSockets = 1;
              s.aItems[0].aFillers = {In("jew ")});
    BREAK_ITEM("item page", At("jew ", 1, 0, 0));
    BREAK_ITEM("item page", At("jew ", 2, 0, 0));
    BREAK_ITEM("item page", At("jew ", 5, 0, 0));
    BREAK_ITEM("item page", At("jew ", -1, 0, 0));
    // The game reads no page where the item lies on none.
    PASS_ITEM("a page on a worn item", Worn("hlm ", 1), i.nPage = 5);
    PASS_ITEM("a page on an item in the belt", InBelt("hp1 ", 0), i.nPage = 5);
    PASS_ITEM("the last corner", At("hlm ", 4, 4, 6));
    BREAK_ITEM("item outside", At("hlm ", 4, 5, 6));
    BREAK_ITEM("item outside", At("hlm ", 4, 4, 7));
    BREAK_ITEM("item outside", At("jew ", 3, 3, 0));
    BREAK_SAVE("items overlap", s = Save(); s.aItems = {At("hlm ", 0, 0, 0), At("jew ", 0, 1, 1)});
    BREAK_ITEM("item body slot", Worn("hlm ", 0));
    BREAK_ITEM("item body slot", Worn("hlm ", 13));
    BREAK_ITEM("item body slot", Worn("hlm ", 2));
    BREAK_ITEM("item body slot", Worn("hlm ", 11));
    BREAK_ITEM("item body slot", Worn("swd ", 1));
    PASS_ITEM("a thing of the expansion", At("new ", 0, 0, 0));
    BREAK_SAVE("item body slot", s = Save(); s.aItems = {Worn("hlm ", 1), Worn("hlm ", 1)});
    BREAK_ITEM("item belt", InBelt("jew ", 0));
    BREAK_ITEM("item belt", InBelt("big ", 0));
    BREAK_ITEM("item belt", InBelt("wid ", 0));
    BREAK_ITEM("item belt", InBelt("tal ", 0));
    BREAK_SAVE("item belt", s = Save(); s.aItems = {InBelt("hp1 ", 3), InBelt("hp1 ", 3)});
    BREAK_SAVE("item cursor", s.aItems.push_back(s.aItems.back()));
    // The game writes the item on the cursor last; the loader loses it when it places another one after it.
    BREAK_SAVE("item cursor", std::swap(s.aItems.back(), s.aItems[s.aItems.size() - 2]));
    BREAK_ITEM("item place", At("jew ", 0, 0, 0), i.nMode = 3);
    BREAK_SAVE("item place", s.aBody.push_back(InBelt("hp1 ", 0)));
    BREAK_SAVE("item place", s.aMercenary.push_back(At("jew ", 0, 0, 0)));
    BREAK_ITEM("item mode", At("jew ", 0, 0, 0), i.nMode = 6);
    BREAK_ITEM("item mode", At("jew ", 0, 0, 0), i.nMode = 7);

    BREAK_SAVE("item hands", s = Save(); s.aItems = {Worn("swd ", 4), Worn("swd ", 5)});
    BREAK_SAVE("item hands", s = Save(); s.aItems = {Worn("stf ", 11), Worn("shd ", 12)});
    BREAK_SAVE("item hands", s = Save(); s.aItems = {Worn("swd ", 4), Worn("aqv ", 5)});
    BREAK_SAVE("item hands", s = Save(); s.aItems = {Worn("shd ", 4), Worn("shd ", 5)});
    BREAK_SAVE("item hands", s = Save(); s.aHeader[0x28] = 4; s.aItems = {Worn("stf ", 4), Worn("swd ", 5)});
    BREAK_SAVE("item hands", s = Save(); s.HireMercenary(1); s.aMercenary = {Worn("swd ", 4), Worn("swd ", 5)});
    BREAK_SAVE("item hands", s = Save(); s.HireMercenary(2); s.aMercenary = {Worn("bsw ", 4), Worn("swd ", 5)});
    BREAK_SAVE("item hands", s = Save(); s.aHeader[0x28] = 6; s.aItems = {Worn("swd ", 4), Worn("swd ", 5)});
    struct { int nClass; const char *szRight, *szLeft; bool bOk; } const aHands[] = {
        {1, "swd ", nullptr, true}, {1, nullptr, "swd ", true}, {1, "shd ", "swd ", true}, {1, "swd ", "shd ", true},
        {1, "bow ", "shd ", false}, {1, "shd ", "bow ", false}, {1, "aqv ", "bow ", true}, {1, "aqv ", "swd ", false},
        {1, "bsw ", "shd ", false}, {4, "bsw ", "shd ", true}, {4, "shd ", "stf ", false}, {4, "swd ", "bsw ", true},
        {6, "swd ", "clw ", false}, {6, "clw ", "swd ", false}, {5, "clw ", "clw ", false},
    };
    for (const auto& h : aHands) {
        Save s;
        s.aHeader[0x28] = (uint8_t)h.nClass;
        if (h.szRight) s.aItems.push_back(Worn(h.szRight, 4));
        if (h.szLeft) s.aItems.push_back(Worn(h.szLeft, 5));
        h.bOk ? Passes("two hands", s.Write(), *g_pTables) : Breaks("item hands", s.Write(), *g_pTables, __LINE__);
    }
    BREAK_SAVE("item hands", s = Save(); s.aHeader[0x28] = 4; s.HireMercenary(2); s.aMercenary = {Worn("bsw ", 4), Worn("swd ", 5)});
    BREAK_SAVE("item hands", s = Save(); s.HireMercenary(1); s.aMercenary = {Worn("clw ", 4), Worn("clw ", 5)});
    PASS_SAVE("a bow and its arrows", s = Save(); s.aItems = {Worn("bow ", 11), Worn("aqv ", 12)});
    PASS_SAVE("a barbarian's two swords", s = Save(); s.aHeader[0x28] = 4; s.aItems = {Worn("bsw ", 4), Worn("swd ", 5)});
    PASS_SAVE("two claws", s = Save(); s.aHeader[0x28] = 6; s.aItems = {Worn("clw ", 4), Worn("clw ", 5)});
    PASS_SAVE("a barbarian for hire", s = Save(); s.HireMercenary(2); s.aMercenary = {Worn("swd ", 4), Worn("swd ", 5)});
}

void ItemRules() {
    const Item helm = At("hlm ", 0, 0, 0);
    const Item sword = At("swd ", 0, 0, 0);
    BREAK_ITEM("item mark", helm, i.nMark++);
    for (int nVersion : {0, 3, 99, 102, 1023}) {
        BREAK_ITEM("item version", helm, i.nVersion = nVersion);
        BREAK_ITEM("item version", At("hp1 ", 0, 0, 0), i.nVersion = nVersion);
    }
    for (int nVersion : {1, 2, 100}) {
        PASS_ITEM("an older item", helm, i.nVersion = nVersion);
    }
    PASS_ITEM("a state from the cube", helm, i.aLists = {{{98, {1}, kItemState - 1}}});
    BREAK_ITEM("item flags", helm, i.nFlags |= 0x2000000);
    BREAK_ITEM("item flags", helm, i.nFlags |= 0x200000);
    BREAK_ITEM("item flags", helm, i.nFlags |= 0x10000);
    BREAK_ITEM("item flags", At("hp1 ", 0, 0, 0), i.nFlags |= 0x800);
    BREAK_ITEM("item flags", At("hp1 ", 0, 0, 0), i.nFlags |= 0x4000000);
    BREAK_ITEM("item code", At("xxx ", 0, 0, 0));
    for (const char* sz : {"", "abcdefghijklmnop", "a b", "a--b", "-ab", "a1", "a{", "a["}) {
        BREAK_ITEM("item name", helm, i.nFlags |= 0x1000000; i.sName = sz);
        BREAK_ITEM("item name", At("ear ", 0, 0, 0), i.sName = sz);
    }
    BREAK_ITEM("item name", helm, i.nFlags |= 0x1000000; i.sName.assign(2000, 'a'));
    PASS_ITEM("a name with a mark", helm, i.nFlags |= 0x1000000; i.sName = "a-b");
    PASS_ITEM("a name with the other mark", helm, i.nFlags |= 0x1000000; i.sName = "a_b");
    PASS_ITEM("the longest name", helm, i.nFlags |= 0x1000000; i.sName.assign(15, 'a'));
    BREAK_ITEM("item ear", At("ear ", 0, 0, 0), i.nEarClass = 7);
    BREAK_ITEM("item quality", helm, i.nQuality = 0);
    BREAK_ITEM("item quality", helm, i.nQuality = 10);
    BREAK_ITEM("item quality number", helm, i.nQuality = 1; i.aQuality = {{kQualities, 3}});
    BREAK_ITEM("item quality number", helm, i.nQuality = 3; i.aQuality = {{kQualities, 3}});
    BREAK_ITEM("item picture", helm, i.nPicture = 1);
    BREAK_ITEM("item picture", At("rin ", 0, 0, 0), i.nPicture = 5);
    BREAK_ITEM("item affix", helm, i.nAutoMagic = kAutoMagic + 1);
    BREAK_ITEM("item affix", At("cha ", 0, 0, 0), i.aQuality = {{1, 1}, {kPrefixes + 1, 11}});
    BREAK_ITEM("item affix", At("cha ", 0, 0, 0), i.aQuality = {{0, 1}, {kSuffixes + 1, 11}});
    BREAK_ITEM("item affix", helm, i.nQuality = 4; i.aQuality = {{kPrefixes + 1, 11}, {0, 11}});
    BREAK_ITEM("item affix", helm, i.nQuality = 4; i.aQuality = {{0, 11}, {kSuffixes + 1, 11}});
    BREAK_ITEM("item affix", helm, i.nQuality = 8; i.aQuality = {{0, 8}, {0, 8}, {0, 1}, {1, 1}, {kSuffixes + 1, 11}});
    BREAK_ITEM("item rare name", helm, i.nQuality = 6; i.aQuality = {{kRareNames + 1, 8}, {0, 8}});
    BREAK_ITEM("item rare name", helm, i.nQuality = 9; i.aQuality = {{0, 8}, {kRareNames + 1, 8}});
    BREAK_ITEM("item set", helm, i.nQuality = 5; i.aQuality = {{kSets, 12}});
    BREAK_ITEM("item unique", helm, i.nQuality = 7; i.aQuality = {{kUniques, 12}});
    PASS_ITEM("the last unique", helm, i.nQuality = 7; i.aQuality = {{kUniques - 1, 12}});
    PASS_ITEM("a set's own lists", helm, i.nQuality = 5; i.aQuality = {{kSets - 1, 12}}; i.nSetLists = 0x11; i.aLists = {{}, {{0, {40}}}, {{0, {40}}}});
    BREAK_ITEM("item property", helm, i.nQuality = 5; i.aQuality = {{0, 12}}; i.nSetLists = 0x10; i.aLists = {{}, {{16, {}}}});
    BREAK_ITEM("item monster", At("hrt ", 0, 0, 0), i.aQuality = {{kMonsters, 10}});
    BREAK_ITEM("item book", At("tbk ", 0, 0, 0), i.aQuality = {{kBooks, 5}});

    // The number of the first suffix serves as the book's, whatever made it.
    const Item book = At("tbk ", 0, 0, 0);
    BREAK_ITEM("item book", book, i.nQuality = 4; i.aQuality = {{0, 11}, {kBooks, 11}});
    PASS_ITEM("a magic book", book, i.nQuality = 4; i.aQuality = {{kBooks, 11}, {kBooks - 1, 11}});
    for (int nQuality : {6, 8}) {
        BREAK_ITEM("item book", book, i.nQuality = nQuality; i.aQuality = {{0, 8}, {0, 8}, {0, 1}, {1, 1}, {kBooks, 11}, {0, 4}});
        PASS_ITEM("a rare book", book, i.nQuality = nQuality; i.aQuality = {{0, 8}, {0, 8}, {0, 1}, {0, 1}, {0, 1}, {1, 1}, {kBooks, 11}, {0, 2}});
    }
    PASS_ITEM("a crude book", book, i.nQuality = 1; i.aQuality = {{kQualities - 1, 3}});

    BREAK_ITEM("item property", helm, i.aLists = {{{16, {}}}});
    BREAK_ITEM("item property", helm, i.aLists = {{{500, {}}}});
    // The game writes the number of sockets in its own field only; in a list, even a jewel's, it would undo a runeword.
    BREAK_ITEM("item property", helm, i.nSockets = 1; i.aLists = {{{194, {1}}}});
    BREAK_ITEM("item property", helm, i.nSockets = 2; i.aFillers = {In("jew ")}; i.aFillers[0].aLists = {{{194, {1}}}});
    BREAK_ITEM("item property order", helm, i.aLists = {{{1, {1}}, {0, {1}}}});
    BREAK_ITEM("item property order", helm, i.aLists = {{{107, {1}, 4}, {107, {1}, 4}}});
    const std::pair<int, int> aSubjects[] = {{83, 7}, {97, kSkills}, {98, kStates}, {98, 7}, {98, 0}, {107, kSkills}, {151, kSkills}, {155, kMonsters}, {179, kMonsterTypes},
                                             {180, kMonsterTypes}, {188, 3}, {188, 7 << 3}, {195, kSkills << 6}, {201, kSkills << 6}, {204, kSkills << 6}, {260, kSkills << 6}, {261, kSkills}};
    for (const auto& subject : aSubjects) {
        BREAK_ITEM("item property's subject", helm, i.aLists = {{{subject.first, {1}, subject.second}}});
    }
    PASS_ITEM("the last skill", helm, i.aLists = {{{260, {1}, (kSkills - 1) << 6}, {261, {1}, kSkills - 1}}});
    BREAK_SAVE("item cut short", s.aGolem[0].bNoEnd = true);

    BREAK_ITEM("item sockets", helm, i.nSockets = 4);
    BREAK_ITEM("item sockets", At("shd ", 0, 0, 0), i.nSockets = 1);
    PASS_ITEM("six sockets", At("arm ", 4, 2, 3), i.nSockets = 6; i.aFillers.assign(6, In("jew ")));
    BREAK_ITEM("item sockets filled", helm, i.nSockets = 1; i.aFillers.assign(2, In("jew ")));
    BREAK_ITEM("item sockets filled", helm, i.aFillers.assign(1, In("jew ")));
    BREAK_ITEM("item sockets filled", helm, i.nSockets = 1; i.nFlags &= ~0x10u; i.aFillers.assign(1, In("jew ")));
    BREAK_ITEM("item sockets filled", At("arm ", 4, 2, 3), i.nSockets = 6; i.aFillers.assign(7, In("jew ")));
    BREAK_ITEM("item in a socket", helm, i.nSockets = 1; i.aFillers = {In("rin ")});
    BREAK_ITEM("item in a socket", helm, i.nSockets = 1; i.aFillers = {In("jew ")}; i.aFillers[0].nFlags &= ~0x10u);
    BREAK_ITEM("item in a socket", helm, i.nSockets = 1; i.aFillers = {In("jew ")}; i.aFillers[0].nFilled = 1);
    BREAK_ITEM("item in a socket", helm, i.nSockets = 1; i.aFillers = {In("jew ")}; i.aFillers[0].nFlags |= 0x4000000; i.aFillers[0].aLists = {{}, {}});
    BREAK_ITEM("item mode", helm, i.nSockets = 1; i.aFillers = {At("jew ", 0, 0, 0)});

    Item word = helm;
    word.nFlags |= 0x4000000;
    word.nSockets = 2;
    word.aFillers = {In("r01 "), In("r02 ")};
    word.aLists = {{}, {{0, {1}}}};
    PASS_ITEM("a runeword", word);
    BREAK_ITEM("item runeword", word, std::swap(i.aFillers[0], i.aFillers[1]));
    BREAK_ITEM("item runeword", word, i.aFillers.pop_back());
    BREAK_ITEM("item runeword", word, i.nSockets = 3);
    BREAK_ITEM("item runeword", word, i.nQuality = 4; i.aQuality = {{0, 11}, {0, 11}});
    BREAK_ITEM("item runeword", word, i.szCode = "swd ");

    // What 1.14d sends of an item has room for 239 bytes, and what it copies for 1024.
    Properties aMany;
    for (int i = 0; i < 90; i++) {
        aMany.push_back({107, {1}, i});
    }
    BREAK_ITEM("item size", helm, i.aLists = {aMany});
    BREAK_ITEM("item size", helm, i.nSockets = 1; i.aFillers = {In("jew ")}; i.aFillers[0].aLists = {aMany});
    // An item is as large as it would be on the ground, wherever it is now: a golem's is put there.
    for (int nProperties = 75; nProperties < 90; nProperties++) {
        for (size_t nName = 0; nName < 16; nName++) {
            Item item = Worn("swd ", 4);
            item.aLists = {Properties(aMany.begin(), aMany.begin() + nProperties)};
            item.sName = std::string(nName, 'a');
            item.nFlags |= nName ? 0x1000000 : 0;
            Save worn, golem;
            worn.aItems = {item};
            item.nMode = 3;
            golem.nGolem = 1;
            golem.aGolem = {item};
            const bool bWorn = Run(worn.Write(), *g_pTables, nullptr, nullptr), bGolem = Run(golem.Write(), *g_pTables, nullptr, nullptr);
            CHECK(bWorn == bGolem, "%d properties, name of %zu: worn %d, golem %d", nProperties, nName, bWorn, bGolem);
        }
    }
    aMany.resize(80);
    PASS_ITEM("nearly too large", helm, i.aLists = {aMany});
    aMany.resize(70);
    Item jewel = In("jew ");
    jewel.aLists = {aMany};
    BREAK_ITEM("item size", At("arm ", 4, 2, 3), i.nSockets = 6; i.aFillers.assign(6, jewel));
}

using Alter = std::function<void(Files&)>;
std::shared_ptr<const ItemTables> Altered(const Alter& fnAlter) {
    Files a = MakeTables();
    fnAlter(a);
    std::string sWhy;
    auto p = ItemTables::Load(ReadFrom(a), &sWhy);
    CHECK(p != nullptr, "altered tables: %s", sWhy.c_str());
    return p ? p : ItemTables::Load(ReadFrom(MakeTables()), nullptr);
}
// Where a value of a row lies in a table.
constexpr size_t Cell(size_t nRow, size_t nRowSize, size_t nAt) { return 4 + nRow * nRowSize + nAt; }
constexpr size_t kItemRow = 0x1A8, kTypeRow = 0xE4, kStatRow = 0x144, kRuneRow = 0x120, kPropertyRow = 0x2E, kHirelingRow = 0x118;
constexpr size_t kHelm = 0, kBodyArmor = 3;  // in armor.bin

Item Word() {
    Item i = At("hlm ", 0, 0, 0);
    i.nFlags |= 0x4000000;
    i.nSockets = 2;
    i.aFillers = {In("r01 "), In("r02 ")};
    i.aLists = {{}, {{0, {1}}}};
    return i;
}

// Rules that only other tables than the usual ones bring out.
void OtherTables() {
    auto Judge = [](const char* szRule, int nLine, const Alter& fnAlter, const std::function<void(Save&)>& fnChange) {
        const auto p = Altered(fnAlter);
        Save s;
        fnChange(s);
        szRule ? Breaks(szRule, s.Write(), *p, nLine) : Passes(("line " + std::to_string(nLine)).c_str(), s.Write(), *p);
    };
#define WITH(szRule, change, ...) Judge(szRule, __LINE__, [](Files& a) { change; }, [](Save& s) { __VA_ARGS__; })
    WITH("header mercenary", Put(&a["hireling.bin"], Cell(1, kHirelingRow, 4), 0x100, 4), s.HireMercenary(0x100));
    WITH(nullptr, Put(&a["hireling.bin"], Cell(1, kHirelingRow, 4), 0xFF, 4), s.HireMercenary(0xFF));
    for (int nKind : {0x1A1, 0x1A2}) {
        const auto p = Altered([&](Files& a) { Put(&a["hireling.bin"], Cell(1, kHirelingRow, 8), (uint64_t)nKind, 4); });
        Save s;
        s.HireMercenary(1);
        s.aMercenary = {Worn("clw ", 4), Worn("clw ", 5)};
        Passes("a shadow's claws", s.Write(), *p);
        s.aMercenary = {Worn("clw ", 4), Worn("swd ", 5)};
        Breaks("item hands", s.Write(), *p, __LINE__);
    }

    // A parameter of four bits before the gold.
    WITH(nullptr, Put(&a["itemstatcost.bin"], Cell(14, kStatRow, 0xA), 21 | 4 << 8, 2), s.aStats[4].second = 400000 << 4 | 15);
    WITH("stats gold", Put(&a["itemstatcost.bin"], Cell(14, kStatRow, 0xA), 21 | 4 << 8, 2), s.aStats[4].second = 400001 << 4);

    WITH("item outside", Put(&a["armor.bin"], Cell(kHelm, kItemRow, 0x10F), 0, 1), s.aItems = {At("hlm ", 0, 0, 0)});
    WITH("item outside", Put(&a["armor.bin"], Cell(kHelm, kItemRow, 0x110), 0, 1), s.aItems = {At("hlm ", 0, 0, 0)});

    WITH("item sockets filled", Put(&a["armor.bin"], Cell(kHelm, kItemRow, 0x137), 0, 1), s.aItems = {At("hlm ", 0, 0, 0)}; s.aItems[0].nSockets = 2;
         s.aItems[0].aFillers = {In("jew ")});
    WITH(nullptr, Put(&a["itemstatcost.bin"], Cell(194, kStatRow, 0x1C), 1, 4), s.aItems = {At("hlm ", 0, 0, 0)}; s.aItems[0].nSockets = 1);

    // Each of what limits the sockets decides once: by level, size, item, and the six there is room for.
    struct { int nLevel, nWidth, nHeight, nItem, aByLevel[3], nMost; } const aLimits[] = {
        {25, 2, 3, 6, {1, 2, 3}, 1}, {26, 2, 3, 6, {1, 2, 3}, 2}, {40, 2, 3, 6, {1, 2, 3}, 2}, {41, 2, 3, 6, {1, 2, 3}, 3},
        {30, 2, 2, 6, {6, 6, 6}, 4}, {30, 1, 2, 6, {6, 6, 6}, 2}, {30, 2, 3, 5, {6, 6, 6}, 5}, {30, 2, 4, 9, {9, 9, 9}, 6},
    };
    for (const auto& l : aLimits) {
        const auto p = Altered([&](Files& a) {
            Put(&a["armor.bin"], Cell(kBodyArmor, kItemRow, 0x10F), (uint64_t)(l.nWidth | l.nHeight << 8), 2);
            Put(&a["armor.bin"], Cell(kBodyArmor, kItemRow, 0x138), (uint64_t)l.nItem, 1);
            for (size_t i = 0; i < 3; i++) {
                Put(&a["itemtypes.bin"], Cell(3, kTypeRow, 0x1A + i), (uint64_t)l.aByLevel[i], 1);
            }
        });
        for (int n = 0; n < 16; n++) {
            Save s;
            s.aItems = {At("arm ", 4, 0, 0)};
            s.aItems[0].nLevel = l.nLevel;
            s.aItems[0].nSockets = n;
            s.aItems[0].nFlags |= n == 0 ? 0x800 : 0;
            n >= 1 && n <= l.nMost ? Passes("sockets", s.Write(), *p) : Breaks("item sockets", s.Write(), *p, __LINE__);
        }
    }

    for (uint64_t nHand : {4, 5}) {
        const auto p = Altered([&](Files& a) { Put(&a["itemtypes.bin"], Cell(30, kTypeRow, 0xA), nHand | nHand << 8, 2); });
        Save s;
        s.aItems = {Worn("swd ", nHand == 4 ? 12 : 11)};
        Passes("the other hand of the second set", s.Write(), *p);
    }
    for (int nKind : {0x21B, 0x21F}) {
        const auto p = Altered([&](Files& a) { Put(&a["hireling.bin"], Cell(1, kHirelingRow, 8), (uint64_t)nKind, 4); });
        Save s;
        s.HireMercenary(1);
        s.aMercenary = {Worn("swd ", 4), Worn("swd ", 5)};
        Breaks("item hands", s.Write(), *p, __LINE__);
    }

    // Rows of misc.bin: 3 hp1, 7 tbk, 9 rin, 11 hrt.
    WITH(nullptr, Put(&a["misc.bin"], Cell(3, kItemRow, 0x12B), 1, 1); Put(&a["itemstatcost.bin"], Cell(356, kStatRow, 0x19), 32, 1), s.aItems = {At("hp1 ", 0, 0, 0)});
    WITH(nullptr, Put(&a["misc.bin"], Cell(3, kItemRow, 0x12A), 1, 1); Put(&a["itemstatcost.bin"], Cell(356, kStatRow, 0x19), 32, 1), s.aItems = {At("hp1 ", 0, 0, 0)});
    WITH(nullptr, Put(&a["misc.bin"], Cell(11, kItemRow, 0x11E), 7, 2), s.aItems = {At("hrt ", 0, 0, 0)});
    WITH(nullptr, Put(&a["misc.bin"], Cell(7, kItemRow, 0x11E), 22, 2), s.aItems = {At("tbk ", 0, 0, 0)}; s.aItems[0].aQuality = {{kBooks - 1, 5}});
    WITH("item book", Put(&a["misc.bin"], Cell(7, kItemRow, 0x11E), 22, 2), s.aItems = {At("tbk ", 0, 0, 0)}; s.aItems[0].aQuality = {{kBooks, 5}});
    WITH("item book", Put(&a["misc.bin"], Cell(9, kItemRow, 0x120), 18, 2), s.aItems = {At("rin ", 0, 0, 0)}; s.aItems[0].aQuality = {{kBooks, 5}});

    WITH(nullptr, Put(&a["runes.bin"], Cell(1, kRuneRow, 0xA4), std::size(kWeapons) + std::size(kArmor) + 1, 4), s.aItems = {Word()});
    // A word needs a rune, and every thing in the sockets has to be of it.
    WITH("item runeword", Put(&a["runes.bin"], Cell(1, kRuneRow, 0x98), 0, 8), s.aItems = {Word()}; s.aItems[0].nSockets = 0; s.aItems[0].aFillers.clear());
    WITH("item runeword", Put(&a["runes.bin"], Cell(1, kRuneRow, 0x9C), 0, 4), s.aItems = {Word()});
    WITH(nullptr, (void)a, s.aItems = {Word()});
    WITH("item runeword", Put(&a["armor.bin"], Cell(kHelm, kItemRow, 0x12A), 1, 1), s.aItems = {Word()});
    WITH("item runeword", Put(&a["runes.bin"], Cell(1, kRuneRow, 0x92), 37, 2), s.aItems = {Word()});
    WITH("item runeword", Put(&a["runes.bin"], Cell(1, kRuneRow, 0x86), 45, 2), s.aItems = {Word()});
    WITH("item runeword", Put(&a["runes.bin"], Cell(1, kRuneRow, 0x80), 0, 1), s.aItems = {Word()});
#undef WITH
}

// The most that a runeword's properties take, by the function that gives them.
void GivenBits() {
    struct { int nFunction, nStat; size_t nBits; } const aGiven[] = {
        {1, 31, 20}, {8, 107, 21}, {11, 195, 32}, {19, 204, 41}, {24, 98, 18}, {36, 98, 18}, {17, 48, 26}, {3, 54, 34}, {3, 58, 29},
        {5, 0, 42}, {6, 0, 45}, {15, 21, 42}, {15, 48, 26}, {16, 22, 45}, {16, 49, 18}, {17, 22, 45}, {7, 0, 45},
        {20, 0, 10}, {14, 0, 0}, {23, 0, 0}, {0, 31, 0}, {25, 31, 0}, {37, 31, 0}, {1, 16, 0}, {1, 400, 0}, {1, -1, 0},
    };
    for (const auto& g : aGiven) {
        const auto p = Altered([&](Files& a) {
            for (auto [nStat, nBits] : {std::pair(21, 4), {23, 5}, {159, 6}, {22, 5}, {24, 6}, {160, 7}, {152, 1}, {326, 1}}) {
                Put(&a["itemstatcost.bin"], Cell((size_t)nStat, kStatRow, 0x19), (uint64_t)nBits, 1);
            }
            Bytes& aRows = a["properties.bin"];
            aRows = MadeTable(3, kPropertyRow).Set(1, 0x18, g.nFunction, 1).Set(1, 0x20, g.nStat, 2).Set(2, 0x18, 1, 1).Set(2, 0x20, 1, 2);
            // An end after the third property; the fourth would give more.
            Put(&a["runes.bin"], Cell(1, kRuneRow, 0xC0), 2, 4);
            Put(&a["runes.bin"], Cell(1, kRuneRow, 0xD0), 0xFFFFFFFF, 4);
            Put(&a["runes.bin"], Cell(1, kRuneRow, 0xE0), 2, 4);
        });
        const size_t nGot = p->Rows().aRunes[0].nGivenBits;
        CHECK(nGot == 16 + 9 + 16 + g.nBits, "function %d with stat %d: %zu bits", g.nFunction, g.nStat, nGot);
    }
}

// The game rebuilds an item and sends that: two files of the same item are judged alike, up to the last byte.
void Alike(const char* szWhat, int nFrom, int nTo, const std::function<Item(const Properties&)>& fnOne, const std::function<Item(const Properties&)>& fnOther,
           const Alter& fnAlter = nullptr) {
    const auto pAltered = fnAlter ? Altered(fnAlter) : nullptr;
    int aSeen[2] = {};
    int nApart = 0;
    for (int n = nFrom * 8; n < (nTo + 1) * 8; n++) {
        // Of different widths, so that every number of bits comes up.
        Properties aMany;
        for (auto [nBit, nStat] : {std::pair(1, 0), std::pair(2, 1), std::pair(4, 83)}) {
            if (n & nBit) {
                aMany.push_back({nStat, {nStat == 83 ? 1 : 40}});
            }
        }
        for (int i = 0; i < n / 8; i++) {
            aMany.push_back({107, {1}, i});
        }
        for (size_t nName = 1; nName <= 15; nName += 7) {
            auto Taken = [&](Item i, const ItemTables& t) {
                i.nFlags |= 0x1000000;
                i.sName.assign(nName, 'a');
                const Bytes a = i.Write();
                Fault f = {"", 0};
                const bool bOk = CheckItem(a.data(), a.size(), t, nullptr, &f);
                CHECK(bOk || !strcmp(f.szRule, "item size"), "%s: '%s'", szWhat, f.szRule);
                // Lying on the ground it takes 17 bits more.
                CHECK(!bOk || i.nMode == 3 || i.nMode == 5 || a.size() + 2 <= 1024, "%s: %zu bytes are taken", szWhat, a.size());
                return bOk;
            };
            const bool bOne = Taken(fnOne(aMany), pAltered ? *pAltered : *g_pTables);
            nApart += bOne != Taken(fnOther(aMany), *g_pTables);
            aSeen[bOne]++;
        }
    }
    CHECK(nApart == 0, "%s: judged apart %d times", szWhat, nApart);
    CHECK(aSeen[0] && aSeen[1], "%s: the limit isn't in here", szWhat);
}

void RebuiltSizes() {
    auto Ring = [](const Properties& aMany, int nPicture) {
        Item i = At("rin ", 0, 0, 0);
        i.nPicture = nPicture;
        i.aLists = {aMany};
        return i;
    };
    Alike("a picture", 75, 90, [&](const Properties& a) { return Ring(a, -1); }, [&](const Properties& a) { return Ring(a, 0); });

    auto Word = [](const Properties& aMany, bool bNamed) {
        Item i = At("hlm ", 0, 0, 0);
        i.nSockets = 2;
        i.aFillers = {In("r01 "), In("r02 ")};
        i.aLists = {aMany};
        if (bNamed) {
            i.nFlags |= 0x4000000;
            i.aLists.push_back({{0, {40}}, {98, {1}, kItemState}});
        }
        return i;
    };
    Alike("a runeword", 65, 85, [&](const Properties& a) { return Word(a, false); }, [&](const Properties& a) { return Word(a, true); });

    // The game compares with a rune past the last one, which may be any (CalcRunewordByItem).
    Alike("a runeword of one rune more", 65, 85, [&](const Properties& a) { return Word(a, false); }, [&](const Properties& a) { return Word(a, true); },
          [](Files& a) { Put(&a["runes.bin"], Cell(1, kRuneRow, 0xA0), std::size(kWeapons) + std::size(kArmor) + 1, 4); });

    // Two runes more is none that the game can take it for.
    Alike("half a runeword", 65, 95, [&](const Properties& a) { return Word(a, false); },
          [&](const Properties& a) { Item i = Word(a, false); std::swap(i.aFillers[0], i.aFillers[1]); return i; }, [](Files& a) {
              const uint64_t nRune = std::size(kWeapons) + std::size(kArmor) + 1;
              Put(&a["runes.bin"], Cell(1, kRuneRow, 0xA0), nRune | nRune << 32, 8);
          });

    auto With = [](Properties aMany, const Properties& aMore) {
        aMany.insert(aMany.begin(), aMore.begin(), aMore.end());
        std::stable_sort(aMany.begin(), aMany.end(), [](const Property& a, const Property& b) { return a.nId < b.nId; });
        Item i = At("hlm ", 0, 0, 0);
        i.aLists = {aMany};
        return i;
    };
    Alike("cold without its first number", 70, 88, [&](const Properties& a) { return With(a, {{54, {0, 1, 1}}}); },
          [&](const Properties& a) { return With(a, {{55, {1}}, {56, {1}}}); });

    // Properties as wide as what these tables make the game add.
    Alike("poison and its count", 70, 88, [&](const Properties& a) { return With(a, {{57, {1, 1, 1}}, {73, {1}}}); },
          [&](const Properties& a) { return With(a, {{57, {1, 1, 1}}, {48, {1, 1}}}); }, [](Files& a) { Put(&a["itemstatcost.bin"], Cell(326, kStatRow, 0x19), 1, 1); });
    Alike("only the length of the cold", 70, 88, [&](const Properties& a) { return With(a, {{54, {0, 0, 1}}}); },
          [&](const Properties& a) { return With(a, {{2, {1}}, {7, {50}}}); }, [](Files& a) { Put(&a["itemstatcost.bin"], Cell(326, kStatRow, 0x19), 1, 1); });
    Alike("a shifted second number", 70, 88, [&](const Properties& a) { return With(a, {{54, {5, 8, 1}}}); },
          [&](const Properties& a) { return With(a, {{54, {5, 8, 1}}, {7, {50}}}); }, [](Files& a) { Put(&a["itemstatcost.bin"], Cell(55, kStatRow, 0x18), 1, 1); });
    Alike("a parameter nobody reads", 70, 88, [&](const Properties& a) { return With(a, {{2, {1}}, {31, {1}}}); },
          [&](const Properties& a) { return With(a, {{2, {1}}, {97, {1}}}); }, [](Files& a) { Put(&a["itemstatcost.bin"], Cell(2, kStatRow, 0x24), 4, 4); });

    auto Jewels = [](const Properties& aMany, int nPicture) {
        Item jewel = In("jew ");
        jewel.nPicture = nPicture;
        jewel.aLists = {aMany};
        Item i = At("arm ", 4, 2, 3);
        i.nSockets = 6;
        i.aFillers.assign(6, jewel);
        return i;
    };
    Alike("pictures in the sockets", 50, 62, [&](const Properties& a) { return Jewels(a, -1); }, [&](const Properties& a) { return Jewels(a, 0); });
    for (int nMode : {3, 5}) {
        auto Lying = [&](Item i) {
            i.nMode = nMode;
            return i;
        };
        // The jewels nearly fill it, and the armor grows bit by bit.
        auto Filled = [&](const Properties& aOwn) {
            Properties aJewel;
            for (int i = 0; i < 50; i++) {
                aJewel.push_back({107, {1}, i});
            }
            Item i = Jewels(aJewel, 0);
            i.aLists = {aOwn};
            return i;
        };
        Alike("on the ground", 20, 60, [&](const Properties& a) { return Lying(Filled(a)); }, Filled);
    }

    // A number of no bits is never written, whatever it stands for.
    auto NoBits = [](int nAdd) {
        return Altered([nAdd](Files& a) {
            Put(&a["itemstatcost.bin"], Cell(56, kStatRow, 0x24), 32, 4);
            Put(&a["itemstatcost.bin"], Cell(56, kStatRow, 0x19), 0, 1);
            Put(&a["itemstatcost.bin"], Cell(56, kStatRow, 0x1C), (uint64_t)nAdd, 4);
        });
    };
    const auto pZero = NoBits(0), pOne = NoBits(1);
    int aSeen[2] = {};
    for (int n = 60 * 15; n < 95 * 15; n++) {
        Properties aMany = {{54, {0, 1}}};
        for (int i = 0; i < n / 15; i++) {
            aMany.push_back({107, {1}, i});
        }
        Item i = At("hlm ", 0, 0, 0);
        i.nFlags |= 0x1000000;
        i.sName.assign((size_t)(n % 15) + 1, 'a');
        i.aLists = {aMany};
        const Bytes a = i.Write();
        const bool bOk = CheckItem(a.data(), a.size(), *pZero, nullptr, nullptr);
        CHECK(bOk == CheckItem(a.data(), a.size(), *pOne, nullptr, nullptr), "a number of no bits counts at %d", n);
        aSeen[bOk]++;
    }
    CHECK(aSeen[0] && aSeen[1], "a number of no bits: the limit isn't in here");
}

void OneItem() {
    Item helm = At("hlm ", 4, 2, 3);
    helm.nSockets = 2;
    helm.aFillers = {In("jew ")};
    Bytes a = helm.Write();
    const size_t nSize = a.size();
    a.push_back(0x55);
    ItemFacts facts = {};
    Fault f = {"", 0};
    CHECK(CheckItem(a.data(), a.size(), *g_pTables, &facts, &f), "one item: %s", f.szRule);
    CHECK(facts.nBytes == nSize && facts.nCode == Code("hlm ") && facts.nPage == 4 && facts.nX == 2 && facts.nY == 3 && facts.nWidth == 2 &&
              facts.nHeight == 2 && facts.nBodyLoc == 0 && facts.nSockets == 2, "wrong facts of an item");
    CHECK(!CheckItem(nullptr, 0, *g_pTables, &facts, &f), "no item at all");

    // The shared stash asks for one item without a character around it.
    auto BreaksAlone = [&](const char* szRule, const Bytes& aItem) {
        const bool bOk = CheckItem(aItem.data(), aItem.size(), *g_pTables, &facts, &f);
        CHECK(!bOk && !strcmp(f.szRule, szRule), "an item alone: '%s' expected, was %s'%s'", szRule, bOk ? "accepted " : "", f.szRule);
    };
    for (int nSlot : {0, 13, 15}) {
        BreaksAlone("item body slot", Worn("hlm ", nSlot).Write());
    }
    for (int nPage : {-1, 6}) {
        BreaksAlone("item page", At("hlm ", nPage, 0, 0).Write());
    }
    const Bytes aShared = At("hlm ", 5, 0, 0).Write();
    CHECK(CheckItem(aShared.data(), aShared.size(), *g_pTables, &facts, &f) && facts.nPage == 5, "on a shared page: %s", f.szRule);
    for (const char* sz : {"hlm ", "hp1 ", "ear ", "gld ", "swd "}) {
        for (Bytes aCut = At(sz, 0, 0, 0).Write(); !aCut.empty();) {
            aCut.pop_back();
            BreaksAlone("item cut short", aCut);
        }
    }
    a.resize(nSize - 1);
    BreaksAlone("item cut short", a);
}

void Tables() {
    const Files aGood = MakeTables();
    std::string sWhy;
    auto Load = [&](const Files& a) { return ItemTables::Load(ReadFrom(a), &sWhy); };
    auto p = Load(aGood);
    CHECK(p != nullptr, "tables: %s", sWhy.c_str());
    CHECK(p->DataSum() == Load(aGood)->DataSum(), "the sum changes by itself");
    for (const auto& [sName, aFile] : aGood) {
        Files a = aGood;
        a[sName].push_back(0);
        CHECK(!Load(a) && sWhy.find(sName) != std::string::npos, "%s a byte too long is taken", sName.c_str());
        a[sName].resize(aFile.size() - 1);
        CHECK(!Load(a), "%s a byte too short is taken", sName.c_str());
        a[sName] = {0xFF, 0xFF, 0xFF, 0xFF};
        CHECK(!Load(a), "%s without its rows is taken", sName.c_str());
        a.erase(sName);
        CHECK(!Load(a), "tables without %s are taken", sName.c_str());
        a[sName] = aFile;
        a[sName].back() ^= 0x40;
        auto pOther = Load(a);
        CHECK(!pOther || pOther->DataSum() != p->DataSum(), "the sum misses %s", sName.c_str());
    }
    Files a = aGood;
    a["levels.bin"] = {1};
    CHECK(Load(a) && Load(a)->DataSum() != p->DataSum(), "the sum misses a table the checks don't need");
    auto Refused = [&](const char* szFile, size_t nAt, uint64_t n, int nBytes) {
        Files aBad = aGood;
        Put(&aBad[szFile], nAt, n, nBytes);
        CHECK(!Load(aBad), "%s with %llu at %zu is taken", szFile, (unsigned long long)n, nAt);
    };
    Refused("itemtypes.bin", 4 + 0xE4 + 4, 80, 2);
    Refused("itemtypes.bin", 4 + 0xE4 + 0x23, 7, 1);
    Refused("itemstatcost.bin", 4 + 0x19, 33, 1);
    Refused("itemstatcost.bin", 4 + 0x24, 0xFFFFFFFF, 4);
    Refused("weapons.bin", 4 + 0x11E, 80, 2);
    Refused("weapons.bin", 4 + 0x80, Code("hlm "), 4);
    Refused("experience.bin", 4, 101, 4);
    Refused("hireling.bin", 4 + 8, 600, 4);
    Refused("inventory.bin", 4 + 0x10, 17, 1);
    Refused("inventory.bin", 4 + 0x11, 17, 1);
    Refused("itemtypes.bin", Cell(1, kTypeRow, 4), 0xFFFF, 2);
    Refused("itemtypes.bin", Cell(2, kTypeRow, 6), 80, 2);
    Refused("itemtypes.bin", Cell(2, kTypeRow, 6), 0xFFFF, 2);
    for (size_t nAt : {0xA, 0xB, 0x19}) {
        Refused("itemstatcost.bin", Cell(0, kStatRow, nAt), 33, 1);
    }
    Refused("itemstatcost.bin", Cell(0, kStatRow, 0x18), 32, 1);
    Refused("itemstatcost.bin", Cell(0, kStatRow, 0x24), 33, 4);
    Refused("weapons.bin", Cell(0, kItemRow, 0x11E), 0xFFFF, 2);
    Refused("weapons.bin", Cell(0, kItemRow, 0x120), 80, 2);
    Refused("experience.bin", 4, 0, 4);
    Refused("hireling.bin", Cell(0, kHirelingRow, 8), 0xFFFFFFFF, 4);
    for (int nMany : {0, 256}) {
        a = aGood;
        MadeTable skills(300, 0x23C);
        for (int i = 0; i < 300; i++) {
            skills.Set((size_t)i, 0xC, i < nMany ? 0 : 0xFF, 1);
        }
        a["skills.bin"] = skills;
        CHECK(!Load(a) && sWhy.find("skills.bin") != std::string::npos, "%d skills of a class are taken", nMany);
    }
    a = aGood;
    a["books.bin"] = MadeTable(1, 0x20);
    auto pOneBook = Load(a);
    const Bytes aScroll = At("isc ", 0, 0, 0).Write();
    Fault fault = {"", 0};
    CHECK(CheckItem(aScroll.data(), aScroll.size(), *p, nullptr, &fault), "a scroll: %s", fault.szRule);
    CHECK(pOneBook && !CheckItem(aScroll.data(), aScroll.size(), *pOneBook, nullptr, &fault) && !strcmp(fault.szRule, "item book"),
          "a scroll that needs the second book");
    const Bytes aPotion = At("hp1 ", 0, 0, 0).Write();
    CHECK(pOneBook && CheckItem(aPotion.data(), aPotion.size(), *pOneBook, nullptr, &fault), "a potion needs no book");
    a["books.bin"] = MadeTable(0, 0x20);
    CHECK(!Load(a), "no books at all are taken");

    // Numbers that name nothing are the game's business as long as nobody looks them up.
    a = aGood;
    Put(&a["charstats.bin"], Cell(0, 0xC4, 0x5C), Code("zzz "), 4);
    Put(&a["setitems.bin"], Cell(0, 0x1B8, 0x88), 0xFFFFFFFF, 4);
    Put(&a["setitems.bin"], Cell(0, 0x1B8, 0x98), 9999, 4);
    for (size_t i = 0; i < 2; i++) {
        Put(&a["setitems.bin"], Cell(1, 0x1B8, 0x88 + 16 * i), 1, 4);
        Put(&a["setitems.bin"], Cell(1, 0x1B8, 0x8C + 16 * i), i == 0 ? 9999 : 0xFFFFFFFF, 4);
    }
    CHECK(Load(a) != nullptr, "odd numbers: %s", sWhy.c_str());

    for (const auto& [szFile, nRows, nRowSize] : {std::tuple("itemtypes.bin", 0x401, 0xE4), std::tuple("cubemain.bin", 0x8000, 0x148), std::tuple("runes.bin", 0x8000, 0x120)}) {
        a = aGood;
        const Bytes aRows = a[szFile];
        a[szFile] = MadeTable((size_t)nRows, (size_t)nRowSize);
        std::copy(aRows.begin() + 4, aRows.end(), a[szFile].begin() + 4);
        CHECK(!Load(a) && sWhy.find(szFile) != std::string::npos, "%s with %d rows is taken", szFile, nRows);
        a[szFile].resize(a[szFile].size() - (size_t)nRowSize);
        if (nRows == 0x401) {
            // Each a kind of the one before it: the most work there can be.
            for (size_t i = 81; i < (size_t)nRows - 1; i++) {
                Put(&a[szFile], Cell(i, kTypeRow, 4), i - 1, 2);
            }
        }
        Put(&a[szFile], 0, (uint64_t)nRows - 1, 4);
        const std::clock_t nStart = std::clock();  // the processor's time: other programs may be running
        CHECK(Load(a) != nullptr, "%s with %d rows: %s", szFile, nRows - 1, sWhy.c_str());
        const double nMs = 1000.0 * (double)(std::clock() - nStart) / CLOCKS_PER_SEC;
        CHECK(nMs < 2000, "%s with %d rows takes %.0f ms", szFile, nRows - 1, nMs);
    }

    // Not there, there but empty, and there but not to be read are three things.
    a = aGood;
    a["levels.bin"] = {};
    CHECK(Load(a) && Load(a)->DataSum() != p->DataSum(), "an empty table counts as none");
    auto Broken = [&](const char* szName, Bytes* pa) { return strstr(szName, "levels.bin") ? ReadResult::Failed : ReadFrom(aGood)(szName, pa); };
    CHECK(!ItemTables::Load(Broken, &sWhy) && sWhy.find("levels.bin") != std::string::npos, "a table that can't be read is taken");

    try {
        sWhy.clear();
        CHECK(!ItemTables::Load([](const char*, Bytes*) -> ReadResult { throw std::bad_alloc(); }, &sWhy) && !sWhy.empty(), "no memory, no reason");
        CHECK(!ItemTables::Load([](const char*, Bytes*) -> ReadResult { throw 1; }, nullptr), "tables out of nothing");
    } catch (...) {
        CHECK(false, "an exception gets out of Load");
    }

    a = aGood;
    Put(&a["itemtypes.bin"], 4 + 45 * 0xE4 + 4, 30, 2);
    CHECK(Load(a) != nullptr, "types that are each other's kind never end");
}

void CutsAndFlips(const char* szWhat, const Bytes& aGood, const ItemTables& t) {
    size_t nTaken = 0;
    for (size_t n = 0; n < aGood.size(); n++) {
        Bytes a(aGood.begin(), aGood.begin() + (ptrdiff_t)n);
        Run(a, t, nullptr, nullptr);
        Repair(&a);
        if (Run(a, t, nullptr, nullptr)) {
            CHECK(false, "%s cut at %zu passes", szWhat, n);
        }
    }
    for (size_t n = 0; n < aGood.size() * 8; n++) {
        Bytes a = aGood;
        a[n / 8] ^= (uint8_t)(1 << n % 8);
        CHECK(!Run(a, t, nullptr, nullptr), "%s with bit %zu turned passes", szWhat, n);
        Repair(&a);
        nTaken += Run(a, t, nullptr, nullptr);
    }
    printf("%s: %zu cuts; %zu turned bits, %zu of them harmless\n", szWhat, aGood.size(), aGood.size() * 8, nTaken);
}

void Threads(const std::vector<Bytes>& aSaves, const ItemTables& t) {
    std::vector<bool> aWant;
    for (const Bytes& a : aSaves) {
        aWant.push_back(Run(a, t, nullptr, nullptr));
    }
    std::atomic<int> nWrong{0};
    std::vector<std::thread> aThreads;
    for (int i = 0; i < 8; i++) {
        aThreads.emplace_back([&] {
            for (int nRound = 0; nRound < 20; nRound++) {
                for (size_t n = 0; n < aSaves.size(); n++) {
                    SaveFacts facts;
                    Fault f;
                    nWrong += Run(aSaves[n], t, &facts, &f) != aWant[n];
                }
            }
        });
    }
    for (std::thread& thread : aThreads) {
        thread.join();
    }
    CHECK(nWrong == 0, "threads disagree %d times", nWrong.load());
}

void EveryRuleNamed() {
    const char* const aRules[] = {
        "file size", "header mark", "header version", "header size", "header checksum", "header name", "header status", "dead", "header class",
        "header level", "header weapon set", "header counts", "header skill", "header act", "header mercenary", "quests", "waypoints",
        "waypoint mark", "npcs", "stats mark", "stats cut short", "stats number", "stats order", "stats level", "stats gold", "skills",
        "skill level", "items mark", "expansion item", "item place", "item belt", "item cursor", "item hands", "item page", "item outside",
        "items overlap", "item body slot", "body", "mercenary mark", "golem", "bytes left over", "item mark", "item flags", "item version", "item mode",
        "item code", "item name", "item ear", "item quality", "item quality number", "item picture", "item affix", "item rare name", "item set",
        "item unique", "item monster", "item book", "item property", "item property order", "item property's subject", "item cut short",
        "item sockets", "item sockets filled", "item in a socket", "item runeword", "item size",
    };
    for (const char* sz : aRules) {
        CHECK(g_aNamed.count(sz), "no file breaks '%s'", sz);
    }
    CHECK(g_aNamed.size() == std::size(aRules), "%zu rules named, %zu listed", g_aNamed.size(), std::size(aRules));
}

#if D2_SAVE_CHECK_REAL
bool Slurp(const std::string& sPath, Bytes* pa) {
    FILE* f = fopen(sPath.c_str(), "rb");
    if (!f) {
        return false;
    }
    uint8_t aPart[4096];
    for (size_t n; (n = fread(aPart, 1, sizeof(aPart), f)) > 0;) {
        pa->insert(pa->end(), aPart, aPart + n);
    }
    fclose(f);
    return true;
}

// The tables come from RD_TEST_DATA_DIR; every .d2s in the folder D2_SAVE_CHECK_FILES has to pass.
void Real() {
    const char* szData = getenv("RD_TEST_DATA_DIR");
    if (!szData || !*szData) {
        printf("skipped: RD_TEST_DATA_DIR names no game files\n");
        return;
    }
    using namespace Storm::Source;
    SFile::StaticInitGMpqArchiveList();
    SFile::StaticInitGSFileAsyncReqQueue();
    SFile::StaticInitSFileCriticalSection();
    SFile::StaticInitGSFileOpenFileList();
    SFile::StaticInitGSFileAudioStreamList();
    SFile::StaticInitGSFileStreamRecordList();
    SFile::StaticInitLzwCriticalSection();
    SComp::StaticInitSCompCriticalSection();
    int nPriority = 1000;
    int nOpen = 0;
    std::vector<std::string> aNames;
    if (DIR* pDir = opendir(szData)) {
        while (dirent* p = readdir(pDir)) {
            aNames.push_back(p->d_name);
        }
        closedir(pDir);
    }
    for (const char* szArchive : {"d2data.mpq", "d2exp.mpq", "patch_d2.mpq"}) {
        for (const std::string& sName : aNames) {
            if (!strcasecmp(sName.c_str(), szArchive)) {
                D2ArchiveStrc* pArchive = nullptr;
                std::string sPath = std::string(szData) + "/" + sName;
                nOpen += SFile::SFileOpenArchive(sPath.data(), nPriority++, 0, &pArchive) != 0;
            }
        }
    }
    if (nOpen != 3) {
        printf("skipped: no game files in RD_TEST_DATA_DIR\n");
        return;
    }
    std::string sWhy;
    const auto tStart = std::chrono::steady_clock::now();
    auto p = ItemTables::Load(ReadArchiveFile, &sWhy);
    const double nMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - tStart).count();
    CHECK(p != nullptr, "the game's tables: %s", sWhy.c_str());
    if (!p) {
        return;
    }
    printf("tables loaded in %.0f ms, sum ", nMs);
    for (uint8_t n : p->DataSum()) {
        printf("%02x", n);
    }
    printf("\n");
    std::shared_ptr<const ItemTables> apOther[2];
    std::thread aThreads[2];
    for (int i = 0; i < 2; i++) {
        aThreads[i] = std::thread([&apOther, i] { apOther[i] = ItemTables::Load(ReadArchiveFile, nullptr); });
    }
    for (std::thread& t : aThreads) {
        t.join();
    }
    CHECK(apOther[0] && apOther[1] && apOther[0]->DataSum() == p->DataSum() && apOther[1]->DataSum() == p->DataSum(), "two loads at once differ");
    std::vector<uint8_t> aNone;
    CHECK(ReadResult::Missing == ReadArchiveFile("DATA\\GLOBAL\\EXCEL\\nothing.bin", &aNone), "a file that isn't there is read");

    if (const char* szTo = getenv("D2_SAVE_CHECK_TABLES_TO"); szTo && *szTo) {  // for largest_character.py
        for (const char* sz : {"itemtypes", "itemstatcost", "properties", "weapons", "armor", "misc", "uniqueitems", "setitems", "magicsuffix",
                               "magicprefix", "automagic", "cubemain", "inventory", "skills", "monstats", "montype", "hireling"}) {
            Bytes a;
            FILE* f = fopen((std::string(szTo) + "/" + sz + ".bin").c_str(), "wb");
            CHECK(f && ReadArchiveFile(("DATA\\GLOBAL\\EXCEL\\" + std::string(sz) + ".bin").c_str(), &a) == ReadResult::Read &&
                      fwrite(a.data(), 1, a.size(), f) == a.size(), "%s.bin can't be written out", sz);
            if (f) {
                fclose(f);
            }
        }
        return;
    }
    const char* szFiles = getenv("D2_SAVE_CHECK_FILES");
    std::vector<Bytes> aSaves;
    if (DIR* pDir = szFiles ? opendir(szFiles) : nullptr) {
        while (dirent* pEntry = readdir(pDir)) {
            std::string sName = pEntry->d_name;
            if (sName.size() > 4 && sName.substr(sName.size() - 4) == ".d2s") {
                Bytes a;
                CHECK(Slurp(std::string(szFiles) + "/" + sName, &a), "can't read %s", sName.c_str());
                Passes(sName.c_str(), a, *p);
                aSaves.push_back(a);
            }
        }
        closedir(pDir);
    }
    printf("%zu real characters\n", aSaves.size());
    std::sort(aSaves.begin(), aSaves.end(), [](const Bytes& a, const Bytes& b) { return a.size() < b.size(); });
    if (!aSaves.empty() && !getenv("D2_SAVE_CHECK_ONCE")) {  // cutting a very large one at every byte takes minutes
        Threads(aSaves, *p);
        CutsAndFlips("the middle one", aSaves[aSaves.size() / 2], *p);
    }
}
#endif

}  // namespace

int main() {
#if D2_SAVE_CHECK_REAL
    Real();
#else
    Tables();
    const Files aFiles = MakeTables();
    auto pTables = ItemTables::Load(ReadFrom(aFiles), nullptr);
    if (!pTables) {
        return 1;
    }
    g_pTables = pTables.get();
    HeaderRules();
    PartRules();
    PlaceRules();
    ItemRules();
    OtherTables();
    GivenBits();
    RebuiltSizes();
    OneItem();
    EveryRuleNamed();
    Save never;
    never.bNeverPlayed = true;
    never.aHeader[0x24] |= 1;
    CutsAndFlips("everything", FullSave().Write(), *pTables);
    CutsAndFlips("a plain one", Save().Write(), *pTables);
    CutsAndFlips("never played", never.Write(), *pTables);
    Threads({FullSave().Write(), Save().Write(), never.Write(), Bytes(500)}, *pTables);
#endif
    printf(g_nFailed ? "%d FAILED\n" : "all passed\n", g_nFailed);
    return g_nFailed ? 1 : 0;
}
