// Wi-Fi play: the PIN and the limits on trying it (WifiPin.h), with a made-up clock and made-up random numbers.
#include <algorithm>
#include <atomic>
#include <set>
#include <string>
#include <thread>
#include <vector>

#include "Source/StormMac/Win32Posix/Tests/WifiEmpty.h"
#include "Source/StormMac/Win32Posix/WifiPin.h"
#include "Source/StormMac/Win32Posix/WifiTls.h"

using namespace std::chrono_literals;
using namespace Win32Posix::Wifi::Tls;
using Answer = PinBook::Answer;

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

void Win32Posix::Wifi::Tls::Wipe(std::string* psText) {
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

static void TestLimits() {
    PinBook tBook;
    const PinBook::Time tNow{};
    PinBook::Ticket tOld, tTicket;
    const auto fnTry = [&](uint32_t nAddress, PinBook::Time tWhen) {
        return tBook.Ask(nAddress, tWhen, &tTicket) == Answer::Yes && tBook.Count(nAddress, tWhen, &tTicket);
    };
    // A PIN changed while someone was trying it: that try is worth nothing, right or wrong.
    tBook.NewPin();
    CHECK(tBook.Ask(1, tNow, &tOld) == Answer::Yes && tOld.sPin == tBook.Pin());
    tBook.NewPin();
    CHECK(!tBook.Count(1, tNow, &tOld) && !tBook.Right(1, &tOld) && tBook.Tries() == 0);
    // Five from one address, then a minute's wait, for this address only.
    CHECK(tBook.Ask(1, tNow, &tOld) == Answer::Yes);
    for (int i = 0; i < 5; i++)
        CHECK(fnTry(1, tNow));
    CHECK(tBook.Ask(1, tNow + 59s, &tTicket) == Answer::Wait && !tBook.Count(1, tNow + 59s, &tOld));
    CHECK(tBook.Ask(2, tNow, &tTicket) == Answer::Yes);
    CHECK(tBook.Ask(1, tNow + 60s, &tTicket) == Answer::Yes && tBook.Count(1, tNow + 60s, &tTicket));
    // The right PIN gives its try back, and the address starts anew.
    CHECK(tBook.Tries() == 6 && tBook.Right(1, &tTicket) && tBook.Tries() == 5);
    for (int i = 0; i < 5; i++)
        CHECK(fnTry(1, tNow + 60s));
    CHECK(!tBook.Count(1, tNow + 60s, &tOld) && tBook.Tries() == 10);
    // Twenty in all, then nobody, whatever the time.
    for (uint32_t i = 0; i < 10; i++)
        CHECK(!tBook.Locked() && fnTry(100 + i, tNow));
    CHECK(tBook.Locked() && !tBook.Count(200, tNow, &tOld) && tBook.Ask(200, tNow + 24h, &tOld) == Answer::TooMany);
    // One that was under way when the last try was used up may still turn out right.
    CHECK(tBook.Right(109, &tTicket) && !tBook.Locked() && tBook.Count(200, tNow, &tOld) && tBook.Locked());
    // From then on eight digits and two thousand tries, also after yet another new PIN.
    for (int i = 0; i < 3; i++) {
        CHECK(IsDigits(tBook.NewPin(), 8) && IsDigits(tBook.NewPin(), 8) && tBook.Tries() == 0);
        int nCounted = 0;
        for (uint32_t n = 0; n < 3000; n++)
            nCounted += fnTry(n, tNow);
        CHECK(nCounted == 2000 && tBook.Locked());
    }
}

// One ticket is one try, and gives back one.
static void TestTicket() {
    PinBook tBook;
    tBook.NewPin();
    PinBook::Ticket tTicket, tOther;
    CHECK(tBook.Ask(1, {}, &tTicket) == Answer::Yes && !tBook.Right(1, &tTicket) && tBook.Tries() == 0);
    CHECK(tBook.Count(1, {}, &tTicket) && !tBook.Count(1, {}, &tTicket) && tBook.Tries() == 1);
    CHECK(tBook.Ask(2, {}, &tOther) == Answer::Yes && tBook.Count(2, {}, &tOther) && tBook.Tries() == 2);
    CHECK(tBook.Right(1, &tTicket) && tBook.Tries() == 1);
    for (int i = 0; i < 5; i++)
        CHECK(!tBook.Right(1, &tTicket) && !tBook.Count(1, {}, &tTicket));
    CHECK(tBook.Tries() == 1);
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

// Many at once, never more than twenty wrong ones in all.
static void TestAtOnce() {
    for (int nRound = 0; nRound < 200; nRound++) {
        PinBook tBook;
        tBook.NewPin();
        std::atomic<int> nCounted{0}, nRight{0};
        std::vector<std::thread> aThreads;
        for (uint32_t nThread = 0; nThread < 4; nThread++)
            aThreads.emplace_back([&, nThread] {
                for (uint32_t i = 0; i < 20; i++) {
                    PinBook::Ticket tTicket;
                    const uint32_t nAddress = nThread * 100 + i;
                    if (tBook.Ask(nAddress, {}, &tTicket) != Answer::Yes || !tBook.Count(nAddress, {}, &tTicket))
                        continue;
                    if (i % 4 == 0)
                        nRight += tBook.Right(nAddress, &tTicket);
                    else
                        nCounted++;
                }
            });
        for (std::thread& t : aThreads)
            t.join();
        CHECK(nCounted <= 20 && tBook.Tries() == nCounted);
    }
}

int main() {
    TestPin();
    TestLimits();
    TestTicket();
    TestWiped();
    TestAtOnce();
    return Result();
}
