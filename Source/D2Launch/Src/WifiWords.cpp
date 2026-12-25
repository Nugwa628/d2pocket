// Wi-Fi play: what the title screens say and decide (WifiWords.h).
#if D2_WIFI_PLAY

#include "Source/D2Launch/Src/WifiWords.h"

#include <algorithm>
#include <cstdlib>
#include <utility>

#include "Source/StormMac/Win32Posix/WifiLimits.h"

namespace D2Launch::Src::WifiWords {

using Wifi::Collected;
using Wifi::Verdict;

// ---- the number pad ----

bool NumberPad::Type(char c) {
    const bool bDigit = c >= '0' && c <= '9';
    if (m_eKind == Pin) {
        if (!bDigit || int(m_sText.size()) >= m_nDigits) {
            return false;
        }
        m_sText += c;
        return true;
    }
    const size_t nColon = m_sText.find(':');
    const size_t nPart = m_sText.find_last_of(".:") + 1;  // npos + 1 is 0
    const std::string sPart = m_sText.substr(nPart);
    const auto nDots = std::count(m_sText.begin(), m_sText.end(), '.');
    if (c == '.' || c == ':') {
        if (sPart.empty() || nColon != std::string::npos || (c == '.' ? nDots >= 3 : nDots != 3)) {
            return false;
        }
        m_sText += c;
        return true;
    }
    if (!bDigit) {
        return false;
    }
    if (nColon != std::string::npos) {
        const long nPort = strtol((sPart + c).c_str(), nullptr, 10);
        if (nPort < 1 || nPort > 65535) {
            return false;
        }
    } else if (sPart.size() == 3 && nDots < 3) {
        m_sText += '.';
    } else if (sPart == "0" || sPart.size() == 3 || strtol((sPart + c).c_str(), nullptr, 10) > 255) {
        return false;
    }
    m_sText += c;
    return true;
}

void NumberPad::Delete() {
    if (!m_sText.empty()) {
        m_sText.pop_back();
    }
}

bool NumberPad::IsWhole() const {
    if (m_eKind == Pin) {
        return int(m_sText.size()) == m_nDigits;
    }
    return std::count(m_sText.begin(), m_sText.end(), '.') == 3 && m_sText.back() != '.' && m_sText.back() != ':';
}

// ---- lists ----

void Window::Move(int nBy, int nCount) { nTop = std::max(0, std::min(nTop + nBy, nCount - nVisible)); }

bool IsSame(const Wifi::Game& a, const Wifi::Game& b) { return a.nSession == b.nSession && a.nAddress == b.nAddress; }
bool IsSameHosting(const Wifi::Game& a, const Wifi::Game& b) { return a.nSession == b.nSession && a.sHost == b.sHost; }

int Follow(const std::vector<Wifi::Game>& aWas, int nWas, const std::vector<Wifi::Game>& aNow) {
    if (nWas < 0 || nWas >= int(aWas.size())) {
        return -1;
    }
    const auto it = std::find_if(aNow.begin(), aNow.end(), [&](const Wifi::Game& t) { return IsSame(t, aWas[nWas]); });
    return it == aNow.end() ? -1 : int(it - aNow.begin());
}

int FindAgain(const std::vector<Wifi::Game>& aGames, const Wifi::Game& tLeft) {
    const auto Only = [&](const std::function<bool(const Wifi::Game&)>& fnFits) {
        const auto it = std::find_if(aGames.begin(), aGames.end(), fnFits);
        return it != aGames.end() && std::find_if(it + 1, aGames.end(), fnFits) == aGames.end() ? int(it - aGames.begin()) : -1;
    };
    int nFound = Only([&](const Wifi::Game& t) { return IsSame(t, tLeft); });
    if (nFound < 0) {
        nFound = Only([&](const Wifi::Game& t) { return IsSameHosting(t, tLeft); });
    }
    if (nFound < 0) {
        nFound = Only([&](const Wifi::Game& t) { return t.nAddress == tLeft.nAddress; });
    }
    return nFound >= 0 ? nFound : Only([&](const Wifi::Game& t) { return t.sHost == tLeft.sHost; });
}

constexpr int kShake = 10;  // a tap may move this far

void Drag::Press(int nY, int nTop) {
    bDown = true;
    bMoved = false;
    nFromY = nY;
    nFromTop = nTop;
}

int Drag::Top(int nY, int nStep) {
    const int nMoved = nFromY - nY;
    bMoved = bMoved || std::abs(nMoved) > kShake;
    return bMoved ? nFromTop + (nMoved + (nMoved < 0 ? -nStep : nStep) / 2) / nStep : nFromTop;
}

bool PadTurn::ComesBack(bool bPadNow, bool bOnPart) { return !std::exchange(bPad, bPadNow) && bPadNow && !bOnPart; }

// ---- what fits ----

int MostDifficulty(int nProgress, bool bExpansion) { return std::max(0, std::min(nProgress / (bExpansion ? 5 : 4), 2)); }

Verdict Fits(const Wifi::Game& tGame, const Wifi::Game& tOwn, bool bExpansionHere) {
    if (tGame.nProtocol != tOwn.nProtocol) {
        return tGame.nProtocol > tOwn.nProtocol ? Verdict::OldGuest : Verdict::OldHost;
    }
    if (tGame.nRules != tOwn.nRules) {
        return tGame.nRules > tOwn.nRules ? Verdict::OldGuest : Verdict::OldHost;
    }
    if (tGame.sPatchSha != tOwn.sPatchSha) {
        return tGame.sGame == tOwn.sGame ? Verdict::OtherData : Verdict::OtherGame;
    }
    if (tGame.tData != tOwn.tData) {
        return Verdict::OtherData;
    }
    if (tGame.bExpansion && !bExpansionHere) {
        return Verdict::NeedsExpansion;
    }
    return tGame.nPlayers >= tGame.nMaxPlayers ? Verdict::Full : Verdict::Welcome;
}

std::string RowReason(Verdict eVerdict, bool bMod) {
    switch (eVerdict) {
        case Verdict::Welcome: return "";
        case Verdict::OldGuest: return "Update D2Pocket to join";
        case Verdict::OldHost: return "Has an older D2Pocket";
        case Verdict::OtherGame: return "Not the game you play";
        case Verdict::OtherData: return bMod ? "Another version of the mod" : "Other game files";
        case Verdict::NeedsExpansion: return "Needs the Expansion";
        case Verdict::Full: return "Full";
        default: return "Can't be joined";
    }
}

std::string WhyNot(const Character& tCharacter, const Wifi::Game& tGame) {
    if (tCharacter.bDead) {
        return "Is dead";
    }
    if (tCharacter.bHardcore != tGame.bHardcore) {
        return tGame.bHardcore ? "Hardcore only" : "Not for Hardcore";
    }
    if (tCharacter.bExpansion != tGame.bExpansion) {
        return tGame.bExpansion ? "Expansion only" : "Classic only";
    }
    return "";
}

std::string FinalDeath(const Character& t) {
    return t.bHardcore ? t.sName + " is Hardcore. If " + t.sName + " dies in this game, that is final." : "";
}

std::string KindOf(const Wifi::Game& tGame) {
    return std::string(tGame.bExpansion ? "Expansion" : "Classic") + " characters, " + (tGame.bHardcore ? "Hardcore" : "not Hardcore");
}

bool FirstStash(bool bPin, int nRemembered) { return bPin && nRemembered != 0; }
int RememberStash(bool bPin, bool bStash, int nRemembered) { return bPin ? bStash : nRemembered; }

std::string Shorten(const std::string& sText, int nWidth, const std::function<int(const std::string&)>& fnWidth) {
    if (fnWidth(sText) <= nWidth) {
        return sText;
    }
    std::string sShort = sText;
    while (!sShort.empty()) {
        while ((sShort.back() & 0xc0) == 0x80) {  // the rest of a UTF-8 letter
            sShort.pop_back();
        }
        sShort.pop_back();
        while (!sShort.empty() && sShort.back() == ' ') {
            sShort.pop_back();
        }
        if (fnWidth(sShort + "...") <= nWidth) {
            return sShort + "...";
        }
    }
    return "";
}

std::string AddressText(uint32_t nAddress, uint16_t nPort) {
    std::string sText;
    for (int nShift = 24; nShift >= 0; nShift -= 8) {
        sText += std::to_string(nAddress >> nShift & 255) + (nShift ? "." : "");
    }
    return nPort == Wifi::kPort ? sText : sText + ":" + std::to_string(nPort);
}

// ---- the sentences ----

namespace {

const char* const kNoWifi = "You are not on a Wi-Fi. Connect both phones to the same one, or use one phone's hotspot.";
const char* const kTwice = "what your other characters put in since then is only in a copy in Files and Characters, and what they took out exists twice.";
const char* const kUsedHere = "But you have used the shared stash on this phone since then.";

Words WithWhy(std::string sTitle, std::string sText, const std::string& sWhy) {
    Words t{std::move(sTitle), {std::move(sText)}};
    if (!sWhy.empty()) {
        t.aText.push_back(sWhy);
    }
    return t;
}

// A reason that is a sentence is the whole answer; the name of a broken rule isn't one.
Words BadSaveWords(const char* szTitle, const Names& n) {
    if (!n.sWhy.empty() && n.sWhy.back() == '.') {
        return {szTitle, {n.sWhy}};
    }
    return WithWhy(szTitle, n.sCharacter + " could not be checked, so " + n.sCharacter + " stays here, unchanged.", n.sWhy);
}

std::string StashStays(const std::string& sWhy) {
    return "Your shared stash can't be read, so it stays at home. " + (sWhy.empty() ? "" : sWhy + " ");
}

}  // namespace

Words JoinWords(Verdict eVerdict, const Names& n) {
    const std::string sTitle = n.sHost.empty() ? "Join a game" : n.sHost + "'s game";
    const std::string sGame = n.sHost + "'s game";
    const std::string& sWho = n.sCharacter;
    switch (eVerdict) {
        case Verdict::Welcome: break;
        case Verdict::WrongPin: return {sTitle, {"That is not the PIN."}};
        case Verdict::WaitAMinute: return {sTitle, {"Too many wrong PINs. Try again in a minute."}};
        case Verdict::EightDigits: return {sTitle, {"The PIN has 8 digits now."}};
        case Verdict::TooManyPins: return {sTitle, {"Too many wrong PINs. Ask the host for a new one."}};
        case Verdict::HostSaidNo: return {sTitle, {n.sHost + " did not let " + sWho + " in."}};
        case Verdict::Full: return {sTitle, {sGame + " is full."}};
        case Verdict::Closed: return {sTitle, {sGame + " takes no more players."}};
        case Verdict::HostAway: return {sTitle, {sGame + " is waiting for " + n.sHost + ". Try again in a moment."}};
        case Verdict::OldGuest:
        case Verdict::OldHost: return {"D2Pocket needs an update", {"The two phones have versions that cannot play together."}};
        case Verdict::OtherGame:
            if (n.sHostGame != n.sOwnGame) {
                return {"Not the same game", {"Both phones must play the same game or the same mod."}};
            }
            [[fallthrough]];
        case Verdict::OtherData:
            if (n.sOwnGame == "Diablo II") {
                return {"Not the same files", {"The Diablo II files on the two phones differ. Both need the original files of 1.14d."}};
            }
            return {"Not the same version", {"Both have " + n.sOwnGame + ", but not the same version of it."}};
        case Verdict::Hardcore:
        case Verdict::NotHardcore:
        case Verdict::NeedsExpansion:
        case Verdict::NeedsClassic: return {sTitle, {sGame + " is for " + n.sKind + "."}};
        case Verdict::OldSave:
            return {sTitle, {sWho + " was last saved by an older version of the game. Start " + sWho + " once in Single Player, choose Save and Exit, then join."}};
        case Verdict::NameTaken: return {sTitle, {"Somebody in this game is already called " + sWho + "."}};
        case Verdict::BadSave: return BadSaveWords(sTitle.c_str(), n);
        case Verdict::BadStash: return {"Your shared stash", {"Your shared stash could not be checked. Join without it?"}};
        case Verdict::StashUnreadable: return {"Your shared stash", {StashStays(n.sWhy) + "Join with " + sWho + " alone?"}};
        case Verdict::CollectFirst: return {sTitle, {n.sHost + "'s phone keeps a newer save of " + sWho + "."}};
        case Verdict::CantCollect:
            return {sTitle, {n.sHost + "'s phone keeps a newer save of " + sWho + ", but it isn't meant for this phone, so this " + sWho + " can't join.",
                             n.sHost + " can delete it there, in Files and Characters. What was traded in that game can then exist twice."}};
        case Verdict::HostIsFull: return {sTitle, {n.sHost + "'s phone is full. Nobody can join until there is space."}};
        case Verdict::NoSpaceHere:
            return {sTitle, {"Your phone has no free space. " + sWho + " can't be saved here, so " + sWho + " can't join.", "Make some space, then join again."}};
        case Verdict::Silent: return {sTitle, {"No game answers at " + n.sAddress + ". Is it hosting, and on this Wi-Fi?"}};
        case Verdict::NoWifi: return {sTitle, {kNoWifi}};
        case Verdict::Removed: return {sTitle, {sWho + " can't come back this way. Choose " + sGame + " in the list to join it anew."}};
        case Verdict::NotLocal: return {sTitle, {n.sAddress + " is not an address on a Wi-Fi. Enter the address from the host's game menu, under Wi-Fi game."}};
        case Verdict::Failed: break;
    }
    return WithWhy(sTitle, sWho.empty() ? "The game could not be joined." : sWho + " could not join " + sGame + ".", n.sWhy);
}

Words HostWords(Verdict eVerdict, const Names& n) {
    const char* const szTitle = "Host a game";
    switch (eVerdict) {
        case Verdict::NoWifi: return {szTitle, {kNoWifi}};
        case Verdict::OldSave:
            return {szTitle, {n.sCharacter + " was last saved by an older version of the game. Start " + n.sCharacter + " once in Single Player, choose Save and Exit, then host."}};
        case Verdict::BadSave: return BadSaveWords(szTitle, n);
        case Verdict::BadStash: return {"Your shared stash", {"Your shared stash could not be checked. Host without it?"}};
        case Verdict::StashUnreadable:
            return {"Your shared stash", {StashStays(n.sWhy) + "Host with " + n.sCharacter + " alone?"}};
        case Verdict::HostIsFull:
        case Verdict::NoSpaceHere: return {szTitle, {"Your phone has no free space. Nobody could be saved, so the game was not opened.", "Make some space, then try again."}};
        default: return WithWhy(szTitle, "The game could not be opened on this Wi-Fi.", n.sWhy);
    }
}

bool IsSettled(const Collected& c) {
    return c.eWhat == Collected::Nothing || ((c.eWhat == Collected::Delivered || c.eWhat == Collected::Dropped) && c.sWhy.empty());
}

bool AsksForNoteToGo(const Collected& c, const Wifi::NoteInfo& tNote, const Wifi::Game& tGame) {
    return c.eWhat == Collected::Unknown && tNote.bRemind && tNote.sHost == tGame.sHost;
}

Words UnknownThereWords(const Wifi::NoteInfo& t) {
    const std::string sHere = t.bStash ? "Are the " + t.sCharacter + " and the shared stash on this phone the only ones now?"
                                       : "Is the " + t.sCharacter + " on this phone the only one now?";
    return {"No newer save there", {t.sHost + "'s phone has no newer save of " + t.sCharacter + " for this phone. It may have been deleted there, D2Pocket may have been "
                                    "installed anew, or you played with another phone.",
                                    sHere + " Then you need no reminder. But if another phone still keeps something newer, items can exist twice.",
                                    "If you are not sure, choose Continue."}};
}

Words DiedWords(const Collected& c) {
    const std::string& sWho = c.tNote.sCharacter;
    std::string sText = sWho + " has died.";
    if (c.eWhat == Collected::Dropped) {
        sText += c.bStash ? " The newer shared stash was dropped." : " The living " + sWho + " on " + c.tNote.sHost + "'s phone is not taken.";
    }
    return {sWho + " has died", {sText}};
}

Words CollectWords(const Collected& c) {
    const std::string sPhone = c.tNote.sHost + "'s phone", &sWho = c.tNote.sCharacter;
    Words t{"A newer save of " + sWho, {}};
    switch (c.eWhat) {
        case Collected::AskStash:
            if (c.bDied) {
                t = {sWho + " has died", {sWho + " has died. " + sPhone + " has a newer shared stash. " + kUsedHere, std::string("Take the stash: ") + kTwice}};
                break;
            }
            t.aText = {sPhone + " has a newer save of " + sWho + " and a newer shared stash. " + kUsedHere, std::string("Take both: ") + kTwice};
            break;
        case Collected::AskCharacter:
            t.aText = {sWho + " was changed here since then."};
            if (c.bStash) {
                t.aText = {sWho + " was changed here since then. A newer shared stash comes with the save from " + c.tNote.sHost +
                           "'s game. Copies of the " + sWho + " and the shared stash on this phone go to Files and Characters.", std::string("Take both: ") + kTwice};
            }
            break;
        case Collected::Delivered:
        case Collected::Dropped: {
            const bool bStash = c.tNote.bStash;
            if (c.bDied) {
                const bool bStashDropped = c.eWhat == Collected::Dropped && c.bStash;
                t = WithWhy("Not finished yet", bStashDropped ? sWho + " has died. The newer shared stash is not dropped on " + sPhone + " yet." : DiedWords(c).aText[0], c.sWhy);
                if (bStash) {
                    t.aText.push_back("There may be an even newer shared stash on " + sPhone + ". Choose " + c.tNote.sHost +
                                      "'s game again before you use the shared stash, or items can exist twice.");
                }
                return t;
            }
            t = WithWhy("Not finished yet", c.eWhat == Collected::Delivered ? "The newer save of " + sWho + " from " + sPhone + " is on this phone now."
                                                                          : "The newer save of " + sWho + " is not dropped on " + sPhone + " yet.", c.sWhy);
            t.aText.push_back("There may be an even newer save on " + sPhone + ". Join " + c.tNote.sHost + "'s game again before you play " + sWho +
                              (bStash ? " or use the shared stash" : "") + ", or items can exist twice.");
            return t;
        }
        case Collected::OtherVersion: return {t.sTitle, {sPhone + " keeps a newer save of " + sWho + ". Update D2Pocket on both phones to get it."}};
        default: return WithWhy(t.sTitle, sPhone + " keeps a newer save of " + sWho + ", but it could not be fetched.", c.sWhy);
    }
    t.aText.push_back(c.bDied ? "If you choose Not now, you are asked again the next time you choose " + c.tNote.sHost + "'s game."
                              : std::string("Until you take ") + (c.eWhat == Collected::AskStash ? "them, " : "it, ") + sWho + " can't enter " + c.tNote.sHost + "'s games.");
    if (c.bMayDrop) {
        t.aText.push_back("If you choose Drop it, what was traded in the lost minutes can then exist twice.");
    }
    return t;
}

Words AloneWords(Wifi::NotesState eState, const std::vector<Wifi::NoteInfo>& aNotes, const std::string& sCharacter, Wifi::NoteInfo* ptNote) {
    for (const bool bCharacter : {true, false}) {
        for (const Wifi::NoteInfo& t : aNotes) {
            if (t.bRemind && (bCharacter ? t.sCharacter == sCharacter : t.bStash)) {
                *ptNote = t;
                return {"Before you play", {t.sHost + "'s phone may keep a newer " + (bCharacter ? "save of " + sCharacter : "shared stash") + ". Join " + t.sHost +
                                            "'s game again to get it."}};
            }
        }
    }
    *ptNote = {};
    if (eState == Wifi::NotesState::Unreadable) {
        return {"Before you play", {"D2Pocket can't read its note about your last Wi-Fi game. If a friend's phone keeps a newer " +
                                    (sCharacter.empty() ? "shared stash" : "save of " + sCharacter) +
                                    ", playing now can double or lose items."}};
    }
    return {};
}

std::vector<Wifi::NoteInfo> OpenNotes(std::vector<Wifi::NoteInfo> aNotes, const std::set<uint64_t>& aSettled) {
    aNotes.erase(std::remove_if(aNotes.begin(), aNotes.end(), [&](const auto& t) { return aSettled.count(t.nId); }), aNotes.end());
    return aNotes;
}

std::vector<Wifi::NoteInfo> WithoutStash(std::vector<Wifi::NoteInfo> aNotes) {
    for (Wifi::NoteInfo& t : aNotes) {
        t.bStash = false;
    }
    return aNotes;
}

Words FetchedWords(const Names& n, bool bDelivered) {
    return {n.sHost + "'s game", {bDelivered ? "The newest save of " + n.sCharacter + " is on this phone now."
                                             : "The newer save of " + n.sCharacter + " was dropped. You join with the " + n.sCharacter + " on this phone."}};
}

}  // namespace D2Launch::Src::WifiWords

#endif
