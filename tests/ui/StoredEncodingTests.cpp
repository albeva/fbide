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
#include "document/DocumentManager.hpp"
#include "editor/Editor.hpp"
#include "workspace/Project.hpp"
#include "workspace/WorkspaceManager.hpp"

using namespace fbide;
namespace fs = std::filesystem;

namespace {

/// "' €é" in Windows-1252. Not valid UTF-8, and ISO-8859-1, the last resort
/// for such files, has no euro sign.
constexpr auto kWindows1252 = "' \x80\xE9\n";
constexpr auto kUtf8 = "' \xE2\x82\xAC\xC3\xA9\n";

/// Encodings stored in a project or a session decide how a file is read.
class StoredEncodingTests : public IdeTest {
protected:
    void SetUp() override {
        IdeTest::SetUp();
        m_file = write("util.bi", kWindows1252);
    }

    auto write(const std::string& name, const std::string& bytes) const -> fs::path {
        std::ofstream(m_dir / name, std::ios::binary) << bytes;
        return m_dir / name;
    }

    [[nodiscard]] static auto read(const fs::path& path) -> std::string {
        std::ifstream in(path, std::ios::binary);
        return { std::istreambuf_iterator(in), {} };
    }

    /// A project with util.bi, for which it stores `encoding`.
    [[nodiscard]] auto openProject(const std::string& encoding) -> Project* {
        const auto path = write(
            "demo.fbp",
            "format=1\nname=demo\n[files]\nd4Rb9nW=util.bi\n[options/d4Rb9nW]\nencoding=" + encoding + "\n"
        );
        workspace().openFile(path);
        auto* doc = m_ctx->getDocumentManager().findByPath(m_file);
        return doc != nullptr ? dynamic_cast<Project*>(doc->getProject()) : nullptr;
    }

    [[nodiscard]] auto workspace() const -> WorkspaceManager& { return m_ctx->getWorkspaceManager(); }

    static void expectText(Document* doc, const TextEncoding encoding) {
        ASSERT_NE(doc, nullptr);
        ASSERT_NE(doc->getEditor(), nullptr);
        EXPECT_EQ(doc->getEditor()->GetText().utf8_string(), kUtf8);
        EXPECT_EQ(doc->getEncoding().toString(), encoding.toString());
        EXPECT_FALSE(doc->isModified());
    }

    fs::path m_file;
};

TEST_F(StoredEncodingTests, ProjectFileIsReadWithIt) {
    auto* project = openProject("Windows-1252");
    ASSERT_NE(project, nullptr);
    expectText(workspace().openFile(m_file), TextEncoding::Windows_1252);

    // Closing the project writes the .fbp again.
    ASSERT_TRUE(workspace().closeProject(*project));
    EXPECT_NE(read(m_dir / "demo.fbp").find("encoding=Windows-1252\n"), std::string::npos);
}

TEST_F(StoredEncodingTests, SessionFileIsReadWithIt) {
    const auto session = write(
        "demo.fbs", "[session]\nversion=3\nselectedTab=0\n[file_000]\npath=util.bi\nencoding=Windows-1252\ncursor=3\n"
    );
    workspace().openFile(session);
    auto* doc = m_ctx->getDocumentManager().findByPath(m_file);
    expectText(doc, TextEncoding::Windows_1252);
    EXPECT_EQ(doc->getEditor()->GetCurrentPos(), 3);
}

TEST_F(StoredEncodingTests, SessionWithoutEncodingUsesTheEditorDefault) {
    // A session is personal and leaves out what equals the editor settings.
    m_ctx->getConfigManager().config()["editor"]["encoding"] = "Windows-1252";
    workspace().openFile(write("demo.fbs", "[session]\nversion=3\n[file_000]\npath=util.bi\n"));
    expectText(m_ctx->getDocumentManager().findByPath(m_file), TextEncoding::Windows_1252);
}

TEST_F(StoredEncodingTests, SessionKeepsUnsavedEditsOfAnOpenFile) {
    auto* doc = workspace().openFile(m_file);
    ASSERT_NE(doc, nullptr);
    doc->getEditor()->AppendText("print 1\n");
    workspace().openFile(write("demo.fbs", "[session]\nversion=3\n[file_000]\npath=util.bi\nencoding=Windows-1252\n"));
    // The text was read as ISO-8859-1 and has to be written that way.
    EXPECT_EQ(doc->getEncoding(), TextEncoding::ISO_8859_1);
    EXPECT_TRUE(doc->isModified());
    doc->markSaved(); // no "save changes?" prompt
}

TEST_F(StoredEncodingTests, FileOpenedBeforeItsProjectIsReadAgain) {
    auto* doc = workspace().openFile(m_file);
    ASSERT_NE(doc, nullptr);
    EXPECT_EQ(doc->getEncoding(), TextEncoding::ISO_8859_1);

    ASSERT_NE(openProject("Windows-1252"), nullptr);
    EXPECT_EQ(workspace().openFile(m_file), doc); // same tab
    expectText(doc, TextEncoding::Windows_1252);
}

TEST_F(StoredEncodingTests, UnsavedEditsSurviveOpeningTheProject) {
    auto* doc = workspace().openFile(m_file);
    ASSERT_NE(doc, nullptr);
    doc->getEditor()->AppendText("print 1\n");
    ASSERT_NE(openProject("Windows-1252"), nullptr);
    EXPECT_TRUE(doc->getEditor()->GetText().Contains("print 1"));
    EXPECT_EQ(doc->getEncoding(), TextEncoding::ISO_8859_1);
    EXPECT_TRUE(doc->isModified());
    doc->markSaved();
}

TEST_F(StoredEncodingTests, FileConvertedOutsideTheIdeIsDetected) {
    write("util.bi", kUtf8);
    ASSERT_NE(openProject("Windows-1252"), nullptr);
    expectText(workspace().openFile(m_file), TextEncoding::UTF8);
}

TEST_F(StoredEncodingTests, DiscardedChangeIsForgotten) {
    auto* project = openProject("Windows-1252");
    ASSERT_NE(project, nullptr);
    auto* doc = workspace().openFile(m_file);
    ASSERT_NE(doc, nullptr);
    doc->setEncoding(TextEncoding::Windows_1251);
    EXPECT_TRUE(project->save().has_value()); // happens on any change to the project
    EXPECT_NE(read(m_dir / "demo.fbp").find("encoding=Windows-1252\n"), std::string::npos);

    doc->detachView(); // the editor goes away without a save
    EXPECT_EQ(doc->getEncoding(), TextEncoding::Windows_1252);
    EXPECT_FALSE(doc->isModified());
}

} // namespace
