// PhoneSetup: the HTTP server, the PIN and the token, and the state (PhoneSetup.h).
// The build looks for the next include to leave d2_platform.h out of this unit (_reads_host in cmake/*-modern.cmake):
// its Winsock names clash with the host's sockets.
#if 0
#include "Source/StormMac/Win32Posix/Win32PosixHost.h"
#endif
#if !defined(_WIN32)

#include "Source/StormMac/Win32Posix/PhoneSetupInternal.h"

#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <ifaddrs.h>
#include <net/if.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <time.h>
#include <unistd.h>

#include <algorithm>
#include <mutex>
#include <system_error>
#include <thread>

namespace PhoneSetup {

namespace {

constexpr size_t kMaxConnections = 24;
constexpr size_t kMaxPerPeer = 8;
constexpr int64_t kMaxSmallBody = 16384;
constexpr int64_t kMaxBackup = 64LL << 20;
constexpr size_t kBufferSize = 65536;

constexpr int64_t kRequestMs = 10000;  // for all of the headers, and for all of a small body
constexpr int64_t kIdleMs = 20000;     // without a byte moving
constexpr int64_t kLookMs = 2000;      // between looks at the network
constexpr int64_t kQuietMs = 10000;    // no file is coming in any more
constexpr int64_t kBackgroundMs = 60000;
constexpr int64_t kSessionMs = 60000;  // after so long without a request or a byte, a session is not in use
constexpr int kTickMs = 250;

constexpr int kPorts = 10;
constexpr int kTriesPerPin = 5;
constexpr int kTriesPerStart = 50;
constexpr size_t kMaxTriers = 16;

constexpr int64_t kSpareSpace = 200000000;  // to be left when all is there
constexpr int64_t kLeastSpace = 20000000;   // something else is filling the phone: stop before it is full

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

int64_t ClockMs() {
    timespec tNow;
#if defined(CLOCK_BOOTTIME)
    clock_gettime(CLOCK_BOOTTIME, &tNow);
#else
    clock_gettime(CLOCK_MONOTONIC, &tNow);
#endif
    return static_cast<int64_t>(tNow.tv_sec) * 1000 + tNow.tv_nsec / 1000000;
}

// -1 when the system does not say; then a write that fails has to tell.
int64_t FreeBytes(const std::string& sPath) {
    struct statvfs tStat;
    if (statvfs(sPath.c_str(), &tStat) != 0) {
        return -1;
    }
    return static_cast<int64_t>(tStat.f_bavail) * static_cast<int64_t>(tStat.f_frsize);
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

std::string JsonNames(const std::vector<int>& aFiles) {
    std::string sOut = "[";
    for (int nFile : aFiles) {
        sOut += (sOut.size() > 1 ? "," : "") + Json(kFiles[nFile].szName);
    }
    return sOut + "]";
}

std::string JsonError(const char* szWord) { return std::string("{\"error\":\"") + szWord + "\"}"; }

// ---- words for the player ----

// "d2exp.mpq, d2xmusic.mpq and d2xtalk.mpq"
std::string FileList(const std::vector<int>& aFiles) {
    std::string sOut;
    for (size_t i = 0; i < aFiles.size(); i++) {
        sOut += i == 0 ? "" : i + 1 == aFiles.size() ? " and " : ", ";
        sOut += kFiles[aFiles[i]].szFile;
    }
    return sOut;
}

enum class Round { Near, Up, Down };

// "1.5 GB", or "49 MB" for less than one; the unit is left out for "0.9 of 1.5 GB".
std::string Amount(int64_t nBytes, bool bGiga, Round eRound, bool bUnit) {
    const int64_t nStep = bGiga ? 100000000 : 1000000;
    const int64_t nAdd = eRound == Round::Near ? nStep / 2 : eRound == Round::Up ? nStep - 1 : 0;
    const int64_t nSteps = (std::max<int64_t>(nBytes, 0) + nAdd) / nStep;
    std::string sOut = bGiga ? std::to_string(nSteps / 10) + "." + std::to_string(nSteps % 10) : std::to_string(nSteps);
    return bUnit ? sOut + (bGiga ? " GB" : " MB") : sOut;
}

bool InGiga(int64_t nBytes) { return nBytes >= 1000000000; }

bool FromExpansion(int nFile) {
    const std::string sName = kFiles[nFile].szName;
    return sName == "d2exp" || sName == "d2xmusic" || sName == "d2xtalk";
}

void SayMissing(const std::vector<int>& aMissing, bool bFoundNone, bool bSomeHere, Status* ptStatus) {
    const bool bOne = aMissing.size() == 1;
    if (bFoundNone) {
        ptStatus->sTitle = "No Diablo II files found";
        ptStatus->sText =
            "That folder has none of the game's files, so it may be the wrong one. Look for the folder with "
            "d2data.mpq in it.";
        ptStatus->sNote = bSomeHere ? "The files that came before are saved." : "";
        return;
    }
    const auto nExpansion = std::count_if(aMissing.begin(), aMissing.end(), FromExpansion);
    ptStatus->sTitle = bOne ? "One file is missing" : std::to_string(aMissing.size()) + " files are missing";
    ptStatus->sText = "Your folder has no " + FileList(aMissing) + ". ";
    if (nExpansion > 0) {
        ptStatus->sText += bOne                                                  ? "That file comes"
                           : nExpansion == static_cast<int64_t>(aMissing.size()) ? "Those files come"
                                                                                 : "Some of them come";
        ptStatus->sText += " with Lord of Destruction, so the expansion may not be installed on your PC.";
    } else {
        ptStatus->sText += "Diablo II may not be fully installed on your PC, or this is not its main folder.";
    }
    if (bSomeHere) {
        ptStatus->sNote = bOne ? "The other files are saved. You only need to send this one."
                               : "The other files are saved. You only need to send these.";
    }
}

void SayBad(const std::vector<int>& aBad, bool bUnsaved, bool bSomeHere, Status* ptStatus) {
    const bool bOne = aBad.size() == 1;
    const std::string sFiles = FileList(aBad);
    const std::string sAgain =
        bOne ? " Send it again. If it happens again, " : " Send them again. If it happens again, ";
    if (bUnsaved) {
        ptStatus->sTitle = bOne ? "One file was not saved" : std::to_string(aBad.size()) + " files were not saved";
        ptStatus->sText = "This phone could not save " + sFiles + "." + sAgain + "restart the phone.";
    } else {
        ptStatus->sTitle = bOne ? "One file is damaged" : std::to_string(aBad.size()) + " files are damaged";
        ptStatus->sText =
            sFiles +
            (bOne ? " is damaged or not a whole Diablo II file." : " are damaged or not whole Diablo II files.") +
            sAgain + "repair or reinstall Diablo II on your PC.";
    }
    ptStatus->sNote = bSomeHere ? "The other files are saved." : "";
}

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

enum class Route { Page, Pin, Status, Begin, Chunk, Characters, Backup, Character };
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
    {"/api/begin", Route::Begin, true, true, kMaxSmallBody},
    {"/api/chunk", Route::Chunk, true, true, kMaxChunk},
    {"/api/characters", Route::Characters, false, true, 0},
    {"/api/backup", Route::Backup, false, true, 0},
    {"/api/character", Route::Character, true, true, kMaxCharacterBody},
};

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

struct Server::Impl {
    using Phase = Connection::Phase;

    // Shared with the caller's thread, under tLock.
    std::mutex tLock;
    Status tStatus;
    bool bStop = false;
    bool bCancel = false;
    bool bSendAgain = false;
    bool bForeground = true;
    int64_t nBackgroundMs = 0;

    int aWake[2] = {-1, -1};
    std::thread tThread;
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
        int64_t nSize = 0;
        int64_t nModifiedMs = 0;
        int64_t nGot = 0;
    };
    State eState = State::Waiting;
    Job aJobs[kFileCount];
    bool bBegun = false;      // chunks are welcome
    bool bFoundNone = false;  // the folder held none of the files
    bool bPartsHere = false;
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
            if (!kFiles[i].bOptional && !aHave[i] && !aJobs[i].bBad) {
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
        LookAtFiles();
        eState = !BadFiles().empty() ? State::BadFile : !MissingFiles().empty() ? State::Missing : State::Ready;
        if (eState == State::Ready) {
            DropUndeclaredParts();
        }
    }

    void DropUndeclaredParts() {
        for (int i = 0; i < kFileCount; i++) {
            if (!aJobs[i].bDeclared) {
                DropPart(tConfig.sDataDir, i);
            }
        }
    }

    void BackToWaiting() {
        for (Job& tJob : aJobs) {
            tJob = Job();
        }
        bBegun = false;
        bFoundNone = false;
        eState = State::Waiting;
        LookAtFiles();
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

    // Decides for one declared file where to go on, and says so.
    std::string BeginFile(int nFile) {
        Job& tJob = aJobs[nFile];
        const std::string sName = "{\"name\":" + Json(kFiles[nFile].szName);
        const std::string sSkip = sName + ",\"skip\":true}";
        if (aHave[nFile] && aHaveSize[nFile] == tJob.nSize) {
            DropPart(tConfig.sDataDir, nFile);
            tJob.bDone = true;
            tJob.nGot = tJob.nSize;
            return sSkip;
        }
        // No archive has such a size: it is bad without being sent.
        if (tJob.nSize < 32 || tJob.nSize > kMaxFileSize) {
            tJob.bBad = true;
            tJob.nSize = 0;
            return sSkip;
        }
        Part tPart;
        int nTail = 0;
        uint32_t nCrc = 0;
        if (!FindPart(tConfig.sDataDir, nFile, &tPart) || tPart.nSize != tJob.nSize ||
            tPart.nModifiedMs != tJob.nModifiedMs) {
            tPart.nHave = 0;
        } else if (tPart.nHave == tPart.nSize) {
            // Complete, but the phone went off before it was in place.
            const PartResult eResult = FinishPart(tConfig.sDataDir, nFile);
            if (eResult == PartResult::Ok || eResult == PartResult::NotMoved) {
                tJob.bDone = eResult == PartResult::Ok;
                tJob.bBad = tJob.bUnsaved = !tJob.bDone;
                tJob.nGot = tJob.nSize;
                return sSkip;
            }
            tPart.nHave = 0;
        }
        if (tPart.nHave == 0 || !PartTail(tConfig.sDataDir, nFile, tPart.nHave, &nTail, &nCrc)) {
            DropPart(tConfig.sDataDir, nFile);
            tPart.nHave = 0;
        }
        tJob.nGot = tPart.nHave;
        return sName + ",\"skip\":false,\"offset\":" + std::to_string(tJob.nGot) +
               ",\"tail\":" + std::to_string(nTail) + ",\"crc\":" + std::to_string(nCrc) + "}";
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

    Answer Begin(const std::string& sBody) {
        Job aNew[kFileCount];
        if (!ParseBegin(sBody, aNew)) {
            return {400, JsonError("request")};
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
            if (!aJobs[i].bDone && !aJobs[i].bBad) {
                nCurrent = nCurrent < 0 ? i : nCurrent;
            }
        }
        if (const int64_t nComing = StillToCome()) {
            int64_t nLeft = Free();
            if (nLeft >= 0 && nLeft < nComing + kSpareSpace) {
                DropUndeclaredParts();
                nLeft = Free();
            }
            if (nLeft >= 0 && nLeft < nComing + kSpareSpace) {
                return NoSpace(nComing + kSpareSpace, nLeft);
            }
        }
        eState = State::Copying;
        bBegun = true;
        Settle();
        return {200, "{\"files\":[" + sFiles + "]}"};
    }

    // ---- the answers ----

    std::string StatusJson() {
        const char* szState = eState == State::Copying   ? "copying"
                              : eState == State::Missing ? "missing"
                              : eState == State::Ready   ? "ready"
                              : eState == State::NoSpace ? "nospace"
                              : eState == State::BadFile ? "badfile"
                                                         : "waiting";
        const Status tNow = MakeStatus();
        std::string sFiles;
        for (int i = 0; i < kFileCount; i++) {
            sFiles += std::string(i ? "," : "") + "{\"name\":" + Json(kFiles[i].szName) +
                      ",\"label\":" + Json(kFiles[i].szLabel) +
                      ",\"optional\":" + (kFiles[i].bOptional ? "true" : "false") +
                      ",\"have\":" + (aHave[i] ? "true" : "false") + ",\"size\":" + std::to_string(aHaveSize[i]) + "}";
        }
        const bool bFinal = eState == State::Missing || eState == State::BadFile;
        return std::string("{\"state\":\"") + szState + "\",\"title\":" + Json(tNow.sTitle) +
               ",\"text\":" + Json(tNow.sText) + ",\"note\":" + Json(tNow.sNote) + ",\"files\":[" + sFiles +
               "],\"current\":" + Json(eState == State::Copying && nCurrent >= 0 ? kFiles[nCurrent].szName : "") +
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

    Answer Characters() {
        std::string sList;
        for (const Character& tOne : ListCharacters(tConfig.sSaveDir)) {
            sList += (sList.empty() ? "" : ",") + ("{\"name\":" + Json(tOne.sName)) +
                     ",\"class\":" + Json(tOne.sClass) + ",\"level\":" + std::to_string(tOne.nLevel) +
                     ",\"hardcore\":" + (tOne.bHardcore ? "true" : "false") +
                     ",\"modified\":" + std::to_string(tOne.nModifiedMs) + "}";
        }
        return {200, "{\"characters\":[" + sList + "]}"};
    }

    Answer Backup() {
        Answer tAnswer;
        if (!MakeBackup(tConfig.sSaveDir, kMaxBackup, &tAnswer.sBody)) {
            return {500, JsonError("backup")};
        }
        tAnswer.szType = "application/zip";
        tAnswer.sHeaders = "Content-Disposition: attachment; filename=\"characters.zip\"\r\n";
        return tAnswer;
    }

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

    Answer Import(const std::string& sQuery, const std::string& sBody) {
        std::string sName, sReplace;
        std::vector<SaveFile> aFiles;
        if (!ReadQuery(sQuery, 'n', &sName, 'r', &sReplace) || (sReplace != "0" && sReplace != "1") ||
            !ParseCharacter(sBody, &aFiles)) {
            return {400, JsonError("request")};
        }
        if (!IsCharacterName(sName)) {
            return {422, JsonError("badsave")};
        }
        switch (ImportCharacter(tConfig.sSaveDir, tConfig.sBackupDir, sName, aFiles, sReplace == "1")) {
            case ImportResult::Saved: return {200, "{\"saved\":" + Json(sName) + ",\"kept\":false}"};
            case ImportResult::SavedAndKept: return {200, "{\"saved\":" + Json(sName) + ",\"kept\":true}"};
            case ImportResult::Exists: return {409, JsonError("exists")};
            case ImportResult::BadSave: return {422, JsonError("badsave")};
            case ImportResult::NoSpace: return {507, JsonError("space")};
            case ImportResult::Failed: break;
        }
        return {500, JsonError("write")};
    }

    Answer Handle(const Connection& tConn) {
        if (tConn.ptRoute->bNeedsToken && tConn.nSession != nSession) {
            return {401, JsonError("token")};
        }
        switch (tConn.ptRoute->eRoute) {
            case Route::Page: return Page();
            case Route::Pin: return TryPin(tConn.nPeer, tConn.sBody);
            case Route::Status: return {200, StatusJson()};
            case Route::Begin: return Begin(tConn.sBody);
            case Route::Characters: return Characters();
            case Route::Backup: return Backup();
            case Route::Character: return Import(tConn.tRequest.sQuery, tConn.sBody);
            case Route::Chunk: break;
        }
        return {500, JsonError("request")};
    }

    // ---- connections ----

    // Notes how far an upload came that ends here, so that a Wi-Fi too weak for a whole piece gets on all the same.
    void LeavePart(Connection& tConn) {
        if (tConn.tPart.IsOpen()) {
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
            return Refuse(tConn, 413, "request");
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
        tConn.nDeadlineMs = nNow + (ptRoute->eRoute == Route::Character ? kIdleMs : kRequestMs);
        if (tRequest.bExpect && tRequest.nLength > 0) {
            Send(tConn.nFd, "HTTP/1.1 100 Continue\r\n\r\n", 25);
        }
        if (ptRoute->eRoute == Route::Chunk) {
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
        Job& tJob = aJobs[nFile];
        if (!bBegun) {
            return ReplyAfterBody(tConn, {409, JsonError("cancelled")});
        }
        if (tJob.bBad) {
            return ReplyAfterBody(tConn, {422, JsonError("bad")});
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
        const PartResult eResult = tConn.tPart.Open(tConfig.sDataDir, nFile, tJob.nSize, tJob.nModifiedMs, nOffset);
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
            DropPart(tConfig.sDataDir, tConn.nFile);
        }
        ReplyAfterBody(tConn, BadChunk(tConn.nFile, eResult != PartResult::Damaged));
    }

    void TakeBody(Connection& tConn, const char* pData, size_t nSize) {
        tConn.nBodyLeft -= static_cast<int64_t>(nSize);
        NoteSession(tConn);
        if (tConn.ePhase == Phase::Body) {
            tConn.sBody.append(pData, nSize);
            if (tConn.ptRoute->eRoute == Route::Character) {
                tConn.nDeadlineMs = nNow + kIdleMs;
            }
            return;
        }
        tConn.nDeadlineMs = nNow + kIdleMs;
        if (tConn.ePhase == Phase::File) {
            const PartResult eResult = tConn.tPart.Write(pData, nSize);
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
        const PartResult eSynced = tConn.tPart.Sync();
        tJob.nGot = tConn.tPart.Offset();
        if (eSynced != PartResult::Ok) {
            return EndUpload(tConn, eSynced);
        }
        tConn.tPart.Close();
        if (bDone) {
            const PartResult eResult = FinishPart(tConfig.sDataDir, tConn.nFile);
            if (eResult != PartResult::Ok) {
                return EndUpload(tConn, eResult);
            }
            tJob.bDone = true;
            aHave[tConn.nFile] = true;
            aHaveSize[tConn.nFile] = tJob.nSize;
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
        if (nListener < 0 && (eState == State::Waiting || eState == State::Copying)) {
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
                tNew.sNote = tPin.Locked() ? "Too many wrong PINs. To connect another PC, open this screen again."
                             : bPartsHere || (bSomeHere && !tNew.bHaveAll)
                                 ? "Some files are here already. Your PC only sends the rest."
                                 : "Waiting for your PC…";
                break;
            case State::Copying: {
                const bool bGiga = InGiga(tNew.nTotalBytes);
                const bool bQuiet = nNow - nLastNewsMs >= kQuietMs;
                tNew.sTitle = "Copying from your PC";
                tNew.sNote = bQuiet ? "Waiting for your PC…" : "Keep this screen open until it is done.";
                tNew.sCurrent = nCurrent >= 0 ? kFiles[nCurrent].szLabel : "";
                tNew.sProgress = Amount(tNew.nBytes, bGiga, Round::Near, false) + " of " +
                                 Amount(tNew.nTotalBytes, bGiga, Round::Near, true);
                break;
            }
            case State::Missing: SayMissing(MissingFiles(), bFoundNone, bSomeHere, &tNew); break;
            case State::BadFile: {
                const std::vector<int> aBad = BadFiles();
                const bool bUnsaved = std::any_of(aBad.begin(), aBad.end(), [&](int i) { return aJobs[i].bUnsaved; });
                SayBad(aBad, bUnsaved, bSomeHere, &tNew);
                break;
            }
            case State::NoSpace:
                tNew.sTitle = "Not enough space";
                tNew.sText = "The files need " + Amount(nNeed, InGiga(nNeed), Round::Up, true) +
                             " and this phone has " + Amount(nFree, InGiga(nFree), Round::Down, true) +
                             " free. Delete something you don't need, then send them again.";
                tNew.sNote = bSomeHere ? "What came in already is saved." : "";
                break;
            default: tNew.sTitle = "Ready"; break;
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

    // ---- the thread ----

    // What the phone asked for. False: stop.
    bool Obey() {
        bool bCancelNow, bAgainNow, bBackground;
        int64_t nSince;
        {
            const std::lock_guard<std::mutex> tGuard(tLock);
            if (bStop) {
                return false;
            }
            bCancelNow = bCancel;
            bAgainNow = bSendAgain;
            bCancel = bSendAgain = false;
            bBackground = !bForeground;
            nSince = nBackgroundMs;
        }
        // The process may have been frozen in between, so this comes before anything is served.
        if (bBackground && (nNow - nSince >= kBackgroundMs || eState != State::Copying || nLastFileMs == 0 ||
                            nNow - nLastFileMs >= kQuietMs)) {
            return false;
        }
        if (bCancelNow && eState == State::Copying) {
            CancelUploads({409, JsonError("cancelled")});
            BackToWaiting();
        }
        if (bAgainNow && (eState == State::Missing || eState == State::NoSpace || eState == State::BadFile ||
                          eState == State::Ready)) {
            BackToWaiting();
        }
        return true;
    }

    bool StopAsked() {
        const std::lock_guard<std::mutex> tGuard(tLock);
        return bStop;
    }

    void Serve() {
        // Here and not in Start, whose caller draws the screen and can't wait for the disk.
        for (int i = 0; i < kFileCount && !StopAsked(); i++) {
            TidyPart(tConfig.sDataDir, i);
        }
        LookAtFiles();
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

bool Server::Start(const Config& tConfig) {
    Stop();
    m_pImpl.reset(new Impl);
    Impl& t = *m_pImpl;
    t.tConfig = tConfig;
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
    t.LookAtNetwork();
    t.Publish(t.MakeStatus());
    try {
        t.tThread = std::thread([&t] { t.Serve(); });
    } catch (const std::system_error&) {
        t.StopListening();
        t.Publish(Impl::StoppedStatus(t.HaveAll()));
        return false;
    }
    return true;
}

void Server::Stop() {
    Impl& t = *m_pImpl;
    if (!t.tThread.joinable()) {
        return;
    }
    {
        const std::lock_guard<std::mutex> tGuard(t.tLock);
        t.bStop = true;
    }
    t.Wake();
    t.tThread.join();
    t.CloseWake();
    t.Publish(Impl::StoppedStatus(t.HaveAll()));
}

void Server::SetForeground(bool bForeground) {
    Impl& t = *m_pImpl;
    if (!t.tThread.joinable()) {
        return;
    }
    {
        const std::lock_guard<std::mutex> tGuard(t.tLock);
        if (t.bForeground && !bForeground) {
            t.nBackgroundMs = t.Now();
        }
        t.bForeground = bForeground;
    }
    t.Wake();
}

void Server::Cancel() {
    Impl& t = *m_pImpl;
    if (!t.tThread.joinable()) {
        return;
    }
    {
        const std::lock_guard<std::mutex> tGuard(t.tLock);
        t.bCancel = true;
    }
    t.Wake();
}

void Server::SendAgain() {
    Impl& t = *m_pImpl;
    if (!t.tThread.joinable()) {
        return;
    }
    {
        const std::lock_guard<std::mutex> tGuard(t.tLock);
        t.bSendAgain = true;
    }
    t.Wake();
}

Status Server::GetStatus() {
    const std::lock_guard<std::mutex> tGuard(m_pImpl->tLock);
    return m_pImpl->tStatus;
}

}  // namespace PhoneSetup

#endif  // !defined(_WIN32)
