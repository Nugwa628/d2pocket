// Wi-Fi play: every message (WifiWire.h), every limit, the encryption library as it is built, and its licence text.
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iterator>
#include <string>

#include <mbedtls/ssl.h>
#include <psa/crypto.h>

#include "Source/StormMac/Win32Posix/Tests/WifiSamples.h"
#include "Source/StormMac/Win32Posix/WifiDevice.h"
#include "Source/StormMac/Win32Posix/WifiFind.h"
#include "Source/StormMac/Win32Posix/WifiLimits.h"
#include "Source/StormMac/Win32Posix/WifiPin.h"
#include "Source/StormMac/Win32Posix/WifiPlay.h"
#include "Source/StormMac/Win32Posix/WifiSaves.h"
#include "Source/StormMac/Win32Posix/WifiStream.h"
#include "Source/StormMac/Win32Posix/WifiTls.h"
#include "Source/StormMac/Win32Posix/WifiWire.h"

#if !defined(WIFI_NO_CERT) || defined(MBEDTLS_X509_CRT_PARSE_C) || defined(MBEDTLS_X509_USE_C) || defined(MBEDTLS_PK_C)
#error "certificates are in the build"
#endif
#if defined(MBEDTLS_KEY_EXCHANGE_ECDHE_ECDSA_ENABLED) || defined(MBEDTLS_SSL_TLS1_3_KEY_EXCHANGE_MODE_EPHEMERAL_ENABLED)
#error "a way in that only certificates need is on"
#endif
#if defined(MBEDTLS_SSL_TLS1_3_KEY_EXCHANGE_MODE_PSK_ENABLED)
#error "a secret without fresh keys is allowed"
#endif
#if defined(MBEDTLS_SSL_SESSION_TICKETS) || defined(MBEDTLS_SSL_CACHE_C) || defined(MBEDTLS_SSL_RENEGOTIATION) || defined(MBEDTLS_SSL_EARLY_DATA)
#error "a session could be resumed"
#endif
#if defined(MBEDTLS_AES_ROM_TABLES)
#error "CVE-2026-115492"
#endif
#if !defined(MBEDTLS_SSL_ALL_ALERT_MESSAGES) || !defined(MBEDTLS_THREADING_C) || !defined(MBEDTLS_PSA_KEY_STORE_DYNAMIC)
#error "a setting the encryption proof asks for is missing"
#endif
#if !defined(MBEDTLS_KEY_EXCHANGE_ECJPAKE_ENABLED) || !defined(MBEDTLS_SSL_TLS1_3_KEY_EXCHANGE_MODE_PSK_EPHEMERAL_ENABLED)
#error "one of the two ways in is missing"
#endif

using namespace Win32Posix::Wifi;

namespace {

int g_nFailures;

void Check(bool bOk, int nLine, const char* szWhat) {
    if (!bOk) {
        printf("FAIL %s:%d: %s\n", __FILE__, nLine, szWhat);
        g_nFailures++;
    }
}
#define CHECK(bCondition) Check((bCondition), __LINE__, #bCondition)

void TestLicence() {
    std::ifstream tFile(D2_TEST_MBEDTLS_DIR "/LICENSE", std::ios::binary);
    const std::string sFile{std::istreambuf_iterator<char>(tFile), std::istreambuf_iterator<char>()};
    CHECK(sFile.size() > 20000);
    CHECK(sFile == LicenceText());
    CHECK(strstr(LicenceText(), "Apache License") != nullptr);
    CHECK(strcmp(LicenceCredit(), "Mbed TLS, Copyright The Mbed TLS Contributors, used under Apache-2.0") == 0);
}

void TestLibrary() {
    CHECK(psa_crypto_init() == PSA_SUCCESS);
    const uint8_t aText[] = {'a', 'b', 'c'};
    const Print tWant = {0xBA, 0x78, 0x16, 0xBF, 0x8F, 0x01, 0xCF, 0xEA, 0x41, 0x41, 0x40, 0xDE, 0x5D, 0xAE, 0x22, 0x23,
                         0xB0, 0x03, 0x61, 0xA3, 0x96, 0x17, 0x7A, 0x9C, 0xB4, 0x10, 0xFF, 0x61, 0xF2, 0x00, 0x15, 0xAD};
    Print tHave{};
    size_t nHave = 0;
    CHECK(psa_hash_compute(PSA_ALG_SHA_256, aText, sizeof aText, tHave.data(), tHave.size(), &nHave) == PSA_SUCCESS);
    CHECK(nHave == tHave.size() && tHave == tWant);
    const int* pSuites = mbedtls_ssl_list_ciphersuites();
    CHECK(pSuites[0] == MBEDTLS_TLS1_3_AES_128_CCM_SHA256);
    CHECK(pSuites[1] == MBEDTLS_TLS_ECJPAKE_WITH_AES_128_CCM_8);
    CHECK(pSuites[2] == 0);
}

// Written out once more, so that a slip in WifiLimits.h doesn't pass.
void TestLimits() {
    CHECK(kProtocol == 1);
    CHECK(kRules == 1);
    CHECK(kCollect == 1);

    CHECK(kPort == 41140);
    CHECK(kMostPlayers == 8);
    CHECK(kMostWaiting == 8);
    CHECK(kMostWaitingPerAddress == 2);
    CHECK(kNewConnectionsAtOnce == 10);
    CHECK(kNewConnectionsPerSecond == 10);
    CHECK(kHandshakesAtOnce == 2);
    CHECK(kHandshakeTime == milliseconds(10000));
    CHECK(kMostHandshakeBytes == 4096);
    CHECK(kMostBeforeAdmission == 1024);
    CHECK(kReadAfterFailure == milliseconds(300));

    CHECK(kPinDigits == 4);
    CHECK(kPinTries == 20);
    CHECK(kLongPinDigits == 8);
    CHECK(kLongPinTries == 2000);
    CHECK(kPinTriesPerAddress == 5);
    CHECK(kPinWait == milliseconds(60000));

    CHECK(kMostAsks == 3);
    CHECK(kAskTime == milliseconds(60000));
    CHECK(kRefusedWait == milliseconds(60000));

    CHECK(kMostQueued == 1048576);
    CHECK(kQueueFullTime == milliseconds(10000));
    CHECK(kBundlePiece == 8192);
    CHECK(kMostGameMessage == 516);
    CHECK(kMostGamePacket == 4095);
    CHECK(kMostCollect == 1024);
    CHECK(kAliveEvery == milliseconds(2000));
    CHECK(kWeakAfter == milliseconds(10000));
    CHECK(kLostAfter == milliseconds(20000));

    CHECK(kSearchEvery == milliseconds(1000));
    CHECK(kSearchFastFor == milliseconds(10000));
    CHECK(kSearchSlowEvery == milliseconds(3000));
    CHECK(kNothingFoundAfter == milliseconds(10000));
    CHECK(kGameGoneAfter == milliseconds(8000));
    CHECK(kAddressSilentAfter == milliseconds(5000));
    CHECK(kAsksPerAddress == 5);
    CHECK(kAnswerValidFor == milliseconds(10000));
    CHECK(kLookForWifiEvery == milliseconds(2000));
    CHECK(kSearchBytes == 512);
    CHECK(kSearchAnswersPerSecond == 20);
    CHECK(kMostGames == 32);
    CHECK(kMostGamesPerAddress == 2);
    CHECK(kMostCharacterName == 15);
    CHECK(kMostGameName == 31);
    CHECK(kMostAppVersion == 31);

    CHECK(kHostAwayTime == milliseconds(120000));
    CHECK(kPauseWaitsForJoin == milliseconds(5000));
    CHECK(kEndWaitsForSaves == milliseconds(15000));

    CHECK(kMostCharacter == 65536);
    CHECK(kMostStash == 1048576);
    CHECK(kSaveEvery == milliseconds(60000));
    CHECK(kSavesBecomeOne == milliseconds(2000));
    CHECK(kDiskFullRetry == milliseconds(10000));
    CHECK(kKeptFor == hours(720));
    CHECK(kKeptAtMost == hours(2160));
    CHECK(kMuchGonePercent == 50);
    CHECK(kCopiesKept == 3);

    const Tls::Limits tLimits;
    CHECK(tLimits.tHandshake == milliseconds(10000));
    CHECK(tLimits.nRecord == 1024);
    CHECK(tLimits.nHandshakeBytes == 4096);
}

// ---- messages ----

using namespace Wire;
using namespace WifiSamples;

Bytes Content(const Bytes& aFrame) { return Bytes(aFrame.begin() + kFrameHead, aFrame.end()); }

// There and back with the same bytes; one more and every shorter one is refused, and nothing is changed by a refusal.
template <class T> Bytes TestOne(int nLine, Kind eKind, const T& t) {
    Bytes aFrame{0x77};
    Check(Write(t, &aFrame) && aFrame[0] == 0x77 && aFrame[1] == (uint8_t)eKind, nLine, "write");
    aFrame.erase(aFrame.begin());
    Bytes a = Content(aFrame), aAgain;
    Check(aFrame.size() >= kFrameHead && (aFrame[1] | aFrame[2] << 8 | aFrame[3] << 16 | aFrame[4] << 24) == (int)a.size(), nLine, "size");
    T tBack;
    Check(Read(a.data(), a.size(), &tBack) && Write(tBack, &aAgain) && aAgain == aFrame, nLine, "back");
    for (size_t n = 0; n < a.size(); n++) {
        const Bytes aCut(a.begin(), a.begin() + n);
        Check(!Read(aCut.data(), n, &tBack), nLine, "cut");
    }
    a.push_back(0);
    Check(!Read(a.data(), a.size(), &tBack), nLine, "one byte more");
    a.pop_back();
    aAgain.clear();
    Check(Write(tBack, &aAgain) && aAgain == aFrame, nLine, "changed by a refusal");
    return a;
}

// One byte of good content set to another value.
template <class T> bool Reads(Bytes a, size_t nAt, uint8_t n) {
    a[nAt] = n;
    T t;
    return Read(a.data(), a.size(), &t);
}
template <class T> bool Writes(const T& t) {
    Bytes a{0x77};
    const bool bOk = Write(t, &a);
    CHECK(bOk || a == Bytes{0x77});
    return bOk;
}
template <class T, class F> bool With(T t, F fnChange) {
    fnChange(t);
    return Writes(t);
}

void TestMessages() {
#define ONE(kind, t) TestOne(__LINE__, Kind::kind, t)
    const Hello tHello = AHello();
    Bytes a = ONE(Hello, tHello);
    Hello tHelloBack;
    CHECK(Read(a.data(), a.size(), &tHelloBack));
    CHECK(tHelloBack.nProtocol == tHello.nProtocol && tHelloBack.nRules == tHello.nRules && tHelloBack.sPatchSha == tHello.sPatchSha &&
          tHelloBack.sAppVersion == tHello.sAppVersion && tHelloBack.tData == tHello.tData && tHelloBack.sName == tHello.sName &&
          tHelloBack.nClass == 6 && tHelloBack.nLevel == 99 && tHelloBack.nMade == tHello.nMade && tHelloBack.nStatus == tHello.nStatus && tHelloBack.bStash);
    const size_t nName = 8 + 65 + 6 + 32, nClass = nName + 5;
    CHECK(Reads<Hello>(a, nClass, 0) && !Reads<Hello>(a, nClass, 7));
    CHECK(Reads<Hello>(a, nClass + 1, 1) && Reads<Hello>(a, nClass + 1, 255) && !Reads<Hello>(a, nClass + 1, 0));
    CHECK(Reads<Hello>(a, a.size() - 1, 0) && !Reads<Hello>(a, a.size() - 1, 2));
    CHECK(!Reads<Hello>(a, 9, 'g') && !Reads<Hello>(a, 9, 'A') && !Reads<Hello>(a, 8, 63) && !Reads<Hello>(a, nName, 0));
    CHECK(!With(tHello, [](Hello& t) { t.nClass = 7; }) && !With(tHello, [](Hello& t) { t.nLevel = 0; }));
    CHECK(With(tHello, [](Hello& t) { t.sName = std::string(15, 'x'); }) && !With(tHello, [](Hello& t) { t.sName = std::string(16, 'x'); }));
    CHECK(With(tHello, [](Hello& t) { t.sName = "x"; }) && !With(tHello, [](Hello& t) { t.sName.clear(); }));
    CHECK(With(tHello, [](Hello& t) { t.sPatchSha.clear(); }) && !With(tHello, [](Hello& t) { t.sPatchSha.pop_back(); }) && !With(tHello, [](Hello& t) { t.sPatchSha += 'a'; }));
    CHECK(With(tHello, [](Hello& t) { t.sAppVersion = std::string(31, '1'); }) && !With(tHello, [](Hello& t) { t.sAppVersion = std::string(32, '1'); }));
    CHECK(!With(tHello, [](Hello& t) { t.sName = std::string(300, 'x'); }));
    const auto Named = [&](size_t n) {
        Bytes aNamed(a.begin(), a.begin() + nName);
        aNamed.push_back((uint8_t)n);
        aNamed.insert(aNamed.end(), n, 'x');
        aNamed.insert(aNamed.end(), a.begin() + nClass, a.end());
        Hello t;
        return Read(aNamed.data(), aNamed.size(), &t);
    };
    CHECK(!Named(0) && Named(1) && Named(15) && !Named(16) && !Named(255));

    const Answer tAnswer = AnAnswer();
    a = ONE(Answer, tAnswer);
    Answer tAnswerBack;
    CHECK(Read(a.data(), a.size(), &tAnswerBack));
    const Game &tGame = tAnswer.tGame, &tGameBack = tAnswerBack.tGame;
    CHECK(tAnswerBack.eVerdict == tAnswer.eVerdict && tGameBack.nSession == tGame.nSession && tGameBack.nPort == tGame.nPort && tGameBack.sHost == tGame.sHost &&
          tGameBack.sGame == tGame.sGame && tGameBack.sPatchSha == tGame.sPatchSha && tGameBack.sAppVersion == tGame.sAppVersion &&
          tGameBack.nProtocol == tGame.nProtocol && tGameBack.nRules == tGame.nRules && tGameBack.tData == tGame.tData && tGameBack.nDifficulty == 2 &&
          tGameBack.nPlayers == 3 && tGameBack.nMaxPlayers == 8 && tGameBack.nPinDigits == 4 && tGameBack.bExpansion && !tGameBack.bHardcore && tGameBack.nAddress == 0);
    CHECK(Reads<Answer>(a, 0, (uint8_t)Verdict::Failed) && !Reads<Answer>(a, 0, (uint8_t)Verdict::Failed + 1));
    const size_t nTail = a.size() - 6;
    CHECK(!Reads<Answer>(a, nTail, 3));
    const size_t nSha = 1 + 8 + 2 + 6 + 1 + tGame.sGame.size() + 1;
    CHECK(Reads<Answer>(a, nSha, '0') && !Reads<Answer>(a, nSha, 'g'));
    CHECK(Reads<Answer>(a, nTail + 1, 8) && !Reads<Answer>(a, nTail + 1, 9));
    CHECK(Reads<Answer>(a, nTail + 2, 0) && !Reads<Answer>(a, nTail + 2, 9));
    CHECK(Reads<Answer>(a, nTail + 3, 0) && Reads<Answer>(a, nTail + 3, 8) && !Reads<Answer>(a, nTail + 3, 5) && !Reads<Answer>(a, nTail + 3, 9));
    CHECK(!Reads<Answer>(a, nTail + 4, 2) && Reads<Answer>(a, nTail + 5, 1) && !Reads<Answer>(a, nTail + 5, 2));
    CHECK(!With(tAnswer, [](Answer& t) { t.eVerdict = (Verdict)((int)Verdict::Failed + 1); }));
    CHECK(With(tAnswer, [](Answer& t) { t.tGame.sGame = std::string(124, 'x'); }) && !With(tAnswer, [](Answer& t) { t.tGame.sGame = std::string(125, 'x'); }));
    CHECK(!With(tAnswer, [](Answer& t) { t.tGame.sHost.clear(); }) && !With(tAnswer, [](Answer& t) { t.tGame.sHost = std::string(16, 'x'); }));
    CHECK(!With(tAnswer, [](Answer& t) { t.tGame.nDifficulty = 3; }) && !With(tAnswer, [](Answer& t) { t.tGame.nPlayers = 9; }));
    CHECK(!With(tAnswer, [](Answer& t) { t.tGame.nMaxPlayers = 9; }) && !With(tAnswer, [](Answer& t) { t.tGame.nPinDigits = 6; }));

    const SeatGiven tSeat = ASeat();
    a = ONE(Seat, tSeat);
    SeatGiven tSeatBack;
    CHECK(Read(a.data(), a.size(), &tSeatBack) && a.size() == 108);
    CHECK(tSeatBack.nHosting == tSeat.nHosting && tSeatBack.nSeat == tSeat.nSeat && tSeatBack.tEntry.aId == tSeat.tEntry.aId && tSeatBack.tEntry.aKey == tSeat.tEntry.aKey &&
          tSeatBack.tCollect.aId == tSeat.tCollect.aId && tSeatBack.tCollect.aKey == tSeat.tCollect.aKey);

    CHECK(ONE(Ready, Ready{}).empty() && ONE(Back, Back{}).empty());

    a = ONE(Bundle, (BundleHead{7, (uint32_t)kMostPacked}));
    BundleHead tHead;
    CHECK(Read(a.data(), a.size(), &tHead) && tHead.nNumber == 7 && tHead.nPacked == kMostPacked);
    CHECK(Writes(BundleHead{0, 1}) && !Writes(BundleHead{0, 0}) && !Writes(BundleHead{0, (uint32_t)kMostPacked + 1}));
    CHECK(!Reads<BundleHead>(a, 4, (uint8_t)(kMostPacked + 1)) && !Reads<BundleHead>(a, 7, 0xFF));
    CHECK(!Reads<BundleHead>(Bytes{0, 0, 0, 0, 1, 0, 0, 0}, 4, 0));

    Written tWritten;
    a = ONE(Written, Written{0x01020304});
    CHECK(Read(a.data(), a.size(), &tWritten) && tWritten.nUpTo == 0x01020304);
    AllConfirmed tAll;
    a = ONE(AllConfirmed, AllConfirmed{0xFFFFFFFF});
    CHECK(Read(a.data(), a.size(), &tAll) && tAll.nUpTo == 0xFFFFFFFF);
    AskSave tAsk;
    a = ONE(AskSave, AskSave{9});
    CHECK(Read(a.data(), a.size(), &tAsk) && tAsk.nAsk == 9);
    Saved tSaved;
    a = ONE(Saved, (Saved{9, 11}));
    CHECK(Read(a.data(), a.size(), &tSaved) && tSaved.nAsk == 9 && tSaved.nNumber == 11);

    a = ONE(Failed, (Failed{5, SaveState::Refused}));
    Failed tFailed;
    CHECK(Read(a.data(), a.size(), &tFailed) && tFailed.nNumber == 5 && tFailed.eWhy == SaveState::Refused);
    for (int n = 0; n < 256; n++) {
        const bool bGood = n == (int)SaveState::NoSpace || n == (int)SaveState::WriteFailed || n == (int)SaveState::Refused;
        CHECK(Reads<Failed>(a, 4, (uint8_t)n) == bGood && Writes(Failed{5, (SaveState)n}) == bGood);
    }

    a = ONE(Away, (Away{120, true}));
    Away tAway;
    CHECK(Read(a.data(), a.size(), &tAway) && tAway.nSecondsLeft == 120 && tAway.bAllSaved);
    CHECK(Reads<Away>(a, 0, 0) && !Reads<Away>(a, 0, 121) && !Reads<Away>(a, 1, 1) && Reads<Away>(a, 2, 0) && !Reads<Away>(a, 2, 2) && !Writes(Away{121, false}));

    for (int n = 0; n <= Notice::TooLarge; n++) {
        const bool bNamed = n == Notice::Left || n == Notice::LeftApp;
        const Notice tNotice{(Notice::What)n, bNamed ? "Bram" : ""};
        a = ONE(Notice, tNotice);
        Notice tBack;
        CHECK(Read(a.data(), a.size(), &tBack) && tBack.eWhat == n && tBack.sWho == tNotice.sWho);
        CHECK(!Writes(Notice{(Notice::What)n, bNamed ? "" : "Bram"}) && !Reads<Notice>(a, 0, 5) && !Reads<Notice>(a, 0, bNamed ? 2 : 0));
    }
    CHECK(Writes(Notice{Notice::Left, std::string(15, 'x')}) && !Writes(Notice{Notice::Left, std::string(16, 'x')}) && !Writes(Notice{(Notice::What)5, ""}));

    for (int n = 0; n <= Ended::ServerFault; n++) {
        a = ONE(Ended, Ended{(Ended::Why)n});
        Ended tBack;
        CHECK(Read(a.data(), a.size(), &tBack) && tBack.eWhy == n);
    }
    CHECK(!Reads<Ended>(a, 0, Ended::ServerFault + 1) && !Writes(Ended{(Ended::Why)(Ended::ServerFault + 1)}));

    a = ONE(Alive, (Alive{1, 2, 3, true}));
    Alive tAlive;
    CHECK(Read(a.data(), a.size(), &tAlive) && tAlive.nMine == 1 && tAlive.nYours == 2 && tAlive.nHeld == 3 && tAlive.bYours && !Reads<Alive>(a, 12, 2));
#undef ONE

    const Bytes aLong(kMostGamePacket + 1, 0xB0);
    Bytes aOut;
    CHECK(WriteEngine(Side::Guest, aLong.data(), kMostGameMessage, &aOut) && aOut.size() == kFrameHead + kMostGameMessage && aOut[0] == (uint8_t)Kind::Engine);
    aOut.clear();
    CHECK(!WriteEngine(Side::Guest, aLong.data(), kMostGameMessage + 1, &aOut) && !WriteEngine(Side::Host, aLong.data(), 0, &aOut));
    CHECK(!WriteEngine(Side::Host, aLong.data(), kMostGamePacket + 1, &aOut) && aOut.empty() && WriteEngine(Side::Host, aLong.data(), kMostGamePacket, &aOut));
    aOut.clear();
    const Bytes aPiece(kBundlePiece + 1, 1);
    CHECK(!WritePiece(aPiece.data(), 0, &aOut) && !WritePiece(aPiece.data(), kBundlePiece + 1, &aOut) && aOut.empty() && WritePiece(aPiece.data(), kBundlePiece, &aOut));
}

void TestTexts() {
    const auto Name = [](const std::string& s) {
        Hello t = AHello();
        t.sName = s;
        const bool bWrites = Writes(t);
        t.sName = std::string(s.size(), 'x');
        Bytes a;
        CHECK(Write(t, &a));
        a = Content(a);
        std::copy(s.begin(), s.end(), a.begin() + 8 + 65 + 6 + 32 + 1);
        Hello tBack;
        const bool bReads = Read(a.data(), a.size(), &tBack);
        CHECK(bReads == bWrites && (!bReads || tBack.sName == s));
        return bReads;
    };
    for (const char* sz : {"Bram", "a b", "\xC3\xB6", "\xC2\xA0", "\xE2\x82\xAC", "\xF0\x9F\x98\x80", "\xF4\x8F\xBF\xBF",
                           " ", "~", "\xC2\xA1", "\xC3\xBE", "\xC4\x80", "\xDF\xBF", "\xE0\xA0\x80", "\xED\x9F\xBF", "\xEE\x80\x80", "\xEF\xBF\xBD", "\xF0\x90\x80\x80", "\xF3\xBF\xBF\xBF"}) {
        CHECK(Name(sz));
    }
    for (const char* sz : {"\x01", "\x1F", "\x7F", "a\n", "\xC2\x80", "\xC2\x9F", "\xC3\xBF", "\xC3\xBF" "c1", "\xFF" "c1", "\xFE", "\x80", "\xC3", "a\xE2\x82", "\xC0\xAF", "\xC1\xBF",
                           "\xE0\x80\xAF", "\xE0\x9F\xBF", "\xF0\x80\x80\xAF", "\xED\xA0\x80", "\xED\xBF\xBF", "\xF4\x90\x80\x80", "\xF5\x80\x80\x80", "\xF8\x90\x80\x80", "\xC3" "a"}) {
        CHECK(!Name(sz));
    }
    CHECK(!Name(std::string(1, '\0')));
}

void TestPlain() {
    uint8_t a[8];
    Write(Plain{}, a);
    const uint8_t aFirst[8] = {'D', '2', 'P', 1, 0, 1, 1, 0};
    CHECK(memcmp(a, aFirst, 8) == 0);
    Plain t{0x1234, 0x56, Case::Collect, Door::HostAway}, tBack;
    Write(t, a);
    const uint8_t aWant[8] = {'D', '2', 'P', 0x34, 0x12, 0x56, 3, 9};
    CHECK(memcmp(a, aWant, 8) == 0 && Read(a, &tBack));
    CHECK(tBack.nProtocol == 0x1234 && tBack.nCollect == 0x56 && tBack.eCase == Case::Collect && tBack.eAnswer == Door::HostAway);
    for (int i = 0; i < 3; i++) {
        uint8_t aBad[8];
        memcpy(aBad, aWant, 8);
        aBad[i] ^= 1;
        CHECK(!Read(aBad, &tBack));
    }
    a[6] = a[7] = 200;
    CHECK(Read(a, &tBack) && (int)tBack.eCase == 200 && (int)tBack.eAnswer == 200);
    CHECK((int)Case::Pin == (int)Tls::Entry::Pin && (int)Case::Again == (int)Tls::Entry::Again && (int)Case::Collect == (int)Tls::Entry::Collect && (int)Case::HostAsks == (int)Tls::Entry::HostAsks);
}

// ---- Collect ----

// Released phones will expect exactly these bytes. A failure here means: don't change the test, change the code.
void TestFrozen() {
    Bytes a, aWant = {1, 70, 0, 0, 0, 0, 1, 0x34, 0x33, 0x32, 0x31};
    for (int n = 0; n < 32; n++) aWant.push_back((uint8_t)(0x01 + n));
    for (int n = 0; n < 32; n++) aWant.push_back((uint8_t)(0x81 + n));
    CHECK(Write(ACollectAsk(), &a) && a == aWant);
    a.clear();
    CHECK(Write(ACollectAnswer(), &a) && a == (Bytes{2, 14, 0, 0, 0, 0, 2, 0x48, 0x47, 0x46, 0x45, 0x44, 0x43, 0x42, 0x41, 0x45, 0x23, 0x01, 0x00}));
    a.clear();
    CHECK(Write(ACollectDone(), &a) && a == (Bytes{3, 6, 0, 0, 0, 0, 1, 0x54, 0x53, 0x52, 0x51}));
    a.clear();
    const uint8_t aPiece[] = {7, 8, 9};
    CHECK(WritePiece(aPiece, 3, &a) && a == (Bytes{4, 3, 0, 0, 0, 7, 8, 9}));
    CHECK(kBundlePiece == 8192 && kMostCollect == 1024 && kMostBundleHead == 1024 && kMostPacked == 1115168);
    CHECK((int)CollectAnswer::Later == 0 && (int)CollectAnswer::Nothing == 1 && (int)CollectAnswer::Bundle == 2);
    CHECK((int)CollectDone::Kept == 0 && (int)CollectDone::Taken == 1 && (int)CollectDone::Dropped == 2);
}

template <class T> void LaterCollect(const T& tSample) {
    Bytes a;
    CHECK(Write(tSample, &a));
    a = Content(a);
    const auto Same = [&](const T& t) {
        Bytes aAgain;
        return Write(t, &aAgain) && Content(aAgain) == a;
    };
    T t;
    for (size_t n = 0; n < a.size(); n++) {
        const Bytes aCut(a.begin(), a.begin() + n);
        CHECK(Read(aCut.data(), n, &t) == Reading::Broken);
    }
    for (size_t n : {a.size(), a.size() + 1, kMostCollect}) {
        Bytes aMore = a;
        aMore.resize(n, 0xEE);
        t = {};
        CHECK(Read(aMore.data(), n, &t) == Reading::Good && Same(t));
    }
    Bytes aTooLong = a;
    aTooLong.resize(kMostCollect + 1);
    CHECK(Read(aTooLong.data(), aTooLong.size(), &t) == Reading::Broken);
    for (size_t n : {size_t(1), a.size(), kMostCollect}) {
        Bytes aNeeds = a;
        aNeeds.resize(n);
        for (int nBit = 0; nBit < 8; nBit++) {
            aNeeds[0] = (uint8_t)(1 << nBit);
            CHECK(Read(aNeeds.data(), n, &t) == Reading::Newer && Same(t));
        }
    }
}

void TestLaterCollect() {
    LaterCollect(ACollectAsk());
    LaterCollect(ACollectAnswer());
    LaterCollect(ACollectDone());

    CollectAnswer tAnswer = ACollectAnswer(), tBack;
    CHECK(tBack.eHas == CollectAnswer::Later && CollectDone{}.eWhat == CollectDone::Kept);
    Bytes a;
    CHECK(Write(tAnswer, &a));
    a = Content(a);
    a[1] = 3;
    CHECK(Read(a.data(), a.size(), &tBack) == Reading::Newer);
    a[1] = CollectAnswer::Nothing;
    CHECK(Read(a.data(), a.size(), &tBack) == Reading::Broken);
    CHECK(!Writes(CollectAnswer{CollectAnswer::Nothing, 1, 1}) && !Writes(CollectAnswer{CollectAnswer::Bundle, 1, 0}) && !Writes(CollectAnswer{(CollectAnswer::Has)3, 1, 0}));
    CHECK(Writes(CollectAnswer{CollectAnswer::Bundle, 1, (uint32_t)kMostPacked}) && !Writes(CollectAnswer{CollectAnswer::Bundle, 1, (uint32_t)kMostPacked + 1}));
    CHECK(Writes(CollectAnswer{CollectAnswer::Bundle, 1, 1}) && Writes(CollectDone{CollectDone::Dropped, 1}));
    CHECK(Writes(CollectAnswer{CollectAnswer::Nothing, 0, 0}) && Writes(CollectAnswer{}));
    // Later read as Nothing would throw the guest's note away.
    a.clear();
    CHECK(Write(CollectAnswer{}, &a));
    a = Content(a);
    tBack.eHas = CollectAnswer::Nothing;
    CHECK(Read(a.data(), a.size(), &tBack) == Reading::Good && tBack.eHas == CollectAnswer::Later);

    CollectDone tDone;
    a.clear();
    CHECK(Write(ACollectDone(), &a));
    a = Content(a);
    for (int n = 0; n < 256; n++) {
        a[1] = (uint8_t)n;
        CHECK(Read(a.data(), a.size(), &tDone) == Reading::Good && tDone.eWhat == (n <= 2 ? n : 0));
    }
    CHECK(!Writes(CollectDone{(CollectDone::What)3, 1}));
}

// ---- frames ----

void TestMost() {
    struct Row {
        Kind eKind;
        int aGuest[4], aHost[4];  // Door, Upload, Play, Collect
    };
    const Row aRows[] = {
        {Kind::CollectAsk, {-1, -1, -1, 1024}, {-1, -1, -1, -1}},
        {Kind::CollectAnswer, {-1, -1, -1, -1}, {-1, -1, -1, 1024}},
        {Kind::CollectDone, {-1, -1, -1, 1024}, {-1, -1, -1, -1}},
        {Kind::Piece, {-1, 8192, -1, -1}, {-1, -1, 8192, 8192}},
        {Kind::Hello, {164, -1, -1, -1}, {-1, -1, -1, -1}},
        {Kind::Answer, {-1, -1, -1, -1}, {295, 295, -1, -1}},
        {Kind::Seat, {-1, -1, -1, -1}, {-1, 108, -1, -1}},
        {Kind::Ready, {-1, 0, -1, -1}, {-1, -1, -1, -1}},
        {Kind::Engine, {-1, -1, 516, -1}, {-1, -1, 4095, -1}},
        {Kind::Bundle, {-1, 8, -1, -1}, {-1, -1, 8, -1}},
        {Kind::Written, {-1, -1, 4, -1}, {-1, -1, -1, -1}},
        {Kind::Failed, {-1, -1, 5, -1}, {-1, -1, -1, -1}},
        {Kind::AllConfirmed, {-1, -1, -1, -1}, {-1, -1, 4, -1}},
        {Kind::AskSave, {-1, -1, 4, -1}, {-1, -1, -1, -1}},
        {Kind::Saved, {-1, -1, -1, -1}, {-1, -1, 8, -1}},
        {Kind::Away, {-1, -1, 3, -1}, {-1, -1, 3, -1}},
        {Kind::Back, {-1, -1, 0, -1}, {-1, -1, 0, -1}},
        {Kind::Notice, {-1, -1, -1, -1}, {-1, -1, 17, -1}},
        {Kind::Ended, {1, 1, 1, -1}, {1, 1, 1, -1}},
        {Kind::Alive, {13, 13, 13, -1}, {13, 13, 13, -1}},
    };
    bool abListed[256] = {};
    for (const Row& tRow : aRows) {
        abListed[(int)tRow.eKind] = true;
        for (int i = 0; i < 4; i++) {
            CHECK(Most(tRow.eKind, Side::Guest, (Stage)i) == tRow.aGuest[i]);
            CHECK(Most(tRow.eKind, Side::Host, (Stage)i) == tRow.aHost[i]);
        }
    }
    for (int n = 0; n < 256; n++) {
        for (int i = 0; i < 4 && !abListed[n]; i++) {
            CHECK(Most((Kind)n, Side::Guest, (Stage)i) == -1 && Most((Kind)n, Side::Host, (Stage)i) == -1);
        }
    }
    Hello tHello = AHello();
    tHello.sAppVersion = std::string(31, '1');
    tHello.sName = std::string(15, 'x');
    Answer tAnswer = AnAnswer();
    tAnswer.tGame.sHost = std::string(15, 'x');
    tAnswer.tGame.sAppVersion = std::string(31, 'x');
    tAnswer.tGame.sGame.clear();
    for (int n = 0; n < 31; n++) tAnswer.tGame.sGame += "\xF0\x9F\x98\x80";  // the longest name the search shows
    Bytes a, b;
    CHECK(Write(tHello, &a) && (int)a.size() - (int)kFrameHead == Most(Kind::Hello, Side::Guest, Stage::Door));
    CHECK(Write(tAnswer, &b) && (int)b.size() - (int)kFrameHead == Most(Kind::Answer, Side::Host, Stage::Door));
}

void TestFrames() {
    Bytes a;
    Bytes aPiece(kBundlePiece);
    Fill(aPiece, 3);
    CHECK(Write(AHello(), &a));
    CHECK(Write(BundleHead{0, 9000}, &a) && WritePiece(aPiece.data(), aPiece.size(), &a) && Write(Ready{}, &a));
    CHECK(WriteEngine(Side::Guest, aPiece.data(), 516, &a) && Write(Back{}, &a) && Write(Ended{}, &a));
    const Kind aKinds[] = {Kind::Hello, Kind::Bundle, Kind::Piece, Kind::Ready, Kind::Engine, Kind::Back, Kind::Ended};
    const Stage aStages[] = {Stage::Door, Stage::Upload, Stage::Upload, Stage::Upload, Stage::Play, Stage::Play, Stage::Play};
    for (size_t nStep : {size_t(1), size_t(2), size_t(5), size_t(7), size_t(1000), a.size()}) {
        Frames t(Side::Guest);
        size_t nSeen = 0;
        Bytes aAgain;
        for (size_t nAt = 0; nAt < a.size(); nAt += nStep) {
            const uint8_t* p = &a[nAt];
            size_t n = std::min(nStep, a.size() - nAt);
            Frames::Got eGot;
            while ((eGot = t.Add(&p, &n)) == Frames::Got::Frame) {
                CHECK(nSeen < 7 && t.Is() == aKinds[nSeen]);
                aAgain.push_back((uint8_t)t.Is());
                for (int i = 0; i < 4; i++) aAgain.push_back((uint8_t)(t.Content().size() >> (8 * i)));
                aAgain.insert(aAgain.end(), t.Content().begin(), t.Content().end());
                nSeen++;
                if (nSeen < 7) t.SetStage(aStages[nSeen]);
            }
            CHECK(eGot == Frames::Got::More && n == 0);
        }
        CHECK(nSeen == 7 && aAgain == a);
    }
    const auto First = [](Side eFrom, Stage eStage, Bytes aIn) {
        Frames t(eFrom);
        t.SetStage(eStage);
        const uint8_t* p = aIn.data();
        size_t n = aIn.size();
        const Frames::Got eGot = t.Add(&p, &n);
        if (eGot == Frames::Got::Broken) {
            CHECK(t.Content().empty());
            CHECK(t.Add(&p, &n) == Frames::Got::Broken);
        }
        return eGot;
    };
    CHECK(First(Side::Guest, Stage::Play, {(uint8_t)Kind::Engine, 4, 2, 0, 0}) == Frames::Got::More);
    CHECK(First(Side::Guest, Stage::Play, {(uint8_t)Kind::Engine, 5, 2, 0, 0}) == Frames::Got::Broken);
    CHECK(First(Side::Guest, Stage::Play, {(uint8_t)Kind::Engine, 0, 0, 0, 0x80}) == Frames::Got::Broken);
    CHECK(First(Side::Guest, Stage::Door, {(uint8_t)Kind::Engine, 1, 0, 0, 0, 1}) == Frames::Got::Broken);
    CHECK(First(Side::Host, Stage::Door, {(uint8_t)Kind::Hello, 1, 0, 0, 0, 1}) == Frames::Got::Broken);
    CHECK(First(Side::Guest, Stage::Play, {0, 0, 0, 0, 0}) == Frames::Got::Broken);
    CHECK(First(Side::Guest, Stage::Upload, {(uint8_t)Kind::Ready, 0, 0, 0, 0}) == Frames::Got::Frame);
    CHECK(First(Side::Guest, Stage::Upload, {(uint8_t)Kind::Ready, 1, 0, 0, 0}) == Frames::Got::Broken);
    CHECK(First(Side::Guest, Stage::Collect, {(uint8_t)Kind::Alive, 13, 0, 0, 0}) == Frames::Got::Broken);
}

}  // namespace

int main() {
    TestLicence();
    TestLibrary();
    TestLimits();
    TestPlain();
    TestMessages();
    TestTexts();
    TestFrozen();
    TestLaterCollect();
    TestMost();
    TestFrames();
    printf(g_nFailures ? "%d failures\n" : "all passed\n", g_nFailures);
    return g_nFailures ? 1 : 0;
}
