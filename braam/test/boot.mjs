// The site, booted headless: build/web/'s own kernel.wasm and rootfs.zip, two
// screens, and nothing typed to start the machine.
//
// What is asserted is what the run *meant*, not a transcript byte for byte: the
// guest is a real Unix and what it prints depends on its own dates and free
// lists. So -- /etc/init started the simulator with no prompt in front of it,
// the kernel sized memory and mounted the root pack, /etc/rc fscked and mounted
// /usr through the drums, and a getty reached each of the two Consul lines.
//
//     boot.mjs --core <braam-core> --web <build/web>
//
// Exit 77 (ctest's SKIP_RETURN_CODE) when the site has not been assembled:
// `make run' does not build it, `make web' does.

import { existsSync } from "node:fs";
import { join, resolve } from "node:path";

const opt = { core: null, web: null };
for (let i = 2; i < process.argv.length; i++) {
    const m = /^--(core|web)(?:=(.*))?$/.exec(process.argv[i]);
    if (!m) {
        console.error("usage: boot.mjs --core <braam-core> --web <build/web>");
        process.exit(2);
    }
    opt[m[1]] = resolve(m[2] !== undefined ? m[2] : process.argv[++i]);
}
if (!opt.core || !opt.web) {
    console.error("usage: boot.mjs --core <braam-core> --web <build/web>");
    process.exit(2);
}

const kernel = join(opt.web, "kernel.wasm");
const rootfs = join(opt.web, "rootfs.zip");
for (const path of [kernel, rootfs])
    if (!existsSync(path)) {
        console.log(`besm6 web: no ${path} — run \`make web' first; skipping`);
        process.exit(77);
    }

const die = (msg) => {
    console.error(`besm6 web: ${msg}`);
    process.exit(1);
};

// After the paths are checked: the harness exits the process itself.
const H = await import(join(opt.core, "test/system/harness.mjs"));

// ---------------------------------------------------------------- the run

await H.init(kernel, rootfs);
if (!H.store.entries.some((e) => e.name === "etc/init"))
    die("the archive carries no /etc/init");

H.kernel().init(0);
H.regrid(80, 24, "resize returned no screen");
// The second Consul's screen: bare, as index.html's `shell: false' makes it.
// Without that the shell there would hold the keys and the line would print
// into a terminal nobody could type at.
H.regrid(80, 24, "resize returned no second screen", 1, H.TERM_NO_SHELL);

let now = 100;
const shown = (term) => H.rows(H.screen(term)).join("\n");

// The harness pumps until the kernel is idle, and the machine parks on its
// pacing timer once a burst -- so a step is a burst, not a wall-clock moment.
function want(text, why, { term = 0, steps = 800 } = {}) {
    for (let i = 0; i < steps; i++) {
        H.run((now += 20));
        if (shown(term).includes(text))
            return;
    }
    for (const t of [0, 1])
        console.error(`--- screen ${t} ---\n` +
                      H.rows(H.screen(t)).filter((l) => l.trim()).join("\n"));
    die(`timed out waiting for ${why}`);
}

const type = (text, term = 0) => {
    // The key ring holds 32 and the harness does not check.
    if (text.length > 30)
        die(`"${text}" is ${text.length} keys, and the ring holds 32`);
    H.type(text, term);
    H.press(H.KEY.ENTER, 0, term);
};

// NOTHING IS TYPED HERE, and that is the assertion: /etc/init named the
// simulator, so init ran it in place of /bin/sh.
want("BESM-6 Simulator", "/etc/init to start the simulator");
if (shown(0).includes("$ "))
    die("a Braam shell prompt came up in front of the simulator");

// And braam says only that it booted: naming a program in /etc/init withholds
// its report of the host, which /proc/host still answers.
for (const line of ["browser:", "store:   OPFS", "unpacked "])
    if (shown(0).includes(line))
        die(`braam printed "${line}" in front of the simulator`);

// main() sized memory and mounted the root, so the kernel loaded off the
// archive and md00 is attached -- without it the boot panics in iinit().
want("phys mem  = 3072 kbytes", "startup()");
want("swap size = 3072 kbytes", "startup()");
want("root size = 6000 kbytes", "iinit() -- is md00 attached?");
want("Single-user mode", "the single-user banner");

// A command read off the root pack and typed through tty25 in raw8.
type("ls /bin");
want("sync", "ls /bin");

// The machine has no clock-calendar; the operator types the date.
type("date 2608301200");
want("Aug 30 12:00:00", "date");

// ^D ends the shell: init reaps it, runs /etc/rc through a second shell, which
// fscks and mounts /dev/rmd1 on /usr. That exercises md01 and the drums --
// exece() stages its argument list in swap, so with no drum every exec is EIO.
H.press("d".codePointAt(0), H.CTRL);
want("Going multi-user", "init to run /etc/rc");
want("/dev/rmd1", "fsck of the /usr pack -- is md01 attached?");
want("Phase 5 - Check Free List", "fsck to finish", { steps: 3000 });

// /etc/ttys names console and tty1, so multi-user is a getty on each.
want("login:", "a getty on the console");
want("login:", "a getty on the second Consul line", { term: 1, steps: 3000 });

// Keys follow the screen, not the process.
for (const ch of "guest")
    H.press(ch.codePointAt(0), 0, 1);
want("guest", "what was typed on the second screen", { term: 1 });
if (shown(0).includes("guest"))
    die("what was typed on the second screen reached the first as well");

// No shell runs on either line, so the cursor is the simulator's to turn on.
for (const t of [0, 1])
    if (!H.screen(t).cursor_on)
        die(`screen ${t} has no cursor`);

// The packs are written in place, so the simulator copies them out of the
// archive on its first run and creates the drums beside them.
for (const [f, size] of [["root3072.disk", 8256000], ["usr3100.disk", 8256000]]) {
    const got = H.store.files.get("/home/.besm6/" + f);
    if (!got)
        die(`/home/.besm6/${f} was not staged`);
    if (got.length !== size)
        die(`/home/.besm6/${f} is ${got.length} bytes, expected ${size}`);
}

console.log("besm6 web: BESM-6 Unix booted multi-user on two screens, with no command typed");
