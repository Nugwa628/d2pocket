// Runs the controller and touch tests; built and registered from linux-modern.cmake.
#include "Source/StormMac/Win32Posix/Tests/PadTest.h"

int g_nPadFailures;

int main() {
    TestPadLogic();
    TestPadSettings();
    TestPadSnap();
    TestPadTouch();
    TestPadTarget();
    printf("%d failures\n", g_nPadFailures);
    return g_nPadFailures ? 1 : 0;
}
