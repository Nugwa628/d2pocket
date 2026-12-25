// Wi-Fi play, test builds only (D2_WIFI_KILL_POINTS): this process ends by itself at a named moment of saving, so that a bench can
// go through all of them. In every other build Moment only calls what it is given. D2_WIFI_KILL is
//   count:<folder>                          every moment as a line "<kind> <number> <name>" in <folder>/kill-<pid>.log
//   <kind>:<number>[:<when>[:<folder>]]     SIGKILL at that one; when is before (default), after, or half (write only)
#pragma once

#if D2_WIFI_PLAY

#include <string>

#if D2_WIFI_KILL_POINTS
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/syscall.h>
#include <unistd.h>

#include <mutex>
#endif

namespace Win32Posix::Wifi::KillPoint {

enum class Kind { Write, Sync, Rename, Message };

#if D2_WIFI_KILL_POINTS

struct State {
    enum class When { Before, Half, After };
    bool bCount = false, bKill = false;
    Kind eKind = Kind::Write;
    When eWhen = When::Before;
    long nAt = 0, anNow[4] = {};
    std::string sFolder;
    std::mutex tLock;
};
inline const char* NameOf(Kind e) { return e == Kind::Write ? "write" : e == Kind::Sync ? "sync" : e == Kind::Rename ? "rename" : "message"; }

[[noreturn]] inline void Bad(const char* szValue) {
    fprintf(stderr, "D2_WIFI_KILL is not right: %s\n", szValue);
    _exit(2);
}
inline State* Read() {
    State* p = new State;
    const char* szValue = getenv("D2_WIFI_KILL");
    std::string s = szValue ? szValue : "";
    if (s.empty()) {
        return p;
    }
    bool bMore = true;
    const auto Next = [&] {
        const size_t n = s.find(':');
        const std::string sPart = s.substr(0, n);
        bMore = n != std::string::npos;
        s = bMore ? s.substr(n + 1) : "";
        return sPart;
    };
    const std::string sKind = Next();
    if (sKind == "count") {
        p->bCount = true;
        p->sFolder = s;
    } else {
        int nKind = 0;
        while (nKind < 4 && sKind != NameOf((Kind)nKind)) {
            nKind++;
        }
        const std::string sAt = bMore ? Next() : "";
        if (nKind == 4 || sAt.empty() || sAt.size() > 9 || sAt.find_first_not_of("0123456789") != std::string::npos || atol(sAt.c_str()) < 1) {
            Bad(szValue);
        }
        p->bKill = true;
        p->eKind = (Kind)nKind;
        p->nAt = atol(sAt.c_str());
        if (bMore) {
            const std::string sWhen = Next();
            if (sWhen != "before" && sWhen != "after" && !(sWhen == "half" && p->eKind == Kind::Write)) {
                Bad(szValue);
            }
            p->eWhen = sWhen == "before" ? State::When::Before : sWhen == "after" ? State::When::After : State::When::Half;
            if (bMore) {
                p->sFolder = s;
                bMore = !s.empty();
                if (!bMore) {
                    Bad(szValue);
                }
            }
        }
    }
    if ((p->bCount || !p->sFolder.empty()) && access(p->sFolder.c_str(), W_OK | X_OK) != 0) {
        Bad(szValue);
    }
    return p;
}
inline State& The() {
    static State* s_p = Read();
    return *s_p;
}
inline const bool g_bRead = (The(), true);  // at the start of the program, so a wrong value is noticed

inline void Say(const State& t, Kind e, long n, const char* szName, bool bLast) {
    if (t.sFolder.empty()) {
        return;
    }
    std::string sName = szName;
    if (!sName.empty() && sName.back() == '/') {
        sName.pop_back();
    }
    const std::string sPath = t.sFolder + "/kill-" + std::to_string(getpid()) + ".log";
    const std::string sLine = std::string(NameOf(e)) + " " + std::to_string(n) + " " + sName + "\n";
    const long nFd = syscall(SYS_openat, AT_FDCWD, sPath.c_str(), O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC, 0600);
    if (nFd < 0 || syscall(SYS_write, nFd, sLine.data(), sLine.size()) != (long)sLine.size() || (bLast && syscall(SYS_fsync, nFd) != 0)) {
        Bad("its log can't be written");
    }
    syscall(SYS_close, nFd);
}

// szName: of the file or folder without its folder, or of the message. fnHalf writes the first half; for the other kinds it is never called.
template <class Fn, class Half>
auto Moment(Kind e, const char* szName, Fn fn, Half fnHalf) {
    State& t = The();
    if (!t.bCount && !t.bKill) {
        return fn();
    }
    const std::lock_guard<std::mutex> tGuard(t.tLock);
    const int nErrorBefore = errno;
    const long n = ++t.anNow[(int)e];
    const bool bNow = t.bKill && t.eKind == e && t.nAt == n;
    const auto Kill = [&] {
        Say(t, e, n, szName, true);
        syscall(SYS_kill, getpid(), SIGKILL);
        _exit(3);
    };
    if (t.bCount) {
        Say(t, e, n, szName, false);
    }
    if (bNow && t.eWhen == State::When::Before) {
        Kill();
    }
    if (bNow && t.eWhen == State::When::Half) {
        fnHalf();
        Kill();
    }
    errno = nErrorBefore;
    const auto tResult = fn();
    if (bNow) {
        Kill();
    }
    return tResult;
}
template <class Fn>
auto Moment(Kind e, const char* szName, Fn fn) {
    return Moment(e, szName, fn, [] {});
}

#else

template <class Fn, class... Half>
auto Moment(Kind, const char*, Fn fn, Half...) {
    return fn();
}

#endif

}  // namespace Win32Posix::Wifi::KillPoint

#endif
