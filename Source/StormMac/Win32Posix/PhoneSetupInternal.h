// What the units of the PC setup share with each other and with Tests/PhoneSetupTest.cpp; PhoneSetup.h has the rest.
#pragma once

#include "Source/StormMac/Win32Posix/PhoneSetup.h"

#include <stddef.h>

namespace PhoneSetup {

// ---- part files (PhoneSetupFiles.cpp) ----
// "d2data.mpq.part" is as much of the file as came in; "d2data.mpq.part.info" beside it holds the size and the
// modification time the file has on the PC, so that only the same file is gone on with, and how much of the part is
// known to be on the disk: after a power loss, what comes behind that can be anything.

struct Part {
    int64_t nSize = 0;
    int64_t nModifiedMs = 0;
    int64_t nSynced = 0;
    int64_t nHave = 0;
};
// False when there is none to go on with.
bool FindPart(const std::string& sDataDir, int nFile, Part* ptPart);
void DropPart(const std::string& sDataDir, int nFile);
// The CRC-32 of the last bytes before nOffset, at most kMaxTail of them; false when they can't be read.
constexpr int kMaxTail = 65536;
bool PartTail(const std::string& sDataDir, int nFile, int64_t nOffset, int* pnTail, uint32_t* pnCrc);
uint32_t Crc32(uint32_t nCrc, const void* pData, size_t nSize);

// NotMoved: the part is whole and on the disk, but could not take the file's place. It is kept.
enum class PartResult { Ok, Damaged, Full, Failed, NotMoved };
// Checks a part that is complete and puts it in place of the file. One that is damaged or can't be synced is removed.
PartResult FinishPart(const std::string& sDataDir, int nFile);
// Once before anything goes on with it: cuts the part back to what was synced, finishes one that is complete, and
// removes one that nobody will go on with.
void TidyPart(const std::string& sDataDir, int nFile);

class PartWriter {
public:
    PartWriter() = default;
    PartWriter(const PartWriter&) = delete;
    PartWriter& operator=(const PartWriter&) = delete;
    ~PartWriter() { Close(); }
    // Opens the part file to go on at nOffset; what it has after that is dropped.
    PartResult Open(const std::string& sDataDir, int nFile, int64_t nSize, int64_t nModifiedMs, int64_t nOffset);
    PartResult Write(const char* pData, size_t nSize);
    // Puts what was written on the disk and notes how far that is. Where the disk refuses, the part is cut back.
    PartResult Sync();
    void Close();
    bool IsOpen() const { return m_nFd >= 0; }
    int64_t Offset() const { return m_nOffset; }

private:
    int m_nFd = -1;
    std::string m_sDataDir;
    int m_nFile = -1;
    Part m_tPart;
    int64_t m_nOffset = 0;
};

// ---- the network (PhoneSetupServer.cpp) ---- addresses in the host's byte order

struct Interface {
    std::string sName;
    uint32_t nAddress = 0;
    uint32_t nMask = 0;
    bool bUp = false;
};
// The Wi-Fi's, else a hotspot's or a cable's, or nullptr. While the one with nCurrent is there, it stays.
const Interface* PickInterface(const std::vector<Interface>& aInterfaces, uint32_t nCurrent);
bool InSubnet(uint32_t nPeer, uint32_t nAddress, uint32_t nMask);

// ---- HTTP (PhoneSetupServer.cpp) ----

struct Request {
    bool bPost = false;
    std::string sPath;
    std::string sQuery;
    std::string sHost;
    std::string sOrigin;
    std::string sSite;  // Sec-Fetch-Site
    std::string sToken;
    bool bHasOrigin = false;
    bool bHasSite = false;
    bool bHasToken = false;
    bool bHasLength = false;
    bool bExpect = false;  // waits for "100 Continue"
    bool bKeepAlive = true;
    int64_t nLength = 0;
};
constexpr size_t kMaxHead = 8192;
// The length of the request line and the headers at pData with the empty line; 0: more to come; -1: not HTTP.
int HeadLength(const char* pData, size_t nSize);
// 0, or the status code to refuse the request with.
int ParseRequest(const char* pData, size_t nHead, Request* ptRequest);

}  // namespace PhoneSetup
