// The interaction labels, inputs and list menu (client/native_interactions.cpp) are not ported to PengVIn.
#include "native_interactions.h"

namespace native_interactions {
const char* init(uintptr_t, uint32_t) { return "unsupported on Linux"; }
const char* setLabelText(int, const char*, size_t) { return "unsupported on Linux"; }
const char* insertListMenuItem(const char*, size_t, bool, bool, bool, int) { return "unsupported on Linux"; }
bool getActionInput(int, uint16_t&, uint16_t&) { return false; }
const char* setActionInput(const char*, int, uint16_t, uint16_t) { return "unsupported on Linux"; }
int setActionsByNameHidden(const char*, uint32_t, bool) { return -1; }
void resourceStopped(const char*) {}
}  // namespace native_interactions
