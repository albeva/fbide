//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
#pragma once
#include "pch.hpp"
#include "BuildSettings.hpp"
#include "ProjectBase.hpp"
#include "ProjectFile.hpp"
#include "ProjectOptions.hpp"
#include "SourceOptions.hpp"
#include "utils/Identifier.hpp"
#include "utils/PathConversions.hpp"

namespace fbide {
class Document;
class CompilerConfigCatalog;
class ConfigManager;
struct ProjectDependencies;
class ProjectSession;
struct ResolvedCompilerConfig;

/**
 * A persistent, user-created on-disk project: a folder tree rooted at a
 * real directory, holding source files and subfolders the IDE builds and
 * runs. Survives type changes of its members.
 *
 * Every node is backed by the filesystem — folders are real directories,
 * files are real files (there are no "virtual" folders). Nodes live in a
 * flat arena: `m_nodes` owns each `Node` via `unique_ptr` keyed by
 * `Node::Id`; every intra-tree reference (`parent`, `children`, `m_root`,
 * the `m_pathMap` index, the back-link in `Document::Source`) is a raw
 * `Node*`, valid for the node's lifetime.
 *
 * This is the **view-model** for `ProjectTreeView`: it owns all tree
 * mutation plus the rules (under-root, name clashes, sort order, which
 * context actions apply). It performs filesystem side-effects (create dir /
 * file, rename, move) but never touches wxWidgets UI — the view
 * drives the dialogs and renders the results.
 *
 * It is built as a whole: there is one artefact and one compiler configuration
 * for all of its files. `CompilerManager` runs the build.
 */
class Project final : public ProjectBase {
public:
    /// Bind to the shared compiler-configuration catalog, name the project,
    /// and anchor the tree at `rootDir` (the directory that contains the
    /// `.fbp` file). The root node is created immediately, bound to that
    /// directory.
    Project(CompilerConfigCatalog& catalog, ConfigManager& config, wxString name, std::filesystem::path rootDir);

    /// Out-of-line so the node-owned `unique_ptr<Document>`s see the full
    /// `Document` definition when the tree tears down.
    ~Project() override;

    /// The project's display name — shown in the title bar and as the tree root
    /// label, independent of the root directory's own name. Defaults to the
    /// `.fbp` file's stem.
    [[nodiscard]] auto getName() const -> const wxString& override { return m_name; }

    /// Set the project's display name (display only; no filesystem effect).
    void setName(wxString name);

    /// The `.fbp` this project was loaded from and saves itself to; empty for a
    /// project not loaded from disk.
    [[nodiscard]] auto getProjectFile() const -> const std::filesystem::path& { return m_projectFile; }

    /// Per-project session sidecar, which `loadFrom` creates and loads. Null for a
    /// project not loaded from disk, and for one that the open project uses.
    [[nodiscard]] auto session() const -> ProjectSession* { return m_session.get(); }

    /// Where the session is stored, as written in the `.fbp`: a path relative to
    /// the project root.
    [[nodiscard]] auto getSessionFile() const -> const wxString& { return m_sessionFile; }
    /// Absolute path of the session file.
    [[nodiscard]] auto getSessionPath() const -> std::filesystem::path;
    /// Set the session file while loading or creating a project. False when `file`
    /// is not a relative path to something inside the project root, has
    /// characters that the `.fbp` can't store, or is the name of the options file.
    [[nodiscard]] auto setSessionFile(const wxString& file) -> bool;

    /// The folder for everything that this project keeps per user: the one with
    /// the session file.
    [[nodiscard]] auto getStateFolder() const -> std::filesystem::path { return getSessionPath().parent_path(); }

    /// What the user chose for this project on this computer.
    [[nodiscard]] auto getOptions() const -> const ProjectOptions& { return m_options; }
    /// Read them from `options.ini`. Happens by itself when the project is opened.
    void loadOptions();
    /// Change the options, and write them to `options.ini` when they differ. This
    /// is no change to the project, so the listener isn't called.
    void setOptions(ProjectOptions options);
    /// Build `target` instead of the one that the user chose, without storing that.
    void useTarget(BuildTarget::Id target);

    /// Call `listener` after each change to the project itself: its name, or the
    /// files and folders in the tree. Replaces the previous listener.
    void onChange(std::function<void()> listener) { m_listener = std::move(listener); }

    /// Failure modes for the disk-touching tree operations. `Clash` /
    /// `OutOfTree` are recoverable (caller picks a new name / path or offers
    /// to add the existing item); `IoError` / `InvalidName` are usually fatal
    /// for the attempted op.
    enum class Error : std::uint8_t {
        Clash,         ///< Target path / name already exists on disk.
        IoError,       ///< Filesystem operation failed.
        InvalidName,   ///< Name is empty or contains a path separator.
        OutOfTree,     ///< Target path lives outside the project root.
        ChangedOnDisk, ///< Another program changed the project file.
        Missing,       ///< The project file of a used project is gone.
    };

    /// Context-menu actions. `Project` decides which apply to a node (`supports`);
    /// `ProjectTreeView` renders the labels and runs the matching handler.
    enum class Action : std::uint8_t {
        AddFolder,
        AddSourceFile,
        AddHeaderFile,
        AddExisting,
        Rename, // for the root: the project's display name
        Remove,
        SetMainFile,      // on or off, see `setMainFile`
        ExcludeFromBuild, // on or off, see `setExcluded`
        AddNewProject,    // root-only: create a project that this one uses
        Settings,         // root-only: open the project settings dialog
    };

    /// One entry in the project tree — a file or a folder, always backed by a
    /// real filesystem path. Owned by `Project::m_nodes`.
    class Node final {
    public:
        /// Opaque strong-typed handle; a random value rendered as a short
        /// base-62 string so it round-trips through serialisation without
        /// colliding across files. Internal references prefer the direct `Node*`.
        using Id = IdentifierBase<Node, IdKind::Random>;

        /// Ordering applied to a folder's children. `Name` (the default and
        /// currently only option) groups folders before files, then sorts
        /// each group case-insensitively by name. The enum is the extension
        /// point for future orderings.
        enum class SortOrder : std::uint8_t {
            Name,
        };

        /// A file node. Owns its `Document` (created editor-less when the node
        /// is added; the editor is created lazily when the file is opened).
        struct File final {
            std::unique_ptr<Document> doc;
        };

        /// A folder node — a real directory. Children are non-owning pointers
        /// into `Project::m_nodes`, kept ordered per `sort`.
        struct Folder final {
            SortOrder sort = SortOrder::Name;
            std::vector<Node*> children;
        };

        using Entry = std::variant<File, Folder>;

        [[nodiscard]] auto isFolder() const -> bool { return std::holds_alternative<Folder>(entry); }
        [[nodiscard]] auto getFolder() -> Folder* { return std::get_if<Folder>(&entry); }
        [[nodiscard]] auto getFolder() const -> const Folder* { return std::get_if<Folder>(&entry); }
        [[nodiscard]] auto isFile() const -> bool { return std::holds_alternative<File>(entry); }
        [[nodiscard]] auto getFile() -> File* { return std::get_if<File>(&entry); }
        [[nodiscard]] auto getFile() const -> const File* { return std::get_if<File>(&entry); }

        /// The document owned by this file node, or null for a folder.
        [[nodiscard]] auto document() const -> Document* {
            const auto* file = getFile();
            return file != nullptr ? file->doc.get() : nullptr;
        }

        /// Display name — the final path component (folder or file name).
        [[nodiscard]] auto name() const -> wxString { return toWxString(path.filename()); }

        Id id;                      ///< Stable identity (matches the `m_nodes` key).
        Node* parent = nullptr;     ///< Parent folder, or null for the root.
        std::filesystem::path path; ///< Real on-disk location (non-empty for project nodes).
        Entry entry;                ///< File or Folder payload.
        bool excluded = false;      ///< Not built, with everything in it. See `Project::isExcluded`.
    };

    // --- Tree management ---------------------------------------------------

    /// Whether `name` can name a file or folder: a single path component.
    [[nodiscard]] static auto isValidName(const wxString& name) -> bool;

    /// Create a new subfolder `name` under `parent` (null → root): makes the
    /// real directory and adds the node. `Error::Clash` if the directory
    /// already exists (the caller may `addExisting` it instead).
    auto addFolder(Node* parent, const wxString& name) -> std::expected<Node*, Error>;

    /// Create a new empty file `name` under `parent` (null → root): writes an
    /// empty file to disk and adds the node. `name` carries the extension
    /// (the view appends `.bas` / `.bi`). `Error::Clash` if it already exists.
    auto addFile(Node* parent, const wxString& name) -> std::expected<Node*, Error>;

    /// Add an existing on-disk file or folder. `path` must live under the
    /// project root (else `Error::OutOfTree`); missing intermediate folder
    /// nodes between root and `path` are created automatically. A folder is
    /// added as a single node — its contents are not pulled in. Returns the
    /// (possibly pre-existing) leaf node.
    auto addExisting(const std::filesystem::path& path) -> std::expected<Node*, Error>;

    /// Add several existing files or folders as one change. Returns the last
    /// node added (null when there is none) and whether any path was refused.
    struct AddResult final {
        Node* last = nullptr;
        bool refused = false;
    };
    auto addExisting(const std::vector<std::filesystem::path>& paths) -> AddResult;

    /// Remove `node` (and its subtree) from the project; what is on disk stays.
    /// Preconditions (asserted): not the root; no open document bound in the
    /// subtree (caller closes tabs first).
    void removeNode(Node* node);

    /// The number of files on disk in the folder `node` and its subfolders that
    /// are not in the project. Deleting the folder deletes them too.
    [[nodiscard]] auto countOtherFiles(const Node* node) const -> std::size_t;

    /// The path of `node` as the `.fbp` would have it: relative to the root, with '/'.
    [[nodiscard]] auto getRelativePath(const Node& node) const -> wxString;

    /// The files and folders in the tree that are not on disk. Everything in a
    /// missing folder is missing too. Looks at the disk, so don't call it often.
    [[nodiscard]] auto findMissing() const -> std::unordered_set<Node::Id>;

    /// Reparent `node` under `newParent` (a folder): renames the artifact on
    /// disk and rewrites descendant paths. `Error::Clash` if the destination
    /// already holds something with that name. Destination stays name-sorted.
    auto moveNode(Node* node, Node* newParent) -> std::expected<void, Error>;

    /// Rename `node` in place (file or folder) on disk and in the tree.
    /// `newName` is the new basename — non-empty, no path separator. It may
    /// differ from the current name in case only.
    auto renameNode(Node* node, const wxString& newName) -> std::expected<void, Error>;

    /// The file or folder `from` was just renamed or moved to `to` on disk, not by this
    /// project. Follow it when it is the project file, a folder that the project is in, or
    /// a member that can stay one, and when a project that this one uses is there.
    void followRename(const std::filesystem::path& from, const std::filesystem::path& to);

    /// The file or folder `path` was just deleted from disk. Remove the projects that were
    /// there from the ones that this one uses. A member is removed with `removeNode`.
    void followDeletion(const std::filesystem::path& path);

    /// Resolve an ID back to a live node, or null.
    [[nodiscard]] auto findNode(Node::Id id) -> Node*;
    /// Const overload of `findNode`.
    [[nodiscard]] auto findNode(Node::Id id) const -> const Node*;

    /// Resolve an on-disk path to its node, or null if the path is not part
    /// of the project. Case doesn't count where file names ignore it.
    [[nodiscard]] auto findByPath(const std::filesystem::path& path) -> Node*;
    /// Const overload of `findByPath`.
    [[nodiscard]] auto findByPath(const std::filesystem::path& path) const -> const Node*;

    /// Point a file node at `newPath` after its document was saved there (Save
    /// As). The node moves to the folder that holds the file now. It replaces a
    /// node that had this path before, whose document must not be open.
    /// `Error::OutOfTree` when `newPath` is not under the project root. `Error::Clash`
    /// when the document of the other node is open, which would destroy it with its tab.
    auto setFilePath(Node* file, const std::filesystem::path& newPath) -> std::expected<void, Error>;

    /// Make `doc` the document of `file`, replacing the editor-less one the
    /// project created for it. Used when a file that joins the project is
    /// already open: its tab, unsaved edits and undo history carry over. The
    /// project's explicit type override, if any, is applied to `doc`.
    void adoptDocument(Node* file, std::unique_ptr<Document> doc);

    /// Give away the document of `file`, for example because another project has the file
    /// too. The project gets a new one without an editor, with the options that were saved last.
    [[nodiscard]] auto releaseDocument(Node* file) -> std::unique_ptr<Document>;

    /// Root folder of the project tree (the on-disk anchor directory).
    [[nodiscard]] auto getRoot() -> Node* { return m_root; }
    /// Const overload of `getRoot`.
    [[nodiscard]] auto getRoot() const -> const Node* { return m_root; }

    // --- Build settings ----------------------------------------------------

    /// The `[build]` and `[dependencies]` sections of the `.fbp`.
    [[nodiscard]] auto getBuildSettings() const -> const BuildSettings& { return m_buildSettings; }
    /// Replace the settings; no change when they are the same. The dependencies are always
    /// in the order of their paths, whatever order they are given in.
    void setBuildSettings(BuildSettings settings);

    /// The `.fbp` of a project that this one uses, without links in its path. One on the
    /// network isn't looked up, as that would block FBIde when it can't be reached.
    [[nodiscard]] auto getFileOf(const BuildDependency& dependency) const -> std::filesystem::path;

    /// The file that the user chose as main file, or null. Forgotten when it is
    /// removed from the project.
    [[nodiscard]] auto getChosenMainFile() const -> const Node* { return m_mainFile; }
    /// Choose the main file, or null to have it found.
    void setMainFile(const Node* file);

    /// The one of `modules`, which `getModules` has returned just now, where the
    /// program starts: the chosen one, else the only one, else `main.bas` in the
    /// project root. Null when there is none, and unless `usesMainFile`.
    [[nodiscard]] auto getMainFile(const std::vector<const Node*>& modules) const -> const Node*;
    /// The main file with these `settings` when the user chooses none. Null unless `usesMainFile`,
    /// and when the user would be asked.
    [[nodiscard]] auto findMainFile(const BuildSettings& settings) const -> const Node*;
    /// Whether it matters for a build with `settings` which file is the main one. Not for a static
    /// library, except when fbc gets no other file, and not for make.
    [[nodiscard]] static auto usesMainFile(const BuildSettings& settings) -> bool;

    /// Whether the user excluded `node`, or a folder that it is in, from the build.
    [[nodiscard]] auto isExcluded(const Node* node) const -> bool;
    /// Exclude `node`, which is not the root, from the build or include it again.
    void setExcluded(Node* node, bool excluded);
    /// Whether a build with `settings` cares. It doesn't when FBIde gives fbc no other file than the main
    /// one, and with make.
    [[nodiscard]] static auto canExclude(const BuildSettings& settings) -> bool;

    /// Whether `node` is a file that can be compiled: a `.bas`, in any case.
    [[nodiscard]] static auto isSource(const Node& node) -> bool;

    /// Whether `node` is a resource script. Its resources, such as an icon, become a part of a
    /// program for Windows.
    [[nodiscard]] static auto isResource(const Node& node) -> bool;

    /// The resource scripts that are not excluded, in the order of the tree.
    [[nodiscard]] auto getResources() const -> std::vector<const Node*>;

    /// The `.bas` files to compile, in the order of the tree: those that are not
    /// excluded, and that no other file of the project includes. The chosen main
    /// file is always one. When fbc only gets the main file: that one, if it is known,
    /// and those that `#cmdline` in it adds. Reads files that changed on disk since
    /// the last call, and looks at the time stamp of the others.
    [[nodiscard]] auto getModules() const -> std::vector<const Node*>;

    /// The files that the user can choose the main file from: what `getModules` would return
    /// if FBIde compiled the project itself.
    [[nodiscard]] auto getMainFileChoices() const -> std::vector<const Node*> { return getSourceFiles().candidates; }

    /// The files with code that a build uses, some maybe twice. These are the modules. When fbc only gets the
    /// main file also those that they include, as FBIde has chosen none of them. With make all, as only that knows.
    [[nodiscard]] auto getUsedSources() const -> std::vector<const Node*> { return getSourceFiles().used; }

    /// Whether a build uses `node`, which is no `.bas` file. Only folders and resource scripts can be left out.
    [[nodiscard]] auto isUsed(const Node& node) const -> bool;

    // --- Options in the source ---------------------------------------------

    /// Whether a file of the project may have a `#cmdline`, so fbc should be asked. Reads files
    /// like `getModules`.
    [[nodiscard]] auto mentionsCmdline() const -> bool;

    /// What the `#cmdline` directives of the main file say, as far as FBIde has asked fbc. Null when
    /// they don't count, see `BuildSettings::useCmdline`.
    [[nodiscard]] auto getSourceOptions() const -> const SourceOptions* { return getSourceOptions(m_buildSettings); }
    /// The same if the project had these `settings`.
    [[nodiscard]] auto getSourceOptions(const BuildSettings& settings) const -> const SourceOptions*;
    /// The same, whether they count or not.
    [[nodiscard]] auto getKnownSourceOptions() const -> const SourceOptions& { return m_sourceOptions; }

    /// Store the answer of fbc. Returns whether it is another one than before. They are not a part of the
    /// project, but follow from its files, like the modules. So this isn't a change to it.
    auto setSourceOptions(SourceOptions options) const -> bool;

    /// Whether `#cmdline` adds the file `node` to the build.
    [[nodiscard]] auto isAddedBySource(const Node& node) const -> bool;

    /// What a build makes: what the main file says, or else the settings.
    [[nodiscard]] auto getOutputType() const -> BuildSettings::OutputType;

    /// Whether the settings of the chosen target have a rule for make that runs the program.
    [[nodiscard]] auto hasRunRule() const -> bool;

    /// The name of the output when the settings have none.
    [[nodiscard]] auto defaultOutputName() const -> wxString;

    /// The target that the user chose to build, or the first one.
    [[nodiscard]] auto getTarget() const -> const BuildTarget& { return m_buildSettings.getTarget(m_options.target); }

    /// What a build of the chosen target uses for `system`, see `resolveSettings`. The
    /// output is named like the `.fbp` when it has no name. After its own include folders and
    /// defines come the public ones of the libraries that it uses, also through other libraries.
    ///
    /// `isLookup` is for searching files without the user building something. It leaves out the include
    /// folders that have an `isNetworkPath`.
    [[nodiscard]] auto getTargetSettings(const FbcSystem& system, bool isLookup = false) const -> TargetSettings;

    /// The file that such a build makes. Absolute; its folder may not exist yet. With make, it is only known
    /// from the settings.
    [[nodiscard]] auto getOutputPath(const FbcSystem& system) const -> std::filesystem::path;

    /// The import library that such a build makes next to a dynamic library for Windows. Else empty.
    [[nodiscard]] auto getImportLibraryPath(const FbcSystem& system) const -> std::filesystem::path;

    /// The folder for the objects and the record of builds of the chosen target. May
    /// not exist yet.
    [[nodiscard]] auto getBuildFolder() const -> std::filesystem::path;

    /// The folder to run the program in: the chosen one, else that of the program.
    [[nodiscard]] auto getRunDirectory(const FbcSystem& system) const -> std::filesystem::path;

    /// Load the projects that this one uses again. Happens by itself when it is opened, and when
    /// its settings, target or compiler configuration change. One that can't be loaded gives nothing.
    void loadDependencies();
    /// The same, unless none of their files has changed.
    void refreshDependencies();
    /// All projects that this one needs, for the chosen target. Null for one that is loaded as such
    /// itself. Stays as it is, `loadDependencies` makes another one.
    [[nodiscard]] auto getDependencies() const -> const std::shared_ptr<const ProjectDependencies>& { return m_dependencies; }

    /// What the program or dynamic library of this project needs from others. A static library
    /// needs nothing, as who uses it links these.
    struct UsedLibraries final {
        std::vector<std::filesystem::path> linked {};  ///< Files to link, each before those that it uses.
        std::vector<std::filesystem::path> folders {}; ///< Where to search for what the static ones name as *Libraries*.
        std::vector<std::filesystem::path> dynamic {}; ///< The files that have to be next to the output.
    };
    [[nodiscard]] auto getUsedLibraries(const FbcSystem& system) const -> UsedLibraries;

    /// Everything but the files that decides what a build makes.
    struct BuildInputs final {
        BuildSettings settings {}; ///< With the chosen target only, as `getResolvedSettings` returns it.
        BuildTarget::Id target {};
        Node::Id mainFile {}; ///< The one that the user chose, if any.
        std::filesystem::path compiler {};
        wxString compileCommand {};
        std::vector<BuildSettings> used {}; ///< `settings` of all projects that this one needs.

        auto operator==(const BuildInputs&) const -> bool = default;
    };
    [[nodiscard]] auto getBuildInputs() const -> BuildInputs;

    /// Whether `action` applies to `node`.
    [[nodiscard]] auto supports(const Node* node, Action action) const -> bool;

    // --- Persistence -------------------------------------------------------

    /// Write the project to `projectFile` (the `.fbp`), overwriting it
    /// wholesale — see `ProjectFile` for the layout. Per-user session state is
    /// not touched. `Error::IoError` if the file cannot be written.
    [[nodiscard]] auto saveTo(const std::filesystem::path& projectFile) const -> std::expected<void, Error>;

    /// What `save` does when another program changed the project file.
    enum class SaveMode : std::uint8_t {
        KeepOther, ///< Leave the file alone and fail with `Error::ChangedOnDisk`.
        Overwrite, ///< Replace what the other program wrote.
    };

    /// Write the backing `.fbp`; no-op when the project has no backing file, or
    /// when nothing in it changed since it was loaded or saved. Each change to
    /// the project calls this. What changes on a document instead — see
    /// `fileOptionsChanged` — is saved through
    /// `WorkspaceManager::persistProjectFile`. After a failure the next call
    /// tries again; `WorkspaceManager` tells the user. The file of a used project is
    /// never created again when it is gone (`Error::Missing`).
    auto save(SaveMode mode = SaveMode::KeepOther) -> std::expected<void, Error>;

    /// A document of the project changed what the `.fbp` stores for it: encoding,
    /// line endings or type override. The next `save` writes it.
    void fileOptionsChanged() {
        m_unsaved = true;
        m_sources.reset(); // the type decides whether a file is searched for includes
    }

    /// Read a project from a `.fbp`, without anything that is kept per user: it has no
    /// session, and doesn't know its `options.ini`. For one that the open project uses.
    /// Subsequent mutations auto-save back to this file.
    [[nodiscard]] static auto read(
        const std::filesystem::path& projectFile, CompilerConfigCatalog& catalog, ConfigManager& config
    ) -> std::expected<std::unique_ptr<Project>, ProjectFile::Error>;

    /// Construct a project from a `.fbp`, rebuilding the tree with its stored
    /// node ids, anchored at `projectFile.parent_path()`. Subsequent mutations
    /// auto-save back to this file.
    [[nodiscard]] static auto loadFrom(
        const std::filesystem::path& projectFile, CompilerConfigCatalog& catalog, ConfigManager& config
    ) -> std::expected<std::unique_ptr<Project>, ProjectFile::Error>;

    // --- ProjectBase interface --------------------------------------------

    /// True when `candidate` sits under the project root (empty candidate
    /// short-circuits to true). Lexical comparison only, by `spellingKey`.
    [[nodiscard]] auto isUnderRoot(const std::filesystem::path& candidate) const -> bool override;

    /// Every document in the tree (one per file node).
    [[nodiscard]] auto getDocuments() const -> std::vector<Document*> override;

    /// What was built last since the project was opened. Empty when a build would
    /// make something else now, because the settings, the target or the compiler
    /// configuration changed.
    [[nodiscard]] auto getArtefact(const Document* doc) const -> std::filesystem::path override;
    void setArtefact(const Document* doc, const std::filesystem::path& path) override;

    /// The one that the user chose for the chosen target.
    [[nodiscard]] auto getConfigurationSlug(const Document* doc) const -> std::optional<wxString> override;

    /// The parameters are one of the project's options too.
    [[nodiscard]] auto getParameters() const -> const wxString& override { return m_options.parameters; }
    void setParameters(wxString parameters) override;

    /// Everything but Quick Run, which runs a copy of one file. A library can only
    /// be compiled. Doesn't check whether there is something to compile, as that
    /// takes too long for being asked all the time.
    [[nodiscard]] auto getCapabilities() const -> std::uint8_t override;

private:
    /// Attaches nodes under their stored ids while loading.
    friend class ProjectFileReader;
    /// Loads projects for a build, and chooses their options without storing them.
    friend struct ProjectDependencies;

    /// What the chosen target has, without what comes from other projects.
    [[nodiscard]] auto getOwnSettings(const wxString& system) const -> TargetSettings;

    /// `getBuildInputs().settings`.
    [[nodiscard]] auto getResolvedSettings() const -> BuildSettings;

    /// The libraries that this project uses, directly or through other ones, each before those that
    /// it uses. Without `throughDynamic`, those that only a dynamic library uses are left out.
    [[nodiscard]] auto findLibraries(bool throughDynamic) const -> std::vector<const Project*>;
    void addLibraries(bool throughDynamic, std::vector<const Project*>& found) const;

    /// The public include folders of the libraries that this project uses, for a compiler that
    /// runs in the root of this project.
    [[nodiscard]] auto getUsedIncludes(const wxString& system, bool isLookup) const -> std::vector<wxString>;

    /// Create the root node bound to `rootDir`.
    void createRoot(std::filesystem::path rootDir);

    /// Create an editor-less `Document` for `path` (type from the extension,
    /// no event sink yet — `DocumentManager` sets the sink when it opens it).
    [[nodiscard]] auto makeDocument(const std::filesystem::path& path) const -> std::unique_ptr<Document>;

    /// Mint a node id that is unique within this project: a random id, re-rolled
    /// on the (astronomically rare) clash with an existing node.
    [[nodiscard]] auto makeNodeId() const -> Node::Id;

    /// Allocate a node under `parent`, register it in the arena + path index,
    /// and add it to the parent's children.
    auto attachNode(Node* parent, std::filesystem::path path, Node::Entry entry) -> Node*;
    /// Overload that adopts an explicit `id` — used when loading a `.fbp` so
    /// node ids round-trip. No filesystem side-effects.
    auto attachNode(Node* parent, Node::Id id, std::filesystem::path path, Node::Entry entry) -> Node*;

    /// Find-or-create the folder node for directory `dir` (must exist on disk
    /// under the root), creating intermediate folder nodes as needed.
    auto ensureFolderChain(const std::filesystem::path& dir) -> std::expected<Node*, Error>;

    /// Set the path of `node` and everything below it, and re-key the index.
    void setNodePath(Node* node, const std::filesystem::path& newPath);

    /// Whether something else than `self` has `path`, on disk or in the project.
    [[nodiscard]] auto isTaken(const std::filesystem::path& path, const Node* self = nullptr) const -> bool;

    /// The chosen main file, unless it has no use, see `usesMainFile`, or is no `.bas` file any more.
    [[nodiscard]] auto usableMainFile() const -> const Node*;

    /// The files with code.
    struct SourceFiles final {
        std::vector<const Node*> candidates; ///< See `getMainFileChoices`.
        std::vector<const Node*> modules;    ///< See `getModules`.
        std::vector<const Node*> used;       ///< See `getUsedSources`.
    };
    [[nodiscard]] auto getSourceFiles() const -> const SourceFiles&;

    /// Read `file` when it changed on disk since the last time. Returns whether it includes other files
    /// than before.
    auto updateScan(const Node& file) const -> bool;

    /// For each file the ones that it includes, and the ones that include it.
    struct Links final {
        std::unordered_map<const Node*, std::vector<const Node*>> includes;
        std::unordered_map<const Node*, std::vector<const Node*>> includedBy;
    };
    /// Those of `files`, which are all that may hold code.
    [[nodiscard]] auto findLinks(const std::vector<const Node*>& files) const -> Links;

    /// Those of `files` that are modules when `main` is the chosen main file, or null.
    [[nodiscard]] auto findModules(const std::vector<const Node*>& files, const Links& links, const Node* main) const -> std::vector<const Node*>;

    /// The file of the project that `target` in an `#include` means, or null.
    /// `folders` are the ones to search, in order.
    [[nodiscard]] auto resolveInclude(const wxString& target, const std::vector<std::filesystem::path>& folders) const -> const Node*;

    /// Give `node` a new path and parent folder; both may stay as they were.
    void relocate(Node* node, Node* newParent, const std::filesystem::path& newPath);

    /// Add `path` to the tree without reporting the change.
    auto attachExisting(const std::filesystem::path& existing) -> std::expected<Node*, Error>;

    /// Put `child` among the children of `folder`, where the folder's `SortOrder`
    /// wants it. The children are always in order, so this is cheap.
    static void insertChild(Node* folder, Node* child);

    /// Take `node` out of its parent folder and tear it down with its subtree.
    void detachNode(Node* node);

    /// Tear down `node` and its subtree (clear path-index entries, erase from
    /// the arena). Caller first unlinks `node` from its parent.
    void destroySubtree(Node* node);

    /// Save, and tell the listener. Called after every successful mutation, so
    /// the `.fbp` always mirrors the model.
    void changed();

    /// What was found in a file, and which state of it that was.
    struct SourceScan final {
        std::filesystem::file_time_type time {};
        std::uintmax_t size = 0;
        std::vector<wxString> includes {}; ///< The targets of the `#include`s.
        bool hasCmdline = false;           ///< See `mentionsCmdline`.
    };

    ConfigManager& m_config;                                   ///< Source of document encoding/EOL/type defaults.
    wxString m_name;                                           ///< Project display name (title bar + tree root label).
    std::filesystem::path m_projectFile;                       ///< `.fbp` path for auto-save (empty = not persisted).
    wxString m_savedText;                                      ///< What `m_projectFile` holds, in the form we write.
    wxString m_fileText;                                       ///< What `m_projectFile` holds, as it was read or written last.
    bool m_unsaved = false;                                    ///< Something that `m_projectFile` stores may have changed.
    wxString m_sessionFile = ".fbide/session.ini";             ///< Session file, relative to the root.
    std::unique_ptr<ProjectSession> m_session;                 ///< Session sidecar (null until loaded from disk).
    ProjectOptions m_options;                                  ///< What `options.ini` holds.
    BuildSettings m_buildSettings;                             ///< How to build, without the main file.
    const Node* m_mainFile = nullptr;                          ///< Main file that the user chose, or null.
    std::shared_ptr<const ProjectDependencies> m_dependencies; ///< Shared with a build that runs, which goes on with the old ones.
    std::vector<const Project*> m_used;                        ///< Those of `m_dependencies`, or of the project that needs this one, that are used directly.
    std::filesystem::path m_artefact;                          ///< What was built last; empty when nothing was.
    BuildInputs m_artefactInputs;                              ///< What `m_artefact` was built with.
    std::function<void()> m_listener;                          ///< Told about changes, see `onChange`.
    /// Owning node arena. The ids are keys in the `.fbp`, which ignores their case.
    std::unordered_map<Node::Id, std::unique_ptr<Node>, HashIgnoringCase, EqualIgnoringCase> m_nodes;
    std::unordered_map<wxString, Node*> m_pathMap;            ///< `spellingKey` of the path → node index (all nodes).
    Node* m_root = nullptr;                                   ///< Tree root (real anchor directory).
    mutable std::unordered_map<Node::Id, SourceScan> m_scans; ///< See `updateScan`.
    mutable std::optional<SourceFiles> m_sources;             ///< Result of `getSourceFiles`, until something changes.
    mutable SourceOptions m_sourceOptions;                    ///< See `setSourceOptions`.
};

} // namespace fbide
