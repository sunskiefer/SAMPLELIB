#!/usr/bin/env bash
# SAMPLELIB (L'Cronx): the release zips.
#   ./release.sh 0.2.6                 SAMPLELIB-<v>-mpc-armv7.zip   (Force, Gen1; plugin/build.sh first)
#   ARCH=aarch64 ./release.sh 0.2.6    SAMPLELIB-<v>-mpc-aarch64.zip (Gen2; ARCH=aarch64 plugin/build.sh first)
#   ./release.sh 0.2.6 sdk             SAMPLELIB-<v>-mpc-sdk.zip     (MPC OS 3.10.1 and later, from the two zips)
# Packed by third_party/mpc-release-tools: open-mpc/mpc-vst-plugins' current tools with one fix so the L'Cronx apostrophe
# stays plain in plugin-meta.xml (see VENDORED.txt). Every zip carries plugin.json; install.sh / uninstall.sh are
# checked with sh -n. data/user (patterns, layout) is kept on updates.
set -euo pipefail
VER="${1:?version}"
HERE="$(cd "$(dirname "$0")" && pwd)"
REL="$HERE/third_party/mpc-release-tools"
ARCH="${ARCH:-armv7}"
if [ "${2:-}" = sdk ]; then
  python3 "$REL/sdk_zip.py" "$HERE/dist/SAMPLELIB-$VER-mpc-sdk.zip" "$HERE/dist/SAMPLELIB-$VER-mpc-armv7.zip" "$HERE/dist/SAMPLELIB-$VER-mpc-aarch64.zip"
  exit 0
fi
OUT="$HERE/dist"; mkdir -p "$OUT"
cd "$HERE/plugin"
rm -f data/samplelib.log   # a log from a test run never ships
mkdir -p build/extra-tools && cp tools/layout-editor.html build/extra-tools/
BD=build/arm; [ "$ARCH" = aarch64 ] && BD=build/arm64
python3 "$REL/release.py" --so $BD/samplelib.so --id samplelib --repo sunskiefer/SAMPLELIB --skin "build/skin/L'Cronx - VST - SAMPLELIB" \
  --extra data:data --extra build/extra-tools:tools --user-data data/user \
  --entry build/pluginlist-entry.xml --version "$VER" --license PolyForm-Noncommercial-1.0.0 \
  --about "SAMPLELIB: free sample libraries (Citizen DJ, world and folk, early jukebox, orchestral instruments, NASA) as a touch sample pool and sequencer on the Force, its sound on the track." \
  --requires "Wi-Fi (the sounds stream from the archives that hold them)" -o "$OUT/plugin-only"
ZIP="SAMPLELIB-$VER-mpc-$ARCH.zip"
S="$(mktemp -d)"; trap 'rm -rf "$S"' EXIT
unzip -q "$OUT/plugin-only/$ZIP" -d "$S"
TOP="$S/SAMPLELIB-$VER"
mkdir -p "$TOP/docs"
cp "$HERE/README.md" "$HERE/CHANGELOG.md" "$HERE/LICENSE" "$HERE/THIRD-PARTY.txt" "$TOP/"
cp "$HERE/docs/USER-GUIDE.md" "$TOP/docs/"
# the packing tool's INSTALL.md says "Tested on an MPC Live III" of Gen2 installs in general: not true of this plugin yet
[ "$ARCH" = aarch64 ] && sed -i 's/^  Tested on an MPC Live III\. Installing/  This build has not been tested on a device yet. Installing/' "$TOP/INSTALL.md"
python3 "$HERE/tools/sums.py" "$TOP"
for f in "$TOP/install.sh" "$TOP/uninstall.sh"; do sh -n "$f"; done && echo "sh -n: install.sh and uninstall.sh OK"
(cd "$TOP" && sha256sum -c SHA256SUMS >/dev/null) && echo "SHA256SUMS OK"
python3 - "$S" "SAMPLELIB-$VER" "$OUT/$ZIP" <<'PY'
import sys, os, zipfile, stat
base, top, out = sys.argv[1], sys.argv[2], sys.argv[3]
with zipfile.ZipFile(out, "w", zipfile.ZIP_DEFLATED, compresslevel=9) as z:
    for root, dirs, files in os.walk(os.path.join(base, top)):
        dirs.sort()
        for f in sorted(files):
            full = os.path.join(root, f); rel = os.path.relpath(full, base)
            st = os.lstat(full)
            zi = zipfile.ZipInfo(rel, date_time=(2026, 12, 13, 0, 0, 0))
            zi.external_attr = (stat.S_IFREG | (st.st_mode & 0o777)) << 16
            zi.compress_type = zipfile.ZIP_DEFLATED
            with open(full, "rb") as fh: z.writestr(zi, fh.read(), compresslevel=9)
print("->", out, round(os.path.getsize(out) / 1e6, 1), "MB")
PY
rm -rf "$OUT/plugin-only"
