//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
#include "script/Token.hpp"
using namespace fbide::script;

namespace {

constexpr std::string_view kUseInteger = "use Integer, which has 64 bits";
constexpr std::string_view kUseString = "use String";
constexpr std::string_view kUseType = "use Type";
constexpr std::string_view kOnlyFields = "a Type has only fields";
constexpr std::string_view kNoPointers = "scripts have no pointers";
constexpr std::string_view kNoModules = "scripts have no modules";
constexpr std::string_view kNoJumps = "use loops and procedures";
constexpr std::string_view kNoDefaultTypes = "declare variables with Dim ... As";

constexpr std::array kWords {
    ReservedWord { "and", TokenKind::And, {} },
    ReservedWord { "andalso", TokenKind::AndAlso, {} },
    ReservedWord { "as", TokenKind::As, {} },
    ReservedWord { "boolean", TokenKind::TypeBoolean, {} },
    ReservedWord { "byref", TokenKind::ByRef, {} },
    ReservedWord { "byval", TokenKind::ByVal, {} },
    ReservedWord { "case", TokenKind::Case, {} },
    ReservedWord { "close", TokenKind::Close, {} },
    ReservedWord { "const", TokenKind::Const, {} },
    ReservedWord { "continue", TokenKind::Continue, {} },
    ReservedWord { "dim", TokenKind::Dim, {} },
    ReservedWord { "do", TokenKind::Do, {} },
    ReservedWord { "double", TokenKind::TypeDouble, {} },
    ReservedWord { "else", TokenKind::Else, {} },
    ReservedWord { "elseif", TokenKind::ElseIf, {} },
    ReservedWord { "end", TokenKind::End, {} },
    ReservedWord { "endif", TokenKind::EndIf, {} },
    ReservedWord { "eqv", TokenKind::Eqv, {} },
    ReservedWord { "erase", TokenKind::Erase, {} },
    ReservedWord { "exit", TokenKind::Exit, {} },
    ReservedWord { "false", TokenKind::False, {} },
    ReservedWord { "for", TokenKind::For, {} },
    ReservedWord { "function", TokenKind::Function, {} },
    ReservedWord { "get", TokenKind::Get, {} },
    ReservedWord { "if", TokenKind::If, {} },
    ReservedWord { "iif", TokenKind::IIf, {} },
    ReservedWord { "imp", TokenKind::Imp, {} },
    ReservedWord { "input", TokenKind::Input, {} },
    ReservedWord { "integer", TokenKind::TypeInteger, {} },
    ReservedWord { "is", TokenKind::Is, {} },
    ReservedWord { "lbound", TokenKind::LBound, {} },
    ReservedWord { "line", TokenKind::Line, {} },
    ReservedWord { "loop", TokenKind::Loop, {} },
    ReservedWord { "mod", TokenKind::Mod, {} },
    ReservedWord { "next", TokenKind::Next, {} },
    ReservedWord { "not", TokenKind::Not, {} },
    ReservedWord { "open", TokenKind::Open, {} },
    ReservedWord { "or", TokenKind::Or, {} },
    ReservedWord { "orelse", TokenKind::OrElse, {} },
    ReservedWord { "preserve", TokenKind::Preserve, {} },
    ReservedWord { "print", TokenKind::Print, {} },
    ReservedWord { "put", TokenKind::Put, {} },
    ReservedWord { "redim", TokenKind::ReDim, {} },
    ReservedWord { "return", TokenKind::Return, {} },
    ReservedWord { "seek", TokenKind::Seek, {} },
    ReservedWord { "select", TokenKind::Select, {} },
    ReservedWord { "shared", TokenKind::Shared, {} },
    ReservedWord { "shl", TokenKind::Shl, {} },
    ReservedWord { "shr", TokenKind::Shr, {} },
    ReservedWord { "step", TokenKind::Step, {} },
    ReservedWord { "string", TokenKind::TypeString, {} },
    ReservedWord { "sub", TokenKind::Sub, {} },
    ReservedWord { "then", TokenKind::Then, {} },
    ReservedWord { "to", TokenKind::To, {} },
    ReservedWord { "true", TokenKind::True, {} },
    ReservedWord { "type", TokenKind::Type, {} },
    ReservedWord { "ubound", TokenKind::UBound, {} },
    ReservedWord { "until", TokenKind::Until, {} },
    ReservedWord { "var", TokenKind::Var, {} },
    ReservedWord { "wend", TokenKind::Wend, {} },
    ReservedWord { "while", TokenKind::While, {} },
    ReservedWord { "write", TokenKind::Write, {} },
    ReservedWord { "xor", TokenKind::Xor, {} },

    // Words that would otherwise lead to messages that don't help.
    ReservedWord { "abstract", TokenKind::Refused, kOnlyFields },
    ReservedWord { "alias", TokenKind::Refused, kNoModules },
    ReservedWord { "any", TokenKind::Refused, "name the type" },
    ReservedWord { "asm", TokenKind::Refused, "scripts have no assembler" },
    ReservedWord { "byte", TokenKind::Refused, kUseInteger },
    ReservedWord { "cast", TokenKind::Refused, "use CInt, CDbl, CBool or Str" },
    ReservedWord { "class", TokenKind::Refused, kUseType },
    ReservedWord { "common", TokenKind::Refused, kNoModules },
    ReservedWord { "constructor", TokenKind::Refused, kOnlyFields },
    ReservedWord { "cptr", TokenKind::Refused, kNoPointers },
    ReservedWord { "declare", TokenKind::Refused, "it isn't needed, procedures can be called before their definition" },
    ReservedWord { "defbyte", TokenKind::Refused, kNoDefaultTypes },
    ReservedWord { "defdbl", TokenKind::Refused, kNoDefaultTypes },
    ReservedWord { "defint", TokenKind::Refused, kNoDefaultTypes },
    ReservedWord { "deflng", TokenKind::Refused, kNoDefaultTypes },
    ReservedWord { "defsng", TokenKind::Refused, kNoDefaultTypes },
    ReservedWord { "defstr", TokenKind::Refused, kNoDefaultTypes },
    ReservedWord { "delete", TokenKind::Refused, kNoPointers },
    ReservedWord { "destructor", TokenKind::Refused, kOnlyFields },
    ReservedWord { "enum", TokenKind::Refused, "use Const" },
    ReservedWord { "err", TokenKind::Refused, "use the result, as in If Open(...) <> 0 Then" },
    ReservedWord { "extends", TokenKind::Refused, "a Type can't be derived from another one" },
    ReservedWord { "extern", TokenKind::Refused, kNoModules },
    ReservedWord { "gosub", TokenKind::Refused, kNoJumps },
    ReservedWord { "goto", TokenKind::Refused, kNoJumps },
    ReservedWord { "let", TokenKind::Refused, "leave it out" },
    ReservedWord { "lock", TokenKind::Refused, "leave it out" },
    ReservedWord { "long", TokenKind::Refused, kUseInteger },
    ReservedWord { "longint", TokenKind::Refused, kUseInteger },
    ReservedWord { "namespace", TokenKind::Refused, kNoModules },
    ReservedWord { "new", TokenKind::Refused, kNoPointers },
    ReservedWord { "on", TokenKind::Refused, "an error stops the script" },
    ReservedWord { "operator", TokenKind::Refused, kOnlyFields },
    ReservedWord { "option", TokenKind::Refused, "scripts have no dialects" },
    ReservedWord { "overload", TokenKind::Refused, "give each procedure its own name" },
    ReservedWord { "pointer", TokenKind::Refused, kNoPointers },
    ReservedWord { "private", TokenKind::Refused, "leave it out" },
    ReservedWord { "procptr", TokenKind::Refused, kNoPointers },
    ReservedWord { "property", TokenKind::Refused, kOnlyFields },
    ReservedWord { "protected", TokenKind::Refused, kOnlyFields },
    ReservedWord { "ptr", TokenKind::Refused, kNoPointers },
    ReservedWord { "public", TokenKind::Refused, "leave it out" },
    ReservedWord { "resume", TokenKind::Refused, "an error stops the script" },
    ReservedWord { "scope", TokenKind::Refused, "use a procedure" },
    ReservedWord { "short", TokenKind::Refused, kUseInteger },
    ReservedWord { "single", TokenKind::Refused, "use Double" },
    ReservedWord { "sizeof", TokenKind::Refused, "use Len for text" },
    ReservedWord { "static", TokenKind::Refused, "use Dim Shared" },
    ReservedWord { "strptr", TokenKind::Refused, kNoPointers },
    ReservedWord { "swap", TokenKind::Refused, "use a third variable" },
    ReservedWord { "typeof", TokenKind::Refused, "use Var" },
    ReservedWord { "ubyte", TokenKind::Refused, kUseInteger },
    ReservedWord { "uinteger", TokenKind::Refused, kUseInteger },
    ReservedWord { "ulong", TokenKind::Refused, kUseInteger },
    ReservedWord { "ulongint", TokenKind::Refused, kUseInteger },
    ReservedWord { "union", TokenKind::Refused, kUseType },
    ReservedWord { "unlock", TokenKind::Refused, "scripts can't lock files" },
    ReservedWord { "unsigned", TokenKind::Refused, kUseInteger },
    ReservedWord { "ushort", TokenKind::Refused, kUseInteger },
    ReservedWord { "using", TokenKind::Refused, "scripts have no namespaces and no formats for Print" },
    ReservedWord { "varptr", TokenKind::Refused, kNoPointers },
    ReservedWord { "virtual", TokenKind::Refused, kOnlyFields },
    ReservedWord { "with", TokenKind::Refused, "repeat the name of the variable" },
    ReservedWord { "wstring", TokenKind::Refused, kUseString },
    ReservedWord { "zstring", TokenKind::Refused, kUseString },
};

} // namespace

auto fbide::script::reservedWords() -> std::span<const ReservedWord> {
    return kWords;
}

auto fbide::script::findReservedWord(const std::string_view word) -> const ReservedWord* {
    static const auto index = [] {
        std::unordered_map<std::string_view, const ReservedWord*> map;
        for (const auto& entry : kWords) {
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
