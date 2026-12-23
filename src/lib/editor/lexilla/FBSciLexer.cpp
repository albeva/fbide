//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
// ReSharper disable CppDFALocalValueEscapesFunction
#include "FBSciLexer.hpp"
#include "CharCategory.hpp"
// clang-format off
#include "Scintilla.h"
#include "SciLexer.h"
#include "StyleContext.h"
#include "OptionSet.h"
// clang-format on
using namespace fbide;

namespace {

// region ---------- Metadata ----------

struct OptionSet final : Lexilla::OptionSet<FBSciLexer::Options> {
    OptionSet() {
        DefineProperty("fold", &FBSciLexer::Options::fold);
    }
};
OptionSet kOptionSet; // NOLINT(*-throwing-static-initialization, *-err58-cpp, *-avoid-non-const-global-variables)

// endregion

} // namespace

// region ---------- Keyword tables ----------

namespace {

/// One classification map per lexing context (see `identifyKeyword`).
namespace KeywordTable {
    /// Transparent hash so identifiers can be looked up by `string_view` straight
    /// off the ident buffer — no temporary `std::string` per lookup.
    struct StringHash final {
        using is_transparent = void;
        [[nodiscard]] auto operator()(const std::string_view sv) const noexcept -> std::size_t {
            return std::hash<std::string_view> {}(sv);
        }
    };
    using KeywordMap = std::unordered_map<std::string, ThemeCategory, StringHash, std::equal_to<>>;

    KeywordMap kFreeBasic;    ///< Groups 0..5 — keywords in ordinary FB code.
    KeywordMap kPreprocessor; ///< Group 6 — directives valid as the first identifier after `#`.
    KeywordMap kAssembly;     ///< Groups 7..8 — keywords inside `asm` blocks.

    [[nodiscard]] auto getMap(const ThemeCategory cat) -> KeywordMap& {
        constexpr auto ppIdx = indexOfKeywordGroup(ThemeCategory::KeywordPP);
        const auto idx = indexOfKeywordGroup(cat);
        if (idx < ppIdx) {
            return kFreeBasic;
        }
        if (idx == ppIdx) {
            return kPreprocessor;
        }
        return kAssembly;
    }

    void clear() {
        kFreeBasic.clear();
        kPreprocessor.clear();
        kAssembly.clear();
    }

    void setWords(std::string words, const ThemeCategory cat) {
        auto& map = getMap(cat);

        // Lowercase the whole range once (ASCII A–Z, matching GetCurrentLowered)
        // so lookups are case-insensitive and word extraction can emplace
        // substrings directly — no per-word temporary or re-lowering.
        for (auto& ch : words) {
            ch = static_cast<char>(lowerCase(static_cast<unsigned char>(ch)));
        }

        std::size_t i = 0;
        while (i < words.size()) {
            while (i < words.size() && static_cast<unsigned char>(words[i]) <= ' ') {
                i++;
            }
            const std::size_t start = i;
            while (i < words.size() && static_cast<unsigned char>(words[i]) > ' ') {
                i++;
            }
            if (i > start) {
                map.emplace(words.substr(start, i - start), cat);
            }
        }
    }
} // namespace KeywordTable
} // namespace

// endregion

// region ---------- Scintilla Boilerplate ----------

FBSciLexer::FBSciLexer()
: DefaultLexer("freebasic", SCLEX_AUTOMATIC, nullptr, 0) {}

auto FBSciLexer::PropertySet(const char* key, const char* val) -> Sci_Position {
    if (kOptionSet.PropertySet(&m_options, key, val)) {
        return 0;
    }
    return -1;
}

auto FBSciLexer::Create() -> ILexer5* {
    return new FBSciLexer();
}

void FBSciLexer::setKeywords(const std::array<std::string, kThemeKeywordGroupsCount>& groups) {
    // Rebuild from scratch — setKeywords replaces the previous configuration
    // (settings change), it does not add to it.
    KeywordTable::clear();
    for (std::size_t idx = 0; idx < groups.size(); idx++) {
        KeywordTable::setWords(groups[idx], kThemeKeywordCategories[idx]);
    }
}

// endregion

// region ---------- Lexing ----------

void SCI_METHOD FBSciLexer::Lex(
    const Sci_PositionU startPos,
    const Sci_Position lengthDoc,
    const int initStyle,
    Scintilla::IDocument* pAccess
) {
    Lexilla::LexAccessor styler(pAccess);
    m_styler = &styler;
    styler.StartAt(startPos);
    styler.StartSegment(startPos);

    Lexilla::StyleContext sc(startPos, static_cast<Sci_PositionU>(lengthDoc), initStyle, styler);
    m_sc = &sc;

    // unknown line
    m_line = INVALID_LINE;

    for (; sc.More(); sc.Forward()) {
        using enum ThemeCategory;

        if (m_sc->atLineStart) {
            lexLineStart();
        }

        // Lex non-default states
        switch (sc.state) {
        case +Comment:
            lexComment();
            break;
        case +MultilineComment:
            lexMultilineComment();
            break;
        case +Number:
            lexNumber();
            break;
        case +StringOpen:
            lexStringOpen();
            break;
        case +Identifier:
            lexIdentifier();
            break;
        case +Operator:
            lexOperator();
            break;
        case +Preprocessor:
            // Run PP first so its atLineEnd branch transitions state back to
            // Default before the bottom-of-body atLineEnd handler picks up
            // the line. Without this, `\n` (or `\r\n`) at the end of a `#`
            // directive line stays styled Preprocessor and m_inPpBody bleeds
            // into the next line's bottom-of-body re-dispatch.
            lexPreprocessor();
            break;
        case +Error:
            if (isValidAfterNumOrWord(sc.ch)) {
                resetToDefault();
            }
            break;
        default:
            break;
        }

        // Bottom-of-body re-dispatch: when the switch handler transitions
        // state to Default or Preprocessor mid-iteration, run that state's
        // handler in the SAME iteration so the current char gets processed
        // by the new state machine. Without this, the for-loop's Forward
        // would advance past the current char with only a state-change
        // recorded, never invoking the new handler on it.
        if (sc.atLineEnd) {
            lexLineEnd();
        } else if (sc.state == +Default) {
            lexDefault();
        } else if (sc.state == +Preprocessor) {
            lexPreprocessor();
        }
    }

    m_sc = nullptr;
    m_styler = nullptr;
    sc.Complete();
}

void FBSciLexer::lexLineStart() noexcept {
    const auto newLine = m_sc->currentLine;

    // is the next line?
    if (newLine - 1 == m_line) {
        m_previousLineState = m_lineState;
    }
    // initial, or jumped ahead
    else if (newLine > 0) {
        m_previousLineState = LineState::fromInt(m_styler->GetLineState(newLine - 1));
    }
    // very first line
    else {
        m_previousLineState = {};
    }

    m_line = newLine;
    m_lineState = {};

    if (m_previousLineState.continueLine) {
        m_isFirst = m_previousLineState.isFirst;
        m_fieldAccess = m_previousLineState.fieldAccess;
        m_asmState = m_previousLineState.asmState;
    } else {
        m_isFirst = true;
        m_fieldAccess = false;
        // Block persists across non-continued lines. Undetermined persists
        // while we're still inside a multi-line block comment (the logical
        // line hasn't actually ended). Stmt and None reset.
        if (m_previousLineState.asmState == AsmState::Block) {
            m_asmState = AsmState::Block;
        } else if (m_previousLineState.asmState == AsmState::Undetermined
                   && m_previousLineState.commentNestLevel > 0) {
            m_asmState = AsmState::Undetermined;
        } else {
            m_asmState = AsmState::None;
        }
    }
    m_lineState.commentNestLevel = m_previousLineState.commentNestLevel;

    if (m_previousLineState.continuePP) {
        // Carry the directive-seen flag across `_` continuation and through
        // multi-line block comments so the first identifier rule survives:
        //   #  _
        //   /' comment '/  _
        //   include "x"
        // Here `include` is still the first identifier after `#`.
        m_ppDirectiveSeen = m_previousLineState.ppDirectiveSeen;
        if (m_lineState.commentNestLevel == 0) {
            m_inPpBody = true;
            m_sc->SetState(+ThemeCategory::Preprocessor);
        } else {
            m_lineState.continuePP = true;
        }
    } else {
        m_inPpBody = false;
        m_ppDirectiveSeen = false;
    }
}

void FBSciLexer::lexLineEnd() noexcept {
    // Resolve any pending asm-statement state at the end of the logical
    // line. The logical line is genuinely over only when there's no `_`
    // continuation AND we're not currently inside a multi-line comment
    // (which transparently spans physical lines without breaking the
    // statement). Resolution:
    //   Undetermined → Block (no significant content was found).
    //   Stmt         → None  (single-line statement is done).
    // Block persists; the `end asm` peek in identifyKeyword clears it.
    const bool logicalEol = !m_lineState.continueLine && m_lineState.commentNestLevel == 0;
    if (logicalEol) {
        if (m_asmState == AsmState::Undetermined) {
            m_asmState = AsmState::Block;
        } else if (m_asmState == AsmState::Stmt) {
            m_asmState = AsmState::None;
        }
    }

    m_lineState.isFirst = m_isFirst;
    m_lineState.fieldAccess = m_fieldAccess;
    m_lineState.asmState = m_asmState;
    m_lineState.ppDirectiveSeen = m_ppDirectiveSeen;
    m_styler->SetLineState(m_line, m_lineState.toInt());
}

void FBSciLexer::resetToDefault() noexcept {
    // Inside a `#`-directive body, the "default" return state is Preprocessor
    // so trailing whitespace and inter-token gaps stay PP-styled. At end of
    // the directive line the base state flips back to Default and the body
    // flag clears — the trailing newline must paint as Default so it doesn't
    // bleed PP styling into the next line.
    if (m_inPpBody) {
        if (m_sc->atLineEnd) {
            m_inPpBody = false;
            m_sc->SetState(+ThemeCategory::Default);
        } else {
            m_sc->SetState(+ThemeCategory::Preprocessor);
        }
    } else {
        m_sc->SetState(+ThemeCategory::Default);
    }
    m_isFirst = false;
}

auto FBSciLexer::canAccessMember() const noexcept -> bool {
    using enum ThemeCategory;
    const auto st = m_sc->state;
    if (st == +Comment) {
        return m_lineState.continueLine;
    }
    return st == +Identifier || st == +MultilineComment;
}

void FBSciLexer::lexDefault() noexcept {
    using enum ThemeCategory;

    // white space
    if (isSpace(m_sc->ch)) {
        return;
    }

    // single line comment
    if (m_sc->ch == '\'') {
        m_sc->SetState(+Comment);
    }
    // multi line comment
    else if (m_sc->ch == '/' && m_sc->chNext == '\'') {
        m_sc->SetState(+MultilineComment);
        m_sc->Forward();
        m_lineState.commentNestLevel++;
    }
    // preprocessor? operator?
    else if (m_sc->ch == '#') {
        m_sc->SetState(m_isFirst ? +Preprocessor : +Operator);
    }
    // .
    else if (m_sc->ch == '.') {
        if (isDigit(m_sc->chNext)) {
            m_numberForm = NumberForm::Fraction;
            m_sc->SetState(+Number);
        } else if (m_sc->chNext == '.') {
            m_sc->SetState(+Operator);
            m_sc->Forward();
            if (m_sc->chNext == '.') {
                m_sc->Forward();
                if (m_sc->chNext == '.') {
                    m_sc->ChangeState(+Error);
                    while (m_sc->chNext == '.') {
                        m_sc->Forward();
                    }
                }
            }
        } else {
            m_sc->SetState(+Operator);
            // Not field access when an operator follows: `.(` etc. is not member
            // access (issue #112). Anything non-operator (identifier, whitespace,
            // `_`) still arms it, so continuation/comment tracking via
            // canAccessMember is unchanged.
            m_fieldAccess = !isOperator(m_sc->chNext);
            return; // short circuit!
        }
    }
    // ->
    else if (m_sc->ch == '-' && m_sc->chNext == '>') {
        m_sc->SetState(+Operator);
        m_sc->Forward();                           // consume '>'; chNext is now the char after "->"
        m_fieldAccess = !isOperator(m_sc->chNext); // see the `.` case (issue #112)
        return;                                    // short circuit!
    }
    // Numbers
    else if (isDigit(m_sc->ch)) {
        m_numberForm = NumberForm::Decimal;
        m_sc->SetState(+Number);
    }
    // number format?
    else if (m_sc->ch == '&') {
        const auto lcn = fastUnsafeLowerCase(m_sc->chNext);
        if (lcn == 'h') {
            m_numberForm = NumberForm::Hexadecimal;
            m_sc->SetState(+Number);
            m_sc->Forward();
        } else if (lcn == 'o') {
            m_numberForm = NumberForm::Octal;
            m_sc->SetState(+Number);
            m_sc->Forward();
        } else if (lcn == 'b') {
            m_numberForm = NumberForm::Binary;
            m_sc->SetState(+Number);
            m_sc->Forward();
        } else {
            m_sc->SetState(+Operator);
        }
    }
    // !"string literal"
    else if (m_sc->ch == '!' && m_sc->chNext == '"') {
        m_slashEscapableString = true;
        m_sc->SetState(+StringOpen);
        m_sc->Forward();
    }
    // $"string literal"
    else if (m_sc->ch == '$' && m_sc->chNext == '"') {
        m_sc->SetState(+StringOpen);
        m_sc->Forward();
    }
    // operators
    else if (isOperator(m_sc->ch)) {
        m_sc->SetState(+Operator);
    }
    // line continuation
    else if (m_sc->ch == '_' && !isIdentifier(m_sc->chNext)) {
        m_lineState.continueLine = true;
        m_sc->SetState(+Comment);
    }
    // identifier
    else if (isIdentifier(m_sc->ch)) {
        m_sc->SetState(+Identifier);
    }
    // String literal
    else if (m_sc->ch == '"') {
        m_sc->SetState(+StringOpen);
    }

    if (m_fieldAccess && !canAccessMember()) {
        m_fieldAccess = false;
    }

    // First significant token after `asm` keyword promotes to a single-line
    // statement; logical EOL while still Undetermined promotes to Block
    // (handled in lexLineEnd). Comments / continuation / whitespace do not
    // promote — they leave m_asmState alone.
    if (m_asmState == AsmState::Undetermined) {
        using enum ThemeCategory;
        switch (m_sc->state) {
        case +Identifier:
        case +Number:
        case +StringOpen:
        case +Operator:
            m_asmState = AsmState::Stmt;
            break;
        default:
            break;
        }
    }
}

void FBSciLexer::lexComment() const noexcept {
    if (m_sc->atLineEnd) {
        m_sc->SetState(+ThemeCategory::Default); // no reset!
    }
}

void FBSciLexer::lexMultilineComment() noexcept {
    switch (m_sc->ch) {
    case '\'':
        if (m_sc->chNext == '/') {
            m_sc->Forward();
            m_lineState.commentNestLevel--;
            if (m_lineState.commentNestLevel == 0) {
                if (m_lineState.continuePP) {
                    m_sc->ForwardSetState(+ThemeCategory::Preprocessor);
                    m_lineState.continuePP = false;
                } else {
                    m_sc->ForwardSetState(+ThemeCategory::Default); // no reset!
                }
            }
        }
        break;
    case '/':
        if (m_sc->chNext == '\'') {
            m_sc->Forward();
            m_lineState.commentNestLevel++;
        }
        break;
    default:
        break;
    }
}

void FBSciLexer::lexNumber() noexcept {
    const auto finish = [&] {
        if (isValidAfterNumOrWord(m_sc->ch)) {
            if (m_inPpBody) {
                m_sc->ChangeState(+ThemeCategory::NumberPP);
            }
            resetToDefault();
        } else {
            m_sc->ChangeState(+ThemeCategory::Error);
        }
    };

    // %, &, u[l[l]], l[l]
    const auto integralSuffixes = [&] {
        const auto lc = fastUnsafeLowerCase(m_sc->ch);
        if (m_sc->ch == '%' || m_sc->ch == '&') {
            m_sc->Forward();
        } else if (lc == 'u') {
            m_sc->Forward();
            if (fastUnsafeLowerCase(m_sc->ch) == 'l') {
                m_sc->Forward();
                if (fastUnsafeLowerCase(m_sc->ch) == 'l') {
                    m_sc->Forward();
                }
            }
        } else if (lc == 'l') {
            m_sc->Forward();
            if (fastUnsafeLowerCase(m_sc->ch) == 'l') {
                m_sc->Forward();
            }
        }
        finish();
    };

    // !, #, F, D
    const auto fpSuffixes = [&] {
        const auto lc = fastUnsafeLowerCase(m_sc->ch);
        if (m_sc->ch == '!' || m_sc->ch == '#' || lc == 'f' || lc == 'd') {
            m_sc->Forward();
        }
        finish();
    };

    // Try to enter exponent: (D|E)[+|-]
    const auto tryExponent = [&] -> bool {
        const auto lc = fastUnsafeLowerCase(m_sc->ch);
        if ((lc == 'e' || lc == 'd') && (isDigit(m_sc->chNext) || m_sc->chNext == '+' || m_sc->chNext == '-')) {
            m_numberForm = NumberForm::Exponent;
            m_sc->Forward();
            if (m_sc->ch == '+' || m_sc->ch == '-') {
                m_sc->Forward();
            }
            return true;
        }
        return false;
    };

    switch (m_numberForm) {
    case NumberForm::Decimal:
        if (m_sc->ch == '.') {
            m_numberForm = NumberForm::Fraction;
        } else if (!isDigit(m_sc->ch)) {
            if (!tryExponent()) {
                const auto lc = fastUnsafeLowerCase(m_sc->ch);
                if (m_sc->ch == '!' || m_sc->ch == '#' || lc == 'f' || lc == 'd') {
                    m_sc->Forward();
                    finish();
                } else {
                    integralSuffixes();
                }
            }
        }
        break;
    case NumberForm::Fraction:
        if (!isDigit(m_sc->ch)) {
            if (!tryExponent()) {
                fpSuffixes();
            }
        }
        break;
    case NumberForm::Exponent:
        if (!isDigit(m_sc->ch)) {
            fpSuffixes();
        }
        break;
    case NumberForm::Hexadecimal:
        if (!isHexDigit(m_sc->ch)) {
            integralSuffixes();
        }
        break;
    case NumberForm::Octal:
        if (!isOctDigit(m_sc->ch)) {
            integralSuffixes();
        }
        break;
    case NumberForm::Binary:
        if (!isBinDigit(m_sc->ch)) {
            integralSuffixes();
        }
        break;
    }
}

void FBSciLexer::lexStringOpen() noexcept {
    // closing string
    if (m_sc->ch == '"') {
        m_sc->Forward();
        if (m_sc->ch == '\"') {
            return;
        }
        m_sc->ChangeState(m_inPpBody ? +ThemeCategory::StringPP : +ThemeCategory::String);
        resetToDefault();
        m_slashEscapableString = false;
    } else if (m_sc->ch == '\\' && m_sc->chNext == '\"' && m_slashEscapableString) {
        m_sc->Forward();
    } else if (m_sc->atLineEnd) {
        m_sc->SetState(+ThemeCategory::Default); // no reset
        m_slashEscapableString = false;
    }
}

auto FBSciLexer::currentIsKeyword() noexcept -> bool {
    m_sc->GetCurrentLowered(m_identBuffer.data(), m_identBuffer.size());
    const bool asmContext = m_asmState != AsmState::None;
    const KeywordTable::KeywordMap& map = asmContext ? KeywordTable::kAssembly : KeywordTable::kFreeBasic;
    return map.contains(std::string_view { m_identBuffer.data() });
}

void FBSciLexer::lexIdentifier() noexcept {
    if (!isIdentifier(m_sc->ch)) {
        // `name:` at the start of a line is a goto label. A label can never be
        // a keyword, so `Public:` / `Private:` / `Protected:` — the visibility
        // labels of a Type body — keep keyword styling and let `:` style as an
        // operator.
        if (m_sc->ch == ':' && m_isFirst && !currentIsKeyword()) {
            m_sc->Forward();
            m_sc->ChangeState(+ThemeCategory::Label);
        } else if (m_fieldAccess) {
            m_fieldAccess = false;
        } else {
            if (!identifyKeyword()) {
                return;
            }
        }
        resetToDefault();
    }
}

auto FBSciLexer::identifyKeyword() noexcept -> bool {
    m_sc->GetCurrentLowered(m_identBuffer.data(), m_identBuffer.size());
    if (strcmp("rem", m_identBuffer.data()) == 0) {
        m_sc->ChangeState(+ThemeCategory::Comment);
        return m_sc->atLineEnd;
    }

    if (m_isFirst) {
        if (m_asmState == AsmState::Block) {
            // "end asm" terminates the block. Peek past the trailing
            // whitespace to confirm "asm" follows as a separate token, so
            // bare "end" (not a valid FB statement in asm, but guard anyway)
            // or something like "endasm" does not exit the block early.
            if (strcmp("end", m_identBuffer.data()) == 0) {
                auto pos = static_cast<Sci_Position>(m_sc->currentPos);
                while (true) {
                    const char ch = m_styler->SafeGetCharAt(pos, '\0');
                    if (ch != ' ' && ch != '\t') {
                        break;
                    }
                    pos++;
                }
                if (fastUnsafeLowerCase(m_styler->SafeGetCharAt(pos, '\0')) == 'a'
                    && fastUnsafeLowerCase(m_styler->SafeGetCharAt(pos + 1, '\0')) == 's'
                    && fastUnsafeLowerCase(m_styler->SafeGetCharAt(pos + 2, '\0')) == 'm'
                    && !isIdentifier(static_cast<unsigned char>(m_styler->SafeGetCharAt(pos + 3, '\0')))) {
                    m_asmState = AsmState::None;
                }
            }
        } else if (m_asmState == AsmState::None && strcmp("asm", m_identBuffer.data()) == 0) {
            // Defer the block-vs-single-line decision until logical EOL.
            // Undetermined steers wordlist selection until then; lexLineEnd
            // promotes to Block when no significant content follows, or the
            // first content token below promotes to Stmt.
            m_asmState = AsmState::Undetermined;
            m_sc->ChangeState(+ThemeCategory::Keywords);
            return true;
        }
    }

    // asm blocks classify against the asm map; everything else against the
    // normal-code map. KeywordPP is never consulted here (only in
    // lexPreprocessor) — same partition the old per-group range enforced.
    const bool asmContext = m_asmState != AsmState::None;
    const KeywordTable::KeywordMap& map = asmContext ? KeywordTable::kAssembly : KeywordTable::kFreeBasic;
    if (const auto it = map.find(std::string_view { m_identBuffer.data() }); it != map.end()) {
        m_sc->ChangeState(+it->second);
    }
    return true;
}

void FBSciLexer::lexOperator() noexcept {
    // Operators normally merge into one styled run; that's harmless (Scintilla
    // styles per byte, so "<=" looks the same either way) and keeps the last
    // operator on a line styled correctly — the run is flushed at EOL rather
    // than relying on the Default re-dispatch, which doesn't fire at line end.
    //
    // But an operator must not swallow a following numeric literal whose prefix
    // is itself an operator character: '&' before h/o/b (hex/oct/bin) or '.'
    // before a digit (fraction). Issue #111: ",&h32" must lex as ',' then
    // "&h32", not ",&" then "h32". Such a literal always has a lookahead char,
    // so breaking the run here is safe — the re-dispatch below runs on it.
    const auto lcn = fastUnsafeLowerCase(m_sc->chNext);
    const bool startsNumber = (m_sc->ch == '&' && (lcn == 'h' || lcn == 'o' || lcn == 'b'))
                           || (m_sc->ch == '.' && isDigit(m_sc->chNext));
    // `!` / `$` immediately before a quote are string-literal prefixes
    // (!"escaped", $"non-escaped"), not operators. Without breaking the run the
    // sigil merges into the preceding operator (e.g. `(!"x"`) and is later split
    // off the string (`( ! "x"`) by the formatter (issue #128). Like the number
    // case there is always a lookahead char, so the re-dispatch below is safe.
    const bool startsString = (m_sc->ch == '!' || m_sc->ch == '$') && m_sc->chNext == '"';
    if (!isOperator(m_sc->ch) || startsNumber || startsString) {
        if (m_inPpBody) {
            m_sc->ChangeState(+ThemeCategory::OperatorPP);
        }
        resetToDefault();
    }
}

void FBSciLexer::lexPreprocessor() noexcept {
    using enum ThemeCategory;

    m_inPpBody = true;

    if (m_sc->atLineEnd) {
        m_inPpBody = false;
        m_sc->SetState(+Default); // no reset
        return;
    }

    // continuation `_` — but not a `##_##` token-paste operand, where the
    // underscore is a literal identifier character being concatenated
    // (`A##_##B` → `A_B`), not a line continuation (issue #115).
    if (m_sc->ch == '_'
        && not isIdentifier(m_sc->chPrev)
        && not isIdentifier(m_sc->chNext)
        && not(m_sc->chPrev == '#' && m_sc->GetRelative(-2) == '#'
               && m_sc->chNext == '#' && m_sc->GetRelative(2) == '#')) {
        m_lineState.continuePP = true;
        m_sc->SetState(+Comment);
        return;
    }

    // single-line comment `'`
    if (m_sc->ch == '\'') {
        m_sc->SetState(+Comment);
        return;
    }

    // nested block comment `/'`
    if (m_sc->ch == '/' && m_sc->chNext == '\'') {
        m_lineState.continuePP = true;
        m_sc->SetState(+MultilineComment);
        m_sc->Forward();
        m_lineState.commentNestLevel++;
        return;
    }

    // whitespace stays Preprocessor
    if (isSpace(m_sc->ch)) {
        if (m_sc->state != +Preprocessor) {
            m_sc->SetState(+Preprocessor);
        }
        return;
    }

    // numeric literal (decimal start) — must precede the identifier check,
    // since `isIdentifier` also accepts digits.
    if (isDigit(m_sc->ch)) {
        m_numberForm = NumberForm::Decimal;
        m_sc->SetState(+Number);
        return;
    }

    // `.` followed by digit → fractional number
    if (m_sc->ch == '.' && isDigit(m_sc->chNext)) {
        m_numberForm = NumberForm::Fraction;
        m_sc->SetState(+Number);
        return;
    }

    // identifier — accumulate, then classify against KeywordPP wordlist;
    // matched directives / modifiers paint as KeywordPP, everything else
    // paints as IdentifierPP. The internal Forward loop leaves `sc` on the
    // first non-identifier char of the body, which must still be dispatched
    // by the same iteration (the main loop will only advance past it once);
    // fall through to the digit / operator / string / etc. branches below
    // instead of returning, so chars like `(` after `LOG` are routed to
    // their proper state machine.
    if (isIdentifier(m_sc->ch)) {
        m_sc->SetState(+Preprocessor);
        while (isIdentifier(m_sc->ch) && m_sc->More()) {
            m_sc->Forward();
        }

        m_sc->GetCurrentLowered(m_identBuffer.data(), m_identBuffer.size());

        if (strcmp("rem", m_identBuffer.data()) == 0) {
            m_sc->ChangeState(+Comment);
            if (m_sc->atLineEnd) {
                m_inPpBody = false;
                m_sc->SetState(+Default);
            }
            return;
        }

        // Only the first identifier after `#` is a directive — classify
        // against the KeywordPP wordlist. Every subsequent identifier in
        // the directive's body is an IdentifierPP regardless of wordlist
        // match, so things like `#define X if`, `#define foo include`,
        // `#include once "x"` paint correctly. The `directive seen` flag
        // is preserved across `_` continuation + nested block comments
        // via LineState.
        if (!m_ppDirectiveSeen) {
            if (KeywordTable::kPreprocessor.contains(std::string_view { m_identBuffer.data() })) {
                m_sc->ChangeState(+KeywordPP);
            } else {
                m_sc->ChangeState(+IdentifierPP);
            }
            m_ppDirectiveSeen = true;
        } else {
            m_sc->ChangeState(+IdentifierPP);
        }
        if (m_sc->atLineEnd) {
            m_inPpBody = false;
            m_sc->SetState(+Default);
            return;
        }
        m_sc->SetState(+Preprocessor);
        // fall through — current char is a non-identifier body char.
    }

    // No further work for whitespace / comments — they were already
    // handled above. Re-handle from the end of the identifier branch.
    if (m_sc->atLineEnd) {
        m_inPpBody = false;
        m_sc->SetState(+Default);
        return;
    }
    if (isSpace(m_sc->ch)) {
        if (m_sc->state != +Preprocessor) {
            m_sc->SetState(+Preprocessor);
        }
        return;
    }

    // `&H/&O/&B` numeric prefixes
    if (m_sc->ch == '&') {
        const auto lcn = fastUnsafeLowerCase(m_sc->chNext);
        if (lcn == 'h') {
            m_numberForm = NumberForm::Hexadecimal;
            m_sc->SetState(+Number);
            m_sc->Forward();
            return;
        }
        if (lcn == 'o') {
            m_numberForm = NumberForm::Octal;
            m_sc->SetState(+Number);
            m_sc->Forward();
            return;
        }
        if (lcn == 'b') {
            m_numberForm = NumberForm::Binary;
            m_sc->SetState(+Number);
            m_sc->Forward();
            return;
        }
        m_sc->SetState(+Operator);
        return;
    }

    // `!"..."` / `$"..."` — escapable / interpolated string forms
    if (m_sc->ch == '!' && m_sc->chNext == '"') {
        m_slashEscapableString = true;
        m_sc->SetState(+StringOpen);
        m_sc->Forward();
        return;
    }
    if (m_sc->ch == '$' && m_sc->chNext == '"') {
        m_sc->SetState(+StringOpen);
        m_sc->Forward();
        return;
    }

    // plain string
    if (m_sc->ch == '"') {
        m_sc->SetState(+StringOpen);
        return;
    }

    // `.` / `..` / `...` — member access and ellipsis. `.` has no character
    // class, so without this it would stay Preprocessor-styled and read as
    // body whitespace downstream (issue #136).
    if (m_sc->ch == '.') {
        m_sc->SetState(+Operator);
        if (m_sc->chNext == '.') {
            m_sc->Forward();
            if (m_sc->chNext == '.') {
                m_sc->Forward();
            }
        }
        return;
    }

    // operator / punctuation
    if (isOperator(m_sc->ch)) {
        m_sc->SetState(+Operator);
        return;
    }
}

// endregion

// region ---------- Folding ----------

namespace {

// Tab width used when measuring indentation for folding. Scintilla's default;
// the lexer cannot see the editor's tab setting through IDocument, and fold
// comparisons are relative, so a consistently-indented file folds either way.
constexpr int kFoldTabWidth = 8;

// Largest indentation a fold level number can hold without overlapping the
// fold flag bits.
constexpr int kMaxFoldIndent = SC_FOLDLEVELNUMBERMASK - SC_FOLDLEVELBASE;

// Visual indentation of `line`: the column of its first non-whitespace
// character. Returns -1 when the line is blank (empty or whitespace-only).
auto lineIndent(Lexilla::LexAccessor& styler, const Sci_Position line) -> int {
    const Sci_Position start = styler.LineStart(line);
    const Sci_Position end = styler.LineStart(line + 1);
    int indent = 0;
    for (Sci_Position pos = start; pos < end; pos++) {
        const char ch = styler.SafeGetCharAt(pos);
        if (ch == ' ') {
            indent++;
        } else if (ch == '\t') {
            indent += kFoldTabWidth - (indent % kFoldTabWidth);
        } else if (ch == '\r' || ch == '\n') {
            return -1; // end of line reached before any content
        } else {
            return std::min(indent, kMaxFoldIndent);
        }
    }
    return -1; // ran to end of document with no content
}

// True when the first word of `line` is the `Case` keyword (any letter case).
// Comment-covered lines never get here (handled before plain folding), and a
// `'` / `Rem` comment can't start with the word `case`, so text alone decides.
auto lineStartsWithCase(Lexilla::LexAccessor& styler, const Sci_Position line) -> bool {
    Sci_Position pos = styler.LineStart(line);
    const Sci_Position end = styler.LineStart(line + 1);
    while (pos < end && (styler.SafeGetCharAt(pos) == ' ' || styler.SafeGetCharAt(pos) == '\t')) {
        pos++;
    }
    static constexpr std::string_view kCase = "case";
    for (const char expected : kCase) {
        if (pos >= end || std::tolower(static_cast<unsigned char>(styler.SafeGetCharAt(pos))) != expected) {
            return false;
        }
        pos++;
    }
    const auto next = static_cast<unsigned char>(styler.SafeGetCharAt(pos));
    return std::isalnum(next) == 0 && next != '_';
}

// Indentation used for fold levels. `Case` lines count one column deeper than
// they are written: formatted code keeps `Case` at its `Select`'s indent, so
// without this the `Select` line never becomes a fold header and the block
// can't be folded as a whole — only its individual cases. The extra column
// makes `Select` a header over its cases, each `Case` still a header over its
// deeper body, and `End Select` (at the `Select` indent) closes the fold.
auto foldIndent(Lexilla::LexAccessor& styler, const Sci_Position line) -> int {
    const int indent = lineIndent(styler, line);
    if (indent < 0 || !lineStartsWithCase(styler, line)) {
        return indent;
    }
    return std::min(indent + 1, kMaxFoldIndent);
}

// `/'` nesting depth at the end of `line`, read back from the per-line state
// the lexer already persisted (LineState::commentNestLevel) — no re-lexing.
auto commentNestAtEnd(const Lexilla::LexAccessor& styler, const Sci_Position line) -> int {
    return FBSciLexer::LineState::fromInt(styler.GetLineState(line)).commentNestLevel;
}

// True when the first non-whitespace character of `line` is styled as a
// multiline comment — i.e. a `/'` opens the line with only whitespace before
// it. Relies on the styling the lexer already produced.
auto lineStartsWithMlComment(Lexilla::LexAccessor& styler, const Sci_Position line) -> bool {
    const Sci_Position start = styler.LineStart(line);
    const Sci_Position end = styler.LineStart(line + 1);
    for (Sci_Position pos = start; pos < end; pos++) {
        const char ch = styler.SafeGetCharAt(pos);
        if (ch == ' ' || ch == '\t') {
            continue;
        }
        if (ch == '\r' || ch == '\n') {
            return false; // blank line
        }
        return styler.StyleIndexAt(pos) == +ThemeCategory::MultilineComment;
    }
    return false;
}

} // namespace

void SCI_METHOD FBSciLexer::Fold(
    const Sci_PositionU startPos,
    const Sci_Position lengthDoc,
    [[maybe_unused]] int initStyle,
    Scintilla::IDocument* pAccess
) {
    if (not m_options.fold || lengthDoc == 0) {
        return;
    }

    Lexilla::LexAccessor styler(pAccess);
    const Sci_Position lineCount = styler.GetLine(styler.Length()) + 1;
    const auto start = static_cast<Sci_Position>(startPos);

    // `/'` nesting at the start of a line == nesting at the end of the line above.
    const auto nestStartOf = [&](const Sci_Position line) -> int {
        return line > 0 ? commentNestAtEnd(styler, line - 1) : 0;
    };

    // Editing a line can flip the header flag of the line above it. Begin at
    // the nearest non-blank line that also starts outside any comment, so the
    // forward pass resumes from a clean state (no comment region carried in).
    Sci_Position firstLine = styler.GetLine(start);
    while (firstLine > 0) {
        firstLine--;
        if (nestStartOf(firstLine) == 0 && lineIndent(styler, firstLine) >= 0) {
            break;
        }
    }
    const Sci_Position lastTouched = styler.GetLine(start + lengthDoc - 1);

    // Forward pass. `pending*` buffers the most recent code line until the next
    // code line reveals whether it opens an indentation fold. Multiline
    // comments fold as an exception: a `/'` alone on its line opens a region
    // whose interior is swallowed one level below the opener.
    //
    // Indent is clamped below the flag bits, so `+` composes the level number
    // and the flags exactly as `|` would, without a signed-bitwise op.
    int prevIndent = 0;
    Sci_Position pendingLine = -1;
    int pendingIndent = 0;
    bool reachedEnd = true;

    // Blank / whitespace-only lines are buffered until the next code line
    // resolves their level via look-ahead. Setting their level to
    // `max(prevIndent, nextIndent)` keeps a blank that sits between a
    // header and a deeper body at the BODY's level, never at the header's.
    // Scintilla treats WHITE lines as transparent for fold-range scoping,
    // but only when their level is unambiguously inside the body — a
    // WHITE line at the header's level can defeat fold-marker rendering
    // in some Scintilla configurations.
    //
    // Blanks always form a contiguous run, so only the first index is
    // needed; the end is the current line being processed (or lineCount
    // at end-of-doc flush). O(1) memory, no allocation in the hot path.
    Sci_Position pendingBlankStart = -1;
    const auto resolveBlanksUpTo = [&](const Sci_Position endExclusive, const int level) {
        if (pendingBlankStart < 0) {
            return;
        }
        const int clamped = std::min(level, kMaxFoldIndent);
        for (Sci_Position blank = pendingBlankStart; blank < endExclusive; blank++) {
            styler.SetLevel(blank, SC_FOLDLEVELBASE + clamped + SC_FOLDLEVELWHITEFLAG);
        }
        pendingBlankStart = -1;
    };

    bool mlActive = false;      // inside a foldable multiline-comment region
    int mlHeaderLevel = 0;      // indentation level of that region's `/'` opener
    Sci_Position mlCloser = -1; // line carrying the matching outer `'/`

    for (Sci_Position line = firstLine; line < lineCount; line++) {
        // --- Interior / closer of an active comment region -----------------
        if (mlActive) {
            if (line < mlCloser) {
                // Swallowed comment body — fixed level, opens no sub-folds.
                const int body = std::min(mlHeaderLevel + 1, kMaxFoldIndent);
                styler.SetLevel(line, SC_FOLDLEVELBASE + body);
                if (line > lastTouched) { // nothing buffered inside a region
                    reachedEnd = false;
                    break;
                }
                continue;
            }
            // Closer line: a code line sitting at the region's structural level.
            mlActive = false;
            resolveBlanksUpTo(line, std::max(prevIndent, mlHeaderLevel));
            if (pendingLine >= 0) {
                const int header = mlHeaderLevel > pendingIndent ? SC_FOLDLEVELHEADERFLAG : 0;
                styler.SetLevel(pendingLine, SC_FOLDLEVELBASE + pendingIndent + header);
            }
            prevIndent = mlHeaderLevel;
            pendingLine = line;
            pendingIndent = mlHeaderLevel;
            if (line > lastTouched) {
                reachedEnd = false;
                break;
            }
            continue;
        }

        const int nestStart = nestStartOf(line);

        // --- Multiline-comment region opener -------------------------------
        if (nestStart == 0 && commentNestAtEnd(styler, line) > 0
            && lineStartsWithMlComment(styler, line)) {
            // Matching outer `'/`: the first later line back at nesting 0.
            // Absent (unterminated comment) → the region runs to end of file.
            Sci_Position closer = lineCount;
            for (Sci_Position scan = line + 1; scan < lineCount; scan++) {
                if (commentNestAtEnd(styler, scan) == 0) {
                    closer = scan;
                    break;
                }
            }
            // Foldable only with at least one interior line.
            if (closer >= line + 2) {
                const int level = lineIndent(styler, line); // `/'` is the content
                resolveBlanksUpTo(line, std::max(prevIndent, level));
                if (pendingLine >= 0) {
                    const int header = level > pendingIndent ? SC_FOLDLEVELHEADERFLAG : 0;
                    styler.SetLevel(pendingLine, SC_FOLDLEVELBASE + pendingIndent + header);
                }
                styler.SetLevel(line, SC_FOLDLEVELBASE + level + SC_FOLDLEVELHEADERFLAG);
                prevIndent = level;
                pendingLine = -1;
                mlActive = true;
                mlHeaderLevel = level;
                mlCloser = closer;
                if (line > lastTouched) {
                    reachedEnd = false;
                    break;
                }
                continue;
            }
            // Not foldable (no interior) — fall through, treat as a code line.
        }

        // --- Stray comment-covered line ------------------------------------
        // Begins inside a comment but is not part of a foldable region (the
        // comment's `/'` was not alone on its line). Freeze at the ambient
        // level — never a header, invisible to the indentation buffer.
        if (nestStart > 0) {
            resolveBlanksUpTo(line, prevIndent);
            styler.SetLevel(line, SC_FOLDLEVELBASE + prevIndent);
            continue;
        }

        // --- Plain indentation folding -------------------------------------
        const int indent = foldIndent(styler, line);
        if (indent < 0) {
            // Mark the start of a blank run if we aren't already in one.
            // Level resolution is deferred to the next code line via
            // `resolveBlanksUpTo`, giving us look-ahead with O(1) state.
            if (pendingBlankStart < 0) {
                pendingBlankStart = line;
            }
            continue;
        }
        resolveBlanksUpTo(line, std::max(prevIndent, indent));
        if (pendingLine >= 0) {
            const int header = indent > pendingIndent ? SC_FOLDLEVELHEADERFLAG : 0;
            styler.SetLevel(pendingLine, SC_FOLDLEVELBASE + pendingIndent + header);
        }
        prevIndent = indent;
        pendingLine = line;
        pendingIndent = indent;

        // Lines up to lastTouched are settled once the first code line beyond
        // it has resolved the buffered line.
        if (line > lastTouched) {
            reachedEnd = false;
            break;
        }
    }

    // End-of-document tail: the last buffered code line has no following code
    // line, so its next indent is 0 — it can never be a header. Trailing
    // blanks with no later code line to resolve their look-ahead get the
    // last seen indent.
    if (reachedEnd) {
        resolveBlanksUpTo(lineCount, prevIndent);
        if (pendingLine >= 0) {
            styler.SetLevel(pendingLine, SC_FOLDLEVELBASE + pendingIndent);
        }
    }
}

// endregion
