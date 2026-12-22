// C11 §6.10.4 (#line), §6.10.5 (#error), §6.10.6 (#pragma), §6.10.7 (null).
#include <sstream>

#include "test_support.h"

using LineControl    = PreprocessorTest;
using ErrorDirective = PreprocessorTest;
using Pragma         = PreprocessorTest;
using NullDirective  = PreprocessorTest;

// §6.10.4: #line sets the presumed line number and file name.
TEST_F(LineControl, SetsLineAndFile)
{
    EXPECT_TOKENS(
        "#line 100 \"foo.c\"\n"
        "__LINE__ __FILE__\n",
        "100 \"foo.c\"");
}

TEST_F(LineControl, SetsLineOnly)
{
    EXPECT_TOKENS(
        "#line 500\n"
        "__LINE__\n",
        "500");
}

// §6.10.4p5: the digit sequence / file name may be produced by macro expansion.
TEST_F(LineControl, MacroExpandedOperands)
{
    EXPECT_TOKENS(
        "#define WHERE 250\n"
        "#line WHERE\n"
        "__LINE__\n",
        "250");
}

// §6.10.4: the first operand must be a digit sequence; a non-numeric #line is a
// constraint violation and must prevent successful translation.
TEST_F(LineControl, NonDigitOperandDiagnosed)
{
    EXPECT_PP_DIAGNOSES("#line notanumber\n");
}

// The directive on the NEXT line is still a directive.  #line used to leave the
// scan pointer past its own newline, so the loop's fast scan for "\n#" walked
// over whatever came next and took it for text -- silently, and whatever it was.
// README.md, "A directive after #line".
TEST_F(LineControl, NextLineDirectiveNotSwallowed)
{
    EXPECT_TOKENS(
        "#line 11\n"
        "#define AA 7\n"
        "AA\n",
        "7");
}

// The shape that found it: b6yacc writes `# line N "file"' straight above the
// %{ ... %} block it copies out of a grammar, and cmd/lex/parser.y opens that
// block with an #include.
TEST_F(LineControl, NextLineIncludeNotSwallowed)
{
    EXPECT_TRUE(
        TokensAre("# line 11 \"gen.y\"\n"
                  "#include \"defs.h\"\n"
                  "TAG\n",
                  "ok", {}, { { "defs.h", "#define TAG ok\n" } }));
}

// §6.10.5: a #error not skipped by conditional inclusion prevents successful
// translation.
TEST_F(ErrorDirective, StopsTranslation)
{
    EXPECT_PP_DIAGNOSES("code\n#error deliberate failure\nmore\n");
}

// A #error inside a skipped group is inert.
TEST_F(ErrorDirective, SkippedErrorIsInert)
{
    EXPECT_TOKENS("#if 0\n#error not reached\n#endif\nOK\n", "OK");
}

// §6.10.6: an unrecognized #pragma is ignored (implementation-defined, but must
// not fail translation).
TEST_F(Pragma, UnknownPragmaAccepted)
{
    EXPECT_PP_OK("#pragma this is not a real pragma\nOK\n");
}

// §6.10.7: a # directive with nothing after it has no effect.
TEST_F(NullDirective, HasNoEffect)
{
    EXPECT_TOKENS("#\nOK\n#   \n", "OK");
}

// In assembly (__ASSEMBLER__ defined, as vcc does for a .S file) a '#' that starts no
// directive is a comment, dropped without a diagnostic as GCC does.
TEST_F(Pragma, AssemblerCommentLine)
{
    EXPECT_TRUE(TokensAre("# a comment\n    nop\n", "nop", { "-D__ASSEMBLER__" }));
}

TEST_F(Pragma, UndefinedControlInC)
{
    EXPECT_PP_DIAGNOSES("# a comment\n");
}

// Diagnostics name the file and the line of the directive, not the line after it.
using Diagnostic = PreprocessorTest;

TEST_F(Diagnostic, ErrorNamesDirectiveLine)
{
    Result r = Preprocess("x\n#error boom\ny\n");
    EXPECT_NE(r.exit_code, 0);
    EXPECT_NE(r.err.find("input.c:2: error: #error boom"), std::string::npos) << r.err;
}

// --color=always paints the location bold and the label red, as GCC does.
TEST_F(Diagnostic, Color)
{
    Result r = Preprocess("#error boom\n", { "--color=always" });
    EXPECT_NE(r.exit_code, 0);
    EXPECT_NE(r.err.find("input.c:1:\033[0m \033[1;31merror:\033[0m #error boom"),
              std::string::npos)
        << r.err;
    r = Preprocess("#error boom\n", { "--color=never" });
    EXPECT_NE(r.err.find("input.c:1: error: #error boom"), std::string::npos) << r.err;
}

TEST_F(Diagnostic, MissingIncludeNamesDirectiveLine)
{
    Result r = Preprocess("#include <no_such_header.h>\n");
    EXPECT_NE(r.exit_code, 0);
    EXPECT_NE(r.err.find("input.c:1: error: 'no_such_header.h' file not found"), std::string::npos)
        << r.err;
}

// An #if left open at the end of input is diagnosed where it starts.
TEST_F(Diagnostic, UnterminatedConditional)
{
    Result r = Preprocess("int x;\n#ifdef A\n#else\n#if 0\n");
    EXPECT_NE(r.exit_code, 0);
    EXPECT_NE(r.err.find("input.c:2: error: unterminated conditional directive"), std::string::npos)
        << r.err;
    EXPECT_NE(r.err.find("input.c:4: error: unterminated conditional directive"), std::string::npos)
        << r.err;
}

TEST_F(Diagnostic, MacroArgumentCounts)
{
    Result r = Preprocess("#define F(a, b) a + b\nF(1)\nF(1, 2, 3)\n");
    EXPECT_NE(r.err.find("input.c:2: error: macro 'F' requires 2 arguments, but only 1 given"),
              std::string::npos)
        << r.err;
    EXPECT_NE(r.err.find("input.c:3: error: macro 'F' passed 3 arguments, but takes just 2"),
              std::string::npos)
        << r.err;
}

TEST_F(Diagnostic, UnknownDirectiveNamed)
{
    Result r = Preprocess("#bogus x\n");
    EXPECT_NE(r.err.find("input.c:1: error: invalid preprocessing directive '#bogus'"),
              std::string::npos)
        << r.err;
}

// The exit status is 1 however many errors there are.
TEST_F(Diagnostic, ExitStatusIsOne)
{
    std::string src;
    for (int i = 0; i < 256; i++)
        src += "#error e\n";
    EXPECT_EQ(Preprocess(src).exit_code, 1);
}

// The number of the output line, counting from the last line marker, that holds `text`.
static int LineOf(const std::string &out, const std::string &text)
{
    std::istringstream is(out);
    std::string line;
    int num = 1;
    while (std::getline(is, line)) {
        if (line.compare(0, 2, "# ") == 0) {
            num = std::stoi(line.substr(2));
            continue;
        }
        if (line.find(text) != std::string::npos)
            return num;
        ++num;
    }
    return -1;
}

// The text after a macro call keeps its line, however many lines the call takes.
TEST_F(LineControl, LinesAfterMultiLineCall)
{
    const Result r = Preprocess(R"(#define F(x) [x]
F(1
+

2) here __LINE__
six __LINE__
F
(3 /* a
comment */ \
) F(F(4
)) eleven
twelve __LINE__
)");
    EXPECT_EQ(Normalize(r.out), Normalize("[1 + 2] here 5 six 6 [3] [ [4]] eleven twelve 12"));
    EXPECT_EQ(LineOf(r.out, "six"), 6);
    EXPECT_EQ(LineOf(r.out, "twelve"), 12);
}

TEST_F(LineControl, LinesAfterBareName)
{
    const Result r = Preprocess(R"(#define F(x) [x]
F

/* a
comment */ five
six __LINE__
F
#define Z
nine F)");
    EXPECT_EQ(Normalize(r.out), Normalize("F five six 6 F nine F"));
    EXPECT_EQ(LineOf(r.out, "five"), 5);
    EXPECT_EQ(LineOf(r.out, "six"), 6);
    EXPECT_EQ(LineOf(r.out, "nine"), 9);
}

// The lines owed for one call are not owed again for the next.
TEST_F(LineControl, LinesAfterCallThenBareName)
{
    const Result r = Preprocess("#define F(x) [x]\nF\n(1)\nF\nfive\n");
    EXPECT_EQ(LineOf(r.out, "five"), 5);
}

// A name at the end of a header is followed by the text after the #include.
TEST_F(LineControl, LinesAfterBareNameInHeader)
{
    const Result r = Preprocess("#include \"h.h\"\n\nthree __LINE__\nfour\n", {},
                                { { "h.h", "#define F(x) x\nF\n" } });
    EXPECT_EQ(Normalize(r.out), Normalize("F three 3 four"));
    EXPECT_EQ(LineOf(r.out, "three"), 3);
    EXPECT_EQ(LineOf(r.out, "four"), 4);
}

TEST_F(LineControl, LinesAfterDirectivesInCall)
{
    const Result r = Preprocess(R"(#define F(x) [x]
F(1
#if 0
no /* a
comment */
#else
+ 2
#endif
) nine __LINE__
ten __LINE__
F(
#line 50
) fifty __LINE__
next __LINE__
)");
    EXPECT_EQ(Normalize(r.out), Normalize("[1 + 2] nine 9 ten 10 [ ] fifty 50 next 51"));
    EXPECT_EQ(LineOf(r.out, "nine"), 9);
    EXPECT_EQ(LineOf(r.out, "ten"), 10);
    EXPECT_EQ(LineOf(r.out, "fifty"), 50);
    EXPECT_EQ(LineOf(r.out, "next"), 51);
}

TEST_F(LineControl, LinesAfterElif)
{
    const Result r = Preprocess("#if 0\none\ntwo\n#elif 1\nfive\n#endif\nseven\n");
    EXPECT_EQ(LineOf(r.out, "five"), 5);
    EXPECT_EQ(LineOf(r.out, "seven"), 7);
}
