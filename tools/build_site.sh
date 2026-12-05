#!/bin/sh
# ZX TRACK's web page with the FM-1 emulated in the browser, as the community firmwares have it: fm1-emu's page (MIT)
# running fm1-dock 1.0.1 with ZX TRACK deployed and picked, the way fm1-dock's catalog does "Try it" (its
# tools/tryit.py lays out the flash and writes the SELECT script). A static site: any web server, GitHub Pages too.
# usage: tools/build_site.sh OUT_DIR      (make site; make serve -> http://localhost:8642)
# Needs build/zxtrack.dock (make fm1), the songs' WAVs and .taps (make), and deps/fm1-emu-web/fm1_web.wasm: fm1-emu's
# published build of the commit in deps/fm1-emu (3e94cf0), from https://joakimeriksson.github.io/fm1-emu/fm1_web.wasm
set -e
OUT="$1"
[ -n "$OUT" ] || { echo "usage: $0 OUT_DIR" >&2; exit 2; }
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
B="$ROOT/build"
EMU="$ROOT/deps/fm1-emu/web"
PKG="$ROOT/deps/fm1-dock-release/fm1-dock-1.0.1.fwsc"
for f in "$B/zxtrack.dock" "$ROOT/deps/fm1-emu-web/fm1_web.wasm" "$PKG" \
         "$B/demo.wav" "$B/demo-beep.wav" "$B/hybrid-hy.wav" "$B/demo.tap" "$B/demo-beep.tap" "$B/hybrid-hy.tap"; do
    [ -f "$f" ] || { echo "missing $f (make, make fm1)" >&2; exit 1; }
done
rm -rf "$OUT"
mkdir -p "$OUT/emu/fonts" "$OUT/tryit" "$OUT/files" "$OUT/audio"

# the page
cp "$ROOT/web/index.html" "$ROOT/web/manual.html" "$ROOT/web/site.css" "$ROOT/web/site.js" "$OUT/"
cp -R "$ROOT/web/img" "$OUT/img"

# fm1-emu's page, unchanged but for its list of firmwares (only fm1-dock 1.0.1, served from tryit/)
cp "$EMU/index.html" "$EMU/style.css" "$EMU/main.js" "$EMU/panel3d.js" "$EMU/fm1.glb" "$EMU/persistence.js" \
   "$EMU/tryout.js" "$EMU/worklet.js" "$EMU/jit.js" "$EMU/fwsc.js" "$OUT/emu/"
cp "$EMU/fonts/"* "$OUT/emu/fonts/"
cp "$ROOT/deps/fm1-emu-web/fm1_web.wasm" "$OUT/emu/"
cp "$ROOT/deps/fm1-emu/LICENSE" "$OUT/emu/LICENSE.txt"
cp "$ROOT/web/emu-firmwares.json" "$OUT/emu/firmwares.json"
# (what the page looks for and does without: the catalog's pictures, the SMK-37's list)
mkdir -p "$OUT/emu/shots" "$OUT/emu/smk37"
echo '{}' > "$OUT/emu/shots/shots.json"
echo '{"firmwares": []}' > "$OUT/emu/smk37/firmwares.json"

# the try-out: fm1-dock 1.0.1, and the flash sectors its deploy of zxtrack.dock leaves, plus SELECT ZXTRACK
TMP="$OUT/tryit/.src"
mkdir -p "$TMP"
cp "$B/zxtrack.dock" "$TMP/"
printf '{"zxtrack": {"title": "ZX TRACK", "module": "ZXTRACK", "file": "zxtrack.dock"}}\n' > "$TMP/modules.json"
python3 -I "$ROOT/deps/fm1-dock/tools/tryit.py" "$OUT/tryit" --modules "$TMP" --fwsc "$PKG"
rm -rf "$TMP"
cp "$PKG" "$OUT/tryit/"

# downloads: the module and the tapes
cp "$B/zxtrack.dock" "$OUT/files/"
cp "$B/demo.tap" "$B/demo-beep.tap" "$OUT/files/"
cp "$B/hybrid-hy.tap" "$OUT/files/hybrid.tap"

# the three players' recordings, as AAC (macOS's afconvert, else ffmpeg)
enc() {
    if command -v afconvert >/dev/null; then afconvert -f m4af -d aac -b 160000 "$1" "$2"
    elif command -v ffmpeg >/dev/null; then ffmpeg -loglevel error -y -i "$1" -c:a aac -b:a 160k "$2"
    else echo "no afconvert or ffmpeg: no audio/ files" >&2; return 1; fi
}
enc "$B/demo.wav" "$OUT/audio/demo.m4a"
enc "$B/demo-beep.wav" "$OUT/audio/demo-beep.m4a"
enc "$B/hybrid-hy.wav" "$OUT/audio/hybrid.m4a"

du -sh "$OUT" | sed 's/\t.*//; s/^/site: /'
echo "serve it: (cd $OUT && python3 -m http.server 8642) -> http://localhost:8642"
