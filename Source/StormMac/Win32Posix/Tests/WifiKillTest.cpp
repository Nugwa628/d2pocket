// The kill points of test builds (WifiKill.h): what they log, where they kill, and that a wrong value ends the program.
#if D2_WIFI_PLAY

#include "Source/StormMac/Win32Posix/WifiKill.h"

#include "Source/StormMac/Win32Posix/Tests/WifiSavesMade.h"

#if !D2_WIFI_KILL_POINTS
#error "this test needs D2_WIFI_KILL_POINTS"
#endif

namespace {

constexpr const char* kMe = "/proc/self/exe";

// One save and one message, in a program of its own.
int Play() {
    const std::string s = Path("private/One");
    const int nError = FrameFile::Save(s, Bytes(1000, 7));
    const int nSent = KillPoint::Moment(KillPoint::Kind::Message, "bundle", [] { return printf("sent\n"); });
    fflush(stdout);
    return nError || nSent != 5 ? 9 : 0;
}
struct Ended {
    int nExit, nSignal;
    std::string sLog;
};
Ended Run(const char* szValue) {
    NewPhone();
    mkdir(Path("log").c_str(), 0755);
    std::string s = szValue;
    if (const size_t n = s.find('@'); n != std::string::npos) {
        s = s.substr(0, n) + Path("log") + s.substr(n + 1);
    }
    fflush(nullptr);
    const pid_t nPid = fork();
    if (!nPid) {
        setenv("D2_WIFI_KILL", s.c_str(), 1);
        execl(kMe, "test", "play", g_sRoot.c_str(), (char*)nullptr);
        _exit(99);
    }
    int nStatus = 0;
    waitpid(nPid, &nStatus, 0);
    const Bytes a = Get("log/kill-" + std::to_string(nPid) + ".log");
    return {WIFEXITED(nStatus) ? WEXITSTATUS(nStatus) : -1, WIFSIGNALED(nStatus) ? WTERMSIG(nStatus) : 0, std::string(a.begin(), a.end())};
}

}  // namespace

int main(int nArgs, char** aszArgs) {
    if (nArgs == 3) {
        g_sRoot = aszArgs[2];
        return Play();
    }
    MakeWorld("wifi-kill-points-test");
    const Ended tCount = Run("count:@");
    CHECK(tCount.nExit == 0 && tCount.sLog == "write 1 One.d2pnew\nsync 1 One.d2pnew\nrename 1 One\nsync 2 private\nmessage 1 bundle\n");
    CHECK(Get("private/One").size() == 1000);
    CHECK(Run("").nExit == 0 && List("log").empty());
    const struct {
        const char* szValue;
        const char* szLog;
        size_t nNew, nOne;
    } aKills[] = {{"write:1::@", "", 0, 0},
                  {"write:1:before:@", "write 1 One.d2pnew\n", 0, 0},
                  {"write:1:half:@", "write 1 One.d2pnew\n", 500, 0},
                  {"write:1:after:@", "write 1 One.d2pnew\n", 1000, 0},
                  {"sync:1:before:@", "sync 1 One.d2pnew\n", 1000, 0},
                  {"rename:1", "", 1000, 0},
                  {"rename:1:after:@", "rename 1 One\n", 0, 1000},
                  {"sync:2:after:@", "sync 2 private\n", 0, 1000},
                  {"message:1:before:@", "message 1 bundle\n", 0, 1000},
                  {"message:1:after:@", "message 1 bundle\n", 0, 1000}};
    for (const auto& t : aKills) {
        const Ended e = Run(t.szValue);
        const bool bWrong = strstr(t.szValue, "::") != nullptr;
        CHECK(bWrong ? e.nExit > 0 : e.nSignal == SIGKILL);
        CHECK(e.sLog == t.szLog && Get("private/One.d2pnew").size() == t.nNew && Get("private/One").size() == t.nOne);
    }
    CHECK(Run("write:2").nExit == 0);
    for (const char* sz : {"x", "count", "count:", "count:/not/there", "write", "write:", "write:0", "write:-1", "write:1x", "write:1:", "write:1:now", "sync:1:half",
                           "message:1:half", "rename:1:half", "write:1:before:", "write:1:before:/not/there", "Write:1", " write:1"}) {
        const Ended e = Run(sz);
        CHECK(e.nExit > 0 && Get("private/One").empty() && List("private").empty());
        if (e.nExit <= 0) {
            printf("  for \"%s\"\n", sz);
        }
    }
    return EndWorld();
}

#endif
