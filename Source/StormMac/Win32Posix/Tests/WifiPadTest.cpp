// What the title screens of Wi-Fi play decide without a game: the number pad, lists, what fits, the stash choice and every sentence.
#include <cstdio>
#include <string>

#include "Source/D2Launch/Src/WifiWords.h"
#include "Source/StormMac/Win32Posix/WifiLimits.h"

using namespace D2Launch::Src::WifiWords;
using Wifi::Collected;
using Wifi::Verdict;

static int gnFailed = 0;

static void Check(bool bGood, const char* szWhat, const std::string& sGot = "") {
    if (!bGood) {
        printf("FAILED: %s%s%s\n", szWhat, sGot.empty() ? "" : ": ", sGot.c_str());
        gnFailed++;
    }
}

static std::string Typed(NumberPad tPad, const char* szKeys) {
    for (const char* p = szKeys; *p; p++) {
        if (*p == '<') {
            tPad.Delete();
        } else {
            tPad.Type(*p);
        }
    }
    return tPad.Text() + (tPad.IsWhole() ? "!" : "");
}

static void TestPad() {
    const NumberPad tPin(NumberPad::Pin, 4), tLong(NumberPad::Pin, 8), tAddress(NumberPad::Address);
    const struct { const NumberPad& tPad; const char* szKeys; const char* szWant; } aCases[] = {
        {tPin, "", ""},
        {tPin, "<", ""},
        {tPin, "407", "407"},
        {tPin, "4072", "4072!"},
        {tPin, "40729", "4072!"},
        {tPin, "0000", "0000!"},
        {tPin, "4.0:7a2", "4072!"},
        {tPin, "4072<<9", "409"},
        {tLong, "4072", "4072"},
        {tLong, "40729135", "40729135!"},
        {tAddress, "192.0.2.24", "192.0.2.24!"},
        {tAddress, "19851.1002", "198.51.100.2!"},  // a point by itself after three digits
        {tAddress, "192.0.2", "192.0.2"},
        {tAddress, "192.0.2.", "192.0.2."},
        {tAddress, "192.0.2.24:41141", "192.0.2.24:41141!"},
        {tAddress, "192.0.2.24:", "192.0.2.24:"},
        {tAddress, "192.0.2.24:0", "192.0.2.24:"},
        {tAddress, "192.0.2.24:65536", "192.0.2.24:6553!"},
        {tAddress, "192.0.2:", "192.0.2"},
        {tAddress, "256", "25"},
        {tAddress, "192.0.2.1", "192.0.2.1!"},
        {tAddress, "01", "0"},
        {tAddress, "..1..2", "1.2"},
        {tAddress, "203.0.113.4.5", "203.0.113.45!"},
        {tAddress, "203.0.113.255", "203.0.113.255!"},
        {tAddress, "203.0.113.2556", "203.0.113.255!"},
    };
    for (const auto& t : aCases) {
        const std::string sGot = Typed(t.tPad, t.szKeys);
        Check(sGot == t.szWant, t.szKeys, sGot + " instead of " + t.szWant);
    }
}

static void TestLists() {
    Window t;
    t.Move(-1, 32);
    Check(t.nTop == 0 && !t.IsMoreAbove() && t.IsMoreBelow(32), "the list begins at the top");
    t.Move(100, 32);
    Check(t.nTop == 28 && t.IsMoreAbove() && !t.IsMoreBelow(32), "it ends with the last game at the bottom");
    t.Move(0, 6);
    Check(t.nTop == 2, "games went: no empty rows below");
    t.Move(0, 3);
    Check(t.nTop == 0 && !t.IsMoreAbove() && !t.IsMoreBelow(3), "a short list doesn't move");
    t.Move(0, 0);
    Check(t.nTop == 0, "an empty one neither");

    Drag d;
    d.Press(200, 3);
    Check(d.Top(195, 82) == 3 && !d.bMoved, "a tap may shake a little");
    Check(d.Top(110, 82) == 4 && d.bMoved, "up by a row shows the next one");
    Check(d.Top(200, 82) == 3 && d.bMoved, "back again, but it stays a drag");
    Check(d.Top(370, 82) == 1, "down shows those above");
    d.Press(300, 0);
    Check(!d.bMoved, "the next finger begins anew");
}

static void TestSameGame() {
    Wifi::Game tReal, tCopy, tOther;
    tReal.nSession = tCopy.nSession = 7;
    tReal.nAddress = 0xC0000218;
    tCopy.nAddress = 0xC0000219;
    tOther.nSession = 8;
    tOther.nAddress = tReal.nAddress;
    Wifi::Game tLater = tReal;
    tLater.nPlayers = 5;
    tLater.nPinDigits = 8;
    Check(IsSame(tReal, tLater), "a game stays the same when its players and PIN change");
    Check(!IsSame(tReal, tCopy), "a copied session number from another address is another game");
    Check(!IsSame(tReal, tOther), "so is another session from the same address");

    Wifi::Game tMoved = tReal, tNamesake;
    tMoved.nSession = 9;
    tMoved.nAddress = 0xC000021E;
    tReal.sHost = tMoved.sHost = tNamesake.sHost = "Maira";
    tOther.sHost = "Bram";
    tNamesake.nSession = 10;
    tNamesake.nAddress = 0xC0000220;
    Check(FindAgain({tMoved, tCopy, tReal}, tReal) == 2, "Join again finds the game that was left");
    Check(FindAgain({tMoved, tOther}, tReal) == 1, "else the new one from the same phone, whoever hosts there now");
    Check(FindAgain({tCopy, tMoved}, tReal) == 1, "else the one of the same host at another address");
    Check(FindAgain({tNamesake, tMoved}, tReal) == -1, "never one of two with the same name");
    Wifi::Game tElsewhere = tReal;
    tElsewhere.nAddress = 0xC0000221;
    Check(FindAgain({tOther, tElsewhere, tMoved}, tReal) == 1, "the same hosting at a new address goes before another game at the old one");
    Check(FindAgain({tElsewhere, tReal}, tReal) == 1, "but never before the game that is still where it was");
    Check(IsSameHosting(tElsewhere, tReal) && !IsSameHosting(tCopy, tReal) && !IsSameHosting(tMoved, tReal), "the same hosting has the session and the host");
    Wifi::Game tTwin = tElsewhere;
    tTwin.nAddress = 0xC0000222;
    Check(FindAgain({tElsewhere, tTwin}, tReal) == -1, "of two that say so neither is believed");
    Check(FindAgain({tCopy}, tReal) == -1 && FindAgain({}, tReal) == -1, "nor a stranger's with a copied number");

    Check(Follow({tReal}, 0, {tCopy, tReal}) == 1, "the copy comes in above: the real one is followed");
    Check(Follow({tCopy, tReal}, 1, {tCopy, tOther, tReal}) == 2, "with both there each keeps its own place");
    Check(Follow({tCopy, tReal}, 0, {tReal, tCopy}) == 1, "also the copy");
    Check(Follow({tCopy, tReal}, 1, {tCopy}) == -1, "a game that went is not replaced by its copy");
    Check(Follow({}, 0, {tReal}) == -1 && Follow({tReal}, 3, {tReal}) == -1 && Follow({tReal}, -1, {tReal}) == -1, "no such row");
}

static void TestFits() {
    Wifi::Game tOwn;
    tOwn.sGame = "Median XL 2012";
    tOwn.sPatchSha = "a";
    tOwn.nProtocol = tOwn.nRules = 5;
    tOwn.tData[3] = 7;
    Wifi::Game tGame = tOwn;
    tGame.bExpansion = true;
    tGame.nPlayers = 1;
    tGame.nMaxPlayers = 8;
    Check(Fits(tGame, tOwn, true) == Verdict::Welcome, "the same game fits");
    Check(Fits(tGame, tOwn, false) == Verdict::NeedsExpansion, "without the expansion it can't be joined");
    Wifi::Game t = tGame;
    t.nPlayers = 8;
    Check(Fits(t, tOwn, true) == Verdict::Full, "eight players are full");
    t.tData[31] = 1;
    Check(Fits(t, tOwn, true) == Verdict::OtherData, "other data");
    t.sPatchSha = "b";
    Check(Fits(t, tOwn, true) == Verdict::OtherData, "another version of the same mod");
    t.sGame = "Diablo II";
    Check(Fits(t, tOwn, true) == Verdict::OtherGame, "another game");
    t.nRules = 4;
    Check(Fits(t, tOwn, true) == Verdict::OldHost, "older rules come before the game");
    t.nRules = 6;
    Check(Fits(t, tOwn, true) == Verdict::OldGuest, "newer rules");
    t.nProtocol = 4;
    Check(Fits(t, tOwn, true) == Verdict::OldHost, "the protocol comes first");
    for (const Verdict e : {Verdict::Full, Verdict::OtherData, Verdict::OtherGame, Verdict::OldHost, Verdict::OldGuest, Verdict::NeedsExpansion}) {
        for (const bool bMod : {false, true}) {
            Check(!RowReason(e, bMod).empty() && RowReason(e, bMod).size() <= 30, "a reason that fits on the row", RowReason(e, bMod));
        }
    }
    Check(RowReason(Verdict::Welcome, false).empty(), "no reason when it fits");
    Check(RowReason(Verdict::OtherData, true) == "Another version of the mod" && RowReason(Verdict::OtherData, false) == "Other game files", "a mod has versions, Diablo II has files");
}

static void TestCharacters() {
    Wifi::Game tGame;
    tGame.bExpansion = true;
    Character t;
    t.bExpansion = true;
    Check(WhyNot(t, tGame).empty(), "an expansion character fits");
    Check(KindOf(tGame) == "Expansion characters, not Hardcore", "the kind in words", KindOf(tGame));
    t.bHardcore = true;
    Check(!WhyNot(t, tGame).empty(), "no hardcore in a softcore game");
    tGame.bHardcore = true;
    Check(WhyNot(t, tGame).empty(), "both hardcore");
    t.sName = "Bram";
    Check(FinalDeath(t) == "Bram is Hardcore. If Bram dies in this game, that is final.", "joining says that death is final", FinalDeath(t));
    t.bDead = true;
    Check(!WhyNot(t, tGame).empty(), "a dead one can't play");
    t.bDead = t.bExpansion = false;
    t.bHardcore = false;
    Check(FinalDeath(t).empty(), "nothing to say of the others");
    t.bHardcore = true;
    Check(!WhyNot(t, tGame).empty(), "no classic in an expansion game");

    for (const bool bHardcore : {false, true}) {
        for (const bool bExpansion : {false, true}) {
            t.bHardcore = bHardcore;
            t.bExpansion = bExpansion;
            Check(WhyNot(t, tGame).size() <= 16, "a reason that fits on the row", WhyNot(t, tGame));
            Wifi::Game tOther;
            Check(WhyNot(t, tOther).size() <= 16, "also in a classic game", WhyNot(t, tOther));
        }
    }

    Check(MostDifficulty(0, true) == 0 && MostDifficulty(4, true) == 0 && MostDifficulty(5, true) == 1 && MostDifficulty(9, true) == 1 &&
              MostDifficulty(10, true) == 2 && MostDifficulty(15, true) == 2, "difficulties of the expansion: five acts each");
    Check(MostDifficulty(3, false) == 0 && MostDifficulty(4, false) == 1 && MostDifficulty(8, false) == 2, "of classic: four acts each");
}

static void TestStash() {
    Check(FirstStash(true, -1), "with a PIN the first time along");
    Check(!FirstStash(true, 0) && FirstStash(true, 1), "then the last choice");
    Check(!FirstStash(false, 1) && !FirstStash(false, -1), "without a PIN always at home first");
    Check(RememberStash(true, false, -1) == 0 && RememberStash(true, true, 0) == 1, "a choice with a PIN is remembered");
    Check(RememberStash(false, true, 0) == 0 && RememberStash(false, false, -1) == -1, "one without a PIN never");
}

static void TestShorten() {
    const auto Width = [](const std::string& s) { return int(s.size()) * 10; };
    Check(Shorten("Level 39", 80, Width) == "Level 39", "what fits stays");
    Check(Shorten("Level 39 Paladin", 120, Width) == "Level 39...", "cut, without a space before the dots", Shorten("Level 39 Paladin", 120, Width));
    Check(Shorten("ab\xc2\xb7" "cde", 60, Width) == "ab...", "never inside a letter", Shorten("ab\xc2\xb7" "cde", 60, Width));
    Check(Shorten("abcdef", 20, Width).empty() && Shorten("", 0, Width).empty(), "no room at all");
}

static std::string All(const Words& t) {
    std::string sAll = t.sTitle;
    for (const std::string& sText : t.aText) {
        sAll += "\n" + sText;
    }
    return sAll;
}

static bool Has(const Words& t, const std::string& sText) { return All(t).find(sText) != std::string::npos; }

static void TestWords() {
    Names n;
    n.sHost = "Maira";
    n.sCharacter = "Bram";
    n.sAddress = "192.0.2.24";
    n.sHostGame = n.sOwnGame = "Median XL 2012";
    const struct { Verdict eVerdict; const char* szText; } aJoin[] = {
        {Verdict::NoWifi, "You are not on a Wi-Fi. Connect both phones to the same one, or use one phone's hotspot."},
        {Verdict::Silent, "No game answers at 192.0.2.24. Is it hosting, and on this Wi-Fi?"},
        {Verdict::WrongPin, "That is not the PIN."},
        {Verdict::TooManyPins, "Too many wrong PINs. Ask the host for a new one."},
        {Verdict::WaitAMinute, "Try again in a minute."},
        {Verdict::EightDigits, "The PIN has 8 digits now."},
        {Verdict::HostSaidNo, "Maira did not let Bram in."},
        {Verdict::Full, "Maira's game is full."},
        {Verdict::Closed, "Maira's game takes no more players."},
        {Verdict::HostAway, "Maira's game is waiting for Maira. Try again in a moment."},
        {Verdict::OtherData, "Both have Median XL 2012, but not the same version of it."},
        {Verdict::NameTaken, "Somebody in this game is already called Bram."},
        {Verdict::StashUnreadable, "Your shared stash can't be read, so it stays at home. Join with Bram alone?"},
        {Verdict::BadSave, "Bram could not be checked, so Bram stays here, unchanged."},
        {Verdict::BadStash, "Your shared stash could not be checked. Join without it?"},
        {Verdict::CollectFirst, "Maira's phone keeps a newer save of Bram."},
        {Verdict::NoSpaceHere, "Your phone has no free space."},
        {Verdict::HostIsFull, "Maira's phone is full."},
        {Verdict::OldSave, "Start Bram once in Single Player, choose Save and Exit, then join."},
        {Verdict::Removed, "Bram can't come back this way. Choose Maira's game in the list to join it anew."},
        {Verdict::NotLocal, "192.0.2.24 is not an address on a Wi-Fi. Enter the address from the host's game menu, under Wi-Fi game."},
        {Verdict::OtherGame, "Both phones must play the same game or the same mod."},
        {Verdict::OldGuest, "The two phones have versions that cannot play together."},
        {Verdict::OldHost, "The two phones have versions that cannot play together."},
    };
    n.sHostGame = "Diablo II";
    Check(Has(JoinWords(Verdict::OtherGame, n), aJoin[21].szText), "another game");
    n.sHostGame = n.sOwnGame;
    for (const auto& t : aJoin) {
        if (t.eVerdict != Verdict::OtherGame) {
            Check(Has(JoinWords(t.eVerdict, n), t.szText), t.szText, All(JoinWords(t.eVerdict, n)));
        }
    }
    n.sHostGame = n.sOwnGame = "Diablo II";
    Check(JoinWords(Verdict::OtherData, n).aText == std::vector<std::string>{"The Diablo II files on the two phones differ. Both need the original files of 1.14d."},
          "Diablo II has files, no versions to choose from", All(JoinWords(Verdict::OtherData, n)));
    n.sHostGame = n.sOwnGame = "Median XL 2012";
    Check(Has(HostWords(Verdict::OldSave, n), "Start Bram once in Single Player, choose Save and Exit, then host."), "an old save, as host");
    n.sWhy = "The reason.";
    Check(Has(JoinWords(Verdict::StashUnreadable, n), "so it stays at home. The reason. Join with Bram alone?"), "why the stash stays, as guest");
    Check(Has(HostWords(Verdict::StashUnreadable, n), "so it stays at home. The reason. Host with Bram alone?"), "and as host");
    for (int i = int(Verdict::WrongPin); i <= int(Verdict::Failed); i++) {
        const Words t = JoinWords(Verdict(i), n), tHost = HostWords(Verdict(i), n);
        Check(!t.sTitle.empty() && !t.aText.empty(), "words for every answer to Join", std::to_string(i));
        Check(!tHost.sTitle.empty() && !tHost.aText.empty(), "words for every answer to Open", std::to_string(i));
    }
    Check(Has(JoinWords(Verdict::Failed, n), "The reason."), "the reason is said");
    Check(Has(HostWords(Verdict::Failed, n), "The game could not be opened on this Wi-Fi.") && Has(HostWords(Verdict::Failed, n), "The reason."),
          "and to the host");

    const char* const szTooMuch = "Bram carries too much to join. Sell or drop something, or put it into the shared stash if you have one.";
    for (const char* const szWhy : {szTooMuch, "A dead character can't play."}) {
        n.sWhy = szWhy;
        for (const Words& t : {JoinWords(Verdict::BadSave, n), HostWords(Verdict::BadSave, n)}) {
            Check(t.aText == std::vector<std::string>{szWhy}, "a sentence of its own stands alone", All(t));
        }
    }
    n.sWhy = "its file has another name";
    for (const Words& t : {JoinWords(Verdict::BadSave, n), HostWords(Verdict::BadSave, n)}) {
        Check(Has(t, "Bram could not be checked, so Bram stays here, unchanged.") && Has(t, n.sWhy), "a rule's name doesn't", All(t));
    }

    Collected c;
    c.tNote.sHost = "Maira";
    c.tNote.sCharacter = "Bram";
    c.eWhat = Collected::AskStash;
    c.bStash = true;
    const char* const szTwice = "what your other characters put in since then is only in a copy in Files and Characters, and what they took out exists twice.";
    Check(Has(CollectWords(c), "Maira's phone has a newer save of Bram and a newer shared stash. But you have used the shared stash on this phone since then.\n"
                               "Take both: what your other") && Has(CollectWords(c), szTwice), "the stash question, word for word");
    Check(!Has(CollectWords(c), "Drop"), "Drop it is not spoken of when it isn't offered");
    c.bMayDrop = true;
    Check(Has(CollectWords(c), "can then exist twice"), "dropping has its warning");
    c.eWhat = Collected::AskCharacter;
    c.bMayDrop = c.bStash = false;
    Check(Has(CollectWords(c), "Bram was changed here since then.") && !Has(CollectWords(c), "stash"), "the character alone");
    c.bStash = true;
    Check(Has(CollectWords(c), "shared stash") && Has(CollectWords(c), szTwice), "with the stash");
    c.eWhat = Collected::OtherVersion;
    Check(Has(CollectWords(c), "Maira's phone keeps a newer save of Bram. Update D2Pocket on both phones to get it."), "the other version");
    c.eWhat = Collected::Failed;
    c.sWhy = "The reason.";
    Check(Has(CollectWords(c), "The reason."), "why it failed");
    c.eWhat = Collected::Delivered;
    c.bStash = false;
    Check(!IsSettled(c), "fetched, but the other phone has not confirmed it");
    Check(Has(CollectWords(c), "The newer save of Bram from Maira's phone is on this phone now.") && Has(CollectWords(c), "The reason."), "it says what came and that this isn't all");
    Check(Has(CollectWords(c), "There may be an even newer save on Maira's phone. Join Maira's game again before you play Bram, or items can exist twice."),
          "and what must not be done meanwhile", All(CollectWords(c)));
    Check(!Has(CollectWords(c), "could not be fetched") && !Has(CollectWords(c), "stash"), "no failure, and no stash that isn't in it");
    c.tNote.bStash = true;
    Check(Has(CollectWords(c), "There may be an even newer save on Maira's phone. Join Maira's game again before you play Bram or use the shared stash, or items "
                               "can exist twice."), "the stash belongs to all", All(CollectWords(c)));
    c.eWhat = Collected::Dropped;
    Check(!IsSettled(c) && Has(CollectWords(c), "The newer save of Bram is not dropped on Maira's phone yet.") && Has(CollectWords(c), "The reason.") &&
              !Has(CollectWords(c), "on this phone now"), "dropped, but not confirmed", All(CollectWords(c)));
    c.sWhy.clear();
    Check(IsSettled(c), "dropped and confirmed");

    Collected d;  // a character that has died
    d.tNote.sHost = "Maira";
    d.tNote.sCharacter = "Bram";
    d.tNote.bStash = d.bStash = d.bDied = true;
    d.eWhat = Collected::AskStash;
    Check(CollectWords(d).sTitle == "Bram has died" &&
              Has(CollectWords(d), "Bram has died. Maira's phone has a newer shared stash. But you have used the shared stash on this phone since then.\n"
                                   "Take the stash: what your other") && Has(CollectWords(d), szTwice),
          "a dead one's stash question, word for word", All(CollectWords(d)));
    Check(!Has(CollectWords(d), "enter") && Has(CollectWords(d), "If you choose Not now, you are asked again the next time you choose Maira's game."),
          "a dead one enters no game anyway", All(CollectWords(d)));
    Check(!Has(CollectWords(d), "Drop"), "nor is Drop it spoken of here");
    d.bMayDrop = true;
    Check(Has(CollectWords(d), "If you choose Drop it, what was traded"), "unless it is offered", All(CollectWords(d)));
    d.sWhy = "The reason.";
    for (const bool bStash : {false, true}) {
        for (const auto e : {Collected::Delivered, Collected::Dropped}) {
            d.eWhat = e;
            d.bStash = d.tNote.bStash = bStash;
            const Words t = CollectWords(d);
            Check(Has(t, "Bram has died.") && Has(t, "The reason.") && !Has(t, "oin") && !Has(t, "play Bram") && !Has(t, "save of Bram"), "a dead one can't join", All(t));
            Check(Has(t, "There may be an even newer shared stash on Maira's phone. Choose Maira's game again before you use the shared stash, or items can "
                         "exist twice.") == bStash, "only the stash can still matter", All(t));
            Check(Has(t, "The living Bram on Maira's phone is not taken.") == (e == Collected::Dropped && !bStash), "the living one", All(t));
            Check(Has(t, "The newer shared stash is not dropped on Maira's phone yet.") == (e == Collected::Dropped && bStash), "the dropped stash", All(t));
        }
    }
    d.sWhy.clear();
    d.bStash = d.tNote.bStash = false;
    d.eWhat = Collected::Delivered;
    Check(DiedWords(d).aText == std::vector<std::string>{"Bram has died."}, "fetched, and dead", All(DiedWords(d)));
    d.eWhat = Collected::Dropped;
    Check(DiedWords(d).aText == std::vector<std::string>{"Bram has died. The living Bram on Maira's phone is not taken."}, "dead here", All(DiedWords(d)));
    d.bStash = true;
    Check(DiedWords(d).aText == std::vector<std::string>{"Bram has died. The newer shared stash was dropped."}, "the player dropped a stash, not a living one", All(DiedWords(d)));

    c.eWhat = Collected::Delivered;
    Check(IsSettled(c), "fetched and confirmed");
    c.eWhat = Collected::Nothing;
    Check(IsSettled(c), "nothing there");

    Wifi::NoteInfo tGone;
    tGone.sHost = "Maira";
    tGone.sCharacter = "Bram";
    tGone.bRemind = true;
    Wifi::Game tThere;
    tThere.sHost = "Maira";
    c.eWhat = Collected::Unknown;
    Check(AsksForNoteToGo(c, tGone, tThere), "the host's phone doesn't know of the save");
    tThere.sHost = "Oskar";
    Check(!AsksForNoteToGo(c, tGone, tThere), "another host never had it");
    tThere.sHost = "Maira";
    for (const auto e : {Collected::Nothing, Collected::Delivered, Collected::NotNow, Collected::Dropped, Collected::OtherVersion, Collected::Failed}) {
        c.eWhat = e;
        Check(!AsksForNoteToGo(c, tGone, tThere), "any other answer has its own way");
    }
    c.eWhat = Collected::Unknown;
    tGone.bRemind = false;
    Check(!AsksForNoteToGo(c, tGone, tThere), "nor once it reminds of nothing");
    Check(Has(UnknownThereWords(tGone), "Maira's phone has no newer save of Bram for this phone. It may have been deleted there, D2Pocket may have been installed anew, "
                                        "or you played with another phone.\nIs the Bram on this phone the only one now?") && !Has(UnknownThereWords(tGone), "stash"),
          "what the host's phone may have done, and the question", All(UnknownThereWords(tGone)));
    tGone.bStash = true;
    Check(Has(UnknownThereWords(tGone), "Are the Bram and the shared stash on this phone the only ones now?") && Has(UnknownThereWords(tGone), "items can exist twice"),
          "with the stash", All(UnknownThereWords(tGone)));
    for (const auto e : {Collected::AskStash, Collected::AskCharacter, Collected::NotNow, Collected::Unknown, Collected::OtherVersion, Collected::Failed}) {
        c.eWhat = e;
        Check(!IsSettled(c), "anything else leaves the note open");
    }

    using Wifi::NotesState;
    std::vector<Wifi::NoteInfo> aNotes(1);
    Wifi::NoteInfo tFound;
    aNotes[0].nId = 9;
    aNotes[0].sHost = "Maira";
    aNotes[0].sCharacter = "Bram";
    Check(AloneWords(NotesState::Read, aNotes, "Bram", &tFound).aText.empty(), "no warning after Don't remind me");
    aNotes[0].bRemind = true;
    Check(Has(AloneWords(NotesState::Read, aNotes, "Bram", &tFound), "Maira's phone may keep a newer save of Bram. Join Maira's game again to get it.") && tFound.nId == 9,
          "the warning before playing alone");
    Check(AloneWords(NotesState::Read, aNotes, "Ylva", &tFound).aText.empty(), "another character is not concerned");
    Check(AloneWords(NotesState::Read, aNotes, "", &tFound).aText.empty(), "nor is a new one");
    Check(Has(AloneWords(NotesState::Unreadable, {}, "", &tFound), "If a friend's phone keeps a newer shared stash, playing now"), "a new one is asked for the stash only");
    aNotes[0].bStash = true;
    Check(Has(AloneWords(NotesState::Read, aNotes, "Ylva", &tFound), "Maira's phone may keep a newer shared stash."), "unless the stash is");
    Check(Has(AloneWords(NotesState::Unreadable, {}, "Bram", &tFound), "D2Pocket can't read its note about your last Wi-Fi game. If a friend's phone keeps a "
              "newer save of Bram, playing now can double or lose items."), "a note that can't be read");

    aNotes[0].bStash = true;
    aNotes.push_back({12, "Oskar", "Bram", false, true});
    std::set<uint64_t> aAll;
    for (const auto& t : aNotes) {
        aAll.insert(t.nId);
    }
    Check(OpenNotes(aNotes, aAll).empty(), "notes that are settled ask nothing more");
    Check(OpenNotes(aNotes, {}).size() == aNotes.size(), "a note never asked about still brings the question");
    aAll.erase(12);
    Check(OpenNotes(aNotes, aAll).size() == 1 && OpenNotes(aNotes, aAll)[0].sHost == "Oskar", "so does one that failed or that the host didn't know");
    Check(AloneWords(NotesState::Read, WithoutStash(aNotes), "Ylva", &tFound).aText.empty(), "a stash that stays at home concerns nobody");
    Check(!AloneWords(NotesState::Read, WithoutStash(aNotes), "Bram", &tFound).aText.empty(), "the character still does");
    Check(Has(FetchedWords(n, true), "The newest save of Bram is on this phone now."), "after fetching");
    Check(!Has(FetchedWords(n, false), "newest"), "dropped is not fetched", All(FetchedWords(n, false)));

    PadTurn tTurn;
    Check(!tTurn.ComesBack(false, false), "the mouse and a finger may be anywhere");
    Check(tTurn.ComesBack(true, false), "after them the pad finds its way from nothing to a button");
    Check(!tTurn.ComesBack(true, false), "once: its stick may leave the buttons");
    Check(!tTurn.ComesBack(false, true) && !tTurn.ComesBack(true, true), "what was tapped last stays");
    Check(!tTurn.ComesBack(true, false) && !tTurn.ComesBack(false, false) && tTurn.ComesBack(true, false), "each time anew");

    Check(AddressText(0xC0000218, Wifi::kPort) == "192.0.2.24", "the usual port isn't shown");
    Check(AddressText(0xC0000218, 41141) == "192.0.2.24:41141", "another one is");
}

int main() {
    TestPad();
    TestLists();
    TestSameGame();
    TestFits();
    TestCharacters();
    TestStash();
    TestShorten();
    TestWords();
    printf("%s, %d failed\n", gnFailed ? "FAILED" : "ok", gnFailed);
    return gnFailed != 0;
}
