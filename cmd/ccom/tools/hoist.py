#!/usr/bin/env python3
"""Move the routines nested in one routine to file scope, its variables with them.

    hoist.py FILE PARENT [LOCAL ...]        DRY=1 lists what it would do

The parent's types and constants, then its variables and parameters as
`static`s, then its nested routines and prototypes, each `static`, move in
their order to just in front of it; the routines keep their text, since every
name means what it meant.  The parameters are renamed in the header and copied
into the statics as the parent's statements begin.  The variables named LOCAL
stay the parent's own.  The parent may recurse: what a nested call overwrites
and the caller still needs has to be saved around that call, by hand.  FILE is
rewritten in place: check it with test/samecc.sh.
"""
import importlib.util
import os
import re
import sys

spec = importlib.util.spec_from_file_location(
    'nesting', os.path.join(os.path.dirname(os.path.abspath(__file__)), 'nesting.py'))
nesting = importlib.util.module_from_spec(spec)
spec.loader.exec_module(nesting)

SEPLINE = '//%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%'


def lineno(text, off):
    return text.count('\n', 0, off)


def items(s, t, prog):
    """The parent's own declarations, as (kind, first, last, names) by line, and
    the line its statements begin on.  kind is var, type or proto; first..last
    take in the comment directly above."""
    S, T = s.split('\n'), t.split('\n')
    kid = set()
    for k in prog['kids']:
        kid.update(range(lineno(t, k['start']), lineno(t, k['end'] - 1) + 1))
    out, pending, i = [], None, lineno(t, prog['start']) + 1
    while True:
        line, raw = T[i], S[i]
        if i in kid:
            pending, i = None, i + 1
            continue
        if line.strip() and (line[0] in ' \t' or re.match(r'[A-Za-z_]\w*:', line)):
            return out, i
        if not line.strip():
            if raw.strip() in ('//', SEPLINE) or not raw.strip():
                pending = None
            elif pending is None:
                pending = i
            i += 1
            continue
        first, j, depth, text = i, i, 0, ''
        while True:
            text += T[j] + '\n'
            depth += T[j].count('{') - T[j].count('}')
            if depth == 0 and T[j].rstrip().endswith(';'):
                break
            j += 1
        stmt = ' '.join(text.split())
        if stmt.startswith('typedef') or stmt.startswith('const '):
            kind, names = 'type', []
        elif '(' in stmt.split('=')[0]:
            kind, names = 'proto', []
        else:
            kind = 'var'
            decls = re.sub(r'\[[^]]*\]', '', stmt.rstrip(';')).split(',')
            decls[0] = decls[0].split()[-1]
            names = [nesting.WORD.findall(d.split('=')[0])[-1] for d in decls]
        out.append((kind, pending if pending is not None else first, j, names))
        pending, i = None, j + 1


def main():
    path, parent, keep = sys.argv[1], sys.argv[2], set(sys.argv[3:])
    s = open(path).read()
    t = nesting.strip(s)
    prog = next(r for r in nesting.routines(t) if r['name'] == parent and r['parent'] is None)
    decls, stline = items(s, t, prog)
    S = s.split('\n')
    hline = lineno(t, prog['start'])
    head = S[hline]
    params = [p.strip() for p in head[head.index('(') + 1:head.rindex(')')].split(',')]
    pnames = [nesting.WORD.findall(p)[-1] for p in params]
    renamed = ['arg' + n[0].upper() + n[1:] for n in pnames]
    if os.environ.get('DRY'):
        for kind, a, b, ns in decls:
            print(kind, a + 1, b + 1, ' '.join(ns) or ' '.join(S[b].split()[:6]))
        print('parameters', pnames, '->', renamed)
        return
    kidnames = {k['name'] for k in prog['kids']}
    taken = set()
    types, statics, locals_ = [], [], []
    for kind, a, b, ns in decls:
        if kind == 'proto':
            continue
        taken.update(range(a, b + 1))
        if kind == 'type':
            types += S[a:b + 1]
        elif set(ns) & keep:
            assert set(ns) <= keep, ns
            locals_ += S[a:b + 1]
        else:
            block = S[a:b + 1]
            k = next(i for i, l in enumerate(block) if re.match(r'[A-Za-z_]', l))
            block[k] = 'static ' + block[k]
            statics += block
    statics += ['static %s;' % p for p in params]
    moved = []
    for i in range(hline + 1, stline):
        if i in taken:
            continue
        line = S[i]
        m = re.match(r'(?!static |extern )[A-Za-z_][\w\s\*]*?\b([A-Za-z_]\w*)\s*\(', line)
        if m and m.group(1) in kidnames:
            line = 'static ' + line
        moved.append(line)
    while moved and moved[0].strip() in ('', '//', SEPLINE):
        moved.pop(0)
    newhead = head
    for p, r in zip(pnames, renamed):
        newhead = re.sub(r'\b%s\b' % p, r, newhead, count=1)
    top = hline
    while top > 0 and S[top - 1] in ('//', SEPLINE):
        top -= 1
    copy = ['    %s  =  %s;' % (p, r) for p, r in zip(pnames, renamed)]
    block = (S[top:hline]
             + ['// What %s declares for the routines below.' % parent] + types
             + ['//', '// The state of %s: the routine being compiled.' % parent] + statics
             + [re.sub(r'\)\s*\{.*', ');', newhead), '//', SEPLINE]
             + moved + ['//', SEPLINE, newhead] + locals_ + copy)
    S = S[:top] + block + S[stline:]
    open(path, 'w').write('\n'.join(S))


main()
