// Wi-Fi play: what this phone plays, and the game's tables (WifiTables.h). Needs Storm, unlike the rest of the gate.
#if D2_WIFI_PLAY

#include "Source/StormMac/Win32Posix/WifiTables.h"

#include "Source/StormMac/Win32Posix/ItemTablesArchive.h"
#include "Source/StormMac/Win32Posix/ModLibrary.h"
#include "Source/StormMac/Win32Posix/WifiLimits.h"

namespace Win32Posix {
const std::string& ModId();
const std::string& MpqDir();
const std::string& SharedDir();
}  // namespace Win32Posix

namespace Win32Posix::Wifi {

namespace {

// The name in the messages has room for less than a mod's name may have; cut between two letters.
std::string Cut(std::string s) {
    if (s.size() > kMostGameName) {
        size_t n = kMostGameName;
        while (n > 0 && ((uint8_t)s[n] & 0xC0) == 0x80) {
            n--;
        }
        s.resize(n);
    }
    return s;
}

Played Look() {
    if (ModId().empty()) {
        return {"Diablo II", "", ""};
    }
    PhoneSetup::ModIni tIni;
    if (!PhoneSetup::ReadModIni({MpqDir(), SharedDir()}, ModId(), &tIni)) {
        return {ModId(), "unknown", "This mod's description can't be read. Add the mod again."};
    }
    if (tIni.sPatchSha.empty()) {
        return {Cut(tIni.sName), "none", "This mod has no patch file, so two phones can't tell whether they have the same version of it."};
    }
    return {Cut(tIni.sName), tIni.sPatchSha, ""};
}

}  // namespace

const Played& WhatIsPlayed() {
    static const Played s_t = Look();
    return s_t;
}

std::shared_ptr<const Check::ItemTables> LoadTables(std::string* psWhy) { return Check::ItemTables::Load(Check::ReadArchiveFile, psWhy); }
Print SumOf(const Check::ItemTables& t) { return t.DataSum(); }

}  // namespace Win32Posix::Wifi

#endif
