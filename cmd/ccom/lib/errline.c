/*
 * errline(n): the text of the compiler's error n, or of symbol n - 88, from
 * /usr/lib/ccom.err, a line "n text" each; NULL if there is none.  B6CCOMERR
 * names the file instead, which is what a run under b6sim needs.  Plain read(2)
 * through a buffer of its own: a stream would cost more code, and malloc() has
 * nothing to give.
 */
#include <fcntl.h>
#include <stdlib.h>
#include <unistd.h>

char *errline(int n)
{
    static char buf[132], text[66];
    const char *path = getenv("B6CCOMERR");
    int fd = open(path ? path : "/usr/lib/ccom.err", O_RDONLY);
    int len, i, k = 0, at = -1; /* -1 in the number, -2 past a line not wanted */

    if (fd < 0)
        return NULL;
    while ((len = read(fd, buf, sizeof buf)) > 0)
        for (i = 0; i < len; i++) {
            char c = buf[i];

            if (c == '\n') {
                if (at >= 0) {
                    text[at] = 0;
                    close(fd);
                    return text;
                }
                k = 0;
                at = -1;
            } else if (at == -1) {
                if (c >= '0' && c <= '9')
                    k = k * 10 + c - '0';
                else
                    at = k == n ? 0 : -2;
            } else if (at >= 0 && at < (int)sizeof text - 1)
                text[at++] = c;
        }
    close(fd);
    return NULL;
}
