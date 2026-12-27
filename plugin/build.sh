#!/usr/bin/env bash
# SAMPLELIB (L'Cronx): build the plugin for the Akai Force and the Gen1 MPCs (armv7-a hard-float, glibc <= 2.17 symbols).
# ARM only, nothing else is built.
#   MPC_VST=/path/to/mpc-vst-plugins ./build.sh                -> build/arm, build/package      (Force, Gen1)
#   ARCH=aarch64 MPC_VST=/path/to/mpc-vst-plugins ./build.sh   -> build/arm64, build/package-aarch64 (Gen2)
# MPC_VST = sunskiefer/mpc-vst-plugins @ 3845bea (Q-Link/automation fix #486-#489, apostrophe-safe release.py).
set -euo pipefail
HERE="$(cd "$(dirname "$0")" && pwd)"; cd "$HERE"
MPC_VST="${MPC_VST:?set MPC_VST to your mpc-vst-plugins checkout}"
ZIG="${ZIG:-python3 -m ziglang}"
NAME="$(python3 -c "import json;print(\"L'Cronx - VST - \"+json.load(open('vst.json'))['name'])")"
SO="$(python3 -c "import json;print(json.load(open('vst.json'))['so'])")"
ARCH="${ARCH:-armv7}"   # armv7: the Force and the Gen1 MPCs; aarch64: the Gen2 MPCs (MPC Live III, XL, One G2, Key 37 G2)
if [ "$ARCH" = aarch64 ]; then
  TGT="-target aarch64-linux-gnu.2.36 -ffp-contract=off"; BD=build/arm64; GLIBC_MAX=2.36; PKGROOT=build/package-aarch64
else
  TGT="-target arm-linux-gnueabihf.2.31 -mcpu=generic+v7a+vfp3d16-d32-neon+thumb2 -ffp-contract=off"; BD=build/arm; GLIBC_MAX=2.17; PKGROOT=build/package
fi
mkdir -p build/tools "$BD"
[ -x build/tools/shadow_art ] || gcc -O2 -w -I"$MPC_VST/tools/vendor/force-shadow/tools" -x c -o build/tools/shadow_art "$MPC_VST/tools/shadow_art.c" -lm
rm -rf build/skin
CONF=vst.json
if [ "$ARCH" = aarch64 ]; then   # Gen2's own places (data/layout-gen2.txt): the WHEEL knob goes with BPM and the pool heading
  sed 's/^knob cx=303 cy=152 /knob cx=303 cy=200 /' layout.conf > layout-gen2.tmp.conf
  grep -q '^knob cx=303 cy=200 ' layout-gen2.tmp.conf
  sed 's/"layout": "layout.conf"/"layout": "layout-gen2.tmp.conf"/' vst.json > vst-gen2.tmp.json
  CONF=vst-gen2.tmp.json
  trap 'rm -f layout-gen2.tmp.conf vst-gen2.tmp.json' EXIT
fi
SHADOW_ART="$PWD/build/tools/shadow_art" python3 "$MPC_VST/tools/gen_vst.py" "$CONF"
[ -f build/params.h ] && [ -d "build/skin/$NAME/Plugin Skins" ]
COMMON="-O2 -fPIC -fvisibility=hidden -ffunction-sections -fdata-sections -DNDEBUG -Wall -Wno-unused-function -Wno-missing-braces -std=gnu11"
OBJS=""
for f in src/samplelib.c src/sl_data.c src/sl_net.c src/sl_scan.c src/sl_screen.c src/frame_hook.c "$MPC_VST/wrapper/vst2_wrap.c"; do
  o="$BD/$(basename "$f").o"
  W=""; case "$f" in *vst2_wrap.c|*sl_net.c) W="-w";; esac
  $ZIG cc $TGT $COMMON $W -Ibuild -Isrc -Ithird_party/curl/include -I"$MPC_VST/wrapper" -c "$f" -o "$o"
  OBJS="$OBJS $o"
done
printf '{\n  global: VSTPluginMain;\n  local: *;\n};\n' > "$BD"/exports.map
$ZIG cc $TGT -shared -fPIC -Wl,--no-undefined -Wl,--version-script="$BD"/exports.map -Wl,--gc-sections -Wl,-s \
  $OBJS -lm -ldl -lpthread -o "$BD/$SO"
MAXV="$(readelf -V "$BD/$SO" | grep -o 'GLIBC_[0-9.]*' | sed 's/GLIBC_//' | sort -uV | tail -1)"
if [ "$(printf '%s\n%s\n' "$MAXV" "$GLIBC_MAX" | sort -V | tail -1)" != "$GLIBC_MAX" ]; then echo "ERROR: $SO needs glibc $MAXV (> $GLIBC_MAX)"; exit 1; fi
echo "highest glibc symbol: $MAXV"
# the threads' code must be in the file (a compiler that drops code after undefined behaviour broke XYZ 0.0.1)
strings "$BD/$SO" > "$BD"/strings.txt
for s in "SAMPLELIB's page found" "touch:" "frame mode" "net: libcurl" "ready: %.1f s of sound" "library %s:" "sequencer %s" "scan: jukebox" "CUTTING %d/%d  %s"; do
  grep -qF "$s" "$BD"/strings.txt || { echo "ERROR: '$s' missing from $SO"; exit 1; }
done
PKG="$PKGROOT/$NAME"
rm -rf "$PKGROOT" && mkdir -p "$PKG/data"
cp -r "build/skin/$NAME/." "$PKG/"
cp "$BD/$SO" "$PKG/"
cp -r data/. "$PKG/data/"
[ "$ARCH" = aarch64 ] || rm -f "$PKG/data/layout-gen2.txt"
rm -f "$PKG/data/samplelib.log"   # a log from a test run never ships
echo "-> $PKG"
