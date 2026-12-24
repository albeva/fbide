//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
#include <wx/dir.h>
#include <wx/ffile.h>
#include <wx/filefn.h>
#include <wx/filename.h>
#include <gtest/gtest.h>
#include "config/ConfigManager.hpp"
#include "config/Theme.hpp"
#include "config/ThemeCategory.hpp"
#include "document/DocumentType.hpp"

using namespace fbide;

namespace {
/// RAII scratch directory used to host config + ide layout for a single
/// test. Auto-cleans on destruction so tests don't leak files between
/// runs even when assertions fail mid-flight.
class TempDir final {
public:
    TempDir() {
        const auto base = wxFileName::CreateTempFileName("fbide_cfg_test");
        wxRemoveFile(base);
        wxFileName::Mkdir(base, wxS_DIR_DEFAULT, wxPATH_MKDIR_FULL);
        m_path = base;
    }
    ~TempDir() {
        if (!m_path.IsEmpty() && wxDirExists(m_path)) {
            wxFileName::Rmdir(m_path, wxPATH_RMDIR_RECURSIVE);
        }
    }
    TempDir(const TempDir&) = delete;
    auto operator=(const TempDir&) -> TempDir& = delete;
    TempDir(TempDir&&) = delete;
    auto operator=(TempDir&&) -> TempDir& = delete;

    [[nodiscard]] auto path() const -> const wxString& { return m_path; }

    void write(const wxString& relPath, const wxString& contents) const {
        const wxString full = m_path + "/" + relPath;
        const wxFileName fn(full);
        wxFileName::Mkdir(fn.GetPath(), wxS_DIR_DEFAULT, wxPATH_MKDIR_FULL);
        wxFFile out(full, "w");
        out.Write(contents);
    }

private:
    wxString m_path;
};

/// Seed a minimal bundle layout under `<tmp>/ide/`. Writes the
/// platform-specific config file, optionally drops the READONLY
/// sentinel, and returns the ide dir path so the caller can pass it to
/// the `ConfigManager` ctor.
auto seedBundle(const TempDir& tmp, const wxString& configContents = "\n", const bool readOnly = false) -> wxString {
    tmp.write("ide/" + ConfigManager::getPlatformConfigFileName(), configContents);
    if (readOnly) {
        tmp.write("ide/READONLY", "");
    }
    return tmp.path() + "/ide";
}

/// Compute the `<base>.local.ini` filename for the running platform's
/// config — same logic as `ConfigStrategy::deriveOverlayPath` but just
/// the basename, since these tests pick the path themselves.
auto overlayBasename() -> wxString {
    wxFileName fn(ConfigManager::getPlatformConfigFileName());
    fn.SetName(fn.GetName() + ".local");
    return fn.GetFullName();
}

/// Normalise a directory path so mixed `/` and `\` separators compare
/// equal across platforms — ConfigManager returns native-separator
/// paths (backslashes on Windows) while tests build expected strings
/// with `/`. wxFileName::DirName parses both forms and re-emits in the
/// native form, so wrapping both sides removes the slash skew.
auto normDir(const wxString& path) -> wxString {
    return wxFileName::DirName(path).GetPath();
}
} // namespace

// gtest fixtures are referenced by TEST_F macro expansion and
// idiomatically stay at file scope.
// NOLINTNEXTLINE(misc-use-internal-linkage)
class ConfigManagerTests : public testing::Test {};

// ---------------------------------------------------------------------------
// Per-category fallback when the backing file is missing
//
// Note: missing Config / Layout / Locale exits the process via
// `fatalAndExit` (plain-English message-box → std::exit). Not covered
// by direct tests because they would terminate the gtest runner. The
// fallback paths below (Keywords / Shortcuts / Theme) are the ones
// callers expect to keep going.
// ---------------------------------------------------------------------------

TEST_F(ConfigManagerTests, MissingNonFatalCategoriesLoadEmpty) {
    struct Case {
        ConfigManager::Category cat;
        const char* configLine;
        const char* lookupKey;
    };
    const std::array<Case, 2> cases = { {
        { .cat = ConfigManager::Category::Keywords, .configLine = "keywords=does_not_exist.ini\n", .lookupKey = "groups.Keywords" },
        { .cat = ConfigManager::Category::Shortcuts, .configLine = "shortcuts=does_not_exist.ini\n", .lookupKey = "file.open" },
    } };
    for (const auto& tc : cases) {
        const TempDir tmp;
        tmp.write("config.ini", wxString::Format("version=0.5.0\n%s", tc.configLine));

        ConfigManager cm(tmp.path(), tmp.path(), "config.ini");
        EXPECT_EQ(
            cm.get(tc.cat).get_or(tc.lookupKey, wxString { "<sentinel>" }),
            "<sentinel>"
        ) << "category="
          << ConfigManager::getCategoryName(tc.cat);
    }
}

// ---------------------------------------------------------------------------
// Theme fallback — `m_theme.loadDefaults()` runs when the configured
// theme file is missing or absent from `[theme]`.
// ---------------------------------------------------------------------------

TEST_F(ConfigManagerTests, MissingThemeFileTriggersDefaults) {
    const TempDir tmp;
    tmp.write("config.ini",
        "version=0.5.0\n"
        "theme=themes/does_not_exist.ini\n");

    ConfigManager cm(tmp.path(), tmp.path(), "config.ini");
    const auto& theme = cm.getTheme();
    EXPECT_EQ(theme.get(ThemeCategory::Default).colors.foreground, *wxBLACK);
    EXPECT_EQ(theme.get(ThemeCategory::Default).colors.background, *wxWHITE);
}

TEST_F(ConfigManagerTests, MissingThemeEntryTriggersDefaults) {
    const TempDir tmp;
    // No `theme=` key at all — fallback kicks in just the same.
    tmp.write("config.ini", "version=0.5.0\n");

    ConfigManager cm(tmp.path(), tmp.path(), "config.ini");
    const auto& theme = cm.getTheme();
    EXPECT_EQ(theme.get(ThemeCategory::Default).colors.foreground, *wxBLACK);
    EXPECT_EQ(theme.get(ThemeCategory::Default).colors.background, *wxWHITE);
}

// ---------------------------------------------------------------------------
// Layered config — bundle base + .local.ini overlay
//
// These tests exercise the default-boot path (empty `configPath` → Overlay
// strategy). They lay out a minimal bundle under <tmp>/ide/ via
// `seedBundle` and drive READONLY routing via the `userDataDirOverride`
// ctor seam so nothing touches the real platform user-data directory.
// ---------------------------------------------------------------------------

TEST_F(ConfigManagerTests, DefaultBootPortableNoOverlayLoadsBundleAsIs) {
    const TempDir tmp;
    const auto ideDir = seedBundle(tmp,
        "[editor]\n"
        "tabSize=4\n"
        "theme=dark\n");

    // No overlay file present — root must reflect bundle exactly.
    ConfigManager cm(tmp.path(), ideDir, "");
    EXPECT_EQ(cm.config().get_or("editor.tabSize", wxString { "<missing>" }), "4");
    EXPECT_EQ(cm.config().get_or("editor.theme", wxString { "<missing>" }), "dark");
}

TEST_F(ConfigManagerTests, DefaultBootOverlayMergesIntoConfigRoot) {
    const TempDir tmp;
    const auto ideDir = seedBundle(tmp,
        "[editor]\n"
        "tabSize=4\n"
        "theme=dark\n");
    tmp.write("ide/" + overlayBasename(),
        "[editor]\n"
        "tabSize=8\n");

    ConfigManager cm(tmp.path(), ideDir, "");
    // Overlay wins where it diverges, bundle survives where it doesn't.
    EXPECT_EQ(cm.config().get_or("editor.tabSize", wxString { "<missing>" }), "8");
    EXPECT_EQ(cm.config().get_or("editor.theme", wxString { "<missing>" }), "dark");
}

TEST_F(ConfigManagerTests, BaselineReflectsBundleNotOverlay) {
    const TempDir tmp;
    const auto ideDir = seedBundle(tmp,
        "[editor]\n"
        "tabSize=4\n");
    tmp.write("ide/" + overlayBasename(),
        "[editor]\n"
        "tabSize=8\n");

    ConfigManager cm(tmp.path(), ideDir, "");
    // Root reflects the overlay; baseline stays at the shipped bundle value
    // so callers can detect user divergence from the default.
    EXPECT_EQ(cm.config().get_or("editor.tabSize", wxString { "<missing>" }), "8");
    EXPECT_EQ(
        cm.baseline(ConfigManager::Category::Config).get_or("editor.tabSize", wxString { "<missing>" }),
        "4"
    );
}

TEST_F(ConfigManagerTests, SaveMatchingBaselineProducesNoOverlayFile) {
    const TempDir tmp;
    const auto ideDir = seedBundle(tmp,
        "[editor]\n"
        "tabSize=4\n");

    ConfigManager cm(tmp.path(), ideDir, "");
    // Mutate then revert — diff against baseline is empty.
    cm.config()["editor"]["tabSize"] = "8";
    cm.config()["editor"]["tabSize"] = "4";
    cm.save(ConfigManager::Category::Config);

    EXPECT_FALSE(wxFileExists(ideDir + "/" + overlayBasename()));
}

TEST_F(ConfigManagerTests, SaveDivergentValueWritesPrunedOverlay) {
    const TempDir tmp;
    const auto ideDir = seedBundle(tmp,
        "[editor]\n"
        "tabSize=4\n"
        "theme=dark\n");

    ConfigManager cm(tmp.path(), ideDir, "");
    cm.config()["editor"]["tabSize"] = "8";
    cm.save(ConfigManager::Category::Config);

    const wxString overlayPath = ideDir + "/" + overlayBasename();
    ASSERT_TRUE(wxFileExists(overlayPath));

    // Parse the produced overlay and confirm it carries only the divergence.
    wxFFileInputStream in(overlayPath);
    const wxFileConfig produced(in, wxConvUTF8);
    wxString value;
    EXPECT_TRUE(produced.Read("editor/tabSize", &value));
    EXPECT_EQ(value, "8");
    EXPECT_FALSE(produced.Read("editor/theme", &value));
}

TEST_F(ConfigManagerTests, SaveResetToBaselineDeletesExistingOverlay) {
    const TempDir tmp;
    const auto ideDir = seedBundle(tmp,
        "[editor]\n"
        "tabSize=4\n");
    // Pre-existing overlay from a previous run that we now revert.
    tmp.write("ide/" + overlayBasename(),
        "[editor]\n"
        "tabSize=8\n");

    ConfigManager cm(tmp.path(), ideDir, "");
    EXPECT_EQ(cm.config().get_or("editor.tabSize", wxString {}), "8");

    cm.config()["editor"]["tabSize"] = "4";
    cm.save(ConfigManager::Category::Config);

    EXPECT_FALSE(wxFileExists(ideDir + "/" + overlayBasename()));
}

TEST_F(ConfigManagerTests, ReadOnlyRoutesOverlayToUserDataDir) {
    const TempDir tmp;
    const auto ideDir = seedBundle(tmp,
        "[editor]\n"
        "tabSize=4\n",
        /*readOnly=*/true);

    ConfigManager cm(tmp.path(), ideDir, "", tmp.path() + "/userdata");
    cm.config()["editor"]["tabSize"] = "8";
    cm.save(ConfigManager::Category::Config);

    EXPECT_FALSE(wxFileExists(ideDir + "/" + overlayBasename()));
    EXPECT_TRUE(wxFileExists(tmp.path() + "/userdata/" + overlayBasename()));
}

TEST_F(ConfigManagerTests, ReadOnlyLoadsOverlayFromUserDataDir) {
    // Round-trip: write an overlay into the user dir, construct
    // ConfigManager pointing at the same dir, confirm the overlay is
    // picked up during load (not the absent bundle-adjacent one).
    const TempDir tmp;
    const auto ideDir = seedBundle(tmp,
        "[editor]\n"
        "tabSize=4\n",
        /*readOnly=*/true);
    tmp.write("userdata/" + overlayBasename(),
        "[editor]\n"
        "tabSize=12\n");

    ConfigManager cm(tmp.path(), ideDir, "", tmp.path() + "/userdata");
    EXPECT_EQ(cm.config().get_or("editor.tabSize", wxString { "<missing>" }), "12");
}

// ---------------------------------------------------------------------------
// Theme two-dir enumeration + path resolution (READONLY only)
// ---------------------------------------------------------------------------

TEST_F(ConfigManagerTests, GetAllThemesPortableEnumeratesBundleOnly) {
    const TempDir tmp;
    const auto ideDir = seedBundle(tmp);
    tmp.write("ide/themes/dark.ini", "[Default]\n");
    tmp.write("ide/themes/light.ini", "[Default]\n");
    // userdata exists but no READONLY — its themes/ must not contribute.
    tmp.write("userdata/themes/ignored.ini", "[Default]\n");

    const ConfigManager cm(tmp.path(), ideDir, "", tmp.path() + "/userdata");

    const auto themes = cm.getAllThemes();
    ASSERT_EQ(themes.size(), 2);
    EXPECT_EQ(wxFileName(themes.at(0)).GetFullName(), "dark.ini");
    EXPECT_EQ(wxFileName(themes.at(1)).GetFullName(), "light.ini");
}

TEST_F(ConfigManagerTests, GetAllThemesReadOnlyMergesBundleAndUserDirs) {
    const TempDir tmp;
    const auto ideDir = seedBundle(tmp, "\n", /*readOnly=*/true);
    tmp.write("ide/themes/dark.ini", "[Default]\n");
    tmp.write("ide/themes/light.ini", "[Default]\n");
    tmp.write("userdata/themes/solarized.ini", "[Default]\n");

    const ConfigManager cm(tmp.path(), ideDir, "", tmp.path() + "/userdata");

    const auto themes = cm.getAllThemes();
    ASSERT_EQ(themes.size(), 3);
    // Sorted by basename across both dirs.
    EXPECT_EQ(wxFileName(themes.at(0)).GetFullName(), "dark.ini");
    EXPECT_EQ(wxFileName(themes.at(1)).GetFullName(), "light.ini");
    EXPECT_EQ(wxFileName(themes.at(2)).GetFullName(), "solarized.ini");
}

TEST_F(ConfigManagerTests, GetAllThemesUserDirWinsOnBasenameCollision) {
    const TempDir tmp;
    const auto ideDir = seedBundle(tmp, "\n", /*readOnly=*/true);
    tmp.write("ide/themes/dark.ini", "[Default]\n");
    tmp.write("userdata/themes/dark.ini", "[Default]\n");

    const ConfigManager cm(tmp.path(), ideDir, "", tmp.path() + "/userdata");

    const auto themes = cm.getAllThemes();
    ASSERT_EQ(themes.size(), 1);
    EXPECT_EQ(wxFileName(themes.at(0)).GetPath(), normDir(tmp.path() + "/userdata/themes"));
}

TEST_F(ConfigManagerTests, GetAllThemesKeepsNamesOutsideTheCodePage) {
    // Japanese + Cyrillic names, and a Japanese extension that must be skipped.
    const auto japanese = wxString::FromUTF8("\xE6\x97\xA5");
    const auto cyrillic = wxString::FromUTF8("\xD0\xBA");
    const TempDir tmp;
    const auto ideDir = seedBundle(tmp, "\n", /*readOnly=*/true);
    tmp.write("ide/themes/" + japanese + ".ini", "[Default]\n");
    tmp.write("ide/themes/dark." + japanese, "[Default]\n");
    tmp.write("userdata/themes/" + cyrillic + ".ini", "[Default]\n");

    const ConfigManager cm(tmp.path(), ideDir, "", tmp.path() + "/userdata");

    const auto themes = cm.getAllThemes();
    ASSERT_EQ(themes.size(), 2);
    EXPECT_EQ(wxFileName(themes.at(0)).GetFullName(), cyrillic + ".ini");
    EXPECT_EQ(wxFileName(themes.at(1)).GetFullName(), japanese + ".ini");
}

TEST_F(ConfigManagerTests, ThemePathReadOnlyPrefersUserOverride) {
    const TempDir tmp;
    const auto ideDir = seedBundle(tmp, "\n", /*readOnly=*/true);
    tmp.write("ide/themes/dark.ini", "[Default]\n");
    tmp.write("userdata/themes/dark.ini", "[Default]\n");

    const ConfigManager cm(tmp.path(), ideDir, "", tmp.path() + "/userdata");

    EXPECT_EQ(
        wxFileName(cm.themePath("themes/dark.ini")).GetPath(),
        normDir(tmp.path() + "/userdata/themes")
    );
}

TEST_F(ConfigManagerTests, ThemePathReadOnlyFallsBackToBundleWhenUserMissing) {
    const TempDir tmp;
    const auto ideDir = seedBundle(tmp, "\n", /*readOnly=*/true);
    tmp.write("ide/themes/dark.ini", "[Default]\n");

    const ConfigManager cm(tmp.path(), ideDir, "", tmp.path() + "/userdata");

    EXPECT_EQ(
        wxFileName(cm.themePath("themes/dark.ini")).GetPath(),
        normDir(ideDir + "/themes")
    );
}

TEST_F(ConfigManagerTests, ThemePathPortableIgnoresUserDir) {
    const TempDir tmp;
    const auto ideDir = seedBundle(tmp);
    tmp.write("ide/themes/dark.ini", "[Default]\n");
    tmp.write("userdata/themes/dark.ini", "[Default]\n");

    // No READONLY sentinel → user dir is ignored even though it exists.
    const ConfigManager cm(tmp.path(), ideDir, "", tmp.path() + "/userdata");

    EXPECT_EQ(
        wxFileName(cm.themePath("themes/dark.ini")).GetPath(),
        normDir(ideDir + "/themes")
    );
}

TEST_F(ConfigManagerTests, SaveLocaleIsRefusedAndLeavesBundleFileUntouched) {
    // Locale is bundle-only — no code path should ever ask the IDE to
    // write it. `save(Locale)` must refuse rather than truncate the
    // shipped locale file (which would happen under portable mode where
    // the bundle dir is writable). Asserts both branches: in-memory
    // mutation does not reach disk, and the on-disk file is byte-for-
    // byte unchanged.
    const TempDir tmp;
    const auto ideDir = seedBundle(tmp, "locale=locales/en.ini\n");
    tmp.write("ide/locales/en.ini",
        "[strings]\n"
        "greeting=Hello\n");

    ConfigManager cm(tmp.path(), ideDir, "");
    ASSERT_EQ(cm.locale().get_or("strings.greeting", wxString {}), "Hello");

    // Mutate in-memory then attempt to persist. For any other category
    // this would round-trip to disk; for Locale we expect a refusal.
    cm.locale()["strings"]["greeting"] = "Bonjour";
    cm.save(ConfigManager::Category::Locale);

    wxFFileInputStream roundTripStream(ideDir + "/locales/en.ini");
    const wxFileConfig roundTrip(roundTripStream, wxConvUTF8);
    wxString value;
    ASSERT_TRUE(roundTrip.Read("strings/greeting", &value));
    EXPECT_EQ(value, "Hello");
}

TEST_F(ConfigManagerTests, RelativeOfUserDataPathStripsUserDataPrefix) {
    // Regression: under READONLY, `themesWriteDir()` returns
    // `<UserDataDir>/themes/`, so a theme saved there yields an absolute
    // path. `relative()` must strip the `m_userDataDir` prefix the same
    // way it strips `m_ideDir` — otherwise `config["theme"]` ends up
    // storing the full absolute path and leaks the user's home dir
    // into the overlay file.
    const TempDir tmp;
    const auto ideDir = seedBundle(tmp, "\n", /*readOnly=*/true);
    tmp.write("userdata/themes/modern-dark.ini", "[Default]\n");

    const ConfigManager cm(tmp.path(), ideDir, "", tmp.path() + "/userdata");

    EXPECT_EQ(
        cm.relative(std::filesystem::path { tmp.path().ToStdString() + "/userdata/themes/modern-dark.ini" }),
        std::filesystem::path { "themes/modern-dark.ini" }
    );
}

TEST_F(ConfigManagerTests, ThemesWriteDirRoutesByReadOnly) {
    // Portable → bundle themes dir; READONLY → user themes dir. This is
    // the rule ThemePage::onSaveTheme uses to redirect save targets so
    // edits to a bundle-shipped theme land in the user-writable copy.
    const TempDir tmp;
    const auto ideDir = seedBundle(tmp);

    // Portable
    {
        const ConfigManager cm(tmp.path(), ideDir, "");
        EXPECT_EQ(normDir(cm.themesWriteDir()), normDir(ideDir + "/themes"));
    }

    // READONLY routes to user dir
    tmp.write("ide/READONLY", "");
    {
        const ConfigManager cm(tmp.path(), ideDir, "", tmp.path() + "/userdata");
        EXPECT_EQ(normDir(cm.themesWriteDir()), normDir(tmp.path() + "/userdata/themes"));
    }
}

TEST_F(ConfigManagerTests, ReloadConfigCascadesSubCategoriesToDirectMode) {
    // Default-boot start with overlay-mode keywords. After
    // `reloadConfig(PATH)` flips to explicit mode, mutating and saving
    // keywords must hit the base file directly — no `.local.ini` is
    // produced, because the sub-category strategy was rebuilt under
    // the new mode.
    const TempDir tmp;
    const auto ideDir = seedBundle(tmp, "keywords=keywords.ini\n");
    tmp.write("ide/keywords.ini",
        "[functions]\n"
        "Print=1\n");
    tmp.write("explicit.ini", "keywords=alt_keywords.ini\n");
    tmp.write("alt_keywords.ini",
        "[functions]\n"
        "Foo=1\n");

    ConfigManager cm(tmp.path(), ideDir, "");
    EXPECT_EQ(cm.keywords().get_or("functions.Print", wxString { "<missing>" }), "1");

    cm.reloadConfig(tmp.path() + "/explicit.ini");

    // New keywords visible; old keywords gone.
    EXPECT_EQ(cm.keywords().get_or("functions.Foo", wxString { "<missing>" }), "1");
    EXPECT_EQ(cm.keywords().get_or("functions.Print", wxString { "<missing>" }), "<missing>");

    // Mutate + save. Direct mode → base file overwritten, no overlay.
    cm.keywords()["functions"]["Bar"] = "1";
    cm.save(ConfigManager::Category::Keywords);

    EXPECT_FALSE(wxFileExists(tmp.path() + "/alt_keywords.local.ini"));

    wxFFileInputStream in(tmp.path() + "/alt_keywords.ini");
    const wxFileConfig produced(in, wxConvUTF8);
    wxString value;
    EXPECT_TRUE(produced.Read("functions/Bar", &value));
    EXPECT_EQ(value, "1");
}

TEST_F(ConfigManagerTests, SetCategoryPathInheritsBootModeStrategy) {
    // Default-boot rotation. `setCategoryPath` flows through `load()`
    // which calls `buildStrategy()` under the current mode (Overlay),
    // so the new sub-category gets an overlay path alongside its base.
    const TempDir tmp;
    const auto ideDir = seedBundle(tmp, "keywords=keywords.ini\n");
    tmp.write("ide/keywords.ini",
        "[functions]\n"
        "Print=1\n");
    tmp.write("ide/alt_keywords.ini",
        "[functions]\n"
        "Alt=1\n");

    ConfigManager cm(tmp.path(), ideDir, "");
    cm.setCategoryPath(ConfigManager::Category::Keywords, ideDir + "/alt_keywords.ini");

    EXPECT_EQ(cm.keywords().get_or("functions.Alt", wxString { "<missing>" }), "1");
    EXPECT_EQ(cm.keywords().get_or("functions.Print", wxString { "<missing>" }), "<missing>");

    cm.keywords()["functions"]["Bar"] = "1";
    cm.save(ConfigManager::Category::Keywords);

    // Overlay mode inherits → `.local.ini` lands next to the new base.
    EXPECT_TRUE(wxFileExists(ideDir + "/alt_keywords.local.ini"));
}

TEST_F(ConfigManagerTests, ExplicitConfigPathBypassesOverlay) {
    // `--config=PATH` semantics: even with READONLY sentinel and an
    // overlay file alongside, the explicit path is treated as a single
    // self-contained config. Saves go back to PATH directly.
    const TempDir tmp;
    tmp.write("explicit.ini",
        "[editor]\n"
        "tabSize=4\n");
    tmp.write("explicit.local.ini",
        "[editor]\n"
        "tabSize=999\n");

    ConfigManager cm(tmp.path(), tmp.path(), "explicit.ini");
    // Overlay must be ignored — root reflects the explicit file only.
    EXPECT_EQ(cm.config().get_or("editor.tabSize", wxString {}), "4");

    cm.config()["editor"]["tabSize"] = "16";
    cm.save(ConfigManager::Category::Config);

    // Save must overwrite explicit.ini, not produce any new overlay.
    wxFFileInputStream in(tmp.path() + "/explicit.ini");
    const wxFileConfig roundTrip(in, wxConvUTF8);
    wxString value;
    EXPECT_TRUE(roundTrip.Read("editor/tabSize", &value));
    EXPECT_EQ(value, "16");
}

// ---------------------------------------------------------------------------
// isEditorFile — "does fbide open this itself?" used by the file browser.
// Matches the bare name against the editor-type globs, the `session` key, and the
// hidden `plaintext` key — so `*.ext` globs and extensionless names (Makefile,
// README) resolve. `plaintext` is matched here but never shown in file dialogs.
// ---------------------------------------------------------------------------

TEST_F(ConfigManagerTests, IsEditorFileMatchesExtensionsBareNamesAndSession) {
    const TempDir tmp;
    tmp.write("config.ini",
        "version=0.5.0\n"
        "[filePatterns]\n"
        "freebasic=*.bas;*.bi\n"
        "markdown=*.md\n"
        "makefile=*.mk;Makefile;GNUmakefile\n"
        "text=*.txt\n"
        "plaintext=README;LICENSE\n"
        "session=*.fbs\n");
    ConfigManager cm(tmp.path(), tmp.path(), "config.ini");

    // `*.ext` globs.
    EXPECT_TRUE(cm.isEditorFile("main.bas"));
    EXPECT_TRUE(cm.isEditorFile("notes.txt"));
    EXPECT_TRUE(cm.isEditorFile("README.md")); // extended name → markdown glob
    // Extensionless names via the hidden `plaintext` key.
    EXPECT_TRUE(cm.isEditorFile("Makefile"));
    EXPECT_TRUE(cm.isEditorFile("GNUmakefile"));
    EXPECT_TRUE(cm.isEditorFile("README"));
    EXPECT_TRUE(cm.isEditorFile("LICENSE"));
    // Session files open in fbide too (matched outside kEditorFileTypeKeys).
    EXPECT_TRUE(cm.isEditorFile("project.fbs"));
    // Case-insensitive on every platform (globs are lowercased).
    EXPECT_TRUE(cm.isEditorFile("readme"));
    EXPECT_TRUE(cm.isEditorFile("MAIN.BAS"));
    // A bare-name glob is exact — it must not match a longer name.
    EXPECT_FALSE(cm.isEditorFile("Makefile.bak"));
    // Unknown types hand off to the OS default app.
    EXPECT_FALSE(cm.isEditorFile("photo.png"));
    EXPECT_FALSE(cm.isEditorFile("archive.zip"));
}

// ---------------------------------------------------------------------------
// documentTypeForPath — derive the editor document type from a file name by
// matching it against the [filePatterns] globs. Every pattern key is consulted
// except the non-editor keys (fbide / compiler / session / help), so those
// globs never decide highlighting even when they overlap real extensions.
// ---------------------------------------------------------------------------

TEST_F(ConfigManagerTests, DocumentTypeForPathMatchesPatternGlobs) {
    const TempDir tmp;
    tmp.write("config.ini",
        "version=0.5.0\n"
        "[filePatterns]\n"
        "fbide=*.bas;*.bi;*.inc;*.fbs\n" // umbrella filter — excluded from typing
        "freebasic=*.bas;*.bi;*.inc\n"
        "markdown=*.md;*.markdown\n"
        "json=*.json;*.json5\n"
        "text=*.txt\n"
        "compiler=fbc.exe;*.exe\n" // excluded
        "session=*.fbs\n"          // excluded
        "help=*.chm\n");           // excluded
    ConfigManager cm(tmp.path(), tmp.path(), "config.ini");

    // FreeBASIC sources, including the .inc include files from issue #128.
    EXPECT_EQ(cm.documentTypeForPath("main.bas"), DocumentType::FreeBASIC);
    EXPECT_EQ(cm.documentTypeForPath("header.bi"), DocumentType::FreeBASIC);
    EXPECT_EQ(cm.documentTypeForPath("physics.inc"), DocumentType::FreeBASIC);
    // Other editor types.
    EXPECT_EQ(cm.documentTypeForPath("notes.md"), DocumentType::Markdown);
    EXPECT_EQ(cm.documentTypeForPath("data.json5"), DocumentType::Json);
    EXPECT_EQ(cm.documentTypeForPath("readme.txt"), DocumentType::Text);
    // Case-insensitive (globs are lower-cased).
    EXPECT_EQ(cm.documentTypeForPath("PHYSICS.INC"), DocumentType::FreeBASIC);
    // Excluded keys never decide the type: .exe (compiler), .chm (help), and
    // .fbs (session/fbide) all fall through to Text.
    EXPECT_EQ(cm.documentTypeForPath("fbc.exe"), DocumentType::Text);
    EXPECT_EQ(cm.documentTypeForPath("manual.chm"), DocumentType::Text);
    EXPECT_EQ(cm.documentTypeForPath("project.fbs"), DocumentType::Text);
    // Unknown extension → Text.
    EXPECT_EQ(cm.documentTypeForPath("photo.png"), DocumentType::Text);
}
