#!/usr/bin/env python3
"""Count instruction patterns in ccom's assembly output, to judge peephole rules.

Usage: peepstat.py [-v PATTERN] file.s ...
       (e.g. build/cmd/ccom/rootfs/*.s, the native passes' own units)

Reads the text sections only, places every instruction at its half-word (a
routine's `.L4nnnn:` label is word 0nnnn of the module), and reports bigram
frequencies plus a fixed list of candidate patterns, each with the halves or
words it would save.  -v PATTERN prints every occurrence of that pattern.
"""
import re
import sys
from collections import Counter

DIRECTIVE = re.compile(r'^\s*\.(word|strng|globl|text|data|const|bss)\b|^\s*\.\s*$')
LABEL = re.compile(r'^(\.?\w+):\s*$')
ASSIGN = re.compile(r'^\s*\w+\s*=')
INSN = re.compile(r'^\s+(?:(\d+)\s+)?([a-z$*+\-0-9]+)(?:\s+(.*?))?\s*$')
TARGET = re.compile(r'^\.L(4[0-7]+)(?:\+(\d+))?$')
labelled = set()
JUMPS = {'uj', 'uza', 'u1a', 'vzm', 'v1m', 'vlm'}
# Control comes back to the next word after these (the rest of the word is padding).
CALLS = {'vjm'}


class Insn:
    def __init__(self, f, line, half, reg, op, arg):
        self.f, self.line, self.half = f, line, half
        self.reg, self.op, self.arg = reg or '', op, arg or ''

    def __str__(self):
        return f'{self.reg:>3} {self.op} {self.arg}'.rstrip()

    def target(self):
        m = TARGET.match(self.arg)
        if not m:
            return None
        return int(m.group(1), 8) - 0o40000 + int(m.group(2) or 0)


def read(files):
    """Per file, the list of Insn of the text, each knowing its half."""
    out = []
    for f in files:
        global labelled
        insns = []
        half = 0
        text = False
        for no, line in enumerate(open(f), 1):
            line = line.split('//')[0].rstrip()
            if not line.strip():
                continue
            m = re.match(r'^\s*\.(text|data|const|bss)\b', line)
            if m:
                text = m.group(1) == 'text'
                continue
            if not text or DIRECTIVE.match(line) or ASSIGN.match(line):
                continue
            m = LABEL.match(line)
            if m:
                t = TARGET.match(m.group(1))
                if t:
                    want = 2 * (int(t.group(1), 8) - 0o40000)
                    if want != half + half % 2:
                        print(f'{f}:{no}: at half {half}, label says {want}', file=sys.stderr)
                    half = want
                else:
                    half += half % 2
                labelled.add((f, half))
                continue
            m = INSN.match(line)
            if not m:
                continue
            reg, op, arg = m.groups()
            insns.append(Insn(f, no, half, reg, op, arg))
            half += 1
            if op in CALLS or op.startswith('$'):
                half += half % 2      # b6as pads to the next word
        out.append(insns)
    return out


def norm(i):
    a = i.arg
    if a.startswith('#'):
        a = '#lit'
    elif TARGET.match(a):
        a = 'L'
    elif re.match(r'^-?\d+$', a):
        a = 'n'
    elif a:
        a = 'sym'
    return f'{i.reg and "R"}{i.op} {a}'.strip()


def main():
    args = sys.argv[1:]
    show = None
    if args[:1] == ['-v']:
        show, args = args[1], args[2:]
    units = read(args)
    bi = Counter()
    pats = Counter()
    saves = Counter()
    nhalves = 0
    for insns in units:
        nhalves += len(insns)
        targets = set()
        for i in insns:
            t = i.target()
            if t is not None and i.op in JUMPS | {'vtm'}:
                targets.add(t)
        at = {i.half: i for i in insns}

        def word_start(i):
            return i.half % 2 == 0

        def is_target(i):
            return word_start(i) and (i.half // 2 in targets or (i.f, i.half) in labelled)

        for k, i in enumerate(insns):
            if k + 1 < len(insns):
                j = insns[k + 1]
                if j.half == i.half + 1:
                    bi[(norm(i), norm(j))] += 1
            j = insns[k + 1] if k + 1 < len(insns) else None
            j2 = insns[k + 2] if k + 2 < len(insns) else None

            def hit(name, save):
                pats[name] += 1
                saves[name] += save
                if show == name:
                    ctx = ' ; '.join(str(x) for x in insns[max(0, k - 2):k + 4])
                    print(f'{i.f}:{i.line}: {ctx}')

            # A jump to the word just after it, nothing in between.
            if i.op in JUMPS and i.target() is not None and j is None or (
                    i.op in JUMPS and i.target() is not None and
                    i.target() * 2 in (i.half + 1, i.half + 2) and
                    all(x.op == 'utc' and not x.arg for x in insns[k + 1:k + 2]
                        if x.half < i.target() * 2)):
                hit('jump to next', 1)
            # Conditional branch over an unconditional jump: invert it.
            if (i.op in ('uza', 'u1a') and j and j.op == 'uj' and
                    j.half == i.half + 1 and not is_target(j) and
                    i.target() is not None and i.target() * 2 == j.half + 1 + (j.half + 1) % 2):
                # Only a uj in a left half frees a word: in a right half its
                # place becomes padding before the label.
                jt = j.target()
                known = jt is None or jt * 2 < j.half     # a symbol, or backward
                refs = sum(1 for x in insns if x.op in JUMPS | {'vtm'} and
                           x.target() == i.target())
                labelled_too = (i.f, i.target() * 2) in labelled
                hit('branch over uj, uj ' + ('left' if j.half % 2 == 0 else 'right') +
                    (', target known' if known else ', target forward') +
                    (', label used once' if refs == 1 and not labelled_too and
                     j.half % 2 else ''), 1)
            # Unreachable: after an unconditional jump, before the next target.
            if i.op == 'uj' and j and j.half == i.half + 1 and not is_target(j) and \
                    not (j.op == 'utc' and not j.arg):
                hit('after uj', 1)
            # A call in a left half, then a jump: the tail-call rewrite missed it.
            if i.op == 'vjm' and i.reg == '13' and i.half % 2 == 0 and j and \
                    j.op == 'uj' and j.half == i.half + 2 and not is_target(j):
                hit('vjm;uj not merged', 2)
            # Store then load of the same cell.
            if i.op == 'atx' and j and j.op == 'xta' and j.half == i.half + 1 and \
                    i.reg == j.reg and i.arg == j.arg and i.reg != '15' and not is_target(j):
                nxt = insns[k + 2].op if k + 2 < len(insns) else ''
                hit('atx;xta same, offset ' + ('0' if i.arg == '' else 'n') +
                    (', then branch' if nxt in ('uza', 'u1a') else ''), 1)
            # Jump to an unconditional jump.
            t = i.target()
            if i.op in JUMPS and t is not None and t * 2 in at and at[t * 2].op == 'uj':
                hit('jump to uj', 0)
            # Zero from the pool where address 0 reads 0.
            if i.op == 'xta' and i.arg in ('#00', '#0') and not i.reg:
                hit('xta #0', 0)
            # Padding.
            if i.op == 'utc' and not i.arg and not i.reg:
                hit('utc padding', 0)
            # ita r; ati r, or ati r; ita r.
            if i.op in ('ita', 'ati') and j and j.op in ('ita', 'ati') and j.op != i.op and \
                    i.arg == j.arg and j.half == i.half + 1 and not is_target(j):
                hit('ita/ati pair', 1)
            # Two loads in a row: the first is dead.
            if i.op == 'xta' and j and j.op == 'xta' and j.half == i.half + 1 and \
                    i.reg != '15' and not is_target(j) and not (i.arg == '' and i.reg == ''):
                hit('xta;xta', 1)
            # Load right after a store elsewhere and again the stored cell later: skip.
            # The 14 vtm -N argument count right after an identical one.
            if i.op == 'vtm' and i.reg == '14' and j2 and j and \
                    j.op == 'vjm' and j2.op == 'vtm' and j2.reg == '14':
                pass
    print(f'{nhalves} halves, {nhalves / 2:.0f} words')
    print('\npatterns (count, halves saved if all were removed):')
    for p, c in pats.most_common():
        print(f'  {c:6d} {saves[p]:6d}  {p}')
    print('\ncommonest pairs:')
    for (a, b), c in bi.most_common(60):
        print(f'  {c:6d}  {a:16s} {b}')


main()
