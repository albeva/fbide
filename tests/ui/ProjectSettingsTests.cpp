//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
#include "pch.hpp"
#include <filesystem>
#include <fstream>
#include <wx/modalhook.h>
#include "IdeTest.hpp"
#include "compiler/CompilerConfigCatalog.hpp"
#include "compiler/CompilerManager.hpp"
#include "utils/PathConversions.hpp"
#include "workspace/Project.hpp"
#include "workspace/WorkspaceManager.hpp"
#include "workspace/settings/ProjectSettingsDialog.hpp"

using namespace fbide;
namespace fs = std::filesystem;
using Layer = BuildLayer;
using Texts = std::vector<wxString>;

namespace {

/// Lets the settings dialog open. Notes the text of message boxes and closes them,
/// and picks `folder` when asked for one.
class Answers final : public wxModalDialogHook {
public:
    Answers() { Register(); }
    fs::path folder;
    wxString messages;

private:
    auto Enter(wxDialog* dialog) -> int override {
        if (dynamic_cast<ProjectSettingsDialog*>(dialog) != nullptr) {
            return wxID_NONE;
        }
        if (auto* picker = dynamic_cast<wxDirDialog*>(dialog)) {
            picker->SetPath(toWxString(folder));
        } else if (const auto* message = dynamic_cast<wxMessageDialogBase*>(dialog)) {
            messages += message->GetMessage() + "\n";
        }
        return wxID_OK;
    }
};

/// Works with the dialog the way a user does.
class ProjectSettingsTests : public IdeTest {
protected:
    /// The entries of the list on the Build page.
    enum LayerIndex : int {
        All,
        Windows,
        Linux,
        Debug = 6,
        Release,
    };

    void SetUp() override {
        IdeTest::SetUp();
        m_root = m_dir / "demo";
        fs::create_directories(m_root / "src");
        std::ofstream(m_root / "main.bas") << "print 1\n";
        std::ofstream(m_root / "src" / "util.bas") << "print 2\n";
    }

    /// Open a project with this `[build]` part.
    void open(const std::string& build) {
        std::ofstream(m_root / "demo.fbp", std::ios::binary)
            << "format=1\nname=Demo\n[folders]\naZ3kP9q=src\n[files]\nd4Rb9nW=main.bas\n[files/aZ3kP9q]\ne8Tz3kP=util.bas\n"
            << build;
        m_project = m_ctx->getWorkspaceManager().loadProject(m_root / "demo.fbp");
        ASSERT_NE(m_project, nullptr);
        pump(20);
        // A time that no write can have.
        fs::last_write_time(m_root / "demo.fbp", fs::file_time_type::clock::now() - std::chrono::hours(1));
        m_written = fs::last_write_time(m_root / "demo.fbp");
    }

    /// Open the dialog and do `steps` in it. It is cancelled when they don't close it.
    void edit(const std::function<void()>& steps) {
        ProjectSettingsDialog dialog(m_ctx->getUIManager().getMainFrame(), *m_ctx, *m_project);
        dialog.create();
        m_dialog = &dialog;
        dialog.CallAfter([&] {
            steps();
            if (dialog.IsModal()) {
                press(wxID_CANCEL);
            }
        });
        dialog.ShowModal();
        m_dialog = nullptr;
    }

    void press(const int id) const {
        wxCommandEvent event(wxEVT_BUTTON, id);
        m_dialog->ProcessWindowEvent(event);
    }

    template<typename Control>
    [[nodiscard]] auto find(const wxString& name) const -> Control* {
        auto* control = dynamic_cast<Control*>(wxWindow::FindWindowByName(name, m_dialog));
        EXPECT_NE(control, nullptr) << name;
        return control;
    }
    [[nodiscard]] auto text(const wxString& name) const -> wxTextCtrl* { return find<wxTextCtrl>(name); }

    void choose(const wxString& name, const int entry) const {
        auto* choice = find<wxChoice>(name);
        choice->SetSelection(entry);
        wxCommandEvent event(wxEVT_CHOICE, choice->GetId());
        event.SetInt(entry);
        choice->ProcessWindowEvent(event);
    }

    /// The first window for which `accept` is true.
    template<typename Accept>
    static auto search(wxWindow* window, const Accept& accept) -> wxWindow* {
        if (accept(window)) {
            return window;
        }
        for (auto* child : window->GetChildren()) {
            if (auto* found = search(child, accept)) {
                return found;
            }
        }
        return nullptr;
    }

    void pickLayer(const int layer) const {
        auto* list = dynamic_cast<wxListBox*>(search(m_dialog, [](wxWindow* window) { return dynamic_cast<wxListBox*>(window) != nullptr; }));
        list->SetSelection(layer);
        wxCommandEvent event(wxEVT_LISTBOX, list->GetId());
        event.SetInt(layer);
        list->ProcessWindowEvent(event);
    }

    /// The checkbox of a flag.
    [[nodiscard]] auto box(const wxString& flag) const -> wxCheckBox* {
        auto* found = search(m_dialog, [&](wxWindow* window) {
            return dynamic_cast<wxCheckBox*>(window) != nullptr && window->GetLabel().Contains("[" + flag + "]");
        });
        EXPECT_NE(found, nullptr) << flag;
        return static_cast<wxCheckBox*>(found);
    }
    void tick(const wxString& flag, const bool on = true) const {
        auto* checkBox = box(flag);
        checkBox->SetValue(on);
        wxCommandEvent event(wxEVT_CHECKBOX, checkBox->GetId());
        event.SetInt(on ? 1 : 0);
        checkBox->ProcessWindowEvent(event);
    }

    /// Press the button that adds a folder to the list `name`, or picks the folder.
    void pressFolderButton(const wxString& name) const {
        auto* button = search(text(name)->GetParent(), [&](wxWindow* window) {
            return dynamic_cast<wxButton*>(window) != nullptr && window->GetPrevSibling() == text(name);
        });
        ASSERT_NE(button, nullptr);
        wxCommandEvent event(wxEVT_BUTTON, button->GetId());
        button->ProcessWindowEvent(event);
    }

    [[nodiscard]] auto wasWritten() const -> bool { return fs::last_write_time(m_root / "demo.fbp") != m_written; }
    [[nodiscard]] auto settings() const -> const BuildSettings& { return m_project->getBuildSettings(); }

    fs::path m_root;
    fs::file_time_type m_written;
    Project* m_project = nullptr;
    ProjectSettingsDialog* m_dialog = nullptr;
    Answers m_answers;
};

/// Has a value of each kind, some in a way that the dialog wouldn't write.
constexpr auto kFull = R"([build]
main=e8Tz3kP
type=dynamicLibrary
oneCall=yes
name=snake
output=bin\\x
subsystem=console
includes=inc "third party/inc" "quoted"
defines="TITLE=""My app""" LOG
flags=-g   -vec 2 -exx
libraries=gfx
libraryPaths=lib/<$target>
linkerFlags= --stats
before=run me
publicIncludes=inc
publicDefines=DLL
[build/debug]
flags=-g -e -exx
[build/release]
name=
flags=
[build/windows]
subsystem=gui
after=pack
[build/freebsd]
flags="-d ""X=1"""
[dependencies]
h3Vn5Qs=../engine/engine.fbp
)";

} // namespace

TEST_F(ProjectSettingsTests, NothingIsWrittenWithoutAChange) {
    open(kFull);
    const auto before = settings();
    ASSERT_EQ(before.all.flags, "-g   -vec 2 -exx");
    edit([&] {
        for (int layer = 0; layer < 8; layer++) {
            pickLayer(layer);
        }
        // To another value and back.
        tick("-O 2");
        tick("-O 2", false);
        choose("type", 0);
        choose("type", 2);
        press(wxID_OK);
    });
    EXPECT_EQ(settings(), before);
    EXPECT_FALSE(wasWritten());
    EXPECT_FALSE(fs::exists(m_root / ".fbide" / "options.ini"));
    EXPECT_EQ(m_answers.messages, "");
}

TEST_F(ProjectSettingsTests, CancelChangesNothing) {
    open(kFull);
    const auto before = settings();
    edit([&] {
        text("name")->SetValue("Other");
        choose("mainFile", 0);
        choose("type", 0);
        choose("profile", 1);
        text("parameters")->SetValue("-x");
        tick("-mt");
        text("compiler.defines")->SetValue("A");
        pickLayer(Debug);
        text("output.name")->SetValue("b");
        pickLayer(All);
        press(wxID_CANCEL);
    });
    EXPECT_EQ(settings(), before);
    EXPECT_EQ(m_project->getName(), "Demo");
    EXPECT_EQ(m_project->getChosenMainFile(), m_project->findByPath(m_root / "src" / "util.bas"));
    EXPECT_EQ(m_project->getOptions(), ProjectOptions {});
    EXPECT_FALSE(wasWritten());
}

TEST_F(ProjectSettingsTests, EachFieldEndsUpInItsLayer) {
    open("");
    edit([&] {
        text("compiler.defines")->SetValue("A=1\n\n TITLE=\"My app\" \n");
        text("folders.includes")->SetValue("\"third party/inc\"\ninc");
        text("folders.libraryPaths")->SetValue("lib/<$target>");
        text("linker.libraries")->SetValue("gfx\nz");
        text("linker.linkerFlags")->SetValue(" --stats ");
        text("linker.assemblerFlags")->SetValue("-as");
        text("linker.cFlags")->SetValue("-cc");
        text("output.name")->SetValue("snake");
        text("output.folder")->SetValue("bin/<$profile>");
        text("output.runDir")->SetValue("data");
        text("compiler.others")->SetValue("-vec 2 -mt");
        choose("type", 1);
        text("output.publicIncludes")->SetValue("inc");
        text("output.publicDefines")->SetValue("PUB");

        pickLayer(Windows);
        EXPECT_EQ(text("compiler.defines")->GetValue(), "");
        EXPECT_EQ(text("output.name")->GetValue(), "");
        EXPECT_EQ(text("compiler.others")->GetValue(), "");
        choose("linker.subsystem", 2);
        text("linker.libraries")->SetValue("gdi32");
        pickLayer(Debug);
        EXPECT_TRUE(box("-exx")->IsChecked());
        tick("-e");
        EXPECT_FALSE(box("-exx")->IsChecked());
        pickLayer(Release);
        tick("-O 2", false);
        choose("linker.subsystem", 1);

        pickLayer(All);
        EXPECT_EQ(text("compiler.others")->GetValue(), "-vec 2");
        EXPECT_TRUE(box("-mt")->IsChecked());
        EXPECT_EQ(text("compiler.defines")->GetValue(), "A=1\nTITLE=\"My app\"");
        pickLayer(Windows);
        EXPECT_EQ(find<wxChoice>("linker.subsystem")->GetStringSelection(), "GUI");
        press(wxID_OK);
    });

    BuildSettings expected;
    expected.type = BuildSettings::OutputType::StaticLibrary;
    expected.all = {
        .name = "snake",
        .output = "bin/<$profile>",
        .defines = { "A=1", "TITLE=\"My app\"" },
        .includes = { "third party/inc", "inc" },
        .libraries = { "gfx", "z" },
        .libraryPaths = { "lib/<$target>" },
        .flags = "-vec 2 -mt",
        .linkerFlags = "--stats",
        .assemblerFlags = "-as",
        .cFlags = "-cc",
        .runDir = "data",
        .publicIncludes = { "inc" },
        .publicDefines = { "PUB" },
    };
    expected.platforms.at(std::to_underlying(BuildPlatform::Windows)) = { .subsystem = Layer::Subsystem::Gui, .libraries = { "gdi32" } };
    expected.profiles.at(std::to_underlying(BuildProfile::Debug)).flags = "-g -e";
    expected.profiles.at(std::to_underlying(BuildProfile::Release)) = { .subsystem = Layer::Subsystem::Console };
    EXPECT_EQ(settings(), expected);
    EXPECT_TRUE(wasWritten());
    EXPECT_EQ(m_answers.messages, "");
    // And so it is when it is read again.
    m_project = m_ctx->getWorkspaceManager().loadProject(m_root / "demo.fbp");
    ASSERT_NE(m_project, nullptr);
    EXPECT_EQ(settings(), expected);
}

TEST_F(ProjectSettingsTests, FieldsCanBeEmptied) {
    open(kFull);
    edit([&] {
        for (const auto* name : { "compiler.others", "compiler.defines", "folders.includes", "folders.libraryPaths", "linker.libraries",
                 "linker.linkerFlags", "output.name", "output.folder", "output.publicIncludes", "output.publicDefines" }) {
            text(name)->SetValue("");
        }
        tick("-g", false);
        tick("-exx", false);
        choose("linker.subsystem", 0);
        press(wxID_OK);
    });
    const auto& all = settings().all;
    EXPECT_EQ(all.flags, "");
    EXPECT_EQ(all.name + all.output + all.linkerFlags, "");
    EXPECT_FALSE(all.subsystem.has_value());
    EXPECT_EQ(all.defines.size() + all.includes.size() + all.libraries.size() + all.libraryPaths.size(), 0U);
    EXPECT_EQ(all.publicIncludes.size() + all.publicDefines.size(), 0U);
    EXPECT_EQ(all.before, "run me");
    EXPECT_TRUE(settings().oneCall); // has no field yet, so it stays
    EXPECT_EQ(settings().dependencies.size(), 1U);
}

TEST_F(ProjectSettingsTests, LayersShowWhatAllHas) {
    open(kFull);
    edit([&] {
        EXPECT_EQ(text("output.runDir")->GetHint(), "folder of the program");
        pickLayer(Linux);
        EXPECT_EQ(text("output.name")->GetHint(), "snake");
        EXPECT_EQ(text("output.runDir")->GetHint(), "folder of the program");
        EXPECT_TRUE(box("-g")->GetLabel().Contains("on in All"));
        EXPECT_FALSE(box("-mt")->GetLabel().Contains("on in All"));
        EXPECT_FALSE(find<wxChoice>("linker.subsystem")->IsShown());
        pickLayer(Debug);
        EXPECT_TRUE(find<wxChoice>("linker.subsystem")->IsShown());
        EXPECT_EQ(find<wxChoice>("linker.subsystem")->GetStringSelection(), "As in All (Console)");
        pickLayer(All);
        EXPECT_FALSE(box("-g")->GetLabel().Contains("on in All"));
    });
}

TEST_F(ProjectSettingsTests, FieldsForLibrariesFollowTheOutputType) {
    open("");
    edit([&] {
        auto* pages = dynamic_cast<wxNotebook*>(search(m_dialog, [](wxWindow* window) { return dynamic_cast<wxNotebook*>(window) != nullptr; }));
        pages->SetSelection(1);
        EXPECT_FALSE(text("output.publicDefines")->IsShown());
        const auto size = m_dialog->GetSize();
        EXPECT_EQ(find<wxChoice>("mainFile")->GetStringSelection(), "Automatic (main.bas)");
        choose("type", 1);
        EXPECT_FALSE(find<wxChoice>("mainFile")->IsEnabled());
        pages->SetSelection(0);
        pages->SetSelection(1);
        EXPECT_TRUE(text("output.publicDefines")->IsShown());
        EXPECT_EQ(m_dialog->GetSize(), size);
        choose("type", 0);
        EXPECT_TRUE(find<wxChoice>("mainFile")->IsEnabled());
    });
}

TEST_F(ProjectSettingsTests, FoldersArePicked) {
    open("");
    edit([&] {
        m_answers.folder = m_root / "src";
        text("folders.includes")->SetValue("inc\n");
        pressFolderButton("folders.includes");
        EXPECT_EQ(text("folders.includes")->GetValue(), "inc\nsrc");
        pressFolderButton("output.folder");
        m_answers.folder = m_dir;
        pressFolderButton("folders.libraryPaths");
        press(wxID_OK);
    });
    EXPECT_EQ(settings().all.includes, (Texts { "inc", "src" }));
    EXPECT_EQ(settings().all.output, "src");
    EXPECT_EQ(settings().all.libraryPaths, Texts { ".." });
}

TEST_F(ProjectSettingsTests, GeneralPageChangesProjectAndOptions) {
    const auto& compiler = m_ctx->getCompilerManager();
    const auto slug = m_ctx->getCompilerManager().catalog().createFromCanonical("Other");
    open("");
    edit([&] {
        text("name")->SetValue("  Snake  ");
        choose("mainFile", find<wxChoice>("mainFile")->FindString("src/util.bas"));
        choose("configuration", 1);
        choose("profile", 1);
        text("parameters")->SetValue("-level 2");
        press(wxID_OK);
    });
    EXPECT_EQ(m_project->getName(), "Snake");
    EXPECT_EQ(m_project->getChosenMainFile(), m_project->findByPath(m_root / "src" / "util.bas"));
    EXPECT_EQ(m_project->getOptions(), (ProjectOptions { .configuration = slug, .profile = BuildProfile::Release, .parameters = "-level 2" }));
    EXPECT_EQ(compiler.configurationStatusLabel(), "Other - Release");
    edit([&] {
        EXPECT_EQ(find<wxChoice>("configuration")->GetStringSelection(), "Other");
        choose("configuration", 0); // the active one: the project follows it
        choose("mainFile", 0);
        press(wxID_OK);
    });
    EXPECT_EQ(m_project->getOptions().configuration, "");
    EXPECT_EQ(m_project->getChosenMainFile(), nullptr);
}

TEST_F(ProjectSettingsTests, BuildInOneCall) {
    open("");
    const auto set = [&](const bool on) {
        edit([&] {
            auto* checkBox = find<wxCheckBox>("oneCall");
            EXPECT_EQ(checkBox->GetValue(), !on);
            checkBox->SetValue(on);
            wxCommandEvent event(wxEVT_CHECKBOX, checkBox->GetId());
            event.SetInt(on ? 1 : 0);
            checkBox->ProcessWindowEvent(event);
            press(wxID_OK);
        });
    };
    set(true);
    EXPECT_TRUE(settings().oneCall && wasWritten());
    set(false);
    EXPECT_FALSE(settings().oneCall);
}

TEST_F(ProjectSettingsTests, StaysOpenAtWhatCannotBeUsed) {
    open("");
    edit([&] {
        text("name")->SetValue(" ");
        press(wxID_OK);
        EXPECT_TRUE(m_dialog->IsModal());
        text("name")->SetValue("Demo");

        pickLayer(Release);
        text("compiler.others")->SetValue("-target dos");
        pickLayer(All);
        press(wxID_OK);
        EXPECT_TRUE(m_dialog->IsModal());
        EXPECT_EQ(text("compiler.others")->GetValue(), "-target dos"); // is at Release again
        EXPECT_TRUE(text("compiler.others")->IsShownOnScreen());
        text("compiler.others")->SetValue("");

        pickLayer(Windows);
        text("output.name")->SetValue("bin/snake");
        pickLayer(All);
        press(wxID_OK);
        EXPECT_TRUE(m_dialog->IsModal());
        EXPECT_EQ(text("output.name")->GetValue(), "bin/snake");
        EXPECT_TRUE(text("output.name")->IsShownOnScreen());
    });
    EXPECT_TRUE(m_answers.messages.StartsWith("Project name cannot be empty.\n")) << m_answers.messages;
    EXPECT_TRUE(m_answers.messages.Contains("\"-target\"")) << m_answers.messages;
    EXPECT_TRUE(m_answers.messages.Contains("\"bin/snake\"")) << m_answers.messages;
    EXPECT_EQ(settings(), BuildSettings {});
    EXPECT_FALSE(wasWritten());
}
