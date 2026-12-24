//
// FBIde editor for FreeBASIC - https://freebasic.net
// Copyright (c) 2026 Albert Varaksin
// Licensed under the MIT License. See LICENSE file for details.
// https://github.com/albeva/fbide
//
#include "BuildRecord.hpp"
#include <chrono>
#include <sstream>
#include "utils/PathConversions.hpp"
#include "workspace/ProjectFile.hpp"

using namespace fbide;
namespace fs = std::filesystem;

namespace {
// Changes whenever something is stored in another way, or means something else.
constexpr std::string_view kHeader = "fbide-build-record 1";
// Without it the file is not complete.
constexpr std::string_view kEnd = "end";

auto operator<<(std::ostream& out, const FileState& state) -> std::ostream& {
    return out << state.time << ' ' << state.size;
}

auto operator>>(std::istream& in, FileState& state) -> std::istream& {
    return in >> state.time >> state.size;
}

// The rest of the line, after one space.
auto readText(std::istream& in) -> std::string {
    std::string text;
    in.ignore();
    std::getline(in, text);
    return text;
}
} // namespace

auto FileState::of(const fs::path& path) -> FileState {
    // An entry gets all its values at once on Windows, which is much faster.
    std::error_code ec;
    const fs::directory_entry entry(path, ec);
    return ec ? FileState {} : of(entry);
}

auto FileState::of(const fs::directory_entry& entry) -> FileState {
    std::error_code ec;
    if (!entry.is_regular_file(ec)) {
        return {};
    }
    // Some libraries count in 128 bits.
    using Ticks = std::chrono::duration<std::int64_t, fs::file_time_type::period>;
    const auto time = std::chrono::duration_cast<Ticks>(entry.last_write_time(ec).time_since_epoch());
    const auto size = ec ? 0 : entry.file_size(ec);
    return ec ? FileState {} : FileState { .time = time.count(), .size = size };
}

auto fbide::hashBytes(const std::string_view bytes, std::uint64_t seed) -> std::uint64_t {
    for (const char byte : bytes) {
        seed ^= static_cast<unsigned char>(byte);
        seed *= 0x100000001b3U;
    }
    return seed;
}

auto fbide::hashFile(const fs::path& path) -> std::uint64_t {
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        return 0;
    }
    auto hash = hashBytes({});
    std::array<char, 65536> buffer {};
    while (in.read(buffer.data(), std::ssize(buffer)) || in.gcount() > 0) {
        hash = hashBytes({ buffer.data(), static_cast<std::size_t>(in.gcount()) }, hash);
    }
    return in.bad() ? 0 : hash;
}

auto fbide::shortName(const fs::path& path, const fs::path& root) -> std::string {
    const auto relative = path.lexically_relative(root);
    return toUtf8(relative.empty() || *relative.begin() == ".." ? path : relative);
}

auto BuildRecord::load(const fs::path& path, const fs::path& root) -> BuildRecord {
    std::ifstream in(path, std::ios::binary);
    in.imbue(std::locale::classic());
    std::string line;
    if (!std::getline(in, line) || line != kHeader) {
        return {};
    }

    BuildRecord record;
    for (std::string kind; in >> kind;) {
        if (kind == "compiler") {
            in >> record.compiler;
        } else if (kind == "file") {
            RecordedFile file;
            in >> file.state >> file.hash;
            file.path = (root / toFsPath(wxString::FromUTF8(readText(in)))).lexically_normal();
            record.files.push_back(std::move(file));
        } else if (kind == "module") {
            std::string id;
            RecordedModule module;
            std::size_t count = 0;
            in >> id >> module.command >> module.object >> count;
            for (std::size_t index = 0; count > 0 && in >> index; count--) {
                if (index >= record.files.size()) {
                    return {};
                }
                module.files.push_back(index);
            }
            const auto key = Project::Node::Id::parse(wxString::FromUTF8(id));
            if (!key || module.files.empty()) {
                return {};
            }
            record.modules.insert_or_assign(*key, std::move(module));
        } else if (kind == "output") {
            auto& output = record.output.emplace();
            in >> output.command >> output.file >> output.importLibrary;
        } else if (kind == "library" && record.output) {
            std::uint64_t value = 0;
            in >> value;
            record.output->libraries.insert_or_assign(wxString::FromUTF8(readText(in)), value);
        } else {
            return kind == kEnd ? record : BuildRecord {};
        }
    }
    return {};
}

auto BuildRecord::save(const fs::path& path, const fs::path& root) const -> bool {
    std::ostringstream out;
    out.imbue(std::locale::classic());
    out << kHeader << "\ncompiler " << compiler << '\n';

    std::vector<std::optional<std::size_t>> numbers(files.size());
    std::size_t count = 0;
    const auto addFile = [&](const std::size_t index) {
        if (!numbers.at(index)) {
            numbers[index] = count++;
            const auto& file = files[index];
            out << "file " << file.state << ' ' << file.hash << ' ' << shortName(file.path, root) << '\n';
        }
    };
    for (const auto& module : modules | std::views::values) {
        std::ranges::for_each(module.files, addFile);
    }
    // Those that kept a module out of the record, see `finishCompile`. The next build knows them from
    // its start, so a time in the future doesn't cause one compile after the other.
    for (std::size_t index = 0; index < files.size(); index++) {
        if (files[index].hash == 0 && FileState::of(files[index].path)) {
            addFile(index);
        }
    }
    for (const auto& [id, module] : modules) {
        out << "module " << id.string().utf8_string() << ' ' << module.command << ' ' << module.object << ' ' << module.files.size();
        for (const auto index : module.files) {
            out << ' ' << *numbers[index];
        }
        out << '\n';
    }
    if (output) {
        out << "output " << output->command << ' ' << output->file << ' ' << output->importLibrary << '\n';
        for (const auto& [name, value] : output->libraries) {
            out << "library " << value << ' ' << name.utf8_string() << '\n';
        }
    }
    out << kEnd << '\n';
    return ProjectFile::write(path, wxString::FromUTF8(out.str()));
}
