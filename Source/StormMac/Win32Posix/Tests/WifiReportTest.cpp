// The text of Copy report, as a whole, and that no name, address, PIN or Wi-Fi name can get into it.
#include <stdio.h>

#include <string>

#include "Source/D2Client/UI/WifiBoxes.h"

using D2Client::UI::WifiBoxes::BadSaveText;
using D2Client::UI::WifiBoxes::CantLoadText;
using D2Client::UI::WifiBoxes::PhoneFacts;
using D2Client::UI::WifiBoxes::OpenedText;
using D2Client::UI::WifiBoxes::RemoveText;
using D2Client::UI::WifiBoxes::ReportText;
using Win32Posix::Wifi::Facts;

static int s_nFailed;

static void Same(const char* szWhat, const std::string& sGot, const std::string& sWant) {
    if (sGot != sWant) {
        s_nFailed++;
        printf("FAIL %s\n--- got\n%s--- want\n%s", szWhat, sGot.c_str(), sWant.c_str());
    }
}

int main() {
    const PhoneFacts tPhone = {"Acme One", "Android 14", "Diablo II"};

    Facts tHost;
    tHost.bHost = true;
    tHost.bHotspot = true;
    tHost.sAppVersion = "0.4.0";
    tHost.aAppVersions = {"0.4.0", "0.4.0-test2"};
    tHost.nPlayers = 3;
    tHost.nMinutes = 47;
    tHost.nDelayMs = 12;
    tHost.nWorstMs = 180;
    tHost.nLost = 3;
    tHost.nCameBack = 2;
    tHost.nNotBack = 1;
    tHost.nLongestStep = 7351;
    tHost.nSaved = 21;
    tHost.nFailed = 1;
    Same("host", ReportText(tHost, tPhone),
         "D2Pocket Wi-Fi report\n"
         "App: 0.4.0\n"
         "Phone: Acme One, Android 14\n"
         "Other phones' app: 0.4.0, 0.4.0-test2\n"
         "Game: Diablo II\n"
         "Role: host\n"
         "Network: hotspot\n"
         "Players: 3\n"
         "Played: 47 minutes\n"
         "Delay: 12 ms in the middle, 180 ms at worst\n"
         "Lost connections: 3 (2 came back, 1 did not)\n"
         "Longest server step: 7.4 ms\n"
         "Saves: 21 confirmed, 1 failed\n");

    Facts tGuest;
    tGuest.bByAddress = true;
    tGuest.sAppVersion = "0.4.0";
    tGuest.nPlayers = 2;
    tGuest.nMinutes = 1;
    Same("guest", ReportText(tGuest, tPhone),
         "D2Pocket Wi-Fi report\n"
         "App: 0.4.0\n"
         "Phone: Acme One, Android 14\n"
         "Other phones' app: none\n"
         "Game: Diablo II\n"
         "Role: guest\n"
         "Found by: address\n"
         "Network: Wi-Fi\n"
         "Players: 2\n"
         "Played: 1 minute\n"
         "Delay: 0 ms in the middle, 0 ms at worst\n"
         "Lost connections: 0 (0 came back, 0 did not)\n"
         "Saves: 0 confirmed, 0 failed\n");

    Same("can't load", CantLoadText("Bram", "Maira"), "Bram's phone could not load Maira. Maira is unchanged.");
    Same("a save that is not right", BadSaveText("Bram", "Maira"), "Bram's phone sent a save of Maira that is not right. It was not used, and the Maira on this phone is unchanged.");
    Same("the PIN when the game opens", OpenedText("4072"), "PIN: 4072. You find it again in the game menu, under Wi-Fi game.");
    Same("a long PIN", OpenedText("40729135"), "PIN: 4072 9135. You find it again in the game menu, under Wi-Fi game.");
    Same("no PIN", OpenedText(""), "Your game is open. Your phone asks you when somebody wants to join.");
    Same("removed with a PIN", RemoveText("Bram", true), "Bram leaves the game and needs the new PIN to come back.");
    Same("removed without a PIN", RemoveText("Bram", false), "Bram leaves the game. If Bram asks to join again, you decide.");

    // The versions come from the other phones, so they are the way in for anything else.
    for (const char* sz : {"Maira", "192.0.2.24", "198.51.100.7:41140", "2001:db8::1", "4072", "407", "1234.5.6", "0.4567", "MyHomeWifi", "0.4.0 Bram", "0.4.0-Bram", "0.4.0\nBram", "0.4.0-test4072", "", "0.4."}) {
        Facts tBad = tHost;
        tBad.sAppVersion = sz;
        tBad.aAppVersions = {sz};
        const std::string sText = ReportText(tBad, tPhone);
        Facts tClean = tHost;
        tClean.sAppVersion = "x";
        tClean.aAppVersions = {"x"};
        Same(sz, sText, ReportText(tClean, tPhone));
        if (sText.find("App: unknown\n") == std::string::npos || sText.find("app: unknown\n") == std::string::npos) {
            s_nFailed++;
            printf("FAIL '%s' was let through\n", sz);
        }
    }
    printf("%s\n", s_nFailed ? "wifi report: FAILED" : "wifi report: ok");
    return s_nFailed != 0;
}
