/* What work.p2c offers the others. */
#ifndef CCOM_WORK_H
#define CCOM_WORK_H
#include "defs.h"
extern int statEndSys;
extern int skipToSet;
extern int needsFrame;
extern symbol SY;
extern int curFrameRegTemplate;
extern int moduleDataSize;
extern int lineCnt;
extern int bucket;
extern int strWords;
extern pextf curExternFile;
extern int lookup2;
extern int lookupMode;
extern int isDefined;
extern int bailOut;
extern int errors;
extern irptr hashTravPtr;
extern tptr voidType;
extern tptr voidPtr;
extern tptr boolType;
extern tptr uintType;
extern tptr ushortType;
extern tptr realType;
extern tptr charType;
extern tptr flatMemType;
extern irptr flatMemVar;
extern tptr symType;
extern word curVal;
extern int curIdent;
extern hashArray symHash;
extern hashArray fieldHash;
extern routState curRout;
extern int frameRegTemplate;
extern int initPos;
extern int initWords;
extern int numLabTop;
extern numLabel numLabs[20];
extern int retSeen;
extern int switchDepth;
extern int loopDepth;
extern int inTypeDef;
extern int noExtentOk;
extern int moreDecls;
extern declarator curDeclarator;
extern irptr enterType(int name, int bkt, tptr typ);
extern int knownInType(irptr *rec, int name);
extern int curProcNesting;
extern int fileExports(irptr **ids);
extern void declRun();
extern void doInits();
extern void exitScope(int a);
extern int inBlock;
#endif
