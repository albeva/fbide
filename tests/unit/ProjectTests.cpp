//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
#include <algorithm>
#include <fstream>
#ifdef __WXMSW__
#include <share.h>
#endif
#include <wx/confbase.h>
#include <wx/dir.h>
#include <wx/ffile.h>
#include <wx/fileconf.h>
#include <wx/filefn.h>
#include <wx/filename.h>
#include <gtest/gtest.h>
#include "compiler/CompilerConfigCatalog.hpp"
#include "config/ConfigManager.hpp"
#include "config/Version.hpp"
#include "document/Document.hpp"
#include "workspace/EphemeralProject.hpp"
#include "workspace/Project.hpp"
#include "workspace/ProjectBase.hpp"
#include "workspace/ProjectFile.hpp"
#include "workspace/ProjectSession.hpp"

using namespace fbide;
namespace fs = std::filesystem;

namespace {

/// RAII scratch directory used as the project root for tests. Auto-cleans
/// on destruction.
class TempDir final {
public:
    TempDir() {
        const auto base = wxFileName::CreateTempFileName("fbide_proj_test");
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
        wxFFile out(full, "w");
        out.Write(contents);
    }

private:
    wxString m_path;
};

} // namespace

// --- ID types --------------------------------------------------------------

TEST(ProjectIdTest, DefaultIsInvalid) {
    constexpr ProjectBase::Id id;
    EXPECT_FALSE(static_cast<bool>(id));
}

TEST(ProjectIdTest, GeneratedIsValid) {
    const auto id = ProjectBase::Id::generate();
    EXPECT_TRUE(static_cast<bool>(id));
}

TEST(ProjectIdTest, GeneratedAreUnique) {
    const auto lhs = ProjectBase::Id::generate();
    const auto rhs = ProjectBase::Id::generate();
    EXPECT_NE(lhs, rhs);
}

TEST(ProjectIdTest, CopyIsEqual) {
    const auto original = ProjectBase::Id::generate();
    const auto copy = original;
    EXPECT_EQ(original, copy);
}

TEST(ProjectIdTest, Hashable) {
    std::unordered_map<ProjectBase::Id, int> map;
    const auto first = ProjectBase::Id::generate();
    const auto second = ProjectBase::Id::generate();
    map[first] = 1;
    map[second] = 2;
    EXPECT_EQ(map[first], 1);
    EXPECT_EQ(map[second], 2);
}

TEST(ProjectNodeIdTest, DefaultIsInvalid) {
    constexpr Project::Node::Id id;
    EXPECT_FALSE(static_cast<bool>(id));
}

TEST(ProjectNodeIdTest, GeneratedIsValid) {
    const auto id = Project::Node::Id::generate();
    EXPECT_TRUE(static_cast<bool>(id));
}

TEST(ProjectNodeIdTest, GeneratedAreUnique) {
    const auto lhs = Project::Node::Id::generate();
    const auto rhs = Project::Node::Id::generate();
    EXPECT_NE(lhs, rhs);
}

TEST(ProjectNodeIdTest, Hashable) {
    std::unordered_map<Project::Node::Id, int> map;
    const auto first = Project::Node::Id::generate();
    const auto second = Project::Node::Id::generate();
    map[first] = 1;
    map[second] = 2;
    EXPECT_EQ(map[first], 1);
    EXPECT_EQ(map[second], 2);
}

TEST(ProjectNodeIdTest, StringRoundTrip) {
    const auto id = Project::Node::Id::generate();
    EXPECT_EQ((Project::Node::Id { id.string() }), id);
}

TEST(ProjectNodeIdTest, CaseCanBeIgnored) {
    using Id = Project::Node::Id;
    EXPECT_EQ(Id { "aZ3kP9q" }.toUpper().string(), "AZ3KP9Q");
    EXPECT_EQ(Id { "zzzzzzzzzz" }.toUpper().string(), "ZZZZZZZZZZ");
    EXPECT_EQ(Id {}.toUpper(), Id {});
    std::unordered_set<Id, HashIgnoringCase, EqualIgnoringCase> ids { Id { "aZ3kP9q" } };
    EXPECT_TRUE(ids.contains(Id { "Az3Kp9Q" }));
    EXPECT_FALSE(ids.contains(Id { "aZ3kP9r" }));
}

TEST(ProjectNodeIdTest, FromStringThrowsOnMalformed) {
    const auto make = [] { return Project::Node::Id { "not-a-uuid" }; };
    EXPECT_THROW(make(), std::exception);
}

// --- Fixture ---------------------------------------------------------------

/// Spins up a disk-backed `ConfigManager` + `CompilerConfigCatalog` per test
/// and provides factories for `Project` (rooted at the scratch dir) and
/// `EphemeralProject`, plus fixture-owned `Document`s for binding tests.
class ProjectTest : public testing::Test {
protected:
    void SetUp() override {
        m_tmp.write("config.ini", "version=0.5.0\n");
        m_config = std::make_unique<ConfigManager>(m_tmp.path(), m_tmp.path(), "config.ini");
        m_catalog = std::make_unique<CompilerConfigCatalog>(*m_config);
        m_catalog->reload();
    }

    [[nodiscard]] auto makeEphemeral() -> EphemeralProject { return EphemeralProject { *m_catalog }; }
    [[nodiscard]] auto makePersistent() -> Project { return Project { *m_catalog, *m_config, "TestProject", rootDir() }; }

    /// Project root for persistent projects under test — the scratch dir.
    [[nodiscard]] auto rootDir() const -> fs::path { return fs::path { m_tmp.path().ToStdString() }; }

    /// A fresh editor-less document of the given type, for adoption tests.
    [[nodiscard]] auto makeDoc(DocumentType type = DocumentType::FreeBASIC) -> std::unique_ptr<Document> {
        return std::make_unique<Document>(*m_config, type, nullptr);
    }

    TempDir m_tmp;
    std::unique_ptr<ConfigManager> m_config;
    std::unique_ptr<CompilerConfigCatalog> m_catalog;
};

// --- construction ----------------------------------------------------------

TEST_F(ProjectTest, EphemeralMode) {
    const auto project = makeEphemeral();
    EXPECT_TRUE(project.isEphemeral());
}

TEST_F(ProjectTest, PersistentMode) {
    const auto project = makePersistent();
    EXPECT_FALSE(project.isEphemeral());
}

TEST_F(ProjectTest, IdIsValid) {
    const auto project = makeEphemeral();
    EXPECT_TRUE(static_cast<bool>(project.getId()));
}

TEST_F(ProjectTest, IdsAreUniquePerInstance) {
    const auto lhs = makeEphemeral();
    const auto rhs = makeEphemeral();
    EXPECT_NE(lhs.getId(), rhs.getId());
}

// --- shared ephemeral project ---------------------------------------------

TEST_F(ProjectTest, EphemeralOwnsAdoptedDocuments) {
    auto project = makeEphemeral();
    auto* first = project.adopt(makeDoc());
    auto* second = project.adopt(makeDoc());
    const auto docs = project.getDocuments();
    EXPECT_EQ(docs.size(), 2U);
    EXPECT_EQ(first->getProject(), &project);
    EXPECT_EQ(second->getProject(), &project);
}

TEST_F(ProjectTest, EphemeralRemoveDestroysDocument) {
    auto project = makeEphemeral();
    auto* doc = project.adopt(makeDoc());
    project.setActive(doc);
    project.remove(doc);
    EXPECT_TRUE(project.getDocuments().empty());
}

TEST_F(ProjectTest, EphemeralSourcesAndCapabilitiesFollowActiveFreeBasic) {
    auto project = makeEphemeral();
    auto* doc = project.adopt(makeDoc(DocumentType::FreeBASIC));
    project.setActive(doc);
    EXPECT_EQ(project.getSources(), std::vector<Document*> { doc });
    EXPECT_TRUE(project.getCapabilities() & +ProjectBase::Capability::Compile);
}

TEST_F(ProjectTest, EphemeralNoBuildContextForNonFreeBasicActive) {
    auto project = makeEphemeral();
    auto* doc = project.adopt(makeDoc(DocumentType::Text));
    project.setActive(doc);
    EXPECT_TRUE(project.getSources().empty());
    EXPECT_EQ(project.getCapabilities(), 0U);
}

TEST_F(ProjectTest, EphemeralNoBuildContextWithoutActive) {
    auto project = makeEphemeral();
    project.adopt(makeDoc(DocumentType::FreeBASIC));
    EXPECT_TRUE(project.getSources().empty());
    EXPECT_EQ(project.getCapabilities(), 0U);
}

TEST_F(ProjectTest, EphemeralDocumentOwnsItsPath) {
    auto project = makeEphemeral();
    auto* doc = project.adopt(makeDoc());
    doc->setFilePath(fs::path { "/over/there/b.bas" });
    EXPECT_EQ(doc->getFilePath(), fs::path { "/over/there/b.bas" });
    EXPECT_TRUE(project.isUnderRoot(fs::path { "/anywhere/x.bas" }));
}

TEST_F(ProjectTest, EphemeralArtefactIsPerDocument) {
    // Run must never launch what another file was compiled to.
    auto project = makeEphemeral();
    const auto* first = project.adopt(makeDoc());
    const auto* second = project.adopt(makeDoc());
    project.setArtefact(*first, "/out/first.exe");
    EXPECT_EQ(project.getArtefact(*first), fs::path { "/out/first.exe" });
    EXPECT_TRUE(project.getArtefact(*second).empty());
}

TEST_F(ProjectTest, EphemeralConfigurationIsPerDocument) {
    auto project = makeEphemeral();
    const auto* first = project.adopt(makeDoc());
    const auto* second = project.adopt(makeDoc());
    project.setConfigurationSlug(*first, "cfg-1");
    EXPECT_EQ(project.getConfigurationSlug(*first), std::optional<wxString> { "cfg-1" });
    EXPECT_FALSE(project.getConfigurationSlug(*second).has_value());
}

TEST_F(ProjectTest, EphemeralSessionRestoresConfigurationPerDocument) {
    auto project = makeEphemeral();
    auto* first = project.adopt(makeDoc());
    auto* second = project.adopt(makeDoc());
    project.setConfigurationSlug(*first, "cfg-1");
    project.setConfigurationSlug(*second, "cfg-2");

    wxFileConfig cfg(wxEmptyString, wxEmptyString, wxEmptyString, wxEmptyString, 0);
    cfg.SetPath("/first");
    first->setSessionAttributes(cfg, SessionScope::Ephemeral);
    cfg.SetPath("/second");
    second->setSessionAttributes(cfg, SessionScope::Ephemeral);

    auto restored = makeEphemeral();
    auto* restoredFirst = restored.adopt(makeDoc());
    auto* restoredSecond = restored.adopt(makeDoc());
    cfg.SetPath("/first");
    restoredFirst->loadSessionAttributes(cfg, SessionScope::Ephemeral);
    cfg.SetPath("/second");
    restoredSecond->loadSessionAttributes(cfg, SessionScope::Ephemeral);
    EXPECT_EQ(restored.getConfigurationSlug(*restoredFirst), std::optional<wxString> { "cfg-1" });
    EXPECT_EQ(restored.getConfigurationSlug(*restoredSecond), std::optional<wxString> { "cfg-2" });
}

TEST_F(ProjectTest, EphemeralReleaseHandsDocumentOver) {
    auto project = makeEphemeral();
    auto* doc = project.adopt(makeDoc());
    project.setActive(doc);
    project.setArtefact(*doc, "/out/a.exe");

    const auto released = project.release(doc);
    EXPECT_EQ(released.get(), doc);
    EXPECT_TRUE(project.getDocuments().empty());
    EXPECT_TRUE(project.getSources().empty());
    EXPECT_TRUE(project.getArtefact(*doc).empty());
    EXPECT_EQ(project.release(doc), nullptr); // no longer owned
}

// --- persistent root -------------------------------------------------------

TEST_F(ProjectTest, RootIsFolderAnchoredAtRootDir) {
    const auto project = makePersistent();
    auto* root = project.getRoot();
    ASSERT_NE(root, nullptr);
    EXPECT_TRUE(root->isFolder());
    EXPECT_EQ(root->path, rootDir());
}

TEST_F(ProjectTest, GetNameReturnsProjectName) {
    const auto project = makePersistent();
    EXPECT_EQ(project.getName(), "TestProject");
}

// --- addFolder -------------------------------------------------------------

TEST_F(ProjectTest, AddFolderCreatesRealDirectory) {
    auto project = makePersistent();
    const auto result = project.addFolder(project.getRoot(), "src");
    ASSERT_TRUE(result.has_value());
    EXPECT_EQ((*result)->path, rootDir() / "src");
    EXPECT_EQ((*result)->parent, project.getRoot());
    EXPECT_TRUE(fs::is_directory(rootDir() / "src"));
}

TEST_F(ProjectTest, AddFolderClashWhenExists) {
    auto project = makePersistent();
    fs::create_directory(rootDir() / "existing");
    const auto result = project.addFolder(project.getRoot(), "existing");
    ASSERT_FALSE(result.has_value());
    EXPECT_EQ(result.error(), Project::Error::Clash);
}

TEST_F(ProjectTest, AddFolderNested) {
    auto project = makePersistent();
    auto* outer = project.addFolder(project.getRoot(), "outer").value();
    auto* inner = project.addFolder(outer, "inner").value();
    EXPECT_EQ(inner->parent, outer);
    EXPECT_EQ(inner->path, rootDir() / "outer" / "inner");
    EXPECT_TRUE(fs::is_directory(rootDir() / "outer" / "inner"));
}

TEST_F(ProjectTest, AddFolderNullParentDefaultsToRoot) {
    auto project = makePersistent();
    auto* folder = project.addFolder(nullptr, "x").value();
    EXPECT_EQ(folder->parent, project.getRoot());
}

TEST_F(ProjectTest, AddFolderRejectsInvalidName) {
    auto project = makePersistent();
    EXPECT_EQ(project.addFolder(project.getRoot(), "").error(), Project::Error::InvalidName);
    EXPECT_EQ(project.addFolder(project.getRoot(), "a/b").error(), Project::Error::InvalidName);
}

// --- addFile ---------------------------------------------------------------

TEST_F(ProjectTest, AddFileCreatesEmptyFile) {
    auto project = makePersistent();
    const auto result = project.addFile(project.getRoot(), "main.bas");
    ASSERT_TRUE(result.has_value());
    EXPECT_EQ((*result)->path, rootDir() / "main.bas");
    EXPECT_TRUE((*result)->isFile());
    EXPECT_TRUE(fs::is_regular_file(rootDir() / "main.bas"));
}

TEST_F(ProjectTest, AddFileClashWhenExists) {
    auto project = makePersistent();
    { std::ofstream { rootDir() / "main.bas" } << "x"; }
    const auto result = project.addFile(project.getRoot(), "main.bas");
    ASSERT_FALSE(result.has_value());
    EXPECT_EQ(result.error(), Project::Error::Clash);
}

TEST_F(ProjectTest, AddFileNullParentDefaultsToRoot) {
    auto project = makePersistent();
    auto* file = project.addFile(nullptr, "a.bas").value();
    EXPECT_EQ(file->parent, project.getRoot());
}

// --- addExisting -----------------------------------------------------------

TEST_F(ProjectTest, AddExistingFileUnderRoot) {
    auto project = makePersistent();
    { std::ofstream { rootDir() / "a.bas" } << "x"; }
    auto* node = project.addExisting(rootDir() / "a.bas").value();
    EXPECT_TRUE(node->isFile());
    EXPECT_EQ(node->parent, project.getRoot());
    EXPECT_EQ(node->path, rootDir() / "a.bas");
}

TEST_F(ProjectTest, AddExistingRejectsOutOfTree) {
    auto project = makePersistent();
    const auto result = project.addExisting(fs::path { "/somewhere/else/a.bas" });
    ASSERT_FALSE(result.has_value());
    EXPECT_EQ(result.error(), Project::Error::OutOfTree);
}

TEST_F(ProjectTest, AddExistingCreatesIntermediaryFolders) {
    auto project = makePersistent();
    fs::create_directories(rootDir() / "a" / "b");
    { std::ofstream { rootDir() / "a" / "b" / "c.bas" } << "x"; }
    auto* node = project.addExisting(rootDir() / "a" / "b" / "c.bas").value();
    auto* folderB = node->parent;
    auto* folderA = folderB->parent;
    EXPECT_EQ(folderB->path, rootDir() / "a" / "b");
    EXPECT_EQ(folderA->path, rootDir() / "a");
    EXPECT_EQ(folderA->parent, project.getRoot());
    EXPECT_TRUE(folderA->isFolder());
    EXPECT_TRUE(folderB->isFolder());
}

TEST_F(ProjectTest, AddExistingFolderAddsNodeOnlyNotContents) {
    auto project = makePersistent();
    fs::create_directory(rootDir() / "grp");
    { std::ofstream { rootDir() / "grp" / "inside.bas" } << "x"; }
    auto* node = project.addExisting(rootDir() / "grp").value();
    EXPECT_TRUE(node->isFolder());
    EXPECT_TRUE(node->getFolder()->children.empty());
}

TEST_F(ProjectTest, AddExistingIdempotent) {
    auto project = makePersistent();
    { std::ofstream { rootDir() / "a.bas" } << "x"; }
    auto* first = project.addExisting(rootDir() / "a.bas").value();
    auto* second = project.addExisting(rootDir() / "a.bas").value();
    EXPECT_EQ(first, second);
}

TEST_F(ProjectTest, AddExistingIgnoresHowThePathIsSpelled) {
    if (wxFileName::IsCaseSensitive()) {
        GTEST_SKIP() << "Names that differ in case are different files here.";
    }
    auto project = makePersistent();
    fs::create_directory(rootDir() / "src");
    { std::ofstream { rootDir() / "src" / "main.bas" } << "x"; }
    { std::ofstream { rootDir() / "src" / "util.bas" } << "x"; }

    const auto upper = [](const fs::path& path) { return toFsPath(toWxString(path).Upper()); };
    auto* main = project.addExisting(upper(rootDir()) / "SRC" / "MAIN.BAS").value();
    EXPECT_EQ(main->path, rootDir() / "src" / "main.bas"); // as on disk
    EXPECT_EQ(project.addExisting(main->path).value(), main);
    EXPECT_EQ(project.addExisting(rootDir() / "Src" / "Main.bas").value(), main);
    EXPECT_EQ(project.findByPath(upper(main->path)), main);
    EXPECT_EQ(project.addExisting(rootDir() / "SRC" / "util.bas").value()->parent, main->parent);
    EXPECT_EQ(project.getRoot()->getFolder()->children.size(), 1U);
}

TEST_F(ProjectTest, AddExistingResolvesDots) {
    auto project = makePersistent();
    fs::create_directory(rootDir() / "src");
    { std::ofstream { rootDir() / "a.bas" } << "x"; }
    const auto* node = project.addExisting(rootDir() / "src" / ".." / "." / "a.bas").value();
    EXPECT_EQ(node->path, rootDir() / "a.bas");
    EXPECT_EQ(node->parent, project.getRoot());
    EXPECT_EQ(project.addExisting(rootDir() / "src" / ".." / ".." / "a.bas").error(), Project::Error::OutOfTree);
}

// --- findNode / findByPath -------------------------------------------------

TEST_F(ProjectTest, FindNodeReturnsAddedNode) {
    auto project = makePersistent();
    auto* node = project.addFile(project.getRoot(), "a.bas").value();
    EXPECT_EQ(project.findNode(node->id), node);
}

TEST_F(ProjectTest, FindNodeReturnsNullForUnknownId) {
    const auto project = makePersistent();
    EXPECT_EQ(project.findNode(Project::Node::Id::generate()), nullptr);
}

TEST_F(ProjectTest, FindByPathReturnsNode) {
    auto project = makePersistent();
    auto* node = project.addFile(project.getRoot(), "a.bas").value();
    EXPECT_EQ(project.findByPath(rootDir() / "a.bas"), node);
}

TEST_F(ProjectTest, FindByPathNullForUnknown) {
    auto project = makePersistent();
    EXPECT_EQ(project.findByPath(rootDir() / "nope.bas"), nullptr);
}

// --- removeNode ------------------------------------------------------------
// Deleting from disk as well is up to FileActions, see ProjectTreeTests.

TEST_F(ProjectTest, RemovedFileStaysOnDisk) {
    auto project = makePersistent();
    auto* file = project.addFile(project.getRoot(), "a.bas").value();
    const auto fileId = file->id;
    project.removeNode(file);
    EXPECT_EQ(project.findNode(fileId), nullptr);
    EXPECT_TRUE(project.getRoot()->getFolder()->children.empty());
    EXPECT_TRUE(fs::exists(rootDir() / "a.bas"));
}

TEST_F(ProjectTest, RemoveFolderIsRecursive) {
    auto project = makePersistent();
    auto* folder = project.addFolder(project.getRoot(), "grp").value();
    auto* fileA = project.addFile(folder, "a.bas").value();
    auto* fileB = project.addFile(folder, "b.bas").value();
    const auto folderId = folder->id;
    const auto aId = fileA->id;
    const auto bId = fileB->id;
    project.removeNode(folder);
    EXPECT_EQ(project.findNode(folderId), nullptr);
    EXPECT_EQ(project.findNode(aId), nullptr);
    EXPECT_EQ(project.findNode(bId), nullptr);
}

TEST_F(ProjectTest, CountsFilesInAFolderThatAreNotInTheProject) {
    auto project = makePersistent();
    auto* folder = project.addFolder(project.getRoot(), "grp").value();
    auto* sub = project.addFolder(folder, "sub").value();
    ASSERT_TRUE(project.addFile(folder, "a.bas").has_value());
    ASSERT_TRUE(project.addFile(sub, "b.bas").has_value());
    ASSERT_TRUE(project.addFile(project.getRoot(), "outside.bas").has_value());
    EXPECT_EQ(project.countOtherFiles(folder), 0U);

    std::ofstream(folder->path / "notes.txt") << "x";
    std::ofstream(sub->path / "data.bin") << "x";
    fs::create_directories(folder->path / "unknown" / "empty");
    std::ofstream(folder->path / "unknown" / "more.txt") << "x";
    EXPECT_EQ(project.countOtherFiles(folder), 3U);
    EXPECT_EQ(project.countOtherFiles(sub), 1U);

    // A member that is gone must not hide a file that isn't in the project.
    fs::remove(folder->path / "a.bas");
    EXPECT_EQ(project.countOtherFiles(folder), 3U);
}

TEST_F(ProjectTest, FindMissingLooksAtTheDisk) {
    auto project = makePersistent();
    auto* src = project.addFolder(nullptr, "src").value();
    auto* net = project.addFolder(src, "net").value();
    auto* socket = project.addFile(net, "socket.bas").value();
    auto* util = project.addFile(src, "util.bas").value();
    auto* main = project.addFile(nullptr, "main.bas").value();
    using Ids = std::unordered_set<Project::Node::Id>;
    EXPECT_EQ(project.findMissing(), Ids {});

    fs::remove(main->path);
    EXPECT_EQ(project.findMissing(), Ids { main->id });
    fs::create_directory(main->path); // a folder is not the file
    EXPECT_EQ(project.findMissing(), Ids { main->id });
    fs::remove(main->path);
    { std::ofstream { main->path } << "x"; }

    fs::remove_all(net->path); // with what is in it
    EXPECT_EQ(project.findMissing(), (Ids { net->id, socket->id }));
    fs::remove_all(src->path);
    EXPECT_EQ(project.findMissing(), (Ids { src->id, net->id, socket->id, util->id }));
}

TEST_F(ProjectTest, FindMissingAcceptsAnotherCase) {
    if (wxFileName::IsCaseSensitive()) {
        GTEST_SKIP() << "Names that differ in case are different files here.";
    }
    auto project = makePersistent();
    const auto* file = project.addFile(nullptr, "main.bas").value();
    fs::rename(file->path, rootDir() / "Main.bas");
    EXPECT_TRUE(project.findMissing().empty());
}

// --- moveNode --------------------------------------------------------------

TEST_F(ProjectTest, MoveReparentsAndMovesOnDisk) {
    auto project = makePersistent();
    auto* src = project.addFolder(project.getRoot(), "src").value();
    auto* lib = project.addFolder(project.getRoot(), "lib").value();
    auto* file = project.addFile(src, "foo.bas").value();
    ASSERT_TRUE(project.moveNode(file, lib).has_value());
    EXPECT_EQ(file->parent, lib);
    EXPECT_EQ(file->path, rootDir() / "lib" / "foo.bas");
    EXPECT_TRUE(fs::exists(rootDir() / "lib" / "foo.bas"));
    EXPECT_FALSE(fs::exists(rootDir() / "src" / "foo.bas"));
    EXPECT_TRUE(src->getFolder()->children.empty());
}

TEST_F(ProjectTest, MoveClashFails) {
    auto project = makePersistent();
    auto* src = project.addFolder(project.getRoot(), "src").value();
    auto* lib = project.addFolder(project.getRoot(), "lib").value();
    project.addFile(src, "foo.bas");
    project.addFile(lib, "foo.bas"); // blocker at destination
    auto* file = project.findByPath(rootDir() / "src" / "foo.bas");
    ASSERT_NE(file, nullptr);
    const auto result = project.moveNode(file, lib);
    ASSERT_FALSE(result.has_value());
    EXPECT_EQ(result.error(), Project::Error::Clash);
    EXPECT_EQ(file->parent, src);
    EXPECT_TRUE(fs::exists(rootDir() / "src" / "foo.bas"));
}

TEST_F(ProjectTest, MoveFolderRewritesDescendantPaths) {
    auto project = makePersistent();
    auto* src = project.addFolder(project.getRoot(), "src").value();
    auto* dst = project.addFolder(project.getRoot(), "dst").value();
    auto* inner = project.addFolder(src, "inner").value();
    auto* file = project.addFile(inner, "x.bas").value();
    ASSERT_TRUE(project.moveNode(src, dst).has_value());
    EXPECT_EQ(src->path, rootDir() / "dst" / "src");
    EXPECT_EQ(inner->path, rootDir() / "dst" / "src" / "inner");
    EXPECT_EQ(file->path, rootDir() / "dst" / "src" / "inner" / "x.bas");
    EXPECT_TRUE(fs::exists(rootDir() / "dst" / "src" / "inner" / "x.bas"));
}

// --- renameNode ------------------------------------------------------------

TEST_F(ProjectTest, RenameFileOnDisk) {
    auto project = makePersistent();
    auto* file = project.addFile(project.getRoot(), "old.bas").value();
    ASSERT_TRUE(project.renameNode(file, "new.bas").has_value());
    EXPECT_EQ(file->path, rootDir() / "new.bas");
    EXPECT_TRUE(fs::exists(rootDir() / "new.bas"));
    EXPECT_FALSE(fs::exists(rootDir() / "old.bas"));
}

TEST_F(ProjectTest, RenameFolderUpdatesDescendantPaths) {
    auto project = makePersistent();
    auto* folder = project.addFolder(project.getRoot(), "old").value();
    auto* file = project.addFile(folder, "x.bas").value();
    ASSERT_TRUE(project.renameNode(folder, "new").has_value());
    EXPECT_EQ(folder->path, rootDir() / "new");
    EXPECT_EQ(file->path, rootDir() / "new" / "x.bas");
    EXPECT_TRUE(fs::exists(rootDir() / "new" / "x.bas"));
}

TEST_F(ProjectTest, RenameClashReportsClash) {
    auto project = makePersistent();
    auto* fileA = project.addFile(project.getRoot(), "a.bas").value();
    project.addFile(project.getRoot(), "b.bas");
    const auto result = project.renameNode(fileA, "b.bas");
    ASSERT_FALSE(result.has_value());
    EXPECT_EQ(result.error(), Project::Error::Clash);
    EXPECT_EQ(fileA->path, rootDir() / "a.bas");
}

TEST_F(ProjectTest, RenameMayChangeOnlyTheCase) {
    auto project = makePersistent();
    auto* folder = project.addFolder(nullptr, "src").value();
    auto* file = project.addFile(folder, "main.bas").value();
    ASSERT_TRUE(project.renameNode(folder, "Src").has_value());
    ASSERT_TRUE(project.renameNode(file, "Main.bas").has_value());
    EXPECT_EQ(file->path, rootDir() / "Src" / "Main.bas");
    EXPECT_EQ(project.findByPath(rootDir() / "Src" / "Main.bas"), file);
    // The new case is on disk too.
    EXPECT_EQ(fs::directory_iterator(rootDir() / "Src")->path().filename(), "Main.bas");
}

TEST_F(ProjectTest, NameOfAMissingMemberIsTaken) {
    auto project = makePersistent();
    auto* file = project.addFile(nullptr, "a.bas").value();
    fs::remove(file->path);
    auto* folder = project.addFolder(nullptr, "sub").value();
    auto* other = project.addFile(folder, "a.bas").value();
    EXPECT_EQ(project.addFile(nullptr, "a.bas").error(), Project::Error::Clash);
    EXPECT_EQ(project.renameNode(folder, "a.bas").error(), Project::Error::Clash);
    EXPECT_EQ(project.moveNode(other, project.getRoot()).error(), Project::Error::Clash);
}

TEST_F(ProjectTest, RenameRejectsInvalidName) {
    auto project = makePersistent();
    auto* folder = project.addFolder(project.getRoot(), "old").value();
    EXPECT_EQ(project.renameNode(folder, "").error(), Project::Error::InvalidName);
    EXPECT_EQ(project.renameNode(folder, "sub/folder").error(), Project::Error::InvalidName);
}

// --- sorting ---------------------------------------------------------------

TEST_F(ProjectTest, ChildrenStaySortedAfterEveryChange) {
    auto project = makePersistent();
    fs::create_directories(rootDir() / "lib");
    std::vector<fs::path> paths { rootDir() / "lib" };
    for (const char* name : { "m.bas", "Z.bas", "a.bas", "src/x.bas", "B.bas", "src/C.bas" }) {
        paths.push_back(rootDir() / name);
    }
    ASSERT_FALSE(project.addExisting(paths).refused);
    const auto names = [](const Project::Node* folder) {
        wxString text;
        for (const auto* child : folder->getFolder()->children) {
            text += child->name() + " ";
        }
        return text;
    };
    auto* root = project.getRoot();
    auto* src = project.findByPath(rootDir() / "src");
    EXPECT_EQ(names(root), "lib src a.bas B.bas m.bas Z.bas ");
    EXPECT_EQ(names(src), "C.bas x.bas ");

    ASSERT_TRUE(project.setFilePath(project.findByPath(rootDir() / "a.bas"), rootDir() / "n.bas").has_value());
    EXPECT_EQ(names(root), "lib src B.bas m.bas n.bas Z.bas ");
    ASSERT_TRUE(project.setFilePath(project.findByPath(rootDir() / "m.bas"), rootDir() / "src" / "m.bas").has_value());
    EXPECT_EQ(names(root), "lib src B.bas n.bas Z.bas ");
    EXPECT_EQ(names(src), "C.bas m.bas x.bas ");
}

TEST_F(ProjectTest, ChildrenSortedFoldersFirstThenByName) {
    auto project = makePersistent();
    project.addFile(project.getRoot(), "zebra.bas");
    project.addFile(project.getRoot(), "apple.bas");
    project.addFolder(project.getRoot(), "mango");
    project.addFolder(project.getRoot(), "banana");
    const auto& children = project.getRoot()->getFolder()->children;
    ASSERT_EQ(children.size(), 4U);
    // Folders first (name-sorted), then files (name-sorted).
    EXPECT_EQ(children[0]->name(), "banana");
    EXPECT_EQ(children[1]->name(), "mango");
    EXPECT_EQ(children[2]->name(), "apple.bas");
    EXPECT_EQ(children[3]->name(), "zebra.bas");
}

// --- contextActions --------------------------------------------------------

TEST_F(ProjectTest, ContextActionsRootHasAddsNoRemove) {
    const auto project = makePersistent();
    const auto actions = project.contextActions(project.getRoot());
    EXPECT_NE(std::ranges::find(actions, Project::Action::AddFolder), actions.end());
    EXPECT_NE(std::ranges::find(actions, Project::Action::AddSourceFile), actions.end());
    EXPECT_NE(std::ranges::find(actions, Project::Action::AddHeaderFile), actions.end());
    EXPECT_NE(std::ranges::find(actions, Project::Action::AddExisting), actions.end());
    EXPECT_NE(std::ranges::find(actions, Project::Action::Rename), actions.end());
    EXPECT_NE(std::ranges::find(actions, Project::Action::Settings), actions.end());
    EXPECT_EQ(std::ranges::find(actions, Project::Action::Remove), actions.end());
}

TEST_F(ProjectTest, ContextActionsFolderHasAddsAndRemove) {
    auto project = makePersistent();
    auto* folder = project.addFolder(project.getRoot(), "f").value();
    const auto actions = project.contextActions(folder);
    EXPECT_NE(std::ranges::find(actions, Project::Action::AddFolder), actions.end());
    EXPECT_NE(std::ranges::find(actions, Project::Action::Rename), actions.end());
    EXPECT_NE(std::ranges::find(actions, Project::Action::Remove), actions.end());
    // Settings is a root-only action.
    EXPECT_EQ(std::ranges::find(actions, Project::Action::Settings), actions.end());
}

TEST_F(ProjectTest, ContextActionsFileHasRenameAndRemove) {
    auto project = makePersistent();
    auto* file = project.addFile(project.getRoot(), "a.bas").value();
    EXPECT_EQ(project.contextActions(file), (std::vector { Project::Action::Rename, Project::Action::Remove }));
}

// --- file-node documents ---------------------------------------------------

TEST_F(ProjectTest, GetDocumentsReflectsFileNodes) {
    auto project = makePersistent();
    auto* file = project.addFile(project.getRoot(), "main.bas").value();
    const auto docs = project.getDocuments();
    ASSERT_EQ(docs.size(), 1U);
    ASSERT_NE(file->document(), nullptr);
    EXPECT_EQ(docs.front(), file->document());
    EXPECT_EQ(file->document()->getProject(), &project);
}

TEST_F(ProjectTest, GetSourcesFiltersByExtension) {
    auto project = makePersistent();
    const auto* lower = project.addFile(nullptr, "a.bas").value();
    const auto* upper = project.addFile(nullptr, "B.BAS").value();
    for (const auto* name : { "notes.txt", "util.bi", "bas" }) {
        ASSERT_TRUE(project.addFile(nullptr, name).has_value());
    }
    const auto sources = project.getSources();
    EXPECT_EQ((std::set<Document*> { sources.begin(), sources.end() }), (std::set { lower->document(), upper->document() }));
}

TEST_F(ProjectTest, AdoptDocumentReplacesTheNodesDocument) {
    auto ephemeral = makeEphemeral();
    auto project = makePersistent();
    auto* node = project.addFile(nullptr, "main.bas").value();
    auto* open = ephemeral.adopt(makeDoc());
    open->setFilePath(node->path);

    project.adoptDocument(node, ephemeral.release(open));
    EXPECT_EQ(node->document(), open);
    EXPECT_EQ(open->getProject(), &project);
    EXPECT_EQ(open->getNode(), node);
    EXPECT_EQ(open->getFilePath(), node->path);
    EXPECT_EQ(project.getDocuments(), std::vector<Document*> { open });
}

TEST_F(ProjectTest, AdoptDocumentAppliesTheProjectsTypeOverride) {
    auto ephemeral = makeEphemeral();
    auto project = makePersistent();
    auto* node = project.addFile(nullptr, "notes.bas").value();
    node->document()->setType(DocumentType::Text);
    auto* open = ephemeral.adopt(makeDoc(DocumentType::FreeBASIC));

    project.adoptDocument(node, ephemeral.release(open));
    EXPECT_EQ(open->getType(), DocumentType::Text);
    EXPECT_TRUE(open->isTypeOverridden());
}

TEST_F(ProjectTest, GetDocumentsEmptyOnFreshProject) {
    const auto project = makePersistent();
    EXPECT_TRUE(project.getDocuments().empty());
}

// --- setFilePath -----------------------------------------------------------

TEST_F(ProjectTest, SetFilePathRekeysIndex) {
    auto project = makePersistent();
    auto* file = project.addFile(project.getRoot(), "a.bas").value();
    ASSERT_TRUE(project.setFilePath(file, rootDir() / "b.bas").has_value());
    EXPECT_EQ(file->path, rootDir() / "b.bas");
    EXPECT_EQ(project.findByPath(rootDir() / "b.bas"), file);
    EXPECT_EQ(project.findByPath(rootDir() / "a.bas"), nullptr);
}

TEST_F(ProjectTest, SetFilePathRejectsOutOfTree) {
    auto project = makePersistent();
    auto* file = project.addFile(project.getRoot(), "a.bas").value();
    const auto result = project.setFilePath(file, fs::path { "/elsewhere/x.bas" });
    ASSERT_FALSE(result.has_value());
    EXPECT_EQ(result.error(), Project::Error::OutOfTree);
}

TEST_F(ProjectTest, SetFilePathMovesTheNodeToTheFilesFolder) {
    auto project = makePersistent();
    auto* file = project.addFile(nullptr, "a.bas").value();
    ASSERT_TRUE(project.setFilePath(file, rootDir() / "src" / "b.bas").has_value());
    const auto* src = project.findByPath(rootDir() / "src");
    ASSERT_NE(src, nullptr);
    EXPECT_EQ(file->parent, src);
    EXPECT_EQ(project.getRoot()->getFolder()->children, std::vector<Project::Node*> { file->parent });
}

TEST_F(ProjectTest, SetFilePathReplacesTheNodeThatHadThePath) {
    auto project = makePersistent();
    auto* file = project.addFile(nullptr, "a.bas").value();
    const auto replaced = project.addFile(nullptr, "b.bas").value()->id;
    ASSERT_TRUE(project.setFilePath(file, rootDir() / "b.bas").has_value());
    EXPECT_EQ(project.findNode(replaced), nullptr);
    EXPECT_EQ(project.findByPath(rootDir() / "b.bas"), file);
    EXPECT_EQ(project.getDocuments().size(), 1U);
}

// --- onChange --------------------------------------------------------------

TEST_F(ProjectTest, ListenerIsToldOncePerChange) {
    auto project = makePersistent();
    for (const auto* name : { "x.bas", "y.bas" }) {
        std::ofstream { rootDir() / name } << "\n";
    }
    int count = 0;
    project.onChange([&count] { count++; });
    const auto calls = [&count] { return std::exchange(count, 0); };

    project.setName("Other");
    EXPECT_EQ(calls(), 1);
    project.setName("Other");
    EXPECT_EQ(calls(), 0);

    auto* folder = project.addFolder(nullptr, "src").value();
    EXPECT_EQ(calls(), 1);
    auto* file = project.addFile(nullptr, "a.bas").value();
    EXPECT_EQ(calls(), 1);
    ASSERT_TRUE(project.moveNode(file, folder).has_value());
    EXPECT_EQ(calls(), 1);
    ASSERT_TRUE(project.renameNode(file, "b.bas").has_value());
    EXPECT_EQ(calls(), 1);
    ASSERT_TRUE(project.renameNode(file, "b.bas").has_value());
    EXPECT_EQ(calls(), 0);

    // Several files at once are one change; files that are members already none.
    const std::vector files { rootDir() / "x.bas", rootDir().parent_path() / "z.bas", rootDir() / "y.bas" };
    const auto added = project.addExisting(files);
    EXPECT_EQ(added.last, project.findByPath(rootDir() / "y.bas"));
    EXPECT_TRUE(added.refused);
    EXPECT_EQ(calls(), 1);
    project.addExisting(files);
    EXPECT_EQ(calls(), 0);

    project.removeNode(folder);
    EXPECT_EQ(calls(), 1);
}

// --- isUnderRoot -----------------------------------------------------------

TEST_F(ProjectTest, IsUnderRootTrueForChild) {
    const auto project = makePersistent();
    EXPECT_TRUE(project.isUnderRoot(rootDir() / "sub" / "a.bas"));
    EXPECT_TRUE(project.isUnderRoot({}));
}

TEST_F(ProjectTest, IsUnderRootFalseForOutside) {
    const auto project = makePersistent();
    EXPECT_FALSE(project.isUnderRoot(fs::path { "/totally/elsewhere/a.bas" }));
    EXPECT_FALSE(project.isUnderRoot(rootDir() / ".." / "a.bas"));
    EXPECT_FALSE(project.isUnderRoot(rootDir() / "sub" / ".." / ".." / "a.bas"));
    EXPECT_FALSE(project.isUnderRoot(fs::path { rootDir() } += "2/a.bas"));
}

TEST_F(ProjectTest, IsUnderRootAcceptsNamesThatStartWithDots) {
    auto project = makePersistent();
    EXPECT_TRUE(project.isUnderRoot(rootDir() / "..config"));
    EXPECT_TRUE(project.isUnderRoot(rootDir() / "..." / "a.bas"));
    { std::ofstream { rootDir() / "..config" } << "x"; }
    EXPECT_TRUE(project.addExisting(rootDir() / "..config").has_value());
}

TEST_F(ProjectTest, IsUnderRootEphemeralAcceptsEverything) {
    const auto project = makeEphemeral();
    EXPECT_TRUE(project.isUnderRoot(fs::path { "/anywhere/foo.bas" }));
}

// --- capabilities ----------------------------------------------------------

TEST_F(ProjectTest, PersistentAdvertisesNoCapabilities) {
    const auto project = makePersistent();
    EXPECT_EQ(project.getCapabilities(), 0U);
}

// --- .fbp persistence ------------------------------------------------------

TEST_F(ProjectTest, SaveAndReloadPreservesNameTreeAndIds) {
    const auto fbp = rootDir() / "proj.fbp";
    Project::Node::Id srcId;
    Project::Node::Id mainId;
    Project::Node::Id readmeId;
    {
        auto project = makePersistent();
        project.setName("My Game");
        auto* src = project.addFolder(project.getRoot(), "src").value();
        auto* main = project.addFile(src, "main.bas").value();
        auto* readme = project.addFile(project.getRoot(), "README.md").value();
        srcId = src->id;
        mainId = main->id;
        readmeId = readme->id;
        ASSERT_TRUE(project.saveTo(fbp).has_value());
    }

    const auto loaded = Project::loadFrom(fbp, *m_catalog, *m_config);
    ASSERT_TRUE(loaded.has_value());
    auto& project = **loaded;

    EXPECT_EQ(project.getName(), "My Game");

    const auto* src = project.findNode(srcId);
    ASSERT_NE(src, nullptr);
    EXPECT_TRUE(src->isFolder());
    EXPECT_EQ(src->name(), "src");
    EXPECT_EQ(src->path, rootDir() / "src");
    EXPECT_EQ(src->parent, project.getRoot());

    const auto* main = project.findNode(mainId);
    ASSERT_NE(main, nullptr);
    EXPECT_TRUE(main->isFile());
    EXPECT_EQ(main->parent, src);
    EXPECT_EQ(main->path, rootDir() / "src" / "main.bas");

    const auto* readme = project.findNode(readmeId);
    ASSERT_NE(readme, nullptr);
    EXPECT_EQ(readme->parent, project.getRoot());
    EXPECT_EQ(project.findByPath(rootDir() / "src" / "main.bas"), main);
}

TEST_F(ProjectTest, NonAsciiNamesSurviveSaveAndReload) {
    // Not all representable in any one ANSI code page, so a detour through a
    // narrow string corrupts at least one of them on Windows.
    const auto folderName = wxString::FromUTF8("\xE6\x97\xA5\xE6\x9C\xAC");      // Japanese
    const auto fileName = wxString::FromUTF8("\xC5\xBElu\xC5\xA5\xC3\xA1k.bas"); // Czech
    const auto renamed = wxString::FromUTF8("\xD0\xBA\xD0\xBE\xD0\xB4.bas");     // Cyrillic
    const auto fbp = rootDir() / "proj.fbp";
    {
        auto project = makePersistent();
        auto* folder = project.addFolder(nullptr, folderName).value();
        ASSERT_TRUE(project.addFile(folder, fileName).has_value());
        auto* other = project.addFile(nullptr, "code.bas").value();
        ASSERT_TRUE(project.renameNode(other, renamed).has_value());
        EXPECT_TRUE(wxFileExists(toWxString(rootDir()) + "/" + folderName + "/" + fileName));
        EXPECT_TRUE(wxFileExists(toWxString(rootDir()) + "/" + renamed));
        ASSERT_TRUE(project.saveTo(fbp).has_value());
    }

    // Damage used to accumulate with every open + save.
    for (int cycle = 0; cycle < 2; cycle++) {
        const auto loaded = Project::loadFrom(fbp, *m_catalog, *m_config);
        ASSERT_TRUE(loaded.has_value());
        auto& project = **loaded;
        const auto* folder = project.findByPath(rootDir() / toFsPath(folderName));
        ASSERT_NE(folder, nullptr);
        ASSERT_EQ(folder->getFolder()->children.size(), 1U);
        const auto* file = folder->getFolder()->children.front();
        EXPECT_EQ(file->name(), fileName);
        EXPECT_TRUE(fs::exists(file->path));
        EXPECT_NE(project.findByPath(rootDir() / toFsPath(renamed)), nullptr);
        ASSERT_TRUE(project.saveTo(fbp).has_value());
    }
}

// --- .fbp layout -----------------------------------------------------------

/// Works on the text of a `.fbp`, to pin down the layout itself.
class ProjectFileTest : public ProjectTest {
protected:
    using Kind = ProjectFile::Error::Kind;

    /// The lines every project file starts with.
    [[nodiscard]] static auto header() -> wxString {
        return "format=1\nversion=" + Version::fbide().asString() + "\nname=demo\nsession=.fbide/session.ini\n";
    }

    [[nodiscard]] auto file() const -> fs::path { return rootDir() / "demo.fbp"; }

    [[nodiscard]] auto load(const wxString& text) -> std::expected<std::unique_ptr<Project>, ProjectFile::Error> {
        write(text);
        return Project::loadFrom(file(), *m_catalog, *m_config);
    }

    /// What is in the project file.
    [[nodiscard]] auto read() const -> wxString {
        std::ifstream in(file(), std::ios::binary);
        return wxString::FromUTF8(std::string(std::istreambuf_iterator(in), {}));
    }

    /// Replace the project file, as another program would.
    void write(const wxString& text) const {
        std::ofstream(file(), std::ios::binary) << text.utf8_string();
    }

    /// The exact bytes that saving `project` writes.
    [[nodiscard]] auto save(const Project& project) const -> wxString {
        EXPECT_TRUE(project.saveTo(file()).has_value());
        return read();
    }

    /// Lines of `text` that `other` doesn't have.
    [[nodiscard]] static auto linesOnlyIn(const wxString& text, const wxString& other) -> std::vector<wxString> {
        std::vector<wxString> result;
        const auto otherLines = wxSplit(other, '\n', '\0');
        for (const auto& line : wxSplit(text, '\n', '\0')) {
            if (otherLines.Index(line) == wxNOT_FOUND) {
                result.push_back(line);
            }
        }
        return result;
    }

    /// `load` must fail with `kind`, naming `where`.
    void expectError(const wxString& text, const Kind kind, const wxString& where = {}) {
        const auto result = load(text);
        ASSERT_FALSE(result.has_value()) << text;
        EXPECT_EQ(result.error().kind, kind) << text;
        EXPECT_EQ(result.error().where, where);
    }

    /// src/{main.bas, util.bi}, src/net/socket.bas, README.md
    [[nodiscard]] static auto demo() -> wxString {
        return header()
             + "[folders]\n"
               "aZ3kP9q=src\n"
               "[folders/aZ3kP9q]\n"
               "c1Qf8Lp=net\n"
               "[files]\n"
               "h7Wq2Nd=README.md\n"
               "[files/aZ3kP9q]\n"
               "d4Rb9nW=main.bas\n"
               "e8Tz3kP=util.bi\n"
               "[files/c1Qf8Lp]\n"
               "f2Yh7Qm=socket.bas\n"
               "[options]\n" // wxFileConfig always writes the parent section
               "[options/f2Yh7Qm]\n"
               "encoding=UTF-16-LE\n";
    }
};

TEST_F(ProjectFileTest, LoadBuildsTheTree) {
    const auto project = load(demo());
    ASSERT_TRUE(project.has_value());

    const auto* socket = (*project)->findNode(Project::Node::Id { wxString { "f2Yh7Qm" } });
    ASSERT_NE(socket, nullptr);
    EXPECT_EQ(socket->path, rootDir() / "src" / "net" / "socket.bas");
    EXPECT_EQ(socket->parent->name(), "net");
    EXPECT_EQ(socket->parent->parent->name(), "src");
    EXPECT_EQ(socket->parent->parent->parent, (*project)->getRoot());
    EXPECT_EQ(socket->document()->getEncoding(), TextEncoding::UTF16_LE);
    EXPECT_EQ((*project)->getDocuments().size(), 4U);
}

TEST_F(ProjectFileTest, SavingAnUnchangedProjectKeepsTheText) {
    const auto project = load(demo());
    ASSERT_TRUE(project.has_value());
    EXPECT_EQ(save(**project), demo());
}

TEST_F(ProjectFileTest, WindowsLineEndsAreReadButNotWritten) {
    auto text = demo();
    text.Replace("\n", "\r\n");
    const auto project = load(text);
    ASSERT_TRUE(project.has_value());
    EXPECT_EQ(save(**project), demo());
}

TEST_F(ProjectFileTest, EntriesFollowTreeOrderNotInsertionOrder) {
    auto project = makePersistent();
    for (const auto* name : { "c.bas", "B.bas", "a.bas" }) {
        ASSERT_TRUE(project.addFile(nullptr, name).has_value());
    }
    const auto text = save(project);
    EXPECT_LT(text.Find("=a.bas"), text.Find("=B.bas"));
    EXPECT_LT(text.Find("=B.bas"), text.Find("=c.bas"));
}

TEST_F(ProjectFileTest, RenamingAFolderChangesOneLine) {
    fs::create_directories(rootDir() / "src" / "net");
    const auto project = load(demo());
    ASSERT_TRUE(project.has_value());
    ASSERT_TRUE((*project)->renameNode((*project)->findByPath(rootDir() / "src"), "source").has_value());

    const auto text = save(**project);
    EXPECT_EQ(linesOnlyIn(text, demo()), std::vector<wxString> { "aZ3kP9q=source" });
    EXPECT_EQ(linesOnlyIn(demo(), text), std::vector<wxString> { "aZ3kP9q=src" });
}

TEST_F(ProjectFileTest, MovingAFileKeepsItsIdAndOptions) {
    fs::create_directories(rootDir() / "src" / "net");
    std::ofstream { rootDir() / "src" / "net" / "socket.bas" } << "\n";
    const auto project = load(demo());
    ASSERT_TRUE(project.has_value());
    auto* socket = (*project)->findByPath(rootDir() / "src" / "net" / "socket.bas");
    ASSERT_TRUE((*project)->moveNode(socket, (*project)->getRoot()).has_value());

    const auto text = save(**project);
    EXPECT_TRUE(text.Contains("[files]\nh7Wq2Nd=README.md\nf2Yh7Qm=socket.bas\n"));
    EXPECT_TRUE(text.Contains("[options/f2Yh7Qm]\nencoding=UTF-16-LE\n"));
    EXPECT_FALSE(text.Contains("[files/c1Qf8Lp]"));
}

TEST_F(ProjectFileTest, NamesAreTakenLiterally) {
    // wxFileConfig expands environment variables in values unless told not to.
    wxSetEnv("FBIDE_TEST_NAME", "expanded");
    const auto text = header() + "[files]\nd4Rb9nW=$FBIDE_TEST_NAME.bas\ne8Tz3kP=%FBIDE_TEST_NAME%.bas\n";
    const auto project = load(text);
    wxUnsetEnv("FBIDE_TEST_NAME");
    ASSERT_TRUE(project.has_value());
    EXPECT_NE((*project)->findByPath(rootDir() / "$FBIDE_TEST_NAME.bas"), nullptr);
    EXPECT_NE((*project)->findByPath(rootDir() / "%FBIDE_TEST_NAME%.bas"), nullptr);
}

TEST_F(ProjectFileTest, ByteOrderMarkIsAccepted) {
    // Older versions of Notepad add one when saving.
    const auto project = load(wxString(wxUniChar(0xFEFF)) + demo());
    ASSERT_TRUE(project.has_value());
    EXPECT_EQ((*project)->getDocuments().size(), 4U);
    EXPECT_EQ(save(**project), demo());
}

TEST_F(ProjectFileTest, SameItemAddedOnTwoBranchesIsLoadedOnce) {
    // Both branches added src/ and src/main.bas, each with its own ids.
    const auto project = load(
        header()
        + "[folders]\naZ3kP9q=src\nb7Kt2mX=src\n"
          "[files/aZ3kP9q]\nd4Rb9nW=main.bas\n"
          "[files/b7Kt2mX]\ne8Tz3kP=main.bas\nf2Yh7Qm=extra.bas\n"
    );
    ASSERT_TRUE(project.has_value());
    ASSERT_EQ((*project)->getRoot()->getFolder()->children.size(), 1U);
    const auto& children = (*project)->getRoot()->getFolder()->children.front()->getFolder()->children;
    ASSERT_EQ(children.size(), 2U);
    EXPECT_EQ(children[0]->name(), "extra.bas");
    EXPECT_EQ(children[1]->name(), "main.bas");
}

TEST_F(ProjectFileTest, MissingFileIsUnreadable) {
    const wxLogNull quiet;
    const auto result = Project::loadFrom(rootDir() / "nope.fbp", *m_catalog, *m_config);
    ASSERT_FALSE(result.has_value());
    EXPECT_EQ(result.error().kind, Kind::Unreadable);
}

TEST_F(ProjectFileTest, FormatIsChecked) {
    expectError("name=demo\n", Kind::NotAProject);
    expectError("format=2\nname=demo\n", Kind::NewerFormat);
}

TEST_F(ProjectFileTest, InvalidEntriesAreReported) {
    expectError(header() + "[folders]\nnot-an-id=src\n", Kind::InvalidEntry, "[folders] not-an-id=src");
    expectError(header() + "[files]\n0d4Rb9nW=a.bas\n", Kind::InvalidEntry, "[files] 0d4Rb9nW=a.bas");
    // Names that would leave the folder they are listed in.
    for (const wxString name : { "", ".", "..", "../a.bas", "sub/a.bas" }) {
        expectError(header() + "[files]\nd4Rb9nW=" + name + "\n", Kind::InvalidEntry, "[files] d4Rb9nW=" + name);
    }
    // A file and a folder can't share a path.
    expectError(header() + "[folders]\naZ3kP9q=src\n[files]\nd4Rb9nW=src\n", Kind::InvalidEntry, "[folders] aZ3kP9q=src");
}

TEST_F(ProjectFileTest, SessionFileCanBeChosen) {
    auto text = demo();
    text.Replace(".fbide/session.ini", "local/demo.ini");
    const auto project = load(text);
    ASSERT_TRUE(project.has_value());
    EXPECT_EQ((*project)->getSessionPath(), rootDir() / "local" / "demo.ini");
    EXPECT_EQ(save(**project), text);

    const auto id = Project::Node::Id { wxString { "d4Rb9nW" } };
    (*project)->session()->setSelectedNode(id);
    (*project)->session()->save();
    EXPECT_TRUE(fs::exists(rootDir() / "local" / "demo.ini"));
    EXPECT_FALSE(fs::exists(rootDir() / ".fbide"));
    EXPECT_EQ(load(text).value()->session()->selectedNode(), id);
}

TEST_F(ProjectFileTest, SessionFileHasADefault) {
    for (const wxString line : { "", "session=\n" }) {
        const auto project = load("format=1\nname=demo\n" + line);
        ASSERT_TRUE(project.has_value());
        EXPECT_EQ((*project)->getSessionPath(), rootDir() / ".fbide" / "session.ini");
        EXPECT_EQ(save(**project), header());
    }
}

TEST_F(ProjectFileTest, SessionFileMustBeInsideTheProject) {
    // A project from someone else must not make FBIde write elsewhere.
    for (const wxString path : { "../session.ini", "a/../../session.ini", "/session.ini", ".", "sub/", "demo.fbp", "./demo.fbp", "a\"b.ini" }) {
        expectError("format=1\nname=demo\nsession=" + path + "\n", Kind::InvalidEntry, "session=" + path);
    }
#ifdef __WXMSW__
    for (const wxString path : { "C:/session.ini", "C:session.ini", "//server/share/session.ini", "..\\session.ini", "DEMO.FBP" }) {
        expectError("format=1\nname=demo\nsession=" + path + "\n", Kind::InvalidEntry, "session=" + path);
    }
#endif
}

TEST_F(ProjectFileTest, IdsMustDifferInMoreThanCase) {
    expectError(
        header() + "[folders]\naZ3kP9q=src\n[files]\nd4Rb9nW=a.bas\n[files/aZ3kP9q]\nD4RB9NW=b.bas\n",
        Kind::InvalidEntry, "[files/aZ3kP9q] D4RB9NW=b.bas"
    );
}

TEST_F(ProjectFileTest, NamesThatDifferInCaseAreOneFileWhereCaseIsIgnored) {
    const auto project = load(header() + "[folders]\naZ3kP9q=src\nb5Tn2Xe=SRC\n"
                                         "[files/aZ3kP9q]\nd4Rb9nW=main.bas\n"
                                         "[files/b5Tn2Xe]\ne8Tz3kP=MAIN.BAS\n");
    ASSERT_TRUE(project.has_value());
    EXPECT_EQ((*project)->getDocuments().size(), wxFileName::IsCaseSensitive() ? 2U : 1U);
}

TEST_F(ProjectFileTest, OnlyChangesAreSaved) {
    const auto project = load(demo());
    ASSERT_TRUE(project.has_value());
    // Something else changed the file meanwhile, for example a version control
    // system. It must survive as long as there is nothing to save.
    write("elsewhere");
    EXPECT_TRUE((*project)->save().has_value());
    EXPECT_EQ(read(), "elsewhere");
    write(demo());

    auto* readme = (*project)->findByPath(rootDir() / "README.md");
    readme->document()->setType(DocumentType::FreeBASIC);
    EXPECT_TRUE((*project)->save().has_value());
    EXPECT_TRUE(read().Contains("[options/h7Wq2Nd]\ntype=freebasic\n")) << read();
}

TEST_F(ProjectFileTest, ChangedOptionsOfAFileAreSaved) {
    const auto project = load(demo());
    ASSERT_TRUE(project.has_value());
    auto* readme = (*project)->findByPath(rootDir() / "README.md");
    auto* doc = readme->document();
    ASSERT_EQ(doc->getType(), DocumentType::Text);
    const auto savedOptions = [&] {
        EXPECT_TRUE((*project)->save().has_value());
        return read().AfterLast(']');
    };
    const auto before = savedOptions();

    doc->setEncoding(TextEncoding::Windows_1252);
    EXPECT_EQ(savedOptions(), before); // not in the file on disk yet
    doc->markSaved();
    EXPECT_EQ(savedOptions(), "\nencoding=Windows-1252\n");
    doc->setEolMode(EolMode::CRLF);
    doc->markSaved();
    EXPECT_EQ(savedOptions(), "\nencoding=Windows-1252\neolMode=CRLF\n");
    doc->setType(DocumentType::Text); // what it is already, but now on purpose
    EXPECT_TRUE(savedOptions().Contains("\ntype=text\n")) << read();

    // A document that was already open brings its own.
    auto opened = makeDoc(DocumentType::Markdown);
    opened->setEncoding(TextEncoding::UTF16_LE);
    opened->markSaved();
    (*project)->adoptDocument(readme, std::move(opened));
    EXPECT_TRUE(savedOptions().Contains("encoding=UTF-16-LE\n")) << read();
}

TEST_F(ProjectFileTest, ChangeMadeOutsideIsNotOverwritten) {
    const auto project = load(demo());
    ASSERT_TRUE(project.has_value());
    auto pulled = demo();
    pulled.Replace("h7Wq2Nd=README.md\n", "h7Wq2Nd=README.md\nk9Wq2Nd=pulled.bas\n");
    write(pulled);

    ASSERT_TRUE((*project)->addFile(nullptr, "mine.bas").has_value()); // saves by itself
    EXPECT_EQ(read(), pulled);
    EXPECT_EQ((*project)->save(), std::unexpected(Project::Error::ChangedOnDisk));
    EXPECT_EQ(read(), pulled);

    EXPECT_TRUE((*project)->save(Project::SaveMode::Overwrite).has_value());
    EXPECT_TRUE(read().Contains("=mine.bas\n"));
    EXPECT_FALSE(read().Contains("pulled.bas"));
    // From here on it is the project's own file again.
    ASSERT_TRUE((*project)->addFile(nullptr, "next.bas").has_value());
    EXPECT_TRUE(read().Contains("=next.bas\n"));
}

TEST_F(ProjectFileTest, ConvertedLineEndsAreNoChange) {
    const auto project = load(demo());
    ASSERT_TRUE(project.has_value());
    auto converted = demo();
    converted.Replace("\n", "\r\n"); // as git does with core.autocrlf
    write(converted);
    ASSERT_TRUE((*project)->addFile(nullptr, "mine.bas").has_value());
    EXPECT_TRUE(read().Contains("=mine.bas\n"));
}

TEST_F(ProjectFileTest, DeletedFileIsWrittenAgain) {
    const auto project = load(demo());
    ASSERT_TRUE(project.has_value());
    fs::remove(file());
    ASSERT_TRUE((*project)->addFile(nullptr, "mine.bas").has_value());
    EXPECT_TRUE(read().Contains("=mine.bas\n"));
}

TEST_F(ProjectFileTest, ProtectedFileIsReportedAndKept) {
    const wxLogNull quiet;
    const auto project = load(demo());
    ASSERT_TRUE(project.has_value());
    fs::permissions(file(), fs::perms::owner_write | fs::perms::group_write | fs::perms::others_write, fs::perm_options::remove);
    if (wxFileName::IsFileWritable(toWxString(file()))) {
        GTEST_SKIP() << "This user can write to protected files";
    }
    const auto countFiles = [&] { return std::distance(fs::directory_iterator(rootDir()), {}); };
    const auto before = countFiles();
    ASSERT_TRUE((*project)->addFile(nullptr, "mine.bas").has_value());
    EXPECT_EQ((*project)->save(), std::unexpected(Project::Error::IoError));
    EXPECT_EQ(read(), demo());
    EXPECT_EQ(countFiles(), before + 1); // the new file, and no temporary one

    // Saved with the next attempt that works.
    fs::permissions(file(), fs::perms::owner_write, fs::perm_options::add);
    EXPECT_TRUE((*project)->save().has_value());
    EXPECT_TRUE(read().Contains("=mine.bas\n"));
}

#ifdef __WXMSW__
TEST_F(ProjectFileTest, FileInUseIsReportedAndKept) {
    const wxLogNull quiet;
    const auto project = load(demo());
    ASSERT_TRUE(project.has_value());
    auto* reader = ::_wfsopen(file().c_str(), L"rb", _SH_DENYWR); // others may only read
    ASSERT_NE(reader, nullptr);
    const auto countFiles = [&] { return std::distance(fs::directory_iterator(rootDir()), {}); };
    const auto before = countFiles();
    ASSERT_TRUE((*project)->addFile(nullptr, "mine.bas").has_value());
    EXPECT_EQ((*project)->save(), std::unexpected(Project::Error::IoError));
    EXPECT_EQ(countFiles(), before + 1); // the new file, and no temporary one
    std::fclose(reader);
    EXPECT_EQ(read(), demo());
    EXPECT_TRUE((*project)->save().has_value());
    EXPECT_TRUE(read().Contains("=mine.bas\n"));
}
#endif

TEST_F(ProjectFileTest, EditorDefaultsDoNotMatter) {
    auto& editor = m_config->config()["editor"];
    const auto encoding = editor.get_or("encoding", "UTF-8");
    const auto eolMode = editor.get_or("eolMode", "LF");
    editor["encoding"] = "UTF-16-LE"; // what demo() stores for socket.bas
    editor["eolMode"] = "CRLF";
    const auto project = load(demo());
    ASSERT_TRUE(project.has_value());
    EXPECT_EQ(save(**project), demo());
    const auto* main = (*project)->findByPath(rootDir() / "src" / "main.bas")->document();
    EXPECT_EQ(main->getEncoding(), TextEncoding::UTF8);
    EXPECT_EQ(main->getEolMode(), EolMode::LF);

    // A new file does get the defaults, and they are stored for everyone.
    ASSERT_TRUE((*project)->addFile(nullptr, "new.bas").has_value());
    EXPECT_TRUE(read().Contains("]\nencoding=UTF-16-LE\neolMode=CRLF\n")) << read();
    editor["encoding"] = encoding;
    editor["eolMode"] = eolMode;
}

TEST_F(ProjectFileTest, FollowsItsRenamedFileAndFolder) {
    const auto project = load(demo());
    ASSERT_TRUE(project.has_value());
    const auto outer = rootDir().parent_path();
    const auto moved = outer / "moved";

    // Only the paths matter here. The files stay where they are.
    (*project)->followRename(file(), rootDir() / "game.fbp");
    EXPECT_EQ((*project)->getProjectFile(), rootDir() / "game.fbp");
    EXPECT_EQ((*project)->getRoot()->path, rootDir());

    (*project)->followRename(rootDir() / "src", rootDir() / "lib"); // neither of them
    EXPECT_EQ((*project)->getProjectFile(), rootDir() / "game.fbp");

    (*project)->followRename(rootDir(), moved);
    EXPECT_EQ((*project)->getProjectFile(), moved / "game.fbp");
    EXPECT_EQ((*project)->getRoot()->path, moved);
    EXPECT_EQ((*project)->getSessionPath(), moved / ".fbide" / "session.ini");
    auto* socket = (*project)->findByPath(moved / "src" / "net" / "socket.bas");
    ASSERT_NE(socket, nullptr);
    EXPECT_EQ(socket->document()->getFilePath(), moved / "src" / "net" / "socket.bas");
    EXPECT_EQ((*project)->findByPath(rootDir() / "src"), nullptr);

    (*project)->followRename(outer, outer.parent_path() / "above"); // the folder it is in
    EXPECT_EQ((*project)->getProjectFile(), outer.parent_path() / "above" / "moved" / "game.fbp");
    EXPECT_EQ(socket->path, outer.parent_path() / "above" / "moved" / "src" / "net" / "socket.bas");
}

TEST_F(ProjectFileTest, IdUsedTwiceIsReported) {
    expectError(
        header() + "[folders]\naZ3kP9q=src\n[files]\nd4Rb9nW=a.bas\n[files/aZ3kP9q]\nd4Rb9nW=b.bas\n",
        Kind::InvalidEntry, "[files/aZ3kP9q] d4Rb9nW=b.bas"
    );
    // A folder inside itself must not recurse for ever.
    expectError(
        header() + "[folders]\naZ3kP9q=src\n[folders/aZ3kP9q]\naZ3kP9q=src\n",
        Kind::InvalidEntry, "[folders/aZ3kP9q] aZ3kP9q=src"
    );
}

TEST_F(ProjectFileTest, SectionOfAnUnlistedFolderIsReported) {
    // Loading the rest would drop socket.bas from the project on the next save.
    expectError(header() + "[files/c1Qf8Lp]\nf2Yh7Qm=socket.bas\n", Kind::UnknownFolder, "[files/c1Qf8Lp]");
    expectError(header() + "[folders/c1Qf8Lp]\naZ3kP9q=src\n", Kind::UnknownFolder, "[folders/c1Qf8Lp]");
    // Only a folder can own a section.
    expectError(header() + "[files]\nd4Rb9nW=a.bas\n[files/d4Rb9nW]\ne8Tz3kP=b.bas\n", Kind::UnknownFolder, "[files/d4Rb9nW]");
}

TEST_F(ProjectFileTest, UnresolvedMergeConflictIsReported) {
    expectError(
        header() + "[files]\n<<<<<<< HEAD\nd4Rb9nW=a.bas\n=======\ne8Tz3kP=b.bas\n>>>>>>> other\n",
        Kind::MergeConflict, "<<<<<<< HEAD"
    );
    // An entry without a name makes wxFileConfig assert.
    expectError(header() + "[files]\r\n =a.bas\r\n", Kind::InvalidEntry, "=a.bas");
}

TEST_F(ProjectTest, MutationAutoSavesWhenLoaded) {
    const auto fbp = rootDir() / "auto.fbp";
    { std::ofstream { fbp } << "format=1\nname=Auto\n"; }
    auto project = Project::loadFrom(fbp, *m_catalog, *m_config).value();
    ASSERT_TRUE(project->addFolder(project->getRoot(), "lib").has_value());

    const auto reloaded = Project::loadFrom(fbp, *m_catalog, *m_config);
    ASSERT_TRUE(reloaded.has_value());
    const auto* root = (*reloaded)->getRoot();
    ASSERT_EQ(root->getFolder()->children.size(), 1U);
    EXPECT_EQ(root->getFolder()->children.front()->name(), "lib");
}
