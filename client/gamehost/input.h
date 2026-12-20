// The client-side host input boundary. These are events delivered to this game's
// window, not a system keyboard API. This header has no platform/SDK dependency.
#pragma once

#include <cstdint>

namespace vimp::gamehost::input {

struct KeyEvent {
    std::uint32_t key;       // virtual-key code (including translated pad navigation)
    std::uint16_t repeats;
    std::uint8_t scan;
    bool extended, alt, wasDown, isUp;
};

using KeyHandler = void (*)(const KeyEvent&);

// These are the two intents requested by the current UI. Applies to the game
// for this frame only; do not cache a mask across frames or suppress listeners.
enum class FrameBlock { keyboard, keyboardAndPadNavigation };

// Backend binding is compile-time: the same handler always has the same native
// callback identity on subscribe/unsubscribe. No event buffering, ownership
// transfer or replacement of the existing UI's registration/priority rules.
template<class Backend>
struct GameInput {
    template<KeyHandler Handler>
    static void subscribe() {
        static_assert(Handler != nullptr, "input handler must be non-null");
        Backend::template subscribe<Handler>();
    }
    template<KeyHandler Handler>
    static void unsubscribe() {
        static_assert(Handler != nullptr, "input handler must be non-null");
        Backend::template unsubscribe<Handler>();
    }
    static void blockForFrame(FrameBlock block) { Backend::blockForFrame(block); }
};
}  // namespace vimp::gamehost::input
