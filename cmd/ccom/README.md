# ccom — a C compiler that runs on the machine

Being ported from [P2C](https://github.com/leobru/pas2c-metamorph), a self-hosting, C-shaped
compiler for the BESM-6 (MIT licence, [LICENSE](LICENSE)). The goal is a `/usr/bin/ccom` that
compiles on v7 itself, with output that uses this tree's C ABI and links with `libc.a`.

| File | What it is |
|---|---|
| `ccom.cc` | **`b6ccom`**, the host cross-compiler: P2C source in, `b6as` text out |
| `work.p2c`, `workmain.p2c` | the self-hosted compiler; still the Dubna original, not yet ported |
| `p1d_values.h` | the Dubna runtime's constant block; leaves with the Dubna ABI |
| `test/compare-base.sh` | the code generation gate, below |
| `test/checkwords.py` | its second half: did `b6as` make what the compiler meant? |

## State

`b6ccom` is `base.cc`, the original host compiler, with a text printer added. The generated code
still follows the **Dubna** ABI and links with nothing here.

`test/compare-base.sh` runs every positive P2C test and both halves of the compiler through
`b6ccom -W` and the original `base`. It needs a built pas2c-metamorph checkout:

```sh
cmd/ccom/test/compare-base.sh build/cmd/ccom/b6ccom ../leobru/pas2c-metamorph build/cmd
```

It asserts, for all 153 modules:

* the two Dubna object modules are identical byte for byte;
* the text assembles, and `checkwords.py` finds the same program in the `a.out`: the register,
  opcode and *meaning* of the address of every instruction, the constant pool, the initialized
  data, the commons and the exported entry points.

The second part is what makes the first worth having. Counting words was not enough: 148
instructions of `work.p2c` assembled cleanly to the wrong address.

## The text printer

**Text is formatted when a routine is flushed, from finished binary halves.** `baseasm.cc`, which
this was forked from, formatted each instruction as it was emitted and resolved forward branches
with invented labels. That needed strings and maps the machine does not have, and left the binary
halves unpatched, so they could not be compared with anything.

**Only a routine's first word gets a label; a branch is `.L<routine>+N`.** One label per target came
to some 2,400 symbols for `work.p2c`, against 1,843 in the host `b6as` and 921 in the native one. It
now takes 263. The price is that the text must assemble word for word into what the compiler
counted. Hence `printAsmWord()` drops the filler after a `vjm` or an extracode: `b6as` pads those
itself, and a printed one landed in the next word.

**There are no negative addresses in a Dubna object.** A short address from `04000` up, or a long one
from `074000` up, names a symbol-table entry: a number that did not fit, an external, a code
address, or a base and an offset. `asmSymRef()` renders each by kind. `baseasm.cc` printed the short
ones as negative numbers.

**An entry named before it is filled in is `.S<entry>`**, and `finalize()` equates it. That covers
forward calls, gotos out of a nested routine and the jump to `main`.

**The base registers stay on the instruction, with numeric offsets**: r8 the constant pool
(`.Lfcst`, in `.const`), r1 the globals (`.Lglob`), r6 the statics (`.Lstat`). The blocks are laid
out whole in `finalize()`, at the compiler's own offsets, exported variables being labels inside
`.Lglob`. `baseasm.cc` gave each variable a symbol and dropped the register, which put `.data` out of
a short address's reach. The first 40 words of `.Lglob` are the Dubna runtime's, constants included.
An `extern` variable is a `.comm`, or `.data` in the module that initializes it.

**The constant pool is not `#` literals yet.** It also holds strings, enum name tables read by index,
and multiword constants, and all of those are addressed as runs. Pooling the single words, dropping
r8 and the Dubna head of `.Lglob`, and moving the statics under r1 change the code generated, so
they belong to the ABI retarget, where programs can be run.

**The long branches are named.** `baseasm.cc` printed `vzm` and `vlm` as `$34` and `$37`, which are
raw *short* opcodes and different instructions.

**Only `extern` routines are exported**, as in `base.cc`. `baseasm.cc` exported all of them, which
changed their prologues and overflowed the 41-slot entry table on `work.p2c`.

## One module or several

Dubna forced the compiler into one library module plus a `main`. `b6ld` does not, so `work.p2c` can
become several objects, each within the native `as`'s 921 symbols and needing a smaller arena to
compile. Words of code by section:

| Lines | Words | |
|---|--:|---|
| 747–1875 | 1,332 | lexer, symbol table, emission |
| 1876–2878 | 1,204 | errors, types, expression builders |
| 2879–3801 | 1,048 | code generation helpers |
| 3802–5596 | 1,729 | `genFullExpr`, `formOperator` |
| 5597–6500 | 1,040 | declarators, records |
| 6501–7388 | 943 | expression parser |
| 7389–8282 | 863 | statements |
| 8283–9637 | 1,635 | routines, declarations, tables |

The first three are at file scope already. The rest are nested in `programme` and share its locals,
so they must be hoisted before they can move. State shared between objects becomes `extern`, which
costs a `utc` per access where a module's own data is reached off its base register.

## The support library

`cmd/ccom/lib/` builds `libccom.a`, linked ahead of `-lc`. It holds only what neither libc nor
`libruntime.a` has. `lib/test/` calls every helper from hand-written code, so a fault in a helper
is not mistaken for one in the code generator.

- **`frame.s`**: entry and exit. The argument pointer `B` comes from the actual r14, while the
  compiler puts formals at fixed negative offsets from the locals. The two agree only when a
  routine is passed what it declares. `main` is the exception: `crt0.o` always passes three words.
- **`packed.s`**, `width.s`: packed array elements with a variable index. `mkwidth.py` generates
  the tables, and they were compared word for word with the Dubna originals.
- **`mul.s`**: `c$mi` is called straight after `a*x`, with the high half of the product in A.
- **`arena.c`**: `malloc(words)`, `setup()`, `rollup()`, `talloc()`. It is one fixed block, because
  `rollup()` needs it contiguous and stdio moves the break as well. `ccarena` is its size.

## Messages

There is no listing, as with any Unix C compiler: only the lines with errors are printed, each with
its number and the marks under it. `/*=l1*/` is still read, since P2C sources carry it, and ignored.
`-V` reports the arena peak. `work.p2c` is to lose its listing when it is ported.

## The format of `char *`

A `char *` is the fat pointer of the rest of the system: the word address in the low bits, the byte
in the exponent. P2C's own format was a flat byte index. `test/charptr/run.sh` measures one against
the other, with helpers written for speed except where noted below; instructions, averaged over the six offsets,
operand loads included in both columns:

| operation | fat | flat |
|---|---|---|
| `*p` | 4 | 15, 1 multiply |
| `*p = c` | 24 | 29, 2 multiplies |
| `++p`, `--p` | 6, 7 | 3, 3 |
| `p + n` | 56, 1 divide | 3 |
| `p - q`, `p < q` | 50, 24 | 3, 3 |
| `(char *)wordptr` | 2 | 3, 1 multiply |

Fat wins where Unix C spends its time, `*p++`: 10 against 18 and a multiply. Flat wins on `p[i]` and
on arithmetic. What settles it is everything already compiled: `libc.a`, the `argv` the kernel builds
and each pointer held in memory are fat, and a flat index could be converted at a call but not inside
a `char **` or a `FILE`. `p + n` and `p - q` above are the stock `b$padd` and `b$pdiff`, and can be
improved; `c$inc`, `c$dec` and `c$cmp` in `lib/ptr.s` already replace theirs.
