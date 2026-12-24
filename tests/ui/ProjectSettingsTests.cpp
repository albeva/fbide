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
#include "workspace/ProjectDependencies.hpp"
#include "workspace/WorkspaceManager.hpp"
#include "workspace/settings/ProjectSettingsDialog.hpp"

using namespace fbide;
namespace fs = std::filesystem;
using Texts = std::vector<wxString>;

namespace {

/// Lets the settings dialog open. Notes the text of message boxes and agrees to them,
/// picks `folder` or `file` when asked for one, and types the next of `names` when asked for a text.
class Answers final : public wxModalDialogHook {
public:
    Answers() { Register(); }
    fs::path folder;
    fs::path file;
    std::vector<wxString> names;
    wxString messages;
    int answer = wxID_YES; ///< To questions.

private:
    auto Enter(wxDialog* dialog) -> int override {
        if (dynamic_cast<ProjectSettingsDialog*>(dialog) != nullptr) {
            return wxID_NONE;
        }
        if (auto* picker = dynamic_cast<wxDirDialog*>(dialog)) {
            picker->SetPath(toWxString(folder));
        } else if (auto* chooser = dynamic_cast<wxFileDialog*>(dialog)) {
            chooser->SetPath(toWxString(file));
        } else if (auto* entry = dynamic_cast<wxTextEntryDialog*>(dialog)) {
            if (names.empty()) {
                return wxID_CANCEL;
            }
            entry->SetValue(names.front());
            names.erase(names.begin());
        } else if (const auto* message = dynamic_cast<wxMessageDialogBase*>(dialog)) {
            messages += message->GetMessage() + "\n";
            return (message->GetMessageDialogStyle() & wxYES_NO) != 0 ? answer : wxID_OK;
        }
        return wxID_OK;
    }
};

/// Works with the dialog the way a user does.
class ProjectSettingsTests : public IdeTest {
protected:
    /// The entries of the list on the Build page. The last two are those of `kFull`.
    enum Entry : int {
        Default,
        Debug,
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

    [[nodiscard]] auto list() const -> wxListBox* {
        return dynamic_cast<wxListBox*>(search(m_dialog, [](wxWindow* window) { return dynamic_cast<wxListBox*>(window) != nullptr; }));
    }
    void pick(const int target) const {
        list()->SetSelection(target);
        wxCommandEvent event(wxEVT_LISTBOX, list()->GetId());
        event.SetInt(target);
        list()->ProcessWindowEvent(event);
    }
    /// The entries of the list, with the selected one in brackets.
    [[nodiscard]] auto targets() const -> wxString {
        wxString result;
        for (unsigned index = 0; index < list()->GetCount(); index++) {
            const auto name = list()->GetString(index);
            result += (result.empty() ? "" : " ") + (list()->IsSelected(static_cast<int>(index)) ? "[" + name + "]" : name);
        }
        return result;
    }
    [[nodiscard]] auto listButton(const wxString& name) const -> wxButton* { return find<wxButton>("targets." + name); }
    void pressListButton(const wxString& name) const {
        auto* button = listButton(name);
        ASSERT_TRUE(button->IsEnabled()) << name;
        wxCommandEvent event(wxEVT_BUTTON, button->GetId());
        button->ProcessWindowEvent(event);
    }

    /// How the user sees where a value comes from.
    static auto isBold(const wxWindow* window) -> bool { return window->GetFont().GetNumericWeight() >= wxFONTWEIGHT_BOLD; }
    /// The same for a field, whose label is right before it, or above it.
    [[nodiscard]] auto isBold(const wxString& name) const -> bool {
        const auto text = m_ctx->tr("project.settings." + name);
        const auto* label = search(m_dialog, [&](wxWindow* window) {
            return dynamic_cast<wxStaticText*>(window) != nullptr && window->GetLabel() == text;
        });
        EXPECT_NE(label, nullptr) << name;
        return label != nullptr && isBold(label);
    }
    [[nodiscard]] auto isGrey(const wxString& flag) const -> bool {
        return box(flag)->GetForegroundColour() != wxSystemSettings::GetColour(wxSYS_COLOUR_LISTBOXTEXT);
    }
    /// The line above a list with what *Default* has; empty when it is hidden.
    [[nodiscard]] auto inherited(const wxString& name) const -> wxString {
        const auto* label = find<wxStaticText>(name + ".inherited");
        return label->IsShown() ? label->GetLabelText() : wxString {};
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
defines=LOG "TITLE=""My app"""
flags=-g   -vec 2 -exx
libraries=gfx
libraryPaths=lib/<$system>
linkerFlags= --stats
before=run me
publicIncludes=inc
publicDefines=DLL
[targets]
q7Lm2Xc=Debug
a4Tn8Rw=Release
[targets/q7Lm2Xc]
flags=-g -e
includes=inc
subsystem=console
[targets/a4Tn8Rw]
name=
flags=-O 2 -d "X=1 2"
flagsOff=-g -vec 2
defines=NDEBUG "TITLE=1"
subsystem=gui
after=pack
[dependencies]
h3Vn5Qs=../engine/engine.fbp
)";

} // namespace

TEST_F(ProjectSettingsTests, NothingIsWrittenWithoutAChange) {
    open(kFull);
    const auto before = settings();
    ASSERT_EQ(before.defaults.flags, "-g   -vec 2 -exx");
    edit([&] {
        for (const int target : { Default, Debug, Release, Debug, Default }) {
            pick(target);
        }
        // To another value and back.
        pick(Debug);
        tick("-mt");
        tick("-mt", false);
        text("output.name")->SetValue("x");
        text("output.name")->SetValue("snake"); // is that of Default
        pressListButton("moveDown");
        pressListButton("moveUp");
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
    std::ignore = m_ctx->getCompilerManager().catalog().createFromCanonical("Other");
    open(kFull);
    m_project->setOptions({ .target = settings().targets[1].id });
    const auto before = settings();
    const auto options = m_project->getOptions();
    m_answers.names = { "New" };
    edit([&] {
        text("name")->SetValue("Other");
        choose("mainFile", 0);
        choose("type", 0);
        text("parameters")->SetValue("-x");
        EXPECT_EQ(targets(), "Default Debug [Release]"); // the one that is built
        tick("-mt");
        text("compiler.defines")->SetValue("A");
        pressListButton("add");
        text("output.name")->SetValue("b");
        choose("compiler.configuration", 1);
        pick(Debug);
        text("targets.name")->SetValue("Renamed");
        pressListButton("copy");
        pick(Release);
        pressListButton("remove");
        pick(1);
        pressListButton("moveDown");
        EXPECT_EQ(targets(), "Default New [Renamed] Renamed (copy)");
        press(wxID_CANCEL);
    });
    EXPECT_EQ(settings(), before);
    EXPECT_EQ(m_project->getName(), "Demo");
    EXPECT_EQ(m_project->getChosenMainFile(), m_project->findByPath(m_root / "src" / "util.bas"));
    EXPECT_EQ(m_project->getOptions(), options);
    EXPECT_FALSE(wasWritten());
}

TEST_F(ProjectSettingsTests, EachFieldEndsUpInItsTarget) {
    open("");
    m_answers.names = { " Win GUI ", "Tests" };
    edit([&] {
        EXPECT_EQ(targets(), "[Default]");
        text("compiler.defines")->SetValue("A=1\n\n TITLE=\"My app\" \n");
        text("folders.includes")->SetValue("\"third party/inc\"\ninc");
        text("folders.libraryPaths")->SetValue("lib/<$system>");
        text("linker.libraries")->SetValue("gfx\nz");
        text("linker.linkerFlags")->SetValue(" --stats ");
        text("linker.assemblerFlags")->SetValue("-as");
        text("linker.cFlags")->SetValue("-cc");
        text("output.name")->SetValue("snake");
        text("output.folder")->SetValue("bin/<$target>");
        text("output.runDir")->SetValue("data");
        text("commands.before")->SetValue(" make \"<$target>\" & dir ");
        text("commands.after")->SetValue("copy a b");
        text("compiler.others")->SetValue("-vec 2 -mt");
        tick("-exx");
        choose("type", 1);
        text("output.publicIncludes")->SetValue("inc");
        text("output.publicDefines")->SetValue("PUB");

        pressListButton("add");
        EXPECT_EQ(targets(), "Default [Win GUI]");
        EXPECT_EQ(text("targets.name")->GetValue(), "Win GUI");
        EXPECT_EQ(text("compiler.defines")->GetValue(), "");
        EXPECT_EQ(text("output.name")->GetValue(), "");
        EXPECT_EQ(text("compiler.others")->GetValue(), "");
        choose("linker.subsystem", 2);
        EXPECT_EQ(text("commands.after")->GetHint(), "copy a b");
        text("commands.after")->SetValue("copy a c");
        EXPECT_TRUE(isBold("commands.after") && !isBold("commands.before"));
        text("commands.before")->SetValue("copy a b");
        text("commands.before")->SetValue(""); // as in Default again
        EXPECT_FALSE(isBold("commands.before"));
        text("linker.libraries")->SetValue("gdi32");
        tick("-e");
        EXPECT_FALSE(box("-exx")->IsChecked());

        pressListButton("add");
        EXPECT_TRUE(box("-exx")->IsChecked());
        tick("-exx", false);
        choose("linker.subsystem", 1);
        text("compiler.others")->SetValue("-vec 4");

        pick(Default);
        EXPECT_EQ(text("compiler.others")->GetValue(), "-vec 2");
        EXPECT_TRUE(box("-mt")->IsChecked() && box("-exx")->IsChecked());
        EXPECT_EQ(text("compiler.defines")->GetValue(), "A=1\nTITLE=\"My app\"");
        pick(1);
        EXPECT_EQ(find<wxChoice>("linker.subsystem")->GetStringSelection(), "GUI");
        press(wxID_OK);
    });

    ASSERT_EQ(settings().targets.size(), 2U);
    BuildSettings expected;
    expected.type = BuildSettings::OutputType::StaticLibrary;
    expected.defaults = {
        .name = "snake",
        .output = "bin/<$target>",
        .defines = { "A=1", "TITLE=\"My app\"" },
        .includes = { "third party/inc", "inc" },
        .libraries = { "gfx", "z" },
        .libraryPaths = { "lib/<$system>" },
        .flags = "-mt -vec 2 -exx",
        .linkerFlags = "--stats",
        .assemblerFlags = "-as",
        .cFlags = "-cc",
        .before = "make \"<$target>\" & dir",
        .after = "copy a b",
        .runDir = "data",
        .publicIncludes = { "inc" },
        .publicDefines = { "PUB" },
    };
    expected.targets = {
        {
            .id = settings().targets[0].id,
            .name = "Win GUI",
            .settings = { .subsystem = TargetSettings::Subsystem::Gui, .libraries = { "gdi32" }, .flags = "-e", .after = "copy a c" },
        },
        {
            .id = settings().targets[1].id,
            .name = "Tests",
            .settings = { .subsystem = TargetSettings::Subsystem::Console, .flags = "-vec 4", .flagsOff = "-exx" },
        },
    };
    EXPECT_EQ(settings(), expected);
    EXPECT_NE(expected.targets[0].id, expected.targets[1].id);
    EXPECT_TRUE(wasWritten());
    EXPECT_EQ(m_answers.messages, "");
    // And so it is when it is read again.
    m_project = m_ctx->getWorkspaceManager().loadProject(m_root / "demo.fbp");
    ASSERT_NE(m_project, nullptr);
    EXPECT_EQ(settings(), expected);
}

TEST_F(ProjectSettingsTests, TargetsShowWhereAValueComesFrom) {
    open(kFull);
    edit([&] {
        EXPECT_FALSE(text("targets.name")->IsEnabled());
        EXPECT_EQ(text("output.runDir")->GetHint(), "folder of the program");
        EXPECT_FALSE(isGrey("-g") || isBold(box("-g")) || isBold("output.name") || isBold("compiler.defines"));
        EXPECT_EQ(inherited("compiler.defines"), "");

        pick(Debug);
        EXPECT_TRUE(text("targets.name")->IsEnabled());
        EXPECT_EQ(text("output.name")->GetHint(), "snake");
        EXPECT_FALSE(isBold("output.name"));
        EXPECT_EQ(text("output.runDir")->GetHint(), "folder of the program"); // nothing in Default either
        EXPECT_EQ(text("compiler.others")->GetHint(), "-vec 2");
        // Its own in the file, though Default has it too.
        EXPECT_TRUE(box("-g")->IsChecked() && !isGrey("-g") && isBold(box("-g")));
        EXPECT_TRUE(!box("-mt")->IsChecked() && isGrey("-mt") && !isBold(box("-mt")));
        EXPECT_EQ(inherited("compiler.defines"), "From Default: LOG, TITLE=\"My app\"");
        EXPECT_EQ(inherited("linker.libraries"), "From Default: gfx");
        EXPECT_TRUE(isBold("folders.includes"));
        EXPECT_FALSE(isBold("folders.libraryPaths"));
        // From the file, though it is that of Default.
        EXPECT_EQ(find<wxChoice>("linker.subsystem")->GetStringSelection(), "Console");
        EXPECT_TRUE(isBold("linker.subsystem"));
        EXPECT_EQ(wxJoin(find<wxChoice>("linker.subsystem")->GetStrings(), '|'), "Console|GUI");
        choose("linker.subsystem", 0);
        EXPECT_EQ(find<wxChoice>("linker.subsystem")->GetStringSelection(), "Console");
        EXPECT_FALSE(isBold("linker.subsystem"));

        pick(Release);
        EXPECT_TRUE(!box("-g")->IsChecked() && isBold(box("-g")) && !isGrey("-g")); // turned off
        EXPECT_TRUE(box("-exx")->IsChecked() && isGrey("-exx") && !isBold(box("-exx"))); // as in Default
        EXPECT_TRUE(box("-O 2")->IsChecked() && isBold(box("-O 2")) && !isGrey("-O 2"));
        EXPECT_EQ(text("compiler.others")->GetValue(), "-d \"X=1 2\"");
        EXPECT_TRUE(isBold("compiler.others") && isBold("compiler.defines"));
        EXPECT_EQ(inherited("compiler.defines"), "From Default: LOG"); // the other one is replaced
        text("compiler.defines")->SetValue("");
        EXPECT_EQ(inherited("compiler.defines"), "From Default: LOG, TITLE=\"My app\"");
        EXPECT_FALSE(isBold("compiler.defines"));
        text("output.folder")->SetValue("out");
        EXPECT_TRUE(isBold("output.folder"));
        text("output.folder")->SetValue("bin/x");
        EXPECT_FALSE(isBold("output.folder")); // as in Default
        text("output.folder")->SetValue("");
        EXPECT_EQ(text("output.folder")->GetHint(), "bin\\x");
    });
}

TEST_F(ProjectSettingsTests, FlagsGoBackToDefaultWithASecondClick) {
    open(kFull);
    const auto before = settings();
    edit([&] {
        pick(Debug);
        EXPECT_TRUE(box("-e")->IsChecked() && !box("-exx")->IsChecked()); // its own replaces that of Default
        tick("-e", false);
        EXPECT_TRUE(box("-exx")->IsChecked() && isGrey("-exx"));
        tick("-g", false);
        EXPECT_TRUE(isBold(box("-g")));
        tick("-g");
        EXPECT_TRUE(isGrey("-g") && !isBold(box("-g")));
        press(wxID_OK);
    });
    EXPECT_EQ(settings().targets[0].settings.flags, "");
    EXPECT_EQ(settings().targets[0].settings.flagsOff, "");
    EXPECT_EQ(settings().targets[1], before.targets[1]);
}

TEST_F(ProjectSettingsTests, ChangesInDefaultShowInTheTargets) {
    open(kFull);
    edit([&] {
        tick("-mt");
        tick("-g", false);
        text("compiler.others")->SetValue("-vec 4");
        text("compiler.defines")->SetValue("OTHER");
        text("output.name")->SetValue("lizard");
        choose("linker.subsystem", 2);
        pick(Debug);
        EXPECT_TRUE(box("-mt")->IsChecked() && isGrey("-mt"));
        EXPECT_TRUE(box("-g")->IsChecked() && isBold(box("-g"))); // has its own
        EXPECT_EQ(text("compiler.others")->GetHint(), "-vec 4");
        EXPECT_EQ(inherited("compiler.defines"), "From Default: OTHER");
        EXPECT_EQ(text("output.name")->GetHint(), "lizard");
        choose("linker.subsystem", 0);
        EXPECT_EQ(find<wxChoice>("linker.subsystem")->GetStringSelection(), "GUI");
    });
}

TEST_F(ProjectSettingsTests, FlagStaysWithItsTargetWhenDefaultGetsItToo) {
    open("[build]\nflags=-g\n[targets]\na4Tn8Rw=Debug\n[targets/a4Tn8Rw]\nflags=-mt\nflagsOff=-g\n");
    edit([&] {
        pick(0);
        tick("-mt");
        tick("-g", false);
        EXPECT_FALSE(isBold(box("-mt")));
        pick(Debug);
        EXPECT_TRUE(box("-mt")->IsChecked() && isBold(box("-mt")));
        EXPECT_TRUE(!box("-g")->IsChecked() && isBold(box("-g")));
        // A click changes them, and the next one goes back to Default.
        tick("-mt", false);
        tick("-mt");
        EXPECT_TRUE(isGrey("-mt"));
        tick("-g");
        tick("-g", false);
        EXPECT_TRUE(isGrey("-g"));
        press(wxID_OK);
    });
    EXPECT_EQ(settings().targets[0].settings, TargetSettings {});
}

TEST_F(ProjectSettingsTests, TargetsAreAddedCopiedAndRemoved) {
    auto& catalog = m_ctx->getCompilerManager().catalog();
    const auto slug = catalog.createFromCanonical("Other");
    open(kFull);
    const auto before = settings();
    const auto debug = before.targets[0].id;
    m_project->setOptions({ .target = debug, .configurations = { { debug, slug } } });
    m_answers.names = { "debug", "a/b", "", "Tests" }; // asks until the name is good
    edit([&] {
        pick(Default);
        EXPECT_FALSE(listButton("remove")->IsEnabled() || listButton("moveUp")->IsEnabled() || listButton("moveDown")->IsEnabled());
        pick(Debug);
        EXPECT_FALSE(listButton("moveUp")->IsEnabled());
        text("compiler.others")->SetValue("-vec 8"); // still has the focus
        pressListButton("copy");
        EXPECT_EQ(targets(), "Default Debug Release [Debug (copy)]");
        EXPECT_EQ(find<wxChoice>("compiler.configuration")->GetStringSelection(), "Other");
        EXPECT_FALSE(listButton("moveDown")->IsEnabled());
        pick(Debug);
        pressListButton("copy");
        EXPECT_EQ(targets(), "Default Debug Release Debug (copy) [Debug (copy) (copy)]");
        pressListButton("add");
        EXPECT_EQ(m_answers.messages.Freq('\n'), 3) << m_answers.messages;
        pressListButton("moveUp");
        EXPECT_EQ(targets(), "Default Debug Release Debug (copy) [Tests] Debug (copy) (copy)");
        pick(Default);
        pressListButton("copy");
        EXPECT_EQ(targets(), "Default Debug Release Debug (copy) Tests Debug (copy) (copy) [Default (copy)]");

        m_answers.answer = wxID_NO;
        pressListButton("remove");
        EXPECT_EQ(list()->GetCount(), 7U);
        m_answers.answer = wxID_YES;
        pressListButton("remove");
        pick(Debug);
        pressListButton("remove");
        EXPECT_EQ(targets(), "[Default] Release Debug (copy) Tests Debug (copy) (copy)");
        press(wxID_OK);
    });
    const auto& after = settings().targets;
    ASSERT_EQ(after.size(), 4U);
    EXPECT_EQ(after[0], before.targets[1]);
    EXPECT_EQ(after[1].settings.flags, "-g -e -vec 8");
    EXPECT_EQ(after[1].settings, after[3].settings);
    EXPECT_NE(after[1].id, debug);
    EXPECT_NE(after[1].id, after[3].id);
    EXPECT_EQ(after[2].settings, TargetSettings {});
    // The chosen one is gone, and with it its compiler configuration.
    EXPECT_EQ(m_project->getOptions(), (ProjectOptions { .configurations = { { after[1].id, slug }, { after[3].id, slug } } }));
    EXPECT_EQ(m_ctx->getCompilerManager().configurationStatusLabel(), "Default");
}

TEST_F(ProjectSettingsTests, DropdownFollowsTheDialog) {
    open(kFull);
    m_project->setOptions({ .target = settings().targets[0].id });
    m_answers.names = { "Tests" };
    const auto entries = [&] {
        auto* combo = dynamic_cast<wxComboBox*>(search(m_ctx->getUIManager().getMainFrame(), [](wxWindow* window) {
            return dynamic_cast<wxComboBox*>(window) != nullptr && dynamic_cast<wxAuiToolBar*>(window->GetParent()) != nullptr;
        }));
        return combo != nullptr ? wxJoin(combo->GetStrings(), '|') + " " + combo->GetStringSelection() : wxString {};
    };
    edit([&] {
        text("targets.name")->SetValue("Development");
        pressListButton("add");
        pressListButton("moveUp");
        press(wxID_OK);
    });
    EXPECT_EQ(entries(), "Default|Development|Tests|Release Development");
    EXPECT_EQ(m_ctx->getCompilerManager().configurationStatusLabel(), "Development");
    edit([&] {
        pressListButton("remove");
        press(wxID_OK);
    });
    EXPECT_EQ(entries(), "Default|Tests|Release Default");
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
    const auto& all = settings().defaults;
    EXPECT_EQ(all.flags, "");
    EXPECT_EQ(all.name + all.output + all.linkerFlags, "");
    EXPECT_FALSE(all.subsystem.has_value());
    EXPECT_EQ(all.defines.size() + all.includes.size() + all.libraries.size() + all.libraryPaths.size(), 0U);
    EXPECT_EQ(all.publicIncludes.size() + all.publicDefines.size(), 0U);
    EXPECT_EQ(all.before, "run me");
    EXPECT_EQ(settings().method, BuildSettings::Method::OneCall);
    EXPECT_EQ(settings().dependencies.size(), 1U);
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
    EXPECT_EQ(settings().defaults.includes, (Texts { "inc", "src" }));
    EXPECT_EQ(settings().defaults.output, "src");
    EXPECT_EQ(settings().defaults.libraryPaths, Texts { ".." });
}

TEST_F(ProjectSettingsTests, GeneralPageChangesProjectAndOptions) {
    open("");
    edit([&] {
        text("name")->SetValue("  Snake  ");
        choose("mainFile", find<wxChoice>("mainFile")->FindString("src/util.bas"));
        text("parameters")->SetValue("-level 2");
        press(wxID_OK);
    });
    EXPECT_EQ(m_project->getName(), "Snake");
    EXPECT_EQ(m_project->getChosenMainFile(), m_project->findByPath(m_root / "src" / "util.bas"));
    EXPECT_EQ(m_project->getOptions(), ProjectOptions { .parameters = "-level 2" });
    edit([&] {
        choose("mainFile", 0);
        press(wxID_OK);
    });
    EXPECT_EQ(m_project->getChosenMainFile(), nullptr);
}

TEST_F(ProjectSettingsTests, CompilerConfigurationOfATarget) {
    auto& catalog = m_ctx->getCompilerManager().catalog();
    const auto first = catalog.createFromCanonical("First");
    const auto second = catalog.createFromCanonical("Second");
    const auto standard = catalog.canonical().displayName;
    const auto entries = [&] { return wxJoin(find<wxChoice>("compiler.configuration")->GetStrings(), '|'); };
    const auto shown = [&] { return find<wxChoice>("compiler.configuration")->GetStringSelection(); };
    open(kFull);
    const auto debug = settings().targets[0].id;
    edit([&] {
        EXPECT_EQ(entries(), "Active in FBIde (" + standard + ")|First|Second");
        pick(Debug);
        EXPECT_EQ(shown(), "Active in FBIde (" + standard + ")");
        pick(0);
        choose("compiler.configuration", 1);
        EXPECT_FALSE(isBold("compiler.configuration"));
        pick(Debug);
        EXPECT_EQ(entries(), "First|" + standard + "|Second");
        EXPECT_FALSE(isBold("compiler.configuration"));
        choose("compiler.configuration", 2);
        EXPECT_TRUE(isBold("compiler.configuration"));
        pick(Release);
        EXPECT_EQ(shown(), "First");
        press(wxID_OK);
    });
    EXPECT_EQ(m_project->getOptions(), (ProjectOptions { .configurations = { { {}, first }, { debug, second } } }));
    EXPECT_FALSE(wasWritten()); // is not for the others who have the project

    // The same as in Default is one entry, also when the target has it as its own.
    edit([&] {
        choose("compiler.configuration", 2);
        pick(Debug);
        EXPECT_EQ(entries(), "Second|" + standard + "|First");
        EXPECT_EQ(shown(), "Second");
        EXPECT_TRUE(isBold("compiler.configuration"));
    });

    // Deleted in FBIde's settings: the active one is used, until there is one with that name again.
    catalog.remove(second);
    edit([&] {
        pick(Debug);
        EXPECT_EQ(shown(), "Not found, so the active one is used (" + standard + ")");
        EXPECT_TRUE(isBold("compiler.configuration"));
        press(wxID_OK);
    });
    EXPECT_EQ(m_project->getOptions().getConfiguration(debug), second);
    edit([&] {
        pick(Debug);
        choose("compiler.configuration", 0);
        press(wxID_OK);
    });
    EXPECT_EQ(m_project->getOptions(), (ProjectOptions { .configurations = { { {}, first } } }));
}

TEST_F(ProjectSettingsTests, Methods) {
    using Method = BuildSettings::Method;
    open("");
    const auto enabled = [&] {
        return std::string(find<wxCheckBox>("cmdline")->IsEnabled() ? "cmdline " : "") + (find<wxChoice>("mainFile")->IsEnabled() ? "main" : "");
    };
    edit([&] {
        EXPECT_EQ(find<wxChoice>("method")->GetSelection(), 0);
        EXPECT_EQ(enabled(), "main");
        choose("method", 1);
        EXPECT_EQ(enabled(), "cmdline main");
        EXPECT_TRUE(find<wxCheckBox>("cmdline")->GetValue());
        choose("type", 1); // a static library has no main file
        EXPECT_EQ(enabled(), "cmdline ");
        choose("method", 2); // except as the only one that fbc gets
        EXPECT_EQ(enabled(), "cmdline main");
        choose("type", 0);
        auto* cmdline = find<wxCheckBox>("cmdline");
        cmdline->SetValue(false);
        wxCommandEvent event(wxEVT_CHECKBOX, cmdline->GetId());
        event.SetInt(0);
        cmdline->ProcessWindowEvent(event);
        press(wxID_OK);
    });
    EXPECT_EQ(settings().method, Method::MainFile);
    EXPECT_FALSE(settings().useCmdline);
    EXPECT_TRUE(wasWritten());
    edit([&] {
        EXPECT_FALSE(find<wxCheckBox>("cmdline")->GetValue());
        choose("method", 0);
        press(wxID_OK);
    });
    EXPECT_EQ(settings().method, Method::Steps);
}

TEST_F(ProjectSettingsTests, Makefile) {
    open(kFull);
    const auto before = settings();
    const auto tabs = [&] {
        const auto* book = static_cast<wxNotebook*>(text("output.name")->GetGrandParent());
        wxString result;
        for (std::size_t index = 0; index < book->GetPageCount(); index++) {
            const auto title = book->GetPageText(index);
            result += (index == 0 ? "" : " ") + (static_cast<int>(index) == book->GetSelection() ? "[" + title + "]" : title);
        }
        return result;
    };
    edit([&] {
        auto* pages = dynamic_cast<wxNotebook*>(search(m_dialog, [](wxWindow* window) { return dynamic_cast<wxNotebook*>(window) != nullptr; }));
        const auto size = m_dialog->GetSize();
        pages->SetSelection(1);
        EXPECT_EQ(tabs(), "[Compiler] Folders Linker Output Commands");
        pages->SetSelection(0);
        choose("method", 3);
        pages->SetSelection(1);
        EXPECT_EQ(tabs(), "[Makefile] Compiler Folders Output Commands");
        EXPECT_EQ(m_dialog->GetSize(), size);
        EXPECT_FALSE(text("compiler.others")->IsEnabled() || box("-g")->IsThisEnabled() == box("-g")->IsEnabled());
        EXPECT_TRUE(find<wxChoice>("compiler.configuration")->IsEnabled());
        EXPECT_EQ(text("make.arguments")->GetValue(), kCompilerForMake); // so that it uses the right compiler
        EXPECT_EQ(text("make.clean")->GetHint(), "clean");
        text("make.makefile")->SetValue("build\\app.mk");
        text("make.build")->SetValue("all");
        pick(Debug);
        EXPECT_EQ(text("make.build")->GetHint(), "all");
        text("make.run")->SetValue("run");
        text("make.arguments")->SetValue("DEBUG=1\n");
        press(wxID_OK);
    });
    EXPECT_EQ(settings().method, BuildSettings::Method::Makefile);
    EXPECT_EQ(settings().defaults.makeArguments, Texts { kCompilerForMake });
#ifdef __WXMSW__
    EXPECT_EQ(settings().defaults.makefile, "build/app.mk");
#endif
    EXPECT_EQ(settings().targets[0].settings.makeRun, "run");
    EXPECT_EQ(settings().targets[0].settings.makeArguments, Texts { "DEBUG=1" });
    EXPECT_EQ(settings().defaults.flags, before.defaults.flags); // for when that is used again
    edit([&] {
        choose("method", 0);
        dynamic_cast<wxNotebook*>(search(m_dialog, [](wxWindow* window) { return dynamic_cast<wxNotebook*>(window) != nullptr; }))->SetSelection(1);
        EXPECT_FALSE(tabs().Contains("Makefile"));
        EXPECT_TRUE(tabs().Contains("Folders Linker Output"));
    });
}

TEST_F(ProjectSettingsTests, SourceDecides) {
    // This program plays the compiler, see `compile` in uimain.cpp.
    auto& compiler = m_ctx->getConfigManager().config()["compiler"];
    compiler["path"] = wxStandardPaths::Get().GetExecutablePath();
    compiler["compileCommand"] = R"("<$fbc>" "<$file>")";
    m_ctx->getCompilerManager().catalog().reload();
    std::ofstream(m_root / "main.bas") << "#cmdline \"-dll -x win.dll -s gui\"\n";
    open("[build]\nname=game\nmethod=oneCall\n");
    const auto shown = [&] { return find<wxStaticText>("sourceOptions")->GetLabelText(); };
    edit([&] {
        EXPECT_TRUE(pumpUntil([&] { return !shown().empty(); })); // fbc answers
        EXPECT_EQ(shown(), "#Cmdline in main.bas: -dll -x win.dll -s gui");
        EXPECT_EQ(find<wxChoice>("type")->GetSelection(), 2);
        EXPECT_FALSE(find<wxChoice>("type")->IsEnabled() || text("output.name")->IsEnabled() || text("output.folder")->IsEnabled());
        EXPECT_TRUE(text("output.runDir")->IsEnabled());
        EXPECT_FALSE(find<wxChoice>("linker.subsystem")->IsEnabled());
        EXPECT_EQ(find<wxChoice>("linker.subsystem")->GetStringSelection(), "GUI");
        choose("method", 0);
        dynamic_cast<wxNotebook*>(search(m_dialog, [](wxWindow* window) { return dynamic_cast<wxNotebook*>(window) != nullptr; }))->SetSelection(1);
        EXPECT_EQ(shown(), "");
        EXPECT_EQ(find<wxChoice>("type")->GetSelection(), 0);
        EXPECT_TRUE(find<wxChoice>("type")->IsEnabled() && text("output.name")->IsEnabled() && text("output.folder")->IsEnabled());
        EXPECT_TRUE(find<wxChoice>("linker.subsystem")->IsEnabled());
        press(wxID_OK);
    });
    EXPECT_EQ(settings().type, BuildSettings::OutputType::Executable);
    EXPECT_EQ(settings().defaults.name, "game");
}

TEST_F(ProjectSettingsTests, StaysOpenAtWhatCannotBeUsed) {
    open(kFull);
    const auto before = settings();
    edit([&] {
        text("name")->SetValue(" ");
        press(wxID_OK);
        EXPECT_TRUE(m_dialog->IsModal());
        text("name")->SetValue("Demo");

        pick(Release);
        text("compiler.others")->SetValue("-target dos");
        pick(Default);
        press(wxID_OK);
        EXPECT_TRUE(m_dialog->IsModal());
        EXPECT_EQ(targets(), "Default Debug [Release]");
        EXPECT_EQ(text("compiler.others")->GetValue(), "-target dos");
        EXPECT_TRUE(text("compiler.others")->IsShownOnScreen());
        text("compiler.others")->SetValue("");

        pick(Debug);
        text("output.name")->SetValue("bin/snake");
        pick(Default);
        press(wxID_OK);
        EXPECT_TRUE(m_dialog->IsModal());
        EXPECT_EQ(text("output.name")->GetValue(), "bin/snake");
        EXPECT_TRUE(text("output.name")->IsShownOnScreen());
        text("output.name")->SetValue("");
        EXPECT_TRUE(m_answers.messages.StartsWith("Project name cannot be empty.\n")) << m_answers.messages;
        EXPECT_TRUE(m_answers.messages.Contains("\"-target\"")) << m_answers.messages;
        EXPECT_TRUE(m_answers.messages.Contains("\"bin/snake\"")) << m_answers.messages;

        for (const auto* name : { "", "release", "default", "a/b" }) {
            pick(Debug);
            text("targets.name")->SetValue(name);
            pressListButton("copy"); // also when the name can't be used
            pressListButton("remove");
            m_answers.messages.clear();
            press(wxID_OK);
            EXPECT_TRUE(m_dialog->IsModal());
            EXPECT_TRUE(list()->IsSelected(Debug)) << name;
            EXPECT_EQ(m_answers.messages.Freq('\n'), 1) << m_answers.messages;
        }
    });
    EXPECT_EQ(settings(), before);
    EXPECT_FALSE(wasWritten());
}

/// The page Dependencies. Next to the project there is a library `engine`, which uses `base`.
class ProjectDependenciesPageTests : public ProjectSettingsTests {
protected:
    void SetUp() override {
        ProjectSettingsTests::SetUp();
        make("base", "Base", "type=staticLibrary\n");
        make("engine", "My Engine", "type=dynamicLibrary\n[dependencies]\nh3Vn5Qs=../base/base.fbp\n");
        make("tool", "Tool", "");
    }

    void make(const std::string& name, const std::string& title, const std::string& build) const {
        fs::create_directories(m_dir / name);
        std::ofstream(m_dir / name / (name + ".fbp"), std::ios::binary) << "format=1\nname=" << title << "\n[build]\n"
                                                                        << build;
    }

    [[nodiscard]] auto rows() const -> wxListView* { return find<wxListView>("dependencies.list"); }
    /// The rows, such as `../tool/tool.fbp|Tool|Executable`, with a `!` before those that have a problem.
    [[nodiscard]] auto shown() const -> wxString {
        wxString text;
        for (int row = 0; row < rows()->GetItemCount(); row++) {
            text += (rows()->GetItemTextColour(row).IsOk() && rows()->GetItemTextColour(row) != rows()->GetForegroundColour() ? "!" : "")
                  + rows()->GetItemText(row, 0) + "|" + rows()->GetItemText(row, 1) + "|" + rows()->GetItemText(row, 2) + "\n";
        }
        return text;
    }
    void pressButton(const wxString& name) const {
        auto* button = find<wxButton>("dependencies." + name);
        ASSERT_TRUE(button->IsEnabled()) << name;
        wxCommandEvent event(wxEVT_BUTTON, button->GetId());
        button->ProcessWindowEvent(event);
    }
    /// Add the project file `path`, and return the message about it.
    auto addFile(const fs::path& path) -> wxString {
        m_answers.file = path;
        m_answers.messages.clear();
        pressButton("add");
        return m_answers.messages;
    }
    [[nodiscard]] auto fileOf(const std::string& name) const -> fs::path { return m_dir / name / (name + ".fbp"); }
};

TEST_F(ProjectDependenciesPageTests, AddAndRemove) {
    open("");
    edit([&] {
        EXPECT_EQ(shown(), "");
        EXPECT_FALSE(find<wxButton>("dependencies.remove")->IsEnabled());
        EXPECT_EQ(addFile(fileOf("tool")), "");
        EXPECT_EQ(addFile(fileOf("engine")), "");
        EXPECT_EQ(shown(), "../tool/tool.fbp|Tool|Executable\n../engine/engine.fbp|My Engine|Dynamic library\n");
        EXPECT_EQ(rows()->GetFirstSelected(), 1);
        press(wxID_CANCEL);
    });
    EXPECT_FALSE(wasWritten());
    EXPECT_TRUE(settings().dependencies.empty());

    edit([&] {
        std::ignore = addFile(fileOf("tool"));
        std::ignore = addFile(fileOf("engine"));
        rows()->Select(0);
        pressButton("remove");
        EXPECT_EQ(shown(), "../engine/engine.fbp|My Engine|Dynamic library\n");
        EXPECT_EQ(rows()->GetFirstSelected(), 0);
        EXPECT_FALSE(wasWritten());
        press(wxID_OK);
    });
    ASSERT_EQ(settings().dependencies.size(), 1U);
    EXPECT_EQ(settings().dependencies[0].path, "../engine/engine.fbp");
    EXPECT_EQ(m_project->getDependencies()->projects.size(), 2U); // used from now on
    std::ifstream in(m_root / "demo.fbp", std::ios::binary);
    const std::string text { std::istreambuf_iterator(in), {} };
    EXPECT_NE(text.find("[dependencies]\n" + settings().dependencies[0].id.string().utf8_string() + "=../engine/engine.fbp\n"), std::string::npos) << text;

    edit([&] {
        rows()->Select(0);
        pressButton("remove");
        EXPECT_FALSE(find<wxButton>("dependencies.remove")->IsEnabled());
        press(wxID_OK);
    });
    EXPECT_TRUE(settings().dependencies.empty());
}

TEST_F(ProjectDependenciesPageTests, UsedProjectHasNothingThatTheOpenOneDecides) {
    make("tool", "Tool", "type=staticLibrary\n[targets]\nq7Lm2Xc=Debug\na4Tn8Rw=Release\n");
    open("[targets]\nc7Lm2Xc=Release\n[dependencies]\nh3Vn5Qs=../tool/tool.fbp\n");
    auto options = m_project->getOptions();
    options.target = m_project->getBuildSettings().targets[0].id;
    m_project->setOptions(options);
    auto* openOne = m_project;
    m_project = m_ctx->getWorkspaceManager().getUsedProjects().at(0).project.get();
    edit([&] {
        EXPECT_EQ(wxWindow::FindWindowByName("parameters", m_dialog), nullptr);
        EXPECT_EQ(wxWindow::FindWindowByName("compiler.configuration", m_dialog), nullptr);
        EXPECT_EQ(targets(), "Default Debug [Release]"); // what the open one builds
        text("name")->SetValue("Tools");
        text("output.publicDefines")->SetValue("TOOLS");
        press(wxID_OK);
    });
    EXPECT_EQ(m_project->getName(), "Tools");
    EXPECT_FALSE(wasWritten()); // the open one
    EXPECT_FALSE(fs::exists(m_dir / "tool" / ".fbide"));
    EXPECT_EQ(openOne->getDependencies()->projects.at(0)->getName(), "Tools"); // for the next build
}

TEST_F(ProjectDependenciesPageTests, RefusesWhatCannotWork) {
    open("[dependencies]\nh3Vn5Qs=../engine/engine.fbp\n");
    make("user", "User", "[dependencies]\nh3Vn5Qs=../demo/demo.fbp\n");
    make("broken", "Broken", "nonsense\n<<<<<<< ours\n");
    edit([&] {
        const auto before = shown();
        EXPECT_EQ(addFile(m_root / "demo.fbp"), "A project cannot use itself.\n");
        EXPECT_TRUE(addFile(m_dir / "engine" / ".." / "engine" / "engine.fbp").Contains("already in the list")) << m_answers.messages;
        const auto loop = addFile(fileOf("user"));
        EXPECT_TRUE(loop.StartsWith("These projects use each other")) << loop;
        EXPECT_TRUE(loop.Contains("user.fbp")) << loop;
        EXPECT_TRUE(addFile(fileOf("broken")).Contains("merge conflicts")) << m_answers.messages;
        EXPECT_TRUE(addFile("//server.invalid/share/far.fbp").Contains("Connect a drive letter")) << m_answers.messages;
        EXPECT_EQ(shown(), before);
        press(wxID_OK);
    });
    EXPECT_FALSE(wasWritten());
}

TEST_F(ProjectDependenciesPageTests, SaysWhichOnesHaveAProblem) {
    make("user", "User", "type=staticLibrary\n[dependencies]\nh3Vn5Qs=../demo/demo.fbp\n");
    fs::remove(fileOf("base"));
    open("[dependencies]\na1Vn5Qs=../engine/engine.fbp\nb1Vn5Qs=../gone/gone.fbp\nc1Vn5Qs=../tool/tool.fbp\nd1Vn5Qs=../user/user.fbp\n");
    EXPECT_EQ(m_answers.messages, "");
    edit([&] {
        EXPECT_EQ(
            shown(),
            "!../engine/engine.fbp|My Engine: Uses base.fbp, which cannot be loaded|Dynamic library\n"
            "!../gone/gone.fbp|The project file could not be read.|\n"
            "../tool/tool.fbp|Tool|Executable\n"
            "!../user/user.fbp|User: Leads to a loop|Static library\n"
        );
        press(wxID_OK);
    });
    EXPECT_FALSE(wasWritten()); // they stay
    EXPECT_EQ(m_answers.messages, "");
}
