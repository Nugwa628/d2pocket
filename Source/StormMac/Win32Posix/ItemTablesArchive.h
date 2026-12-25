#pragma once
// Win32Posix: reads a file for ItemTables::Load from the game's open archives; needs Storm, which the rest of the reader doesn't.

#include <stdint.h>

#include <string>
#include <vector>

#include "Source/Storm/Source/SFile.h"
#include "Source/StormMac/Win32Posix/ItemTables.h"

namespace Win32Posix::Check {

// Reads through Storm from the open archives; Failed instead of a halt, on any thread.
inline ReadResult ReadArchiveFile(const char* szName, std::vector<uint8_t>* paBytes) {
    namespace SFile = Storm::Source::SFile;
    constexpr uint32_t kLargest = 64u << 20;
    void* pOpen = nullptr;
    std::string sName(szName);
    if (!SFile::SFileOpenFileEx(nullptr, sName.data(), 0, &pOpen) || pOpen == nullptr) {
        return ReadResult::Missing;
    }
    D2MPQFileStrc* pFile = (D2MPQFileStrc*)pOpen;
    uint32_t nSize = SFile::SFileGetFileSize(pFile, nullptr);
    bool bOk = nSize <= kLargest;
    if (bOk) {
        uint32_t nRead = 0;
        paBytes->resize(nSize);
        bOk = nSize == 0 || (SFile::SFileReadFile(pFile, paBytes->data(), nSize, &nRead, nullptr) && nRead == nSize);
    }
    SFile::SFileCloseFile(pFile);
    return bOk ? ReadResult::Read : ReadResult::Failed;
}

}  // namespace Win32Posix::Check
