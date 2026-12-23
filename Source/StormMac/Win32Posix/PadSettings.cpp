// Win32Posix: the pad and touch settings and bindings, kept in Win32Posix.ini. No SDL: the server build compiles it too.
#include "Source/StormMac/Win32Posix/Win32PosixPad.h"

#if !defined(_WIN32) && D2_BACKEND_POSIX

namespace Win32Posix::Pad {

static Settings s_tSettings;

const Settings& GetSettings() {
    return s_tSettings;
}

bool SaveSettings(const Settings& tSettings) {
    s_tSettings = tSettings;
    return false;
}

void DefaultSettings(Settings* pSettings) {
    *pSettings = Settings();
}

int ReadSettingsFile(const char* szIniFile, Settings* pSettings) {
    DefaultSettings(pSettings);
    return 0;
}

bool WriteSettingsFile(const char* szIniFile, const Settings& tSettings) {
    return false;
}

void SetBinding(Settings* pSettings, Command eCommand, int nSlot, Binding tBinding) {
}

Command FindBinding(const Settings& tSettings, Context eContext, Binding tBinding) {
    return kNoCommand;
}

const char* CommandKey(Command eCommand) {
    return "";
}

const char* CommandTitle(Command eCommand) {
    return "";
}

const char* ButtonName(PadButton eButton) {
    return "";
}

}  // namespace Win32Posix::Pad

#endif  // !defined(_WIN32) && D2_BACKEND_POSIX
