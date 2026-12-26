// PhoneSetup: the calls from Android's setup screen (PhoneSetup.java), from its UI thread and from workers: which may
// wait, and what is for one worker alone, say PhoneSetup.h for the server and PhoneSetupFolder.h for the folder.
// The build looks for the next include to leave d2_platform.h out of this unit (_reads_host in cmake/*-modern.cmake):
// its Winsock names clash with the host's sockets.
#if 0
#include "Source/StormMac/Win32Posix/Win32PosixHost.h"
#endif
#if defined(__ANDROID__)

#include <jni.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/statvfs.h>
#include <time.h>
#include <unistd.h>

#include <algorithm>

#include "Source/StormMac/Win32Posix/CharacterMove.h"
#include "Source/StormMac/Win32Posix/ModLibrary.h"
#include "Source/StormMac/Win32Posix/PhoneSetupFolder.h"
#include "Source/StormMac/Win32Posix/PhoneSetupInternal.h"
#include "Source/StormMac/Win32Posix/PhoneSetupWords.h"

using namespace PhoneSetup;

namespace {

// Never destroyed: its thread must not outlive it when the process exits.
Server& TheServer() {
    static Server* s_pServer = new Server;
    return *s_pServer;
}

// Never destroyed: a worker can still be reading when the process exits.
FolderCopy& TheFolder() {
    static FolderCopy* s_pFolder = new FolderCopy;
    return *s_pFolder;
}

// Never destroyed: a worker can still be bringing one over when the process exits.
CharacterMove& TheMove() {
    static CharacterMove* s_pMove = new CharacterMove;
    return *s_pMove;
}

// Not by GetStringUTFChars: Java's own form of UTF-8 writes some characters of file names in another way.
std::string ToString(JNIEnv* pEnv, jstring sText) {
    std::vector<jchar> aText(sText ? (size_t)pEnv->GetStringLength(sText) : 0);
    if (!aText.empty()) {
        pEnv->GetStringRegion(sText, 0, (jsize)aText.size(), aText.data());
    }
    return Utf8(aText.data(), aText.size());
}

// One of up to 20000: the reference is let go of at once.
std::string ItemString(JNIEnv* pEnv, jobjectArray aStrings, jsize nIndex) {
    const auto sItem = (jstring)pEnv->GetObjectArrayElement(aStrings, nIndex);
    const std::string s = ToString(pEnv, sItem);
    pEnv->DeleteLocalRef(sItem);
    return s;
}

int64_t NowMs() {
    struct timespec tNow = {};
    clock_gettime(CLOCK_BOOTTIME, &tNow);
    return tNow.tv_sec * 1000LL + tNow.tv_nsec / 1000000;
}

int64_t SpaceAt(const std::string& sPath) {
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
    case State::ForeignPatch: return "foreignpatch";
    case State::ModWaiting: return "modwaiting";
    case State::ModCopying: return "modcopying";
    case State::ModFound: return "modfound";
    case State::ModWindows: return "modwindows";
    case State::ModNotYet: return "modnotyet";
    case State::ModNone: return "modnone";
    }
    return "stopped";
}

const char* StateName(FolderState eState) {
    switch (eState) {
    case FolderState::Idle: return "idle";
    case FolderState::Looking: return "looking";
    case FolderState::Found: return "found";
    case FolderState::Missing: return "missing";
    case FolderState::NoGame: return "nogame";
    case FolderState::Installer: return "installer";
    case FolderState::NoSpace: return "nospace";
    case FolderState::BadFile: return "badfile";
    case FolderState::Unreadable: return "unreadable";
    case FolderState::Copying: return "copying";
    case FolderState::Stopped: return "stopped";
    case FolderState::Ready: return "ready";
    case FolderState::ForeignPatch: return "foreignpatch";
    case FolderState::ModCopying: return "modcopying";
    case FolderState::ModFound: return "modfound";
    case FolderState::ModWindows: return "modwindows";
    case FolderState::ModNotYet: return "modnotyet";
    case FolderState::ModNone: return "modnone";
    }
    return "idle";
}

const char* ResultName(ImportResult eResult) {
    switch (eResult) {
    case ImportResult::Saved: return "saved";
    case ImportResult::SavedAndKept: return "kept";
    case ImportResult::Exists: return "exists";
    case ImportResult::BadSave: return "badsave";
    case ImportResult::NoSpace: return "nospace";
    case ImportResult::Failed: return "failed";
    }
    return "failed";
}

const char* ResultName(ModResult eResult) {
    switch (eResult) {
    case ModResult::Ok: return "ok";
    case ModResult::BadName: return "badname";
    case ModResult::NotThere: return "notthere";
    case ModResult::NothingLeft: return "nothingleft";
    case ModResult::Damaged: return "damaged";
    case ModResult::Full: return "nospace";
    case ModResult::Failed: return "failed";
    }
    return "failed";
}

const char* StateName(Incoming eIncoming) {
    switch (eIncoming) {
    case Incoming::None: return "none";
    case Incoming::Coming: return "coming";
    case Incoming::Found: return "found";
    case Incoming::Adding: return "adding";
    }
    return "none";
}

const char* ResultName(CharacterMove::ReadResult eResult) {
    switch (eResult) {
    case CharacterMove::ReadResult::Ok: return "ok";
    case CharacterMove::ReadResult::Broken: return "broken";
    case CharacterMove::ReadResult::TooLarge: return "toolarge";
    case CharacterMove::ReadResult::OtherPatch: return "otherpatch";
    case CharacterMove::ReadResult::NoCharacters: return "nocharacters";
    case CharacterMove::ReadResult::NotThere: return "notthere";
    }
    return "broken";
}

const char* ResultName(CharacterMove::Brought eBrought) {
    switch (eBrought) {
    case CharacterMove::Brought::Whole: return "whole";
    case CharacterMove::Brought::WithoutMap: return "withoutmap";
    case CharacterMove::Brought::Exists: return "exists";
    case CharacterMove::Brought::Refused: return "refused";
    case CharacterMove::Brought::NoSpace: return "nospace";
    case CharacterMove::Brought::Failed: return "failed";
    }
    return "failed";
}

const char* StateName(CharacterMove::State eState) {
    switch (eState) {
    case CharacterMove::State::Works: return "works";
    case CharacterMove::State::NotOpened: return "notopened";
    case CharacterMove::State::KeptBack: return "keptback";
    case CharacterMove::State::Refused: return "refused";
    case CharacterMove::State::NotHere: return "nothere";
    case CharacterMove::State::Another: return "another";
    case CharacterMove::State::Older: return "older";
    case CharacterMove::State::Unreadable: return "unreadable";
    case CharacterMove::State::PlayedThere: return "playedthere";
    case CharacterMove::State::New: return "new";
    }
    return "new";
}

const char* Bool(bool b) { return b ? "true" : "false"; }

std::string WordsJson(const Words& t) {
    return "\"title\":" + Quote(t.sTitle) + ",\"text\":" + Quote(t.sText) + ",\"note\":" + Quote(t.sNote) +
           ",\"current\":" + Quote(t.sCurrent) + ",\"progress\":" + Quote(t.sProgress);
}

// As UTF-8 bytes: NewStringUTF takes only Java's own form of UTF-8 and aborts on anything else.
jbyteArray ToBytes(JNIEnv* pEnv, const std::string& s) {
    jbyteArray aBytes = pEnv->NewByteArray((jsize)s.size());
    if (aBytes) {
        pEnv->SetByteArrayRegion(aBytes, 0, (jsize)s.size(), (const jbyte*)s.data());
    }
    return aBytes;
}

std::string FromBytes(JNIEnv* pEnv, jbyteArray aBytes) {
    std::string s(aBytes ? (size_t)pEnv->GetArrayLength(aBytes) : 0, '\0');
    if (!s.empty()) {
        pEnv->GetByteArrayRegion(aBytes, 0, (jsize)s.size(), (jbyte*)&s[0]);
    }
    return s;
}

std::vector<SaveFile> ToSaveFiles(JNIEnv* pEnv, jobjectArray aTypes, jobjectArray aData) {
    std::vector<SaveFile> aFiles;
    const jsize nCount = std::min(pEnv->GetArrayLength(aTypes), pEnv->GetArrayLength(aData));
    for (jsize i = 0; i < nCount; i++) {
        SaveFile tFile;
        tFile.sType = ItemString(pEnv, aTypes, i);
        const auto aBytes = (jbyteArray)pEnv->GetObjectArrayElement(aData, i);
        tFile.sData = FromBytes(pEnv, aBytes);
        pEnv->DeleteLocalRef(aBytes);
        aFiles.push_back(tFile);
    }
    return aFiles;
}

ModPlace ToPlace(JNIEnv* pEnv, jstring sDataDir, jstring sSharedDir) {
    return {ToString(pEnv, sDataDir), ToString(pEnv, sSharedDir)};
}

bool WriteAll(int nFd, const std::string& s) {
    for (size_t nAt = 0; nAt < s.size();) {
        const ssize_t nPut = write(nFd, s.data() + nAt, s.size() - nAt);
        if (nPut <= 0 && !(nPut < 0 && errno == EINTR)) {
            return false;
        }
        nAt += nPut > 0 ? (size_t)nPut : 0;
    }
    return true;
}

// The number that the label of MakeBackup's zip has; the label is its last entry.
int CharactersIn(const std::string& sZip) {
    const char* const szLine = "\nCharacters=";
    const size_t nAt = sZip.rfind(szLine);
    return nAt == std::string::npos ? -1 : atoi(sZip.c_str() + nAt + strlen(szLine));
}

}  // namespace

extern "C" {

JNIEXPORT jboolean JNICALL Java_com_d2pocket_app_PhoneSetup_start(JNIEnv* pEnv, jclass, jstring sDataDir,
                                                                 jstring sSharedDir, jboolean bMod) {
    Config tConfig;
    tConfig.sDataDir = ToString(pEnv, sDataDir);
    tConfig.sSharedDir = ToString(pEnv, sSharedDir);
    tConfig.sSaveDir = GameSaveDir({tConfig.sDataDir, tConfig.sSharedDir}, "");
    tConfig.sBackupDir = GameBackupDir({tConfig.sDataDir, tConfig.sSharedDir}, "");
    tConfig.eTask = bMod ? Task::AddMod : Task::Game;
    tConfig.pfnNowMs = NowMs;
    tConfig.pfnFreeBytes = SpaceAt;
    return TheServer().Start(tConfig);
}

JNIEXPORT void JNICALL Java_com_d2pocket_app_PhoneSetup_askToStop(JNIEnv*, jclass) {
    TheServer().AskToStop();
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

JNIEXPORT void JNICALL Java_com_d2pocket_app_PhoneSetup_setTask(JNIEnv*, jclass, jboolean bMod) {
    TheServer().SetTask(bMod ? Task::AddMod : Task::Game);
}

JNIEXPORT jbyteArray JNICALL Java_com_d2pocket_app_PhoneSetup_statusJson(JNIEnv* pEnv, jclass) {
    const Status t = TheServer().GetStatus();
    std::string s = std::string("{\"state\":\"") + StateName(t.eState) + "\"";
    s += t.bHaveAll ? ",\"haveAll\":true" : ",\"haveAll\":false";
    s += std::string(",\"mod\":") + Bool(t.eTask == Task::AddMod);
    s += "," + WordsJson(t);
    s += ",\"steps\":[" + Quote(t.aSteps[0]) + "," + Quote(t.aSteps[1]) + "," + Quote(t.aSteps[2]) + "]";
    s += ",\"address\":" + Quote(t.sAddress) + ",\"pin\":" + Quote(t.sPin);
    s += ",\"done\":" + std::to_string(t.nDone) + ",\"count\":" + std::to_string(t.nCount);
    s += ",\"bytes\":" + std::to_string(t.nBytes) + ",\"totalBytes\":" + std::to_string(t.nTotalBytes) + "}";
    return ToBytes(pEnv, s);
}

JNIEXPORT jboolean JNICALL Java_com_d2pocket_app_PhoneSetup_hasAllFiles(JNIEnv* pEnv, jclass, jstring sDataDir) {
    return HasAllFiles(ToString(pEnv, sDataDir));
}

JNIEXPORT jint JNICALL Java_com_d2pocket_app_PhoneSetup_folderStart(JNIEnv* pEnv, jclass, jstring sDataDir) {
    Config tConfig;
    tConfig.sDataDir = ToString(pEnv, sDataDir);
    tConfig.pfnNowMs = NowMs;
    tConfig.pfnFreeBytes = SpaceAt;
    return TheFolder().Start(tConfig);
}

JNIEXPORT jint JNICALL Java_com_d2pocket_app_PhoneSetup_folderStartMod(JNIEnv* pEnv, jclass, jstring sDataDir,
                                                                       jstring sSharedDir) {
    Config tConfig;
    tConfig.sDataDir = ToString(pEnv, sDataDir);
    tConfig.sSharedDir = ToString(pEnv, sSharedDir);
    tConfig.eTask = Task::AddMod;
    tConfig.pfnNowMs = NowMs;
    tConfig.pfnFreeBytes = SpaceAt;
    return TheFolder().Start(tConfig);
}

JNIEXPORT jbyteArray JNICALL Java_com_d2pocket_app_PhoneSetup_modJudgeJson(JNIEnv* pEnv, jclass, jint nRun,
                                                                          jstring sFolder, jint nIni, jbyteArray aIni,
                                                                          jintArray aSame) {
    std::vector<int> aSameEntries((size_t)pEnv->GetArrayLength(aSame));
    pEnv->GetIntArrayRegion(aSame, 0, (jsize)aSameEntries.size(), aSameEntries.data());
    ModVerdict t;
    if (!TheFolder().Judge(nRun, ToString(pEnv, sFolder), nIni, FromBytes(pEnv, aIni), aSameEntries, &t)) {
        return ToBytes(pEnv, "{\"ask\":\"over\"}");
    }
    if (t.eDo == ModVerdict::Do::ReadIni) {
        return ToBytes(pEnv, "{\"ask\":\"ini\",\"entry\":" + std::to_string(t.nIni) + "}");
    }
    if (t.eDo != ModVerdict::Do::Compare) {
        return ToBytes(pEnv, t.eDo == ModVerdict::Do::Take ? "{\"ask\":\"copy\"}" : "{\"ask\":\"refused\"}");
    }
    std::string s;
    for (const ModVerdict::Tail& tTail : t.aCompare) {
        s += (s.empty() ? "" : ",") + ("{\"entry\":" + std::to_string(tTail.nEntry)) +
             ",\"tail\":" + std::to_string(tTail.nTail) + ",\"crc\":" + std::to_string(tTail.nCrc) + "}";
    }
    return ToBytes(pEnv, "{\"ask\":\"compare\",\"files\":[" + s + "]}");
}

JNIEXPORT jboolean JNICALL Java_com_d2pocket_app_PhoneSetup_folderLook(JNIEnv* pEnv, jclass, jint nRun,
                                                                      jobjectArray aDirs, jintArray aDepths,
                                                                      jobjectArray aNames, jlongArray aSizes,
                                                                      jlongArray aModified, jboolean bUnread) {
    const jsize nCount = std::min({pEnv->GetArrayLength(aDirs), pEnv->GetArrayLength(aDepths),
                                   pEnv->GetArrayLength(aNames), pEnv->GetArrayLength(aSizes),
                                   pEnv->GetArrayLength(aModified)});
    std::vector<jint> anDepths((size_t)nCount);
    std::vector<jlong> anSizes((size_t)nCount), anModified((size_t)nCount);
    pEnv->GetIntArrayRegion(aDepths, 0, nCount, anDepths.data());
    pEnv->GetLongArrayRegion(aSizes, 0, nCount, anSizes.data());
    pEnv->GetLongArrayRegion(aModified, 0, nCount, anModified.data());
    std::vector<FolderEntry> aEntries((size_t)nCount);
    for (jsize i = 0; i < nCount; i++) {
        FolderEntry& t = aEntries[(size_t)i];
        t.sDir = ItemString(pEnv, aDirs, i);
        t.nDepth = anDepths[(size_t)i];
        t.sName = ItemString(pEnv, aNames, i);
        t.nSize = anSizes[(size_t)i];
        t.nModifiedMs = anModified[(size_t)i];
    }
    return TheFolder().Look(nRun, aEntries, bUnread);
}

JNIEXPORT void JNICALL Java_com_d2pocket_app_PhoneSetup_folderUnreadable(JNIEnv*, jclass, jint nRun) {
    TheFolder().Unreadable(nRun);
}

JNIEXPORT jintArray JNICALL Java_com_d2pocket_app_PhoneSetup_folderFiles(JNIEnv* pEnv, jclass, jint nRun) {
    const std::vector<int> aFiles = TheFolder().Files(nRun);
    jintArray aOut = pEnv->NewIntArray((jsize)aFiles.size());
    if (aOut) {
        pEnv->SetIntArrayRegion(aOut, 0, (jsize)aFiles.size(), aFiles.data());
    }
    return aOut;
}

JNIEXPORT jbyteArray JNICALL Java_com_d2pocket_app_PhoneSetup_folderSavesJson(JNIEnv* pEnv, jclass, jint nRun) {
    std::string s;
    for (const FolderSave& tSave : TheFolder().Saves(nRun)) {
        std::string sFiles;
        for (const auto& tFile : tSave.aFiles) {
            sFiles += (sFiles.empty() ? "" : ",") + ("{\"type\":" + Quote(tFile.first)) +
                      ",\"entry\":" + std::to_string(tFile.second) + "}";
        }
        s += (s.empty() ? "" : ",") + ("{\"name\":" + Quote(tSave.sName)) + ",\"files\":[" + sFiles + "]}";
    }
    return ToBytes(pEnv, "[" + s + "]");
}

JNIEXPORT jboolean JNICALL Java_com_d2pocket_app_PhoneSetup_folderSetSize(JNIEnv*, jclass, jint nRun, jint nFile,
                                                                         jlong nSize) {
    return TheFolder().SetSize(nRun, nFile, nSize);
}

JNIEXPORT jboolean JNICALL Java_com_d2pocket_app_PhoneSetup_folderKeepPatch(JNIEnv*, jclass, jint nRun) {
    return TheFolder().KeepPatch(nRun);
}

JNIEXPORT jboolean JNICALL Java_com_d2pocket_app_PhoneSetup_folderBegin(JNIEnv*, jclass, jint nRun,
                                                                       jboolean bVideos) {
    return TheFolder().Begin(nRun, bVideos);
}

JNIEXPORT jint JNICALL Java_com_d2pocket_app_PhoneSetup_folderNext(JNIEnv*, jclass, jint nRun) {
    return TheFolder().Next(nRun);
}

JNIEXPORT jboolean JNICALL Java_com_d2pocket_app_PhoneSetup_folderCopy(JNIEnv*, jclass, jint nRun, jint nFile,
                                                                      jint nFd) {
    return TheFolder().Copy(nRun, nFile, nFd);
}

JNIEXPORT jboolean JNICALL Java_com_d2pocket_app_PhoneSetup_folderChanged(JNIEnv*, jclass, jint nRun, jint nFile) {
    return TheFolder().Changed(nRun, nFile);
}

JNIEXPORT void JNICALL Java_com_d2pocket_app_PhoneSetup_folderCantOpen(JNIEnv*, jclass, jint nRun, jint nFile) {
    TheFolder().CantOpen(nRun, nFile);
}

JNIEXPORT void JNICALL Java_com_d2pocket_app_PhoneSetup_folderCancel(JNIEnv*, jclass, jint nRun) {
    TheFolder().Cancel(nRun);
}

JNIEXPORT void JNICALL Java_com_d2pocket_app_PhoneSetup_folderEnd(JNIEnv*, jclass) {
    TheFolder().End();
}

JNIEXPORT jbyteArray JNICALL Java_com_d2pocket_app_PhoneSetup_folderStatusJson(JNIEnv* pEnv, jclass) {
    const FolderStatus t = TheFolder().GetStatus();
    std::string s = "{\"run\":" + std::to_string(t.nRun) + ",\"state\":\"" + StateName(t.eState) + "\"";
    s += std::string(",\"haveAll\":") + (t.bHaveAll ? "true" : "false");
    s += std::string(",\"canCopy\":") + (t.bCanCopy ? "true" : "false");
    s += std::string(",\"keptPatch\":") + (t.bKeptPatch ? "true" : "false");
    s += std::string(",\"canKeepPatch\":") + (t.bCanKeepPatch ? "true" : "false");
    s += "," + WordsJson(t);
    s += ",\"done\":" + std::to_string(t.nDone) + ",\"count\":" + std::to_string(t.nCount);
    s += ",\"bytes\":" + std::to_string(t.nBytes) + ",\"totalBytes\":" + std::to_string(t.nTotalBytes);
    s += ",\"copyBytes\":" + std::to_string(t.nCopyBytes) + ",\"copyCount\":" + std::to_string(t.nCopyCount);
    s += ",\"videoBytes\":" + std::to_string(t.nVideoBytes);
    s += ",\"folderBytes\":" + std::to_string(t.nFolderBytes) + "}";
    return ToBytes(pEnv, s);
}

JNIEXPORT jstring JNICALL Java_com_d2pocket_app_PhoneSetup_folderImport(JNIEnv* pEnv, jclass, jint nRun,
                                                                       jstring sSaveDir, jstring sBackupDir,
                                                                       jstring sName, jobjectArray aTypes,
                                                                       jobjectArray aData, jboolean bReplace) {
    const std::vector<SaveFile> aFiles = ToSaveFiles(pEnv, aTypes, aData);
    ImportResult eResult = ImportResult::Failed;
    const bool bLive = TheFolder().Import(nRun, ToString(pEnv, sSaveDir), ToString(pEnv, sBackupDir),
                                          ToString(pEnv, sName), aFiles, bReplace, &eResult);
    return pEnv->NewStringUTF(bLive ? ResultName(eResult) : "stale");
}

// ---- the mods ----

JNIEXPORT void JNICALL Java_com_d2pocket_app_PhoneSetup_modTidy(JNIEnv* pEnv, jclass, jstring sDataDir,
                                                               jstring sSharedDir) {
    const std::lock_guard<std::mutex> tGuard(g_tDataFolder);
    const ModPlace tPlace = ToPlace(pEnv, sDataDir, sSharedDir);
    TidyMods(tPlace);
    FinishSaves(tPlace);
}

JNIEXPORT jbyteArray JNICALL Java_com_d2pocket_app_PhoneSetup_keptSavesBytes(JNIEnv* pEnv, jclass, jstring sDataDir,
                                                                            jstring sSharedDir) {
    std::string s;
    const KeptNote tNote = AllKeptSaves(ToPlace(pEnv, sDataDir, sSharedDir));
    if (tNote.bRestore) {
        s = kRestoreSetAside;
    }
    for (const std::string& sName : tNote.asNames) {
        s += (s.empty() ? "" : "\n\n") + SaveKeptText(sName);
    }
    return ToBytes(pEnv, s);
}

JNIEXPORT void JNICALL Java_com_d2pocket_app_PhoneSetup_keptSavesSeen(JNIEnv* pEnv, jclass, jstring sDataDir,
                                                                     jstring sSharedDir) {
    const std::lock_guard<std::mutex> tGuard(g_tDataFolder);
    (void)ForgetAllKeptSaves(ToPlace(pEnv, sDataDir, sSharedDir));  // where that fails it is told again
}

JNIEXPORT jbyteArray JNICALL Java_com_d2pocket_app_PhoneSetup_savesProblemBytes(JNIEnv* pEnv, jclass, jstring sSaveDir,
                                                                                jstring sId, jstring sName) {
    const std::lock_guard<std::mutex> tGuard(g_tDataFolder);
    const std::string sDir = ToString(pEnv, sSaveDir);
    return ToBytes(pEnv, NotTakenText(OpenSaves(sDir, ToString(pEnv, sId)), sDir, ToString(pEnv, sName)));
}

JNIEXPORT jbyteArray JNICALL Java_com_d2pocket_app_PhoneSetup_beforeReplaceBytes(JNIEnv* pEnv, jclass, jstring sDataDir,
                                                                                  jstring sSharedDir, jstring sId, jstring sName, jbyteArray aSave) {
#if D2_WIFI_PLAY
    return ToBytes(pEnv, BeforeReplaceText(ToPlace(pEnv, sDataDir, sSharedDir), ToString(pEnv, sId), ToString(pEnv, sName), FromBytes(pEnv, aSave)));
#else
    (void)sDataDir, (void)sSharedDir, (void)sId, (void)sName, (void)aSave;
    return ToBytes(pEnv, "");
#endif
}

JNIEXPORT jstring JNICALL Java_com_d2pocket_app_PhoneSetup_gameSaveDir(JNIEnv* pEnv, jclass, jstring sDataDir, jstring sSharedDir,
                                                                       jstring sId) {
    return pEnv->NewStringUTF(GameSaveDir(ToPlace(pEnv, sDataDir, sSharedDir), ToString(pEnv, sId)).c_str());
}

JNIEXPORT jbyteArray JNICALL Java_com_d2pocket_app_PhoneSetup_modLossJson(JNIEnv* pEnv, jclass, jstring sDataDir,
                                                                         jstring sSharedDir, jstring sId) {
    const std::string sGame = ToString(pEnv, sId);
    const std::string sSaveDir = GameSaveDir(ToPlace(pEnv, sDataDir, sSharedDir), sGame);
    const std::lock_guard<std::mutex> tGuard(g_tDataFolder);
    const OpenSaves tSaves(sSaveDir, sGame);
    return ToBytes(pEnv, "{\"loss\":" + Quote(LossText(CountCharacters(sSaveDir), CountStash(tSaves))) + ",\"problem\":" +
                             Quote(UnfinishedText(tSaves)) + "}");
}

JNIEXPORT jbyteArray JNICALL Java_com_d2pocket_app_PhoneSetup_gamesJson(JNIEnv* pEnv, jclass, jstring sDataDir,
                                                                       jstring sSharedDir) {
    std::string s;
    for (const GameInfo& t : ListGames(ToPlace(pEnv, sDataDir, sSharedDir))) {
        s += (s.empty() ? "" : ",") + ("{\"id\":" + Quote(t.sId)) + ",\"name\":" + Quote(t.sName) +
             ",\"installed\":" + Bool(t.bInstalled) + ",\"characters\":" + std::to_string(t.nCharacters) +
             ",\"stash\":" + Bool(t.bStash) + ",\"bytes\":" + std::to_string(t.nBytes) + ",\"size\":" +
             Quote(Amount(t.nBytes, InGiga(t.nBytes), Round::Near, true)) + ",\"patchSha\":" + Quote(t.sPatchSha) +
             ",\"starting\":" + Bool(t.bStarting) + ",\"playedLast\":" + Bool(t.bPlayedLast) + "}";
    }
    return ToBytes(pEnv, "[" + s + "]");
}

JNIEXPORT jboolean JNICALL Java_com_d2pocket_app_PhoneSetup_mayStart(JNIEnv* pEnv, jclass, jstring sDataDir,
                                                                    jstring sSharedDir, jstring sChoice) {
    return MayStart(ToPlace(pEnv, sDataDir, sSharedDir), ToString(pEnv, sChoice));
}

JNIEXPORT jbyteArray JNICALL Java_com_d2pocket_app_PhoneSetup_modIncomingJson(JNIEnv* pEnv, jclass, jstring sDataDir,
                                                                             jstring sSharedDir) {
    IncomingMod tMod;
    Words tWords;
    const Incoming eIncoming = LookAtIncoming(ToPlace(pEnv, sDataDir, sSharedDir), &tMod);
    const bool bFound = eIncoming == Incoming::Found || eIncoming == Incoming::Adding;
    if (bFound) {
        SayModFound(tMod, &tWords);
    }
    return ToBytes(pEnv, std::string("{\"state\":\"") + StateName(eIncoming) + "\",\"name\":" +
                             Quote(bFound ? SuggestModName(tMod) : "") + "," + WordsJson(tWords) + "}");
}

JNIEXPORT jbyteArray JNICALL Java_com_d2pocket_app_PhoneSetup_modNameProblemText(JNIEnv* pEnv, jclass,
                                                                                jstring sDataDir, jstring sSharedDir,
                                                                                jstring sName) {
    const ModName eName = CheckModName(ToPlace(pEnv, sDataDir, sSharedDir), ToString(pEnv, sName));
    return ToBytes(pEnv, ModNameProblem(eName));
}

JNIEXPORT jbyteArray JNICALL Java_com_d2pocket_app_PhoneSetup_modAddJson(JNIEnv* pEnv, jclass, jstring sDataDir,
                                                                        jstring sSharedDir, jstring sName) {
    const ModPlace tPlace = ToPlace(pEnv, sDataDir, sSharedDir);
    std::string sId;
    ModResult eResult;
    {
        const std::lock_guard<std::mutex> tGuard(g_tDataFolder);
        eResult = AddMod(tPlace, ToString(pEnv, sName), &sId);
    }
    if (eResult == ModResult::Ok) {
        TheServer().SetTask(Task::Game);
    }
    return ToBytes(pEnv, std::string("{\"result\":\"") + ResultName(eResult) + "\",\"id\":" + Quote(sId) +
                             ",\"text\":" + Quote(ModAddProblem(eResult)) + "}");
}

JNIEXPORT jboolean JNICALL Java_com_d2pocket_app_PhoneSetup_modDrop(JNIEnv* pEnv, jclass, jstring sDataDir,
                                                                   jstring sSharedDir) {
    ModResult eResult;
    {
        const std::lock_guard<std::mutex> tGuard(g_tDataFolder);
        eResult = DropIncoming(ToPlace(pEnv, sDataDir, sSharedDir));
    }
    if (eResult == ModResult::Ok) {
        TheServer().SetTask(Task::Game);
    }
    return eResult == ModResult::Ok;
}

JNIEXPORT jboolean JNICALL Java_com_d2pocket_app_PhoneSetup_modRemove(JNIEnv* pEnv, jclass, jstring sDataDir,
                                                                     jstring sSharedDir, jstring sId) {
    const std::lock_guard<std::mutex> tGuard(g_tDataFolder);
    return RemoveMod(ToPlace(pEnv, sDataDir, sSharedDir), ToString(pEnv, sId));
}

JNIEXPORT jbyteArray JNICALL Java_com_d2pocket_app_PhoneSetup_backUpJson(JNIEnv* pEnv, jclass, jstring sDataDir,
                                                                        jstring sSharedDir, jstring sId, jint nFd) {
    const ModPlace tPlace = ToPlace(pEnv, sDataDir, sSharedDir);
    const std::string sGame = ToString(pEnv, sId), sSaveDir = GameSaveDir(tPlace, sGame);
    const BackupLabel tLabel = LabelOf(tPlace, sGame);
    std::string sZip;
    const std::lock_guard<std::mutex> tGuard(g_tDataFolder);
    const OpenSaves tSaves(sSaveDir, sGame);
    if (!tSaves.IsWhole()) {
        return ToBytes(pEnv, "{\"problem\":" + Quote(UnfinishedText(tSaves)) + "}");
    }
    std::vector<std::string> asTwice;
    const int nCharacters = CountCharacters(sSaveDir);
    // A name that the backup leaves out still is a character the player was told of.
    if (sSaveDir.empty() || nCharacters < 0 || !MakeBackup(sSaveDir, kMaxBackup, &sZip, &tLabel, "", &asTwice) ||
        CharactersIn(sZip) < nCharacters || !WriteAll(nFd, sZip) ||
        (fsync(nFd) != 0 && errno != EINVAL && errno != EROFS)) {
        return ToBytes(pEnv, "{\"problem\":" + Quote(TwiceText(asTwice)) + "}");
    }
    return ToBytes(pEnv, "{\"size\":" + std::to_string(sZip.size()) + ",\"crc\":" + std::to_string(Crc32(0, sZip.data(), sZip.size())) +
                             ",\"stashDamaged\":" + Bool(!CountStash(tSaves).bRead) + "}");
}

// ---- characters from the separate app ----

JNIEXPORT jbyteArray JNICALL Java_com_d2pocket_app_PhoneSetup_moveSummariesJson(JNIEnv* pEnv, jclass, jstring sDataDir,
                                                                               jstring sSharedDir) {
    const ModPlace tPlace = ToPlace(pEnv, sDataDir, sSharedDir);
    std::string s;
    for (const GameInfo& tGame : ListGames(tPlace)) {
        if (!TakesSeparateApp(tGame)) {
            continue;
        }
        const MovedSummary t = SummaryOf(tPlace, tGame.sId);
        std::string sNames;
        for (const std::string& sName : t.asToOpen) {
            sNames += (sNames.empty() ? "" : ",") + Quote(sName);
        }
        s += (s.empty() ? "" : ",") + ("{\"id\":" + Quote(tGame.sId)) + ",\"moved\":" + std::to_string(t.nMoved) +
             ",\"opened\":" + std::to_string(t.nOpened) + ",\"toOpen\":[" + sNames + "]}";
    }
    return ToBytes(pEnv, "[" + s + "]");
}

JNIEXPORT jstring JNICALL Java_com_d2pocket_app_PhoneSetup_moveRead(JNIEnv* pEnv, jclass, jstring sDataDir,
                                                                   jstring sSharedDir, jstring sId, jstring sApp,
                                                                   jint nFd) {
    return pEnv->NewStringUTF(ResultName(TheMove().Read(ToPlace(pEnv, sDataDir, sSharedDir), ToString(pEnv, sId),
                                                        ToString(pEnv, sApp), nFd)));
}

JNIEXPORT jbyteArray JNICALL Java_com_d2pocket_app_PhoneSetup_moveLookJson(JNIEnv* pEnv, jclass) {
    std::vector<CharacterMove::Character> aCharacters;
    {
        const std::lock_guard<std::mutex> tGuard(g_tDataFolder);
        aCharacters = TheMove().Look();
    }
    std::string s;
    for (const CharacterMove::Character& t : aCharacters) {
        s += (s.empty() ? "" : ",") + ("{\"name\":" + Quote(t.sName)) + ",\"state\":\"" + StateName(t.eState) +
             "\",\"mapLost\":" + Bool(t.bMapLost) + ",\"offered\":" + Bool(t.IsOffered()) +
             ",\"savedThere\":" + std::to_string(t.nSavedThere) + ",\"savedHere\":" + std::to_string(t.nSavedHere) + "}";
    }
    return ToBytes(pEnv, std::string("{\"mayGo\":") + Bool(CharacterMove::MayGo(aCharacters)) + ",\"characters\":[" + s +
                             "]}");
}

JNIEXPORT jstring JNICALL Java_com_d2pocket_app_PhoneSetup_moveBring(JNIEnv* pEnv, jclass, jstring sName,
                                                                    jboolean bReplace) {
    const std::lock_guard<std::mutex> tGuard(g_tDataFolder);
    return pEnv->NewStringUTF(ResultName(TheMove().Bring(ToString(pEnv, sName), bReplace)));
}

JNIEXPORT jbyteArray JNICALL Java_com_d2pocket_app_PhoneSetup_moveSave(JNIEnv* pEnv, jclass, jstring sName) {
    return ToBytes(pEnv, TheMove().SaveOf(ToString(pEnv, sName)));
}

JNIEXPORT jboolean JNICALL Java_com_d2pocket_app_PhoneSetup_moveKeep(JNIEnv* pEnv, jclass, jstring sName) {
    const std::lock_guard<std::mutex> tGuard(g_tDataFolder);
    return TheMove().Keep(ToString(pEnv, sName));
}

JNIEXPORT void JNICALL Java_com_d2pocket_app_PhoneSetup_moveEnd(JNIEnv*, jclass) { TheMove() = CharacterMove(); }

}  // extern "C"

#endif  // defined(__ANDROID__)
