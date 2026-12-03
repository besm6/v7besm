/* libccom's helpers through calls.s.  Each line is checked by hand below. */
#include <stdio.h>
#include <stdlib.h>

int f0(int), f1(int), f3(int, int, int), regs(void);
int ldar(int *, int), rr(int *, int), star(int *, int, int);
int ldb(char *), stb(char *, int), peq(int *, int *), pge(int *, int *);
int mi(int, int), tr(double), lng(int, int *), *nw(int);
int *setup(void), *talloc(int), *heaptop(void);
void rollup(int *), settop(int *);

static void ck(char *what, int got, int want)
{
    if (got == want)
        printf("ok   %s %d\n", what, got);
    else
        printf("FAIL %s: got %d, want %d\n", what, got, want);
}

int main(void)
{
    static char s[] = "abcdefghijkl";
    static int v[3];
    static int x[3] = { 1, 2, 3 }, y[3] = { 1, 2, 3 };
    char *p = (char *)v;
    int *m, *t, i;

    ck("f0", f0(0), 7);
    ck("f1", f1(41), 42);
    ck("f3", f3(1, 2, 3), 1123);
    ck("regs", regs(), 0);

    ck("ldar 0", ldar((int *)s, 0), 'a');
    ck("ldar 5", ldar((int *)s, 5), 'f');
    ck("ldar 10", ldar((int *)s, 10), 'k');
    ck("rr 7", (int)((unsigned)rr((int *)s, 7) >> 40), 'h');
    for (i = 0; i < 12; i++)
        star(v, i, 'A' + i);
    star(v, 7, 'z');
    ck("star 0", p[0], 'A');
    ck("star 7", p[7], 'z');
    ck("star 8", p[8], 'I');
    ck("star 11", p[11], 'L');

    ck("ldb", ldb(s + 8), 'i');
    ck("stb value", stb(s + 8, 'Q'), 'Q');
    ck("stb", s[8], 'Q');
    ck("stb next", s[9], 'j');

    ck("eq", peq(x, y), 1);
    ck("ge equal", pge(x, y), 1);
    y[2] = 4;
    ck("eq differ", peq(x, y), 0);
    ck("ge below", pge(x, y), 0);
    ck("ge above", pge(y, x), 1);

    ck("mi", mi(12345, 678), 8369910);
    ck("mi neg", mi(-12345, 678), -8369910);
    ck("mi negneg", mi(-3, -5), 15);
    ck("tr", tr(3.75), 3);
    ck("tr neg", tr(-3.75), -3);
    ck("lng", lng(1, x), 1 + 2 * 1 + 4 * 2 + 8 * 3);

    m = setup();
    ck("nw at mark", nw(5) == m, 1);
    ck("nw next", nw(1) == m + 5, 1);
    rollup(m);
    ck("rollup", nw(2) == m, 1);
    t = heaptop();
    ck("talloc", talloc(3) == t - 3, 1);
    settop(t);
    ck("settop", talloc(1) == t - 1, 1);
    return 0;
}
