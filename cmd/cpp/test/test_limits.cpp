// C11 §5.2.4.1 — Minimum translation limits the implementation must support.
// The controlling expressions/definitions are generated so we exercise the
// mandated minimums rather than hand-written approximations.
#include <algorithm>
#include <string>

#include "test_support.h"

using Limits = PreprocessorTest;

// §5.2.4.1: 63 nesting levels of conditional inclusion.
TEST_F(Limits, ConditionalNesting63)
{
    const int depth = 63;
    std::string src;
    for (int i = 0; i < depth; ++i)
        src += "#if 1\n";
    src += "DEEP\n";
    for (int i = 0; i < depth; ++i)
        src += "#endif\n";
    EXPECT_TOKENS(src, "DEEP");
}

// §5.2.4.1: 4095 macro identifiers simultaneously defined in one preprocessing
// translation unit.
TEST_F(Limits, MacrosDefined4095)
{
    const int count = 4095;
    std::string src;
    for (int i = 0; i < count; ++i)
        src += "#define M" + std::to_string(i) + " " + std::to_string(i) + "\n";
    src += "M" + std::to_string(count - 1) + "\n"; // reference the last one
    EXPECT_TOKENS(src, std::to_string(count - 1));
}

// §5.2.4.1: 127 parameters in one macro definition (and invocation).
TEST_F(Limits, MacroParameters127)
{
    const int n = 127;
    std::string params, args;
    for (int i = 0; i < n; ++i) {
        if (i) {
            params += ",";
            args += ",";
        }
        params += "p" + std::to_string(i);
        args += std::to_string(i);
    }
    std::string src = "#define F(" + params + ") p" + std::to_string(n - 1) + "\n";
    src += "F(" + args + ")\n";
    EXPECT_TOKENS(src, std::to_string(n - 1)); // yields the last argument
}

// §5.2.4.1: 4095 characters in a logical source line.
TEST_F(Limits, LogicalLine4095)
{
    std::string literal(4200, 'a'); // comfortably over the 4095 minimum
    std::string src = "#define LONG \"" + literal + "\"\nLONG\n";
    EXPECT_TOKENS(src, "\"" + literal + "\"");
}

static std::string Repeat(const std::string &text, int count)
{
    std::string out;
    for (int i = 0; i < count; ++i)
        out += text;
    return out;
}

// Exactly one line of diagnostics, a nonzero status, and the text after the call intact.
static void ExpectOneError(const Result &r, const std::string &message)
{
    EXPECT_NE(r.exit_code, 0);
    EXPECT_NE(r.err.find(message), std::string::npos) << r.err.substr(0, 500);
    EXPECT_EQ(std::count(r.err.begin(), r.err.end(), '\n'), 1) << r.err.substr(0, 500);
    EXPECT_NE(r.out.find("\nend"), std::string::npos);
}

// Arguments longer than the preprocessor holds are one error, however long they are, and
// are not stored past the buffer.
TEST_F(Limits, ArgumentsTooLong)
{
    const std::string defs = "#define F(x) [x]\n#define G(x, y) <y>\n#define S(x) #x\n";
    const std::string text = Repeat("a+", 60000) + "1";
    ExpectOneError(Preprocess(defs + "F(" + text + ")\nend\n"),
                   "arguments of macro 'F' are too long");
    ExpectOneError(Preprocess(defs + "S(" + text + ")\nend\n"),
                   "arguments of macro 'S' are too long");
    ExpectOneError(Preprocess(defs + "G(" + text + ", 2)\nend\n"),
                   "arguments of macro 'G' are too long");
    // The painted name's mark takes room too.
    ExpectOneError(Preprocess("#define F(x) [x]\n#define A F(" + Repeat("A ", 3500) + "\nA " +
                              Repeat("b ", 60000) + ")\nend\n"),
                   "arguments of macro 'F' are too long");
    // Near the limit they still fit.
    const std::string fits = Repeat("a+", 4000) + "1";
    EXPECT_TOKENS(defs + "F(" + fits + ")\n", "[" + fits + "]");
}

TEST_F(Limits, TooManyArguments)
{
    const Result r = Preprocess("#define F(x) [x]\nF(1" + Repeat(",", 100000) + ")\nend\n");
    EXPECT_NE(r.exit_code, 0);
    EXPECT_LE(std::count(r.err.begin(), r.err.end(), '\n'), 3) << r.err.substr(0, 500);
    EXPECT_NE(r.out.find("\nend"), std::string::npos);
}

// Short arguments may expand to more than there is room for: an error, not lost text.
TEST_F(Limits, ExpandedArgumentsTooLong)
{
    const std::string defs =
        "#define E " + Repeat("e+", 1000) + "\n#define F(x) [x]\n#define G(x, y, z) <x|y|z>\n";
    ExpectOneError(Preprocess(defs + "F(" + Repeat("E ", 40) + ")\nend\n"),
                   "expanded arguments of macro 'F' are too long");
    ExpectOneError(Preprocess(defs + "G(" + Repeat("E ", 40) + ", 2, E)\nend\n"),
                   "expanded arguments of macro 'G' are too long");
}
