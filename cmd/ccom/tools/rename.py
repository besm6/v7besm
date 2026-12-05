#!/usr/bin/env python3
"""Rename variables where they are declared, in one unit.

    rename.py FILE.p2c MAP [EXTRA ...]

MAP has a line `routine:old=new` for each rename: the name `old` declared by
`routine` (or `file`, for one declared at file scope) becomes `new` throughout
that routine, its comments included, except inside nested routines that declare
`old` again; a name after `->` or `.` is a member and stays.  A `file` rename
also applies to each EXTRA file (the .def files, other units) as a whole word.
A new name already used in the unit is refused, so that no rename can capture
another variable.  Lines starting with # are ignored.  FILE is rewritten.
"""
import importlib.util
import os
import re
import sys

spec = importlib.util.spec_from_file_location(
    'nesting', os.path.join(os.path.dirname(os.path.abspath(__file__)), 'nesting.py'))
nesting = importlib.util.module_from_spec(spec)
spec.loader.exec_module(nesting)


def main():
    path, mapfile, extra = sys.argv[1], sys.argv[2], sys.argv[3:]
    s = open(path).read()
    t = nesting.strip(s)
    rs = nesting.routines(t)
    used = set(m.group() for m in nesting.WORD.finditer(re.sub(r'(->|\.)\s*[A-Za-z_]\w*', ' ', t)))
    renames = []
    for line in open(mapfile):
        line = line.strip()
        if not line or line.startswith('#'):
            continue
        rout, pair = line.split(':')
        old, new = pair.split('=')
        if new in used:
            sys.exit('%s: %s is already used in %s' % (line, new, path))
        renames.append((rout, old, new))
    edits = []
    for rout, old, new in renames:
        if rout == 'file':
            lo, hi, inner = 0, len(s), [r for r in rs if old in nesting.declared(t, r)]
        else:
            r = next((r for r in rs if r['name'] == rout), None)
            if r is None or old not in nesting.declared(t, r):
                sys.exit('%s does not declare %s' % (rout, old))
            lo, hi = r['start'], r['end']
            inner = [q for q in rs if q is not r and lo <= q['start'] < hi and old in nesting.declared(t, q)]
        n = 0
        for m in re.finditer(r'\b%s\b' % re.escape(old), s[lo:hi]):
            o = lo + m.start()
            if any(q['start'] <= o < q['end'] for q in inner):
                continue
            if re.search(r'(->|\.)\s*$', s[max(0, o - 4):o]):
                continue
            edits.append((o, len(old), new))
            n += 1
        print('%-20s %-12s -> %-14s %3d' % (rout, old, new, n))
        if rout == 'file':
            for f in extra:
                x = open(f).read()
                x2 = re.sub(r'\b%s\b' % re.escape(old), new, x)
                if x2 != x:
                    open(f, 'w').write(x2)
    for o, n, new in sorted(edits, reverse=True):
        s = s[:o] + new + s[o + n:]
    open(path, 'w').write(s)


main()
