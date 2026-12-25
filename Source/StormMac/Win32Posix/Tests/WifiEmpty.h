// Wi-Fi play: for the tests that a part which isn't built yet refuses and never pretends.
#pragma once
#include <cstdio>

inline int g_nFailures;

inline void Check(bool bOk, const char* szFile, int nLine, const char* szWhat) {
    if (!bOk) {
        printf("FAIL %s:%d: %s\n", szFile, nLine, szWhat);
        g_nFailures++;
    }
}
#define CHECK(bCondition) Check((bCondition), __FILE__, __LINE__, #bCondition)

inline int Result() {
    printf(g_nFailures ? "%d failures\n" : "all passed\n", g_nFailures);
    return g_nFailures ? 1 : 0;
}
