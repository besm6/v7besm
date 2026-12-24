// C11 §6.10.1 — Conditional inclusion.
#include "test_support.h"

using Conditional = PreprocessorTest;

TEST_F(Conditional, IfElifElse)
{
    EXPECT_TOKENS("#if 0\nA\n#elif 1\nB\n#else\nC\n#endif\n", "B");
}

TEST_F(Conditional, Nested)
{
    EXPECT_TOKENS(
        "#if 1\n"
        "  #if 0\nX\n  #else\nY\n  #endif\n"
        "#endif\n",
        "Y");
}

TEST_F(Conditional, IfdefIfndef)
{
    EXPECT_TOKENS(
        "#define M\n"
        "#ifdef M\nHAVE\n#endif\n"
        "#ifndef M\nMISSING\n#endif\n"
        "#ifndef N\nNO_N\n#endif\n",
        "HAVE\nNO_N");
}

// Both spellings of the `defined` operator, §6.10.1p1.
TEST_F(Conditional, DefinedBothForms)
{
    EXPECT_TOKENS(
        "#define M 1\n"
        "#if defined M && defined(M) && !defined X\nOK\n#endif\n",
        "OK");
}

// §6.10.1p4: identifiers remaining after macro expansion are replaced by 0.
TEST_F(Conditional, UndefinedIdentifierIsZero)
{
    EXPECT_TOKENS("#if 2+2==4 && UNDEFINED_NAME==0\nOK\n#endif\n", "OK");
}

// A representative slice of the integer-constant-expression operator set.
TEST_F(Conditional, Operators)
{
    EXPECT_TOKENS(
        "#if (1<<4) == 16 && (255 >> 4) == 15 && (6 & 3) == 2 && (1 | 4) == 5 "
        "&& (5 ^ 1) == 4 && (1 ? 2 : 3) == 2\nOK\n#endif\n",
        "OK");
}

// '&' binds tighter than '^', and '^' tighter than '|'.
TEST_F(Conditional, BitwisePrecedence)
{
    EXPECT_TOKENS("#if (1 | 1 ^ 1) == 1\nyes\n#else\nno\n#endif\n", "yes");
    EXPECT_TOKENS("#if (1 ^ 1 | 1) == 1\nyes\n#else\nno\n#endif\n", "yes");
    EXPECT_TOKENS("#if (1 ^ 1 & 0) == 1\nyes\n#else\nno\n#endif\n", "yes");
}

// Division by zero is an error only in an operand that is evaluated.
TEST_F(Conditional, UnevaluatedDivisionByZero)
{
    for (const char *e :
         { "!(0 && 1 / 0)", "1 || 1 % 0", "1 ? 1 : 1 / 0", "0 ? 1 / 0 : 1", "1 || (1 && 1 / 0)",
           "1 || (0 ? 2 : 1 / 0)", "!(defined(N) && 100 / N > 5)" }) {
        const Result r = Preprocess("#if " + std::string(e) + "\nyes\n#endif\n");
        EXPECT_EQ(r.exit_code, 0) << e;
        EXPECT_EQ(Normalize(r.out), "yes") << e;
    }
    for (const char *e : { "1 / 0", "1 && 1 / 0", "0 || 1 % 0", "1 ? 1 / 0 : 1", "0 ? 1 : 1 / 0",
                           "(0 && 1 / 0) || 1 / 0", "(1 || 1 / 0) && 1 / 0" }) {
        const Result r = Preprocess("#if " + std::string(e) + "\n#endif\n");
        EXPECT_NE(r.exit_code, 0) << e;
    }
}

// §6.10.1p4: character constants are permitted in the controlling expression.
TEST_F(Conditional, CharacterConstant)
{
    EXPECT_TOKENS("#if 'A' == 65\nOK\n#endif\n", "OK");
}

// A skipped group is not evaluated, so the division by zero is inert.
TEST_F(Conditional, SkippedGroupNotEvaluated)
{
    EXPECT_TOKENS("#if 0\n#if 1/0\n#endif\n#endif\nOK\n", "OK");
}

// §6.6: the controlling expression is an integer constant expression — a
// floating constant is a constraint violation.
TEST_F(Conditional, FloatingConstantDiagnosed)
{
    EXPECT_PP_DIAGNOSES("#if 1.5 > 1\nX\n#endif\n");
}

// Assignment is not permitted in a constant expression.
TEST_F(Conditional, AssignmentDiagnosed)
{
    EXPECT_PP_DIAGNOSES("#if (a = 1)\nX\n#endif\n");
}

// A -D definition on the command line activates a matching #ifdef branch.
TEST_F(Conditional, CommandLineDefineActivatesIfdef)
{
    EXPECT_TRUE(TokensAre("#ifdef FOO\nyes\n#else\nno\n#endif\n", "yes", { "-DFOO=1" }));
}

// §6.10.1p4: #if computes in intmax_t, so a constant wider than int keeps its value.
TEST_F(Conditional, WideConstants)
{
    EXPECT_TOKENS("#if 1099511627775L > 0x1000000 && 017777777777777 > 0x1000000\nyes\n#endif\n",
                  "yes");
    EXPECT_TOKENS("#if 0x7fffffffffffffff == 9223372036854775807\nyes\n#endif\n", "yes");
    EXPECT_TOKENS("#if (1LL << 40) / 3 == 366503875925\nyes\n#endif\n", "yes");
}

TEST_F(Conditional, HexDigits)
{
    EXPECT_TOKENS("#if 0xa == 10 && 0xFf == 255 && 0XABCDEF == 11259375\nyes\n#endif\n", "yes");
}

// ... or in uintmax_t when an operand is unsigned: by a 'u' suffix, or as a hex
// constant beyond intmax_t.
TEST_F(Conditional, UnsignedArithmetic)
{
    EXPECT_TOKENS("#if -1 < 0u\n#else\nyes\n#endif\n", "yes");
    EXPECT_TOKENS("#if -1 < 0\nyes\n#endif\n", "yes");
    EXPECT_TOKENS("#if 0xffffffffffffffff > 0 && 18446744073709551615u == -1\nyes\n#endif\n",
                  "yes");
    EXPECT_TOKENS("#if 10UL / 3lu == 3 && 7ull % 4 == 3 && +2 == 2\nyes\n#endif\n", "yes");
}

TEST_F(Conditional, IllegalOctalDigit)
{
    EXPECT_PP_DIAGNOSES("#if 09\n#endif\n");
}

// §6.10.1p4: a macro name left unexpanded in its own expansion is an identifier that
// remains after macro expansion, so 0.
TEST_F(Conditional, PaintedNameIsZero)
{
    EXPECT_TOKENS("#define A A\n#if A\nyes\n#else\nno\n#endif\n", "no");
    EXPECT_TOKENS("#define A B\n#define B A + 1\n#if A == 1 && B == 1\nyes\n#endif\n", "yes");
    EXPECT_TOKENS("#define A A\n#if defined A && defined(A) && !A\nyes\n#endif\n", "yes");
}

// §6.10.1p4: function-like macros are expanded in the controlling expression.
TEST_F(Conditional, FunctionLikeMacro)
{
    EXPECT_TOKENS(R"(
#define ID(x) x
#define ADD(a, b) ((a) + (b))
#define ZERO() 0
#if ID(1) == 1
one
#endif
#if ADD(ID(1), ADD(2, 3)) == 6 && ID(ID(2)) == 2 && !ZERO()
two
#endif
#if 0
#elif ADD (1, 1) == 2
three
#endif
end
)",
                  "one two three end");
}

TEST_F(Conditional, FunctionLikeMacroPaintedArgument)
{
    EXPECT_TOKENS("#define ID(x) x\n#define A A + 1\n#if ID(A) == 1\nyes\n#endif\n", "yes");
    // "defined" from an expansion is undefined behavior; as in GCC, it is the operator.
    EXPECT_TOKENS("#define ID(x) x\n#define A defined A\n#if ID(A)\nyes\n#endif\n", "yes");
}

// A function-like name without a '(' is no call, so 0; the '(' of the next line is not its.
TEST_F(Conditional, FunctionLikeNameWithoutParens)
{
    EXPECT_TOKENS(R"(
#define ID(x) x
#define ALIAS ID
#if ID == 0 && ALIAS(3) == 3 && !ALIAS
yes
#endif
#if !ID
(kept)
#endif
#if ID
no
#endif
ID(end)
)",
                  "yes (kept) end");
}

// A call has to end on the directive's line.
TEST_F(Conditional, FunctionLikeMacroUnterminated)
{
    EXPECT_PP_DIAGNOSES("#define ID(x) x\n#if ID(\n1)\n#endif\n");
    EXPECT_PP_DIAGNOSES("#define ID(x) x\n#if ID(1\n#endif\n");
    Result r = Preprocess("#define ID(x) x\n#if ID(1\nno\n#endif\nend\n");
    EXPECT_EQ(Normalize(r.out), "end");
}

// §6.10.3p11 leaves directives inside a macro call's arguments undefined; as in GCC, they
// are obeyed.
TEST_F(Conditional, DirectivesInArguments)
{
    const std::string defs = "#define F(x) [x]\n#define G(x, y) <x|y>\n";
    EXPECT_TOKENS(defs + "F(1\n#if 1\n2\n#endif\n)\n", "[1 2]");
    EXPECT_TOKENS(defs + "F(\n#if 0\n2 ) (\n#elif F\n3\n  #  else\n4\n#endif\n5) end\n",
                  "[4 5] end");
    EXPECT_TOKENS(defs + "G(1\n#ifdef F\n, 2)\n#else\n, 3)\n#endif\nend\n", "<1|2> end");
    EXPECT_TOKENS(defs + R"(G(
#if 0
#if 1
no
#else
no
#endif
#else
#if F
#else
yes
#endif
#endif
, F(
#ifndef F
no
#endif
)) end
)",
                  "<yes| [ ]> end");
    // A macro call in the directive itself does not disturb the one being read.
    EXPECT_TOKENS("#define ID(x) x\n" + defs + "F((1\n#if ID(ID((2))) == 2\n+ 2)\n#endif\n) end\n",
                  "[(1 + 2) ] end");
}

TEST_F(Conditional, DefinitionsInArguments)
{
    EXPECT_TOKENS(R"(
#define F(x) [x]
F(1
#define Z 5
Z)
F(2
#undef F
#define F(x) <x>
3) F(4)
)",
                  "[1 5] [2 3] <4>");
}

// GCC rejects an #include there too.
TEST_F(Conditional, IncludeInArgumentsDiagnosed)
{
    const std::string src = "#define F(x) [x]\nF(1\n#include \"h.h\"\n2)\nend\n";
    const Result r        = Preprocess(src, {}, { { "h.h", "7\n" } });
    EXPECT_NE(r.exit_code, 0);
    EXPECT_EQ(Normalize(r.out), "[ 1 2 ] end");
}

// An argument whose own expansion opens a call does not read on past the argument.
TEST_F(Conditional, CallUnterminatedInArgument)
{
    const Result r = Preprocess("#define F(x) [x]\n#define A F(1\nF(A) 2)\nend\n");
    EXPECT_NE(r.exit_code, 0);
    EXPECT_NE(r.out.find("2)\nend"), std::string::npos) << r.out;
}
