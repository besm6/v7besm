# Issues of the former external C compiler

Two bug reports drafted for [besm6/c-compiler](https://github.com/besm6/c-compiler/), the source
of `b6parse`, `b6lower` and `b6codegen`, which this tree compiled with until 2026-12-09. Neither
was filed, and neither applies any more: the tree now compiles with
[vcc](https://github.com/sergev/vcc/), which gets both right — checked on 2026-12-09 with the
programs below, compiled by `b6cc` through `vparse`, `vlower` and `vgenbesm6` and run under
`b6sim`. Both reproduced that same day with c-compiler `248351a`. They stay as a record: code
written around them (`cmd/cc/README.md`, "What the external passes get wrong") need not be
rewritten, and the programs are the regression probes if the compiler changes again.

---

## 1. An unsuffixed octal or hex constant that does not fit `int` is typed `int`, not `unsigned int`

**Program**

```c
int printf(char *, ...);
int f = 5;
int main(void) {
    printf("%d %d %d\n", 0x10000000000 > 1, 040000000000000 > 1, 0x10000000000U > 1);
    printf("%d\n", 0x10000000000 < 0);
    printf("%o %o\n", 0x1FFFFFFFFFD * f, 0x1FFFFFFFFFDU * f);
    return 0;
}
```

**Expected:** with a 41-bit `int`, `0x10000000000` (2⁴⁰) exceeds `INT_MAX`. An unsuffixed
octal or hexadecimal constant takes the first type in its list that can represent it
(§6.4.4.1p5); `long` and `long long` are also 41 bits here, so the type is `unsigned int`. So:

```
1 1 1
0
237777777777761 237777777777761
```

**Actual**

```
0 0 1
1
37777777777761 237777777777761
```

The constant becomes a negative `int`, which also changes how products are computed (signed,
not unsigned). It breaks constant expressions as well:

```c
_Static_assert(0x10000000000 > 1, "big");
```

fails with `Fatal error: _Static_assert failed: big` (reported from `b6lower`). Decimal
constants are unaffected, since C gives them no unsigned type. Workaround: add a `U` suffix.

---

## 2. Enumerators are not defined when the `enum` specifier also declares a name

**Program**

```c
typedef enum { RED, GREEN, BLUE } colour;
int f(void) { return GREEN; }
```

**Actual**

```
Fatal error: Symbol 'GREEN' not found
b6cc: error: .../b6lower exited with status 1
```

The same happens whenever the declaration containing the `enum` specifier also declares
something:

```c
typedef enum hue { RED, GREEN, BLUE } colour;              /* named tag, typedef */
enum hue { RED, GREEN, BLUE } v;                           /* file-scope variable */
int f(void) { enum { RED, GREEN } x = GREEN; return x; }   /* local variable */
```

These work:

```c
enum { RED, GREEN, BLUE };
enum hue { RED, GREEN, BLUE };
typedef enum hue colour;        /* or: enum hue v; */
```

**Expected:** the enumerators are in scope from their declaration on (§6.2.1p7, §6.7.2.2p3),
whatever else the declaration declares. Workaround: declare the `enum` on its own, then use it
in a separate declaration.
