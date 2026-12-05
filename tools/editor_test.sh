#!/bin/sh
# The editor, scripted through fakedock: notes written with REC on, a note off, the song kept in flash
# (SAVE short) and found there again by the next start, and undo (EDIT held + OCT-). Button ids: REC 13,
# ENV 4, SAVE 9, EDIT 6, OCT- 0; encoders: ALGORITHM 1, KNOB2 3. Keys are MIDI notes on F3..G5 (60 = C4).
B="$1"
T="$B/editor-test"
mkdir -p "$T"
rm -f "$T/banks.bin"
fail() { echo "editor: FAILED: $1"; cat "$T/$2"; exit 1; }

"$B/fakedock" --seconds 2 --no-play --banks "$T/banks.bin" --screen "$T/edit.txt" --shot 1300 --shot 1650 --shot 1900 \
    --events 100:btn:13,200:key:72,400:enc:1:1,500:key:55,700:enc:3:1,800:key:57,1000:btn:4,1400:hold:6:300,1500:btn:0,1800:btn:9 \
    2> "$T/edit.log" > /dev/null || fail "fakedock" edit.log
grep -q 'bank 1 saved' "$T/edit.log" || fail "SAVE did not write the bank" edit.log
grep -Eq '00 +C-5 1F' "$T/edit.txt" || fail "row 00 should hold C-5, instrument 1, its volume F kept, in channel A" edit.txt
grep -Eq '01 .*G-3 1\.' "$T/edit.txt" || fail "row 01 should hold G-3 in channel B" edit.txt
grep -Eq '02 .*A-3 2\.' "$T/edit.txt" || fail "row 02 should hold A-3, instrument 2, in channel B" edit.txt
sed -n '/^---- 13/,/^---- 19/p' "$T/edit.txt" | grep -Eq '03 .*=== \.\.' || fail "row 03 should hold a note off in channel B" edit.txt
sed -n '/^---- 16/,/^---- 19/p' "$T/edit.txt" | grep -Eq '03 +\.\.\. \.\. +\.\.\. \.\.' || fail "undo should take the note off away" edit.txt
sed -n '/^---- 16/,/^---- 19/p' "$T/edit.txt" | grep -q 'UNDO' || fail "undo should say so" edit.txt
sed -n '/^---- 19/,$p' "$T/edit.txt" | grep -q 'SONG SAVED' || fail "SAVE should say so" edit.txt

"$B/fakedock" --seconds 1 --no-play --banks "$T/banks.bin" --screen "$T/load.txt" --shot 200 \
    2> "$T/load.log" > /dev/null || fail "fakedock" load.log
grep -Eq '00 +C-5 1F' "$T/load.txt" || fail "the saved song did not come back from flash" load.txt
echo "editor: notes, note off and instrument written, undo; the song kept in flash and loaded again"
