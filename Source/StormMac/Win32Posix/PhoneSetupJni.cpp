// PhoneSetup: the calls from Android's setup screen (PhoneSetup.java), from its UI thread and from workers: which may
// wait, and what is for one worker alone, say PhoneSetup.h for the server and PhoneSetupFolder.h for the folder.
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

#include <algorithm>

#include "Source/StormMac/Win32Posix/PhoneSetupFolder.h"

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
    case State::ForeignPatch: return "foreignpatch";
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

JNIEXPORT jbyteArray JNICALL Java_com_d2pocket_app_PhoneSetup_statusJson(JNIEnv* pEnv, jclass) {
    const Status t = TheServer().GetStatus();
    std::string s = std::string("{\"state\":\"") + StateName(t.eState) + "\"";
    s += t.bHaveAll ? ",\"haveAll\":true" : ",\"haveAll\":false";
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
    tConfig.pfnFreeBytes = FreeBytes;
    return TheFolder().Start(tConfig);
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

JNIEXPORT jboolean JNICALL Java_com_d2pocket_app_PhoneSetup_folderAcceptPatch(JNIEnv*, jclass, jint nRun) {
    return TheFolder().AcceptPatch(nRun);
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
    std::vector<SaveFile> aFiles;
    const jsize nCount = std::min(pEnv->GetArrayLength(aTypes), pEnv->GetArrayLength(aData));
    for (jsize i = 0; i < nCount; i++) {
        SaveFile tFile;
        tFile.sType = ItemString(pEnv, aTypes, i);
        const auto aBytes = (jbyteArray)pEnv->GetObjectArrayElement(aData, i);
        if (aBytes) {
            tFile.sData.resize((size_t)pEnv->GetArrayLength(aBytes));
            pEnv->GetByteArrayRegion(aBytes, 0, (jsize)tFile.sData.size(), (jbyte*)&tFile.sData[0]);
            pEnv->DeleteLocalRef(aBytes);
        }
        aFiles.push_back(tFile);
    }
    ImportResult eResult = ImportResult::Failed;
    const bool bLive = TheFolder().Import(nRun, ToString(pEnv, sSaveDir), ToString(pEnv, sBackupDir),
                                          ToString(pEnv, sName), aFiles, bReplace, &eResult);
    return pEnv->NewStringUTF(bLive ? ResultName(eResult) : "stale");
}

}  // extern "C"

#endif  // defined(__ANDROID__)
