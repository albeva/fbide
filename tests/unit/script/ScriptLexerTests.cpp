//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
#include <gtest/gtest.h>
#include "script/Lexer.hpp"

using namespace fbide::script;

namespace {

struct Lexed {
    std::vector<Token> tokens;
    std::vector<Diagnostic> errors;
};

auto lex(const std::string_view source) -> Lexed {
    Lexed result;
    result.tokens = Lexer { source, result.errors }.tokenize();
    return result;
}

/// Kinds without the final `EndOfLine` and `EndOfFile`.
auto kinds(const std::string_view source) -> std::vector<TokenKind> {
    std::vector<TokenKind> result;
    for (const auto& token : lex(source).tokens) {
        result.push_back(token.kind);
    }
    result.resize(result.size() - 2);
    return result;
}

using enum TokenKind;
using Kinds = std::vector<TokenKind>;

} // namespace

TEST(ScriptLexerTests, ReservedWordsAreUniqueAndInLowerCase) {
    std::set<std::string_view> seen;
    for (const auto& word : reservedWords()) {
        EXPECT_TRUE(seen.insert(word.text).second) << word.text;
        EXPECT_EQ(toLower(word.text), word.text);
        EXPECT_EQ(word.kind == Refused, !word.hint.empty()) << word.text;
    }
}

TEST(ScriptLexerTests, IgnoresCaseOfWords) {
    EXPECT_EQ(kinds("dim DIM Dim diM dimension"), (Kinds { Dim, Dim, Dim, Dim, Name }));
}

TEST(ScriptLexerTests, KeepsNamesAsWritten) {
    const auto result = lex("MyName _private x1");
    EXPECT_EQ(result.tokens[0].text, "MyName");
    EXPECT_EQ(result.tokens[1].text, "_private");
    EXPECT_EQ(result.tokens[2].text, "x1");
}

TEST(ScriptLexerTests, AcceptsAllLineEnds) {
    EXPECT_EQ(kinds("a\nb\r\nc\rd"), (Kinds { Name, EndOfLine, Name, EndOfLine, Name, EndOfLine, Name }));
    EXPECT_EQ(lex("a\nb\r\nc\rd").tokens[6].position, (Position { .line = 4, .column = 1 }));
}

TEST(ScriptLexerTests, CountsColumnsInBytes) {
    const auto result = lex("\"\xC3\xB5\" x");
    EXPECT_EQ(result.tokens[1].position, (Position { .line = 1, .column = 6 }));
}

TEST(ScriptLexerTests, SkipsByteOrderMark) {
    const auto result = lex("\xEF\xBB\xBFx");
    EXPECT_TRUE(result.errors.empty());
    EXPECT_EQ(result.tokens[0].position, (Position { .line = 1, .column = 1 }));
}

TEST(ScriptLexerTests, SkipsComments) {
    EXPECT_EQ(kinds("1 ' one\nRem two\n3 rem three\nremark"), (Kinds { Integer, EndOfLine, EndOfLine, Integer, EndOfLine, Name }));
    EXPECT_EQ(kinds("1 /' a /' b '/ c '/ 2"), (Kinds { Integer, Integer }));
    EXPECT_EQ(kinds("1 /' a\n b '/ 2"), (Kinds { Integer, Integer }));
}

TEST(ScriptLexerTests, ReportsUnterminatedComment) {
    const auto result = lex("1\n  /' a /' b '/\n");
    ASSERT_EQ(result.errors.size(), 1U);
    EXPECT_EQ(result.errors[0].code, ErrorCode::UnterminatedComment);
    EXPECT_EQ(result.errors[0].position, (Position { .line = 2, .column = 3 }));
}

TEST(ScriptLexerTests, ContinuesLines) {
    EXPECT_EQ(kinds("1 _ ' first\n2"), (Kinds { Integer, Integer }));
    EXPECT_EQ(kinds("1 _\r\n2"), (Kinds { Integer, Integer }));
    EXPECT_EQ(kinds("1 _"), (Kinds { Integer }));
}

TEST(ScriptLexerTests, ReadsIntegers) {
    const auto value = [](const std::string_view source) {
        const auto result = lex(source);
        EXPECT_TRUE(result.errors.empty()) << source;
        EXPECT_EQ(result.tokens[0].kind, Integer) << source;
        return result.tokens[0].integer;
    };
    EXPECT_EQ(value("0"), 0);
    EXPECT_EQ(value("9223372036854775807"), std::numeric_limits<std::int64_t>::max());
    EXPECT_EQ(value("&hFF"), 255);
    EXPECT_EQ(value("&HffFFffFFffFFffFF"), -1);
    EXPECT_EQ(value("&o17"), 15);
    EXPECT_EQ(value("&b101"), 5);
}

TEST(ScriptLexerTests, ReadsDoubles) {
    const auto value = [](const std::string_view source) {
        const auto result = lex(source);
        EXPECT_TRUE(result.errors.empty()) << source;
        EXPECT_EQ(result.tokens[0].kind, Double) << source;
        return result.tokens[0].number;
    };
    EXPECT_EQ(value("1.5"), 1.5);
    EXPECT_EQ(value("1."), 1.0);
    EXPECT_EQ(value(".5"), 0.5);
    EXPECT_EQ(value("1e3"), 1000.0);
    EXPECT_EQ(value("1.5d2"), 150.0);
    EXPECT_EQ(value("1E-3"), 0.001);
    EXPECT_EQ(value("1e999"), std::numeric_limits<double>::infinity());
}

TEST(ScriptLexerTests, ReportsWrongNumbers) {
    const auto error = [](const std::string_view source) {
        const auto result = lex(source);
        EXPECT_EQ(result.errors.size(), 1U) << source;
        return result.errors.at(0).code;
    };
    EXPECT_EQ(error("9999999999999999999"), ErrorCode::NumberTooLarge);
    EXPECT_EQ(error("&h1FFFFFFFFFFFFFFFF"), ErrorCode::NumberTooLarge);
    EXPECT_EQ(error("1LL"), ErrorCode::InvalidNumber);
    EXPECT_EQ(error("1e"), ErrorCode::InvalidNumber);
    EXPECT_EQ(error("1 &17"), ErrorCode::InvalidNumber);
}

TEST(ScriptLexerTests, TellsAmpersandFromNumbers) {
    EXPECT_EQ(kinds("a &b"), (Kinds { Name, Ampersand, Name }));
    EXPECT_EQ(kinds("a&hello"), (Kinds { Name, Ampersand, Name }));
    EXPECT_EQ(kinds("a &= 1"), (Kinds { Name, AmpersandAssign, Integer }));
}

TEST(ScriptLexerTests, ReadsStrings) {
    EXPECT_EQ(lex(R"("a""b\n")").tokens[0].text, "a\"b\\n");
    EXPECT_EQ(lex(R"("")").tokens[0].text, "");
    EXPECT_EQ(lex(R"(!"a\tb\\ \65\&h42 \u00e9""")").tokens[0].text, "a\tb\\ AB \xC3\xA9\"");
    EXPECT_EQ(lex(R"(!"\r\n\"\&o101\&b1000001\u20AC")").tokens[0].text, "\r\n\"AA\xE2\x82\xAC");
}

TEST(ScriptLexerTests, ReportsWrongStrings) {
    const auto error = [](const std::string_view source) {
        const auto result = lex(source);
        EXPECT_EQ(result.errors.size(), 1U) << source;
        return result.errors.at(0);
    };
    EXPECT_EQ(error("\"abc\nx").code, ErrorCode::UnterminatedString);
    EXPECT_EQ(error("!\"abc\\").code, ErrorCode::UnterminatedString);
    EXPECT_EQ(error(R"(!"a\q")").code, ErrorCode::InvalidEscape);
    EXPECT_EQ(error(R"(!"a\q")").position.column, 4);
    EXPECT_EQ(error(R"(!"\300")").code, ErrorCode::InvalidEscape);
    EXPECT_EQ(error(R"(!"\ud83d")").code, ErrorCode::InvalidEscape);
    EXPECT_EQ(error(R"(!"\&hZ")").code, ErrorCode::InvalidEscape);
}

TEST(ScriptLexerTests, ReadsOperators) {
    EXPECT_EQ(kinds("+ - * / \\ ^ & = <> < > <= >="), (Kinds { Plus, Minus, Star, Slash, Backslash, Caret, Ampersand, Equal, NotEqual, Less, Greater, LessEqual, GreaterEqual }));
    EXPECT_EQ(kinds("+= -= *= /= \\= ^= &="), (Kinds { PlusAssign, MinusAssign, StarAssign, SlashAssign, BackslashAssign, CaretAssign, AmpersandAssign }));
    EXPECT_EQ(kinds("( ) { } , ; : . ... ?"), (Kinds { ParenOpen, ParenClose, BraceOpen, BraceClose, Comma, Semicolon, Colon, Dot, Ellipsis, Print }));
}

TEST(ScriptLexerTests, ReportsOtherCharactersOncePerLine) {
    const auto result = lex("a\n#include \"x\" @ $\n$ $\nb \xC3\xB5\n");
    ASSERT_EQ(result.errors.size(), 3U);
    EXPECT_EQ(result.errors[0].code, ErrorCode::Unsupported);
    EXPECT_NE(result.errors[0].message.find("preprocessor"), std::string::npos);
    EXPECT_EQ(result.errors[0].position, (Position { .line = 2, .column = 1 }));
    EXPECT_EQ(result.errors[1].code, ErrorCode::UnexpectedCharacter);
    EXPECT_EQ(result.errors[2].position, (Position { .line = 4, .column = 3 }));
}
