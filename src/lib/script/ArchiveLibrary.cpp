//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
#include "ArchiveLibrary.hpp"
#include <expected>
#include <wx/filename.h>
#include <wx/wfstream.h>
#include <wx/zipstrm.h>
#include "script/Environment.hpp"
#include "script/Paths.hpp"
#include "script/library/System.hpp"
#include "utils/PathConversions.hpp"
using namespace fbide;
using namespace fbide::script;
namespace fs = std::filesystem;

namespace {

/// Why something failed. Nullopt when it didn't.
using Reason = std::optional<std::string>;

/// What to put into an archive: a file, or a folder that is empty.
struct Item {
    fs::path path;
    std::string name; ///< In the archive, with `/`.
    bool isFolder = false;
};

#ifndef __WXMSW__
constexpr int kAccessBits = 0777;
#endif

/// Copy the rest of a stream.
auto copy(const Call& call, wxInputStream& from, wxOutputStream& to) -> Reason {
    std::vector<char> buffer(std::size_t { 64 } * 1024);
    while (!call.isCancelled()) {
        const auto count = from.Read(buffer.data(), buffer.size()).LastRead();
        if (count == 0) {
            return from.GetLastError() == wxSTREAM_EOF ? std::nullopt : Reason { "it can't be read" };
        }
        if (!to.WriteAll(buffer.data(), count)) {
            return "it can't be written";
        }
    }
    return "it was cancelled";
}

/// Whether a path without a root stays where it starts. Windows ignores dots
/// and spaces at the end of a name, so `.. ` counts as `..`.
auto isInside(const fs::path& path) -> bool {
    return !path.empty() && !path.has_root_path() && std::ranges::none_of(path, [](const fs::path& name) {
        return name.u8string().find_first_not_of(u8". ") == std::u8string::npos;
    });
}

// ---------------------------------------------------------------------------
// Zip
// ---------------------------------------------------------------------------

/// Everything in a folder without the archive itself. Links to folders are left
/// out, as they can lead back up.
auto listFolder(const Call& call, const fs::path& folder, const fs::path& archive) -> std::expected<std::vector<Item>, std::string> {
    std::vector<Item> items;
    std::error_code error;
    for (auto it = fs::recursive_directory_iterator { folder, error }; !error && it != fs::recursive_directory_iterator {} && !call.isCancelled(); it.increment(error)) {
        if (!listedName(*it)) {
            return std::unexpected("it has a file with a name that isn't valid Unicode");
        }
        std::error_code ignored;
        const auto& path = it->path();
        const auto isFolder = it->is_directory(ignored);
        if (isFolder && it->symlink_status(ignored).type() != fs::file_type::directory) {
            it.disable_recursion_pending();
        } else if (isFolder ? fs::is_empty(path, ignored) : !fs::equivalent(path, archive, ignored)) {
            items.push_back({ .path = path, .name = fromPath(path.lexically_relative(folder)), .isFolder = isFolder });
        }
    }
    if (error) {
        return std::unexpected(describe(error));
    }
    std::ranges::sort(items, {}, &Item::name); // The same archive on every system.
    return items;
}

auto listFiles(const Call& call, const std::vector<std::string>& files, const fs::path& archive) -> std::expected<std::vector<Item>, std::string> {
    std::vector<Item> items;
    for (const auto& file : files) {
        const auto name = toPath(file).lexically_normal();
        if (!isInside(name)) {
            return std::unexpected(quote(file) + " needs a path inside of the current folder");
        }
        const auto path = call.resolve(file);
        std::error_code ignored;
        if (!fs::equivalent(path, archive, ignored)) {
            items.push_back({ .path = path, .name = fromPath(name) });
        }
    }
    return items;
}

auto addItem(const Call& call, wxZipOutputStream& zip, const Item& item) -> Reason {
    const auto path = toWxString(item.path);
    std::error_code error;
    const auto status = fs::status(item.path, error);
    if (!item.isFolder && !fs::is_regular_file(status)) {
        return fs::exists(status) ? "it isn't a file" : "there is no such file";
    }
    auto entry = std::make_unique<wxZipEntry>();
    entry->SetName(wxString::FromUTF8(item.name), wxPATH_UNIX);
    entry->SetIsDir(item.isFolder);
    if (const auto time = wxFileModificationTime(path); time != static_cast<time_t>(-1)) {
        entry->SetDateTime(wxDateTime { time });
    }
#ifndef __WXMSW__
    entry->SetSystemMadeBy(wxZIP_SYSTEM_UNIX);
    entry->SetMode(static_cast<int>(status.permissions()) & kAccessBits);
#endif
    if (item.isFolder) {
        return zip.PutNextEntry(entry.release()) ? std::nullopt : Reason { "it can't be written" };
    }
    errno = 0;
    wxFFileInputStream file { path };
    if (!file.IsOk()) {
        return streamError();
    }
    entry->SetSize(file.GetLength());
    if (!zip.PutNextEntry(entry.release())) {
        return "it can't be written";
    }
    auto reason = copy(call, file, zip);
    return reason || zip.CloseEntry() ? reason : "it can't be written";
}

auto writeArchive(const Call& call, const std::vector<Item>& items, const fs::path& archive) -> Reason {
    Reason reason;
    {
        errno = 0;
        wxFFileOutputStream file { toWxString(archive) };
        if (!file.IsOk()) {
            return streamError();
        }
        wxZipOutputStream zip { file };
        for (const auto& item : items) {
            reason = addItem(call, zip, item);
            if (reason) {
                reason = quote(item.name) + ": " + *reason;
                break;
            }
        }
        if (!zip.Close() || !file.Close()) {
            reason = reason.value_or("it can't be written");
        }
    }
    if (reason) {
        std::error_code ignored;
        fs::remove(archive, ignored);
    }
    return reason;
}

auto makeArchive(const Call& call, const std::expected<std::vector<Item>, std::string>& items, const std::string& archive) -> Status {
    const auto reason = items ? writeArchive(call, *items, call.resolve(archive)) : Reason { items.error() };
    return reason ? failure("make the archive " + quote(archive), *reason) : Status {};
}

auto zipPath(const Call& call, const std::string& source, const std::string& archive) -> Status {
    const auto from = call.resolve(source);
    const auto to = call.resolve(archive);
    if (isFolder(from)) {
        return makeArchive(call, listFolder(call, from, to), archive);
    }
    std::error_code ignored;
    if (!fs::is_regular_file(from, ignored)) {
        return makeArchive(call, std::unexpected("there is no " + quote(source)), archive);
    }
    if (fs::equivalent(from, to, ignored)) {
        return makeArchive(call, std::unexpected("it can't contain itself"), archive);
    }
    return makeArchive(call, std::vector { Item { .path = from, .name = fromPath(from.filename()) } }, archive);
}

auto zipFiles(const Call& call, const std::vector<std::string>& files, const std::string& archive) -> Status {
    return makeArchive(call, listFiles(call, files, call.resolve(archive)), archive);
}

// ---------------------------------------------------------------------------
// Unzip
// ---------------------------------------------------------------------------

auto makeFolder(const fs::path& path) -> Reason {
    std::error_code error;
    fs::create_directories(path, error);
    return error ? Reason { describe(error) } : std::nullopt;
}

auto writeFile(const Call& call, wxZipInputStream& zip, wxZipEntry& entry, const fs::path& path) -> Reason {
    if (auto reason = makeFolder(path.parent_path())) {
        return reason;
    }
    if (!zip.OpenEntry(entry)) {
        return "it can't be read";
    }
    Reason reason;
    {
        errno = 0;
        wxFFileOutputStream file { toWxString(path) };
        if (!file.IsOk()) {
            return streamError();
        }
        reason = copy(call, zip, file);
        if (!file.Close() && !reason) {
            reason = "it can't be written";
        }
    }
    std::error_code ignored;
    if (reason) {
        fs::remove(path, ignored);
        return reason;
    }
    if (const auto time = entry.GetDateTime(); time.IsValid()) {
        wxFileName { toWxString(path) }.SetTimes(nullptr, &time, nullptr);
    }
#ifndef __WXMSW__
    if (entry.IsMadeByUnix()) {
        fs::permissions(path, static_cast<fs::perms>(entry.GetMode() & kAccessBits), ignored);
    }
#endif
    return std::nullopt;
}

auto readArchive(const Call& call, const fs::path& archive, const fs::path& folder) -> Reason {
    errno = 0;
    wxFFileInputStream file { toWxString(archive) };
    if (!file.IsOk()) {
        return streamError();
    }
    // Look at all names first. A wrong one can be an attack.
    wxZipInputStream zip { file };
    std::vector<std::pair<std::unique_ptr<wxZipEntry>, std::string>> entries;
    while (auto entry = std::unique_ptr<wxZipEntry> { zip.GetNextEntry() }) {
        auto name = entry->GetInternalName().utf8_string();
        if (!isInside(toPath(name).lexically_normal())) {
            return quote(name) + " isn't a path inside of the folder";
        }
        entries.emplace_back(std::move(entry), std::move(name));
    }
    if (zip.GetLastError() != wxSTREAM_EOF) {
        return "it isn't a zip archive, or it is broken";
    }
    for (const auto& [entry, name] : entries) {
        const auto path = (folder / toPath(name)).lexically_normal();
        if (const auto reason = entry->IsDir() ? makeFolder(path) : writeFile(call, zip, *entry, path)) {
            return quote(name) + ": " + *reason;
        }
    }
    return makeFolder(folder);
}

auto unzip(const Call& call, const std::string& archive, const std::string& folder) -> Status {
    const auto action = "unpack " + quote(archive) + " to " + quote(folder);
    const auto path = call.resolve(archive);
    if (isFolder(path)) {
        return failure(action, "it is a folder");
    }
    const auto reason = readArchive(call, path, call.resolve(folder));
    return reason ? failure(action, *reason) : Status {};
}

/// wxWidgets shows messages of its own about errors.
template<typename... Parameters>
auto quietly(Status (*function)(const Call&, const Parameters&...)) {
    return [function](const Call& call, const Parameters&... parameters) {
        const wxLogNull quiet;
        return function(call, parameters...);
    };
}

} // namespace

void fbide::addArchiveLibrary(Environment& environment) {
    environment.function("Zip", { "source", "archive" }, quietly(&zipPath));
    environment.function("Zip", { "files", "archive" }, quietly(&zipFiles));
    environment.function("Unzip", { "archive", "folder" }, quietly(&unzip));
    environment.setErrAfter({ "Zip", "Unzip" });
}
