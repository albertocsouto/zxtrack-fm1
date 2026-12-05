#!/usr/bin/env python3
"""A minimal two-pass Z80 assembler: the subset the player needs, in syntax sjasmplus also accepts.

Directives: org, equ, db/defb, dw/defw, ds/defs, include. Labels end with ':' (or precede equ).
Numbers: 123, 0x7B, $7B, #7B, 7Bh, %01111011, 0b01111011, 'c'. '$' alone is the current address.
IX/IY as whole registers and their halves (ixh, ixl...), no (ix+d). The AY player leaves IY alone for the
ROM's interrupt handler; the beeper player runs with interrupts off.

Usage: z80asm.py source.asm -o out.bin [--sym out.sym]
"""
import argparse
import ast
import os
import re
import sys

R8 = {"b": 0, "c": 1, "d": 2, "e": 3, "h": 4, "l": 5, "(hl)": 6, "a": 7}
RP = {"bc": 0, "de": 1, "hl": 2, "sp": 3}
RP2 = {"bc": 0, "de": 1, "hl": 2, "af": 3}
CC = {"nz": 0, "z": 1, "nc": 2, "c": 3, "po": 4, "pe": 5, "p": 6, "m": 7}
ALU = {"add": 0, "adc": 1, "sub": 2, "sbc": 3, "and": 4, "xor": 5, "or": 6, "cp": 7}
ROT = {"rlc": 0, "rrc": 1, "rl": 2, "rr": 3, "sla": 4, "sra": 5, "sll": 6, "srl": 7}
SIMPLE = {
    "nop": [0x00], "halt": [0x76], "di": [0xF3], "ei": [0xFB], "ret": [0xC9], "exx": [0xD9],
    "scf": [0x37], "ccf": [0x3F], "cpl": [0x2F], "neg": [0xED, 0x44], "rlca": [0x07], "rrca": [0x0F],
    "rla": [0x17], "rra": [0x1F], "daa": [0x27], "ldir": [0xED, 0xB0], "ldi": [0xED, 0xA0],
    "lddr": [0xED, 0xB8], "ldd": [0xED, 0xA8], "reti": [0xED, 0x4D], "retn": [0xED, 0x45],
}


class AsmError(Exception):
    pass


def split_operands(s):
    out, depth, cur, quote = [], 0, "", None
    for ch in s:
        if quote:
            cur += ch
            if ch == quote:
                quote = None
            continue
        if ch in "'\"":
            quote = ch
        elif ch == "(":
            depth += 1
        elif ch == ")":
            depth -= 1
        elif ch == "," and depth == 0:
            out.append(cur.strip())
            cur = ""
            continue
        cur += ch
    if cur.strip():
        out.append(cur.strip())
    return out


def strip_comment(line):
    quote = None
    for i, ch in enumerate(line):
        if quote:
            if ch == quote:
                quote = None
        elif ch in "'\"":
            quote = ch
        elif ch == ";":
            return line[:i]
    return line


class Assembler:
    def __init__(self):
        self.symbols = {}
        self.pc = 0
        self.final = False
        self.out = {}

    # ------------------------------------------------------------ expressions
    def value(self, expr):
        e = expr.strip()
        e = re.sub(r"'(.)'", lambda m: str(ord(m.group(1))), e)
        e = re.sub(r"\$([0-9A-Fa-f]+)", r"0x\1", e)
        e = re.sub(r"#([0-9A-Fa-f]+)", r"0x\1", e)
        e = re.sub(r"%([01]+)", r"0b\1", e)
        e = re.sub(r"\b([0-9][0-9A-Fa-f]*)[hH]\b", r"0x\1", e)
        e = re.sub(r"\$", "__pc__", e)
        try:
            tree = ast.parse(e, mode="eval")
        except SyntaxError:
            raise AsmError(f"bad expression: {expr}")
        return self._eval(tree.body, expr)

    def _eval(self, n, src):
        if isinstance(n, ast.Constant) and isinstance(n.value, int):
            return n.value
        if isinstance(n, ast.Name):
            if n.id == "__pc__":
                return self.pc
            key = n.id.lower()
            if key in self.symbols:
                return self.symbols[key]
            if self.final:
                raise AsmError(f"unknown symbol: {n.id}")
            return 0
        if isinstance(n, ast.UnaryOp):
            v = self._eval(n.operand, src)
            if isinstance(n.op, ast.USub):
                return -v
            if isinstance(n.op, ast.UAdd):
                return v
            if isinstance(n.op, ast.Invert):
                return ~v
        if isinstance(n, ast.BinOp):
            a, b = self._eval(n.left, src), self._eval(n.right, src)
            ops = {ast.Add: lambda: a + b, ast.Sub: lambda: a - b, ast.Mult: lambda: a * b,
                   ast.FloorDiv: lambda: a // b if b else 0, ast.Div: lambda: a // b if b else 0,
                   ast.Mod: lambda: a % b if b else 0, ast.LShift: lambda: a << b,
                   ast.RShift: lambda: a >> b, ast.BitAnd: lambda: a & b, ast.BitOr: lambda: a | b,
                   ast.BitXor: lambda: a ^ b}
            for t, f in ops.items():
                if isinstance(n.op, t):
                    return f()
        raise AsmError(f"unsupported expression: {src}")

    def byte(self, expr):
        v = self.value(expr)
        if self.final and not -128 <= v <= 255:
            raise AsmError(f"byte out of range: {expr} = {v}")
        return v & 0xFF

    def word(self, expr):
        v = self.value(expr)
        if self.final and not -32768 <= v <= 65535:
            raise AsmError(f"word out of range: {expr} = {v}")
        return [v & 0xFF, (v >> 8) & 0xFF]

    def rel(self, expr, size):
        target = self.value(expr)
        d = target - (self.pc + size)
        if self.final and not -128 <= d <= 127:
            raise AsmError(f"relative jump out of range: {expr} ({d})")
        return d & 0xFF

    # ------------------------------------------------------------ operands
    @staticmethod
    def norm(s):
        return re.sub(r"\s+", "", s.lower())

    def is_ind(self, s):
        t = self.norm(s)
        return t.startswith("(") and t.endswith(")") and t not in ("(hl)", "(bc)", "(de)", "(sp)", "(c)")

    def inner(self, s):
        t = s.strip()
        return t[1:-1]

    # ------------------------------------------------------------ instructions
    def encode(self, mn, ops):
        n = [self.norm(o) for o in ops]
        idx = [o for o in n if o in ("ix", "iy", "ixh", "ixl", "iyh", "iyl")]
        if idx:                                  # DD / FD + the HL form, H/L for the halves
            if any(o in ("(hl)", "h", "l", "hl") for o in n) or any("(ix" in o or "(iy" in o for o in n):
                raise AsmError(f"unsupported index form: {mn} {', '.join(ops)}")
            prefix = 0xDD if idx[0].startswith("ix") else 0xFD
            sub_ = {"ix": "hl", "iy": "hl", "ixh": "h", "ixl": "l", "iyh": "h", "iyl": "l"}
            mapped = [sub_.get(self.norm(o), o) for o in ops]
            return [prefix] + self.encode(mn, mapped)
        if mn in SIMPLE and not ops:
            return list(SIMPLE[mn])

        if mn == "ld":
            d, s = n
            if d in R8 and s in R8:
                if d == "(hl)" and s == "(hl)":
                    raise AsmError("ld (hl),(hl)")
                return [0x40 | R8[d] << 3 | R8[s]]
            if d == "a" and s in ("(bc)", "(de)"):
                return [0x0A if s == "(bc)" else 0x1A]
            if s == "a" and d in ("(bc)", "(de)"):
                return [0x02 if d == "(bc)" else 0x12]
            if d == "a" and self.is_ind(ops[1]):
                return [0x3A] + self.word(self.inner(ops[1]))
            if s == "a" and self.is_ind(ops[0]):
                return [0x32] + self.word(self.inner(ops[0]))
            if d == "hl" and self.is_ind(ops[1]):
                return [0x2A] + self.word(self.inner(ops[1]))
            if s == "hl" and self.is_ind(ops[0]):
                return [0x22] + self.word(self.inner(ops[0]))
            if d in RP and self.is_ind(ops[1]):
                return [0xED, 0x4B | RP[d] << 4] + self.word(self.inner(ops[1]))
            if s in RP and self.is_ind(ops[0]):
                return [0xED, 0x43 | RP[s] << 4] + self.word(self.inner(ops[0]))
            if d == "sp" and s == "hl":
                return [0xF9]
            if d in RP:
                return [0x01 | RP[d] << 4] + self.word(ops[1])
            if d in R8:
                return [0x06 | R8[d] << 3, self.byte(ops[1])]

        if mn in ALU:
            if len(ops) == 2:
                if n[0] == "a":
                    src = n[1]
                    raw = ops[1]
                elif n[0] == "hl" and mn in ("add", "adc", "sbc"):
                    rp = RP[n[1]]
                    if mn == "add":
                        return [0x09 | rp << 4]
                    return [0xED, (0x4A if mn == "adc" else 0x42) | rp << 4]
                else:
                    raise AsmError(f"bad operands for {mn}")
            else:
                src, raw = n[0], ops[0]
            if src in R8:
                return [0x80 | ALU[mn] << 3 | R8[src]]
            return [0xC6 | ALU[mn] << 3, self.byte(raw)]

        if mn in ("inc", "dec"):
            t = n[0]
            if t in R8:
                return [(0x04 if mn == "inc" else 0x05) | R8[t] << 3]
            if t in RP:
                return [(0x03 if mn == "inc" else 0x0B) | RP[t] << 4]

        if mn == "jp":
            if len(ops) == 1:
                if n[0] == "(hl)":
                    return [0xE9]
                return [0xC3] + self.word(ops[0])
            return [0xC2 | CC[n[0]] << 3] + self.word(ops[1])
        if mn == "call":
            if len(ops) == 1:
                return [0xCD] + self.word(ops[0])
            return [0xC4 | CC[n[0]] << 3] + self.word(ops[1])
        if mn == "ret" and len(ops) == 1:
            return [0xC0 | CC[n[0]] << 3]
        if mn == "jr":
            if len(ops) == 1:
                return [0x18, self.rel(ops[0], 2)]
            codes = {"nz": 0x20, "z": 0x28, "nc": 0x30, "c": 0x38}
            return [codes[n[0]], self.rel(ops[1], 2)]
        if mn == "djnz":
            return [0x10, self.rel(ops[0], 2)]
        if mn == "rst":
            v = self.value(ops[0])
            return [0xC7 | (v & 0x38)]
        if mn in ("push", "pop"):
            return [(0xC5 if mn == "push" else 0xC1) | RP2[n[0]] << 4]
        if mn == "ex":
            pair = tuple(n)
            if pair == ("de", "hl"):
                return [0xEB]
            if pair == ("(sp)", "hl"):
                return [0xE3]
            if pair in (("af", "af_"), ("af", "af")):
                return [0x08]
        if mn == "out":
            if n[0] == "(c)":
                return [0xED, 0x41 | R8[n[1]] << 3]
            if n[1] == "a":
                return [0xD3, self.byte(self.inner(ops[0]))]
        if mn == "in":
            if n[1] == "(c)":
                return [0xED, 0x40 | R8[n[0]] << 3]
            if n[0] == "a":
                return [0xDB, self.byte(self.inner(ops[1]))]
        if mn == "im":
            return [0xED, {0: 0x46, 1: 0x56, 2: 0x5E}[self.value(ops[0])]]
        if mn in ROT:
            return [0xCB, ROT[mn] << 3 | R8[n[0]]]
        if mn in ("bit", "res", "set"):
            b = self.value(ops[0]) & 7
            base = {"bit": 0x40, "res": 0x80, "set": 0xC0}[mn]
            return [0xCB, base | b << 3 | R8[n[1]]]
        raise AsmError(f"unsupported instruction: {mn} {', '.join(ops)}")

    # ------------------------------------------------------------ lines
    def emit(self, data):
        for b in data:
            if self.final:
                self.out[self.pc] = b & 0xFF
            self.pc += 1

    def data_items(self, ops, width):
        res = []
        for o in ops:
            o = o.strip()
            if width == 1 and len(o) >= 2 and o[0] == o[-1] == '"':
                res += [ord(c) for c in o[1:-1]]
            elif width == 1:
                res.append(self.byte(o))
            else:
                res += self.word(o)
        return res

    def line(self, text, where):
        text = re.sub(r"\baf'", "af_", text, flags=re.I)   # (the quote is not a string)
        text = strip_comment(text).rstrip()
        if not text.strip():
            return
        m = re.match(r"^([A-Za-z_.][\w.]*)\s*:?\s+(equ)\s+(.+)$", text.strip(), re.I)
        if m:
            self.symbols[m.group(1).lower()] = self.value(m.group(3))
            return
        m = re.match(r"^([A-Za-z_.][\w.]*):(.*)$", text.strip())
        if m:
            name = m.group(1).lower()
            if self.final and self.symbols.get(name) != self.pc:
                raise AsmError(f"label moved between passes: {name}")
            self.symbols[name] = self.pc
            text = m.group(2)
            if not text.strip():
                return
        parts = text.strip().split(None, 1)
        mn = parts[0].lower()
        ops = split_operands(parts[1]) if len(parts) > 1 else []
        if mn == "org":
            self.pc = self.value(ops[0])
        elif mn in ("db", "defb", "byte"):
            self.emit(self.data_items(ops, 1))
        elif mn in ("dw", "defw", "word"):
            self.emit(self.data_items(ops, 2))
        elif mn in ("ds", "defs", "block"):
            fill = self.byte(ops[1]) if len(ops) > 1 else 0
            self.emit([fill] * self.value(ops[0]))
        elif mn == "include":
            path = os.path.join(os.path.dirname(where[0]), ops[0].strip().strip('"'))
            self.source(path)
        else:
            self.emit(self.encode(mn, ops))

    def source(self, path):
        with open(path) as f:
            for i, text in enumerate(f, 1):
                try:
                    self.line(text, (path, i))
                except AsmError as e:
                    raise AsmError(f"{path}:{i}: {e}\n    {text.rstrip()}")
                except (KeyError, ValueError, IndexError) as e:
                    raise AsmError(f"{path}:{i}: bad operands ({e})\n    {text.rstrip()}")

    def assemble(self, path):
        for final in (False, True):
            self.final = final
            self.pc = 0
            self.out = {}
            self.source(path)
        if not self.out:
            return 0, b""
        lo, hi = min(self.out), max(self.out)
        return lo, bytes(self.out.get(a, 0) for a in range(lo, hi + 1))


def main():
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("source")
    ap.add_argument("-o", "--output", required=True)
    ap.add_argument("--sym")
    a = ap.parse_args()
    asm = Assembler()
    try:
        origin, data = asm.assemble(a.source)
    except AsmError as e:
        sys.exit(f"error: {e}")
    with open(a.output, "wb") as f:
        f.write(data)
    if a.sym:
        with open(a.sym, "w") as f:
            for name, v in sorted(asm.symbols.items(), key=lambda kv: kv[1]):
                f.write(f"{name} {v:#06x}\n")
    print(f"{a.output}: {len(data)} bytes at {origin:#06x}")


if __name__ == "__main__":
    main()
