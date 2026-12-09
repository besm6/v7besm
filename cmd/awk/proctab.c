// The dispatch table execute() indexes by token.  v7 generated this file by building and
// running proc.c; README.md says why that is gone.  A token with no handler is a null
// slot, which notlegal() (awk.h) rejects before execute() calls through it.
#include "awk.h"
#include "y.tab.h"

#define NPROC (LASTTOKEN - FIRSTTOKEN)

procfn proctab[NPROC] = {
    // clang-format off
    [PROGRAM - FIRSTTOKEN] = program,
    [BOR - FIRSTTOKEN] = boolop,
    [AND - FIRSTTOKEN] = boolop,
    [NOT - FIRSTTOKEN] = boolop,
    [NE - FIRSTTOKEN] = relop,
    [EQ - FIRSTTOKEN] = relop,
    [LE - FIRSTTOKEN] = relop,
    [LT - FIRSTTOKEN] = relop,
    [GE - FIRSTTOKEN] = relop,
    [GT - FIRSTTOKEN] = relop,
    [ARRAY - FIRSTTOKEN] = array,
    [INDIRECT - FIRSTTOKEN] = indirect,
    [SUBSTR - FIRSTTOKEN] = substr,
    [INDEX - FIRSTTOKEN] = sindex,
    [SPRINTF - FIRSTTOKEN] = asprintf,
    [ADD - FIRSTTOKEN] = arith,
    [MINUS - FIRSTTOKEN] = arith,
    [MULT - FIRSTTOKEN] = arith,
    [DIVIDE - FIRSTTOKEN] = arith,
    [MOD - FIRSTTOKEN] = arith,
    [UMINUS - FIRSTTOKEN] = arith,
    [PREINCR - FIRSTTOKEN] = incrdecr,
    [POSTINCR - FIRSTTOKEN] = incrdecr,
    [PREDECR - FIRSTTOKEN] = incrdecr,
    [POSTDECR - FIRSTTOKEN] = incrdecr,
    [CAT - FIRSTTOKEN] = cat,
    [PASTAT - FIRSTTOKEN] = pastat,
    [PASTAT2 - FIRSTTOKEN] = dopa2,
    [MATCH - FIRSTTOKEN] = matchop,
    [NOTMATCH - FIRSTTOKEN] = matchop,
    [PRINTF - FIRSTTOKEN] = aprintf,
    [PRINT - FIRSTTOKEN] = print,
    [SPLIT - FIRSTTOKEN] = split,
    [ASSIGN - FIRSTTOKEN] = assign,
    [ADDEQ - FIRSTTOKEN] = assign,
    [SUBEQ - FIRSTTOKEN] = assign,
    [MULTEQ - FIRSTTOKEN] = assign,
    [DIVEQ - FIRSTTOKEN] = assign,
    [MODEQ - FIRSTTOKEN] = assign,
    [IF - FIRSTTOKEN] = ifstat,
    [WHILE - FIRSTTOKEN] = whilestat,
    [FOR - FIRSTTOKEN] = forstat,
    [IN - FIRSTTOKEN] = instat,
    [NEXT - FIRSTTOKEN] = jump,
    [EXIT - FIRSTTOKEN] = jump,
    [BREAK - FIRSTTOKEN] = jump,
    [CONTINUE - FIRSTTOKEN] = jump,
    [FNCN - FIRSTTOKEN] = fncn,
    [GETLINE - FIRSTTOKEN] = awkgetline,
    // clang-format on
};
