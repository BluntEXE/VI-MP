// The active game input provider is selected at build time.
#pragma once
#include "vicehook_input.h"

namespace vimp::gamehost::input {
using Active = GameInput<ViceHookInput>;
}
