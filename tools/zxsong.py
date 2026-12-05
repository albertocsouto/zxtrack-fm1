#!/usr/bin/env python3
"""Song compiler for the prototype player (format "ZXS0"), and a reference model of the player.

  zxsong.py build song.zxs --player build/player.bin --sym build/player.sym -o build/song.bin
            [--expect build/song.expect --frames N]

build writes the code block (player + song, loaded at 0x8000) and, with --expect, the AY register writes
the player must make frame by frame: what the Z80 player run in the emulator is checked against.

Text format (see songs/demo.zxs):
  speed 6                          frames per row
  rows 16                          rows per pattern
  instrument 1 lead tone           flags: tone, noise <period 0..31>, beeper (a 128 plays it on the speaker)
    vol 15 14 12 | 10 9            per-frame volumes 0..15; '|' marks where the table loops
  pattern 0
    00  C-4 1 F   A-2 2 .   ... . .      row, then per channel A, B, C: note ins vol
                                         note: C-4, C#4, '...' none, '===' off; ins/vol: hex digit or '.'
  order 0 1 0 2
  loop 0                           order position to loop to
"""
import argparse
import re
import sys

NOTE_NAMES = {"C-": 0, "C#": 1, "D-": 2, "D#": 3, "E-": 4, "F-": 5, "F#": 6, "G-": 7, "G#": 8,
              "A-": 9, "A#": 10, "B-": 11}
AY_CLOCK = 1773400


class SongError(Exception):
    pass


def parse_note(tok):
    if tok == "...":
        return 0
    if tok == "===":
        return 0xFF
    m = re.fullmatch(r"([A-G][-#])([1-8])", tok.upper())
    if not m or m.group(1) not in NOTE_NAMES:
        raise SongError(f"bad note: {tok}")
    return (int(m.group(2)) - 1) * 12 + NOTE_NAMES[m.group(1)] + 1   # C1 = 1


def parse_nibble(tok):
    if tok == ".":
        return 0
    if re.fullmatch(r"[0-9A-Fa-f]", tok):
        return int(tok, 16)
    raise SongError(f"bad instrument/volume: {tok}")


def parse(text):
    song = {"speed": 6, "rows": 16, "instruments": {}, "patterns": {}, "order": [], "loop": 0, "title": ""}
    cur_ins = cur_pat = None
    for lineno, raw in enumerate(text.splitlines(), 1):
        line = re.sub(r"(^|\s)#.*$", "", raw).strip()   # comments; C#4 is a note
        if not line:
            continue
        tok = line.split()
        key = tok[0].lower()
        try:
            if key == "title":
                song["title"] = line.split(None, 1)[1].strip().strip('"')
            elif key in ("speed", "rows", "loop"):
                song[key] = int(tok[1])
            elif key == "instrument":
                n = int(tok[1])
                if not 1 <= n <= 15:
                    raise SongError("instruments are 1..15")
                ins = {"name": tok[2] if len(tok) > 2 else f"ins{n}", "tone": False, "noise": None,
                       "vols": [], "loop": 0xFF, "beeper": False}
                rest = [t.lower() for t in tok[3:]]
                i = 0
                while i < len(rest):
                    if rest[i] == "tone":
                        ins["tone"] = True
                    elif rest[i] == "beeper":
                        ins["beeper"] = True
                    elif rest[i] == "noise":
                        ins["noise"] = int(rest[i + 1])
                        i += 1
                    else:
                        raise SongError(f"unknown instrument flag: {rest[i]}")
                    i += 1
                song["instruments"][n] = ins
                cur_ins, cur_pat = ins, None
            elif key == "vol":
                if cur_ins is None:
                    raise SongError("vol outside an instrument")
                for t in tok[1:]:
                    if t == "|":
                        cur_ins["loop"] = len(cur_ins["vols"])
                    else:
                        v = int(t)
                        if not 0 <= v <= 15:
                            raise SongError("volumes are 0..15")
                        cur_ins["vols"].append(v)
            elif key == "pattern":
                n = int(tok[1])
                cur_pat = song["patterns"].setdefault(n, {})
                cur_ins = None
            elif key == "order":
                song["order"] += [int(t) for t in tok[1:]]
            elif re.fullmatch(r"\d+", key):
                if cur_pat is None:
                    raise SongError("row outside a pattern")
                if len(tok) != 10:
                    raise SongError("a row is: number, then note ins vol for each of 3 channels")
                row = int(key)
                cells = []
                for c in range(3):
                    note, ins, vol = tok[1 + 3 * c:4 + 3 * c]
                    cells.append((parse_note(note), parse_nibble(ins), parse_nibble(vol)))
                cur_pat[row] = cells
            else:
                raise SongError(f"unknown line: {tok[0]}")
        except (SongError, ValueError, IndexError) as e:
            raise SongError(f"line {lineno}: {e}\n    {raw}")
    check(song)
    return song


def check(s):
    if not 1 <= s["speed"] <= 255 or not 1 <= s["rows"] <= 255:
        raise SongError("speed and rows are 1..255")
    if 1 not in s["instruments"]:
        raise SongError("instrument 1 must exist (channels start on it)")
    for n, ins in s["instruments"].items():
        if not ins["vols"]:
            raise SongError(f"instrument {n} has no volumes")
        if ins["loop"] != 0xFF and ins["loop"] >= len(ins["vols"]):
            raise SongError(f"instrument {n}: the loop mark is after the last volume")
        if ins["noise"] is not None and not 0 <= ins["noise"] <= 31:
            raise SongError(f"instrument {n}: noise period is 0..31")
    if not s["order"]:
        raise SongError("empty order")
    npat = max(s["patterns"]) + 1 if s["patterns"] else 0
    for p in s["order"]:
        if p not in s["patterns"]:
            raise SongError(f"order uses pattern {p}, which does not exist")
    if sorted(s["patterns"]) != list(range(npat)):
        raise SongError("patterns must be numbered 0, 1, 2... without gaps")
    if not 0 <= s["loop"] < len(s["order"]):
        raise SongError("loop is outside the order")
    for pn, rows in s["patterns"].items():
        for r, cells in rows.items():
            if r >= s["rows"]:
                raise SongError(f"pattern {pn}: row {r} past the pattern length")
            for note, ins, _ in cells:
                if ins and ins not in s["instruments"]:
                    raise SongError(f"pattern {pn} row {r}: instrument {ins} does not exist")


# ------------------------------------------------------------------ binary
def compile_song(s, base):
    nins = max(s["instruments"]) + 1
    npat = len(s["patterns"])
    hdr_len = 10
    order_at = base + hdr_len
    pattab_at = order_at + len(s["order"])
    instab_at = pattab_at + 2 * npat
    data_at = instab_at + 2 * nins

    ins_blobs, ins_addr = b"", {}
    for n in sorted(s["instruments"]):
        ins = s["instruments"][n]
        flags = (1 if ins["tone"] else 0) | (2 if ins["noise"] is not None else 0) | (4 if ins["beeper"] else 0)
        blob = bytes([flags, ins["noise"] or 0, len(ins["vols"]), ins["loop"]] + ins["vols"])
        ins_addr[n] = data_at + len(ins_blobs)
        ins_blobs += blob

    pat_blobs, pat_addr = b"", {}
    pat_at = data_at + len(ins_blobs)
    for pn in range(npat):
        rows = s["patterns"][pn]
        blob = bytearray()
        for r in range(s["rows"]):
            for note, ins, vol in rows.get(r, [(0, 0, 0)] * 3):
                blob += bytes([note, ins << 4 | vol])
        pat_addr[pn] = pat_at + len(pat_blobs)
        pat_blobs += bytes(blob)

    def w(v):
        return bytes([v & 0xFF, v >> 8])

    out = bytes([s["speed"], s["rows"], len(s["order"]), s["loop"]]) + w(order_at) + w(pattab_at) + w(instab_at)
    out += bytes(s["order"])
    for pn in range(npat):
        out += w(pat_addr[pn])
    for n in range(nins):
        out += w(ins_addr.get(n, ins_addr[1]))
    out += ins_blobs + pat_blobs
    return out


# ------------------------------------------------------------------ reference model
def note_periods():
    return [round(AY_CLOCK / (16 * 440.0 * 2 ** ((n + 23 - 69) / 12))) for n in range(1, 97)]


class Model:
    """The player, step for step in Python: the AY writes the Z80 code must produce."""

    def __init__(self, s):
        self.s = s
        self.periods = note_periods()
        self.voltab = [round(v * cv / 15) for v in range(16) for cv in range(16)]
        self.writes = []

    def out(self, frame):
        for r in range(11):
            self.writes.append((frame, r, self.regs[r]))

    def init(self, frame):
        self.order_idx = 0
        self.row_count = 0
        self.regs = [0] * 14
        self.ch = [{"active": 0, "ins": 1, "pos": 0, "vol": 15, "per": 0, "tbit": 1 << c, "nbit": 8 << c}
                   for c in range(3)]
        self.tick = 1
        self.load_pattern()
        self.regs[7] = 0x3F
        self.out(frame)

    def load_pattern(self):
        self.pat = self.s["order"][self.order_idx]

    def read_row(self):
        cells = self.s["patterns"][self.pat].get(self.row_count, [(0, 0, 0)] * 3)
        for c, (note, ins, vol) in enumerate(cells):
            ch = self.ch[c]
            if note == 0xFF:
                ch["active"] = 0
            elif note:
                ch["per"] = self.periods[note - 1]
                ch["active"] = 1
                ch["pos"] = 0
            if ins:
                ch["ins"] = ins
                ch["pos"] = 0
            if vol:
                ch["vol"] = vol
        self.row_count += 1
        if self.row_count >= self.s["rows"]:
            self.order_idx += 1
            if self.order_idx >= len(self.s["order"]):
                self.order_idx = self.s["loop"]
            self.load_pattern()
            self.row_count = 0

    def chan_frame(self, ch):
        if not ch["active"]:
            return 0
        ins = self.s["instruments"][ch["ins"]]
        if ins["tone"]:
            self.mixen |= ch["tbit"]
        if ins["noise"] is not None:
            self.mixen |= ch["nbit"]
            self.regs[6] = ins["noise"]
        v = ins["vols"][ch["pos"]]
        nxt = (ch["pos"] + 1) & 0xFF
        if nxt >= len(ins["vols"]):
            nxt = ins["loop"] if ins["loop"] != 0xFF else len(ins["vols"]) - 1
        ch["pos"] = nxt
        return self.voltab[v * 16 | ch["vol"]]

    def play(self, frame):
        self.tick = (self.tick - 1) & 0xFF
        if self.tick == 0:
            self.read_row()
            self.tick = self.s["speed"]
        self.mixen = 0
        for c in range(3):
            self.regs[8 + c] = self.chan_frame(self.ch[c])
        for c in range(3):
            self.regs[2 * c] = self.ch[c]["per"] & 0xFF
            self.regs[2 * c + 1] = self.ch[c]["per"] >> 8
        self.regs[7] = ~self.mixen & 0x3F
        self.out(frame)


def song_frames(s):
    return len(s["order"]) * s["rows"] * s["speed"]


def read_sym(path):
    syms = {}
    with open(path) as f:
        for line in f:
            name, v = line.split()
            syms[name] = int(v, 16)
    return syms


def main():
    ap = argparse.ArgumentParser(description="ZXS0 song compiler")
    sub = ap.add_subparsers(dest="cmd", required=True)
    b = sub.add_parser("build")
    b.add_argument("song")
    b.add_argument("--player", required=True)
    b.add_argument("--sym", required=True)
    b.add_argument("-o", "--output", required=True)
    b.add_argument("--expect")
    b.add_argument("--frames", type=int, help="frames to model (default: the song once, plus 1)")
    i = sub.add_parser("info")
    i.add_argument("song")
    a = ap.parse_args()

    try:
        with open(a.song) as f:
            s = parse(f.read())
    except SongError as e:
        sys.exit(f"{a.song}: {e}")

    if a.cmd == "info":
        print(f"{s['title'] or a.song}: {len(s['order'])} positions, {len(s['patterns'])} patterns, "
              f"{len(s['instruments'])} instruments, {song_frames(s)} frames ({song_frames(s) / 50.02:.1f} s)")
        return

    syms = read_sym(a.sym)
    with open(a.player, "rb") as f:
        player = f.read()
    base = syms["song"]
    if 0x8000 + len(player) != base:
        sys.exit("the player binary does not end at its song label")
    data = compile_song(s, base)
    code = player + data
    if 0x8000 + len(code) > 0x10000:
        sys.exit("player + song do not fit below 0xFFFF")
    with open(a.output, "wb") as f:
        f.write(code)

    if a.expect:
        frames = a.frames or song_frames(s) + 1
        m = Model(s)
        m.init(0)
        for fr in range(1, frames):
            m.play(fr)
        with open(a.expect, "w") as f:
            for fr, r, v in m.writes:
                f.write(f"{fr} {r} {v}\n")
    print(f"{a.output}: player {len(player)} + song {len(data)} = {len(code)} bytes; "
          f"{song_frames(s)} frames ({song_frames(s) / 50.02:.1f} s)")


if __name__ == "__main__":
    main()
