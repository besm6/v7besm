/* What lex.p2c offers the others. */
#ifndef CCOM_LEX_H
#define CCOM_LEX_H
#include "defs.h"
extern NumberFormat numFormat;
extern operator charClass;
extern int linePos;
extern int prevErrPos;
extern int errsInLine;
extern int totalErrors;
extern int eofOverreads;
extern int litLen;
extern int strBuf[21];
extern int strIsText;
extern char CH;
extern int errLine;
extern int atEOL;
extern int checkTypes;
extern word curToken;
extern int textCode(char c);
extern void printTextWord(int val);
extern void printErrMsg(int errno);
extern int bucketOf(int id);
extern void addToHashTab(irptr arg);
extern void requiredSymErr(symbol sym);
extern void nextCH();
extern int skipSp();
extern void inSymbol();
extern void skipToEnd();
extern void error(int errno);
extern void skip(int toset);
extern void errAndSkip(int errno, int toset);
extern void checkSymAndRead(symbol sym);
extern void regResWord(int keyword);
#endif
