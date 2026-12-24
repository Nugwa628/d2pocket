// The phone's side of the game (Phone.h). No SDL outside __ANDROID__: the server library has this unit too.
#if !defined(_WIN32) && D2_BACKEND_POSIX

#include "Source/StormMac/Win32Posix/Phone.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <mutex>
#include <string>

#ifdef __ANDROID__
#include <SDL3/SDL_system.h>
#include <android/log.h>
#include <jni.h>
#endif

#include "Source/StormMac/Win32Posix/ModLibrary.h"
#include "Source/StormMac/Win32Posix/PhoneSetupInternal.h"
#include "Source/StormMac/Win32Posix/Win32PosixKernelPriv.h"

namespace Phone {

namespace {

PhoneSetup::ModPlace Place() { return {Win32Posix::MpqDir(), Win32Posix::SharedDir()}; }

// The mod's state.ini as it is. One that is missing or broken begins anew with the name from mod.ini: the setup lists the mod by it when the archives are gone.
PhoneSetup::ModState ReadState() {
    PhoneSetup::ModState tState;
    if (!PhoneSetup::ReadModState(Place(), Win32Posix::ModId(), &tState)) {
        PhoneSetup::ModIni tIni;
        if (PhoneSetup::ReadModIni(Place(), Win32Posix::ModId(), &tIni)) {
            tState.sName = tIni.sName;
        }
    }
    return tState;
}

void WriteState(const PhoneSetup::ModState& tState) {
    if (!PhoneSetup::WriteModState(Place(), Win32Posix::ModId(), tState)) {
        fprintf(stderr, "phone: could not write the state of %s\n", Win32Posix::ModId().c_str());
    }
}

bool g_bRefused;
int g_nRefused;

// What the game last read as a character, until it is in the world or known not to come.
struct Loading {
    std::mutex tLock;
    bool bWaits = false;
    std::string sName;
    uint32_t nCrc = 0;
};

Loading& TheLoading() {
    static Loading* s_pLoading = new Loading;
    return *s_pLoading;
}

void ForgetLoading() {
    const std::lock_guard<std::mutex> tGuard(TheLoading().tLock);
    TheLoading().bWaits = false;
}

}  // namespace

bool HasLibrary() {
#ifdef __ANDROID__
    return true;
#else
    static const bool s_bHas = [] {
        const char* szMenu = getenv("D2_PHONE_MENU");
        return szMenu && !strcmp(szMenu, "1");
    }();
    return s_bHas;
#endif
}

void Open(Page ePage) {
#ifdef __ANDROID__
    JNIEnv* pEnv = static_cast<JNIEnv*>(SDL_GetAndroidJNIEnv());
    const jclass pClass = pEnv ? pEnv->FindClass("com/d2pocket/app/D2PocketActivity") : nullptr;
    const jmethodID nMethod = pClass ? pEnv->GetStaticMethodID(pClass, "openLibrary", "(I)V") : nullptr;
    if (nMethod) {
        pEnv->CallStaticVoidMethod(pClass, nMethod, static_cast<jint>(ePage));
    }
    if (pEnv && pEnv->ExceptionCheck()) {
        pEnv->ExceptionDescribe();
        pEnv->ExceptionClear();
    }
    if (!nMethod) {
        __android_log_print(ANDROID_LOG_ERROR, "D2Pocket", "D2PocketActivity.openLibrary was not found");
    }
    if (pClass) {
        pEnv->DeleteLocalRef(pClass);
    }
#else
    fprintf(stderr, "phone: open %s\n", ePage == Page::Mods ? "mods" : "files");
#endif
}

void NoteRefused(int nReason) {
    ForgetLoading();
    if (!HasLibrary() && Win32Posix::ModId().empty()) {
        return;
    }
    g_bRefused = true;
    g_nRefused = nReason;
}

bool TakeRefused(int* pnReason) {
    if (!g_bRefused) {
        return false;
    }
    g_bRefused = false;
    *pnReason = g_nRefused;
    return true;
}

void NoteStarting() {
    PhoneSetup::NotePlayed(Place(), Win32Posix::ModId());
    if (Win32Posix::ModId().empty()) {
        return;
    }
    PhoneSetup::ModState tState = ReadState();
    tState.bStarting = true;
    WriteState(tState);
}

void NoteMenu() {
    // A load that ended here never reached the world; a new character of any name may be next.
    ForgetLoading();
    static bool s_bNoted;
    if (s_bNoted || Win32Posix::ModId().empty()) {
        return;
    }
    s_bNoted = true;
    PhoneSetup::ModState tState = ReadState();
    tState.bStarting = false;
    WriteState(tState);
}

void NoteLimits(uint32_t nSkillCount, const uint32_t (&anMapCells)[4], int nMaxLevel, uint32_t nClassSkills) {
    static bool s_bNoted;
    if (s_bNoted || Win32Posix::ModId().empty()) {
        return;
    }
    s_bNoted = true;
    PhoneSetup::SaveLimits tLimits;
    tLimits.nSkillCount = nSkillCount;
    tLimits.aMapCells = {{anMapCells[0], anMapCells[1], anMapCells[2], anMapCells[3]}};
    tLimits.nMaxLevel = nMaxLevel;
    tLimits.nClassSkills = nClassSkills;
    PhoneSetup::ModState tState = ReadState();
    const PhoneSetup::SaveLimits& tOld = tState.tLimits;
    if (tState.bHasLimits && tOld.nSkillCount == tLimits.nSkillCount && tOld.aMapCells == tLimits.aMapCells && tOld.nMaxLevel == tLimits.nMaxLevel &&
        tOld.nClassSkills == tLimits.nClassSkills) {
        return;
    }
    tState.bHasLimits = true;
    tState.tLimits = tLimits;
    WriteState(tState);
}

void NoteLoading(const char* szName, const void* pData, size_t nSize) {
    if (Win32Posix::ModId().empty()) {
        return;
    }
    const uint32_t nCrc = PhoneSetup::Crc32(0, pData, nSize);
    Loading& tLoading = TheLoading();
    const std::lock_guard<std::mutex> tGuard(tLoading.tLock);
    tLoading.sName = szName;
    tLoading.nCrc = nCrc;
    tLoading.bWaits = true;
}

void NoteOpened() {
    if (Win32Posix::ModId().empty()) {
        return;
    }
    std::string sName;
    uint32_t nCrc;
    {
        Loading& tLoading = TheLoading();
        const std::lock_guard<std::mutex> tGuard(tLoading.tLock);
        if (!tLoading.bWaits) {
            return;
        }
        tLoading.bWaits = false;
        sName = tLoading.sName;
        nCrc = tLoading.nCrc;
    }
    if (!PhoneSetup::MarkOpened(Place(), Win32Posix::ModId(), sName, nCrc)) {
        fprintf(stderr, "phone: could not note that %s was opened\n", sName.c_str());
    }
}

}  // namespace Phone

#endif  // !defined(_WIN32) && D2_BACKEND_POSIX
