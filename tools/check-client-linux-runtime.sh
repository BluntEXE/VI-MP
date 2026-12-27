#!/usr/bin/env bash
# Executed only inside the release workflow's disposable OS containers, with the extracted archive mounted read-only.
set -euo pipefail
cd /srv/vimp
export DEBIAN_FRONTEND=noninteractive
apt-get update -qq
# libwebkit2gtk-4.1-0 pulls in the distro's GTK3 runtime (including the t64 rename).
apt-get install -y --no-install-recommends libwebkit2gtk-4.1-0 libopus0 ca-certificates curl
for file in vimp libvimp_mod.so vimp-linux-helper vimp-linux-nui v8/*.so; do
    [[ "$file" == 'v8/*.so' ]] && continue
    deps=$(ldd "$file") || { echo "not a runnable ELF: $file" >&2; exit 1; }
    if grep -Fq 'not found' <<<"$deps"; then printf '%s:\n%s\n' "$file" "$deps" >&2; exit 1; fi
done
sha256sum --check --strict < <(awk -F'\t' '!/^#/ {print $1 "  " $2}' client.sha256)
# Run a read-only entry point: no display, game or network session is needed.
./vimp --help > /dev/null
