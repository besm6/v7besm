//
// C preprocessor: directive dispatch, #include, and -D/-U/builtin setup.
//
#include <fcntl.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "intern.h"

//
// The files that said "#pragma once", by device and inode: a name tells nothing,
// since one file is reached as "x.h", "./x.h" or through another -I directory.
//
static struct {
    dev_t dev;
    ino_t ino;
} once_files[MAXONCE];
static int once_count;

// Has the file open on fd said "#pragma once"?
static int is_once_file(int fd)
{
    struct stat st;
    int i;

    if (fstat(fd, &st) < 0)
        return 0;
    for (i = 0; i < once_count; i++)
        if (once_files[i].dev == st.st_dev && once_files[i].ino == st.st_ino)
            return 1;
    return 0;
}

// Remember the file open on fd as included once.
static void add_once_file(int fd)
{
    struct stat st;

    if (is_once_file(fd) || fstat(fd, &st) < 0)
        return;
    if (once_count >= MAXONCE) {
        pperror("too many '#pragma once' files");
        return;
    }
    once_files[once_count].dev   = st.st_dev;
    once_files[once_count++].ino = st.st_ino;
}

//
// Is the input assembly (a .S file, the driver defining __ASSEMBLER__)?  There a '#'
// that starts no directive starts a comment.
//
static int in_assembler(void)
{
    static char name[]      = "__ASSEMBLER__";
    const struct symtab *sp = lookup(name, 0);

    return sp->name && (unsigned char)sp->name[0] != DROP && sp->value;
}

//
// Handle a "#include" line.  Read the file name (either <name> or "name"),
// finish and flush the current line, then search for the file: <> names skip the
// current directory, "" names include it.  On success we open the file, push a
// new level on the include stack, save the current buffer contents aside (so we
// can resume the including file at end-of-file), and start reading the new file.
//
static char *do_include(char *p)
{
    int filok, inctype; // filok: file was opened; inctype: 0="" 1=<> 2=bad
    char *cp;
    char **dirp, *nfil;
    char filname[BUFSIZ];

    p  = skip_blanks(p);
    cp = filname;
    if (*cpp.tok_ptr++ == '<') { // special <> syntax
        inctype = 1;
        // §6.10.2p4 matches the <h-char-sequence> form BEFORE any macro
        // expansion, so the tokens between the angle brackets are taken
        // literally however they happen to be spelled.  The bump of false_level
        // is what says so: lookup_token expands only at level 0 (macro.c), and
        // without it a header whose basename is also a live macro was rewritten
        // -- `#define foo bar' turned `#include <foo.h>' into bar.h, and with a
        // FUNCTION-like macro of that name the directive was mangled outright
        // and dropped.  <assert.h> is the case that bites in practice: it
        // defines assert and is not guarded, so it is meant to be included a
        // second time.
        //
        // Only the two quoted forms are literal.  The computed form -- neither
        // < nor " here -- still expands, which is what reaches the `else' below
        // and is covered by Include.Computed.
        ++cpp.false_level;
        for (;;) {
            cpp.out_ptr = cpp.tok_ptr = p;
            p                         = scan_token(p);
            if (*cpp.tok_ptr == '\n') {
                --p;
                *cp = '\0';
                break;
            }
            if (*cpp.tok_ptr == '>') {
                *cp = '\0';
                break;
            }
            while (cpp.tok_ptr < p)
                *cp++ = *cpp.tok_ptr++;
        }
        --cpp.false_level;
    } else if (cpp.tok_ptr[-1] == '"') { // regular "" syntax
        inctype = 0;
        while (cpp.tok_ptr < p)
            *cp++ = *cpp.tok_ptr++;
        if (*--cp == '"')
            *cp = '\0';
    } else {
        pperror("expected \"FILENAME\" or <FILENAME> after '#include'", 0);
        inctype = 2;
    }
    // flush current file to \n , then write \n
    ++cpp.false_level;
    do {
        cpp.out_ptr = cpp.tok_ptr = p;
        p                         = scan_token(p);
    } while (*cpp.tok_ptr != '\n');
    --cpp.false_level;
    cpp.tok_ptr = p;
    flush_output();
    if (inctype == 2)
        return (p);
    // look for included file
    if (cpp.inc_level + 1 >= MAXINC) {
        pperror("'#include' nested more than %d deep", MAXINC - 1);
        return (p);
    }
    if ((nfil = cpp.side_ptr) > side_buf + SBSIZE - BUFSIZ) {
        pperror("the preprocessor is out of buffer space");
        exit_cpp();
    }
    // Try each directory on the search path in turn until one opens.
    filok = 0;
    for (dirp = cpp.search_dirs + inctype; *dirp; ++dirp) {
        if (filname[0] == '/' || **dirp == '\0')
            strcpy(nfil, filname);
        else {
            strcpy(nfil, *dirp);
            strcat(nfil, "/");
            strcat(nfil, filname);
        }
        if (0 < (cpp.inc_fd[cpp.inc_level + 1] = open(nfil, READ))) {
            if (is_once_file(cpp.inc_fd[cpp.inc_level + 1])) {
                close(cpp.inc_fd[cpp.inc_level + 1]); // #pragma once: already in
                return (p);
            }
            filok     = 1;
            cpp.in_fd = cpp.inc_fd[++cpp.inc_level];
            break;
        }
    }
    if (filok == 0)
        pperror("'%s' file not found", filname);
    else {
        cpp.line_no[cpp.inc_level]    = 1;
        cpp.trig_nhold[cpp.inc_level] = 0; // fresh file: no trigraph '?' carried in
        cpp.inc_file[cpp.inc_level] = cp = nfil;
        while (*cp++)
            ;
        cpp.side_ptr               = cp;
        cpp.inc_dir[cpp.inc_level] = cpp.search_dirs[0] = dir_of(save_string(nfil));
        emit_line_marker();
        // save current contents of buffer
        while (!AT_BUF_END(p))
            p = spill_buffer(p);
        cpp.inc_push_top[cpp.inc_level] = cpp.push_top;
    }
    return (p);
}

//
// Apply a command-line "-D name" or "-D name=value" option by turning it into
// text that looks exactly like the tail of a #define line and feeding it to
// do_define().  "name" alone becomes "name 1"; "name=value" becomes
// "name value".  Returns the created symbol.
//
struct symtab *define_symbol(const char *s)
{
    char buf[BUFSIZ];
    char *p;

    // make definition look exactly like end of #define line
    // copy to avoid running off end of world when param list is at end
    p = buf;
    while ((*p++ = *s++))
        ;
    p = buf;
    while (ISID(*p++))
        ; // skip first identifier
    if (*--p == '=') {
        *p++ = ' ';
        while (*p++)
            ;
    } else {
        s = " 1";
        while ((*p++ = *s++))
            ;
    }
    cpp.buf_end = p;
    *--p        = '\n';
    SET_SLOW_SCAN();
    do_define(buf);
    return (cpp.last_sym);
}

//
// Register a built-in directive keyword such as "define" or "ifdef" in the
// symbol table.  The name is stored with a leading SALT ('#') byte and a special
// hash seed so that directives live in their own corner of the table and never
// collide with ordinary macro names.  Returns the entry (saved in cpp.sym_*).
//
struct symtab *install_directive(const char *s)
{
    struct symtab *sp;

    cpp.hash_seed   = SALT;
    *cpp.side_ptr++ = SALT;
    sp              = define_symbol(s);
    --sp->name;
    cpp.hash_seed = 0;
    return (sp);
}

//
// Enter a new #if/#ifdef/#ifndef group.  "was_live" is nonzero when we are not
// already inside a skipped region; "taken" is nonzero when this group's opening
// branch is taken.  Push the per-group "already decided" flag -- eligible (0)
// only when the group is live and its opening branch was not taken -- and bump
// the taken/skipped counters accordingly.
//
static void enter_if(int was_live, int taken)
{
    if (taken)
        ++cpp.true_level;
    else
        ++cpp.false_level;
    if (cpp.if_top >= MAXIF) {
        pperror("too many nested conditional directives", 0);
        return; // matching #endif still unwinds via the level counters
    }
    ++cpp.if_top;
    cpp.if_taken[cpp.if_top] = (was_live && !taken) ? 0 : 1;
    cpp.if_line[cpp.if_top]  = cpp.dir_line;
    cpp.if_file[cpp.if_top]  = cpp.inc_file[cpp.inc_level];
}

//
// Act on one directive.  p is just past its '#', and cpp.tok_ptr at the end of the text
// before it.  We read the directive keyword, dispatch on which built-in it is (comparing
// the looked-up symbol against the cpp.sym_* handles), and act on it: #define,
// #include, the #if/#ifdef/#ifndef/#else/#endif conditional stack (tracked by
// true_level/false_level), #undef, and #line.  Returns the scan point after the line.
//
static char *do_directive(char *p)
{
    static char text[BUFSIZ]; // #line's file name, or #error's tokens
    const struct symtab *np; // the directive keyword's symbol-table entry

    cpp.dir_line  = cpp.line_no[cpp.inc_level];
    cpp.dir_level = cpp.inc_level;
    flush_output();
    SET_SLOW_SCAN();
    p              = skip_blanks(p);
    *--cpp.tok_ptr = SALT;
    cpp.out_ptr    = cpp.tok_ptr;
    ++cpp.false_level;
    np = lookup_token(cpp.tok_ptr, p, 0);
    --cpp.false_level;
    if (np == cpp.sym_define) { // define
        if (cpp.false_level == 0) {
            p = do_define(p);
            return p;
        }
    } else if (np == cpp.sym_include) { // include
        if (cpp.false_level == 0) {
            if (!cpp.in_call) {
                p = do_include(p);
                return p;
            }
            pperror("'#include' inside the arguments of macro '%s'", cpp.macro_name);
        }
    } else if (np == cpp.sym_ifndef) { // ifndef
        ++cpp.false_level;
        p  = skip_blanks(p);
        np = lookup_token(cpp.tok_ptr, p, 0);
        --cpp.false_level;
        {
            int was_live = (cpp.false_level == 0);
            enter_if(was_live, was_live && np->value == 0);
        }
    } else if (np == cpp.sym_ifdef) { // ifdef
        ++cpp.false_level;
        p  = skip_blanks(p);
        np = lookup_token(cpp.tok_ptr, p, 0);
        --cpp.false_level;
        {
            int was_live = (cpp.false_level == 0);
            enter_if(was_live, was_live && np->value != 0);
        }
    } else if (np == cpp.sym_endif) { // endif
        if (cpp.if_top == 0)
            pperror("'#endif' without '#if'", 0);
        else {
            if (cpp.false_level) {
                if (--cpp.false_level == 0)
                    emit_line_marker();
            } else if (cpp.true_level)
                --cpp.true_level;
            --cpp.if_top;
        }
    } else if (np == cpp.sym_elif) { // elif
        if (cpp.if_top == 0)
            pperror("'#elif' without '#if'", 0);
        else if (cpp.if_taken[cpp.if_top]) {
            // A branch was already taken (or the whole group is nested in a
            // skipped region): this #elif must not be taken.
            if (cpp.false_level == 0) {
                --cpp.true_level; // close the currently active branch
                ++cpp.false_level;
            }
            // else already skipping -- stay skipping
        } else {
            // Still eligible: the group's own skip is exactly one false_level,
            // so drop it and evaluate the #elif condition.
            cpp.scan_ptr = p;
            --cpp.false_level;
            if (eval_if()) {
                ++cpp.true_level;
                cpp.if_taken[cpp.if_top] = 1;
                // The lines skipped so far are not in the output.  The newline of this
                // one, already read, is still to be written.
                if (*cpp.tok_ptr == '\n')
                    --cpp.line_no[cpp.inc_level];
                emit_line_marker();
                if (*cpp.tok_ptr == '\n')
                    ++cpp.line_no[cpp.inc_level];
            } else
                ++cpp.false_level;
            p = cpp.scan_ptr;
        }
    } else if (np == cpp.sym_else) { // else
        if (cpp.if_top == 0)
            pperror("'#else' without '#if'", 0);
        else if (cpp.if_taken[cpp.if_top]) {
            // Some branch already taken: skip the #else branch.
            if (cpp.false_level == 0) {
                --cpp.true_level;
                ++cpp.false_level;
            }
        } else {
            // No branch taken yet: take the #else branch.
            --cpp.false_level;
            ++cpp.true_level;
            cpp.if_taken[cpp.if_top] = 1;
            emit_line_marker();
        }
    } else if (np == cpp.sym_undef) { // undefine
        if (cpp.false_level == 0) {
            struct symtab *usp;
            char saved;
            int is_def;
            ++cpp.false_level;
            p   = skip_blanks(p);
            usp = lookup_token(cpp.tok_ptr, p, 0); // look only, do not DROP yet
            // "defined" is never a table entry, so match it by token text.
            saved  = *p;
            *p     = '\0';
            is_def = (strcmp(cpp.tok_ptr, "defined") == 0);
            *p     = saved;
            if (is_def) // §6.10.8.4
                pperror("'defined' cannot be undefined");
            else if (usp->name && (unsigned char)usp->name[0] != DROP && usp->predefined)
                pperror("predefined macro '%s' cannot be undefined", usp->name);
            else
                lookup_token(cpp.tok_ptr, p, DROP);
            --cpp.false_level;
        }
    } else if (np == cpp.sym_if) { // if
        int was_live = (cpp.false_level == 0);
        int taken    = 0;
        if (was_live) {
            cpp.scan_ptr = p;
            taken        = eval_if();
            p            = cpp.scan_ptr;
        }
        enter_if(was_live, taken);
    } else if (np == cpp.sym_line) { // line (§6.10.4)
        if (cpp.false_level == 0) {
            // STATIC, like `text' above: this function is the top-level
            // loop, entered once from main() and never recursively, so these
            // are one buffer each for the life of the run -- and as automatics
            // they would sit under every macro expansion on the stack, which
            // is 4,096 words on the BESM-6 with nothing checking it.
            static char optext[BUFSIZ]; // raw operand text
            static char expbuf[BUFSIZ]; // operands after macro expansion
            char *cp, *e;

            // Collect the raw operand text up to end of line.  Reaching the
            // '\n' here counts the directive line (scan_token bumps line_no);
            // we set the presumed line number afterwards so it is not perturbed.
            p  = skip_blanks(p);
            cp = optext;
            while (*cpp.tok_ptr != '\n') {
                while (cpp.tok_ptr < p && cp < optext + sizeof(optext) - 1)
                    *cp++ = *cpp.tok_ptr++;
                cpp.out_ptr = cpp.tok_ptr = p;
                p                         = scan_token(p);
            }
            // Back p onto the terminating '\n' the last scan_token consumed:
            // the loop resumes with a FAST scan looking for "\n#", and a p
            // past that newline walks over the next line's directive.  It is
            // then counted twice, so the presumed line is set one low below.
            // README.md, "A directive after #line".
            p   = cpp.tok_ptr;
            *cp = '\0';
            // §6.10.4p5: the operands are macro-expanded before use.
            expand_text(optext, cp, expbuf, sizeof(expbuf));
            e = expbuf;
            while (*e == ' ' || *e == '\t')
                ++e;
            if (*e < '0' || *e > '9')
                pperror("expected a line number after '#line'",
                        0); // §6.10.4: first operand must be a digit sequence
            else {
                const char *fname = 0;
                int num           = (int)strtol(e, &e, 10);
                while (*e == ' ' || *e == '\t')
                    ++e;
                if (*e == '"') { // optional "file-name"
                    char *fp = text;
                    ++e;
                    while (*e && *e != '"' && fp < text + sizeof(text) - 1)
                        *fp++ = *e++;
                    *fp   = '\0';
                    fname = text;
                }
                // Update the presumed location that __LINE__/__FILE__ report.
                cpp.line_no[cpp.inc_level] = num;
                if (fname)
                    cpp.inc_file[cpp.inc_level] = save_string(fname);
                if (cpp.opt_no_lines == 0)
                    emit_line_marker();
                // ...and one low, the re-scanned newline bumping it back.
                --cpp.line_no[cpp.inc_level];
            }
            return p;
        }
    } else if (np == cpp.sym_error) { // error (§6.10.5)
        if (cpp.false_level == 0) {
            char *cp = text; // the diagnostic tokens, used literally

            p = skip_blanks(p);
            while (*cpp.tok_ptr != '\n') {
                while (cpp.tok_ptr < p && cp < text + sizeof(text) - 1)
                    *cp++ = *cpp.tok_ptr++;
                cpp.out_ptr = cpp.tok_ptr = p;
                p                         = scan_token(p);
            }
            *cp = '\0';
            pperror("#error %s", text); // text is a %s arg, so a '%' in it is harmless
            return p;
        }
        // Inside a skipped conditional group: inert; fall through to the
        // shared drain-to-'\n' loop below, like a skipped #define/#undef.
    } else if (np == cpp.sym_pragma) { // pragma (§6.10.6): accept, ignore unknown
        // "#pragma once" (not C11, but in every compiler) marks the file as
        // included; any other falls through to the shared drain, which swallows
        // the line without error (a conformant tool ignores unknown pragmas).
        if (cpp.false_level == 0) {
            ++cpp.false_level;
            p = skip_blanks(p);
            --cpp.false_level;
            if (p - cpp.tok_ptr == 4 && strncmp(cpp.tok_ptr, "once", 4) == 0)
                add_once_file(cpp.in_fd);
        }
    } else if (*++cpp.tok_ptr == '\n')
        cpp.out_ptr = cpp.tok_ptr; // allows blank line after #
    else if (!in_assembler())
        pperror("invalid preprocessing directive '#%.*s'", (int)(p - cpp.tok_ptr), cpp.tok_ptr);
    // else an assembler comment ("# text" in a .S file), dropped as GCC does
    // flush to lf
    ++cpp.false_level;
    while (*cpp.tok_ptr != '\n') {
        cpp.out_ptr = cpp.tok_ptr = p;
        p                         = scan_token(p);
    }
    --cpp.false_level;
    return p;
}

//
// The arguments of a macro call have reached a line that begins with '#'; p is at its
// start.  §6.10.3p11 leaves this undefined; as in GCC, the directives are obeyed.  Act on
// them all, passing over the groups they skip, and return the scan point after them.
//
char *call_directives(char *p)
{
    int paren_level = cpp.paren_level, call_line = cpp.call_line;
    char *call_file = cpp.call_file, *macro_name = cpp.macro_name;

    do {
        --cpp.false_level;   // it keeps the arguments from being expanded
        cpp.paren_level = 0; // the directive may call macros itself
        do {
            cpp.out_ptr = cpp.tok_ptr = p; // the newline is not output here
            SET_FAST_SCAN();
            p = scan_token(p); // to the '#', over a skipped group
            if (*cpp.tok_ptr == '\n')
                ++cpp.tok_ptr;
            p              = do_directive(p);
            cpp.macro_name = macro_name;
        } while (cpp.false_level != 0);
        cpp.dir_line = 0;
        cpp.out_ptr = cpp.tok_ptr = p;
        cpp.paren_level           = paren_level;
        cpp.call_line             = call_line;
        cpp.call_file             = call_file;
        ++cpp.false_level;
        SET_SLOW_SCAN();
    } while (directive_follows(&p));
    return p;
}

//
// The directive loop -- the top level of the preprocessor.  It scans the input;
// scan_token hands back control at the '#' that starts each directive line.  Text
// inside a false conditional branch is scanned but not emitted.  This function does
// not return.
//
char *process_directives(char *p)
{
    for (;;) {
        cpp.dir_line = 0;
        SET_FAST_SCAN();
        p = scan_token(p);
        if (*cpp.tok_ptr == '\n')
            ++cpp.tok_ptr;
        p = do_directive(p);
    }
}
