#!/usr/bin/env python3
"""Stack frames of a program compiled by b6ccom, and its recursive cycles.

    frames.py file.s

A frame is the locals, the seven registers the entry saves and the words of
the arguments' places below them.  Forward calls go through .S names, which
are resolved here.  Expression temporaries and calls through pointers are not
counted.
"""
import re
import sys

sys.setrecursionlimit(10000)
text = open(sys.argv[1]).read().split('\n')
equ = dict(re.findall(r'(?m)^(\.S\d+) = (\S+)$', '\n'.join(text)))
frames, calls = {}, {}


def routine(name):
    """The label of an address that is a routine's first word, or None."""
    m = re.match(r'\.L([0-7]+)(?:\+(\d+))?$', name)
    if not m:
        return None
    label = '.L%o' % (int(m[1], 8) + int(m[2] or 0))
    return label if label + ':' in labels else None


labels = set(line for line in text if line.startswith('.L'))
cur = None
wait = False
for line in text:
    m = re.match(r'(\.L\d+):', line)
    if m:
        cur = m[1]
        calls[cur] = set()
        frames[cur] = 0
        continue
    m = re.match(r' *(?:13 vjm|uj) (\S+)', line)
    if m and cur:
        callee = routine(equ.get(m[1], m[1]))
        if callee and ('vjm' in line or callee != cur):
            calls[cur].add(callee)
    if re.match(r' *13 vjm c\$z?[2-5]$', line):
        wait = True
    elif wait:
        m = re.match(r' *15 utm ?(\d*)', line)
        frames[cur] = int(m[1] or 0) + 8
        wait = False

# Tarjan's strongly connected components.
index, low, stack, comps = {}, {}, [], []


def visit(v):
    index[v] = low[v] = len(index)
    stack.append(v)
    for w in calls[v]:
        if w not in calls:
            continue
        if w not in index:
            visit(w)
            low[v] = min(low[v], low[w])
        elif w in stack:
            low[v] = min(low[v], index[w])
    if low[v] == index[v]:
        c = []
        while True:
            w = stack.pop()
            c.append(w)
            if w == v:
                break
        comps.append(c)


for v in calls:
    if v not in index:
        visit(v)
print('largest frames:', *sorted(frames.values(), reverse=True)[:8])
for c in comps:
    if len(c) > 1 or c[0] in calls[c[0]]:
        print(len(c), 'routines call each other:', sum(frames[v] for v in c), 'words;',
              *(f'{v}:{frames[v]}' for v in sorted(c, key=lambda v: -frames[v])[:12]))
