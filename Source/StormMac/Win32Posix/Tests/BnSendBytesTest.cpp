#if !defined(_WIN32) && D2_BACKEND_POSIX

#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include <string>
#include <vector>

#include "Source/Bnclient/BnSend.cpp"

namespace {

int g_nFailures = 0;
BOOL g_bExpansion = TRUE;
D2NetDataStrc g_sFakeSocket = {};
std::vector<std::vector<uint8_t>> g_aSentPackets;
std::string g_sLastHashInput;

const uint8_t kFixedDigest[20] = {
    0x10, 0x11, 0x12, 0x13, 0x14, 0x15, 0x16, 0x17, 0x18, 0x19,
    0x1A, 0x1B, 0x1C, 0x1D, 0x1E, 0x1F, 0x20, 0x21, 0x22, 0x23,
};

void CheckBytes(const char* szLabel, const std::vector<uint8_t>& aExpected) {
    if (g_aSentPackets.size() != 1) {
        ++g_nFailures;
        fprintf(stderr, "FAIL [%s]: expected 1 packet, got %zu\n", szLabel, g_aSentPackets.size());
        return;
    }
    const std::vector<uint8_t>& aActual = g_aSentPackets[0];
    if (aActual.size() != aExpected.size()) {
        ++g_nFailures;
        fprintf(stderr, "FAIL [%s]: length expected %zu, got %zu\n", szLabel, aExpected.size(), aActual.size());
        return;
    }
    for (size_t i = 0; i < aExpected.size(); ++i) {
        if (aActual[i] != aExpected[i]) {
            ++g_nFailures;
            fprintf(stderr, "FAIL [%s]: byte[%zu] expected 0x%02x, got 0x%02x (total %zu bytes)\n",
                    szLabel, i, aExpected[i], aActual[i], aActual.size());
            return;
        }
    }
}

void TestCreateAccount2(const char* szLabel, const std::string& sUser, const std::string& sPass, const std::string& sPassLower) {
    std::string sUserBuf = sUser;
    std::string sPassBuf = sPass;
    g_aSentPackets.clear();
    g_sLastHashInput.clear();

    int (__fastcall * volatile fnSendCreateAccount2)(char*, char*) = &Bnclient::BnSend::SendCreateAccount2;
    fnSendCreateAccount2(&sUserBuf[0], &sPassBuf[0]);

    if (g_sLastHashInput != sPassLower) {
        ++g_nFailures;
        fprintf(stderr, "FAIL [%s]: XSHA1 input expected '%s', got '%s'\n", szLabel, sPassLower.c_str(), g_sLastHashInput.c_str());
    }

    const size_t nUserLen = sUser.size() > 255 ? 255 : sUser.size();
    const uint16_t wWireLen = (uint16_t)(4 + 20 + nUserLen + 1);
    std::vector<uint8_t> aExpected;
    aExpected.push_back(0xFF);
    aExpected.push_back(0x3D);
    aExpected.push_back((uint8_t)(wWireLen & 0xFF));
    aExpected.push_back((uint8_t)((wWireLen >> 8) & 0xFF));
    aExpected.insert(aExpected.end(), kFixedDigest, kFixedDigest + 20);
    for (size_t i = 0; i < nUserLen; ++i) {
        aExpected.push_back((uint8_t)sUser[i]);
    }
    aExpected.push_back(0x00);

    CheckBytes(szLabel, aExpected);
}

void TestNotifyJoin(const char* szLabel, BOOL bExpansion, const std::string& sGame, const std::string& sPass) {
    std::string sGameBuf = sGame;
    std::string sPassBuf = sPass;
    g_bExpansion = bExpansion;
    g_aSentPackets.clear();

    BOOL (__fastcall * volatile fnSendNotifyJoin)(char*, char*) = &Bnclient::BnSend::SendNotifyJoin;
    fnSendNotifyJoin(&sGameBuf[0], &sPassBuf[0]);

    const size_t nGameLen = sGame.size() > 255 ? 255 : sGame.size();
    const size_t nPassLen = sPass.size() > 255 ? 255 : sPass.size();
    const uint16_t wWireLen = (uint16_t)(4 + 8 + nGameLen + 1 + nPassLen + 1);
    std::vector<uint8_t> aExpected;
    aExpected.push_back(0xFF);
    aExpected.push_back(0x22);
    aExpected.push_back((uint8_t)(wWireLen & 0xFF));
    aExpected.push_back((uint8_t)((wWireLen >> 8) & 0xFF));
    if (bExpansion) {
        aExpected.insert(aExpected.end(), {0x50, 0x58, 0x32, 0x44});
    } else {
        aExpected.insert(aExpected.end(), {0x56, 0x44, 0x32, 0x44});
    }
    aExpected.insert(aExpected.end(), {0x0E, 0x00, 0x00, 0x00});
    for (size_t i = 0; i < nGameLen; ++i) {
        aExpected.push_back((uint8_t)sGame[i]);
    }
    aExpected.push_back(0x00);
    for (size_t i = 0; i < nPassLen; ++i) {
        aExpected.push_back((uint8_t)sPass[i]);
    }
    aExpected.push_back(0x00);

    CheckBytes(szLabel, aExpected);
}

}  // namespace

namespace Fog {
BOOL __stdcall D2CheckExpansionGame() { return g_bExpansion; }
}  // namespace Fog

namespace Fog::Src::Safesock {
int32_t __fastcall WSASocket2Send(struct D2NetDataStrc* pNetData, char* pBytes, uint32_t nSize) {
    if (pNetData != &g_sFakeSocket) {
        ++g_nFailures;
        fprintf(stderr, "FAIL: WSASocket2Send called with unexpected socket pointer\n");
    }
    const uint8_t* p = (const uint8_t*)pBytes;
    g_aSentPackets.emplace_back(p, p + nSize);
    return (int32_t)nSize;
}
}  // namespace Fog::Src::Safesock

namespace Bnclient::_net_sid {
void __fastcall XSHA1(struct D2XSHA1Strc* pOutput, char* szInput, uint32_t nInputSize) {
    g_sLastHashInput.assign(szInput, nInputSize);
    memcpy(pOutput, kFixedDigest, sizeof(kFixedDigest));
}
BOOL __stdcall SetReadyFlag() { return TRUE; }
}  // namespace Bnclient::_net_sid

namespace Storm::Source::SSTR {
uint32_t __stdcall SStrCopy(char* szDst, char* szSrc, int32_t nMax) {
    if (!szDst || !szSrc || nMax <= 0) {
        return 0;
    }
    int32_t nCopied = 0;
    while (nCopied < nMax - 1 && szSrc[nCopied] != '\0') {
        szDst[nCopied] = szSrc[nCopied];
        ++nCopied;
    }
    szDst[nCopied] = '\0';
    return (uint32_t)nCopied;
}
uint32_t __stdcall SStrLen(char* szText) { return szText ? (uint32_t)strlen(szText) : 0; }
}  // namespace Storm::Source::SSTR

namespace Storm::Source::SMem {
void __stdcall SMemCopy(void* pDst, void* pSrc, size_t nSize) { memcpy(pDst, pSrc, nSize); }
}  // namespace Storm::Source::SMem

int main() {
    g_pBNetSocketData = &g_sFakeSocket;
    gbBnetDisconnectRequested = 0;

    TestCreateAccount2("CreateAccount2 len0", "", "Secret123", "secret123");
    TestCreateAccount2("CreateAccount2 len1", "a", "AbC", "abc");
    TestCreateAccount2("CreateAccount2 mid", "Bram_Hero", "PassWord99", "password99");
    TestCreateAccount2("CreateAccount2 max255", std::string(255, 'u'), "XyZ", "xyz");
    TestCreateAccount2("CreateAccount2 trunc260", std::string(260, 'v'), "Q", "q");

    TestNotifyJoin("NotifyJoin exp len0", TRUE, "", "");
    TestNotifyJoin("NotifyJoin classic len1", FALSE, "g", "p");
    TestNotifyJoin("NotifyJoin exp mid", TRUE, "TristramRun", "secret");
    TestNotifyJoin("NotifyJoin classic max255", FALSE, std::string(255, 'g'), std::string(255, 'p'));
    TestNotifyJoin("NotifyJoin exp trunc260", TRUE, std::string(260, 'x'), std::string(260, 'y'));

    printf("bn send bytes: %d failures\n", g_nFailures);
    return g_nFailures ? 1 : 0;
}

#endif  // !defined(_WIN32) && D2_BACKEND_POSIX
