#!/bin/sh
# Screenshots of ZX TRACK running on fm1-dock 1.0.1 in fm1-emu's fm1-live (make fm1 first).
# usage: tools/emu_shots.sh OUT_DIR [NAME...]   -> OUT_DIR/<name>.png (the panel) and <name>-lcd.png (the
#        screen x2); with names, only those shots
# The module is deployed through the emulated DIN jack and runs from about 13.3 s.
set -e
OUT="$1"
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
FM1_LIVE="${FM1_LIVE:-$ROOT/deps/fm1-emu-bin/fm1-emu-0.5.1-macos-arm64/fm1-live}"
export FM1_LIVE
mkdir -p "$OUT"
ONLY="$*"
ONLY="${ONLY#* }"; [ "$#" -le 1 ] && ONLY=""
shot() {   # name ms keys
    if [ -n "$ONLY" ]; then case " $ONLY " in *" $1 "*) ;; *) return 0 ;; esac; fi
    python3 "$ROOT/deps/fm1-dock/tools/dock.py" emu --fwsc "$ROOT/deps/fm1-dock-release/fm1-dock-1.0.1.fwsc" \
        --deploy "$ROOT/build/zxtrack.dock" --ms "$2" --keys "$3" --out "$OUT/run-$1" > "$OUT/run-$1.txt" 2>&1
    python3 -I "$ROOT/tools/ppm2png.py" "$OUT/run-$1/panel.ppm" "$OUT/$1.png" > /dev/null
    python3 -I "$ROOT/tools/ppm2png.py" "$OUT/run-$1/panel.ppm" "$OUT/$1-lcd.png" --crop 370,42,480,480 > /dev/null
    grep -h 'active module' "$OUT/run-$1/log.txt" | tail -1 | sed "s/^/$1: /"
}
# fm1-live ids: buttons REC 13, PLAY 12, SAVE 9; note keys 14 + k (k = 0 F3 .. 26 G5); encoders eN (1 ALGORITHM).
# T0: the module is running (the deploy of the ~43 KiB module through the emulated DIN jack ends at about 20.9 s).
T0=${T0:-23000}
t() { echo $((T0 + $1)); }
tap() { echo "$(t $1):$2,$(t $(($1 + 100))):$2^"; }   # a short press of button $2 at T0 + $1
shot 1-pattern-edit "$(t 1700)" "$(tap 0 13),$(t 200):33,$(t 300):33^,$(t 500):e1:1,$(t 700):14,$(t 800):14^,$(t 950):18,$(t 1050):18^,$(t 1200):e1:1,$(t 1300):21,$(t 1400):21^"
shot 2-song "$(t 600)" "$(tap 0 11)"
shot 3-instrument "$(t 900)" "$(tap 0 6),$(t 300):e6:2,$(t 500):e0:2"
shot 4-options "$(t 600)" "$(tap 0 7)"
shot 5-help "$(t 1000)" "$(t 0):7"
shot 6-playing "$(t 2600)" "$(tap 0 12)"
shot 7-tape "$(t 20900)" "$(t 0):9,$(t 900):9^"
# the 48K's speaker: OPTIONS, K3 OUT to BEEPER, back to the pattern, PLAY
shot 8-beeper-options "$(t 700)" "$(tap 0 7),$(t 300):e4:3"
shot 9-beeper-playing "$(t 4000)" "$(tap 0 7),$(t 300):e4:3,$(tap 500 8),$(tap 800 12)"
shot 10-beeper-tape "$(t 6000)" "$(tap 0 7),$(t 300):e4:3,$(tap 500 8),$(t 800):9,$(t 1700):9^"
# the 128 with both chips: INSTRUMENT, instruments 3, 4, 5 (hat, snare, kick) to the speaker with ARP
HYB="$(tap 0 6),$(t 300):e6:2,$(tap 500 10),$(t 700):e6:1,$(tap 900 10),$(t 1100):e6:1,$(tap 1300 10)"
shot 11-hybrid-instrument "$(t 1700)" "$HYB"
shot 12-hybrid-playing "$(t 5000)" "$HYB,$(tap 1600 8),$(tap 1900 12)"
