/* What types.p2c offers the others. */
#ifndef CCOM_TYPES_H
#define CCOM_TYPES_H
#include "defs.h"
extern int typeBits(tptr typtr);
extern int typeSize(tptr typtr);
extern int byteSize(tptr t);
extern int isCharBased(tptr t);
extern int charAligned(eptr e);
extern tptr ptrBase(tptr t);
extern int isCharPtr(tptr arg);
extern int argWords(sigptr it);
extern eptr mkExpr(operator oper, tptr resTyp, eptr e1, eptr e2);
extern int inUs40(eptr e);
extern eptr flatMemAt(eptr idx);
extern int isFatPtr(tptr t);
extern int isRegPtr(eptr e);
extern eptr regPtrLval(eptr e);
extern tptr getPtrType(tptr toType);
extern eptr dropValue(eptr e);
extern int isCompactP(tptr t);
extern char textChar(int code);
extern int isMain(irptr rout);
extern int intrinsicNo(int id);
#endif
