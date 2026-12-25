// PhoneSetup: what the server says and takes for mods (PhoneSetup.h, PhoneSetupInternal.h).
// The build looks for the next include to leave d2_platform.h out of this unit (_reads_host in cmake/*-modern.cmake):
// its Winsock names clash with the host's sockets.
#if 0
#include "Source/StormMac/Win32Posix/Win32PosixHost.h"
#endif
#if !defined(_WIN32)

#include "Source/StormMac/Win32Posix/PhoneSetupInternal.h"

#include <algorithm>
#include <map>

namespace PhoneSetup {

namespace {

ModPlace PlaceOf(const Config& tConfig) { return {tConfig.sDataDir, tConfig.sSharedDir}; }

// "-12", at most 18 digits.
bool ParseWhole(const std::string& s, bool bMayBeNegative, int64_t* pn) {
    const size_t nFrom = bMayBeNegative && !s.empty() && s[0] == '-' ? 1 : 0;
    if (s.size() == nFrom || s.size() - nFrom > 18 || s.find_first_not_of("0123456789", nFrom) != std::string::npos) {
        return false;
    }
    int64_t n = 0;
    for (size_t i = nFrom; i < s.size(); i++) {
        n = n * 10 + (s[i] - '0');
    }
    *pn = nFrom ? -n : n;
    return true;
}

// UTF-8 without control characters: it goes into JSON, into the words and into .new/source.
bool IsPlainText(const std::string& s) {
    for (size_t i = 0; i < s.size();) {
        const unsigned char c = static_cast<unsigned char>(s[i]);
        const int nMore = c < 0x80 ? 0 : c < 0xC2 ? -1 : c < 0xE0 ? 1 : c < 0xF0 ? 2 : c < 0xF5 ? 3 : -1;
        if (nMore < 0 || c < 0x20 || c == 0x7F || s.size() - i <= static_cast<size_t>(nMore)) {
            return false;
        }
        uint32_t nCode = nMore ? c & (0x3Fu >> nMore) : c;
        for (int n = 1; n <= nMore; n++) {
            const unsigned char cNext = static_cast<unsigned char>(s[i + static_cast<size_t>(n)]);
            if ((cNext & 0xC0) != 0x80) {
                return false;
            }
            nCode = nCode << 6 | (cNext & 0x3Fu);
        }
        const bool bTooLong = (nMore == 2 && nCode < 0x800) || (nMore == 3 && nCode < 0x10000);
        if (bTooLong || nCode > 0x10FFFF || (nCode >= 0xD800 && nCode < 0xE000) || (nCode >= 0x80 && nCode < 0xA0)) {
            return false;
        }
        i += static_cast<size_t>(nMore) + 1;
    }
    return !s.empty();
}

// The next line without its \n. False when none is left, or the last one has no \n.
bool NextLine(const std::string& s, size_t* pnAt, std::string* psLine) {
    const size_t nEnd = s.find('\n', *pnAt);
    if (nEnd == std::string::npos) {
        return false;
    }
    *psLine = s.substr(*pnAt, nEnd - *pnAt);
    *pnAt = nEnd + 1;
    return true;
}

bool ParseModFile(const std::string& sLine, ModFile* ptFile) {
    const size_t nSize = sLine.find('\t') + 1;
    const size_t nModified = sLine.find('\t', nSize) + 1;
    if (!nModified) {
        return false;
    }
    ptFile->sPath = sLine.substr(0, nSize - 1);
    return IsPlainText(ptFile->sPath) &&
           ParseWhole(sLine.substr(nSize, nModified - 1 - nSize), false, &ptFile->nSize) &&
           ParseWhole(sLine.substr(nModified), true, &ptFile->nModifiedMs) &&
           (ptFile->sPath.back() != '/' || ptFile->nSize == 0);
}

}  // namespace

bool FindGame(const Config& tConfig, const std::string& sId, RequestedGame* ptGame) {
    const ModPlace tPlace = PlaceOf(tConfig);
    const bool bMod = !sId.empty();
    if (bMod && (tConfig.sSharedDir.empty() || !IsInstalled(tPlace, sId))) {
        return false;
    }
    *ptGame = RequestedGame();
    ptGame->sId = sId;
    ptGame->sSaveDir = bMod ? GameSaveDir(tPlace, sId) : tConfig.sSaveDir;
    ptGame->sBackupDir = bMod ? GameBackupDir(tPlace, sId) : tConfig.sBackupDir;
    ptGame->tLabel = LabelOf(tPlace, sId);
    ptGame->bHasLimits = LimitsOf(tPlace, sId, &ptGame->tLimits);
    return true;
}

std::string GamesJson(const Config& tConfig) {
    std::vector<GameInfo> aGames;
    if (tConfig.sSharedDir.empty()) {
        aGames.resize(1);
        aGames[0].sName = "Diablo II";
    } else {
        aGames = ListGames(PlaceOf(tConfig));
    }
    std::string s;
    for (const GameInfo& t : aGames) {
        if (t.bInstalled) {
            const int nCharacters = t.sId.empty() ? CountCharacters(tConfig.sSaveDir) : t.nCharacters;
            s += (s.empty() ? "" : ",") + ("{\"id\":" + Json(t.sId)) + ",\"name\":" + Json(t.sName) +
                 ",\"characters\":" + std::to_string(nCharacters) + ",\"patch\":" + Json(t.sPatchSha) + "}";
        }
    }
    return "[" + s + "]";
}

bool ParseModList(const std::string& sBody, ModSource* ptSource, std::vector<int>* paSame) {
    ModSource tSource;
    std::vector<int> aSame;
    std::map<std::string, int> aEntries;
    std::vector<bool> aCompared;
    bool bIni = false;
    std::string sLine;
    size_t nAt = 0;
    while (nAt < sBody.size() && !bIni) {
        if (!NextLine(sBody, &nAt, &sLine)) {
            return false;
        }
        if (sLine.empty()) {
            bIni = true;
        } else if (sLine.find('\t') != std::string::npos) {
            ModFile tFile;
            if (!aCompared.empty() || !ParseModFile(sLine, &tFile) ||
                !aEntries.emplace(tFile.sPath, static_cast<int>(tSource.aFiles.size())).second) {
                return false;
            }
            tSource.aFiles.push_back(tFile);
        } else {
            const auto it = aEntries.find(sLine.substr(1));
            aCompared.resize(tSource.aFiles.size());
            if ((sLine[0] != '=' && sLine[0] != '!') || it == aEntries.end() ||
                aCompared[static_cast<size_t>(it->second)]) {
                return false;
            }
            aCompared[static_cast<size_t>(it->second)] = true;
            (sLine[0] == '=' ? aSame : tSource.aDifferent).push_back(it->second);
        }
    }
    if (bIni) {
        if (!NextLine(sBody, &nAt, &sLine) || !aEntries.count(sLine)) {
            return false;
        }
        tSource.nIni = aEntries[sLine];
        tSource.sIni = sBody.substr(nAt);
    }
    *ptSource = std::move(tSource);
    *paSame = std::move(aSame);
    return true;
}

std::string ModAskJson(const ModSource& tSource, const ModVerdict& tVerdict) {
    const auto Path = [&](int nEntry) { return "\"path\":" + Json(tSource.aFiles[static_cast<size_t>(nEntry)].sPath); };
    if (tVerdict.eDo == ModVerdict::Do::ReadIni) {
        return "{\"ini\":" + Json(tSource.aFiles[static_cast<size_t>(tVerdict.nIni)].sPath) + "}";
    }
    if (tVerdict.eDo != ModVerdict::Do::Compare) {
        return "";
    }
    std::string s;
    for (const ModVerdict::Tail& t : tVerdict.aCompare) {
        s += (s.empty() ? "{" : ",{") + Path(t.nEntry) + ",\"tail\":" + std::to_string(t.nTail) +
             ",\"crc\":" + std::to_string(t.nCrc) + "}";
    }
    return "{\"compare\":[" + s + "]}";
}

}  // namespace PhoneSetup

#endif  // !defined(_WIN32)
