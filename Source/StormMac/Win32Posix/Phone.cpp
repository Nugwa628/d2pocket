// The phone's side of the game (Phone.h). No SDL outside __ANDROID__: the server library has this unit too.
#if !defined(_WIN32) && D2_BACKEND_POSIX

#include "Source/StormMac/Win32Posix/Phone.h"

#include <errno.h>
#include <fcntl.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <deque>
#include <map>
#include <mutex>
#include <string>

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

enum class SaveFault : uint32_t { None, NoSpace, Writing, TooLarge };

// <shared>/Mods/lastsave.<choice>, all of it: the character saved last or not saved, and why.
struct SaveNote {
    char aMark[8];
    char szName[16];
    int64_t nSavedAt;  // 0: no good save of this character is known
    int64_t nFailedAt;
    SaveFault eFault;
    uint32_t nCrc;  // of what is before it
};
static_assert(sizeof(SaveNote) == 48, "the file has one size");

constexpr char kSaveMark[8] = {'D', '2', 'P', 'S', 'A', 'V', 'E', '1'};

SaveNote g_tSaveNote = {};
bool g_bTellInGame;  // the failure was not shown in the running game yet
std::atomic<bool> g_bAtMenu{false};

struct Words {
    std::string sText;
    bool bTellInGame;
};
std::deque<Words> g_aWords;
bool g_bNotLoadedTold;  // the reason for the next refused character is in g_aWords

// A mod's id has no dot, so no mod's folder has this name.
std::string SaveNotePath() {
    const std::string& sId = Win32Posix::ModId();
    return Win32Posix::SharedDir() + "/" + PhoneSetup::kModsFolder + "/lastsave." + (sId.empty() ? PhoneSetup::kDiablo2Choice : sId);
}

uint32_t CrcOf(const SaveNote& t) { return PhoneSetup::Crc32(0, &t, offsetof(SaveNote, nCrc)); }

// Over the old one in place, which needs no room. Says nothing when it can't: the running game still tells.
void WriteSaveNote(int nMoreFlags = 0) {
    memcpy(g_tSaveNote.aMark, kSaveMark, sizeof(kSaveMark));
    g_tSaveNote.nCrc = CrcOf(g_tSaveNote);
    const int nFd = open(SaveNotePath().c_str(), O_WRONLY | O_NONBLOCK | O_NOFOLLOW | O_CLOEXEC | nMoreFlags, 0644);
    if (nFd < 0) {
        return;
    }
    if (pwrite(nFd, &g_tSaveNote, sizeof(g_tSaveNote), 0) != static_cast<ssize_t>(sizeof(g_tSaveNote)) || fsync(nFd) != 0) {
        fprintf(stderr, "phone: could not write %s\n", SaveNotePath().c_str());
    }
    close(nFd);
}

// At the start: what the last game left, or a new file where there is none.
void ReadSaveNote() {
    g_tSaveNote = {};
    const int nFd = open(SaveNotePath().c_str(), O_RDONLY | O_NONBLOCK | O_NOFOLLOW | O_CLOEXEC);
    if (nFd < 0) {
        if (errno == ENOENT) {
            mkdir((Win32Posix::SharedDir() + "/" + PhoneSetup::kModsFolder).c_str(), 0755);
            WriteSaveNote(O_CREAT | O_EXCL);
        }
        return;
    }
    SaveNote t;
    if (PhoneSetup::ReadAt(nFd, 0, &t, sizeof(t)) && memcmp(t.aMark, kSaveMark, sizeof(kSaveMark)) == 0 && t.nCrc == CrcOf(t) &&
        memchr(t.szName, 0, sizeof(t.szName)) && t.eFault <= SaveFault::TooLarge) {
        g_tSaveNote = t;
    }
    close(nFd);
}

void NoteSave(const char* szName, SaveFault eFault) {
    char szNew[sizeof(g_tSaveNote.szName)] = {};
    snprintf(szNew, sizeof(szNew), "%s", szName ? szName : "");
    if (!szNew[0] || strcmp(szNew, g_tSaveNote.szName) != 0) {
        g_tSaveNote.nSavedAt = 0;
    }
    memcpy(g_tSaveNote.szName, szNew, sizeof(szNew));
    const int64_t nNow = time(nullptr);
    (eFault == SaveFault::None ? g_tSaveNote.nSavedAt : g_tSaveNote.nFailedAt) = nNow;
    g_tSaveNote.eFault = eFault;
    g_bTellInGame = eFault != SaveFault::None;
    WriteSaveNote();
}

std::string FailedSaveText(const SaveNote& t) {
    static const char* const kReasons[] = {"", "no free space", "writing failed", "too many items"};
    static const char* const kMonths[] = {"Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};
    const time_t nFailed = static_cast<time_t>(t.nFailedAt), nSaved = static_cast<time_t>(t.nSavedAt);
    const time_t nNow = time(nullptr);
    struct tm tFailed = {}, tSaved = {}, tNow = {};
    localtime_r(&nFailed, &tFailed);
    localtime_r(&nNow, &tNow);
    const auto OtherDay = [&](const struct tm& t) { return t.tm_yday != tFailed.tm_yday || t.tm_year != tFailed.tm_year; };
    char szWhen[16] = "at ";
    if (OtherDay(tNow)) {
        snprintf(szWhen, sizeof(szWhen), "on %d %s ", tFailed.tm_mday, kMonths[tFailed.tm_mon]);
    }
    char szText[128];
    int n = snprintf(szText, sizeof(szText), "%s was not saved %s%02d:%02d: %s.", t.szName[0] ? t.szName : "Your character", szWhen,
                     tFailed.tm_hour, tFailed.tm_min, kReasons[static_cast<uint32_t>(t.eFault)]);
    if (t.nSavedAt != 0 && localtime_r(&nSaved, &tSaved)) {
        char szSaved[24] = "";
        int nDay = 0;
        if (OtherDay(tSaved)) {
            nDay = snprintf(szSaved, sizeof(szSaved), "%d %s", tSaved.tm_mday, kMonths[tSaved.tm_mon]);
        }
        if (nDay == 0 || !OtherDay(tNow)) {  // two days and two times are too long for the menu's box
            snprintf(szSaved + nDay, sizeof(szSaved) - static_cast<size_t>(nDay), "%s%02d:%02d", nDay ? " " : "", tSaved.tm_hour, tSaved.tm_min);
        }
        snprintf(szText + n, sizeof(szText) - static_cast<size_t>(n), " Last save: %s.", szSaved);
    }
    return szText;
}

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
    if (g_bNotLoadedTold) {
        g_bNotLoadedTold = false;
        return;
    }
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

void NoteSaved(bool bSaved, const char* szName) {
    const bool bFull = errno == ENOSPC || errno == EDQUOT;
    NoteSave(szName, bSaved ? SaveFault::None : bFull ? SaveFault::NoSpace : SaveFault::Writing);
}

void NoteTooLarge(const char* szName) { NoteSave(szName, SaveFault::TooLarge); }

const char* TakeFailedSave() {
    static std::string s_sText;
    const bool bAtMenu = g_bAtMenu;
    if (g_tSaveNote.eFault == SaveFault::None || (!bAtMenu && !g_bTellInGame)) {
        const auto it = bAtMenu ? g_aWords.begin() : std::find_if(g_aWords.begin(), g_aWords.end(), [](const Words& t) { return t.bTellInGame; });
        if (it == g_aWords.end()) {
            return nullptr;
        }
        s_sText = it->sText;
        it->bTellInGame = false;
        if (bAtMenu) {
            g_aWords.erase(it);
        }
        return s_sText.c_str();
    }
    s_sText = FailedSaveText(g_tSaveNote);
    g_bTellInGame = false;
    if (bAtMenu) {
        g_tSaveNote.eFault = SaveFault::None;
        WriteSaveNote();
    }
    return s_sText.c_str();
}

const char* TakeMenuText() {
    int nReason;
    if (TakeRefused(&nReason)) {
        return nReason == 3 ? "This character seems to be from another game. The file was not changed."
                            : "This character could not be loaded. The file was not changed.";
    }
    return TakeFailedSave();
}

void NoteWords(const char* szText) {
    if (std::none_of(g_aWords.begin(), g_aWords.end(), [&](const Words& t) { return t.sText == szText; })) {
        g_aWords.push_back({szText, true});
    }
}

void NoteNotLoaded(const char* szWhy) {
    g_aWords.erase(std::remove_if(g_aWords.begin(), g_aWords.end(), [&](const Words& t) { return t.sText == szWhy; }), g_aWords.end());
    g_aWords.push_front({szWhy, false});
    g_bNotLoadedTold = true;
}

void NoteStarting() {
    PhoneSetup::NotePlayed(Place(), Win32Posix::ModId());
    ReadSaveNote();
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
    g_bAtMenu = true;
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
    g_bAtMenu = false;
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
    g_bAtMenu = false;  // a guest's character never goes through NoteLoading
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
