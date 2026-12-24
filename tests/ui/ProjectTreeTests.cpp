//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
#include "pch.hpp"
#include <filesystem>
#include <fstream>
#include <wx/choicdlg.h>
#include <wx/modalhook.h>
#include <wx/richmsgdlg.h>
#include <wx/stdpaths.h>
#ifdef __WXMSW__
#include <commctrl.h>
#include <wx/msw/wrapwin.h>
#else
#include <wx/uiaction.h>
#endif
#include "IdeTest.hpp"
#include "command/CommandEntry.hpp"
#include "command/CommandManager.hpp"
#include "compiler/BuildCommands.hpp"
#include "compiler/BuildPlan.hpp"
#include "compiler/CompilerConfigCatalog.hpp"
#include "compiler/CompilerManager.hpp"
#include "compiler/FbcDefines.hpp"
#include "compiler/MakeCommand.hpp"
#include "document/Document.hpp"
#include "document/DocumentManager.hpp"
#include "document/DocumentPath.hpp"
#include "editor/Editor.hpp"
#include "sidebar/FileActions.hpp"
#include "sidebar/FileIcons.hpp"
#include "sidebar/ProjectTreeView.hpp"
#include "ui/CompilerLog.hpp"
#include "ui/OutputConsole.hpp"
#include "ui/UIManager.hpp"
#include "utils/PathConversions.hpp"
#include "utils/PlatformTrash.hpp"
#include "workspace/Project.hpp"
#include "workspace/ProjectDependencies.hpp"
#include "workspace/ProjectSession.hpp"
#include "workspace/WorkspaceManager.hpp"
#include "workspace/settings/ProjectSettingsDialog.hpp"

using namespace fbide;
namespace fs = std::filesystem;
using Action = Project::Action;

namespace {
/// Where deleted files go, so that the tests don't fill the trash of the user.
/// Empty for a place without a trash, such as a network drive.
fs::path trashDir;
} // namespace

/// Takes the place of the one in the library. Like the Recycle Bin, it can't take
/// a folder while something below it is watched.
auto fbide::moveToTrash(const fs::path& path) -> bool {
    std::error_code ec;
    if (!trashDir.empty()) {
        fs::rename(path, trashDir / path.filename(), ec);
    }
    return !trashDir.empty() && !ec;
}

namespace {

/// Answers message boxes instead of the user, and counts them.
class DialogAnswer final : public wxModalDialogHook {
public:
    explicit DialogAnswer(const int answer)
    : DialogAnswer(answer, answer) {}
    DialogAnswer(const int first, const int others)
    : m_first(first)
    , m_others(others) {
        Register();
    }
    [[nodiscard]] auto count() const -> int { return m_count; }
    /// What the last message box said.
    [[nodiscard]] auto text() const -> const wxString& { return m_text; }

private:
    auto Enter(wxDialog* dialog) -> int override {
        if (const auto* message = dynamic_cast<wxMessageDialogBase*>(dialog)) {
            m_text = message->GetMessage() + "\n" + message->GetExtendedMessage();
        }
        return m_count++ == 0 ? m_first : m_others;
    }
    int m_first;
    int m_others;
    wxString m_text;
    int m_count = 0;
};

/// Chooses a file in the dialog, and agrees to everything else.
class ChooseFile final : public wxModalDialogHook {
public:
    explicit ChooseFile(const fs::path& path)
    : m_path(toWxString(path)) {
        Register();
    }

private:
    auto Enter(wxDialog* dialog) -> int override {
        auto* chooser = dynamic_cast<wxFileDialog*>(dialog);
        if (chooser == nullptr) {
            return wxID_YES;
        }
        chooser->SetPath(m_path);
        return wxID_OK;
    }
    wxString m_path;
};

/// Answers message boxes with Yes and ticks their checkbox, and picks the second
/// entry of a list. Doesn't open the settings for the compiler that is missing.
class BuildAnswers final : public wxModalDialogHook {
public:
    BuildAnswers() { Register(); }
    /// The titles and texts of all dialogs, one per line.
    [[nodiscard]] auto log() const -> const wxString& { return m_log; }

private:
    auto Enter(wxDialog* dialog) -> int override {
        if (auto* list = dynamic_cast<wxSingleChoiceDialog*>(dialog)) {
            m_log += "list\n";
            list->SetSelection(1);
            return wxID_OK;
        }
        if (auto* message = dynamic_cast<wxRichMessageDialogBase*>(dialog)) {
            message->ShowCheckBox("", true);
        }
        const auto* message = dynamic_cast<wxMessageDialogBase*>(dialog);
        const auto text = message != nullptr ? message->GetMessage() : dialog->GetTitle();
        m_log += text + "\n";
        return text.Contains("compiler not found") ? wxID_NO : wxID_YES;
    }
    wxString m_log;
};

/// Calls a function for each modal dialog, which returns the answer. The dialog opens when that is `wxID_NONE`.
class OnDialog final : public wxModalDialogHook {
public:
    explicit OnDialog(std::function<int(wxDialog*)> answer)
    : m_answer(std::move(answer)) {
        Register();
    }

private:
    auto Enter(wxDialog* dialog) -> int override { return m_answer(dialog); }
    std::function<int(wxDialog*)> m_answer;
};

/// `build` has keys for the whole project first, and then the settings of its targets.
auto splitBuild(const std::string& build) -> std::pair<std::string, std::string> {
    std::size_t end = 0;
    while (build.compare(end, 5, "type=") == 0 || build.compare(end, 7, "method=") == 0) {
        end = build.find('\n', end) + 1;
    }
    return { build.substr(0, end), build.substr(end) };
}

/// The sections of a project file for `build`, with one target.
auto makeSections(const std::string& build) -> std::string {
    const auto [keys, settings] = splitBuild(build);
    const bool hasSettings = !settings.empty() && settings.front() != '[';
    return "[build]\n" + keys + (hasSettings ? "[targets]\nq7Lm2Xc=Default\n[targets/q7Lm2Xc]\n" : "") + settings;
}

/// Works with the tree of an open project the way a user does.
class ProjectTreeTests : public IdeTest {
protected:
    void SetUp() override {
        IdeTest::SetUp();
        m_root = m_dir / "demo";
        trashDir = m_dir / "trash";
        fs::create_directories(trashDir);
        fs::create_directories(m_root / "src" / "net");
        fs::create_directories(m_root / "lib");
        write("main.bas", "print 1\n");
        write("src/util.bas", "print 2\n");
        write("src/net/socket.bas", "print 3\n");
        write("demo.fbp", "format=1\nname=Demo\n"
                          "[folders]\naZ3kP9q=src\nb5Tn2Xe=lib\n"
                          "[folders/aZ3kP9q]\nc1Qf8Lp=net\n"
                          "[files]\nd4Rb9nW=main.bas\n"
                          "[files/aZ3kP9q]\ne8Tz3kP=util.bas\n"
                          "[files/c1Qf8Lp]\nf2Yh7Qm=socket.bas\n");
        open();
    }

    void open() {
        m_project = m_ctx->getWorkspaceManager().loadProject(m_root / "demo.fbp");
        ASSERT_NE(m_project, nullptr);
        m_tree = findTree(m_ctx->getUIManager().getMainFrame());
        ASSERT_NE(m_tree, nullptr);
        pump(20);
    }

    static auto findTree(wxWindow* window) -> ProjectTreeView* {
        if (auto* tree = dynamic_cast<ProjectTreeView*>(window)) {
            return tree;
        }
        for (auto* child : window->GetChildren()) {
            if (auto* tree = findTree(child)) {
                return tree;
            }
        }
        return nullptr;
    }

    void write(const char* name, const char* text) const {
        std::ofstream(m_root / name, std::ios::binary) << text;
    }

    [[nodiscard]] auto read(const char* name) const -> std::string {
        std::ifstream in(m_root / name, std::ios::binary);
        return { std::istreambuf_iterator(in), {} };
    }

    /// The labels below `parent`, folders with their content in brackets.
    [[nodiscard]] auto outline(const wxTreeItemId parent) const -> wxString {
        wxString result;
        wxTreeItemIdValue cookie = nullptr;
        for (auto item = m_tree->GetFirstChild(parent, cookie); item.IsOk(); item = m_tree->GetNextChild(parent, cookie)) {
            result += (result.empty() ? "" : " ") + m_tree->GetItemText(item).Trim();
            if (const auto inner = outline(item); !inner.empty()) {
                result += "[" + inner + "]";
            }
        }
        return result;
    }
    [[nodiscard]] auto outline() const -> wxString { return outline(top()); }

    /// The item of the open project, or of one that it uses.
    [[nodiscard]] auto top(const int index = 0) const -> wxTreeItemId {
        wxTreeItemIdValue cookie = nullptr;
        auto item = m_tree->GetFirstChild(m_tree->GetRootItem(), cookie);
        for (int count = 0; count < index && item.IsOk(); count++) {
            item = m_tree->GetNextSibling(item);
        }
        return item;
    }

    /// The item with this path of labels, for example "src/util.bas"; "" is the root.
    [[nodiscard]] auto item(const wxString& path) const -> wxTreeItemId {
        auto current = top();
        for (const auto& label : wxSplit(path, '/')) {
            wxTreeItemIdValue cookie = nullptr;
            auto child = m_tree->GetFirstChild(current, cookie);
            while (child.IsOk() && m_tree->GetItemText(child) != label) {
                child = m_tree->GetNextChild(current, cookie);
            }
            EXPECT_TRUE(child.IsOk()) << path << " in " << outline();
            current = child;
        }
        return current;
    }

    [[nodiscard]] auto selected() const -> wxString { return m_tree->GetItemText(m_tree->GetSelection()); }

    /// Choose an entry of the context menu of `target`.
    void choose(const wxTreeItemId target, const int id) {
        m_tree->SelectItem(target);
        wxCommandEvent event(wxEVT_MENU, id);
        m_tree->ProcessWindowEvent(event);
        pump(20);
    }
    void choose(const wxTreeItemId target, const Action action) {
        choose(target, FileActions::OwnerFirst + static_cast<int>(action));
    }

    /// Press a key that ends the label editor.
    void press(const int key) {
        ASSERT_NE(m_tree->GetEditControl(), nullptr);
        bool ended = false;
        const auto onEnd = [&ended](wxTreeEvent& event) {
            ended = true;
            event.Skip();
        };
        m_tree->Bind(wxEVT_TREE_END_LABEL_EDIT, onEnd);
#ifdef __WXMSW__
        ::PostMessage(m_tree->GetEditControl()->GetHWND(), WM_KEYDOWN, key == WXK_ESCAPE ? VK_ESCAPE : VK_RETURN, 0);
#else
        wxUIActionSimulator {}.Char(key);
#endif
        EXPECT_TRUE(pumpUntil([&] { return ended; }));
        m_tree->Unbind(wxEVT_TREE_END_LABEL_EDIT, onEnd);
        pump(20); // the tree acts on it after the event
    }

    /// Replace the text in the label editor, and confirm it.
    void enter(const wxString& name) {
        ASSERT_NE(m_tree->GetEditControl(), nullptr);
        m_tree->GetEditControl()->SetValue(name);
        press(WXK_RETURN);
    }

    /// The middle of an item.
    [[nodiscard]] auto positionOf(const wxTreeItemId item) const -> wxPoint {
        wxRect rect;
        EXPECT_TRUE(m_tree->GetBoundingRect(item, rect, true));
        return rect.GetPosition() + (rect.GetSize() / 2);
    }

    void beginDrag(const wxTreeItemId source) {
        wxTreeEvent event(wxEVT_TREE_BEGIN_DRAG, m_tree, source);
        event.SetPoint(positionOf(source));
        event.Veto();
        m_tree->ProcessWindowEvent(event);
        EXPECT_FALSE(event.IsAllowed()); // else wxWidgets does the dragging
    }

    void sendMouse(const wxEventType type, const wxPoint& position) {
        wxMouseEvent event(type);
        event.SetEventObject(m_tree);
        event.SetPosition(position);
        event.SetLeftDown(type == wxEVT_MOTION);
        m_tree->ProcessWindowEvent(event);
        pump(20);
    }

    void drag(const wxTreeItemId source, const wxTreeItemId target) {
        beginDrag(source);
        sendMouse(wxEVT_MOTION, positionOf(target));
        sendMouse(wxEVT_LEFT_UP, positionOf(target));
    }

    /// Labels of the items that are marked as the place for a drop.
    [[nodiscard]] auto marked() const -> wxString {
        wxString result;
#ifdef __WXMSW__
        const std::function<void(wxTreeItemId)> visit = [&](const wxTreeItemId parent) {
            const auto state = ::SendMessage(m_tree->GetHWND(), TVM_GETITEMSTATE, reinterpret_cast<WPARAM>(parent.GetID()), TVIS_DROPHILITED);
            if ((state & TVIS_DROPHILITED) != 0) {
                result += m_tree->GetItemText(parent);
            }
            wxTreeItemIdValue cookie = nullptr;
            for (auto item = m_tree->GetFirstChild(parent, cookie); item.IsOk(); item = m_tree->GetNextChild(parent, cookie)) {
                visit(item);
            }
        };
        visit(top());
#endif
        return result;
    }

    [[nodiscard]] auto documents() const -> DocumentManager& { return m_ctx->getDocumentManager(); }

    /// Have the folder "src/net" watched, for an open file and for an include of
    /// "main.bas", which is open too.
    void watchSubfolder() {
        m_ctx->getConfigManager().config()["editor"]["autoReload"] = true;
        documents().refreshAutoReload();
        write("src/net/util.bi", "Sub first()\nEnd Sub\n");
        write("main.bas", "#include \"src/net/util.bi\"\n");
        auto& workspace = m_ctx->getWorkspaceManager();
        const auto* main = workspace.openFile(m_root / "main.bas");
        ASSERT_NE(main, nullptr);
        ASSERT_NE(workspace.openFile(m_root / "src" / "net" / "socket.bas"), nullptr);
        ASSERT_TRUE(pumpUntil([&] { return !main->getImportedTables().empty(); }));
        pump(50); // the list of includes to watch comes right after the symbols
    }

    fs::path m_root;
    Project* m_project = nullptr;
    ProjectTreeView* m_tree = nullptr;
};

// --- new files and folders ---------------------------------------------------

TEST_F(ProjectTreeTests, NewSourceFileIsNamedInTheTreeAndOpened) {
    choose(item("src"), Action::AddSourceFile);
    auto* edit = m_tree->GetEditControl();
    ASSERT_NE(edit, nullptr);
    EXPECT_EQ(edit->GetValue(), "untitled.bas");
    EXPECT_EQ(edit->GetStringSelection(), "untitled"); // typing keeps the extension
    EXPECT_TRUE(m_tree->IsExpanded(item("src")));
    EXPECT_EQ(outline(), "lib src[net[socket.bas] untitled.bas util.bas] main.bas") << outline();
    EXPECT_FALSE(fs::exists(m_root / "src" / "untitled.bas"));

    enter("app"); // gets the extension
    EXPECT_EQ(outline(), "lib src[net[socket.bas] app.bas util.bas] main.bas") << outline();
    EXPECT_EQ(selected(), "app.bas");
    EXPECT_TRUE(fs::exists(m_root / "src" / "app.bas"));
    EXPECT_NE(read("demo.fbp").find("=app.bas\n"), std::string::npos);

    auto* doc = documents().getActive();
    ASSERT_NE(doc, nullptr);
    EXPECT_EQ(doc->getFilePath(), m_root / "src" / "app.bas");
    EXPECT_EQ(wxWindow::FindFocus(), doc->getEditor());
}

TEST_F(ProjectTreeTests, NewItemsCanKeepTheSuggestedName) {
    write("untitled.bi", "");
    choose(top(), Action::AddHeaderFile);
    press(WXK_RETURN);
    EXPECT_EQ(outline(), "lib src[net[socket.bas] util.bas] main.bas untitled2.bi") << outline();
    choose(item("lib"), Action::AddFolder);
    press(WXK_RETURN);
    EXPECT_EQ(outline(), "lib[New Folder] src[net[socket.bas] util.bas] main.bas untitled2.bi") << outline();
    EXPECT_TRUE(fs::is_directory(m_root / "lib" / "New Folder"));
}

TEST_F(ProjectTreeTests, EscapeRemovesTheNewItem) {
    const auto before = outline();
    for (const auto action : { Action::AddSourceFile, Action::AddHeaderFile, Action::AddFolder }) {
        choose(item("lib"), action);
        EXPECT_NE(outline(), before);
        press(WXK_ESCAPE);
        EXPECT_EQ(outline(), before) << outline();
        EXPECT_EQ(selected(), "lib");
    }
    EXPECT_TRUE(fs::is_empty(m_root / "lib"));
    EXPECT_EQ(documents().getActive(), nullptr);

    // So does an empty name.
    choose(item("lib"), Action::AddFolder);
    enter("");
    EXPECT_EQ(outline(), before) << outline();
}

TEST_F(ProjectTreeTests, NameThatIsTakenCanBeCorrected) {
    choose(item("src"), Action::AddSourceFile);
    {
        const DialogAnswer error(wxID_OK);
        enter("util.bas");
        EXPECT_EQ(error.count(), 1);
    }
    // Still being named, with what was typed.
    ASSERT_NE(m_tree->GetEditControl(), nullptr);
    EXPECT_EQ(m_tree->GetEditControl()->GetValue(), "util.bas");
    enter("util2.bas");
    EXPECT_EQ(outline(), "lib src[net[socket.bas] util.bas util2.bas] main.bas") << outline();
    EXPECT_EQ(read("src/util.bas"), "print 2\n");
}

TEST_F(ProjectTreeTests, ExistingFileIsAddedOnRequest) {
    write("lib/old.bas", "print 4\n");
    choose(item("lib"), Action::AddSourceFile);
    {
        const DialogAnswer yes(wxID_YES);
        enter("old.bas");
        EXPECT_EQ(yes.count(), 1);
    }
    EXPECT_EQ(outline(), "lib[old.bas] src[net[socket.bas] util.bas] main.bas") << outline();
    EXPECT_EQ(read("lib/old.bas"), "print 4\n");
    ASSERT_NE(documents().getActive(), nullptr);
    EXPECT_EQ(documents().getActive()->getEditor()->GetText(), "print 4\n");
}

// --- rename --------------------------------------------------------------------

TEST_F(ProjectTreeTests, ProjectIsRenamedInTheTree) {
    choose(top(), Action::Rename);
    enter("My Game");
    EXPECT_EQ(m_project->getName(), "My Game");
    EXPECT_EQ(m_tree->GetItemText(top()), "My Game");
    EXPECT_NE(read("demo.fbp").find("name=My Game\n"), std::string::npos);

    choose(top(), Action::Rename);
    enter("  ");
    EXPECT_EQ(m_tree->GetItemText(top()), "My Game");
}

TEST_F(ProjectTreeTests, OpenFilesFollowTheirRenamedFolder) {
    auto* doc = m_ctx->getWorkspaceManager().openFile(m_root / "src" / "net" / "socket.bas");
    ASSERT_NE(doc, nullptr);
    m_tree->Expand(item("src"));
    m_tree->Expand(item("src/net"));

    choose(item("src"), Action::Rename);
    enter("source");
    EXPECT_EQ(outline(), "lib source[net[socket.bas] util.bas] main.bas") << outline();
    EXPECT_TRUE(m_tree->IsExpanded(item("source")));
    EXPECT_TRUE(m_tree->IsExpanded(item("source/net")));
    EXPECT_EQ(doc->getFilePath(), m_root / "source" / "net" / "socket.bas");
    EXPECT_TRUE(fs::exists(doc->getFilePath()));

    choose(item("source/net/socket.bas"), Action::Rename);
    EXPECT_EQ(m_tree->GetEditControl()->GetStringSelection(), "socket");
    enter("tcp.bas");
    EXPECT_EQ(doc->getFilePath(), m_root / "source" / "net" / "tcp.bas");
    EXPECT_EQ(doc->getTitle(), "tcp.bas");
}

TEST_F(ProjectTreeTests, RefusedRenameShowsTheOldName) {
    const auto before = outline();
    const DialogAnswer no(wxID_NO);
    for (const auto* name : { "src", "a/b.bas", "main.txt" }) { // taken, invalid, other type
        choose(item("main.bas"), Action::Rename);
        enter(name);
        EXPECT_EQ(outline(), before) << outline();
    }
    EXPECT_EQ(no.count(), 3);
    choose(item("main.bas"), Action::Rename);
    press(WXK_ESCAPE);
    EXPECT_EQ(outline(), before) << outline();
    EXPECT_TRUE(fs::exists(m_root / "main.bas"));
}

TEST_F(ProjectTreeTests, KeysActOnTheSelectedItem) {
    // True when the tree takes the key, so that it isn't used as the shortcut
    // of a menu command, which F2 is too.
    const auto takes = [&](const int key) {
        wxKeyEvent event(wxEVT_CHAR_HOOK);
        event.m_keyCode = key;
        const bool taken = m_tree->ProcessWindowEvent(event);
        pump(20);
        return taken;
    };
    const DialogAnswer cancel(wxID_CANCEL);
    m_tree->SelectItem(item("src"));
    EXPECT_FALSE(takes(WXK_F3));
    EXPECT_TRUE(takes(WXK_F2));
    ASSERT_NE(m_tree->GetEditControl(), nullptr);
    EXPECT_EQ(m_tree->GetEditControl()->GetValue(), "src");

    // While a name is edited, Delete is for its text.
    EXPECT_FALSE(takes(WXK_DELETE));
    EXPECT_EQ(cancel.count(), 0);
    press(WXK_ESCAPE);
    EXPECT_TRUE(takes(WXK_DELETE));
    EXPECT_EQ(cancel.count(), 1);

    m_tree->SelectItem(top()); // the project itself can't be removed
    EXPECT_FALSE(takes(WXK_DELETE));
    EXPECT_EQ(cancel.count(), 1);
}

// --- drag and drop ---------------------------------------------------------------

TEST_F(ProjectTreeTests, FoldersStayOpenAfterADrop) {
    auto* doc = m_ctx->getWorkspaceManager().openFile(m_root / "main.bas");
    m_tree->Expand(item("src"));
    m_tree->Expand(item("src/net"));

    drag(item("main.bas"), item("lib")); // closed and empty
    EXPECT_EQ(outline(), "lib[main.bas] src[net[socket.bas] util.bas]") << outline();
    EXPECT_TRUE(m_tree->IsExpanded(item("lib")));
    EXPECT_EQ(selected(), "main.bas");
    EXPECT_EQ(doc->getFilePath(), m_root / "lib" / "main.bas");

    drag(item("lib/main.bas"), item("src/util.bas")); // into the folder of the file
    EXPECT_EQ(outline(), "lib src[net[socket.bas] main.bas util.bas]") << outline();
    EXPECT_TRUE(m_tree->IsExpanded(item("src")));

    drag(item("src/net"), item("lib")); // a folder keeps its own state
    EXPECT_EQ(outline(), "lib[net[socket.bas]] src[main.bas util.bas]") << outline();
    EXPECT_TRUE(m_tree->IsExpanded(item("lib")));
    EXPECT_TRUE(m_tree->IsExpanded(item("lib/net")));
    EXPECT_TRUE(m_tree->IsExpanded(item("src")));
    EXPECT_TRUE(fs::exists(m_root / "lib" / "net" / "socket.bas"));
}

#ifdef __WXMSW__
TEST_F(ProjectTreeTests, OnlyTheFolderThatReceivesTheItemIsMarked) {
    m_tree->Expand(item("src"));
    m_tree->Expand(item("src/net"));
    const auto before = outline();
    const auto over = [&](const wxPoint& position) {
        sendMouse(wxEVT_MOTION, position);
        return marked();
    };
    beginDrag(item("src/util.bas"));
    EXPECT_TRUE(m_tree->HasCapture());
    EXPECT_EQ(marked(), "");
    EXPECT_FALSE(m_tree->GetSelection().IsOk()); // would look like a target
    EXPECT_EQ(over(positionOf(item("lib"))), "lib");
    EXPECT_EQ(over(positionOf(item("src/net/socket.bas"))), "net"); // the folder of the file
    EXPECT_EQ(over(positionOf(item("main.bas"))), "Demo");
    EXPECT_EQ(over({ 5, m_tree->GetClientSize().y - 5 }), "Demo"); // below the last item
    EXPECT_EQ(over(positionOf(item("src"))), "");                  // is there already
    EXPECT_EQ(over({ -50, 5 }), "");                               // outside of the tree
    sendMouse(wxEVT_LEFT_UP, { -50, 5 });
    EXPECT_FALSE(m_tree->HasCapture());

    beginDrag(item("src")); // not into itself
    EXPECT_EQ(over(positionOf(item("src/net"))), "");
    EXPECT_EQ(over(positionOf(item("lib"))), "lib");
    ::PostMessage(m_tree->GetHWND(), WM_KEYDOWN, VK_ESCAPE, 0);
    pump(50);
    EXPECT_EQ(marked(), "");
    EXPECT_EQ(selected(), "src");
    EXPECT_FALSE(m_tree->HasCapture());
    sendMouse(wxEVT_LEFT_UP, positionOf(item("lib")));
    EXPECT_EQ(outline(), before) << outline();
}
#endif

TEST_F(ProjectTreeTests, FolderOpensWhenTheMouseRestsOnItWhileDragging) {
    beginDrag(item("main.bas"));
    sendMouse(wxEVT_MOTION, positionOf(item("src")));
    EXPECT_FALSE(m_tree->IsExpanded(item("src")));
    EXPECT_TRUE(pumpUntil([&] { return m_tree->IsExpanded(item("src")); }, 2000));
    sendMouse(wxEVT_LEFT_UP, positionOf(item("src/net")));
    EXPECT_EQ(outline(), "lib src[net[main.bas socket.bas] util.bas]") << outline();
}

TEST_F(ProjectTreeTests, TreeScrollsWhenTheMouseIsAtItsEdgeWhileDragging) {
    for (int index = 0; index < 60; index++) {
        ASSERT_TRUE(m_project->addFile(nullptr, wxString::Format("file%02d.bas", index)).has_value());
    }
    const auto root = top();
    m_tree->ScrollTo(root);
    ASSERT_TRUE(m_tree->IsVisible(root));
    beginDrag(item("lib"));
    sendMouse(wxEVT_MOTION, { 60, m_tree->GetClientSize().y - 2 });
    EXPECT_TRUE(pumpUntil([&] { return !m_tree->IsVisible(root); }, 2000));
    sendMouse(wxEVT_MOTION, { 60, 2 });
    EXPECT_TRUE(pumpUntil([&] { return m_tree->IsVisible(root); }, 2000));
    sendMouse(wxEVT_LEFT_UP, { -50, 2 });
    EXPECT_TRUE(fs::exists(m_root / "lib"));
}

// --- other changes of the project ------------------------------------------------

TEST_F(ProjectTreeTests, RemovingAFileKeepsTheRestAsItWas) {
    m_tree->Expand(item("src"));
    m_tree->Expand(item("src/net"));
    m_ctx->getWorkspaceManager().openFile(m_root / "src" / "util.bas");
    const DialogAnswer fromProject(wxID_YES);
    choose(item("src/util.bas"), Action::Remove);
    EXPECT_EQ(outline(), "lib src[net[socket.bas]] main.bas") << outline();
    EXPECT_TRUE(m_tree->IsExpanded(item("src/net")));
    EXPECT_EQ(documents().getCount(), 0U);
    EXPECT_TRUE(fs::exists(m_root / "src" / "util.bas"));
}

TEST_F(ProjectTreeTests, RemovingAFolderClosesTheTabsOfItsFiles) {
    write("src/notes.txt", "x"); // not in the project
    for (const char* name : { "main.bas", "src/net/socket.bas", "src/util.bas", "src/notes.txt" }) {
        ASSERT_NE(m_ctx->getWorkspaceManager().openFile(m_root / name), nullptr);
    }
    const auto tabs = documents().documentsInTabOrder();
    tabs[2]->getEditor()->SetText("changed");
    {
        const DialogAnswer cancelLater(wxID_YES, wxID_CANCEL);
        choose(item("src"), Action::Remove);
        EXPECT_EQ(cancelLater.count(), 2);
        EXPECT_TRUE(cancelLater.text().Contains("util.bas")) << cancelLater.text();
    }
    EXPECT_EQ(documents().documentsInTabOrder(), tabs);
    EXPECT_EQ(outline(), "lib src[net[socket.bas] util.bas] main.bas") << outline();

    const DialogAnswer discard(wxID_YES, wxID_NO);
    choose(item("src"), Action::Remove);
    EXPECT_EQ(discard.count(), 2);
    EXPECT_EQ(documents().documentsInTabOrder(), (std::vector { tabs[0], tabs[3] }));
    EXPECT_EQ(outline(), "lib main.bas") << outline();
    EXPECT_EQ(read("src/util.bas"), "print 2\n");
}

TEST_F(ProjectTreeTests, RenameAndDeleteInTheFileBrowserReachTheProject) {
    auto& workspace = m_ctx->getWorkspaceManager();
    ASSERT_TRUE(workspace.renamePath(m_root / "src", "source"));
    EXPECT_EQ(outline(), "lib source[net[socket.bas] util.bas] main.bas") << outline();
    EXPECT_TRUE(FileActions(*m_ctx, m_tree).remove(toWxString(m_root / "source" / "net")));
    EXPECT_EQ(outline(), "lib source[util.bas] main.bas") << outline();
    EXPECT_EQ(read("demo.fbp").find("socket.bas"), std::string::npos);
}

TEST_F(ProjectTreeTests, DeletingAFolderSaysWhatElseIsDeleted) {
    const auto question = [&] {
        const DialogAnswer cancel(wxID_CANCEL);
        choose(item("src"), Action::Remove);
        return cancel.text();
    };
    EXPECT_TRUE(question().Contains("everything in it")) << question();
    EXPECT_FALSE(question().Contains("not in the project")) << question();
    write("src/net/notes.txt", "x");
    write("src/data.bin", "x");
    EXPECT_TRUE(question().Contains("not in the project: 2")) << question();
    EXPECT_TRUE(fs::exists(m_root / "src" / "net" / "notes.txt"));
    EXPECT_EQ(outline(), "lib src[net[socket.bas] util.bas] main.bas") << outline();
}

TEST_F(ProjectTreeTests, DeletedFolderGoesToTheTrashWithoutAskingToSave) {
    watchSubfolder();
    auto* main = documents().findByPath(m_root / "main.bas");
    auto* socket = documents().findByPath(m_root / "src" / "net" / "socket.bas");
    ASSERT_TRUE(main != nullptr && socket != nullptr);
    socket->getEditor()->SetText("changed");
    ASSERT_TRUE(socket->isModified());

    const DialogAnswer andDelete(wxID_NO);
    choose(item("src"), Action::Remove);
    EXPECT_EQ(andDelete.count(), 1) << andDelete.text();
    EXPECT_EQ(outline(), "lib main.bas") << outline();
    EXPECT_EQ(documents().getCount(), 1U);
    EXPECT_FALSE(fs::exists(m_root / "src"));
    EXPECT_TRUE(fs::exists(trashDir / "src" / "net" / "util.bi"));
    EXPECT_EQ(read("demo.fbp").find("socket.bas"), std::string::npos);

    // The rest is still watched. The folder of the include is not, which must not
    // matter once the include is no longer used.
    write("main.bas", "' from outside\n");
    EXPECT_TRUE(pumpUntil([&] { return main->getEditor()->GetText().Contains("from outside"); }));
    EXPECT_TRUE(pumpUntil([&] { return main->getImportedTables().empty(); }));
    pump(50);
}

TEST_F(ProjectTreeTests, DeletingPermanentlyNeedsAnotherYes) {
    trashDir.clear();
    auto* doc = m_ctx->getWorkspaceManager().openFile(m_root / "src" / "util.bas");
    ASSERT_NE(doc, nullptr);
    doc->getEditor()->SetText("changed");
    {
        const DialogAnswer refuse(wxID_NO, wxID_NO); // delete, but not permanently
        choose(item("src"), Action::Remove);
        EXPECT_EQ(refuse.count(), 2);
        EXPECT_TRUE(refuse.text().Contains("cannot be undone")) << refuse.text();
    }
    EXPECT_TRUE(fs::exists(m_root / "src" / "util.bas"));
    EXPECT_EQ(outline(), "lib src[net[socket.bas] util.bas] main.bas") << outline();
    EXPECT_TRUE(doc->hasView() && doc->isModified());

    const DialogAnswer agree(wxID_NO, wxID_YES);
    choose(item("src"), Action::Remove);
    EXPECT_EQ(agree.count(), 2);
    EXPECT_FALSE(fs::exists(m_root / "src"));
    EXPECT_EQ(outline(), "lib main.bas") << outline();
    EXPECT_EQ(documents().getCount(), 0U);
}

TEST_F(ProjectTreeTests, MissingFileIsRemovedWithoutMoreQuestions) {
    trashDir.clear();
    fs::remove(m_root / "src" / "util.bas");
    const DialogAnswer andDelete(wxID_NO);
    choose(item("src/util.bas"), Action::Remove);
    EXPECT_EQ(andDelete.count(), 1) << andDelete.text();
    EXPECT_EQ(outline(), "lib src[net[socket.bas]] main.bas") << outline();
}

TEST_F(ProjectTreeTests, RenamedProjectFileIsFollowed) {
    ASSERT_TRUE(m_ctx->getWorkspaceManager().renamePath(m_root / "demo.fbp", "game.fbp"));
    ASSERT_TRUE(m_project->addFile(nullptr, "later.bas").has_value());
    EXPECT_NE(read("game.fbp").find("=later.bas"), std::string::npos);
    EXPECT_FALSE(fs::exists(m_root / "demo.fbp"));
}

TEST_F(ProjectTreeTests, RenamedProjectFolderIsFollowed) {
    auto& workspace = m_ctx->getWorkspaceManager();
    auto* doc = workspace.openFile(m_root / "src" / "util.bas");
    ASSERT_NE(doc, nullptr);
    pump(700); // the session is saved, below the folder too

    ASSERT_TRUE(workspace.renamePath(m_root, "moved"));
    m_root = m_dir / "moved";
    EXPECT_EQ(doc->getFilePath(), m_root / "src" / "util.bas");
    doc->getEditor()->AppendText("print 4\n");
    EXPECT_TRUE(documents().saveFile(*doc));
    EXPECT_NE(read("src/util.bas").find("print 4"), std::string::npos);
    EXPECT_TRUE(m_project->addFile(nullptr, "later.bas").has_value());
    EXPECT_NE(read("demo.fbp").find("=later.bas"), std::string::npos);
    EXPECT_EQ(outline(), "lib src[net[socket.bas] util.bas] later.bas main.bas") << outline();
    workspace.saveProjectSession();
    EXPECT_NE(read(".fbide/session.ini").find("open=e8Tz3kP"), std::string::npos);
    EXPECT_FALSE(fs::exists(m_dir / "demo"));
}

TEST_F(ProjectTreeTests, FolderIsRenamedAndMovedWhileItsSubfolderIsWatched) {
    watchSubfolder();
    const auto* socket = documents().findByPath(m_root / "src" / "net" / "socket.bas");
    ASSERT_NE(socket, nullptr);
    const auto reloads = [&](const char* name, const char* text) {
        EXPECT_EQ(socket->getFilePath(), m_root / name);
        write(name, text); // by another program
        return pumpUntil([&] { return socket->getEditor()->GetText() == text; });
    };

    ASSERT_TRUE(m_ctx->getWorkspaceManager().renamePath(m_root / "src", "source"));
    EXPECT_EQ(outline(), "lib source[net[socket.bas] util.bas] main.bas") << outline();
    EXPECT_FALSE(fs::exists(m_root / "src"));
    EXPECT_TRUE(reloads("source/net/socket.bas", "' renamed"));

    const DialogAnswer error(wxID_OK);
    drag(item("source"), item("lib"));
    EXPECT_EQ(error.count(), 0) << error.text();
    EXPECT_EQ(outline(), "lib[source[net[socket.bas] util.bas]] main.bas") << outline();
    EXPECT_TRUE(reloads("lib/source/net/socket.bas", "' moved"));
}

TEST_F(ProjectTreeTests, FailedRenameKeepsWatching) {
    watchSubfolder();
    const auto* socket = documents().findByPath(m_root / "src" / "net" / "socket.bas");
    ASSERT_NE(socket, nullptr);
    EXPECT_FALSE(m_ctx->getWorkspaceManager().renamePath(m_root / "src", "lib")); // is taken
    write("src/net/socket.bas", "' from outside");
    EXPECT_TRUE(pumpUntil([&] { return socket->getEditor()->GetText() == "' from outside"; }));
}

TEST_F(ProjectTreeTests, UsesTheIconsOfTheFileBrowser) {
    EXPECT_EQ(m_tree->GetImageList(), FileIcons::images());
    EXPECT_EQ(m_tree->GetItemImage(item("src")), FileIcons::folder());
    EXPECT_EQ(m_tree->GetItemImage(item("src"), wxTreeItemIcon_Expanded), FileIcons::folder(true));
    EXPECT_EQ(m_tree->GetItemImage(item("main.bas")), FileIcons::file("x.bas"));
    EXPECT_EQ(m_tree->GetItemImage(top()), FileIcons::file("x.fbp"));
}

// --- auto save -------------------------------------------------------------------

TEST_F(ProjectTreeTests, SessionIsSavedWhileTheProjectIsOpen) {
    m_ctx->getWorkspaceManager().openFile(m_root / "main.bas");
    m_tree->Expand(item("src"));
    m_tree->SelectItem(item("src"));
    ASSERT_TRUE(pumpUntil([&] { return fs::exists(m_root / ".fbide" / "session.ini"); }));

    const auto saved = Project::loadFrom(m_root / "demo.fbp", m_ctx->getCompilerManager().catalog(), m_ctx->getConfigManager());
    ASSERT_TRUE(saved.has_value());
    const auto* session = (*saved)->session();
    using Id = Project::Node::Id;
    EXPECT_EQ(session->openDocuments(), std::vector { Id { wxString { "d4Rb9nW" } } });
    EXPECT_EQ(session->expandedFolders(), std::vector { Id { wxString { "aZ3kP9q" } } });
    EXPECT_EQ(session->selectedNode(), Id { wxString { "aZ3kP9q" } });
}

TEST_F(ProjectTreeTests, EncodingIsSavedWithTheFile) {
    auto* doc = m_ctx->getWorkspaceManager().openFile(m_root / "main.bas");
    doc->setEncoding(TextEncoding::UTF16_LE);
    ASSERT_TRUE(documents().saveFile(*doc));
    EXPECT_NE(read("demo.fbp").find("[options/d4Rb9nW]\nencoding=UTF-16-LE\n"), std::string::npos);
}

TEST_F(ProjectTreeTests, FailedSaveIsReportedOnce) {
    auto& workspace = m_ctx->getWorkspaceManager();
    fs::permissions(m_root / "demo.fbp", fs::perms::owner_write | fs::perms::group_write | fs::perms::others_write, fs::perm_options::remove);
    if (wxFileName::IsFileWritable(toWxString(m_root / "demo.fbp"))) {
        GTEST_SKIP() << "This user can write to protected files";
    }
    const DialogAnswer ok(wxID_OK);
    ASSERT_TRUE(m_project->addFile(nullptr, "one.bas").has_value());
    EXPECT_TRUE(pumpUntil([&] { return ok.count() == 1; }));
    workspace.openFile(m_root / "main.bas"); // tries again
    pump(700);
    EXPECT_EQ(ok.count(), 1);
    ASSERT_TRUE(m_project->addFile(nullptr, "two.bas").has_value()); // another change
    EXPECT_TRUE(pumpUntil([&] { return ok.count() == 2; }));

    fs::permissions(m_root / "demo.fbp", fs::perms::owner_write, fs::perm_options::add);
    EXPECT_TRUE(workspace.saveProjectSession());
    EXPECT_NE(read("demo.fbp").find("=one.bas"), std::string::npos);
    EXPECT_NE(read("demo.fbp").find("=two.bas"), std::string::npos);
    EXPECT_EQ(ok.count(), 2);
}

TEST_F(ProjectTreeTests, ProjectChangedOutsideCanBeLoaded) {
    auto& workspace = m_ctx->getWorkspaceManager();
    workspace.openFile(m_root / "main.bas");
    write("demo.fbp", "format=1\nname=Demo\n[files]\nd4Rb9nW=main.bas\nk9Wq2Nd=pulled.bas\n");
    const auto pulled = read("demo.fbp");
    ASSERT_TRUE(m_project->addFile(nullptr, "mine.bas").has_value());
    EXPECT_EQ(read("demo.fbp"), pulled);

    const DialogAnswer load(wxID_NO);
    EXPECT_TRUE(pumpUntil([&] { return workspace.getProject()->findByPath(m_root / "pulled.bas") != nullptr; }));
    EXPECT_EQ(load.count(), 1);
    EXPECT_EQ(workspace.getProject()->findByPath(m_root / "mine.bas"), nullptr);
    EXPECT_TRUE(fs::exists(m_root / "mine.bas"));
    ASSERT_NE(documents().getActive(), nullptr); // the tab is back
    EXPECT_EQ(documents().getActive()->getFilePath(), m_root / "main.bas");
    pump(700);
    EXPECT_EQ(load.count(), 1);
}

TEST_F(ProjectTreeTests, ProjectChangedOutsideCanBeOverwritten) {
    write("demo.fbp", "format=1\nname=Demo\n[files]\nk9Wq2Nd=pulled.bas\n");
    const DialogAnswer overwrite(wxID_YES);
    ASSERT_TRUE(m_project->addFile(nullptr, "mine.bas").has_value());
    EXPECT_TRUE(pumpUntil([&] { return read("demo.fbp").find("=mine.bas") != std::string::npos; }));
    EXPECT_EQ(overwrite.count(), 1);
    EXPECT_EQ(m_ctx->getWorkspaceManager().getProject(), m_project);
    EXPECT_EQ(read("demo.fbp").find("pulled.bas"), std::string::npos);
}

TEST_F(ProjectTreeTests, ClosingKeepsAProjectChangedOutside) {
    write("demo.fbp", "format=1\nname=Demo\n[files]\nk9Wq2Nd=pulled.bas\n");
    const auto pulled = read("demo.fbp");
    const DialogAnswer load(wxID_NO);
    ASSERT_TRUE(m_project->addFile(nullptr, "mine.bas").has_value());
    EXPECT_TRUE(m_ctx->getWorkspaceManager().closeProject());
    EXPECT_EQ(load.count(), 1);
    EXPECT_EQ(read("demo.fbp"), pulled);
    EXPECT_EQ(m_ctx->getWorkspaceManager().getProject(), nullptr);
}

TEST_F(ProjectTreeTests, BrokenProjectFileIsNotLoadedFromDisk) {
    auto& workspace = m_ctx->getWorkspaceManager();
    workspace.openFile(m_root / "main.bas");
    write("demo.fbp", "format=1\nname=Demo\n[files]\n<<<<<<< HEAD\nd4Rb9nW=main.bas\n=======\n>>>>>>> other\n");
    const auto conflict = read("demo.fbp");
    ASSERT_TRUE(m_project->addFile(nullptr, "mine.bas").has_value());

    const DialogAnswer load(wxID_NO, wxID_OK); // load from disk, then the error
    EXPECT_TRUE(pumpUntil([&] { return load.count() == 2; }));
    pump(700);
    EXPECT_EQ(load.count(), 2);
    EXPECT_EQ(workspace.getProject(), m_project);
    EXPECT_NE(m_project->findByPath(m_root / "mine.bas"), nullptr);
    EXPECT_EQ(documents().getCount(), 1U);
    EXPECT_EQ(read("demo.fbp"), conflict);
}

// --- closing and switching ---------------------------------------------------

TEST_F(ProjectTreeTests, CancelledCloseKeepsEveryTab) {
    auto& workspace = m_ctx->getWorkspaceManager();
    for (const char* name : { "main.bas", "src/util.bas", "src/net/socket.bas" }) {
        workspace.openFile(m_root / name)->getEditor()->SetText("changed");
    }
    {
        const DialogAnswer cancelLater(wxID_YES, wxID_CANCEL);
        EXPECT_FALSE(workspace.closeProject());
        EXPECT_EQ(cancelLater.count(), 2);
        EXPECT_TRUE(cancelLater.text().Contains("util.bas")) << cancelLater.text();
    }
    EXPECT_EQ(workspace.getProject(), m_project);
    EXPECT_EQ(documents().getCount(), 3U);
    EXPECT_EQ(documents().getModifiedCount(), 3U);
    EXPECT_EQ(read("main.bas"), "print 1\n"); // not saved either
    workspace.saveProjectSession();
    EXPECT_NE(read(".fbide/session.ini").find("open=d4Rb9nW,e8Tz3kP,f2Yh7Qm"), std::string::npos) << read(".fbide/session.ini");

    const DialogAnswer saveFirst(wxID_YES, wxID_NO);
    EXPECT_TRUE(workspace.closeProject());
    EXPECT_EQ(saveFirst.count(), 3);
    EXPECT_EQ(documents().getCount(), 0U);
    EXPECT_EQ(read("main.bas"), "changed");
    EXPECT_EQ(read("src/util.bas"), "print 2\n");
    EXPECT_NE(read(".fbide/session.ini").find("open=d4Rb9nW,e8Tz3kP,f2Yh7Qm"), std::string::npos);
}

TEST_F(ProjectTreeTests, CancelledCloseAllKeepsEveryTab) {
    auto& workspace = m_ctx->getWorkspaceManager();
    std::ofstream(m_dir / "alone.bas") << "print 4\n";
    for (const auto& path : { m_root / "main.bas", m_dir / "alone.bas", m_root / "src" / "util.bas" }) {
        workspace.openFile(path)->getEditor()->SetText("changed");
    }
    const auto tabs = documents().documentsInTabOrder();
    {
        const DialogAnswer cancelLater(wxID_YES, wxID_CANCEL);
        EXPECT_FALSE(documents().closeAllFiles());
        EXPECT_EQ(cancelLater.count(), 2);
        EXPECT_TRUE(cancelLater.text().Contains("alone.bas")) << cancelLater.text();
    }
    {
        const DialogAnswer cancelLater(wxID_NO, wxID_CANCEL);
        EXPECT_FALSE(documents().closeOtherFiles(*tabs[1]));
        EXPECT_EQ(cancelLater.count(), 2);
    }
    EXPECT_EQ(documents().documentsInTabOrder(), tabs);
    EXPECT_EQ(documents().getModifiedCount(), 3U);
    EXPECT_EQ(read("main.bas"), "print 1\n"); // not saved either

    const DialogAnswer saveFirst(wxID_YES, wxID_NO);
    EXPECT_TRUE(documents().closeOtherFiles(*tabs[1]));
    EXPECT_EQ(saveFirst.count(), 2);
    EXPECT_EQ(documents().documentsInTabOrder(), std::vector { tabs[1] });
    EXPECT_TRUE(tabs[1]->isModified());
    EXPECT_EQ(read("main.bas"), "changed");
    EXPECT_EQ(read("src/util.bas"), "print 2\n");
    EXPECT_TRUE(documents().closeAllFiles());
    EXPECT_EQ(documents().getCount(), 0U);
}

TEST_F(ProjectTreeTests, CloseAllCanSaveANewFileOverAnotherTab) {
    std::ofstream(m_root / "alone.bas") << "print 4\n";
    for (const char* name : { "alone.bas", "main.bas" }) { // standalone, and in the project
        documents().newFile().getEditor()->SetText("new");
        m_ctx->getWorkspaceManager().openFile(m_root / name)->getEditor()->SetText("changed");

        const ChooseFile other(m_root / name);
        EXPECT_TRUE(documents().closeAllFiles());
        EXPECT_EQ(documents().getCount(), 0U);
        EXPECT_EQ(read(name), "new");
    }
}

TEST_F(ProjectTreeTests, SaveAllCanSaveANewFileOverAnotherTab) {
    std::ofstream(m_root / "alone.bas") << "print 4\n";
    for (const char* name : { "alone.bas", "main.bas" }) { // standalone, and in the project
        auto& created = documents().newFile();
        created.getEditor()->SetText("new");
        m_ctx->getWorkspaceManager().openFile(m_root / name)->getEditor()->SetText("changed");

        const ChooseFile other(m_root / name);
        EXPECT_TRUE(documents().saveAllFiles());
        EXPECT_EQ(documents().documentsInTabOrder(), std::vector { &created });
        EXPECT_FALSE(created.isModified());
        EXPECT_EQ(read(name), "new");
        EXPECT_TRUE(documents().closeAllFiles());
    }
}

TEST_F(ProjectTreeTests, FailedSwitchKeepsTheOpenProject) {
    auto& workspace = m_ctx->getWorkspaceManager();
    workspace.openFile(m_root / "main.bas")->getEditor()->SetText("changed");
    const auto isUnchanged = [&] {
        return workspace.getProject() == m_project && documents().getModifiedCount() == 1 && outline() == "lib src[net[socket.bas] util.bas] main.bas";
    };
    fs::create_directories(m_dir / "other");
    std::ofstream(m_dir / "other" / "broken.fbp") << "nothing useful\n";
    std::ofstream(m_dir / "other" / "good.fbp") << "format=1\nname=Other\n";
    {
        const DialogAnswer closeCurrent(wxID_YES, wxID_OK);
        EXPECT_EQ(workspace.loadProject(m_dir / "other" / "broken.fbp"), nullptr);
        EXPECT_EQ(closeCurrent.count(), 2) << closeCurrent.text(); // no question about unsaved files
    }
    EXPECT_TRUE(isUnchanged());
    {
        const DialogAnswer cancelSave(wxID_YES, wxID_CANCEL);
        EXPECT_EQ(workspace.loadProject(m_dir / "other" / "good.fbp"), nullptr);
        EXPECT_EQ(cancelSave.count(), 2);
    }
    EXPECT_TRUE(isUnchanged());

    const DialogAnswer yes(wxID_YES);
    const auto* other = workspace.loadProject(m_dir / "other" / "good.fbp");
    ASSERT_NE(other, nullptr);
    EXPECT_EQ(yes.count(), 2);
    EXPECT_EQ(workspace.getProject(), other);
    EXPECT_EQ(documents().getCount(), 0U);
    EXPECT_EQ(read("main.bas"), "changed");
}

TEST_F(ProjectTreeTests, NewProjectReplacesTheOpenOneOnceItIsWritten) {
    auto& workspace = m_ctx->getWorkspaceManager();
    workspace.openFile(m_root / "main.bas");
    {
        const ChooseFile unwritable(m_root / "missing" / "new.fbp");
        EXPECT_EQ(workspace.newProject(), nullptr);
    }
    EXPECT_EQ(workspace.getProject(), m_project);
    EXPECT_EQ(documents().getCount(), 1U);

    const ChooseFile same(m_root / "demo.fbp"); // replaces the open project
    const auto* created = workspace.newProject();
    ASSERT_NE(created, nullptr);
    EXPECT_EQ(workspace.getProject(), created);
    EXPECT_TRUE(created->getRoot()->getFolder()->children.empty());
    EXPECT_EQ(read("demo.fbp").find("main.bas"), std::string::npos);
    EXPECT_TRUE(fs::exists(m_root / "main.bas"));
    EXPECT_EQ(documents().getCount(), 0U);
}

TEST_F(ProjectTreeTests, NewProjectHasItsOwnSession) {
    auto& workspace = m_ctx->getWorkspaceManager();
    workspace.openFile(m_root / "main.bas");
    {
        const ChooseFile beside(m_root / "my game.fbp");
        m_project = workspace.newProject();
    }
    ASSERT_NE(m_project, nullptr);
    EXPECT_EQ(m_project->getSessionPath(), m_root / ".fbide" / "my game" / "session.ini");
    EXPECT_NE(read("my game.fbp").find("session=.fbide/my game/session.ini\n"), std::string::npos);
    ASSERT_TRUE(m_project->addExisting(m_root / "src" / "util.bas").has_value());
    workspace.openFile(m_root / "src" / "util.bas");

    // Each project gets its own tabs back.
    const DialogAnswer yes(wxID_YES);
    for (const auto& [project, file] : { std::pair { "demo.fbp", "main.bas" }, { "my game.fbp", "util.bas" } }) {
        ASSERT_NE(workspace.loadProject(m_root / project), nullptr);
        ASSERT_EQ(documents().getCount(), 1U) << project;
        EXPECT_EQ(documents().getActive()->getFilePath().filename(), file);
    }
}

TEST_F(ProjectTreeTests, UnfoldedCodeStaysUnfolded) {
    auto& workspace = m_ctx->getWorkspaceManager();
    m_ctx->getConfigManager().config()["editor"]["folderMargin"] = true;
    write("main.bas", "Sub first()\n    print 1\nEnd Sub\n");
    auto* editor = workspace.openFile(m_root / "main.bas")->getEditor();
    editor->Colourise(0, -1);
    editor->FoldLine(0, wxSTC_FOLDACTION_CONTRACT);
    workspace.saveProjectSession();
    EXPECT_NE(read(".fbide/session.ini").find("folds=0"), std::string::npos) << read(".fbide/session.ini");

    editor->FoldLine(0, wxSTC_FOLDACTION_EXPAND);
    workspace.saveProjectSession();
    EXPECT_EQ(read(".fbide/session.ini").find("folds="), std::string::npos);
}

TEST_F(ProjectTreeTests, ProjectOpenedThroughALinkIsTheSame) {
    const auto link = m_dir / "link";
#ifdef __WXMSW__ // symbolic links need special rights, junctions don't
    wxExecute("cmd /c mklink /J \"" + toWxString(link) + "\" \"" + toWxString(m_root) + "\"", wxEXEC_SYNC | wxEXEC_HIDE_CONSOLE);
#else
    fs::create_directory_symlink(m_root, link);
#endif
    ASSERT_TRUE(fs::exists(link / "demo.fbp"));
    auto& workspace = m_ctx->getWorkspaceManager();
    EXPECT_EQ(workspace.loadProject(link / "demo.fbp"), m_project); // open already
    ASSERT_TRUE(workspace.closeProject());
    m_project = workspace.loadProject(link / "demo.fbp");
    ASSERT_NE(m_project, nullptr);

    write("a.bas", "print 5\n");
    write("b.bas", "print 6\n");
    for (const auto& path : { m_root / "a.bas", link / "b.bas" }) {
        const auto node = m_project->addExisting(path);
        ASSERT_TRUE(node.has_value()) << path;
        EXPECT_EQ((*node)->path, m_root / path.filename());
    }
    const ChooseFile inside(m_root / "saved.bas");
    auto* doc = workspace.openFile(link / "main.bas");
    ASSERT_NE(doc, nullptr);
    EXPECT_EQ(doc->getProject(), m_project);
    EXPECT_TRUE(documents().saveFileAs(*doc));
    EXPECT_NE(m_project->findByPath(m_root / "saved.bas"), nullptr);
    fs::remove(link); // only the link
}

TEST_F(ProjectTreeTests, MissingFilesAndFoldersAreMarked) {
    const auto comeBack = [] { // the user was in another program
        wxActivateEvent event(wxEVT_ACTIVATE_APP, true);
        wxTheApp->ProcessEvent(event);
    };
    const auto isMarked = [&](const wxString& path) {
        const auto node = item(path);
        const bool folder = !path.Contains(".");
        const bool icon = m_tree->GetItemImage(node) == FileIcons::missing(folder);
        EXPECT_EQ(m_tree->GetItemTextColour(node).IsOk(), icon) << path;
        EXPECT_EQ(m_tree->GetItemImage(node, wxTreeItemIcon_Expanded) == FileIcons::missing(true), icon && folder) << path;
        return icon;
    };
    fs::remove(m_root / "main.bas");
    fs::rename(m_root / "src" / "net", m_dir / "net");
    comeBack();
    EXPECT_TRUE(isMarked("main.bas"));
    EXPECT_TRUE(isMarked("src/net"));
    EXPECT_TRUE(isMarked("src/net/socket.bas"));
    EXPECT_FALSE(isMarked("src"));
    EXPECT_FALSE(isMarked("src/util.bas"));

    fs::rename(m_dir / "net", m_root / "src" / "net");
    comeBack();
    EXPECT_FALSE(isMarked("src/net"));
    EXPECT_FALSE(isMarked("src/net/socket.bas"));
    ASSERT_TRUE(m_project->addFile(nullptr, "new.bas").has_value()); // any change checks too
    EXPECT_TRUE(isMarked("main.bas"));
    EXPECT_FALSE(isMarked("new.bas"));
}

TEST_F(ProjectTreeTests, OpeningAMissingFileSaysSo) {
    const auto doubleClick = [this](const wxString& path) {
        wxTreeEvent event(wxEVT_TREE_ITEM_ACTIVATED, m_tree, item(path));
        m_tree->ProcessWindowEvent(event);
    };
    const DialogAnswer ok(wxID_OK);
    fs::remove(m_root / "main.bas");
    doubleClick("main.bas");
    EXPECT_EQ(ok.count(), 1);
    EXPECT_TRUE(ok.text().Contains("main.bas")) << ok.text();
    EXPECT_EQ(m_tree->GetItemImage(item("main.bas")), FileIcons::missing(false));
    choose(item("main.bas"), FileActions::Open);
    EXPECT_EQ(ok.count(), 2);
    EXPECT_EQ(documents().getCount(), 0U);

    // An open document still has the text, and saving it brings the file back.
    doubleClick("src/util.bas");
    auto* util = documents().getActive();
    ASSERT_NE(util, nullptr);
    documents().newFile();
    fs::remove(m_root / "src" / "util.bas");
    doubleClick("src/util.bas");
    EXPECT_EQ(documents().getActive(), util);
    EXPECT_EQ(m_tree->GetItemImage(item("src/util.bas")), FileIcons::missing(false));
    util->setModified(true);
    EXPECT_TRUE(documents().saveFile(*util));
    pump(20);
    EXPECT_NE(m_tree->GetItemImage(item("src/util.bas")), FileIcons::missing(false));
    EXPECT_EQ(ok.count(), 2);
}

TEST_F(ProjectTreeTests, ChangedIncludeWithoutTabIsReadAgain) {
    write("util.bi", "Sub first()\nEnd Sub\n");
    write("main.bas", "#include \"util.bi\"\n");
    ASSERT_TRUE(m_project->addExisting(m_root / "util.bi").has_value());
    m_ctx->getConfigManager().config()["editor"]["autoReload"] = true;
    documents().refreshAutoReload();

    auto* doc = m_ctx->getWorkspaceManager().openFile(m_root / "main.bas");
    ASSERT_NE(doc, nullptr);
    const auto knows = [&](const char* name) {
        const auto table = doc->getSymbolTable();
        return table != nullptr && table->findDefinition(name, doc->getImportedTables()).has_value();
    };
    ASSERT_TRUE(pumpUntil([&] { return knows("first"); }));
    pump(50); // the list of includes to watch comes right after the symbols

    write("util.bi", "Sub secondOne()\nEnd Sub\n");
    wxActivateEvent event(wxEVT_ACTIVATE_APP, true); // looks for changes now
    wxTheApp->ProcessEvent(event);
    EXPECT_TRUE(pumpUntil([&] { return knows("secondOne"); }));
    EXPECT_FALSE(knows("first"));
}

// --- building ----------------------------------------------------------------

/// Looks at how the tree shows what is compiled, and starts builds.
class ProjectBuildTests : public ProjectTreeTests {
protected:
    /// 'b' for bold, 'g' for grey, 'r' for the red of missing files, or nothing.
    [[nodiscard]] auto look(const wxString& path) const -> std::string {
        const auto target = item(path);
        std::string result = m_tree->IsBold(target) ? "b" : "";
        if (const auto colour = m_tree->GetItemTextColour(target); colour == wxSystemSettings::GetColour(wxSYS_COLOUR_GRAYTEXT)) {
            result += "g";
        } else if (colour.IsOk()) {
            result += "r";
        }
        return result;
    }

    void setType(const BuildSettings::OutputType type) const {
        auto settings = m_project->getBuildSettings();
        settings.type = type;
        m_project->setBuildSettings(settings);
    }

    /// Which of Compile, Compile and Run, Run, Quick Run are enabled.
    [[nodiscard]] auto commands() const -> std::string {
        std::string result;
        for (const auto [id, name] : { std::pair { CommandId::Compile, 'c' }, { CommandId::CompileAndRun, 'b' }, { CommandId::Run, 'r' }, { CommandId::QuickRun, 'q' } }) {
            if (m_ctx->getCommandManager().find(+id)->enabled) {
                result += name;
            }
        }
        return result;
    }

    [[nodiscard]] auto compiler() const -> CompilerManager& { return m_ctx->getCompilerManager(); }

    /// Have this program play the compiler and the program that was built, see
    /// `compile` and `recordRun` in uimain.cpp.
    void useFakeCompiler(const wxString& flags = {}) const {
        const auto self = wxStandardPaths::Get().GetExecutablePath();
        auto& config = m_ctx->getConfigManager().config();
        config["compiler"]["path"] = self;
        config["compiler"]["compileCommand"] = R"("<$fbc>" "<$file>" )" + flags;
        config["compiler"]["runCommand"] = "\"" + self + "\" --record-run \"" + toWxString(m_dir / "run.txt") + "\" <$param>";
        compiler().catalog().reload();
        compiler().refreshConfigurationCombo();
    }

    /// Wait until nothing is compiled or run any more.
    auto finish() -> bool {
        return pumpUntil([&] { return !commands().empty(); }, 20000);
    }

    /// What the last program that ran has recorded.
    [[nodiscard]] auto lastRun() const -> std::string {
        std::ifstream in(m_dir / "run.txt");
        return { std::istreambuf_iterator(in), {} };
    }

    /// The entries of the dropdown after `useTargets`.
    enum Entry : int {
        Debug,
        Release,
    };

    /// Give the project the targets of a new one, with Debug chosen. Returns its settings.
    auto useTargets() const -> BuildSettings {
        const auto settings = makeNewProjectSettings();
        m_project->setBuildSettings(settings);
        chooseTarget(Debug);
        return settings;
    }

    /// Choose a target in the status bar.
    void chooseTarget(const Entry entry) const {
        compiler().applyConfigurationMenuSelection(CompilerManager::kStatusMenuIdBase + entry);
    }

    /// The dropdowns in the toolbar.
    [[nodiscard]] auto combos() const -> std::vector<wxComboBox*> {
        std::vector<wxComboBox*> result;
        const std::function<void(wxWindow*)> collect = [&](wxWindow* window) {
            if (auto* combo = dynamic_cast<wxComboBox*>(window); combo != nullptr && dynamic_cast<wxAuiToolBar*>(window->GetParent()) != nullptr) {
                result.push_back(combo);
            }
            for (auto* child : window->GetChildren()) {
                collect(child);
            }
        };
        collect(m_ctx->getUIManager().getMainFrame());
        return result;
    }

    /// What a dropdown offers, with the chosen one in brackets.
    [[nodiscard]] static auto entries(const wxComboBox& combo) -> wxString {
        wxString result;
        for (unsigned index = 0; index < combo.GetCount(); index++) {
            const auto text = combo.GetString(index);
            result += (result.empty() ? "" : " ") + (static_cast<int>(index) == combo.GetSelection() ? "[" + text + "]" : text);
        }
        return result;
    }
    /// That of the last one in the toolbar, which has the targets or compiler configurations.
    [[nodiscard]] auto offered() const -> wxString {
        const auto all = combos();
        return !all.empty() ? entries(*all.back()) : wxString { "no dropdown" };
    }

    /// Those of the commands to build with that have a button in the toolbar.
    [[nodiscard]] auto buttons() const -> std::string {
        const auto* bar = m_ctx->getCommandManager().find(+CommandId::Compile)->get<wxAuiToolBar>();
        std::string result;
        for (const auto [id, name] : { std::pair { CommandId::Compile, "compile " }, { CommandId::Rebuild, "rebuild " }, { CommandId::Clean, "clean " }, { CommandId::Run, "run " }, { CommandId::QuickRun, "quickRun " } }) {
            if (bar->FindTool(+id) != nullptr) {
                result += name + std::string(bar->GetToolEnabled(+id) ? "" : "(off) ");
            }
        }
        return result;
    }

    /// The general text of the status bar.
    [[nodiscard]] auto status() const -> wxString { return m_ctx->getUIManager().getMainFrame()->GetStatusBar()->GetStatusText(); }

    /// The same without the time, for the end of a build.
    [[nodiscard]] auto outcome() const -> wxString { return status().BeforeLast('(').Trim(); }

    /// Build with `command`, and return the outcome.
    auto build(void (CompilerManager::*command)() = &CompilerManager::compile) -> wxString {
        (compiler().*command)();
        EXPECT_TRUE(finish());
        return status() == "Up to date" ? status() : outcome();
    }

    /// The messages in the output list, one per line.
    [[nodiscard]] auto messages() const -> wxString {
        const auto& console = m_ctx->getUIManager().getOutputConsole();
        wxString result;
        for (int row = 0; row < console.GetItemCount(); row++) {
            const auto file = toFsPath(console.GetItemText(row, 1)).filename();
            result += console.GetItemText(row, 0) + "|" + toWxString(file) + "|" + console.GetItemText(row, 3) + "\n";
        }
        return result;
    }

    /// The text of the compiler log.
    [[nodiscard]] auto log() const -> wxString { return m_ctx->getUIManager().getCompilerLog().GetText(); }

    /// The progress bar.
    [[nodiscard]] auto progress() const -> const wxGauge& {
        for (const auto* child : m_ctx->getUIManager().getMainFrame()->GetStatusBar()->GetChildren()) {
            if (const auto* gauge = dynamic_cast<const wxGauge*>(child)) {
                return *gauge;
            }
        }
        throw std::logic_error("no progress bar");
    }

    /// Wait until the compiler for a source with 'wait in it runs.
    auto waitFor(const char* source) -> bool {
        return pumpUntil([&] { return fs::exists(m_root / (std::string(source) + ".started")); });
    }
    void letGo(const char* source) const { write((std::string(source) + ".go").c_str(), ""); }

    /// Where the program goes.
    [[nodiscard]] auto program() const -> fs::path { return m_project->getOutputPath({ .name = "win64", .family = FbcSystem::Family::Windows }); }
};

TEST_F(ProjectBuildTests, TreeShowsWhatIsCompiled) {
    EXPECT_EQ(look("main.bas"), "b"); // found, not chosen
    EXPECT_EQ(look("src/util.bas"), "");
    EXPECT_EQ(look("src"), "");
    write("src/util.bi", "");
    ASSERT_TRUE(m_project->addExisting(m_root / "src" / "util.bi").has_value());

    // An include that is typed counts once it is saved.
    auto* main = m_ctx->getWorkspaceManager().openFile(m_root / "main.bas");
    main->getEditor()->SetText("#include \"src/util.bas\"\n");
    EXPECT_EQ(look("src/util.bas"), "");
    ASSERT_TRUE(documents().saveFile(*main));
    pump(20);
    EXPECT_EQ(look("src/util.bas"), "g");
    EXPECT_EQ(look("src/util.bi"), ""); // never compiled, so that says nothing

    choose(item("src"), Action::ExcludeFromBuild);
    EXPECT_EQ(look("src") + look("src/net") + look("src/net/socket.bas") + look("src/util.bi"), "ggg");
    fs::remove(m_root / "src" / "net" / "socket.bas");
    fs::remove(m_root / "main.bas");
    wxActivateEvent event(wxEVT_ACTIVATE_APP, true);
    wxTheApp->ProcessEvent(event);
    EXPECT_EQ(look("src/net/socket.bas"), "r");
    EXPECT_EQ(look("main.bas"), "br");

    choose(item("src"), Action::ExcludeFromBuild); // again: back in
    EXPECT_EQ(look("src") + look("src/net"), "");
}

TEST_F(ProjectBuildTests, TreeIsUpdatedOnceForAllSavedFiles) {
    auto& workspace = m_ctx->getWorkspaceManager();
    const auto change = [&] {
        workspace.openFile(m_root / "main.bas")->getEditor()->SetText("#include \"src/util.bas\"\n");
        workspace.openFile(m_root / "src" / "util.bas")->getEditor()->SetText("#include \"net/socket.bas\"\n");
    };
    change();
    ASSERT_TRUE(documents().saveAllFiles());
    EXPECT_EQ(look("src/util.bas") + look("src/net/socket.bas"), ""); // not for each file
    pump(20);
    EXPECT_EQ(look("src/util.bas") + look("src/net/socket.bas"), "gg");

    // The project may be gone before that.
    change();
    ASSERT_TRUE(documents().saveAllFiles());
    ASSERT_TRUE(workspace.closeProject());
    pump(20);
}

TEST_F(ProjectBuildTests, MainFileIsChosenInTheMenu) {
    const auto* util = item("src/util.bas").IsOk() ? m_project->findByPath(m_root / "src" / "util.bas") : nullptr;
    choose(item("src/util.bas"), Action::SetMainFile);
    EXPECT_EQ(m_project->getChosenMainFile(), util);
    EXPECT_EQ(look("src/util.bas") + look("main.bas"), "b");
    EXPECT_NE(read("demo.fbp").find("main=e8Tz3kP\n"), std::string::npos);

    choose(item("src/util.bas"), Action::SetMainFile); // again: found by itself
    EXPECT_EQ(m_project->getChosenMainFile(), nullptr);
    EXPECT_EQ(look("main.bas"), "b");
    EXPECT_EQ(look("src/util.bas"), "");

    setType(BuildSettings::OutputType::StaticLibrary);
    EXPECT_EQ(look("main.bas"), "");
}

TEST_F(ProjectBuildTests, MenuOffersWhatMakesSense) {
    auto* util = m_project->findByPath(m_root / "src" / "util.bas");
    const auto offered = [&](const Project::Node* node) {
        return std::string(m_project->supports(node, Action::SetMainFile) ? "main " : "")
             + (m_project->supports(node, Action::ExcludeFromBuild) ? "exclude" : "");
    };
    EXPECT_EQ(offered(util), "main exclude");
    EXPECT_EQ(offered(util->parent), "exclude");
    EXPECT_EQ(offered(m_project->getRoot()), "");
    write("util.bi", "");
    EXPECT_EQ(offered(m_project->addExisting(m_root / "util.bi").value()), "");
    m_project->setMainFile(util);
    EXPECT_EQ(offered(util), "main "); // it is always compiled
    setType(BuildSettings::OutputType::StaticLibrary);
    EXPECT_EQ(offered(util), "exclude");
}

TEST_F(ProjectBuildTests, DraggedItemKeepsItsLook) {
    choose(item("src/util.bas"), Action::ExcludeFromBuild);
    m_tree->Expand(item("src"));
    m_tree->Expand(item("src/net"));
    beginDrag(item("src/util.bas"));
    wxKeyEvent escape(wxEVT_KEY_DOWN);
    escape.m_keyCode = WXK_ESCAPE;
    m_tree->ProcessWindowEvent(escape);
    EXPECT_EQ(look("src/util.bas"), "g");
    beginDrag(item("src/net/socket.bas"));
    m_tree->ProcessWindowEvent(escape);
    EXPECT_EQ(look("src/net/socket.bas"), "");
}

TEST_F(ProjectBuildTests, CommandsFollowTheProject) {
    auto& workspace = m_ctx->getWorkspaceManager();
    ASSERT_EQ(documents().getCount(), 0U);
    EXPECT_EQ(commands(), "cbr"); // without any open file
    EXPECT_TRUE(m_ctx->getCommandManager().find(+CommandId::CompilerLog)->enabled);
    setType(BuildSettings::OutputType::DynamicLibrary);
    EXPECT_EQ(commands(), "c");
    setType(BuildSettings::OutputType::Executable);

    write("readme.txt", "");
    ASSERT_TRUE(m_project->addExisting(m_root / "readme.txt").has_value());
    ASSERT_NE(workspace.openFile(m_root / "readme.txt"), nullptr);
    EXPECT_EQ(commands(), "cbr"); // whichever of its files is active

    std::ofstream(m_dir / "alone.bas") << "print 1\n";
    auto* alone = workspace.openFile(m_dir / "alone.bas");
    ASSERT_NE(alone, nullptr);
    EXPECT_EQ(commands(), "cbr"); // is not what gets built
    EXPECT_EQ(workspace.getActiveProject(), m_project);

    ASSERT_TRUE(workspace.closeProject());
    EXPECT_EQ(commands(), "cbrq");
    ASSERT_TRUE(documents().closeFile(*alone));
    EXPECT_EQ(commands(), "");
    EXPECT_FALSE(m_ctx->getCommandManager().find(+CommandId::CompilerLog)->enabled);
    open(); // has "readme.txt" open again
    ASSERT_TRUE(documents().closeAllFiles());
    EXPECT_EQ(commands(), "cbr");
}

TEST_F(ProjectBuildTests, DropdownHasWhatIsBuilt) {
    auto& workspace = m_ctx->getWorkspaceManager();
    auto& catalog = compiler().catalog();
    const auto slug = catalog.createFromCanonical("Other");
    compiler().refreshConfigurationCombo();
    EXPECT_EQ(offered(), "[Default]"); // a file without any has this one
    const auto settings = useTargets();
    compiler().refreshConfigurationCombo();
    EXPECT_EQ(offered(), "[Debug] Release");
    auto* combo = combos().at(0);
    const auto width = combo->GetSize().x;
    m_project->setArtefact(nullptr, "/out/demo.exe");

    combo->SetSelection(Release);
    wxCommandEvent event(wxEVT_COMBOBOX, combo->GetId());
    event.SetInt(Release);
    combo->ProcessWindowEvent(event);
    EXPECT_EQ(m_project->getOptions().target, settings.targets[1].id);
    EXPECT_NE(read(".fbide/options.ini").find("target=" + settings.targets[1].id.string().utf8_string()), std::string::npos);
    EXPECT_TRUE(m_project->getArtefact(nullptr).empty());

    std::ofstream(m_dir / "alone.bas") << "print 1\n";
    auto* alone = workspace.openFile(m_dir / "alone.bas");
    EXPECT_EQ(offered(), "Debug [Release]"); // the project is built
    EXPECT_EQ(combos().at(0), combo);        // still the same control

    // Without a project a standalone file has a compiler configuration instead.
    ASSERT_TRUE(workspace.closeProject());
    pump(20);
    const auto standard = catalog.canonical().displayName;
    EXPECT_EQ(offered(), "[" + standard + "] Other");
    combo = combos().at(0);
    combo->SetSelection(1);
    wxCommandEvent other(wxEVT_COMBOBOX, combo->GetId());
    other.SetInt(1);
    combo->ProcessWindowEvent(other);
    EXPECT_EQ(alone->getProject()->getCompilerConfig(alone).slug, slug);
    EXPECT_EQ(combo->GetSize().x, width);
    ASSERT_TRUE(documents().closeFile(*alone));
    EXPECT_EQ(offered(), "");
    EXPECT_FALSE(combos().at(0)->IsEnabled());
    // When all configurations are hidden there is nothing to choose, except in a project.
    catalog.remove(slug);
    catalog.setShowInMenu(catalog.canonical().slug, false);
    compiler().refreshConfigurationCombo();
    pump(20);
    EXPECT_EQ(combos().size(), 0U);
    open();
    pump(20);
    EXPECT_EQ(offered(), "Debug [Release]");
}

TEST_F(ProjectBuildTests, ToolbarHasWhatCanBeUsed) {
    EXPECT_EQ(buttons(), "compile run ");
    auto& toolbar = m_ctx->getConfigManager().layout()["toolbar"];
    toolbar = "compile,rebuild,clean,run,quickRun"; // the user can add these two
    ASSERT_TRUE(m_ctx->getWorkspaceManager().closeProject());
    EXPECT_EQ(buttons(), "compile (off) run (off) quickRun (off) ");
    std::ofstream(m_dir / "alone.bas") << "print 1\n";
    m_ctx->getWorkspaceManager().openFile(m_dir / "alone.bas");
    EXPECT_EQ(buttons(), "compile run quickRun ");
    open();
    EXPECT_EQ(buttons(), "compile rebuild clean run ");
}

TEST_F(ProjectBuildTests, FirstTargetWhenTheChosenOneIsGone) {
    auto settings = useTargets();
    chooseTarget(Release);
    settings.targets.pop_back(); // as with another branch
    m_project->setBuildSettings(settings);
    compiler().refreshConfigurationCombo();
    EXPECT_EQ(offered(), "[Debug]");
    EXPECT_EQ(compiler().configurationStatusLabel(), "Debug");
    settings.targets.push_back({ .id = m_project->getOptions().target, .name = "R&D" });
    m_project->setBuildSettings(settings);
    compiler().refreshConfigurationCombo();
    EXPECT_EQ(offered(), "Debug [R&D]");
    EXPECT_EQ(compiler().buildConfigurationMenu()->FindItemByPosition(1)->GetItemLabelText(), "R&D");
}

TEST_F(ProjectBuildTests, TargetIsChosenInTheStatusBar) {
    m_ctx->getConfigManager().config()["commands"]["configurationInStatusBar"] = true;
    m_ctx->getUIManager().updateSettings();
    pump(20);
    EXPECT_EQ(combos().size(), 0U);
    const auto settings = useTargets();
    EXPECT_EQ(compiler().configurationStatusLabel(), "Debug");
    chooseTarget(Release);
    EXPECT_EQ(compiler().configurationStatusLabel(), "Release");
    EXPECT_EQ(m_project->getOptions().target, settings.targets[1].id);
    const auto menu = compiler().buildConfigurationMenu();
    ASSERT_EQ(menu->GetMenuItemCount(), 2U);
    EXPECT_TRUE(menu->IsChecked(CompilerManager::kStatusMenuIdBase + Release));

    std::ofstream(m_dir / "alone.bas") << "print 1\n";
    auto* alone = m_ctx->getWorkspaceManager().openFile(m_dir / "alone.bas");
    EXPECT_EQ(compiler().configurationStatusLabel(), "Release");
    ASSERT_TRUE(m_ctx->getWorkspaceManager().closeProject());
    EXPECT_EQ(compiler().configurationStatusLabel(), compiler().catalog().canonical().displayName);
    ASSERT_TRUE(documents().closeFile(*alone));
    EXPECT_EQ(compiler().configurationStatusLabel(), "");
}

TEST_F(ProjectBuildTests, ToolbarOfAnOlderLayout) {
    // Development versions of FBIde had a second dropdown.
    m_ctx->getConfigManager().layout()["toolbar"] = "new,configuration,profile,compile";
    m_ctx->getConfigManager().config()["commands"]["configurationInStatusBar"] = true;
    m_ctx->getUIManager().updateSettings();
    m_ctx->getConfigManager().config()["commands"]["configurationInStatusBar"] = false;
    m_ctx->getUIManager().updateSettings();
    pump(20);
    useTargets();
    compiler().refreshConfigurationCombo();
    EXPECT_EQ(offered(), "[Debug] Release");
}

TEST_F(ProjectBuildTests, BuildWaitsForTheSystemOfTheCompiler) {
    useFakeCompiler("-target linux-x86_64");
    const auto unwanted = m_root / "bin" / "linux-x86_64" / "Release" / "demo";
    auto settings = useTargets();
    settings.targets[1].settings.output = "bin/<$system>/<$target>";
    settings.targets[1].settings.defines = { "TITLE=\"My app\"", "PATH=C:\\x y\\" };
    m_project->setBuildSettings(settings);
    chooseTarget(Release);
    const auto& config = m_project->getCompilerConfig(nullptr);
    ASSERT_EQ(compiler().findSystem(config), nullptr);

    compiler().compile();
    EXPECT_EQ(commands(), "");
    compiler().killProcess(); // before there is an answer
    EXPECT_EQ(commands(), "cbr");
    EXPECT_TRUE(pumpUntil([&] { return compiler().findSystem(config) != nullptr; }));
    pump(50);
    EXPECT_FALSE(fs::exists(unwanted));
    EXPECT_TRUE(compiler().findSystem(config)->defines.contains("__fb_linux__"));

    useFakeCompiler("-target linux-x86"); // another one to ask
    settings.targets[1].settings.output = "bin";
    m_project->setBuildSettings(settings);
    compiler().compile();
    EXPECT_EQ(commands(), "");
    ASSERT_TRUE(finish());
    EXPECT_EQ(m_project->getArtefact(nullptr), m_root / "bin" / "demo");
    const auto arguments = read("bin/demo");
    EXPECT_NE(arguments.find("\n-d\nTITLE=\"My app\"\n-d\nPATH=C:\\x y\\\n-O\n2\n"), std::string::npos) << arguments;
}

TEST_F(ProjectBuildTests, NothingIsRecordedWhenTheTargetChangesDuringTheBuild) {
    useFakeCompiler();
    useTargets();
    compiler().compile();
    ASSERT_TRUE(finish());
    EXPECT_FALSE(m_project->getArtefact(nullptr).empty());
    write("main.bas", "'wait");
    compiler().compile();
    ASSERT_TRUE(waitFor("main.bas"));
    chooseTarget(Release);
    letGo("main.bas");
    ASSERT_TRUE(finish());
    EXPECT_TRUE(m_project->getArtefact(nullptr).empty());
    chooseTarget(Debug); // its program may be overwritten
    EXPECT_TRUE(m_project->getArtefact(nullptr).empty());
}

TEST_F(ProjectBuildTests, RunsWithParametersInTheChosenFolder) {
    useFakeCompiler();
    const auto lines = [](const fs::path& folder, const std::string& rest) { return toUtf8(folder) + "\n" + rest; };
    auto settings = m_project->getBuildSettings();
    settings.targets.front().settings.output = "bin";
    m_project->setBuildSettings(settings);
    m_project->setParameters("--level \"3 4\"");
    compiler().compileAndRun();
    ASSERT_TRUE(finish());
    EXPECT_EQ(lastRun(), lines(m_root / "bin", "--level\n3 4\n"));

    settings.targets.front().settings.runDir = "src";
    m_project->setBuildSettings(settings);
    compiler().compile();
    ASSERT_TRUE(finish());
    compiler().run();
    ASSERT_TRUE(finish());
    EXPECT_EQ(lastRun(), lines(m_root / "src", "--level\n3 4\n"));

    settings.targets.front().settings.runDir = "missing";
    m_project->setBuildSettings(settings);
    {
        const BuildAnswers answers;
        compiler().compileAndRun();
        ASSERT_TRUE(finish());
        EXPECT_TRUE(answers.log().Contains("missing") && answers.log().Freq('\n') == 1) << answers.log();
    }

    // Standalone files have their own text.
    ASSERT_TRUE(m_ctx->getWorkspaceManager().closeProject());
    std::ofstream(m_dir / "alone.bas") << "print 1\n";
    auto* alone = m_ctx->getWorkspaceManager().openFile(m_dir / "alone.bas");
    alone->getProject()->setParameters("-a");
    alone->getProject()->setArtefact(alone, m_dir / "run.txt"); // anything that exists
    compiler().run();
    ASSERT_TRUE(finish());
    EXPECT_EQ(lastRun(), lines(m_dir, "-a\n"));
}

TEST_F(ProjectBuildTests, IncludesAreFoundLikeFbcDoes) {
    fs::create_directories(m_root / "my inc");
    fs::create_directories(m_root / "late");
    write("my inc/a.bi", "");
    write("late/a.bi", "");
    write("late/b.bi", "");
    write("late/main.bas", "");
    write("b.bi", "");
    auto settings = useTargets();
    settings.targets[0].settings.includes = { "my inc", "late" };
    m_project->setBuildSettings(settings);
    const auto* util = m_ctx->getWorkspaceManager().openFile(m_root / "src" / "util.bas");
    const auto found = [&](const wxString& name) {
        const auto* doc = documents().openInclude(*util, name);
        return doc != nullptr ? toUtf8(doc->getFilePath().lexically_relative(canonicalizePath(m_root))) : "";
    };
    EXPECT_EQ(found("util.bas"), "src/util.bas");
    EXPECT_EQ(found("b.bi"), "b.bi"); // the root comes before the include folders
    EXPECT_EQ(found("a.bi"), "my inc/a.bi");
    EXPECT_EQ(found("main.bas"), "main.bas");
    settings.targets[0].settings.includes = { "late" };
    m_project->setBuildSettings(settings);
    EXPECT_EQ(found("a.bi"), "late/a.bi");
    m_ctx->getWorkspaceManager().openFile(m_root / "src" / "util.bas"); // the file that was found isn't in the project
    chooseTarget(Release);
    EXPECT_EQ(found("a.bi"), "");
}

TEST_F(ProjectBuildTests, IntellisenseFollowsTheSettings) {
    useFakeCompiler();
    fs::create_directories(m_root / "inc");
    write("inc/util.bi", "Sub fromInclude()\nEnd Sub\n");
    write("main.bas",
        "#include \"util.bi\"\n"
        "#ifdef DEMO\nSub withDemo()\nEnd Sub\n#endif\n"
        "#ifdef OPTIMIZED\nSub withOptimized()\nEnd Sub\n#endif\n"
        "#ifdef __FB_LINUX__\nSub withLinux()\nEnd Sub\n#endif\n");
    const auto* doc = m_ctx->getWorkspaceManager().openFile(m_root / "main.bas");
    ASSERT_NE(doc, nullptr);
    const auto known = [&] {
        std::string result;
        const auto table = doc->getSymbolTable();
        for (const auto* name : { "fromInclude", "withDemo", "withOptimized", "withLinux" }) {
            const bool found = table != nullptr && table->findDefinition(name, doc->getImportedTables()).has_value();
            result += found ? std::string(name) + " " : "";
        }
        return result;
    };
    const auto becomes = [&](const std::string_view expected) { return pumpUntil([&] { return known() == expected; }); };
    pump(100);
    EXPECT_EQ(known(), "");

    auto settings = useTargets();
    for (auto& target : settings.targets) {
        target.settings.includes = { "inc" };
        target.settings.defines = { "DEMO=\"a b\"" };
    }
    settings.targets[1].settings.flags = "-O 2 -d OPTIMIZED";
    m_project->setBuildSettings(settings);
    EXPECT_TRUE(becomes("fromInclude withDemo ")) << known();
    chooseTarget(Release);
    EXPECT_TRUE(becomes("fromInclude withDemo withOptimized ")) << known();
    useFakeCompiler("-target linux");
    EXPECT_TRUE(becomes("fromInclude withDemo withOptimized withLinux ")) << known();
}

TEST_F(ProjectBuildTests, OneQuestionSavesAllFiles) {
    const auto save = m_ctx->tr("project.build.save");
    auto& workspace = m_ctx->getWorkspaceManager();
    write("readme.txt", "");
    ASSERT_TRUE(m_project->addExisting(m_root / "readme.txt").has_value());
    std::ofstream(m_dir / "alone.bas") << "print 1\n";
    auto& unnamed = documents().newFile();
    unnamed.getEditor()->SetText("changed");
    auto* alone = workspace.openFile(m_dir / "alone.bas"); // a command may use it
    alone->getEditor()->SetText("changed");
    const std::array docs { workspace.openFile(m_root / "readme.txt"), workspace.openFile(m_root / "main.bas") };
    const auto change = [&] {
        for (auto* doc : docs) {
            doc->getEditor()->AppendText("'x");
        }
    };
    change();
    {
        const DialogAnswer no(wxID_NO);
        compiler().compile();
        EXPECT_EQ(no.count(), 1);
        EXPECT_TRUE(docs[0]->isModified() && docs[1]->isModified() && alone->isModified());
    }
    {
        const BuildAnswers yes; // and don't ask again
        compiler().compile();
        EXPECT_EQ(yes.log().Freq('\n'), 2) << yes.log(); // the other is about the missing compiler
        EXPECT_TRUE(yes.log().StartsWith(save)) << yes.log();
        EXPECT_FALSE(docs[0]->isModified() || docs[1]->isModified() || alone->isModified());
        EXPECT_TRUE(unnamed.isModified());
    }
    change();
    const BuildAnswers yes;
    compiler().compile();
    EXPECT_EQ(yes.log().Freq('\n'), 1) << yes.log();
    EXPECT_FALSE(docs[0]->isModified() || docs[1]->isModified());
    unnamed.markSaved(); // else closing FBIde asks
}

TEST_F(ProjectBuildTests, ProjectIsReplacedDuringTheQuestion) {
    // Does what another FBIde can do while the message is shown.
    class Replace final : public wxModalDialogHook {
    public:
        explicit Replace(std::function<void()> action)
        : m_action(std::move(action)) { Register(); }

    private:
        auto Enter(wxDialog*) -> int override {
            if (const auto action = std::exchange(m_action, nullptr)) {
                action();
            }
            return wxID_YES;
        }
        std::function<void()> m_action;
    };
    auto* main = m_ctx->getWorkspaceManager().openFile(m_root / "main.bas");
    main->getEditor()->SetText("'changed");
    const auto before = read("main.bas");
    {
        const Replace replace([&] {
            main->markSaved();
            ASSERT_TRUE(m_ctx->getWorkspaceManager().closeProject());
            open();
        });
        compiler().compile();
    }
    EXPECT_EQ(commands(), "cbr"); // nothing was started
    EXPECT_EQ(read("main.bas"), before);
}

TEST_F(ProjectBuildTests, MainFileIsAskedForOnce) {
    useFakeCompiler();
    choose(item("main.bas"), Action::ExcludeFromBuild);
    const BuildAnswers answers;
    build();
    EXPECT_TRUE(answers.log().StartsWith("list\n")) << answers.log();
    ASSERT_NE(m_project->getChosenMainFile(), nullptr);
    EXPECT_EQ(m_project->getChosenMainFile()->name(), "util.bas");
    EXPECT_EQ(look("src/util.bas"), "b");
    build(&CompilerManager::compileAndRun);
    EXPECT_FALSE(answers.log().AfterFirst('\n').Contains("list")) << answers.log();
}

TEST_F(ProjectBuildTests, SaysWhyItCannotBeBuilt) {
    useFakeCompiler();
    auto oneCall = m_project->getBuildSettings();
    oneCall.method = BuildSettings::Method::OneCall; // else the names don't matter
    m_project->setBuildSettings(oneCall);
    const auto first = [](const wxString& log) { return log.BeforeFirst('\n'); };
    write("src/net/main.BAS", "print 1\n");
    ASSERT_TRUE(m_project->addExisting(m_root / "src" / "net" / "main.BAS").has_value());
    {
        const BuildAnswers answers;
        build();
        EXPECT_TRUE(first(answers.log()).Contains("src/net/main.BAS")) << answers.log();
        EXPECT_EQ(answers.log().Freq('\n'), 1);
    }
    const auto unchanged = m_project->getBuildSettings();
    {
        auto refused = unchanged;
        refused.targets.push_back({ .id = refused.makeTargetId(), .name = "Other", .settings = { .flags = "-mt -dll" } }); // also when it isn't chosen
        m_project->setBuildSettings(refused);
        const BuildAnswers answers;
        build();
        EXPECT_TRUE(answers.log().Contains("\"-dll\"") && answers.log().Contains("FBIde sets it")) << answers.log();
        EXPECT_EQ(answers.log().Freq('\n'), 1);
        m_project->setBuildSettings(unchanged);
    }
    choose(item("src"), Action::ExcludeFromBuild);
    choose(item("main.bas"), Action::ExcludeFromBuild);
    {
        const BuildAnswers answers;
        build();
        EXPECT_EQ(first(answers.log()), m_ctx->tr("project.build.noModules"));
        EXPECT_EQ(answers.log().Freq('\n'), 1);
    }
    choose(item("main.bas"), Action::ExcludeFromBuild);
    write("blocked", "");
    auto settings = m_project->getBuildSettings();
    settings.targets.front().settings.output = "blocked/bin";
    m_project->setBuildSettings(settings);
    const BuildAnswers answers;
    build();
    EXPECT_TRUE(first(answers.log()).Contains("blocked")) << answers.log();
    EXPECT_EQ(answers.log().Freq('\n'), 1);
}

TEST_F(ProjectBuildTests, CompilesWhatChanged) {
    useFakeCompiler();
    write("src/util.bi", "");
    write("src/util.bas", "#include \"src/util.bi\"\n");
    EXPECT_EQ(build(), "Build done: 3 files compiled");
    EXPECT_FALSE(m_project->getArtefact(nullptr).empty());
    EXPECT_EQ(build(), "Up to date");
    EXPECT_FALSE(m_project->getArtefact(nullptr).empty()); // can be run
    write("src/util.bi", "'changed");
    EXPECT_EQ(build(), "Build done: 1 file compiled");
    EXPECT_EQ(messages(), "");
    EXPECT_EQ(build(&CompilerManager::rebuild), "Build done: 3 files compiled");
}

TEST_F(ProjectBuildTests, CompilesModulesAtTheSameTime) {
    useFakeCompiler();
    write("main.bas", "'wait");
    write("src/util.bas", "'wait");
    compiler().compile();
    ASSERT_TRUE(waitFor("main.bas") && waitFor("src/util.bas"));
    EXPECT_EQ(commands(), "");
    // The third one is done, or will be.
    ASSERT_TRUE(pumpUntil([&] { return status().StartsWith("Compiling 2 of 3: "); })) << status();
    EXPECT_EQ(status(), "Compiling 2 of 3: main.bas"); // the one that runs longest
    letGo("main.bas");
    letGo("src/util.bas");
    ASSERT_TRUE(finish());
    EXPECT_EQ(outcome(), "Build done: 3 files compiled");
}

TEST_F(ProjectBuildTests, CompilesOneByOneIfWanted) {
    useFakeCompiler();
    m_ctx->getConfigManager().config()["build"]["processes"] = 1;
    write("main.bas", "'wait");
    write("src/util.bas", "'wait");
    write("src/net/socket.bas", "'wait");
    compiler().compile();
    ASSERT_TRUE(waitFor("main.bas"));
    pump(200);
    EXPECT_FALSE(fs::exists(m_root / "src/util.bas.started") || fs::exists(m_root / "src/net/socket.bas.started"));
    compiler().killProcess();
    ASSERT_TRUE(finish());
}

TEST_F(ProjectBuildTests, ShowsTheErrorsOfAllModules) {
    useFakeCompiler();
    write("src/util.bas", "'x\n'error\n'warning\n'error\n");
    write("src/net/socket.bas", "'error\n");
    EXPECT_EQ(build(), "Build failed: 3 errors, 1 warning");
    auto shown = messages();
    EXPECT_EQ(shown.Replace("2|util.bas|broken\n3|util.bas|doubtful\n4|util.bas|broken\n", ""), 1U) << shown; // together
    EXPECT_EQ(shown, "1|socket.bas|broken\n");
    EXPECT_EQ(documents().getCount(), 1U); // the first one is shown
    EXPECT_TRUE(m_project->getArtefact(nullptr).empty());

    ASSERT_TRUE(documents().closeAllFiles());
    write("src/util.bas", "'warning\n");
    write("src/net/socket.bas", "'gone\n");
    EXPECT_EQ(build(), "Build failed: 1 error, 1 warning"); // of the linker
    EXPECT_TRUE(messages().Contains("|socket.bas|undefined reference to `gone'")) << messages();
    EXPECT_EQ(documents().getCount(), 0U); // no line to go to
    write("src/net/socket.bas", "");
    EXPECT_EQ(build(), "Build done: 1 file compiled");
}

TEST_F(ProjectBuildTests, ErrorDoesNotMoveSomeoneWhoTypes) {
    useFakeCompiler();
    write("src/util.bas", "'wait\n'error\n");
    auto* main = m_ctx->getWorkspaceManager().openFile(m_root / "main.bas");
    compiler().compile();
    ASSERT_TRUE(waitFor("src/util.bas"));
    main->getEditor()->AppendText("'x");
    letGo("src/util.bas");
    ASSERT_TRUE(finish());
    EXPECT_EQ(messages(), "2|util.bas|broken\n");
    EXPECT_EQ(documents().getActive(), main);
    main->markSaved();
}

TEST_F(ProjectBuildTests, StopEndsAllCompilers) {
    useFakeCompiler();
    write("main.bas", "'wait");
    write("src/util.bas", "");
    write("src/net/socket.bas", "'wait");
    compiler().compile();
    ASSERT_TRUE(waitFor("main.bas") && waitFor("src/net/socket.bas"));
    ASSERT_TRUE(pumpUntil([&] { return status().StartsWith("Compiling 2 of 3: "); }));
    EXPECT_TRUE(m_ctx->getCommandManager().find(+CommandId::KillProcess)->enabled);
    compiler().killProcess();
    ASSERT_TRUE(pumpUntil([&] { return !commands().empty(); }, 2000));
    EXPECT_EQ(outcome(), "Build stopped: 1 file compiled");
    EXPECT_EQ(messages(), "");
    EXPECT_TRUE(m_project->getArtefact(nullptr).empty());
    write("main.bas", "");
    write("src/net/socket.bas", "");
    EXPECT_EQ(build(), "Build done: 2 files compiled"); // the other one is kept
}

TEST_F(ProjectBuildTests, StoppedOrClosedAtAnyTime) {
    // The work before the first compiler and after the last one is done in the background. Whatever the user does
    // meanwhile, the next build has to be right.
    useFakeCompiler();
    build();
    for (int events = 0; events < 24; events++) {
        write("main.bas", std::to_string(events).c_str());
        const auto action = events % 2 == 0 ? &CompilerManager::compile : &CompilerManager::rebuild;
        (compiler().*action)();
        pumpUntil([count = events / 2]() mutable { return count-- == 0; });
        compiler().killProcess();
        ASSERT_TRUE(finish());
        const auto end = outcome();
        EXPECT_TRUE(end.StartsWith("Build stopped") || end.StartsWith("Build done")) << end;
    }
    write("main.bas", "'error\n");
    EXPECT_EQ(build(), "Build failed: 1 error");
    write("main.bas", "");
    EXPECT_TRUE(build().StartsWith("Build done"));
    EXPECT_EQ(build(), "Up to date");

    for (int events = 0; events < 12; events++) {
        write("main.bas", std::to_string(events).c_str());
        compiler().rebuild();
        pumpUntil([count = events]() mutable { return count-- == 0; });
        ASSERT_TRUE(m_ctx->getWorkspaceManager().closeProject());
        ASSERT_TRUE(pumpUntil([&] { return !m_ctx->getCommandManager().find(+CommandId::KillProcess)->enabled; }));
        m_project = m_ctx->getWorkspaceManager().loadProject(m_root / "demo.fbp");
        ASSERT_NE(m_project, nullptr);
    }
    EXPECT_TRUE(build().StartsWith("Build done") || status() == "Up to date");
    EXPECT_EQ(build(), "Up to date");
}

TEST_F(ProjectBuildTests, Progress) {
    useFakeCompiler();
    EXPECT_FALSE(progress().IsShown());
    write("main.bas", "'wait");
    compiler().compile();
    ASSERT_TRUE(waitFor("main.bas"));
    ASSERT_TRUE(pumpUntil([&] { return progress().IsShown() && progress().GetValue() == progress().GetRange() / 2; })); // 2 of 4 steps
    letGo("main.bas");
    ASSERT_TRUE(finish());
    EXPECT_FALSE(progress().IsShown());
}

TEST_F(ProjectBuildTests, LogOfABuild) {
    useFakeCompiler();
    write("src/util.bas", "'warning\n");
    write("main.bas", "'error\n");
    build();
    auto text = log();
    EXPECT_TRUE(text.StartsWith("Build: Demo (Default)\n[1/4] ")) << text;
    EXPECT_TRUE(text.Contains("[1/4] ") && text.Contains("[3/4] ") && !text.Contains("[4/4] ")) << text;
    EXPECT_TRUE(text.Contains("main.bas (failed, ")) << text;
    EXPECT_TRUE(text.Contains(" s) - not built yet\n")) << text;
    EXPECT_TRUE(text.Contains("\nBuild failed: 1 error, 1 warning (")) << text;

    write("main.bas", "");
    build();
    text = log();
    EXPECT_TRUE(text.Contains("[1/2] main.bas (") && text.Contains("[2/2] Linking ")) << text;
    EXPECT_FALSE(text.Contains("util.bas (")) << text;
    EXPECT_TRUE(text.Contains("\nGenerated file: " + toWxString(program()) + "\nFBIde ")) << text;
    EXPECT_TRUE(text.Contains("\nBuild done: 1 file compiled (")) << text;
    build();
    text = log();
    EXPECT_TRUE(text == "Build: Demo (Default)\nUp to date\n") << text;

    build(&CompilerManager::compileAndRun);
    text = log();
    EXPECT_TRUE(text.Contains("\n\nRun: demo.exe\n") && text.AfterLast('\n').empty()) << text;
    EXPECT_TRUE(text.Contains("\nExit code: ")) << text;
}

TEST_F(ProjectBuildTests, TabsOfTheOutput) {
    useFakeCompiler();
    auto& ui = m_ctx->getUIManager();
    auto& log = ui.getCompilerLog();
    auto& list = ui.getOutputConsole();
    build();
    EXPECT_FALSE(log.IsShownOnScreen() || list.IsShownOnScreen()); // nothing to see
    write("main.bas", "'error\n");
    build();
    EXPECT_TRUE(list.IsShownOnScreen());
    ui.showCompilerLog();
    EXPECT_TRUE(log.IsShownOnScreen());
    build();
    EXPECT_TRUE(log.IsShownOnScreen()); // the user has chosen it
    m_ctx->getCommandManager().find(+CommandId::Result)->setChecked(false);
    build();
    EXPECT_TRUE(list.IsShownOnScreen());
}

TEST_F(ProjectBuildTests, FileIsChangedDuringTheBuild) {
    useFakeCompiler();
    write("src/util.bas", "'wait");
    compiler().compile();
    ASSERT_TRUE(waitFor("src/util.bas"));
    write("src/util.bas", "'changed");
    letGo("src/util.bas");
    ASSERT_TRUE(finish());
    EXPECT_EQ(outcome(), "Build done: 3 files compiled");
    EXPECT_EQ(build(), "Build done: 1 file compiled");
    EXPECT_EQ(build(), "Up to date");
}

TEST_F(ProjectBuildTests, ProjectIsClosedDuringTheBuild) {
    useFakeCompiler();
    write("src/util.bas", "'wait");
    compiler().compileAndRun();
    ASSERT_TRUE(waitFor("src/util.bas"));
    ASSERT_TRUE(pumpUntil([&] { return status().StartsWith("Compiling 3 of 3: "); }));
    ASSERT_TRUE(m_ctx->getWorkspaceManager().closeProject());
    open();
    ASSERT_TRUE(finish());
    EXPECT_EQ(lastRun(), "");
    EXPECT_FALSE(fs::exists(program()));
    write("src/util.bas", "");
    EXPECT_EQ(build(), "Build done: 1 file compiled"); // what was done is kept
}

TEST_F(ProjectBuildTests, RunNeedsABuildThatSucceeded) {
    useFakeCompiler();
    build();
    write("main.bas", "'error\n");
    build();
    EXPECT_TRUE(fs::exists(program()));
    {
        const DialogAnswer no(wxID_NO);
        compiler().run(); // asks to compile first
        ASSERT_TRUE(finish());
        EXPECT_EQ(no.count(), 1);
        EXPECT_EQ(lastRun(), "");
    }
    write("main.bas", "");
    build(&CompilerManager::compileAndRun);
    EXPECT_NE(lastRun(), "");
}

TEST_F(ProjectBuildTests, StandaloneFileThatCannotBeCompiledIsNotRun) {
    useFakeCompiler();
    m_ctx->getConfigManager().config()["compiler"]["compileCommand"] = R"("<$fbc>" -fails "<$file>")";
    compiler().catalog().reload();
    ASSERT_TRUE(m_ctx->getWorkspaceManager().closeProject());
    std::ofstream(m_dir / "alone.bas") << "print 1\n";
    auto* alone = m_ctx->getWorkspaceManager().openFile(m_dir / "alone.bas");
    alone->getProject()->setArtefact(alone, m_dir / "alone.bas"); // anything that exists
    compiler().compile();
    ASSERT_TRUE(finish());
    EXPECT_EQ(status(), "");
    EXPECT_EQ(messages(), "||fake fbc\n");
    const DialogAnswer no(wxID_NO);
    compiler().run();
    ASSERT_TRUE(finish());
    EXPECT_EQ(no.count(), 1);
    EXPECT_EQ(lastRun(), "");
}

TEST_F(ProjectBuildTests, CleanDeletesOnlyWhatABuildHasMade) {
    useFakeCompiler();
    for (const bool oneCall : { false, true }) {
        auto settings = m_project->getBuildSettings();
        settings.method = oneCall ? BuildSettings::Method::OneCall : BuildSettings::Method::Steps;
        m_project->setBuildSettings(settings);
        EXPECT_EQ(build(), oneCall ? "Build done" : "Build done: 3 files compiled");
        const auto folder = m_project->getBuildFolder();
        ASSERT_TRUE(fs::exists(program()) && fs::exists(folder));
        build(&CompilerManager::clean);
        EXPECT_EQ(status(), "Cleaned");
        EXPECT_FALSE(fs::exists(program()) || fs::exists(folder));
        EXPECT_TRUE(m_project->getArtefact(nullptr).empty());

        // A file of the user that has the name of the output.
        std::ofstream(program()) << "mine";
        build(&CompilerManager::clean);
        EXPECT_TRUE(status().StartsWith("Cleaned, except ")) << status();
        EXPECT_TRUE(fs::exists(program()));
        fs::remove(program());
    }
    EXPECT_EQ(read("main.bas"), "print 1\n");
}

TEST_F(ProjectBuildTests, OutputWasNotMade) {
    useFakeCompiler("-x other.exe"); // like a #cmdline in a source
    for (const bool oneCall : { false, true }) {
        auto settings = m_project->getBuildSettings();
        settings.method = oneCall ? BuildSettings::Method::OneCall : BuildSettings::Method::Steps;
        m_project->setBuildSettings(settings);
        fs::create_directories(program().parent_path());
        std::ofstream(program()) << "mine";
        fs::last_write_time(program(), fs::last_write_time(program()) - std::chrono::hours(1));
        const auto expected = oneCall ? "Build done" : "Build failed: 1 error";
        EXPECT_EQ(build(), expected);
        EXPECT_TRUE(fs::exists(m_root / "other.exe"));
        EXPECT_TRUE(m_project->getArtefact(nullptr).empty()); // nothing for Run
        build(&CompilerManager::clean);
        EXPECT_TRUE(status().StartsWith("Cleaned, except ")) << status();
        EXPECT_TRUE(fs::exists(program()));
        fs::remove(m_root / "other.exe");
    }
}

TEST_F(ProjectBuildTests, NamesInTheCodePageOfTheSystem) {
    const auto name = wxString::FromUTF8("\xE2\x82\xAC q"); // the euro sign differs from Latin-1
    const auto bytes = name.mb_str(wxCSConv(wxFONTENCODING_SYSTEM));
    if (bytes.length() == 0) {
        GTEST_SKIP() << "The code page of the system doesn't have the character.";
    }
    useFakeCompiler();
    std::ofstream(m_root / toFsPath(name + ".bi")) << "1";
    write("main.bas", (std::string("'warning\n#include \"") + bytes.data() + ".bi\"\n").c_str());
    const auto module = m_root / toFsPath(name + ".bas");
    std::ofstream(module, std::ios::binary) << "'warning\n";
    ASSERT_TRUE(m_project->addExisting(module).has_value());
    EXPECT_EQ(build(), "Build done: 4 files compiled, 2 warnings");
    EXPECT_TRUE(messages().Contains("|" + name + ".bas|doubtful\n")) << messages();
    EXPECT_EQ(build(), "Up to date");
}

TEST_F(ProjectBuildTests, OneCallKeepsTheLock) {
    useFakeCompiler();
    auto settings = m_project->getBuildSettings();
    settings.method = BuildSettings::Method::OneCall;
    m_project->setBuildSettings(settings);
    build(); // knows the target now
    compiler().compile();
    ASSERT_TRUE(commands().empty()); // it runs
#ifdef __WXMSW__
    // Elsewhere it needs another process.
    EXPECT_EQ(lockBuildFolder(m_project->getBuildFolder()), nullptr);
#endif
    ASSERT_TRUE(finish());
    EXPECT_NE(lockBuildFolder(m_project->getBuildFolder()), nullptr);
}

TEST_F(ProjectBuildTests, QuickRunKeepsTheProgramForRun) {
    useFakeCompiler();
    ASSERT_TRUE(m_ctx->getWorkspaceManager().closeProject());
    auto& command = m_ctx->getConfigManager().config()["compiler"]["compileCommand"];
    std::ofstream(m_dir / "alone.bas") << "print 1\n";
    auto* alone = m_ctx->getWorkspaceManager().openFile(m_dir / "alone.bas");
    const auto before = m_dir / "alone.bas"; // anything that exists
    alone->getProject()->setArtefact(alone, before);
    const auto output = CompileJob::forFile(toWxString(m_dir / BuildTask::TEMPNAME)).output;
    for (const bool succeeds : { false, true }) {
        command = R"("<$fbc>" )" + (succeeds ? "-x \"" + output + "\"" : wxString("-fails")) + R"( "<$file>")";
        compiler().catalog().reload();
        compiler().quickRun();
        ASSERT_TRUE(finish());
        EXPECT_EQ(alone->getProject()->getArtefact(alone), before);
        EXPECT_EQ(lastRun().empty(), !succeeds);
    }
}

TEST_F(ProjectBuildTests, OtherFbideBuildsTheProject) {
    useFakeCompiler();
    build();
    const auto lock = lockBuildFolder(m_project->getBuildFolder());
    ASSERT_NE(lock, nullptr);
    const BuildAnswers answers;
    compiler().compile();
    compiler().clean();
    const auto message = m_ctx->tr("project.build.locked") + "\n";
    EXPECT_EQ(answers.log(), message + message);
    EXPECT_EQ(commands(), "cbr");
    EXPECT_TRUE(fs::exists(program()));
}

TEST_F(ProjectBuildTests, CompileFileLooksForErrors) {
    useFakeCompiler();
    auto& workspace = m_ctx->getWorkspaceManager();
    const auto enabled = [&] { return m_ctx->getCommandManager().find(+CommandId::CompileFile)->enabled; };
    EXPECT_FALSE(enabled());
    build();
    auto* util = workspace.openFile(m_root / "src" / "util.bas");
    EXPECT_TRUE(enabled());
    EXPECT_EQ(build(&CompilerManager::compileFile), "File compiled");
    EXPECT_FALSE(m_project->getArtefact(nullptr).empty()); // the program is as it was
    EXPECT_EQ(build(), "Up to date");
    util->getEditor()->SetText("'error\n");
    const BuildAnswers save;
    EXPECT_EQ(build(&CompilerManager::compileFile), "Build failed: 1 error");
    EXPECT_EQ(messages(), "1|util.bas|broken\n");

    write("util.bi", "");
    ASSERT_TRUE(m_project->addExisting(m_root / "util.bi").has_value());
    workspace.openFile(m_root / "util.bi");
    EXPECT_FALSE(enabled());
    std::ofstream(m_dir / "alone.bas") << "";
    workspace.openFile(m_dir / "alone.bas");
    EXPECT_FALSE(enabled());
}

#ifdef __WXMSW__
TEST_F(ProjectBuildTests, ProjectIsReplacedWhileItIsCompiled) {
    auto settings = m_project->getBuildSettings();
    settings.method = BuildSettings::Method::OneCall;
    m_project->setBuildSettings(settings);
    // Takes the place of fbc: a program that ends at once when asked for a version,
    // and a command that takes a second and writes a message.
    auto& config = m_ctx->getConfigManager().config();
    config["compiler"]["path"] = "C:\\Windows\\System32\\where.exe";
    config["compiler"]["compileCommand"] = R"(cmd /C "ping -n 2 127.0.0.1 >nul & echo main.bas(1) error 1: broken")";
    compiler().catalog().reload();
    const BuildAnswers answers;

    compiler().compile();
    EXPECT_EQ(commands(), ""); // runs
    EXPECT_TRUE(pumpUntil([&] { return !commands().empty(); }));
    EXPECT_TRUE(m_project->getArtefact(nullptr).empty()); // nothing was made
    EXPECT_EQ(documents().getCount(), 1U);                // the error is shown in its file
    ASSERT_NE(documents().getActive(), nullptr);
    EXPECT_EQ(documents().getActive()->getProject(), m_project);
    ASSERT_TRUE(documents().closeAllFiles());

    compiler().compileAndRun();
    ASSERT_TRUE(m_ctx->getWorkspaceManager().closeProject());
    open();
    EXPECT_TRUE(finish());                                // the compiler was ended
    EXPECT_TRUE(m_project->getArtefact(nullptr).empty()); // what was built is not its own
    EXPECT_EQ(documents().getCount(), 0U);
    EXPECT_EQ(answers.log(), "");
}
#endif

/// Builds that FBIde doesn't do in steps. The file order.txt has what ran.
class ProjectMethodTests : public ProjectBuildTests {
protected:
    using Method = BuildSettings::Method;

    void SetUp() override {
        ProjectBuildTests::SetUp();
        useFakeCompiler();
        write("order.txt", "");
    }
    void change(const std::function<void(BuildSettings&)>& edit) const {
        auto settings = m_project->getBuildSettings();
        edit(settings);
        m_project->setBuildSettings(settings);
    }
    void setMethod(const Method method) const {
        change([method](BuildSettings& settings) { settings.method = method; });
    }
    /// Have this program play make, see `make` in uimain.cpp.
    void useFakeMake(const wxString& rule = {}) const {
        m_ctx->getConfigManager().config()["build"]["make"] = wxStandardPaths::Get().GetExecutablePath();
        change([&](BuildSettings& settings) {
            settings.method = Method::Makefile;
            settings.targets.front().settings.makeArguments = { "--fake-make" };
            settings.targets.front().settings.makeBuild = rule;
        });
    }
    /// What ran since the last call, separated by commas.
    auto order() const -> std::string {
        auto text = read("order.txt");
        write("order.txt", "");
        std::erase(text, '\r');
        std::ranges::replace(text, '\n', ',');
        return text;
    }
    /// What the program has recorded when it ran in `folder`.
    [[nodiscard]] static auto ran(const fs::path& folder, const std::string& arguments = {}) -> std::string {
        return toUtf8(folder) + "\n" + arguments;
    }
    /// The arguments that fbc got for the output at `path`, separated by spaces.
    [[nodiscard]] auto made(const fs::path& path) const -> std::string {
        std::ifstream in(path, std::ios::binary);
        std::string text(std::istreambuf_iterator(in), {});
        std::ranges::replace(text, '\n', ' ');
        std::ranges::replace(text, '\\', '/');
        return text;
    }
};

TEST_F(ProjectMethodTests, OnlyTheMainFile) {
    setMethod(Method::MainFile);
    EXPECT_EQ(look("main.bas"), "b");
    EXPECT_EQ(look("src/util.bas"), "g");
    EXPECT_EQ(build(), "Build done");
    EXPECT_TRUE(made(program()).ends_with(" main.bas ")) << made(program());
    EXPECT_FALSE(made(program()).contains("util.bas"));
    EXPECT_EQ(order(), "link,"); // fbc isn't asked without a #cmdline
    build(&CompilerManager::compileAndRun);
    EXPECT_NE(lastRun(), "");
    build(&CompilerManager::clean);
    EXPECT_EQ(status(), "Cleaned");
    EXPECT_FALSE(fs::exists(program()));
}

// FBIde may hear that fbc has ended while it starts a build. What it does later about an older question must
// not end that of the build.
TEST_F(ProjectMethodTests, BuildStartsJustAfterAnAnswer) {
    setMethod(Method::MainFile);
    for (int round = 0; round < 20; round++) {
        const auto name = "own/game" + std::to_string(round) + ".exe";
        write("main.bas", ("#cmdline \"-x " + name + "\"\n").c_str());
        compiler().refreshSourceOptions(*m_project, [] {});
        for (int wait = 0; wait < 500 && !m_project->getKnownSourceOptions().text.Contains(name); wait++) {
            std::ignore = m_loop.Pending(); // on Windows this hands over the end of the process, but no event
            wxMilliSleep(2);
        }
        ASSERT_EQ(build(), "Build done") << round;
        EXPECT_TRUE(fs::exists(m_root / name));
    }
}

TEST_F(ProjectMethodTests, SourceDecidesTheOutput) {
    write("main.bas", "#cmdline \"-x own/game.exe -s gui\"\nprint 1\n");
    const auto own = m_root / "own" / "game.exe";
    for (const auto method : { Method::OneCall, Method::MainFile }) {
        setMethod(method);
        EXPECT_EQ(build(&CompilerManager::rebuild), "Build done");
        EXPECT_EQ(program(), own);
        ASSERT_TRUE(fs::exists(own));
        EXPECT_EQ(m_project->getArtefact(nullptr), own);
        compiler().run();
        ASSERT_TRUE(finish());
        EXPECT_NE(lastRun(), "");
        fs::remove(m_dir / "run.txt");
        build(&CompilerManager::clean);
        EXPECT_EQ(status(), "Cleaned");
        EXPECT_FALSE(fs::exists(own));

        // The file has changed before the build.
        write("main.bas", "#cmdline \"-x own/other.exe\"\nprint 22\n");
        EXPECT_EQ(build(), "Build done");
        EXPECT_TRUE(fs::exists(m_root / "own" / "other.exe"));
        build(&CompilerManager::clean);
        EXPECT_FALSE(fs::exists(m_root / "own" / "other.exe"));
        write("main.bas", "#cmdline \"-x own/game.exe -s gui\"\nprint 1\n");
    }

    // Turned off: neither FBIde nor fbc looks at them.
    change([](BuildSettings& settings) { settings.useCmdline = false; });
    order();
    EXPECT_EQ(build(), "Build done");
    EXPECT_EQ(order(), "link,");
    EXPECT_NE(program(), own);
    EXPECT_TRUE(made(program()).contains("-z nocmdline")) << made(program());
    EXPECT_FALSE(fs::exists(own));
}

TEST_F(ProjectMethodTests, SourceMakesALibrary) {
    write("main.bas", "#cmdline \"-lib -x libgame.a\"\n");
    EXPECT_EQ(commands(), "cbr");
    setMethod(Method::MainFile);
    EXPECT_TRUE(pumpUntil([&] { return commands() == "c"; })); // found out in the background
    EXPECT_EQ(build(), "Build done");
    EXPECT_TRUE(fs::exists(m_root / "libgame.a"));

    // And the tree follows when the file is saved.
    auto* main = m_ctx->getWorkspaceManager().openFile(m_root / "main.bas");
    main->getEditor()->SetText("#cmdline \"src/util.bas\"\n");
    ASSERT_TRUE(documents().saveFile(*main));
    EXPECT_TRUE(pumpUntil([&] { return look("src/util.bas").empty(); }));
    EXPECT_EQ(look("src/net/socket.bas"), "g");
    EXPECT_EQ(commands(), "cbr");
}

TEST_F(ProjectMethodTests, StoppedWhileFbcIsAsked) {
    write("main.bas", "#cmdline \"-x own.exe\"\n");
    setMethod(Method::MainFile);
    build();
    fs::remove(m_root / "own.exe");
    order();
    compiler().compile();
    EXPECT_TRUE(commands().empty());
    compiler().killProcess();
    EXPECT_FALSE(commands().empty());
    pump(300);
    EXPECT_FALSE(fs::exists(m_root / "own.exe"));

    // The project may be gone, too.
    compiler().compile();
    ASSERT_TRUE(m_ctx->getWorkspaceManager().closeProject());
    pump(300);
    EXPECT_FALSE(fs::exists(m_root / "own.exe"));
}

TEST_F(ProjectMethodTests, Makefile) {
    useFakeMake();
    EXPECT_EQ(look("src/util.bas") + look("main.bas"), "");
    EXPECT_EQ(build(), "Build done: 1 warning");
    EXPECT_EQ(messages(), "1|util.bas|doubtful\n");
    EXPECT_EQ(order(), "make,");
    ASSERT_TRUE(fs::exists(program()));
    compiler().run();
    ASSERT_TRUE(finish());
    EXPECT_EQ(lastRun(), ran(m_root));
    build(&CompilerManager::clean);
    EXPECT_EQ(status(), "Cleaned");
    EXPECT_FALSE(fs::exists(program()));
    EXPECT_EQ(order(), "make clean,");
    EXPECT_EQ(build(&CompilerManager::rebuild), "Build done: 1 warning");
    EXPECT_EQ(order(), "make clean,make,");

    fs::remove(m_dir / "run.txt");
    build(&CompilerManager::compileAndRun);
    EXPECT_NE(lastRun(), "");
}

TEST_F(ProjectMethodTests, MakefileWithARunRule) {
    useFakeMake("all");
    change([](BuildSettings& settings) { settings.targets.front().settings.makeRun = "play"; });
    m_project->setParameters("-level 2");
    const auto expected = ran(m_root, "--fake-make\nARGS=-level 2\nplay\n");
    compiler().run(); // no question, as make builds what it needs
    ASSERT_TRUE(finish());
    EXPECT_EQ(lastRun(), expected);
    EXPECT_EQ(order(), "");
    fs::remove(m_dir / "run.txt");
    build(&CompilerManager::compileAndRun);
    EXPECT_EQ(order(), "make all,");
    EXPECT_EQ(lastRun(), expected);
}

TEST_F(ProjectMethodTests, MakeFails) {
    useFakeMake("fails");
    EXPECT_EQ(build(&CompilerManager::compileAndRun), "Make failed with exit code 2");
    EXPECT_TRUE(messages().Contains("1|main.bas|broken\n")) << messages();
    EXPECT_EQ(lastRun(), "");

    // It works, but FBIde doesn't find a program.
    useFakeMake("nothing");
    const BuildAnswers answers;
    EXPECT_EQ(build(), "Build done");
    EXPECT_EQ(answers.log(), "");
    EXPECT_EQ(build(&CompilerManager::compileAndRun), "Build done");
    EXPECT_TRUE(answers.log().Contains("The build is done, but there is no ")) << answers.log();
    EXPECT_EQ(lastRun(), "");
}

TEST_F(ProjectMethodTests, MakeIsMissing) {
    useFakeMake();
    m_ctx->getConfigManager().config()["build"]["make"] = "./no-such-make";
    const DialogAnswer no(wxID_NO);
    build();
    build(&CompilerManager::clean);
    build(&CompilerManager::rebuild);
    EXPECT_EQ(no.count(), 3);
    EXPECT_TRUE(no.text().Contains("GNU make")) << no.text();
    EXPECT_FALSE(commands().empty());
}

TEST_F(ProjectMethodTests, MakeWithCommands) {
    useFakeMake();
    const auto self = wxStandardPaths::Get().GetExecutablePath();
    change([&](BuildSettings& settings) {
        settings.targets.front().settings.before = "\"" + self + "\" --fake-make nothing";
        settings.targets.front().settings.after = "\"" + self + "\" --fake-make fails";
    });
    EXPECT_TRUE(build().StartsWith("The command after the build failed with exit code 2")) << status();
    EXPECT_EQ(order(), "make nothing,make,make fails,");
}

/// Builds with commands before and after. The file order.txt has what ran, see `noteCall` in uimain.cpp.
class ProjectCommandTests : public ProjectBuildTests {
protected:
    void SetUp() override {
        ProjectBuildTests::SetUp();
        useFakeCompiler();
        m_ctx->getConfigManager().config()["build"]["processes"] = 1;
        write("order.txt", "");
    }

    void setCommands(const wxString& before, const wxString& after) const {
        auto settings = m_project->getBuildSettings();
        settings.targets.front().settings.before = before;
        settings.targets.front().settings.after = after;
        m_project->setBuildSettings(settings);
    }
    void setOneCall() const {
        auto settings = m_project->getBuildSettings();
        settings.method = BuildSettings::Method::OneCall;
        m_project->setBuildSettings(settings);
    }

    /// A command that runs until `letGo`, for `waitFor`.
    [[nodiscard]] auto waiting(const char* name) const -> wxString {
        write(name, "'wait");
        return "\"" + wxStandardPaths::Get().GetExecutablePath() + "\" -c -o waited.o " + name;
    }

    /// What ran since the last call, separated by commas.
    auto order() const -> std::string {
        auto text = read("order.txt");
        write("order.txt", "");
        std::erase(text, '\r');
        std::ranges::replace(text, '\n', ',');
        return text;
    }

    static constexpr auto kBefore = "echo before>>order.txt";
    static constexpr auto kAfter = "echo after>>order.txt";
    /// The separator is that of the system.
    static auto portable(std::string text) -> std::string {
        std::ranges::replace(text, '\\', '/');
        return text;
    }
};

TEST_F(ProjectCommandTests, Order) {
    setCommands(kBefore, kAfter);
    const BuildAnswers answers;
    EXPECT_EQ(build(), "Build done: 3 files compiled");
    auto done = portable(order());
    EXPECT_TRUE(done.starts_with("before,compile ") && done.ends_with(",link,after,")) << done;
    EXPECT_EQ(std::ranges::count(done, ','), 6) << done;

    EXPECT_EQ(build(), "Up to date");
    EXPECT_EQ(order(), "before,"); // nothing is linked, so there is no after
    write("main.bas", "'changed");
    EXPECT_EQ(build(), "Build done: 1 file compiled");
    EXPECT_EQ(order(), "before,compile main.bas,link,after,");
    EXPECT_EQ(build(&CompilerManager::rebuild), "Build done: 3 files compiled");
    EXPECT_TRUE(order().starts_with("before,compile "));

    setOneCall();
    EXPECT_EQ(build(), "Build done");
    EXPECT_EQ(order(), "before,link,after,");
    EXPECT_EQ(build(&CompilerManager::compileAndRun), ""); // the program has run
    EXPECT_EQ(order(), "before,link,after,");
    EXPECT_NE(lastRun(), "");

    // Not for anything else.
    m_ctx->getWorkspaceManager().openFile(m_root / "src" / "util.bas");
    build(&CompilerManager::compileFile);
    EXPECT_EQ(portable(order()), "compile src/util.bas,");
    build(&CompilerManager::run);
    build(&CompilerManager::clean);
    EXPECT_EQ(order(), "");
    EXPECT_FALSE(fs::exists(program()));
    EXPECT_EQ(answers.log(), "");
}

TEST_F(ProjectCommandTests, SameFileAgainCompilesNothing) {
    write("main.bas", "#include \"gen.bi\"\n");
    write("content.txt", "one");
#ifdef __WXMSW__
    setCommands("type content.txt>gen.bi", {});
#else
    setCommands("cat content.txt>gen.bi", {});
#endif
    EXPECT_EQ(build(), "Build done: 3 files compiled");
    for (int count = 0; count < 3; count++) {
        const auto time = fs::last_write_time(m_root / "gen.bi");
        pump(20);
        EXPECT_EQ(build(), "Up to date");
        EXPECT_NE(fs::last_write_time(m_root / "gen.bi"), time);
    }
    write("content.txt", "two");
    EXPECT_EQ(build(), "Build done: 1 file compiled");
    EXPECT_EQ(build(), "Up to date");
}

TEST_F(ProjectCommandTests, FailingCommandBefore) {
    setCommands("echo before>>order.txt& exit 3", kAfter);
    for (const bool oneCall : { false, true }) {
        if (oneCall) {
            setOneCall();
        }
        EXPECT_EQ(build(&CompilerManager::compileAndRun), "The command before the build failed with exit code 3");
        EXPECT_EQ(order(), "before,");
        EXPECT_EQ(messages(), "||The command before the build failed with exit code 3: echo before>>order.txt& exit 3\n");
        EXPECT_FALSE(fs::exists(program()));
    }
    EXPECT_NE(lockBuildFolder(m_project->getBuildFolder()), nullptr);
}

TEST_F(ProjectCommandTests, MessagesOfAFailingCommand) {
    const auto fail = [&](const char* output) {
        write("output.txt", output);
#ifdef __WXMSW__
        setCommands("type output.txt& exit 2", {});
#else
        setCommands("cat output.txt; exit 2", {});
#endif
        EXPECT_EQ(build(), "The command before the build failed with exit code 2");
        return messages().AfterFirst('\n');
    };
    write("lib/a.c", "int f() {\n  return b;\n}\n");
    m_ctx->getWorkspaceManager().openFile(m_root / "main.bas");
    EXPECT_EQ(fail("cc lib/a.c\nlib/a.c: In function 'f':\nlib/a.c:2:10: error: 'b' undeclared\n    2 |   return b;\n      |          ^\n"
                   "lib/a.c:1:1: warning: old\ngone.c:4:1: error: x\nmake: *** [Makefile:3: a.o] Error 1\n"),
        "2|a.c|'b' undeclared\n||gone.c:4:1: error: x\n");
    const auto* document = m_ctx->getDocumentManager().getActive();
    ASSERT_NE(document, nullptr);
    EXPECT_EQ(document->getFilePath(), m_root / "lib" / "a.c");
    EXPECT_EQ(m_ctx->getWorkspaceManager().getActiveProject(), m_project); // is still what gets built

    // Without an error that it knows, the last lines may tell.
    EXPECT_EQ(fail("1\n2\n3\n\n4\nTraceback\nValueError: 5\n\n"), "||2\n||3\n||4\n||Traceback\n||ValueError: 5\n");
    EXPECT_EQ(fail(""), "");
}

TEST_F(ProjectCommandTests, FailingCommandAfter) {
    const wxString failing = "echo after>>order.txt& exit 4";
    for (const bool oneCall : { false, true }) {
        setCommands({}, failing);
        if (oneCall) {
            setOneCall();
        }
        EXPECT_EQ(build(&CompilerManager::compileAndRun), "The command after the build failed with exit code 4");
        EXPECT_EQ(messages(), "||The command after the build failed with exit code 4: " + failing + "\n");
        EXPECT_TRUE(order().ends_with("link,after,"));
        EXPECT_EQ(lastRun(), "");
        EXPECT_TRUE(m_project->getArtefact(nullptr).empty());

        EXPECT_EQ(build(), "The command after the build failed with exit code 4"); // again
        EXPECT_EQ(order(), "link,after,");
        build(&CompilerManager::clean);
        EXPECT_EQ(status(), "Cleaned"); // knows the output
        EXPECT_FALSE(fs::exists(program()));
    }
}

TEST_F(ProjectCommandTests, OutputIsChangedByACommandThatFails) {
#ifdef __WXMSW__
    const wxString change = "echo more>>\"%FBIDE_OUTPUT%\"";
#else
    const wxString change = "echo more>>\"$FBIDE_OUTPUT\"";
#endif
    for (const bool oneCall : { false, true }) {
        if (oneCall) {
            setOneCall();
        }
        setCommands({}, change + "&& exit 2");
        EXPECT_EQ(build(), "The command after the build failed with exit code 2");
        std::ignore = order();
        EXPECT_EQ(build(), "The command after the build failed with exit code 2");
        EXPECT_EQ(order(), "link,"); // not up to date
        build(&CompilerManager::clean);
        EXPECT_FALSE(fs::exists(program()));

        setCommands({}, change + "&& " + waiting("w1.txt"));
        compiler().compile();
        ASSERT_TRUE(waitFor("w1.txt"));
        compiler().killProcess();
        ASSERT_TRUE(finish());
        EXPECT_TRUE(fs::exists(program()));
        build(&CompilerManager::clean);
        EXPECT_FALSE(fs::exists(program()));
        fs::remove(m_root / "w1.txt.started");
    }
}

#ifdef __WXMSW__
TEST_F(ProjectCommandTests, CommandIsTooLong) {
    const BuildAnswers answers;
    const auto command = [](const std::size_t length) {
        const wxString start = "echo before>>order.txt& rem ";
        return start + wxString('x', length - start.length());
    };
    setCommands(command(kMaxCommandLength), {});
    EXPECT_EQ(build(), "Build done: 3 files compiled");
    EXPECT_TRUE(order().starts_with("before,"));
    EXPECT_EQ(answers.log(), "");

    for (const bool before : { true, false }) {
        const auto tooLong = command(kMaxCommandLength + 1);
        setCommands(before ? tooLong : wxString {}, before ? wxString {} : tooLong);
        compiler().rebuild();
        pump(100);
        EXPECT_TRUE(answers.log().Contains("has more than 8000 characters")) << answers.log();
        EXPECT_EQ(order(), "");
        EXPECT_TRUE(fs::exists(program()));
    }

    // Values make it too long: cmd says so.
    auto settings = m_project->getBuildSettings();
    settings.targets = { { .id = settings.makeTargetId(), .name = wxString('x', 5000), .settings = { .output = "bin", .before = "echo %FBIDE_TARGET%%FBIDE_TARGET%" } } };
    m_project->setBuildSettings(settings);
    chooseTarget(Debug);
    EXPECT_TRUE(build().StartsWith("The command before the build failed with exit code ")) << status();
    const auto told = answers.log();
    settings.targets.front().name = wxString('x', 9000); // cmd takes this as empty
    m_project->setBuildSettings(settings);
    build();
    EXPECT_TRUE(answers.log().Mid(told.length()).Contains("has more than 8000 characters")) << answers.log();
}
#endif

TEST_F(ProjectCommandTests, OutputIsGoneAfterTheCommand) {
#ifdef __WXMSW__
    setCommands({}, "del \"%FBIDE_OUTPUT%\"");
#else
    setCommands({}, "rm \"$FBIDE_OUTPUT\"");
#endif
    EXPECT_EQ(build(), "Build failed: 1 error");
    EXPECT_TRUE(messages().StartsWith("||The compiler did not make \"")) << messages();
}

TEST_F(ProjectCommandTests, StopDuringACommand) {
    const auto wait = waiting("w1.txt") + " && echo end>>order.txt";
    for (const bool oneCall : { false, true }) {
        for (const bool before : { true, false }) {
            setCommands(before ? wait : wxString {}, before ? wxString {} : wait);
            if (oneCall) {
                setOneCall();
            }
            compiler().compileAndRun();
            ASSERT_TRUE(waitFor("w1.txt"));
            EXPECT_EQ(commands(), "");
            EXPECT_TRUE(status().StartsWith(before ? "Before the build: \"" : "After the build: \"")) << status();
#ifdef __WXMSW__
            EXPECT_EQ(lockBuildFolder(m_project->getBuildFolder()), nullptr);
#endif
            EXPECT_TRUE(m_ctx->getCommandManager().find(+CommandId::KillProcess)->enabled);
            compiler().killProcess();
            ASSERT_TRUE(pumpUntil([&] { return !commands().empty(); }, 2000));
            EXPECT_TRUE(status().StartsWith("Build stopped")) << status();
            EXPECT_EQ(messages(), "");
            letGo("w1.txt"); // to nobody
            pump(100);
            EXPECT_EQ(order().find("end"), std::string::npos);
            EXPECT_EQ(lastRun(), "");
            EXPECT_NE(lockBuildFolder(m_project->getBuildFolder()), nullptr);
            fs::remove(m_root / "w1.txt.started");
            fs::remove(m_root / "w1.txt.go");
        }
    }
    setCommands({}, kAfter);
    EXPECT_EQ(build(), "Build done");
}

TEST_F(ProjectCommandTests, AfterRunsAgainWhenItWasStopped) {
    setCommands({}, waiting("w1.txt") + " && echo end>>order.txt");
    compiler().compile();
    ASSERT_TRUE(waitFor("w1.txt"));
    compiler().killProcess();
    ASSERT_TRUE(finish());
    letGo("w1.txt");
    std::ignore = order();
    EXPECT_EQ(build(), "Build done");
    EXPECT_TRUE(order().ends_with("link,compile w1.txt,end,"));
    EXPECT_EQ(build(), "Up to date");
}

TEST_F(ProjectCommandTests, ProjectIsClosedDuringACommand) {
    const BuildAnswers answers;
    const auto wait = waiting("w1.txt") + " && echo end>>order.txt";
    for (const bool oneCall : { false, true }) {
        for (const bool before : { true, false }) {
            setCommands(before ? wait : wxString {}, before ? wxString {} : wait);
            if (oneCall) {
                setOneCall();
            }
            compiler().compileAndRun();
            ASSERT_TRUE(waitFor("w1.txt"));
            ASSERT_TRUE(m_ctx->getWorkspaceManager().closeProject());
            open();
            ASSERT_TRUE(finish());
            letGo("w1.txt");
            pump(100);
            EXPECT_EQ(order().find("end"), std::string::npos);
            EXPECT_EQ(lastRun(), "");
            fs::remove(m_root / "w1.txt.started");
            fs::remove(m_root / "w1.txt.go");
        }
    }
    EXPECT_EQ(answers.log(), "");
}

TEST_F(ProjectCommandTests, FbideEndsDuringACommandBefore) {
    setCommands(waiting("w1.txt"), {});
    compiler().compile();
    ASSERT_TRUE(waitFor("w1.txt")); // TearDown closes the window
}

TEST_F(ProjectCommandTests, FbideEndsDuringACommandAfter) {
    setCommands({}, waiting("w1.txt"));
    compiler().compile();
    ASSERT_TRUE(waitFor("w1.txt"));
}

// The progress bar moves on a timer, which must not go on after the window is gone.
TEST_F(ProjectCommandTests, FbideEndsWhileTheProgressBarIsShown) {
    setCommands({}, waiting("w1.txt"));
    compiler().compile();
    ASSERT_TRUE(waitFor("w1.txt"));
    pump(400);
    m_ctx->getUIManager().getMainFrame()->Close();
    pump(400);
    m_ctx.reset(); // else `TearDown` closes the window again
}

TEST_F(ProjectCommandTests, SettingsChangeDuringTheCommandBefore) {
    useTargets();
    setCommands(waiting("w1.txt"), {});
    compiler().compileAndRun();
    ASSERT_TRUE(waitFor("w1.txt"));
    chooseTarget(Release);
    letGo("w1.txt");
    ASSERT_TRUE(finish());
    EXPECT_EQ(outcome(), "Build stopped");
    EXPECT_TRUE(messages().Contains("settings of the project were changed")) << messages();
    EXPECT_EQ(order(), "compile w1.txt,");
    EXPECT_EQ(build(), "Build done: 3 files compiled");
}

TEST_F(ProjectCommandTests, SettingsChangeDuringTheCommandAfter) {
    useTargets();
    setCommands({}, waiting("w1.txt"));
    compiler().compile();
    ASSERT_TRUE(waitFor("w1.txt"));
    chooseTarget(Release);
    letGo("w1.txt");
    ASSERT_TRUE(finish());
    EXPECT_EQ(outcome(), "Build done: 3 files compiled");
    EXPECT_TRUE(m_project->getArtefact(nullptr).empty());
}

TEST_F(ProjectCommandTests, CommandChangesTheProject) {
    // What the command makes belongs to the build.
    setCommands("echo 'error>src/util.bas", {});
#ifndef __WXMSW__
    setCommands("echo \"'error\">src/util.bas", {});
#endif
    EXPECT_EQ(build(), "Build failed: 1 error");
    EXPECT_EQ(messages(), "1|util.bas|broken\n");
}

TEST_F(ProjectCommandTests, VariablesReachTheCommand) {
    auto settings = m_project->getBuildSettings();
    settings.targets = { { .id = settings.makeTargetId(), .name = "a & echo evil>evil.txt", .settings = { .output = "bin" } } };
    m_project->setBuildSettings(settings);
    chooseTarget(Debug);
#ifdef __WXMSW__
    setCommands("(set FBIDE_)>vars.txt", {});
#else
    setCommands("env>vars.txt", {});
#endif
    build();
    const auto vars = read("vars.txt");
    EXPECT_NE(vars.find("FBIDE_TARGET=a & echo evil>evil.txt"), std::string::npos) << vars;
    EXPECT_NE(vars.find("FBIDE_SYSTEM=win64"), std::string::npos) << vars;
    EXPECT_NE(vars.find("FBIDE_PROJECT_DIR=" + m_root.string()), std::string::npos) << vars;
}

TEST_F(ProjectCommandTests, OutputInTheLog) {
    write("w1.txt", "'wait");
    const auto self = "\"" + wxStandardPaths::Get().GetExecutablePath() + "\"";
#ifdef __WXMSW__
    // The second line is from cmd, in the code page of the console, and the last is UTF-8.
    const auto umlauts = wxString::FromUTF8("grün ß");
    setCommands("echo one& echo " + umlauts + ">&2& " + self + " --write-output 1 done.txt& " + self + " -c -o w.o w1.txt", {});
#else
    const auto umlauts = wxString::FromUTF8("grün 日");
    setCommands("echo one; echo " + umlauts + ">&2; " + self + " --write-output 1 done.txt; " + self + " -c -o w.o w1.txt", {});
#endif
    compiler().compile();
    ASSERT_TRUE(waitFor("w1.txt"));
    const auto during = log(); // while it runs
    EXPECT_TRUE(during.Contains("Before the build: " + m_project->getBuildSettings().targets.front().settings.before + "\none\n" + umlauts + "\n")) << during;
    EXPECT_TRUE(during.Contains(wxString::FromUTF8("grüß 日本\n"))) << during;
    letGo("w1.txt");
    ASSERT_TRUE(finish());
    const auto after = log();
    EXPECT_TRUE(after.Contains("Exit code: 0 (")) << after;
    EXPECT_LT(after.Find("Exit code: 0"), after.Find("not built yet")) << after;
}

TEST_F(ProjectCommandTests, LongLineInTheLog) {
    std::string line; // the characters have 1 to 3 bytes, so that some are where a line is cut
    for (int count = 0; count < 30000; count++) {
        line += "a\xC3\xBC\xE6\x97\xA5";
    }
    write("long.txt", line.c_str());
#ifdef __WXMSW__
    setCommands("type long.txt", {});
#else
    setCommands("cat long.txt", {});
#endif
    build();
    auto text = log();
    text.Replace("\n", "");
    EXPECT_TRUE(text.Contains(wxString::FromUTF8(line)));
}

TEST_F(ProjectCommandTests, MuchOutput) {
    setCommands("\"" + wxStandardPaths::Get().GetExecutablePath() + "\" --write-output 100000 done.txt", {});
    m_ctx->getUIManager().showCompilerLog();
    compiler().compile();
    auto longest = std::chrono::milliseconds {};
    auto last = std::chrono::steady_clock::now();
    const auto isDone = [&] {
        const auto now = std::chrono::steady_clock::now();
        longest = std::max(longest, std::chrono::duration_cast<std::chrono::milliseconds>(now - last));
        last = now;
        return !commands().empty();
    };
    ASSERT_TRUE(pumpUntil(isDone, 60000));
    EXPECT_LT(longest.count(), 3000); // the window reacts, also on a slow computer
    EXPECT_EQ(outcome(), "The command before the build failed with exit code 7");
    const auto text = log();
    EXPECT_TRUE(text.Contains("out 1 ")) << text.Left(500);
    EXPECT_TRUE(text.Contains(" lines left out]"));
    EXPECT_TRUE(text.Contains("no line end\nExit code: 7")) << text.Right(500);
    EXPECT_LT(text.length(), 600'000U);
}

TEST_F(ProjectCommandTests, CommandThatAsks) {
#ifdef __WXMSW__
    setCommands("set /p answer=", {});
#else
    setCommands("read answer; true", {});
#endif
    compiler().compile();
    ASSERT_TRUE(pumpUntil([&] { return !commands().empty(); }, 5000)); // doesn't wait
}

TEST_F(ProjectCommandTests, ResourceScripts) {
    write("app.ico", "1");
    write("app.rc", "A ICON app.ico\n");
    auto* node = m_project->addExisting(m_root / "app.rc").value();
    pump(20);
    EXPECT_EQ(look("app.rc"), "");
    EXPECT_EQ(build(), "Build done: 4 files compiled");
    EXPECT_EQ(build(), "Up to date");
    write("app.ico", "2");
    EXPECT_EQ(build(), "Build done: 1 file compiled");
    write("app.rc", "A ICON app.ico\n'error\n");
    EXPECT_EQ(build(), "Build failed: 1 error");
    EXPECT_EQ(messages(), "2|app.rc|broken\n");

    ASSERT_TRUE(m_project->supports(node, Action::ExcludeFromBuild));
    choose(item("app.rc"), Action::ExcludeFromBuild);
    EXPECT_EQ(look("app.rc"), "g");
    EXPECT_EQ(build(), "Build done");
}

/// Builds projects that use others: the open one uses `engine`, which uses `base`. Both are static libraries
/// next to it. They share the file order.txt.
class ProjectDependencyTests : public ProjectCommandTests {
protected:
    /// The files of the messages as the list shows them.
    [[nodiscard]] auto messageFiles() const -> wxString {
        const auto& console = m_ctx->getUIManager().getOutputConsole();
        wxString result;
        for (int row = 0; row < console.GetItemCount(); row++) {
            result += (row != 0 ? " " : "") + console.GetItemText(row, 1);
        }
        return result;
    }
    /// Double-click a message.
    void openMessage(const long row) const {
        auto& console = m_ctx->getUIManager().getOutputConsole();
        wxListEvent event(wxEVT_LIST_ITEM_ACTIVATED, console.GetId());
        event.m_itemIndex = row;
        event.SetEventObject(&console);
        console.ProcessWindowEvent(event);
    }

    void SetUp() override {
        ProjectCommandTests::SetUp();
        make("base", "type=staticLibrary\npublicDefines=BASE\n");
        make("engine", "type=staticLibrary\npublicIncludes=inc\n", "base");
        use({ "engine" });
    }

    /// Write a project with one module in a folder next to the open one.
    void make(const std::string& name, const std::string& build, const std::string& uses = {}) const {
        const auto folder = m_dir / name;
        if (fs::create_directories(folder)) {
            fs::create_hard_link(m_root / "order.txt", folder / "order.txt");
            std::ofstream(folder / (name + ".bas")) << "'" << name;
        }
        std::ofstream(folder / (name + ".fbp"), std::ios::binary)
            << "format=1\nname=" << name << "\n[files]\nk4Rb9nW=" << name << ".bas\n"
            << makeSections(build) << "[dependencies]\n"
            << (uses.empty() ? "" : "h3Vn5Qs=../" + uses + "/" + uses + ".fbp\n");
    }

    void use(const std::vector<wxString>& names) const {
        auto settings = m_project->getBuildSettings();
        settings.dependencies.clear();
        for (const auto& name : names) {
            settings.dependencies.push_back({ .id = BuildDependency::Id::generate(), .path = "../" + name + "/" + name + ".fbp" });
        }
        m_project->setBuildSettings(settings);
    }

    /// The same as `order` with '/', and without what is in the open project.
    [[nodiscard]] auto steps() const -> std::string { return portable(order()); }

    static constexpr auto kAll = "compile base.bas,link,compile engine.bas,link,";
};

TEST_F(ProjectDependencyTests, BuildsOnlyWhatChanged) {
    const BuildAnswers answers;
    EXPECT_EQ(build(), "Build done: 5 files compiled");
    const auto done = steps();
    EXPECT_TRUE(done.starts_with(std::string(kAll) + "compile ")) << done;
    EXPECT_EQ(std::ranges::count(done, ','), 8) << done;
    EXPECT_TRUE(fs::exists(m_dir / "base" / "libbase.a") && fs::exists(m_dir / "engine" / "libengine.a"));
    EXPECT_FALSE(fs::exists(m_dir / "base" / ".fbide" / "options.ini"));

    EXPECT_EQ(build(), "Up to date");
    EXPECT_EQ(steps(), "");
    write("../base/base.bas", "'changed");
    EXPECT_EQ(build(), "Build done: 1 file compiled");
    EXPECT_EQ(steps(), "compile base.bas,link,link,"); // nothing of it is in the other library
    write("../engine/engine.bas", "'changed");
    EXPECT_EQ(build(), "Build done: 1 file compiled");
    EXPECT_EQ(steps(), "compile engine.bas,link,link,");
    write("main.bas", "'changed");
    EXPECT_EQ(build(), "Build done: 1 file compiled");
    EXPECT_EQ(steps(), "compile main.bas,link,");
    EXPECT_EQ(build(), "Up to date");

    write("../base/base.bas", "'changed again");
    EXPECT_EQ(build(&CompilerManager::rebuild), "Build done: 4 files compiled"); // all of the open one
    EXPECT_TRUE(steps().starts_with("compile base.bas,link,compile "));
    build(&CompilerManager::clean);
    EXPECT_TRUE(fs::exists(m_dir / "base" / "libbase.a"));
    EXPECT_EQ(build(&CompilerManager::compileAndRun), ""); // the program has run
    EXPECT_NE(lastRun(), "");
    EXPECT_EQ(answers.log(), "");
}

TEST_F(ProjectDependencyTests, HandsOnWhatIsPublic) {
    ASSERT_NE(build(), "");
    const auto program = portable(read("demo.exe"));
    EXPECT_NE(program.find("\n../engine/libengine.a\n../base/libbase.a\n"), std::string::npos) << program;
    EXPECT_NE(program.find("\n-d\nBASE\n-i\n../engine/inc\n"), std::string::npos) << program;

    // The same for IntelliSense.
    const auto* doc = m_ctx->getWorkspaceManager().openFile(m_root / "main.bas");
    fs::create_directories(m_dir / "engine" / "inc");
    write("../engine/inc/api.bi", "");
    EXPECT_NE(documents().openInclude(*doc, "api.bi"), nullptr);
}

TEST_F(ProjectDependencyTests, OtherMethods) {
    m_ctx->getConfigManager().config()["build"]["make"] = wxStandardPaths::Get().GetExecutablePath();
    make("base", "type=staticLibrary\nmethod=makefile\nmakeArguments=--fake-make\n");
    make("engine", "method=mainFile\n", "base");
    write("../engine/engine.bas", "#cmdline \"-lib -x own/libspecial.a\"\n");
    fs::create_directories(m_dir / "base" / "src");
    use({ "engine" });
    const auto expected = [&](const std::string& program) {
        // The open project links what the source of the other one says.
        EXPECT_NE(program.find("\n../engine/own/libspecial.a\n../base/libbase.a\n"), std::string::npos) << program;
    };
    EXPECT_EQ(build(), "Build done: 3 files compiled, 1 warning");
    const auto done = steps();
    EXPECT_TRUE(done.starts_with("ask,make,link,compile ")) << done;
    expected(portable(read("demo.exe")));
    EXPECT_EQ(build(), "Build done: 1 warning"); // these always build
    EXPECT_EQ(steps(), "ask,make,link,link,");

    // It has to be where the settings say.
    make("base", "type=staticLibrary\nmethod=makefile\nmakeArguments=--fake-make\nmakeBuild=nothing\n");
    fs::remove(m_dir / "base" / "libbase.a");
    use({ "engine" });
    EXPECT_TRUE(build().StartsWith("Build failed: 1 error")) << status();
    EXPECT_TRUE(messages().Contains("libbase.a")) << messages();
    EXPECT_EQ(steps(), "ask,make nothing,");
}

TEST_F(ProjectDependencyTests, DependencyIsRemovedWhileFbcIsAsked) {
    auto settings = m_project->getBuildSettings();
    settings.method = BuildSettings::Method::MainFile;
    m_project->setBuildSettings(settings);
    write("main.bas", "#cmdline \"-x own/game.exe\"\n");
    ASSERT_NE(build(), ""); // from now on it knows the compiler, and only asks about the source
    std::ignore = steps();
    compiler().compile();
    use({});
    ASSERT_TRUE(finish());
    EXPECT_EQ(outcome(), "Build done");
    EXPECT_EQ(steps(), "ask,link,");
}

TEST_F(ProjectDependencyTests, DependencyFails) {
    write("../engine/engine.bas", "'\n'error");
    write("../base/base.bas", "'warning");
    EXPECT_EQ(build(&CompilerManager::compileAndRun), "Build failed: 1 error, 1 warning");
    EXPECT_EQ(steps(), "compile base.bas,link,compile engine.bas,");
    EXPECT_EQ(messages(), "1|base.bas|doubtful\n2|engine.bas|broken\n");
    EXPECT_EQ(lastRun(), "");
    ASSERT_NE(documents().getActive(), nullptr); // the first error is shown
    EXPECT_EQ(documents().getActive()->getFilePath(), m_dir / "engine" / "engine.bas");
    documents().closeFile(*documents().getActive());
    openMessage(0);
    ASSERT_NE(documents().getActive(), nullptr);
    EXPECT_EQ(documents().getActive()->getFilePath(), m_dir / "base" / "base.bas");
    documents().closeFile(*documents().getActive());

    write("../engine/engine.bas", "");
    EXPECT_EQ(build(), "Build done: 4 files compiled");
}

TEST_F(ProjectDependencyTests, FilesOfMessagesAreShownRelative) {
    write("src/net/socket.bas", "'warning");
    write("../base/base.bas", "'warning");
    EXPECT_TRUE(build().StartsWith("Build done"));
    EXPECT_EQ(messageFiles(), "../base/base.bas src/net/socket.bas");
    const auto& console = m_ctx->getUIManager().getOutputConsole();
    EXPECT_GT(console.GetColumnWidth(1), console.GetTextExtent("src/net/socket.bas").x + console.FromDIP(12)); // not cut off
    openMessage(1);
    ASSERT_NE(documents().getActive(), nullptr);
    EXPECT_EQ(documents().getActive()->getFilePath(), m_root / "src" / "net" / "socket.bas");
    openMessage(0);
    EXPECT_EQ(documents().getActive()->getFilePath(), m_dir / "base" / "base.bas");

    // The path in a message of the compiler counts from the folder of its own project.
    write("../base/base.bas", "'\n'error");
    documents().reloadFromDisk(*documents().getActive());
    EXPECT_EQ(build(&CompilerManager::compileFile), "Build failed: 1 error");
    EXPECT_EQ(messageFiles(), "../base/base.bas");
    documents().closeAllFiles();
    openMessage(0);
    ASSERT_NE(documents().getActive(), nullptr);
    EXPECT_EQ(documents().getActive()->getFilePath(), m_dir / "base" / "base.bas");
}

TEST_F(ProjectDependencyTests, LibrariesInOneFolderAreUpToDate) {
    for (const std::string type : { "staticLibrary", "dynamicLibrary" }) {
        make("base", "type=" + type + "\noutput=../out\nlibraryPaths=../out\n");
        make("engine", "type=" + type + "\noutput=../out\nlibraryPaths=../out\n");
        use({ "base", "engine" });
        auto settings = m_project->getBuildSettings();
        settings.targets.front().settings.libraryPaths = { "../out" };
        m_project->setBuildSettings(settings);
        EXPECT_TRUE(build().StartsWith("Build done")) << type;
        EXPECT_EQ(build(), "Up to date") << type << log();
        // Others in there still count.
        write("../out/libother.a", type.c_str());
        EXPECT_EQ(build(), "Build done") << type;
        EXPECT_EQ(build(), "Up to date") << type;
        write("../engine/engine.bas", ("'" + type).c_str());
        EXPECT_EQ(build(), "Build done: 1 file compiled") << type;
        EXPECT_EQ(build(), "Up to date") << type;
    }
}

TEST_F(ProjectDependencyTests, TwoProjectsWriteTheSameFile) {
    const auto problem = [&] {
        const BuildAnswers answers;
        compiler().compile();
        EXPECT_TRUE(finish());
        EXPECT_EQ(steps(), "");
        return answers.log();
    };
    const auto isAbout = [&](const wxString& text, const fs::path& file, const wxString& first, const wxString& second) {
        const auto pathOf = [&](const wxString& name) { return "\n" + toWxString(m_dir / toFsPath(name) / toFsPath(name + ".fbp")); };
        return text.StartsWith("Two projects make the same file \"" + toWxString(file) + "\"") && text.Contains("\n" + pathOf(first) + pathOf(second));
    };
    make("base", "type=staticLibrary\nname=Common\noutput=../lib\n");
    make("engine", "type=staticLibrary\nname=common\noutput=../lib\n");
    use({ "base", "engine" });
#ifdef __WXMSW__
    auto text = problem();
    EXPECT_TRUE(isAbout(text, m_dir / "lib" / "libCommon.a", "base", "engine") || isAbout(text, m_dir / "lib" / "libcommon.a", "engine", "base")) << text;
#else
    wxString text;
#endif
    make("base", "type=dynamicLibrary\nname=core\noutput=bin\n");
    make("engine", "type=dynamicLibrary\nname=core\noutput=bin\n");
    use({ "base", "engine" });
    text = problem();
    EXPECT_TRUE(isAbout(text, m_root / "core.dll", "base", "engine") || isAbout(text, m_root / "core.dll", "engine", "base")) << text;

    make("engine", "type=dynamicLibrary\nname=demo\noutput=bin\n"); // the program itself is a library with that name
    use({ "engine" });
    auto settings = m_project->getBuildSettings();
    settings.type = BuildSettings::OutputType::DynamicLibrary;
    m_project->setBuildSettings(settings);
    text = problem();
    EXPECT_TRUE(isAbout(text, m_root / "demo.dll", "demo", "engine")) << text;

    // One library that two others use, all in one folder, is no problem.
    make("base", "type=dynamicLibrary\noutput=../out\n");
    make("engine", "type=dynamicLibrary\noutput=../out\n", "base");
    use({ "engine", "base" });
    EXPECT_TRUE(build().StartsWith("Build done"));
}

TEST_F(ProjectDependencyTests, CompileFileSavesFilesOfDependencies) {
    build(); // so the compiler has told its system
    auto& workspace = m_ctx->getWorkspaceManager();
    workspace.openFile(m_dir / "base" / "base.bas")->getEditor()->SetText("'typed");
    workspace.openFile(m_root / "main.bas");
    {
        const DialogAnswer no(wxID_NO);
        compiler().compileFile();
        EXPECT_EQ(no.count(), 1);
    }
    const BuildAnswers yes;
    EXPECT_EQ(build(&CompilerManager::compileFile), "File compiled");
    EXPECT_EQ(read("../base/base.bas"), "'typed");
}

TEST_F(ProjectDependencyTests, DependenciesAreKeptUntilTheirFilesChange) {
    build();
    const auto kept = m_project->getDependencies();
    EXPECT_EQ(build(), "Up to date");
    EXPECT_EQ(m_project->getDependencies(), kept);
    make("base", "type=staticLibrary\npublicDefines=BASE MORE\n");
    EXPECT_EQ(build(), "Build done: 4 files compiled"); // all but base.bas
    EXPECT_NE(m_project->getDependencies(), kept);
}

TEST_F(ProjectDependencyTests, FoldersOnOtherComputersAreNotSearched) {
    // `//?/C:/...` looks like a network path, but works everywhere on Windows, and `//tmp` elsewhere.
#ifdef __WXMSW__
    const wxString prefix = "//?/";
#else
    const wxString prefix = "/";
#endif
    fs::create_directories(m_dir / "far");
    write("../far/far.bi", "");
    const auto remote = prefix + wxString::FromUTF8(toUtf8(m_dir / "far"));
    make("base", ("type=staticLibrary\npublicIncludes=\"" + remote + "\" .\n").utf8_string());
    auto settings = m_project->getBuildSettings();
    settings.targets.front().settings.includes = { remote };
    settings.targets.front().settings.flags = "-i \"" + remote + "\"";
    m_project->setBuildSettings(settings);
    m_project->loadDependencies();
    auto* doc = m_ctx->getWorkspaceManager().openFile(m_root / "main.bas");
    EXPECT_EQ(documents().openInclude(*doc, "far.bi"), nullptr);
    write("../base/near.bi", "");
    EXPECT_NE(documents().openInclude(*doc, "near.bi"), nullptr);
    // fbc gets them.
    documents().setActive(doc);
    ASSERT_NE(build(), "");
    auto program = wxString::FromUTF8(portable(read("demo.exe")));
    EXPECT_EQ(program.Replace(remote, ""), 3) << program;
}

TEST_F(ProjectDependencyTests, StopDuringADependency) {
    write("../engine/engine.bas", "'wait");
    compiler().compileAndRun();
    ASSERT_TRUE(waitFor("../engine/engine.bas"));
    ASSERT_TRUE(pumpUntil([&] { return status() == "engine: Compiling 1 of 1: engine.bas"; })) << status();
    EXPECT_TRUE(m_ctx->getCommandManager().find(+CommandId::KillProcess)->enabled);
    EXPECT_EQ(commands(), "");
    compiler().killProcess();
    ASSERT_TRUE(finish());
    EXPECT_EQ(outcome(), "Build stopped: 1 file compiled");
    pump(100);
    EXPECT_EQ(steps(), "compile base.bas,link,compile engine.bas,");
    EXPECT_EQ(lastRun(), "");
    write("../engine/engine.bas", "");
    EXPECT_EQ(build(), "Build done: 4 files compiled");
}

TEST_F(ProjectDependencyTests, StopBetweenTwoProjects) {
    // As the user can do it at any time, try many. The build must end, and the next one be complete.
    for (int delay = 0; delay < 400; delay += 40) {
        write("../base/base.bas", ("'" + std::to_string(delay)).c_str());
        compiler().compile();
        pump(delay);
        compiler().killProcess();
        ASSERT_TRUE(finish());
        const auto result = build();
        EXPECT_TRUE(result == "Up to date" || result.StartsWith("Build done")) << result;
        EXPECT_EQ(build(), "Up to date");
    }
}

TEST_F(ProjectDependencyTests, ProjectIsClosedDuringADependency) {
    write("../base/base.bas", "'wait");
    compiler().compileAndRun();
    ASSERT_TRUE(waitFor("../base/base.bas"));
    ASSERT_TRUE(m_ctx->getWorkspaceManager().closeProject());
    open();
    ASSERT_TRUE(finish());
    letGo("../base/base.bas");
    pump(100);
    EXPECT_EQ(steps(), "compile base.bas,");
    EXPECT_EQ(lastRun(), "");
    write("../base/base.bas", "");
    EXPECT_EQ(build(), "Build done: 5 files compiled");
}

TEST_F(ProjectDependencyTests, FbideEndsDuringADependency) {
    write("../base/base.bas", "'wait");
    compiler().compile();
    ASSERT_TRUE(waitFor("../base/base.bas")); // TearDown closes the window
}

TEST_F(ProjectDependencyTests, SettingsChangeDuringADependency) {
    write("../base/base.bas", "'wait");
    compiler().compile();
    ASSERT_TRUE(waitFor("../base/base.bas"));
    use({}); // the build goes on with the ones it has
    letGo("../base/base.bas");
    ASSERT_TRUE(finish());
    EXPECT_EQ(outcome(), "Build stopped");
    EXPECT_TRUE(messages().Contains("settings of the project were changed")) << messages();
    EXPECT_EQ(steps(), "compile base.bas,link,");
    EXPECT_EQ(build(), "Build done: 3 files compiled");
}

TEST_F(ProjectDependencyTests, CommandsOfAll) {
    make("base", "type=staticLibrary\nbefore=echo base>>order.txt\n");
    make("engine", "type=staticLibrary\nafter=echo engine>>order.txt\n", "base");
    setCommands(kBefore, {});
    EXPECT_EQ(build(), "Build done: 5 files compiled");
    const auto done = steps();
    EXPECT_TRUE(done.starts_with("base,compile base.bas,link,compile engine.bas,link,engine,before,compile ")) << done;
    EXPECT_EQ(build(), "Up to date");

    make("base", "type=staticLibrary\nbefore=exit 3\n");
    EXPECT_TRUE(build().StartsWith("The command before the build failed with exit code 3"));
    EXPECT_EQ(steps(), "base,before,");
}

TEST_F(ProjectDependencyTests, SaysWhyADependencyCannotBeBuilt) {
    const auto problem = [&] {
        const BuildAnswers answers;
        compiler().compile();
        EXPECT_TRUE(finish());
        EXPECT_EQ(steps(), "");
        return answers.log();
    };
    const auto pathOf = [&](const char* name) { return toWxString(m_dir / name / (std::string(name) + ".fbp")); };
    make("engine", "type=staticLibrary\nflags=-c\n", "base");
    EXPECT_TRUE(problem().StartsWith("engine:\n\nThe compiler flag \"-c\""));
    make("engine", "", "base"); // a program
    std::ofstream(m_dir / "engine" / "engine.fbp", std::ios::app) << "[files]\nk5Rb9nW=other.bas\n";
    std::ofstream(m_dir / "engine" / "other.bas") << "";
    EXPECT_TRUE(problem().StartsWith("engine:\n\nIt is not clear which file is the main file"));

    make("base", "type=staticLibrary\n", "engine");
    make("engine", "type=staticLibrary\n", "base");
    const auto loop = problem();
    EXPECT_TRUE(loop.StartsWith("These projects use each other")) << loop;
    EXPECT_TRUE(loop.Contains(pathOf("engine") + "\n" + pathOf("base") + "\n" + pathOf("engine"))) << loop;

    fs::remove(m_dir / "base" / "base.fbp");
    const auto missing = problem();
    EXPECT_TRUE(missing.StartsWith("The project \"" + pathOf("engine") + "\" uses \"" + pathOf("base") + "\"")) << missing;

    // It doesn't matter for anything but a build.
    const BuildAnswers answers;
    ASSERT_TRUE(m_ctx->getWorkspaceManager().closeProject());
    open();
    m_ctx->getWorkspaceManager().openFile(m_root / "main.bas");
    pump(300);
    EXPECT_EQ(answers.log(), "");
    make("base", "type=staticLibrary\n"); // there again
    EXPECT_EQ(build(), "Build done: 5 files compiled");
}

TEST_F(ProjectDependencyTests, OtherFbideBuildsADependency) {
    const auto lock = lockBuildFolder(m_dir / "base" / ".fbide" / "build" / "q7Lm2Xc");
    const BuildAnswers answers;
    build();
    EXPECT_TRUE(answers.log().StartsWith("base:\n\nAnother FBIde")) << answers.log();
    EXPECT_EQ(steps(), "");
}

TEST_F(ProjectDependencyTests, UnsavedFilesOfAllAreSaved) {
    std::ofstream(m_dir / "alone.bas") << "";
    auto& workspace = m_ctx->getWorkspaceManager();
    auto* alone = workspace.openFile(m_dir / "alone.bas");
    auto* base = workspace.openFile(m_dir / "base" / "base.bas");
    alone->getEditor()->SetText("'x");
    base->getEditor()->SetText("'typed");
    workspace.openFile(m_root / "main.bas");
    {
        const DialogAnswer no(wxID_NO);
        build();
        EXPECT_EQ(no.count(), 1);
        EXPECT_TRUE(base->isModified());
        EXPECT_EQ(steps(), "");
    }
    const BuildAnswers yes;
    EXPECT_EQ(build(), "Build done: 5 files compiled");
    EXPECT_EQ(read("../base/base.bas"), "'typed");
    EXPECT_FALSE(alone->isModified());
}

TEST_F(ProjectDependencyTests, DynamicLibraryAndProgram) {
    make("engine", "type=dynamicLibrary\noutput=bin\n", "base");
    make("tool", "");
    use({ "engine", "tool" });
    auto settings = m_project->getBuildSettings();
    settings.targets.front().settings.output = "out";
    m_project->setBuildSettings(settings);
    EXPECT_EQ(build(), "Build done: 6 files compiled");
    EXPECT_TRUE(fs::exists(m_dir / "tool" / "tool.exe"));
    EXPECT_TRUE(fs::exists(m_root / "out" / "engine.dll"));
    const auto program = portable(read("out/demo.exe"));
    EXPECT_NE(program.find("\n../engine/bin/libengine.dll.a\n"), std::string::npos) << program;
    EXPECT_EQ(program.find("libbase.a"), std::string::npos) << program;
    EXPECT_EQ(program.find("tool"), std::string::npos) << program;
    EXPECT_EQ(build(), "Up to date");
    fs::remove(m_root / "out" / "engine.dll");
    EXPECT_EQ(build(), "Up to date");
    EXPECT_TRUE(fs::exists(m_root / "out" / "engine.dll"));
}

TEST_F(ProjectDependencyTests, OneCall) {
    make("base", "type=staticLibrary\nmethod=oneCall\n");
    setOneCall();
    EXPECT_EQ(build(), "Build done"); // the number of files isn't known
    EXPECT_EQ(steps(), "link,compile engine.bas,link,link,");
    EXPECT_EQ(build(&CompilerManager::compileAndRun), "");
    EXPECT_EQ(steps(), "link,link,");
    EXPECT_NE(lastRun(), "");
}

TEST_F(ProjectDependencyTests, LogNamesTheProjects) {
    build();
    auto text = log();
    const auto base = text.Find("base.fbp");
    const auto engine = text.Find("engine.fbp");
    EXPECT_TRUE(base != wxNOT_FOUND && base < engine && engine < text.Find("demo.fbp")) << text;
    EXPECT_EQ(text.Replace("Build done", ""), 1) << text;
}

// --- the projects that the open one uses, in the tree ----------------------------

/// `demo` uses `engine`, which uses `base`. The files of these two have the same id, like in a copied project.
class ProjectUsedTests : public ProjectDependencyTests {
protected:
    enum Top : int {
        Demo,
        Engine,
        Base,
    };

    [[nodiscard]] auto workspace() const -> WorkspaceManager& { return m_ctx->getWorkspaceManager(); }
    [[nodiscard]] auto file(const std::string& name) const -> fs::path { return m_dir / name / (name + ".fbp"); }
    [[nodiscard]] auto source(const std::string& name) const -> fs::path { return m_dir / name / (name + ".bas"); }

    /// The project with this name that the tree shows, or null.
    [[nodiscard]] auto used(const wxString& name) const -> Project* {
        const auto projects = workspace().getProjects();
        const auto found = std::ranges::find(projects, name, &Project::getName);
        return found != projects.end() ? *found : nullptr;
    }

    /// The names of all projects as the tree shows them, with their content when that isn't `name.bas` only.
    [[nodiscard]] auto tops() const -> wxString {
        wxString result;
        for (int index = 0; top(index).IsOk(); index++) {
            const auto name = m_tree->GetItemText(top(index));
            const auto content = outline(top(index));
            result += (index == 0 ? "" : " | ") + name + (content == name + ".bas" ? wxString {} : "[" + content + "]");
        }
        result.Replace("\\", "/");
        return result;
    }
    static constexpr auto kDemo = "Demo[lib src[net[socket.bas] util.bas] main.bas]";

    /// The first item below that of a project.
    [[nodiscard]] auto firstOf(const int index) const -> wxTreeItemId {
        wxTreeItemIdValue cookie = nullptr;
        return m_tree->GetFirstChild(top(index), cookie);
    }
    void doubleClick(const wxTreeItemId item) const {
        wxTreeEvent event(wxEVT_TREE_ITEM_ACTIVATED, m_tree, item);
        m_tree->ProcessWindowEvent(event);
    }
    /// The user comes back from another program.
    void comeBack() const {
        wxActivateEvent event(wxEVT_ACTIVATE_APP, true);
        wxTheApp->ProcessEvent(event);
    }
    /// Close all and open it again.
    void reopen() {
        ASSERT_TRUE(workspace().closeProject());
        EXPECT_EQ(documents().getCount(), 0U);
        EXPECT_TRUE(workspace().getProjects().empty());
        open();
    }
    /// Write a file below the folder with all projects.
    void put(const std::string& path, const std::string& text) const {
        fs::create_directories((m_dir / path).parent_path());
        std::ofstream(m_dir / path, std::ios::binary) << text;
    }
    /// Use the projects in these files, with paths from the open one.
    void useFiles(const std::vector<wxString>& paths) const {
        auto settings = m_project->getBuildSettings();
        settings.dependencies.clear();
        for (const auto& path : paths) {
            settings.dependencies.push_back({ .id = BuildDependency::Id::generate(), .path = path });
        }
        m_project->setBuildSettings(settings);
    }
    /// Open the used project of this item by itself, in place of the open one.
    void openByItself(const int index) {
        choose(top(index), FileActions::OwnerFirst + static_cast<int>(Action::Settings) + 1);
        pump(50);
        m_project = workspace().getProject();
        m_tree = findTree(m_ctx->getUIManager().getMainFrame());
    }

    /// The files with a tab, relative to the folder with all projects. A standalone one has a `*`, a changed one a `!`.
    [[nodiscard]] auto tabs() const -> std::string {
        std::string result;
        for (const auto* doc : documents().documentsInTabOrder()) {
            result += (result.empty() ? "" : " ") + std::string(doc->getNode() == nullptr ? "*" : "") + (doc->isModified() ? "!" : "")
                    + doc->getFilePath().lexically_relative(m_dir).generic_string();
        }
        return result;
    }
};

TEST_F(ProjectUsedTests, TreeShowsEachOnce) {
    EXPECT_EQ(tops(), wxString(kDemo) + " | engine | base");
    EXPECT_TRUE(m_tree->IsExpanded(top(Demo)));
    EXPECT_FALSE(m_tree->IsExpanded(top(Engine)));
    EXPECT_EQ(m_tree->GetItemImage(top(Engine)), FileIcons::file("x.fbp"));
    EXPECT_FALSE(m_tree->GetItemTextColour(firstOf(Engine)).IsOk()); // is compiled

    // Its own ones come first, by path, and the loop doesn't matter here.
    make("tool", "", "base");
    make("base", "type=staticLibrary\n", "engine");
    use({ "tool", "engine" });
    EXPECT_EQ(tops(), wxString(kDemo) + " | engine | tool | base");
    m_tree->Expand(top(Engine));
    reopen();
    EXPECT_EQ(tops(), wxString(kDemo) + " | engine | tool | base");
    EXPECT_TRUE(m_tree->IsExpanded(top(Engine)));
    use({ "tool" });
    EXPECT_EQ(tops(), wxString(kDemo) + " | tool | base | engine");
    EXPECT_TRUE(m_tree->IsExpanded(top(3)));
    EXPECT_FALSE(m_tree->IsExpanded(top(1)));
    use({});
    EXPECT_EQ(tops(), kDemo);
    EXPECT_EQ(workspace().getProjects(), std::vector { m_project });
}

TEST_F(ProjectUsedTests, OneThatCannotBeLoaded) {
    fs::rename(m_dir / "base", m_dir / "away");
    make("engine", "type=staticLibrary\n", "base");
    use({});
    auto settings = m_project->getBuildSettings();
    settings.dependencies = { { .id = BuildDependency::Id::generate(), .path = "../engine/engine.fbp" }, { .id = BuildDependency::Id::generate(), .path = "//server/far/far.fbp" } };
    m_project->setBuildSettings(settings);
    EXPECT_EQ(tops(), wxString(kDemo) + " | engine | //server/far/far.fbp[] | ../base/base.fbp[]");
    EXPECT_EQ(m_tree->GetItemImage(top(3)), FileIcons::missing(false));
    EXPECT_TRUE(m_tree->GetItemTextColour(top(3)).IsOk());
    {
        const DialogAnswer ok(wxID_OK);
        doubleClick(top(3));
        EXPECT_EQ(ok.count(), 1);
        EXPECT_TRUE(ok.text().StartsWith("The project \"" + toWxString(file("engine")) + "\" uses \"" + toWxString(file("base")) + "\"")) << ok.text();
        doubleClick(top(2));
        EXPECT_EQ(ok.count(), 2);
        EXPECT_TRUE(ok.text().Contains("another computer")) << ok.text();
        choose(top(3), Action::Rename); // there is nothing to work with
        choose(top(3), Action::Remove);
        EXPECT_EQ(m_tree->GetEditControl(), nullptr);
        EXPECT_EQ(ok.count(), 2);
    }
    fs::rename(m_dir / "away", m_dir / "base"); // there again
    comeBack();
    EXPECT_EQ(tops(), wxString(kDemo) + " | engine | //server/far/far.fbp[] | base");
}

TEST_F(ProjectUsedTests, FilesAndFoldersAreEdited) {
    const auto stored = [&](const char* name) { return read((std::string("../") + name + "/" + name + ".fbp").c_str()); };
    const auto demo = read("demo.fbp");
    choose(top(Engine), Action::AddSourceFile);
    enter("more");
    EXPECT_EQ(tops(), wxString(kDemo) + " | engine[engine.bas more.bas] | base");
    EXPECT_EQ(tabs(), "engine/more.bas");
    EXPECT_EQ(documents().getActive()->getProject(), used("engine"));
    EXPECT_NE(stored("engine").find("=more.bas\n"), std::string::npos);
    // The build and IntelliSense have it at once.
    EXPECT_NE(static_cast<const Project&>(workspace().getBuildProject(*used("engine"))).findByPath(m_dir / "engine" / "more.bas"), nullptr);

    choose(top(Engine), Action::AddFolder);
    enter("sub");
    EXPECT_EQ(tops(), wxString(kDemo) + " | engine[sub engine.bas more.bas] | base");
    const auto sub = firstOf(Engine);
    const auto more = m_tree->GetLastChild(top(Engine));
    choose(more, Action::Rename);
    enter("other.bas");
    EXPECT_EQ(tabs(), "engine/other.bas");
    drag(m_tree->GetLastChild(top(Engine)), sub);
    EXPECT_EQ(tops(), wxString(kDemo) + " | engine[sub[other.bas] engine.bas] | base");
    EXPECT_EQ(tabs(), "engine/sub/other.bas");
    EXPECT_TRUE(fs::exists(m_dir / "engine" / "sub" / "other.bas"));

    choose(m_tree->GetLastChild(top(Engine)), Action::ExcludeFromBuild);
    EXPECT_NE(stored("engine").find("build=no"), std::string::npos) << stored("engine");
    choose(top(Engine), Action::Rename);
    enter("The Engine");
    EXPECT_EQ(m_tree->GetItemText(top(Engine)), "The Engine");
    EXPECT_NE(stored("engine").find("name=The Engine\n"), std::string::npos);

    const DialogAnswer fromProject(wxID_YES);
    choose(firstOf(Engine), Action::Remove);
    EXPECT_EQ(outline(top(Engine)), "engine.bas");
    EXPECT_EQ(tabs(), "");
    EXPECT_TRUE(fs::exists(m_dir / "engine" / "sub" / "other.bas"));
    EXPECT_EQ(read("demo.fbp"), demo);
    EXPECT_FALSE(fs::exists(m_dir / "engine" / ".fbide"));
}

TEST_F(ProjectUsedTests, NothingIsDraggedToAnotherProject) {
    m_tree->Expand(top(Engine));
    m_tree->Expand(top(Base));
    for (const auto target : { top(Engine), firstOf(Engine), top(Base) }) {
        drag(item("main.bas"), target);
        beginDrag(firstOf(Base));
        sendMouse(wxEVT_MOTION, positionOf(target));
        EXPECT_EQ(marked(), "");
        sendMouse(wxEVT_LEFT_UP, positionOf(target));
    }
    drag(firstOf(Engine), item("src"));
    EXPECT_EQ(tops(), wxString(kDemo) + " | engine | base");
    m_tree->Expand(item("src"));
    drag(item("src/util.bas"), top(Demo));
    EXPECT_EQ(outline(), "lib src[net[socket.bas]] main.bas util.bas");
}

TEST_F(ProjectUsedTests, OpenProjectIsTheOneToBuild) {
    make("base", "type=staticLibrary\ndefines=INSIDE\n");
    auto settings = useTargets();
    settings.targets.front().settings.defines = { "OUTSIDE" };
    settings.dependencies = { { .id = BuildDependency::Id::generate(), .path = "../engine/engine.fbp" } };
    m_project->setBuildSettings(settings);
    build();
    const auto offeredBefore = offered();
    EXPECT_EQ(offeredBefore, "[Debug] Release");
    doubleClick(firstOf(Base));
    EXPECT_EQ(tabs(), "base/base.bas");
    EXPECT_EQ(documents().getActive()->getProject(), used("base"));
    EXPECT_EQ(offered(), offeredBefore);
    EXPECT_EQ(commands(), "cbr");
    EXPECT_EQ(workspace().getActiveProject(), m_project);
    EXPECT_EQ(build(), "Up to date");

    std::ignore = steps();
    EXPECT_EQ(build(&CompilerManager::compileFile), "File compiled");
    EXPECT_EQ(steps(), "compile base.bas,");
    const auto text = log();
    EXPECT_TRUE(text.Contains("INSIDE")) << text;
    EXPECT_FALSE(text.Contains("OUTSIDE")) << text;

    write("../base/inner.bi", "");
    auto* base = documents().getActive();
    EXPECT_NE(documents().openInclude(*base, "inner.bi"), nullptr);
    documents().setActive(base);
    EXPECT_EQ(build(&CompilerManager::compileAndRun), "");
    EXPECT_NE(lastRun(), "");
    build(&CompilerManager::clean);
    EXPECT_FALSE(fs::exists(program()));
    EXPECT_TRUE(fs::exists(m_dir / "base" / "libbase.a"));
}

TEST_F(ProjectUsedTests, AnotherOneIsChosenToBuild) {
    const auto projects = [&] { return combos().size() == 2 ? entries(*combos().front()) : wxString {}; };
    const auto pick = [&](const std::size_t dropdown, const int index) {
        auto* combo = combos().at(dropdown);
        combo->SetSelection(index);
        wxCommandEvent event(wxEVT_COMBOBOX, combo->GetId());
        event.SetInt(index);
        combo->ProcessWindowEvent(event);
    };
    use({});
    EXPECT_EQ(combos().size(), 1U);
    make("tool", "[targets]\nq7Lm2Xc=Release\nu8Kd4Wm=debug\n[targets/q7Lm2Xc]\ndefines=TOOL\n[targets/u8Kd4Wm]\ndefines=TOOL\n", "base");
    auto settings = useTargets();
    settings.dependencies = { { .id = BuildDependency::Id::generate(), .path = "../engine/engine.fbp" }, { .id = BuildDependency::Id::generate(), .path = "../tool/tool.fbp" } };
    m_project->setBuildSettings(settings);
    m_project->setParameters("demo");
    EXPECT_EQ(projects(), "[Demo] engine tool base");
    EXPECT_FALSE(workspace().hasOwnOptions(*used("tool")));

    // Its targets are offered, and the first time that with the same name is chosen.
    pick(0, 2);
    EXPECT_EQ(projects(), "Demo engine [tool] base");
    EXPECT_EQ(workspace().getProjectToBuild(), used("tool"));
    EXPECT_TRUE(workspace().hasOwnOptions(*used("tool")));
    EXPECT_EQ(offered(), "Release [debug]");
    std::ignore = steps();
    EXPECT_EQ(build(), "Build done: 2 files compiled");
    EXPECT_EQ(steps(), "compile base.bas,link,compile tool.bas,link,");
    EXPECT_FALSE(fs::exists(program()));

    // It has its own target and parameters.
    pick(1, 0);
    EXPECT_EQ(offered(), "[Release] debug");
    EXPECT_EQ(m_project->getTarget().name, "Debug");
    workspace().getActiveProject()->setParameters("tool");
    EXPECT_EQ(build(&CompilerManager::rebuild), "Build done: 1 file compiled");
    EXPECT_EQ(build(&CompilerManager::compileAndRun), "");
    EXPECT_NE(lastRun().find("\ntool\n"), std::string::npos) << lastRun();

    // Files are compiled as in the build of the chosen one, or else of the open one.
    workspace().openFile(source("tool"));
    EXPECT_EQ(build(&CompilerManager::compileFile), "File compiled");
    EXPECT_TRUE(log().Contains("TOOL")) << log();
    EXPECT_EQ(&workspace().getBuildRoot(*used("base")), used("tool"));
    EXPECT_EQ(&workspace().getBuildRoot(*used("engine")), m_project);
    workspace().openFile(m_root / "main.bas");
    EXPECT_EQ(build(&CompilerManager::compileFile), "File compiled");
    EXPECT_FALSE(log().Contains("TOOL")) << log();
    EXPECT_EQ(commands(), "cbr");
    EXPECT_EQ(build(), "Up to date");
    build(&CompilerManager::clean);
    EXPECT_FALSE(fs::exists(m_dir / "tool" / "tool.exe"));

    reopen();
    EXPECT_EQ(projects(), "Demo engine [tool] base");
    EXPECT_EQ(offered(), "[Release] debug");
    pick(0, 1);
    EXPECT_EQ(commands(), "c"); // a library
    EXPECT_EQ(offered(), "[Default]");
    pick(0, 0);
    EXPECT_EQ(offered(), "[Debug] Release");
    EXPECT_EQ(m_project->getParameters(), "demo");

    // The open one takes its place when it is gone.
    pick(0, 2);
    use({ "engine" });
    EXPECT_EQ(projects(), "[Demo] engine base");
    EXPECT_EQ(workspace().getActiveProject(), m_project);
    use({});
    EXPECT_EQ(combos().size(), 1U);
    EXPECT_EQ(offered(), "[Debug] Release");
}

TEST_F(ProjectUsedTests, ChosenOneLeavesDuringItsBuild) {
    write("../engine/engine.bas", "'wait");
    choose(top(Engine), +CommandId::Compile);
    EXPECT_EQ(workspace().getProjectToBuild(), used("engine"));
    ASSERT_TRUE(waitFor("../engine/engine.bas"));
    EXPECT_EQ(buttons(), "compile (off) run (off) ");
    workspace().setProjectToBuild(*m_project); // the build goes on
    letGo("../engine/engine.bas");
    ASSERT_TRUE(finish());
    EXPECT_EQ(outcome(), "Build done: 2 files compiled");

    write("../engine/engine.bas", "'wait\n'again");
    fs::remove(m_dir / "engine" / "engine.bas.started");
    fs::remove(m_dir / "engine" / "engine.bas.go");
    choose(top(Engine), +CommandId::Compile);
    ASSERT_TRUE(waitFor("../engine/engine.bas"));
    use({});
    ASSERT_TRUE(finish());
    EXPECT_EQ(outcome(), "Build stopped");
}

#ifdef __WXMSW__
TEST_F(ProjectUsedTests, MenuOfAProjectBuildsIt) {
    // Reads the menu, and closes it.
    const auto menu = [&](const int index) {
        std::string result;
        const auto onOpen = [&](wxMenuEvent& event) {
            for (const auto* item : event.GetMenu()->GetMenuItems()) {
                if (item->IsSeparator()) {
                    break;
                }
                result += item->GetItemLabelText().ToStdString() + (item->IsEnabled() ? "|" : " (off)|");
            }
            ::PostMessageW(m_tree->GetHWND(), WM_CANCELMODE, 0, 0);
        };
        m_tree->Bind(wxEVT_MENU_OPEN, onOpen);
        wxTreeEvent event(wxEVT_TREE_ITEM_MENU, m_tree, top(index));
        m_tree->ProcessWindowEvent(event);
        m_tree->Unbind(wxEVT_MENU_OPEN, onOpen);
        return result;
    };
    EXPECT_EQ(menu(Demo), "Build|Build & Run|Run|Rebuild|Clean|");
    EXPECT_EQ(menu(Engine), "Build|Rebuild|Clean|"); // a library
    EXPECT_EQ(workspace().getProjectToBuild(), m_project);

    choose(top(Engine), +CommandId::Rebuild);
    ASSERT_TRUE(finish());
    EXPECT_EQ(outcome(), "Build done: 2 files compiled");
    EXPECT_EQ(workspace().getProjectToBuild(), used("engine"));
    choose(top(Engine), +CommandId::Clean);
    ASSERT_TRUE(finish());
    EXPECT_FALSE(fs::exists(m_dir / "engine" / "libengine.a"));
    choose(top(Demo), +CommandId::CompileAndRun);
    ASSERT_TRUE(finish());
    EXPECT_NE(lastRun(), "");
    EXPECT_EQ(workspace().getProjectToBuild(), m_project);
}
#endif

TEST_F(ProjectUsedTests, IntellisenseUsesTheSettingsOfItsProject) {
    use({});
    make("base", "type=staticLibrary\nincludes=inc\ndefines=INSIDE\n");
    fs::create_directories(m_dir / "base" / "inc");
    write("../base/inc/deep.bi", "Sub fromInclude()\nEnd Sub\n");
    write("../base/base.bas", "#include \"deep.bi\"\n#ifdef INSIDE\nSub inside()\nEnd Sub\n#endif\n"
                              "#ifdef OUTSIDE\nSub outside()\nEnd Sub\n#endif\n#ifdef MORE\nSub more()\nEnd Sub\n#endif\n");
    auto settings = m_project->getBuildSettings();
    settings.targets.front().settings.defines = { "OUTSIDE" };
    m_project->setBuildSettings(settings);
    use({ "engine" });
    const auto* doc = workspace().openFile(source("base"));
    ASSERT_NE(doc, nullptr);
    const auto becomes = [&](const std::string_view expected) {
        return pumpUntil([&] {
            std::string known;
            const auto table = doc->getSymbolTable();
            for (const auto* name : { "fromInclude", "inside", "outside", "more" }) {
                const bool found = table != nullptr && table->findDefinition(name, doc->getImportedTables()).has_value();
                known += found ? std::string(name) + " " : "";
            }
            return known == expected;
        });
    };
    EXPECT_TRUE(becomes("fromInclude inside "));
    auto changed = used("base")->getBuildSettings();
    changed.targets.front().settings.defines = { "MORE" };
    used("base")->setBuildSettings(changed); // its settings dialog
    EXPECT_TRUE(becomes("fromInclude more "));
}

TEST_F(ProjectUsedTests, MenuActsOnItsProject) {
    class Answer final : public wxModalDialogHook {
    public:
        Answer() { Register(); }
        wxString name;

    private:
        auto Enter(wxDialog* dialog) -> int override {
            if (const auto* field = dynamic_cast<wxTextCtrl*>(wxWindow::FindWindowByName("name", dialog))) {
                name = field->GetValue();
            }
            return wxID_NO; // delete, not only remove
        }
    } answer;
    choose(top(Base), Action::Settings);
    EXPECT_EQ(answer.name, "base");
    choose(firstOf(Base), Action::Remove);
    EXPECT_FALSE(fs::exists(source("base")));
    EXPECT_TRUE(fs::exists(source("engine"))); // has the same id
    EXPECT_EQ(tops(), wxString(kDemo) + " | engine | base[]");
}

TEST_F(ProjectUsedTests, TabsFollowTheirProjects) {
    useTargets();
    workspace().openFile(m_root / "main.bas");
    auto* doc = workspace().openFile(source("engine"));
    EXPECT_EQ(tabs(), "demo/main.bas *engine/engine.bas");
    EXPECT_EQ(offered(), "[Debug] Release");
    doc->getEditor()->SetText("'typed");
    use({ "engine" });
    EXPECT_EQ(tabs(), "demo/main.bas !engine/engine.bas");
    EXPECT_EQ(documents().getActive(), doc);
    EXPECT_EQ(doc->getProject(), used("engine"));
    EXPECT_EQ(offered(), "[Debug] Release");
    EXPECT_EQ(commands(), "cbr");

    // Nothing is lost when the open project doesn't use it any more.
    const DialogAnswer none(wxID_CANCEL);
    use({});
    EXPECT_EQ(tabs(), "demo/main.bas *!engine/engine.bas");
    EXPECT_EQ(doc->getEditor()->GetText(), "'typed");
    EXPECT_EQ(offered(), "[Debug] Release");
    ASSERT_TRUE(documents().saveFile(*doc));
    EXPECT_EQ(read("../engine/engine.bas"), "'typed");
    EXPECT_EQ(none.count(), 0);
}

TEST_F(ProjectUsedTests, FileOfTwoProjectsBelongsToTheFirst) {
    // The folder of `inner` is in that of the open project.
    fs::create_directories(m_root / "src" / "inner");
    write("src/inner/part.bas", "'part");
    write("src/inner/inner.fbp", "format=1\nname=inner\n[files]\nk4Rb9nW=part.bas\n[options/k4Rb9nW]\nencoding=UTF-16-LE\n");
    auto settings = m_project->getBuildSettings();
    settings.dependencies = { { .id = BuildDependency::Id::generate(), .path = "src/inner/inner.fbp" } };
    m_project->setBuildSettings(settings);
    doubleClick(firstOf(1));
    auto* doc = documents().getActive();
    ASSERT_NE(doc, nullptr);
    EXPECT_EQ(doc->getProject(), used("inner"));
    doc->getEditor()->SetText("'typed");
    pump(700); // the encoding of the file is another one now
    const auto stored = read("src/inner/inner.fbp");

    ASSERT_TRUE(m_project->addExisting(m_root / "src" / "inner" / "part.bas").has_value());
    EXPECT_EQ(doc->getProject(), m_project);
    EXPECT_EQ(tabs(), "!demo/src/inner/part.bas");
    doubleClick(firstOf(1)); // the other place shows the same tab
    EXPECT_EQ(tabs(), "!demo/src/inner/part.bas");
    workspace().saveProjectSession();
    EXPECT_EQ(read("src/inner/inner.fbp"), stored);
    ASSERT_TRUE(documents().saveFile(*doc));

    ASSERT_TRUE(workspace().renamePath(m_root / "src" / "inner" / "part.bas", "piece.bas"));
    EXPECT_EQ(outline(top(1)), "piece.bas");
    EXPECT_NE(read("src/inner/inner.fbp").find("=piece.bas"), std::string::npos);
    EXPECT_EQ(tabs(), "demo/src/inner/piece.bas");
    m_tree->Expand(item("src"));
    drag(item("src/inner"), item("lib")); // the project moves too
    EXPECT_EQ(tops(), "Demo[lib[inner[piece.bas]] src[net[socket.bas] util.bas] main.bas] | inner[piece.bas]");
    EXPECT_EQ(m_project->getBuildSettings().dependencies[0].path, "lib/inner/inner.fbp");
    EXPECT_NE(read("demo.fbp").find("=lib/inner/inner.fbp"), std::string::npos);
    ASSERT_TRUE(workspace().deletePath(m_root / "lib" / "inner" / "piece.bas", [&] { return fs::remove(m_root / "lib" / "inner" / "piece.bas"); }));
    EXPECT_EQ(tops(), "Demo[lib[inner] src[net[socket.bas] util.bas] main.bas] | inner[]");
    EXPECT_EQ(tabs(), "");
}

TEST_F(ProjectUsedTests, SessionHasTheFilesOfAll) {
    ASSERT_TRUE(used("base")->addFolder(nullptr, "deep").has_value());
    ASSERT_TRUE(used("base")->addFile(used("base")->findByPath(m_dir / "base" / "deep"), "own.bas").has_value());
    write("../base/deep/own.bas", "'1\n'2\n'3\n'4\n");
    workspace().openFile(m_dir / "base" / "deep" / "own.bas")->getEditor()->GotoPos(6);
    workspace().openFile(source("engine"));
    workspace().openFile(source("base")); // has the same id, so only the one before it comes back
    workspace().openFile(m_root / "main.bas");
    documents().setActive(documents().findByPath(m_dir / "base" / "deep" / "own.bas"));
    m_tree->Expand(top(Base));
    m_tree->Expand(firstOf(Base));
    m_tree->SelectItem(m_tree->GetLastChild(firstOf(Base)));
    reopen();
    EXPECT_EQ(tabs(), "base/deep/own.bas engine/engine.bas demo/main.bas");
    ASSERT_NE(documents().getActive(), nullptr);
    EXPECT_EQ(documents().getActive()->getFilePath(), m_dir / "base" / "deep" / "own.bas");
    EXPECT_EQ(documents().getActive()->getEditor()->GetCurrentPos(), 6);
    EXPECT_FALSE(m_tree->IsExpanded(top(Engine)));
    EXPECT_TRUE(m_tree->IsExpanded(top(Base)));
    EXPECT_TRUE(m_tree->IsExpanded(firstOf(Base)));
    EXPECT_EQ(selected(), "own.bas");
    EXPECT_TRUE(fs::exists(m_root / ".fbide" / "session.ini"));
    EXPECT_FALSE(fs::exists(m_dir / "base" / ".fbide"));
    EXPECT_FALSE(fs::exists(m_dir / "engine" / ".fbide"));
}

TEST_F(ProjectUsedTests, ChangedOutside) {
    auto* doc = workspace().openFile(source("engine"));
    doc->getEditor()->SetText("'typed");
    const auto change = [&](const char* name) {
        std::ofstream(file("engine"), std::ios::app) << "; by another program\n[files]\nm5Rb9nW=" << name << "\n";
        ASSERT_TRUE(used("engine")->addFile(nullptr, wxString("my") + name).has_value());
    };
    {
        const DialogAnswer load(wxID_NO);
        change("one.bas");
        ASSERT_TRUE(pumpUntil([&] { return load.count() == 1; }));
        EXPECT_TRUE(load.text().Contains(toWxString(file("engine")))) << load.text();
        EXPECT_EQ(outline(top(Engine)), "engine.bas one.bas");
        EXPECT_EQ(tabs(), "!engine/engine.bas");
        EXPECT_EQ(doc->getProject(), used("engine"));
        EXPECT_EQ(workspace().getProject(), m_project);
        pump(700);
        EXPECT_EQ(load.count(), 1);
    }
    const DialogAnswer overwrite(wxID_YES);
    change("two.bas");
    ASSERT_TRUE(pumpUntil([&] { return overwrite.count() == 1; }));
    EXPECT_EQ(outline(top(Engine)), "engine.bas mytwo.bas one.bas");
    EXPECT_NE(read("../engine/engine.fbp").find("=mytwo.bas\n"), std::string::npos);
    EXPECT_NE(static_cast<const Project&>(workspace().getBuildProject(*used("engine"))).findByPath(m_dir / "engine" / "mytwo.bas"), nullptr);
    doc->markSaved();
}

TEST_F(ProjectUsedTests, RenamedOnDisk) {
    auto* doc = workspace().openFile(source("base"));
    const auto pathIn = [&](const wxString& name) { return used(name)->getBuildSettings().dependencies.at(0).path; };
    ASSERT_TRUE(workspace().renamePath(file("engine"), "motor.fbp"));
    EXPECT_EQ(pathIn("Demo"), "../engine/motor.fbp");
    ASSERT_TRUE(workspace().renamePath(m_dir / "base", "ground"));
    EXPECT_EQ(pathIn("engine"), "../ground/base.fbp");
    EXPECT_NE(read("../engine/motor.fbp").find("=../ground/base.fbp\n"), std::string::npos);
    EXPECT_EQ(doc->getProject(), used("base"));
    EXPECT_EQ(tabs(), "ground/base.bas");
    EXPECT_EQ(tops(), wxString(kDemo) + " | engine | base");
    EXPECT_EQ(m_project->getDependencies()->problems.size(), 0U);
    EXPECT_FALSE(fs::exists(m_dir / "base") || fs::exists(file("engine")));

    // The path from here to the others stays the same.
    ASSERT_TRUE(workspace().renamePath(m_root, "demo 2"));
    m_root = m_dir / "demo 2";
    EXPECT_EQ(pathIn("Demo"), "../engine/motor.fbp");
    EXPECT_EQ(tops(), wxString(kDemo) + " | engine | base");
    EXPECT_TRUE(build().StartsWith("Build done"));
}

TEST_F(ProjectUsedTests, DeletedOnDisk) {
    workspace().openFile(source("engine"))->getEditor()->SetText("'typed");
    workspace().openFile(source("base"));
    const auto remove = [&](const fs::path& path) {
        return workspace().deletePath(path, [&] { return fs::remove_all(path) > 0; });
    };
    ASSERT_TRUE(remove(file("base"))); // only the project file
    EXPECT_EQ(tops(), wxString(kDemo) + " | engine");
    EXPECT_EQ(tabs(), "!engine/engine.bas *base/base.bas");
    EXPECT_TRUE(used("engine")->getBuildSettings().dependencies.empty());
    ASSERT_TRUE(remove(m_dir / "engine"));
    EXPECT_EQ(tops(), kDemo);
    EXPECT_EQ(tabs(), "*base/base.bas");
    EXPECT_TRUE(m_project->getBuildSettings().dependencies.empty());
    EXPECT_EQ(read("demo.fbp").find("engine.fbp"), std::string::npos);
    pump(700);
    EXPECT_FALSE(fs::exists(m_dir / "engine") || fs::exists(file("base"))); // not written again
    EXPECT_EQ(workspace().getProject(), m_project);
}

TEST_F(ProjectUsedTests, ClosingAsksOnceForAll) {
    for (const auto& path : { source("engine"), m_root / "main.bas", source("base") }) {
        workspace().openFile(path)->getEditor()->SetText("'typed");
    }
    {
        const DialogAnswer cancelLast(wxID_YES, wxID_CANCEL);
        EXPECT_FALSE(workspace().closeProject());
    }
    EXPECT_EQ(tabs(), "!engine/engine.bas !demo/main.bas !base/base.bas");
    EXPECT_EQ(read("../engine/engine.bas"), "'engine"); // not saved either
    const DialogAnswer save(wxID_YES);
    EXPECT_TRUE(workspace().closeProject());
    EXPECT_EQ(save.count(), 3); // one for each file
    EXPECT_EQ(tabs(), "");
    for (const auto* name : { "../engine/engine.bas", "main.bas", "../base/base.bas" }) {
        EXPECT_EQ(read(name), "'typed") << name;
    }
}

TEST_F(ProjectUsedTests, IsOpenedByItself) {
    const auto opened = file("engine");
    workspace().openFile(source("engine"));
    const DialogAnswer close(wxID_YES);
    choose(top(Engine), FileActions::OwnerFirst + static_cast<int>(Action::Settings) + 1);
    pump(50);
    ASSERT_NE(workspace().getProject(), nullptr);
    EXPECT_EQ(workspace().getProject()->getProjectFile(), opened);
    EXPECT_EQ(close.count(), 1);
    m_tree = findTree(m_ctx->getUIManager().getMainFrame());
    EXPECT_EQ(tops(), "engine | base");
}

TEST_F(ProjectUsedTests, FileFollowsTheOrderOfTheProjects) {
    put("two/x.fbp", "format=1\nname=x\n[files]\nk4Rb9nx=s.bas\nm4Rb9nx=t.bas\n");
    put("two/y.fbp", "format=1\nname=y\n[files]\nk4Rb9ny=s.bas\n[dependencies]\nh3Vn5Qx=x.fbp\n");
    put("two/s.bas", "'s");
    put("two/t.bas", "'t");
    useFiles({ "../two/y.fbp" });
    auto* doc = workspace().openFile(m_dir / "two" / "s.bas");
    doc->getEditor()->SetText("'typed");
    EXPECT_EQ(doc->getProject(), used("y"));
    useFiles({ "../two/x.fbp", "../two/y.fbp" }); // the same projects in another order
    EXPECT_EQ(doc->getProject(), used("x"));
    doubleClick(firstOf(1));
    doubleClick(firstOf(2));
    EXPECT_EQ(tabs(), "!two/s.bas");

    // Another tab is saved over it.
    auto* other = workspace().openFile(m_dir / "two" / "t.bas");
    useFiles({ "../two/y.fbp" });
    EXPECT_EQ(doc->getProject(), used("y"));
    {
        auto* project = used("y");
        ASSERT_TRUE(project->addExisting(m_dir / "two" / "t.bas").has_value());
        const auto result = project->setFilePath(other->getNode(), doc->getFilePath()); // would destroy an open document
        ASSERT_FALSE(result.has_value());
        EXPECT_EQ(result.error(), Project::Error::Clash);
    }
    const ChooseFile over(m_dir / "two" / "s.bas");
    ASSERT_TRUE(documents().saveFileAs(*other));
    EXPECT_EQ(tabs(), "two/s.bas");
    EXPECT_EQ(other->getProject(), used("y"));
    EXPECT_EQ(read("../two/s.bas"), "'t");
}

TEST_F(ProjectUsedTests, SavedOverATabWhoseFileIsGone) {
    auto* doc = workspace().openFile(m_root / "main.bas");
    workspace().openFile(m_root / "src" / "util.bas");
    fs::remove(m_root / "src" / "util.bas");
    const ChooseFile over(m_root / "src" / "util.bas");
    ASSERT_TRUE(documents().saveFileAs(*doc));
    EXPECT_EQ(tabs(), "demo/src/util.bas");
    EXPECT_EQ(doc->getProject(), m_project);
    EXPECT_EQ(read("src/util.bas"), "print 1\n");
}

TEST_F(ProjectUsedTests, OpenedFromOutsideDuringADialog) {
    bool isShown = false;
    const OnDialog settings([&](wxDialog* dialog) -> int {
        if (dynamic_cast<ProjectSettingsDialog*>(dialog) == nullptr) {
            return wxID_YES; // close the open project
        }
        dialog->CallAfter([&, dialog] {
            workspace().openFiles({ toWxString(file("base")) });
            isShown = workspace().getProject() == m_project;
            wxCommandEvent ok(wxEVT_BUTTON, wxID_OK);
            ok.SetEventObject(dialog);
            dialog->ProcessWindowEvent(ok);
        });
        return wxID_NONE;
    });
    choose(top(Engine), Action::Settings);
    EXPECT_TRUE(isShown);
    ASSERT_TRUE(pumpUntil([&] { return workspace().getProject() != m_project; }));
    EXPECT_EQ(workspace().getProject()->getProjectFile(), file("base"));
}

TEST_F(ProjectUsedTests, IsOpenedByItselfAfterSaving) {
    const auto text = wxString::FromUTF8("'\xD0\xBF\xD1\x80");
    auto* doc = workspace().openFile(source("engine"));
    doc->getEditor()->SetText("'typed");
    const auto whole = read("../engine/engine.fbp");
    {
        // The project file is damaged while the question about the tab is on screen.
        int asked = 0;
        const OnDialog damage([&](wxDialog* /*dialog*/) {
            if (++asked == 2) {
                put("engine/engine.fbp", "format=1\n<<<<<<< ours\n");
            }
            return wxID_YES;
        });
        openByItself(Engine);
        EXPECT_EQ(asked, 3); // and that it can't be opened
        EXPECT_EQ(tops(), wxString(kDemo) + " | engine | base");
        EXPECT_EQ(tabs(), "engine/engine.bas");
    }
    put("engine/engine.fbp", whole);
    doc->getEditor()->SetText(text);
    doc->setEncoding(TextEncoding::parse("Windows-1251").value());
    const DialogAnswer yes(wxID_YES);
    openByItself(Engine);
    EXPECT_EQ(tops(), "engine | base");
    EXPECT_NE(read("../engine/engine.fbp").find("encoding=Windows-1251"), std::string::npos) << read("../engine/engine.fbp");
    EXPECT_EQ(workspace().openFile(source("engine"))->getEditor()->GetText(), text);
    const auto asked = yes.count();
    ASSERT_TRUE(m_project->addFolder(nullptr, "more").has_value());
    pump(700);
    EXPECT_EQ(yes.count(), asked); // nobody else has changed the file
}

TEST_F(ProjectUsedTests, LoadFromDiskTakesTheOptionsOfAFile) {
    put("engine/plain.bas", "'plain");
    const auto text = [](const std::string& options) {
        return "format=1\nname=engine\n[files]\nk4Rb9nE=engine.bas\nk4Rb9nP=plain.bas\n[build]\ntype=staticLibrary\n" + options;
    };
    use({});
    put("engine/engine.bas", std::string("'\0\xFC\0\r\0\n\0", 8));
    put("engine/engine.fbp", text("[options/k4Rb9nE]\nencoding=UTF-16-LE\ntype=text\n"));
    use({ "engine" });
    auto* plain = workspace().openFile(m_dir / "engine" / "plain.bas");
    plain->setType(DocumentType::Text);
    plain->getEditor()->SetText("'typed");
    auto* doc = workspace().openFile(source("engine"));
    EXPECT_EQ(doc->getType(), DocumentType::Text);
    pump(700);

    const DialogAnswer load(wxID_NO);
    put("engine/engine.bas", "'\xC3\xBC\n");
    const auto changed = text("[options/k4Rb9nE]\neolMode=LF\n");
    put("engine/engine.fbp", changed);
    ASSERT_TRUE(used("engine")->addFolder(nullptr, "more").has_value());
    ASSERT_TRUE(pumpUntil([&] { return load.count() == 1; }));
    EXPECT_EQ(doc->getType(), DocumentType::FreeBASIC);
    EXPECT_FALSE(doc->isTypeOverridden());
    EXPECT_EQ(doc->getEncoding(), TextEncoding::UTF8);
    EXPECT_EQ(doc->getEolMode(), EolMode::LF);
    EXPECT_EQ(doc->getEditor()->GetText(), wxString::FromUTF8("'\xC3\xBC\n"));
    EXPECT_EQ(tabs(), "!engine/plain.bas engine/engine.bas");
    EXPECT_EQ(plain->getType(), DocumentType::Text); // has unsaved changes
    plain->markSaved();
    EXPECT_EQ(load.count(), 1);
}

TEST_F(ProjectUsedTests, DraggedWhereOnlyOneCanFollow) {
    put("all.fbp", "format=1\nname=all\n[folders]\naZ3kP9d=demo\naZ3kP9o=other\n[files/aZ3kP9d]\nd4Rb9nx=main.bas\n");
    fs::create_directories(m_dir / "other");
    useFiles({ "../all.fbp" });
    auto* doc = workspace().openFile(m_root / "main.bas");
    doc->getEditor()->SetText("'typed");
    EXPECT_EQ(doc->getProject(), m_project);
    auto* all = used("all");
    ASSERT_TRUE(workspace().moveNode(*all->findByPath(m_root / "main.bas"), *all->findByPath(m_dir / "other")).has_value());
    EXPECT_EQ(tops(), wxString(kDemo) + " | all[demo other[main.bas]]");
    EXPECT_EQ(m_tree->GetItemImage(item("main.bas")), FileIcons::missing(false));
    EXPECT_EQ(tabs(), "!other/main.bas");
    EXPECT_EQ(doc->getProject(), all);
    ASSERT_TRUE(documents().saveFile(*doc));
    EXPECT_EQ(read("../other/main.bas"), "'typed");
    EXPECT_FALSE(fs::exists(m_root / "main.bas"));
}

TEST_F(ProjectUsedTests, UnsavedEncodingIsNotStored) {
    put("demo/inner/part.bas", "'part");
    put("demo/inner/inner.fbp", "format=1\nname=inner\n[files]\nk4Rb9nW=part.bas\n");
    useFiles({ "inner/inner.fbp" });
    auto* doc = workspace().openFile(m_root / "inner" / "part.bas");
    pump(700);
    const auto stored = read("inner/inner.fbp");
    doc->setEncoding(TextEncoding::UTF16_LE);
    ASSERT_TRUE(m_project->addExisting(m_root / "inner" / "part.bas").has_value()); // the first one has it now
    EXPECT_EQ(doc->getProject(), m_project);
    pump(700);
    EXPECT_EQ(read("inner/inner.fbp"), stored);
    EXPECT_EQ(read("demo.fbp").find("UTF-16"), std::string::npos);

    // Once it is saved both have it.
    ASSERT_TRUE(documents().saveFile(*doc));
    doc->setType(DocumentType::Text);
    for (const auto* name : { "demo.fbp", "inner/inner.fbp" }) {
        EXPECT_NE(read(name).find("encoding=UTF-16-LE"), std::string::npos) << name;
        EXPECT_NE(read(name).find("type=text"), std::string::npos) << name;
    }
}

TEST_F(ProjectUsedTests, SessionKeepsWhatIsMissing) {
    put("base/base.fbp", "format=1\nname=base\n[folders]\naZ3kP9b=deep\n[files]\nk4Rb9nB=base.bas\n[files/aZ3kP9b]\nk4Rb9nD=own.bas\n[build]\ntype=staticLibrary\n");
    put("base/deep/own.bas", "'own");
    use({ "engine" });
    reopen();
    workspace().openFile(source("engine"));
    workspace().openFile(m_dir / "base" / "deep" / "own.bas");
    workspace().openFile(m_root / "main.bas");
    workspace().openFile(source("base"));
    m_tree->Expand(top(Base));
    m_tree->Expand(firstOf(Base));
    m_tree->SelectItem(m_tree->GetLastChild(firstOf(Base)));
    ASSERT_TRUE(workspace().closeProject());
    fs::rename(m_dir / "base", m_dir / "away");
    open();
    EXPECT_EQ(tops(), wxString(kDemo) + " | engine | ../base/base.fbp[]");
    EXPECT_EQ(tabs(), "engine/engine.bas demo/main.bas");
    m_tree->Expand(top(Engine));
    documents().closeFile(*documents().findByPath(source("engine")));
    pump(700); // is saved meanwhile
    m_tree->Collapse(top(Engine));
    ASSERT_TRUE(workspace().closeProject());
    fs::rename(m_dir / "away", m_dir / "base");
    open();
    EXPECT_EQ(tabs(), "base/deep/own.bas demo/main.bas base/base.bas");
    EXPECT_EQ(documents().getActive()->getFilePath(), m_root / "main.bas"); // the one that was active last
    EXPECT_TRUE(m_tree->IsExpanded(top(Base)));
    EXPECT_TRUE(m_tree->IsExpanded(firstOf(Base)));
    EXPECT_FALSE(m_tree->IsExpanded(top(Engine)));

    // What nobody has any more isn't kept.
    documents().closeFile(*documents().findByPath(source("base")));
    use({});
    pump(700);
    EXPECT_EQ(m_project->session()->openDocuments().size(), 1U);
    EXPECT_EQ(m_project->session()->expandedFolders().size(), 0U);
}

TEST_F(ProjectUsedTests, ThroughALinkedFolder) {
    const auto link = m_dir / "link";
#ifdef __WXMSW__
    wxExecute("cmd /c mklink /J \"" + toWxString(link) + "\" \"" + toWxString(m_dir / "engine") + "\"", wxEXEC_SYNC | wxEXEC_HIDE_CONSOLE);
#else
    fs::create_directory_symlink(m_dir / "engine", link);
#endif
    useFiles({ "../link/engine.fbp" });
    EXPECT_EQ(tops(), wxString(kDemo) + " | engine | base");
    ASSERT_TRUE(workspace().renamePath(file("engine"), "motor.fbp"));
    EXPECT_EQ(tops(), wxString(kDemo) + " | engine | base");
    const auto motor = m_dir / "engine" / "motor.fbp";
    ASSERT_TRUE(workspace().deletePath(motor, [&] { return fs::remove(motor); }));
    EXPECT_EQ(tops(), kDemo);
    EXPECT_TRUE(m_project->getBuildSettings().dependencies.empty());
    fs::remove(link);
}

TEST_F(ProjectUsedTests, IsNotWrittenAgainWhenGone) {
    auto* doc = workspace().openFile(source("engine"));
    fs::remove(file("engine"));
    ASSERT_TRUE(used("engine")->addFolder(nullptr, "more").has_value());
    ASSERT_TRUE(pumpUntil([&] { return used("engine") == nullptr; }));
    EXPECT_EQ(tops(), wxString(kDemo) + " | ../engine/engine.fbp[]");
    EXPECT_FALSE(fs::exists(file("engine")));
    EXPECT_EQ(tabs(), "*engine/engine.bas");
    ASSERT_TRUE(documents().saveFile(*doc));
    EXPECT_FALSE(fs::exists(file("engine")));
}

// --- with the real compiler ----------------------------------------------------

/// Builds real programs with the compiler in FBIDE_TEST_FBC. The folders have spaces and an umlaut.
class ProjectDependencyFbcTests : public ProjectBuildTests {
protected:
    void SetUp() override {
        if (!wxGetEnv("FBIDE_TEST_FBC", &m_fbc)) {
            GTEST_SKIP() << "FBIDE_TEST_FBC is not set";
        }
        ProjectBuildTests::SetUp();
        useCompiler(m_fbc);
        // The program shows what it gets from each project, and so in which target they are built.
        make("libs/base \u00FC", "base", "type=staticLibrary\noutput=lib <$target>\nincludes=inc\npublicIncludes=inc\npublicDefines=BASE_API\n", "");
        put("libs/base \u00FC/inc/base.bi", "#define BASE_LEVEL 1\ndeclare function base_value() as long\n");
        put("libs/base \u00FC/base.bas", "#include \"base.bi\"\nfunction base_value() as long\nreturn 10 + BASE_LEVEL\nend function\n");
        make("demo/my engine", "engine", "type=staticLibrary\noutput=lib\n", "../../libs/base \u00FC/base.fbp");
        put("demo/my engine/engine.bas", "#include \"base.bi\"\nfunction engine_value() as long\nreturn base_value() * 100\nend function\n");
        put("demo/src/util.bas", "function mode() as string\nreturn DEBUG_OR_NOT\nend function\n");
        put("demo/src/net/socket.bas", "");
        put("demo/main.bas", kMain);
        auto settings = useTargets();
        for (auto& target : settings.targets) {
            target.settings.output = "bin/<$target>";
        }
        settings.targets[0].settings.defines = { "DEBUG_OR_NOT=\"debug\"" };
        settings.targets[1].settings.defines = { "DEBUG_OR_NOT=\"release\"" };
        settings.dependencies = { { .id = BuildDependency::Id::generate(), .path = "my engine/engine.fbp" } };
        m_project->setBuildSettings(settings);
    }

    void TearDown() override {
        if (m_ctx != nullptr) {
            ProjectBuildTests::TearDown();
        }
    }

    void useCompiler(const wxString& path) const {
        auto& config = m_ctx->getConfigManager().config();
        config["compiler"]["path"] = path;
        config["compiler"]["compileCommand"] = R"("<$fbc>" "<$file>")";
        compiler().catalog().reload();
        compiler().refreshConfigurationCombo();
    }

    [[nodiscard]] auto at(const std::string& path) const -> fs::path { return m_dir / toFsPath(wxString::FromUTF8(path)); }
    void put(const std::string& path, const std::string& text) const {
        fs::create_directories(at(path).parent_path());
        std::ofstream(at(path), std::ios::binary) << text;
    }
    /// Write a project with one module and the targets of a new project. `build` has the type and then settings for both.
    void make(const std::string& folder, const std::string& name, const std::string& build, const std::string& uses) const {
        const auto [keys, settings] = splitBuild(build);
        const auto text = "format=1\nname=" + name + "\n[files]\nk4Rb9nW=" + name + ".bas\n[build]\n" + keys
                        + "[targets]\nq7Lm2Xc=Debug\na4Tn8Rw=Release\n[targets/q7Lm2Xc]\nflags=-g -exx\n" + settings
                        + "[targets/a4Tn8Rw]\nflags=-O 2\n" + settings + "[dependencies]\n"
                        + (uses.empty() ? "" : "h3Vn5Qs=" + uses + "\n");
        put(folder + "/" + name + ".fbp", text);
    }

    /// What the program that was built writes.
    [[nodiscard]] auto run() const -> wxString {
        wxExecuteEnv env;
        env.cwd = toWxString(m_dir);
        wxArrayString output;
        wxArrayString errors;
        const auto code = wxExecute("\"" + toWxString(program()) + "\"", output, errors, wxEXEC_SYNC | wxEXEC_NOEVENTS, &env);
        return code == 0 ? wxJoin(output, '|') : wxString::Format("exit %ld", code);
    }

    static constexpr auto kMain = R"(#include "base.bi"
declare function engine_value() as long
declare function mode() as string
#ifndef BASE_API
#error no define
#endif
print mode(); engine_value(); base_value()
)";
    wxString m_fbc;
};

TEST_F(ProjectDependencyFbcTests, StaticLibraries) {
    EXPECT_EQ(build(), "Build done: 5 files compiled") << messages();
    EXPECT_EQ(run(), "debug 1100 11");
    EXPECT_TRUE(fs::exists(at("libs/base \u00FC/lib Debug/libbase.a")));
    EXPECT_EQ(build(), "Up to date");

    chooseTarget(Release);
    EXPECT_EQ(build(), "Build done: 5 files compiled") << messages();
    EXPECT_EQ(run(), "release 1100 11");
    EXPECT_TRUE(fs::exists(at("libs/base \u00FC/lib Release/libbase.a")));
    EXPECT_EQ(build(), "Up to date");
    chooseTarget(Debug);
    // The library of the engine has the same name for both, so the one from Release was in its place.
    EXPECT_EQ(build(), "Build done");
    EXPECT_EQ(run(), "debug 1100 11");
    EXPECT_EQ(build(), "Up to date");

    put("libs/base \u00FC/base.bas", "#include \"base.bi\"\nfunction base_value() as long\nreturn 20 + BASE_LEVEL\nend function\n");
    EXPECT_EQ(build(), "Build done: 1 file compiled");
    EXPECT_EQ(run(), "debug 2100 21");
    put("libs/base \u00FC/inc/base.bi", "#define BASE_LEVEL 5\ndeclare function base_value() as long\n");
    EXPECT_EQ(build(), "Build done: 3 files compiled"); // in each project the one that includes it
    EXPECT_EQ(run(), "debug 2500 25");
    put("demo/my engine/engine.bas", "#include \"base.bi\"\nfunction engine_value() as long\nreturn base_value() * 10\nend function\n");
    EXPECT_EQ(build(), "Build done: 1 file compiled");
    EXPECT_EQ(run(), "debug 250 25");
    put("demo/src/net/socket.bas", "' changed\n");
    EXPECT_EQ(build(), "Build done: 1 file compiled");
    EXPECT_EQ(build(), "Up to date");
}

TEST_F(ProjectDependencyFbcTests, LibraryIsEditedInTheTree) {
    ASSERT_EQ(build(), "Build done: 5 files compiled") << messages();
    wxTreeItemIdValue cookie = nullptr;
    const auto file = m_tree->GetFirstChild(top(2), cookie);
    ASSERT_EQ(m_tree->GetItemText(top(2)), "base");
    m_tree->Expand(top(2));
    wxTreeEvent event(wxEVT_TREE_ITEM_ACTIVATED, m_tree, file);
    m_tree->ProcessWindowEvent(event);
    auto* doc = documents().getActive();
    ASSERT_NE(doc, nullptr);
    EXPECT_EQ(doc->getFilePath(), at("libs/base \u00FC/base.bas"));
    EXPECT_EQ(doc->getProject()->getName(), "base");
    EXPECT_NE(documents().openInclude(*doc, "base.bi"), nullptr); // with its own include folders
    documents().setActive(doc);

    // An error in it, with Compile and with Compile File.
    doc->getEditor()->SetText("#include \"base.bi\"\nfunction base_value() as long\nreturn oops + BASE_LEVEL\nend function\n");
    ASSERT_TRUE(documents().saveFile(*doc));
    for (const auto command : { &CompilerManager::compile, &CompilerManager::compileFile }) {
        EXPECT_TRUE(build(command).StartsWith("Build failed: 1 error")) << messages();
        documents().closeFile(*documents().findByPath(at("libs/base \u00FC/base.bas")));
        auto& console = m_ctx->getUIManager().getOutputConsole();
        EXPECT_TRUE(messages().StartsWith("3|base.bas|")) << messages();
        wxListEvent click(wxEVT_LIST_ITEM_ACTIVATED, console.GetId());
        click.m_itemIndex = 0;
        click.SetEventObject(&console);
        console.ProcessWindowEvent(click);
        doc = documents().getActive();
        ASSERT_NE(doc, nullptr);
        EXPECT_EQ(doc->getFilePath(), at("libs/base \u00FC/base.bas"));
        EXPECT_EQ(doc->getProject()->getName(), "base");
        EXPECT_EQ(doc->getEditor()->GetCurrentLine(), 2);
    }

    doc->getEditor()->SetText("#include \"base.bi\"\nfunction base_value() as long\nreturn 30 + BASE_LEVEL\nend function\n");
    ASSERT_TRUE(documents().saveFile(*doc));
    EXPECT_EQ(build(&CompilerManager::compileFile), "File compiled") << messages();
    EXPECT_EQ(build(), "Build done: 1 file compiled") << messages(); // of the open project
    EXPECT_EQ(run(), "debug 3100 31");
    EXPECT_EQ(build(), "Up to date");

    // All tabs come back.
    m_ctx->getWorkspaceManager().openFile(m_root / "main.bas");
    m_ctx->getWorkspaceManager().openFile(at("demo/my engine/engine.bas"));
    ASSERT_TRUE(m_ctx->getWorkspaceManager().closeProject());
    open();
    std::string names;
    for (const auto* open : documents().documentsInTabOrder()) {
        names += open->getFilePath().filename().string() + (open->getNode() != nullptr ? " " : "? ");
    }
    EXPECT_NE(names.find("main.bas "), std::string::npos) << names;
    EXPECT_NE(names.find("engine.bas "), std::string::npos) << names;
    EXPECT_EQ(build(), "Up to date");
}

TEST_F(ProjectDependencyFbcTests, DynamicLibrary) {
    make("demo/my engine", "engine", "type=dynamicLibrary\nname=\"my engine \u00F6\"\noutput=lib\n", "../../libs/base \u00FC/base.fbp");
    const auto engine = [&](const char* factor) {
        put("demo/my engine/engine.bas", std::string("#include \"base.bi\"\nfunction engine_value() as long export\nreturn base_value() * ") + factor + "\nend function\n");
    };
    engine("100");
    // Its static library is in there, and not handed on.
    put("demo/main.bas", "declare function engine_value() as long\ndeclare function mode() as string\nprint mode(); engine_value()\n");
    EXPECT_EQ(build(), "Build done: 5 files compiled") << messages();
    EXPECT_TRUE(fs::exists(at("demo/bin/Debug/my engine \u00F6.dll")));
    EXPECT_EQ(run(), "debug 1100");
    EXPECT_EQ(build(), "Up to date");
    engine("10");
    EXPECT_EQ(build(), "Build done: 1 file compiled");
    EXPECT_EQ(run(), "debug 110");
    put("libs/base \u00FC/base.bas", "#include \"base.bi\"\nfunction base_value() as long\nreturn 20 + BASE_LEVEL\nend function\n");
    EXPECT_EQ(build(), "Build done: 1 file compiled");
    EXPECT_EQ(run(), "debug 210");
    chooseTarget(Release);
    EXPECT_EQ(build(), "Build done: 5 files compiled") << messages();
    EXPECT_EQ(run(), "release 210");
    EXPECT_EQ(build(), "Up to date");
}

TEST_F(ProjectDependencyFbcTests, LibrariesThatALibraryNeeds) {
    // `base` needs one from outside: named in its settings, and in its code. Both must work for who uses it.
    const auto third = [&](const wxString& compilerPath, const std::string& name) {
        put("third/" + name + ".bas", "function " + name + "_value() as long\nreturn 7\nend function\n");
        fs::create_directories(at("libs/base \u00FC/third party"));
        wxExecuteEnv env;
        env.cwd = toWxString(at("third"));
        wxArrayString output;
        EXPECT_EQ(wxExecute("\"" + compilerPath + "\" -lib " + name + ".bas -x \"" + toWxString(at("libs/base \u00FC/third party/lib" + name + ".a")) + "\"", output, wxEXEC_SYNC | wxEXEC_NOEVENTS, &env), 0);
    };
    put("libs/base \u00FC/base.bas", "#include \"base.bi\"\n#inclib \"two\"\ndeclare function one_value() as long\ndeclare function two_value() as long\n"
                                     "function base_value() as long\nreturn one_value() + two_value()\nend function\n");
    auto fbc32 = m_fbc;
    fbc32.Replace("fbc64", "fbc32");
    for (const auto& path : { m_fbc, fbc32 }) {
        if (!fs::exists(toFsPath(path))) {
            continue;
        }
        third(path, "one");
        third(path, "two");
        useCompiler(path);
        for (const bool oneCall : { false, true }) {
            make("libs/base \u00FC", "base", std::string("type=staticLibrary\n") + (oneCall ? "method=oneCall\n" : "") + "libraries=one\nlibraryPaths=. \"third party\"\nincludes=inc\npublicIncludes=inc\npublicDefines=BASE_API\n", "");
            auto settings = m_project->getBuildSettings();
            settings.method = oneCall ? BuildSettings::Method::OneCall : BuildSettings::Method::Steps;
            m_project->setBuildSettings(settings);
            EXPECT_TRUE(build(&CompilerManager::rebuild).StartsWith("Build done")) << path << oneCall << messages();
            EXPECT_EQ(run(), "debug 1400 14") << path << oneCall;
        }
    }
}

/// The methods other than in steps, with the compiler in FBIDE_TEST_FBC and make from PATH.
class ProjectMethodFbcTests : public ProjectDependencyFbcTests {
protected:
    using Method = BuildSettings::Method;

    void SetUp() override {
        ProjectDependencyFbcTests::SetUp();
        if (m_ctx != nullptr) {
            put("demo/main.bas", "#ifdef FAST\n#cmdline \"-x own/fast.exe\"\n#else\n#cmdline \"-x \"\"own/my game.exe\"\" -d LEVEL=3\"\n#endif\n#include \"src/util.bas\"\nprint util(); LEVEL\n");
            put("demo/src/util.bas", "function util() as string\nreturn \"util\"\nend function\n");
            fs::create_directories(m_root / "own");
        }
    }
    void use(const Method method, const std::function<void(BuildSettings&)>& edit = {}) const {
        BuildSettings settings;
        settings.method = method;
        settings.targets.front().settings.name = "game";
        if (edit) {
            edit(settings);
        }
        m_project->setBuildSettings(settings);
    }
};

TEST_F(ProjectMethodFbcTests, SourceDecides) {
    for (const auto method : { Method::MainFile, Method::OneCall }) {
        use(method);
        EXPECT_EQ(build(), "Build done") << messages();
        EXPECT_EQ(program().filename(), "my game.exe");
        EXPECT_EQ(run(), "util 3");
        build(&CompilerManager::clean);
        EXPECT_EQ(status(), "Cleaned");
        EXPECT_FALSE(fs::exists(program()));

        // The settings decide which of its lines count.
        use(method, [](BuildSettings& settings) { settings.targets.front().settings.defines = { "FAST", "LEVEL=4" }; });
        EXPECT_EQ(build(), "Build done") << messages();
        EXPECT_EQ(program().filename(), "fast.exe");
        EXPECT_EQ(run(), "util 4");
        build(&CompilerManager::clean);

        use(method, [](BuildSettings& settings) { settings.useCmdline = false; settings.targets.front().settings.defines = { "LEVEL=5" }; });
        EXPECT_EQ(build(), "Build done: 1 warning") << messages(); // says that it ignores the line
        EXPECT_EQ(program().stem(), "game");
        EXPECT_EQ(run(), "util 5");
        build(&CompilerManager::clean);
        EXPECT_TRUE(fs::is_empty(m_root / "own"));
    }
}

TEST_F(ProjectMethodFbcTests, ErrorInTheMainFile) {
    use(Method::MainFile);
    put("demo/main.bas", "#cmdline \"-x own/a.exe\"\nprint oops(\n");
    EXPECT_TRUE(build().StartsWith("Build failed: ")) << status();
    EXPECT_TRUE(messages().StartsWith("2|main.bas|")) << messages();
}

TEST_F(ProjectMethodFbcTests, Makefile) {
    if (findMake(m_ctx->getConfigManager()).empty()) {
        GTEST_SKIP() << "There is no make";
    }
    put("demo/build/app.mk", "FBC = no-such-compiler\nPROGRAM = bin/game.exe\n"
                             "all: $(PROGRAM)\n"
                             "$(PROGRAM): main.bas src/util.bas\n\t$(FBC) -z nocmdline -w all $(FLAGS) main.bas -x $@\n"
                             "run: all\n\t\"$(PROGRAM)\" $(ARGS) > ran.txt\n"
                             "ifeq ($(OS),Windows_NT)\nclean:\n\tdel /q $(subst /,\\,$(PROGRAM))\nelse\nclean:\n\trm -f $(PROGRAM)\nendif\n"
                             ".PHONY: all run clean\n");
    fs::create_directories(m_root / "bin");
    use(Method::Makefile, [](BuildSettings& settings) {
        settings.targets.front().settings.output = "bin";
        settings.targets.front().settings.makefile = "build/app.mk";
        settings.targets.front().settings.makeArguments = { kCompilerForMake, "FLAGS=-d LEVEL=7 -d 'TITLE=\"a b\"'" };
    });
    // For some versions of make a file is only newer when it is so by a second.
    auto putNewer = [&, age = 0](const std::string& text) mutable {
        put("demo/src/util.bas", text);
        fs::last_write_time(m_root / "src/util.bas", fs::file_time_type::clock::now() + std::chrono::seconds(age += 2));
    };
    EXPECT_EQ(build(), "Build done: 1 warning") << messages() << log(); // from the #cmdline that is ignored
    EXPECT_EQ(run(), "util 7");
    EXPECT_EQ(m_project->getArtefact(nullptr), program());

    putNewer("function util() as string\nreturn oops +\nend function\n");
    EXPECT_EQ(build(), "Make failed with exit code 2") << status();
    EXPECT_TRUE(messages().Contains("2|util.bas|")) << messages();
    putNewer("function util() as string\nreturn \"again \" & command()\nend function\n");

    use(Method::Makefile, [](BuildSettings& settings) {
        settings.targets.front().settings.output = "bin";
        settings.targets.front().settings.makefile = "build/app.mk";
        settings.targets.front().settings.makeArguments = { kCompilerForMake, "FLAGS=-d LEVEL=8" };
        settings.targets.front().settings.makeRun = "run";
    });
    m_project->setParameters("-a b");
    auto& config = m_ctx->getConfigManager().config();
    config["compiler"]["runCommand"] = R"("<$file>" <$param>)";
    compiler().catalog().reload();
    compiler().run(); // builds what has changed
    ASSERT_TRUE(finish());
    EXPECT_TRUE(read("ran.txt").starts_with("again -a b 8")) << read("ran.txt") << log();

    build(&CompilerManager::clean);
    EXPECT_EQ(status(), "Cleaned") << messages();
    EXPECT_FALSE(fs::exists(program()));
}

TEST_F(ProjectTreeTests, MakefileIsEditedWithTabs) {
    write("Makefile", "all:\n");
    auto* doc = m_ctx->getWorkspaceManager().openFile(m_root / "Makefile");
    ASSERT_NE(doc, nullptr);
    auto& editor = *doc->getEditor();
    editor.DocumentEnd();
    editor.CmdKeyExecute(wxSTC_CMD_TAB);
    ASSERT_TRUE(documents().saveFile(*doc)); // else closing FBIde asks
    EXPECT_EQ(read("Makefile"), "all:\n\t");
}

TEST_F(ProjectTreeTests, UnreadableFileIsNotOpened) {
    // An empty tab would wipe the file when it is saved. A folder can't be read
    // as a file on any platform.
    auto& workspace = m_ctx->getWorkspaceManager();
    ASSERT_NE(workspace.openFile(m_root / "main.bas"), nullptr);
    ASSERT_TRUE(workspace.closeProject());
    fs::remove(m_root / "main.bas");
    fs::create_directories(m_root / "main.bas" / "content");

    const DialogAnswer ok(wxID_OK);
    open(); // the session has the file open
    EXPECT_EQ(documents().getCount(), 0U);
    EXPECT_EQ(ok.count(), 0);
    EXPECT_EQ(workspace.openFile(m_root / "main.bas"), nullptr);
    EXPECT_EQ(ok.count(), 1);
    EXPECT_EQ(documents().getCount(), 0U);
}

TEST_F(ProjectTreeTests, OpenFoldersAndTabsComeBack) {
    m_tree->Expand(item("src"));
    m_ctx->getWorkspaceManager().openFile(m_root / "src" / "util.bas");
    ASSERT_TRUE(m_ctx->getWorkspaceManager().closeProject());
    open();
    EXPECT_TRUE(m_tree->IsExpanded(item("src")));
    EXPECT_FALSE(m_tree->IsExpanded(item("src/net")));
    ASSERT_NE(documents().getActive(), nullptr);
    EXPECT_EQ(documents().getActive()->getFilePath(), m_root / "src" / "util.bas");
}

} // namespace
