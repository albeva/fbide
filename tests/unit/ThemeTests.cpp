//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
#include <wx/filename.h>
#include <gtest/gtest.h>
#include "config/Theme.hpp"
#include "config/ThemeCategory.hpp"
#include "config/Version.hpp"

using namespace fbide;

class ThemeTests : public testing::Test {
protected:
    static inline const wxString testDataPath = FBIDE_TEST_DATA_DIR;
};

TEST_F(ThemeTests, LoadV4Classic) {
    Theme theme;
    theme.loadV4(testDataPath + "classic.fbt");

    EXPECT_EQ(theme.get(ThemeCategory::Default).colors.background, *wxWHITE);
    EXPECT_EQ(theme.get(ThemeCategory::Default).colors.foreground, *wxBLACK);
    EXPECT_EQ(theme.getFontSize(), 12);
    EXPECT_TRUE(theme.get(ThemeCategory::Keywords).bold);
    EXPECT_EQ(theme.getVersion(), Version::oldFbide());
}

TEST_F(ThemeTests, LoadV4Obsidian) {
    Theme theme;
    theme.loadV4(testDataPath + "obsidian.fbt");

    EXPECT_NE(theme.get(ThemeCategory::Default).colors.background, *wxWHITE);
}

TEST_F(ThemeTests, LoadDispatchDetectsFbt) {
    Theme theme;
    theme.load(testDataPath + "classic.fbt");

    // Dispatching via extension populates the same fields as loadV4.
    EXPECT_EQ(theme.getFontSize(), 12);
    EXPECT_TRUE(theme.get(ThemeCategory::Keywords).bold);
    EXPECT_EQ(theme.getVersion(), Version::oldFbide());
}

TEST_F(ThemeTests, SaveAndReload) {
    const wxString tmpFile = wxFileName::CreateTempFileName("fbide_theme") + ".ini";

    Theme theme;
    theme.loadV4(testDataPath + "classic.fbt");
    theme.save(tmpFile);

    Theme reloaded;
    reloaded.load(tmpFile);
    EXPECT_EQ(reloaded.get(ThemeCategory::Default).colors.background, *wxWHITE);
    EXPECT_EQ(reloaded.get(ThemeCategory::Default).colors.foreground, *wxBLACK);
    EXPECT_EQ(reloaded.getFontSize(), 12);
    EXPECT_TRUE(reloaded.get(ThemeCategory::Keywords).bold);
    // Save stamps current version on write.
    EXPECT_EQ(reloaded.getVersion(), Version::fbide());

    wxRemoveFile(tmpFile);
}

// Regression for #12 — when the theme references a font that's not
// installed, getResolvedFont() returns a wxFont with a face wx
// recognises on this system, while getFont() preserves the original
// (bogus) name as written in the file so save / load round-trips
// don't mutate user content.
TEST_F(ThemeTests, MissingFontFallsBackToSystemMonospace) {
    // Headless CI runners (notably GitHub Actions Linux) often have no
    // installed fonts, which makes wxFontEnumerator report nothing —
    // even the system monospace fallback then fails IsValidFacename.
    // The CI env var is set automatically by every major CI provider.
    if (wxGetEnv("CI", nullptr)) {
        GTEST_SKIP() << "CI runner has no installed fonts; nothing to fall back to.";
    }

    const wxString tmpFile = wxFileName::CreateTempFileName("fbide_theme") + ".ini";
    constexpr auto kBogusFont = "Definitely Not An Installed Face XYZQ";
    {
        wxFFile out(tmpFile, "w");
        ASSERT_TRUE(out.IsOpened());
        out.Write(wxString::Format(
            "version=0.5.0\n"
            "font=%s\n"
            "fontSize=11\n",
            kBogusFont
        ));
    }

    Theme theme;
    theme.load(tmpFile);

    // Original face name preserved on disk (no mutation).
    EXPECT_EQ(theme.getFont(), kBogusFont);

    // Resolved font is a usable wxFont on this system.
    const auto resolved = theme.getResolvedFont();
    EXPECT_TRUE(resolved.IsOk());
    EXPECT_NE(resolved.GetFaceName(), kBogusFont);
    EXPECT_FALSE(resolved.GetFaceName().IsEmpty());
    EXPECT_TRUE(wxFontEnumerator::IsValidFacename(resolved.GetFaceName()))
        << "Resolved face '" << resolved.GetFaceName().ToStdString()
        << "' was not registered as a valid face on this system.";

    // Style variants flow through the same base.
    const auto bold = theme.getResolvedFont(/*bold=*/true);
    EXPECT_TRUE(bold.GetWeight() == wxFONTWEIGHT_BOLD);

    // Mutating font / fontSize via setters re-runs the resolver — no
    // explicit invalidation step required by callers (theme editor,
    // settings dialog).
    theme.setFont("Courier New");
    EXPECT_EQ(theme.getResolvedFont().GetFaceName(), "Courier New");

    theme.setFontSize(20);
    EXPECT_EQ(theme.getResolvedFont().GetPointSize(), 20);

    wxRemoveFile(tmpFile);
}

TEST_F(ThemeTests, LoadDefaultsAppliesFallbackColors) {
    Theme theme;
    theme.loadDefaults();
    // Built-in fallback used when the configured theme file is missing —
    // plain black-on-white so the editor stays readable until the user
    // fixes their config. Margins use light grey for separation.
    EXPECT_EQ(theme.get(ThemeCategory::Default).colors.foreground, *wxBLACK);
    EXPECT_EQ(theme.get(ThemeCategory::Default).colors.background, *wxWHITE);
    EXPECT_EQ(theme.getLineNumber().background, *wxLIGHT_GREY);
    EXPECT_EQ(theme.getFoldMargin().background, *wxLIGHT_GREY);
    EXPECT_EQ(theme.getVersion(), Version::fbide());
}

TEST_F(ThemeTests, SaveMigratesFbtToIni) {
    // Copy classic.fbt somewhere writable so we can save it.
    const wxString srcFbt = testDataPath + "classic.fbt";
    const wxString dstFbt = wxFileName::CreateTempFileName("fbide_theme") + ".fbt";
    ASSERT_TRUE(wxCopyFile(srcFbt, dstFbt));

    Theme theme;
    theme.load(dstFbt);
    ASSERT_EQ(theme.getVersion(), Version::oldFbide());

    theme.save();

    // Path should have been migrated to .ini.
    wxFileName migrated(theme.getPath());
    EXPECT_EQ(migrated.GetExt().Lower(), "ini");
    EXPECT_TRUE(wxFileExists(migrated.GetFullPath()));

    wxRemoveFile(dstFbt);
    wxRemoveFile(migrated.GetFullPath());
}

// #139 — themes without a [caretLine] section (every existing custom theme)
// get a derived current-line background: a faint tint of the default
// background toward the foreground, never the background itself.
TEST_F(ThemeTests, CaretLineSeededWhenMissing) {
    const auto expectSeeded = [](const Theme& theme) {
        const auto& bg = theme.get(ThemeCategory::Default).colors.background;
        const auto& caret = theme.getCaretLine().background;
        ASSERT_TRUE(caret.IsOk());
        EXPECT_NE(caret, bg);
        // Faint: each channel within ~7% of the full fg/bg contrast range.
        EXPECT_LE(std::abs(caret.Red() - bg.Red()), 20);
        EXPECT_LE(std::abs(caret.Green() - bg.Green()), 20);
        EXPECT_LE(std::abs(caret.Blue() - bg.Blue()), 20);
    };

    Theme defaults;
    defaults.loadDefaults();
    expectSeeded(defaults);

    Theme legacy;
    legacy.loadV4(testDataPath + "obsidian.fbt");
    expectSeeded(legacy);
}

TEST_F(ThemeTests, CaretLineRoundTrips) {
    const wxString tmpFile = wxFileName::CreateTempFileName("fbide_theme") + ".ini";

    Theme theme;
    theme.loadV4(testDataPath + "classic.fbt");
    theme.setCaretLine({ .foreground = wxNullColour, .background = wxColour(1, 2, 3) });
    theme.save(tmpFile);

    Theme reloaded;
    reloaded.load(tmpFile);
    EXPECT_EQ(reloaded.getCaretLine().background, wxColour(1, 2, 3));

    wxRemoveFile(tmpFile);
}
