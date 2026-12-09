#!/usr/bin/env python3
"""How many labels ccom's text would need if each code address it names were a
label of its own, against how many symbols the file has now.

    labels.py file.s ...

For each file: `targets', the distinct code addresses the text names, as
.L<routine>+n or .L<routine> -- each would be a label; `symbols', the distinct
names it has now (labels it defines, .Lr/.Ls/.Lglob/.Lpool/.Lbool, .S equates,
externals and exported names), which b6as enters in its table too; and their
sum less the routine labels, which the targets already count.  The native as
holds 921 symbols, b6as 1,843 (cmd/as/as.h, STSIZE).
"""
import re
import sys

CODE = re.compile(r'\.L([0-7]{5})(?:\+(\d+))?\b')
NAME = re.compile(r'(?<![\w.$])([A-Za-z_.$][\w.$]*)')
OPS = None


def symbols(text):
    names = set()
    for line in text.split('\n'):
        s = line.split('#', 1)[0] if not line.lstrip().startswith('.ascii') else ''
        s = s.strip()
        if not s:
            continue
        m = re.match(r'^([A-Za-z_.$][\w.$]*)\s*(:|=)', s)
        if m:
            names.add(m.group(1))
            s = s[m.end():]
        else:
            # an instruction or directive: drop the register field and mnemonic
            s = re.sub(r'^\d*\s*\S+', '', s)
        for n in NAME.findall(s):
            names.add(n)
    return names


def main():
    tot = 0
    print('%-28s %8s %8s %8s %8s' % ('file', 'targets', 'routines', 'symbols', 'after'))
    for f in sys.argv[1:]:
        text = open(f).read()
        targets = set(CODE.findall(text))
        routines = set(re.findall(r'^\.L([0-7]{5}):', text, re.M))
        syms = symbols(text)
        after = len(syms - {'.L' + r for r in routines}) + len(targets | {(r, '') for r in routines})
        print('%-28s %8d %8d %8d %8d' % (f.split('/')[-1], len(targets), len(routines), len(syms), after))
        tot = max(tot, after)
    print('largest after:', tot)


if __name__ == '__main__':
    main()
