/*
 * b6ccom: host cross-compiler, P2C source -> b6as assembly text.
 *
 * Forked from pas2c-metamorph's baseasm.cc, whose front end and code
 * generator are base.cc's, the host mirror of work.p2c.  README.md has the
 * account.
 *
 * Usage: b6ccom [option ...] infile [outfile]
 *
 * infile is text in any superset of ASCII, its bytes passing through strings
 * unchanged; outfile is assembly text.
 */
#include <cstdio>
#include <string>
#include <vector>
#include <map>
#include <cstdlib>
#include <stdint.h>
#include <cmath>
#include <cstring>
#include <sstream>
#include <wctype.h>
#include <unistd.h>
#include <cassert>
#include <set>
#include <functional>
#include <algorithm>

// The six-bit code of a character of a name: digits, capitals, small letters,
// '_' and '$', in that order, from 0; -1 for any other character.
constexpr int64_t textCode(unsigned char ch)
{
    return '0' <= ch && ch <= '9' ? ch - '0'
         : 'A' <= ch && ch <= 'Z' ? ch - 'A' + 10
         : 'a' <= ch && ch <= 'z' ? ch - 'a' + 36
         : ch == '_' ? 62 : ch == '$' ? 63 : -1;
}

// The character of a code.
constexpr char textChar(int64_t code)
{
    return code < 10 ? '0' + code : code < 36 ? 'A' + code - 10
         : code < 62 ? 'a' + code - 36 : code == 62 ? '_' : '$';
}

// A name of up to eight characters as a word, right-aligned.  Its first
// character is never a digit, so the leading zeros are padding.
template <size_t N>
constexpr int64_t toText(const char (&str)[N])
{
    static_assert(N <= 9, "TEXT word cannot hold more than 8 characters");
    int64_t ret = 0;

    for (size_t i = 0; i + 1 < N; ++i)
        ret = ret << 6 | textCode(str[i]);
    return ret;
}

FILE * pasinput = stdin;
int PASINPUT;
const char *outFileName = "output.s";
FILE * asmOut = NULL;

const char * boilerplate = " BESM-6 C CROSS-COMPILER (b6ccom) ";

const int SYMTAB_LIMIT = 075500;
// The most formals one routine may have.  Like cases.pairs and declOps this
// is a fixed scratch bound, not a heap chain: the names are only needed
// between reading the list and making the formals just after the scope mark.
// To lift it entirely, give SigRec a pname field: makeFormals would take the
// name from the signature and formalNames would go away, bucket included,
// since addToHashTab derives one from the name.  That costs a word per formal
// of permanent heap, about 106 on a self-compile, which is roughly half of
// what making the formals transient bought in the first place.  The whole
// change is written out above makeFormals.
const int MAXFORMALS = 16;
const int OBJBUF_SIZE = 8192;    // initially 1024
// The bucket of a name in the hash tables.
static int64_t bucketOf(int64_t id)
{
    return (id ^ id >> 12 ^ id >> 24 ^ id >> 35) & 0177;
} /* bucketOf */

const int MAXLIT = 256;         // of one routine; a power of two
const int FIXEDLITS = 5;

const int64_t
    fnABS = 0, fnSIZEOF = 1, fnOFFSETOF = 2, fnMALLOC = 3,
    fnABSI = 4;

const int64_t
    errBooleanNeeded = 0,
    errIdentAlreadyDefined = 2,
    errNoIdent = 3,
    errNotAType = 4,
    errNoConstant = 6,
    errConstOfOtherTypeNeeded = 7,
    errArrayResult = 9,
    errNotDefined = 11,
    errBadSymbol = 12,
    errNeedOtherTypesOfOperands = 21,
    errWrongVarTypeBefore = 22,
    errUsingVarAfterIndexingPackedArray = 28,
    errTooManyArguments = 38,
    errNoCommaOrParenOrTooFewArgs = 41,
    errNumberTooLarge = 43,
    errVarTooComplex = 48,
    errEOFEncountered = 52,
    errFirstDigitInCharLiteralGreaterThan3 = 60;

const int64_t
    precNone = -2,   precComma = -1,  precAssign = 0,
    precCond = 1,    precOr = 2,     precAnd = 3,
    precBitOr = 4,   precBitXor = 5, precBitAnd = 6,
    precEq = 7,      precRel = 8,    precShift = 9,
    precAdd = 10,    precMul = 11;

// A branch reads the omega left by the last instruction that set it, so the
// load feeding one must survive form1Insn's load-after-store elision.  The
// mode bit rides on the OneInsn, and genOneOp turns it into insnNoElide on
// the buffered word, which is where it has to live: the buffer is reordered
// before it is flushed, so a remembered index would not keep.  insnNoElide is
// bit 27 -- above every macro encoding (the largest is 3*macro + 4096) and
// clear of the masks the flush loop applies.
const int64_t
    macro = 0100000000,
    strSym = 073777,              /* a string's label: .Ls<k> */
    routSym = 073776,             /* a routine's label: .Lr<n> */
    mdNoElide = 8,
    insnNoElide = 8 * macro,      /* bit 27 */
    mcJUMP = 2,
    // VZM, or V1M, to a label: offset/4096 is 2*reg, plus 1 for V1M, and
    // offset%4096 the label.
    mcREGJUMP = 23,
    mcPOP = 4,
    mcPUSH = 5,
    mcMULTI = 7,
    mcADDSTK2REG = 8,
    mcADDACC2REG = 9,
    /* Adjacent, and in this order: genEntry picks between them with
       'mcACC2ADDR - needPush', argument 1 being on the stack or not. */
    mcSTK2ADDR = 10,
    mcACC2ADDR = 11,
    mcMALLOC = 12,
    mcMINEL = 15,           // unused: minel() is __besm6_anx(x, 0) - 1
    mcPOP2ADDR = 19,
    mcCOND2INT = 20,
    mcPCKSTORE = 22;

const int64_t
    ASN64 = 0360100,
    /* Words of the literal table, tagged I8: such an operand is printed as
       `#value'.  fixedLits[] below is the same list. */
    ZERO =      040000000,
    E1 =        040000001,
    INTEXP =    040000002,      /* also the mark of a pointer to byte 0 */
    ALLONES =   040000003,
    MSB =       040000004,      /* also the mark of a pointer to byte 5 */
    /* ...and not one: the 0 of a 0, 1 pair that UTC can step along. */
    BOOLPAIR =  040003776,

    KATX =      0000000,
    KXTS =      0030000,
    KADD =      0040000,
    KSUB =      0050000,
    KRSUB =     0060000,
    KAMX =      0070000,
    KXTA =      0100000,
    KAAX =      0110000,
    KAEX =      0120000,
    KARX =      0130000,
    KAVX =      0140000,
    KAOX =      0150000,
    KDIV =      0160000,
    KMUL =      0170000,
    KAPX =      0200000,
    KAUX =      0210000,
    KACX =      0220000,
    KANX =      0230000,
    KYTA =      0310000,
//  KASN =      0360000,
    KNTR =      0370000,
    KATI =      0400000,
    KSTI =      0410000,
    KITA =      0420000,
    KITS =      0430000,
    KMTJ =      0440000,
    KMADDJ =    0450000,
    KE74 =      0740000,
    KUTC =      02200000,
    KWTC =      02300000,
    KVTM =      02400000,
    KUTM =      02500000,
//  KUZA =      02600000,
//  KU1A =      02700000,
    KUJ =       03000000,
    KVJM =      03100000,
    KVZM =      03400000,
    KV1M =      03500000,
    KVLM =      03700000,

    I1 =        04000000,       /* the module's data */
    I8 =        040000000,      /* not a register: the mark of a literal */
    I9 =        044000000,      /* temp register */
    I10 =       050000000,      /* temp register */
    I11 =       054000000,      /* temp register */
    I12 =       060000000,      /* temp register */
    I13 =       064000000,      /* link register */
    I14 =       070000000,      /* temp register */
    SP =        074000000;      /* stack pointer, reg 15 */

const int64_t
    maxLineLen = 130,
    lookDef = 0,
    lookUse = 1,
    lookField = 3,
    BACKSLASH = '\\';

enum Symbol {
/*0B*/  IDENT,      INTCONST,   REALCONST,  CHARCONST,
        STRINGSY,   LPAREN,     LBRACK,     EXPROP,
/*10B*/ RPAREN,     RBRACK,     COMMA,      SEMICOLON,
        PERIOD,     ARROW,      COLON,      BECOMES,
/*20B*/ BEGINSY,    ENDSY,      TYPESY,     CONSTSY,
        TYPEDEFSY,  ENUMSY,     LSBSY,   STRUCTSY,
/*30B*/ IFSY,       SWITCHSY,   WHILESY,    FORSY,
        GOTOSY,     ELSESY,     DOSY,       EXTERNSY,
/*40B*/ BREAKSY,    CONTSY,     CASESY,     DEFAULTSY,
        UNIONSY,    RETURNSY,   STATICSY,   ELLIPSIS,
        NOSY,       STASSERTSY
};

enum IdClass {
        TYPEID,     ENUMID,     ROUTINEID,  VARID,
        FIELDID,    REGID,      STATICID
};

enum Insn {
/*000*/ ATX,   STX,   OP2,   XTS,   ADD,   SUB,   RSUB,  AMX,
/*010*/ XTA,   AAX,   AEX,   ARX,   AVX,   AOX,   ADIVX, AMULX,
/*020*/ APX,   AUX,   ACX,   ANX,   EADD,  ESUB,  ASX,   XTR,
/*030*/ RTE,   YTA,   OP32,  OP33,  EADDI, ESUBI, ASN,   NTR,
/*040*/ ATI,   STI,   ITA,   ITS,   MTJ,   MADDJ, ELFUN,
/*047*/ UTC,   WTC,   VTM,   UTM,   UZA,   U1A,   UJ,    VJM
};


/* The order carries meaning, in four places:
   -- every operator with a real and an integer flavour is immediately followed
      by its integer twin (MUL/IMULOP, RDIVOP/IDIVOP, PLUSOP/INTPLUS,
      MINUSOP/INTMINUS), so bldArithOp reaches the integer one by adding
      'oper != IMODOP': one step along, and none for '%', which has no real
      flavour to be distinguished from and so is already the integer one;
   -- NEOP..LEOP run contiguously in that order: genComparison indexes them as
      curOP-NEOP, and takes the odd ones for the negated sense;
   -- SHLEFT is 0, and SHLEFT..SETOR, GETELT..ALNUM and TOREAL..BITNEGOP are
      each contiguous, being written as ranges.  GETELT..ALNUM is the set whose
      value reaches the accumulator through a *load*, so omega already means
      "is it zero" and formOperator(BRANCH) needs no AEX to set it.  RMWASSIGN
      is deliberately below GETELT and not in it: it stores after arithmetic,
      leaving the additive omega, which is a sign test;
   -- GETELT sits above every binary operator and DEREF above every lvalue one,
      which formOperator tests with '<';
   -- COMMAOP is in none of those ranges and in no operator-indexed table:
      opPrec stops at ALTERN and opToInsn/opFlags at STKLVAL, and genFullExpr
      answers it before reaching either.  NOOP stays last, being the "no
      operator" the character table is filled with.  These are the 48 an
      operator may have: a set literal is one word, so a 49th would fall out
      of 'has([...], op)'. */
enum Operator {
    SHLEFT,     SHRIGHT,
    SETAND,     SETXOR,     SETOR,
    MUL,        IMULOP,     RDIVOP,     IDIVOP,     IMODOP,
    PLUSOP,     INTPLUS,    MINUSOP,    INTMINUS,   ANDOP,
    OROP,       NEOP,       EQOP,       LTOP,       GEOP,
    GTOP,       LEOP,       CONDOP,     ALTERN,
    INCROP,     DECROP,     ASSIGNOP,   RMWASSIGN,
    GETELT,     GETVAR,     GETENUM,    GETFIELD,   DEREF,
    STKLVAL,    INDCALL,    PROCADDR,   ALNUM,
    TOREAL,     TOINT,      TONAME,     NOTOP,      INEGOP,
    RNEGOP,     BITNEGOP,   STANDPROC,  ADDROF,     COMMAOP,
    NOOP
};

static_assert(IMULOP == MUL + 1 and IDIVOP == RDIVOP + 1 and
              INTPLUS == PLUSOP + 1 and INTMINUS == MINUSOP + 1,
              "bldArithOp steps by one, so every arithmetic operator's integer "
              "twin has to come immediately after it in the enum");

enum OpGen {
    gen0,  STORE, LOAD,  FORMOP,  SETREG,
    DOIT,  SETREG12,  BRANCH
};

// Flags for ops that can potentially be optimized if one operand is a constant
enum OpFlg {
    opfCOMM, opfHELP, opfAND, opfOR, opfDIV, opfMOD, opfSHIFT,
    opfMULMSK, opfASSN
};

enum Kind {
    kindVoid, kindReal, kindScalar, kindPtr,
    kindArray, kindStruct,
    kindRoutine
};

// BESM-6 words are 48-bit sets/bitmaps.  work.p2c models these as plain int
// with C bitwise ops (|, &, ^, & ~); base.cc does the same -- there is no
// Bitset type and no Word.m.  Bit 0 is the MSB (position 47).  Bits()/BitRange()
// build masks; has()/subset() test them (P2C's `bit in set` and `a <= b` have
// no direct C++ spelling); shl48() keeps shifts inside 48 bits.
static const int64_t MASK48 = (1L<<48)-1;
static const int64_t INT41_MASK = 0x1FFFFFFFFFFL;

inline int64_t Bits() { return 0; }
inline int64_t Bits(int64_t bit) { return (1L << (47-bit)) & MASK48; }
inline int64_t Bits(int64_t b1, int64_t b2) { return Bits(b1) | Bits(b2); }
inline int64_t Bits(int64_t b1, int64_t b2, int64_t b3) { return Bits(b1)|Bits(b2)|Bits(b3); }
inline int64_t Bits(int64_t b1, int64_t b2, int64_t b3, int64_t b4) { return Bits(b1,b2)|Bits(b3,b4); }
inline int64_t BitRange(int64_t b1, int64_t b2) {
    int64_t r = 0;
    for (; b1 <= b2; ++b1) r |= Bits(b1);
    return r;
}
inline bool has(int64_t s, int64_t b) { return b < 48 && ((s >> (47-b)) & 1); }
inline bool subset(int64_t a, int64_t b) { return (a & ~b) == 0; }
inline int64_t shl48(int64_t a, int x) { return (a << x) & MASK48; }
inline int64_t shr48(int64_t a, int x) { return (a >> x) & MASK48; }

typedef int64_t SetOfSYs; // set of ident .. selectsy;

struct Integer {
    int64_t val = 0;
    int64_t operator=(int64_t i);
    operator int64_t() const {
        int64_t v = val & 0x1FFFFFFFFFFL;
        if (v & (1L << 40))
            v -= (1L << 41);
        return v;
    }
};

int64_t Integer::operator=(int64_t i)
{
    val = i & 0x1FFFFFFFFFFL;
    return i;
}

struct Real {
    int64_t mantissa:41;
    unsigned exponent:7;
    void operator=(int64_t i) {
        mantissa = i  & ((1L<<48)-1); exponent = 104;
        if (mantissa == 0)
            exponent = 0;
        else
            while ((mantissa >> 39) == 0 || (mantissa >> 39) == -1) { exponent--; mantissa <<= 1; }
    }
    void operator=(Integer i) { (*this) = int64_t(i); }
    operator double() const {
        return ldexp(mantissa, exponent-104);
    }
    std::string print() const;
    void operator=(double d) {
        int exp;
        double mant = frexp(d, &exp);
        mantissa = ldexp(mant, 40);
        exponent = exp + 64;
    }
};

// What the machine does to a pair of reals, bit for bit, since the same
// constants are folded on it: the algorithms of cmd/sim/arithmetic.cpp, with
// normalization and rounding on.
static const int64_t M40 = (1L << 40) - 1;

static bool denormal(int64_t m)
{
    return ((m >> 40) ^ (m >> 41)) & 1;
}

static Real realNorm(int64_t m, int exp, int64_t mr, bool round)
{
    Real r;
    int64_t rr = 0;

    if (((m >> 39) & 3) == 0 or ((m >> 39) & 3) == 3) {
        // m:mr is one number of 81 bits; move it left until it is normal.
        __int128 all = (__int128)m * ((__int128)1 << 40) + mr;
        int cnt = 0;
        if (all == 0) {
            r.mantissa = 0;
            r.exponent = 0;
            return r;
        }
        while ((((int64_t)(all >> 79)) & 3) == 0 or (((int64_t)(all >> 79)) & 3) == 3) {
            all = all * 2;
            ++cnt;
        }
        m = (int64_t)(all >> 40);
        rr = cnt >= 40 ? mr : cnt ? mr >> (40 - cnt) : 0;
        exp -= cnt;
    }
    if (rr)
        round = false;
    if (exp < 0) {
        r.mantissa = 0;
        r.exponent = 0;
        return r;
    }
    if (round)
        m |= 1;
    r.mantissa = m;
    r.exponent = exp;
    return r;
}

static Real realAdd(int64_t m1, int e1, int64_t m2, int e2)
{
    int64_t mr = 0;
    bool round = false;

    if (e1 > e2) {
        std::swap(m1, m2);
        std::swap(e1, e2);
    }
    int diff = e2 - e1;         // the first is the one to shift
    if (diff > 80) {
        round = m1 != 0;
        mr = m1 < 0 ? M40 : 0;
        m1 = m1 < 0 ? -1 : 0;
    } else if (diff) {
        __int128 all = ((__int128)m1 * ((__int128)1 << 40)) >> diff;
        mr = (int64_t)all & M40;
        round = diff <= 40 ? mr != 0 : m1 != 0;
        m1 = (int64_t)(all >> 40);
    }
    int64_t m = m1 + m2;
    if (denormal(m)) {
        round |= m & 1;
        mr = mr >> 1 | (m & 1) << 39;
        m >>= 1;
        ++e2;
    }
    return realNorm(m, e2, mr, round);
}

Real operator+(const Real &a, const Real &b)
{
    return realAdd(a.mantissa, a.exponent, b.mantissa, b.exponent);
}

Real operator-(const Real &a, const Real &b)
{
    return realAdd(a.mantissa, a.exponent, -(int64_t)b.mantissa, b.exponent);
}

Real operator-(const Real &a)
{
    int64_t m = -(int64_t)a.mantissa;
    int exp = a.exponent;

    if (denormal(m)) {
        m >>= 1;
        ++exp;
    }
    return realNorm(m, exp, 0, false);
}

Real operator*(const Real &a, const Real &b)
{
    __int128 all = (__int128)a.mantissa * b.mantissa;
    int64_t m = (int64_t)(all >> 40), mr = (int64_t)all & M40;
    int exp = a.exponent + b.exponent - 64;

    if (all == 0) {
        m = exp = 0;
    } else if (denormal(m)) {
        m >>= 1;
        ++exp;
    }
    return realNorm(m, exp, mr, mr != 0);
}

Real operator/(const Real &a, const Real &b)
{
    int64_t n = a.mantissa, d = b.mantissa, quot = 0;
    int en = a.exponent, ed = b.exponent;

    if (d == 1L << 39)
        return realNorm(n, en - ed + 64 + 1, 0, false);
    n *= 2;
    d *= 2;
    if (llabs(n) >= llabs(d)) {
        n >>= 1;
        ++en;
    }
    for (int64_t bit = 1L << 39; bit and n; bit >>= 1) {
        if (llabs(n) < 1L << 39)
            n *= 2;
        else if ((n > 0) == (d > 0)) {
            quot += bit;
            n = n * 2 - d;
        } else {
            quot -= bit;
            n = n * 2 + d;
        }
    }
    return realNorm(quot, en - ed + 64, 0, false);
}

// A small integer, which is exact.
static Real mkReal(int64_t i)
{
    Real r;
    r = i;
    return r;
}

std::string Real::print() const
{
    std::ostringstream ostr;
    ostr << double(*this);
    return ostr.str();
}

int64_t heap[32768];
// The IR (see "The intermediate representation"): which pass this is.
static int irPass;                  // 0: one pass; 1: writes the IR; 2: reads it
int64_t heapBase = 100, heapLimit = 074000;
int64_t avail = 100, maxHeap;
// The source line being read when the arena reached maxHeap, for -V.
int64_t maxHeapLine;
extern int64_t lineCnt;
/* The top of the heap, moved down to reserve a region whose lifetime is a
   statement's, not an arena mark's.  settop() publishes it to the allocator,
   so besm6_alloc_words' own limit test keeps allocation out of those words. */

void * besm6_alloc_words(size_t words)
{
    if (words > size_t(heapLimit - avail)) {
        fprintf(stderr, "Out of memory: avail = %ld, wants %lu words\n",
                avail, words);
        throw std::bad_alloc();
    }
    int64_t * result = heap + avail;
    avail += words;
    return result;
}

void * besm6_alloc(size_t bytes)
{
    return besm6_alloc_words((bytes + sizeof(int64_t) - 1) /
                             sizeof(int64_t));
}

template<class T> T * besm6_alloc_record(size_t bytes)
{
    assert(bytes % sizeof(int64_t) == 0);
    void * result = besm6_alloc(bytes);
    memset(result, 0, bytes);
    return reinterpret_cast<T*>(result);
}

// Dynamic allocation in the compiler expects that the pointer can be represented as
// a 15-bit word offset into the memory pool. Deallocation is never used explicitly;
// instead, the heap high watermark is saved at the start of a scope and rolled down
// at its end.
struct BESM6Obj {
    void * operator new(size_t s) {
        return besm6_alloc(s);
    }

    // No-op: arena objects are never freed. Must be defined (not just
    // declared) because g++ 15 emits a call from ctor exception cleanup.
    void operator delete(void *) { }
};

template<class T> void setup(T * &p)
{
    p = reinterpret_cast<T*>(heap + avail);
}

template<typename T> void succ(T & v)
{
    v = (T)(int(v)+1);
}

/* The runtime keeps the complement of the LAST USABLE word, while heapLimit
   here is one past it, so the two conversions carry the difference and both
   compilers can speak of the top as the last word malloc may return. */
int64_t heaptop()
{
    return heapLimit - 1;
}

void settop(int64_t top)
{
    heapLimit = top + 1;
}

/* talloc(n) - n words off the top of the heap, the mirror of libc/talloc.madlen.
   The block is [top-n+1, top] and the limit drops below it, so the arena's own
   test keeps allocation out of it.  Meeting the arena means the heap is full,
   which is C/NW's diagnostic and its wording. */
int64_t talloc(int64_t words)
{
    int64_t newtop = heaptop() - words;
    if (newtop <= avail) {
        printf(" NO GLOBAL MEMORY\n");
        exit(1);
    }
    settop(newtop);
    return newtop + 1;
}

void rollup(void * p)
{
    if (p < heap + heapBase || p > heap + avail) {
        fprintf(stderr, "Cannot rollup from %p to %p\n", (void*)(heap + avail), p);
        exit(1);
    }
    if (maxHeap < avail) {
        maxHeap = avail;
        maxHeapLine = lineCnt;
    }
    avail = reinterpret_cast<int64_t*>(p) - heap;
    if (heap + avail != p) {
        fprintf(stderr, "Cannot rollup to unaligned pointer %p\n", p);
        exit(1);
    }
}

// NULL is zero, and arena index 0 is never handed out (allocation starts at
// heapBase), so ptr(0) is exactly NULL.
void * ptr(int64_t x)
{
    if (x == 0) return NULL;
    if (x < 0 || x >= avail) {
        fprintf(stderr, "Cannot convert %ld to a pointer, avail = %ld\n", x, avail);
        exit(1);
    }
    return heap + x;
}

int64_t ord(void * p)
{
    int64_t ret = reinterpret_cast<int64_t>(p);
    if (p == NULL) return 0;
    if (ret < avail || ret <= 100) return ret;
    // The exact heap top is a valid mark (cf. rollup): ord(heap+avail) = avail.
    if (p < heap || p > heap + avail) {
        fprintf(stderr, "Invalid pointer to integer conversion, %p is outside of valid heap range %p-%p\n",
                p, (void*)heap, (void*)(heap + avail));
        exit(1);
    }
    if (heap + (reinterpret_cast<int64_t*>(p) - heap) != p) {
        fprintf(stderr, "Unaligned pointer to integer conversion: %p\n", p);
        exit(1);
    }
    return reinterpret_cast<int64_t*>(p) - heap;
}

typedef struct Expr * ExprPtr;
typedef struct Types * TypesPtr;
typedef struct IdentRec * IdentRecPtr;
typedef struct SigRec * SigPtr;

// Compact type descriptor: one 48-bit word holding both the (arena-index)
// pointer to the Types record and the pointee's metadata, mirroring
// The `pckrep` packed record, s6 right-to-left packing:
//   rep:15  bits:6  pk:3  psize:15  pad:8   (47 bits used)
// An ordinary one-word pointer type (*T) is encoded entirely in the word,
// with no Types record allocated. g++ allocates bitfields from the LSB,
// which reproduces the right-to-left field order.
struct PckRep {
    uint64_t rep   : 15;   // arena word-index of the Types record (0 = nil)
    uint64_t bits  : 6;
    uint64_t pk    : 3;    // Kind
    uint64_t psize : 15;
    uint64_t pad   : 8;    // packed-array element width, or pointer metadata
};

struct TPtr {
    // Aggregate (no user ctor: it must live in anonymous union arms).
    // TPtr() as an expression still value-initializes to all-zero.
    // The whole-word view gives exact initialization/copy/comparison, while
    // the LSB rep field matches the address bits used by BESM-6 indirection.
    union {
        int64_t word;      // whole-word view; only the low 48 bits matter
        PckRep p;
    };
    bool operator==(const TPtr & x) const { return word == x.word; }
    bool operator!=(const TPtr & x) const { return word != x.word; }
    // For `typ == NULL` sites: tests the record-pointer part.
    bool operator==(const void * q) const;
    bool operator!=(const void * q) const;
    Types * rep() const;   // deref the arena pointer part (defined after Types)
    void setRep(TypesPtr t);
};

struct Alfa {
    uint64_t val:48;
    unsigned char operator[](int64_t i) const { return (val >> (48-8*i)) & 0xFF; }
    void put(int64_t i, unsigned char c) {
        c ^= (*this)[i];
        val = (val ^ (uint64_t(c) << (48-8*i))) & 0xFFFFFFFFFFFFL;
    }
    std::string print() const;
};

std::string Alfa::print() const
{
    std::string ret;
    for (int i = 1; i <= 6; ++i)
        ret += (*this)[i];
    return ret;
}

// Host-native equivalents of the runtime's pck/packt externals -- work.p2c
// calls the real ones; base.cc, running on the host rather than under the
// BESM-6 emulator, reimplements what they do instead of linking against them.
int64_t pck(unsigned char *p)
{
    int64_t w = 0;
    for (int i = 0; i < 6; ++i)
        w = (w << 8) | p[i];
    return w;
}

void packt(unsigned char *src, int64_t *dst, int64_t count)
{
    for (int64_t i = 0; i < count / 8; ++i) {
        int64_t w = 0;
        for (int j = 0; j < 8; ++j)
            w = (w << 6) | (src[8*i + j] & 077);
        dst[i] = w;
    }
}

struct Word {
    union {
        int64_t ii;
        Real r;
        bool b;
        Alfa a;
        TPtr typ;
    };
    // Zero at construction: bits 48-63 have no BESM-6 counterpart, and
    // bitfield writes through .ii/.a/.r never touch them. Without this,
    // stack-allocated Words carry ASLR-dependent garbage into 64-bit .ii
    // reads, making symtab/FCST dedup (and thus output) nondeterministic.
    Word() : ii(0) {}
    bool operator==(const Word & x) const;
    bool operator!=(const Word & x) const;
    std::string pt() const;

};

bool Word::operator==(const Word &x) const { return ii == x.ii; }
bool Word::operator!=(const Word &x) const { return !(*this == x); }

typedef struct OneInsn * OneInsnPtr;

struct OneInsn : public BESM6Obj {
    OneInsnPtr next;
    int64_t mode, code, offset;
};

/* Interned derived-type descriptors (arrays, int:N scalars): a chain of
 * nodes so identical types share one heap record.  Nodes above a rolled-up
 * arena mark are dropped by myrollup. */
struct InternRec : public BESM6Obj {
    TPtr ityp;
    InternRec * inext;
};

enum ilmode { ilCONST, ilLVAL, ilRVAL, ilCOND };
enum state {stWORD, stSLICE, stPACKED};

struct InsnList : public BESM6Obj {
    OneInsnPtr tail, head;
    TPtr typ;
    int64_t regsused;
    ilmode ilm;
    Word payload;
    int64_t disp;
    int64_t addrmd;
    state st;
    int64_t width, shift;
};

typedef InsnList * InsnListPtr;

// The type descriptor record proper: kind-specific payload ONLY — size,
// bits, and kind live in the compact TPtr word that references this record
// (the `types` variant record, under the compact-pointer layout).
struct Types : public BESM6Obj {
    void * operator new(size_t) = delete;

    union {
        struct {                       // kindArray
            TPtr base;
            int64_t perword, asize;
            int64_t szArray;
        };
        struct {                       // kindScalar
            IdentRecPtr enums;
            int64_t numen, start;
            int64_t szScalar;
        };
        struct {                       // kindPtr
            TPtr sbase;
            int64_t szPtr;
        };
        struct {                       // kindStruct
            TPtr variants;
            IdentRecPtr fields;
            int64_t flag, lsbord;      // booleans
            int64_t szStruct;
        };
        struct {                       // unused (work.p2c has no such kind)
            TPtr first, next, alt;
            int64_t szCases;
        };
        struct {                       // kindRoutine
            TPtr rresult;
            SigPtr rparams;
            int64_t rflags;
            int64_t szRtype;
        };
    };

    std::string p() const { return "type"; } // details live in TPtr
};

inline Types * TPtr::rep() const
{
    return p.rep == 0 ? nullptr : reinterpret_cast<Types*>(heap + p.rep);
}

inline void TPtr::setRep(TypesPtr t)
{
    p.rep = ord(t);
}

inline bool TPtr::operator==(const void * q) const { return rep() == q; }
inline bool TPtr::operator!=(const void * q) const { return rep() != q; }

// A routine's signature: the permanent record of its parameters.  The
// formals' own identrecs live only as long as the body that names them, so
// everything a later call site or a definition needs is here -- the class,
// the type, and the frame slot the formal occupies.  pclass is three bits
// and poffset a frame offset, so the two share a word and the record stays
// three, mirroring work.p2c's sigrec.
struct SigRec : public BESM6Obj {
    union {
        int64_t s1word;
        struct {
            uint64_t pclass  : 3;
            int64_t  poffset : 24;
        };
    } s1;
    TPtr ptyp;
    SigPtr next;
    SigRec() : s1{0}, ptyp(), next(nullptr) { s1.pclass = TYPEID; }
};

typedef char charmap[128];
typedef char textmap[128];

typedef int64_t Entries[43]; // [1..42]

struct Expr : public BESM6Obj {
    Word vt;                    // the expression's type (a TPtr in a Word)
    Operator op;
    union {
        Word lit{};             // NOOP arm: literal value
        ExprPtr expr1;
        TPtr typ1;
        IdentRecPtr id1;
        int64_t num1;
    };
    union {
        Word lit2{};
        ExprPtr expr2;
        TPtr typ2;
        IdentRecPtr id2;
        int64_t num2;
    };
    std::string p();
};

void p(ExprPtr e) {
    fprintf(stderr, "%s\n", e->p().c_str());
}

struct KeyWord : public BESM6Obj {
    KeyWord * next;
    Word w;
    Symbol sym;
    // A TYPESY keyword (int, char, float, void) carries its type;
    // every other keyword carries the character class of its first symbol.
    union {
        Operator op;
        TPtr typ;
    };
    KeyWord() : next(nullptr), w(), sym(NOSY) { op = NOOP; }
};

struct StrLabel : public BESM6Obj {
    StrLabel * next;
    Word ident;
    int64_t target;
};

/* One label of a switch: the value it matches and the code offset it enters
   at.  The labels of one switch hang off curSwitch.allClauses in value order. */
struct CaseChain : public BESM6Obj {
    CaseChain * next;
    Word value;
    int64_t offset;
};
typedef CaseChain * CaseChainPtr;

/* The switch being parsed: its labels in value order, the type they all have
   to share, whether a default has been seen and the offset it enters at, and
   whether every arm so far left the arithmetic mode alone.  One assignment
   saves the lot, which is what lets a switch nested in an arm of another keep
   its own. */
// The switch being parsed, as the parser checks it; the code's side is
// CgSwitch's.
struct SwState {
    CaseChainPtr allClauses;
    TPtr firstType;
    bool otherSeen;
};

// A goto label, as the parser checks it; its code offset is the cg routines'.
struct NumLabel : public BESM6Obj {
    Word id;
    int64_t line;
    bool defined;
};

// A name, right-aligned in eight characters: its padding is blanks.
std::string toAscii(int64_t val)
{
    std::string ret;
    bool lead = true;
    for (int i = 42; i >= 0; i -= 6) {
        int64_t c = (val >> i) & 077;
        lead = lead and c == 0 and i > 0;
        ret += lead ? ' ' : textChar(c);
    }
    return ret;
}

struct IdentRec : public BESM6Obj {
    void * operator new(size_t) = delete;

    // Packed into one word, mirroring work.p2c's idpck union: `next` is a
    // 15-bit arena word-index (like TPtr's rep), so it shares the word with
    // offset:24 and cl:3.  offset/cl are plain bitfields (access sites keep
    // `pck.offset`/`pck.cl`); next() converts the index back to a pointer.
    union {
        int64_t pckword;
        struct {
            uint64_t nidx   : 15;   // arena word-index (0 = nil)
            int64_t  offset : 24;
            uint64_t cl     : 3;    // IdClass
        };
    } pck;
    int64_t id;
    TPtr typ;
    // TYPEID, VARID classes end here
    union {
        struct {                // TYPEID: nothing past typ
            int64_t szBase;
        };
        struct {                // ENUMID
            IdentRecPtr list_;
            int64_t value_;
            int64_t szIdent;
        };
        struct {                // FIELDID
            int64_t maybeUnused_;
            TPtr uptype_;
            // A packed field's placement, one word instead of three,
            // mirroring work.p2c's fldpck union.  shift and width both run
            // 0..48, so six bits each; they are read only when pckfield is
            // set, and a fresh record is zero, which is what a 48-bit packed
            // member (whose shift is never assigned) relies on.
            union {
                int64_t fpkword;
                struct {
                    uint64_t pckfield : 1;
                    uint64_t shift    : 6;
                    uint64_t width    : 6;
                };
            } fpk;
            int64_t szField;
        };
        struct {                // ROUTINEID
            int64_t low_;
            int64_t high_;
            // Four small fields in two words, mirroring work.p2c's rtnpck1
            // and rtnpck2.  Both pointers are 15-bit arena word-indices at
            // the bottom of their word (as pck.nidx is), so a dereference
            // costs nothing extra; pos is a symbol-table position and level
            // the frame size the definition inherits from its declaration,
            // 8 or 9.
            union {
                int64_t r1word;
                struct {
                    uint64_t sig : 15;
                    int64_t  pos : 24;
                };
            } r1;
            union {
                int64_t r2word;
                struct {
                    uint64_t preDefLink : 15;
                    int64_t  level      : 9;
                };
            } r2;
            int64_t flags_;
            int64_t szRoutine;
        };
        struct {                // predefined system routine
            int64_t sysnum_;
            int64_t szSys;
        };
    };
    // Hash-chain link, stored as a compact arena index in pck (see above).
    // nidx==0 is both nil and the memset-fresh state (besm6_alloc zero-fills),
    // so a just-allocated record reads NULL.
    IdentRecPtr next() const {
        // heap + index directly (not ptr(), whose bounds check rejects the
        // dangling-but-unused links a native pointer tolerated across rollup).
        return pck.nidx == 0 ? NULL
             : reinterpret_cast<IdentRecPtr>(heap + pck.nidx);
    }
    IdentRecPtr & list() {
        assert(pck.cl != TYPEID);
        return list_;
    }
    int64_t & value() {
        assert(pck.cl != TYPEID);
        return value_;
    }
    int64_t & low() {
        assert(pck.cl == ROUTINEID);
        return low_;
    }
    Word & high() {
        return *reinterpret_cast<Word*>(&high_);
    }
    int64_t & procno() {
        assert(pck.cl == ROUTINEID);
        return low_;
    }
    TPtr & uptype() {
        assert(pck.cl == FIELDID);
        return uptype_;
    }
    // Arena-index accessors, exactly as next() is: 0 reads back as NULL,
    // and heap + index skips ptr()'s bounds check because a link may outlive
    // its record across a rollup.
    SigPtr sig() const {
        return r1.sig == 0 ? NULL
             : reinterpret_cast<SigPtr>(heap + r1.sig);
    }
    void setSig(SigPtr p) { r1.sig = ord(p); }
    IdentRecPtr preDefLink() const {
        return r2.preDefLink == 0 ? NULL
             : reinterpret_cast<IdentRecPtr>(heap + r2.preDefLink);
    }
    void setPreDef(IdentRecPtr p) { r2.preDefLink = ord(p); }
    int64_t & flags() {
        assert(pck.cl == ROUTINEID);
        return flags_;
    }

    std::string p(bool verbose = false) const {
        std::string ret;
        char * strp;
        switch (pck.cl) {
        default: ret = toAscii(id);
            return ret.substr(ret.find_last_of(' ')+1, std::string::npos);
        case ROUTINEID:
            ret = toAscii(id);
            if (verbose) {
                if (0 <= asprintf(&strp, "(routine) procno: %ld value: %ld sig: %ld predef: %ld level: %ld pos: %ld flags: %lx",
                                  low_, value_, (long)r1.sig, (long)r2.preDefLink,
                                  (long)r2.level, (long)r1.pos, flags_)) {
                    ret += strp;
                    free(strp);
                } else perror("asprintf");
            }
        }
        return ret;
    }
};

typedef IdentRecPtr HashArray[128];

struct ExtFileRec : public BESM6Obj {
    int64_t id;
    int64_t offset;
    ExtFileRec * next;
    int64_t location, line;
};

enum numberFormat { decimal, octal, fullword, hex };

// Globals

numberFormat numFormat;
SetOfSYs   bigSkipSet, statEndSys, blockBegSys, statBegSys,
           skipToSet, lvalOpSet;

bool   needsFrame, forValue;

int64_t jumpType, jumpTarget;

Operator charClass;
Symbol   SY;

int64_t savedHalf,
        entryEnd,
        symTabPos,
        entryPtCnt;

// Pointers pinned in index registers by the register declarations of the
// blocks now open, innermost first.
ExprPtr pinList;

int64_t curInsnTemplate,
        linePos,
        prevErrPos,
        errsInLine,
        moduleOffset,
        curFrameRegTemplate,
        curProcNesting,
        // Module-lifetime globals and routine statics share this high-water
        // mark; routine locals continue to use programme::localSize.
        moduleDataSize,
        totalErrors,
        lineCnt,
        eofOverreads,
        bucket,
        strLen,
        strWords,
        heapCallsCnt,
        arithMode;

std::string stmtName;
TPtr symType;                   // the type denoted by the current TYPESY
ExtFileRec * curExternFile;
unsigned char CH;

// A double-quoted string is packed into strBuf rather than laid straight into
// the constant pool: which pool the words belong in is the consumer's to
// decide.  parseLiteral puts them in FCST, an expression needing an address to
// load from; parseInitializer puts them into the initializer stream instead,
// where they cost no pool word and coalesce with the items around them.  The
// longest a string can reach is the 125 characters doCharConst stores, which
// is 21 words.
int64_t strBuf[21];

// Set whenever the string literal just packed into strBuf/strWords was
// t"..." (TEXT, 6 bits/char) rather than plain ISO (8 bits/char): the
// lexer's own textLit is gone by the time parseLiteral and
// parseConstDeclValue run, so this is what they read instead.
bool strIsText;

int64_t objHalfIdx,
        lookup2, lookupMode, condLabCnt,
        prevOpcode,
        errLine;

bool atEOL,
    checkTypes,
    isDefined, readNext,
    errors,
    bailOut;

int verbose;

IdentRecPtr outputFile,
    inputFile,
    hashTravPtr,
    uProcPtr;

ExtFileRec * externFileList;

TPtr fieldOwner;
TPtr voidType, voidPtr;
// Expression-operator table, filled in the initialize section
// (opPrec = precNone:48 ...).
/* File-scope because getPrec and parsePrc both read it.  work.p2c has no
   getPrec and scopes its copy to parsePrc; where base.cc keeps its own tables
   is not part of what it emits, so only the behaviour has to agree. */
int64_t opPrec[64];
TPtr BooleanType;
TPtr IntegerType;
// This machine has one integer but not one multiply: 'unsigned' is a type of
// its own only so that a product of unsigned operands takes the multiply the
// m- mode takes.  Everything else treats the two alike -- typeCheck holds any
// two non-enum scalars compatible -- which is what isIntTyp is for.
TPtr UnsignedType;
TPtr RealType;
TPtr CharType;
TPtr charPtrType, flatMemType;
IdentRecPtr flatMemVar;

TPtr arg1Type, arg2Type;

NumLabel numLabs[20];
int64_t numLabTop;
Word curToken, curVal;
const int64_t extSymMask = 043000000L;
const int64_t halfWord = 077777777L;
const int64_t leftAddr = 077777L << 24;
int64_t curIdent;
int64_t usedRegs, liveRegs, freeRegs, auxRegs;
// The registers of 2..6 that pin a pointer now: live for the pin's whole block.
int64_t pinRegs;

/* M2-M6.  Every C/n entry helper saves all five in the callee's own frame and
   C/E puts them back, so a call hands them over exactly as it found them.  A
   pinned base always lives in this range -- freeRegs is a subrange of it --
   so no call may take one out of liveRegs, whatever the callee's flags say
   about the registers it touches.  An ASSEMBLER external has no entry helper
   to do the saving and is held to the same rule by hand. */
const int64_t calleeSaved = BitRange(2,6);
ExprPtr uVarPtr, curExpr;
InsnList *  insnList;
InternRec * internHead;
int64_t symTabCnt;
Entries entryPtTable;
int64_t indexreg[16];
// The pointer to the wide result of the routine whose formals were made last.
IdentRecPtr sretRec;
// The register formals of the routine last given formals, for programme.
IdentRecPtr regFormals;
// In a formal's value: a variadic routine's, addressed through r6.
const int64_t VARFORMAL = 01000000;
int64_t InsnTemp[48];
// The routine being flushed, [asmRtnStart, asmRtnEnd).  Only its first word gets
// a label; its other words are named .L<start>+N, since b6as's symbol table has
// no room for a label per branch target.  That makes the text's layout a
// contract: it must assemble word for word into what the compiler counted.
int64_t asmRtnStart, asmRtnEnd;
// Which symbol-table entries were named before they were filled in.
int64_t lateSyms[18];
// Words laid in the pool, and in the module's data, -1 while that has none.
int64_t poolCnt, dataPos = -1;

// What b6as calls the instructions, up to three characters in a word: 000-047
// the short ones, then the long ones, 020-037.  The rest are written $NN, @NN.
#define M3(a,b,c) ((a) << 16 | (b) << 8 | (c))
static const int64_t insnNames[56] = {
/*000*/ M3('a','t','x'), M3('s','t','x'), M3('m','o','d'), M3('x','t','s'),
        M3('a','+','x'), M3('a','-','x'), M3('x','-','a'), M3('a','m','x'),
/*010*/ M3('x','t','a'), M3('a','a','x'), M3('a','e','x'), M3('a','r','x'),
        M3('a','v','x'), M3('a','o','x'), M3('a','/','x'), M3('a','*','x'),
/*020*/ M3('a','p','x'), M3('a','u','x'), M3('a','c','x'), M3('a','n','x'),
        M3('e','+','x'), M3('e','-','x'), M3('a','s','x'), M3('x','t','r'),
/*030*/ M3('r','t','e'), M3('y','t','a'), 0, M3('e','x','t'),
        M3('e','+','n'), M3('e','-','n'), M3('a','s','n'), M3('n','t','r'),
/*040*/ M3('a','t','i'), M3('s','t','i'), M3('i','t','a'), M3('i','t','s'),
        M3('m','t','j'), M3('j','+','m'), 0, 0,
/*020*/ 0, 0, M3('u','t','c'), M3('w','t','c'),
        M3('v','t','m'), M3('u','t','m'), M3('u','z','a'), M3('u','1','a'),
/*030*/ M3(0,'u','j'), M3('v','j','m'), 0, 0,
        M3('v','z','m'), M3('v','1','m'), 0, M3('v','l','m')
};

void printAsmHalf(int64_t insn);
void printAsmWord(int64_t word);


int64_t frameRegTemplate = 04000000;

char lineBufBase[132]; // array [1..130] of char;
int64_t errMapBase[10];
/* File-scope because initTables fills it with a loop, which inside inSymbol
   would need a one-time guard in the hottest routine in the lexer.  work.p2c
   holds the same table as a static of inSymbol; as with opPrec, base.cc's own
   storage is not part of what it emits. */
Operator chrClassTabBase[256]; // array ['_000'..'_177'] of Operator;
KeyWord * KeyWordHashTabBase[128]; // array [0..127] of @KeyWord;
Symbol charSymTabBase[256]; // array ['_000'..'_177'] of Symbol;
IdentRecPtr symHash[128]; // array [0..127] of IdentRecPtr;
IdentRecPtr fieldHash[128]; //array [0..127] of IdentRecPtr;
const int HELPERS = 46;
extern int64_t helperNames[HELPERS];

// Zero-based backing storage; symTabPos and stored references remain BESM
// symbol-table addresses starting at 074000.
int64_t symTab[SYMTAB_LIMIT - 074000 + 1];
// Word 0 is unused; even half indices are left instructions and odd are right.
int64_t objBuffer[OBJBUF_SIZE+1];

static bool usesBoolPair;
/* The literals of the routine being compiled, by which its instructions name
   them: fixedLits[] and then a hash table, emptied with the code buffer.  No
   word of it is zero but the first and the free ones. */
int64_t literals[MAXLIT];

// A name as b6as spells it, from the word it is right-aligned in.
void putName(int64_t val)
{
    int64_t i = 42;
    while (i > 0 && ((val >> i) & 077) == 0)
        i -= 6;
    for (; i >= 0; i -= 6)
        putc(textChar((val >> i) & 077), asmOut);
} /* putName */

void putOffset(int64_t off)
{
    off = off & 077777;
    if (off >= 040000)
        fprintf(asmOut, "-%ld", 0100000L - (long)off);
    else if (off)
        fprintf(asmOut, "+%ld", (long)off);
} /* putOffset */

// A code address as an offset from the routine being flushed.  Any other
// routine will do for a reference as well, the layout being fixed.
void putCode(int64_t addr)
{
    fprintf(asmOut, " .L%lo", (unsigned long)asmRtnStart);
    putOffset(addr - asmRtnStart);
} /* putCode */

// An absolute address, as b6as takes it: decimal, and negative when it lies in
// the top part, which is the only spelling a short instruction accepts there.
void putAbs(int64_t addr)
{
    if (addr >= 040000)
        addr = addr - 0100000;
    if (addr)
        fprintf(asmOut, " %ld", (long)addr);
} /* putAbs */

// The name of a symbol-table entry that is an external's.
void putExtern(int64_t addr)
{
    int64_t entry = symTab[addr - 074000];

    putc(' ', asmOut);
    putName(entry & 020000000 ? symTab[addr + 1 - 074000] : entry >> 24 & halfWord);
} /* putExtern */

// What a symbol-table reference stands for: one of the two blocks, an external,
// a code address, a symbol and an offset, or a number.  An entry still empty
// belongs to a routine or a label yet to be defined: finalize() equates its
// name.
void putSymRef(int64_t addr)
{
    int64_t entry, kind;

    entry = symTab[addr - 074000];
    kind = (entry & halfWord) >> 18;
    if (addr == 074001)
        fprintf(asmOut, " .Lpool");
    else if (addr == 074003)
        fprintf(asmOut, " .Lglob");
    else if ((kind & ~024) == 043)          /* 043, 047, and with a long name */
        putExtern(addr);
    else if (entry == 0 || addr == 074002) {
        fprintf(asmOut, " .S%lo", (unsigned long)addr);
        addr = addr - 074000;
        lateSyms[addr / 48] = lateSyms[addr / 48] | Bits(addr % 48);
    } else if (kind == 041)
        putCode(040000 + (entry & 077777));
    else if (kind == 0) {
        /* The symbol is in 12 bits, as in a short address. */
        if ((entry >> 24 & 07777) + 070000 == strSym)
            fprintf(asmOut, " .Ls%ld", (long)(entry & 077777));
        else if ((entry >> 24 & 07777) + 070000 == routSym)
            fprintf(asmOut, " .Lr%ld", (long)(entry & 077777));
        else {
            putSymRef((entry >> 24 & 07777) + 070000);
            putOffset(entry);
        }
    } else
        putAbs(entry & 077777);
} /* putSymRef */

// A data word holding an address: a symbol-table entry or a string's label,
// and the rest of the word.
void putAddrWord(int64_t slot, int64_t str, int64_t rest)
{
    fprintf(asmOut, "    .word");
    if (str)
        fprintf(asmOut, " .Ls%ld", (long)str);
    else
        putSymRef(slot);
    rest &= MASK48;
    if (rest)
        fprintf(asmOut, "+0%lo", (unsigned long)rest);
    putc('\n', asmOut);
} /* putAddrWord */

// Print one half-word.  Every instruction keeps its base register; only the
// address is rendered.  In the Dubna object a short address from 04000 up, and
// a long one from 074000 up, names a symbol-table entry -- there is no such
// thing as a negative address.
void printAsmHalf(int64_t insn)
{
    int64_t m, addr, op, name;

    insn = insn & halfWord;
    m = insn >> 20;
    if (insn & 02000000) {
        addr = insn & 077777;
        op = insn >> 15 & 037;
        name = insnNames[op + 030];
    } else {
        addr = insn & 07777;
        op = insn >> 12 & 077;
        name = op < 050 ? insnNames[op] : 0;
    }
    if (m and (insn & 02000000 or m != 8))
        fprintf(asmOut, "%3ld ", (long)m);
    else
        fprintf(asmOut, "    ");
    if (name == 0)
        fprintf(asmOut, insn & 02000000 ? "@%02lo" : "$%02lo", (unsigned long)op);
    else {
        if (name >> 16)
            putc(name >> 16, asmOut);
        putc(name >> 8 & 0377, asmOut);
        putc(name & 0377, asmOut);
    }
    if (not (insn & 02000000)) {
        if (m == 8) {
            if (addr >= (BOOLPAIR & 07777)) {
                usesBoolPair = true;
                fprintf(asmOut, addr & 1 ? " .Lbool+1" : " .Lbool");
            } else
                fprintf(asmOut, " #0%lo", (unsigned long)literals[addr]);
            putc('\n', asmOut);
            return;
        }
        if (addr >= 04000)
            addr = addr + 070000;
    }
    if (addr >= 074000)
        putSymRef(addr);
    else if (addr < 040000 or addr >= 070000)
        putAbs(addr);
    else if ((asmRtnStart <= addr and addr < asmRtnEnd) or
             (m == 14 and (insn & 03700000) == KUJ))
        /* An indexed jump's address is a case table less its lowest label, and
           need not be in the routine at all. */
        putCode(addr);
    else
        fprintf(asmOut, " .L%lo", (unsigned long)addr);     /* a routine */
    putc('\n', asmOut);
} /* printAsmHalf */

void printAsmWord(int64_t word)
{
    int64_t left = word >> 24 & halfWord;

    printAsmHalf(left);
    /* b6as fills the right half itself after a call and an extracode, and a
       filler printed here would land in the next word. */
    if ((word & halfWord) == KUTC and
        ((left & 03700000) == KVJM or
         ((left & 02000000) == 0 and (left & 01777777) >= 0500000)))
        return;
    printAsmHalf(word & halfWord);
} /* printAsmWord */

std::string Expr::p()
{
    static const char * opName[] = {
        "SHLEFT","SHRIGHT","SETAND","SETXOR","SETOR","MUL","IMULOP","RDIVOP",
        "IDIVOP","IMODOP","PLUSOP","INTPLUS","MINUSOP","INTMINUS","ANDOP",
        "OROP","NEOP","EQOP","LTOP","GEOP","GTOP","LEOP","CONDOP",
        "ALTERN","INCROP","DECROP","ASSIGNOP","RMWASSIGN","GETELT","GETVAR",
        "GETENUM","GETFIELD","DEREF","STKLVAL","INDCALL","PROCADDR","ALNUM",
        "TOREAL","TOINT","TONAME","NOTOP","INEGOP","RNEGOP","BITNEGOP",
        "STANDPROC",
        "ADDROF","COMMAOP","NOOP"
    };
    char buf[256];
    const char * nm = (op >= 0 && op <= NOOP) ? opName[op] : "??";
    if (op < GETELT) {
        std::string a = expr1 ? expr1->p() : std::string("<nil>");
        std::string b = expr2 ? expr2->p() : std::string("<nil>");
        snprintf(buf, sizeof buf, "%s(%s, %s)", nm, a.c_str(), b.c_str());
        return buf;
    }
    if (op == GETVAR) {
        snprintf(buf, sizeof buf, "GETVAR[id=%ld off=%ld val=%ld]",
                 id1 ? id1->id : -1, id1 ? id1->pck.offset : -1,
                 id1 ? id1->value_ : -1);
        return buf;
    }
    if (op == GETENUM) {
        snprintf(buf, sizeof buf, "GETENUM[%ld]", num1);
        return buf;
    }
    if (op == NOOP) {
        snprintf(buf, sizeof buf, "NOOP[lit=%ld]", lit.ii);
        return buf;
    }
    // unary / other: show op and recurse expr1 if plausibly an expr
    snprintf(buf, sizeof buf, "%s(...)", nm);
    return buf;
}

// The source compiler's defExtern is lexically visible to both mainProgram
// and programme.  The C++ mirror represents mainProgram as initScalars, so
// provide the same shared path for prefix external variable declarations.
void addToHashTab(IdentRecPtr arg);
void error(int64_t errNo);
int64_t allocExtSymbol(int64_t newSym);
// Defined below, past the declarator machinery it grew out of; a string
// constant needs it here to type itself.
TPtr makeArrayType(int64_t, TPtr);

void defExtern()
{
    curExternFile = externFileList;
    while (curExternFile) {
        if (curExternFile->id == curIdent) {
            curExternFile = NULL;
            error(errIdentAlreadyDefined);
        } else {
            curExternFile = curExternFile->next;
        }
    }
    curExternFile = new ExtFileRec;
    curExternFile->id = curIdent;
    curExternFile->next = externFileList;
    curExternFile->line = 0;
    curExternFile->offset = curIdent;
    externFileList = curExternFile;
    curExternFile->location = 512;
}

void programme(int64_t & argRetSizePtr, IdentRecPtr argProcName,
               bool argBodyBlock = false);

/* The routine being compiled: its frame and the high-water mark of it, what
   programme was called with, and the state of its declarations. */
struct RoutState {
    int64_t localSize, sizeCount;
    int64_t frontTop;           // the frame as the parser alone has filled it
    int64_t *retSizePtr;
    IdentRecPtr procName;
    bool bodyBlock;
    IdentRecPtr retRec;         // where a wide result goes, or NULL
    IdentRecPtr regFormals;     // register formals, chained through list()
    ExprPtr inits;              // initialized locals' assignments, last first
    IdentRecPtr preDefHead, typelist, scopeBound;
    int64_t labFence;
};
static RoutState curRout;
static IdentRecPtr curIdRec, workidr, prevVar;
static bool isPredefined, declFlag, inTypeDef, externDecl;
static bool done, retSeen, hadParens, typedefPending;
static int64_t errName;
static TPtr specType, typedRetType, ceTyp;
static Word ceVal;
static SetOfSYs bodyStatSys;
/* An ordinary item carries a value and a repeat count.  A string wider than
   a word is in the constant pool already, six characters to the word: words
   names how long it is and value where it sits. */
struct InitItem : public BESM6Obj {
    int64_t value, count;       // count words of value, from where on
    int64_t where;
    InitItem * next;            // the one before it
    IdentRecPtr sym = NULL;     // an address: its variable or routine,
    int64_t str = 0;            // or its string's label; the rest in value
};

// An open statement's pending code positions, kept by the cg routines for the
// parser, which only passes it along.
struct CgFrame {
    int64_t a, b, c, d, e;
};
static StrLabel * strLabList;
/* The switch being parsed.  A label reaches it from wherever it is
   written. */
static SwState curSwitch{};
/* Non-zero while a switch body is being parsed, so a label knows it has
   one to bind to.  caseStatement counts it up and down, which nests by
   itself. */
static int64_t switchDepth;
// The loops now open, for continue and break.
static int64_t loopDepth;
static CaseChainPtr curClause, clause, chain;
static TPtr itemtype;
static Word itemvalue;
static int64_t formalWords, jj;
/* Shared by formOperator and genFullExpr; none of them outlives the call that
   sets it. */
static int64_t nextInsn;
static bool rhsMode;
static InsnList * saved;

/* The state a routine's declarations begin with, and still hold when one of
   them is a routine of its own: what that one's programme changed is put back
   by this. */
static void freshState()
{
    inTypeDef = false;
    typedefPending = false;
    retSeen = false;
    bodyStatSys = statBegSys;
    switchDepth = 0;
    loopDepth = 0;
} /* freshState */

const char *progname;

/* The text of each error, and of each symbol 88 past the last: ccom.err, which
   ccom reads from /usr/lib at run time, compiled in.  Errors 200 and up never
   reach this function: printErrMsg reports them as internal errors.  */
const char * pasmitxt(int64_t errNo)
{
    static const struct { int no; const char *text; } texts[] = {
#include "errtext.inc"
    };
    for (const auto &t : texts)
        if (t.no == errNo)
            return t.text;
    return "Dunno";
}

void printTextWord(int64_t val);

/* A <besm6.h> intrinsic's name, as the lexer makes it of what follows
   `__besm6_': `$' above the tail.  Which of the twelve, counted from 1, or 0
   for any other name. */
int intrinsicNo(int64_t id)
{
    int n = 6;
    while (n <= 42 and (id >> n) != 077)
        n += 6;
    if (n > 42)
        return 0;
    int64_t t = id & ((int64_t(1) << n) - 1);
    static const int64_t tails[12] = {
        toText("ext"), toText("mod"), toText("stop"), toText("getpsw"),
        toText("setpsw"), toText("maskpsw"), toText("apx"), toText("aux"),
        toText("acx"), toText("anx"), toText("arx"), toText("extraco")};
    for (int i = 0; i < 12; ++i)
        if (t == tails[i])
            return i + 1;
    return 0;
} /* intrinsicNo */

void printErrMsg(int64_t errNo)
{
    putchar(' ');
    if (errNo >= 200)
        printf("Internal error %ld", errNo);
    else {
        if (errNo > 88)
            printErrMsg(86);
        else if (errNo == 20)
            errNo = (SY == IDENT)*2 + 1;
        else if (errNo == 17) {
            printTextWord(curToken.ii);
            putchar(' ');
        }
        printf("%s ", pasmitxt(errNo));
        if (errNo == 17)
            printf("%ld", errLine);
        else if (errNo == 22)
            printf("%6s", stmtName.c_str());
    }
    if (errNo != 86 && errNo != 78 && errNo != 79)
        putchar('\n');
}

void printTextWord(int64_t val)
{
    // work.p2c is 'write(' '); PASTPR(val)', and PASTPR prints the whole text
    // word -- eight characters, the name right-aligned in them.  Trimming the
    // blanks, or dropping the space in front, would shift every name the
    // listing prints and the two compilers' listings would differ by
    // whitespace alone.
    putchar(' ');
    fputs(toAscii(val).c_str(), stdout);
}

std::string Word::pt() const
{
    return toAscii(ii);
}


// File scope (not nested in initTables): the predefined type names are
// registered as TYPESY keywords by initScalars, once their types exist.
void regResWord(int64_t keyword) {
    KeyWord * kw;
    Word kwText;
    curVal.ii = keyword;
    curVal.ii = bucketOf(curVal.ii);
    kwText.ii = keyword;
    kw = new KeyWord;
    kw->w = kwText;
    kw->sym = SY;
    if (SY == TYPESY)
        kw->typ = symType;
    else
        kw->op = charClass;
    kw->next = KeyWordHashTabBase[curVal.ii];
    KeyWordHashTabBase[curVal.ii] = kw;
} /* regResWord */

/* An ordinary pointer type encoded wholly in the tptr word: rep, psize
 * and bits carry the ultimate non-pointer base, pad packs depth*8 plus
 * the base kind.  Base kind 0 is never encoded (pointer-to-void is the
 * voidPtr singleton), so a heap-allocated pointer descriptor, whose pad
 * is 0, is not mistaken for a compact pointer. */
bool isCompactP(TPtr t)
{
    return t.p.pk == kindPtr and (t.p.pad & 7) != 0;
} /* isCompactP */

int64_t typeBits(TPtr typtr)
{
    if (isCompactP(typtr))
        return 15;
    return typtr.p.bits;
} /* typeBits */

int64_t typeSize(TPtr typtr)
{
    if (isCompactP(typtr))
        return 1;
    return typtr.p.psize;
} /* typeSize */

/* An integer with a width, int:N or a typedef of one: what packs, in a record
   and in an array, without being told.  bool has the shape and is not one. */
bool isNarrowInt(TPtr t)
{
    return t.p.pk == kindScalar and t.p.bits < 48 and t != BooleanType and
           t != CharType and t.rep()->enums == NULL;
} /* isNarrowInt */

/* A type made of chars all the way down: a char, or an array of them, or of
   rows of them. */
bool isCharBased(TPtr t)
{
    while (t.p.pk == kindArray)
        t = t.rep()->base;
    return t == CharType;
} /* isCharBased */

/* What sizeof says: bytes, as b6cc counts them.  A char is one, an array of
   chars, rows of them included, its length, and anything else its words, six
   bytes each. */
int64_t byteSize(TPtr t)
{
    TPtr b = t;
    while (b.p.pk == kindArray)
        b = b.rep()->base;
    if (b != CharType)
        return typeSize(t) * 6;
    if (t.p.pk == kindArray)
        return t.rep()->asize * byteSize(t.rep()->base);
    return 1;
} /* byteSize */

/* Pointee of a pointer type: compact words reconstruct it in place,
 * heap-allocated descriptors read the record. */
TPtr ptrBase(TPtr t)
{
    TPtr b;
    if (not isCompactP(t))
        return t.rep()->base;
    b = t;
    if (t.p.pad >= 020) {
        b.p.pad = t.p.pad - 010;
    } else {
        b.p.pk = t.p.pad & 7;
        b.p.pad = 0;
    }
    return b;
} /* ptrBase */

bool isCharPtr(TPtr arg)
{
    return arg.p.pk == kindPtr and typeSize(arg) == 1 and
           ptrBase(arg) == CharType;
} /* isCharPtr */

/* A pointer to a routine, i.e. a function pointer.  getPtrType always
   compact-encodes one (a routine type leaves pad 0), so the test is on the
   encoding itself: calling ptrBase here would read the pointee descriptor,
   which a pointer with no descriptor of its own -- voidPtr -- does not
   have. */
bool isRoutinePtr(TPtr arg)
{
    return isCompactP(arg) and arg.p.pad == 010 + kindRoutine;
} /* isRoutinePtr */

/* The step for pointer arithmetic: the pointee's size in words.  A step of
   0 bars the arithmetic; it covers a void pointer, which is what '&x' and
   NULL are here, and a pointer to a routine, whose value is an entry
   address. */
int64_t eltStep(TPtr t)
{
    if (t.p.pk != kindPtr or t == voidPtr or isRoutinePtr(t))
        return 0;
    return typeSize(ptrBase(t));
} /* eltStep */

void myrollup(void * p)
{
/* Forget interned types allocated above the mark being rolled up: every arena
   rollback comes through here, and a statement's own rollback reclaims the
   types its string constants built. */
    while (internHead and ord(internHead) >= ord(p))
        internHead = internHead->inext;
    rollup(p);
} /* myrollup */

ExprPtr mkExpr(Operator oper, TPtr resTyp, ExprPtr e1, ExprPtr e2)
{
    ExprPtr n;
    n = new Expr;
    n->vt.typ = resTyp;
    n->op = oper;
    n->expr1 = e1;
    n->expr2 = e2;
    return n;
} /* mkExpr */

ExprPtr mkIntLit(int64_t val)
{
    ExprPtr n;
    n = new Expr;
    // n@ := [integerType, GETENUM, val]
    n->vt.typ = IntegerType;
    n->op = GETENUM;
    n->num1 = val;
    n->num2 = 0;
    return n;
} /* mkIntLit */

/* The byte a char pointer points at.  flatMemVar stands for memory; the
   `index' is a fat pointer, the word address below and the byte's shift in the
   exponent. */
ExprPtr flatMemAt(ExprPtr idx)
{
    return mkExpr(GETELT, CharType,
                  mkExpr(GETVAR, flatMemType, (ExprPtr)flatMemVar, NULL), idx);
} /* flatMemAt */

/* The address of an lvalue, typed by the caller: a pointer to the lvalue's
   type where that is what is wanted, an int where the address is about to
   take part in byte arithmetic. */
ExprPtr mkRef(ExprPtr lval, TPtr typ)
{
    return mkExpr(ADDROF, typ, lval, NULL);
} /* mkRef */

/* A bare register pointer: the address of its pinList entry, which nothing
   else takes. */
bool isRegPtr(ExprPtr e)
{
    return e->op == ADDROF and e->expr1->op == NOOP;
} /* isRegPtr */

/* A register pointer's name, as the parser leaves it in a tree. */
bool isRegName(ExprPtr e)
{
    return e->op == GETVAR and e->id1->pck.cl == REGID;
} /* isRegName */

/* A register pointer as the target of `=', `++' or `--': the register, or
   the frame slot it lives in when it got none, an ordinary variable. */
ExprPtr regPtrLval(ExprPtr e)
{
    if (isRegPtr(e) and e->expr1->vt.typ.p.psize)
        return e->expr1->expr2->expr1;
    return e;
} /* regPtrLval */

/* A fat pointer: the types that carry a byte offset, and the whole of void*,
   which may have to. */
bool isFatPtr(TPtr t)
{
    return t.p.pk == kindPtr and (t == voidPtr or isCharPtr(t));
} /* isFatPtr */

/* What a register pointer may be: one that an index register holds whole,
   to anything but a routine. */
bool isWordPtr(TPtr t)
{
    return t.p.pk == kindPtr and not isFatPtr(t) and
           ptrBase(t).p.pk != kindRoutine;
} /* isWordPtr */

/* The fat pointer to a word's first byte, or to its last one, made of the
   word's address. */
ExprPtr mkFat(ExprPtr addr, TPtr typ, bool lastByte)
{
    return mkExpr(SETOR, typ, addr,
                  mkIntLit(lastByte ? 04000000000000000 : 06400000000000000));
} /* mkFat */

/* p + n for a char pointer, n in bytes. */
ExprPtr mkByteAdd(ExprPtr ptr, ExprPtr cnt)
{
    if (cnt->op == GETENUM and cnt->num1 == 0)
        return ptr;
    return mkExpr(INTPLUS, charPtrType, ptr, cnt);
} /* mkByteAdd */

ExprPtr scaleIdx(ExprPtr n, int64_t step);

/* Whether an lvalue that is an array of chars begins a word: a whole object
   does, a member does where it is the first thing in its word, and a row does
   where it is whole words long and the array it is a row of begins one.  An
   array member's first byte is kept in its shift, which nothing else of an
   unpacked member uses. */
bool charAligned(ExprPtr e)
{
    if (e->op == GETFIELD)
        return e->id2->fpk.pckfield or e->id2->fpk.shift == 0;
    if (e->op == GETELT and e->expr1->vt.typ.p.pk == kindArray)
        return byteSize(e->vt.typ) % 6 == 0 and charAligned(e->expr1);
    return true;
} /* charAligned */

/* The char pointer to the first byte of an array of chars, which need not be
   the first of its word: a member's own first byte, or a row's offset from
   the start of the array it is a row of. */
ExprPtr charArrFat(ExprPtr e)
{
    if (e->op == GETFIELD and not charAligned(e))
        return mkByteAdd(mkFat(mkRef(e, IntegerType), charPtrType, false),
                         mkIntLit(e->id2->fpk.shift));
    if (e->op == GETELT and not charAligned(e))
        return mkByteAdd(charArrFat(e->expr1),
                         scaleIdx(e->expr2, byteSize(e->vt.typ)));
    return mkFat(mkRef(e, IntegerType), charPtrType, false);
} /* charArrFat */

/* An implicit or explicit conversion between a thin pointer and a fat one.
   A constant is null, and malloc's value is a word address whatever its type
   says. */
ExprPtr mkExprFold(Operator op, TPtr resTyp, ExprPtr e1, ExprPtr e2);

void convPtr(TPtr dest, ExprPtr & value)
{
    TPtr src = value->vt.typ;
    bool thin;

    // A constant word pointer converts as a variable does, 0 included:
    // (caddr_t)(int *)0 is byte 0 of word 0, as b6cc has it.
    if (dest.p.pk != kindPtr or src.p.pk != kindPtr)
        return;
    thin = not isFatPtr(src) or
           (value->op == STANDPROC and value->num2 == fnMALLOC);
    if (thin == isFatPtr(dest)) {
        if (thin)
            value = mkFat(value, dest, false);
        else
            value = mkExprFold(SETAND, dest, value, mkIntLit(077777));
    }
} /* convPtr */

/* A condition: of a fat pointer only the address says whether it is null. */
ExprPtr condVal(ExprPtr e)
{
    if (isFatPtr(e->vt.typ))
        return mkExprFold(SETAND, IntegerType, e, mkIntLit(077777));
    return e;
} /* condVal */

ExprPtr cpDsLval(ExprPtr e)
{
    if (e and e->op == DEREF and
        isCharPtr(e->expr1->vt.typ))
        return flatMemAt(e->expr1);
    else
        return e;
} /* cpDsLval */

ExprPtr cpDsExpr(ExprPtr e)
{
    if (e == NULL)
        return NULL;
    else if (e->op == DEREF and isCharPtr(e->expr1->vt.typ))
        return flatMemAt(e->expr1);
    else
        return e;
} /* cpDsExpr */

TPtr getPtrType(TPtr toType)
{
    TPtr t{};
    if (toType == voidType)
        return voidPtr;
    if (isCompactP(toType)) {
        t = toType;
        if (t.p.pad < 0370) {
            t.p.pad = t.p.pad + 010;
            return t;
        }
    } else if (toType.p.pad == 0) {
        t = toType;
        t.p.pad = 010 + toType.p.pk;
        t.p.pk = kindPtr;
        return t;
    }
    /* Fallback: heap-allocated pointer descriptor, for bases the compact
       form cannot carry, i.e. pointer depth overflowing the pad field. */
    t = TPtr();
    t.setRep(besm6_alloc_record<Types>(offsetof(Types, szPtr)));
    t.rep()->base = toType;
    t.p.psize = 1;
    t.p.bits = 15;
    t.p.pk = kindPtr;
    return t;
}

ExprPtr rmwLval(ExprPtr lv);

ExprPtr bldIncDec(ExprPtr lval, bool isInc, bool isPost)
{
    ExprPtr one, rmw;
    Operator op1, op2;
    TPtr t;
    int64_t step;
    lval = rmwLval(lval);
    /* A pointer steps by its pointee, and keeps its type; anything else is
       an integer step of one. */
    if (isCharPtr(lval->vt.typ)) {
        /* Only INTPLUS knows a char pointer, and the pair of steps is +-1. */
        one = mkIntLit(isInc ? 1 : INT41_MASK);
        rmw = mkExpr(RMWASSIGN, charPtrType, lval,
                     mkExpr(INTPLUS, charPtrType, one, NULL));
        if (not isPost)
            return rmw;
        return mkExpr(INTPLUS, charPtrType, rmw,
                      mkIntLit(isInc ? INT41_MASK : 1));
    }
    step = eltStep(lval->vt.typ);
    if (step == 0) {
        t = IntegerType;
        step = 1;
    } else
        t = lval->vt.typ;
    if (isInc) { op1 = INTPLUS; op2 = INTMINUS; }
    else       { op2 = INTPLUS; op1 = INTMINUS; }
    one = mkIntLit(step);
    rmw = mkExpr(RMWASSIGN, t, lval,
                 mkExpr(op1, t, one, NULL));
    if (not isPost) {
        return rmw;
    }
    return mkExpr(op2, t, rmw, one);
} /* bldIncDec */

/* Where an expression's value is discarded, a constant added to the result of
   an assignment is dead code: which is how bldIncDec spells p++ and p--. */
ExprPtr dropValue(ExprPtr e)
{
    if (e->op == COMMAOP)
        e->expr2 = dropValue(e->expr2);
    else if ((e->op == INTPLUS or e->op == INTMINUS) and
             e->expr1->op == RMWASSIGN and e->expr2->op == GETENUM)
        e = e->expr1;
    return e;
} /* dropValue */

void addToHashTab(IdentRecPtr arg)
{
    int hbucket = bucketOf(arg->id);
    arg->pck.nidx = ord(symHash[hbucket]);
    symHash[hbucket] = arg;
}

void error(int64_t errNo);

int64_t getObjHalf(int64_t idx)
{
    int64_t word = objBuffer[idx >> 1];
    return (idx & 1) ? word & halfWord : (word >> 24) & halfWord;
}

void setObjHalf(int64_t idx, int64_t insn)
{
    int64_t &word = objBuffer[idx >> 1];
    insn &= halfWord;
    if (idx & 1)
        word = (word & ~halfWord) | insn;
    else
        word = (word & halfWord) | (insn << 24);
}

void form1Insn(int64_t arg)
{
    Word Insn, opcode;
    static Word prevInsn;
    int64_t pos;
    bool noElide;
    noElide = (arg & insnNoElide) != 0;
    arg = arg & ~insnNoElide;
    Insn.ii = arg;
    opcode.ii = Insn.ii & ~077777;
    if (opcode.ii == InsnTemp[UJ]) {
        if (prevOpcode == opcode.ii)
            // No need for a jump after jump.
            return;
        if (not (objHalfIdx & 1) and (prevOpcode == 1)) {
            pos = objHalfIdx - 2;
            // The half before the call must not be setting C for it.
            int64_t before = getObjHalf(pos-1) & 03700000;
            if ((getObjHalf(pos) & ~077777) == I13+KVJM and
                before != KUTC and before != KWTC) {
                // Chaining the call and the jump.
                int64_t addr1, addr2;
                prevOpcode = opcode.ii;
                addr1 = Insn.ii & 077777;
                addr2 = getObjHalf(pos) & 077777;
                setObjHalf(pos, I13+KVTM+addr1);
                setObjHalf(pos+1, KUJ+addr2);
                return;
            }
        }
    } else if (not noElide && prevOpcode > 1 && Insn.ii % 4096 &&
               (Insn.ii ^ prevInsn.ii) == Bits(32)) /* maybe ATX/XTA */ {
// Load after store; if the load reg/off is the same as the store,
// and the store was not a stack push, there is no need to so the read.
// Not when the load is marked: it is feeding a branch, and dropping it would
// leave the branch reading whatever omega the body computed with -- after an
// additive op that is a sign test, not "is it zero".
// prevOpcode > 1, not != -1: at 1 the last thing emitted was a call, and
// prevInsn still holds what preceded it, so it says nothing about memory now.
        if ((prevInsn.ii != 074000000) /* not 15,ATX, */ &&
            (prevInsn.ii & (Bits(28)|BitRange(30,35))) == Bits() /* but still ATX */)
            return; /* skip the XTA */
    }
    prevOpcode = opcode.ii;
    prevInsn = Insn;
    setObjHalf(objHalfIdx, Insn.ii);
    ++objHalfIdx;
    if (not (objHalfIdx & 1)) {
        ++moduleOffset;
        if (objHalfIdx == 2*(OBJBUF_SIZE+1)) {
            error(49); /* errTooManyInsnsInBlock */
            objHalfIdx = 2;
        }
    }
}

void form2Insn(int64_t i1, int64_t i2)
{
    form1Insn(i1);
    form1Insn(i2);
}

void form3Insn(int64_t i1, int64_t i2, int64_t i3)
{
    form2Insn(i1, i2);
    form1Insn(i3);
}

void disableNorm()
{
    const int64_t disNormTemplate = KNTR+7;
    if (arithMode != 1) {
        form1Insn(disNormTemplate);
        arithMode = 1;
    }
}

void formJump(int64_t & arg)
{
    int64_t pos;
    if (prevOpcode != InsnTemp[UJ]) {
        pos = objHalfIdx;
        form1Insn(jumpType + arg);
        if (objHalfIdx == pos)
            pos -= 2;
        arg = pos;
    }
}

void padToLeft()
{
    if (objHalfIdx & 1)
        form1Insn(InsnTemp[UTC]);
    prevOpcode = -1;
}

void formAndAlign(int64_t arg)
{
    form1Insn(arg);
    padToLeft();
    prevOpcode = 1;
}

void putToSymTab(int64_t arg)
{
    symTab[symTabPos - 074000] = arg;
    if (symTabPos == SYMTAB_LIMIT) {
        error(50); /* errSymbolTableOverflow */
        symTabPos = 074000;
    } else
        symTabPos = symTabPos + 1;
}

//
// Allocate external symbol: name in curVal.
//
int64_t allocExtSymbol(int64_t newSym)
{
    int64_t pos = symTabPos;

    /* An entry has room in its left half for a name of four characters.  A
       longer one takes the entry after it, for itself. */
    curVal.ii &= MASK48;
    if (curVal.ii & ~halfWord) {
        putToSymTab(newSym | 020000000);
        putToSymTab(curVal.ii);
    } else
        putToSymTab(newSym | curVal.ii << 24);
    return pos;
}

// The symbol allocExtSymbol gave the external of that name, or 0.
int64_t findExtern(int64_t name)
{
    name &= MASK48;
    for (int64_t a = 074000; a < symTabPos; ++a) {
        int64_t e = symTab[a - 074000];
        if ((((e & halfWord) >> 18) & ~024) == 043) {
            if (e & 020000000) {
                if (symTab[a + 1 - 074000] == name)
                    return a;
                ++a;
            } else if ((e >> 24 & halfWord) == name)
                return a;
        }
    }
    return 0;
}

int64_t getHelperProc(int64_t helper)
{
    /* The external symbol allocated for each helper, remembered so that a
       helper named twice costs one symbol.  Nothing else reads it, and it has
       to survive the call, so it is this routine's own static; zero-initialised
       is what work.p2c's '0:30' fill says. */
    static int64_t helperMap[HELPERS];
    if (helperMap[helper] == 0)  {
        curVal.ii = helperNames[helper];
        helperMap[helper] = allocExtSymbol(extSymMask);
    };
    return helperMap[helper] + (KVJM+I13);
}

// Begin a run of words in the pool that has addresses; answer where it is.
int64_t openPool()
{
    fprintf(asmOut, "    .strng\n");
    if (poolCnt == 0)
        fprintf(asmOut, ".Lpool:\n");
    return poolCnt;
} /* openPool */

void putWord(int64_t word)
{
    fprintf(asmOut, "    .word 0%lo\n", (unsigned long)(word & MASK48));
} /* putWord */

void toPool(int64_t word)
{
    putWord(word);
    poolCnt = poolCnt + 1;
} /* toPool */

void backToText()
{
    fprintf(asmOut, "    .text\n");
} /* backToText */

// Begin the pool's words under the label .Ls<k>, which is what a reference to
// them names.
void poolLabel(int64_t k)
{
    openPool();
    fprintf(asmOut, ".Ls%ld:\n", (long)k);
} /* poolLabel */

// The buffered string, the k-th label.
void strToPool(int64_t k)
{
    poolLabel(k);
    for (int64_t i = 0; i < strWords; ++i)
        toPool(strBuf[i]);
    backToText();
} /* strToPool */

// A value's symbol-table entry: a hash of 128 leads from one to the other, and
// an entry that finds it full is made anew each time.
int64_t allocSymtab(int64_t newSym)
{
    static int64_t symOf[128];
    int64_t i;

    newSym &= MASK48;
    i = (newSym ^ newSym >> 9 ^ newSym >> 24 ^ newSym >> 33) & 0177;
    while (symOf[i]) {
        if (symTab[symOf[i] - 074000] == newSym)
            return symOf[i];
        i = (i + 1) & 0177;
    }
    if (symTabCnt < 120) {
        ++symTabCnt;
        symOf[i] = symTabPos;
    }
    putToSymTab(newSym);
    return symTabPos - 1;
} /* allocSymtab */

static const int64_t fixedLits[FIXEDLITS] = {
    0, 1, 06400000000000000, 07777777777777777, 04000000000000000
};

// Forget the literals of the routine just written out.
void clearLits()
{
    int64_t i;

    for (i = 0; i < MAXLIT; ++i)
        literals[i] = i < FIXEDLITS ? fixedLits[i] : 0;
} /* clearLits */

// The operand naming curVal in the literal table, I8 included: a caller must
// never add I8 again.
int64_t getFCSToffset()
{
    int64_t i, val = curVal.ii & MASK48, tries;

    for (i = 0; i < FIXEDLITS; ++i)
        if (val == literals[i])
            return i + I8;
    i = (val ^ val >> 9 ^ val >> 24 ^ val >> 37) & (MAXLIT - 1);
    for (tries = MAXLIT; tries; --tries) {
        if (val == literals[i])
            return i + I8;
        if (i and literals[i] == 0) {
            literals[i] = val;
            return i + I8;
        }
        i = (i + 1) & (MAXLIT - 1);
    }
    error(204);
    return I8;
} /* getFCSToffset */

int64_t minel(int64_t b)
{
    if (!b) return -1;
    int64_t ret = 0;
    uint64_t t = b;
    while (((t >> 47) & 1) == 0) {
        ret++;
        t <<= 1;
    }
    return ret;
}

int64_t card(int64_t b)
{
    int64_t val = b, ret = 0;
    while (val) {
        ++ret;
        val &= val-1;
    }
    return ret;
}

std::string bset(int64_t t)
{
    std::ostringstream ostr;
    ostr <<'[';
    int64_t start = minel(t);
    int64_t last = start;
    t = t & ~ Bits(start);
    while (t) {
        int64_t m = minel(t);
        if (m != last + 1) {
            if (ostr.str().size() != 1) ostr << ',';
            ostr << start;
            if (start != last)
                ostr << (last-start == 1 ? "," : "..") << last;
            start = m;
        }
        last = m;
        t = t & ~ Bits(m);
    }
    if (ostr.str().size() != 1) ostr << ',';
    if (start >= 0) {
        ostr << start;
        if (start != last)
            ostr << (last-start == 1 ? "," : "..") << last;
    }
    ostr << ']';
    return ostr.str();
}

TPtr mkIntScl(int64_t bitWid)
{
    TPtr res{};
    InternRec * icand;
    if (bitWid < 1 or 40 < bitWid) {
        error(errNumberTooLarge);
        return IntegerType;
    }
    icand = internHead;
    while (icand) {
        res = icand->ityp;
        if (res.p.pk == kindScalar and res.p.bits == (uint64_t)bitWid)
            return res;
        icand = icand->inext;
    }
    // A new descriptor: nothing of the interned ones looked at above stays,
    // as the whole-word store clears it in work.p2c.
    res = TPtr();
    res.setRep(besm6_alloc_record<Types>(offsetof(Types, szScalar)));
    res.rep()->start = -1;
    res.rep()->enums = NULL;
    res.rep()->numen = 1L << bitWid;
    res.p.psize = 1;
    res.p.bits = bitWid;
    res.p.pk = kindScalar;
    icand = new InternRec;
    icand->ityp = res;
    icand->inext = internHead;
    internHead = icand;
    return res;
} /* mkIntScl */

int64_t getValueOrAllocSymtab(int64_t value)
{
    curVal.ii = value;
    curVal.ii = curVal.ii & 077777;
    if (040000 >= curVal.ii)
        return curVal.ii;
    else
        return
            allocSymtab((curVal.ii | 040000000) & halfWord);
}

void fixup(int64_t mode, int64_t arg)
{
    int64_t work, offset;
    if (mode == 0) {
        int64_t addr, insn;
        padToLeft();
        curVal.ii = moduleOffset;
L1:     addr = curVal.ii & 077777;
        while (arg) {
            insn = getObjHalf(arg);
            curVal.ii = insn & 077777;
            setObjHalf(arg, (insn & ~077777L) | addr);
            arg = curVal.ii;
        };
        return;
    } else if (mode < -2) {
        arg = arg - curVal.ii;
        offset = getFCSToffset();
        work = -mode;
        curVal.ii = arg & 0x1FFFFFFFFFFL;
        arg = getFCSToffset();
        form3Insn(KATX+SP+1, KSUB+offset, work);
        form3Insn(KRSUB+arg, work, KXTA+SP+1);
        return;
    };
    curVal.ii = mode;
    goto L1;
} /* fixup */

/* The file the last line marker named, and the first file one named, which is
   the source; an error in any other is shown under its file's name. */
static char curName[60], srcName[60];
static bool notSource;

void endOfLine()
{
    int64_t err, errPos, prevPos, lastErr;

    /* Only a line with errors is printed, with the marks under it. */
    if (errsInLine) {
        if (notSource)
            printf("%s:\n", curName);
        printf("%5ld  ", lineCnt);
        if (linePos > maxLineLen + 1)
            linePos = maxLineLen + 1;       // what lineBufBase kept
        do
            linePos = linePos-1;
        while ((lineBufBase[linePos]  == ' ') and (linePos));
        for (err = 1; err <= linePos; ++err) {
            putchar(lineBufBase[err]);
        };
        printf("\n%5s%*c0", "^^^^^", int(errMapBase[0]), ' ');
        lastErr = errsInLine - 1;
        for (err = 1; err <= lastErr; ++err) {
            errPos = errMapBase[err];
            prevPos = errMapBase[err-1];
            if (errPos != prevPos) {
                if (prevPos + 1 != errPos)
                    printf("%*c", int(errPos-prevPos-1), ' ');
                putchar(char(err + 48));
            }
        }
        putchar('\n');
        errsInLine = 0;
        prevErrPos = 0;
    }
    linePos = 0;
    lineCnt = lineCnt + 1;
} /* endOfLine */

void nextCH();

/* A line marker, `# n "file"' as cpp writes it or `#line n "file"': the next
   line is line n of that file.  CH is on the '#' that begins the line, and is
   left at its end. */
void lineMark()
{
    int64_t n = 0, i;
    bool digits = false;

    nextCH();
    while (CH == ' ' and not atEOL)
        nextCH();
    while ('a' <= CH and CH <= 'z')
        nextCH();
    while (CH == ' ' and not atEOL)
        nextCH();
    while ('0' <= CH and CH <= '9') {
        n = 10 * n + CH - '0';
        digits = true;
        nextCH();
    }
    while (CH == ' ' and not atEOL)
        nextCH();
    if (not digits)
        error(errBadSymbol);
    else if (CH == '"') {
        nextCH();
        i = 0;
        while (CH != '"' and not atEOL) {
            if (i < 59)
                curName[i++] = CH;
            nextCH();
        }
        curName[i] = 0;
        if (srcName[0] == 0)
            memcpy(srcName, curName, sizeof srcName);
        notSource = strcmp(curName, srcName) != 0;
    }
    while (not atEOL)
        nextCH();
    if (digits)
        lineCnt = n - 1;
} /* lineMark */

void requiredSymErr(Symbol sym)
{
    if (linePos != prevErrPos)
        error(sym + 88);
} /* requiredSymErr */

void readToPos80()
{
    // work.p2c readToPos80: pad the last line to column 81 without ending it
    // (an endOfLine() here would list a phantom line past the end of the
    // source and count it).  Map host EOF (-1) to the zero-byte sentinel
    // stored by the work compiler.
    while (linePos < 81) {
        linePos = linePos + 1;
        lineBufBase[linePos] = PASINPUT == EOF ? 0 : PASINPUT;
        if (linePos != 81) PASINPUT = getc(pasinput);
    }
}

void inSymbol();
void staticAssert();

void nextCH()
{
    // The end of pasinput has already been reported as CH = 0, so this call
    // is a read past the end.  One is normal (the lexer advances once past
    // the last token), but the parser may also be skipping for a recovery
    // symbol that will never arrive -- skipSp() returns false on the
    // sentinel, so endOfLine(), and with it the second-EOF guard, is never
    // reached again.  Past a line's worth of skipping there is nothing left
    // to recover to; without this the compile never ended, and the runaway
    // linePos corrupted the globals behind lineBufBase, lineCnt among them,
    // which is what printed " IN -1 LINES".
    if (CH == 0) {
        if (maxLineLen < ++eofOverreads) {
            error(errEOFEncountered);
            throw 9999;
        }
        atEOL = true;
        // The column still advances -- requiredSymErr() reports only when
        // linePos has moved past the last error.
        linePos = linePos + 1;
        return;
    }
    // A line may be of any length.  linePos is the true column, which tells
    // one error from the next; lineBufBase keeps the first maxLineLen columns,
    // for the message to show.  (It is 1-based, so the last column it holds
    // is maxLineLen itself.)
    atEOL = PASINPUT == '\n' || PASINPUT == EOF;
    CH = PASINPUT == EOF ? 0 : PASINPUT;
    PASINPUT = getc(pasinput);
    linePos = linePos + 1;
    if (linePos <= maxLineLen)
        lineBufBase[linePos] = CH;
} /* nextCH */

// A comment, from past its opening slash to past the closing one.
void parseComment()
{
    nextCH();
    do {
        while (CH != '*') {
            if (CH == 0) {
                error(errEOFEncountered);
                throw 9999;
            }
            if (atEOL)
                endOfLine();
            nextCH();
        };
        nextCH();
    } while (CH != '/');
    nextCH();
} /* parseComment */

bool skipSp()
{
    while ((CH == ' ') or ((CH == 011) and not atEOL))
        nextCH();
    // nextCH maps host EOF (-1) to the zero-word sentinel returned by the
    // work.p2c FGETC path.  Stop here so the parser unwinds without indexing
    // its character tables with the sentinel.
    if (CH == 0)
        return false;
    if (atEOL) {
        endOfLine();
        nextCH();
        return true;
    } else
        return false;
}

/* The characters of a literal up to lim, into localBuf from index 6; returns
   the index past the last. */
static int64_t doCharConst(unsigned char lim, bool textLit,
                           unsigned char *localBuf)
{
    int64_t tokenIdx, tokenLen, expLiteral;

    for (tokenIdx = 6; tokenIdx <= 130; ++tokenIdx) {
        nextCH();
        if (CH == lim) {
            nextCH();
            return tokenIdx;
        }
        if (atEOL) {
L2175:                      error(59); /* errEOLNInStringLiteral */
            return tokenIdx;
        } else if (CH == BACKSLASH) {
            // '\NNN' octal (1..3 digits) or a named escape
            // '\<letter>'.
            nextCH();
            /* A backslash immediately before the physical
               newline splices the next source line into this
               literal.  It occupies no slot; the next
               iteration reads the first character of the new
               line. */
            if (CH == '\n') {
                endOfLine();
                --tokenIdx;
                continue;
            }
            if ('0' <= CH and CH <= '7') {
                expLiteral = 0;
                for (tokenLen = 0; ; ) {
                    expLiteral = 8*expLiteral + CH - '0';
                    tokenLen = tokenLen + 1;
                    if (tokenLen < 3 and
                        '0' <= PASINPUT and PASINPUT <= '7')
                        nextCH();
                    else
                        break;
                }
                if (255 < expLiteral)
                    error(
                        errFirstDigitInCharLiteralGreaterThan3);
                localBuf[tokenIdx] = (unsigned char)expLiteral;
            } else {
                unsigned char e = (CH >= 'A' and CH <= 'Z')
                                  ? CH + 040 : CH;
                int64_t val;
                switch (e) {
                case 'a': val = 7;  break; /* BEL */
                case 'b': val = 8;  break; /* BS  */
                case 'f': val = 12; break; /* FF  */
                case 'n': val = 10; break; /* LF  */
                case 'r': val = 13; break; /* CR  */
                case 't': val = 9;  break; /* HT  */
                case 'v': val = 11; break; /* VT  */
                default:  goto L2233;   // not a known escape
                }
                localBuf[tokenIdx] = (unsigned char)val;
            }
        } else {
L2233:                      if (not textLit)
                localBuf[tokenIdx] = CH;
            else if (textCode(CH) >= 0)
                localBuf[tokenIdx] = textCode(CH);
            else {
                error(errBadSymbol);
                localBuf[tokenIdx] = 0;
            }
        }
    }
    goto L2175;
} /* doCharConst */

/* One token, from the character class inSymbol found; true when what was
   read is to be skipped, a comment or a dropped specifier, and the scan begun
   again. */
static bool lexer(Symbol prevSY)
{
    /* Six characters more than doCharConst's 125 and its six-word lead-in:
       the padding word is unpacked past the last character, and a string
       filling its last word exactly is packed one word beyond that for the
       terminator. */
    unsigned char localBuf[137];
    int64_t tokenLen, tokenIdx;
    bool expSign;
    Real expMultiple, expValue;
    int64_t numstr[18];   // indexed 1..17
    int64_t expLiteral;
    int64_t expMagnitude;
    int64_t charBits, charMask, charsPerWord, fillByte;
    KeyWord * keyWordHashPtr;
    unsigned char prevCH;
    unsigned char litQuote = 0;
    bool textLit = false;

    switch (SY) {
        case IDENT: {
            curToken.ii = 0;
            tokenLen = 1;
            // Past `__besm6_' the name goes on: `$' and up to seven more of
            // it, a <besm6.h> intrinsic.
            int64_t intrin = 0, tail = 0;
            do {
                curVal.ii = textCode(CH);
                nextCH();
                if (8 >= tokenLen) {
                    tokenLen = tokenLen + 1;
                    curToken.ii = shl48(curToken.ii, 6);
                    curToken.ii = curToken.ii | curVal.ii;
                } else if (intrin) {
                    if (intrin < 8) {
                        ++intrin;
                        tail = (tail << 6) | curVal.ii;
                    }
                } else if (curToken.ii == toText("__besm6_")) {
                    intrin = 2;
                    tail = (077 << 6) | curVal.ii;
                }
            } while (chrClassTabBase[CH] == ALNUM);
            if (intrin) {
                curToken.ii = tail;
                if (not intrinsicNo(tail))
                    error(26); /* errNotIntrinsic */
            }
            if (tokenLen == 2 and (curToken.ii == textCode('t') or
                                   curToken.ii == textCode('T')) and
                (CH == '\'' or CH == '"')) {
                textLit = true;
                goto L2290;
            }
            bucket = bucketOf(curToken.ii);
            curIdent = curToken.ii;
            keyWordHashPtr = KeyWordHashTabBase[bucket];
            while (keyWordHashPtr) {
                if (keyWordHashPtr->w.ii == curToken.ii) {
                    SY = keyWordHashPtr->sym;
                    if (SY == NOSY)     // _Noreturn, volatile: dropped
                        return true;
                    if (SY == TYPESY)
                        symType = keyWordHashPtr->typ;
                    else
                        charClass = keyWordHashPtr->op;
                    return false;
                }
                keyWordHashPtr = keyWordHashPtr->next;
            }
            isDefined = false;
            SY = IDENT;
            /* A tag lives in the mirror bucket: no ordinary name can
               meet it there, nor it one. */
            if (has(Bits(STRUCTSY, UNIONSY, ENUMSY), prevSY)) {
                bucket = bucket ^ 0100;
                lookupMode = lookUse;
            }
            switch (lookupMode) {
            case lookDef: {
                hashTravPtr = symHash[bucket];
                while (hashTravPtr) {
                    if (hashTravPtr->pck.offset == curFrameRegTemplate)
                    {
                        if (hashTravPtr->id != curIdent)
                            hashTravPtr = hashTravPtr->next();
                        else {
                            isDefined = true;
                            return false;
                        }
                    } else
                        return false;
                }
            } break;
            case lookUse: {
L2:                 hashTravPtr = symHash[bucket];
                while (hashTravPtr) {
                    if (hashTravPtr->id != curIdent)
                        hashTravPtr = hashTravPtr->next();
                    else {
                        if (hashTravPtr->pck.cl == TYPEID) {
                            SY = TYPESY;
                            symType = hashTravPtr->typ;
                        }
                        return false;
                    }
                }
            } break;
            case 2:          // unassigned; work.p2c has no arm for it
                goto L2;
            case lookField:
                hashTravPtr = fieldHash[bucket];
                while (hashTravPtr) {
                    if ((hashTravPtr->id == curIdent) and
                        (fieldOwner == hashTravPtr->uptype()))
                        return false;
                    hashTravPtr = hashTravPtr->next();
                }
                break;
            }
            return false;
        } break; /* IDENT */
        case INTCONST: {
            SY = INTCONST;
            tokenLen = 0;
            do {
                tokenLen = tokenLen + 1;
                if (tokenLen <= 17)
                    numstr[tokenLen] = CH - '0';
                else {
                    error(55); /* errMoreThan16DigitsInNumber */
                    tokenLen = 1;
                }
                nextCH();
            } while (charSymTabBase[CH] == INTCONST);
            { /* octdec */
                if ((numstr[1] == 0) and (CH != '.')) {
                    if ((tokenLen == 1) and (CH == 'X' || CH == 'x')) {
                        // Hex literal: 0Xhhh[U]
                        numFormat = hex;
                        nextCH();
                        curToken.ii = 0;
                        while ((charSymTabBase[CH] == INTCONST)
                               or (('A' <= CH) and (CH <= 'F'))
                               or (('a' <= CH) and (CH <= 'f'))) {
                            curToken.ii = shl48(curToken.ii, 4);
                            if (charSymTabBase[CH] == INTCONST)
                                curVal.ii = CH - '0';
                            else if ('A' <= CH and CH <= 'F')
                                curVal.ii = CH - 55;
                            else
                                curVal.ii = CH - 87;
                            curToken.ii = curToken.ii | (curVal.ii & BitRange(44, 47));
                            nextCH();
                        }
                        goto Lsuffix;
                    }
                    numFormat = octal;
                    curToken.ii = 0;
                    for (tokenIdx = 1; tokenIdx <= tokenLen; ++tokenIdx) {
                        if (7 < numstr[tokenIdx])
                            error(20); /* errDigitGreaterThan7 */
                        curToken.ii = shl48(curToken.ii, 3);
                        curToken.ii = (numstr[tokenIdx] & 7) | curToken.ii;
                    }
                    goto Lsuffix;
                } else {
                    numFormat = decimal;
                    goto exitOctdec;
                }
            } exitOctdec:
            curToken.ii = 0;
            for (tokenIdx = 1; tokenIdx <= tokenLen; ++tokenIdx) {
                if (109951162777L >= curToken.ii)
                    curToken.ii = 10 * curToken.ii +
                        numstr[tokenIdx];
                else {
                    error(errNumberTooLarge);
                    curToken.ii = 1;
                }
            }
            if (CH == 'U' or CH == 'u') {
                curToken.ii = curToken.ii & ~ Bits(0, 1, 3);
                goto Lsuffix;
            }
            expMagnitude = 0;
            if (CH == '.') {
                nextCH();
                if (CH == '.') {
                    CH = ':';
                    return false;
                }
                curToken.r = curToken.ii;
                SY = REALCONST;
                if (charSymTabBase[CH] != INTCONST)
                    error(56); /* errNeedMantissaAfterDecimal */
                else
                    do {
                        curToken.r = mkReal(10) * curToken.r + mkReal(CH) - mkReal(48);
                        expMagnitude = expMagnitude-1;
                        nextCH();
                    } while (charSymTabBase[CH] == INTCONST);
            } /*2062*/
            if (CH == 'E' or CH == 'e') {
                if (expMagnitude == 0) {
                    curToken.r = curToken.ii;
                    SY = REALCONST;
                }
                expSign = false;
                nextCH();
                if (CH == '+')
                    nextCH();
                else if (CH == '-') {
                    expSign = true;
                    nextCH();
                }
                expLiteral = 0;
                if (charSymTabBase[CH] != INTCONST)
                    error(57); /* errNeedExponentAfterE */
                else
                    do {
                        expLiteral = 10 * expLiteral + CH - 48;
                        nextCH();
                    } while (charSymTabBase[CH] == INTCONST);
                if (expSign)
                    expMagnitude = expMagnitude - expLiteral;
                else
                    expMagnitude = expMagnitude + expLiteral;
            }; /* 2122 */
            if (expMagnitude) {
                expValue = 1.0;
                expSign = expMagnitude < 0;
                expMagnitude = std::abs(expMagnitude);
                expMultiple = 10.0;
                if (18 < expMagnitude) {
                    expMagnitude = 1;
                    error(58); /* errExponentGreaterThan18 */
                }
                do {
                    if (expMagnitude & 1)
                        expValue = expValue * expMultiple;
                    expMagnitude = expMagnitude / 2;
                    if (expMagnitude)
                        expMultiple = expMultiple*expMultiple;
                } while (expMagnitude);
                if (expSign)
                    curToken.r = curToken.r / expValue;
                else
                    curToken.r = curToken.r * expValue;
            }
            return false;
          Lsuffix:
            /* A 'U' suffix says the digits are a bit pattern filling the
               word, which is what fullword records: the literal is
               unsigned, so a product of it takes the unsigned multiply.
               All three bases end here; only the decimal one has to mask
               before it does. */
            if (CH == 'U' or CH == 'u') {
                numFormat = fullword;
                nextCH();
            }
            return false;
        } break; /* INTCONST */
        case CHARCONST: {
            textLit = false;
L2290:
            {
                /* The delimiter tells a character constant from a string:
                   single quotes give the packed word as an integer wherever
                   it fits one, double quotes give a packed character array
                   of the length written. An adjacent t or T prefix selects
                   TEXT encoding for that literal. */
                litQuote = CH;
                tokenIdx = doCharConst(litQuote, textLit, localBuf);
            }
            strLen = tokenIdx - 6;
            if (strLen == 0) {
               error(61); /* errEmptyString */
                strLen = 1;
            }
            /* A character is eight bits in ISO and six in TEXT, so a word
               holds six of them or eight. */
            charBits = textLit ? 6 : 8;
            charMask = textLit ? 077 : 0377;
            strIsText = textLit;
            if (litQuote == '\'' and strLen * charBits <= 48) {
                /* A single-quoted literal is one word, right-aligned from
                   one character up: the characters land in the low end, so
                   'AB' is 'A' * 256 + 'B' and t'AB' is 'A' * 64 + 'B'.
                   One character is a char, more are that word as an int. */
                curToken.ii = 0;
                for (tokenLen = 6; tokenLen < tokenIdx; ++tokenLen)
                    curToken.ii = (curToken.ii << charBits)
                                | (localBuf[tokenLen] & charMask);
                curVal = curToken;
                SY = strLen == 1 ? CHARCONST : INTCONST;
                return false;
            }
            {
                /* Double quotes give a packed character array of the
                   length written, left-aligned and padded with a
                   terminator: six characters to the word in ISO, eight
                   in TEXT (charBits/charMask already say which).  The
                   words go to strBuf and no further -- where they end up
                   is for the consumer to say.  As many of them as the
                   type has, so a length that is an exact multiple of
                   charsPerWord takes no word of padding along.  The
                   terminator is one of the padding characters -- 0 in
                   ISO, '$' in TEXT -- and one of them belongs
                   to the string: the type counts strLen + 1 characters,
                   so every literal carries a terminator and strlen puts
                   stop on it.  The word count follows that length, which
                   is why a string filling its last word exactly takes
                   another one -- there is nowhere else for the
                   terminator to go.  It costs nothing anywhere else: the
                   terminator lands in padding that was there already. */
                SY = STRINGSY;
                charsPerWord = 48 / charBits;
                strWords = (strLen + charsPerWord) / charsPerWord;
                fillByte = strIsText ? 077 : 0;
                for (tokenLen = tokenIdx;
                     tokenLen < 6 + charsPerWord * strWords; ++tokenLen)
                    localBuf[tokenLen] = fillByte;
                // pck packs six eight-bit characters at a time, one word
                // per call; packt packs a counted run of six-bit ones,
                // eight to a word, so the padded length -- already a
                // multiple of charsPerWord -- packs in one call.
                if (strIsText)
                    packt(&localBuf[6], strBuf, charsPerWord * strWords);
                else
                    for (tokenLen = 0; tokenLen < strWords; ++tokenLen)
                        strBuf[tokenLen] = pck(&localBuf[6 + 6*tokenLen]);
                /* A one-word string's token is its value, as an
                   integer's is. */
                curToken.ii = strBuf[0];
                curVal = curToken;
                /* Single quotes give one word, so they hold what a word
                   holds: six ISO characters, or eight in TEXT.  A longer
                   string is written in double quotes -- and only a longer
                   one gets this far, one that fits having been taken by
                   the branch above. */
                if (litQuote == '\'')
                    error(errNumberTooLarge);
                return false;
            };
            } break; /* CHARCONST */
        default: break;
        } /* switch */
    /* two-char operator lexer.  curToken.a is
       conceptually '      ' with [1]=prevCH, [2]=CH; only the pair
       is significant, so we match (prevCH, CH) directly. */
    prevCH = CH;
    nextCH();
    switch (prevCH) {
    case '+': case '-': case '*': case '/':
    case '%': case '&': case '|': case '^':
        if (CH == '=') { SY = BECOMES; nextCH(); return false; }
        break;
    }
    switch (prevCH) {
    case '<':
        if (CH == '=') { charClass = LEOP; nextCH(); return false; }
        if (CH == '<') { charClass = SHLEFT; nextCH();
                         if (CH == '=') { SY = BECOMES; nextCH(); }
                         return false; }
        if (CH == ':') { SY = BEGINSY; nextCH(); return false; }
        break;
    case '>':
        if (CH == '>') { charClass = SHRIGHT; nextCH();
                         if (CH == '=') { SY = BECOMES; nextCH(); }
                         return false; }
        if (CH == '=') { charClass = GEOP; nextCH(); return false; }
        break;
    case ':':
        if (CH == '>') { SY = ENDSY; nextCH(); return false; }
        break;
    case '=':
        if (CH == '=') { SY = EXPROP; charClass = EQOP; nextCH();
                         return false; }
        break;
    case '!':
        if (CH == '=') { charClass = NEOP; nextCH(); return false; }
        break;
    case '-':
        if (CH == '>') { SY = ARROW; nextCH(); return false; }
        if (CH == '-') { charClass = DECROP; nextCH(); return false; }
        break;
    case '+':
        if (CH == '+') { charClass = INCROP; nextCH(); return false; }
        break;
    case '|':
        if (CH == '|') { charClass = OROP; nextCH(); return false; }
        break;
    case '&':
        if (CH == '&') { charClass = ANDOP; nextCH(); return false; }
        break;
    case '/':
        if (CH == '*') { parseComment(); return true; }
        if (CH == '/') { while (not atEOL) nextCH(); return true; }
        break;
    case '.':
        /* Two dots are the range colon; a third makes the parameter
           list's ellipsis, the way a third character turns '<<' into
           '<<='. */
        if (CH == '.') {
            SY = COLON; nextCH();
            if (CH == '.') { SY = ELLIPSIS; nextCH(); }
            return false;
        }
        break;
    }
    return false;
} /* lexer */

void inSymbol()
{
    Symbol prevSY = SY;     // a struct, union or enum keyword: a tag follows
L1473:
    while (skipSp()) ;
    if (CH == '#' and linePos == 1) {
        lineMark();
        goto L1473;
    }
    hashTravPtr = NULL;
    SY = charSymTabBase[CH];
    charClass = chrClassTabBase[CH];
    if (lexer(prevSY))
        goto L1473;
    lookupMode = lookup2;
    if (SY == STASSERTSY)
        staticAssert();
} /* inSymbol */

void skipToEnd()
{
    while (CH)
        inSymbol();
    throw 9999;
}

void error(int64_t errNo)
{
    errors = true;
    bailOut = true;
    if (irPass == 2) {
        // No source to show: the line its record came from.
        totalErrors = totalErrors + 1;
        printf("Error %ld:", errNo);
        printErrMsg(errNo);
        printf(" IN LINE %ld\n", lineCnt);
        return;
    }
    if (((linePos != prevErrPos) and (9 >= errsInLine))
        or (errNo == 52)) {
        totalErrors = totalErrors + 1;
        errMapBase[errsInLine] = linePos;
        errsInLine = errsInLine + 1;
        prevErrPos = linePos;
        printf("Error %ld:", errNo);
        printErrMsg(errNo);
        if (60 < totalErrors) {
            putchar('\n');
            endOfLine();
            printErrMsg(53);
            skipToEnd();
        }
    }
}

bool rawIntOk(const Word &w)
{
    return (w.ii >> 41) == 0;
}

int64_t rawIntToI64(const Word &w)
{
    const int64_t INT41_SIGN = 1L << 40;
    if (not rawIntOk(w)) {
        error(200);
        return w.ii;
    }
    int64_t out = w.ii & INT41_MASK;
    if (out & INT41_SIGN)
        out -= (1L << 41);
    return out;
}

Word i64ToRawInt(int64_t value)
{
    Word out;
    out.ii = value & INT41_MASK;
    return out;
}

Word foldRawInt2(Operator op, const Word &lhs, const Word &rhs)
{
    int64_t a = rawIntToI64(lhs), b = rawIntToI64(rhs), r;

    switch (op) {
    case IDIVOP:
        // C/DI truncates toward zero and C/MD leaves what it leaves over,
        // which is what C++ does here; work.p2c folds with the target's own
        // '/' and '%' and needs neither spelled out.
        r = a / b;
        break;
    case IMODOP:
        r = a % b;
        break;
    case IMULOP:
        r = a * b;
        break;
    case INTPLUS:
        r = a + b;
        break;
    case INTMINUS:
        r = a - b;
        break;
    default:
        error(200);
        return lhs;
    }
    return i64ToRawInt(r);
}

Word foldRawInt1(Operator op, const Word &arg)
{
    int64_t a = rawIntToI64(arg), r;

    switch (op) {
    case INEGOP:
        r = -a;
        break;
    default:
        error(200);
        return arg;
    }
    return i64ToRawInt(r);
}

/* Construct a binary op-node, but if both operands are already constants
   (GETENUM), fold at construction and reuse the left operand's node in place
   as the result — no new allocation.  Construction is the *only* place
   constant folding happens, so constant expressions collapse to a literal for
   every downstream site that requires `op == GETENUM`.  A divide/modulo by a
   zero constant is left as an op-node so codegen keeps its behaviour. */
ExprPtr mkExprFold(Operator op, TPtr resTyp, ExprPtr e1, ExprPtr e2)
{
    if (e1->op == GETENUM and e2->op == GETENUM and
        not ((op == IDIVOP or op == IMODOP or op == RDIVOP) and
             e2->lit.ii == 0)) {
        Word &lhs = e1->lit;            /* fold in place into e1's value */
        const Word &rhs = e2->lit;
        switch (op) {
        case MUL:        lhs.r = lhs.r * rhs.r; break;
        case RDIVOP:     lhs.r = lhs.r / rhs.r; break;
        case ANDOP:      lhs.ii = lhs.ii and rhs.ii; break;
        case IDIVOP:
        case IMODOP:
        case IMULOP:
        case INTPLUS:
        case INTMINUS:   lhs = foldRawInt2(op, lhs, rhs); break;
        case PLUSOP:     lhs.r = lhs.r + rhs.r; break;
        case MINUSOP:    lhs.r = lhs.r - rhs.r; break;
        case OROP:       lhs.ii = lhs.ii or rhs.ii; break;
        case SETAND:     lhs.ii = lhs.ii & rhs.ii; break;
        case SETXOR:     lhs.ii = lhs.ii ^ rhs.ii; break;
        case SETOR:      lhs.ii = lhs.ii | rhs.ii; break;
        case SHLEFT:     lhs.ii = shl48(lhs.ii, rhs.ii); break;
        case SHRIGHT:    lhs.ii = (lhs.ii & BitRange(0, 47)) >> rhs.ii; break;
        default:
            return mkExpr(op, resTyp, e1, e2);   /* not a foldable op */
        }
        e1->vt.typ = resTyp;           /* e1 is already GETENUM; reuse it */
        return e1;
    }
    return mkExpr(op, resTyp, e1, e2);
}

/* An index or offset in pointee units, converted to words. */
ExprPtr scaleIdx(ExprPtr n, int64_t step)
{
    if (step == 1)
        return n;
    return mkExprFold(IMULOP, IntegerType, n, mkIntLit(step));
} /* scaleIdx */

/* Unary counterpart of mkExprFold.  Only ever called with a foldable unary
   operator (INEGOP/RNEGOP/BITNEGOP/boolean NOTOP/TOREAL/TOINT), so a GETENUM
   is always folded — mutated in place and reused. */
ExprPtr mkUnaryFold(Operator op, TPtr resTyp, ExprPtr e)
{
    if (e->op == GETENUM) {
        Word &arg = e->lit;
        switch (op) {
        case TOREAL:   arg.r = arg.ii; break;
        case TOINT:    arg = i64ToRawInt(int64_t(arg.r)); break;
        case NOTOP:    arg.b = not arg.b; break;
        case RNEGOP:   arg.r = -arg.r; break;
        case INEGOP:   arg = foldRawInt1(op, arg); break;
        case BITNEGOP: arg.ii = BitRange(0, 47) & ~arg.ii; break;
        default:       break;
        }
        e->vt.typ = resTyp;
        return e;
    }
    return mkExpr(op, resTyp, e, NULL);
}

void skip(int64_t toset)
{
    while (not has(toset, SY))
        inSymbol();
}

void errAndSkip(int64_t errNo, int64_t toset)
{
    error(errNo);
    skip(toset);
}

// int and unsigned are one integer in all but the multiply, so a test for
// "an int" takes either.
bool isIntTyp(TPtr t)
{
    return t == IntegerType or t == UnsignedType;
} /* isIntTyp */

// The code generator's side, which the parser calls (see cgstmt.p2c).
void cgString(int64_t k);
/* The pool's labels so far, .Ls<n>: wide string literals and enum name
   tables. */
static int64_t poolLabs;
void cgEnumNames(int64_t k, IdentRecPtr names);
void cgCallSeen(IdentRecPtr routine);
void cgExtern(IdentRecPtr var);

void parseLiteral(TPtr & litType, Word & litValue,
    bool allowSign)
{
    Operator sign;
    litValue = curToken;
    if (STRINGSY < SY) {
        if (allowSign and (charClass == PLUSOP || charClass == MINUSOP))  {
            sign = charClass;
            inSymbol();
            parseLiteral(litType, litValue, false);
            if (not isIntTyp(litType)) {
                error(62); /* errIntegerNeeded */
                litType = IntegerType;
                litValue.ii = 1;
            } else if (sign == MINUSOP) {
                litValue.ii = -litValue.ii;
            }
        } else {
L99:        litType.setRep(NULL);
            error(errNoConstant);
        }
    } else
        switch (SY) {
        case IDENT: {
            if ((hashTravPtr == NULL) or
                (hashTravPtr->pck.cl != ENUMID))
                goto L99;
            litType = hashTravPtr->typ;
            litValue.ii = hashTravPtr->value();
        } break;
        case INTCONST:
            /* A 'U' suffix says the digits are a bit pattern filling the
               word, which is what fullword records, so the literal is
               unsigned and a product of it takes the unsigned multiply. */
            if (numFormat == fullword)
                litType = UnsignedType;
            else
                litType = IntegerType;
            break;
        case REALCONST:
            litType = RealType;
            break;
        case CHARCONST:
            litType = CharType;
            break;
        case STRINGSY:
            /* A string constant is a packed array of its own length and a
               terminator: the terminator is part of the type, so sizeof
               counts it and write emits it, taking no column.  One word is
               the value itself; more than one goes to the pool now, an
               expression needing an address to load from, and that address
               is the value.  A t"..." literal's elements are int:6, not
               char -- strIsText says which this one was. */
            litType = makeArrayType(strLen + 1,
                                     strIsText ? mkIntScl(6) : CharType);
            if (strWords != 1) {
                ++poolLabs;
                cgString(poolLabs);
                litValue.ii = poolLabs;
            }
            break;
        default: break;
        } /* case */
} /* parseLiteral */

void hash(IdentRecPtr & list, IdentRecPtr rec)
{
    bool inTable;
    int64_t bkt = 0;
    IdentRecPtr cur, prev;
    if (list == NULL) {
        bkt = bucketOf(rec->id);
        inTable = true;
        list = symHash[bkt];
    } else {
        inTable = false;
    }
    if (list == rec) {
        if (inTable) {
            symHash[bkt] =
                symHash[bkt]->next();
        } else {
            list = rec->next();
        };
    } else {
        cur = list;
        while (cur != rec) {
            prev = cur;
            if (cur) {
                cur = cur->next();
            } else {
                return;
            }
        };
        prev->pck.nidx = rec->pck.nidx;
    }
} /* hash */

// name defaults to curIdent (the original, Pascal '^Name' call sites,
// where the lexer is still sitting on Name); C-style forward-referenced
// typedef patching (see TYPEDEFSY) calls this after the declarator's own
// name has already been read and the lexer has moved on, so it passes
// the saved Declarator::name explicitly instead.
bool knownInType(IdentRecPtr & rec, int64_t name = curIdent)
{
    if (curRout.typelist) {
        rec = curRout.typelist;
        while (rec) {
            if (rec->id == name) {
                return true;
            }
            rec = rec->next();
        }
    }
    return false;
}

void checkSymAndRead(Symbol sym)
{
    if (SY != sym)
        requiredSymErr(sym);
    else
        inSymbol();
}

bool typeCheck(TPtr type1, TPtr type2);
//%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%
bool sameRoutineType(TPtr type1, TPtr type2)
{
    SigPtr p1, p2;
    // Of the flags only 23, variadic, shapes a call, so only it is part of
    // the type.  Bit 20 (extern) is linkage, and including it would keep
    // every declared function pointer type (flags 0) from ever accepting an
    // extern routine.
    if ((Bits(23) & type1.rep()->rflags) != (Bits(23) & type2.rep()->rflags)) {
        return false;
    }
    if ((type1.rep()->rresult != type2.rep()->rresult) and
        (type1.rep()->rresult == NULL or type2.rep()->rresult == NULL or
         not typeCheck(type1.rep()->rresult, type2.rep()->rresult))) {
        return false;
    }
    p1 = type1.rep()->rparams;
    p2 = type2.rep()->rparams;
    while (p1 and p2) {
        if (p1->s1.pclass != p2->s1.pclass)
            return false;
        if ((p1->ptyp != p2->ptyp) and
            (p1->ptyp == NULL or p2->ptyp == NULL or
             not typeCheck(p1->ptyp, p2->ptyp))) {
            return false;
        }
        p1 = p1->next;
        p2 = p2->next;
    }
    return (p1 == NULL) and (p2 == NULL);
} /* sameRoutineType */
//%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%%
bool typeCheck(TPtr type1, TPtr type2)
{ /* typeCheck */
    Kind kind1, kind2;
    if (not checkTypes or (type1 == type2)) {
L1:     return true;
    } else {
        kind1 = (Kind)type1.p.pk;
        kind2 = (Kind)type2.p.pk;
        if (kind1 == kind2) {
            switch (kind1) {
            case kindReal:
                /* empty */ break;
            case kindScalar:
                /* Two enums must be identical,
                 * all other combinations are okay.
                 */
                if (type1.rep()->enums == NULL or type2.rep()->enums == NULL)
                    goto L1;
                break;
            case kindPtr:
                if (type1 == voidPtr or type2 == voidPtr or
                    typeCheck(ptrBase(type1), ptrBase(type2)))
                    goto L1;
                break;
            case kindArray:
                if (typeCheck(type1.rep()->base, type2.rep()->base) and
                    (type1.rep()->asize == type2.rep()->asize) and
                    (type1.p.pad == type2.p.pad))
                    goto L1;
                break;
            case kindRoutine:
                if (sameRoutineType(type1, type2))
                    goto L1;
                break;
            default:
                break;
            } /* switch */
        }
        return false;
    }
} /* typeCheck */

// The argument slots a signature claims.  A formal wider than a word occupies
// that many consecutive slots, so the count is in words, not in formals: it is
// what the caller must reserve and what the callee unwinds.
int64_t argWords(SigPtr it)
{
    int64_t i;
    i = 0;
    while (it) {
        i = i + typeSize(it->ptyp);
        it = it->next;
    }
    return i;
} /* argWords */

// The routine type proper: a result type and a parameter signature.  Setting
// rep clears the descriptor metadata, so pad comes out 0 and getPtrType can
// compact-encode a pointer to this type.
TPtr mkRoutineTyp(TPtr result, SigPtr params, int64_t flags)
{
    TPtr resultTyp{};

    resultTyp.setRep(besm6_alloc_record<Types>(offsetof(Types, szRtype)));
    resultTyp.rep()->rresult = result;
    resultTyp.rep()->rparams = params;
    resultTyp.rep()->rflags = flags;
    resultTyp.p.psize = 1;
    resultTyp.p.bits = 15;
    resultTyp.p.pk = kindRoutine;
    return resultTyp;
}

// The type of an already declared routine.  Its signature is kept from the
// declaration, so there is nothing to rebuild.
TPtr makeRoutineType(IdentRecPtr routine)
{
    // The flags the code generator keeps in the routine's record stay there:
    // a call through a pointer takes every register as clobbered.
    return mkRoutineTyp(routine->typ, routine->sig(),
                        routine->flags() & ~(BitRange(0,15) | Bits(25)));
}

/* The signature node '...' contributes: the argument slot the caller leaves
   the tail pointer in.  A routine's own parameter list and a routine type
   that spells one out both take it from here, because sameRoutineType
   compares the two chains node by node and a difference in this one would
   make a pointer stop matching the routine it points at.  A type has no
   frame, so its offset is 0 and nothing reads it. */
SigPtr mkEllipsisSig(int64_t offset)
{
    SigPtr res = new SigRec;
    res->s1.pclass = VARID;
    res->s1.poffset = offset;
    res->ptyp = voidPtr;
    res->next = NULL;
    return res;
} /* mkEllipsisSig */

void formOperator(OpGen what);

/* The buffer genOneOp gathers an operation's instructions in, and the labels
   the operation defines.  out.p2c keeps the buffer on genOneOp's stack, out of
   the image, and reaches it through insnPtr. */
static Word insnBuf[201]; // array [1..200] of Word;
static int64_t insnBufIdx;
static Word curInsn;
static OneInsnPtr labels, lab;

static void addInsnToBuf(int64_t insn) {
    insnBuf[insnBufIdx].ii = insn;
    insnBufIdx = insnBufIdx + 1;
} /* addInsnToBuf */

static void add2InsnsToBuf(int64_t insn1, int64_t insn2) {
    insnBuf[insnBufIdx].ii = insn1;
    insnBuf[insnBufIdx+1].ii = insn2;
    insnBufIdx = insnBufIdx + 2;
} /* add2InsnsToBuf */

static bool F3413() {
    bool ret;
    lab = labels;
    while (lab) {
        if (lab->mode == curInsn.ii) {
            ret = true;
            while (lab->code == macro) {
                lab = reinterpret_cast<OneInsn*>(ptr(lab->offset));
            }
            return ret;
        } else {
            lab = lab->next;
        }
    }
    return false;
} /* F3413 */

static void addJumpInsn(int64_t opcode) {
    if (not F3413()) {
        lab = new OneInsn;
        lab->next = labels;
        lab->mode = curInsn.ii;
        lab->code = 0;
        lab->offset = 0;
        labels = lab;
    };
    addInsnToBuf(macro + opcode + ord(lab));
} /* addJumpInsn */

static void processInsn(int64_t bufPos)
{
    bool noElide;
    int64_t i;
    Word tempInsn;
    bool cond;

    curInsn = insnBuf[bufPos];
    noElide = (curInsn.ii & insnNoElide) != 0;
    curInsn.ii = curInsn.ii & ~insnNoElide;
    tempInsn.ii = curInsn.ii & (Bits(0, 1, 3) | BitRange(23,32));
    if (tempInsn.ii == KATX+SP) {
        i = bufPos + 1;
        while (insnBufIdx + 1 != i) {
            curVal.ii = insnBuf[i].ii & (Bits(0, 1, 3, 23) | BitRange(28,35));
            tempInsn.ii = curVal.ii & (Bits(0, 1, 3, 23) | BitRange(28,32));
            if (curVal.ii == InsnTemp[XTA]) {
                insnBuf[i].ii =
                    insnBuf[i].ii ^ Bits(32, 34, 35);
                return;
            } else if (curVal.ii == InsnTemp[ITA]) {
                insnBuf[i].ii = insnBuf[i].ii | Bits(35);
                return;
            } else if ((curVal.ii == InsnTemp[NTR]) or
                       (tempInsn.ii == InsnTemp[UTC]) or
                       (tempInsn.ii == InsnTemp[WTC]) or
                       (tempInsn.ii == InsnTemp[VTM]))
                i = i + 1;
            else
                i = insnBufIdx + 1;
        }
    } /* 4150 */
    if (curInsn.ii == InsnTemp[UTC])
        return;
    if (curInsn.ii < macro) {
        form1Insn(noElide ? curInsn.ii | insnNoElide : curInsn.ii);
        tempInsn.ii = curInsn.ii & BitRange(28,32);
        // Control comes back to the next word after a call and after an
        // extracode, 050..077.
        if ((tempInsn.ii == 03100000) or /* VJM */
            ((curInsn.ii & 02000000) == 0 and (curInsn.ii & 0770000) >= 0500000))
            {
                padToLeft();
                prevOpcode = 1;
            };
        return;
    }
    if (curInsn.ii >= 3*macro) {
        curInsn.ii = curInsn.ii - (3*macro);
        if (curInsn.ii >= 4096) {
            cond = true;
            curInsn.ii = curInsn.ii - 4096;
        } else {
          cond = false;
        }
        i = BOOLPAIR + cond;
        tempInsn.ii = cond ? -1 : 1;
        if (curInsn.ii == 0) {
            padToLeft();
            form1Insn(InsnTemp[UZA] + moduleOffset + 1);
        } else if (not (objHalfIdx & 1)) {
            form1Insn(InsnTemp[UTC]);
        }
        form1Insn(InsnTemp[UTC] + getValueOrAllocSymtab(tempInsn.ii));
        if (curInsn.ii) {
            if (not F3413())
                error(211);
            fixup(0, lab->code);
            // Defined: else the label left open at the end is this one.
            lab->offset = moduleOffset;
        }
        form1Insn(KXTA + i);
        return;
    }; /* 4230 */
    if (curInsn.ii >= 2*macro) {
        lab = reinterpret_cast<OneInsn*>(ptr(curInsn.ii - (2*macro)));
        fixup(0, lab->code);
        lab->offset = moduleOffset;
    } else {
        curInsn.ii = curInsn.ii - macro;
        // The opcode and the register field: VZM and V1M name a register.
        curVal.ii = curInsn.ii & (Bits(0, 1, 3) | BitRange(24,32));
        jumpType = curVal.ii;
        curVal.ii = (Bits(0, 1, 3) | BitRange(33,47)) & curInsn.ii;
        lab = reinterpret_cast<OneInsn*>(ptr(curVal.ii));
        formJump(lab->code);
        jumpType = InsnTemp[UJ];
        return;
    }
} /* processInsn */

void genOneOp() {
    bool noElide = false;
    int64_t bufMark = 0;
    int64_t i, dest, bufPos;
    OneInsnPtr firstLab;
    Word tempInsn;
    OneInsnPtr elt;
    bool cond;
    if (insnList == NULL)
        return;
    usedRegs = usedRegs | insnList->regsused;
    elt = insnList->head;
    insnBufIdx = 1;
    if (elt == NULL)
        return;
    labels = NULL;

    while (elt) {
        tempInsn.ii = elt->code;
        bufPos = tempInsn.ii -  macro;
        curInsn.ii = elt->offset;
        // Read before the node is stepped past, applied after its
        // instruction is buffered.
        noElide = (elt->mode & mdNoElide) != 0;
        bufMark = insnBufIdx;
        switch (elt->mode & 7) {
        case 0: break;
        case 1: if (arithMode != 1) {
                addInsnToBuf(KNTR+7);
                arithMode = 1;
            } break;
        case 2:
            arithMode = 1;
            break;
        case 3: if (arithMode != 2) {
                addInsnToBuf(InsnTemp[NTR]);
                arithMode = 2;
            } break;
        case 4:
            arithMode = 2;
            break;
        }; /* case */
        elt = elt->next;
        if (bufPos >= 0) {
            switch (bufPos) {
            case 21:
                goto L3556;
            case 0:
                addJumpInsn(InsnTemp[UZA]);
                break;
            case 1:
                addJumpInsn(InsnTemp[U1A]);
                break;
            case mcREGJUMP:
                tempInsn.ii = curInsn.ii / 4096;
                curInsn.ii = curInsn.ii % 4096;
                addJumpInsn((tempInsn.ii & 1 ? KV1M : KVZM) +
                            indexreg[tempInsn.ii / 2]);
                break;
            case 2: {
                  tempInsn.ii = curInsn.ii % 4096;
                  curInsn.ii = curInsn.ii / 4096;
                  addJumpInsn(InsnTemp[UJ]);
                  curInsn.ii = tempInsn.ii;
L3556:
                  if (F3413())
                      addInsnToBuf(2*macro+ord(lab));
                  else
                      error(206);
            } break;
            case 3: {
                  tempInsn.ii = curInsn.ii % 4096;
                  curInsn.ii = curInsn.ii / 4096;
                  cond =  F3413();
                  firstLab = lab;
                  curInsn.ii = tempInsn.ii;
                  cond = cond && F3413();
                  if (cond) {
                      lab->code = macro;
                      lab->offset = ord(firstLab);
                  }
                  else
                      error(207);
            } break;
            case 20:
                addInsnToBuf(3*macro + curInsn.ii);
                break;
            case 4: {
                if ((insnBuf[insnBufIdx-1].ii & (BitRange(21,23)|BitRange(28,35))) == Bits())
                    insnBuf[insnBufIdx-1].ii = insnBuf[insnBufIdx-1].ii | Bits(35);
                else
                    addInsnToBuf(KXTA+SP);
            } break;
            case 5:
                /*blk*/ {
                if (elt) {
                    tempInsn.ii = elt->code;
                    if ((tempInsn.ii & (BitRange(21,23)|BitRange(28,35))) == Bits(32)) {
                        elt->code =
                            tempInsn.ii - InsnTemp[XTA] + InsnTemp[XTS];
                        break; // exit blk
                    }
                };
                addInsnToBuf(KATX+SP);
            } break;
            case mcACC2ADDR:
                add2InsnsToBuf(KATI+14, KUTC+I14);
                break;
            case mcSTK2ADDR:
                /* The same, for a call whose argument 1 is on the stack:
                   STI takes the address and pops the argument back. */
                add2InsnsToBuf(KSTI+14, KUTC+I14);
                break;
            case mcMULTI: {
                addInsnToBuf(getHelperProc(7));        /* C/MI */
            } break;
            case mcADDSTK2REG:
                add2InsnsToBuf(KWTC+SP, KUTM+indexreg[curInsn.ii]);
                break;
            case mcADDACC2REG:
                add2InsnsToBuf(KATI+14, KMADDJ+I14 + curInsn.ii);
                break;
            case 14:
                add2InsnsToBuf(indexreg[curInsn.ii] + KVTM, KITA + curInsn.ii);
                break;
            case mcPOP2ADDR: {
                addInsnToBuf(KVTM+I14);
                add2InsnsToBuf(KXTA+SP, KATX+I14);
            } break;
            case 22: {
                add2InsnsToBuf(KVTM+I14, KXTA+I14);
                  curVal.ii = 040077777;
                  add2InsnsToBuf(allocSymtab(curVal.ii) + (KXTS+SP),
                                 KAAX+curInsn.ii);
                  add2InsnsToBuf(KAEX+SP, KATX+I14);
            } break;
            case mcMALLOC:
            /* MALLOC(N): N is in ACC (placed there by prepLoad).
               Move N to register 14 and invoke the heap-allocator
               helper #13, which returns the newly
               allocated pointer in ACC.  Same calling convention as
               the NEW system procedure. */
                add2InsnsToBuf(KATI+14, getHelperProc(13));
                break;
            }; /* case */
        } else { /* 4003 */
            if (has(tempInsn.ii, 28)) {
                addInsnToBuf(getValueOrAllocSymtab(curInsn.ii)+tempInsn.ii);
            } else {
                curVal.ii = curInsn.ii & 077777;
                if (curVal.ii < 2048)
                    addInsnToBuf(tempInsn.ii + curInsn.ii);
                else
                    if ((curVal.ii >= 28672) or (curVal.ii < 4096)) {
                        addInsnToBuf(
                            allocSymtab((curVal.ii | 040000000) & halfWord)
                            + tempInsn.ii - 28672);
                    } else {
                        add2InsnsToBuf(getValueOrAllocSymtab(curVal.ii)
                                       + InsnTemp[UTC], tempInsn.ii);
                    }
            }
        }
        if (noElide and (insnBufIdx != bufMark))
            insnBuf[insnBufIdx-1].ii = insnBuf[insnBufIdx-1].ii | insnNoElide;
    }; /* 4037 */
    insnBufIdx = insnBufIdx-1;

    for (bufPos = insnBufIdx; bufPos >= 1; --bufPos) {
        curInsn = insnBuf[bufPos];
        if ((curInsn.ii == InsnTemp[NTR]) or
            (curInsn.ii == KNTR+7)) {
            dest = bufPos - 1;
            cond = false;
            while (dest >= 1) {
                tempInsn.ii = insnBuf[dest].ii & BitRange(28,32);
                if ((tempInsn.ii != KUTC) and (tempInsn.ii != KWTC))
                    break;
                dest = dest-1;
            };

            dest = dest + 1;
            if (dest != bufPos) {
                for (i = bufPos-1;  i >= dest; --i) {
                    insnBuf[i+1] = insnBuf[i];
                }
            }
            insnBuf[dest] = curInsn;
        } /* 4103 */
    }
    for (bufPos = 1; bufPos <= insnBufIdx; ++bufPos)
        processInsn(bufPos);

    insnList = NULL;
    while (labels) {
        if (labels->offset == 0) {
            jumpTarget = labels->code;
            return;
        } else
            labels = labels->next;
    }
    liveRegs = liveRegs & ~ usedRegs;
} /* genOneOp */

void addToInsnList(int64_t insn)
{
    OneInsnPtr elt = new OneInsn;
    elt->next = NULL;
    elt->mode = 0;
    elt->code = insn;
    elt->offset = 0;
    if (insnList->tail == NULL)
        insnList->head = elt;
    else
        insnList->tail->next = elt;
    insnList->tail = elt;
}

void addInsnAndOffset(int64_t insn, int64_t insnOff)
{
    addToInsnList(insn);
    insnList->tail->offset = insnOff;
}

void prependToInsnList(int64_t insn)
{
    OneInsnPtr elt = new OneInsn;
    elt->next = insnList->head;
    elt->mode = 0;
    elt->code = insn;
    elt->offset = 0;
    if (insnList->head == NULL)  {
        insnList->tail = elt;
    }
    insnList->head = elt;
}

// Extract the packed field described by insnList->shift/width out of the
// word that is already in the accumulator, and mark the list a plain word.
// Both of prepLoad's arms need this: an addressable operand loads its word
// first, while a value -- a function result, a ternary -- is in ACC from the
// start.  Leaving the second case out is what made `f(x).packedfield` yield
// the whole word.
void genSliceExtract()
{
    Kind valKind;
    bool isSimple;
    int64_t sh, wd, ends;

    valKind = (Kind)(insnList->typ.p.pk);
    isSimple = valKind < kindArray or
               (valKind == kindStruct and insnList->typ.rep()->lsbord);
    sh = insnList->shift;
    wd = insnList->width;
    ends = sh + wd;
    if (isSimple) {
// The commented out optimization is specific to the original BESM-6
// without a barrel shifter; it is not needed here.
//      if (30 < sh) {
//          addToInsnList(ASN64-48 + sh);
//          addToInsnList(KYTA);
//      } else {
            if (sh)
                addToInsnList(ASN64 + sh);
//      }
        if (ends != 48) {
            curVal.ii = MASK48 >> (48 - wd);
            addToInsnList(KAAX+getFCSToffset());
        }
    } else {
        if (ends != 48)
            addToInsnList(ASN64-48 + ends);
        curVal.ii = shl48(MASK48, 48 - wd);
        addToInsnList(KAAX+getFCSToffset());
    }
    insnList->st = stWORD;
} /* genSliceExtract */

void prepLoad()
{
    int64_t helper, baseReg, disp;
    TPtr valueType;
    Kind valKind;
    state storage;
    bool isSimple;

    valueType = insnList->typ;
    switch (insnList->ilm) {
        case ilCONST: {
            curVal.ii = insnList->payload.ii;
            if (typeSize(valueType) == 1) {
                addToInsnList(curInsnTemplate + getFCSToffset());
            } else {
                addToInsnList(InsnTemp[UTC] +
                    allocSymtab((macro * 074001 + curVal.ii) & 0777777777777L));
                addToInsnList(curInsnTemplate);
            }
        } break;
        case ilLVAL: {
            helper = insnList->addrmd;
            baseReg = insnList->payload.ii;
            disp = insnList->disp;
            if (15 < helper) {
                /* empty */
            } else if (helper == 15) {
                addToInsnList(macro + mcACC2ADDR);
            } else {
                helper = indexreg[insnList->addrmd];
                if ((baseReg == 0) and (insnList->st == stWORD)) {
                    addInsnAndOffset(helper + curInsnTemplate,
                                     disp);
                    break;
                } else {
                    addToInsnList(helper + InsnTemp[UTC]);
                }
            }
            storage = insnList->st;
            if (storage == stWORD) {
                addInsnAndOffset(baseReg + curInsnTemplate, disp);
            } else if (storage == stSLICE) {
                if ((disp != baseReg) or
                    (helper != 15) or
                    (baseReg))
                    addInsnAndOffset(baseReg + InsnTemp[XTA],
                                     disp);
                genSliceExtract();
            } else {
                valKind = (Kind)(valueType.p.pk);
                if (valKind < kindArray or
                    (valKind == kindStruct and valueType.rep()->lsbord)) {
                    isSimple = true;
                } else {
                    isSimple = false;
                }
                addToInsnList(getHelperProc(insnList->shift ? 41 /* "C/LDB" */ :
                    isSimple ? 20 /* "C/LDAR" */ : 14 /* "C/RR" */));
                insnList->tail->mode = 1;
            }
        } // FALLTHRU
        case ilRVAL: {
            // A value already in ACC can still be a slice: GETFIELD on a
            // function result records shift/width without an address to
            // load from.  genSliceExtract clears st, so the fallthrough
            // from ilLVAL cannot extract twice.
            if (insnList->st == stSLICE)
                genSliceExtract();
            if (forValue and (valueType == BooleanType) and
                has(insnList->regsused, 16))
                addToInsnList(KAEX+E1);
        } break;
        case ilCOND: {
            // A chain with jumps of its own is a value here even in a
            // condition: an operand of arithmetic, say.
            if (forValue or insnList->payload.ii)
                addInsnAndOffset(macro+mcCOND2INT,
                                 has(insnList->regsused, 16)*010000 + insnList->payload.ii);
        } break;
    } /* case */
    insnList->ilm = ilRVAL;
    insnList->st = stWORD;      // the value is a plain word in ACC now
    insnList->regsused = insnList->regsused | Bits(0L);
} /* prepLoad */

void push()
{
    prepLoad();
    addToInsnList(macro + mcPUSH);
}

static int64_t getOffset()
{
    return insnList->disp & 077777;
} /* getOffset */

void setAddrTo(int64_t reg)
{
    Word symVal;
    int64_t addrMode, opCode, baseReg, symSeg,
        addrOff, regField;

    addrMode = insnList->addrmd;
    opCode = InsnTemp[VTM];
    regField = indexreg[reg];
    baseReg = insnList->payload.ii;
    insnList->regsused = insnList->regsused | Bits(reg);
    if (insnList->ilm == ilCONST) {
        curVal = insnList->payload;
        symSeg = strSym;          /* a wide one is a string: its number */
        if (typeSize(insnList->typ) == 1) {
            int64_t where = openPool();
            toPool(curVal.ii);
            backToText();
            curVal.ii = where;
            symSeg = 074001;
        }
        addrOff = curVal.ii;
        goto L4654;
    } else if (addrMode == 18) {
L4650:      addrOff = getOffset();
        if (baseReg == indexreg[1]) {
            symSeg = 074003;
L4654:
            symVal.ii = macro * symSeg + addrOff;
            addrOff = allocSymtab(symVal.ii & 0777777777777L);
            addToInsnList(regField + opCode + addrOff);
        } else if (baseReg) {
            addInsnAndOffset(baseReg + InsnTemp[UTC], addrOff);
            addToInsnList(regField + opCode);
        } else {
            addInsnAndOffset(regField + opCode, addrOff);
        }
    } else if (addrMode == 17) {
        addrOff = getOffset();
        baseReg = insnList->disp;
        symSeg = insnList->tail->code - InsnTemp[UTC];
        if (baseReg) {
            symVal.ii = macro * symSeg + baseReg;
            symSeg = allocSymtab(symVal.ii & 0777777777777L);
        }
        insnList->tail->code = regField + symSeg + opCode;
    } else if (addrMode == 16) {
        addrOff = getOffset();
        if (baseReg)
            addToInsnList(baseReg + InsnTemp[UTC]);
        addInsnAndOffset(regField + opCode, addrOff);
    } else if (addrMode == 15) {
        addToInsnList(InsnTemp[ATI] + reg);
        opCode = InsnTemp[UTM];
        goto L4650;
    } else {
        addToInsnList(indexreg[addrMode] + InsnTemp[UTC]);
        goto L4650;
    }
    insnList->ilm = ilLVAL;
    insnList->addrmd = reg;
    insnList->disp = 0;
    insnList->payload.ii = 0;
} /* setAddrTo */

void prepStore()
{
    int64_t addrMode, shift, topBit;
    bool accUsed, simpleTyp;
    state storage;
    Kind valKind;

    addrMode = insnList->addrmd;
    if (15 < addrMode) {
        /* nothing? */
    } else if (addrMode == 15)  {
        addToInsnList(macro + mcACC2ADDR);
    } else {
        addToInsnList(indexreg[addrMode] + InsnTemp[UTC]);
    }
    accUsed = has(insnList->regsused, 0);
    storage = insnList->st;
    if ((storage != stWORD) or accUsed)
        prependToInsnList(macro + mcPUSH);
    if (storage == stWORD) {
        if (accUsed)  {
            addInsnAndOffset(insnList->payload.ii + InsnTemp[UTC],
                             insnList->disp);
            addToInsnList(macro+mcPOP2ADDR);
        } else {
            addInsnAndOffset(insnList->payload.ii, insnList->disp);
        }
    } else {
        valKind = (Kind)(insnList->typ.p.pk);
        addrMode = typeBits(insnList->typ);
        simpleTyp = (valKind < kindArray) or
            ((valKind == kindStruct) and insnList->typ.rep()->lsbord);
        if (storage == stSLICE) {
            shift = insnList->shift;
            topBit = shift + insnList->width;
            if (simpleTyp)  {
                if (shift)
                    prependToInsnList(ASN64 - shift);
            } else {
                if (topBit != 48)
                    prependToInsnList(ASN64 + 48 - topBit);
            }
            addInsnAndOffset(InsnTemp[UTC] + insnList->payload.ii,
                             insnList->disp);
            // binary negation of [(48-topBit)..(47 -shift)]
            curVal.ii = shl48(MASK48, topBit) | (MASK48 >> (48 - shift));
            addInsnAndOffset(macro+mcPCKSTORE, getFCSToffset());
        } else {
            if (not simpleTyp) {
                shift = (insnList->width - addrMode);
                if (shift)
                    prependToInsnList(ASN64 - shift);
                prependToInsnList(InsnTemp[YTA]);
                prependToInsnList(ASN64 - addrMode);
            }
            addToInsnList(getHelperProc(insnList->shift ?
                              42 /* "C/STB" */ : 22 /* "C/STAR" */));
            insnList->tail->mode = 1;
        }
    }
} /* prepStore */

/* Rotate a 48-bit set left/right by `amt` (negative = left). Matches
   `shift`; the exp-normalization of `amt` is a host no-op. */
int64_t shift(int64_t val, int64_t amt)
{
    int64_t i;
    int64_t ret = Bits();
    for (i = 0; i <= 47; ++i)
        if (has(val, i - amt))
            ret = ret | Bits(i);
    return ret;
}

ExprPtr stripIdx(ExprPtr idx, int64_t &offset);

void startLVal()
{
    prepLoad();
    insnList->ilm = ilLVAL;
    insnList->st = stWORD;
    insnList->disp = 0;
    insnList->payload.ii = 0;
    insnList->addrmd = 18;
} /* startLVal */

void genDeref()
{
    Word addrMode, disp;

    /* The optimised path manipulates addrmd/disp/payload, which only carry
       meaning for ilLVAL operands; for ilRVAL fall through to mcACC2ADDR. */
    if (insnList->ilm == ilLVAL and (
            (insnList->st == stWORD) or
            (insnList->st == stSLICE and
             insnList->shift == 0))) {
        addrMode.ii = insnList->addrmd;
        disp.ii = insnList->disp;
        if (addrMode.ii == 18 or addrMode.ii == 16) {
L5220:          addInsnAndOffset((insnList->payload.ii + InsnTemp[WTC]), disp.ii);
        } else {
            if (addrMode.ii == 17) {
                if (disp.ii == 0) {
                    insnList->tail->code = insnList->tail->code +
                        InsnTemp[XTA];
                } else
                    goto L5220;
            } else if (addrMode.ii == 15) {
                addToInsnList(macro + mcACC2ADDR);
                goto L5220;
            } else {
                addInsnAndOffset((indexreg[addrMode.ii] + InsnTemp[WTC]),
                                 disp.ii);
            }
        }
    } else {
        // A right-aligned pointer field needs no extraction in this mode
        // either: mcACC2ADDR is ATI, which takes A[15:1], exactly the
        // bits WTC takes above.  Without this, prepLoad's stSLICE arm
        // would emit a redundant shift/mask first.
        if (insnList->st == stSLICE and insnList->shift == 0)
            insnList->st = stWORD;
        startLVal();
        addToInsnList(macro + mcACC2ADDR);
    }
    insnList->disp = 0;
    insnList->payload.ii = 0;
    insnList->addrmd = 16;
    insnList->st = stWORD;
} /* genDeref */

void negateCond()
{
    if (insnList->ilm == ilCONST) {
        insnList->payload.ii = not insnList->payload.ii;
    } else {
        insnList->regsused = insnList->regsused ^ Bits(16);
    }
} /* negateCond */

/* An lvalue whose address is reached without touching the accumulator and
   without side effects: a plain variable, a dereference of one, a field of
   such an lvalue, or an element at a variable index.  genRMWAssign may walk
   one of these twice instead of materializing its address on the stack.
   The element case does not look at the base for the same reason the field
   case does not add code: reaching it only adjusts the displacement.
   A pinned base (NOOP) is the cheapest of all -- genFullExpr answers it with
   a bare descriptor, and at most a WTC/VTM reload for a base sharing the
   fallback register, neither of which touches the accumulator -- but only on
   that path: the arm that finds the register no longer live rebuilds the
   address from expr2, which does cost instructions and the accumulator. */
bool isCheapLval(ExprPtr e)
{
    int64_t idxOffset;
    switch (e->op) {
    case GETVAR:   return true;
    /* The INTPLUS arm lets genRMWAssign walk p[c] and p[i], p a register
       pointer, twice rather than save the address: p[i]++ is five
       instructions.  Dropping it costs only speed, and saves 16 words of the
       native image (README, "Calls and frames"). */
    case DEREF:    return e->expr1->op == GETVAR or isRegPtr(e->expr1) or
                          (e->expr1->op == INTPLUS and
                           isRegPtr(e->expr1->expr1) and
                           (e->expr1->expr2->op == GETENUM or
                            (e->expr1->expr2->op == GETVAR and
                             e->expr1->expr1->expr1->vt.typ.p.psize == 0)));
    case GETFIELD: return isCheapLval(e->expr1);
    case GETELT:   return stripIdx(e->expr2, idxOffset)->op == GETVAR;
    case NOOP:     return e->vt.typ.p.psize != 0
                       or has(liveRegs, e->vt.typ.p.pad);
    default:       return false;
    }
} /* isCheapLval */

/* True when the value about to be branched on reached the accumulator through
   a load, or an ITA, which sets the logical omega too (ADDROF ends in one, or
   in a load), so omega already means "is it zero".  Anything else leaves whatever
   omega the arithmetic set, which is a sign test, and needs an AEX to fix it.
   NOTOP only flips the polarity bit -- a do-while wraps its condition in one
   -- and a comma answers with its right operand, so look under both. */
bool omegaIsZeroTest(ExprPtr e)
{
    while (true) {
        if (e->op == NOTOP)
            e = e->expr1;
        else if (e->op == COMMAOP)
            e = e->expr2;
        else
            break;
    }
    return e->vt.typ == BooleanType or
           has((BitRange(SHLEFT, SETOR) | BitRange(GETELT, ALNUM) |
                Bits(ADDROF)), e->op);
}

/* The register of a register pointer that is all the list does, `ita r' with
   r in 2..6, else 0: VZM and V1M test the register itself. */
int64_t regAlone()
{
    int64_t code = insnList->head ? insnList->head->code : 0;
    if (insnList->ilm == ilRVAL and insnList->head == insnList->tail and
        KITA + 2 <= code and code <= KITA + 6)
        return code - KITA;
    return 0;
} /* regAlone */

/* Load one && / || operand and leave omega meaning "is it zero", for the
   conditional jump genBoolAnd is about to emit on it.  Same two obligations
   formOperator(BRANCH) has: a load must survive the peephole, and a value
   that did not come from one needs the AEX. */
void prepBoolArg(ExprPtr e)
{
    if (regAlone())
        return;
    bool wasLval = insnList->ilm == ilLVAL;
    prepLoad();
    if (wasLval)
        insnList->tail->mode = insnList->tail->mode | mdNoElide;
    else if (not omegaIsZeroTest(e))
        addToInsnList(KAEX);
} /* prepBoolArg */

void genFullExpr(ExprPtr exprToGen);

static void genHelper(InsnList * otherIns)
{
    push();
    saved = insnList;
    insnList = otherIns;
    prepLoad();
    addToInsnList(getHelperProc(nextInsn));
    insnList->regsused = insnList->regsused | saved->regsused | BitRange(11,14);
    saved->tail->next = insnList->head;
    insnList->head = saved->head;
} /* genHelper */

static void prepMultiWord(InsnList * otherIns)
{
    bool uses12;
    InsnList * first;

    uses12 = has(otherIns->regsused, 12);
    setAddrTo(12);
    if (uses12) {
        addToInsnList(KITA+12);
        addToInsnList(macro + mcPUSH);
    }
    first = insnList;
    insnList = otherIns;
    setAddrTo(14);
    if (uses12) {
        addToInsnList(macro + mcPOP);
        addToInsnList(KATI+12);
    }
    first->regsused = insnList->regsused | first->regsused;
    first->tail->next = insnList->head;
    first->tail = insnList->tail;
    insnList = first;
} /* prepMultiWord */

static void tryFlip(bool commutes, InsnList * otherIns)
{
    int64_t how;
    InsnList * rhsList;

    if (not has(otherIns->regsused, 0)) {
        how = 0;
    } else if (not has(insnList->regsused, 0)) {
        how = commutes + 1;
    } else {
        how = 3;
    }
    switch (how) {
    case 0: {
L100:     prepLoad();
      saved = insnList;
      insnList = otherIns;
      curInsnTemplate = nextInsn;
      prepLoad();
      curInsnTemplate = InsnTemp[XTA];
    } break;
    case 1:
        if (nextInsn == InsnTemp[SUB]) {
            nextInsn = InsnTemp[RSUB];
            goto L22;
        } else
            goto L33;
        break;
    case 2: {
L22:        saved = insnList;
        insnList = otherIns;
        otherIns = saved;
        goto L100;
    } break;
    case 3: {
L33:        prepLoad();
        addToInsnList(indexreg[15] + nextInsn);
        rhsList = insnList;
        insnList = otherIns;
        push();
          saved = insnList;
          insnList = rhsList;
    } break;
    }; /* case */
    insnList->tail->mode = 0;
    saved->tail->next = insnList->head;
    insnList->head = saved->head;
    insnList->regsused = insnList->regsused | Bits(0L);
} /* tryFlip */

/* The jump on one side of && or ||, to label: on a register pointer alone,
   `ita r', a VZM or V1M on its register in place of the load. */
static void boolJump(bool neg, int64_t label)
{
    int64_t reg = regAlone();
    if (reg) {
        insnList->head = insnList->tail = NULL;
        addInsnAndOffset(macro + mcREGJUMP, 010000 * (2 * reg + neg) + label);
    } else
        addInsnAndOffset(macro + neg, label);
} /* boolJump */

static void genBoolAnd(ExprPtr exprToGen, InsnList * otherIns)
{
    /* A one-constant pair still takes the ordinary chain path. OROP has
       already negated both lists before calling here, and a constant
       right operand must not discard the left operand's side effects.
       The chain also normalizes a surviving nonzero operand to Boolean 1.
       Two constants fold in mkExprFold. */
    bool lhsNeg, rhsNeg, oldFVal;
    int64_t lhsLab, rhsLab, joinLab;
    InsnList * lhsList;
    Word allRegs;

    lhsNeg = has(insnList->regsused, 16);
    rhsNeg = has(otherIns->regsused, 16);
    joinLab = condLabCnt;
    condLabCnt = condLabCnt + 1;
    oldFVal = forValue;
    forValue = false;
    if (insnList->ilm == ilCOND) {
        lhsLab = insnList->payload.ii;
    } else {
        lhsLab = 0;
        prepBoolArg(exprToGen->expr1);
    }
    if (otherIns->ilm == ilCOND)
        rhsLab = otherIns->payload.ii;
    else
        rhsLab = 0;
    allRegs.ii = insnList->regsused | otherIns->regsused;
    lhsList = insnList;
    if (rhsLab == 0) {
        insnList = otherIns;
        prepBoolArg(exprToGen->expr2);
        otherIns = insnList;
        insnList = lhsList;
    }
    if (lhsLab == 0) {
        if (rhsLab == 0) {
            boolJump(lhsNeg, joinLab);
            lhsList = insnList;
            insnList = otherIns;
            boolJump(rhsNeg, joinLab);
        } else {
            if (rhsNeg) {
                boolJump(lhsNeg, joinLab);
                lhsList = insnList;
                insnList = otherIns;
                addInsnAndOffset(macro + mcJUMP,
                                 010000 * joinLab + rhsLab);
            } else {
                boolJump(lhsNeg, rhsLab);
                joinLab = rhsLab;
                lhsList = insnList;
                insnList = otherIns;
            }
        }
    } else {
        if (rhsLab == 0) {
            if (lhsNeg) {
                addInsnAndOffset(macro + mcJUMP,
                                 010000 * joinLab + lhsLab);
                lhsList = insnList;
                insnList = otherIns;
                boolJump(rhsNeg, joinLab);
            } else {
                lhsList = insnList;
                insnList = otherIns;
                boolJump(rhsNeg, lhsLab);
                joinLab = lhsLab;
            }
        } else {
            if (lhsNeg) {
                if (rhsNeg) {
                    addInsnAndOffset(macro + mcJUMP,
                                     010000 * joinLab + lhsLab);
                    lhsList = insnList;
                    insnList = otherIns;
                    addInsnAndOffset(macro + mcJUMP,
                                     010000 * joinLab + rhsLab);
                } else {
                    addInsnAndOffset(macro + mcJUMP,
                                     010000 * rhsLab + lhsLab);
                    lhsList = insnList;
                    insnList = otherIns;
                    joinLab = rhsLab;
                }
            } else {
                lhsList = insnList;
                insnList = otherIns;
                joinLab = lhsLab;
                if (rhsNeg)
                    addInsnAndOffset(macro + mcJUMP,
                                     010000 * lhsLab + rhsLab);
                else
                    addInsnAndOffset(macro + 3,
                                     010000 * lhsLab + rhsLab);
            }
        }
    }
    insnList->regsused = allRegs.ii & ~ Bits(16);
    lhsList->tail->next = insnList->head;
    insnList->head = lhsList->head;
    insnList->ilm = ilCOND;
    insnList->payload.ii = joinLab;
    forValue = oldFVal;
} /* genBoolAnd */


/* Ternary conditional CONDOP{cond, ALTERN{then, else}}: build one deferred
   ilRVAL chain (cond; UZA/U1A elseLab; then; UJ endLab; elseLab: else;
   endLab:) using the macro forward-jump/label machinery. */
static void genCondOp(ExprPtr exprToGen)
{
    ExprPtr altExpr;
    int64_t elseLab, endLab;
    InsnList * condChain, * thenChain;

    altExpr = exprToGen->expr2;
    elseLab = condLabCnt;
    condLabCnt = condLabCnt + 1;
    endLab = condLabCnt;
    condLabCnt = condLabCnt + 1;
    forValue = false;
    curExpr = exprToGen->expr1;
    (void) genFullExpr(curExpr);
    if (insnList->ilm == ilCOND and insnList->payload.ii) {
        if (has(insnList->regsused, 16))
            /* Set: an OR, which genBoolAnd built by De Morgan and
               negateCond flipped, so the embedded jumps fire on TRUE.
               Send the fall-through to elseLab and define payload here,
               where the then-branch starts. */
            addInsnAndOffset(macro + 2,
                             elseLab * 010000 + insnList->payload.ii);
        else
            /* Clear: an AND, whose short-circuit jumps already fire on
               FALSE, which is where elseLab wants them. */
            elseLab = insnList->payload.ii;
    } else {
        prepBoolArg(exprToGen->expr1);
        boolJump(has(insnList->regsused, 16), elseLab);
    }
    forValue = true;
    condChain = insnList;
    curExpr = altExpr->expr1;
    (void) genFullExpr(curExpr);
    prepLoad();
    addInsnAndOffset(macro + 2, endLab * 010000 + elseLab);
    thenChain = insnList;
    curExpr = altExpr->expr2;
    (void) genFullExpr(curExpr);
    prepLoad();
    addInsnAndOffset(macro + 21, endLab);
    condChain->tail->next = thenChain->head;
    condChain->tail = thenChain->tail;
    condChain->tail->next = insnList->head;
    condChain->tail = insnList->tail;
    // Bit 16 is not a register: it is the condition-polarity flag, and
    // each sub-chain's own is spent by the time it is folded in -- the
    // condition's by the UZA/U1A selected above, an arm's by the prepLoad
    // that materialized its value.  Carrying one into the composite would
    // tell the consumer that this ilRVAL is a negated condition, and
    // prepLoad or formOperator(BRANCH) would invert the ternary's value.
    // genBoolAnd and genComparison mask it off here for the same reason.
    condChain->regsused = (condChain->regsused | thenChain->regsused
                          | insnList->regsused | Bits(0)) & ~ Bits(16);
    insnList = condChain;
    insnList->typ = exprToGen->vt.typ;
    insnList->ilm = ilRVAL;
    insnList->st = stWORD;
} /* genCondOp */

/* RMWASSIGN(lhs, inner-op(rhs, NIL)): read-modify-write assignment; walk
   the lvalue once, push its address twice, then generate
   ASSIGNOP(stklval, op(stklval, rhs)) via the STKLVAL sentinel. */
static void genRMWAssign(ExprPtr exprToGen)
{
    ExprPtr innerNode, rhsExpr, lhsExpr, rmwLhs;
    ExprPtr synthOp, synthAsn;
    Operator innerOp;
    int64_t sliceShift, sliceWidth;

    lhsExpr = exprToGen->expr1;
    innerNode = exprToGen->expr2;
    innerOp = innerNode->op;
    rhsExpr = innerNode->expr1;
    if (not isCheapLval(lhsExpr)) {
        rhsMode = false;
        (void) genFullExpr(lhsExpr);
        rhsMode = true;
        // A slice (a packed member) keeps its shift and width in the
        // sentinel; the word's address is what goes on the stack.
        sliceShift = insnList->shift;
        sliceWidth = 0;
        if (insnList->st == stPACKED and sliceShift) {
            // A byte through a char pointer: the pointer in the accumulator
            // goes to a frame slot, which the sentinel, told by a negative
            // width, loads for the read and for the store alike.
            sliceShift = curRout.localSize;
            sliceWidth = -8;
            curRout.localSize = curRout.localSize + 1;
            if (curRout.sizeCount < curRout.localSize)
                curRout.sizeCount = curRout.localSize;
            addInsnAndOffset(curFrameRegTemplate, sliceShift);
        } else {
            if (insnList->st == stSLICE) {
                sliceWidth = insnList->width;
                insnList->st = stWORD;
            } else if (insnList->st != stWORD) {
                error(errVarTooComplex);
                return;
            }
            setAddrTo(14);
            addToInsnList(KITA + 14);
            addToInsnList(macro + mcPUSH);
            addToInsnList(KITA + 14);
            addToInsnList(macro + mcPUSH);
        }
        genOneOp();
        insnList = NULL;
        rmwLhs = mkExpr(STKLVAL, lhsExpr->vt.typ, NULL, NULL);
        rmwLhs->num1 = sliceShift;
        rmwLhs->num2 = sliceWidth;
    } else {
        rmwLhs = lhsExpr;
    }
    synthOp = mkExpr(innerOp, innerNode->vt.typ, rmwLhs, rhsExpr);
    synthAsn = mkExpr(ASSIGNOP, exprToGen->vt.typ, rmwLhs, synthOp);
    (void) genFullExpr(synthAsn);
} /* genRMWAssign */

/* Peel constant terms from a dynamic array index.  Pointer subscripts do not
   reach this helper: they are lowered to pointer arithmetic and DEREF before
   code generation.  A constant-only index stays intact so genGetElt can keep
   doing compile-time bounds checking against the declared bounds. */
ExprPtr stripIdx(ExprPtr idx, int64_t &offset)
{
    offset = 0;
    while (idx->op == INTPLUS or idx->op == INTMINUS) {
        ExprPtr c = idx->expr2;
        if (c->op == GETENUM and c->vt.typ == IntegerType) {
            int64_t value = rawIntToI64(c->lit);
            offset += idx->op == INTPLUS ? value : -value;
            idx = idx->expr1;
        } else if (idx->op == INTPLUS and
                   idx->expr1->op == GETENUM and
                   idx->expr1->vt.typ == IntegerType) {
            offset += rawIntToI64(idx->expr1->lit);
            idx = idx->expr2;
        } else {
            return idx;
        }
    }
    return idx;
} /* stripIdx */

// The element whose address is being taken: its last index may be the
// extent, the address one past the end.
static ExprPtr addrElt;

static void genGetElt(ExprPtr exprToGen)
{
    bool pastEnd = exprToGen == addrElt;
    int64_t idxReg, dimCnt, curDim, eltIdx, perWord, eltShift,
        lowBound, eltSize;
    InsnList insnCopy;
    InsnListPtr copyPtr, savedList;
    Word idxRegs, usedSet;
    bool accBusy, isPacked;
    TPtr eltTyp;
    ilmode idxMode;
    ExprPtr arrExpr, idxExpr, baseExpr;
    InsnListPtr getEltInsns[10];
    int64_t idxOffsets[10];

    dimCnt = 0;
    baseExpr = exprToGen;
    while (baseExpr->op == GETELT)
        baseExpr = baseExpr->expr1;
    if (baseExpr->op == GETVAR and baseExpr->id1 == flatMemVar) {
        /* A byte through a char pointer: the pointer in the accumulator, and
           a shift, which no packed element has here, to say that it is one. */
        (void) genFullExpr(exprToGen->expr2);
        prepLoad();
        insnList->ilm = ilLVAL;
        insnList->st = stPACKED;
        insnList->typ = CharType;
        insnList->addrmd = 16;
        insnList->disp = 0;
        insnList->payload.ii = 0;
        insnList->width = 8;
        insnList->shift = 1;
        insnList->regsused = insnList->regsused | Bits(0, 11, 12, 13) | Bits(14);
        return;
    }
    /* An array of chars that need not begin a word is reached through a char
       pointer; one that gets here was missed. */
    if (exprToGen->vt.typ.p.pk == kindArray and isCharBased(exprToGen->vt.typ) and
        not charAligned(exprToGen))
        error(206);
    arrExpr = exprToGen;
    while (arrExpr->op == GETELT) {
        idxExpr = stripIdx(arrExpr->expr2, idxOffsets[dimCnt]);
        (void) genFullExpr(idxExpr);
        getEltInsns[dimCnt] = insnList;
        dimCnt = dimCnt + 1;
        arrExpr = arrExpr->expr1;
    }
    (void) genFullExpr(arrExpr);
    savedList = insnList;
    insnCopy = *insnList;
    copyPtr = &insnCopy;
    idxRegs.ii = freeRegs;
    for (curDim = 0; curDim < dimCnt; ++curDim)
        idxRegs.ii = idxRegs.ii & ~ getEltInsns[curDim]->regsused;
    for (curDim = dimCnt - 1; curDim >= 0; curDim--) {
        eltTyp = insnCopy.typ.rep()->base;
        isPacked = insnCopy.typ.p.pad != 0;
        lowBound = 0;
        eltSize = typeSize(eltTyp);
        insnList = getEltInsns[curDim];
        idxMode = insnList->ilm;
        /* A literal index was deliberately not stripped: the declared size
           still governs the compile-time check.  Only a dynamic index uses
           an effective base after its constant terms have been peeled. */
        if (idxMode != ilCONST)
            lowBound -= idxOffsets[curDim];
        if (not isPacked)
            insnCopy.disp = insnCopy.disp - eltSize * lowBound;
        if (idxMode == ilCONST) {
            curVal = insnList->payload;
            // An extent of 0 is an extern array's unknown one.
            if (curVal.ii < lowBound or (insnCopy.typ.rep()->asize != 0 and
                insnCopy.typ.rep()->asize + (pastEnd and curDim == 0) <= curVal.ii))
                error(29); /* errIndexOutOfBounds */
            if (isPacked) {
                eltIdx = curVal.ii - lowBound;
                perWord = insnCopy.typ.rep()->perword;
                insnCopy.regsused = insnCopy.regsused | Bits(0L);
                insnCopy.disp = eltIdx / perWord + insnCopy.disp;
                eltShift = (perWord-1-eltIdx % perWord) *
                    insnCopy.typ.p.pad;
                switch (insnCopy.st) {
                case stWORD: insnCopy.shift = eltShift;
                    break;
                case stSLICE: insnCopy.shift = insnCopy.shift + eltShift +
                        typeBits(insnCopy.typ) - 48;
                    break;
                case stPACKED: error(errUsingVarAfterIndexingPackedArray);
                    break;
                } /* case */
                insnCopy.width = insnCopy.typ.p.pad;
                insnCopy.st = stSLICE;
            } /* 6116 */ else {
                insnCopy.disp = curVal.ii  * typeSize(eltTyp) +
                    insnCopy.disp;
            }
        } else { /* 6123*/
            if (eltSize != 1) {
                prepLoad();
                curVal.ii = typeSize(eltTyp) | Bits(0);
                addToInsnList(KMUL + getFCSToffset());
                insnList->tail->mode = 1;
                if (lowBound >= 0)
                    addToInsnList(KYTA+64);
                else
                    addToInsnList(macro + mcMULTI);
           }
            if (idxMode == ilCOND or
                (idxMode == ilLVAL and
                 insnList->st != stWORD))
                prepLoad();
           usedSet.ii = insnCopy.regsused | insnList->regsused;
           // Based on M14 with instructions of its own, a pin in a frame
           // slot reloading it: the base in M14, which the index must not
           // take the place of.
           if (insnCopy.addrmd == 18 and insnCopy.payload.ii == I14 and insnCopy.head) {
               insnCopy.addrmd = 14;
               insnCopy.payload.ii = 0;
           }
           if (not isPacked) {
               if (insnCopy.addrmd == 18) {
                    if (insnList->ilm == ilRVAL) {
                        insnCopy.addrmd = 15;
                    } else { /* 6200 */
                        insnCopy.addrmd = 16;
                        curInsnTemplate = InsnTemp[WTC];
                        prepLoad();
                        curInsnTemplate = InsnTemp[XTA];
                    }; /* 6205 */
                    insnCopy.tail = insnList->tail;
                    insnCopy.head = insnList->head;
                } else { /* 6211 */
                    if (insnCopy.addrmd >= 15) {
                        idxReg = minel(idxRegs.ii);
                        if (0 >= idxReg) {
                            idxReg = minel(freeRegs & ~ insnCopy.regsused);
                            if (0 >= idxReg)
                                idxReg = 9;
                        }
                        saved = insnList;
                        insnList = copyPtr;
                        usedSet.ii = usedSet.ii | Bits(idxReg);
                        if (insnCopy.addrmd == 15) {
                            addToInsnList(InsnTemp[ATI] + idxReg);
                        } else {
                            addToInsnList(indexreg[idxReg] + InsnTemp[VTM]);
                        }
                        insnCopy.addrmd = idxReg;
                        insnCopy.regsused = insnCopy.regsused | Bits(idxReg);
                        insnList = saved;
                    } else {
                            idxReg = insnCopy.addrmd;
                    } /* 6251 */
                    if (idxReg == 14) {
                        // The base in M14, which the index may need too (a pin
                        // in a frame slot is reloaded there) and moving it from
                        // the accumulator does: the index first, to a register
                        // of its own, then the base, then the sum.
                        prepLoad();
                        int64_t idxScr = minel(idxRegs.ii & ~Bits(14));
                        if (0 >= idxScr)
                            idxScr = 9;
                        addToInsnList(KATI + idxScr);
                        if (insnCopy.head) {
                            insnList->tail->next = insnCopy.head;
                            insnCopy.head = insnList->head;
                        } else {
                            insnCopy.head = insnList->head;
                            insnCopy.tail = insnList->tail;
                        }
                        usedSet.ii = usedSet.ii | Bits(idxScr);
                        saved = insnList;
                        insnList = copyPtr;
                        addToInsnList(KMADDJ + indexreg[idxScr] + 14);
                        insnList = saved;
                    } else if (has(insnList->regsused, idxReg)) {
                        push();
                        insnList->tail->next = insnCopy.head;
                        insnCopy.head = insnList->head;
                        insnList = copyPtr;
                        addInsnAndOffset(macro+mcADDSTK2REG, idxReg);
                    } else {
                         if (insnList->ilm == ilRVAL) {
                             addInsnAndOffset(macro+mcADDACC2REG, idxReg);
                         } else {
                             curInsnTemplate = InsnTemp[WTC];
                             prepLoad();
                             curInsnTemplate = InsnTemp[XTA];
                             addToInsnList(indexreg[idxReg] + InsnTemp[UTM]);
                         }
                         insnCopy.tail->next = insnList->head;
                         insnCopy.tail = insnList->tail;
                     }
                } /* 6305 */
           } else { /* 6306 */
                if (insnCopy.st == stWORD) {
                    prepLoad();
                    if (lowBound) {
                        curVal.ii = (0 - lowBound) & INT41_MASK;
                        addToInsnList(KADD+getFCSToffset());
                        insnList->tail->mode = 1;
                    }
                    accBusy = has(insnCopy.regsused, 0);
                    if (accBusy)
                        addToInsnList(macro + mcPUSH);
                    saved = insnList;
                    insnList = copyPtr;
                    setAddrTo(14);
                    if (accBusy)
                        addToInsnList(macro + mcPOP);
                    usedSet.ii = usedSet.ii | Bits(0, 10, 11, 13) | Bits(14);
                    insnCopy.st = stPACKED;
                    insnCopy.disp = 0;
                    insnCopy.payload.ii = 0;
                    insnCopy.width = insnCopy.typ.p.pad;
                    curVal.ii = insnCopy.width;
                    if (curVal.ii == 24)
                        curVal.ii = 7;
                    addToInsnList(allocSymtab(  /* c$00 */
                        (helperNames[21] | curVal.ii) << 24 | extSymMask)+(KVTM+I11));
                    insnCopy.addrmd = 16;
                    insnCopy.shift = 0;
                    saved->tail->next = insnCopy.head;
                    insnCopy.head = saved->head;
                } else {
                    error(errUsingVarAfterIndexingPackedArray);
                }
            } /* 6403 */
            insnCopy.regsused = usedSet.ii;
        }
        insnCopy.typ = eltTyp;
    } /* 6406 */
    insnList = savedList;
    *insnList = insnCopy;
} /* genGetElt */

/* The routines so far: one with a body is the label .Lr<n> (r1.pos). */
static int64_t routLabs;

/* A routine as an operand: an external by its name, one of the file's by the
   label at its entry, for the assembler to resolve. */
int64_t allocGlobalObject(IdentRecPtr arg)
{
    if ((arg->flags() & Bits(20, 21))) {
        int64_t sym = findExtern(arg->id);
        if (sym == 0) {
            curVal.ii = arg->id;
            sym = allocExtSymbol(extSymMask);
        }
        return sym;
    }
    return allocSymtab((macro * routSym + arg->r1.pos) & 0777777777777L);
}

/* The <besm6.h> intrinsics (doc/Intrinsics.md), their instructions in place
   of a call.  An argument is loaded into the accumulator; one that has to be
   in the instruction is a constant, or error 19. */
static void intrLoad(ExprPtr e)
{
    genFullExpr(e);
    prepLoad();
} /* intrLoad */

static int64_t intrConst(ExprPtr e, int64_t lo, int64_t hi)
{
    if (e->op != GETENUM or e->num1 < lo or e->num1 > hi) {
        error(19); /* errIntrinsicConstant */
        return lo;
    }
    return e->num1;
} /* intrConst */

/* The list now loading a value goes after first, which loaded one before it:
   that one is pushed, the push and the load fusing into an XTS. */
static void intrAfter(InsnListPtr first)
{
    prependToInsnList(macro + mcPUSH);
    if (first->tail) {
        first->tail->next = insnList->head;
        insnList->head = first->head;
    }
    insnList->regsused = insnList->regsused | first->regsused;
} /* intrAfter */

/* ext, mod and the extracodes name what they reach through the effective
   address: a small constant in the instruction, a larger one by UTC, and
   anything else in C off the stack, where it waits under the accumulator. */
static void intrAddressed(int64_t k, ExprPtr addr, ExprPtr acc)
{
    if (addr->op == GETENUM and addr->num1 >= 0 and addr->num1 <= 077777) {
        intrLoad(acc);
        if (addr->num1 < 04000) {
            addToInsnList(k + addr->num1);
        } else {
            addToInsnList(KUTC + getValueOrAllocSymtab(addr->num1));
            addToInsnList(k);
        }
    } else {
        intrLoad(addr);
        InsnListPtr first = insnList;
        intrLoad(acc);
        intrAfter(first);
        addToInsnList(KWTC + SP);
        addToInsnList(k);
    }
} /* intrAddressed */

static void genIntrinsic(ExprPtr call, int which)
{
    ExprPtr args = call->expr1;
    ExprPtr a = args ? args->expr2 : NULL;
    ExprPtr b = a and args->expr1 ? args->expr1->expr2 : NULL;
    ExprPtr c = b and args->expr1->expr1 ? args->expr1->expr1->expr2 : NULL;
    TPtr resTyp = call->id2->typ;
    insnList = new InsnList;
    insnList->head = NULL;
    insnList->tail = NULL;
    insnList->regsused = 0;
    switch (which) {
    case 1:     // ext
        intrAddressed(0330000, a, b);
        break;
    case 2:     // mod
        intrAddressed(0020000, a, b);
        break;
    case 3:     // stop: the halt, Format 2 033
        addToInsnList(03300000 + getValueOrAllocSymtab(intrConst(a, 0, 077777)));
        break;
    case 4:     // getpsw
        addToInsnList(KITA + 021);
        break;
    case 5:     // setpsw
        intrLoad(a);
        addToInsnList(KATI + 021);
        break;
    case 6:     // maskpsw: VTM with register 0 is the masked mode write
        addToInsnList(KVTM + getValueOrAllocSymtab(intrConst(a, 0, 077777)));
        break;
    case 7: case 8: case 9: case 10: case 11:
        // A op= x, x from the stack -- or from word 0 when it is 0.  apx,
        // aux, acx and anx are 020..023, arx 013.
    {
        int64_t op = which == 11 ? KARX : 0200000 + (which - 7) * 010000;
        if (b->op == GETENUM and b->num1 == 0) {
            intrLoad(a);
            addToInsnList(op);
        } else {
            intrLoad(b);
            InsnListPtr first = insnList;
            intrLoad(a);
            intrAfter(first);
            addToInsnList(op + SP);
        }
    }
        // arx leaves multiplicative omega; OR in word 0 puts logical back.
        if (which == 11)
            addToInsnList(KAOX);
        break;
    case 12:    // extracode: it sets M14
        intrAddressed(intrConst(a, 050, 077) << 12, b, c);
        insnList->regsused = insnList->regsused | Bits(14);
        break;
    }
    insnList->typ = resTyp;
    insnList->ilm = ilRVAL;
    insnList->st = stWORD;
    if (resTyp != NULL)
        insnList->regsused = insnList->regsused | Bits(0L);
} /* genIntrinsic */

static void genEntry(ExprPtr exprToGen)
{
    ExprPtr args, actual, calleeExp = NULL;
    IdentRecPtr callee = NULL;
    // needPush says the accumulator holds a value that has to be pushed
    // before another is loaded over it -- which is the same thing as "this is
    // not the first argument", and after the list the same thing again as
    // "argument 1 is on the stack" for the indirect call's tail macro.
    bool isProc, needPush, isIndir;
    int64_t calleeFl, nWords, tailMacro, slot;
    InsnListPtr prevList;
    TPtr routTyp, resTyp;
    SigPtr curSig;
    // A struct argument at least this wide is streamed onto the stack by
    // C/LNGPAR instead of by one load per word.  The call is three
    // instructions, or four where the struct is the first argument and has to
    // load word 0 itself, whatever the width; below this the unrolled run is
    // shorter.  The width is where size turns, not speed: C/LNGPAR runs about
    // three instructions per word against the unrolled one.
    const int64_t loopArgSz = 4;
    bool isVarArg;
    args = exprToGen->expr1;
    isIndir = exprToGen->op == INDCALL;
    if (not isIndir and intrinsicNo(exprToGen->id2->id)) {
        genIntrinsic(exprToGen, intrinsicNo(exprToGen->id2->id));
        return;
    }
    if (isIndir) {
        // Everything about the callee comes from the type it is reached
        // through: the result, the parameter list, and the flags that shape
        // the call.  Nothing is known about the registers the routine at the
        // other end uses, so every one of them counts as clobbered.
        calleeExp = exprToGen->expr2;
        routTyp = ptrBase(calleeExp->vt.typ);
        resTyp = routTyp.rep()->rresult;
        curSig = routTyp.rep()->rparams;
        calleeFl = routTyp.rep()->rflags | BitRange(0,15);
    } else {
        callee = exprToGen->id2;
        resTyp = callee->typ;
        curSig = callee->sig();
        /* Every scratch register: what the callee itself uses is not kept. */
        calleeFl = callee->flags() | BitRange(0,15);
    }
    isProc = (resTyp == NULL);
    isVarArg = has(calleeFl, 23);
    insnList = new InsnList;
    insnList->head = NULL;
    insnList->tail = NULL;
    insnList->typ = resTyp;
    /* The display registers the callee names are not the caller's business:
       calleeSaved is put back before the call returns.  Leaving them in
       regsused would fold them into usedRegs when the list is emitted, and
       genOneOp would then take a base pinned there out of liveRegs. */
    insnList->regsused = ((calleeFl & ~ calleeSaved) | BitRange(7,15))
                         & (BitRange(0,8)|BitRange(10,15));
    insnList->ilm = ilRVAL;
    insnList->st = stWORD;      // prepLoad reads st on every ilRVAL list
    /* C's convention: every argument in its own words, pushed in the order
       written, the last word left in the accumulator and M14 counting them
       down from zero.  A tail actual is one word like any other. */
    needPush = false;
    nWords = 0;
    /* A result wider than a word is written by the callee into a frame
       temporary of this statement, whose address is passed ahead of the
       arguments; the call's value is then that temporary. */
    int64_t tmpOff = -1;
    if (not isProc and typeSize(resTyp) > 1) {
        int64_t &localSize = curRout.localSize;
        int64_t &sizeCount = curRout.sizeCount;
        IdentRecPtr tmp = besm6_alloc_record<IdentRec>(offsetof(IdentRec, szIdent));
        tmpOff = localSize;
        localSize = localSize + typeSize(resTyp);
        if (sizeCount < localSize)
            sizeCount = localSize;
        tmp->pck.offset = curFrameRegTemplate;
        tmp->pck.cl = VARID;
        tmp->typ = resTyp;
        tmp->value() = tmpOff;
        prevList = insnList;
        (void) genFullExpr(mkExpr(GETVAR, resTyp, (ExprPtr)tmp, NULL));
        setAddrTo(14);
        addToInsnList(KITA+14);
        nWords = 1;
        needPush = true;
        insnList->regsused = insnList->regsused | prevList->regsused;
    }
    while (args) {
        actual = args->expr2;
        args = args->expr1;
        prevList = insnList;
        (void) genFullExpr(actual);
        // The formal says how many argument slots the actual fills, since it
        // is the formal that laid the callee's frame out.  One wider than a
        // word claims that many, and the struct's own words go into them:
        // passed by value in the literal sense.  Each push fuses with the
        // load that follows it into an XTS, and the last word is left in the
        // accumulator, where an argument of one word would have been.
        // A formal one word wide takes an address instead of a value when the
        // value does not fit one.
        if (isVarArg and curSig and curSig->next == NULL)
            curSig = NULL;      // the marker: the rest is the tail
        nWords = nWords + (curSig ? typeSize(curSig->ptyp) : 1);
        if (curSig == NULL or typeSize(curSig->ptyp) == 1) {
            if (typeSize(insnList->typ) == 1) {
                prepLoad();
            } else {
                setAddrTo(14);
                addToInsnList(KITA+14);
            }
        } else if (typeSize(curSig->ptyp) < loopArgSz) {
            setAddrTo(14);
            for (slot = 0; slot < typeSize(curSig->ptyp); ++slot) {
                if (slot)
                    addToInsnList(macro + mcPUSH);
                addInsnAndOffset(I14 + KXTA, slot);
            }
        } else {
            // C/LNGPAR streams the words instead.  Its opening XTS pushes
            // whatever is in the accumulator, which is the previous argument
            // -- so that push is the one this loop would have prepended, and
            // word 0 is read from where the address register already points.
            // As the first argument there is nothing to push ahead of the
            // struct, so word 0 is loaded here and the register starts one
            // past it.
            slot = typeSize(curSig->ptyp) - 1;
            if (not needPush) {
                ++insnList->disp;
                setAddrTo(14);
                addInsnAndOffset(I14 + KXTA, -1);
                --slot;
            } else {
                setAddrTo(14);
                needPush = false;
            }
            addToInsnList(KVTM+I12 + getValueOrAllocSymtab(-slot));
            addToInsnList(getHelperProc(19)); /* "C/LNGPAR" */
            insnList->regsused = insnList->regsused | Bits(12, 13);
        } /* 7027 */
        if (curSig)
            curSig = curSig->next;
        if (needPush)
            prependToInsnList(macro + mcPUSH);
        needPush = true;
        if (prevList->tail) {
            prevList->tail->next = insnList->head;
            insnList->head = prevList->head;
        }
        insnList->regsused = insnList->regsused | prevList->regsused;
    }; /* while -> 7061 */
    if (isIndir) {
        // A directly addressable pointer -- one whose whole insnList is a
        // deferred address -- is reached by WTC, which puts the entry address
        // in C for the VJM and touches neither the accumulator, where the
        // last argument is sitting, nor the mode register.
        // Any other pointer has to be loaded, and the load wants the
        // accumulator, so it is marshalled like one more argument: the push
        // takes the last one out of the accumulator and fuses with the load
        // that follows into a single XTS.  STI then does both halves at once,
        // taking the address into M12 and popping the argument back.  With no
        // arguments there is nothing to pop and ATI serves.  One based on M14
        // has to be loaded before the count goes in there.
        prevList = insnList;
        (void) genFullExpr(calleeExp);
        if (insnList->head or insnList->ilm != ilLVAL
            or insnList->st != stWORD or insnList->addrmd == 15
            or insnList->addrmd == 14 or insnList->payload.ii == I14) {
            prepLoad();
            if (needPush)
                prependToInsnList(macro + mcPUSH);
            tailMacro = needPush ? KSTI+12 : KATI+12;
        } else {
            if (nWords)
                prependToInsnList(KVTM+I14 + getValueOrAllocSymtab(-nWords));
            curInsnTemplate = InsnTemp[WTC];
            prepLoad();
            curInsnTemplate = InsnTemp[XTA];
            tailMacro = 0;
        }
        if (prevList->tail) {
            prevList->tail->next = insnList->head;
            insnList->head = prevList->head;
        }
        insnList->regsused = insnList->regsused | prevList->regsused;
        if (tailMacro) {
            addToInsnList(tailMacro);
            if (nWords)
                addToInsnList(KVTM+I14 + getValueOrAllocSymtab(-nWords));
            addToInsnList(KUTC+I12);
        }
        addToInsnList(KVJM+I13);
    } else {
        // A static callee could set its own count at its entry, saving one
        // instruction a call (README, "Calls and frames").
        if (nWords)
            addToInsnList(KVTM+I14 + getValueOrAllocSymtab(-nWords));
        addToInsnList(allocGlobalObject(callee) + (KVJM+I13));
    } /* 7132 */
    /* Entered with R = 7, which is how it comes back. */
    insnList->tail->mode = 1;
    /* Nothing follows the call: the callee pops its arguments, and its entry
       helper saves M1..M6.  A frameless routine has no helper to do that,
       which is why one that uses a display register does not get to stay
       frameless. */
    /* A pinned base needs nothing after the call: one in 2..6 is callee-saved,
       and one in M14 is reloaded from its slot before each use anyway. */
    usedRegs = (usedRegs | (calleeFl & ~ calleeSaved)) & BitRange(1,15);
    // NB: no `else` here -- a non-Fortran function returns
    // its value in ACC, so there is no `KXTA+SP` reload of the result.
    if (not isProc) {
        insnList->typ = resTyp;
        insnList->regsused = insnList->regsused | Bits(0L);
        insnList->ilm = ilRVAL;
        liveRegs = liveRegs & ~ (calleeFl & ~ calleeSaved);
        if (tmpOff >= 0) {
            /* The value is the temporary, read as a local struct is. */
            insnList->ilm = ilLVAL;
            insnList->st = stWORD;
            insnList->payload.ii = curFrameRegTemplate;
            insnList->disp = tmpOff;
            insnList->addrmd = 18;
        }
    }
    /* 7237 */
} /* genEntry */

/* Set by formOperator(DOIT) when the ++ or -- it is about to generate is a
   statement: its value is not wanted. */
static bool regPtrNoValue;

/* `p = e', `p++', `p--' on a register pointer pinned in r2..r6 (one in a
   frame slot is an ordinary variable by then): the register itself is
   written.  The value is left in the accumulator. */
static void genRegPtrStore(ExprPtr exprToGen)
{
    int64_t reg = exprToGen->expr1->expr1->vt.typ.p.pad;
    bool noValue = regPtrNoValue;
    int64_t step;

    regPtrNoValue = false;
    if (exprToGen->op == ASSIGNOP) {
        genFullExpr(exprToGen->expr2);
        prepLoad();
        addToInsnList(KATI + reg);
    } else {
        step = exprToGen->expr2->expr1->num1;
        if (exprToGen->expr2->op == INTMINUS)
            step = -step;
        insnList = new InsnList;
        insnList->tail = NULL;
        insnList->head = NULL;
        insnList->regsused = Bits();
        addToInsnList(KUTM + indexreg[reg] + getValueOrAllocSymtab(step));
        if (not noValue)
            addToInsnList(KITA + reg);
    }
    insnList->typ = exprToGen->vt.typ;
    insnList->regsused = insnList->regsused | Bits(0);
    insnList->ilm = ilRVAL;
    insnList->st = stWORD;
} /* genRegPtrStore */

static void startInsnList(ExprPtr exprToGen)
{
    insnList = new InsnList;
    insnList->tail = NULL;
    insnList->head = NULL;
    insnList->typ = exprToGen->vt.typ;
    insnList->regsused = Bits();
    insnList->ilm = ilCONST;
    insnList->payload.ii = exprToGen->num1;
    insnList->addrmd = exprToGen->num2;
    insnList->st = stWORD;
}

static void genCopy(InsnList * otherIns)
{
    int64_t size;
    InsnList * lhsIns, * rhsIns;
    int64_t work;

    size = typeSize(insnList->typ);
    if (size == 1) {
        // Merge the rhs-load and lhs-store instruction lists into insnList.
        // Build the list rather than emitting directly: emitting leaves
        // insnList consumed, and the caller then dereferences NULL.
        lhsIns = insnList;
        bool sliced = lhsIns->st == stSLICE;
        int64_t shift = lhsIns->shift, width = lhsIns->width;
        insnList = otherIns;
        prepLoad();
        rhsIns = insnList;
        insnList = lhsIns;
        prepStore();
        lhsIns = insnList;
        if (rhsIns->tail == NULL)
            rhsIns->head = lhsIns->head;
        else
            rhsIns->tail->next = lhsIns->head;
        if (lhsIns->tail)
            rhsIns->tail = lhsIns->tail;
        rhsIns->regsused = rhsIns->regsused | lhsIns->regsused | Bits(0);
        rhsIns->ilm = ilRVAL;
        // A slice's store leaves the whole word in the accumulator: the
        // value, for whoever uses it, is that slice of it.
        if (sliced) {
            rhsIns->st = stSLICE;
            rhsIns->shift = shift;
            rhsIns->width = width;
        }
        insnList = rhsIns;
    } else {
        prepMultiWord(otherIns);
        genOneOp();
        size = size - 1;
        formAndAlign(KVTM+I13 + getValueOrAllocSymtab(-size));
        work = moduleOffset;
        form2Insn(KUTC+I14 + size, KXTA+I13);
        form3Insn(KUTC+I12 + size, KATX+I13,
                  KVLM+I13 + work);
        usedRegs = usedRegs | BitRange(12,14);
    }
}

static void genComparison(Operator curOP, InsnList * otherIns)
{
    bool negate;
    int64_t mode, size;

    /* Which comparison, as its distance from NEOP: the pair for one relation
       is adjacent, so the low bit is the negated sense and comes off into
       negate. */
    int64_t cmpIdx;
    Kind curVarKind;
    int64_t work;

    cmpIdx = curOP - NEOP;
    negate = cmpIdx & 1;
    if (negate)
        cmpIdx = cmpIdx - 1;
    specType = insnList->typ;
    curVarKind = (Kind)(specType.p.pk);
    size = typeSize(specType);
    if (specType == RealType) {
        work = 1;
    } else if (curVarKind == kindScalar)
        work = 3;
    else {
        work = 4;
    }
    if (size != 1) {
        prepMultiWord(otherIns);
        addInsnAndOffset(KVTM+I11, 1 - size);
        work = cmpIdx == 4 ? 26 : 23 + (cmpIdx >> 1);
        addToInsnList(getHelperProc(work)); /* P/EQ */
        insnList->ilm = ilRVAL;
        negate = not negate;
    } else if (cmpIdx == 0) {
        nextInsn = InsnTemp[AEX];
        tryFlip(true, otherIns);
L7504:
        insnList->ilm = ilCOND;
        insnList->payload.ii = 0;
    } else { /* 7510 */
        if (isFatPtr(specType)) {
            nextInsn = 45;                          /* c$cmp */
            genHelper(otherIns);
            insnList->tail->mode = 1;
            /* for the omega of a sign test */
            addToInsnList(KSUB);
            insnList->tail->mode = 1;
            goto L7504;
        }
        switch (work) {
        case 1: { /*7513*/
            mode = 3;
L7514:
            nextInsn = InsnTemp[SUB];
            tryFlip(false, otherIns);
            insnList->tail->mode = mode;
            if (mode == 3) {
                addToInsnList(KNTR+023);
                insnList->tail->mode = 2;
            }
            goto L7504;
        } break;
        case 3: { /*7536*/
            mode = 1;
            goto L7514;
        } break;
        case 4: { /*7540*/
            nextInsn = InsnTemp[ARX];
            prepLoad();
            addToInsnList(KAEX+ALLONES);
            tryFlip(true, otherIns);
            goto L7504;
        } break;
        }; /* case */
    }; /* 7554 */
    insnList->regsused = insnList->regsused & ~ Bits(16);
    if (negate)
        negateCond();
} /* genComparison */

struct Level {
    int & cnt;
    Level(int & c) : cnt(c) { ++c; }
    ~Level() { if (cnt) --cnt; }
    operator bool() const { return cnt == 1; }
};

static ExprPtr zeroTest(ExprPtr e);

void genFullExpr(ExprPtr exprToGen)
{
    bool arg1Const, arg2Const;
    InsnList * otherIns;
    Word arg1Val, arg2Val;
    Operator curOP;
    int64_t work;
    /* What genRecip answered about the constant divisor: read by genConstDiv,
       and by opfMOD to tell a power of two from anything else. */
    int64_t recip;
    /* The instruction each standard function lowers to, read once, below.
       Positional in fn* order: ABS, SIZEOF, OFFSETOF, MALLOC, ABSI, the two
       compile-time ones never reaching it. */
    static const int64_t funcInsn[5] = {
        /*fnABS*/ KAMX, 0, 0, /*fnMALLOC*/ macro + mcMALLOC, /*fnABSI*/ KAMX };
    /* Positional, since g++ takes no designated array initialisers: the
       entries run in Operator order from SHLEFT, and everything past
       ASSIGNOP is the quiet default. */
    static int64_t opToInsn[47] = {
        /*SHLEFT*/ 28,   /*SHRIGHT*/  29,
        /*SETAND*/ KAAX, /*SETXOR*/   KAEX, /*SETOR*/ KAOX,
        /*MUL*/    KMUL, /*IMULOP*/   KMUL,
        /*RDIVOP*/ KDIV, /*IDIVOP*/   8,           /* P/DI */
        /*IMODOP*/ 6,                              /* P/MD */
        /*PLUSOP*/ KADD, /*INTPLUS*/  KADD,
        /*MINUSOP*/ KSUB, /*INTMINUS*/ KSUB };
    /* The arithmetic mode an operator's instruction wants: 3 real, 2 integer
       division, 1 integer, 0 for the rest. */
    static int64_t opToMode[47] = {
        /*SHLEFT*/ 0,    /*SHRIGHT*/  0,
        /*SETAND*/ 0,    /*SETXOR*/   0, /*SETOR*/ 0,
        /*MUL*/    3,    /*IMULOP*/   1,
        /*RDIVOP*/ 3,    /*IDIVOP*/   2,
        /*IMODOP*/ 2,
        /*PLUSOP*/ 3,    /*INTPLUS*/  1,
        /*MINUSOP*/ 3,   /*INTMINUS*/ 1 };
    static OpFlg opFlags[47] = {
        /*SHLEFT*/  opfSHIFT, /*SHRIGHT*/  opfSHIFT,
        /*SETAND*/  opfCOMM,  /*SETXOR*/   opfCOMM, /*SETOR*/ opfCOMM,
        /*MUL*/     opfCOMM,  /*IMULOP*/   opfMULMSK,
        /*RDIVOP*/  opfCOMM,  /*IDIVOP*/   opfDIV,
        /*IMODOP*/  opfMOD,
        /*PLUSOP*/  opfCOMM,  /*INTPLUS*/  opfCOMM,
        /*MINUSOP*/ opfCOMM,  /*INTMINUS*/ opfCOMM,
        /*ANDOP*/   opfAND,   /*OROP*/     opfOR,
        /*NEOP*/    opfCOMM,  /*EQOP*/     opfCOMM,
        /*LTOP*/    opfCOMM,  /*GEOP*/     opfCOMM, /*GTOP*/ opfCOMM,
        /*LEOP*/    opfCOMM,
        /*CONDOP*/  opfCOMM,  /*ALTERN*/   opfCOMM,
        /*INCROP*/  opfCOMM,  /*DECROP*/   opfCOMM,
        /*ASSIGNOP*/ opfASSN };
    /* The normalization mode to stamp on the instruction being emitted, which
       every arm settles before the one place that stores it. */
    int64_t insnMode;
    OpFlg flags;

    static int level;
    Level l(level);


    if (exprToGen == NULL)
        return;
    exprToGen = cpDsExpr(exprToGen);
L7567:
    if (verbose) {
        if (l) {
            fprintf(stderr, "%ld: %s\n", lineCnt, exprToGen->p().c_str());
        }
    }
    curOP = exprToGen->op;
    if (curOP == CONDOP) {
        genCondOp(exprToGen);
        return;
    }
    if ((curOP == ASSIGNOP or curOP == RMWASSIGN) and
        isRegPtr(exprToGen->expr1)) {
        genRegPtrStore(exprToGen);
        return;
    }
    if (curOP == RMWASSIGN) {
        genRMWAssign(exprToGen);
        return;
    }
    if (curOP == COMMAOP) {
        /* What the comma answers is the right operand; the left one is kept
           for its effects.  Those go in front of the right operand's own
           instructions, in the list the caller will emit -- not out through
           genOneOp, which would put them where the tree is being built rather
           than where its value is wanted, and so outside the arm of a ternary
           or the short circuit of && and ||. */
        genFullExpr(dropValue(exprToGen->expr1));
        otherIns = insnList;
        genFullExpr(exprToGen->expr2);
        if (otherIns->tail) {
            /* A constant answers with a value and no instructions at all, and
               a consumer may fold it without ever emitting the list; load it
               first, so that the effects on the left cannot go with it. */
            if (insnList->ilm == ilCONST)
                prepLoad();
            if (insnList->tail == NULL) {
                insnList->head = otherIns->head;
                insnList->tail = otherIns->tail;
            } else {
                otherIns->tail->next = insnList->head;
                insnList->head = otherIns->head;
            }
            insnList->regsused = insnList->regsused | otherIns->regsused;
        }
        return;
    }
    if (curOP < GETELT) {
        if (curOP == ANDOP or curOP == OROP) {
            exprToGen->expr1 = zeroTest(exprToGen->expr1);
            exprToGen->expr2 = zeroTest(exprToGen->expr2);
        }
        genFullExpr(exprToGen->expr2);
        otherIns = insnList;
        if (curOP == ASSIGNOP)
            rhsMode = false;
        genFullExpr(exprToGen->expr1);
        if (curOP == ASSIGNOP)
            rhsMode = true;
        if (insnList->ilm == ilCONST) {
            arg1Const = true;
            arg1Val = insnList->payload;
        } else
            arg1Const = false;
        if (otherIns->ilm == ilCONST) {
            arg2Const = true;
            arg2Val = otherIns->payload;
        } else
            arg2Const = false;
        if (has((Bits(NEOP) | Bits(EQOP) | Bits(LTOP) | Bits(GEOP) |
             Bits(GTOP) | Bits(LEOP)), curOP)) {
            genComparison(curOP, otherIns);
        } else { /* 7625: a foldable op with two constant operands is already
                    folded to GETENUM at construction (mkExprFold), so only the
                    non-constant codegen path remains here. */
                insnMode = opToMode[curOP];
                flags = opFlags[curOP];
                nextInsn = opToInsn[curOP];
                switch (flags) {
                case opfCOMM:
                    if (curOP == INTPLUS and isCharPtr(exprToGen->vt.typ)) {
                        if (arg2Const and (arg2Val.ii == 1 or
                                           arg2Val.ii == INT41_MASK)) {
                            prepLoad();
                            addToInsnList(getHelperProc(  /* c$inc, c$dec */
                                              arg2Val.ii == 1 ? 43 : 44));
                            insnList->regsused = insnList->regsused | Bits(13);
                        } else {
                            nextInsn = 39;                /* b$padd */
                            genHelper(otherIns);
                        }
                        break;
                    }
                    if (curOP == INTMINUS and
                        isCharPtr(exprToGen->expr1->vt.typ)) {
                        nextInsn = 40;                    /* b$pdiff */
                        genHelper(otherIns);
                        break;
                    }
                    tryFlip(has((Bits(MUL,PLUSOP,SETOR,SETAND) |
                             Bits(INTPLUS,IMULOP)), curOP), otherIns);
                    break;
                case opfHELP:
                    genHelper(otherIns);
                    break;
                case opfASSN:
                    genCopy(otherIns);
                    if (insnList == NULL)
                        return;
                    insnList->typ = exprToGen->vt.typ;
                    insnList->regsused = insnList->regsused | Bits(0);
                    insnList->ilm = ilRVAL;
                    if (insnList->st != stSLICE)    // genCopy's: a slice stored
                        insnList->st = stWORD;
                    return;
                case opfAND:
                    genBoolAnd(exprToGen, otherIns);
                    return;
                case opfOR:
                    negateCond();
                    saved = insnList;
                    insnList = otherIns;
                    negateCond();
                    otherIns = insnList;
                    insnList = saved;
                    genBoolAnd(exprToGen, otherIns);
                    negateCond();
                    return;
                /* Division by a constant, inline.  The reciprocal is a real
                   in [0.5,1) and KMUL keeps the high half of the product,
                   which is a shift by 40; ASN takes the rest of it.  No sign
                   arises anywhere, because only an unsigned operand and a
                   divisor above zero are admitted here -- either operand
                   unsigned asks for this, the way either asks IMULOP for the
                   unsigned multiply, and everything else takes C/DI or C/MD.

                   The signed sequences cost five instructions against these
                   two, which is too much to spend inline; a signed divide
                   goes to C/DI instead.  They are written out here because
                   they are what truncation costs if it is ever wanted, and
                   they are also where a negative divisor would belong --
                   there the magnitude would divide and one closing negation
                   would carry the divisor's sign, which is meaningless while
                   the dividend is unsigned.  KMUL's high half is an
                   arithmetic shift and carries the sign, ASN does not, so the
                   residual shift becomes a second multiply by an exact
                   negative power of two, and what it leaves is the floor.
                   Truncation is one step up from that wherever the dividend
                   is negative, and which step depends on whether the
                   reciprocal is exact:

                     |c| = 2^k   the reciprocal is exact, so the floor is a
                                 floor and the dividend is biased by |c|-1
                                 where it is negative.  The bias also keeps it
                                 off the range minimum, whose magnitude has
                                 nowhere to go.

                         ATX SP+1 ; MUL 2^-40 ; AAX |c|-1 ; ADD SP+1 ; MUL 2^-k

                     otherwise   the reciprocal is rounded up, and that
                                 overshoot drops a negative quotient exactly
                                 one below its truncation, so the sign is
                                 added back at the end.  The floor is negative
                                 exactly where the dividend was, so it is its
                                 own sign mask and the dividend never has to
                                 be kept.

                         MUL magic ; MUL 2^-k ; ATX SP+1 ; MUL 2^-40 ; RSUB SP+1

                   The sign mask either shape wants is one more multiply:
                   2^-40 keeps only the sign bit, giving 0 or -1.  Nothing in
                   either branches, and the word above the stack top is the
                   only scratch. */
                case opfMOD:
                case opfDIV:
                    /* recip says which of three things the divisor is: 0 for
                       one not to be divided by inline, 1 for a power of two,
                       where the shift alone divides and no reciprocal is
                       wanted, and otherwise the mantissa of 1.0/c, which is
                       ceil(2^(40+k)/c) with k the index of c's top bit.  That
                       mantissa is never below 2^39, so it cannot be taken for
                       either of the other two.

                       The division rounds either way and the product says
                       which: below 1.0 the mantissa came back short and is
                       stepped up to the ceiling.  That is the one place the
                       two compilers meet by different routes, this dividing
                       in a host double and work.p2c on the machine.

                       Rounding up is what makes the reciprocal usable and
                       also what limits it: the mantissa overshoots
                       2^(40+k)/c by some e, and the quotient it yields is one
                       too high once a*e reaches 2^(40+k).  A dividend stops
                       below 2^40, so the sequence holds exactly while
                       e <= 2^k: the largest product it can then face is
                       (2^40 - 1) * 2^k, which is 2^k short of reaching.
                       Nothing reconstructs e -- m*c is 2^(40+k) + e and 40+k
                       is at least 41, so the low half of that product is e
                       alone.  The target keeps that half for free, an
                       unsigned multiply being what it does; a host word has
                       no room for the whole product, so the width is spelled
                       out here instead. */
                    recip = 0;
                    if (arg2Const and rawIntToI64(arg2Val) > 0 and
                        (exprToGen->expr1->vt.typ == UnsignedType or
                         exprToGen->expr2->vt.typ == UnsignedType)) {
                        int64_t c = rawIntToI64(arg2Val);
                        if (card(c) == 1)
                            recip = 1;
                        else {
                            curVal.r = mkReal(1) / mkReal(c);
                            recip = double(curVal.r * mkReal(c)) < 1.0;
                            curVal.ii = (curVal.ii & BitRange(7, 47)) + recip;
                            recip = 0;
                            if ((int64_t)(((__int128)curVal.ii * c)
                                          & ((1L << 40) - 1))
                                <= (1L << (47 - minel(c))))
                                recip = curVal.ii;
                        }
                    }
                    if (recip == 0) {
                        genHelper(otherIns);
                        break;
                    }
                    prepLoad();
                    insnMode = 1;
                    if (curOP == IMODOP) {
                        if (recip == 1) {
                            /* what is left over a power of two is a mask
                               away, and wants no quotient at all */
                            curVal.ii = arg2Val.ii - 1;
                            addToInsnList(KAAX+getFCSToffset());
                            insnMode = 0;
                            break;
                        }
                        /* the dividend is wanted again once the quotient is
                           in, so it goes on the stack first */
                        addToInsnList(macro + mcPUSH);
                    }
                    if (recip != 1) {
                        curVal.ii = recip | Bits(0);
                        addToInsnList(KMUL+getFCSToffset());
                    }
                    addToInsnList(ASN64 + 47 - minel(arg2Val.ii));
                    if (curOP == IMODOP) {
                        /* what is left is the dividend less the quotient
                           times the divisor */
                        insnList->tail->mode = 1;
                        curVal.ii = arg2Val.ii | Bits(0);
                        addToInsnList(KMUL+getFCSToffset());
                        addToInsnList(KYTA+64);
                        addToInsnList(KRSUB+SP);
                    }
                    break;
                case opfMULMSK:
                    if (arg1Const) {
                        insnList->payload.ii = (arg1Val.ii | Bits(0)) & ~ Bits(1, 3);
                    } else if (arg2Const) {
                        otherIns->payload.ii = (arg2Val.ii | Bits(0)) & ~ Bits(1, 3);
                    } else {
                        prepLoad();
                        addToInsnList(KAEX+MSB);
                    }
                    tryFlip(true, otherIns);
                    insnList->tail->mode = 1;
                    /* The unsigned product takes what the m- mode takes:
                       the low half of it, with no C/MI fixup. */
                    addToInsnList(exprToGen->vt.typ == UnsignedType
                                  ? KYTA+64 : macro + mcMULTI);
                    break;
                case opfSHIFT:
                    if (not arg2Const)
                        genHelper(otherIns);
                    else {
                        prepLoad();
                        if (curOP == SHRIGHT)
                            addToInsnList(ASN64+arg2Val.ii);
                        else
                            addToInsnList(ASN64-arg2Val.ii);
                    }
                    break;
                default:
                    break;
                } /* case 10122 */
L10122:
                insnList->tail->mode = insnMode;
        }
    } else { /* 10125 */
        if (curOP <= DEREF) {
            if (curOP == GETVAR) {
                insnList = new InsnList;
                curIdRec = exprToGen->id1;
                insnList->tail = NULL;
                insnList->head = NULL;
                insnList->regsused = Bits();
                insnList->ilm = ilLVAL;
                /* A static keeps the routine template in pck.offset for
                   lexical lookup; its generated address alone uses M1, the
                   module's data. */
                insnList->payload.ii = curIdRec->pck.cl == STATICID ?
                                       I1 : curIdRec->pck.offset;
                insnList->disp = curIdRec->value();
                insnList->st = stWORD;
                insnList->addrmd = 18;
                /* A variadic routine's own formal, through r6; another's,
                   from a routine nested in it, is out of reach. */
                if (curIdRec->pck.cl == VARID and insnList->disp >= VARFORMAL) {
                    if (curIdRec->pck.offset != curFrameRegTemplate)
                        error(10); /* errOuterVarFormal */
                    insnList->payload.ii = indexreg[6];
                    insnList->disp = insnList->disp - VARFORMAL;
                }
                if (curIdRec->pck.cl == ROUTINEID) {
                    insnList->disp = 3;
                    insnList->payload.ii = (insnList->payload.ii + frameRegTemplate);
                } else if (insnList->disp >= 074000) {
                    addToInsnList(InsnTemp[UTC] + insnList->disp);
                    insnList->disp = 0;
                    insnList->addrmd = 17;
                    insnList->payload.ii = 0;
                }
            } else /* 10171 */
            if (curOP == GETFIELD) {
                genFullExpr(exprToGen->expr1);
                curIdRec = exprToGen->id2;
                insnList->disp = insnList->disp + curIdRec->pck.offset;
                if (curIdRec->fpk.pckfield) {
                    switch (insnList->st) {
                    case stWORD:
                        insnList->shift = curIdRec->fpk.shift;
                        break;
                    case stSLICE: {
                        insnList->shift = insnList->shift + curIdRec->fpk.shift;
                        if (not curIdRec->uptype().rep()->lsbord)
                            insnList->shift = insnList->shift + typeBits(curIdRec->uptype()) - 48;
                    } break;
                    case stPACKED:
                        /* TODO: a store to a field of a packed element under a variable
                           index, tab[i].f = v, which arrays of records under half a
                           word now reach unasked: read-modify-write at the element's
                           run-time shift plus the field's, a helper in libccom.a. */
                        if (not rhsMode)
                            error(errUsingVarAfterIndexingPackedArray);
                        else {
                            startLVal();
                            insnList->shift = curIdRec->fpk.shift;
                        }
                        break;
                    } /* 10235*/
                    insnList->width = curIdRec->fpk.width;
                    insnList->st = stSLICE;
                    insnList->regsused = insnList->regsused | Bits(0L);
                }
            } else /* 10244 */
            if (curOP == GETELT)
                genGetElt(exprToGen);
            else if (curOP == DEREF) {
                /* Through a register pointer, plus a constant: its register
                   and that displacement. */
                ExprPtr ptr = exprToGen->expr1;
                int64_t off = 0;
                if (ptr->op == INTPLUS and ptr->expr2->op == GETENUM and
                    isRegPtr(ptr->expr1)) {
                    off = ptr->expr2->num1;
                    ptr = ptr->expr1;
                }
                if (isRegPtr(ptr)) {
                    genFullExpr(ptr->expr1);
                    insnList->disp = insnList->disp + off;
                } else if (ptr->op == INTPLUS and isRegPtr(ptr->expr1) and
                           ptr->expr1->expr1->vt.typ.p.psize == 0 and
                           ptr->expr1->expr1->vt.typ.p.pad <= 6) {
                    /* A variable index on one in r2..r6, as genGetElt has
                       an array's: into C by a WTC, or from the accumulator,
                       and the register the base. */
                    genFullExpr(ptr->expr2);
                    if (insnList->ilm == ilCOND or
                        (insnList->ilm == ilLVAL and insnList->st != stWORD))
                        prepLoad();
                    if (insnList->ilm == ilRVAL)
                        insnList->addrmd = 15;
                    else {
                        curInsnTemplate = InsnTemp[WTC];
                        prepLoad();
                        curInsnTemplate = InsnTemp[XTA];
                        insnList->addrmd = 16;
                        /* A WTC leaves the accumulator alone. */
                        insnList->regsused = insnList->regsused & ~ Bits(0);
                    }
                    insnList->ilm = ilLVAL;
                    insnList->st = stWORD;
                    insnList->payload.ii =
                        indexreg[ptr->expr1->expr1->vt.typ.p.pad];
                    insnList->disp = 0;
                    insnList->width = 0;
                    insnList->shift = 0;
                } else {
                    genFullExpr(ptr);
                    genDeref();
                }
            } else if (curOP == GETENUM)
                startInsnList(exprToGen);
        } else if (curOP == STKLVAL) {
            /* Synthetic lvalue produced by genRMWAssign: the real lvalue
               address has been pushed onto the BESM-6 stack twice; each
               STKLVAL visit pops one copy via `WTC SP' into M14. */
            insnList = new InsnList;
            insnList->tail = NULL;
            insnList->head = NULL;
            insnList->typ = exprToGen->vt.typ;
            insnList->regsused = Bits();
            insnList->ilm = ilLVAL;
            insnList->st = exprToGen->num2 ? stSLICE : stWORD;
            insnList->addrmd = 16;
            insnList->payload.ii = 0;
            insnList->disp = 0;
            insnList->width = exprToGen->num2;
            insnList->shift = exprToGen->num2 ? exprToGen->num1 : 0;
            if (exprToGen->num2 < 0) {
                // A byte: the char pointer back from its slot.
                insnList->st = stPACKED;
                insnList->width = 8;
                insnList->shift = 1;
                insnList->regsused = insnList->regsused | Bits(0, 11, 12, 13) | Bits(14);
                addInsnAndOffset(curFrameRegTemplate + KXTA, exprToGen->num1);
            } else
                addToInsnList(KWTC + SP);
        } else if (curOP == PROCADDR) {
            /* A function designator: its entry address as a value.  VTM
               lands the address the loader relocates into the instruction
               in the tag register, ITA turns it into an integer word. */
            insnList = new InsnList;
            insnList->tail = NULL;
            insnList->head = NULL;
            insnList->typ = exprToGen->vt.typ;
            insnList->regsused = Bits(0L);
            insnList->ilm = ilRVAL;
            insnList->st = stWORD;
            insnList->addrmd = 18;
            insnList->payload.ii = 0;
            insnList->disp = 0;
            insnList->width = 0;
            insnList->shift = 0;
            addToInsnList(allocGlobalObject(exprToGen->id2) + (KVTM+I14));
            addToInsnList(KITA+14);
        } else if (curOP == ADDROF) {
            /* An lvalue's address as a value: setAddrTo lands the address in
               the tag register and ITA turns it into an integer word, as just
               above for a routine's entry.  A bare register pointer is read
               straight from its register, or its slot as the variable it is. */
            ExprPtr pin = exprToGen->expr1;
            if (pin->op == NOOP and pin->vt.typ.p.psize)
                genFullExpr(pin->expr2->expr1);
            else {
                addrElt = pin;
                genFullExpr(pin);
                addrElt = NULL;
                if (insnList->ilm == ilCONST and pin->vt.typ.p.pk != kindArray)
                    error(201);
                if (pin->op == NOOP and pin->vt.typ.p.pad <= 6) {
                    addToInsnList(KITA + pin->vt.typ.p.pad);
                } else {
                    setAddrTo(14);
                    addToInsnList(KITA+14);
                }
                insnList->ilm = ilRVAL;
                insnList->regsused = insnList->regsused | Bits(0);
                /* The address of a packed member is its word's, a whole word. */
                insnList->st = stWORD;
            }
        } else if (curOP == ALNUM or curOP == INDCALL)
            genEntry(exprToGen);
        else if (has(BitRange(TOREAL, BITNEGOP), curOP)) {
            genFullExpr(exprToGen->expr1);
            /* A unary op with a constant operand is already folded at
               construction (mkUnaryFold/castToReal), so there is no ilCONST
               case to handle here. */
            if (curOP == NOTOP) {
                negateCond();
            } else {
                prepLoad();
                if (curOP == TOREAL) {
                    addToInsnList(KAOX+INTEXP);
                    addToInsnList(InsnTemp[AVX]);
                    insnMode = 3;
                    goto L10122;
                } else if (curOP == TOINT) {
                    /* Real to integer truncates toward zero, in C/TR
                       (libc); the helper returns with the machine in
                       integer mode. */
                    insnMode = 2;
                    addToInsnList(getHelperProc(15)); /* "C/TR" */
                    goto L10122;
                } else if (curOP == TONAME) {
                    /* The ordinal indexes the name table, the pool's label
                       start. */
                    addToInsnList(KATI+14);
                    addToInsnList(KUTC+I14 +
                        allocSymtab((macro * strSym +
                            exprToGen->expr1->vt.typ.rep()->start) & 0777777777777L));
                    addToInsnList(KXTA);
                    insnMode = 1;
                    goto L10122;
                } else if (curOP == BITNEGOP) {
                    addToInsnList(KAEX+ALLONES);
                    insnMode = 1;
                    goto L10122;
                } else {
                    addToInsnList(KAVX+ALLONES);
                    if (curOP == RNEGOP)
                        insnMode = 3;
                    else
                        insnMode = 1;
                    goto L10122;
                }
            }
        } else /* 10376 */
        if (curOP == STANDPROC) {
            genFullExpr(exprToGen->expr1);
            work = exprToGen->num2;
            if (work == fnMALLOC)
                heapCallsCnt = heapCallsCnt + 1;
            if (insnList->ilm == ilCONST) {
                arg1Const = true;
                arg1Val = insnList->payload;
            } else
                arg1Const = false;
            arg2Const = (insnList->typ == RealType);
            if (arg1Const) {
                switch (work) {
                case fnABS:   arg1Val.r = fabs(arg1Val.r);
                    break;
                case fnABSI:  arg1Val.ii = labs(arg1Val.ii);
                    break;
                case fnMALLOC:
                    addToInsnList(KVTM+I14+getValueOrAllocSymtab(arg1Val.ii));
                    addToInsnList(getHelperProc(13)); /*"C/NW"*/
                    insnList->ilm = ilRVAL;
                    insnList->regsused = insnList->regsused | Bits(0);
                    insnList->typ = exprToGen->vt.typ;
                    return;
                default:
                    break;
                } /* 10546 */
                insnList->payload = arg1Val;
            } else {
                prepLoad();
                if (work == fnABS)
                    insnMode = 3;
                else {
                    insnMode = 1;
                }
                addToInsnList(funcInsn[work]);
                goto L10122;
            }
        } else { /* 10621 */
            if (curOP == NOOP) {
                curVal.ii = exprToGen->vt.typ.p.pad;
                /* A spilled base has a frame slot to come back from, so it
                   needs no liveness test. */
                if (exprToGen->vt.typ.p.psize
                    or has(liveRegs, curVal.ii)) {
                    insnList = new InsnList;
                    insnList->typ = exprToGen->expr2->vt.typ;
                    insnList->tail = NULL;
                    insnList->head = NULL;
                    insnList->regsused = Bits();
                    insnList->ilm = ilLVAL;
                    insnList->addrmd = 18;
                    insnList->payload.ii = indexreg[curVal.ii];
                    insnList->disp = 0;
                    insnList->st = stWORD;
                    /* Registers 2..6 hold one pinned base each -- SETREG takes
                       the register out of freeRegs -- so M[pad] still holds
                       this one and the descriptor above is the whole story.
                       Above 6 there is only the shared fallback, which every
                       base that ran out of registers is given: the frame slot
                       is what holds this one, and it has to come back before
                       each use.  WTC then VTM leave the accumulator alone. */
                    if (6 < curVal.ii) {
                        addInsnAndOffset(curFrameRegTemplate + KWTC,
                                         exprToGen->vt.typ.p.psize - 1);
                        addToInsnList(KVTM + indexreg[curVal.ii]);
                    }
                } else {
                    exprToGen->vt.typ.p.pad = 14;
                    exprToGen = exprToGen->expr2;
                    goto L7567;
                };
                return;
            } else {
                error(220);
            }
        }
    } /* 10654 */
    insnList->typ = exprToGen->vt.typ;
    /* 10656 */
} /* genFullExpr */

/* A condition `x != 0' is `x', and `x == 0' is `!x', when x is an integer or
   a pointer: a word is zero just when it equals 0.  Not a float, whose zero
   need not be the zero word.  Looks under the NOTOPs a do-while adds. */
static ExprPtr zeroTest(ExprPtr e)
{
    ExprPtr x;
    if (e->op == NOTOP) {
        e->expr1 = zeroTest(e->expr1);
        return e;
    }
    if (e->op != EQOP and e->op != NEOP)
        return e;
    if (e->expr1->op == GETENUM and e->expr1->num1 == 0)
        x = e->expr2;
    else if (e->expr2->op == GETENUM and e->expr2->num1 == 0)
        x = e->expr1;
    else
        return e;
    if ((x->vt.typ.p.pk != kindScalar and x->vt.typ.p.pk != kindPtr) or
        typeSize(x->vt.typ) != 1)
        return e;
    return e->op == NEOP ? x : mkExpr(NOTOP, BooleanType, x, NULL);
} /* zeroTest */

void formOperator(OpGen op)
{ /* formOperator */
    int64_t pinReg;
    ExprPtr helpExpr;
    bool direction;
    bool noTarget;
    Word spareRegs, pinBit;
    IdentRecPtr slotRec;
    int64_t regTest;
    int64_t & localSize = curRout.localSize;
    int64_t & sizeCount = curRout.sizeCount;
    /* BRANCH's own target: it starts as the one the caller left in jumpTarget
       and is handed back through it, so the two are exchanged rather than
       shared. */
    int64_t ownTarget;

    rhsMode = true;
    if ((errors and (op != SETREG)) or curExpr == NULL)
        return;
    /* A register pointer declared without a value: a DEREF of nothing. */
    bool noInit = op == SETREG and curExpr->op == DEREF and
                  curExpr->expr1 == NULL;
    if (op == BRANCH)
        curExpr = zeroTest(curExpr);
    if (op == DOIT) {
        curExpr = dropValue(curExpr);
        regPtrNoValue = curExpr->op == RMWASSIGN and isRegPtr(curExpr->expr1);
    }
    if (op != FORMOP and not noInit)
        (void) genFullExpr(curExpr);
    switch (op) {
    case gen0:
    case SETREG12:
        break; /* placeholder OpGen slots, never passed */
    case DOIT:
        genOneOp();
        break;
    case SETREG: {
        slotRec = NULL;
        helpExpr = new Expr;
        helpExpr->expr1 = pinList;
        pinList = helpExpr;
        helpExpr->op = NOOP;
        /* The entry holds the index register carrying the record address
           in vt.typ.p.pad, and -- when no register was free and it went to
           a frame slot -- the slot number plus one in vt.typ.p.psize; such
           an entry is loaded into M14 before each use. */
        helpExpr->vt.typ.p.psize = 0;
        switch (noInit ? stWORD : insnList->st) {
        case stWORD: {
            /* A pointer pinned in 2..6 lives there for its block; with none
               free it lives in a frame slot, reloaded into M14 before each
               use.  Either way the initializer is never gone back to.
               Without one, the place is all there is. */
            spareRegs.ii = auxRegs & freeRegs;
            if (spareRegs.ii) {
                pinReg = minel(spareRegs.ii);
                if (not noInit) {
                    (void) setAddrTo(pinReg);
                    genOneOp();
                }
                pinBit.ii = Bits(pinReg);
                usedRegs = usedRegs & ~ pinBit.ii;
                freeRegs = freeRegs & ~ pinBit.ii;
                liveRegs = liveRegs | pinBit.ii;
                pinRegs = pinRegs | pinBit.ii;
            } else {
                pinReg = 14;
                if (not noInit) {
                    (void) setAddrTo(pinReg);
                    addToInsnList(KITA + pinReg);
                    addInsnAndOffset(curFrameRegTemplate, localSize);
                    genOneOp();
                }
                /* The slot is the pointer: assigned as a variable. */
                slotRec = besm6_alloc_record<IdentRec>(
                    offsetof(IdentRec, szIdent));
                slotRec->pck.offset = curFrameRegTemplate;
                slotRec->pck.cl = VARID;
                slotRec->typ = getPtrType(curExpr->vt.typ);
                slotRec->value() = localSize;
                helpExpr->vt.typ.p.psize = localSize + 1;
                localSize = localSize + 1;
                if (sizeCount < localSize)
                    sizeCount = localSize;
            }
            curVal.ii = pinReg;
            helpExpr->vt.typ.p.pad = pinReg;
        } break;
        case stSLICE: {
            curVal.ii = 14;
            helpExpr->vt.typ.p.pad = 14;
        } break;
        case stPACKED:
            error(errVarTooComplex);
            break;
        } /* case */
        helpExpr->expr2 = curExpr;
        if (slotRec)
            helpExpr->expr2 = mkExpr(DEREF, curExpr->vt.typ,
                                     mkExpr(GETVAR, slotRec->typ,
                                            (ExprPtr)slotRec, NULL), NULL);
    } break; /* SETREG */
    case STORE: {
        prepStore();
        genOneOp();
    } break;
    case FORMOP: {
        curInsnTemplate = curVal.ii;
        (void) formOperator(LOAD);
        curInsnTemplate = InsnTemp[XTA];
    } break;
    case LOAD: {
        prepLoad();
        genOneOp();
    } break;
    case BRANCH:
        noTarget = jumpTarget == 0;
        ownTarget = jumpTarget;
        if (insnList->ilm == ilCONST) {
            if (insnList->payload.ii) {
                jumpTarget = 0;
            } else {
                if (noTarget) {
                    formJump(jumpTarget);
                } else {
                    form1Insn(InsnTemp[UJ] + jumpTarget);
                }
            }
        } else {
            // GETELT..ALNUM is the set whose value reaches the accumulator
            // through a load, so omega already means "is it zero"; anything
            // else needs an AEX to set it, since the omega standing after
            // arithmetic is a sign test.  Look through NOTOP first: a
            // do-while wraps its condition in one to branch back on true, and
            // NOTOP only flips the polarity bit -- what the accumulator holds
            // is decided by what is under it.
            direction = has(insnList->regsused, 16);
            /* A register pointer alone, `ita r': VZM and V1M test the
               register itself, one instruction for the three. */
            regTest = regAlone();
            if (regTest) {
                nextInsn = (direction ? KV1M : KVZM) + indexreg[regTest];
                insnList = NULL;
                goto formBranch;
            }
            if (not omegaIsZeroTest(curExpr))
                addToInsnList(KAEX);
            if ((insnList->ilm == ilCOND) and
                (insnList->payload.ii)) {
                genOneOp();
                if (direction) {
                    if (noTarget)
                        formJump(ownTarget);
                    else
                        form1Insn(InsnTemp[UJ] + ownTarget);
                    fixup(0, jumpTarget);
                    jumpTarget = ownTarget;
                } else {
                    if (not noTarget) {
                        if (objHalfIdx & 1)
                            padToLeft();
                        fixup(ownTarget, jumpTarget);
                    }
                }
            } else {
                if (insnList->ilm == ilLVAL) {
                    forValue = false;
                    prepLoad();
                    forValue = true;
                    // This load is what sets the omega the jump below reads,
                    // so the peephole must not drop it as a repeat of the
                    // store before it.  The tail is the right instruction in
                    // either mode: the load itself for a whole word, and
                    // genSliceExtract's closing AAX for a slice, which is
                    // logical and sets omega correctly anyway.
                    insnList->tail->mode = insnList->tail->mode | mdNoElide;
                }
                genOneOp();
                if (direction)
                    nextInsn = InsnTemp[U1A];
                else
                    nextInsn = InsnTemp[UZA];
              formBranch:
                if (noTarget) {
                    jumpType = nextInsn;
                    formJump(ownTarget);
                    jumpType = InsnTemp[UJ];
                    jumpTarget = ownTarget;
                } else {
                    form1Insn(nextInsn + ownTarget);
                }
            }
        }
        break; /* CONDJUMP */
    } /* case */
} /* formOperator */

/* Extract the value of a constant expression into curVal.  With folding at
   construction a constant expression is already a GETENUM node, so read it
   directly instead of lowering it through genFullExpr, which saves an insnList
   allocation per constant (case labels, const decls, array sizes, besm). */
// After an error the value is still taken -- left as it was, every case
// label after it would equal the one before -- only what is not a constant
// goes unreported then.
void takeConstFromExpr()
{
    if (curExpr == NULL)
        return;
    if (curExpr->op == GETENUM and typeSize(curExpr->vt.typ) == 1)
        curVal = curExpr->lit;
    else if (errors)
        ;
    else if (curExpr->op != GETENUM)
        error(errNoConstant);
    else
        error(errConstOfOtherTypeNeeded);
}

void markTypeSym()
{
    if (SY == IDENT) {
        // curVal.ii := curIdent.ii * hashMask.ii; mapAI(curVal.a, bucket);
        bucket = bucketOf(curIdent);
        hashTravPtr = symHash[bucket];
        while (hashTravPtr and hashTravPtr->id != curIdent)
            hashTravPtr = hashTravPtr->next();
        if (hashTravPtr and hashTravPtr->pck.cl == TYPEID) {
            SY = TYPESY;
            symType = hashTravPtr->typ;
        }
    }
} /* markTypeSym */

// `register' opening a declaration: it is no keyword, and a variable of that
// name in sight is what it means.
static bool isRegisterWord()
{
    if (SY != IDENT or curIdent != toText("register"))
        return false;
    markTypeSym();
    return SY == IDENT and hashTravPtr == NULL;
} /* isRegisterWord */

// File scope (not nested in parseTypeRef): makeArrayType and the shared
// declarator parser (below) both need to construct/consume array sizes,
// and a struct type nested inside a function is only visible within that
// function's own scope in this codebase's Pascal-mirroring conventions.
struct rangeRec { int64_t asize; };
typedef rangeRec rangeList[20];

TPtr makeArrayType(int64_t asize, TPtr elem)
{
    bool makePacked;
    int64_t eltBits, numBits;
    int64_t sizeVal, bitsVal, perwordVal, pcksizeVal;
    TPtr arrayType{};

    eltBits = typeBits(elem);
    /* An array of chars packs, six to a word as b6cc packs it, and so does
       one of narrow integers or of records narrower than a word; nothing
       wider than half a word does. */
    makePacked = (elem == CharType or isNarrowInt(elem) or
                  elem.p.pk == kindStruct) and eltBits <= 24;
    InternRec * icand = internHead;
    while (icand) {
        arrayType = icand->ityp;
        if (arrayType.p.pk == kindArray and
            arrayType.rep()->base == elem and
            arrayType.rep()->asize == asize and
            ((arrayType.p.pad != 0) == makePacked))
            return arrayType;
        icand = icand->inext;
    }
    bitsVal = 48;
    perwordVal = 0;
    pcksizeVal = 0;
    if (makePacked) {
        eltBits = 48 / eltBits;
        if (eltBits == 9) {
            eltBits = 8;
        } else if (eltBits == 5) {
            eltBits = 4;
        }
        perwordVal = eltBits;
        pcksizeVal = 48 / eltBits;
        eltBits = asize * pcksizeVal;
        if (eltBits % 48 == 0)
            numBits = 0;
        else
            numBits = 1;
        sizeVal = eltBits / 48 + numBits;
        if (sizeVal == 1)
            bitsVal = eltBits;
    } else if (byteSize(elem) % 6 != 0 and isCharBased(elem)) {
        /* Rows of chars whose length is not whole words follow one another
           byte by byte, as b6cc lays them. */
        sizeVal = (asize * byteSize(elem) + 5) / 6;
    } else {
        sizeVal = asize * typeSize(elem);
    }
    arrayType.setRep(besm6_alloc_record<Types>(offsetof(Types, szArray)));
    arrayType.rep()->asize = asize;
    arrayType.rep()->base = elem;
    arrayType.rep()->perword = perwordVal;
    arrayType.p.psize = sizeVal;
    arrayType.p.bits = bitsVal;
    arrayType.p.pad = pcksizeVal;
    arrayType.p.pk = kindArray;
    icand = new InternRec;
    icand->ityp = arrayType;
    icand->inext = internHead;
    internHead = icand;
    return arrayType;
} /* makeArrayType */

// A type name entered in the current scope: a typedef, or a tag in the
// mirror bucket.
IdentRecPtr enterType(int64_t name, int64_t bkt, TPtr typ)
{
    IdentRecPtr np = besm6_alloc_record<IdentRec>(offsetof(IdentRec, szBase));
    np->id = name;
    np->typ = typ;
    np->pck.nidx = ord(symHash[bkt]);
    np->pck.offset = curFrameRegTemplate;
    np->pck.cl = TYPEID;
    symHash[bkt] = np;
    return np;
} /* enterType */

typedef std::pair<int64_t, int64_t> pair;
typedef pair pair7[7];
typedef struct {
        int64_t size, count;
        pair7 pairs;
        int64_t runWord, runFree;   // the byte run of chars: its word, bits left
} caserec;
/* The state of the parseTypeRef call at hand, which the routines below share.
   parseTypeRef recurses, by way of parseRecordDecl, and keeps its caller's
   around the call. */
struct trstate {
    caserec cases;
    TPtr curType;
    IdentRecPtr curEnum, curField, lastEnum;
    IdentRecPtr tag;            // the tag the record or enum being parsed completes
};
static trstate ts;
static bool lsbOrder;           // '__lsb': fields fill the word from bit 0
// Set when parseTypeRef resolved its base type via the forward-reference
// placeholder path (an undefined name used mid-typedef, e.g.
// 'typedef expr *eptr;' parsed before 'expr' itself is defined): the
// returned type is a heap-allocated (allocPtr, not compact getPtrType)
// pointer-to-int stand-in whose base field the *later* real definition of
// the name patches in place. Callers applying a declarator '*' directly to
// such a type must reuse it as-is instead of wrapping it in another
// getPtrType -- see parseOneDeclarator.
bool isForwardRef;

// What a tag names before its body, and a typedef name before its
// definition: a pointer, whose base the body or the definition sets.
static TPtr mkStandIn(TPtr toType)
{
    TPtr p{};
    p.setRep(besm6_alloc_record<Types>(offsetof(Types, szPtr)));
    p.rep()->base = toType;
    p.p.psize = 1;
    p.p.bits = 15;
    p.p.pk = kindPtr;
    return p;
} /* mkStandIn */

// The keyword and the tag after it, if any.  A tag without a body: the
// type it names is curType, and the answer true.  Otherwise tag is the
// entry the body completes, entered first so that the body can point to
// itself.
static bool readTag()
{
    int64_t tagName, tagBucket;
    bool isEnum = SY == ENUMSY;
    inSymbol();
    if (SY != IDENT and SY != TYPESY)
        return false;
    tagName = curIdent;
    tagBucket = bucket;
    IdentRecPtr found = hashTravPtr;
    inSymbol();
    bool useOnly = SY != BEGINSY;
    if (found == NULL or
        (not useOnly and found->pck.offset != curFrameRegTemplate)) {
        if (useOnly and isEnum) {
            error(errNotAType);
            ts.curType = IntegerType;
            return true;
        }
        found = enterType(tagName, tagBucket, mkStandIn(IntegerType));
    } else if (not useOnly and found->typ.p.pk != kindPtr) {
        error(errIdentAlreadyDefined);
        return false;
    }
    if (useOnly) {
        ts.curType = found->typ;
        isForwardRef = ts.curType.p.pk == kindPtr;
        return true;
    }
    ts.tag = found;
    return false;
} /* readTag */

static void definePtrType(TPtr toType)
{
    IdentRecPtr & typelist = curRout.typelist;
    ts.curType = mkStandIn(toType);
    ts.curEnum = besm6_alloc_record<IdentRec>(offsetof(IdentRec, szBase));
    ts.curEnum->pck.nidx = ord(typelist);
    ts.curEnum->id = curIdent;
    ts.curEnum->pck.offset = lineCnt;
    ts.curEnum->typ = ts.curType;
    ts.curEnum->pck.cl = TYPEID;
    typelist = ts.curEnum;
} /* definePtrType */

TPtr parseTypeRef(int64_t skipTarget);

// --- Unified C declarator parsing -----------------------------------
//
// One declarator grammar shared by variable/typedef/struct-field
// declarations (grouped: one type-spec, comma-separated declarator
// list) and routine parameters (individual: each comma-separated item
// carries its own type-spec).
//
// Placed here (right after parseTypeRef's declaration, ahead of its
// out-of-line constructor and of parseRecordDecl) so both can call
// parseGroupedDecls; parseArrSz's full definition comes later, hence
// the forward declaration.
void parseArrSz(int64_t & asize);
void parseConstDeclValue(TPtr declared, TPtr &typ, Word &value);
void constExpr();

struct Declarator {
    int64_t name = 0;
    int64_t bucket = 0;
    // A record member's width, where it is a pointer's, an enum's or a
    // record's: those keep their type, and packOneField takes it from fpk.
    int64_t width = 0;
    // wasDefined mirrors isDefined, meaningful only under lookDef, which is
    // the typedef and parameter namespaces: inSymbol's case 0 sets isDefined
    // when an entry already exists at the current scope. The plain variable
    // and routine declaration loop runs in lookUse, so wasDefined is false
    // throughout it. lookField (struct fields) never sets isDefined at all --
    // its own match check leaves hashTravPtr pointing at the match (or NULL),
    // captured below as foundRec (foundRec != NULL is the field "already
    // defined" signal).
     bool wasDefined = false;
    // The matched symbol-table entry itself (NULL if none), so a caller
    // merging routine/variable dispatch (see the unified TYPESY
    // loop in programme's constructor) can check cl/preDefLink/typ to
    // recognize a forward-declared routine being redefined, without a
    // second hash lookup.
    IdentRecPtr foundRec = NULL;
    TPtr type{};
    // The declarator applied nothing but '*' ops, so it is a name a routine
    // header may use: 'T name', 'T *name'.  An opFun ('T (*fp)(args)') or an
    // opArray ('T a[3]') clears it, and those are variables.
    bool ptrOnly = true;
};

// One declarator operator.  opFun carries the parameter signature its
// '(...)' spelled out; opArray carries its bounds.
enum DclOpKind { opPtr, opArray, opFun };

struct DclOp {
    DclOpKind opKind;
    SigPtr sig;
    /* The routine-type flags the parameter list implies: [23] when it ended
       with '...', none otherwise.  Held per operator because one declarator
       can nest several opFun operators, each with a list of its own. */
    int64_t sigFlags;
    rangeRec range;
};

// Set by parseParameters and parseSignature around their parseOneDeclarator
// calls: in a parameter list the declarator may be abstract, i.e. carry no
// name at all.  A global, so parseOneDeclarator's other call sites, none of
// which can accept an abstract declarator, stay as they are.
bool nameOptional = false;

// parseSignature's second result, mirroring work.p2c, where a routine has
// only one: the flags its list implies, for the caller to store in the
// operator it is filling.  Written last thing before the return, so a nested
// signature's value cannot outlive the one that encloses it.
int64_t sigVarFlag = 0;

// Set by a parameter list around its declarator, and there alone, where
// 'int q[]' is legal because the extent is discarded when the parameter
// becomes a pointer.  nameOptional, set at the same two places, will not do:
// readTypeName sets that as well, and a type name with no extent --
// 'sizeof(int[])' -- is as wrong here as it is in C.
bool noExtentOk = false;

// Words placed by the initializer just parsed, which is what sizes an array
// whose declarator left its extent out.
int64_t initWords = 0;

// The parameter list of a function declarator, as a signature: types and
// nothing else, the names (if any) discarded.  Defined below, after
// parseOneDeclarator, which it calls for each parameter.
SigPtr parseSignature();

// '*'* ('(' declarator ')' | IDENT) ('[' range ']' | '(' signature ')')*
// Collects pointer/array/function operators while descending; the caller
// applies them in reverse so precedence matches C: `int *a[10]` is an array
// of pointers (the array op is pushed by the inner IDENT case before the
// enclosing '*' case pushes its own op on the way back out); `int
// (*row)[3]` is a pointer to an array (the parens make the '*' push
// before the outer '[3]' does), and `int (*f)(char)` is a pointer to a
// routine, the '*' likewise pushed before the function op.
// The '(' suffix is taken only after a parenthesized declarator, which is
// exactly where C puts it: in `int f(char)` and `int *f(char)` the '(' binds
// to the name and declares a routine, whose parameter list belongs to
// parseParameters (it gives the parameters records of their own), while in
// `int (*f)(char)` it binds to the group and is part of a type.
void readDeclaratorCore(std::vector<DclOp> & ops, Declarator & d)
{
    bool wasGroup = false;
    if (charClass == MUL) {
        inSymbol();
        while (SY == CONSTSY)   // char *const p: dropped as well
            inSymbol();
        readDeclaratorCore(ops, d);
        ops.push_back({opPtr, NULL, {}});
    } else if (SY == LPAREN) {
        inSymbol();
        readDeclaratorCore(ops, d);
        checkSymAndRead(RPAREN);
        wasGroup = true;
    } else if (SY == IDENT) {
        d.name = curIdent;
        d.bucket = bucket;
        d.wasDefined = isDefined;
        d.foundRec = hashTravPtr;
        inSymbol();
    } else if (nameOptional and has(Bits(RPAREN, COMMA, LBRACK), SY)) {
        // Abstract declarator: a formal parameter's name is optional
        // ('int', 'int *', 'int [3]').  work.p2c's curDeclarator is a
        // global and clears the fields the name would have filled; mirrored
        // here, where Declarator is fresh per call.
        d.name = 0;
        d.bucket = 0;
        d.wasDefined = false;
        d.foundRec = NULL;
    } else {
        error(errNoIdent);
        d.name = 0;
    }
    while (SY == LBRACK or (wasGroup and SY == LPAREN)) {
        if (SY == LPAREN) {
            SigPtr sig = parseSignature();
            ops.push_back({opFun, sig, sigVarFlag, {}});
        } else {
            rangeRec r{};
            parseArrSz(r.asize);
            checkSymAndRead(RBRACK);
            ops.push_back({opArray, NULL, 0, r});
        }
    }
}

// ops is applied innermost-first (reverse of source order), so the
// outermost dimension is ops.front(), processed last.
Declarator parseOneDeclarator(TPtr baseType, bool forwardRef = false)
{
    Declarator d;
    std::vector<DclOp> ops;
    readDeclaratorCore(ops, d);
    d.type = baseType;
    bool firstOp = true;
    for (auto it = ops.rbegin(); it != ops.rend(); ++it) {
        /* A switch loads the field once per operator and turns each kind
           into a label. */
        switch (it->opKind) {
        case opPtr:
            // baseType is already the forward-reference placeholder
            // pointer itself (see isForwardRef) -- applying
            // getPtrType on top would compact-encode a second, bogus
            // pointer-to-pointer layer that never gets patched when the
            // real type is later defined. Only the very first op can be
            // this case (it's applied directly to baseType).
            if (not (firstOp and forwardRef))
                d.type = getPtrType(d.type);
            break;
        case opFun:
            d.type = mkRoutineTyp(d.type, it->sig, it->sigFlags);
            d.ptrOnly = false;
            break;
        default:
            d.type = makeArrayType(it->range.asize, d.type);
            d.ptrOnly = false;
        }
        firstOp = false;
    }
    return d;
}

// A type name: a type-spec and an abstract declarator, the pair a parameter
// list takes, so `char *`, `int **`, `int (*)(char)` and `int[4]` all name
// a type.  A cast reads one, and so do sizeof and offsetof.
// Entered with SY on the TYPESY that opens the name; leaves SY on the token
// that follows it, which the caller checks -- ')' for a cast or sizeof, ',' or
// ')' for offsetof.
// nameOptional is restored rather than cleared: parseArrSz evaluates a
// constant bound where it stands, so a type name can be read while an
// enclosing declarator is still open.
TPtr readTypeName()
{
    TPtr nameBase = symType;
    bool fwd = false;
    if (has(Bits(STRUCTSY, UNIONSY, ENUMSY, CONSTSY), SY)) {
        nameBase = parseTypeRef(skipToSet | Bits(RPAREN, COMMA));
        fwd = isForwardRef;
    } else
        inSymbol();
    bool wasOptional = nameOptional;
    nameOptional = true;
    Declarator d = parseOneDeclarator(nameBase, fwd);
    nameOptional = wasOptional;
    return d.type;
}

// '(' (typeref declarator (',' typeref declarator)*)? ')', with SY at the
// '(': the parameter list of a function declarator.  Only the types reach
// the signature; a name spelled out here is read and dropped, since these
// parameters have no storage and no scope to be visible in.  Every entry is
// VARID -- a parameter taken by address is not expressible in a type.
// `(void)' is an empty list: with SY on the type void and `)' the next
// character, SY moves on to the `)'.  Anything else stays as it is, so
// `void *p' is an ordinary parameter.
void voidList()
{
    if (SY == TYPESY and symType == voidType) {
        while (skipSp()) ;
        if (CH == ')')
            inSymbol();
    }
} /* voidList */

SigPtr parseSignature()
{
    SigPtr head = NULL, last = NULL, cur;
    int64_t flags = 0;
    inSymbol();
    voidList();
    if (SY != RPAREN) {
        bool noComma;
        do {
            if (SY == ELLIPSIS) {
                /* The tail marker, under the same rules as in a parameter
                   list: written last, and never the only item.  Breaking out
                   leaves checkSymAndRead(RPAREN) to insist it was last. */
                if (head == NULL)
                    error(errBadSymbol);
                cur = mkEllipsisSig(0);
                if (last == NULL)
                    head = cur;
                else
                    last->next = cur;
                flags = Bits(23);
                inSymbol();
                break;
            }
            TPtr paramType{};
            paramType = parseTypeRef(skipToSet | Bits(IDENT, RPAREN, COMMA));
            nameOptional = true;
            noExtentOk = true;
            Declarator d = parseOneDeclarator(paramType, isForwardRef);
            nameOptional = false;
            noExtentOk = false;
            if (d.type.p.pk == kindArray)
                d.type = getPtrType(d.type.rep()->base);
            cur = new SigRec;
            cur->s1.pclass = VARID;
            cur->ptyp = d.type;
            cur->next = NULL;
            if (last == NULL)
                head = cur;
            else
                last->next = cur;
            last = cur;
            noComma = (SY != COMMA);
            if (not noComma)
                inSymbol();
        } while (not noComma);
    }
    checkSymAndRead(RPAREN);
    sigVarFlag = flags;
    return head;
}

// Parses 'TYPE decl (, decl)* ;' (the grouped form used by variable,
// typedef and struct-field declarations): one type-spec via
// parseTypeRef, then comma-separated declarators sharing it. Caller
// supplies `reg` to register each resulting declarator (as a variable,
// a typedef name, or a field).
void parseGroupedDecls(int64_t skipTarget,
                       std::function<void(Declarator&)> reg,
                       bool fieldWidths = false, const TPtr * given = nullptr)
{
    TPtr baseTy{};
    // reg() runs once parseTypeRef has put the enclosing record's state back:
    // packOneField reads that record's running bit-packing state in ts.cases.
    // given: the type-spec, already read by the caller.
    bool forwardRef;
    if (given) {
        baseTy = *given;
    } else {
        baseTy = parseTypeRef(skipTarget | Bits(COMMA, SEMICOLON));
    }
    forwardRef = isForwardRef;
    bool more;
    do {
        Declarator d = parseOneDeclarator(baseTy, forwardRef);
        // C spelling: a record bit width follows this declarator, so each
        // member in a comma group may choose its own.  The field keeps the
        // narrow integer type used by the existing prefix spelling.
        // An integer takes the narrow type; a pointer, a record or another
        // scalar -- a char, an enum -- keeps its own and the width, not less
        // than it needs.
        if (fieldWidths and SY == COLON) {
            bool fieldIsInt = isIntTyp(d.type);
            bool fieldIsNarrow = d.type.p.pk == kindPtr or
                d.type.p.pk == kindStruct or d.type.p.pk == kindScalar;
            if (not fieldIsInt and not fieldIsNarrow)
                error(62); /* errIntegerNeeded */
            inSymbol();
            if (SY != INTCONST) {
                error(errNumberTooLarge);
            } else {
                int64_t fieldWidth = curToken.ii;
                inSymbol();
                if (fieldIsInt)
                    d.type = mkIntScl(fieldWidth);
                else if (not fieldIsNarrow)
                    ;
                else if (fieldWidth < typeBits(d.type) or 48 < fieldWidth or
                         (isFatPtr(d.type) and fieldWidth != 48))
                    error(errNumberTooLarge);
                else
                    d.width = fieldWidth;
            }
        }
        if (d.name)
            reg(d);
        more = (SY == COMMA);
        if (more)
            inSymbol();
    } while (more);
    checkSymAndRead(SEMICOLON);
}

// True if union member `c` extends the union past the running maximum `mx`.
// Bigger by word size, or (for a single packed word) using more bits --
// preserving the exact overlap rule of the former variant-tail loop.
static bool unionMemberBigger(const caserec & mx,
                              const caserec & c)
{
    return (mx.size < c.size) or
           ((c.size == 1) and (mx.size == 1) and
            (c.count == 1) and (mx.count == 1) and
            (c.pairs[0].first < mx.pairs[0].first));
}

// Assigns fld's offset (and, in a __packed struct, its bit shift/width)
// within the enclosing record's shared bit-packing state (cases), then
// bumps that state past fld. Called once per field of a C-style
// grouped declaration ('TYPE a, b;'), each with its own already-resolved
// fldType (a, b may differ once pointer/array declarator ops are applied).
static void packOneField(IdentRecPtr fld, TPtr fldType, bool recIsLsb)
{
    int64_t fieldWidth, pairIdx, minFirst, scanIdx, curFirst;
    pair * curSlot;

    fld->typ = fldType;
    /* A member with a width packs, first fit into the words of bit fields:
       one given as name:N (kept in fpk.width, for a pointer or an enum), or
       a narrow integer.  A char and an array of chars take the byte run,
       which never shares a word with bit fields; anything else a word. */
    fieldWidth = fld->fpk.width;
    if (fieldWidth == 0 and isNarrowInt(fldType))
        fieldWidth = typeBits(fldType);
    if (fieldWidth != 0 and fieldWidth != 48) {
        fld->fpk.pckfield = true;
        fld->fpk.width = fieldWidth;
        for (pairIdx = 0; pairIdx < ts.cases.count; ++pairIdx) {
L11523:     curSlot = &ts.cases.pairs[pairIdx];
            if (curSlot->first >= fieldWidth) {
                fld->fpk.shift = 48 - curSlot->first;
                fld->pck.offset = curSlot->second;
                if (not recIsLsb)
                    fld->fpk.shift = 48 - fld->fpk.width - fld->fpk.shift;
                curSlot->first = curSlot->first - fieldWidth;
                if (curSlot->first == 0) {
                    ts.cases.count = ts.cases.count - 1;
                    ts.cases.pairs[pairIdx] = ts.cases.pairs[ts.cases.count];
                }
                return;
            }
        }
        if (ts.cases.count != 7) {
            pairIdx = ts.cases.count;
            ts.cases.count = ts.cases.count + 1;
        } else {
            minFirst = 48;
            for (scanIdx = 0; scanIdx < 7; ++scanIdx) {
                curFirst = ts.cases.pairs[scanIdx].first;
                if (curFirst < minFirst) {
                    minFirst = curFirst;
                    pairIdx = scanIdx;
                }
            } /* for */
        }
        ts.cases.pairs[pairIdx] = std::make_pair(48, ts.cases.size);
        ts.cases.size = ts.cases.size + 1;
        goto L11523;
    } else if (fldType == CharType) {
        /* The next byte of the word the chars just before it began, from
           the top down, as b6cc lays them. */
        if (ts.cases.runFree < 8 or ts.cases.runWord != ts.cases.size - 1) {
            ts.cases.runWord = ts.cases.size;
            ts.cases.runFree = 48;
            ts.cases.size = ts.cases.size + 1;
        }
        fld->fpk.pckfield = true;
        fld->fpk.width = 8;
        fld->fpk.shift = ts.cases.runFree - 8;
        fld->pck.offset = ts.cases.runWord;
        ts.cases.runFree = ts.cases.runFree - 8;
    } else if (fldType.p.pk == kindArray and isCharBased(fldType)) {
        /* An array of chars goes on from the last char's byte, and what
           follows it from its own last; its first byte is kept in shift. */
        int64_t bias = 0;
        if (ts.cases.runFree >= 8 and ts.cases.runWord == ts.cases.size - 1) {
            bias = (48 - ts.cases.runFree) / 8;
            fld->pck.offset = ts.cases.runWord;
        } else
            fld->pck.offset = ts.cases.size;
        fld->fpk.pckfield = false;
        fld->fpk.shift = bias;
        int64_t endByte = bias + byteSize(fldType);
        ts.cases.size = fld->pck.offset + (endByte + 5) / 6;
        ts.cases.runFree = 0;
        if (endByte % 6 != 0) {
            ts.cases.runWord = ts.cases.size - 1;
            ts.cases.runFree = 48 - 8 * (endByte % 6);
        }
    } else {
        fld->fpk.pckfield = false;
        fld->pck.offset = ts.cases.size;
        ts.cases.size = ts.cases.size + typeSize(fldType);
    }
} /* packOneField */

// An anonymous member, `struct { ... };' in a record body: a record of its
// own, recTy, in a field that has no name, whose names -- its own aliases
// among them -- become this record's too, each at its place inside it.
// cases1 is a union's base, cases2 its running extent.
static void promoteMember(TPtr recTy, bool isUnion, const caserec & cases1,
                          caserec & cases2, bool recIsLsb)
{
    IdentRecPtr hidden = besm6_alloc_record<IdentRec>(
        offsetof(IdentRec, szField));
    hidden->id = 0;
    hidden->pck.nidx = 0;
    hidden->pck.cl = FIELDID;
    hidden->list() = NULL;
    hidden->uptype() = ts.curType;
    hidden->fpk.pckfield = false;
    hidden->fpk.shift = 0;
    hidden->fpk.width = 0;
    hidden->typ = recTy;
    if (ts.curType.rep()->fields == NULL)
        ts.curType.rep()->fields = hidden;
    else
        ts.lastEnum->list() = hidden;
    ts.lastEnum = hidden;
    if (isUnion)
        ts.cases = cases1;
    packOneField(hidden, recTy, recIsLsb);
    if (isUnion and unionMemberBigger(cases2, ts.cases))
        cases2 = ts.cases;
    for (IdentRecPtr f = recTy.rep()->fields; f; f = f->list()) {
        if (f->id == 0)
            continue;
        int64_t b = bucketOf(f->id);
        for (IdentRecPtr g = fieldHash[b]; g; g = g->next())
            if (g->id == f->id and g->uptype() == ts.curType)
                error(errIdentAlreadyDefined);
        IdentRecPtr a = besm6_alloc_record<IdentRec>(
            offsetof(IdentRec, szField));
        a->id = f->id;
        a->pck.nidx = ord(fieldHash[b]);
        a->pck.cl = FIELDID;
        a->pck.offset = f->pck.offset + hidden->pck.offset;
        a->list() = NULL;
        a->uptype() = ts.curType;
        a->fpk = f->fpk;
        a->typ = f->typ;
        fieldHash[b] = a;
        ts.lastEnum->list() = a;
        ts.lastEnum = a;
    }
} /* promoteMember */

static void parseRecordDecl(TPtr & rectype, bool isOuterDecl_, bool isUnion,
                            int64_t skipTarget)
{
    IdentRecPtr prevField;
    caserec cases1, cases2;
    // lsbOrder is shared, and parsing a member's own type-spec resets it, so
    // the record's own order is kept here.
    bool recIsLsb = lsbOrder;
    int64_t savedLookup2 = lookup2;

    if (SY != BEGINSY)
        requiredSymErr(BEGINSY);
    // lookup2 (not just lookupMode) must carry lookField through
    // parseTypeRef's own internal inSymbol() calls -- every inSymbol()
    // resets lookupMode := lookup2 on exit, so a field's declarator name
    // a few tokens into its type-spec is classified under whatever
    // lookup2 holds, not this line's lookupMode. Restored to the caller's
    // value below (this ctor recurses into itself for anonymous nested
    // members, and runs while an outer context's own lookup2 is still live).
    lookup2 = lookupMode = lookField;
    inSymbol();

    // A record body is a member list terminated by ENDSY. In a struct the
    // members are laid out sequentially; in a union they overlap at the base
    // (cases1) and the record spans the largest of them (cases2). A member is
    // a C field group ('TYPE a, b;' -- one FIELDID per declarator, packed
    // onto the shared flat field chain).  'struct { ... }' written there is a
    // record type of its own, as anywhere: with declarators it is their type,
    // and without, an anonymous member (promoteMember).
    cases1 = ts.cases;                     // union base: offset + packing state
    cases2 = ts.cases;                     // running max extent (union only)
    while (has(Bits(IDENT, TYPESY, ENUMSY, STRUCTSY) | Bits(UNIONSY, LSBSY, CONSTSY), SY)) {
        // 'struct {' may be an anonymous member; 'struct X' begins a type.
        bool anonymous = false;
        if (SY == STRUCTSY or SY == UNIONSY) {
            while (skipSp()) ;
            anonymous = CH == '{';
        }
        TPtr selType = parseTypeRef(skipTarget |
                                    Bits(UNIONSY, STRUCTSY, ENDSY) |
                                    Bits(COMMA, SEMICOLON));
        if (anonymous and SY == SEMICOLON) {
            promoteMember(selType, isUnion, cases1, cases2, recIsLsb);
            lookupMode = lookField;
            inSymbol();
        } else {
            parseGroupedDecls(skipTarget | Bits(UNIONSY, STRUCTSY, ENDSY),
                [&](Declarator & d) {
                    // In a union each declarator is a separate member starting
                    // at the union base.
                    if (isUnion)
                        ts.cases = cases1;
                    // lookField never sets isDefined (see Declarator);
                    // foundRec != NULL is the correct "already a field of this
                    // record" signal here.
                    if (d.foundRec)
                        error(errIdentAlreadyDefined);
                    ts.curEnum = besm6_alloc_record<IdentRec>(
                        offsetof(IdentRec, szField));
                    ts.curEnum->id = d.name;
                    ts.curEnum->pck.nidx = ord(fieldHash[d.bucket]);
                    ts.curEnum->pck.cl = FIELDID;
                    ts.curEnum->uptype() = ts.curType;
                    ts.curEnum->fpk.pckfield = false;
                    ts.curEnum->fpk.shift = 0;
                    ts.curEnum->fpk.width = d.width;
                    fieldHash[d.bucket] = ts.curEnum;
                    if (ts.curType.rep()->fields == NULL)
                        ts.curType.rep()->fields = ts.curEnum;
                    else
                        ts.lastEnum->list() = ts.curEnum;
                    ts.lastEnum = ts.curEnum;
                    packOneField(ts.curEnum, d.type, recIsLsb);
                    if (isUnion and unionMemberBigger(cases2, ts.cases))
                        cases2 = ts.cases;
                }, true, &selType);
        }
        lookupMode = lookField;
    }
    if (isUnion)
        ts.cases = cases2;

    // psize/bits belong to the *type* being defined; an inline anonymous
    // member (isOuterDecl_ == false) has no type of its own -- its extent is
    // already reflected in the shared `cases` that its caller reads.
    if (isOuterDecl_) {
        rectype.p.psize = ts.cases.size;
        if ((ts.cases.size == 1) and (ts.cases.count == 1))
            rectype.p.bits = 48 - ts.cases.pairs[0].first;
        else
            rectype.p.bits = 48;
        prevField = rectype.rep()->fields;
        while (prevField) {
            prevField->uptype() = rectype;
            prevField = prevField->list();
        }
    }
    lookup2 = savedLookup2;
    checkSymAndRead(ENDSY);
} /* parseRecordDecl */

// parseArrSz's definition lives past the Statement struct, next to the
// declaration-time constant-value parser.  Only the forward declaration
// (above) is visible here.

TPtr parseTypeRef(int64_t skipTarget)
{
    int64_t bitWidth, span, rangeCnt, curDim;
    int64_t nextEnum, enumName, enumBucket;
    bool hasExplicit;
    TPtr tempType{};
    rangeList ranges;
    rangeRec curRange;
    trstate savedTs;
    savedTs = ts;
    lsbOrder = false;
    isForwardRef = false;
    ts.tag = NULL;
L12247:
    if (SY == CONSTSY) {
        // A qualifier, read and dropped: nothing here is read-only.
        inSymbol();
        goto L12247;
    }
    if (SY == IDENT)
        markTypeSym();
    if (SY == ENUMSY) {
        if (readTag())
            goto L12460;
        checkSymAndRead(BEGINSY);
        span = 0;
        nextEnum = 0;
        hasExplicit = false;
        lookupMode = lookDef;
        ts.curField = NULL;
        ts.curType.setRep(
            besm6_alloc_record<Types>(offsetof(Types, szScalar)));
        while (SY == IDENT) {
            if (isDefined)
                error(errIdentAlreadyDefined);
            enumName = curIdent;
            enumBucket = bucket;
            inSymbol();
            // Optional '= constExpr': an explicit enumerator value.  Later
            // enumerators auto-increment from it, through the shared
            // const-expression path.
            if (charClass == ASSIGNOP) {
                /* The value names ordinary identifiers, as parseArrSz's do. */
                int64_t enumLookup = lookup2;
                lookup2 = lookupMode = lookUse;
                inSymbol();
                constExpr();
                lookup2 = enumLookup;
                if (ceTyp.rep() and ceTyp.p.pk == kindScalar)
                    nextEnum = ceVal.ii;
                else
                    error(62); /* errIntNeeded */
                hasExplicit = true;
            }
            ts.curEnum = besm6_alloc_record<IdentRec>(
                offsetof(IdentRec, szIdent));
            ts.curEnum->pck.nidx = ord(symHash[enumBucket]);
            ts.curEnum->id = enumName;
            ts.curEnum->pck.offset = curFrameRegTemplate;
            ts.curEnum->typ = ts.curType;
            ts.curEnum->pck.cl = ENUMID;
            ts.curEnum->list() = NULL;
            ts.curEnum->value() = nextEnum;
            symHash[enumBucket] = ts.curEnum;
            /* work.p2c increments an int and the machine keeps it one; here
               nextEnum is a 41-bit word in an int64_t, so the carry out of
               the sign bit has to be dropped rather than land in what would
               be the exponent field. */
            nextEnum = (nextEnum + 1) & INT41_MASK;
            span = span + 1;
            if (ts.curField == NULL) {
                ts.curType.rep()->enums = ts.curEnum;
            } else {
                ts.curField->list() = ts.curEnum;
            }
            ts.curField = ts.curEnum;
            if (SY == COMMA) {
                lookupMode = lookDef;
                inSymbol();
            } else {
                if (SY != ENDSY)
                    requiredSymErr(ENDSY);
            }
        }
        checkSymAndRead(ENDSY);
        if (ts.curField == NULL) {
            ts.curType = BooleanType;
            error(errNoIdent);
        } else {
            ts.curType.rep()->numen = span;
            // start = -1 suppresses the name table (the value then prints as
            // an integer): explicit values can be sparse or negative,
            // so there is no dense name array to index by value.
            ts.curType.rep()->start = hasExplicit ? -1 : 0;
            ts.curType.p.psize = 1;
            // Explicit values may be sparse or negative -> a full 48-bit
            // value field (like int); else the packed minimum.
            ts.curType.p.bits = hasExplicit ? 48
                             : (48 - minel((span - 1) & ((1L << 48) - 1)));
            ts.curType.p.pk = kindScalar;
            ts.curEnum = ts.curType.rep()->enums;
            while (ts.curEnum) {
                ts.curEnum->typ = ts.curType;
                ts.curEnum = ts.curEnum->list();
            }
        }
    } else
    if (charClass == MUL) {
        inSymbol();
        if (not (SY == IDENT or SY == TYPESY)) {
            error(errNoIdent);
            ts.curType = voidPtr;
        } else {
            if (SY == TYPESY) {
                ts.curType = getPtrType(symType);
            } else if (hashTravPtr == NULL) {
                if (inTypeDef) {
                    if (knownInType(ts.curEnum)) {
                        ts.curType = ts.curEnum->typ;
                    } else {
                        definePtrType(IntegerType);
                    }
                } else {
L12366:             error(errNotAType);
                    ts.curType = voidPtr;
                }
            } else
                goto L12366;
            inSymbol();
        }
    } else if (SY == IDENT or SY == TYPESY) {
        if (SY == TYPESY) {
            ts.curType = symType;
        } else if (hashTravPtr == NULL and inTypeDef) {
            // C-style forward-referenced typedef pointer, e.g.
            // 'typedef expr *eptr;' parsed before 'expr' itself is
            // defined (common for mutually-recursive record types).
            // Mirrors the '^expr' handling in the MUL branch above,
            // just entered from a bare (not '*'-prefixed) name because
            // here the '*' is the caller's declarator, not ours.
            if (knownInType(ts.curEnum)) {
                ts.curType = ts.curEnum->typ;
            } else {
                definePtrType(IntegerType);
            }
            isForwardRef = true;
        } else
            goto L12366;
        inSymbol();
        // A run of type specifiers is one type: this machine has one integer,
        // so 'unsigned', 'long long', 'short int' and the rest all name it.
        // A later specifier that is not int wins, making 'unsigned char' a
        // char.  Only a built-in type keyword is taken -- a typedef name is
        // raised to TYPESY by markTypeSym, which does not run here.
        while (isIntTyp(ts.curType) and SY == TYPESY) {
            ts.curType = symType;
            inSymbol();
        }
        if (isIntTyp(ts.curType) and SY == COLON) {
            inSymbol();
            if (SY != INTCONST)
                error(errNumberTooLarge);
            else {
                bitWidth = curToken.ii;
                inSymbol();
                ts.curType = mkIntScl(bitWidth);
            }
        }
    } else {
        if (SY == LSBSY) {
            // '__lsb' packs the bit fields of a struct from the low end of
            // the word, the first at bit 0, instead of from the high end.
            lsbOrder = true;
            inSymbol();
            goto L12247;
        }
        if (SY == STRUCTSY or SY == UNIONSY) {
            // A union is a kindStruct whose members overlap (same base offset,
            // size = max member); the only difference from a struct is the
            // layout mode passed to parseRecordDecl.
            bool typeIsUnion = (SY == UNIONSY);
            if (readTag())
                goto L12460;
            ts.curType.setRep(
                besm6_alloc_record<Types>(offsetof(Types, szStruct)));
            ts.curType.rep()->variants.setRep(NULL);
            ts.curType.rep()->fields = NULL;
            ts.curType.rep()->flag = false;
            ts.curType.rep()->lsbord = lsbOrder;
            ts.curType.p.psize = 0;
            ts.curType.p.bits = 48;
            ts.curType.p.pk = kindStruct;
            // Captured after curType's word is fully set (psize/bits/pk),
            // not right after setRep(): fieldOwner is compared word-for-word
            // (TPtr::operator==) against each field's uptype() in
            // inSymbol's lookField case, so a premature snapshot here
            // would silently defeat every "already a field of this
            // record" duplicate check.
            TPtr outerOwner = fieldOwner;   // a record defined inside another's body
            fieldOwner = ts.curType;
            ts.cases.size = 0;
            ts.cases.count = 0;
            ts.cases.runFree = 0;
            parseRecordDecl(ts.curType, true, typeIsUnion, skipTarget);
            fieldOwner = outerOwner;
            // Defined, the record is no forward reference, whatever a
            // member's type left here: a declarator's `*' is its own.
            isForwardRef = false;
        } else {
            error(errNotAType);
        }
    }
    if (ts.tag != NULL) {
        ts.tag->typ.rep()->base = ts.curType;
        ts.tag->typ = ts.curType;
    }
L12460:
    tempType = ts.curType;
    rangeCnt = 0;
    while (SY == LBRACK) {
        parseArrSz(curRange.asize);
        if (rangeCnt == 20) {
            error(errVarTooComplex);
        } else {
            ranges[rangeCnt] = curRange;
            rangeCnt = rangeCnt + 1;
        }
        checkSymAndRead(RBRACK);
    }
    ts.curType = tempType;
    for (curDim = rangeCnt - 1; curDim >= 0; --curDim) {
        ts.curType = makeArrayType(ranges[curDim].asize, ts.curType);
    }
/* L13020: */
    if (errors)
        skip(skipToSet | Bits(RPAREN, RBRACK, SEMICOLON));
    TPtr result = ts.curType;
    ts = savedTs;
    return result;
} /* parseTypeRef */

/* Lay an enumeration's names into the constant pool, once, and remember
   where: 'start' is the offset the ordinal indexes from, and is what a cast
   to a text word reads.  Only a type that kept a dense name table gets one
   -- explicit enumerator values leave start at -1. */
/* A word of eight six-bit characters, which is what an identifier is stored
   as and what %t writes.  Named by its shape rather than by a type of its
   own, so any spelling of it -- a typedef, or the type written out in the
   cast -- is the same type here. */
bool isTextWord(TPtr arg)
{
    return arg.p.pk == kindArray and typeSize(arg) == 1 and
           arg.rep()->asize == 8 and arg.rep()->perword == 8;
} /* isTextWord */

bool isMain(IdentRecPtr rout)
{
    return rout->id == toText("main") and curProcNesting == 2;
} /* isMain */

void parseDecls(int64_t declKind)
{
    switch (declKind) {
    case 0: {
        lookupMode = lookDef;
        inSymbol();
        if (SY != IDENT)
            errAndSkip(3, skipToSet | Bits(IDENT));
    } break;
    case 1: {
        prevErrPos = 0;
        printf("IDENT ");
        printTextWord(errName);
        printf(" IN LINE %ld\n", (long)curIdRec->pck.offset);
    } break;
    } /* case */
} /* parseDecls */

/* A goto label mentioned, defined when isDef: its slot, or -1 for an error;
   isNew when this mention made it. */
static int64_t labCheckAndDefine(bool isDef, bool &isNew)
{
    int64_t labIdx;
    int64_t &labFence = curRout.labFence;

    isNew = false;
    labIdx = numLabTop - 1;
    while (labIdx >= labFence and numLabs[labIdx].id != curToken)
        labIdx = labIdx - 1;
    if (labIdx < labFence) {
        if (numLabTop >= 20) {
            error(50); /* errSymbolTableOverflow */
            return -1;
        }
        numLabs[numLabTop].id = curToken;
        numLabs[numLabTop].line = lineCnt;
        numLabs[numLabTop].defined = false;
        labIdx = numLabTop;
        numLabTop = numLabTop + 1;
        isNew = true;
    }
    if (isDef) {
        if (numLabs[labIdx].defined) {
            errLine = numLabs[labIdx].line;
            error(17); /* errLblAlreadyDefinedInLine */
            return -1;
        }
        numLabs[labIdx].line = lineCnt;
        numLabs[labIdx].defined = true;
    }
    return labIdx;
} /* labCheckAndDefine */

void Statement();

bool isCharArray(TPtr arg)
{
    return arg.p.pk == kindArray and arg.rep()->base == CharType;
} /* isCharArray */

/* The TEXT-literal analog of isCharArray: a t"..." literal's element type
   is the same interned mkIntScl(6) every packed int:6 array in the compile
   already shares, never CharType. */
bool isTextArray(TPtr arg)
{
    return arg.p.pk == kindArray and arg.rep()->base == mkIntScl(6);
} /* isTextArray */

/* An array used as a value is the address of its first element, as in C.
   Anything else comes back as it stands, so a call site may apply this
   unconditionally.  A char array yields a fat pointer, to the first byte of
   its first word where it is packed and to the last byte where each element
   has a word to itself.  A string literal is an array constant whose payload
   is either its word or its pool offset; setAddrTo makes either form
   addressable.  Any other array that is not an lvalue -- the result of a cast
   -- has no address to take and is left for the caller's type check to
   refuse. */
ExprPtr decayArray(ExprPtr e)
{
    if (e->vt.typ.p.pk != kindArray or
       (not has(lvalOpSet, e->op) and e->op != GETENUM))
        return e;
    if (not isCharArray(e->vt.typ))
        return mkRef(e, getPtrType(e->vt.typ.rep()->base));
    if (not charAligned(e))
        return charArrFat(e);
    return mkFat(mkRef(e, IntegerType), charPtrType, e->vt.typ.p.pad == 0);
} /* decayArray */

/* The lvalue of a compound assignment or of ++/--: a char of a packed array
   at an index that is not cheap to compute twice goes through a char
   pointer, which the code generator saves once. */
ExprPtr rmwLval(ExprPtr lv)
{
    ExprPtr idx;
    if (lv->op != GETELT or not isCharArray(lv->expr1->vt.typ) or
        (lv->expr1->op == GETVAR and lv->expr1->id1 == flatMemVar))
        return lv;
    idx = lv->expr2;
    while ((idx->op == INTPLUS or idx->op == INTMINUS) and
           idx->expr2->op == GETENUM)
        idx = idx->expr1;
    if (idx->op == GETVAR or idx->op == GETENUM)
        return lv;
    return flatMemAt(mkByteAdd(decayArray(lv->expr1), lv->expr2));
} /* rmwLval */

void expression();
void fullExpression();
void parseCallArgs(IdentRecPtr subroutine, ExprPtr callee);

/* Recovery for an error that leaves nothing to build a value from: skip to a
   token a statement can end on, and stand an undefined-variable node in for
   the value.  The caller reports the error and returns, so the expression
   finishes with a well-typed placeholder and the parse carries on from the
   terminator. */
void badExpr()
{
    skip(skipToSet | statEndSys);
    curExpr = uVarPtr;
} /* badExpr */

/* parsePostfix: consume any chain of postfix operators (@, .field, [idx],
   (args)) acting on curExpr.  Returns with SY pointing at the first token that is
   neither a postfix operator nor the trailing `]` of an index list.  Safe
   to call when the next token isn't a postfix at all (loop simply exits). */
void parsePostfix()
{
    ExprPtr postNode;
    TPtr opTyp, baseTyp;
    Kind typKind;
    int64_t idxStep;
L13462:
    opTyp = curExpr->vt.typ;
    typKind = (Kind)opTyp.p.pk;
    if (SY == ARROW) {
        /* '->' is deref + struct field selection; build DEREF here,
           then jump to label 55 to consume the field IDENT.  The pointee
           goes through baseTyp because it is needed again below, for the
           DEREF node and for opTyp (mirrors work.p2c). */
        postNode = new Expr;
        postNode->expr1 = curExpr;
        baseTyp = typKind == kindPtr ? ptrBase(opTyp) : opTyp;
        if (typKind == kindPtr and
            baseTyp.p.pk == kindStruct) {
            // Through a register pointer the record is already pinned: its
            // name, typed as the record, stands for it, and the code generator
            // makes it the pin's `with` entry, so the field access costs the
            // one instruction it costs under `with`.
            if (isRegName(curExpr))
                curExpr = mkExpr(GETVAR, baseTyp, (ExprPtr)curExpr->id1, NULL);
            else {
                postNode->vt.typ = baseTyp;
                postNode->op = DEREF;
                curExpr = postNode;
            }
            opTyp = baseTyp;
            goto L55;
        } else {
            stmtName = "  ->  ";
            error(errWrongVarTypeBefore);
            postNode->vt.typ = opTyp;
        }
        curExpr = postNode;
        inSymbol();
    } else if (SY == PERIOD) {
        if (typKind == kindStruct) {
L55:        lookupMode = lookField;
            fieldOwner = opTyp;
            inSymbol();
            if (hashTravPtr == NULL) {
                error(20); /* errDigitGreaterThan7 ??? */
            } else {
                curExpr = mkExpr(GETFIELD, hashTravPtr->typ,
                                 curExpr, (ExprPtr)hashTravPtr);
            }
            inSymbol();
        } else {
            stmtName = "  .   ";
            error(errWrongVarTypeBefore);
            return;
        }
    } else if (SY == LBRACK) {
        stmtName = "  [   ";
        postNode = curExpr;
        expression();
        opTyp = postNode->vt.typ;
        idxStep = eltStep(opTyp);
        if (isCharPtr(opTyp))
            curExpr = flatMemAt(mkByteAdd(postNode, curExpr));
        else if (idxStep) {
            /* p[i] is *(p + i), an lvalue like any other DEREF. */
            curExpr = mkExpr(DEREF, ptrBase(opTyp),
                             mkExpr(INTPLUS, opTyp, postNode,
                                    scaleIdx(curExpr, idxStep)), NULL);
        } else if (opTyp.p.pk != kindArray) {
            error(errWrongVarTypeBefore);
        } else if (opTyp.rep()->base == CharType and not charAligned(postNode)) {
            /* A char of an array that need not begin a word: through a char
               pointer to its first byte, with the bound checked here. */
            if (curExpr->op == GETENUM and
                (curExpr->num1 < 0 or (opTyp.rep()->asize != 0 and
                                    opTyp.rep()->asize <= curExpr->num1)))
                error(29); /* errIndexOutOfBounds */
            curExpr = flatMemAt(mkByteAdd(charArrFat(postNode), curExpr));
        } else {
            postNode = mkExpr(GETELT, opTyp.rep()->base,
                             postNode, curExpr);
            curExpr = postNode;
        }
        if (SY != RBRACK)
            error(67 /*errNeedBracketAfterIndices*/);
        inSymbol();
    } else if (SY == LPAREN and isRoutinePtr(opTyp)) {
        /* A call through a pointer to a routine.  Unary '*' leaves such a
           pointer alone, so 'f(x)' and '(*f)(x)' arrive here alike. */
        parseCallArgs(NULL, curExpr);
    } else return;
    goto L13462;
} /* parsePostfix */

void parseLval()
{
    curExpr = mkExpr(GETVAR, hashTravPtr->typ,
                     (ExprPtr)hashTravPtr, NULL);
    inSymbol();
    parsePostfix();
    // A register pointer that no '->' consumed stays its name, which the code
    // generator turns into the pointer's value.  `=', `++' and `--' take it
    // as their target; nothing else does.
} /* parseLval */

void castToReal(ExprPtr & value)
{
    /* Fold at construction when the operand is already constant, so a mixed
       int/real constant expression collapses to a single GETENUM node (the
       one case bldArithOp routes through here). */
    value = mkUnaryFold(TOREAL, RealType, value);
} /* castToReal */

/* C's assignment conversions between integer and real, applied wherever a
   value is assigned to a destination of the other type: plain assignment,
   an actual passed by value to a formal, and return.  Widening goes through
   castToReal; narrowing drops the fraction.  Returns false if the mismatch
   is not one of those,
   leaving the caller to report it. */
/* An integer constant 0 where a pointer t is wanted: C's null, a 0 of type
   t, or NULL for anything else. */
static ExprPtr nullFor(TPtr t, ExprPtr e)
{
    if (t.p.pk != kindPtr or e->op != GETENUM or
        e->vt.typ.p.pk != kindScalar or e->lit.ii != 0)
        return NULL;
    ExprPtr n = mkIntLit(0);
    n->vt.typ = t;
    return n;
} /* nullFor */

bool castArith(TPtr dest, ExprPtr & value)
{
    if (nullFor(dest, value)) {
        value = nullFor(dest, value);
        return true;
    }
    if (dest == RealType and typeCheck(IntegerType, value->vt.typ)) {
        castToReal(value);
        return true;
    }
    if (value->vt.typ != RealType or not typeCheck(IntegerType, dest))
        return false;
    /* mkUnaryFold folds a constant real in place, the way it does for
       castToReal's TOREAL. */
    value = mkUnaryFold(TOINT, IntegerType, value);
    return true;
} /* castArith */

bool areTypesCompatible(ExprPtr & other)
{
    // A pointer against 0 is against its null.
    if (nullFor(arg1Type, curExpr)) {
        curExpr = nullFor(arg1Type, curExpr);
        return true;
    }
    if (nullFor(arg2Type, other)) {
        other = nullFor(arg2Type, other);
        return true;
    }
    if (arg1Type == RealType) {
        if (typeCheck(IntegerType, arg2Type)) {
            castToReal(curExpr);
            return true;
        }
    } else if (arg2Type == RealType and
               typeCheck(IntegerType, arg1Type)) {
        castToReal(other);
        return true;
    }
    return false;
} /* areTypesCompatible */

/* The arguments of a call, matched against the callee's formals.  A direct
   call names its callee: subroutine is its record and the formals are the
   identrec chain hanging off argList, terminated by the record itself.  A
   call through a pointer (callee != NULL, a value of pointer-to-routine
   type) has only the type to go by: the formals are the sigrec chain it
   carries, and so is the whole calling convention. */
void parseCallArgs(IdentRecPtr subroutine, ExprPtr callee)
{
    bool noArgs, tooMany, isVarArg;
    ExprPtr curActual, callExpr, argList;
    SigPtr curSig = NULL;
    TPtr routTyp{}, formType{};

    if (callee == NULL) {
        if (subroutine->typ != voidType)
            cgCallSeen(subroutine);
        noArgs = not has(subroutine->flags(), 24);
        isVarArg = has(subroutine->flags(), 23);
    } else {
        routTyp = ptrBase(callee->vt.typ);
        noArgs = not has(routTyp.rep()->rflags, 24);
        isVarArg = has(routTyp.rep()->rflags, 23);
    }
    callExpr = new Expr;
    argList = callExpr;
    needsFrame = true;
    if (callee == NULL) {
        callExpr->vt.typ = subroutine->typ;
        callExpr->op = ALNUM;
        callExpr->id2 = subroutine;
    } else {
        callExpr->vt.typ = routTyp.rep()->rresult;
        callExpr->op = INDCALL;
        callExpr->expr2 = callee;
    }
    callExpr->expr1 = NULL;
    if (SY == LPAREN) {
        if (noArgs) {
            if (callee == NULL)
                curSig = subroutine->sig();
            else
                curSig = routTyp.rep()->rparams;
            if (curSig == NULL) {
                inSymbol();
                if (SY != RPAREN) {
                    error(errTooManyArguments);
                    badExpr();
                    return;
                }
                curExpr = callExpr;
                inSymbol();
                return;
            }
        }
        do {
            if (noArgs) {
                // The last node of a variadic signature is the marker: the
                // caller fills that slot with the pointer, not with an
                // actual, so reaching it means the rest is the tail.
                if (isVarArg and curSig and curSig->next == NULL)
                    curSig = NULL;
                tooMany = curSig == NULL and not isVarArg;
                if (curSig)
                    formType = curSig->ptyp;
                if (tooMany) {
                    error(errTooManyArguments);
                    badExpr();
                    return;
                }
            }
            expression();
            if (noArgs and curSig == NULL) {
                // A tail actual answers to no formal, so all that is asked
                // of it is that it be one word, as printf asks.
                if (curExpr->vt.typ.p.pk == kindArray)
                    curExpr = decayArray(curExpr);
                if (typeSize(curExpr->vt.typ) != 1)
                    error(40); /*errIncompatibleArgumentTypes*/
            } else if (noArgs) {
                /* A pointer formal takes an array actual by decay, as in C. */
                if (formType.p.pk == kindPtr)
                    curExpr = decayArray(curExpr);
                arg1Type = curExpr->vt.typ;
                if (arg1Type != voidType) {
                    /* Every formal is taken by value, so an actual converts
                       the way an assignment to it would. */
                    if (not typeCheck(arg1Type, formType) and
                        not castArith(formType, curExpr))
                        error(40); /*errIncompatibleArgumentTypes*/
                    convPtr(formType, curExpr);
                }
            }
            curActual = new Expr;
            curActual->vt.typ.setRep(NULL);
            curActual->expr1 = NULL;
            curActual->expr2 = curExpr;
            argList->expr1 = curActual;
            argList = curActual;
            if (noArgs and curSig)
                curSig = curSig->next;
        } while (SY == COMMA);
        if (isVarArg and curSig and curSig->next == NULL)
            curSig = NULL;      // every mandatory formal was supplied
        if ((SY != RPAREN) or (noArgs and curSig))
            error(errNoCommaOrParenOrTooFewArgs);
        else
            inSymbol();
    } else {
        error(42); /*errNoArgList*/
    }
    curExpr = callExpr;
} /* parseCallArgs */

int64_t getPrec(Symbol sym, Operator cls)
{
    if (sym == EXPROP)
        return opPrec[cls];
    else if (sym == BECOMES)
        return precAssign;
    else if (sym == COMMA)
        return precComma;
    else
        return precNone;
} /* getPrec */

void bldBitOp(Operator oper, ExprPtr leftArg)
{
    if (arg1Type.p.pk != kindScalar
        or arg2Type.p.pk != kindScalar) {
        error(errNeedOtherTypesOfOperands);
        return;
    }
    curExpr = mkExprFold(oper, arg2Type, leftArg, curExpr);
} /* bldBitOp */

void bldArithOp(Operator oper, ExprPtr leftExpr, [[maybe_unused]] bool match)
{
    Kind k1, k2;
    Operator resOp;
    TPtr resTyp;
    int64_t lstep, rstep;

    /* An array in an arithmetic context is the address of its first element,
       as in C, whatever stands on the other side.  A decayed char array is a
       char pointer, so it takes the byte-unit branch just below, and
       decayArray leaves anything that is not an array as it is. */
    leftExpr = decayArray(leftExpr);
    arg1Type = leftExpr->vt.typ;
    curExpr = decayArray(curExpr);
    arg2Type = curExpr->vt.typ;
    k1 = (Kind)arg1Type.p.pk;
    k2 = (Kind)arg2Type.p.pk;
    /* A char pointer plus or minus a count, or less another one.  An op-assign
       drops this node's expr1 and takes expr2 as the right-hand side, so the
       pointer is always the left operand and a count taken off is negated. */
    if (isCharPtr(arg1Type) or isCharPtr(arg2Type)) {
        if (oper == MINUSOP and isCharPtr(arg1Type) and isCharPtr(arg2Type))
            curExpr = mkExpr(INTMINUS, IntegerType, leftExpr, curExpr);
        else if (oper == PLUSOP and isCharPtr(arg1Type) and
                 typeCheck(IntegerType, arg2Type))
            curExpr = mkExpr(INTPLUS, charPtrType, leftExpr, curExpr);
        else if (oper == PLUSOP and isCharPtr(arg2Type) and
                 typeCheck(IntegerType, arg1Type))
            curExpr = mkExpr(INTPLUS, charPtrType, curExpr, leftExpr);
        else if (oper == MINUSOP and isCharPtr(arg1Type) and
                 typeCheck(IntegerType, arg2Type))
            curExpr = mkExpr(INTPLUS, charPtrType, leftExpr,
                             mkUnaryFold(INEGOP, IntegerType, curExpr));
        else
            error(errNeedOtherTypesOfOperands);
        return;
    }
    /* Pointer arithmetic steps in pointee units: the integer operand is
       scaled to words here, so codegen sees an ordinary integer add.  Any
       combination not taken apart below -- a scaling operator, 'int - ptr',
       a sum of two pointers -- falls into the rejection that follows. */
    lstep = eltStep(arg1Type);
    rstep = eltStep(arg2Type);
    if (lstep and rstep) {
        if (oper == MINUSOP and typeCheck(arg1Type, arg2Type)) {
            curExpr = mkExpr(INTMINUS, IntegerType, leftExpr, curExpr);
            if (lstep != 1)
                curExpr = mkExprFold(IDIVOP, IntegerType, curExpr,
                                     mkIntLit(lstep));
            return;
        }
    } else if (lstep) {
        if ((oper == PLUSOP or oper == MINUSOP) and
            typeCheck(IntegerType, arg2Type)) {
            /* Only PLUSOP and MINUSOP reach here, so the step is plain. */
            curExpr = mkExpr(Operator(oper + 1), arg1Type,
                             leftExpr, scaleIdx(curExpr, lstep));
            return;
        }
    } else if (rstep and oper == PLUSOP and
               typeCheck(IntegerType, arg1Type)) {
        curExpr = mkExpr(INTPLUS, arg2Type,
                         scaleIdx(leftExpr, rstep), curExpr);
        return;
    }
    if (k1 > kindScalar or k2 > kindScalar) {
        error(errNeedOtherTypesOfOperands);
        return;
    }
    if (k1 == kindReal or k2 == kindReal) {
        if (oper == IMODOP) {
            error(62); /* errIntegerNeeded */
            return;
        }
        if (k1 != kindReal)
            castToReal(leftExpr);
        if (k2 != kindReal)
            castToReal(curExpr);
        resOp = oper;
        resTyp = RealType;
    } else {
        resOp = Operator(oper + (oper != IMODOP));
        /* One integer, but not one multiply: a product with an unsigned
           operand is the unsigned one, and says so in its own type, so a
           chain of them stays unsigned. */
        resTyp = IntegerType;
        if (resOp == IMULOP and
            (arg1Type == UnsignedType or arg2Type == UnsignedType))
            resTyp = UnsignedType;
    }
    curExpr = mkExprFold(resOp, resTyp, leftExpr, curExpr);
} /* bldArithOp */

void bldRelOp(Operator oper, ExprPtr ex2)
{
    Operator resOp;

    /* A compared array is its first element's address, as in C, whatever
       stands on the other side: two arrays compare those addresses, not
       their contents.  decayArray leaves anything else as it is. */
    ex2 = decayArray(ex2);
    arg1Type = ex2->vt.typ;
    curExpr = decayArray(curExpr);
    arg2Type = curExpr->vt.typ;
    if (typeCheck(arg1Type, arg2Type)) {
        /* A multi-word value compares only for equality; ordering it would
           need the P/EQ family to report which way.  The ordering operators
           are the ones from LTOP up, which genComparison relies on too. */
        if ((typeSize(arg1Type) != 1) and
            (oper >= LTOP) and
            not isCharArray(arg1Type))
            error(errNeedOtherTypesOfOperands);
    } else if (not areTypesCompatible(ex2)) {
        error(errNeedOtherTypesOfOperands);
    }
    /* A thin pointer against a fat one compares words; so does either against
       null, whose marker may be there or not. */
    if (isFatPtr(arg1Type) and
        (curExpr->op == GETENUM or not isFatPtr(arg2Type)))
        ex2 = mkExprFold(SETAND, IntegerType, ex2, mkIntLit(077777));
    else if (isFatPtr(arg2Type) and
             (ex2->op == GETENUM or not isFatPtr(arg1Type)))
        curExpr = mkExprFold(SETAND, IntegerType, curExpr, mkIntLit(077777));
    // Two integer constants compare now, as _Static_assert and a case label
    // need: equality always, ordering when neither is unsigned.
    if (ex2->op == GETENUM and curExpr->op == GETENUM and
        arg1Type.p.pk == kindScalar and arg2Type.p.pk == kindScalar and
        (oper == NEOP or oper == EQOP or
         (arg1Type != UnsignedType and arg2Type != UnsignedType))) {
        // Raw words for equality; ordering is of the 41-bit integers.
        int64_t a = ex2->num1, b = curExpr->num1;
        if (oper != NEOP and oper != EQOP) {
            a = rawIntToI64(ex2->lit);
            b = rawIntToI64(curExpr->lit);
        }
        switch (oper) {
        case NEOP: ex2->num1 = a != b; break;
        case EQOP: ex2->num1 = a == b; break;
        case LTOP: ex2->num1 = a < b; break;
        case GEOP: ex2->num1 = a >= b; break;
        case GTOP: ex2->num1 = a > b; break;
        case LEOP: ex2->num1 = a <= b; break;
        default: break;
        }
        ex2->vt.typ = BooleanType;
        curExpr = ex2;
    } else if (oper == GTOP or oper == LEOP) {
        if (oper == GTOP)
            resOp = LTOP;
        else
            resOp = GEOP;
        curExpr = mkExpr(resOp, BooleanType, curExpr, ex2);
    } else
        curExpr = mkExpr(oper, BooleanType, ex2, curExpr);
} /* bldRelOp */

void bldLogOp(Operator oper, ExprPtr leftExpr, [[maybe_unused]] bool match)
{
    // Each operand is a condition in its own right -- genBoolAnd branches on
    // each and short-circuits between them -- so each has only to be
    // branchable, by the same kind test ifWhileStatement and bldCondOp use.
    // They need not be compatible with one another, which is why match, the
    // typeCheck of one against the other, is not consulted: it would keep a
    // packed field, whose int:N is a type of its own, out of an && with an
    // int, which is exactly the mismatch the kind test exists to end.
    if ((arg1Type.p.pk > (uint64_t)kindPtr) or
        (arg2Type.p.pk > (uint64_t)kindPtr))
        error(errNeedOtherTypesOfOperands);
    else
        curExpr = mkExprFold(oper, BooleanType, condVal(leftExpr),
                             condVal(curExpr));
} /* bldLogOp */

void bldCondOp(ExprPtr condExpr, ExprPtr thenExpr)
{
    TPtr resType;
    ExprPtr altExpr;

    if (condExpr->vt.typ.p.pk > kindPtr) {
        error(errBooleanNeeded);
        return;
    }
    thenExpr = decayArray(thenExpr);
    arg1Type = thenExpr->vt.typ;
    curExpr = decayArray(curExpr);
    arg2Type = curExpr->vt.typ;
    // One arm 0 and the other a pointer: the 0 is that pointer's null.
    if (nullFor(arg1Type, curExpr)) {
        curExpr = nullFor(arg1Type, curExpr);
        arg2Type = arg1Type;
    } else if (nullFor(arg2Type, thenExpr)) {
        thenExpr = nullFor(arg2Type, thenExpr);
        arg1Type = arg2Type;
    }
    if (not typeCheck(arg1Type, arg2Type)) {
        error(errNeedOtherTypesOfOperands);
        return;
    }
    resType = arg1Type;
    if (typeSize(resType) != 1) {
        error(errNeedOtherTypesOfOperands);
        return;
    }
    convPtr(resType, curExpr);
    altExpr = mkExpr(ALTERN, resType, thenExpr, curExpr);
    curExpr = mkExpr(CONDOP, resType, condVal(condExpr), altExpr);
} /* bldCondOp */

void parseUnaryExpression();

static void stdCall(IdentRecPtr routine)
{
    TPtr argTyp{};
    int64_t asint64_t;
    int64_t stProcNo, checkMode, resultValue;

    curVal.ii = routine->low();
    stProcNo = curVal.ii;
    if (SY != LPAREN and stProcNo == fnSIZEOF) {
        // sizeof unary-expression: an array keeps its own size.
        parseUnaryExpression();
        curExpr = mkIntLit(byteSize(curExpr->vt.typ));
        return;
    }
    if (SY != LPAREN) {
        requiredSymErr(LPAREN);
        badExpr();
        return;
    }
    if (stProcNo == fnSIZEOF or stProcNo == fnOFFSETOF) {
        lookupMode = lookUse;
        inSymbol();
        if (has(Bits(TYPESY, STRUCTSY, UNIONSY, ENUMSY) | Bits(CONSTSY), SY)) {
            /* A whole type name, declarator and all: sizeof(char *),
               sizeof(int[4]), offsetof(rec, f). */
            argTyp = readTypeName();
        } else {
            if (stProcNo == fnSIZEOF) {
                readNext = false;
                expression();
                argTyp = curExpr->vt.typ;
            } else {
                error(errNotAType);
                argTyp = IntegerType;
                if (SY == IDENT)
                    inSymbol();
            }
        }
        if (stProcNo == fnOFFSETOF) {
            /* Only a record has fields.  Error 22 names the construct it is
               reporting on, since stmtName otherwise still holds whatever
               operator set it last. */
            bool hasFields = argTyp.p.pk == kindStruct;
            if (not hasFields) {
                stmtName = "OFFSET";
                error(errWrongVarTypeBefore);
            }
            if (SY != COMMA)
                requiredSymErr(COMMA);
            else {
                fieldOwner = argTyp;
                lookupMode = lookField;
                inSymbol();
            }
            resultValue = 0;
            if (SY != IDENT) {
                error(errNoIdent);
            } else {
                /* The name is read either way, to keep the parse in step, but
                   looked up only where a field could be found. */
                if (hasFields) {
                    if (hashTravPtr == NULL)
                        error(errNotDefined);
                    else {
                        /* In bytes; a packed char's own is its byte. */
                        resultValue = hashTravPtr->pck.offset * 6;
                        if (hashTravPtr->fpk.pckfield and
                            hashTravPtr->typ == CharType)
                            resultValue += (40 - hashTravPtr->fpk.shift) / 8;
                        else if (not hashTravPtr->fpk.pckfield and
                                 isCharBased(hashTravPtr->typ))
                            resultValue += hashTravPtr->fpk.shift;
                    }
                }
                inSymbol();
            }
        } else {
            resultValue = byteSize(argTyp);
        }
        curExpr = mkIntLit(resultValue);
        checkSymAndRead(RPAREN);
        return;
    }
    expression();
    arg1Type = curExpr->vt.typ;
    /* The set of functions this argument type admits.  Every type outside
       these two admits none: the address-of operator is not one of them. */
    if (arg1Type == RealType)
        checkMode = Bits(fnABS);
    else if (isIntTyp(arg1Type))
        checkMode = Bits(fnABS, fnMALLOC);
    else
        checkMode = 0;
    asint64_t = Bits(stProcNo);
    if (stProcNo != fnSIZEOF and not subset(asint64_t, checkMode))
        error(errNeedOtherTypesOfOperands);
    if (not (subset(asint64_t, Bits(fnABS, fnSIZEOF)))) {
        arg1Type = routine->typ;
    } else if (isIntTyp(arg1Type) and subset(asint64_t, Bits(fnABS))) {
        stProcNo = fnABSI;
    }
    if (stProcNo == fnSIZEOF)
        curExpr = mkIntLit(byteSize(arg1Type));
    else {
        /* malloc counts bytes, as C's does, and the arena words. */
        if (stProcNo == fnMALLOC)
            curExpr = mkExprFold(IDIVOP, IntegerType,
                mkExprFold(INTPLUS, IntegerType, curExpr, mkIntLit(5)), mkIntLit(6));
        curExpr = mkExpr(STANDPROC, arg1Type, curExpr, (ExprPtr)stProcNo);
    }
    checkSymAndRead(RPAREN);
} /* stdCall */

void factor()
{ /* factor */
    Word setBits;
    Word hiBit, loBit;
    ExprPtr lowExpr, newExpr, setExpr;
    IdentRecPtr routine;
    TPtr eltTyp{};
    bool firstElt;
    if (SY == IDENT or SY == INTCONST or SY == REALCONST or
        SY == CHARCONST or SY == STRINGSY or SY == LPAREN or
        SY == LBRACK) {
        switch (SY) {
        case IDENT: {
            if (hashTravPtr == NULL) {
                error(errNotDefined);
                curExpr = uVarPtr;
                inSymbol();
            } else
                switch (hashTravPtr->pck.cl) {
                case ENUMID: {
                    curExpr = new Expr;
                    curExpr->vt.typ = hashTravPtr->typ;
                    curExpr->op = GETENUM;
                    curExpr->num1 = hashTravPtr->value();
                    curExpr->num2 = 0;
                    inSymbol();
                } break;
                case ROUTINEID: { /*(rout)*/
                    routine = hashTravPtr;
                    inSymbol();
                    if (routine->pck.offset == 0) {
                        if (routine->typ != voidType and
                            (SY == LPAREN or routine->low() == fnSIZEOF)) {
                            stdCall(routine);
                        } else {
                            error(44); /* errIncorrectUsageOfStandProcOrFunc */
                            curExpr = uVarPtr;
                        }
                    } else if (SY == LPAREN) {
                        parseCallArgs(routine, NULL);
                    } else {
                        /* A routine named without an argument list is a
                           function designator, and is worth its entry
                           address; a '&' in front of it is the identity,
                           as in C. */
                        if (routine->pck.offset != frameRegTemplate) {
                            /* A nested routine needs a display an indirect
                               call has no way to set up. */
                            error(81); /* errProcNestingTooDeep */
                            curExpr = uVarPtr;
                        } else {
                            /* The routine's type is built here, on demand,
                               and not kept in its record: a stored one would
                               cost every routine a heap record, and work.p2c
                               has barely any heap to spare when compiling
                               itself. */
                            curExpr = mkExpr(PROCADDR,
                                             getPtrType(makeRoutineType(routine)),
                                             NULL, (ExprPtr)routine);
                        }
                    }
                } break;
                case VARID: case REGID: case STATICID:
                    parseLval();
                    break;
                default:
                    break;
                } /* case */
        } break;
        case LPAREN: {
            inSymbol();
            if (has(Bits(TYPESY, STRUCTSY, UNIONSY, ENUMSY) | Bits(CONSTSY), SY)) {
                /* '(' type-name ')' cast-expression.  int and float differ in
                   representation, so a cast between the two converts, the way
                   an assignment does; any other pair of types of the same size
                   is a reinterpretation, and costs nothing. */
                eltTyp = readTypeName();
                checkSymAndRead(RPAREN);
                parseUnaryExpression();
                /* An enumeration whose enumerators were left to run in
                   sequence carries a table of their names; a cast of one to
                   a text word answers the name rather than the ordinal,
                   which is what %t writes.  Not folded even for a constant
                   enumerator: the name lives in the constant pool, so it is
                   read there, under the label the first such cast gives the
                   table (start, 0 till then). */
                if (isTextWord(eltTyp) and
                    curExpr->vt.typ.p.pk == kindScalar and
                    curExpr->vt.typ.rep()->start != -1) {
                    if (curExpr->vt.typ.rep()->start == 0) {
                        ++poolLabs;
                        curExpr->vt.typ.rep()->start = poolLabs;
                        cgEnumNames(poolLabs, curExpr->vt.typ.rep()->enums);
                    }
                    curExpr = mkExpr(TONAME, eltTyp, curExpr, NULL);
                }
                // An array cast to a pointer, or to a type of another size, is
                // its first element's address, as in C, and so is a char array
                // cast to anything; another one-word array cast to a scalar
                // word is still its contents.
                if (curExpr->vt.typ.p.pk == kindArray and (eltTyp.p.pk == kindPtr or
                    isCharArray(curExpr->vt.typ) or
                    typeSize(curExpr->vt.typ) != typeSize(eltTyp)))
                    curExpr = decayArray(curExpr);
                castArith(eltTyp, curExpr);
                convPtr(eltTyp, curExpr);
                if (typeSize(curExpr->vt.typ) != typeSize(eltTyp))
                    error(errNeedOtherTypesOfOperands);
                // A register pointer's name typed other than as a pointer is
                // the record it points to, to pass 2 (regRes): cast, it keeps
                // its type under a comma that takes the new one.
                if (isRegName(curExpr) and eltTyp.p.pk != kindPtr)
                    curExpr = mkExpr(COMMAOP, eltTyp, mkIntLit(0), curExpr);
                else
                    curExpr->vt.typ = eltTyp;
            } else {
                readNext = false;
                fullExpression();
                checkSymAndRead(RPAREN);
            }
        } break;
        case INTCONST: case REALCONST: case CHARCONST: case STRINGSY: {
            curExpr = new Expr;
            parseLiteral(curExpr->vt.typ, curExpr->lit, false);
            curExpr->num2 = (int64_t)numFormat;
            curExpr->op = GETENUM;
            inSymbol();
        } break;
        case LBRACK: {
            curExpr = new Expr;
            inSymbol();
            setExpr = curExpr;
            setBits.ii = Bits();
            if (SY != RBRACK) {
                firstElt = true;
                readNext = false;
                do {
                    newExpr = curExpr;
                    expression();
                    if (firstElt) {
                        eltTyp = curExpr->vt.typ;
                        if (eltTyp.p.pk != kindScalar)
                            error(23); /* errTypeIdInsteadOfVar */
                    } else {
                        if (not typeCheck(eltTyp, curExpr->vt.typ))
                            error(24); /*errIncompatibleExprsInSetCtor*/
                    }
                    firstElt = false;
                    lowExpr = curExpr;
                    if (SY == COLON) {
                        expression();
                        if (not typeCheck(eltTyp, curExpr->vt.typ))
                            error(24); /*errIncompatibleExprsInSetCtor*/
                        if (lowExpr->op != GETENUM or
                            curExpr->op != GETENUM)
                            error(errNoConstant);
                        else {
                            loBit.ii = lowExpr->num1;
                            hiBit.ii = curExpr->num1;
                            setBits.ii = setBits.ii |
                                BitRange(loBit.ii, hiBit.ii);
                            curExpr = newExpr;
                        }
                        goto L14567;
                    } else {
                        if (lowExpr->op == GETENUM) {
                            loBit.ii = lowExpr->num1;
                            setBits.ii = setBits.ii | Bits(loBit.ii);
                            curExpr = newExpr;
                            goto L14567;
                        }
                        error(errNoConstant);
                    }
                    curExpr = mkExpr(SETOR, IntegerType, newExpr, lowExpr);
L14567:             ;
                } while (SY == COMMA);
            }
            checkSymAndRead(RBRACK);
            setExpr->op = GETENUM;
            setExpr->vt.typ = IntegerType;
            setExpr->lit = setBits;
            setExpr->num2 = 0;
        } break;
        default:
            break;
        } /* case */
    } else {
        error(errBadSymbol);
        badExpr();
        return;
    }
    /* Any factor producing an rvalue/lvalue may be followed by postfix
       operators (@ for pointer/file deref, .field for struct member,
       [idx] for array element).  parseLval already drained them above;
       parsePostfix is a no-op when SY is not a postfix token. */
    parsePostfix();
    if (charClass == INCROP or charClass == DECROP) {
        if (not has(lvalOpSet, curExpr->op))
            error(27);
        if (not typeCheck(curExpr->vt.typ, IntegerType) and
            eltStep(curExpr->vt.typ) == 0)
            error(62);
        setBits.b = (charClass == INCROP);
        inSymbol();
        curExpr = bldIncDec(curExpr, setBits.b, true);
    }
} /* factor */

void parseUnaryExpression()
{
    Operator oper;

    oper = NOOP;
    if (has((Bits(PLUSOP, MINUSOP, BITNEGOP, NOTOP) |
         Bits(MUL, SETAND, INCROP, DECROP)), charClass)) {
        if (charClass != PLUSOP)
            oper = charClass;
        inSymbol();
    }
    if (oper != NOOP)
        parseUnaryExpression();
    else
        factor();
    if (oper != NOOP) {
        arg1Type = curExpr->vt.typ;
        switch (oper) {
        case MINUSOP: {
            if (arg1Type == RealType)
                curExpr = mkUnaryFold(RNEGOP, RealType, curExpr);
            else if (typeCheck(arg1Type, IntegerType))
                curExpr = mkUnaryFold(INEGOP, IntegerType, curExpr);
            else {
                error(69); /* errUnaryMinusNeedRealOrInteger */
                return;
            }
        } break;
        case BITNEGOP: {
            if (typeCheck(arg1Type, IntegerType))
                curExpr = mkUnaryFold(BITNEGOP, IntegerType, curExpr);
            else {
                error(62); /* errIntegerNeeded */
                return;
            }
        } break;
        case NOTOP: {
            if (arg1Type == BooleanType)
                curExpr = mkUnaryFold(NOTOP, BooleanType, curExpr);
            else if (isIntTyp(arg1Type) or arg1Type.p.pk == kindPtr) {
                curExpr = mkExpr(EQOP, BooleanType, condVal(curExpr), mkIntLit(0));
            } else {
                error(errNeedOtherTypesOfOperands);
                return;
            }
        } break;
        case MUL: {
            /* An array is its first element's address here too, so '*a' is
               'a[0]', as in C. */
            if (arg1Type.p.pk == kindArray) {
                curExpr = decayArray(curExpr);
                arg1Type = curExpr->vt.typ;
            }
            if (isCharPtr(arg1Type))
                curExpr = flatMemAt(curExpr);
            else if (arg1Type.p.pk == kindPtr) {
                /* Dereferencing a pointer to a routine yields the routine,
                   which is worth its address again: leave the pointer as it
                   is, so '(*f)(x)' is the same expression as 'f(x)'. */
                if (not isRoutinePtr(arg1Type))
                    curExpr = mkExpr(DEREF, ptrBase(arg1Type),
                                     curExpr, NULL);
            } else {
                stmtName = "unary*";
                error(errWrongVarTypeBefore);
            }
        } break;
        case SETAND: {
            if (curExpr->op == PROCADDR)
                break;  /* a function designator is already its address */
            if (not has(lvalOpSet, curExpr->op) or isRegName(curExpr))
                error(27); /* errExpressionWhereVariableExpected */
            if (curExpr->op == GETELT and
                curExpr->expr1->op == GETVAR and
                curExpr->expr1->id1 == flatMemVar) {
                curExpr = curExpr->expr2;
                curExpr->vt.typ = charPtrType;
            } else if (curExpr->op == GETELT and
                       isCharArray(curExpr->expr1->vt.typ) and
                       curExpr->expr1->vt.typ.p.pad) {
                /* The first byte of the array, and on from there. */
                ExprPtr idxExpr = curExpr->expr2;
                curExpr = mkByteAdd(
                    mkFat(mkRef(curExpr->expr1, IntegerType), charPtrType, false),
                    idxExpr);
            } else if (arg1Type == CharType and curExpr->op == GETFIELD and
                       curExpr->id2->fpk.pckfield) {
                /* A packed char member: its byte of the word it shares.  One
                   of a bit-field record that is not on a byte has none. */
                int64_t bit = 40 - curExpr->id2->fpk.shift;
                if (bit % 8 != 0 or bit < 0)
                    error(27); /* errExpressionWhereVariableExpected */
                curExpr = mkByteAdd(
                    mkFat(mkRef(curExpr, IntegerType), charPtrType, false),
                    mkIntLit(bit / 8));
            } else if (arg1Type == CharType)
                /* A char with a word to itself sits in its last byte. */
                curExpr = mkFat(mkRef(curExpr, IntegerType), charPtrType, true);
            else {
                /* The address of an lvalue is a pointer to its type, which
                   an array of chars that need not begin a word has none of. */
                if (arg1Type.p.pk == kindArray and isCharBased(arg1Type) and
                    not charAligned(curExpr))
                    error(27); /* errExpressionWhereVariableExpected */
                curExpr = mkRef(curExpr, getPtrType(arg1Type));
            }
        } break;
        case INCROP: case DECROP: {
            if (not has(lvalOpSet, curExpr->op)) {
                error(27);
                return;
            }
            if (not typeCheck(arg1Type, IntegerType) and
                eltStep(arg1Type) == 0) {
                error(62);
                return;
            }
            curExpr = bldIncDec(curExpr, oper == INCROP, false);
        } break;
        default:
            break;
        }
    }
} /* parseUnaryExpression */

static void bldByPrc(int64_t prec, Operator oper, ExprPtr leftExpr, bool match)
{
    switch (prec) {
    case precMul:
    case precAdd:
        bldArithOp(oper, leftExpr, match);
        break;
    case precRel:
    case precEq:
        bldRelOp(oper, leftExpr);
        break;
    case precShift:
    case precBitAnd:
    case precBitXor:
    case precBitOr:
        bldBitOp(oper, leftExpr);
        break;
    case precAnd:
    case precOr:
        bldLogOp(oper, leftExpr, match);
        break;
    case precComma:
        /* The value and the type are the right operand's; the left one is
           kept for its effects alone.  The one arm that does not read
           'oper', which is as well: the lexer sets charClass for operator
           characters only, so at a comma it still holds whatever the last
           operator left there. */
        curExpr = mkExpr(COMMAOP, curExpr->vt.typ, leftExpr, curExpr);
        break;
    }
} /* bldByPrc */

void parsePrc(int64_t minPrec)
{
    Operator oper;
    ExprPtr leftExpr, thenExpr;
    int64_t curPrec;
    bool match;

    /* Parse left operand with unary operators */
    parseUnaryExpression();

    /* Climb through operators at this precedence level and higher */
    while (true) {
        curPrec = getPrec(SY, charClass);

        /* Stop if operator has lower precedence than minimum */
        if (curPrec < minPrec)
            return;

        oper = charClass;
        inSymbol();
        leftExpr = curExpr;

        /* By the precedence, not by 'oper': charClass is set for operator
           characters only, so at a comma it still holds whatever the last
           operator left there -- CONDOP, if the left operand ended in a
           ternary, which would take '(a ? b : c, d)' for one.  precCond is
           opPrec[CONDOP] and nothing else's, so the two tests agree wherever
           charClass means anything at all. */
        if (curPrec == precCond) {
            /* Right-associative ternary: cond ? thenExpr : elseExpr.  The
               middle operand is a full expression, as in C -- a comma is an
               operator there, the ':' ending it either way -- while the third
               is a conditional-expression, which is why the else arm is
               parsed at precCond and an assignment to a ternary binds outside
               it. */
            parsePrc(precComma);
            if (SY != COLON)
                requiredSymErr(COLON);
            else
                inSymbol();
            thenExpr = curExpr;
            parsePrc(precCond);
            bldCondOp(leftExpr, thenExpr);
        } else if (curPrec == precAssign) {
            /* Right-associative assignment: lhs [op]= rhs.  `oper` (captured
               above before inSymbol) is ASSIGNOP for plain `=`; for op-assign
               (+=, -=, *=, /=, %=, &=, |=, ^=, <<=, >>=) it carries the
               underlying operation, lexed as SY=BECOMES + charClass=op.
               Plain `=` yields ASSIGNOP(lhs, rhs).  Op-assign yields
               RMWASSIGN(lhs, inner-op(rhs, NIL)) where inner-op carries the
               operator (e.g. INTPLUS) and the RHS in expr1; expr2 is the
               don't-care slot.  Codegen for RMWASSIGN walks lhs once,
               materialising its address into a spill slot when needed, then
               synthesises the equivalent ASSIGNOP for emission. */
            if ((oper == PLUSOP or oper == MINUSOP) and isRegName(leftExpr)) {
                /* A register pointer stepped by an integer is p = p + e:
                   named afresh for the right, the code generator rewriting
                   a register pointer's name in place. */
                parsePrc(precAssign);
                arg1Type = leftExpr->vt.typ;
                arg2Type = curExpr->vt.typ;
                match = typeCheck(arg1Type, arg2Type);
                bldByPrc(opPrec[oper], oper,
                         mkExpr(GETVAR, arg1Type, (ExprPtr)leftExpr->id1, NULL),
                         match);
                if (not typeCheck(arg1Type, curExpr->vt.typ))
                    error(33); /* errIllegalTypesForAssignment */
                /* A constant step is ++'s, which a pin in a register takes
                   as one utm. */
                if ((curExpr->op == INTPLUS or curExpr->op == INTMINUS) and
                    curExpr->expr1->op == GETVAR and curExpr->expr2->op == GETENUM)
                    curExpr = mkExpr(RMWASSIGN, arg1Type, leftExpr,
                                     mkExpr(curExpr->op, arg1Type, curExpr->expr2, NULL));
                else
                    curExpr = mkExpr(ASSIGNOP, arg1Type, leftExpr, curExpr);
                continue;
            }
            /* An array is never an lvalue: its name in a value context is
               an address, so there is nothing to assign to. */
            if (not has(lvalOpSet, leftExpr->op) or
                (oper != ASSIGNOP and isRegName(leftExpr)) or
                leftExpr->vt.typ.p.pk == kindArray)
                error(27); /* errExpressionWhereVariableExpected */
            parsePrc(precAssign);
            arg1Type = leftExpr->vt.typ;
            arg2Type = curExpr->vt.typ;
            if (oper != ASSIGNOP) {
                /* Reuse bldArithOp/bldBitOp/bldLogOp for operator selection
                   (PLUSOP vs INTPLUS, etc.) and type promotion, then drop
                   the leftExpr slot of the result so it stores op(rhs, NIL)
                   ready for RMWASSIGN.expr2.  RMWASSIGN.expr1 carries the
                   original lvalue subtree, evaluated once at codegen time. */
                match = typeCheck(arg1Type, arg2Type);
                bldByPrc(opPrec[oper], oper, leftExpr, match);
                curExpr->expr1 = curExpr->expr2;
                curExpr->expr2 = NULL;
                arg2Type = curExpr->vt.typ;
            }
            leftExpr = cpDsLval(leftExpr);
            if (oper != ASSIGNOP)
                leftExpr = rmwLval(leftExpr);
            /* An array assigned to a pointer decays, as in C.  An array is
               not assignable at all, again as in C: it is not a modifiable
               lvalue, and its name in a value context is an address. */
            if (arg1Type.p.pk == kindPtr) {
                curExpr = decayArray(curExpr);
                arg2Type = curExpr->vt.typ;
            }
            if (arg1Type.p.pk == kindArray)
                arg2Type = arg1Type;   /* refused above; one report, not two */
            if (not typeCheck(arg1Type, arg2Type)) {
                if (castArith(arg1Type, curExpr)) {
                    /* int <-> real, converted as C does */
                } else if (isCharPtr(arg1Type) and
                         isCharPtr(arg2Type))
                    curExpr = curExpr;
                else
                    error(33); /*errIllegalTypesForAssignment*/
            }
            if (oper == ASSIGNOP)
                convPtr(arg1Type, curExpr);
            if (oper != ASSIGNOP)
                curExpr = mkExpr(RMWASSIGN, arg1Type,
                                 leftExpr, curExpr);
            else
                curExpr = mkExpr(ASSIGNOP, arg1Type,
                                 leftExpr, curExpr);
        } else {
            /* Recursively parse right operand with higher precedence */
            /* For left-associative: use curPrec + 1 */
            parsePrc(curPrec + 1);

            /* Build AST node based on operator type */
            arg1Type = leftExpr->vt.typ;
            arg2Type = curExpr->vt.typ;
            match = typeCheck(arg1Type, arg2Type);

            bldByPrc(curPrec, oper, leftExpr, match);
        }
    }
} /* parsePrc */

void parentExpression()
{
    if (readNext)
        inSymbol();
    checkSymAndRead(LPAREN);
    readNext = false;
    fullExpression();
    checkSymAndRead(RPAREN);
} /* parentExpression */

void expression()
{
    if (readNext)
        inSymbol();
    else
        readNext = true;
    parsePrc(precAssign);
} /* expression */

/* C's full expression -- the only place a comma is an operator rather than a
   separator.  Everywhere else an expression is an assignment-expression, which
   is why an initializer, an actual argument and a case label still split on
   the comma. */
void fullExpression()
{
    if (readNext)
        inSymbol();
    else
        readNext = true;
    parsePrc(precComma);
} /* fullExpression */

// ---- The intermediate representation: b6ccom -1 and -2 -------------------
// -1 runs the front end, and where it would call into the code generator
// writes a record of the call instead; -2 reads the records back and makes
// the calls, on types, identifiers and trees of its own.  README, "Two
// passes", is the account of the format.

enum IrKind {
    IR_LINE = 1, IR_TYPE, IR_ID, IR_END,
    IR_SETUP, IR_MODULE, IR_DECLS, IR_FLUSH, IR_STRING, IR_CALLSEEN,
    IR_EXTERN, IR_ROUTINE, IR_ENDROUTINE, IR_INIT,
    IR_STMT, IR_ENDSTMT, IR_EXPR, IR_COND, IR_ELSE, IR_ENDIF,
    IR_WHILE, IR_ENDWHILE, IR_DO, IR_DOBODY, IR_DOCOND,
    IR_FOR, IR_FORCOND, IR_ENDFOR, IR_JUMPOUT, IR_LABEL, IR_GOTO,
    IR_SWITCH, IR_DEFAULT, IR_CASE, IR_ENDSWITCH,
    IR_BLOCK, IR_PIN, IR_ENDBLOCK, IR_RETURN,
    IR_BESMWORD, IR_BESMOP, IR_ENDBESM, IR_NAMES, IR_LOCALS
};

static FILE * irFile;

// A record is its header word, the kind in the bits from 42 up, and then its
// fields, written as they come: nothing is kept but the source line last
// written and, for the register pointers, how many are pinned.
static int64_t irLine = -1;
static int64_t irPins;          // pins open: a register pointer's ordinal
static int64_t irDepth;         // types within types, a guard

// A word of the machine, six bytes, the high first.
static void irPut(int64_t w)
{
    for (int i = 40; i >= 0; i -= 8)
        putc(int((w >> i) & 0377), irFile);
}

// An integer, as the machine has it: 41 bits, two's complement.
static void irW(int64_t w)
{
    if (w >= (int64_t(1) << 40) or w < -(int64_t(1) << 40)) {
        fprintf(stderr, "%s: IR: %ld is no integer of the machine\n",
                progname, (long)w);
        exit(1);
    }
    irPut(w & INT41_MASK);
}

// A word's bits as they are: a name, a set, a constant.
static void irWP(int64_t w)
{
    irPut(w & MASK48);
}

static void irOpen(int64_t kind)
{
    if (lineCnt != irLine) {
        irLine = lineCnt;
        irPut(int64_t(IR_LINE) << 42);
        irPut(lineCnt);
    }
    irPut(kind << 42);
}

// The records the code generator knows by identity, which both passes make
// for themselves: 1 to 6 in a type word.
static int64_t irBuiltin(TypesPtr r)
{
    TypesPtr reps[] = { BooleanType.rep(), IntegerType.rep(),
                        UnsignedType.rep(), CharType.rep(), voidPtr.rep(),
                        flatMemType.rep() };
    for (int i = 0; i < 6; ++i)
        if (r == reps[i])
            return i + 1;
    return 0;
}

// The kind of the record a type word points to: its own, except for a pointer
// carried in the word, whose record is its base's.
static int64_t irRepKind(TPtr t)
{
    while (t.p.pk == kindPtr and isCompactP(t))
        t = ptrBase(t);
    return t.p.pk;
}

static void irType(TPtr t);
static void irId(IdentRecPtr id);

static void irSig(SigPtr s)
{
    int64_t n = 0;
    for (SigPtr q = s; q; q = q->next)
        ++n;
    irW(n);
    for (; s; s = s->next) {
        irWP(s->s1.s1word & 0777777777);   // pclass:3, poffset:24
        irType(s->ptyp);
    }
}

// A type word, laid out as the native compiler's pckrep, the low 15 bits
// saying what its record is: none (0), a built-in (1 to 6), or the one that
// follows (7), as far as the code generator reads it.
static void irType(TPtr t)
{
    int64_t code = t.p.rep ? irBuiltin(t.rep()) : 0;
    if (t.p.rep and code == 0)
        code = 7;
    irWP(code | int64_t(t.p.bits) << 15 | int64_t(t.p.psize) << 21 |
         int64_t(t.p.pad) << 36 | int64_t(t.p.pk) << 44);
    if (code != 7)
        return;
    if (++irDepth > 64) {
        fprintf(stderr, "%s: IR: types nested too deep\n", progname);
        exit(1);
    }
    TypesPtr r = t.rep();
    int64_t kind = irRepKind(t);
    irW(kind);
    switch (kind) {
    case kindArray:
        irType(r->base);
        irW(r->perword);
        irW(r->asize);
        break;
    case kindScalar:
        irWP(r->numen);                 // 2^40 values for an unsigned type
        irW(r->start);
        break;
    case kindPtr:
        irType(r->sbase);
        break;
    case kindStruct:                    // never its members
        irW(r->lsbord);
        break;
    case kindRoutine:
        irType(r->rresult);
        irSig(r->rparams);
        irWP(r->rflags);
        break;
    default:
        fprintf(stderr, "%s: IR: a record of type kind %ld\n", progname,
                (long)kind);
        exit(1);
    }
    --irDepth;
}

// An identifier: none (0), the flat memory array (1), or one that follows
// (2), as far as the code generator reads it.
static void irId(IdentRecPtr id)
{
    if (id == NULL) {
        irW(0);
        return;
    }
    if (id == flatMemVar) {
        irW(1);
        return;
    }
    irW(2);
    irW(id->pck.cl);
    irWP(id->id);
    irW(id->pck.offset);
    irType(id->typ);
    switch (id->pck.cl) {
    case VARID:
    case STATICID:
    case REGID:                     // its pin's ordinal
        irW(id->value());
        break;
    case FIELDID:
        irType(id->uptype());
        irWP(id->fpk.fpkword & 017777);    // pckfield:1, shift:6, width:6
        break;
    case ENUMID:
        irWP(id->value());              // in the machine's form already
        break;
    case ROUTINEID:
        irWP(id->flags());
        irW(id->r1.pos);                // its label
        irSig(id->sig());
        break;
    default:                        // TYPEID: nothing more
        break;
    }
}

// A tree, in prefix order: a node's word says what it is and which of its
// two children follow, then its type, then what its operator carries.  A
// subtree the parser shares is written each time it is met.
enum { IR_NULL = 0, IR_NODE = 1 };

static void irTree(ExprPtr e);

static void irArgs(ExprPtr a)
{
    int64_t n = 0;
    for (ExprPtr q = a; q; q = q->expr1)
        ++n;
    irW(n);
    for (; a; a = a->expr1)         // a link carries only its actual
        irTree(a->expr2);
}

static void irTree(ExprPtr e)
{
    if (e == NULL) {
        irW(IR_NULL);
        return;
    }
    bool has1 = false, has2 = false;
    switch (e->op) {
    case GETVAR: case GETENUM: case PROCADDR: case GETFIELD:
    case STANDPROC: case ALNUM: case INDCALL:
        break;
    case NOOP: case STKLVAL:
        fprintf(stderr, "%s: IR: a code generator's node in a tree\n",
                progname);
        exit(1);
    default:
        has1 = e->expr1 != NULL;
        has2 = e->expr2 != NULL;
    }
    irW(int64_t(IR_NODE) << 16 | int64_t(has2) << 9 | int64_t(has1) << 8 |
        e->op);
    irType(e->vt.typ);
    switch (e->op) {
    case GETVAR:
        irId(e->id1);
        break;
    case GETENUM:
        irWP(e->num1);
        irW(e->num2);
        break;
    case PROCADDR:
        irId(e->id2);
        break;
    case GETFIELD:
        irTree(e->expr1);
        irId(e->id2);
        break;
    case STANDPROC:
        irTree(e->expr1);
        irW(e->num2);
        break;
    case ALNUM:
        irId(e->id2);
        irArgs(e->expr1);
        break;
    case INDCALL:
        irTree(e->expr2);
        irArgs(e->expr1);
        break;
    default:
        if (has1)
            irTree(e->expr1);
        if (has2)
            irTree(e->expr2);
    }
}

// The shorthand of the calls' records.
static void irRec(int64_t kind)
{
    irOpen(kind);
}

static void irRecTree(int64_t kind, ExprPtr e)
{
    irOpen(kind);
    irTree(e);
}

static void irRecWord(int64_t kind, int64_t w)
{
    irOpen(kind);
    irW(w);
}
// ----------------------------------------------------------------------------

// ---- The statements' code (cgstmt.p2c) ------------------------------------
// What the parser calls once it has read a statement's parts.  Nothing here
// reads a token, and the parser keeps no code position: an open statement's
// pending jumps live in the CgFrame it passes, which it never looks into.

/* The parser leaves a register pointer's name in a tree: typed as the record,
   it is the pin's `with' entry; typed as the pointer, its value, the address
   of that entry, and as the target of `=', `++' or `--' the register or the
   frame slot it lives in.  Done in place, on the way to the code. */
static ExprPtr regRes(ExprPtr e)
{
    if (e == NULL)
        return e;
    switch (e->op) {
    case GETVAR:
        if (e->id1->pck.cl == REGID) {
            ExprPtr ent = reinterpret_cast<ExprPtr>(e->id1->value());
            if (e->vt.typ.p.pk != kindPtr)
                return ent;
            e->op = ADDROF;
            e->expr1 = ent;
            e->expr2 = NULL;
        }
        return e;
    case GETENUM: case STKLVAL: case PROCADDR: case NOOP:
        return e;
    case GETFIELD: case STANDPROC:
        e->expr1 = regRes(e->expr1);
        return e;
    case ASSIGNOP: case RMWASSIGN:
        e->expr1 = regPtrLval(regRes(e->expr1));
        e->expr2 = regRes(e->expr2);
        return e;
    case INDCALL: case ALNUM:
        if (e->op == INDCALL)
            e->expr2 = regRes(e->expr2);
        for (ExprPtr a = e->expr1; a; a = a->expr1)
            a->expr2 = regRes(a->expr2);
        return e;
    default:
        break;
    }
    e->expr1 = regRes(e->expr1);
    e->expr2 = regRes(e->expr2);
    return e;
} /* regRes */

// The break and continue targets of the statements now open, innermost first.
static void setStrLab(int64_t id)
{
    StrLabel * strLabPtr;

    strLabPtr = new StrLabel;
    padToLeft();
    disableNorm();
    strLabPtr->next = strLabList;
    strLabPtr->ident.ii = id;
    strLabPtr->target = 0;
    strLabList = strLabPtr;
} /* setStrLab */

static void setBrCont()
{
    setStrLab(toText("break"));
    setStrLab(toText("continue"));
} /* setBrCont */

static void brContTarget()
{
    /* assigning target for break/continue if used */
    if (strLabList->target)
        fixup(0, strLabList->target);
    strLabList = strLabList->next; /* removing break/continue */
} /* brContTarget */

/* The jump of an if's or a while's condition, taken when it is false; none
   for a condition that was in error. */
void cgCond(CgFrame &f, ExprPtr cond)
{
    if (irPass == 1) {
        irRecTree(IR_COND, cond);
        return;
    }
    disableNorm();
    f.a = 0;
    if (cond) {
        curExpr = regRes(cond);
        jumpTarget = 0;
        (void) formOperator(BRANCH);
        f.a = jumpTarget;
    }
} /* cgCond */

void cgElse(CgFrame &f)
{
    if (irPass == 1) {
        irRec(IR_ELSE);
        return;
    }
    f.b = 0;
    formJump(f.b);
    fixup(0, f.a);
    f.c = arithMode;
    arithMode = 1;
} /* cgElse */

void cgEndIf(CgFrame &f, bool hadElse)
{
    if (irPass == 1) {
        irRecWord(IR_ENDIF, hadElse);
        return;
    }
    if (hadElse) {
        fixup(0, f.b);
        // f.c is the mode the then arm left, arithMode the else arm's; where
        // they differ, NTR 7 at the join (arithMode seeded with 2 so that
        // disableNorm emits it).
        if (f.c != arithMode) {
            arithMode = 2;
            disableNorm();
        }
    } else
        fixup(0, f.a);
} /* cgEndIf */

/* A while: a continue knows where it goes, the loop head. */
void cgWhile(CgFrame &f)
{
    if (irPass == 1) {
        irRec(IR_WHILE);
        return;
    }
    liveRegs = pinRegs;
    setBrCont();
    strLabList->target = moduleOffset;
    f.c = moduleOffset;
} /* cgWhile */

void cgEndWhile(CgFrame &f)
{
    if (irPass == 1) {
        irRec(IR_ENDWHILE);
        return;
    }
    disableNorm();
    form1Insn(InsnTemp[UJ] + f.c);
    fixup(0, f.a);
    strLabList = strLabList->next; /* removing continue */
    brContTarget(); /* removing break */
    arithMode = 1;
} /* cgEndWhile */

void cgDo(CgFrame &f)
{
    if (irPass == 1) {
        irRec(IR_DO);
        return;
    }
    liveRegs = pinRegs;
    setBrCont();
    f.c = moduleOffset;
} /* cgDo */

/* The body is done: continue comes here. */
void cgDoBody()
{
    if (irPass == 1) {
        irRec(IR_DOBODY);
        return;
    }
    brContTarget();
} /* cgDoBody */

/* back: the condition negated, so the branch goes back on true. */
void cgDoCond(CgFrame &f, ExprPtr back)
{
    if (irPass == 1) {
        irRecTree(IR_DOCOND, back);
        return;
    }
    disableNorm();
    if (back) {
        jumpTarget = f.c;
        curExpr = regRes(back);
        (void) formOperator(BRANCH);
    }
    brContTarget(); /* removing break */
} /* cgDoCond */

void cgFor(CgFrame &f, ExprPtr init)
{
    if (irPass == 1) {
        irRecTree(IR_FOR, init);
        return;
    }
    liveRegs = pinRegs;
    if (init) {
        curExpr = regRes(init);
        (void) formOperator(DOIT);
    }
    padToLeft();
    f.c = moduleOffset;
    f.a = 0;
} /* cgFor */

void cgForCond(CgFrame &f, ExprPtr cond)
{
    if (irPass == 1) {
        irRecTree(IR_FORCOND, cond);
        return;
    }
    if (cond) {
        curExpr = regRes(cond);
        jumpTarget = 0;
        (void) formOperator(BRANCH);
        f.a = jumpTarget;
    }
    setBrCont();
} /* cgForCond */

void cgEndFor(CgFrame &f, ExprPtr step)
{
    if (irPass == 1) {
        irRecTree(IR_ENDFOR, step);
        return;
    }
    brContTarget(); /* removing continue */
    if (step) {
        curExpr = regRes(step);
        (void) formOperator(DOIT);
    }
    formJump(f.c);
    if (f.a) {
        padToLeft();
        fixup(0, f.a);
    }
    brContTarget(); /* removing break */
} /* cgEndFor */

/* break or continue, by its name: the innermost statement that has one. */
void cgJumpOut(int64_t ident)
{
    if (irPass == 1) {
        irOpen(IR_JUMPOUT); irWP(ident);
        return;
    }
    StrLabel * curLab = strLabList;
    while (curLab and curLab->ident.ii != ident)
        curLab = curLab->next;
    if (curLab) {
        /* A while's continue knows its address, the loop head; the rest are
           chains of jumps waiting for theirs, which formJump extends. */
        if (curLab->target >= 040000)
            form1Insn(InsnTemp[UJ] + curLab->target);
        else
            formJump(curLab->target);
    }
} /* cgJumpOut */

// Each goto label's: 0, a chain of jumps to it, or its offset.
static int64_t labOff[20];

/* A goto label defined: idx is its slot, or -1 when it was in error. */
void cgLabel(int64_t idx, bool isNew)
{
    if (irPass == 1) {
        irOpen(IR_LABEL); irW(idx); irW(isNew);
        return;
    }
    liveRegs = pinRegs;
    disableNorm();
    padToLeft();
    if (idx < 0)
        return;
    if (isNew)
        labOff[idx] = 0;
    if (labOff[idx] == 0) {
        /* empty */
    } else if (labOff[idx] >= 074000) {
        curVal.ii = moduleOffset - 040000;
        symTab[labOff[idx] - 074000] = 041000000 + (curVal.ii & 077777);
    } else {
        fixup(0, labOff[idx]);
    }
    labOff[idx] = moduleOffset;
} /* cgLabel */

void cgGoto(int64_t idx, bool isNew)
{
    if (irPass == 1) {
        irOpen(IR_GOTO); irW(idx); irW(isNew);
        return;
    }
    disableNorm();
    if (idx < 0)
        return;
    if (isNew)
        labOff[idx] = 0;
    if (labOff[idx] >= 040000)
        form1Insn(InsnTemp[UJ] + labOff[idx]);
    else
        formJump(labOff[idx]);
} /* cgGoto */

// The switch being compiled: its labels in value order with their offsets,
// the default's, whether every arm left the arithmetic mode alone, and the
// chains to its decoder and its end.  It lives at the top of the heap, from
// cgSwitch to cgEndSwitch, with the switch around it chained.
struct CgSwitch {
    CaseChainPtr clauses;
    int64_t otherSeen, otherOffset, goodMode;
    int64_t decoder, endOfStmt, top;
    CgSwitch *outer;
};
static CgSwitch *curCgSw;

/* subject: NULL when it was in error.  A switch has a break of its own, and no
   continue. */
void cgSwitch(ExprPtr subject)
{
    if (irPass == 1) {
        irRecTree(IR_SWITCH, subject);
        return;
    }
    setStrLab(toText("break"));
    int64_t top = heaptop();
    CgSwitch *sw = reinterpret_cast<CgSwitch *>(
        heap + talloc(sizeof(CgSwitch) / sizeof(int64_t)));
    sw->top = top;
    sw->outer = curCgSw;
    curCgSw = sw;
    sw->otherSeen = false;
    if (subject) {
        curExpr = regRes(subject);
        (void) formOperator(LOAD);
    }
    disableNorm();
    sw->decoder = 0;
    sw->endOfStmt = 0;
    sw->clauses = NULL;
    formJump(sw->decoder);
    sw->goodMode = true;
} /* cgSwitch */

/* Where a label of the innermost switch enters. */
static void cgArm()
{
    curCgSw->goodMode = curCgSw->goodMode and (arithMode == 1);
    padToLeft();
    arithMode = 1;
} /* cgArm */

void cgDefault()
{
    if (irPass == 1) {
        irRec(IR_DEFAULT);
        return;
    }
    cgArm();
    curCgSw->otherSeen = true;
    curCgSw->otherOffset = moduleOffset;
} /* cgDefault */

/* A case label: its clause goes in value order, ahead of an equal one. */
void cgCase(Word value)
{
    if (irPass == 1) {
        irOpen(IR_CASE); irWP(value.ii);
        return;
    }
    CaseChainPtr cl, cur, prev = NULL;
    cgArm();
    cl = reinterpret_cast<CaseChainPtr>(
        heap + talloc(sizeof(CaseChain) / sizeof(int64_t)));
    cl->value = value;
    cl->offset = moduleOffset;
    cur = curCgSw->clauses;
    while (cur and rawIntToI64(value) > rawIntToI64(cur->value)) {
        prev = cur;
        cur = cur->next;
    }
    cl->next = cur;
    if (cur == curCgSw->clauses)
        curCgSw->clauses = cl;
    else
        prev->next = cl;
} /* cgCase */

/* The decoder, unless ok says the labels did not match the subject.
   labelType is the labels' type, whose range bounds the chain of compares. */
void cgEndSwitch(TPtr labelType, bool ok)
{
    if (irPass == 1) {
        irOpen(IR_ENDSWITCH); irType(labelType); irW(ok);
        return;
    }
    const int64_t caseTabMin = 9; // clause count from which a switch indexes
    bool itemsEnded;
    int64_t itemSpan;
    int64_t nClauses;
    Word expected;
    int64_t decoder;
    Word minValue, maxValue;
    CaseChainPtr walk;
    CgSwitch *sw = curCgSw;

    sw->goodMode = sw->goodMode and (arithMode == 1);
    if (not ok)
        goto L16220;
    formJump(sw->endOfStmt);
    padToLeft();
    if (sw->clauses) {
        expected = sw->clauses->value;
        minValue = expected;
        walk = sw->clauses;
        nClauses = 0;
        while (walk) {
            if (expected != walk->value)
                goto L16140;        /* a gap in the labels: compare them */
            maxValue = expected;
            expected = i64ToRawInt(rawIntToI64(expected) + 1);
            ++nClauses;
            walk = walk->next;
        } /* while 16142 */
        /* An indexed jump carries a ten-instruction prologue whatever the
           label count is, so it earns that back from caseTabMin clauses up.
           Below it, comparing the labels one by one is shorter and needs no
           range check. */
        if (nClauses < caseTabMin)
            goto L16140;
        if (not sw->otherSeen) {
            sw->otherOffset = moduleOffset;
            formJump(sw->endOfStmt);
        }
        fixup(0, sw->decoder);
        curVal = minValue;
        fixup(-(InsnTemp[U1A]+sw->otherOffset), maxValue.ii);
        curVal.ii = minValue.ii;
        curVal.ii = curVal.ii / 2;
        form3Insn(ASN64+1, KATI+14, KYTA);
        curVal.ii = moduleOffset + 1 - curVal.ii;
        if (curVal.ii < 040000) {
            curVal.ii = curVal.ii - 040000;
            curVal.ii = allocSymtab(041000000 | (curVal.ii & 077777));
        }
        form1Insn(KUJ+I14 + curVal.ii);
        padToLeft();
        if (minValue.ii & 1) {
            form1Insn(KUTC);
            decoder = (int64_t)UJ;
        } else
            decoder = (int64_t)UZA;
        while (sw->clauses) {
            form1Insn(InsnTemp[decoder] + sw->clauses->offset);
            sw->clauses = sw->clauses->next;
            decoder = (int64_t)UZA + (int64_t)UJ - decoder;
        }
        goto L16211;
L16140:
        itemSpan = 34000;
        fixup(0, sw->decoder);
        if (labelType.p.pk == kindScalar)
            itemSpan = labelType.rep()->numen;
        itemsEnded = itemSpan < 32000;
        if (itemsEnded)
            form1Insn(KATI+14);
        /* Both chains walk the labels by the difference from the one before,
           so each step needs a single instruction to reach the next label:
           an index register counts down through KUTM, and the accumulator
           holds the subject XOR-ed with the label reached so far, AEX being
           its own inverse. */
        minValue.ii = (minValue.ii - minValue.ii); /* WTF? */
        while (sw->clauses) {
            if (itemsEnded) {
                curVal = i64ToRawInt(rawIntToI64(minValue) -
                                     rawIntToI64(sw->clauses->value));
                /* KVZM reads the index register, so a step of zero -- a
                   first label of zero -- needs no instruction of its own.
                   The accumulator chain below keeps its KAEX even then: it
                   is what leaves omega logical, which an arithmetic subject
                   expression may not have done. */
                if (curVal.ii)
                    form1Insn(getValueOrAllocSymtab(curVal.ii) +
                              (KUTM+I14));
                form1Insn(KVZM+I14 + sw->clauses->offset);
            } else {
                curVal.ii = (minValue.ii ^ sw->clauses->value.ii);
                form2Insn(KAEX + getFCSToffset(),
                          InsnTemp[UZA] + sw->clauses->offset);
            }
            minValue = sw->clauses->value;
            sw->clauses = sw->clauses->next;
        }
        if (sw->otherSeen)
            form1Insn(InsnTemp[UJ] + sw->otherOffset);
L16211:
        fixup(0, sw->endOfStmt);
        if (not sw->goodMode)
            disableNorm();
    }
L16220:
    curCgSw = sw->outer;
    settop(sw->top);
    brContTarget();
} /* cgEndSwitch */

/* A statement: the frame words it takes for the results of its calls are
   given back when it ends. */
void cgStmt(CgFrame &f)
{
    if (irPass == 1) {
        irRec(IR_STMT);
        return;
    }
    f.d = curRout.localSize;
} /* cgStmt */

void cgEndStmt(CgFrame &f)
{
    if (irPass == 1) {
        irRec(IR_ENDSTMT);
        return;
    }
    curRout.localSize = f.d;
} /* cgEndStmt */

/* A block: what its register declarations pin is released at its end. */
void cgBlock(CgFrame &f)
{
    if (irPass == 1) {
        f.a = irPins;
        irRec(IR_BLOCK);
        return;
    }
    f.a = reinterpret_cast<int64_t>(pinList);
    f.b = freeRegs;
    f.c = pinRegs;
    f.e = Bits();
} /* cgBlock */

/* A register pointer: target is the record it points to, a DEREF of its
   value.  name stands for the pinList entry from here on. */
/* Laid out alike: the type word but its record, which pass 2 makes afresh
   wherever a type is named -- kind, size, bit width and packing. */
static bool sameShape(TPtr a, TPtr b)
{
    return ((a.word ^ b.word) & MASK48 & ~int64_t(077777)) == 0;
} /* sameShape */

void cgPin(CgFrame &f, IdentRecPtr name, ExprPtr target)
{
    if (irPass == 1) {
        name->value() = irPins++;      // what pass 2 finds the pin by
        irOpen(IR_PIN); irId(name); irTree(target);
        return;
    }
    curExpr = regRes(target);
    /* Pinned to &x, the pointer is x's address, loaded straight into the
       register rather than taken through the accumulator and M14; to an
       array named, its first element's, the same address. */
    if (curExpr->op == DEREF and curExpr->expr1 and
        curExpr->expr1->op == ADDROF) {
        ExprPtr x = curExpr->expr1->expr1;
        if (sameShape(x->vt.typ, curExpr->vt.typ))
            curExpr = x;
        else if (x->op == GETVAR and x->vt.typ.p.pk == kindArray and
                 sameShape(x->vt.typ.rep()->base, curExpr->vt.typ))
            curExpr = mkExpr(GETVAR, curExpr->vt.typ, (ExprPtr)x->id1, NULL);
    }
    (void) formOperator(SETREG);
    f.e = (f.e | Bits(curVal.ii)) & auxRegs;
    name->value() = reinterpret_cast<int64_t>(pinList);
} /* cgPin */

// A block's variables: the frame's first n words are taken.  The statement's
// end gives them back, as it does its calls' results.
void cgLocals(int64_t n)
{
    if (irPass == 1) {
        irRecWord(IR_LOCALS, n);
        return;
    }
    if (curRout.localSize < n)
        curRout.localSize = n;
    if (curRout.sizeCount < n)
        curRout.sizeCount = n;
} /* cgLocals */

void cgEndBlock(CgFrame &f, bool pinned)
{
    if (irPass == 1) {
        irPins = f.a;
        irRecWord(IR_ENDBLOCK, pinned);
        return;
    }
    if (pinned) {
        pinList = reinterpret_cast<ExprPtr>(f.a);
        curRout.localSize = f.d;
        freeRegs = f.b;
        pinRegs = f.c;
        // The registers this block claimed are clobbered as far as our
        // callers are concerned: they must reach the routine's flags mask.
        usedRegs = usedRegs | f.e;
    }
} /* cgEndBlock */

void formReturn();

/* return: store, a wide result's copy through the caller's pointer, then
   value to the accumulator; either may be NULL. */
void cgReturn(ExprPtr store, ExprPtr value)
{
    if (irPass == 1) {
        irOpen(IR_RETURN); irTree(store); irTree(value);
        return;
    }
    if (store) {
        curExpr = regRes(store);
        (void) formOperator(DOIT);
    }
    if (value) {
        curExpr = regRes(value);
        (void) formOperator(LOAD);
    }
    formReturn();
} /* cgReturn */

/* besm(...): a word laid as it is.  Literal commands are not candidates for
   the ordinary instruction peepholes: their history is reset, leaving the
   half cursor alone, so successive operands fill successive halves. */
void cgBesmWord(int64_t insn)
{
    if (irPass == 1) {
        irRecWord(IR_BESMWORD, insn);
        return;
    }
    prevOpcode = 0;
    form1Insn(insn);
} /* cgBesmWord */

/* besm(opcode: e): e formed, an lvalue through STORE's final ATX, anything
   else through LOAD, and the opcode of the instruction just formed replaced,
   its register and address fields kept. */
void cgBesmOp(int64_t opcode, ExprPtr e, bool isLval)
{
    if (irPass == 1) {
        irOpen(IR_BESMOP); irW(opcode); irTree(e); irW(isLval);
        return;
    }
    prevOpcode = 0;
    curExpr = regRes(e);
    if (isLval)
        (void) formOperator(STORE);
    else
        (void) formOperator(LOAD);
    setObjHalf(objHalfIdx-1, (getObjHalf(objHalfIdx-1) & ~02770000LL) | opcode);
} /* cgBesmOp */

void cgEndBesm()
{
    if (irPass == 1) {
        irRec(IR_ENDBESM);
        return;
    }
    padToLeft();
    prevOpcode = 1;
} /* cgEndBesm */

// The routine being compiled: where its code starts, the registers it was
// given, those its register formals pinned, and the entry's frame-size half
// and end.
static int64_t rtStart, rtPins;

/* The exit: A is the value, and a void main's is its exit status. */
void formReturn()
{
    IdentRecPtr &procName = curRout.procName;

    if (isMain(procName) and procName->typ == voidType)
        form1Insn(InsnTemp[XTA]);
    form1Insn(getHelperProc(33 + curProcNesting) + (KUJ-KVJM-I13));
} /* formReturn */

/* The entry.  See lib/frame.s. */
static void cgEntry()
{
    IdentRecPtr &procName = curRout.procName;
    Word frame;
    int64_t k;
    padToLeft();
    if (procName->r1.pos)
        fprintf(asmOut, ".Lr%ld:\n", (long)procName->r1.pos);
    k = argWords(procName->sig()) + (typeSize(procName->typ) > 1 ? 1 : 0);
    if (has(procName->flags(), 22)) {
        fprintf(asmOut, "    .globl ");
        putName(procName->id);
        putc('\n', asmOut);
        putName(procName->id);
        fprintf(asmOut, ":\n");
    }
    form1Insn(KITS+13);
    /* crt0 passes main three words whatever it declares. */
    formAndAlign(getHelperProc(
        k == 0 and not isMain(procName) ?
        29 + curProcNesting : curProcNesting));
    savedHalf = objHalfIdx;
    form1Insn(0);
    if (curProcNesting == 2)
        form1Insn(KVTM+I1+074003);
    entryEnd = objHalfIdx;
} /* cgEntry */

// The register formals pinned, as registerDecls pins a block's pointers but
// from the formal, and the register locals, which have none: a DEREF of
// nothing.  Returns the registers claimed.
static int64_t pinFormals()
{
    int64_t claimed = Bits();
    for (IdentRecPtr r = curRout.regFormals; r; r = r->list()) {
        IdentRecPtr formal = reinterpret_cast<IdentRecPtr>(r->value());
        curExpr = formal ? mkExpr(GETVAR, r->typ, (ExprPtr)formal, NULL)
                         : NULL;
        curExpr = mkExpr(DEREF, ptrBase(r->typ), curExpr, NULL);
        (void) formOperator(SETREG);
        claimed = (claimed | Bits(curVal.ii)) & auxRegs;
        r->value() = reinterpret_cast<int64_t>(pinList);
    }
    return claimed;
} /* pinFormals */

/* A routine's body begins: the registers given out afresh, and below level
   1, where nothing is generated, the entry and the register formals. */
void cgRoutine()
{
    if (irPass == 1) {
        irOpen(IR_ROUTINE);
        irId(curRout.procName);
        irW(curRout.localSize);
        irW(curProcNesting);
        irW(curFrameRegTemplate);
        int64_t nf = 0;
        for (IdentRecPtr r = curRout.regFormals; r; r = r->list())
            ++nf;
        irW(nf);
        // pinFormals pins them in this order, before anything else.
        irPins = 0;
        for (IdentRecPtr r = curRout.regFormals; r; r = r->list()) {
            IdentRecPtr formal = reinterpret_cast<IdentRecPtr>(r->value());
            r->value() = irPins++;
            irId(r);
            irId(formal);
        }
        return;
    }
    objHalfIdx = 2;
    objBuffer[1] = 0;
    curInsnTemplate = InsnTemp[XTA];
    strLabList = NULL;
    rtStart = moduleOffset;
    pinList = NULL;
    arithMode = 1;
    liveRegs = Bits();
    pinRegs = Bits();
    freeRegs = BitRange(curProcNesting+1, 5);
    auxRegs = freeRegs & ~ Bits(minel(freeRegs));
    usedRegs = BitRange(1,15) & ~ freeRegs;
    if (curProcNesting != 1)
        cgEntry();
    curRout.sizeCount = curRout.localSize;
    rtPins = pinFormals();
} /* cgRoutine */

void outputObjFile();

/* The body is done: the exit and the frame size.  framed: the routine
   calls, or is reached from elsewhere. */
void cgEndRoutine(bool framed)
{
    if (irPass == 1) {
        irOpen(IR_ENDROUTINE); irW(framed); irId(curRout.procName);
        return;
    }
    IdentRecPtr &procName = curRout.procName;
    int64_t &sizeCount = curRout.sizeCount;
    int64_t k;

    usedRegs = usedRegs | rtPins;
    /* An empty body needs no frame: the return goes straight back through
       M13 and no register is disturbed.  A body with anything in it borrows
       a scratch display register to hold the link, and a routine without a
       frame has nowhere to save what it borrows -- its callers no longer
       rebuild the display, so it gets a frame like everything else. */
    if (not framed and objHalfIdx == entryEnd and sizeCount == 0 and
        (usedRegs & BitRange(1,15)) != BitRange(1,15)) {
        k = argWords(procName->sig());
        objBuffer[1] = k < 2 ?
            int64_t(KUJ+I13) << 24 | KUTC :
            int64_t(KUTM+SP + getValueOrAllocSymtab(1 - k)) << 24 | (KUJ+I13);
        objHalfIdx = 4;
        moduleOffset = rtStart + 1;
    } else {
        formReturn();
        setObjHalf(savedHalf, sizeCount | (KUTM+SP));
    }
    outputObjFile();
} /* cgEndRoutine */

/* An expression statement. */
void cgExpr(ExprPtr e)
{
    if (irPass == 1) {
        irRecTree(IR_EXPR, e);
        return;
    }
    curExpr = regRes(e);
    (void) formOperator(DOIT);
} /* cgExpr */

// Write out what items say of size words of the module's data, which start at
// off; the item that came last wins.  The data goes out as it is declared, so
// no more than one variable's initializer is ever held, and it must not go back.
static void emitInit(int64_t off, int64_t size, InitItem *items)
{
    int64_t i, gap;
    InitItem * item;

    fprintf(asmOut, "    .data\n");
    if (dataPos < 0) {
        fprintf(asmOut, ".Lglob:\n");
        dataPos = 0;
    }
    gap = off - dataPos;
    for (i = 0; i < size; ++i) {
        item = items;
        while (item and (i < item->where or item->where + item->count <= i))
            item = item->next;
        if (item == NULL or (item->value == 0 and not item->sym and not item->str)) {
            gap = gap + 1;
            continue;
        }
        if (gap)
            fprintf(asmOut, "    . = . + %ld\n", (long)gap);
        gap = 0;
        if (item->str)
            putAddrWord(0, item->str, item->value);
        else if (item->sym == NULL)
            putWord(item->value);
        else if (item->sym->pck.cl == ROUTINEID)
            putAddrWord(allocGlobalObject(item->sym), 0, item->value);
        else if (item->sym->value() >= 074000)
            putAddrWord(item->sym->value(), 0, item->value);
        else
            // The address goes in the low 15 bits, apart from a marker.
            putAddrWord(074003, 0, (item->value & ~077777) |
                        ((item->value & 077777) + item->sym->value()));
    }
    if (gap)
        fprintf(asmOut, "    . = . + %ld\n", (long)gap);
    dataPos = off + size;
    backToText();
} /* emitInit */

/* var's initializer, size words at off in the module's data.  A variable
   declared extern is this module's now, and no common for finalize() to ask
   for. */
void cgInit(IdentRecPtr var, int64_t off, int64_t size, InitItem *items)
{
    if (irPass == 1) {
        irOpen(IR_INIT);
        irId(var);
        irW(off);
        irW(size);
        int64_t ni = 0;
        for (InitItem * it = items; it; it = it->next)
            ++ni;
        irW(ni);
        for (InitItem * it = items; it; it = it->next) {
            irWP(it->value);
            irW(it->sym or it->str ? -1 : it->count);
            irW(it->where);
            if (it->sym) {
                irW(1);
                irId(it->sym);
            } else if (it->str) {
                irW(2);
                irW(it->str);
            }
        }
       
        return;
    }
    emitInit(off, size, items);
    if (var->value() >= 074000) {
        int64_t sym = var->value() - 074000;
        symTab[sym] = symTab[sym] & ~04000000L;
        fprintf(asmOut, "    .globl");
        putExtern(sym + 074000);
        putc('\n', asmOut);
        putExtern(sym + 074000);
        fprintf(asmOut, " = .Lglob+%ld\n", (long)off);
    }
} /* cgInit */

static void initInsnTemplates()
{
    Insn insn;
    int64_t idx, jdx;

    for (insn = ATX; insn <= MADDJ; succ(insn))
        InsnTemp[insn] = insn * 010000;
    InsnTemp[ELFUN] = 0500000;
    jdx = KUTC;
    for (insn = UTC; insn <= VJM; succ(insn)) {
        InsnTemp[insn] = jdx;
        jdx = (jdx + 0100000);
    }
    for (idx=1; idx <= 15; ++idx)
        indexreg[idx] = idx * frameRegTemplate;
    jumpType = InsnTemp[UJ];
} /* initInsnTemplates */

/* The code generator's tables, once. */
void cgSetup()
{
    if (irPass == 1) {
        irRecWord(IR_SETUP, checkTypes);    // -c is pass 1's option
        return;
    }
    clearLits();
    initInsnTemplates();
    heapCallsCnt = 0;
    objHalfIdx = 2;
    moduleOffset = 040000;
    condLabCnt = 1;
    forValue = true;
    symTabCnt = 0;
} /* cgSetup */

/* The module begins: its symbol table, its name first. */
void cgModule()
{
    if (irPass == 1) {
        irRec(IR_MODULE);
        return;
    }
    symTabPos = 074004;
    symTab[0] = toText("pascompl");
    asmRtnStart = 040000;
    moduleOffset = 040000;
    objHalfIdx = 2;
} /* cgModule */

/* Declarations begin: the code buffer starts empty. */
void cgDecls()
{
    if (irPass == 1) {
        irRec(IR_DECLS);
        return;
    }
    objHalfIdx = 2;
} /* cgDecls */

/* What code is pending goes out. */
void cgFlush()
{
    if (irPass == 1) {
        irRec(IR_FLUSH);
        return;
    }
    outputObjFile();
} /* cgFlush */

/* A string literal wider than a word, the k-th, in the constant pool. */
void cgString(int64_t k)
{
    if (irPass == 1) {
        irOpen(IR_STRING);
        irW(strWords);
        for (int64_t i = 0; i < strWords; ++i)
            irWP(strBuf[i]);
        irW(k);
       
        return;
    }
    strToPool(k);
} /* cgString */

/* An enumeration's names, its first cast to a text word met: the k-th label. */
void cgEnumNames(int64_t k, IdentRecPtr names)
{
    if (irPass == 1) {
        int64_t n = 0;
        for (IdentRecPtr m = names; m; m = m->list())
            ++n;
        irOpen(IR_NAMES);
        irW(k);
        irW(n);
        for (; names; names = names->list())
            irWP(names->id);
       
        return;
    }
    poolLabel(k);
    for (; names; names = names->list())
        toPool(names->id);
    backToText();
} /* cgEnumNames */

/* A call to a routine with a value, as the parser reads it: the registers
   it clobbers hold nothing any longer. */
void cgCallSeen(IdentRecPtr routine)
{
    if (irPass == 1) {
        irOpen(IR_CALLSEEN);
        irId(routine);
        return;
    }
    liveRegs = liveRegs & ~ ((routine->flags() | BitRange(0,15)) & ~ calleeSaved);
} /* cgCallSeen */

/* A variable of another module or the library: its symbol, a reference and
   not a common, which would satisfy the linker and keep it from pulling in
   the definition.  The value, above 074000, is the code generator's; the
   parser only tells it from an offset in the module's data. */
void cgExtern(IdentRecPtr var)
{
    if (irPass == 1) {
        // A value above 074000 says external; pass 2 finds the symbol by name.
        var->value() = 074000;
        irOpen(IR_EXTERN);
        irId(var);
       
        return;
    }
    curVal.ii = var->id;
    var->value() = allocExtSymbol(extSymMask);
} /* cgExtern */
// ----------------------------------------------------------------------------

// ---- Reading the IR back (-2) ----------------------------------------------
// The reader parses a record as it reads it, making the types and identifiers
// it names afresh, in the arena: a statement gives back what it made at its
// end, a routine at its end, and a record outside both at its own.  It keeps
// its own stack of the frames the parser kept on its stack.

static std::vector<IdentRecPtr> irExports;

static int64_t irGetWord(bool & eof)
{
    int64_t w = 0;
    for (int i = 0; i < 6; ++i) {
        int c = getc(irFile);
        if (c == EOF) {
            eof = true;
            return 0;
        }
        w = w << 8 | c;
    }
    return w;
}

static int64_t irRP()
{
    bool eof = false;
    int64_t w = irGetWord(eof);
    if (eof) {
        fprintf(stderr, "%s: IR: the file ends in a record\n", progname);
        exit(1);
    }
    return w;
}

static int64_t irR()
{
    int64_t w = irRP() & INT41_MASK;
    return w & int64_t(1) << 40 ? w - (int64_t(1) << 41) : w;
}

static void * irAlloc(int64_t words)
{
    void * p = besm6_alloc_words(words);
    memset(p, 0, words * sizeof(int64_t));
    return p;
}

static TPtr irTypeIn();

static SigPtr irSigIn()
{
    int64_t n = irR();
    SigPtr first = NULL, last = NULL;
    while (n--) {
        SigPtr s = reinterpret_cast<SigPtr>(
            irAlloc((sizeof(SigRec) + 7) / 8));
        s->s1.s1word = 0;
        int64_t sw = irRP();
        s->s1.pclass = uint64_t(sw & 7);
        s->s1.poffset = (sw >> 3 & 077777777) - (sw >> 26 & 1 ? 0100000000 : 0);
        s->ptyp = irTypeIn();
        s->next = NULL;
        if (last)
            last->next = s;
        else
            first = s;
        last = s;
    }
    return first;
}

static TPtr irTypeIn()
{
    int64_t w = irRP();
    TPtr t{};
    t.p.bits = uint64_t(w >> 15 & 077);
    t.p.psize = uint64_t(w >> 21 & 077777);
    t.p.pad = uint64_t(w >> 36 & 0377);
    t.p.pk = uint64_t(w >> 44 & 7);
    int64_t code = w & 077777;
    if (code == 0)
        return t;
    if (code < 7) {
        TypesPtr reps[] = { BooleanType.rep(), IntegerType.rep(),
                            UnsignedType.rep(), CharType.rep(), voidPtr.rep(),
                            flatMemType.rep() };
        t.setRep(reps[code - 1]);
        return t;
    }
    TypesPtr r = reinterpret_cast<TypesPtr>(
        irAlloc((sizeof(Types) + 7) / 8));
    t.setRep(r);
    switch (irR()) {
    case kindArray:
        r->base = irTypeIn();
        r->perword = irR();
        r->asize = irR();
        break;
    case kindScalar:
        r->numen = irRP();
        r->start = irR();
        break;
    case kindPtr:
        r->sbase = irTypeIn();
        break;
    case kindStruct:
        r->lsbord = irR();
        break;
    case kindRoutine:
        r->rresult = irTypeIn();
        r->rparams = irSigIn();
        r->rflags = irRP();
        break;
    }
    return t;
}

// The pin a register pointer's ordinal names: pinList is innermost first.
static int64_t irPinOf(int64_t o)
{
    int64_t n = 0;
    for (ExprPtr e = pinList; e; e = e->expr1)
        ++n;
    ExprPtr e = pinList;
    for (int64_t k = n - 1 - o; e and k > 0; --k)
        e = e->expr1;
    return o < n ? reinterpret_cast<int64_t>(e) : 0;
}

static IdentRecPtr irIdIn()
{
    int64_t tag = irR();
    if (tag == 0)
        return NULL;
    if (tag == 1)
        return flatMemVar;
    IdentRecPtr id = reinterpret_cast<IdentRecPtr>(
        irAlloc((sizeof(IdentRec) + 7) / 8));
    id->pck.cl = irR();
    id->id = irRP();
    id->pck.offset = irR();
    id->typ = irTypeIn();
    switch (id->pck.cl) {
    case VARID:
    case STATICID: {
        int64_t v = irR();
        // An external's value is its symbol, which this pass allocated.
        if (v >= 074000 and findExtern(id->id))
            v = findExtern(id->id);
        id->value() = v;
    } break;
    case REGID:
        id->value() = irPinOf(irR());
        break;
    case FIELDID:
        id->uptype() = irTypeIn();
        id->fpk.fpkword = irRP();
        break;
    case ENUMID:
        id->value() = irRP();
        break;
    case ROUTINEID:
        id->flags() = irRP();
        id->r1.pos = irR();
        id->setSig(irSigIn());
        break;
    default:
        break;
    }
    return id;
}

static ExprPtr irTreeIn();

static ExprPtr irArgsIn()
{
    int64_t n = irR();
    ExprPtr first = NULL, last = NULL;
    while (n--) {
        ExprPtr a = new Expr;
        a->vt.ii = 0;
        a->op = NOOP;
        a->expr1 = NULL;
        a->expr2 = irTreeIn();
        if (last)
            last->expr1 = a;
        else
            first = a;
        last = a;
    }
    return first;
}

static ExprPtr irTreeIn()
{
    int64_t w = irR();
    if (w == IR_NULL)
        return NULL;
    ExprPtr e = new Expr;
    e->op = Operator(w & 0377);
    bool has1 = (w >> 8) & 1, has2 = (w >> 9) & 1;
    e->vt.typ = irTypeIn();
    e->expr1 = NULL;
    e->expr2 = NULL;
    switch (e->op) {
    case GETVAR:
        e->id1 = irIdIn();
        break;
    case GETENUM:
        e->num1 = irRP();
        e->num2 = irR();
        break;
    case PROCADDR:
        e->id2 = irIdIn();
        break;
    case GETFIELD:
        e->expr1 = irTreeIn();
        e->id2 = irIdIn();
        break;
    case STANDPROC:
        e->expr1 = irTreeIn();
        e->num2 = irR();
        break;
    case ALNUM:
        e->id2 = irIdIn();
        e->expr1 = irArgsIn();
        break;
    case INDCALL:
        e->expr2 = irTreeIn();
        e->expr1 = irArgsIn();
        break;
    default:
        if (has1)
            e->expr1 = irTreeIn();
        if (has2)
            e->expr2 = irTreeIn();
    }
    return e;
}

// Pass 2: the calls the records describe, in their order.
static void irReadAll()
{
    std::vector<CgFrame *> frames;
    std::vector<ExprPtr> marks;
    ExprPtr routMark = NULL, recMark;
    for (;;) {
        bool eof = false;
        int64_t h = irGetWord(eof);
        if (eof) {
            fprintf(stderr, "%s: IR: no END record\n", progname);
            exit(1);
        }
        int64_t kind = h >> 42;
        setup(recMark);
        switch (kind) {
        case IR_LINE: lineCnt = irR(); break;
        case IR_END: {
            moduleDataSize = irR();
            int64_t ne = irR();
            while (ne--)
                irExports.push_back(irIdIn());
        } return;
        case IR_SETUP:
            checkTypes = irR();
            cgSetup();
            break;
        case IR_MODULE: cgModule(); break;
        case IR_DECLS: cgDecls(); break;
        case IR_FLUSH: cgFlush(); break;
        case IR_STRING: {
            strWords = irR();
            for (int64_t i = 0; i < strWords; ++i)
                strBuf[i] = irRP();
            cgString(irR());
        } break;
        case IR_NAMES: {
            poolLabel(irR());
            for (int64_t c = irR(); c > 0; --c)
                toPool(irRP());
            backToText();
        } break;
        case IR_CALLSEEN:
            cgCallSeen(irIdIn());
            myrollup(recMark);
            break;
        case IR_EXTERN:
            cgExtern(irIdIn());
            myrollup(recMark);
            break;
        case IR_ROUTINE: {
            if (routMark) {
                fprintf(stderr, "%s: IR: a routine within a routine\n",
                        progname);
                exit(1);
            }
            routMark = recMark;
            curRout.procName = irIdIn();
            curRout.localSize = irR();
            curProcNesting = irR();
            curFrameRegTemplate = irR();
            int64_t nf = irR();
            IdentRecPtr first = NULL, last = NULL;
            while (nf--) {
                IdentRecPtr r = irIdIn();
                r->value() = reinterpret_cast<int64_t>(irIdIn());
                r->list() = NULL;
                if (last)
                    last->list() = r;
                else
                    first = r;
                last = r;
            }
            curRout.regFormals = first;
            cgRoutine();
        } break;
        case IR_ENDROUTINE: {
            bool framed = irR();
            curRout.procName = irIdIn();
            cgEndRoutine(framed);
            if (routMark)
                myrollup(routMark);
            routMark = NULL;
        } break;
        case IR_INIT: {
            IdentRecPtr var = irIdIn();
            int64_t off = irR(), size = irR(), ni = irR();
            InitItem * items = NULL;
            InitItem ** tail = &items;
            while (ni--) {
                InitItem * it = new InitItem;
                it->value = irRP();
                it->count = irR();
                it->where = irR();
                it->next = NULL;
                if (it->count < 0) {
                    // An address: a variable or routine, or a string's label.
                    it->count = 1;
                    if (irR() == 1)
                        it->sym = irIdIn();
                    else
                        it->str = irR();
                }
                *tail = it;
                tail = &it->next;
            }
            cgInit(var, off, size, items);
            myrollup(recMark);
        } break;
        case IR_STMT: {
            frames.push_back(new CgFrame());
            ExprPtr mark;
            setup(mark);
            marks.push_back(mark);
            cgStmt(*frames.back());
        } break;
        case IR_ENDSTMT:
            myrollup(marks.back());
            marks.pop_back();
            cgEndStmt(*frames.back());
            delete frames.back();
            frames.pop_back();
            break;
        case IR_EXPR: cgExpr(irTreeIn()); break;
        case IR_COND: cgCond(*frames.back(), irTreeIn()); break;
        case IR_ELSE: cgElse(*frames.back()); break;
        case IR_ENDIF: cgEndIf(*frames.back(), irR()); break;
        case IR_WHILE: cgWhile(*frames.back()); break;
        case IR_ENDWHILE: cgEndWhile(*frames.back()); break;
        case IR_DO: cgDo(*frames.back()); break;
        case IR_DOBODY: cgDoBody(); break;
        case IR_DOCOND: cgDoCond(*frames.back(), irTreeIn()); break;
        case IR_FOR:
            frames.push_back(new CgFrame());
            cgFor(*frames.back(), irTreeIn());
            break;
        case IR_FORCOND: cgForCond(*frames.back(), irTreeIn()); break;
        case IR_ENDFOR:
            cgEndFor(*frames.back(), irTreeIn());
            delete frames.back();
            frames.pop_back();
            break;
        case IR_JUMPOUT: cgJumpOut(irRP()); break;
        case IR_LABEL: {
            int64_t idx = irR();
            cgLabel(idx, irR());
        } break;
        case IR_GOTO: {
            int64_t idx = irR();
            cgGoto(idx, irR());
        } break;
        case IR_SWITCH: cgSwitch(irTreeIn()); break;
        case IR_DEFAULT: cgDefault(); break;
        case IR_CASE: {
            Word v;
            v.ii = irRP();
            cgCase(v);
        } break;
        case IR_ENDSWITCH: {
            TPtr t = irTypeIn();
            cgEndSwitch(t, irR());
        } break;
        case IR_BLOCK: cgBlock(*frames.back()); break;
        case IR_PIN: {
            IdentRecPtr name = irIdIn();
            cgPin(*frames.back(), name, irTreeIn());
        } break;
        case IR_ENDBLOCK: cgEndBlock(*frames.back(), irR()); break;
        case IR_LOCALS: cgLocals(irR()); break;
        case IR_RETURN: {
            ExprPtr store = irTreeIn();
            cgReturn(store, irTreeIn());
        } break;
        case IR_BESMWORD: cgBesmWord(irR()); break;
        case IR_BESMOP: {
            int64_t opcode = irR();
            ExprPtr e = irTreeIn();
            cgBesmOp(opcode, e, irR());
        } break;
        case IR_ENDBESM: cgEndBesm(); break;
        default:
            fprintf(stderr, "%s: IR: a record of kind %ld\n", progname,
                    (long)kind);
            exit(1);
        }
    }
}
// ----------------------------------------------------------------------------

void forStatement()
{
    CgFrame f;
    ExprPtr init = NULL, cond = NULL, step = NULL;

    inSymbol();
    checkSymAndRead(LPAREN);
    if (SY != SEMICOLON) {
        readNext = false;
        fullExpression();
        init = curExpr;
    }
    cgFor(f, init);
    checkSymAndRead(SEMICOLON);
    if (SY != SEMICOLON) {
        readNext = false;
        fullExpression();
        cond = condVal(curExpr);
    }
    cgForCond(f, cond);
    checkSymAndRead(SEMICOLON);
    if (SY != RPAREN) {
        readNext = false;
        fullExpression();
        step = curExpr;
    }
    checkSymAndRead(RPAREN);
    ++loopDepth;
    Statement();
    --loopDepth;
    cgEndFor(f, step);
} /* forStatement */


// 'register TYPE *name [= expr];' at the head of a block: name is a pointer
// whose value is pinned in an index register until the block ends, so that
// 'name->field' costs the one instruction a `with` field costs.  It is that
// same machinery: SETREG on a DEREF of the initializer allocates the
// register, or a frame slot when none is free, and pushes the entry the
// name stands for.  The declared name
// merely gives the entry something to be reached by, in place of `with`'s
// implicit field lookup.
//
// Returns the registers claimed, for the caller to fold into usedRegs; the
// records themselves come back on the chain headed by `decls`, to be
// unlinked from the symbol table when the block closes.
// The register pointers the blocks now open have pinned: pass 2 may have
// given each a frame word, which a block's variables must not meet.
static int64_t blockPins;
// Set while a block's head is declared: a register pointer there is not one
// the routine's entry pins.
static bool inBlock;
void declRun();
void doInits();
void exitScope(IdentRecPtr arg[128]);

void registerDecls(IdentRecPtr & decls, CgFrame &f)
{
    while (SY == IDENT and curIdent == toText("register")) { // pins a pointer in an index register
        inSymbol();
        TPtr regType{};
        bool forwardRef;
        {
            regType = parseTypeRef(skipToSet | Bits(IDENT, SEMICOLON));
            forwardRef = isForwardRef;
        }
        Declarator d = parseOneDeclarator(regType, forwardRef);
        // The pointee goes through regBase because it is needed again
        // below, for the DEREF node.
        TPtr regBase{};
        bool regOk = isWordPtr(d.type);
        if (regOk)
            regBase = ptrBase(d.type);
        if (not regOk) {
            error(71); /* errRegPtrNotWord */
            d.type = voidPtr;
            regBase = voidType;
        }
        // Without an initializer the pointer has its place and no value:
        // a DEREF of nothing, which SETREG takes for that.
        curExpr = NULL;
        if (SY == BECOMES) {
            inSymbol();
            // SY already sits on the initializer's first token.
            readNext = false;
            expression();
            curExpr = decayArray(curExpr);
            if (not typeCheck(d.type, curExpr->vt.typ))
                error(33); /* errIllegalTypesForAssignment */
        }
        // Exactly what `with *e do` builds, so the register allocation,
        // spilling and demotion behaviour is the existing one.
        IdentRecPtr regIdRec =
            besm6_alloc_record<IdentRec>(offsetof(IdentRec, szIdent));
        regIdRec->id = d.name;
        regIdRec->pck.offset = curFrameRegTemplate;
        regIdRec->pck.cl = REGID;
        regIdRec->typ = d.type;
        // what this name stands for is cgPin's to record
        cgPin(f, regIdRec, mkExpr(DEREF, regBase, curExpr, NULL));
        ++blockPins;
        // chain of this block's own names, for the unlinking by the caller
        regIdRec->list() = decls;
        decls = regIdRec;
        addToHashTab(regIdRec);
        checkSymAndRead(SEMICOLON);
    }
} /* registerDecls */

static void reportStmtType(int64_t startLine)
{
    printf(" STATEMENT %s IN %ld LINE\n", stmtName.c_str(), startLine);
} /* reportStmtType */

/* break, inside a loop or a switch, or continue, inside a loop. */
// break, inside a loop or a switch, or continue, inside a loop.  Elsewhere it
// is an error, and the statement is read to its end as any other: skipping to
// a statement's end would stop at once, break being where one begins.
void structBranch()
{
    if (loopDepth == 0 and (curIdent != toText("break") or switchDepth == 0))
        error(errNotDefined);
    else
        cgJumpOut(curIdent);
} /* structBranch */

static void caseStatement(int64_t startLine)
{
    SwState savSwitch;
    int64_t savTop;
    TPtr exprtype;

    savSwitch = curSwitch;
    savTop = heaptop();
    ++switchDepth;
    parentExpression();
    exprtype = curExpr->vt.typ;
    curSwitch.otherSeen = false;
    if (exprtype.p.pk == kindScalar)
        cgSwitch(curExpr);
    else {
        error(25); /* errExprNotOfADiscreteType */
        cgSwitch(NULL);
    }
    curSwitch.allClauses = NULL;
    checkSymAndRead(BEGINSY);
    curSwitch.firstType.setRep(NULL);
    /* The body is statements, and a label anywhere in one of them binds to
       this switch -- Statement() collects it.  CH != 0 stops an unterminated
       body at end of file instead of spinning on it. */
    while (SY != ENDSY and CH != 0)
        Statement();
    if (SY != ENDSY) {
        requiredSymErr(ENDSY);
        stmtName = "CASE  ";
        reportStmtType(startLine);
    } else
        inSymbol();
    if (not typeCheck(curSwitch.firstType, exprtype)) {
        error(74); /* errDifferentTypesOfLabelsAndExpr */
        cgEndSwitch(curSwitch.firstType, false);
    } else
        cgEndSwitch(curSwitch.firstType, true);
    /* Put back the switch this one is nested in. */
    --switchDepth;
    settop(savTop);
    curSwitch = savSwitch;
} /* caseStatement */

/* An if's or a while's condition and the statement it governs. */
static void ifWhileStatement(CgFrame &f, int64_t isLoop)
{
    parentExpression();
    // Anything a branch can test: a scalar, a pointer, or a packed field of
    // either, which is a type of its own and so not IntegerType.  bldCondOp
    // admits the same set for the ternary.
    if (curExpr->vt.typ.p.pk > (uint64_t)kindPtr) {
        error(errBooleanNeeded);
        cgCond(f, NULL);
    } else
        cgCond(f, condVal(curExpr));
    loopDepth += isLoop;
    Statement();
    loopDepth -= isLoop;
} /* ifWhileStatement */

// ---- Declaration-site initializers (C-style) -------------------------------
// A global variable/array may carry a load-time initializer at its declaration
// ('int x = 5;', 'int a[N] = { v:count, [i]=w, ... };').  The FCST data-init
// region must be a contiguous trailing block (finalize() describes it only by
// length + record count, right after the constant pool), so each initializer is
// BUFFERED at its declaration and materialized once, at program end, by
// flushInitializers().

InitItem * initList;
int64_t initPos;                // where the next item goes

/* The displacement an instruction would address the lvalue e at: the
   variable's offset in the module's data (0 for an external, which is reached
   by name), its members' and its elements' at constant indexes.  False when
   no single instruction reaches it: a packed member or element is a slice of
   a word, and an index that is not a constant needs code. */
static bool initDisp(ExprPtr e, int64_t &disp)
{
    TPtr at;
    switch (e->op) {
    case GETVAR:
        disp = e->id1->value() >= 074000 ? 0 : e->id1->value();
        return true;
    case GETFIELD:
        if (not initDisp(e->expr1, disp))
            return false;
        disp = disp + e->id2->pck.offset;
        return not e->id2->fpk.pckfield;
    case GETELT:
        if (not initDisp(e->expr1, disp) or e->expr2->op != GETENUM)
            return false;
        at = e->expr1->vt.typ;
        if (e->expr2->num1 < 0 or
            (at.rep()->asize != 0 and at.rep()->asize <= e->expr2->num1))
            error(29); /* errIndexOutOfBounds */
        if (at.p.pad)
            return false;
        disp = disp + e->expr2->num1 * typeSize(at.rep()->base);
        return true;
    default:
        return false;
    }
} /* initDisp */

// Start a new destination segment: 'var' bare (offset 0), or -- when
// 'designator' -- 'var[index]...' (SY is at '['; parsePostfix builds the GETELT
// chain and leaves SY at '=').
void beginInitSeg(IdentRecPtr var, bool designator) {
    curExpr = mkExpr(GETVAR, var->typ, (ExprPtr)var, NULL);
    if (designator)
        parsePostfix();
    if (not initDisp(curExpr, initPos))
        error(errVarTooComplex);
}

void addInitItem(int64_t value, int64_t count)
{
    InitItem * item = new InitItem;

    item->value = value & MASK48;
    item->count = count;
    item->where = initPos;
    item->next = initList;
    initList = item;
    initPos = initPos + count;
} /* addInitItem */

// A record with packed chars of its own, which its initializer gives member
// by member.
static bool ownChars(TPtr t)
{
    if (t.p.pk != kindStruct)
        return false;
    for (IdentRecPtr f = t.rep()->fields; f; f = f->list())
        if (f->typ == CharType and f->fpk.pckfield)
            return true;
    return false;
}

// A char's share of the word at pos: or'ed into the item already there.
static void orInitWord(int64_t pos, int64_t bits)
{
    for (InitItem * it = initList; it; it = it->next)
        if (it->where == pos and it->count == 1 and not it->sym and not it->str) {
            it->value = (it->value | bits) & MASK48;
            return;
        }
    initPos = pos;
    addInitItem(bits, 1);
}

// An address in an initializer: a variable or routine, or a string's label,
// and the rest of the word -- an offset, a char pointer's marker.
static void addAddrItem(IdentRecPtr sym, int64_t str, int64_t rest)
{
    addInitItem(rest, 1);
    initList->sym = sym;
    initList->str = str;
}

// The type of what lands at word w of an object of type t: the member or the
// element there, down to a scalar, a pointer or an array of chars; and in
// atWordRest the word of it that w is.
static int64_t atWordRest;
static bool atWordChars;
static TPtr typeAtWord(TPtr t, int64_t w)
{
    atWordChars = false;
    for (;;) {
        atWordRest = w;
        atWordChars = atWordChars or ownChars(t);
        if (t.p.pk == kindArray and t.p.pad == 0 and not isCharArray(t) and
            typeSize(t.rep()->base) > 0) {
            w = w % typeSize(t.rep()->base);
            t = t.rep()->base;
        } else if (t.p.pk == kindStruct) {
            IdentRecPtr at = NULL;
            for (IdentRecPtr f = t.rep()->fields; f; f = f->list())
                if (f->pck.offset <= w and w < f->pck.offset + typeSize(f->typ) and
                    at == NULL)
                    at = f;
            if (at == NULL)
                return t;
            w -= at->pck.offset;
            t = at->typ;
        } else
            return t;
    }
} /* typeAtWord */

// What addrOf found: the symbol, and the rest of the word.
static IdentRecPtr addrSym;
static int64_t addrRest;

// The word of a variable at file scope or a static one, reached by fields
// and constant indexes: addrSym, and the offset added to addrRest.
static bool lvalAt(ExprPtr e)
{
    switch (e->op) {
    case GETVAR:
        addrSym = e->id1;
        return addrSym->pck.cl == STATICID or
               (addrSym->pck.cl == VARID and addrSym->pck.offset == frameRegTemplate);
    case GETFIELD:
        if (e->id2->fpk.pckfield or not lvalAt(e->expr1))
            return false;
        addrRest += e->id2->pck.offset;
        return true;
    case GETELT:
        if (e->expr2->op != GETENUM or e->expr1->vt.typ.p.pad or
            not lvalAt(e->expr1))
            return false;
        addrRest += rawIntToI64(e->expr2->lit) * typeSize(e->vt.typ);
        return true;
    default:
        return false;
    }
} /* lvalAt */

// An address the loader puts in place: a routine's, an lvalue's, either with
// a constant added or a char pointer's marker or'ed in.
static bool addrOf(ExprPtr e)
{
    switch (e->op) {
    case PROCADDR:
        addrSym = e->id2;
        addrRest = 0;
        return true;
    case ADDROF:
        addrRest = 0;
        return lvalAt(e->expr1);
    case SETOR:
    case INTPLUS:
        if (e->expr2->op != GETENUM or not addrOf(e->expr1))
            return false;
        if (e->op == SETOR)
            addrRest |= e->expr2->lit.ii & MASK48;
        else if (isFatPtr(e->vt.typ) and rawIntToI64(e->expr2->lit))
            return false;       // bytes, not words
        else
            addrRest += rawIntToI64(e->expr2->lit);
        return true;
    default:
        return false;
    }
} /* addrOf */


// Write out var's initializer.  A variable declared extern has no place in the
// module's data until it gets its value there.
void emitInitOf(IdentRecPtr var, int64_t start)
{
    int64_t off = var->value(), size = typeSize(var->typ);
    InitItem * item;

    if (errors)
        return;
    if (size == 0)
        size = initWords;
    for (item = initList; item; item = item->next)
        item->where = item->where - start;
    if (off >= 074000) {
        off = moduleDataSize;
        moduleDataSize = moduleDataSize + size;
    }
    cgInit(var, off, size, initList);
} /* emitInitOf */

// Parse one global's '= initializer' into initList and write it out.  A '[index]=' designator opens a new segment; bare items and
// 'value:count' fills accumulate into the current segment.
/* Chars that share words: a record's packed char members or an array member
   that does not begin a word, rows of chars that do not, and arrays of any of
   them.  An initializer, a word an item, cannot say yet where they go. */
bool packsChars(TPtr t)
{
    while (t.p.pk == kindArray) {
        if (isCharBased(t.rep()->base) and byteSize(t.rep()->base) % 6 != 0 and
            t.rep()->base.p.pk == kindArray)
            return true;
        t = t.rep()->base;
    }
    if (t.p.pk != kindStruct)
        return false;
    for (IdentRecPtr f = t.rep()->fields; f; f = f->list()) {
        // A record's own packed chars are placed member by member.
        if (packsChars(f->typ))
            return true;
        if (not f->fpk.pckfield and isCharBased(f->typ) and f->fpk.shift)
            return true;
    }
    return false;
} /* packsChars */

// One item of var's initializer at initPos, start the position of var's
// first word: a string, an address or a constant, with a ':count' fill.  The
// words it took.
// Set while a record's members take their items one by one.
static bool byMember;

static int64_t initItem(IdentRecPtr var, int64_t start)
{
    ExprPtr scratch;
    // Where the words land: the member or element there.  A string into an
    // array of chars has its room, zero where the extent was left out and
    // the initializer says the size; a pointer takes the string itself.
    TPtr dest = typeAtWord(var->typ, initPos - start);
    // Words alone cannot say where a char goes: such a record wants braces.
    if (atWordChars and not byMember)
        error(54); /* errInitPackedChars */
    // A string fills its array of chars, whatever it leaves unsaid.
    int64_t from = initPos, end = 0;
    if (SY == STRINGSY and isCharArray(dest) and dest.rep()->asize)
        end = initPos - atWordRest + typeSize(dest);
    if (SY == STRINGSY and dest.p.pk == kindPtr) {
        // Pooled, under a label of its own, as in an expression.
        ++poolLabs;
        cgString(poolLabs);
        addAddrItem(NULL, poolLabs, 06400000000000000);
        inSymbol();
        return 1;
    }
    if (SY == STRINGSY and strWords != 1) {
        // A string wider than a word is buffered, not in the pool, so its
        // words go into the stream as ordinary items.  A one-word string is
        // a value like any other -- and the only width for which a ':count'
        // fill means anything.
        int64_t count = isCharArray(dest) and dest.rep()->asize ? typeSize(dest) : 0;
        if (count != 0 and count < strWords)
            strWords = count;     // no room for the terminator: drop it
        count = 0;
        while (count != strWords) {
            addInitItem(strBuf[count], 1);
            ++count;
        }
        inSymbol();
        if (initPos < end)
            initPos = end;
        return initPos - from;
    }
    readNext = false;         // SY already at the value's first token
    setup(scratch);
    expression();
    if (dest.p.pk == kindPtr) {
        curExpr = decayArray(curExpr);
        convPtr(dest, curExpr);
    }
    int64_t count = 1;
    if (addrOf(curExpr)) {
        // An address the loader puts in place.
        myrollup(scratch);
        addAddrItem(addrSym, 0, addrRest);
        return 1;
    }
    takeConstFromExpr();
    int64_t v = curVal.ii;
    myrollup(scratch);
    if (SY == COLON) {
        inSymbol();
        if (SY != INTCONST) {
            error(62);            /* errIntegerNeeded */
            count = 0;
        } else {
            count = curToken.ii;
            inSymbol();
        }
    }
    addInitItem(v, count);
    if (initPos < end)
        initPos = end;
    return initPos - from;
} /* initItem */

// The member or element a brace opens at offset pos of an object of type t:
// the first to begin there or after.  Its offset in off.
static TPtr subObject(TPtr t, int64_t pos, int64_t &off)
{
    if (t.p.pk == kindArray and t.p.pad == 0 and typeSize(t.rep()->base) > 0) {
        int64_t size = typeSize(t.rep()->base);
        off = (pos + size - 1) / size * size;
        return t.rep()->base;
    }
    if (t.p.pk == kindStruct) {
        IdentRecPtr at = NULL;
        for (IdentRecPtr f = t.rep()->fields; f; f = f->list())
            if (f->pck.offset >= pos and
                (at == NULL or f->pck.offset < at->pck.offset))
                at = f;
        if (at) {
            off = at->pck.offset;
            return at->typ;
        }
    }
    off = pos;
    return t;
} /* subObject */

static void initNested(IdentRecPtr var, int64_t start, TPtr t, int64_t base);

// The items of a record with packed chars of its own, SY past its '{': an
// item a member, in order, a char or'ed into its share of the word.
static void initMembers(IdentRecPtr var, int64_t start, TPtr t, int64_t base)
{
    IdentRecPtr f = t.rep()->fields;
    while (SY != ENDSY and CH != '\0' and f) {
        initPos = base + f->pck.offset;
        if (f->typ == CharType and f->fpk.pckfield) {
            ExprPtr scratch;
            readNext = false;
            setup(scratch);
            expression();
            takeConstFromExpr();
            int64_t bits = curVal.ii & 0377;
            myrollup(scratch);
            orInitWord(initPos, bits << f->fpk.shift);
        } else if (SY == BEGINSY)
            initNested(var, start, f->typ, initPos);
        else {
            byMember = true;
            initItem(var, start);
            byMember = false;
        }
        f = f->list();
        if (SY != COMMA)
            break;
        inSymbol();
    }
} /* initMembers */

// A braced list for the object of type t at base, SY on its '{': each item
// in turn, a brace a sub-object, which the position then passes.
static void initNested(IdentRecPtr var, int64_t start, TPtr t, int64_t base)
{
    inSymbol();
    if (ownChars(t)) {
        initMembers(var, start, t, base);
        checkSymAndRead(ENDSY);
        return;
    }
    while (SY != ENDSY and CH != '\0') {
        if (SY == BEGINSY) {
            int64_t off;
            TPtr sub = subObject(t, initPos - base, off);
            initPos = base + off;
            initNested(var, start, sub, initPos);
            initPos = base + off + typeSize(sub);
        } else
            initItem(var, start);
        if (SY != COMMA)
            break;
        inSymbol();
    }
    checkSymAndRead(ENDSY);
} /* initNested */

// Parse one global's '= initializer' into initList and write it out.  A
// '[index]=' designator moves the destination; bare items, 'value:count'
// fills and braced sub-objects follow one another.  An unbraced initializer
// is a single scalar (',' separates declarators, not items).
void parseInitializer(IdentRecPtr var) {
    ExprPtr boundary, scratch;
    int64_t start;
    if (packsChars(var->typ))
        error(54); /* errInitPackedChars */
    inSymbol();                       /* consume '=' -> SY at first init token */
    bool braced = SY == BEGINSY;
    if (braced)
        inSymbol();                   /* consume '{' */
    setup(boundary);
    initWords = 0;
    initList = NULL;
    beginInitSeg(var, false);         /* initial segment: var, offset 0 */
    start = initPos;
    myrollup(boundary);
    if (braced and ownChars(var->typ)) {
        initMembers(var, start, var->typ, start);
        initWords = typeSize(var->typ);
    } else for (;;) {
        if (braced and SY == LBRACK) {
            /* '[index]=' designator opens a new segment (parsePostfix's
               expression() consumes the '[' -- it needs readNext=true).
               It moves the destination, so the items no longer count off
               the array from its start and there is nothing to take a
               missing size from. */
            if (var->typ.p.pk == kindArray and var->typ.rep()->asize == 0)
                error(64); /* errIncorrectRangeDefinition */
            setup(scratch);
            readNext = true;
            beginInitSeg(var, true);
            checkSymAndRead(BECOMES);
            myrollup(scratch);
        }
        int64_t count;
        if (braced and SY == BEGINSY) {
            int64_t off;
            TPtr sub = subObject(var->typ, initPos - start, off);
            initPos = start + off;
            initNested(var, start, sub, initPos);
            initPos = start + off + typeSize(sub);
            count = 0;
        } else
            count = initItem(var, start);
        initWords = initWords + count;
        if (initWords < initPos - start)
            initWords = initPos - start;
        /* Only a braced initializer uses ',' to separate items; an unbraced
           scalar ends here so the declarator loop can read the next name. */
        if (braced and SY == COMMA) {
            inSymbol();
            if (SY == ENDSY)
                break;              // a trailing comma, as C allows
            continue;
        }
        break;
    }
    emitInitOf(var, start);
    myrollup(boundary);
    if (braced)
        checkSymAndRead(ENDSY);
    /* the trailing ';' is consumed by the declarator loop */
}

/* One constant expression, with SY already on its first token: parse it, take
   the folded value into ceVal and its type into ceTyp.  The nodes it builds
   live no longer than the expression, so the arena goes back to where it
   stood. */
void constExpr()
{
    ExprPtr boundary;

    setup(boundary);
    ceTyp = voidType;
    ceVal.ii = 1;
    readNext = false;
    expression();
    takeConstFromExpr();
    ceTyp = curExpr->vt.typ;
    ceVal = curVal;
    myrollup(boundary);
} /* constExpr */

/* _Static_assert(e, "text"); -- inSymbol hands it here wherever it is read,
   and gets back the token after it, so every place a declaration may stand
   takes it.  What the parser was in the middle of is put back. */
void staticAssert()
{
    int64_t savedLookup = lookup2;
    bool savedNext = readNext;
    ExprPtr savedExpr = curExpr;
    Word savedVal = ceVal;
    TPtr savedTyp = ceTyp;
    lookup2 = lookupMode = lookUse;
    inSymbol();
    checkSymAndRead(LPAREN);
    constExpr();
    if (ceVal.ii == 0)
        error(15); /* errStaticAssert */
    checkSymAndRead(COMMA);
    if (SY == STRINGSY)
        inSymbol();
    checkSymAndRead(RPAREN);
    lookup2 = lookupMode = savedLookup;
    readNext = savedNext;
    curExpr = savedExpr;
    ceVal = savedVal;
    ceTyp = savedTyp;
    checkSymAndRead(SEMICOLON);
} /* staticAssert */


void returnOp() {
    IdentRecPtr &procName = curRout.procName;
    ExprPtr store = NULL, value = NULL;

    if (not has(statEndSys, SY)) {
        /* return expr: load expr to ACC, then jump */
        if (procName->typ == voidType)
            error(errNeedOtherTypesOfOperands);
        else {
            retSeen = true;
            readNext = false;
            fullExpression();
            if (procName->typ.p.pk == kindPtr)
                curExpr = decayArray(curExpr);
            if (typeCheck(procName->typ, curExpr->vt.typ)) {
                /* OK */
            } else if (castArith(procName->typ, curExpr)) {
                /* int <-> real, converted as C does */
            } else
                error(33); /* errIllegalTypesForAssignment */
            convPtr(procName->typ, curExpr);
            /* A wide result is stored where the caller's pointer says, and
               the pointer is what comes back, as b6cc has it. */
            IdentRecPtr retRec = curRout.retRec;
            if (retRec) {
                ExprPtr ptr = mkExpr(GETVAR, retRec->typ, (ExprPtr)retRec, NULL);
                store = mkExpr(ASSIGNOP, procName->typ,
                               mkExpr(DEREF, procName->typ, ptr, NULL), curExpr);
                curExpr = ptr;
            }
            value = curExpr;
        }
    } else if (procName->typ != voidType)
        error(errNeedOtherTypesOfOperands);
    cgReturn(store, value);
} /* returnOp */

static void standProc(IdentRecPtr routRec)
{ /* standProc */
    int64_t procNo;
    int64_t besmOpcode;

    curVal.ii = routRec->low();
    procNo = curVal.ii;
    if (SY != LPAREN) {
        error(45); /* errNoOpenParenForStandProc */
        return;
    }
    switch (procNo) {
    case 0: { /* besm */
        do {
            expression();
            takeConstFromExpr();
            if (SY == COLON) {
                besmOpcode = curVal.ii;
                inSymbol();
                /* An lvalue supplies its address through STORE's final
                   ATX; any other expression is formed normally through
                   LOAD. */
                readNext = false;
                expression();
                cgBesmOp(besmOpcode, curExpr,
                         has(lvalOpSet, curExpr->op) and not isRegName(curExpr));
            } else
                cgBesmWord(curVal.ii);
        } while (SY == COMMA);
        cgEndBesm();
    } break;
    }
    checkSymAndRead(RPAREN);
} /* standProc */

void Statement()
{
    ExprPtr boundary;
    IdClass idCls;
    int64_t startLine;
    int64_t labIdx;
    bool isNew;
    CgFrame f;
    IdentRecPtr routRec;

    if (SY == SEMICOLON) {
        inSymbol();
        return; /* empty statement */
    }
    // The frame words a statement takes for the results of its calls are
    // given back when it ends.
    setup(boundary);
    cgStmt(f);
    bailOut = false;
    startLine = lineCnt;
    {
        try {
            /* A switch label binds to the switch being parsed, wherever it
               is written: the label list belongs to programme, not to
               caseStatement, so a label in a nested block, in an arm of an
               if, or in a loop body -- which is how Duff's device interleaves
               them with a do-while -- reaches it from here.  Several may
               stand in front of one statement, and the statement they label
               is then the one this same call goes on to parse. */
            while (switchDepth
                   and (SY == CASESY or SY == DEFAULTSY)) {
                const int64_t caseWords = sizeof(CaseChain) / sizeof(int64_t);

                if (SY == DEFAULTSY) {
                    if (curSwitch.otherSeen)
                        error(73); /* errCaseLabelsIdentical */
                    inSymbol();
                    curSwitch.otherSeen = true;
                    cgDefault();
                } else {
                    /* expression() reads a token first, so it consumes the
                       CASESY itself, the way the arm loop that used to stand
                       here did. */
                    expression();
                    takeConstFromExpr();
                    itemvalue = curVal;
                    itemtype = curExpr->vt.typ;
                    if (itemtype.rep()) {
                        if (curSwitch.firstType.rep() == NULL) {
                            curSwitch.firstType = itemtype;
                        } else {
                            if (not typeCheck(itemtype, curSwitch.firstType))
                                error(errConstOfOtherTypeNeeded);
                        }
                        /* Clause records outlive the statement the label sits
                           in, so they cannot come from the arena: every
                           statement rolls that back on the way out.  talloc
                           takes them from the top of the heap, where nothing
                           rolls back, and caseStatement gives the whole
                           switch's worth back at once.  These are the
                           parser's, for the check; cgCase keeps its own, with
                           the offsets. */
                        cgCase(itemvalue);
                        {
                            clause = reinterpret_cast<CaseChainPtr>(
                                heap + talloc(caseWords));
                            clause->value = itemvalue;
                            curClause = curSwitch.allClauses;
                            while (curClause) {
                                if (itemvalue == curClause->value) {
                                    error(73); /* errCaseLabelsIdentical */
                                    break;
                                } else if (rawIntToI64(itemvalue) <
                                           rawIntToI64(curClause->value)) {
                                    break;
                                } else {
                                    chain = curClause;
                                    curClause = curClause->next;
                                }
                            }
                            if (curClause == curSwitch.allClauses) {
                                clause->next = curSwitch.allClauses;
                                curSwitch.allClauses = clause;
                            } else {
                                clause->next = curClause;
                                chain->next = clause;
                            }
                        }
                    }
                }
                checkSymAndRead(COLON);
            }
            if (SY == IDENT) {
                /* CH is already the first character after the identifier.
                   Advance over blanks directly, leaving the identifier token
                   and its symbol lookup untouched unless the next character
                   is a label colon. */
                while (skipSp()) ;
                if (CH == ':') {
                    labIdx = labCheckAndDefine(true, isNew);
                    cgLabel(labIdx, isNew);
                    nextCH();
                    inSymbol();
                }
            }
/*(ident)*/
            if (SY == IDENT) {
                if (hashTravPtr) {
                    idCls = (IdClass)hashTravPtr->pck.cl;
                    if (idCls == ROUTINEID) {
                        routRec = hashTravPtr;
                        if (routRec->pck.offset == 0) {
                            /* System procedure (BESM): special syntax,
                               handled directly. */
                            inSymbol();
                            standProc(routRec);
                            checkSymAndRead(SEMICOLON);
                            goto exit_ident;
                        }
                        if (routRec->typ == voidType) {
                            /* User procedure call (void return): not a valid
                               expression in factor(), so dispatch directly to
                               parseCallArgs. */
                            inSymbol();
                            parseCallArgs(routRec, NULL);
                            cgExpr(curExpr);
                            checkSymAndRead(SEMICOLON);
                            goto exit_ident;
                        }
                    }
                    /* VARID / FIELDID, or ROUTINEID with non-NIL
                       typ (function call): assignment, function call, or other
                       expression used as a statement.  readNext := false keeps
                       the current SY (the leading IDENT) for expression(). */
                    readNext = false;
                    fullExpression();
                    cgExpr(curExpr);
                    checkSymAndRead(SEMICOLON);
                } else {
                    error(errNotDefined);
                    inSymbol();
                    throw 8888;
                }
            } else if (has((Bits(EXPROP,LPAREN,INTCONST,REALCONST) |
                        Bits(CHARCONST,STRINGSY,LBRACK)), SY)) {
                /* Generic expression statement: '++x;', '(x = 1);', etc. */
                readNext = false;
                fullExpression();
                cgExpr(curExpr);
                checkSymAndRead(SEMICOLON);
            } else if (SY == BEGINSY) {
                // A block may open with 'register TYPE *p = expr;'
                // declarations; the registers they pin, and the names
                // themselves, last only as far as the closing brace, exactly
                // as a `with`'s do.
                IdentRecPtr blockDecls = NULL, nextDecl, unlinked;
                int64_t savedSize = curRout.localSize, savedPins = blockPins;
                int64_t savedTop = curRout.frontTop;
                IdentRecPtr bound = NULL;
                cgBlock(f);
              L_rep:
                inSymbol();
                registerDecls(blockDecls, f);
                if (has(Bits(TYPESY, LSBSY, STRUCTSY, UNIONSY) |
                        Bits(ENUMSY, EXTERNSY, STATICSY), SY)) {
                    // The block's own variables, in frame words above the
                    // parser's and above any a pin of the routine or of an
                    // open block may have taken, which pass 2 is told of;
                    // their names go at the closing brace.  The parser's own
                    // count: compiled in one pass, localSize is pass 2's too.
                    curRout.localSize = curRout.frontTop + blockPins;
                    for (IdentRecPtr r = curRout.regFormals; r; r = r->list())
                        ++curRout.localSize;
                    setup(bound);
                    inBlock = true;
                    declRun();
                    inBlock = false;
                    curRout.frontTop = curRout.localSize;
                    cgLocals(curRout.localSize);
                    doInits();
                }
              L_skip:
                while (SY != ENDSY and CH)
                    Statement();
                if (SY != ENDSY) {
                    stmtName = " BEGIN";
                    requiredSymErr(SEMICOLON);
                    reportStmtType(startLine);
                    skip(bigSkipSet);
                    if (has(statBegSys, SY))
                        goto L_skip;
                    if (SY != SEMICOLON)
                        goto L_exit_begin;
                    goto L_rep;
                }
              L_exit_begin:
                cgEndBlock(f, blockDecls != NULL);
                while (blockDecls) {
                    nextDecl = blockDecls->list();
                    unlinked = NULL;
                    hash(unlinked, blockDecls);
                    blockDecls = nextDecl;
                }
                if (bound) {
                    IdentRecPtr outer = curRout.scopeBound;
                    curRout.scopeBound = bound;
                    exitScope(symHash);
                    exitScope(fieldHash);
                    curRout.scopeBound = outer;
                }
                curRout.localSize = savedSize;
                curRout.frontTop = savedTop;
                blockPins = savedPins;
                {
                }
                // The token after the brace is read with the block's names
                // gone.
                if (SY == ENDSY)
                    inSymbol();
            } else if (SY == GOTOSY) {
                inSymbol();
                if (SY != IDENT) {
                    requiredSymErr(IDENT);
                    throw 8888;
                }
                labIdx = labCheckAndDefine(false, isNew);
                cgGoto(labIdx, isNew);
                inSymbol();
            } else if (SY == IFSY) {
                ifWhileStatement(f, 0);
                if (SY == ELSESY) {
                    cgElse(f);
                    inSymbol();
                    Statement();
                    cgEndIf(f, true);
                } else
                    cgEndIf(f, false);
            } else if (SY == WHILESY) {
                cgWhile(f);
                ifWhileStatement(f, 1);
                cgEndWhile(f);
            } else if (SY == BREAKSY or SY == CONTSY) {
                structBranch();
                inSymbol();
                checkSymAndRead(SEMICOLON);
            } else if (SY == RETURNSY) {
                inSymbol();
                returnOp();
                checkSymAndRead(SEMICOLON);
            } else if (SY == DOSY) {
                cgDo(f);
                inSymbol();
                ++loopDepth;
                Statement();
                --loopDepth;
                cgDoBody();
                if (SY != WHILESY) {
                    requiredSymErr(WHILESY);
                    stmtName = "  DO  ";
                    reportStmtType(startLine);
                    throw 8888;
                }
                parentExpression();
                // The same set ifWhileStatement and bldCondOp take: NOTOP
                // only flips the polarity of the list BRANCH is about to
                // read, so whatever one can branch on the other can too.
                if (curExpr->vt.typ.p.pk > (uint64_t)kindPtr) {
                    error(errBooleanNeeded);
                    cgDoCond(f, NULL);
                } else
                    cgDoCond(f, mkExpr(NOTOP, BooleanType, condVal(curExpr),
                                       NULL));
            } else if (SY == FORSY) {
                forStatement();
            } else if (SY == SWITCHSY) {
                caseStatement(startLine);
            } else if (SY == CASESY or SY == DEFAULTSY) {
                /* A switch label with no switch around it -- one inside a
                   switch is taken by the loop above, before this dispatch.
                   The whole label has to go, colon included: dropping the
                   keyword alone would leave the constant and the colon for
                   the enclosing loop to spin on instead.  The statement the
                   label was attached to still parses. */
                errAndSkip(errBadSymbol, Bits(COLON, SEMICOLON, ENDSY, NOSY));
                if (SY == COLON)
                    inSymbol();
            } else if (SY != ENDSY and SY != SEMICOLON) {
                /* Nothing that starts a statement: a declaration keyword
                   leaked from a malformed routine header, or a stray token --
                   an else without an if among them, which skipping to a
                   statement's end would never get past.  Report and consume
                   it so the enclosing 'while (SY != ENDSY) Statement()' loops
                   make progress; only a brace or a semicolon is theirs, a
                   label's empty statement among them. */
                error(errBadSymbol);
                inSymbol();
            }
          exit_ident:;
        } catch (int foo) {
            if (foo != 8888) throw;
            skip(skipToSet | statEndSys);
        }
      L_cleanup:
        myrollup(boundary);
        if (bailOut) {
            bailOut = false;
            skip(skipToSet | statEndSys); /* goto 8888 */
            goto L_cleanup;
        }
    }
    cgEndStmt(f);
    /* 20766 */
} /* Statement */

// An array size is a const-expression.  It is evaluated by constExpr,
// which parses one expression, const-folds it and leaves the value in ceVal /
// its type in ceTyp.
// Forward-declared far above (near parseTypeRef).
// SY is on the '[' that opens the size; parseArrSz reads past it itself.  A
// size is a constant expression, so it names ordinary identifiers -- a const,
// an enumerator, a type for sizeof -- and never a record field: the lookup
// goes to lookUse for the whole expression and back to the caller's afterwards,
// which is what lets a size inside a record body reach them at all.  lookup2
// must move with lookupMode, since every inSymbol() resets lookupMode from it.
void parseArrSz(int64_t & asize)
{

    int64_t savedLookup = lookup2;
    lookup2 = lookupMode = lookUse;
    inSymbol();
    if (noExtentOk and SY == RBRACK) {
        /* 'int q[]': zero marks the missing extent.  A parameter discards
           the array type for a pointer, and a variable takes its size from
           the initializer that has to follow. */
        asize = 0;
    } else {
        constExpr();
        if (ceTyp.rep() and ceTyp.p.pk == kindScalar and SY == RBRACK) {
            asize = ceVal.ii;
        } else {
            error(64); /* errIncorrectRangeDefinition */
            asize = 1;
        }
    }
    lookup2 = lookupMode = savedLookup;
} /* parseArrSz */

void parseConstDeclValue(TPtr declared, TPtr &typ, Word &value)
{
    if (SY == STRINGSY) {
        bool wasText = strIsText;      // parseLiteral may relex; read first
        parseLiteral(typ, value, true);
        if (wasText ? not isTextArray(declared) : not isCharArray(declared)) {
            error(33); /* errIllegalTypesForAssignment */
        } else {
            if (declared.rep()->asize == 0) {
                int64_t extent;
                if (declared.p.pad)
                    extent = strWords * declared.rep()->perword;
                else
                    extent = strWords / typeSize(declared.rep()->base);
                declared = makeArrayType(extent, declared.rep()->base);
            }
            int64_t capacity = typeSize(declared);
            if (capacity > strWords)
                error(33); /* no constant-pool padding */
            else if (capacity == 1)
                value.ii = strBuf[0];
        }
        typ = declared;
        inSymbol();
        return;
    }
    if (declared.p.pk == kindArray and declared.rep()->asize == 0) {
        error(64); /* errIncorrectRangeDefinition */
        declared = makeArrayType(1, declared.rep()->base);
    }
    ExprPtr boundary;
    setup(boundary);
    readNext = false;
    expression();
    if (not typeCheck(declared, curExpr->vt.typ) and
        not castArith(declared, curExpr))
        error(33); /* errIllegalTypesForAssignment */
    takeConstFromExpr();
    typ = declared;
    value = curVal;
    myrollup(boundary);
} /* parseConstDeclValue */

// Flush the routine in objBuffer.  fixup() has resolved every forward chain by
// now, so the text is formatted from finished binary halves.
void outputObjFile()
{
    padToLeft();
    int64_t nwords = (objHalfIdx >> 1) - 1;
    asmRtnEnd = moduleOffset;
    asmRtnStart = moduleOffset - nwords;
    if (asmOut and nwords > 0) {
        fprintf(asmOut, ".L%lo:\n", (unsigned long)asmRtnStart);
    }
    for (int64_t idx = 1; idx <= nwords; ++idx) {
        printAsmWord(objBuffer[idx]);
    }
    prevOpcode = -1;
    clearLits();
}



/* An automatic variable's initializer is an assignment, made after the
   entry and in the order written (doInits).  One of more than a word --
   an array, a structure -- is not done. */
static void localInit(IdentRecPtr var)
{
    TPtr t = var->typ;
    if (typeSize(t) != 1) {
        error(errVarTooComplex);
        parseInitializer(var);
        return;
    }
    inSymbol();
    readNext = false;
    expression();
    ExprPtr e = curExpr;
    if (t.p.pk == kindPtr)
        e = decayArray(e);
    if (not typeCheck(t, e->vt.typ) and not castArith(t, e) and
        not (isCharPtr(t) and isCharPtr(e->vt.typ)))
        error(33); /* errIllegalTypesForAssignment */
    convPtr(t, e);
    e = mkExpr(ASSIGNOP, t, mkExpr(GETVAR, t, (ExprPtr)var, NULL), e);
    curRout.inits = mkExpr(NOOP, t, curRout.inits, e);
} /* localInit */

/* The initialized locals' assignments, one statement each. */
void doInits()
{
    ExprPtr ordered = NULL, next;
    for (ExprPtr l = curRout.inits; l; l = next) {
        next = l->expr1;
        l->expr1 = ordered;
        ordered = l;
    }
    for (ExprPtr l = ordered; l; l = l->expr1) {
        CgFrame f{};
        cgStmt(f);
        cgExpr(l->expr2);
        cgEndStmt(f);
    }
    curRout.inits = NULL;
} /* doInits */

void defineRoutine(bool bodyBlock = false)
{
    IdentRecPtr mainRec = NULL;   /* only read when hasMain says it was found */
    bool hasMain = false;
    SigPtr mainSig = NULL;
    IdentRecPtr &procName = curRout.procName;

    needsFrame = has(procName->flags(), 22) or has(procName->flags(), 23);
    if (curProcNesting == 1) {
        // Nothing is generated at level 1: crt0 calls main().
        bucket = bucketOf(toText("main"));
        mainRec = symHash[bucket];
        while (mainRec and mainRec->id != toText("main"))
            mainRec = mainRec->next();
        hasMain = mainRec != NULL and mainRec->pck.cl == ROUTINEID
                  and mainRec->pck.offset != 0;
        if (hasMain) {
            // main must be declared as in C: main(int argc, char **argv).
            mainSig = mainRec->sig();
            if (mainSig == NULL)
                ;
            else if (mainSig->next == NULL or mainSig->next->next != NULL)
                error(errNoCommaOrParenOrTooFewArgs);
            else if (not isIntTyp(mainSig->ptyp) or
                     mainSig->next->ptyp != getPtrType(charPtrType))
                error(40); /*errIncompatibleArgumentTypes*/
        }
    }
    lookup2 = lookUse;
    curRout.frontTop = curRout.localSize;
    cgRoutine();
    doInits();
    if (not bodyBlock and SY != BEGINSY and CH)
        requiredSymErr(BEGINSY);
    if (bodyBlock) {
        while (SY != ENDSY and CH)
            Statement();
        if (SY != ENDSY)
            requiredSymErr(ENDSY);
        else
            inSymbol();
    } else if (curProcNesting == 1) {
        // The level 1 block is not written, it is generated, and MAIN was
        // looked up above.  Anything left over here -- an explicit block above
        // all -- is a bad symbol where a declaration was expected.
        if (CH or SY != NOSY) {
            error(errBadSymbol);
            skipToEnd();
        }
        return;
    } else if (CH) {
        do {
            Statement();
            done = has(blockBegSys, SY) or (SY == TYPESY) or (CH == 0);
            if (not done)
                errAndSkip(errBadSymbol, skipToSet);
        } while (not done);
    }
    cgEndRoutine(needsFrame);
} /* defineRoutine */

/* The type and the number regSysProc gives the next routine it registers. */
static int64_t sysProcNum;
static TPtr temptype;

static void regSysProc(int64_t procId)
{
    curIdRec = besm6_alloc_record<IdentRec>(
        offsetof(IdentRec, szSys));
    // curIdRec@ := [procId, 0, , temptype, ROUTINEID, sysProcNum];
    curIdRec->id = procId;
    curIdRec->pck.offset = 0;
    curIdRec->typ = temptype;
    curIdRec->pck.cl = ROUTINEID;
    curIdRec->procno() = sysProcNum;
    addToHashTab(curIdRec);
    sysProcNum = sysProcNum + 1;
} /* registerSysProc */

// The types and routines every source starts with.
static void initBuiltins()
{
    BooleanType.setRep(
        besm6_alloc_record<Types>(offsetof(Types, szScalar)));
    BooleanType.rep()->numen = 2;
    BooleanType.rep()->start = -1;
    BooleanType.rep()->enums = NULL;
    BooleanType.p.psize = 1;
    BooleanType.p.bits = 1;
    BooleanType.p.pk = kindScalar;

    IntegerType.setRep(
        besm6_alloc_record<Types>(offsetof(Types, szScalar)));
    IntegerType.rep()->numen = 100000;
    IntegerType.rep()->start = -1;
    IntegerType.rep()->enums = NULL;
    IntegerType.p.psize = 1;
    IntegerType.p.bits = 48;
    IntegerType.p.pk = kindScalar;

    UnsignedType.setRep(
        besm6_alloc_record<Types>(offsetof(Types, szScalar)));
    UnsignedType.rep()->numen = 100000;
    UnsignedType.rep()->start = -1;
    UnsignedType.rep()->enums = NULL;
    UnsignedType.p.psize = 1;
    UnsignedType.p.bits = 48;
    UnsignedType.p.pk = kindScalar;

    CharType.setRep(
        besm6_alloc_record<Types>(offsetof(Types, szScalar)));
    CharType.rep()->numen = 256;
    CharType.rep()->start = -1;
    CharType.rep()->enums = NULL;
    CharType.p.psize = 1;
    CharType.p.bits = 8;
    CharType.p.pk = kindScalar;

    /* kindReal and kindVoid carry no payload: no descriptor record. */
    RealType.setRep(NULL);
    RealType.p.psize = 1;
    RealType.p.bits = 48;
    RealType.p.pk = kindReal;

    voidType.setRep(NULL);
    voidType.p.psize = 1;      // sizeof(void) is 1, as in GNU C
    voidType.p.bits = 48;
    voidType.p.pk = kindVoid;

    voidPtr.setRep(besm6_alloc_record<Types>(offsetof(Types, szPtr)));
    voidPtr.rep()->base = voidType;
    voidPtr.p.psize = 1;
    voidPtr.p.bits = 48;
    voidPtr.p.pk = kindPtr;


    charPtrType = getPtrType(CharType);

    flatMemType.setRep(
        besm6_alloc_record<Types>(offsetof(Types, szArray)));
    flatMemType.rep()->base = CharType;
    flatMemType.rep()->perword = 6;
    flatMemType.rep()->asize = 32768 * 6;
    flatMemType.p.psize = 32767;
    flatMemType.p.bits = 48;
    flatMemType.p.pad = 8;
    flatMemType.p.pk = kindArray;

    flatMemVar = besm6_alloc_record<IdentRec>(
        offsetof(IdentRec, szIdent));
    flatMemVar->id = 0;
    flatMemVar->pck.offset = 0;
    flatMemVar->typ = flatMemType;
    flatMemVar->pck.cl = VARID;
    flatMemVar->list() = NULL;
    flatMemVar->value() = 0;

    // The predefined type names are reserved words carrying their type,
    // not identifiers: they cannot be shadowed, and they are recognized
    // in every lookup mode.  '_' shares the code of '*', cf. "**PACKED".
    SY = TYPESY;
    // This machine has one integer, so every C spelling of one names it.
    symType = IntegerType;  regResWord(toText("int"));
                            regResWord(toText("short"));
                            regResWord(toText("long"));
    // short and long say nothing about signedness; unsigned does.
    symType = UnsignedType; regResWord(toText("unsigned"));
    symType = CharType;     regResWord(toText("char"));
    symType = RealType;     regResWord(toText("float"));
                            regResWord(toText("double"));
    symType = voidType;     regResWord(toText("void"));

    curIdRec = besm6_alloc_record<IdentRec>(
        offsetof(IdentRec, szIdent));
    curIdRec->pck.offset = 0;
    curIdRec->typ = IntegerType;
    curIdRec->pck.cl = VARID;
    curIdRec->list() = NULL;
    curIdRec->value() = 7;

    uVarPtr = reinterpret_cast<ExprPtr>(
        besm6_alloc_record<IdentRec>(sizeof(IdentRec)));
    uVarPtr->vt.typ = IntegerType;
    uVarPtr->op = GETVAR;
    uVarPtr->id1 = curIdRec;

    uProcPtr = besm6_alloc_record<IdentRec>(
        offsetof(IdentRec, szRoutine));
    uProcPtr->pck.cl = ROUTINEID;
    uProcPtr->typ.setRep(NULL);
    uProcPtr->list() = NULL;
    uProcPtr->setSig(NULL);
    uProcPtr->setPreDef(NULL);
    uProcPtr->r1.pos = 0;

    temptype.setRep(NULL);
    sysProcNum = 0;
    regSysProc(toText("besm"));
    sysProcNum = 0;
    temptype = RealType;
    regSysProc(toText("abs"));
    temptype = IntegerType;
    regSysProc(toText("sizeof"));
    regSysProc(toText("offsetof"));
    temptype = voidPtr;
    regSysProc(toText("malloc"));
    temptype = IntegerType;
} /* initBuiltins */

void initScalars()
{
    Word savedIdent;
    int64_t topSize;
    IdentRecPtr programObj;

    initBuiltins();
    // The first token of the source is read here, not by the caller: sources
    // usually open with a type keyword (int, void), so the predefined type
    // names must already be registered.  lookupMode is still lookUse.
    inSymbol();

    programObj = besm6_alloc_record<IdentRec>(
        offsetof(IdentRec, szRoutine));
    programObj->pck.cl = ROUTINEID;
    programObj->id = toText("pascompl");
    programObj->r1.pos = 0;
    cgModule();
    programObj->setSig(NULL);
    programObj->flags() = int64_t();
    lookupMode = lookDef;
    externFileList = NULL;

    lookupMode = lookUse;
    topSize = 1;        // not 0, which is what brought us here
    moduleDataSize = 0;
    do {
        programme(topSize, programObj, false);
    } while (CH);
    readToPos80();
} /* initScalars */

// C-style 'individual' form: each comma-separated parameter carries its
// own full type-spec ('int a, int *p, char c'), unlike the grouped form
// variables/typedefs/fields use. No ROUTINEID (procedure-valued
// parameter) support -- unexercised by the test corpus; revisit with a
// concrete failing case if one ever turns up.
// matchTo == NULL builds the argument list from scratch, for a routine's
// first declaration.  A non-NULL matchTo walks the records an earlier
// declaration built (terminated by curIdRec, per the argList convention, so
// an empty list arrives as curIdRec itself) while this definition restates
// the list.  Those records are reused, keeping their offsets, the routine's
// multi-word flag and the saved level; the types are checked and the names
// this definition gives are installed.
// A parameter list is read once, into the routine's signature -- the record
// that outlives the body.  The formals' own identrecs are not made here:
// makeFormals does that after the caller has taken the scope mark, so the
// rollback that ends the body takes them with it.  A declaration without a
// body therefore builds no identrecs at all.
struct FormalName {
    int64_t name, bucket;
    bool reg;                   // said `register'
};
FormalName formalNames[MAXFORMALS];
int64_t formalCnt;

static bool sameType(TPtr a, TPtr b);

void parseParameters(SigPtr matchTo)
{
    SigPtr newSig, lastSig;
    bool noComma, matching, sawEllips;
    int64_t ii;

    formalCnt = 0;
    lastSig = NULL;
    sawEllips = false;
    matching = matchTo != NULL;
    // lookup2 (not just lookupMode) must carry lookDef through
    // parseTypeRef's own internal inSymbol() calls -- see the identical
    // note on TYPEDEFSY/parseRecordDecl.
    lookup2 = lookupMode = lookDef;
    inSymbol();
    voidList();
    if (SY == RPAREN) {
        if (matching)
            error(errNoCommaOrParenOrTooFewArgs);
        inSymbol();
        lookup2 = lookupMode = lookUse;
        return;
    }
    do {
        if (SY == ELLIPSIS) {
            // The tail marker.  It claims one argument slot -- the pointer
            // the caller leaves there, which the body reaches as
            // *(&lastparam + 1) -- so it needs a parameter in front of it,
            // and it takes no name: makeFormals pairs names with the first
            // formalCnt signature nodes and so never reaches this one.
            // Breaking out leaves checkSymAndRead(RPAREN) to insist it was
            // written last.
            if (formalCnt == 0)
                error(errBadSymbol);
            sawEllips = true;
            if (matching) {
                if (not has(curIdRec->flags(), 23))
                    error(40); /* errIncompatibleArgumentTypes */
                matchTo = matchTo == NULL ? NULL : matchTo->next;
            } else {
                newSig = mkEllipsisSig(formalWords);
                if (lastSig == NULL)
                    curIdRec->setSig(newSig);
                else
                    lastSig->next = newSig;
                curIdRec->flags() = curIdRec->flags() | Bits(23);
            }
            inSymbol();
            break;
        }
        // Not a keyword: `int register' names a parameter.
        bool isReg = SY == IDENT and curIdent == toText("register");
        if (isReg)
            inSymbol();
        TPtr paramType{};
        paramType = parseTypeRef(skipToSet | Bits(IDENT, RPAREN, COMMA));
        // Set only here, and only once parseTypeRef is done, so that a
        // struct spelled out in the parameter's own type-spec still holds
        // its fields to the usual "every declarator is named" rule.
        nameOptional = true;
        noExtentOk = true;
        // A forward struct's stand-in is already the pointer, as for a
        // variable: without the flag its `*' would make a second one.
        Declarator d = parseOneDeclarator(paramType, isForwardRef);
        nameOptional = false;
        noExtentOk = false;
        /* An array parameter is a pointer to its element, as in C.  The
           actual is the array's address either way, so the call site does
           not move; what goes is the run of argument slots a formal wider
           than a word claims.  A struct parameter keeps them: C passes
           structs by value, and here that is literal. */
        if (d.type.p.pk == kindArray)
            d.type = getPtrType(d.type.rep()->base);
        if (not isWordPtr(d.type))
            isReg = false;  // register: dropped
        if (matching) {
            if (matchTo == NULL)
                error(errTooManyArguments);
            else {
                // The same type, not merely a compatible one: typeCheck
                // would let a 'char' definition complete an 'int'
                // declaration.  Structurally, since a pointer to a routine
                // is made afresh each time it is written.
                if (not sameType(matchTo->ptyp, d.type))
                    error(40); /* errIncompatibleArgumentTypes */
                matchTo = matchTo->next;
            }
        } else {
            newSig = new SigRec;
            newSig->s1.pclass = VARID;
            newSig->ptyp = d.type;
            newSig->s1.poffset = formalWords;
            newSig->next = NULL;
            if (lastSig == NULL)
                curIdRec->setSig(newSig);
            else
                lastSig->next = newSig;
            lastSig = newSig;
            // A formal claims one argument slot per word, so a struct's own
            // words are the ones the caller pushes.
            formalWords = formalWords + typeSize(d.type);
        }
        // The name is remembered, not registered: with no identrec yet there
        // is nothing to hash, so a repeated formal is caught against the
        // names already collected rather than by lookDef.
        if (formalCnt == MAXFORMALS)
            error(errTooManyArguments);
        else {
            if (d.name) {
                if (d.wasDefined)
                    error(errIdentAlreadyDefined);
                for (ii = 0; ii < formalCnt; ++ii)
                    if (formalNames[ii].name == d.name)
                        error(errIdentAlreadyDefined);
            }
            formalNames[formalCnt].name = d.name;
            formalNames[formalCnt].bucket = d.bucket;
            formalNames[formalCnt].reg = isReg;
            formalCnt = formalCnt + 1;
        }
        noComma = (SY != COMMA);
        if (not noComma) {
            lookupMode = lookDef;
            inSymbol();
        }
    } while (!noComma);
    if (not matching) {
        /* The arguments stand just below the seven words the entry saves, at
           fixed offsets from the locals -- unless they vary in number: then
           they are where r6 points, the first at 0, as in C. */
        ii = argWords(curIdRec->sig()) +
             (typeSize(typedRetType) > 1 ? 1 : 0);
        formalWords = 0;
        if (not has(curIdRec->flags(), 23)) {
            ii = -7 - (isMain(curIdRec) ? 3 : ii);
            for (newSig = curIdRec->sig(); newSig; newSig = newSig->next)
                newSig->s1.poffset += ii;
        }
    }
    /* 22276 */
    if (matching) {
        // The declaration settled the frame layout and recorded it in the
        // signature, so nothing here may move it.  The ellipsis is part of
        // that: a definition may neither drop the one its declaration
        // carried nor add one it did not.
        if (matchTo)
            error(errNoCommaOrParenOrTooFewArgs);
        if (has(curIdRec->flags(), 23) != sawEllips)
            error(40); /* errIncompatibleArgumentTypes */
    }
    /* 22322 */
    checkSymAndRead (RPAREN);
    lookup2 = lookupMode = lookUse;
} /* parseParameters */

// Lifting MAXFORMALS.  The bound exists only because a formal's name has to
// survive from parseParameters, which reads it, to makeFormals, which runs
// after the scope mark -- and nothing allocated in between can be anything
// but permanent.  Carrying the name in the signature removes the need for a
// scratch array at all.  In full:
//
//   struct SigRec : public BESM6Obj {
//       union { ... } s1;
//       TPtr ptyp;
//       int64_t pname;            // <-- added, SigRec goes 3 words to 4
//       SigPtr next;
//   };
//
// In parseParameters, store the name where the offset already goes, and
// check for a repeated formal against the chain instead of the array:
//
//       newSig->s1.poffset = formalWords;
//       newSig->pname = d.name;
//   ...
//       if (d.name != 0) {
//           if (d.wasDefined)
//               error(errIdentAlreadyDefined);
//           for (SigPtr dup = curIdRec->sig(); dup != NULL; dup = dup->next)
//               if (dup != newSig and dup->pname == d.name)
//                   error(errIdentAlreadyDefined);
//       }
//
// and the formalNames/formalCnt bookkeeping goes away with the MAXFORMALS
// test that guards it.  makeFormals then walks the signature alone -- no
// index, no count -- and lets addToHashTab work the bucket out:
//
//   void makeFormals() {
//       IdentRecPtr np;
//       SigPtr curSig;
//       IdentRecPtr &curIdRec = curIdRec;
//
//       for (curSig = curIdRec->sig(); curSig != NULL; curSig = curSig->next) {
//           np = besm6_alloc_record<IdentRec>(offsetof(IdentRec, szIdent));
//           np->id = curSig->pname;
//           np->pck.offset = curFrameRegTemplate;
//           np->pck.cl = (IdClass)curSig->s1.pclass;
//           np->typ = curSig->ptyp;
//           np->list() = NULL;
//           np->value() = curSig->s1.poffset;
//           if (np->id != 0)
//               addToHashTab(np);
//       }
//   } /* makeFormals */
//
// work.p2c mirrors it, with pname a plain int beside ptyp.  Cost: one word
// per formal that never goes away, against a bound nothing has hit.

// The formals themselves, made once the caller has taken the scope mark so
// that myrollup reclaims them with the body.  Names come from the list just
// read, everything else from the signature, which is the record of record.
void makeFormals()
{
    IdentRecPtr np, regRec;
    SigPtr curSig;
    int64_t ii;

    regFormals = NULL;
    curSig = curIdRec->sig();
    for (ii = 0; ii < formalCnt and curSig != NULL; ++ii) {
        np = besm6_alloc_record<IdentRec>(offsetof(IdentRec, szIdent));
        np->id = formalNames[ii].name;
        np->pck.offset = curFrameRegTemplate;
        np->pck.cl = (IdClass)curSig->s1.pclass;
        np->typ = curSig->ptyp;
        // Nothing chains the formals: the signature is the list.
        np->list() = NULL;
        np->value() = curSig->s1.poffset;
        if (has(curIdRec->flags(), 23))
            np->value() = np->value() + VARFORMAL;
        // An unnamed parameter takes its argument slot like any other.  It
        // never enters the symbol table, so the body has no way to name it.
        // besm6_alloc_record zero-fills and nidx == 0 reads back as NULL, so
        // the link stays unset.
        /* A register formal's name is a register pointer, pinned from the
           formal once the entry is out (pinFormals); until then its value is
           the formal. */
        if (np->id and formalNames[ii].reg) {
            regRec = besm6_alloc_record<IdentRec>(offsetof(IdentRec, szIdent));
            regRec->id = np->id;
            regRec->pck.offset = curFrameRegTemplate;
            regRec->pck.cl = REGID;
            regRec->typ = np->typ;
            regRec->value() = reinterpret_cast<int64_t>(np);
            regRec->list() = regFormals;
            regFormals = regRec;
            np = regRec;
        }
        if (np->id) {
            np->pck.nidx = ord(symHash[formalNames[ii].bucket]);
            symHash[formalNames[ii].bucket] = np;
        }
        curSig = curSig->next;
    }
    /* The pointer to a wide result: the first word passed, ahead of the
       formals, and named by nothing but returnOp, through retRec. */
    sretRec = NULL;
    if (typeSize(curIdRec->typ) > 1) {
        sretRec = besm6_alloc_record<IdentRec>(offsetof(IdentRec, szIdent));
        sretRec->pck.offset = curFrameRegTemplate;
        sretRec->pck.cl = VARID;
        sretRec->typ = getPtrType(curIdRec->typ);
        sretRec->value() = has(curIdRec->flags(), 23) ? VARFORMAL :
                           -8 - argWords(curIdRec->sig());
    }
} /* makeFormals */

/* A file-scope variable declared again, as C allows: prev, the record this
   scope has, if it is a variable of an agreeing type that the declaration may
   name again -- extern once more, without an initializer, or the definition
   of one declared extern. */
/* The same type, spelled twice: an array's length may be left out of one. */
static bool sameType(TPtr a, TPtr b)
{
    if (a.p.pk != b.p.pk)
        return false;
    if (a.p.pk == kindArray)
        return (a.rep()->asize == b.rep()->asize or a.rep()->asize == 0 or
                b.rep()->asize == 0) and a.p.pad == b.p.pad and
               sameType(a.rep()->base, b.rep()->base);
    // A compact pointer carries its base's size and bits, a heap one (a
    // forward tag's stand-in) its own: only the bases compare.
    if (a.p.pk == kindPtr)
        return sameType(ptrBase(a), ptrBase(b));
    if (a.p.psize != b.p.psize or a.p.bits != b.p.bits)
        return false;
    // A routine's type is made afresh wherever it is written: the result and
    // the parameters say whether two agree.
    if (a.p.pk == kindRoutine)
        return typeCheck(a, b);
    return a.p.pk == kindReal or a.p.pk == kindVoid or a.rep() == b.rep();
} /* sameType */

static IdentRecPtr sameVar(IdentRecPtr prev, TPtr t, bool ext)
{
    if (prev == NULL or prev->pck.cl != VARID)
        return NULL;
    if (ext ? SY == BECOMES : prev->value() < 074000)
        return NULL;
    return sameType(prev->typ, t) ? prev : NULL;
} /* sameVar */

void exitScope(IdentRecPtr arg[128])
{
    IdentRecPtr &scopeBound = curRout.scopeBound;

    for (int ii = 0; ii <= 127; ++ii) {
        workidr = arg[ii];
        while (workidr and
              workidr >= scopeBound)
            workidr = workidr->next();
        arg[ii] = workidr;
    }
} /* exitScope */

// A run of declarations of variables and routines: at file scope, at the
// head of a routine's body, or at the head of a block.
void declRun()
{
    // The caller's state, which a nested routine's programme sets up afresh.
    RoutState savedRout;
    int64_t declStartSys = Bits(TYPESY, LSBSY, STRUCTSY, UNIONSY) |
                           Bits(ENUMSY, EXTERNSY, STATICSY);
    while (has(declStartSys, SY) or isRegisterWord()) {
        TPtr baseTy{};
        bool forwardRef;
        // register: a word pointer without an initializer is pinned at the
        // entry, as a register formal is; anything else drops the word.
        bool regDecl = SY == IDENT;
        if (regDecl) {
            inSymbol();
            markTypeSym();
        }
        bool staticDecl = SY == STATICSY;
        if (staticDecl) {
            inSymbol();
            markTypeSym();
            if (not has(Bits(TYPESY, LSBSY, STRUCTSY, UNIONSY) | Bits(ENUMSY, CONSTSY), SY)) {
                error(errBadSymbol);
                skip(skipToSet | Bits(SEMICOLON));
                if (SY == SEMICOLON)
                    inSymbol();
                markTypeSym();
                continue;
            }
        }
        externDecl = (SY == EXTERNSY);
        if (externDecl) {
            inSymbol();
            markTypeSym();
            if (not has(Bits(TYPESY, LSBSY, STRUCTSY, UNIONSY) | Bits(ENUMSY, CONSTSY), SY)) {
                error(errBadSymbol);
                skip(skipToSet | Bits(SEMICOLON));
                if (SY == SEMICOLON)
                    inSymbol();
                markTypeSym();
                continue;
            }
        }
        // The declarator's name is being defined, so it is read in the mode
        // that looks only in this scope -- the one that sets isDefined, and
        // d.wasDefined with it.  It has to be in force before parseTypeRef,
        // whose own trailing inSymbol reads that name.  The typedef path does
        // the same for the same reason.
        lookup2 = lookupMode = lookDef;
        {
            baseTy = parseTypeRef(skipToSet | Bits(IDENT, MUL, LPAREN, COMMA) | Bits(SEMICOLON));
            forwardRef = isForwardRef;
        }
        if (SY == SEMICOLON) {
            /* 'struct X { ... };' declares the tag alone. */
            lookup2 = lookupMode = lookUse;
            inSymbol();
            markTypeSym();
            continue;
        }
        noExtentOk = true;
        Declarator d = parseOneDeclarator(baseTy, forwardRef);
        lookup2 = lookUse;
        noExtentOk = false;
        if (d.name == 0) {
            markTypeSym();
            continue;
        }
        // A routine's result is the declarator's type, not the bare type-spec,
        // so 'cell *pick(int)' returns a pointer.  Taken after the declarator
        // for that reason; the redefinition test below compares it against the
        // declaration's return type, which was recorded the same way.
    L13002:
        typedRetType = d.type;
        done = typedRetType == voidType;
        isPredefined = false;
        // A definition restates the whole header, so a redefinition is a
        // name already in the symbol table and followed by its parameter
        // list.  The id check proves foundRec is this name's record: a
        // lookup that found nothing can leave a neighbour there, and a
        // plain 'TYPE name;' would then reach here.
        if (d.ptrOnly and SY == LPAREN and d.foundRec and
            d.foundRec->id == d.name and
            // this scope's: lookDef leaves an outer scope's there too
            d.wasDefined and
            d.foundRec->pck.cl == ROUTINEID and
            d.foundRec->list() == NULL and
            d.foundRec->preDefLink() and
            // The whole header is restated, so the return type must agree.
            // A disagreement falls through to the "previous declaration was
            // not a forward declaration" arm below.
            (d.foundRec->typ == typedRetType)) {
            isPredefined = true;
        } else if (d.ptrOnly and SY == LPAREN and d.foundRec and
                   d.foundRec->id == d.name and
                   // A routine record.  A name may shadow an enum constant
                   // or a variable of an outer scope, and names alike in
                   // their first eight characters are one.  A built-in
                   // (abs, malloc: scope 0) is shadowed too, by the
                   // library's own routine, as <stdlib.h> declares it.
                   d.foundRec->pck.cl == ROUTINEID and
                   d.foundRec->pck.offset != 0) {
            error(errIdentAlreadyDefined);
            printErrMsg(82); /* errPrevDeclWasNotForward */
        }
        // A name carrying nothing but '*' ops -- 'name', '*name', '**name'
        // -- is a routine when followed by '(', and a plain variable
        // otherwise. A '[]' or a parenthesized group makes it a variable: an
        // array, or a pointer to a routine. Every routine carries explicit
        // parens, a definition completing an earlier declaration included, so
        // no lookahead past ';' is needed.
        bool isRoutine = d.ptrOnly and SY == LPAREN;
        /* A routine declared inside another may not be static, as in C. */
        if (staticDecl and isRoutine and curProcNesting != 1)
            error(errBadSymbol);
        if (not isRoutine) {
            /* ---- variable declarator list ---- */
            lookupMode = lookUse;
            bool moreDecls = true;
            while (moreDecls) {
                prevVar = NULL;
                if (curProcNesting == 1 and d.wasDefined and not staticDecl)
                    prevVar = sameVar(d.foundRec, d.type, externDecl);
                /* Declared again extern: the same variable, nothing new. */
                if (prevVar and externDecl)
                    goto L13001;
                if (externDecl and curProcNesting == 1) {
                    curIdent = d.name;
                    defExtern();
                }
                /* Declaring a name this scope already has is an error, not a
                   silent shadow: the record below would go in front of the
                   older one, which keeps storage of its own and becomes
                   unreachable.  Shadowing an outer scope stays legal --
                   lookDef stops its walk at the first record from one. */
                if (d.wasDefined and not prevVar)
                    error(errIdentAlreadyDefined);
                if (prevVar) {
                    /* The definition of a variable declared extern: its record
                       takes the storage, and code that named the external
                       already reaches it by the name finalize exports. */
                    curIdRec = prevVar;
                    curIdRec->typ = d.type;
                } else {
                    curIdRec = besm6_alloc_record<IdentRec>(
                        offsetof(IdentRec, szIdent));
                    curIdRec->id = d.name;
                    curIdRec->pck.offset = curFrameRegTemplate;
                    curIdRec->pck.nidx = ord(symHash[d.bucket]);
                    curIdRec->pck.cl = staticDecl ? STATICID : VARID;
                    curIdRec->list() = NULL;
                    curIdRec->typ = d.type;
                    symHash[d.bucket] = curIdRec;
                }
                if (regDecl and curProcNesting != 1 and not staticDecl and
                    not externDecl and not inBlock and isWordPtr(d.type)) {
                    curIdRec->pck.cl = REGID;
                    curIdRec->value() = 0;
                    curIdRec->list() = curRout.regFormals;
                    curRout.regFormals = curIdRec;
                    if (SY == BECOMES)
                        localInit(curIdRec);
                    goto L13001;
                }
                jj = typeSize(d.type);
                /* 'int a[] = { ... }' is sized by its initializer, which has
                   not been read yet, so it allocates nothing here and comes
                   back for its storage below.  Without an initializer there
                   is nothing to take a size from. */
                if (d.type.p.pk == kindArray and d.type.rep()->asize == 0 and
                    not externDecl and
                    SY != BECOMES)
                    error(64); /* errIncorrectRangeDefinition */
                declFlag = true;
                if (externDecl and curProcNesting != 1) {
                    /* Said extern inside a routine: no storage.  The file's
                       own variable of that name, if one is in sight, is the
                       one meant, static or not; otherwise the external. */
                    declFlag = false;
                    workidr = curIdRec->next();
                    while (workidr and workidr->id != d.name)
                        workidr = workidr->next();
                    if (workidr and workidr->pck.offset == frameRegTemplate and
                        (workidr->pck.cl == VARID or workidr->pck.cl == STATICID)) {
                        curIdRec->pck.offset = frameRegTemplate;
                        curIdRec->pck.cl = workidr->pck.cl;
                        curIdRec->value() = workidr->value();
                        curIdRec->typ = workidr->typ;
                    } else {
                        cgExtern(curIdRec);
                    }
                }
                if (curProcNesting == 1 and not prevVar) {
                    curExternFile = externFileList;
                    while (declFlag and curExternFile) {
                        if (curExternFile->id == d.name) {
                            declFlag = false;
                            if (curExternFile->line == 0) {
                                cgExtern(curIdRec);
                                curExternFile->line = lineCnt;
                            }
                        } else {
                            curExternFile = curExternFile->next;
                        }
                    }
                }
                if (declFlag) {
                    if (staticDecl) {
                        curIdRec->value() = moduleDataSize;
                    } else if (curProcNesting == 1) {
                        curIdRec->value() = moduleDataSize;
                    } else
                        curIdRec->value() = curRout.localSize;
                    if (staticDecl) {
                        moduleDataSize = moduleDataSize + jj;
                        if (curProcNesting == 1)
                            curRout.localSize = moduleDataSize;
                    } else if (curProcNesting == 1) {
                        moduleDataSize = moduleDataSize + jj;
                        curRout.localSize = moduleDataSize;
                    } else
                        curRout.localSize = curRout.localSize + jj;
                    curExternFile = NULL;
                }
                if (SY == BECOMES and curProcNesting != 1 and
                    not staticDecl and not externDecl) {
                    localInit(curIdRec);
                } else if (SY == BECOMES) {
                    if (externDecl and curProcNesting != 1)
                        error(errVarTooComplex);
                    parseInitializer(curIdRec);
                    if (d.type.p.pk == kindArray and
                        d.type.rep()->asize == 0) {
                        /* The initializer places whole words, so a packed
                           array holds perword elements in each of them and
                           an unpacked one an element every typeSize words. */
                        if (d.type.p.pad)
                            jj = initWords * d.type.rep()->perword;
                        else
                            jj = initWords / typeSize(d.type.rep()->base);
                        curIdRec->typ = makeArrayType(jj, d.type.rep()->base);
                        if (staticDecl) {
                            moduleDataSize = moduleDataSize +
                                             typeSize(curIdRec->typ);
                        } else if (curProcNesting == 1) {
                            moduleDataSize = moduleDataSize +
                                             typeSize(curIdRec->typ);
                            curRout.localSize = moduleDataSize;
                        } else
                            curRout.localSize = curRout.localSize + typeSize(curIdRec->typ);
                    }
                }
L13001:         moreDecls = (SY == COMMA);
                if (moreDecls) {
                    lookup2 = lookupMode = lookDef;   // the next name is a definition too
                    inSymbol();
                    noExtentOk = true;
                    d = parseOneDeclarator(baseTy, forwardRef);
                    lookup2 = lookupMode = lookUse;
                    noExtentOk = false;
                    // A routine among the variables: the routine's path.
                    if (d.ptrOnly and SY == LPAREN)
                        goto L13002;
                }
            }
            checkSymAndRead(SEMICOLON);
        } else {
            /* ---- routine ---- */
            curIdent = d.name;
            bucket = d.bucket;
            isDefined = d.wasDefined;
            hashTravPtr = d.foundRec;
            if (not isPredefined) {
                curIdRec = besm6_alloc_record<IdentRec>(
                    offsetof(IdentRec, szRoutine));
                curIdRec->id = curIdent;
                curIdRec->pck.offset = curFrameRegTemplate;
                curIdRec->pck.nidx = ord(symHash[bucket]);
                curIdRec->typ = voidType;
                symHash[bucket] = curIdRec;
                curIdRec->pck.cl = ROUTINEID;
                curIdRec->list() = NULL;
                curIdRec->value() = 0;
                curIdRec->setSig(NULL);
                curIdRec->setPreDef(NULL);
                curIdRec->flags() = BitRange(0,15);
                curIdRec->r1.pos = ++routLabs;
                curFrameRegTemplate = curFrameRegTemplate + frameRegTemplate;
                /* A result wider than a word comes back through a pointer
                   passed ahead of the arguments: the first word is its. */
                formalWords = typeSize(typedRetType) > 1 ? 1 : 0;
                curProcNesting = curProcNesting + 1;
                /* The display takes one index register per level, and
                   freeRegs is [curProcNesting+1:6]: level 5 leaves the
                   expression evaluator one, level 6 none. */
                if (4 < curProcNesting)
                    error(81); /* errProcNestingTooDeep */
                hadParens = (SY == LPAREN);
                if (hadParens)
                    parseParameters(NULL);
                /* The result type comes from the declarator, ahead of the
                   name; there is no ':TYPE' suffix. */
                if (not done) {
                    curIdRec->typ = typedRetType;
                    if (curIdRec->typ.p.pk == kindArray)
                        error(errArrayResult);
                }
            } else /*23167*/ {
                formalWords = hashTravPtr->r2.level;
                curFrameRegTemplate = curFrameRegTemplate + frameRegTemplate;
                curProcNesting = curProcNesting + 1;
                if (curRout.preDefHead == hashTravPtr) {
                    curRout.preDefHead = hashTravPtr->preDefLink();
                } else {
                    curIdRec = curRout.preDefHead;
                    while (hashTravPtr != curIdRec) {
                        workidr = curIdRec;
                        curIdRec = curIdRec->preDefLink();
                    }
                    workidr->setPreDef(hashTravPtr->preDefLink());
                }
                hashTravPtr->setPreDef(NULL);
                curIdRec = hashTravPtr;
                // The definition restates the parameter list; it is matched
                // against the signature the declaration left behind, which
                // also settled the frame layout.
                hadParens = (SY == LPAREN);
                if (hadParens)
                    parseParameters(curIdRec->sig());
            } /* 23224 */
            if (SY == BEGINSY) {
                /* A routine of the file's own is exported, as in C, unless
                   it is static. */
                if (curProcNesting == 2 and not staticDecl)
                    curIdRec->flags() = curIdRec->flags() | Bits(22);
                if (externDecl and curProcNesting != 2)
                    error(errBadSymbol);
                if (not hadParens)
                    error(42); /* errNoParamList */
                setup(curRout.scopeBound);
                makeFormals();
                inSymbol();
                savedRout = curRout;
                programme(formalWords, curIdRec, true);
                curRout = savedRout;
                freshState();
                // The formals are above the mark now, so the hash buckets
                // have to be walked before the rollback releases them.
                exitScope(symHash);
                exitScope(fieldHash);
                myrollup(curRout.scopeBound);
                goto L23301;
            }
            // A prototype may be followed by more declarators.
            bool moreProtos;
            moreProtos = SY == COMMA;
            if (not moreProtos)
                checkSymAndRead(SEMICOLON);
            /* At file scope, or said extern, a declaration without a body is
               an external routine, as in C, unless it is static or the file
               defines it after all.  A prototype may be restated: its header
               took it off the pending list, and here it goes back on. */
            if ((curProcNesting == 2 or externDecl) and not staticDecl)
                curIdRec->flags() = curIdRec->flags() | Bits(20);
            curIdRec->r2.level = formalWords;
            curIdRec->setPreDef(curRout.preDefHead);
            curRout.preDefHead = curIdRec;
            if (moreProtos) {
                curFrameRegTemplate = curFrameRegTemplate - frameRegTemplate;
                curProcNesting = curProcNesting - 1;
                lookup2 = lookupMode = lookDef;
                inSymbol();
                noExtentOk = true;
                d = parseOneDeclarator(baseTy, forwardRef);
                lookup2 = lookUse;
                noExtentOk = false;
                goto L13002;
            }
L23301:
            /* Nothing to unhash: a formal is entered in the symbol table
               only by makeFormals, above the scope mark, and exitScope has
               already dropped it.  A declaration without a body never made
               one at all. */
            curFrameRegTemplate = curFrameRegTemplate - frameRegTemplate;
            curProcNesting = curProcNesting - 1;
        }
        markTypeSym();
    } /* 23320 */
} /* declRun */

void programme(int64_t & argRetSizePtr, IdentRecPtr const argProcName,
               bool argBodyBlock)
{
    curRout.retSizePtr = &argRetSizePtr;
    curRout.procName = argProcName;
    curRout.bodyBlock = argBodyBlock;
    curRout.localSize = *curRout.retSizePtr;
    curRout.retRec = sretRec;
    curRout.regFormals = regFormals;
    curRout.inits = NULL;
    freshState();
    if (curProcNesting == 1 and curRout.localSize == 0) {
        initScalars();          // reads the first token itself
        return;
    }
    curRout.preDefHead = uProcPtr;
    curRout.typelist = NULL;
    curRout.labFence = numLabTop;
    // Not just TYPESY -- a type-spec can also open with '__lsb', 'struct',
    // 'union' or 'enum' (mirrors parseRecordDecl's own field-group loop
    // condition), so those must be recognized as a declaration start
    // too. Declared here (above the do-while, not inside it)
    // so it's visible both in the loop body and in the do-while's own
    // trailing condition below, whose scope excludes the body's locals.
    int64_t declStartSys = Bits(TYPESY, LSBSY, STRUCTSY, UNIONSY) |
                           Bits(ENUMSY, EXTERNSY, STATICSY);
    do {
        if (SY == CONSTSY) {
            /* C-style: one explicit type and a comma-separated declarator
               list.  Read the type under lookUse so a typedef is raised to
               TYPESY, then switch to lookDef before parseTypeRef reads the
               first name. */
            lookup2 = lookupMode = lookUse;
            inSymbol();
            markTypeSym();
            if (not has(Bits(TYPESY, LSBSY, STRUCTSY, ENUMSY), SY)) {
                error(errNotAType);
                skip(skipToSet | Bits(SEMICOLON));
                if (SY == SEMICOLON)
                    inSymbol();
            } else {
                TPtr constBase;
                bool forwardRef;
                lookup2 = lookupMode = lookDef;
                {
                    constBase = parseTypeRef(skipToSet | Bits(IDENT, MUL, LPAREN, COMMA) |
                        Bits(SEMICOLON));
                    forwardRef = isForwardRef;
                }
                bool moreConsts = true;
                while (moreConsts) {
                    noExtentOk = true;
                    Declarator d = parseOneDeclarator(constBase,
                                                      forwardRef);
                    noExtentOk = false;
                    lookup2 = lookupMode = lookUse;
                    if (d.ptrOnly and SY == LPAREN) {
                        error(errBadSymbol);       /* no const routines */
                        skip(skipToSet | Bits(SEMICOLON));
                        moreConsts = false;
                        continue;
                    }
                    if (d.wasDefined)
                        error(errIdentAlreadyDefined);
                    workidr = besm6_alloc_record<IdentRec>(
                        offsetof(IdentRec, szIdent));
                    workidr->id = d.name;
                    workidr->pck.offset = curFrameRegTemplate;
                    workidr->pck.nidx = ord(symHash[d.bucket]);
                    workidr->pck.cl = ENUMID;
                    workidr->list() = NULL;
                    workidr->typ = d.type;
                    workidr->value() = 1;
                    symHash[d.bucket] = workidr;
                    if (SY != BECOMES or charClass != ASSIGNOP) {
                        error(errBadSymbol);
                        if (not has(Bits(COMMA, SEMICOLON), SY))
                            skip(skipToSet | Bits(COMMA, SEMICOLON));
                    } else {
                        inSymbol();
                        parseConstDeclValue(d.type, workidr->typ,
                                            workidr->high());
                    }
                    if (workidr->typ == voidType) {
                        error(errNoConstant);
                        workidr->typ = IntegerType;
                        workidr->value() = 1;
                    }
                    moreConsts = SY == COMMA;
                    if (moreConsts) {
                        lookup2 = lookupMode = lookDef;
                        inSymbol();
                    }
                }
                checkSymAndRead(SEMICOLON);
            }
            lookup2 = lookupMode = lookUse;
            markTypeSym();
        } /* 22511 */
        cgDecls();
        if (SY == TYPEDEFSY) {
            // C-style: exactly one type-spec + declarator-list per
            // 'typedef' keyword (no Pascal-style continuation without
            // restating it). This keeps a leading TYPESY right after ';'
            // unambiguous evidence of the next nested routine's return
            // type, never another implicit typedef group.
            //
            // Forward-referenced pointer typedefs (mutually-recursive
            // records, e.g. 'typedef expr *eptr;' parsed before 'expr'
            // itself is defined) ARE supported -- parseTypeRef's
            // isForwardRef path leaves a pending placeholder on typelist
            // (see definePtrType); when the real definition for that name
            // comes through here, patch the placeholder's base in place
            // instead of creating an unrelated second IdentRec, exactly
            // the same bookkeeping the '*Name' forward reference needs.
            inTypeDef = true;
            // lookup2 (not just lookupMode) must carry lookDef through
            // parseTypeRef's own internal inSymbol() calls -- every
            // inSymbol() resets lookupMode := lookup2 on exit, so the
            // declarator name a few tokens after 'typedef' is classified
            // under whatever lookup2 holds, not this line's lookupMode.
            lookup2 = lookupMode = lookDef;
            inSymbol();
            parseGroupedDecls(skipToSet | Bits(IDENT, SEMICOLON),
                [&](Declarator & d) {
                    if (d.wasDefined)
                        error(errIdentAlreadyDefined);
                    IdentRecPtr pending;
                    if (knownInType(pending, d.name)) {
                        TPtr placeholderPtr = pending->typ;
                        placeholderPtr.rep()->base = d.type;
                        pending->typ = d.type;
                        hash(curRout.typelist, pending);
                        curIdRec = pending;
                        // definePtrType parks lineCnt in offset so error 79
                        // can name the line of an unresolved forward
                        // reference.  The record is a real symbol now, and
                        // lookDef stops its walk at the first entry whose
                        // offset is not the frame template, so anything
                        // hashing behind a leftover line number would be
                        // invisible to it.
                        curIdRec->pck.offset = curFrameRegTemplate;
                        curIdRec->pck.nidx = ord(symHash[d.bucket]);
                        symHash[d.bucket] = curIdRec;
                    } else
                        curIdRec = enterType(d.name, d.bucket, d.type);
                });
            lookup2 = lookUse;
            inTypeDef = false;
        } /* TYPEDEFSY */
        inTypeDef = false;
        curExpr = NULL;
    // A name a typedef used before defining it, still undefined once the
    // typedefs are over.  Not between two of them: the next may define it.
    if (SY != TYPEDEFSY and curRout.typelist) {
        while (curRout.typelist) {
            errName = curRout.typelist->id;
            curIdRec = curRout.typelist;
            parseDecls(1);
            error(79); /* errNotFullyDefined */
            curRout.typelist = curRout.typelist->next();
        }
    }
    cgFlush();
    markTypeSym();
    // A leading type-spec starts either a plain variable declarator-list
    // ('TYPE decl, decl;') or a routine ('TYPE name(params) {...}' /
    // 'TYPE name(params);' / 'TYPE name(params) extern;'), exactly as C
    // distinguishes 'int x;' from 'int f(...);'.
    // Disambiguated right after reading the first declarator:
    // a bare name immediately followed by '(' or ':' is a routine. A
    // definition completing an earlier declaration is one too: it restates
    // the whole header, parameter list included ('int add(int a, int b);'
    // ... 'int add(int a, int b) { ... }'). Everything else -- a '*'/'[]'
    // on the declarator, a ',', or a bare ';' -- is a variable.
    //
    declRun();
    markTypeSym();
    if (CH == 0 and curRout.bodyBlock) {
        requiredSymErr(ENDSY);
        return;
    }
    if (curRout.bodyBlock) {
        if (not has((bodyStatSys | blockBegSys), SY) and
            not has(declStartSys | Bits(ENDSY), SY))
            errAndSkip(84 /* errErrorInDeclarations */,
                       skipToSet | bodyStatSys | blockBegSys | Bits(ENDSY));
    } else if (CH and not has(blockBegSys, SY) and
               not has(declStartSys, SY))
        errAndSkip(84 /* errErrorInDeclarations */, skipToSet);
    } while (not ((curRout.bodyBlock and (has(bodyStatSys, SY) or
                                  has(declStartSys | Bits(ENDSY), SY))) or
                  (not curRout.bodyBlock and (CH == 0 or has(statBegSys, SY) or
                                      has(declStartSys, SY)))));
    // Checked once per programme() call (guarded by curProcNesting==1, so
    // effectively once for the whole compile), not once per do-while
    // iteration: each variable or typedef declaration stands on its own,
    // so a run of N of them is N do-while iterations, not one --
    // running this check inside the loop re-flagged the same
    // not-yet-declared extern names on every iteration, and the resulting
    // flood of errUndefinedExternFile errors tripped error()'s own
    // "too many errors" abort path (skipToEnd()) mid-file.
    if (curProcNesting == 1) {
        curExternFile = externFileList;
        while (curExternFile) {
            if (curExternFile->line == 0) {
                error(80); /* errUndefinedExternFile */
                printTextWord(curExternFile->id);
                putchar('\n');
            }
            curExternFile = curExternFile->next;
        }
    }
    /* What the file declared and never defined is external, but a static
       routine, or one nested in another, has nowhere else to come from. */
    bool undefSeen = false;
    while (curRout.preDefHead != uProcPtr) {
        if (not has(curRout.preDefHead->flags(), 20)) {
            if (not undefSeen)
                error(85); /* errNotFullyDefinedProcedures */
            undefSeen = true;
            printTextWord(curRout.preDefHead->id);
        }
        curRout.preDefHead = curRout.preDefHead->preDefLink();
    }
    if (undefSeen)
        putchar('\n');
    lookup2 = lookupMode = lookUse;
    if (curProcNesting == 1)
        curRout.localSize = moduleDataSize;
    defineRoutine(curRout.bodyBlock);
    if (curProcNesting > 1 and
        not retSeen and (curRout.procName->typ != voidType)) {
        printf(" Above function must return a value\n");
        error(200);
    }
    done = true;
    while (numLabTop > curRout.labFence) {
        numLabTop = numLabTop - 1;
        if (not numLabs[numLabTop].defined) {
            printTextWord(numLabs[numLabTop].id.ii);
            putchar(':');
            done = false;
        }
    }
    if (not done) {
        printTextWord(curRout.procName->id);
        putchar(' ');
        error(18); /* errLabelNotDefined */
    }
    // What file scope's data took, which the next call starts from; a
    // routine's caller has no use for it.
    *curRout.retSizePtr = curRout.localSize;
    /* 23364 */
} /* programme */

static void regKeyWords()
{
    int64_t idx;
    static constexpr int64_t resWordNameBase[20] = {
            toText("const"),
            toText("typedef"),
            toText("enum"),
            toText("__lsb"),
            toText("struct"),
            toText("if"),
            toText("switch"),
            toText("while"),
            toText("for"),
            toText("goto"),
            toText("else"),
            toText("do"),
            toText("extern"),
            toText("break"),
            toText("continue"),
            toText("case"),
            toText("default"),
            toText("union"),
            toText("return"),
            toText("static")};
    SY = CONSTSY;
    charClass = NOOP;
    // CONSTSY..STATICSY are the consecutive reserved-word table. TYPESY
    // sits before CONSTSY, outside this range; predefined type names are
    // registered as TYPESY keywords later, by initScalars.
    for (idx = 0; idx <= 19; ++idx) {
        regResWord(resWordNameBase[idx]);
        succ(SY);
    }
    SY = NOSY;
    regResWord(toText("_Noretur"));     // names are eight characters
    regResWord(toText("volatile"));     // nothing here is cached in a register
    SY = STASSERTSY;
    regResWord(toText("_Static_"));
} /* regKeyWords */

static void initSets()
{
    skipToSet = (blockBegSys | statBegSys) & ~ Bits(CASESY);
    bigSkipSet = skipToSet | statEndSys;
} /* initSets */

void initTables()
{
    int64_t idx;
    cgSetup();
    initSets();
    for (idx = 0; idx <= 127; ++idx) {
        symHash[idx] = NULL;
        fieldHash[idx] = NULL;
        KeyWordHashTabBase[idx] = NULL;
    }
    regKeyWords();
    internHead = NULL;
    numLabTop = 0;
    totalErrors = 0;
    readNext = true;
    curFrameRegTemplate = frameRegTemplate;
    curProcNesting = 1;
} /* initTables */

// The file's own variables, which it exports: the parser's to say, in the
// order its symbol table holds them.
static std::vector<IdentRecPtr> fileExports()
{
    std::vector<IdentRecPtr> v;
    for (int64_t cnt = 0; cnt <= 127; ++cnt)
        for (IdentRecPtr id = symHash[cnt]; id; id = id->next())
            if (id->pck.cl == VARID and id->value() < 074000)
                v.push_back(id);
    return v;
} /* fileExports */

void finalize(const std::vector<IdentRecPtr> & exports)
{
    int64_t cnt, entry;

    // The rest of the text: names used before their value was known, the rest
    // of the module's data with the names it exports, and the shared commons.
    asmRtnStart = 040000;
    for (cnt = 074000; cnt < symTabPos; ++cnt) {
        entry = symTab[cnt - 074000];
        if (has(lateSyms[(cnt - 074000) / 48], (cnt - 074000) % 48)) {
            fprintf(asmOut, ".S%lo =", (unsigned long)cnt);
            if ((entry & halfWord) >> 18 == 041)
                putCode(040000 + (entry & 077777));
            else if (entry & 077777)
                putAbs(entry & 077777);
            else
                fprintf(asmOut, " 0");
            putc('\n', asmOut);
        }
        if (((entry & halfWord) >> 18 & ~020) == 047) {
            fprintf(asmOut, "    .comm");
            putExtern(cnt);
            fprintf(asmOut, ", %ld\n", (long)(entry & 077777));
        }
        if ((entry & 063000000) == 063000000)
            ++cnt;                  /* its name is next */
    }
    if (usesBoolPair)
        fprintf(asmOut, "    .const\n.Lbool:\n    .word 0, 1\n");
    if (dataPos < 0) {
        fprintf(asmOut, "    .bss\n.Lglob:\n");
        dataPos = 0;
    } else
        fprintf(asmOut, "    .data\n");
    if (moduleDataSize != dataPos)
        fprintf(asmOut, "    . = . + %ld\n", (long)(moduleDataSize - dataPos));
    for (IdentRecPtr id : exports) {
        fprintf(asmOut, "    .globl ");
        putName(id->id);
        putc('\n', asmOut);
        putName(id->id);
        fprintf(asmOut, " = .Lglob");
        putOffset(id->value());
        putc('\n', asmOut);
    }
} /* finalize */

void usage ()
{
    printf("%s\n", boilerplate);
    printf("Usage:\n");
    printf("    %s [option...] infile [outfile]\n", progname);
    printf("Options:\n");
    printf("    -c- -c+             Disable/enable checking of data types\n");
    printf("    -V                  Say how much of the heap was used\n");
    printf("    -1                  Parse only: outfile is the IR\n");
    printf("    -2                  Generate only: infile is the IR\n");
    printf("    -v                  Output version information and exit\n");
    printf("    -h                  Display this help and exit\n");
    exit(0);
}

void initOptions(int argc, char **argv)
{
    CH = ' ';
    linePos = 0;
    prevErrPos = 0;
    errsInLine = 0;
    lineCnt = 1;
    eofOverreads = 0;
    bailOut = false;
    lookup2 = lookupMode = lookUse;
    atEOL = false;
    checkTypes = true;
    errors = false;

    // Get base name of the program.
    progname = strrchr(argv[0], '/');
    progname = progname ? progname+1 : argv[0];

    for (;;) {
        switch (getopt(argc, argv, "vVhc:12")) {
        case EOF:
            break;
        case 'c':
            checkTypes = (optarg[0] == '+');
            continue;
        case 'v':
            printf("%s\n", boilerplate);
            exit(0);
        case 'V':
            ++verbose;
            continue;
        case '1':
            irPass = 1;
            continue;
        case '2':
            irPass = 2;
            continue;
        default:
            usage();
        }
        break;
    }
    argc -= optind;
    argv += optind;
    if (argc < 1 || argc > 2)
        usage();

    // Open input file on stdin.
    if (strcmp(argv[0], "-")) {
        if (freopen(argv[0], "r", stdin) == NULL) {
            fprintf(stderr, "%s: Cannot open input file\n", progname);
            perror(argv[0]);
            exit(-1);
        }
    }

    // Open output file on stdout.
    if (argc > 1) {
        outFileName = argv[1];
        unlink(outFileName);
    }
} /* initOptions */

int main(int argc, char **argv)
{
    // Variable declarations are dispatched via TYPESY (a leading bound
    // type name), same as routines -- see the unified TYPESY loop in
    // programme's constructor.
    blockBegSys = Bits(CONSTSY, TYPEDEFSY, TYPESY) |
                  Bits(STATICSY, BEGINSY);
    statBegSys = Bits(IDENT, EXPROP, LPAREN, INTCONST)
        | Bits(REALCONST, CHARCONST, STRINGSY, LBRACK)
        | Bits(BEGINSY, IFSY, SWITCHSY, DOSY)
        | Bits(WHILESY, FORSY, GOTOSY)
        | Bits(BREAKSY, CONTSY, RETURNSY, SEMICOLON);
    statEndSys = Bits(SEMICOLON, ENDSY, ELSESY, WHILESY);
    lvalOpSet = Bits(GETELT, GETVAR, GETFIELD) | Bits(DEREF);

    for (int i = 0; i < 256; ++i) {
        charSymTabBase[i] = NOSY;
        chrClassTabBase[i] = NOOP;
    }
    for (int i = 0; i < 10; ++i) {
        charSymTabBase[i+'0'] = INTCONST;
        chrClassTabBase[i+'0'] = ALNUM;
    }
    for (int i = 0; i < 26; ++i) {
        charSymTabBase[i+'A'] = IDENT;
        chrClassTabBase[i+'A'] = ALNUM;
        charSymTabBase[i+'a'] = IDENT;
        chrClassTabBase[i+'a'] = ALNUM;
    }

    chrClassTabBase['_'] = ALNUM;
    chrClassTabBase['$'] = ALNUM;
    charSymTabBase['\''] = CHARCONST;
    charSymTabBase['"'] = CHARCONST;
    charSymTabBase['_'] = IDENT;
    charSymTabBase['<'] = EXPROP;
    charSymTabBase['>'] = EXPROP;
    chrClassTabBase['+'] = PLUSOP;
    chrClassTabBase['-'] = MINUSOP;
    chrClassTabBase['*'] = MUL;
    chrClassTabBase['/'] = RDIVOP;
    chrClassTabBase['%'] = IMODOP;
    chrClassTabBase['='] = ASSIGNOP;
    chrClassTabBase['&'] = SETAND;
    chrClassTabBase['|'] = SETOR;
    chrClassTabBase['^'] = SETXOR;
    chrClassTabBase['~'] = BITNEGOP;
    chrClassTabBase['>'] = GTOP;
    chrClassTabBase['<'] = LTOP;
    chrClassTabBase['!'] = NOTOP;
    chrClassTabBase['?'] = CONDOP;
    charSymTabBase['+'] = EXPROP;
    charSymTabBase['-'] = EXPROP;
    charSymTabBase['|'] = EXPROP;
    charSymTabBase['*'] = EXPROP;
    charSymTabBase['/'] = EXPROP;
    charSymTabBase['%'] = EXPROP;
    charSymTabBase['&'] = EXPROP;
    charSymTabBase[','] = COMMA;
    charSymTabBase['.'] = PERIOD;
    charSymTabBase['^'] = EXPROP;
    charSymTabBase['('] = LPAREN;
    charSymTabBase[')'] = RPAREN;
    charSymTabBase['{'] = BEGINSY;
    charSymTabBase['}'] = ENDSY;
    charSymTabBase[';'] = SEMICOLON;
    charSymTabBase['['] = LBRACK;
    charSymTabBase[']'] = RBRACK;
    charSymTabBase['='] = BECOMES;
    charSymTabBase[':'] = COLON;
    charSymTabBase['!'] = EXPROP;
    charSymTabBase[037] = EXPROP;     // '~' -> BESM-6 037 (see chrClassTabBase)
    charSymTabBase['?'] = EXPROP;


    // Operator precedence table: default precNone, then the
    // per-operator levels used by parsePrc/getPrec.  Without this every EXPROP
    // operator reads back precAssign(0), collapsing `a + b` into an op-assign
    // (RMWASSIGN) node.
    for (int i = 0; i < 64; ++i)
        opPrec[i] = precNone;
    opPrec[CONDOP] = precCond;
    opPrec[OROP] = precOr;
    opPrec[ANDOP] = precAnd;
    opPrec[SETOR] = precBitOr;
    opPrec[SETXOR] = precBitXor;
    opPrec[SETAND] = precBitAnd;
    opPrec[NEOP] = precEq;
    opPrec[EQOP] = precEq;
    opPrec[LTOP] = precRel;
    opPrec[GEOP] = precRel;
    opPrec[GTOP] = precRel;
    opPrec[LEOP] = precRel;
    opPrec[SHLEFT] = precShift;
    opPrec[SHRIGHT] = precShift;
    opPrec[PLUSOP] = precAdd;
    opPrec[MINUSOP] = precAdd;
    opPrec[MUL] = precMul;
    opPrec[RDIVOP] = precMul;
    opPrec[IDIVOP] = precMul;
    opPrec[IMODOP] = precMul;

    // Main program starts here

    initOptions(argc, argv);
    if (irPass == 1) {
        irFile = fopen(outFileName, "wb");
        if (irFile == NULL) {
            fprintf(stderr, "%s: Cannot open output file\n", progname);
            perror(outFileName);
            exit(-1);
        }
    } else {
        asmOut = fopen(outFileName, "w");
        if (asmOut == NULL) {
            fprintf(stderr, "%s: Cannot open output file\n", progname);
            perror(outFileName);
            exit(-1);
        }
        fprintf(asmOut, "    .text\n");
    }
    curInsnTemplate = 0;
    initTables();
    if (irPass == 2) {
        irFile = stdin;
        initBuiltins();
        irReadAll();
    } else {
        PASINPUT = getc(pasinput);
        try {
            programme(curInsnTemplate, hashTravPtr);
        } catch (int foo) {
            if (foo == 9999) goto L9999;
        }
    }
    if (errors) {
L9999:  printf(" IN %ld LINES %ld ERRORS\n", lineCnt-1, totalErrors);
        if (asmOut) {
            fclose(asmOut);
            asmOut = NULL;
            unlink(outFileName);
        }
        if (irPass == 1) {
            fclose(irFile);
            unlink(outFileName);
        }
        exit(1);
    } else if (irPass == 1) {
        std::vector<IdentRecPtr> exports = fileExports();
        irOpen(IR_END);
        irW(moduleDataSize);
        irW(int64_t(exports.size()));
        for (IdentRecPtr id : exports)
            irId(id);
       
        fclose(irFile);
        exit(0);
    } else {
        finalize(irPass == 2 ? irExports : fileExports());
        if (verbose)
            fprintf(stderr, "arena %ld words, most at line %ld\n",
                    (long)maxHeap, (long)maxHeapLine);
        fclose(asmOut);
        asmOut = NULL;
        exit(0);
    }
}

int64_t helperNames[HELPERS] = { 0L,
        0,
        toText("c$2"),
        toText("c$3"),
        toText("c$4"),
        toText("c$5"),
        toText("b$mod"),
        toText("c$mi"),
        toText("b$div"),
        0,
/*10*/  0,
        0,
        0,
        toText("c$nw"),
        toText("c$rr"),
        toText("c$tr"),
        0,
        0,
        0,
        toText("c$lngpar"),
/*20*/  toText("c$ldar"),
        toText("c$00"),
        toText("c$star"),
        toText("p$eq"),
        toText("p$ge"),
        0,
        0,
        0,
        toText("b$lsh"),
        toText("b$rsh"),
/*30*/  0,
        toText("c$z2"),     /* entry without parameters, level 2 up */
        toText("c$z3"),
        toText("c$z4"),
        toText("c$z5"),
        toText("c$r2"),     /* exit, level 2 up */
        toText("c$r3"),
        toText("c$r4"),
        toText("c$r5"),
        toText("b$padd"),
/*40*/  toText("b$pdiff"),
        toText("c$ldb"),
        toText("c$stb"),
        toText("c$inc"),
        toText("c$dec"),
/*45*/  toText("c$cmp")};
