// Characters from the separate app (CharacterMove.h): the zip, bringing them into a mod, and the all-clear.
// Arguments: the names of the tests to run; none runs all.
#include "Source/StormMac/Win32Posix/CharacterMove.h"
#include "Source/StormMac/Win32Posix/PhoneSetupInternal.h"
#include "Source/StormMac/Win32Posix/Tests/TestArchive.h"
#include "Source/StormMac/Win32Posix/Tests/TestSave.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

#include <filesystem>
#include <fstream>
#include <functional>
#include <iterator>
#include <map>

namespace PhoneSetup {
extern int (*g_pfnModFault)();
extern int (*g_pfnSaveFault)();
}

using namespace PhoneSetup;
namespace fs = std::filesystem;
using TestSave::Save;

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

uint32_t CrcOf(const std::string& s) { return Crc32(0, s.data(), s.size()); }

const std::string kApp = "com.example.separate";
const std::string kSha = "5a9da6ea9aa0cf229a011407a1ece89f56652fb7079c4328ffb4e6b7696b1f9b";
const std::string kKey(0x476, '\0');
const std::string kMapList = std::string("\x0c\0\0\0\x01\0\0\0", 8) + std::string(16, '\0');
const std::string kMap(500, '\0');
const std::string kBadMap = [] {
    std::string s(500, '\0');
    TestSave::Set(&s, 0, 499, 4);  // its record would lie outside
    return s;
}();

using Files = std::map<std::string, std::string>;

std::string Zip(const Files& aFiles, const std::string& sLabel) {
    std::string sOut, sDir;
    const auto Put = [](std::string* ps, uint32_t n, size_t nBytes) {
        for (size_t i = 0; i < nBytes; i++) {
            ps->push_back(static_cast<char>(n >> i * 8 & 0xFF));
        }
    };
    std::vector<std::pair<std::string, std::string>> aAll(aFiles.begin(), aFiles.end());
    aAll.emplace_back("d2pocket.txt", sLabel);
    for (const auto& t : aAll) {
        std::string sBoth;
        const uint32_t nSize = static_cast<uint32_t>(t.second.size());
        for (const uint32_t n : {10u, 0u, 0u}) {
            Put(&sBoth, n, 2);
        }
        for (const uint32_t n : {0u, CrcOf(t.second), nSize, nSize}) {
            Put(&sBoth, n, 4);
        }
        Put(&sBoth, static_cast<uint32_t>(t.first.size()), 4);
        Put(&sDir, 0x02014B50, 4);
        Put(&sDir, 0x030A, 2);
        sDir += sBoth;
        Put(&sDir, 0, 4);
        Put(&sDir, 0, 2);
        Put(&sDir, 0, 4);
        Put(&sDir, static_cast<uint32_t>(sOut.size()), 4);
        sDir += t.first;
        Put(&sOut, 0x04034B50, 4);
        sOut += sBoth + t.first + t.second;
    }
    const uint32_t nAt = static_cast<uint32_t>(sOut.size()), nCount = static_cast<uint32_t>(aAll.size());
    sOut += sDir;
    Put(&sOut, 0x06054B50, 4);
    Put(&sOut, 0, 4);
    Put(&sOut, nCount | nCount << 16, 4);
    Put(&sOut, static_cast<uint32_t>(sDir.size()), 4);
    Put(&sOut, nAt, 4);
    Put(&sOut, 0, 2);
    return sOut;
}

std::string LabelFor(const Files& aFiles, const std::string& sSha = kSha, const std::string& sApp = kApp) {
    std::string s, sFiles;
    int nD2s = 0;
    for (const auto& t : aFiles) {
        char sz[32];
        snprintf(sz, sizeof(sz), " %u %08x\n", static_cast<unsigned>(t.second.size()), CrcOf(t.second));
        sFiles += "File=" + t.first + sz;
        nD2s += t.first.find(".d2s") != std::string::npos || t.first.find(".D2S") != std::string::npos;
    }
    return "App=" + sApp + "\nFrom=separate-mod-app\nGame=Median XL 2012\nPatchSha=" + sSha + "\nCharacters=" + std::to_string(nD2s) + "\n" + sFiles;
}

std::string Zip(const Files& aFiles) { return Zip(aFiles, LabelFor(aFiles)); }

using Move = CharacterMove;
using State = Move::State;
using Brought = Move::Brought;

const char* NameOf(State e) {
    static const char* const kNames[] = {"works", "notopened", "keptback", "refused", "nothere", "another", "older", "unreadable", "playedthere", "new"};
    return kNames[static_cast<int>(e)];
}

// A phone with the mod, and the separate app beside it.
struct Phone {
    std::string sDir;
    ModPlace t;
    Files aThere;
    Move tMove;
    Phone() {
        const char* szTemp = getenv("TMPDIR");
        sDir = std::string(szTemp && *szTemp ? szTemp : "/tmp") + "/charactermove.XXXXXX";
        CHECK(mkdtemp(&sDir[0]) != nullptr);
        t = {sDir + "/data", sDir + "/shared"};
        WriteFile(t.sDataDir + "/Mods/median/Patch_D2.mpq", TestArchive::Make(2000, 1));
        SetPatch(kSha);
        fs::create_directories(GameSaveDir(t, "median"));
    }
    ~Phone() { fs::remove_all(sDir); }
    void SetPatch(const std::string& sSha) const {
        ModIni tIni;
        tIni.sName = "Median";
        tIni.aArchives = {{kPatchFile, 2000}};
        tIni.sPatchSha = sSha;
        WriteFile(t.sDataDir + "/Mods/median/mod.ini", ModIniText(tIni));
    }
    std::string File(const std::string& sName) const { return GameSaveDir(t, "median") + "/" + sName; }
    void Put(const Save& tSave) const { WriteFile(File(tSave.sName + ".d2s"), TestSave::Make(tSave)); }
    std::string Now(const std::string& sName) const { return ReadFile(File(sName + ".d2s")); }
    void PutThere(const Save& tSave) { aThere[tSave.sName + ".d2s"] = TestSave::Make(tSave); }
    // The other app is asked anew: "Zann works, Hero new".
    std::string Ask() {
        const Move::ReadResult eResult = tMove.Take(t, "median", kApp, Zip(aThere));
        return eResult == Move::ReadResult::Ok ? Look() : "result " + std::to_string(static_cast<int>(eResult));
    }
    std::string Look() {
        std::string s;
        for (const Move::Character& tOne : tMove.Look()) {
            s += (s.empty() ? "" : ", ") + tOne.sName + " " + NameOf(tOne.eState) + (tOne.bMapLost ? " without map" : "");
        }
        return s;
    }
    bool MayGo() { return Ask().compare(0, 6, "result") != 0 && Move::MayGo(tMove.Look()); }
    // As the game does: Phone::NoteLoading and NoteOpened.
    void Open(const std::string& sName) const {
        const std::string sData = Now(sName);
        CHECK(ForgetOpened(t, "median", sName, (sData[0x24] & 1) ? CrcOf(sData) : 0) || !(sData[0x24] & 1));
        CHECK(MarkOpened(t, "median", sName, CrcOf(sData)));
    }
    std::string Lines() const { return ReadFile(GamePlayerDir(t, "median") + "/moved.ini"); }
    int Backups() const {
        std::error_code tError;
        int n = 0;
        for (auto it = fs::directory_iterator(GameBackupDir(t, "median"), tError); !tError && it != fs::directory_iterator(); ++it) {
            n++;
        }
        return n;
    }
};

const Save kZann = {"Zann", 100}, kHero = {"Hero", 200};

// Zann and Hero brought over and opened, and played on here.
void Ready(Phone* ptPhone) {
    ptPhone->PutThere(kZann);
    ptPhone->PutThere(kHero);
    CHECK_IS(ptPhone->Ask(), "Hero new, Zann new");
    for (const char* sz : {"Zann", "Hero"}) {
        CHECK(ptPhone->tMove.Bring(sz, false) == Brought::Whole);
        ptPhone->Open(sz);
    }
    ptPhone->Put({"Zann", 300, 0, 43});
}

// ---- the zip ----

void TestZip() {
    Phone t;
    const Files aGood = {{"Zann.d2s", TestSave::Make(kZann)}, {"Zann.key", kKey}, {"Hero.D2S", TestSave::Make(kHero)}};
    const auto Take = [&](const std::string& s) { return t.tMove.Take(t.t, "median", kApp, s); };
    const auto Bad = [&](const std::string& s, const std::string& sFor) {
        CHECK_FOR(Take(s) == Move::ReadResult::Broken && t.tMove.Look().empty() && t.tMove.Bring("Zann", true) == Brought::Failed, sFor);
    };
    const std::string sZip = Zip(aGood);
    CHECK(Take(sZip) == Move::ReadResult::Ok && t.tMove.Look().size() == 2);
    // The one that MakeBackup makes, through a file.
    const std::string sFrom = t.sDir + "/app";
    for (const auto& tFile : aGood) {
        WriteFile(sFrom + "/" + tFile.first, tFile.second);
    }
    const BackupLabel tLabel = {kApp + "\nFrom=separate-mod-app", "Median XL 2012", kSha};
    std::string sMade;
    CHECK(MakeBackup(sFrom, kMaxBackup, &sMade, &tLabel) && Take(sMade) == Move::ReadResult::Ok);
    FILE* pFile = tmpfile();
    CHECK(pFile && fwrite(sMade.data(), 1, sMade.size(), pFile) == sMade.size() && fflush(pFile) == 0);
    lseek(fileno(pFile), 0, SEEK_SET);
    CHECK(t.tMove.Read(t.t, "median", kApp, fileno(pFile)) == Move::ReadResult::Ok && t.tMove.Look().size() == 2);
    CHECK(t.tMove.Read(t.t, "median", kApp, fileno(pFile)) == Move::ReadResult::Broken);  // at its end
    CHECK(t.tMove.Read(t.t, "median", kApp, -1) == Move::ReadResult::Broken);
    // 64 MB and a byte.
    CHECK(ftruncate(fileno(pFile), kMaxBackup + 1) == 0);
    lseek(fileno(pFile), 0, SEEK_SET);
    CHECK(t.tMove.Read(t.t, "median", kApp, fileno(pFile)) == Move::ReadResult::TooLarge);
    CHECK(ftruncate(fileno(pFile), kMaxBackup) == 0);
    lseek(fileno(pFile), 0, SEEK_SET);
    CHECK(t.tMove.Read(t.t, "median", kApp, fileno(pFile)) == Move::ReadResult::Broken);
    fclose(pFile);
    Bad("", "nothing");
    Bad(std::string(22, '\0'), "zeros");
    for (size_t i = 0; i < sZip.size(); i += i < 400 || i + 700 > sZip.size() ? 1 : 37) {
        Bad(sZip.substr(0, i), "cut at " + std::to_string(i));
        for (const int nBit : {1, 0x80}) {
            std::string s = sZip;
            s[i] = static_cast<char>(s[i] ^ nBit);
            const bool bOk = Take(s) == Move::ReadResult::Ok;
            // Where a changed bit is let through, it is the time, the system's own marks or the game's name.
            CHECK_FOR(!bOk || (t.tMove.Look().size() == 2 && t.tMove.Look()[0].sName == "Hero"), "bit at " + std::to_string(i));
        }
    }
    Bad("x" + sZip, "a byte before it");
    Bad(sZip + "x", "a byte after it");
    // Names.
    for (const char* sz : {"../Zann.d2s", "a/Zann.d2s", "/Zann.d2s", "Zann.d2s.d2pnew", "Zann", "Zann.txt", ".d2s", "Zann.", "..d2s",
                           "Zann.ma4", "moved.ini", "ANameThatIsTooLong.d2s", "Za\\nn.d2s"}) {
        Files a = aGood;
        a[sz] = "x";
        Bad(Zip(a), sz);
    }
    // The label.
    const std::string sLabel = LabelFor(aGood);
    const auto With = [&](const std::string& sOld, const std::string& sNew) {
        std::string s = sLabel;
        CHECK_FOR(s.find(sOld) != std::string::npos, sOld);
        return Zip(aGood, s.replace(s.find(sOld), sOld.size(), sNew));
    };
    CHECK(Take(With("App=", "Extra=1\nApp=")) == Move::ReadResult::Ok);
    Bad(Zip(aGood, ""), "an empty label");
    Bad(With("App=" + kApp, "App=com.d2pocket.app"), "D2Pocket's own backup");
    Bad(With("App=" + kApp + "\n", ""), "no app");
    Bad(With("From=separate-mod-app\n", ""), "not from a separate app");
    Bad(With("From=separate-mod-app", "From=other"), "from another kind");
    CHECK(t.tMove.Take(t.t, "median", "com.example.other", sZip) == Move::ReadResult::Broken);
    CHECK(t.tMove.Take(t.t, "median", "", Zip(aGood, LabelFor(aGood, kSha, ""))) == Move::ReadResult::Broken);
    Bad(With("Characters=2", "Characters=3"), "one is missing");
    Bad(With("Characters=2", "Characters=1"), "one too many");
    Bad(With("Characters=2\n", ""), "no count");
    Bad(With("File=Zann.key", "File=Zann.map"), "another file");
    Bad(With("Game=", "PatchSha=" + kSha + "\nGame="), "two sums of the patch");
    Bad(Zip(aGood, sLabel.substr(0, sLabel.size() - 1)), "a label cut short");
    Bad(Zip(aGood, sLabel + "File=New.d2s 1 00000000\n"), "a file that did not come");
    Files aMore = aGood;
    aMore["Zann.map"] = kMapList;
    Bad(Zip(aMore, sLabel), "a file that the label does not know");
    aMore = aGood;
    aMore["Zann.key"] = "other";
    Bad(Zip(aMore, sLabel), "a file that is not as the label says");
    // Another version of the mod, on either side, and no characters.
    CHECK(Take(Zip(aGood, LabelFor(aGood, std::string(64, 'a')))) == Move::ReadResult::OtherPatch);
    CHECK(Take(Zip(aGood, LabelFor(aGood, ""))) == Move::ReadResult::OtherPatch);
    CHECK(Take(Zip({})) == Move::ReadResult::NoCharacters);
    CHECK(Take(Zip({{"Zann.key", kKey}})) == Move::ReadResult::NoCharacters && !Move::MayGo(t.tMove.Look()));
    CHECK(t.tMove.Take(t.t, "", kApp, sZip) == Move::ReadResult::NotThere && t.tMove.Take(t.t, "..", kApp, sZip) == Move::ReadResult::NotThere);
    CHECK(t.tMove.Take(t.t, "other", kApp, sZip) == Move::ReadResult::NotThere);
    t.SetPatch("");
    CHECK(Take(Zip(aGood, LabelFor(aGood, ""))) == Move::ReadResult::NotThere);
    CHECK(t.Lines().empty() && fs::is_empty(GameSaveDir(t.t, "median")));
}

void TestWhichMod() {
    GameInfo t;
    CHECK(!TakesSeparateApp(t));  // Diablo II
    t.sId = "median";
    t.sPatchSha = kSha;
    CHECK(TakesSeparateApp(t));
    t.bInstalled = false;
    CHECK(!TakesSeparateApp(t));
    t.bInstalled = true;
    t.sPatchSha[0] = '6';
    CHECK(!TakesSeparateApp(t));
}

// ---- bringing ----

void TestBring() {
    Phone t;
    WriteFile(GameSaveDir(t.t, "") + "/Zann.d2s", "Diablo II's own");
    Save tSkilled = kZann;
    tSkilled.nSize = 9766;
    tSkilled.nSkill = 614;
    tSkilled.nLevel = 105;
    t.PutThere(tSkilled);
    t.aThere["Zann.key"] = kKey;
    t.aThere["Zann.map"] = kMapList;
    t.aThere["Zann.ma0"] = kMap;
    t.PutThere(kHero);
    t.aThere["Hero.map"] = kMapList;
    t.aThere["Hero.ma0"] = kBadMap;
    t.PutThere({"Bad", 1, 0, 121});
    CHECK_IS(t.Ask(), "Bad new, Hero new, Zann new");
    CHECK(SummaryOf(t.t, "median").nMoved == 0 && t.Lines().empty());
    CHECK(t.tMove.Bring("Zann", false) == Brought::Whole && t.tMove.Bring("Hero", false) == Brought::WithoutMap);
    CHECK(t.tMove.Bring("Bad", false) == Brought::Refused && t.tMove.Bring("Nobody", false) == Brought::Failed);
    for (const auto& tFile : t.aThere) {
        const bool bCame = tFile.first.compare(0, 4, "Zann") == 0 || tFile.first == "Hero.d2s";
        CHECK_FOR(ReadFile(t.File(tFile.first)) == (bCame ? tFile.second : ""), tFile.first);
    }
    CHECK_IS(ReadFile(GameSaveDir(t.t, "") + "/Zann.d2s"), "Diablo II's own");
    CHECK_IS(t.Look(), "Bad refused, Hero notopened without map, Zann notopened");
    const MovedSummary tSummary = SummaryOf(t.t, "median");
    CHECK(tSummary.nMoved == 3 && tSummary.nOpened == 0 && tSummary.asToOpen == (std::vector<std::string>{"Zann", "Hero"}));
    CHECK(!t.MayGo());
    // Without the bad one, opened: the map is still to be told of, also when more was played since.
    t.aThere.erase("Bad.d2s");
    t.Open("Zann");
    t.Open("Hero");
    CHECK_IS(t.Ask(), "Hero works without map, Zann works");
    t.Put({"Hero", 900, 0, 50});
    CHECK_IS(t.Ask(), "Hero works without map, Zann works");
    CHECK(t.MayGo() && SummaryOf(t.t, "median").nOpened == 2);
}

void TestExists() {
    Phone t;
    t.PutThere(kZann);
    t.aThere["Zann.key"] = kKey;
    const Save tMine = {"Zann", 50, 0, 3};
    t.Put(tMine);
    CHECK_IS(t.Ask(), "Zann new");
    const Move::Character tOne = t.tMove.Look()[0];
    CHECK(tOne.bHere && tOne.nSavedHere == 50 && tOne.nSavedThere == 100 && tOne.IsOffered());
    CHECK(t.tMove.Bring("Zann", false) == Brought::Exists && t.Now("Zann") == TestSave::Make(tMine) && t.Lines().empty());
    CHECK(t.tMove.SaveOf("Zann") == t.aThere["Zann.d2s"] && t.tMove.SaveOf("Nobody").empty());
    CHECK(t.tMove.Keep("Zann") && t.Now("Zann") == TestSave::Make(tMine) && t.Backups() == 0);
    CHECK_IS(t.Ask(), "Zann keptback");
    t.Open("Zann");
    CHECK(!t.MayGo());
    CHECK(t.tMove.Bring("Zann", true) == Brought::Whole && t.Now("Zann") == t.aThere["Zann.d2s"] && t.Backups() == 1);
    CHECK(!t.MayGo());
    // The same bytes: no question, no second copy, though nobody brought it.
    Phone u;
    u.aThere = t.aThere;
    u.Put(kZann);
    WriteFile(u.File("Zann.key"), kKey);
    CHECK_IS(u.Ask(), "Zann notopened");
    u.Open("Zann");
    CHECK(u.MayGo() && u.Backups() == 0);
    // But not when its keys or a good map are only there; a map that could not come is told of.
    for (const bool bKey : {true, false}) {
        Phone v;
        v.aThere = t.aThere;
        v.aThere["Zann.map"] = kMapList;
        v.Put(kZann);
        WriteFile(v.File(bKey ? "Zann.key" : "Zann.map"), bKey ? kKey : kMapList);
        CHECK_IS(v.Ask(), "Zann new");
    }
    Phone v;
    v.PutThere(kZann);
    v.aThere["Zann.ma0"] = kBadMap;
    v.Put(kZann);
    CHECK_IS(v.Ask(), "Zann notopened without map");
    // What can't come is no question, and only the keys of one that was deleted are none either.
    Phone w;
    w.PutThere({"Zann", 100, 0, 121});
    w.Put(kZann);
    w.Ask();
    CHECK(w.tMove.Bring("Zann", false) == Brought::Refused && w.Now("Zann") == TestSave::Make(kZann));
    w.PutThere(kHero);
    WriteFile(w.File("Hero.key"), "old");
    w.Ask();
    CHECK(w.tMove.Bring("Hero", false) == Brought::Whole && w.Backups() == 1);
    // Two there under one name: neither can come.
    w.PutThere({"HERO", 7});
    w.Ask();
    CHECK(!w.MayGo() && w.tMove.Bring(w.tMove.Look()[0].sName, true) == Brought::Refused && w.Now("Hero") == TestSave::Make(kHero));
}

// ---- the all-clear ----

void TestAllClear() {
    {
        Phone t;
        Ready(&t);
        CHECK_IS(t.Ask(), "Hero works, Zann works");
        CHECK(t.MayGo() && t.MayGo());
        CHECK(SummaryOf(t.t, "median").asToOpen.empty());
    }
    const auto After = [](const std::string& sWant, const std::function<void(Phone*)>& Do, int nLine) {
        Phone t;
        Ready(&t);
        CHECK(t.MayGo());
        Do(&t);
        const std::string sGot = t.Ask();
        Check(sGot == sWant, nLine, "it says " + sGot + ", not " + sWant);
        Check(t.MayGo() == (sWant == "Hero works, Zann works" || sWant == "Zann works"), nLine, "the all-clear with " + sGot);
    };
    const auto Delete = [](Phone* p, const std::string& s) { fs::remove(p->File(s + ".d2s")); };
    // Over there: played on, changed without a new time, new, or one deleted.
    After("Hero works, Zann playedthere", [](Phone* p) { p->PutThere({"Zann", 101}); }, __LINE__);
    After("Hero works, Zann playedthere", [](Phone* p) { p->PutThere({"Zann", 100, 0, 41}); }, __LINE__);
    After("Ann new, Hero works, Zann works", [](Phone* p) { p->PutThere({"Ann", 1}); }, __LINE__);
    After("Zann works", [](Phone* p) { p->aThere.erase("Hero.d2s"); }, __LINE__);
    // Here: deleted; and then a new one of that name, never played, played, or grown past the old one.
    After("Hero works, Zann nothere", [&](Phone* p) { Delete(p, "Zann"); }, __LINE__);
    After("Hero works, Zann another", [&](Phone* p) { p->Put({"Zann", 400, 400, 1, 1, 0x21}); }, __LINE__);
    for (const int nLevel : {1, 42, 99}) {
        After("Hero works, Zann another", [&](Phone* p) {
            Delete(p, "Zann");
            p->Put({"Zann", 400, 400, 1, 1, 0x21});
            p->Open("Zann");
            p->Put({"Zann", 500, 0, nLevel});
        }, __LINE__);
    }
    // One with the copied bytes again after that: it only has to be opened once more.
    After("Hero works, Zann notopened", [&](Phone* p) {
        p->Put({"Zann", 400, 400, 1, 1, 0x21});
        p->Open("Zann");
        p->Put(kZann);
    }, __LINE__);
    // Put over it by the PC: an older copy, also played on; the same file; one of another character.
    const auto Import = [](Phone* p, const Save& t) {
        CHECK(ImportIntoGame(p->t, "median", t.sName, {{"d2s", TestSave::Make(t)}}, true, SaveLimits()) == ImportResult::SavedAndKept);
    };
    After("Hero works, Zann another", [&](Phone* p) { Import(p, {"Zann", 90}); }, __LINE__);
    After("Hero works, Zann another", [&](Phone* p) {
        Import(p, {"Zann", 90});
        p->Open("Zann");
        p->Put({"Zann", 600});
    }, __LINE__);
    After("Hero works, Zann works", [&](Phone* p) { Import(p, kZann); }, __LINE__);
    // Should Opened ever stay where it must not: what the files themselves say.
    After("Hero works, Zann older", [](Phone* p) { p->Put({"Zann", 99}); }, __LINE__);
    After("Hero works, Zann works", [](Phone* p) { p->Put({"Zann", 100}); }, __LINE__);
    After("Hero works, Zann another", [](Phone* p) { p->Put({"Zann", 300, 0, 41}); }, __LINE__);
    After("Hero works, Zann another", [](Phone* p) { p->Put({"Zann", 300, 0, 43, 2}); }, __LINE__);
    After("Hero works, Zann another", [](Phone* p) { p->Put({"Zann", 300, 0, 43, 1, 0x24}); }, __LINE__);
    After("Hero works, Zann another", [](Phone* p) { p->Put({"Zann", 300, 0, 43, 1, 0}); }, __LINE__);
    After("Hero works, Zann another", [](Phone* p) { p->Put({"Zann", 300, 299, 43}); }, __LINE__);
    After("Hero works, Zann another", [](Phone* p) { WriteFile(p->File("ZANN.d2s"), TestSave::Make({"ZANN", 300})); }, __LINE__);
    After("Hero works, Zann unreadable", [](Phone* p) { WriteFile(p->File("Zann.d2s"), p->Now("Zann").substr(0, 700)); }, __LINE__);
    After("Hero works, Zann unreadable", [](Phone* p) { WriteFile(p->File("Zann.d2s"), "x"); }, __LINE__);
    After("Hero works, Zann unreadable", [](Phone* p) {
        fs::rename(p->File("Zann.d2s"), p->sDir + "/moved");
        fs::create_symlink(p->sDir + "/moved", p->File("Zann.d2s"));
    }, __LINE__);
    // moved.ini lost or broken.
    After("Hero new, Zann new", [](Phone* p) {
        p->Put({"Hero", 900});
        CHECK(DropMoved(p->t, "median"));
    }, __LINE__);
    After("Hero notopened, Zann new", [](Phone* p) { WriteFile(GamePlayerDir(p->t, "median") + "/moved.ini", "Zann=1 1 x\n"); }, __LINE__);
    // An unknown version of the mod was put in its place: not there for this.
    After("result 5", [](Phone* p) { p->SetPatch(std::string(64, 'b')); }, __LINE__);
}

// One that did not load, one never opened, a dead one, one changed to an expansion character before its first opening.
void TestOpening() {
    Phone t;
    t.PutThere(kZann);
    t.PutThere({"Dead", 100, 0, 9, 1, 0x2C});
    t.PutThere({"Old", 100, 0, 9, 1, 0});
    t.PutThere({"Fresh", 100, 100, 1, 1, 0x21});
    CHECK_IS(t.Ask(), "Dead new, Fresh new, Old new, Zann new");
    for (const char* sz : {"Zann", "Dead", "Old", "Fresh"}) {
        CHECK(t.tMove.Bring(sz, false) == Brought::Whole);
    }
    CHECK_IS(t.Ask(), "Dead works, Fresh notopened, Old notopened, Zann notopened");
    CHECK(SummaryOf(t.t, "median").nOpened == 1);
    t.Open("Zann");
    t.Open("Fresh");
    t.Put({"Fresh", 300, 0, 2});  // its first save forgets when it was made
    t.Put({"Old", 100, 0, 9, 1, 0x20});
    t.Open("Old");
    CHECK_IS(t.Ask(), "Dead works, Fresh works, Old another, Zann works");
    CHECK(!t.MayGo() && t.tMove.Bring("Old", false) == Brought::Exists && t.tMove.Bring("Old", true) == Brought::Whole);
    CHECK(!t.MayGo());
    t.Open("Old");
    t.Put({"Old", 300, 0, 9, 1, 0x20});
    CHECK_IS(t.Ask(), "Dead works, Fresh works, Old works, Zann works");
    CHECK(t.MayGo());
    // A dead one can't be played on, so another one here is never it.
    t.Put({"Dead", 200, 0, 9, 1, 0x2C});
    CHECK_IS(t.Ask(), "Dead another, Fresh works, Old works, Zann works");
    // Kept by the player, and the phone's opened after it.
    Phone u;
    u.PutThere(kZann);
    u.Put({"Zann", 200});
    u.Ask();
    CHECK(u.tMove.Keep("Zann"));
    u.Open("Zann");
    CHECK_IS(u.Ask(), "Zann keptback");
    CHECK(!u.MayGo());
}

// ---- cut off, and out of space, at every step ----

int g_nStep, g_nFaultAt;
bool g_bCrash;

int Fault() {
    g_nStep++;
    if (g_nFaultAt == 0 || g_nStep < g_nFaultAt) {
        return 0;
    }
    if (g_bCrash) {
        _exit(9);
    }
    return ENOSPC;
}

void SetFault(int nAt, bool bCrash) {
    g_nStep = 0;
    g_nFaultAt = nAt;
    g_bCrash = bCrash;
    g_pfnModFault = g_pfnSaveFault = nAt >= 0 ? Fault : nullptr;
}

void TestBroken() {
    const Save tMine = {"Zann", 500, 0, 60};
    const std::string sMine = TestSave::Make(tMine), sNew = TestSave::Make(kZann);
    for (const bool bOver : {false, true}) {
        const auto Prepare = [&](Phone* p) {
            p->PutThere(kZann);
            p->aThere["Zann.key"] = kKey;
            // It was here and opened before, and what is here now would pass for it.
            CHECK(MergeMoved(p->t, "median", {{"Zann", CrcOf(sNew), true, MovedHow::Brought}}));
            if (bOver) {
                p->Put(tMine);
            }
            p->Ask();
        };
        int nSteps;
        {
            Phone t;
            Prepare(&t);
            SetFault(0, false);
            CHECK(t.tMove.Bring("Zann", bOver) == Brought::Whole);
            nSteps = g_nStep;
            SetFault(-1, false);
        }
        CHECK(nSteps > 8);
        for (int i = 1; i <= nSteps; i++) {
            for (const bool bCrash : {true, false}) {
                const std::string sFor = std::string(bOver ? "over one" : "new") + (bCrash ? ", crash at " : ", full at ") + std::to_string(i);
                Phone t;
                Prepare(&t);
                Brought eResult = Brought::Failed;
                if (bCrash) {
                    fflush(stdout);
                    const pid_t nChild = fork();
                    if (nChild == 0) {
                        SetFault(i, true);
                        t.tMove.Bring("Zann", bOver);
                        _exit(0);
                    }
                    int nStatus = 0;
                    CHECK_FOR(waitpid(nChild, &nStatus, 0) == nChild && WEXITSTATUS(nStatus) == 9, sFor);
                } else {
                    SetFault(i, false);
                    eResult = t.tMove.Bring("Zann", bOver);
                    SetFault(-1, false);
                }
                const std::string sNow = t.Now("Zann");
                CHECK_FOR(sNow == sNew || sNow == (bOver ? sMine : ""), sFor);
                CHECK_FOR(eResult != Brought::Whole || sNow == sNew, sFor);
                CHECK_FOR(eResult != Brought::NoSpace || sNow == (bOver ? sMine : ""), sFor);
                // Before anything is on its way the old answer still holds; after it, only opening it again gives a new one.
                const std::string sLines = t.Lines();
                const bool bBefore = sLines.find(" 1 brought") != std::string::npos;
                CHECK_FOR(!bBefore || sNow == (bOver ? sMine : ""), sFor);
                CHECK_FOR(t.MayGo() == (bBefore && bOver), sFor);
                // The next try goes through.
                CHECK_FOR(sNow == sNew || t.tMove.Bring("Zann", true) == Brought::Whole, sFor);
                CHECK_FOR(t.Now("Zann") == sNew && !t.MayGo(), sFor);
                t.Open("Zann");
                CHECK_FOR(t.MayGo(), sFor);
            }
        }
    }
    // A line that can't be written keeps the file away.
    Phone t;
    t.PutThere(kZann);
    t.Ask();
    fs::create_directories(GamePlayerDir(t.t, "median") + "/moved.ini.new");
    CHECK(t.tMove.Bring("Zann", false) == Brought::Failed && t.Now("Zann").empty() && !t.tMove.Keep("Zann"));
    t.Put({"Dead", 100, 0, 9, 1, 0x2C});
    t.aThere = {{"Dead.d2s", t.Now("Dead")}};
    CHECK_IS(t.Ask(), "Dead notopened");  // the same bytes, but nothing says so on the disk
    CHECK(!t.MayGo());
}

const struct {
    const char* szName;
    void (*pfnTest)();
} kTests[] = {
    {"Zip", TestZip},           {"WhichMod", TestWhichMod}, {"Bring", TestBring},   {"Exists", TestExists},
    {"AllClear", TestAllClear}, {"Opening", TestOpening},   {"Broken", TestBroken},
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
