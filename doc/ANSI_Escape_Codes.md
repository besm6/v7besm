# ANSI escape codes on this machine

This is the **terminal emulator's** view of the Unix in this repository: exactly which escape
sequences our programs write to the screen, and exactly which ones they expect to arrive from
the keyboard. It is written to be implementable — an emulator that handles everything listed
here, and nothing else, runs this system correctly.

Its companions: [Besm6_Peripherals.md](Besm6_Peripherals.md) describes the Consul-254
typewriter as *hardware*, and [Simh_Simulator.md](Simh_Simulator.md) how a line is configured;
this document starts where those stop, at the byte that has already reached the wire. For the
programs themselves see [cmd/README.md](../cmd/README.md) and the per-program `README.md`
files.

**The scope is what this tree uses today, and nothing else.** Every sequence below is traced
to the line that emits or decodes it. Where `/etc/termcap` describes a capability that no
program on the image ever asks for, that is said outright (§4.5) rather than listed as a
requirement — the database is stock BSD `termcap.small` and describes terminals we do not have.

> **A note on notation.** ESC is octal `033`, decimal 27, hex `0x1B`. Numbers in this
> repository are octal by default, and a leading `0` means octal here too. **CSI** is the two
> bytes `ESC [`; **SS3** is `ESC O`. In sequence tables a space between bytes is for the
> reader and is never transmitted: `ESC [ 5 ~` is four bytes. `<r>` and `<c>` are decimal
> numbers in ASCII.
>
> **A note on the line.** The console is eight bits wide and carries **UTF-8** above `0177`
> (§2). Escape sequences are therefore pure ASCII in a stream that is not, and the two must
> not be confused — see the `0233` prohibition in §6.1, which is not a stylistic preference
> but a bug this project has already had.

## Table of contents

1. [What talks to the terminal](#1-what-talks-to-the-terminal)
2. [The transport](#2-the-transport)
3. [The grammar](#3-the-grammar)
4. [Output: what we send](#4-output-what-we-send)
5. [Input: what we expect](#5-input-what-we-expect)
6. [Four traps](#6-four-traps)
7. [The implementation checklist](#7-the-implementation-checklist)
8. [See also](#8-see-also)

---

## 1. What talks to the terminal

Three programs write escape sequences and two read them. That is the whole population, and a
tree-wide search for `\033[` confirms it.

| Program | Output | Input | How |
|---|---|---|---|
| [`novi`](../cmd/novi/) | yes | yes | **hard-coded**; no termcap at all |
| [`manview`](../cmd/manview/) | yes | no | **hard-coded** SGR; forks a pager for the keys |
| [`more`](../cmd/more/) | yes | yes | **termcap**, plus built-in key patterns |
| [`col`](../cmd/col/) | `ESC 9` only | — | nroff half-line motions, not ANSI (§6.4) |

Three things are *not* on the list, and each surprises someone:

- **`sh` has no line editor.** v7's shell has none, and this one has acquired none; its
  `<sgtty.h>` include only decides whether the session is interactive
  ([cmd/sh/main.c:176](../cmd/sh/main.c#L176)). Arrow keys at a shell prompt are read by the
  kernel's line discipline as the bytes they are — there is nothing to interpret them, and an
  emulator owes the shell prompt no escape support whatever.
- **`manview` never reads the terminal.** It pipes itself through `$PAGER`, defaulting to
  `/bin/more` ([manview.c:60-88](../cmd/manview/manview.c#L60-L88)), so every keystroke in
  `man` is `more`'s. Its own output is SGR and nothing else.
- **`libcurses` is built but nothing on the image links it.** Only the programs under
  `lib/test/` do. It would emit a much larger capability set, but two facts keep it out of
  scope: no shipped program calls it, and its `Def_term` is `"unknown"`
  ([lib/libcurses/curses.c:28](../lib/libcurses/curses.c#L28)), which matches no entry in the
  database — so with `TERM` unset it would emit almost nothing even if something did. Its
  `wgetch()` returns one raw byte with no keypad decoding
  ([lib/libcurses/getch.c:19](../lib/libcurses/getch.c#L19)), so it contributes nothing to the
  input half either.

---

## 2. The transport

The console is a Consul-254 parallel typewriter, one character per exchange, driven by
[`kernel/dev/sc.c`](../kernel/dev/sc.c). `/dev/console` is `/dev/tty0` is Consul 1;
`/dev/tty1` is Consul 2. Both lines are configured **`raw8`** on the simulator side, and that
one decision is what makes this document possible:

- **Eight bits, no parity, no translation.** The authentic device puts odd parity in bit 8;
  a `raw8` line computes none and delivers the byte whole
  ([sc.c:28-37](../kernel/dev/sc.c#L28-L37)). The guest owns the character set.
- **ASCII below `0200`, UTF-8 above it.** The kernel puts UTF-8 on the wire directly, and the
  line discipline knows it: erase backs over a whole multi-byte sequence
  ([tty.c:325](../kernel/dev/tty.c#L325)) and a continuation byte counts zero columns
  ([tty.c:582-588](../kernel/dev/tty.c#L582-L588)).
- **ESC is data.** Nothing in the kernel inspects it. v7's convention of marking a queued
  delay byte by setting bit 8 was removed, precisely because on an eight-bit line every
  queued byte is data ([tty.c:576-580](../kernel/dev/tty.c#L576-L580)). Escape sequences are
  wholly the application's business, end to end.

**There is no window-size ioctl.** No `TIOCGWINSZ`, no `SIGWINCH`. A program learns its size
from `$LINES`/`$COLUMNS`, or from termcap's `li#`/`co#`, or it assumes **24×80**
([novi/terminal.c:15-19](../cmd/novi/terminal.c#L15-L19),
[more.c:1526-1531](../cmd/more/more.c#L1526-L1531)). An emulator that is not 80 columns wide
should set `COLUMNS`; it has no other way to say so.

### 2.1 `TERM` is unset, and the answer is `xterm`

Nothing on the image sets `TERM`. [`/etc/ttys`](../etc/ttys) is two lines carrying only an
enable flag and a device name; `init` and `getty` add nothing to the environment; `login`
installs exactly `HOME=` and `PATH=:/bin:/usr/bin`
([cmd/login/login.c:86-87](../cmd/login/login.c#L86-L87)); and there is no `/etc/profile`.

So `more` falls back to **`xterm`**, and so does an unrecognised `$TERM`
([more.c:1540-1542](../cmd/more/more.c#L1540-L1542)):

```c
if ((term = getenv("TERM")) == NULL)
    term = "xterm";
if (tgetent(termbuf, term) != 1 && tgetent(termbuf, "xterm") != 1) {
```

**The `xterm` entry is therefore the contract.** The other entries in
[`etc/termcap`](../etc/termcap) — `cons25|ansi`, `vt100`, `xterm-color` — are reachable only
by setting `TERM` by hand, which is what the test suites do. (`xterm-color` is in any case
broken: it ends `tc=xterm-r6`, and no `xterm-r6` entry exists in the file. An unknown or
unusable name is the ordinary case here, not the exceptional one, which is why `more` retries
as `xterm` rather than falling to `dumb`.)

A second, byte-identical copy of the database is compiled into the user-level simulator at
[cmd/sim/etcfiles.cpp:95-150](../cmd/sim/etcfiles.cpp#L95-L150), so that `b6sim` serves the
target's `/etc/termcap` and not the build machine's. `etc_test.cpp` fails if the two drift.

---

## 3. The grammar

The tree already contains a parser for its own output — `more` must count the display width of
a line it is about to page, and an escape sequence occupies **zero columns**
([more.c:687-740](../cmd/more/more.c#L687-L740)). Its state machine is the grammar this
document means:

- **CSI run** — `ESC`, then `[`, then any number of parameter and intermediate bytes, then one
  **final byte in the range `@` (`0100`) through `~` (`0176`)**, which ends it.
- **Two-character sequence** — `ESC` followed by anything that is not `[`; the second
  character ends it.

Two consequences worth stating, because both have already been the subject of a fix here:

- **Column counting is by character, not byte**, and an escape run counts nothing. A
  coloured line otherwise folds early — by the seven characters of `[1;33m`, in the case that
  prompted the code above.
- **Padding never reaches the wire.** The `vt100` entry carries delay counts in its
  capabilities (`cl=50\E[H\E[J`, `so=2\E[7m`, `sf=2*\ED`), but this `tputs()` parses the count
  and **discards** it ([lib/libtermcap/tputs.c:31-53](../lib/libtermcap/tputs.c#L31-L53)). An
  emulator will never see a leading digit run and must not try to interpret one.

---

## 4. Output: what we send

Grouped by function. The **Source** column is what actually emits the bytes; a capability name
in parentheses is where they came from when the program went through termcap.

### 4.1 Cursor movement

| Sequence | Name | Meaning | Source |
|---|---|---|---|
| `ESC [ <r> ; <c> H` | CUP | move to row `<r>`, column `<c>`, **1-origin** | novi [terminal.c:133-157](../cmd/novi/terminal.c#L133-L157) |
| `ESC [ H` | CUP | move to row 1, column 1 | novi [terminal.c:161](../cmd/novi/terminal.c#L161); `more` (`ho`) [more.c:891](../cmd/more/more.c#L891) |
| `^H` (`010`) | BS | one column left | `more` (`bc`, absent from the entry, so the literal `"\b"`) [more.c:1596](../cmd/more/more.c#L1596) |

`novi` builds CUP a byte at a time rather than through stdio, because it runs once per drawn
row; the field is up to three digits and both fields are 1-origin, converted from its own
0-origin coordinates on the spot. **`more` never sends CUP** — it does not fetch `cm`, and its
one use for it, a fallback for a terminal with no `ho`, was deleted because every entry in this
database has one ([more.c:1590-1594](../cmd/more/more.c#L1590-L1594)). So absolute addressing
comes from `novi` alone.

### 4.2 Erasing

| Sequence | Name | Meaning | Source |
|---|---|---|---|
| `ESC [ J` | ED 0 | erase from the cursor to the end of the screen | novi [terminal.c:161](../cmd/novi/terminal.c#L161); `more` (`cd`) [more.c:823](../cmd/more/more.c#L823) |
| `ESC [ 2 J` | ED 2 | erase the whole screen | `more` (`cl`, the `xterm` spelling `\E[H\E[2J`) [more.c:878](../cmd/more/more.c#L878) |
| `ESC [ K` | EL 0 | erase from the cursor to the end of the line | `more` (`ce`) [more.c:745, 799, 818](../cmd/more/more.c#L745) |

Note that `novi`'s clear is `ESC [ H` `ESC [ J` — home, then erase forward — and `more`'s under
`xterm` is `ESC [ H` `ESC [ 2 J`. Both must work. Under `cons25` or `vt100`, `cl` is the former
spelling.

### 4.3 SGR — character attributes

| Parameter | Meaning | Source |
|---|---|---|
| `0` | reset every attribute | novi [novi.c:203](../cmd/novi/novi.c#L203), [terminal.c:121](../cmd/novi/terminal.c#L121); manview [render.c:119](../cmd/manview/render.c#L119) |
| `1` | bold | manview [render.c:69, 73, 74, 83](../cmd/manview/render.c#L69) |
| `3` | **italic** | manview [render.c:70, 72, 83](../cmd/manview/render.c#L70) |
| `4` | underline | manview [render.c:71, 83](../cmd/manview/render.c#L71); `more` (`us`) [more.c:863](../cmd/more/more.c#L863) |
| `7` | reverse video | novi [novi.c:200](../cmd/novi/novi.c#L200); `more` (`so`) [more.c:644, 1163](../cmd/more/more.c#L644) |
| `24` | underline off | `more` (`ue`, the `xterm` spelling) [more.c:863](../cmd/more/more.c#L863) |
| `27` | reverse off | `more` (`se`, the `xterm` spelling) [more.c:659, 1165](../cmd/more/more.c#L659) |
| `32 33 35 36` | green, yellow, magenta, cyan foreground | manview [render.c:69-74](../cmd/manview/render.c#L69-L74) |

**An omitted parameter is `0`.** `ESC [ m` is a full reset, and it is what `se` and `ue`
expand to under `TERM=vt100`, and what `me` is in every entry. A parser that requires a digit
will mishandle it.

Two further demands go beyond a minimal ANSI implementation and are easy to miss:

- **Italic (SGR 3) is required.** `manview` uses it for what the user replaces in a synopsis,
  and for a cross-reference name — two of the seven fonts a manual page can call for. A
  terminal without italic should render it distinguishably (a colour shift will do), not drop
  it.
- **`24` and `27` are the `xterm` spellings, not `0`.** They turn off *one* attribute. The
  `vt100` entry says `se=2\E[m` and `ue=2\E[m` instead — a blanket reset — so both forms
  reach the screen depending on `TERM`, and an emulator that treats `27` as unknown will
  leave `more`'s `--More--` prompt in reverse video for the rest of the session.

`manview` emits the six-entry colour table above by default, the bold/italic/underline-only
table under `-m`, and nothing at all under `-p`
([render.c:67-84, 108-120](../cmd/manview/render.c#L67-L84)).

### 4.4 DEC private modes

| Sequence | Meaning | Source |
|---|---|---|
| `ESC [ ? 25 l` | hide the cursor (DECTCEM off) | novi [terminal.c:112](../cmd/novi/terminal.c#L112), [novi.c:332](../cmd/novi/novi.c#L332) |
| `ESC [ ? 25 h` | show the cursor | novi [terminal.c:121](../cmd/novi/terminal.c#L121), [novi.c:374](../cmd/novi/novi.c#L374) |
| `ESC [ ? 1049 h` | switch to the alternate screen buffer | novi [terminal.c:112](../cmd/novi/terminal.c#L112) |
| `ESC [ ? 1049 l` | return to the normal buffer | novi [terminal.c:121](../cmd/novi/terminal.c#L121) |

These arrive only as the two composite strings `novi` writes at its edges:

```
term_open():   ESC [ ? 1049 h   ESC [ ? 25 l
term_close():  ESC [ ? 25 h   ESC [ 0 m   ESC [ H   ESC [ J   ESC [ ? 1049 l
```

`novi` also brackets every `refresh()` with hide/show, so `ESC [ ? 25 l` and `ESC [ ? 25 h`
arrive once per keystroke — an emulator should make them cheap, and must not repaint between
them if it can avoid it.

**1049 may be implemented as a no-op** if saving and restoring a screen is out of reach: the
cost is that `novi`'s editing session overwrites the scrollback instead of being lifted off it
afterwards. Nothing depends on it for correctness. `ESC [ ? 25 h`/`l`, by contrast, must at
least not print garbage.

### 4.5 In the database, but never sent

These appear in [`etc/termcap`](../etc/termcap) and are **not required**. No program on the
image fetches them, so no program can emit them.

| Capabilities | What they would do |
|---|---|
| `al dl AL DL ic dc IC DC ec` | insert/delete line and character, erase N characters |
| `cs sr sf SF SR` | scroll region, scroll forward and reverse |
| `im ei` | insert mode on and off |
| `sc rc` | save and restore cursor (`ESC 7` / `ESC 8` — but see §6.4) |
| `ct st` | clear and set a tab stop |
| `is rs` | initialisation and reset strings |
| `ks ke` | keypad application/normal mode — **see §5.3, this absence is load-bearing** |
| `ti te vs ve vi` | cursor-addressing mode, cursor visibility (libcurses' spelling) |
| `as ae ac` | alternate (line-drawing) character set |
| `AF AB op` | parameterised colour — manview writes its colours literally instead |
| `mb` | blink |

`libcurses` *does* fetch and emit most of this list
([lib/libcurses/cr_tty.c:94-100](../lib/libcurses/cr_tty.c#L94-L100), and the emission sites in
`cr_put.c`, `refresh.c`, `initscr.c`, `endwin.c`). It is recorded here so that a later reader
does not have to re-derive why it is nevertheless out of scope: **nothing on the image links
it** (§1).

---

## 5. Input: what we expect

### 5.1 What each decoder accepts

`novi` decodes by hand ([terminal.c:182-253](../cmd/novi/terminal.c#L182-L253)). It accepts
**either** introducer, `ESC [` or `ESC O`, and then:

| Sequence | Key |
|---|---|
| `ESC [ A` / `ESC O A` | Up |
| `ESC [ B` / `ESC O B` | Down |
| `ESC [ C` / `ESC O C` | Right |
| `ESC [ D` / `ESC O D` | Left |
| `ESC [ H` / `ESC O H` | Home |
| `ESC [ F` / `ESC O F` | End |
| `ESC [ I` | Page Up (the `cons25` spelling) |
| `ESC [ G` | Page Down (the `cons25` spelling) |
| `ESC [ 1 ~`, `ESC [ 7 ~` | Home |
| `ESC [ 2 ~` | Insert |
| `ESC [ 3 ~` | Delete |
| `ESC [ 4 ~`, `ESC [ 8 ~` | End |
| `ESC [ 5 ~` | Page Up |
| `ESC [ 6 ~` | Page Down |
| `ESC [ <n> ; <m> A`…`F` | as the unparameterised form — a modifier is accepted and ignored |

The final byte of the numeric form may also be `^`, `$` or `@` (rxvt's modifier spellings) as
well as `~`. Sub-parameters are skipped by a **bounded** loop — at most eight bytes — so a
truncated sequence on a line that delivers nothing further cannot spin
([terminal.c:221-225](../cmd/novi/terminal.c#L221-L225)). Anything else after ESC yields a
bare `27`. **No function keys are decoded.**
[cmd/novi/test/test_terminal.c:44-72](../cmd/novi/test/test_terminal.c#L44-L72) is the
decoder's own 26-row expectation table.

`more` matches against a table built from termcap plus built-in forms
([more.c:1599-1619](../cmd/more/more.c#L1599-L1619), matcher at
[more.c:1689](../cmd/more/more.c#L1689)). It takes `ku kd kP kN kh @7` from the entry — under
`xterm` those are `ESC O A`, `ESC O B`, `ESC [ 5 ~`, `ESC [ 6 ~`, `ESC O H`, `ESC O F` — and
adds `ESC [ A`, `ESC [ B`, `ESC [ 5 ~`, `ESC [ I`, `ESC [ 6 ~`, `ESC [ G`, `ESC [ 1 ~`,
`ESC [ H`, `ESC O H`, `ESC [ 4 ~`, `ESC [ F`, `ESC O F`. Six keys only: **Up, Down, PageUp,
PageDown, Home, End** — no left/right, no Insert or Delete, no function keys.

### 5.2 Keys that are not sequences

| Key | Byte | Why |
|---|---|---|
| Backspace | `0177` (DEL) | `login` sets the erase character to `0177` ([login.c:115-118](../cmd/login/login.c#L115-L118)) |
| Enter | `\r` (`015`) | the line discipline maps CR to NL under `CRMOD`, which `novi` clears — so it accepts either byte ([novi.c:391, 738](../cmd/novi/novi.c#L391)) |
| Tab | `\t` (`011`) | |
| Escape | `033` | but see §6.3 |
| Ctrl+*letter* | `1`…`32` | `novi` binds a control twin to every one of its keys ([novi.c:709-733](../cmd/novi/novi.c#L709-L733)) |

### 5.3 What an emulator should send: the CSI forms

The `xterm` entry spells the arrows `ku=\EOA`, `kh=\EOH`, `@7=\EOF` — the **application**
cursor-key forms, which a real xterm sends only after being switched into that mode by `ks`
(`ESC [ ? 1 h` `ESC =`).

**No program on this image ever emits `ks`.** `more` does not fetch it, and sending it was
considered and rejected — there is no way to guarantee the matching `ke` when a signal the
program does not catch can end the session, leaving the keypad switched
([more.c:216-223](../cmd/more/more.c#L216-L223), and `cmd/more/README.md` §"Six keys"). The
only other candidate emitter is `libcurses`, which nothing links.

So the terminal stays in **normal** cursor mode throughout, and the right thing to send is what
a real xterm sends in that mode — the CSI forms. That is exactly why `more` carries built-in
patterns beside the capability ones, and both decoders accept both spellings:

| Key | Send | Decoded by |
|---|---|---|
| Up, Down | `ESC [ A`, `ESC [ B` | novi, more |
| Left, Right | `ESC [ D`, `ESC [ C` | novi |
| Home | `ESC [ H` | novi, more |
| End | `ESC [ F` | novi, more |
| Page Up | `ESC [ 5 ~` | novi, more |
| Page Down | `ESC [ 6 ~` | novi, more |
| Insert | `ESC [ 2 ~` | novi |
| Delete | `ESC [ 3 ~` | novi |
| Backspace | `0177`, one byte | the line discipline |

Sending the SS3 forms instead would also work today, since both decoders take them — but it
would be sending application-mode keys to a terminal nothing switched into application mode,
and the CSI forms are what the built-in tables were written for. Function keys need not be
sent at all; nothing decodes them.

---

## 6. Four traps

### 6.1 Never send an eight-bit CSI

`0233` is the single-byte CSI of the eight-bit control set, and it is **forbidden here**.
`0x9B` is the second byte of Cyrillic Л (U+041B, `D0 9B`) — and of Ы, Ю, and much of lower
case. `novi` accepted it once; with that arm in place, typing Л ate the following keystroke as
a CSI parameter. The arm was removed, and the reasoning is recorded at
[terminal.c:175-181](../cmd/novi/terminal.c#L175-L181):

> Nothing on this machine emits an eight-bit CSI: the Consul line is raw8 and a host terminal
> sends 7-bit `ESC [`.

This is the input-side face of a general rule in [cmd/README.md](../cmd/README.md) §11 — a
program must not give a meaning of its own to a byte above `0177`, because on this system those
bytes are UTF-8. **Send `ESC [`, two bytes, always.**

### 6.2 A key is a burst of bytes, and the path has lost one before

An arrow key is three bytes arriving in one instant, and the guest-side input path is one
character deep by design: `consul_receive()` holds a single character, and its comment records
an arrow key losing its middle byte. Whatever feeds the line must respect the device handshake
per byte rather than pushing a whole sequence at once.

### 6.3 A bare Escape blocks

`more` cannot distinguish the Escape *key* from the start of a sequence: that needs a timeout,
and there is neither `select(2)` nor `VMIN`/`VTIME` under `sgtty`. So pressing Escape blocks
until the *next* key is typed ([more.c:1684-1688](../cmd/more/more.c#L1684-L1688)). `more` has
no Escape command, so the cost is one wasted keystroke, and its manual page says so. This is
expected behaviour, not a bug to be fixed in the emulator — and in particular an emulator must
not try to help by inventing a timeout of its own.

### 6.4 `ESC 7` and `ESC 8` are claimed twice

The termcap entries spell save-cursor and restore-cursor as `sc=\E7` and `rc=\E8` (DECSC and
DECRC). Meanwhile [`col`](../cmd/col/) reads `ESC 7`, `ESC 8` and `ESC 9` as nroff's reverse
full-line, reverse half-line and forward half-line motions, and **emits `ESC 9`** when it must
advance a half line ([col.c:152, 324](../cmd/col/col.c#L152)).

In practice nothing collides: no program fetches `sc` or `rc`, so DECSC/DECRC are never sent,
and `ESC 9` is not an ANSI sequence. But an emulator author implementing `ESC 7`/`ESC 8` from
the termcap file should know that `col`'s output is in the same two-character space, and that
`col` exists to *undo* overstruck nroff output rather than to drive a screen.

---

## 7. The implementation checklist

**Output — the minimum that runs `novi`, `man` and `more`:**

- [ ] CSI parser per §3, with state that **survives across writes** — a sequence can be split
      by any buffer boundary.
- [ ] `ESC [ <r> ; <c> H` and `ESC [ H` — cursor addressing, 1-origin.
- [ ] `ESC [ J`, `ESC [ 2 J`, `ESC [ K` — erase to end of screen, whole screen, end of line.
- [ ] SGR `0 1 3 4 7 24 27` and foreground `32 33 35 36`. Italic is not optional (§4.3).
- [ ] `ESC [ ? 25 h` / `l` — cursor visibility, arriving once per keystroke.
- [ ] `ESC [ ? 1049 h` / `l` — may be a no-op, but must not print.
- [ ] An unrecognised sequence is **swallowed, not printed**. The database describes terminals
      we do not have (§4.5), and a stray `ESC [ ? 12 l` should vanish rather than appear.

**Input:**

- [ ] The nine rows of §5.3, in their CSI spellings.
- [ ] Backspace as `0177`; Ctrl+*letter* as `1`…`32`.
- [ ] Bytes delivered one at a time (§6.2), never `0233` (§6.1).

**Where this lands.** For the browser page, Braam's terminal is a cell grid and
`screen_write()` currently handles only `\n`, `\r` and `\b`, drawing ESC as a glyph; the key
path (`key_byte()`) drops every named key, arrows included. The simulator itself needs no
output work: both Consul lines are `raw8`, so its own Videoton-340 → ANSI translation is
bypassed and the guest's bytes pass through unchanged.

> **Note.** Teaching Braam's own screen to parse escapes would contradict a stated non-goal in
> its `doc/Concept.md` — "no ANSI escapes, no `xterm.js`" — so the parser may instead belong
> in the simulator, translating the guest's escapes into Braam's existing cursor and style
> calls, which is how its Videoton translation already works. That is a design decision for
> whoever implements this; this document specifies the sequences, not where they are handled.

---

## 8. See also

- [Besm6_Peripherals.md](Besm6_Peripherals.md) — the Consul-254 as hardware, and the `ext`
  instruction that drives it.
- [Simh_Simulator.md](Simh_Simulator.md) — configuring a line, and what `raw8` means.
- [`etc/termcap`](../etc/termcap) — the database itself, and
  [cmd/sim/etcfiles.cpp](../cmd/sim/etcfiles.cpp), the copy `b6sim` serves.
- [cmd/more/README.md](../cmd/more/README.md) — the six keys, and why `ks` is not emitted.
- [cmd/novi/README.md](../cmd/novi/README.md) — the decoder, and the `0233` removal.
- [cmd/manview/README.md](../cmd/manview/README.md) — the seven fonts and the ANSI back end.
- [kernel/dev/sc.c](../kernel/dev/sc.c) — the byte pipe, and why the kernel owns the character
  set.
