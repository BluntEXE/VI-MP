// The game's own map screen (M, and the map of the pause menu): where the name of a blip under the mouse is written.
//
// The game writes it at the middle of the screen, where the cursor of a controller always is. The mouse moves the cursor
// away from there. The screen is built from a layout document (RBF0, `map_scripted/screens/map_scripted_main`) each time
// the map opens, read through the function pausemenu.cpp hooks. We hand the game that document with the name beside the
// cursor, made from the game's own bytes (nothing of the game is in this repository).
//
// A document that is not the one we know is left as it is (one line in vimp.log).
#pragma once
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace map_layout {

// Past this place on the game's 3840 wide canvas the name goes on the cursor's left, or it would leave the screen.
inline constexpr double kCaptionFlip = 2750;

bool isMap(const uint8_t* data, size_t size);
// The document with our changes. False (and why) leaves the game's own.
bool build(const uint8_t* data, size_t size, std::vector<uint8_t>& out, std::string* error);

}  // namespace map_layout
