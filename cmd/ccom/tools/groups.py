#!/usr/bin/env python3
"""Who calls whom among one unit's file-scope routines, to choose a group to split off.

    groups.py UNIT.p2c [ROUTINE ...]

With no routines: each file-scope routine, its line count, and the routines of
the unit it calls.  With routines: for that group, the routines outside it that
call into it (its entry points), what it calls outside itself, and the
file-scope variables of the unit it uses, with how often the rest uses them.
"""
import importlib.util
import os
import re
import sys

spec = importlib.util.spec_from_file_location(
    'nesting', os.path.join(os.path.dirname(os.path.abspath(__file__)), 'nesting.py'))
nesting = importlib.util.module_from_spec(spec)
spec.loader.exec_module(nesting)


def words(text):
    return set(nesting.WORD.findall(re.sub(r'(->|\.)\s*[A-Za-z_]\w*', ' ', text)))


def main():
    path, group = sys.argv[1], set(sys.argv[2:])
    t = nesting.strip(open(path).read())
    top = [r for r in nesting.routines(t) if r['parent'] is None]
    names = {r['name'] for r in top}
    uses = {r['name']: words(t[r['start']:r['end']]) - {r['name']} for r in top}
    # File scope outside every routine: its declarations.
    outside, at = [], 0
    for r in sorted(top, key=lambda r: r['start']):
        outside.append(t[at:r['start']])
        at = r['end']
    outside.append(t[at:])
    glob = set()
    for chunk in outside:
        for line in chunk.split(';'):
            line = re.sub(r'\[[^]]*\]|=.*', '', line, flags=re.S).strip()
            if line.startswith(('typedef', 'const', '#')) or '(' in line:
                continue
            m = re.match(r'(?:static\s+|extern\s+)?[A-Za-z_]\w*[\s\*]+([\w\s,\*]+)$', line, flags=re.S)
            if m:
                glob.update(nesting.WORD.findall(m.group(1)))
    lines = {r['name']: t.count('\n', r['start'], r['end']) + 1 for r in top}
    if not group:
        for r in sorted(top, key=lambda r: r['start']):
            print('%-22s %4d  %s' % (r['name'], lines[r['name']], ' '.join(sorted(uses[r['name']] & names))))
        return
    entries = {}
    for n in names - group:
        for g in uses[n] & group:
            entries.setdefault(g, []).append(n)
    print('lines', sum(lines[g] for g in group))
    print('entries:')
    for g in sorted(entries):
        print('   %-20s from %s' % (g, ' '.join(sorted(entries[g]))))
    calls = set().union(*(uses[g] for g in group)) & (names - group)
    print('calls outside:', ' '.join(sorted(calls)))
    used = set().union(*(uses[g] for g in group)) & glob
    rest = set().union(*(uses[n] for n in names - group))
    print('variables only the group uses:', ' '.join(sorted(used - rest)))
    print('variables shared with the rest:', ' '.join(sorted(used & rest)))


main()
