# ccom — a C compiler that runs on the machine

Ported from [P2C](https://github.com/leobru/pas2c-metamorph), a self-hosting, C-shaped compiler for
the BESM-6 (MIT licence, [LICENSE](LICENSE)). `/usr/bin/ccom1` and `/usr/bin/ccom2` compile P2C on v7 itself; their output
uses this tree's C ABI and links with `libc.a`. Real C is still ahead.

| File | What it is |
|---|---|
| `ccom.cc` | **`b6ccom`**, the host cross-compiler: P2C source in, `b6as` text out |
| `lex.p2c` `out.p2c` `types.p2c` `expr.p2c` `gen.p2c` `parse.p2c` `stmt.p2c` `cgstmt.p2c` `decl.p2c` `work.p2c` | the same compiler in its own language |
| `irw.p2c` `main1.p2c`, `irr.p2c` | the writer and the reader of the IR: with the units, **`ccom1`** and **`ccom2`**, its two passes |
| `defs.h`, `*.h` | what those units share, and what each offers the others |
| `unit.sh`, `native.sh` | make a unit what the compiler reads; build `ccom1` and `ccom2` with `b6ccom` |
| `lib/` | `libccom.a`, the support library |
| `test/` | the tests, below |

## State

`b6ccom` emits code for this tree's C ABI: see `doc/Besm6_Calling_Conventions.md`. Before that it
produced, for all 153 modules of the P2C suite, the Dubna object of the original compiler byte for
byte, and the text was checked against it word for word; commit 7f60925 is the last with that gate.
From here on running programs are the test.

**The fixpoint holds.** `ccom1` and `ccom2`, compiled by `b6ccom`, write between them the same text as
`b6ccom` byte for byte, of their own units and of every file under `test/`, and print the messages
`b6ccom -1` and `-2` print: ctest `ccom_self`. The units
compiled to the same text inside Unix under SIMH, where `as` and `ld` then built and ran a program:
`test/simh.sh`, by hand, a quarter of a minute. A change to one compiler is a change to both.

Link as `crt0.o prog.o libccom.a -lc -lruntime`. Deliberate limits: a routine that is passed a
different number of words than it declares must be variadic; FORTRAN linkage is gone; and external
names are cut to eight characters, for good, so a program cannot call a libc routine whose name is
longer.

## Calls and frames

Entry is `its 13; 13 vjm c$K; 15 utm locals; 1 vtm .Lglob`, K being the nesting level, and exit is
`uj c$rK`; `lib/frame.s` shows the frame. A level-K routine addresses its frame through rK: locals
from 0 up, arguments at fixed negative offsets. r1 is the module's data, set on entry to every
file-scope routine, because any may be reached from another module. r1..r5 are saved on each entry,
which is what keeps a pinned base alive over a call. r6 holds the first argument from the entry on, which is how
a variadic routine's entry reads its arguments; nothing else uses it, and r7 is never touched.

**The argument count in r14** (`14 vtm -n` before a call) is what lets a `b6cc` routine be called
with more or fewer arguments than it declares: it pops what was passed. ccom's own routines do not
need that -- their formals sit at fixed offsets, so the counts must agree anyway -- but it compiles a
file at a time and cannot tell whether an external routine came from `b6cc`, whose entry reads r14.
**A routine of the file's own sets its own count**, so a call to it goes without one (`ownCount`):
one named by its label `.Lr<n>`, never declared external, with one word of fixed parameters at any
level or two or three at level 2, enters through `c$zK`, `c$22` or `c$23`, which load -1, -2 or -3
into r14 before falling into `c$K` (`lib/frame.s`), as `c$zK` already did for none. A caller from
elsewhere, or through a pointer, still passes the count, and it is overwritten. Not `main`, which
`crt0.o` passes three words, nor a variadic routine; four words and more are too rare for an entry of
their own (`test/run/176_own_count.p2c`). On 2026-12-09 it took 716 loads out of the compiler: ccom1
16,019 to 15,861 words, ccom2 14,509 to 14,326, the ccom kernel 15,622 to 15,610, the kernel's calls
going mostly to other files.

A routine with `...` cannot have fixed negative offsets, so its arguments stay where they were passed
and are addressed through r6, the first at 0, as `b6cc` has them: `&last + 1` is the first of the
rest, and `<stdarg.h>` works as it stands (`test/run/stdarg.p2c`). Its formals carry a flag above the
offset in their value, which `GETVAR` turns into r6. A routine nested in a variadic one finds its own
arguments in r6, so it cannot reach the outer one's: error 10. P2C put the address of the rest in a
slot past the last named argument instead, read as `*(&last + 1)`; that is gone. `main` is laid out for the three words `crt0.o` passes, whatever it
declares, and a `void` one exits with 0.

**A struct wider than a word is returned through a pointer**, as b6cc does it
(`doc/Besm6_Calling_Conventions.md`): the caller passes the address of the result's storage ahead of
the arguments, and the callee stores the struct there and returns the address. One word or less
comes back in the accumulator like any value. The callee's named formals keep their offsets, the
pointer being one word further out (`r6 + 0` in a variadic routine, whose formals then start at
`r6 + 1`); it is an unnamed formal record that `returnOp` reaches through `compileScope`'s `retRec`, and
`return e;` becomes `*sret = e` and a load of the pointer. The caller's storage is a frame
temporary that `genEntry` takes the way a register spill does, so the call's value is an lvalue
there, assigned, selected from or passed on like a local struct; a statement gives its temporaries
back when it ends. `s = f()` copies from the temporary rather than passing `&s`. A routine may not
return an array (error 9).

**Initialized locals.** An automatic variable's initializer is an assignment made after the entry,
in the order the declarations are written (`localInit`, `doInits`), so it may use a formal, a call
or an earlier local (`test/run/local_init.p2c`); one of more than a word is still error 48. It costs
the IR no `LINE` record of its own, so the run of plain assignments that opens a routine of the
compiler's own was moved into the declarations by `tools/initlocals.py`: 42 of them, 504 bytes of IR
over all units, the text unchanged.

**Declarations at the head of any block** are the routine's own (`declRun`, the loop `compileScope` runs,
lifted out so that `blockStatement` can call it), scoped to the block. Their frame words lie above the
routine's and above one word for each register pointer pinned by the routine or by a block still open,
since pass 2 may have given such a pin a frame word when no register was free; pass 1 sends the new
top in a `LOCALS` record, which raises pass 2's `localSize` and the frame's high-water mark until the
statement ends. At the closing brace the words go back and the names are dropped by arena address, as a
routine's scope is (`exitScope` under the block's own bound), with no rollback: what the block made
outlives it. A block's initializers are its statements first (`doInits`); a `register` pointer
declared after another declaration is an ordinary variable. A block's name may not yet shadow one of
its routine, which is error 2 (`test/run/block_decls.p2c`, `test/bad/block_decl_scope.p2c`).

**Every kernel source compiles** (2026-12-08): `test/kernel.sh` preprocesses the 38 files of
`kernel/CMakeLists.txt`'s `KSRC` as the kernel build does and counts the errors, 0 under `b6ccom` and 0
under the native passes (`NATIVE=1`, which also checks that their text is `b6ccom`'s, byte for byte).
It was 119 at the start: what it took is this README's account of tags, `register`, `_Static_assert`,
null pointers, nested aggregates, the intrinsics, initialized locals, unsized `extern` arrays, casts
of arrays, `sizeof` without parentheses, compound assignment to packed members, addresses and nested
braces in initializers, chars that share a word, prototype lists and block declarations, and two old
code generator bugs found on the way (a logical value inside a condition). The arena is not what
limits it: pass 1 needs 5,523 of its 11,328 words at most (`dev/tty.c`), pass 2 1,417 of 12,864
(`slp.c`). Whether a kernel built this way links and boots is a later question: `-lruntime`'s calls,
`besm6.o` first and `KEND` would have to be checked.

**A kernel built by ccom** (2026-12-08): `LINK=1 sh test/kernel.sh` compiles the 38 files with the
native passes, assembles them, adds the regular build's assembly objects and links in
`build/kernel-ccom/` as `kernel/CMakeLists.txt` does, `libccom.a` before `-lruntime`. The one name in
the way was `intrframe`, defined in `besm6.S` and read from C, which ccom cut to `intrfram`: it is
`intrfrm` now. Sizes in words, `b6size -w`, as the kernel stood when it first passed `boot`, `multi` and
`core`:

| | const | text | data | bss | all | below `KEND` |
|---|---|---|---|---|---|---|
| `b6cc` | 401 | 16,363 | 563 | 4,178 | 21,505 | 1,023 |
| ccom | 466 | 9,757 | 4,115 | 1,266 | 15,604 | 6,924 |

The code is what shrinks: the C files' text goes from 15,648 words to 9,158, 41% less, every file
with code smaller (`dev/tty.c` 1,556 to 840, `sys1.c` 1,290 to 694). Data and bss together grow by 640 words,
and move: `b6cc` makes an uninitialized variable a common, which lands in bss, and ccom puts it in
its module's `.Lglob`, in data once the module initializes anything (`conf.c`'s `proc[]` and the
other tables). **It boots to the shell's prompt** under `kernel/test`'s `boot` dialogue. It did not at
first, and `test/kmix.sh`, which boots a kernel of ccom's objects for the files it names and `b6cc`'s
for the rest, found the three causes one file at a time (the names ccom cut to eight characters are
written out again for it, so that any mix links): `syscall.c` took the trap frame's address from a
one-word array cast to a pointer as that array's contents; `text.c` tested the value of
`--xp->x_count`, which was the whole word; and it gave `readi` a word pointer where a char pointer was
wanted, the constant `(caddr_t)(int *)BADDR`. All three are fixed in the compiler, above. **It passes
`multi` too**, the whole two-terminal dialogue and the checks of both packs after it, once two more were
found the same way, `kmix.sh CMD=1` running `date` at the prompt (`kcmd.ini`) and `WRITE=1` writing a
file on a writable root (`kwrite.ini`), each found in one routine by booting a kernel with that routine
alone from ccom: `wakeup()` hashed `(int)chan`, `chan` a register pointer, as the word it points to --
a register pointer's name typed other than as a pointer is the record to pass 2, and a cast now keeps
the name's type under a comma (`test/run/regptr_cast.p2c`); and `ialloc()` read `fp->s_inode[...]`
with `fp` pinned in a frame slot, whose reload into M14 the element's computed index replaced, and then
the index went through M14 as well: such a base is in M14 now, and the index is worked out first into
a register of its own and added to it (`test/run/regptr_slot_index.p2c`). **And it passes `core`**, once
`(caddr_t)(int *)0` converted as b6cc converts it (above). The three are ctests now, label `kernel` and
`ccom`: `ccom_kernel_build` builds the kernel (`kernel.sh LINK=1`, 15 s) and `ccom_kernel_boot`,
`_multi` and `_core` run `kernel/test`'s dialogues on it, each in `build/kernel-ccom/<name>/`
(`test/kerntest.sh`).

**A register pointer lives in one place for its whole block**: `register T *p = e;` pins `p` in a
free register of r2..r6, or, when none is left, in a frame slot that is loaded into M14 before each
use, so nothing is reloaded after a call; `genEntry` used to reload M14 after every call for each
slot pointer as well, and dropping that saved 25 words of the compiler's image. r2..r6 are saved by
every callee's entry and taken out of the expression registers, so a pin stays live across calls,
loop heads and labels (`pinRegs`). It used to be a `with` binding: a pin
was dropped at every loop head and label, and the address was worked out from `e` again at each
use after it, which would have been wrong once `p` could change. The compiler's image fell 11 words.
Pinned to an address, `&x`, the register is loaded with `x`'s address directly (`cgPin` folds the
`DEREF` of the `ADDROF`, and a named array's decay to its first element's), where it used to go
through the accumulator and M14: `4 vtm .Lglob+2` in place of five instructions. `register T *p;`,
with no initializer, takes its register or slot and emits nothing: the parser passes a `DEREF` of
nothing, which `SETREG` takes for that (`test/run/register_ptr_pin.p2c`).
`p` may be assigned and stepped with `++` and `--` (`test/run/169_register_assign.p2c`): a bare `p`
is the address of its pin, which nothing else makes, so `=`, `++` and `--` know it for a target.
In a register, `p = e` loads `e` and `ati`s it, and `p++;` is one `utm`, followed by an `ita` when
its value is wanted; in a slot, `p` is an ordinary variable (`regPtrLval`). In arithmetic it is any
pointer: `p - q` with either or both register pointers, `p + n`, `n + p`, `p - n`. `p += e` and
`p -= e` the parser builds as `p = p + e` and `p = p - e`, `p` named afresh on the right, since the
code generator rewrites a register pointer's name in place and the general read-modify-write path
reads its target once (`test/run/register_ptr_arith.p2c`). A constant step, which `p + c` folds and
scales, takes `++`'s shape instead, `RMWASSIGN(p, INTPLUS(step))`: in a register `p += 2` is `utm 4`
and `p -= 1` is `p--`'s `utm -2`, in a slot the same load, add and store as `++` and `--`. Any other compound assignment, and `&p`,
are error 27. A bare `p` read as a value -- compared, tested, passed -- is `ita r`, or one load from its
slot (`test/run/171_register_compare.p2c`); it was taken as the address of the record by the general
path, through M14, three instructions in a register and five in a slot. It is the general path still, with `ita r`
in place of the M14 round trip: written as a branch of its own in `genFullExpr`'s chain of `else
if`s, the same code took `gen` 265 more words of arena, the chain being one statement whose trees
the compiler holds whole, and as a routine of its own it cost 17 words of image, which every unit's
arena pays. Tested, `if (p)`, `if (!p)`, `p != NULL` or `p == NULL`, a register pointer is one
`vzm` or `v1m`, which test the register itself, where it was `ita r`, an `aex` and a `uza`. Two
things get it there, and both serve any pointer: null, `(void *)0`, is a fat pointer, and the mask
that compares it with a word pointer is folded now, where it was an `xta #0` and an `aax` at run
time; and a branch on `x != 0` is a branch on `x`, and on `x == 0` one on `!x`, when `x` is an
integer or a pointer (`zeroTest`; not a float, whose zero need not be the zero word). `q == NULL`
on a plain pointer went from four instructions to `xta q; u1a`. The compiler's image fell 49
words. The same holds on either side of `&&` and `||`, and in the condition of a `?:`: `p && q`
is `5 vzm; 4 vzm`. There the jumps go to labels that `genOneOp` resolves, so a register's is a
macro of its own (`mcREGJUMP`, the register and the sense packed above the label as `mcJUMP` packs
a second label), and the operands of `&&` and `||` are zero-tested as a branch's condition is.
That took 20 more words off the image. A register pointer in a frame slot is tested with no
`aex` either: its value is a load, and an address an `ita`, whose omega mode is logical, as a
load's is, so `omegaIsZeroTest` counts `ADDROF` among the values that leave omega meaning "is it
zero". **It may point to anything but a `char`, `void` or a routine** (`isWordPtr`; error 71
otherwise, `test/run/172_register_word.p2c`): a `char *` and a `void *` carry a byte beside the
address, which no index register holds, and a pointer to a routine is called through, not
dereferenced. `p->f` is the register and the member's offset, `*p` the register, and `p[c]` or
`*(p + c)`, for a constant `c`, the register and `c` (in `genFullExpr`'s `DEREF` arm), so
`p[2] = p[1] + p[-1]` is three instructions. A variable index on one in r2..r6 is put in C, as
`genGetElt` puts an array's: `wtc i; 4 xta` for `p[i]`, or the index worked out in the accumulator
for `p[i + 1]` or a struct element; `p[i]++` reads and writes it so, twice, without saving the
address (`isCheapLval`). It went through the pointer's value and M14 before, four instructions.
That costs 77 words of the compiler's image, and it gives back 11. One in a slot still goes the
general way: computing the index could need M14, where the slot is loaded. An array initializer decays, as in an assignment. Indexing a register pointer
used to build the subscript on the name's own record, which generates nothing: a struct register
pointer indexed was miscompiled all along. **A formal may be one too**, `f(register T *p)` (`test/run/170_register_formal.p2c`): it
stays where it was passed, and its name is a register pointer pinned from it right after the entry
(`pinFormals`), which costs a `wtc` and a `vtm`. `makeFormals` hashes the pointer's record in the
formal's place, its value the formal until it is pinned, and chains them for `compileScope` as it does
the struct-return pointer. The signature does not say `register`, so a prototype without it and a
definition with it agree, as in C. Assignment and `++`/`--` cost the image 127 words and formals 85;
compiling `work` takes 1,291 words of stack.

**The compiler uses them where they pay**, which won back 86 of those words. `tools/regtry.py` tries
`register` on each formal of a unit (and, with `--locals`, on each local pointer) and keeps it if the
unit's code shrinks: 27 formals did, nine of them once a register pointer could be an `int *`, `genFullExpr`'s `exprToGen` saving 12. A formal costs a `wtc`
and a `vtm` on entry and saves a `wtc` on each `->`, so it pays from the second use, less the
registers it takes from expressions. A local pays rarely, having no value to start with. The rest
is a global pinned for a whole routine (`tools/pinwrap.py` did it, a one-off since removed): `insnList` in `prepStore` and
`genDeref`, `ts.curField` in `packOneField` (12), `curRout.procName` in `returnOp` and
`parseDecls`, `curIdRec` in `parseParameters`, each only where nothing in the routine, or called
from it, assigns the global. `genEntry`, `genGetElt` and `genComparison`, the routines with the
most `insnList->`, call `genFullExpr` or a routine that sets `insnList` between uses, so only
stretches of them could be pinned.

## Peephole rules

All in `out.p2c`, at the last moment, on instructions already chosen:

- **In `genOneOp`'s buffer**, before anything is written: a push (`15 atx`) and the plain load
  after it, across `ntr`, `utc`, `wtc` and `vtm`, become one `xts`, and `ita` becomes `its`; a pop
  (`mcPOP`) folds into the instruction before it when that one names no register and no address,
  which then reads the stack; a push before a plain `xta` becomes that `xts` (`mcPUSH`); an
  `ntr` moves ahead of the `utc`/`wtc` run it follows, so it does not come between them and their
  instruction; a bare `utc` is dropped; and an `ntr` is written only when the arithmetic mode
  changes (`arithMode`).
- **In `form1Insn`**, as each half goes into the word buffer: a `uj` after a `uj` is dropped
  (and `formJump` writes none); a call in a left half followed by a `uj` becomes `13 vtm target;
  uj callee`, the callee returning straight to the target, which saves a word -- also when the half
  before the call is a bare `utc`, the padding after another call, which sets C to nothing; and a
  load of the cell the last instruction stored is dropped. Not when a `utc` or `wtc` before the
  store moved it elsewhere -- `ga[i] = 7; r = ga[0];` stores with `1 wtc i; 1 atx ga` and loads
  with `1 xta ga`, the store's twin, so `r` was 7 until 2026-12-09
  (`test/run/174_reload_after_indexed_store.p2c`) -- nor from address 0 with no register, which
  is wherever C pointed. A load feeding a branch is dropped only when the instruction before the
  store set ω logical, as a load does (`logicalOps`, the sixteen format-1 opcodes that do), and no
  label began at the store: `atx` keeps ω, so the branch then tests what the load would have left.
  Widening this from `xta` and `xts` to all sixteen dropped 4 more loads and cost 5 words net.
- **A bit field stored** (`mcPCKSTORE`) reads and writes its word where the `utc` just before it
  pointed, through M14; when that is a lone `R utc n`, R short of the stack and n a short offset, it
  reads and writes `R xta n` (an `xts`, with the push) and `R atx n` instead, and the `utc` and the
  `14 vtm` go (`test/run/177_bitfield_base.p2c`). **The address of a member** at its base register's
  own address is `ita R`, not `R utc; 14 vtm; ita 14`. On 2026-12-09 the two saved 144 words of the
  passes (ccom1 15,861 to 15,735, ccom2 14,326 to 14,308) and 168 of the kernel.
- **In `fixup`**, when a label is defined: a conditional jump straight before a `uj` that begins a
  word, both ending at the label, is inverted to take the `uj`'s target, and the `uj`'s word goes.
  That is `if (c) break;`, `continue`, `goto` and `return`, and the last term of `||`
  (`test/run/175_branch_over_jump.p2c`). A forward `uj` is the head of a chain whose variable
  `formJump` remembers (`jumpVar`), so it is moved there; one that a label began at (`padPos`) is
  left alone. A `uj` in a right half frees only its half, and only if the label need not begin a
  word: when the inverted jump is the only one to it, and the caller takes no position there.
  `fixHere` says so, from `cgEndIf` without an `else` and from the `||` branch; there the code
  after moves up into the half. It cost 7 words of the passes and saved 43 of the kernel.

`tools/peepstat.py` counts what is left in the compiler's own text, `build/cmd/ccom/rootfs/*.s`.
On 2026-12-09 the last two rules saved 88 words of the passes (ccom1 16,110 to 16,025, ccom2
14,494 to 14,491, after their own code) and 93 of the kernel. What it still finds is not worth a
rule: the 66 jumps over a `uj` in a right half that other jumps share the label of save nothing;
the 21 loads feeding a branch after a
call or an additive op are needed; the 549 `xta #00` could read address 0 instead, but `b6ld`
merges equal literals, so that is one word a program; and 432 jumps to a `uj` could be retargeted,
saving time but no space.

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

**An initializer may hold addresses**, which the loader puts in place: a word is `.word <symbol>+k`,
the symbol a variable's (`.Lglob`, or an external's name), a routine's (`.Lr<n>` or its name) or a
pooled string's (`.Ls<k>`), and `k` the offset and, for a `char *` or `void *`, the fat pointer's
marker. Pass 1 takes them from the item's tree after the decay and conversion an assignment makes
(`addrOf`, `lvalAt` in `stmt`): the address of a variable at file scope or a static one, reached by
fields and constant indexes, plus a constant; an array's name; a routine's; a string where a pointer
is (`test/run/134_ptr_init.p2c`, which used to be the bad test saying all of it was error 6). The IR
marks such an item with a count of -1, followed by the symbol or the label. **Braces nest as in C**: a
`{` opens the next element or member from the position reached (`subObject`), which its `}` then
passes, `{}` leaving it zero; a string fills its array of chars whatever it leaves unsaid, so the next
item is the next member (`initItem`, `typeAtWord`; `test/run/init_address.p2c`).

**Single-word constants are `#value`**, which `b6as` and `b6ld` pool. Register 8 in an instruction is
only a mark saying that its address indexes the literal table, a hash of 256 that is emptied after
each routine, so nothing that outlives a routine may hold such an index. What needs an address,
strings and enum name tables, goes to `.Lpool` in `.strng`. Each of those is the label `.Ls<k>`
there, k counting them from 1 in the order the parser meets them, and a reference names the label for
`b6as` to resolve: the parser can number them, and neither pass needs to know where one lies in the
pool. An enumeration's names go in at its first cast to a text word, under the label the parser then
keeps in the type's `start` (0 till then, -1 for an enumeration with explicit values, which has none). No reference points inside a string (checked over every test and unit), so the label carries
no offset. `.Lbool` is the 0, 1 pair a condition's
value steps along with `utc`.

**The long branches are named.** `baseasm.cc` printed `vzm` and `vlm` as `$34` and `$37`, which are
raw *short* opcodes and different instructions.

**Only `extern` routines and `main` are exported.**

## The units

P2C had the compiler in one module, as Dubna's linker wanted. Split, each unit is a smaller job for
the machine. Each unit includes `defs.h` and the headers of the other units it uses, as C would,
though not its own. For the two passes
`unit.sh` runs the unit through `cpp`, and that is all; `ccom1`, with 12,544 words of arena, needs at
most 6,399 of them for the whole headers (compiling `gen`), and on the machine `cc x.p2c` would do
the same. A one-pass native `ccom` was built as well, for the fixpoint, out of units cut down to
the declarations each reaches (`unit.sh -1`, `defs.awk`), its arena being too small for the whole
headers; it was retired when its own `work` no longer fitted its 4,800 words, and the two passes
are the fixpoint now. Each shared variable is defined in the unit that uses it most, which
reaches it off r1; the others pay a `utc`, in some 400 places.

| Unit | Text | Arena while compiling it |
|---|--:|--:|
| `lex` | 1,054 | 3,281 |
| `out` | 1,179 | 3,202 |
| `types` | 279 | 1,906 |
| `expr` | 1,332 | 3,968 |
| `gen` | 2,663 | 3,939 |
| `parse` | 1,057 | 3,537 |
| `stmt` | 1,036 | 3,805 |
| `cgstmt` | 878 | 3,612 |
| `decl` | 1,123 | 3,343 |
| `work` | 1,635 | 3,952 |
| `irw` | 675 | 3,112 |
| `irr` | 975 | 3,358 |

`gen`, the code generator, left `work` once its two routines nested in `compileScope`, `genFullExpr` and
`formOperator`, could stand at file scope. They took the three of `compileScope`'s locals only they used;
`localSize` and `sizeCount`, the frame of the routine being compiled, became `work`'s, which
`compileScope` keeps around a nested routine's compilation; the two it used as scratch became its own.
That cost 77 words of image, in the `utc`s of the shared variables, and gave `work` 245 of arena.
`stmt`, the statements and the initializers of variables, followed once `compileScope`'s routines stood
at file scope: of the groups its static routines form, it had the fewest entry points, `statement` and
`parseConstDeclValue`, and the switch and initializer state for statics of its own. It reaches 37 of
`work`'s variables and seven of its routines; that cost 109 words of image, and gave `work` 302 of
arena. The `declarator` type went to the shared declarations for `parseOneDeclarator`'s prototype, which with the
new header lines their text mentions raised the other units' arena by some 130 words, of which they
have plenty. Two names had to change on becoming shared, `strLen` and
`abort`, libc's `printf` being none too pleased with a variable called `strlen`.
`parse`, the expression parser, came next (`tools/groups.py`, since removed, showed who calls whom in a unit): from
`parsePostfix` to `fullExpression` nothing in `work` called it but `constExpr`, which stayed, since
it alone uses `work`'s `ceTyp` and `ceVal`; in return it calls only `readTypeName`. Five variables
used nowhere else in `work` went with it, `curExpr` the busiest, and `needsFrame`, which
`parseCallArgs` sets, became shared. That cost 38 words of image and gave `work` 492 of arena.
`decl`, the type-specs and the declarators, left once `work` had no nested routine: `parseTypeRef`
and the four routines it shares `ts` with, and the declarator parser, which calls it and is called by
it, with `constExpr` and `mkStandIn`. Of `work` only `compileScope` and `parseParameters` call in, by
`parseTypeRef` and `parseOneDeclarator`, and `decl` calls back only `enterType` and `knownInType`;
the declarator's types and operator stack went with it, and `curDeclarator`, `moreDecls`,
`noExtentOk` and `inTypeDef`, which `compileScope` uses most, became shared. That cost 73 words of image
and gave `work` 268 of arena: its peak is in `compileScope`'s body, which stays.

**Toward two passes.** One image holds the whole compiler and leaves the arena what is left; the
plan is a first pass that parses and checks and writes an intermediate representation, and a second
that generates code from it, each with an image of half the size. The first step keeps one pass and
draws the line inside it: `cgstmt` is the statements' code, called by the parser once it has read a
statement's parts, and it reads no token. The parser keeps no code position: an open statement's
pending jumps live in a `cgframe` it passes along and never looks into, and the jump chains of
`break` and `continue` and the offsets of goto labels are `cgstmt`'s. The parser keeps what it checks
(a goto label's name, line and whether it is defined; `loopDepth` and `switchDepth` for `break` and
`continue`). The calls are what the representation's records will be. The control statements went
first: `if`, `while`, `do`, `for`, `break`, `continue`, goto and labels; the compiler writes the same
text for every test and unit (`test/samecc.sh`, `test/outdiff.sh dir revision`). That cost 154 words
of image. The switch followed (62 more): the parser checks the labels against a list of its own, and
`cgstmt` keeps another, with their offsets, in a record of the switch at the top of the heap, for
`cgEndSwitch` to build the decoder from. Names are still eight characters: `cgSwitchBreak` was
`cgSwitch`. Then `return`, the register declarations of a block (`cgPin` pins a pointer and returns
the entry its name stands for; the block's frame keeps what the block puts back), `asm`, and the
frame words a statement's calls take (55 more). An initializer's place in the module's data is now worked out from its
tree (`initDisp`: the variable, its members, its elements at constant indexes) instead of by forming
an instruction for it and keeping the address field, and `work` calls `parseInitializer` itself
rather than through `statement()` with a flag in `freeRegs`. The instruction thrown away had taken a
symbol-table slot when its address was large, so the units with initializers (`gen`, `parse`) now
number their local symbols differently, and that is the only difference in the text (28 more). A routine's entry and exit followed (35 more): `cgRoutine` gives the registers out and
writes the entry and the register formals' pins, `cgEndRoutine` the exit and the frame size;
`defineRoutine` keeps the check of `main` and the body's statements, and passes whether the
routine needs a frame, which the parser learns from the calls it sees. Last came what the parser still did to
the code generator's state: expression statements (`cgExpr`), an initializer's words (`cgInit`; the
parser still lays out the module's data), the module's start and the tables (`cgSetup`, `cgModule`,
`cgDecls`, `cgFlush`), a string literal's place in the pool (`cgString`), and a call to a routine with
a value, which leaves fewer registers live from the point where the parser reads it (`cgCallSeen`),
before the code of the statement the call is in: in a `for`, the step is read before the body is
generated. `dumpEnumNames` went to `gen`, its one caller (33 more). Then the numbers that went the other way,
from the code generator to the parser. A register pointer's name now stays in the tree as the
parser reads it: typed as the record after `->`, typed as the pointer elsewhere. `cgstmt`'s `regRes`
turns it into the pin's entry, the entry's address, or, as the target of `=`, `++` or `--`, the
register or frame slot. The parser's lvalue checks test for the name (`isRegName`) instead of for
the pin, which the code generator alone knows about now, and `cgPin` records what the name stands
for. An external's symbol is `cgExtern`'s, which writes the slot into the variable's record; the
parser only tells a value above 074000 from an offset in the module's data. `cgCallSeen` takes the
routine. A call takes every scratch register as clobbered, a routine of the file's as an external's:
the registers `cgEndRoutine` once wrote into the routine's flags, and its no-frame bit, changed the
text of no test and no unit, and nothing writes them now. File scope's size comes back from `compileScope` as the parser laid it out, not as the code
generator's high-water mark, which it equalled there (63 more).

## Two passes

`b6ccom -1 x.p2c x.ir` parses and writes the intermediate representation; `b6ccom -2 x.ir x.s`
generates from it. Each call the parser makes into `cgstmt` is a record written where the call would
be made, and pass 2 makes the call when it reads the record, so the two passes write exactly what one
pass writes: `test/twopass.sh` (ctest `ccom_twopass`) compares them on every case and unit.
`tools/irdump.py` prints an IR file. On the machine there are only the two passes, as two programs,
`/usr/bin/ccom1` and `/usr/bin/ccom2`, which `cc` runs through a temporary `.ir` (`B6CCOM1` and
`B6CCOM2` name others, and `B6CCOM` a one-pass compiler to run instead): one program would not have
had the room for a writer and a reader.

**No tables.** Neither pass keeps a table for the IR. A record is written as it is made and read as
it comes, a type or an identifier goes out inline each time it is named, and whatever pass 2 alone
would have had to remember is either a label for `b6as` to resolve or something it finds in what the
code generator already has:

- a wide string is the pool label `.Ls<k>`, and an enumeration's name table is too, the parser numbering
  both (`poolLabs`) and keeping a table's number in its type's `start`;
- a routine of the file is the label `.Lr<n>` at its entry, numbered by the parser when it makes the
  routine's record (`r1.pos`), and a call names the label; an external routine (flags 20, 21) or
  variable is named by its symbol, which pass 2 finds by name (`findExtern`);
- a call takes every scratch register as clobbered, a routine of the file's as an external's: the
  registers the code generator used to write into a routine's flags changed the text of no test and
  no unit;
- a register pointer carries its pin's ordinal, which the parser counts (`irPins`, saved in the
  block's frame): register formals first, in the order `pinFormals` pins them, then each `PIN`; pass 2
  walks `pinList` to it.

**Records.** A header word, the kind from bit 42 up, and then the record's fields, with no count: the
reader reads them as it parses them, and `tools/irdump.py` does the same. Words are the machine's, six
bytes, the high first, so that the host's IR and the native passes' can be compared byte for byte: an
integer is 41 bits of two's complement, and a name, a set or a constant is its word as it stands.
`SETUP` carries `-c`, the one option the code generator reads; pass 2 takes none of its own. `LINE`
gives the source line of what follows, for the code generator's errors, which pass 2 reports with that
line and without the text. `END` ends the file with the size of the module's data and the variables
the file exports, in the order the parser's symbol table holds them. Kinds 2 and 3 are unused.

**Types and identifiers** are shallow, as far as the code generator reads them. A type word is laid
out as the native `pckrep`, with `bits`, `psize`, `pad` and `pk`, and in its low 15 bits: 0, no record;
1 to 6, one of the records the code generator knows by identity, which each pass makes for itself
(`bool`, `int`, `unsigned`, `char`, `void *` and the flat memory array); 7, a record that follows. A
pointer's carries its base, an array's its element type, `perword` and `asize`, a routine's its result,
signature and flags, a scalar's `numen` and `start`, and a structure's only `lsbord`: pass 2 never reads
a member list, which is also why no definition can contain itself. A pointer carried in the word gives
its base's record. An identifier is 0 (none), 1 (`flatMemVar`) or 2 and its class, name, offset, type
and what its class carries: a variable's value, a field's structure and packing, an enumerator's value,
a routine's flags, label and signature, a register pointer's ordinal.

**Trees** are written in prefix order: a node's word (its operator, and which children follow), its
type, then what the operator carries, a number, an identifier or the arguments of a call. A subtree
the parser shares is written each time it is met; written twice, the text is the same on every input.

**Memory.** Pass 2 makes everything a record names in the arena. A statement gives back what it made
at `ENDSTMT`, a routine at `ENDROUTINE`, and an `EXTERN`, `INIT` or `CALLSEEN` record at its own end.
A statement's frame -- the parser's `cgframe`, which lived on its stack -- is a cell in the arena with
the statement's mark and a link to the one outside it, copied out before the mark is given back; a
`FOR` pushes one without a mark, which its statement's end gives back.

**The labels' cost.** They are symbols the assembler now holds: the largest object, `cgstmt`'s, has
221 of the native `as`'s 921, and every unit assembles there to the host's object byte for byte;
`out`'s own table peaks at 252 of its 832 entries, compiling `stmt`.

**The price** is the IR's size: `gen`'s is 60,674 words, where numbered definitions wrote a third of
that. On the machine it goes to a temporary file, and `test/simh.sh` compiles every unit with both
passes in 43 seconds of the host's time.

**The native first pass.** `ccom1` is the front units with `irw.p2c` in place of `cgstmt`, `gen` and
`out`: the same `cg*` entry points, each writing its record, and `main1.p2c` for a driver. It writes
the bytes `b6ccom -1` writes, of every case and unit (`test/pass.sh 1`, ctest `ccom_pass1`). Getting
the two to agree byte for byte found what the text never showed: two places in the host that kept a
stale descriptor when making a new type (`mkIntScl`, `getPtrType`'s fallback), `void *` given 15 bits
in the host and 48 in the native, words the native left as the arena had them (a routine type's
parameter offsets, the name of a wide result's pointer, the module record's class), and the two
reading the token after a block's brace at different points. `ccom1` is 15,071 words; compiling
`work` takes 3,372 of its 12,544 words of arena.

**The native second pass.** `ccom2` is `irr.p2c` with `cgstmt`, `gen`, `out` and `types`, the
type helpers the code generator shares with the parser, moved out of `expr` for it. The parser's
facts the code generator reads -- the built-in types, `curRout`, the nesting and frame template,
`curVal`, `curExpr`, the string buffer -- `irr` defines again, as `work` does in `ccom1`; the code
generator's own state (`liveRegs`, `pinList`, `objHalfIdx` ...) moved from `work` into its units, and
`finalize` takes the exported variables as a list, the parser's in `ccom` and the END record's in
`ccom2`. From `b6ccom -1`'s IR it writes what `b6ccom -2` writes, of every case and unit
(`test/pass.sh 2`, ctest `ccom_pass2`). `ccom2` is 14,270 words with 13,312 of arena;
compiling `work`'s IR takes 2,586 of them.

The IR of `work` is 18,598 words in 4,464 records: expression trees 7,540, the 381 identifier records
3,085, conditions 2,222, line records 1,958. Its text is 42,411 bytes.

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
- **`errline.c`**: the text of an error, from `/usr/lib/ccom.err`; below.

## Messages

There is no listing, as with any Unix C compiler: only the lines with errors are printed, each with
its number and the marks under it. P2C's pseudo-comments, `/*=l1*/` and the like, are gone: such a
comment is a comment.

**Line markers.** A line beginning `# n "file"`, as `cpp` writes them, or `#line n "file"`, says the
next line is line `n` of that file, so `cc`, which preprocesses every `.p2c`, gets messages about the
source rather than about `cpp`'s output. The first file a marker names is the source; an error in
any other is printed under a line with that file's name, the line itself keeping its usual shape so
the marks still fall under it. Names are kept to 59 characters. Any other line beginning with `#` is
an error, which is what an unpreprocessed `#define` meets.
`-V` reports the arena peak; `b6ccom` also names the line being read when it was reached, which is
where the arena was next given back. `work.p2c` is to lose its listing when it is ported.

**The texts are on disk**, a line `n text` each in `ccom.err`, staged as `/usr/lib/ccom.err` on the
`/usr` pack, where it takes one block. `ccom` reads the file when it reports an error, a line at a time
through a buffer of 132 bytes, with `read(2)`: a stream would have cost more code. It was a table of
454 words in the image; moving it bought 272, the reader taking the rest, and the arena grew by 256.
Without the file every message is `Dunno`. Under `b6sim`, where `/usr/lib` is the build machine's,
`B6CCOMERR` names the file. `b6ccom` compiles the same file in (`errtext.sh`), so the two cannot
disagree, and `test/simh.sh` makes an error inside Unix to see the text arrive.

## The format of `char *`

A `char *` is the fat pointer of the rest of the system: the word address in the low bits, the byte
in the exponent. P2C's own format was a flat byte index. `test/charptr/run.sh` measures one against
the other, with helpers written for speed except where noted below; instructions, averaged over the six offsets,
operand loads included in both columns:

| operation | fat | flat |
|---|---|---|
| `*p` | 4 | 15, 1 multiply |
| `*p = c` | 24 | 29, 2 multiplies |
| `++p`, `--p` | 4.3, 6 | 3, 3 |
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

## Structure layout

`b6cc`'s layout (`doc/Besm6_Data_Representation.md` §4), byte for byte; `test/run/layout.p2c` and
`layout.c` check it across the boundary, C filling what P2C reads and back, char pointers to the
parts that begin mid-word included.

- **A `char` array is packed**, six to a word; an `int` array is what takes the place of a
  character a word. The lexer's line buffer is one: it is read a
  character at a time, and a packed one would cost a helper call for each.
- **`char` members share words**, in order and from the top byte down: a `char` takes the next byte
  of the word the `char`s just before it began, and **an array of `char`s goes on from there**, so
  the tar-like `{ char n[100]; char m[8]; char f; char l[100]; }` has `m` at byte 100 and `l` at
  109. Any other member starts a word of its own. In a union a `char` is the top byte. **Rows of
  `char`s follow one another byte by byte**: `char a[3][10]` is 30 bytes, five words.
- **`sizeof` and `offsetof` count bytes**: a `char` is one, an array of `char`s its length, rows
  included, and anything else six to a word; a packed `char` member's offset is its byte. The
  built-in `malloc` takes bytes too, rounding up to the arena's words, so the compiler's own
  `malloc(offsetof(identrec, szBase))` came through unchanged; its one `talloc`, which takes words,
  divides by six. `sizeof` takes an expression without parentheses too, `sizeof sf`, a unary expression
  whose array keeps its own size (`test/run/sizeof_expr.p2c`). It is a keyword, as in C, so it cannot
  be declared, and an operand in parentheses that is not a type name is only the start of the unary
  expression: `sizeof (a)[0]` is an element's size (`test/run/173_sizeof_keyword.p2c`). `offsetof`
  stays a built-in routine, which a declaration can shadow, as C's macro can be redefined.

An array that begins a word, a whole object or a member or row that happens to, is indexed as it
always was. One that need not is reached through a char pointer to its first byte: `charAligned()`
works that out along the chain of members and rows, a member keeping its first byte in the `shift`
an unpacked member does not otherwise use, and `charArrFat()` builds the pointer, so indexing,
storing, `&` of an element and decaying to `char *` are the char pointer's own. Such an array has no
address of its own type (`char (*)[7]`), and is error 27 where one is asked for. Codegen that meets
one anyway says internal error 208 rather than stepping by words. The address of a packed `char`
member is a pointer to its byte.

An initializer is a stream of words, one an item, which cannot say where in a shared word a `char`
goes; so a braced list for a record with packed chars of its own takes its items member by member,
each char or'ed into its share of the word (`initMembers`, `orInitWord`; `test/run/init_chars.p2c`),
as the kernel's `sysent[]` wants. Without its braces such a record is still error 54 rather than a
wrong value, and so is an array of chars that begins inside a word (`packsChars`). A one-character
literal is still a `char` to `sizeof`, where C says `int`.

The whole of it cost 325 words of image (20,111 to 20,436) and 320 of arena; the line buffer
staying a word a character costs 107 more of each.

### Tags

A `struct`, `union` or `enum` tag is a name of its own kind, apart from the ordinary ones, and it
costs no table: **a tag lives in `symHash`, in the mirror bucket** `bucketOf(id) ^ 0100`. With 128
buckets the mirror never coincides with the bucket, so an ordinary lookup of `X` can never meet the
tag `X`, nor the reverse, and the chains compare names anyway. The lexer looks a name up there when
the symbol before it was the keyword, whatever mode it is in, so a tag inside a record body is not
taken for a member. The entry is an ordinary `TYPEID`, so `struct X` then reads as a
type name would, and a block's tags go with its scope like everything else in the table.

One routine, `readTag`, reads the keyword and the tag for both the struct and the enum arm, and
`enterType` makes the entry for a tag and for a typedef alike. `struct X {` enters the tag before
the body, so the body can point to itself. Until the body is
done, and for a `struct X *` written before any body, the tag names a stand-in pointer, which the
declarator takes as it is (`isForwardRef`), as for a typedef used before its definition; the body
sets the stand-in's base. A second body for a tag in the same scope is error 2. `struct X { ... };`
declares the tag alone, and `sizeof` and casts take a tagged type.

Tags cost 122 words of image (20,536 to 20,658), all of it the parsing; the table costs nothing. A
first version took 162: the struct and enum arms each read the tag their own way, and every field
of a packed word stored separately is a read-modify-write of four words, which the entry and the
stand-in pointer were paying a second time beside the typedef path and `definePtrType`.

### Bit fields

**A width is all it takes to pack a member**; there is no `__packed`. A member packs, first fit into
as few words as will hold the record's bit fields, when it says `name:N` or has a narrow integer type
(`int:N`, or a typedef of one such as `textchar`). An integer given a width takes the type `int:N`,
1 to 40 bits. A pointer, an enum, a `char` or a record may be given one too, and keeps its own type: the
width may not be less than the type needs, which is 15 for a word pointer and the whole word for a
`char *`, a byte index that does not fit in less. That is how the compiler's own records say
`typptr rep:15; kind pk:3;`. Bit fields and the byte run of `char`s never share a word, so a `char`
with no width is a byte of the run and one with `:8` a bit field. In a word of bit fields alone the
record's own width is what they use, and that is what lets it pack into another's, as a member with a
width or as the element of an array.

**An array packs** when its element is a `char`, a narrow integer, or a record narrower than half a
word, several to a word; anything wider takes a word an element. The compiler's object buffer is
`int:24 halves[2050]`, two to a word.

**`__lsb struct`** fills each word from bit 0 up, where a plain `struct` fills it from the top. A
member's own order does not leak into the record containing it. The compiler's records are all
`__lsb`, so a pointer put first sits in the low 15 bits and is used as it is loaded.

Dropping `__packed` for this left the compiler's own layout bit for bit what it was and saved 4 words
of image.

## Does the compiler fit?

The two passes the machine runs have 11,456 and 12,928 words of arena. Compiling its own units, pass 1
needs at most 7,433 of them (`gen`), most of it the headers' declarations, and pass 2 at most 2,472
(`work`), holding one routine at a time (`test/stack.sh`, 2026-12-08). The two big files use the buffers
stdio keeps for stdin and stdout (`lib/iobufs.c`), since nothing is left for malloc; a first version let
it fail, and made a system call per character. A program of one's own starts with 6,733 of them free.
Before the port I had estimated 28,297 in all, arena included.

**Taking the nesting out of the compiler's own source**, since C has none: of its 82 nested routines,
`tools/nesting.py` (since removed, with the other one-off tools of the move) told which reach a frame around them and which could move to file scope as they were,
and `test/samecc.sh` proves a move changed nothing, running the native compiler of a revision and the
new one on every test and on that revision's units. The fixpoint cannot: both of its compilers compile
the same source, so a name that came to mean a different variable would pass. A moved routine is
`static`. A routine's record costs the same nested or not, 8 words and 3 a parameter, but it lives as
long as the scope it is declared in, and `work`'s peak falls in `compileScope`'s own body. A routine moved
out from level 3 was alive there anyway; one from level 4 was not, and costs its record at the peak.
The first nine, which reach no frame (`escape` in `lex`, and in `work` `isCheapLval`, `enterType`,
`mkStandIn`, `isMain` and the initializer's `addInitItem`, `putGap`, `emitInit`, `packsChars`), left
the image as it was and cost 72 words there, six of them from level 4. Moving the routines of level 3
is no cheaper once they use `compileScope`'s locals, 190 words of frame reached through the display.
Reached through a pinned pointer instead, `P->x`, they cost code and, worse, trees, three nodes for
one in every expression, and only 19 words of arena would have been left; made file-scope statics,
they cost their storage in the image. So `gen` was split off first, to make the room, and then
`compileScope`'s variables became `work`'s statics and its 28 routines left it as they were (`tools/hoist.py`
did the moving): 190 words of image, the frame that had been on the stack. `compileScope` recurses, once
for each routine with a body, and what the nested call sets up afresh and the caller still needs is
one struct, `curRout`, its frame and parameters among it, saved and put back by two assignments; what
is always back at its start value when a routine is declared, `freshState()` sets again. The struct
costs a tree node at each use and saves a local's record for each member, a gain of 23 words of arena
over saving ten variables one by one. `work` has 300 words to spare; nested in it still are `statement`'s
15 routines, `parseTypeRef`'s 4 and five more. In `parse`, split off since, the last two went by
passing what they read of their parent's frame as arguments: `stdCall` takes `factor`'s `routine`,
`bldByPrc` the operator and operands of `parsePrc`, which recurses; 3 words of image, 11 of `parse`'s
arena. Still nested: `statement`'s 15 in `stmt`, `genFullExpr`'s 11 and `setAddrTo`'s 1 in `gen`,
`genOneOp`'s 5 in `out`, `parseTypeRef`'s 4, `initTables`' 2 and `compileFile`'s 1 in `work`.
`lex` went next. `inSymbol`'s own body skips blanks and dispatches; everything else of its frame was
`lexer`'s, so it is `lexer`'s locals now, the 137-word `localBuf` among them, and `doCharConst` takes
that buffer and the TEXT flag and returns where the literal ended, its scratch its own. The restart
point a comment or `_Noreturn` jumps back to became a static: `inSymbol` re-enters itself only through
`error`'s `skipToEnd`, which never returns. 22 words of image, 14 of them reaching `localBuf`
through a pointer, 8 the jump buffer.
`out`'s `genOneOp` does not recurse, so the five routines nested in it share its state as statics:
the instruction count, the instruction and label at hand, the label list. Its 201-word buffer stays on
its stack, which costs no image, and they reach it through a static pointer; `processInsn` takes the
position and keeps its scratch. 28 words of image, 23 of them code, and the image crossing a 64-word
boundary took the arena down by 64.
`gen`'s `genFullExpr` recurses, and four of its eleven routines call it back, but none of them needs
its frame after returning: each read the operand lists or the node at hand, and what two of them
wrote, the other list and a scratch word, `genFullExpr` never reads afterwards. So each takes what
it read as arguments (`genHelper(otherIns)`, `genComparison(curOP, otherIns)`, `genEntry(exprToGen)`
and so on), and the scratch word is the two routines' own. `setAddrTo`'s `getOffset` returns the
offset it used to store. 18 words of image; `gen` needs 47 more of arena, and its stack goes 19 words
less deep, the parameters costing less than the frame they no longer share.
`stmt`'s `statement` had fifteen, ten of which never reached its frame. Of the rest, `reportStmtType`
and `standProc` take the line and the routine they read; `ifWhileStatement` takes the address of the
branch target it sets, since on an error it leaves it as it was; `structBranch` takes the jump buffer
of the `statement` that called it, each having its own; `setStrLab`'s pointer was its own scratch.
`caseStatement` had a `startLine` of its own, set and never read, while the `reportStmtType` it calls
printed `statement`'s: it takes that one now, and the dead one went. 15 words of image; the stack
goes 19 words less deep compiling `work`.
`work`'s last seven followed. `initTables`' two shared only a loop index, now each one's own;
`regSysProc`'s type and counter became statics beside it. `parseTypeRef` recurses through
`parseRecordDecl`, which recurses itself for an anonymous member and shares the layout and the field
chain with its caller: what the four routines share is one static, `ts`, which `parseTypeRef` copies
aside on entry and back before its one return, the routines taking it as they find it. Pointed to and
pinned instead, it cost 86 words of image against 30. Declared ahead of `compileScope`, the four and their
types cost 165 words of arena at `work`'s peak, in `compileScope`'s body, where every record declared
before lives; they come after it now, and `work` needs 21 more than before. With that, no unit has a
nested routine left.
`ccom.cc` follows. It modelled a nested routine as a struct whose constructor is the body, its members
the frame, and a stack of them, `X::super`, through which the routines inside reached it. For these
five parents the structs became functions and their routines take the same arguments as in the units.
The host's own shapes stay where they differ: `structBranch` throws rather than jumping through a
buffer, `processInsn` is the body of the loop it had been inline in, `genOneOp`'s buffer is static,
there being no image to keep it out of, and `lexer` answers whether to scan again where the native one
jumps back. `b6ccom` writes the same text for every test and unit as before. Then `work`'s:
`compileScope`'s frame is `curRout` and file-scope variables, saved and set afresh around a nested
routine as in `work`; `parseTypeRef`'s is the static `ts`, kept aside around each call, with
`lsbOrder` and `isForwardRef` global as they are in `work`, which is what the two compilers must agree
on; and no `X::super` is left. The switch's clause chain took `work`'s name, `chain`, since the
host's `prev` collided with locals elsewhere.

**A fresh read of the sources** (2026-12-08) took out what nothing reached -- switch arms no node
selects, values written and never read, branches past a `return`, a stand-in case no stand-in is made
for -- and put repeated code in one place: `newList` for the eight places that start an instruction
list, `genBoolAnd` as one decision per operand instead of a nine-way tree, `convAssign` for the check
and conversion of arguments, initializers and return values, `mkScalar` for the built-in types.
`ccom1` went from 16,288 words to 16,169 and `ccom2` from 14,770 to 14,662, with the text of every
test and unit unchanged. A helper that saved nothing was not kept: `loadWith`, for the three
instructions that load by WTC, cost exactly what its five callers saved.

**What a header costs** (`test/hdrcost.sh`). A routine declared takes 8 words of arena and each parameter
3 more, `...` included, whatever its type: the parameter names stay in the signature. `<stdio.h>`, 58
routines with 113 parameters and the `FILE` typedef, takes 885 words; `<string.h>` 352; `<math.h>` 449.
`<stdlib.h>`, `<ctype.h>` and `<unistd.h>` do not get through yet, and by the count of their
prototypes come to about 1,300 together, so the usual five take some 2,500 and leave a program about
4,400. `<curses.h>`, 112 routines, would take 1,500 on its own. Every word stage 6 adds to the image
comes off the same arena. These are the headers as `b6cc` has them; the native compiler gets its own
`<stdio.h>`, which can leave out what few programs call. Leaving parameters unnamed saves nothing,
since an unnamed one still gets a record; keeping only their types would save about a third.

What bought room: the literal table is a hash emptied after each routine, 256 words for 1,000; symbols
are found through a hash of 128; long names moved into the symbol table, 180 words; the pool and the
initialized data are written out as they are read. The error texts went to disk, 272 words. The levers left
are the symbol table (833 words) and hoisting routines out of `compileScope`.

The stack, a separate 4,096 words, reaches 2,075 while compiling `work` (`test/stack.sh`), and about the
same for twenty nested parentheses. `test/frames.py` lists the frames and the recursive cycles.

## The driver

`cc x.p2c`, here and on the machine, is `ccom`, `as` and `ld` with `-lccom` ([../cc/README.md](../cc/README.md)).
`kernel/test/multi` does it inside Unix, with nothing pinned. The manual page is `ccom(1)`.

## Machine instructions: `asm`

`asm(...)`, P2C's `besm` until 2026-12-08, lays instructions into the code where it stands, as
numbers: `asm(02200000)` is one half-word as written, and `asm(0100000 : x)` forms the instruction
that loads `x` (stores into it, when it is a variable) and replaces its opcode, so that the compiler
supplies the register and address fields -- which is how an insert reaches a local, a frame slot or a
register pointer. The list is padded to a word after its last item (`test/run/148_asm_multiple.p2c`).
Text is not accepted: the routine's code is held in a buffer whose offsets the compiler computes
(`.L40015+28`), and an insert of unknown length would make every offset across it wrong, short of
counting halves as `b6as` does. With labels for jump targets instead of the buffer that problem goes,
and an `asm("...")` of whole lines naming globals, clobbering every scratch register as a call does,
could follow. `b6cc` has no `asm`; the `__besm6_*` intrinsics are what the two compilers share, and
what the kernel uses.

## Bit sets

A word used as a set of bits, numbered from the top as `ccom.cc`'s `Bits` numbers them, is written
the way `ccom.cc` writes it: `Bits(a, b, c, d)` for up to four elements, ORed together for more, and
`BitRange(a, b)`, both `defs.h` macros on `E48 >> n`. Until 2026-12-08 P2C had Pascal's bracketed
sets, `[a, b, c:d]`, built by `factor`; `tools/sets.py` rewrote the units' 101 and the constructor
went, and `[` no longer starts an expression. `ccom1` lost 77 words (16,177 -> 16,100); `ccom2` is
unchanged, and so is every unit's text but where the constructor was.

`Bits` picks `Bits1` to `Bits4` by counting its arguments, the usual idiom, which needed two
`b6cpp` fixes of 2026-12-08 (`../cpp/README.md`, "Macros"). The folded shifts cost arena while
compiling, their nodes living to the end of their statement: pass 1's peak went from 7,388 to
7,408 words (`gen`; `work` and `decl` +24). Pass 2's is unchanged.

## Expression types

An operator's result has the type C gives it (2026-12-08; `promType` and `arithTyp` in `expr.p2c`
and `ccom.cc`). A char, a `bool`, an enum or an `int:N` is promoted to `int`; a shift has its
promoted left operand's type, unary `-` and `~` their promoted operand's; `+ - * / %`, `& | ^` and
the arms of `?:` take the usual arithmetic conversion, `real` if either operand is, else
`unsigned` if either is, else `int`. Before, `& | ^` took the right operand's type, every other
integer result was `int` but a product with an `unsigned` operand, and `?:` the then-arm's type,
the arms having to match.

An `unsigned` is the whole 48-bit word, and its arithmetic is compiled as `b6cc` compiles it
(2026-12-08): `+`, `-`, `*`, `/`, `%` and unary `-` call the `libruntime` helpers `b$uadd`,
`b$usub`, `b$umul`, `b$udiv`, `b$umod` and `b$uneg`, modulo 2^48, except that `*`, `/` and `%` by a
constant power of two above 1 are a shift or a mask; `<` and `>=` call `b$ult` and `b$uge` (the
parser has already turned `>` and `<=` round), whose 0 or 1 is a `bool` the branch tests as it
stands, the helpers leaving the logical omega. Equality, shifts and the logical operators are the
signed ones. The helpers keep to the light convention (left operand on the stack, right in the
accumulator, r11-r14 free), so they go through `genHelper` as `b$padd` does, and `unsHelp` picks
them: an ordering is unsigned if either operand is, arithmetic if its result is. What it replaced
was the m-mode multiply, low 40 bits, and an inline reciprocal division, exact below 2^40.
`test/run/154_usual_conversions.p2c` prints what a `b6cc` build of it prints, but for the big
literals, which `b6cc` types `int`.

`unsigned short` is 40 bits (2026-12-09), for the product the old `unsigned` had: an `int` holds
every value, so it promotes to `int` as C has it, and an `int` product whose operands are both
known to lie in 0 .. 2^40-1 -- an `unsigned short`, a `char`, a `bool`, a constant in range, or
such a product (`inUs40` in `types.p2c`) -- is `a*x; yta 64`, the low 40 bits of the product
without `c$mi`'s sign. So `(unsigned short)words * 6` is three instructions and no call
(`test/run/49_unsigned_short.p2c`). An assignment or a local variable's initializer reduces the
value to 40 bits (`maskUs40`), an `aax` unless it is in range already; a cast, an argument and a
result do not, nor `us += x`, staying below 2^40 being the program's promise there, as an `int`'s
is not to overflow -- `us + 1` at 2^40-1 is just that overflow, since `USHRT_MAX` is `INT_MAX`
here. A constant converted to one is reduced at compile time (`toUs40`), so
`unsigned short a = -1` is 2^40-1. `b6cc` has it the whole word,
its `<limits.h>` saying `USHRT_MAX` is 2^48-1, and multiplies it by `b$mul`; a value it stores can
have bits above 40, which the cheap multiply would read as an exponent. In the IR it is built-in
type 8, 7 being the code for a record that follows. Two things came with it: a run of specifiers
with `unsigned` anywhere in it is unsigned, where `unsigned long` and `unsigned short` had been
`int`; and a cast or `sizeof` takes a run of type keywords, `(unsigned int)x` and `(long long)x`
having been errors.

The units keep to `int` where it is enough, so that none of this reaches them but a power of two:
`typeSize` returns `int`, `__besm6_anx`'s `unsigned` is cast, and `10U *`, `48U` and the like lost
the `U` that once bought the cheaper multiply.

An octal or hex literal with a bit above an int's 41 is `unsigned`, as C makes one too big for an
`int`; the units' masks are, and compile to the same text. A character constant is an `int`, as in C, so `sizeof('A')` is 6 (`test/run/107_char_literals.p2c`).
A `switch` takes the range that bounds its chain of compares from its subject's type, to which C
converts the labels, where it took the first label's. The chain that counts down an index
register holds 15 bits, so on an `int` subject with character or enumerator labels it matched
`'b' + 32768` as `'b'` (`test/run/45_switch_wide_subject.p2c`); that subject now takes the
accumulator chain. Where the units switched on an `int` carrying a small enum's values, the
subject is cast to the enum, `switch ((kind)irR())` and `switch ((state)(noInit ? ...))`, and
keeps the shorter chain.

One deliberate difference: a comparison, `!`, `&&` and `||` are `bool`, not `int`, and so are
`?:`, `&`, `|` and `^` of two `bool`s. A `bool` is an int that is 0 or 1, and the code generator
keeps a condition in a form it reads off that type (`omegaIsZeroTest`, the `aex` making one a
value), so typing them `int` would only lengthen the code. The operators' typing left every test
and unit compiling to the same text; the character constants and the switch bound changed the
text where described above.

Constant comparisons still fold when an operand is `unsigned`, ordering the two words as 48-bit
unsigned numbers (the native compiler compares their 24-bit halves, having no unsigned compare of
its own), so `_Static_assert(0x10000000000 > 1, ...)` holds as it did when that literal was an
`int`. An unsigned `+ - * / %` or unary `-` of constants folds as it would run, modulo 2^48: the
native compiler casts its operands to `unsigned`, which makes its own fold call the `b$u` helpers,
and the host masks a 64-bit result. Before, both folded it as `int`, the host modulo 2^41 and the
native compiler by the machine's integer add, which renormalizes past 2^40, so
`(1U << 40) - 1` came out `017777777777777` from one and `067777777777777` from the other.

## Routines and the library

As in C, a routine defined at file scope is exported (`.globl`) unless it is `static`, and a
prototype at file scope declares an external routine unless it is `static`; one that the file
defines after all is the same routine, its earlier calls naming it. Error 85 is left for a `static`
routine never defined, and for P2C's nested routines. A routine nested in another may not be
`static`. A variable at file scope may likewise be declared `extern` and defined later, and declared
`extern` again before or after, when the types agree (`sameType`: the same kind and size, pointers
and arrays by their elements, an array's length left out of one); the definition takes over the
record, and the code compiled before it, which named the external, reaches it by the name
`finalize` exports (`test/run/extern_define.p2c`). Any other second declaration is error 2. After
an earlier error the check can miss an array's other length, the arena behind the first array's
type having been given back. The compiler's own routines that no other unit calls say `static`; the rest are
declared in the headers.

Nothing of the library is built in any more: `printf` used to be predeclared, by text the lexer read
before the source, and that is gone with the machinery for it, so `<stdio.h>` declares it, or a
prototype does (`defs.h` has one). `_Noreturn` is a keyword the lexer drops. With `const` and tags
this is what `<stdio.h>`, `<string.h>` and `<unistd.h>` needed (`test/run/headers.p2c`).

A declaration at file scope shadows a built-in routine (`abs`, `malloc`, found at scope 0), so
after `<stdlib.h>` they are libc's, as in any C program; without it the built-ins stay, which is
what the compiler's own sources, using no header, count on. An `extern` array may leave its size
out, and then takes any index, a constant one included: its extent is 0 until a definition gives one
(`test/run/extern_unsized.p2c`). The address one past an array's end, `&a[N]`, is C's and passes the
bound check; `a[N]` and `&a[N+1]` do not (`addrElt` in `gen`, `test/bad/index_past_end.p2c`). An
array cast to a pointer, or to a type of another size, is its first element's address, as in C
(`(caddr_t)buf`, `(unsigned)tbl`; `test/run/array_cast.p2c`), where it used to be error 21. A `char`
array is its address in any cast, as in C, so `(uword)s1 == (uword)s2` compares two addresses. Any
other one-word packed array cast to a scalar word is still its contents, which is how two of them
compare by what they hold (an `int:8` array in test 19; test 109 reads a `char` array's word through an
`int *`). For a while
a one-word array cast to a pointer read its contents too, and the kernel's `(struct trap
*)u.u_stack`, `u_stack` being `int [1]`, loaded the stack's first word for the trap frame's address.
A constant word pointer cast to a char pointer is a char pointer, as a variable is (`(caddr_t)(int
*)BADDR` in `xalloc`): `convPtr` used to leave every constant alone. That includes 0: `(caddr_t)(int
*)0` is byte 0 of word 0, as in b6cc, which `core()` needs for the image's first block (`kernel/test`'s
`core`); a bare `0` cast to a char pointer is still null. Two char pointers compare in full, byte
offset included, but a comparison with the literal 0 masks off the marker and the offset and asks only
whether the word address is 0, in both compilers: so `(caddr_t)(int *)0 == 0` holds and `== (char *)0`
does not (`test/run/const_ptr_cast.p2c`).

**The value of a store to a packed member is the member's**: the store leaves the whole word in the
accumulator, so `genCopy` describes its result as that slice of it, which whoever uses the value
extracts (`--xp->x_count == 0`; `test/run/slice_value.p2c`). It used to be the word, and the
assignment arm called it one.

A compound assignment or `++`/`--` whose lvalue is not cheap to reach twice (`isCheapLval`) saves its
address once, on the stack, and a sentinel (`STKLVAL`) stands for it in the read and in the store. A
packed member there, `proc[0].p_flag |= 1` or `u.u_procp->p_flag |= 4`, used to be error 48; the
sentinel now carries the slice's shift and width beside the word's address. A byte reached through a
char pointer keeps the pointer in a frame slot instead (the store pushes its value, which would cover
a second copy on the stack), and a char of a packed array at an index worth computing once,
`u.u_pofile[uap->fdes] |= 1`, is made such a byte first (`rmwLval` in `expr`;
`test/run/rmw_packed.p2c`). And an `extern` variable is a reference to a symbol defined elsewhere, no longer a common
of its declared size: a common satisfies the linker, which then never pulls in the library's
definition, so `<ctype.h>`'s `_ctype_` came out a block of zeros. `<ctype.h>` works now;
`<stdlib.h>` stops at `div_t div(int, int)`, a routine returning a struct of two words.

P2C's `assembler` and `fortran` after a parameter list are gone: once a prototype was external by
itself, `assembler` only set a flag that made the routine's type differ from an ordinary one's, and
`fortran` was a relic of the Dubna library. A call compiles to the same code either way. A
prototype may be repeated, as in C, and `extern` on one changes nothing at file scope. One declaration
may declare several routines, and variables among them, `void scread(dev_t), scwrite(dev_t);`: a
prototype followed by a comma, or a declarator with a parameter list after a variable, goes back to
where a declarator is told routine from variable (`test/run/proto_list.p2c`).

Inside a routine, `extern` on a variable gives it no storage: the file's own variable of that name,
if one is in sight, static or not, is the one meant, and otherwise an external
(`test/run/168_block_extern.p2c`). It used to be taken for a local, without a word. A routine may
declare an external routine of its own by a prototype, but not one the file already declares:
that is error 2. The test for a definition completing a prototype took the file's pending one for
the routine's own and walked the wrong list, crashing `b6ccom` and looping `ccom`; it asks now
whether the name was found in this scope. A block inside a routine takes no declarations but
`register` ones.

## `const`

`const` is read and dropped wherever a header puts it: before a base type, after a `*`, in a
parameter, member, cast or `sizeof`. Nothing is made read-only. A declaration that *opens* with
`const` is still P2C's named constant, which must have its value, so `const char *p;` as a
declaration of its own is refused; no header writes one. It cost 7 words of image.

## Names

A name is eight characters of six bits, which is enough for a word to hold it and for a comparison
to be one instruction, and that is to stay the limit. The six bits are a code of its own: the digits are 0 to 9, the capitals 10 to
35, the small letters 36 to 61, `_` 62 and `$` 63. That is all 64, so capital and small letters are
different and `b$div` can be declared and called. A name is right-aligned in its word, and since none
begins with a digit, the zeros in front of a short one are padding and nothing else: `x`, `x0` and
`x00` are three words. A `$` may not come first, which `b6as` would take for a raw opcode.

Keywords and the predefined names are small letters, as in C. A `t'...'` or `t"..."` literal is in the
same code, so a character outside it is an error, and a `t"..."` string ends in `$`, the last code,
as an ISO one ends in 0. The tables `libccom.a`
keeps for packed arrays are `c$0N`, N the code of the element's width: `c$08`, `c$0C` for 12, `c$0G`
for 16, and `c$07` for 24.

An external of four characters or fewer sits in the left half of its symbol-table entry and a longer
one takes the next entry, so the text writer reads a name back right-aligned either way. Before the
code had a character with code 0, names in the table were left-aligned, which would now confuse `ab`
with `ab00`.

Dubna's code agreed with ASCII on letters and digits, kept the Cyrillic where the rest of ASCII is,
and had no `_` or `$`: `_` was `*`, and `/` stood for the `$` of the runtime's names. Between it and
this code the compiler used DEC's SIXBIT, ASCII less 040 with small letters folded to capitals.
