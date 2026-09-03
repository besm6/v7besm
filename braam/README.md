# BESM-6 Unix in a browser tab

This directory builds a **website**. Open it and you are at the console of a
Soviet mainframe from 1967, running Unix, with a second terminal beside it.
There is no server: the machine, its two disk packs and the Unix on them are all
inside the tab, and what you write to them stays there.

```sh
make web            # assemble it into build/web/
make serve          # ...and open a browser at http://localhost:4199/
```

## What you are looking at

Two panes. Both are terminals of the **same** BESM-6:

- the **upper** one is the operator's Consul-254 typewriter, `/dev/console`;
- the **lower** one is the machine's second Consul, `/dev/tty1`.

They are not two machines and not two windows on one program. They are two
serial lines on one computer, the way a mainframe with two terminals in the room
had two people at it.

## Four machines, stacked

Each layer runs the one below it. From the outside in:

```
  your browser tab
    └── Braam — a small operating system compiled to WebAssembly:
        │   its own kernel, shell, filesystem and terminals
        └── /bin/besm6 — a simulator of the BESM-6 hardware
            └── unix — the BESM-6 Unix v7 kernel, this repository
                └── /bin/sh, /etc/getty, login, ls, cc ...
```

Normally Braam starts its own shell and you type at *that*. Here it does not:
the boot archive carries a file called `/etc/init` holding one line,
`/bin/besm6`, and Braam runs that instead. So the first thing the tab does is
start the simulator, the simulator loads the BESM-6 Unix kernel, and the kernel
brings up a shell of its own. You never see a Braam prompt.

That file is also what buys the quiet start. A Braam that boots into its own
shell reports what it found — the browser, the machine, the store, the archive
it unpacked — and an archive naming a program of its own gets none of it: the
screen is that program's. What is left above the simulator is one line saying
braam booted at all, and `cat /proc/host` in a Braam shell still has the rest.

**A tab sitting at a prompt costs nothing.** The BESM-6 has no wait-for-interrupt,
so `idle()` in [kernel/intr.c](../kernel/intr.c) spins — and says it is spinning,
with an `увв` to a register the machine does nothing with. The simulator sleeps
that interval out instead of running it, so the page drops from a whole core to
about 2 % of one, while the machine's clock keeps telling the right time.
simbesm's README, "Idling", is the account.

## What to type

The machine comes up the way a real one did — in **single-user mode**, with one
shell on the console and nothing else running:

```
phys mem  = 3072 kbytes
swap size = 3072 kbytes
root size = 6000 kbytes

Single-user mode -- type ^D to run /etc/rc and go multi-user
# _
```

**Set the date first.** A BESM-6 has no battery clock a program can read, so the
time starts at whatever the disk pack was stamped with. The operator types it,
as `yymmddhhmm`:

```
# date 2609011200
```

**Then press `^D`.** That ends the single-user shell. Unix runs `/etc/rc`, which
checks and mounts the second disk pack on `/usr` — you will see `fsck` walk its
five phases — and then starts a `getty` on **each** of the two Consul lines. A
`login:` appears in *both* panes.

Log in. Two accounts:

| user | password |
|---|---|
| `root` | `root` |
| `guest` | *(none)* |

Log in as `root` above and `guest` below, at the same time, and you have two
people on one machine: `echo hello > /tmp/two` in the lower pane, `cat /tmp/two`
in the upper one, and it is there. `tty` in each will say `/dev/console` and
`/dev/tty1`.

There is a real Unix v7 underneath: `ls`, `ed`, `novi`, `mail`, `man`, `at`,
`bc`, `cc` (which preprocesses, assembles and links, but cannot yet compile C).
The line editing at the shell prompt is the *kernel's*, not the shell's: `^?`
erases a character and `^U` kills the line.

**Before you leave**, type `sync` — nothing does it for you, and the disk packs
are written for real. `^E` stops the simulator; there is no getty in Braam to
start another, so reload the page to boot again.

## Why the lower pane has no shell of its own

Braam gives every screen a shell by default. This page says `shell: false` for
the lower one, which leaves it as a bare terminal: a grid and a keyboard and
nothing running on them.

That is exactly what the simulator needs. A BESM-6 Consul line is a terminal
only while something holds **both** halves of a screen — what is printed on it
*and* what is typed at it. The simulator opens the second screen
(`Sys::TermOpen`) and claims its keys. If a Braam shell were sitting at a prompt
there it would hold those keys instead, and `/dev/tty1` would print into a
terminal nobody could type at. With no second canvas at all, the simulator turns
the line off and the machine runs with one console.

## Storage, and starting over

Everything lives in the browser's private **origin-private filesystem** (OPFS)
for this site, and survives a reload.

The first visit unpacks the boot archive — about 17 MB — and then the simulator
copies the two disk packs *again*, into `/home/.besm6`, because a pack is
written in place and the archive is read only. So the site costs roughly 33 MB
of browser storage, and the Unix you leave behind is the Unix you come back to.

**`?fresh`** in the URL throws that copy away before the machine starts, so the
packs are taken fresh from the archive. Nothing else is touched. You will want
it after a rebuild: a new archive does *not* replace disks that are already
staged.

**One tab at a time.** OPFS hands out an exclusive handle per file across the
whole origin, so a second tab of this page cannot open the packs — `besm6` there
would die on the first one, `permission denied`. The page takes a Web Lock
before it mounts and says so instead; the tab that has the lock is the machine.
A reload is not a second tab: the lock is waited for, since the page going away
still holds it.

## What is in `build/web/`

| file | from | what it is |
|---|---|---|
| `index.html` | `braam/index.html` | this page: two canvases, one kernel |
| `kernel.wasm` | braam-core | the Braam kernel |
| `braam.js`, `worker.js`, `render.js`, … | braam-core | the browser side: canvas, keyboard, OPFS, workers |
| `rootfs.zip` | assembled here | the boot archive, unpacked into OPFS on the first visit |

And inside `rootfs.zip`:

| entry | from | what it is |
|---|---|---|
| `bin/*` | braam-core | Braam's own programs — `sh`, `ls`, `edit`, … |
| `bin/besm6` | braam-apps `emulators/simbesm` | the BESM-6 simulator |
| `etc/init` | `braam/rootfs/etc/init` | one line: `/bin/besm6` |
| `etc/motd` | `braam/rootfs/etc/motd` | empty, so the tab prints no greeting |
| `pkg/share/besm6/unix` | `build/kernel/unix` | the BESM-6 Unix kernel |
| `pkg/share/besm6/root3072.disk` | `build/kernel/test/` | the root pack, mounted on `/` |
| `pkg/share/besm6/usr3100.disk` | `build/kernel/test/` | the `/usr` pack, mounted by `/etc/rc` |

`/pkg/share/besm6` is not arbitrary: it is the last place the simulator looks
for its data (`find_data()` in simbesm's `braam.cpp`), so serving the files from
there needs no environment variable, no symbolic link and no version number in
a path — nothing in the simulator changes to be run from this site.

## Building it

`make web` **assembles** the site; it does not build the two foreign trees, and
says so and produces nothing if they are not there. Build them first:

```sh
make -C ../../Braam/braam-core release            # kernel.wasm, the web modules, the SDK
make -C ../../Braam/braam-apps SDK=../braam-core/build/sdk   # bin/besm6
make web                                          # here
```

Where those trees are is a CMake variable, if they are not beside this one:

```sh
cmake -Bbuild -DBRAAM_CORE_DIR=… -DSIMBESM_WASM=…/besm6.wasm
```

The BESM-6 side is this repository's own: `make web` depends on the `kernel`,
`rootimg` and `usrimg` targets, so the `unix` and the two packs on the site are
the ones this tree just built. It is deliberately **not** part of `make all` —
an ordinary build of v7besm must not need a WebAssembly toolchain.

`braam/test/boot.mjs` boots the assembled site headlessly, on two screens, under
braam-core's own test harness, and asserts what the run meant: that `/etc/init`
started the simulator with no prompt in front of it, that the kernel sized
memory and mounted the root pack, that `/etc/rc` fscked and mounted `/usr`, and
that a `login:` reached **both** Consul lines. It runs as the ctest `web_boot`,
label `web`, and skips when the site has not been assembled:

```sh
ctest --test-dir build -L web
```

## The three trees

| | |
|---|---|
| this one | the BESM-6 Unix kernel and userland — `unix`, `root3072.disk`, `usr3100.disk` |
| [braam-core](https://github.com/braamix/core) | the operating system in the tab, and `/etc/init`, which is what lets a site boot into one program |
| braam-apps `emulators/simbesm` | Open SIMH's BESM-6, ported to Braam: no sockets, no `sim>` prompt, and a second screen where the telnet line used to be |
