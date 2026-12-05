#!/bin/sh
# zxm_render in pieces of any size must give the same audio as frame by frame (build/demo.wav).
# usage: tools/chunk_test.sh BUILD_DIR FRAMES
B="$1"
N="$2"
for c in 1 37 256 1000; do
    "$B/zxtool" play "$B/demo.bin" --frames "$N" --chunk "$c" --wav "$B/chunk.wav" > /dev/null || exit 1
    if cmp -s "$B/chunk.wav" "$B/demo.wav"; then
        echo "zxm: rendering in pieces of $c samples gives the same audio"
    else
        echo "zxm: pieces of $c samples DIFFER"
        exit 1
    fi
done
