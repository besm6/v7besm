# CLAUDE.md

Guidance for Claude Code (claude.ai/code) working in this repository.

## What this is

A port of **Unix v7 to the BESM-6**, a Soviet 48-bit-word mainframe.

- **`kernel/` + `include/`** — the v7 kernel (from Robert Nordier's v7/x86 port; see
  `COPYRIGHT`), cross-built here and **booting under SIMH** to multi-user shells.
- **`cmd/`** — the toolchain as host tools, including `b6sim`, a user-level a.out simulator,
  plus **112 native BESM-6 programs** staged into `build/rootfs/` for the root image — the count
  is `b6_prog()` calls under `cmd/` whose `DEST` is not `test/…`, and nothing but that rule
  (`/usr/bin/ccom1` and `/usr/bin/ccom2`, which `native.sh` builds, are two more).
- **`lib/`** — cross-built `libc.a`, `libm.a`, `libtermcap.a`, `libcurses.a`, `crt0.o`.

**The narrative lives in the per-directory READMEs, and that is where to look before touching
anything**: `kernel/README.md` and `doc/Besm6_Kernel_Reference.md` (memory model, hardware
rules), `cmd/README.md` (the twelve-point porting recipe and the table of what was refused), and
most `cmd/<prog>/`. Two things are external: the C cross-compiler vcc
<https://github.com/sergev/vcc/> (`/home/vak/Project/Claude/vcc`), supplying the three passes,
`libruntime.a`'s `b$*` helpers and the ten freestanding headers, all installed under
`<prefix>/share/vcc/besm6`, and SIMH <https://github.com/besm6/simh/tree/master/BESM6/>.

## Building

**One CMake project** behind a thin top-level `Makefile`; `kernel/` and `kernel/test/`
Makefiles are wrappers over the same `build/` tree. From the repo root:

```sh
make            # configure into build/ and build everything
make test       # build unit tests without running them
make run        # run the whole suite via ctest — every label, kernel SIMH tests included
make install    # install b6* tools, include/, and the archives into ~/.local
make web        # assemble the website into build/web/ (braam/, NOT part of `all')
make serve      # ...and open a browser at it (scripts/serve.py, port 4199)
make clean; make debug; make    # reconfigure as Debug (default RelWithDebInfo)
```

**Do not** invoke `cc`/`clang` by hand or run `cmake --build` directly — always go through the
top-level `make` targets. Everything builds `-Wall -Werror -Wshadow`. Tools install
`b6`-prefixed (`b6cc`, `b6as`, `b6ld`, `b6cpp`, `b6sim`, `b6fsutil` and the binutils);
`include/` goes to `<prefix>/share/besm6/include`. `kernel/`, `lib/` and the native programs
are guarded on `libruntime.a` being installed.

Link order is a contract — **`b6ld` scans each archive once, in order**:
`crt0.o … -lcurses -ltermcap -lc -lruntime`. The kernel takes `-lruntime` alone (own `printf`
in `kernel/prf.c`, no libc). `b6_prog(... LIBS ...)` **emits that order rather than the
caller's**.

### Native BESM-6 programs

One `b6_prog()` call in `scripts/BesmCross.cmake` per program:

```cmake
b6_prog(init DEST etc/init SOURCES ${CMAKE_CURRENT_SOURCE_DIR}/init.c)
```

It stages the program into `build/rootfs/` and registers a `rootfs_<name>_size` ctest guarding
the two **user** address-space ceilings, whose failures are otherwise silent:
`const+text+data+bss` ≤ **28,672 words** (32 pages less the 4-page stack at `070000`), and no
relocatable symbol above word **32,767** (a 15-bit pointer's reach). Two more ceilings it
cannot guard, and both bind in practice: **no struct may exceed 4,096 words** (a member is a
12-bit offset from a base register — move the big arrays to file scope), and the **4,096-word
stack**, where a long function costs 1.5–2 words per source line before any array.
`cmd/README.md` §6 is the account.

**The root image has 932 free blocks of 2000**, the `/usr` pack 1,126 and the test pack 1,694.
**Take the number from a build** — `b6fsutil` prints it on every image — rather than from this
sentence, which has drifted before. Which disk you are spending depends on the `DEST`: a
`usr/…` path costs the `/usr` pack, everything else the root. Budget more than the program: a directory it needs is a
block, a program past 6 blocks pays an indirect block too, a data file can dwarf the program
(`calendar` is 42 blocks, 29 of them the database), and an edit to a file already on the image
can cross 3072 bytes and cost a block that looked free. `cmd/README.md` §7 is the account.

**Twelve programs are built twice** — `cpp`, `as`, `ld`, `nm`, `size`, `strip`, `disasm`, `ar`,
`ranlib`, `cc`, `yacc`, `lex` — as the host `b6*` tools and, from the same sources under
`cmd/<x>/rootfs/`, as native `/usr/bin/*` reproducing the host tools' output byte for byte. A
second native build needs that subdirectory, `cmd/<x>` being added above the `B6RUNTIME_LIB`
guard where `b6_prog()` does not yet exist. Size profiles are keyed on the `besm6` macro `b6cpp`
predefines (`cmd/cpp/defs.h`, `cmd/as/as.h`, `cmd/ld/intern.h`, `cmd/yacc/dextern.h`,
`cmd/lex/ldefs.h`). **Native `cc` cannot compile C** — `vparse`, `vlower`, `vgenbesm6` cannot
be built for the target — and says so. `yacc` and `lex` each stage a data file too,
`/usr/lib/yaccpar` and `/usr/lib/lex/ncform`, and neither will run without its own; `ccom`'s
`/usr/lib/ccom.err` holds its error texts (`B6CCOMERR` under `b6sim`). Where a
profile cuts a table that is `calloc`'d rather than declared — `lex`'s are — **`rootfs_<x>_size`
sees none of it**, and the program links, passes every check and dies in `malloc`.

**`cmd/ccom/` is a second, small compiler that does run on the machine** (`cmd/ccom/README.md`).
`b6ccom` (`ccom.cc`, a host tool) and the native passes (its own `.p2c` units, built by `native.sh`
and not by `b6_prog()`) compile P2C, a C dialect, to `as` text for this C ABI, and must write the same
text byte for byte: **change both or neither** (ctest `ccom_self`; label `ccom` for the rest). `b6ccom -1`/`-2` runs it as two
passes through an intermediate representation and must write the same text again (ctest `ccom_twopass`);
the machine has only the two passes, `/usr/bin/ccom1` (front units and `irw.p2c`) and `/usr/bin/ccom2` (`irr.p2c` and
the code generator's units), which must write the host's IR and text byte for byte (ctests `ccom_pass1`, `ccom_pass2`). Programs
link with `/lib/libccom.a` before `-lc`; `cc x.p2c` does all of it, on either machine. It is not C yet, and names are eight characters for good.

**Bulk I/O moves a word, not a byte**: six chars pack big-endian into a 48-bit word and a word
on disk is six big-endian bytes, the same bit pattern, so where a stdio cursor sits on a word
boundary one load or store replaces six `getc`/`putc` expansions (`lib/libc/stdio/`,
`cmd/libaout/{fgetw,fputw}.c`; guard in `cmd/libaout/fastio.h`). `fgeth`/`fputh` deliberately
do **not** — a half-word leaves the cursor unaligned. Two consequences: **a stdio buffer size
must be a whole number of words** or the path dies after the first refill, and **every
relational lowers to an out-of-line call** (`b$ge`, `b$lt`, …), even `x >= 0` in an `if`.

Traps: there is **no
`int64_t`** (an `int` is 41 bits, an `unsigned` exactly 48, so only what holds a whole word
becomes `uword_t`); **signed→unsigned reinterprets the word**, so `(unsigned)-1` is 2⁴¹−1 and
not all ones — write `~0U` (vcc's design; `doc/C_Compiler_Issues.md`); **no VLAs and no flexible
array members**; a **`double` is one word** (5.42e-20 … 9.22e+18, twelve digits) and a
**floating overflow is a machine FAULT** that `kernel/trap.c` turns into `SIGFPE`, so a range
test goes *before* the operation — underflow raises nothing and silently becomes zero;
**no `posix_spawn()` and no `waitpid()`**, `<sys/wait.h>` having
`wait(int *status)` only -- its gate takes no argument, the status coming back in `r12`, but
the function stores through the pointer unless it is 0, so a `wait()` declared without one
writes wherever the accumulator happened to point (`lib/libc/sys/wait.S`); and `mkstemp()`/`mkstemps()` are **not atomic**, this kernel
having no `O_CREAT` and no `O_EXCL`.

`build/rootfs/` is staged only, never installed, and also carries
`/lib/{crt0.o,libc.a,libruntime.a,libccom.a}`, `/usr/include` and `/usr/man` through the top-level
`CMakeLists.txt`'s `B6_STAGE_*` lists (`/usr/man` is 206 pages). **`scripts/root.manifest`**
describes the root image; paths resolve against `b6fsutil`'s working directory
(`build/kernel/test`), and modes (seven setuid) and the hard links (`/bin/[` → `/bin/test`,
`/bin/less` → `/bin/more`) live there rather than in the staging tree.

**There are three disks**, one staging tree short of three, because `build/rootfs/` feeds two
of them.

### The website

**`braam/` builds `build/web/`** — the same Unix in a browser tab, on two screens, one Consul
line each. Read `braam/README.md`. It **assembles only**, out of three trees: braam-core's
prebuilt `build/web/` and `build/rootfs/`, braam-apps' `emulators/simbesm/besm6.wasm`, and this
tree's `build/kernel/unix` plus the two packs. Missing any of them is a `message(STATUS)` and no
target, never an error — an ordinary `make` here must not want a wasm toolchain, which is also
why `web` is **not in `ALL`**. Braam's init runs `/etc/init` if the boot archive carries one,
which is how the page starts `/bin/besm6` rather than a shell; the second canvas says
`shell: false`, without which the Braam shell there would hold the keys `tty26` needs. The
three BESM-6 files go to `/pkg/share/besm6`, the last branch of simbesm's `find_data()`, so
nothing in the simulator changes. `ctest -L web` boots the assembled site headlessly under
braam-core's harness and **skips** when `make web` has not been run.

**`scripts/usr.manifest`** is the second: the manual, the headers, the toolchain and
`/usr/lib` as `usr3100.disk`, 788 blocks that were on the root until it existed. **The pack's
root is what mounts at `/usr`**, so `/usr/bin/cpp` is spelled `/bin/cpp` there, and
`egrep.1`/`fgrep.1` → `grep.1` is its three-way link. `/etc/rc` fscks `/dev/rmd1` and mounts
`/dev/md1` on `/usr` **read-write** — `/usr/spool/at` and `/usr/spool/mail` are written at run
time — so `multi` converts a copy of its own at volume 3101, as it already does for the root.
It is staged out of `build/rootfs/usr`, the root's own tree, which is why nothing moved for the
split and why `usrimg` depends on `rootfs`; the price is that `build/rootfs/` no longer holds
exactly what `root.img` holds.

**`scripts/test.manifest`** is the third, and the only one with a staging tree to itself
(`build/testfs/`): the `lib/test` programs, which were `/usr/test` on the root until the **test
pack** existed and are now `/test/*` on `test3077.disk`. Nothing mounts it automatically —
`/etc/rc` has no line for it, deliberately — so a dialogue that wants them types
`/etc/mount /dev/md7 /mnt -r` and reads them as `/mnt/test/*`. It is attached `-r` and mounted
`-r`, so one shared copy serves every test; only `kernel/test/core` uses it.

**Drives**: `md0` root, `md1` `/usr`, `md2` and `md3` reserved for a future `/tmp` and `/home`,
`md7` the test pack. All eight have raw twins (`/dev/rmd0`…`/dev/rmd7`); `rmd4`–`rmd6` are the
unassigned ones, and are what a manual page should name when it wants scratch.

**Porting v7 userland**: read `cmd/README.md`, the twelve-point recipe. `vparse` is **strict
C11** — no implicit `int`, no K&R parameter lists, no shadowing — but what bites is that v7 assumes `int` and
`char *` are the same thing: a flag packed into bit 0 of a pointer, a mask rounding to a word
assuming `BYTESPERWORD`, pointer casts that *floor* rather than round. Also: `long` is one
word; `BSIZE` is 3072 bytes but tools report 1024-byte blocks; `DIRSIZ` 18. **`opendir(3)` is how
a pathname is walked** and there is no other reader in the tree, so hand-rolling
`<sys/dir.h>` is a regression, not a shortcut — `readdir()` skips the `d_ino == 0` slot and
terminates the name, which a raw `char d_name[DIRSIZ]` is **not**. `<sys/dir.h>` is for the five
programs holding a raw disk block rather than a directory: `fsck`, `mkfs`, `ncheck`, `dcheck`,
`pstat`.

### Kernel

```sh
cd kernel && make          # produces `unix', unix.nm, unix.dis
make demo                  # boot under SIMH (besm6 unix.ini) — an interactive session,
                           # not a test run; the tests are the top-level `make run'
```

Built with the **in-tree** tool targets, so a rebuilt `b6as` relinks with no `make install`.
`make` prints `b6size -w unix`: the image **must end below `054000`** (`KEND`). Everything is
archived into one `libunix.a`, and **`besm6.o` must come first in `OBJ`** so its const
contribution pins the interrupt/extracode vectors at their fixed addresses. `brz.s` and
`syscall.c` are separate files because `kernel/test/` links them directly. Header dependencies
are **coarse, not computed** (`b6cc` has no `-M`): every object depends on every
`include/sys/*.h`, and a **new header file** needs a re-configure.

### Tests

**Kernel tests run on real SIMH, and the top-level `make run` already runs them** —
`kernel/test/`'s targets hang off `build_tests`, so `make test` rebuilds `root.img` and the
test images too. `cd kernel/test && make test` is the same thing narrowed to `-L kernel`. What
is *not* safe is a bare `ctest -L kernel`, which builds nothing and so tests a stale image.
Each test is a standalone BESM-6 program linking kernel objects, with a `.ini` that loads it,
runs it, and asserts on machine state; `b6sim` cannot substitute, and `mmutest` is the one to
copy.

- **Run every MMU test with `set mmu cache`** — the БРЗ hazards are invisible otherwise.
- **Three tests boot the kernel**, and only three: `boot`, a one-second smoke test that it
  still reaches a shell prompt; `multi`, which types `^D` at that prompt and goes on into
  multi-user mode — `/etc/rc` and the `/etc/update` daemon it leaves running, a getty per line
  of `/etc/ttys`, `crypt(3)`, and root on `/dev/console` with guest on `/dev/tty1` at the same
  instant, plus the `/etc/rc` `fsck` of the `/usr` pack and the `mount` that follows it, and `cc` compiling,
  linking and running `/home/guest/hello.p2c`; and
  `core`, which mounts the test pack and runs `/mnt/test/coret`. `multi` is also the worked example for typing at the
  guest and for driving the second Consul, which needs the host program
  `kernel/test/ttyhost.c`. The same three run again on a kernel built by `ccom` as
  `ccom_kernel_boot`, `_multi` and `_core` (`cmd/ccom/test/kerntest.sh`), after the fixture
  `ccom_kernel_build` makes `build/kernel-ccom/unix` from the native passes. When a README claims `fsck` repairing a pack, the swapper under
  pressure or the self-hosting `cc` run is covered, it describes one of the eighteen booting
  tests that no longer exist.
- The libc suite runs under `b6sim` only; adding a program = a `b6_libtest()` call +
  `lib/test/progs.cmake` + `scripts/test.manifest`. **A native test that is not a libc test wants the
  cheaper shape**: `b6_prog(... SOURCES ...)` + `b6_progtest()` staged into
  `build/rootfs/test/` (`cmd/novi/test/`, `cmd/libaout/rootfs/`); it can link sources
  `b6_libtest()` cannot, that one compiling exactly one `.c`.
- ctest labels: `kernel` (SIMH), `lib` (b6sim), `cmd` (`b6_progtest`, a staged program under
  b6sim), `rootfs` (size checks), `man` (page lint) and `sh`. Every `cmd/` tool has a
  GoogleTest suite under `cmd/<tool>/test/`; `cmd/cpp/test/` is a full C11 (N1570) conformance
  suite. The whole run is about 2,180 cases.
- **A lone unexpected failure is usually the harness, not the change.** The suite runs in
  parallel and both simulators are timing-sensitive, so a case that fails under `make run` and
  passes on its own was a flake. Re-run it alone, then move on.

## Architecture notes

**BESM-6 is word-addressed.** The addressable unit is one 48-bit word; no sub-word load/store.
`CHAR_BIT == 8` but six chars pack into a word, so **`sizeof(int) == 6`** and addresses are
word indices. Bits number right-to-left from 1. Numbers are octal. No IEEE 754.

**Kernel memory model** (`kernel/README.md` tells how it works, `doc/Besm6_Kernel_Reference.md`
the rules — read them before touching anything memory-related, and keep both current):

- The kernel **runs unmapped** (БлП = БлЗ = 1), so a kernel address *is* physical; kernel
  image, u-area and buffer cache must fit the low 32 pages, since supervisor instruction fetch
  is never mapped.
- Two fixed physical areas, absolute symbols rather than bss (devices transfer to *physical*
  addresses): the **u-area, two pages at `074000`**, and **`buffers[NBUF][BSIZE]` at
  `054000`–`074000`**. Hence `KEND == BUFBASE == UBASE - NBUF*BSIZEW`. `NBUF` (16) must stay
  above `NMOUNT` (8): every mount pins one buffer until it is unmounted.
- **РП always holds the current process's map**, so a trap switches nothing. The shadow map is
  `u.u_upt[8]`, the hardware registers not being readable; `sureg()` (`kernel/utab.c`) loads
  the space in twelve `рег`s.
- **Drain the БРЗ write cache before every РП write** — `drainbrz()` in `kernel/brz.s`, which
  **cannot be written in C** (the nine stores must be consecutive; `b6cc` spills the pointer
  through a frame slot). Verified by disassembly; don't re-litigate. A device reads memory
  rather than the write cache, so drivers must drain before a write exchange too.

**SIMH device model** (`doc/Besm6_Peripherals.md`, `doc/Memory_Mapping.md`): no I/O address
space and no channel programs — a device is reached by a supervisor instruction naming a
register through the effective address with data in the accumulator, `033 «увв»` (`ext`) for
peripherals and `002 «рег»` (`mod`) for CPU registers. Devices answer through ГРП and ПРП; some
ГРП bits clear only at the device. The MMU is eight write-only registers, 32 pages of 1 Kword.

**Object format**: BESM-6 `a.out` and archive headers in `cross/besm6/{b.out.h,ar.h}` (separate
const/text/data/bss sizes), serialized by `cmd/libaout` with a **6-byte word**. `b6as` uses
AT&T syntax with Madlen mnemonics, `b6disasm` the same (`-b` for Cyrillic BEMSH).

**`b6cc` is a driver**, not a compiler: `b6cpp` → `vparse` → `vlower -t besm6` → `vgenbesm6` →
`b6as` → `b6ld`, the middle three vcc's (overrides `VCC_PARSE`, `VCC_LOWER`, `VCC_GEN`);
`-O`/`-g` are no-ops. **`b6sim`** interprets one a.out and
traps `$77 N` to run v7 syscall `N` on the host (numbers from `kernel/sysent.c`; args below
`r15`, last in the accumulator, result in the accumulator, errno in `r14`), and **serves the
target's `etc/`, not the build machine's**, from `cmd/sim/etcfiles.cpp`.

**Two system calls are not v7's**, both taking the lowest free `sysent.c` row rather than
appending (`include/sys/syscall.h` carries a signature on every `SYS_*` line): **`kctl(2)`,
row 49** (`<sys/kctl.h>`, `kernel/kctl.c`), the kernel-variable interface, since **there is no
kernel image on this disk** for `nlist(3)` to read — `KCTL_GET` copies a value, `KCTL_STAT` an
address, `KCTL_PSINFO` walks the process table for `ps`, `KCTL_LIST` is the only view of the
table; and **`statfs(2)`, row 50** (`<sys/statfs.h>`), where `df(1)` gets its numbers.

**`include/`** is the v7 header tree, C11-ified. **Every header stands alone and includes what
it uses**, so include lists are sets, not sequences. Two traps: `<sys/param.h>` must stay
`#define`-only (`kernel/*.S` includes it, and there is no `__ASSEMBLER__`), and **`b6cpp`
rejects a macro redefinition whose replacement text is not character-identical**, alignment
included.

**Read `doc/` before touching codegen, the assembler, or anything ABI-related** — those files
are authoritative and kept current, notably `Besm6_Instruction_Set.md`,
`Besm6_Calling_Conventions.md` (args in direct order, last in the accumulator, r14 = negative
arg count, r13 = return address) and `Intrinsics.md` (the twelve `<besm6.h>` intrinsics that
let `kernel/dev/` be written in C — read before writing any driver).

## Conventions

- clang-format (`.clang-format` at repo root), but **not over `include/`** — re-spacing a
  `#define` changes what `b6cpp` compares on redefinition.
- Comments and identifiers are frequently in **Russian**; translate to English.
- Be concise in your comments in the code. Put the reasoning in the README.
- Build artifacts (`*.o`, `*.a`, `*.i`, `*.ast`, `*.yaml`) are git-ignored.
- `scripts/vscode-besm6/` transcribes the mnemonic tables of `cmd/as/tables.c` and
  `cmd/disasm/dis.c`; a new mnemonic goes into both places.
