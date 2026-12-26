// The controller and touch tests: one binary, one entry function per file.
#pragma once

#include <stdio.h>

extern int g_nPadChecks;
extern int g_nPadFailures;

inline void PadCheck(bool bOk, const char* szFile, int nLine, const char* szWhat) {
    g_nPadChecks++;
    if (!bOk) {
        printf("FAIL %s:%d: %s\n", szFile, nLine, szWhat);
        g_nPadFailures++;
    }
}

#define PAD_CHECK(bCondition) PadCheck((bCondition), __FILE__, __LINE__, #bCondition)

void TestPadLogic();
void TestPadSettings();
void TestLootRules();
void TestMoveRules();
void TestRefillRules();
void TestPadSnap();
void TestPadTouch();
void TestPadTarget();
void TestControls();
void TestBackground();
