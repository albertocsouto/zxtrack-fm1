#!/bin/sh
# The beeper player: its pitch (A-4 = 440 Hz), its tempo (the demo's 128 rows in 768 frames, as the AY
# player), the same audio in pieces of any size, and its tape.
B="$1"
fail() { echo "beeper: FAILED: $1"; exit 1; }
python3 -I tools/zxsong.py build songs/test-a440.zxs --player "$B/beeper.bin" --sym "$B/beeper.sym" -o "$B/a440-beep.bin" > /dev/null || fail "build"
"$B/zxtool" play "$B/a440-beep.bin" --frames 200 --wav "$B/a440-beep.wav" > /dev/null || fail "play"
python3 -I - "$B/a440-beep.wav" <<'PY' || fail "pitch"
# a narrow band-pass at 440 Hz (a resonator ~8 Hz wide), then the upward zero crossings of what it lets through
import sys, wave, array, math
w = wave.open(sys.argv[1]); sr = w.getframerate(); a = array.array('h', w.readframes(w.getnframes()))[0::2]
r = 1 - math.pi * 8 / sr; c = 2 * r * math.cos(2 * math.pi * 440 / sr); y1 = y2 = 0.0; out = []
for v in a:
    y = v + c * y1 - r * r * y2; y2, y1 = y1, y; out.append(y)
seg = out[sr:]
ups = [i for i in range(1, len(seg)) if seg[i - 1] < 0 <= seg[i]]
f = (len(ups) - 1) / ((ups[-1] - ups[0]) / sr)
cents = 1200 * math.log2(f / 440)
ok = abs(cents) < 8
print(f"beeper: A-4 measures {f:.2f} Hz ({cents:+.1f} cents) {'ok' if ok else 'OFF'}")
sys.exit(0 if ok else 1)
PY
rows=$(wc -l < "$B/demo-beep.rows" | tr -d ' ')
[ "$rows" -ge 127 ] && [ "$rows" -le 129 ] || fail "the demo should play 128 rows in 769 frames, not $rows"
echo "beeper: the demo's tempo is the AY player's ($rows rows in 769 frames)"
for c in 37 256; do
    "$B/zxtool" play "$B/demo-beep.bin" --frames 769 --chunk "$c" --wav "$B/chunk-beep.wav" > /dev/null
    cmp -s "$B/chunk-beep.wav" "$B/demo-beep.wav" || fail "pieces of $c samples differ"
done
echo "beeper: the same audio in pieces of 37 and 256 samples"
"$B/zxtool" tapecheck "$B/demo-beep.tap" "$B/demo-beep-tape.wav" | tail -1 | grep -q 'tapecheck ok' || fail "tape"
echo "beeper: its tape decodes"

# The hybrid player on a 128: the AY's A-4 and the speaker's A-4 in tune, the demo's tempo, pieces, tape.
for song in test-a440 test-hy-a440; do
    python3 -I tools/zxsong.py build "songs/$song.zxs" --player "$B/hybrid.bin" --sym "$B/hybrid.sym" -o "$B/$song-hy.bin" > /dev/null || fail "build $song"
    "$B/zxtool" play "$B/$song-hy.bin" --frames 200 --wav "$B/$song-hy.wav" > /dev/null || fail "play $song"
    python3 -I - "$B/$song-hy.wav" "$song" <<'PY' || fail "hybrid pitch"
import sys, wave, array, math
w = wave.open(sys.argv[1]); sr = w.getframerate(); a = array.array('h', w.readframes(w.getnframes()))[0::2]
r = 1 - math.pi * 8 / sr; c = 2 * r * math.cos(2 * math.pi * 440 / sr); y1 = y2 = 0.0; out = []
for v in a:
    y = v + c * y1 - r * r * y2; y2, y1 = y1, y; out.append(y)
seg = out[sr:]
ups = [i for i in range(1, len(seg)) if seg[i - 1] < 0 <= seg[i]]
f = (len(ups) - 1) / ((ups[-1] - ups[0]) / sr)
cents = 1200 * math.log2(f / 440)
chip = "speaker" if "hy-" in sys.argv[2] else "AY"
ok = abs(cents) < 8
print(f"hybrid: A-4 on the {chip} measures {f:.2f} Hz ({cents:+.1f} cents) {'ok' if ok else 'OFF'}")
sys.exit(0 if ok else 1)
PY
done
rows=$(wc -l < "$B/hybrid-hy.rows" | tr -d ' ')
[ "$rows" -ge 127 ] && [ "$rows" -le 129 ] || fail "the hybrid demo should play 128 rows in 769 frames, not $rows"
echo "hybrid: the demo's tempo is the AY player's ($rows rows in 769 frames)"
"$B/zxtool" play "$B/hybrid-hy.bin" --frames 769 --chunk 37 --wav "$B/chunk-hy.wav" > /dev/null
cmp -s "$B/chunk-hy.wav" "$B/hybrid-hy.wav" || fail "hybrid: pieces of 37 samples differ"
"$B/zxtool" tapecheck "$B/hybrid-hy.tap" "$B/hybrid-hy-tape.wav" | tail -1 | grep -q 'tapecheck ok' || fail "hybrid tape"
echo "hybrid: the same audio in pieces; its tape decodes"
