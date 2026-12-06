#!/usr/bin/env python3
"""Pin a pointer for a whole routine: wraps its statements in
`{ register TYPE *VAR = NAME; ... }' and reads NAME-> as VAR->.

    pinwrap.py unit routine NAME TYPE VAR

Only right where NAME itself is not assigned in the routine, nor by anything
it calls: check that first (regtry.py measures, it does not check).
"""
import re, sys

unit, rout, name, typ, var = sys.argv[1:]
path = f'{sys.path[0]}/../{unit}.p2c'
s = open(path).read()
m = re.search(r'^(?:static |extern )?[A-Za-z_][\w \*]*?\b%s\([^;{}()]*\)\s*\{[^\n]*\n' % rout,
              s, re.M)
end = s.index('} /* %s */' % rout, m.end())
i = m.end()
while s[i] not in ' }':                 # the declarations, at column 0
    i = s.index('\n', i) + 1
body = s[i:end]
if re.search(r'\b%s\s*=[^=]' % re.escape(name), body):
    sys.exit(f'{name} is assigned in {rout}')
body = re.sub(r'\b%s->' % re.escape(name), var + '->', body)
body = ''.join('    ' + l if l.strip() else l for l in body.splitlines(True))
s = s[:i] + f'    {{ register {typ} *{var} = {name};\n' + body + '    }\n' + s[end:]
open(path, 'w').write(s)
