#!/usr/bin/env python3
"""Check that b6as made of b6ccom's text what the compiler meant.

    checkwords.py prog.obj prog.o [b6ccom's stdout]

prog.obj is the Dubna object module of `b6ccom -W', prog.o what b6as made of
the assembly text.  Every instruction must agree in register, opcode and what
its address means, and so must the constant pool, the two data blocks with
their initializers, the commons and the exported entry points.
"""
import re
import sys

M15 = 0o77777


def words(b):
    return [int.from_bytes(b[i:i + 6], 'big') for i in range(0, len(b), 6)]


def text(val):
    """Eight six-bit characters as the printer spells a name."""
    s = ''
    for i in range(42, -1, -6):
        c = val >> i & 0o77
        s += ('' if c == 0 else chr(c - 0o20 + 48) if 0o20 <= c <= 0o31 else
              chr(c - 0o41 + 97) if 0o41 <= c <= 0o72 else
              '_' if c == 0o12 else '$' if c == 0o17 else f'${c:02o}')
    return s


class Dubna:
    def __init__(self, path):
        w = words(open(path, 'rb').read())[1:]
        self.nsym = (w[0] >> 12) + 1
        nlong, self.ndata, self.nsets = w[1] >> 30, w[1] >> 15 & M15, w[1] & M15
        nfcst, ncode = w[2] >> 30, w[2] & M15
        w = w[3:]
        self.code, w = w[:ncode], w[ncode:]
        self.fcst, w = w[:nfcst + self.ndata], w[nfcst + self.ndata:]
        self.recs, w = w[:self.nsets], w[self.nsets:]
        self.nfcst = nfcst
        self.sym, self.long = w[:self.nsym], w[self.nsym:]
        assert len(self.long) == nlong, 'module layout'

    def resolve(self, idx):
        """The meaning of a symbol-table entry: (space, offset)."""
        if idx == 1:
            return 'fcst', 0
        if idx == 3:
            return 'glob', 0
        e = self.sym[idx]
        low, hi = e & 0o77777777, e >> 24
        kind = low >> 18
        if kind == 0:
            if hi == 0:
                return 'abs', low & M15
            base, off = self.resolve((hi if hi >= 0o70000 else hi + 0o70000) - 0o74000)
            return base, (off + low) & M15
        if kind == 0o40:
            return 'abs', low & M15
        if kind == 0o41:
            return 'text', low & M15
        name = text(self.long[hi - 0o4000 - self.nsym] if kind & 0o20 else hi << 24)
        kind &= ~0o20
        return ('stat', 0) if kind == 0o46 else ('ext ' + name, 0)

    def half(self, h):
        """(register and opcode, format, meaning of the address)"""
        if h >> 19 & 1:
            a = h & M15
            where = (('abs', a) if a < 0o40000 else ('text', a - 0o40000)
                     if a < 0o74000 else self.resolve(a - 0o74000))
            return h >> 15, where
        a = h & 0o7777
        return h >> 12, ('abs', a) if a < 0o4000 else self.resolve(a - 0o4000)

    def images(self):
        """Initialized words: {(space, offset): value}, as the loader does it."""
        def field(v):
            return ('abs', v) if v < 0o4000 else self.resolve(v - 0o4000)
        img = {}
        for r in self.recs:
            length, src, rep, dst = (r >> s & 0o7777 for s in (36, 24, 12, 0))
            length, rep = field(length)[1], field(rep)[1]
            (sp, so), (dp, do) = field(src), field(dst)
            assert sp == 'fcst', sp
            for k in range(rep):
                for i in range(length):
                    img[dp, do + k * length + i] = self.fcst[so + i]
        return img


class Aout:
    def __init__(self, path):
        b = open(path, 'rb').read()
        h = words(b[:48])
        self.size = dict(zip(('const', 'text', 'data', 'bss'), h[1:5]))
        c, t, d = h[1:4]
        self.const = words(b[48:48 + c])
        self.text = words(b[48 + c:48 + c + t])
        self.data = words(b[48 + c + t:48 + c + t + d])
        r = 48 + c + t + d + c
        self.rel = words(b[r:r + t])
        p = 48 + 2 * (c + t + d)
        end = p + h[5]
        self.syms = []
        while p < end and b[p]:
            n = b[p]
            self.syms.append((b[p + 5:p + 5 + n].decode(), b[p + 1],
                              int.from_bytes(b[p + 2:p + 5], 'big')))
            p += n + 5
        self.addr = {n: v for n, t, v in self.syms if t & 0o37 not in (0, 0o10)}
        self.tbase = 8 + c // 6
        self.dbase = self.tbase + t // 6

    def half(self, h, r):
        if h >> 19 & 1:
            op, a = h >> 15, h & M15
        else:
            op, a = h >> 12 & ~0o100, h & 0o7777 | (0o70000 if h >> 18 & 1 else 0)
        seg = r & 0o70
        if seg == 0:
            return op, ('abs', a)
        if seg == 0o70:
            return op, ('ext ' + self.syms[r >> 6][0], a)
        if seg == 0o20:
            return op, ('text', a - self.tbase & M15)
        if seg == 0o10:
            return op, ('fcst', a - self.addr['.Lfcst'] & M15)
        block = None
        for n in ('.Lglob', '.Lstat'):
            if n in self.addr and self.kind(n) == seg:
                if block is None or self.addr[block] < self.addr[n]:
                    if block is None or self.addr[n] <= a:
                        block = n
        return op, (block and block[2:], a - self.addr.get(block, 0) & M15)

    def kind(self, name):
        for n, t, _ in self.syms:
            if n == name:
                return {4: 0o30, 5: 0o40}.get(t & 0o37)


def main():
    d, a = Dubna(sys.argv[1]), Aout(sys.argv[2])
    bad = []
    if len(d.code) != len(a.text):
        bad.append(f'{len(d.code)} code words, b6as made {len(a.text)}')
    for i, (x, y, r) in enumerate(zip(d.code, a.text, a.rel)):
        for s in (24, 0):
            want = d.half(x >> s & 0o77777777)
            got = a.half(y >> s & 0o77777777, r >> s & 0o77777777)
            if want[1][0] in ('glob', 'stat') and got[1][0] in ('glob', 'stat'):
                # The blocks are adjacent: an address may run off either end.
                base = a.addr['.L' + want[1][0]]
                have = a.addr['.L' + got[1][0]] + got[1][1]
                got = got[0], (want[1][0], have - base & M15)
            if want != got:
                bad.append(f'word {i:#o} {"LR"[s == 0]}: want {want[0]:#o} '
                           f'{want[1]}, got {got[0]:#o} {got[1]}')
    if a.const[:d.nfcst] != d.fcst[:d.nfcst]:
        bad.append('constant pool differs')

    img = d.images()
    datasyms = {v: n for n, t, v in a.syms if t & 0o37 == 4}
    for (space, off), val in img.items():
        name = '.L' + space if space in ('glob', 'stat') else space[4:]
        at = a.addr.get(name, -1) - a.dbase + off
        if not 0 <= at < len(a.data) or a.data[at] != val:
            bad.append(f'initializer {space}+{off}')
    # Nothing else may be set, the P/1D words at the head of .Lglob aside.
    want = {a.addr[n] - a.dbase + off for (sp, off), _ in img.items()
            for n in ['.L' + sp if sp in ('glob', 'stat') else sp[4:]] if n in a.addr}
    head = a.addr.get('.Lglob', -100) - a.dbase
    for i, v in enumerate(a.data):
        if v and i not in want and not head + 6 <= i <= head + 22:
            bad.append(f'stray data at {i}')
    if len(sys.argv) > 3:
        out = open(sys.argv[3], errors='replace').read()
        ent = [int(x, 8) for x in re.findall(r'^ENTRYPT \d+ (\d+)', out, re.M)]
        for name, off in zip(ent[4::2], ent[5::2]):
            n = text(name)
            if n and a.addr.get(n) != a.tbase + (off & M15):
                bad.append(f'entry point {n}')
    for m in bad[:8]:
        print('  ' + m)
    if len(bad) > 8:
        print(f'  ... {len(bad)} in all')
    return bool(bad)


sys.exit(main())
