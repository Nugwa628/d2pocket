// The mods on the phone (ModLibrary.h) and the words for them, on a folder of its own.
// Arguments: the names of the tests to run; none runs all.
#include "Source/StormMac/Win32Posix/PhoneSetupInternal.h"
#include "Source/StormMac/Win32Posix/PhoneSetupWords.h"
#include "Source/StormMac/Win32Posix/Tests/TestArchive.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <filesystem>
#include <fstream>
#include <iterator>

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
