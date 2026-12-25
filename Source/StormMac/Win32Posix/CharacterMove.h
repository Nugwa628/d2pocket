// Characters from a mod's separate app (section 13 of the design): the zip that it hands over, bringing
// what is in it into a mod, and whether that app is needed any longer. Portable C++ like ModLibrary.h.
//
// Whoever holds the app's lock may use it, with the server and any folder job ended and from one thread at a time.
// Every function marked WRITES is called with g_tDataFolder held.
#pragma once

#include "Source/StormMac/Win32Posix/ModLibrary.h"

namespace PhoneSetup {

// The label's From=, of every app that is for one mod alone. Which app it is, only Android says, when it runs.
constexpr const char* kFromSeparateApp = "separate-mod-app";

// Whether characters of the separate app can belong to this mod: it is installed, with the patch of the one there is.
bool TakesSeparateApp(const GameInfo& tGame);

// For the list of mods; from moved.ini and the characters that are here. Never enough for the all-clear.
struct MovedSummary {
    int nMoved = 0;                      // 0: nothing was ever brought over
    int nOpened = 0;                     // of these; a dead hardcore character counts, as nobody can open it
    std::vector<std::string> asToOpen;   // here as they came, and not opened yet
};
MovedSummary SummaryOf(const ModPlace& tPlace, const std::string& sId);

// One zip, read once, for one mod.
class CharacterMove {
public:
    enum class ReadResult {
        Ok,
        Broken,        // not a zip as the app makes it, or cut short, or a file, a sum or the count is not as its label says
        TooLarge,      // more than kMaxBackup
        OtherPatch,    // the other app has another version of the mod
        NoCharacters,
        NotThere,      // the mod is not installed, or its limits are not known
    };
    // Reads nFd to its end. sApp: the package that gave it, which its label must name. Nothing on the phone is changed, and until Ok nothing of the zip is used.
    ReadResult Read(const ModPlace& tPlace, const std::string& sId, const std::string& sApp, int nFd);
    ReadResult Take(const ModPlace& tPlace, const std::string& sId, const std::string& sApp, std::string sZip);

    enum class State {
        Works,        // opened here from these bytes, and this one or a later state of it is here now
        NotOpened,    // here as it came
        KeptBack,     // the player kept the phone's
        Refused,      // the importer or the phone did not take it
        NotHere,      // it was brought over, and is gone
        Another,      // another one of that name, or changed before it was opened
        Older,        // an older state of it
        Unreadable,   // the game could not open the one that is here
        PlayedThere,  // the other app has another state of it than the one that was brought over
        New,          // never brought over
    };
    struct Character {
        std::string sName;
        State eState = State::New;
        bool bMapLost = false;      // its map did not come over
        bool bHere = false;         // there is one of that name
        uint32_t nSavedThere = 0;   // seconds since 1970; 0: not known
        uint32_t nSavedHere = 0;
        // Works and NotOpened need nothing; every other is offered again.
        bool IsOffered() const { return eState != State::Works && eState != State::NotOpened; }
    };
    // WRITES: one that is here with the same bytes counts as brought over, and gets its line. Looks at the phone anew.
    std::vector<Character> Look();
    // The all-clear: only for an answer to "Check old app", from a zip read just now, and what Look says of it.
    static bool MayGo(const std::vector<Character>& aCharacters);

    enum class Brought {
        Whole,
        WithoutMap,   // its map failed the check
        Exists,       // ask the player, then Bring with bReplace or Keep
        Refused,      // it is damaged or beyond the mod's limits
        NoSpace,
        Failed,
    };
    // WRITES. One character, by the name that Look gave. Its line says Opened=0 before the file changes.
    Brought Bring(const std::string& sName, bool bReplace);
    std::string SaveOf(const std::string& sName) const;  // the .d2s that Bring would bring
    // WRITES. The player keeps the phone's. False: moved.ini could not be written.
    bool Keep(const std::string& sName);

private:
    struct File {
        std::string sType;   // "d2s"
        size_t nAt = 0;      // in m_sZip
        size_t nSize = 0;
    };
    struct There {
        std::string sName;
        std::vector<File> aFiles;
        bool bTwice = false;  // two files of a type, under two spellings of the name
    };
    struct Here;

    ReadResult Unpack(const std::string& sPatchSha, const std::string& sApp);
    const There* Find(const std::string& sName) const;
    std::string DataOf(const There& t, const char* szType) const;
    std::vector<SaveFile> FilesOf(const There& t, bool bMap) const;
    Here LookHere(const std::string& sName) const;
    ImportResult TryImport(const There& t, bool bMap, bool bReplace) const;
    bool IsSame(const There& t, const Here& tHere, bool bCopied, bool* pbMapLost) const;
    bool WriteLine(const There& t, MovedHow eHow, bool bOpened = false) const;

    ModPlace m_tPlace;
    std::string m_sId;
    SaveLimits m_tLimits;
    std::string m_sZip;
    std::vector<There> m_aThere;
};

}  // namespace PhoneSetup
