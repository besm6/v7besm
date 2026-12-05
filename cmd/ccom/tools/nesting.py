#!/usr/bin/env python3
"""Nested routines of one of the compiler's own units, and what they reach.

    nesting.py UNIT.p2c UNIT.s          the tree, with up-level references
    nesting.py -m UNIT.p2c UNIT.s       only the routines that can move to file scope as they are
    nesting.py -w UNIT.p2c UNIT.s       what holds back those that reach no frame but cannot

UNIT.p2c is `unit.sh <unit>`'s output and UNIT.s what b6ccom made of it.  A
routine at level K enters through c$K and reaches the frames around it only
through registers 2..K-1, so an instruction naming one of those is an up-level
reference; the routines pair with the entries in the order they close.

A routine can move when nothing in its subtree reaches a frame outside the
subtree, and every name the subtree uses that is declared inside an enclosing
routine (a routine, a variable, a type, a constant) is itself movable.
"""
import re
import sys


def strip(src):
    """Blank out comments, strings and character constants, keeping offsets."""
    out, i, n = [], 0, len(src)
    while i < n:
        if src.startswith('//', i):
            j = src.find('\n', i)
            j = n if j < 0 else j
            out.append(' ' * (j - i))
            i = j
        elif src.startswith('/*', i):
            j = src.find('*/', i + 2) + 2
            out.append(re.sub(r'[^\n]', ' ', src[i:j]))
            i = j
        elif src[i] in '"\'':
            q, j = src[i], i + 1
            while j < n and src[j] != q:
                j += 2 if src[j] == '\\' else 1
            out.append(' ' * (j + 1 - i))
            i = j + 1
        else:
            out.append(src[i])
            i += 1
    return ''.join(out)


HDR = re.compile(r'(?m)^(?:static |extern )?[A-Za-z_][\w\s\*]*?\b([A-Za-z_]\w*)\s*\(([^;{}]*)\)\s*\{')
WORD = re.compile(r'[A-Za-z_]\w*')


def routines(src):
    heads = {m.start(): m for m in HDR.finditer(src)}
    depth, stack, done = 0, [], []
    for i, c in enumerate(src):
        if i in heads and (not stack or depth == stack[-1]['depth'] + 1):
            m = heads[i]
            stack.append({'name': m.group(1), 'depth': depth, 'level': len(stack) + 2,
                          'parent': stack[-1] if stack else None, 'start': m.start(),
                          'body': m.end(), 'kids': []})
            if stack[-2:-1]:
                stack[-2]['kids'].append(stack[-1])
        if c == '{':
            depth += 1
        elif c == '}':
            depth -= 1
            if stack and depth == stack[-1]['depth']:
                r = stack.pop()
                r['end'] = i + 1
                done.append(r)
    return done


def own_text(src, r):
    """The routine's text without its nested routines'."""
    parts, at = [], r['start']
    for k in sorted(r['kids'], key=lambda k: k['start']):
        parts.append(src[at:k['start']])
        at = k['end']
    parts.append(src[at:r['end']])
    return ''.join(parts)


def declared(src, r):
    """Names declared in a routine's own text: parameters, locals, types, routines."""
    names = {k['name'] for k in r['kids']}
    head = src[r['start']:r['body']]
    params = head[head.index('(') + 1:head.rindex(')')]
    for p in params.split(','):
        w = WORD.findall(p)
        if w:
            names.add(w[-1])
    text = own_text(src, r)[r['body'] - r['start']:]
    for line in text.split(';'):
        line = re.sub(r'\[[^]]*\]|=.*', '', line, flags=re.S).strip()
        m = re.match(r'(?:typedef\s+)?(?:(?:struct|union|enum)\s*\{[^}]*\}|[A-Za-z_]\w*)'
                     r'(?:\s+[A-Za-z_]\w*)*?[\s\*]+([A-Za-z_]\w*(?:\s*,\s*\**\s*[A-Za-z_]\w*)*)\s*$',
                     line, flags=re.S)
        if m and not re.match(r'(return|goto|if|while|for|do|switch|case|else)\b', line):
            names.update(WORD.findall(m.group(1)))
        if line.startswith('enum') or 'enum' in line.split('{')[0]:
            body = line[line.find('{') + 1:]
            names.update(WORD.findall(re.sub(r'=\s*[^,}]*', '', body)))
    return names


def main():
    args = sys.argv[1:]
    why = args[:1] == ['-w']
    movable_only = args[:1] in (['-m'], ['-w'])
    if movable_only:
        args = args[1:]
    src = strip(open(args[0]).read())
    asm = open(args[1]).read().split('\n')
    rs = routines(src)
    entries = [k for k, l in enumerate(asm) if re.match(r'\s*13 vjm c\$z?[2-5]$', l)]
    if len(entries) != len(rs):
        sys.exit(f'{len(rs)} routines but {len(entries)} entries')
    for idx, r in enumerate(rs):
        end = entries[idx + 1] if idx + 1 < len(entries) else len(asm)
        r['up'] = {}
        for l in asm[entries[idx] + 2:end]:
            m = re.match(r'\s*(\d+) \w+\s*(\S*)', l)
            if m and 2 <= int(m.group(1)) < r['level']:
                r['up'].setdefault(int(m.group(1)), set()).add(m.group(2))
    nested = [r for r in rs if r['parent']]
    if not movable_only:
        for r in sorted(nested, key=lambda r: r['start']):
            n = sum(len(v) for v in r['up'].values())
            refs = sum(1 for k in range(entries[rs.index(r)] + 2,
                                        entries[rs.index(r) + 1] if rs.index(r) + 1 < len(rs) else len(asm))
                       if re.match(r'\s*(\d+) ', asm[k]) and 2 <= int(asm[k].split()[0]) < r['level'])
            print(f"{'  ' * (r['level'] - 3)}L{r['level']} {r['name']:22s} in {r['parent']['name']:14s}"
                  f" {refs:4d} refs, {n:3d} outer slots")
        return
    # Names each enclosing routine declares, and who declares them.
    owner = {}
    for r in rs:
        if r['kids']:
            for name in declared(src, r):
                owner.setdefault(name, []).append(r)

    def subtree(r):
        yield r
        for k in r['kids']:
            yield from subtree(k)

    def reaches_out(r):
        for s in subtree(r):
            if any(reg < r['level'] for reg in s['up']):
                return True
        return False

    def outer_names(r):
        # A member's name after -> or . is not a use of a variable.
        used = set(WORD.findall(re.sub(r'(->|\.)\s*[A-Za-z_]\w*', ' ', src[r['start']:r['end']])))
        inside = set()
        for s in subtree(r):
            inside |= declared(src, s) | {s['name']}
        out = set()
        p = r['parent']
        while p:
            for name in used - inside:
                if name in declared(src, p):
                    out.add(name)
            p = p['parent']
        return out

    byname = {r['name']: r for r in nested}
    cand = {r['name'] for r in nested if not reaches_out(r)}
    deps = {n: outer_names(byname[n]) for n in cand}
    first = set(cand)
    changed = True
    while changed:
        changed = False
        for n in sorted(cand):
            bad = [d for d in deps[n] if d not in cand]
            if bad:
                cand.discard(n)
                changed = True
    if why:
        for r in sorted(nested, key=lambda r: r['start']):
            if r['name'] in first and r['name'] not in cand:
                print(f"{r['name']:22s} held by {sorted(d for d in deps[r['name']] if d not in cand)}")
        return
    for r in sorted(nested, key=lambda r: r['start']):
        if r['name'] in cand and r['parent']['name'] not in cand:
            print(f"L{r['level']} {r['name']:22s} in {r['parent']['name']:14s} uses {sorted(deps[r['name']])}")


if __name__ == '__main__':
    main()
