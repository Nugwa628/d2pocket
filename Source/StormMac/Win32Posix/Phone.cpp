// The phone's side of the game (Phone.h). No SDL outside __ANDROID__: the server library has this unit too.
#if !defined(_WIN32) && D2_BACKEND_POSIX

#include "Source/StormMac/Win32Posix/Phone.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <map>
#include <mutex>
#include <string>
#include <utility>

#ifdef __ANDROID__
#include <SDL3/SDL_system.h>
#include <android/log.h>
#include <jni.h>
#endif

#include "Source/StormMac/Win32Posix/GameStuck.h"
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

const char* g_szFailedSave;

bool g_bRefused;
int g_nRefused;

// state.ini's Starting is written on the main thread and on Android's.
struct Start {
    std::mutex tLock;
    bool bBeforeMenu = false;  // a mod has started and its menu has not come up
    bool bLeft = false;  // by the player, with the game going on
};

Start& TheStart() {
    static Start* s_pStart = new Start;
    return *s_pStart;
}

// Longer than the game draws nothing while it starts well.
constexpr int64_t kStuckMs = 5000;

// With the lock held.
void WriteStarting(const Start& tStart) {
    PhoneSetup::ModState tState = ReadState();
    tState.bStarting = tStart.bBeforeMenu && !tStart.bLeft;
    WriteState(tState);
}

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

// moved.ini is written on the thread that loads and on the main one.
struct Moved {
    std::mutex tLock;
    std::map<std::string, uint32_t> aForget;  // what ForgetOpened still has to write: the name and the new file's CRC-32
};

Moved& TheMoved() {
    static Moved* s_pMoved = new Moved;
    return *s_pMoved;
}

// With the lock held. Where moved.ini can't be written it goes: better no line than one that speaks of another character.
void WriteForgotten(Moved& tMoved) {
    for (auto it = tMoved.aForget.begin(); it != tMoved.aForget.end();) {
        if (PhoneSetup::ForgetOpened(Place(), Win32Posix::ModId(), it->first, it->second) ||
            PhoneSetup::DropMoved(Place(), Win32Posix::ModId())) {
            it = tMoved.aForget.erase(it);
        } else {
            fprintf(stderr, "phone: could not note that %s is a new character\n", it->first.c_str());
            ++it;
        }
    }
}

// A character that never played: bit 0 of the status, as LoadModernFormat reads it.
bool IsNew(const void* pData, size_t nSize) {
    return nSize > 0x24 && (static_cast<const uint8_t*>(pData)[0x24] & 1) != 0;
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

void NoteSaved(bool bSaved) {
    if (bSaved) {
        g_szFailedSave = nullptr;
    } else if (errno == ENOSPC || errno == EDQUOT) {
        g_szFailedSave = "Not saved: there is no free space. The last save was not changed.";
    } else {
        g_szFailedSave = "Not saved: writing failed. The last save was not changed.";
    }
}

void NoteTooLarge() { g_szFailedSave = "Not saved: too many items. The last save was not changed."; }

const char* TakeFailedSave() { return std::exchange(g_szFailedSave, nullptr); }

void NoteStarting() {
    PhoneSetup::NotePlayed(Place(), Win32Posix::ModId());
    if (Win32Posix::ModId().empty()) {
        return;
    }
    Start& tStart = TheStart();
    const std::lock_guard<std::mutex> tGuard(tStart.tLock);
    Win32Posix::NoteFrame();
    tStart.bBeforeMenu = true;
    WriteStarting(tStart);
}

void NoteAway(bool bAway) {
    Start& tStart = TheStart();
    const std::lock_guard<std::mutex> tGuard(tStart.tLock);
    tStart.bLeft = bAway && !Win32Posix::IsGameStuck(kStuckMs);
    if (!bAway) {
        Win32Posix::NoteFrame();  // it drew nothing while it was away
    }
    if (tStart.bBeforeMenu) {
        WriteStarting(tStart);
    }
}

void NoteMenu() {
    // A load that ended here never reached the world; a new character of any name may be next.
    ForgetLoading();
    {
        Moved& tMoved = TheMoved();
        const std::lock_guard<std::mutex> tGuard(tMoved.tLock);
        WriteForgotten(tMoved);
    }
    static bool s_bNoted;
    if (s_bNoted || Win32Posix::ModId().empty()) {
        return;
    }
    s_bNoted = true;
    Start& tStart = TheStart();
    const std::lock_guard<std::mutex> tGuard(tStart.tLock);
    tStart.bBeforeMenu = false;
    WriteStarting(tStart);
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

void NoteNew(const char* szName, const void* pData, size_t nSize) {
    if (Win32Posix::ModId().empty()) {
        return;
    }
    Moved& tMoved = TheMoved();
    const std::lock_guard<std::mutex> tGuard(tMoved.tLock);
    tMoved.aForget[szName] = PhoneSetup::Crc32(0, pData, nSize);
    WriteForgotten(tMoved);
}

void NoteLoading(const char* szName, const void* pData, size_t nSize) {
    if (Win32Posix::ModId().empty()) {
        return;
    }
    // Now, before its first save: from then on nothing tells it from the one that was brought over.
    if (IsNew(pData, nSize)) {
        NoteNew(szName, pData, nSize);
    }
    Loading& tLoading = TheLoading();
    const std::lock_guard<std::mutex> tGuard(tLoading.tLock);
    tLoading.sName = szName;
    tLoading.nCrc = PhoneSetup::Crc32(0, pData, nSize);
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
    Moved& tMoved = TheMoved();
    const std::lock_guard<std::mutex> tGuard(tMoved.tLock);
    WriteForgotten(tMoved);
    if (!PhoneSetup::MarkOpened(Place(), Win32Posix::ModId(), sName, nCrc)) {
        fprintf(stderr, "phone: could not note that %s was opened\n", sName.c_str());
    }
}

}  // namespace Phone

#ifdef __ANDROID__
extern "C" JNIEXPORT void JNICALL Java_com_d2pocket_app_D2PocketActivity_nativeNoteAway(JNIEnv*, jclass, jboolean bAway) {
    Phone::NoteAway(bAway);
}
#endif

#endif  // !defined(_WIN32) && D2_BACKEND_POSIX
