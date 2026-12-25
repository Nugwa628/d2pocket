// Wi-Fi play: one good example of every message and bundle, for WifiWireTest.cpp, WifiBundleTest.cpp and WifiWireFuzz.cpp.
#pragma once

#include "Source/StormMac/Win32Posix/WifiWire.h"

namespace WifiSamples {

using namespace Win32Posix::Wifi;

template <class A> void Fill(A& a, uint8_t nFirst) {
    for (auto& n : a) {
        n = nFirst++;
    }
}

inline Wire::Hello AHello() {
    Wire::Hello t;
    t.nProtocol = 0x01020304;
    t.nRules = 0x05060708;
    t.sPatchSha = std::string(60, 'a') + "0189";
    t.sAppVersion = "0.3.0";
    Fill(t.tData, 0x40);
    t.sName = "Bram";
    t.nClass = 6;
    t.nLevel = 99;
    t.nMade = 0x090A0B0C;
    t.nStatus = 0x0D0E0F10;
    t.bStash = true;
    return t;
}

inline Wire::Answer AnAnswer() {
    Wire::Answer t;
    t.eVerdict = Verdict::NameTaken;
    t.tGame.nSession = 0x1112131415161718;
    t.tGame.nPort = 41141;
    t.tGame.sHost = "Maira";
    t.tGame.sGame = "Zu zw\xC3\xB6lft";
    t.tGame.sPatchSha = std::string(64, 'f');
    t.tGame.sAppVersion = "0.3.0";
    t.tGame.nProtocol = 0x191A1B1C;
    t.tGame.nRules = 0x1D1E1F20;
    Fill(t.tGame.tData, 0x60);
    t.tGame.nDifficulty = 2;
    t.tGame.nPlayers = 3;
    t.tGame.nMaxPlayers = 8;
    t.tGame.nPinDigits = 4;
    t.tGame.bExpansion = true;
    return t;
}

inline Wire::SeatGiven ASeat() {
    Wire::SeatGiven t;
    t.nHosting = 0x2122232425262728;
    t.nSeat = 0x292A2B2C;
    Fill(t.tEntry.aId, 0x80);
    Fill(t.tEntry.aKey, 0x90);
    Fill(t.tCollect.aId, 0xB0);
    Fill(t.tCollect.aKey, 0xC0);
    return t;
}

inline Wire::CollectAsk ACollectAsk() {
    Wire::CollectAsk t;
    t.nWritten = 0x31323334;
    Fill(t.tCharacter, 0x01);
    Fill(t.tStash, 0x81);
    return t;
}

inline Wire::CollectAnswer ACollectAnswer() {
    Wire::CollectAnswer t;
    t.eHas = Wire::CollectAnswer::Bundle;
    t.nHostingNow = 0x4142434445464748;
    t.nPacked = 0x00012345;
    return t;
}

inline Wire::CollectDone ACollectDone() {
    Wire::CollectDone t;
    t.eWhat = Wire::CollectDone::Taken;
    t.nUpTo = 0x51525354;
    return t;
}

inline Bundle ABundle(StashKind eStash, size_t nCharacter, size_t nStash) {
    Bundle t;
    t.nHosting = 0x0102030405060708;
    t.nSeat = 0x11121314;
    t.nNumber = 0x21222324;
    t.nFrame = 0x31323334;
    t.aCharacter.resize(nCharacter);
    Fill(t.aCharacter, 0x55);
    t.eStash = eStash;
    t.aStash.resize(nStash);
    Fill(t.aStash, 0xAA);
    if (eStash == StashKind::Same) {
        Fill(t.tStash, 0x71);
    }
    Fill(t.tBaseCharacter, 0x91);
    Fill(t.tBaseStash, 0xB1);
    return t;
}

}  // namespace WifiSamples
