//
// C compiler driver for the BESM-6.
//
// A host tool that turns C source into BESM-6 a.out objects/executables by
// driving the toolchain pipeline, one sub-tool per stage:
//
//     b6cpp     preprocess    .c  -> .i
//     vparse    parse         .i  -> .ast
//     vlower    lower + opt   .ast-> .tac   (-t besm6)
//     vgenbesm6 code gen      .tac-> .s
//     b6as      assemble      .s  -> .o
//     b6ld      link          .o  -> a.out
//
// and P2C through a compiler of one pass, which the machine has too:
//
//     b6cpp   preprocess    .p2c-> .i
//     b6ccom  compile       .i  -> .s
//
// Input files are dispatched by suffix: .c runs the full pipeline, .p2c is
// preprocessed, compiled by ccom and assembled, .S is
// preprocessed assembly (cpp -> as), .s is assembled directly, and .o is passed
// straight to the linker.
//
// Selection of the last stage to run is controlled by -E (stop after cpp),
// -S (stop after codegen, emit assembly) and -c (stop after as, emit object).
// With none of those, the objects are linked into an executable.  -Sbemsh and
// -Smadlen behave like -S but also select the vgenbesm6 assembly dialect.
//
// This is a modern rewrite of the original Unix v7 cc(1) driver: the pipeline
// and tool names are new, and the argument handling, temp-file management and
// process spawning have been rewritten in C11.
//
// THESE SOURCES ARE BUILT TWICE, as b6cc for the build machine and as the BESM-6's
// own /usr/bin/cc (task C9e, cmd/README.md).  The only difference between the two is
// the profile below -- where the sub-tools, the headers and the libraries live --
// and the one thing the machine cannot do, which is compile C: vparse, vlower
// and vgenbesm6 belong to the external vcc compiler and are not on the image.  README.md, "Building for the BESM-6", is the account.
//
#include <errno.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

//
// THE PATH PROFILE, keyed on the `besm6' macro b6cpp always predefines, exactly as
// cmd/cpp, cmd/as and cmd/ld key their size profiles.
//
// On the build machine the toolchain is one installation among many, so every tool
// carries a `b6' prefix to keep it apart from the host's own cpp/as/ld, and the
// prefixes are searched in the order `make install' writes them.  ON THE MACHINE
// ITSELF there is no ~/.local, no /usr/local and no other toolchain to be confused
// with: the tools are /usr/bin/{cpp,as,ld} where tasks C9a-C9d put them, the
// headers are /usr/include and the libraries /lib -- which is where v7 kept both.
//
// The B6CPP-style environment overrides are NOT keyed and must not be: they are
// how a test points either build at a tool that is not on its search path, and the
// agreement suite in rootfs/test depends on it.
//
#ifdef besm6
#   define TOOL(n) n // /usr/bin/cpp
#   define INCDIR   "/usr/include"
#   define LIBDIR   "/lib"
#else
#   define TOOL(n) "b6" n // ~/.local/bin/b6cpp
#endif

// The three passes of vcc, host only; their overrides are vcc's own driver's.
#define PARSE "vparse"
#define LOWER "vlower"
#define CODEGEN "vgenbesm6"

static char *progname = "cc"; // diagnostic prefix: basename of argv[0]

//
// A growable vector of C strings, used for argument lists and file lists.
// The stored pointers are borrowed unless noted; the vector owns only its
// backing array, freed with vec_free().
//
struct vec {
    char **data;
    size_t len;
    size_t cap;
};

static void vec_push(struct vec *v, char *s)
{
    if (v->len == v->cap) {
        v->cap = v->cap ? v->cap * 2 : 8;
        v->data = realloc(v->data, v->cap * sizeof(*v->data));
        if (!v->data) {
            fprintf(stderr, "%s: error: out of memory\n", progname);
            exit(1);
        }
    }
    v->data[v->len++] = s;
}

static void vec_free(struct vec *v)
{
    free(v->data);
    v->data = NULL;
    v->len = v->cap = 0;
}

//
// Parsed command-line state.
//
static bool opt_c;      // -c: compile/assemble only, no link
static bool opt_S;      // -S: compile to assembly only
static bool opt_E;      // -E: preprocess only
static bool opt_g;      // -g: request debug info (a no-op; README.md, "Reserved options")
static bool opt_O;      // -O: request optimization (a no-op; README.md, "Reserved options")
static bool opt_v;         // -v: echo each sub-command before running it
static bool opt_nostdlib;  // -nostdlib: skip the library dirs, crt0.o and both -l's
static bool opt_nostdinc;  // -nostdinc: skip the standard system include dir
static char *outfile;      // -o NAME: explicit output name
static char *codegen_dialect;  // -Sbemsh/-Smadlen: dialect flag for vgenbesm6, or NULL

static struct vec sources;   // input .c/.s files to compile
static struct vec objects;   // .o (and produced) files to link
static struct vec cppflags;  // -D/-I/-U pass-throughs for the preprocessor
static struct vec ldflags;   // -L/-l pass-throughs for the linker
static struct vec tmpfiles;  // temp files to unlink on exit
static struct vec owned;     // heap-allocated file names to free on exit

static bool linked_p2c;  // a .p2c was compiled: the link needs -lccom

static int errflag;  // set nonzero on any failure; becomes the exit status

//
// Take ownership of a heap-allocated string so it is freed at exit.  Every
// generated file name flows through here; the sources/objects/tmpfiles vectors
// only ever borrow these pointers.  Returns its argument for convenient
// chaining, e.g. own(replace_suffix(src, "o")).
//
static char *own(char *s)
{
    if (s)
        vec_push(&owned, s);
    return s;
}

//
// Return a newly allocated (and owned) concatenation of two strings.
//
static char *concat(const char *a, const char *b)
{
    size_t n = strlen(a) + strlen(b) + 1;
    char *s = malloc(n);
    if (!s) {
        fprintf(stderr, "%s: error: out of memory\n", progname);
        exit(1);
    }
    snprintf(s, n, "%s%s", a, b);
    return own(s);
}

//
// Report an error, printf-style, prefixed with "cc: ".  Records the failure
// but does not exit; the driver decides whether to keep going.
//
static void error(const char *fmt, ...)
{
    va_list ap;

    va_start(ap, fmt);
    fprintf(stderr, "%s: error: ", progname);
    vfprintf(stderr, fmt, ap);
    va_end(ap);
    fprintf(stderr, "\n");
    errflag = 1;
}

//
// Remove every temp file we created.  Registered with atexit(), so it also
// runs on error paths that call exit().
//
static void cleanup(void)
{
    for (size_t i = 0; i < tmpfiles.len; i++)
        unlink(tmpfiles.data[i]);
    for (size_t i = 0; i < owned.len; i++)
        free(owned.data[i]);
    vec_free(&tmpfiles);
    vec_free(&owned);
}

//
// Return a pointer to the file-name suffix character after the final '.', or
// 0 if the name has no extension.  E.g. suffix_of("foo/bar.c") == 'c'.
//
static char suffix_of(const char *name)
{
    const char *dot = strrchr(name, '.');
    if (!dot || strchr(dot, '/'))
        return 0;
    return dot[1] ? dot[1] : 0;
}

//
// True if `name` ends in .p2c, which suffix_of() cannot tell from .p.
//
static bool is_p2c(const char *name)
{
    size_t n = strlen(name);
    return n > 4 && strcmp(name + n - 4, ".p2c") == 0;
}

//
// Return a newly allocated copy of the base name of `name` (path stripped)
// with its suffix replaced by `.suf`.  Used to derive default output names,
// e.g. replace_suffix("src/foo.c", "o") == "foo.o".
//
static char *replace_suffix(const char *name, const char *suf)
{
    const char *slash = strrchr(name, '/');
    const char *base = slash ? slash + 1 : name;
    const char *dot = strrchr(base, '.');
    size_t stem = dot ? (size_t)(dot - base) : strlen(base);

    char *out = malloc(stem + strlen(suf) + 2);
    if (!out) {
        error("out of memory");
        exit(1);
    }
    memcpy(out, base, stem);
    out[stem] = '.';
    strcpy(out + stem + 1, suf);
    return out;
}

//
// True if `a` and `b` name the same existing file (same device + inode).  Used
// to avoid clobbering a .S source on a case-insensitive filesystem, where the
// derived .s output resolves to the same file.  Returns false if either path
// cannot be stat()ed -- there is nothing to clobber yet.
//
static bool same_file(const char *a, const char *b)
{
    struct stat sa, sb;
    if (stat(a, &sa) != 0 || stat(b, &sb) != 0)
        return false;
    return sa.st_dev == sb.st_dev && sa.st_ino == sb.st_ino;
}

//
// Create a temporary file whose name ends in `.suf`, register it for cleanup,
// and return its (heap-allocated) path.  Uses mkstemps(3) rather than mkstemp(3)
// because the suffix is the point: every stage of the pipeline is a file whose
// extension says what is in it.  The returned fd is closed immediately since the
// sub-tool reopens the path by name.
//
static char *make_temp(const char *suf)
{
    const char *dir = getenv("TMPDIR");
    if (!dir || !*dir)
        dir = "/tmp";

    size_t n = strlen(dir) + strlen(suf) + sizeof("/ccXXXXXX.");
    char *path = malloc(n);
    if (!path) {
        error("out of memory");
        exit(1);
    }
    snprintf(path, n, "%s/ccXXXXXX.%s", dir, suf);

    int fd = mkstemps(path, (int)strlen(suf) + 1);
    if (fd < 0) {
        error("cannot create temporary file: %s", strerror(errno));
        exit(1);
    }
    close(fd);
    vec_push(&tmpfiles, path);
    return own(path);
}

//
// Locate a sub-tool.  Resolution order:
//   1. the per-tool environment override, if set (e.g. B6CPP);
//   2. <dir>/<name> for dir in the profile's search path -- ~/.local/bin then
//      /usr/local/bin on the host, /usr/bin on the machine itself.
// Returns a heap-allocated path, or NULL if not found.
//
static char *find_tool(const char *envvar, const char *name)
{
    const char *override = getenv(envvar);
    if (override && *override)
        return strdup(override);

#ifdef besm6
    // One directory, and no $HOME to expand into it: /usr/bin is where every
    // program of task C9 was staged and where the shell's own default PATH looks
    // (":/bin:/usr/bin", cmd/sh/msg.c).
    const char *dirs[1];
    int nd      = 0;
    dirs[nd++]  = "/usr/bin";
#else
    const char *home = getenv("HOME");
    const char *dirs[3];
    int nd = 0;
    char localbin[1024];
    if (home && *home) {
        snprintf(localbin, sizeof(localbin), "%s/.local/bin", home);
        dirs[nd++] = localbin;
    }
    dirs[nd++] = "/usr/local/bin";
#endif

    for (int i = 0; i < nd; i++) {
        size_t n = strlen(dirs[i]) + strlen(name) + 2;
        char *path = malloc(n);
        if (!path) {
            error("out of memory");
            exit(1);
        }
        snprintf(path, n, "%s/%s", dirs[i], name);
        if (access(path, X_OK) == 0)
            return path;
        free(path);
    }
    return NULL;
}

//
// The lookups below search two installations.  On the host the prefixes are fixed
// by convention -- ~/.local first, then /usr/local -- and share/besm6 under either
// is this repo's: the top-level CMake puts include/ there, lib/libc libc.a and
// crt0.o.  share/vcc/besm6 is the external vcc compiler's: the ten freestanding
// headers and libruntime.a.  On the machine both are /usr/include and /lib, and
// there is no search at all.  A missing file here means a step of the bootstrap
// has not been run (see the README), never that the search order is wrong.
//

#ifndef besm6
//
// Return <prefix>/<rel> for the first prefix, ~/.local then /usr/local, where it
// exists; heap-allocated and NOT owned (the caller frees it), or NULL.
//
static char *find_share(const char *rel)
{
    const char *home     = getenv("HOME");
    const char *dirs[2]  = { NULL, "/usr/local" };
    char localdir[1024];
    if (home && *home) {
        snprintf(localdir, sizeof(localdir), "%s/.local", home);
        dirs[0] = localdir;
    }
    for (int i = 0; i < 2; i++) {
        if (!dirs[i])
            continue;
        size_t n   = strlen(dirs[i]) + strlen(rel) + 2;
        char *path = malloc(n);
        if (!path) {
            error("out of memory");
            exit(1);
        }
        snprintf(path, n, "%s/%s", dirs[i], rel);
        if (access(path, X_OK) == 0)
            return path;
        free(path);
    }
    return NULL;
}
#endif

//
// Return the default besm6 include directory: /usr/include on the machine, and
// <prefix>/share/besm6/include on the host.  Heap-allocated, or NULL if it cannot
// be determined.
//
static char *besm6_include_dir(void)
{
#ifdef besm6
    char *path = strdup(INCDIR);
    if (path && access(path, X_OK) == 0)
        return path;
    free(path);
    return NULL;
#else
    return find_share("share/besm6/include");
#endif
}

//
// Return vcc's freestanding header directory, <prefix>/share/vcc/besm6/include;
// searched after besm6_include_dir().  NULL on the machine, where /usr/include
// holds both halves.
//
static char *vcc_include_dir(void)
{
#ifdef besm6
    return NULL;
#else
    return find_share("share/vcc/besm6/include");
#endif
}

//
// Locate the crt0 startup object: /lib/crt0.o on the machine, where v7 kept it
// too.  On the host the order mirrors besm6_include_dir():
//   1. <HOME>/.local/share/besm6/lib/crt0.o, if it exists;
//   2. /usr/local/share/besm6/lib/crt0.o, if it exists.
// Returns a heap-allocated (and owned) full path, or NULL if none is present.
//
static char *find_crt0(void)
{
#ifdef besm6
    char *path = concat(LIBDIR, "/crt0.o");
    if (access(path, R_OK) == 0)
        return path;
    return NULL;
#else
    const char *home = getenv("HOME");
    if (home && *home) {
        char *path = concat(home, "/.local/share/besm6/lib/crt0.o");
        if (access(path, R_OK) == 0)
            return path;
    }
    char *fallback = concat("/usr/local/share/besm6/lib", "/crt0.o");
    if (access(fallback, R_OK) == 0)
        return fallback;
    return NULL;
#endif
}

//
// Append the standard BESM-6 library search directories to `av` as glued -L
// flags: the one /lib on the machine, and on the host both prefixes checked
// independently -- unlike besm6_include_dir(), <HOME>/.local/share/besm6/lib and
// /usr/local/share/besm6/lib are each added if they exist -- then vcc's
// share/vcc/besm6/lib, for libruntime.a.  Suppressed by -nostdlib (the caller
// decides).
//
static void add_default_libdirs(struct vec *av)
{
#ifdef besm6
    if (access(LIBDIR, X_OK) == 0)
        vec_push(av, own(strdup("-L" LIBDIR)));
#else
    const char *home = getenv("HOME");
    if (home && *home) {
        char *dir = concat(home, "/.local/share/besm6/lib");
        if (access(dir, X_OK) == 0)
            vec_push(av, concat("-L", dir));
    }
    if (access("/usr/local/share/besm6/lib", X_OK) == 0)
        vec_push(av, own(strdup("-L/usr/local/share/besm6/lib")));
    char *rt = find_share("share/vcc/besm6/lib");
    if (rt) {
        vec_push(av, concat("-L", rt));
        free(rt);
    }
#endif
}

//
// Spawn `tool` with argument vector `argv` (NULL-terminated) and wait for it.
// Returns the child's exit status: 0 on success, nonzero on failure.  With
// -v, the command line is echoed first.
//
// FORK, EXECV AND WAIT -- which is what v7's own cc(1) did, and what this kernel
// can do.  There is no posix_spawn() here and no waitpid(): <sys/wait.h> records
// that the only gate is the argument-less wait(2), with no wait3() and no WNOHANG.
// The host build takes the same three calls rather than keeping posix_spawn behind
// an `#if besm6' -- the driver has one child in flight at a time, so the loop below
// is exact on both, and a second implementation would be a second thing to be
// wrong.  Only the fflush is the machine's: stdout is buffered, and the fork would
// otherwise give the child a copy of whatever -v had put in the buffer.
//
static int run(const char *tool, char *const argv[])
{
    if (opt_v) {
        for (char *const *p = argv; *p; p++)
            printf("%s ", *p);
        putchar('\n');
    }
    fflush(stdout);

    pid_t pid = fork();
    if (pid < 0) {
        error("cannot run %s: %s", tool, strerror(errno));
        return 1;
    }
    if (pid == 0) {
        execv(tool, argv);
        // Only reached if the exec failed.  _exit(), not exit(): this is a copy of
        // the parent, and letting it flush the parent's buffers or run the parent's
        // atexit() handlers would unlink the very temp files still in use.
        fprintf(stderr, "%s: error: cannot run %s: %s\n", progname, tool, strerror(errno));
        fflush(stderr);
        _exit(127);
    }

    // wait(2) names no child, so take deaths until this one's comes back.  Nothing
    // else of ours is running, but a stray child of a sub-tool would land here.
    int status = 0;
    pid_t w;
    while ((w = wait(&status)) != pid) {
        if (w < 0) {
            if (errno == EINTR)
                continue;
            error("wait failed: %s", strerror(errno));
            return 1;
        }
    }
    if (WIFSIGNALED(status)) {
        error("%s killed by signal %d", tool, WTERMSIG(status));
        return 1;
    }
    if (WIFEXITED(status) && WEXITSTATUS(status) != 0) {
        error("%s exited with status %d", tool, WEXITSTATUS(status));
        return WEXITSTATUS(status);
    }
    return 0;
}

//
// Run the preprocessor: b6cpp [cppflags] -I<besm6-include> -I<vcc-include> in out.
// Line markers are kept: vparse and ccom understand them and map diagnostics
// back to the original source.  Returns 0 on success.
//
static int run_cpp(const char *in, const char *out)
{
    char *tool = find_tool("B6CPP", TOOL("cpp"));
    if (!tool) {
        error("cannot find %s", TOOL("cpp"));
        return 1;
    }
    // The standard system include dirs are added automatically unless -nostdinc:
    // ours first, so the hosted headers are this repo's, then vcc's freestanding ten.
    char *incdir = opt_nostdinc ? NULL : besm6_include_dir();
    char *vccinc = opt_nostdinc ? NULL : vcc_include_dir();

    struct vec av = { 0 };
    vec_push(&av, tool);
    for (size_t i = 0; i < cppflags.len; i++)
        vec_push(&av, cppflags.data[i]);
    // b6cpp wants the search directory glued to the flag: -Ipath, not -I path.
    if (incdir)
        vec_push(&av, concat("-I", incdir));
    if (vccinc)
        vec_push(&av, concat("-I", vccinc));
    vec_push(&av, (char *)in);
    vec_push(&av, (char *)out);
    vec_push(&av, NULL);

    int rc = run(tool, av.data);
    vec_free(&av);
    free(tool);
    free(incdir);
    free(vccinc);
    return rc;
}

//
// Run a compiler pass: <tool> [flag ...] in out, the flags taken from `flags`, a
// NULL-terminated list or NULL.  `envvar` and `name` name the sub-tool for
// find_tool().  Returns 0 on success.
//
static int run_pass(const char *envvar, const char *name, char *const flags[], const char *in,
                    const char *out)
{
    char *tool = find_tool(envvar, name);
    if (!tool) {
        error("cannot find %s", name);
        return 1;
    }
    struct vec av = { 0 };
    vec_push(&av, tool);
    for (char *const *f = flags; f && *f; f++)
        vec_push(&av, *f);
    vec_push(&av, (char *)in);
    vec_push(&av, (char *)out);
    vec_push(&av, NULL);
    int rc = run(tool, av.data);
    vec_free(&av);
    free(tool);
    return rc;
}

//
// Run the assembler: b6as -o out in.  Returns 0 on success.
//
static int run_as(const char *in, const char *out)
{
    char *tool = find_tool("B6AS", TOOL("as"));
    if (!tool) {
        error("cannot find %s", TOOL("as"));
        return 1;
    }
    char *av[] = { tool, "-X", "-o", (char *)out, (char *)in, NULL };
    int rc = run(tool, av);
    free(tool);
    return rc;
}

//
// Compile one source file through the pipeline up to the stage selected by the
// -E/-S/-c flags.  A .c file runs the full pipeline; a .S file is preprocessed
// assembly (cpp -> as); a .s file only needs assembling.  A produced object file
// is appended to `objects` so a later link step can pick it up.  Returns 0 on
// success.
//
static int compile_one(const char *src)
{
    char suf = suffix_of(src);

    // A .s file only needs assembling; a .o file is already an object.
    if (suf == 's') {
        if (opt_E || opt_S)
            return 0;
        char *obj = own(outfile && opt_c ? strdup(outfile) : replace_suffix(src, "o"));
        int rc = run_as(src, obj);
        vec_push(&objects, obj);
        return rc;
    }

    // A .S file is assembly that must be preprocessed first: cpp -> as.  b6as
    // treats the resulting "# line" markers as comments, so run_cpp's output
    // feeds straight into the assembler.
    if (suf == 'S') {
        // Where the preprocessed assembly goes depends on the stop stage.
        const char *sfile;
        if (opt_E)
            sfile = own(outfile ? strdup(outfile) : replace_suffix(src, "i"));
        else if (opt_S)
            sfile = own(outfile ? strdup(outfile) : replace_suffix(src, "s"));
        else
            sfile = make_temp("s");

        // Guard against overwriting the source on a case-insensitive filesystem,
        // where replace_suffix("foo.S", "s") == "foo.s" names the same file.
        if ((opt_E || opt_S) && same_file(src, sfile)) {
            error("%s: refusing to overwrite input; use -o", src);
            return 1;
        }

        if (run_cpp(src, sfile) != 0)
            return 1;
        if (opt_E || opt_S)
            return 0;

        // Assemble the preprocessed output: .s -> .o
        char *obj = own(outfile && opt_c ? strdup(outfile) : replace_suffix(src, "o"));
        int rc = run_as(sfile, obj);
        vec_push(&objects, obj);
        return rc;
    }

    // P2C: cpp -> ccom (ccom1, ccom2 on the machine) -> as.
    if (is_p2c(src)) {
        if (codegen_dialect && !opt_E) {
            error("%s: P2C compiles to .s only", src);
            return 1;
        }
        const char *ifile =
            opt_E ? own(outfile ? strdup(outfile) : replace_suffix(src, "i")) : make_temp("i");
        if (run_cpp(src, ifile) != 0)
            return 1;
        if (opt_E)
            return 0;
        const char *sfile =
            opt_S ? own(outfile ? strdup(outfile) : replace_suffix(src, "s")) : make_temp("s");
#ifdef besm6
        // Two passes through the intermediate representation: ccom1 parses,
        // ccom2 generates (cmd/ccom/README.md, "Two passes").  B6CCOM names a
        // one-pass compiler to run instead, as b6ccom is on the host.
        if (getenv("B6CCOM")) {
            if (run_pass("B6CCOM", "ccom", NULL, ifile, sfile) != 0)
                return 1;
        } else {
            const char *irfile = make_temp("ir");
            if (run_pass("B6CCOM1", "ccom1", NULL, ifile, irfile) != 0 ||
                run_pass("B6CCOM2", "ccom2", NULL, irfile, sfile) != 0)
                return 1;
        }
#else
        if (run_pass("B6CCOM", TOOL("ccom"), NULL, ifile, sfile) != 0)
            return 1;
#endif
        if (opt_S)
            return 0;

        char *obj = own(outfile && opt_c ? strdup(outfile) : replace_suffix(src, "o"));
        int rc = run_as(sfile, obj);
        vec_push(&objects, obj);
        linked_p2c = true;
        return rc;
    }

    if (suf != 'c') {
        error("don't know how to compile %s", src);
        return 1;
    }

#ifdef besm6
    // AND THIS IS AS FAR AS THE MACHINE GOES.  The compiler proper is three
    // programs of the external vcc compiler, which this one cannot build for the
    // target, so vparse and its two fellows are not here and never will be looked
    // for.  Say that outright -- before the preprocessor runs, so
    // that a source which cannot be compiled is not first half-processed, and
    // instead of letting the search report a missing file as though installing one
    // were the answer.  README.md, "It cannot compile C", has the whole of it.
    if (!opt_E) {
        error("%s: cannot compile C on this machine -- the parse, lower and codegen "
              "passes are not here.  -E works, and so do .p2c, .s, .S and .o inputs.",
              src);
        return 1;
    }
#endif

    // Preprocess: .c -> .i
    const char *ifile;
    if (opt_E)
        ifile = own(outfile ? strdup(outfile) : replace_suffix(src, "i"));
    else
        ifile = make_temp("i");
    if (run_cpp(src, ifile) != 0)
        return 1;
    if (opt_E)
        return 0;

#ifdef besm6
    // Unreachable: the guard at the head of this arm took every path but -E, and
    // -E returned just above.
    return 1;
#else
    // Parse and lower: .i -> .ast -> .tac
    const char *astfile = make_temp("ast");
    if (run_pass("VCC_PARSE", PARSE, NULL, ifile, astfile) != 0)
        return 1;
    const char *tacfile      = make_temp("tac");
    char *const lowerflags[] = { "-t", "besm6", NULL };
    if (run_pass("VCC_LOWER", LOWER, lowerflags, astfile, tacfile) != 0)
        return 1;

    // Code generation: .tac -> .s (or .madlen/.bemsh for the -Smadlen/-Sbemsh
    // dialects, so the derived name reflects the assembly dialect emitted).  A plain
    // -S passes no dialect flag, and vgenbesm6 writes b6as's own.
    const char *asmsuf = codegen_dialect ? codegen_dialect + 2 : "s";
    const char *asmfile =
        opt_S ? own(outfile ? strdup(outfile) : replace_suffix(src, asmsuf)) : make_temp("s");
    char *const genflags[] = { codegen_dialect, NULL };
    if (run_pass("VCC_GEN", CODEGEN, genflags, tacfile, asmfile) != 0)
        return 1;
    if (opt_S)
        return 0;

    // Assemble: .s -> .o
    char *obj = own(outfile && opt_c ? strdup(outfile) : replace_suffix(src, "o"));
    int rc = run_as(asmfile, obj);
    vec_push(&objects, obj);
    return rc;
#endif // besm6
}

//
// Link all collected objects into an executable via b6ld.
//
// Unless -nostdlib is given, the crt0 startup object (which provides the
// _start entry point) is located in the standard library directories and
// linked first; a missing crt0.o is a fatal error.  Two implicit archives
// close the line, ours then the compiler's, and libccom.a goes before them if
// there was any P2C to compile.  See README.md, "Linking".
// Returns 0 on success.
//
static int link_objects(void)
{
    char *tool = find_tool("B6LD", TOOL("ld"));
    if (!tool) {
        error("cannot find %s", TOOL("ld"));
        return 1;
    }

    struct vec av = { 0 };
    vec_push(&av, tool);
    vec_push(&av, "-X");
    vec_push(&av, "-e");
    vec_push(&av, "_start");
    vec_push(&av, "-o");
    vec_push(&av, outfile ? outfile : (char *)"a.out");
    // Standard library search dirs come before the objects; -nostdlib skips them.
    if (!opt_nostdlib)
        add_default_libdirs(&av);
    // The crt0 startup object leads the link so its _start comes first; skipped
    // by -nostdlib, fatal if it cannot be found.
    if (!opt_nostdlib) {
        char *crt0 = find_crt0();
        if (!crt0) {
            // Almost always the bootstrap, not a wish for a freestanding link:
            // crt0.o is built and installed by lib/libc, so it is absent until
            // `make -C lib install' has run at least once.
            error("crt0.o not found in the standard library directories "
                  "(~/.local or /usr/local share/besm6/lib); run `make -C lib && "
                  "make -C lib install' to build and install the C library, or "
                  "use -nostdlib to link without it");
            vec_free(&av);
            free(tool);
            return 1;
        }
        vec_push(&av, crt0);
    }
    for (size_t i = 0; i < objects.len; i++)
        vec_push(&av, objects.data[i]);
    // User -L/-l flags follow the objects so user-named libraries resolve their
    // references (conventional link order).
    for (size_t i = 0; i < ldflags.len; i++)
        vec_push(&av, ldflags.data[i]);
    // The implicit C library, then the compiler's helper archive, unless
    // -nostdlib asked for a freestanding link.  libruntime.a is LAST, and the
    // order is not cosmetic: b6ld scans an archive once, in order, and libc
    // calls the b$* helpers while no helper calls back into libc.
    // libccom.a comes before both, and only for P2C: its setjmp replaces libc's.
    if (!opt_nostdlib) {
        if (linked_p2c)
            vec_push(&av, "-lccom");
        vec_push(&av, "-lc");
        vec_push(&av, "-lruntime");
    }
    vec_push(&av, NULL);

    int rc = run(tool, av.data);
    vec_free(&av);
    free(tool);
    return rc;
}

static void usage(void)
{
    printf("Usage:\n");
    printf("    %s [options] file...\n", progname);
    printf("Options:\n");
    printf("    -c              Compile and assemble, but do not link\n");
    printf("    -S              Compile only; emit assembly (.s)\n");
    printf("    -Sbemsh         Like -S, but emit Bemsh-dialect assembly\n");
    printf("    -Smadlen        Like -S, but emit Madlen-dialect assembly\n");
    printf("    -E              Preprocess only; write to output or .i\n");
    printf("    -o file         Set output file name\n");
    printf("    -O              Optimize (reserved; currently a no-op)\n");
    printf("    -g              Emit debug info (reserved; currently a no-op)\n");
    printf("    -v              Verbose: echo each sub-command\n");
    printf("    -Dname[=val]    Predefine a preprocessor macro\n");
    printf("    -Uname          Undefine a preprocessor macro\n");
    printf("    -Ipath          Add a header search directory\n");
    printf("    -Lpath          Add a library search directory (for the linker)\n");
    printf("    -lname          Link against library libname (for the linker)\n");
    printf("    -nostdlib       Do not use the standard library dirs, crt0.o, -lc or -lruntime\n");
    printf("    -nostdinc       Do not add the standard system include directory\n");
    printf("Inputs are dispatched by suffix: .c, .p2c (preprocess + compile), "
           ".S (preprocess + assemble), .s (assemble), .o (link).\n");
    exit(1);
}

int main(int argc, char *argv[])
{
    // Derive the diagnostic prefix from argv[0]'s basename (fallback "cc").
    if (argc > 0 && argv[0] && argv[0][0]) {
        char *slash = strrchr(argv[0], '/');
        progname    = slash ? slash + 1 : argv[0];
    }

    atexit(cleanup);

    for (int i = 1; i < argc; i++) {
        char *arg = argv[i];
        if (arg[0] != '-' || arg[1] == '\0') {
            vec_push(&sources, arg);
            continue;
        }
        // Multi-character options that the single-letter switch would misread.
        if (strcmp(arg, "-nostdlib") == 0) {
            opt_nostdlib = true;
            continue;
        }
        if (strcmp(arg, "-nostdinc") == 0) {
            opt_nostdinc = true;
            continue;
        }
        switch (arg[1]) {
        case 'c':
            opt_c = true;
            break;
        case 'S':
            opt_S = true;
            if (arg[2] == '\0')
                break; // plain -S: codegen default dialect
            if (strcmp(arg + 2, "bemsh") == 0)
                codegen_dialect = "--bemsh";
            else if (strcmp(arg + 2, "madlen") == 0)
                codegen_dialect = "--madlen";
            else {
                error("unknown option %s", arg);
                usage();
            }
            break;
        case 'E':
            opt_E = true;
            break;
        case 'O':
            opt_O = true;
            break;
        case 'g':
            opt_g = true;
            break;
        case 'v':
            opt_v = true;
            break;
        case 'o':
            if (arg[2]) {
                outfile = arg + 2; // -ofile
            } else if (i + 1 < argc) {
                outfile = argv[++i]; // -o file
            } else {
                error("-o requires a file name");
                usage();
            }
            break;
        case 'D':
        case 'U':
        case 'I':
            // Pass through to the preprocessor.  b6cpp requires the value glued
            // to the flag (-DNAME), so fold the separated form (-D NAME) into
            // one token.
            if (arg[2]) {
                vec_push(&cppflags, arg);
            } else if (i + 1 < argc) {
                const char flag[3] = { '-', arg[1], '\0' };
                vec_push(&cppflags, concat(flag, argv[++i]));
            } else {
                error("%s requires an argument", arg);
                usage();
            }
            break;
        case 'L':
        case 'l':
            // Pass through to the linker.  Fold the separated form (-L dir) into
            // one glued token, matching the -D/-I handling above.
            if (arg[2]) {
                vec_push(&ldflags, arg);
            } else if (i + 1 < argc) {
                const char flag[3] = { '-', arg[1], '\0' };
                vec_push(&ldflags, concat(flag, argv[++i]));
            } else {
                error("%s requires an argument", arg);
                usage();
            }
            break;
        default:
            error("unknown option %s", arg);
            usage();
        }
    }

    if (sources.len == 0) {
        error("no input files");
        usage();
    }
    if ((opt_E || opt_S || opt_c) && outfile && sources.len > 1) {
        error("cannot specify -o with -c, -S or -E and multiple input files");
        return 1;
    }

    // Compile each source; a failure on one file skips the link step but does
    // not abort the remaining compilations.
    bool compiled_ok = true;
    for (size_t i = 0; i < sources.len; i++) {
        if (suffix_of(sources.data[i]) == 'o') {
            vec_push(&objects, sources.data[i]);
            continue;
        }
        if (compile_one(sources.data[i]) != 0)
            compiled_ok = false;
    }

    // Link unless we stopped early or a compile failed.
    if (compiled_ok && !opt_c && !opt_S && !opt_E && objects.len > 0)
        link_objects();

    vec_free(&sources);
    vec_free(&objects);
    vec_free(&cppflags);
    vec_free(&ldflags);
    return errflag ? 1 : 0;
}
