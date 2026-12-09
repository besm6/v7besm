#!/usr/bin/env python3
"""Rewrites P2C's bracketed sets, [a, b, c:d], as C expressions, in place.

    sets.py file.p2c ...        DRY=1 prints what it would do

Bit n of a set is E48 >> n, the word's n-th bit from the top: each element
becomes that shift, [a, b] (E48>>a | E48>>b), and a range [a:b] the shifts the
parser computes for it, (all1 >> a ^ all1 >> 1 >> b); a set over several lines
keeps its line breaks.  A set
is a bracket where an expression may start: after an operator, '(', ',', '=',
or `return', and not followed by `=', which makes it a designator.
Comments, strings and character constants are left alone.
"""
import os
import re
import sys


def mask(text):
    """Comments, strings and character constants blanked, offsets kept."""
    s = re.sub(r'/\*.*?\*/', lambda m: re.sub(r'[^\n]', ' ', m.group(0)), text, flags=re.S)
    s = re.sub(r'//[^\n]*', lambda m: ' ' * len(m.group(0)), s)
    s = re.sub(r'"(\\.|[^"\\\n])*"', lambda m: ' ' * len(m.group(0)), s)
    s = re.sub(r"'(\\.|[^'\\\n])*'", lambda m: ' ' * len(m.group(0)), s)
    return s


def number(e):
    e = e.strip()
    if re.fullmatch(r'0[xX][0-9a-fA-F]+[uU]?', e):
        return int(e.rstrip('uU'), 16)
    if re.fullmatch(r'0[0-7]*[uU]?', e):
        return int(e.rstrip('uU') or '0', 8)
    if re.fullmatch(r'[1-9]\d*[uU]?', e):
        return int(e.rstrip('uU'))
    return None


def split(inner):
    """The elements, each with the white space that followed its comma."""
    parts, cur, depth = [], '', 0
    for c in inner:
        if c == ',' and depth == 0:
            parts.append(cur)
            cur = ''
            continue
        depth += c == '('
        depth -= c == ')'
        cur += c
    parts.append(cur)
    out = []
    for i, p in enumerate(parts):
        lead = re.match(r'\s*', p).group(0) if i else ''
        out.append((lead, p.strip()))
    return out


def convert(inner):
    if not inner.strip():
        return '0'
    terms = []                      # (white space before it, text)
    for lead, e in split(inner):
        r = re.split(r'\s*(?::|\.\.)\s*', e)
        if len(r) == 2:
            terms.append((lead, '(all1 >> %s ^ all1 >> 1 >> %s)' % tuple(r)))
        elif re.fullmatch(r'\w+', e):
            terms.append((lead, 'E48>>' + e))
        else:
            terms.append((lead, 'E48>>(' + e + ')'))
    if len(terms) == 1 and terms[0][1].startswith('('):
        return terms[0][1]
    text = terms[0][1]
    for lead, t in terms[1:]:
        text += ' |' + (lead if '\n' in lead else ' ') + t
    return '(' + text + ')'


def rewrite(path):
    text = open(path).read()
    s = mask(text)
    out = []
    pos = 0
    n = 0
    for m in re.finditer(r'\[', s):
        j = m.start() - 1
        while j >= 0 and s[j] in ' \t\n':
            j -= 1
        if j >= 0 and (s[j].isalnum() or s[j] in '_])'):
            w = re.search(r'(\w+)$', s[:j + 1])
            if not (w and w.group(1) == 'return'):
                continue
        end = s.index(']', m.start())
        k = end + 1
        while k < len(s) and s[k] in ' \t\n':
            k += 1
        if s[k] == '=' and s[k + 1] != '=':
            continue                # a designator, [i]=v, not a set
        inner = text[m.start() + 1:end]
        if '[' in s[m.start() + 1:end]:
            raise ValueError('%s: nested bracket at %d' % (path, m.start()))
        repl = convert(inner)
        if os.environ.get('DRY'):
            print('%s:%d: [%s] -> %s' % (path, text.count('\n', 0, m.start()) + 1, inner, repl))
        out.append(text[pos:m.start()])
        out.append(repl)
        pos = end + 1
        n += 1
    out.append(text[pos:])
    if not os.environ.get('DRY'):
        open(path, 'w').write(''.join(out))
    return n


def main():
    for f in sys.argv[1:]:
        print(f, rewrite(f))


if __name__ == '__main__':
    main()
