/* What parse.p2c offers the others. */
#ifndef CCOM_PARSE_H
#define CCOM_PARSE_H
#include "defs.h"
extern int lvalOpSet;
extern int stmtName;
extern int readNext;
extern tptr arg1Type;
extern eptr curExpr;
extern void expression();
extern void fullExpression();
extern void parseCallArgs(irptr subroutine, eptr callee);
extern void parsePostfix();
#endif
