/* What stmt.p2c offers the others. */
#ifndef CCOM_STMT_H
#define CCOM_STMT_H
#include "defs.h"
extern void statement();
extern void parseConstDeclValue(tptr declared, tptr *typ, int *value);
extern void parseInitializer(irptr var);
#endif
