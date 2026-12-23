//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
#include "Theme.hpp"
#include "Version.hpp"
using namespace fbide;

namespace {

/// Utility method to restore active path in the ini object.
/// Unfortunately wxConfigPathChanger does not work if path is not terminated by "/"
template<std::invocable T>
auto restore(wxFileConfig& ini, const wxString& path, T&& callable) -> std::invoke_result_t<T> {
    if (path.IsEmpty()) {
        return std::invoke(std::forward<T>(callable));
    }

    const auto current = ini.GetPath();
    ini.SetPath(path);
    DEFER(ini.SetPath(current));

    return std::invoke(std::forward<T>(callable));
}

// ---------------------------------------------------------------------------
// Read/write basic value type
// ---------------------------------------------------------------------------
template<typename T>
[[nodiscard]] auto read(wxFileConfig& ini, const wxString& key) -> T {
    T value;
    if (ini.Read(key, &value)) {
        return value;
    }
    return T();
}

template<typename T>
void write(wxFileConfig& ini, const wxString& key, const T& value) {
    ini.Write(key, value);
}

// ---------------------------------------------------------------------------
// Read/write Version
// ---------------------------------------------------------------------------
template<>
[[nodiscard]] auto read<Version>(wxFileConfig& ini, const wxString& key) -> Version {
    wxString value;
    if (ini.Read(key, &value)) {
        return Version(value);
    }
    return Version();
}

template<>
void write<Version>(wxFileConfig& ini, const wxString& key, const Version& value) {
    ini.Write(key, value.asString());
}

// ---------------------------------------------------------------------------
// Read/write wxColour
// ---------------------------------------------------------------------------
template<>
[[nodiscard]] auto read<wxColour>(wxFileConfig& ini, const wxString& key) -> wxColour {
    wxString value;
    if (ini.Read(key, &value)) {
        wxColour col(value);
        if (col.IsOk() || col == wxNullColour) {
            return col;
        }
        wxLogWarning("Invalid colour '%s' for key '%s' in '%s'", value, key, ini.GetPath());
    }
    return wxNullColour;
}

template<>
void write<wxColour>(wxFileConfig& ini, const wxString& key, const wxColour& value) {
    if (not value.IsOk()) {
        if (value != wxNullColour) {
            wxLogError("Invalid color '%s' for key '%s' in '%s'", value.GetAsString(), key, ini.GetPath());
            return;
        }
        // Inherit-from-default: erase any prior entry so the saved file
        // matches the user's intent. Without this, an existing colour key
        // from a previous save would silently survive and re-load as a
        // concrete colour next time.
        if (ini.HasEntry(key)) {
            ini.DeleteEntry(key);
        }
        return;
    }
    ini.Write(key, value.GetAsString(wxC2S_HTML_SYNTAX));
}

// ---------------------------------------------------------------------------
// Read/write Colors
// ---------------------------------------------------------------------------

template<>
[[nodiscard]] auto read<Theme::Colors>(wxFileConfig& ini, const wxString& path) -> Theme::Colors {
    return restore(ini, path, [&] {
        return Theme::Colors {
            .foreground = read<wxColour>(ini, "foreground"),
            .background = read<wxColour>(ini, "background")
        };
    });
}

template<>
void write<Theme::Colors>(wxFileConfig& ini, const wxString& path, const Theme::Colors& value) {
    // const wxConfigPathChanger restore { &ini, path };
    return restore(ini, path, [&] {
        write(ini, "foreground", value.foreground);
        write(ini, "background", value.background);
    });
}

// ---------------------------------------------------------------------------
// Read/write Entry
// ---------------------------------------------------------------------------

template<>
[[nodiscard]] auto read<Theme::Entry>(wxFileConfig& ini, const wxString& path) -> Theme::Entry {
    return restore(ini, path, [&] {
        return Theme::Entry {
            .colors = read<Theme::Colors>(ini, wxEmptyString),
            .bold = read<bool>(ini, "bold"),
            .italic = read<bool>(ini, "italic"),
            .underlined = read<bool>(ini, "underlined"),
        };
    });
}

template<>
void write<Theme::Entry>(wxFileConfig& ini, const wxString& path, const Theme::Entry& value) {
    return restore(ini, path, [&] {
        write(ini, wxEmptyString, value.colors);
        write(ini, "bold", value.bold);
        write(ini, "italic", value.italic);
        write(ini, "underlined", value.underlined);
    });
}

// ---------------------------------------------------------------------------
// Legacy v4 helpers — BGR ints, flag-based fontstyle
// ---------------------------------------------------------------------------
auto colorFromBgr(const long bgr) -> wxColour {
    return {
        static_cast<unsigned char>((bgr >> 16) & 0xFF),
        static_cast<unsigned char>((bgr >> 8) & 0xFF),
        static_cast<unsigned char>(bgr & 0xFF)
    };
}

auto colorToBgrLong(const wxColour& c) -> long {
    return (static_cast<long>(c.Red()) << 16)
         | (static_cast<long>(c.Green()) << 8)
         | static_cast<long>(c.Blue());
}

auto readBgrColor(const wxFileConfig& ini, const wxString& key, const wxColour& fallback) -> wxColour {
    return colorFromBgr(ini.ReadLong(key, colorToBgrLong(fallback)));
}

auto readLegacyFontFlags(const wxFileConfig& ini) -> int {
    long val = ini.ReadLong("fontstyle", -1);
    if (val == -1) {
        val = ini.ReadLong("fonstyle", 0); // classic.fbt typo
    }
    return static_cast<int>(val);
}

auto readLegacyEntry(
    wxFileConfig& ini,
    const wxString& section,
    const wxColour& defBg, const wxColour& defFg
) -> Theme::Entry {
    // Trailing slash is required — wxConfigPathChanger otherwise strips the
    // last component, treating it as an entry name instead of a group.
    const wxConfigPathChanger restore { &ini, section + "/" };
    const int flags = readLegacyFontFlags(ini);
    return {
        .colors = {
            .foreground = readBgrColor(ini, "foreground", defFg),
            .background = readBgrColor(ini, "background", defBg),
        },
        .bold = (flags & 1) != 0,
        .italic = (flags & 2) != 0,
        .underlined = (flags & 4) != 0,
    };
}

auto readLegacyColors(wxFileConfig& ini, const wxString& section,
    const wxColour& defBg, const wxColour& defFg) -> Theme::Colors {
    const wxConfigPathChanger restore { &ini, section + "/" };
    return {
        .foreground = readBgrColor(ini, "foreground", defFg),
        .background = readBgrColor(ini, "background", defBg),
    };
}

auto blendColour(const wxColour& base, const wxColour& over, const double ratio) -> wxColour {
    const auto mix = [&](const unsigned char lhs, const unsigned char rhs) -> unsigned char {
        return static_cast<unsigned char>(std::lround(lhs + (rhs - lhs) * ratio));
    };
    return { mix(base.Red(), over.Red()), mix(base.Green(), over.Green()), mix(base.Blue(), over.Blue()) };
}

} // namespace

/// --------------------------------------------------------------------------
/// Init
/// --------------------------------------------------------------------------

Theme::Theme(const wxString& themePath)
: m_themePath(themePath) {
    load(wxEmptyString, false);
}

auto Theme::foreground(const wxColour& color) const -> const wxColour& {
    if (color.IsOk()) {
        return color;
    }
    return m_categories[+ThemeCategory::Default].colors.foreground;
}

auto Theme::background(const wxColour& color) const -> const wxColour& {
    if (color.IsOk()) {
        return color;
    }
    return m_categories[+ThemeCategory::Default].colors.background;
}

void Theme::load(const wxString& themePath, const bool reset) {
    if (reset) {
        *this = {};
    }

    if (not themePath.IsEmpty()) {
        m_themePath = themePath;
    }

    // Legacy v4 format
    if (m_themePath.Lower().EndsWith(".fbt")) {
        loadV4(m_themePath);
        return;
    }

    wxFFileInputStream stream(m_themePath);
    if (!stream.IsOk()) {
        wxLogError("Failed to load theme from '%s'", m_themePath);
        return;
    }
    wxFileConfig ini(stream);

    // Load properties

    // clang-format off
    #define LOAD(GETTER, MEMBER, TYPE) m_## MEMBER = read<TYPE>(ini, #MEMBER);
        DEFINE_THEME_PROPERTY(LOAD)
    #undef LOAD
    // clang-format on

    // Load categories. For PP-context categories (StringPP/NumberPP/
    // OperatorPP/IdentifierPP), an entry is auto-derived ONLY when the
    // section is missing from the file entirely. If the user added the
    // section — even with empty colour fields — load it verbatim and let
    // the editor's runtime fallback (theme.foreground/.background) handle
    // missing colours. This way explicit `inherit-from-default` choices
    // are preserved.
    for (const auto& cat : kThemeCategories) {
        const wxString name = wxString(getThemeCategoryName(cat));
        ini.SetPath("/");
        const bool hasGroup = ini.HasGroup(name);
        if (isPpDerivedCategory(cat) && !hasGroup) {
            continue; // derive after the loop
        }
        ini.SetPath("/" + name);
        m_categories[static_cast<std::size_t>(cat)] = read<Entry>(ini, wxEmptyString);
    }

    derivePpEntriesFromBase();
    // Themes saved before the change-tracking feature don't carry the
    // diff palette keys; seed sensible defaults so the picker reflects
    // a real colour rather than an empty swatch.
    seedChangesPaletteDefaults();
    seedWordHighlightDefault();
    seedCaretLineDefault();

    // Qualified to disambiguate from the `reset` bool parameter.
    this->reset();
}

void Theme::loadDefaults() {
    *this = {};
    m_themePath = wxEmptyString;
    m_version = Version::fbide();
    // Minimal fallback colours. Foreground is plain black, background a
    // dark grey — enough contrast that the editor remains readable when
    // the user's configured theme file is missing entirely.
    m_categories[+ThemeCategory::Default] = {
        .colors = { .foreground = *wxBLACK, .background = *wxWHITE },
    };
    m_lineNumber = {
        .foreground = *wxBLACK, .background = *wxLIGHT_GREY
    };
    m_foldMargin = {
        .foreground = *wxBLACK, .background = *wxLIGHT_GREY
    };
    seedChangesPaletteDefaults();
    seedWordHighlightDefault();
    seedCaretLineDefault();
    derivePpEntriesFromBase();
    reset();
}

void Theme::seedChangesPaletteDefaults() {
    // Diff-state palette — picked to match the AI patch proposal
    // colours so a margin marker and the patch card read as one
    // family. The Editor's change-tracking margin uses Added +
    // Modified + Background today; Removed is reserved for the diff
    // viewer. Only fills slots the loaded theme didn't already
    // populate, so user customisations are preserved.
    if (!m_changesAdded.IsOk()) {
        m_changesAdded = wxColour(80, 200, 100);
    }
    if (!m_changesModified.IsOk()) {
        m_changesModified = wxColour(220, 160, 30);
    }
    if (!m_changesRemoved.IsOk()) {
        m_changesRemoved = wxColour(220, 80, 80);
    }
    // Bake the fold-margin background into ChangesBackground when
    // unset rather than fall back at paint time — keeps the runtime
    // value concrete and the picker meaningful (no implicit
    // inheritance from another category).
    if (!m_changesBackground.IsOk() && m_foldMargin.background.IsOk()) {
        m_changesBackground = m_foldMargin.background;
    }
}

void Theme::seedWordHighlightDefault() {
    // Occurrence highlight for the identifier under the caret. When the theme
    // carries no [wordhighlight] section, derive a subtle, light/dark-adaptive
    // default: text keeps the default foreground; the background is a low-ratio
    // blend of foreground over background. A theme may clear the foreground to
    // leave matched identifiers in their own syntax colour (only the box shows).
    const auto& def = m_categories[+ThemeCategory::Default].colors;
    if (!def.foreground.IsOk() || !def.background.IsOk()) {
        return; // no base to derive from
    }
    if (!m_wordHighlight.foreground.IsOk()) {
        m_wordHighlight.foreground = def.foreground;
    }
    if (!m_wordHighlight.background.IsOk()) {
        m_wordHighlight.background = blendColour(def.background, def.foreground, 0.20);
    }
}

void Theme::seedCaretLineDefault() {
    // Background of the line holding the caret. Only the background is used;
    // text keeps its syntax colours. Kept fainter than the occurrence
    // highlight so a highlighted identifier stays visible on the caret line.
    const auto& def = m_categories[+ThemeCategory::Default].colors;
    if (!def.foreground.IsOk() || !def.background.IsOk()) {
        return; // no base to derive from
    }
    if (!m_caretLine.background.IsOk()) {
        m_caretLine.background = blendColour(def.background, def.foreground, 0.07);
    }
}

void Theme::derivePpEntriesFromBase() {
    // For PP-context categories (StringPP/NumberPP/OperatorPP/IdentifierPP)
    // whose entries are still default-constructed (the loader skipped them
    // because the section was absent in the file), clone the matching base
    // style for fg + font flags and use Preprocessor's bg so the body of a
    // `#`-directive line visually blends with the directive itself.
    //
    // Detection here uses the entry's default-constructed state — both
    // colours invalid AND no flags set. Themes that explicitly defined a
    // section, even with empty colour fields, won't match because the
    // loader populated those entries (with wxNullColour fields) above.
    const auto& ppBg = m_categories[+ThemeCategory::Preprocessor].colors.background;
    for (const auto& [pp, base] : kPpDerivedCategories) {
        auto& entry = m_categories[static_cast<std::size_t>(+pp)];
        if (entry != Entry {}) {
            continue;
        }
        const auto& src = m_categories[static_cast<std::size_t>(+base)];
        entry = {
            .colors = { .foreground = src.colors.foreground, .background = ppBg },
            .bold = src.bold,
            .italic = src.italic,
            .underlined = src.underlined,
        };
    }
}

auto Theme::getResolvedFont(const bool bold, const bool italic, const bool underlined) const -> wxFont {
    if (!m_resolvedFont.IsOk()) {
        resolveFontFace();
    }
    wxFont font = m_resolvedFont;
    if (bold) {
        font.MakeBold();
    }
    if (italic) {
        font.MakeItalic();
    }
    if (underlined) {
        font.MakeUnderlined();
    }
    return font;
}

void Theme::reset() {
    m_resolvedFont = wxFont {};
}

void Theme::resolveFontFace() const {
    const int size = m_fontSize > 0 ? m_fontSize : 12;
    auto info = wxFontInfo(size).Family(wxFONTFAMILY_MODERN);

    if (!m_font.IsEmpty() && wxFontEnumerator::IsValidFacename(m_font)) {
        info.FaceName(m_font);
    } else {
        if (!m_font.IsEmpty()) {
            wxLogWarning("Theme font '%s' is not installed; using system default monospace.", m_font);
        }
        // Empty face + TELETYPE → wx picks the platform default monospace.
        info.Family(wxFONTFAMILY_TELETYPE);
    }
    m_resolvedFont = wxFont(info);
}

void Theme::loadV4(const wxString& themePath) {
    // Copy the argument by value first — `*this = {}` clears every
    // member, and callers may pass a reference to `m_themePath` itself.
    const wxString path = themePath;

    *this = {};
    m_themePath = path;

    // set explicitly old version
    m_version = Version::oldFbide();

    wxFFileInputStream stream(path);
    if (!stream.IsOk()) {
        wxLogError("Failed to load legacy theme from '%s'", path);
        return;
    }
    wxFileConfig ini(stream);

    // [default] — global font + default colours
    wxColour defaultBg;
    wxColour defaultFg;
    {
        const wxConfigPathChanger restore { &ini, "/default/" };
        defaultBg = readBgrColor(ini, "background", *wxWHITE);
        defaultFg = readBgrColor(ini, "foreground", *wxBLACK);
        m_font = ini.Read("font", wxEmptyString);
        m_fontSize = static_cast<int>(ini.ReadLong("fontsize", 12));
    }

    // Old themes often leave [default].font empty; fall back to any syntax font
    if (m_font.IsEmpty()) {
        for (const auto* section : { "/comment/", "/keyword/", "/string/", "/identifier/" }) {
            const wxConfigPathChanger restore { &ini, section };
            m_font = ini.Read("font", wxEmptyString);
            if (not m_font.IsEmpty()) {
                break;
            }
        }
    }
    // Final validation handled by resolveFontFace() at the end.

    // Editor-wide entries
    m_lineNumber = readLegacyColors(ini, "/linenumber", *wxWHITE, wxColour(0xC0, 0xC0, 0xC0));
    m_selection = readLegacyColors(ini, "/select", *wxWHITE, wxColour(0xC0, 0xC0, 0xC0));
    m_wordHighlight = readLegacyColors(ini, "/wordhighlight", wxNullColour, wxNullColour);
    m_brace = readLegacyEntry(ini, "/brace", defaultBg, defaultFg);
    m_badBrace = readLegacyEntry(ini, "/badbrace", *wxBLACK, defaultFg);

    // Category mapping — mirrors Editor::applyFreebasicTheme fallbacks
    const auto mapCategory = [&](const ThemeCategory cat, const wxString& section) {
        m_categories[static_cast<std::size_t>(cat)] = readLegacyEntry(ini, section, defaultBg, defaultFg);
    };

    // Default syntax style = editor defaults (no flags)
    m_categories[static_cast<std::size_t>(ThemeCategory::Default)] = {
        .colors = { .foreground = defaultFg, .background = defaultBg },
    };

    mapCategory(ThemeCategory::Comment, "/comment");
    mapCategory(ThemeCategory::MultilineComment, "/comment");
    mapCategory(ThemeCategory::Number, "/number");
    mapCategory(ThemeCategory::String, "/string");
    mapCategory(ThemeCategory::StringOpen, "/stringeol");
    mapCategory(ThemeCategory::Identifier, "/identifier");
    mapCategory(ThemeCategory::Keywords, "/keyword");
    mapCategory(ThemeCategory::KeywordTypes, "/keyword2");
    mapCategory(ThemeCategory::KeywordOperators, "/keyword3");
    mapCategory(ThemeCategory::KeywordConstants, "/keyword4");
    mapCategory(ThemeCategory::KeywordLibrary, "/keyword");
    mapCategory(ThemeCategory::KeywordCustom, "/keyword");
    mapCategory(ThemeCategory::KeywordAsm1, "/keyword");
    mapCategory(ThemeCategory::KeywordAsm2, "/keyword2");
    mapCategory(ThemeCategory::Operator, "/operator");
    mapCategory(ThemeCategory::Label, "/identifier");
    mapCategory(ThemeCategory::Preprocessor, "/preprocessor");
    mapCategory(ThemeCategory::Error, "/identifier");

    // Legacy v4 themes never carried PP-context entries. Reset and derive.
    for (const auto& pp : kPpDerivedCategories | std::views::keys) {
        m_categories[static_cast<std::size_t>(+pp)] = {};
    }
    derivePpEntriesFromBase();
    // ... nor a current-line colour.
    seedCaretLineDefault();

    reset();
}

void Theme::save(const wxString& newThemePath) {
    if (not newThemePath.IsEmpty()) {
        m_themePath = newThemePath;
    }

    if (m_themePath.IsEmpty()) {
        wxLogError("Missing filename when saving theme");
        return;
    }

    // Migrate legacy (.fbt) paths to .ini on first save.
    if (m_version == Version::oldFbide()) {
        wxFileName fn(m_themePath);
        if (fn.GetExt().Lower() == "fbt") {
            fn.SetExt("ini");
            wxLogMessage("Migrating theme '%s' to new format at '%s'", m_themePath, fn.GetFullPath());
            m_themePath = fn.GetFullPath();
        }
    }

    // Load existing config file, if file exists, otherwise a blank new config
    wxFileConfig config = [&] {
        if (wxFileExists(m_themePath)) {
            wxFileInputStream existingStream(m_themePath);
            if (existingStream.IsOk()) {
                return wxFileConfig { existingStream, wxConvUTF8 };
            }
        }
        return wxFileConfig { wxEmptyString, wxEmptyString, wxEmptyString, wxEmptyString, 0 };
    }();

    // patch version
    if (not m_version.isValid() || m_version == Version::oldFbide()) {
        m_version = Version::fbide();
    }

    // clang-format off
    #define STORE(GETTER, MEMBER, TYPE) write(config, #MEMBER, m_## MEMBER);
        DEFINE_THEME_PROPERTY(STORE)
    #undef STORE
    // clang-format on

    for (const auto& cat : kThemeCategories) {
        config.SetPath("/" + wxString(getThemeCategoryName(cat)));
        write(config, wxEmptyString, m_categories[static_cast<std::size_t>(cat)]);
    }

    // save
    wxFileOutputStream outStream(m_themePath);
    if (!outStream.IsOk() || !config.Save(outStream, wxConvUTF8)) {
        wxLogError("Failed to save theme '%s'", m_themePath);
    }
}
