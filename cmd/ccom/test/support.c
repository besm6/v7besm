/*
 * What the P2C tests expect of the Pascal runtime.  Compiled by b6cc, so each
 * call is also a test of the two compilers' agreement.  Characters come a
 * word each; packt's are six-bit ones, eight to a word.
 */
#include <stdio.h>
#include <stdlib.h>

void putln(void)
{
    putchar('\n');
}

void halt(void)
{
    exit(0);
}

int has(unsigned set, int elt)
{
    return elt >= 0 && elt < 48 && (set >> (47 - elt) & 1);
}

unsigned pck(unsigned *p)
{
    unsigned w = 0;
    int i;

    for (i = 0; i < 6; i++)
        w = w << 8 | (p[i] & 0377);
    return w;
}

void unpck(unsigned w, unsigned *p)
{
    int i;

    for (i = 0; i < 6; i++)
        p[i] = w >> (40 - 8 * i) & 0377;
}

void packt(void *from, void *to, int n)
{
    unsigned *src = from, *dst = to;
    int i;

    for (i = 0; i < n; i++) {
        if (i % 8 == 0)
            dst[i / 8] = 0;
        dst[i / 8] |= (src[i] & 077) << (42 - i % 8 * 6);
    }
}

void unpackt(void *from, void *to, int n)
{
    unsigned *src = from, *dst = to;
    int i;

    for (i = 0; i < n; i++)
        dst[i] = src[i / 8] >> (42 - i % 8 * 6) & 077;
}

/* puts() without the newline, as P2C had it. */
void putstr(char *s)
{
    while (*s)
        putchar(*s++);
}

/* A word of bytes, and one of right-aligned six-bit characters, as strings. */
static char word[9];

char *isostr(unsigned w)
{
    int i;

    for (i = 0; i < 6; i++)
        word[i] = w >> (40 - 8 * i) & 0377;
    word[6] = 0;
    return word;
}

char *textstr(unsigned w)
{
    int i, c;
    char *p = word;

    for (i = 42; i >= 0; i -= 6) {
        c = w >> i & 077;
        if (c >= 041 && c <= 072)
            *p++ = c - 041 + 'A';
        else if (c >= 020 && c <= 031)
            *p++ = c - 020 + '0';
    }
    *p = 0;
    return word;
}
