#pragma once

#include <cstdio>

#include "poligon/core/crash_handler.h"

// Minimal test helpers. A test is a program: call Expect for every check and
// return test::ExitCode() from main.
namespace test {

// Every test program that includes this header has the crash handler before main: a crash, abort() (a
// flecs assertion) or a failed assertion of the debug C runtime then reports with its call stack and ends
// the program at once (exit code 4), instead of opening a dialog box that leaves the test waiting until
// CTest's timeout. The report also goes to <program>_crash.txt beside the test.
inline const bool crash_handler_installed = [] {
    poligon::InstallCrashHandler();
    return true;
}();

inline int failure_count = 0;

inline void Expect(bool condition, const char* description) {
    if (!condition) {
        std::printf("FAIL: %s\n", description);
        ++failure_count;
    }
}

inline int ExitCode() {
    if (failure_count != 0) {
        std::printf("%d check(s) failed\n", failure_count);
        return 1;
    }
    return 0;
}

} // namespace test
