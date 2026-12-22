//
// C preprocessor: macro definition, symbol table, and expansion.
//
#include <fcntl.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "intern.h"

// The implicit final formal of a variadic macro; a body reference to it is bound
// to all trailing arguments (§6.10.3).
static const char va_args_name[] = "__VA_ARGS__";

//
// Does formal-parameter name "a" equal the token in the buffer spanning
// [p1, p2)?  The token is not null-terminated, so we temporarily write a '\0' at
// p2, compare, then restore the byte.  Used when scanning a macro body to spot
// where a parameter name appears.
//
static int formal_matches(const char *a, const char *p1, char *p2)
{
    char c;
    int flag;
    c    = *p2;
    *p2  = '\0';
    flag = strcmp(a, p1);
    *p2  = c;
    return (flag == SAME);
}

//
// Is macro "sp" currently painted -- i.e. is its expansion region still being
// rescanned (§6.10.3.4)?  If so, a recurrence of its name is left un-expanded
// instead of looping.  The stack is small (bounded by the nesting of open
// expansions), so a linear scan is cheap.
//
static int macro_is_painted(const struct symtab *sp)
{
    int i;
    for (i = 0; i < cpp.paint_top; i++)
        if (paint_stack[i] == sp)
            return 1;
    return 0;
}

//
// Is the token in the buffer spanning [p1, p2) the name of a painted macro?  For the
// arguments of a call, where names are collected without being looked up.
//
static int token_is_painted(const char *p1, char *p2)
{
    int i;
    for (i = 0; i < cpp.paint_top; i++)
        if (formal_matches(paint_stack[i]->name, p1, p2))
            return 1;
    return 0;
}

//
// Push the byte c in front of the scan point p, making room if the buffer is full;
// return the new scan point.
//
static char *push_char(char *p, char c)
{
    if (AT_BUF_START(p)) {
        cpp.out_ptr = cpp.tok_ptr = p;
        p                         = spill_buffer(p);
    }
    *--p = c;
    return p;
}

//
// The text about to be pushed in front of the scan point p ends with the byte c.  If
// that is an identifier character and p is at a painted name, '##' fuses the two into
// a new token, which may expand: step over the name's mark.
//
static char *drop_fused_mark(char *p, char c)
{
    return (unsigned char)*p == NOEXPAND_MARK && ISID(c) ? p + 1 : p;
}

//
// In an argument's isolated prescan (expand_text), is p at the end of the argument --
// nothing but blanks, newlines and paint marks before its "\n#" sentinel?  A
// function-like macro name there is not an invocation: the argument is replaced as
// if it formed the rest of the file (§6.10.3.1), so the '(' may come only after
// substitution.  The search for '(' must not go on, or it takes the sentinel for a
// directive and reads the real input past it.
//
static int at_argument_end(const char *p)
{
    if (cpp.arg_depth == 0)
        return 0;
    while (*p == ' ' || *p == '\t' || *p == '\n' || (unsigned char)*p == PAINT_END_MARK)
        p++;
    return p == cpp.buf_end - 1 && *p == '#';
}

//
// Handle a "#define" line: parse the macro name, the optional parameter list,
// and the replacement text, and store it in the symbol table.
//
// The stored body is not copied verbatim: wherever a parameter name appears it
// is replaced by a two-byte marker (a parameter number followed by WARN_MARK) so that
// expand_macro can later splice in the actual arguments without re-parsing.  A
// redefinition that differs from the previous one draws a warning; an identical
// one is silently accepted and its space reclaimed.
//
char *do_define(char *p)
{
    char *formal[MAXFRM]; // formal[n] is name of nth formal
    char formtxt[BUFSIZ]; // space for formal names
    char *pin, *psav, *cf;
    char **pf = formal, **qf;
    int b, c, params;
    int variadic = 0; // set once a '...' formal is seen: last formal is __VA_ARGS__
    int va_num   = 0; // 1-based number of the variadic formal (the last one), else 0
    struct symtab *np;
    char *oldval, *oldsavch;
    char *hashpos = NULL;   // side-buffer position of a pending '#' (stringize) operator
    const char *body_start; // side-buffer position where the replacement text begins
    int paste_pending = 0;  // a '##' was just seen; its right operand pastes onto the left

    if (cpp.side_ptr > side_buf + SBSIZE - BUFSIZ) {
        pperror("macro definition is too long");
        return (p);
    }
    oldsavch = cpp.side_ptr; // to reclaim space if redefinition
    ++cpp.false_level;       // prevent macro expansion during 'define'
    p   = skip_blanks(p);
    pin = cpp.tok_ptr;
    if (cpp.char_class[(unsigned char)*pin] != IDENT) {
        ppwarn("macro name must be an identifier");
        while (*cpp.tok_ptr != '\n')
            p = skip_blanks(p);
        return (p);
    }
    np = lookup_token(pin, p, 1);
    // §6.10.8.4: "defined" is reserved and may not be used as a macro name.
    if (strcmp(np->name, "defined") == 0) {
        pperror("'defined' cannot be used as a macro name");
        while (*cpp.tok_ptr != '\n') // consume the rest of the line
            p = skip_blanks(p);
        --cpp.false_level;
        return (p);
    }
    // §6.10.8.4: a predefined macro may not be the subject of #define, whatever
    // the replacement list (so this precedes the identical-redefinition check).
    if (np->predefined) {
        pperror("predefined macro '%s' cannot be redefined", np->name);
        while (*cpp.tok_ptr != '\n')
            p = skip_blanks(p);
        --cpp.false_level;
        return (p);
    }
    if ((oldval = np->value))
        cpp.side_ptr = oldsavch; // was previously defined
    b  = 1;
    cf = pin;
    while (cf < p) { // update macro_bits
        c = *cf++;
        XMAC1(c, b, |=);
        b = (b + b) & 0xFF;
    }
    params      = 0;
    cpp.out_ptr = cpp.tok_ptr = p;
    p                         = scan_token(p);
    pin                       = cpp.tok_ptr;
    // If the name is immediately followed by '(' this is a function-like macro:
    // collect the parameter names into formal[] / formtxt.
    if (*pin == '(') {           // with parameters; identify the formals
        int prev_was_formal = 0; // previous token was a normal named formal
        cf                  = formtxt;
        for (;;) {
            p   = skip_blanks(p);
            pin = cpp.tok_ptr;
            if (*pin == '\n') {
                --cpp.line_no[cpp.inc_level];
                --p;
                pperror("missing ')' in the parameter list of macro '%s'", np->name);
                break;
            }
            if (*pin == ')')
                break;
            if (*pin == ',') {
                prev_was_formal = 0;
                continue;
            }
            if (*pin == '.' && pin[1] == '.' && pin[2] == '.') {
                // '...' : the variadic formal that binds all trailing arguments
                // (§6.10.3).  In slow scan the first '.' is a one-char token, so
                // step p over the other two.
                if (prev_was_formal) {
                    // GNU named varargs `#define P(args...)`: the identifier just
                    // before '...' becomes the variadic name; do not add a
                    // separate __VA_ARGS__ formal.
                    variadic        = 1;
                    prev_was_formal = 0;
                    p += 2;
                    continue;
                }
                // Anonymous C99 form `#define P(...)`: an implicit final formal
                // literally named __VA_ARGS__.
                if (pf >= &formal[MAXFRM])
                    pperror("macro '%s' has more than %d parameters", np->name, MAXFRM);
                else {
                    *pf++ = cf;
                    strcpy(cf, va_args_name);
                    cf += sizeof(va_args_name); // name plus its '\0'
                    ++params;
                }
                variadic = 1;
                p += 2;
                continue;
            }
            if (cpp.char_class[(unsigned char)*pin] != IDENT) {
                c  = *p;
                *p = '\0';
                pperror("invalid macro parameter '%s'", pin);
                *p              = c;
                prev_was_formal = 0;
            } else if (pf >= &formal[MAXFRM]) {
                c  = *p;
                *p = '\0';
                pperror("too many macro parameters at '%s'", pin);
                *p              = c;
                prev_was_formal = 0;
            } else {
                *pf++ = cf;
                while (pin < p)
                    *cf++ = *pin++;
                *cf++ = '\0';
                ++params;
                prev_was_formal = 1;
            }
        }
        if (params == 0)
            --params; // #define foo() ...
        if (variadic)
            va_num = params; // the variadic formal is always the last one
    } else if (*pin == '\n') {
        --cpp.line_no[cpp.inc_level];
        --p;
    }

    // remember beginning of macro body, so that we can
    // warn if a redefinition is different from old value.
    //
    oldsavch = psav = cpp.side_ptr;
    body_start      = psav;
    // Copy the replacement text into the side buffer, token by token, replacing
    // each occurrence of a parameter name (even inside string/char literals)
    // with the marker "<param number><WARN_MARK>".
    for (;;) { // accumulate definition until linefeed
        cpp.out_ptr = cpp.tok_ptr = p;
        p                         = scan_token(p);
        pin                       = cpp.tok_ptr;
        if (*pin == '\\' && pin[1] == '\n')
            continue; // ignore escaped lf
        if (*pin == '\n')
            break;
        if (params) { // mark the appearance of formals in the definiton
            int paste_now;
            // '##' (token paste), §6.10.3.3: its right operand is pasted directly
            // onto the left, so first strip any white space following the '##'.
            if (paste_pending && cpp.char_class[(unsigned char)*pin] == BLANK)
                continue;
            paste_now     = paste_pending; // is *this* token the right operand of a '##'?
            paste_pending = 0;
            // The '#' (stringize) operator, §6.10.3.2.  In a function-like macro
            // body a '#' must be followed by a parameter; the pair is replaced by
            // a stringize marker so expand_macro can quote the raw argument.  A
            // '#' not followed by a parameter is a constraint violation.
            if (hashpos != NULL) { // resolve the '#' seen in a previous iteration
                char *hp = hashpos;
                hashpos  = NULL;
                if (cpp.char_class[(unsigned char)*pin] == BLANK) {
                    hashpos = hp; // blanks between '#' and its parameter: keep waiting
                    while (pin < p)
                        *psav++ = *pin++;
                    continue;
                }
                if (*pin == '#' && (p - pin) == 1) { // '##' token-paste operator
                    psav = hp;                       // drop the pending '#'
                    while (psav > body_start && (psav[-1] == ' ' || psav[-1] == '\t'))
                        --psav; // strip white space preceding the '##'
                    if (psav <= body_start) {
                        pperror("'##' at start of macro replacement list");
                        continue; // no left operand to paste onto
                    }
                    if ((unsigned char)psav[-1] ==
                        WARN_MARK) // left operand is a parameter: keep it raw
                        psav[-1] = (char)PASTE_MARK;
                    paste_pending = 1; // the next token is the right operand
                    continue;
                }
                c = 0; // parameter number, or 0 if the token is not a formal
                if (cpp.char_class[(unsigned char)*pin] == IDENT)
                    for (qf = pf; --qf >= formal;)
                        if (formal_matches(*qf, pin, p)) {
                            c = qf - formal + 1;
                            break;
                        }
                if (c != 0) {     // '#' <parameter>: emit stringize marker
                    psav    = hp; // drop the '#' and any blanks after it
                    *psav++ = c;
                    *psav++ = (char)STRINGIZE_MARK;
                    pin     = p;
                    continue;
                }
                pperror("'#' is not followed by a macro parameter");
                // fall through: copy the current token, leaving the '#' literal
            } else if (*pin == '#' && (p - pin) == 1) { // a fresh '#': start waiting
                *psav++ = *pin++;
                hashpos = psav - 1;
                continue;
            }
            if (cpp.char_class[(unsigned char)*pin] == IDENT) {
                int num = 0; // resolved 1-based formal number, or 0 if not a formal
                for (qf = pf; --qf >= formal;) {
                    if (formal_matches(*qf, pin, p)) {
                        num = qf - formal + 1;
                        break;
                    }
                }
                // GNU named varargs: bare __VA_ARGS__ also refers to the trailing-
                // args formal, which may carry a user-chosen name (#define P(a...)).
                if (num == 0 && variadic && formal_matches(va_args_name, pin, p))
                    num = va_num;
                if (num != 0) {
                    // a '##' operand keeps its raw actual (PASTE_MARK); a plain
                    // parameter substitutes its expanded actual (WARN_MARK)
                    char mark = paste_now ? (char)PASTE_MARK : (char)WARN_MARK;
                    // GNU ", ## __VA_ARGS__" comma elision: when the '##' left
                    // operand is a literal comma and the right operand is the
                    // variadic formal, drop the comma here; expand_macro re-emits
                    // it only when the variadic actual is non-empty.
                    // cppcheck-suppress knownConditionTrueFalse ; va_num is set for a variadic
                    // macro
                    if (paste_now && num == va_num && // num != 0 here, so va_num != 0
                        psav > body_start && psav[-1] == ',') {
                        --psav;
                        mark = (char)COMMA_PASTE_MARK;
                    }
                    *psav++ = num;
                    *psav++ = mark;
                    pin     = p;
                } else if (!variadic && formal_matches(va_args_name, pin, p)) {
                    // §6.10.3p5: __VA_ARGS__ is legal only in a variadic macro.
                    pperror("'__VA_ARGS__' can only appear in a variadic macro");
                }
            } else if (*pin == '"' || *pin == '\'') { // inside quotation marks, too
                char quoc = *pin;
                for (*psav++ = *pin++; pin < p && *pin != quoc;) {
                    while (pin < p && !ISID(*pin))
                        *psav++ = *pin++;
                    cf = pin;
                    while (cf < p && ISID(*cf))
                        ++cf;
                    for (qf = pf; --qf >= formal;) {
                        if (formal_matches(*qf, pin, cf)) {
                            *psav++ = qf - formal + 1;
                            *psav++ = (char)WARN_MARK;
                            pin     = cf;
                            break;
                        }
                    }
                    while (pin < cf)
                        *psav++ = *pin++;
                }
            }
        } else if (cpp.char_class[(unsigned char)*pin] == IDENT &&
                   formal_matches(va_args_name, pin, p)) {
            // §6.10.3p5: __VA_ARGS__ must not appear in an object-like macro
            // (params == 0, so it is never variadic).
            pperror("'__VA_ARGS__' can only appear in a variadic macro");
        }
        while (pin < p)
            *psav++ = *pin++;
    }
    if (hashpos != NULL) // '#' at end of a function-like body, no parameter follows
        pperror("'#' is not followed by a macro parameter");
    if (paste_pending) // '##' at end of a function-like body, no right operand follows
        pperror("'##' at end of macro replacement list");
    *psav++ = variadic ? (params | VA_FLAG) : params;
    *psav++ = '\0';
    if ((cf = oldval) != NULL) { // redefinition
        --cf;                    // skip no. of params, which may be zero
        while (*--cf)
            ;                              // go back to the beginning
        if (0 != strcmp(++cf, oldsavch)) { // redefinition different from old
            --cpp.line_no[cpp.inc_level];
            pperror("'%s' macro redefined", np->name);
            ++cpp.line_no[cpp.inc_level];
            np->value = psav - 1;
        } else
            psav = oldsavch; // identical redef.; reclaim space
    } else
        np->value = psav - 1;
    --cpp.false_level;
    cpp.tok_ptr  = pin;
    cpp.side_ptr = psav;
    return (p);
}

//
// Find the null-terminated name "namep" in the symbol hash table and return its
// entry.  The name is hashed to a starting slot, then we probe backwards
// (wrapping around once) until we find the name or an empty slot.  "enterf"
// selects the behavior: >0 inserts the name if absent, DROP marks an existing
// entry deleted, 0 just looks.  The result is also cached in cpp.last_sym.
//
struct symtab *lookup(char *namep, int enterf)
{
    const char *np, *snp;
    int c, i;
    int around; // set once we have wrapped past slot 0, to detect a full table
    struct symtab *sp;

    // namep had better not be too long (currently, <=8 chars)
    np     = namep;
    around = 0;
    i      = cpp.hash_seed;
    while ((c = (unsigned char)*np++)) // cast: high UTF-8 bytes must not sign-extend
        i += i + c;
    c = i; // c=i for usage on pdp11
    c %= SYMSIZ;
    if (c < 0)
        c += SYMSIZ;
    sp = &symbols[c];
    while ((snp = sp->name)) {
        np = namep;
        while (*snp++ == *np) {
            if (*np++ == '\0') {
                if (enterf == DROP) {
                    sp->name[0] = DROP;
                    sp->value   = 0;
                }
                return (cpp.last_sym = sp);
            }
        }
        if (--sp < &symbols[0]) {
            if (around) {
                pperror("too many macros defined", 0);
                exit_cpp();
            } else {
                ++around;
                sp = &symbols[SYMSIZ - 1];
            }
        }
    }
    if (enterf > 0)
        sp->name = namep;
    return (cpp.last_sym = sp);
}

//
// Look up the token occupying the buffer span [p1, p2) -- the convenient form
// the scanner uses, since tokens in the buffer are not null-terminated.  We
// null-terminate temporarily, look it up over its full length (names are
// significant to their whole length, per C11 §5.2.4.1), then restore the byte.
// If it turns out to be a defined macro (and we are not in a skipped branch) it
// is expanded right away via expand_macro, and cpp.scan_ptr is set to where
// scanning should resume.  In a #if a painted name is an ordinary token instead.
//
struct symtab *lookup_token(char *p1, char *p2, int enterf)
{
    char c2;
    struct symtab *np;
    c2  = *p2;
    *p2 = '\0'; // mark end of token
    if (enterf == 1)
        p1 = save_string(p1);
    np  = lookup(p1, enterf);
    *p2 = c2;
    cpp.scan_ptr = 0;
    if (np->value != 0 && cpp.false_level == 0 && !(IN_SLOW_SCAN() && macro_is_painted(np))) {
        if (stack_room(ROOM_CALL))
            cpp.scan_ptr = expand_macro(p2, np);
        else
            pperror("the call of macro '%s' is nested too deep", np->name);
    }
    return (np);
}

//
// Stringize the raw argument text [a0,a1) into out[] as a string literal, per
// §6.10.3.2: drop leading/trailing white space, collapse each interior
// white-space run to a single space, and within a string- or character-literal
// spelling insert a '\' before every '"' and '\'.  The marks of painted names are
// not part of the spelling.  Returns the byte count.
//
static int stringize(const char *a0, const char *a1, char *out)
{
    char *w       = out;
    const char *s = a0;
    int quote     = 0; // 0 outside a literal, else the opening quote character
    int pending   = 0; // a collapsed space is owed before the next emitted char

    *w++ = '"';
    while (s < a1 && (*s == ' ' || *s == '\t' || *s == '\n'))
        ++s; // drop leading white space (never inside a literal here)
    while (s < a1) {
        char ch = *s;
        if (!quote && (unsigned char)ch == NOEXPAND_MARK) {
            ++s;
            continue;
        }
        if (!quote && (ch == ' ' || ch == '\t' || ch == '\n')) {
            pending = 1; // collapse the run; a lone space is emitted only if more follows
            ++s;
            continue;
        }
        if (pending) {
            *w++    = ' ';
            pending = 0;
        }
        if (quote) {
            if (ch == '\\') { // an escape sequence: backslash + the escaped char
                *w++ = '\\';
                *w++ = '\\';
                if (++s < a1) {
                    if (*s == '"' || *s == '\\')
                        *w++ = '\\';
                    *w++ = *s++;
                }
                continue;
            }
            if (ch == '"') { // '"' is escaped; it also closes a string literal
                *w++ = '\\';
                *w++ = '"';
                if (quote == '"')
                    quote = 0;
                ++s;
                continue;
            }
            if (ch == '\'') { // ''' is not escaped; it closes a char literal
                *w++ = '\'';
                if (quote == '\'')
                    quote = 0;
                ++s;
                continue;
            }
            *w++ = ch; // ordinary literal content (interior white space is significant)
            ++s;
            continue;
        }
        if (ch == '"' || ch == '\'') { // entering a literal spelling
            quote = ch;
            if (ch == '"')
                *w++ = '\\'; // the opening '"' is part of the spelling -> escaped
            *w++ = ch;
            ++s;
            continue;
        }
        *w++ = ch; // ordinary token char ('\' outside a literal is left unescaped)
        ++s;
    }
    *w++ = '"';
    return (int)(w - out);
}

//
// Copy the raw argument text [a0,a1) to out[cap] NUL-terminated, unexpanded --
// what expand_text falls back to on each of its give-up paths.  Returns NULL if out is too small.
//
static char *raw_text(const char *a0, const char *a1, char *out, int cap)
{
    char *w = out;

    while (a0 < a1 && w < out + cap - 1)
        *w++ = *a0++;
    *w = '\0';
    return a0 < a1 ? NULL : out;
}

//
// Expand the raw argument text [a0,a1) to its fully macro-expanded form and store
// it, NUL-terminated, at out[cap]; return out, or NULL if it did not fit and is cut short.  A
// normal parameter substitutes this *expanded* argument (§6.10.3.1p2), which is what lets the
// STR/XSTR stringize-through-indirection idiom yield the expanded value.  The engine is reused over
// an isolated buffer whose output is captured through a memory stream; every global the scanner
// touches is saved and restored around the run.
//
char *expand_text(const char *a0, const char *a1, char *out, int cap)
{
    char *subarena, *start;
    long n  = a1 - a0;
    char *w = out;

    if (n < 0)
        n = 0;
    // Too large to load with its sentinel without risking a refill from real
    // input: fall back to the raw (unexpanded) text.
    if (n > BUFSIZ - 8)
        return raw_text(a0, a1, out, cap);
    // The prescan is a recursion the input drives; past MAXARGDEPTH the argument
    // is substituted RAW instead.  A WARNING and not an error: the substituted
    // text is rescanned in the ordinary way afterwards, so for everything but a
    // '#'/'##' operand (which takes the raw actual regardless) the result is the
    // same text the prescan would have produced.  The region just past the
    // ceiling need not fault, and the exit status must not say it did.
    if (cpp.arg_depth >= MAXARGDEPTH) {
        if (!cpp.opt_no_warnings)
            ppwarn("an argument of macro '%s' is not pre-expanded: nesting deeper than %d",
                   cpp.macro_name, MAXARGDEPTH);
        return raw_text(a0, a1, out, cap);
    }

    if (!stack_room(ROOM_PRESCAN)) {
        if (!cpp.opt_no_warnings)
            ppwarn("an argument of macro '%s' is not pre-expanded: nested too deep",
                   cpp.macro_name);
        return raw_text(a0, a1, out, cap);
    }

    // The isolated buffer is HEAPED rather than automatic.  This function is on
    // the recursive path -- expand_macro calls it per parameter, it runs
    // scan_token, and that reaches expand_macro again for a macro call inside an
    // argument -- so an automatic array here is multiplied by the argument
    // nesting depth against a 4,096-word stack that nothing checks
    // (cmd/README.md §6; README.md, "Building for the BESM-6").  A failed malloc is a
    // diagnosable NULL; a blown stack on this machine is a wrong answer.
    subarena = malloc(8 + 2 * BUFSIZ + 8);
    if (subarena == NULL) {
        pperror("out of memory expanding an argument of macro '%s'", cpp.macro_name);
        return raw_text(a0, a1, out, cap);
    }
    start = subarena + 8 + BUFSIZ; // mirror the real arena: BUFSIZ of pushback headroom

    // Save engine state.
    char *s_buf_start = cpp.buf_start, *s_buf_mid = cpp.buf_mid, *s_buf_end = cpp.buf_end;
    char *s_out = cpp.out_ptr, *s_tok = cpp.tok_ptr, *s_scan = cpp.scan_ptr;
    char *s_scan_tab = cpp.scan_tab, *s_mac = cpp.macro_name, *s_rb = cpp.recur_bound;
    FILE *s_of  = cpp.out_file;
    int s_false = cpp.false_level, s_paren = cpp.paren_level;
    int s_rd = cpp.recur_depth, s_rba = cpp.recur_bound_adj;
    int s_ptop = cpp.push_top, s_ftop = cpp.free_top;
    int s_line = cpp.line_no[cpp.inc_level], s_nl = cpp.pending_nl;
    // The paint array is intentionally NOT cleared: a macro active in the outer
    // expansion stays painted during this argument prescan (§6.10.3.1).  Only the
    // top is saved/restored, so any region left open when the isolated scan stops
    // at its "\n#" sentinel is discarded instead of leaking.
    int s_ptaint = cpp.paint_top;

    char *mbuf  = NULL;
    size_t mlen = 0;
    int cut     = 0; // does the expansion not fit?
    FILE *mf    = open_memstream(&mbuf, &mlen);
    if (mf == NULL) { // capture unavailable: fall back to raw text
        free(subarena);
        return raw_text(a0, a1, out, cap);
    }

    // Load  raw + "\n#"  into the isolated buffer.  The "\n#" makes scan_token
    // return (it looks like the start of a directive) so we regain control.
    memcpy(start, a0, (size_t)n);
    start[n]      = '\n';
    start[n + 1]  = '#';
    start[n + 2]  = '\0';
    cpp.buf_start = subarena + 8;
    cpp.buf_mid   = start;
    cpp.buf_end   = start + n + 2;
    cpp.out_ptr = cpp.tok_ptr = start;
    cpp.out_file              = mf;
    cpp.false_level           = 0;
    cpp.paren_level           = 0;
    cpp.recur_depth           = 0;
    cpp.recur_bound           = start;
    cpp.recur_bound_adj       = 0;
    SET_FAST_SCAN();
    ++cpp.arg_depth;
    scan_token(start);
    --cpp.arg_depth;
    flush_output(); // push [out_ptr,tok_ptr) (the expanded text) into the memory stream
    fclose(mf);

    // Restore engine state.
    cpp.buf_start              = s_buf_start;
    cpp.buf_mid                = s_buf_mid;
    cpp.buf_end                = s_buf_end;
    cpp.out_ptr                = s_out;
    cpp.tok_ptr                = s_tok;
    cpp.scan_ptr               = s_scan;
    cpp.scan_tab               = s_scan_tab;
    cpp.macro_name             = s_mac;
    cpp.recur_bound            = s_rb;
    cpp.out_file               = s_of;
    cpp.false_level            = s_false;
    cpp.paren_level            = s_paren;
    cpp.recur_depth            = s_rd;
    cpp.recur_bound_adj        = s_rba;
    cpp.push_top               = s_ptop;
    cpp.free_top               = s_ftop;
    cpp.line_no[cpp.inc_level] = s_line;
    cpp.pending_nl             = s_nl; // owed to the real output, not to the captured one
    cpp.paint_top              = s_ptaint;

    // Copy the captured expansion (minus any trailing newline) into out.
    while (mlen > 0 && mbuf[mlen - 1] == '\n')
        --mlen;
    {
        size_t i;
        for (i = 0; i < mlen && w < out + cap - 1; i++)
            *w++ = mbuf[i];
        cut = i < mlen;
    }
    *w = '\0';
    free(mbuf);
    free(subarena);
    return cut ? NULL : out;
}

//
// Handle the C11 _Pragma("...") unary operator (§6.10.9).  p points just past the
// _Pragma name; the preceding text is already flushed.  We read the parenthesized
// string-literal argument, destringize it (drop the surrounding quotes, turn \"
// into " and \\ into \), and emit it as a "#pragma ..." line to the output,
// leaving the surrounding tokens intact.
//
static char *pragma_operator(char *p)
{
    // STATIC for the reason direct.c's #line buffers are: this is reached from
    // expand_macro, which nests, and a _Pragma cannot appear inside its own
    // argument, so one buffer for the run is enough.
    static char text[BUFSIZ]; // destringized pragma text
    char *w       = text;
    const char *s = 0, *e = 0;
    char *scan_tab = cpp.scan_tab; // the caller's scan mode, to go back to

    SET_SLOW_SCAN();
    ++cpp.false_level; // suppress expansion and keep flush_output inert
    do
        p = skip_blanks(p);
    while (*cpp.tok_ptr == '\n');
    if (*cpp.tok_ptr != '(') {
        pperror("expected '(' after '_Pragma'");
        goto done;
    }
    do
        p = skip_blanks(p);
    while (*cpp.tok_ptr == '\n');
    if (*cpp.tok_ptr != '"') {
        pperror("expected a string literal in '_Pragma'");
        goto done;
    }
    // destringize [tok_ptr, p): drop the quotes, unescaping the escaped
    // backslash and double-quote spellings
    s = cpp.tok_ptr + 1; // past the opening quote
    e = p - 1;           // the closing quote
    while (s < e && w < text + sizeof(text) - 1) {
        if (*s == '\\' && s + 1 < e && (s[1] == '"' || s[1] == '\\'))
            ++s;
        *w++ = *s++;
    }
    do
        p = skip_blanks(p);
    while (*cpp.tok_ptr == '\n');
    if (*cpp.tok_ptr != ')')
        pperror("expected ')' after the string in '_Pragma'");
done:
    *w = '\0';
    --cpp.false_level;
    cpp.scan_tab = scan_tab;
    cpp.out_ptr = cpp.tok_ptr = p;                 // drop the consumed _Pragma(...) region first
    fprintf(cpp.out_file, "\n#pragma %s\n", text); // then emit the directive line
    return (p);
}

//
// A call in a directive ends with its line.  Give the token just scanned back to the
// input, for the directive to see it: return a scan point in front of it.  A newline
// is no longer counted.
//
static char *unread_token(void)
{
    if (*cpp.tok_ptr == '\n' && cpp.at_newline) {
        cpp.at_newline = 0;
        --cpp.line_no[cpp.inc_level];
    }
    return cpp.tok_ptr;
}

//
// The token just scanned is a newline, and *p is past it.  Does the next line begin
// with a '#'?  *p moves if the buffer had to be refilled to tell.
//
int directive_follows(char **p)
{
    long n = 0; // blanks at the start of the line

    for (;;) {
        while (cpp.char_class[(unsigned char)(*p)[n]] == BLANK)
            ++n;
        if (!AT_BUF_END(*p + n))
            return (*p)[n] == '#';
        *p = refill_buffer(*p + n) - n;
    }
}

//
// A macro call, or a bare function-like name and the look-ahead past it, has been read
// from the line start_line on.  Return the number of lines it spans, for the caller to
// make up for in the output; or write the line marker that came due, and return 0.
// owed is pending_nl from before the call, which a splice inside it has changed.
//
static int end_call(int start_line, int owed)
{
    int lines = cpp.line_no[cpp.inc_level] - start_line;

    cpp.in_call    = 0;
    cpp.pending_nl = owed;
    if (!cpp.marker_due)
        return lines > 0 ? lines : 0;
    cpp.marker_due = 0;
    putc('\n', cpp.out_file);
    emit_line_marker();
    return 0;
}

//
// Is there room for n more bytes of arguments between p and end?  The first time there
// is not, say so and set *full: the rest of the call is then read but not stored.
//
static int args_fit(const char *p, const char *end, long n, int *full, const char *name)
{
    if (!*full && n > end - p) {
        pperror("the arguments of macro '%s' are too long", name);
        *full = 1;
    }
    return !*full;
}

//
// Expand a macro call.  sp is the macro; p points just past its name.  For a
// function-like macro we first scan the "(actual, actual, ...)" argument list.
// Then we push the stored body onto the front of the input (in reverse), and
// wherever the body has a parameter marker we push that argument's text instead
// -- so the generated text is simply rescanned by scan_token as if the user had
// typed it.  The built-ins __LINE__ and __FILE__ synthesize their body here.
//
// A recursion guard (recur_depth / recur_bound) stops a macro that expands to
// itself from looping forever.  Returns the new scan pointer.
//
char *expand_macro(char *p, struct symtab *sp)
{
    char *ca, *vp;
    int params;
    char *actual[MAXFRM];   // actual[n] is the raw text of the nth actual (for '#')
    char *expanded[MAXFRM]; // expanded[n] is its macro-expanded text (for normal use)
    // The three big scratch areas are ONE HEAP BLOCK, not automatic arrays: this
    // function is on the recursive path (see expand_text) and together they are
    // seven times BUFSIZ, against a 4,096-word stack that nothing checks.  Sliced
    // rather than malloc'ed three times because their lifetimes are identical.
    char *scratch;
    char *acttxt;                      // space for the raw actuals
    char *exptxt;                      // space for the expanded actuals
    char *scan_tab   = cpp.scan_tab;   // the caller's scan mode, to go back to
    int in_directive = IN_SLOW_SCAN(); // in a #if: the call may not leave the line
    int spans_lines  = !in_directive && cpp.arg_depth == 0; // it may take many lines
    int start_line   = cpp.line_no[cpp.inc_level];
    int owed;

    if (0 == (vp = sp->value))
        return (p);
    // §6.10.3.4: the name recurs inside its own (still-open) expansion.  Leave it
    // un-expanded ("blue paint"); the bytes in [tok_ptr, p) are flushed as text
    // and scanning resumes just past the name, so a function-like name here is not
    // treated as a call (its following '(...)' is emitted verbatim).  In an argument
    // the name is marked, as it will be rescanned where the macro is not painted.
    if (macro_is_painted(sp)) {
        if (cpp.arg_depth > 0) {
            flush_output();
            putc(NOEXPAND_MARK, cpp.out_file);
        }
        return (p);
    }
    if ((vp[-1] & 0xFF) != 0 && at_argument_end(p))
        return (p); // a function-like name ending an argument: rescanned after substitution
    if (cpp.paint_top >= MAXPAINT) {
        pperror("macro '%s' is nested more than %d deep", sp->name, MAXPAINT);
        return (p);
    }
    if ((p - cpp.recur_bound) <= cpp.recur_bound_adj) {
        if (++cpp.recur_depth > SYMSIZ) {
            pperror("macro '%s' expands into itself", sp->name);
            return (p);
        }
    } else
        cpp.recur_depth = 0; // level decreased
    cpp.recur_bound     = p;
    cpp.recur_bound_adj = 0; // new target for decrease in level
    cpp.macro_name      = sp->name;
    flush_output();
    owed = cpp.pending_nl;
    if (sp == cpp.sym_pragma_op) // _Pragma("...") operator (§6.10.9)
        return pragma_operator(p);
    scratch = malloc(ACTTXT_SIZE + EXPTXT_SIZE + STRBUF_SIZE);
    if (scratch == NULL) {
        pperror("out of memory expanding macro '%s'", sp->name);
        return (p); // leave the name un-expanded, as the blue-paint path does
    }
    acttxt = scratch;
    exptxt = acttxt + ACTTXT_SIZE;
    if (sp == cpp.sym_line_macro) {
        vp    = acttxt;
        *vp++ = '\0';
        sprintf(vp, "%d", cpp.line_no[cpp.inc_level]);
        while (*vp++)
            ;
    } else if (sp == cpp.sym_file_macro) {
        vp    = acttxt;
        *vp++ = '\0';
        sprintf(vp, "\"%s\"", cpp.inc_file[cpp.inc_level]);
        while (*vp++)
            ;
    }
    // Function-like macro: scan the parenthesized actual arguments, recording a
    // pointer to each one in actual[].  Expansion is suppressed while we do this.
    if (0 != (params = *--vp & 0xFF)) { // definition calls for params
        char **pa;
        int variadic;            // last formal is __VA_ARGS__: absorbs all trailing actuals
        int nformals;            // number of formals (incl. __VA_ARGS__)
        int takes;               // number of arguments it takes, for a message: none for foo()
        int full            = 0; // there is no more room for the arguments
        const char *act_end = acttxt + ACTTXT_SIZE;
        ca                  = acttxt;
        pa                  = actual;
        if (params == 0xFF) {
            params   = 1; // #define foo() ...
            variadic = 0;
        } else if (params & VA_FLAG) {
            params &= ~VA_FLAG; // last formal is __VA_ARGS__
            variadic = 1;
        } else
            variadic = 0;
        nformals = params;
        takes    = (*vp & 0xFF) == 0xFF ? 0 : nformals - variadic;
        SET_SLOW_SCAN();
        if (spans_lines)
            cpp.in_call = 1;
        ++cpp.false_level; // no expansion during search for actuals
        cpp.paren_level = -1;
        do
            p = skip_blanks(p); // skip \n too, but not a directive
        while (*cpp.tok_ptr == '\n' && !in_directive && !directive_follows(&p));
        if (*cpp.tok_ptr != '(') {
            // Function-like macro name not followed by '(': not an invocation.
            // Restore scan state and emit the name verbatim.  The name bytes
            // may be gone from the buffer (refill_buffer relocates it) and
            // there is no blue-paint yet, so we must not push the name back (it
            // would re-expand); write it straight to the output instead.
            cpp.paren_level = 0;
            --cpp.false_level;
            cpp.scan_tab = scan_tab;
            if (in_directive) {
                // The directive needs the name as a token: put it back, marked.
                const char *s = sp->name + strlen(sp->name);
                p             = push_char(unread_token(), ' ');
                while (s > sp->name)
                    p = push_char(p, *--s);
                p           = push_char(p, (char)NOEXPAND_MARK);
                cpp.out_ptr = cpp.tok_ptr = p;
                free(scratch);
                return (p);
            }
            fputs(sp->name, cpp.out_file);
            if (*cpp.tok_ptr == '\0')
                ++cpp.tok_ptr;  // step over refill_buffer's EOF sentinel
            p = unread_token(); // resume at the peeked token
            {
                int lines = spans_lines ? end_call(start_line, owed) : 0;
                if (lines == 0)
                    putc(' ', cpp.out_file); // separator so the next token can't fuse
                else {
                    while (--lines >= 0)
                        putc('\n', cpp.out_file);
                    put_newlines();
                }
            }
            cpp.out_ptr = p; // drop the (stale) name region
            free(scratch);
            return (p);
        }
        {
            cpp.call_line = cpp.line_no[cpp.inc_level];
            cpp.call_file = cpp.inc_file[cpp.inc_level];
            for (cpp.paren_level = 1; cpp.paren_level != 0;) {
                // The variadic argument (the last formal) absorbs the rest of the
                // list, so top-level commas do not end it (§6.10.3).
                int collecting_va = variadic && (pa - actual) == nformals - 1;
                int stored        = args_fit(ca, act_end, 1, &full, sp->name);
                if (stored)
                    *ca++ = '\0';
                for (;;) {
                    cpp.out_ptr = cpp.tok_ptr = p;
                    p                         = scan_token(p);
                    // The one newline in an argument being prescanned is its end.
                    if (*cpp.tok_ptr == '\n' && !spans_lines) {
                        cpp.paren_level = 0;
                        --cpp.false_level;
                        cpp.scan_tab = scan_tab;
                        p            = unread_token();
                        pperror("unterminated call of macro '%s'", sp->name);
                        if (in_directive)
                            p = push_char(p, '0'); // stands for the call
                        else
                            fputs(sp->name, cpp.out_file);
                        cpp.out_ptr = cpp.tok_ptr = p;
                        free(scratch);
                        return (p);
                    }
                    if (*cpp.tok_ptr == '(')
                        ++cpp.paren_level;
                    if (*cpp.tok_ptr == ')' && --cpp.paren_level == 0) {
                        --params;
                        break;
                    }
                    if (cpp.paren_level == 1 && *cpp.tok_ptr == ',' && !collecting_va) {
                        --params;
                        break;
                    }
                    if (*cpp.tok_ptr == '\n') {
                        // white space (§6.10.3p10); its line is counted
                        if (args_fit(ca, act_end, 1, &full, sp->name) && ca[-1] != ' ')
                            *ca++ = ' ';
                        if (directive_follows(&p))
                            p = call_directives(p);
                        continue;
                    }
                    // one more byte than the token, for a mark
                    if (!args_fit(ca, act_end, p - cpp.tok_ptr + 1, &full, sp->name))
                        continue;
                    // A painted name must stay so once the call has left the
                    // expansion that painted it.
                    if (cpp.char_class[(unsigned char)*cpp.tok_ptr] == IDENT &&
                        token_is_painted(cpp.tok_ptr, p))
                        *ca++ = (char)NOEXPAND_MARK;
                    while (cpp.tok_ptr < p)
                        *ca++ = *cpp.tok_ptr++;
                }
                if (pa < &actual[MAXFRM])
                    *pa++ = stored ? ca : &""[1];
                else if (nformals - params == MAXFRM + 1) // say it once
                    pperror("macro '%s' passed more than %d arguments", sp->name, MAXFRM);
            }
        }
        // A variadic macro may omit the trailing variadic argument entirely (GNU
        // extension); that leaves exactly the __VA_ARGS__ formal unfilled and is
        // not an error.  Any other count mismatch still is.
        if (params > 0 && !(variadic && params == 1))
            pperror("macro '%s' requires %s%d arguments, but only %d given", sp->name,
                    variadic ? "at least " : "", takes, nformals - params);
        else if (params < 0)
            pperror("macro '%s' passed %d arguments, but takes just %d", sp->name,
                    nformals - params, takes);
        while (--params >= 0)
            *pa++ = &""[1]; // null string for missing actuals
        --cpp.false_level;
        cpp.scan_tab = scan_tab;
        if (spans_lines) {
            int lines = end_call(start_line, owed);
            cpp.pending_nl += lines; // written after the rest of the line
        }
        // Pre-expand each raw actual into expanded[] so a normal parameter
        // substitutes the macro-expanded argument (a '#'/'##' operand keeps the
        // raw actual[]).  expanded[n] points just past its text, which is
        // preceded by a '\0', so the back-to-front push reads it like actual[].
        {
            int nact         = (int)(pa - actual), k;
            char *ep         = exptxt;
            const char *body = vp;
            // An argument the body takes only for '#' or '##', or not at all, is never
            // expanded, and nothing in it is diagnosed.
            for (k = 0; k < nact; k++)
                expanded[k] = NULL;
            for (;;) {
                while (!ISWARN(*--body))
                    ;
                if (*body == '\0')
                    break; // the beginning of the body
                if ((unsigned char)*body-- == WARN_MARK)
                    expanded[*body - 1] = exptxt; // used
            }
            for (k = 0; k < nact; k++) {
                const char *a1 = actual[k], *a0 = a1;
                if (expanded[k] == NULL)
                    continue;
                while (a0[-1] != '\0') // start of this raw actual's text
                    --a0;
                if (full || exptxt + EXPTXT_SIZE - ep < 2) { // room for two nuls
                    expanded[k] = &""[1];
                    if (!full && a1 > a0) {
                        full = 1;
                        pperror("the expanded arguments of macro '%s' are too long", sp->name);
                    }
                    continue;
                }
                *ep++ = '\0';
                if (expand_text(a0, a1, ep, (int)(exptxt + EXPTXT_SIZE - ep)) == NULL) {
                    full = 1;
                    pperror("the expanded arguments of macro '%s' are too long", sp->name);
                }
                ep += strlen(ep);
                expanded[k] = ep; // end pointer (leading '\0' stops the reader)
                ep++;
            }
        }
    }
    // Blue paint (§6.10.3.4): mark this macro active and push a region-end marker
    // first (so it becomes the last token of the pushed body).  Any recurrence of
    // the name while the region is open is left un-expanded; the marker un-paints
    // the macro when the scanner reaches it.  The per-macro-appears-once invariant
    // bounds paint_top by SYMSIZ; where MAXPAINT is less, it was checked above.
    paint_stack[cpp.paint_top++] = sp;
    p                            = push_char(p, (char)PAINT_END_MARK);
    // Push the body onto the front of the input, back to front, so it will be
    // rescanned.  A WARN_MARK means "insert actual argument N here" instead.
    for (;;) { // push definition onto front of input stack
        p = drop_fused_mark(p, vp[-1]);
        while (!ISWARN(*--vp))
            p = push_char(p, *vp);
        if ((unsigned char)*vp == WARN_MARK) { // insert the expanded actual param
            ca = expanded[*--vp - 1];
            while (*--ca)
                p = push_char(p, *ca);
        } else if ((unsigned char)*vp == STRINGIZE_MARK) { // '#param': push the quoted raw actual
            char *strbuf   = exptxt + EXPTXT_SIZE;         // the third slice of `scratch'
            const char *a1 = actual[*--vp - 1];
            const char *a0 = a1;
            const char *ce;
            while (a0[-1] != '\0') // walk back to the start of this actual's text
                --a0;
            ce = strbuf + stringize(a0, a1, strbuf);
            while (ce > strbuf) // push the built string back-to-front
                p = push_char(p, *--ce);
        } else if ((unsigned char)*vp ==
                   PASTE_MARK) { // '##' operand: push the RAW actual, unexpanded
            const char *a1 = actual[*--vp - 1];
            const char *a0 = a1;
            int fused;             // is the operand's last identifier being pasted to the next one?
            while (a0[-1] != '\0') // walk back to the start of this actual's text
                --a0;
            // without the blanks around it (the one after a comma), which would split
            // the pasted token
            while (a0 < a1 && (*a0 == ' ' || *a0 == '\t' || *a0 == '\n'))
                ++a0;
            while (a1 > a0 && (a1[-1] == ' ' || a1[-1] == '\t' || a1[-1] == '\n'))
                --a1;
            if (a1 > a0)
                p = drop_fused_mark(p, a1[-1]);
            fused = ISID(*p) != 0;
            while (a1 > a0) { // push it back-to-front, adjacent to its neighbor
                char c = *--a1;
                if (fused && !ISID(c)) {
                    fused = 0;
                    if ((unsigned char)c == NOEXPAND_MARK)
                        continue; // the pasted token is a new one, and may expand
                }
                p = push_char(p, c);
            }
        } else if ((unsigned char)*vp == COMMA_PASTE_MARK) { // GNU ", ## __VA_ARGS__": raw actual,
            const char *a1 = actual[*--vp - 1];              // with the comma dropped when empty
            const char *a0 = a1;
            while (a0[-1] != '\0') // walk back to the start of this actual's text
                --a0;
            if (a1 > a0) { // non-empty: push the actual, then re-emit the comma
                while (a1 > a0)
                    p = push_char(p, *--a1);
                p = push_char(p, ',');
            }
            // empty: push nothing -- the comma is elided.
        } else
            break;
    }
    cpp.out_ptr = cpp.tok_ptr = p;
    free(scratch);
    return (p);
}
