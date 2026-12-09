#!/usr/bin/env python3
"""Prints an IR file as b6ccom -1 writes it, a record to a line.

    irdump.py file.ir

A record is a header word -- the kind in the bits from 42 up -- and then its
fields, each a word of six bytes, the high first.  There are no counts: the
fields are read as the reader reads them (README, "Two passes").  A type
prints as kind:psize[:bits][{its record}], an identifier as class:name, a tree
in parentheses, prefix.
"""
import sys

KINDS = """LINE TYPE ID END SETUP MODULE DECLS FLUSH STRING CALLSEEN EXTERN
ROUTINE ENDROUTINE INIT STMT ENDSTMT EXPR COND ELSE ENDIF WHILE ENDWHILE DO
DOBODY DOCOND FOR FORCOND ENDFOR JUMPOUT LABEL GOTO SWITCH DEFAULT CASE
ENDSWITCH BLOCK PIN ENDBLOCK RETURN ASMWORD ASMOP ENDASM NAMES LOCALS""".split()
CLASSES = "TYPEID ENUMID ROUTINEID VARID FIELDID REGID STATICID".split()
KINDNAMES = "void real scalar ptr array struct routine".split()
BUILTINS = [None, "bool", "int", "unsigned", "char", "void*", "flatmem", None,
            "unsigned short"]          # 7 says a record follows
SIXBIT = "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz_$"
# What each record carries: i an integer, w a raw word, t a type, d an
# identifier, e a tree, a an initializer's item; a repeat is n followed by the
# group in brackets.
FIELDS = {
    "LINE": "i", "END": "i n[d]", "SETUP": "i", "STRING": "n[w] i",
    "NAMES": "i n[w]", "CALLSEEN": "d", "EXTERN": "d",
    "ROUTINE": "d i i i n[d d]", "ENDROUTINE": "i d", "INIT": "d i i n[a]",
    "EXPR": "e", "COND": "e", "ENDIF": "i", "DOCOND": "e", "FOR": "e",
    "FORCOND": "e", "ENDFOR": "e", "JUMPOUT": "w", "LABEL": "i i",
    "GOTO": "i i", "SWITCH": "e", "CASE": "w", "ENDSWITCH": "t i",
    "PIN": "d e", "ENDBLOCK": "i", "RETURN": "e e", "ASMWORD": "i",
    "ASMOP": "i e i", "LOCALS": "i",
}
# ccom.cc's enum Operator, in its order: a node prints by its name.
OPS = """SHLEFT SHRIGHT SETAND SETXOR SETOR MUL IMULOP RDIVOP IDIVOP IMODOP
PLUSOP INTPLUS MINUSOP INTMINUS ANDOP OROP NEOP EQOP LTOP GEOP GTOP LEOP
CONDOP ALTERN INCROP DECROP ASSIGNOP RMWASSIGN GETELT GETVAR GETENUM GETFIELD
DEREF STKLVAL INDCALL PROCADDR ALNUM TOREAL TOINT TONAME NOTOP INEGOP RNEGOP
BITNEGOP STANDPROC ADDROF COMMAOP NOOP""".split()
GETVAR, GETENUM, GETFIELD, INDCALL, PROCADDR, ALNUM, STANDPROC = (
    OPS.index(n) for n in
    "GETVAR GETENUM GETFIELD INDCALL PROCADDR ALNUM STANDPROC".split())


def name(w):
    """A name word: right-aligned six-bit characters, zeros before."""
    s = ""
    w &= (1 << 48) - 1              # the word as it is, not as an integer
    while w:
        s = SIXBIT[w & 63] + s
        w >>= 6
    return s


def signed(w):
    """A word read as an integer of the machine; a word with bits above 41
    (a name, a set, a type) is shown as it is."""
    if w >> 41:
        return w
    return w - (1 << 41) if w >> 40 else w


class Reader:
    def __init__(self, words):
        self.words, self.pos = words, 0

    def raw(self):
        w = self.words[self.pos]
        self.pos += 1
        return w

    def int(self):
        return signed(self.raw() & ((1 << 41) - 1))

    def sig(self):
        return "[" + " ".join("%o:%s" % (self.raw(), self.type())
                              for _ in range(self.int())) + "]"

    def type(self):
        w = self.raw()
        code, bits, psize, pk = w & 0o77777, w >> 15 & 0o77, w >> 21 & 0o77777, w >> 44 & 7
        s = "%s:%d:%d" % (KINDNAMES[pk], psize, bits)
        if 1 <= code <= 8 and code != 7:
            return s + "=" + BUILTINS[code]
        if code != 7:
            return s
        kind = self.int()
        if kind == 4:                       # array
            rec = "%s %d %d" % (self.type(), self.int(), self.int())
        elif kind == 2:                     # scalar
            rec = "%d %d" % (signed(self.raw()), self.int())
        elif kind == 3:                     # pointer
            rec = self.type()
        elif kind == 5:                     # structure
            rec = "lsb=%d" % self.int()
        elif kind == 6:                     # routine
            rec = "%s %s %o" % (self.type(), self.sig(), self.raw())
        else:
            rec = "?"
        return "%s{%s %s}" % (s, KINDNAMES[kind], rec)

    def ident(self):
        tag = self.int()
        if tag == 0:
            return "-"
        if tag == 1:
            return "flatmem"
        cl = self.int()
        n, off, t = name(self.raw()), self.int(), self.type()
        c = CLASSES[cl] if 0 <= cl < len(CLASSES) else str(cl)
        s = "%s:%s@%o:%s" % (c, n, off & 0o77777777, t)
        if c in ("VARID", "STATICID", "REGID"):
            s += "=%d" % self.int()
        elif c == "FIELDID":
            s += " up=%s fpk=%o" % (self.type(), self.raw())
        elif c == "ENUMID":
            s += "=%d" % signed(self.raw())
        elif c == "ROUTINEID":
            s += " fl=%o .Lr%d %s" % (self.raw(), self.int(), self.sig())
        return s

    def item(self):
        # value, count, where; a count of -1 is an address: a symbol or a
        # string's label follows.
        value, count, where = self.raw(), self.int(), self.int()
        if count != -1:
            return "%o*%d@%d" % (value, count, where)
        sym = self.ident() if self.int() == 1 else ".Ls%d" % self.int()
        return "%s+%o@%d" % (sym, value, where)

    def args(self):
        return "[" + " ".join(self.tree() for _ in range(self.int())) + "]"

    def tree(self):
        w = self.int()
        if w == 0:
            return "()"
        op, has1, has2 = w & 0o377, w >> 8 & 1, w >> 9 & 1
        parts = [OPS[op] if op < len(OPS) else "op%d" % op, self.type()]
        if op == GETVAR or op == PROCADDR:
            parts.append(self.ident())
        elif op == GETENUM:
            parts += ["%o" % self.raw(), str(self.int())]
        elif op == GETFIELD:
            parts += [self.tree(), self.ident()]
        elif op == STANDPROC:
            parts += [self.tree(), str(self.int())]
        elif op == ALNUM:
            parts += [self.ident(), self.args()]
        elif op == INDCALL:
            parts += [self.tree(), self.args()]
        else:
            if has1:
                parts.append(self.tree())
            if has2:
                parts.append(self.tree())
        return "(" + " ".join(parts) + ")"

    def fields(self, spec):
        out, items, i = [], spec.split(), 0
        while i < len(items):
            f = items[i]
            if f.startswith("n["):
                group = [f[2:]]
                while not group[-1].endswith("]"):
                    i += 1
                    group.append(items[i])
                group[-1] = group[-1][:-1]
                for _ in range(self.int()):
                    out.append(self.fields(" ".join(group)))
            else:
                out.append({"i": lambda: str(self.int()),
                            "w": lambda: "%o" % self.raw(),
                            "t": self.type, "d": self.ident,
                            "e": self.tree, "a": self.item}[f]())
            i += 1
        return " ".join(out)


def main():
    data = open(sys.argv[1], "rb").read()
    words = [int.from_bytes(data[i:i + 6], "big") for i in range(0, len(data), 6)]
    r = Reader(words)
    indent = 0
    while r.pos < len(words):
        kind = r.raw() >> 42
        k = KINDS[kind - 1] if 1 <= kind <= len(KINDS) else "?%d" % kind
        if k in ("ENDSTMT", "ENDFOR", "ENDROUTINE"):
            indent -= 1
        text = r.fields(FIELDS.get(k, ""))
        print("%s%s %s" % ("  " * max(indent, 0), k, text))
        if k in ("STMT", "FOR", "ROUTINE"):
            indent += 1
        if k == "END":
            break


if __name__ == "__main__":
    main()
