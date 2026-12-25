// Wi-Fi play: libFuzzer target for both search readers (question and answer), name cleaning, and address parsing.
#include "Source/StormMac/Win32Posix/WifiDevice.h"
#include "Source/StormMac/Win32Posix/WifiFind.h"
#include "Source/StormMac/Win32Posix/WifiLimits.h"
#include "Source/StormMac/Win32Posix/WifiPlay.h"

#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

namespace Win32Posix::Wifi::FindTest {
void EncodeQuestion(uint32_t nProtocol, uint64_t nNonce, uint8_t pOut[kSearchBytes]);
bool DecodeQuestion(const uint8_t* pData, size_t nSize, uint32_t* pnProtocol, uint64_t* pnNonce);
bool EncodeAnswer(uint64_t nNonce, const Game& tGame, uint8_t* pOut, size_t nCap, size_t* pnOut);
bool DecodeAnswer(const uint8_t* pData, size_t nSize, uint64_t* pnNonce, Game* ptGame);
std::string CleanName(const uint8_t* pData, size_t nSize, size_t nMaxChars);
bool ParseAskAddress(const std::string& sAddress, uint32_t* pnIp, uint16_t* pnPort);
bool IsPrivateIpv4(uint32_t nIp);
bool SameSubnet(uint32_t nAddrA, uint32_t nAddrB, uint32_t nMask);
}  // namespace Win32Posix::Wifi::FindTest

namespace Win32Posix::Wifi::Device {
std::vector<Interface> Interfaces() { return {}; }
bool Bind(int, const Interface&) { return false; }
void Hold(Holder, Need, int) {}
bool AskNotifications() { return false; }
std::string PrivateFolder() { return {}; }
}  // namespace Win32Posix::Wifi::Device

using namespace Win32Posix::Wifi;

namespace {

bool CheckCleanUtf8(const std::string& s, size_t nMaxChars) {
    size_t nChars = 0;
    for (size_t i = 0; i < s.size();) {
        const uint8_t b = uint8_t(s[i]);
        uint32_t cp = 0;
        size_t len = 0;
        if (b < 0x80) {
            cp = b;
            len = 1;
        } else if ((b & 0xE0) == 0xC0 && i + 1 < s.size() && (uint8_t(s[i + 1]) & 0xC0) == 0x80) {
            cp = ((b & 0x1Fu) << 6) | (uint8_t(s[i + 1]) & 0x3Fu);
            if (cp < 0x80) {
                return false;
            }
            len = 2;
        } else if ((b & 0xF0) == 0xE0 && i + 2 < s.size() && (uint8_t(s[i + 1]) & 0xC0) == 0x80 &&
                   (uint8_t(s[i + 2]) & 0xC0) == 0x80) {
            cp = ((b & 0x0Fu) << 12) | ((uint8_t(s[i + 1]) & 0x3Fu) << 6) | (uint8_t(s[i + 2]) & 0x3Fu);
            if (cp < 0x800 || (cp >= 0xD800 && cp <= 0xDFFF)) {
                return false;
            }
            len = 3;
        } else if ((b & 0xF8) == 0xF0 && i + 3 < s.size() && (uint8_t(s[i + 1]) & 0xC0) == 0x80 &&
                   (uint8_t(s[i + 2]) & 0xC0) == 0x80 && (uint8_t(s[i + 3]) & 0xC0) == 0x80) {
            cp = ((b & 0x07u) << 18) | ((uint8_t(s[i + 1]) & 0x3Fu) << 12) | ((uint8_t(s[i + 2]) & 0x3Fu) << 6) |
                 (uint8_t(s[i + 3]) & 0x3Fu);
            if (cp < 0x10000 || cp > 0x10FFFF) {
                return false;
            }
            len = 4;
        } else {
            return false;
        }
        if (cp < 0x20 || cp == 0x7F || (cp >= 0x80 && cp <= 0x9F) || cp == 0xFF || cp == 0xFFFD) {
            return false;
        }
        nChars++;
        i += len;
    }
    return nChars <= nMaxChars;
}

bool CheckPatchSha(const std::string& s) {
    if (s.empty()) {
        return true;
    }
    if (s.size() != sizeof(Print) * 2) {
        return false;
    }
    for (char c : s) {
        if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'))) {
            return false;
        }
    }
    return true;
}

void CheckAnswerInvariants(const uint8_t* pData, size_t nSize) {
    uint64_t nNonce = 0;
    Game tGame;
    if (!FindTest::DecodeAnswer(pData, nSize, &nNonce, &tGame)) {
        return;
    }
    if (nSize > kSearchBytes || nNonce == 0 || tGame.nProtocol == 0 || tGame.nSession == 0 || tGame.nPort == 0) {
        std::abort();
    }
    if (tGame.nDifficulty > 2 || tGame.nMaxPlayers == 0 || tGame.nMaxPlayers > kMostPlayers || tGame.nPlayers > tGame.nMaxPlayers) {
        std::abort();
    }
    if (tGame.nPinDigits != 0 && tGame.nPinDigits != kPinDigits && tGame.nPinDigits != kLongPinDigits) {
        std::abort();
    }
    if (tGame.sHost.empty() || tGame.sGame.empty() || !CheckCleanUtf8(tGame.sHost, kMostCharacterName) ||
        !CheckCleanUtf8(tGame.sGame, kMostGameName) || !CheckCleanUtf8(tGame.sAppVersion, kMostAppVersion) ||
        !CheckPatchSha(tGame.sPatchSha)) {
        std::abort();
    }
    if (tGame.nProtocol == kProtocol) {
        if (tGame.nRules == 0) {
            std::abort();
        }
        uint8_t aRe[kSearchBytes];
        size_t nRe = 0;
        if (!FindTest::EncodeAnswer(nNonce, tGame, aRe, sizeof aRe, &nRe) || nRe == 0 || nRe > kSearchBytes) {
            std::abort();
        }
        uint64_t nNonce2 = 0;
        Game tGame2;
        if (!FindTest::DecodeAnswer(aRe, nRe, &nNonce2, &tGame2) || nNonce2 != nNonce || tGame2.nSession != tGame.nSession ||
            tGame2.nPort != tGame.nPort || tGame2.sHost != tGame.sHost || tGame2.sGame != tGame.sGame ||
            tGame2.sPatchSha != tGame.sPatchSha || tGame2.sAppVersion != tGame.sAppVersion || tGame2.tData != tGame.tData) {
            std::abort();
        }
    }
}

}  // namespace

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* pData, size_t nSize) {
    if (nSize == 0) {
        return 0;
    }
    const uint8_t nMode = pData[0] & 3u;
    const uint8_t* pBody = pData + 1;
    const size_t nBody = nSize - 1;

    if (nMode == 0) {
        auto CheckQ = [](const uint8_t* pQ, size_t nQ) {
            uint32_t nProto = 0;
            uint64_t nNonce = 0;
            if (FindTest::DecodeQuestion(pQ, nQ, &nProto, &nNonce)) {
                if (nQ != kSearchBytes || nProto == 0 || nNonce == 0) {
                    std::abort();
                }
                uint8_t aRe[kSearchBytes];
                FindTest::EncodeQuestion(nProto, nNonce, aRe);
                uint32_t nProto2 = 0;
                uint64_t nNonce2 = 0;
                if (!FindTest::DecodeQuestion(aRe, sizeof aRe, &nProto2, &nNonce2) || nProto2 != nProto || nNonce2 != nNonce) {
                    std::abort();
                }
            }
        };
        CheckQ(pBody, nBody);
        if (nBody >= 16) {
            uint8_t aPatched[kSearchBytes]{};
            const size_t nCopy = std::min<size_t>(nBody, kSearchBytes);
            std::memcpy(aPatched, pBody, nCopy);
            aPatched[0] = 'D';
            aPatched[1] = '2';
            aPatched[2] = 'P';
            aPatched[3] = 'Q';
            CheckQ(aPatched, kSearchBytes);
        }
    } else if (nMode == 1) {
        CheckAnswerInvariants(pBody, nBody);
    } else if (nMode == 2) {
        // Patch the magic bytes so the fuzzer immediately explores deep into the answer reader.
        std::vector<uint8_t> aBuf(pBody, pBody + std::min<size_t>(nBody, kSearchBytes + 4));
        if (aBuf.size() >= 4) {
            aBuf[0] = 'D';
            aBuf[1] = '2';
            aBuf[2] = 'P';
            aBuf[3] = 'A';
        }
        CheckAnswerInvariants(aBuf.data(), aBuf.size());
        // And a whole head with one byte changed, so that the texts behind it are reached at once.
        if (nBody >= 2) {
            Game tHead;
            tHead.nSession = 1;
            tHead.nPort = kPort;
            tHead.sHost = tHead.sGame = "a";
            tHead.nProtocol = kProtocol + (pBody[0] >> 7);
            tHead.nMaxPlayers = kMostPlayers;
            uint8_t aHead[kSearchBytes];
            size_t nHead = 0;
            if (!FindTest::EncodeAnswer(1, tHead, aHead, sizeof aHead, &nHead)) {
                std::abort();
            }
            constexpr size_t kHeadBytes = 67;
            const size_t nAt = pBody[0] & 0x7Fu;
            if (nAt < kHeadBytes) {
                aHead[nAt] = pBody[1];
            }
            aBuf.assign(aHead, aHead + kHeadBytes);
            aBuf.insert(aBuf.end(), pBody + 2, pBody + nBody);
            aBuf.shrink_to_fit();
            CheckAnswerInvariants(aBuf.data(), aBuf.size());
        }
    } else {
        const std::string sHost = FindTest::CleanName(pBody, nBody, kMostCharacterName);
        const std::string sGame = FindTest::CleanName(pBody, nBody, kMostGameName);
        if (!CheckCleanUtf8(sHost, kMostCharacterName) || !CheckCleanUtf8(sGame, kMostGameName)) {
            std::abort();
        }
        uint32_t nIp = 0;
        uint16_t nPort = 0;
        const std::string sAddr(reinterpret_cast<const char*>(pBody), nBody);
        if (FindTest::ParseAskAddress(sAddr, &nIp, &nPort)) {
            if (!FindTest::IsPrivateIpv4(nIp)) {
                std::abort();
            }
        }
    }
    return 0;
}
