// The mods on the phone (ModLibrary.h) and the words for them, on a folder of its own.
// Arguments: the names of the tests to run; none runs all.
#include "Source/StormMac/Win32Posix/PhoneSetupInternal.h"
#include "Source/StormMac/Win32Posix/PhoneSetupWords.h"
#include "Source/StormMac/Win32Posix/Tests/TestArchive.h"
#include "Source/StormMac/Win32Posix/Tests/TestSave.h"

#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iterator>
#include <map>
#include <set>
#include <utility>

#include <errno.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

namespace PhoneSetup {
extern int (*g_pfnModFault)();
extern int (*g_pfnSaveFault)();
}

using namespace PhoneSetup;
namespace fs = std::filesystem;

namespace {

int g_nChecks;
int g_nFailures;

void Check(bool bOk, int nLine, const std::string& sWhat) {
    g_nChecks++;
    if (!bOk) {
        printf("FAIL %s:%d: %s\n", __FILE__, nLine, sWhat.c_str());
        g_nFailures++;
    }
}
#define CHECK(bCondition) Check((bCondition), __LINE__, #bCondition)
#define CHECK_FOR(bCondition, sFor) Check((bCondition), __LINE__, #bCondition " for " + std::string(sFor))
#define CHECK_IS(sGot, sWant) \
    Check(std::string(sGot) == (sWant), __LINE__, #sGot " is " + std::string(sGot) + ", not " + std::string(sWant))

void WriteFile(const std::string& sPath, const std::string& sData) {
    fs::create_directories(fs::path(sPath).parent_path());
    std::ofstream(sPath, std::ios::binary) << sData;
}

std::string ReadFile(const std::string& sPath) {
    std::ifstream tFile(sPath, std::ios::binary);
    return {std::istreambuf_iterator<char>(tFile), std::istreambuf_iterator<char>()};
}

const std::string kSha(64, 'a');

// The two halves in folders of their own, as with external storage, or in one.
struct Place {
    std::string sDir;
    ModPlace t;
    explicit Place(bool bOneFolder = false) {
        const char* szTemp = getenv("TMPDIR");
        sDir = std::string(szTemp && *szTemp ? szTemp : "/tmp") + "/modlibrary.XXXXXX";
        CHECK(mkdtemp(&sDir[0]) != nullptr);
        t.sDataDir = sDir + "/data";
        t.sSharedDir = bOneFolder ? t.sDataDir : sDir + "/shared";
        fs::create_directories(t.sDataDir);
        fs::create_directories(t.sSharedDir);
    }
    ~Place() { fs::remove_all(sDir); }
    void Install(const std::string& sId, const std::string& sName, size_t nSize = 2000) {
        const std::string sMod = t.sDataDir + "/Mods/" + sId;
        WriteFile(sMod + "/Patch_D2.mpq", TestArchive::Make(nSize, 1));
        ModIni tIni;
        tIni.sName = sName;
        tIni.aArchives = {{FindFile("patch_d2"), static_cast<int64_t>(nSize)}};
        tIni.sPatchSha = kSha;
        WriteFile(sMod + "/mod.ini", ModIniText(tIni));
    }
    // The half with the characters, as a phone's backup brings it back.
    void Leave(const std::string& sId, const std::string& sName, int nCharacters = 1) {
        const std::string sHalf = t.sSharedDir + "/Mods/" + sId;
        fs::create_directories(sHalf);
        ModState tState;
        tState.sName = sName;
        CHECK(WriteModState(t, sId, tState));
        for (int i = 0; i < nCharacters; i++) {
            WriteFile(sHalf + "/Save/Hero" + std::to_string(i) + ".d2s", "x");
        }
    }
    std::string Tree() const {
        std::string s;
        for (const auto& tEntry : fs::recursive_directory_iterator(sDir)) {
            s += tEntry.path().string() + "\n";
        }
        return s;
    }
};

void TestIds() {
    for (const std::string& s : {std::string("a"), std::string("0"), std::string("median-xl-2012"), std::string("a-"),
                                 std::string(32, 'z')}) {
        CHECK_FOR(IsModId(s), s);
    }
    for (const std::string& s :
         {std::string(), std::string("-"), std::string("-a"), std::string("."), std::string(".."), std::string(".new"),
          std::string("a/b"), std::string("a\\b"), std::string("../a"), std::string("A"), std::string("a b"),
          std::string("a_b"), std::string("a\n"), std::string("a\0", 2), std::string("\xC3\xA9"), std::string(33, 'z'),
          std::string(200, 'z')}) {
        CHECK_FOR(!IsModId(s), s);
    }
}

void TestPlaces() {
    const ModPlace t{"/ext", "/int"};
    CHECK_IS(GameDataDir(t, ""), "/ext");
    CHECK_IS(GamePlayerDir(t, ""), "/int");
    CHECK_IS(GameSaveDir(t, ""), "/int/Save");
    CHECK_IS(GameBackupDir(t, ""), "/int/Save backup");
    CHECK_IS(GameDataDir(t, "median"), "/ext/Mods/median");
    CHECK_IS(GamePlayerDir(t, "median"), "/int/Mods/median");
    CHECK_IS(GameSaveDir(t, "median"), "/int/Mods/median/Save");
    CHECK_IS(GameBackupDir(t, "median"), "/int/Mods/median/Save backup");
    CHECK_IS(IncomingDir(t), "/ext/Mods/.new");
    for (const char* sz : {"..", "a/b", ".new", kDiablo2Choice}) {
        CHECK_FOR(GameDataDir(t, sz).empty() && GamePlayerDir(t, sz).empty(), sz);
        CHECK_FOR(GameSaveDir(t, sz).empty() && GameBackupDir(t, sz).empty(), sz);
    }
}

void TestModIni() {
    ModIni t;
    t.sName = "Méd=ian";
    t.aArchives = {{FindFile("patch_d2"), 168375551}, {FindFile("d2exp"), 9}};
    t.sPatchSha = kSha;
    const std::string sText = ModIniText(t);
    CHECK_IS(sText, "Version=1\nName=Méd=ian\nArchives=patch_d2:168375551,d2exp:9\nPatchSha=" + kSha + "\n");
    ModIni tRead;
    CHECK(ParseModIni(sText, &tRead));
    CHECK(tRead.sName == t.sName && tRead.sPatchSha == kSha && tRead.aArchives.size() == 2);
    CHECK(tRead.aArchives[1].nFile == FindFile("d2exp") && tRead.aArchives[1].nSize == 9);
    CHECK(ParseModIni("PatchSha=\nNew=thing\nnothing\nArchives=d2exp:9\nName=x\nVersion=1\n", &tRead));
    CHECK(tRead.sName == "x" && tRead.sPatchSha.empty() && tRead.aArchives.size() == 1);
    const std::string sHead = "Version=1\nName=x\nPatchSha=\n";
    for (const std::string& s :
         {std::string(), std::string("Version=2\nName=x\nArchives=d2exp:9\nPatchSha=\n"), sHead,
          std::string("Version=1\nName=\nArchives=d2exp:9\nPatchSha=\n"), sHead + "Archives=\n", sHead + "Archives=d2exp\n",
          sHead + "Archives=d2exp:\n", sHead + "Archives=d2exp:-1\n", sHead + "Archives=d2exp:9999999999999999999\n",
          sHead + "Archives=../x:9\n", sHead + "Archives=d2exp:9,\n", sHead + "Archives=d2exp:9,d2exp:9\n",
          sHead + "Archives=d2exp:9", std::string("Version=1\nName=x\nArchives=d2exp:9\nPatchSha=ABC\n")}) {
        CHECK_FOR(!ParseModIni(s, &tRead) && tRead.sName == "x" && tRead.aArchives.size() == 1, s);
    }
}

void TestInstalled() {
    Place t;
    CHECK(!IsInstalled(t.t, "") && !IsInstalled(t.t, "median") && !IsInstalled(t.t, ".."));
    t.Install("median", "Median");
    ModIni tIni;
    CHECK(ReadModIni(t.t, "median", &tIni) && tIni.sName == "Median");
    CHECK(IsInstalled(t.t, "median"));
    const std::string sPatch = t.t.sDataDir + "/Mods/median/Patch_D2.mpq";
    WriteFile(sPatch, TestArchive::Make(2001, 1));
    CHECK(!IsInstalled(t.t, "median"));  // whole, but not the one that was added
    WriteFile(sPatch, TestArchive::Make(2000, 1).substr(0, 1500));
    CHECK(!IsInstalled(t.t, "median"));
    fs::remove(sPatch);
    CHECK(!IsInstalled(t.t, "median"));
    t.Install("median", "Median");
    WriteFile(t.t.sDataDir + "/Mods/median/mod.ini", "");
    CHECK(!IsInstalled(t.t, "median"));
}

// What every caller relies on with no mod: today's behaviour, and nothing on the disk.
void TestWithoutMods() {
    for (const bool bOneFolder : {false, true}) {
        Place t(bOneFolder);
        WriteFile(GameSaveDir(t.t, "") + "/Hero.d2s", "x");
        WriteFile(GameSaveDir(t.t, "") + "/Other.D2S", "x");
        WriteFile(GameSaveDir(t.t, "") + "/Hero.key", "x");
        const std::string sBefore = t.Tree();
        const std::vector<GameInfo> aGames = ListGames(t.t);
        CHECK(aGames.size() == 1 && aGames[0].sId.empty() && aGames[0].sName == "Diablo II" && aGames[0].bInstalled);
        CHECK(aGames[0].nCharacters == 2 && !aGames[0].bStarting && !aGames[0].bPlayedLast);
        CHECK(CountCharacters(t.sDir + "/none") == 0);
        CHECK(MayStart(t.t, "") && MayStart(t.t, kDiablo2Choice));
        CHECK(!MayStart(t.t, "median") && !MayStart(t.t, "..") && !MayStart(t.t, "a/b"));
        CHECK(LookAtIncoming(t.t) == Incoming::None);
        CHECK(NotePlayed(t.t, ""));
        TidyMods(t.t);
        CHECK(DropIncoming(t.t) == ModResult::NotThere);
        SaveLimits tLimits;
        CHECK(LimitsOf(t.t, "", &tLimits) && tLimits.nSkillCount == 357 && tLimits.nMaxLevel == 99);
        CHECK(!LimitsOf(t.t, "median", &tLimits));
        CHECK(LabelOf(t.t, "").sGame == "Diablo II" && LabelOf(t.t, "").sPatchSha.empty());
        CHECK_IS(t.Tree(), sBefore);
    }
}

void TestMayStart() {
    Place t;
    t.Install("median", "Median");
    CHECK(MayStart(t.t, "median") && MayStart(t.t, kDiablo2Choice) && !MayStart(t.t, "other"));
}

void TestState() {
    Place t;
    ModState tState;
    CHECK(!ReadModState(t.t, "median", &tState) && !ReadModState(t.t, "", &tState) && !ReadModState(t.t, "..", &tState));
    tState.sName = "Méd=ian";
    CHECK(!WriteModState(t.t, "median", tState) && !WriteModState(t.t, "", tState));  // removed meanwhile: it stays so
    CHECK(!fs::exists(t.t.sSharedDir + "/Mods"));
    t.Leave("median", "x", 0);
    tState.bStarting = true;
    CHECK(WriteModState(t.t, "median", tState));
    ModState tRead;
    CHECK(ReadModState(t.t, "median", &tRead) && tRead.sName == "Méd=ian" && tRead.bStarting && !tRead.bHasLimits);
    tState.bStarting = false;
    tState.bHasLimits = true;
    tState.tLimits = {700, {{1600, 50, 14, 16}}, 105, 31};
    CHECK(WriteModState(t.t, "median", tState));
    CHECK(ReadModState(t.t, "median", &tRead) && !tRead.bStarting && tRead.bHasLimits);
    CHECK(tRead.tLimits.nSkillCount == 700 && tRead.tLimits.aMapCells == tState.tLimits.aMapCells);
    CHECK(tRead.tLimits.nMaxLevel == 105 && tRead.tLimits.nClassSkills == 31);
    tState.sName = "a\nStarting=1";
    CHECK(!WriteModState(t.t, "median", tState));

    const std::string sFile = t.t.sSharedDir + "/Mods/median/state.ini", sHead = "Name=x\nStarting=0\n";
    const std::string sLimits = "SkillCount=700\nMapCells=1,2,3,4\nMaxLevel=105\nClassSkills=31\n";
    WriteFile(sFile, sHead + sLimits);
    CHECK(ReadModState(t.t, "median", &tRead) && tRead.bHasLimits);
    // Three of the four, or one that makes no sense: the name stays, the limits don't.
    for (const std::string& s : {std::string("SkillCount=700\nMapCells=1,2,3,4\nMaxLevel=105\n"), sLimits + "MapCells=1,2,3\n",
                                 sLimits + "MapCells=1,2,3,4,5\n", sLimits + "MapCells=1,2,,4\n",
                                 std::string("MapCells=1,2,3,4\nMaxLevel=105\nClassSkills=31\nSkillCount=-1\n"),
                                 std::string("MapCells=1,2,3,4\nMaxLevel=256\nClassSkills=31\nSkillCount=1\n"),
                                 sLimits.substr(0, sLimits.size() - 1)}) {
        WriteFile(sFile, sHead + s);
        CHECK_FOR(ReadModState(t.t, "median", &tRead) && tRead.sName == "x" && !tRead.bHasLimits, s);
        CHECK_FOR(tRead.tLimits.nSkillCount == 357 && tRead.tLimits.aMapCells[0] == 1499, s);
    }
    for (const std::string& s : {std::string(), std::string("Name=x\n"), std::string("Starting=1\n"),
                                 std::string("Name=x\nStarting=2\n"), std::string("Name=x\nStarting=1"),
                                 sHead + std::string(70000, 'x')}) {
        WriteFile(sFile, s);
        CHECK_FOR(!ReadModState(t.t, "median", &tRead) && tRead.sName.empty() && !tRead.bStarting, s.substr(0, 40));
    }
    // One that a link stands for is not ours.
    fs::remove(sFile);
    WriteFile(t.sDir + "/outside", sHead);
    fs::create_symlink(t.sDir + "/outside", sFile);
    CHECK(!ReadModState(t.t, "median", &tRead));
    fs::remove(sFile);
    fs::create_symlink(t.sDir + "/outside", sFile + ".new");
    tState.sName = "y";
    CHECK(WriteModState(t.t, "median", tState) && ReadModState(t.t, "median", &tRead) && tRead.sName == "y");
    CHECK_IS(ReadFile(t.sDir + "/outside"), sHead);
}

void TestList() {
    Place t;
    t.Install("zeta", "alpha");
    t.Install("beta", "Beta", 3000);
    t.Leave("beta", "Beta", 2);
    t.Leave("gone", "ALSO", 1);
    t.Leave("empty", "Zz", 0);
    fs::create_directories(t.t.sDataDir + "/Mods/unknown");
    WriteFile(t.t.sDataDir + "/Mods/unknown/x", "x");
    fs::create_directories(t.t.sSharedDir + "/Mods/nothing/Save");
    WriteFile(t.t.sSharedDir + "/Mods/lost/Save/A.d2s", "x");
    fs::create_directories(t.t.sDataDir + "/Mods/.new");
    fs::create_directories(t.t.sDataDir + "/Mods/Upper");
    const auto List = [&] {
        std::string s;
        for (const GameInfo& g : ListGames(t.t)) {
            s += g.sId + "|" + g.sName + "|" + (g.bInstalled ? "in" : "gone") + "|" + std::to_string(g.nCharacters) + "|" +
                 std::to_string(g.nBytes) + (g.bStarting ? "|starting" : "") + (g.bPlayedLast ? "|last" : "") + ";";
        }
        return s;
    };
    const std::string sRest = "zeta|alpha|in|0|2000;gone|ALSO|gone|1|0;beta|Beta|in|2|3000;lost|lost|gone|1|0;empty|Zz|gone|0|0;";
    CHECK_IS(List(), "|Diablo II|in|0|0;" + sRest);
    CHECK_IS(ListGames(t.t)[1].sPatchSha, kSha);
    CHECK(NotePlayed(t.t, "") && !NotePlayed(t.t, ".."));
    CHECK_IS(List(), "|Diablo II|in|0|0|last;" + sRest);
    CHECK(NotePlayed(t.t, "empty"));
    CHECK_IS(List(), "|Diablo II|in|0|0;" + sRest.substr(0, sRest.size() - 1) + "|last;");
    ModState tState;
    tState.sName = "Beta";
    tState.bStarting = true;
    CHECK(WriteModState(t.t, "beta", tState));
    CHECK(List().find("beta|Beta|in|2|3000|starting;") != std::string::npos);
    WriteFile(t.t.sSharedDir + "/Mods/games.ini", "Last=../x\n");
    CHECK_IS(List().substr(0, 19), "|Diablo II|in|0|0;z");

    // Without the archives of any mod nobody is asked which game to start.
    CHECK(!MayStart(t.t, ""));
    fs::remove_all(t.t.sDataDir + "/Mods");
    CHECK(MayStart(t.t, "") && !MayStart(t.t, "beta"));
}

void TestNames() {
    Place t;
    t.Install("median", "Median");
    t.Leave("gone", "Gone");
    const std::string sAccent = "\xC3\xA9";
    std::string sForty;
    for (size_t i = 0; i < kMaxModName; i++) {
        sForty += sAccent;
    }
    const struct {
        std::string sName;
        ModName eWant;
    } aNames[] = {
        {"x", ModName::Ok},          {"  x ", ModName::Ok},          {"Median 2", ModName::Ok},
        {"Gone", ModName::Ok},       {sForty, ModName::Ok},          {" " + sForty + " ", ModName::Ok},
        {"\xF0\x9F\x98\x80", ModName::Ok},                         {"", ModName::Empty},
        {" \t\n ", ModName::Empty},  {sForty + "x", ModName::TooLong}, {"a\nb", ModName::BadLetter},
        {"a\x7F", ModName::BadLetter}, {"a\xC2\x85", ModName::BadLetter}, {"a\xE9", ModName::BadLetter},
        {"\xED\xA0\x80", ModName::BadLetter}, {"\xC0\xAF", ModName::BadLetter}, {std::string("a\0b", 3), ModName::BadLetter},
        {"Median", ModName::Taken},  {" mEDIAN ", ModName::Taken},
    };
    for (const auto& tOne : aNames) {
        CHECK_FOR(CheckModName(t.t, tOne.sName) == tOne.eWant, tOne.sName);
    }
    IncomingMod tMod;
    CHECK_IS(SuggestModName(tMod), "My mod");
    tMod.tNotes.sName = " a\nb\xE9 ";
    CHECK_IS(SuggestModName(tMod), "a b" + sAccent);
    tMod.tNotes.sName = sForty + "x";
    CHECK_IS(SuggestModName(tMod), sForty);
    tMod.sPatchSha = "5a9da6ea9aa0cf229a011407a1ece89f56652fb7079c4328ffb4e6b7696b1f9b";
    CHECK_IS(SuggestModName(tMod), "Median XL 2012");

    CHECK_IS(MakeModId(t.t, "Median XL 2012"), "median-xl-2012");
    CHECK_IS(MakeModId(t.t, " --A (b) \xC3\xA9 c!"), "a-b-c");
    CHECK_IS(MakeModId(t.t, sForty), "mod");
    CHECK_IS(MakeModId(t.t, "../.."), "mod");
    CHECK_IS(MakeModId(t.t, "MEDIAN"), "median-2");
    CHECK_IS(MakeModId(t.t, "gone"), "gone-2");
    CHECK_IS(MakeModId(t.t, std::string(31, 'a') + " b"), std::string(31, 'a'));
    fs::create_directories(t.t.sDataDir + "/Mods/" + std::string(32, 'z'));
    fs::create_directories(t.t.sSharedDir + "/Mods/" + std::string(30, 'z') + "-2");
    CHECK_IS(MakeModId(t.t, std::string(40, 'Z')), std::string(30, 'z') + "-3");
}

void TestLimits() {
    Place t;
    const char* const szMedian = "5a9da6ea9aa0cf229a011407a1ece89f56652fb7079c4328ffb4e6b7696b1f9b";
    CHECK(FindKnownPatch("") == nullptr && FindKnownPatch(kSha) == nullptr);
    const KnownPatch* pt = FindKnownPatch(szMedian);
    CHECK(pt && pt->tLimits.nSkillCount == 1038 && pt->tLimits.nMaxLevel == 120 && pt->tLimits.nClassSkills == 30);
    CHECK(pt && pt->tLimits.aMapCells == SaveLimits().aMapCells);
    t.Install("median", "Median");
    t.Leave("median", "Median");
    SaveLimits tLimits;
    CHECK(!LimitsOf(t.t, "median", &tLimits));
    ModState tState;
    tState.sName = "Median";
    tState.bHasLimits = true;
    tState.tLimits.nSkillCount = 500;
    CHECK(WriteModState(t.t, "median", tState));
    CHECK(LimitsOf(t.t, "median", &tLimits) && tLimits.nSkillCount == 500);
    ModIni tIni;
    CHECK(ReadModIni(t.t, "median", &tIni));
    tIni.sPatchSha = szMedian;
    WriteFile(t.t.sDataDir + "/Mods/median/mod.ini", ModIniText(tIni));
    CHECK(LimitsOf(t.t, "median", &tLimits) && tLimits.nSkillCount == 1038);
    const BackupLabel tLabel = LabelOf(t.t, "median");
    CHECK(tLabel.sApp == kBackupApp && tLabel.sGame == "Median" && tLabel.sPatchSha == szMedian);
}

// Asks as a sender does. sSame: the files that are the phone's own; aRounds: what each round asked for.
struct Judged {
    ModVerdict t;
    std::vector<std::string> asRounds;
    std::string sTake;  // the paths
};
Judged Judge(const std::vector<std::pair<std::string, int64_t>>& aFiles, const std::set<std::string>& asSame = {},
             const std::map<std::string, std::string>& aInis = {}, bool bOriginals = true) {
    OriginalsHere aHere;
    for (size_t i = 0; bOriginals && i < aHere.size(); i++) {
        aHere[i] = {true, 1000 + static_cast<int64_t>(i), 500, 7};
    }
    ModSource tSource;
    for (const auto& tFile : aFiles) {
        tSource.aFiles.push_back({tFile.first, tFile.second, 5});
    }
    Judged tOut;
    std::vector<int> aSame;
    std::set<int> aAsked;
    for (;;) {
        tOut.t = JudgeMod(tSource, aSame, aHere);
        std::string sRound;
        if (tOut.t.eDo == ModVerdict::Do::ReadIni) {
            tSource.nIni = tOut.t.nIni;
            const std::string sPath = tSource.aFiles[static_cast<size_t>(tOut.t.nIni)].sPath;
            tSource.sIni = aInis.count(sPath) ? aInis.at(sPath) : "";
            sRound = "ini " + sPath;
        } else if (tOut.t.eDo == ModVerdict::Do::Compare) {
            CHECK(!tOut.t.aCompare.empty());
            for (const ModVerdict::Tail& tTail : tOut.t.aCompare) {
                const std::string sPath = tSource.aFiles[static_cast<size_t>(tTail.nEntry)].sPath;
                CHECK_FOR(tTail.nTail == 500 && tTail.nCrc == 7 && aAsked.insert(tTail.nEntry).second, sPath);
                CHECK_FOR(sPath.find("atch") == std::string::npos, sPath);
                (asSame.count(sPath) ? aSame : tSource.aDifferent).push_back(tTail.nEntry);
                sRound += (sRound.empty() ? "" : " ") + sPath;
            }
        } else {
            break;
        }
        tOut.asRounds.push_back(sRound);
        if (tOut.asRounds.size() > 9) {
            CHECK(!"it never ends");
            break;
        }
    }
    for (const ModVerdict::File& tFile : tOut.t.aTake) {
        const std::string sPath = tSource.aFiles[static_cast<size_t>(tFile.nEntry)].sPath;
        tOut.sTake += (tOut.sTake.empty() ? "" : " ") + sPath;
        CHECK_FOR(strcasecmp(fs::path(sPath).filename().c_str(), kFiles[tFile.nFile].szFile) == 0, sPath);
    }
    return tOut;
}
std::string Join(const std::vector<std::string>& as) {
    std::string s;
    for (const std::string& sOne : as) {
        s += (s.empty() ? "" : "; ") + sOne;
    }
    return s;
}

using Do = ModVerdict::Do;
using Why = ModVerdict::Why;

// The lines of Median XL 2012's own that count, as in its package.
const std::string kMedianIni =
    "[D2SE]\r\nCreatedFor=2.2.0\r\n[Protected]\r\nD2Core=1.13c\r\nModName=Median XL\r\nModTitle=Median XL\r\n"
    "ModMajorVersion=2012\r\nModMinorVersion=_v005\r\nModUseD2SE=0\r\nD2SEDllName=\r\nModUseD2SEUtility=0\r\n"
    "ModUseNefex=0\r\nModUseD2Mod=0\r\nModUseD2Extra=0\r\n#ModDll1=\r\n#ModDll1=x.dll\r\nModAllowPlugY=1\r\n"
    "ModUsePatch_D2=1\r\n#ModMPQ1=\r\n[END-Protected]\r\n";

void TestJudge() {
    const int64_t nOriginal = g_tOriginalPatch.nSize;
    // The four rows of the design's table.
    Judged t = Judge({{"patch_d2.mpq", 168375551}});
    CHECK(t.t.eDo == Do::Take && t.asRounds.empty() && t.t.tNotes.sName.empty() && !t.t.tNotes.bDataLeftOut);
    CHECK_IS(t.sTake, "patch_d2.mpq");

    const std::string sD2se = "D2SE_Median XL 2012-005 D2GL/";
    t = Judge({{sD2se + "d2gl.mpq", 3116739}, {sD2se + "D2SE_SETUP.ini", 4688}, {sD2se + "data/", 0},
               {sD2se + "data/local.zip", 9}, {sD2se + "glide3x.dll", 1235968}, {sD2se + "patch_d2.mpq", 168375551},
               {sD2se + "PlugY.dll", 321024}, {sD2se + "SGD2FreeRes.dll", 317440}, {sD2se + "SGD2FreeRes.mpq", 1254845}},
              {}, {{sD2se + "D2SE_SETUP.ini", kMedianIni}});
    CHECK(t.t.eDo == Do::Take && t.t.tNotes.asUnknown.empty() && t.t.tNotes.bDataLeftOut);
    CHECK_IS(t.sTake, sD2se + "patch_d2.mpq");
    CHECK_IS(t.t.tNotes.sName, "Median XL 2012");
    CHECK_IS(Join(t.asRounds), "ini " + sD2se + "D2SE_SETUP.ini");

    std::vector<std::pair<std::string, int64_t>> aGame;
    std::set<std::string> asGame;
    for (int i = 0; i < kFileCount; i++) {
        const std::string sPath = std::string("Diablo II/") + kFiles[i].szFile;
        aGame.push_back({sPath, i == kPatchFile ? nOriginal : 1000 + i});
        asGame.insert(sPath);
    }
    for (const char* sz : {"Game.exe", "Diablo II.exe", "BlizzardError.exe", "binkw32.dll", "Storm.dll"}) {
        aGame.push_back({std::string("Diablo II/") + sz, 5});
    }
    auto aSigma = aGame;
    aSigma.push_back({"Diablo II/D2Sigma.dll", 9});
    aSigma.push_back({"Diablo II/medianxl-abc.mpq", 9});
    t = Judge(aSigma, asGame);
    CHECK(t.t.eDo == Do::Windows && t.asRounds.size() == 1);
    CHECK_IS(t.t.sWhat, "D2Sigma.dll");
    t = Judge({{"Sigma/D2Sigma.dll", 9}, {"Sigma/Engine.dll", 9}, {"Sigma/medianxl-abc.mpq", 9}});
    CHECK(t.t.eDo == Do::Windows && t.t.sWhat == "D2Sigma.dll" && t.asRounds.empty());

    auto aModded = aGame;
    aModded[static_cast<size_t>(kPatchFile)].second = 77;
    aModded[static_cast<size_t>(FindFile("d2exp"))].second = 88;
    t = Judge(aModded, asGame);
    CHECK(t.t.eDo == Do::Take && t.t.tNotes.sName.empty());
    CHECK_IS(t.sTake, "Diablo II/d2exp.mpq Diablo II/Patch_D2.mpq");

    // A plain Diablo II folder. The patch as large as the original is settled by its hash, after the copy.
    t = Judge(aGame, asGame);
    CHECK(t.t.eDo == Do::Take && t.asRounds.size() == 1);
    CHECK_IS(t.sTake, "Diablo II/Patch_D2.mpq");
    auto aPlain = aGame;
    aPlain.erase(aPlain.begin() + kPatchFile);
    t = Judge(aPlain, asGame);
    CHECK(t.t.eDo == Do::Nothing && t.t.eWhy == Why::NoMod);

    // As large as the original with another end: asked about once, and taken.
    const std::string sExp = "x/D2EXP.MPQ";
    t = Judge({{sExp, 1000 + FindFile("d2exp")}, {"x/patch_d2.mpq", 5}});
    CHECK(t.t.eDo == Do::Take);
    CHECK_IS(Join(t.asRounds), sExp);
    CHECK_IS(t.sTake, sExp + " x/patch_d2.mpq");
    t = Judge({{sExp, 1000 + FindFile("d2exp")}}, {}, {}, false);
    CHECK(t.t.eDo == Do::Take && t.asRounds.empty());
    // The mod's patch may lie among the originals already: it is never compared.
    t = Judge({{"x/patch_d2.mpq", 1000 + kPatchFile}});
    CHECK(t.t.eDo == Do::Take && t.asRounds.empty());

    // A D2SE installation: the mod's own folder first, then its ini; the originals are not asked about.
    auto aD2se = aGame;
    aD2se.push_back({"Diablo II/D2SE.exe", 9});
    aD2se.push_back({"Diablo II/MODS/Mine/D2SE_SETUP.ini", 9});
    aD2se.push_back({"Diablo II/MODS/Mine/patch_d2.mpq", 9});
    aD2se.push_back({"Diablo II/MODS/Mine/d2exp.mpq", 1000 + FindFile("d2exp")});
    t = Judge(aD2se, asGame, {{"Diablo II/MODS/Mine/D2SE_SETUP.ini", "ModName=Mine"}});
    CHECK(t.t.eDo == Do::Take && t.asRounds.size() == 2);
    CHECK_IS(t.sTake, "Diablo II/MODS/Mine/d2exp.mpq Diablo II/MODS/Mine/patch_d2.mpq");
    CHECK_IS(t.t.tNotes.sName, "Mine");
    // The root's patch is an older original, which nobody knows. Of two mods the first by path is taken.
    aD2se[static_cast<size_t>(kPatchFile)].second = 2108703;
    t = Judge(aD2se, asGame, {{"Diablo II/MODS/Mine/D2SE_SETUP.ini", "ModName=Mine"}});
    CHECK(t.t.eDo == Do::Take && t.t.tNotes.sName == "Mine");
    CHECK_IS(t.sTake, "Diablo II/MODS/Mine/d2exp.mpq Diablo II/MODS/Mine/patch_d2.mpq");
    t = Judge({{"D/Patch_D2.mpq", 2108703}, {"D/d2exp.mpq", 5}, {"D/MODS/b/patch_d2.mpq", 6}, {"D/MODS/b/D2SE_SETUP.ini", 5},
               {"D/MODS/a/D2SE_SETUP.ini", 5}, {"D/MODS/a/patch_d2.mpq", 7}});
    CHECK(t.t.eDo == Do::Take && t.t.tNotes.sName == "a");
    CHECK_IS(t.sTake, "D/MODS/a/patch_d2.mpq");
    CHECK_IS(Join(t.asRounds), "ini D/MODS/a/D2SE_SETUP.ini");
    // One that can't be taken makes way for the next, but not for the root.
    const std::string sA = "D/MODS/a/D2SE_SETUP.ini", sB = "D/MODS/b/D2SE_SETUP.ini", sC = "D/MODS/c/D2SE_SETUP.ini";
    const std::vector<std::pair<std::string, int64_t>> aThree = {
        {"D/Patch_D2.mpq", 2108703}, {sA, 5}, {"D/MODS/a/patch_d2.mpq", 6}, {sB, 5}, {"D/MODS/b/patch_d2.mpq", 7},
        {sC, 5}, {"D/MODS/c/patch_d2.mpq", 8}};
    t = Judge(aThree, {}, {{sA, "ModDll1=own.dll"}});
    CHECK(t.sTake == "D/MODS/b/patch_d2.mpq" && t.t.tNotes.sName == "b");
    CHECK_IS(Join(t.asRounds), "ini " + sA + "; ini " + sB);
    t = Judge(aThree, {}, {{sA, "ModDll1=own.dll"}, {sB, "ModMPQ1=x.mpq"}});
    CHECK(t.sTake == "D/MODS/c/patch_d2.mpq" && t.asRounds.size() == 3);
    t = Judge(aThree, {}, {{sA, "ModDll1=own.dll"}, {sB, "ModMPQ1=x.mpq"}, {sC, "D2Core=1.09b"}});
    CHECK(t.t.eDo == Do::NotYet && t.t.eWhy == Why::OldCore && t.asRounds.size() == 3);
    auto aNeeds = aThree;
    aNeeds.push_back({"D/MODS/a/D2Mod.dll", 5});
    CHECK(Judge(aNeeds).sTake == "D/MODS/b/patch_d2.mpq");
    t = Judge(aNeeds, {}, {{sB, "ModMPQ1=x.mpq"}, {sC, "D2Core=1.09b"}});
    CHECK(t.t.eDo == Do::Windows && t.t.sWhat == "D2Mod.dll");
    // An ini without an archive beside it changes nothing.
    t = Judge({{"D/patch_d2.mpq", 5}, {"D/MODS/a/D2SE_SETUP.ini", 5}});
    CHECK(t.sTake == "D/patch_d2.mpq" && t.asRounds.empty());
    aD2se[static_cast<size_t>(kPatchFile)].second = nOriginal;
    // The same with archives of its own alone.
    t = Judge({aD2se.begin(), aD2se.end() - 2}, asGame, {{"Diablo II/MODS/Mine/D2SE_SETUP.ini", "ModMPQ1=Mine.mpq"}});
    CHECK(t.t.eDo == Do::NotYet && t.t.eWhy == Why::OwnArchives);

    // Videos are never taken or compared, and alone they are no mod.
    t = Judge({{"x/d2video.mpq", 5}});
    CHECK(t.t.eDo == Do::Nothing && t.t.eWhy == Why::NoMod);
    t = Judge({{"x/d2video.mpq", 5}, {"x/D2XVIDEO.MPQ", 1000 + FindFile("d2xvideo")}, {"x/d2data.mpq", 5}});
    CHECK(t.t.eDo == Do::Take && t.asRounds.empty());
    CHECK_IS(t.sTake, "x/d2data.mpq");

    // Programs nobody knows.
    t = Judge({{"Ünï/patch_d2.mpq", 5}, {"Ünï/Own.DLL", 5}, {"Ünï/Own.exe", 5}, {"Ünï/sub/Other.dll", 5}});
    CHECK(t.t.eDo == Do::Take && t.t.tNotes.sName == "Ünï");
    CHECK_IS(Join(t.t.tNotes.asUnknown), "Own.DLL");
    t = Judge({{"x/patch_d2.mpq", 5}, {"x/d2mod.DLL", 5}});
    CHECK(t.t.eDo == Do::Windows && t.t.sWhat == "d2mod.DLL");
    t = Judge({{"x/patch_d2.mpq", 5}, {"x/sub/D2Mod.dll", 5}});
    CHECK(t.t.eDo == Do::Take);
    t = Judge({{"x/Own.dll", 5}});
    CHECK(t.t.eDo == Do::Windows && t.t.sWhat == "Own.dll");
    t = Judge({{"x/PlugY.dll", 5}, {"x/BH.dll", 5}, {"x/D2HD.dll", 5}, {"x/ddraw.dll", 5}, {"x/D2MultiResGame.dll", 5}});
    CHECK(t.t.eDo == Do::Nothing && t.t.eWhy == Why::NoMod);

    // The rest.
    t = Judge({{"x/data/", 0}});
    CHECK(t.t.eDo == Do::NotYet && t.t.eWhy == Why::OnlyData);
    t = Judge({{"mod.zip", 5}});
    CHECK(t.t.eDo == Do::Nothing && t.t.eWhy == Why::Zip);
    for (const std::string& s : {std::string(), std::string("/"), std::string("//"), std::string("x"), std::string("\xFF/\xFE"),
                                 std::string("patch_d2.mpq/"), std::string("patch_d2"), std::string("x/.mpq")}) {
        t = Judge({{s, 5}});
        CHECK_FOR(t.t.eDo == Do::Nothing && t.t.eWhy == Why::NoMod, s);
    }
    CHECK(Judge({}).t.eDo == Do::Nothing);
}

void TestSetupIni() {
    const std::string sPath = "x/d2se_setup.INI";
    const auto With = [&](const std::string& sIni) {
        return Judge({{"x/patch_d2.mpq", 5}, {sPath, 5}}, {}, {{sPath, sIni}}).t;
    };
    const struct {
        const char* szIni;
        const char* szNeeds;
    } aNeeds[] = {
        {"ModDll1=a.dll", "a.dll"},        {"ModDll2=b.dll\r\n", "b.dll"},      {" moddll3 = c.dll \n", "c.dll"},
        {"ModUseD2SE=1", "D2SE.dll"},      {"ModUseD2SE=1\nD2SEDllName=q.dll", "q.dll"},
        {"ModUseD2Mod=1", "D2Mod.dll"},    {"ModUseD2Extra=1", "D2Extra.dll"},  {"ModUseNefex=1", "Nefex.dll"},
        {"ModUseD2SEUtility=1", "D2SEUtility.dll"},
    };
    for (const auto& t : aNeeds) {
        const ModVerdict tVerdict = With(t.szIni);
        CHECK_FOR(tVerdict.eDo == Do::Windows && tVerdict.sWhat == t.szNeeds, t.szIni);
        CHECK_FOR(With(std::string("#") + t.szIni).eDo == Do::Take, t.szIni);
    }
    for (const char* sz : {"", "ModUseD2SE=0\nModDll1=\nModMPQ1=", "D2Core=1.10f", "D2Core=1.13c", "D2Core=", "=1\n==\n=",
                           "D2SEDllName=q.dll"}) {
        CHECK_FOR(With(sz).eDo == Do::Take && With(sz).tNotes.sName == "x", sz);
    }
    for (const char* sz : {"ModMPQ1=a.mpq", "ModMPQ2=a.mpq", "ModMPQ3=a.mpq\nD2Core=1.07"}) {
        CHECK_FOR(With(sz).eDo == Do::NotYet && With(sz).eWhy == Why::OwnArchives, sz);
    }
    for (const char* sz : {"D2Core=1.07", "D2Core=1.08", "D2Core=1.09b", "D2Core=1.09d\r"}) {
        CHECK_FOR(With(sz).eDo == Do::NotYet && With(sz).eWhy == Why::OldCore, sz);
    }
    CHECK_IS(With("ModName=M\xE9" "d\r\nModMajorVersion=2").tNotes.sName, "Méd 2");
    CHECK_IS(With("ModName=Only").tNotes.sName, "Only");
    std::string sJunk(1 << 20, '=');
    for (size_t i = 0; i < sJunk.size(); i += 7) {
        sJunk[i] = "\n\0#\xFF"[i / 7 % 4];
    }
    CHECK(With(sJunk).eDo == Do::Take);
    CHECK(With(sJunk + "\nModUseD2Mod=1").eDo == Do::Windows);
}

// ---- adding and removing ----

const std::string kPatch = TestArchive::Make(3000, 21), kExp = TestArchive::Make(2500, 22);

std::string Sha(const std::string& s) {
    Sha256Sum tSum;
    tSum.Add(s.data(), s.size());
    std::string sOut;
    for (const uint8_t n : tSum.End()) {
        char sz[3];
        snprintf(sz, sizeof(sz), "%02x", n);
        sOut += sz;
    }
    return sOut;
}

IncomingMod SomeMod(bool bExp = true) {
    IncomingMod tMod;
    tMod.aFiles = {{kPatchFile, static_cast<int64_t>(kPatch.size()), 7}};
    if (bExp) {
        tMod.aFiles.push_back({FindFile("d2exp"), static_cast<int64_t>(kExp.size()), -8});
    }
    tMod.tNotes.sName = "Some mod";
    tMod.tNotes.asUnknown = {"a.dll", "b.dll"};
    tMod.tNotes.bDataLeftOut = true;
    return tMod;
}

void Send(const Place& t, int nFile, const std::string& sData, int64_t nTime) {
    PartWriter tWriter;
    CHECK(tWriter.Open(IncomingDir(t.t), nFile, static_cast<int64_t>(sData.size()), nTime, 0) == PartResult::Ok);
    CHECK(tWriter.Write(sData.data(), sData.size()) == PartResult::Ok && tWriter.Sync() == PartResult::Ok);
    CHECK(FinishPart(IncomingDir(t.t), nFile, true) == PartResult::Ok);
}

// .new as it is when "Mod found" shows.
void Find(const Place& t) {
    CHECK(StartIncoming(t.t, SomeMod()) == ModResult::Ok && LookAtIncoming(t.t) == Incoming::Coming);
    Send(t, kPatchFile, kPatch, 7);
    Send(t, FindFile("d2exp"), kExp, -8);
    CHECK(FinishIncoming(t.t) == ModResult::Ok && LookAtIncoming(t.t) == Incoming::Found);
}

std::map<std::string, std::string> Contents(const std::string& sDir) {
    std::map<std::string, std::string> a;
    if (fs::exists(sDir)) {
        for (const auto& tEntry : fs::recursive_directory_iterator(sDir)) {
            a[tEntry.path().string()] = tEntry.is_regular_file() ? ReadFile(tEntry.path().string()) : "";
        }
    }
    return a;
}

std::string Games(const Place& t) {
    std::string s;
    for (const GameInfo& g : ListGames(t.t)) {
        s += g.sId + (g.bInstalled ? "+" : "-") + std::to_string(g.nCharacters) + " ";
    }
    return s;
}

bool HasLeftovers(const Place& t) {
    const std::string sTree = t.Tree();
    return sTree.find("/.gone-") != std::string::npos || sTree.find("/.new") != std::string::npos ||
           sTree.find("/source") != std::string::npos || sTree.find("/commit") != std::string::npos ||
           sTree.find(".new\n") != std::string::npos;
}

void TestIncoming() {
    Place t;
    CHECK(StartIncoming(t.t, IncomingMod()) != ModResult::Ok || LookAtIncoming(t.t) == Incoming::None);
    CHECK(FinishIncoming(t.t) == ModResult::NotThere);
    CHECK(StartIncoming(t.t, SomeMod()) == ModResult::Ok);
    IncomingMod tMod;
    CHECK(LookAtIncoming(t.t, &tMod) == Incoming::Coming && tMod.aFiles.size() == 2 && tMod.sPatchSha.empty());
    CHECK(tMod.aFiles[1].nModifiedMs == -8 && tMod.aFiles[1].nSize == 2500 && tMod.tNotes.bDataLeftOut);
    CHECK(tMod.tNotes.sName == "Some mod" && Join(tMod.tNotes.asUnknown) == "a.dll; b.dll");
    std::string sId;
    CHECK(FinishIncoming(t.t) == ModResult::NotThere && DropIncoming(t.t) == ModResult::NotThere);
    CHECK(AddMod(t.t, "x", &sId) == ModResult::NotThere);
    Send(t, kPatchFile, kPatch, 7);
    CHECK(FinishIncoming(t.t) == ModResult::NotThere);
    // The same mod again goes on; what came in stays, and so does a part.
    WriteFile(IncomingDir(t.t) + "/d2exp.mpq.part", "x");
    CHECK(StartIncoming(t.t, SomeMod()) == ModResult::Ok);
    CHECK(fs::exists(IncomingDir(t.t) + "/d2exp.mpq.part") && fs::exists(IncomingDir(t.t) + "/Patch_D2.mpq"));
    Send(t, FindFile("d2exp"), kExp, -8);
    CHECK(LookAtIncoming(t.t) == Incoming::Coming);  // the hash is not taken yet
    CHECK(AddMod(t.t, "x", &sId) == ModResult::NotThere);
    CHECK(FinishIncoming(t.t) == ModResult::Ok && LookAtIncoming(t.t, &tMod) == Incoming::Found);
    CHECK_IS(tMod.sPatchSha, Sha(kPatch));
    CHECK(StartIncoming(t.t, SomeMod()) == ModResult::Ok && LookAtIncoming(t.t) == Incoming::Found);
    // Another one takes its place.
    CHECK(StartIncoming(t.t, SomeMod(false)) == ModResult::Ok && LookAtIncoming(t.t) == Incoming::Coming);
    CHECK(!fs::exists(IncomingDir(t.t) + "/Patch_D2.mpq"));
    Send(t, kPatchFile, kPatch, 7);
    CHECK(FinishIncoming(t.t) == ModResult::Ok);
    // One that is damaged goes, and has to come again.
    WriteFile(IncomingDir(t.t) + "/Patch_D2.mpq", kPatch.substr(0, 2000));
    CHECK(LookAtIncoming(t.t) == Incoming::Coming && FinishIncoming(t.t) == ModResult::Damaged);
    CHECK(!fs::exists(IncomingDir(t.t) + "/Patch_D2.mpq") && LookAtIncoming(t.t, &tMod) == Incoming::Coming);
    CHECK(tMod.sPatchSha.empty());
    Send(t, kPatchFile, kPatch, 7);
    CHECK(LookAtIncoming(t.t) == Incoming::Coming && FinishIncoming(t.t) == ModResult::Ok);
    CHECK(DropIncoming(t.t) == ModResult::Ok && LookAtIncoming(t.t) == Incoming::None && !HasLeftovers(t));

    // The patch is the original after all: it is struck, and without anything else nothing is left.
    const PatchId tOriginal = g_tOriginalPatch;
    Sha256Sum tSum;
    tSum.Add(kPatch.data(), kPatch.size());
    g_tOriginalPatch = {static_cast<int64_t>(kPatch.size()), tSum.End()};
    CHECK(StartIncoming(t.t, SomeMod()) == ModResult::Ok);
    Send(t, kPatchFile, kPatch, 7);
    Send(t, FindFile("d2exp"), kExp, -8);
    CHECK(FinishIncoming(t.t) == ModResult::Ok && LookAtIncoming(t.t, &tMod) == Incoming::Found);
    CHECK(tMod.aFiles.size() == 1 && tMod.sPatchSha.empty() && !fs::exists(IncomingDir(t.t) + "/Patch_D2.mpq"));
    CHECK(AddMod(t.t, "Exp", &sId) == ModResult::Ok && sId == "exp" && IsInstalled(t.t, "exp"));
    IncomingMod tVideo = SomeMod(false);
    tVideo.aFiles.push_back({FindFile("d2video"), 2500, 1});
    CHECK(StartIncoming(t.t, tVideo) == ModResult::Ok);
    Send(t, kPatchFile, kPatch, 7);
    Send(t, FindFile("d2video"), kExp, 1);
    CHECK(FinishIncoming(t.t) == ModResult::NothingLeft && LookAtIncoming(t.t) == Incoming::None);
    CHECK(!HasLeftovers(t));
    g_tOriginalPatch = tOriginal;

    // A source that makes no sense is none.
    for (const std::string& s : {std::string(), std::string("Name=x\n"), std::string("File=d2exp 5\n"), std::string("File=\n"),
                                 std::string("File=../x 5 5\n"), std::string("File=d2exp 5 5\nFile=d2exp 5 5\n"),
                                 std::string("File=d2exp -5 5\n"), std::string("File=d2exp 5 x\n"), std::string("File=d2exp 5 5")}) {
        WriteFile(IncomingDir(t.t) + "/source", s);
        CHECK_FOR(LookAtIncoming(t.t) == Incoming::None && AddMod(t.t, "x", &sId) == ModResult::NotThere, s);
    }
}

void TestDropComing() {
    for (const bool bOne : {false, true}) {
        Place t(bOne);
        const std::string sFor = bOne ? "one folder" : "two halves";
        const auto Stays = [&](Incoming eWant) {
            const auto aBefore = Contents(t.sDir);
            return LookAtIncoming(t.t) == eWant && !DropComing(t.t) && Contents(t.sDir) == aBefore;
        };
        CHECK_FOR(Stays(Incoming::None), sFor);
        t.Install("other", "Other");
        t.Leave("mine", "Mine", 2);
        WriteFile(GameSaveDir(t.t, "") + "/Hero.d2s", "hero");
        CHECK_FOR(Stays(Incoming::None), sFor);
        const auto aRest = Contents(t.sDir);
        WriteFile(IncomingDir(t.t) + "/source", "Name=x\n");
        CHECK_FOR(Stays(Incoming::None), sFor);
        fs::remove_all(IncomingDir(t.t));

        // Nothing in yet; one archive and a part; all there without the hash.
        for (const int nIn : {0, 1, 2}) {
            CHECK_FOR(StartIncoming(t.t, SomeMod()) == ModResult::Ok, sFor);
            if (nIn > 0) {
                Send(t, kPatchFile, kPatch, 7);
                WriteFile(IncomingDir(t.t) + "/d2exp.mpq.part", "x");
            }
            if (nIn > 1) {
                Send(t, FindFile("d2exp"), kExp, -8);
            }
            CHECK_FOR(LookAtIncoming(t.t) == Incoming::Coming && DropComing(t.t), sFor);
            CHECK_FOR(Contents(t.sDir) == aRest && !DropComing(t.t), sFor);
        }

        Find(t);
        CHECK_FOR(Stays(Incoming::Found), sFor);
        ModIni tIni;
        tIni.sName = "Mine";
        tIni.aArchives = {{kPatchFile, 3000}, {FindFile("d2exp"), 2500}};
        tIni.sPatchSha = Sha(kPatch);
        WriteFile(IncomingDir(t.t) + "/commit", "Id=mine\n" + ModIniText(tIni));
        CHECK_FOR(Stays(Incoming::Adding), sFor);
        fs::remove_all(IncomingDir(t.t));

        // A link in .new goes, and what it leads to stays. A link in the place of .new or Mods is left alone.
        const std::string sAway = t.sDir + "/away";
        WriteFile(sAway + "/keep", "keep");
        CHECK_FOR(StartIncoming(t.t, SomeMod()) == ModResult::Ok, sFor);
        fs::create_directory_symlink(sAway, IncomingDir(t.t) + "/link");
        CHECK_FOR(DropComing(t.t) && !HasLeftovers(t) && ReadFile(sAway + "/keep") == "keep", sFor);
        CHECK_FOR(StartIncoming(t.t, SomeMod()) == ModResult::Ok, sFor);
        fs::rename(IncomingDir(t.t), sAway + "/new");
        fs::create_directory_symlink(sAway + "/new", IncomingDir(t.t));
        CHECK_FOR(Stays(Incoming::Coming), sFor);
        fs::remove(IncomingDir(t.t));
        fs::rename(sAway + "/new", IncomingDir(t.t));
        fs::rename(t.t.sDataDir + "/Mods", sAway + "/Mods");
        fs::create_directory_symlink(sAway + "/Mods", t.t.sDataDir + "/Mods");
        CHECK_FOR(Stays(Incoming::Coming), sFor);
    }
}

void TestAdd() {
    for (const bool bOne : {false, true}) {
        const std::string sFor = bOne ? "one folder" : "two halves";
        Place t(bOne);
        WriteFile(GameSaveDir(t.t, "") + "/Mine.d2s", "vanilla");
        Find(t);
        WriteFile(IncomingDir(t.t) + "/stray", "x");
        std::string sId = "as it was";
        CHECK_FOR(AddMod(t.t, " ", &sId) == ModResult::BadName && sId == "as it was", sFor);
        CHECK_FOR(LookAtIncoming(t.t) == Incoming::Found, sFor);
        CHECK_FOR(AddMod(t.t, "  Some Mod! ", &sId) == ModResult::Ok, sFor);
        CHECK_IS(sId, "some-mod");
        CHECK_FOR(!HasLeftovers(t) && LookAtIncoming(t.t) == Incoming::None, sFor);
        ModIni tIni;
        ModState tState;
        CHECK_FOR(ReadModIni(t.t, sId, &tIni) && tIni.sName == "Some Mod!" && tIni.sPatchSha == Sha(kPatch), sFor);
        CHECK_FOR(ReadModState(t.t, sId, &tState) && tState.sName == "Some Mod!" && !tState.bHasLimits, sFor);
        CHECK_FOR(ReadFile(GameDataDir(t.t, sId) + "/Patch_D2.mpq") == kPatch, sFor);
        CHECK_FOR(ReadFile(GameDataDir(t.t, sId) + "/d2exp.mpq") == kExp, sFor);
        CHECK_IS(Games(t), "+1 some-mod+0 ");

        // Another name with the same id, and the same name.
        Find(t);
        CHECK_FOR(AddMod(t.t, "some mod!", &sId) == ModResult::BadName, sFor);
        CHECK_FOR(AddMod(t.t, "some mod", &sId) == ModResult::Ok && sId == "some-mod-2", sFor);

        // The files are gone and the characters are here: the same name takes them over, without the old limits.
        for (const auto& tEntry : fs::directory_iterator(GameDataDir(t.t, "some-mod"))) {
            if (tEntry.path().extension() == ".mpq") {
                fs::remove(tEntry.path());
            }
        }
        const std::string sHalf = GamePlayerDir(t.t, "some-mod");
        WriteFile(sHalf + "/Save/Hero.d2s", "hero");
        WriteFile(sHalf + "/Save backup/Hero 1/Hero.d2s", "old hero");
        WriteFile(sHalf + "/default.key", "keys");
        WriteFile(GameDataDir(t.t, "some-mod") + "/PATCH_D2.MPQ", "an old one");
        WriteFile(GameDataDir(t.t, "some-mod") + "/d2sfx.mpq", kExp);
        tState.bHasLimits = true;
        CHECK_FOR(WriteModState(t.t, "some-mod", tState), sFor);
        Find(t);
        CHECK_FOR(AddMod(t.t, "SOME MOD!", &sId) == ModResult::Ok && sId == "some-mod" && IsInstalled(t.t, sId), sFor);
        CHECK_FOR(ReadModState(t.t, sId, &tState) && tState.sName == "SOME MOD!" && !tState.bHasLimits, sFor);
        CHECK_FOR(!fs::exists(GameDataDir(t.t, sId) + "/PATCH_D2.MPQ") && !fs::exists(GameDataDir(t.t, sId) + "/d2sfx.mpq"), sFor);
        CHECK_FOR(ReadFile(sHalf + "/Save/Hero.d2s") == "hero" && ReadFile(sHalf + "/default.key") == "keys", sFor);
        CHECK_FOR(ReadFile(sHalf + "/Save backup/Hero 1/Hero.d2s") == "old hero" && !HasLeftovers(t), sFor);

        // Removed with everything, and nothing beside it. Links are not followed.
        WriteFile(t.sDir + "/outside/keep", "x");
        fs::create_directory_symlink(t.sDir + "/outside", sHalf + "/Save/link");
        fs::create_symlink(t.sDir + "/outside/keep", GameDataDir(t.t, sId) + "/link");
        CHECK_FOR(!RemoveMod(t.t, "") && !RemoveMod(t.t, "..") && RemoveMod(t.t, "never-there"), sFor);
        CHECK_IS(Games(t), "+1 some-mod-2+0 some-mod+1 ");
        CHECK_FOR(RemoveMod(t.t, "some-mod"), sFor);
        CHECK_IS(Games(t), "+1 some-mod-2+0 ");
        CHECK_FOR(!HasLeftovers(t) && ReadFile(t.sDir + "/outside/keep") == "x", sFor);
        CHECK_FOR(!fs::exists(sHalf) && ReadFile(GameSaveDir(t.t, "") + "/Mine.d2s") == "vanilla", sFor);

        // A folder nobody knows is left alone, also when its id is what the name gives.
        WriteFile(t.t.sDataDir + "/Mods/other/x", "x");
        Find(t);
        CHECK_FOR(AddMod(t.t, "other", &sId) == ModResult::Ok && sId == "other-2", sFor);
        CHECK_FOR(ReadFile(t.t.sDataDir + "/Mods/other/x") == "x", sFor);

        // An archive that is damaged between "Mod found" and "Add mod".
        Find(t);
        WriteFile(IncomingDir(t.t) + "/d2exp.mpq", "damaged");
        CHECK_FOR(AddMod(t.t, "new", &sId) == ModResult::Damaged && LookAtIncoming(t.t) == Incoming::Coming, sFor);
        CHECK_FOR(!fs::exists(IncomingDir(t.t) + "/d2exp.mpq") && fs::exists(IncomingDir(t.t) + "/Patch_D2.mpq"), sFor);
        Send(t, FindFile("d2exp"), kExp, -8);
        CHECK_FOR(FinishIncoming(t.t) == ModResult::Ok && AddMod(t.t, "new", &sId) == ModResult::Ok && sId == "new", sFor);
    }
}

// The folders were one before and are two now: the characters beside the archives stay where they are.
void TestAddBesideSave() {
    Place t;
    t.Leave("mine", "Mine", 0);
    WriteFile(GameDataDir(t.t, "mine") + "/Save/Hero.d2s", "hero");
    Find(t);
    std::string sId;
    CHECK(AddMod(t.t, "Mine", &sId) == ModResult::Ok && sId == "mine" && IsInstalled(t.t, "mine") && !HasLeftovers(t));
    CHECK_IS(ReadFile(GameDataDir(t.t, "mine") + "/Save/Hero.d2s"), "hero");
}

// A commit cut off after nMoved archives, with one of them damaged since, or cut short itself.
void TestCommit() {
    for (const int nMoved : {0, 1, 2}) {
        for (const int nBad : {-1, 0, 1}) {
            for (const bool bTidy : {false, true}) {
                const std::string sFor = std::to_string(nMoved) + " " + std::to_string(nBad) + (bTidy ? " tidy" : " add");
                Place t(true);
                t.Leave("mine", "Mine", 2);
                const auto aSaves = Contents(GameSaveDir(t.t, "mine"));
                Find(t);
                ModIni tIni;
                tIni.sName = "Mine";
                tIni.aArchives = {{kPatchFile, 3000}, {FindFile("d2exp"), 2500}};
                tIni.sPatchSha = Sha(kPatch);
                WriteFile(IncomingDir(t.t) + "/commit", "Id=mine\n" + ModIniText(tIni));
                const char* const aszFiles[] = {"/Patch_D2.mpq", "/d2exp.mpq"};
                for (int i = 0; i < nMoved; i++) {
                    fs::rename(IncomingDir(t.t) + aszFiles[i], GameDataDir(t.t, "mine") + aszFiles[i]);
                }
                if (nBad >= 0) {
                    WriteFile((nBad < nMoved ? GameDataDir(t.t, "mine") : IncomingDir(t.t)) + aszFiles[nBad], "damaged");
                }
                CHECK_FOR(LookAtIncoming(t.t) == Incoming::Adding && DropIncoming(t.t) == ModResult::NotThere, sFor);
                CHECK_FOR(StartIncoming(t.t, SomeMod(false)) == ModResult::NotThere, sFor);
                std::string sId;
                if (bTidy) {
                    TidyMods(t.t);
                } else {
                    CHECK_FOR(AddMod(t.t, "", &sId) == (nBad < 0 ? ModResult::Ok : ModResult::Damaged), sFor);
                }
                CHECK_FOR(Contents(GameSaveDir(t.t, "mine")) == aSaves, sFor);
                if (nBad >= 0) {
                    IncomingMod tMod;
                    CHECK_FOR(LookAtIncoming(t.t, &tMod) == Incoming::Coming && tMod.sPatchSha.empty(), sFor);
                    CHECK_FOR(ReadFile(IncomingDir(t.t) + aszFiles[1 - nBad]) == (nBad ? kPatch : kExp), sFor);
                    CHECK_FOR(!fs::exists(IncomingDir(t.t) + aszFiles[nBad]) && !IsInstalled(t.t, "mine"), sFor);
                    CHECK_FOR(!fs::exists(GameDataDir(t.t, "mine") + aszFiles[nBad]), sFor);
                    Send(t, tMod.aFiles[static_cast<size_t>(nBad)].nFile, nBad ? kExp : kPatch, nBad ? -8 : 7);
                    CHECK_FOR(FinishIncoming(t.t) == ModResult::Ok && AddMod(t.t, "mine", &sId) == ModResult::Ok, sFor);
                    CHECK_FOR(sId == "mine", sFor);
                }
                CHECK_FOR(IsInstalled(t.t, "mine") && !HasLeftovers(t), sFor);
                CHECK_FOR(Contents(GameSaveDir(t.t, "mine")) == aSaves, sFor);
            }
        }
    }
    // One that was cut short does not count: "Mod found" is offered again.
    Place t(true);
    Find(t);
    WriteFile(IncomingDir(t.t) + "/commit", "Id=mine\nVersion=1\nName=Mi");
    TidyMods(t.t);
    std::string sId;
    CHECK(LookAtIncoming(t.t) == Incoming::Found && AddMod(t.t, "Mine", &sId) == ModResult::Ok && sId == "mine");
    // Removed while its adding was cut off: it does not come back.
    Find(t);
    ModIni tIni;
    CHECK(ReadModIni(t.t, "mine", &tIni));
    WriteFile(IncomingDir(t.t) + "/commit", "Id=mine\n" + ModIniText(tIni));
    CHECK(RemoveMod(t.t, "mine"));
    TidyMods(t.t);
    CHECK_IS(Games(t), "+0 ");
    CHECK(!HasLeftovers(t));
}

void TestTidy() {
    for (const bool bOne : {false, true}) {
        Place t(bOne);
        Find(t);
        for (const std::string& sHalf : {t.t.sDataDir, t.t.sSharedDir}) {
            WriteFile(sHalf + "/Mods/.gone-x-1/Save/a", "x");
            WriteFile(sHalf + "/Mods/unknown/a", "x");
        }
        const auto Age = [&](const std::string& sName, int nDays) {
            struct timespec aTimes[2] = {};
            aTimes[0].tv_sec = aTimes[1].tv_sec = time(nullptr) - nDays * 24 * 3600 - 60;
            CHECK(utimensat(AT_FDCWD, (IncomingDir(t.t) + sName).c_str(), aTimes, 0) == 0);
        };
        for (const char* sz : {"", "/source", "/Patch_D2.mpq"}) {
            Age(sz, 8);
        }
        Age("/d2exp.mpq", 6);
        TidyMods(t.t);
        CHECK(LookAtIncoming(t.t) == Incoming::Found && t.Tree().find(".gone-") == std::string::npos);
        CHECK(fs::exists(t.t.sDataDir + "/Mods/unknown/a") && fs::exists(t.t.sSharedDir + "/Mods/unknown/a"));
        Age("/d2exp.mpq", 8);
        TidyMods(t.t);
        CHECK(LookAtIncoming(t.t) == Incoming::None && !HasLeftovers(t));
    }
}

// ---- cut off, and out of space, at every step ----

int g_nStep, g_nFaultAt, g_nFaults;
bool g_bCrash;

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

// Runs Do on what Prepare makes, broken off at each step in turn: by a crash, by one refusal of the disk, and by a disk
// that takes nothing from there on. Look gets the place right after it, and says whether all is well.
void AtEachStep(const std::string& sFor, bool bOne, const std::function<void(const Place&)>& Prepare,
                const std::function<void(const Place&)>& Run, const std::function<void(const Place&, const std::string&)>& Look) {
    int nSteps = 0;
    {
        Place t(bOne);
        Prepare(t);
        g_nStep = g_nFaultAt = 0;
        g_pfnModFault = Fault;
        Run(t);
        g_pfnModFault = nullptr;
        nSteps = g_nStep;
    }
    CHECK_FOR(nSteps > 3, sFor);
    for (int i = 1; i <= nSteps; i++) {
        for (const int nHow : {0, 1, 100000}) {
            const std::string sStep = sFor + (bOne ? ", one folder" : "") + ", step " + std::to_string(i) + ", how " + std::to_string(nHow);
            Place t(bOne);
            Prepare(t);
            g_nStep = 0;
            g_nFaultAt = i;
            g_bCrash = nHow == 0;
            g_nFaults = nHow == 0 ? 1 : nHow;
            g_pfnModFault = Fault;
            if (g_bCrash) {
                fflush(stdout);
                const pid_t nChild = fork();
                if (nChild == 0) {
                    Run(t);
                    _exit(0);
                }
                int nStatus = 0;
                CHECK_FOR(nChild > 0 && waitpid(nChild, &nStatus, 0) == nChild && WEXITSTATUS(nStatus) == 9, sStep);
            } else {
                Run(t);
            }
            g_pfnModFault = nullptr;
            Look(t, sStep);
        }
    }
}

const std::map<std::string, std::string> kSaves = {{"Hero.d2s", "hero"}, {"Hero.key", "keys"}, {"Dir/Old.d2s", "old"}};

void PutSaves(const Place& t, const std::string& sId) {
    for (const auto& tSave : kSaves) {
        WriteFile(GameSaveDir(t.t, sId) + "/" + tSave.first, tSave.second);
    }
}

bool SavesAreWhole(const Place& t, const std::string& sId) {
    return std::all_of(kSaves.begin(), kSaves.end(), [&](const auto& tSave) {
        return ReadFile(GameSaveDir(t.t, sId) + "/" + tSave.first) == tSave.second;
    });
}

void TestFaults() {
    for (const bool bOne : {false, true}) {
        // Added new, and taken over with characters and what is left of the old archives.
        for (const bool bOver : {false, true}) {
            const auto Prepare = [&](const Place& t) {
                PutSaves(t, "");
                if (bOver) {
                    PutSaves(t, "mine");
                    ModState tState;
                    tState.sName = "Mine";
                    CHECK(WriteModState(t.t, "mine", tState));
                    WriteFile(GameDataDir(t.t, "mine") + "/patch_d2.mpq", kExp);
                    WriteFile(GameDataDir(t.t, "mine") + "/d2sfx.mpq", kExp);
                    WriteFile(GameDataDir(t.t, "mine") + "/mod.ini", "broken");
                }
                Find(t);
            };
            const auto Run = [](const Place& t) {
                std::string sId;
                AddMod(t.t, "Mine", &sId);
            };
            const auto Look = [&](const Place& t, const std::string& sStep) {
                const auto Saves = [&] { return SavesAreWhole(t, "") && (!bOver || SavesAreWhole(t, "mine")); };
                CHECK_FOR(Saves(), sStep);
                const Incoming eIncoming = LookAtIncoming(t.t);
                const bool bIn = IsInstalled(t.t, "mine");
                CHECK_FOR(bIn || eIncoming == Incoming::Found || (bOne && eIncoming == Incoming::Adding), sStep);
                CHECK_FOR(!bIn || eIncoming == Incoming::None || (bOne && eIncoming == Incoming::Adding), sStep);
                const std::string sGames = Games(t);
                CHECK_FOR(sGames == "+1 " || sGames == (bOver ? "+1 mine-1 " : "+1 mine-0 ") ||
                              sGames == (bOver ? "+1 mine+1 " : "+1 mine+0 "), sStep + ": " + sGames);
                TidyMods(t.t);
                CHECK_FOR(Saves(), sStep);
                std::string sId = "mine";
                if (!IsInstalled(t.t, "mine")) {
                    CHECK_FOR(LookAtIncoming(t.t) == Incoming::Found, sStep);
                    CHECK_FOR(AddMod(t.t, "Mine", &sId) == ModResult::Ok, sStep);
                }
                // Cut off between the new half's folder and its state.ini, an empty folder keeps the id.
                const bool bEmpty = !bOne && !bOver && sGames == "+1 " && sId == "mine-2";
                CHECK_FOR((sId == "mine" || bEmpty) && IsInstalled(t.t, sId) && !fs::exists(IncomingDir(t.t)), sStep);
                CHECK_FOR(ReadFile(GameDataDir(t.t, sId) + "/Patch_D2.mpq") == kPatch, sStep);
                CHECK_FOR(ReadFile(GameDataDir(t.t, sId) + "/d2exp.mpq") == kExp, sStep);
                CHECK_FOR(Saves() && Games(t) == "+1 " + sId + (bOver ? "+1 " : "+0 "), sStep);
                CHECK_FOR(t.Tree().find(".gone-") == std::string::npos, sStep);
            };
            AtEachStep(bOver ? "take over" : "add", bOne, Prepare, Run, Look);
        }

        // Removed: whole with its characters, or its characters alone, or gone. Never the others.
        const auto PrepareTwo = [&](const Place& t) {
            Place& tHere = const_cast<Place&>(t);
            for (const char* sz : {"mine", "other"}) {
                tHere.Install(sz, sz);
                PutSaves(t, sz);
                ModState tState;
                tState.sName = sz;
                CHECK(WriteModState(t.t, sz, tState));
            }
            PutSaves(t, "");
        };
        AtEachStep("remove", bOne, PrepareTwo, [](const Place& t) { RemoveMod(t.t, "mine"); },
                   [&](const Place& t, const std::string& sStep) {
                       const std::string sGames = Games(t);
                       const bool bHere = sGames != "+1 other+1 ";
                       CHECK_FOR(!bHere || (SavesAreWhole(t, "mine") &&
                                            (sGames == "+1 mine+1 other+1 " || (!bOne && sGames == "+1 mine-1 other+1 "))),
                                 sStep + ": " + sGames);
                       TidyMods(t.t);
                       CHECK_FOR(Games(t) == sGames && SavesAreWhole(t, "") && SavesAreWhole(t, "other"), sStep);
                       CHECK_FOR(!bHere || SavesAreWhole(t, "mine"), sStep);
                       CHECK_FOR(!HasLeftovers(t) && IsInstalled(t.t, "other"), sStep);
                       CHECK_FOR(RemoveMod(t.t, "mine") && Games(t) == "+1 other+1 ", sStep);
                       CHECK_FOR(!fs::exists(GamePlayerDir(t.t, "mine")) && !fs::exists(GameDataDir(t.t, "mine")), sStep);
                   });

        // Another mod sent over one that was found.
        AtEachStep("replace", bOne, Find, [](const Place& t) { StartIncoming(t.t, SomeMod(false)); },
                   [&](const Place& t, const std::string& sStep) {
                       IncomingMod tMod;
                       const Incoming e = LookAtIncoming(t.t, &tMod);
                       CHECK_FOR(e == Incoming::Found ? tMod.aFiles.size() == 2 : e == Incoming::None || tMod.aFiles.size() == 1,
                                 sStep);
                       TidyMods(t.t);
                       CHECK_FOR(StartIncoming(t.t, SomeMod(false)) == ModResult::Ok, sStep);
                       CHECK_FOR(LookAtIncoming(t.t) == Incoming::Coming, sStep);
                   });

        // One that came half, dropped for room.
        const auto PrepareHalf = [](const Place& t) {
            PutSaves(t, "");
            PutSaves(t, "mine");
            CHECK(StartIncoming(t.t, SomeMod()) == ModResult::Ok);
            Send(t, kPatchFile, kPatch, 7);
        };
        AtEachStep("drop", bOne, PrepareHalf, [](const Place& t) { DropComing(t.t); },
                   [&](const Place& t, const std::string& sStep) {
                       const Incoming e = LookAtIncoming(t.t);
                       CHECK_FOR(e == Incoming::None || (e == Incoming::Coming && DropComing(t.t)), sStep);
                       TidyMods(t.t);
                       CHECK_FOR(!HasLeftovers(t) && SavesAreWhole(t, "") && SavesAreWhole(t, "mine"), sStep);
                   });

        // A damaged archive while an adding is finished.
        const auto PrepareBad = [&](const Place& t) {
            PutSaves(t, "mine");
            Find(t);
            ModIni tIni;
            tIni.sName = "Mine";
            tIni.aArchives = {{kPatchFile, 3000}, {FindFile("d2exp"), 2500}};
            tIni.sPatchSha = Sha(kPatch);
            WriteFile(IncomingDir(t.t) + "/commit", "Id=mine\n" + ModIniText(tIni));
            fs::create_directories(GameDataDir(t.t, "mine"));
            fs::rename(IncomingDir(t.t) + "/Patch_D2.mpq", GameDataDir(t.t, "mine") + "/Patch_D2.mpq");
            WriteFile(IncomingDir(t.t) + "/d2exp.mpq", "damaged");
        };
        AtEachStep("undo", bOne, PrepareBad, [](const Place& t) { TidyMods(t.t); },
                   [&](const Place& t, const std::string& sStep) {
                       CHECK_FOR(SavesAreWhole(t, "mine") && !IsInstalled(t.t, "mine"), sStep);
                       TidyMods(t.t);
                       CHECK_FOR(LookAtIncoming(t.t) == Incoming::Coming && SavesAreWhole(t, "mine"), sStep);
                       CHECK_FOR(ReadFile(IncomingDir(t.t) + "/Patch_D2.mpq") == kPatch, sStep);
                       Send(t, FindFile("d2exp"), kExp, -8);
                       CHECK_FOR(FinishIncoming(t.t) == ModResult::Ok && LookAtIncoming(t.t) == Incoming::Found, sStep);
                   });
    }
}

std::string Moved(const Place& t) {
    std::string s;
    for (const MovedCharacter& m : ReadMoved(t.t, "median")) {
        s += m.sName + " " + std::to_string(m.nCrc) + (m.bOpened ? " opened " : " ") + std::to_string(static_cast<int>(m.eHow)) + ";";
    }
    return s;
}

void TestMoved() {
    Place t;
    t.Leave("median", "Median");
    const std::string sFile = GamePlayerDir(t.t, "median") + "/moved.ini";
    CHECK(Moved(t).empty() && MarkOpened(t.t, "median", "Hero", 1) && !fs::exists(sFile));
    CHECK(MergeMoved(t.t, "median", {}) && !fs::exists(sFile));
    CHECK(MergeMoved(t.t, "median", {{"Hero", 0xDEADBEEF, false, MovedHow::Brought},
                                     {"Zann", 5, false, MovedHow::WithoutMap},
                                     {"Kept", 6, false, MovedHow::KeptBack},
                                     {"No-1", 7, false, MovedHow::Refused}}));
    CHECK_IS(ReadFile(sFile), "Hero=deadbeef 0 brought\nZann=00000005 0 withoutmap\nKept=00000006 0 keptback\nNo-1=00000007 0 refused\n");
    CHECK_IS(Moved(t), "Hero 3735928559 0;Zann 5 1;Kept 6 2;No-1 7 3;");
    // Another character of that name, and the right one under another spelling.
    CHECK(MarkOpened(t.t, "median", "Hero", 1) && MarkOpened(t.t, "median", "Nobody", 5));
    CHECK_IS(Moved(t), "Hero 3735928559 0;Zann 5 1;Kept 6 2;No-1 7 3;");
    CHECK(MarkOpened(t.t, "median", "hERO", 0xDEADBEEF) && MarkOpened(t.t, "median", "Zann", 5));
    CHECK_IS(Moved(t), "Hero 3735928559 opened 0;Zann 5 opened 1;Kept 6 2;No-1 7 3;");
    // Only the lines of these change.
    CHECK(MergeMoved(t.t, "median", {{"ZANN", 9, false, MovedHow::Brought}, {"New", 1, false, MovedHow::Brought}}));
    CHECK_IS(Moved(t), "Hero 3735928559 opened 0;ZANN 9 0;Kept 6 2;No-1 7 3;New 1 0;");
    const std::string sBefore = ReadFile(sFile);
    CHECK(!MergeMoved(t.t, "median", {{"a=b", 1, false, MovedHow::Brought}}) && !MergeMoved(t.t, "..", {}));
    CHECK(!MergeMoved(t.t, "removed", {{"Hero", 1, false, MovedHow::Brought}}) && !fs::exists(t.t.sSharedDir + "/Mods/removed"));
    CHECK_IS(ReadFile(sFile), sBefore);
    // Lines that make no sense, or a second one of a name, are left out.
    WriteFile(sFile, "Good=0000000a 1 brought\nA=0000000A 1 brought\nB=0000000a 2 brought\nC=0000000a 1 \nD=0000000a 1 x\nE=\n"
                     "F=0000000a1 brought\nG=0000000 1 brought\n../x=0000000a 1 brought\ngood=0000000b 0 brought\nH=0000000a 1 brought");
    CHECK_IS(Moved(t), "Good 10 opened 0;");

    // Broken off at each step: the old lines or the new ones.
    const std::string sOld = "Hero=00000001 0 brought\nZann=00000002 1 brought\n", sNew = "Hero=00000001 1 brought\nZann=00000002 1 brought\n";
    AtEachStep("mark", false, [&](const Place& tNew) {
        WriteFile(GamePlayerDir(tNew.t, "median") + "/moved.ini", sOld);
    }, [](const Place& tNew) { MarkOpened(tNew.t, "median", "Hero", 1); }, [&](const Place& tNew, const std::string& sStep) {
        const std::string sNow = ReadFile(GamePlayerDir(tNew.t, "median") + "/moved.ini");
        CHECK_FOR(sNow == sOld || sNow == sNew, sStep);
        CHECK_FOR(MarkOpened(tNew.t, "median", "Hero", 1) && ReadFile(GamePlayerDir(tNew.t, "median") + "/moved.ini") == sNew, sStep);
        CHECK_FOR(!HasLeftovers(tNew), sStep);
    });
}

// Another character under the name of one that was brought over and opened: Opened goes before the file comes.
// A mod with a shared stash and no character is listed, counted and removed; one whose last save can't be finished stays.
void TestStash() {
    Place t;
    t.Leave("left", "Left", 0);
    fs::remove(t.t.sSharedDir + "/Mods/left/state.ini");
    CHECK(ListGames(t.t).size() == 1);
    const std::string sSave = GameSaveDir(t.t, "left"), sStash = sSave + "/SharedStash-Hardcore.d2pstash";
    StashFile::Stash tStash;
    tStash.aStacks = {{{{'r', '0', '1', ' '}}, 99}, {{{'r', '0', '2', ' '}}, 13}};
    StashFile::Bytes aBytes;
    CHECK(StashFile::Build(tStash, "left", StashFile::Kind::Hardcore, &aBytes));
    WriteFile(sStash, std::string(aBytes.begin(), aBytes.end()));
    const std::vector<GameInfo> aGames = ListGames(t.t);
    CHECK(aGames.size() == 2 && aGames[1].sId == "left" && aGames[1].nCharacters == 0 && aGames[1].bStash);
    CHECK_IS(LossText(0, CountStash(OpenSaves(sSave, "left"))), "a shared stash with 112 items");

    // A restore that can't be finished.
    WriteFile(sSave + " restore/list", "Version=2\nSum=bcf7f35b\n");
    FinishSaves(t.t);
    const std::string sBefore = t.Tree();
    CHECK(!RemoveMod(t.t, "left") && t.Tree() == sBefore);
    fs::remove_all(sSave + " restore");

    // What was set aside is told until somebody has seen it.
    WriteFile(sSave + " set aside", "Name=Bram\nName=\n");
    CHECK((AllKeptSaves(t.t).asNames == std::vector<std::string>{"Bram", ""}) && !AllKeptSaves(t.t).bRestore);
    // What comes after it was read is not forgotten with it.
    WriteFile(sSave + " set aside", "Restore\nName=Bram\nName=\nName=Cora\n");
    CHECK(ForgetAllKeptSaves(t.t));
    CHECK(AllKeptSaves(t.t).asNames == std::vector<std::string>{"Cora"} && AllKeptSaves(t.t).bRestore);
    CHECK(ForgetAllKeptSaves(t.t) && AllKeptSaves(t.t).asNames.empty() && !AllKeptSaves(t.t).bRestore);
    // Its note of the last save goes with it, or the next one of that id would be told it.
    WriteFile(t.t.sSharedDir + "/Mods/lastsave.left", "note");
    WriteFile(t.t.sSharedDir + "/Mods/lastsave.other", "note");
    CHECK(RemoveMod(t.t, "left") && !fs::exists(t.t.sSharedDir + "/Mods/left") && ListGames(t.t).size() == 1);
    CHECK(!fs::exists(t.t.sSharedDir + "/Mods/lastsave.left") && fs::exists(t.t.sSharedDir + "/Mods/lastsave.other"));
    // Diablo II's own folder is not made by looking.
    FinishSaves(t.t);
    CHECK(!fs::exists(GameSaveDir(t.t, "")));
}

void TestForgetOpened() {
    const std::string sCopied = TestSave::Make({"Hero", 100}), sOther = TestSave::Make({"Hero", 200});
    const uint32_t nCopied = Crc32(0, sCopied.data(), sCopied.size()), nOther = Crc32(0, sOther.data(), sOther.size());
    const auto Prepare = [&](const Place& t) {
        WriteFile(GameSaveDir(t.t, "median") + "/Hero.d2s", TestSave::Make({"Hero", 150}));
        CHECK(MergeMoved(t.t, "median", {{"Hero", nCopied, true, MovedHow::Brought}, {"Zann", 5, true, MovedHow::WithoutMap}}));
    };
    const auto IsOpened = [](const Place& t) {
        const std::vector<MovedCharacter> a = ReadMoved(t.t, "median");
        return !a.empty() && a[0].bOpened;
    };
    const auto Import = [](const Place& t, const std::string& sData, bool bReplace) {
        return ImportIntoGame(t.t, "median", "Hero", {{"d2s", sData}}, bReplace, SaveLimits());
    };
    {
        Place t;
        CHECK(ForgetOpened(t.t, "median", "Hero", 1) && ForgetOpened(t.t, "", "Hero", 1) && DropMoved(t.t, "median"));
        Prepare(t);
        CHECK(ForgetOpened(t.t, "median", "Hero", nCopied) && ForgetOpened(t.t, "median", "Nobody", 1) && IsOpened(t));
        CHECK(ForgetOpened(t.t, "median", "hero", nOther) && !IsOpened(t) && ReadMoved(t.t, "median")[1].bOpened);
        // A file that is there and can't be read says nothing.
        const std::string sFile = GamePlayerDir(t.t, "median") + "/moved.ini";
        fs::remove(sFile);
        fs::create_directories(sFile);
        CHECK(!ForgetOpened(t.t, "median", "Hero", nOther) && !DropMoved(t.t, "median"));
        fs::remove(sFile);
        Prepare(t);
        CHECK(DropMoved(t.t, "median") && !fs::exists(sFile) && !DropMoved(t.t, ".."));
    }
    {
        Place t;
        Prepare(t);
        CHECK(Import(t, sOther, false) == ImportResult::Exists && IsOpened(t));
        CHECK(Import(t, sCopied, true) == ImportResult::SavedAndKept && IsOpened(t));  // the same file again
        CHECK(Import(t, sOther, true) == ImportResult::SavedAndKept && !IsOpened(t));
        CHECK(MergeMoved(t.t, "median", {{"Hero", nCopied, true, MovedHow::Brought}}));
        fs::remove(GameSaveDir(t.t, "median") + "/Hero.d2s");
        CHECK(Import(t, sOther, false) == ImportResult::Saved && !IsOpened(t));
        CHECK(MergeMoved(t.t, "median", {{"Hero", nCopied, true, MovedHow::Brought}}));
        CHECK(Import(t, "broken", true) == ImportResult::BadSave && IsOpened(t));
        CHECK(ImportIntoGame(t.t, "", "Hero", {{"d2s", sOther}}, false, SaveLimits()) == ImportResult::Saved);
        CHECK(ImportIntoGame(t.t, "..", "Hero", {{"d2s", sOther}}, false, SaveLimits()) == ImportResult::Failed);
    }
    // A failed import that was undone gives Opened back; where the undoing failed too, it stays away.
    for (const bool bHere : {true, false}) {
        int nBack = 0, nAway = 0;
        for (const int nFaults : {1, 100000}) {
            for (int i = 1; i <= 40; i++) {
                Place t;
                Prepare(t);
                const std::string sFile = GameSaveDir(t.t, "median") + "/Hero.d2s", sWas = TestSave::Make({"Hero", 150});
                if (!bHere) {
                    fs::remove(sFile);
                }
                g_nStep = 0;
                g_nFaultAt = i;
                g_nFaults = nFaults;
                g_bCrash = false;
                g_pfnSaveFault = Fault;
                const ImportResult eResult = Import(t, sOther, true);
                g_pfnSaveFault = nullptr;
                const bool bSaved = eResult == ImportResult::Saved || eResult == ImportResult::SavedAndKept;
                const bool bSame = bHere ? ReadFile(sFile) == sWas : !fs::exists(sFile);
                const std::string sStep = "undone, step " + std::to_string(i) + ", how " + std::to_string(nFaults);
                CHECK_FOR(IsOpened(t) == (!bSaved && bSame), sStep);
                (IsOpened(t) ? nBack : nAway)++;
            }
        }
        CHECK(nBack > 3 && nAway > 3);
    }
    AtEachStep("import over", false, Prepare, [&](const Place& t) {
        g_pfnSaveFault = Fault;
        Import(t, sOther, true);
        g_pfnSaveFault = nullptr;
    }, [&](const Place& t, const std::string& sStep) {
        const std::string sNow = ReadFile(GameSaveDir(t.t, "median") + "/Hero.d2s");
        CHECK_FOR(sNow == sOther || sNow == TestSave::Make({"Hero", 150}), sStep);
        CHECK_FOR(sNow != sOther || !IsOpened(t), sStep);
    });
}

void TestTails() {
    Place t;
    const int nFile = FindFile("d2exp");
    int64_t nSize = 0;
    int nTail = 0;
    uint32_t nCrc = 0;
    CHECK(!ArchiveTail(t.t.sDataDir, nFile, &nSize, &nTail, &nCrc));
    const std::string sSmall = TestArchive::Make(2000, 3), sLarge = TestArchive::Make(100000, 3);
    WriteFile(t.t.sDataDir + "/D2EXP.MPQ", sSmall);
    CHECK(ArchiveTail(t.t.sDataDir, nFile, &nSize, &nTail, &nCrc));
    CHECK(nSize == 2000 && nTail == 2000 && nCrc == Crc32(0, sSmall.data(), 2000));
    WriteFile(t.t.sDataDir + "/D2EXP.MPQ", sLarge);
    CHECK(ArchiveTail(t.t.sDataDir, nFile, &nSize, &nTail, &nCrc));
    CHECK(nSize == 100000 && nTail == kMaxTail && nCrc == Crc32(0, sLarge.data() + 100000 - kMaxTail, kMaxTail));
    const OriginalsHere aHere = LookAtOriginals(t.t.sDataDir);
    for (int i = 0; i < kFileCount; i++) {
        const OriginalHere& tHere = aHere[static_cast<size_t>(i)];
        CHECK_FOR(tHere.bWhole == (i == nFile), kFiles[i].szName);
    }
    CHECK(aHere[static_cast<size_t>(nFile)].nCrc == nCrc && aHere[static_cast<size_t>(nFile)].nTail == kMaxTail);
    WriteFile(t.t.sDataDir + "/D2EXP.MPQ", sLarge.substr(0, 90000));
    CHECK(!ArchiveTail(t.t.sDataDir, nFile, &nSize, &nTail, &nCrc));
}

// A mod's patch that is whole but still a part, as after a crash.
void TestTidyPart() {
    const int nPatch = FindFile("patch_d2");
    const std::string sPatch = TestArchive::Make(3000, 5);
    for (const bool bYes : {false, true}) {
        Place t;
        const std::string sDir = IncomingDir(t.t);
        fs::create_directories(sDir);
        {
            PartWriter tWriter;
            CHECK(tWriter.Open(sDir, nPatch, 3000, 7, 0) == PartResult::Ok);
            CHECK(tWriter.Write(sPatch.data(), sPatch.size()) == PartResult::Ok && tWriter.Sync() == PartResult::Ok);
        }
        TidyPart(sDir, nPatch, bYes);
        int64_t nSize = 0;
        CHECK((CheckFile(sDir, nPatch, &nSize) == FileState::Whole) == bYes);
    }
}

void TestWords() {
    IncomingMod tMod;
    tMod.aFiles = {{FindFile("patch_d2"), 168375551, 7}};
    Words t;
    SayModFound(tMod, &t);
    CHECK_IS(t.sTitle, "Mod found");
    CHECK_IS(t.sText,
             "168 MB. Your Diablo II files stay as they are.\nYou start with a new character. Your Diablo II "
             "characters can't be used in a mod.");
    CHECK_IS(t.sNote, "");
    tMod.tNotes.asUnknown = {"a.dll"};
    SayModFound(tMod, &t);
    CHECK_IS(t.sNote, "It comes with a.dll, which can't run here. If the mod needs it, it may not work properly.");
    tMod.tNotes.asUnknown = {"a.dll", "b.dll", "c.dll"};
    tMod.tNotes.bDataLeftOut = true;
    SayModFound(tMod, &t);
    CHECK_IS(t.sNote,
             "It comes with a.dll, b.dll and c.dll, which can't run here. If the mod needs them, it may not work "
             "properly.\nThe loose files in its data folder are left out.");
    tMod.tNotes.asUnknown.clear();
    SayModFound(tMod, &t);
    CHECK_IS(t.sNote, "The loose files in its data folder are left out.");

    ModVerdict tNo;
    SayModRefused(From::Pc, tNo, &t);
    CHECK_IS(t.sTitle, "No mod found in there");
    tNo.eWhy = ModVerdict::Why::Zip;
    SayModRefused(From::Pc, tNo, &t);
    CHECK_IS(t.sText, "Unpack it first, then drag in the folder.");
    SayModRefused(From::Folder, tNo, &t);
    CHECK_IS(t.sText, "Unpack it first, then choose the folder.");
    tNo.eDo = ModVerdict::Do::NotYet;
    for (const auto eWhy : {ModVerdict::Why::OwnArchives, ModVerdict::Why::OldCore, ModVerdict::Why::OnlyData}) {
        tNo.eWhy = eWhy;
        t = Words();
        SayModRefused(From::Pc, tNo, &t);
        CHECK(t.sTitle == "This mod is not supported yet" && !t.sText.empty() && t.sNote == "Nothing was added.");
    }
    tNo.eDo = ModVerdict::Do::Windows;
    tNo.sWhat = "D2Sigma.dll";
    SayModRefused(From::Pc, tNo, &t);
    CHECK_IS(t.sTitle, "This mod needs Windows");
    CHECK_IS(t.sText, "It has its own program file (D2Sigma.dll), which can't run on Android.");

    CHECK_IS(ModNameProblem(ModName::Ok), "");
    CHECK_IS(ModAddProblem(ModResult::Ok), "");
    for (const auto e : {ModName::Empty, ModName::TooLong, ModName::BadLetter, ModName::Taken}) {
        CHECK(*ModNameProblem(e));
    }
    for (const auto e : {ModResult::BadName, ModResult::NotThere, ModResult::NothingLeft, ModResult::Damaged,
                         ModResult::Full, ModResult::Failed}) {
        CHECK(*ModAddProblem(e));
    }
    SayForeignPatch(&t);
    CHECK(t.sText.find("normal characters") == std::string::npos);
}

const struct {
    const char* szName;
    void (*pfnTest)();
} kTests[] = {
    {"Ids", TestIds},
    {"Places", TestPlaces},
    {"ModIni", TestModIni},
    {"Installed", TestInstalled},
    {"WithoutMods", TestWithoutMods},
    {"MayStart", TestMayStart},
    {"State", TestState},
    {"List", TestList},
    {"Names", TestNames},
    {"Limits", TestLimits},
    {"Judge", TestJudge},
    {"SetupIni", TestSetupIni},
    {"Incoming", TestIncoming},
    {"DropComing", TestDropComing},
    {"Add", TestAdd},
    {"AddBesideSave", TestAddBesideSave},
    {"Commit", TestCommit},
    {"Tidy", TestTidy},
    {"Faults", TestFaults},
    {"Moved", TestMoved},
    {"ForgetOpened", TestForgetOpened}, {"Stash", TestStash},
    {"Tails", TestTails},
    {"TidyPart", TestTidyPart},
    {"Words", TestWords},
};

}  // namespace

int main(int argc, char** argv) {
    setvbuf(stdout, nullptr, _IOLBF, 0);
    for (const auto& tTest : kTests) {
        bool bRun = argc < 2;
        for (int i = 1; i < argc; i++) {
            bRun = bRun || strcmp(argv[i], tTest.szName) == 0;
        }
        if (bRun) {
            const int nChecks = g_nChecks, nFailures = g_nFailures;
            tTest.pfnTest();
            printf("%s: %d checks, %d failures\n", tTest.szName, g_nChecks - nChecks, g_nFailures - nFailures);
        }
    }
    printf("%d failures\n", g_nFailures);
    return g_nFailures ? 1 : 0;
}
