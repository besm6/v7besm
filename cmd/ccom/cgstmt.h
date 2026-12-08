/* What cgstmt.p2c offers the others. */
#ifndef CCOM_CGSTMT_H
#define CCOM_CGSTMT_H
#include "defs.h"
extern eptr pinList;
extern int moduleOffset;
extern int arithMode;
extern int usedRegs;
extern int liveRegs;
extern int pinRegs;
extern int freeRegs;
extern int auxRegs;
extern strLabel *strLabList;
extern void cgCond(cgframe *f, eptr cond);
extern void cgElse(cgframe *f);
extern void cgEndIf(cgframe *f, int hadElse);
extern void cgWhile(cgframe *f);
extern void cgEndWhile(cgframe *f);
extern void cgDo(cgframe *f);
extern void cgDoBody();
extern void cgDoCond(cgframe *f, eptr back);
extern void cgFor(cgframe *f, eptr init);
extern void cgForCond(cgframe *f, eptr cond);
extern void cgEndFor(cgframe *f, eptr step);
extern void cgJumpOut(int ident);
extern void cgLabel(int idx, int isNew);
extern void cgGoto(int idx, int isNew);
extern void cgSwitch(eptr subject);
extern void cgDefault();
extern void cgCase(int value);
extern void cgEndSwitch(tptr labelType, int ok);
extern void cgStmt(cgframe *f);
extern void cgEndStmt(cgframe *f);
extern void cgBlock(cgframe *f);
extern void cgPin(cgframe *f, irptr name, eptr target);
extern void cgEndBlock(cgframe *f, int pinned);
extern void cgLocals(int n);
extern void cgReturn(eptr store, eptr value);
extern void cgBesmWord(int insn);
extern void cgBesmOp(int opcode, eptr e, int isLval);
extern void cgEndBesm();
extern void formReturn();
extern void cgRoutine();
extern void cgEndRoutine(int framed);
extern void cgExpr(eptr e);
extern void cgInit(irptr var, int off, int size, inititem *items);
extern void cgSetup();
extern void cgModule();
extern void cgFlush();
extern void cgString(int k);
extern void cgEnumNames(int k, irptr names);
extern void cgCallSeen(irptr routine);
extern void cgExtern(irptr var);
extern void cgDecls();
#endif
