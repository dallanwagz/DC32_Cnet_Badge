#!/usr/bin/env python3
"""Runs functions of a linked ESP32 (Xtensa LX6) ELF and counts what they cost. See esp32_cost.sh.

  xtensa_cost.py OBJDUMP ELF FUNCTION...

It executes the compiler's real output, instruction by instruction, so the instruction counts are exact. Cycles are a
model: one per instruction, plus waits for a load or product used too soon, plus the bubbles after a taken branch.
Two sets of penalties bracket the core. It does not model cache misses (it prints how many 32-byte flash lines a call
touches), interrupts, other tasks, or register-window spills. Not a general emulator: it knows only what it has met.
"""
import re
import struct
import subprocess
import sys

MASK = 0xFFFFFFFF
# extra cycles: load used at once, product used at once, float result used at once, taken branch/jump, division
MODELS = {"low": (1, 1, 2, 2, 6), "high": (2, 2, 4, 4, 12)}
STORES = {"s8i", "s16i", "s32i", "ssi"}
LOADS = {"l8ui", "l16ui", "l16si", "l32i", "l32r", "lsi"}
RETURN = 0x400CFFF0                     # a call that returns here is finished


def s32(v):
    return v - (1 << 32) if v & 0x80000000 else v


def f2i(x):
    return struct.unpack("<I", struct.pack("<f", x))[0]


def i2f(v):
    return struct.unpack("<f", struct.pack("<I", v))[0]


class Machine:
    def __init__(self, objdump, elf):
        self.mem = {}                    # 64 KB pages
        self.code, self.sym = {}, {}
        for m in re.finditer(r"^\s*\d+ (\S+)\s+(\w{8})\s+(\w{8})\s+\w{8}\s+(\w{8}).*\n\s+(.*)$",
                             subprocess.check_output([objdump, "-h", elf], text=True), re.M):
            if "LOAD" in m[5]:
                size, vma, off = (int(m[k], 16) for k in (2, 3, 4))
                with open(elf, "rb") as f:
                    f.seek(off)
                    for i, b in enumerate(f.read(size)):
                        self.page(vma + i)[(vma + i) & 0xFFFF] = b
        for line in subprocess.check_output([objdump, "-t", elf], text=True).splitlines():
            p = line.split()
            if len(p) >= 5 and re.fullmatch(r"\w{8}", p[0]):
                self.sym[p[-1]] = int(p[0], 16)
        self.disassemble = lambda *where: subprocess.check_output([objdump, "-d", *where, elf], text=True)

    def read_code(self, text):
        for line in text.splitlines():
            m = re.match(r"\s*([0-9a-f]+):\t([0-9a-f]+)\s*\t(\S+)\s*(.*)$", line)
            if m:
                ops = [o.strip() for o in re.sub(r"[<(].*", "", m[4]).split(",")] if m[4] else []
                op = m[3].replace(".n", "")
                if op == ".byte":        # cut off at the end of the piece
                    return
                self.code[int(m[1], 16)] = self.decode(op, ops, len(m[2]) // 2)
                if op in ("j", "jx", "retw"):
                    return               # what follows may be padding, where objdump loses step

    def fetch(self, pc):
        if pc not in self.code:
            self.read_code(self.disassemble(f"--start-address={pc}", f"--stop-address={pc + 256}"))
        return self.code[pc]

    def page(self, a):
        return self.mem.setdefault(a >> 16, bytearray(0x10000))

    def load(self, a, n):
        assert a % n == 0, "misaligned load"
        o = a & 0xFFFF
        return int.from_bytes(self.page(a)[o:o + n], "little")

    def store(self, a, n, v):
        assert a % n == 0, "misaligned store"
        o = a & 0xFFFF
        self.page(a)[o:o + n] = (v & ((1 << 8 * n) - 1)).to_bytes(n, "little")

    @staticmethod
    def decode(op, ops, size):
        v, regs = [], []
        for o in ops:
            if re.fullmatch(r"a\d+", o):
                v.append(int(o[1:]))
                regs.append(v[-1])
            elif re.fullmatch(r"f\d+", o):
                v.append(int(o[1:]))
                regs.append(1000 + v[-1])
            else:
                try:
                    v.append(int(o, 0))
                except ValueError:
                    try:
                        v.append(int(o, 16))
                    except ValueError:
                        v.append(o)
        if op in ("j", "call8", "call4", "call12", "l32r", "loop", "loopnez", "loopgtz") or op[0] == "b":
            v[-1] = int(ops[-1], 16)     # an address, printed in hex without 0x
        writes = not (op in STORES or op[0] == "b" or op.startswith("loop") or op.startswith("ss")
                      or op in ("j", "jx", "ret", "retw", "entry", "memw", "nop", "extw", "isync")
                      or op.startswith("call"))
        dst = regs[0] if writes and regs else None
        src = regs[1:] if writes and not op.startswith("mov") else regs
        if op in ("movi", "l32r"):
            src = []
        elif op in ("mov", "madd.s", "msub.s"):
            src = regs[1:] if op == "mov" else regs
        return op, v, size, dst, src

    def call(self, name, *args):
        """Returns (result, instructions, {model: cycles}, flash lines touched)."""
        R = [0] * 4096                   # physical registers; the window only ever moves up
        F = [0.0] * 16
        base, sar, callinc, pc = 0, 0, 2, self.sym[name]
        R[1] = 0x3FFFFF00                # caller's stack
        R[8] = RETURN & 0x3FFFFFFF | 2 << 30
        for i, a in enumerate(args):
            R[10 + i] = a & MASK
        n, extra, lines = 0, {m: 0 for m in MODELS}, set()
        ready = {m: {} for m in MODELS}
        now = {m: 0 for m in MODELS}
        lbeg = lend = lcount = 0
        while pc != RETURN:
            op, v, size, dst, src = self.fetch(pc)
            lines.add(pc >> 5)
            n += 1
            for m, r in ready.items():
                t = now[m] + 1
                for q in src:
                    w = r.get(q if q >= 1000 else base + q, 0)
                    if w > t:
                        t = w
                now[m] = t
            nxt = pc + size
            taken = False
            A = base
            if op == "add": R[A + v[0]] = (R[A + v[1]] + R[A + v[2]]) & MASK
            elif op in ("addi", "addmi"): R[A + v[0]] = (R[A + v[1]] + v[2]) & MASK
            elif op == "sub": R[A + v[0]] = (R[A + v[1]] - R[A + v[2]]) & MASK
            elif op in ("mov",): R[A + v[0]] = R[A + v[1]]
            elif op == "movi": R[A + v[0]] = v[1] & MASK
            elif op in ("l32i", "l16ui", "l8ui", "l16si"):
                k = {"l32i": 4, "l8ui": 1}.get(op, 2)
                at = (R[A + v[1]] + v[2]) & MASK
                x = self.load(at, k)
                if 0x3F400000 <= at < 0x3F800000: lines.add(at >> 5)
                R[A + v[0]] = (x - 65536) & MASK if op == "l16si" and x & 0x8000 else x
            elif op == "l32r":
                R[A + v[0]] = self.load(v[1], 4)
                lines.add(v[1] >> 5)
            elif op in ("s32i", "s16i", "s8i"):
                self.store((R[A + v[1]] + v[2]) & MASK, {"s32i": 4, "s16i": 2, "s8i": 1}[op], R[A + v[0]])
            elif op == "mull": R[A + v[0]] = (R[A + v[1]] * R[A + v[2]]) & MASK
            elif op == "mulsh": R[A + v[0]] = (s32(R[A + v[1]]) * s32(R[A + v[2]]) >> 32) & MASK
            elif op == "muluh": R[A + v[0]] = R[A + v[1]] * R[A + v[2]] >> 32
            elif op in ("mul16s", "mul16u"):
                x, y = R[A + v[1]] & 0xFFFF, R[A + v[2]] & 0xFFFF
                if op == "mul16s": x, y = (x ^ 0x8000) - 0x8000, (y ^ 0x8000) - 0x8000
                R[A + v[0]] = x * y & MASK
            elif op in ("addx2", "addx4", "addx8"): R[A + v[0]] = (R[A + v[1]] * int(op[4]) + R[A + v[2]]) & MASK
            elif op in ("subx2", "subx4", "subx8"): R[A + v[0]] = (R[A + v[1]] * int(op[4]) - R[A + v[2]]) & MASK
            elif op == "and": R[A + v[0]] = R[A + v[1]] & R[A + v[2]]
            elif op == "or": R[A + v[0]] = R[A + v[1]] | R[A + v[2]]
            elif op == "xor": R[A + v[0]] = R[A + v[1]] ^ R[A + v[2]]
            elif op == "neg": R[A + v[0]] = -R[A + v[1]] & MASK
            elif op == "abs": R[A + v[0]] = abs(s32(R[A + v[1]])) & MASK
            elif op == "slli": R[A + v[0]] = R[A + v[1]] << v[2] & MASK
            elif op == "srli": R[A + v[0]] = R[A + v[1]] >> v[2]
            elif op == "srai": R[A + v[0]] = s32(R[A + v[1]]) >> v[2] & MASK
            elif op == "extui": R[A + v[0]] = R[A + v[1]] >> v[2] & ((1 << v[3]) - 1)
            elif op == "sext":
                x = R[A + v[1]] & ((2 << v[2]) - 1)
                R[A + v[0]] = (x - (2 << v[2]) if x >> v[2] & 1 else x) & MASK
            elif op == "ssl": sar = 32 - (R[A + v[0]] & 31)
            elif op == "ssr": sar = R[A + v[0]] & 31
            elif op == "ssai": sar = v[0]
            elif op == "sll": R[A + v[0]] = R[A + v[1]] << (32 - sar) & MASK
            elif op == "srl": R[A + v[0]] = R[A + v[1]] >> sar
            elif op == "sra": R[A + v[0]] = s32(R[A + v[1]]) >> sar & MASK
            elif op == "src": R[A + v[0]] = ((R[A + v[1]] << 32 | R[A + v[2]]) >> sar) & MASK
            elif op == "nsau": R[A + v[0]] = 32 - R[A + v[1]].bit_length()
            elif op in ("min", "max"): R[A + v[0]] = (min if op == "min" else max)(s32(R[A + v[1]]), s32(R[A + v[2]])) & MASK
            elif op in ("minu", "maxu"): R[A + v[0]] = (min if op == "minu" else max)(R[A + v[1]], R[A + v[2]])
            elif op in ("moveqz", "movnez", "movltz", "movgez"):
                x = s32(R[A + v[2]])
                if {"moveqz": x == 0, "movnez": x != 0, "movltz": x < 0, "movgez": x >= 0}[op]: R[A + v[0]] = R[A + v[1]]
            elif op == "quou": R[A + v[0]] = R[A + v[1]] // R[A + v[2]]
            elif op == "remu": R[A + v[0]] = R[A + v[1]] % R[A + v[2]]
            elif op in ("quos", "rems"):
                x, y = s32(R[A + v[1]]), s32(R[A + v[2]])
                q = abs(x) // abs(y) * (1 if (x < 0) == (y < 0) else -1)
                R[A + v[0]] = (q if op == "quos" else x - q * y) & MASK
            elif op[0] == "b":
                x = R[A + v[0]]
                if op in ("beqz", "bnez", "bltz", "bgez"):
                    taken = {"beqz": x == 0, "bnez": x != 0, "bltz": x >> 31 == 1, "bgez": x >> 31 == 0}[op]
                elif op in ("bbci", "bbsi"): taken = (x >> v[1] & 1) == (op == "bbsi")
                else:
                    imm = op.endswith("i")
                    y = v[1] & MASK if imm else R[A + v[1]]
                    k = op[1:-1] if imm else op[1:]
                    if k == "eq": taken = x == y
                    elif k == "ne": taken = x != y
                    elif k == "ltu": taken = x < y
                    elif k == "geu": taken = x >= y
                    elif k == "lt": taken = s32(x) < s32(y)
                    elif k == "ge": taken = s32(x) >= s32(y)
                    elif k == "any": taken = x & y != 0
                    elif k == "none": taken = x & y == 0
                    elif k in ("bc", "bs"): taken = (x >> (y & 31) & 1) == (k == "bs")
                    else: raise NotImplementedError(op)
                if taken: nxt = v[-1]
            elif op == "j": nxt, taken = v[0], True
            elif op == "jx": nxt, taken = R[A + v[0]], True
            elif op in ("call8", "callx8", "call4", "callx4", "call12", "callx12"):
                callinc = int(op.lstrip("calx")) // 4
                target = R[A + v[0]] if "x" in op else v[0]
                R[A + 4 * callinc] = nxt & 0x3FFFFFFF | callinc << 30
                nxt, taken = target, True
            elif op == "entry":
                R[A + 4 * callinc + 1] = R[A + 1] - v[1]
                base += 4 * callinc
            elif op == "retw":
                nxt, taken = R[A] & 0x3FFFFFFF | 0x40000000, True
                base -= 4 * (R[A] >> 30)
            elif op in ("loop", "loopnez", "loopgtz"):
                x = R[A + v[0]]
                lbeg, lend, lcount = nxt, v[1], x - 1 & MASK
                if (op == "loopnez" and x == 0) or (op == "loopgtz" and s32(x) <= 0): nxt, taken, lcount = v[1], True, 0
            elif op in ("memw", "nop", "extw", "isync"): pass
            elif op == "float.s": F[v[0]] = i2f(f2i(s32(R[A + v[1]]) / (1 << v[2])))
            elif op == "trunc.s": R[A + v[0]] = int(F[v[1]] * (1 << v[2])) & MASK
            elif op == "add.s": F[v[0]] = i2f(f2i(F[v[1]] + F[v[2]]))
            elif op == "sub.s": F[v[0]] = i2f(f2i(F[v[1]] - F[v[2]]))
            elif op == "mul.s": F[v[0]] = i2f(f2i(F[v[1]] * F[v[2]]))
            elif op == "madd.s": F[v[0]] = i2f(f2i(F[v[0]] + F[v[1]] * F[v[2]]))
            elif op == "abs.s": F[v[0]] = abs(F[v[1]])
            elif op == "neg.s": F[v[0]] = -F[v[1]]
            elif op == "mov.s": F[v[0]] = F[v[1]]
            elif op == "wfr": F[v[0]] = i2f(R[A + v[1]])
            elif op == "rfr": R[A + v[0]] = f2i(F[v[1]])
            elif op == "lsi": F[v[0]] = i2f(self.load(R[A + v[1]] + v[2], 4))
            elif op == "ssi": self.store(R[A + v[1]] + v[2], 4, f2i(F[v[0]]))
            else: raise NotImplementedError(f"{op} at {pc:#x}")
            if dst is not None:
                for m, (ld, mul, fp, _, div) in MODELS.items():
                    w = (ld if op in LOADS else mul if op.startswith("mul") and op[-2:] != ".s" else
                         div if op[:3] in ("quo", "rem") else fp if op.endswith(".s") else 0)
                    ready[m][dst if dst >= 1000 else A + dst] = now[m] + 1 + w
            if taken:
                for m in MODELS: now[m] += MODELS[m][3]
            elif lcount and nxt == lend:
                nxt, lcount = lbeg, lcount - 1
            pc = nxt
        return R[10], n, now, len(lines)


def main():
    m = Machine(sys.argv[1], sys.argv[2])
    print(f"{'function':<22}{'result':>11}{'instructions':>14}{'cycles':>18}{'us at 240 MHz':>16}{'flash lines':>13}")
    for f in sys.argv[3:]:
        name, _, times = f.partition("*")
        for _ in range(int(times or 1)):
            r, n, c, lines = m.call(name)
            lo, hi = c["low"], c["high"]
            print(f"{name:<22}{r:>11}{n:>14}{f'{lo}-{hi}':>18}{f'{lo / 240:.0f}-{hi / 240:.0f}':>16}{lines:>13}")


if __name__ == "__main__":
    main()
