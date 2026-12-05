#!/usr/bin/env python3
"""P2C's numbered names (l3var1z ...) in ccom.cc, by the routine that owns each.

    zvars_cc.py ccom.cc            owner, name, uses
    zvars_cc.py -m MAP ccom.cc     rename: MAP lines `owner:old=new`

A top-level `struct X`, and every `X::...` definition, is owned by X; any other
top-level function by itself, and a declaration outside them all by `file`;
a name reached as `X::super.back()->name`, or
bound by `&name = X::super.back()->name`, is X's wherever it is used.
"""
import re
import sys

ZNAME = re.compile(r'\b[a-zA-Z][A-Za-z0-9_]*[0-9]z\b')


def strip(src):
    out, i, n = [], 0, len(src)
    while i < n:
        if src.startswith('//', i):
            j = src.find('\n', i)
            j = n if j < 0 else j
            out.append(' ' * (j - i)); i = j
        elif src.startswith('/*', i):
            j = src.find('*/', i + 2) + 2
            out.append(re.sub(r'[^\n]', ' ', src[i:j])); i = j
        elif src[i] in '"\'':
            q, j = src[i], i + 1
            while j < n and src[j] != q:
                j += 2 if src[j] == '\\' else 1
            out.append(' ' * (j + 1 - i)); i = j + 1
        else:
            out.append(src[i]); i += 1
    return ''.join(out)


def items(t):
    """(owner, start, end) of each top-level braced item."""
    res, depth, start, hstart = [], 0, None, 0
    for i, c in enumerate(t):
        if c == '{':
            if depth == 0:
                start = i
                head = t[hstart:i]
                m = re.search(r'\bstruct\s+([A-Za-z_]\w*)\s*$', head) or \
                    re.search(r'\b([A-Za-z_]\w*)::~?[A-Za-z_]\w*\s*\(', head) or \
                    re.search(r'\b([A-Za-z_]\w*)\s*\([^()]*(?:\([^()]*\)[^()]*)*\)\s*(?:const\s*)?(?::[^{]*)?$', head, re.S)
                owner = m.group(1) if m else None
            depth += 1
        elif c == '}':
            depth -= 1
            if depth == 0:
                res.append((owner, start, i + 1))
                hstart = i + 1
        elif c == ';' and depth == 0:
            hstart = i + 1
    return res


def occurrences(t):
    """(offset, name, owner) of every numbered name; owner `file` outside any item."""
    its = items(t)
    out, at = [], 0
    def outside(lo, hi):
        res = []
        for m in ZNAME.finditer(t, lo, hi):
            a = t.rfind('\n', 0, m.start()) + 1
            line = t[a:t.find('\n', m.start())]
            # a parameter in a routine's header or prototype is the routine's
            h = re.match(r'\s*(?:[\w:<>&*]+\s+)*?(?:([A-Za-z_]\w*)::)?([A-Za-z_]\w*)\s*\(', line)
            res.append((m.start(), m.group(), (h.group(1) or h.group(2)) if h and h.start(2) < m.start() - a else 'file'))
        return res
    for owner, a, b in its:
        out += outside(at, a)
        at = b
    out += outside(at, len(t))
    for owner, a, b in its:
        body = t[a:b]
        bound = {m.group(2): m.group(1) for m in
                 re.finditer(r'&\s*([A-Za-z_]\w*)\s*=\s*([A-Za-z_]\w*)::super\.back\(\)->\1\b', body)}
        bound = {v: k for k, v in bound.items()}
        for m in ZNAME.finditer(body):
            o = a + m.start()
            w = m.group()
            pre = t[max(0, o - 40):o]
            mm = re.search(r'([A-Za-z_]\w*)::super\.back\(\)->\s*$', pre)
            if mm:
                own = mm.group(1)
            elif w in bound:
                own = bound[w]
            else:
                own = owner
            out.append((o, w, own))
    return out


def main():
    args = sys.argv[1:]
    if args[0] == '-m':
        mapping = {}
        for line in open(args[1]):
            line = line.strip()
            if line and not line.startswith('#'):
                own, pair = line.split(':')
                old, new = pair.split('=')
                mapping[(own, old)] = new
        path = args[2]
        s = open(path).read()
        occ = occurrences(strip(s))
        missing = sorted({(own, w) for o, w, own in occ if (own, w) not in mapping})
        if missing:
            sys.exit('no new name for: %s' % missing)
        for o, w, own in sorted(occ, reverse=True):
            s = s[:o] + mapping[(own, w)] + s[o + len(w):]
        open(path, 'w').write(s)
        return
    t = strip(open(args[0]).read())
    count = {}
    for o, w, own in occurrences(t):
        count[(own, w)] = count.get((own, w), 0) + 1
    for (own, w), n in sorted(count.items(), key=lambda kv: (str(kv[0][0]), kv[0][1])):
        print('%-22s %-12s %3d' % (own, w, n))


main()
