// Wi-Fi play: the network, the locks and the notification on Android (WifiDevice.h), with WifiService.java.
#if 0  // the build looks for this include and then leaves d2_platform.h out (_reads_host in cmake/linux-modern.cmake)
#include "Source/StormMac/Win32Posix/Win32PosixHost.h"
#endif
#if D2_WIFI_PLAY && defined(__ANDROID__)

#if D2_WIFI_TEST
#include <SDL3/SDL_init.h>
#endif
#include <android/log.h>
#include <android/multinetwork.h>
#include <arpa/inet.h>
#include <ifaddrs.h>
#include <jni.h>
#include <net/if.h>
#include <netinet/in.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

#include <algorithm>
#include <map>
#include <sstream>
#include <thread>

#include "Source/StormMac/Win32Posix/WifiDevice.h"
#include "Source/StormMac/Win32Posix/WifiHolders.h"
#include "Source/StormMac/Win32Posix/WifiPlay.h"

namespace Win32Posix::Wifi::Device {

namespace {

// Set once, while the library loads: a thread of our own would not find the app's classes.
struct Java {
    JavaVM* pVm = nullptr;
    jclass tService = nullptr;
    jmethodID nHold = nullptr;
    jmethodID nNeedAsking = nullptr;
    jmethodID nAskNotifications = nullptr;
    jmethodID nBatteryRestricted = nullptr;
    jmethodID nNetworks = nullptr;
} g_tJava;

// Android ends an app whose thread ends without this.
struct Attached {
    ~Attached() {
        if (pVm) {
            pVm->DetachCurrentThread();
        }
    }
    JavaVM* pVm = nullptr;
};

// For any thread; nullptr when Android has no room for it.
JNIEnv* Env() {
    JNIEnv* pEnv = nullptr;
    if (g_tJava.pVm->GetEnv(reinterpret_cast<void**>(&pEnv), JNI_VERSION_1_6) == JNI_OK) {
        return pEnv;
    }
    if (g_tJava.pVm->AttachCurrentThread(&pEnv, nullptr) != JNI_OK) {
        __android_log_print(ANDROID_LOG_ERROR, "D2Pocket", "Wi-Fi: this thread could not call Android");
        return nullptr;
    }
    thread_local Attached s_tAttached;
    s_tAttached.pVm = g_tJava.pVm;
    return pEnv;
}

bool Threw(JNIEnv* pEnv) {
    if (!pEnv->ExceptionCheck()) {
        return false;
    }
    pEnv->ExceptionDescribe();
    pEnv->ExceptionClear();
    return true;
}

bool IsTrue(jmethodID nMethod) {
    JNIEnv* pEnv = Env();
    const bool bTrue = pEnv && pEnv->CallStaticBooleanMethod(g_tJava.tService, nMethod);
    return pEnv && !Threw(pEnv) && bTrue;
}

struct Named {
    bool bWifi = false;
    uint64_t nNetwork = 0;
    uint32_t nGateway = 0;
};

// The interfaces of all networks Android names. False: it did not say.
bool Networks(std::map<std::string, Named>* paNamed) {
    JNIEnv* pEnv = Env();
    if (!pEnv) {
        return false;
    }
    const auto sLines = static_cast<jstring>(pEnv->CallStaticObjectMethod(g_tJava.tService, g_tJava.nNetworks));
    if (Threw(pEnv) || !sLines) {
        return false;
    }
    std::string sText(static_cast<size_t>(pEnv->GetStringUTFLength(sLines)), '\0');
    pEnv->GetStringUTFRegion(sLines, 0, pEnv->GetStringLength(sLines), sText.data());
    pEnv->DeleteLocalRef(sLines);
    std::istringstream tText(sText);
    Named tNamed;
    std::string sName;
    while (tText >> tNamed.bWifi >> tNamed.nNetwork >> tNamed.nGateway >> sName) {
        (*paNamed)[sName] = tNamed;
    }
    return true;
}

uint32_t Number(const sockaddr* p) {
    sockaddr_in t;
    memcpy(&t, p, sizeof t);
    return ntohl(t.sin_addr.s_addr);
}

bool IsPrivate(uint32_t n) { return n >> 24 == 10 || n >> 20 == 0xac1 || n >> 16 == 0xc0a8; }

}  // namespace

std::vector<Interface> Interfaces() {
    std::vector<Interface> aFound;
    std::map<std::string, Named> aNamed;
    ifaddrs* pAll = nullptr;
    if (!Networks(&aNamed) || getifaddrs(&pAll) != 0) {
        return aFound;
    }
    for (const ifaddrs* p = pAll; p; p = p->ifa_next) {
        if (!(p->ifa_flags & IFF_UP) || !p->ifa_addr || p->ifa_addr->sa_family != AF_INET || !p->ifa_netmask) {
            continue;
        }
        Interface t;
        t.sName = p->ifa_name;
        t.nAddress = Number(p->ifa_addr);
        t.nMask = Number(p->ifa_netmask);
        const auto it = aNamed.find(t.sName);
        if (it != aNamed.end()) {
            if (!it->second.bWifi) {
                continue;
            }
            t.nNetwork = it->second.nNetwork;
            t.nGateway = it->second.nGateway;
        } else {
            constexpr unsigned kKinds = IFF_BROADCAST | IFF_LOOPBACK | IFF_POINTOPOINT | IFF_NOARP;
            if ((p->ifa_flags & kKinds) != IFF_BROADCAST || !IsPrivate(t.nAddress)) {
                continue;
            }
            t.bHotspot = true;
        }
        aFound.push_back(t);
    }
    freeifaddrs(pAll);
    std::stable_partition(aFound.begin(), aFound.end(), [](const Interface& t) { return !t.bHotspot; });
    return aFound;
}

// Android sends a socket's traffic over the network it prefers, perhaps mobile data, unless told; a hotspot is no network to it.
bool Bind(int nSocket, const Interface& tInterface) {
    if (tInterface.nNetwork != 0) {
        return android_setsocknetwork(tInterface.nNetwork, nSocket) == 0;
    }
    if (tInterface.nAddress == 0) {
        return false;
    }
    sockaddr_in t{};
    t.sin_family = AF_INET;
    t.sin_addr.s_addr = htonl(tInterface.nAddress);
    return bind(nSocket, reinterpret_cast<const sockaddr*>(&t), sizeof t) == 0;
}

void Hold(Holder eWho, Need eNeed, int nSecondsLeft) {
    static Holders* const s_pHolders = new Holders;  // never destroyed: the gate's threads may still end while the process exits
    const Held t = s_pHolders->Set(eWho, eNeed, nSecondsLeft, std::chrono::steady_clock::now());
    if (JNIEnv* pEnv = Env()) {
        pEnv->CallStaticVoidMethod(g_tJava.tService, g_tJava.nHold, static_cast<jint>(t.eNeed), static_cast<jint>(t.nSecondsLeft),
                                   static_cast<jboolean>(t.bSearch), static_cast<jint>(t.nOrder));
        Threw(pEnv);
    }
}

bool NotificationsNeedAsking() { return IsTrue(g_tJava.nNeedAsking); }
bool AskNotifications() { return IsTrue(g_tJava.nAskNotifications); }
bool IsBatteryRestricted() { return IsTrue(g_tJava.nBatteryRestricted); }

// Made by AppSupport.exportStoragePaths, for the game and for the setup's process.
std::string PrivateFolder() {
    const char* const szFolder = getenv("D2POCKET_PRIVATE_DIR");
    return szFolder ? szFolder : "";
}

}  // namespace Win32Posix::Wifi::Device

using namespace Win32Posix::Wifi;

extern "C" {

// While System.loadLibrary runs, FindClass sees the app's classes.
JNIEXPORT jint JNICALL JNI_OnLoad(JavaVM* pVm, void*) {
    JNIEnv* pEnv = nullptr;
    if (pVm->GetEnv(reinterpret_cast<void**>(&pEnv), JNI_VERSION_1_6) != JNI_OK) {
        return JNI_ERR;
    }
    const jclass tService = pEnv->FindClass("com/d2pocket/app/WifiService");
    if (!tService) {
        return JNI_ERR;
    }
    Device::Java& t = Device::g_tJava;
    t.tService = static_cast<jclass>(pEnv->NewGlobalRef(tService));
    t.nHold = pEnv->GetStaticMethodID(tService, "hold", "(IIZI)V");
    t.nNeedAsking = t.nHold ? pEnv->GetStaticMethodID(tService, "notificationsNeedAsking", "()Z") : nullptr;
    t.nAskNotifications = t.nNeedAsking ? pEnv->GetStaticMethodID(tService, "askNotifications", "()Z") : nullptr;
    t.nBatteryRestricted = t.nAskNotifications ? pEnv->GetStaticMethodID(tService, "batteryRestricted", "()Z") : nullptr;
    t.nNetworks = t.nBatteryRestricted ? pEnv->GetStaticMethodID(tService, "networks", "()Ljava/lang/String;") : nullptr;
    pEnv->DeleteLocalRef(tService);
    t.pVm = pVm;
    return t.nNetworks ? JNI_VERSION_1_6 : JNI_ERR;
}

JNIEXPORT void JNICALL Java_com_d2pocket_app_WifiService_nativeNoteNetwork(JNIEnv*, jclass) {
    __android_log_print(ANDROID_LOG_INFO, "D2Pocket", "Wi-Fi: the network changed");
    NoteNetwork();
}

JNIEXPORT void JNICALL Java_com_d2pocket_app_WifiService_nativeNoteEndGame(JNIEnv*, jclass) {
    __android_log_print(ANDROID_LOG_INFO, "D2Pocket", "Wi-Fi game: asked to end");
    NoteEndGame();
}

JNIEXPORT void JNICALL Java_com_d2pocket_app_WifiService_nativeCloseGame(JNIEnv*, jclass) {
    __android_log_print(ANDROID_LOG_INFO, "D2Pocket", "Wi-Fi game: the app was closed");
    TheHost().Close(Event::Ended);
}

#if D2_WIFI_TEST
// From WifiTest.java, on a thread of its own as the gate's. Without a holder (-1) the others need nothing.
JNIEXPORT void JNICALL Java_com_d2pocket_app_WifiTest_nativeHold(JNIEnv*, jclass, jint nHolder, jint nNeed, jint nSecondsLeft) {
    std::thread([=] {
        const auto eNeed = static_cast<Device::Need>(nNeed);
        const auto eWho = nHolder < 0 ? Device::HolderOf(eNeed) : static_cast<Device::Holder>(nHolder);
        Device::Hold(eWho, eNeed, nSecondsLeft);
        for (const auto eOther : {Device::Holder::Finder, Device::Holder::Host, Device::Holder::Guest}) {
            if (nHolder < 0 && eOther != eWho) {
                Device::Hold(eOther, Device::Need::None, 0);
            }
        }
        const bool bNeedAsking = Device::NotificationsNeedAsking();
        const bool bMayNotify = eNeed == Device::Need::Hosting && Device::AskNotifications();
        __android_log_print(ANDROID_LOG_INFO, "D2Pocket", "WifiTest: need %d, needs asking %d, may notify %d", nNeed, bNeedAsking, bMayNotify);
        for (const Interface& t : Device::Interfaces()) {
            const int nSocket = socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, 0);
            const bool bBound = Device::Bind(nSocket, t);
            __android_log_print(ANDROID_LOG_INFO, "D2Pocket", "WifiTest: %s %08x/%08x hotspot %d network %llu bound %d", t.sName.c_str(), t.nAddress,
                                t.nMask, t.bHotspot, static_cast<unsigned long long>(t.nNetwork), bBound);
            close(nSocket);
        }
    }).detach();
}

// The game's thread does not end for so long.
JNIEXPORT void JNICALL Java_com_d2pocket_app_WifiTest_nativeKeepBusy(JNIEnv*, jclass, jint nSeconds) {
    SDL_RunOnMainThread([](void* p) { sleep(static_cast<unsigned>(reinterpret_cast<uintptr_t>(p))); }, reinterpret_cast<void*>(static_cast<uintptr_t>(nSeconds)),
                        false);
}
#endif

}  // extern "C"

#endif
