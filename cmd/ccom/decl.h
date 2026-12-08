/* What decl.p2c offers the others. */
#ifndef CCOM_DECL_H
#define CCOM_DECL_H
#include "defs.h"
extern tptr fieldOwner;
extern int isForwardRef;
extern int declOpCount;
extern int nameOptional;
extern void parseOneDeclarator(declarator *d, tptr baseType, int isForwardRef);
extern tptr parseTypeRef(int skipTarget);
extern tptr readTypeName();
extern void staticAssert();
extern void voidList();
#endif
