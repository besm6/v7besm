#!/usr/bin/env python3
"""Prints an IR file as b6ccom -1 writes it, a record to a line.

    irdump.py file.ir

A record is a header word -- the kind in the bits from 42 up, the count of
the words that follow in the low 15 -- and then those words, each six bytes, the
high first.  Words print in octal, an integer (41 bits, two's complement)
with its sign, and an identifier's name as text.
"""
import sys

KINDS = """LINE TYPE ID END SETUP MODULE DECLS FLUSH STRING CALLSEEN EXTERN
ROUTINE ENDROUTINE INIT STMT ENDSTMT EXPR COND ELSE ENDIF WHILE ENDWHILE DO
DOBODY DOCOND FOR FORCOND ENDFOR JUMPOUT LABEL GOTO SWITCH DEFAULT CASE
ENDSWITCH BLOCK PIN ENDBLOCK RETURN BESMWORD BESMOP ENDBESM NAMES""".split()
CLASSES = "TYPEID ENUMID ROUTINEID VARID FIELDID REGID STATICID".split()
KINDNAMES = "void real scalar ptr array struct routine".split()
SIXBIT = "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz_$"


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


def main():
    data = open(sys.argv[1], "rb").read()
    words = [int.from_bytes(data[i:i + 6], "big") for i in range(0, len(data), 6)]
    i = 0
    indent = 0
    while i < len(words):
        h = words[i]
        kind, n = h >> 42, h & 0o77777
        body = [signed(w) for w in words[i + 1:i + 1 + n]]
        i += 1 + n
        k = KINDS[kind - 1] if 1 <= kind <= len(KINDS) else "?%d" % kind
        if k in ("ENDSTMT", "ENDFOR", "ENDROUTINE"):
            indent -= 1
        text = " ".join("%o" % w if w >= 0 else "-%o" % -w for w in body)
        if k == "ID" and len(body) >= 3:
            cl = CLASSES[body[1]] if 0 <= body[1] < len(CLASSES) else body[1]
            text = "#%d %s %s  %s" % (body[0], cl, name(body[2]), text)
        elif k == "TYPE" and len(body) >= 2:
            kn = KINDNAMES[body[1]] if 0 <= body[1] < len(KINDNAMES) else body[1]
            text = "#%d %s  %s" % (body[0], kn, text)
        print("%s%s %s" % ("  " * max(indent, 0), k, text))
        if k in ("STMT", "FOR", "ROUTINE"):
            indent += 1


if __name__ == "__main__":
    main()
