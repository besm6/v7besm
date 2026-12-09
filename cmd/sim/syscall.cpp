//
// Unix v7 system calls for the user-level BESM-6 simulator.
//
// Each guest syscall (issued as `$77 N`, see extracode.cpp) is mapped onto the
// host operating system, in the spirit of Warren Toomey's `apout` for the
// PDP-11 (reference: cmd/sim/tmp/apout/v7trap.c).  The syscall numbers come from
// kernel/sysent.c.
//
// BESM-6 calling convention (doc/Besm6_Calling_Conventions.md): for a call of N
// arguments the last one is in the accumulator and arguments 1..N-1 sit just
// below the stack pointer M[017].  The result is returned in the accumulator and
// errno (0 on success) in register M[14].  The five calls v7 gives a SECOND
// result -- pipe, wait, getpid, getuid, getgid -- return it in r12 (sys_ok2),
// which is what the kernel does too (R_VAL2 in include/sys/reg.h), so one binary
// runs on both.  r13 is left alone: it is the caller's return address.
//
// BESM-6 makes this much simpler than apout: every C scalar is one 48-bit word,
// so time_t/off_t and every struct stat field are a single word — none of the
// PDP-11 high/low splitting or middle-endian copylong juggling is needed.
//
#include <fcntl.h>
#include <sys/stat.h>
#include <sys/times.h>
#include <sys/wait.h>
#include <unistd.h>
#include <utime.h>

#include <cerrno>
#include <csignal>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <string>
#include <vector>

#include "machine.h"
#include "memory.h"
#include "tty.h"

//
// Unix v7 system call numbers (kernel/sysent.c).
//
// The guest has the same list, by the same names, in include/sys/syscall.h, which is
// what lib/libc/sys/ issues its extracodes through; keep the two in step by hand.  It
// cannot simply be #included here: b6sim is a HOST tool, and putting include/ on its
// -I path would shadow the <stdio.h>, <errno.h>, <sys/stat.h> and <sys/times.h> it
// includes for real.
//
enum {
    SYS_exit   = 1,
    SYS_fork   = 2,
    SYS_read   = 3,
    SYS_write  = 4,
    SYS_open   = 5,
    SYS_close  = 6,
    SYS_wait   = 7,
    SYS_creat  = 8,
    SYS_link   = 9,
    SYS_unlink = 10,
    SYS_exec   = 11,
    SYS_chdir  = 12,
    SYS_time   = 13,
    SYS_mknod  = 14,
    SYS_chmod  = 15,
    SYS_chown  = 16,
    SYS_break  = 17,
    SYS_stat   = 18,
    SYS_seek   = 19,
    SYS_getpid = 20,
    SYS_mount  = 21,
    SYS_umount = 22,
    SYS_setuid = 23,
    SYS_getuid = 24,
    SYS_stime  = 25,
    SYS_ptrace = 26,
    SYS_alarm  = 27,
    SYS_fstat  = 28,
    SYS_pause  = 29,
    SYS_utime  = 30,
    SYS_stty   = 31,
    SYS_gtty   = 32,
    SYS_access = 33,
    SYS_nice   = 34,
    SYS_ftime  = 35,
    SYS_sync   = 36,
    SYS_kill   = 37,
    SYS_dup    = 41,
    SYS_pipe   = 42,
    SYS_times  = 43,
    SYS_profil = 44,
    SYS_sigret = 45,
    SYS_setgid = 46,
    SYS_getgid = 47,
    SYS_signal = 48,
    SYS_kctl   = 49,
    SYS_statfs = 50,
    SYS_acct   = 51,
    SYS_phys   = 52,
    SYS_lock   = 53,
    SYS_ioctl  = 54,
    SYS_exece  = 59,
    SYS_umask  = 60,
    SYS_chroot = 61,
};

//
// Number of C arguments each syscall is called with (v7 prototypes).  Drives
// the callee stack cleanup at the end of Processor::syscall (r15 -= N-1); it
// must match the `count` passed to syscall_arg() in each case below.  The count
// is the true prototype arity even for calls whose arguments b6sim ignores
// (e.g. ioctl, mount): the caller still pushed those words and expects them
// popped.  Pointer arguments passed in the accumulator (times/ftime) count as
// the single, last argument, so those are 1.
//
// wait and pipe take NO arguments here, unlike their v7 C prototypes: both
// deliver their second result in r12 (see sys_ok2) rather than through a user
// buffer, matching the kernel (include/sys/reg.h, R_VAL2).
//
static unsigned syscall_nargs(unsigned num)
{
    switch (num) {
    // Zero-argument calls: leave r15 unchanged.
    case SYS_fork:
    case SYS_time:
    case SYS_getpid:
    case SYS_getuid:
    case SYS_getgid:
    case SYS_pause:
    case SYS_sync:
    case SYS_wait:
    case SYS_pipe:
    // sigret takes none either, and must not: the signal frame sits just below
    // r15 where the handler left it, so a pop here would move the frame out
    // from under the restore (kernel/sendsig.c, kernel/sysent.c row 45).
    case SYS_sigret:
        return 0;

    // Two-argument calls that libc calls with fewer C arguments.  dup(fd) is
    // written dup(fd, 0) and dup2(fd, fd2) as dup(fd | 0100, fd2): v7 hangs
    // dup2 off the same entry by a bit in the first argument, so the kernel's
    // dup() reads a two-field arg struct either way (kernel/sys3.c) and the
    // count here is 2 for both.  libc/sys/dup.s pushes the extra word.
    case SYS_dup:
        return 2;

    // Three-argument calls.
    case SYS_read:
    case SYS_write:
    case SYS_mknod:
    case SYS_chown:
    case SYS_seek:
    case SYS_exece:
    case SYS_ioctl:
    case SYS_mount:
        return 3;

    // Four-argument calls.  kctl is here even though b6sim refuses it: the count is the
    // CALLER's, and the caller pushed three words below r15 whether the call succeeds or
    // not.  Getting this wrong drifts the user stack by a word per call and says nothing.
    case SYS_ptrace:
    case SYS_profil:
    case SYS_kctl:
        return 4;

    // Two-argument calls.
    case SYS_open:
    case SYS_creat:
    case SYS_link:
    case SYS_chmod:
    case SYS_stat:
    case SYS_fstat:
    case SYS_utime:
    case SYS_access:
    case SYS_kill:
    case SYS_stty:
    case SYS_gtty:
    case SYS_signal:
    case SYS_exec:
    case SYS_statfs:
        return 2;

    // Everything else takes one argument (single stack/ACC operand).
    default:
        return 1;
    }
}

//
// Map a host errno to the guest's value (include/sys/errno.h, the one home of the
// guest's numbering; this function is the only other copy).  The classic Unix
// codes 1..34 are identical on the guest and on every host we build on, so the
// mapping is mostly the identity; the switch pins the ones that can differ
// (e.g. EAGAIN on macOS).
//
// Nothing outside 1..34 may reach the guest: v7 has no number for it, and libc's
// sys_errlist will have 35 entries, so a host-only code would come out of perror
// as "Unknown error".  The conditions a v7 syscall can plausibly provoke on a
// modern host are folded onto the nearest v7 code and everything else onto EIO.
//
static int guest_errno(int e)
{
    switch (e) {
    case EPERM:
        return 1;
    case ENOENT:
        return 2;
    case ESRCH:
        return 3;
    case EINTR:
        return 4;
    case EIO:
        return 5;
    case ENXIO:
        return 6;
    case E2BIG:
        return 7;
    case ENOEXEC:
        return 8;
    case EBADF:
        return 9;
    case ECHILD:
        return 10;
    case EAGAIN:
        return 11;
    case ENOMEM:
        return 12;
    case EACCES:
        return 13;
    case EFAULT:
        return 14;
    case ENOTBLK:
        return 15;
    case EBUSY:
        return 16;
    case EEXIST:
        return 17;
    case EXDEV:
        return 18;
    case ENODEV:
        return 19;
    case ENOTDIR:
        return 20;
    case EISDIR:
        return 21;
    case EINVAL:
        return 22;
    case ENFILE:
        return 23;
    case EMFILE:
        return 24;
    case ENOTTY:
        return 25;
    case ETXTBSY:
        return 26;
    case EFBIG:
        return 27;
    case ENOSPC:
        return 28;
    case ESPIPE:
        return 29;
    case EROFS:
        return 30;
    case EMLINK:
        return 31;
    case EPIPE:
        return 32;
    case EDOM:
        return 33;
    case ERANGE:
        return 34;

    // A path a v7 system could never have named at all.
    case ENAMETOOLONG:
    case ELOOP:
        return 2; // ENOENT

        // Asked of the host something it declines to do; v7's answer is EINVAL.
        // ENOTSUP and EOPNOTSUPP are one value on Linux and two on macOS, so the
        // second label has to be conditional or the switch would not compile.
#if defined(ENOTSUP) && ENOTSUP != EOPNOTSUPP
    case ENOTSUP:
#endif
    case EOPNOTSUPP:
    case ENOSYS:
        return 22; // EINVAL

    // Everything else: a host condition v7 has no number for.
    default:
        return 5; // EIO
    }
}

//
// Sign-extend a guest int (41-bit two's complement in bits 41..1).
//
static int64_t sign_extend41(Word w)
{
    int64_t v = w & BITS41;
    if (w & BIT41)
        v -= (int64_t)1 << 41;
    return v;
}

//
// Turn a char*/void* fat pointer into a BytePointer.  Fat pointer layout
// (doc/Besm6_Data_Representation.md): bit 48 set, byte-offset field in bits
// 47..45 (field 5 = byte #0/MSB), word address in bits 15..1.
//
static BytePointer fat_to_byteptr(Memory &mem, Word fatptr)
{
    unsigned word_addr = fatptr & BITS(15);
    unsigned offset    = (fatptr >> 44) & 7;
    unsigned byte_idx  = (offset <= 5) ? 5 - offset : 0;
    return BytePointer(mem, word_addr, byte_idx);
}

//
// Store a host struct stat into the guest's 11-word struct stat
// (include/sys/stat.h): one word per field, no packing.
//
static void store_stat(Machine &m, unsigned addr, const struct stat &st)
{
    m.mem_store(addr + 0, (Word)st.st_dev & BITS41);
    m.mem_store(addr + 1, (Word)st.st_ino & BITS41);
    m.mem_store(addr + 2, (Word)st.st_mode & BITS41);
    m.mem_store(addr + 3, (Word)st.st_nlink & BITS41);
    m.mem_store(addr + 4, (Word)st.st_uid & BITS41);
    m.mem_store(addr + 5, (Word)st.st_gid & BITS41);
    m.mem_store(addr + 6, (Word)st.st_rdev & BITS41);
    m.mem_store(addr + 7, (Word)st.st_size & BITS41);
    m.mem_store(addr + 8, (Word)st.st_atime & BITS41);
    m.mem_store(addr + 9, (Word)st.st_mtime & BITS41);
    m.mem_store(addr + 10, (Word)st.st_ctime & BITS41);
}

//
// ... and the same 11 words for a file b6sim serves itself (etcfiles.h).  The size, the mode
// and the owner are root.manifest's and are real: all six are `mode 0644' and belong to root.
// Everything else stays ZERO -- there is no filesystem behind these, so an st_dev, an st_ino
// or a timestamp here would be a fiction, and kernel.h's rule is that a fiction is worse than
// an empty field because a tool cannot tell it from a measurement.
//
static void store_etc_stat(Machine &m, unsigned addr, const EtcFiles::File *f)
{
    struct stat st = {};
    st.st_mode     = 0100644;
    st.st_nlink    = 1;
    st.st_size     = (off_t)f->size;
    store_stat(m, addr, st);
}

//
// ---------------------------------------------------------------------------
// Terminal parameters: the guest's structures in guest memory
// ---------------------------------------------------------------------------
//
// The tty ioctl commands, a hand-maintained copy of include/sys/ttyio.h for the reason
// the syscall numbers above are one: b6sim is a host tool and cannot put include/ on its
// -I path.  Only the ones this file answers are here; the rest reach the default arm and
// are refused, as ttioccomm()'s own default arm refuses them (kernel/dev/tty.c).
//
// THE V7_ PREFIX IS NOT DECORATION: every one of these names is also a macro of the
// host's <sys/ioctl.h>, which <termios.h> drags in, and their numbers are not v7's.  The
// mode bits in tty.h carry an SG_ prefix for the same reason.
//
enum {
    V7_TIOCGETD  = ('t' << 8) | 0,
    V7_TIOCSETD  = ('t' << 8) | 1,
    V7_TIOCHPCL  = ('t' << 8) | 2,
    V7_TIOCGETP  = ('t' << 8) | 8,
    V7_TIOCSETP  = ('t' << 8) | 9,
    V7_TIOCSETN  = ('t' << 8) | 10,
    V7_TIOCEXCL  = ('t' << 8) | 13,
    V7_TIOCNXCL  = ('t' << 8) | 14,
    V7_TIOCFLUSH = ('t' << 8) | 16,
    V7_TIOCSETC  = ('t' << 8) | 17,
    V7_TIOCGETC  = ('t' << 8) | 18,
    V7_FIOCLEX   = ('f' << 8) | 1,
    V7_FIONCLEX  = ('f' << 8) | 2,
};

//
// `struct sgttyb' IS TWO WORDS, NOT FIVE.  A char member of a struct occupies one byte at
// a byte-granular offset (doc/Besm6_Data_Representation.md section 4, whose numbers were
// measured), so the four chars fill bytes 0..3 of word 0 -- byte 0 being the MOST
// significant, bits 48..41 -- bytes 4 and 5 are the trailing pad, and sg_flags is word 1.
// The pad is written as zero rather than left alone, so that two runs of the same program
// see the same twelve bytes.
//
// This was five words here until the port of more(1), which is to say b6sim wrote three
// words PAST every caller's structure.  It went unnoticed because isatty(3), getpass(3)
// and ls(1) all have slack after theirs and none of them reads the words back.
//
static void store_sgttyb(Machine &m, unsigned addr, const Sgttyb &s)
{
    m.mem_store(addr + 0, ((Word)s.sg_ispeed << 40) | ((Word)s.sg_ospeed << 32) |
                              ((Word)s.sg_erase << 24) | ((Word)s.sg_kill << 16));
    m.mem_store(addr + 1, (Word)s.sg_flags & BITS41);
}

static void load_sgttyb(Machine &m, unsigned addr, Sgttyb &s)
{
    Word w      = m.mem_load(addr);
    s.sg_ispeed = (uint8_t)(w >> 40);
    s.sg_ospeed = (uint8_t)(w >> 32);
    s.sg_erase  = (uint8_t)(w >> 24);
    s.sg_kill   = (uint8_t)(w >> 16);
    s.sg_flags  = (unsigned)(m.mem_load(addr + 1) & BITS41);
}

//
// ... and `struct tchars' is six chars in six bytes: exactly one word, no pad.
//
static void store_tchars(Machine &m, unsigned addr, const Tchars &c)
{
    m.mem_store(addr, ((Word)c.t_intrc << 40) | ((Word)c.t_quitc << 32) | ((Word)c.t_startc << 24) |
                          ((Word)c.t_stopc << 16) | ((Word)c.t_eofc << 8) | (Word)c.t_brkc);
}

static void load_tchars(Machine &m, unsigned addr, Tchars &c)
{
    Word w     = m.mem_load(addr);
    c.t_intrc  = (uint8_t)(w >> 40);
    c.t_quitc  = (uint8_t)(w >> 32);
    c.t_startc = (uint8_t)(w >> 24);
    c.t_stopc  = (uint8_t)(w >> 16);
    c.t_eofc   = (uint8_t)(w >> 8);
    c.t_brkc   = (uint8_t)w;
}

//
// One TIOCGETP/TIOCSETP/TIOCSETN on a WORD address.  Shared by ioctl(2) and by the
// stty(2)/gtty(2) gates, which name the same structure through a thin pointer.
//
// TIOCSETP FLUSHES AND TIOCSETN DOES NOT, and that difference is the whole difference
// between the two commands: kernel/dev/tty.c calls wflushtty() on the SETP arm and then
// falls through into SETN.  TCSAFLUSH and TCSANOW are the host's way of saying it.
//
void Processor::sys_tty_param(int fd, unsigned cmd, unsigned addr)
{
    struct termios t;
    if (tcgetattr(fd, &t) < 0) {
        sys_err(ENOTTY);
        return;
    }

    if (cmd == V7_TIOCGETP) {
        Sgttyb s;
        termios_to_sgttyb(t, s);
        store_sgttyb(machine, addr, s);
        sys_ok(0);
        return;
    }

    Sgttyb s;
    load_sgttyb(machine, addr, s);
    sgttyb_to_termios(s, t);
    tty_remember(fd); // before the first change, so there is something to put back
    if (tcsetattr(fd, cmd == V7_TIOCSETN ? TCSANOW : TCSAFLUSH, &t) < 0)
        sys_err(errno);
    else
        sys_ok(0);
}

//
// ... and one TIOCGETC/TIOCSETC, the six special characters.
//
void Processor::sys_tty_chars(int fd, unsigned cmd, unsigned addr)
{
    struct termios t;
    if (tcgetattr(fd, &t) < 0) {
        sys_err(ENOTTY);
        return;
    }

    if (cmd == V7_TIOCGETC) {
        Tchars c;
        termios_to_tchars(t, c);
        store_tchars(machine, addr, c);
        sys_ok(0);
        return;
    }

    Tchars c;
    load_tchars(machine, addr, c);
    tchars_to_termios(c, t);
    tty_remember(fd);
    sys_ret(tcsetattr(fd, TCSANOW, &t));
}

//
// int ioctl(int fd, int cmd, char *argp)
//
// THE ORDER IS kernel/dev/tty.c's ioctl() AND THAT IS NOT COSMETIC.  The kernel resolves
// the descriptor, answers FIOCLEX/FIONCLEX for ANY descriptor whatever it is, and only
// then insists on a character special.  cmd/sh/main.c calls ioctl(fb, FIOCLEX, 0) on a
// FILE; an ENOTTY there would break the shell.  So close-on-exec comes first here too.
//
// Everything past that arm needs a terminal, and everything this file does not implement
// is refused with ENOTTY -- which is what ttioccomm()'s default arm produces on the other
// side, returning 0 for `not mine' and leaving the driver to set the number.  It was an
// unconditional success until the port of more(1): a pager asks ioctl(TIOCGETP) whether
// it has a terminal, was told yes by a pipe, and blocked reading a descriptor nobody
// would ever type at.
//
void Processor::sys_ioctl()
{
    int fd       = (int)sign_extend41(syscall_arg(1, 3));
    unsigned cmd = (unsigned)(syscall_arg(2, 3) & BITS(24));
    Word argp    = syscall_arg(3, 3);

    if (::fcntl(fd, F_GETFD) < 0) {
        sys_err(EBADF);
        return;
    }

    if (cmd == V7_FIOCLEX || cmd == V7_FIONCLEX) {
        sys_ret(::fcntl(fd, F_SETFD, cmd == V7_FIOCLEX ? FD_CLOEXEC : 0));
        return;
    }

    if (!::isatty(fd)) {
        sys_err(ENOTTY);
        return;
    }

    // THE ARGUMENT POINTER IS FAT here and thin in stty(2)/gtty(2).  Every caller passes
    // `(char *)&sgbuf', so the byte offset is zero and the word address is the structure;
    // a non-zero offset would mean a structure not on a word boundary, which the compiler
    // cannot produce and this refuses rather than silently reading the wrong word.
    BytePointer bp = fat_to_byteptr(memory, argp);
    unsigned addr  = bp.word_addr;
    bool aligned   = (bp.byte_index == 0);

    switch (cmd) {
    case V7_TIOCGETP:
    case V7_TIOCSETP:
    case V7_TIOCSETN:
        if (!aligned)
            sys_err(EFAULT);
        else
            sys_tty_param(fd, cmd, addr);
        break;

    case V7_TIOCGETC:
    case V7_TIOCSETC:
        if (!aligned)
            sys_err(EFAULT);
        else
            sys_tty_chars(fd, cmd, addr);
        break;

    case V7_TIOCFLUSH:
        // v7 flushes both queues and reads no argument.
        sys_ret(::tcflush(fd, TCIOFLUSH));
        break;

    case V7_TIOCGETD:
        // One line discipline here, as on the kernel: number 0.
        machine.mem_store(addr, 0);
        sys_ok(0);
        break;

    case V7_TIOCSETD:
        // ... so any other number is ENXIO, which is what ttioccomm() answers.
        if (machine.mem_load(addr) != 0)
            sys_err(ENXIO);
        else
            sys_ok(0);
        break;

    case V7_TIOCEXCL:
    case V7_TIOCNXCL:
    case V7_TIOCHPCL:
        // Accepted and inert, exactly as on the kernel: it sets a bit and, as
        // include/sys/ttyio.h says, nothing ever tests it.
        sys_ok(0);
        break;

    default:
        sys_err(ENOTTY);
        break;
    }
}

//
// Fetch the k-th argument (1-based) of a call passing `count` arguments.
//
Word Processor::syscall_arg(unsigned k, unsigned count)
{
    if (k >= count)
        return core.ACC & BITS48;
    return machine.mem_load(core.M[017] - (count - k));
}

//
// Read a NUL-terminated string addressed by a char* fat pointer.
//
std::string Processor::mem_get_string(Word fatptr)
{
    BytePointer bp = fat_to_byteptr(memory, fatptr);
    std::string s;
    for (unsigned i = 0; i < MEMORY_NWORDS * 6; i++) {
        uint8_t c = bp.get_byte();
        if (c == 0)
            break;
        s.push_back((char)c);
    }
    return s;
}

//
// Copy `n` bytes from a char* fat pointer into a host buffer.
//
void Processor::mem_get_bytes(Word fatptr, char *dst, unsigned n)
{
    BytePointer bp = fat_to_byteptr(memory, fatptr);
    for (unsigned i = 0; i < n; i++)
        dst[i] = (char)bp.get_byte();
}

//
// Copy `n` bytes from a host buffer into a char* fat pointer.
//
void Processor::mem_put_bytes(Word fatptr, const char *src, unsigned n)
{
    BytePointer bp = fat_to_byteptr(memory, fatptr);
    for (unsigned i = 0; i < n; i++)
        bp.put_byte((uint8_t)src[i]);
}

//
// Is `n' bytes at this fat pointer inside the guest's address space?
//
// GUEST MEMORY HAS NO PROTECTION HERE -- it is one flat array, and every word of it can be
// read -- so nothing faults on its own and a kernel's EFAULT has to be imitated.  b6sim
// knows the same two bounds the kernel's estabur() sets: the data segment runs from 0 to
// the break, and the stack occupies the top four pages from STACK_BASE.  The hole between
// them is mapped by nothing on a real machine (kernel/README.md: an unallocated page has
// РП = 0 and its РЗ bit set), so a reference into it is the one this refuses.
//
// SCOPED TO kctl DELIBERATELY.  Applying it to read(), write() and the rest would change
// what b6sim does with every out-of-range pointer any guest has ever handed it, which is a
// far larger behavioural change than this task is; lib/test/kctlt asserts EFAULT and needs
// this much and no more.
//
bool Processor::user_addr_ok(Word fatptr, unsigned n) const
{
    unsigned addr = fatptr & BITS(15);
    unsigned last = addr + (n + 5) / 6; // the last word the run can touch

    if (last >= MEMORY_NWORDS)
        return false;
    if (addr >= STACK_BASE)
        return true; // the stack pages
    return last < machine.get_program_break();
}

//
// Pack one guest word into six bytes, most significant first -- the order BytePointer
// walks, and therefore the order a guest `char *' sees.
//
static void pack_word(char *dst, Word v)
{
    for (int i = 0; i < 6; i++)
        dst[i] = (char)((v >> (40 - i * 8)) & 0xff);
}

//
// Hand `avail' bytes at `src' to the caller, and report how many arrived.
//
// This is read(2)'s rule and the only rule kctl has: a `len' of 0 copies nothing and
// answers with the size AVAILABLE, so a caller can size a buffer; a short `len' truncates
// rather than failing, so completeness is a comparison the caller makes.  ksymout() in
// kernel/kctl.c is the same function, and lib/test/kctlt compares the two.
//
void Processor::sys_kctl_out(const char *src, unsigned avail, Word buf, int len)
{
    if (len <= 0) {
        sys_ok(avail);
        return;
    }
    unsigned n = ((unsigned)len < avail) ? (unsigned)len : avail;
    if (!user_addr_ok(buf, n)) {
        sys_err(EFAULT);
        return;
    }
    mem_put_bytes(buf, src, n);
    sys_ok(n);
}

//
// int kctl(const char *name, int op, void *buf, int len)
//
// The imitation kernel's half of kernel/kctl.c.  It has to match that file's BEHAVIOUR and
// not merely its spirit: lib/test/kctlt runs against both and diffs the transcripts.
//
void Processor::sys_kctl()
{
    Word nameptr = syscall_arg(1, 4);
    int op       = (int)sign_extend41(syscall_arg(2, 4));
    Word buf     = syscall_arg(3, 4);
    int len      = (int)sign_extend41(syscall_arg(4, 4));

    // Bring the clock and the counters up to date, so that two reads a moment apart differ
    // the way they would on a running machine.
    machine.kernel.refresh(Machine::get_instr_count());

    // KCTL_LIST first, and before the name is touched: it names nothing, so a caller may
    // pass anything at all there -- a null pointer included -- and reading it would turn a
    // legal call into an EFAULT.  The names go out as fixed-width records.
    if (op == kctlop::LIST) {
        unsigned n = (unsigned)machine.kernel.count() * kctlop::KSYMLEN;
        std::vector<char> names(n, 0);
        for (int i = 0; i < machine.kernel.count(); i++) {
            const char *nm = machine.kernel.entry(i).name;
            memcpy(&names[(size_t)i * kctlop::KSYMLEN], nm, strlen(nm));
        }
        sys_kctl_out(names.data(), n, buf, len);
        return;
    }

    // KCTL_PSINFO names nothing either.  NPROC records, slot 0 the one process.
    if (op == kctlop::PSINFO) {
        unsigned rec = kctlop::PS_WORDS * kparam::NBPW;
        unsigned n   = (unsigned)kparam::NPROC * rec;
        std::vector<char> v(n, 0);
        for (int i = 0; i < kparam::NPROC; i++)
            machine.kernel.psinfo_record(i, &v[(size_t)i * rec]);
        sys_kctl_out(v.data(), n, buf, len);
        return;
    }

    // The name.  At most KSYMLEN bytes, and EINVAL if no NUL arrives inside them --
    // mem_get_string() will not do here: it has no length limit and no fault, and would
    // scan to the end of memory.
    if (!user_addr_ok(nameptr, kctlop::KSYMLEN)) {
        sys_err(EFAULT);
        return;
    }
    char kn[kctlop::KSYMLEN + 1] = {};
    mem_get_bytes(nameptr, kn, kctlop::KSYMLEN);
    int i;
    for (i = 0; i < kctlop::KSYMLEN && kn[i]; i++)
        ;
    if (i == kctlop::KSYMLEN) {
        sys_err(EINVAL);
        return;
    }

    const SimKernel::Entry *e = machine.kernel.find(kn);
    if (e == nullptr) {
        sys_err(ENOENT);
        return;
    }

    switch (op) {
    case kctlop::GET: {
        // Only as much as is going to be handed over -- a `len' of 0 wants the size and
        // no bytes at all, and proc is 10800 of them.
        unsigned want = (len <= 0) ? 0 : (((unsigned)len < e->size) ? (unsigned)len : e->size);
        std::vector<char> v(want, 0);
        if (want > 0)
            machine.kernel.read_bytes(e->addr, 0, v.data(), want);
        sys_kctl_out(v.data(), e->size, buf, len);
        return;
    }

    case kctlop::STAT: {
        // struct kctlstat is three words, and it goes out BYTEWISE like everything else:
        // the kernel uses copyoutb() for it too, so a short or odd `len' truncates the
        // same way and kgetsym(3) fails unless a full 18 bytes come back.
        char st[kctlop::STAT_WORDS * 6];
        pack_word(st + 0, e->addr);
        pack_word(st + 6, e->size);
        pack_word(st + 12, kctlop::FLAG_RD);
        sys_kctl_out(st, sizeof st, buf, len);
        return;
    }

    default:
        // KCTL_SET lands here with everything else: it is reserved rather than refused on
        // its own account, and nothing may write a kernel variable yet.
        sys_err(EINVAL);
        return;
    }
}

//
// Finish a syscall on success: result in the accumulator, errno cleared.
// The result is stored as a guest int (41 bits, sign in bit 41).
//
void Processor::sys_ok(int64_t result)
{
    core.ACC   = (Word)result & BITS41;
    core.M[14] = 0;
}

//
// Finish a syscall that has TWO results: the first in the accumulator as usual,
// the second in r12, errno cleared.  This is v7's second-return-value convention
// (the PDP-11 put it in r1), used by pipe, wait, getpid, getuid and getgid.
//
// r12 and not r13: r13 is the ABI's return-address register and belongs to the
// caller (doc/Besm6_Calling_Conventions.md).  It matches the kernel exactly --
// R_VAL2 in include/sys/reg.h -- so one binary runs on both.
//
// NOTE THE WIDTH.  An index register is 15 bits, so a second result above 32767
// is truncated.  Pids stop below 30000, a host's folded there by guest_pid()
// (kernel.h), and fds/uids/gids are far smaller, but a WAIT STATUS can overflow: it is (code << 8), which passes 32767 as soon as the exit code passes
// 127.  Exit codes 128..255 therefore come out of wait() wrong, identically on
// the kernel and here (u.u_r.r_val2 lands in r12 the same way).  Widening it
// means giving wait() an argument and writing the status through the caller's
// pointer, which is a gate change; it is recorded in lib/README.md instead.
// The first result is unaffected: it goes to the accumulator, a full word.
//
void Processor::sys_ok2(int64_t v1, int64_t v2)
{
    core.ACC   = (Word)v1 & BITS41;
    core.M[12] = ADDR(v2);
    core.M[14] = 0;
}

//
// Finish a syscall on error: -1 in the accumulator, errno in M[14].
//
void Processor::sys_err(int host_errno)
{
    core.ACC   = (Word)(-1) & BITS41;
    core.M[14] = guest_errno(host_errno);
}

//
// Common tail: -1 means the host call failed and set errno.
//
void Processor::sys_ret(int64_t result)
{
    if (result == -1)
        sys_err(errno);
    else
        sys_ok(result);
}

//
// A path b6sim serves is served for reading and for nothing else.  cmd/passwd is the case
// this exists for -- it creat()s /etc/passwd, and without a refusal here that call would
// reach the BUILD MACHINE's file.  EROFS everywhere rather than EPERM or EACCES: b6sim's
// /etc is a read-only image compiled into the simulator and no caller can write it, so a
// guest told EPERM would retry as root and one told EACCES would try a chmod, while EROFS is
// simply true.  It is v7 errno 30, inside the 1..34 range guest_errno() passes through.
//
bool Processor::etc_refuse(const std::string &path, int err)
{
    if (EtcFiles::find(path) == nullptr)
        return false;
    sys_err(err);
    return true;
}

//
// exec()/exece(): replace the process image with a new a.out.
//
void Processor::sys_exec(unsigned count, bool with_env)
{
    std::string path = mem_get_string(syscall_arg(1, count));
    Word argvptr     = syscall_arg(2, count);
    Word envpptr     = with_env ? syscall_arg(3, count) : 0;

    // A served /etc file is not an a.out, and ENOEXEC and not EROFS is what says so: /etc/rc
    // IS a script, and ENOEXEC is a shell's signal to read one as such (see the ExecError
    // comment below).  The stack cleanup is the failure path's, not the common tail's.
    if (etc_refuse(path, ENOEXEC)) {
        if (count >= 2)
            core.M[017] = ADDR(core.M[017] - (count - 1));
        return;
    }

    // Walk a guest array of char* fat pointers into a vector of host strings.
    auto read_vec = [&](Word vec) -> std::vector<std::string> {
        std::vector<std::string> out;
        unsigned addr = vec & BITS(15);
        if (addr == 0)
            return out;
        for (unsigned i = 0; i < 4096; i++) {
            Word p = machine.mem_load(addr + i);
            if (p == 0)
                break;
            out.push_back(mem_get_string(p));
        }
        return out;
    };

    std::vector<std::string> argv = read_vec(argvptr);
    std::vector<std::string> envp = with_env ? read_vec(envpptr) : std::vector<std::string>();

    fflush(nullptr);
    try {
        // On success the image is replaced and execution continues at the new
        // entry point; exec() sets ACC/M[14] for the main(argc, argv) call.
        machine.exec(path, argv, envp);
    } catch (const Machine::ExecError &e) {
        // Failure returns to the C caller, so clean up its pushed arguments
        // exactly as the common tail in Processor::syscall would.
        //
        // The errno comes from the exception rather than being ENOENT for everything:
        // a shell asked to run a file that exists but is not a binary must be told
        // ENOEXEC, because that is its signal to read the file as a SHELL SCRIPT.
        // Collapsing the two made every script "not found" (see Machine::ExecError).
        sys_err(e.err);
        if (count >= 2)
            core.M[017] = ADDR(core.M[017] - (count - 1));
    } catch (const std::exception &) {
        sys_err(ENOENT);
        if (count >= 2)
            core.M[017] = ADDR(core.M[017] - (count - 1));
    }
}

//
// ---------------------------------------------------------------------------
// Signal delivery
// ---------------------------------------------------------------------------
//
// The guest runs its own handlers, and the frame it runs them on is the kernel's,
// word for word (kernel/sendsig.c).  b6sim does what the kernel does:
//
//   * signal() records the handler HERE and does not hand it to the host: a guest
//     handler is guest machine code and cannot run in a host signal context.  What
//     the host gets instead is sim_sigcatch(), which only records the arrival.
//   * A pending signal is delivered at the END OF A SERVICED EXTRACODE, which is
//     where the kernel delivers it too -- psig() runs in sysret() (kernel/syscall.c)
//     and clock() does not deliver at all, so a guest spinning in user code gets
//     nothing until it traps.  On both.
//   * Delivery pushes the 21-word reg.h frame, plants a `$77 SYS_sigret' word above
//     it, and enters the handler with the number in the accumulator, r14 = -1 and
//     r13 naming the planted word.  The handler returns into it and lands in
//     sys_sigret() below.
//
// The frame layout is a THIRD hand-maintained copy of include/sys/reg.h, for the same
// reason the syscall numbers are a second copy of <sys/syscall.h>: b6sim is a host
// tool and cannot put include/ on its -I path.  Keep them in step.
//
enum {
    GUEST_NSIG = 17, // <signal.h>: signals 1..16
    NREGFRAME  = 21, // include/sys/reg.h: words in the trap frame

    // Frame word indices.  0 ACC, 1 R, 2 Y, 3 RET, 4 SPSW, 5 M[16], then the
    // general registers DESCENDING: M15 at 6 ... M1 at 20, so M[i] is at 21 - i.
    FRAME_ACC  = 0,
    FRAME_R    = 1,
    FRAME_Y    = 2,
    FRAME_RET  = 3,
    FRAME_SPSW = 4,
    FRAME_MOD  = 5,

    // The two SPSW bits that say how to resume (include/sys/reg.h, SPSW_USER).
    SPSW_MOD_RK      = 00020,
    SPSW_RIGHT_INSTR = 00400,

    // The AU mode word compiled code runs in: `ntr 7', NTR 3 + logical ω
    // (include/sys/reg.h, RREG_C; doc/Besm6_Runtime_Library.md).
    RREG_C = 7,
};

//
// `$77 SYS_sigret' in the LEFT half of a word -- what kernel/besm6.S assembles as
// `sigcode' and sendsig() copies onto the user stack.  Short instruction format:
// bits 24-21 the index register (none), bit 20 clear, bits 18-13 the opcode, bits
// 12-1 the address (doc/Besm6_Instruction_Set.md, "Format 1").  The right half is
// never executed: an extracode returns to the left half of the next word.
//
static const Word SIGCODE_WORD = (Word)(((077u << 12) | SYS_sigret)) << 24;

//
// Guest signal dispositions: 0 = SIG_DFL, 1 = SIG_IGN, anything else a guest word
// address.  Static rather than per-Processor because the host handler below has to
// reach the pending set, and a host signal handler takes no argument but the number.
// One simulated process per b6sim, so there is nothing to disambiguate.
//
static Word guest_handler[GUEST_NSIG];
static volatile std::sig_atomic_t sig_pending[GUEST_NSIG];

//
// The host-side catcher.  It records the arrival and returns, which is also what
// makes a blocking syscall come back with EINTR -- the guest's handler runs from
// check_signals() once the syscall has been serviced.
//
// Guest signal numbers are v7's and are passed to the host unchanged, as everywhere
// else in this file (::kill, ::alarm); they agree for everything a v7 program raises
// on the BSD-derived hosts b6sim is built on.
//
static void sim_sigcatch(int sig)
{
    if (sig > 0 && sig < (int)GUEST_NSIG)
        sig_pending[sig] = 1;
}

//
// Is a signal the guest catches waiting to be delivered?  pause() asks before it
// blocks; see there.
//
static bool signal_pending()
{
    for (unsigned sig = 1; sig < GUEST_NSIG; sig++)
        if (sig_pending[sig] && guest_handler[sig] > 1)
            return true;
    return false;
}

//
// Build the signal frame and enter the handler.  Called with the machine state
// already advanced past the extracode, so what is saved is exactly where the guest
// would have resumed.
//
void Processor::deliver_signal(unsigned sig)
{
    unsigned handler = (unsigned)(guest_handler[sig] & BITS(15));
    unsigned n       = core.M[017]; // first free user word; the stack grows up

    // The interrupted context, in reg.h order.
    machine.mem_store(n + FRAME_ACC, core.ACC);
    machine.mem_store(n + FRAME_R, core.RAU);
    machine.mem_store(n + FRAME_Y, core.RMR);
    machine.mem_store(n + FRAME_RET, core.PC);
    machine.mem_store(n + FRAME_SPSW, (core.right_instr_flag ? SPSW_RIGHT_INSTR : 0) |
                                          (core.apply_mod_reg ? SPSW_MOD_RK : 0));
    machine.mem_store(n + FRAME_MOD, core.MOD);
    for (unsigned i = 1; i <= 15; i++)
        machine.mem_store(n + NREGFRAME - i, core.M[i]);

    // The return path, and the whole of it.
    machine.mem_store(n + NREGFRAME, SIGCODE_WORD);

    // v7 resets a caught signal to SIG_DFL as it delivers it, except for the two
    // the tracer owns (psig(), kernel/sig.c: SIGILL = 4 and SIGTRAP = 5).
    if (sig != 4 && sig != 5)
        guest_handler[sig] = 0;

    core.ACC              = sig;               // the handler's one argument
    core.M[14]            = ADDR(-1);          // argument count, negative
    core.M[13]            = n + NREGFRAME;     // return address: the planted word
    core.M[017]           = n + NREGFRAME + 1; // the handler's frame starts above it
    core.MOD              = 0;
    core.apply_mod_reg    = false;
    core.RAU              = RREG_C; // no crt0 in front of a handler
    core.PC               = handler;
    core.right_instr_flag = false;
}

//
// Deliver one pending signal, if any.  One per trap is enough: a second stays
// pending and is delivered at the next one, exactly as p_sig does.
//
void Processor::check_signals()
{
    for (unsigned sig = 1; sig < GUEST_NSIG; sig++) {
        if (!sig_pending[sig])
            continue;
        sig_pending[sig] = 0;
        if (guest_handler[sig] > 1) {
            deliver_signal(sig);
            return;
        }
    }
}

//
// sigret(): the syscall the planted trampoline issues, and the only way out of a
// handler.  It takes no arguments -- the handler's epilogue leaves r15 as delivery
// set it, so the frame is the 21 words below the trampoline word.
//
// Nothing is reported back through the accumulator afterwards, which is why this
// returns instead of calling sys_ok(): ACC, r12 and r14 are three of the registers
// just restored.  The kernel says the same thing with u.u_justreturn.
//
void Processor::sys_sigret()
{
    unsigned n = ADDR(core.M[017] - (NREGFRAME + 1));
    Word spsw  = machine.mem_load(n + FRAME_SPSW);

    core.ACC = machine.mem_load(n + FRAME_ACC);
    core.RAU = (unsigned)machine.mem_load(n + FRAME_R) & BITS(6);
    core.RMR = machine.mem_load(n + FRAME_Y);
    core.MOD = (unsigned)machine.mem_load(n + FRAME_MOD) & BITS(15);
    for (unsigned i = 1; i <= 15; i++)
        core.M[i] = (unsigned)machine.mem_load(n + NREGFRAME - i) & BITS(15);

    core.PC               = (unsigned)machine.mem_load(n + FRAME_RET) & BITS(15);
    core.right_instr_flag = (spsw & SPSW_RIGHT_INSTR) != 0;
    core.apply_mod_reg    = (spsw & SPSW_MOD_RK) != 0;
}

//
// Dispatch a Unix v7 system call.
//
void Processor::syscall(unsigned num)
{
    // kernel/syscall.c counts here too, and for the same reason: this is the door.  A
    // number outside the table is counted, having come through it; the э50-э76 extracodes
    // never reach this function at all.
    machine.kernel.count_syscall();

    switch (num) {
    case SYS_exit:
        // void _exit(int status): status is in the accumulator. No return.
        // Pass the raw accumulator: set_exit_status() keeps the low byte as the
        // process return code and prints the full 41-bit value under --status.
        machine.set_exit_status(core.ACC);
        throw Exception(""); // empty message: clean halt

    case SYS_fork: {
        // fork(): v7's two-value return, matching the kernel (kernel/sys1.c).
        // Each side gets the OTHER's pid in the accumulator -- distinct, but not
        // self-identifying -- so r12 says which side you are: 1 in the child,
        // 0 in the parent.  (Host fork's own "0 in the child" is not the guest
        // ABI; do not lean on the accumulator to tell them apart.)
        fflush(nullptr);
        pid_t pid = fork();
        if (pid < 0)
            sys_err(errno);
        else if (pid == 0) {
            SimKernel::children_clear(); // the parent's, not ours
            sys_ok2(SimKernel::guest_pid(::getppid()), 1); // the child
        } else {
            SimKernel::child_add(pid);
            sys_ok2(SimKernel::guest_pid(pid), 0); // the parent
        }
        break;
    }

    case SYS_read: {
        // int read(int fd, char *buf, int n)
        int fd      = (int)sign_extend41(syscall_arg(1, 3));
        Word bufptr = syscall_arg(2, 3);
        int64_t n   = sign_extend41(syscall_arg(3, 3));
        if (n < 0 || (uint64_t)n > (uint64_t)MEMORY_NWORDS * 6) {
            sys_err(EINVAL);
            break;
        }
        std::vector<char> buf(n);

        // A synthetic node has no host descriptor behind it (kernel.h).  A served /etc file
        // comes out of the text compiled into b6sim; a memory device comes out of the
        // imitation kernel, at the byte offset lseek left, clipped at the node's own ceiling
        // -- /dev/kmem ends where an unmapped access does, as kernel/dev/mem.c ends it.
        SimKernel::Node *node = machine.kernel.node_find(fd);
        if (node != nullptr) {
            uint64_t end;
            if (node->file != nullptr) {
                end = node->file->size;
            } else {
                machine.kernel.refresh(Machine::get_instr_count());
                end = (uint64_t)SimKernel::dev_limit(node->minor) * 6;
            }
            uint64_t avail = (node->offset < end) ? end - node->offset : 0;
            unsigned got   = (unsigned)((uint64_t)n < avail ? (uint64_t)n : avail);
            if (got > 0) {
                if (node->file != nullptr)
                    memcpy(buf.data(), node->file->text + node->offset, got);
                else
                    machine.kernel.read_bytes((unsigned)(node->offset / 6),
                                              (unsigned)(node->offset % 6), buf.data(), got);
                mem_put_bytes(bufptr, buf.data(), got);
                node->offset += got;
            }
            sys_ok(got); // 0 is the end of the node, as it is the end of a file
            break;
        }

        ssize_t r = ::read(fd, buf.data(), n);
        if (r < 0)
            sys_err(errno);
        else {
            mem_put_bytes(bufptr, buf.data(), (unsigned)r);
            // tk_nin counts what came off the terminal, and this is the only place b6sim
            // moves any: descriptor 0 is the guest's standard input (kernel.h).
            if (fd == 0)
                machine.kernel.count_tty_in((unsigned)r);
            sys_ok(r);
        }
        break;
    }

    case SYS_write: {
        // int write(int fd, char *buf, int n)
        int fd      = (int)sign_extend41(syscall_arg(1, 3));
        Word bufptr = syscall_arg(2, 3);
        int64_t n   = sign_extend41(syscall_arg(3, 3));
        if (n < 0 || (uint64_t)n > (uint64_t)MEMORY_NWORDS * 6) {
            sys_err(EINVAL);
            break;
        }
        std::vector<char> buf(n);
        mem_get_bytes(bufptr, buf.data(), (unsigned)n);
        // A write to a synthetic node is refused rather than served.  Two different
        // refusals: a memory device would change core and there is no core here to change,
        // so EPERM -- the node is not writable to this caller.  A served /etc file is
        // read-only to EVERYONE, root included, because it is a text compiled into the
        // simulator, and EROFS is the one true statement about it (etcfiles.cpp).
        const SimKernel::Node *node = machine.kernel.node_find(fd);
        if (node != nullptr) {
            sys_err(node->file != nullptr ? EROFS : EPERM);
            break;
        }
        ssize_t w = ::write(fd, buf.data(), n);
        // tk_nout counts what went to the terminal: descriptors 1 and 2 (kernel.h).
        if (w > 0 && (fd == 1 || fd == 2))
            machine.kernel.count_tty_out((unsigned)w);
        sys_ret((int64_t)w);
        break;
    }

    case SYS_open: {
        // int open(char *path, int mode): v7 mode 0/1/2 -> RDONLY/WRONLY/RDWR.
        std::string path = mem_get_string(syscall_arg(1, 2));
        int vmode        = (int)sign_extend41(syscall_arg(2, 2));
        int hmode        = (vmode == 0) ? O_RDONLY : (vmode == 1) ? O_WRONLY : O_RDWR;

        // Two kinds of path are b6sim's own rather than the host's, and both answer here.
        // /dev/kmem and /dev/mem are the imitation kernel's -- the host's are absent on
        // macOS and unreadable on Linux, and neither would hold what a guest is asking for.
        // The six static /etc files are the TARGET's, and the host's would be a property of
        // whoever is building (etcfiles.cpp).  Either way the node takes a REAL descriptor
        // number, borrowed by opening /dev/null, so that dup(), close() and exec inheritance
        // keep working with no descriptor table of b6sim's own.  See kernel.h.
        int minor                = SimKernel::dev_minor(path);
        const EtcFiles::File *ef = EtcFiles::find(path);
        if (minor >= 0 || ef != nullptr) {
            // b6sim's /etc is a text compiled into the simulator: read-only to everyone.
            if (ef != nullptr && vmode != 0) {
                sys_err(EROFS);
                break;
            }
            int fd = ::open("/dev/null", O_RDONLY);
            if (fd < 0)
                sys_err(errno);
            else {
                machine.kernel.node_add(fd, minor, ef);
                sys_ok(fd);
            }
            break;
        }
        sys_ret(::open(path.c_str(), hmode));
        break;
    }

    case SYS_close: {
        // int close(int fd)
        int fd = (int)sign_extend41(syscall_arg(1, 1));
        machine.kernel.node_close(fd);
        sys_ret(::close(fd));
        break;
    }

    case SYS_wait: {
        // wait(): no arguments.  The pid comes back in the accumulator and the
        // status in r12, rather than through a user buffer -- the kernel's
        // wait() sets u_r.r_val1/r_val2 the same way (kernel/sys1.c).
        int status = 0;
        pid_t pid  = ::wait(&status);
        if (pid < 0) {
            sys_err(errno);
            break;
        }
        // v7 status: high byte = exit code, low byte = terminating signal.
        int v7 = 0;
        if (WIFEXITED(status))
            v7 = (WEXITSTATUS(status) & 0xff) << 8;
        else if (WIFSIGNALED(status))
            v7 = WTERMSIG(status) & 0x7f;
        SimKernel::child_drop(pid);
        sys_ok2(SimKernel::guest_pid(pid), v7);
        break;
    }

    case SYS_creat: {
        // int creat(char *path, int mode)
        std::string path = mem_get_string(syscall_arg(1, 2));
        int mode         = (int)sign_extend41(syscall_arg(2, 2));
        if (etc_refuse(path, EROFS))
            break;
        sys_ret(::creat(path.c_str(), mode));
        break;
    }

    case SYS_link: {
        // int link(char *name1, char *name2)
        std::string name1 = mem_get_string(syscall_arg(1, 2));
        std::string name2 = mem_get_string(syscall_arg(2, 2));
        // Either end: a link TO a served file would have to read its i-node, and a link
        // named AS one would have to replace it.
        if (etc_refuse(name1, EROFS) || etc_refuse(name2, EROFS))
            break;
        sys_ret(::link(name1.c_str(), name2.c_str()));
        break;
    }

    case SYS_unlink: {
        // int unlink(char *path)
        std::string path = mem_get_string(syscall_arg(1, 1));
        if (etc_refuse(path, EROFS))
            break;
        sys_ret(::unlink(path.c_str()));
        break;
    }

    case SYS_exec:
        // On success the image is replaced and r15 reseeded, so the tail pop
        // below must not run; sys_exec pops itself on failure.
        sys_exec(2, false);
        return;

    case SYS_exece:
        sys_exec(3, true);
        return;

    case SYS_chdir: {
        // int chdir(char *path)
        std::string path = mem_get_string(syscall_arg(1, 1));
        // A served file is a plain file, so this is ENOTDIR and not a refusal to write.
        if (etc_refuse(path, ENOTDIR))
            break;
        sys_ret(::chdir(path.c_str()));
        break;
    }

    case SYS_time:
        // time_t time(void): seconds since the epoch in one word.
        sys_ok((int64_t)::time(nullptr));
        break;

    case SYS_mknod: {
        // int mknod(char *path, int mode, int dev)
        std::string path = mem_get_string(syscall_arg(1, 3));
        int mode         = (int)sign_extend41(syscall_arg(2, 3));
        int dev          = (int)sign_extend41(syscall_arg(3, 3));
        if (etc_refuse(path, EROFS))
            break;
        if ((mode & S_IFMT) == S_IFDIR)
            sys_ret(::mkdir(path.c_str(), mode & 07777));
        else
            sys_ret(::mknod(path.c_str(), mode, dev));
        break;
    }

    case SYS_chmod: {
        // int chmod(char *path, int mode)
        std::string path = mem_get_string(syscall_arg(1, 2));
        int mode         = (int)sign_extend41(syscall_arg(2, 2));
        if (etc_refuse(path, EROFS))
            break;
        sys_ret(::chmod(path.c_str(), mode));
        break;
    }

    case SYS_chown: {
        // int chown(char *path, int uid, int gid)
        std::string path = mem_get_string(syscall_arg(1, 3));
        int uid          = (int)sign_extend41(syscall_arg(2, 3));
        int gid          = (int)sign_extend41(syscall_arg(3, 3));
        if (etc_refuse(path, EROFS))
            break;
        sys_ret(::chown(path.c_str(), uid, gid));
        break;
    }

    case SYS_break: {
        // int break(char *addr): set the program break (word address), rounded up
        // to a page boundary.  The heap may not grow into the stack, so fail if the
        // page-aligned break reaches STACK_BASE -- the kernel's own ceiling
        // (estabur()'s `nt + nd > USTKPAGE * PGSZ').  Not M[017]: that starts ABOVE
        // the argument block exec() lays at STACK_BASE, and climbs as the program
        // runs, so it would let the heap eat the arguments.
        unsigned addr = (unsigned)(syscall_arg(1, 1) & BITS(15));
        addr          = (addr + PAGE_NWORDS - 1) / PAGE_NWORDS * PAGE_NWORDS;
        if (addr >= STACK_BASE)
            sys_err(ENOMEM);
        else {
            machine.set_program_break(addr);
            sys_ok(0);
        }
        break;
    }

    case SYS_stat: {
        // int stat(char *path, struct stat *buf)
        std::string path = mem_get_string(syscall_arg(1, 2));
        unsigned bufaddr = syscall_arg(2, 2) & BITS(15);

        // A served file answers about itself, not about whatever the host has by that name.
        const EtcFiles::File *ef = EtcFiles::find(path);
        if (ef != nullptr) {
            store_etc_stat(machine, bufaddr, ef);
            sys_ok(0);
            break;
        }

        struct stat st;
        if (::stat(path.c_str(), &st) < 0)
            sys_err(errno);
        else {
            store_stat(machine, bufaddr, st);
            sys_ok(0);
        }
        break;
    }

    case SYS_fstat: {
        // int fstat(int fd, struct stat *buf)
        int fd           = (int)sign_extend41(syscall_arg(1, 2));
        unsigned bufaddr = syscall_arg(2, 2) & BITS(15);

        // A served /etc file must answer from its own node: the descriptor behind it is the
        // borrowed /dev/null, so falling through would report a character special of size 0
        // -- which is what opendir(3) looks at before it decides a path is not a directory,
        // and what anything sizing a buffer by st_size would believe.  A memory device does
        // fall through: /dev/mem's dev_t is exactly the kind of number b6sim will not invent.
        const SimKernel::Node *node = machine.kernel.node_find(fd);
        if (node != nullptr && node->file != nullptr) {
            store_etc_stat(machine, bufaddr, node->file);
            sys_ok(0);
            break;
        }

        struct stat st;
        if (::fstat(fd, &st) < 0)
            sys_err(errno);
        else {
            store_stat(machine, bufaddr, st);
            sys_ok(0);
        }
        break;
    }

    case SYS_seek: {
        // off_t lseek(int fd, off_t off, int whence): one-word offset.
        int fd     = (int)sign_extend41(syscall_arg(1, 3));
        off_t off  = (off_t)sign_extend41(syscall_arg(2, 3));
        int whence = (int)sign_extend41(syscall_arg(3, 3));

        // A synthetic node seeks in b6sim's own bookkeeping.  A BYTE offset, like every
        // other file: kernel word W is at W * NBPW (kernel/dev/mem.c), and a served /etc
        // file ends where its text does.  Seeking past the end is legal and reads 0 there,
        // which is what setpwent()'s rewind and getpwent()'s walk need between them.
        SimKernel::Node *node = machine.kernel.node_find(fd);
        if (node != nullptr) {
            int64_t end  = (node->file != nullptr) ? (int64_t)node->file->size
                                                   : (int64_t)SimKernel::dev_limit(node->minor) * 6;
            int64_t base = (whence == 1) ? (int64_t)node->offset : (whence == 2) ? end : 0;
            int64_t pos  = base + off;
            if (pos < 0)
                sys_err(EINVAL);
            else {
                node->offset = (uint64_t)pos;
                sys_ok(pos);
            }
            break;
        }
        sys_ret((int64_t)::lseek(fd, off, whence));
        break;
    }

    case SYS_getpid:
        // v7 returns the parent's pid as the second result.
        sys_ok2(SimKernel::guest_pid(::getpid()), SimKernel::guest_pid(::getppid()));
        break;

    case SYS_setuid:
        sys_ret(::setuid((int)sign_extend41(syscall_arg(1, 1))));
        break;

    case SYS_getuid:
        // v7 returns the effective uid as the second result.
        sys_ok2(::getuid(), ::geteuid());
        break;

    case SYS_setgid:
        sys_ret(::setgid((int)sign_extend41(syscall_arg(1, 1))));
        break;

    case SYS_getgid:
        // v7 returns the effective gid as the second result.
        sys_ok2(::getgid(), ::getegid());
        break;

    case SYS_stime:
        // stime(): cannot set host time from a user process; ignore (apout).
        sys_ok(0);
        break;

    case SYS_alarm:
        // unsigned alarm(unsigned sec)
        sys_ok(::alarm((unsigned)(syscall_arg(1, 1) & BITS48)));
        break;

    case SYS_pause:
        // int pause(void): returns -1/EINTR when a signal arrives.
        //
        // Look for one that has already arrived FIRST.  sim_sigcatch() only records
        // it, so a signal raised while the guest was in user code leaves nothing for
        // ::pause() to wake on and this would hang -- where the kernel's pause()
        // cannot, its sleep() being woken by the same psignal() that sets p_sig.
        // check_signals() runs it at the end of the call either way.
        if (!signal_pending()) {
            ::pause();
        }
        sys_err(EINTR);
        break;

    case SYS_utime: {
        // int utime(char *path, struct { time_t actime, modtime; } *times)
        std::string path = mem_get_string(syscall_arg(1, 2));
        unsigned tp      = syscall_arg(2, 2) & BITS(15);
        if (etc_refuse(path, EROFS))
            break;
        if (tp == 0)
            sys_ret(::utime(path.c_str(), nullptr));
        else {
            struct utimbuf ub;
            ub.actime  = sign_extend41(machine.mem_load(tp));
            ub.modtime = sign_extend41(machine.mem_load(tp + 1));
            sys_ret(::utime(path.c_str(), &ub));
        }
        break;
    }

    case SYS_access: {
        // int access(char *path, int mode)
        std::string path = mem_get_string(syscall_arg(1, 2));
        int mode         = (int)sign_extend41(syscall_arg(2, 2));
        // v7's access modes are the host's numbers: 4 read, 2 write, 1 execute, 0 existence.
        // A served file exists and is readable to everyone (0644); nobody may write it, and
        // it is not executable -- EACCES for that one, since a mode bit and not the medium
        // is what refuses.
        if (EtcFiles::find(path) != nullptr) {
            if (mode & 2)
                sys_err(EROFS);
            else if (mode & 1)
                sys_err(EACCES);
            else
                sys_ok(0);
            break;
        }
        sys_ret(::access(path.c_str(), mode));
        break;
    }

    case SYS_nice: {
        // int nice(int incr): -1 is a legal result, so check errno.
        errno = 0;
        int r = ::nice((int)sign_extend41(syscall_arg(1, 1)));
        if (r == -1 && errno != 0)
            sys_err(errno);
        else
            sys_ok(r);
        break;
    }

    case SYS_ftime: {
        // ftime(struct timeb *): time, millitm, timezone, dstflag.
        unsigned bp = core.ACC & BITS(15);
        machine.mem_store(bp + 0, (Word)::time(nullptr) & BITS41);
        machine.mem_store(bp + 1, 0);
        machine.mem_store(bp + 2, 0);
        machine.mem_store(bp + 3, 0);
        sys_ok(0);
        break;
    }

    case SYS_sync:
        // Nothing to do: every write already went to the host, and the host's
        // own sync() flushes every file system mounted there -- one that has
        // stopped answering (a hung FUSE daemon) then holds the test for good.
        sys_ok(0);
        break;

    case SYS_kill: {
        // int kill(int pid, int sig)
        int pid = (int)sign_extend41(syscall_arg(1, 2));
        int sig = (int)sign_extend41(syscall_arg(2, 2));
        sys_ret(::kill((pid_t)SimKernel::host_pid(pid), sig));
        break;
    }

    case SYS_dup: {
        // int dup(int fd), int dup2(int fd, int fd2)
        //
        // One entry for both, v7 style: bit 0100 of the first argument asks for
        // dup2 and the second argument is then the descriptor to duplicate onto.
        // The kernel does exactly this (dup() in kernel/sys3.c), so libc always
        // calls with two arguments and the shape is the same on both.
        int fd  = (int)sign_extend41(syscall_arg(1, 2));
        int fd2 = (int)sign_extend41(syscall_arg(2, 2));
        int m   = fd & ~077;
        fd &= 077;
        // A synthetic node's descriptor is a real one (it borrowed /dev/null's), so the
        // host duplicates it; what has to follow is b6sim's own note of which node it is
        // and how far into it the copy starts -- v7 shares the offset between a
        // descriptor and its dup, and so does this.
        int nfd = (m & 0100) ? ::dup2(fd, fd2) : ::dup(fd);
        if (nfd >= 0)
            machine.kernel.node_dup(fd, nfd);
        sys_ret(nfd);
        break;
    }

    case SYS_pipe: {
        // pipe(): no arguments.  The two descriptors come back as the two
        // results -- read end in the accumulator, write end in r12 -- rather
        // than through a user buffer, matching the kernel's pipe() in
        // kernel/pipe.c (u_r.r_val1 / u_r.r_val2).
        int fd[2];
        if (::pipe(fd) < 0) {
            sys_err(errno);
            break;
        }
        sys_ok2(fd[0], fd[1]);
        break;
    }

    case SYS_times: {
        // clock_t times(struct tms *): 4 one-word fields.
        unsigned bp = core.ACC & BITS(15);
        struct tms tb;
        clock_t r = ::times(&tb);
        machine.mem_store(bp + 0, (Word)tb.tms_utime & BITS41);
        machine.mem_store(bp + 1, (Word)tb.tms_stime & BITS41);
        machine.mem_store(bp + 2, (Word)tb.tms_cutime & BITS41);
        machine.mem_store(bp + 3, (Word)tb.tms_cstime & BITS41);
        sys_ret((int64_t)r);
        break;
    }

    case SYS_signal: {
        // signal(int sig, void (*func)()): the disposition is remembered HERE, and
        // the host is told only how to react on our behalf -- SIG_DFL and SIG_IGN it
        // can implement itself, and for a guest handler it gets sim_sigcatch(), which
        // records the arrival so that check_signals() can run the guest's code at the
        // next syscall return.  A guest handler is guest machine code and could not
        // run in a host signal context, which is what used to make this EINVAL.
        //
        // The value returned is the previous GUEST disposition, as the kernel's ssig()
        // returns the previous u_signal[] (kernel/sys4.c) -- including the SIG_DFL that
        // delivery resets a caught signal to.
        int sig   = (int)sign_extend41(syscall_arg(1, 2));
        Word func = core.ACC & BITS48;
        if (sig <= 0 || sig >= (int)GUEST_NSIG || sig == SIGKILL) {
            sys_err(EINVAL);
            break;
        }
        void (*disp)(int);
        if (func == 0)
            disp = SIG_DFL;
        else if (func == 1)
            disp = SIG_IGN;
        else
            disp = sim_sigcatch;

        // cppcheck wants a "pointer to const" here, but for a function pointer
        // that would be const void (*)(int) -- a pointer to a function returning
        // const void, which signal() cannot be assigned to.
        // cppcheck-suppress constVariablePointer
        void (*old)(int) = ::signal(sig, disp);
        if (old == SIG_ERR) {
            sys_err(errno);
            break;
        }
        Word olddisp       = guest_handler[sig];
        guest_handler[sig] = func;
        sys_ok((int64_t)olddisp);
        break;
    }

    case SYS_sigret:
        // The return half of the signal frame.  Nothing is reported: the frame it
        // has just reloaded holds the accumulator, r12 and r14 the interrupted code
        // must resume with.
        sys_sigret();
        break;

    case SYS_umask:
        // int umask(int mask)
        sys_ok(::umask((int)sign_extend41(syscall_arg(1, 1)) & 0777));
        break;

    case SYS_chroot:
        // int chroot(char *path)
        sys_ret(::chroot(mem_get_string(syscall_arg(1, 1)).c_str()));
        break;

    case SYS_stty:
    case SYS_gtty: {
        // int stty(int fd, struct sgttyb *buf) / int gtty(int fd, struct sgttyb *buf)
        //
        // The two are v7's write-around for TIOCSETP and TIOCGETP and are real syscalls on
        // this kernel rather than library wrappers (lib/libc/sys/syscalls.tbl), so they get
        // the same translation the ioctl arm below does.  stty(2) is TIOCSETP -- it FLUSHES,
        // which is what distinguishes it from TIOCSETN.
        //
        // THE POINTER IS THIN.  Both are declared taking a `struct sgttyb *' (include/
        // sgtty.h), which is a bare word address; ioctl's third argument is a `char *' and
        // is fat.  Two representations reach the same structure and getting it wrong is
        // silent, so each arm converts its own.
        int fd      = (int)sign_extend41(syscall_arg(1, 2));
        unsigned bp = syscall_arg(2, 2) & BITS(15);
        sys_tty_param(fd, num == SYS_gtty ? V7_TIOCGETP : V7_TIOCSETP, bp);
        break;
    }

    case SYS_ioctl:
        // int ioctl(int fd, int cmd, char *argp)
        sys_ioctl();
        break;

    case SYS_lock:
        // Ignored; return success (apout).
        sys_ok(0);
        break;

    case SYS_mount:
    case SYS_umount:
    case SYS_ptrace:
    case SYS_profil:
    case SYS_acct:
    case SYS_phys:
        // Not meaningful for a user-level simulator.
        sys_err(EPERM);
        break;

    case SYS_statfs:
        // int statfs(const char *path, struct statfs *buf)
        //
        // ENODEV AND NOT EPERM, which is what the group above answers.  b6sim has no
        // filesystem of its own -- every path is the HOST's, and the host has no v7
        // superblock, no BSIZE of 3072 and no s_tfree to report in those units.  EPERM
        // would read as "you are not root", which is the one thing this call exists to
        // stop meaning: df(1) uses it precisely so that an ordinary user gets an answer.
        // cmd/df/test's five cases all take the image path and never reach here.
        sys_err(ENODEV);
        break;

    case SYS_kctl:
        // int kctl(const char *name, int op, void *buf, int len)
        sys_kctl();
        break;

    default:
        throw Exception("Unimplemented syscall " + std::to_string(num));
    }

    // Callee stack cleanup (doc/Besm6_Calling_Conventions.md): the caller pushed
    // N-1 arguments just below r15 (the Nth argument travels in the accumulator
    // and is never pushed).  The bare `$77 N` trap stands in for the called
    // function, so it must decrement r15 by N-1 exactly as a c/ret epilogue
    // would; with 0 or 1 arguments there is nothing on the stack to pop.
    unsigned n = syscall_nargs(num);
    if (n >= 2)
        core.M[017] = ADDR(core.M[017] - (n - 1));

    // ...and then deliver a signal, if one is pending and the guest catches it.
    // This is the kernel's delivery point -- sysret() in kernel/syscall.c, after
    // the same stack cleanup -- so the frame is built on the same r15.
    check_signals();
}
