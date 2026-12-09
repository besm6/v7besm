//
// The imitation kernel: what b6sim shows a guest that asks about kernel state.
//
// b6sim runs ONE process and has no operating system inside it, so there is nothing behind
// kctl(2) or /dev/kmem to read.  This class is the pretence: a block of memory laid out the
// way the kernel's low core is laid out, holding the thirty-three variables kernel/kctl.c
// exports and a `struct user' at UBASE, answered through the same three operations the real
// call offers and readable through the same two device nodes.
//
// WHY BOTHER, when the honest answer was ENOENT and used to be what this returned.  Because
// lib/test/kctlt was IMAGEONLY while it was, and an IMAGEONLY test runs only under libtest,
// which boots the kernel and is labelled `weekly' -- outside both daily gates.  With this
// here the same program runs in BOTH worlds against ONE .expected, which is the arrangement
// lib/test exists for and the only thing that can catch the two copies drifting apart.
//
// AND THAT IS ALSO THE GUARD ON THIS FILE.  The word offsets below are a second copy of
// layouts that live in <sys/proc.h> and <sys/user.h> -- headers a host C++ program cannot
// include, since they carry the kernel's dev_t and daddr_t.  Nothing here can check them.
// What checks them is kctlt, which computes the same numbers from the REAL headers and
// compares: `kc_size == NPROC * sizeof(struct proc)' and the u_procp arithmetic.  Get one of
// these wrong and that test fails under b6sim and passes on the image, which is exactly the
// signal the two-harness design is built to produce.  params.cpp covers the counts, which
// <sys/param.h> can be reached for.
//
// WHAT IS REAL AND WHAT IS NOT.  Every value b6sim genuinely knows is the real one -- the
// guest's own pid, uid and parent, the host clock, the bytes actually moved through the
// terminal, the instructions actually executed.  Everything b6sim has no counterpart for is
// LEFT ZERO rather than invented: there is no inode table here to describe, and a plausible
// fiction is worse than an empty one because a tool cannot tell it from a measurement.  The
// single exception is msgbuf, which carries a fixed banner so that a dmesg has one line to
// print; see BANNER below.
//
// THE STATIC /etc FILES ARE NOT A SECOND EXCEPTION, and etcfiles.cpp is the argument that
// they are not: etc/passwd and the five files beside it are checked into this tree and are
// written onto root.img, so serving them here is b6sim reporting a value it knows rather than
// one it invented -- the HOST's /etc/passwd, which a guest would otherwise read, is the
// invention.  They are served through the same node table as the memory devices below, and
// what b6sim has no counterpart for is left zero there too: a served file has a size, a mode
// and an owner, all of them root.manifest's, and no st_dev, no st_ino and no timestamps.
//
#ifndef DUBNA_KERNEL_H
#define DUBNA_KERNEL_H

#include <cstdint>
#include <map>
#include <string>
#include <vector>

#include "besm6_arch.h"
#include "etcfiles.h"

//
// Constants respelled from include/sys/param.h.  params.cpp static_asserts every one of
// them against the kernel's own header, which it reaches by relative path; see there.
//
namespace kparam {
constexpr int NBPW    = 6;       // bytes per word
constexpr int KREACH  = 0100000; // what an unmapped access can name: /dev/kmem's ceiling
constexpr int KEND    = 054000;  // the kernel image must end below this
constexpr int UBASE   = 074000;  // the u-area
constexpr int HZ      = 250;     // ticks per second
constexpr int NPROC   = 150;
constexpr int NTEXT   = 40;
constexpr int NINODE  = 24;
constexpr int NFILE   = 50;
constexpr int NMOUNT  = 8;
constexpr int NSC     = 2;
constexpr int MSGBUFS = 128;
constexpr int CMAPSIZ = 50;
constexpr int SMAPSIZ = 50;
constexpr int NDK     = 2;  // instrumented block devices: dk_numb[], dk_wds[]
constexpr int NDKTIME = 32; // dk_time[]: 4 CPU states x 8 I/O states
constexpr int SRUN    = 3;  // proc.h stat code
constexpr int SLOAD   = 01; // proc.h flag code
} // namespace kparam

//
// The kctl(2) interface, respelled from include/sys/kctl.h.  That header is #include-free
// and would compile here, but params.cpp checks these against it rather than syscall.cpp
// including it: one file in this library reaches into include/, and it is the one whose
// whole job is to prove the copies agree.
//
namespace kctlop {
constexpr int GET    = 0;
constexpr int SET    = 1; // reserved -- EINVAL, as in the kernel
constexpr int LIST   = 2;
constexpr int STAT   = 3;
constexpr int PSINFO = 4;

constexpr int KSYMLEN    = 12; // width of one KCTL_LIST record, in bytes
constexpr int FLAG_RD    = 01; // KCTLF_RD
constexpr int STAT_WORDS = 3;  // struct kctlstat: kc_addr, kc_size, kc_flags
// struct psinfo -- <sys/kctl.h>: ps_pid, ps_time, ps_ttyn, then char ps_comm[DIRSIZ],
// which is three words.  The offsets are here rather than in klayout because this struct is
// not a kernel object b6sim images; it is what the operation hands back.
constexpr int PS_PID    = 0;
constexpr int PS_TIME   = 1;
constexpr int PS_TTYN   = 2;
constexpr int PS_COMM   = 3; // char[DIRSIZ], three words
constexpr int PS_WORDS  = 6;
} // namespace kctlop

//
// Word offsets inside the guest structures this file fills in.  MEASURED, not derived --
// a guest program was compiled against the real headers and printed them, which is the
// habit doc/Besm6_Data_Representation.md asks for and the only way to be sure where a run
// of `char' members ends.  Named rather than counted, because these are the ABI between
// this file and lib/test/kctlt.
//
namespace klayout {
// struct proc -- <sys/proc.h>.  The six char members pack into word 0.
enum : int {
    P_CHARS  = 0, // p_stat p_flag p_pri p_time p_cpu p_nice, one byte each
    P_SIG    = 1,
    P_UID    = 2,
    P_PGRP   = 3,
    P_PID    = 4,
    P_PPID   = 5,
    P_ADDR   = 6,
    P_SIZE   = 7,
    P_WCHAN  = 8,
    P_TEXTP  = 9,
    P_LINK   = 10,
    P_CLKTIM = 11,
    P_WORDS  = 12,
};

// struct user -- <sys/user.h>.  Only the fields b6sim has an answer for are named; the
// rest of the 135 words stay zero.  params.cpp cannot check these (its header says why),
// so a member added to or removed from struct user has to be walked through by hand --
// everything at or past it moves, and cmd/pstat/test is where a missed one shows up.
enum : int {
    U_UID   = 12,
    U_GID   = 13,
    U_RUID  = 14,
    U_RGID  = 15,
    U_PROCP = 16,
    U_UTIME = 112,
    U_STIME = 113,
    U_TTYP  = 118,
    U_TTYD  = 119,
    U_COMM  = 128, // char[DIRSIZ]
    U_START = 131,
    U_WORDS = 135,
};

// The other exported aggregates, in words per element.
enum : int {
    TEXT_WORDS  = 5,
    INODE_WORDS = 17,
    FILE_WORDS  = 3,
    MOUNT_WORDS = 3,
    TTY_WORDS   = 29,
    MAP_WORDS   = 2,
};
} // namespace klayout

//
// The imitation kernel.  One per Machine.
//
class SimKernel {
public:
    // One row of the kctl(2) table, in the order kernel/kctl.c declares them.
    struct Entry {
        const char *name; // NUL-terminated; at most KSYMLEN-1 characters
        unsigned addr;    // word address inside the image
        unsigned size;    // bytes
    };

    SimKernel();

    // The table.  find() returns nullptr for a name that is not exported.
    const Entry *find(const std::string &name) const;
    int count() const { return (int)table.size(); }
    const Entry &entry(int i) const { return table[i]; }

    // Bring the live values up to date -- the clock, the tick counters and the terminal
    // counters.  Called before every answer, so a guest that reads twice sees time move.
    void refresh(uint64_t instructions);

    // Copy `n` bytes starting at word `addr` out of the image.  Words at or above KREACH
    // read as zero (the page pool, which b6sim does not model); the caller has already
    // clipped to the device's own ceiling.
    void read_bytes(unsigned addr, unsigned byte_off, char *dst, unsigned n) const;

    // The terminal counters, fed by SYS_read/SYS_write on descriptors 0, 1 and 2.  These
    // are real: they count the bytes b6sim actually moved.
    void count_tty_in(unsigned n) { tk_nin += n; }
    void count_tty_out(unsigned n) { tk_nout += n; }

    // The system-call count, fed by the $77 dispatch.  Real for the same reason: b6sim
    // dispatched every one of them itself.  It is the ONLY one of vmstat's four rate
    // counters that means anything here -- see refresh().
    void count_syscall() { nsyscall++; }

    // The guest's name, for u_comm.  Set once, when a program is loaded.
    void set_comm(const std::string &name);

    // One KCTL_PSINFO record for proc[] slot `i', packed big-endian into `dst'
    // (kctlop::PS_WORDS * 6 bytes).  Only slot 0 is a process here; the rest come back
    // empty, exactly as the kernel returns an unused slot.
    void psinfo_record(int i, char *dst) const;

    //
    // The synthetic nodes: what b6sim answers itself rather than passing to the host.  Two
    // kinds, and one table -- the two MEMORY DEVICES, served out of the image above, and the
    // six static /etc FILES, served out of etcfiles.cpp.  Guest descriptors are host
    // descriptors everywhere else in b6sim, so a synthetic node borrows a real number by
    // opening /dev/null: `dup', `close' and descriptor inheritance then keep working with no
    // table of their own, and only six calls have to know the difference -- read, write,
    // lseek, fstat, close and dup.
    //
    struct Node {
        int minor;                  // 0 = /dev/mem, 1 = /dev/kmem; -1 for a served file
        const EtcFiles::File *file; // nullptr for a memory device
        uint64_t offset;            // byte offset, as lseek left it
    };
    // Returns 0 for /dev/mem, 1 for /dev/kmem, -1 for anything else.  A served file is
    // EtcFiles::find()'s answer instead, and the two cannot both be set.
    static int dev_minor(const std::string &path);
    void node_add(int fd, int minor, const EtcFiles::File *file) { nodes[fd] = { minor, file, 0 }; }
    Node *node_find(int fd);
    void node_dup(int oldfd, int newfd);
    void node_close(int fd) { nodes.erase(fd); }

    // The ceiling of each node, in words: /dev/kmem stops where an unmapped access does,
    // /dev/mem covers all of core (kernel/dev/mem.c).
    static unsigned dev_limit(int minor);

    // Pids as the guest sees them: the host's, folded into v7's range, 1..29999, when they
    // are past it (kernel/slp.c wraps mpid at 30000), so that ps and pstat columns hold
    // them as on the machine.  host_pid() maps one back for kill(): this process, its
    // parent, its group and the children it forked; anything else passes unchanged.
    static int64_t guest_pid(int64_t host);
    static int64_t host_pid(int64_t guest);
    static void child_add(int64_t host) { children.push_back(host); }
    static void child_drop(int64_t host);
    static void children_clear() { children.clear(); }

private:
    static std::vector<int64_t> children; // host pids of the children forked and not reaped
    std::vector<Word> image; // KREACH words, the kernel's low core as b6sim pretends it
    std::vector<Entry> table;
    std::map<int, Node> nodes;

    unsigned proc_addr{};   // word address of proc[0], for u_procp
    unsigned msgbuf_addr{}; // ... and of msgbuf, for msgbufp
    unsigned tk_nin{};
    unsigned tk_nout{};
    unsigned nsyscall{};

    // Addresses of the live scalars, so refresh() need not search the table.
    unsigned a_time{}, a_lbolt{}, a_dktime{}, a_tknin{}, a_tknout{}, a_nsyscall{};

    unsigned place(const char *name, unsigned words, unsigned bytes, unsigned &next);
    void store(unsigned addr, Word w) { image[addr] = w; }
    void store_bytes(unsigned addr, const char *s, unsigned n);
};

#endif // DUBNA_KERNEL_H
