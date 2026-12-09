/*
 * The compiler itself, in the language it compiles: ccom.cc's twin, which must
 * write the same text for the same source.  README.md has the account.
 */
#ifndef CCOM_DEFS_H
#define CCOM_DEFS_H
/* ccom.cc's Bits and BitRange: bits counted from the top, up to four a Bits,
   Bits1 to Bits4 chosen by counting; a longer set ORs calls together, as
   ccom.cc does. */
#define Bits1(a)                (E48 >> (a))
#define Bits2(a, b)             (E48 >> (a) | E48 >> (b))
#define Bits3(a, b, c)          (E48 >> (a) | E48 >> (b) | E48 >> (c))
#define Bits4(a, b, c, d)       (E48 >> (a) | E48 >> (b) | E48 >> (c) | E48 >> (d))
#define BitsN(a, b, c, d, n, ...) Bits##n
#define Bits(...)               BitsN(__VA_ARGS__, 4, 3, 2, 1, 0)(__VA_ARGS__)
#define BitRange(a, b)          (all1 >> (a) ^ all1 >> 1 >> (b))
const int fnABS = 0, fnSIZEOF = 1, fnOFFSETOF = 2, fnMALLOC = 3,
          fnABSI = 4;
#include <besm6.h>
//
const int ASN64 = 0360100;
//
const int errBooleanNeeded = 0,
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
//
const int precNone = -2,  precComma = -1,  precAssign = 0,  precCond = 1,
          precOr = 2,     precAnd = 3,     precBitOr = 4,
          precBitXor = 5, precBitAnd = 6,  precEq = 7,
          precRel = 8,    precShift = 9,   precAdd = 10,
          precMul = 11;
//
// A branch reads the omega left by the last instruction that set it, so the
// load feeding one must survive form1Insn's load-after-store elision.  The
// mode bit rides on the oneinsn, and genOneOp turns it into insnNoElide on
// the buffered word, which is where it has to live: the buffer is reordered
// before it is flushed, so a remembered index would not keep.  insnNoElide is
// bit 27 -- above every macro encoding (the largest is 3*macro + 4096) and
// clear of the masks processInsn applies.
const int macro = 0100000000,
          strSym = 073777,              // a string's label: .Ls<k>
          routSym = 073776,             // a routine's label: .Lr<n>
          mdNoElide = 8,
          insnNoElide = 8 * macro,      // bit 27
          mcUZA = 0,              /* forward UZA to a label; U1A is the next */
          mcU1A = 1,
          mcJUMP = 2,             /* UJ to hi, and define lo here */
          mcALIAS = 3,            /* label lo is label hi */
          mcPOP = 4,
          mcPUSH = 5,
          mcMULTI = 6,
          mcADDSTK2REG = 7,
          mcADDACC2REG = 8,
          mcACC2ADDR = 9,
          mcMALLOC = 10,
          mcPOP2ADDR = 11,
          mcCOND2INT = 12,
          mcLABEL = 13,           /* define a label here */
          mcPCKSTORE = 14,
    /* VZM, or V1M, to a label: offset/4096 is 2*reg, plus 1 for V1M, and
       offset%4096 the label. */
          mcREGJUMP = 15;
//
// Words of the literal table, tagged I8: such an operand is printed as
// `#value'.  fixedLits is the same list.
const int ZERO =      040000000,
          E1 =        040000001,
          INTEXP =    040000002,      /* also the mark of a pointer to byte 0 */
          ALLONES =   040000003,
          MSB =       040000004,      /* also the mark of a pointer to byte 5 */
          /* ...and not one: the 0 of a 0, 1 pair that UTC can step along. */
          BOOLPAIR =  040003776,
//
          KATX =      0000000,
//   KSTX =      0010000;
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
          KYTA =      0310000,
          KNTR =      0370000,
          KATI =      0400000,
          KSTI =      0410000,
          KITA =      0420000,
          KITS =      0430000,
          KMADDJ =    0450000,
          KUTC =      02200000,
          KWTC =      02300000,
          KVTM =      02400000,
          KUTM =      02500000,
          KUZA =      02600000,
          KU1A =      02700000,
          KUJ =       03000000,
          KVJM =      03100000,
          KVZM =      03400000,
          KV1M =      03500000,
          KVLM =      03700000,
//
          I1 =        004000000,      /* the module's data */
          I8 =        040000000,      /* not a register: the mark of a literal */
          I11 =       054000000,      /* temp register */
          I12 =       060000000,      /* temp register */
          I13 =       064000000,      /* link register */
          I14 =       070000000,      /* temp register */
          SP =        074000000,      /* stack pointer, reg 15 */
//
          halfWord  =  (1 << 24) - 1,
          VARFORMAL = 01000000,   /* in a formal's value: a variadic routine's */
          all1 = ~0,
          extSymMask  =  043000000U,
          maxLineLen = 130,
          false  =  0U,
          true  =  1U,
          E48 = 1 << 47,
          MASK40 = 017777777777777, /* an unsigned short's bits, 2^40 - 1 */
/* The most formals one routine may have.  Like layState.pairs and declOps this
   is a fixed scratch bound, not a heap chain: the names are only needed
   between reading the list and making the formals just after the scope mark.
   To lift it entirely, give sigrec a pname field: makeFormals would take the
   name from the signature and formalNames/formalBkts would go away, bucket
   included, since addToHashTab derives one from the name.  That costs a word
   per formal of permanent heap, about 106 on a self-compile, which is roughly
   half of what making the formals transient bought in the first place.  The
   whole change is written out above makeFormals. */
          MAXFORMALS = 16,
// M2-M6.  Every C/n entry helper saves all five in the callee's own frame and
// C/E puts them back, so a call hands them over exactly as it found them.  A
// pinned base always lives in this range -- freeRegs is a subrange of it --
// so no call may take one out of liveRegs, whatever the callee's flags say
// about the registers it touches.  An ASSEMBLER external has no entry helper
// to do the saving and is held to the same rule by hand.
          calleeSaved = BitRange(2, 6),
//
          lookDef = 0,
          lookUse = 1,
          lookField = 3,
//
          BACKSLASH = '\134',
          MAXLIT = 256,         // of one routine; a power of two
          NFIXED = 5,
          HELPERS = 46;
typedef enum {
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
} symbol;
//
typedef enum {
        TYPEID,     ENUMID,     ROUTINEID,  VARID,
        FIELDID,    REGID,      STATICID
} idclass;
//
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
typedef enum {
    SHLEFT,     SHRIGHT,    SETAND,     SETXOR,     SETOR,
    MUL,        IMULOP,     RDIVOP,     IDIVOP,     IMODOP,
    PLUSOP,     INTPLUS,    MINUSOP,    INTMINUS,   ANDOP,
    OROP,       NEOP,       EQOP,       LTOP,       GEOP,
    GTOP,       LEOP,       CONDOP,     ALTERN,
    INCROP,     DECROP,     ASSIGNOP,   RMWASSIGN,  GETELT,
    GETVAR,     GETENUM,    GETFIELD,   DEREF,      STKLVAL,
    INDCALL,    PROCADDR,   ALNUM,      TOREAL,     TOINT,
    TONAME,     NOTOP,      INEGOP,     RNEGOP,     BITNEGOP,   STANDPROC,
    ADDROF,     COMMAOP,    NOOP
} operator;
//
typedef enum {
    gen0,  STORE, LOAD,  FORMOP,  SETREG,
    DOIT,  SETREG12,  BRANCH
} opgen;
//
// Flags for ops that can potentially be optimized if one operand is a constant
typedef enum {
    opfCOMM, opfHELP, opfAND, opfOR, opfDIV, opfMOD, opfSHIFT,
    opfMULMSK, opfASSN
} opflg;
//
typedef enum {
    kindVoid, kindReal, kindScalar, kindPtr,
    kindArray, kindStruct,
    kindRoutine
} kind;
//
typedef expr *eptr;
typedef types *typptr;
typedef __lsb struct {
    typptr rep:15;
    int bits:6;
    int psize:15;
    int pad:8;             /* packed-array element width, or pointer metadata */
    kind pk:3;
} pckrep;
typedef union {
    /* The whole-word arm initializes/clears all descriptor metadata at once.
       With s6, p.rep occupies the address LSBs, so decorated words can still
       be dereferenced directly by BESM-6 indirect addressing. */
    typptr rep;
    pckrep p;
} tptr;
typedef identrec *irptr;
typedef sigrec *sigptr;
/* A routine's signature: the permanent record of its parameters.  The
   formals' own identrecs live only as long as the body that names them, so
   everything a later call site or a definition needs is here -- the class,
   the type, and the frame slot the formal occupies.  pclass is three bits
   and poffset a frame offset, so the two share a word and the record stays
   three. */
typedef __lsb struct {
    idclass pclass:3;
    int poffset:24;
} sigpckp;
typedef union {
    int     w;
    sigpckp p;
} sigpck;
typedef struct {
    sigpck s1;
    tptr ptyp;
    sigptr next;
} sigrec;
//
typedef __lsb struct {
        int k:6;
        int hhh:18;
        types *ppp:15;
        int pad:6;
} strhash;

typedef int:6 textchar;
typedef union {
    int i;
    float r;
    textchar t[8];
    idclass cl;
    tptr tp;
    strhash s;
} word;
typedef union {
    /* Word 0 is unused.  For zero-based code word w, halves[2*w+2] is its
       left instruction and halves[2*w+3] its right instruction. */
    int words[1025];
    int:24 halves[2050];
} objbuf;
//
typedef oneinsn *oiptr;
//
typedef struct {
    oiptr next;
    int mode, code, offset;
} oneinsn;
//
/* Interned derived-type descriptors (arrays, int:N scalars): a chain of
 * nodes so identical types share one heap record.  Nodes above a rolled-up
 * arena mark are dropped by myrollup. */
typedef internrec *inptr;
typedef struct {
    tptr ityp;
    inptr inext;
} internrec;
//
typedef enum {ilCONST, ilLVAL, ilRVAL, ilCOND} ilmode;
typedef enum {stWORD, stSLICE, stPACKED} state;
//
typedef struct {
    oiptr tail, head;
    tptr typ;
    int regsused;
    ilmode ilm;
    int payload;
    int disp;
    int addrmd;
    state st;
    int width, shift;
} insnltyp;
/* The routine being compiled: its frame and the high-water mark of it, what
   compileScope was called with, and the state of its declarations. */
typedef struct {
    int localSize, sizeCount;
    int frontTop;               // the frame as the parser alone has filled it
    int *retSizePtr;
    irptr procName;
    int bodyBlock;
    irptr retRec, preDefHead, typelist, scopeBound;
    irptr regFormals;           // register formals, chained through list
    eptr inits;                 // initialized locals' assignments, last first
    int labFence;
} routState;
//
typedef union {
    struct { tptr abase;
            int perword, asize; int szArray; };
    struct { irptr enums;
            int numen,
            start; int szScalar; };
    struct { tptr base; int szPtr; };
    struct { tptr variants;
            irptr fields;
            int flag,
            lsbord; int szStruct; };
    struct { tptr first,
            next;
            tptr alt; int szCases; };
    struct { tptr rresult;
            sigptr rparams;
            int rflags; int szRtype; };
} types;
//
//
typedef struct {
    tptr typ;
    operator op;
    union {
        struct { eptr expr1, expr2; };
        struct { tptr typ1, typ2; };
        struct { irptr id1, id2; };
        struct { int num1, num2; };
    };
} expr;
//
typedef struct {
    int w;
    symbol sym;
    // A TYPESY keyword (int, char, float, void) carries its type;
    // every other keyword carries the character class of its first symbol.
    union {
        operator op;
        tptr typ;
    };
    kword *next;
} kword;
//
typedef struct {
    strLabel *next;
    int ident;
    int target;
} strLabel;
//
/* An open statement's pending code positions, kept by cgstmt.p2c for the
   parser, which only passes it along. */
typedef struct {
    int a, b, c, d, e;
} cgframe;
//
/* One label of a switch: the value it matches and the code offset it enters
   at.  The labels of one switch hang off allClauses in value order. */
typedef struct {
    casechain *next;
    word value;
    int offset;
} casechain;
//
/* The switch being parsed, as the parser checks it: its labels in value
   order, the type they all have to share, and whether a default has been
   seen.  One assignment saves the lot, which is what lets a switch nested in
   an arm of another keep its own.  The code's side is cgstmt's. */
typedef struct {
    casechain *allClauses;
    tptr firstType;
    int otherSeen;
} swstate;
//
/* A goto label, as the parser checks it; its code offset is cgstmt's. */
typedef struct {
    int id;
    int line;
    int defined;
} numLabel;
typedef __lsb struct {
    irptr   next:15;
    int offset:24;
    idclass cl:3;
} idpckp;
typedef union {
    /* One word: the whole-word arm reads/writes next as a plain pointer
       (its 15 address bits are the LSBs, so it stays directly dereferenceable
       and a whole-word store clears offset/cl); the packed arm carries
       next(15)/offset(24)/cl in that same word.  Mirrors tptr/pckrep.  Chain
       traversal reads pck.p.next (masked) so a terminator's offset/cl don't
       spoil the NULL test. */
    irptr  next;
    idpckp p;
} idpck;
/* A packed field's placement, one word instead of three: pckfield says the
   member is packed at all, shift and width describe the slice.  Both run
   0..48, so six bits each.  Only read when pckfield is set, and a fresh
   record is zero, which is what a 48-bit packed member (whose shift is never
   assigned) relies on. */
typedef __lsb struct {
    int pckfield:1;
    int shift:6;
    int width:6;
} fldpckp;
typedef union {
    int     w;
    fldpckp p;
} fldpck;
/* A routine record's four small fields, two words instead of four.  Both
   pointers sit at the bottom of their word so a dereference costs nothing
   extra (see genDeref's shift == 0 case).  pos is a symbol-table position,
   level the frame size the definition inherits from the declaration -- 8 or
   9 -- and both are dead space at full width. */
typedef __lsb struct {
    sigptr  sig:15;
    int pos:24;
} rtnpck1;
typedef __lsb struct {
    irptr   preDefLink:15;
    int level:9;
} rtnpck2;
typedef struct {
    idpck pck;
    int id;
    tptr typ;
    union {
        /* A TYPEID owns nothing past typ -- list and value both belong to
           other arms -- so it is allocated at szBase, three words. */
        struct { int szBase; };
        struct { irptr list; int value; int szIdent; };
        struct { int maybeUnused;
                tptr uptype;
                fldpck fpk; int szField; };
        struct { int low, high;
                rtnpck1 r1; rtnpck2 r2;
                int flags; int szRoutine; };
        struct { int sysnum; int szSys; };
    };
} identrec;
typedef extfilerec *pextf;
typedef struct {
    pextf next;
    int id;
    int offset;
    int location,
    line;
} extfilerec;
typedef enum {DECIMAL, OCTAL, FULLWORD, HEX} NumberFormat;
typedef irptr hashArray[128];
typedef int:15 tok;
const void *NULL = (void*)0;
//
/* An item of an initializer: count words of value, from where on. */
typedef struct {
    int value, count, where;
    inititem *next;             // the one before it
    irptr sym;                  // an address: its variable or routine,
    int str;                    // or its string's label; the rest in value
} inititem;
/* One declarator, as the shared declarator parser leaves it. */
typedef struct {
            int name;
            int bucket;
            int wasDefined;
            irptr foundRec;
            tptr typ;
            /* The declarator applied nothing but '*' ops, so it is a name a
               routine header may use: 'T name', 'T *name'.  An opFun ('T
               (*fp)(args)') or an opArray ('T a[3]') clears it, and those are
               variables.  Set by parseDclAt. */
            int ptrOnly;
} declarator;
//
//
// %%%%%%%%%%%% Libc functions %%%%%%%%%%%
//
void longjmp(int *jmpbuf, int val);
int setjmp(int *jmpbuf);
int setup();
void rollup(int addr);
int heaptop();
void settop(int top);
int talloc(int words);
int printf(char *, ...);
int fprintf(int *, char *, ...);
int fputc(int, int *);
int fgetc(int *);
int putchar(int);
int has(int, int);
#endif
