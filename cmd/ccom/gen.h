/* What gen.p2c offers the others. */
#ifndef CCOM_GEN_H
#define CCOM_GEN_H
#include "defs.h"
extern int jumpTarget;
extern int forValue;
extern int curInsnTemplate;
extern int condLabCnt;
extern insnltyp *insnList;
extern int indexreg[16];
extern void genFullExpr(eptr exprToGen);
extern void formOperator(opgen what);
extern int allocGlobalObject(irptr arg);
extern int ownCount(irptr r);
#endif
