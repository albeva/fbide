//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
#pragma once
#include "pch.hpp"
#include "config/ThemeCategory.hpp"

namespace fbide::lexer {

/// Token types produced by the FreeBASIC lexer.
/// Keyword* kinds mirror the keyword-group categories in ThemeCategory.
enum class TokenKind {
#define CAT(NAME) NAME,
    DEFINE_THEME_KEYWORD_GROUPS(CAT)
#undef CAT
        Comment,        // ' single-line comment
    CommentBlock,       // /' nested multi-line comment '/
    String,             // "double-quoted string"
    UnterminatedString, // string missing closing quote
    Number,             // numeric literal (including &H, &O, &B prefixes)
    Preprocessor,       // #directive (entire line)
    Operator,           // punctuation and operators
    Identifier,         // any other word
    Whitespace,         // spaces and tabs
    Newline,            // line break
    Invalid,            // unrecognised input
};

/// True when `kind` is any of the keyword-group token kinds (excludes Identifier).
constexpr auto isKeywordToken(const TokenKind kind) noexcept -> bool {
    switch (kind) {
    case TokenKind::Keywords:
    case TokenKind::KeywordTypes:
    case TokenKind::KeywordOperators:
    case TokenKind::KeywordConstants:
    case TokenKind::KeywordLibrary:
    case TokenKind::KeywordCustom:
    case TokenKind::KeywordPP:
    case TokenKind::KeywordAsm1:
    case TokenKind::KeywordAsm2:
        return true;
    default:
        return false;
    }
}

/// True when `kind` is word-shaped: Identifier or any keyword kind.
constexpr auto isWordLike(const TokenKind kind) noexcept -> bool {
    return kind == TokenKind::Identifier || isKeywordToken(kind);
}

/// Structural keyword classification for autoindent and formatting.
enum class KeywordKind {
    None, // not a keyword
    // Block openers (require definition check — may be Declare'd)
    Sub,
    Function,
    Constructor,
    Destructor,
    Operator,
    Property,
    Do,
    While,
    For,
    With,
    Scope,
    Enum,
    Union,
    Select,
    Asm,
    Namespace,
    Extern,
    // Block closers
    End,
    Loop,
    Next,
    Wend,
    // Mid-block
    Else,
    ElseIf,
    Case,
    // Conditional
    If,
    Then,
    // Type
    Type,
    As,
    // Declaration
    Declare,
    // Access modifiers — `Private` / `Public` / `Protected` preceding a Sub /
    // Function / Type / etc. The block-dispatch code skips these (see
    // `isAccessModifier`) so the following keyword decides the structure (e.g.
    // `Private Sub Foo` opens a sub block). `Public:` (followed by a colon) is a
    // label inside a Type body and does not open a block; the colon-split /
    // non-word-after-modifier checks handle that case. Kept as three distinct
    // kinds so later passes can tell the modifiers apart.
    Private,
    Public,
    Protected,
    // Procedure qualifiers — `Const` / `Static` / `Virtual` preceding a Sub /
    // Function / ... (`Private Const Function Foo.Bar`, `Static Sub Main`).
    // Transparent to block dispatch like the access modifiers (see
    // `isTransparentPrefix`). On their own (`Const X = 1`, `Static x As
    // Integer`) the next word is not a structural keyword, so the line stays a
    // plain statement. `Abstract` is deliberately absent: abstract methods have
    // no body, so `Abstract Function` must never open a block.
    Const,
    Static,
    Virtual,
    // Early-exit statements (prevent following block keyword from opening a scope)
    Exit,
    Continue,
    // Preprocessor block openers
    PpIf,
    PpIfDef,
    PpIfNDef,
    PpMacro,
    // Preprocessor block closers
    PpEndIf,
    PpEndMacro,
    // Preprocessor mid-block
    PpElse,
    PpElseIf,
    PpElseIfDef,
    PpElseIfNDef,
    // Preprocessor non-block
    PpInclude,
    PpDefine,
    PpOther,
    // A keyword not structurally significant
    Other,
};

/// True when `kind` is an access modifier (`Private` / `Public` / `Protected`).
/// These are transparent prefixes of Sub / Function / Type / ... — block
/// dispatch skips them so the following keyword decides the structure.
constexpr auto isAccessModifier(const KeywordKind kind) noexcept -> bool {
    return kind == KeywordKind::Private
        || kind == KeywordKind::Public
        || kind == KeywordKind::Protected;
}

/// True when `kind` is a procedure qualifier (`Const` / `Static` / `Virtual`).
constexpr auto isProcedureQualifier(const KeywordKind kind) noexcept -> bool {
    return kind == KeywordKind::Const
        || kind == KeywordKind::Static
        || kind == KeywordKind::Virtual;
}

/// True when `kind` is a transparent statement prefix — an access modifier or
/// a procedure qualifier. Structural dispatch skips these so the following
/// keyword decides (`Private Const Function Foo` opens a function block).
constexpr auto isTransparentPrefix(const KeywordKind kind) noexcept -> bool {
    return isAccessModifier(kind) || isProcedureQualifier(kind);
}

/// Classification of symbol operators for formatting.
/// Only kinds the formatter actually branches on are enumerated; everything
/// else (compound assigns, shifts, comparisons, sigils) collapses to `Other`
/// and the formatter reads `Token::text` to recover the literal.
/// Keyword operators (And, Or, Mod, Shl, etc.) are identified by
/// TokenKind::Keyword3 and don't need OperatorKind — they always get binary
/// spacing.
enum class OperatorKind : std::uint8_t {
    None, // not a symbol operator

    // Punctuation / structural
    ParenOpen,    // (
    ParenClose,   // )
    BracketOpen,  // [
    BracketClose, // ]
    BraceOpen,    // {
    BraceClose,   // }
    Comma,        // ,
    Semicolon,    // ;
    Colon,        // :
    Dot,          // .
    Ellipsis3,    // ...
    Arrow,        // ->
    Question,     // ?
    Hash,         // # (file-number sigil / macro stringize)
    TokenPaste,   // ## (preprocessor argument concatenation)
    TypeSuffix,   // % & ! # $ directly after a name (x%, y&, s$)

    // Assignment
    Assign, // =

    // Arithmetic (binary)
    Add,      // + (binary)
    Subtract, // - (binary)
    Multiply, // * (binary)

    // Arithmetic (unary)
    Negate,      // - (unary)
    UnaryPlus,   // + (unary)
    AddressOf,   // @ (unary)
    Dereference, // * (unary)

    /// Catch-all for operators the formatter does not branch on
    /// (`<`, `<=`, `<<`, `<<=`, `==`, `<>`, `>>`, `>>=`, `^`, `\`, `&`,
    /// compound assignments, etc.). Token text carries the literal.
    Other,
};

/// A single token from the lexer.
/// `text` owns its contents — tokens are self-contained and outlive the source.
/// `verbatim` marks the token as residing inside a `' format off` region;
/// downstream transforms must preserve its original text unchanged.
struct Token final {
    TokenKind kind {};                              ///< Token category.
    KeywordKind keywordKind = KeywordKind::None;    ///< Structural keyword classification (None for non-keywords).
    OperatorKind operatorKind = OperatorKind::None; ///< Operator classification (None for non-operators).
    /// Original FBSciLexer style class for the source range this token came from.
    /// Reserved for debugging and future features. No consumer reads it today.
    ThemeCategory style = ThemeCategory::Default;
    bool verbatim = false; ///< True when this token resides in a `' format off` region.
    /// Set on Newline tokens whose preceding line ends with `_` line-continuation
    /// (FBSciLexer's `LineState::continueLine` bit). The formatter uses this to
    /// keep a logical statement intact across the physical newline.
    bool continuation = false;
    std::string text; ///< UTF-8 token text (owned).
    /// 0-based line number where the token starts in the original source.
    /// Populated by `StyleLexer::tokenise` via a single post-pass that walks
    /// the emitted tokens and increments on Newline. Default 0 for callers
    /// that construct tokens by hand (tests).
    int line = 0;
    /// 0-based byte offset of the token's start in the original source.
    /// Equals the Scintilla document position (UTF-8). Stamped by
    /// `StyleLexer::tokenise`; default 0 for hand-built tokens (tests).
    int pos = 0;
};

} // namespace fbide::lexer
