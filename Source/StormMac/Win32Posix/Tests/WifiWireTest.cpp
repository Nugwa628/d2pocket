// Wi-Fi play: the headers every part starts from, the encryption library as it is built, and its licence text.
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iterator>
#include <string>

#include <mbedtls/ssl.h>
#include <psa/crypto.h>

#include "Source/StormMac/Win32Posix/WifiDevice.h"
#include "Source/StormMac/Win32Posix/WifiFind.h"
#include "Source/StormMac/Win32Posix/WifiLimits.h"
#include "Source/StormMac/Win32Posix/WifiPin.h"
#include "Source/StormMac/Win32Posix/WifiPlay.h"
#include "Source/StormMac/Win32Posix/WifiSaves.h"
#include "Source/StormMac/Win32Posix/WifiStream.h"
#include "Source/StormMac/Win32Posix/WifiTls.h"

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

}  // namespace

int main() {
    TestLicence();
    TestLibrary();
    TestLimits();
    printf(g_nFailures ? "%d failures\n" : "all passed\n", g_nFailures);
    return g_nFailures ? 1 : 0;
}
