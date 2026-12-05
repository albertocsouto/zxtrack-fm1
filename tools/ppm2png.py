#!/usr/bin/env python3
"""PPM (P6, as fm1-live writes its panel) to PNG, with the standard library only.

  ppm2png.py IN.ppm OUT.png [--crop X,Y,W,H] [--scale N]
"""
import argparse
import struct
import zlib


def read_ppm(path):
    data = open(path, "rb").read()
    fields, pos = [], 0
    while len(fields) < 4:                       # magic, width, height, maxval (comments skipped)
        while data[pos:pos + 1].isspace():
            pos += 1
        if data[pos:pos + 1] == b"#":
            pos = data.index(b"\n", pos) + 1
            continue
        end = pos
        while not data[end:end + 1].isspace():
            end += 1
        fields.append(data[pos:end])
        pos = end
    if fields[0] != b"P6" or int(fields[3]) != 255:
        raise SystemExit(f"{path}: not an 8-bit P6 PPM")
    w, h = int(fields[1]), int(fields[2])
    return w, h, data[pos + 1:pos + 1 + w * h * 3]


def write_png(path, w, h, rgb):
    def chunk(kind, body):
        return struct.pack(">I", len(body)) + kind + body + struct.pack(">I", zlib.crc32(kind + body) & 0xFFFFFFFF)
    raw = b"".join(b"\x00" + rgb[y * w * 3:(y + 1) * w * 3] for y in range(h))
    png = b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0))
    png += chunk(b"IDAT", zlib.compress(raw, 9)) + chunk(b"IEND", b"")
    open(path, "wb").write(png)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("ppm")
    ap.add_argument("png")
    ap.add_argument("--crop", help="X,Y,W,H")
    ap.add_argument("--scale", type=int, default=1)
    a = ap.parse_args()
    w, h, px = read_ppm(a.ppm)
    if a.crop:
        x0, y0, cw, ch = (int(v) for v in a.crop.split(","))
        px = b"".join(px[((y0 + y) * w + x0) * 3:((y0 + y) * w + x0 + cw) * 3] for y in range(ch))
        w, h = cw, ch
    if a.scale > 1:
        s = a.scale
        rows = []
        for y in range(h):
            row = b"".join(px[(y * w + x) * 3:(y * w + x) * 3 + 3] * s for x in range(w))
            rows += [row] * s
        px, w, h = b"".join(rows), w * s, h * s
    write_png(a.png, w, h, px)
    print(f"{a.png}: {w} x {h}")


if __name__ == "__main__":
    main()
