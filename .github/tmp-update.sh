# <where files come from> <which build> <installed|refused>
set -uo pipefail
root=$(cd .. && pwd); log="$root/site.log"; : > "$log"
if [ "$1" != github ]; then
  node .github/tmp-site.mjs "$1" "$(cygpath -m "$root")" > "$log" 2>&1 & site=$!
  for i in $(seq 90); do grep -q ready "$log" && break; sleep 1; done
fi
dir="$root/run-$1-$2"; mkdir -p "$dir/server"; cp "$root/$2/vimp.exe" "$dir/"
echo mine > "$dir/config.ini"; echo mine > "$dir/server/server.cfg"
before=$(sha256sum < "$dir/vimp.exe")
"$dir/vimp.exe" update --stable; code=$?
[ "$1" = github ] || kill $site
cat "$log"; ls "$dir"
after=$(sha256sum < "$dir/vimp.exe")
echo "exit $code"
if [ "$3" = refused ]; then [ $code != 0 ] && [ "$before" = "$after" ] && [ ! -f "$dir/vimp.asi" ] && echo "OK: refused"; exit; fi
set -e
[ $code = 0 ]; [ "$before" != "$after" ]
grep -qx mine "$dir/server/server.cfg"
# The files are the release's own.
gh release download v0.3.8 -R VI-MP/VI-MP -p SHA256SUMS.txt -O "$root/sums.txt" --clobber
for f in vimp.exe vimp.asi; do grep -i "$(sha256sum < "$dir/$f" | cut -c1-64)" "$root/sums.txt"; done
if [ "$1" != github ]; then grep -q "GET /v1/latest/stable" "$log"; fi
if [ "$1" = signed ]; then grep -q "GET /download/v0.3.8/VI-MP-v0.3.8-windows-x64.zip" "$log"; fi
echo "OK: installed"
