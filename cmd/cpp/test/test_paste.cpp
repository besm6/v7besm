// C11 §6.10.3.3 — The ## (token paste) operator.
#include "test_support.h"

using Paste = PreprocessorTest;

TEST_F(Paste, IdentifierPaste) {
    EXPECT_TOKENS("#define C(a,b) a##b\nC(foo,bar)\n", "foobar");
}

// Pasting two pp-numbers yields a single pp-number token.
TEST_F(Paste, NumberPaste) {
    EXPECT_TOKENS("#define C(a,b) a##b\nC(12,34)\n", "1234");
}

// §6.10.3.3p2: an empty operand acts as a placemarker; the other operand
// survives unchanged.
TEST_F(Paste, EmptyLeftOperand) {
    EXPECT_TOKENS("#define C(a,b) a##b\n[C(,tail)]\n", "[tail]");
}

TEST_F(Paste, EmptyRightOperand) {
    EXPECT_TOKENS("#define C(a,b) a##b\n[C(head,)]\n", "[head]");
}

// Paste combined with rescanning: build an identifier then expand it.
TEST_F(Paste, ResultIsRescanned) {
    EXPECT_TOKENS(
        "#define VALUE 99\n"
        "#define C(a,b) a##b\n"
        "C(VAL,UE)\n",
        "99");
}

// §6.10.3.3p1: ## shall not occur at the start of a replacement list.
TEST_F(Paste, AtStartDiagnosed) {
    EXPECT_PP_DIAGNOSES("#define C(a) ##a\nC(1)\n");
}

// §6.10.3.3p1: ## shall not occur at the end of a replacement list.
TEST_F(Paste, AtEndDiagnosed) {
    EXPECT_PP_DIAGNOSES("#define C(a) a##\nC(1)\n");
}

// §6.10.3: an argument's leading and trailing white space is not part of it,
// so a '##' operand pastes without it.
TEST_F(Paste, OperandLosesEdgeWhiteSpace) {
    EXPECT_TOKENS("#define C(a, b) a##b\nC( x , 4 )\n", "x4");
}

// The argument-counting idiom: the count arrives after a ", " and is pasted.
TEST_F(Paste, CountedNameAfterSpacedComma) {
    EXPECT_TOKENS(
        "#define N(a, b, c, n, ...) B##n\n"
        "#define B(...) N(__VA_ARGS__, 3, 2, 1, 0)\n"
        "B(x, y) B(x)\n",
        "B2 B1");
}
