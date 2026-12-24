// PhoneSetup, the second way: the game files come from a folder on the phone, an SD card or a USB stick.
// The platform walks the folder and opens the files (Android: FolderJob.java); this decides everything and writes.
#pragma once

#include "Source/StormMac/Win32Posix/ModLibrary.h"
#include "Source/StormMac/Win32Posix/PhoneSetup.h"

#include <mutex>
#include <utility>

namespace PhoneSetup {

// ---- what is in the folder ----

struct FolderEntry {
    std::string sDir;         // the folder it is in: "" for the picked one, else "Games/Diablo II"
    int nDepth = 0;           // of sDir; 0 for the picked one
    std::string sName;
    int64_t nSize = 0;        // 0 or less: not known
    int64_t nModifiedMs = 0;
};
struct FolderSave {
    std::string sName;
    std::vector<std::pair<std::string, int>> aFiles;  // type ("d2s") and entry
};
struct FolderFind {
    int aFile[kFileCount];    // the entry for each of kFiles, -1: not there
    std::vector<FolderSave> aSaves;
    bool bInstaller = false;  // an installer or a disc, not an installed game
};
FolderFind LookInFolder(const std::vector<FolderEntry>& aEntries);

// What is no valid UTF-16 becomes U+FFFD.
std::string Utf8(const uint16_t* pText, size_t nLength);

// ---- the copy ----

enum class FolderState {
    Idle,
    Looking,     // until every chosen file has a size
    Found,
    Missing,     // something is neither whole on the phone nor in the folder
    NoGame,
    Installer,
    NoSpace,
    BadFile,
    Unreadable,
    Copying,
    Stopped,     // by Cancel: this run is over
    Ready,
    ForeignPatch,  // the folder's Patch_D2.mpq is not the original; the player can add it as a mod
    // Only in a run for a mod; Idle, Looking, NoSpace, BadFile, Unreadable and Stopped are in both.
    ModCopying,
    ModFound,      // all of it is in .new, and the run is done: the screen asks for the name (LookAtIncoming)
    ModWindows,
    ModNotYet,
    ModNone,       // no mod in there
};

struct FolderStatus : Words {
    int nRun = 0;
    FolderState eState = FolderState::Idle;
    bool bHaveAll = false;       // the game can start
    bool bCanCopy = false;       // before copying: something other than videos is left to copy
    bool bKeptPatch = false;     // the folder's patch is not the original, and the phone kept its own
    bool bCanKeepPatch = false;  // at ForeignPatch: the phone has a whole one too, though not the original
    int nDone = 0;               // of the files that this run copies
    int nCount = 0;
    int64_t nBytes = 0;
    int64_t nTotalBytes = 0;
    int nCopyCount = 0;          // still to be copied, without the videos
    int64_t nCopyBytes = 0;
    int64_t nVideoBytes = 0;     // the folder's videos that are not on the phone yet
    int64_t nFolderBytes = 0;    // all of the game's files in the folder
};

// Start makes a new run and ends the one before. All else names its run and does nothing when that is over.
// Start, Cancel, End and GetStatus are for any thread, the rest is for one worker thread per run.
class FolderCopy {
public:
    int Start(const Config& tConfig);
    // Never waits for a disk or a read under way.
    void Cancel(int nRun);
    // Ends any run, and returns once nothing of it can write any more: after one write at most.
    void End();
    FolderStatus GetStatus() const;

    // False: the run is over. bUnread: some folder below the picked one could not be read.
    bool Look(int nRun, const std::vector<FolderEntry>& aEntries, bool bUnread);
    // The picked folder can't be read, or a file in it has no size to be found.
    void Unreadable(int nRun);
    std::vector<int> Files(int nRun) const;
    std::vector<FolderSave> Saves(int nRun) const;
    // For a file that had no size. A video whose size stays unknown counts as not there.
    bool SetSize(int nRun, int nFile, int64_t nSize);

    // From ForeignPatch: the phone's stays, and the rest goes on as if the folder had none. False: the run is over, or
    // the phone has no whole one.
    bool KeepPatch(int nRun);
    // False: there is nothing to copy, or the folder can't be read, and the state says why.
    bool Begin(int nRun, bool bVideos);
    // The next file to open; -1: finished, or the run is over.
    int Next(int nRun);
    // Takes nFd over and only ever reads it. True after a damaged file too; false: this copy is over.
    bool Copy(int nRun, int nFile, int nFd);
    // After Copy: the file is another one than when it was listed, so what came in can be half of each. It is removed,
    // and the state is Unreadable. True: go on, for the phone's own Patch_D2.mpq is known by its bytes. False: this copy
    // is over.
    bool Changed(int nRun, int nFile);
    void CantOpen(int nRun, int nFile);
    // ImportCharacter. False: the run is over.
    bool Import(int nRun, const std::string& sSaveDir, const std::string& sBackupDir, const std::string& sName,
                const std::vector<SaveFile>& aFiles, bool bReplace, ImportResult* peResult);

    // ---- a mod ---- a run whose Config::eTask is AddMod; sSharedDir is set then
    // The order is Start, Look, Judge until it is settled, Begin(nRun, true), then Next and Copy to the end as for the
    // originals. The files go to IncomingDir. A single file from the picker is a list of one entry with an empty sDir.
    // An entry without a name only says that its folder is there, for a data folder deeper than the walk goes.
    // Look keeps the list and stays at Looking. Files gives the entries of the archives that are taken, -1 for the
    // others, once Judge is settled. Saves is empty: a mod's characters come by the PC. SetSize and KeepPatch do
    // nothing: the sizes have to be in Look's list. After the last file Next returns -1 and has done FinishIncoming:
    // ModFound, ModNone, BadFile, NoSpace or Unreadable.
    //
    // One round of JudgeMod, on the run's worker. sFolder: the picked folder's name, "" for a single file. nIni and
    // sIni: the entry that ReadIni asked for and its text, -1 and "" before that. aSame: the entries found the same, of
    // all rounds. *ptVerdict: ReadIni and Compare ask for another round, with entries of Look's list; Take has called
    // StartIncoming, and Begin comes next; the rest have set the state and its words. False: the run is over, or .new
    // could not be made and the state says so.
    bool Judge(int nRun, const std::string& sFolder, int nIni, const std::string& sIni, const std::vector<int>& aSame,
               ModVerdict* ptVerdict);

private:
    struct Run;
    using RunPtr = std::shared_ptr<Run>;

    RunPtr Find(int nRun) const;
    bool IsLive(const Run& t) const;
    template <class F>
    bool Change(Run& t, F pfnChange);
    template <class F>
    bool Write(Run& t, F pfnWrite);
    bool Settle(Run& t);
    bool SettleMod(Run& t);
    bool TakeMod(Run& t, const ModVerdict& tVerdict);
    bool GiveUpHalfMod(Run& t);
    void RunOutOfSpace(Run& t, int64_t nFree);
    bool FailFile(Run& t, int nFile, bool bUnsaved);

    mutable std::mutex m_tLock;  // the runs and all that is in them; taken after g_tDataFolder, never before
    int m_nLastRun = 0;
    RunPtr m_pRun;
};

}  // namespace PhoneSetup
