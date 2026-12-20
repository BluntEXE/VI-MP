#pragma once

#ifdef _WIN32
#define VIMP_GAMECALL
#else
#define VIMP_GAMECALL __attribute__((ms_abi))
#endif

#if (defined(_WIN32) && defined(_MSC_VER)) || defined(PENGVIN_NATIVE)
#define VIMP_GAME_MEMORY 1
#endif

#ifndef _WIN32
#include <windows.h>
namespace vimp {
template <class Body, class Cleanup>
bool tryFinally(Body&& body, Cleanup&& cleanup) {
    volatile bool faulted = false;
    __try {
        body();
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        faulted = true;
    }
    cleanup();
    return faulted;
}
}  // namespace vimp
#endif
