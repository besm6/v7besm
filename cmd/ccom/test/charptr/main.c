/*
 * The operations of ops.s.  Without an argument each is checked against
 * ordinary C, at every offset in a word; with a number, that operation alone
 * is called 600 times, for run.sh to count.
 */
#include <stdio.h>
#include <stdlib.h>

typedef int (*opf)(int, int);
int nullop(int, int);
int fatload(int, int), fatinc(int, int), fatdec(int, int), fatstb(int, int);
int fatadd(int, int), fatcmp(int, int), fatsub(int, int), fatconv(int, int);
int flatload(int, int), flatinc(int, int), flatdec(int, int), flatstb(int, int);
int flatadd(int, int), flatcmp(int, int), flatsub(int, int), flatconv(int, int);

static opf ops[17] = {
    nullop,
    fatload, fatinc, fatdec, fatstb, fatadd, fatcmp, fatsub, fatconv,
    flatload, flatinc, flatdec, flatstb, flatadd, flatcmp, flatsub, flatconv
};

static char s[61] = "abcdefghijklmnopqrstuvwxyz0123456789ABCDEFGHIJKLMNOPQRSTUVWX";

union cv { char *p; int i; };

static int fat(char *p)
{
    union cv u;
    u.p = p;
    return u.i;
}

static int base;        /* flat index of s[0] */
static int bad;

static void ck(char *what, int i, int got, int want)
{
    if (got != want) {
        printf("%s at %d: got %o want %o\n", what, i, got, want);
        bad = 1;
    }
}

static int sign(int x)
{
    return x < 0 ? -1 : x > 0;
}

int main(int argc, char **argv)
{
    int i, j, n, k;
    opf f;

    base = (fat(s) & 077777) * 6;
    if (argc > 1) {
        k = atoi(argv[1]);
        f = ops[k];
        n = atoi(argv[2]);
        for (i = 0; i < n; i++)
            for (j = 6; j < 12; j++) {
                if (k == 8 || k == 16)
                    (*f)(fat(s) & 077777, 0);
                else if (k == 4)
                    (*f)(fat(s + j), 'x');
                else if (k == 12)
                    (*f)(base + j, 'x');
                else if (k == 6 || k == 7)
                    (*f)(fat(s + j), fat(s + 9));
                else if (k == 14 || k == 15)
                    (*f)(base + j, base + 9);
                else
                    (*f)(k < 9 ? fat(s + j) : base + j, 7);
            }
        return 0;
    }
    for (i = 6; i < 48; i++) {
        ck("fatload", i, fatload(fat(s + i), 0), s[i]);
        ck("flatload", i, flatload(base + i, 0), s[i]);
        ck("fatinc", i, fatinc(fat(s + i), 0), fat(s + i + 1));
        ck("flatinc", i, flatinc(base + i, 0), base + i + 1);
        ck("fatdec", i, fatdec(fat(s + i), 0), fat(s + i - 1));
        ck("flatdec", i, flatdec(base + i, 0), base + i - 1);
        ck("fatadd", i, fatadd(fat(s + i), 11), fat(s + i + 11));
        ck("flatadd", i, flatadd(base + i, 11), base + i + 11);
        for (j = 6; j < 48; j++) {
            ck("fatcmp", i, sign(fatcmp(fat(s + i), fat(s + j))), sign(i - j));
            ck("flatcmp", i, sign(flatcmp(base + i, base + j)), sign(i - j));
            ck("fatsub", i, fatsub(fat(s + i), fat(s + j)), i - j);
            ck("flatsub", i, flatsub(base + i, base + j), i - j);
        }
    }
    ck("fatconv", 0, fatconv(fat(s) & 077777, 0), fat(s));
    ck("flatconv", 0, flatconv(fat(s) & 077777, 0), base);
    fatstb(fat(s + 7), '!');
    flatstb(base + 14, '?');
    ck("fatstb", 7, s[7], '!');
    ck("flatstb", 14, s[14], '?');
    ck("neighbours", 0, s[6] + s[8] + s[13] + s[15], 'g' + 'i' + 'n' + 'p');
    printf(bad ? "FAILED\n" : "all correct\n");
    return bad;
}
