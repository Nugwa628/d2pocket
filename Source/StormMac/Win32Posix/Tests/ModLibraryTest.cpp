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
