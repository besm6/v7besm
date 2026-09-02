//
// manview -- format a manual page in the dialect ../../doc/Manual_Page_Format.md describes.
//
//      manview [ -p ] [ -m ] [ -P ] [ -w cols ] [ file ... ]
//
// Task C25a (../README.md), and the thing man(1) has been arranged around since C25b: the one
// FORMATTER line in ../man/man.c is what puts this program between a page and the pager.
//
// A PAGER OF ITS OWN, for a terminal only -- $PAGER, or /bin/more.  Under man standard output
// is the temporary file man renders into, so startpager() does nothing there and nothing pages
// twice; man pages that file, which is what lets its pager seek.  Man's OTHER path execs this
// program straight onto the terminal, and then the pager below is the only one there is.
//
// ATTRIBUTES ARE ON BY DEFAULT AND ARE NOT CONDITIONED ON isatty(2).  isatty() decides the
// PAGER and never the colour: standard output is a pipe or a file whenever a human is reading
// -- man's temporary file, or this program's own pipe -- so testing it over the attributes
// would suppress colour in exactly the case it is wanted.  A caller who wants clean bytes
// says -p.
//
// ONE BACK END, and it is ANSI.  Section 10 of the format calls backspace overstrike the
// default and the fallback -- that is nroff's world, and ../col/col.c exists to undo it.
// Nothing on this machine produces overstrike and nothing but col would read it, while
// ../more and ../novi already write hard-coded ANSI/VT100 and so does this.  -p is the
// fallback here, and it is a better one: it is legible in a file.
//
// TWO THINGS ARE NOT HERE.  No -h/HTML back end: no browser on a BESM-6, and one output is
// what this disk has room for.  And no width asked of the terminal: this kernel has no
// TIOCGWINSZ, so -w and $COLUMNS -- more(1)'s own second source -- are how it is said.  What
// they say is the width of the TERMINAL: render.c leaves the rightmost column empty.
//
#include "manview.h"

#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

#define DEFPAGER "/bin/more" // ../man/man.c's DEFPAGER, and for its reasons

static int plain;   // -p: no escape sequences at all
static int mono;    // -m: attributes, no colour
static int nopager; // -P: write to standard output even if it is a terminal
static int wset;    // -w was given, so $COLUMNS is not consulted
static int width;
static int status;
static int pagerpid = -1;

static void usage(void)
{
    fputs("usage: manview [-p] [-m] [-P] [-w cols] [file ...]\n", stderr);
    exit(1);
}

//
// Put a pager between this program and the terminal.  Called once, before any output; any
// failure leaves pagerpid at -1 and the output on the terminal unpaged.
//
static void startpager(void)
{
    char *pager;
    int p[2];

    if (nopager || !isatty(1))
        return;
    pager = getenv("PAGER");
    if (pager == 0 || *pager == '\0')
        pager = DEFPAGER;
    if (pipe(p) < 0)
        return;

    // The fork comes BEFORE the dup2: the child must inherit descriptor 1 still naming the
    // terminal, which is what more(1) tests for a screen.  Its keystrokes come off
    // descriptor 2, so its standard input is all there is to replace.
    fflush(stdout);
    pagerpid = fork();
    if (pagerpid < 0) {
        close(p[0]);
        close(p[1]);
        return;
    }
    if (pagerpid == 0) {
        close(p[1]);
        dup2(p[0], 0);
        close(p[0]);
        execlp(pager, pager, (char *)0);
        perror(pager); // the parent is about to die of SIGPIPE; say why
        _exit(1);
    }
    close(p[0]);
    dup2(p[1], 1);
    close(p[1]);

    // system(3)'s shape: in the parent only, and after the fork so the child kept the
    // defaults.  SIGPIPE keeps its default too -- `q' ends this program on the next write.
    signal(SIGINT, SIG_IGN);
    signal(SIGQUIT, SIG_IGN);
}

//
// The last write, either way.  fclose() is the flush and the pager's end-of-file in one,
// and the wait holds this program up until the reader is done with the screen.
//
// A FAILED WRITE IS AN EXIT STATUS, and not because anything here can recover: ../man/man.c
// renders into /tmp and falls back to the terminal when this program says it failed, so a
// full disk must not look like a page that fitted.
//
static void endpager(void)
{
    if (pagerpid < 0) {
        if (fflush(stdout) == EOF || ferror(stdout))
            status = 1;
        return;
    }
    if (ferror(stdout)) // before the fclose: the stream is gone after it
        status = 1;
    if (fclose(stdout) == EOF)
        status = 1;
    while (wait((int *)0) > 0)
        ;
}

//
// The option parser, in place of getopt(3), which this libc has not got.  ../ls/ls.c is
// the model and ../man/man.c copied it before this did; unlike man's, a lone `-' is an
// OPERAND here and names the standard input.
//
static int options(int argc, char **argv)
{
    int i, ch;
    char *p;

    for (i = 1; i < argc; i++) {
        p = argv[i];
        if (p[0] != '-' || p[1] == '\0')
            break;
        if (p[1] == '-' && p[2] == '\0') {
            i++;
            break;
        }
        for (;;) {
            ch = *++p;
            if (ch == '\0')
                break;
            if (ch == 'p') {
                plain++;
            } else if (ch == 'm') {
                mono++;
            } else if (ch == 'P') {
                nopager++;
            } else if (ch == 'w') {
                // The rest of the cluster if there is one, else the next argument.
                if (p[1] != '\0')
                    width = atoi(p + 1);
                else if (++i < argc)
                    width = atoi(argv[i]);
                else
                    usage();
                wset++;
                break;
            } else {
                usage();
            }
        }
    }
    return i;
}

static void one(FILE *fp, const char *path)
{
    if (page(fp, path) < 0)
        status = 1;
}

int main(int argc, char **argv)
{
    FILE *fp;
    char *p;
    int i, n;

    i = options(argc, argv);
    if (!wset) {
        p = getenv("COLUMNS");
        if (p != 0)
            width = atoi(p);
        if (width <= 0)
            width = DEFWIDTH;
    }
    if (width < MINWIDTH)
        width = MINWIDTH;
    if (width > MAXWIDTH)
        width = MAXWIDTH;
    out_setup(width, plain, mono);
    startpager();

    if (i >= argc) {
        one(stdin, "-");
        endpager();
        return status;
    }

    // man -a hands this program every page that matched, so more than one is the ordinary
    // case and not a convenience: a blank line goes between them and each keeps its banner.
    for (n = 0; i < argc; i++) {
        if (strcmp(argv[i], "-") == 0) {
            if (n++ > 0)
                out_blank();
            one(stdin, "-");
            continue;
        }
        fp = fopen(argv[i], "r");
        if (fp == 0) {
            fflush(stdout); // stderr is unbuffered: the two must interleave as written
            perror(argv[i]);
            status = 1;
            continue;
        }
        if (n++ > 0)
            out_blank();
        one(fp, argv[i]);
        fclose(fp);
    }
    endpager();
    return status;
}
