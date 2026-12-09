/* What expr.p2c offers the others. */
#ifndef CCOM_EXPR_H
#define CCOM_EXPR_H
#include "defs.h"
extern extfilerec *externFileList;
extern tptr intType;
extern tptr charPtrType;
extern tptr arg2Type;
extern eptr uVarPtr;
extern inptr internHead;
extern int isCharArray(tptr arg);
extern int isNarrowInt(tptr t);
extern eptr charArrFat(eptr e);
extern int isRoutinePtr(tptr arg);
extern int eltStep(tptr t);
extern tptr mkIntScl(int bitWid);
extern int isTextArray(tptr arg);
extern tptr makeArrayType(int asize, tptr elementType);
extern int isIntTyp(tptr t);
extern eptr toUs40(tptr dest, eptr e);
extern eptr maskUs40(tptr dest, eptr e);
extern tptr promType(tptr t);
extern tptr arithTyp(tptr t1, tptr t2, int bools);
extern tptr parseLiteral(int *litValue, int allowSign);
extern irptr hash(irptr list, irptr rec);
extern tptr mkRoutineTyp(tptr result, sigptr params, int flags);
extern tptr makeRoutineType(irptr routine);
extern sigptr mkEllipsisSig(int offset);
extern void defExtern();
extern void myrollup(int addr);
extern int typeCheck(tptr type1, tptr type2);
extern eptr mkExprFold(operator op, tptr resTyp, eptr e1, eptr e2);
extern eptr mkIntLit(int val);
extern eptr mkUnaryFold(operator op, tptr resTyp, eptr e);
extern int isWordPtr(tptr t);
extern eptr mkFat(eptr addr, tptr typ, int lastByte);
extern eptr mkByteAdd(eptr ptr, eptr cnt);
extern void convForm(tptr dest, eptr *value);
extern eptr condVal(eptr e);
extern eptr mkRef(eptr lval, tptr typ);
extern int isRegName(eptr e);
extern eptr scaleIdx(eptr n, int step);
extern eptr decayArray(eptr e);
extern eptr rmwLval(eptr lv);
extern eptr bldIncDec(eptr lval, int isInc, int isPost);
extern void takeConstFromExpr();
extern void markTypeSym();
extern int isTextWord(tptr arg);
extern void badExpr();
extern int castArith(tptr dest, eptr *value);
extern void convAssign(tptr dest, eptr *value, int charPtrs, int errNo);
extern void bldBitOp(operator oper, eptr leftArg);
extern void bldArithOp(operator oper, eptr leftExpr);
extern void bldRelOp(operator oper, eptr ex2);
extern void bldLogOp(operator oper, eptr leftExpr);
extern void bldCondOp(eptr condExpr, eptr thenExpr);
extern int poolLabs;
#endif
