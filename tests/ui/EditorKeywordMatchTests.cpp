//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
#include "pch.hpp"
#include <filesystem>
#include <fstream>
#include "IdeTest.hpp"
#include "document/Document.hpp"
#include "editor/Editor.hpp"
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

/// The keyword match reads the document's symbol table, so unlike the other
/// editor tests these need the whole IDE.
class EditorKeywordMatchTests : public IdeTest {
protected:
    void SetUp() override {
        IdeTest::SetUp();
        m_file = m_dir / "greet.bas";
        std::ofstream(m_file, std::ios::binary) << kSource;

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
        IdeTest::TearDown();
    }

    [[nodiscard]] auto editor() const -> Editor& { return *m_doc->getEditor(); }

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

    fs::path m_file;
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
