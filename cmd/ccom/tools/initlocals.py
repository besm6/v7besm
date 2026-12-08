#!/usr/bin/env python3
"""Move the assignments that open a routine body into its declarations.

    initlocals.py [-n] unit.p2c ...      -n: report only, change nothing

An automatic variable's initializer is an assignment made at the entry, in the
order the declarations are written, and costs the IR no LINE record of its own
(README, "Initialized locals").  So the run of plain `name = expr;` statements
that opens a body becomes initializers where nothing can tell the difference:

  - name is a local of that routine, declared with no initializer, alone or in
    a list, of one word (a pointer, or a type in ONEWORD), not an array;
  - expr calls nothing, assigns nothing and steps nothing, and names no local
    of the routine but one already moved;
  - initializers run in declaration order, so each one moved must stand later
    in the declarations than the one moved before it.

The run stops at the first statement that does not qualify.  Comments and
lines between the declarations and the run stop it too.
"""
import re
import sys

IDENT = re.compile(r'[A-Za-z_$][A-Za-z0-9_$]*')
# A declaration line of the P2C style: at column 0, a type, then declarators.
DECL = re.compile(r'^(?!return\b|if\b|for\b|while\b|switch\b|do\b|else\b)'
                  r'((?:register\s+|static\s+|unsigned\s+)*[A-Za-z_][\w]*'
                  r'(?:\s+[A-Za-z_]\w*)?)\s+([^;(){}]*);\s*(//.*)?$')
ASSIGN = re.compile(r'^(\s+)([A-Za-z_]\w*)\s*=\s*([^=].*);\s*$')


def declarators(text):
    """Split `a, *b, c[3]' at top-level commas."""
    out, depth, cur = [], 0, ''
    for ch in text:
        if ch in '([':
            depth += 1
        elif ch in ')]':
            depth -= 1
        if ch == ',' and depth == 0:
            out.append(cur)
            cur = ''
        else:
            cur += ch
    out.append(cur)
    return out


def declName(d):
    m = IDENT.search(d.replace('*', ' '))
    return m.group(0) if m else None


# Types of one word, which an initializer may have; a pointer always is one.
ONEWORD = {'int', 'unsigned', 'char', 'kind', 'symbol', 'operator', 'word',
           'irptr', 'eptr', 'tptr', 'sigptr', 'oiptr', 'pextf'}


def plain(expr):
    """No call or cast, no assignment, step or conditional."""
    bare = re.sub(r"'(\\.|[^'])*'|\"(\\.|[^\"])*\"", "''", expr)
    if re.search(r'[(?]|\+\+|--', bare):
        return False
    return not re.search(r'(^|[^=!<>])=($|[^=])', bare)


def process(lines):
    """Rewrite one unit's lines; returns (lines, moves)."""
    moves = 0
    i = 0
    n = len(lines)
    while i < n:
        # A routine definition opens with `... name(...) {' ending a line.
        if not re.search(r'\)\s*\{\s*(/\*.*\*/)?\s*$', lines[i]) or \
                lines[i].startswith((' ', '\t')):
            i += 1
            continue
        j = i + 1
        decls = []                      # (line index, [declarators])
        while j < n:
            m = DECL.match(lines[j])
            if not m:
                break
            decls.append((j, m.group(1), declarators(m.group(2)), m.group(3)))
            j += 1
        if not decls:
            i += 1
            continue
        # the routine's locals: name -> (decl index, declarator index)
        local = {}
        order = []
        for k, (_, _, ds, _) in enumerate(decls):
            for q, dd in enumerate(ds):
                nm = declName(dd)
                if nm:
                    local[nm] = (k, q)
                    order.append(nm)
        moved = []
        last = -1
        while j < n:
            m = ASSIGN.match(lines[j])
            if not m:
                break
            name, expr = m.group(2), m.group(3)
            if name not in local:
                break
            k, q = local[name]
            dd = decls[k][2][q]
            if '=' in dd or '[' in dd or name in moved:
                break
            base = decls[k][1].split()[-1]
            if '*' not in dd and base not in ONEWORD:
                break
            if not plain(expr):
                break
            used = set(IDENT.findall(re.sub(r"'(\\.|[^'])*'|\"(\\.|[^\"])*\"", '', expr)))
            if any(u in local and u not in moved for u in used):
                break
            pos = order.index(name)
            if pos <= last:
                break
            last = pos
            decls[k][2][q] = dd.rstrip() + '  =  ' + expr.strip()
            moved.append(name)
            lines[j] = None
            moves += 1
            j += 1
        for (li, ty, ds, cm) in decls:
            new = ty + ' ' + ','.join(ds) + ';' + ('  ' + cm if cm else '')
            if new.replace(' ', '') != lines[li].replace(' ', ''):
                lines[li] = new
        i = j
    return [l for l in lines if l is not None], moves


def main():
    args = sys.argv[1:]
    dry = args and args[0] == '-n'
    if dry:
        args = args[1:]
    total = 0
    for path in args:
        with open(path) as f:
            lines = f.read().split('\n')
        out, moves = process(lines)
        total += moves
        print('%s: %d' % (path, moves))
        if moves and not dry:
            with open(path, 'w') as f:
                f.write('\n'.join(out))
    print('total: %d' % total)


if __name__ == '__main__':
    main()
