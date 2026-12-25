// Wi-Fi play: a character and its shared stash as bytes, for the connection, the frame file and Collect. No sockets, no files.
#pragma once

#if D2_WIFI_PLAY

#include <cstddef>
#include <cstdint>
#include <vector>

#include "Source/StormMac/Win32Posix/WifiLimits.h"
#include "Source/StormMac/Win32Posix/WifiPlay.h"

namespace Win32Posix::Wifi {

using Bytes = std::vector<uint8_t>;

// Newer: whole, but a later D2Pocket wrote something into it that must not be skipped. Keep it, change nothing, "Update D2Pocket".
enum class Reading { Broken, Good, Newer };

// The layout never changes after release, because Collect hands it to phones with other versions and frame files outlive updates:
//    0  "D2PB"
//    4  u16 needs      bits a reader must know; none so far. Any bit it doesn't know: Newer
//    6  u16 head       bytes before the character, kBundleHead so far. A later version adds fields there, and older readers skip them
//    8  u64 hosting, u32 seat, u32 number, u32 frame, u32 size of the character, u8 StashKind, 3 bytes 0, u32 size of the stash
//   40  print of the stash, of the base character, of the base stash
//  136  whatever a later version adds; then the character, the stash, and SHA-256 over everything before it
constexpr size_t kBundleHead = 136;
constexpr size_t kMostBundleHead = 1024;
constexpr size_t kMostPacked = kMostBundleHead + kMostCharacter + kMostStash + 32;

// SHA-256 of whole files, as they lie on the disk. All zero in a Bundle or a message means: there is no such file.
Print PrintOf(const uint8_t* p, size_t n);

// Both make a print over up to 1.1 MB, so not on the server thread.
// Sets tAll, and tStash if the stash is Whole. False, and nothing changed: over a limit, no character, or a stash that doesn't fit eStash.
bool Pack(Bundle* ptBundle, Bytes* paPacked);
// Good only for exact bytes that Pack could have made, except what a later version added to the head. *ptBundle is set only then.
Reading Unpack(const uint8_t* p, size_t n, Bundle* ptBundle);

// Puts the pieces of one packed bundle together again. Makes room only for what has arrived, whatever size was announced.
class Pieces {
public:
    bool Begin(size_t nAll);  // false: 0, above kMostPacked, or the last one isn't whole yet
    bool Add(const uint8_t* p, size_t n);  // false: not begun, or not exactly kBundlePiece (the last one: exactly the rest); all is dropped
    bool IsWhole() const { return m_nAll != 0 && m_a.size() == m_nAll; }
    Bytes Take();  // once it is whole; else empty. Then Begin again
    void Drop();

private:
    size_t m_nAll = 0;
    Bytes m_a;
};

}  // namespace Win32Posix::Wifi

#endif
