/*
 * The other side of run/mixed.p2c: calls into ccom's code and is called by it.
 */
#include <stdio.h>

extern int p2int(int a, int b, int c);
extern double p2dbl(double x);
extern char *p2str(char *s);
extern int p2sum(int n, ...);
extern int p2none(void);

int cnt;                /* a variable both sides use */

int csum(int n, ...)
{
    int *ap = &n + 1, s = 0;

    while (n-- > 0)
        s += *ap++;
    return s;
}

double chalf(double x)
{
    return x / 2;
}

int cstrlen(char *s)
{
    char *p = s;

    while (*p)
        p++;
    return p - s;
}

void cback(void)
{
    static char msg[] = "xhello";
    int keep = 11;

    printf("c: %d\n", p2int(1, 2, 3));
    printf("c: %.3f\n", p2dbl(1.25));
    printf("c: %s\n", p2str(msg + 1));
    printf("c: %d\n", p2sum(4, 1, 2, 3, 4));
    printf("c: %d\n", p2sum(0));
    printf("c: %d\n", p2none());
    printf("c: keep %d cnt %d\n", keep, cnt);
}

/* A struct of three words comes back through the caller's pointer, both
   ways: ctrio's to the other compiler, and p2trio's from it. */
typedef struct { int a, b, c; } trio;
extern trio p2trio(int x);
trio ctrio(int x) { trio t; t.a = x; t.b = 2 * x; t.c = 3 * x; return t; }
int ctriob(int x) { trio t = p2trio(x); return t.a * 100 + t.b * 10 + t.c; }

int capply(int (*f)(int, int), int a, int b)
{
    return (*f)(a, b);
}

/* Names that differ in case, or in trailing zeros, are different names; one of
   four characters fits a symbol-table entry and one of five does not. */
extern int p2Case(void);
extern int p2case(void);
int cCase(void) { return 1; }
int CCase(void) { return 2; }
int ccases(void) { return p2Case() * 10 + p2case(); }
int vx = 1, vx0 = 2, vx00 = 3, abcd = 4, Abcd = 5, abcde = 6, end_ = 7;
