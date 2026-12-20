// The default host input binding. All calls use ViceHook's public SDK.
#pragma once

#include "input.h"
#include <main.h>

namespace vimp::gamehost::input {

struct ViceHookInput {
    template<KeyHandler Handler>
    static void subscribe() { ::keyboardHandlerRegister(&dispatch<Handler>); }

    template<KeyHandler Handler>
    static void unsubscribe() { ::keyboardHandlerUnregister(&dispatch<Handler>); }

    static void blockForFrame(FrameBlock block) {
        switch (block) {
        case FrameBlock::keyboard:
            ::blockGameInput(VH_BLOCK_KEYBOARD);
            return;
        case FrameBlock::keyboardAndPadNavigation:
            ::blockGameInput(VH_BLOCK_KEYBOARD | VH_BLOCK_PAD_NAV);
            return;
        }
    }

private:
    template<KeyHandler Handler>
    static void dispatch(DWORD key, WORD repeats, BYTE scan, BOOL extended, BOOL alt, BOOL wasDown, BOOL isUp) {
        Handler({static_cast<std::uint32_t>(key), static_cast<std::uint16_t>(repeats),
                 static_cast<std::uint8_t>(scan), extended != 0, alt != 0, wasDown != 0, isUp != 0});
    }
};


}  // namespace vimp::gamehost::input
