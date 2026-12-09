# Issues for the external C compiler

Drafts of bug reports for [besm6/c-compiler](https://github.com/besm6/c-compiler/), the source
of `b6parse`, `b6lower` and `b6codegen`. None has been filed yet. Each was reproduced on
2026-12-08 against the passes installed in `~/.local/bin` on 2026-12-03; `b6cc` has no
`--version`, so put a commit hash in place of that date when filing. The messages come from
`b6lower`; whether issues 2 and 3 begin in `b6parse` is not established, so no pass is named.
`cmd/cc/README.md`, "What the external passes get wrong", is the short account for this tree.

---

## 1. Designated initializers are ignored; the initializer is applied positionally

**Program**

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

**Expected** (C11 §6.7.9p17–19)

```
5 0 7 0
1 0 3
```

**Actual**

```
7 5 0 0
3 1 0
```

The designators are ignored without any diagnostic: the values go to consecutive elements and
members, from the start. Because the output is wrong rather than refused, this is easy to miss.
Workaround: write initializers in order.

---

## 2. An unsuffixed octal or hex constant that does not fit `int` is typed `int`, not `unsigned int`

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

## 3. Enumerators are not defined when the `enum` specifier also declares a name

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

---

## 4. Brace elision in an initializer for an array of structs is rejected

**Program**

```c
struct mo { int a; int b; } t[2] = { 1, 3, 2, 3 };
```

**Actual**

```
Fatal error: Cannot initialize aggregate type with scalar value
b6cc: error: .../b6lower exited with status 1
```

The same happens with pointer members and unsized arrays, the common v7 pattern:

```c
struct pr { char *pname; double val; } prefix[] = { "kilo", 1000.0, "mega", 1000000.0, 0 };
```

With the inner braces both compile and run correctly, string literals for `char *` members
included:

```c
struct mo { char *mname; int mlen; } m2[2] = { { "jan", 3 }, { "feb", 3 } };
```

**Expected:** brace elision is valid C. The initializer for a subaggregate takes as many values
from the list as it has members (§6.7.9p20), so the first form initializes `t[0] = {1, 3}` and
`t[1] = {2, 3}`. Workaround: write the inner braces.
