/*
 * P2C's allocator: a stack of words with a mark, in one block taken from the
 * break at first use.  It is one block because rollup() and talloc() need it
 * contiguous, and stdio's malloc() moves the break too.  See README.md.
 */
#include <stdlib.h>
#include <unistd.h>

extern int ccarena;             /* its size in words, or, negative, how many
                                   words to leave of all there are */

static int *base, *low, *high;

/* The blocks handed out while cclog is set, in order: ccom's IR numbers what
   its set-up makes by them. */
int *cclog, cclogn;

static void nomem(void)
{
    write(2, "no memory\n", 10);
    exit(1);
}

static void init(void)
{
    if (base)
        return;
    if (ccarena >= 0) {
        base = (int *)sbrk(ccarena * sizeof(int));
        if (base == 0)
            nomem();
    } else {
        int spare = -ccarena;

        for (ccarena = 28672; ; ccarena -= 64) {
            if (ccarena <= 0)
                nomem();
            base = (int *)sbrk((ccarena + spare) * sizeof(int));
            if (base)
                break;
        }
        brk((char *)(base + ccarena));
    }
    low  = base;
    high = base + ccarena;
}

int *ccnew(int words)
{
    int *p;

    init();
    if (high - low < words)
        nomem();
    p = low;
    low += words;
    if (cclog)
        cclog[cclogn++] = (int)p;
    return p;
}

/* From the other end, until settop() gives it back. */
int *talloc(int words)
{
    init();
    if (high - low < words)
        nomem();
    high -= words;
    return high;
}

int *setup(void)
{
    init();
    return low;
}

void rollup(int *mark)
{
    low = mark;
}

int *heaptop(void)
{
    init();
    return high;
}

void settop(int *top)
{
    high = top;
}
