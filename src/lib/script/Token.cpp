//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
#include "script/Token.hpp"
using namespace fbide::script;

namespace {

constexpr std::array kWords {
    ReservedWord { "and", TokenKind::And },
    ReservedWord { "andalso", TokenKind::AndAlso },
    ReservedWord { "as", TokenKind::As },
    ReservedWord { "boolean", TokenKind::TypeBoolean },
    ReservedWord { "byref", TokenKind::ByRef },
    ReservedWord { "byval", TokenKind::ByVal },
    ReservedWord { "case", TokenKind::Case },
    ReservedWord { "close", TokenKind::Close },
    ReservedWord { "const", TokenKind::Const },
    ReservedWord { "continue", TokenKind::Continue },
    ReservedWord { "dim", TokenKind::Dim },
    ReservedWord { "do", TokenKind::Do },
    ReservedWord { "double", TokenKind::TypeDouble },
    ReservedWord { "else", TokenKind::Else },
    ReservedWord { "elseif", TokenKind::ElseIf },
    ReservedWord { "end", TokenKind::End },
    ReservedWord { "endif", TokenKind::EndIf },
    ReservedWord { "enum", TokenKind::Enum },
    ReservedWord { "eqv", TokenKind::Eqv },
    ReservedWord { "erase", TokenKind::Erase },
    ReservedWord { "err", TokenKind::Err },
    ReservedWord { "exit", TokenKind::Exit },
    ReservedWord { "false", TokenKind::False },
    ReservedWord { "for", TokenKind::For },
    ReservedWord { "function", TokenKind::Function },
    ReservedWord { "get", TokenKind::Get },
    ReservedWord { "goto", TokenKind::Goto },
    ReservedWord { "if", TokenKind::If },
    ReservedWord { "iif", TokenKind::IIf },
    ReservedWord { "imp", TokenKind::Imp },
    ReservedWord { "input", TokenKind::Input },
    ReservedWord { "integer", TokenKind::TypeInteger },
    ReservedWord { "is", TokenKind::Is },
    ReservedWord { "lbound", TokenKind::LBound },
    ReservedWord { "line", TokenKind::Line },
    ReservedWord { "loop", TokenKind::Loop },
    ReservedWord { "mod", TokenKind::Mod },
    ReservedWord { "namespace", TokenKind::Namespace },
    ReservedWord { "next", TokenKind::Next },
    ReservedWord { "not", TokenKind::Not },
    ReservedWord { "on", TokenKind::On },
    ReservedWord { "open", TokenKind::Open },
    ReservedWord { "or", TokenKind::Or },
    ReservedWord { "orelse", TokenKind::OrElse },
    ReservedWord { "preserve", TokenKind::Preserve },
    ReservedWord { "print", TokenKind::Print },
    ReservedWord { "put", TokenKind::Put },
    ReservedWord { "redim", TokenKind::ReDim },
    ReservedWord { "return", TokenKind::Return },
    ReservedWord { "seek", TokenKind::Seek },
    ReservedWord { "select", TokenKind::Select },
    ReservedWord { "shared", TokenKind::Shared },
    ReservedWord { "shl", TokenKind::Shl },
    ReservedWord { "shr", TokenKind::Shr },
    ReservedWord { "step", TokenKind::Step },
    ReservedWord { "string", TokenKind::TypeString },
    ReservedWord { "sub", TokenKind::Sub },
    ReservedWord { "then", TokenKind::Then },
    ReservedWord { "to", TokenKind::To },
    ReservedWord { "true", TokenKind::True },
    ReservedWord { "type", TokenKind::Type },
    ReservedWord { "ubound", TokenKind::UBound },
    ReservedWord { "until", TokenKind::Until },
    ReservedWord { "using", TokenKind::Using },
    ReservedWord { "var", TokenKind::Var },
    ReservedWord { "wend", TokenKind::Wend },
    ReservedWord { "while", TokenKind::While },
    ReservedWord { "write", TokenKind::Write },
    ReservedWord { "xor", TokenKind::Xor },
};

/// Words of FreeBASIC that would otherwise lead to messages that don't help.
struct RefusedWords {
    std::string_view hint;
    std::string_view words; ///< With a space between them.
};
constexpr std::array kRefused {
    RefusedWords { .hint = "use Integer, which has 64 bits", .words = "byte long longint short ubyte uinteger ulong ulongint unsigned ushort" },
    RefusedWords { .hint = "scripts have no pointers", .words = "cptr delete new pointer procptr ptr strptr varptr" },
    RefusedWords { .hint = "a Type has only fields", .words = "abstract constructor destructor operator property protected virtual" },
    RefusedWords { .hint = "declare variables with Dim ... As", .words = "defbyte defdbl defint deflng defsng defstr" },
    RefusedWords { .hint = "leave it out", .words = "let lock private public" },
    RefusedWords { .hint = "scripts have no modules", .words = "alias common extern" },
    RefusedWords { .hint = "use Type", .words = "class union" },
    RefusedWords { .hint = "use a Sub", .words = "gosub" },
    RefusedWords { .hint = "leave the error handler with Goto", .words = "resume" },
    RefusedWords { .hint = "use String", .words = "wstring zstring" },
    RefusedWords { .hint = "name the type", .words = "any" },
    RefusedWords { .hint = "scripts have no assembler", .words = "asm" },
    RefusedWords { .hint = "use CInt, CDbl, CBool or Str", .words = "cast" },
    RefusedWords { .hint = "it isn't needed, procedures can be called before their definition", .words = "declare" },
    RefusedWords { .hint = "a Type can't be derived from another one", .words = "extends" },
    RefusedWords { .hint = "scripts have no dialects", .words = "option" },
    RefusedWords { .hint = "give each procedure its own name", .words = "overload" },
    RefusedWords { .hint = "use a procedure", .words = "scope" },
    RefusedWords { .hint = "use Double", .words = "single" },
    RefusedWords { .hint = "use Len for text", .words = "sizeof" },
    RefusedWords { .hint = "use Dim Shared", .words = "static" },
    RefusedWords { .hint = "use a third variable", .words = "swap" },
    RefusedWords { .hint = "use Var", .words = "typeof" },
    RefusedWords { .hint = "scripts can't lock files", .words = "unlock" },
    RefusedWords { .hint = "repeat the name of the variable", .words = "with" },
};

} // namespace

auto fbide::script::reservedWords() -> const std::vector<ReservedWord>& {
    static const auto words = [] {
        std::vector<ReservedWord> all { kWords.begin(), kWords.end() };
        for (const auto& group : kRefused) {
            for (const auto word : std::views::split(group.words, ' ')) {
                all.push_back({ .text = std::string_view { word.begin(), word.end() }, .kind = TokenKind::Refused, .hint = group.hint });
            }
        }
        return all;
    }();
    return words;
}

auto fbide::script::findReservedWord(const std::string_view word) -> const ReservedWord* {
    static const auto index = [] {
        std::unordered_map<std::string_view, const ReservedWord*> map;
        for (const auto& entry : reservedWords()) {
            map.emplace(entry.text, &entry);
        }
        return map;
    }();
    const auto it = index.find(toLower(word));
    return it == index.end() ? nullptr : it->second;
}

auto fbide::script::toLower(const std::string_view text) -> std::string {
    std::string result { text };
    for (auto& ch : result) {
        if (ch >= 'A' && ch <= 'Z') {
            ch = static_cast<char>(ch - 'A' + 'a');
        }
    }
    return result;
}
