// Win32Posix: finding the game data on the first run (Win32PosixShell.h, POSIX_LocateGameData).
// The game ships without its MPQs: they come from the player's own Diablo II install. The
// kernel looks in D2_MPQ_DIR, beside the .app, in the install directory and in the folder picked
// on an earlier run (Win32PosixKernelPriv.h, MpqDir); when none holds d2data.mpq, the player is
// asked for the folder once, and the choice is kept in Win32Posix.ini for the next launch. The
// folder found is the game's InstallPath (InstallPath_Record), as the install folder is on Windows.
// A mod (D2_MOD) starts only when it is installed whole, on top of the same originals.
#if !defined(_WIN32) && D2_BACKEND_POSIX

#include <SDL3/SDL.h>
#include <stdio.h>

#include <string>

#include "Source/StormMac/Win32Posix/ModLibrary.h"
#include "Source/StormMac/Win32Posix/Phone.h"
#include "Source/StormMac/Win32Posix/Win32PosixKernelPriv.h"

using namespace Win32Posix;

namespace {

constexpr const char* kTitle = "Diablo II";

#if !defined(__ANDROID__)
struct FolderChoice {
    bool bDone = false;
    bool bFailed = false;
    std::string sFolder;  // empty when the player cancelled
};

void SDLCALL OnFolderChosen(void* pUser, const char* const* pszFiles, int nFilter) {
    (void)nFilter;
    FolderChoice* pChoice = (FolderChoice*)pUser;
    if (pszFiles == nullptr) {
        pChoice->bFailed = true;
    } else if (pszFiles[0] != nullptr) {
        pChoice->sFolder = pszFiles[0];
    }
    pChoice->bDone = true;
}

// The native folder picker, run to its answer on this (the main) thread.
FolderChoice AskForFolder() {
    FolderChoice tChoice;
    SDL_PropertiesID hProps = SDL_CreateProperties();
    SDL_SetStringProperty(hProps, SDL_PROP_FILE_DIALOG_TITLE_STRING,
                          "Choose your Diablo II folder (the one with d2data.mpq)");
    SDL_SetStringProperty(hProps, SDL_PROP_FILE_DIALOG_ACCEPT_STRING, "Use This Folder");
    std::string sStart = HomeDir();
    SDL_SetStringProperty(hProps, SDL_PROP_FILE_DIALOG_LOCATION_STRING, sStart.c_str());
    SDL_ShowFileDialogWithProperties(SDL_FILEDIALOG_OPENFOLDER, OnFolderChosen, &tChoice, hProps);
    while (!tChoice.bDone) {
        SDL_Event tEvent;
        if (SDL_WaitEventTimeout(&tEvent, 100) && tEvent.type == SDL_EVENT_QUIT) {
            break;
        }
    }
    SDL_DestroyProperties(hProps);
    return tChoice;
}
#endif

// The originals, if need be after asking for them; false when there are none.
bool LocateOriginals() {
    if (HasGameData(MpqDir())) {
        return true;
    }
#ifdef __ANDROID__
    const std::string& sMpqDir = MpqDir();
    fprintf(stderr, "Win32Posix: no d2data.mpq in %s\n", sMpqDir.c_str());
    std::string sMsg =
        "Diablo II needs these files from version 1.14d with Lord of Destruction: d2data.mpq, d2char.mpq, "
        "d2sfx.mpq, d2speech.mpq, d2music.mpq, d2exp.mpq, d2xmusic.mpq, d2xtalk.mpq and Patch_D2.mpq. "
        "The videos, d2video.mpq and d2xvideo.mpq, are optional.\n\nCopy them to:\n" +
        sMpqDir + "\n\nThen relaunch the app.";
    if (!SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_INFORMATION, kTitle, sMsg.c_str(), nullptr)) {
        fprintf(stderr, "Win32Posix: SDL_ShowSimpleMessageBox failed (%s)\n", SDL_GetError());
    }
    return false;
#else
    fprintf(stderr, "Win32Posix: no d2data.mpq in %s; asking for the game folder\n", MpqDir().c_str());
    if (!SDL_InitSubSystem(SDL_INIT_VIDEO | SDL_INIT_EVENTS)) {
        fprintf(stderr, "Win32Posix: no folder picker (%s)\n", SDL_GetError());
        return false;
    }
    const char* szNotFound = nullptr;
    for (;;) {
        if (szNotFound) {
            SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_WARNING, kTitle, szNotFound, nullptr);
        }
        FolderChoice tChoice = AskForFolder();
        if (tChoice.bFailed) {
            fprintf(stderr, "Win32Posix: the folder picker failed (%s)\n", SDL_GetError());
        }
        if (tChoice.sFolder.empty()) {
            SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_INFORMATION, kTitle,
                                     "Diablo II needs the game files from your own Diablo II install "
                                     "(the folder with d2data.mpq, d2exp.mpq and the other .mpq files).\n\n"
#if defined(__APPLE__)
                                     "Place that folder next to Diablo II.app, put the .mpq files in "
                                     "~/Library/Application Support/Diablo II, or choose the folder the "
                                     "next time the game starts.",
#else
                                     "Place that folder next to the diablo2 program, put the .mpq files in "
                                     "~/.local/share/Diablo II, or choose the folder the "
                                     "next time the game starts.",
#endif
                                     nullptr);
            return false;
        }
        if (!HasGameData(tChoice.sFolder)) {
            szNotFound = "That folder has no d2data.mpq. Choose the folder your Diablo II is installed in.";
            continue;
        }
        if (!MpqDir_Store(tChoice.sFolder)) {
            fprintf(stderr, "Win32Posix: could not keep the game folder in Win32Posix.ini\n");
        }
        fprintf(stderr, "Win32Posix: game data in %s\n", MpqDir().c_str());
        return true;
    }
#endif
}

}  // namespace

int POSIX_LocateGameData(void) {
    if (!LocateOriginals()) {
        return 0;
    }
    if (!ModId().empty() && !PhoneSetup::IsInstalled({MpqDir(), SharedDir()}, ModId())) {
        fprintf(stderr, "Win32Posix: the mod %s is not whole in %s\n", ModId().c_str(), ModMpqDir().c_str());
        if (!SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_WARNING, kTitle,
                                      "This mod's files are missing or damaged. Add the mod again.", nullptr)) {
            fprintf(stderr, "Win32Posix: SDL_ShowSimpleMessageBox failed (%s)\n", SDL_GetError());
        }
        return 0;
    }
    if (!InstallPath_Record()) {
        fprintf(stderr, "Win32Posix: could not keep InstallPath in the registry\n");
    }
    Phone::NoteStarting();
    return 1;
}

#endif  // !defined(_WIN32) && D2_BACKEND_POSIX
