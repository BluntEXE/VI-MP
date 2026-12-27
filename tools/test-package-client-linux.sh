#!/usr/bin/env bash
# Offline packaging contract. Every input binary/assembly is inert text; never run it or require the game.
set -euo pipefail
root=$(cd "$(dirname "$0")/.." && pwd)
tmp=$(mktemp -d); trap 'rm -rf "$tmp"' EXIT
mkdir -p "$tmp"/{cs,js/licenses,out}
for f in vimp mod helper nui mod.toml cs/CitizenFX.Core.Client.dll js/libvimp_js.so js/icudtl.dat; do printf 'fixture %s\n' "$f" > "$tmp/$f"; done
for n in V8 ICU zlib Abseil; do printf '%s notice fixture\n' "$n" > "$tmp/js/licenses/$n.txt"; done
pack() {
    bash "$root/tools/package-client-linux.sh" 0.0.0-test "$tmp/vimp" "$tmp/mod" "$tmp/helper" \
        "$tmp/nui" "$tmp/mod.toml" "$tmp/cs" "$1" "$tmp/out"
}
for v8 in - "$tmp/js"; do
    archive=$(pack "$v8")
    manifest_rows=$(python3 "$root/tools/linux-client-sums.py" "$archive" VI-MP-client-v0.0.0-test-linux-x64)
    grep -q "  linux/vimp-linux-nui$" <<<"$manifest_rows"
    mkdir -p "$tmp/unpack"; tar -xzf "$archive" -C "$tmp/unpack"
    (cd "$tmp/unpack/VI-MP-client-v0.0.0-test-linux-x64"
      for f in vimp libvimp_mod.so vimp-linux-helper vimp-linux-nui; do test -x "$f"; done
      for f in OFL-BarlowCondensed.txt OFL-Selawik.txt OFL-OpenSans.txt LICENSE.kerosene-MIT NOTICE-pengvin-shim.md NOTICE-vicehook-sdk.md LICENSE-vicehook-sdk.txt LICENSE-pengvin-mod.txt; do test -s "licenses/$f"; done
      keys=$(awk -F'\t' '!/^#/ {print $2}' client.sha256 | LC_ALL=C sort)
      expected=$(printf '%s\n' mod.toml libvimp_mod.so vimp-linux-helper vimp-linux-nui; test "$v8" = - || echo v8/libvimp_js.so)
      test "$keys" = "$(LC_ALL=C sort <<<"$expected")"
      sha256sum --check --strict < <(awk -F'\t' '!/^#/ {print $1 "  " $2}' client.sha256)
      if [[ "$v8" != - ]]; then for n in V8 ICU zlib Abseil; do test -s "v8/licenses/$n.txt"; done
      else test ! -e v8; fi
    )
done
# A valid hash for a different role, or a tracked file omitted from the manifest, must not publish.
pkg=VI-MP-client-v0.0.0-test-linux-x64
printf changed > "$tmp/unpack/$pkg/vimp-linux-nui"
tar czf "$tmp/bad.tgz" -C "$tmp/unpack" "$pkg"
if python3 "$root/tools/linux-client-sums.py" "$tmp/bad.tgz" "$pkg"; then exit 1; fi
sed -i '/vimp-linux-nui$/d' "$tmp/unpack/$pkg/client.sha256"
tar czf "$tmp/bad.tgz" -C "$tmp/unpack" "$pkg"
if python3 "$root/tools/linux-client-sums.py" "$tmp/bad.tgz" "$pkg"; then exit 1; fi
mv "$tmp/js/licenses/ICU.txt" "$tmp/js/licenses/ICU.missing"
if pack "$tmp/js"; then echo 'accepted an incomplete V8 notice set' >&2; exit 1; fi
mv "$tmp/nui" "$tmp/nui.missing"
if pack -; then echo 'accepted a missing NUI helper' >&2; exit 1; fi
echo 'Linux client packaging contracts passed (with/without JS, negatives).'
