//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
#include <cerrno>
#include <fstream>
#include "script/Environment.hpp"
#include "script/Paths.hpp"
#include "script/Token.hpp"
#include "script/library/Dates.hpp"
#include "script/library/DirSearch.hpp"
#include "script/library/FileStatements.hpp"
#include "script/library/FolderGuard.hpp"
#include "script/library/Glob.hpp"
#include "script/library/Library.hpp"
#include "script/library/System.hpp"
using namespace fbide::script;
namespace fs = std::filesystem;

namespace {

/// FreeBASIC's codes for failures.
constexpr std::int64_t kFileNotFound = 2;
constexpr std::int64_t kFailed = -1;

auto statusOf(const std::error_code& error, const std::string& action, const std::int64_t code = 1) -> Status {
    return error ? failure(action, describe(error), code) : Status {};
}

/// How FreeBASIC's functions from the time before `Boolean` answer.
auto toFlag(const bool value) -> std::int64_t {
    return value ? -1 : 0;
}

/// Path of a folder, which can end with `/` in a script.
auto resolveFolder(const Call& call, const std::string& text) -> fs::path {
    auto path = call.resolve(text);
    return path.has_filename() || !path.has_relative_path() ? path : path.parent_path();
}

// ---------------------------------------------------------------------------
// Files
// ---------------------------------------------------------------------------

auto copyFile(const Call& call, const std::string& source, const std::string& target) -> Status {
    const auto action = "copy " + quote(source) + " to " + quote(target);
    const auto from = call.resolve(source);
    const auto to = call.resolve(target);
    if (isFolder(from)) {
        return failure(action, quote(source) + " is a folder");
    }
    if (isFolder(to)) {
        return failure(action, quote(target) + " is a folder");
    }
    std::error_code error;
    fs::copy_file(from, to, fs::copy_options::overwrite_existing, error);
    return statusOf(error, action);
}

auto copyIfChanged(const Call& call, const std::string& source, const std::string& target) -> Status {
    const auto from = call.resolve(source);
    const auto to = call.resolve(target);
    // Any error here means that the copy is needed, or that it fails with the reason.
    std::error_code error;
    const auto check = [&](const auto& compare) { return compare() && !error; };
    if (check([&] { return fs::is_regular_file(from, error) && !error && fs::is_regular_file(to, error); })
        && check([&] { return fs::file_size(from, error) == fs::file_size(to, error); })
        && check([&] {
               const auto time = fs::last_write_time(from, error);
               return !error && fs::last_write_time(to, error) >= time;
           })) {
        return {};
    }
    return copyFile(call, source, target);
}

auto renamePath(const Call& call, const std::string& source, const std::string& target) -> Status {
    const auto action = "rename " + quote(source) + " to " + quote(target);
    const auto from = resolveFolder(call, source);
    const auto to = resolveFolder(call, target);
    std::error_code error;
    // Not where only the case changes, and the file system ignores that.
    const auto isSame = toLower(fromPath(from)) == toLower(fromPath(to)) && fs::equivalent(from, to, error);
    if (pathExists(to) && !isSame) {
        return failure(action, quote(target) + " already exists", kFailed);
    }
    error.clear();
    fs::rename(from, to, error);
    return statusOf(error, action, kFailed);
}

auto deleteFile(const Call& call, const std::string& path) -> Status {
    const auto action = "delete " + quote(path);
    const auto file = call.resolve(path);
    if (isFolder(file)) {
        return failure(action, "it is a folder", kFileNotFound);
    }
    std::error_code error;
    if (!fs::remove(file, error) && !error) {
        error = std::make_error_code(std::errc::no_such_file_or_directory);
    }
    return statusOf(error, action, kFileNotFound);
}

auto fileLength(Call& call, const std::string& path) -> std::int64_t {
    std::error_code error;
    const auto size = fs::file_size(call.resolve(path), error);
    call.lastError().number = error ? 1 : 0;
    return error ? 0 : static_cast<std::int64_t>(size);
}

/// Serial of the time when a file was changed, or 0.
auto fileDateTime(const Call& call, const std::string& path) -> double {
    const auto time = lastChange(resolveFolder(call, path));
    return time ? toDateSerial(localTime(*time)) : 0;
}

auto readText(const Call& call, const std::string& path) -> std::expected<std::string, std::string> {
    const auto fail = [&](const std::string& reason) { return std::unexpected("Can't read " + quote(path) + ": " + reason); };
    const auto file = call.resolve(path);
    if (isFolder(file)) {
        return fail("it is a folder");
    }
    errno = 0;
    std::ifstream stream { file, std::ios::binary };
    if (!stream) {
        return fail(streamError());
    }
    std::string text;
    std::vector<char> buffer(std::size_t { 64 } * 1024);
    while (stream) {
        stream.read(buffer.data(), static_cast<std::streamsize>(buffer.size()));
        const auto count = static_cast<std::size_t>(stream.gcount());
        call.reserve(text.size() + count);
        text.append(buffer.data(), count);
    }
    if (stream.bad()) {
        return fail(streamError());
    }
    return text;
}

auto writeText(const Call& call, const std::string& path, const std::string& text, const std::ios::openmode mode) -> Status {
    const auto action = "write " + quote(path);
    const auto file = call.resolve(path);
    if (isFolder(file)) {
        return failure(action, "it is a folder");
    }
    errno = 0;
    std::ofstream stream { file, std::ios::binary | mode };
    stream.write(text.data(), static_cast<std::streamsize>(text.size()));
    stream.close(); // Reports what the buffer couldn't write.
    return stream ? Status {} : failure(action, streamError());
}

// ---------------------------------------------------------------------------
// Folders
// ---------------------------------------------------------------------------

auto makeFolder(const Call& call, const std::string& path) -> Status {
    std::error_code error;
    if (!fs::create_directory(resolveFolder(call, path), error) && !error) {
        error = std::make_error_code(std::errc::file_exists);
    }
    return statusOf(error, "create the folder " + quote(path), kFailed);
}

auto makeFolders(const Call& call, const std::string& path) -> Status {
    const auto folder = resolveFolder(call, path);
    std::error_code error;
    fs::create_directories(folder, error);
    if (!error && !isFolder(folder)) {
        error = std::make_error_code(std::errc::not_a_directory);
    }
    return statusOf(error, "create the folder " + quote(path));
}

auto removeFolder(const Call& call, const std::string& path) -> Status {
    const auto action = "delete the folder " + quote(path);
    const auto folder = resolveFolder(call, path);
    std::error_code error;
    if (!pathExists(folder)) {
        error = std::make_error_code(std::errc::no_such_file_or_directory);
    } else if (!isFolder(folder)) {
        error = std::make_error_code(std::errc::not_a_directory);
    } else {
        fs::remove(folder, error);
    }
    return statusOf(error, action, kFailed);
}

auto deleteFolder(const Call& call, const std::string& path) -> Status {
    const auto action = "delete the folder " + quote(path);
    const auto folder = resolveFolder(call, path);
    if (!pathExists(folder)) {
        return {};
    }
    if (!isFolder(folder)) {
        return failure(action, "it isn't a folder");
    }
    std::vector needed { call.folder() };
#ifdef _WIN32
    const auto home = environmentVariable("USERPROFILE");
#else
    const auto home = environmentVariable("HOME");
#endif
    if (!home.empty()) {
        needed.push_back(toPath(home));
    }
    if (const auto reason = whyKeepFolder(folder, needed)) {
        return failure(action, *reason);
    }
    std::error_code error;
    fs::remove_all(folder, error); // Deletes links, not what they point to.
    return statusOf(error, action);
}

auto changeFolder(Call& call, const std::string& path) -> Status {
    auto folder = resolveFolder(call, path);
    std::error_code error;
    if (!pathExists(folder)) {
        error = std::make_error_code(std::errc::no_such_file_or_directory);
    } else if (!isFolder(folder)) {
        error = std::make_error_code(std::errc::not_a_directory);
    } else {
        call.setFolder(std::move(folder));
    }
    return statusOf(error, "change to the folder " + quote(path), kFailed);
}

// ---------------------------------------------------------------------------
// Paths
// ---------------------------------------------------------------------------

auto joinPaths(const std::initializer_list<std::string_view> parts) -> std::string {
    fs::path path;
    for (const auto part : parts) {
        if (!part.empty()) {
            path /= toPath(part);
        }
    }
    return fromPath(path);
}

void addPaths(Environment& env) {
    env.function("PathJoin", { "path1", "path2" }, [](const std::string& one, const std::string& two) { return joinPaths({ one, two }); });
    env.function("PathJoin", { "path1", "path2", "path3" }, [](const std::string& one, const std::string& two, const std::string& three) { return joinPaths({ one, two, three }); });
    env.function("PathJoin", { "path1", "path2", "path3", "path4" }, [](const std::string& one, const std::string& two, const std::string& three, const std::string& four) { return joinPaths({ one, two, three, four }); });
    env.function("FileName", { "path" }, [](const std::string& path) { return fromPath(toPath(path).filename()); });
    env.function("FileStem", { "path" }, [](const std::string& path) { return fromPath(toPath(path).stem()); });
    env.function("FileExt", { "path" }, [](const std::string& path) { return fromPath(toPath(path).extension()); });
    env.function("FolderName", { "path" }, [](const std::string& path) { return fromPath(toPath(path).parent_path()); });
}

void addFiles(Environment& env) {
    env.function("FileExists", { "path" }, [](const Call& call, const std::string& path) {
        const auto file = call.resolve(path);
        std::error_code error;
        return toFlag(fs::exists(file, error) && !isFolder(file));
    });
    env.function("FileLen", { "path" }, &fileLength);
    env.function("FileDateTime", { "path" }, &fileDateTime);
    env.function("FileCopy", { "source", "target" }, &copyFile);
    env.function("CopyIfChanged", { "source", "target" }, &copyIfChanged);
    env.function("Name", { "path", "newPath" }, &renamePath);
    env.function("Kill", { "path" }, &deleteFile);
    env.function("ReadText", { "path" }, &readText);
    env.function("WriteText", { "path", "text" }, [](const Call& call, const std::string& path, const std::string& text) { return writeText(call, path, text, std::ios::trunc); });
    env.function("AppendText", { "path", "text" }, [](const Call& call, const std::string& path, const std::string& text) { return writeText(call, path, text, std::ios::app); });
    env.function("Glob", { "pattern", "files" }, [](const Call& call, const std::string& pattern, std::vector<std::string>& files) {
        files = glob(call, pattern);
        return static_cast<std::int64_t>(files.size());
    });
}

/// `Dir` starts a search when it gets a pattern, and goes on with it otherwise.
auto searchFolder(Call& call, const std::string& pattern, const std::int64_t allowed, std::int64_t& attributes) -> std::string {
    auto& search = call.state<DirSearch>();
    if (!pattern.empty()) {
        search.start(call.resolve(pattern), allowed);
    }
    auto entry = search.next();
    attributes = entry.attributes;
    return entry.name;
}

void addDir(Environment& env) {
    const auto add = [&](const char* name, const FileAttribute attribute) { env.constant(name, static_cast<std::int64_t>(attribute)); };
    add("fbReadOnly", FileAttribute::ReadOnly);
    add("fbHidden", FileAttribute::Hidden);
    add("fbSystem", FileAttribute::System);
    add("fbDirectory", FileAttribute::Directory);
    add("fbArchive", FileAttribute::Archive);
    constexpr auto kNormal = static_cast<std::int64_t>(FileAttribute::ReadOnly) | static_cast<std::int64_t>(FileAttribute::Archive);
    env.constant("fbNormal", kNormal);
    env.function("Dir", { "pattern", { "mask", kNormal }, { "attributes", 0 } }, &searchFolder);
    env.function("Dir", {}, [](Call& call) { return call.state<DirSearch>().next().name; });
    env.function("Dir", { "attributes" }, [](Call& call, std::int64_t& attributes) { return searchFolder(call, "", 0, attributes); });
}

void addFolders(Environment& env) {
    env.function("FolderExists", { "path" }, [](const Call& call, const std::string& path) { return toFlag(isFolder(resolveFolder(call, path))); });
    env.function("MkDir", { "path" }, &makeFolder);
    env.function("RmDir", { "path" }, &removeFolder);
    env.function("MakeFolders", { "path" }, &makeFolders);
    env.function("DeleteFolder", { "path" }, &deleteFolder);
    env.function("CurDir", {}, [](const Call& call) { return fromPath(call.folder()); });
    env.function("ChDir", { "path" }, &changeFolder);
}

} // namespace

void fbide::script::addFileLibrary(Environment& environment) {
    addPaths(environment);
    addFiles(environment);
    addFolders(environment);
    addDir(environment);
    addFileStatements(environment);
    environment.setErrAfter({ "FileCopy", "CopyIfChanged", "Kill", "ReadText", "WriteText", "AppendText", "MakeFolders", "DeleteFolder" });
}
