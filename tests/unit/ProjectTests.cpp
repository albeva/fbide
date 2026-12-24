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
#include "compiler/BuildTask.hpp"
#include "compiler/CompilerConfigCatalog.hpp"
#include "config/ConfigManager.hpp"
#include "config/Version.hpp"
#include "document/Document.hpp"
#include "editor/lexilla/FBSciLexer.hpp"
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

TEST(ProjectNodeIdTest, ParseAcceptsOnlyWhatStringReturns) {
    using Id = Project::Node::Id;
    const auto id = Id::generate();
    EXPECT_EQ(Id::parse(id.string()), id);
    for (const wxString text : { "", "0", "0aZ3kP9q", " aZ3kP9q", "aZ3-kP9q", "zzzzzzzzzzzz" }) {
        EXPECT_EQ(Id::parse(text), std::nullopt) << text;
    }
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

TEST_F(ProjectTest, EphemeralCapabilitiesFollowActiveFreeBasic) {
    auto project = makeEphemeral();
    auto* doc = project.adopt(makeDoc(DocumentType::FreeBASIC));
    project.setActive(doc);
    EXPECT_TRUE(project.getCapabilities() & +ProjectBase::Capability::Compile);
}

TEST_F(ProjectTest, EphemeralNoBuildContextForNonFreeBasicActive) {
    auto project = makeEphemeral();
    auto* doc = project.adopt(makeDoc(DocumentType::Text));
    project.setActive(doc);
    EXPECT_EQ(project.getCapabilities(), 0U);
}

TEST_F(ProjectTest, EphemeralNoBuildContextWithoutActive) {
    auto project = makeEphemeral();
    project.adopt(makeDoc(DocumentType::FreeBASIC));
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
    project.setArtefact(first, "/out/first.exe");
    EXPECT_EQ(project.getArtefact(first), fs::path { "/out/first.exe" });
    EXPECT_TRUE(project.getArtefact(second).empty());
}

TEST_F(ProjectTest, EphemeralConfigurationIsPerDocument) {
    auto project = makeEphemeral();
    const auto* first = project.adopt(makeDoc());
    const auto* second = project.adopt(makeDoc());
    project.setConfigurationSlug(first, "cfg-1");
    EXPECT_EQ(project.getConfigurationSlug(first), std::optional<wxString> { "cfg-1" });
    EXPECT_FALSE(project.getConfigurationSlug(second).has_value());
}

TEST_F(ProjectTest, EphemeralSessionRestoresConfigurationPerDocument) {
    auto project = makeEphemeral();
    auto* first = project.adopt(makeDoc());
    auto* second = project.adopt(makeDoc());
    project.setConfigurationSlug(first, "cfg-1");
    project.setConfigurationSlug(second, "cfg-2");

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
    EXPECT_EQ(restored.getConfigurationSlug(restoredFirst), std::optional<wxString> { "cfg-1" });
    EXPECT_EQ(restored.getConfigurationSlug(restoredSecond), std::optional<wxString> { "cfg-2" });
}

TEST_F(ProjectTest, EphemeralReleaseHandsDocumentOver) {
    auto project = makeEphemeral();
    auto* doc = project.adopt(makeDoc());
    project.setActive(doc);
    project.setArtefact(doc, "/out/a.exe");

    const auto released = project.release(doc);
    EXPECT_EQ(released.get(), doc);
    EXPECT_TRUE(project.getDocuments().empty());
    EXPECT_TRUE(project.getArtefact(doc).empty());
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
    std::ignore = project.addFile(src, "foo.bas");
    std::ignore = project.addFile(lib, "foo.bas"); // blocker at destination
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
    std::ignore = project.addFile(project.getRoot(), "b.bas");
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
    std::ignore = project.addFile(project.getRoot(), "zebra.bas");
    std::ignore = project.addFile(project.getRoot(), "apple.bas");
    std::ignore = project.addFolder(project.getRoot(), "mango");
    std::ignore = project.addFolder(project.getRoot(), "banana");
    const auto& children = project.getRoot()->getFolder()->children;
    ASSERT_EQ(children.size(), 4U);
    // Folders first (name-sorted), then files (name-sorted).
    EXPECT_EQ(children[0]->name(), "banana");
    EXPECT_EQ(children[1]->name(), "mango");
    EXPECT_EQ(children[2]->name(), "apple.bas");
    EXPECT_EQ(children[3]->name(), "zebra.bas");
}

// --- supports --------------------------------------------------------------

TEST_F(ProjectTest, ActionsDependOnTheKindOfNode) {
    using Action = Project::Action;
    auto project = makePersistent();
    const auto* root = project.getRoot();
    const auto* folder = project.addFolder(nullptr, "f").value();
    const auto* file = project.addFile(nullptr, "a.bas").value();
    for (const auto action : { Action::AddFolder, Action::AddSourceFile, Action::AddHeaderFile, Action::AddExisting }) {
        EXPECT_TRUE(project.supports(root, action));
        EXPECT_TRUE(project.supports(folder, action));
        EXPECT_FALSE(project.supports(file, action));
    }
    for (const auto* node : { root, folder, file }) {
        EXPECT_TRUE(project.supports(node, Action::Rename));
        EXPECT_EQ(project.supports(node, Action::Remove), node != root);
        EXPECT_EQ(project.supports(node, Action::Settings), node == root);
    }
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

TEST_F(ProjectTest, ReleasedDocumentIsReplaced) {
    auto ephemeral = makeEphemeral();
    auto project = makePersistent();
    auto* node = project.addFile(nullptr, "notes.bas").value();
    auto* open = node->document();
    open->setType(DocumentType::Text);
    open->setEncoding(TextEncoding::UTF16_LE);
    open->markSaved();
    open->setEncoding(TextEncoding::UTF16_BE); // isn't saved

    EXPECT_EQ(ephemeral.adopt(project.releaseDocument(node)), open);
    EXPECT_EQ(open->getProject(), &ephemeral);
    EXPECT_EQ(open->getNode(), nullptr);
    EXPECT_EQ(open->getFilePath(), node->path);
    ASSERT_NE(node->document(), nullptr);
    EXPECT_NE(node->document(), open);
    EXPECT_EQ(node->document()->getProject(), &project);
    EXPECT_EQ(node->document()->getType(), DocumentType::Text); // the project still stores these
    EXPECT_EQ(node->document()->getEncoding(), TextEncoding::UTF16_LE);
    EXPECT_FALSE(node->document()->isModified());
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

TEST_F(ProjectTest, PersistentCapabilitiesFollowTheOutputType) {
    using Capability = ProjectBase::Capability;
    auto project = makePersistent();
    constexpr auto always = +Capability::Compile | +Capability::Rebuild | +Capability::CompileFile;
    EXPECT_EQ(project.getCapabilities(), always | +Capability::CompileAndRun | +Capability::Run);
    for (const auto type : { BuildSettings::OutputType::StaticLibrary, BuildSettings::OutputType::DynamicLibrary }) {
        BuildSettings settings;
        settings.type = type;
        project.setBuildSettings(settings);
        EXPECT_EQ(project.getCapabilities(), always);
    }
}

// --- build state -----------------------------------------------------------

TEST_F(ProjectTest, PersistentHasOneArtefact) {
    auto project = makePersistent();
    const auto* file = project.addFile(nullptr, "a.bas").value();
    EXPECT_TRUE(project.getArtefact(nullptr).empty());
    project.setArtefact(nullptr, "/out/demo.exe");
    EXPECT_EQ(project.getArtefact(nullptr), fs::path { "/out/demo.exe" });
    EXPECT_EQ(project.getArtefact(file->document()), fs::path { "/out/demo.exe" });

    BuildSettings settings;
    settings.defaults.name = "other";
    project.setBuildSettings(settings);
    EXPECT_TRUE(project.getArtefact(nullptr).empty()); // Run must compile first
}

TEST_F(ProjectTest, ArtefactIsForOneTargetAndConfiguration) {
    auto project = makePersistent();
    auto settings = makeNewProjectSettings();
    const auto debug = settings.targets[0].id;
    const auto release = settings.targets[1].id;
    project.setBuildSettings(settings);
    project.setOptions({ .target = debug });
    const auto has = [&] { return !project.getArtefact(nullptr).empty(); };
    project.setArtefact(nullptr, "/out/demo.exe");
    project.setParameters("--level 3"); // for running, not for building
    EXPECT_TRUE(has());

    // What belongs to other targets, or doesn't change what is built.
    std::swap(settings.targets[0], settings.targets[1]);
    settings.targets[0].settings.flags = "-O 3";
    settings.targets[1].name = "Development";
    settings.targets[1].settings.flags = "-exx";
    settings.defaults.flags = "-g";
    project.setBuildSettings(settings);
    EXPECT_TRUE(has()); // still "-g -exx"
    settings.targets[1].settings.flagsOff = "-g";
    project.setBuildSettings(settings);
    EXPECT_FALSE(has());
    settings.targets[1].settings.flagsOff.clear();
    settings.defaults.output = "bin/<$target>"; // now the name counts
    project.setBuildSettings(settings);
    EXPECT_FALSE(has());
    project.setArtefact(nullptr, "/out/demo.exe");
    settings.targets[1].name = "Debug";
    project.setBuildSettings(settings);
    EXPECT_FALSE(has());
    project.setArtefact(nullptr, "/out/demo.exe");

    project.setOptions({ .target = release });
    EXPECT_FALSE(has());
    project.setOptions({ .target = debug });
    EXPECT_TRUE(has()); // nothing else was built meanwhile

    const auto other = m_catalog->createFromCanonical("Other");
    m_catalog->setOverride(other, CompilerField::CompileCommand, "\"<$fbc>\" -target linux \"<$file>\"");
    EXPECT_TRUE(has());
    project.setOptions({ .target = debug, .configurations = { { debug, other } } });
    EXPECT_FALSE(has());
    project.setOptions({ .target = debug, .configurations = { { release, other } } });
    EXPECT_TRUE(has());
    m_catalog->setActiveSlug(other); // the project follows it
    EXPECT_FALSE(has());
}

TEST_F(ProjectTest, ParametersOfFilesAndProjects) {
    auto files = makeEphemeral();
    auto project = makePersistent();
    files.setParameters("-a \"b c\"");
    EXPECT_EQ(files.getParameters(), "-a \"b c\"");
    EXPECT_EQ(project.getParameters(), "");
    project.setParameters("--level 3");
    EXPECT_EQ(project.getOptions().parameters, "--level 3");
    EXPECT_EQ(project.getParameters(), "--level 3");
    EXPECT_EQ(files.getParameters(), "-a \"b c\"");
}

TEST_F(ProjectTest, EachTargetHasACompilerConfiguration) {
    auto project = makePersistent();
    const auto settings = makeNewProjectSettings();
    const auto debug = settings.targets[0].id;
    project.setBuildSettings(settings);
    const auto first = m_catalog->createFromCanonical("First");
    const auto second = m_catalog->createFromCanonical("Second");
    const auto used = [&](const ProjectOptions& options) {
        project.setOptions(options);
        return project.getCompilerConfig(nullptr).slug;
    };
    const auto active = m_catalog->activeSlug();
    EXPECT_EQ(used({ .target = debug }), active);
    EXPECT_FALSE(project.getConfigurationSlug(nullptr).has_value()); // follows the active one
    // Without one of its own a target has that of Default.
    EXPECT_EQ(used({ .target = debug, .configurations = { { {}, first } } }), first);
    EXPECT_EQ(used({ .target = debug, .configurations = { { {}, first }, { debug, second } } }), second);
    EXPECT_EQ(used({ .configurations = { { {}, first }, { debug, second } } }), first);
    EXPECT_EQ(used({ .configurations = { { debug, second } } }), active);
    // Not defined on this computer: like for documents, the active one is used.
    EXPECT_EQ(used({ .target = debug, .configurations = { { {}, first }, { debug, "cfg-99" } } }), active);
    // A target that the project doesn't have is Default.
    const auto gone = BuildTarget::Id::generate();
    EXPECT_EQ(used({ .target = gone, .configurations = { { {}, first }, { gone, second } } }), first);
}

TEST_F(ProjectTest, SessionOfAStandaloneFileDoesNotSetTheConfigurationOfAProject) {
    // A session file may list a file that belongs to the open project.
    auto project = makePersistent();
    const auto* file = project.addFile(nullptr, "a.bas").value();
    wxFileConfig cfg(wxEmptyString, wxEmptyString, wxEmptyString, wxEmptyString, 0);
    cfg.Write("configuration", "cfg-1");
    file->document()->loadSessionAttributes(cfg, SessionScope::Ephemeral);
    EXPECT_FALSE(project.getConfigurationSlug(nullptr).has_value());

    project.setOptions({ .configurations = { { {}, "cfg-2" } } });
    wxFileConfig saved(wxEmptyString, wxEmptyString, wxEmptyString, wxEmptyString, 0);
    file->document()->setSessionAttributes(saved, SessionScope::Ephemeral);
    EXPECT_FALSE(saved.HasEntry("configuration"));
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

    (*project)->followRename(rootDir() / "src", rootDir() / "lib"); // renamed by another project
    EXPECT_EQ((*project)->getProjectFile(), rootDir() / "game.fbp");
    EXPECT_NE((*project)->findByPath(rootDir() / "lib" / "net" / "socket.bas"), nullptr);
    EXPECT_EQ((*project)->findByPath(rootDir() / "src"), nullptr);
    (*project)->followRename(rootDir() / "lib", outer / "lib"); // can't be in the project there
    EXPECT_NE((*project)->findByPath(rootDir() / "lib"), nullptr);
    (*project)->followRename(rootDir() / "lib", rootDir() / "src");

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

// --- build settings --------------------------------------------------------

/// Every key that the build sections can have, in the order they are written.
class ProjectBuildFileTest : public ProjectFileTest {
protected:
    [[nodiscard]] static auto everyKey() -> wxString {
        return header()
             + "[folders]\naZ3kP9q=src\nb7Kt2mX=tests\n"
               "[files]\n[files/aZ3kP9q]\nd4Rb9nW=main.bas\ne8Tz3kP=old.bas\n"
               "[build]\n"
               "main=d4Rb9nW\n"
               "type=dynamicLibrary\n"
               "method=mainFile\n"
               "cmdline=no\n"
               "name=snake\n"
               "output=bin/<$target>\n"
               "subsystem=console\n"
               "includes=inc \"third party/inc\"\n"
               "defines=APP_VERSION=12 \"TITLE=My app\" \"QUOTED=\"\"a b\"\"\"\n"
               "flags=-mt -w all\n"
               "libraries=gdi32 user32\n"
               "libraryPaths=lib/<$system>\n"
               "linkerFlags=--stack 1000\n"
               "assemblerFlags=--strip-local-absolute\n"
               "cFlags=-march=native\n"
               "runDir=data\n"
               "before=scripts\\\\gen.cmd \"a b\"\n"
               "after=echo %PATH% $HOME\n"
               "publicIncludes=api\n"
               "publicDefines=USE_SNAKE\n"
               "makefile=build/app.mk\n"
               "makeArguments=FBC=<$fbc> \"NAME=My app\"\n"
               "makeBuild=all docs\n"
               "makeRun=run\n"
               "makeClean=distclean\n"
               // In the order of the list, which is not that of the ids or names.
               "[targets]\nq7Lm2Xc=Release\na4Tn8Rw=Debug\nzz8Rw=Linux & more\nB1=Empty\n"
               "[targets/q7Lm2Xc]\n"
               "name=snake2\n"
               "output=out\n"
               "subsystem=gui\n"
               "includes=more\n"
               "defines=NDEBUG\n"
               "flags=-O 3\n"
               "flagsOff=-mt -w all\n"
               "libraries=zlib\n"
               "libraryPaths=lib2\n"
               "linkerFlags=--large\n"
               "assemblerFlags=-W\n"
               "cFlags=-O3\n"
               "runDir=data2\n"
               "before=gen\n"
               "after=pack\n"
               "publicIncludes=api2\n"
               "publicDefines=FAST\n"
               "makefile=release.mk\n"
               "makeArguments=-j4\n"
               "makeBuild=release\n"
               "makeRun=play\n"
               "makeClean=clean-release\n"
               "[targets/a4Tn8Rw]\nflags=-g -exx\n"
               "[targets/zz8Rw]\nlibraries=X11\n"
               "[dependencies]\nh3Vn5Qs=../engine/engine.fbp\n"
               "[options]\n"
               "[options/e8Tz3kP]\nbuild=no\nencoding=UTF-16-LE\n"
               "[options/b7Kt2mX]\nbuild=no\n";
    }
};

TEST_F(ProjectBuildFileTest, EveryKeySurvives) {
    const auto project = load(everyKey());
    ASSERT_TRUE(project.has_value());
    const auto text = save(**project);
    EXPECT_EQ(linesOnlyIn(text, everyKey()), std::vector<wxString> {});
    EXPECT_EQ(text, everyKey());

    const auto& build = (*project)->getBuildSettings();
    using Strings = std::vector<wxString>;
    EXPECT_EQ((*project)->getChosenMainFile(), (*project)->findByPath(rootDir() / "src" / "main.bas"));
    EXPECT_EQ(build.type, BuildSettings::OutputType::DynamicLibrary);
    EXPECT_EQ(build.method, BuildSettings::Method::MainFile);
    EXPECT_FALSE(build.useCmdline);
    EXPECT_EQ(build.defaults.makeArguments, (Strings { "FBC=<$fbc>", "NAME=My app" }));
    EXPECT_EQ(build.defaults.output, "bin/<$target>");
    EXPECT_EQ(build.defaults.includes, (Strings { "inc", "third party/inc" }));
    EXPECT_EQ(build.defaults.defines, (Strings { "APP_VERSION=12", "TITLE=My app", "QUOTED=\"a b\"" }));
    EXPECT_EQ(build.defaults.before, "scripts\\gen.cmd \"a b\"");
    EXPECT_EQ(build.defaults.after, "echo %PATH% $HOME");
    EXPECT_EQ(build.defaults.subsystem, TargetSettings::Subsystem::Console);
    ASSERT_EQ(build.targets.size(), 4U);
    const auto& release = build.targets[0];
    EXPECT_EQ(release.id, BuildTarget::Id { "q7Lm2Xc" });
    EXPECT_EQ(release.name, "Release");
    EXPECT_EQ(release.settings.subsystem, TargetSettings::Subsystem::Gui);
    EXPECT_EQ(release.settings.flags, "-O 3");
    EXPECT_EQ(release.settings.flagsOff, "-mt -w all");
    EXPECT_EQ(release.settings.publicDefines, Strings { "FAST" });
    EXPECT_EQ(build.targets[2].name, "Linux & more");
    EXPECT_EQ(build.targets[2].settings.libraries, Strings { "X11" });
    EXPECT_EQ(build.targets[3], (BuildTarget { .id = BuildTarget::Id { "B1" }, .name = "Empty" }));
    ASSERT_EQ(build.dependencies.size(), 1U);
    EXPECT_EQ(build.dependencies[0].path, "../engine/engine.fbp");
    EXPECT_TRUE((*project)->isExcluded((*project)->findByPath(rootDir() / "tests")));
    EXPECT_TRUE((*project)->isExcluded((*project)->findByPath(rootDir() / "src" / "old.bas")));
    EXPECT_FALSE((*project)->isExcluded((*project)->findByPath(rootDir() / "src")));
}

TEST_F(ProjectBuildFileTest, DefaultsAreNotWritten) {
    const auto project = load(demo());
    ASSERT_TRUE(project.has_value());
    EXPECT_EQ((*project)->getBuildSettings(), BuildSettings {});

    // The targets of a new project are written, as they are no default.
    const auto settings = makeNewProjectSettings();
    (*project)->setBuildSettings(settings);
    const auto debug = settings.targets[0].id.string();
    const auto release = settings.targets[1].id.string();
    EXPECT_TRUE(read().Contains("[targets]\n" + debug + "=Debug\n" + release + "=Release\n[targets/" + debug + "]\nflags=-g -exx\n")) << read();
    EXPECT_EQ(load(read()).value()->getBuildSettings(), settings);

    (*project)->setBuildSettings({});
    EXPECT_EQ(read(), demo());
}

TEST_F(ProjectBuildFileTest, AnyTextSurvives) {
    const auto project = load(header());
    ASSERT_TRUE(project.has_value());
    const wxString umlauts = L"Gr\u00F6\u00DFe \u65E5\u672C";
    const std::vector<wxString> list { "\"first quoted\"", "", "a\"b", "C:\\dir\\", "with space\\", "tab\there", "\"", "\"\"", umlauts, "$HOME", "x=1" };
    BuildSettings settings;
    settings.defaults.defines = list;
    settings.defaults.includes = { "one two" };
    settings.defaults.flags = " -leading \"q\" \\ ";
    settings.defaults.name = umlauts;
    settings.defaults.before = "\"C:\\my tools\\gen.exe\" \"%1\" \\\"x\\\"";
    settings.defaults.after = "line 1\nline 2";
    settings.targets = { { .id = BuildTarget::Id::generate(), .name = umlauts + " = $HOME; [x] #1", .settings = settings.defaults } };
    settings.targets[0].settings.flagsOff = "\"-x y\" -z";
    settings.dependencies = { { .id = BuildDependency::Id::generate(), .path = "../" + umlauts + "/a b.fbp" } };
    (*project)->setBuildSettings(settings);

    const auto text = read();
    const auto loaded = load(text);
    ASSERT_TRUE(loaded.has_value());
    EXPECT_EQ((*loaded)->getBuildSettings(), settings) << text;
    EXPECT_EQ(save(**loaded), text);
}

TEST_F(ProjectBuildFileTest, Methods) {
    using Method = BuildSettings::Method;
    for (const auto& [text, method] : std::initializer_list<std::pair<const char*, Method>> {
             { "", Method::Steps }, { "method=oneCall\n", Method::OneCall }, { "method=mainFile\n", Method::MainFile }, { "method=makefile\n", Method::Makefile } }) {
        const auto project = load(demo() + "[build]\n" + text);
        ASSERT_TRUE(project.has_value());
        EXPECT_EQ((*project)->getBuildSettings().method, method) << text;
        EXPECT_EQ(save(**project).Contains("method="), *text != '\0') << text;
    }
    // Was called so before there were others.
    const auto old = load(demo() + "[build]\noneCall=yes\n");
    ASSERT_TRUE(old.has_value());
    EXPECT_EQ((*old)->getBuildSettings().method, Method::OneCall);
    EXPECT_TRUE(save(**old).Contains("method=oneCall\n"));
    EXPECT_FALSE(save(**old).Contains("oneCall=yes"));
}

TEST_F(ProjectBuildFileTest, InvalidValuesHaveTheirDefault) {
    // As for the options of a file: ignored, and gone with the next save.
    const auto project = load(
        demo() + "build=perhaps\n"
                 "[build]\nmain=not-an-id\ntype=game\nmethod=magic\ncmdline=perhaps\nsubsystem=tty\nfuture=1\nname=snake\nflagsOff=-g\n"
                 "[targets]\na4Tn8Rw=Debug\n[targets/a4Tn8Rw]\nsubsystem=tty\nmain=d4Rb9nW\n"
    );
    ASSERT_TRUE(project.has_value());
    BuildSettings expected;
    expected.defaults.name = "snake";
    expected.targets = { { .id = BuildTarget::Id { "a4Tn8Rw" }, .name = "Debug" } };
    EXPECT_EQ((*project)->getBuildSettings(), expected);
    EXPECT_EQ((*project)->getChosenMainFile(), nullptr);
    EXPECT_EQ((*project)->getDocuments().size(), 4U);
    EXPECT_EQ(linesOnlyIn(save(**project), demo()), (std::vector<wxString> { "[build]", "name=snake", "[targets]", "a4Tn8Rw=Debug" }));
}

TEST_F(ProjectBuildFileTest, SectionsForSystemsAndProfilesAreIgnored) {
    // Development versions of FBIde wrote these.
    const auto project = load(demo() + "[build]\noutput=bin\n[build/debug]\nflags=-g\n[build/release]\nflags=\n[build/windows]\nsubsystem=gui\n");
    ASSERT_TRUE(project.has_value());
    EXPECT_EQ((*project)->getDocuments().size(), 4U);
    BuildSettings expected;
    expected.defaults.output = "bin";
    EXPECT_EQ((*project)->getBuildSettings(), expected);
    EXPECT_EQ(linesOnlyIn(save(**project), demo()), (std::vector<wxString> { "[build]", "output=bin" }));
}

TEST_F(ProjectBuildFileTest, TargetsKeepTheirOrder) {
    const auto text = header() + "[targets]\nzz1=B\nAa2=c\nmm3=A\n";
    const auto project = load(text);
    ASSERT_TRUE(project.has_value());
    auto settings = (*project)->getBuildSettings();
    std::swap(settings.targets[0], settings.targets[2]);
    (*project)->setBuildSettings(settings);
    EXPECT_TRUE(read().Contains("[targets]\nmm3=A\nAa2=c\nzz1=B\n")) << read();

    // Written by hand: with other sections and comments between, spaces, and line ends of Windows.
    const auto other = load("format=1\r\n[Targets] ; all\r\n; mine\r\n zz1 = B\r\n\r\nAa2=c\r\n[targets/zz1]\r\nflags=-g\r\n[build]\r\nmm3=x\r\n[targets]\r\nmm3=A\r\n");
    ASSERT_TRUE(other.has_value());
    wxString names;
    for (const auto& target : (*other)->getBuildSettings().targets) {
        names += target.name + " " + target.settings.flags + ";";
    }
    EXPECT_EQ(names, "B -g;c ;A ;");
}

TEST_F(ProjectBuildFileTest, TargetsWithTheSameName) {
    // As when two branches add one. Default isn't in the list, so its name is taken as well.
    const auto project = load(header() + "[targets]\nzz1=Debug\nAa2=DEBUG\nmm3=default\n[targets/zz1]\nflags=-g\n[targets/Aa2]\nflags=-O 1\n[targets/bb4]\nflags=-mt\n");
    ASSERT_TRUE(project.has_value());
    EXPECT_EQ(save(**project), header() + "[targets]\nzz1=Debug\n[targets/zz1]\nflags=-g\n");
}

TEST_F(ProjectBuildFileTest, InvalidTargetsAreReported) {
    expectError(header() + "[targets]\nnot-an-id=Debug\n", Kind::InvalidEntry, "[targets] not-an-id=Debug");
    expectError(header() + "[targets]\nzz1=\n", Kind::InvalidEntry, "[targets] zz1=");
    // The key of Default in options.ini, and the name of its build folder.
    expectError(header() + "[targets]\nDefault=Debug\n", Kind::InvalidEntry, "[targets] Default=Debug");
    // One would be gone with the next save.
    const wxLogNull quiet;
    expectError(header() + "[targets]\nzz1=Debug\nZZ1=Release\n", Kind::InvalidEntry, "[targets] zz1=Release");
    expectError(header() + "[targets]\nzz1=Debug\nzz1=Debug\n", Kind::InvalidEntry, "[targets] zz1=Debug");
}

TEST_F(ProjectBuildFileTest, MainFileMustBeAFileOfTheProject) {
    for (const wxString id : { "zZ3kP9q", "aZ3kP9q" }) { // unknown, and a folder
        const auto project = load(demo() + "[build]\nmain=" + id + "\n");
        ASSERT_TRUE(project.has_value());
        EXPECT_EQ((*project)->getChosenMainFile(), nullptr);
        EXPECT_EQ(save(**project), demo());
    }
}

TEST_F(ProjectBuildFileTest, InvalidDependenciesAreReported) {
    expectError(header() + "[dependencies]\nnot-an-id=../a.fbp\n", Kind::InvalidEntry, "[dependencies] not-an-id=../a.fbp");
    expectError(header() + "[dependencies]\nh3Vn5Qs=\n", Kind::InvalidEntry, "[dependencies] h3Vn5Qs=");
}

TEST_F(ProjectBuildFileTest, DependenciesAreSortedAndListedOnce) {
    const auto project = load(header() + "[dependencies]\na1Vn5Qs=../z.fbp\nb1Vn5Qs=../a.fbp\nc1Vn5Qs=../lib/../z.fbp\n");
    ASSERT_TRUE(project.has_value());
    EXPECT_EQ(save(**project), header() + "[dependencies]\nb1Vn5Qs=../a.fbp\na1Vn5Qs=../z.fbp\n");
}

TEST_F(ProjectBuildFileTest, ChangesAreSavedAndReportedOnce) {
    const auto project = load(demo());
    ASSERT_TRUE(project.has_value());
    int changes = 0;
    (*project)->onChange([&] { changes++; });
    auto* src = (*project)->findByPath(rootDir() / "src");
    const auto* main = (*project)->findByPath(rootDir() / "src" / "main.bas");
    BuildSettings settings;
    settings.defaults.name = "snake";
    for (int i = 0; i < 2; i++) {
        (*project)->setMainFile(main);
        (*project)->setBuildSettings(settings);
        (*project)->setExcluded(src, true);
    }
    EXPECT_EQ(changes, 3);
    EXPECT_TRUE(read().Contains("[build]\nmain=d4Rb9nW\nname=snake\n")) << read();
    EXPECT_TRUE(read().Contains("[options/aZ3kP9q]\nbuild=no\n")) << read();
    EXPECT_TRUE((*project)->isExcluded(main)); // with the folder

    (*project)->setMainFile(nullptr);
    (*project)->setBuildSettings({});
    (*project)->setExcluded(src, false);
    EXPECT_EQ(read(), demo());
}

TEST_F(ProjectBuildFileTest, MainFileIsForgottenOnlyWhenItIsRemoved) {
    fs::create_directories(rootDir() / "src" / "net");
    std::ofstream { rootDir() / "src" / "main.bas" } << "\n";
    const auto project = load(demo() + "[build]\nmain=d4Rb9nW\n");
    ASSERT_TRUE(project.has_value());
    auto* main = (*project)->findByPath(rootDir() / "src" / "main.bas");
    ASSERT_TRUE((*project)->renameNode(main, "start.bas").has_value());
    ASSERT_TRUE((*project)->moveNode(main, (*project)->getRoot()).has_value());
    EXPECT_EQ((*project)->getMainFile((*project)->getModules()), main);
    EXPECT_TRUE(read().Contains("main=d4Rb9nW\n"));

    (*project)->removeNode(main);
    EXPECT_EQ((*project)->getChosenMainFile(), nullptr);
    EXPECT_FALSE(read().Contains("[build]")) << read();
}

// --- options.ini and the folder it is in -----------------------------------

TEST_F(ProjectBuildFileTest, OptionsAreStoredNextToTheSession) {
    auto text = demo();
    text.Replace(".fbide/session.ini", ".fbide/demo/session.ini");
    const auto project = load(text);
    ASSERT_TRUE(project.has_value());
    const auto options = rootDir() / ".fbide" / "demo" / "options.ini";
    EXPECT_EQ((*project)->getStateFolder(), options.parent_path());
    EXPECT_EQ((*project)->getOptions(), ProjectOptions {});
    int changes = 0;
    (*project)->onChange([&] { changes++; });

    (*project)->setOptions({}); // nothing to write
    EXPECT_FALSE(fs::exists(rootDir() / ".fbide"));
    const auto target = BuildTarget::Id::generate();
    const ProjectOptions chosen {
        .target = target,
        .parameters = "\"a b\" c:\\d $HOME %PATH%",
        .configurations = { { {}, "cfg-1" }, { target, "cfg-2" }, { BuildTarget::Id::generate(), "default" } }
    };
    (*project)->setOptions(chosen);
    EXPECT_TRUE(fs::exists(options));
    EXPECT_EQ(load(text).value()->getOptions(), chosen);

    fs::remove(options);
    (*project)->setOptions(chosen); // still the same
    EXPECT_FALSE(fs::exists(options));
    EXPECT_EQ(changes, 0);
    EXPECT_EQ(read(), text);
}

TEST_F(ProjectBuildFileTest, FormatOfTheOptions) {
    const auto project = load(demo());
    ASSERT_TRUE(project.has_value());
    const BuildTarget::Id release { "q7Lm2Xc" };
    (*project)->setOptions({ .target = release, .parameters = "--level 3", .configurations = { { {}, "cfg-1" }, { release, "cfg-2" } } });
    const auto path = rootDir() / ".fbide" / "options.ini";
    wxString text;
    ASSERT_TRUE(wxFFile(toWxString(path), "rb").ReadAll(&text));
    text.Replace("\r\n", "\n");
    EXPECT_EQ(text, "target=q7Lm2Xc\nparameters=--level 3\n[configurations]\ndefault=cfg-1\nq7Lm2Xc=cfg-2\n");

    // What is not valid has its default. That includes what development versions wrote.
    std::ofstream(path, std::ios::binary) << "target=no id\nprofile=release\nconfiguration=cfg-3\n[configurations]\nno id=cfg-1\nzz1=\nDEFAULT=cfg-4\n";
    EXPECT_EQ(load(demo()).value()->getOptions(), (ProjectOptions { .configurations = { { {}, "cfg-4" } } }));
}

TEST_F(ProjectBuildFileTest, SessionDirectlyInTheStateFolderWorks) {
    const auto project = load(demo());
    ASSERT_TRUE(project.has_value());
    (*project)->setOptions({ .configurations = { { {}, "cfg-1" } } });
    EXPECT_TRUE(fs::exists(rootDir() / ".fbide" / "options.ini"));
    EXPECT_EQ(load(demo()).value()->getOptions().getConfiguration({}), "cfg-1");
    // The options must not replace the session.
    expectError("format=1\nsession=.fbide/options.ini\n", Kind::InvalidEntry, "session=.fbide/options.ini");
}

#ifdef __WXMSW__
TEST_F(ProjectBuildFileTest, NewStateFolderIsHiddenAndNotIndexed) {
    auto text = demo();
    text.Replace(".fbide/session.ini", ".fbide/demo/session.ini");
    const auto folder = rootDir() / ".fbide";
    const auto has = [](const fs::path& path, const DWORD attribute) { return (GetFileAttributesW(path.c_str()) & attribute) != 0; };
    load(text).value()->session()->save();
    EXPECT_TRUE(has(folder, FILE_ATTRIBUTE_HIDDEN));
    EXPECT_FALSE(has(folder / "demo", FILE_ATTRIBUTE_HIDDEN));
    for (const auto* name : { "", ".gitignore", "demo", "demo/session.ini" }) {
        EXPECT_TRUE(has(folder / name, FILE_ATTRIBUTE_NOT_CONTENT_INDEXED)) << name;
    }

    // Only once: the user may prefer to see it.
    SetFileAttributesW(folder.c_str(), FILE_ATTRIBUTE_NORMAL);
    load(text).value()->session()->save();
    EXPECT_FALSE(has(folder, FILE_ATTRIBUTE_HIDDEN));
}
#endif

TEST_F(ProjectBuildFileTest, NewStateFolderIsKeptOutOfVersionControl) {
    auto text = demo();
    text.Replace(".fbide/session.ini", ".fbide/demo/session.ini");
    const auto ignored = rootDir() / ".fbide" / ".gitignore";
    load(text).value()->session()->save();
    std::ifstream in(ignored);
    EXPECT_EQ(std::string(std::istreambuf_iterator(in), {}), "*\n");
    in.close();

    // Only once: the user may prefer to share something in there.
    fs::remove(ignored);
    fs::remove_all(rootDir() / ".fbide" / "demo");
    load(text).value()->session()->save();
    EXPECT_TRUE(fs::exists(rootDir() / ".fbide" / "demo" / "session.ini"));
    EXPECT_FALSE(fs::exists(ignored));
}

TEST_F(ProjectBuildFileTest, OtherFoldersAreNotIgnored) {
    auto text = demo();
    text.Replace(".fbide/session.ini", "local/demo.ini");
    load(text).value()->session()->save();
    EXPECT_TRUE(fs::exists(rootDir() / "local" / "demo.ini"));
    EXPECT_FALSE(fs::exists(rootDir() / "local" / ".gitignore"));
}

// --- modules and main file -------------------------------------------------

class ProjectModulesTest : public ProjectTest {
protected:
    void SetUp() override {
        ProjectTest::SetUp();
        m_config->config()["filePatterns"]["freebasic"] = "*.bas;*.bi";
        // By the order of DEFINE_THEME_KEYWORD_GROUPS; only the directives matter.
        FBSciLexer::setKeywords({ "", "", "", "", "", "", "if ifdef endif include", "", "" });
        m_project = std::make_unique<Project>(*m_catalog, *m_config, "demo", rootDir());
    }

    /// Write `text` to the file at `path`, and add it to the project.
    auto add(const wxString& path, const std::string& text = "print 1\n") -> Project::Node* {
        writeFile(path, text);
        return m_project->addExisting(rootDir() / toFsPath(path)).value();
    }

    void writeFile(const wxString& path, const std::string& text) const {
        const auto full = rootDir() / toFsPath(path);
        fs::create_directories(full.parent_path());
        std::ofstream(full, std::ios::binary) << text;
    }

    /// The modules, relative to the root.
    [[nodiscard]] auto modules() const -> std::string {
        std::string names;
        for (const auto* file : m_project->getModules()) {
            names += (names.empty() ? "" : " ") + toUtf8(file->path.lexically_relative(rootDir()));
        }
        return names;
    }

    [[nodiscard]] auto mainFile() const -> const Project::Node* {
        return m_project->getMainFile(m_project->getModules());
    }

    void setIncludes(std::vector<wxString> folders) const {
        BuildSettings settings;
        settings.defaults.includes = std::move(folders);
        m_project->setBuildSettings(settings);
    }

    std::unique_ptr<Project> m_project;
};

TEST_F(ProjectModulesTest, MainFileThatIsFoundDoesNotDependOnTheChosenOne) {
    using Type = BuildSettings::OutputType;
    using Method = BuildSettings::Method;
    const auto find = [&](const Type type, const Method method = Method::Steps) {
        BuildSettings settings;
        settings.type = type;
        settings.method = method;
        return m_project->findMainFile(settings);
    };
    EXPECT_EQ(find(Type::Executable), nullptr);
    EXPECT_EQ(find(Type::DynamicLibrary), nullptr);
    auto* first = add("a.bas");
    auto* second = add("b.bas");
    EXPECT_EQ(find(Type::Executable), nullptr); // the user is asked
    EXPECT_EQ(find(Type::DynamicLibrary), first);
    EXPECT_EQ(find(Type::StaticLibrary), nullptr);
    // As the only file that fbc gets, it matters which one it is.
    EXPECT_EQ(find(Type::DynamicLibrary, Method::MainFile), nullptr);

    // An excluded file is a module only as long as it is the chosen one.
    m_project->setExcluded(first, true);
    m_project->setMainFile(first);
    EXPECT_EQ(m_project->getModules().size(), 2U);
    EXPECT_EQ(find(Type::Executable), second);
    EXPECT_EQ(find(Type::StaticLibrary, Method::MainFile), second);
    EXPECT_EQ(find(Type::Executable, Method::Makefile), nullptr);
    EXPECT_EQ(mainFile(), first);
}

TEST_F(ProjectModulesTest, ArtefactIsForOneMainFile) {
    auto* first = add("a.bas");
    auto* second = add("b.bas");
    m_project->setMainFile(first);
    m_project->setArtefact(nullptr, "/out/demo.exe");
    EXPECT_FALSE(m_project->getArtefact(nullptr).empty());
    m_project->setMainFile(second);
    EXPECT_TRUE(m_project->getArtefact(nullptr).empty()); // Run must compile first
}

TEST_F(ProjectModulesTest, EveryBasFileInTreeOrder) {
    add("b.bas");
    add("A.BAS");
    add("src/z.bas");
    add("util.bi");
    add("notes.txt");
    EXPECT_EQ(modules(), "src/z.bas A.BAS b.bas");
}

TEST_F(ProjectModulesTest, IncludedFilesAreNoModules) {
    add("main.bas", "#include \"src/impl.bas\"\n  # INCLUDE ONCE \"src\\win.bas\"\n");
    add("src/impl.bas", "#include \"part.bas\"\n"); // from its own folder
    add("src/part.bas");
    add("src/win.bas", "#include \"win.bas\"\n"); // includes itself
    add("src/other.bas", "' #include \"../free.bas\"\n/' \n#include \"../free.bas\"\n'/ print \"#include\"\n");
    add("free.bas");
    EXPECT_EQ(modules(), "src/other.bas free.bas main.bas");
}

TEST_F(ProjectModulesTest, UnusualIncludes) {
    add("main.bas", "'$include: 'old.bas'\n#include _\n    \"next.bas\"\n");
    add("old.bas", "Rem $INCLUDE: 'older.bas'"); // whatever the dialect
    add("older.bas");
    add("next.bas");
    EXPECT_EQ(modules(), "main.bas");
}

TEST_F(ProjectModulesTest, InactiveBranchesAndHeadersCount) {
    add("main.bas", "#ifdef NEVER\n#include \"a.bas\"\n#endif\n#include \"all.bi\"\n");
    add("all.bi", "#include \"b.bas\"\n");
    add("a.bas");
    add("b.bas");
    EXPECT_EQ(modules(), "main.bas");
    // Text that is no code doesn't count.
    add("c.bas");
    add("readme.txt", "#include \"c.bas\"\n");
    EXPECT_EQ(modules(), "c.bas main.bas");
}

TEST_F(ProjectModulesTest, IncludesAreSearchedLikeFbcDoes) {
    add("src/main.bas", "#include \"x.bas\"\n");
    add("inc/x.bas");
    EXPECT_EQ(modules(), "inc/x.bas src/main.bas"); // nobody told where to look
    setIncludes({ "lib", "inc" });
    EXPECT_EQ(modules(), "src/main.bas");
    add("x.bas"); // fbc runs in the root, and looks there before the include folders
    EXPECT_EQ(modules(), "inc/x.bas src/main.bas");
    add("src/x.bas");
    EXPECT_EQ(modules(), "inc/x.bas src/main.bas x.bas");

    // A file that is not in the project hides one that is.
    m_project->removeNode(m_project->findByPath(rootDir() / "src" / "x.bas"));
    EXPECT_EQ(modules(), "inc/x.bas src/main.bas x.bas");
}

TEST_F(ProjectModulesTest, IncludeFoldersOfAllTargetsCount) {
    add("main.bas", "#include \"a.bas\"\n#include \"b.bas\"\n#include \"c.bas\"\n");
    add("all/a.bas");
    add("linux/b.bas");
    add("debug/c.bas");
    auto settings = makeNewProjectSettings();
    settings.defaults.includes = { "all" };
    settings.targets[0].settings.includes = { "debug" };
    settings.targets[1].settings.includes = { "linux" };
    m_project->setBuildSettings(settings);
    EXPECT_EQ(modules(), "main.bas");
    m_project->setOptions({ .target = settings.targets[1].id }); // the answer doesn't depend on it
    EXPECT_EQ(modules(), "main.bas");
}

TEST_F(ProjectModulesTest, CaseCountsLikeInFileNames) {
    add("main.bas", "#include \"IMPL.bas\"\n");
    add("impl.bas");
    EXPECT_EQ(modules(), wxFileName::IsCaseSensitive() ? "impl.bas main.bas" : "main.bas");
}

TEST_F(ProjectModulesTest, ExcludedFilesAndFolders) {
    auto* old = add("old.bas");
    add("main.bas", "#include \"tests/used.bas\"\n");
    add("impl.bas");
    add("part.bas");
    auto* tests = add("tests/all.bas", "#include \"../impl.bas\"\n")->parent;
    add("tests/used.bas", "#include \"../part.bas\"\n");
    EXPECT_EQ(modules(), "tests/all.bas main.bas old.bas");

    m_project->setExcluded(old, true);
    m_project->setExcluded(tests, true);
    // Only excluded files include impl.bas. part.bas is included by main.bas, by
    // way of an excluded one.
    EXPECT_EQ(modules(), "impl.bas main.bas");
}

TEST_F(ProjectModulesTest, OneOfFilesThatIncludeEachOtherIsCompiled) {
    const auto* a = add("a.bas", "#include \"b.bas\"\n");
    const auto* b = add("b.bas", "#include \"c.bi\"\n");
    add("c.bi", "#include \"a.bas\"\n#include \"aa.bas\"\n");
    add("aa.bas"); // not in the loop, but included by it
    EXPECT_EQ(modules(), "a.bas");
    EXPECT_EQ(mainFile(), a);
    m_project->setMainFile(b);
    EXPECT_EQ(modules(), "b.bas");
    m_project->setMainFile(nullptr);

    add("z.bas", "#include \"b.bas\"\n"); // from outside
    EXPECT_EQ(modules(), "z.bas");
}

TEST_F(ProjectModulesTest, MissingFiles) {
    add("main.bas", "#include \"gone.bas\"\n");
    fs::remove(add("gone.bas")->path);
    fs::remove(add("lost.bas", "#include \"main.bas\"\n")->path);
    EXPECT_EQ(modules(), "lost.bas main.bas"); // the build reports the missing one
}

TEST_F(ProjectModulesTest, ChangedFilesAreReadAgain) {
    add("main.bas", "#include \"a.bas\"\n");
    add("a.bas");
    add("b.bas");
    EXPECT_EQ(modules(), "b.bas main.bas");
    writeFile("main.bas", "#include \"a.bas\"\n#include \"b.bas\"\n"); // another size
    EXPECT_EQ(modules(), "main.bas");
    writeFile("main.bas", "#include \"b.bas\"\n#include \"b.bas\"\n"); // another time
    fs::last_write_time(rootDir() / "main.bas", fs::file_time_type::clock::now() + std::chrono::seconds(10));
    EXPECT_EQ(modules(), "a.bas main.bas");
    fs::remove(rootDir() / "main.bas");
    EXPECT_EQ(modules(), "a.bas b.bas main.bas");
}

TEST_F(ProjectModulesTest, MainFile) {
    EXPECT_EQ(mainFile(), nullptr);
    const auto* util = add("src/util.bas");
    EXPECT_EQ(mainFile(), util); // the only one
    const auto* inner = add("src/main.bas");
    EXPECT_EQ(mainFile(), nullptr);
    auto* main = add("main.bas");
    EXPECT_EQ(mainFile(), main);
    m_project->setMainFile(inner);
    EXPECT_EQ(mainFile(), inner);
    m_project->setMainFile(nullptr);
    m_project->setExcluded(main, true);
    EXPECT_EQ(mainFile(), nullptr);
}

TEST_F(ProjectModulesTest, TheChosenMainFileIsAlwaysCompiled) {
    auto* test = add("tests/one.bas");
    add("tests/two.bas");
    add("impl.bas", "#include \"tests/one.bas\"\n");
    m_project->setExcluded(test->parent, true);
    m_project->setMainFile(test);
    EXPECT_EQ(modules(), "tests/one.bas impl.bas");
    EXPECT_EQ(mainFile(), test);

    // Renamed to something that is no source, it has no use as main file.
    ASSERT_TRUE(m_project->renameNode(test, "one.txt").has_value());
    EXPECT_EQ(modules(), "impl.bas");
    EXPECT_EQ(mainFile()->name(), "impl.bas");
}

TEST_F(ProjectModulesTest, TagsInIncludeFolders) {
    add("main.bas", "#include \"d.bas\"\n#include \"r.bas\"\n#include \"n.bas\"\n#include \"s.bas\"\n");
    add("gen/Default/d.bas");
    add("gen/Release/r.bas");
    add("gen/game/n.bas");
    add("gen/win64/s.bas");
    auto settings = makeNewProjectSettings();
    settings.defaults.name = "game";
    settings.defaults.includes = { "gen/<$target>", "gen/<$name>", "gen/<$system>" };
    m_project->setBuildSettings(settings);
    EXPECT_EQ(modules(), "gen/win64/s.bas main.bas"); // only the compiler knows the system
}

TEST_F(ProjectModulesTest, SameIncludeForEachTarget) {
    add("main.bas", "#include \"system.bas\"\n");
    add("linux/system.bas");
    add("win/system.bas");
    auto settings = makeNewProjectSettings();
    settings.targets[0].settings.includes = { "win" };
    settings.targets[1].settings.includes = { "linux" };
    m_project->setBuildSettings(settings);
    EXPECT_EQ(modules(), "main.bas");
}

TEST_F(ProjectModulesTest, StaticLibraryHasNoMainFile) {
    const auto* main = add("main.bas");
    m_project->setMainFile(main);
    BuildSettings settings;
    settings.type = BuildSettings::OutputType::StaticLibrary;
    m_project->setBuildSettings(settings);
    EXPECT_EQ(mainFile(), nullptr);
    EXPECT_EQ(m_project->getChosenMainFile(), main); // for when the type changes back
    EXPECT_EQ(modules(), "main.bas");
}

TEST_F(ProjectModulesTest, OnlyTheMainFile) {
    auto* main = add("main.bas", "#include \"used.bas\"\n");
    add("used.bas", "#include \"deep.bas\"\n");
    add("deep.bas");
    auto* other = add("other.bas");
    auto* resource = add("app.rc", "");
    const auto used = [&] {
        std::set<std::string> names; // the order doesn't matter
        for (const auto* file : m_project->getUsedSources()) {
            names.insert(toUtf8(file->path.lexically_relative(rootDir())));
        }
        return names;
    };
    EXPECT_EQ(modules(), "main.bas other.bas");
    m_project->setExcluded(main, true);
    EXPECT_EQ(modules(), "other.bas used.bas");

    BuildSettings settings;
    settings.method = BuildSettings::Method::MainFile;
    m_project->setBuildSettings(settings);
    EXPECT_EQ(modules(), "main.bas"); // what is excluded doesn't matter
    EXPECT_EQ(used(), (std::set<std::string> { "deep.bas", "main.bas", "used.bas" }));
    EXPECT_EQ(m_project->getMainFileChoices(), (std::vector<const Project::Node*> { main, other }));
    EXPECT_FALSE(m_project->isUsed(*resource));
    EXPECT_FALSE(m_project->supports(other, Project::Action::ExcludeFromBuild));
    EXPECT_TRUE(m_project->supports(other, Project::Action::SetMainFile));

    // #cmdline brings in more.
    EXPECT_FALSE(m_project->mentionsCmdline());
    writeFile("main.bas", "#cmdline \"other.bas app.rc\"\n#include \"used.bas\"\n");
    EXPECT_TRUE(m_project->mentionsCmdline());
    EXPECT_TRUE(m_project->setSourceOptions({ .files = { "other.bas", "app.rc" } }));
    EXPECT_FALSE(m_project->setSourceOptions({ .files = { "other.bas", "app.rc" } }));
    EXPECT_EQ(modules(), "main.bas other.bas");
    EXPECT_TRUE(m_project->isUsed(*resource));
    settings.useCmdline = false;
    m_project->setBuildSettings(settings);
    EXPECT_EQ(modules(), "main.bas");
    EXPECT_FALSE(m_project->isUsed(*resource));

    m_project->setMainFile(other);
    EXPECT_EQ(modules(), "other.bas");
}

TEST_F(ProjectModulesTest, Makefile) {
    using Capability = ProjectBase::Capability;
    const auto can = [&](const Capability capability) { return (m_project->getCapabilities() & +capability) != 0; };
    auto* main = add("main.bas");
    BuildSettings settings;
    settings.method = BuildSettings::Method::Makefile;
    settings.type = BuildSettings::OutputType::StaticLibrary;
    m_project->setBuildSettings(settings);
    EXPECT_FALSE(m_project->supports(main, Project::Action::ExcludeFromBuild) || m_project->supports(main, Project::Action::SetMainFile));
    EXPECT_FALSE(can(Capability::CompileFile) || can(Capability::Run));
    EXPECT_FALSE(m_project->hasRunRule());
    settings.defaults.makeRun = "test"; // may run something else than a library
    m_project->setBuildSettings(settings);
    EXPECT_TRUE(can(Capability::Run) && can(Capability::Compile));
    EXPECT_TRUE(m_project->hasRunRule());
}

// --- compiling in one call --------------------------------------------------

class ProjectCompileTest : public ProjectModulesTest {
protected:
    void SetUp() override {
        ProjectModulesTest::SetUp();
        ASSERT_TRUE(m_project->saveTo(rootDir() / "my demo.fbp").has_value());
        m_project = Project::loadFrom(rootDir() / "my demo.fbp", *m_catalog, *m_config).value();
    }

    void setOutput(const BuildSettings::OutputType type, const wxString& name = {}, const wxString& folder = {}) const {
        BuildSettings settings;
        settings.type = type;
        settings.defaults.name = name;
        settings.defaults.output = folder;
        m_project->setBuildSettings(settings);
    }

    /// The path of the output, relative to the root.
    [[nodiscard]] auto output() const -> std::string {
        return toUtf8(m_project->getOutputPath(m_system).lexically_relative(rootDir()));
    }

    /// The arguments for the default template, with '/' in paths.
    [[nodiscard]] auto arguments() const -> wxString {
        const auto files = m_project->getModules();
        const auto job = CompileJob::forProject(*m_project, files, m_project->getMainFile(files), m_system);
        EXPECT_EQ(toFsPath(job.directory), rootDir());
        EXPECT_EQ(toFsPath(job.output), m_project->getOutputPath(m_system));
        auto command = job.command.build(R"("<$fbc>" "<$file>")", "fbc");
        command.Replace("\\", "/");
        return command.Mid(6); // "fbc" and a space
    }

    FbcSystem m_system { .name = "linux-x86_64", .family = FbcSystem::Family::Linux };
};

TEST_F(ProjectCompileTest, SourceSaysWhatIsMade) {
    using Method = BuildSettings::Method;
    add("main.bas");
    add("util.bas");
    add("more.bas");
    BuildSettings settings;
    settings.method = Method::OneCall;
    settings.defaults.name = "app";
    settings.defaults.output = "bin";
    m_project->setBuildSettings(settings);
    EXPECT_EQ(arguments(), "-x bin/app main.bas more.bas util.bas");
    EXPECT_TRUE(m_project->setSourceOptions({ .type = BuildSettings::OutputType::DynamicLibrary, .output = "out/lib.so", .files = { "util.bas" } }));
    EXPECT_EQ(output(), "out/lib.so");
    EXPECT_EQ(toUtf8(m_project->getRunDirectory(m_system).lexically_relative(rootDir())), "out");
    EXPECT_EQ(m_project->getOutputType(), BuildSettings::OutputType::DynamicLibrary);
    EXPECT_FALSE((m_project->getCapabilities() & +ProjectBase::Capability::Run) != 0);
    EXPECT_EQ(arguments(), "-dll -x out/lib.so main.bas more.bas"); // the source adds the other one

    settings.method = Method::MainFile;
    m_project->setBuildSettings(settings);
    EXPECT_EQ(arguments(), "-dll -x out/lib.so main.bas");
    settings.useCmdline = false;
    m_project->setBuildSettings(settings);
    EXPECT_EQ(arguments(), "-x bin/app main.bas");
    settings.useCmdline = true;
    settings.method = Method::Steps; // each module has its own there
    m_project->setBuildSettings(settings);
    EXPECT_EQ(output(), "bin/app");
}

TEST_F(ProjectCompileTest, OutputPath) {
    using Type = BuildSettings::OutputType;
    EXPECT_EQ(output(), "my demo"); // named like the project file
    setOutput(Type::Executable, "app.v2", "bin/out");
    EXPECT_EQ(output(), "bin/out/app.v2");
    setOutput(Type::StaticLibrary, "engine", "lib");
    EXPECT_EQ(output(), "lib/libengine.a");
    setOutput(Type::DynamicLibrary, "engine", "../shared");
    EXPECT_EQ(output(), "../shared/libengine.so");
}

TEST_F(ProjectCompileTest, OutputNameFollowsTheSystem) {
    using Type = BuildSettings::OutputType;
    using Family = FbcSystem::Family;
    const auto outputs = [&](const Family family) {
        m_system.family = family;
        std::string names;
        for (const auto type : { Type::Executable, Type::StaticLibrary, Type::DynamicLibrary }) {
            setOutput(type, "a");
            names += output() + " ";
        }
        return names;
    };
    EXPECT_EQ(outputs(Family::Windows), "a.exe liba.a a.dll ");
    EXPECT_EQ(outputs(Family::Linux), "a liba.a liba.so ");
    EXPECT_EQ(outputs(Family::MacOS), "a liba.a liba.dylib ");
    EXPECT_EQ(outputs(Family::Dos), "a.exe liba.a a.dxe ");
    EXPECT_EQ(outputs(Family::FreeBSD), "a liba.a liba.so ");
}

TEST_F(ProjectCompileTest, SettingsOfTheTarget) {
    add("main.bas");
    auto settings = makeNewProjectSettings();
    settings.defaults.name = "demo";
    settings.defaults.output = "bin/<$target>/<$system>";
    settings.defaults.subsystem = TargetSettings::Subsystem::Gui;
    settings.defaults.defines = { "TITLE=My app" };
    settings.defaults.flags = "-mt -exx";
    auto& release = settings.targets[1];
    release.settings.libraryPaths = { "my libs/<$system>" };
    release.settings.flagsOff = "-exx";
    release.settings.runDir = "data";
    m_project->setBuildSettings(settings);

    const auto title = R"( -d "TITLE=My app" )";
    EXPECT_EQ(arguments(), wxString("-x bin/Default/linux-x86_64/demo") + title + "-mt -exx main.bas"); // no window type there
    m_project->setOptions({ .target = settings.targets[0].id });
    EXPECT_EQ(arguments(), wxString("-x bin/Debug/linux-x86_64/demo") + title + "-mt -g -exx main.bas");
    EXPECT_EQ(m_project->getRunDirectory(m_system), m_project->getOutputPath(m_system).parent_path());

    m_project->setOptions({ .target = release.id });
    m_system = { .name = "win64", .family = FbcSystem::Family::Windows };
    EXPECT_EQ(arguments(), wxString("-x bin/Release/win64/demo.exe -s gui") + title + R"(-p "my libs/win64" -mt -O 2 main.bas)");
    EXPECT_EQ(m_project->getRunDirectory(m_system), rootDir() / "data");
}

TEST_F(ProjectCompileTest, BuildFolderIsThatOfTheTarget) {
    const auto folder = [&] { return toUtf8(m_project->getBuildFolder().lexically_relative(rootDir())); };
    auto settings = makeNewProjectSettings();
    auto& debug = settings.targets[0];
    m_project->setBuildSettings(settings);
    EXPECT_EQ(folder(), ".fbide/build/default");
    m_project->setOptions({ .target = debug.id });
    const auto expected = ".fbide/build/" + debug.id.string().utf8_string();
    EXPECT_EQ(folder(), expected);
    debug.name = "Development";
    m_project->setBuildSettings(settings);
    m_project->setOptions({ .target = debug.id, .configurations = { { debug.id, "cfg-2" } } });
    EXPECT_EQ(folder(), expected);
    // The target is gone, for example with another branch: Default, until it is there again.
    m_project->setBuildSettings({});
    EXPECT_EQ(m_project->getTarget(), nullptr);
    EXPECT_EQ(folder(), ".fbide/build/default");
    m_project->setBuildSettings(settings);
    EXPECT_EQ(folder(), expected);
}

TEST_F(ProjectCompileTest, MainFileGoesFirst) {
    add("a.bas");
    add("lib (x86)/util.bas");
    add("zz/util.bas");
    EXPECT_EQ(arguments(), R"(-x "my demo" "lib (x86)/util.bas" zz/util.bas a.bas)");
    m_project->setMainFile(add("src/start.bas"));
    setOutput(BuildSettings::OutputType::Executable, "demo", "bin");
    EXPECT_EQ(arguments(), R"(-x bin/demo src/start.bas "lib (x86)/util.bas" zz/util.bas a.bas)");
}

TEST_F(ProjectCompileTest, OutputTypes) {
    add("b.bas");
    add("main.bas");
    setOutput(BuildSettings::OutputType::StaticLibrary, "demo");
    EXPECT_EQ(arguments(), "-lib -x libdemo.a b.bas main.bas"); // has no main file
    setOutput(BuildSettings::OutputType::DynamicLibrary, "demo");
    EXPECT_TRUE(arguments().StartsWith("-dll -x "));
    EXPECT_TRUE(arguments().EndsWith(" main.bas b.bas"));
}

TEST_F(ProjectCompileTest, NameClashWithTheMainFile) {
    const auto* main = add("main.bas");
    add("a/util.bas");
    add("b/util.bas"); // only the main file has to be unique
    EXPECT_EQ(findNameClash(m_project->getModules(), *main), nullptr);
    add("b/Main.bas"); // is another name for fbc
    EXPECT_EQ(findNameClash(m_project->getModules(), *main), nullptr);
    const auto* other = add("a/main.BAS");
    EXPECT_EQ(findNameClash(m_project->getModules(), *main), other);
    EXPECT_EQ(findNameClash(m_project->getModules(), *other), main);
}

TEST_F(ProjectModulesTest, EncodingOfTheProjectIsUsed) {
    // UTF-16 with byte order mark, which fbc reads too.
    std::string text = "\xFF\xFE";
    for (const char ch : std::string_view { "#include \"a.bas\"\n" }) {
        text += { ch, '\0' };
    }
    add("main.bas", text);
    add("a.bas");
    EXPECT_EQ(modules(), "main.bas");
}
