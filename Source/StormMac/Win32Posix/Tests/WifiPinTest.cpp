// Wi-Fi play: the PIN and the limits on trying it (WifiPin.h), with a made-up clock and made-up random numbers.
#include <algorithm>
#include <atomic>
#include <mutex>
#include <set>
#include <string>
#include <thread>
#include <vector>

#include "Source/StormMac/Win32Posix/Tests/WifiEmpty.h"
#include "Source/StormMac/Win32Posix/WifiAddresses.h"
#include "Source/StormMac/Win32Posix/WifiPin.h"
#include "Source/StormMac/Win32Posix/WifiTls.h"

using namespace std::chrono_literals;
using namespace Win32Posix::Wifi::Tls;
using Answer = PinBook::Answer;
using Lock = PinBook::Lock;

static uint32_t g_nRandom = 1;
static int g_nRandomLeft = -1;  // calls until there are no more random numbers; -1: never

bool Win32Posix::Wifi::Tls::Random(uint8_t* p, size_t n) {
    for (; n > 0; n--) {
        if (g_nRandomLeft == 0)
            return false;
        g_nRandomLeft -= g_nRandomLeft > 0;
        *p++ = uint8_t((g_nRandom = g_nRandom * 1103515245 + 12345) >> 16);
    }
    return true;
}

static std::vector<std::string> g_asWiped;
static std::mutex g_tWiped;

void Win32Posix::Wifi::Tls::Wipe(std::string* psText) {
    const std::lock_guard<std::mutex> tLock(g_tWiped);
    g_asWiped.push_back(*psText);
    psText->assign(psText->size(), '\0');
}

static bool IsDigits(const std::string& s, size_t n) { return s.size() == n && s.find_first_not_of("0123456789") == std::string::npos; }

static void TestPin() {
    PinBook tBook;
    PinBook::Ticket tTicket;
    CHECK(tBook.Locked() && tBook.Pin().empty() && tBook.Ask(1, {}, &tTicket) == Answer::TooMany && !tBook.Count(1, {}, &tTicket) && !tBook.Right(1, &tTicket));
    int aCount[10] = {};
    std::set<std::string> aSeen;
    for (int i = 0; i < 80000; i++) {
        const std::string sPin = tBook.NewPin();
        CHECK(IsDigits(sPin, 4) && sPin == tBook.Pin());
        aSeen.insert(sPin);
        for (const char c : sPin)
            aCount[c - '0']++;
    }
    for (const int n : aCount)
        CHECK(n > 31500 && n < 32500);
    CHECK(aSeen.size() > 8000 && aSeen.begin()->front() == '0');
    // Without random numbers there is no PIN, and nobody gets in with an empty one.
    for (int nLeft = 0; nLeft < 4; nLeft++) {
        g_nRandomLeft = nLeft;
        CHECK(tBook.NewPin().empty() && tBook.Pin().empty() && tBook.Locked() && tBook.Ask(1, {}, &tTicket) == Answer::TooMany);
    }
    g_nRandomLeft = -1;
    CHECK(IsDigits(tBook.NewPin(), 4) && !tBook.Locked());
}

// One wrong try; false: it was refused before anything was looked at.
static bool TryWrong(PinBook& tBook, uint32_t nAddress, PinBook::Time tNow = {}, Lock* pe = nullptr) {
    PinBook::Ticket t;
    if (tBook.Ask(nAddress, tNow, &t) != Answer::Yes || !tBook.Count(nAddress, tNow, &t))
        return false;
    const Lock e = tBook.Wrong(&t);
    if (pe)
        *pe = e;
    return true;
}

static void TestLimits() {
    PinBook tBook;
    const PinBook::Time tNow{};
    PinBook::Ticket tOld, tTicket;
    // A PIN changed while someone was trying it: that try is worth nothing, right or wrong.
    tBook.NewPin();
    CHECK(tBook.Ask(1, tNow, &tOld) == Answer::Yes && tOld.sPin == tBook.Pin() && tBook.IsCurrent(tOld));
    tBook.NewPin();
    CHECK(!tBook.IsCurrent(tOld) && !tBook.Count(1, tNow, &tOld) && !tBook.Right(1, &tOld) && tBook.Tries() == 0);
    // Five from one address, then a minute's wait, for this address only.
    CHECK(tBook.Ask(1, tNow, &tOld) == Answer::Yes);
    for (int i = 0; i < 5; i++)
        CHECK(TryWrong(tBook, 1));
    CHECK(tBook.Ask(1, tNow + 59s, &tTicket) == Answer::Wait && !tBook.Count(1, tNow + 59s, &tOld));
    CHECK(tBook.Ask(2, tNow, &tTicket) == Answer::Yes);
    CHECK(tBook.Ask(1, tNow + 60s, &tTicket) == Answer::Yes && tBook.Count(1, tNow + 60s, &tTicket));
    // The right PIN gives its try back, and the address starts anew.
    CHECK(tBook.Tries() == 6 && tBook.Right(1, &tTicket) && tBook.Tries() == 5 && tBook.IsCurrent(tTicket));
    for (int i = 0; i < 5; i++)
        CHECK(TryWrong(tBook, 1, tNow + 60s));
    CHECK(!tBook.Count(1, tNow + 60s, &tOld) && tBook.Tries() == 10);
    // Twenty in all; the last one makes the PIN longer by itself.
    Lock e = Lock::No;
    const std::string sShort = tBook.Pin();
    for (uint32_t i = 0; i < 10; i++)
        CHECK(e == Lock::No && tBook.Pin() == sShort && !tBook.IsLong() && TryWrong(tBook, 100 + i, tNow, &e));
    CHECK(e == Lock::Longer && tBook.IsLong() && !tBook.Locked() && IsDigits(tBook.Pin(), 8) && tBook.Tries() == 0);
    // From then on eight digits and two thousand tries, then nobody, whatever the time; only the host's new PIN gives more.
    for (int i = 0; i < 3; i++) {
        int nCounted = 0;
        const std::string sLong = tBook.Pin();
        for (uint32_t n = 0; n < 3000; n++)
            nCounted += TryWrong(tBook, n, tNow, &e);
        CHECK(nCounted == 2000 && e == Lock::UsedUp && tBook.Locked() && tBook.Pin() == sLong);
        CHECK(tBook.Ask(9000, tNow + 24h, &tOld) == Answer::TooMany && !tBook.Count(9000, tNow, &tOld));
        CHECK(IsDigits(tBook.NewPin(), 8) && IsDigits(tBook.NewPin(), 8) && tBook.Tries() == 0);
    }
}

// Tries that have begun and aren't over take no more from the PIN than they may turn out to be.
static void TestOpen() {
    for (const bool bHostChanges : {false, true}) {
        PinBook tBook;
        tBook.NewPin();
        for (uint32_t i = 0; i < 18; i++)
            CHECK(TryWrong(tBook, i));
        PinBook::Ticket tStranger, tHonest, tThird;
        CHECK(tBook.Ask(100, {}, &tStranger) == Answer::Yes && tBook.Ask(101, {}, &tHonest) == Answer::Yes && tBook.Ask(102, {}, &tThird) == Answer::Yes);
        CHECK(tBook.Count(100, {}, &tStranger) && tBook.Count(101, {}, &tHonest) && !tBook.Count(102, {}, &tThird));
        CHECK(!tBook.Locked() && tBook.Ask(102, {}, &tThird) == Answer::Wait);
        CHECK(tBook.Wrong(&tStranger) == Lock::No && tBook.Right(101, &tHonest) && tBook.Tries() == 19);
        // The last one is under way: it alone decides, unless the host changes the PIN before.
        CHECK(tBook.Ask(103, {}, &tThird) == Answer::Yes && tBook.Count(103, {}, &tThird));
        if (bHostChanges)
            CHECK(IsDigits(tBook.NewPin(), 4) && !tBook.IsLong());
        CHECK(tBook.Wrong(&tThird) == (bHostChanges ? Lock::No : Lock::Longer) && tBook.IsLong() == !bHostChanges && tBook.Tries() == 0);
        CHECK(tBook.Wrong(&tThird) == Lock::No && !tBook.Right(103, &tThird));
        // What is left in all.
        int nCounted = 0, nLonger = 0, nUsedUp = 0;
        for (uint32_t i = 0; i < 5000; i++) {
            Lock e = Lock::No;
            nCounted += TryWrong(tBook, 1000 + i, {}, &e);
            nLonger += e == Lock::Longer;
            nUsedUp += e == Lock::UsedUp;
        }
        CHECK(nCounted == (bHostChanges ? 2020 : 2000) && nLonger == int(bHostChanges) && nUsedUp == 1);
    }
}

// One ticket is one try, and ends once.
static void TestTicket() {
    PinBook tBook;
    tBook.NewPin();
    PinBook::Ticket tTicket, tOther;
    CHECK(tBook.Ask(1, {}, &tTicket) == Answer::Yes && !tBook.Right(1, &tTicket) && tBook.Wrong(&tTicket) == Lock::No && tBook.Tries() == 0);
    CHECK(tBook.Count(1, {}, &tTicket) && !tBook.Count(1, {}, &tTicket) && tBook.Tries() == 1);
    CHECK(tBook.Ask(2, {}, &tOther) == Answer::Yes && tBook.Count(2, {}, &tOther) && tBook.Tries() == 2);
    CHECK(tBook.Right(1, &tTicket) && tBook.Tries() == 1);
    for (int i = 0; i < 30; i++)
        CHECK(!tBook.Right(1, &tTicket) && !tBook.Count(1, {}, &tTicket) && tBook.Wrong(&tTicket) == Lock::No);
    CHECK(tBook.Tries() == 1 && !tBook.IsLong());
}

// No PIN stays in memory that nobody needs any more.
static void TestWiped() {
    const auto fnCount = [](const std::string& s) { return std::count(g_asWiped.begin(), g_asWiped.end(), s); };
    std::string sFirst, sSecond;
    {
        PinBook tBook;
        sFirst = tBook.NewPin();
        {
            PinBook::Ticket tTicket;
            CHECK(tBook.Ask(1, {}, &tTicket) == Answer::Yes);
            g_asWiped.clear();
            CHECK(tBook.Ask(1, {}, &tTicket) == Answer::Yes && fnCount(sFirst) == 1);
        }
        CHECK(fnCount(sFirst) == 2);
        g_asWiped.clear();
        sSecond = tBook.NewPin();
        CHECK(sFirst != sSecond && fnCount(sFirst) == 1 && fnCount(sSecond) == 0);
    }
    CHECK(fnCount(sSecond) == 1);
}

// Many at once: exactly twenty wrong ones, then exactly two thousand; the right ones between them take nothing.
static void TestAtOnce() {
    for (int nRound = 0; nRound < 20; nRound++) {
        PinBook tBook;
        tBook.NewPin();
        std::atomic<int> aWrong[2] = {}, nLonger{0}, nUsedUp{0}, nLostRight{0};
        std::vector<std::thread> aThreads;
        for (uint32_t nThread = 0; nThread < 4; nThread++)
            aThreads.emplace_back([&, nThread] {
                for (uint32_t i = 0; i < 4000 && nUsedUp == 0; i++) {
                    PinBook::Ticket tTicket;
                    const uint32_t nAddress = nThread * 10000 + i;
                    if (tBook.Ask(nAddress, {}, &tTicket) != Answer::Yes || !tBook.Count(nAddress, {}, &tTicket))
                        continue;
                    const bool bLong = tTicket.sPin.size() == 8;
                    if (i % 4 == 0) {
                        nLostRight += !tBook.Right(nAddress, &tTicket) && tBook.IsCurrent(tTicket);
                        continue;
                    }
                    const bool bCounts = tBook.IsCurrent(tTicket);
                    const Lock e = tBook.Wrong(&tTicket);
                    aWrong[bLong] += bCounts;
                    nLonger += e == Lock::Longer;
                    nUsedUp += e == Lock::UsedUp;
                }
            });
        for (std::thread& t : aThreads)
            t.join();
        CHECK(aWrong[0] == 20 && aWrong[1] == 2000 && nLonger == 1 && nUsedUp == 1 && nLostRight == 0 && tBook.Locked());
    }
}

// A full list by address: what is worth nothing goes first, then the oldest of little worth, and what has to stay stays.
static void TestAddresses() {
    using Win32Posix::Wifi::Addresses;
    using Win32Posix::Wifi::Worth;
    constexpr uint32_t kMost = Win32Posix::Wifi::kMostAddresses;
    const auto fnWorth = [](Worth e) { return e; };
    Addresses<Worth> t;
    for (uint32_t i = 0; i < kMost; i++)
        *t.Get(5000 - i, fnWorth) = i == 0 ? Worth::Everything : i == 700 ? Worth::Nothing : Worth::Little;
    CHECK(t.Size() == kMost && t.HasRoom(fnWorth) && *t.Get(5000, fnWorth) == Worth::Everything && t.Size() == kMost);
    *t.Get(1, fnWorth) = Worth::Everything;
    CHECK(t.Size() == kMost && !t.Find(4300) && t.Find(4999));
    *t.Get(2, fnWorth) = Worth::Everything;
    CHECK(t.Size() == kMost && !t.Find(4999) && t.Find(4998) && t.Find(5000));
    for (uint32_t i = 3; i < kMost; i++)
        *t.Get(i, fnWorth) = Worth::Everything;
    CHECK(t.Size() == kMost && !t.HasRoom(fnWorth) && !t.Get(6000, fnWorth) && t.Find(5000) && t.Find(1) && t.Size() == kMost);
}

// Tries from more addresses than are kept in mind: not one more in all, and nobody gets out of the minute's wait.
static void TestManyAddresses() {
    PinBook tBook;
    PinBook::Ticket tTicket;
    const PinBook::Time tNow{};
    const auto fnTry = [&](uint32_t nAddress) { return TryWrong(tBook, nAddress, tNow); };
    tBook.NewPin();
    for (uint32_t i = 0; i < 20; i++)
        CHECK(fnTry(i));
    CHECK(IsDigits(tBook.Pin(), 8));
    for (int i = 0; i < 4; i++)
        CHECK(fnTry(7));
    for (int i = 0; i < 5; i++)
        CHECK(fnTry(8));
    CHECK(tBook.Ask(8, tNow + 59s, &tTicket) == Answer::Wait);
    int nCounted = 9;
    for (uint32_t i = 0; i < 1500; i++)
        nCounted += fnTry(1000 + i);
    CHECK(nCounted == 1509 && tBook.Tries() == 1509 && tBook.Places() == Win32Posix::Wifi::kMostAddresses);
    CHECK(tBook.Ask(8, tNow + 59s, &tTicket) == Answer::Wait);
    // The one with four tries was dropped as the oldest: it may try five times again, and all of them count.
    for (int i = 0; i < 9; i++)
        nCounted += fnTry(7);
    CHECK(nCounted == 1514 && tBook.Ask(7, tNow, &tTicket) == Answer::Wait);
    for (uint32_t i = 0; i < 3000; i++)
        nCounted += fnTry(10000 + i);
    CHECK(nCounted == 2000 && tBook.Locked());
}

int main() {
    TestAddresses();
    TestManyAddresses();
    TestPin();
    TestLimits();
    TestOpen();
    TestTicket();
    TestWiped();
    TestAtOnce();
    return Result();
}
