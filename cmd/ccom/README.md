# ccom — a C compiler that runs on the machine

Being ported from [P2C](https://github.com/leobru/pas2c-metamorph), a self-hosting, C-shaped
compiler for the BESM-6 (MIT licence, [LICENSE](LICENSE)). The goal is a `/usr/bin/ccom` that
compiles on v7 itself, with output that uses this tree's C ABI and links with `libc.a`.

| File | What it is |
|---|---|
| `ccom.cc` | **`b6ccom`**, the host cross-compiler: P2C source in, `b6as` text out |
| `work.p2c`, `workmain.p2c` | the self-hosted compiler; still the Dubna original, not yet ported |
| `lib/` | `libccom.a`, the support library |
| `test/` | the tests, below |

## State

`b6ccom` emits code for this tree's C ABI: see `doc/Besm6_Calling_Conventions.md`. Before that it
produced, for all 153 modules of the P2C suite, the Dubna object of the original compiler byte for
byte, and the text was checked against it word for word; commit 7f60925 is the last with that gate.
From here on running programs are the test.

Link as `crt0.o prog.o libccom.a -lc -lruntime`. Deliberate limits: a routine that is passed a
different number of words than it declares must be variadic; FORTRAN linkage is gone; and external
names are folded to one case and cut to eight characters, so a program cannot call a libc routine
whose name is longer.

## Calls and frames

Entry is `its 13; 13 vjm c$K; 15 utm locals; 1 vtm .Lglob`, K being the nesting level, and exit is
`uj c$rK`; `lib/frame.s` shows the frame. A level-K routine addresses its frame through rK: locals
from 0 up, arguments at fixed negative offsets. r1 is the module's data, set on entry to every
file-scope routine, because any may be reached from another module. r1..r5 are saved on each entry,
which is what keeps a pinned base alive over a call. r6 holds the first argument from the entry on, which is how
a variadic routine's entry reads its arguments; nothing else uses it, and r7 is never touched.

A routine with `...` cannot have fixed negative offsets, so its entry copies the named arguments to
the first locals and puts the address of the rest in the next one. Its body reaches the tail as
`*(&last + 1)`, as in P2C. `main` is laid out for the three words `crt0.o` passes, whatever it
declares, and a `void` one exits with 0.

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
forward calls and gotos out of a nested routine.

**Module data is one block, `.Lglob`, based on r1**, at the compiler's own offsets, statics included.
An initializer is written to `.data` as soon as it is parsed, its items held in the arena only until
then, and `finalize()` adds the space after the last one; a module without any is all `.bss`. The
names it exports are equates, `name = .Lglob+N`, since `b6as` wants what an equate names to exist. An
`extern` variable is a `.comm`, unless the module initializes it: then it takes its place in `.Lglob`.

**Single-word constants are `#value`**, which `b6as` and `b6ld` pool. Register 8 in an instruction is
only a mark saying that its address indexes the literal table, a hash of 256 that is emptied after
each routine, so nothing that outlives a routine may hold such an index. What needs an address,
strings and enum name tables, goes to `.Lpool` in `.strng`. `.Lbool` is the 0, 1 pair a condition's
value steps along with `utc`.

**The long branches are named.** `baseasm.cc` printed `vzm` and `vlm` as `$34` and `$37`, which are
raw *short* opcodes and different instructions.

**Only `extern` routines and `main` are exported.**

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

The fat `*p` above is the inline sequence `b6cc` uses, which needs the pointer in memory. `b6ccom` calls
`c$ldb` instead, 9 instructions against flat's 15 and a multiply. Its store, `c$stb`, is 20 instructions
where the table's `b$stb` is 24, because the pointer arrives in the accumulator.

**Code size** (`test/charptr/codesize.py`): words per operation in `b6ccom`'s output, alignment after
calls included, a plain load or store excluded where there is one to compare with. *Flat* is P2C's
code, from commit 8fa40dd; *flat+* is the same given dedicated load and store helpers and an inline
multiplication by 6. *Uses* are occurrences in `b6cc`'s output for 191 of the 206 sources under `cmd/`.

| operation | fat | flat | flat+ | uses |
|---|--:|--:|--:|--:|
| array or string as a pointer | 1.00 | 1.98 | 1.50 | 5,177 |
| `c = *p` | 0.97 | 1.98 | 0.97 | 2,468 |
| `p + n` | 1.00 | 0.50 | 0.50 | 2,035 |
| `++p`, `--p` | 2.02 | 1.55 | 1.55 | 1,757 |
| `*p = c` | 2.02 | 3.02 | 2.02 | 1,189 |
| null test | 1.00 | 0 | 0 | 699 |
| `p < q` | 4.00 | 3.00 | 3.00 | 242 |
| `p - q` | 1.00 | 0.50 | 0.50 | 119 |
| **weighted by uses, words** | **17,370** | 23,222 | **17,106** | |

Measured whole: the P2C test suite has 11,306 words of text fat, 11,932 flat, 11,666 flat+; `work.p2c`
has 10,323 fat and 10,283 flat. The weighting counts every thin-to-fat conversion as an array or a string.

So code size does not decide between fat and a good flat implementation: they are within 3% of each
other, either way. Fat is 25% smaller than P2C's flat code on the Unix mix.

What settles it is everything already compiled: `libc.a`, the `argv` the kernel builds and each pointer
held in memory are fat, and a flat index could be converted at a call but not inside a `char **` or a
`FILE`. Fat also loads faster. `p + n` and `p - q` are the stock `b$padd` and `b$pdiff`, and can be made
faster; `c$inc`, `c$dec` and `c$cmp` in `lib/ptr.s` already replace theirs.

A null pointer may or may not carry the marker, since turning a thin null into a fat one sets it.
Conditions and comparisons with 0 therefore look only at the address, as `b6cc`'s do. A `char` in a
word of its own, not packed, is the word's *last* byte, so `&c` has offset code 0.

## Tests

`ctest -L ccom` (they are part of `make run`). Each case under `test/run/` is compiled, assembled,
linked, run under `b6sim` and compared with its `.out` exactly; each under `test/bad/` must be
refused with exactly its `.err`. `UPDATE=1 ctest -L ccom` rewrites what is expected.

Most came from P2C's own suite. Their results were compared with the originals', and what differs is
libc's `printf` (zero padding, `%e`, no `%a`, `%t` or upper-case conversions), `puts` ending the line,
and variadic actuals being evaluated left to right. `ascii`, `charptr`, `mixed`, `longjmp_regs`,
`twomod` (two objects of this compiler's) and `bigdata` (module data past 4096 words) are new. `mixed` is the test against `b6cc`: calls and callbacks both ways, varargs, `double`, `char *`
and a `qsort` comparison routine. `support.c` stands in for the routines of the Pascal runtime.

Left out:

| Tests | Why |
|---|---|
| 49, 54, 55, 57, 61, 62, 63, 65, 73, 74, 75, 86, 96 | Pascal files: FCBs and the predeclared `stdin`, `stdout` |
| 45 | the listing |
| 58 | plants values in the frame registers; `longjmp_regs` replaces it |
| 91, 128 | `strtol` and `free` with P2C's arguments |
| 154 | P2C's `printf` conversions |

## Will the compiler fit?

The estimate made before porting `work.p2c`, whose Dubna original `test/size.sh` measures with two
non-ASCII table entries taken out:

| | Words |
|---|--:|
| `work.p2c`: 389 const, 10,323 text, 4,610 data | 15,322 |
| `workmain.p2c` | 72 |
| `libccom.a`, all of it, the default arena not counted | 633 |
| a program that uses `fopen`, `getc` and `printf`, `crt0.o` and `libc.a` included | 4,049 |
| the 112 error texts and a table of pointers to them | 551 |
| two stdio buffers | 1,024 |
| the arena's peak while compiling `work.p2c` itself | 6,646 |
| **total** | **28,297** |

The limit is 28,672, which leaves 375 words to spare. That is thin, and one term is a guess: the code
that writes Dubna objects and handles FCB files goes, the text printer comes, and I have assumed they
cancel out. The levers, none of them used in the table: the literal table (1,000 words) and `symTab`
(833) can be cut, the error texts can move to a file, and splitting the source into several objects
lowers the arena peak, because each compilation sees only its part. 

The stack is a separate 4,096 words, and `test/frames.py` finds the frames and the recursive cycles
in the compiled text. The largest frames are 223, 200 and 186 words. The cycles that nest with the
source: 304 words for all 18 routines of the largest, whose shortest paths are much cheaper; 137
and 83 for two others; and 218 for each level of routine nesting, of which there are at most four.
That allows nine trips round the whole of the largest cycle after 872 words of routine nesting and
some 400 for the leaves. Expression temporaries are not in these figures, so it is a bound to check
in stage 4 and not a measurement.

## Names

A name is eight characters of six bits, which is enough for a word to hold it and for a comparison
to be one instruction. The code is now DEC's SIXBIT, ASCII less 040 with small letters folded to
capitals, so `_` and `$` are characters of their own and may both occur in names: `b$div` can be
declared and called. A `$` may not come first, which `b6as` would take for a raw opcode. The Dubna code agreed on letters and digits, kept the Cyrillic where the rest
of ASCII is now, and had no `_` or `$`: `_` was `*`, and `/` stood for the `$` of the runtime's names.
