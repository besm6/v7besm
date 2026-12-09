# C compiler issues met by this port

This tree was compiled with [besm6/c-compiler](https://github.com/besm6/c-compiler/) (`b6parse`,
`b6lower`, `b6codegen`) until 2026-12-09, and has been compiled with
[vcc](https://github.com/sergev/vcc/) (`vparse`, `vlower`, `vgenbesm6`) since then. This is the
list of every defect the port met in the old compiler. Each one was checked against vcc on
2026-12-09, with the program shown compiled by `b6cc` and run under `b6sim`.

**Status:** all fixed. Ten were already right in vcc. Four were vcc's own and are fixed in vcc
(table rows 11, 12, 15 and 16). Each issue is a regression test in vcc,
[`backend/besm6/test/v7besm_issues_tests.cpp`](https://github.com/sergev/vcc/blob/main/backend/besm6/test/v7besm_issues_tests.cpp),
and the code here that had been written around them is natural C again.

| # | Issue | c-compiler | vcc | Code here that worked around it |
|---|---|---|---|---|
| 1 | Designated initializers | ignored, filled positionally, silently | right | `cmd/awk/proctab.c`, `cmd/as/main.c` |
| 2 | Unsuffixed octal/hex constant too big for `int` | stayed a negative `int` | `unsigned int` (§6.4.4.1p5) | `U` suffixes, kept |
| 3 | Enumerators when the `enum` specifier also declares a name | "Symbol not found" | right | none |
| 4 | Brace elision in an array of structs | "Cannot initialize aggregate type with scalar value" | right | `cmd/at/at.c`, `cmd/units/units.c` |
| 5 | String literal for a `char *` member in a struct initializer | taken to fail (really issue 4) | right | `cmd/awk/lib.c`; comments in `cmd/as/as.c`, `cmd/man/man.c`, `cmd/more/more.c` |
| 6 | Array of structs sized by its initializer | "get_size: Array size not specified" | right | `cmd/novi/test/test_terminal.c` |
| 7 | Bit-field widths | dropped before layout | right: truncated, signed fields sign-extend, packed | `cmd/make/defs.h` |
| 8 | `_Bool` | not lowered; no normalisation; one char wide | right, one word | fixed upstream in `2fcd322`; `lib/libcurses/README.md` |
| 9 | `char *` relationals | miscompared across words (fixed in c-compiler 2026-06) | right | int indices kept on purpose (`lib/libcurses/README.md`) |
| 10 | Constant shift folded at 32 bits (`1u << 36` gave `020`) | fixed in c-compiler | right | none |
| 11 | `sizeof expr` in an array bound | "Array size is not literal" | **was an internal error; fixed, vcc `f6a6779b`** | `cmd/ls/ls.c`, `cmd/more/more.c`, `cmd/wall/wall.c`, `lib/libc/gen/ttyname.c`, `lib/libc/gen/getlogin.c` |
| 12 | `?:` in an integer constant expression | — | **was not folded; fixed, vcc `551db74b`** | none |
| 13 | Negative array size from a constant expression, `x[1 - 2*1]` | accepted silently | **was accepted; now "array size must be positive", vcc `f6a6779b`** | `_Static_assert` used instead, kept (`include/sys/ino.h`, `kernel/machdep.c`) |
| 14 | `b$*` pointer helpers keeping their temporaries in `.bss` | not reentrant: a clock tick corrupted a pointer | on the stack | none (`doc/Besm6_Kernel_Reference.md`) |
| 15 | Flexible array member, `struct s { int n; char d[]; }` | — | **was an internal error; fixed, vcc `80e4b4d9`** | none |
| 16 | `offsetof` | — | **was a word index or fat-pointer bits; now `__builtin_offsetof`, vcc `5b4ef356`** | none |

What stays refused is refused on purpose:
- **Shadowing.** vcc refuses an inner declaration of a name already visible, permanently
  (`vcc/CLAUDE.md`). The renames in `cmd/more` and `cmd/ncheck` stay.
- **GNU case ranges** (`cmd/cpp/scan.c`). They are not C11.
- **Variable-length arrays.** vcc has none, and says so: "array size is not an integer constant
  expression (variable-length arrays are not supported)".
- **`extern struct mount mount[]` with `int mount(...)`** (`include/README.md`). It is a genuine
  constraint violation.

One thing found on the way is not fixed:
- **Signed→unsigned conversion reinterprets the word**, by vcc's design
  (`backend/besm6/Besm6_Data_Representation.md`): `(unsigned)-1` is 2⁴¹−1, not `UINT_MAX`, at
  run time and in a folded constant. A static `unsigned u = -1;` comes out 2⁴⁸−1, though, so
  the two disagree. Write `~0U` for all-ones.

---

## The programs

Each prints what C11 requires, which is what vcc prints. The expected output follows each
program.

### 1. Designated initializers

```c
int printf(char *, ...);
int a[4] = { [2] = 7, [0] = 5 };
struct p { int x, y, z; } v = { .z = 3, .x = 1 };
int main(void) {
    printf("%d %d %d %d\n", a[0], a[1], a[2], a[3]);
    printf("%d %d %d\n", v.x, v.y, v.z);
    return 0;
}
```

```
5 0 7 0
1 0 3
```

c-compiler printed `7 5 0 0` and `3 1 0`, with no diagnostic.

### 2. Big octal and hex constants

```c
int printf(char *, ...);
int f = 5;
_Static_assert(0x10000000000 > 1, "big");
int main(void) {
    printf("%d %d %d\n", 0x10000000000 > 1, 040000000000000 > 1, 0x10000000000U > 1);
    printf("%d\n", 0x10000000000 < 0);
    printf("%o %o\n", 0x1FFFFFFFFFD * f, 0x1FFFFFFFFFDU * f);
    return 0;
}
```

```
1 1 1
0
237777777777761 237777777777761
```

`int` is 41 bits, and `long` and `long long` are too, so the constant is `unsigned int`.
c-compiler printed `0 0 1`, `1` and a signed product, and failed the `_Static_assert`.

### 3. Enumerators with a declarator

```c
typedef enum { RED, GREEN, BLUE } colour;
int f(void) { return GREEN; }
typedef enum hue { HRED, HGREEN, HBLUE } hcolour;
enum sat { SRED, SGREEN, SBLUE } v = SBLUE;
int g(void) { enum { LRED, LGREEN } x = LGREEN; return x; }
```

`f()`, `HBLUE`, `v` and `g()` are 1, 2, 2 and 1. c-compiler stopped with "Symbol 'GREEN' not
found".

### 4–6. Struct arrays

```c
struct mo { int a; int b; } t[2] = { 1, 3, 2, 3 };             /* t[1].a is 2 */
struct pr { char *pname; int val; } prefix[] = { "kilo", 1000, "mega", 1000000, 0 };
struct nv { char *n; int v; } mixed[] = { { "e", 5 }, "f", 6 }; /* mixed[1].n is "f" */
struct k { int a; char *s; int want[3]; } tests[] = { { 1, "x", { 1, 2, 3 } }, /* … */ };
```

`sizeof prefix / sizeof prefix[0]` is 3. c-compiler refused the first three ("Cannot initialize
aggregate type with scalar value") and the fourth ("get_size: Array size not specified").

### 7. Bit-fields

```c
struct bf { unsigned a : 3, b : 1; int s : 4; unsigned c : 3; } s;
s.a = 9; s.b = 3; s.s = 7; s.c = 6;   /* 1 1 7 6; then s.s = -8 reads back -8 */
```

`sizeof(struct bf)` is 6, one word.

### 11. `sizeof expr` in an array bound

```c
struct utmp { char ut_line[8]; char ut_name[8]; long ut_time; };
static char dev[] = "/dev/";
char b[sizeof(((struct utmp *)0)->ut_name)];   /* 8 */
char d[sizeof "/dev/" - 1];                    /* 5 */
char e[sizeof dev - 1];                        /* 5 */
```

`sizeof(type)` always worked. An expression operand had no type yet when the bound was
folded, and the error came from `get_size()`.

### 12. `?:` in a constant expression

```c
char a[sizeof(char[3]) ? 4 : 5];       /* 4 */
enum { E = 1 ? 10 : 20 };              /* 10 */
int x = 1 ? 4 : 5;                     /* a static initializer */
/* and   case 1 ? 3 : 4:   in a switch */
```

### 13. Negative array size

```c
char x[1 - 2 * 1];
```

This now stops with "array size must be positive", so the `x[1 - 2*!cond]` assertion idiom
works. `_Static_assert` is still the better spelling.

### 15. Flexible array member

```c
struct cs { int n; char d[]; };
struct cs *p = malloc(sizeof(struct cs) + 10);   /* sizeof(struct cs) is 6 */
strcpy(p->d, "hello");
struct cs gs = { 3 };                             /* d takes no initializer */
```

vcc lays it out with no size of its own. It refuses an initializer for it, `sizeof p->d`, and a
struct holding one as an array element or as a member (§6.7.2.1p3, p18).

### 16. `offsetof`

```c
struct in { char tag; int v[4]; };
struct s { int a; long b; char c; char name[8]; struct in sub[3]; int z; };
offsetof(struct s, b)              /* 6 */
offsetof(struct s, name)           /* 13 */
offsetof(struct s, sub[2].v[3])    /* 108 */
```

`<stddef.h>` used to spell it `(size_t)&((T *)0)->m`, which is a byte offset only where a
pointer's value is a byte address. Here it gave a word index for a word member (`b` came out
1) and fat-pointer bits for a `char` one. It is `__builtin_offsetof` now, worked out from the
struct layout. It is an integer constant expression wherever one is needed: an array bound, a
static initializer, an enumerator, a `case` label.
