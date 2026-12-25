// PhoneSetup: the HTTP server, the PIN and the token, and the state (PhoneSetup.h).
// The build looks for the next include to leave d2_platform.h out of this unit (_reads_host in cmake/*-modern.cmake):
// its Winsock names clash with the host's sockets.
#if 0
#include "Source/StormMac/Win32Posix/Win32PosixHost.h"
#endif
#if !defined(_WIN32)

#include "Source/StormMac/Win32Posix/PhoneSetupInternal.h"
#include "Source/StormMac/Win32Posix/PhoneSetupWords.h"
#if D2_WIFI_PLAY
#include "Source/StormMac/Win32Posix/StashFile.h"
#include "Source/StormMac/Win32Posix/WifiDevice.h"
#include "Source/StormMac/Win32Posix/WifiFrameFile.h"
#include "Source/StormMac/Win32Posix/WifiSaves.h"
#endif

#include <arpa/inet.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <ifaddrs.h>
#include <net/if.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include <algorithm>
#include <map>
#include <mutex>
#include <system_error>
#include <thread>

namespace PhoneSetup {

namespace {

constexpr size_t kMaxConnections = 24;
constexpr size_t kMaxPerPeer = 8;
constexpr int64_t kMaxSmallBody = 16384;
constexpr size_t kBufferSize = 65536;

constexpr int64_t kRequestMs = 10000;  // for all of the headers, and for all of a small body
constexpr int64_t kIdleMs = 20000;     // without a byte moving
constexpr int64_t kLookMs = 2000;      // between looks at the network
constexpr int64_t kBackgroundMs = 60000;
constexpr int64_t kSessionMs = 60000;  // after so long without a request or a byte, a session is not in use
constexpr int kTickMs = 250;

constexpr int kPorts = 10;
constexpr int kTriesPerPin = 5;
constexpr int kTriesPerStart = 50;
constexpr size_t kMaxTriers = 16;
const char* const kPinsUsedUp = "Too many wrong PINs. To connect another PC, open this screen again.";

// ---- small helpers ----

void CloseFd(int* pnFd) {
    if (*pnFd >= 0) {
        close(*pnFd);
        *pnFd = -1;
    }
}

bool SetUpFd(int nFd) {
    const int nFlags = fcntl(nFd, F_GETFL);
    return nFlags >= 0 && fcntl(nFd, F_SETFL, nFlags | O_NONBLOCK) == 0 && fcntl(nFd, F_SETFD, FD_CLOEXEC) == 0;
}

bool RandomBytes(void* pData, size_t nSize) {
    int nFd = open("/dev/urandom", O_RDONLY | O_CLOEXEC);
    if (nFd < 0) {
        return false;
    }
    char* p = static_cast<char*>(pData);
    while (nSize > 0) {
        const ssize_t nGot = read(nFd, p, nSize);
        if (nGot < 0 && errno == EINTR) {
            continue;
        }
        if (nGot <= 0) {
            break;
        }
        p += nGot;
        nSize -= static_cast<size_t>(nGot);
    }
    close(nFd);
    return nSize == 0;
}

// 128 bits; empty when there is no randomness to be had.
std::string RandomHex() {
    unsigned char aBytes[16];
    if (!RandomBytes(aBytes, sizeof(aBytes))) {
        return "";
    }
    std::string sHex;
    for (unsigned char n : aBytes) {
        sHex += "0123456789abcdef"[n >> 4];
        sHex += "0123456789abcdef"[n & 15];
    }
    return sHex;
}

std::string RandomPin() {
    constexpr uint32_t kPins = 1000000;
    uint32_t nValue;
    do {
        if (!RandomBytes(&nValue, sizeof(nValue))) {
            return "";
        }
    } while (nValue >= UINT32_MAX / kPins * kPins);
    char szPin[8];
    snprintf(szPin, sizeof(szPin), "%06u", nValue % kPins);
    return szPin;
}

// Takes as long for a wrong first character as for a wrong last one.
bool SameSecret(const std::string& sGiven, const std::string& sSecret) {
    if (sSecret.empty() || sGiven.size() != sSecret.size()) {
        return false;
    }
    volatile unsigned char nDifferent = 0;
    for (size_t i = 0; i < sSecret.size(); i++) {
        nDifferent = static_cast<unsigned char>(nDifferent | (sGiven[i] ^ sSecret[i]));
    }
    return nDifferent == 0;
}

bool IsDigits(const std::string& s) {
    return !s.empty() && std::all_of(s.begin(), s.end(), [](char c) { return c >= '0' && c <= '9'; });
}

bool ParseNumber(const std::string& s, int64_t* pn) {
    if (!IsDigits(s) || s.size() > 18) {
        return false;
    }
    *pn = 0;
    for (char c : s) {
        *pn = *pn * 10 + (c - '0');
    }
    return true;
}

}  // namespace

std::string Json(const std::string& s) {
    std::string sOut = "\"";
    for (char c : s) {
        if (c == '"' || c == '\\') {
            sOut += '\\';
            sOut += c;
        } else if (static_cast<unsigned char>(c) < 0x20) {
            char szCode[8];
            snprintf(szCode, sizeof(szCode), "\\u%04x", c);
            sOut += szCode;
        } else {
            sOut += c;
        }
    }
    return sOut + "\"";
}

namespace {

std::string JsonNames(const std::vector<int>& aFiles) {
    std::string sOut = "[";
    for (int nFile : aFiles) {
        sOut += (sOut.size() > 1 ? "," : "") + Json(kFiles[nFile].szName);
    }
    return sOut + "]";
}

std::string JsonError(const char* szWord) { return std::string("{\"error\":\"") + szWord + "\"}"; }

// ---- the PIN ----

class PinGate {
public:
    enum class Result { Right, Wrong, Early, Locked };

    bool Start() {
        *this = PinGate();
        return NewPin();
    }
    const std::string& Pin() const { return m_sPin; }
    // Too many wrong ones since the start: no more are looked at.
    bool Locked() const { return m_bLocked; }

    // A try that comes too early is neither looked at nor counted. *pnWaitMs: until the next one from there.
    Result Try(uint32_t nPeer, const std::string& sPin, int64_t nNow, int64_t* pnWaitMs) {
        if (m_bLocked) {
            return Result::Locked;
        }
        Trier* ptTrier = Find(nPeer);
        *pnWaitMs = ptTrier ? std::max<int64_t>(ptTrier->nNextMs - nNow, 0) : 0;
        if (*pnWaitMs > 0) {
            return Result::Early;
        }
        if (SameSecret(sPin, m_sPin)) {
            if (ptTrier) {
                ptTrier->nWrong = 0;
            }
            return Result::Right;
        }
        if (!ptTrier) {
            m_aTriers.push_back({nPeer, 0, 0});
            ptTrier = &m_aTriers.back();
        }
        // Many strangers can share the last entry, so its wait stays one that the player can sit out.
        *pnWaitMs = 1000LL << std::min(ptTrier->nWrong, ptTrier == &m_tOthers ? 2 : 6);
        ptTrier->nWrong++;
        ptTrier->nNextMs = nNow + *pnWaitMs;
        m_bLocked = ++m_nWrongInAll >= kTriesPerStart || (++m_nWrong >= kTriesPerPin && !NewPin());
        return Result::Wrong;
    }

private:
    struct Trier {
        uint32_t nPeer;
        int nWrong;
        int64_t nNextMs;
    };

    // The addresses that no longer fit in the table share an entry of their own.
    Trier* Find(uint32_t nPeer) {
        for (Trier& tTrier : m_aTriers) {
            if (tTrier.nPeer == nPeer) {
                return &tTrier;
            }
        }
        return m_aTriers.size() >= kMaxTriers ? &m_tOthers : nullptr;
    }

    bool NewPin() {
        m_nWrong = 0;
        m_sPin = RandomPin();
        return !m_sPin.empty();
    }

    std::string m_sPin;
    int m_nWrong = 0;
    int m_nWrongInAll = 0;
    bool m_bLocked = false;
    std::vector<Trier> m_aTriers;
    Trier m_tOthers = {0, 0, 0};
};

// ---- the network ----

bool StartsWith(const std::string& s, const char* szStart) { return s.compare(0, strlen(szStart), szStart) == 0; }

// 0: the Wi-Fi, then hotspots, then cables; -1: not a local network (cellular, a VPN, anything unknown).
int InterfaceRank(const std::string& sName) {
    if (sName == "wlan0" || sName == "en0") {
        return 0;
    }
    if (StartsWith(sName, "wlan")) {
        return 1;
    }
    const bool bAccessPoint = sName.size() > 2 && StartsWith(sName, "ap") && sName[2] >= '0' && sName[2] <= '9';
    if (bAccessPoint || StartsWith(sName, "swlan") || StartsWith(sName, "softap") || StartsWith(sName, "bridge")) {
        return 2;
    }
    return StartsWith(sName, "en") || StartsWith(sName, "eth") ? 3 : -1;
}

bool IsPrivate(uint32_t nAddress) {
    return nAddress >> 24 == 0x0A || nAddress >> 20 == 0xAC1 || nAddress >> 16 == 0xC0A8;
}

std::vector<Interface> ListInterfaces() {
    std::vector<Interface> aFound;
    ifaddrs* pList = nullptr;
    if (getifaddrs(&pList) != 0) {
        return aFound;
    }
    for (const ifaddrs* p = pList; p; p = p->ifa_next) {
        if (!p->ifa_addr || !p->ifa_netmask || p->ifa_addr->sa_family != AF_INET) {
            continue;
        }
        Interface tFound;
        sockaddr_in tAddress;
        tFound.sName = p->ifa_name;
        memcpy(&tAddress, p->ifa_addr, sizeof(tAddress));
        tFound.nAddress = ntohl(tAddress.sin_addr.s_addr);
        memcpy(&tAddress, p->ifa_netmask, sizeof(tAddress));
        tFound.nMask = ntohl(tAddress.sin_addr.s_addr);
        tFound.bUp = (p->ifa_flags & IFF_UP) && (p->ifa_flags & IFF_RUNNING);
        aFound.push_back(tFound);
    }
    freeifaddrs(pList);
    return aFound;
}

std::string AddressText(uint32_t nAddress) {
    const in_addr tAddress = {htonl(nAddress)};
    char szText[INET_ADDRSTRLEN] = "";
    inet_ntop(AF_INET, &tAddress, szText, sizeof(szText));
    return szText;
}

int Listen(uint32_t nAddress, int nPort) {
    int nFd = socket(AF_INET, SOCK_STREAM, 0);
    if (nFd < 0) {
        return -1;
    }
    const int nOn = 1;
    sockaddr_in tAddress = {};
    tAddress.sin_family = AF_INET;
    tAddress.sin_port = htons(static_cast<uint16_t>(nPort));
    tAddress.sin_addr.s_addr = htonl(nAddress);
    if (!SetUpFd(nFd) || setsockopt(nFd, SOL_SOCKET, SO_REUSEADDR, &nOn, sizeof(nOn)) != 0 ||
        bind(nFd, reinterpret_cast<sockaddr*>(&tAddress), sizeof(tAddress)) != 0 || listen(nFd, 16) != 0) {
        CloseFd(&nFd);
    }
    return nFd;
}

// ---- HTTP ----

const char* Reason(int nCode) {
    switch (nCode) {
        case 200: return "OK";
        case 400: return "Bad Request";
        case 401: return "Unauthorized";
        case 403: return "Forbidden";
        case 404: return "Not Found";
        case 405: return "Method Not Allowed";
        case 409: return "Conflict";
        case 411: return "Length Required";
        case 413: return "Content Too Large";
        case 417: return "Expectation Failed";
        case 422: return "Unprocessable Content";
        case 429: return "Too Many Requests";
        case 431: return "Request Header Fields Too Large";
        case 501: return "Not Implemented";
        case 505: return "HTTP Version Not Supported";
        case 507: return "Insufficient Storage";
        default: return "Internal Server Error";
    }
}

bool SameWord(const std::string& s, const char* szLower) {
    if (s.size() != strlen(szLower)) {
        return false;
    }
    for (size_t i = 0; i < s.size(); i++) {
        const char c = s[i] >= 'A' && s[i] <= 'Z' ? static_cast<char>(s[i] + 32) : s[i];
        if (c != szLower[i]) {
            return false;
        }
    }
    return true;
}

bool IsTokenChar(char c) {
    return (c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
           (c && strchr("!#$%&'*+-.^_`|~", c));
}

// The value of one header the server reads; each may come once.
bool TakeOnce(bool* pbHas, std::string* psTo, const std::string& sValue) {
    if (*pbHas) {
        return false;
    }
    *pbHas = true;
    *psTo = sValue;
    return true;
}

// The game of a query that ends in "g=<id>", which is taken off it; empty when it has none. False: it is no id.
bool TakeGame(std::string* psQuery, std::string* psId) {
    const size_t nAnd = psQuery->rfind('&');
    const size_t nAt = nAnd == std::string::npos ? 0 : nAnd + 1;
    psId->clear();
    if (psQuery->compare(nAt, 2, "g=") != 0) {
        return true;
    }
    *psId = psQuery->substr(nAt + 2);
    psQuery->resize(nAnd == std::string::npos ? 0 : nAnd);
    return IsModId(*psId);
}

// The two values of "a=1&b=2", in either order. Nothing is decoded: no value that is valid needs an escape.
bool ReadQuery(const std::string& sQuery, char cFirst, std::string* psFirst, char cSecond, std::string* psSecond) {
    const size_t nAnd = sQuery.find('&');
    if (nAnd == std::string::npos || nAnd < 3 || sQuery.size() - nAnd < 4) {
        return false;
    }
    std::string sOne = sQuery.substr(0, nAnd), sTwo = sQuery.substr(nAnd + 1);
    if (sOne[0] == cSecond) {
        sOne.swap(sTwo);
    }
    if (sOne[0] != cFirst || sOne[1] != '=' || sTwo[0] != cSecond || sTwo[1] != '=') {
        return false;
    }
    *psFirst = sOne.substr(2);
    *psSecond = sTwo.substr(2);
    return true;
}

enum class Route { Page, Pin, Status, Task, Begin, Chunk, ModBegin, ModChunk, Characters, Backup, Character, Restore,
                   Kept, KeptDelete, Aside, AsideDelete, Copy, CopyFile };
struct RouteInfo {
    const char* szPath;
    Route eRoute;
    bool bPost;
    bool bNeedsToken;
    int64_t nMaxBody;
};
const RouteInfo kRoutes[] = {
    {"/", Route::Page, false, false, 0},
    {"/api/pin", Route::Pin, true, false, kMaxSmallBody},
    {"/api/status", Route::Status, false, true, 0},
    {"/api/task", Route::Task, true, true, 0},
    {"/api/begin", Route::Begin, true, true, kMaxSmallBody},
    {"/api/chunk", Route::Chunk, true, true, kMaxChunk},
    {"/api/mod/begin", Route::ModBegin, true, true, kMaxModList},
    {"/api/mod/chunk", Route::ModChunk, true, true, kMaxChunk},
    {"/api/characters", Route::Characters, false, true, 0},
    {"/api/backup", Route::Backup, false, true, 0},
    {"/api/character", Route::Character, true, true, kMaxCharacterBody},
    {"/api/restore", Route::Restore, true, true, kMaxBackup},
#if D2_WIFI_PLAY
    {"/api/kept", Route::Kept, false, true, 0},
    {"/api/kept/delete", Route::KeptDelete, true, true, 0},
    {"/api/aside", Route::Aside, true, true, 0},
    {"/api/aside/delete", Route::AsideDelete, true, true, 0},
    {"/api/copy", Route::Copy, true, true, 0},
    {"/api/copy/file", Route::CopyFile, false, true, 0},
#endif
};

// Whose body may take as long as it keeps coming.
bool IsSlow(Route e) { return e == Route::Character || e == Route::Restore; }

const char* StateName(State eState) {
    switch (eState) {
        case State::Copying: return "copying";
        case State::Missing: return "missing";
        case State::Ready: return "ready";
        case State::NoSpace: return "nospace";
        case State::BadFile: return "badfile";
        case State::ForeignPatch: return "foreignpatch";
        case State::ModWaiting: return "modwaiting";
        case State::ModCopying: return "modcopying";
        case State::ModFound: return "modfound";
        case State::ModWindows: return "modwindows";
        case State::ModNotYet: return "modnotyet";
        case State::ModNone: return "modnone";
        default: return "waiting";
    }
}

std::string JsonWords(const Words& t) {
    return "\"title\":" + Json(t.sTitle) + ",\"text\":" + Json(t.sText) + ",\"note\":" + Json(t.sNote);
}

// The part of a file's name that every system takes, without what could end the header it goes into.
std::string PlainName(std::string s) {
    for (char& c : s) {
        const bool bLetter = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z');
        c = bLetter || (c >= '0' && c <= '9') || c == ' ' || c == '-' ? c : '_';
    }
    return s;
}

struct Answer {
    int nCode = 200;
    std::string sBody;
    const char* szType = "application/json";
    std::string sHeaders = {};
};

struct Connection {
    enum class Phase { Head, Body, File, Discard, Write, Linger };

    int nFd = -1;
    uint32_t nPeer = 0;
    Phase ePhase = Phase::Head;
    bool bFirst = true;  // no request has been answered yet
    int64_t nDeadlineMs = 0;
    int64_t nSession = 0;  // the session of the last request's token; 0: none
    std::string sIn;       // came in and is not used yet
    Request tRequest;
    const RouteInfo* ptRoute = nullptr;
    std::string sBody;
    int64_t nBodyLeft = 0;
    int nFile = -1;  // Phase::File
    PartWriter tPart;
    Answer tLater;  // Phase::Discard: the answer after the rest of the body
    std::string sOut;
    size_t nOut = 0;
    bool bClose = false;  // after sOut

    ~Connection() { CloseFd(&nFd); }
};

}  // namespace

const Interface* PickInterface(const std::vector<Interface>& aInterfaces, uint32_t nCurrent) {
    const Interface* ptBest = nullptr;
    for (const Interface& tOne : aInterfaces) {
        const int nRank = InterfaceRank(tOne.sName);
        if (!tOne.bUp || nRank < 0 || !IsPrivate(tOne.nAddress)) {
            continue;
        }
        if (nCurrent != 0 && tOne.nAddress == nCurrent) {
            return &tOne;
        }
        if (!ptBest || nRank < InterfaceRank(ptBest->sName)) {
            ptBest = &tOne;
        }
    }
    return ptBest;
}

bool InSubnet(uint32_t nPeer, uint32_t nAddress, uint32_t nMask) { return ((nPeer ^ nAddress) & nMask) == 0; }

int HeadLength(const char* pData, size_t nSize) {
    // A method first: what is no HTTP at all, a browser trying https for one, is not waited for.
    if (nSize > 0 && !(pData[0] >= 'A' && pData[0] <= 'Z')) {
        return -1;
    }
    size_t nLine = 0;
    for (size_t i = 0; i < nSize; i++) {
        if (pData[i] != '\n') {
            continue;
        }
        if (i == nLine || pData[i - 1] != '\r') {
            return -1;
        }
        if (i == nLine + 1) {
            return static_cast<int>(i + 1);
        }
        nLine = i + 1;
    }
    return 0;
}

int ParseRequest(const char* pData, size_t nHead, Request* ptRequest) {
    const std::string sHead(pData, nHead);
    size_t nEnd = sHead.find("\r\n");
    if (nEnd == std::string::npos) {
        return 400;
    }
    const std::string sLine = sHead.substr(0, nEnd);
    const size_t nTarget = sLine.find(' ') + 1;
    const size_t nVersion = nTarget ? sLine.find(' ', nTarget) + 1 : 0;
    if (!nVersion || nVersion == nTarget + 1 || sLine[nTarget] != '/') {
        return 400;
    }
    const std::string sMethod = sLine.substr(0, nTarget - 1);
    const std::string sTarget = sLine.substr(nTarget, nVersion - 1 - nTarget);
    if (!std::all_of(sMethod.begin(), sMethod.end(), IsTokenChar) ||
        !std::all_of(sTarget.begin(), sTarget.end(), [](char c) { return c > 0x20 && c < 0x7F && c != '#'; })) {
        return 400;
    }
    if (sLine.compare(nVersion, std::string::npos, "HTTP/1.1") != 0) {
        return StartsWith(sLine.substr(nVersion), "HTTP/") ? 505 : 400;
    }
    if (sMethod != "GET" && sMethod != "POST") {
        return 405;
    }
    ptRequest->bPost = sMethod == "POST";
    const size_t nQuery = sTarget.find('?');
    ptRequest->sPath = sTarget.substr(0, nQuery);
    ptRequest->sQuery = nQuery == std::string::npos ? "" : sTarget.substr(nQuery + 1);

    bool bHasHost = false;
    std::string sLength;
    for (size_t nAt = nEnd + 2;; nAt = nEnd + 2) {
        nEnd = sHead.find("\r\n", nAt);
        if (nEnd == std::string::npos) {
            return 400;
        }
        if (nEnd == nAt) {
            break;
        }
        const size_t nColon = sHead.find(':', nAt);
        if (nColon == std::string::npos || nColon >= nEnd || nColon == nAt) {
            return 400;
        }
        const std::string sName = sHead.substr(nAt, nColon - nAt);
        size_t nFrom = nColon + 1, nTo = nEnd;
        while (nFrom < nTo && (sHead[nFrom] == ' ' || sHead[nFrom] == '\t')) {
            nFrom++;
        }
        while (nTo > nFrom && (sHead[nTo - 1] == ' ' || sHead[nTo - 1] == '\t')) {
            nTo--;
        }
        const std::string sValue = sHead.substr(nFrom, nTo - nFrom);
        // A space in the name is a header folded over two lines, or one that two servers would read differently.
        if (!std::all_of(sName.begin(), sName.end(), IsTokenChar) ||
            std::any_of(sValue.begin(), sValue.end(),
                        [](char c) { return (c >= 0 && c < 0x20 && c != '\t') || c == 0x7F; })) {
            return 400;
        }
        bool bOk = true;
        if (SameWord(sName, "host")) {
            bOk = TakeOnce(&bHasHost, &ptRequest->sHost, sValue);
        } else if (SameWord(sName, "content-length")) {
            bOk = TakeOnce(&ptRequest->bHasLength, &sLength, sValue);
        } else if (SameWord(sName, "origin")) {
            bOk = TakeOnce(&ptRequest->bHasOrigin, &ptRequest->sOrigin, sValue);
        } else if (SameWord(sName, "sec-fetch-site")) {
            bOk = TakeOnce(&ptRequest->bHasSite, &ptRequest->sSite, sValue);
        } else if (SameWord(sName, "x-d2p-token")) {
            bOk = TakeOnce(&ptRequest->bHasToken, &ptRequest->sToken, sValue);
        } else if (SameWord(sName, "transfer-encoding")) {
            return 501;
        } else if (SameWord(sName, "expect")) {
            if (!SameWord(sValue, "100-continue")) {
                return 417;
            }
            ptRequest->bExpect = true;
        } else if (SameWord(sName, "connection") && !SameWord(sValue, "keep-alive")) {
            ptRequest->bKeepAlive = false;
        }
        if (!bOk) {
            return 400;
        }
    }
    if (!bHasHost || (ptRequest->bHasLength && !ParseNumber(sLength, &ptRequest->nLength))) {
        return 400;
    }
    if (!ptRequest->bPost && ptRequest->nLength != 0) {
        return 400;
    }
    return ptRequest->bPost && !ptRequest->bHasLength ? 411 : 0;
}

// ---- the server ----

#if D2_WIFI_PLAY
namespace {

// False: it can't be read now, with errno. One that is not there has none.
bool NamesIn(const std::string& sFolder, std::vector<std::string>* pas) {
    DIR* pDir = opendir(sFolder.c_str());
    if (!pDir) {
        return errno == ENOENT;
    }
    errno = 0;
    while (const dirent* p = readdir(pDir)) {
        pas->push_back(p->d_name);
        errno = 0;
    }
    const int nError = errno;
    closedir(pDir);
    errno = nError;
    return nError == 0;
}

// The Save folders of all games, sorted, so that no game runs while files are touched that belong to no single one. Never waits.
class AllLocks {
public:
    explicit AllLocks(const Config& tConfig) {
        std::vector<std::pair<std::string, std::string>> aFolders = {{tConfig.sSaveDir, ""}};
        if (!tConfig.sSharedDir.empty()) {
            const ModPlace tPlace = {tConfig.sDataDir, tConfig.sSharedDir};
            for (const std::string& sRoot : {tPlace.sDataDir, tPlace.sSharedDir}) {
                if (const int nError = LookAt(sRoot + "/Mods")) {
                    m_aFailed.emplace_back(kSomeMod, nError);  // ListGames would leave out what can't be read
                }
            }
            for (const GameInfo& t : ListGames(tPlace)) {
                if (!t.sId.empty()) {
                    aFolders.emplace_back(GameSaveDir(tPlace, t.sId), t.sId);
                }
            }
        }
        std::sort(aFolders.begin(), aFolders.end());
        for (const auto& [sFolder, sGame] : aFolders) {
            m_asSeen.push_back(sGame);
            struct stat tStat;
            if (stat(sFolder.c_str(), &tStat) != 0 && errno == ENOENT) {
                continue;  // a Lock would make it
            }
            auto pLock = std::make_unique<StashFile::Lock>(sFolder, sGame);
            if (pLock->IsHeld()) {
                m_aLocks.push_back(std::move(pLock));
                continue;
            }
            m_aFailed.emplace_back(sGame, pLock->Error() ? pLock->Error() : EIO);
            if (m_aFailed.back().second == EWOULDBLOCK) {
                m_bOpen = true;
                m_aLocks.clear();
                return;
            }
        }
    }
    bool AreHeld() const { return m_aFailed.empty(); }
    int Error() const { return m_bOpen ? EWOULDBLOCK : AreHeld() ? 0 : m_aFailed.front().second; }
    // For what changes this one game's files alone: 0, or why not. A broken folder of another game is no reason, a game that runs is.
    int ErrorFor(const std::string& sGame) const {
        const std::string sWhich = std::find(m_asSeen.begin(), m_asSeen.end(), sGame) == m_asSeen.end() ? kSomeMod : sGame;
        const auto it = std::find_if(m_aFailed.begin(), m_aFailed.end(), [&](const auto& t) { return t.first == sWhich; });
        return m_bOpen ? EWOULDBLOCK : it == m_aFailed.end() ? 0 : it->second;
    }

private:
    static constexpr const char* kSomeMod = "/";  // no game's id
    static int LookAt(const std::string& sMods) {
        std::vector<std::string> as;
        if (!NamesIn(sMods, &as)) {
            return errno;
        }
        for (const std::string& s : as) {
            struct stat tStat;
            if (stat((sMods + "/" + s).c_str(), &tStat) != 0 && errno != ENOENT) {
                return errno;
            }
        }
        return 0;
    }

    std::vector<std::unique_ptr<StashFile::Lock>> m_aLocks;
    std::vector<std::pair<std::string, int>> m_aFailed;
    std::vector<std::string> m_asSeen;
    bool m_bOpen = false;
};

// What the player has to know before these characters are replaced.
std::vector<std::string> NewerElsewhere(const AllLocks& tAll, const RequestedGame& tGame, const std::vector<std::string>& asNames, bool bStash) {
    using namespace Win32Posix::Wifi;
    std::vector<std::string> as;
    if (!tGame.sId.empty() && tGame.tLabel.sPatchSha.empty()) {
        return as;  // such a mod has no Wi-Fi games, and "" stands for Diablo II
    }
    std::vector<NoteInfo> aNotes;
    const bool bAll = tAll.AreHeld() && LookAtNotes(tGame.tLabel.sPatchSha, &aNotes) == NotesState::Read;
    for (const NoteInfo& t : aNotes) {
        if ((bStash && t.bStash) || std::any_of(asNames.begin(), asNames.end(), [&](const std::string& s) { return strcasecmp(s.c_str(), t.sCharacter.c_str()) == 0; })) {
            const std::string s = NoteText(t.sHost, t.sCharacter, t.bStash);
            if (std::find(as.begin(), as.end(), s) == as.end()) {
                as.push_back(s);
            }
        }
    }
    if (!bAll) {
        as.push_back(kNotesUnread);
    }
    return as;
}
std::string OneText(const std::vector<std::string>& as) {
    std::string sText;
    for (const std::string& s : as) {
        sText += (sText.empty() ? "" : " ") + s;
    }
    return sText;
}

// "WifiFrame[-<game>]-Aside-<seconds>[-<n>].d2pframe", as FrameFile names what it puts aside.
bool IsAsideName(const std::string& s, std::string* psGame, int64_t* pnSince) {
    static const std::string sStart = "WifiFrame", sMark = "-Aside-", sEnd = ".d2pframe";
    const size_t nMark = s.rfind(sMark);
    if (s.compare(0, sStart.size(), sStart) != 0 || nMark == std::string::npos || nMark < sStart.size() || s.size() < nMark + sMark.size() + sEnd.size() ||
        s.compare(s.size() - sEnd.size(), std::string::npos, sEnd) != 0) {
        return false;
    }
    *psGame = nMark > sStart.size() ? s.substr(sStart.size() + 1, nMark - sStart.size() - 1) : "";
    *pnSince = atoll(s.c_str() + nMark + sMark.size());
    return true;
}

// "WifiFrame[-<game>].d2pframe": the file with what is kept for guests of that game.
bool IsFrameName(const std::string& s, std::string* psGame) {
    static const std::string sStart = "WifiFrame-", sEnd = ".d2pframe";
    if (s == "WifiFrame.d2pframe") {
        psGame->clear();
        return true;
    }
    if (s.size() <= sStart.size() + sEnd.size() || s.compare(0, sStart.size(), sStart) != 0 || s.compare(s.size() - sEnd.size(), std::string::npos, sEnd) != 0 ||
        s.find("-Aside-") != std::string::npos) {
        return false;
    }
    *psGame = s.substr(sStart.size(), s.size() - sStart.size() - sEnd.size());
    return IsModId(*psGame);
}

}  // namespace

std::string NewerElsewhereText(const ModPlace& tPlace, const std::string& sId, const std::string& sName) {
    Config tConfig;
    tConfig.sDataDir = tPlace.sDataDir;
    tConfig.sSharedDir = tPlace.sSharedDir;
    tConfig.sSaveDir = GameSaveDir(tPlace, "");
    tConfig.sBackupDir = GameBackupDir(tPlace, "");
    const std::lock_guard<std::mutex> tGuard(g_tDataFolder);
    RequestedGame tGame;
    if (!FindGame(tConfig, sId, &tGame)) {
        return kNotesUnread;
    }
    return OneText(NewerElsewhere(AllLocks(tConfig), tGame, {sName}, false));
}
#endif

struct Server::Impl {
    using Phase = Connection::Phase;

    // Shared with the callers' threads, under tLock.
    std::mutex tLock;
    Status tStatus;
    bool bRunning = false;     // from Start to Stop, also when the server's thread has ended by itself
    bool bStop = false;
    bool bCancel = false;
    bool bSendAgain = false;
    bool bNewTask = false;
    Task eNewTask = Task::Game;
    bool bForeground = true;
    int64_t nBackgroundMs = 0;

    int aWake[2] = {-1, -1};   // written to under tLock while bRunning; closed when the server's thread is gone
    std::thread tThread;       // only for Start and Stop
    Config tConfig;

    // All below belongs to the server's thread, and to Start before there is one.
    int64_t nNow = 0;
    PinGate tPin;
    std::string sToken;
    int64_t nSession = 0;
    int64_t nLastSessionMs = 0;  // the session's last request or byte
    bool bLocked = false;

    int nListener = -1;
    bool bPauseAccept = false;
    uint32_t nAddress = 0;
    uint32_t nMask = 0;
    int nPort = 0;
    std::string sAuthority;  // "address:port"
    int64_t nNextLookMs = 0;
    std::vector<std::unique_ptr<Connection>> aConnections;  // the oldest first
    char aBuffer[kBufferSize];

    // One file as the PC declared it. A bad one stays until it is declared again, Cancel or SendAgain.
    struct Job {
        bool bDeclared = false;
        bool bDone = false;
        bool bBad = false;
        bool bUnsaved = false;  // bad because the phone could not write it
        // The patch: one that is not the original, or gave way to the phone's own, does not count as declared.
        bool bAsk = false;
        bool bKept = false;
        int64_t nSize = 0;
        int64_t nModifiedMs = 0;
        int64_t nGot = 0;
    };
    Task eTask = Task::Game;
    State eState = State::Waiting;
    Job aJobs[kFileCount];
    bool bBegun = false;      // chunks are welcome
    bool bFoundNone = false;  // the folder held none of the files
    bool bPartsHere = false;
    IncomingMod tIncoming;    // of ModFound
    ModVerdict tVerdict;      // of ModWindows, ModNotYet and ModNone
    std::string sGames = "[]";  // GamesJson
    int nCurrent = -1;
    int64_t nNeed = 0;
    int64_t nFree = 0;
    int64_t nLastNewsMs = 0;  // the PC's last begin or piece of a file
    int64_t nLastFileMs = 0;  // its last piece of a file
    bool aHave[kFileCount] = {};
    int64_t aHaveSize[kFileCount] = {};

    ~Impl() { CloseWake(); }

    void CloseWake() {
        CloseFd(&aWake[0]);
        CloseFd(&aWake[1]);
    }

    int64_t Now() const { return tConfig.pfnNowMs ? tConfig.pfnNowMs() : ClockMs(); }
    int64_t Free() const {
        return tConfig.pfnFreeBytes ? tConfig.pfnFreeBytes(tConfig.sDataDir) : FreeBytes(tConfig.sDataDir);
    }

    ModPlace Place() const { return {tConfig.sDataDir, tConfig.sSharedDir}; }
    bool IsMod() const { return eTask == Task::AddMod; }
    // Where the files of the task go.
    std::string FilesDir() const { return IsMod() ? IncomingDir(Place()) : tConfig.sDataDir; }
    // Around each step that writes there: the phone adds or drops a mod on another thread.
    std::unique_lock<std::mutex> Hold() const {
        return IsMod() ? std::unique_lock<std::mutex>(g_tDataFolder) : std::unique_lock<std::mutex>();
    }

    void Wake() {
        const char c = 0;
        ssize_t nPut;
        do {
            nPut = write(aWake[1], &c, 1);
        } while (nPut < 0 && errno == EINTR);
    }

    // ---- the files ----

    void LookAtFiles() {
        bPartsHere = false;
        for (int i = 0; i < kFileCount; i++) {
            aHaveSize[i] = 0;
            aHave[i] = CheckFile(tConfig.sDataDir, i, &aHaveSize[i]) == FileState::Whole;
            Part tPart;
            bPartsHere = bPartsHere || (FindPart(tConfig.sDataDir, i, &tPart) && tPart.nHave > 0);
        }
    }

    bool HaveAll() const {
        for (int i = 0; i < kFileCount; i++) {
            if (!kFiles[i].bOptional && !aHave[i]) {
                return false;
            }
        }
        return true;
    }

    std::vector<int> BadFiles() const {
        std::vector<int> aFiles;
        for (int i = 0; i < kFileCount; i++) {
            if (aJobs[i].bBad) {
                aFiles.push_back(i);
            }
        }
        return aFiles;
    }

    std::vector<int> MissingFiles() const {
        std::vector<int> aFiles;
        for (int i = 0; i < kFileCount; i++) {
            if (!kFiles[i].bOptional && !aHave[i] && !aJobs[i].bBad && !aJobs[i].bAsk) {
                aFiles.push_back(i);
            }
        }
        return aFiles;
    }

    int64_t StillToCome() const {
        int64_t nBytes = 0;
        for (const Job& tJob : aJobs) {
            nBytes += tJob.bDeclared && !tJob.bDone && !tJob.bBad ? tJob.nSize - tJob.nGot : 0;
        }
        return nBytes;
    }

    // When no file is still to come: which of the final states it is.
    void Settle() {
        for (int i = 0; i < kFileCount; i++) {
            const Job& tJob = aJobs[i];
            if (tJob.bDeclared && !tJob.bDone && !tJob.bBad) {
                return;
            }
        }
        if (IsMod()) {
            return SettleMod();
        }
        LookAtFiles();
        eState = !BadFiles().empty()       ? State::BadFile
                 : aJobs[kPatchFile].bAsk  ? State::ForeignPatch
                 : !MissingFiles().empty() ? State::Missing
                                           : State::Ready;
        if (eState == State::Ready) {
            DropUndeclaredParts();
        }
    }

    void SettleMod() {
        if (!BadFiles().empty()) {
            eState = State::BadFile;
            return;
        }
        ModResult eResult;
        {
            const auto tHold = Hold();
            eResult = FinishIncoming(Place());
        }
        if (eResult == ModResult::Ok && LookAtIncoming(Place(), &tIncoming) == Incoming::Found) {
            eState = State::ModFound;
        } else if (eResult == ModResult::NothingLeft) {
            tVerdict = ModVerdict();
            eState = State::ModNone;
        } else if (eResult == ModResult::Full) {
            NoSpace(kSpareSpace, Free());
        } else {
            FailMod();
        }
    }

    // All of it came, and .new is not whole: what is not there has to come again, or else the phone could not write it.
    void FailMod() {
        bool bGone = false;
        for (int nPass = 0; nPass < 2 && !bGone; nPass++) {
            for (int i = 0; i < kFileCount; i++) {
                Job& tJob = aJobs[i];
                const bool bThere = nPass == 0 && CheckFile(FilesDir(), i) == FileState::Whole;
                if ((tJob.bDeclared || tJob.bKept) && !bThere) {
                    tJob.bBad = bGone = true;
                    tJob.bDone = false;
                    tJob.bUnsaved = nPass > 0;
                }
            }
        }
        eState = State::BadFile;
    }

    void DropUndeclaredParts() {
        const auto tHold = Hold();
        for (int i = 0; i < kFileCount; i++) {
            if (!aJobs[i].bDeclared && !aJobs[i].bAsk) {
                DropPart(FilesDir(), i);
            }
        }
    }

    void ForgetJobs() {
        for (Job& tJob : aJobs) {
            tJob = Job();
        }
        nCurrent = -1;
        bBegun = false;
        bFoundNone = false;
    }

    void BackToWaiting() {
        ForgetJobs();
        eState = State::Waiting;
        if (IsMod()) {
            const Incoming eIncoming = LookAtIncoming(Place(), &tIncoming);
            const bool bFound = eIncoming == Incoming::Found || eIncoming == Incoming::Adding;
            eState = bFound ? State::ModFound : State::ModWaiting;
        }
        LookAtFiles();
    }

    bool IsWriting() const {
        return std::any_of(aConnections.begin(), aConnections.end(), [](const std::unique_ptr<Connection>& p) {
            return p->nFd >= 0 && p->ePhase == Phase::File;
        });
    }

    // False while a file is being written.
    bool ChangeTask(Task eNew) {
        const bool bCan = eNew == Task::Game || !tConfig.sSharedDir.empty();
        if (eNew == eTask || !bCan || IsWriting()) {
            return eNew == eTask;
        }
        eTask = eNew;
        BackToWaiting();
        return true;
    }

    Answer SwitchTask(const std::string& sQuery) {
        if (sQuery != "t=mod" && sQuery != "t=game") {
            return {400, JsonError("request")};
        }
        const Task eNew = sQuery == "t=mod" ? Task::AddMod : Task::Game;
        if (eNew == Task::AddMod && tConfig.sSharedDir.empty()) {
            return {409, JsonError("task")};
        }
        if (!ChangeTask(eNew)) {
            return {409, JsonError("busy")};
        }
        sGames = GamesJson(tConfig);
        return {200, std::string("{\"task\":\"") + (IsMod() ? "mod" : "game") + "\"}"};
    }

    Answer NoSpace(int64_t nNeeded, int64_t nLeft) {
        eState = State::NoSpace;
        bBegun = false;
        nNeed = nNeeded;
        nFree = std::max<int64_t>(nLeft, 0);
        LookAtFiles();
        return {507,
                "{\"error\":\"space\",\"need\":" + std::to_string(nNeed) + ",\"free\":" + std::to_string(nFree) + "}"};
    }

    Answer BadChunk(int nFile, bool bUnsaved) {
        Job& tJob = aJobs[nFile];
        tJob.bBad = true;
        tJob.bUnsaved = bUnsaved;
        tJob.nGot = tJob.nSize;
        Settle();
        return bUnsaved ? Answer{500, JsonError("write")} : Answer{422, JsonError("bad")};
    }

    void SetAside(Job& tJob, bool bAsk) {
        tJob.bDeclared = false;
        tJob.bAsk = bAsk;
        tJob.bKept = !bAsk;
    }

    // Decides for one declared file where to go on, and says so. sPath: a mod's file, as JSON.
    std::string BeginFile(int nFile, const std::string& sPath = "") {
        Job& tJob = aJobs[nFile];
        const std::string sName =
            (sPath.empty() ? "{" : "{\"path\":" + sPath + ",") + "\"name\":" + Json(kFiles[nFile].szName);
        FilePlan tPlan;
        {
            const auto tHold = Hold();
            tPlan = PlanFile(FilesDir(), nFile, tJob.nSize, tJob.nModifiedMs, IsMod());
        }
        if (tPlan.eDo == FilePlan::Do::Ask || tPlan.eDo == FilePlan::Do::Keep) {
            SetAside(tJob, tPlan.eDo == FilePlan::Do::Ask);
            return sName + ",\"skip\":true," + (tJob.bAsk ? "\"foreign\":true}" : "\"kept\":true}");
        }
        if (tPlan.eDo == FilePlan::Do::Copy) {
            tJob.nGot = tPlan.nOffset;
            return sName + ",\"skip\":false,\"offset\":" + std::to_string(tJob.nGot) +
                   ",\"tail\":" + std::to_string(tPlan.nTail) + ",\"crc\":" + std::to_string(tPlan.nCrc) + "}";
        }
        tJob.bDone = tPlan.eDo == FilePlan::Do::Skip;
        tJob.bBad = !tJob.bDone;
        tJob.bUnsaved = tPlan.eDo == FilePlan::Do::Unsaved;
        tJob.nSize = tPlan.eDo == FilePlan::Do::Bad ? 0 : tJob.nSize;
        tJob.nGot = tJob.nSize;
        return sName + ",\"skip\":true}";
    }

    static bool ParseBegin(const std::string& sBody, Job (&aNew)[kFileCount]) {
        for (size_t nAt = 0; nAt < sBody.size();) {
            const size_t nEnd = std::min(sBody.find('\n', nAt), sBody.size());
            const std::string sLine = sBody.substr(nAt, nEnd - nAt);
            nAt = nEnd + 1;
            const size_t nSize = sLine.find(' ') + 1;
            const size_t nModified = nSize ? sLine.find(' ', nSize) + 1 : 0;
            if (!nModified) {
                return false;
            }
            const int nFile = FindFile(sLine.substr(0, nSize - 1));
            if (nFile < 0 || aNew[nFile].bDeclared) {
                return false;
            }
            Job& tJob = aNew[nFile];
            // A file from before 1970 has a negative time.
            const bool bNegative = nModified < sLine.size() && sLine[nModified] == '-';
            tJob.bDeclared = true;
            if (!ParseNumber(sLine.substr(nSize, nModified - 1 - nSize), &tJob.nSize) ||
                !ParseNumber(sLine.substr(nModified + (bNegative ? 1 : 0)), &tJob.nModifiedMs)) {
                return false;
            }
            tJob.nModifiedMs = bNegative ? -tJob.nModifiedMs : tJob.nModifiedMs;
        }
        return true;
    }

    Answer Begin(const std::string& sQuery, const std::string& sBody) {
        Job aNew[kFileCount];
        if (!sQuery.empty() || !ParseBegin(sBody, aNew)) {
            return {400, JsonError("request")};
        }
        if (IsMod()) {
            return {409, JsonError("task")};
        }
        // An upload still open is one whose connection broke without a word: the PC would not begin again otherwise.
        CloseUploads(-1);
        LookAtFiles();
        nLastNewsMs = nNow;
        nCurrent = -1;
        bFoundNone = sBody.empty();
        std::string sFiles;
        for (int i = 0; i < kFileCount; i++) {
            if (!aNew[i].bDeclared) {
                aJobs[i] = aJobs[i].bBad ? aJobs[i] : Job();
                aJobs[i].bDeclared = false;
                continue;
            }
            aJobs[i] = aNew[i];
            sFiles += (sFiles.empty() ? "" : ",") + BeginFile(i);
            if (aJobs[i].bDeclared && !aJobs[i].bDone && !aJobs[i].bBad) {
                nCurrent = nCurrent < 0 ? i : nCurrent;
            }
        }
        Answer tFull;
        if (!HasRoom(&tFull)) {
            return tFull;
        }
        StartCopying(State::Copying);
        return {200, "{\"files\":[" + sFiles + "]}"};
    }

    // False: *ptFull is the answer.
    bool HasRoom(Answer* ptFull) {
        const int64_t nComing = StillToCome();
        int64_t nLeft = nComing ? Free() : -1;
        if (nLeft >= 0 && nLeft < nComing + kSpareSpace) {
            DropUndeclaredParts();
            nLeft = Free();
        }
        // The player can't free the room of a half-copied mod in any other way.
        if (!IsMod() && !tConfig.sSharedDir.empty() && nLeft >= 0 && nLeft < nComing + kSpareSpace) {
            const std::lock_guard<std::mutex> tGuard(g_tDataFolder);
            DropComing(Place());
            nLeft = Free();
        }
        if (nLeft >= 0 && nLeft < nComing + kSpareSpace) {
            *ptFull = NoSpace(nComing + kSpareSpace, nLeft);
            return false;
        }
        return true;
    }

    void StartCopying(State eCopying) {
        eState = eCopying;
        bBegun = true;
        Settle();
    }

    // ---- a mod ----

    // A round has to ask for something that the page has not said yet; else it would go on for ever.
    static bool AsksForNew(const ModSource& tSource, const std::vector<int>& aSame, const ModVerdict& tNew) {
        if (tNew.eDo == ModVerdict::Do::ReadIni) {
            return tNew.nIni != tSource.nIni;
        }
        const auto In = [](const std::vector<int>& a, int n) { return std::find(a.begin(), a.end(), n) != a.end(); };
        return std::any_of(tNew.aCompare.begin(), tNew.aCompare.end(), [&](const ModVerdict::Tail& t) {
            return !In(aSame, t.nEntry) && !In(tSource.aDifferent, t.nEntry);
        });
    }

    // The patch that came as the original, and was not, is on the phone already: it goes over instead of coming again.
    void MovePatchToMod() {
        const Job& tJob = aJobs[kPatchFile];
        const std::string sFrom = tConfig.sDataDir + "/" + kFiles[kPatchFile].szFile + kPartSuffix;
        const std::string sTo = FilesDir() + "/" + kFiles[kPatchFile].szFile + kPartSuffix;
        Part tPart;
        if (!tJob.bDeclared || !FindPart(tConfig.sDataDir, kPatchFile, &tPart) || tPart.nSize != tJob.nSize ||
            tPart.nModifiedMs != tJob.nModifiedMs || tPart.nHave != tPart.nSize || tPart.nSynced != tPart.nSize ||
            CheckFile(FilesDir(), kPatchFile) == FileState::Whole || KindOfPatch(sFrom) != PatchKind::Foreign) {
            return;
        }
        // A break in between leaves two halves, and neither counts as a part.
        if (rename((sFrom + ".info").c_str(), (sTo + ".info").c_str()) != 0 ||
            rename(sFrom.c_str(), sTo.c_str()) != 0) {
            DropPart(FilesDir(), kPatchFile);
        }
    }

    Answer BeginMod(const std::string& sBody) {
        ModSource tSource;
        std::vector<int> aSame;
        if (!IsMod()) {
            return {409, JsonError("task")};
        }
        if (!ParseModList(sBody, &tSource, &aSame)) {
            return {400, JsonError("request")};
        }
        const ModVerdict tNew = JudgeMod(tSource, aSame, LookAtOriginals(tConfig.sDataDir));
        nLastNewsMs = nNow;
        const std::string sAsk = ModAskJson(tSource, tNew);
        if (!sAsk.empty()) {
            return AsksForNew(tSource, aSame, tNew) ? Answer{200, sAsk} : Answer{400, JsonError("request")};
        }
        // As in Begin: an upload still open is one that broke.
        CloseUploads(-1);
        ForgetJobs();
        if (tNew.eDo != ModVerdict::Do::Take) {
            tVerdict = tNew;
            eState = tNew.eDo == ModVerdict::Do::Windows  ? State::ModWindows
                     : tNew.eDo == ModVerdict::Do::NotYet ? State::ModNotYet
                                                          : State::ModNone;
            return ModAnswer("");
        }
        return TakeMod(tSource, tNew);
    }

    Answer TakeMod(const ModSource& tSource, const ModVerdict& tNew) {
        IncomingMod tMod;
        tMod.tNotes = tNew.tNotes;
        int64_t nAll = 0;
        for (const ModVerdict::File& t : tNew.aTake) {
            const ModFile& tFile = tSource.aFiles[static_cast<size_t>(t.nEntry)];
            tMod.aFiles.push_back({t.nFile, tFile.nSize, tFile.nModifiedMs});
            aJobs[t.nFile].bDeclared = true;
            aJobs[t.nFile].nSize = tFile.nSize;
            aJobs[t.nFile].nModifiedMs = tFile.nModifiedMs;
            nAll += std::min(tFile.nSize, kMaxFileSize);
        }
        LookAtFiles();
        ModResult eResult;
        {
            const auto tHold = Hold();
            eResult = StartIncoming(Place(), tMod);
            if (eResult == ModResult::Ok) {
                MovePatchToMod();
            }
        }
        if (eResult == ModResult::Full) {
            return NoSpace(nAll + kSpareSpace, Free());
        }
        if (eResult != ModResult::Ok) {
            BackToWaiting();
            return eResult == ModResult::NotThere ? Answer{409, JsonError("busy")} : Answer{500, JsonError("write")};
        }
        std::string sFiles;
        for (const ModVerdict::File& t : tNew.aTake) {
            sFiles += (sFiles.empty() ? "" : ",") +
                      BeginFile(t.nFile, Json(tSource.aFiles[static_cast<size_t>(t.nEntry)].sPath));
            const Job& tJob = aJobs[t.nFile];
            nCurrent = nCurrent < 0 && tJob.bDeclared && !tJob.bDone && !tJob.bBad ? t.nFile : nCurrent;
        }
        Answer tFull;
        if (!HasRoom(&tFull)) {
            return tFull;
        }
        StartCopying(State::ModCopying);
        return ModAnswer(",\"files\":[" + sFiles + "]");
    }

    Answer ModAnswer(const std::string& sFiles) const {
        return {200, std::string("{\"state\":\"") + StateName(eState) + "\"," + JsonWords(PageStatus()) + sFiles + "}"};
    }

    // ---- the answers ----

    // The words for the page, where they are not the phone's.
    Status PageStatus() const {
        Status tNow = MakeStatus();
        if (tNow.eState == State::ForeignPatch) {
            SayForeignPatch(&tNow);
        } else if (tNow.eState == State::ModFound) {
            tNow.sNote += (tNow.sNote.empty() ? "" : "\n") + std::string(kNameOnPhone);
        }
        return tNow;
    }

    std::string StatusJson() {
        const Status tNow = PageStatus();
        const bool bCopying = eState == State::Copying || eState == State::ModCopying;
        std::string sFiles;
        for (int i = 0; i < kFileCount; i++) {
            sFiles += std::string(i ? "," : "") + "{\"name\":" + Json(kFiles[i].szName) +
                      ",\"label\":" + Json(kFiles[i].szLabel) +
                      ",\"optional\":" + (kFiles[i].bOptional ? "true" : "false") +
                      ",\"have\":" + (aHave[i] ? "true" : "false") + ",\"size\":" + std::to_string(aHaveSize[i]) + "}";
        }
        const bool bFinal = !IsMod() && (eState == State::Missing || eState == State::BadFile);
        return std::string("{\"state\":\"") + StateName(eState) + "\"," + JsonWords(tNow) + ",\"task\":\"" +
               (IsMod() ? "mod" : "game") + "\",\"games\":" + sGames + ",\"files\":[" + sFiles +
               "],\"current\":" + Json(bCopying && nCurrent >= 0 ? kFiles[nCurrent].szName : "") +
               ",\"done\":" + std::to_string(tNow.nDone) + ",\"count\":" + std::to_string(tNow.nCount) +
               ",\"bytes\":" + std::to_string(tNow.nBytes) + ",\"totalBytes\":" + std::to_string(tNow.nTotalBytes) +
               ",\"missing\":" + JsonNames(bFinal ? MissingFiles() : std::vector<int>()) +
               ",\"bad\":" + JsonNames(BadFiles()) + "}";
    }

    Answer Page() {
        const std::string sNonce = RandomHex();
        if (sNonce.empty()) {
            return {500, JsonError("random")};
        }
        std::string sPage = kPage;
        const std::string sMark = "@NONCE@";
        for (size_t nAt = 0; (nAt = sPage.find(sMark, nAt)) != std::string::npos; nAt += sNonce.size()) {
            sPage.replace(nAt, sMark.size(), sNonce);
        }
        return {200, sPage, "text/html; charset=utf-8",
                "Content-Security-Policy: default-src 'none'; script-src 'nonce-" + sNonce + "'; style-src 'nonce-" +
                    sNonce +
                    "'; connect-src 'self'; img-src data:; base-uri 'none'; form-action 'none'; "
                    "frame-ancestors 'none'\r\n"};
    }

    // Wrong PINs from others must not end a copy: while a session is in use they only close /api/pin.
    void LockIfDue() {
        const bool bInUse = nSession != 0 && nNow - nLastSessionMs < kSessionMs;
        if (tPin.Locked() && !bInUse) {
            bLocked = true;
            CloseFd(&nListener);
        }
    }

    void NoteSession(const Connection& tConn) {
        if (tConn.nSession != 0 && tConn.nSession == nSession) {
            nLastSessionMs = nNow;
        }
    }

    Answer TryPin(uint32_t nPeer, const std::string& sBody) {
        if (sBody.size() != 6 || !IsDigits(sBody)) {
            return {400, JsonError("request")};
        }
        int64_t nWait;
        const PinGate::Result eResult = tPin.Try(nPeer, sBody, nNow, &nWait);
        if (eResult == PinGate::Result::Locked) {
            return {429, JsonError("locked")};
        }
        const std::string sWait = ",\"wait\":" + std::to_string(nWait) + "}";
        if (eResult == PinGate::Result::Early) {
            return {429, "{\"error\":\"wait\"" + sWait};
        }
        if (eResult != PinGate::Result::Right) {
            LockIfDue();
            return {403, "{\"error\":\"pin\"" + sWait};
        }
        const std::string sNew = RandomHex();
        if (sNew.empty()) {
            return {500, JsonError("random")};
        }
        sToken = sNew;
        nSession++;
        nLastSessionMs = nNow;
        CancelUploads({401, JsonError("token")});
        return {200, "{\"token\":" + Json(sToken) + "}"};
    }

    // The game of a request, whose query keeps what is not the game. False: *ptAnswer says why.
    bool GameOf(std::string* psQuery, RequestedGame* ptGame, Answer* ptAnswer, std::string* psId = nullptr) const {
        std::string sOwn;
        std::string& sId = psId ? *psId : sOwn;
        if (!TakeGame(psQuery, &sId) || !FindGame(tConfig, sId, ptGame)) {
            *ptAnswer = {404, JsonError("game")};
            return false;
        }
        return true;
    }

    Answer Characters(std::string sQuery) {
        RequestedGame tGame;
        Answer tAnswer;
        if (!GameOf(&sQuery, &tGame, &tAnswer)) {
            return tAnswer;
        }
        const OpenSaves tSaves(tGame.sSaveDir, tGame.sId);
        std::string sList;
        bool bRead = false;
        const std::vector<Character> aCharacters = ListCharacters(tGame.sSaveDir, tGame.tLimits, &bRead);
        const int nFiles = CountCharacters(tGame.sSaveDir);
        if ((!bRead || nFiles < 0) && tSaves.IsWhole()) {
            return {500, JsonError("read")};
        }
        for (const Character& tOne : aCharacters) {
            sList += (sList.empty() ? "" : ",") + ("{\"name\":" + Json(tOne.sName)) +
                     ",\"class\":" + Json(tOne.sClass) + ",\"level\":" + std::to_string(tOne.nLevel) +
                     ",\"hardcore\":" + (tOne.bHardcore ? "true" : "false") +
                     ",\"modified\":" + std::to_string(tOne.nModifiedMs) + Field("note", PcSizeText(tOne.nSize)) + "}";
        }
        const std::string sFiles = std::to_string(std::max(0, nFiles));
        return {200, "{\"characters\":[" + sList + "],\"files\":" + sFiles +
                         (HasStash(tGame.sSaveDir) ? ",\"stash\":true" : "") + Field("problem", UnfinishedText(tSaves)) + "}"};
    }

    // ,"key":"text", or nothing for an empty text.
    static std::string Field(const char* szKey, const std::string& sText) {
        return sText.empty() ? "" : std::string(",\"") + szKey + "\":" + Json(sText);
    }
    static std::string JsonList(const std::vector<std::string>& as) {
        std::string s;
        for (const std::string& sOne : as) {
            s += (s.empty() ? "" : ",") + Json(sOne);
        }
        return "[" + s + "]";
    }
    static Answer Unfinished(int nError) { return {409, "{\"error\":\"unfinished\"" + Field("text", UnfinishedText(nError)) + "}"}; }
    static Answer Unfinished(const OpenSaves& tSaves) {
        return {409, "{\"error\":\"unfinished\"" + Field("text", UnfinishedText(tSaves)) + "}"};
    }

    static bool IsGameOpen(const OpenSaves& tSaves) {
        return tSaves.Lock() && !tSaves.Lock()->IsHeld() && tSaves.Lock()->Error() == EWOULDBLOCK;
    }

    Answer Backup(std::string sQuery) {
        RequestedGame tGame;
        Answer tAnswer;
        if (!GameOf(&sQuery, &tGame, &tAnswer)) {
            return tAnswer;
        }
        std::string sOnly;
        if (!sQuery.empty()) {
            sOnly = sQuery.compare(0, 2, "n=") == 0 ? sQuery.substr(2) : "";
            if (!IsCharacterName(sOnly)) {
                return {400, JsonError("request")};
            }
        }
        const OpenSaves tSaves(tGame.sSaveDir, tGame.sId);
        if (!sOnly.empty()) {
            bool bRead = false;
            const std::vector<Character> aThere = ListCharacters(tGame.sSaveDir, tGame.tLimits, &bRead);
            if (!bRead) {
                return {500, JsonError("backup")};
            }
            const auto it = std::find_if(aThere.begin(), aThere.end(), [&](const Character& t) { return t.sName == sOnly; });
            if (it == aThere.end()) {
                return {404, JsonError("character")};
            }
            // Else the zip could have an older one, and not say so. A game that is open has its newest one in its memory anyway.
            if (!tSaves.IsWhole(it->bHardcore ? StashFile::Kind::Hardcore : StashFile::Kind::Softcore) && !IsGameOpen(tSaves)) {
                return {409, "{\"error\":\"unfinished\"" + Field("text", MayBeOlderText(sOnly, tSaves)) + "}"};
            }
        } else if (!tSaves.IsWhole()) {
            return Unfinished(tSaves);
        }
        std::vector<std::string> asTwice;
        if (!MakeBackup(tGame.sSaveDir, kMaxBackup, &tAnswer.sBody, &tGame.tLabel, sOnly, &asTwice)) {
            if (!asTwice.empty()) {
                return {409, "{\"error\":\"twice\"" + Field("text", TwiceText(asTwice)) + "}"};
            }
            return {500, JsonError("backup")};
        }
        tAnswer.szType = "application/zip";
        tAnswer.sHeaders = "Content-Disposition: attachment; filename=\"" + PlainName(tGame.tLabel.sGame) + " " +
                           (sOnly.empty() ? "characters" : sOnly) + ".zip\"\r\n" +
                           (sOnly.empty() && !CountStash(tSaves).bRead ? "X-D2P-Stash: damaged\r\n" : "");
        return tAnswer;
    }

    Answer Restore(std::string sQuery, const std::string& sBody) {
        RequestedGame tGame;
        Answer tAnswer;
        if (!GameOf(&sQuery, &tGame, &tAnswer)) {
            return tAnswer;
        }
        if (sQuery != "r=0" && sQuery != "r=1") {
            return {400, JsonError("request")};
        }
        if (!tGame.bHasLimits) {
            return PlayFirst();
        }
        const bool bDo = sQuery == "r=1";
        const std::lock_guard<std::mutex> tGuard(g_tDataFolder);
#if D2_WIFI_PLAY
        const AllLocks tAll(tConfig);
        if (const int nError = tAll.ErrorFor(tGame.sId)) {
            return Unfinished(nError);
        }
#endif
        const OpenSaves tSaves(tGame.sSaveDir, tGame.sId, bDo);
        if (!tSaves.IsWhole()) {
            return Unfinished(tSaves);
        }
        PhoneSetup::Backup tBackup;
        const BackupFault eFault = CheckBackup(sBody, tGame, &tBackup);
        if (eFault != BackupFault::None && eFault != BackupFault::NoStash) {
            const bool bCharacters = eFault != BackupFault::Broken && eFault != BackupFault::NoCharacters;
            return {422, "{\"error\":\"backup\"" + Field("text", BackupFaultText(eFault, tGame.tLabel.sGame)) +
                             ",\"characters\":" + (bCharacters ? "true}" : "false}")};
        }
        Beside tBeside;
        if (!LookBeside(tGame.sSaveDir, tBackup, &tBeside)) {
            return {500, "{\"error\":\"read\"" + Field("text", RestoreResultText(RestoreResult::Failed, tBackup, tBeside)) + "}"};
        }
        bool bStash = false;
        for (size_t i = 0; i < 2; i++) {
            bStash = bStash || tBackup.aeStash[i] == StashThen::File || (tBackup.aeStash[i] == StashThen::None && tBeside.abStash[i]);
        }
        if (!bStash) {
            return {200, "{\"nothing\":true}"};
        }
        if (!tBeside.asSeveral.empty()) {
            return {422, "{\"error\":\"backup\"" + Field("text", SeveralText(tBeside.asSeveral)) + ",\"characters\":true}"};
        }
        if (!bDo) {
            RestoreWords t = AskRestore(tBackup, tBeside, time(nullptr));
#if D2_WIFI_PLAY
            for (const std::string& s : NewerElsewhere(tAll, tGame, tBackup.asNames, true)) {
                t.asNotes.push_back(s);
            }
            SayDeath(tBackup.aFiles, tGame.sSaveDir, &t.asNotes);
#endif
            return {200, "{\"whole\":" + Json(t.sWhole) + ",\"only\":" + Json(t.sOnly) + ",\"notes\":" + JsonList(t.asNotes) + "}"};
        }
        return Restored(RestoreIntoGame(Place(), tGame, tSaves, tBackup), tBackup, tBeside);
    }

    Answer Restored(RestoreResult eResult, const PhoneSetup::Backup& tBackup, const Beside& tBeside) {
        const std::string sText = Field("text", RestoreResultText(eResult, tBackup, tBeside)) + "}";
        switch (eResult) {
            case RestoreResult::Done:
            case RestoreResult::Later: sGames = GamesJson(tConfig); return {200, "{" + sText.substr(1)};
            case RestoreResult::NoSpace: return {507, "{\"error\":\"space\"" + sText};
            case RestoreResult::Failed: break;
        }
        return {500, "{\"error\":\"write\"" + sText};
    }

    static Answer PlayFirst() { return {409, std::string("{\"error\":\"playfirst\",\"text\":") + Json(kPlayModFirst) + "}"}; }

    // The files in the body of /api/character: false when it is not what the protocol says.
    static bool ParseCharacter(const std::string& sBody, std::vector<SaveFile>* paFiles) {
        static const char* const kTypes[] = {"d2s", "key", "map", "ma0", "ma1", "ma2", "ma3"};
        std::vector<int64_t> aSizes;
        size_t nAt = 0;
        for (;;) {
            const size_t nEnd = sBody.find('\n', nAt);
            if (nEnd == std::string::npos) {
                return false;
            }
            const std::string sLine = sBody.substr(nAt, nEnd - nAt);
            nAt = nEnd + 1;
            if (sLine.empty()) {
                break;
            }
            const std::string sType = sLine.substr(0, 3);
            const bool bKnown =
                std::any_of(std::begin(kTypes), std::end(kTypes), [&](const char* sz) { return sType == sz; });
            const bool bTwice =
                std::any_of(paFiles->begin(), paFiles->end(), [&](const SaveFile& t) { return t.sType == sType; });
            int64_t nSize;
            if (!bKnown || bTwice || sLine.size() < 5 || sLine[3] != ' ' || !ParseNumber(sLine.substr(4), &nSize)) {
                return false;
            }
            paFiles->push_back({sType, ""});
            aSizes.push_back(nSize);
        }
        for (size_t i = 0; i < aSizes.size(); i++) {
            if (aSizes[i] > static_cast<int64_t>(sBody.size() - nAt)) {
                return false;
            }
            (*paFiles)[i].sData = sBody.substr(nAt, static_cast<size_t>(aSizes[i]));
            nAt += static_cast<size_t>(aSizes[i]);
        }
        return nAt == sBody.size();
    }

#if D2_WIFI_PLAY
    // Bits of the status: 4 hardcore, 8 died. 0 for what is no save.
    static uint32_t StatusOf(const std::string& s) {
        const auto At = [&](size_t n) { return static_cast<uint8_t>(s[n]); };
        return s.size() < 0x28 ? 0 : At(5) || At(6) || At(7) || At(4) >= 0x5C ? At(0x24) : At(0x18);  // where ReadSaveHeader has it
    }
    // Said before these files take the place of what is there: hardcore characters that died since, may have, or are dead in them.
    static void SayDeath(const std::vector<std::pair<std::string, std::string>>& aFiles, const std::string& sSaveDir, std::vector<std::string>* pasNotes) {
        std::vector<std::string> asHere, asAlive, asDead, asUnknown;
        (void)NamesIn(sSaveDir, &asHere);
        for (const auto& [sFile, sData] : aFiles) {
            std::string sName, sType;
            const uint32_t nStatus = StatusOf(sData);
            if (!SplitSaveName(sFile, &sName, &sType) || sType != "d2s" || !(nStatus & 4)) {
                continue;
            }
            if (nStatus & 8) {
                asDead.push_back(sName);
                continue;
            }
            uint32_t nHere = 0;
            for (const std::string& s : asHere) {
                std::string sThere;
                nHere |= strcasecmp(s.c_str(), sFile.c_str()) == 0 && ReadWhole(sSaveDir + "/" + s, &sThere) ? StatusOf(sThere) : 0;
            }
            if ((nHere & 12) == 12) {
                asAlive.push_back(sName);
            } else if (!(nHere & 4)) {
                asUnknown.push_back(sName);
            }
        }
        if (!asAlive.empty()) {
            pasNotes->push_back(AliveAgainText(asAlive));
        }
        if (!asUnknown.empty()) {
            pasNotes->push_back(MayHaveDiedText(asUnknown));
        }
        if (!asDead.empty()) {
            pasNotes->push_back(DeadInItText(asDead));
        }
    }

#endif
    Answer AskReplace(const RequestedGame& tGame, const std::string& sName, const std::vector<SaveFile>& aFiles) const {
#if D2_WIFI_PLAY
        const std::lock_guard<std::mutex> tGuard(g_tDataFolder);
        const AllLocks tAll(tConfig);
        if (const int nError = tAll.ErrorFor(tGame.sId)) {
            return Unfinished(nError);
        }
        std::vector<std::string> asNotes = NewerElsewhere(tAll, tGame, {sName}, false);
        for (const SaveFile& t : aFiles) {
            SayDeath({{sName + "." + t.sType, t.sData}}, tGame.sSaveDir, &asNotes);
        }
        return {409, "{\"error\":\"exists\"" + Field("text", OneText(asNotes)) + "}"};
#else
        (void)tGame;
        (void)sName;
        (void)aFiles;
        return {409, JsonError("exists")};
#endif
    }

    Answer Import(std::string sQuery, const std::string& sBody) {
        RequestedGame tGame;
        Answer tAnswer;
        std::string sId;
        if (!GameOf(&sQuery, &tGame, &tAnswer, &sId)) {
            return tAnswer;
        }
        std::string sName, sReplace;
        std::vector<SaveFile> aFiles;
        if (!ReadQuery(sQuery, 'n', &sName, 'r', &sReplace) || (sReplace != "0" && sReplace != "1") ||
            !ParseCharacter(sBody, &aFiles)) {
            return {400, JsonError("request")};
        }
        if (!IsCharacterName(sName)) {
            return {422, JsonError("badsave")};
        }
        if (!tGame.bHasLimits) {
            return PlayFirst();
        }
        const std::string sSeveral = SeveralText(SeveralHere(tGame.sSaveDir, sName));
        if (!sSeveral.empty()) {
            return {409, "{\"error\":\"several\"" + Field("text", sSeveral) + "}"};
        }
        ImportResult eResult;
        if (sId.empty()) {
            eResult = ImportCharacter(tGame.sSaveDir, tGame.sBackupDir, sName, aFiles, sReplace == "1", tGame.tLimits);
        } else {
            const std::lock_guard<std::mutex> tGuard(g_tDataFolder);
            eResult = ImportIntoGame(Place(), sId, sName, aFiles, sReplace == "1", tGame.tLimits);
        }
        if (eResult == ImportResult::NoSpace || eResult == ImportResult::Failed) {
            const OpenSaves tSaves(tGame.sSaveDir, tGame.sId);
            if (!tSaves.IsWhole()) {
                return Unfinished(tSaves);
            }
        }
        switch (eResult) {
            case ImportResult::Saved:
            case ImportResult::SavedAndKept:
                sGames = GamesJson(tConfig);
                return {200, "{\"saved\":" + Json(sName) + ",\"kept\":" +
                                 (eResult == ImportResult::SavedAndKept ? "true}" : "false}")};
            case ImportResult::Exists: return AskReplace(tGame, sName, aFiles);
            case ImportResult::BadSave: return {422, JsonError("badsave")};
            case ImportResult::NoSpace: return {507, JsonError("space")};
            case ImportResult::Failed: break;
        }
        return {500, JsonError("write")};
    }

#if D2_WIFI_PLAY
    // ---- saves of Wi-Fi games ----

    // The page gets numbers for these, never the ids or names of files.
    std::vector<std::pair<std::string, std::array<uint8_t, 16>>> aKeptIds;  // with the game
    std::vector<std::string> asAsideFiles;
    std::vector<std::pair<std::string, std::string>> aCopies;  // the game and the folder

    template <class T>
    static size_t NumberOf(std::vector<T>* pa, const T& t) {
        const auto it = std::find(pa->begin(), pa->end(), t);
        const size_t n = static_cast<size_t>(it - pa->begin());
        if (it == pa->end()) {
            pa->push_back(t);
        }
        return n + 1;
    }
    template <class T>
    static const T* ByNumber(const std::vector<T>& a, const std::string& s) {
        int64_t n;
        return ParseNumber(s, &n) && n >= 1 && n <= static_cast<int64_t>(a.size()) ? &a[static_cast<size_t>(n - 1)] : nullptr;
    }

    static Answer Gone() { return {404, std::string("{\"error\":\"gone\"") + Field("text", kKeptGone) + "}"}; }
    static Answer CantUse() { return {422, std::string("{\"error\":\"backup\"") + Field("text", kAsideUnread) + "}"}; }
    static Answer Stays() { return {500, std::string("{\"error\":\"write\"") + Field("text", kKeptStays) + "}"}; }

    static_assert(Win32Posix::Wifi::kCopiesKept == 3, "the page says so: copies-about");
    static_assert(Win32Posix::Wifi::kMostCopiesShown == 100, "kOlderCopies says so");
    static CopyFacts FactsOf(const Win32Posix::Wifi::PairCopy& t, const std::string& sGame) {
        CopyFacts tFacts;
        tFacts.sName = t.sName;
        tFacts.sGame = sGame;
        tFacts.bCharacter = t.bCharacter;
        tFacts.bStash = t.bStash;
        tFacts.bHardcore = t.bHardcore;
        tFacts.bWhole = t.eState == Win32Posix::Wifi::OnDisk::State::Whole;
        tFacts.nWhen = t.nWhen;
        return tFacts;
    }

    Answer Kept() {
        using namespace Win32Posix::Wifi;
        const std::lock_guard<std::mutex> tGuard(g_tDataFolder);
        const std::string sFolder = Device::PrivateFolder();
        std::vector<std::string> asFiles;
        const bool bFolder = NamesIn(sFolder, &asFiles);
        const AllLocks tAll(tConfig);
        std::vector<RequestedGame> aGames(1);
        (void)FindGame(tConfig, "", &aGames[0]);
        for (const GameInfo& t : tConfig.sSharedDir.empty() ? std::vector<GameInfo>() : ListGames(Place())) {
            RequestedGame tGame;
            if (!t.sId.empty() && FindGame(tConfig, t.sId, &tGame)) {
                aGames.push_back(std::move(tGame));
            }
        }
        const bool bCopies = std::any_of(aGames.begin(), aGames.end(), [](const RequestedGame& t) {
            std::vector<std::string> as;
            PairCopy tCopy;
            return !NamesIn(t.sBackupDir, &as) || std::any_of(as.begin(), as.end(), [&](const std::string& s) { return IsCopyName(s, &tCopy); });
        });
        const bool bSome = !bFolder || bCopies || std::any_of(asFiles.begin(), asFiles.end(), [](const std::string& s) { return StartsWith(s.c_str(), "WifiFrame"); });
        if (tAll.Error() == EWOULDBLOCK) {
            return {200, "{\"kept\":[],\"aside\":[],\"copies\":[]" + Field("problem", bSome ? KeptUnknownText(EWOULDBLOCK) : "") + "}"};
        }
        const auto GameName = [&](const std::string& sId) {
            RequestedGame tGame;
            return FindGame(tConfig, sId, &tGame) ? tGame.tLabel.sGame : sId;
        };
        const int64_t nTime = time(nullptr);
        std::string sKept, sAside;
        std::vector<Undelivered> aKept;
        bool bDamaged = false, bUnread = !bFolder || (!tAll.AreHeld() && bSome);
        for (const std::string& s : asFiles) {
            std::string sGame;
            if (!IsFrameName(s, &sGame) || tAll.ErrorFor(sGame)) {
                continue;  // reading may write into the file, so never without the game's lock
            }
            std::vector<Undelivered> a;
            const KeptState eState = ListUndelivered(&a, &sGame);
            bDamaged = bDamaged || eState == KeptState::Damaged;
            bUnread = bUnread || eState == KeptState::Unreadable;
            aKept.insert(aKept.end(), a.begin(), a.end());
        }
        for (const Undelivered& t : aKept) {
            sKept += (sKept.empty() ? "" : ",") + ("{\"id\":" + std::to_string(NumberOf(&aKeptIds, {t.sGame, t.aId}))) +
                     Field("text", KeptText(t.sCharacter, t.sOwner, GameName(t.sGame), t.nSince, nTime)) + Field("ask", AskDeleteKept(t.sCharacter, t.sOwner)) + "}";
        }
        const auto AddAside = [&](const std::string& sFile, const AsideWords& t) {
            sAside += (sAside.empty() ? "" : ",") + ("{\"id\":" + std::to_string(NumberOf(&asAsideFiles, sFile))) + Field("text", t.sText) +
                      Field("restore", t.sRestore) + Field("ask", t.sDelete) + "}";
        };
        std::vector<std::string> asListed;
        for (const FrameFile::Aside& t : FrameFile::ListAside(sFolder)) {
            Bundle tPair;
            if (!tAll.ErrorFor(t.sGame) && FrameFile::ReadAside(sFolder, t, &tPair)) {
                asListed.push_back(t.sFile);
                AddAside(t.sFile, SayAside(t.sCharacter, t.sGame.empty() ? "" : GameName(t.sGame), tPair.eStash == StashKind::Whole, t.nSince, nTime));
            }
        }
        for (const std::string& s : asFiles) {
            std::string sGame;
            int64_t nSince;
            if (IsAsideName(s, &sGame, &nSince) && !tAll.ErrorFor(sGame) && std::find(asListed.begin(), asListed.end(), s) == asListed.end()) {
                const OnDisk::State eState = FrameFile::Load(sFolder + "/" + s, sGame).eState;
                if (eState == OnDisk::State::Damaged) {
                    AddAside(s, SayDamagedAside(GameName(sGame), nSince, nTime));
                }
                bUnread = bUnread || (eState != OnDisk::State::Damaged && eState != OnDisk::State::Missing);
            }
        }
        std::vector<std::pair<std::string, PairCopy>> aFound;
        std::map<std::string, std::string> aNames;
        bool bOlder = false;
        for (const RequestedGame& tGame : aGames) {
            if (tAll.ErrorFor(tGame.sId)) {
                continue;  // bUnread already
            }
            bool bAll, bMore;
            for (PairCopy& t : ListCopies(tGame.sBackupDir, kMostCopiesShown, &bAll, &bMore)) {
                aFound.emplace_back(tGame.sId, std::move(t));
            }
            aNames[tGame.sId] = tGame.sId.empty() ? "" : tGame.tLabel.sGame;
            bUnread = bUnread || !bAll;
            bOlder = bOlder || bMore;
        }
        std::stable_sort(aFound.begin(), aFound.end(), [](const auto& a, const auto& b) { return a.second.nWhen > b.second.nWhen; });
        if (aFound.size() > kMostCopiesShown) {
            aFound.resize(kMostCopiesShown);
            bOlder = true;
        }
        std::string sCopies;
        for (const auto& [sGame, t] : aFound) {
            const CopyFacts tFacts = FactsOf(t, aNames[sGame]);
            const AsideWords tWords = SayCopy(tFacts);
            sCopies += (sCopies.empty() ? "" : ",") + ("{\"id\":" + std::to_string(NumberOf(&aCopies, {sGame, t.sFolder}))) + Field("text", tWords.sText) +
                       Field("restore", tWords.sRestore) + Field("file", tFacts.bWhole ? CopyFileName(tFacts) : "") + "}";
        }
        std::vector<std::string> asProblems;
        if (bDamaged) {
            asProblems.push_back(kKeptDamaged);
        }
        if (bUnread) {
            asProblems.push_back(KeptUnknownText(EIO));
        }
        return {200, "{\"kept\":[" + sKept + "],\"aside\":[" + sAside + "],\"copies\":[" + sCopies + "]" + Field("older", bOlder ? kOlderCopies : "") + Field("problem", OneText(asProblems)) + "}"};
    }

    Answer DeleteKept(const std::string& sQuery) {
        using namespace Win32Posix::Wifi;
        const auto* ptId = ByNumber(aKeptIds, sQuery.compare(0, 2, "k=") == 0 ? sQuery.substr(2) : "");
        if (!ptId) {
            return Gone();
        }
        const std::lock_guard<std::mutex> tGuard(g_tDataFolder);
        const AllLocks tAll(tConfig);
        if (const int nError = tAll.ErrorFor(ptId->first)) {
            return Unfinished(nError);
        }
        if (DeleteUndelivered(ptId->second, ptId->first)) {
            return {200, "{}"};
        }
        std::vector<Undelivered> a;
        const bool bRead = ListUndelivered(&a, &ptId->first) == KeptState::All;
        return !bRead || std::any_of(a.begin(), a.end(), [&](const Undelivered& t) { return t.aId == ptId->second; }) ? Stays() : Gone();
    }

    // False: it is not there any more, or can't be read.
    static bool FindAside(const std::string& sFolder, const std::string& sFile, Win32Posix::Wifi::FrameFile::Aside* pt) {
        const auto a = Win32Posix::Wifi::FrameFile::ListAside(sFolder);
        const auto it = std::find_if(a.begin(), a.end(), [&](const auto& t) { return t.sFile == sFile; });
        if (it != a.end()) {
            *pt = *it;
        }
        return it != a.end();
    }

    Answer DeleteAside(const std::string& sQuery) {
        using namespace Win32Posix::Wifi;
        const std::string* psFile = ByNumber(asAsideFiles, sQuery.compare(0, 2, "k=") == 0 ? sQuery.substr(2) : "");
        if (!psFile) {
            return Gone();
        }
        const std::lock_guard<std::mutex> tGuard(g_tDataFolder);
        const AllLocks tAll(tConfig);
        std::string sGame;
        int64_t nSince;
        (void)IsAsideName(*psFile, &sGame, &nSince);
        if (const int nError = tAll.ErrorFor(sGame)) {
            return Unfinished(nError);
        }
        const std::string sFolder = Device::PrivateFolder();
        struct stat tStat;
        if (lstat((sFolder + "/" + *psFile).c_str(), &tStat) != 0 && errno == ENOENT) {
            return Gone();
        }
        FrameFile::Aside tAside;
        tAside.sFile = *psFile;
        return FrameFile::DeleteAside(sFolder, tAside) ? Answer{200, "{}"} : Stays();
    }

    static bool WriteWhole(const std::string& sPath, const std::string& sData) {
        FILE* p = fopen(sPath.c_str(), "wbe");
        const bool bAll = p && fwrite(sData.data(), 1, sData.size(), p) == sData.size();
        const int nError = errno;
        const bool bClosed = p && fclose(p) == 0;
        errno = bAll ? errno : nError;
        return bAll && bClosed;
    }
    static bool ReadWhole(const std::string& sPath, std::string* ps) {
        FILE* p = fopen(sPath.c_str(), "rbe");
        char a[4096];
        ps->clear();
        for (size_t n; p && ps->size() <= static_cast<size_t>(kMaxCharacterBody) && (n = fread(a, 1, sizeof(a), p)) > 0;) {
            ps->append(a, n);
        }
        const bool bOk = p && !ferror(p) && ps->size() <= static_cast<size_t>(kMaxCharacterBody);
        const int nError = errno;
        if (p) {
            fclose(p);
        }
        errno = nError;
        return bOk;
    }
    // A folder for as long as a pair is made into a backup, so that it has to pass all of CheckBackup.
    struct CheckFolder {
        std::string sPath;
        bool bMade = false;
        explicit CheckFolder(const std::string& s) : sPath(s) {
            Remove();  // of a run that was killed
            bMade = mkdir(sPath.c_str(), 0700) == 0;
        }
        ~CheckFolder() { Remove(); }
        void Remove() const {
            std::vector<std::string> as;
            (void)NamesIn(sPath, &as);
            for (const std::string& s : as) {
                unlink((sPath + "/" + s).c_str());
            }
            rmdir(sPath.c_str());
        }
    };

    struct Pair {
        std::string sName;
        bool bHardcore = false;
        Win32Posix::Wifi::Bytes aCharacter, aStash;  // empty: there is none
        time_t nAsOf = 0;                            // 0: not said
    };
    // The pair as a backup of this game, with the small files that the character has now, but none that would have the backup refused. bSilent: one without a stash says nothing about
    // it, for a file that is restored some other day. 0, or the errno.
    static int BackupOf(const Pair& t, const RequestedGame& tGame, bool bSilent, std::string* psZip) {
        using namespace Win32Posix::Wifi;
        if (!IsCharacterName(t.sName)) {
            return EINVAL;
        }
        const CheckFolder tFolder(Device::PrivateFolder() + "/Aside check");
        const auto Text = [](const Bytes& a) { return std::string(a.begin(), a.end()); };
        std::vector<std::string> as;
        if (!tFolder.bMade || (!t.aCharacter.empty() && !WriteWhole(tFolder.sPath + "/" + t.sName + ".d2s", Text(t.aCharacter))) ||
            (!t.aStash.empty() && !WriteWhole(tFolder.sPath + "/" + kStashFiles[t.bHardcore], Text(t.aStash))) ||
            !NamesIn(tGame.sSaveDir, &as)) {
            return errno ? errno : EIO;
        }
        std::stable_partition(as.begin(), as.end(), [&](const std::string& s) { return s.compare(0, t.sName.size() + 1, t.sName + ".") == 0; });  // its own spelling first
        std::vector<std::string> asTypes;
        size_t nTotal = t.aCharacter.size();
        for (const std::string& s : as) {
            std::string sName, sType, sData;
            struct stat tStat;
            if (t.aCharacter.empty() || !SplitSaveName(s, &sName, &sType) || sType == "d2s" || strcasecmp(sName.c_str(), t.sName.c_str()) != 0 ||
                std::find(asTypes.begin(), asTypes.end(), sType) != asTypes.end()) {
                continue;
            }
            if (lstat((tGame.sSaveDir + "/" + s).c_str(), &tStat) != 0) {
                return errno;
            }
            if (!S_ISREG(tStat.st_mode) || tStat.st_size > kMaxCharacterBody - static_cast<int64_t>(nTotal)) {
                continue;
            }
            if (!ReadWhole(tGame.sSaveDir + "/" + s, &sData)) {
                return errno ? errno : EIO;
            }
            if (!SmallFileIsSafe(sType, sData, tGame.tLimits)) {
                continue;
            }
            if (!WriteWhole(tFolder.sPath + "/" + t.sName + "." + sType, sData)) {
                return errno ? errno : EIO;
            }
            asTypes.push_back(sType);
            nTotal += sData.size();
        }
        return MakeBackup(tFolder.sPath, kMaxBackup, psZip, &tGame.tLabel, bSilent && t.aStash.empty() ? t.sName : "", nullptr, t.nAsOf) ? 0 : EIO;
    }

    // Asks, or puts the pair in place of what is there now, by the restore that every backup has.
    Answer BringBack(const AllLocks& tAll, const std::string& sId, const Pair& tPair, bool bDo, const char* szAskDelete) {
        RequestedGame tGame;
        if (!FindGame(tConfig, sId, &tGame)) {
            if (!tAll.AreHeld()) {
                return Unfinished(tAll.Error());  // it may be there
            }
            return {409, std::string("{\"error\":\"game\"") + Field("text", kAsideNoGame) + "}"};
        }
        if (!tGame.bHasLimits) {
            return PlayFirst();
        }
        const OpenSaves tSaves(tGame.sSaveDir, tGame.sId, true);
        if (!tSaves.IsWhole()) {
            return Unfinished(tSaves);
        }
        PhoneSetup::Backup tBackup;
        Beside tBeside;
        std::string sZip;
        if (const int nError = BackupOf(tPair, tGame, false, &sZip)) {
            return Restored(nError == ENOSPC || nError == EDQUOT ? RestoreResult::NoSpace : RestoreResult::Failed, tBackup, tBeside);
        }
        if (CheckBackup(sZip, tGame, &tBackup) != BackupFault::None || tBackup.asNames.size() != (tPair.aCharacter.empty() ? 0 : 1)) {
            return CantUse();
        }
        for (StashThen& e : tBackup.aeStash) {
            e = e == StashThen::File ? e : StashThen::Unknown;  // the character alone says nothing about the stash
        }
        if (!LookBeside(tGame.sSaveDir, tBackup, &tBeside)) {
            return Restored(RestoreResult::Failed, tBackup, tBeside);
        }
        if (!tBeside.asSeveral.empty()) {
            return {409, "{\"error\":\"several\"" + Field("text", SeveralText(tBeside.asSeveral)) + "}"};
        }
        if (!bDo) {
            std::vector<std::string> asNotes = NewerElsewhere(tAll, tGame, tBackup.asNames, !tPair.aStash.empty());
            SayDeath(tBackup.aFiles, tGame.sSaveDir, &asNotes);
            return {200, "{\"notes\":" + JsonList(asNotes) + "}"};
        }
        const RestoreResult eResult = RestoreIntoGame(Place(), tGame, tSaves, tBackup);
        Answer t = Restored(eResult, tBackup, tBeside);
        if (eResult == RestoreResult::Done && szAskDelete) {
            t.sBody.insert(t.sBody.size() - 1, Field("delete", szAskDelete));
        }
        return t;
    }

    // The copy with this number, read while its game is closed. False: *ptAnswer says why not.
    bool FindCopy(const std::string& sNumber, const AllLocks& tAll, std::string* psGame, Pair* pt, Answer* ptAnswer) {
        using namespace Win32Posix::Wifi;
        const auto* ptCopy = ByNumber(aCopies, sNumber);
        if (!ptCopy) {
            *ptAnswer = Gone();
            return false;
        }
        if (const int nError = tAll.ErrorFor(ptCopy->first)) {
            *ptAnswer = Unfinished(nError);
            return false;
        }
        RequestedGame tGame;
        if (!FindGame(tConfig, ptCopy->first, &tGame)) {
            *ptAnswer = {409, std::string("{\"error\":\"game\"") + Field("text", kAsideNoGame) + "}"};
            return false;
        }
        PairCopy t = ReadCopy(tGame.sBackupDir, ptCopy->second);
        *psGame = ptCopy->first;
        *pt = {t.sName, t.bHardcore, std::move(t.aCharacter), std::move(t.aStash), t.nWhen};
        switch (t.eState) {
            case OnDisk::State::Whole: return true;
            case OnDisk::State::Missing: *ptAnswer = Gone(); break;
            case OnDisk::State::Damaged: *ptAnswer = CantUse(); break;
            default: *ptAnswer = {500, std::string("{\"error\":\"read\"") + Field("text", kAsideNotNow) + "}"};
        }
        return false;
    }

    Answer RestoreCopy(const std::string& sQuery) {
        std::string sNumber, sDo, sGame;
        if (!ReadQuery(sQuery, 'k', &sNumber, 'r', &sDo) || (sDo != "0" && sDo != "1")) {
            return {400, JsonError("request")};
        }
        const std::lock_guard<std::mutex> tGuard(g_tDataFolder);
        const AllLocks tAll(tConfig);
        Pair tPair;
        Answer tAnswer;
        return FindCopy(sNumber, tAll, &sGame, &tPair, &tAnswer) ? BringBack(tAll, sGame, tPair, sDo == "1", nullptr) : tAnswer;
    }

    Answer DownloadCopy(const std::string& sQuery) {
        const std::lock_guard<std::mutex> tGuard(g_tDataFolder);
        const AllLocks tAll(tConfig);
        std::string sGame;
        Pair tPair;
        Answer tAnswer;
        RequestedGame tGame;
        if (!FindCopy(sQuery.compare(0, 2, "k=") == 0 ? sQuery.substr(2) : "", tAll, &sGame, &tPair, &tAnswer) || !FindGame(tConfig, sGame, &tGame)) {
            return tAnswer;
        }
        if (const int nError = BackupOf(tPair, tGame, true, &tAnswer.sBody)) {
            return Restored(nError == ENOSPC || nError == EDQUOT ? RestoreResult::NoSpace : RestoreResult::Failed, {}, {});
        }
        tAnswer.nCode = 200;
        tAnswer.szType = "application/zip";
        return tAnswer;
    }

    Answer RestoreAside(const std::string& sQuery) {
        using namespace Win32Posix::Wifi;
        std::string sNumber, sDo;
        if (!ReadQuery(sQuery, 'k', &sNumber, 'r', &sDo) || (sDo != "0" && sDo != "1")) {
            return {400, JsonError("request")};
        }
        const std::string* psFile = ByNumber(asAsideFiles, sNumber);
        if (!psFile) {
            return Gone();
        }
        const std::lock_guard<std::mutex> tGuard(g_tDataFolder);
        const AllLocks tAll(tConfig);
        std::string sGame;
        int64_t nSince;
        (void)IsAsideName(*psFile, &sGame, &nSince);
        if (const int nError = tAll.ErrorFor(sGame)) {
            return Unfinished(nError);
        }
        const std::string sFolder = Device::PrivateFolder();
        FrameFile::Aside tAside;
        Bundle tPair;
        if (!FindAside(sFolder, *psFile, &tAside) || !FrameFile::ReadAside(sFolder, tAside, &tPair)) {
            switch (FrameFile::Load(sFolder + "/" + *psFile, sGame).eState) {
                case OnDisk::State::Missing: return Gone();
                case OnDisk::State::Damaged: return CantUse();
                default: return {500, std::string("{\"error\":\"read\"") + Field("text", kAsideNotNow) + "}"};
            }
        }
        return BringBack(tAll, tAside.sGame, {tAside.sCharacter, tAside.bHardcore, std::move(tPair.aCharacter), std::move(tPair.aStash)}, sDo == "1", kAskDeleteUsed);
    }
#endif

    Answer Handle(const Connection& tConn) {
        if (tConn.ptRoute->bNeedsToken && tConn.nSession != nSession) {
            return {401, JsonError("token")};
        }
        switch (tConn.ptRoute->eRoute) {
            case Route::Page: return Page();
            case Route::Pin: return TryPin(tConn.nPeer, tConn.sBody);
            case Route::Status: return {200, StatusJson()};
            case Route::Task: return SwitchTask(tConn.tRequest.sQuery);
            case Route::Begin: return Begin(tConn.tRequest.sQuery, tConn.sBody);
            case Route::ModBegin: return BeginMod(tConn.sBody);
            case Route::Characters: return Characters(tConn.tRequest.sQuery);
            case Route::Backup: return Backup(tConn.tRequest.sQuery);
            case Route::Character: return Import(tConn.tRequest.sQuery, tConn.sBody);
            case Route::Restore: return Restore(tConn.tRequest.sQuery, tConn.sBody);
#if D2_WIFI_PLAY
            case Route::Kept: return Kept();
            case Route::KeptDelete: return DeleteKept(tConn.tRequest.sQuery);
            case Route::Aside: return RestoreAside(tConn.tRequest.sQuery);
            case Route::AsideDelete: return DeleteAside(tConn.tRequest.sQuery);
            case Route::Copy: return RestoreCopy(tConn.tRequest.sQuery);
            case Route::CopyFile: return DownloadCopy(tConn.tRequest.sQuery);
#else
            case Route::Kept:
            case Route::KeptDelete:
            case Route::Aside:
            case Route::AsideDelete:
            case Route::Copy:
            case Route::CopyFile:
#endif
            case Route::Chunk:
            case Route::ModChunk: break;
        }
        return {500, JsonError("request")};
    }

    // ---- connections ----

    // Notes how far an upload came that ends here, so that a Wi-Fi too weak for a whole piece gets on all the same.
    void LeavePart(Connection& tConn) {
        if (tConn.tPart.IsOpen()) {
            const auto tHold = Hold();
            tConn.tPart.Sync();
            aJobs[tConn.nFile].nGot = tConn.tPart.Offset();
            tConn.tPart.Close();
        }
    }

    void Close(Connection& tConn) {
        LeavePart(tConn);
        CloseFd(&tConn.nFd);
    }

    void Reply(Connection& tConn, const Answer& tAnswer, bool bClose = false) {
        // The phone shows it before the PC hears of it: a new PIN above all.
        Publish(MakeStatus());
        tConn.bClose = bClose || !tConn.tRequest.bKeepAlive;
        tConn.sOut =
            "HTTP/1.1 " + std::to_string(tAnswer.nCode) + " " + Reason(tAnswer.nCode) +
            "\r\nContent-Type: " + tAnswer.szType + "\r\nContent-Length: " + std::to_string(tAnswer.sBody.size()) +
            "\r\nCache-Control: no-store\r\nX-Content-Type-Options: nosniff\r\nReferrer-Policy: no-referrer\r\n"
            "X-Frame-Options: DENY\r\nCross-Origin-Resource-Policy: same-origin\r\n" +
            tAnswer.sHeaders + (tConn.bClose ? "Connection: close\r\n\r\n" : "\r\n") + tAnswer.sBody;
        tConn.nOut = 0;
        tConn.ePhase = Phase::Write;
        tConn.nDeadlineMs = nNow + kIdleMs;
    }

    void Refuse(Connection& tConn, int nCode, const char* szWord) { Reply(tConn, {nCode, JsonError(szWord)}, true); }

    // The browser reads an answer only after it has sent its whole body, so the rest of that is taken first.
    void ReplyAfterBody(Connection& tConn, const Answer& tAnswer) {
        LeavePart(tConn);
        tConn.tLater = tAnswer;
        tConn.ePhase = Phase::Discard;
        tConn.nDeadlineMs = nNow + kIdleMs;
    }

    // Uploads of nFile, or all for -1, whose connection has been given up for a new one.
    void CloseUploads(int nFile) {
        for (auto& pConn : aConnections) {
            if (pConn->nFd >= 0 && pConn->ePhase == Phase::File && (nFile < 0 || pConn->nFile == nFile)) {
                Close(*pConn);
            }
        }
    }

    void CancelUploads(const Answer& tAnswer) {
        for (auto& pConn : aConnections) {
            if (pConn->nFd >= 0 && pConn->ePhase == Phase::File) {
                ReplyAfterBody(*pConn, tAnswer);
            }
        }
    }

    void StartRequest(Connection& tConn, size_t nHead) {
        Request& tRequest = tConn.tRequest;
        tRequest = Request();
        tConn.nSession = 0;
        tConn.sBody.clear();
        const int nError = ParseRequest(tConn.sIn.data(), nHead, &tRequest);
        tConn.sIn.erase(0, nHead);
        if (nError) {
            return Refuse(tConn, nError, "request");
        }
        // Another name for this address is a page of someone else's that had its name point here.
        if (tRequest.sHost != sAuthority) {
            return Refuse(tConn, 403, "host");
        }
        if (tRequest.bHasOrigin ? tRequest.sOrigin != "http://" + sAuthority : tRequest.bPost) {
            return Refuse(tConn, 403, "origin");
        }
        if (tRequest.bHasSite && tRequest.sSite != "same-origin" && tRequest.sSite != "none") {
            return Refuse(tConn, 403, "origin");
        }
        const RouteInfo* ptRoute = std::find_if(std::begin(kRoutes), std::end(kRoutes),
                                                [&](const RouteInfo& t) { return tRequest.sPath == t.szPath; });
        if (ptRoute == std::end(kRoutes)) {
            return Refuse(tConn, 404, "path");
        }
        if (ptRoute->bPost != tRequest.bPost) {
            return Refuse(tConn, 405, "request");
        }
        if (tRequest.nLength > ptRoute->nMaxBody) {
            if (ptRoute->eRoute != Route::ModBegin) {
                return Refuse(tConn, 413, "request");
            }
            const std::string sText = std::string(",\"text\":") + Json(kTooManyFiles) + "}";
            return Reply(tConn, {413, "{\"error\":\"toomany\"" + sText}, true);
        }
        if (ptRoute->bNeedsToken) {
            if (!SameSecret(tRequest.sToken, sToken)) {
                return Refuse(tConn, 401, "token");
            }
            tConn.nSession = nSession;
            NoteSession(tConn);
        }
        tConn.ptRoute = ptRoute;
        tConn.nBodyLeft = tRequest.nLength;
        tConn.ePhase = Phase::Body;
        // A character over a slow Wi-Fi takes longer than a line of text does.
        tConn.nDeadlineMs = nNow + (IsSlow(ptRoute->eRoute) ? kIdleMs : kRequestMs);
        if (tRequest.bExpect && tRequest.nLength > 0) {
            Send(tConn.nFd, "HTTP/1.1 100 Continue\r\n\r\n", 25);
        }
        if (ptRoute->eRoute == Route::Chunk || ptRoute->eRoute == Route::ModChunk) {
            StartChunk(tConn);
        }
    }

    void StartChunk(Connection& tConn) {
        std::string sFile, sOffset;
        int64_t nOffset;
        const int64_t nLength = tConn.nBodyLeft;
        if (!ReadQuery(tConn.tRequest.sQuery, 'f', &sFile, 'o', &sOffset) || !ParseNumber(sOffset, &nOffset) ||
            nLength < 1) {
            return Refuse(tConn, 400, "request");
        }
        const int nFile = FindFile(sFile);
        if (nFile < 0) {
            return Refuse(tConn, 400, "request");
        }
        if (IsMod() != (tConn.ptRoute->eRoute == Route::ModChunk)) {
            return ReplyAfterBody(tConn, {409, JsonError("task")});
        }
        Job& tJob = aJobs[nFile];
        if (!bBegun) {
            return ReplyAfterBody(tConn, {409, JsonError("cancelled")});
        }
        if (tJob.bBad) {
            return ReplyAfterBody(tConn, {422, JsonError("bad")});
        }
        if (tJob.bAsk) {
            return ReplyAfterBody(tConn, {409, JsonError("foreign")});
        }
        if (!tJob.bDeclared) {
            return Refuse(tConn, 400, "request");
        }
        CloseUploads(nFile);
        if (tJob.bDone || (nOffset != 0 && nOffset != tJob.nGot)) {
            return ReplyAfterBody(tConn, {409, "{\"error\":\"offset\",\"offset\":" + std::to_string(tJob.nGot) + "}"});
        }
        if (nOffset + nLength > tJob.nSize) {
            return Refuse(tConn, 400, "request");
        }
        const int64_t nLeft = Free();
        if (nLeft >= 0 && nLeft < nLength + kLeastSpace) {
            return FillUp(tConn, nLeft);
        }
        nCurrent = nFile;
        tConn.nFile = nFile;
        PartResult eResult;
        {
            const auto tHold = Hold();
            eResult = tConn.tPart.Open(FilesDir(), nFile, tJob.nSize, tJob.nModifiedMs, nOffset);
        }
        if (eResult != PartResult::Ok) {
            return EndUpload(tConn, eResult);
        }
        tJob.nGot = nOffset;
        nLastNewsMs = nLastFileMs = nNow;
        tConn.ePhase = Phase::File;
        tConn.nDeadlineMs = nNow + kIdleMs;
    }

    void FillUp(Connection& tConn, int64_t nLeft) {
        const Answer tAnswer = NoSpace(StillToCome() + kSpareSpace, nLeft);
        CancelUploads({409, JsonError("cancelled")});
        ReplyAfterBody(tConn, tAnswer);
    }

    // A write or the check at the end that went wrong.
    void EndUpload(Connection& tConn, PartResult eResult) {
        if (eResult == PartResult::Full) {
            LeavePart(tConn);
            return FillUp(tConn, Free());
        }
        tConn.tPart.Close();
        if (eResult == PartResult::Failed) {
            const auto tHold = Hold();
            DropPart(FilesDir(), tConn.nFile);
        }
        ReplyAfterBody(tConn, BadChunk(tConn.nFile, eResult != PartResult::Damaged));
    }

    void TakeBody(Connection& tConn, const char* pData, size_t nSize) {
        tConn.nBodyLeft -= static_cast<int64_t>(nSize);
        NoteSession(tConn);
        if (tConn.ePhase == Phase::Body) {
            tConn.sBody.append(pData, nSize);
            if (IsSlow(tConn.ptRoute->eRoute)) {
                tConn.nDeadlineMs = nNow + kIdleMs;
            }
            return;
        }
        tConn.nDeadlineMs = nNow + kIdleMs;
        if (tConn.ePhase == Phase::File) {
            PartResult eResult;
            {
                const auto tHold = Hold();
                eResult = tConn.tPart.Write(pData, nSize);
            }
            aJobs[tConn.nFile].nGot = tConn.tPart.Offset();
            nLastNewsMs = nLastFileMs = nNow;
            if (eResult != PartResult::Ok) {
                EndUpload(tConn, eResult);
            }
        }
    }

    void EndChunk(Connection& tConn) {
        Job& tJob = aJobs[tConn.nFile];
        const bool bDone = tJob.nGot == tJob.nSize;
        PartResult eSynced;
        {
            const auto tHold = Hold();
            eSynced = tConn.tPart.Sync();
        }
        tJob.nGot = tConn.tPart.Offset();
        if (eSynced != PartResult::Ok) {
            return EndUpload(tConn, eSynced);
        }
        tConn.tPart.Close();
        if (bDone) {
            PartResult eResult;
            {
                const auto tHold = Hold();
                eResult = FinishPart(FilesDir(), tConn.nFile, IsMod());
            }
            if (eResult == PartResult::Ask) {
                SetAside(tJob, true);
                Settle();
                return Reply(tConn, {409, JsonError("foreign")});
            }
            if (eResult == PartResult::Left) {
                SetAside(tJob, false);
            } else if (eResult != PartResult::Ok) {
                return EndUpload(tConn, eResult);
            } else {
                tJob.bDone = true;
                if (!IsMod()) {
                    aHave[tConn.nFile] = true;
                    aHaveSize[tConn.nFile] = tJob.nSize;
                }
            }
            Settle();
        }
        Reply(tConn,
              {200, "{\"offset\":" + std::to_string(tJob.nGot) + ",\"done\":" + (bDone ? "true" : "false") + "}"});
    }

    static ssize_t Send(int nFd, const char* pData, size_t nSize) {
        ssize_t nPut;
        do {
#if defined(MSG_NOSIGNAL)
            nPut = send(nFd, pData, nSize, MSG_NOSIGNAL);
#else
            nPut = send(nFd, pData, nSize, 0);
#endif
        } while (nPut < 0 && errno == EINTR);
        return nPut;
    }

    // Goes on with the connection as far as what has come in allows.
    void Step(Connection& tConn) {
        while (tConn.nFd >= 0) {
            if (tConn.ePhase == Phase::Head) {
                const int nHead = HeadLength(tConn.sIn.data(), tConn.sIn.size());
                if (nHead > 0) {
                    StartRequest(tConn, static_cast<size_t>(nHead));
                } else if (nHead < 0 || tConn.sIn.size() >= kMaxHead) {
                    tConn.tRequest = Request();
                    Refuse(tConn, nHead < 0 ? 400 : 431, "request");
                } else {
                    return;
                }
            } else if (tConn.ePhase == Phase::Write) {
                if (!Flush(tConn)) {
                    return;
                }
            } else if (tConn.ePhase == Phase::Linger) {
                tConn.sIn.clear();
                return;
            } else if (tConn.nBodyLeft > 0) {
                if (tConn.sIn.empty()) {
                    return;
                }
                const std::string sPiece = tConn.sIn.substr(
                    0, static_cast<size_t>(std::min<int64_t>(tConn.nBodyLeft, static_cast<int64_t>(tConn.sIn.size()))));
                tConn.sIn.erase(0, sPiece.size());
                TakeBody(tConn, sPiece.data(), sPiece.size());
            } else if (tConn.ePhase == Phase::Discard) {
                Reply(tConn, Answer(tConn.tLater));
            } else if (tConn.ePhase == Phase::File) {
                EndChunk(tConn);
            } else {
                Reply(tConn, Handle(tConn));
            }
        }
    }

    // True once all of the answer is out.
    bool Flush(Connection& tConn) {
        while (tConn.nOut < tConn.sOut.size()) {
            const ssize_t nPut = Send(tConn.nFd, tConn.sOut.data() + tConn.nOut, tConn.sOut.size() - tConn.nOut);
            if (nPut < 0) {
                if (errno != EAGAIN && errno != EWOULDBLOCK) {
                    Close(tConn);
                }
                return false;
            }
            tConn.nOut += static_cast<size_t>(nPut);
            NoteSession(tConn);
            tConn.nDeadlineMs = nNow + kIdleMs;
        }
        std::string().swap(tConn.sOut);
        tConn.bFirst = false;
        if (tConn.bClose) {
            // Closing with input unread would take the answer back; so read on until the other side has it.
            shutdown(tConn.nFd, SHUT_WR);
            tConn.ePhase = Phase::Linger;
            tConn.nBodyLeft = kMaxChunk + static_cast<int64_t>(kMaxHead);
            tConn.nDeadlineMs = nNow + kRequestMs;
        } else {
            tConn.ePhase = Phase::Head;
            tConn.nDeadlineMs = nNow + (tConn.sIn.empty() ? kIdleMs : kRequestMs);
        }
        return true;
    }

    void Receive(Connection& tConn) {
        // A few rounds, so that one fast upload does not keep the others waiting.
        for (int nRound = 0; nRound < 4 && tConn.nFd >= 0 && tConn.ePhase != Phase::Write; nRound++) {
            const bool bHead = tConn.ePhase == Phase::Head;
            const size_t nRoom =
                bHead ? kMaxHead - tConn.sIn.size()
                      : static_cast<size_t>(std::min<int64_t>(tConn.nBodyLeft, static_cast<int64_t>(kBufferSize)));
            const ssize_t nGot = recv(tConn.nFd, aBuffer, nRoom, 0);
            if (nGot < 0 && errno == EINTR) {
                continue;
            }
            if (nGot < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) {
                return;
            }
            if (nGot <= 0) {
                return Close(tConn);
            }
            if (bHead) {
                if (tConn.sIn.empty() && !tConn.bFirst) {
                    tConn.nDeadlineMs = nNow + kRequestMs;
                }
                tConn.sIn.append(aBuffer, static_cast<size_t>(nGot));
            } else if (tConn.ePhase == Phase::Linger) {
                tConn.nBodyLeft -= nGot;
                if (tConn.nBodyLeft <= 0) {
                    return Close(tConn);
                }
                continue;
            } else {
                TakeBody(tConn, aBuffer, static_cast<size_t>(nGot));
            }
            Step(tConn);
        }
    }

    // Closes the oldest connection without a valid token, of nPeer or (0) of anyone. An upload always has one.
    bool Evict(uint32_t nPeer) {
        for (auto& pConn : aConnections) {
            const bool bTrusted = pConn->nSession != 0 && pConn->nSession == nSession;
            if (pConn->nFd >= 0 && !bTrusted && (nPeer == 0 || pConn->nPeer == nPeer)) {
                Close(*pConn);
                return true;
            }
        }
        return false;
    }

    bool MakeRoom(uint32_t nPeer) {
        size_t nOpen = 0, nFromPeer = 0;
        for (const auto& pConn : aConnections) {
            nOpen += pConn->nFd >= 0;
            nFromPeer += pConn->nFd >= 0 && pConn->nPeer == nPeer;
        }
        if (nFromPeer >= kMaxPerPeer) {
            return Evict(nPeer);
        }
        return nOpen < kMaxConnections || Evict(0);
    }

    void Accept() {
        for (int i = 0; i < 16; i++) {
            sockaddr_in tFrom = {};
            socklen_t nFrom = sizeof(tFrom);
            int nFd = accept(nListener, reinterpret_cast<sockaddr*>(&tFrom), &nFrom);
            if (nFd < 0) {
                if (errno == EINTR || errno == ECONNABORTED) {
                    continue;
                }
                // Out of descriptors, most likely: rest for a tick instead of being called again at once.
                bPauseAccept = errno != EAGAIN && errno != EWOULDBLOCK;
                return;
            }
            const uint32_t nPeer = ntohl(tFrom.sin_addr.s_addr);
            if (!InSubnet(nPeer, nAddress, nMask) || !SetUpFd(nFd) || !MakeRoom(nPeer)) {
                CloseFd(&nFd);
                continue;
            }
            const int nOn = 1;
            setsockopt(nFd, IPPROTO_TCP, TCP_NODELAY, &nOn, sizeof(nOn));
#if defined(SO_NOSIGPIPE)
            setsockopt(nFd, SOL_SOCKET, SO_NOSIGPIPE, &nOn, sizeof(nOn));
#endif
            aConnections.push_back(std::make_unique<Connection>());
            Connection& tConn = *aConnections.back();
            tConn.nFd = nFd;
            tConn.nPeer = nPeer;
            tConn.nDeadlineMs = nNow + kRequestMs;
        }
    }

    // ---- the network ----

    void StopListening() {
        for (auto& pConn : aConnections) {
            Close(*pConn);
        }
        aConnections.clear();
        CloseFd(&nListener);
        nAddress = 0;
        sAuthority.clear();
    }

    void LookAtNetwork() {
        nNextLookMs = nNow + kLookMs;
        const std::vector<Interface> aInterfaces = ListInterfaces();
        Interface tFound;
        in_addr tFixed;
        if (tConfig.sAddress.empty()) {
            if (const Interface* ptFound = PickInterface(aInterfaces, nAddress)) {
                tFound = *ptFound;
            }
        } else if (inet_pton(AF_INET, tConfig.sAddress.c_str(), &tFixed) == 1) {
            tFound.nAddress = ntohl(tFixed.s_addr);
            tFound.nMask = 0xFFFFFF00;
            for (const Interface& tOne : aInterfaces) {
                tFound.nMask = tOne.nAddress == tFound.nAddress ? tOne.nMask : tFound.nMask;
            }
        }
        if (nListener >= 0 && tFound.nAddress == nAddress) {
            nMask = tFound.nMask;
            return;
        }
        StopListening();
        if (tFound.nAddress == 0) {
            return;
        }
        for (int i = 0; i < kPorts && nListener < 0; i++) {
            nListener = Listen(tFound.nAddress, tConfig.nPort ? tConfig.nPort + i : 0);
        }
        sockaddr_in tBound = {};
        socklen_t nBound = sizeof(tBound);
        if (nListener < 0 || getsockname(nListener, reinterpret_cast<sockaddr*>(&tBound), &nBound) != 0) {
            CloseFd(&nListener);
            return;
        }
        nAddress = tFound.nAddress;
        nMask = tFound.nMask;
        nPort = ntohs(tBound.sin_port);
        sAuthority = AddressText(nAddress) + ":" + std::to_string(nPort);
    }

    // ---- the state for the phone's screen ----

    Status MakeStatus() const {
        Status tNew;
        tNew.eState = eState;
        tNew.eTask = eTask;
        tNew.bHaveAll = HaveAll();
        const bool bSomeHere = bPartsHere || std::any_of(std::begin(aHave), std::end(aHave), [](bool b) { return b; });
        for (const Job& tJob : aJobs) {
            if (tJob.bDeclared || tJob.bBad) {
                tNew.nCount++;
                tNew.nDone += tJob.bDone || tJob.bBad;
                tNew.nBytes += tJob.nGot;
                tNew.nTotalBytes += tJob.nSize;
            }
        }
        if (bLocked) {
            tNew.eState = State::Locked;
            tNew.sTitle = "Too many wrong PINs";
            tNew.sText = "To be safe, this phone takes no more files for now. Open this screen again to get a new PIN.";
            return tNew;
        }
        tNew.sPin = tPin.Locked() ? "" : tPin.Pin();
        tNew.sAddress = sAuthority;
        const bool bNeedsNetwork = eState == State::Waiting || eState == State::Copying || eState == State::ModWaiting ||
                                   eState == State::ModCopying;
        if (nListener < 0 && bNeedsNetwork) {
            tNew.eState = State::NoNetwork;
            tNew.sTitle = "No Wi-Fi";
            tNew.sText = "Connect this phone to the same Wi-Fi as your PC. This screen then goes on by itself.";
            return tNew;
        }
        switch (eState) {
            case State::Waiting:
                tNew.sTitle = tNew.bHaveAll ? "Files and characters" : "Add your Diablo II files";
                tNew.aSteps[0] = "Use a PC on the same Wi-Fi as this phone.";
                tNew.aSteps[1] = "Open this address in its web browser.";
                tNew.aSteps[2] = tNew.bHaveAll ? "Type the PIN, then choose what to send or save."
                                               : "Type the PIN, then drag in your Diablo II folder.";
                tNew.sNote = tPin.Locked() ? kPinsUsedUp
                             : bPartsHere || (bSomeHere && !tNew.bHaveAll)
                                 ? "Some files are here already. Your PC only sends the rest."
                                 : "Waiting for your PC…";
                break;
            case State::Copying:
                SayCopying(From::Pc, nCurrent, tNew.nBytes, tNew.nTotalBytes, nNow - nLastNewsMs >= kQuietMs, &tNew);
                break;
            case State::Missing: SayMissing(From::Pc, MissingFiles(), bFoundNone, bSomeHere, &tNew); break;
            case State::BadFile: {
                const std::vector<int> aBad = BadFiles();
                const bool bUnsaved = std::any_of(aBad.begin(), aBad.end(), [&](int i) { return aJobs[i].bUnsaved; });
                if (IsMod()) {
                    SayModBad(From::Pc, aBad, bUnsaved, tNew.nDone > static_cast<int>(aBad.size()), &tNew);
                } else {
                    SayBad(From::Pc, aBad, bUnsaved, bSomeHere, &tNew);
                }
                break;
            }
            case State::NoSpace:
                SayNoSpace(From::Pc, nNeed, nFree, IsMod() ? tNew.nBytes > 0 : bSomeHere, &tNew);
                break;
            case State::ForeignPatch:
                SayForeignPatch(&tNew);
                tNew.sNote = "Answer on your PC.";
                break;
            case State::ModWaiting:
                SayModWaiting(&tNew);
                tNew.sNote = tPin.Locked() ? kPinsUsedUp : tNew.sNote;
                break;
            case State::ModCopying:
                SayModCopying(From::Pc, nCurrent, tNew.nBytes, tNew.nTotalBytes, nNow - nLastNewsMs >= kQuietMs, &tNew);
                break;
            case State::ModFound: SayModFound(tIncoming, &tNew); break;
            case State::ModWindows:
            case State::ModNotYet:
            case State::ModNone: SayModRefused(From::Pc, tVerdict, &tNew); break;
            default:
                tNew.sTitle = "Ready";
                tNew.sNote = aJobs[kPatchFile].bKept ? kKeptPatch : "";
                break;
        }
        return tNew;
    }

    static Status StoppedStatus(bool bHaveAll) {
        Status tNew;
        tNew.bHaveAll = bHaveAll;
        tNew.sTitle = "Stopped";
        tNew.sText = "This screen has to stay open while your PC sends files. Open it again to go on.";
        return tNew;
    }

    void Publish(const Status& tNew) {
        const std::lock_guard<std::mutex> tGuard(tLock);
        tStatus = tNew;
    }

    // Changes what the server's thread is to do, and wakes it.
    template <class F>
    void Tell(F pfnChange) {
        const std::lock_guard<std::mutex> tGuard(tLock);
        if (bRunning) {
            pfnChange();
            Wake();
        }
    }

    // Returns once the server's thread is gone. Only one caller at a time.
    void End() {
        if (!tThread.joinable()) {
            return;
        }
        Tell([this] { bStop = true; });
        tThread.join();
        {
            const std::lock_guard<std::mutex> tGuard(tLock);
            bRunning = false;
            CloseWake();
        }
        Publish(StoppedStatus(HaveAll()));
    }

    // ---- the thread ----

    // What the phone asked for. False: stop.
    bool Obey() {
        bool bCancelNow, bAgainNow, bTaskNow, bBackground;
        Task eTaskNow;
        int64_t nSince;
        {
            const std::lock_guard<std::mutex> tGuard(tLock);
            if (bStop) {
                return false;
            }
            bCancelNow = bCancel;
            bAgainNow = bSendAgain;
            bTaskNow = bNewTask;
            eTaskNow = eNewTask;
            bCancel = bSendAgain = bNewTask = false;
            bBackground = !bForeground;
            nSince = nBackgroundMs;
        }
        // The process may have been frozen in between, so this comes before anything is served.
        const bool bCopying = eState == State::Copying || eState == State::ModCopying;
        if (bBackground && (nNow - nSince >= kBackgroundMs || !bCopying || nLastFileMs == 0 ||
                            nNow - nLastFileMs >= kQuietMs)) {
            return false;
        }
        if (bCancelNow && bCopying) {
            CancelUploads({409, JsonError("cancelled")});
            BackToWaiting();
        }
        if (bAgainNow && (eState == State::Missing || eState == State::NoSpace || eState == State::BadFile ||
                          eState == State::ForeignPatch || eState == State::Ready || eState == State::ModWindows ||
                          eState == State::ModNotYet || eState == State::ModNone)) {
            BackToWaiting();
        }
        if (bTaskNow && ChangeTask(eTaskNow)) {
            sGames = GamesJson(tConfig);
        }
        return true;
    }

    bool StopAsked() {
        const std::lock_guard<std::mutex> tGuard(tLock);
        return bStop;
    }

    void Serve() {
        // The folder copy has been ended by now: waits for its last write, on this thread.
        { const std::lock_guard<std::mutex> tGuard(g_tDataFolder); }
        // Here and not in Start, whose caller draws the screen and can't wait for the disk.
        for (int i = 0; i < kFileCount && !StopAsked(); i++) {
            TidyPart(tConfig.sDataDir, i);
            if (!tConfig.sSharedDir.empty()) {
                const std::lock_guard<std::mutex> tGuard(g_tDataFolder);
                TidyPart(IncomingDir(Place()), i, true);
            }
        }
        if (!tConfig.sSharedDir.empty() && !StopAsked()) {
            const std::lock_guard<std::mutex> tGuard(g_tDataFolder);
            if (LookAtIncoming(Place()) == Incoming::Coming) {
                FinishIncoming(Place());
            }
        }
        BackToWaiting();
        sGames = GamesJson(tConfig);
        Publish(MakeStatus());
        std::vector<pollfd> aPoll;
        while (!bLocked) {
            const size_t nPolled = aConnections.size();
            const bool bAccept = nListener >= 0 && !bPauseAccept;
            bPauseAccept = false;
            aPoll.clear();
            aPoll.push_back({aWake[0], POLLIN, 0});
            aPoll.push_back({bAccept ? nListener : -1, POLLIN, 0});
            for (const auto& pConn : aConnections) {
                aPoll.push_back({pConn->nFd, static_cast<short>(pConn->ePhase == Phase::Write ? POLLOUT : POLLIN), 0});
            }
            if (poll(aPoll.data(), static_cast<nfds_t>(aPoll.size()), kTickMs) < 0) {
                for (pollfd& tPoll : aPoll) {
                    tPoll.revents = 0;
                }
            }
            nNow = Now();
            if (aPoll[0].revents) {
                char aDrain[64];
                while (read(aWake[0], aDrain, sizeof(aDrain)) > 0) {
                }
            }
            if (!Obey()) {
                break;
            }
            LockIfDue();
            for (size_t i = 0; i < nPolled && !bLocked && !StopAsked(); i++) {
                Connection& tConn = *aConnections[i];
                if (tConn.nFd < 0 || !aPoll[i + 2].revents) {
                    continue;
                }
                if (tConn.ePhase == Phase::Write) {
                    Step(tConn);
                } else {
                    Receive(tConn);
                }
            }
            if (aPoll[1].revents && !bLocked) {
                Accept();
            }
            for (auto& pConn : aConnections) {
                if (pConn->nFd >= 0 && nNow >= pConn->nDeadlineMs) {
                    Close(*pConn);
                }
            }
            aConnections.erase(std::remove_if(aConnections.begin(), aConnections.end(),
                                              [](const std::unique_ptr<Connection>& p) { return p->nFd < 0; }),
                               aConnections.end());
            if (nNow >= nNextLookMs && !bLocked) {
                LookAtNetwork();
            }
            Publish(MakeStatus());
        }
        StopListening();
        Publish(bLocked ? MakeStatus() : StoppedStatus(HaveAll()));
    }
};

Server::Server() : m_pImpl(new Impl) {}

Server::~Server() { Stop(); }

std::shared_ptr<Server::Impl> Server::Get() {
    const std::lock_guard<std::mutex> tGuard(m_tLock);
    return m_pImpl;
}

bool Server::Start(const Config& tConfig) {
    const std::lock_guard<std::mutex> tStarting(m_tStartStop);
    Get()->End();
    const std::shared_ptr<Impl> pNew = std::make_shared<Impl>();
    {
        const std::lock_guard<std::mutex> tGuard(m_tLock);
        m_pImpl = pNew;
    }
    Impl& t = *pNew;
    t.tConfig = tConfig;
#if D2_WIFI_PLAY
    Win32Posix::Wifi::HookRecover();
#endif
    if (pipe(t.aWake) != 0) {
        t.aWake[0] = t.aWake[1] = -1;
        return false;
    }
    if (!SetUpFd(t.aWake[0]) || !SetUpFd(t.aWake[1]) || !t.tPin.Start()) {
        return false;
    }
    mkdir(tConfig.sDataDir.c_str(), 0755);
    t.nNow = t.Now();
    t.LookAtFiles();
    t.ChangeTask(tConfig.eTask);
    t.LookAtNetwork();
    t.Publish(t.MakeStatus());
    try {
        t.tThread = std::thread([&t] { t.Serve(); });
    } catch (const std::system_error&) {
        t.StopListening();
        t.Publish(Impl::StoppedStatus(t.HaveAll()));
        return false;
    }
    const std::lock_guard<std::mutex> tGuard(t.tLock);
    t.bRunning = true;
    return true;
}

void Server::AskToStop() {
    const auto pImpl = Get();
    pImpl->Tell([&] { pImpl->bStop = true; });
}

void Server::Stop() {
    const std::lock_guard<std::mutex> tStopping(m_tStartStop);
    Get()->End();
}

void Server::SetForeground(bool bForeground) {
    const auto pImpl = Get();
    pImpl->Tell([&] {
        if (pImpl->bForeground && !bForeground) {
            pImpl->nBackgroundMs = pImpl->Now();
        }
        pImpl->bForeground = bForeground;
    });
}

void Server::Cancel() {
    const auto pImpl = Get();
    pImpl->Tell([&] { pImpl->bCancel = true; });
}

void Server::SendAgain() {
    const auto pImpl = Get();
    pImpl->Tell([&] { pImpl->bSendAgain = true; });
}

void Server::SetTask(Task eTask) {
    const auto pImpl = Get();
    pImpl->Tell([&] {
        pImpl->bNewTask = true;
        pImpl->eNewTask = eTask;
    });
}

Status Server::GetStatus() {
    const auto pImpl = Get();
    const std::lock_guard<std::mutex> tGuard(pImpl->tLock);
    return pImpl->tStatus;
}

}  // namespace PhoneSetup

#endif  // !defined(_WIN32)
