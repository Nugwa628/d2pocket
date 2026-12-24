// PhoneSetup: what the server says and takes for mods (PhoneSetup.h, PhoneSetupInternal.h).
// The build looks for the next include to leave d2_platform.h out of this unit (_reads_host in cmake/*-modern.cmake):
// its Winsock names clash with the host's sockets.
#if 0
#include "Source/StormMac/Win32Posix/Win32PosixHost.h"
#endif
#if !defined(_WIN32)

#include "Source/StormMac/Win32Posix/PhoneSetupInternal.h"

// Stubs, W2's to fill: the server does not call them yet.
namespace PhoneSetup {

bool FindGame(const Config& tConfig, const std::string& sId, RequestedGame* ptGame) {
    if (!sId.empty()) {
        return false;
    }
    *ptGame = RequestedGame();
    ptGame->sSaveDir = tConfig.sSaveDir;
    ptGame->sBackupDir = tConfig.sBackupDir;
    ptGame->tLabel = LabelOf({tConfig.sDataDir, tConfig.sSharedDir}, sId);
    ptGame->bHasLimits = true;
    return true;
}

std::string GamesJson(const Config& /*tConfig*/) { return "[]"; }

bool ParseModList(const std::string& /*sBody*/, ModSource* /*ptSource*/, std::vector<int>* /*paSame*/) { return false; }

std::string ModAskJson(const ModSource& /*tSource*/, const ModVerdict& /*tVerdict*/) { return ""; }

}  // namespace PhoneSetup

#endif  // !defined(_WIN32)
