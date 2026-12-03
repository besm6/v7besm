#!/usr/bin/env python3
"""Code size of each `char *' operation in the two formats.

    codesize.py <flat b6ccom> <fat b6ccom> <b6as> <b6size>

The flat one is built from commit 8fa40dd, the last with byte indexes and the
C ABI.  Each operation is compiled 40 times in a row, so alignment after calls
is in the figures: words, average.  P2C's flat load and store go through the
generic packed-field helpers, with two instructions of set-up; `flat+' is the
same text with those calls replaced by calls of dedicated helpers, and with
`yta 64' for the call that ends a multiplication by 6.  `uses' is
how often the operation occurs in the Unix sources under cmd/, counted in
b6cc's output; the last lines weigh the words with it.
"""
import re
import subprocess
import sys
import tempfile

flat, fat, b6as, b6size = sys.argv[1:]
PRE = '''char *p, *q; int c, n; int *ip; typedef __packed char line[20]; line buf;
void f() <: %s :>
void main() <: :>
'''
OPS = [  # name, statement, what it is compared with, uses
    ('load   c = *p', 'c = *p;', 'c = n;', 2468),
    ('store  *p = c', '*p = c;', None, 1189),
    ('++p', '++p;', None, 1541),
    ('--p', '--p;', None, 216),
    ('p + n', 'q = p + n;', 'q = p;', 2035),
    ('p - q', 'n = p - q;', 'n = c;', 119),
    ('p < q', 'n = p < q;', 'n = c;', 242),
    ('null test', 'if (p) n = 1;', 'if (c) n = 1;', 699),
    ('array, string', 'p = buf;', 'n = c;', 5177),
    ('*p++ = *q++', '*p++ = *q++;', None, 0),
]
tmp = tempfile.mkdtemp()


def words(cc, stmt, dedicated=False):
    open(tmp + '/o.in', 'w').write(PRE % ('\n'.join([stmt] * 40)))
    subprocess.run([cc, tmp + '/o.in', tmp + '/o.s'], check=True, capture_output=True)
    if dedicated:
        t = open(tmp + '/o.s').read()
        t = re.sub(r' 14 vtm\n 11 vtm c\$08\n', '', t)
        t = t.replace(' 13 vjm c$mi', '    yta 64')
        open(tmp + '/o.s', 'w').write(t)
    subprocess.run([b6as, tmp + '/o.s', '-o', tmp + '/o.o'], check=True)
    out = subprocess.run([b6size, '-w', tmp + '/o.o'], check=True, capture_output=True,
                         text=True).stdout.split('\n')[1].split()
    return int(out[1])


tot = [0, 0, 0]
print(f'{"":15} {"fat":>6} {"flat":>6} {"flat+":>6} {"uses":>6}   (words, a plain store or move excluded)')
for name, stmt, ref, uses in OPS:
    row = []
    for k, (cc, ded) in enumerate(((fat, False), (flat, False), (flat, True))):
        empty = words(cc, '')
        w = words(cc, stmt, ded) - empty
        if ref:
            w -= words(cc, ref) - empty
        row.append(w / 40)
        tot[k] += w / 40 * uses
    print(f'{name:15} {row[0]:6.2f} {row[1]:6.2f} {row[2]:6.2f} {uses or "":>6}')
print(f'{"weighted, words":15} {tot[0]:6.0f} {tot[1]:6.0f} {tot[2]:6.0f}')
