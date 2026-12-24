// The names of a mod on the disk, shared by the paths (KernelPaths.cpp) and the library (ModLibrary.h).
#pragma once

#include <stddef.h>

#include <string>

namespace PhoneSetup {

// The folder that holds the mods, in the originals' folder and in the shared one: "Mods/<id>".
constexpr const char* kModsFolder = "Mods";
constexpr size_t kMaxModId = 32;

// [a-z0-9][a-z0-9-]{0,31}. Asked wherever an id comes in (environment, file, request); nothing else ever becomes a path.
inline bool IsModId(const std::string& sId) {
    if (sId.empty() || sId.size() > kMaxModId || sId[0] == '-') {
        return false;
    }
    for (const char c : sId) {
        if (!(c >= 'a' && c <= 'z') && !(c >= '0' && c <= '9') && c != '-') {
            return false;
        }
    }
    return true;
}

}  // namespace PhoneSetup
