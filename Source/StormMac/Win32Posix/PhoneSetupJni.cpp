// PhoneSetup: the calls from Android's setup screen (PhoneSetup.java), all from its UI thread.
// The build looks for the next include to leave d2_platform.h out of this unit (_reads_host in cmake/*-modern.cmake):
// its Winsock names clash with the host's sockets.
#if 0
#include "Source/StormMac/Win32Posix/Win32PosixHost.h"
#endif
#if defined(__ANDROID__)

#include <jni.h>
#include <stdio.h>
#include <sys/statvfs.h>
#include <time.h>

#include "Source/StormMac/Win32Posix/PhoneSetup.h"

using namespace PhoneSetup;

namespace {

// Never destroyed: its thread must not outlive it when the process exits.
Server& TheServer() {
    static Server* s_pServer = new Server;
    return *s_pServer;
}

std::string ToString(JNIEnv* pEnv, jstring sText) {
    const char* szText = sText ? pEnv->GetStringUTFChars(sText, nullptr) : nullptr;
    std::string s = szText ? szText : "";
    if (szText) {
        pEnv->ReleaseStringUTFChars(sText, szText);
    }
    return s;
}

int64_t NowMs() {
    struct timespec tNow = {};
    clock_gettime(CLOCK_BOOTTIME, &tNow);
    return tNow.tv_sec * 1000LL + tNow.tv_nsec / 1000000;
}

int64_t FreeBytes(const std::string& sPath) {
    struct statvfs tStat;
    return statvfs(sPath.c_str(), &tStat) == 0 ? (int64_t)tStat.f_bavail * (int64_t)tStat.f_frsize : 0;
}

std::string Quote(const std::string& sText) {
    std::string s = "\"";
    for (unsigned char c : sText) {
        if (c == '"' || c == '\\') {
            s += '\\';
            s += (char)c;
        } else if (c < 0x20) {
            char szCode[8];
            snprintf(szCode, sizeof(szCode), "\\u%04x", c);
            s += szCode;
        } else {
            s += (char)c;
        }
    }
    return s + "\"";
}

const char* StateName(State eState) {
    switch (eState) {
    case State::Stopped: return "stopped";
    case State::NoNetwork: return "nonetwork";
    case State::Waiting: return "waiting";
    case State::Copying: return "copying";
    case State::Missing: return "missing";
    case State::NoSpace: return "nospace";
    case State::BadFile: return "badfile";
    case State::Ready: return "ready";
    case State::Locked: return "locked";
    }
    return "stopped";
}

// As UTF-8 bytes: NewStringUTF takes only Java's own form of UTF-8 and aborts on anything else.
jbyteArray ToBytes(JNIEnv* pEnv, const std::string& s) {
    jbyteArray aBytes = pEnv->NewByteArray((jsize)s.size());
    if (aBytes) {
        pEnv->SetByteArrayRegion(aBytes, 0, (jsize)s.size(), (const jbyte*)s.data());
    }
    return aBytes;
}

}  // namespace

extern "C" {

JNIEXPORT jboolean JNICALL Java_com_d2pocket_app_PhoneSetup_start(JNIEnv* pEnv, jclass, jstring sDataDir,
                                                                 jstring sSaveDir, jstring sBackupDir) {
    Config tConfig;
    tConfig.sDataDir = ToString(pEnv, sDataDir);
    tConfig.sSaveDir = ToString(pEnv, sSaveDir);
    tConfig.sBackupDir = ToString(pEnv, sBackupDir);
    tConfig.pfnNowMs = NowMs;
    tConfig.pfnFreeBytes = FreeBytes;
    return TheServer().Start(tConfig);
}

JNIEXPORT void JNICALL Java_com_d2pocket_app_PhoneSetup_stop(JNIEnv*, jclass) {
    TheServer().Stop();
}

JNIEXPORT void JNICALL Java_com_d2pocket_app_PhoneSetup_setForeground(JNIEnv*, jclass, jboolean bForeground) {
    TheServer().SetForeground(bForeground);
}

JNIEXPORT void JNICALL Java_com_d2pocket_app_PhoneSetup_cancel(JNIEnv*, jclass) {
    TheServer().Cancel();
}

JNIEXPORT void JNICALL Java_com_d2pocket_app_PhoneSetup_sendAgain(JNIEnv*, jclass) {
    TheServer().SendAgain();
}

JNIEXPORT jbyteArray JNICALL Java_com_d2pocket_app_PhoneSetup_statusJson(JNIEnv* pEnv, jclass) {
    const Status t = TheServer().GetStatus();
    std::string s = std::string("{\"state\":\"") + StateName(t.eState) + "\"";
    s += t.bHaveAll ? ",\"haveAll\":true" : ",\"haveAll\":false";
    s += ",\"title\":" + Quote(t.sTitle) + ",\"text\":" + Quote(t.sText) + ",\"note\":" + Quote(t.sNote);
    s += ",\"steps\":[" + Quote(t.aSteps[0]) + "," + Quote(t.aSteps[1]) + "," + Quote(t.aSteps[2]) + "]";
    s += ",\"address\":" + Quote(t.sAddress) + ",\"pin\":" + Quote(t.sPin);
    s += ",\"current\":" + Quote(t.sCurrent) + ",\"progress\":" + Quote(t.sProgress);
    s += ",\"done\":" + std::to_string(t.nDone) + ",\"count\":" + std::to_string(t.nCount);
    s += ",\"bytes\":" + std::to_string(t.nBytes) + ",\"totalBytes\":" + std::to_string(t.nTotalBytes) + "}";
    return ToBytes(pEnv, s);
}

JNIEXPORT jboolean JNICALL Java_com_d2pocket_app_PhoneSetup_hasAllFiles(JNIEnv* pEnv, jclass, jstring sDataDir) {
    return HasAllFiles(ToString(pEnv, sDataDir));
}

JNIEXPORT jbyteArray JNICALL Java_com_d2pocket_app_PhoneSetup_checkFilesJson(JNIEnv* pEnv, jclass, jstring sDataDir) {
    const std::string sDir = ToString(pEnv, sDataDir);
    std::string s = "[";
    for (int i = 0; i < kFileCount; ++i) {
        const FileState eState = CheckFile(sDir, i);
        s += i ? ",{" : "{";
        s += "\"file\":" + Quote(kFiles[i].szFile);
        s += kFiles[i].bOptional ? ",\"optional\":true" : ",\"optional\":false";
        s += eState == FileState::Whole     ? ",\"state\":\"whole\"}"
             : eState == FileState::Damaged ? ",\"state\":\"damaged\"}"
                                            : ",\"state\":\"missing\"}";
    }
    return ToBytes(pEnv, s + "]");
}

}  // extern "C"

#endif  // defined(__ANDROID__)
