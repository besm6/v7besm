#!/usr/bin/env python3
"""Where each of P2C's generated names (l3var1z ...) is declared, and its uses.

    zvars.py FILE.p2c          one line per declaration: routine, name, uses, a sample
"""
import importlib.util
import os
import re
import sys

spec = importlib.util.spec_from_file_location(
    'nesting', os.path.join(os.path.dirname(os.path.abspath(__file__)), 'nesting.py'))
nesting = importlib.util.module_from_spec(spec)
spec.loader.exec_module(nesting)
ZNAME = re.compile(r'\b[a-zA-Z][A-Za-z0-9_]*[0-9]z\b')


def main():
    src = open(sys.argv[1]).read()
    t = nesting.strip(src)
    S = src.split('\n')
    rs = sorted(nesting.routines(t), key=lambda r: r['start'])
    top = [(0, len(t), None)]

    def owner(o):
        best = None
        for r in rs:
            if r['start'] <= o < r['end']:
                best = r
        return best

    seen = {}
    for m in ZNAME.finditer(t):
        r = owner(m.start())
        # the declaring scope: this routine or the nearest enclosing one that declares it
        q = r
        while q is not None and m.group() not in nesting.declared(t, q):
            q = q['parent']
        key = (q['name'] if q else 'file', m.group())
        seen.setdefault(key, []).append(t.count('\n', 0, m.start()))
    for (rname, name), lines in sorted(seen.items(), key=lambda kv: kv[1][0]):
        sample = [S[i].strip() for i in lines[1:4]]
        print(f'{rname:20s} {name:12s} {len(lines):3d}  ' + ' | '.join(x[:60] for x in sample))


main()
