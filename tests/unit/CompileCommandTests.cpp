#include <gtest/gtest.h>
#include "compiler/CompileCommand.hpp"
using namespace fbide;

class CompileCommandTests : public testing::Test {};

// Default template: "<$fbc>" "<$file>"

TEST_F(CompileCommandTests, SimpleCommand) {
    const auto cmd = CompileCommand::makeDefault("main.bas");
    EXPECT_EQ(cmd.build(R"("<$fbc>" "<$file>")", "/usr/bin/fbc"), R"("/usr/bin/fbc" "main.bas")");
}

TEST_F(CompileCommandTests, EscapeInnerQuotes) {
    const auto cmd = CompileCommand::makeDefault(R"(say "hello".bas)");
    EXPECT_EQ(cmd.build(R"("<$fbc>" "<$file>")", "/usr/bin/fbc"), R"("/usr/bin/fbc" "say \"hello\".bas")");
}

TEST_F(CompileCommandTests, PreserveAlreadyEscapedQuotes) {
    const auto cmd = CompileCommand::makeDefault(R"(say \"hello\".bas)");
    EXPECT_EQ(cmd.build(R"("<$fbc>" "<$file>")", "/usr/bin/fbc"), R"("/usr/bin/fbc" "say \"hello\".bas")");
}

TEST_F(CompileCommandTests, PathsWithSpaces) {
    const auto cmd = CompileCommand::makeDefault("/home/user/My Projects/main.bas");
    EXPECT_EQ(cmd.build(R"("<$fbc>" "<$file>")", "/usr/local/bin/fbc"),
        R"("/usr/local/bin/fbc" "/home/user/My Projects/main.bas")");
}

TEST_F(CompileCommandTests, CustomTemplate) {
    const auto cmd = CompileCommand::makeDefault("main.bas");
    EXPECT_EQ(cmd.build("<$fbc> -v <$file>", "/usr/bin/fbc"), "/usr/bin/fbc -v main.bas");
}

TEST_F(CompileCommandTests, TemplateWithExtraFlags) {
    const auto cmd = CompileCommand::makeDefault("main.bas");
    EXPECT_EQ(cmd.build(R"("<$fbc>" -lang fb "<$file>")", "/usr/bin/fbc"),
        R"("/usr/bin/fbc" -lang fb "main.bas")");
}

// --- projects --------------------------------------------------------------

TEST_F(CompileCommandTests, ProjectArgumentsReplaceFileAndItsQuotes) {
    const auto cmd = CompileCommand::makeProject({ "-x", "bin/my app", "main.bas", "src/a.bas" });
    EXPECT_EQ(cmd.build(R"("<$fbc>" "<$file>")", "/my bin/fbc"), R"("/my bin/fbc" -x "bin/my app" main.bas src/a.bas)");
    EXPECT_EQ(cmd.build(R"(wrap "<$fbc>" -g <$file> -mt)", "fbc"), R"(wrap "fbc" -g -x "bin/my app" main.bas src/a.bas -mt)");
}

TEST_F(CompileCommandTests, ProjectArgumentsAreQuotedWhenNeeded) {
    const auto cmd = CompileCommand::makeProject({ "d (x86)/a.bas", "it's.bas", "a&b.bas", "", wxString::FromUTF8("\xC3\xA4.bas"), R"(say "hi".bas)" });
    EXPECT_EQ(cmd.build("<$file>", "fbc"), wxString::FromUTF8("\"d (x86)/a.bas\" \"it's.bas\" \"a&b.bas\" \"\" \"\xC3\xA4.bas\" ") + R"("say \"hi\".bas")");
}

TEST_F(CompileCommandTests, ProjectArgumentsWithBackslashes) {
    const auto quoted = [](const wxString& argument) { return CompileCommand::makeProject({ argument }).build("<$file>", "fbc"); };
#ifdef __WXMSW__
    // They only have a meaning in front of a quote.
    EXPECT_EQ(quoted(R"(a\b)"), R"(a\b)");
    EXPECT_EQ(quoted(R"(my inc\)"), R"("my inc\\")");
    EXPECT_EQ(quoted(R"(A="C:\x y\")"), R"("A=\"C:\x y\\\"")");
#else
    EXPECT_EQ(quoted(R"(a\b)"), R"("a\\b")");
    EXPECT_EQ(quoted(R"(my inc\)"), R"("my inc\\")");
    EXPECT_EQ(quoted(R"(A="\")"), R"("A=\"\\\"")");
#endif
}

TEST_F(CompileCommandTests, ArgumentsOutsideTheCodePage) {
    EXPECT_EQ(CompileCommand::makeProject({ "-x", "bin/app", "src\\a b.bas" }).findUnreadable(), "");
    // No code page has Japanese and Thai, except for UTF-8.
    const auto name = wxString::FromUTF8("\xE6\x97\xA5\xE0\xB8\x81.bas");
    const auto found = CompileCommand::makeProject({ "main.bas", name }).findUnreadable();
#ifdef __WXMSW__
    if (wxLocale::GetSystemEncoding() != wxFONTENCODING_UTF8) {
        EXPECT_EQ(found, name);
    }
#else
    EXPECT_EQ(found, "");
#endif
}

// --- extractIncludesAndDefines ---------------------------------------------

TEST_F(CompileCommandTests, IncludePaths_DefaultTemplateHasNone) {
    EXPECT_TRUE(CompileCommand::extractIncludesAndDefines(R"("<$fbc>" "<$file>")").includePaths.empty());
}

TEST_F(CompileCommandTests, IncludePaths_QuotedPathWithSpaces) {
    const auto paths = CompileCommand::extractIncludesAndDefines(R"("<$fbc>" "<$file>" -i "/opt/fb inc")").includePaths;
    ASSERT_EQ(paths.size(), 1U);
    EXPECT_EQ(paths[0], "/opt/fb inc");
}

TEST_F(CompileCommandTests, IncludePaths_MultipleInOrder) {
    const auto paths = CompileCommand::extractIncludesAndDefines(R"("<$fbc>" "<$file>" -i ./vendor/inc -i "/abs/two")").includePaths;
    ASSERT_EQ(paths.size(), 2U);
    EXPECT_EQ(paths[0], "./vendor/inc");
    EXPECT_EQ(paths[1], "/abs/two");
}

TEST_F(CompileCommandTests, IncludePaths_IgnoresOtherFlagsAndMetaTags) {
    const auto paths = CompileCommand::extractIncludesAndDefines(R"("<$fbc>" -lang fb "<$file>" -i inc -g)").includePaths;
    ASSERT_EQ(paths.size(), 1U);
    EXPECT_EQ(paths[0], "inc");
}

TEST_F(CompileCommandTests, IncludePaths_DanglingFlagIgnored) {
    EXPECT_TRUE(CompileCommand::extractIncludesAndDefines(R"("<$fbc>" "<$file>" -i)").includePaths.empty());
}

TEST_F(CompileCommandTests, IncludePaths_GluedFormNotParsed) {
    // fbc takes the path as a separate argument; the glued -i<path> form is
    // not valid fbc, so it must not be mistaken for an include directory.
    EXPECT_TRUE(CompileCommand::extractIncludesAndDefines(R"("<$fbc>" "<$file>" -i"/glued")").includePaths.empty());
}

TEST_F(CompileCommandTests, Defines_DefaultTemplateHasNone) {
    EXPECT_TRUE(CompileCommand::extractIncludesAndDefines(R"("<$fbc>" "<$file>")").defines.empty());
}

TEST_F(CompileCommandTests, Defines_NameOnly) {
    const auto defs = CompileCommand::extractIncludesAndDefines(R"("<$fbc>" "<$file>" -d DEBUG)").defines;
    ASSERT_EQ(defs.size(), 1U);
    EXPECT_EQ(defs[0], "debug"); // lowercased for the case-insensitive evaluator
}

TEST_F(CompileCommandTests, Defines_StripsValueSuffix) {
    const auto defs = CompileCommand::extractIncludesAndDefines(R"("<$fbc>" "<$file>" -d MYFLAG=1)").defines;
    ASSERT_EQ(defs.size(), 1U);
    EXPECT_EQ(defs[0], "myflag");
}

TEST_F(CompileCommandTests, Defines_MultipleInOrderIgnoringOtherFlags) {
    const auto defs = CompileCommand::extractIncludesAndDefines(R"("<$fbc>" -lang fb -d FOO "<$file>" -d BAR=2 -g)").defines;
    ASSERT_EQ(defs.size(), 2U);
    EXPECT_EQ(defs[0], "foo");
    EXPECT_EQ(defs[1], "bar");
}

TEST_F(CompileCommandTests, Defines_DanglingFlagIgnored) {
    EXPECT_TRUE(CompileCommand::extractIncludesAndDefines(R"("<$fbc>" "<$file>" -d)").defines.empty());
}

TEST_F(CompileCommandTests, ProjectArgumentsStandInPlaceOfTheFile) {
    const auto [paths, defines] = CompileCommand::extractIncludesAndDefines(
        R"("<$fbc>" -i a -d A "<$file>" -i c -d C)", { "-d", "TITLE=\"My app\"", "-i", "my inc", "main.bas" }
    );
    EXPECT_EQ(paths, (std::vector<std::filesystem::path> { "a", "my inc", "c" }));
    EXPECT_EQ(defines, (std::vector<std::string> { "a", "title", "c" }));
}

// --- extractTargetFlags ----------------------------------------------------

TEST_F(CompileCommandTests, TargetFlags) {
    using Flags = std::vector<wxString>;
    EXPECT_EQ(CompileCommand::extractTargetFlags(R"("<$fbc>" -g "<$file>")"), Flags {});
    EXPECT_EQ(
        CompileCommand::extractTargetFlags(R"("<$fbc>" -target linux -gen gcc "<$file>" -arch "aarch64" -target)"),
        (Flags { "-target", "linux", "-arch", "aarch64" })
    );
}

// --- tokenizeTemplate and joinTokens ---------------------------------------

TEST_F(CompileCommandTests, TokensSurviveJoining) {
    const std::vector<wxString> tokens { "inc", "third party/inc", "", "a\"b", "\"quoted\"", "\"", "C:\\dir\\", "tab\t" };
    EXPECT_EQ(CompileCommand::tokenizeTemplate(CompileCommand::joinTokens(tokens)), tokens);
    EXPECT_EQ(CompileCommand::joinTokens({ "inc", "third party/inc" }), R"(inc "third party/inc")");
    EXPECT_EQ(CompileCommand::joinTokens({}), "");
}

TEST_F(CompileCommandTests, QuotesMayStartInsideAToken) {
    const std::vector<wxString> expected { "TITLE=My app", "EMPTY=", "SAY=\"hi\"" };
    EXPECT_EQ(CompileCommand::tokenizeTemplate(R"(TITLE="My app" EMPTY="" "SAY=""hi""")"), expected);
}
