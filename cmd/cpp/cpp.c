// UNIX V7 source code: see /COPYRIGHT or www.tuhs.org for details.

//
// C preprocessor
// written by John F. Reiser
// July/August 1978
//
#include <errno.h>
#include <fcntl.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include "intern.h"

//
// The one and only instance of the preprocessor's mutable state, declared in
// defs.h.  Bundles what used to be ~40 file-scope globals.
//
struct cppstate cpp;

//
// The four large arrays, kept out of `cpp' so that no struct on this machine
// exceeds 4,096 words (defs.h says why).  Nothing else about them is special.
//
char arena[8 + BUFSIZ + BUFSIZ + 8];
char side_buf[SBSIZE];
struct symtab symbols[SYMSIZ];
struct symtab *paint_stack[MAXPAINT];

static int opt_nostdinc; // -nostdinc: do not search /usr/include

//
// Print the command-line help and the meaning of each option.
//
void usage()
{
    printf("Usage:\n");
    printf("    %s [options] [infile [outfile]]\n", cpp.prog_name ? cpp.prog_name : "cpp");
    printf("Options:\n");
    printf("    -I path             Add path to the search list for header files\n");
    printf("    -nostdinc           Do not search /usr/include\n");
    printf("    -D macro[=value]    Fake a definition at the beginning\n");
    printf("    -U macro            Undefine a macro at the beginning\n");
    printf("    -P                  Inhibit generation of line markers\n");
    printf("    -C                  Do not discard comments\n");
    printf("    -w                  Suppress warnings\n");
    printf("    -trigraphs          Translate trigraphs\n");
    printf("    -E                  Ignored for compatibility\n");
    printf("    --color=WHEN        Color diagnostics: always, never or auto (default)\n");
}

//
// The three startup phases, each a function of its own rather than a stretch of
// main().  That is not cosmetic here: main() stays on the stack for the whole
// run, under every macro expansion, and on the BESM-6 the frame it would need
// for all three at once is 500 words of the 4,096 there are -- see README.md,
// "Building for the BESM-6".  Split, each phase's frame is gone before the next
// begins, and main()'s is a handful of words.
//

//
// Build the scan tables: mark which bytes are identifier chars, digits, quotes,
// comment starters, whitespace, etc.  The scanner then classifies a character
// with a single table lookup.
//
static void build_scan_tables(void)
{
    int i, c;
    const char *p;

    p = "_ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789";
    while ((c = *p++)) {
        cpp.fast_tab[(unsigned char)c] |= IB | NB | SB;
        cpp.char_class[(unsigned char)c] = IDENT;
    }
    p = "0123456789.";
    while ((c = *p++)) {
        cpp.fast_tab[(unsigned char)c] |= NB | SB;
        cpp.char_class[(unsigned char)c] = NUMBR;
    }
    // High bytes (0x80-0xFF) are treated as identifier characters so UTF-8 names
    // like "длина" work.  NOT NB: they are never digits.  The six marker bytes
    // 0xF9-0xFE live in this range but valid UTF-8 never produces 0xF5-0xFF, so we
    // hand the whole range IB here and clear it back off the markers below.
    for (i = 0x80; i <= 0xFF; i++) {
        cpp.fast_tab[i] |= IB | SB;
        cpp.char_class[i] = IDENT;
    }
    p = "\n\"'/\\";
    while ((c = *p++))
        cpp.fast_tab[(unsigned char)c] |= SB;
    p = "\n\"'\\";
    while ((c = *p++))
        cpp.fast_tab[(unsigned char)c] |= QB;
    p = "*\n";
    while ((c = *p++))
        cpp.fast_tab[(unsigned char)c] |= CB;
    // Marker bytes sit in the high range just marked as identifier chars, so
    // assign (=, not |=) to clear the IB bit off them: a marker must never be
    // treated as an identifier character.
    cpp.fast_tab[WARN_MARK]        = WB;
    cpp.fast_tab[STRINGIZE_MARK]   = WB;
    cpp.fast_tab[PASTE_MARK]       = WB;
    cpp.fast_tab[COMMA_PASTE_MARK] = WB;
    // The blue-paint region-end marker only needs to stop the fast scanner (SB);
    // it must NOT carry WB/IB so the body-push loop and identifier scan ignore it.
    // So does the mark before a painted name.
    cpp.fast_tab[PAINT_END_MARK] = SB;
    cpp.fast_tab[NOEXPAND_MARK]  = SB;
    cpp.char_class[WARN_MARK] = cpp.char_class[STRINGIZE_MARK] = cpp.char_class[PASTE_MARK] =
        cpp.char_class[COMMA_PASTE_MARK]                       = cpp.char_class[PAINT_END_MARK] =
            cpp.char_class[NOEXPAND_MARK]                      = 0;
    cpp.fast_tab['\0'] |= CB | QB | SB | WB;
    for (i = ALFSIZ; --i >= 0;)
        cpp.slow_tab[i] = cpp.fast_tab[i] | SB;
    p = " \t\013\f\r"; // note no \n;	\v not legal for vertical tab?
    while ((c = *p++))
        cpp.char_class[(unsigned char)c] = BLANK;
}

//
// Parse the command line: options begin with '-', otherwise the argument is the
// input file (first) or output file (second).  A bare "-" holds either place for
// the standard stream.
//
static void parse_args(int argc, char *argv[])
{
    int i, nfiles = 0;

    cpp.inc_file[cpp.inc_level = 0] = "";
    for (i = 1; i < argc; i++) {
        switch (argv[i][0]) {
        case '-':
            switch (argv[i][1]) {
            case 'P':
                cpp.opt_no_lines++;
            case 'E':
                continue;
            case 'C':
                cpp.opt_keep_comments++;
                continue;
            case 'w':
                cpp.opt_no_warnings++;
                continue;
            case 't':
                if (strcmp(argv[i], "-trigraphs") == 0) {
                    cpp.opt_trigraphs++;
                    continue;
                }
                pperror("unknown option '%s'", argv[i]);
                exit(1);
            case 'n':
                if (strcmp(argv[i], "-nostdinc") == 0) {
                    opt_nostdinc++;
                    continue;
                }
                pperror("unknown option '%s'", argv[i]);
                exit(1);
            case '-':
                if (strncmp(argv[i], "--color=", 8) == 0) {
                    const char *when = argv[i] + 8;
                    if (strcmp(when, "always") == 0)
                        cpp.opt_color = 1;
                    else if (strcmp(when, "never") == 0)
                        cpp.opt_color = -1;
                    else if (strcmp(when, "auto") == 0)
                        cpp.opt_color = 0;
                    else {
                        pperror("invalid argument '%s' to '--color'", when);
                        exit(1);
                    }
                    continue;
                }
                pperror("unknown option '%s'", argv[i]);
                exit(1);
            case 'D':
                if (cpp.pre_defs_end >= cpp.pre_defs + NPREDEF) {
                    pperror("too many '-D' options; '%s' is ignored", argv[i]);
                    continue;
                }
                // ignore plain "-D" (no argument)
                if (*(argv[i] + 2))
                    *cpp.pre_defs_end++ = argv[i] + 2;
                continue;
            case 'U':
                if (cpp.pre_undefs_end >= cpp.pre_undefs + NPREDEF) {
                    pperror("too many '-U' options; '%s' is ignored", argv[i]);
                    continue;
                }
                *cpp.pre_undefs_end++ = argv[i] + 2;
                continue;
            case 'I':
                if (cpp.ndirs > MAXDIRS)
                    pperror("too many '-I' directories; '%s' is ignored", argv[i]);
                else
                    cpp.search_dirs[cpp.ndirs++] = argv[i] + 2;
                continue;
            case '\0':
                if (nfiles++ >= 2)
                    pperror("unexpected argument '%s'", argv[i]);
                continue;
            default:
                pperror("unknown option '%s'", argv[i]);
                exit(1);
            }
        default:
            if (nfiles++ == 0) {
                cpp.in_fd = open(argv[i], READ);
                if (cpp.in_fd < 0) {
                    pperror("cannot open '%s': %s", argv[i], strerror(errno));
                    exit(1);
                }
                cpp.inc_file[cpp.inc_level] = save_string(argv[i]);
                cpp.search_dirs[0] = cpp.inc_dir[cpp.inc_level] = dir_of(argv[i]);

                // too dangerous to have file name in same syntactic position
                // be input or output file depending on file redirections,
                // so force output to stdout, willy-nilly
                //      [i don't see what the problem is.  jfr]
                //
            } else if (nfiles == 2) {
                static char sobuf[BUFSIZ];
                cpp.out_file = fopen(argv[i], "w");
                if (!cpp.out_file) {
                    pperror("cannot create '%s': %s", argv[i], strerror(errno));
                    exit(1);
                }
                fclose(stdout);
                setbuffer(cpp.out_file, sobuf, sizeof(sobuf));
            } else
                pperror("unexpected argument '%s'", argv[i]);
        }
    }
    if (isatty(cpp.in_fd)) {
        usage();
        exit(1);
    }
}

//
// Finish the include search path, then register the built-in directives and the
// predefined macros -- including the -D and -U options staged by parse_args().
//
static void register_builtins(void)
{
    int i;
    char *tf, **cp2;

    // after user -I files here is the standard include directory
    if (!opt_nostdinc)
        cpp.search_dirs[cpp.ndirs++] = "/usr/include";
    cpp.search_dirs[cpp.ndirs++] = 0;
    cpp.sym_define               = install_directive("define");
    cpp.sym_undef                = install_directive("undef");
    cpp.sym_include              = install_directive("include");
    cpp.sym_elif                 = install_directive("elif");
    cpp.sym_else                 = install_directive("else");
    cpp.sym_endif                = install_directive("endif");
    cpp.sym_ifdef                = install_directive("ifdef");
    cpp.sym_ifndef               = install_directive("ifndef");
    cpp.sym_if                   = install_directive("if");
    cpp.sym_line                 = install_directive("line");
    cpp.sym_error                = install_directive("error");
    cpp.sym_pragma               = install_directive("pragma");
    for (i = sizeof(cpp.macro_bits) / sizeof(cpp.macro_bits[0]); --i >= 0;)
        cpp.macro_bits[i] = 0;
    // Unconditional: this preprocessor always targets the BESM-6, whatever it is
    // running on.  Its own sources tune themselves on `besm6' (defs.h).  Both are
    // ordinary and #undef'able (§6.10.8.4 applies to neither).
    define_symbol("besm6");
    define_symbol("__besm6__");
    cpp.sym_line_macro             = define_symbol("__LINE__");
    cpp.sym_file_macro             = define_symbol("__FILE__");
    cpp.sym_pragma_op              = define_symbol("_Pragma");
    cpp.sym_line_macro->predefined = 1; // §6.10.8.4: no #define/#undef
    cpp.sym_file_macro->predefined = 1;

    // C11 §6.10.8 standard predefined macros with fixed bodies.  Unlike
    // __LINE__/__FILE__ these need no per-expansion synthesis, so they are just
    // registered like ordinary macros.  Each is flagged predefined so §6.10.8.4
    // rejects any #define or #undef of it (including from a -D/-U option).
    define_symbol("__STDC__=1");
    cpp.last_sym->predefined = 1;
    define_symbol("__STDC_VERSION__=201112L");
    cpp.last_sym->predefined = 1;
    define_symbol("__STDC_HOSTED__=1");
    cpp.last_sym->predefined = 1;

    // C11 §6.10.8.3 conditional feature macros.  __STDC_HOSTED__ is 1 above, so
    // §4p6 would otherwise oblige this implementation to ship <complex.h>,
    // <stdatomic.h> and <threads.h>.  It does not and will not: the BESM-6 has
    // one native float format and no complex type, no atomic instructions, and
    // no threads under this kernel.  Announcing that here is what lets a
    // portable source #ifdef its way past all three instead of failing to find
    // a header.  __STDC_NO_VLA__ likewise: the front end has no variable-length
    // arrays.
    define_symbol("__STDC_NO_COMPLEX__=1");
    cpp.last_sym->predefined = 1;
    define_symbol("__STDC_NO_ATOMICS__=1");
    cpp.last_sym->predefined = 1;
    define_symbol("__STDC_NO_THREADS__=1");
    cpp.last_sym->predefined = 1;
    define_symbol("__STDC_NO_VLA__=1");
    cpp.last_sym->predefined = 1;
    {
        time_t now          = time((time_t *)0);
        const struct tm *tm = localtime(&now);
        char dtbuf[64];
        // "Mmm dd yyyy": %e is space-padded so days < 10 keep the 11-char shape.
        strftime(dtbuf, sizeof(dtbuf), "__DATE__=\"%b %e %Y\"", tm);
        define_symbol(dtbuf);
        cpp.last_sym->predefined = 1;
        strftime(dtbuf, sizeof(dtbuf), "__TIME__=\"%H:%M:%S\"", tm);
        define_symbol(dtbuf);
        cpp.last_sym->predefined = 1;
    }

    tf                          = cpp.inc_file[cpp.inc_level];
    cpp.inc_file[cpp.inc_level] = "command line";
    cpp.line_no[cpp.inc_level]  = 1;
    cp2                         = cpp.pre_defs;
    while (cp2 < cpp.pre_defs_end)
        define_symbol(*cp2++);
    cp2 = cpp.pre_undefs;
    while (cp2 < cpp.pre_undefs_end) {
        char *p;
        if ((p = find_char(*cp2, '=')))
            *p++ = '\0';
        lookup(*cp2++, DROP);
    }
    cpp.inc_file[cpp.inc_level] = tf;
}

//
// Program entry point.  Startup runs in a fixed order: seed the state fields
// that need a non-zero initial value, build the scan tables, parse the command
// line, register the built-ins, then set the buffer pointers and hand control to
// process_directives, which runs until end of input.  The process exit status is
// 1 after any error, else 0.
//
int main(int argc, char *argv[])
{
    // Fields that used to have static initializers referencing other fields;
    // set them up before anything runs (the instance is otherwise zeroed).
    cpp.side_ptr       = side_buf;
    cpp.pre_defs_end   = cpp.pre_defs;
    cpp.pre_undefs_end = cpp.pre_undefs;
    cpp.in_fd          = STDIN;
    cpp.ndirs          = 1;

    // Diagnostic prefix: the basename of argv[0] (fallback "cpp").
    cpp.prog_name = "cpp";
    if (argc > 0 && argv[0] && argv[0][0]) {
        char *slash   = strrchr(argv[0], '/');
        cpp.prog_name = slash ? slash + 1 : argv[0];
    }

    cpp.out_file = stdout;

    build_scan_tables();

    parse_args(argc, argv);

    // No reset of cpp.exit_code here: an error parse_args() reported (an
    // extraneous file name, a full -D table) must count toward the exit status.
    cpp.inc_fd[cpp.inc_level] = cpp.in_fd;

    register_builtins();

    cpp.buf_start = arena + 8;
    cpp.buf_mid   = cpp.buf_start + BUFSIZ;
    cpp.buf_end   = cpp.buf_mid + BUFSIZ;

    // Point the buffer cursors at the (empty) buffer and run the main loop.
    // The first refill inside process_directives reads the actual input.
    cpp.true_level  = 0;
    cpp.false_level = 0;
    cpp.line_no[0]  = 1;
    emit_line_marker();
    cpp.out_ptr = cpp.tok_ptr = cpp.buf_end;
    process_directives(cpp.buf_end);
    exit_cpp();
}
