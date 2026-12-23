//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
#include "pch.hpp"
#include <chrono>
#include <filesystem>
#include <fstream>
#include <wx/app.h>
#include <wx/evtloop.h>
#include <gtest/gtest.h>
#include "analyses/lexer/StyleLexer.hpp"
#include "app/App.hpp"
#include "app/Context.hpp"
#include "config/ConfigManager.hpp"
#include "document/Document.hpp"
#include "editor/Editor.hpp"
#include "ui/UIManager.hpp"
#include "utils/PathConversions.hpp"
#include "workspace/WorkspaceManager.hpp"

using namespace fbide;
namespace fs = std::filesystem;

namespace {

// No inactive `#if` branch here: dimming one repaints on every parse, which
// would hide a keyword match that is not refreshed by the parse itself.
constexpr auto kSource = "function greet(who as string) as string\n"
                         "    print \"hello\"\n"
                         "    return \"x\"\n"
                         "end function\n";

/// `App` instance for `Context` to refer to. Constructing any wxApp takes over
/// `wxTheApp`, so hand that straight back to the test runner's own app.
class ScopedApp final {
public:
    NO_COPY_AND_MOVE(ScopedApp)
    ScopedApp()
    : m_runner(wxApp::GetInstance())
    , m_app(std::make_unique<App>()) {
        wxApp::SetInstance(m_runner);
    }
    ~ScopedApp() {
        m_app.reset();
        wxApp::SetInstance(m_runner);
    }
    [[nodiscard]] auto get() -> App& { return *m_app; }

private:
    wxAppConsole* m_runner;
    std::unique_ptr<App> m_app;
};

/// The keyword match reads the document's symbol table, so unlike the other
/// editor tests these need the whole IDE: main frame, open documents and the
/// intellisense worker. The test-owned resources are too minimal for the main
/// frame (no menu labels), so run on a private copy of the shipped ones —
/// private because closing the frame saves config and file history.
class EditorKeywordMatchTests : public testing::Test {
protected:
    void SetUp() override {
        m_dir = fs::temp_directory_path() / ("fbide-keyword-match-" + std::to_string(wxGetProcessId()));
        fs::remove_all(m_dir);
        fs::create_directories(m_dir);
        fs::copy(fs::path(FBIDE_SHIPPED_RESOURCES_DIR) / "ide", m_dir / "ide", fs::copy_options::recursive);
        // Without the sentinel everything is written inside the copy, never to
        // the user's own FBIde settings.
        fs::remove(m_dir / "ide" / "READONLY");
        m_file = m_dir / "greet.bas";
        std::ofstream(m_file, std::ios::binary) << kSource;

        m_ctx = std::make_unique<Context>(m_app.get(), toWxString(m_dir), wxString {}, "config_win.ini");
        auto& config = m_ctx->getConfigManager().config();
        config["editor"]["autoReload"] = false; // no file system watcher
        config["window"]["width"] = 800;
        config["window"]["height"] = 600;
        lexer::setFbKeywords(m_ctx->getConfigManager().keywords().at("groups"));
        m_ctx->getUIManager().createMainFrame();

        m_doc = m_ctx->getWorkspaceManager().openFile(m_file);
        ASSERT_NE(m_doc, nullptr);
        ASSERT_TRUE(pumpUntil([&] { return m_doc->getSymbolTable() != nullptr; }));
        editor().Bind(wxEVT_STC_UPDATEUI, [this](wxStyledTextEvent& event) {
            event.Skip();
            m_updates++;
        });
        pump(100);
    }

    void TearDown() override {
        if (m_doc != nullptr) {
            editor().SetSavePoint();
            m_doc->setModified(false); // no "save changes?" prompt
        }
        if (m_ctx != nullptr && m_ctx->getUIManager().getMainFrame() != nullptr) {
            m_ctx->getUIManager().getMainFrame()->Close();
            pump(50);
        }
        m_ctx.reset();
        fs::remove_all(m_dir);
    }

    [[nodiscard]] auto editor() const -> Editor& { return *m_doc->getEditor(); }

    /// Dispatch events by hand until `done` or the timeout. A repaint loop
    /// keeps the queue full forever, so neither `wxYield` nor a wxTimer would
    /// ever get to end the wait.
    template<typename F>
    auto pumpUntil(F done, const int timeoutMs = 5000) -> bool {
        const auto end = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeoutMs);
        while (!done()) {
            if (std::chrono::steady_clock::now() >= end) {
                return false;
            }
            if (m_loop.Pending()) {
                m_loop.Dispatch();
            } else {
                wxMilliSleep(1);
            }
            wxTheApp->ProcessPendingEvents();
            m_loop.ProcessIdle();
        }
        return true;
    }

    void pump(const int ms) {
        pumpUntil([] { return false; }, ms);
    }

    /// Move the caret the way the user does — a navigation key lifts the
    /// suppression that typing puts on match highlighting.
    void navigateTo(const int pos) {
        wxKeyEvent key(wxEVT_KEY_DOWN);
        key.m_keyCode = WXK_LEFT;
        editor().HandleWindowEvent(key);
        editor().GotoPos(pos);
        pump(100);
    }

    /// Number of UPDATEUI notifications raised while nothing is happening.
    auto idleUpdates() -> int {
        m_updates = 0;
        pump(200);
        return m_updates;
    }

    /// Start of `text` in the editor.
    [[nodiscard]] auto find(const wxString& text) const -> int {
        return editor().FindText(0, editor().GetLength(), text);
    }

    /// Every highlighted stretch, joined by `|`.
    [[nodiscard]] auto highlighted() const -> wxString {
        wxString result;
        const int len = editor().GetLength();
        for (int pos = 0; pos < len;) {
            const int end = editor().IndicatorEnd(Editor::kKeywordMatchIndicator, pos);
            const int stop = end > pos ? end : len;
            if (editor().IndicatorValueAt(Editor::kKeywordMatchIndicator, pos) != 0) {
                result += (result.empty() ? "" : "|") + editor().GetTextRange(pos, stop);
            }
            pos = stop;
        }
        return result;
    }

    ScopedApp m_app;
    wxEventLoop m_loop;
    wxEventLoopActivator m_active { &m_loop };
    fs::path m_dir;
    fs::path m_file;
    std::unique_ptr<Context> m_ctx;
    Document* m_doc = nullptr;
    int m_updates = 0;
};

// Repainting an unchanged match raises another content update, which used to
// lead straight back to the next repaint — a full CPU core for as long as the
// caret stayed put, and an app that could not go idle to close.
TEST_F(EditorKeywordMatchTests, SettlesWithCaretOnKeywordOrBrace) {
    // Include a dimmed branch, whose indicator must settle as well.
    const auto before = m_doc->getSymbolTable();
    editor().AppendText("#if 0\nprint \"dead\"\n#endif\n");
    ASSERT_TRUE(pumpUntil([&] { return m_doc->getSymbolTable() != before; }));

    for (const auto* word : { "function", "return", "end function", "(who", "#if", "print" }) {
        navigateTo(find(word));
        EXPECT_EQ(idleUpdates(), 0) << word;
    }
}

TEST_F(EditorKeywordMatchTests, HighlightedOnceSymbolsArrive) {
    EXPECT_EQ(editor().GetCurrentPos(), 0);
    EXPECT_EQ(highlighted(), "function|end function");
}

TEST_F(EditorKeywordMatchTests, FollowsCaret) {
    navigateTo(find("return"));
    EXPECT_EQ(highlighted(), "function|return|end function");
    navigateTo(find("print"));
    EXPECT_EQ(highlighted(), "");
    navigateTo(find("end function"));
    EXPECT_EQ(highlighted(), "function|end function");
}

TEST_F(EditorKeywordMatchTests, ClearedByTyping) {
    editor().InsertText(find("print"), "123 ");
    pump(100);
    EXPECT_EQ(highlighted(), "");
}

// Navigating before the edit is parsed matches against the old positions; the
// new table has to correct that without waiting for another caret move.
TEST_F(EditorKeywordMatchTests, CorrectedWhenEditIsParsed) {
    const auto before = m_doc->getSymbolTable();
    editor().InsertText(find("print"), "123 ");
    navigateTo(0);
    ASSERT_TRUE(pumpUntil([&] { return m_doc->getSymbolTable() != before; }));
    pump(100);
    EXPECT_EQ(highlighted(), "function|end function");
}

// Same spans, but replacing the text took the indicators with it.
TEST_F(EditorKeywordMatchTests, RepaintedAfterTextIsReplaced) {
    const auto text = editor().GetText();
    editor().disableTransforms(true);
    editor().SetText(text);
    editor().disableTransforms(false);
    editor().GotoPos(0);
    pump(100);
    EXPECT_EQ(highlighted(), "function|end function");
}

TEST_F(EditorKeywordMatchTests, FollowsDocumentType) {
    editor().setDocType(DocumentType::Text);
    EXPECT_EQ(highlighted(), "");
    editor().setDocType(DocumentType::FreeBASIC);
    EXPECT_EQ(highlighted(), "function|end function");
}

} // namespace
