// Wi-Fi play: every number, limit and time of the design in one place (wifi-play.md 3, 7 and 8). No code.
#pragma once

#if D2_WIFI_PLAY

#include <chrono>
#include <cstddef>
#include <cstdint>

#include "Source/D2Headers/D2SaveSize.h"

namespace Win32Posix::Wifi {

using std::chrono::hours;
using std::chrono::milliseconds;
using std::chrono::minutes;
using std::chrono::seconds;

// ---- versions ----
constexpr uint32_t kProtocol = 1;  // how the phones talk
constexpr uint32_t kRules = 1;     // raised whenever a change makes two versions play differently
constexpr uint32_t kCollect = 1;   // fetching a kept save; apart from kProtocol, so that it outlives an update

// ---- the door ----
constexpr uint16_t kPort = 41140;  // UDP and TCP; the search uses no other
constexpr int kMostPlayers = 8;
constexpr int kMostWaiting = 8;  // connections before admission
constexpr int kMostWaitingPerAddress = 2;
constexpr int kNewConnectionsAtOnce = 10;
constexpr int kNewConnectionsPerSecond = 10;  // after the first kNewConnectionsAtOnce
constexpr int kHandshakesAtOnce = 2;
constexpr seconds kHandshakeTime{10};
constexpr size_t kMostHandshakeBytes = 4096;
constexpr size_t kMostBeforeAdmission = 1024;  // a message
constexpr milliseconds kReadAfterFailure{300};
constexpr size_t kMostDrained = 0x4000;  // in that time
constexpr size_t kMostAddresses = 1024;  // in each of the host's lists by address
constexpr size_t kMostComeBack = 256;    // characters that may come back without a PIN
constexpr size_t kMostReported = 32;     // names, and versions, for the report: the newest
constexpr size_t kMostEvents = 256;      // that wait for the screens: the newest

// ---- PINs ----
constexpr int kPinDigits = 4;
constexpr int kPinTries = 20;
constexpr int kLongPinDigits = 8;  // after the first lockout
constexpr int kLongPinTries = 2000;
constexpr int kPinTriesPerAddress = 5;
constexpr minutes kPinWait{1};

// ---- the host's yes ----
constexpr int kMostAsks = 3;
constexpr int kMostAsksPerAddress = 1;
constexpr seconds kAskTime{60};
constexpr minutes kRefusedWait{1};

// ---- the connection ----
constexpr size_t kMostQueued = 0x100000;  // a guest, each direction, bundles not counted
constexpr seconds kQueueFullTime{10};
constexpr size_t kBundlePiece = 0x2000;  // never to be changed: Collect takes only pieces of this size
constexpr size_t kMostGameMessage = 0x204;
constexpr size_t kMostGamePacket = 0xFFF;  // towards a guest, packed: its head has twelve bits for the size
constexpr size_t kMostCollect = 1024;      // a Collect message, never to be changed: room for what later versions add
constexpr seconds kAliveEvery{2};
constexpr seconds kWeakAfter{10};
constexpr seconds kLostAfter{20};

// ---- the search ----
constexpr seconds kSearchEvery{1};
constexpr seconds kSearchFastFor{10};  // then every kSearchSlowEvery
constexpr seconds kSearchSlowEvery{3};
constexpr seconds kNothingFoundAfter{10};
constexpr seconds kGameGoneAfter{8};
constexpr seconds kAddressSilentAfter{5};
constexpr int kAsksPerAddress = 5;  // within kAddressSilentAfter
constexpr seconds kAnswerValidFor{10};  // after the question with its number
constexpr seconds kLookForWifiEvery{2};
constexpr size_t kSearchBytes = 512;  // the question exactly, the answer at most
constexpr int kSearchAnswersPerSecond = 20;
constexpr int kSearchAnswersPerAddress = 5;  // of these; a guest needs 4: broadcast, first address, gateway, Ask
constexpr int kMostGames = 32;
constexpr int kMostGamesPerAddress = 2;
constexpr size_t kMostCharacterName = 15;
constexpr size_t kMostGameName = 31;                       // characters
constexpr size_t kMostGameNameBytes = 4 * kMostGameName;  // as UTF-8
constexpr size_t kMostAppVersion = 31;

// ---- leaving and ending ----
constexpr minutes kHostAwayTime{2};
constexpr seconds kPauseWaitsForJoin{5};
constexpr seconds kEndWaitsForSaves{15};

// ---- saves ----
constexpr size_t kMostCharacter = D2_SAVE_FILE_MAX;
constexpr size_t kMostToJoin = 0xC000;  // the rest is room for what is picked up in the game (Tests/largest_character.py)
constexpr size_t kMostStash = 0x100000;
constexpr seconds kSaveEvery{60};
constexpr seconds kSavesBecomeOne{2};
constexpr int kHurriedSaves = 3;  // of each seat, at once: leaving the app asks three times; each comes back after kSavesBecomeOne
constexpr seconds kDiskFullRetry{10};
constexpr hours kKeptFor{30 * 24};
constexpr hours kKeptAtMost{90 * 24};  // after the save was made, however often Collect was refused
constexpr int kMuchGonePercent = 50;  // more of the items or stacks gone: the copy from before is kept beyond kCopiesKept
constexpr int kCopiesKept = 3;
constexpr size_t kMostCopiesShown = 100;  // on the file page: the newest, of all games
constexpr uint32_t kMostSaveNumber = 10000000;  // of one hosting
constexpr size_t kMostKeptSaves = 1000;         // in the host's frame file
constexpr size_t kMostDoneSecrets = 1000;       // there too: whose last save is confirmed

}  // namespace Win32Posix::Wifi

#endif
