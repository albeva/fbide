//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
#pragma once
#include "pch.hpp"
#include "workspace/Project.hpp"

namespace fbide {

/// When a file was written, in the unit of the file system library, and its size.
struct FileState final {
    std::int64_t time = 0;
    std::uint64_t size = 0;

    /// Look at `path`. All zero when there is no file.
    [[nodiscard]] static auto of(const std::filesystem::path& path) -> FileState;
    [[nodiscard]] static auto of(const std::filesystem::directory_entry& entry) -> FileState;

    [[nodiscard]] explicit operator bool() const { return time != 0; }
    auto operator==(const FileState&) const -> bool = default;
};

/// FNV-1a hash of `bytes`. Continues one that was made before when given that as `seed`.
[[nodiscard]] auto hashBytes(std::string_view bytes, std::uint64_t seed = 0xcbf29ce484222325U) -> std::uint64_t;

/// Hash of what is in the file `path`. 0 when it can't be read.
[[nodiscard]] auto hashFile(const std::filesystem::path& path) -> std::uint64_t;

/// `path` relative to `root` when it is below that, else absolute. As UTF-8, with '/'.
[[nodiscard]] auto shortName(const std::filesystem::path& path, const std::filesystem::path& root) -> std::string;

/// A source file, or one that is included, in a `BuildRecord`.
struct RecordedFile final {
    std::filesystem::path path;
    FileState state {};     ///< All zero when the file could change without that showing in the time.
    std::uint64_t hash = 0; ///< 0 when it isn't known.

    auto operator==(const RecordedFile&) const -> bool = default;
};

/// An object file in a `BuildRecord`.
struct RecordedModule final {
    std::uint64_t command = 0; ///< Hash of the command that made it.
    FileState object {};
    std::vector<std::size_t> files {}; ///< Indexes in `BuildRecord::files` of the source and all that it includes.

    auto operator==(const RecordedModule&) const -> bool = default;
};

/// The program or library in a `BuildRecord`.
struct RecordedOutput final {
    std::uint64_t command = 0;
    FileState file {};
    FileState importLibrary {}; ///< Of a dynamic library on Windows.
    /// For each library, and folder with libraries, what `planBuild` found there. 0 when that isn't certain.
    std::map<wxString, std::uint64_t> libraries {};

    auto operator==(const RecordedOutput&) const -> bool = default;
};

/**
 * What the last builds of a project have made, and from what: the file `record.txt`
 * in its build folder. `planBuild` compares it with what is there now.
 *
 * Whatever is in here was completed. `planBuild` removes what has to be made again,
 * and `finishCompile` and `finishLink` add it when it is done. All modules were
 * compiled with the content of `files` as it is described here.
 */
struct BuildRecord final {
    /// Name of the file in the build folder.
    static constexpr auto kFileName = "record.txt";

    FileState compiler {};
    std::vector<RecordedFile> files {};
    std::map<Project::Node::Id, RecordedModule> modules {};
    std::optional<RecordedOutput> output {};

    auto operator==(const BuildRecord&) const -> bool = default;

    /// Read `path`. Empty when anything in it is not as `save` writes it.
    [[nodiscard]] static auto load(const std::filesystem::path& path, const std::filesystem::path& root) -> BuildRecord;

    /// Replace the file `path`. Files that no module uses are left out, except new ones that
    /// changed during the build. Those below the project folder `root` are stored relative
    /// to it. False when it can't be written.
    [[nodiscard]] auto save(const std::filesystem::path& path, const std::filesystem::path& root) const -> bool;
};

} // namespace fbide
