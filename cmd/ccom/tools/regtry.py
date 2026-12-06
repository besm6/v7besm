#!/usr/bin/env python3
"""Where a register pointer saves code in the compiler's own units.

    regtry.py [--write] [--locals] unit...

For each formal of each routine of a unit, in order, tries `register' in
front of it, compiles the unit with b6ccom and keeps the change if the unit's
text shrank.  A formal that cannot be one (not a pointer to a struct, its
address taken) fails to compile and is skipped.  With --locals it tries each
local pointer instead: the declaration goes, and the body is wrapped in
`{ register T *name = NULL; ... }'.  Prints what each kept change saved;
--write leaves the kept changes in the unit's .p2c.
"""
import os, re, subprocess, sys, tempfile

here = os.path.dirname(os.path.abspath(__file__))
src = os.path.dirname(here)
build = os.path.join(src, '..', '..', 'build', 'cmd')
tmp = tempfile.mkdtemp()

def size(unit, text):
    """Words of text of unit with this source, or None if it does not compile."""
    path = os.path.join(src, unit + '.p2c')
    saved = open(path).read()
    try:
        open(path, 'w').write(text)
        glued = subprocess.run(['sh', os.path.join(src, 'unit.sh'), unit],
                               capture_output=True, text=True).stdout
    finally:
        open(path, 'w').write(saved)
    open(os.path.join(tmp, 'u.p2c'), 'w').write(glued)
    r = subprocess.run([os.path.join(build, 'ccom', 'b6ccom'),
                        os.path.join(tmp, 'u.p2c'), os.path.join(tmp, 'u.s')],
                       capture_output=True, text=True)
    if r.returncode or 'Error' in r.stdout + r.stderr:
        return None
    subprocess.run([os.path.join(build, 'as', 'b6as'), os.path.join(tmp, 'u.s'),
                    '-o', os.path.join(tmp, 'u.o')], check=True)
    out = subprocess.run([os.path.join(build, 'size', 'b6size'), '-w',
                          os.path.join(tmp, 'u.o')],
                         capture_output=True, text=True).stdout
    return int(out.splitlines()[-1].split()[1])

# A routine definition at column 0: its parameter list, up to ') {'.
header = re.compile(r'^(?:static |extern )?[A-Za-z_][\w \*]*?\b(\w+)\(([^;{}()]*)\)\s*\{',
                    re.M)

def formals(text):
    """(routine, offset of a formal, the formal) for every formal."""
    for m in header.finditer(text):
        start = m.start(2)
        for p in m.group(2).split(','):
            lead = len(p) - len(p.lstrip())
            if p.strip() and p.strip() != 'void' and not p.strip().startswith('register'):
                yield m.group(1), start + lead, p.strip()
            start += len(p) + 1

PTRS = {'eptr', 'irptr', 'oiptr', 'sigptr', 'inptr', 'pextf'}

def skip(text, i):
    """Past a comment or literal starting at i, else i."""
    if text.startswith('//', i):
        return text.index('\n', i)
    if text.startswith('/*', i):
        return text.index('*/', i) + 2
    if text[i] in '\'"':
        j = i + 1
        while text[j] != text[i]:
            j += 2 if text[j] == '\\' else 1
        return j + 1
    return i

def bodyEnd(text, i):
    """The offset of the '}' closing the '{' at i."""
    depth = 0
    while True:
        j = skip(text, i)
        if j != i:
            i = j
            continue
        if text[i] == '{':
            depth += 1
        elif text[i] == '}':
            depth -= 1
            if depth == 0:
                return i
        i += 1

def localTrial(text):
    """Trial sources, one per local pointer: (routine, name, text)."""
    for m in header.finditer(text):
        open_ = m.end() - 1
        line = text.index('\n', open_) + 1
        while True:                  # the declarations, at column 0
            end = text.index('\n', line)
            decl = text[line:end]
            if not decl or decl[0] in ' /}' or not decl.rstrip().endswith(';'):
                break
            dm = re.match(r'(\w+)\s+(.*);\s*$', decl)
            if dm and dm.group(1) not in ('const', 'static', 'register'):
                typ, names = dm.group(1), [n.strip() for n in dm.group(2).split(',')]
                for k, n in enumerate(names):
                    star = n.startswith('*')
                    name = n.lstrip('* ')
                    if not re.fullmatch(r'\w+', name) or not (star or typ in PTRS):
                        continue
                    rest = names[:k] + names[k+1:]
                    newdecl = (f'{typ} {", ".join(rest)};\n' if rest else '')
                    close = bodyEnd(text, open_)
                    reg = f'    {{ register {typ} {"*" if star else ""}{name} = NULL;\n'
                    body = text[end + 1:close]
                    yield m.group(1), name, (text[:line] + newdecl + text[end+1:end+1] +
                        decls_after(text, end + 1, close, reg))
            line = end + 1

def decls_after(text, start, close, reg):
    """The rest of the routine from start: the remaining declarations, then
    reg opening a block round the statements, closed before close."""
    line = start
    while True:
        end = text.index('\n', line)
        decl = text[line:end]
        if not decl or decl[0] in ' /}' or not decl.rstrip().endswith(';'):
            break
        line = end + 1
    return text[start:line] + reg + text[line:close] + '    }\n' + text[close:]

def main():
    args = sys.argv[1:]
    write = '--write' in args
    locals_ = '--locals' in args
    for unit in [a for a in args if not a.startswith('--')]:
        text = open(os.path.join(src, unit + '.p2c')).read()
        base = size(unit, text)
        print(f'{unit}: {base}')
        if locals_:
            done = set()
            while True:
                for rout, name, trial in localTrial(text):
                    if (rout, name) in done:
                        continue
                    done.add((rout, name))
                    n = size(unit, trial)
                    if n is not None and n < base:
                        print(f'  {rout} {name}: {n - base}')
                        text, base = trial, n
                        break
                else:
                    break
            print(f'{unit}: {base}')
            if write:
                open(os.path.join(src, unit + '.p2c'), 'w').write(text)
            continue
        shift = 0
        for rout, off, p in list(formals(text)):
            off += shift
            trial = text[:off] + 'register ' + text[off:]
            n = size(unit, trial)
            if n is not None and n < base:
                print(f'  {rout}({p}): {n - base}')
                text, base, shift = trial, n, shift + len('register ')
        print(f'{unit}: {base}')
        if write:
            open(os.path.join(src, unit + '.p2c'), 'w').write(text)

main()
