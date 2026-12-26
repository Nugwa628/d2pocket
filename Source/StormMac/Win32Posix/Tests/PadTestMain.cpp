// Runs the controller and touch tests; built and registered from linux-modern.cmake.
#include "Source/StormMac/Win32Posix/Tests/PadTest.h"

int g_nPadChecks;
int g_nPadFailures;

// Runs one file's tests and prints how many checks it made: 0 is a file nobody has filled in.
static void Run(const char* szFile, void (*pfnTest)()) {
    const int nChecks = g_nPadChecks, nFailures = g_nPadFailures;
    pfnTest();
    printf("%s: %d checks, %d failures\n", szFile, g_nPadChecks - nChecks, g_nPadFailures - nFailures);
}

int main() {
    Run("PadLogicTest.cpp", TestPadLogic);
    Run("PadSettingsTest.cpp", TestPadSettings);
    Run("LootRulesTest.cpp", TestLootRules);
    Run("MoveRulesTest.cpp", TestMoveRules);
    Run("RefillRulesTest.cpp", TestRefillRules);
    Run("PadSnapTest.cpp", TestPadSnap);
    Run("PadTouchTest.cpp", TestPadTouch);
    Run("PadTargetTest.cpp", TestPadTarget);
    Run("ControlsTest.cpp", TestControls);
    Run("BackgroundTest.cpp", TestBackground);
    printf("%d failures\n", g_nPadFailures);
    return g_nPadFailures ? 1 : 0;
}
