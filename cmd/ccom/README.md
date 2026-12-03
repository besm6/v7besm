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

## State

`b6ccom` is `base.cc`, the original host compiler, with a text printer added. The generated code
still follows the **Dubna** ABI and links with nothing here.

`test/compare-base.sh` runs every positive P2C test and both halves of the compiler through
`b6ccom -W` and the original `base`. It needs a built pas2c-metamorph checkout. It asserts:

* the two Dubna object modules are identical byte for byte;
* the text assembles, and to exactly the number of code words the compiler counted.

One module fails, `work.p2c`. Its object is identical and its text is 9,797 words as counted, but
`b6as` rejects a short address that names a word of `.data` out of its reach. That is module data
addressing, which is the next step.

## The text printer

**Text is formatted when a routine is flushed, from finished binary halves.** `baseasm.cc`, which
this was forked from, formatted each instruction as it was emitted and resolved forward branches
with invented labels. That needed strings and maps the machine does not have, and left the binary
halves unpatched, so they could not be compared with anything.

**Only a routine's first word gets a label; a branch is `.L<routine>+N`.** One label per target came
to some 2,400 symbols for `work.p2c`, against 1,843 in the host `b6as` and 921 in the native one.
The price is that the text must assemble word for word into what the compiler counted. Hence
`printAsmWord()` drops the filler after a `vjm` or an extracode: `b6as` pads those itself, and a
printed one landed in the next word.

**The long branches are named.** `baseasm.cc` printed `vzm` and `vlm` as `$34` and `$37`, which are
raw *short* opcodes and different instructions. It assembled without complaint.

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
