// C11 §6.10.3, .3.1, .3.4, .3.5 — Macro replacement, argument substitution,
// rescanning, and the scope of definitions.
#include "test_support.h"

using Macro = PreprocessorTest;

TEST_F(Macro, ObjectLike)
{
    EXPECT_TOKENS("#define N 42\nN\n", "42");
}

TEST_F(Macro, FunctionLike)
{
    EXPECT_TOKENS("#define ADD(a,b) a+b\nADD(2,3)\n", "2+3");
}

TEST_F(Macro, EmptyReplacementList)
{
    EXPECT_TOKENS("#define NOTHING\n[NOTHING]\n", "[]");
}

// §6.10.3.1: arguments are fully macro-expanded before substitution.
TEST_F(Macro, ArgumentsPrescanned)
{
    EXPECT_TOKENS(
        "#define ONE 1\n"
        "#define ADD(a,b) a+b\n"
        "ADD(ONE,ONE)\n",
        "1+1");
}

// §6.10.3.4p2: a macro is not re-expanded during rescan of its own expansion.
// f(1)(2) -> "1 f" then rescanning does not re-invoke f -> "1 f(2)".
TEST_F(Macro, NoRescanRecursion)
{
    EXPECT_TOKENS("#define f(x) x f\nf(1)(2)\n", "1 f(2)");
}

// A self-referential object-like macro expands to itself once (blue paint).
TEST_F(Macro, SelfReference)
{
    EXPECT_TOKENS("#define X X\nX\n", "X");
}

// §6.10.3.4p2: a name not replaced inside its own expansion is never replaced again,
// even where the expansion is an argument and is rescanned outside the macro.
TEST_F(Macro, PaintedNameStaysPaintedInArgument)
{
    EXPECT_TOKENS(R"(
#define f(x) x
#define A A+1
f(A) f(f(A)) f(f(f(A))) A
)",
                  "A+1 A+1 A+1 A+1");
}

TEST_F(Macro, PaintedNameMutualRecursion)
{
    EXPECT_TOKENS(R"(
#define g(x) [x]
#define A B
#define B A+1
g(A) g(B) A B
)",
                  "[A+1] [B+1] A+1 B+1");
}

// The painted name is function-like, and a '(' follows it only after substitution.
TEST_F(Macro, PaintedFunctionLikeNameInArgument)
{
    EXPECT_TOKENS(R"(
#define g(x) x
#define h(x) x h
g(h(1)(2)) h(3)
)",
                  "1 h(2) 3 h");
}

// The call opens inside A's expansion and closes after it: the argument leaves the
// expansion while it is being collected.
TEST_F(Macro, PaintedNameInCallClosedOutside)
{
    EXPECT_TOKENS(R"(
#define g(x) x
#define A g(A
A )
A ) end
)",
                  "A A end");
}

// Marks travel through pushback buffers: the arguments are long, and so is their expansion.
TEST_F(Macro, PaintedNamesInLongArguments)
{
    std::string args, want;
    for (int i = 0; i < 1000; ++i) {
        args += "A ";
        want += "[ A ] ";
    }
    const std::string defs =
        "#define f(x) x\n#define g(x) f(f(x)) f(x) f(f(f(x)))\n#define A [ A ]\n";
    EXPECT_TOKENS(defs + "g(" + args + ")\n", want + want + want);
}

// A function-like invocation may span several physical lines.
TEST_F(Macro, InvocationSpansLines)
{
    EXPECT_TOKENS(
        "#define ADD(a,b) a+b\n"
        "ADD(\n  10,\n  20\n)\n",
        "10+20");
}

// A bare mention of a function-like macro name (no '(') is not an invocation.
TEST_F(Macro, NameWithoutParensNotInvoked)
{
    EXPECT_TOKENS("#define F(x) x\nF\n", "F");
}

// A directive after the bare name is obeyed, and ends the search for the '('.
TEST_F(Macro, NameWithoutParensBeforeDirective)
{
    EXPECT_TOKENS(R"(
#define F(x) [x]
#if 1
F
#endif
(1) F

  # define Z 5
(Z)
#define ALIAS F
ALIAS
#undef F
(3)
end
)",
                  "F (1) F (5) F (3) end");
}

TEST_F(Macro, Undef)
{
    EXPECT_TOKENS("#define X 1\n#undef X\nX\n", "X");
}

// §6.10.3p2: an identical redefinition is permitted (no diagnostic).
TEST_F(Macro, IdenticalRedefinitionAllowed)
{
    EXPECT_TOKENS("#define M 1\n#define M 1\nM\n", "1");
}

// §6.10.3p2: an incompatible redefinition requires a diagnostic.
TEST_F(Macro, IncompatibleRedefinitionDiagnosed)
{
    EXPECT_PP_DIAGNOSES("#define M 1\n#define M 2\nM\n");
}

// §6.10.3p4: too few arguments to a function-like macro.
TEST_F(Macro, TooFewArgumentsDiagnosed)
{
    EXPECT_PP_DIAGNOSES("#define F(a,b) a b\nF(1)\n");
}

// §6.10.3p4: too many arguments to a function-like macro.
TEST_F(Macro, TooManyArgumentsDiagnosed)
{
    EXPECT_PP_DIAGNOSES("#define F(a) a\nF(1,2)\n");
}

// §6.10.3.1: an argument naming a function-like macro is not invoked by its prescan;
// the X-macro idiom calls it once substituted, and the text after the call survives.
TEST_F(Macro, FunctionLikeNameAsArgument)
{
    EXPECT_TOKENS("#define OPS(X) X(A) X(B)\n#define F(op) op,\nOPS(F) end\n", "A , B , end");
}

TEST_F(Macro, FunctionLikeNameAsArgumentThroughObjectMacro)
{
    EXPECT_TOKENS("#define OPS(X) X(A)\n#define F(op) op\n#define G F\nOPS( G )\nend\n", "A end");
}

// A pass-through argument naming a function-like macro is called by what follows.
TEST_F(Macro, FunctionLikeNameAsArgumentCalledAfter)
{
    EXPECT_TOKENS("#define H(x) x\n#define F(op) op\nH(F)(1)\n", "1");
}

// An X-macro table long enough to need many pushback buffers at once.
TEST_F(Macro, LongXMacroTable)
{
    std::string src = "#define OPS(X) \\\n";
    std::string want;
    for (int i = 0; i < 200; ++i) {
        src += "    X(N" + std::to_string(i) + ") \\\n";
        want += (i ? " N" : "N") + std::to_string(i) + " ,";
    }
    src += "\n#define F(op) op,\nOPS(F)\n";
    EXPECT_TOKENS(src, want);
}

// An argument that only # or ## takes, or none, is not expanded: a bad call in it is no
// error, as in GCC.
TEST_F(Macro, UnusedArgumentNotExpanded)
{
    EXPECT_TOKENS(R"(
#define ONE(x) x
#define NONE(x) none
#define STR(x) #x
#define SECOND(x, y) y
NONE(ONE(1,2)) STR(ONE(1,2)) SECOND(ONE(1,2), ONE(3))
)",
                  "none \"ONE(1,2)\" 3");
    EXPECT_PP_DIAGNOSES("#define ONE(x) x\nONE(ONE(1,2))\n");
}

// There is no option to let a macro expand in its own expansion.
TEST_F(Macro, NoRecursionOption)
{
    EXPECT_NE(Preprocess("x\n", { "-R" }).exit_code, 0);
}
