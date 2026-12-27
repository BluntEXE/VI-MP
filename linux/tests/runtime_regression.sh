#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Runtime regressions without a title, display, microphone or remote server. Dependencies:
# GCC, rustc, pkg-config + libopus-dev. All generated objects, DSOs and executables are temporary.
set -euo pipefail
cd "$(dirname "$0")/../.."
tmp=$(mktemp -d)
trap 'rm -rf -- "$tmp"' EXIT
cxx=${CXX:-g++}
mod=linux/vimp-mod
incs=(-Iclient -I"$mod/compat/include" -I"$mod/vendor/pengvin-mod/include" -Ilinux/core -I"$mod/port" -I"$mod/sdk/vicehook/inc")
cflags=(-std=c++20 -Wno-volatile)
"$cxx" "${cflags[@]}" "${incs[@]}" linux/tests/runtime/entry_size.cpp "$mod/port/start.cpp" -o "$tmp/abi"
"$tmp/abi"
"$cxx" "${cflags[@]}" "${incs[@]}" linux/tests/runtime/create_slot.cpp -o "$tmp/slot"
"$tmp/slot"
"$cxx" "${cflags[@]}" "${incs[@]}" linux/tests/runtime/program_io.cpp -pthread -o "$tmp/io"
timeout 5 "$tmp/io"
printf '#[path = "%s/%s/src/host/pass.rs"]\nmod pass;\n' "$PWD" "$mod" >"$tmp/pass_test.rs"
rustc --test "$tmp/pass_test.rs" -o "$tmp/pass"; "$tmp/pass"
rustc --edition 2024 --crate-type rlib --crate-name pengvin_mod "$mod/vendor/pengvin-mod/src/lib.rs" -o "$tmp/libpengvin_mod.rlib"
rustc --edition 2024 --test "$mod/src/pad.rs" --extern "pengvin_mod=$tmp/libpengvin_mod.rlib" -o "$tmp/pad"; "$tmp/pad"
"$cxx" -std=c++17 -DMAKE_LIB -DLUA_USE_LONGJMP -DLUA_SANDBOX -DGLM_ENABLE_EXPERIMENTAL -DGLM_FORCE_INLINE \
  -DGLM_FORCE_Z_UP -DGLM_FORCE_DEFAULT_ALIGNED_GENTYPES -Ithird_party/cfxlua -Ithird_party/cfxlua/libs/glm -w \
  -c third_party/cfxlua/cfxlua_c.cpp -o "$tmp/cfx.o"
"$cxx" -std=c++17 -Iclient -Ithird_party/cfxlua linux/tests/script_watch_linux_unit.cpp "$mod/port/script_watch_linux.cpp" \
  "$tmp/cfx.o" -lm -ldl -o "$tmp/watch"
timeout 8 "$tmp/watch"
"$cxx" -shared -fPIC linux/tests/runtime/fake_capture.cpp -o "$tmp/libpulse.so.0"
ln -s libpulse.so.0 "$tmp/libasound.so.2"
read -r -a opus <<<"$(pkg-config --cflags --libs opus)"
"$cxx" "${cflags[@]}" "${incs[@]}" linux/tests/runtime/voice_shutdown.cpp "$mod/port/voice_linux.cpp" \
  client/voice.cpp "${opus[@]}" -pthread -ldl -o "$tmp/voice"
for backend in pulse alsa; do
  LD_LIBRARY_PATH="$tmp${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}" VIMP_VOICE_BACKEND="$backend" timeout 5 "$tmp/voice"
done
printf '%s\n' 'runtime: ABI, late create, helper bounds, scheduler, selected pad, Lua and audio checks passed'
