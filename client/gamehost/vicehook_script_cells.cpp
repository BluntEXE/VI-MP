#include "script_cells.h"
#include <main.h>

namespace vimp::gamehost::detail {

ScriptCells::ScriptCells(std::uint64_t declared_id) { nativeInit(declared_id); }
void ScriptCells::push(std::uint64_t cell) { nativePush64(cell); }
const std::uint64_t* ScriptCells::finish() { return nativeCall(); }

} // namespace vimp::gamehost::detail
