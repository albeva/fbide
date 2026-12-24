//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
#include <fstream>
#include "IdeTest.hpp"
#include "Wizard.hpp"
#include "config/Value.hpp"
#include "document/Document.hpp"
#include "document/DocumentManager.hpp"
#include "editor/Editor.hpp"
#include "workspace/Project.hpp"
#include "workspace/WorkspaceManager.hpp"
#include "workspace/settings/ProjectSettingsDialog.hpp"

using namespace fbide;
namespace fs = std::filesystem;

/// `work` is where projects are created. `work/demo` has one that can be opened.
class ProjectWizardTests : public IdeTest {
protected:
    void SetUp() override {
        IdeTest::SetUp();
        m_work = m_dir / "work";
        write("work/demo/demo.fbp", "format=1\nname=Demo\n[files]\nd4Rb9nW=main.bas\n");
        write("work/demo/main.bas", "print 1\n");
        m_ctx->getConfigManager().config()["paths"]["projects"] = toWxString(m_work);
    }

    void write(const std::string& path, const std::string& text) const {
        fs::create_directories((m_dir / path).parent_path());
        std::ofstream(m_dir / path, std::ios::binary) << text;
    }
    [[nodiscard]] auto read(const std::string& path) const -> std::string {
        std::ifstream in(m_dir / path, std::ios::binary);
        return { std::istreambuf_iterator(in), {} };
    }
    [[nodiscard]] auto workspace() const -> WorkspaceManager& { return m_ctx->getWorkspaceManager(); }
    /// Path of the document in front, relative to `work`.
    [[nodiscard]] auto shownFile() const -> std::string {
        const auto* document = m_ctx->getDocumentManager().getActive();
        return document != nullptr ? document->getFilePath().lexically_relative(m_work).generic_string() : "";
    }

    /// The labels and fields of the second page, when they are visible and don't cover each other.
    static void checkLayout(const Wizard& wizard) {
        const auto* page = wizard.find<wxTextCtrl>("name")->GetParent();
        const auto& all = page->GetChildren();
        for (const auto* first : all) {
            EXPECT_TRUE(page->GetClientRect().Contains(first->GetRect())) << first->GetName();
            for (const auto* second : all) {
                EXPECT_TRUE(first == second || !first->GetRect().Intersects(second->GetRect())) << first->GetName() << " and " << second->GetName();
            }
        }
    }

    auto openDemo() -> Project& {
        auto* project = workspace().loadProject(m_work / "demo" / "demo.fbp");
        EXPECT_NE(project, nullptr);
        pump(20);
        return *project;
    }

    fs::path m_work;
};

TEST_F(ProjectWizardTests, CreatesProject) {
    Wizard wizard([&](Wizard& self) {
        EXPECT_EQ(self.dialog()->GetTitle(), "New Project");
        EXPECT_EQ(self.selected(), Wizard::Console);
        EXPECT_FALSE(self.button(wxID_BACKWARD)->IsEnabled());
        self.press(wxID_OK);
        EXPECT_TRUE(self.button(wxID_BACKWARD)->IsEnabled());
        EXPECT_EQ(self.find<wxTextCtrl>("name")->GetValue(), "untitled");
        EXPECT_EQ(self.find<wxTextCtrl>("location")->GetValue(), toWxString(m_work));
        EXPECT_EQ(self.find<wxCheckBox>("useIt"), nullptr) << "no project is open";
        self.enter("name", " my game ");
        self.folder = m_dir / "other";
        fs::create_directories(self.folder);
        self.press(self.find<wxButton>("location.browse")->GetId());
        self.choose("method", 1);
        self.press(wxID_OK);
    });
    const auto* created = workspace().newProject();
    ASSERT_NE(created, nullptr);
    EXPECT_EQ(wizard.shown, 1);
    EXPECT_EQ(wizard.messages, "");
    EXPECT_EQ(workspace().getProject(), created);
    EXPECT_EQ(created->getProjectFile(), m_dir / "other" / "my game" / "my game.fbp");
    EXPECT_EQ(created->getName(), "my game");
    EXPECT_EQ(created->getBuildSettings().method, BuildSettings::Method::OneCall);
    ASSERT_NE(created->getChosenMainFile(), nullptr);
    EXPECT_EQ(shownFile(), "../other/my game/main.bas");

    // It proposes the same place again, and a name that is free there.
    fs::create_directories(m_dir / "other" / "untitled");
    fs::create_directories(m_dir / "other" / "untitled2");
    Wizard next([&](Wizard& self) {
        self.press(wxID_OK);
        EXPECT_EQ(self.find<wxTextCtrl>("name")->GetValue(), "untitled3");
        EXPECT_EQ(self.find<wxTextCtrl>("location")->GetValue(), toWxString(m_dir / "other"));
    });
    EXPECT_EQ(workspace().newProject(), nullptr);
    EXPECT_EQ(next.shown, 1);
    EXPECT_EQ(workspace().getProject(), created);
    EXPECT_FALSE(fs::exists(m_dir / "other" / "untitled3"));
}

TEST_F(ProjectWizardTests, KeepsWhatWasEntered) {
    const Wizard wizard([&](Wizard& self) {
        Wizard::fill(Wizard::Console, "engine", m_work)(self);
        checkLayout(self);
        self.choose("method", 3);
        self.press(wxID_BACKWARD);
        EXPECT_FALSE(self.button(wxID_BACKWARD)->IsEnabled());
        self.press(wxID_OK);
        EXPECT_EQ(self.find<wxChoice>("method")->GetSelection(), 3);

        self.press(wxID_BACKWARD);
        self.select(Wizard::StaticLibrary);
        self.press(wxID_OK);
        checkLayout(self);
        EXPECT_EQ(self.find<wxTextCtrl>("name")->GetValue(), "engine");
        EXPECT_EQ(self.find<wxChoice>("method")->GetSelection(), 0) << "the one of this template";
        self.tick("createFolder", false);
        self.press(wxID_OK);
    });
    const auto* created = workspace().newProject();
    ASSERT_NE(created, nullptr);
    EXPECT_EQ(created->getProjectFile(), m_work / "engine.fbp");
    EXPECT_EQ(created->getBuildSettings().type, BuildSettings::OutputType::StaticLibrary);
    EXPECT_TRUE(fs::exists(m_work / "src" / "engine.bas"));
    EXPECT_EQ(shownFile(), "src/engine.bas");
    EXPECT_EQ(m_ctx->getConfigManager().config().get_or("paths.projects", ""), toWxString(m_work)) << "not the folder of a project";
}

TEST_F(ProjectWizardTests, NeedsATemplate) {
    const Wizard wizard([&](Wizard& self) {
        self.list()->Select(Wizard::Console, false);
        EXPECT_FALSE(self.button(wxID_OK)->IsEnabled());
        self.select(Wizard::Graphics);
        EXPECT_TRUE(self.button(wxID_OK)->IsEnabled());

        wxListEvent event(wxEVT_LIST_ITEM_ACTIVATED, self.list()->GetId()); // a double-click
        self.list()->ProcessWindowEvent(event);
        const auto isNext = [&] { return self.button(wxID_BACKWARD)->IsEnabled(); };
        EXPECT_TRUE(isNext());
#ifdef __WXMSW__
        // Enter goes on by one page only, it doesn't press the button there too.
        self.press(wxID_BACKWARD);
        ::PostMessage(self.list()->GetHWND(), WM_KEYDOWN, VK_RETURN, 0);
        EXPECT_TRUE(pumpUntil(isNext));
        pump(50);
        EXPECT_TRUE(self.dialog()->IsShown());
#endif
    });
    EXPECT_EQ(workspace().newProject(), nullptr);
    EXPECT_EQ(wizard.shown, 1);
}

TEST_F(ProjectWizardTests, NeedsANameAndAFolder) {
    const Wizard wizard([&](Wizard& self) {
        Wizard::fill(Wizard::Console, "", m_work)(self);
        const auto canCreate = [&] { return self.button(wxID_OK)->IsEnabled(); };
        EXPECT_FALSE(canCreate());
        self.enter("name", "a/b");
        EXPECT_TRUE(canCreate());
        self.press(wxID_OK);
        EXPECT_EQ(self.messages, "This name cannot be used as a file name.\n");
        self.messages.clear();
        self.enter("name", "game");
        self.enter("location", "  ");
        EXPECT_FALSE(canCreate());
        self.enter("location", "work");
        self.press(wxID_OK);
        EXPECT_EQ(self.messages, "Enter the full path of a folder.\n");
        self.messages.clear();
        EXPECT_TRUE(self.dialog()->IsShown());
        self.enter("location", "\"" + toWxString(m_work) + "\""); // pasted from the file manager
        self.press(wxID_OK);
        EXPECT_EQ(self.messages, "");
    });
    const auto* created = workspace().newProject();
    ASSERT_NE(created, nullptr);
    EXPECT_EQ(created->getProjectFile(), m_work / "game" / "game.fbp");
}

TEST_F(ProjectWizardTests, DoesNotReplaceFiles) {
    openDemo();
    const auto before = read("work/demo/demo.fbp");
    const Wizard wizard([&](Wizard& self) {
        Wizard::make(Wizard::Console, "demo", m_work)(self);
        EXPECT_TRUE(self.dialog()->IsShown()) << "stays open";
        EXPECT_TRUE(self.messages.Contains(toWxString(m_work / "demo" / "main.bas") + "\n" + toWxString(m_work / "demo" / "demo.fbp"))) << self.messages;
    });
    EXPECT_EQ(workspace().newProject(), nullptr);
    EXPECT_EQ(read("work/demo/demo.fbp"), before);
    EXPECT_EQ(read("work/demo/main.bas"), "print 1\n");
}

TEST_F(ProjectWizardTests, NewProjectReplacesTheOpenOneOnceItIsWritten) {
    const auto& demo = openDemo();
    workspace().openFile(m_work / "demo" / "main.bas")->getEditor()->SetText("changed");
    auto& documents = m_ctx->getDocumentManager();
    {
        Wizard wizard({
            Wizard::make(Wizard::Empty, "game", m_work),
            [&](Wizard& self) {
                EXPECT_EQ(self.find<wxTextCtrl>("name")->GetValue(), "game") << "as the user has left it";
            },
        });
        wizard.answer = wxID_CANCEL; // to saving
        EXPECT_EQ(workspace().newProject(), nullptr);
        EXPECT_EQ(wizard.shown, 2);
    }
    EXPECT_FALSE(fs::exists(m_work / "game"));
    EXPECT_EQ(workspace().getProject(), &demo);
    EXPECT_EQ(documents.getModifiedCount(), 1U);
    {
        write("work/file", ""); // where a folder must go
        Wizard wizard(Wizard::make(Wizard::Empty, "game", m_work / "file"));
        EXPECT_EQ(workspace().newProject(), nullptr);
        EXPECT_EQ(wizard.shown, 2);
        EXPECT_TRUE(wizard.messages.Contains("Could not read or write")) << wizard.messages;
    }
    EXPECT_EQ(workspace().getProject(), &demo);
    EXPECT_EQ(documents.getCount(), 1U);
    {
        const Wizard wizard(Wizard::make(Wizard::Empty, "game", m_work));
        const auto* created = workspace().newProject();
        ASSERT_NE(created, nullptr);
        EXPECT_EQ(workspace().getProject(), created);
        EXPECT_TRUE(created->getRoot()->getFolder()->children.empty());
    }
    EXPECT_EQ(documents.getCount(), 0U);
    EXPECT_EQ(read("work/demo/main.bas"), "changed");
}

TEST_F(ProjectWizardTests, NewProjectHasItsOwnSession) {
    openDemo();
    workspace().openFile(m_work / "demo" / "main.bas");
    write("work/demo/util.bas", "print 2\n");
    {
        // For a folder that has code already.
        const Wizard wizard([&](Wizard& self) {
            Wizard::fill(Wizard::Empty, "my game", m_work / "demo")(self);
            self.tick("createFolder", false);
            self.press(wxID_OK);
        });
        auto* created = workspace().newProject();
        ASSERT_NE(created, nullptr);
        EXPECT_EQ(created->getSessionPath(), m_work / "demo" / ".fbide" / "my game" / "session.ini");
        EXPECT_NE(read("work/demo/my game.fbp").find("session=.fbide/my game/session.ini\n"), std::string::npos);
        ASSERT_TRUE(created->addExisting(m_work / "demo" / "util.bas").has_value());
    }
    workspace().openFile(m_work / "demo" / "util.bas");

    // Each project gets its own tabs back.
    const Wizard yes([](Wizard&) {});
    auto& documents = m_ctx->getDocumentManager();
    for (const auto& [project, file] : { std::pair { "demo.fbp", "main.bas" }, { "my game.fbp", "util.bas" } }) {
        ASSERT_NE(workspace().loadProject(m_work / "demo" / project), nullptr);
        ASSERT_EQ(documents.getCount(), 1U) << project;
        EXPECT_EQ(documents.getActive()->getFilePath().filename(), file);
    }
}

TEST_F(ProjectWizardTests, OpenProjectCanUseTheNewOne) {
    const auto& demo = openDemo();
    {
        const Wizard wizard([&](Wizard& self) {
            Wizard::fill(Wizard::StaticLibrary, "engine", m_work)(self);
            EXPECT_FALSE(self.find<wxCheckBox>("useIt")->GetValue());
            EXPECT_EQ(self.find<wxCheckBox>("useIt")->GetLabelText(), "Use it in \"Demo\"");
            self.tick("useIt");
            self.press(wxID_OK);
        });
        EXPECT_EQ(workspace().newProject(), nullptr);
    }
    EXPECT_EQ(workspace().getProject(), &demo);
    ASSERT_EQ(demo.getBuildSettings().dependencies.size(), 1U);
    EXPECT_EQ(demo.getBuildSettings().dependencies[0].path, "../engine/engine.fbp");
    const auto projects = workspace().getProjects();
    ASSERT_EQ(projects.size(), 2U);
    EXPECT_EQ(projects[1]->getName(), "engine");
    EXPECT_EQ(shownFile(), "engine/src/engine.bas");
    EXPECT_EQ(workspace().getProjectToBuild(), &demo);

    // The new one gets one of its own.
    {
        const Wizard wizard([&](Wizard& self) {
            EXPECT_EQ(self.dialog()->GetTitle(), "New Project for engine");
            EXPECT_EQ(self.selected(), Wizard::StaticLibrary);
            self.press(wxID_OK);
            EXPECT_EQ(self.find<wxTextCtrl>("location")->GetValue(), toWxString(m_work)) << "next to it";
            EXPECT_EQ(self.find<wxCheckBox>("useIt"), nullptr);
            self.enter("name", "base");
            self.press(wxID_OK);
        });
        workspace().addNewProject(*projects[1]);
    }
    EXPECT_EQ(projects[1]->getBuildSettings().dependencies.at(0).path, "../base/base.fbp");
    EXPECT_EQ(workspace().getProjects().size(), 3U);
    EXPECT_EQ(shownFile(), "base/src/base.bas");
    EXPECT_TRUE(workspace().closeProject());
    EXPECT_NE(read("work/engine/engine.fbp").find("=../base/base.fbp"), std::string::npos) << "is saved";
    EXPECT_NE(read("work/demo/demo.fbp").find("=../engine/engine.fbp"), std::string::npos);
}

TEST_F(ProjectWizardTests, ProjectSettingsCreateADependency) {
    auto& demo = openDemo();
    const auto edit = [&](const wxString& name, const int close) {
        ProjectSettingsDialog dialog(m_ctx->getUIManager().getMainFrame(), *m_ctx, demo);
        dialog.create();
        const auto press = [&](wxWindow* target, const int id) {
            wxCommandEvent event(wxEVT_BUTTON, id);
            target->ProcessWindowEvent(event);
        };
        dialog.CallAfter([&] {
            auto* button = wxWindow::FindWindowByName("dependencies.create", &dialog);
            press(button, button->GetId());
            const auto* list = dynamic_cast<wxListView*>(wxWindow::FindWindowByName("dependencies.list", &dialog));
            EXPECT_EQ(list->GetItemCount(), 1);
            EXPECT_EQ(list->GetItemText(0), "../" + name + "/" + name + ".fbp");
            EXPECT_EQ(list->GetFirstSelected(), 0);
            press(&dialog, close);
        });
        const Wizard wizard(Wizard::make(Wizard::DynamicLibrary, name, m_work));
        dialog.ShowModal();
    };
    edit("one", wxID_CANCEL);
    EXPECT_TRUE(demo.getBuildSettings().dependencies.empty());
    edit("two", wxID_OK);
    ASSERT_EQ(demo.getBuildSettings().dependencies.size(), 1U);
    EXPECT_EQ(demo.getBuildSettings().dependencies[0].path, "../two/two.fbp");
}

TEST_F(ProjectWizardTests, AsksForWhatTheTemplateNeeds) {
    write("ide/templates/plugin/template.ini",
        "[template]\nname=Plugin\norder=0\n[build]\nmain=main.bas\nmethods=mainFile\n"
        "[targets/Only]\nincludes=___sdk___/inc\n"
        "[options/sdk]\ntype=folder\nlabel=SDK folder\nrequired=yes\n"
        "[options/title]\nlabel=Title\nvalue=My plugin\n"
        "[options/colour]\ntype=choice\nlabel=Colour\nchoices=red blue\n");
    write("ide/templates/plugin/files/main.bas", "' ___title___ ___colour___\n");
    fs::create_directories(m_dir / "sdk");
    const Wizard wizard([&](Wizard& self) {
        self.press(wxID_OK);
        EXPECT_EQ(self.find<wxChoice>("method"), nullptr) << "nothing to choose";
        EXPECT_FALSE(self.button(wxID_OK)->IsEnabled());
        self.folder = m_dir / "sdk";
        checkLayout(self);
        self.press(self.find<wxButton>("option.sdk.browse")->GetId());
        EXPECT_EQ(self.find<wxTextCtrl>("option.title")->GetValue(), "My plugin");
        self.enter("option.title", "Best plugin");
        self.choose("option.colour", 1);
        self.enter("name", "plugin");
        self.press(wxID_OK);
    });
    const auto* created = workspace().newProject();
    ASSERT_NE(created, nullptr);
    EXPECT_EQ(read("work/plugin/main.bas"), "' Best plugin blue\n");
    ASSERT_EQ(created->getBuildSettings().targets.size(), 1U);
    EXPECT_EQ(created->getBuildSettings().targets[0].name, "Only");
    EXPECT_EQ(created->getBuildSettings().targets[0].settings.includes, std::vector<wxString> { "../../sdk/inc" });
    EXPECT_EQ(created->getBuildSettings().method, BuildSettings::Method::MainFile);
}

TEST_F(ProjectWizardTests, NoTemplates) {
    fs::remove_all(m_dir / "ide" / "templates");
    const Wizard wizard([&](Wizard& self) {
        EXPECT_FALSE(self.button(wxID_OK)->IsEnabled());
        EXPECT_EQ(self.selected(), wxNOT_FOUND);
    });
    EXPECT_EQ(workspace().newProject(), nullptr);
}

/// The texts in the language files are for the templates that come with FBIde, and the icons can be read.
TEST_F(ProjectWizardTests, BundledTemplatesHaveTextsAndIcons) {
    const auto templates = ProjectTemplate::loadAll(m_ctx->getConfigManager());
    EXPECT_EQ(templates.size(), 5U);
    for (const auto& source : templates) {
        EXPECT_EQ(m_ctx->tr("project.templates." + source.id), source.name);
        const wxIconBundle icons(toWxString(source.getIconFile()), wxBITMAP_TYPE_ICO);
        EXPECT_EQ(icons.GetIconCount(), 8U) << source.id;
    }
}
