// How many script references VI:MP may still make for the game's own entities (clearworld.h guardedMakeRef).
//
// Natives take a reference, not an entity pointer, and the game keeps references in a table of fixed size. An entity
// keeps its place until it is deleted, and with no place left the game stops itself (int3 at game+0xD3BBEF), on
// whichever thread asks next. So a part of the table is always left to the game.
#pragma once
#include <cstdint>

namespace refbudget {

inline uint32_t kept(uint32_t capacity) { return capacity / 4; }

// 0: none. Also for numbers that are no table's.
inline uint32_t room(uint32_t capacity, uint32_t used) {
    if (!capacity || used > capacity) return 0;
    const uint32_t left = capacity - used, keep = kept(capacity);
    return left > keep ? left - keep : 0;
}

}  // namespace refbudget
