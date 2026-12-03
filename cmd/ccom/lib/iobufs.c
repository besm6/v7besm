/*
 * iobufs(in, out): stdio's own buffers for the two files a filter works on.
 * The arena leaves malloc() nothing, and a stream without a buffer costs a
 * system call per character, while stdin's and stdout's blocks lie idle.  What
 * is left to say goes to stdout by the line.
 */
#include <stdio.h>

extern char _sibuf[], _sobuf[];

void iobufs(FILE *in, FILE *out)
{
    static char line[132];

    setvbuf(stdout, line, _IOLBF, sizeof line);
    setvbuf(in, _sibuf, _IOFBF, BUFSIZ);
    setvbuf(out, _sobuf, _IOFBF, BUFSIZ);
}
