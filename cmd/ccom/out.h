/* What out.p2c offers the others. */
#ifndef CCOM_OUT_H
#define CCOM_OUT_H
#include "defs.h"
extern int objHalfIdx;
extern int jumpType;
extern int symTabPos;
extern int prevOpcode;
extern int symTabCnt;
extern int helperNames[HELPERS];
extern int symTab[01501];
extern objbuf objBuffer;
extern int poolCnt;
extern int dataPos;
extern int asmRtnStart;
extern int *asmOut;
extern void putName(int val);
extern void putExtern(int addr);
extern void putAddrWord(int slot, int str, int rest);
extern int openPool();
extern void putWord(int wrd);
extern void toPool(int wrd);
extern void backToText();
extern void strToPool(int k);
extern void poolLabel(int k);
extern void clearLits();
extern void form1Insn(int arg);
extern void form2Insn(int i1, int i2);
extern void form3Insn(int i1, int i2, int i3);
extern void disableNorm();
extern void formJump(int *arg);
extern void padToLeft();
extern void formAndAlign(int arg);
extern void putToSymTab(int arg);
extern int allocExtSymbol(int sym);
extern int getHelperProc(int helper);
extern int allocSymtab(int arg);
extern int getFCSToffset();
extern int getValueOrAllocSymtab(int value);
extern void fixup(int mode, int arg);
extern void fixHere(int arg);
extern void outputObjFile();
extern void genOneOp();
extern void finalize(irptr *exports, int n);
extern int findExtern(int name);
#endif
