// PhoneSetup: characters from the separate app (CharacterMove.h).
// The build looks for the next include to leave d2_platform.h out of this unit (_reads_host in cmake/*-modern.cmake):
// its Winsock names clash with the host's sockets.
#if 0
#include "Source/StormMac/Win32Posix/Win32PosixHost.h"
#endif
#if !defined(_WIN32)

#include "Source/StormMac/Win32Posix/CharacterMove.h"

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <map>
#include <utility>

#include "Source/D2Headers/D2SaveSize.h"
#include "Source/StormMac/Win32Posix/PhoneSetupInternal.h"

namespace PhoneSetup {

namespace {

const char* const kMapTypes[] = {"map", "ma0", "ma1", "ma2", "ma3"};

bool SameText(const std::string& a, const std::string& b) { return strcasecmp(a.c_str(), b.c_str()) == 0; }

bool IsMapType(const std::string& sType) {
    return std::any_of(std::begin(kMapTypes), std::end(kMapTypes), [&](const char* sz) { return sType == sz; });
}

uint32_t CrcOf(const std::string& s) { return Crc32(0, s.data(), s.size()); }

// ---- a .d2s ----

struct Header {
    bool bOk = false;  // 1.14's own form; for an older one nothing here is known
    uint32_t nStatus = 0;
    int nClass = 0;
    int nLevel = 0;
    uint32_t nMade = 0;
    uint32_t nSaved = 0;
    bool IsNew() const { return (nStatus & 1) != 0; }
    bool IsHardcore() const { return (nStatus & 4) != 0; }
    bool IsExpansion() const { return (nStatus & 0x20) != 0; }
    bool IsDead() const { return bOk && IsHardcore() && (nStatus & 8) != 0; }
};

uint32_t U32(const std::string& s, size_t nAt) {
    uint32_t n = 0;
    for (size_t i = 0; i < 4; i++) {
        n |= static_cast<uint32_t>(static_cast<uint8_t>(s[nAt + i])) << i * 8;
    }
    return n;
}
uint32_t U16(const std::string& s, size_t nAt) {
    return static_cast<uint32_t>(static_cast<uint8_t>(s[nAt])) | static_cast<uint32_t>(static_cast<uint8_t>(s[nAt + 1])) << 8;
}

Header HeaderOf(const std::string& s) {
    Header t;
    if (s.size() < 0x34 || U32(s, 0) != 0xAA55AA55 || U32(s, 4) < 0x5C || U32(s, 4) > 0x60) {
        return t;
    }
    t.bOk = true;
    t.nStatus = U32(s, 0x24);
    t.nClass = static_cast<uint8_t>(s[0x28]);
    t.nLevel = static_cast<uint8_t>(s[0x2B]);
    t.nMade = U32(s, 0x2C);
    t.nSaved = U32(s, 0x30);
    return t;
}

// Whether the one here can be the other one, played on. The game keeps when a character was made only until its first
// save, so that alone says little; ForgetOpened is what tells a new one of the same name.
bool CanComeFrom(const Header& tHere, const Header& tThere) {
    const bool bMadeOk = tHere.nMade == tThere.nMade || (tThere.IsNew() && !tHere.IsNew() && tHere.nMade == 0);
    return tHere.bOk && tThere.bOk && tHere.nClass == tThere.nClass && tHere.IsHardcore() == tThere.IsHardcore() &&
           (tHere.IsExpansion() || !tThere.IsExpansion()) && tHere.nLevel >= tThere.nLevel &&
           (!tHere.IsNew() || tThere.IsNew()) && bMadeOk;
}

// ---- files ----

bool ReadAll(int nFd, size_t nMax, std::string* psData) {
    psData->clear();
    char aPart[65536];
    for (;;) {
        const ssize_t n = read(nFd, aPart, sizeof(aPart));
        if (n < 0 && errno == EINTR) {
            continue;
        }
        if (n <= 0) {
            return n == 0;
        }
        psData->append(aPart, static_cast<size_t>(n));
        if (psData->size() > nMax) {
            return true;  // the caller sees that it is too much
        }
    }
}

bool ReadFile(const std::string& sPath, size_t nMax, std::string* psData) {
    const int nFd = open(sPath.c_str(), O_RDONLY | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC);
    if (nFd < 0) {
        return false;
    }
    struct stat tStat;
    const bool bOk = fstat(nFd, &tStat) == 0 && S_ISREG(tStat.st_mode) && ReadAll(nFd, nMax, psData) && psData->size() <= nMax;
    close(nFd);
    return bOk;
}

// ---- the zip, as MakeBackup writes it: stored, one entry behind the other ----

struct Entry {
    std::string sName;
    size_t nAt = 0;
    size_t nSize = 0;
    uint32_t nCrc = 0;
};

constexpr size_t kLocalSize = 30, kCentralSize = 46, kEndSize = 22;

bool ReadEntries(const std::string& s, std::vector<Entry>* paEntries) {
    if (s.size() < kEndSize) {
        return false;
    }
    const size_t nEnd = s.size() - kEndSize;
    const size_t nCount = U16(s, nEnd + 8), nDirSize = U32(s, nEnd + 12), nDir = U32(s, nEnd + 16);
    if (U32(s, nEnd) != 0x06054B50 || U32(s, nEnd + 4) != 0 || U16(s, nEnd + 10) != nCount || U16(s, nEnd + 20) != 0 ||
        nDir > nEnd || nDirSize != nEnd - nDir) {
        return false;
    }
    size_t nCentral = nDir, nLocal = 0;
    for (size_t i = 0; i < nCount; i++) {
        if (nEnd - nCentral < kCentralSize || U32(s, nCentral) != 0x02014B50) {
            return false;
        }
        Entry t;
        t.nCrc = U32(s, nCentral + 16);
        t.nSize = U32(s, nCentral + 24);
        const size_t nName = U16(s, nCentral + 28);
        const bool bPlain = U16(s, nCentral + 8) == 0 && U16(s, nCentral + 10) == 0 && U32(s, nCentral + 20) == t.nSize &&
                            U16(s, nCentral + 30) == 0 && U16(s, nCentral + 32) == 0;
        if (!bPlain || nEnd - nCentral - kCentralSize < nName || U32(s, nCentral + 42) != nLocal) {
            return false;
        }
        t.sName = s.substr(nCentral + kCentralSize, nName);
        // The local header says the same, from the version to the length of the extra field.
        if (nDir - nLocal < kLocalSize || U32(s, nLocal) != 0x04034B50 ||
            s.compare(nLocal + 4, 26, s, nCentral + 6, 26) != 0 || nDir - nLocal - kLocalSize < nName ||
            s.compare(nLocal + kLocalSize, nName, t.sName) != 0) {
            return false;
        }
        t.nAt = nLocal + kLocalSize + nName;
        if (nDir - t.nAt < t.nSize || Crc32(0, s.data() + t.nAt, t.nSize) != t.nCrc) {
            return false;
        }
        nLocal = t.nAt + t.nSize;
        nCentral += kCentralSize + nName;
        paEntries->push_back(t);
    }
    return nCentral == nEnd && nLocal == nDir;
}

// "Hero.d2s" into its two parts; false for every name that the app does not write.
bool SplitName(const std::string& sFile, std::string* psName, std::string* psType) {
    const size_t nDot = sFile.find('.');
    if (nDot == std::string::npos) {
        return false;
    }
    *psName = sFile.substr(0, nDot);
    *psType = sFile.substr(nDot + 1);
    for (char& c : *psType) {
        c = c >= 'A' && c <= 'Z' ? static_cast<char>(c + 32) : c;
    }
    return IsCharacterName(*psName) && (*psType == "d2s" || *psType == "key" || IsMapType(*psType));
}

struct Label {
    std::map<std::string, std::string> aValues;
    std::vector<std::string> asFiles;
};

bool ReadLabel(const std::string& sText, Label* ptLabel) {
    size_t nAt = 0;
    while (nAt < sText.size()) {
        const size_t nEnd = sText.find('\n', nAt), nIs = sText.find('=', nAt);
        if (nEnd == std::string::npos) {
            return false;  // cut short
        }
        if (nIs < nEnd) {
            const std::string sKey = sText.substr(nAt, nIs - nAt), sValue = sText.substr(nIs + 1, nEnd - nIs - 1);
            if (sKey == "File") {
                ptLabel->asFiles.push_back(sValue);
            } else if (!ptLabel->aValues.emplace(sKey, sValue).second) {
                return false;
            }
        }
        nAt = nEnd + 1;
    }
    return true;
}

ImportResult ErrorOf(int nError) {
    return nError == ENOSPC || nError == EDQUOT ? ImportResult::NoSpace : ImportResult::Failed;
}

const MovedCharacter* LineOf(const std::vector<MovedCharacter>& aMoved, const std::string& sName) {
    for (const MovedCharacter& t : aMoved) {
        if (SameText(t.sName, sName)) {
            return &t;
        }
    }
    return nullptr;
}

}  // namespace

// ---- what is on the phone ----

struct CharacterMove::Here {
    int nD2s = 0;                              // more than one under other spellings of the name
    std::map<std::string, std::string> aData;  // by type; of the .d2s the only one, or the last
    bool bRead = true;                         // all of them could be read
};

CharacterMove::Here CharacterMove::LookHere(const std::string& sName) const {
    Here tHere;
    const std::string sDir = GameSaveDir(m_tPlace, m_sId);
    DIR* pDir = opendir(sDir.c_str());
    if (!pDir) {
        tHere.bRead = errno == ENOENT;
        return tHere;
    }
    while (const dirent* pEntry = readdir(pDir)) {
        std::string sOwn, sType, sData;
        if (!SplitName(pEntry->d_name, &sOwn, &sType) || !SameText(sOwn, sName)) {
            continue;
        }
        tHere.bRead = ReadFile(sDir + "/" + pEntry->d_name, static_cast<size_t>(kMaxCharacterBody), &sData) && tHere.bRead;
        tHere.nD2s += sType == "d2s";
        tHere.aData[sType] = sData;
    }
    closedir(pDir);
    return tHere;
}

bool TakesSeparateApp(const GameInfo& tGame) {
    const KnownPatch* ptKnown = FindKnownPatch(tGame.sPatchSha);
    return tGame.bInstalled && ptKnown && !strcmp(ptKnown->szName, "Median XL 2012");
}

MovedSummary SummaryOf(const ModPlace& tPlace, const std::string& sId) {
    MovedSummary tSummary;
    for (const MovedCharacter& t : ReadMoved(tPlace, sId)) {
        std::string sData;
        const bool bAsItCame = ReadFile(GameSaveDir(tPlace, sId) + "/" + t.sName + ".d2s", D2_SAVE_FILE_MAX, &sData) && CrcOf(sData) == t.nCrc;
        const bool bOpened = t.bOpened || (bAsItCame && HeaderOf(sData).IsDead());
        tSummary.nMoved++;
        tSummary.nOpened += bOpened;
        if (bAsItCame && !bOpened) {
            tSummary.asToOpen.push_back(t.sName);
        }
    }
    return tSummary;
}

// ---- the zip ----

CharacterMove::ReadResult CharacterMove::Read(const ModPlace& tPlace, const std::string& sId, const std::string& sApp,
                                              int nFd) {
    std::string sZip;
    if (!ReadAll(nFd, static_cast<size_t>(kMaxBackup), &sZip)) {
        sZip.clear();
    }
    return Take(tPlace, sId, sApp, std::move(sZip));
}

CharacterMove::ReadResult CharacterMove::Take(const ModPlace& tPlace, const std::string& sId, const std::string& sApp,
                                              std::string sZip) {
    *this = CharacterMove();
    ModIni tIni;
    if (!IsInstalled(tPlace, sId) || !ReadModIni(tPlace, sId, &tIni) || !LimitsOf(tPlace, sId, &m_tLimits)) {
        return ReadResult::NotThere;
    }
    if (sZip.size() > static_cast<size_t>(kMaxBackup)) {
        return ReadResult::TooLarge;
    }
    m_tPlace = tPlace;
    m_sId = sId;
    m_sZip = std::move(sZip);
    const ReadResult eResult = Unpack(tIni.sPatchSha, sApp);
    if (eResult != ReadResult::Ok) {
        *this = CharacterMove();
    }
    return eResult;
}

CharacterMove::ReadResult CharacterMove::Unpack(const std::string& sPatchSha, const std::string& sApp) {
    std::vector<Entry> aEntries;
    Label tLabel;
    if (!ReadEntries(m_sZip, &aEntries) || aEntries.empty() || aEntries.back().sName != kBackupLabelFile ||
        !ReadLabel(m_sZip.substr(aEntries.back().nAt, aEntries.back().nSize), &tLabel) ||
        tLabel.aValues["From"] != kFromSeparateApp || sApp.empty() || tLabel.aValues["App"] != sApp) {
        return ReadResult::Broken;
    }
    aEntries.pop_back();
    std::vector<std::string> asFiles;
    int nD2s = 0;
    for (const Entry& tEntry : aEntries) {
        std::string sName;
        File tFile;
        if (!SplitName(tEntry.sName, &sName, &tFile.sType)) {
            return ReadResult::Broken;
        }
        char szSum[32];
        snprintf(szSum, sizeof(szSum), " %u %08x", static_cast<unsigned>(tEntry.nSize), tEntry.nCrc);
        asFiles.push_back(tEntry.sName + szSum);
        tFile.nAt = tEntry.nAt;
        tFile.nSize = tEntry.nSize;
        auto it = std::find_if(m_aThere.begin(), m_aThere.end(), [&](const There& t) { return SameText(t.sName, sName); });
        if (it == m_aThere.end()) {
            it = m_aThere.insert(m_aThere.end(), There());
        }
        it->bTwice = it->bTwice || std::any_of(it->aFiles.begin(), it->aFiles.end(), [&](const File& t) { return t.sType == tFile.sType; });
        if (it->sName.empty() || tFile.sType == "d2s") {
            it->sName = sName;
        }
        it->aFiles.push_back(tFile);
        nD2s += tFile.sType == "d2s";
    }
    std::sort(asFiles.begin(), asFiles.end());
    std::sort(tLabel.asFiles.begin(), tLabel.asFiles.end());
    if (asFiles != tLabel.asFiles || std::adjacent_find(asFiles.begin(), asFiles.end()) != asFiles.end() ||
        tLabel.aValues["Characters"] != std::to_string(nD2s)) {
        return ReadResult::Broken;
    }
    if (sPatchSha.empty() || tLabel.aValues["PatchSha"] != sPatchSha) {
        return ReadResult::OtherPatch;
    }
    // What is left of a character that was deleted there is none.
    m_aThere.erase(std::remove_if(m_aThere.begin(), m_aThere.end(), [&](const There& t) {
        return std::none_of(t.aFiles.begin(), t.aFiles.end(), [](const File& tFile) { return tFile.sType == "d2s"; });
    }), m_aThere.end());
    return m_aThere.empty() ? ReadResult::NoCharacters : ReadResult::Ok;
}

const CharacterMove::There* CharacterMove::Find(const std::string& sName) const {
    const auto it = std::find_if(m_aThere.begin(), m_aThere.end(), [&](const There& t) { return t.sName == sName; });
    return it == m_aThere.end() ? nullptr : &*it;
}

std::string CharacterMove::DataOf(const There& t, const char* szType) const {
    for (const File& tFile : t.aFiles) {
        if (tFile.sType == szType) {
            return m_sZip.substr(tFile.nAt, tFile.nSize);
        }
    }
    return "";
}

std::vector<SaveFile> CharacterMove::FilesOf(const There& t, bool bMap) const {
    std::vector<SaveFile> aFiles;
    for (const File& tFile : t.aFiles) {
        if (bMap || !IsMapType(tFile.sType)) {
            aFiles.push_back({tFile.sType, m_sZip.substr(tFile.nAt, tFile.nSize)});
        }
    }
    return aFiles;
}

// ---- comparing ----

ImportResult CharacterMove::TryImport(const There& t, bool bMap, bool bReplace) const {
    return ImportCharacter(GameSaveDir(m_tPlace, m_sId), GameBackupDir(m_tPlace, m_sId), t.sName, FilesOf(t, bMap), bReplace, m_tLimits);
}

// Whether the one here is the one there, byte for byte. bCopied: moved.ini says that these bytes were brought over;
// then other keys here are the player's own, and a map that differs is one that did not come.
bool CharacterMove::IsSame(const There& t, const Here& tHere, bool bCopied, bool* pbMapLost) const {
    *pbMapLost = false;
    if (t.bTwice || tHere.nD2s != 1 || !tHere.bRead || tHere.aData.at("d2s") != DataOf(t, "d2s")) {
        return false;
    }
    bool bKeys = true;
    for (const SaveFile& tFile : FilesOf(t, true)) {
        const auto it = tHere.aData.find(tFile.sType);
        const bool bEqual = it != tHere.aData.end() && it->second == tFile.sData;
        *pbMapLost = *pbMapLost || (!bEqual && IsMapType(tFile.sType));
        bKeys = bKeys && (bEqual || tFile.sType != "key");
    }
    // With one here nothing is written: BadSave says that this map would not have come either.
    return bCopied || (bKeys && (!*pbMapLost || TryImport(t, true, false) == ImportResult::BadSave));
}

bool CharacterMove::WriteLine(const There& t, MovedHow eHow, bool bOpened) const {
    return MergeMoved(m_tPlace, m_sId, {{t.sName, CrcOf(DataOf(t, "d2s")), bOpened, eHow}});
}

std::vector<CharacterMove::Character> CharacterMove::Look() {
    const std::vector<MovedCharacter> aMoved = ReadMoved(m_tPlace, m_sId);
    const std::vector<PhoneSetup::Character> aReadable = ListCharacters(GameSaveDir(m_tPlace, m_sId), m_tLimits);
    std::vector<Character> aOut;
    for (const There& t : m_aThere) {
        const std::string sThere = DataOf(t, "d2s");
        const Header tThere = HeaderOf(sThere);
        const Here tHere = LookHere(t.sName);
        const Header tNow = tHere.nD2s == 1 ? HeaderOf(tHere.aData.at("d2s")) : Header();
        const MovedCharacter* ptLine = LineOf(aMoved, t.sName);
        const bool bCopied = ptLine && ptLine->nCrc == CrcOf(sThere);
        const bool bCame = bCopied && (ptLine->eHow == MovedHow::Brought || ptLine->eHow == MovedHow::WithoutMap);
        const bool bReadable = tHere.bRead && std::any_of(aReadable.begin(), aReadable.end(), [&](const PhoneSetup::Character& tOne) {
            return SameText(tOne.sName, t.sName);
        });

        Character tOut;
        tOut.sName = t.sName;
        tOut.bHere = tHere.nD2s > 0;
        tOut.nSavedThere = tThere.nSaved;
        tOut.nSavedHere = tNow.nSaved;
        bool bMapLost;
        if (IsSame(t, tHere, bCopied, &bMapLost)) {
            tOut.bMapLost = bCame ? ptLine->eHow == MovedHow::WithoutMap : bMapLost;
            const bool bOpened = bCopied && ptLine->bOpened;
            // What is not on the disk does not count.
            const bool bNoted = bCame || WriteLine(t, tOut.bMapLost ? MovedHow::WithoutMap : MovedHow::Brought, bOpened);
            tOut.eState = !bReadable ? State::Unreadable
                          : bNoted && (bOpened || tThere.IsDead()) ? State::Works : State::NotOpened;
        } else if (!ptLine) {
            tOut.eState = State::New;
        } else if (!bCopied) {
            tOut.eState = State::PlayedThere;
        } else if (t.bTwice || (ptLine->eHow == MovedHow::Refused && !ptLine->bOpened)) {
            tOut.eState = State::Refused;
        } else if (tHere.nD2s == 0) {
            tOut.eState = State::NotHere;
        } else if (ptLine->eHow == MovedHow::KeptBack && !ptLine->bOpened) {
            tOut.eState = State::KeptBack;
        } else if (tHere.nD2s > 1 || !ptLine->bOpened || (tNow.bOk && !CanComeFrom(tNow, tThere))) {
            tOut.eState = State::Another;
        } else if (!bReadable || !tNow.bOk) {
            tOut.eState = State::Unreadable;
        } else if (tNow.nSaved < tThere.nSaved) {
            tOut.eState = State::Older;
        } else {
            tOut.eState = State::Works;
            tOut.bMapLost = ptLine->eHow == MovedHow::WithoutMap;
        }
        aOut.push_back(tOut);
    }
    return aOut;
}

bool CharacterMove::MayGo(const std::vector<Character>& aCharacters) {
    return !aCharacters.empty() && std::all_of(aCharacters.begin(), aCharacters.end(),
                                               [](const Character& t) { return t.eState == State::Works; });
}

// ---- bringing ----

CharacterMove::Brought CharacterMove::Bring(const std::string& sName, bool bReplace) {
    const There* ptThere = Find(sName);
    if (!ptThere) {
        return Brought::Failed;
    }
    const There& t = *ptThere;
    const auto Not = [&](ImportResult eResult) {
        WriteLine(t, MovedHow::Refused);  // where that fails, the line says "not opened"
        return eResult == ImportResult::BadSave ? Brought::Refused : eResult == ImportResult::NoSpace ? Brought::NoSpace : Brought::Failed;
    };
    if (t.bTwice) {
        return Not(ImportResult::BadSave);
    }
    const Here tHere = LookHere(sName);
    if (tHere.nD2s > 0 && !bReplace) {
        // Nothing is written with one here: no question for what can't come anyway.
        const bool bCanCome = TryImport(t, true, false) == ImportResult::Exists || TryImport(t, false, false) == ImportResult::Exists;
        return bCanCome ? Brought::Exists : Not(ImportResult::BadSave);
    }
    ImportResult eResult = ImportResult::BadSave;
    bool bMap = true;
    for (const bool bWithMap : {true, false}) {
        bMap = bWithMap;
        if (!WriteLine(t, bMap ? MovedHow::Brought : MovedHow::WithoutMap)) {
            return Not(ErrorOf(errno));
        }
        eResult = TryImport(t, bMap, true);
        if (eResult != ImportResult::BadSave) {
            break;
        }
    }
    if (eResult != ImportResult::Saved && eResult != ImportResult::SavedAndKept) {
        return Not(eResult);
    }
    const Here tNow = LookHere(sName);
    bool bEqual = tNow.nD2s == 1 && tNow.bRead;
    for (const SaveFile& tFile : FilesOf(t, bMap)) {
        const auto it = tNow.aData.find(tFile.sType);
        bEqual = bEqual && it != tNow.aData.end() && it->second == tFile.sData;
    }
    return !bEqual ? Not(ImportResult::Failed) : bMap ? Brought::Whole : Brought::WithoutMap;
}

bool CharacterMove::Keep(const std::string& sName) {
    const There* ptThere = Find(sName);
    return ptThere && WriteLine(*ptThere, MovedHow::KeptBack);
}

}  // namespace PhoneSetup

#endif  // !defined(_WIN32)
